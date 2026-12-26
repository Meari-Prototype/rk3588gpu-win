# 受保护会话与硬件保护分配的参考

本文件写能力位表与拒绝日志行。职责与边界见 [README.md](README.md)。

## 能力位

物理适配器能力与段描述里 VPR 相关的位全 0。取值不改，注释写明原因；问答流程归 [适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md)。

| 字段 | 所在 | 值 | 为什么是 0 | 依据 |
|---|---|---|---|---|
| `VPRPagingContextRequired` | `DXGK_PHYSICALADAPTERFLAGS` | 0 | 没有视频保护区，不要求系统单独建保护区分页上下文 | `[SDK: shared/d3dkmddi.h:2178]` |
| `AllowHardwareProtectedNoVpr` | 同上 | 0 | 没有硬件 DRM，不允许没有保护区的硬件保护分配 | `[SDK: shared/d3dkmddi.h:2180]` |
| `VPRPagingNode` | `DXGK_PHYSICALADAPTERCAPS` | 0 | 没有视频保护区，没有 VPR 分页节点 | `[SDK: shared/d3dkmddi.h:2212]` |
| `VprSupported`、`VprPreservedDuringStandby`、`EncryptedPagingSupported` | 段描述 `DXGK_SEGMENTDESCRIPTOR4` 的标志 | 0 | 段不支持保护区、保护区不保持待机、分页不加密 | `[SDK: shared/d3dkmddi.h:2583-2585]` |
| `VprRangeStartOffset`、`VprRangeSize`、`VprAlignment`、`NumVprSupported`、`VprReserveSize` | 段描述的 VPR 范围五个字段 | 0 | 段内不划保护区 | `[SDK: shared/d3dkmddi.h:2741-2745]` |

- 两个查询都先 `RtlZeroMemory` 再填非零项，VPR 相关字段随零值交出（`RkgQaiPhysicalAdapterCaps`、`RkgQaiQuerySegment4`，`driver/qai.c`）。
- 分配标志 `CreateInVpr` 与 `HardwareProtected` 是驱动交给显存管理器的输出标志，本驱动从不置位；内核收不到“带硬件保护建分配”这类请求 `[SDK: shared/d3dkmddi.h:3815、:3829]`。

## 拒绝日志行

| 行（原文） | 级别 | 含义 |
|---|---|---|
| `ddi: create context on device %p: flags 0x%x ask for a system protected context -> STATUS_NOT_SUPPORTED: no video protected region (VPRPagingContextRequired = 0)` | `W` | 建上下文带着受保护系统上下文标志。`device` 后是驱动设备上下文指针，`flags` 后是整个标志字的取值。系统只在驱动要求保护区分页上下文时才送这个标志，本驱动不要求，正常不会出现；出现时同一原因只记第一次，之后只计数 |

拒绝发生在 `RkgDxgkCreateContext`（`driver/ddi_ctx.c`）开头、判 `Flags.SystemContext` 之前，返回 `STATUS_NOT_SUPPORTED`；返回码不变动其它路径。
