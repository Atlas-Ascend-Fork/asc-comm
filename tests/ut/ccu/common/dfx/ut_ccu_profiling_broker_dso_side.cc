/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdint>
#include "ccu_api/dfx/ccu_profiling.h"

#include "common/dfx/ccu_profiling_broker.h"

// 本文件编进一个 shared library，模拟 libasccomm_ccu.so 侧的 broker。
// 导出的 C 接口让可执行文件侧能触发 attach 并查询状态。
#define DSO_API extern "C" __attribute__((visibility("default")))

namespace {
int32_t DsoSubscriber(uint32_t, void*, uint32_t) { return 0; }
} // namespace

DSO_API int DsoBrokerAttach()
{
    return asc::ccu_profiling::common::ProfilingBroker::instance().attach("dso-side", DsoSubscriber) ? 0 : 1;
}

DSO_API bool DsoAttachSubscriber(ProfCommandHandle subscriber)
{
    return asc::ccu_profiling::common::ProfilingBroker::instance().attach("test-subscriber", subscriber);
}

DSO_API int DsoBrokerAvailable() { return asc::ccu_profiling::common::ProfilingBroker::instance().available() ? 1 : 0; }

DSO_API const void* DsoBrokerInstanceAddress() { return &asc::ccu_profiling::common::ProfilingBroker::instance(); }

DSO_API bool DsoActive() { return asc::ccu_profiling::data_plane_active(); }

DSO_API uint64_t DsoDataSession(uint32_t device) { return asc::ccu_profiling::data_plane_session(device); }

DSO_API void DsoDataReport(uint32_t device, uint64_t session)
{
    asc::ccu_profiling::ccu_prof_report_context context{};
    context.device = device;
    context.session = session;
    context.kernel_name[0] = 'A';
    context.begin_time = 1;
    context.end_time = 2;
    context.task_info_valid = true;
    context.task_id = 11;
    context.stream_id = 1;
    asc::ccu_profiling::profiling_detail task{};
    task.type = asc::ccu_profiling::detail_type::task;
    task.name[0] = 'A';
    asc::ccu_profiling::report_ccu_data_plane_after_launch(context, {task});
}
