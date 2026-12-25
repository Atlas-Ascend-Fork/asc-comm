/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file roce_normal_rw_def.h
 * \brief Constants shared by the Hcomm RoCE normal write/read example host and device code.
 */

#ifndef ROCE_NORMAL_RW_DEF_H
#define ROCE_NORMAL_RW_DEF_H

#include <cstdint>

#include "hccl/hccl.h"

namespace HcommRoceExample {

constexpr int32_t SUCCESS = 0;
constexpr int32_t FAIL = -1;

constexpr uint32_t DEFAULT_DATA_SIZE = 256U;
#ifdef ASCCOMM_ROCE_BACKEND_MLX5
// The MLX5 RoCE write_nbi/read_nbi data plane requires 0 < len <= 1GB.
constexpr uint64_t MAX_DATA_SIZE = 1ULL << 30U;
constexpr uint64_t MIN_DATA_SIZE = 1U;
#else
constexpr uint64_t MAX_DATA_SIZE = (1ULL << 31U) - 1ULL;
constexpr uint64_t MIN_DATA_SIZE = 0U;
#endif
constexpr uint64_t MIN_COMM_BUFFER_SIZE = 64U;
constexpr uint64_t SOURCE_DATA_OFFSET = 0U;

// Adjust this list to change the default WQE payload-length coverage.
constexpr uint64_t TEST_DATA_SIZES[] = {
    MIN_DATA_SIZE,
    DEFAULT_DATA_SIZE,
    MAX_DATA_SIZE,
};

inline uint32_t PeerRank(uint32_t rank, uint32_t rankNum) { return (rank + rankNum / 2U) % rankNum; }

constexpr uint32_t HCOMM_WORKSPACE_SIZE = 512U;

enum TestResult : uint32_t {
    TEST_SUCCESS = 0U,
    TEST_HCOMM_INIT_FAILED = 1U,
    TEST_HCOMM_WRITE_FAILED = 2U,
    TEST_HCOMM_READ_FAILED = 3U,
    TEST_HCOMM_COMMIT_FAILED = 4U,
    TEST_HCOMM_DRAIN_FAILED = 5U,
    TEST_HCOMM_LOCK_FAILED = 6U,
    TEST_HCOMM_UNLOCK_FAILED = 7U,
};

struct CommContext {
    uint64_t channelHandle;
    uint64_t localBufferAddr;
    uint64_t remoteBufferAddr;
    TestResult testResult;
    uint64_t dataSize;
};

} // namespace HcommRoceExample

#endif // ROCE_NORMAL_RW_DEF_H
