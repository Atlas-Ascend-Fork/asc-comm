# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Adapt hccl_api_test's HCCL path to the existing launcher and rank archive.

Source: hccl_api_test aa635b3, run_benchmark_{aicpu,ccu}.sh, build_hccl,
resolve_hccl_test_root and run_test_case. The external standard test retains
resource preparation, warmup, timing, synchronization and validation.
"""

import argparse
from contextlib import ExitStack
import copy
from decimal import Decimal, localcontext
import fcntl
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import uuid

from rank_entry import SDK_EXEC
from transport import run_command

BINARIES = {
    "allgather": "all_gather_test",
    "allreduce": "all_reduce_test",
    "reducescatter": "reduce_scatter_test",
    "alltoall": "alltoall_test",
    "alltoallv": "alltoallv_test",
}
OPERATORS = {
    "allgather": "AllGather",
    "allreduce": "AllReduce",
    "reducescatter": "ReduceScatter",
    "alltoall": "AllToAll",
    "alltoallv": "AllToAllV",
    "alltoallvwrite": "AllToAllVWrite",
}
HCCL_METRICS = {
    "hccl_comm_us": "hccl通信耗时(us)",
    "hccl_comm_gbps": "hccl通信带宽(GB/s)",
    "hccl_skew_p95_us": "hccl首通信任务启动偏差p95(us)",
    "hccl_skew_max_us": "hccl首通信任务启动偏差max(us)",
    "hccl_cross_node_p95_us": "hccl跨节点首通信任务启动残差p95(us)",
    "hccl_cross_node_max_us": "hccl跨节点首通信任务启动残差max(us)",
    "hccl_loopgroup_us": "hccl loopgroup耗时(us)",
    "hccl_algorithm": "hccl算法",
}
BASE_LABELS = ("算子类型", "执行引擎", "数据类型", "数据量", "卡数")
MAX_STEPS = 1_000_000
MAX_RETRIES = 5
MAX_NO_IMPROVEMENT = 2
MIN_SKEW_IMPROVEMENT_RATIO = 0.05
MIN_SKEW_IMPROVEMENT_US = 1.0


def save(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + ".tmp." + uuid.uuid4().hex)
    temp.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    os.replace(temp, path)


def size(text):
    match = re.fullmatch(r"([0-9]+)(B|K|KB|KiB|M|MB|MiB|G|GB|GiB)?", text, re.I)
    if match is None:
        raise argparse.ArgumentTypeError("invalid byte length: " + text)
    suffix = (match[2] or "").lower()
    power = {
        "": 0,
        "b": 0,
        "k": 1,
        "kb": 1,
        "kib": 1,
        "m": 2,
        "mb": 2,
        "mib": 2,
        "g": 3,
        "gb": 3,
        "gib": 3,
    }[suffix]
    value = int(match[1]) * 1024**power
    if not 0 < value < 2**64:
        raise argparse.ArgumentTypeError("byte length must be a positive uint64")
    return value


def test_options(arguments):
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    parser.add_argument("--op", choices=tuple(OPERATORS), required=True)
    parser.add_argument("-a", choices=("aicpu_ts", "ccu_sched"), default="aicpu_ts")
    parser.add_argument("-d", default="fp16")
    parser.add_argument("-o", choices=("sum", "prod", "max", "min"), default="sum")
    parser.add_argument("-b", type=size, default=262144)
    parser.add_argument("-e", type=size, default=268435456)
    step = parser.add_mutually_exclusive_group()
    step.add_argument("-f", type=float, default=2.0)
    step.add_argument("-i", type=size)
    parser.add_argument("--alg", action="append", default=[])
    parser.add_argument("--query-stub")
    parser.add_argument("--warmup", type=int, default=10)
    parser.add_argument("--iterations", type=int, default=20)
    parser.add_argument("--sync", choices=("mpi", "device"), default="mpi")
    try:
        result = parser.parse_args(arguments)
    except SystemExit as error:
        raise ValueError("invalid HCCL benchmark test arguments") from error
    result.d = "bf16" if result.d == "bfp16" else result.d
    allowed = (
        ("int8", "fp16", "fp32", "bf16")
        if result.a == "ccu_sched"
        else ("int8", "int64", "uint64", "fp16", "fp32", "fp64", "bf16")
    )
    if result.d not in allowed:
        raise ValueError("unsupported HCCL measurement dtype: " + result.d)
    if result.b > result.e or not math.isfinite(result.f) or result.f <= 1:
        raise ValueError("HCCL range requires begin <= end and finite factor > 1")
    if (
        result.warmup < 0
        or result.iterations < 1
        or max(result.warmup, result.iterations) > 2**31 - 1
    ):
        raise ValueError("invalid HCCL warmup/iteration count")
    return result


def lengths(spec):
    """Match the API plan's inclusive target and integer/linear scan rules."""
    points = [spec.b]
    with localcontext() as context:
        context.prec = 24
        raw, factor = Decimal(spec.b), Decimal.from_float(spec.f)
        for _ in range(MAX_STEPS - 1):
            if points[-1] >= spec.e:
                return points
            if spec.i is not None:
                value = points[-1] + spec.i
                if value > spec.e:
                    return points
            else:
                raw *= factor
                value = int(raw.to_integral_value(rounding="ROUND_CEILING"))
            if value >= 2**64:
                raise ValueError("HCCL range overflows uint64")
            if value > points[-1]:
                points.append(value)
        if points[-1] >= spec.e or spec.i is not None and spec.e - points[-1] < spec.i:
            return points
    raise ValueError("HCCL range exceeds one million expansion steps")


