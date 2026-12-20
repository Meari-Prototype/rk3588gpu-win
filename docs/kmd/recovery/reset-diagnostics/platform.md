# 复位诊断信息的外部行为

本文写 Windows 调用本 DDI 的时机、缓冲规则与板上实测值。

## 1. Windows 侧的调用时机

调用时机、IRQL、缓冲与并发规则见 [TDR 与引擎复位 › 阶段](../../../external/dxgkrnl/tdr.md#阶段)与[期间仍会来的调用](../../../external/dxgkrnl/tdr.md#期间仍会来的调用)。本节只留本模块的观察与用法。

- 板上调用顺序是先 `CollectDbgInfo`，再 `ResetEngine`；`ResetEngine` 失败后系统再取一次诊断信息。
- 板上两次实测都在 PASSIVE。一次蓝屏曾显示 IRQL 2，该值是日志环自旋锁造成的锁内 IRQL，不是本 DDI 的入口 IRQL。
- `Reason` 是蓝屏码。板上第一次是 `0x141`，第二次是 `0x117`。
- `pExtension` 是可选结构。系统怎么使用 `BucketingKey` 未查到。`[推断]`

## 2. 缓冲大小

| 场景 | `BufferSize` |
|---|---|
| TDR 第一阶段 `0x141` | 16 MiB（`16777216`） |
| TDR 复位阶段 `0x117` | 16 MiB |
| 蓝屏那次的 TDR 调用 | `0x4000`（16 KiB） |

- 缓冲再大，驱动也只填前 16 KiB。
- 板上 16 MiB 的缓冲只用了尾部 16 KiB 的日志。

## 3. 与分页内存有关的规则

- 日志环的读取要拿自旋锁，锁内 IRQL 是 DISPATCH。
- DISPATCH 下写分页内存会触发 `0xD1`。
- 现在的实现只在 PASSIVE 写系统缓冲，锁内只写非分页暂存区。

## 4. 板上实测

| 项 | 值 |
|---|---|
| 每次 TDR 的调用次数 | 2 次（`0x141`、`0x117`） |
| 调用的 IRQL | 两次都是 PASSIVE（没有 `at irql` 行） |
| 高 IRQL 的调用 | 未观察 |
| 暂存区分配失败 | 未观察 |
| 拷贝耗时 | 未测量 |
| 高于 DISPATCH 的调用 | 未观察；那行 `I` 会被 `GpuLog` 丢弃 |
| 第二版入口与 TDR 载荷 | 未在板上观察 |
