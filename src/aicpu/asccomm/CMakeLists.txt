# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

target_sources(asccomm_aicpu PRIVATE
    diagnostics/profiling_session.cc
    primitives/api_c_adpt/aicpu_ts_asccomm_primitives_c_adpt.cc
    experimental/asccomm_experimental_primitives_c_adpt.cc
    primitives/launch/asccomm_launch.cc
    primitives/task_cache/binary_capture.cc
    resource/common/asccomm_runtime.cc
    resource/common/asccomm_transport.cc
    resource/common/rtsq_poll_takeover.cc
    resource/common/asccomm_device.cc
    resource/common/asccomm_task_ledger.cc
    resource/common/asccomm_err_notify.cc
    resource/connection/ub_conn_lite.cc
    resource/stream/sqe_build_a5.cc
)

set_source_files_properties(
    diagnostics/profiling_session.cc
    primitives/api_c_adpt/aicpu_ts_asccomm_primitives_c_adpt.cc
    experimental/asccomm_experimental_primitives_c_adpt.cc
    primitives/launch/asccomm_launch.cc
    primitives/task_cache/binary_capture.cc
    resource/common/asccomm_runtime.cc
    resource/common/asccomm_transport.cc
    resource/common/rtsq_poll_takeover.cc
    resource/common/asccomm_device.cc
    resource/common/asccomm_task_ledger.cc
    resource/common/asccomm_err_notify.cc
    resource/connection/ub_conn_lite.cc
    resource/stream/sqe_build_a5.cc
    PROPERTIES COMPILE_OPTIONS "-ffunction-sections;-fdata-sections;-fvisibility=hidden;-fvisibility-inlines-hidden"
)
