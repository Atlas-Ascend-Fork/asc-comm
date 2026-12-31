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
#include <thread>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "ccu_launch_profiling.h"
#include "ccu_runtime_backend.h"
#include "detail/ccu_elf_resources.h"
#include "detail/jit_plan.h"

#include "profiling/aprof_pub.h"
#include "runtime/rt_external_base.h"

extern "C" {
void FakeDeviceCommand(uint32_t type, uint64_t mask, uint32_t device);
void FakeProfApiReset(int32_t registerTypeResult);
void FakeProfApiCommand(uint32_t type, uint64_t profSwitch);
void FakeProfApiClearEvents();
void FakeProfApiSetItemId(uint64_t id);
void FakeProfApiSetClock(uint64_t start, uint64_t step);
void FakeProfApiFailTaskReport(uint32_t task);
std::size_t FakeProfApiEventCount();
const char* FakeProfApiEvent(std::size_t index);
uint32_t FakeProfApiEventNumber(std::size_t index);
uint32_t FakeProfApiEventLevel(std::size_t index);
uint32_t FakeProfApiEventType(std::size_t index);
uint32_t FakeProfApiEventThreadId(std::size_t index);
uint32_t FakeProfApiEventDataLen(std::size_t index);
uint64_t FakeProfApiEventBeginTime(std::size_t index);
uint64_t FakeProfApiEventEndTime(std::size_t index);
uint64_t FakeProfApiEventTimeStamp(std::size_t index);
uint64_t FakeProfApiEventItemId(std::size_t index);
const char* FakeProfApiEventText(std::size_t index);
void FakeRuntimeSetLastTask(uint32_t task, uint32_t stream);
uint32_t FakeProfApiTask(std::size_t index);
uint32_t FakeProfApiStream(std::size_t index);
bool FakeProfApiMatchesTaskIdentity(std::size_t index, uint8_t die, uint8_t mission, uint16_t instr);
void FakeRuntimeReset(int32_t queryResult);
void FakeRuntimeSetQueryResult(int32_t result);
ccu_status_t ccu_context_create(const ccu_context_options_t* options, ccu_context_t** context);
ccu_status_t ccu_context_destroy(ccu_context_t** context);
ccu_status_t ccu_compiler_submit(
    ccu_context_t* context, const ccu_kernel_descriptor_t* descriptor, void* stream, const uint64_t* arguments,
    uint32_t argumentCount, const void* externalArguments, uint32_t externalArgumentCount);
}

namespace {
namespace profiling = ccu::runtime::profiling;

class TestBackend final : public ccu::runtime::Backend {
public:
    ccu_status_t contextCreate(void*, void** context, uint32_t* rank, uint32_t* rankSize) noexcept override
    {
        ccu::runtime::profiling::DeviceCapture::record(3);
        *context = this;
        *rank = 0;
        *rankSize = 2;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t contextDestroy(void*) noexcept override { return CCU_STATUS_SUCCESS; }

    ccu_status_t externalEventVa(void*, uint32_t, uint32_t, void**, uint64_t*) noexcept override
    {
        return CCU_STATUS_INVALID_ARGUMENT;
    }

    ccu_status_t externalXnVa(void*, uint32_t, uint32_t, void**, uint64_t*) noexcept override
    {
        return CCU_STATUS_INVALID_ARGUMENT;
    }

    ccu_status_t externalEventRelease(void*, void*) noexcept override { return CCU_STATUS_INVALID_ARGUMENT; }

    ccu_status_t externalXnRelease(void*, void*) noexcept override { return CCU_STATUS_INVALID_ARGUMENT; }

    ccu_status_t selectDie(void*, HcomCcuSchd, uint32_t* dieId) noexcept override
    {
        *dieId = 0;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t launch(
        void*, const ccu_kernel_descriptor_t*, uint32_t, void* stream, HcomCcuSchd, uint32_t, const uint64_t*, uint32_t,
        const ccu::runtime::BackendExternalArg*, uint32_t, const ccu_jit_action_t*, uint32_t,
        void** launchHandle) noexcept override
    {
        ++launchCount;
        if (auto* profile = ccu::runtime::profiling::LaunchScope::take(3, stream)) {
            std::thread worker([this, profile]() { submitTasks(*profile); });
            worker.join();
        }
        *launchHandle = this;
        return CCU_STATUS_SUCCESS;
    }

    ccu::runtime::BackendSyncResult synchronize(void*, uint64_t, uint64_t) noexcept override
    {
        return {CCU_STATUS_SUCCESS, ccu::runtime::CCU_ABORT_NONE, true};
    }

    ccu_status_t launchDestroy(void*) noexcept override { return CCU_STATUS_SUCCESS; }

    void submitTasks(profiling::LaunchContext& profile)
    {
        submitted = 0;
        profile.beginSubmission();
        for (uint32_t i = 0; i < taskCount; ++i) {
            const uint32_t task = firstTask + i;
            if (task == failSubmitTask)
                return;
            ++submitted;
            FakeRuntimeSetLastTask(task, 41U);
            if (submitted == taskCount)
                profile.finishSubmission();
            if (task == failQueryTask)
                FakeRuntimeSetQueryResult(-1);
            profile.captureTask(1U, 7U, 0x1234U);
            if (task == failQueryTask)
                FakeRuntimeSetQueryResult(0);
            if (switchAfterFirst && submitted == 1U) {
                FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U, 3U);
                EXPECT_EQ(profiling::currentSession(3), 0U);
                FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 3U);
            }
        }
    }

