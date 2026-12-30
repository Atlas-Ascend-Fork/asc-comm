# 模式：API 选型

适用：用户要用 Jetty 接口完成一次通信，但还没确定具体方法，或需要比较同一能力的多个重载。

## 判断顺序

1. **确定执行模型**：SIMD（`asc::urma_jetty`）还是 SIMT（`asc::simt::urma_jetty`）。SIMD 走 `asccomm_work_queue.h`，SIMT 走 `asccomm_work_queue_simt.h`；两者的 `override_id` 前缀分别是 `wq.simd.` 和 `wq.simt.`。
2. **确定操作类型**：write / read / atomic / completion / cursor / doorbell / metadata。用 `catalog --profile` 按类别浏览。
3. **确定数据形态**：单段连续（`write_nbi`）、值内联（`write_value_nbi`）、带通知（`write_with_notify_nbi`）、多 SGE（`write_nbi<SGE_NUM>`）、指定 SQ 位置（`write_positioned_nbi`）。
4. **确定提交时机**：立即发布（`do_commit=true`）还是延迟发布（`do_commit=false` + `ring_doorbell`）。

## 命令

```bash
API_Q=.asc_harness/modules/apis/scripts/access.py
python3 $API_Q catalog --model simd --profile jetty_write
python3 $API_Q search 'write' --api 'write_*' --model simd --k 5
python3 $API_Q lookup wq.simd.write_nbi --read
```

## 结果读法

- `declaration` 是完整签名，模板参数也在里面；同名方法有多个重载时必须读声明区分。
- `params` 只来自 Doxygen `@param`，方向与语义是作者承诺，不是从签名猜的。
- `paired_api` 给出必须配套调用的接口（如 `set_wqe_buff` 之于 SIMD 写）。
- `rule_ref` 指向常驻规则文档，说明该 profile 的通用约束。

## 常见误区

- 只按方法名查会挂错重载：`write_nbi` 在 SIMD/SIMT 下各有多个形态，务必用 `override_id` 或完整签名确认。
- `do_commit=false` 只是暂存，必须 `ring_doorbell` 才发布；`drain` 只等已发布的 CQE。
- SIMD 普通写前必须 `set_wqe_buff` 绑定暂存区，且要与 `asccomm_peer` 用同一通道和 `channel_idx`。
