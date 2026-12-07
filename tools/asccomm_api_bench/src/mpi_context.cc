/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "mpi_context.h"

#include <stdexcept>

#include "mpi_coordinator.h"
#include "options.h"

namespace asccomm_api_bench {
namespace {
void CheckMpi(int ret, const char* operation)
{
    if (ret != MPI_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed, ret=" + std::to_string(ret));
}
} // namespace

RankContext DiscoverMpiContext(MPI_Comm comm, const Options& options)
{
    MpiCoordinator coordinator(comm);
    std::string local_error;
    try {
        ValidateOptions(options);
        if (options.ranks != coordinator.Size() || options.ranks % options.devices_per_node != 0)
            throw std::invalid_argument("MPI world must match -n and be divisible by -p");
    } catch (const std::exception& error) {
        local_error = error.what();
    }
    if (!coordinator.AllTrue(local_error.empty()))
        throw std::invalid_argument(
            local_error.empty() ? "another rank rejected MPI topology parameters" : local_error);

    char processor[MPI_MAX_PROCESSOR_NAME] = {};
    int processor_length = 0;
    CheckMpi(MPI_Get_processor_name(processor, &processor_length), "MPI_Get_processor_name");
    RankContext context;
    try {
        if (processor_length <= 0 || processor_length > MPI_MAX_PROCESSOR_NAME)
            throw std::invalid_argument("MPI returned an invalid processor-name length");
        // Match hccl_api_test: equally sized nodes receive consecutive global ranks,
        // and each rank uses global_rank % npus_per_node as its local device slot.
        // The launcher checks actual node placement using boot IDs before exec.
        context.global_rank = coordinator.Rank();
        context.world_size = coordinator.Size();
        context.local_rank = context.global_rank % options.devices_per_node;
        context.local_size = options.devices_per_node;
        context.node_index = context.global_rank / options.devices_per_node;
        context.node_count = context.world_size / options.devices_per_node;
        context.device_id = context.local_rank;
        context.hostname.assign(processor, static_cast<size_t>(processor_length));
        ValidateRankContext(options, context);
    } catch (const std::exception& error) {
        local_error = error.what();
    }
    const bool valid = coordinator.AllTrue(local_error.empty());
    if (!valid)
        throw std::invalid_argument(local_error.empty() ? "another rank has incompatible MPI placement" : local_error);
    return context;
}

} // namespace asccomm_api_bench
