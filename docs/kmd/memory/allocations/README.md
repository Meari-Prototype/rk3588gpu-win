---
id: KMD-MEM-ALLOC
title: 分配与共享
paths:
  - driver/alloc.c
  - driver/surfdesc.h
  - driver/rk_yuv420_layout.h
  - driver/rk_yuv420_vectors.h
  - driver/ddi.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu.h
  - driver/escape.c
  - driver/dispout_calc.c
  - driver/ddilevel.h
  - driver/paging.c
---
# 分配与共享

WDDM 分配在本驱动里的簿记：建、开、关、毁、描述，共享表面的描述校验，驻留通知。后备页由 VidMm 分配，本模块不碰页。

## 职责

- 负责：应答五个分配 DDI：`CreateAllocation`、`DestroyAllocation`、`OpenAllocation`、`CloseAllocation`、`DescribeAllocation` `[SDK: d3dkmddi.h:4002-4011、:4215-4234、:1274-1283、:1293-1302、:4130-4139]`。
- 负责：为每个分配建一个 `RKG_ALLOC`，记尺寸、对齐、段号、段集合、私有标志和表面描述。
- 负责：引用计数。创建引用 1 个，每次打开各 1 个；最后一个引用归零时释放对象。
- 负责：校验 UMD 的分配级私有数据 `RKG_ALLOC_PRIV2`；不合格拒绝创建。
- 负责：校验资源级私有数据 `RKG_SURF_PRIV`（含 AFBC 修饰符、尺寸公式与布局），把共享表面的宽高格式与布局记进 `RKG_ALLOC`；线性修饰符不合格时只不描述、不拒绝创建，`Modifier` 不为 0 而核对不合格时拒绝创建。
- 负责：给 `DescribeAllocation` 回标准分配与 UMD 共享表面的描述；其他分配回 `STATUS_NOT_SUPPORTED`。
- 负责：给分页引擎提供分配查询，并处理 `NOTIFY_RESIDENCY` 的簿记。
- 不负责：段的定义、大小与地址换算，归[系统内存段](../system-segment/README.md)（`KMD-MEM-SYS`）和[光圈段与 vop_mmu 映射](../scanout-segment/README.md)（`KMD-MEM-SCAN`）。本模块只选段号。
- 不负责：页表内容与分页操作，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。本模块只提供 `RkgAllocQuery` 与 `RkgAllocQueryFlip`。
- 不负责：GPU 虚拟地址的分配与映射，归[进程地址空间](../process-vm/README.md)（`KMD-MEM-VM`）。
- 不负责：后备页的分配、换入换出和清零，归 VidMm。
- 不负责：命令环等内核缓冲，归[内核缓冲与 tiler 堆](../kernel-buffers/README.md)（`KMD-MEM-KBUF`）。
- 不负责：标准分配私有数据的生成，归[标准分配](../standard-allocations/README.md)（`KMD-MEM-STD`）。本模块只消费它。
- 不负责：显示开关与主表面呈现，归显示输出模块。本模块只读缓存的 `GpuDisplay` 决定段。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 创建与私有数据 | `KMD-MEM-ALLOC-NEW` | 校验分配级私有数据、建 `RKG_ALLOC`、定段与段集合、填 `DXGK_ALLOCATIONINFO` 的出参与初始优先级 | `driver/alloc.c` 的 `RkgDxgkCreateAllocation`、`RkgAllocParsePriv` |
| 生命周期与引用计数 | `KMD-MEM-ALLOC-LIFE` | 打开、关闭、销毁、引用归零释放，按归属进程记账 | `driver/alloc.c` 的 `RkgAllocPut`、`RkgDxgkOpenAllocation`、`RkgDxgkCloseAllocation`、`RkgDxgkDestroyAllocation`、`RkgAllocCount`、`RkgAllocAcctProcess` |
| 共享表面描述 | `KMD-MEM-ALLOC-SURF` | 校验 `RKG_SURF_PRIV`（含 AFBC 尺寸与布局、修饰符不为 0 时拒建）、记表面描述与布局、`DescribeAllocation` 的应答 | `driver/alloc.c` 的 `RkgAllocNoteSurf`、`RkgDxgkDescribeAllocation`；`driver/surfdesc.h` 的 `RkgSurfValidate`、`RkgSurfAfbcSize`、`RkgSurfDxgiToD3dddi` |
| 驻留与查询 | `KMD-MEM-ALLOC-RES` | `NOTIFY_RESIDENCY` 的簿记、给分页引擎与翻页路径的只读查询、上屏分配的段选择 | `driver/alloc.c` 的 `RkgAllocNoteResidency`、`RkgAllocQuery`、`RkgAllocQueryFlip` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/alloc.c` | 五个分配 DDI；`RKG_ALLOC`、`RKG_ALLOC_OPEN`；私有数据校验；引用计数；查询与驻留簿记 |
| `driver/surfdesc.h` | `RKG_SURF_PRIV` 校验（线性与 AFBC 两种布局）、AFBC 尺寸纯函数、DXGI 到 `D3DDDIFORMAT` 的转换；纯逻辑，有主机单测 |
| `driver/ddi.c` | DDI 挂表与日志包装：`RkgLogCreateAllocation` 等，描述来源串 |
| `driver/rk3588gpu_wddm.h` | `RKG_ALLOC_PRIV`、`RKG_ALLOC_PRIV2`、`RKG_SURF_PRIV`、修饰符常量 `RKG_SURF_MOD_LINEAR` / `RKG_SURF_MOD_AFBC` 与标志；初始优先级 `RkgpuAllocPriority` |
| `driver/rk3588gpu.h` | `RKG_DIAG` 的 `Alloc*` 计数 |
| `driver/escape.c` | 0xE01 的 `alloc` 计数块 |
| `driver/dispout_calc.c` | 段选择的纯函数 `RkgDispCalcAllocSegPlan`（按布局判定 10 位格式能不能扫描） |
| `driver/ddilevel.h` | 3.0 起主表面报不报 `CpuVisible` 的判定 |
| `driver/paging.c` | 经 `RKG_PG_HOOKS.AllocQuery` / `AllocResidency` 调 `RkgAllocQuery` 与 `RkgAllocNoteResidency` 的位置（`driver/device.c` 登记） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

- 依赖 dxgkrnl 的句柄回调：Open 用 `DxgkCbAcquireHandleData` 取回 `RKG_ALLOC`，当场 `DxgkCbReleaseHandleData`。
- 依赖 `vop_mmu` 的页表：页表建好时上屏分配置 `AccessedPhysically`、进光圈段；页表没建时不置，上屏分配只进隐式系统内存段。
- 依赖显示输出缓存的 `GpuDisplay`。
- 被分页引擎依赖，用于页表更新的分配属性。
- 被 `ddi.c` 依赖，用于挂表和描述来源日志。
- 与[标准分配](../standard-allocations/README.md)共用同一个 `RKG_STD_ALLOC_PRIV` 结构：那边生成，这边识别并记描述。

## 本目录的文件

- [design.md](design.md)：对象模型、生命周期、段的选择、共享表面、驻留簿记、并发规则、设计选择。
- [reference.md](reference.md)：五个 DDI 的契约、私有数据布局、上报给 VidMm 的字段、日志与计数器。
- [platform.md](platform.md)：本模块的句柄取回、段集合与标志取值；系统规则见 dxgkrnl 的[分页、段与 GPU 地址](../../../external/dxgkrnl/paging-segments.md)。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：出现过的现象、原因与处理。
