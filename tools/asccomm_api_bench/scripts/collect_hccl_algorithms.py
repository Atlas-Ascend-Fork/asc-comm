#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

# Copied from hccl_api_test aa635b3; retain the legacy collection/parsing workflow.

"""Build hccl_test, collect DEBUG logs, and summarize selected algorithms."""

from __future__ import annotations

import argparse
import csv
from itertools import groupby
import math
import os
import re
import shlex
import shutil
import subprocess
import sys
import time
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from typing import Iterable, Sequence


DEFAULT_OPS = "allgather,reducescatter,allreduce,alltoall,alltoallv"
DEFAULT_NPUS = 8
DEFAULT_NPUS_PER_NODE = 8
DEFAULT_MIN_BYTES = 16
DEFAULT_MAX_BYTES = 1_073_741_824
DEFAULT_STEP_FACTOR = 2.0
DEFAULT_DTYPE = "fp16"
DEFAULT_ACCELERATOR = "aicpu_ts"
DEFAULT_MPICH_DIR = "/usr/local/mpich"
CALLS_PER_SIZE = 2  # one measured call and one result-check call
DEFAULT_LOG_WAIT_SECONDS = 10.0
LOG_POLL_INTERVAL_SECONDS = 0.5
RANK_WRAPPER = Path(__file__).resolve().with_name("run_mpi_rank_isolated.sh")

SUPPORTED_DTYPES = (
    "int8",
    "int16",
    "int32",
    "fp16",
    "fp32",
    "int64",
    "uint64",
    "uint8",
    "uint16",
    "uint32",
    "fp64",
    "bfp16",
    "int128",
    "hif8",
    "fp8e4m3",
    "fp8e5m2",
    "fp8e8m0",
)

SUPPORTED_ACCELERATORS = (
    "default",
    "aicpu_ts",
    "aiv",
    "aiv_only",
    "ccu_ms",
    "ccu_sched",
)

DTYPE_BYTE_SIZES: dict[str, int] = {
    "int8": 1,
    "uint8": 1,
    "hif8": 1,
    "fp8e4m3": 1,
    "fp8e5m2": 1,
    "fp8e8m0": 1,
    "int16": 2,
    "uint16": 2,
    "fp16": 2,
    "bf16": 2,
    "bfp16": 2,
    "int32": 4,
    "uint32": 4,
    "fp32": 4,
    "int64": 8,
    "uint64": 8,
    "fp64": 8,
    "int128": 16,
}

PER_SLICE_OPERATORS = frozenset({"AllGather", "ReduceScatter", "AllToAll", "AllToAllV"})

SUMMARY_HEADERS = ["算子类型", "数据类型", "数据量", "卡数", "hccl算法"]

PLOG_PID_RE = re.compile(r"^plog-(?P<pid>\d+)_.*\.log$")
RANK_RE = re.compile(
    r"Entry-HcclCommInitRootInfoConfig\s+V\w+:\s*"
    r"nRanks\[(?P<nranks>\d+)\],\s*rank\[(?P<rank>\d+)\]"
)
ALG_RANK_RE = re.compile(r"userRank\[(?P<rank>\d+)\]\s+rankSize\[(?P<nranks>\d+)\]")
DTYPE_CANONICAL_ALIASES: dict[str, str] = {
    "float16": "fp16",
    "fp16": "fp16",
    "float32": "fp32",
    "fp32": "fp32",
    "float64": "fp64",
    "fp64": "fp64",
    "bfloat16": "bf16",
    "bfp16": "bf16",
    "bf16": "bf16",
}


def _canonical_dtype(value: str | None) -> str | None:
    if not isinstance(value, str):
        return None
    normalized = value.strip().lower()
    if not normalized:
        return None
    return DTYPE_CANONICAL_ALIASES.get(normalized, normalized)


SELECTED_ALGORITHM_RE = re.compile(
    # HCCL_LOG_PRINT uses SYS_gettid here, not the plog file's process PID.
    r"\[(?P<tid>\d+)\]\s*(?:\[HCCL_ALG\]:\s*)?"
    r"op\[(?P<operator>[^\]]+)\]\s+"
    r"algName\[(?P<algorithm>[^\]]+)\]"
    r"(?:\s+engine\[(?P<engine>[^\]]+)\])?.*?"
    r"dataSize\[(?P<data_size>\d+)\]"
    r"(?:\s+data[Tt]ype\[(?P<data_type>[^\]]+)\])?"
)
DATA_TYPE_FIELD_RE = re.compile(r"\bdata[Tt]ype\[(?P<data_type>[^\]]+)\]")
RESOURCE_REUSE_ALGORITHM_RE = re.compile(
    r"\[(?P<tid>\d+)\]\s*\[HCCL_ALG\]:\s*"
    r"resourceReuse\[(?P<reuse>\d+)\]\s+"
    r"algName\[(?P<algorithm>[^\]]+)\]\s+"
    r"engine\[(?P<engine>[^\]]+)\]\s+"
    r"algTag\[(?P<alg_tag>[^\]]+)\]"
)
NEGOTIATION_COMM_RE = re.compile(r"commName\[[^\]]*_negotiation\]")
RESULT_ROW_RE = re.compile(r"^\s*(?P<size>\d+)\s*\|")


@dataclass(frozen=True)
class OperatorSpec:
    alias: str
    display_name: str
    binary: str
    build_target: str


OPERATORS = (
    OperatorSpec("allgather", "AllGather", "all_gather_test", "all_gather_test"),
    OperatorSpec(
        "reducescatter",
        "ReduceScatter",
        "reduce_scatter_test",
        "reduce_scatter_test",
    ),
    OperatorSpec("allreduce", "AllReduce", "all_reduce_test", "all_reduce_test"),
    OperatorSpec("alltoall", "AllToAll", "alltoall_test", "alltoall_test"),
    OperatorSpec("alltoallv", "AllToAllV", "alltoallv_test", "alltoallv_test"),
)
OPERATOR_BY_ALIAS = {operator.alias: operator for operator in OPERATORS}


class SetupError(RuntimeError):
    """Environment or build setup error."""


def default_mpi_root() -> str:
    helper = Path(__file__).resolve().with_name("benchmark_environment.sh")
    result = subprocess.run(
        ["bash", "-c", '. "$1"; hccl_test_mpi_root', "hccl-environment", str(helper)],
        capture_output=True,
        text=True,
        check=True,
    )
    return result.stdout.strip()


