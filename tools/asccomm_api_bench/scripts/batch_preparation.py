# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""One in-process preparation lease for a CCU batch and its retry jobs."""

import copy
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import shutil
import uuid


def digest(path):
    value = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.hexdigest()


def read(path):
    path = Path(path)
    if path.is_symlink() or not path.is_file():
        raise ValueError("missing regular batch evidence: " + str(path))
    return json.loads(path.read_text(encoding="utf-8"))


def save(path, value):
    path = Path(path)
    temporary = path.with_name(path.name + ".tmp." + uuid.uuid4().hex)
    temporary.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    os.replace(temporary, path)


def load_reference(reference, run_dir, run_id, *, archived=False):
    """Validate an archived parent receipt without rescanning SDK/vendor trees."""
    if not isinstance(reference, dict) or set(reference) != {
        "root",
        "run_id",
        "sha256",
    }:
        raise ValueError("invalid batch preparation reference")
    declared_root = Path(reference["root"])
    root = declared_root
    run_dir = Path(run_dir).absolute()
    if archived and root not in (run_dir, *run_dir.parents):
        # Whole-batch archives may be moved. Runtime reuse never takes this path.
        for ancestor in (run_dir, *run_dir.parents):
            path = ancestor / "batch_preparation/receipt.json"
            if (
                path.is_file()
                and not path.is_symlink()
                and digest(path) == reference["sha256"]
            ):
                root = ancestor
                break
    if (
        not declared_root.is_absolute()
        or not root.is_absolute()
        or root.resolve() != root
        or run_dir.resolve() != run_dir
        or (root != run_dir and root not in run_dir.parents)
        or ((root == run_dir) != (reference["run_id"] == run_id))
    ):
        raise ValueError("batch preparation belongs to another run tree")
    if read(root / "run_owner.json") != {"run_id": reference["run_id"]}:
        raise ValueError("batch preparation owner differs from its reference")
    directory = root / "batch_preparation"
    path = directory / "receipt.json"
    if directory.resolve() != directory:
        raise ValueError("batch preparation evidence escapes its run tree")
    receipt = read(path)
    if (
        digest(path) != reference["sha256"]
        or receipt.get("schema_version") != 1
        or receipt.get("status") != "verified"
        or receipt.get("run_id") != reference["run_id"]
        or receipt.get("root") != str(declared_root)
    ):
        raise ValueError("batch preparation receipt identity/digest mismatch")
    files = receipt.get("files")
    if not isinstance(files, dict) or set(files) != {"deployment.json", "backend.json"}:
        raise ValueError("batch preparation has incomplete verification evidence")
    for name, checksum in files.items():
        evidence = directory / name
        read(evidence)
        if digest(evidence) != checksum:
            raise ValueError("batch preparation evidence changed: " + name)
    return receipt, directory


def verify_shared_payload(config):
    """Each rank checks its small asset set and the still-held package lease."""
    reference = config.get("batch_preparation")
    receipt, directory = load_reference(reference, config["run_dir"], config["run_id"])
    assets = directory / "assets"
    if (
        assets.resolve() != assets
        or config.get("shared_payload") != str(assets)
        or config.get("executable") != str(assets / "backend")
        or config.get("node_identities") != receipt["node_identities"]
        or config.get("ranks") != receipt["ranks"]
        or config.get("devices_per_node") != receipt["devices_per_node"]
    ):
        raise ValueError("shared payload does not match this batch/node layout")
    files = receipt.get("assets")
    if not isinstance(files, dict) or set(files) != {
        "backend",
        "rank_entry.py",
        "process_output.py",
        "batch_preparation.py",
    }:
        raise ValueError("batch shared payload is incomplete")
    for name, checksum in files.items():
        path = assets / name
        if path.is_symlink() or not path.is_file() or digest(path) != checksum:
            raise ValueError("batch shared payload checksum mismatch: " + name)
    if not os.access(assets / "backend", os.X_OK):
        raise ValueError("batch backend is not executable")
    lock = Path(receipt["vendor_root"]).parent / ".benchmark-custom-op.lock"
    owner = read(lock / "owner")
    if owner.get("version") != 2 or owner.get("token") != receipt["run_id"]:
        raise ValueError("batch package deployment lease is no longer held")
    return receipt


