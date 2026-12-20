# 复位诊断信息的接口

本文写 `CollectDbgInfo` 的 DDI 契约、`pExtension`、缓冲与内容、日志行、计数器与相关开关。

## 1. DDI 契约

`DxgkDdiCollectDbgInfo(hAdapter, pCollectDbgInfo)`，参数结构是 `DXGKARG_COLLECTDBGINFO`。[SDK: d3dkmddi.h:5846-5855]

| 条件 | 行为 | 返回 |
|---|---|---|
| `hAdapter` 为空 | 不计数，直接返回 | `STATUS_INVALID_PARAMETER` |
| `pCollectDbgInfo` 为空 | 已计数，返回 | `STATUS_INVALID_PARAMETER` |
| IRQL 高于 PASSIVE | 填 `pExtension`，记一行 `I`，不拷日志 | `STATUS_SUCCESS` |
| `pBuffer` 为空或 `BufferSize` 为 0 | 只填 `pExtension` | `STATUS_SUCCESS` |
| 暂存区为空 | 只填 `pExtension`，不记日志 | `STATUS_SUCCESS` |
| 忙标志已被占用 | 只填 `pExtension`，记一行 `I` | `STATUS_SUCCESS` |
| 以上都不成立 | 拷环尾 `min(BufferSize, 16 KiB)` 字节 | `STATUS_SUCCESS` |

- 本 DDI 不解析 `Reason`，只把它打进日志。
- 板上见过的 `Reason`：`0x141`（`VIDEO_ENGINE_TIMEOUT_DETECTED`）与 `0x117`（`VIDEO_TDR_TIMEOUT_DETECTED`）。`[推断]`
- 第二版入口 `RkgDxgkCollectDbgInfo2` 用 `DXGKARG_COLLECTDBGINFO2`；参数为空同样回 `STATUS_INVALID_PARAMETER`，其余条件与第一版共用本体。

## 2. `pExtension`

| 字段 | 驱动填什么 |
|---|---|
| `BucketingKey` | `Eng->LastResetReason`；没有引擎时 0 |
| `CurrentDmaBufferOffset` | 恒 0 |

- 两个字段在任何 IRQL 都写。`pExtension` 为空时跳过。
- `BucketingKey` 的取值见[故障检测的 reference.md](../fault-detection/reference.md#2.%20复位原因码)。它可能在本次 TDR 的原因确定之前就取走，见 [design.md](design.md#4.%20分桶键与复位原因)。

## 3. 缓冲与内容

| 项 | 值 |
|---|---|
| 最大拷贝长度 | 16 KiB |
| 实际长度 | `min(BufferSize, 16 KiB)`，环里内容不足时更短 |
| 在 `pBuffer` 里的位置 | 从偏移 0 开始，连续 |
| 内容格式 | 日志环原始行 `[秒.微秒] L 消息\n` |
| 环容量 | 2 MB |

- `pBuffer` 的其余部分不由驱动写。系统缓冲 16 MiB 时，前 16 KiB 是日志，其余保持原样。
- 快照不按事件切段，也不带复位原因头；原因在 `BucketingKey` 和日志行里。

## 4. 日志行

| 级别 | 文本 | 含义 |
|---|---|---|
| `I` | `ddi: CollectDbgInfo reason 0x%x buffer %llu bytes -> 0x%08x` | 每次调用的入参与返回 |
| `I` | `ddi: CollectDbgInfo at irql %u: log not copied (paged pBuffer)` | IRQL 高于 PASSIVE，只填了扩展 |
| `I` | `ddi: CollectDbgInfo re-entered: staging buffer busy, log not copied` | 暂存区忙，跳过拷贝 |
| `W` | `start device: cannot allocate the 16 KiB CollectDbgInfo staging buffer: log copy disabled` | 暂存区分配失败 |
| `W` | `ddi: CollectDbgInfo -> 0x%08x` | 本体返回失败时由包装层记 |
| `I` | `ddi: CollectDbgInfo2 TDR payload: OS reported %u pending suspend request(s), %u ready interactive hw queue(s), node %u engine %u, completed fence %llu, submitted fence %llu; hContext left NULL (hardware scheduling)` | 第二版读到引擎超时载荷 |
| `W` | `ddi: CollectDbgInfo2 TDR payload: size %u < %u, not read (TdrType %u)` | 载荷长度不足，按第一版处理 |

- 高 IRQL 的那行 `I` 本身在 IRQL 高于 DISPATCH 时会被 `GpuLog` 丢弃。

## 5. 相关开关

| 项 | 内容 |
|---|---|
| 本 DDI 的注册表开关 | 无 |
| `Parameters\LiveLog` | 只控制日志文件是否打开，不影响环内容与快照；见[内核日志](../../diagnostics/kernel-log/README.md) |
| 持久状态键的 `SavedLog` | 设备拆除或关机时写的环尾 16 KiB，与本 DDI 无关；`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState` 返回的子键，不在 `Parameters` 里；见[内核日志](../../diagnostics/kernel-log/README.md) |

## 6. 计数器

| 项 | 位置 | 读法 |
|---|---|---|
| `CollectDbgInfo` 调用次数（两版入口同一个计数） | `GPU_DEVICE.Diag.Ddi[RKG_DDI_COLLECTDBGINFO]` | StopDevice 开头的 `I diag: stop device: ddi counts: …` 行 |
| `reset_count`、`last_reset_reason` | `rkgpu_device_info` | `gpudiag engine info` |

- DDI 计数在 StopDevice 时只打非零项。板上一次 StopDevice 的计数行显示 `CollectDbgInfo=2`，与更早那次 TDR 的两次调用一致。

## 术语

见 [README.md](README.md#术语)。
