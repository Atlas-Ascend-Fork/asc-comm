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
"""识别 msprof Chrome trace 中带 Mask 的 CCU Wait 探针；仅依赖标准库。

针对实测 trace 特征定制的简化版（与 ccu_marker_lanes.py 互补：后者按
8 条 Wait 的 ID 差签名识别 KFC 七类探针，本脚本按 Mask 字段识别简单
成对探针）：
- 真正的 type15 探针 Wait 必带 Mask（及 Die Id/Mission Id 等 lane 字段）；
- 其他上报层渲染的同名 "Wait" 背景事件缺这些字段——用 Mask 甄别真探针。

配对规则：同一 lane（pid/tid/Physic Stream Id/Task Id/Die Id/Mission Id）
内按 ts 排序，Mask=--start-mask（默认 1）的起点探针与紧随其后的
Mask=--end-mask（默认 2）终点探针配对；跨 lane 绝不配对。
打屏（stderr）逐对输出 ts 间隔；配对结果 JSON 输出到 stdout 或 -o 另存。

默认不修改原始文件。--mark-trace [路径] 生成带 marker 泳道的 trace 副本
（默认 <输入名>.marked.json，chrome://tracing 打开）；默认按 stream 拆分
CCU 泳道、marker 泳道紧邻其上，--no-split-streams 保留原始泳道与单条
合并 marker 泳道。ts/dur 按 Chrome trace 的微秒解释。

汇总模式 --summary：仅打屏 3 项中文统计——循环次数、interval_us 总耗时、平均
单次循环耗时；不输出 JSON，与 -o/--mark-trace 互斥。统计来源两路：
- 探针模式（配到 mask 1->2 探针对）：循环次数按 Mask 等于 --loop-mask 的完成
  等待 Wait 个数（即被测原语执行次数），总耗时为配对 interval_us 之和；
- loop_group 模式（无探针对，如场景 2：loop 体内 event_wait 不产生 type15 打点）：
  提取 type16 "LoopGroup" 事件（name="LoopGroup"），循环次数为事件个数，
  总耗时为各事件 dur 之和——dur 即整个 loop_group（全部 clone 并发执行）耗时。

无论何种模式，配到探针对或发现 LoopGroup 事件即打屏 "test pass"（stderr），
否则或出错打屏 "test fail"（stderr）；stdout 始终留给 JSON，冒烟脚本按打屏
判定样例通过。
"""

import argparse
import json
import sys
from collections import defaultdict
from decimal import Decimal
from pathlib import Path

LANE_FIELDS = ("Physic Stream Id", "Task Id", "Die Id", "Mission Id")


def num(value):
    result = Decimal(str(value))
    if not result.is_finite():
        raise ValueError("时间戳或时长不是有限数")
    return result


def load_events(payload):
    events = payload if isinstance(payload, list) else payload.get("traceEvents")
    if not isinstance(events, list):
        raise ValueError("输入应为事件数组，或含 traceEvents 数组的对象")
    return events


def find_ccu_pids(events, opt):
    ccu_pids = {
        str(e.get("pid"))
        for e in events
        if e.get("ph") == "M"
        and e.get("name") == "process_name"
        and "ccu" in str(e.get("args", {}).get("name", "")).lower()
    }
    if opt.ccu_pid:
        ccu_pids = set(opt.ccu_pid)
    if not ccu_pids:
        raise ValueError("未找到 CCU process_name；请用 --ccu-pid 指定 CCU 轨道的 pid")
    return ccu_pids


def collect_probes(events, ccu_pids, opt):
    """收集真探针：缺 Mask 字段的 Wait 视为背景事件，仅计数不参与配对。"""
    probes = []
    background = 0
    for index, event in enumerate(events):
        if (
            str(event.get("pid")) not in ccu_pids
            or event.get("name") != "Wait"
            or event.get("ph") != "X"
        ):
            continue
        args = dict(event.get("args", {}))
        if "Physic Stream Id" not in args and "Stream Id" in args:
            args["Physic Stream Id"] = args["Stream Id"]
        if "Notify Instruction ID" not in args:
            continue
        if opt.stream_id is not None and str(args.get(LANE_FIELDS[0])) != opt.stream_id:
            continue
        if opt.task_id is not None and str(args.get(LANE_FIELDS[1])) != opt.task_id:
            continue
        if "Mask" not in args:
            # 核心甄别：type15 探针必带 Mask；缺 Mask 的是其他上报层的背景事件
            background += 1
            continue
        start = num(event["ts"])
        duration = num(event.get("dur", 0))
        if duration < 0:
            raise ValueError("Wait 的 dur 为负")
        probes.append(
            {
                "lane": (
                    event.get("pid"),
                    event.get("tid"),
                    *(args.get(f) for f in LANE_FIELDS),
                ),
                "ts": start,
                "end": start + duration,
                "instr": int(args["Notify Instruction ID"]),
                "mask": int(args["Mask"]),
                "index": index,
            }
        )
    return probes, background


