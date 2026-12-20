# 自动颜色管理的设计

本文件给出自动颜色管理（ACM）在本项目上的结论：做不到，以及缺的是哪几条条件、能做的替代是什么。平台的判定链与接口见 [platform.md](platform.md)。

- 文档号：`DSP-HDR-ACM`。

## 结论

本硬件做不到 ACM。判据分两条，前一条是硬件的，后一条是系统的策略：

| 条件 | 系统要求 | 本硬件 | 能否补 |
|---|---|---|---|
| 主表面的像素格式 | 广色域与 ACM 只接受 16 位整数（`D3DDDIFMT_A16B16G16R16`，36）与 FP16（`D3DDDIFMT_A16B16G16R16F`，113）；10 位整数被归入"高色深 SDR" | VOP2 的扫描格式只有 8 位与 10 位 RGB 与 YUV，没有 FP16 与 16 位整数；本驱动 `HdrFP16ScanoutSupport` 恒 0 | 不能。扫描格式由硬件定，驱动只能拒绝 |
| 监视器与策略 | 监视器要带"Microsoft 批准的 ACM 支持"（`MonitorColorState` 里的 ACM 认定字节），另要 `ColorTransformCaps` 位 3（`0x8`）与 `MonitorLinkInfo.Capabilities` 位 1 | 驱动能置后两位，前一位由监视器组件给出 | 位 3 能补；前一位在外部 HDMI 显示器上不由驱动决定 |