def unsupported(spec):
    if spec.op not in BINARIES:
        return "standard hccl_test has no AllToAllVWrite baseline"
    if spec.a == "ccu_sched" and spec.d == "bf16":
        return "legacy CCU HCCL baseline does not enable bf16"
    if spec.op in {"allreduce", "reducescatter"} and spec.d == "int8":
        return "legacy HCCL benchmark skips int8 reductions"
    return ""


def configure(args, environment, arguments, *, comparison=False):
    spec = test_options(arguments)
    if not comparison and (spec.alg or spec.query_stub):
        raise ValueError(
            "--alg/--query-stub apply only to the API path; choose --mode all"
        )
    if not comparison and spec.sync != "mpi":
        raise ValueError(
            "--sync device applies only to the API path; choose --mode all"
        )
    if not comparison and any(
        flag in getattr(args, "_argv", ()) for flag in ("--comm-only", "--ccu-probes")
    ):
        raise ValueError("API measurement/probe options do not apply to --mode hccl")
    if args.prepare_aicpu or args.prepare_ccu or args.vendor_root or args.records:
        raise ValueError(
            "HCCL baseline does not use API packages, vendors or API records"
        )
    args.hccl_spec = spec
    args.hccl_baseline = True
    args.native_backend = False
    args.native_profile = None
    args.native_profiling = False
    args.prepare_aicpu = args.prepare_ccu = args.analyze = args.ccu_probes = False
    args.measurement_mode = "full"
    args.vendor_root = None
    args.query_source = None
    args.cann_root = (
        Path(
            args.cann_root
            or environment.get("ASCEND_HOME_PATH")
            or environment.get("ASCEND_CANN_PACKAGE_PATH")
            or "/usr/local/Ascend/cann"
        )
        .expanduser()
        .resolve()
    )
    mpi = args.mpi_root or environment.get("MPI_HOME") or environment.get("MPI_PATH")
    found = shutil.which(args.mpirun, path=environment.get("PATH"))
    args.mpi_root = (
        Path(
            mpi
            or (Path(found).resolve().parent.parent if found else "/usr/local/mpich")
        )
        .expanduser()
        .resolve()
    )
    if args.mpirun == "mpirun":
        args.mpirun = str(args.mpi_root / "bin/mpirun")
    args.hccl_root = (
        Path(args.hccl_root or environment.get("HCCL_DIR") or args.cann_root)
        .expanduser()
        .resolve()
    )
    args.hccl_test_dir = (
        Path(
            args.hccl_test_dir
            or environment.get("HCCL_TEST_DIR")
            or os.environ.get("HCCL_TEST_DIR")
            or args.cann_root / "tools/hccl_test"
        )
        .expanduser()
        .resolve()
    )
    environment.update(
        ASCEND_HOME_PATH=str(args.cann_root),
        ASCEND_CANN_PACKAGE_PATH=str(args.cann_root),
        HCCL_DIR=str(args.hccl_root),
        MPI_HOME=str(args.mpi_root),
    )
    environment["PATH"] = (
        str(args.mpi_root / "bin") + ":" + environment.get("PATH", os.defpath)
    )
    environment["LD_LIBRARY_PATH"] = (
        ":".join(
            map(
                str,
                (
                    args.hccl_root / "lib64",
                    args.cann_root / "lib64",
                    args.mpi_root / "lib",
                    args.mpi_root / "lib64",
                ),
            )
        )
        + ":"
        + environment.get("LD_LIBRARY_PATH", "")
    )
    environment.update(
        HCCL_TEST_PROFILING="0" if args.no_profiling else "1",
        PROFILING_MODE="false",
        PROFILING_OPTIONS="",
    )
    environment.setdefault("HCCL_OP_RETRY_ENABLE", "L0:0, L1:0, L2:0")
    environment.setdefault("ASCEND_GLOBAL_LOG_LEVEL", "3")


