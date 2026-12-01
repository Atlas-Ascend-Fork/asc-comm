/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License");
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <acl/acl_rt.h>
#include <hccl/hccl_types.h>
#include <asccomm_custom_udma_perftest.h>

#define ACLCHECK(ret)                                                                          \
    do {                                                                                       \
        if (ret != ACL_SUCCESS) {                                                              \
            printf("acl interface return err %s:%d, retcode: %d \n", __FILE__, __LINE__, ret); \
            return ret;                                                                        \
        }                                                                                      \
    } while (0)

#define HCCLCHECK(ret)                                                                          \
    do {                                                                                        \
        if (ret != HCCL_SUCCESS) {                                                              \
            printf("hccl interface return err %s:%d, retcode: %d \n", __FILE__, __LINE__, ret); \
            return ret;                                                                         \
        }                                                                                       \
    } while (0)

// 本样例只做两卡互打：无论可见几张卡，comm 固定由前两张可见设备组成。
constexpr uint32_t COMM_RANK_SIZE = 2U;

struct ThreadContext {
    HcclRootInfo* rootInfo = nullptr;
    uint32_t device = 0;
    uint32_t testType = 4;
    uint32_t minExponent = 8;
    uint32_t maxExponent = 20;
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
            return "asccomm_write_on_thread";
        case 1U:
            return "asccomm_write_reduce_on_thread";
        case 2U:
            return "asccomm_write_with_notify_on_thread";
        case 3U:
            return "asccomm_write_reduce_with_notify_on_thread";
        case 4U:
            return "asccomm_read_on_thread";
        case 5U:
            return "asccomm_read_reduce_on_thread";
        case 6U:
            return "asccomm_batch_transfer_on_thread";
        default:
            return "unknown";
    }
}

static int RunSample(ThreadContext* ctx)
{
    uint32_t device = ctx->device;
    constexpr uint64_t count = 1;
    const bool testAll = ctx->testType == UDMA_PERFTEST_ALL;
    const uint32_t firstApi = testAll ? 0U : ctx->testType;
    const uint32_t exponentCount = ctx->maxExponent - ctx->minExponent + 1U;
    const uint32_t resultCount = (testAll ? static_cast<uint32_t>(UDMA_PERFTEST_ALL) : 1U) * exponentCount;
    constexpr size_t inputSize = count * sizeof(uint32_t);
    const size_t outputSize = resultCount * sizeof(PerfResult);

    ACLCHECK(aclrtSetDevice(static_cast<int32_t>(device)));
    uint64_t actualOpTimeoutUs = 0;
    const aclError timeoutRet = aclrtSetOpExecuteTimeOutV2(1836ULL * 1000000ULL, &actualOpTimeoutUs);
    ACLCHECK(timeoutRet);

    HcclComm hcclComm = nullptr;
    HCCLCHECK(HcclCommInitRootInfo(COMM_RANK_SIZE, ctx->rootInfo, device, &hcclComm));

    aclrtStream stream = nullptr;
    ACLCHECK(aclrtCreateStream(&stream));

    void* sendBuf = nullptr;
    void* recvBuf = nullptr;
    ACLCHECK(aclrtMalloc(&sendBuf, inputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    ACLCHECK(aclrtMalloc(&recvBuf, outputSize, ACL_MEM_MALLOC_HUGE_ONLY));
    const aclError clearRet = aclrtMemset(recvBuf, outputSize, 0, outputSize);
    ACLCHECK(clearRet);

    void* hostBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&hostBuf, inputSize));
    auto* hostValue = static_cast<uint32_t*>(hostBuf);
    *hostValue = static_cast<uint32_t>(device + 1);
    ACLCHECK(aclrtMemcpy(sendBuf, inputSize, hostBuf, inputSize, ACL_MEMCPY_HOST_TO_DEVICE));

    HCCLCHECK(UdmaPerftestCustom(
        sendBuf, recvBuf, count, HCCL_DATA_TYPE_UINT32, hcclComm, stream, ctx->testType, ctx->minExponent,
        ctx->maxExponent, ctx->warmup, ctx->loopCount, ctx->drain, resultCount));
    ACLCHECK(aclrtSynchronizeStream(stream));

    void* resultBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&resultBuf, outputSize));
    ACLCHECK(aclrtMemcpy(resultBuf, outputSize, recvBuf, outputSize, ACL_MEMCPY_DEVICE_TO_HOST));
    auto* results = static_cast<PerfResult*>(resultBuf);
    bool passed = true;

    std::error_code dirError;
    std::filesystem::create_directories("output", dirError);
    const std::string csvPath =
        "output/udma_" + std::string(ctx->drain != 0U ? "bw" : "lat") + "_pe" + std::to_string(device) + ".csv";
    std::ofstream csv(csvPath);
    csv << "API,DataSize/B,Npus,Blocks,UBsize/KiB,Loop,Drain,Bandwidth/GB/s,SingleCoreTime/us\n";
    for (uint32_t i = 0; i < resultCount; ++i) {
        const uint32_t api = firstApi + i / exponentCount;
        const uint32_t exponent = ctx->minExponent + i % exponentCount;
        if (results[i].result != device + 1U || results[i].api != api || results[i].exponent != exponent) {
            std::cerr << "rank " << device << " invalid timing record " << i << ": expected API " << ApiName(api)
                      << ", exponent " << exponent << ", marker " << device + 1U << "; got API " << results[i].api
                      << ", exponent " << results[i].exponent << ", marker " << results[i].result << std::endl;
            passed = false;
            break;
        }
        const uint64_t elapsedNs = (static_cast<uint64_t>(results[i].elapsedNsHigh) << 32) | results[i].elapsedNsLow;
        const double avgTimeUs = static_cast<double>(elapsedNs) / static_cast<double>(ctx->loopCount) / 1000.0;
        const double bandwidth =
            ctx->drain != 0U ?
                static_cast<double>((1ULL << results[i].exponent) * ctx->loopCount) / static_cast<double>(elapsedNs) :
                0.0;
        csv << ApiName(results[i].api) << "," << (1ULL << results[i].exponent) << "," << COMM_RANK_SIZE << ",1,16,"
            << ctx->loopCount << "," << ctx->drain << "," << bandwidth << "," << avgTimeUs << "\n";
    }

    csv.close();
    if (dirError || !csv) {
        std::cerr << "rank " << device << " failed to write " << csvPath << std::endl;
        passed = false;
    }
    std::cout << "rankId: " << device << ", udma perftest records: " << (passed ? "(passed)" : "(failed)") << std::endl;

    ACLCHECK(aclrtFreeHost(resultBuf));
    ACLCHECK(aclrtFreeHost(hostBuf));
    HCCLCHECK(HcclCommDestroy(hcclComm));
    ACLCHECK(aclrtFree(sendBuf));
    ACLCHECK(aclrtFree(recvBuf));
    ACLCHECK(aclrtDestroyStream(stream));
    ACLCHECK(aclrtResetDevice(device));
    return passed ? 0 : 1;
}

