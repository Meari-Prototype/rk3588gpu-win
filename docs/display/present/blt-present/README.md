---
id: DSP-PRES-BLT
title: blit 与颜色填充类 Present
paths:
  - driver/dispout_blt.c
  - driver/dispout_pblt.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_scan_k.h
  - driver/dispout_state.h
  - driver/host_gdi.h
  - driver/ddi_disp.c
  - driver/ddi_submit.c
  - driver/hwq_exec.c
  - driver/alloc.c
  - driver/rk3588gpu_uapi.h
  - driver/rk3588gpu_wddm.h
  - test/hosttest_core.c
  - test/run-core.ps1
  - test/compile-kernel-one.ps1
---
# blit 与颜色填充类 Present

本模块处理 `DxgkDdiPresent` 的 `Flags.Blt` 与 `Flags.ColorFill`。开机画面与 GDI 画出的内容经它们在空上下文里由 CPU 送进第一块扫描主表面；应用的 blit 交换链在登记过拷贝模板的普通上下文里由 GPU 拷贝，不再读回 CPU。flip 类 Present 不属于本模块。代码约 1,300 行，按四套机制分成四个微模块。

## 职责

- 按 `pAllocationInfo`（`DXGK_PRESENTALLOCATIONINFO[]`）取源与目的：本驱动是 WDDM 2.x 的 GPU 虚拟地址模式，Blt 与 ColorFill 的联合体是这一员，开发板实测相同。读哪几项只按标志：Blt 读源与目的，ColorFill 只读目的；`NumSrcAllocations`/`NumDstAllocations` 不参与判定（两项数是上下文分配个数，系统对应用的位块呈现填 0），见 [reference.md](reference.md) 的“项数与布局的查证”一节。
- 用打开句柄核对源、目的两块的布局、宽高、格式、行距与段号；只接受线性布局、32 位 RGB、行距按 4 字节对齐、源与目的等尺寸。
- 拒绝本驱动不做的能力：色键、拉伸、旋转、`LinearToSrgb`、除 `BltStereoUseRight` 选右视图外的立体组合、多平面叠加、Multipass、屏幕到屏幕与同表面重叠的 Blt。
- 把每个目的子矩形记成一条 op，在空上下文提交时按 32 位字做行拷贝或颜色填充。
- 普通上下文登记过拷贝模板时，按分配记录核矩形，为每个子矩形写一块参数与四条指令（参数块在前），模板流在应用自己的队列上执行。
- 维护 Present 分类计数与 GPU 拷贝计数，输出 Present、执行与拒绝三级限频日志。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 呈现校验与记录 | `DSP-PRES-BLT-REC` | 探测分配布局，核对标志、格式、段与矩形，把子矩形写进 DMA 私有数据，写 16 字节 DMA 标记并前移 `pDmaBuffer` | `driver/dispout_blt.c` 的 `RkgDispBltPresent`、`RkgDispBltProbe`、`RkgDispBltProbeLayout`、`RkgDispBltSurfaceOk`、`RkgDispBltRectsOverlap`、`RkgDispBltRectsStretch` |
| 空上下文执行与地址换算 | `DSP-PRES-BLT-EXEC` | 空上下文提交时按记录用 CPU 拷贝或填充；按 GPU VA 走分页进程的页表取物理页，经 MDL 系统映射；输出执行日志与抽样 | `driver/dispout_blt.c` 的 `RkgDispBltExecute`、`RkgDispBltVirtToPa`、`RkgDispBltMapSys`、`RkgDispBltQueryMapped`、`RkgDispBltSampleRect`；`driver/ddi_submit.c` 的 `RkgSubmitNull` |
| 登记与命令编码 | `DSP-PRES-BLT-REG` | 核 Escape 登记、按源与目的格式选模板、派生 10 位转换模板地址、编指令区（开头一条 `REQ_RESOURCE`，每个子矩形四条指令）与参数块、提供原因串 | `driver/dispout_calc.c` 的 `RkgDispCalcPBltRegCheck`、`RkgDispCalcPBltSwap`、`RkgDispCalcPBltConvVa`、`RkgDispCalcPBltConvReady`、`RkgDispCalcPBltParams`、`RkgDispCalcPBltLayout`、`RkgDispCalcPBltCall`、`RkgDispCalcPBltStream`、`RkgDispCalcPBltReasonName` |
| 每帧 GPU 拷贝 | `DSP-PRES-BLT-GPU` | 普通上下文登记过模板时，取分配记录、核矩形、写 DMA 指令与 `RKG_SUB_PRIV`；没登记时拒绝并记诊断 | `driver/dispout_pblt.c` 的 `RkgDispPBltPresent`、`RkgDispPBltWhyName`；`driver/ddi_disp.c` 的 `RkgDxgkPresentStub`、`RkgPbltRegCopy`；`driver/ddi_submit.c` 的 `RkgSubmitUser` |

## 边界

