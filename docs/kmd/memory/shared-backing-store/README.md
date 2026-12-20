---
id: KMD-MEM-BSTOR
title: 与内核共享后备存储
paths:
  - driver/bstor.h
  - driver/bstor_calc.c
  - driver/bstor.c
  - driver/alloc.c
  - driver/ddilevel.h
  - driver/ddi.c
  - driver/device.c
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - tools/kmtprobe.c
---
# 与内核共享后备存储

WDDM 3.0 的 `SetAllocationBackingStore`：用户态驱动要求某块分配的后备存储由系统做成一个系统空间视图，交给内核驱动直接读写。本模块判定哪些分配可以这样建、记下系统给的地址，并按"归属进程 + 私有数据标签"把它交给取用方。

## 职责

- 负责：`DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD` 在特性表里恒报支持；`StartDevice` 向系统查询一次允不允许打开，结果存适配器状态，2.7 档不查询、恒关。
- 负责：建分配时按私有数据新位 `RKG_ALLOC_PRIV_F_SHARE_KMD` 判定能不能共享；可以时把 `DXGK_ALLOCATIONINFO.Flags2.ShareBackingStoreWithKmd` 与 `CpuVisible` 置 1，不可以时拒绝建分配并写原因。
- 负责：应答 `SetAllocationBackingStore`，记下系统交来的后备存储地址，挂进适配器的链。
- 负责：按"归属进程 + 私有数据 `Label`"查找记过地址的分配，交出地址与大小，并持一个分配引用保活到取用方释放。
- 负责：销毁分配之前从链上摘掉该分配，之后取用方找不到它。
- 不负责：分配对象的建、引用计数与销毁，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。本模块只经它追加的三条包装访问。
- 不负责：特性的三条查询路与特性表，归接口升级模块（`KMD-LC-UPG`）。本模块只消费 `StartDevice` 记下的结果。
- 不负责：`pBackingStore` 这块内存在 VidMm 里怎么来、什么时候解除视图，归系统（见 [platform.md](platform.md)）。
- 不负责：页表与 GPU 地址，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。后备存储是 CPU 视角的系统空间视图，不上 GPU 页表。
- 不负责：诊断 Escape `0x816 BSTOR_PEEK` 的信封校验与分发，归 `driver/escape.c` 的 `RkgEscBstorPeek`（诊断模块）。本模块提供按 `Label` 取用的接口，它只在这一处被调。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/bstor.h` | 判定结果与原因码、`RkgBstorAllocVerdict` / `RkgBstorBackingOk` / `RkgBstorReasonName` 的声明；内核侧的 `RKG_BSTOR_DEV`（进 `GPU_DEVICE` 尾部）、链节点、取用接口与三条分配包装的声明 |
| `driver/bstor_calc.c` | 判定与地址检查的纯函数，内核与主机单测编同一份；不含 `ntddk.h` |
| `driver/bstor.c` | `SetAllocationBackingStore` 实体、链、取用函数、销毁摘链、拒绝计数与日志 |
| `driver/alloc.c` | 建分配时调判定并置 `Flags2` / `CpuVisible`；`RKG_ALLOC` 的 `KmdShared`、`KmdBacking` 两个字段；销毁时调 `RkgBstorOnDestroy`；三条包装 |
| `driver/ddilevel.h` | 新槽位表里的"已实现"标记与挂表判定（`SetAllocationBackingStore` 级别够就恒挂） |
| `driver/ddi.c` | 3.0 档挂 `RkgDxgkSetAllocationBackingStore` |
| `driver/device.c` | `StartDevice` 初始化链与互斥量，查询特性开关 |
| `driver/escape.c` | 诊断 Escape `0x816 BSTOR_PEEK` 的处理函数 `RkgEscBstorPeek`：按 `Label` 取用后备存储、读 16 字节（`Flags` bit0 时先写） |
| `driver/rk3588gpu_wddm.h` | 分配私有数据新位 `RKG_ALLOC_PRIV_F_SHARE_KMD`；`0x816` 的入出参结构 `rkgpu_esc_bstor_in` / `_out` |
| `tools/kmtprobe.c` | 上板验证入口 `bstor` |

## 依赖

- 依赖 `StartDevice` 查询到的特性开关（`RKG_BSTOR_DEV.OsEnabled`）：系统没打开时建分配一侧拒绝带新位的请求，DDI 一侧返回不支持。
- 依赖 `driver/alloc.c` 的分配对象与引用计数：取用接口持一个分配引用保活，释放时放掉。
- 被诊断 Escape `0x816` 依赖：`BSTOR_PEEK` 经本模块的取用函数读写这块地址，同一个分配销毁之后用原 `Label` 找不到。
- 与[分配与共享](../allocations/README.md)共用分配的私有数据标志：新位由用户态放在 `RKG_ALLOC_PRIV.Flags`。

## 本目录的文件

- [design.md](design.md)：判定次序、`Flags2` 置位、链与互斥量、取用与销毁、并发与访问规则、设计选择。
- [reference.md](reference.md)：`SetAllocationBackingStore` 的契约、私有数据新位、`Flags2`、取用函数、`0x816` 的入出参、日志与计数器。
- [platform.md](platform.md)：系统侧的核对、`pBackingStore` 的性质与生命周期、让出与收回时的第二次调用。
- [testing.md](testing.md)：主机自测、`kmtprobe bstor` 的步骤与判据、开发板上的判定与验证记录。
