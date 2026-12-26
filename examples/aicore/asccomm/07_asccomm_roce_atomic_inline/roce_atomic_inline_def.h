/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file roce_atomic_inline_def.h
 * \brief Constants shared by the Hcomm RoCE atomic/inline example host and device code.
 */

#ifndef HCOMM_ROCE_ATOMIC_INLINE_DEF_H
#define HCOMM_ROCE_ATOMIC_INLINE_DEF_H

#include <cstdint>

#include "hccl/hccl.h"

namespace HcommRoceAtomicExample {

constexpr int32_t SUCCESS = 0;
constexpr int32_t FAIL = -1;

constexpr uint64_t COMM_BUF_SIZE = 4096U;

// Atomic results are 64-bit slots. Fetch slots stay local and are not validated.
constexpr uint64_t FAA_VALUE_OFFSET = 0U;
constexpr uint64_t FAA_FETCH_OFFSET = 128U;
constexpr uint64_t CAS_VALUE_OFFSET = 192U;
constexpr uint64_t CAS_FETCH_OFFSET = 320U;
constexpr uint64_t INLINE_VALUE_OFFSET = 384U;
constexpr uint64_t INLINE_SLOT_SIZE = 16U;
constexpr uint64_t INLINE_SLOT_GUARD_OFFSET = 8U;
constexpr uint64_t INLINE_INT8_OFFSET = INLINE_VALUE_OFFSET;
constexpr uint64_t INLINE_UINT8_OFFSET = INLINE_INT8_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_INT16_OFFSET = INLINE_UINT8_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_UINT16_OFFSET = INLINE_INT16_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_HALF_OFFSET = INLINE_UINT16_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_BFLOAT16_OFFSET = INLINE_HALF_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_INT32_OFFSET = INLINE_BFLOAT16_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_UINT32_OFFSET = INLINE_INT32_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_FLOAT_OFFSET = INLINE_UINT32_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_INT64_OFFSET = INLINE_FLOAT_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_UINT64_OFFSET = INLINE_INT64_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_DOUBLE_OFFSET = INLINE_UINT64_OFFSET + INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_VALUE_SIZE = 12U * INLINE_SLOT_SIZE;
constexpr uint64_t INLINE_GUARD_OFFSET = INLINE_VALUE_OFFSET + INLINE_VALUE_SIZE;
constexpr uint64_t INLINE_GUARD_SIZE = 16U;
constexpr uint64_t INLINE_GUARD_VALUE = 0xDEADBEEFCAFEBABEULL;
constexpr uint64_t INLINE_SLOT_VALUE_PADDING = 0xA5A5A5A5A5A5A5A5ULL;

constexpr uint64_t FAA_UINT64_ADD_VALUE = 100U;
constexpr int64_t FAA_INT64_ADD_VALUE = -100;
constexpr uint64_t CAS_UINT64_COMPARE_VALUE = 200U;
constexpr uint64_t CAS_UINT64_SWAP_VALUE = 300U;
constexpr int64_t CAS_INT64_COMPARE_VALUE = -200;
constexpr int64_t CAS_INT64_SWAP_VALUE = -300;

constexpr uint32_t HCOMM_WORKSPACE_SIZE = 512U;

inline uint32_t PeerRank(uint32_t rank, uint32_t rankNum) { return (rank + rankNum / 2U) % rankNum; }

enum TestResult : uint32_t {
    TEST_SUCCESS = 0U,
    TEST_HCOMM_INIT_FAILED = 1U,
    TEST_HCOMM_ATOMIC_FAA_FAILED = 2U,
    TEST_HCOMM_ATOMIC_CAS_FAILED = 3U,
    TEST_HCOMM_WRITE_VALUE_FAILED = 4U,
    TEST_HCOMM_COMMIT_FAILED = 5U,
    TEST_HCOMM_DRAIN_FAILED = 6U,
};

struct CommContext {
    uint64_t channelHandle;
    uint64_t localBufferAddr;
    uint64_t remoteBufferAddr;
    TestResult testResult;
};

} // namespace HcommRoceAtomicExample

#endif // HCOMM_ROCE_ATOMIC_INLINE_DEF_H