- flip 类 Present 归 [flip 类 Present](../flip-present/README.md)；主表面的识别与驻留归 [主表面](../primary/README.md)；多平面叠加呈现归 [多平面叠加](../../mpo/README.md)。
- 生成 GPU 命令的路线只写指令与参数块并前移 `pDmaBuffer`，不改 `DmaSize`；Mali 的描述符与着色器仍归用户态驱动。空上下文没有 GPU 队列，像素由提交路径上的 CPU 拷贝完成。
- 不改分页与段映射：源与目的都按分页进程页表取物理页，经 MDL 系统映射写当前物理页。
- 不改 `PresentationCaps`。能力声明在 `driver/qai.c`，本模块按已声明的能力拒绝屏幕到屏幕与重叠 Blt。
- 呈现 GPU 拷贝的提交标志与私有数据格式归[上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md)（`KMD-UAPI-SPRIV`）；Escape 码归[渲染类 Escape](../../../kmd/uapi/render-escapes/README.md)（`KMD-UAPI-RESC`）。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_blt.c` | Present 校验与记录、布局探测、段号对照日志、空上下文执行、页表走表、MDL 系统映射、映射查询、执行抽样 |
| `driver/dispout_pblt.c` | 普通上下文的 GPU 拷贝路线、每帧参数块与指令落字节、本路线的原因格与计数 |
| `driver/dispout_calc.c` | 矩形核对、行拷贝、颜色填充；呈现 GPU 拷贝的登记核对、模板选择、转换模板地址派生、参数块、布局、命令行、整段命令流与原因串 |
| `driver/dispout_scan_k.h`、`driver/dispout_state.h` | `RKG_DISP_BLT_*` 记录与探测结构、`RKG_DISP_PBLT_DONE` 等帧结构（`dispout_scan_k.h`）；`RKG_DISP_PBLT_I_*` 原因码、`RKG_DISP` 的呈现与 GPU 拷贝计数（`dispout_state.h`）；两个头都只经 `driver/dispout.h` 包含 |
| `driver/host_gdi.h` | 宿主窄头：`RkgGpuGdiRecRegister`（登记写好的记录，转调 `RkgHwqGdiRecRegister`）、`RkgGpuCsParamRegs`（队列的 CS 参数寄存器号）与 `RKG_GPU_CS_PARAM_REGS` 的声明，实现在 `driver/hwq.c`；`dispout_blt.c`、`dispout_pblt.c` 经它取，不包含 `hwq.h`、`jobseq.h` |
| `driver/ddi.c`、`driver/ddi_disp.c`、`driver/ddi_submit.c` | `RkgDxgkPresentStub` 的 Blt/ColorFill 分派与普通上下文诊断行（`ddi_disp.c`）；`RkgSubmitNull` 的执行点与 `RkgSubmitUser` 的提交校验（`ddi_submit.c`）；停设备计数（`ddi.c`） |
| `driver/hwq_exec.c` | GDI 执行端 `RkgHwqExecGdiRecord`（`RkgSubmitNull` 与硬件调度的 GDI 队列都调它）：记录判定、认领、执行与原因行 |
| `driver/alloc.c` | `RkgAllocQueryOpen` 按打开句柄取分配记录 |
| `driver/rk3588gpu_uapi.h`、`driver/rk3588gpu_wddm.h` | 登记载荷 `RKG_PRESENT_BLT_REG`、参数块 `RKG_PRESENT_BLT_PARAMS`、提交私有数据与 `RKG_SUB_F_PRESENT_BLT` |
| `test/hosttest_core.c` | DSP-PRES-BLT 矩形、行拷贝与填充；DSP-PRES-BLT 登记、模板、参数块、命令行与整段命令流 |
| `test/run-core.ps1`、`test/compile-kernel-one.ps1` | 主机单测编译列表与单文件内核编译 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）、[呈现与 DXGI](../../../d3d12/present/README.md)（`D12-PRES`）、[Miracast 无线投屏](../../miracast/README.md)（`DSP-MIRA`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）
<!-- docs-tree:deps:end -->

- 显示上下文：`Dev->Disp` 非空才走本模块；`GpuDisplay` 与 `Vop2Irq` 都为 0 时 `Disp` 为空，行为与没有显示功能时相同。
- 分页进程：源 GPU VA 用 `RkgProcessQueryPt` 取根表，再走 4 级页表。
- 系统内存：`MmCopyMemory` 读物理页，`IoAllocateMdl` 与 `MmGetSystemAddressForMdlSafe` 建立系统映射。

依赖的原因写在 [design.md](design.md) 的概述与各微模块一节。

## 本目录的文件

- [design.md](design.md)：两段式原理、四个微模块、记录结构、地址换算、顺序与锁、设计选择。
- [reference.md](reference.md)：DDI 行为与返回码、两种分配布局、记录协议、登记与参数块、日志与计数。
- [testing.md](testing.md)：DSP-PRES-BLT 与 DSP-PRES-BLT 的覆盖、构建与单测命令、验证记录、上板判据。
- [troubleshooting.md](troubleshooting.md)：Present 被拒、执行失败与 GPU 拷贝被拒的排查。
