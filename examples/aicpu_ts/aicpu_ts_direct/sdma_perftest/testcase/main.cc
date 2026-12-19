/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstdio>
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#include <acl/acl_rt.h>
#include <hccl/hccl_types.h>
#include <asccomm_custom_sdma_perftest.h>
#include "log.h"

// HcommMemHostMap2Dev在950 PCIe场景下走rtHostRegisterByPciAtu，SDMA才能寻址该dVA。
// 该接口仅新版本CANN提供，这里动态加载以保持旧版本可编译。
using HostMap2DevFn = int32_t (*)(const void*, void*, int32_t);
using HostUnmapFromDevFn = int32_t (*)(const void*);

struct HostMapApi {
    HostMap2DevFn map2Dev = nullptr;
    HostUnmapFromDevFn unmapFromDev = nullptr;
};

static bool LoadHostMapApi(HostMapApi& api)
{
    void* handle = dlopen("libhcomm.so", RTLD_NOW | RTLD_GLOBAL);
    if (handle == nullptr) {
        HCCL_ERROR("failed to dlopen libhcomm.so: %s", dlerror());
        return false;
    }
    api.map2Dev = reinterpret_cast<HostMap2DevFn>(dlsym(handle, "HcommMemHostMap2Dev"));
    api.unmapFromDev = reinterpret_cast<HostUnmapFromDevFn>(dlsym(handle, "HcommMemHostUnmapFromDev"));
    if (api.map2Dev == nullptr || api.unmapFromDev == nullptr) {
        HCCL_ERROR(
            "HcommMemHostMap2Dev/HcommMemHostUnmapFromDev not found in libhcomm.so, require a CANN build with PCIe ATU "
            "host mapping");
        return false;
    }
    return true;
}

constexpr size_t HUGE_PAGE_1G = 1ULL << 30;

