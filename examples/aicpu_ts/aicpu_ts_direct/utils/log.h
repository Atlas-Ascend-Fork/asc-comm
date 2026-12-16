/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef AICPU_COMMON_LOG_H
#define AICPU_COMMON_LOG_H

#include <hccl/hccl_types.h>
#include <cstdio>

#ifndef LOG_LEVEL
#define LOG_LEVEL LOG_LEVEL_ERROR // 默认日志级别为：ERROR
#endif

typedef enum {
    LOG_LEVEL_DEBUG = 0,   // DEBUG级别
    LOG_LEVEL_INFO = 1,    // INFO级别
    LOG_LEVEL_WARNING = 2, // WARNING级别
    LOG_LEVEL_ERROR = 3,   // ERROR级别
    LOG_LEVEL_NONE = 4     // 关闭所有日志
} LogLevel;

#ifndef LIKELY
#define LIKELY(x) (static_cast<bool>(__builtin_expect(static_cast<bool>(x), 1)))
#define UNLIKELY(x) (static_cast<bool>(__builtin_expect(static_cast<bool>(x), 0)))
#endif

#ifdef HOST_COMPILE

#include <cstdint>
#include <sstream>
#include <string>

#define HCCL_DEBUG(format, ...)                                                                    \
    do {                                                                                           \
        if (LOG_LEVEL <= LOG_LEVEL_DEBUG) {                                                        \
            printf("[DEBUG][%s][%s:%d]" format "\n", __func__, __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                                          \
    } while (0)

#define HCCL_INFO(format, ...)                                                                    \
    do {                                                                                          \
        if (LOG_LEVEL <= LOG_LEVEL_INFO) {                                                        \
            printf("[INFO][%s][%s:%d]" format "\n", __func__, __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                                         \
    } while (0)

#define HCCL_WARNING(format, ...)                                                                 \
    do {                                                                                          \
        if (LOG_LEVEL <= LOG_LEVEL_WARNING) {                                                     \
            printf("[WARN][%s][%s:%d]" format "\n", __func__, __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                                         \
    } while (0)

#define HCCL_ERROR(format, ...)                                                                    \
    do {                                                                                           \
        if (LOG_LEVEL <= LOG_LEVEL_ERROR) {                                                        \
            printf("[ERROR][%s][%s:%d]" format "\n", __func__, __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                                          \
    } while (0)

// 样例打屏宏：不受 LOG_LEVEL 门禁，统一代替样例代码中的裸 printf，输出附带代码位置并自动补换行。
#define AICPU_EXAMPLE_INFO(format, ...)                                                        \
    do {                                                                                       \
        printf("[INFO][%s][%s:%d] " format "\n", __func__, __FILE__, __LINE__, ##__VA_ARGS__); \
    } while (0)

// 将数组格式化为 "[ v0 v1 ... ]" 形式的文本，供样例打印 input/output 等具体数据。
template <typename T>
inline std::string FormatExampleArray(const T* data, uint64_t count)
{
    std::ostringstream oss;
    oss << "[";
    for (uint64_t i = 0; i < count; ++i) {
        oss << " " << data[i];
    }
    oss << " ]";
    return oss.str();
}

// 样例打印数组宏：输出 "rankId: X, <name>: [ ... ]"，复用 AICPU_EXAMPLE_INFO，样例中无需裸 std::cout。
#define AICPU_EXAMPLE_DUMP_ARRAY(name, rank, data, count) \
    AICPU_EXAMPLE_INFO("rankId: %u, %s: %s", (rank), (name), FormatExampleArray((data), (count)).c_str())

/* Host 侧保持 HCCL 错误日志。 */
#define CHK_RET(call)                                                              \
    do {                                                                           \
        int32_t hcclRet = call;                                                    \
        if (UNLIKELY(hcclRet != HCCL_SUCCESS)) {                                   \
            if (hcclRet == HCCL_E_AGAIN) {                                         \
                HCCL_WARNING("[%s] call trace: hcclRet -> %d", __func__, hcclRet); \
            } else {                                                               \
                HCCL_ERROR("[%s] call trace: hcclRet -> %d", __func__, hcclRet);   \
            }                                                                      \
            return static_cast<HcclResult>(hcclRet);                               \
        }                                                                          \
    } while (0)

#else

#define HCCL_DEBUG(format, ...) \
    do {                        \
    } while (0)
#define HCCL_INFO(format, ...) \
    do {                       \
    } while (0)
#define HCCL_WARNING(format, ...) \
    do {                          \
    } while (0)
#define HCCL_ERROR(format, ...) \
    do {                        \
    } while (0)

// AICPU 侧运行在 Device 独立进程，stdout 不回传 Host，裸 printf 看不到。
// 改走 slog，日志同步回 ~/ascend/log/{run,debug}/device-*/。
#include "aicpu_common/context/utils/log_weak.h"

// DlogRecord/CheckLogLevel 是弱符号，运行时由 aicpu_scheduler 提供；
// 未提供时其地址为 0，不判空直接调用会段错误。
#define HCCL_AICPU_LOG_READY ((&CheckLogLevel != nullptr) && (&DlogRecord != nullptr))

#define HCCL_AICPU_DEBUG(format, ...)                                 \
    do {                                                              \
        if (HCCL_AICPU_LOG_READY) {                                   \
            dlog_debug(HCCL, "[%s]" format, __func__, ##__VA_ARGS__); \
        }                                                             \
    } while (0)

#define HCCL_AICPU_INFO(format, ...)                                 \
    do {                                                             \
        if (HCCL_AICPU_LOG_READY) {                                  \
            dlog_info(HCCL, "[%s]" format, __func__, ##__VA_ARGS__); \
        }                                                            \
    } while (0)

#define HCCL_AICPU_WARNING(format, ...)                              \
    do {                                                             \
        if (HCCL_AICPU_LOG_READY) {                                  \
            dlog_warn(HCCL, "[%s]" format, __func__, ##__VA_ARGS__); \
        }                                                            \
    } while (0)

// dlog_error 宏体内没有 CheckLogLevel 门禁，只需判 DlogRecord；
// 也因此不会被日志级别拦掉，调试期优先用它。
#define HCCL_AICPU_ERROR(format, ...)                                 \
    do {                                                              \
        if (&DlogRecord != nullptr) {                                 \
            dlog_error(HCCL, "[%s]" format, __func__, ##__VA_ARGS__); \
        }                                                             \
    } while (0)

// 设备侧通用日志宏改走 slog（原为空宏，so 内部失败完全不可见）；DEBUG 保持关闭避免刷屏
#undef HCCL_INFO
#undef HCCL_WARNING
#undef HCCL_ERROR
#define HCCL_INFO(format, ...) HCCL_AICPU_INFO(format, ##__VA_ARGS__)
#define HCCL_WARNING(format, ...) HCCL_AICPU_WARNING(format, ##__VA_ARGS__)
#define HCCL_ERROR(format, ...) HCCL_AICPU_ERROR(format, ##__VA_ARGS__)
#define ASCCOMM_ERROR(format, ...) HCCL_AICPU_ERROR(format, ##__VA_ARGS__)

/* AICPU 侧数据面接口使用 asccomm_result。 */
#define CHK_RET(call)                                                                     \
    do {                                                                                  \
        asccomm_result asccommRet = static_cast<asccomm_result>(call);                    \
        if (UNLIKELY(asccommRet != ASCCOMM_SUCCESS)) {                                    \
            if (asccommRet == ASCCOMM_E_AGAIN) {                                          \
                HCCL_WARNING("[%s] call trace: asccommRet -> %d", __func__, asccommRet);  \
            } else {                                                                      \
                ASCCOMM_ERROR("[%s] call trace: asccommRet -> %d", __func__, asccommRet); \
            }                                                                             \
            return asccommRet;                                                            \
        }                                                                                 \
    } while (0)

#endif // HOST_COMPILE

/* 检查指针, 若指针为NULL, 则记录日志, 并返回错误 */
#define CHK_PTR_NULL(ptr)                                                              \
    do {                                                                               \
        if (UNLIKELY((ptr) == nullptr)) {                                              \
            HCCL_ERROR("[%s] ptr [%s] is nullptr, return HCCL_E_PTR", __func__, #ptr); \
            return HCCL_E_PTR;                                                         \
        }                                                                              \
    } while (0)

/* 检查函数返回值, 记录指定日志, 并返回指定错误码 */
#define CHK_PRT_RET(result, exeLog, retCode) \
    do {                                     \
        if (UNLIKELY(result)) {              \
            exeLog;                          \
            return retCode;                  \
        }                                    \
    } while (0)

#define ACLCHECK(cmd)                                                                                           \
    do {                                                                                                        \
        aclError ret = cmd;                                                                                     \
        if (UNLIKELY(ret != ACL_SUCCESS)) {                                                                     \
            HCCL_ERROR("acl interface return err %s:%d, retcode: %d.\n", __FILE__, __LINE__, ret);              \
            if (ret == ACL_ERROR_RT_MEMORY_ALLOCATION) {                                                        \
                HCCL_ERROR("memory allocation error, check whether the current memory space is sufficient.\n"); \
            }                                                                                                   \
            return HCCL_E_RUNTIME;                                                                              \
        }                                                                                                       \
    } while (0)

#endif // AICPU_COMMON_LOG_H
