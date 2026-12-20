---
id: DSP-CLR
title: 颜色与 Gamma
paths: []
---
# 颜色与 Gamma

颜色通路从系统送来的 Gamma 斜坡开始，经过每个视频端口的 1024 项查找表，再按显示器的 EDID 决定量化范围与输出位深。四个小模块共用同一份显示上下文：Gamma 窗口与装表状态由 Gamma 查找表维护，斜坡接口把系统数据换算成表项，量化范围决定写表时是否压缩，输出位深决定线路是 8 位还是 10 位并控制抖动位。

## 职责

- Gamma 查找表（`DSP-CLR-LUT`）：窗口来源、装表、关表、重装时机与诊断。
- Gamma 斜坡接口（`DSP-CLR-RAMP`）：用户态 DXGI 能力、斜坡换算、`SetTargetGamma` 的按目标处置。
- 量化范围与 AVI 颜色字段（`DSP-CLR-QUANT`）：EDID 视频能力块、AVI 的 Q 位、有限范围时压缩查找表。
- 输出位深与抖动（`DSP-CLR-DEEP`）：按显示器能力与模式定 8 位或 10 位，8 位线路的预降位抖动在设模式时按线路格式写。

## 边界

- 显示器的连接状态、EDID 读取与解析归 [显示器管理](../monitors/README.md)（`DSP-MON`）。本模块只读解析结果。
- 视频端口的图层、CSC 模式与 `DSP_CTRL` 的其它位归 [视频端口与图层](../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）。
- 多平面叠加的每平面颜色处理归 [多平面叠加](../mpo/README.md)（`DSP-MPO`）。
- HDR 的线路格式、色彩变换矩阵与 HDR10 信令归 [线路格式与 HDR](../hdr/README.md)（`DSP-HDR`）。
- D3D 侧的颜色格式与转换归 [D3D 用户态驱动](../../d3d-umd/README.md)（`D3D`）。

## 未实现的颜色接口

- 三个颜色 DDI 在系统里都可以不实现。本驱动挂接 `SetTargetGamma`（显示 DDI 段第 20 项）与 `SetTargetContentType`（缺省挂，按目标记录写 AVI 的 ITC 与 CN 字段；只有图形与视频两档能收到，其余按图形），`SetTargetAnalogCopyProtection` 没有挂接，由 dxgkrnl 的缺省桩返回 `0xC00000BB`，见 [哪些 DDI 可以不实现](../../external/dxgkrnl/other.md#哪些%20DDI%20可以不实现)。
- `QueryAdapterInfo` 的类型 31 `QUERYTARGETGAMMACAPS` 没有处理，返回 `STATUS_NOT_SUPPORTED`。
- 不挂接 `SetTargetGamma` 时，VidPn 提交路径传入空斜坡并直接返回成功；显式请求才把失败原样返回，见 [vidpn-modes.md](../../external/dxgkrnl/vidpn-modes.md#提交路径对待目标%20DDI%20的方式)。
- VidPn 路径的颜色基准只接受 `D3DKMDT_CB_SCRGB` 与未初始化，Gamma 斜坡类型接受 0～3；字段核对在 `RkgDispCalcPathFieldCheck`（`driver/dispout_calc.c`）。

## 颜色通路的共用硬件事实

- 每个视频端口有一组 BCSH 寄存器：`0xC60`、`0xC64`、`0xC68`、`0xC6C`，VP1 加 `0x100`；`BCSH_COLOR` 的 bit31 是 `BCSH_EN`。开发板实测：写 BCSH 恒等值时像素被置黑，因此驱动不写这组寄存器。
- 图层控制寄存器的 `RGB2YUV_EN`（bit1）与 `CSC_MODE`（`[3:2]`）归 [视频端口与图层](../hdmi/vp-layers/README.md)。
- VP 有 3D LUT 寄存器 `3d_lut_ctrl`（`0xD10`）与 `3d_lut_mst`（`0xD20`），公共寄存器 `lut_port_sel` 在 `0x058`。3D LUT 的使用归 [线路格式与 HDR](../hdr/README.md) 的占位文档。
- ACPI 把 VOP2 的 gamma-lut 声明为 `0xFDD95000`/`0x1000` 的资源窗，细节见 [Gamma 查找表](gamma-lut/reference.md)。
- `DSP_CTRL` 的位定义见 [显示控制器 VOP2 与 HDMI](../../external/vop2-hdmi/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [Gamma 查找表](gamma-lut/README.md)（`DSP-CLR-LUT`）：每个视频端口一张 1024 项 10 位查找表：装表、开关表、不关表换表；换模式、显示器电源与停止设备后重装。
- [Gamma 斜坡接口](gamma-ramp/README.md)（`DSP-CLR-RAMP`）：SetTargetGamma 与颜色变换能力；两种斜坡换成 1024 项表；复制模式；用户态的 DXGI Gamma 能力。
- [量化范围与 AVI 颜色字段](quant-range/README.md)（`DSP-CLR-QUANT`）：按 EDID 视频能力块写 AVI 的量化范围位；不能选范围的显示器在 CE 格式下输出有限范围。
- [输出位深与抖动](deep-color/README.md)（`DSP-CLR-DEEP`）：按显示器与模式定 8 位或 10 位输出；开关 DeepColor 缺省 1（10 位输出打开），写 0 时两个口都按 8 位；点亮时就按显示器能力定位深，开机、重启设备与显示器打开都直接 10 位。
<!-- docs-tree:end -->
