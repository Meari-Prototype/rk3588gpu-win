---
id: D11-UAV-CNT
title: 计数器
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavCounterPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavCounterPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
---
# 计数器

隐藏计数缓冲的初值、追加与消费计数，以及 `CopyStructureCount`。

## 职责

- 负责：建视图时把隐藏计数缓冲的初值写成 0。
- 负责：把绑定参数里的初始计数写进隐藏计数缓冲；`0xFFFFFFFF`（API 的 -1）表示保持当前值。
- 负责：`pfnCopyStructureCount` 把隐藏计数缓冲的 4 字节拷到目的缓冲的对齐偏移 `[SDK: um/d3d10umddi.h:2380]`。
- 不负责：分配隐藏计数缓冲，归[视图对象](../views/README.md)（`D11-UAV-VIEW`）。
- 不负责：追加与消费指令的翻译，归[可读写资源的写入与原子](../../sm5/uav-store-atomic/README.md)（`D11-SM5-UATOM`）。
- 不负责：绑定时把计数缓冲放进着色器缓冲槽，归[绑定](../binding/README.md)（`D11-UAV-BIND`）。

## 计数在哪里

隐藏计数缓冲是一个 4 字节的 `R8_UINT` 缓冲，偏移 0 起一个 32 位小端计数，绑成着色器缓冲的紧排槽（槽位约定第 3 条）。槽号不取 D3D 的 `u#`：翻译按程序次序给每个用到追加或消耗的 `u#` 分一个槽 0、1、2……，映射表（64 项，未用为 `0xFF`）随翻译结果存在着色器对象上，绑定侧按它绑。缓冲的分配、绑定与数据布局见[视图对象](../views/README.md)的"隐藏计数缓冲"一节。

- 一个着色器最多 32 个计数器（着色器缓冲槽只有 32 个）。第 33 个使建着色器失败，原因写着色器类型、`u#` 与上限，见[可读写资源的写入与原子](../../sm5/uav-store-atomic/design.md)的"计数器"。
- 换着色器时按新着色器映射表重绑计数缓冲，换视图时图像与计数一起重绑；映射表里没有对应视图的槽与上一张表多出来的槽都绑空。做法见[绑定](../binding/README.md)。

计数属于视图，不属于资源。同一个缓冲上建的两个视图（例如追加视图与消费视图）各有一块计数，互不影响。探针 `uav_append` 就按这个规则用两个视图：追加视图累计到 64，消费视图在绑定前显式把它的计数摆到 64。

## 初值

| 时机 | 写入的值 |
|---|---|
| 建视图 | 0 |
| 绑定，初始计数数组为空 | 不写，保持当前值 |
| 绑定，某槽是 `0xFFFFFFFF` | 不写，保持当前值 |
| 绑定，别的值 | 该值 |

- 初值必须是 0。D3D11 的追加与消费视图从 0 号元素起算，运行时允许应用第一次就以空数组绑定，那时驱动不能沿用未初始化的显存。电脑上实测过不写初值时 `CopyStructureCount` 读回 `0x3f198040` 一类的残留值。
- 初值在建设备的上下文里写：有 `clear_buffer` 就调用它，没有就映射写 4 字节。新分配的缓冲没有未完成的批，映射写是安全的。
- 绑定时的初始计数是绑定参数，不是视图参数 `[SDK: um/d3d10umddi.h:2340-2341]`。判法与写路径见[绑定](../binding/README.md)的"初始计数怎么写"。

## CopyStructureCount

入口参数：设备、目的资源、目的缓冲里的字节偏移 `DstAlignedByteOffset`、源视图 `[SDK: um/d3d10umddi.h:2380]`。

| 项 | 规则 |
|---|---|
| 拷贝长度 | 4 字节（一个 32 位计数） |
| 源 | 视图隐藏计数缓冲的偏移 0 |
| 目的 | 目的缓冲的 `DstAlignedByteOffset` 起 4 字节，其余字节不动 |
| 目的资源 | 必须是缓冲；句柄必须是活着的资源 |
| 偏移 | 必须是 4 的倍数 |
| 范围 | 从偏移起要有完整的 4 字节，否则越界 |
| 源视图 | 必须是活着的视图，且带追加或计数标志（有隐藏计数缓冲） |

