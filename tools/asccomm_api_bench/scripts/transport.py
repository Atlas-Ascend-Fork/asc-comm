#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Bounded file transfers; callers retain staging and content verification."""

import errno
import json
from pathlib import Path
import subprocess
import time

from rank_entry import stop_process


TRANSFER_TIMEOUT = 600
TRANSFER_ATTEMPTS = 3
KILL_GRACE = 10
_RETRY_CODES = {10, 12, 23, 30, 35, 255}
_PERMANENT_ERRORS = (
    "permission denied",
    "no space left on device",
    "disk quota exceeded",
    "read-only file system",
    "no such file or directory",
    "host key verification failed",
    "remote host identification has changed",
    "could not resolve hostname",
    "name or service not known",
    "command not found",
    "protocol version mismatch",
)


def run_command(arguments, *, timeout, cwd=None, env=None):
    """Reuse rank-process cleanup so a timeout also terminates rsync/SSH workers."""
    process = subprocess.Popen(
        arguments,
        cwd=cwd,
        env=env,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        start_new_session=True,
    )
    try:
        stdout, stderr = process.communicate(timeout=timeout)
        return subprocess.CompletedProcess(
            arguments, process.returncode, stdout, stderr
        )
    finally:
        stop_process(process, grace=KILL_GRACE)
        process.stdout.close()
        process.stderr.close()


def _text(value):
    return (
        value.decode("utf-8", errors="replace")
        if isinstance(value, bytes)
        else value or ""
    )


def _retryable(error):
    message = (
        _text(getattr(error, "output", "")) + "\n" + _text(getattr(error, "stderr", ""))
    ).casefold()
    if any(text in message for text in _PERMANENT_ERRORS):
        return False
    if isinstance(error, subprocess.TimeoutExpired):
        return True
    if isinstance(error, subprocess.CalledProcessError):
        return error.returncode in _RETRY_CODES
    return isinstance(error, OSError) and error.errno in {
        errno.ECONNREFUSED,
        errno.ECONNRESET,
        errno.EHOSTUNREACH,
        errno.ENETUNREACH,
        errno.EPIPE,
        errno.ETIMEDOUT,
    }


def run_rsync(arguments, log_path, *, timeout=TRANSFER_TIMEOUT):
    """Retry transient rsync failures in the same staging tree, at most 3 times."""
    path = Path(log_path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as log:
        for attempt in range(1, TRANSFER_ATTEMPTS + 1):
            log.write(
                json.dumps({"attempt": attempt, "timeout": timeout, "argv": arguments})
                + "\n"
            )
            log.flush()
            try:
                result = run_command(arguments, timeout=timeout)
                log.write(
                    "stdout:\n" + result.stdout + "\nstderr:\n" + result.stderr + "\n"
                )
                if result.returncode:
                    raise subprocess.CalledProcessError(
                        result.returncode,
                        arguments,
                        output=result.stdout,
                        stderr=result.stderr,
                    )
                log.write("status=success\n")
                return result
            except Exception as error:
                log.write(str(error) + "\n")
                if isinstance(error, subprocess.TimeoutExpired):
                    log.write(_text(error.output) + "\n" + _text(error.stderr) + "\n")
                retry = attempt < TRANSFER_ATTEMPTS and _retryable(error)
                log.write("retry=" + str(retry).lower() + "\n")
                log.flush()
                if not retry:
                    raise RuntimeError(
                        "file transfer failed (see {}): {}".format(path, error)
                    ) from error
                print(
                    "File transfer retry {}/{}; log={}".format(
                        attempt + 1, TRANSFER_ATTEMPTS, path
                    ),
                    flush=True,
                )
                time.sleep(attempt)
