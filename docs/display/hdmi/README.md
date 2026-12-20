---
id: DSP-HDMI
title: HDMI 输出通路
paths: []
---
# HDMI 输出通路

两个 HDMI 口各由一组模块配置：视频端口按模式计算时序并把桌面图层绑到扫描缓冲，控制器按同一个模式配帧格式与信息帧，PHY 按模式的像素时钟锁相并放出 lane。第一个口（丝印 HDMI 1，VP2、ESMART2、控制器 hdmi0 与 PHY0）由固件点亮，驱动接管后可以按目标 0 的模式表换模式；第二个口（VP1、ESMART0、hdmi1 与 PHY1）由模式设置的点亮序列点亮。字符率高于 340 MHz 时源端开扰码、TMDS 时钟走 1/40 档，并经 DDC 写显示器的 SCDC；字符率高于 600 MHz 的模式不报。复制模式让第二个口的 `hdmi1` 改由 VP2 驱动，两个口输出同一路像素。

各小模块共用的数据在显示上下文 `RKG_DISP`：每口的基址、复位位与提交值在端口描述表 `RkgDispPortHw`（`driver/dispout_regs.h`），窗口参数表是同一文件的 `RkgDispLayerWin[]`，每口的扰码状态在 `Disp->Link[]`，点亮与换模式共用一把 `Disp->Lock`。点亮顺序跨三个模块：引脚通路与 TX_ON 归控制器，PHY 锁相环之后配控制器，控制器之后、PHY lane 之前做链路设置（源端扰码与显示器 SCDC），最后清 avmute。时序、控制器与 PHY 的入口都只按调用方给的模式或像素时钟工作，模式从哪来归 VidPn 与模式枚举；EDID 的读取与解析归[显示器管理](../monitors/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [视频端口与图层](vp-layers/README.md)（`DSP-HDMI-VP`）：两路视频端口的时序、背景延迟、图层绑定和双缓冲。
- [HDMI 控制器](controller/README.md)（`DSP-HDMI-CTRL`）：配置 HDMI 控制器和 AVI 信息帧。
- [HDMI PHY 与锁相环](phy-pll/README.md)（`DSP-HDMI-PHY`）：初始化 PHY，按模式计算锁相环参数；码率到 600 MHz，340 MHz 以上通道走 1/40 时钟档。
- [HDMI 2.0 高码率](hdmi20-tmds/README.md)（`DSP-HDMI-H20`）：字符率 340～600 MHz 的 TMDS（4K@60 8 位要用）：扰码、1/40 时钟比、经 DDC 写显示器的 SCDC；点亮、换模式、关输出与显示器重新上电后重做，每秒守护一次。
- [复制模式](clone-mode/README.md)（`DSP-HDMI-CLONE`）：两个口各用自己的视频端口与时序，输出相同的桌面。
- [第一个口的模式切换](port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）：改写第一个口的时序，按 EDID 选模式；高码率模式开扰码与 SCDC，写回固件模式时按快照恢复扰码。
- [HDMI 2.1 FRL 链路](frl/README.md)（`DSP-HDMI-FRL`）：码率超过 600 MHz 的模式（4K@120、8K、4K@60 的 10 位 RGB）要用的 FRL 链路与链路训练。
- [HDMI CEC](cec/README.md)（`DSP-HDMI-CEC`）：硬件能收发 CEC，Windows 没有标准接口，不自造私有接口。
- [HDMI 2.1 可变刷新率与 ALLM](hdmi21-vrr/README.md)（`DSP-HDMI-VRR`）：HDMI 2.1 的可变刷新率与自动低延迟模式。TMDS 链路上也能做 [推断]，但 4K 高刷新率要 FRL，FRL 不实施；只做 TMDS 一段是半成品，维护者定不实施。
<!-- docs-tree:end -->
