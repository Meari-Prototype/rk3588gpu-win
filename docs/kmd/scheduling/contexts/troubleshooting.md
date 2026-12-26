# 上下文与任务组的排障

本文件按日志和返回码列出常见问题。组的绑槽条件与状态见[设计](design.md)，日志全集见[接口](reference.md#日志)。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `ddi: create context ... private data ... (need 104 = RKG_CTX_PRIV)`，CreateContext 返回 `0xC000000D` | D3D 用户态驱动没给私有数据，或给的是旧版本结构 | 看同一行的 `private N bytes`；确认用户态驱动与本驱动共用同一份 `rk3588gpu_wddm.h` | 换匹配的用户态驱动；不要放宽校验 |
| `QueueCount 0 (1..8) -> STATUS_INVALID_PARAMETER` | 用户态驱动没填队列数 | 看 `RKG_CTX_PRIV.QueueCount`；日志行带实际值 | 修用户态驱动；驱动的下限是 1 |
| `64 WDDM groups already exist ... -> STATUS_DEVICE_BUSY` | 有上下文或设备没关，组计数泄漏；或确实超过 64 个 | 看 `sched counts` 的 `ctx A/B`；A 比 B 大很多说明销毁没跟上 | 找未关闭的设备和上下文；确认 `DestroyContext` 有对应日志 |
| `process ... has no ... reservation / KMD leaf tables ... -> STATUS_INSUFFICIENT_RESOURCES` | 创建进程时预留区没建起来，或进程已被销毁 | 看 `pg` 的 `CreateProcess` 与 `resv` 日志；上下文创建要求 `LeafCount == 128` | 先修进程创建；这种进程建不了 GPU 上下文 |
| `sched: wddm group N has work but cannot bind yet: reservation NOT linked ... root 0` | 预留区上级表项未链接，或根表未记录 | 查 `pg set_root`、`pg resv relink l2` 和进程是否已 `DestroyProcess` | 作业留在待发表 `Pending`，不报错；条件恢复后下一轮自动绑槽。持续不恢复时按地址空间问题查 |
| `sched: wddm group N bind deferred 0x80000011` | 没有空 CSG 槽或 AS 时是 `0x80000011`；根表未记录时是 `0xC00000A3`。引擎未就绪返回 `0xC0000184`，日志是 `bind/start failed` | 看 `bind_as_full`、`suspend`、`rotate`、`evict_for_as` 计数；根表未记录时查 `pg set_root` 与 `lvl-3 UPDATE` | 等换出、轮转或根表就绪；上下文过多时减少并发 |
| `sched: wddm group N bind/start failed ... : kept in slot until reset` | START / RESUME 没收到 ack，已排复位 | 看后续 `tdr:` 和 `reset:` 日志 | 等 TDR；不要在此时强拆组 |
| `sched: CSG N terminate request timed out (group M), kept in slot until reset` | 固件无响应，TERMINATE 没 ack | 看 `sched: pre-reset` 与复位日志 | 等复位收槽；提前释放会让固件访问已释放的接口页 |
| `ddi: destroy device ... (N context(s) still open)`，N 非 0 | 上下文销毁与设备销毁竞争，计数没有归零 | 查 `destroy device … context … still open` 与 `ddi: destroy … context` 行的先后 | 四种上下文都挂 `CtxList`，正常顺序下 N 应为 0；反复非 0 时收集完整日志上报 |
| 蓝屏 `0x3B`，栈在 `dxgmms2!AddDmaBufferToPool` | 普通上下文的 `DmaBufferSegmentSet` 为 0，VA 上下文建 DMA 池时取得空分配 | 查 `ddi: context ... ContextInfo ... segset 0x0` | 段集合应为 `0x1`；换用段集合为 `0x1` 的驱动包 |
| `submit: fence N on wddm group M: group cannot take work any more (state 3 ...)` | TDR 置 `DEAD`；引擎停止置 `TERMINATED`（日志里是 state 2） | 看之前的 `pre-reset group` 或 `engine stop` 行 | 程序销毁并重建上下文或设备；这是设备丢失后的预期行为 |
| `ddi: null context ... rejected` | 空上下文收到非 0 节点，或带 `HwQueueSupported` 而硬件调度没生效 | 看日志里的 `node` 与 `flags` | 核对 dxgkrnl 调用参数与 `HwSch` 开关 |
| `prio map: ... -> HIGH` 缺失，dwm 仍按 MEDIUM 档运行 | `PriorityProcesses` 没读到，或映像名不是 `dwm.exe` | 看 `StartDevice` 的注册表参数日志和进程映像名（`driver/device.c`、`driver/ddi_ctx.c`） | 检查服务键 `Parameters\PriorityProcesses`；文件名比较不分大小写 |