- 遵守谓词：设了谓词且谓词为假时不拷，入口开头调 `Query.cpp` 的 `CheckPredicate`（同两个清除入口）`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:17834-17846]`。
- 目的缓冲的偏移与范围由纯函数判定（`UavCounterPolicy.h`）：对齐先于范围，既不对齐又越界的偏移按对齐拒绝。
- 拷贝在命令流里做：调 `pipe->resource_copy_region`，把隐藏计数缓冲偏移 0 起的 4 字节拷到目的缓冲的偏移处。拷贝排在此前的派发之后，不拆批，也不等 GPU 执行完。panfrost 的缓冲区域拷贝在 GPU 上执行，不看格式。
- 隐藏计数缓冲按 `R8_UINT` 建，与前端建的缓冲格式相同。gallium 的区域拷贝要求两边的格式块字节数相同 `[参考: src/gallium/auxiliary/util/u_surface.c:269-270]`，软件屏采用这条通用回退时也成立。
- 目的缓冲里 4 字节以外的内容不变。探针 `uav_append` 在同一个 16 字节（4 个字）缓冲的偏移 0 与 4 各拷一次，前后的哨兵字逐位比对一致。

## 追加与消费

计数是"下一个要分配或消耗的元素下标"。

| 指令 | 对计数的作用 | 返回值 |
|---|---|---|
| `imm_atomic_alloc` | 加 1 | 加之前的值 |
| `imm_atomic_consume` | 减 1 | 减之后的值 |

两条指令由翻译侧译成对着色器缓冲槽的原子加减（`atomic_op = iadd`，增减量为 1 与 -1），见[可读写资源的写入与原子](../../sm5/uav-store-atomic/README.md)。因此 `CopyStructureCount` 拷出的值就是已经追加、未消耗的元素个数。

## 拒绝

入口是 void，回不了错；不成立的调用只写一行原因、不做事。每个原因一个限频计数器：前 3 次全打，之后每 1024 次一行。

| 原因 | 判定 | 日志字段 |
|---|---|---|
| 目的句柄不是活缓冲 | 句柄为空、资源为空，或不是缓冲 | `hDst`、`offset` |
| 源视图不活 | 句柄为空，或建视图失败留下的空对象 | `hSrcView`、`hasCounter=0` |
| 没有隐藏计数缓冲 | 视图没带追加或计数标志 | `hSrcView`、`hasCounter=0` |
| 偏移不对齐 | `DstAlignedByteOffset` 不是 4 的倍数 | `offset`、`dstBytes` |
| 越界 | 偏移 + 4 超出目的缓冲 | `offset`、`dstBytes` |

```
CopyStructureCount #1: REJECT hDst=000001F4A2B3C4D0 dstBytes=16 offset=2 hSrcView=000001F4A2B3C5A0 hasCounter=1: DstAlignedByteOffset is not a multiple of 4
CopyStructureCount #1: REJECT hDst=000001F4A2B3C4D0 dstBytes=16 offset=16 hSrcView=000001F4A2B3C5A0 hasCounter=1: DstAlignedByteOffset + 4 extends beyond the destination buffer
```

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Uav.cpp` | `UavCreateCounterBuffer`（分配并写初值）、`UavWriteInitialCount`、`UavBindCounterSlots`、`CopyStructureCount` 与它的拒绝日志 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/UavCounterPolicy.h` | 纯逻辑：目的偏移的对齐与范围判定、源侧固定范围 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/UavCounterPolicy_test.cpp` | 上者的 PC 单测 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/State.h` | `UnorderedAccessView` 的 `counter` 字段 |

## 测试

- PC 单测 `d3d10umd_uav_counter`（`src/panfrost/lib/kmod/meson.build`）：对齐（0、4、8 与 1、2、3、5～7、`0xFFFFFFFF`）、范围（恰好放下、差 4 字节、空缓冲、3 字节缓冲）、判定次序、`0xFFFFFFFF` 附近的回绕，以及目的 0～80 字节与偏移 0～80 的逐字节对核。真实取值取自探针：目的缓冲 16 字节（4 个字）拷到偏移 0 与 4（`uav_append`），8 字节拷到偏移 0 与 4（`uav_initial_count`）。
- 整链 `fl11probe -swdll <x64 DLL> -uav`：`uav_append` 与 `uav_initial_count` 通过。前者做 64 次追加、`CopyStructureCount` 读到 64，再做 64 次消耗、读到 0，消耗的结果按多重集比对；后者先以初始计数 3 派发（分配号 3、4），再以 -1 保持派发（分配号 5、6），计数读到 7。
- 同一次 `-uav` 里 `uav_typed` 的九个变体都通过（见[设计](../design.md)的"测试"一节）。
- 开发板上未验证。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->

## 术语

- 隐藏计数缓冲：视图附带的一个 4 字节缓冲，存放追加与消费计数。
- 初始计数：绑定参数里的计数起点，`0xFFFFFFFF` 表示保持当前值。
- 追加与消费：向追加附属的结构化缓冲写入或取出元素，计数随之加减。