class AnalysisLogger:
    def __init__(self, path: Path) -> None:
        self.path = path
        self._stream = path.open("a", encoding="utf-8")

    def close(self) -> None:
        self._stream.close()

    def log(self, message: str) -> None:
        rendered = f"[collect-hccl-algorithms] {message}"
        print(rendered, flush=True)
        self._stream.write(rendered + "\n")
        self._stream.flush()


def parse_size(value: str) -> int:
    match = re.fullmatch(r"\s*(0[xX][0-9a-fA-F]+|\d+)\s*([kKmMgG]?)\s*", value)
    if match is None:
        raise argparse.ArgumentTypeError(
            f"invalid size {value!r}; use bytes or a K/M/G suffix"
        )
    number, suffix = match.groups()
    multiplier = {"": 1, "k": 1024, "m": 1024**2, "g": 1024**3}[suffix.lower()]
    result = int(number, 0) * multiplier
    if result <= 0:
        raise argparse.ArgumentTypeError("size must be greater than zero")
    return result


def positive_integer(value: str) -> int:
    try:
        result = int(value, 10)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"invalid positive integer {value!r}") from exc
    if result <= 0:
        raise argparse.ArgumentTypeError("value must be greater than zero")
    return result


def step_factor(value: str) -> float:
    try:
        result = float(value)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"invalid step factor {value!r}") from exc
    if not math.isfinite(result) or result <= 1.0:
        raise argparse.ArgumentTypeError("step factor must be greater than 1")
    return result


def normalize_ops(value: str) -> list[OperatorSpec]:
    normalized = "".join(value.lower().split())
    if not normalized:
        raise argparse.ArgumentTypeError("--ops must not be empty")

    selected: list[OperatorSpec] = []
    seen: set[str] = set()
    for item in normalized.split(","):
        if not item:
            raise argparse.ArgumentTypeError("--ops contains an empty item")
        operator = OPERATOR_BY_ALIAS.get(item)
        if operator is None:
            supported = ",".join(OPERATOR_BY_ALIAS)
            raise argparse.ArgumentTypeError(
                f"unsupported operator {item!r}; supported values: {supported}"
            )
        if item not in seen:
            selected.append(operator)
            seen.add(item)
    return selected


def canonical_choice(value: str, supported: Sequence[str], option: str) -> str:
    normalized = value.strip().lower()
    if normalized not in supported:
        raise argparse.ArgumentTypeError(
            f"unsupported {option} {value!r}; supported values: {','.join(supported)}"
        )
    return normalized


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        usage=(
            "%(prog)s [--ops OP1,OP2,...] [-n RANKS] [-p NPUS_PER_NODE] [-b MINBYTES] "
            "[-e MAXBYTES] [-f STEPFACTOR] [-d DATATYPE] [-a ACCELERATOR] "
            "[--hostfile FILE] "
            "[--mpich-dir DIR] [--log-wait-seconds SECONDS]"
        ),
        description=(
            "自动编译 hccl_test，以 DEBUG 日志级别运行指定集合通信算子，\n"
            "并输出每个数据量最终使用的 HCCL executor 算法。"
        ),
        epilog=(
            "使用示例：\n"
            "  # 使用全部默认参数采集五类算子\n"
            "  python3 scripts/collect_hccl_algorithms.py\n\n"
            "  # 只采集 AllReduce，使用 4 卡和 int8\n"
            "  python3 scripts/collect_hccl_algorithms.py "
            "--ops allreduce -n 4 -p 4 -d int8\n\n"
            "  # 采集多个算子的 CCU_SCHED 算法\n"
            "  python3 scripts/collect_hccl_algorithms.py "
            "--ops allgather,allreduce -a ccu_sched\n\n"
            "  # 指定 MPICH\n"
            "  python3 scripts/collect_hccl_algorithms.py "
            "--mpich-dir /opt/mpi/mpich\n\n"
            "  # 两机各8卡，共16 Rank（目录和二进制需在两机同路径可见）\n"
            "  python3 scripts/collect_hccl_algorithms.py -n 16 -p 8 "
            "--hostfile ./hostfile\n\n"
            "说明：\n"
            "  * --ops 大小写不敏感；逗号分隔；重复项只执行一次。\n"
            "  * -n 表示MPI总Rank数；-p表示每台机器的NPU数并原样传给hccl_test。\n"
            "  * -b/-e 接受字节数或 K/M/G 后缀；数据量按 factor 倍增。\n"
            "  * 测试固定使用 -w 0 -n 1 -c 1，每档包含正式执行和结果校验。\n"
            "  * 算法取自 debug/run plog 中带 dataSize 的最终选择记录，并校验同档两次\n"
            "    调用及解析范围内各 Rank 的算法一致性。\n"
            "  * 测试退出后最多等待 10 秒重试解析尚未落盘的日志；可用\n"
            "    --log-wait-seconds 调整，0 表示不重试，不会重复运行测试。\n"
            "  * 运行目录下生成 hccl_algorithm_<timestamp>/ 和同名 CSV；\n"
            "    CSV 列为：算子类型,数据类型,数据量,卡数,hccl算法。\n"
            "  * CANN 优先使用 ASCEND_HOME_PATH，其次 ASCEND_CANN_PACKAGE_PATH；\n"
            "    HCCL Test 路径读取 HCCL_TEST_DIR。MPI 使用 MPI_HOME、MPI_PATH\n"
            "    或已有默认安装，可通过 --mpich-dir 显式覆盖。\n"
            "  * 跨机前需关闭防火墙、配置SSH免密、设置HCCL_SOCKET_IFNAME，\n"
            "    并确保所有节点可访问相同绝对路径下的脚本和二进制。\n"
            "  * 跨机算法解析只读取启动节点的本地Rank日志，并校验本地\n"
            "    Rank之间的算法一致性，不要求汇聚远端日志。\n"
            "  * 脚本会设置 MPI_HOME/MPI_PATH，并将所选 MPI 的 bin/lib 前置到\n"
            "    PATH/LD_LIBRARY_PATH。\n"
            "  * 退出码：0=全部成功，1=部分算子执行或解析失败，\n"
            "    2=参数、环境或编译失败。"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--ops",
        default=DEFAULT_OPS,
        metavar="OP1,OP2,...",
        help=f"待采集算子，逗号分隔（默认：{DEFAULT_OPS}）",
    )
    parser.add_argument(
        "-n",
        "--ranks",
        dest="npus",
        type=positive_integer,
        default=DEFAULT_NPUS,
        help=f"MPI总Rank数（默认：{DEFAULT_NPUS}）",
    )
    parser.add_argument(
        "-p",
        "--npus-per-node",
        type=positive_integer,
        default=DEFAULT_NPUS_PER_NODE,
        metavar="N",
        help=f"每台机器的NPU数（默认：{DEFAULT_NPUS_PER_NODE}）",
    )
    parser.add_argument(
        "--hostfile",
        metavar="FILE",
        help="MPICH Hostfile；跨机场景必填，例如两行host:8",
    )
    parser.add_argument(
        "-b",
        "--minbytes",
        type=parse_size,
        default=DEFAULT_MIN_BYTES,
        help=f"最小数据量，支持 K/M/G 后缀（默认：{DEFAULT_MIN_BYTES}）",
    )
    parser.add_argument(
        "-e",
        "--maxbytes",
        type=parse_size,
        default=DEFAULT_MAX_BYTES,
        help=f"最大数据量，支持 K/M/G 后缀（默认：{DEFAULT_MAX_BYTES}）",
    )
    parser.add_argument(
        "-f",
        "--stepfactor",
        type=step_factor,
        default=DEFAULT_STEP_FACTOR,
        help=f"数据量倍增因子，必须大于 1（默认：{DEFAULT_STEP_FACTOR:g}）",
    )
    parser.add_argument(
        "-d",
        "--datatype",
        default=DEFAULT_DTYPE,
        help=f"传给 hccl_test 的数据类型（默认：{DEFAULT_DTYPE}）",
    )
    parser.add_argument(
        "-a",
        "--accelerator",
        default=DEFAULT_ACCELERATOR,
        help=f"传给 hccl_test 的执行模式（默认：{DEFAULT_ACCELERATOR}）",
    )
    parser.add_argument(
        "--mpich-dir",
        default=default_mpi_root(),
        metavar="DIR",
        help=(
            "MPI 安装根目录；优先 MPI_HOME、MPI_PATH，其次已有 "
            "/usr/local/mpich 或 /usr/local/mpi/mpich，兜底 /usr/local/mpich"
        ),
    )
    parser.add_argument(
        "--log-wait-seconds",
        type=float,
        default=DEFAULT_LOG_WAIT_SECONDS,
        metavar="SECONDS",
        help="测试退出后等待日志完整的最长秒数，0 表示不重试（默认：10）",
    )
    arguments = parser.parse_args(argv)

    try:
        arguments.operators = normalize_ops(arguments.ops)
        arguments.datatype = canonical_choice(
            arguments.datatype, SUPPORTED_DTYPES, "datatype"
        )
        arguments.accelerator = canonical_choice(
            arguments.accelerator, SUPPORTED_ACCELERATORS, "accelerator"
        )
    except argparse.ArgumentTypeError as exc:
        parser.error(str(exc))

    if arguments.maxbytes < arguments.minbytes:
        parser.error("maxbytes must be greater than or equal to minbytes")
    if arguments.npus % arguments.npus_per_node != 0:
        parser.error("ranks must be divisible by npus-per-node")
    if arguments.npus > arguments.npus_per_node and not arguments.hostfile:
        parser.error("--hostfile is required for a multi-node run")
    if not math.isfinite(arguments.log_wait_seconds) or arguments.log_wait_seconds < 0:
        parser.error("--log-wait-seconds must be finite and greater than or equal to 0")
    return arguments