    uint32_t firstTask = 331U;
    uint32_t taskCount = 2U;
    uint32_t submitted = 0U;
    uint32_t failSubmitTask = UINT32_MAX;
    uint32_t failQueryTask = UINT32_MAX;
    bool switchAfterFirst = false;
    uint32_t launchCount = 0;
};

void put32(std::vector<uint8_t>& bytes, size_t offset, uint32_t value)
{
    for (uint32_t byte = 0; byte < sizeof(value); ++byte)
        bytes[offset + byte] = static_cast<uint8_t>(value >> (byte * 8));
}

std::vector<uint8_t> makeElfResources(const char* name)
{
    namespace resource = ccu::experimental::detail::resource_detail;
    const size_t length = std::strlen(name);
    std::vector<uint8_t> bytes(resource::kHeaderSize + length, 0);
    put32(bytes, resource::Version * resource::kWordSize, resource::kVersion);
    put32(bytes, resource::NameSize * resource::kWordSize, static_cast<uint32_t>(length));
    put32(bytes, resource::RelocationSize * resource::kWordSize, resource::kRecordSize);
    std::copy_n(name, length, bytes.begin() + resource::kHeaderSize);
    return bytes;
}

std::vector<uint8_t> makeEmptyJitPlan()
{
    // Use the runtime's JITPLAN header with zero arguments and zero entries.
    namespace jit = ccu::experimental::detail;
    std::vector<uint8_t> plan(jit::kJitPlanHeaderSize, 0);
    std::copy(std::begin(jit::kJitPlanMagic), std::end(jit::kJitPlanMagic), plan.begin());
    put32(plan, 8, jit::kJitPlanVersion);
    put32(plan, 20, jit::kJitPlanRecordSize);
    return plan;
}

std::vector<uint8_t> makeElfMetadata(uint32_t instructionCount)
{
    // TLV: type(2) + length(2) + value(4). Required by the runtime:
    // kernelType, instructionCount, missionStart, missionCount, maxArgs.
    const uint32_t fields[][2] = {
        {0x0101U, 8U},               // kernelType = KERNEL_FUNCTION_TYPE_CCU
        {0x0201U, instructionCount}, // instructionCount
        {0x0202U, 0U},               // missionStart
        {0x0203U, 1U},               // missionCount
        {0x0207U, 0U},               // maxArgs
    };
    std::vector<uint8_t> metadata;
    for (const auto& field : fields) {
        metadata.push_back(static_cast<uint8_t>(field[0]));
        metadata.push_back(static_cast<uint8_t>(field[0] >> 8));
        metadata.push_back(4U);
        metadata.push_back(0U);
        for (uint32_t byte = 0; byte < 4; ++byte)
            metadata.push_back(static_cast<uint8_t>(field[1] >> (byte * 8)));
    }
    return metadata;
}

std::vector<uint8_t> makeInstructions()
{
    // One 32-byte CCU instruction; the fake backend never decodes it.
    return std::vector<uint8_t>(32, 0);
}

bool isEvent(std::size_t index, const char* kind) { return std::strcmp(FakeProfApiEvent(index), kind) == 0; }

ccu_status_t submitKernel(ccu_context_t* context, void* stream, const char* name = "ccu::allgather__rank0(int)")
{
    const uint32_t kernelIndices[] = {1U, 2U};
    const ccu_image_descriptor_t image{"dav-3510"};
    const auto jitPlan = makeEmptyJitPlan();
    const auto elfMetadata = makeElfMetadata(1U);
    const auto instructions = makeInstructions();
    const auto selected = makeElfResources(name);
    const auto otherDie = makeElfResources("other_die");
    const auto otherRank = makeElfResources("other_rank");
    auto makeEntry = [&](uint32_t kernelIndex, uint32_t die, const std::vector<uint8_t>& resources) {
        ccu_elf_kernel_entry_t entry{};
        entry.kernel_index = kernelIndex;
        entry.die_id = die;
        entry.plan = jitPlan.data();
        entry.plan_size = static_cast<uint32_t>(jitPlan.size());
        entry.instructions = instructions.data();
        entry.instruction_size = static_cast<uint32_t>(instructions.size());
        entry.metadata = elfMetadata.data();
        entry.metadata_size = static_cast<uint32_t>(elfMetadata.size());
        entry.resources = resources.data();
        entry.resources_size = static_cast<uint32_t>(resources.size());
        return entry;
    };
    // The fake backend selects rank 0, die 0. Keep that entry away from either end.
    const ccu_elf_kernel_entry_t elfEntries[] = {
        makeEntry(2U, 0U, otherRank),
        makeEntry(1U, 0U, selected),
        makeEntry(1U, 1U, otherDie),
        makeEntry(2U, 1U, otherRank),
    };
    const ccu_kernel_descriptor_t descriptor{
        &image,
        2U,
        kernelIndices,
        0U,
        CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA |
            CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES,
        elfEntries,
        4U,
        0U};
    return ccu_compiler_submit(context, &descriptor, stream, nullptr, 0U, nullptr, 0U);
}

// The callback and broker are process-wide. Keep each scenario independent of test order.
void runIsolated(void (*scenario)())
{
    ASSERT_EXIT(
        {
            scenario();
            std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
        },
        ::testing::ExitedWithCode(0), "");
}

void submitOnce(TestBackend& backend, const char* name = "test_kernel")
{
    ccu::runtime::setBackendForTesting(&backend);
    ccu_context_options_t options{};
    options.struct_size = sizeof(options);
    options.default_sync_timeout_ms = 30000;
    options.abort_timeout_ms = 10000;
    ccu_context_t* context = nullptr;
    ASSERT_EQ(ccu_context_create(&options, &context), CCU_STATUS_SUCCESS);
    if (!profiling::currentSession(3))
        FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 3U);
    ASSERT_NE(profiling::currentSession(3), 0U);
    FakeProfApiClearEvents();
    int stream = 0;
    EXPECT_EQ(submitKernel(context, &stream, name), CCU_STATUS_SUCCESS);
    EXPECT_EQ(ccu_context_destroy(&context), CCU_STATUS_SUCCESS);
    ccu::runtime::setBackendForTesting(nullptr);
}

