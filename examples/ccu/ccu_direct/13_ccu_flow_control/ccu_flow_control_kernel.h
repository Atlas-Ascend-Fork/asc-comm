/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_FLOW_CONTROL_KERNEL_H
#define CCU_FLOW_CONTROL_KERNEL_H

#include <hccl/hccl_res.h>
#include <ccu/ccu_api/ccu_types.h>
#include <ccu/ccu_api/ccu_primitives.h>

namespace ccu = ::asc::ccu;

namespace ops_comm_ag {
constexpr uint32_t CHANNEL_NOTIFY_NUM = 3;

constexpr uint32_t CCU_DIE_NUM = 2;

// 传给 CCU Kernel 的编排上下文：仅保留本 rank 与对端一条链路，及 rank 信息
struct CcuFlowControlKernelArg {
    ChannelHandle channels[2]{};
    uint32_t channelCount{0};
    uint32_t rankId{0};
    uint32_t rankSize{0};
};

// Kernel 运行期上下文：本端输入/输出地址与 token、数据量，以及对端登记的输出地址与 token
struct FlowControlContext {
    const CcuFlowControlKernelArg* arg = nullptr;
    ccu::variable input;
    ccu::variable inputToken;
    ccu::variable output;
    ccu::variable outputToken;
    ccu::variable dataSize;
    ccu::variable remoteOutput;
    ccu::variable remoteOutputToken;
    ccu::event event;
};

constexpr uint32_t RANK_SIZE = 2;

// notify 标识与事件掩码：与对端交换输出地址/token、后同步各用一个位
// 通道变量槽位：每条 channel 仅预留 4 个（下标 0-3），槽 1/2 用于输出地址与 token
constexpr uint32_t OUTPUT_XN_ID = 1;

constexpr uint32_t TOKEN_XN_ID = 2;

constexpr uint32_t CKE_IDX_0 = 0;

constexpr uint32_t POST_SYNC_ID = 3;

constexpr uint16_t EVENT_MASK = 1;

// 把地址与 token 组装成本地地址描述，供 ccu 搬运接口使用
ccu::local_addr MakeLocalAddr(const ccu::variable& address, const ccu::variable& token)
{
    ccu::local_addr addr;
    addr.addr = address;
    addr.token = token;
    return addr;
}

// 与对端互换输出地址与 token，保持与数据搬运样例一致的建链与同步骨架
ccu_result ExchangeRemoteOutput(FlowControlContext& ctx)
{
    ccu::write_variable_with_notify(ctx.arg->channels[0], ctx.output, OUTPUT_XN_ID, CKE_IDX_0, 1U << OUTPUT_XN_ID);
    ccu::write_variable_with_notify(ctx.arg->channels[0], ctx.outputToken, TOKEN_XN_ID, CKE_IDX_0, 1U << TOKEN_XN_ID);
    const uint32_t allBits = (1U << OUTPUT_XN_ID) | (1U << TOKEN_XN_ID);
    ccu::notify_wait(ctx.arg->channels[0], CKE_IDX_0, allBits);
    return ccu_result::CCU_SUCCESS;
}

// 场景 1：CCU_DO/CCU_WHILE/CCU_IF/CCU_ELSE 软件控制流宏 + local_notify 跨 kernel 同步。
// 以"路径位累加器"确保每个控制宏的预期路径都实际执行：
//   - do-while 循环 1 遍，result += 0b0001；
//   - 独立 CCU_WHILE 循环 1 遍（前判语义），result += 0b0010；
//   - 独立 CCU_IF 走 true 分支，result += 0b0100；
//   - CCU_IF + CCU_ELSE 走 false（else）分支，result += 0b1000；
// 四条路径全部走对后 result == 0b1111，回写 output 首 8 字节，host 侧按位精确校验；
// 任一路径未按预期执行都会使 result 缺位，校验 FAIL。
// 各宏的条件与前序宏的执行结果关联（如 IF 的条件引用 while 的循环计数）。
// event_record("tag", mask)/event_wait("tag", mask) 为 local_notify 重载（同 die 跨 kernel）。
ccu_result ExecuteControlFlowAndLocalNotify(FlowControlContext& ctx)
{
    // 控制流条件仅支持"变量与立即数"比较（双变量比较是 V2 能力，V1 上翻译会直接失败），
    // 立即数不可直接参与算术，故位值与计数均先赋给 variable
    ccu::variable result;
    result = 0;
    ccu::variable bitDoWhile;
    bitDoWhile = 0b0001;
    ccu::variable bitWhile;
    bitWhile = 0b0010;
    ccu::variable bitIf;
    bitIf = 0b0100;
    ccu::variable bitIfElse;
    bitIfElse = 0b1000;
    ccu::variable one;
    one = 1;
    ccu::variable doCounter;
    doCounter = 0;
    ccu::variable whileCounter;
    whileCounter = 0;

    // local_notify 生产侧：record 与 wait 以相同 tag 配对（同 die 跨 kernel 同步）。
    // 本 kernel 内先 record 后 wait 同一 tag：信号已置位，wait 立即放行，
    // 用于演示配对用法且不阻塞流程
    ccu::event_record("transfer_ready", 0x1);

    // 1) CCU_DO + CCU_WHILE：do-while 循环 1 遍（body 至少执行一次，条件满足后退出），置 0b0001
    CCU_DO
    {
        result = result + bitDoWhile;
        doCounter = doCounter + one;
    }
    CCU_WHILE(doCounter != 1ULL);

    // 2) 独立 CCU_WHILE 循环：先判断条件再执行 body（与 do-while 的"先执行后判断"相对），
    //    循环 1 遍，置 0b0010
    CCU_WHILE(whileCounter != 1ULL)
    {
        result = result + bitWhile;
        whileCounter = whileCounter + one;
    }

    // 3) 独立 CCU_IF：走 true 分支，置 0b0100。
    //    条件关联 while 的执行结果：while 恰好循环 1 遍时 whileCounter == 1 为真
    CCU_IF(whileCounter == 1ULL) { result = result + bitIf; }

    // 4) CCU_IF + CCU_ELSE：走 false（else）分支，置 0b1000。
    //    前三步全部按预期执行时 result == 0b0111，条件为假进入 else
    CCU_IF(result != 0b0111ULL)
    {
        // 前序宏未按预期执行才会进入此分支：不置位，交由 host 校验暴露
    }
    CCU_ELSE { result = result + bitIfElse; }

    // 5) 结果回写：result 落到 output 首 8 字节，四条路径全部走对时为 0b1111
    ccu::variable dstAddr;
    dstAddr = ctx.output;
    ccu::store(dstAddr, result);

    // local_notify 消费侧：等待与生产侧相同 tag 的信号（先 record 后 wait，立即放行）。
    // 注意 tag 必须与 record 侧完全一致：record 的 tag 若无配对的 wait，
    // kernel 注册（翻译）阶段会因找不到 exported 资源而失败
    ccu::event_wait("transfer_ready", 0x1);
    return ccu_result::CCU_SUCCESS;
}

// 场景 2：config-based 硬件 Loop 演示。
// loop/loop_group 的编译期配置形态：迭代参数翻译期固化为常量，
// 与 var-based 形态（由 variable 位段在执行期决定）相对。
// 缓冲区仅 4 个 FP32（16 字节），故地址偏移置 0、固定 2 轮，两轮重复拷贝同一块，
// 结果仍为 input；LoopGroup 为单 Loop、无克隆，构造即完成提交
ccu_result ExecuteConfigLoop(FlowControlContext& ctx)
{
    const ccu::local_addr input = MakeLocalAddr(ctx.input, ctx.inputToken);
    const ccu::local_addr output = MakeLocalAddr(ctx.output, ctx.outputToken);

    // 循环体：无入参 lambda，仅含本地搬运与等待
    //（loop body 内禁止 event_record/notify 类接口与软件分支宏）
    ccu::func body([&input, &output, &ctx]() {
        ccu::local_copy(output, input, ctx.dataSize, ctx.event, EVENT_MASK);
        ccu::event_wait(ctx.event, EVENT_MASK);
    });

    // config-based loop：迭代参数翻译期固化
    ccu_loop_config loopCfg{};
    loopCfg.addr_offset = 0;
    loopCfg.iter_num = 2;
    ccu::loop transferLoop(loopCfg, body);

    // config-based loop_group：单 Loop 场景全字段置 0，构造即完成提交
    ccu_loop_group_config groupCfg{};
    ccu::loop_group group(groupCfg, 1, {transferLoop});
    return ccu_result::CCU_SUCCESS;
}

// 带参函数块：封装"经片上缓存中转的两段搬运"这一可复用步骤。
// 5 个 variable 形参全部为入参（源/目的地址与 token、长度），运行期经 in-arg 拷贝流入；
// 函数块内部自建 address/ccu_buffer/event 资源，与调用方解耦。
// 首次调用时合成函数块并录制一次指令，后续调用仅生成跳转，指令空间只占用一份。
ccu::func StagedCopyFunc([](ccu::variable srcAddr, ccu::variable srcToken, ccu::variable dstAddr,
                            ccu::variable dstToken, ccu::variable len) {
    ccu::address srcAddrRes;
    srcAddrRes = srcAddr;
    ccu::address dstAddrRes;
    dstAddrRes = dstAddr;

    ccu::local_addr src;
    src.addr = srcAddrRes;
    src.token = srcToken;
    ccu::local_addr dst;
    dst.addr = dstAddrRes;
    dst.token = dstToken;

    ccu::ccu_buffer staging;
    ccu::event done;
    ccu::local_copy(staging, src, len, done, 1);
    ccu::event_wait(done, 1);
    ccu::local_copy(dst, staging, len, done, 1);
    ccu::event_wait(done, 1);
});

// 场景 3：ccu::call_func 带参函数块演示。
// 源/目的地址与 token、长度共 5 个 variable 实参传入函数块，块内完成"经 CCU Buffer
// 中转的两段搬运"（本端片上内存 -> 本端CCU Buffer -> 本端片上内存），输出 = 输入；
// 函数块内自建 address/ccu_buffer/event 资源，与调用方解耦，指令空间只占用一份
ccu_result ExecuteCallFunc(FlowControlContext& ctx)
{
    ccu::call_func<StagedCopyFunc>(ctx.input, ctx.inputToken, ctx.output, ctx.outputToken, ctx.dataSize);
    return ccu_result::CCU_SUCCESS;
}

// 场景 4：Ascend 960DT系列产品独有的 variable 间比较演示：CCU_IF(var >= var)。
// 与立即数比较不同，比较双方均为 variable，运行期取自寄存器值，
// 仅 dav-9201（Ascend 960DT系列产品）支持；版本+场景校验位于 main.asc 入口，
// 非 dav-9201 构建下跳过执行（打屏 test skip! 并退出）。
// 顺带覆盖 960DT 独有的移位与按位或运算符：lhs >= rhs 为真走 then 置 0b11，
// 左移两位搬到高位（0b1100），交换比较方向后 rhs >= lhs 为假走 else 按位或补低位；
// 全部按预期时 result == 0b1111，回写 output 首 8 字节由 host 按位校验。
ccu_result ExecuteVarCompare(FlowControlContext& ctx)
{
    // 位值与比较数均为 variable：960DT 上 variable 间比较直接支持，
    // 立即数比较路径则须先把比较值赋给 variable
    ccu::variable result;
    result = 0;
    ccu::variable bitCmp;
    bitCmp = 0b11;
    ccu::variable lhs;
    lhs = 3;
    ccu::variable rhs;
    rhs = 2;
    // 移位量须为 variable：移位运算符不支持立即数操作数
    ccu::variable shiftByTwo;
    shiftByTwo = 2;

    // 1) lhs >= rhs 为真（3 >= 2）：走 then 分支，置 0b11
    CCU_IF(lhs >= rhs) { result = result + bitCmp; }

    // 2) 左移两位：结果搬到高位（0b11 -> 0b1100）
    result = result << shiftByTwo;

    // 3) 交换比较方向，rhs >= lhs 为假（2 >= 3）：走 else 分支，按位或补低位
    CCU_IF(rhs >= lhs)
    {
        // 条件为假不会进入：不置位，交由 host 校验暴露
    }
    CCU_ELSE { result |= bitCmp; }

    // 4) 结果回写：两路比较与移位/按位或都按预期时 result == 0b1111
    ccu::variable dstAddr;
    dstAddr = ctx.output;
    ccu::store(dstAddr, result);
    return ccu_result::CCU_SUCCESS;
}

// Host 侧 CCU Kernel：通过 SQE 下发 CCU 编排指令。
// 编排为：读取对端输出 Variable -> 加载任务参数 -> 互换输出地址 -> 按场景执行流程控制 -> 后同步

__ccu_host__ void CcuFlowControlKernel(
    uint64_t sqeArgs1, uint64_t sqeArgs2, uint64_t sqeArgs3, uint64_t sqeArgs4, uint64_t sqeArgs5, ccu_kernel_arg arg)
{
    auto* kernelArg = static_cast<CcuFlowControlKernelArg*>(arg);
    if (kernelArg == nullptr || kernelArg->rankSize != 2U || kernelArg->channelCount != 1U) {
        return;
    }

    FlowControlContext ctx{};
    ctx.arg = kernelArg;
    // 读取对端通道上登记的输出地址与 token
    ctx.remoteOutput = ccu::get_res_by_channel<ccu::variable>(kernelArg->channels[0], OUTPUT_XN_ID);
    ctx.remoteOutputToken = ccu::get_res_by_channel<ccu::variable>(kernelArg->channels[0], TOKEN_XN_ID);

    // 按 SQE 顺序加载任务参数，load_arg 必须在程序最开始时调用
    uint32_t argId = 0;
    ccu::load_arg(ctx.input, argId++);
    ccu::load_arg(ctx.output, argId++);
    ccu::load_arg(ctx.inputToken, argId++);
    ccu::load_arg(ctx.outputToken, argId++);
    ccu::load_arg(ctx.dataSize, argId++);

    ExchangeRemoteOutput(ctx);

    // 编译期选择流程控制场景：1 软件控制流宏 + local_notify，2 config-based 硬件 Loop，
    // 3 call_func 带参函数块，4 variable 间比较（仅 dav-9201）
#if SCENARIO_NUM == 1
    ExecuteControlFlowAndLocalNotify(ctx);
#elif SCENARIO_NUM == 2
    ExecuteConfigLoop(ctx);
#elif SCENARIO_NUM == 3
    ExecuteCallFunc(ctx);
#elif SCENARIO_NUM == 4
    ExecuteVarCompare(ctx);
#else
#error "SCENARIO_NUM must be 1, 2, 3, or 4"
#endif

    // 后同步：通知对端本 rank 已完成，并等对端完成
    ccu::notify_record(kernelArg->channels[0], CKE_IDX_0, 1U << POST_SYNC_ID);
    ccu::notify_wait(kernelArg->channels[0], CKE_IDX_0, 1U << POST_SYNC_ID);
}

} // namespace ops_comm_ag

#endif // CCU_FLOW_CONTROL_KERNEL_H
