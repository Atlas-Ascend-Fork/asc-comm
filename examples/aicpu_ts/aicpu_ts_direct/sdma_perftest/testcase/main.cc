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
#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <linux/mman.h>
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
    void* handle = nullptr;
    ~HostMapApi()
    {
        if (handle != nullptr) {
            dlclose(handle);
        }
    }
    HostMap2DevFn map2Dev = nullptr;
    HostUnmapFromDevFn unmapFromDev = nullptr;
};

static bool LoadHostMapApi(HostMapApi& api)
{
    api.handle = dlopen("libhcomm.so", RTLD_NOW | RTLD_LOCAL);
    void* handle = api.handle;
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

// Request 1 GiB hugetlb pages explicitly; ordinary-page fallback has only system-page alignment.
static void* AllocateHugePage(size_t size, size_t& mapSize)
{
    if (size == 0 || size > SIZE_MAX - (HUGE_PAGE_1G - 1)) {
        return nullptr;
    }
    mapSize = (size + HUGE_PAGE_1G - 1) / HUGE_PAGE_1G * HUGE_PAGE_1G;
    void* ptr =
        mmap(nullptr, mapSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB | MAP_HUGE_1GB, -1, 0);
    if (ptr != MAP_FAILED) {
        if (reinterpret_cast<uintptr_t>(ptr) % HUGE_PAGE_1G != 0) {
            munmap(ptr, mapSize);
            return nullptr;
        }
        AICPU_EXAMPLE_INFO("allocated %zu bytes using 1 GiB hugetlb pages", mapSize);
        return ptr;
    }
    AICPU_EXAMPLE_INFO("1 GiB hugetlb allocation failed (errno %d), using ordinary pages", errno);
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize <= 0 || size > SIZE_MAX - (static_cast<size_t>(pageSize) - 1)) {
        return nullptr;
    }
    mapSize = (size + pageSize - 1) / pageSize * pageSize;
    ptr = mmap(nullptr, mapSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ptr == MAP_FAILED) {
        return nullptr;
    }
    AICPU_EXAMPLE_INFO("allocated %zu bytes using ordinary pages (page size %ld)", mapSize, pageSize);
    return ptr;
}

// Keep every rank's exported memory alive until all ranks finish, including error returns.
class RankCompletion {
public:
    explicit RankCompletion(uint32_t count) : remaining_(count) {}
    bool Wait(bool success)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        success_ = success_ && success;
        if (--remaining_ == 0) {
            cv_.notify_all();
        } else {
            cv_.wait(lock, [&] { return remaining_ == 0; });
        }
        return success_;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    uint32_t remaining_;
    bool success_ = true;
};

struct SampleResources {
    explicit SampleResources(uint32_t deviceId, RankCompletion& completion) : device(deviceId), completion(completion)
    {}
    ~SampleResources() { Close(); }
    SampleResources(const SampleResources&) = delete;
    SampleResources& operator=(const SampleResources&) = delete;

