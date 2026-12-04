# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Host wall-clock diagnostics, independent of device performance metrics."""

from contextlib import contextmanager
import time


class PhaseTimings:
    def __init__(self, path, run_id, write):
        self.path, self.write = path, write
        self.started = time.monotonic()
        self.active = None
        self.data = {
            "schema_version": 1,
            "run_id": run_id,
            "clock": "host_monotonic_seconds",
            "status": "running",
            "phases": [],
        }

    def begin(self, phase):
        now = time.monotonic()
        self._close(now)
        self.active = {"phase": phase, "start_seconds": now - self.started}
        self.data["phases"].append(self.active)
        self.save()

    def _close(self, now):
        if self.active is not None:
            self.active["elapsed_seconds"] = (
                now - self.started - self.active["start_seconds"]
            )
            self.active = None

    @contextmanager
    def measure(self, phase):
        started = time.monotonic()
        item = {
            "phase": phase,
            "parent": self.active["phase"] if self.active else None,
            "start_seconds": started - self.started,
        }
        self.data["phases"].append(item)
        try:
            yield
        finally:
            item["elapsed_seconds"] = time.monotonic() - started
            self.save()

    def save(self):
        self.write(self.path, self.data)

    def finish(self, status):
        now = time.monotonic()
        self._close(now)
        self.data.update(status=status, elapsed_seconds=now - self.started)
        self.save()
        return self.data
