# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Reuse validated CCU query plans, never measurements or process-completion evidence."""

import copy
import hashlib
import json
import os
from pathlib import Path
import re

from build_package import atomic_json, digest
from report import build_report, read_records

TOOL = Path(__file__).resolve().parents[1]
CACHE_ROOT = TOOL / "build_out" / "plans"
SCHEMA = 1
# A reboot, driver/library replacement, device/network change or topology-file
# edit changes the key. Missing observability is a cache miss, not an execution
# failure. These checks run outside MPI and make no ACL/HCCL calls.
REMOTE_CONTEXT = r"""
import hashlib, json, os, pathlib, platform, socket, sys
request = json.loads(sys.argv[1])
if platform.system() != 'Linux':
    raise SystemExit('plan cache requires Linux runtime identity')
def text(path):
    return pathlib.Path(path).read_text().strip()
def file(path):
    path = pathlib.Path(path)
    s = path.stat()
    return [str(path.resolve()), s.st_dev, s.st_ino, s.st_rdev, s.st_size, s.st_mtime_ns, s.st_ctime_ns]
def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''): h.update(block)
    return h.hexdigest()
boot = text('/proc/sys/kernel/random/boot_id')
if not boot: raise SystemExit('missing boot identity')
pci = pathlib.Path('/sys/bus/pci/devices')
if not pci.is_dir(): raise SystemExit('missing device inventory')
devices = [[p.name, *[text(p/n) for n in ('vendor','device','subsystem_vendor','subsystem_device','numa_node')]]
           for p in sorted(pci.iterdir())]
npu_devices = [file(p) for p in sorted(pathlib.Path('/dev').glob('davinci[0-9]*')) if p.name[7:].isdigit()]
if not devices or not npu_devices: raise SystemExit('missing NPU device identity')
net = pathlib.Path('/sys/class/net')
interfaces = [[p.name, *[text(p/n) for n in ('address','ifindex','iflink','operstate')]] for p in sorted(net.iterdir())]
files = {p:file(p) for p in request['libraries']}
config = {}
for p in request['configuration']:
    if not pathlib.Path(p).is_absolute(): raise SystemExit('relative topology configuration disables cache')
    config[p] = digest(p)
for p in ('/etc/hccn.conf','/usr/local/Ascend/driver/version.info'):
    if pathlib.Path(p).is_file(): config[p] = digest(p)
print(json.dumps(dict(hostname=socket.gethostname(), boot_id=boot, kernel=platform.release(),
                     devices=devices, npu_devices=npu_devices, interfaces=interfaces, libraries=files, configuration=config), sort_keys=True))
"""


def fingerprint(value):
    return hashlib.sha256(
        json.dumps(value, sort_keys=True, separators=(",", ":")).encode()
    ).hexdigest()


def arguments(values):
    """Canonicalize only unambiguous option/value spelling; C++ still validates."""
    allowed = {
        "--op",
        "-n",
        "-p",
        "-d",
        "-o",
        "-a",
        "-b",
        "-e",
        "-f",
        "-i",
        "--alg",
        "--query-stub",
        "--warmup",
        "--iterations",
    }
    rows, counts, algorithms = {}, {"--warmup": 10, "--iterations": 20}, []
    seen, index = set(), 0
    scales = {
        "": 1,
        "B": 1,
        "k": 1024,
        "K": 1024,
        "KB": 1024,
        "KiB": 1024,
        "m": 1024**2,
        "M": 1024**2,
        "MB": 1024**2,
        "MiB": 1024**2,
        "g": 1024**3,
        "G": 1024**3,
        "GB": 1024**3,
        "GiB": 1024**3,
    }
    while index < len(values):
        key, equal, value = values[index].partition("=")
        index += 1
        if not equal:
            if index == len(values):
                raise ValueError("incomplete backend argument")
            value = values[index]
            index += 1
        if key not in allowed or (key in seen and key != "--alg"):
            raise ValueError("ambiguous or unsupported cache argument: " + key)
        seen.add(key)
        if key in counts:
            if (
                not value.isascii()
                or not value.isdecimal()
                or not (0 if key == "--warmup" else 1) <= int(value) < 2**32
            ):
                raise ValueError("invalid iteration count")
            counts[key] = int(value)
        elif key == "--alg":
            algorithms.append(value)
        else:
            if key in {"-b", "-e", "-i"}:
                match = re.fullmatch(r"([0-9]+)(.*)", value)
                if not match or match[2] not in scales:
                    raise ValueError("invalid byte spelling")
                size = int(match[1]) * scales[match[2]]
                if not 0 < size < 2**64:
                    raise ValueError("invalid byte value")
                value = str(size)
            rows[key] = value
    rows["--alg"] = algorithms
    return rows, counts


