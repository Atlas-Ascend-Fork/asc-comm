# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""Describe observed CCU startup and every probe window without changing metrics."""

from collections import defaultdict

from . import ccu_core as ccu


def startup_audit(trace, entries, *, probe_analysis=None):
    """Use exported device timestamps only; absence is unknown, never zero delay."""
    # Keep exactly the windows used for measurement, including warmup but
    # excluding device-sync align launches. A failed parse has no mapping.
    reuse = probe_analysis is not None and probe_analysis.get("trace") is trace
    windows = (
        probe_analysis["windows"]
        if reuse
        else ccu.explicit_ccu_launch_windows(trace, "api", "")
    )
    window_index = ccu._ProbeWindowIndex(windows)
    owners = defaultdict(list)
    for event in trace.events:
        if ccu.CCU_LAUNCH_RE.fullmatch(event.name):
            for identity in ccu.launch_task_ids([event]):
                owners[identity].append(event)
    owners = {key: ccu._ProbeWindowIndex(value) for key, value in owners.items()}
    waits = defaultdict(list)
    first_wait = None
    first_client = windows[0].start if windows else None
    for event in trace.events:
        args = event.args
        stream = args.get("Physic Stream Id", args.get("Stream Id"))
        task = args.get("Task Id")
        if (
            event.name != "Wait"
            or not str(args.get("Notify Instruction ID")).isdecimal()
            or str(args.get("Mask", 2)) != "2"
            or stream is None
            or task is None
            or first_client is None
            or event.start < first_client
        ):
            continue
        owner = owners.get((str(stream), str(task)))
        if owner is None or owner.containing(event.start, event.end) is None:
            continue
        if first_wait is None or event.start < first_wait:
            first_wait = event.start
        window = window_index.containing(event.start, event.end)
        if window is not None:
            waits[window[0]].append(event)

    declarations = [
        (entry, phase, iteration)
        for entry in entries
        for phase, iteration in (
            [("warmup", i) for i in range(entry["warmup"])]
            + [("measured", i + 1) for i in range(entry["iterations"])]
        )
    ]
    aligned = len(windows) == len(declarations) and (probe_analysis is None or reuse)
    if reuse:
        probe_times = probe_analysis["probe_times"]
        selected_missions = probe_analysis["selected_missions"]
        window_aggregations = probe_analysis["window_aggregations"]
    else:
        selected_missions = {}
        window_aggregations = {}
        probe_times = ccu.probe_times_by_launcher(
            trace,
            windows,
            selected_missions=selected_missions,
            window_aggregations=window_aggregations,
        )
    rows = []
    for index, window in enumerate(windows):
        fields = probe_times.get(index, {})
        events = waits[index]
        missions = {
            (
                str(event.pid),
                str(event.tid),
                str(event.args.get("Physic Stream Id", event.args.get("Stream Id"))),
                str(event.args.get("Task Id")),
                str(event.args.get("Die Id")),
                str(event.args.get("Mission Id")),
            )
            for event in events
        }
        row = dict(
            window_index=index,
            start_us=float(window.start),
            end_us=float(window.end),
            wait_count=len(events),
            complete=all(field in fields for field, _ in ccu.API_PROBE_COLUMNS),
            selected_mission=selected_missions.get(index),
            mission_aggregation=window_aggregations.get(index),
            available_stages=[
                field for field, _ in ccu.API_PROBE_COLUMNS if field in fields
            ],
            mission_lanes=[
                dict(
                    zip(
                        ("pid", "tid", "stream_id", "task_id", "die_id", "mission_id"),
                        lane,
                    )
                )
                for lane in sorted(missions)
            ],
        )
        if aligned:
            entry, phase, iteration = declarations[index]
            row.update(
                entry_id=entry["entry_id"],
                batch=entry["batch"],
                requested_bytes=entry["requested_bytes"],
                phase=phase,
                iteration=iteration,
            )
        else:
            row["phase"] = "unmapped"
        rows.append(row)
    return dict(
        activation_delay_us=float(first_wait - first_client)
        if first_wait is not None and first_client is not None
        else None,
        complete_window_distribution=dict(
            selection_rule=ccu.PROBE_AGGREGATION_RULE,
            timebase="exported_msprof_device_us",
            delay_definition="first_observed_owned_wait_after_first_client",
            reason="no_client_window"
            if not windows
            else "no_runtime_wait"
            if first_wait is None
            else "observed",
            first_client_start_us=float(first_client)
            if first_client is not None
            else None,
            first_runtime_wait_start_us=float(first_wait)
            if first_wait is not None
            else None,
            window_count_matches=aligned,
            expected_windows=len(declarations),
            startup_guards=[
                dict(
                    entry_id=entry["entry_id"],
                    batch=entry["batch"],
                    warmup_min_wall_ms=entry.get("warmup_min_wall_ms", 0),
                    startup_warmup_exempt=entry.get("startup_warmup_exempt", False),
                    warmup_elapsed_ms=entry.get("warmup_elapsed_ms"),
                )
                for entry in entries
            ],
            windows=rows,
        ),
    )