def parse_hostfile(path: Path, npus_per_node: int) -> list[tuple[str, int]]:
    if not path.is_file():
        raise SetupError(f"hostfile not found: {path}")
    entries: list[tuple[str, int]] = []
    pattern = re.compile(r"([^\s:]+)(?::(\d+)|\s+slots=(\d+))?")
    for line_number, raw_line in enumerate(
        path.read_text(encoding="utf-8").splitlines(), 1
    ):
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        match = pattern.fullmatch(line)
        if match is None:
            raise SetupError(f"unsupported hostfile line {line_number}: {raw_line!r}")
        slots = int(match.group(2) or match.group(3) or npus_per_node)
        if slots != npus_per_node:
            raise SetupError(
                f"hostfile line {line_number} declares {slots} slots; "
                f"expected {npus_per_node}"
            )
        entries.append((match.group(1), slots))
    if not entries:
        raise SetupError("hostfile contains no hosts")
    return entries


def source_environment(script_path: Path, environment: dict[str, str]) -> None:
    command = [
        "bash",
        "-c",
        'source "$1" >/dev/null 2>&1 && env -0',
        "bash",
        str(script_path),
    ]
    completed = subprocess.run(
        command,
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if completed.returncode != 0:
        detail = completed.stderr.decode("utf-8", errors="replace").strip()
        raise SetupError(f"failed to source {script_path}: {detail}")
    for item in completed.stdout.split(b"\0"):
        if not item or b"=" not in item:
            continue
        key, value = item.split(b"=", 1)
        environment[os.fsdecode(key)] = os.fsdecode(value)


def append_environment_path(environment: dict[str, str], name: str, path: Path) -> None:
    value = str(path)
    entries = [item for item in environment.get(name, "").split(os.pathsep) if item]
    if value not in entries:
        entries.append(value)
    environment[name] = os.pathsep.join(entries)


def prepend_environment_path(
    environment: dict[str, str], name: str, path: Path
) -> None:
    value = str(path)
    entries = [
        item
        for item in environment.get(name, "").split(os.pathsep)
        if item and item != value
    ]
    environment[name] = os.pathsep.join([value, *entries])


def resolve_environment(
    arguments: argparse.Namespace,
) -> tuple[dict[str, str], Path, Path, Path, Path]:
    environment = os.environ.copy()
    if not (
        environment.get("ASCEND_HOME_PATH")
        or environment.get("ASCEND_CANN_PACKAGE_PATH")
    ):
        set_env_path = Path("/usr/local/Ascend/cann/set_env.sh")
        if not set_env_path.is_file():
            raise SetupError(
                "ASCEND_HOME_PATH and ASCEND_CANN_PACKAGE_PATH are unset and "
                "/usr/local/Ascend/cann/set_env.sh does not exist"
            )
        source_environment(set_env_path, environment)

    home = environment.get("ASCEND_HOME_PATH")
    package = environment.get("ASCEND_CANN_PACKAGE_PATH")
    if (
        home
        and package
        and Path(home).expanduser().resolve() != Path(package).expanduser().resolve()
    ):
        print(
            f"[WARNING] ASCEND_HOME_PATH={home} differs from "
            f"ASCEND_CANN_PACKAGE_PATH={package}; using ASCEND_HOME_PATH for build and run.",
            file=sys.stderr,
        )
    ascend_home_value = home or package
    if not ascend_home_value:
        raise SetupError(
            "CANN environment did not set ASCEND_HOME_PATH or ASCEND_CANN_PACKAGE_PATH"
        )
    ascend_home = Path(ascend_home_value).expanduser().resolve()
    if not ascend_home.is_dir():
        raise SetupError(f"invalid ASCEND_HOME_PATH: {ascend_home}")
    environment["ASCEND_HOME_PATH"] = str(ascend_home)
    environment["ASCEND_CANN_PACKAGE_PATH"] = str(ascend_home)

    hccl_test_root = Path(
        environment.get("HCCL_TEST_DIR", str(ascend_home / "tools" / "hccl_test"))
    )
    if not (hccl_test_root / "Makefile").is_file():
        raise SetupError(f"hccl_test Makefile not found under {hccl_test_root}")

    mpi_root = Path(arguments.mpich_dir).expanduser()
    mpirun = mpi_root / "bin" / "mpirun"
    if not mpirun.is_file() or not os.access(mpirun, os.X_OK):
        raise SetupError(f"MPICH mpirun is not executable: {mpirun}")
    if not (mpi_root / "include").is_dir():
        raise SetupError(f"MPICH include directory not found: {mpi_root / 'include'}")
    if not (mpi_root / "lib").is_dir():
        raise SetupError(f"MPICH library directory not found: {mpi_root / 'lib'}")

    environment["MPI_PATH"] = str(mpi_root)
    environment["MPI_HOME"] = str(mpi_root)
    prepend_environment_path(environment, "PATH", mpi_root / "bin")
    prepend_environment_path(environment, "LD_LIBRARY_PATH", mpi_root / "lib")

    hostfile: Path | None = None
    if arguments.hostfile:
        hostfile = Path(arguments.hostfile).expanduser().resolve()
        entries = parse_hostfile(hostfile, arguments.npus_per_node)
        total_slots = sum(slots for _, slots in entries)
        if total_slots != arguments.npus:
            raise SetupError(
                f"hostfile provides {total_slots} slots, but -n/--ranks is "
                f"{arguments.npus}"
            )
    if arguments.npus > arguments.npus_per_node and hostfile is None:
        raise SetupError("--hostfile is required for a multi-node run")
    if not RANK_WRAPPER.is_file() or not os.access(RANK_WRAPPER, os.X_OK):
        raise SetupError(f"MPI rank wrapper is not executable: {RANK_WRAPPER}")

    make_binary = shutil.which("make", path=environment.get("PATH"))
    if make_binary is None:
        raise SetupError("make was not found in PATH")
    arguments.resolved_hostfile = hostfile
    return environment, ascend_home, hccl_test_root, mpi_root, Path(make_binary)


def run_and_tee(
    command: Sequence[str],
    *,
    cwd: Path,
    environment: dict[str, str],
    output_path: Path,
) -> int:
    with output_path.open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            list(command),
            cwd=cwd,
            env=environment,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        assert process.stdout is not None
        for line in process.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
            output.write(line)
            output.flush()
        return process.wait()


def parse_stdout_sizes(path: Path) -> list[int]:
    sizes: list[int] = []
    with path.open("r", encoding="utf-8", errors="replace") as stream:
        for line in stream:
            match = RESULT_ROW_RE.match(line)
            if match is not None:
                sizes.append(int(match.group("size")))
    if not sizes:
        raise ValueError(f"no hccl_test result rows found in {path}")
    if any(current <= previous for previous, current in zip(sizes, sizes[1:])):
        raise ValueError(f"data sizes are not strictly increasing in {path}: {sizes}")
    return sizes


def log_node_scope(path: Path, root: Path) -> str:
    try:
        parts = path.relative_to(root).parts
    except ValueError:
        return ""
    if "nodes" in parts:
        index = parts.index("nodes")
        if index + 1 < len(parts):
            return parts[index + 1]
    return ""


def group_plogs_by_pid(root: Path, level: str) -> dict[tuple[str, int], list[Path]]:
    result: dict[tuple[str, int], list[Path]] = defaultdict(list)
    for path in sorted(root.rglob(f"{level}/plog/plog-*.log")):
        match = PLOG_PID_RE.match(path.name)
        if match is not None:
            result[(log_node_scope(path, root), int(match.group("pid")))].append(path)
    return dict(result)


def extract_rank(paths: Iterable[Path], expected_ranks: int) -> int:
    ranks: set[int] = set()
    alg_ranks: set[int] = set()
    for path in paths:
        with path.open("r", encoding="utf-8", errors="replace") as stream:
            for line in stream:
                match = RANK_RE.search(line)
                if match is not None:
                    if int(match.group("nranks")) != expected_ranks:
                        raise ValueError(
                            f"{path} reports nRanks={match.group('nranks')}, "
                            f"expected {expected_ranks}"
                        )
                    ranks.add(int(match.group("rank")))
                    continue
                if NEGOTIATION_COMM_RE.search(line) is not None:
                    continue
                alg_match = ALG_RANK_RE.search(line)
                if (
                    alg_match is not None
                    and int(alg_match.group("nranks")) == expected_ranks
                ):
                    alg_ranks.add(int(alg_match.group("rank")))
    found = ranks or alg_ranks
    if len(found) != 1:
        raise ValueError(f"expected one rank in run plog, found {sorted(found)}")
    return next(iter(found))


def _resource_reuse_matches_operator(
    operator_name: str | None, alg_tag: str, algorithm: str
) -> bool:
    if operator_name is None:
        return True
    target = operator_name.lower()
    tag_lower = alg_tag.lower()
    if tag_lower.startswith(target + "_") or ("_" + target + "_") in tag_lower:
        return True
    other_ops = {
        op.display_name.lower() for op in OPERATORS if op.display_name.lower() != target
    }
    if any(
        tag_lower.startswith(other + "_") or ("_" + other + "_") in tag_lower
        for other in other_ops
    ):
        return False
    return target in tag_lower or target in algorithm.lower()


def extract_algorithms(
    paths: Iterable[Path],
    operator_name: str | None = None,
    dtype: str | None = None,
) -> list[tuple[int | None, str]]:
    algorithms: list[tuple[int | None, str]] = []
    fallback: list[tuple[int | None, str]] = []
    expected_dtype = _canonical_dtype(dtype)
    for path in paths:
        with path.open("r", encoding="utf-8", errors="replace") as stream:
            for line in stream:
                # CCU fallback can issue an extra AllGather for parameter
                # negotiation; it is not one of the benchmark's calls.
                if NEGOTIATION_COMM_RE.search(line):
                    continue
                match = SELECTED_ALGORITHM_RE.search(line)
                if match is not None:
                    if (
                        operator_name is None
                        or match.group("operator") == operator_name
                    ):
                        raw_dtype = match.group("data_type")
                        if raw_dtype is None:
                            dt_match = DATA_TYPE_FIELD_RE.search(line)
                            raw_dtype = (
                                dt_match.group("data_type")
                                if dt_match is not None
                                else None
                            )
                        if (
                            expected_dtype is not None
                            and raw_dtype is not None
                            and _canonical_dtype(raw_dtype) != expected_dtype
                        ):
                            continue
                        algorithms.append(
                            (int(match.group("data_size")), match.group("algorithm"))
                        )
                    continue
                reuse_match = RESOURCE_REUSE_ALGORITHM_RE.search(line)
                if (
                    reuse_match is not None
                    and "_negotiation" not in reuse_match["alg_tag"]
                    and _resource_reuse_matches_operator(
                        operator_name,
                        reuse_match.group("alg_tag"),
                        reuse_match.group("algorithm"),
                    )
                ):
                    fallback.append((None, reuse_match.group("algorithm")))
    return algorithms or fallback


def _expected_selector_bytes(
    size: int,
    allow_slice: bool,
    ranks: int | None,
    dtype_size: int | None,
) -> tuple[set[int], int | None, bool]:
    """Return (valid_total_bytes, valid_slice_bytes, alignment_insensitive)."""
    if dtype_size is None:
        if allow_slice and ranks is not None and ranks > 0:
            insensitive = size % ranks == 0
            slice_val = size // ranks if insensitive else None
            return {size}, slice_val, insensitive
        return {size}, None, True

    if allow_slice and ranks is not None and ranks > 0:
        unit = ranks * dtype_size
        insensitive = size % unit == 0
        aligned_slice = ((max(size, ranks) + unit - 1) // unit) * dtype_size
        aligned_total = aligned_slice * ranks
        return {size, aligned_total}, aligned_slice, insensitive

    insensitive = size % dtype_size == 0
    aligned_total = ((size + dtype_size - 1) // dtype_size) * dtype_size
    return {size, aligned_total}, None, insensitive


def _resolve_selector_convention(
    observed: Sequence[int | None],
    sizes: Sequence[int],
    operator_name: str | None,
    ranks: int | None,
    dtype: str | None = None,
) -> tuple[str | None, list[bool]]:
    """Lock a single byte convention across alignment-insensitive points.

    Returns (convention, per_point_valid). A convention switch on any point
    invalidates the entire batch; a local anomaly matching neither convention
    invalidates only that point.
    """
    if not sizes or len(observed) != len(sizes):
        return None, [False] * len(sizes)
    if list(observed) == list(sizes):
        return "total", [True] * len(sizes)

    allow_slice = bool(
        operator_name in PER_SLICE_OPERATORS and ranks is not None and ranks > 0
    )
    dtype_size = DTYPE_BYTE_SIZES.get(dtype.lower()) if isinstance(dtype, str) else None

    matches_total: list[bool] = []
    matches_slice: list[bool] = []
    insensitive_indices: list[int] = []
    for index, (raw, size) in enumerate(zip(observed, sizes)):
        total_set, slice_val, insensitive = _expected_selector_bytes(
            size, allow_slice, ranks, dtype_size
        )
        matches_total.append(raw is not None and raw in total_set)
        matches_slice.append(
            allow_slice
            and raw is not None
            and slice_val is not None
            and raw == slice_val
        )
        if insensitive:
            insensitive_indices.append(index)

    if not insensitive_indices:
        return None, [False] * len(sizes)

    all_insens_total = all(matches_total[i] for i in insensitive_indices)
    all_insens_slice = allow_slice and all(
        matches_slice[i] for i in insensitive_indices
    )
    if all_insens_total:
        convention = "total"
    elif all_insens_slice:
        convention = "per_slice"
    else:
        return None, [False] * len(sizes)

    primary = matches_total if convention == "total" else matches_slice
    other = matches_slice if convention == "total" else matches_total
    for index in range(len(sizes)):
        if not primary[index] and other[index]:
            return None, [False] * len(sizes)
    return convention, primary


def matches_selector_sizes(
    observed: Sequence[int | None],
    sizes: Sequence[int],
    operator_name: str | None,
    ranks: int | None,
    dtype: str | None = None,
) -> bool:
    """Match a whole ordered plan in a single byte convention."""
    convention, matched = _resolve_selector_convention(
        observed, sizes, operator_name, ranks, dtype=dtype
    )
    return convention is not None and all(matched)


def _dedup_expected_groups(
    expected_values: Sequence[int | None],
) -> tuple[list[int], list[list[int]]] | None:
    """Collapse consecutive equal expected sizes into (distinct_values, index_groups)."""
    distinct: list[int] = []
    groups: list[list[int]] = []
    for index, value in enumerate(expected_values):
        if value is None:
            return None
        if distinct and distinct[-1] == value:
            groups[-1].append(index)
        else:
            distinct.append(value)
            groups.append([index])
    return distinct, groups


def _match_subsequence_for_seq(
    observed: Sequence[int | None],
    mapped: Sequence[str | None],
    expected_seq: Sequence[int | None],
    insensitive_flags: Sequence[bool],
) -> list[str | None] | None:
    """Match observed distinct sizes as a strict ordered subsequence of dedup expected_seq."""
    dedup = _dedup_expected_groups(expected_seq)
    if dedup is None:
        return None
    distinct, groups = dedup
    if len(set(distinct)) != len(distinct) or len(observed) > len(distinct):
        return None
    exp_to_group = {val: idx for idx, val in enumerate(distinct)}
    matched_groups: list[int] = []
    prev_group = -1
    for obs in observed:
        if obs is None:
            return None
        group_idx = exp_to_group.get(obs)
        if group_idx is None or group_idx <= prev_group:
            return None
        matched_groups.append(group_idx)
        prev_group = group_idx
    if not any(insensitive_flags[i] for g in matched_groups for i in groups[g]):
        return None
    expanded: list[str | None] = [None] * len(expected_seq)
    for name, group_idx in zip(mapped, matched_groups):
        for idx in groups[group_idx]:
            expanded[idx] = name
    return expanded


def _match_ordered_subsequence(
    observed: Sequence[int | None],
    mapped: Sequence[str | None],
    sizes: Sequence[int],
    operator_name: str | None,
    ranks: int | None,
    dtype: str | None = None,
) -> list[str | None] | None:
    """Attribute by exact dataSize order when sizes collapse (cache hit) or drop out.

    Handles both:
    - resourceReuse cache hits (e.g. 8B and 16B both align to 2B/rank and emit
      only one selector record -> 17 observed records for 18 sizes);
    - genuinely missing sizes (e.g. first size emitted no selector record ->
      missing size stays None while remaining matched sizes are preserved).

    Requires a single unambiguous convention (per_slice vs total) locked by at
    least one alignment-insensitive point. Ambiguous matches (where observed
    could fit both total and per_slice) are rejected.
    """
    if not sizes or not observed or len(observed) >= len(sizes):
        return None
    allow_slice = bool(
        operator_name in PER_SLICE_OPERATORS and ranks is not None and ranks > 0
    )
    dtype_size = DTYPE_BYTE_SIZES.get(dtype.lower()) if isinstance(dtype, str) else None
    slice_seq: list[int | None] = []
    total_aligned_seq: list[int | None] = []
    total_raw_seq: list[int | None] = []
    insensitive_flags: list[bool] = []
    for size in sizes:
        total_set, slice_val, insensitive = _expected_selector_bytes(
            size, allow_slice, ranks, dtype_size
        )
        slice_seq.append(slice_val)
        total_aligned_seq.append(max(total_set))
        total_raw_seq.append(size)
        insensitive_flags.append(insensitive)

    matched_by_convention: dict[str, list[str | None]] = {}
    if allow_slice:
        slice_match = _match_subsequence_for_seq(
            observed, mapped, slice_seq, insensitive_flags
        )
        if slice_match is not None:
            matched_by_convention["per_slice"] = slice_match

    total_candidates: list[list[str | None]] = []
    aligned_match = _match_subsequence_for_seq(
        observed, mapped, total_aligned_seq, insensitive_flags
    )
    if aligned_match is not None:
        total_candidates.append(aligned_match)
    if total_raw_seq != total_aligned_seq:
        raw_match = _match_subsequence_for_seq(
            observed, mapped, total_raw_seq, insensitive_flags
        )
        if raw_match is not None:
            total_candidates.append(raw_match)
    if len(total_candidates) == 1:
        matched_by_convention["total"] = total_candidates[0]
    elif len(total_candidates) == 2:
        aligned_res, raw_res = total_candidates
        matched_by_convention["total"] = [
            a if a == b else None for a, b in zip(aligned_res, raw_res)
        ]

    if len(matched_by_convention) != 1:
        return None
    return next(iter(matched_by_convention.values()))


def _map_rank_algorithms(
    records: Sequence[tuple[int | None, str]],
    sizes: Sequence[int],
    operator_name: str | None = None,
    ranks: int | None = None,
    dtype: str | None = None,
) -> list[str | None]:
    """Validate every input size before attributing the selectors to the plan."""
    missing = [None] * len(sizes)
    if not records or not sizes:
        return missing
    if all(size is None for size, _ in records):
        # A partial resourceReuse log has no size keys. With multiple points,
        # N records can just be the first half of the checked 2N-call run.
        if len(records) == len(sizes) == 1:
            return [records[0][1]]
        if len(records) != len(sizes) * CALLS_PER_SIZE:
            return missing
        return [
            records[start][1] if records[start] == records[start + 1] else None
            for start in range(0, len(records), CALLS_PER_SIZE)
        ]

    grouped_observed, grouped_mapped = [], []
    for size, group in groupby(records, key=lambda item: item[0]):
        names = [name for _, name in group]
        grouped_observed.append(size)
        grouped_mapped.append(
            names[0] if len(names) <= CALLS_PER_SIZE and len(set(names)) == 1 else None
        )

    observed, mapped = grouped_observed, grouped_mapped
    if len(observed) != len(sizes):
        # Adjacent small sizes (e.g. 16B and 32B on 16P fp16) can align to the
        # same per-slice byte length and collapse under groupby; try exact
        # fixed-stride pairing first when record count matches 2N or N.
        if len(records) == len(sizes) * CALLS_PER_SIZE:
            observed = []
            mapped = []
            for start in range(0, len(records), CALLS_PER_SIZE):
                first_size, first_name = records[start]
                second_size, second_name = records[start + 1]
                if first_size == second_size:
                    observed.append(first_size)
                    mapped.append(first_name if first_name == second_name else None)
                else:
                    observed.append(None)
                    mapped.append(None)
        elif len(records) == len(sizes):
            observed = [size for size, _ in records]
            mapped = [name for _, name in records]

    convention, matched = _resolve_selector_convention(
        observed, sizes, operator_name, ranks, dtype=dtype
    )
    if convention is not None:
        return [name if ok else None for name, ok in zip(mapped, matched)]

    subseq = _match_ordered_subsequence(
        grouped_observed, grouped_mapped, sizes, operator_name, ranks, dtype=dtype
    )
    if subseq is not None:
        return subseq
    return missing


def _checked_pairs(records, sizes, rank, issues):
    """Verify the standalone collector's fixed measured/check call sequence.

    Its sizes come from hccl_test stdout. Older selectors use internal input
    units, so require the same positive scale across every measured point and
    the exact same input size and executor again on each check call.
    """
    mapped = []
    scale = None
    previous = 0
    for index, size in enumerate(sizes):
        start = index * CALLS_PER_SIZE
        raw, name = records[start]
        if raw is None or raw <= previous:
            return [None] * len(sizes)
        previous = raw
        if records[start] != records[start + 1]:
            issues.append(
                f"data size {size}, rank {rank}: measured/check selection "
                "differs (dataSize/algorithm)"
            )
            mapped.append(None)
            continue
        units, remainder = divmod(size, raw)
        if remainder or units == 0 or (scale is not None and units != scale):
            return [None] * len(sizes)
        scale = units
        mapped.append(name)
    return mapped


def parse_operator_algorithms(
    logs_root: Path,
    sizes: Sequence[int],
    expected_ranks: int,
    required_rank_ids: Iterable[int] | None = None,
    operator_name: str | None = None,
    dtype: str | None = None,
) -> tuple[list[str | None], list[str]]:
    issues: list[str] = []
    required_ranks = (
        set(range(expected_ranks))
        if required_rank_ids is None
        else set(required_rank_ids)
    )
    if not required_ranks or not required_ranks.issubset(range(expected_ranks)):
        raise ValueError(
            f"required rank set {sorted(required_ranks)} is invalid for "
            f"communicator size {expected_ranks}"
        )
    debug_by_pid = group_plogs_by_pid(logs_root, "debug")
    run_by_pid = group_plogs_by_pid(logs_root, "run")
    pid_algorithms: dict[tuple[str, int], list[tuple[int | None, str]]] = {}
    for process_key in sorted(debug_by_pid.keys() | run_by_pid.keys()):
        # HCCL_CONFIG_INFO sends selection records to RUN instead of DEBUG
        # when ALG logging is enabled. Keep process ownership from filenames;
        # the number in each record identifies its thread, not its process.
        paths = sorted(
            debug_by_pid.get(process_key, []) + run_by_pid.get(process_key, []),
            key=lambda path: path.name,
        )
        algorithms = extract_algorithms(paths, operator_name=operator_name, dtype=dtype)
        if algorithms:
            pid_algorithms[process_key] = algorithms

    algorithms_by_rank: dict[int, list[str | None]] = {}
    invalid_all = False
    for process_key, algorithms in sorted(pid_algorithms.items()):
        node_scope, pid = process_key
        try:
            rank_paths = sorted(
                run_by_pid.get(process_key, []) + debug_by_pid.get(process_key, []),
                key=lambda path: path.name,
            )
            rank = extract_rank(rank_paths, expected_ranks)
        except ValueError as exc:
            issues.append(f"node {node_scope or '<local>'} PID {pid}: {exc}")
            invalid_all = True
            continue
        if rank not in required_ranks:
            continue
        if rank in algorithms_by_rank:
            issues.append(f"rank {rank} is associated with multiple PIDs")
            invalid_all = True
            continue
        expected_records = len(sizes) * CALLS_PER_SIZE
        if len(algorithms) == expected_records and algorithms[0][0] is not None:
            mapped = _checked_pairs(algorithms, sizes, rank, issues)
        else:
            mapped = _map_rank_algorithms(
                algorithms, sizes, operator_name, expected_ranks, dtype=dtype
            )
        if all(value is None for value in mapped):
            issues.append(
                f"rank {rank} has {len(algorithms)} selected algorithm records, "
                f"expected {expected_records} measured/check records or one selector "
                f"per size; dataSize counts: "
                f"{dict(sorted(Counter(size for size, _ in algorithms).items()))}"
            )
        algorithms_by_rank[rank] = mapped

    if len(algorithms_by_rank) != len(required_ranks):
        issues.append(
            f"found {len(algorithms_by_rank)} algorithm-producing PIDs for "
            f"required ranks, expected {len(required_ranks)}"
        )
        invalid_all = True
    if set(algorithms_by_rank) != required_ranks:
        issues.append(
            f"rank set is {sorted(algorithms_by_rank)}, "
            f"expected {sorted(required_ranks)}"
        )
        invalid_all = True
    if invalid_all:
        return [None] * len(sizes), issues

    resolved: list[str | None] = []
    for size_index, size in enumerate(sizes):
        rank_values = {
            rank: mapped[size_index]
            for rank, mapped in sorted(algorithms_by_rank.items())
            if mapped[size_index] is not None
        }
        if len(rank_values) != len(required_ranks):
            issues.append(
                f"data size {size}: missing or conflicting selection on one or more ranks"
            )
            resolved.append(None)
            continue
        unique_algorithms = set(rank_values.values())
        if len(unique_algorithms) != 1:
            issues.append(
                f"data size {size}: algorithms differ across ranks: {rank_values}"
            )
            resolved.append(None)
            continue
        resolved.append(next(iter(unique_algorithms)))
    return resolved, issues


def plog_snapshot(root: Path) -> tuple[tuple[Path, int, int, int], ...]:
    """Detect new/rotated/appended logs without rereading unchanged contents."""
    files: list[tuple[Path, int, int, int]] = []
    for level in ("debug", "run"):
        for path in sorted(root.rglob(f"{level}/plog/plog-*.log")):
            try:
                stat = path.stat()
            except FileNotFoundError:
                # A logger can rotate a file between glob and stat.
                continue
            files.append((path, stat.st_ino, stat.st_size, stat.st_mtime_ns))
    return tuple(files)


def wait_for_operator_algorithms(
    logs_root: Path,
    sizes: Sequence[int],
    expected_ranks: int,
    required_rank_ids: Iterable[int] | None = None,
    operator_name: str | None = None,
    *,
    timeout: float = DEFAULT_LOG_WAIT_SECONDS,
    logger: AnalysisLogger | None = None,
    parser=None,
) -> tuple[list[str | None], list[str]]:
    """Retry incomplete log snapshots; never rerun the benchmark or guess names."""
    # Callers may pass a generator; retries need the same required rank set.
    required_ranks = None if required_rank_ids is None else tuple(required_rank_ids)
    deadline = time.monotonic() + timeout
    previous_snapshot = None
    resolved: list[str | None] = [None] * len(sizes)
    issues: list[str] = []
    waiting_logged = False
    while True:
        try:
            snapshot = plog_snapshot(logs_root)
            if snapshot != previous_snapshot:
                resolved, issues = (parser or parse_operator_algorithms)(
                    logs_root, sizes, expected_ranks, required_ranks, operator_name
                )
                previous_snapshot = snapshot
                if not issues:
                    return resolved, issues
        except OSError as exc:
            # Files may disappear during rotation. Retry the read, including
            # when the next snapshot otherwise looks unchanged.
            previous_snapshot = None
            resolved = [None] * len(sizes)
            issues = [f"could not read selection logs: {exc}"]

        remaining = deadline - time.monotonic()
        if remaining <= 0:
            if timeout > 0:
                issues.append(
                    f"selection logs remain incomplete or inconsistent after "
                    f"waiting up to {timeout:g}s; logs: {logs_root}"
                )
            return resolved, issues
        if not waiting_logged and logger is not None:
            logger.log(
                f"{operator_name or 'operator'}: selection logs incomplete or "
                f"inconsistent; retrying for up to {timeout:g}s: {'; '.join(issues)}"
            )
            waiting_logged = True
        time.sleep(min(LOG_POLL_INTERVAL_SECONDS, remaining))


def write_summary(path: Path, rows: Sequence[Sequence[object]]) -> None:
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(SUMMARY_HEADERS)
        writer.writerows(rows)


def format_factor(value: float) -> str:
    return str(int(value)) if value.is_integer() else str(value)


def main(argv: Sequence[str] | None = None) -> int:
    arguments = parse_args(argv)
    try:
        environment, ascend_home, hccl_test_root, mpi_root, make_binary = (
            resolve_environment(arguments)
        )
        hostfile = getattr(arguments, "resolved_hostfile", None)
    except SetupError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    invocation_directory = Path.cwd()
    archive_root = invocation_directory / f"hccl_algorithm_{timestamp}"
    summary_path = invocation_directory / f"hccl_algorithm_{timestamp}.csv"
    if archive_root.exists() or summary_path.exists():
        print(
            f"error: output already exists for timestamp {timestamp}",
            file=sys.stderr,
        )
        return 2
    archive_root.mkdir()
    logger = AnalysisLogger(archive_root / "analysis.log")

    rows: list[list[object]] = []
    had_issues = False
    try:
        selected_aliases = ",".join(op.alias for op in arguments.operators)
        logger.log(
            f"ops={selected_aliases}, ranks={arguments.npus}, "
            f"npus_per_node={arguments.npus_per_node}, "
            f"hostfile={hostfile or 'none'}, "
            f"range={arguments.minbytes}..{arguments.maxbytes}, "
            f"factor={format_factor(arguments.stepfactor)}, "
            f"dtype={arguments.datatype}, accelerator={arguments.accelerator}, "
            f"mpich_dir={mpi_root}"
        )
        if arguments.npus > arguments.npus_per_node:
            logger.log(
                "multi-node algorithm validation uses launch-node ranks "
                f"0..{arguments.npus_per_node - 1}; remote logs are not required"
            )
        build_command = [
            str(make_binary),
            "-C",
            str(hccl_test_root),
            f"MPI_HOME={mpi_root}",
            f"ASCEND_DIR={ascend_home}",
            *(operator.build_target for operator in arguments.operators),
        ]
        logger.log("building selected hccl_test targets")
        logger.log(f"build command: {shlex.join(build_command)}")
        try:
            build_return_code = run_and_tee(
                build_command,
                cwd=hccl_test_root,
                environment=environment,
                output_path=archive_root / "build.log",
            )
        except OSError as exc:
            logger.log(f"build launch failed: {exc}")
            return 2
        if build_return_code != 0:
            logger.log(f"build failed with exit code {build_return_code}")
            return 2

        mpirun = mpi_root / "bin" / "mpirun"
        run_environment = environment.copy()
        run_environment.update(
            {
                "ASCEND_GLOBAL_LOG_LEVEL": "0",
                "ASCEND_SLOG_PRINT_TO_STDOUT": "0",
                "HCCL_DEBUG_CONFIG": "ALG",
                "HCCL_TEST_PROFILING": "0",
            }
        )
        for operator in arguments.operators:
            operator_root = archive_root / operator.alias
            logs_root = operator_root / "logs"
            logs_root.mkdir(parents=True)
            stdout_path = operator_root / "stdout.log"
            binary = hccl_test_root / "bin" / operator.binary
            if not binary.is_file() or not os.access(binary, os.X_OK):
                logger.log(f"{operator.display_name}: executable not found: {binary}")
                had_issues = True
                continue

            operator_environment = run_environment.copy()
            operator_environment["ASCEND_PROCESS_LOG_PATH"] = str(logs_root)
            command = [str(mpirun)]
            if hostfile is not None:
                command.extend(["-f", str(hostfile)])
            command.extend(["-n", str(arguments.npus)])
            if arguments.npus > arguments.npus_per_node:
                command.extend(
                    [
                        str(RANK_WRAPPER),
                        str(operator_root),
                        str(arguments.npus_per_node),
                        "0",
                        "--",
                    ]
                )
            command.extend(
                [
                    str(binary),
                    "-p",
                    str(arguments.npus_per_node),
                    "-b",
                    str(arguments.minbytes),
                    "-e",
                    str(arguments.maxbytes),
                    "-f",
                    format_factor(arguments.stepfactor),
                    "-d",
                    arguments.datatype,
                    "-a",
                    arguments.accelerator,
                    "-w",
                    "0",
                    "-n",
                    "1",
                    "-c",
                    "1",
                ]
            )
            logger.log(f"{operator.display_name}: starting hccl_test")
            logger.log(f"{operator.display_name}: command: {shlex.join(command)}")
            try:
                return_code = run_and_tee(
                    command,
                    cwd=hccl_test_root,
                    environment=operator_environment,
                    output_path=stdout_path,
                )
            except OSError as exc:
                logger.log(f"{operator.display_name}: launch failed: {exc}")
                had_issues = True
                continue
            if return_code != 0:
                logger.log(
                    f"{operator.display_name}: hccl_test exited with {return_code}"
                )
                had_issues = True

            try:
                sizes = parse_stdout_sizes(stdout_path)
                algorithms, issues = wait_for_operator_algorithms(
                    operator_root,
                    sizes,
                    arguments.npus,
                    range(min(arguments.npus, arguments.npus_per_node)),
                    operator_name=operator.display_name,
                    timeout=arguments.log_wait_seconds,
                    logger=logger,
                )
            except (OSError, ValueError) as exc:
                logger.log(f"{operator.display_name}: parse failed: {exc}")
                had_issues = True
                continue

            for issue in issues:
                logger.log(f"{operator.display_name}: {issue}")
            if issues:
                had_issues = True
            for size, algorithm in zip(sizes, algorithms):
                rows.append(
                    [
                        operator.display_name,
                        arguments.datatype,
                        size,
                        arguments.npus,
                        algorithm or "",
                    ]
                )
            logger.log(
                f"{operator.display_name}: parsed {len(sizes)} data sizes, "
                f"resolved {sum(value is not None for value in algorithms)} algorithms"
            )

        write_summary(summary_path, rows)
        logger.log(f"summary written to {summary_path}")
        return 1 if had_issues else 0
    finally:
        logger.close()


if __name__ == "__main__":
    raise SystemExit(main())
