---
id: DSP-TOP
title: 显示骨架与拓扑
paths: []
---
# 显示骨架与拓扑

本组模块把系统（dxgkrnl 与 dwm）的显示请求翻译成 VOP2 的动作。启动时建立显示上下文，报告显示源与子设备数，挂接显示 DDI，并接管第一个口。系统随后查询子设备、提交拓扑、枚举模式；本组模块校验拓扑、给出模式集与推荐拓扑，再按选中的模式点亮第二个口或换模式。屏幕旋转只报告能力，内容由 dwm 转好；时序提交走模式设置的校验与换模式，每个目标按自己的路径处理，复制与扩展在这一层没有区别。

共用数据是 `RKG_DISP` 显示上下文：`PortMask` 决定报告几个源与子设备，`Src[].Mode` 与 `Tgt[].Mode` 记提交的模式，`Port0Modes` 与 `Port1Modes` 存两个口的完整时序，`Src[].TargetMask` 与 `Tgt[].Feed` 记每条路径的目标与每个目标的源。

边界：本组模块决定报告哪些源、子设备与模式，以及把选中的模式写到硬件。扫描地址的写入归[翻页](../scanout/flip/README.md)与[第一个口接管](../scanout/port0-takeover/README.md)；HDMI 控制器与 PHY 的寄存器序列归[视频端口与图层](../hdmi/vp-layers/README.md)、[HDMI PHY 与锁相环](../hdmi/phy-pll/README.md)与 [HDMI 控制器](../hdmi/controller/README.md)；EDID 的读取与解析归[EDID 读取与解析](../monitors/edid/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [显示源与 DDI 挂接](sources-ddi/README.md)（`DSP-TOP-SRC`）：报告显示源和子设备，挂接显示 DDI，由注册表开关启用。
- [子设备与连接状态](child-devices/README.md)（`DSP-TOP-CHILD`）：回答子设备关系、连接状态和显示器描述。
- [VidPn 与模式枚举](vidpn/README.md)（`DSP-TOP-VIDPN`）：两个显示源的拓扑校验、模式枚举和推荐；第二个口每条模式按自己的时序与刷新率报，提交时按宽高与刷新率选。
- [模式设置](mode-set/README.md)（`DSP-TOP-MODE`）：CommitVidPn 按所选模式设置硬件；设不上时退回原模式、向系统返回失败，并让系统重新套用保存的配置。
- [屏幕旋转](rotation/README.md)（`DSP-TOP-ROT`）：支持横屏和竖屏的显示路径。
- [时序提交新接口](set-timings/README.md)（`DSP-TOP-STIM`）：实现 SetTimingsFromVidPn，复用 CommitVidPn 的校验与换模式；接收线路格式与输出色彩空间；SetTargetContentType 写 AVI 内容类型。
- [显示引擎复位](display-reset/README.md)（`DSP-TOP-RST`）：WDDM 3.2 的 ResetDisplayEngine：只复位 VOP2 与输出链，GPU 不复位。
- [显示控制器电源组件](display-power/README.md)（`DSP-TOP-PWR`）：所有输出关闭时 VOP2、窗口电源域与 HDMI PHY 断电，作为电源组件报告给系统。
- [隔行输出](interlace/README.md)（`DSP-TOP-ILACE`）：VOP2 的隔行时序（如 1080i）；EDID 不再滤掉隔行时序。
- [立体 3D](stereo/README.md)（`DSP-TOP-S3D`）：WDDM 1.2 可选的立体主表面与 HDMI 1.4 帧封装时序。
<!-- docs-tree:end -->
