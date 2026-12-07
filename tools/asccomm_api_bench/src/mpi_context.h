/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_API_BENCH_MPI_CONTEXT_H
#define ASCCOMM_API_BENCH_MPI_CONTEXT_H

#include <mpi.h>
#include "rank_context.h"

namespace asccomm_api_bench {

// Every rank calls this before binding a device. Match the legacy runner's
// global-rank modulo mapping for equally sized nodes with contiguous ranks.
// The launcher checks physical node identity before backend startup.
// The communicator is borrowed; no shared-memory communicator is required.
// Parameter/placement failures are coordinated. Transport failures propagate;
// callers must MPI_Abort rather than attempting another collective.
RankContext DiscoverMpiContext(MPI_Comm comm, const Options& options);

} // namespace asccomm_api_bench
#endif