void expectNode()
{
    ASSERT_GE(FakeProfApiEventCount(), 4U);
    EXPECT_STREQ(FakeProfApiEvent(0), "sys_cycle");
    EXPECT_STREQ(FakeProfApiEvent(1), "sys_cycle");
    EXPECT_STREQ(FakeProfApiEvent(2), "str2id");
    EXPECT_STREQ(FakeProfApiEvent(3), "report_api");
    EXPECT_EQ(FakeProfApiEventType(3), static_cast<uint32_t>(MSPROF_REPORT_NODE_LAUNCH_TYPE));
}

void expectTask(std::size_t index, uint32_t task)
{
    EXPECT_STREQ(FakeProfApiEvent(index), "report_additional");
    EXPECT_EQ(FakeProfApiEventType(index), 14U);
    EXPECT_EQ(FakeProfApiTask(index), task);
    EXPECT_EQ(FakeProfApiStream(index), 41U);
    EXPECT_TRUE(FakeProfApiMatchesTaskIdentity(index, 1U, 7U, 0x1234U));
    EXPECT_EQ(FakeProfApiEventItemId(index), FakeProfApiEventItemId(3));
    EXPECT_EQ(FakeProfApiEventTimeStamp(index), FakeProfApiEventEndTime(3));
}

} // namespace