// 按1G大页对齐申请host内存，优先使用hugetlb，不足时回退到普通内存。
static void* AllocateHugePage(size_t size)
{
    if (size == 0 || size > SIZE_MAX - (HUGE_PAGE_1G - 1)) {
        HCCL_ERROR("invalid huge page size %zu", size);
        return nullptr;
    }
    const size_t mapSize = (size + HUGE_PAGE_1G - 1) / HUGE_PAGE_1G * HUGE_PAGE_1G;
    void* ptr = mmap(nullptr, mapSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB, -1, 0);
    if (ptr == MAP_FAILED) {
        HCCL_ERROR("mmap 1G huge page failed, fallback to normal pages, errno: %d", errno);
        ptr = mmap(nullptr, mapSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (ptr == MAP_FAILED) {
            return nullptr;
        }
    }
    return ptr;
}

static void FreeHugePage(void* ptr, size_t size)
{
    if (ptr == nullptr) {
        return;
    }
    if (size == 0 || size > SIZE_MAX - (HUGE_PAGE_1G - 1)) {
        return;
    }
    const size_t mapSize = (size + HUGE_PAGE_1G - 1) / HUGE_PAGE_1G * HUGE_PAGE_1G;
    munmap(ptr, mapSize);
}

struct ThreadContext {
    HcclRootInfo* rootInfo = nullptr;
    uint32_t device = 0;
    uint32_t devCount = 0;
    uint32_t testType = SDMA_PERFTEST_ALL;
    uint32_t memoryType = SDMA_PERFTEST_MEM_DEVICE;
    uint32_t target = SDMA_PERFTEST_TARGET_PEER;
    uint32_t minExponent = 3;
    uint32_t maxExponent = 17;
    uint32_t warmup = 100;
    uint32_t loopCount = 1000;
    uint32_t drain = 0;
};

struct PerfResult {
    uint32_t result = 0;
    uint32_t api = 0;
    uint32_t exponent = 0;
    uint32_t elapsedNsHigh = 0;
    uint32_t elapsedNsLow = 0;
};

static const char* ApiName(uint32_t api)
{
    switch (api) {
        case 0U:
            return "asccomm_local_copy_on_thread";
        case 1U:
            return "asccomm_local_reduce_on_thread";
        case 2U:
            return "asccomm_read_on_thread";
        case 3U:
            return "mte_direct_read";
        default:
            return "unknown";
    }
}

static int RunSample(ThreadContext* ctx)
{
    uint32_t device = ctx->device;
    constexpr uint64_t count = 1;
    const bool testAll = ctx->testType == SDMA_PERFTEST_ALL;
    const uint32_t firstApi = testAll ? 0U : ctx->testType;
    const uint32_t exponentCount = ctx->maxExponent - ctx->minExponent + 1U;
    // host模式只跑一次host内存访问，结果记录数固定为数据点数。
    const uint32_t apiCount = ctx->memoryType == SDMA_PERFTEST_MEM_HOST ?
        1U : (testAll ? static_cast<uint32_t>(SDMA_PERFTEST_ALL) : 1U);
    const uint32_t resultCount = apiCount * exponentCount;
    constexpr size_t inputSize = count * sizeof(uint32_t);
    const size_t outputSize = resultCount * sizeof(PerfResult);
    // host模式使用host内存作为SDMA源和目的缓冲区，源和目的各占2^maxExponent字节。
    const size_t workMemSize = ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? 2ULL << ctx->maxExponent : inputSize;

    ACLCHECK(aclrtSetDevice(static_cast<int32_t>(device)));
    uint64_t actualOpTimeoutUs = 0;
    const aclError timeoutRet = aclrtSetOpExecuteTimeOutV2(1836ULL * 1000000ULL, &actualOpTimeoutUs);
    ACLCHECK(timeoutRet);

    HcclComm hcclComm = nullptr;
    CHK_RET(HcclCommInitRootInfo(ctx->devCount, ctx->rootInfo, device, &hcclComm));

    aclrtStream stream = nullptr;
    ACLCHECK(aclrtCreateStream(&stream));

    void* sendBuf = nullptr;
    void* recvBuf = nullptr;
    void* hostSendBuf = nullptr;
    HostMapApi hostMapApi;
    CommMem hostMemDesc{};
    CommMem devMemDesc{};
    if (ctx->memoryType == SDMA_PERFTEST_MEM_HOST) {
        // 申请1G大页对齐的host内存，用HcommMemHostMap2Dev映射为device VA供SDMA访问。
        // 950 PCIe场景下该接口走rtHostRegisterByPciAtu，普通aclrtHostRegister不经过ATU。
        hostSendBuf = AllocateHugePage(workMemSize);
        if (hostSendBuf == nullptr) {
            HCCL_ERROR("rank %u failed to allocate %zu bytes huge page memory", device, workMemSize);
            return 1;
        }
        AICPU_EXAMPLE_INFO("rank %u allocated %zu bytes host memory at %p (1G huge page aligned)", device, workMemSize,
            hostSendBuf);
        if (!LoadHostMapApi(hostMapApi)) {
            FreeHugePage(hostSendBuf, workMemSize);
            return 1;
        }
        hostMemDesc.type = COMM_MEM_TYPE_HOST;
        hostMemDesc.addr = hostSendBuf;
        hostMemDesc.size = workMemSize;
        const int32_t mapRet = hostMapApi.map2Dev(&hostMemDesc, &devMemDesc, 0);
        if (mapRet != 0 || devMemDesc.addr == nullptr) {
            HCCL_ERROR("rank %u HcommMemHostMap2Dev failed, ret: %d", device, mapRet);
            FreeHugePage(hostSendBuf, workMemSize);
            return 1;
        }
        sendBuf = devMemDesc.addr;
    } else {
        ACLCHECK(aclrtMalloc(&sendBuf, inputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    }
    ACLCHECK(aclrtMalloc(&recvBuf, outputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    const aclError clearRet = aclrtMemset(recvBuf, outputSize, 0, outputSize);
    ACLCHECK(clearRet);

    void* hostBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&hostBuf, inputSize));
    auto* hostValue = static_cast<uint32_t*>(hostBuf);
    *hostValue = static_cast<uint32_t>(device + 1);
    if (ctx->memoryType == SDMA_PERFTEST_MEM_HOST) {
        // 注册后的host内存仍可由host直接访问。
        std::memcpy(hostSendBuf, hostValue, inputSize);
    } else {
        ACLCHECK(aclrtMemcpy(sendBuf, inputSize, hostBuf, inputSize, ACL_MEMCPY_HOST_TO_DEVICE));
    }

    CHK_RET(SdmaPerftestCustom(
        sendBuf, hostSendBuf, recvBuf, count, HCCL_DATA_TYPE_UINT32, hcclComm, stream, ctx->testType, ctx->memoryType, ctx->target,
        ctx->minExponent, ctx->maxExponent, ctx->warmup, ctx->loopCount, ctx->drain, resultCount));
    ACLCHECK(aclrtSynchronizeStream(stream));

    void* resultBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&resultBuf, outputSize));
    ACLCHECK(aclrtMemcpy(resultBuf, outputSize, recvBuf, outputSize, ACL_MEMCPY_DEVICE_TO_HOST));
    auto* results = static_cast<PerfResult*>(resultBuf);
    bool passed = true;

    std::error_code dirError;
    std::filesystem::create_directories("output", dirError);
    const std::string csvPath =
        "output/sdma_" + std::string(ctx->drain != 0U ? "bw" : "lat") + "_" +
        (ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? "host_" : "device_") + "pe" + std::to_string(device) + ".csv";
    std::ofstream csv(csvPath);
    csv << "API,DataSize/B,Npus,Blocks,UBsize/KiB,Loop,Drain,Bandwidth/GB/s,SingleCoreTime/us\n";
    for (uint32_t i = 0; i < resultCount; ++i) {
        const uint32_t hostApi = ctx->target == SDMA_PERFTEST_TARGET_PEER ?
            2U : (ctx->target == SDMA_PERFTEST_TARGET_MTE ? 3U : 0U);
        const uint32_t api = ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? hostApi : firstApi + i / exponentCount;
        const uint32_t exponent = ctx->minExponent + i % exponentCount;
        if (results[i].result != device + 1U || results[i].api != api || results[i].exponent != exponent) {
            HCCL_ERROR(
                "rank %u invalid timing record %u: expected API %s, exponent %u, marker %u; got API %u, exponent %u, "
                "marker %u",
                device, i, ApiName(api), exponent, device + 1U, results[i].api, results[i].exponent, results[i].result);
            passed = false;
            break;
        }
        const uint64_t elapsedNs = (static_cast<uint64_t>(results[i].elapsedNsHigh) << 32) | results[i].elapsedNsLow;
        const double coreTimeUs = static_cast<double>(elapsedNs) / static_cast<double>(ctx->loopCount) / 1000.0;
        const double bandwidth =
            ctx->drain != 0U ?
                static_cast<double>((1ULL << results[i].exponent) * ctx->loopCount) / static_cast<double>(elapsedNs) :
                0.0;
        csv << ApiName(results[i].api) << "," << (1ULL << results[i].exponent) << "," << ctx->devCount << ",1,16,"
            << ctx->loopCount << "," << ctx->drain << "," << bandwidth << "," << coreTimeUs << "\n";
    }

    csv.close();
    if (dirError || !csv) {
        HCCL_ERROR("rank %u failed to write %s", device, csvPath.c_str());
        passed = false;
    }
    AICPU_EXAMPLE_INFO("rankId: %u, sdma perftest records: %s", device, passed ? "(passed)" : "(failed)");

    ACLCHECK(aclrtFreeHost(resultBuf));
    ACLCHECK(aclrtFreeHost(hostBuf));
    CHK_RET(HcclCommDestroy(hcclComm));
    if (ctx->memoryType == SDMA_PERFTEST_MEM_HOST) {
        const int32_t unmapRet = hostMapApi.unmapFromDev(&hostMemDesc);
        if (unmapRet != 0) {
            HCCL_ERROR("rank %u HcommMemHostUnmapFromDev failed, ret: %d", device, unmapRet);
            passed = false;
        }
        FreeHugePage(hostSendBuf, workMemSize);
    } else {
        ACLCHECK(aclrtFree(sendBuf));
    }
    ACLCHECK(aclrtFree(recvBuf));
    ACLCHECK(aclrtDestroyStream(stream));
    ACLCHECK(aclrtResetDevice(device));
    return passed ? 0 : 1;
}

static uint32_t ParseTestType(const std::string& value)
{
    if (value == "copy") {
        return 0;
    }
    if (value == "reduce") {
        return 1;
    }
    if (value == "all") {
        return SDMA_PERFTEST_ALL;
    }
    HCCL_ERROR("Unsupported test type: %s, valid types: copy|reduce|all", value.c_str());
    exit(1);
}

static uint32_t ParseMemoryType(const std::string& value)
{
    if (value == "device") {
        return SDMA_PERFTEST_MEM_DEVICE;
    }
    if (value == "host") {
        return SDMA_PERFTEST_MEM_HOST;
    }
    HCCL_ERROR("Unsupported memory type: %s, valid types: device|host", value.c_str());
    exit(1);
}

static uint32_t ParseTarget(const std::string& value)
{
    if (value == "local") {
        return SDMA_PERFTEST_TARGET_LOCAL;
    }
    if (value == "peer") {
        return SDMA_PERFTEST_TARGET_PEER;
    }
    if (value == "mte") {
        return SDMA_PERFTEST_TARGET_MTE;
    }
    HCCL_ERROR("Unsupported target: %s, valid values: local|peer|mte", value.c_str());
    exit(1);
}

static uint32_t ParseUint(const std::string& name, const std::string& value)
{
    try {
        const unsigned long parsed = std::stoul(value);
        if (parsed > UINT32_MAX) {
            throw std::out_of_range(value);
        }
        return static_cast<uint32_t>(parsed);
    } catch (const std::exception&) {
        HCCL_ERROR(
            "Invalid %s: %s, valid range [0, %u]", name.c_str(), value.c_str(), static_cast<uint32_t>(UINT32_MAX));
        exit(1);
    }
}

static void PrintUsage()
{
    const std::string usage =
        "Usage: custom_sdma_perftest [options]\n"
        "  -t, --test-type <type>       copy|reduce|all (default: all)\n"
        "      --memory-type <type>    device|host (default: device)\n"
        "      --target <type>        local|peer|mte, only for host memory (default: peer)\n"
        "      --exponent-range <min> <max> Payload size range, 2^min to 2^max bytes (exponents " +
        std::to_string(SDMA_PERFTEST_MIN_EXPONENT) + ".." + std::to_string(SDMA_PERFTEST_MAX_EXPONENT) +
        ", default: 3 17)\n"
        "      --warmup <count>         Warmup iterations per data point (default: 100)\n"
        "      --loop-count <count>     Timed iterations per data point (default: 1000)\n"
        "      --drain                 Include completion wait and report bandwidth (default: off)\n"
        "  -h, --help                   Show this help\n";
    AICPU_EXAMPLE_INFO("%s", usage.c_str());
}

int main(int argc, char** argv)
{
    uint32_t testType = SDMA_PERFTEST_ALL;
    uint32_t memoryType = SDMA_PERFTEST_MEM_DEVICE;
    uint32_t target = SDMA_PERFTEST_TARGET_PEER;
    uint32_t minExponent = 3;
    uint32_t maxExponent = 17;
    uint32_t warmup = 100;
    uint32_t loopCount = 1000;
    uint32_t drain = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "-t" || arg == "--test-type") && i + 1 < argc) {
            testType = ParseTestType(argv[++i]);
        } else if (arg == "--memory-type" && i + 1 < argc) {
            memoryType = ParseMemoryType(argv[++i]);
        } else if (arg == "--target" && i + 1 < argc) {
            target = ParseTarget(argv[++i]);
        } else if (arg == "--exponent-range" && i + 2 < argc) {
            minExponent = ParseUint("min exponent", argv[++i]);
            maxExponent = ParseUint("max exponent", argv[++i]);
        } else if (arg == "--warmup" && i + 1 < argc) {
            warmup = ParseUint("warmup", argv[++i]);
        } else if (arg == "--loop-count" && i + 1 < argc) {
            loopCount = ParseUint("loop count", argv[++i]);
        } else if (arg == "--drain") {
            drain = 1U;
        } else if (arg == "-h" || arg == "--help") {
            PrintUsage();
            return 0;
        } else {
            HCCL_ERROR("Unknown or incomplete option: %s", arg.c_str());
            PrintUsage();
            return 1;
        }
    }
    if (minExponent > maxExponent || minExponent < SDMA_PERFTEST_MIN_EXPONENT ||
        maxExponent > SDMA_PERFTEST_MAX_EXPONENT) {
        HCCL_ERROR(
            "Invalid exponent range: %u %u, valid range [%u, %u] with min <= max", minExponent, maxExponent,
            static_cast<uint32_t>(SDMA_PERFTEST_MIN_EXPONENT), static_cast<uint32_t>(SDMA_PERFTEST_MAX_EXPONENT));
        return 1;
    }
    if (warmup > 1000000 || loopCount == 0 || loopCount > 1000000) {
        HCCL_ERROR(
            "Invalid warmup or loop count: warmup %u (valid [0, 1000000]), loop count %u (valid [1, 1000000])", warmup,
            loopCount);
        return 1;
    }
    if (drain > 1U) {
        HCCL_ERROR("Invalid drain flag: %u (valid [0, 1])", drain);
        return 1;
    }

    ACLCHECK(aclInit(nullptr));
    uint32_t devCount = 0;
    ACLCHECK(aclrtGetDeviceCount(&devCount));
    AICPU_EXAMPLE_INFO("Found %u NPU device(s) available", devCount);
    if (devCount < 2) {
        HCCL_ERROR("This SDMA perftest sample requires at least 2 NPU devices, found %u", devCount);
        ACLCHECK(aclFinalize());
        return 1;
    }

    ACLCHECK(aclrtSetDevice(0));
    void* rootInfoBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&rootInfoBuf, sizeof(HcclRootInfo)));
    auto* rootInfo = static_cast<HcclRootInfo*>(rootInfoBuf);
    CHK_RET(HcclGetRootInfo(rootInfo));

    std::vector<ThreadContext> contexts(devCount);
    std::vector<std::thread> threads;
    std::vector<int> results(devCount, 1);
    for (uint32_t i = 0; i < devCount; ++i) {
        contexts[i].rootInfo = rootInfo;
        contexts[i].device = i;
        contexts[i].devCount = devCount;
        contexts[i].testType = testType;
        contexts[i].memoryType = memoryType;
        contexts[i].target = target;
        contexts[i].minExponent = minExponent;
        contexts[i].maxExponent = maxExponent;
        contexts[i].warmup = warmup;
        contexts[i].loopCount = loopCount;
        contexts[i].drain = drain;
        threads.emplace_back([i, &contexts, &results]() { results[i] = RunSample(&contexts[i]); });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    ACLCHECK(aclrtFreeHost(rootInfoBuf));
    ACLCHECK(aclFinalize());
    for (uint32_t i = 0; i < devCount; ++i) {
        if (results[i] != 0) {
            HCCL_ERROR("rankId: %u failed, ret: %d", i, results[i]);
            return results[i];
        }
    }
    AICPU_EXAMPLE_INFO("SdmaPerftest test completed successfully");
    return 0;
}