def valid_records(records):
    if (
        not isinstance(records, list)
        or not records
        or not all(isinstance(r, dict) for r in records)
        or records[0].get("schema_version") != 2
        or not isinstance(records[0].get("metadata"), dict)
        or records[0]["metadata"].get("plan_only") != "true"
    ):
        raise ValueError("cache requires a complete plan-only job")
    if any(r["type"] not in {"job", "query", "plan"} for r in records):
        raise ValueError("cache must not contain results or failures")
    plans = [r for r in records if r["type"] == "plan"]
    if not plans or any(r["entry"]["kind"] != "supported" for r in plans):
        raise ValueError("empty or unsupported plans are not cached")
    summary = build_report(records)[2]
    if any(
        summary[key]
        for key in ("incomplete_queries", "query_failed", "missing_plan", "failures")
    ):
        raise ValueError("incomplete query/plan evidence")


def node_context(transport, index, python, request):
    return json.loads(
        transport.run(index, [python, "-c", REMOTE_CONTEXT, request]).stdout
    )


class PlanCache:
    def __init__(self):
        self.path = None
        self.counts = None
        self.audit = dict(
            status="disabled", reason="identity_unavailable", schema_version=SCHEMA
        )

    @classmethod
    def create(
        cls, args, hosts, environment, backend_args, preparation, transport, nodes
    ):
        result = cls()
        try:
            canonical, result.counts = arguments(backend_args)
            receipt = json.loads(Path(preparation["backend"]["manifest"]).read_text())
            if receipt.get("status") != "built" or not receipt.get("signature"):
                raise ValueError("missing verified backend build identity")
            relevant = {
                k: v
                for k, v in {**os.environ, **environment}.items()
                if (
                    k in environment
                    or k.startswith(("HCCL_", "ASCEND_", "RANK_", "CANN_"))
                    or k in {"PATH", "LD_LIBRARY_PATH", "LD_PRELOAD"}
                )
                and k
                not in {
                    "ASCEND_PROCESS_LOG_PATH",
                    "ASCEND_SLOG_PRINT_TO_STDOUT",
                    "ASCEND_GLOBAL_LOG_LEVEL",
                    "MC2_BENCH_CCU_PROBE_RETRY_DISABLE",
                    "MC2_BENCH_CCU_PARTITION_DISABLE",
                }
            }
            libraries = [
                str(args.cann_root / "lib64/libascendcl.so"),
                str(args.hccl_root / "lib64/libhccl.so"),
            ]
            for group in (
                receipt["signature"].get("libraries", {}).values(),
                receipt["signature"].get("mpi_libraries", {}).values(),
                receipt["signature"].get("extra_libraries", []),
            ):
                libraries.extend(item["path"] for item in group)
            environment_script = (
                receipt["signature"].get("tools", {}).get("cann_environment")
            )
            if environment_script:
                libraries.append(environment_script["path"])
            if args.query_source == "native_mc2":
                libraries.append(str(args.query_library))
            request = json.dumps(
                dict(
                    libraries=sorted(set(libraries)),
                    configuration=sorted(
                        set(
                            v
                            for k, v in relevant.items()
                            if v and k.endswith(("_FILE", "_FILE_PATH"))
                        )
                    ),
                )
            )
            runtime = []
            for index in range(len(hosts)):
                identity = node_context(transport, index, args.python, request)
                if (
                    identity.get("hostname") != nodes[index]["hostname"]
                    or identity.get("boot_id") != nodes[index]["boot_id"]
                ):
                    raise ValueError("runtime node identity differs")
                runtime.append(identity)
            signature = dict(
                schema=SCHEMA,
                arguments=canonical,
                ranks=args.ranks,
                devices_per_node=args.devices_per_node,
                hosts=[dict(name=h.name, slots=h.slots) for h in hosts],
                runtime=runtime,
                environment=relevant,
                query_source=args.query_source,
                measurement_mode=args.measurement_mode,
                backend=digest(args.executable),
                backend_inputs=receipt["signature"],
                package=preparation.get("package_identity"),
                cache_driver=digest(Path(__file__)),
                launch=digest(TOOL / "scripts/launch.py"),
                rank_entry=digest(TOOL / "scripts/rank_entry.py"),
                report=digest(TOOL / "scripts/report.py"),
            )
            key = fingerprint(signature)
            result.path = CACHE_ROOT / (key + ".json")
            result.audit.update(status="miss", reason="not_found", key=key)
        except Exception as error:
            result.audit["reason"] = str(error)
        return result

    def load(self, run_id):
        if self.path is None:
            return None
        try:
            if self.path.is_symlink():
                raise ValueError("cache receipt is a symlink")
            saved = json.loads(self.path.read_text(encoding="utf-8"))
            if saved["schema_version"] != SCHEMA or saved["key"] != self.audit["key"]:
                raise ValueError("cache identity mismatch")
            records = saved["records"]
            if saved["records_sha256"] != fingerprint(records):
                raise ValueError("plan digest mismatch")
            valid_records(records)
            source = saved["source"]
            if (
                not isinstance(source, dict)
                or source.get("all_ranks_queried") is not True
                or source.get("ranks") != records[0]["options"]["ranks"]
                or not isinstance(source.get("run_id"), str)
                or not source["run_id"]
                or not isinstance(source.get("records_sha256"), str)
                or re.fullmatch(r"[0-9a-f]{64}", source["records_sha256"]) is None
            ):
                raise ValueError("missing original all-rank query provenance")
            records = copy.deepcopy(records)
            for record in records:
                record["job_id"] = run_id
            records[0]["metadata"].update(
                warmup=str(self.counts["--warmup"]),
                iterations=str(self.counts["--iterations"]),
                measurement_iterations=str(self.counts["--iterations"]),
            )
            records[0]["metadata"]["partition_plan_cache_key"] = self.audit["key"]
            records[0]["metadata"]["partition_plan_source_run"] = saved["source"][
                "run_id"
            ]
            self.audit.update(status="hit", reason="verified", source=saved["source"])
            return records
        except FileNotFoundError:
            pass
        except (OSError, ValueError, TypeError, KeyError) as error:
            self.audit["reason"] = "invalid_cache: " + str(error)
        return None

    def store(self, run_dir, summary):
        if (
            self.path is None
            or summary["status"] != "PASS"
            or not summary["mpi_started"]
            or summary.get("successful_ranks") != list(range(summary["expected_ranks"]))
            or summary.get("missing_ranks")
            or summary.get("failed_ranks")
            or summary.get("identity_errors")
        ):
            return
        try:
            path = Path(run_dir) / "collected/ranks/rank_000000/records.jsonl"
            records = read_records(path)
            valid_records(records)
            for record in records:
                record["job_id"] = "cached-plan"
            source = dict(
                run_id=summary["run_id"],
                records_sha256=digest(path),
                all_ranks_queried=True,
                ranks=summary["expected_ranks"],
            )
            self.path.parent.mkdir(parents=True, exist_ok=True)
            atomic_json(
                self.path,
                dict(
                    schema_version=SCHEMA,
                    key=self.audit["key"],
                    source=source,
                    records=records,
                    records_sha256=fingerprint(records),
                ),
            )
            self.audit["write_status"] = "saved"
        except (OSError, ValueError, TypeError, KeyError) as error:
            self.audit.update(write_status="not_saved", write_reason=str(error))