namespace ccu::runtime {
Backend& hcommBackend() noexcept
{
    static TestBackend backend;
    return backend;
}
} // namespace ccu::runtime

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

static void checkReportsNodeAndTaskInfoAfterSubmit()
{
    FakeProfApiReset(0);
    FakeRuntimeReset(0);
    FakeProfApiClearEvents();
    ASSERT_EQ(FakeProfApiEventCount(), 0U);

    TestBackend backend;
    ccu::runtime::setBackendForTesting(&backend);
    ccu_context_options_t options{};
    options.struct_size = sizeof(options);
    options.default_sync_timeout_ms = 30000;
    options.abort_timeout_ms = 10000;
    ccu_context_t* context = nullptr;
    ASSERT_EQ(ccu_context_create(&options, &context), CCU_STATUS_SUCCESS);

    // Attach the 2.0 subscriber before enabling L1.
    EXPECT_FALSE(ccu::runtime::profiling::isReportReady());
    ASSERT_EQ(FakeProfApiEventCount(), 1U);
    EXPECT_STREQ(FakeProfApiEvent(0), "register_callback");
    EXPECT_EQ(FakeProfApiEventNumber(0), 3U);

    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
    EXPECT_TRUE(ccu::runtime::profiling::isReportReady());
    EXPECT_TRUE(ccu::runtime::profiling::isReportReady());
    EXPECT_EQ(FakeProfApiEventCount(), 2U);
    EXPECT_TRUE(isEvent(1, "register_type"));
    EXPECT_EQ(FakeProfApiEventNumber(1), 14U);
    EXPECT_STREQ(FakeProfApiEventText(1), "ccu_task_info");

    FakeProfApiSetClock(100U, 60U);
    int stream = 0;
    ASSERT_EQ(submitKernel(context, &stream), CCU_STATUS_SUCCESS);
    EXPECT_EQ(backend.launchCount, 1U);

    ASSERT_EQ(FakeProfApiEventCount(), 8U);
    EXPECT_EQ(FakeProfApiTask(6), 331U);
    EXPECT_EQ(FakeProfApiStream(6), 41U);
    EXPECT_EQ(FakeProfApiTask(7), 332U);
    EXPECT_EQ(FakeProfApiStream(7), 41U);
    EXPECT_TRUE(FakeProfApiMatchesTaskIdentity(6, 1U, 7U, 0x1234U));
    EXPECT_TRUE(FakeProfApiMatchesTaskIdentity(7, 1U, 7U, 0x1234U));
    ASSERT_TRUE(isEvent(2, "sys_cycle"));
    ASSERT_TRUE(isEvent(3, "sys_cycle"));
    ASSERT_TRUE(isEvent(4, "str2id"));
    EXPECT_STREQ(FakeProfApiEventText(4), "allgather__rank0");
    ASSERT_TRUE(isEvent(5, "report_api"));
    ASSERT_TRUE(isEvent(6, "report_additional"));

    EXPECT_EQ(FakeProfApiEventLevel(5), static_cast<uint32_t>(MSPROF_REPORT_NODE_LEVEL));
    EXPECT_EQ(FakeProfApiEventType(5), static_cast<uint32_t>(MSPROF_REPORT_NODE_LAUNCH_TYPE));
    EXPECT_EQ(FakeProfApiEventBeginTime(5), 100U);
    EXPECT_EQ(FakeProfApiEventEndTime(5), 160U);
    EXPECT_EQ(FakeProfApiEventEndTime(5) - FakeProfApiEventBeginTime(5), 60U);
    EXPECT_EQ(FakeProfApiEventItemId(5), 12345U);

    EXPECT_EQ(FakeProfApiEventLevel(6), static_cast<uint32_t>(MSPROF_REPORT_HCCL_NODE_LEVEL));
    EXPECT_EQ(FakeProfApiEventType(6), 14U);
    EXPECT_EQ(FakeProfApiEventDataLen(6), 48U);
    EXPECT_EQ(FakeProfApiEventTimeStamp(6), FakeProfApiEventEndTime(5));
    EXPECT_EQ(FakeProfApiEventType(7), 14U);
    EXPECT_EQ(FakeProfApiEventTimeStamp(7), FakeProfApiEventEndTime(5));

    ASSERT_EQ(ccu_context_destroy(&context), CCU_STATUS_SUCCESS);
    // Backend device 3 is independent of device 0 and of the selected rank.
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U, 3U);
    ASSERT_NE(ccu::runtime::profiling::currentSession(0), 0U);
    ASSERT_EQ(ccu::runtime::profiling::currentSession(3), 0U);
    ASSERT_EQ(ccu_context_create(&options, &context), CCU_STATUS_SUCCESS);
    FakeProfApiClearEvents();
    ASSERT_EQ(submitKernel(context, &stream), CCU_STATUS_SUCCESS);
    EXPECT_EQ(FakeProfApiEventCount(), 0U);
    ASSERT_EQ(ccu_context_destroy(&context), CCU_STATUS_SUCCESS);
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 3U);

    // Recovery retains a handle and returns success even after a failed submission.
    backend.failSubmitTask = 332U;
    ASSERT_EQ(ccu_context_create(&options, &context), CCU_STATUS_SUCCESS);
    FakeProfApiClearEvents();
    ASSERT_EQ(submitKernel(context, &stream), CCU_STATUS_SUCCESS);
    EXPECT_EQ(backend.submitted, 1U);
    ASSERT_EQ(FakeProfApiEventCount(), 1U);
    EXPECT_TRUE(isEvent(0, "sys_cycle"));
    ASSERT_EQ(ccu_context_destroy(&context), CCU_STATUS_SUCCESS);
    ccu::runtime::setBackendForTesting(nullptr);
    const auto previousSession = ccu::runtime::profiling::currentSession();
    FakeRuntimeSetQueryResult(-1);

    FakeProfApiClearEvents();
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    EXPECT_FALSE(ccu::runtime::profiling::isReportReady());

    ccu::runtime::profiling::LaunchContext stoppedContext{};
    stoppedContext.submitted = true;
    stoppedContext.submitThreadId = 1U;
    stoppedContext.session = previousSession;
    stoppedContext.kernelName = "ccu::write_remote(int, float)";
    stoppedContext.kernelNameLength = static_cast<uint32_t>(std::strlen(stoppedContext.kernelName));
    stoppedContext.rankId = 0U;
    stoppedContext.rankSize = 2U;
    stoppedContext.beginTime = 100U;
    stoppedContext.endTime = 200U;
    ccu::runtime::profiling::reportLaunchAfterSubmit(stoppedContext);
    EXPECT_EQ(FakeProfApiEventCount(), 0U);

    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
    EXPECT_TRUE(ccu::runtime::profiling::isReportReady());
    ASSERT_EQ(FakeProfApiEventCount(), 1U);
    EXPECT_TRUE(isEvent(0, "register_type"));

    // A launch crossing STOP/START belongs to neither collection window.
    ccu::runtime::profiling::reportLaunchAfterSubmit(stoppedContext);
    EXPECT_EQ(FakeProfApiEventCount(), 1U);
    stoppedContext.session = ccu::runtime::profiling::currentSession();
    stoppedContext.captureTask(0U, UINT32_MAX, 0x10000U);
    EXPECT_TRUE(stoppedContext.tasks.empty());
    // 查询 task/stream 失败时只报 Node@launch，不报 ccu_task_info。
    ccu::runtime::profiling::reportLaunchAfterSubmit(stoppedContext);
    ASSERT_EQ(FakeProfApiEventCount(), 3U);
    EXPECT_TRUE(isEvent(1, "str2id"));
    EXPECT_TRUE(isEvent(2, "report_api"));
    // 没有第 4 个事件，即 ccu_task_info 未上报。
    EXPECT_EQ(FakeProfApiEvent(3), nullptr);
}