def collect_loopgroups(events, ccu_pids):
    """收集 CCU 泳道内 type16 LoopGroup 打点：name="LoopGroup" 的 X 事件。

    其 dur 即整个 loop_group（全部 clone 并发执行）的耗时，单位 us；
    无 Mask 字段（type16 与 type15 Wait 探针不同），按事件名甄别。"""
    loopgroups = []
    for index, event in enumerate(events):
        if (
            str(event.get("pid")) not in ccu_pids
            or event.get("name") != "LoopGroup"
            or event.get("ph") != "X"
        ):
            continue
        duration = num(event.get("dur", 0))
        if duration < 0:
            raise ValueError("LoopGroup 的 dur 为负")
        loopgroups.append({"ts": num(event["ts"]), "dur": duration, "index": index})
    loopgroups.sort(key=lambda lg: (lg["ts"], lg["index"]))
    return loopgroups


def pair_probes(probes, opt):
    """同 lane 内按 ts 配对 start/end 探针；返回 (pairs, unpaired)。"""
    lanes = defaultdict(list)
    for probe in probes:
        lanes[probe["lane"]].append(probe)
    pairs = []
    unpaired = []
    for lane in sorted(lanes.keys(), key=str):
        items = sorted(lanes[lane], key=lambda p: (p["ts"], p["instr"]))
        pending = None
        for probe in items:
            if probe["mask"] == opt.start_mask:
                if pending is not None:
                    unpaired.append((pending, "consecutive_start"))
                pending = probe
            elif probe["mask"] == opt.end_mask:
                if pending is None:
                    unpaired.append((probe, "end_without_start"))
                else:
                    pairs.append((pending, probe))
                    pending = None
            else:
                unpaired.append((probe, "mask_%d_not_start_or_end" % probe["mask"]))
        if pending is not None:
            unpaired.append((pending, "start_without_end"))
    pairs.sort(key=lambda pair: num(pair[0]["ts"]))
    return pairs, unpaired


def build_report(pairs, unpaired, background, loopgroups):
    markers = []
    for marker_id, (begin, finish) in enumerate(pairs, 1):
        pid, tid, stream, task, die, mission = begin["lane"]
        markers.append(
            {
                "marker_id": marker_id,
                "pid": pid,
                "source_tid": tid,
                "stream_id": stream,
                "task_id": task,
                "die_id": die,
                "mission_id": mission,
                # 字符串保留大 epoch 时间的精度，单位在报告顶层明确标注为 us
                "start_us": str(begin["ts"]),
                "end_us": str(finish["ts"]),
                "interval_us": str(finish["ts"] - begin["ts"]),
                "span_us": str(finish["end"] - begin["ts"]),
                "start_instr": begin["instr"],
                "end_instr": finish["instr"],
                "start_mask": begin["mask"],
                "end_mask": finish["mask"],
                "start_wait_dur_us": str(begin["end"] - begin["ts"]),
                "end_wait_dur_us": str(finish["end"] - finish["ts"]),
                "source_event_indices": [begin["index"], finish["index"]],
            }
        )
    return {
        "time_unit": "us",
        "pair_count": len(pairs),
        "unpaired_probes": [
            {
                "lane": list(probe["lane"]),
                "instr": probe["instr"],
                "mask": probe["mask"],
                "ts": str(probe["ts"]),
                "reason": reason,
            }
            for probe, reason in unpaired
        ],
        "background_waits_without_mask": background,
        "loop_group_count": len(loopgroups),
        # type16 LoopGroup 事件：dur 即整个 loop_group（全部 clone 并发执行）耗时
        "loop_groups": [
            {"ts": str(lg["ts"]), "dur_us": str(lg["dur"])} for lg in loopgroups
        ],
        "markers": markers,
    }


def print_pairs(pairs):
    """打屏（stderr）逐对输出 ts 间隔，stdout 留给 JSON。"""
    for marker_id, (begin, finish) in enumerate(pairs, 1):
        pid, tid, stream, task, die, mission = begin["lane"]
        interval = finish["ts"] - begin["ts"]
        print(
            "pair #%d: instr %d->%d mask %d->%d, start=%sus end=%sus interval=%sus "
            "(stream=%s task=%s die=%s mission=%s)"
            % (
                marker_id,
                begin["instr"],
                finish["instr"],
                begin["mask"],
                finish["mask"],
                begin["ts"],
                finish["ts"],
                interval,
                stream,
                task,
                die,
                mission,
            ),
            file=sys.stderr,
        )


