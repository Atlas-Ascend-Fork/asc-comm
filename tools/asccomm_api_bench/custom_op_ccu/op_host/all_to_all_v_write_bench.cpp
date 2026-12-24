/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// Reused from hccl_api_test 138ac18b6c496ca3faebab0fa8e8038757ec19a7
// Original source: custom_op_ccu/op_host/all_to_all_v_write_custom_v3.cpp

#include "../op_kernel/all_to_all_v_write_bench_tiling.h"
#include "register/op_def_registry.h"
#include "tiling/platform/platform_ascendc.h"
#include "tiling/tiling_api.h"
#include "ccu_collective_common.h"
#include "hccl/hccl_types.h"
#include "write_case_validation.h"

namespace optiling {

constexpr int MAX_RANK_DIM = 384;

static ge::graphStatus AllToAllVWriteCustomTilingFunc(gert::TilingContext* context)
{
    if (CheckCollectiveInputs(context, 6) != ge::GRAPH_SUCCESS) {
        return ge::GRAPH_FAILED;
    }
    const char* group = context->GetAttrs()->GetAttrPointer<char>(0);
    const int64_t step_size = *context->GetAttrs()->GetAttrPointer<int64_t>(1);
    const int64_t rank_size = *context->GetAttrs()->GetAttrPointer<int64_t>(2);
    const bool sqrt1_flag = *context->GetAttrs()->GetAttrPointer<bool>(4);
    const bool sqrt2_flag = *context->GetAttrs()->GetAttrPointer<bool>(5);
    const uint64_t input_count = GetInputElementCount(context);
    const auto input_type = context->GetInputDesc(0)->GetDataType();
    const auto output_type = context->GetOutputDesc(0)->GetDataType();
    const auto type_size = GetDataTypeSizeUsed(input_type);
    const auto* receive_window = context->GetAttrs()->GetAttrPointer<int64_t>(8);
    if (group == nullptr || rank_size <= 0 || rank_size > MAX_RANK_DIM || step_size != 0 || sqrt1_flag || sqrt2_flag ||
        receive_window == nullptr || *receive_window == 0 ||
        !asccomm_api_bench_device::ValidWriteCase(input_count, rank_size, type_size)) {
        ERROR_LOG(
            "AllToAllVWrite requires the legacy equal-peer shape and a valid receive window, group[%s] rankSize[%lld] "
            "maxRankDim[%d] stepSize[%lld] sqrt1[%d] sqrt2[%d] inputCount[%llu] typeSize[%zu] receiveWindow[%lld]",
            group == nullptr ? "null" : group, static_cast<long long>(rank_size), MAX_RANK_DIM,
            static_cast<long long>(step_size), static_cast<int>(sqrt1_flag), static_cast<int>(sqrt2_flag),
            static_cast<unsigned long long>(input_count), static_cast<size_t>(type_size),
            receive_window == nullptr ? -1LL : static_cast<long long>(*receive_window));
        return ge::GRAPH_FAILED;
    }

    context->SetBlockDim(MC2_CCU_BLOCK_DIM);
    context->SetTilingKey(MC2_CCU_TILING_KEY);
    // Reused old workspace layout: two sizes and two offsets per peer.
    if (SetLibWorkspaceSize(context, static_cast<uint64_t>(rank_size) * 4U * sizeof(uint64_t)) != ge::GRAPH_SUCCESS) {
        return ge::GRAPH_FAILED;
    }

    auto* tiling = context->GetTilingData<AllToAllVWriteBenchTilingData>();
    if (tiling == nullptr) {
        ERROR_LOG("Failed to get AllToAllVWriteBench tiling data");
        return ge::GRAPH_FAILED;
    }
    tiling->param.K = input_count / static_cast<uint64_t>(rank_size);
    tiling->param.dataTypeSize = static_cast<uint32_t>(type_size);
    tiling->param.receiveWindow = static_cast<uint64_t>(*receive_window);
    tiling->param.rankDim = static_cast<uint32_t>(rank_size);
    tiling->param.dataType = GetHcclDataType(input_type);

    AscendC::Mc2CcTilingConfig config(
        group, static_cast<uint32_t>(::HCCL_CMD_HALF_ALLTOALLV), "", 0, GetHcclDataType(output_type),
        GetHcclDataType(input_type));
    config.SetStepSize(0);
    if (ApplyRuntimeCcuConfig(config, context, 6) != ge::GRAPH_SUCCESS) {
        return ge::GRAPH_FAILED;
    }
    if (config.GetTiling(tiling->mc2InitTiling) != 0 || config.GetTiling(tiling->mc2CcTiling) != 0) {
        return ge::GRAPH_FAILED;
    }
    return ge::GRAPH_SUCCESS;
}

} // namespace optiling