def prepare(args, directory, environment):
    """The old build_hccl contract; no operator package is installed."""
    spec = args.hccl_spec
    target = args.hccl_test_dir / "bin" / BINARIES[spec.op]
    log = directory / "build/hccl.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    command = [
        "make",
        "-C",
        str(args.hccl_test_dir),
        "MPI_HOME=" + str(args.mpi_root),
        "ASCEND_DIR=" + str(args.cann_root),
    ]
    snapshot = log.parent / "bin" / target.name
    forced_rebuild = False
    build_env_signature = {
        "cann_root": str(args.cann_root),
        "mpi_root": str(args.mpi_root),
    }
    with ExitStack() as stack:
        has_makefile = (args.hccl_test_dir / "Makefile").is_file()
        writable = os.access(args.hccl_test_dir, os.W_OK)
        if not args.skip_build and has_makefile and writable:
            lock = stack.enter_context(
                (args.hccl_test_dir / ".asccomm-build.lock").open("a")
            )
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError as error:
                raise ValueError(
                    "another asccomm HCCL build owns " + str(args.hccl_test_dir)
                ) from error
            stamp_path = args.hccl_test_dir / ".asccomm-build-env.json"
            stamps = {}
            if stamp_path.is_file():
                try:
                    loaded = json.loads(stamp_path.read_text(encoding="utf-8"))
                    if isinstance(loaded, dict):
                        stamps = loaded
                except (OSError, ValueError):
                    stamps = {}
            previous = stamps.get(target.name)
            if (
                target.is_file()
                and previous is not None
                and previous != build_env_signature
            ):
                forced_rebuild = True
                command.append("-B")
                print(
                    "CANN/MPI path changed; forcing hccl_test rebuild (-B).",
                    flush=True,
                )
            command.append(BINARIES[spec.op])
            print("Building standard HCCL benchmark; log: " + str(log), flush=True)
            wrapped = [
                "bash",
                "--noprofile",
                "--norc",
                "-c",
                SDK_EXEC,
                "hccl-build",
                str(args.cann_root),
                "",
                "",
                *command,
            ]
            result = run_command(
                wrapped,
                timeout=args.backend_build_timeout,
                env={**os.environ, **environment},
            )
            log.write_text(result.stdout + result.stderr, encoding="utf-8")
            if result.returncode:
                raise ValueError("hccl_test build failed; see " + str(log))
            stamps[target.name] = build_env_signature
            try:
                save(stamp_path, stamps)
            except OSError:
                pass
        else:
            command.append(BINARIES[spec.op])
            if not args.skip_build and has_makefile and not writable:
                log.write_text(
                    "hccl_test directory is read-only; reusing existing binary: "
                    + str(target)
                    + "\n",
                    encoding="utf-8",
                )
            else:
                log.write_text("Reusing standard hccl_test binary.\n", encoding="utf-8")
        if not target.is_file() or not os.access(target, os.X_OK):
            if not args.skip_build and has_makefile and not writable:
                raise ValueError(
                    "hccl_test directory is not writable and prebuilt binary is missing: "
                    + str(target)
                    + " (set a writable HCCL_TEST_DIR or prebuild as owner)"
                )
            raise ValueError("missing executable standard HCCL test: " + str(target))
        # Every attempt uses the same archived binary, including skew retries.
        snapshot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(target, snapshot)
    fingerprint = hashlib.sha256(snapshot.read_bytes()).hexdigest()
    save(
        directory / "build/manifest.json",
        {
            "binary": str(target),
            "snapshot": str(snapshot),
            "sha256": fingerprint,
            "skip_build": args.skip_build,
            "forced_rebuild": forced_rebuild,
            "command": command,
        },
    )
    return snapshot


