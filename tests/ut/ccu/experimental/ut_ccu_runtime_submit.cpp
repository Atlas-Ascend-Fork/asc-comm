/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "acl/acl_rt.h"
#include "runtime/runtime/kernel.h"
#include "ccu_runtime_backend.h"
#include "ccu_runtime_external.h"
#include "ccu/experimental/ccu_resource_api.h"
#include "ccu_api/common/ccu_device_context.h"
#include "ccu_api/resource/common/ccu_var_event_res_mgr.h"
#include "ccu_api/resource/kernel/ccu_kernel_registry_mgr.h"
#include "detail/ccu_elf_metadata.h"
#include "detail/ccu_elf_resources.h"
#include "detail/jit_plan.h"

extern "C" ccu_status_t ccu_compiler_submit_by_instance(
    ccu_instance_t, const ccu_kernel_descriptor_t*, HcomCcuSchd, void*, const uint64_t*, uint32_t,
    const ccu_external_arg_t*, uint32_t);

namespace {
namespace detail = ccu::experimental::detail;
namespace resource = detail::resource_detail;
namespace metadata = detail::ccuElfMetadataDetail;

constexpr uint32_t kArgs = RT_CCU_SQE_ARGS_LEN + 1;
constexpr uint32_t kInstructions = kArgs + 1;
constexpr uint32_t kFirstInstruction = 100;
constexpr uint64_t kHandle = 42;
constexpr uint64_t kInternalHandle = 43;
constexpr uint64_t kAddress = 0x1000;
constexpr uint64_t kTimeoutMs = 100;
int primary;
int other;
int stream;
thread_local aclrtContext current = nullptr;

// 记录发起调用的线程，检查每次 rtCCULaunch 是否都在该线程上执行。
struct Trace {
    std::thread::id caller = std::this_thread::get_id();
    unsigned attempts = 0;
    unsigned accepted = 0;
    unsigned direct = 0;
    unsigned waits = 0;
    unsigned releases = 0;
    unsigned internalReleases = 0;
    bool failDeviceQuery = false;
    aclrtContext owner = &primary;
    bool failBind = false;
    bool failRegister = false;
    bool failRestore = false;
    int32_t device = 0;
    unsigned expectedWaits = 1;
    bool throwAfterAccept = false;
    bool rejectSecond = false;
    bool failAfterAccept = false;
};
Trace trace;

int32_t allocate(int32_t, uint32_t, uint32_t, uint32_t* start)
{
    *start = kFirstInstruction;
    return 0;
}

int32_t upload(int32_t, uint32_t, uint32_t, const void*, uint32_t) { return 0; }
int32_t query(ChannelHandle, HcommCcuChannelEntity*) { std::abort(); }

// 测试使用一个 rank，Kernel 描述符包含两个 die 的信息。
// 参数比单次下发上限多一个，需要调用两次 rtCCULaunch，便于模拟第一次成功、第二次失败的场景。
struct TestKernel {
    ccu_image_descriptor_t image{"dav-3510"};
    uint32_t index = 1;
    uint8_t plan[detail::kJitPlanHeaderSize]{};
    uint8_t instructions[kInstructions * resource::kInstructionBytes]{};
    uint8_t resources[resource::kHeaderSize + 1]{};
    uint32_t fields[10]{};
    ccu_elf_kernel_entry_t entries[2]{};
    ccu_kernel_descriptor_t descriptor{};

    static void put(uint8_t* bytes, uint32_t value) { std::memcpy(bytes, &value, sizeof(value)); }

