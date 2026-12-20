# 多核调度的外部事实

本文件写两核调度依据的外部事实：瑞芯微厂商内核与 Linux 主线怎样使用 RK3588 的两个解码核与两个编码核，以及 WDDM 对一个节点多个引擎与完成次序的规定。"依据"一列的路径相对工作区的 `ext-src/`（第三方源码）与 `if_re/packages/`（WDK 与 SDK 头文件）；"判定"一列写本驱动据此怎样做。设计见 [design.md](design.md)。

## 厂商内核与主线的做法

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 厂商的两核解码调度 | RK3588 的两个解码核用软件 CCU 模式（设备树 `rockchip,ccu-mode = <1>`）：两核共用一条待处理队列，先进先出；在空闲核里选累计派发数较小的一个；派发前不检查同一会话的前一帧是否完成；每个作业把会话号写进 `reg28` 的 `[25:16]`（`film idx`），`reg13` bit1 关闭"多核 pu/colmv 偏移请求超时复位"；每个作业启动前写 CCU 的 `WORK`、`WORK_MODE`、`CORE_WORK` 与核 link 段的工作模式位，启动前写 `CORE_STA`；完成按派发次序回收，未完成的作业挡住其后已完成的作业 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5026-5041、:5066-5069、:5120-5123]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:2101-2136、:2157-2233、:2025-2034、:2070-2071、:2046-2053、:2088-2092、:1760-1812]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.h:52-78]` | 本驱动不经 CCU，两个解码核各自独立启动；同一上下文的相邻帧有参考依赖、没有 CCU 的帧级协同不能同时执行，因此分派按上下文绑定引擎（`RkgVidMcPick`）。"按派发次序回收、未完成的挡住其后已完成的"与本驱动的按序上报表同一做法 |
| 主线的多核解码 | 主线 rkvdec 驱动只用第一个可用的解码核，其余核在探测时返回 `-ENODEV`，全程不访问 CCU | `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1614-1653、:1787]` | 没有主线的两核参考；两核调度按厂商的做法与 WDDM 的规定自行设计（不用 CCU） |
| 两核的 IOMMU 页表域 | 厂商让非主核共用主核的 IOMMU 页表域；每个作业启动前清整表 TLB；复位后与挂起前关闭再打开分页（重写 `DTE_ADDR`、清 TLB）；每核的两组 IOMMU 各读各的故障 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1612-1624、:2069、:1916-1925]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:611-624]` | vdec1 与 vdec0 用同一格式的影子页表（每进程第 2 版）：每次启动在 vdec1 自己的两组 IOMMU 上切页目录、清 TLB；页错误现场与复位按引擎各自一份 |
| 厂商的复位 | 任一核出错或超时都使整个队列请求复位，停止派发，等所有核空闲后把每个核都复位一遍（软复位，再 SIP 或 CRU 复位）；软件 CCU 模式不复位 CCU 本身 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:2013-2016、:1653-1656、:2170-2180、:1824-1871]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1505-1535]` | 本驱动按引擎复位：一个核出错只复位这个核，另一核的作业继续执行（每个引擎有自己的计时器、DPC 与复位工作项）。只有系统要求的节点复位才复位节点的全部引擎 |
| 厂商的两核编码 | `rkvenc-ccu` 节点没有寄存器；派发取第一个空闲核（优先核 0）；`0x304` 的双核握手只在本作业打开接收、另一核正在执行同一会话、且两边的发送号与接收号配对时才接通，否则关闭接收；复位只针对本核 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:2754-2757]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1258-1298、:1300-1418、:2453-2493]` | 两个编码核与两个解码核同一套分派与按序上报；`0x304` 由内核每帧写 0，两核不配对；复位只针对本核 |
| 厂商下电与释放映射的次序 | 作业结束（`mpp_task_finish`）时先按需复位单元、再下电；作业引用的映射在释放作业（`free_task` → `mpp_task_finalize`）时才释放 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2025-2031、:2061-2071]`；`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:876-880]` | 下电链先停单元（清队列，必要时复位单元），再关闭分页，最后还扣住的影子页表（`RkgVidEngPowerDownStop`、`RkgVidShadReleaseHeldEng`）；vdec0、AV1、编码核 0、编码核 1 与 vdec1 的下电链同一次序，编码核 1 的次序照编码核 0、不照 vdec1 |
| 主线 IOMMU 关闭分页的时机 | 主线把 IOMMU 设为主设备的运行时电源链接的提供者，IOMMU 只在主设备挂起之后才挂起并关闭分页 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1168]`；`[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1331-1338]` | 同上一行：单元停下之后才关闭分页 |

## WDDM 的规定

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 一个节点多个引擎 | 节点里的多个引擎只用于链接显示适配器：一个引擎是组成一个逻辑适配器的物理适配器之一，`EngineAffinity` = `1 << EngineOrdinal`；节点数只经 `NbAsymetricProcessingNodes` 报告，`DXGK_NODEMETADATA` 没有引擎数字段 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-gpu-nodes.md:26-32]`；`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:47-59]`；`[参考: if_re/packages/Microsoft.Windows.WDK.x64.10.0.26100.6584/c/Include/10.0.26100.0/shared/d3dkmddi.h:1003-1013、:2318-2323]`；`[参考: if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/shared/d3dkmdt.h:1951-2020]` | 第二引擎不向系统报成引擎：系统看到的每个视频节点只有一个引擎，完成、抢占与复位的上报都填 `EngineOrdinal` = 0；两个核由驱动在节点内部分派 |
| 完成按提交次序 | MCDM 文档写明引擎按收到 DMA 缓冲的次序报告完成与抢占；`DxgkDdiResetEngine` 回的 `LastAbortedFenceId` 小于最后完成值或大于最后提交值时蓝屏 `0x119`（子类型 `0xA`）。非 MCDM 的 WDDM 同样按每节点单调推进的完成栅栏处理 `[推断]` | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-architecture.md:40-60]`；`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:70-96]` | 两引擎节点经按提交次序的上报表上报，暂存先完成的后提交作业；节点复位回的 `LastAbortedFenceId` 取两个引擎最后中止的栅栏号与节点最后上报值的最大值（`RkgVidMcAbortFence`） |