TEST(CcuLaunchProfiling, ReportsNodeAndTaskInfoAfterSubmit) { runIsolated(checkReportsNodeAndTaskInfoAfterSubmit); }

TEST(CcuLaunchProfiling, SingleTaskSubmitAndQueryFailures)
{
    runIsolated([] {
        TestBackend backend;
        backend.taskCount = 1U;
        backend.failSubmitTask = 331U;
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(backend.submitted, 0U);
        ASSERT_EQ(FakeProfApiEventCount(), 1U);
        EXPECT_STREQ(FakeProfApiEvent(0), "sys_cycle");

        backend.failSubmitTask = UINT32_MAX;
        backend.failQueryTask = 331U;
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(backend.submitted, 1U);
        ASSERT_EQ(FakeProfApiEventCount(), 4U);
        expectNode();
    });
}

TEST(CcuLaunchProfiling, SkipsOnlyTaskWhoseIdentityQueryFailed)
{
    runIsolated([] {
        TestBackend backend;
        backend.taskCount = 3U;
        backend.failQueryTask = 332U;
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(backend.submitted, 3U);
        ASSERT_EQ(FakeProfApiEventCount(), 6U);
        expectNode();
        expectTask(4, 331U);
        expectTask(5, 333U);
    });
}

TEST(CcuLaunchProfiling, ContinuesAfterMiddleTaskReportFails)
{
    runIsolated([] {
        TestBackend backend;
        backend.taskCount = 3U;
        FakeProfApiFailTaskReport(332U);
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(backend.submitted, 3U);
        ASSERT_EQ(FakeProfApiEventCount(), 7U);
        expectNode();
        expectTask(4, 331U);
        EXPECT_STREQ(FakeProfApiEvent(5), "failed_additional");
        EXPECT_EQ(FakeProfApiTask(5), 332U);
        expectTask(6, 333U);
    });
}

