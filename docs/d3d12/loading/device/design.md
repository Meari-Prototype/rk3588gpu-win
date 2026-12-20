# 设备创建与销毁的设计

本文件写设备对象、私有内存的大小、校验、创建与销毁流程、整台设备连同队列与管线状态的建拆次序、回调版本与设计选择。接口与日志行见 [reference.md](reference.md)。

## 概述

D3D12 运行时在一个适配器上建设备时，先调用 `pfnCalcPrivateDeviceSize` 查询设备私有内存的大小，分配后把内存经 `pfnCreateDevice` 的 `hDrvDevice.pDrvPrivate` 交给驱动。驱动把设备对象就地构造在这块内存里，记下运行时句柄、版本与标志，复制两张运行时回调表，保存运行时要求在设备上预留的 GPU 地址范围，然后按次序建 PanVK 一侧的五个对象与一步内部绑定布局：kmod 设备、内部 PanVK 实例、内部物理设备、内部逻辑设备，在逻辑设备的地址分配器里预留运行时要求的地址范围，再分配设备级的零顶点缓冲，最后在逻辑设备上建内部着色器的四套绑定布局；之后选架构函数表、定着色器模型并核对四项能力。销毁时按相反次序拆除：先拆绑定布局，再拆逻辑设备（连同零顶点缓冲）、物理设备、实例与 kmod 设备；写一行五类未释放计数，收尾后台处理与着色器缓存，释放保留地址范围的两个数组，存活设备数减一。两段流程的逐条次序见"创建流程"与"销毁流程"。

两段流程的分工：本模块负责设备对象、校验、回调表与保留地址范围的处理，以及两段流程的次序、失败行的步号与步名；六步每一步怎样建、五条逆操作各自拆什么、kmod 设备与内部 PanVK 对象的所有权，归[内部设备](../../backend/device-mode/design.md)（`D12-PVK-DEV`）。设备建好之后即使运行时先关闭适配器，设备也不受影响：设备持有适配器对象的一个引用，见"设备对象"。

## 设备对象

`struct d3d12_device` 定义在 `d3d12_device.h`，对适配器入口之外不透明（适配器入口只调三个函数）。