class BatchPreparation:
    """Keep existing deployment contexts alive until all children finish."""

    SETTINGS = (
        "ranks",
        "devices_per_node",
        "native_backend",
        "native_profile",
        "native_profiling",
        "ccu_probes",
        "query_only",
        "prepare_ccu",
        "prepare_aicpu",
        "cann_root",
        "vendor_root",
        "mpi_root",
        "hccl_root",
        "query_library",
        "query_source",
        "cxx11_abi",
        "backend_extra_include",
        "backend_extra_library",
        "measurement_mode",
        "python",
        "mpirun",
        "ssh_user",
        "ccu_package_source",
    )
    DYNAMIC_ENV = {
        "MC2_BENCH_CCU_PLAN_ONLY",
        "MC2_BENCH_CCU_RETRY_CHILD",
        "MC2_BENCH_CCU_PARTITION_EXEMPT",
    }

    def __init__(self, args, hosts, environment):
        self.root = Path(args.output_dir)
        self.directory = self.root / "batch_preparation"
        self.assets = self.directory / "assets"
        self.binding = self._binding(args, hosts, environment)
        self.stack = ExitStack()
        self.active = False
        self.ready = False
        self.result = 1

    def _binding(self, args, hosts, environment):
        return json.dumps(
            dict(
                settings={key: getattr(args, key, None) for key in self.SETTINGS},
                hosts=[dict(name=h.name, slots=h.slots) for h in hosts],
                environment={
                    k: v for k, v in environment.items() if k not in self.DYNAMIC_ENV
                },
            ),
            sort_keys=True,
            default=str,
        )

    def __enter__(self):
        self.active = True
        return self

    def validate(self, args, hosts, environment):
        if not self.active or self.binding != self._binding(args, hosts, environment):
            raise ValueError("CCU batch preparation expired or scenario changed")
        if self.ready:
            if (
                self.root not in args.output_dir.parents
                or self.root not in args.output_dir.resolve().parents
            ):
                raise ValueError("batch preparation belongs to another run tree")
        elif args.output_dir != self.root:
            raise ValueError(
                "CCU batch must prepare its parent before running children"
            )

    def capture(self, args, run_id, preparation, nodes, transport):
        if self.ready or not self.active or args.output_dir != self.root:
            raise ValueError("CCU batch preparation can only be published once")
        self.assets.mkdir(parents=True)
        deployment = read(preparation["manifest"])
        if (
            preparation.get("status") != "verified"
            or deployment.get("status") != "verified"
            or deployment.get("mpi_allowed") is not True
            or deployment.get("run_id") != run_id
        ):
            raise ValueError("CCU batch requires a verified, locked deployment")
        save(self.directory / "deployment.json", deployment)
        backend = read(preparation["backend"]["manifest"])
        if backend.get("status") != "built" or backend.get("kind") != "native_backend":
            raise ValueError("CCU batch requires a completed backend build receipt")
        save(self.directory / "backend.json", backend)
        source = Path(__file__).parent
        for name in ("rank_entry.py", "process_output.py", "batch_preparation.py"):
            shutil.copy2(source / name, self.assets / name)
        shutil.copy2(args.executable, self.assets / "backend")
        if digest(self.assets / "backend") != backend.get("backend", {}).get("sha256"):
            raise ValueError("CCU batch backend differs from its verified build")
        receipt = dict(
            schema_version=1,
            status="verified",
            root=str(self.root),
            run_id=run_id,
            ranks=args.ranks,
            devices_per_node=args.devices_per_node,
            vendor_root=str(args.vendor_root),
            cann_root=str(args.cann_root),
            measurement_mode=args.measurement_mode,
            node_identities={str(k): v for k, v in nodes.items()},
            assets={p.name: digest(p) for p in sorted(self.assets.iterdir())},
            files={
                name: digest(self.directory / name)
                for name in ("deployment.json", "backend.json")
            },
        )
        if deployment.get("mode") == "install":
            installer = self.root / "deploy/payload/api/custom.run"
            if digest(installer) != deployment.get("installer_sha256"):
                raise ValueError("batch installer differs from its deployment receipt")
            receipt["verified_installer_sha256"] = deployment["installer_sha256"]
        save(self.directory / "receipt.json", receipt)
        self.reference = dict(
            root=str(self.root),
            run_id=run_id,
            sha256=digest(self.directory / "receipt.json"),
        )
        self.nodes = copy.deepcopy(nodes)
        self.preparation = copy.deepcopy(preparation)
        for index in range(len(nodes)):
            transport.deploy(index, self.directory, self.directory)
        self.ready = True
        save(
            self.root / "batch_preparation_state.json",
            dict(status="active", **self.reference),
        )

    def reuse(self, args, run_id):
        if not self.active or not self.ready:
            raise ValueError("CCU batch preparation is not active")
        load_reference(self.reference, args.output_dir, run_id)
        directory = Path(args.output_dir) / "deploy"
        directory.mkdir()
        save(
            directory / "manifest.json",
            dict(
                schema=1,
                mode="reuse_batch",
                status="verified",
                mpi_allowed=True,
                run_id=run_id,
                batch_preparation=self.reference,
            ),
        )
        result = copy.deepcopy(self.preparation)
        result.update(
            skip_build=True,
            status="verified",
            manifest=str(directory / "manifest.json"),
            batch_preparation=self.reference,
        )
        result["backend"].update(
            status="verified",
            manifest=str(self.directory / "backend.json"),
            executable=str(self.assets / "backend"),
        )
        return result

    def __exit__(self, exc_type, exc_value, traceback):
        release_error = None
        try:
            self.stack.__exit__(exc_type, exc_value, traceback)
        except BaseException as error:
            release_error = str(error)
            self.result = 1
            summary = self.root / "cluster_summary.json"
            if summary.is_file():
                value = read(summary)
                value.update(status="FAIL", batch_release_error=str(error))
                save(summary, value)
            raise
        finally:
            self.active = False
            if self.ready:
                save(
                    self.root / "batch_preparation_state.json",
                    dict(
                        status="release_failed" if release_error else "closed",
                        result=self.result,
                        release_error=release_error,
                        interrupted=exc_type is not None,
                        **self.reference,
                    ),
                )
        return False
