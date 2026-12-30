/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_PROF_PROBE_KERNEL_H
#define CCU_PROF_PROBE_KERNEL_H

#include <cstdint>

#include <hccl/hccl_res.h>
#include <ccu/ccu_api/ccu_types.h>
#include <ccu/ccu_api/ccu_primitives.h>

namespace ccu = ::asc::ccu;

namespace ops_comm_ag {

// 被测接口循环次数（仅场景 1 使用）：编译期宏 CCU_PROF_REPEAT（run.sh 可通过同名
// 环境变量覆盖、经 CMake 注入），未注入时兜底 100；场景 2 的循环由 loop/loop_group
// 的 clone/iter 展开实现，不叠加该重复次数
#ifndef CCU_PROF_REPEAT
#define CCU_PROF_REPEAT 100
#endif

// 场景选择：编译期宏 SCENARIO_NUM（run.sh/CMake 注入），未注入时兜底 1
// 1：read(local_addr, remote_addr)  对端片上内存 -> 本端片上内存（mem2mem），
//    顶层 event_wait 探针夹 CCU_PROF_REPEAT 次串行 read 计时
// 2：read(ccu_buffer, remote_addr)  对端片上内存 -> 本端 CCU Buffer，用 1 个
//    config-based loop + loop_group 克隆展开出 16 个并发 clone 覆盖整个源窗口，
//    不加探针——loop_group 自身产生 type16 "LoopGroup" trace 事件，其 dur 即被测耗时
#ifndef SCENARIO_NUM
#define SCENARIO_NUM 1
#endif

// 单片 MS（Memory Slice，ccu_buffer 对应的片上暂存）容量 4096 字节且不可配置。
// MS id 按 CCUA 交织编号：连续 id 每 8 片落在同一 CCUA；单次搬运不跨 CCUA 边界，
// 段首最大 8 片 = 32KB（场景 2 每 clone 的 32KB 缓冲区域即按该上限设计）
constexpr uint64_t MS_SLICE_BYTES = 4096;

// 场景 2 的 loop_group 并发与切分参数：
// - 1 个 config-based loop + clone_num=15 展开出 16 个并发 clone（max_loop_num=16
//   为展开后实例总数，与实例资源 LOOP=16 的 LoopEngine 数对齐）；
// - 每个 clone 用自己 8 片连续 MS（32KB 区域）与独立 event：bufs(16*8)=128 MS、
//   evts(16)，clone 间 ccu_buffer_offset=8、event_offset=1；
// - 段切分 segBytes = total/16：大段（segBytes > 32KB）每迭代整 32KB 交错覆盖
//   （clone 间 +32KB、迭代间 +512KB=16*32KB）；小段（segBytes <= 32KB）一 clone
//   一段连续覆盖（clone 间 +segBytes、单迭代）
constexpr uint32_t LOOP_CLONE_NUM = 15;    // 克隆数（不含原始 loop，1+15=16 并发实例）
constexpr uint32_t LOOP_INSTANCE_NUM = 16; // 展开后并发实例总数
constexpr uint32_t LOOP_GROUP_MAX_LOOP_NUM = LOOP_INSTANCE_NUM; // LoopEngine 池容量（展开后总数）
constexpr uint32_t MS_SLICES_PER_REGION = 8;                    // 每 clone 的 MS 片数：单 CCUA 段内连续上限
constexpr uint64_t CLONE_REGION_BYTES = MS_SLICES_PER_REGION * MS_SLICE_BYTES; // 32KB

// 探针掩码：起点 bit0、终点 bit1；被测原语完成位占 bit2
constexpr uint16_t PROBE_START_MASK = 0x1;
constexpr uint16_t PROBE_END_MASK = 0x2;
constexpr uint16_t PROF_DONE_MASK = 0x4;

// 前同步约定：变量槽编号与 notify 位（rank1 写、rank0 读，两侧一致）
constexpr int SRC_ADDR_VAR_ID = 1;
constexpr int SRC_TOKEN_VAR_ID = 2;
constexpr int EVENT_IDX_0 = 0;
constexpr uint16_t PRE_SYNC_MASK = (1U << SRC_ADDR_VAR_ID) | (1U << SRC_TOKEN_VAR_ID); // 0x6

constexpr uint32_t CHANNEL_NOTIFY_NUM = 3; // Channel 上协商的 notify 槽位数量
constexpr uint32_t CCU_DIE_NUM = 2;
constexpr uint32_t PROF_RANK_SIZE = 2; // 双卡：固定 2 rank

// Kernel 编排上下文：到对端的 Channel 句柄与 rank 信息
struct CcuKernelArgProfProbe {
    ChannelHandle channels[1];
    uint32_t channelCount;
    uint32_t rankId;
    // 场景 2 用的总搬运字节数：config-based loop 的迭代参数在翻译期固化，
    // taskArgs 翻译期不可见（load_arg 存在的原因），须经 kernelArg 传入
    uint64_t totalBytes;
};

// rank1（数据源侧）kernel：把本端 (srcAddr, srcToken) 写入对端变量槽并附带 notify。
// 无探针——被测原语只在 rank0。不可拆成"写变量 + notify_record"两步：硬件不保证
// 两条独立操作的到达顺序，仅 write_variable_with_notify 能保证"先写值后发通知"。
__ccu_host__ void CcuProfSrcKernel(uint64_t sqeSrcAddr, uint64_t sqeSrcToken, ccu_kernel_arg arg)
{
    auto* kernelArg = static_cast<CcuKernelArgProfProbe*>(arg);

    uint32_t argId = 0;
    ccu::variable srcAddr;
    ccu::load_arg(srcAddr, argId++);
    ccu::variable srcToken;
    ccu::load_arg(srcToken, argId++);

    ccu::write_variable_with_notify(
        kernelArg->channels[0], srcAddr, SRC_ADDR_VAR_ID, EVENT_IDX_0, 1U << SRC_ADDR_VAR_ID);
    ccu::write_variable_with_notify(
        kernelArg->channels[0], srcToken, SRC_TOKEN_VAR_ID, EVENT_IDX_0, 1U << SRC_TOKEN_VAR_ID);
}

// 场景 1 被测循环：read(local_addr, remote_addr)——对端片上内存 -> 本端片上内存（mem2mem）。
// 本端地址取 SQE 参数（localAddr/localToken），read 完成置位 evt 的 PROF_DONE_MASK
void ExecuteReadMem2Mem(
    CcuKernelArgProfProbe* kernelArg, const ccu::variable& localAddr, const ccu::variable& localToken,
    const ccu::remote_addr& remote, const ccu::variable& profLen, ccu::event evt)
{
    ccu::local_addr local;
    local.addr = localAddr;
    local.token = localToken;

    for (int i = 0; i < CCU_PROF_REPEAT; ++i) {
        // 被测原语：对端片上内存 -> 本端片上内存 异步读
        ccu::read(kernelArg->channels[0], local, remote, profLen, evt, PROF_DONE_MASK);
        // 完成等待：该 Wait 的 dur 即跨卡搬运等待耗时（trace 中 mask=0x4 的 Wait 事件）
        ccu::event_wait(evt, PROF_DONE_MASK);
    }
}

// 场景 2 被测搬运：read(ccu_buffer, remote_addr)——对端片上内存 -> 本端 CCU Buffer。
// 用 1 个 config-based loop + loop_group 克隆展开出 16 个并发 clone，把整个远端源窗口
// [remote, remote+totalBytes) 经各 clone 自己的 32KB ccu_buffer 区域并发读入：
// - 资源：bufs(16*8)=128 片 MS、evts(16) 个 event，clone 间 buffer 偏移 8 片、event 偏
//   1 槽（array 保证句柄连续，128 片恰对齐块池块边界，每 8 片落在同一 CCUA 段内，
//   段首起步的最大搬运 8*4KB=32KB 正是单次 read 的长度上限）；
// - 段切分 segBytes = totalBytes/16：
//   大段（segBytes > 32KB）：iter_num = segBytes/32KB、len=32KB、迭代间地址 +512KB
//   （16*32KB），clone 间 +32KB——16 个 clone 以 32KB 粒度交错铺满一个 512KB 带，
//   逐迭代推进到下一带；
//   小段（segBytes <= 32KB）：iter_num=1、len=segBytes、迭代间地址不变，clone 间
//   +segBytes——连续分段各管一段；
// - 循环体每次 read 到本 clone 的缓冲区域后 event_wait(0x4) 确认完成（loop 体内
//   的 wait 不产生 type15 打点，仅保证 clone 内逐次 read 串行落地）；
// - 场景 2 不加 event_wait 探针：loop_group 自身产生 type16 "LoopGroup" trace 事件，
//   其 dur 即整个并发搬运（全部 clone 覆盖全窗口）耗时，ccu_marker.py 直接提取
// 对齐约束：totalBytes 须非零且被 16 整除（segBytes 为整数）；大段切分（segBytes >
// 32KB 即 totalBytes > 512KB）时 totalBytes 须被 512KB（16*32KB）整除，否则整除
// 切分会静默丢失尾段。host 侧已对 CCU_PROF_BYTES 做同样校验并拒绝下发。
void ExecuteReadToBuffer(CcuKernelArgProfProbe* kernelArg, const ccu::remote_addr& remote, uint64_t totalBytes)
{
    // 防御性对齐校验（翻译期执行）：host 侧已保证，此处兜底防止其他调用方以未对齐
    // totalBytes 复用本 kernel——segLen 为 0 或尾段静默漏读。不满足时不提交
    // loop_group，trace 中无 LoopGroup 事件，ccu_marker.py 将判 test fail 使坏配置可见
    const uint64_t segBytes = totalBytes / LOOP_INSTANCE_NUM;
    if (totalBytes == 0 || totalBytes % LOOP_INSTANCE_NUM != 0 ||
        (segBytes > CLONE_REGION_BYTES && segBytes % CLONE_REGION_BYTES != 0)) {
        return;
    }

    // 16 个 clone 的缓冲区域（8 片/32KB）与独立完成事件，供 clone 按偏移取用
    ccu::array<ccu::ccu_buffer> bufs(LOOP_INSTANCE_NUM * MS_SLICES_PER_REGION);
    ccu::array<ccu::event> evts(LOOP_INSTANCE_NUM);

    // 段切分：segBytes = 总窗口/16，每 clone 负责 1/16（上方守卫已保证整除）
    uint64_t segLenBytes = segBytes; // 小段默认整段一读
    uint64_t iterNum = 1;
    uint64_t iterAddrOffset = 0;
    uint64_t cloneAddrOffset = segBytes;
    if (segBytes > CLONE_REGION_BYTES) {
        // 大段：整 32KB 交错覆盖——clone i 从 i*32KB 起，每迭代前进 16*32KB=512KB
        segLenBytes = CLONE_REGION_BYTES;
        iterNum = segBytes / CLONE_REGION_BYTES;
        iterAddrOffset = LOOP_INSTANCE_NUM * CLONE_REGION_BYTES;
        cloneAddrOffset = CLONE_REGION_BYTES;
    }

    // 单次搬运长度：翻译期固化为立即数装入 Xn，执行期 read 取用
    ccu::variable segLen;
    segLen = segLenBytes;

    // 循环体：read 到本 clone 的缓冲区域（基准 bufs[0]/evts[0]，clone 按偏移推进）
    // 后 event_wait 完成位（0x4），把数据从对端 GM 逐次搬入各自 ccu_buffer
    ccu::func body([&]() {
        ccu::read(kernelArg->channels[0], bufs[0], remote, segLen, evts[0], PROF_DONE_MASK);
        ccu::event_wait(evts[0], PROF_DONE_MASK);
    });

    // 1 个 config-based loop：iter_num 次迭代，每迭代地址前进 iterAddrOffset
    ccu_loop_config loopCfg{};
    loopCfg.addr_offset = iterAddrOffset;
    loopCfg.iter_num = iterNum;
    ccu::loop profLoop(loopCfg, body);

    // loop_group：clone_num=15 展开出 16 个并发 clone；clone 间地址 +cloneAddrOffset、
    // buffer +8 片、event +1 槽；max_loop_num=16（展开后实例总数），构造即完成提交
    ccu_loop_group_config groupCfg{};
    groupCfg.clone_num = LOOP_CLONE_NUM;
    groupCfg.addr_offset = cloneAddrOffset;
    groupCfg.ccu_buffer_offset = MS_SLICES_PER_REGION;
    groupCfg.event_offset = 1;
    ccu::loop_group group(groupCfg, LOOP_GROUP_MAX_LOOP_NUM, {profLoop});
}

// rank0（读取侧，被测）kernel：绑定对端变量槽 -> 前同步等待 -> 按场景执行被测搬运
__ccu_host__ void CcuProfProbeKernel(uint64_t sqeLocalAddr, uint64_t sqeLocalToken, uint64_t sqeLen, ccu_kernel_arg arg)
{
    auto* kernelArg = static_cast<CcuKernelArgProfProbe*>(arg);

    // SQE 三参数按序加载（两场景共用签名；场景 2 不用本端地址与长度，
    // 切分参数经 kernelArg->totalBytes 翻译期读取）
    uint32_t argId = 0;
    ccu::variable localAddr;
    ccu::load_arg(localAddr, argId++);
    ccu::variable localToken;
    ccu::load_arg(localToken, argId++);
    ccu::variable profLen;
    ccu::load_arg(profLen, argId++);

    // 注册期绑定对端将写入的变量槽（运行期收对端写来的值）
    ccu::variable remoteAddr = ccu::get_res_by_channel<ccu::variable>(kernelArg->channels[0], SRC_ADDR_VAR_ID);
    ccu::variable remoteToken = ccu::get_res_by_channel<ccu::variable>(kernelArg->channels[0], SRC_TOKEN_VAR_ID);

    // 前同步：等对端把 (srcAddr, srcToken) 写入本端（该 Wait mask=0x6，trace 中可见，不计入被测区间）
    ccu::notify_wait(kernelArg->channels[0], EVENT_IDX_0, PRE_SYNC_MASK);

    // 组装远端地址：取对端同步来的变量（两场景共用）
    ccu::remote_addr remote;
    remote.addr = remoteAddr;
    remote.token = remoteToken;

#if SCENARIO_NUM == 1
    // 场景 1：顶层探针夹 CCU_PROF_REPEAT 次串行 read 计时（探针为 mask 1/2 的零耗时 Wait 打点）
    ccu::event evt;
    ccu::event_record(evt, PROBE_START_MASK);
    ccu::event_record(evt, PROBE_END_MASK);
    // 起点探针：record 置位后立即 wait，构成零耗时 Wait 打点
    ccu::event_wait(evt, PROBE_START_MASK);
    ExecuteReadMem2Mem(kernelArg, localAddr, localToken, remote, profLen, evt);
    // 终点探针
    ccu::event_wait(evt, PROBE_END_MASK);
#elif SCENARIO_NUM == 2
    // 场景 2：不加 event_wait 探针——loop_group 产生 type16 "LoopGroup" trace 事件，
    // 其 dur 即整个 16 并发 clone 搬运耗时，ccu_marker.py --summary 直接提取
    ExecuteReadToBuffer(kernelArg, remote, kernelArg->totalBytes);
#else
#error "SCENARIO_NUM must be 1 or 2"
#endif
}

} // namespace ops_comm_ag

#endif // CCU_PROF_PROBE_KERNEL_H
