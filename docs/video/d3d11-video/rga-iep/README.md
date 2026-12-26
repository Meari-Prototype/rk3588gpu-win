---
id: VID-D11V-RGA
title: RGA 与 IEP 视频处理
paths:
  - mesa:src/rockchip/vcore/vcore_rga3_route.c
  - mesa:src/rockchip/vcore/vcore_rga3_route.h
  - mesa:src/rockchip/vcore/VideoRga3Route.h
  - driver/video_rga3_calc.h
  - driver/video_rga3_hw.c
  - driver/video_iep2_calc.h
  - driver/video_iep2_hw.c
---
# RGA 与 IEP 视频处理

用 RGA、IEP2 硬件做缩放、颜色转换与去隔行，多一套 IOMMU 与电源域。

- RGA3 写表库、分流判定、执行层与内核一段都已接入；IEP2 写表库、会话、执行层与 D3D11、DXVA2、DXVA-HD 三处前端已接入，三处各报一项自适应去隔行（IEP2 不可用时不报），探针有对应的自适应去隔行子测试。寄存器、格式、朝向、缩放、色彩转换与叠加的硬件事实在[外部事实：RGA3](../../../external/rk3588-video/rga3.md)。
- 内核一段的现状：RGA3 两核已在内核驱动里接入平台层——各自的窗口（`0xFDB60000`、`0xFDB70000`，各 `0x1000`，IOMMU 在 `+0xF00`）随测试 ACPI 表识别并映射；两核各有自己的电源域（`PD_RGA30` 在 `PD_VDPU` 下、`PD_RGA31` 是顶层域）、时钟、复位线与一组 IOMMU；开关 `VideoRga` 与 `VideoRgaCores` 选中时随启动设备与 D0 上电、停止设备与 D3 下电；两路电平中断由 ISR 认领并把读数存进待处理位；单元复位入口按核做 CRU 复位、重开分页与重开中断；`gpudiag video probe <mode> [count] 8` 读版本号、IOMMU 状态与 CRU 复位前后的读数。电源、时钟与上下电表见[电源域与时钟](../../platform/power-clock/design.md)，复位见[复位的设计](../../platform/reset/design.md)，中断见[中断分派的设计](../../platform/interrupts/design.md)，探测见[诊断的参考](../../platform/diagnostics/reference.md)。
- RGA3 的作业：两核是两个视频处理引擎，对系统报 `"RGA3"` 节点（类型 `DXGK_ENGINE_TYPE_VIDEO_PROCESSING`）；完成与错误在 DPC 判定（`vdec.c` 的 `vidRga3JobDpc`），页错误按核归属（`vidEngRga3FaultCore`）。开发板实测：能力摘要的节点表 `RGA3=10 IEP2=11`，D3D12 视频处理的队列建在节点 10 上（`role HW_RGA3: node 10`），切片 `VID-D11V-RGA:hw-route` 通过。
- IEP2 的内核一段：去隔行单元（窗口 `0xFDBB0000` 长 `0x1000`，一组 IOMMU 在 `+0x800`）随测试 ACPI 表识别并映射，经 VDPU 公共段与低速段在启动设备与 D0 上电、停止设备与 D3 下电（开关 `VideoIep`）；它与 IOMMU 共用一路电平中断（GSIV 149），ISR 认领并把读数存进待处理位；单元复位入口先软复位、等不到再 CRU 复位，之后重开一组分页与中断；`gpudiag video probe <mode> [count] 9` 读版本号、IOMMU 状态与两种复位前后的读数。开关、电源与时钟见[电源域与时钟](../../platform/power-clock/design.md)，复位见[复位的设计](../../platform/reset/design.md)，中断见[中断分派的设计](../../platform/interrupts/design.md)。
- IEP2 现在是一个视频处理引擎：引擎号 13，对系统报 `"IEP2"` 节点（类型 `DXGK_ENGINE_TYPE_VIDEO_PROCESSING`，接在 `"RGA3"` 之后），收单元 8 的写表（60 个配置寄存器，内核另写 `WORK_MODE`、`TIMEOUT_CFG` 与 `INT_EN` 三笔）；完成与错误在 DPC 判定，页错误之后作业由硬件超时收尾再复位。每个作业的检测结果由内核在作业完成时读回（`INT_STS`、`0x400`～`0x434` 的检测字与 `0x480`～`0x4EC` 的运动向量直方，按用户序号存进结果环），用户态经 Escape `0xE0C` 按（上下文，用户序号）取回，据此算下一帧的真运动矢量表。作业与日志的逐笔见[作业执行与完成的接口](../../engine/jobs/reference.md)第 12 节。
- 还没有的部分：场序自动检测、反电视电影与 OSD 区域分析（检测字读回来了但不用）、`0xE0B` 与探针的 `-iep2` 组。硬件去隔行已在 D3D11 视频处理器、DXVA2 与 DXVA-HD 三处接入（第三个设备与处理器、三帧交 IEP2、退回 bob），设计见[视频处理器的设计](../../d3d11-video/video-processor/design.md)与[DXVA2 的视频处理](../../dxva2/video-process/design.md)。

