---
id: KMD-UAPI-SPRIV
title: 上下文与提交私有数据
paths:
  - driver/rk3588gpu_wddm.h
  - driver/ddi_ctx.c
  - driver/ddi_submit.c
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout_scan_k.h
  - driver/dispout_state.h
  - driver/group.c
  - driver/submit.c
  - driver/jobseq.c
  - driver/jobseq.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - tools/kmtsmoke.c
---
# 上下文与提交私有数据

本模块定义两份经 `pPrivateDriverData`、`pDmaBufferPrivateData` 交给 GPU 内核驱动的结构：建上下文时的组参数 `RKG_CTX_PRIV`（104 字节），提交命令时的子队列数组 `RKG_SUB_PRIV`（336 字节）。两份都由用户态填（D3D 用户态驱动与 Vulkan 驱动共用 mesa 的 kmod Windows 后端），GPU 内核驱动校验后使用，dxgkrnl 只透传不解码。

提交路径另外认一种内核自己写的 `RKG_SUB_PRIV`：呈现 GPU 拷贝路线在 `DxgkDdiPresent` 时把它写进这次 Present 的 DMA 私有数据，带 `RKG_SUB_F_PRESENT_BLT`，提交时 UMD 段为 0。分包由纯函数按四类判断：空包、用户态普通提交、内核写的呈现记录、分类即拒绝（`RkgDispCalcSubmitClass`）。

## 职责

- 定义 `RKG_CTX_PRIV`：魔数 `'XKGR'`、版本、组优先级、三类核掩码与上限、队列数与每队列的优先级和环长。
- 定义 `RKG_SUB_PRIV`：魔数 `'SKGR'`、版本、标志、队列数与最多 8 条子队列提交（队列下标、CS 流地址与长度、`LatestFlush`、预留的 fence 两字段）。
- 定义校验契约：长度、魔数、版本、标志、各字段的取值范围，以及不合法时回什么状态码（`RkgCreateUserContext`、`RkgSubmitUser`、`RkgGroupCheckParams`）。
- 回填 `ContextInfo.DmaBufferPrivateDataSize = 336`，让 dxgkrnl 按这个大小分配并使 UMD 段装得下 `RKG_SUB_PRIV`。
- 定义空流同步点（`RKG_SUB_F_EMPTY_SYNC`）与中途抢占重提交的识别依据（私有数据内容散列）。
- 定义呈现记录标志（`RKG_SUB_F_PRESENT_BLT`）与提交路径的四类分包；长度、标志组合与拒绝原因见 [reference.md 的提交分类](reference.md#提交分类)。

## 边界

- 三类上下文怎样分流、组参数检查的判定、`ContextInfo` 的其它字段归[上下文与任务组](../../scheduling/contexts/README.md)；`RKG_CTX_PRIV` 各字段的含义也见那里（[字段表](../../scheduling/contexts/reference.md#上下文私有数据)），本模块只记偏移与校验。
- 校验通过后怎样建作业、写环、按序报完成，归[调度与提交](../../scheduling/README.md)下的[命令环与门铃寄存器](../../scheduling/rings/README.md)与[完成上报与栅栏](../../scheduling/fences/README.md)。
- 分配级与资源级私有数据（`RKG_ALLOC_PRIV2`、`RKG_SURF_PRIV`）归[内存管理](../../memory/README.md)，本模块不管 `CreateAllocation` 的私有数据。
- 这些结构的原型来自第 1 段 uapi 的 `rkgpu_panthor_group_create`、`queue_create`、`queue_submit`。WDDM 路径下没有对应的 Escape 码：渲染段只有 9 个码，不含建组与提交。
- dxgkrnl 怎样切分私有数据缓冲、为什么会送来没有 DMA 的包，见 [dxgkrnl 的提交与完成规则](../../../external/dxgkrnl/scheduling.md#提交入口)。
- 呈现记录由谁写、写进哪段缓冲，归[显示输出 › 内核侧呈现 › blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)；本模块只判它在提交路径上怎么被识别与校验。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/rk3588gpu_wddm.h` 第 9、10 节 | 两个结构的定义、魔数、版本、标志位与优先级常量，共 6 个编译期断言 |
| `driver/ddi_ctx.c`、`driver/ddi_submit.c` | `RkgCreateUserContext` 的上下文私有数据校验、`RkgCreateNullContext` 与系统上下文分支（`ddi_ctx.c`）；`RkgSubmitUser` 的包分类、提交私有数据校验与空包分流（`ddi_submit.c`） |
| `driver/dispout_calc.c` | `RkgDispCalcSubmitClass` 的四类分包与两个原因串函数（纯函数） |
| `driver/dispout_calc.h`、`driver/dispout_calc_decls.h` | 分类的输入结构 `RKG_DISP_SUB_PACKET`、四类与原因码在 `dispout_calc.h`；`RkgDispCalcSubmitClass` 与两个原因串函数的原型在生成的 `dispout_calc_decls.h` |
| `driver/dispout_scan_k.h` | `RKG_DISP_SUB_PACKET` 的大小、四类与原因码个数的编译期断言（只由 `driver/dispout.h` 包含） |
| `driver/dispout_state.h` | 提交侧的四个计数：`RKG_DISP_PRESENT_ST` 的 `PBltSubmits`、`PBltNullPkts`、`PBltBadPkts`、`PBltPktRejects`（即 `RKG_DISP.Present.PBlt*`，只由 `driver/dispout.h` 包含） |
| `driver/group.c` | `RkgGroupCreateWddmEx` 把 `RKG_CTX_PRIV` 转成组参数；`RkgGroupCheckParams` 核优先级、掩码、队列数与环长 |
| `driver/submit.c` | `RkgWddmSubmit` 按子队列建作业；`RkgSubSig` 算私有数据散列 |
| `driver/jobseq.c`、`driver/jobseq.h` | 环长合法区间（4 KiB～64 KiB、2 的幂） |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` | 用户态填充方：`pan_wddm_kmod_group_create`、`pan_wddm_kmod_group_submit` |
| `tools/kmtsmoke.c` | 开发板测试工具：`-DryRun` 建上下文、`-Submits` 提交、`-Queues` 多队列 |

## 依赖

- 依赖 D3D 用户态驱动与内核驱动编译同一份 `rk3588gpu_wddm.h`：两份结构由共享头的编译期断言钉住大小。
- 依赖引擎就绪：建普通上下文时引擎须为 `READY` 或 `RESETTING`，否则回 `STATUS_DEVICE_NOT_READY`。
- 依赖进程地址空间与内核叶表：没有预留区或叶表时组无法建立，回 `STATUS_INSUFFICIENT_RESOURCES`。
- 被用户态驱动依赖：建组、提交都靠这两份结构，用户态不保留其他通道。
- 被调度依赖：`LatestFlush` 进作业指令，子队列数组决定一次提交建几个作业。
- 被抢占依赖：中途抢占后用同一份私有数据的内容散列认领原提交。
- 被显示输出依赖：呈现 GPU 拷贝路线在 `DxgkDdiPresent` 里把带 `RKG_SUB_F_PRESENT_BLT` 的 `RKG_SUB_PRIV` 写进这次的 DMA 私有数据；提交路径靠它把包放进环里执行。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 两份结构的布局与归属、校验顺序、空包与提交分类、空流与重提交、版本与 ABI 纪律、设计选择 |
| [reference.md](reference.md) | 两份结构逐字段、提交分类、常量、返回码、拒绝原因、日志行与计数 |
| [testing.md](testing.md) | 主机单元测试与开发板工具、判据、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 建上下文与提交被拒的常见现象 |
