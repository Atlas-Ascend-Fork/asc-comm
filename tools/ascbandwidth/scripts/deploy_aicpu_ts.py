# Copyright (c) 2026 ascbandwidth contributors.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.


"""Inspect or explicitly install the standard AICPU_TS kernel in a private Toolkit."""

import argparse
import fcntl
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import tarfile
import tempfile

KERNEL = "libascbandwidth_ts.so"
PACKAGE = "aicpu_ascbandwidth_ts.tar.gz"
DESCRIPTOR = "libascbandwidth_ts.json"
VENDOR = Path("opp/vendors/cust/aicpu")
INI = Path("conf/ascend_package_load.ini")
ENTRY = [
    f"name:{PACKAGE}",
    "install_path:2",
    "optional:true",
    f"package_path:{VENDOR}/kernel",
    "load_as_per_soc:false",
]


def artifacts(build):
    ts = build / "aicpu_ts"
    kernel = (ts / KERNEL).read_bytes()
    if kernel[:6] != b"\x7fELF\x02\x01" or kernel[16:20] != b"\x03\x00\xb7\x00":
        raise ValueError("Expected a 64-bit little-endian AArch64 shared library")
    descriptor = (ts / "standard" / DESCRIPTOR).read_bytes()
    info = dict(
        opKernelLib="AICPUKernel", kernelSo=KERNEL, functionName="AscbandwidthTs"
    )
    if json.loads(descriptor) != {"AscbandwidthTs": {"opInfo": info}}:
        raise ValueError("Invalid standard AICPU descriptor")
    package = (ts / PACKAGE).read_bytes()
    digest = hashlib.sha256(kernel).hexdigest()
    expected = {KERNEL: kernel, "bin_hash.cfg": f"{KERNEL}={digest}\n".encode()}
    with tarfile.open(fileobj=io.BytesIO(package), mode="r:gz") as archive:
        for item in archive:
            if item.isdir() and item.name == "aicpu_kernels_device":
                continue
            data = expected.pop(Path(item.name).name, None)
            if (
                data is None
                or not item.isfile()
                or item.size != len(data)
                or item.name != f"aicpu_kernels_device/{Path(item.name).name}"
                or archive.extractfile(item).read() != data
            ):
                raise ValueError("Unexpected or stale archive member: " + item.name)
    if expected:
        raise ValueError("Incomplete AICPU archive")
    print("Kernel SHA256:", digest)
    return {
        VENDOR / "kernel" / PACKAGE: package,
        VENDOR / "config" / DESCRIPTOR: descriptor,
    }


def registration(content):
    lines = [
        s.strip()
        for s in content.decode().splitlines()
        if s.strip() and not s.strip().startswith("#")
    ]
    indices = [
        i
        for i, line in enumerate(lines)
        if line.replace(" ", "").replace("\t", "") == ENTRY[0]
    ]
    if not indices:
        return (
            content
            + (b"\n" if content and not content.endswith(b"\n") else b"")
            + ("\n".join(ENTRY) + "\n").encode()
        )
    if len(indices) != 1 or lines[indices[0] : indices[0] + len(ENTRY)] != ENTRY:
        raise ValueError("Conflicting AICPU package registration")
    return content


def replace(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        tmp = Path(stream.name)
    try:
        tmp.write_bytes(data)
        if path.exists():
            stat = path.stat()
            if (stat.st_uid, stat.st_gid) != (tmp.stat().st_uid, tmp.stat().st_gid):
                os.chown(tmp, stat.st_uid, stat.st_gid)
            shutil.copymode(path, tmp)
        else:
            tmp.chmod(0o644)
        os.replace(tmp, path)
    finally:
        tmp.unlink(missing_ok=True)


def deploy(home, build, install, replace_existing=False):
    if install and (home.is_relative_to("/usr") or home.is_relative_to("/opt/Ascend")):
        raise ValueError("Refusing to modify a system Toolkit")
    cache = (build / "CMakeCache.txt").read_text().splitlines()
    toolkit = [
        line.partition("=")[2]
        for line in cache
        if line.startswith("ASCEND_CANN_PACKAGE_PATH:")
    ]
    if len(toolkit) != 1 or not toolkit[0] or Path(toolkit[0]).resolve() != home:
        raise ValueError("Rebuild with the selected Toolkit")
    files = artifacts(build)
    # Lock the directory, since registering a new package replaces the INI inode.
    lock = os.open(home / "conf", os.O_RDONLY | os.O_DIRECTORY)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX)
        for rel in [*files, INI]:
            path = home / rel
            if (
                home not in path.resolve().parents
                or path.is_symlink()
                or (path.exists() and not path.is_file())
            ):
                raise ValueError(f"Unsafe Toolkit path: {path}")
        files[INI] = registration((home / INI).read_bytes())
        changes = {
            rel: data
            for rel, data in files.items()
            if not (home / rel).exists() or (home / rel).read_bytes() != data
        }
        if not changes:
            print("Standard kernel, descriptor and registration match")
            return
        if not install:
            raise ValueError(
                "Missing or different deployment: " + ", ".join(map(str, changes))
            )
        if not replace_existing and any(
            rel != INI and (home / rel).exists() for rel in changes
        ):
            raise ValueError(
                "Different kernel or descriptor already installed. Check signing requirements before using --replace-existing"
            )
        backup = Path(tempfile.mkdtemp(prefix="abw-ts-backup-", dir=build))
        print("Backup:", backup, flush=True)
        for rel in changes:
            if (home / rel).exists():
                (backup / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(home / rel, backup / rel)
        updated = []
        try:
            for rel, data in changes.items():
                replace(home / rel, data)
                updated.append(rel)
                if (home / rel).read_bytes() != data:
                    raise OSError(f"Readback failed: {rel}")
        except BaseException:
            for rel in reversed(updated):
                if (backup / rel).exists():
                    replace(home / rel, (backup / rel).read_bytes())
                else:
                    (home / rel).unlink()
            raise
        print("Installed unsigned standard kernel in", home)
    finally:
        os.close(lock)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build",
        type=Path,
        required=True,
        help="CMake build directory containing abw_ts_package output",
    )
    parser.add_argument(
        "--cann-home", type=Path, required=True, help="Active private Toolkit root"
    )
    parser.add_argument(
        "--install-unsigned",
        action="store_true",
        help="Install only where unsigned packages are permitted. Default: check only.",
    )
    parser.add_argument(
        "--replace-existing",
        action="store_true",
        help="Allow replacing a different ABW kernel or descriptor in a private Toolkit",
    )
    args = parser.parse_args()
    if args.replace_existing and not args.install_unsigned:
        parser.error("--replace-existing requires --install-unsigned")
    home = args.cann_home.resolve(strict=True)
    if (
        not os.getenv("ASCEND_HOME_PATH")
        or home != Path(os.environ["ASCEND_HOME_PATH"]).resolve()
    ):
        parser.error("Source the selected Toolkit and check ASCEND_HOME_PATH")
    if home == Path("/") or not (home / "set_env.sh").is_file():
        parser.error("Invalid Toolkit home")
    deploy(
        home,
        args.build.resolve(strict=True),
        args.install_unsigned,
        args.replace_existing,
    )


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, tarfile.TarError) as error:
        raise SystemExit(str(error)) from error