namespace ge {

static graphStatus InferShape(gert::InferShapeContext* context)
{
    if (context == nullptr || context->GetInputShape(0) == nullptr || context->GetOutputShape(0) == nullptr ||
        context->GetAttrs() == nullptr || context->GetInputShape(0)->GetDimNum() != 2) {
        return GRAPH_FAILED;
    }
    if (context->GetAttrs()->GetAttrPointer<int64_t>(2) == nullptr) {
        return GRAPH_FAILED;
    }
    const auto* input = context->GetInputShape(0);
    const int64_t out_dim0 = *context->GetAttrs()->GetAttrPointer<int64_t>(2);
    if (out_dim0 <= 0 || out_dim0 > 384) {
        return GRAPH_FAILED;
    }
    auto* output = context->GetOutputShape(0);
    output->SetDimNum(0);
    output->AppendDim(input->GetDim(0) < 0 ? input->GetDim(0) : out_dim0);
    output->AppendDim(input->GetDim(1));
    return GRAPH_SUCCESS;
}

static graphStatus InferDataType(gert::InferDataTypeContext* context)
{
    context->SetOutputDataType(0, context->GetInputDataType(0));
    return GRAPH_SUCCESS;
}

} // namespace ge

namespace ops {

class AllToAllVWriteBench : public OpDef {
public:
    explicit AllToAllVWriteBench(const char* name) : OpDef(name)
    {
        this->Input("x1")
            .ParamType(REQUIRED)
            .DataType(MC2_CCU_DTYPES)
            .Format(MC2_CCU_FORMATS)
            .UnknownShapeFormat(MC2_CCU_FORMATS);
        this->Input("input_splits")
            .ParamType(REQUIRED)
            .DataType(MC2_CCU_SPLIT_DTYPES)
            .Format(MC2_CCU_FORMATS)
            .UnknownShapeFormat(MC2_CCU_FORMATS);
        this->Input("output_splits")
            .ParamType(REQUIRED)
            .DataType(MC2_CCU_SPLIT_DTYPES)
            .Format(MC2_CCU_FORMATS)
            .UnknownShapeFormat(MC2_CCU_FORMATS);
        this->Output("y")
            .ParamType(REQUIRED)
            .DataType(MC2_CCU_DTYPES)
            .Format(MC2_CCU_FORMATS)
            .UnknownShapeFormat(MC2_CCU_FORMATS);
        this->Attr("group").AttrType(REQUIRED).String();
        this->Attr("step_size").AttrType(OPTIONAL).Int(0);
        this->Attr("out_dim0").AttrType(OPTIONAL).Int(0);
        this->Attr("tile_k").AttrType(OPTIONAL).Int(512);
        this->Attr("sqrt1_flag").AttrType(OPTIONAL).Bool(false);
        this->Attr("sqrt2_flag").AttrType(OPTIONAL).Bool(false);
        this->Attr("algorithm").AttrType(OPTIONAL).String("");
        this->Attr("comm_engine").AttrType(REQUIRED).Int();
        this->Attr("receive_window").AttrType(REQUIRED).Int();
        OpAICoreConfig config;
        config.DynamicCompileStaticFlag(true)
            .DynamicFormatFlag(true)
            .DynamicRankSupportFlag(true)
            .DynamicShapeSupportFlag(true)
            .NeedCheckSupportFlag(false)
            .PrecisionReduceFlag(true)
            .ExtendCfgInfo("aclnnSupport.value", "support_aclnn")
            .ExtendCfgInfo("jitCompile.flag", "static_false")
            .ExtendCfgInfo("multiKernelSupportDynamicGraph.value", "multi_kernel");
        this->AICore().SetTiling(optiling::AllToAllVWriteCustomTilingFunc);
        this->AICore().AddConfig("ascend950", config);
        this->AICore().AddConfig("ascend960dt", config);
        this->SetInferShape(ge::InferShape);
        this->SetInferDataType(ge::InferDataType);
        this->EnableFallBack();
        this->MC2().HcclGroup("group");
        this->MC2().HcclServerType(HcclServerType::CCU);
    }
};

OP_ADD(AllToAllVWriteBench);
IMPL_OP(AllToAllVWriteBench).CalcOpParam(ge::CommonCcuMc2CalcParamFunc).GenerateTask(ge::CommonCcuMc2GenTask);

} // namespace ops