    TestKernel()
    {
        std::copy_n(detail::kJitPlanMagic, sizeof(detail::kJitPlanMagic), plan);
        put(plan + 8, detail::kJitPlanVersion);
        put(plan + 12, kArgs);
        put(plan + 20, detail::kJitPlanRecordSize);
        put(resources + resource::Version * resource::kWordSize, resource::kVersion);
        put(resources + resource::NameSize * resource::kWordSize, 1);
        put(resources + resource::RelocationSize * resource::kWordSize, resource::kRecordSize);
        resources[resource::kHeaderSize] = 'k';
        size_t offset = 0;
        auto append = [&](uint16_t type, uint32_t value) {
            fields[offset++] = type | (sizeof(uint32_t) << 16);
            fields[offset++] = value;
        };
        append(metadata::kKernelType, metadata::kCcuKernelType);
        append(metadata::kInstructionCount, kInstructions);
        append(metadata::kMissionStart, 0);
        append(metadata::kMissionCount, kInstructions);
        append(metadata::kMaxArgs, kArgs);
        for (uint32_t die = 0; die < 2; ++die) {
            auto& entry = entries[die];
            entry.kernel_index = index;
            entry.die_id = die;
            entry.plan = plan;
            entry.plan_size = sizeof(plan);
            entry.instructions = instructions;
            entry.instruction_size = sizeof(instructions);
            entry.metadata = reinterpret_cast<const uint8_t*>(fields);
            entry.metadata_size = sizeof(fields);
            entry.resources = resources;
            entry.resources_size = sizeof(resources);
        }
        constexpr uint32_t flags = CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA |
                                   CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA |
                                   CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES;
        descriptor = {&image, 1, &index, kArgs, flags, entries, 2, 0};
    }
};

class CcuRuntimeSubmit : public testing::Test {
protected:
    TestKernel kernel;
    HcommCcuInstanceEntity pod{};
    HcommCcuDieMetadata die{};
    HcommCcuDieResRange block{10, kArgs, 0};
    HcommCcuDieResRange mission{7, 1, 0};
    ccu_instance_t instance = reinterpret_cast<uintptr_t>(&pod);
    uint64_t token = 0;

    void SetUp() override
    {
        current = &primary;
        trace = {};
        pod.header.version = HCOMM_CCU_INSTANCE_ENTITY_ABI_VERSION;
        pod.header.magicWord = HCOMM_CCU_INSTANCE_ENTITY_MAGIC_WORD;
        pod.header.size = sizeof(pod);
        pod.ccuDieNum = 1;
        pod.ccuVersion = 2;
        pod.ccuInsKey = 1;
        die.header.version = HCOMM_CCU_RES_ABI_VERSION;
        die.header.magicWord = HCOMM_CCU_DIE_METADATA_MAGIC_WORD;
        die.header.size = sizeof(die);
        die.enabled = 1;
        die.missionKey = 42;
        auto& res = pod.ccuDieReses[0];
        res.dieMetadata = &die;
        // 即使 Kernel 未申请某类资源，注册时也会读取其基址，因此测试中仍需提供这些资源信息。
        // 不同类型的资源分别编号，可以使用相同的编号范围。
        res.resTypeNum = 5;
        res.resTypes[0] = {&block, 1, 1, 0};    // BlockLoop
        res.resTypes[1] = {&block, 5, 1, 0};    // BlockCke
        res.resTypes[2] = {&block, 7, 1, 0};    // BlockXn
        res.resTypes[3] = {&block, 9, 1, 0};    // BlockGsa
        res.resTypes[4] = {&mission, 10, 1, 0}; // Mission
        pod.ascCustom[0] = reinterpret_cast<uintptr_t>(query);
        pod.ascCustom[1] = reinterpret_cast<uintptr_t>(allocate);
        pod.ascCustom[2] = reinterpret_cast<uintptr_t>(upload);
        // 申请一个外部变量，通过 token 检查同步准备失败时变量是否保留、同步完成后是否释放。
        ASSERT_EQ(ccu_reserve_external_var(instance, 0, 1, &token), CCU_STATUS_SUCCESS);
    }

    ccu_status_t submit(bool withExternal = false)
    {
        HcomCcuSchd schedule{};
        schedule.rankSize = 1;
        schedule.missionNum = 1;
        uint64_t args[kArgs]{};
        ccu_external_arg_t var{CCU_EXTERNAL_ARG_VAR, 1, &token, {}};
        return ccu_compiler_submit_by_instance(
            instance, &kernel.descriptor, schedule, &stream, args, kArgs, withExternal ? &var : nullptr,
            withExternal ? 1 : 0);
    }

    ccu_status_t sync() { return ccu_synchronize(instance, &stream, kTimeoutMs); }