    bool Close()
    {
        if (closed) {
            return closeResult;
        }
        closed = true;
        bool& ok = closeResult;
        auto check = [&](int32_t ret, const char* operation) {
            if (ret != 0) {
                HCCL_ERROR("%s failed: %d", operation, ret);
                ok = false;
            }
        };
        if (stream != nullptr) {
            check(aclrtSynchronizeStream(stream), "synchronize stream");
        }
        if (!completion.Wait(ok)) {
            HCCL_ERROR("a rank failed to synchronize; retaining resources until process exit");
            return closeResult = false;
        }
        // HCCL owns the registered handle and cached channels; retire both before unmapping/freeing the buffer.
        if (comm != nullptr) {
            check(HcclCommDestroy(comm), "destroy communicator");
        }
        if (!ok) {
            return false;
        } // Cached channels may still reference the buffers.
        if (mapped) {
            check(hostMapApi.unmapFromDev(&hostMemDesc), "unmap host memory");
        }
        if (!ok) {
            return false;
        } // Do not release memory while its device mapping remains active.
        if (hostSendBuf != nullptr) {
            check(munmap(hostSendBuf, hostMapSize), "release host mapping");
        } else if (sendBuf != nullptr) {
            check(aclrtFree(sendBuf), "free device input");
        }
        if (recvBuf != nullptr) {
            check(aclrtFree(recvBuf), "free output");
        }
        if (hostBuf != nullptr) {
            check(aclrtFreeHost(hostBuf), "free host input");
        }
        if (resultBuf != nullptr) {
            check(aclrtFreeHost(resultBuf), "free host result");
        }
        if (stream != nullptr) {
            check(aclrtDestroyStream(stream), "destroy stream");
        }
        if (deviceSet) {
            check(aclrtResetDevice(device), "reset device");
        }
        return ok;
    }
    uint32_t device;
    RankCompletion& completion;
    bool closed = false;
    bool closeResult = true;
    bool deviceSet = false;
    bool mapped = false;
    HcclComm comm = nullptr;
    aclrtStream stream = nullptr;
    void* sendBuf = nullptr;
    void* recvBuf = nullptr;
    void* hostBuf = nullptr;
    void* resultBuf = nullptr;
    void* hostSendBuf = nullptr;
    size_t hostMapSize = 0;
    HostMapApi hostMapApi;
    CommMem hostMemDesc{};
    HcclMemHandle hostMemHandle = nullptr;
};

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
            return "aicpu_direct_read";
        default:
            return "unknown";
    }
}