def print_verdict(passed):
    """打屏判定结论（stderr，stdout 始终留给 JSON）：先 flush stdout，
    保证重定向合并到同一文件时结论出现在统计/JSON 之后，冒烟脚本按
    console 中的 "test pass" 判定样例通过。"""
    sys.stdout.flush()
    print("test pass" if passed else "test fail", file=sys.stderr)


def print_summary(pairs, probes, loopgroups, opt):
    """汇总模式：仅打屏循环次数、interval_us 总耗时、平均单次循环耗时 3 项中文统计。

    两路统计来源：
    - 探针模式（配到 mask 1->2 探针对）：循环次数按 Mask 等于 --loop-mask 的完成等待
      Wait 计数（探针模式下 kernel 每轮被测原语后 event_wait(PROF_DONE_MASK=0x4)，故
      mask=4 的 Wait 与循环一一对应；无该类探针时退化为配对探针数），总耗时为配对
      interval_us 之和；
    - loop_group 模式（无探针对，如场景 2：loop 体内的 event_wait 不产生 type15 打点）：
      循环次数为 type16 "LoopGroup" 事件个数，总耗时为各事件 dur 之和——dur 即整个
      loop_group（全部 clone 并发执行）的耗时。
    平均耗时按 6 位小数量化。"""
    if pairs:
        total = Decimal(0)
        for begin, finish in pairs:
            total += finish["ts"] - begin["ts"]
        loops = sum(1 for probe in probes if probe["mask"] == opt.loop_mask)
        if loops == 0:
            loops = len(pairs)
    else:
        loops = len(loopgroups)
        total = sum((lg["dur"] for lg in loopgroups), Decimal(0))
    average = (total / Decimal(loops)).quantize(Decimal("0.000001"))
    print("循环次数: %d" % loops)
    print("interval_us 总耗时: %s" % total)
    print("平均单次循环耗时: %s" % average)


def allocate_tid(used):
    tid = 0
    while str(tid) in used:
        tid += 1
    used.add(str(tid))
    return tid


def marker_event(marker_id, begin, finish, pid, tid, name):
    label = "%s #%d [instr %d..%d mask %d->%d]" % (
        name,
        marker_id,
        begin["instr"],
        finish["instr"],
        begin["mask"],
        finish["mask"],
    )
    args = {f: v for f, v in zip(LANE_FIELDS, begin["lane"][2:]) if v is not None}
    args.update(
        {
            "Marker ID": marker_id,
            "Start mask": begin["mask"],
            "End mask": finish["mask"],
            "First instruction ID": begin["instr"],
            "Last instruction ID": finish["instr"],
            # 标准 JSON 数值，先按 Decimal 做差避免大 epoch 时间相减丢精度
            "Interval(us)": float(finish["ts"] - begin["ts"]),
            "Source pid": begin["lane"][0],
            "Source tid": begin["lane"][1],
        }
    )
    return {
        "name": label,
        "cat": "CCU marker",
        "ph": "X",
        "pid": pid,
        "tid": tid,
        "ts": float(begin["ts"]),
        "dur": float(finish["ts"] - begin["ts"]),
        "args": args,
    }


def build_combined(events, pairs, opt):
    """保留原始泳道，在每个 CCU pid 内新增一条置顶的合并 marker 泳道。"""
    used = defaultdict(set)
    orders = defaultdict(list)
    for event in events:
        pid = str(event.get("pid"))
        used[pid].add(str(event.get("tid")))
        if event.get("ph") == "M" and event.get("name") == "thread_sort_index":
            orders[pid].append(num(event.get("args", {}).get("sort_index", 0)))
    by_pid = defaultdict(list)
    for pair in pairs:
        by_pid[str(pair[0]["lane"][0])].append(pair)
    added, metadata = [], []
    for pid, pid_pairs in by_pid.items():
        # marker 留在原 CCU 进程内，避免新建小 pid 的进程排到整个 trace 顶部
        marker_tid = allocate_tid(used[pid])
        order = min([Decimal(0), *orders[pid]]) - 1
        source_pid = pid_pairs[0][0]["lane"][0]
        metadata.extend(
            [
                {
                    "ph": "M",
                    "name": "thread_sort_index",
                    "pid": source_pid,
                    "tid": marker_tid,
                    "args": {"sort_index": float(order)},
                },
                {
                    "ph": "M",
                    "name": "thread_name",
                    "pid": source_pid,
                    "tid": marker_tid,
                    "args": {"name": opt.name},
                },
            ]
        )
        for marker_id, pair in enumerate(pid_pairs, 1):
            added.append(
                marker_event(
                    marker_id,
                    pair[0],
                    pair[1],
                    pair[0]["lane"][0],
                    marker_tid,
                    opt.name,
                )
            )
    return list(events) + added + metadata


