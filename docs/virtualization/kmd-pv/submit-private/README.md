---
id: VRT-KPV-SUB
title: 提交与私有数据
paths:
  - driver/vmpolicy.h
  - driver/ddi_ctx.c
  - driver/ddi_submit.c
  - driver/alloc.c
  - test/hosttest_core.c
---
# 提交与私有数据

本模块核对虚拟机进程送来的提交与建分配私有数据：来宾用户态驱动经 VMBus 交来的六个结构逐字段核对过一遍，进程相关的值只有两个，都只记观测日志、不拒绝。六个结构的字段里没有只对宿主进程成立的假设，现有的长度与字段检查对虚拟机进程同样生效；建分配认调用方进程的办法另有虚拟机的限制，见结论 3。逐字段的核对表、128 KB 上限的换算与设计选择在 [design.md](design.md)；观测日志的原文与计数器在 [reference.md](reference.md)。

## 职责

1. 核对六个私有数据结构的每个字段：是不是进程相关的值（CPU 指针、内核或用户句柄、进程号），来宾进程送来时怎么处理。结论是 `RKG_ALLOC_PRIV` 的 `Label` 与 `ExclusiveVmSeq` 两个，各记一次观测行，不拒绝。
2. 核对提交路径（`SubmitCommandVirtual`）与建分配路径（`CreateAllocation`）的现有检查在虚拟机这条路上同样生效。
3. 把一条 VMBus 消息 128 KB 的上限换算成"最多装几个"，给来宾用户态（`VRT-GST`）取数。这个上限由系统在来宾一侧强制，内核不为它加拒绝。

## 六个结构在哪个路径

| 结构 | 大小 | 路径 | 处理代码 |
|---|---|---|---|
| `RKG_QAI_PRIV_HDR` | 20 B | `QueryAdapterInfo` 的 UMDRIVERPRIVATE | `driver/qai.c`，观测归[能力声明与观测日志](../caps/README.md) |
| `RKG_ALLOC_PRIV`、`RKG_ALLOC_PRIV2` | 32 B、48 B | `CreateAllocation` 每个分配一份 | `driver/alloc.c` 的 `RkgAllocParsePriv` |
| `RKG_CTX_PRIV` | 104 B | `CreateContext(Virtual)` 一份 | `driver/ddi_ctx.c`，权限归[虚拟机进程的权限与优先级](../vm-process/README.md) |
| `RKG_SUB_PRIV` | 336 B | `SubmitCommandVirtual` 一份 | `driver/ddi_submit.c` 的 `RkgSubmitUser` |
| `RKG_SURF_PRIV` | 56 B | `CreateAllocation` 的资源级私有数据（共享表面） | `driver/alloc.c` 的 `RkgAllocNoteSurf` |

布局都在共享头 `driver/rk3588gpu_wddm.h`，与其他模块共用的用户态驱动、mesa 读同一份；改布局要停下来的规则写在[中模块 README](../README.md)。核对只读这些结构，不改任何布局。

## 结论