TEST(CcuLaunchProfiling, DropsLaunchIfSessionChangesBetweenTasks)
{
    runIsolated([] {
        TestBackend backend;
        (void)profiling::currentSession(3);
        FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 3U);
        const auto previous = profiling::currentSession(3);
        ASSERT_NE(previous, 0U);
        backend.switchAfterFirst = true;
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(backend.submitted, 2U);
        const auto current = profiling::currentSession(3);
        ASSERT_NE(current, 0U);
        EXPECT_NE(current, previous);
        // The switch may re-register type 14. Neither host record may cross sessions.
        uint32_t samples = 0;
        for (std::size_t i = 0; i < FakeProfApiEventCount(); ++i) {
            if (isEvent(i, "sys_cycle"))
                ++samples;
            EXPECT_FALSE(isEvent(i, "report_api"));
            EXPECT_FALSE(isEvent(i, "report_additional"));
        }
        EXPECT_EQ(samples, 2U);

        backend.switchAfterFirst = false;
        backend.firstTask = 431U;
        ASSERT_NO_FATAL_FAILURE(submitOnce(backend));
        EXPECT_EQ(profiling::currentSession(3), current);
        ASSERT_EQ(FakeProfApiEventCount(), 6U);
        expectNode();
        expectTask(4, 431U);
        expectTask(5, 432U);
    });
}

