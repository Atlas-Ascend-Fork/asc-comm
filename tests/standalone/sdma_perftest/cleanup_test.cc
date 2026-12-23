/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cassert>
#include <atomic>
#include <cerrno>
#include <sys/mman.h>
#include <vector>

static void* TestMmap(void*, size_t, int, int, int, off_t);
static int TestMunmap(void*, size_t);
#define mmap TestMmap
#define munmap TestMunmap
#define main sdma_sample_entry
#include "../../../examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/testcase/main.cc"
#undef main
#undef munmap
#undef mmap

namespace {
thread_local std::vector<int> events;
std::atomic<int> ranksFinished{0};
bool failOrdinaryPages = false;
int failCleanupStep = 0;
} // namespace
static void* TestMmap(void* addr, size_t size, int prot, int flags, int fd, off_t offset)
{
    if (flags & MAP_HUGETLB) {
        assert((flags & MAP_HUGE_1GB) == MAP_HUGE_1GB);
        assert(size % HUGE_PAGE_1G == 0);
        errno = ENOMEM;
        return MAP_FAILED;
    }
    if (failOrdinaryPages) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return mmap(addr, size, prot, flags, fd, offset);
}
static int TestMunmap(void* ptr, size_t size)
{
    events.push_back(4);
    return munmap(ptr, size);
}
extern "C" aclError aclrtSynchronizeStream(aclrtStream)
{
    events.push_back(1);
    return failCleanupStep == 1 ? 1 : ACL_SUCCESS;
}
extern "C" HcclResult HcclCommDestroy(HcclComm)
{
    assert(ranksFinished == 2);
    events.push_back(2);
    return failCleanupStep == 2 ? HCCL_E_INTERNAL : HCCL_SUCCESS;
}
static int32_t Unmap(const void*)
{
    events.push_back(3);
    return failCleanupStep == 3 ? 1 : 0;
}
extern "C" aclError aclrtFree(void*)
{
    events.push_back(5);
    return ACL_SUCCESS;
}
extern "C" aclError aclrtFreeHost(void*)
{
    events.push_back(6);
    return ACL_SUCCESS;
}
extern "C" aclError aclrtDestroyStream(aclrtStream)
{
    events.push_back(7);
    return ACL_SUCCESS;
}
extern "C" aclError aclrtResetDevice(int32_t)
{
    events.push_back(8);
    return ACL_SUCCESS;
}

int main()
{
    size_t mapped = 0;
    assert(AllocateHugePage(0, mapped) == nullptr);
    assert(AllocateHugePage(SIZE_MAX, mapped) == nullptr);
    auto ptr = AllocateHugePage(32, mapped);
    assert(ptr != nullptr && mapped == static_cast<size_t>(sysconf(_SC_PAGESIZE)));
    assert(reinterpret_cast<uintptr_t>(ptr) % mapped == 0);
    assert(munmap(ptr, mapped) == 0);
    failOrdinaryPages = true;
    assert(AllocateHugePage(32, mapped) == nullptr);
    failOrdinaryPages = false;

    // A failed allocation before mapping still retires stream/communicator on an early return.
    ranksFinished = 2;
    RankCompletion one(1);
    auto earlyReturn = [&] {
        SampleResources r(0, one);
        r.comm = reinterpret_cast<HcclComm>(1);
        r.stream = reinterpret_cast<aclrtStream>(2);
        r.deviceSet = true;
        return;
    };
    earlyReturn();
    assert((events == std::vector<int>{1, 2, 7, 8}));

    ranksFinished = 0;
    RankCompletion two(2);
    auto rank = [&](uint32_t id) {
        events.clear();
        SampleResources r(id, two);
        r.comm = reinterpret_cast<HcclComm>(1);
        r.stream = reinterpret_cast<aclrtStream>(2);
        r.deviceSet = true;
        r.hostSendBuf = AllocateHugePage(32, r.hostMapSize);
        assert(r.hostSendBuf != nullptr);
        r.hostMemDesc.addr = r.hostSendBuf;
        r.hostMapApi.unmapFromDev = Unmap;
        r.mapped = true;
        r.recvBuf = reinterpret_cast<void*>(3);
        r.hostBuf = reinterpret_cast<void*>(4);
        r.resultBuf = reinterpret_cast<void*>(5);
        ++ranksFinished;
        assert(r.Close());
        assert((events == std::vector<int>{1, 2, 3, 4, 5, 6, 6, 7, 8}));
        assert(r.Close()); // Destructor/explicit Close must not double-release.
        assert(events.size() == 9);
    };
    std::thread first(rank, 0);
    std::thread second(rank, 1);
    first.join();
    second.join();
    // Failed synchronization, communicator teardown or unmapping must not free live buffers.
    for (int step = 1; step <= 3; ++step) {
        events.clear();
        failCleanupStep = step;
        RankCompletion completion(1);
        SampleResources r(0, completion);
        r.comm = reinterpret_cast<HcclComm>(1);
        r.stream = reinterpret_cast<aclrtStream>(2);
        r.hostSendBuf = reinterpret_cast<void*>(3);
        r.mapped = true;
        r.hostMapApi.unmapFromDev = Unmap;
        assert(!r.Close());
        assert(!r.Close());
        assert(events.size() == static_cast<size_t>(step));
        for (int i = 0; i < step; ++i) {
            assert(events[i] == i + 1);
        }
    }
    failCleanupStep = 0;
    // One rank's failed synchronization prevents peers from releasing exported memory too.
    RankCompletion failedRanks(2);
    std::thread failed([&] { assert(!failedRanks.Wait(false)); });
    assert(!failedRanks.Wait(true));
    failed.join();
    puts("host allocation fallback and resource cleanup passed");
}
