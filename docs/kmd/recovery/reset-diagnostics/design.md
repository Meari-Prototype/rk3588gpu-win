# 复位诊断信息的设计

本文写一次调用的流程、IRQL 与分页内存规则、暂存区归属、快照语义与设计选择。

## 1. 一次调用的流程

1. 校验 `hAdapter`。为空回 `STATUS_INVALID_PARAMETER`。
2. 计数本 DDI。
3. 校验参数指针。为空回 `STATUS_INVALID_PARAMETER`。
4. 填 `pExtension`：`BucketingKey` 取 `Eng->LastResetReason`，没有引擎时取 0；`CurrentDmaBufferOffset` 填 0。
5. 读当前 IRQL。高于 PASSIVE 时记一行 `I`，直接返回成功，不访问 `pBuffer`。
6. `pBuffer`、`BufferSize`、暂存区任一无效时直接返回成功。三者都有效时先抢暂存区的忙标志；被别的调用占了就记一行 `I`，返回成功，不拷。
7. 算要拷的长度与起点。
8. 在日志环自旋锁下把环尾拷进 16 KiB 暂存区，锁释放后再拷进 `pBuffer`，最后放忙标志。
9. 回 `STATUS_SUCCESS`。

- 包装层 `RkgLogCollectDbgInfo` 另外记一行 `I ddi: CollectDbgInfo reason … buffer … -> …`，再按统一的 DDI 返回路径记失败。
- 两个入口共用本体：第一版传 `pExtension`、`pBuffer`、`BufferSize`；第二版在硬件调度且 TDR 类型是引擎超时时先读系统的载荷（见第 5 节）。

### 1.1 长度与起点

- `Want = min(BufferSize, 16 KiB)`。系统给的缓冲再大，也只用 16 KiB。
- `From = (Total > Want) ? Total - Want : 0`。环里内容不足 `Want` 时从头拷，实际长度是 `Total`。
- `GpuLogRead` 返回实际拷贝的 `Copied`，它可能小于 `Want`。
- 内容从 `pBuffer` 的第一个字节开始放，`pBuffer` 的其余部分不写。
- `GpuLogRead` 还计算被覆盖掉的字节数 `Dropped`，调用者不使用它。

### 1.2 快照的内容

- 内容是日志环里的原始行，格式 `[秒.微秒] L 消息\n`。没有额外的头，也没有按复位事件切段。
- 环是 2 MB 的静态非分页数组，超过后新内容覆盖最老的。
- 因此快照最多是调用前最后 16 KiB 的日志，更早的内容只在日志文件或注册表 `SavedLog` 里。

## 2. IRQL 与分页内存

