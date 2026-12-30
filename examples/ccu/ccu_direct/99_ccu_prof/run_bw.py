#!/usr/bin/env python3
# -*- coding: UTF-8 -*-
# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------
"""CCU 数据面接口带宽扫描与基准汇总脚本。

对指定被测原语（--api，10 个 CCU_API 之一，或 All 依次测全部）按一系列搬运尺寸
分别采集一次：场景随 API 家族自动选择（Mem2Mem 家族走场景 1 串行探针、ccu_buffer
家族走场景 2 loop_group 16 并发 clone），CCU_PROF_REPEAT 固定为 1（单次调用），
从 run.sh 的打点汇总输出中提取"平均单次循环耗时"作为单次调用全流程时延，
按 带宽 = 尺寸 / 时延 汇总为带宽表。

- 产出按接口分目录：prof_bw/<API>/<尺寸>/（每尺寸运行前清空，避免残留 trace 串扰），
  成功的采集在该目录落 bw.json 供 --collect-bw 汇总；
- --collect-bw：不执行采集，仅汇总 prof_bw 下已有的 bw.json，产出
  prof_bw/ccu_benchmark.md（行为接口名、列为尺寸、内容为 GB/s 带宽）；
  每次扫描结束后也会自动刷新该文件。

用法:
  python3 run_bw.py                            # 默认测 ReadMem2Mem，尺寸 1K..256M（4 倍递增）
  python3 run_bw.py --api WriteMem2Mem         # 测单个接口
  python3 run_bw.py --api All                  # 依次测全部 10 个接口
  python3 run_bw.py --api All --sizes 1K,1M    # 自定义尺寸列表
  python3 run_bw.py --collect-bw               # 仅汇总 prof_bw 下已有结果
  python3 run_bw.py --out bw.json              # 扫描结果另存 JSON
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
RUN_SH = SCRIPT_DIR / "run.sh"
PROF_BW_DIR = SCRIPT_DIR / "prof_bw"
BENCHMARK_MD = PROF_BW_DIR / "ccu_benchmark.md"

# 被测原语 -> 场景：Mem2Mem 家族走场景 1（串行探针），ccu_buffer 家族走场景 2（loop_group）
API_SCENARIO = {
    "ReadMem2Mem": 1,
    "LocalMem2Mem": 1,
    "LocalReduceMem2Mem": 1,
    "WriteMem2Mem": 1,
    "WriteReduceMem2Mem": 1,
    "ReadReduceMem2Mem": 1,
    "LocalMem2Buf": 2,
    "LocalBuf2Mem": 2,
    "ReadMem2Buf": 2,
    "WriteBuf2Mem": 2,
}
# 汇总表行序：Mem2Mem 家族在前、buffer 家族在后（与 run.sh 的 CCU_API 清单一致）
API_ORDER = list(API_SCENARIO)

# 默认尺寸序列：1KB 起 4 倍递增至 256MB（全部满足场景 2 的窗口对齐约束）
DEFAULT_SIZES = ("1K", "4K", "16K", "64K", "256K", "1M", "4M", "16M", "64M", "256M")

# marker 汇总输出行："平均单次循环耗时: 21.724180"（loops=1 时即单次调用全流程时延）
LATENCY_RE = re.compile(r"^平均单次循环耗时:\s*([0-9]+(?:\.[0-9]+)?)\s*$", re.MULTILINE)
PASS_RE = re.compile(r"^test pass\s*$", re.MULTILINE)

# 场景 2（buffer 家族）的窗口对齐常量：16 个 clone，每 clone 8 片 32KB
LOOP_INSTANCE_NUM = 16
CLONE_REGION_BYTES = 32 * 1024


def log(message):
    print("[run_bw] %s" % message, flush=True)


def fatal(message):
    print("[run_bw][ERROR] %s" % message, file=sys.stderr)
    sys.exit(2)


def size_to_bytes(label):
    """把 1K/4K/256M 之类的尺寸标签换算为字节数（1K=1024，1M=1024*1024）。

    拒绝非正值：样例 host 侧对 CCU_PROF_BYTES=0 会静默回退默认 1MB，
    若放行会把"实搬 1MB、记账 0 字节"的假 0 带宽写入基准表。"""
    match = re.fullmatch(r"(\d+)([KM]?)B?", label.strip().upper())
    if match is None:
        raise ValueError("无法识别的尺寸标签 %r（形如 1K/4K/256M）" % label)
    value = int(match.group(1))
    if value <= 0:
        raise ValueError("尺寸标签须为正值，got %r" % label)
    unit_mult = {"": 1, "K": 1024, "M": 1024 * 1024}
    return value * unit_mult[match.group(2)]


def size_header(label):
    """汇总表列头：1K -> 1KB、256M -> 256MB、512 -> 512B。"""
    text = label.strip().upper()
    return text if text.endswith("B") else text + "B"


def check_buffer_window(nbytes):
    """场景 2 窗口对齐预检（与样例 host 侧校验一致）：返回错误说明或 None。

    窗口须被 16 整除（segBytes = 窗口/16 为整数）；超过 512KB（16*32KB）时须被
    512KB 整除，否则大段切分会丢尾段。"""
    iter_window = LOOP_INSTANCE_NUM * CLONE_REGION_BYTES
    if nbytes <= 0 or nbytes % LOOP_INSTANCE_NUM != 0:
        return "窗口须为正且被 %d 整除" % LOOP_INSTANCE_NUM
    if nbytes > iter_window and nbytes % iter_window != 0:
        return "窗口超过 %dKB 时须被 %dKB（%d*%dKB）整除" % (
            iter_window // 1024,
            iter_window // 1024,
            LOOP_INSTANCE_NUM,
            CLONE_REGION_BYTES // 1024,
        )
    return None


def run_sh_once(env_extra, timeout):
    """以给定环境变量调用一次 run.sh，返回 CompletedProcess（不抛调用异常）。"""
    env = os.environ.copy()
    env.update({key: str(value) for key, value in env_extra.items()})
    return subprocess.run(
        ["bash", str(RUN_SH)],
        cwd=str(SCRIPT_DIR),
        env=env,
        capture_output=True,
        text=True,
        timeout=timeout,
        check=False,
    )


def parse_latency(output):
    """从 run.sh 输出中提取"平均单次循环耗时"（us）；缺失时返回 None。"""
    match = LATENCY_RE.search(output)
    return float(match.group(1)) if match is not None else None


def output_tail(output, lines=20):
    text = output.strip().splitlines()
    return "\n".join(text[-lines:])


def collect_one(api, label, nbytes, timeout):
    """采集单个 接口×尺寸：独立 prof_bw/<API>/<尺寸> 目录，EXEC_ONLY 复用已构建二进制。"""
    scenario = API_SCENARIO[api]
    prof_dir = PROF_BW_DIR / api / label
    if prof_dir.exists():
        shutil.rmtree(prof_dir)

    entry = {
        "api": api,
        "scenario": scenario,
        "size": label,
        "bytes": nbytes,
        "ok": False,
        "latency_us": None,
        "bandwidth_GBps": None,
        "error": None,
    }

    # buffer 家族的窗口对齐预检：提前给出明确错误，不空跑（与 host 侧校验一致）
    if scenario == 2:
        window_error = check_buffer_window(nbytes)
        if window_error is not None:
            entry["error"] = "尺寸不满足场景 2 窗口约束：%s" % window_error
            log("[%s/%s] %s" % (api, label, entry["error"]))
            return entry

    log(
        "[%s/%s] collect: scenario=%d, CCU_PROF_BYTES=%d, loops=1"
        % (api, label, scenario, nbytes)
    )
    try:
        proc = run_sh_once(
            {
                "SCENARIO_NUM": scenario,
                "CCU_API": api,
                "CCU_PROF_REPEAT": "1",
                "CCU_PROF_BYTES": nbytes,
                "EXEC_ONLY": "1",
                "PROF_DIR": str(prof_dir),
            },
            timeout,
        )
    except subprocess.TimeoutExpired:
        entry["error"] = "run.sh 超时（%ds）" % timeout
        log("[%s/%s] %s" % (api, label, entry["error"]))
        return entry

    output = proc.stdout + proc.stderr
    latency = parse_latency(output)
    if proc.returncode != 0:
        entry["error"] = "run.sh 退出码 %d\n%s" % (proc.returncode, output_tail(output))
    elif latency is None:
        entry["error"] = "输出中未解析到 平均单次循环耗时\n%s" % output_tail(output)
    elif latency <= 0:
        # 零耗时（marker 按 6 位小数量化，极快采集可能打屏 0.000000）按采集失败
        # 处理：既避免除零中断整个扫描，也不把假带宽写入基准表
        entry["error"] = "平均单次循环耗时为 %s（非正值），疑似打点异常" % latency
    elif PASS_RE.search(output) is None:
        entry["error"] = "run.sh 正常退出但未见 test pass\n%s" % output_tail(output)
    else:
        entry["ok"] = True
        entry["latency_us"] = latency
        # 1 byte/us = 1e6 byte/s = 1 MB/s（十进制），1 GB/s = 1000 MB/s
        entry["bandwidth_GBps"] = nbytes / latency / 1000.0
        log(
            "[%s/%s] latency=%sus bandwidth=%.6f GB/s"
            % (api, label, latency, entry["bandwidth_GBps"])
        )
        # 成功结果落盘，供 --collect-bw 汇总（失败的采集不落 bw.json，汇总表记 "-"）
        prof_dir.mkdir(parents=True, exist_ok=True)
        (prof_dir / "bw.json").write_text(
            json.dumps(entry, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
    if not entry["ok"]:
        log("[%s/%s] collect failed: %s" % (api, label, entry["error"]))
    return entry


def sweep(apis, labels, size_bytes, timeout):
    """逐接口构建（REPEAT=1 编译期注入）后逐尺寸采集；返回全部结果条目。"""
    results = []
    for api in apis:
        scenario = API_SCENARIO[api]
        # buffer 家族先做窗口预检：全部尺寸非法时直接记失败，不构建空结果
        if scenario == 2 and all(
            check_buffer_window(size_bytes[label]) is not None for label in labels
        ):
            log("[%s] 全部尺寸不满足场景 2 窗口约束，跳过构建与采集" % api)
            for label in labels:
                results.append(
                    {
                        "api": api,
                        "scenario": scenario,
                        "size": label,
                        "bytes": size_bytes[label],
                        "ok": False,
                        "latency_us": None,
                        "bandwidth_GBps": None,
                        "error": "尺寸不满足场景 2 窗口约束：%s"
                        % check_buffer_window(size_bytes[label]),
                    }
                )
            continue
        log(
            "build: SCENARIO_NUM=%d CCU_API=%s CCU_PROF_REPEAT=1 (loops 固定为 1)"
            % (scenario, api)
        )
        # 构建超时/失败均不中断整个扫描：该接口全部尺寸记失败后继续下一接口，
        # 保住已完成结果与 --out 汇总（--api All 场景下单接口异常不应全盘丢弃）
        build_error = None
        build = None
        try:
            build = run_sh_once(
                {
                    "SCENARIO_NUM": scenario,
                    "CCU_API": api,
                    "CCU_PROF_REPEAT": "1",
                    "BUILD_ONLY": "1",
                },
                timeout,
            )
        except subprocess.TimeoutExpired:
            build_error = "build 超时（%ds）" % timeout
        if build_error is None and build.returncode != 0:
            build_error = "build failed:\n%s" % output_tail(
                build.stdout + build.stderr, 40
            )
        if build_error is not None:
            log("[%s] %s，该接口全部尺寸记失败" % (api, build_error.splitlines()[0]))
            for label in labels:
                results.append(
                    {
                        "api": api,
                        "scenario": scenario,
                        "size": label,
                        "bytes": size_bytes[label],
                        "ok": False,
                        "latency_us": None,
                        "bandwidth_GBps": None,
                        "error": build_error,
                    }
                )
            continue
        for label in labels:
            results.append(collect_one(api, label, size_bytes[label], timeout))
    return results


def format_benchmark(apis, sizes, lookup):
    """渲染基准表（行=接口、列=尺寸、值=GB/s，缺失记 "-"）。"""
    lines = [
        "| API | " + " | ".join(size_header(size) for size in sizes) + " |",
        "| --- | " + " | ".join(["---"] * len(sizes)) + " |",
    ]
    for api in apis:
        cells = []
        for size in sizes:
            value = lookup(api, size)
            cells.append("-" if value is None else "%.3f" % value)
        lines.append("| %s | %s |" % (api, " | ".join(cells)))
    return "\n".join(lines)


def print_summary(results):
    """打屏本次扫描的汇总表（含失败项 "-"）。"""
    lookup_map = {
        (entry["api"], entry["size"]): entry["bandwidth_GBps"]
        for entry in results
        if entry["ok"]
    }
    apis = [api for api in API_ORDER if any(entry["api"] == api for entry in results)]
    size_bytes = {entry["size"]: entry["bytes"] for entry in results}
    sizes = sorted(size_bytes, key=lambda label: size_bytes[label])
    print()
    print("带宽汇总（GB/s，loops=1，时延取单次调用全流程）")
    print(format_benchmark(apis, sizes, lambda api, size: lookup_map.get((api, size))))
    print()


def collect_bw():
    """汇总 prof_bw/<API>/<尺寸>/bw.json 为基准表，产出 prof_bw/ccu_benchmark.md。"""
    cells = {}
    found_apis = set()
    size_bytes = {}
    if PROF_BW_DIR.is_dir():
        for api_dir in sorted(path for path in PROF_BW_DIR.iterdir() if path.is_dir()):
            for size_dir in sorted(path for path in api_dir.iterdir() if path.is_dir()):
                entry_path = size_dir / "bw.json"
                if not entry_path.is_file():
                    continue
                try:
                    entry = json.loads(entry_path.read_text(encoding="utf-8"))
                except (OSError, ValueError):
                    continue
                if not entry.get("ok"):
                    continue
                found_apis.add(api_dir.name)
                size_bytes[size_dir.name] = entry["bytes"]
                cells[(api_dir.name, size_dir.name)] = entry["bandwidth_GBps"]
    if not cells:
        log("prof_bw 下无有效 bw.json（%s），先运行扫描或检查采集结果" % PROF_BW_DIR)
        return 1

    # 行序：API_ORDER 优先，未知接口按名称追加；列序：按字节数升序
    apis = [api for api in API_ORDER if api in found_apis] + sorted(
        found_apis - set(API_ORDER)
    )
    sizes = sorted(size_bytes, key=lambda label: size_bytes[label])
    markdown = (
        "# CCU 数据面接口带宽基准（GB/s）\n\n"
        + format_benchmark(apis, sizes, lambda api, size: cells.get((api, size)))
        + "\n"
    )
    PROF_BW_DIR.mkdir(parents=True, exist_ok=True)
    BENCHMARK_MD.write_text(markdown, encoding="utf-8")
    print(markdown)
    log("benchmark: %s" % BENCHMARK_MD)
    return 0


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--api",
        default="ReadMem2Mem",
        help="被测原语：10 个 CCU_API 名称之一或 All（依次测全部），默认 ReadMem2Mem",
    )
    parser.add_argument(
        "--sizes",
        default=",".join(DEFAULT_SIZES),
        help="逗号分隔的尺寸标签，默认 1K,4K,...,256M",
    )
    parser.add_argument(
        "--out", type=Path, default=None, help="扫描结果 JSON 另存路径（默认不落盘）"
    )
    parser.add_argument(
        "--timeout", type=int, default=600, help="单次采集超时（秒），默认 600"
    )
    parser.add_argument(
        "--collect-bw",
        action="store_true",
        help="不执行采集，仅汇总 prof_bw 下已有 bw.json，产出 prof_bw/ccu_benchmark.md",
    )
    opt = parser.parse_args()

    if opt.collect_bw:
        return collect_bw()

    if opt.api == "All":
        apis = list(API_ORDER)
    elif opt.api in API_SCENARIO:
        apis = [opt.api]
    else:
        fatal("未知 --api %r：可选 %s 或 All" % (opt.api, "/".join(API_ORDER)))

    labels = [item.strip() for item in opt.sizes.split(",") if item.strip()]
    if not labels:
        fatal("尺寸列表为空")
    try:
        size_bytes = {label: size_to_bytes(label) for label in labels}
    except ValueError as exc:
        fatal(str(exc))

    results = sweep(apis, labels, size_bytes, opt.timeout)
    print_summary(results)
    if opt.out is not None:
        report = {
            "apis": apis,
            "sizes": labels,
            "repeat": 1,
            "time_unit": "us",
            "bandwidth_unit": "GB/s (decimal)",
            "results": results,
        }
        opt.out.write_text(
            json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
        log("result json: %s" % opt.out)

    # 扫描后自动刷新基准表（汇总全部已有 bw.json，与 --collect-bw 同一产出）
    collect_bw()

    failed = [entry for entry in results if not entry["ok"]]
    if failed:
        log("%d/%d 个 接口×尺寸 采集失败" % (len(failed), len(results)))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