def verify_runtime(transport, hosts, args, binary, environment):
    """Reuse the old ldd preflight and compare selected SDK dependencies."""
    if sys.platform != "linux":
        return {"scope": "host_only_simulator", "nodes": []}
    probe = r"""
import hashlib, json, pathlib, subprocess, sys
result = subprocess.run(['ldd', sys.argv[1]], stdout=subprocess.PIPE,
    stderr=subprocess.STDOUT, text=True, check=False)
error = ''
if result.returncode:
    error = 'ldd exited {}: {}'.format(result.returncode, result.stdout.strip())
elif 'not found' in result.stdout:
    error = 'unresolved hccl_test runtime dependency: ' + result.stdout.strip()
libraries = {}
roots = [pathlib.Path(root).resolve() for root in sys.argv[2:]]
for line in result.stdout.splitlines():
    value = (line.partition('=>')[2] if '=>' in line else line).strip()
    value = value.split(' (', 1)[0].strip()
    if not value.startswith('/'):
        continue
    path = pathlib.Path(value).resolve()
    if any(path == root or root in path.parents for root in roots):
        libraries[str(path)] = hashlib.sha256(path.read_bytes()).hexdigest()
print(json.dumps(dict(libraries=libraries, ldd=result.stdout, error=error)))
"""
    nodes = []
    for index in range(len(hosts)):
        command = [
            "bash",
            "--noprofile",
            "--norc",
            "-c",
            SDK_EXEC,
            "hccl-dependency-check",
            str(args.cann_root),
            "",
            "",
            args.python,
            "-c",
            probe,
            str(binary),
            str(args.cann_root),
            str(args.hccl_root),
            str(args.mpi_root),
        ]
        result = transport.run(index, command, env=environment)
        value = json.loads(result.stdout.splitlines()[-1])
        if value.get("error"):
            raise ValueError(
                "HCCL dependency check failed on {}: {}".format(
                    hosts[index].name, value["error"]
                )
            )
        if nodes and value["libraries"] != nodes[0]["libraries"]:
            raise ValueError("HCCL/MPI SDK runtime dependencies differ across nodes")
        nodes.append(value)
    return {"scope": "selected_sdk_libraries", "nodes": nodes}


def command(spec, devices_per_node, points):
    dtype = "bfp16" if spec.d == "bf16" and spec.a == "aicpu_ts" else spec.d
    argv = [
        "-p",
        str(devices_per_node),
        "-b",
        str(points[0]),
        "-e",
        str(points[-1]),
        "-d",
        dtype,
        "-a",
        spec.a,
        "-w",
        str(spec.warmup),
        "-n",
        str(spec.iterations),
    ]
    if spec.i is not None:
        argv += ["-i", str(spec.i)]
    else:
        argv += ["-f", str(int(spec.f)) if spec.f.is_integer() else str(spec.f)]
    if spec.o != "sum":
        argv += ["-r", spec.o]
    return argv


def skew_values(case):
    metrics = case.get("metrics", {})
    values = {}
    for name, key in (("p95_us", "hccl_skew_p95_us"), ("max_us", "hccl_skew_max_us")):
        value = metrics.get(key)
        if (
            not isinstance(value, (int, float))
            or isinstance(value, bool)
            or not math.isfinite(value)
            or value < 0
        ):
            return None
        values[name] = value
    return values


def skew_is_abnormal(values, threshold):
    # Preserve the legacy anomaly definition; deciding whether another run
    # can help is a separate, per-size progress check below.
    return (
        values is not None
        and values["max_us"] > threshold
        and (values["max_us"] > 2 * values["p95_us"] or values["p95_us"] > threshold)
    )


def significant_skew_improvement(values, reference):
    if values is None or reference is None:
        return False
    return any(
        reference[field] - values[field]
        >= max(MIN_SKEW_IMPROVEMENT_US, MIN_SKEW_IMPROVEMENT_RATIO * reference[field])
        for field in ("p95_us", "max_us")
    )