## 职责

- 负责：RGA3 与 IEP2 的写表库、分流判定与执行层；D3D11 视频处理器、DXVA2 与 DXVA-HD 三处前端的 RGA3 与 IEP2 接入；两核、IEP2 的内核上下电与复位入口的调用点。
- 不负责：解码寄存器库与提交判定，归 [解码寄存器库](../../decode-regs/README.md)（`VID-REG`）。
- 不负责：特殊格式与 10 位输出、视频处理器的其余颜色与几何换算，归 [10 位处理](../ten-bit/README.md)（`VID-D11V-B10`）与 [视频处理器](../video-processor/README.md)（`VID-D11V-VP`）。
- 不负责：电源域、时钟与复位的寄存器事实，归[电源域与时钟](../../platform/power-clock/README.md)（`VID-PLAT-PWR`）与[复位](../../platform/reset/README.md)（`VID-PLAT-RST`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/rockchip/rga3/` | RGA3 写表库（不含单测、向量数据头与生成脚本） |
| `mesa/src/rockchip/iep2/` | IEP2 写表库与会话 |
| `mesa/src/rockchip/vcore/vcore_rga3_route.c`、`vcore_rga3_route.h`、`VideoRga3Route.h` | 分流判定 |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoCoreVpHw.*` | RGA3 执行层 |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoCoreDeint.*` | IEP2 执行层与去隔行 |
| `driver/video_rga3_calc.h`、`video_rga3_hw.c`、`video_iep2_calc.h`、`video_iep2_hw.c` | 两核与 IEP2 的纯逻辑头与执行体 |
| `mesa/src/rockchip/rga3/*_test.c`、`mesa/src/rockchip/iep2/*_test.c` | 主机单测 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `rkrga3`、`rkiep2` 套件 | 五个 RGA3 单测与 `rkiep2_wtab`、`rkiep2_session` | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Test -Suites rkrga3,rkiep2` |
| L2 | `rkvcore`、`d3d10umd-video` 套件 | 分流判定与 IEP2 执行层 | 同一条命令换 `-Suites rkvcore,d3d10umd-video` |
| L2 | `test\run-rga3-oracle.ps1` | RGA3 写表与参考脚本的离线对照 | `pwsh -NoProfile -File test\run-rga3-oracle.ps1` |
| L3 | `VID-D11V-RGA:hw-route` | RGA3 与 IEP2 的硬件分流与绘制 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-D11V-RGA:hw-route` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录文件

- [README.md](README.md)：本文件，职责、边界与文档状态。
- [design.md](design.md)：RGA3 写表库的位置、依赖、请求模型、写表与拒绝的返回；分流判定的次序与理由；执行层的表面与寿命、次序、失败处理与日志。
- [reference.md](reference.md)：格式表、DXGI 格式的换算、原因码与短词、拒绝的字段名、写表的头。
- [testing.md](testing.md)：RGA3 写表库的主机单测、向量数据的来源与上板验证记录。

## 排障

视频处理的三个入口在逐层准备之后先做分流判定：判定通过时由执行层交 RGA3，否则在 GPU 上画。日志与合计行按下面几行认。

| 日志行 | 字段 | 含义 |
|---|---|---|
| `video: rga3 route stream=<流号> reason=<短词> field=<字段> value=<取值>` | `stream` | 出问题的一路输入的流号；输出一侧的原因写 `4294967295` |
| | `reason` | 交 GPU 的原因短词：`switch`、`no-node`、`disabled`、`no-layer`、`layers`、`out-format`、`out-surface`、`cs`、`clip`、`background`、`deinterlace`、`filter`、`transfer`、`primaries`、`in-format`、`in-surface`、`blend`、`alpha-fill`，库的拒绝写 `lib-<库短词>` |
| | `field`、`value` | 不符的那一项与它的取值；库的拒绝取库的出参 |
| `video: rga3 job layers=<n> in=<格式> <宽>x<高> out=<格式> <宽>x<高> rect=<x>,<y>,<宽>,<高> rot=<步数> flip=<水平>,<垂直> cs=<短词>-><短词> alpha=<opaque\|source> fence=<值>` | `layers` | 这次作业的层数 |
| | `in`、`out` | 第 0 层的输入格式与尺寸；输出格式与尺寸 |
| | `rect` | 输出目标矩形 |
| | `rot`、`flip` | 第 0 层的顺时针 90 度步数与两个翻转位 |
| | `cs` | 第 0 层与输出两侧的色彩空间短词（`rgb-full`、`601-limited`、`709-limited`、`2020-limited` 等） |
| | `alpha` | 输出 alpha 的取法：恒不透明，或取第 0 层的逐像素 alpha |
| | `fence` | 本作业在 RGA3 上下文栅栏上的值 |
| `video: rga3 submit failed (object=rga3 context hcontext=0x<..> field=NTSTATUS value=0x<..>); this device draws video processing on the GPU from now on` | `hcontext`、`value` | 失败提交的上下文句柄与 NTSTATUS；此后本设备的视频处理都在 GPU 上画 |
| `video: rga3 job not submitted (object=rga3 context field=context …)`、`(object=rga3 job field=3D->video …)` 与 `(object=rga3 job field=video->rga3 layer=<层> …)` | `context`、`3D->video`、`video->rga3` | 判定通过而上下文没建起来，或提交前的等待（3D → RGA3，或输入层上另一个视频上下文的作业 → RGA3）没有成立：这一次不提交、交 GPU |
| `video: rga3 build refused (object=rga3 job reason=lib-<短词> field=<字段> value=<取值>)` | `reason`、`field`、`value` | 写表没过本地整表核对：这一次交 GPU，按 `lib-<短词>` 计数 |
| `video: rga3 FAIL object=rga3 job field=video->3D value=<值> ret=<返回>` | `value`、`ret` | 提交之后的两种等待都没成立；作业已经执行，输出以 RGA3 的结果为准 |
| `video: VideoProcessorBlt totals …` 合计行 | `rga3-jobs` | 已交给 RGA3 的作业数 |
| | `rga3-<短词>` | 每个非 0 的交 GPU 原因的次数（短词同上） |
| | `rga3-submit-failed` | 提交失败（此后停用）的次数；为 0 时不写 |

交 GPU 的每个原因只写前几次（限频按同一原因的计数），此后只在合计行里增加次数。

| 现象 | 先查 |
|---|---|
| 期望交 RGA3 而 0xE08 的提交计数不变 | `video: rga3 route` 的 `reason`；输出表面是否线性（`out-surface`）、32 位映射是否失败（`in-surface`/`out-surface`） |
| 画面颜色不对，且这一帧交过 RGA3 | 输出的字节序（`R8G8B8A8` 写侧）、色彩转换的模式（BT.601 全幅一档）、[外部事实：RGA3](../../../external/rk3588-video/rga3.md) 的不一致表 |
| 内核日志有视频页错误或 RGA3 超时 | 表面对应的 32 位地址与跟踪（`video: rga3 surface …`）；第 0 层是否用了图层的基址而不是整幅表面的基址 |
| 两层用例的混合比例不对 | 库的源覆盖设法；平面 alpha 按 8 位量化 |
| 判定一直回 `disabled` | 之前有一次 `video: rga3 submit failed`；重启进程或设备之后重试 |