TEST(CcuLaunchProfiling, PreservesLongElfNamesWithoutLosingTaskIdentity)
{
    runIsolated([] {
        constexpr char longName[] =
            "_ZN7Catlass13KernelAdapterINS_4Gemm6Kernel30W4A8GroupedMatmulMSDPerChannelINS1_5Block9Bloc"
            "kMmadINS1_41MmadAtlasA2W4A8GroupedMatmulMSDPerChannelILj1ELj2ELj2ELj2ELj1ELb0ELb1EEENS_9Ge"
            "mmShapeILj128ELj256ELj512EEENS8_ILj128ELj256ELj128EEENS1_8GemmTypeI16integer_sub_typeILi4E"
            "Lb1EENS_6layout8RowMajorELN7AscendC9TPositionE0EEENSB_ISD_NSE_2zNELSH_0EEENSB_IDhSF_LSH_0E"
            "EEvNS1_4Tile13QuantTileCopyINS_4Arch7AtlasA2ESI_SL_vLNSM_16ScaleGranularityE2EEENSM_8TileM"
            "madISP_SI_vEEEENS_8Epilogue5Block13BlockEpilogueIN";
        static_assert(sizeof(longName) - 1 == 500U);
        const std::string rank0 = std::string(longName) + "__u32_2__rank0";
        const std::string rank1 = std::string(longName) + "__u32_2__rank1";
        const std::string names[] = {std::string(127, 'x'),  std::string(128, 'y'), longName, rank0, rank1,
                                     std::string(2048, 'z'), "short_name"};
        TestBackend backend;
        uint64_t itemId = 9000U;
        for (const auto& name : names) {
            SCOPED_TRACE(name.size());
            FakeProfApiSetItemId(++itemId);
            ASSERT_NO_FATAL_FAILURE(submitOnce(backend, name.c_str()));
            ASSERT_EQ(FakeProfApiEventCount(), 6U);
            expectNode();
            EXPECT_STREQ(FakeProfApiEventText(2), name.c_str());
            EXPECT_EQ(FakeProfApiEventNumber(2), name.size());
            EXPECT_EQ(FakeProfApiEventItemId(3), itemId);
            expectTask(4, 331U);
            expectTask(5, 332U);
        }
    });
}

TEST(CcuLaunchProfiling, RespectsNameBoundsAndDecorations)
{
    runIsolated([] {
        profiling::LaunchContext ctx{};
        ctx.session = profiling::currentSession();
        if (!ctx.session) {
            FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
            ctx.session = profiling::currentSession();
        }
        ASSERT_NE(ctx.session, 0U);
        ctx.submitted = true;
        ctx.beginTime = 100U;
        ctx.endTime = 160U;
        auto check = [&](const char* text, uint32_t size, const std::string& expected) {
            ctx.kernelName = text;
            ctx.kernelNameLength = size;
            FakeProfApiClearEvents();
            profiling::reportLaunchAfterSubmit(ctx);
            ASSERT_EQ(FakeProfApiEventCount(), 2U);
            EXPECT_STREQ(FakeProfApiEvent(0), "str2id");
            EXPECT_STREQ(FakeProfApiEventText(0), expected.c_str());
            EXPECT_EQ(FakeProfApiEventNumber(0), expected.size());
            EXPECT_STREQ(FakeProfApiEvent(1), "report_api");
        };
        const char unterminated[] = {'c', 'c', 'u', ':', ':', 'a', 'd', 'd'};
        check(unterminated, sizeof(unterminated), "add");
        const std::string plain = std::string(500, 'k') + "__u32_2__rank1";
        const std::string decorated = std::string(150, 'a') + "::ccu::" + plain + "(other::arg)";
        check(decorated.c_str(), static_cast<uint32_t>(decorated.size()), plain);
        const std::string withTail = plain + "outside_span";
        check(withTail.data(), static_cast<uint32_t>(plain.size()), plain);
        const std::string embedded = plain + '\0' + "::hidden";
        check(embedded.data(), static_cast<uint32_t>(embedded.size()), plain);
        check(nullptr, 0U, "ccu_kernel");
        check("anything", 0U, "ccu_kernel");
    });
}