    void verifyPending()
    {
        uint64_t va = 0;
        EXPECT_EQ(trace.waits, 0U);
        EXPECT_EQ(trace.releases, 0U);
        EXPECT_EQ(ccu_get_external_var_va(token, &va), CCU_STATUS_SUCCESS);
        EXPECT_EQ(va, kAddress);
        // 上一批任务尚未完成同步，此时提交新任务应返回 BUSY，且不能再次调用 rtCCULaunch。
        const auto before = trace.attempts;
        EXPECT_EQ(submit(), CCU_STATUS_BUSY);
        EXPECT_EQ(trace.attempts, before);
    }

    void verifyDrained(unsigned attempts, unsigned accepted, unsigned direct)
    {
        uint64_t va = 0;
        EXPECT_EQ(trace.attempts, attempts);
        EXPECT_EQ(trace.accepted, accepted);
        EXPECT_EQ(trace.direct, direct);
        EXPECT_EQ(trace.waits, 1U);
        EXPECT_EQ(trace.releases, 1U);
        EXPECT_EQ(ccu_get_external_var_va(token, &va), CCU_STATUS_INVALID_ARGUMENT);
    }
};
} // namespace

// 仅在本测试程序中模拟设备、驱动和资源管理器接口，以便在没有实际设备时验证下发和同步逻辑。
extern "C" {
aclError aclrtGetDevice(int32_t* device)
{
    *device = trace.failBind ? 1 : trace.device;
    return ACL_SUCCESS;
}
aclError aclrtSetDevice(int32_t device)
{
    EXPECT_EQ(device, 0);
    if (trace.failBind || (trace.failRegister && std::this_thread::get_id() != trace.caller))
        return 1;
    current = &primary;
    return ACL_SUCCESS;
}
aclError aclrtGetCurrentContext(aclrtContext* context)
{
    *context = current;
    return ACL_SUCCESS;
}
aclError aclrtSetCurrentContext(aclrtContext context)
{
    if (trace.failRestore)
        return 1;
    current = context;
    return ACL_SUCCESS;
}
rtError_t rtCCULaunch(rtCcuTaskInfo_t* task, rtStream_t target)
{
    EXPECT_EQ(target, &stream);
    EXPECT_EQ(task->instStartId, kFirstInstruction + trace.attempts * RT_CCU_SQE_ARGS_LEN);
    trace.direct += std::this_thread::get_id() == trace.caller;
    ++trace.attempts;
    // 模拟 Runtime 检查当前 Context 是否与 Stream 所属的 Context 一致。
    if (current != trace.owner || (trace.rejectSecond && trace.attempts == 2))
        return 1;
    ++trace.accepted;
    if (trace.throwAfterAccept)
        throw 1;
    // 模拟设备已接收任务，但下发接口仍返回错误的场景。
    return trace.failAfterAccept ? 1 : 0;
}
aclError aclrtSynchronizeStreamWithTimeout(aclrtStream target, int32_t)
{
    EXPECT_EQ(target, &stream);
    EXPECT_EQ(trace.releases, 0U);
    ++trace.waits;
    return ACL_SUCCESS;
}
aclError aclrtSynchronizeDeviceWithTimeout(int32_t) { std::abort(); }
aclError aclrtDeviceTaskAbort(int32_t, uint32_t) { std::abort(); }
aclError aclrtStreamQuery(aclrtStream, aclrtStreamStatus*) { std::abort(); }
aclError aclrtStreamAbort(aclrtStream) { std::abort(); }
const char* aclGetRecentErrMsg() { std::abort(); }
ccu_result asccomm_ccu_variable_reserved(CcuInsHandle, uint8_t, uint32_t, ccu_variable_handle* handle)
{
    *handle = kHandle;
    return ccu_result::CCU_SUCCESS;
}
ccu_result asccomm_ccu_variable_get_addr(ccu_variable_handle, uint32_t, uint64_t* address)
{
    *address = kAddress;
    return ccu_result::CCU_SUCCESS;
}
ccu_result asccomm_ccu_event_reserved(CcuInsHandle, uint8_t, uint32_t, ccu_event_handle*) { std::abort(); }
ccu_result asccomm_ccu_event_get_addr(ccu_event_handle, uint32_t, uint64_t*) { std::abort(); }
}