static uint32_t ParseTestType(const std::string& value)
{
    if (value == "write") {
        return 0;
    }
    if (value == "write_reduce") {
        return 1;
    }
    if (value == "write_with_notify") {
        return 2;
    }
    if (value == "write_reduce_with_notify") {
        return 3;
    }
    if (value == "read") {
        return 4;
    }
    if (value == "read_reduce") {
        return 5;
    }
    if (value == "batch_transfer") {
        return 6;
    }
    if (value == "all") {
        return UDMA_PERFTEST_ALL;
    }
    std::cerr << "Unsupported test type: " << value << std::endl;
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
        std::cerr << "Invalid " << name << ": " << value << std::endl;
        exit(1);
    }
}

static void PrintUsage()
{
    std::cout << "Usage: custom_udma_perftest [options]\n"
              << "  -t, --test-type <type>       "
                 "write|write_reduce|write_with_notify|write_reduce_with_notify|read|read_reduce|batch_transfer|all "
                 "(default: all)\n"
              << "      --exponent-range <min> <max> Payload size range, 2^min to 2^max bytes (exponents "
              << UDMA_PERFTEST_MIN_EXPONENT << ".." << UDMA_PERFTEST_MAX_EXPONENT << ", default: 8 20)\n"
              << "      --warmup <count>         Warmup iterations per data point (default: 100)\n"
              << "      --loop-count <count>     Timed iterations per data point (default: 1000)\n"
              << "      --drain                 Include completion wait and report bandwidth (default: off)\n"
              << "  -h, --help                   Show this help\n";
}

int main(int argc, char** argv)
{
    uint32_t testType = UDMA_PERFTEST_ALL;
    uint32_t minExponent = 8;
    uint32_t maxExponent = 20;
    uint32_t warmup = 100;
    uint32_t loopCount = 1000;
    uint32_t drain = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "-t" || arg == "--test-type") && i + 1 < argc) {
            testType = ParseTestType(argv[++i]);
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
            std::cerr << "Unknown or incomplete option: " << arg << std::endl;
            PrintUsage();
            return 1;
        }
    }
    if (minExponent > maxExponent || minExponent < UDMA_PERFTEST_MIN_EXPONENT ||
        maxExponent > UDMA_PERFTEST_MAX_EXPONENT) {
        std::cerr << "Invalid exponent range: " << minExponent << " " << maxExponent << std::endl;
        return 1;
    }
    if (warmup > 1000000 || loopCount == 0 || loopCount > 1000000) {
        std::cerr << "Invalid warmup or loop count" << std::endl;
        return 1;
    }
    if (drain > 1U) {
        std::cerr << "Invalid drain flag" << std::endl;
        return 1;
    }

    ACLCHECK(aclInit(nullptr));
    uint32_t devCount = 0;
    ACLCHECK(aclrtGetDeviceCount(&devCount));
    std::cout << "Found " << devCount << " NPU device(s) available" << std::endl;
    if (devCount < COMM_RANK_SIZE) {
        std::cerr << "This UDMA perftest sample requires at least 2 NPU devices" << std::endl;
        ACLCHECK(aclFinalize());
        return 1;
    }
    if (devCount > COMM_RANK_SIZE) {
        std::cout << devCount << " NPU devices visible; using the first " << COMM_RANK_SIZE
                  << " (use ASCEND_RT_VISIBLE_DEVICES to pick different devices)" << std::endl;
    }

    ACLCHECK(aclrtSetDevice(0));
    void* rootInfoBuf = nullptr;
    ACLCHECK(aclrtMallocHost(&rootInfoBuf, sizeof(HcclRootInfo)));
    auto* rootInfo = static_cast<HcclRootInfo*>(rootInfoBuf);
    HCCLCHECK(HcclGetRootInfo(rootInfo));

    std::vector<ThreadContext> contexts(COMM_RANK_SIZE);
    std::vector<std::thread> threads;
    std::vector<int> results(COMM_RANK_SIZE, 1);
    for (uint32_t i = 0; i < COMM_RANK_SIZE; ++i) {
        contexts[i].rootInfo = rootInfo;
        contexts[i].device = i;
        contexts[i].testType = testType;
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
    for (uint32_t i = 0; i < COMM_RANK_SIZE; ++i) {
        if (results[i] != 0) {
            std::cerr << "rankId: " << i << " failed" << std::endl;
            return results[i];
        }
    }
    std::cout << "UdmaPerftest test completed successfully" << std::endl;
    return 0;
}