1. 进程相关的值只有两个：`RKG_ALLOC_PRIV.Label`（用户态给的标签指针值）与 `ExclusiveVmSeq`（调用进程 GPU 地址空间 VM 的代号）。两个都不会出错：`Label` 内核一律不解引用，`ExclusiveVmSeq` 来源闭环、分页映入时另有核对（不符只输出 `'E'` 行仍然映射）。因此只记观测日志，不拒绝；拒了会拒掉来宾用户态驱动的正常建分配。判定是纯函数 `RkgPvAllocPrivNote`。
2. 提交的 `StreamAddr`、`FenceGpuVa` 是调用进程 GPU 地址空间里的值，不是 CPU 指针、句柄或进程号；内核把它们写进同一进程的 GPU 地址空间，来宾进程的地址空间就是它自己的 VM，处理与宿主相同。
3. `RkgSubmitUser` 与 `RkgAllocParsePriv` 的长度、魔数与字段检查不分支于进程分类，虚拟机调用走同一份代码；六个结构的字段里没有只对宿主成立的假设，交帧登记按上下文存（`RKG_CONTEXT.PBltReg`），不按进程查找。结构之外有一处按进程号认进程：`CreateAllocation` 不带设备或进程句柄 `[SDK: shared/d3dkmddi.h:3990-3998]`，`driver/alloc.c` 的 `RkgAllocCallerProcess` 只能按当前进程号在设备表里找调用方。虚拟机的工作者进程与全部来宾进程在宿主上的 EPROCESS 都是 `vmmem`，进程号相同 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-paravirtualization.md:119-125]`；同一进程号下有属于不同进程对象的设备时无法识别是哪个来宾，函数不猜，返回 NULL，这次建分配不记归属进程，写一行原因（适配器、进程号与两个进程对象；只写第一次，之后只计数）。宿主进程的多个设备属于同一进程对象，结果不变。判定是纯函数 `RkgPvPidPickStep`。
4. 一条 VMBus 消息最多 128 KB；按 `RKG_ALLOC_PRIV2`（48 B）算，一次建分配最多带 2730 个分配。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 能力位、开关 `GpuPv`、建进程时记的标志与进程名、提交的观测行（记第几台） | [能力声明与观测日志](../caps/README.md) |
| 虚拟机进程的管理员判定、按映像名给高优先级 | [虚拟机进程的权限与优先级](../vm-process/README.md) |
| 虚拟机进程能发哪些 Escape、拒绝的回法 | [Escape 与诊断接口的限制](../escape-policy/README.md) |
| `SetVirtualMachineData`、虚拟机记录（GUID 与安全位）、安全虚拟机 | [虚拟机数据与安全虚拟机](../vm-data/README.md) |
| 提交之后组的入队、页错误的归属、虚拟机强关的整组清理 | [故障归属与虚拟机退出清理](../fault-cleanup/README.md) |
| 分配的段选择、驻留与驱逐 | [显存管理](../../../kmd/memory/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/vmpolicy.h` 的 `RkgPvSubmitFlagsVirtual` | 整个提交 flags 值判是不是虚拟机提交（位 0x100），观测入口用它 |
| `driver/vmpolicy.h` 的 `RkgPvAllocPrivNote` | 虚拟机进程建分配的观测分类：bit0 记 `Label`，bit1 记 `F_EXCLUSIVE` |
| `driver/vmpolicy.h` 的 `RkgPvPrivMsgMaxCount` 与 `RKG_PV_VMBUS_MSG_MAX` | 128 KB 上限按结构尺寸换算成个数 |
| `driver/ddi_submit.c` 的 `RkgPvNoteSubmit` | 虚拟机提交的观测入口（判定用整 flags 形式） |
| `driver/alloc.c` 的 `RkgAllocPvNote` | 虚拟机进程建分配的两行观测日志，GUID 取虚拟机记录，取不到写 `vm unknown` |
| `driver/alloc.c` 的 `RkgAllocPvLabelSeen` 等四个量 | 两行观测的"已记过"位图与计数 |
| `test/hosttest_core.c` 的 VRT-KPV-SUB submit-private | 三个纯判定的单元测试，含开发板实测的提交 flags 0x100 |

## 依赖

- 依赖：[能力声明与观测日志](../caps/README.md) 在建进程时记下进程标志与进程名；[虚拟机数据与安全虚拟机](../vm-data/README.md) 的 `RkgProcessVmRecord` 取所属虚拟机的 GUID；`driver/alloc.c` 的 `RkgAllocCallerProcess` 由当前 PID 取调用方进程对象。
- 被依赖：来宾用户态（`VRT-GST`）取 [design.md](design.md) 的 128 KB 换算值定打包上限。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 六个结构的逐字段核对表、没有宿主专属假设的核实、128 KB 上限的换算、设计选择 |
| [reference.md](reference.md) | 两行观测日志的原文与含义、计数器位置、既有日志的对照 |
| [testing.md](testing.md) | 单元测试的组名与覆盖；验证记录 |