namespace asc {
int32_t get_current_ccu_device_logic_id()
{
    if (trace.failDeviceQuery && trace.waits != 0) {
        trace.failDeviceQuery = false;
        return -1;
    }
    return trace.device;
}
ccu_var_event_res_mgr& ccu_var_event_res_mgr::get_instance(int32_t)
{
    static ccu_var_event_res_mgr manager;
    return manager;
}
ccu_result ccu_var_event_res_mgr::release_by_handle(uint64_t handle)
{
    EXPECT_EQ(trace.device, 0);
    EXPECT_EQ(trace.waits, trace.expectedWaits);
    if (handle == kInternalHandle) {
        ++trace.internalReleases;
    } else {
        EXPECT_EQ(handle, kHandle);
        ++trace.releases;
    }
    return ccu_result::CCU_SUCCESS;
}
ccu_result ccu_var_event_res_mgr::acquire(
    HcommCcuInstanceEntity, asc_ccu_res_repository&, ccu_var_event_type type, uint8_t, uint32_t count, uint64_t& handle)
{
    EXPECT_EQ(type, ccu_var_event_type::variable);
    EXPECT_EQ(count, kArgs);
    handle = kInternalHandle;
    return ccu_result::CCU_SUCCESS;
}
ccu_result ccu_var_event_res_mgr::get_event_cke_id(uint64_t, uint32_t, uint8_t&, uint32_t&) const { std::abort(); }
ccu_result ccu_var_event_res_mgr::get_variable_xn_id(uint64_t handle, uint32_t, uint8_t& die, uint32_t& id) const
{
    die = 0;
    id = handle == kInternalHandle ? 10 : 9;
    return ccu_result::CCU_SUCCESS;
}
ccu_kernel_registry_mgr::~ccu_kernel_registry_mgr() = default;
ccu_kernel_registry::~ccu_kernel_registry() = default;
ccu_kernel_registry_mgr& ccu_kernel_registry_mgr::get_instance(int32_t)
{
    static ccu_kernel_registry_mgr manager;
    return manager;
}
ccu_kernel_registry* ccu_kernel_registry_mgr::get(HcommCcuInstanceEntity) const
{
    static ccu_kernel_registry registry;
    return &registry;
}
asc_ccu_res_snapshot* ccu_kernel_registry::get_res_snapshot()
{
    static asc_ccu_res_snapshot snapshot;
    return &snapshot;
}
asc_ccu_res_repository& asc_ccu_res_snapshot::get_ccu_res_repo()
{
    static asc_ccu_res_repository repo;
    return repo;
}
} // namespace asc

TEST_F(CcuRuntimeSubmit, PartialSubmissionIsNotReplayed)
{
    trace.rejectSecond = true;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyDrained(2, 1, 2);
}

TEST_F(CcuRuntimeSubmit, ErrorAfterAcceptanceStopsBatch)
{
    trace.failAfterAccept = true;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyDrained(1, 1, 1);
}

TEST_F(CcuRuntimeSubmit, RetryOnlySyncAfterBindFailure)
{
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    trace.failBind = true;
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    trace.failBind = false;
    verifyPending();
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    verifyDrained(2, 2, 2);
}

TEST_F(CcuRuntimeSubmit, RetryPreservesPartialSubmissionError)
{
    trace.rejectSecond = true;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    trace.failBind = true;
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    trace.failBind = false;
    verifyPending();
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyDrained(2, 1, 2);
}

TEST_F(CcuRuntimeSubmit, CallerContextSurvivesRegistrationAndSync)
{
    current = trace.owner = &other;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(current, &other);
    verifyDrained(2, 2, 2);
}

TEST_F(CcuRuntimeSubmit, FailedContextRestorePreservesPending)
{
    current = trace.owner = &other;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    trace.failRestore = true;
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyPending();
    trace.failRestore = false;
    current = &other;
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    verifyDrained(2, 2, 2);
}

TEST_F(CcuRuntimeSubmit, MismatchedStreamIsNeverRetried)
{
    current = &other;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(current, &other);
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyDrained(1, 0, 1);
}

