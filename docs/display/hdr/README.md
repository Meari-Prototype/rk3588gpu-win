---
id: DSP-HDR
title: 线路格式与 HDR
paths: []
---
# 线路格式与 HDR

本目录描述 HDMI 输出从 10 位主表面到 HDR 信令的线路格式与色彩处理。五个小模块按一条链路配合：

1. 10 位主表面扫描（`DSP-HDR-RGB10`）：提交与翻页接受 10 位 RGB 主表面。
2. 色彩变换矩阵（`DSP-HDR-CTM`）：把 3×4 与第 2 版色彩矩阵合成进 3D 查找表近似，再接 1D 表。
3. YCbCr 线路格式（`DSP-HDR-WIRE`）：视频端口输出 YCbCr，目标模式报告各编码的位深，AVI 写编码字段。
4. HDR10 信令（`DSP-HDR-HDR10`）：发 HDR 静态元数据信息帧，线路色彩空间用 BT.2020 与 ST2084。
5. 自动颜色管理（`DSP-HDR-ACM`）：Windows 11 的自动颜色管理。系统只接受 16 位整数或 FP16 主表面，本硬件不能扫描；结论与依据见[自动颜色管理](auto-color/README.md)。

共用数据是线路格式、输出色彩空间与显示器的 EDID 能力。配合顺序：HDR10 信令使用 YCbCr 线路格式，自动颜色管理使用色彩变换矩阵。边界：Gamma 查找表、斜坡与输出位深归 [颜色与 Gamma](../color/README.md)（`DSP-CLR`）；HDMI 控制器与 PHY 的寄存器归 [HDMI 输出通路](../hdmi/README.md)（`DSP-HDMI`）；EDID 读取与 HDR/YCbCr 能力位归 [显示器管理](../monitors/README.md)（`DSP-MON`）。

前四个小模块已实现，开关都缺省打开：

- HDR10 输出由开关 `HdrCaps` 控制，缺省为 1，注册表写 0 关闭。它另有三个前提，任一个不成立时系统不能打开 HDR：
  - 时序提交新接口挂着（开关 `SetTimings`，缺省 1）。系统只经 `DxgkDdiSetTimingsFromVidPn` 下发 HDR 的输出色彩空间；`SetTimings` 写 0 时驱动把 `HdrCaps` 按 0 处理，并在启动日志里写出原因。
  - 桌面按 AFBC 扫描（D3D 用户态驱动的 AFBC 主表面，缺省打开）。10 位桌面只能由 Cluster 窗口按 AFBC 扫描；内核驱动读不到用户态的关闭开关，关闭 AFBC 时要同时把 `HdrCaps` 写为 0。
  - 显示器的 EDID 有 HDR 静态元数据块。没有这个块的显示器不报 HDR 能力，系统不显示 HDR 开关。
- 色彩变换矩阵由开关 `ColorTransform` 控制，缺省为 1。
- 10 位输出（`DSP-CLR-DEEP`，开关 `DeepColor`，缺省为 1）只改变线路位深，不改变 RGB 编码与色彩空间。`DeepColor` 写 0 时 HDR 输出保持 8 位线路，10 位扫描经抖动降到 8 位。

自动颜色管理本硬件做不到，依据见[自动颜色管理](auto-color/design.md)。

## 下级模块

<!-- docs-tree:begin -->
- [YCbCr 线路格式](wire-format/README.md)（`DSP-HDR-WIRE`）：目标模式报各编码的位深；视频端口输出 YCbCr 4:4:4、4:2:2 与 4:2:0；AVI 的编码字段；EDID 里只支持 4:2:0 的模式也报出。
- [色彩变换矩阵](color-transform/README.md)（`DSP-HDR-CTM`）：3×4 与第 2 版色彩矩阵合成进 3D 查找表近似，再接 1D 表；精度受格点限制。
- [HDR10 信令](hdr10-signaling/README.md)（`DSP-HDR-HDR10`）：HDR 静态元数据信息帧、BT.2020 与 ST2084 线路色彩空间、链路能力。
- [10 位主表面扫描](argb10-scanout/README.md)（`DSP-HDR-RGB10`）：提交与翻页接受 10 位 RGB 主表面，只在 Cluster 窗口加 AFBC 上扫。
- [自动颜色管理](auto-color/README.md)（`DSP-HDR-ACM`）：Windows 11 的自动颜色管理。本硬件做不到：系统只接受 16 位整数或 16 位浮点的主表面，VOP2 的扫描格式只有 8 位与 10 位。
- [HDR10+ 与 Dolby Vision](dynamic-hdr/README.md)（`DSP-HDR-DYN`）：动态 HDR 元数据格式要付费授权。
<!-- docs-tree:end -->
