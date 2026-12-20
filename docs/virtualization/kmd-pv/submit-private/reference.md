# 提交与私有数据的接口与日志

- 文档号：`VRT-KPV-SUB`。

本文写本模块两个观测日志的原文与计数器位置，以及与它们对照的既有日志。结构的逐字段核对与 128 KB 上限的换算在 [design.md](design.md)。

## 两行观测日志

虚拟机进程建分配、私有数据带进程相关的值时各记一行。写法遵循"同一个原因只写第一次"：之后只计数，不再写行。`%p`、`%llx`、`%08x` 是格式化占位。

| 原文 | 什么时候写第一次 |
|---|---|
| `alloc %p: virtual machine process private data carries the label pointer value %llx (RKG_ALLOC_PRIV.Label, never dereferenced; process %p, vm %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x); later VM allocations with a label are only counted #%ld` | 虚拟机进程建的分配，私有数据 `Label` 非 0 |
| `alloc %p: virtual machine process creates an exclusive allocation (F_EXCLUSIVE, ExclusiveVmSeq %llx; the paging path re-checks the VM seq and writes anyway on mismatch; process %p, vm %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x); later VM exclusive allocations are only counted #%ld` | 虚拟机进程建的分配，私有标志带 `F_EXCLUSIVE`（0x2） |

两个值同时出现时记两行。调用方取不到所属虚拟机的 GUID（[虚拟机数据与安全虚拟机](../vm-data/README.md)的入口 `RkgProcessVmRecord` 判不出，或调用方是工作者进程且本对象没有记录）时，`vm` 一段写 `vm unknown`。

## 计数器位置

两行各一对"已记过"位图与计数，是 `driver/alloc.c` 的文件级 `static`（`RkgAllocPvLabelSeen`、`RkgAllocPvLabelTimes`、`RkgAllocPvExclSeen`、`RkgAllocPvExclTimes`）：驱动卸载时随映像清零，`StartDevice` 与 `StopDevice` 不清零。计数值只进日志行的 `#N`，不进 `RKG_DIAG`（那份布局与用户态共用）。判定与分类见 `driver/vmpolicy.h` 的 `RkgPvAllocPrivNote`。

## 对照的既有日志

| 日志 | 归谁 | 与本模块的关系 |
|---|---|---|
| `ddi: virtual machine submission #%ld fence %u context %p flags 0x%x dma %u bytes (private %u, umd %u); later submissions with VirtualMachineData are only counted` | [能力声明与观测日志](../caps/README.md) | 虚拟机提交的观测行；判定 `RkgPvSubmitFlagsVirtual` 是本模块核对的三个纯函数之一，行为与按位形式相同。原文与计数见 [caps 的 reference.md](../caps/reference.md) |
| `alloc %p (#%ld): created … priv flags %x bo %x excl %llx label %llx …` | 建分配的常规行（前 16 次 `'I'`，之后 `'D'`） | `Label` 与 `ExclusiveVmSeq` 的值在这行也输出；观测行是本模块对虚拟机进程另记的一次，级别恒 `'I'` |
| `pg upd#%ld: exclusive allocation %p (vm seq %llu) mapped into process %p (vm seq %llu) at va %llx; written anyway` | 分页路径的独占分配核对 | `ExclusiveVmSeq` 不符时的 `'E'` 行；本模块的观测行只记"来宾建了独占分配"这一事实，核对仍归分页路径 |

## 拒绝路径

建分配按进程号无法识别调用方时写一行（只写第一次，之后只计数），这次建分配不记归属进程：

`alloc: create allocation on adapter %p: pid %p has devices of two process objects (%p, %p), so the caller process cannot be told by pid (virtual machine processes share the vmmem pid); the allocation owner is not recorded; later ambiguous calls are only counted`

本模块没有新增拒绝。来宾进程送来的六个结构走与宿主相同的校验：不合格时返回 `STATUS_INVALID_PARAMETER`，日志带对象、字段与取值（`RkgAllocParsePriv` 的 `Why`、`RkgSubmitUser` 的 `Why`），同一原因的限频与不做本模块时相同。