TEST_F(CcuRuntimeSubmit, WrongDeviceDoesNotReleaseReservations)
{
    trace.device = 1;
    trace.expectedWaits = 0;
    EXPECT_EQ(submit(), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_EQ(trace.attempts, 0U);
    EXPECT_EQ(trace.releases, 0U);
    trace.device = 0;
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(trace.releases, 1U);
}

TEST_F(CcuRuntimeSubmit, WrongDeviceDestroyPreservesContextHandle)
{
    trace.expectedWaits = 0;
    ASSERT_EQ(sync(), CCU_STATUS_SUCCESS);
    ASSERT_EQ(trace.releases, 1U);

    ccu_context_options_t options{};
    options.struct_size = sizeof(options);
    options.default_sync_timeout_ms = kTimeoutMs;
    options.abort_timeout_ms = kTimeoutMs;
    ccu_context_t* context = nullptr;
    ASSERT_EQ(ccu_context_create(&options, &context), CCU_STATUS_SUCCESS);
    ASSERT_EQ(ccu_context_bind_instance(context, &instance), CCU_STATUS_SUCCESS);
    token = 0;
    ASSERT_EQ(ccu_reserve_external_var(instance, 0, 1, &token), CCU_STATUS_SUCCESS);
    auto* saved = context;
    trace.device = 1;
    EXPECT_EQ(ccu_context_destroy(&context), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_EQ(context, saved);
    EXPECT_EQ(trace.releases, 1U);

    trace.device = 0;
    EXPECT_EQ(ccu_context_destroy(&context), CCU_STATUS_SUCCESS);
    EXPECT_EQ(context, nullptr);
    EXPECT_EQ(trace.releases, 2U);
    uint64_t va = 0;
    EXPECT_EQ(ccu_get_external_var_va(token, &va), CCU_STATUS_INVALID_ARGUMENT);
}

TEST_F(CcuRuntimeSubmit, LeaseQueryFailurePreservesContextAcrossBatches)
{
    current = trace.owner = &other;
    ASSERT_EQ(submit(true), CCU_STATUS_SUCCESS);
    // 模拟任务执行完成后，释放内部 XN 资源时查询当前设备失败。
    trace.failDeviceQuery = true;
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_FALSE(trace.failDeviceQuery);
    EXPECT_EQ(current, &other);
    EXPECT_EQ(trace.waits, 1U);
    EXPECT_EQ(trace.internalReleases, 0U);
    EXPECT_EQ(trace.releases, 0U);
    EXPECT_EQ(submit(), CCU_STATUS_BUSY);
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(trace.internalReleases, 1U);
    verifyDrained(2, 2, 2);

    // 上一批任务清理失败并重试成功后，验证下一批任务仍能使用原来的 Context 和 Stream 正常执行。
    trace = {};
    trace.owner = &other;
    token = 0;
    ASSERT_EQ(ccu_reserve_external_var(instance, 0, 1, &token), CCU_STATUS_SUCCESS);
    ASSERT_EQ(submit(true), CCU_STATUS_SUCCESS);
    EXPECT_EQ(sync(), CCU_STATUS_SUCCESS);
    EXPECT_EQ(current, &other);
    EXPECT_EQ(trace.internalReleases, 1U);
    verifyDrained(2, 2, 2);
}

TEST_F(CcuRuntimeSubmit, FailedRegistrationBindStopsBeforeLaunch)
{
    trace.failRegister = true;
    trace.expectedWaits = 0;
    EXPECT_EQ(submit(), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_EQ(trace.attempts, 0U);
    EXPECT_EQ(trace.releases, 1U);
}

TEST_F(CcuRuntimeSubmit, ExceptionAfterAcceptanceIsNotReplayed)
{
    trace.throwAfterAccept = true;
    ASSERT_EQ(submit(), CCU_STATUS_SUCCESS);
    trace.failBind = true;
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    trace.failBind = false;
    verifyPending();
    EXPECT_EQ(sync(), CCU_STATUS_RUNTIME_ERROR);
    verifyDrained(1, 1, 1);
}

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
