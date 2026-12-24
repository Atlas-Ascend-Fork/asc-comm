/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_PRIMITIVES_INTERNAL_H
#define ASCCOMM_PRIMITIVES_INTERNAL_H

// 内部编排原语（地址语义 notify），仅框架组件（mc2_server）消费；刻意不进公共头契约，
// 调用方需 ASCCOMM_ENABLE_INTERNAL_APIS 显式开启。转正路径：发布本头或撤掉宏门控。
#include "asccomm_primitives.h" // ThreadHandle and the remaining primitives stay in the public header

#ifdef ASCCOMM_ENABLE_INTERNAL_APIS

#ifdef __cplusplus
extern "C" {
#endif

ASCCOMM_API int32_t
asccomm_addr_notify_wait_on_thread(ThreadHandle thread, uint64_t waitAddr, uint64_t valueAddr, uint8_t last);
ASCCOMM_API int32_t asccomm_addr_notify_record_on_thread(ThreadHandle thread, uint64_t recordAddr, uint64_t valueAddr);

/**
 * @brief 退役线程的 RTSQ takeover 上下文：注销 hcomm 完成回调、丢弃旧代账本并清除其粘性错误标记，
 *        之后这些线程的首次提交按首次注册重新建账本。用于快恢后 RTSQ 被原位复位或通信域销毁的场景。
 *        建账前置毒（尚无账本）的线程同样按句柄清除。
 * @param[in] threads 线程句柄数组（HcommThreadEntity 地址），句柄为 0 时忽略。
 * @param[in] threadNum 线程句柄个数。
 * @return int32_t ASCCOMM_SUCCESS 表示成功，ASCCOMM_E_PARA 表示入参非法，
 *         ASCCOMM_E_UNAVAIL 表示无法注销 hcomm 回调（接口缺失或调用失败），注销失败的句柄可重试。
 * @note 快恢时须在通信域恢复完成之后、重新下发之前调用，通信域销毁时亦可调用；
 *       调用期间这些线程上不能有在途提交，在途的 hcomm 完成回调无需等待。
 *       返回 ASCCOMM_E_UNAVAIL 时逻辑上下文已退役，注销失败的句柄处于待注销态并会拒绝重建账本，
 *       须重试退役直至成功。
 */
ASCCOMM_API int32_t asccomm_rtsq_takeover_retire(ThreadHandle* threads, uint32_t threadNum);

#ifdef __cplusplus
}
#endif

#endif // ASCCOMM_ENABLE_INTERNAL_APIS

#endif // ASCCOMM_PRIMITIVES_INTERNAL_H