def run_baseline(args, hosts, environment, run, cluster_factory, mpi_runner):
    from profiling.hccl_capture import analyze

    root, spec = args.output_dir, args.hccl_spec
    root.mkdir(parents=True, exist_ok=False)
    points = lengths(spec)
    context = {
        "op": spec.op,
        "engine": spec.a,
        "dtype": spec.d,
        "reduce": spec.o,
        "ranks": args.ranks,
        "devices_per_node": args.devices_per_node,
        "lengths": points,
        "warmup": spec.warmup,
        "iterations": spec.iterations,
    }
    save(root / "plan.json", context)
    reason = unsupported(spec)
    if reason:
        result = {
            "status": "UNSUPPORTED",
            "reason": reason,
            "cases": [],
            "options": context,
        }
        save(root / "summary.json", result)
        print("HCCL基线不适用：" + reason, flush=True)
        return result
    selected, attempts, groups = {}, [], []
    binary = None
    retry_enabled = (
        args.hccl_retry if args.hccl_retry is not None else spec.a == "aicpu_ts"
    )
    retry_enabled = retry_enabled or args.enable_multinode_skew_retry
    retry_policy = {
        "enabled": retry_enabled,
        "threshold_us": args.hccl_skew_threshold_us,
        "multinode": args.enable_multinode_skew_retry,
        "max_retries": MAX_RETRIES,
        "statistic": "worst_node_local_start_skew",
        "max_consecutive_no_improvement": MAX_NO_IMPROVEMENT,
        "minimum_relative_improvement": MIN_SKEW_IMPROVEMENT_RATIO,
        "minimum_absolute_improvement_us": MIN_SKEW_IMPROVEMENT_US,
    }
    retry_states = {}
    retry_audit = root / "skew_retries.json"
    save(retry_audit, {"policy": retry_policy, "entries": retry_states})
    try:
        prepared = getattr(args, "hccl_prepared_binaries", {})
        key = (
            str(args.hccl_test_dir),
            str(args.cann_root),
            str(args.hccl_root),
            str(args.mpi_root),
            spec.op,
        )
        binary = prepared.get(key)
        if binary is None:
            binary = prepare(args, root, environment)
            prepared[key] = binary
        else:
            save(
                root / "build/reuse.json",
                {
                    "binary": str(binary),
                    "sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
                },
            )
        # Nonintegral expansion differs across standard hccl_test releases;
        # use exact single points instead of guessing its float32 rounding.
        groups = (
            [points]
            if spec.f.is_integer() or spec.i is not None
            else [[p] for p in points]
        )
        pending = [(group, 0) for group in groups]
        while pending:
            group, attempt = pending.pop(0)
            child = copy.copy(args)
            child.test_mode = "api"
            child.output_dir = root / "attempts" / ("attempt_%04d" % len(attempts))
            child.executable = binary
            child.analyze = False
            print(
                "HCCL基线执行：op={} engine={} bytes={}..{} attempt={}".format(
                    spec.op, spec.a, group[0], group[-1], attempt
                ),
                flush=True,
            )
            code = run(
                child,
                hosts,
                dict(environment),
                command(spec, args.devices_per_node, group),
                cluster_factory=cluster_factory,
                mpi_runner=mpi_runner,
            )
            data = analyze(
                child.output_dir,
                context,
                group,
                profiling=not args.no_profiling,
                msprof=args.msprof,
                execution_code=code,
            )
            for case in data:
                if not case["performance_valid"]:
                    print(
                        "HCCL未取得有效性能：bytes={} {}".format(
                            case["requested_bytes"],
                            case.get(
                                "error",
                                "see "
                                + str(child.output_dir / "hccl_analysis/audit.json"),
                            ),
                        ),
                        file=sys.stderr,
                        flush=True,
                    )
                elif not args.no_profiling and not case["profiling_valid"]:
                    print(
                        "HCCL耗时和带宽已保留，profiling分析未通过：bytes={} audit={}".format(
                            case["requested_bytes"],
                            child.output_dir / "hccl_analysis/audit.json",
                        ),
                        file=sys.stderr,
                        flush=True,
                    )
            attempts.append(
                {
                    "directory": str(child.output_dir),
                    "attempt": attempt,
                    "returncode": code,
                    "cases": data,
                }
            )
            for case in data:
                point = case["requested_bytes"]
                previous = selected.get(point)

                # Same whole-attempt selection: prefer complete metrics, then
                # the lower within-node worst launch skew. Never mix attempts.
                def quality(c):
                    return (
                        c.get("performance_valid", False),
                        c.get("profiling_valid", False),
                        -c.get("metrics", {}).get("hccl_skew_max_us", math.inf),
                        -c.get("metrics", {}).get("hccl_skew_p95_us", math.inf),
                    )

                if previous is None or quality(case) > quality(previous):
                    selected[point] = case
                best = skew_values(selected[point])
                state = retry_states.setdefault(
                    str(point),
                    {
                        "requested_bytes": point,
                        "initial": best,
                        "progress_reference": best,
                        "consecutive_no_improvement": 0,
                        "history": [],
                        "stop_reason": None,
                    },
                )
                improved = attempt > 0 and significant_skew_improvement(
                    best, state["progress_reference"]
                )
                if attempt > 0:
                    if improved:
                        state["progress_reference"] = best
                        state["consecutive_no_improvement"] = 0
                    else:
                        state["consecutive_no_improvement"] += 1
                abnormal = skew_is_abnormal(best, args.hccl_skew_threshold_us)
                if not abnormal:
                    stop_reason = (
                        "no_skew_metrics"
                        if best is None
                        else "not_anomalous"
                        if attempt == 0
                        else "skew_resolved"
                    )
                elif not retry_enabled:
                    stop_reason = "retry_disabled"
                elif len(hosts) > 1 and not args.enable_multinode_skew_retry:
                    stop_reason = "multinode_retry_disabled"
                elif state["consecutive_no_improvement"] >= MAX_NO_IMPROVEMENT:
                    stop_reason = "no_significant_improvement"
                elif attempt >= MAX_RETRIES:
                    stop_reason = "attempt_limit"
                else:
                    stop_reason = None
                state.update(
                    best=best,
                    selected_source=selected[point].get("source"),
                    stop_reason=stop_reason,
                )
                state["history"].append(
                    {
                        "attempt": attempt,
                        "source": str(child.output_dir),
                        "observed": skew_values(case),
                        "selected": selected[point] is case,
                        "performance_valid": case.get("performance_valid", False),
                        "profiling_valid": case.get("profiling_valid", False),
                        "best": best,
                        "significant_improvement": improved,
                        "consecutive_no_improvement": state[
                            "consecutive_no_improvement"
                        ],
                        "decision": "retry" if stop_reason is None else "stop",
                        "stop_reason": stop_reason,
                    }
                )
                save(retry_audit, {"policy": retry_policy, "entries": retry_states})
                if attempt > 0:
                    observed = skew_values(case) or {}
                    displayed_best = best or {}
                    print(
                        "HCCL偏差重跑结果：bytes={} 本次p95/max(us)={}/{} 最佳p95/max(us)={}/{} 连续无明显改善={}".format(
                            point,
                            observed.get("p95_us", "-"),
                            observed.get("max_us", "-"),
                            displayed_best.get("p95_us", "-"),
                            displayed_best.get("max_us", "-"),
                            state["consecutive_no_improvement"],
                        ),
                        flush=True,
                    )
                if stop_reason is None:
                    pending.append(([point], attempt + 1))
                elif stop_reason == "no_significant_improvement":
                    print(
                        "停止HCCL偏差重跑：bytes={} 连续{}次无明显改善，保留最佳整组结果。".format(
                            point, state["consecutive_no_improvement"]
                        ),
                        flush=True,
                    )
        cases = [selected[p] for p in points]
        passed = all(
            c["performance_valid"] and (args.no_profiling or c["profiling_valid"])
            for c in cases
        )
        result = {
            "status": "PASS" if passed else "FAIL",
            "options": context,
            "cases": cases,
            "attempts": attempts,
        }
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        for state in retry_states.values():
            if state["stop_reason"] is None:
                state["stop_reason"] = "execution_or_analysis_error"
        save(retry_audit, {"policy": retry_policy, "entries": retry_states})
        result = {
            "status": "FAIL",
            "options": context,
            "cases": [selected[p] for p in points if p in selected],
            "attempts": attempts,
            "error": str(error),
        }
        print("HCCL基线失败：" + str(error), flush=True)
    present = {case["requested_bytes"] for case in result["cases"]}
    for point in points:
        if point not in present:
            result["cases"].append(
                {
                    "baseline_case_id": hashlib.sha256(
                        json.dumps([context, point], sort_keys=True).encode()
                    ).hexdigest(),
                    "requested_bytes": point,
                    "options": context,
                    "performance_valid": False,
                    "profiling_valid": False,
                    "metrics": {},
                    "source": str(root),
                    "error": result.get("error", "HCCL result missing"),
                    "shape_comparison": "unavailable",
                }
            )
    result["cases"].sort(key=lambda case: case["requested_bytes"])
    result["retry_policy"] = retry_policy
    result["skew_retry_audit"] = str(retry_audit)
    result["program"] = str(binary) if binary is not None else None
    result["data_groups"] = groups
    publish_result(root, result)
    return result