- 系统的 `pBuffer` 是分页内存，日志环的自旋锁会把 IRQL 提到 DISPATCH。锁下写分页内存会蓝屏 `0xD1`。
- 因此锁下只写非分页的暂存区，回 PASSIVE 后才写 `pBuffer`。
- IRQL 高于 PASSIVE 时整段拷贝都不做，只回扩展字段。这样调用不会访问分页内存。
- 板上实测都在 PASSIVE，见 [platform.md](platform.md#1.%20Windows%20侧的调用时机)；系统不承诺调用 IRQL。
- `pExtension` 在任何 IRQL 都写 `BucketingKey` 与 `CurrentDmaBufferOffset` 两个 `UINT` 字段。它指向的内存是否可能分页未确认。[SDK: d3dkmddi.h:5824-5834] `[推断]`

## 3. 暂存区的归属

- 暂存区是 `GPU_DEVICE.DbgInfoStage`，16 KiB，非分页，tag 为 `GPU_POOL_TAG`。
- StartDevice 在出参置零之后、回调表之前分配。分配失败只记一行 `W`，置 NULL，诊断功能降级。
- StartDevice 中途失败时由失败出口释放；StopDevice 与 RemoveDevice 也释放并置 NULL。
- 暂存区为空时 DDI 只填扩展字段、不拷日志，也不额外记日志（分配失败时已经记过）。
- 暂存区同一时刻只给一个调用用：`Eng->DbgInfoBusy` 用 `InterlockedCompareExchange` 抢，拷完 `pBuffer` 后清。抢不到就返回成功、不拷日志，记一行 `I`。
- 忙的那一次宁可少一份诊断信息，也不等待、不加锁：零级 DDI 之间不能互相阻塞。

## 4. 分桶键与复位原因

- `BucketingKey` 直接取 `Eng->LastResetReason`，没有引擎时取 0。
- `LastResetReason` 在慢复位结束、TDR 的 ⑧、`RkgTdrAbandon`、单引擎复位成功四处更新。
- 单引擎复位成功时写 9，`BucketingKey` 因此报 9；它只终止有未完成包的组，不再进整卡复位的 ⑧。没有未完成包的 `OK_NOTHING` 也写 9，但不加计数。
- TDR 的第一阶段在 `ResetFromTimeout` 之前。第一次 TDR 时它仍是上一次复位的原因；设备对象分配时清零，因此刚启动后是 0。
- 因此判断“这次为什么复位”要看日志里的 `tdr:` 与 `pre-reset (reason N)` 行，不能只看 `BucketingKey`。
- `CurrentDmaBufferOffset` 没有对应概念，恒填 0。

## 5. 第二版入口与 TDR 载荷

- 接口版本 3.2 起系统可能调 `RkgDxgkCollectDbgInfo2`，参数是 `DXGKARG_COLLECTDBGINFO2`。
- 只在引擎声明了硬件调度、`TdrType` 是 `DXGK_TDR_TYPE_ENGINE_TIMEOUT`、系统给了载荷、载荷长度不小于 `DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT` 时读载荷；其余情形与第一版相同。
- 判定在纯函数 `RkgHwqTdrPlan`：载荷里带待处理的挂起请求数与就绪的交互式硬件队列数。判定为填时，把载荷里的 `hContext` 置 NULL（判不出是哪个上下文），并把节点、引擎、两个 fence 与两个计数记进一行 `I`。
- 载荷的其余字段是系统的输入，驱动不写。
- 两个入口记同一个 DDI 计数。

## 6. 与落盘的关系

- 本 DDI 不写文件。文件写入要 PASSIVE 和文件互斥，不能在日志环自旋锁下做。
- 复位前后由调用方落盘：慢复位的开始时与结束时、TDR 的 ① 与结束、手动复位的入口。
- 设备拆除与关机路径另外把环尾写进持久状态键的 `SavedLog`（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`，不在 `Parameters` 里），见 [reference.md › 相关开关](reference.md#5.%20相关开关)。

## 7. 并发与锁

| 动作 | IRQL | 锁 |
|---|---|---|
| 填 `pExtension`、读 IRQL | 调用者 IRQL | 无 |
| 抢、放忙标志 | 调用者 IRQL | 无（`Interlocked`） |
| 读环尾进暂存区 | 锁内 DISPATCH | `log.c` 的 `mLock` |
| 写 `pBuffer` | PASSIVE | 无 |
| 计数 | 调用者 IRQL | 无（`Interlocked`） |

- `GpuLogTotal` 与 `GpuLogRead` 各拿一次 `mLock`。两次之间环可能又被写，`From` 可能略早于实际尾部。结果仍是连续的日志片段，不会越界。
- 调用期间不拿 `CtlLock`、`HwGate`、`SchedLock`，也不分配内存、不等待事件。

## 8. 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用非分页暂存区中转 | 系统的 `pBuffer` 分页，自旋锁下写它会 `0xD1` | 锁下直接写 `pBuffer` | 开发板实测 |
| 只在 PASSIVE 拷日志 | 高于 PASSIVE 不能访问分页内存 | 任何 IRQL 都拷 | 开发板实测 |
| 暂存区在 StartDevice 预分配 | DDI 可能在 TDR 中调用，不能临时分配 | 每次调用分配 | 维护者决定 |
| 上限 16 KiB | 与注册表 `SavedLog` 同量级，拷贝时间可控 | 拷整个 2 MB 环 | 代码 |
| 直接给原始日志文本 | 复用现成格式，排障工具按行读 | 自定义二进制头 | 代码 |
| `BucketingKey` 用复位原因码 | 系统按它归类，原因码已是稳定的枚举 | 传字符串或时间戳 | 代码 |
| 暂存区用忙标志防重入 | 声明按引擎 TDR 后本 DDI 可与其他零级调用同时进入；两份拷贝交错会让系统获得半新半旧的日志 | 新增一把锁、每次调用分配 | 代码 |
| 先填扩展再判 IRQL | 高 IRQL 调用也能获得 `BucketingKey` | 先判 IRQL 再填扩展 | 代码 |
| 第二版入口只为硬件调度读载荷 | 系统在引擎超时里给出挂起请求与就绪队列数，这条信息只对硬件调度有意义 | 所有 TDR 类型都读载荷 | 代码 |