static int RunSample(ThreadContext* ctx, RankCompletion& completion)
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
    // host模式源缓冲区在host，目的在本地device CCL buffer。
    const size_t workMemSize = ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? 2ULL << ctx->maxExponent : inputSize;

    SampleResources resources(device, completion);
    auto& hcclComm = resources.comm;
    auto& stream = resources.stream;
    auto& sendBuf = resources.sendBuf;
    auto& recvBuf = resources.recvBuf;
    auto& hostSendBuf = resources.hostSendBuf;
    auto& hostMapApi = resources.hostMapApi;
    auto& hostMemDesc = resources.hostMemDesc;
    auto& hostBuf = resources.hostBuf;
    auto& resultBuf = resources.resultBuf;
    ACLCHECK(aclrtSetDevice(static_cast<int32_t>(device)));
    resources.deviceSet = true;
    uint64_t actualOpTimeoutUs = 0;
    const aclError timeoutRet = aclrtSetOpExecuteTimeOutV2(1836ULL * 1000000ULL, &actualOpTimeoutUs);
    ACLCHECK(timeoutRet);

    CHK_RET(HcclCommInitRootInfo(ctx->devCount, ctx->rootInfo, device, &hcclComm));
    ACLCHECK(aclrtCreateStream(&stream));

    CommMem devMemDesc{};
    if (ctx->memoryType == SDMA_PERFTEST_MEM_HOST) {
        // 优先申请1 GiB大页，回退时只保证普通页对齐；映射后交给SDMA访问。
        // 950 PCIe场景下该接口走rtHostRegisterByPciAtu，普通aclrtHostRegister不经过ATU。
        hostSendBuf = AllocateHugePage(workMemSize, resources.hostMapSize);
        if (hostSendBuf == nullptr) {
            HCCL_ERROR("rank %u failed to allocate %zu bytes huge page memory", device, workMemSize);
            return 1;
        }

        if (!LoadHostMapApi(hostMapApi)) {
            return 1;
        }
        hostMemDesc.type = COMM_MEM_TYPE_HOST;
        hostMemDesc.addr = hostSendBuf;
        hostMemDesc.size = workMemSize;
        const int32_t mapRet = hostMapApi.map2Dev(&hostMemDesc, &devMemDesc, 0);
        resources.mapped = mapRet == 0;
        if (mapRet != 0 || devMemDesc.addr == nullptr) {
            HCCL_ERROR("rank %u HcommMemHostMap2Dev failed, ret: %d", device, mapRet);
            return 1;
        }
        sendBuf = devMemDesc.addr;
        if (ctx->target == SDMA_PERFTEST_TARGET_PEER) {
            // URMA/UB peer access needs the mapped device VA (local PCIe ATU dVA). Registering the
            // host hVA only works for local SDMA and leaves the peer with an address it cannot decode.
            CommMem devMem{};
            devMem.type = COMM_MEM_TYPE_DEVICE;
            devMem.addr = sendBuf;
            devMem.size = workMemSize;
            CHK_RET(HcclCommMemReg(hcclComm, SDMA_PERFTEST_HOST_MEM_TAG, &devMem, &resources.hostMemHandle));
        }
    } else {
        ACLCHECK(aclrtMalloc(&sendBuf, inputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    }
    ACLCHECK(aclrtMalloc(&recvBuf, outputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    const aclError clearRet = aclrtMemset(recvBuf, outputSize, 0, outputSize);
    ACLCHECK(clearRet);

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
        sendBuf, resources.hostMemHandle, recvBuf, count, HCCL_DATA_TYPE_UINT32, hcclComm, stream, ctx->testType,
        ctx->memoryType, ctx->target, ctx->minExponent, ctx->maxExponent, ctx->warmup, ctx->loopCount, ctx->drain,
        resultCount, ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? workMemSize : 0));
    ACLCHECK(aclrtSynchronizeStream(stream));

    ACLCHECK(aclrtMallocHost(&resultBuf, outputSize));
    ACLCHECK(aclrtMemcpy(resultBuf, outputSize, recvBuf, outputSize, ACL_MEMCPY_DEVICE_TO_HOST));
    auto* results = static_cast<PerfResult*>(resultBuf);
    bool passed = true;

    std::error_code dirError;
    std::filesystem::create_directories("output", dirError);
    const char* targetName = ctx->target == SDMA_PERFTEST_TARGET_PEER ? "peer" :
        (ctx->target == SDMA_PERFTEST_TARGET_MTE ? "mte" : "local");
    const std::string csvPath =
        "output/sdma_" + std::string(ctx->drain != 0U ? "bw" : "lat") + "_" +
        (ctx->memoryType == SDMA_PERFTEST_MEM_HOST ? "host_" + std::string(targetName) + "_" : "device_") + "pe" +
        std::to_string(device) + ".csv";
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

    passed = resources.Close() && passed;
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
        "  -t, --test-type <type>       copy|reduce|all (default: all); host memory only supports copy|all\n"
        "      --memory-type <type>    device|host (default: device)\n"
        "      --target <type>        local|peer|mte, only for host memory (default: peer); mte requires --drain\n"
        "      --exponent-range <min> <max> Payload size range, 2^min to 2^max bytes (exponents " +
        std::to_string(SDMA_PERFTEST_MIN_EXPONENT) + ".." + std::to_string(SDMA_PERFTEST_MAX_EXPONENT) +
        ", default: 3 17)\n"
        "      --warmup <count>         Warmup iterations per data point (default: 100)\n"
        "      --loop-count <count>     Timed iterations per data point (default: 1000)\n"
        "      --drain                 Include completion wait and report bandwidth (default: off); required for mte\n"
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
    if (memoryType == SDMA_PERFTEST_MEM_HOST && testType == 1U) {
        HCCL_ERROR("--memory-type host does not support -t reduce; use copy or all");
        return 1;
    }
    if (memoryType == SDMA_PERFTEST_MEM_HOST && target == SDMA_PERFTEST_TARGET_MTE && drain == 0U) {
        HCCL_ERROR("--target mte requires --drain; it measures synchronous whole-batch time");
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

    RankCompletion completion(devCount);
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
        threads.emplace_back(
            [i, &contexts, &results, &completion]() { results[i] = RunSample(&contexts[i], completion); });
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
