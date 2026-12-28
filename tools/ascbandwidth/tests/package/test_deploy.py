# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.


import hashlib
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import deploy_aicpu_ts as ts  # noqa: E402


class DeployTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.build = Path(temp.name).resolve()
        self.home = self.build / "private toolkit"
        self.cache = self.build / "CMakeCache.txt"
        self.cache.write_text(f"ASCEND_CANN_PACKAGE_PATH:PATH={self.home}\n")
        self.ini = self.home / ts.INI
        self.ini.parent.mkdir(parents=True)
        self.original = b"name:other.tar.gz"
        self.ini.write_bytes(self.original)
        self.folder = self.build / "aicpu_ts"
        (self.folder / "standard").mkdir(parents=True)
        config = (
            Path(__file__).resolve().parents[2]
            / "src/backends/aicpu_ts"
            / ts.DESCRIPTOR
        )
        (self.folder / "standard" / ts.DESCRIPTOR).write_text(
            config.read_text().replace("CUSTAICPUKernel", "AICPUKernel")
        )
        self.package = self.home / ts.VENDOR / "kernel" / ts.PACKAGE
        kernel = b"\x7fELF\x02\x01" + bytes(10) + b"\x03\x00\xb7\x00"
        (self.folder / ts.KERNEL).write_bytes(kernel)
        manifest = f"{ts.KERNEL}={hashlib.sha256(kernel).hexdigest()}\n".encode()
        with tarfile.open(self.folder / ts.PACKAGE, "w:gz") as archive:
            for name, data in [(ts.KERNEL, kernel), ("bin_hash.cfg", manifest)]:
                member = tarfile.TarInfo("aicpu_kernels_device/" + name)
                member.size = len(data)
                archive.addfile(member, io.BytesIO(data))

    def test_install_and_verify(self):
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, False)
        self.assertFalse(self.package.exists())
        ts.deploy(self.home, self.build, True)
        ts.deploy(self.home, self.build, True)
        ts.deploy(self.home, self.build, False)
        self.assertEqual(
            self.ini.read_bytes(),
            self.original + b"\n" + ("\n".join(ts.ENTRY) + "\n").encode(),
        )
        self.assertEqual(len(list(self.build.glob("abw-ts-backup-*"))), 1)
        self.package.write_bytes(b"old")
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, False)

    def test_reject_wrong_function(self):
        path = self.folder / "standard" / ts.DESCRIPTOR
        descriptor = json.loads(path.read_text())
        descriptor["AscbandwidthTs"]["opInfo"]["functionName"] = "WrongEntry"
        path.write_text(json.dumps(descriptor))
        with self.assertRaisesRegex(ValueError, "Invalid standard"):
            ts.deploy(self.home, self.build, True)
        self.assertFalse(self.package.exists())

    def test_conflict(self):
        self.ini.write_text(ts.ENTRY[0] + "\ninstall_path:1\n")
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, True)
        self.assertFalse(self.package.exists())

    def test_external_path(self):
        (self.home / "opp").symlink_to(self.build, target_is_directory=True)
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, True)

    def test_toolkit_mismatch(self):
        self.cache.write_text("ASCEND_CANN_PACKAGE_PATH:PATH=/another/toolkit")
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, True)
        self.assertFalse(self.package.exists())

    def test_wrong_package(self):
        with (self.folder / ts.KERNEL).open("ab") as f:
            f.write(b"new")
        with self.assertRaises(ValueError):
            ts.deploy(self.home, self.build, True)
        self.assertFalse(self.package.exists())

    def test_system_toolkit(self):
        for home in ("/usr/local/Ascend/cann", "/opt/Ascend/cann-9.3.0"):
            with self.assertRaisesRegex(ValueError, "system Toolkit"):
                ts.deploy(Path(home), self.build, True)

    def test_replacement_requires_opt_in(self):
        self.package.parent.mkdir(parents=True)
        self.package.write_bytes(b"previous")
        with self.assertRaisesRegex(ValueError, "--replace-existing"):
            ts.deploy(self.home, self.build, True)
        self.assertEqual(self.package.read_bytes(), b"previous")
        ts.deploy(self.home, self.build, True, replace_existing=True)
        (backup,) = self.build.glob("abw-ts-backup-*")
        self.assertEqual(
            (backup / self.package.relative_to(self.home)).read_bytes(), b"previous"
        )
        ts.deploy(self.home, self.build, False)

    def test_rollback(self):
        self.package.parent.mkdir(parents=True)
        self.package.write_bytes(b"old")
        replace = ts.replace

        def interrupt(path, data):
            if path == self.ini:
                raise OSError("registration failed")
            replace(path, data)

        with patch.object(ts, "replace", interrupt), self.assertRaises(OSError):
            ts.deploy(self.home, self.build, True, replace_existing=True)
        self.assertEqual(self.ini.read_bytes(), self.original)
        self.assertEqual(self.package.read_bytes(), b"old")
        self.assertFalse((self.home / ts.VENDOR / "config" / ts.DESCRIPTOR).exists())


if __name__ == "__main__":
    unittest.main()