| 字段 | 内容 | 来源 |
|---|---|---|
| `hRTDevice` | 运行时的设备句柄 | `D3D12DDIARG_CREATEDEVICE_0109` |
| `interface`、`version` | 运行时选择的接口号与构建号 | 同上 |
| `ddi_build` | 所选档的 DDI 构建号 | `Interface` 与 `Version` 在[版本档表](../versions/design.md)里查得的一档 |
| `flags` | `D3D12DDI_CREATE_DEVICE_FLAGS` | 同上 |
| `adapter` | 所属适配器对象的指针；设备存活期间持有该对象的一个引用，建命令列表时经它取命令列表表句柄 | `pfnCreateDevice` 的适配器句柄 |
| `kt_callbacks` | `D3DDDI_DEVICECALLBACKS` 的副本 | `pArgs->pKTCallbacks` |
| `um_callbacks` | `D3D12DDI_CORELAYER_DEVICECALLBACKS_0062` 的副本（0062、0112、0116 三版的前缀） | `pArgs->p12UMCallbacks_0062` |
| `create_native_fence_cb`、`open_native_fence_cb` | 0112、0116 两版核心层回调的尾项 `pfnCreateNativeFenceCb` 与 `pfnOpenNativeFenceCb`，只记下、本驱动不调用；0110、0111 档为 NULL | `pArgs->p12UMCallbacks_0112`、`p12UMCallbacks_0116`，按版本档表里该档的回调版本取 |
| `reserve_ranges`、`num_reserve_ranges` | 保留地址范围的副本与条数 | `pArgs->pReserveRanges`、`pArgs->NumReserveRanges` |
| `merged_reserve_ranges`、`num_merged_reserve_ranges` | 取整、裁剪与合并之后实际交去预留的范围与条数；数组按输入条数一次分配 | 内部逻辑设备建成之后、绑定布局之前由 `d3d12_resource_merge_reserved_ranges` 算出，见"创建流程"第 6 步 |
| `va_map` | GPU 地址到缓冲的查找表 | 建设备时 `d3d12_va_map_init`，见 [GPU 地址的设计](../../memory/gpu-va/design.md#查找表) |
| `arch_funcs` | 按 GPU 架构选出的函数表 | 各步建成之后按内核报的 GPU 号选，见[静态链接](../../backend/static-link/design.md)的"建设备时选表" |
| `backend` | 设备后端表 | 编译期按这一档是否编 PanVK 设备后端决定，建设备时存入；为空时建设备失败 |
| `kmod_device`、`xport_ctx` | kmod 设备与 D3D12 回调传输的传输上下文 | 建设备的第 1 步 |
| `instance` | 内部 PanVK 实例 | 第 2 步 |
| `physical_device` | 内部物理设备 | 第 3 步 |
| `logical_device` | 内部逻辑设备 | 第 4 步 |
| `live` | 分配、上下文、同步对象、着色器与管线状态五类未释放计数 | 创建这类对象的模块经 `d3d12_device_live_add` 与 `d3d12_device_live_remove` 增减 |

- 设备建成后持有适配器对象的一个引用（适配器入口的 `pfnCreateDevice` 加、`pfnDestroyDevice` 放，见[适配器入口](../adapter/design.md)的"适配器对象的生存期"）。运行时在 `pfnDestroyDevice` 之前就调用 `pfnCloseAdapter`，适配器对象留到最后一台设备销毁时释放；建命令列表时经 `d3d12_adapter_command_list_table` 取适配器在填表时记下的命令列表表句柄（[命令列表](../../commands/command-lists/design.md)的"列表对象的生命周期"）。关闭行写出进程内存活的设备数与设备引用数，用于核对这一次序。
- 两张回调表复制进设备对象，在建设备的第 1 步与运行时的适配器句柄（取自适配器对象）、设备句柄及适配器回调表一并交给 kmod 设备的建立入口：内核调用经 D3D12 回调传输取用这几张表，两套回调各管哪些项见[D3D12 回调传输](../../backend/transport/README.md)。
- 六步建出的对象与传输上下文的所有权，以及销毁时各自的逆操作，见[内部设备](../../backend/device-mode/design.md)的"建拆次序与所有权"。

## 私有内存的大小

`pfnCalcPrivateDeviceSize` 返回 `sizeof(struct d3d12_device)`。建设备时本模块在私有内存之外只另分配两块堆内存：保留地址范围的副本与合并后的数组（见"创建流程"第 5 条）。

- `pArgs` 为空时写一行错误行并返回 0：返回值类型装不下 HRESULT，0 让运行时当作失败。
- `Interface` 与 `Version` 不在版本档表里时只写一行取值，不拒绝：返回值装不下错误码，由随后的 `pfnCreateDevice` 拒绝。适配器入口在这一次调用里也查表记档，但不改变返回值。
- `Flags` 不影响大小。

## 报告的版本与两张回调表

| 项 | 值 | 依据 |
|---|---|---|
| 版本档表报告的版本 | 九档：`D3D12DDI_SUPPORTED_0118` 至 `_0110`，逐档的取值、核心表大小与回调版本见[版本协商](../versions/design.md)；开发板实测的运行时选的是 `0x006E0000`（0110） | [版本协商](../versions/design.md) |
| 运行时传入的 `Interface` | `D3D12DDI_INTERFACE_VERSION_R8` = `0xC0050`（786512） | 开发板实测；[SDK: um/d3d12umddi.h:10148-10149] |
| 运行时传入的 `Version` | `0x006E0000`（7208960），即构建号 110 左移 16 位 | 开发板实测；[SDK: um/d3d12umddi.h:13656] |
| `pArgs->Flags` | 0 | 开发板实测 |

- 运行时把 64 位版本值拆成两个 `UINT`：高 32 位是接口号，低 32 位是构建号左移 16 位。本模块用 `d3d12_ddi_version_find(Interface, Version)` 查[版本档表](../versions/design.md)（`d3d12_ddi_version.c`）：查得到时把构建号记进 `dev->ddi_build`，查不到时拒绝。`d3d12_device.h` 里不再有固定的版本常量。
- 参数结构：协商到 0110 时运行时传 0109 版 `D3D12DDIARG_CREATEDEVICE_0109`，保留地址范围在尾部 [SDK: um/d3d12umddi.h:13618-13636]。适配器函数表里的 `pfnCreateDevice` 是版本无关的 0003 签名 [SDK: um/d3d12umddi.h:2677]，0109 版在原 0003 版尾部追加 `pReserveRanges` 与 `NumReserveRanges`，前缀一致 [SDK: um/d3d12umddi.h:2655-2670、:13618-13636]。适配器入口把参数指针转成 0109 版交给本模块；版本不在表里时先返回 `E_INVALIDARG`，不读尾部字段。
- 内核回调 `pKTCallbacks` 是 `D3DDDI_DEVICECALLBACKS`，与 D3D10/11 相同 [SDK: um/d3dumddi.h:4499-4586]。
- 核心层回调按版本档表里该档的回调版本取：0109 的参数结构里，联合体列出 0003、0022、0050、0062、0112、0116 六版 [SDK: um/d3d12umddi.h:13785-13787]。0062 定义在 Release 6 Build rev 2 一段 [SDK: um/d3d12umddi.h:8759-8800]，0112 与 0116 是它加尾项（0112 加 `pfnCreateNativeFenceCb` [SDK: um/d3d12umddi.h:14294-14342]，0116 再加 `pfnOpenNativeFenceCb` [SDK: um/d3d12umddi.h:14926-14975]）。三版是前缀加尾项的关系，因此一律按 `p12UMCallbacks_0062` 的前缀复制；前缀逐项相同由 `d3d12_device.c` 的两条 `_Static_assert`（`offsetof(_0112, pfnCreateNativeFenceCb) == sizeof(_0062)`、`offsetof(_0116, pfnOpenNativeFenceCb) == sizeof(_0112)`）保证。档不低于 0112 时另记 `create_native_fence_cb`、不低于 0116 时另记 `open_native_fence_cb`：两项只记下，本驱动不调用（原生栅栏没有实现，[版本协商的设计](../versions/design.md)的"0112 档的建栅栏入口与 1093"）。0110、0111 档的回调表只有 18 项，两个字段保持 NULL：按档判断，不读表外的项。

## 校验

`pfnCreateDevice` 按下列次序校验，任一项不成立时写一行列出对象、字段与取值，返回 `E_INVALIDARG`。每行的原因各自只写第一次，之后只计数。

| 次序 | 条件 | 日志里的字段 |
|---|---|---|
| 1 | `pArgs` 非空 | `pArgs is NULL` |
| 2 | `pArgs->hDrvDevice.pDrvPrivate` 非空 | `pArgs->hDrvDevice.pDrvPrivate is NULL` |
| 3 | `Interface` 与 `Version` 在版本档表里 | `Interface=0x<8 位> Version=0x<8 位> is not in the reported version table` |
| 4 | `pArgs->pKTCallbacks` 非空 | `pArgs->pKTCallbacks is NULL` |
| 5 | `pArgs->p12UMCallbacks_0062` 非空 | `pArgs->p12UMCallbacks_0062 is NULL` |
| 6 | `NumReserveRanges` 为 0，或 `pReserveRanges` 非空 | `pArgs->pReserveRanges is NULL but pArgs->NumReserveRanges=<条数>` |

- `Flags` 不在拒绝条件里。头文件的已知位是 `NONE`(0)、`DISABLE_IMPLICIT_MGPU`(1)、`DEBUGGABLE`(2) [SDK: um/d3d12umddi.h:2587-2592]；位图里有其它位时写一行 `unknown flags` 与已知位的掩码，继续建设备。以后新增的位不应让设备无法创建。
- 保留地址范围的两个数组（副本与合并后的数组）分配失败不算校验失败：写一行错误行（条数与字节数），释放已分配的那一个，返回 `E_OUTOFMEMORY`。此时不增加存活设备数。

## 创建流程

1. 校验（上一节）。
2. 把设备对象就地清零并构造在 `pArgs->hDrvDevice.pDrvPrivate`：运行时句柄、`Interface`、`Version`、所选档的构建号 `ddi_build`、`Flags`、适配器标识。
3. 复制两张回调表：`kt_callbacks = *pArgs->pKTCallbacks`，`um_callbacks = *pArgs->p12UMCallbacks_0062`；档不低于 0112 时另记 `create_native_fence_cb`，不低于 0116 时另记 `open_native_fence_cb`（上一节）。
4. 初始化 GPU 地址的查找表 `va_map`（`d3d12_va_map_init`）：在任何缓冲能建出来之前，见 [GPU 地址的设计](../../memory/gpu-va/design.md#查找表)。
5. `NumReserveRanges` 大于 0 时，在堆上分配同样条数的副本，复制运行时给的数组；再按同样条数分配合并后的数组（合并后的条数不超过输入条数）。两块之一分配失败时返回 `E_OUTOFMEMORY`（上一节末）。随后逐条写一行起点与大小。
6. 取设备后端表存进 `backend`，按步表 `steps[]` 的七项建 PanVK 一侧的五个对象与第六步的内部绑定布局：kmod 设备、内部 PanVK 实例、内部物理设备、内部逻辑设备、`NumReserveRanges` 大于 0 时的预留（第 10 步）、设备级零顶点缓冲、四套描述符集布局。每一步怎样建与所有权见[内部设备](../../backend/device-mode/design.md)；这一档没有编 PanVK 设备后端（`backend` 为空）时写一行原因，返回 `E_FAIL`。预留排在逻辑设备之后是因为地址分配器在那一步才存在；零顶点缓冲与绑定布局两步都排在它之后，因为它们都要从分配器取地址，预留晚于它们就会撞上已经分出去的地址。零顶点缓冲只取一块 64 字节的缓冲，拆的时候随逻辑设备那一步一起收回。建成之后运行时要求的地址必须真的留空，占不住时建设备失败（第 10 步）。
7. 各步都建成之后写一行 GPU 参数：GPU 号、变体号、计算核心掩码、L2 切片数与 GPU 地址位数，取自哪里见[内部设备](../../backend/device-mode/design.md)的"建成之后的一行 GPU 参数"。
8. 按内核报的 GPU 号选架构函数表存进 `arch_funcs` 并写一行选中的架构号，取法见[静态链接](../../backend/static-link/design.md)的"建设备时选表"。内部设备没有报出 GPU 参数、或 GPU 号换算出的架构没有编表时，写一行原因（GPU 号与架构号），按相反次序拆掉已建成的步，返回 `E_FAIL`：缓冲描述符、采样器描述符的编码与 2 倍采样的判定都依赖这张表。
9. 定着色器模型（`d3d12_device_resolve_shader_model`，见[着色器模型报告的参考](../../sm6/sm-caps/reference.md#日志行)），再把适配器回答的四项能力与内部逻辑设备核对一次：视口号与层号的输出、视图实例化、重心坐标（见[能力回答的参考](../caps/reference.md#日志行)），以及按功能级逐项判定用的几项能力（见[功能等级的参考](../feature-level-11-1/reference.md#日志行)）。判定不成或不一致时各写一行原因，不使建设备失败。
10. `NumReserveRanges` 大于 0 时预留地址（第 6 步里的那一步，`d3d12_device_reserve_ranges`）：每条先按 64 KiB 向外取整，再与内部逻辑设备的 GPU 地址堆求交集，按起点排序并合并重叠与相邻的，结果写进合并后的数组；被丢弃的条数每次写一行，第一条被丢弃的原因带原范围写一次。然后把合并后的范围逐条交给内部逻辑设备的地址分配器预留，写一行汇总：请求的条数、合并后的条数、预留成功的条数与失败的条数。后端没有报出地址堆时只取整、排序与合并，写一行原因，裁剪留给后端预留时进行。做法见 [GPU 地址的设计](../../memory/gpu-va/design.md#取整、裁剪与合并)。**有一条占不住即建设备失败**：那一条写一行（起点与大小），汇总行末尾写 `return E_INVALIDARG (0x80070057)`，随后按失败行把已建成的步按相反次序拆掉。理由：运行时交下这些范围就是要驱动把这段地址留空给重放类工具，留不住时照旧建成会让它按原地址放下的资源撞上之后分出去的地址，而且应用看不到任何错误；返回码按"这段地址给不了"的性质取 `E_INVALIDARG`，与建堆取不到地址时同一取法（主机内存不足才是 `E_OUTOFMEMORY`）。
11. 存活设备数加一，建后台处理的状态（`d3d12_bgp_init`，见[后台处理](../background/README.md)），写一行关键行：设备地址、运行时句柄、版本、标志、保留范围条数、四个对象（kmod 设备、实例、物理设备与逻辑设备）的地址、存活设备数，行末写出核心层回调的版本与两个原生栅栏回调（0110、0111 档是 `corelayer callbacks 62`，0112～0115 档是 112，0116～0118 档是 116）。返回 `S_OK`。

- 建设备的第 1 步经运行时的设备回调建 kmod 设备（D3D12 回调传输），其余五步在 PanVK 一侧完成。后端那六步全部经设备后端表调用（`struct d3d12_device_backend`），本模块只管次序、拆除与日志；预留那一步是本模块自己的函数（`d3d12_device_reserve_ranges`），经后端表的 `address_range` 与 `address_reserve` 两项落到内部逻辑设备上。
- 第六步建出的四套内部绑定布局不进 `struct d3d12_device`：四个布局句柄由 `d3d12_shader_panvk.c` 按设备对象指针登记，拆设备的最前面收回（见[内部设备](../../backend/device-mode/design.md)的"建拆次序与所有权"）。
- 七步（后端六步加预留那一步）的步名与建立次序在 `d3d12_device.c` 的步表 `steps[]` 里；拆除次序在同一文件的 `d3d12_device_teardown_panvk`，增删一步要同时改两处。预留那一步没有逆操作：占住的地址归内部的地址分配器，随逻辑设备销毁一并归还；零顶点缓冲那一步也没有单独一项，它归逻辑设备所有，拆逻辑设备时先拆它。
- 任一步失败时，写一行失败行（步号、步名、返回码、此前建成的步名），按相反次序拆掉已建成的步，释放保留地址范围的副本与合并后的数组，返回该步折算的 `HRESULT`（内存不足 `E_OUTOFMEMORY`，其余 `E_FAIL`；预留占不住是 `E_INVALIDARG`，它不是后端折算的码，见第 10 步）。失败行的原文与收尾的细节见[内部设备](../../backend/device-mode/design.md)的"失败收尾"。
- 保留地址范围复制到驱动自己的内存：运行时给的数组只在调用期间有效 [推断]，设备此后可能被多个模块查询这些范围。

## 销毁流程

1. 句柄为空时写一行错误行，返回，不改变存活设备数。
2. 写一行拆除行：四个对象的地址。
3. 销毁内部计算着色器（`d3d12_internal_shaders_destroy`，见[派发的设计](../../commands/dispatch/design.md#D12-CMD-DISP-ISH%20内部计算着色器)）：它们建在内部逻辑设备上，先于 PanVK 一侧拆除，不计入第 6 条的五类计数。
4. 摘下保留资源残留的零页绑定（`d3d12_reserved_device_finish`，见[保留资源的设计](../../tiled/reserved/design.md#零页)）：正常路径上已在各自的 `pfnDestroyHeapAndResource` 里摘下，仍有残留时摘下、不绑定，写一行个数。
5. 先拆内部绑定布局，再按与建立相反的次序拆 PanVK 一侧的五个对象（逻辑设备那一步先拆它的零顶点缓冲）。五条逆操作的次序、各自拆什么与所有权见[内部设备](../../backend/device-mode/design.md)的"建拆次序与所有权"；失败路径与正常销毁共用同一个拆除函数。随后拆 GPU 地址的查找表（`d3d12_va_map_destroy`）。
6. 写一行五类未释放计数：分配、上下文、同步对象、着色器与管线状态，五项都应为 0。计什么与由谁增减见[内部设备](../../backend/device-mode/design.md)的"五类未释放计数"。
7. 收尾后台处理（`d3d12_bgp_finish`，见[后台处理](../background/README.md)），再写着色器缓存的计数汇总（`d3d12_shader_cache_finish`：这台设备有过缓存活动才写一行，见[着色器缓存](../../cache/shader-cache/README.md)）。
8. 释放描述符堆 GPU 句柄序号的回收表（见[描述符堆的设计](../../binding/descriptor-heaps/design.md#两种句柄)），再释放保留地址范围的合并后数组与副本。
9. 设备的移除标志置位过时，写一行已移除设备的汇总（第一次置位的地方与返回码、丢弃的批数与没再报出的次数），见[设备移除与恢复的参考](../../integration/device-removed/reference.md#日志行)。
10. 存活设备数减一，写一行关键行：设备地址与存活设备数。

- 设备对象所在的私有内存由运行时管理，销毁时不释放、不清零。

## 整台设备的建拆次序

设备建成之后，运行时还在这台设备上建命令队列、栅栏、着色器对象与管线状态。命令队列建在第 4 步的内部逻辑设备上，管线状态在同一台逻辑设备上用第 5 步的四套布局编译，因此它们的建拆夹在 `pfnCreateDevice` 与 `pfnDestroyDevice` 之间：

1. `pfnCreateDevice`：创建流程的第 1～11 条；PanVK 一侧依次建 kmod 设备、内部 PanVK 实例、内部物理设备、内部逻辑设备（建时 0 个队列）与内部绑定布局。
2. 子对象的建立：`pfnCreateCommandQueue` 在内部逻辑设备上建一条 PanVK GPU 队列与它的完成时间线（上下文与同步对象各计一）；`pfnCreateFence` 只保存参数（同步对象计一）；`pfnCreateComputeShader` 只复制代码（着色器计一）；`pfnCreatePipelineState` 在内部逻辑设备上编译（管线状态计一）。
3. 子对象的拆除：`pfnDestroyPipelineState` 交回编出的 PanVK 着色器对象；`pfnDestroyShader`；`pfnDestroyCommandQueue` 先 CPU 等到最后一个提交点，再拆 PanVK GPU 队列与完成时间线；`pfnDestroyFence`。各自把计数减回。
4. `pfnDestroyDevice`：销毁流程的第 1～10 条；PanVK 一侧依次拆内部绑定布局、内部逻辑设备、内部物理设备（连同 kmod 设备）、内部 PanVK 实例与传输上下文，再写五类未释放计数。

- 第 3 条的对象要在 `pfnDestroyDevice` 之前拆掉：PanVK 拆逻辑设备时看不到 D3D12 建的队列，管线状态持有的着色器对象也建在那台逻辑设备上。到拆设备时还没有拆的，计数行里对应的一项不为 0。
- 每一步拆什么、计数由谁增减见[内部设备](../../backend/device-mode/design.md)的"设备的完整建拆次序"与"五类未释放计数"。

## 存活设备数

- 进程内一个 `volatile LONG` 计数，建设备成功加一、销毁减一，取值为进程内存活的设备数。
- 计数用 `InterlockedIncrement` 与 `InterlockedDecrement`：运行时可能从多个线程建删设备 [推断]。
- `pfnCloseAdapter` 的关闭行写出这个数。适配器先于设备关闭时，关闭行仍能给出当时存活的设备数。

## 并发

- 设备对象只由所属设备访问；创建与销毁由运行时按设备的生命周期串行调用 [推断]。
- 只为存活设备数加锁（Interlocked）；不另设锁。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 设备对象就地构造在 `hDrvDevice.pDrvPrivate` | 运行时按 `pfnCalcPrivateDeviceSize` 的返回值分配这块内存并在建设备时传回；就地构造不需要另一次分配，设备句柄直接指向它 | 另在堆上分配设备对象，句柄指向堆 | [SDK: um/d3d12umddi.h:13618-13636]、`[推断]` |
| 保留地址范围复制到堆上 | 运行时给的数组只在调用期间有效 [推断]；复制后设备可以长期查询 | 只记指针，不复制 | `[推断]` |
| 未知的 `Flags` 位只写一行，不拒绝 | 以后的头文件可能新增位，运行时传下来时提前拒绝会让设备无法创建 | 按未知位拒绝 | [SDK: um/d3d12umddi.h:2587-2592] |
| 版本不符在 `pfnCalcPrivateDeviceSize` 只写取值，在 `pfnCreateDevice` 拒绝 | `SIZE_T` 装不下错误码；建设备的返回值能表达 `E_INVALIDARG` | 两处都拒绝（前一处的返回值无法表达） | `[推断]` |
| 设备持有适配器对象的一个引用，建命令列表时经它取命令列表表句柄 | 运行时每次 `D3D12CreateDevice` 结束时就调用 `pfnCloseAdapter`，设备此后仍建命令列表；适配器在填表时记下的命令列表表句柄是设备必须取的数据（[命令列表](../../commands/command-lists/design.md)的"列表对象的生命周期"），填表在建设备之后，建设备时拷不到 | `CloseAdapter` 直接释放适配器、设备读已释放的对象；把表句柄写进进程级变量（多适配器时不对） | [适配器入口的平台事实](../adapter/platform.md)、[SDK: um/d3d12umddi.h:2554] |
| 核心层回调只记下两个原生栅栏回调，不调用 | 原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现；能力 1093 也报告不支持。记下是为了详细行里能核对运行时交来的表 | 按档调用这两个回调建原生栅栏 | [SDK: um/d3d12umddi.h:14100-14104、:14294-14342] |
| 选不到架构函数表时建设备失败 | 描述符编码依赖这张表，没有表时设备建出来也无法写描述符 | 写一行说明后继续建设备 | [静态链接](../../backend/static-link/design.md) |
| 预留地址范围占不住时建设备失败 | 这些范围是运行时要求驱动留空的地址，留给重放类工具按原地址放资源；留不住时照旧建成会让那些资源撞上之后分出去的地址，而应用拿到的是一次成功的 `CreateDevice`、什么也看不出来 | 只写一行日志、设备照建（地址回避没生效也看不出来） | [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:185]、`[推断]` |
| 预留排在内部逻辑设备之后、零顶点缓冲与内部绑定布局之前 | 地址分配器的存在与内部分配都从那一步开始：零顶点缓冲紧跟预留之后单独一步取地址，绑定布局那一步也可能取地址；预留晚于它们就会撞上已经分出去的地址 | 全部步建成之后（按原先的次序）再预留 | [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:185]（“must immediately reserve them”） |