def stream_of(event):
    args = event.get("args", {})
    return args.get("Physic Stream Id", args.get("Stream Id"))


def build_split(events, pairs, ccu_pids, opt):
    """每个 (pid, stream) 一对泳道：marker 泳道在上、CCU 泳道在下；不改配对结果。"""
    keys = set()
    pids = {}
    for event in events:
        pid = event.get("pid")
        stream = stream_of(event)
        if str(pid) in ccu_pids and event.get("ph") != "M" and stream is not None:
            keys.add((str(pid), str(stream)))
            pids[str(pid)] = pid
    for pair in pairs:
        pid = str(pair[0]["lane"][0])
        stream = pair[0]["lane"][2]
        keys.add((pid, str(stream) if stream is not None else "unknown"))
        pids[pid] = pair[0]["lane"][0]

    used = defaultdict(set)
    orders = defaultdict(list)
    for event in events:
        pid = str(event.get("pid"))
        used[pid].add(str(event.get("tid")))
        if event.get("ph") == "M" and event.get("name") == "thread_sort_index":
            orders[pid].append(num(event.get("args", {}).get("sort_index", 0)))

    def stream_order(key):
        pid, stream = key
        return pid, (0, int(stream)) if stream.lstrip("-").isdigit() else (1, stream)

    lanes, metadata = {}, []
    by_pid = defaultdict(list)
    for key in sorted(keys, key=stream_order):
        by_pid[key[0]].append(key)
    for pid, pid_keys in by_pid.items():
        first_order = min([Decimal(0), *orders[pid]]) - 2 * len(pid_keys)
        for index, key in enumerate(pid_keys):
            marker_tid = allocate_tid(used[pid])
            ccu_tid = allocate_tid(used[pid])
            lanes[key] = (marker_tid, ccu_tid)
            for offset, tid, label in (
                (0, marker_tid, "%s / stream=%s" % (opt.name, key[1])),
                (1, ccu_tid, "CCU / stream=%s" % key[1]),
            ):
                metadata.extend(
                    [
                        {
                            "ph": "M",
                            "name": "thread_name",
                            "pid": pids[pid],
                            "tid": tid,
                            "args": {"name": label},
                        },
                        {
                            "ph": "M",
                            "name": "thread_sort_index",
                            "pid": pids[pid],
                            "tid": tid,
                            "args": {
                                "sort_index": float(first_order + 2 * index + offset)
                            },
                        },
                    ]
                )
    output = []
    for event in events:
        stream = stream_of(event)
        key = (str(event.get("pid")), str(stream))
        if event.get("ph") != "M" and stream is not None and key in lanes:
            # 原始事件重定向到按 stream 拆分的 CCU 泳道，保留来源 tid
            event = {
                **event,
                "tid": lanes[key][1],
                "args": {
                    **event.get("args", {}),
                    "Source pid": event.get("pid"),
                    "Source tid": event.get("tid"),
                },
            }
        output.append(event)
    added = []
    for marker_id, pair in enumerate(pairs, 1):
        begin = pair[0]
        key = (
            str(begin["lane"][0]),
            str(begin["lane"][2]) if begin["lane"][2] is not None else "unknown",
        )
        marker_tid = lanes.get(key, (None, None))[0]
        if marker_tid is None:
            continue
        added.append(
            marker_event(marker_id, begin, pair[1], pids[key[0]], marker_tid, opt.name)
        )
    return output + added + metadata