- 前半条的依据链：`SourcePixelFormatSupportsWCG` 只比较 36 与 113 两个格式号；`SourcePixelFormatSupportsSDRHighBpp` 只比较 31 与 35；系统给 `G22_P709_WCG` 配的主表面像素格式是 `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的 3（`DetermineHdrPixelFormatFromColorSpace`）；官方文档写明高级颜色打开时 DWM 用 FP16 合成 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]，官方博客写明 ACM 打开后 DWM 的合成改用 FP16 [网页: https://devblogs.microsoft.com/directx/auto-color-management/]。四类依据的对应关系见 [platform.md](platform.md#主表面像素格式与线路)。
- "像素格式 3 就是 FP16"这一步是推断：该枚举不在公开头文件里，反汇编只给出取值与分支，因此写作 [推断]。它决定的只是"必须 16 位"还是"可以 10 位"，两种情形下 VOP2 都只能扫 10 位，结论不变。

## 为什么不报广色域能力

能报的两位与不能报的一位分开看：

- `ColorTransformCaps` 位 3（`0x8`）可以随 `ColorTransform` = 1 一起报。它只表示"扫描广色域数据时能做 3×4 变换"，报它不会让系统换主表面格式。
- `MonitorLinkInfo.Capabilities` 位 1（`WideColorSpace`）在 `HdrCaps` 为 1（缺省）时按 EDID 报，这一位是 ACM 开关可选的前提之一。只有这一位成立时系统不进入 ACM：还缺下一条说的 `ColorTransformCaps` 位 3。三条门槛都成立时，系统在用户打开 ACM 后会把主表面换成 16 位格式，驱动的提交与翻页路径只能拒绝，用户看到的是黑屏或立刻回退。
- 因此不为了"让开关出现"去补 `ColorTransformCaps` 位 3：三条门槛同时成立才会真正进入 ACM，而进入之后的第一帧就落在不可扫描的格式上。现状（位 3 为 0）让 `wideColorSupported` 保持 0，系统不会把用户引到一条走不通的路上。
- 这与"HDR 用 10 位整数主表面"不矛盾：HDR 那条路是 `HdrARGB10ScanoutSupport` 声明之后系统按 10 位整数组织内容（[高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md#类型-16-的扩展位)），ACM 没有对应的"改用 10 位整数"声明，`SourcePixelFormatSupportsWCG` 的格式集合里也没有 10 位。

## 能做的替代

| 做法 | 得到什么 | 与本设计的关系 |
|---|---|---|
| 10 位 SDR 输出（`DeepColor` 开关，[输出位深与抖动](../../color/deep-color/README.md)） | 8 位色带减少，线路 10 位 | 系统视角仍是 SDR 高色深（`SourcePixelFormatSupportsSDRHighBpp`），不是 ACM |
| 3×4 色彩变换矩阵（`ColorTransform` 开关，[色彩变换矩阵](../color-transform/README.md)） | 系统或诊断入口送来的矩阵进 VOP2 的 3D 表，1D 表接 Gamma 查找表 | 与 ACM 用同一个矩阵接口，但不改主表面格式、不改线路色彩空间 |
| HDR10 信令（`HdrCaps` 开关，缺省打开，[HDR10 信令](../hdr10-signaling/README.md)） | 线路 10 位、BT.2020 与 ST2084、静态元数据 | 与 ACM 共用类型 9/15 的能力判定，走 10 位整数主表面这一支 |

- 若将来换一块能扫描 FP16 或 16 位整数主表面的显示控制器，要补的改动是：`ColorTransformCaps` 加位 3（与位 4 `HighColor`，按需）、`HdrFP16ScanoutSupport` 报 1、提交与翻页接受 36 或 113 格式的分配、`DxgkDdiSetTargetAdjustedColorimetry`（第二版）接收 SDR 白点。这四处都不属于色彩变换矩阵的工作范围。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 结论写"做不到"，不实现能力位与 DDI | 唯一缺的条件在硬件里，补能力位只会让系统把主表面换成扫不了的格式 | 补 `ColorTransformCaps` 位 3 与 `SetTargetAdjustedColorimetry`，让开关出现 | [platform.md](platform.md#本驱动的现状对照) |
| 不为 ACM 单独做一个"检测到 FP16 就拒绝"的开关 | 现状已经拒绝了：提交与翻页的格式核对只认 8 位与 10 位，日志写出对象与取值 | 新开关把 ACM 的失败藏起来 | `driver/dispout_calc.c` 的格式核对、`driver/dispout_vidpn.c` 的路径核对 |
| 类型 4 与类型 5 都按 3×4 处理 | `_GetMostCapableColorSpaceTransform` 不会返回类型 5，系统把第 2 版转成 3×4 再送 | 实现第 2 版三段 | [platform.md](platform.md#打开之后系统调的-ddi) |

## 开发板要取的读数

结论为"做不到"，上板时只采一次读数核对本文的判定，不改开关：

1. `advcolor.ps1` 对两个目标各读一次类型 15：记 `wideColorSupported`、`wideColorUserEnabled`、`activeColorMode`。判据：预期 `wideColorSupported` 为 0、`activeColorMode` 为 0。
2. `advcolor.ps1 -Wcg on -Target 1`：记 `DisplayConfigSetDeviceInfo` 的返回码。判据：能力为 0 时返回失败，`SET_WCG_STATE` 不生效。
3. 注册表读数：`HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 下有无 `EnableAcmSupportDeveloperPreview`；目标监视器的设备键下有无 `AutoColorManagementSupported`、`MicrosoftApprovedAcmSupport` 一类的值。判据：只为确认第 2 条门槛，不修改。
4. ETW：用 `tools\board\etw-capture.ps1 -SkipUmd` 抓 `Microsoft-Windows-DxgKrnl`，关键字取 `0x400`；判据：没有 `EventEnterDdiSetTargetAdjustedColorimetry` 与 `EventExitDdiSetTargetAdjustedColorimetry` 两个事件（`DxgkDdiSetTargetAdjustedColorimetry` 的进出），也没有颜色管线相关的失败事件。
5. `gpudiag disp`：记两个口的线路格式与位深。判据：仍是 8 位 RGB，与第 1 步的 `bitsPerColorChannel` 一致。

## 待核实

- 若能取得 `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的内部枚举，确认 3 是否为 FP16，可把结论里"像素格式"这一条从 [推断] 改为直接依据。
- 监视器组件在 Pixio 上的 `MicrosoftApprovedAcmSupport` 取值：它决定第 2 条门槛，也决定补了能力位之后开关是否真的出现。
