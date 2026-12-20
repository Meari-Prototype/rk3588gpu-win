---
id: KMD-MEM-STD
title: 标准分配
paths:
  - driver/alloc.c
  - driver/stdalloc.h
  - driver/ddi.c
  - driver/rk3588gpu_wddm.h
---
# 标准分配

为 Windows 显示栈需要的标准分配生成私有数据。驱动只给 dxgkrnl 一份表面描述，不建像素表面。

## 职责

- 负责：应答 `DxgkDdiGetStandardAllocationDriverData`，支持共享主表面、影子表面、暂存表面、GDI 表面四类。
- 负责：按类型取出宽高与格式；暂存表面的格式固定为 `X8R8G8B8`。
- 负责：算行距与大小。普通表面的行距 = 宽 × 每像素字节向上对齐到 256 B，大小 = 行距 × 高。
- 负责：受理 GDI 子类型 7、8 的跨适配器分配。格式 `UNKNOWN` 的是 D3D12 的跨适配器堆（`OpenExistingHeapFromAddress` 与运行时的自动面包屑缓冲），行距 = 大小 = 宽（字节数）；有格式的按 WDK 的跨适配器对齐算行距与大小。规则见 [design.md](design.md#跨适配器分配)。
- 负责：第一趟只回私有数据大小（88 B）与资源级私有数据大小 0；第二趟把表面描述写进 `RKG_STD_ALLOC_PRIV`，类型 2、3、4 同时把行距回给调用者的 `Pitch` 字段（类型 1 的结构没有 `Pitch`）。
- 负责：拒绝时写一行原因，写出类型、宽高、格式、子类型、出问题的字段与取值。
- 不负责：分配的创建、打开、关闭、销毁、引用计数和段选择，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。本模块只生成私有数据。
- 不负责：dxgkrnl 把私有数据原样转给 `CreateAllocation` 之后的识别、描述记录与 `DescribeAllocation` 的应答，归[分配与共享](../allocations/README.md)。
- 不负责：共享表面的 `RKG_SURF_PRIV` 校验，归[分配与共享](../allocations/README.md)。本模块只守标准分配自己的格式与尺寸规则。
- 不负责：类型 1 主表面是否进光圈段，由[分配与共享](../allocations/README.md)按显示开关和 `vop_mmu` 是否就绪决定。

表面内容由 CDD 或 dwm 填写。本模块不读写像素 `[推断]`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/alloc.c` | `RkgDxgkGetStandardAllocationDriverData`、`RkgStdBytesPerPixel`、`RkgStdLogReject`、`RKG_STD_ALLOC_PRIV`、`RKG_ALLOC` 的标准分配字段 |
| `driver/stdalloc.h` | 纯逻辑：受理判定、行距与大小 `RkgStdPlan`，跨适配器的识别 `RkgStdIsCrossAdapter`、`RkgStdIsCrossAdapterHeap`；主机单测编同一份 |
| `driver/ddi.c` | 挂表项与日志包装 `RkgLogGetStandardAllocationDriverData` |
| `driver/rk3588gpu_wddm.h` | 私有数据开头复用的 `RKG_ALLOC_PRIV2` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

被 dxgkrnl 调用：调用者是显示栈，在创建标准分配之前问私有数据。被 `CreateAllocation` 依赖：私有数据由本模块写出，那边按 `StdMagic` 识别并记录表面描述。被 `DescribeAllocation` 依赖：`StdType` 非 0 时回宽高格式。

依赖 WDK 的 `D3DKMDT_STANDARDALLOCATION_*`、`D3DKMDT_GDISURFACETYPE` 与 `D3DDDIFORMAT` 枚举 `[SDK: d3dkmdt.h:1274-1402]`。依赖[分配与共享](../allocations/README.md)的 `RKG_ALLOC_PRIV2` 布局，把它作为私有数据的前 48 B。

## 系统行为

- dxgkrnl 先问私有数据大小，再带缓冲问内容，随后把同一份数据原样传给 `DxgkDdiCreateAllocation`。规则见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。
- 开发板实测只在类型 2（影子表面）观察到 `CreateAllocation` 带 `Flags.Resource = 1`，日志行因此带 `(resource)`。类型 1、3、4 的创建标志未验证。
- `PermanentSysMem = 0` 的条件是 `Flags.Resource` 非 0，或主表面实际进光圈段；其余分配报 1。类型 2 的创建行带 `(resource)`，与公式一致。

## 已知问题

| 现象 | 原因 | 处理 |
|---|---|---|
| `W x4b: GetStandardAllocationDriverData #1 type 2 1920x1080 fmt 21 gdi type 0 -> 0xc00000bb (stub)`，随后 dwm 在 `dwmcore` 抛 `0x889800b0` | 该 DDI 曾是桩，回 `STATUS_NOT_SUPPORTED` | 已实做类型 1～4 |
| `GetStandardAllocationDriverData … -> 0xc00000bb`，`gdi type 5` | GDI 表面要求 `EXISTINGSYSMEM` 后备 | 本驱动不支持。调用方改用其他子类型 |
| `GetStandardAllocationDriverData … -> 0xc000000d` | 宽或高为 0、超过 16384，或格式的每像素字节数不认识；跨适配器堆的高不是 1、宽不是页的整数倍 | 读同一时刻的 `std alloc query … rejected` 行，它写出字段与取值；格式表见 [reference.md](reference.md#格式与每像素字节) |
| `GetStandardAllocationDriverData #1 type 4 65536x1 fmt 0 gdi type 7 -> 0xc000000d`，D3D12 的 `OpenExistingHeapFromAddress` 回 `E_INVALIDARG` | 跨适配器堆曾按普通 GDI 表面核对（宽上限 16384、格式 0 没有每像素字节数） | 已按跨适配器堆受理 |

## 本目录的文件

- [design.md](design.md)：私有数据布局、调用流程、各类型的字段、并发规则、设计选择。
- [reference.md](reference.md)：DDI 契约、私有数据布局、类型与格式表、返回码、日志。
- [testing.md](testing.md)：开发板判据与验证记录。
