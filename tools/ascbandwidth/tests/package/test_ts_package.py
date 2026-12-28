# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Check the staging archive independently of a particular CANN installation."""

import hashlib
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest


class PackageTest(unittest.TestCase):
    def test_package(self):
        script = (
            Path(__file__).resolve().parents[2]
            / "src"
            / "backends"
            / "aicpu_ts"
            / "package.cmake"
        )
        with tempfile.TemporaryDirectory(prefix="ts package ") as tmp:
            work = Path(tmp)
            kernel = work / "libascbandwidth_ts.so"
            package = work / "aicpu_ascbandwidth_ts.tar.gz"
            command = [sys.argv[1], f"-DKERNEL={kernel}", "-P", str(script)]
            folder = "aicpu_kernels_device"
            for data in [b"first", b"second\x00"]:
                kernel.write_bytes(data)
                subprocess.run(command, cwd=work, check=True)
                first = package.read_bytes()
                subprocess.run(command, cwd=work, check=True)
                self.assertEqual(package.read_bytes(), first)
                with tarfile.open(package, "r:gz") as archive:
                    path = f"{folder}/{kernel.name}"
                    manifest = f"{folder}/bin_hash.cfg"
                    self.assertCountEqual(archive.getnames(), [folder, path, manifest])
                    self.assertEqual(archive.extractfile(path).read(), data)
                    expected = f"{kernel.name}={hashlib.sha256(data).hexdigest()}\n"
                    self.assertEqual(
                        archive.extractfile(manifest).read(), expected.encode()
                    )
                    for member in archive:
                        self.assertEqual(member.mode, 0o750)
                        self.assertEqual(member.mtime, 0)
            wrong_name = work / "unexpected.so"
            kernel.rename(wrong_name)
            self.assertNotEqual(
                subprocess.run(
                    [sys.argv[1], f"-DKERNEL={wrong_name}", "-P", str(script)], cwd=work
                ).returncode,
                0,
            )
            self.assertNotEqual(subprocess.run(command, cwd=work).returncode, 0)


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
