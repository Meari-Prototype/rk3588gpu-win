---
id: DSP-PROT-PSESS
title: 受保护会话与硬件保护分配
paths:
  - driver/qai.c
  - driver/ddi_ctx.c
---
# 受保护会话与硬件保护分配

系统判断一块 GPU 能否承载受保护内容，查询三处：物理适配器的能力位、受保护会话 DDI、受保护系统上下文。本模块的回答都是“没有”：能力位保持 0 并写明原因，受保护会话 DDI 不挂接，受保护系统上下文写明原因后拒绝。答案随 OPM 第 1 版的查询写进能力汇总行，见 [OPM 如实回答](../opm/README.md)（`DSP-PROT-OPM`）。

## 回答的三处

- 能力位保持 0：没有视频保护区（VPR）与硬件 DRM，也就没有保护区分页上下文、没有硬件保护分配可放。逐位的取值与依据见 [reference.md](reference.md) 的能力位表；问答接口归 [适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md)。
- 受保护会话 DDI 不挂接：`DxgkDdiCreateProtectedSession`、`DxgkDdiDestroyProtectedSession` 与 `DxgkDdiSetVideoProtectedRegion` 不在 `DriverEntry` 的初始化表里 `[SDK: km/dispmprt.h:2887、:2943-2944]`。应用调用 `D3DKMTCreateProtectedSession` 时由 dxgkrnl 直接返回失败，到不了本驱动 `[推断]`；得到什么错误码由开发板探针核对。
- 受保护系统上下文拒绝：建上下文带着 `Flags.SystemProtectedContext`（改写视频保护区用的上下文）时返回 `STATUS_NOT_SUPPORTED`，日志写设备、标志值与原因，同一原因只记第一次，之后只计数。判定在 `RkgDxgkCreateContext`（`driver/ddi_ctx.c`）开头、判 `Flags.SystemContext` 之前。

## 硬件保护是驱动的输出标志，内核收不到这类请求

建分配标志 `CreateInVpr` 与 `HardwareProtected` 由驱动填给显存管理器，不是系统送进来的要求 `[SDK: shared/d3dkmddi.h:3815、:3829]`。内核里没有“收到硬件保护分配再拒绝”的入口；本驱动从不置这两位（`driver/alloc.c` 的建分配路径）。带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 的资源由运行时按用户态驱动报告的能力拒绝，归 [用户态内容保护能力](../umd-caps/README.md)（`DSP-PROT-UCAPS`）`[推断]`。

## 边界

- OPM 接口查询与能力汇总行归 [OPM 如实回答](../opm/README.md)（`DSP-PROT-OPM`）。
- 视频保护区要安全内存与硬件 DRM 才有意义，那些前提归 [安全内存与 GPU 保护模式](../secure-memory/README.md)（`DSP-PROT-SECM`）与 [HDCP 加密](../hdcp-encryption/README.md)（`DSP-PROT-HDCP`）。
- 应用侧看到的结果（会话能否建立、资源能否建立）由开发板探针核对，不归内核。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/qai.c` | `RkgQaiPhysicalAdapterCaps` 与 `RkgQaiQuerySegment4`：能力位与段描述的 VPR 字段保持 0，注释写原因 |
| `driver/ddi_ctx.c` | `RkgDxgkCreateContext` 开头的受保护系统上下文拒绝 |
| [reference.md](reference.md) | 能力位表与拒绝日志行 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

能力位与拒绝日志不依赖其他模块；应用侧得到的结果由开发板探针核对，见 [testing.md](testing.md)。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [reference.md](reference.md) | 能力位表与拒绝日志行 |
| [testing.md](testing.md) | `kmtprobe protsess` 的命令、输出、判读与验证记录 |