def publish_result(root, result):
    save(root / "summary.json", result)
    with (root / "results.jsonl").open("w", encoding="utf-8") as stream:
        for case in result["cases"]:
            stream.write(json.dumps(case, ensure_ascii=False, allow_nan=False) + "\n")


def render(root, result, api_csv=None):
    from hccl_comparison import render_comparison

    return render_comparison(root, result, api_csv)


def launch_modes(args, hosts, environment, arguments, cluster_factory, mpi_runner):
    import launch as launcher

    mode, root = args.test_mode, args.output_dir
    if mode == "all":
        baseline = copy.copy(args)
        baseline.prepare_aicpu = baseline.prepare_ccu = False
        baseline.vendor_root = baseline.records = None
        baseline_env = dict(args._user_environment)
        configure(baseline, baseline_env, arguments, comparison=True)
    else:
        baseline, baseline_env = copy.copy(args), dict(environment)
    baseline.output_dir = root / "hccl"
    points = lengths(baseline.hccl_spec)
    if args.dry_run:
        print(
            json.dumps(
                {
                    "mode": mode,
                    "output_dir": str(root),
                    "hccl": {
                        "executable": str(
                            baseline.hccl_test_dir
                            / "bin"
                            / BINARIES.get(baseline.hccl_spec.op, "unsupported")
                        ),
                        "arguments": command(
                            baseline.hccl_spec, args.devices_per_node, points
                        ),
                        "data_points": points,
                        "reason": unsupported(baseline.hccl_spec),
                    },
                    "api_requested": mode == "all",
                },
                ensure_ascii=False,
                indent=2,
            )
        )
        return 0
    root.mkdir(parents=True, exist_ok=False)
    print("Run directory: " + str(root), flush=True)
    save(
        root / "comparison_plan.json",
        {
            "mode": mode,
            "hccl_source": "hccl_api_test@aa635b3",
            "api_arguments": arguments if mode == "all" else [],
            "hosts": [h.name for h in hosts],
        },
    )
    result = run_baseline(
        baseline, hosts, baseline_env, launcher.launch, cluster_factory, mpi_runner
    )
    api_code, api_csv = 0, None
    api_error = None
    if mode == "all":
        api = copy.copy(args)
        api.test_mode = "api"
        api.output_dir = root / "api"
        try:
            api_code = launcher.launch(
                api,
                hosts,
                dict(environment),
                arguments,
                cluster_factory=cluster_factory,
                mpi_runner=mpi_runner,
            )
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            api_code, api_error = 1, str(error)
        api_csv = api.output_dir / "report/report.csv"
    if args.collect_alg and result.get("program"):
        from hccl_algorithms import collect_algorithms

        result["algorithm_collection"] = collect_algorithms(
            baseline,
            hosts,
            baseline_env,
            result,
            Path(result["program"]),
            result["data_groups"],
            launcher.launch,
            cluster_factory,
            mpi_runner,
        )
        publish_result(baseline.output_dir, result)
    report_error = None
    try:
        report = render(root, result, api_csv)
    except (OSError, ValueError, KeyError) as error:
        report_error = str(error)
        report = render(root, result)
        save(
            root / "report/comparison_error.json",
            {"error": report_error, "api_csv": str(api_csv)},
        )
    passed = (
        result["status"] == "PASS"
        or mode == "all"
        and result["status"] == "UNSUPPORTED"
    )
    passed = passed and api_code == 0 and report_error is None
    summary = {
        "mode": mode,
        "status": "PASS" if passed else "FAIL",
        "hccl_status": result["status"],
        "api_returncode": api_code if mode == "all" else None,
        "api_error": api_error,
        "report_error": report_error,
        "report": str(report),
    }
    save(root / "summary.json", summary)
    save(root / "report/summary.json", summary)
    summary_text_path = root / "report/summary.txt"
    if summary_text_path.is_file():
        print("Summary: " + str(summary_text_path), flush=True)
    console_log = root / "console.log"
    if console_log.is_file():
        print("Log: " + str(console_log), flush=True)
    print("Report: " + str(report), flush=True)
    return 0 if passed else 1