def main():
    p = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    p.add_argument("input", type=Path)
    p.add_argument(
        "-o", "--output", type=Path, help="另存配对结果 JSON；默认仅输出到 stdout"
    )
    p.add_argument(
        "--mark-trace",
        dest="annotated_trace",
        type=Path,
        nargs="?",
        const=True,
        metavar="PATH",
        help="仅输出带 marker 泳道的 trace 副本，不输出配对 JSON；默认 <输入名>.marked.json",
    )
    p.add_argument(
        "--no-split-streams",
        dest="split_streams",
        action="store_false",
        help="关闭 --mark-trace 默认的按 stream 分泳道，保留原始泳道和一条合并 marker 泳道",
    )
    p.add_argument(
        "--start-mask", type=int, default=1, help="起点探针的 Mask 值，默认 1"
    )
    p.add_argument("--end-mask", type=int, default=2, help="终点探针的 Mask 值，默认 2")
    p.add_argument(
        "--summary",
        action="store_true",
        help="汇总模式：仅打屏循环次数、interval_us 总耗时、平均单次循环耗时，不输出 JSON",
    )
    p.add_argument(
        "--loop-mask",
        type=int,
        default=4,
        help="汇总模式下计为一次循环的完成等待 Mask 值（被测原语完成位），默认 4",
    )
    p.add_argument("--ccu-pid", action="append", help="显式指定 CCU pid，可重复")
    p.add_argument("--stream-id", help="仅处理指定 Physic Stream Id")
    p.add_argument("--task-id", help="仅处理指定 Task Id")
    p.add_argument("--name", default="CCU marker", help="新增 marker 与泳道名称")
    opt = p.parse_args()
    if opt.start_mask == opt.end_mask:
        p.error("--start-mask 与 --end-mask 不能相同")
    if opt.summary and (opt.output or opt.annotated_trace):
        p.error("--summary 与 -o/--mark-trace 互斥；汇总模式仅打屏 3 项统计")
    if opt.annotated_trace is True:
        opt.annotated_trace = opt.input.with_suffix(".marked.json")
    if opt.annotated_trace and opt.output:
        p.error("--mark-trace 与 -o 互斥；trace 路径直接传给 --mark-trace")
    paths = (
        [opt.input]
        + ([opt.output] if opt.output else [])
        + ([opt.annotated_trace] if opt.annotated_trace else [])
    )
    if len({path.resolve() for path in paths}) != len(paths):
        p.error("输入、配对结果、trace 副本必须使用不同路径")
    try:
        payload = json.loads(opt.input.read_text(encoding="utf-8-sig"))
        events = load_events(payload)
        ccu_pids = find_ccu_pids(events, opt)
        probes, background = collect_probes(events, ccu_pids, opt)
        loopgroups = collect_loopgroups(events, ccu_pids)
        pairs, unpaired = pair_probes(probes, opt)
        report = build_report(pairs, unpaired, background, loopgroups)
        report["source"] = str(opt.input.resolve())
        report_json = json.dumps(report, ensure_ascii=False, indent=2)
        if opt.output:
            opt.output.write_text(report_json + "\n", encoding="utf-8")
        if opt.annotated_trace:
            if opt.split_streams:
                result = build_split(events, pairs, ccu_pids, opt)
            else:
                result = build_combined(events, pairs, opt)
            result = (
                result
                if isinstance(payload, list)
                else {**payload, "traceEvents": result}
            )
            opt.annotated_trace.write_text(
                json.dumps(result, ensure_ascii=False, separators=(",", ":")),
                encoding="utf-8",
            )
    except (ValueError, TypeError, KeyError, OSError) as exc:
        print_verdict(False)
        p.exit(1, "错误：%s\n" % exc)
    if opt.summary:
        if not pairs and not loopgroups:
            print_verdict(False)
            p.exit(
                2,
                "错误：汇总模式未配到任何 (mask %d->%d) 探针对，也未发现 LoopGroup 事件\n"
                % (opt.start_mask, opt.end_mask),
            )
        print_summary(pairs, probes, loopgroups, opt)
        print_verdict(True)
        return 0
    print_pairs(pairs)
    print(
        "配对 %d 对探针；未配对 %d 条；跳过 %d 条无 Mask 背景事件；发现 %d 个 LoopGroup 事件。"
        % (len(pairs), len(unpaired), background, len(loopgroups)),
        file=sys.stderr,
    )
    for probe, reason in unpaired:
        print(
            "注意：未配对探针 instr=%d mask=%d reason=%s"
            % (probe["instr"], probe["mask"], reason),
            file=sys.stderr,
        )
    for loopgroup in loopgroups:
        print(
            "loop_group: ts=%sus dur=%sus" % (loopgroup["ts"], loopgroup["dur"]),
            file=sys.stderr,
        )
    if opt.annotated_trace:
        print("marker 泳道副本：%s" % opt.annotated_trace, file=sys.stderr)
    else:
        print(report_json)
    # 配到探针对或发现 LoopGroup 事件即视为打点有效（stdout 已留给 JSON），否则返回 2
    passed = bool(pairs) or bool(loopgroups)
    print_verdict(passed)
    return 0 if passed else 2


if __name__ == "__main__":
    sys.exit(main())
