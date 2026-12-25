/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_CCU_AOT_ENV_H
#define CCU_EXPERIMENTAL_DETAIL_CCU_AOT_ENV_H

#include "../ccu_aot_log.h"
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace ccu::experimental::aot {

class EnvSwitch {
public:
    explicit constexpr EnvSwitch(const char* name) : name_(name) {}

    bool enabled(bool fallback = false) const
    {
        const char* value = std::getenv(name_);
        if (!value)
            return fallback;
        if (std::strcmp(value, "1") == 0)
            return true;
        if (std::strcmp(value, "0") == 0)
            return false;

        // 仅限制告警次数，不缓存开关值。空串或非法值按调用方的默认策略处理。
        if (!warned_.test_and_set(std::memory_order_relaxed))
            CCU_AOT_LOGW("Invalid %s: expected 0 or 1, using default policy\n", name_);
        return fallback;
    }

private:
    const char* name_;
    mutable std::atomic_flag warned_ = ATOMIC_FLAG_INIT;
};

inline constexpr EnvSwitch kDeviceAbort{"CCU_AOT_DEVICE_ABORT"};
inline constexpr EnvSwitch kTraceChannelPod{"CCU_AOT_TRACE_CHANNEL_POD"};
inline constexpr EnvSwitch kTraceExternalRelocs{"CCU_AOT_TRACE_EXTERNAL_RELOCS"};
inline constexpr EnvSwitch kTraceMsRelocs{"CCU_AOT_TRACE_MS_RELOCS"};
inline constexpr EnvSwitch kTraceChannelRelocs{"CCU_AOT_TRACE_CHANNEL_RELOCS"};

} // namespace ccu::experimental::aot

#endif // CCU_EXPERIMENTAL_DETAIL_CCU_AOT_ENV_H
