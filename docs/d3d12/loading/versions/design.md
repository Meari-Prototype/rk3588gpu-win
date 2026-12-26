# 版本协商的设计

本文件写版本档表、协商与开关、建设备时的核对与记档、填表按档取大小与基表转换的骨架。接口与日志行的原文见 [reference.md](reference.md)，单测与开发板上的检查见 [testing.md](testing.md)。

## 版本档表

版本档表在 `d3d12_ddi_version.c`，一档一行（`struct d3d12_ddi_build_row`）：

| 字段 | 含义 |
|---|---|
| `build` | 构建号（十进制，例如 110） |
| `supported` | 64 位版本值，高 32 位接口号、低 32 位构建号左移 16 位 |
| `core_size` | 设备核心表在该档的结构大小 |
| `command_list_size` | 命令列表表在该档的结构大小 |
| `callbacks` | 核心层回调的版本号（62 即 `D3D12DDI_CORELAYER_DEVICECALLBACKS_0062`） |

- 表的次序是从新到旧，报告按这个次序写出。
- `D3D12_DDI_BUILD_HIGHEST` 与 `D3D12_DDI_BUILD_LOWEST` 是表里最高与最低的一档；前者也是本驱动报告的 DDI 构建号的判据（着色器模型 6.9 的"不低于 0118"按它判）。
- 版本档表现在有九档，从新到旧：0118、0117、0116、0115、0114、0113、0112、0111、0110。0118 的值取 `D3D12DDI_SUPPORTED_0118`（`0x000C005000760000`）[SDK: um/d3d12umddi.h:14992]，0117 取 `D3D12DDI_SUPPORTED_0117`（`0x000C005000750000`）[SDK: um/d3d12umddi.h:14984]，0116 取 `D3D12DDI_SUPPORTED_0116`（`0x000C005000740000`）[SDK: um/d3d12umddi.h:14735]，0115 取 `D3D12DDI_SUPPORTED_0115`（`0x000C005000730000`）[SDK: um/d3d12umddi.h:14728]，0114 取 `D3D12DDI_SUPPORTED_0114`（`0x000C005000720000`）[SDK: um/d3d12umddi.h:14553]，0113 取 `D3D12DDI_SUPPORTED_0113`（`0x000C005000710000`）[SDK: um/d3d12umddi.h:14348-14349]，0112 取 `D3D12DDI_SUPPORTED_0112`（`0x000C005000700000`）[SDK: um/d3d12umddi.h:14096-14097]，0111 取 `D3D12DDI_SUPPORTED_0111`（`0x000C0050006F0000`）[SDK: um/d3d12umddi.h:13843-13845]，0110 取 `D3D12DDI_SUPPORTED_0110`（`0x000C0050006E0000`）[SDK: um/d3d12umddi.h:13656-13657]。
- 核心表：0110 档 992 字节（0109 版）、0111 与 0112 档 1000 字节（0111、0112 版）、0113～0115 档 1024 字节（0113 版）、0116～0118 档 1024 字节（0116 版，与 0113 版项数相同而第 39、40 项的原型不同）。
- 命令列表表：0110～0113 档是 `sizeof(D3D12DDI_COMMAND_LIST_FUNCS_3D_0108)`，0114 及以后各档是 `sizeof(D3D12DDI_COMMAND_LIST_FUNCS_3D_0114)`（两者在 64 位下都是 600 字节，32 位下都是 300 字节）。
- 核心层回调：0110 与 0111 档 62（0062 版），0112～0115 档 112（0112 版），0116～0118 档 116（0116 版）。
- 32 位实体上核心表的大小随指针减半，由 `sizeof` 给。加档时在表里加一行，并为该档补上相对基表的转换（同型项逐项赋值、换型项装本档的入口、新增项装新函数）。

理由：每一档都是前一档加若干项，但同一构建号区间里表的大小可能相同而原型不同（核心表 0111 与 0112 都是 1000 字节、0113 与 0116 都是 1024 字节），按 `tableSize` 识别不出版本。版本只经表判，不散落 `== D3D12DDI_SUPPORTED_0110` 一类比较。

## 协商与开关

`pfnGetSupportedVersions` 的两次调用约定不变：

1. 数组为空：把 `*puEntries` 设为应报告的个数，返回 `S_OK`。
2. 数组不够长：返回 `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`，不写数组；够长时写入并回个数。

报告的个数与值由 `d3d12_ddi_version_reported(max, out, cap)` 给出：取表里构建号不大于 `max` 的行，按表次序写出。`max` 是打开适配器时读一次的开关上限，存在适配器对象里（`ddi_max` 与 `ddi_max_forced`）。

开关 `RK_D3D12_DDI_MAX`（环境变量）取十进制构建号，例如 `0110` 或 `110`：

| 取值 | 处理 |
|---|---|
| 在最低档到最高档之间 | 报告的上限压到这一档，关键行的 `source` 写 `RK_D3D12_DDI_MAX` |
| 未设 | 上限为最高档，`source` 写 `default` |
| 不是数、空串、低于最低档、高于最高档或长于 63 个字符 | 按不设处理（上限为最高档、`source` 写 `default`），写一行原因（取值原文与接受范围；过长时只写前 32 个字符） |

- 只收全为数字、长度不超过 4 的串；不接受正负号、空白与十六进制前缀。
- 原因行按取值原文分开登记：同一非法值只写第一次，换一个值再写一行；取值过长的一类只有一个原因，只写第一次。
- 写法照能力回答的几个 `RK_D3D12_*` 开关：环境变量由 `GetEnvironmentVariableA` 读，单测经 `d3d12_ddi_version_set_test_env` 固定取值。

## 建设备时的核对与记档

运行时在 `pfnCalcPrivateDeviceSize` 与 `pfnCreateDevice` 的参数里把 64 位版本值拆成 `Interface`（高 32 位）与 `Version`（低 32 位）传回：

- 设备模块用 `d3d12_ddi_version_find(Interface, Version)` 查表。查得到时把构建号记进 `dev->ddi_build`；查不到时 `pfnCalcPrivateDeviceSize` 只写一行取值（返回值类型装不下错误码），`pfnCreateDevice` 回 `E_INVALIDARG` 并写原因。
- 适配器入口同样查一次表，把构建号记进适配器对象的 `ddi.build`，供填表用。同一适配器上前后两次不同时写一行 `adapter … DDI build: recorded … (previous …)`，取后一次；相同时不写。
- 核心层回调按表里该档的回调版本取。0062、0112、0116 三版是前缀加尾项的关系，因此一律按联合体里的 `p12UMCallbacks_0062` 复制前缀；档不低于 0112 时另记 `create_native_fence_cb`（回调表第 19 项 `pfnCreateNativeFenceCb`），不低于 0116 时另记 `open_native_fence_cb`（第 20 项 `pfnOpenNativeFenceCb`）。两项只记下，本驱动不调用；取值写进建设备的关键行 `pfnCreateDevice: device … created`（行末的 `corelayer callbacks`、`create native fence cb`、`open native fence cb` 三项；见[设备创建与销毁的设计](../device/design.md#报告的版本与两张回调表)）。前缀逐项相同由 `d3d12_device.c` 的两条 `_Static_assert` 保证。0110、0111 档的回调表只有 18 项，两个字段保持空指针。

设备对象存运行时交来的 `interface` 与 `version`，以及查表得到的 `ddi_build`；代码里没有 `Interface`/`Version` 的固定常量，版本只经版本档表判。

## 填表按档取大小

`pfnFillDDITable` 的期望大小按适配器上记下的档取：

- 设备核心表取那一行的 `core_size`，命令列表表取 `command_list_size`；0110 档即 992 与 600 字节（64 位），0111 与 0112 档都是 1000 与 600 字节，0113～0115 档都是 1024 与 600 字节（0114 与 0115 档的命令列表表是 0114 版，大小与 0108 版相同），0116～0118 档也都是 1024 与 600 字节（核心表是 0116 版）。
- 还没有建设备（`ddi.build == 0`）时按最低档 0110，并写一行 `pfnFillDDITable: fill before device creation, using 0110 layout`。开发板上没有见到"先取表后建设备"的次序；写上这一行是为了在别的运行时上能判读。
- 记下的档不在版本档表里时（不应发生）同样回到最低档。
- 命令队列表、DXGI、扩展特性、渲染通道、着色器缓存函数表（表类型 30）与七种视频表类型不随核心档变。
- 七种视频表里，设备视频表、视频处理列表表与视频编码列表表的结构随适配器记下的 VIDEO 扩展特性版本变：44 时取 0110、0106、0103 版，30 与未启用时取起点那一版；还没有启用记录时按 30 取，并写一行 `pfnFillDDITable: video table requested before the video feature is enabled, using the 0099_0 (30) layout`。其余四种视频表在两个版本下结构相同。

## 基表转换的骨架

区函数与桩都按基表填写：核心表 `D3D12DDI_DEVICE_FUNCS_CORE_0109`、命令列表表 `D3D12DDI_COMMAND_LIST_FUNCS_3D_0108`。填表入口先在局部变量的基表上填桩、调用十一个区，再按记下的档转换到运行时给的表：

- `d3d12_ddi_core_from_base` 与 `d3d12_ddi_command_list_from_base` 按档转换。0110 档的新版表就是基表，整表复制（目标表先清零）。
- 0111 档的核心表由 `d3d12_ddi_core_ver.c` 的 `d3d12_ddi_core_ver_fill_0111` 写成 0111 版：121 个同型项逐项赋值、三个换型项（第 59、60、75 项，三个建资源与分配信息入口收 `D3D12DDIARG_CREATERESOURCE_0111`）装本档的入口、第 124 项装新增的 `pfnGetTextureLayouts`。三类名单由生成脚本从两份结构计算（`d3d12_ddi_members.h` 的 `D3D12_DDI_DEVICE_CORE_0111_SAME`、`_CHANGED`、`_NEW`），名单里有而入口没写时编译失败。
- 0112 档的核心表由 `d3d12_ddi_core_ver_fill_0112` 写成 0112 版：119 个同型项逐项赋值，五个换型项里第 39、40 项的两个建栅栏入口收 `D3D12DDIARG_CREATE_FENCE_0112`，第 59、60、75 项与第 124 项的原型与 0111 版相同、装 0111 档写的入口。名单是 `D3D12_DDI_DEVICE_CORE_0112_SAME`、`_CHANGED`、`_NEW`。0116 档的两个同型栅栏入口（收 `D3D12DDIARG_CREATE_FENCE_0116`）也由这一档的函数写好。
- 0113 档的核心表由 `d3d12_ddi_core_ver_fill_0113` 写成 0113 版：119 个同型项逐项赋值，五个换型项里第 39、40 项的两个建栅栏入口装 0112 档的入口（0113 版收 `D3D12DDIARG_CREATE_FENCE_0112`），第 59、60、75 项与第 124 项装 0111 档的入口（原型与 0111 版相同），四个新增项里第 125～127 项装本档写的三个应用特定驱动状态入口。名单是 `D3D12_DDI_DEVICE_CORE_0113_SAME`、`_CHANGED`、`_NEW`。0114 与 0115 档的核心表与这一版相同，转换函数里三档共用同一个 case。
- 0116 档的核心表由 `d3d12_ddi_core_ver_fill_0116` 写成 0116 版：119 个同型项逐项赋值，五个换型项里第 39、40 项的两个建栅栏入口装本档写的入口（收 `D3D12DDIARG_CREATE_FENCE_0116`），第 59、60、75 项与第 124～127 项的原型与 0113 版相同，装前面各档写的入口。名单是 `D3D12_DDI_DEVICE_CORE_0116_SAME`、`_CHANGED`、`_NEW`。0117 与 0118 档的核心表与 0116 档相同，三档共用同一个 case；两档没有自己的表结构或入口（0117 一节只有构建号与"Power Configuration"注释，0118 只加了能力 1095 的数据结构）。
- 0114 及以后各档的命令列表表由 `d3d12_ddi_bypass_fill_0114`（`d3d12_ddi_bypass.cpp`）写成 0114 版：36 个同型项逐项复制基表，39 个换型项装应用句柄入口（函数模板按成员类型生成），新增项为 0。装表之前先调用 `d3d12_ddi_bypass_snapshot` 把本次填好的基表复制进进程内快照，入口从快照调用同一槽位的现有函数。做法见[函数表与未实现项的"应用句柄入口"](../ddi-tables/design.md#应用句柄入口)。
- 加档时在转换函数里加一个 case，并在 `d3d12_ddi_core_ver.c`（或以后的视频一侧）加一个按档写表的函数：同型项逐项赋值、换型项装本档的入口、新增项装新函数。不在 case 里的档保持目标的初值，不装错项。

区函数与各模块的现有入口因此一行不改，其它模块仍按基表的项写。

## 0111 档的三个建资源入口与 `pfnGetTextureLayouts`

`D3D12DDIARG_CREATERESOURCE_0111` 到 `CreateAtVirtualAddress` 为止与 `_0109` 逐字段相同，其后多一个 `LayoutGuid` [SDK: um/d3d12umddi.h:13568-13597、:13865-13891]。`d3d12_ddi_core_ver.c` 用 `_Static_assert` 逐字段核对偏移，并核 `sizeof(_0109) <= offsetof(_0111, LayoutGuid)`。

三个换型入口只做参数换算：

- `pfnCalcPrivateHeapAndResourceSizes`、`pfnCreateHeapAndResource`、`pfnCheckResourceAllocationInfo` 把 `_0111` 描述复制成 `_0109` 的前缀，再调基表同一槽位的现有函数；新版末尾的 `LayoutGuid` 不交给现有函数。
- `Layout == D3D12DDI_TL_GUID` 时按原因拒绝：分配信息回"无法给出"（`ResourceDataSize` 写 `UINT64_MAX`）、建立回 `E_INVALIDARG`（资源的私有内存照失败路径清零）、私有大小照现有入口对非空描述的回答（资源对象的大小）。原因行写出 `Layout=4`、`LayoutGuid` 的文本与结果，每个入口只写第一次（能力 1090 报 GUID 布局的层级为 0，运行时不应交来）。
- 基表同一槽位的函数指针由填表时交给 `d3d12_ddi_core_ver_fill_0111` 的基表取出，存在本模块的文件内静态变量：区函数装的 `pfnCalcPrivateHeapAndResourceSizes` 与 `pfnCreateHeapAndResource` 在 `d3d12_memory_area.c` 里是 static，按名调用不到（与命令列表应用句柄入口从基表快照取函数指针同一做法）。每次填 0111 档的表都写入同一组指针；运行时取得表之前不会调用这些入口。指针为空（未填表就被调用）时，三个入口按现有入口对空描述的口径拒绝并各写一行原因（成员名之后是正文 `the 0111 device core table has not been filled (the base entries are not recorded)`，`core table not filled` 是 `d3d12_log_once` 的原因键），同一入口只写第一次。

`pfnGetTextureLayouts`（新增项）一种布局也不报：`pNumGuids` 非空时写 0，`pGuids` 不读不写；被调用时写一行原因（描述指针、`Layout`、两个访问类型与 `no GUID texture layout is supported`），同一原因只写第一次。

## 0112 档的建栅栏入口与 1093

`D3D12DDIARG_CREATE_FENCE_0112` 在 `FenceType` 之后用联合体给出监视栅栏的描述（`D3D12DDI_FENCE`）或原生栅栏的建立参数 [SDK: um/d3d12umddi.h:14113-14120]；0116 版在同一联合体里再多一个打开共享原生栅栏的参数 [SDK: um/d3d12umddi.h:14739-14747]。1000 字节的 0112 核心表与 0111 表大小相同而第 39、40 项的原型不同，按档装表才能分辨两档。

- 本驱动只支持监视栅栏：能力 1093（`D3D12DDICAPS_TYPE_0112_NATIVE_FENCE_SUPPORT`）报 `NativeGpuFenceSupported=FALSE` [SDK: um/d3d12umddi.h:14100-14104]。原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现（[loading 的"对 GPU 内核驱动的要求"](../README.md)）。
- `FenceType == D3D12DDI_FENCE_TYPE_MONITORED`（0）时，两个入口把联合体里的描述按一个栅栏构造 `D3D12DDIARG_CREATE_FENCE`（`FenceCount=1`、`Fences` 指向描述），交给 `d3d12_fence.c` 现有的建栅栏与私有大小函数；监视栅栏建出的对象与 0110 档同一参数建出的对象相同。
- `NATIVE`、`OPENED_NATIVE` 与表外取值写一行原因（入口名、`FenceType` 的取值与名字、`NativeGpuFenceSupported is FALSE` 与结果），按取值各写一次。建栅栏回 `E_INVALIDARG`，并把栅栏的私有内存清零（失败路径上运行时可能仍会调 `pfnDestroyFence`）；私有大小回监视栅栏的大小（`SIZE_T` 装不下错误码，与 `pfnCalcPrivateDeviceSize` 同一口径）。
- 0116 的两个入口只多一个 `pNativeFenceOpenArgs` 成员，处理与 0112 相同。

## 0113 档的应用特定驱动状态三项与 1094

0113 版的核心表在 0112 版的表尾追加三项（第 125～127 项）：`pfnGetApplicationSpecificDriverState`（取状态本身）、`pfnGetApplicationSpecificDriverBlobStatus`（查交来的状态被采用还是被忽略）、`pfnGetApplicationSpecificDriverStateBlobSize`（取状态的大小）[SDK: um/d3d12umddi.h:14364-14373、:14543-14545]。抓帧工具（PIX 一类）在抓帧时读出这段状态，重放时用 `SetApplicationSpecificDriverState` 交回驱动，避免重放时采用与抓帧不同的"应用检测"分支 [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:119-151]。

- 能力 1094（`D3D12DDI_APPLICATION_SPECIFIC_DRIVER_STATE_113`）报 `Supported=TRUE` [SDK: um/d3d12umddi.h:14351-14354]。三项交出 48 字节的固定数据块（大小 48、取状态写出 48 字节）与建设备时按回放工具交回的数据块定下的状态；数据块、状态判定与日志行见[抓帧与回放的驱动支持](../../integration/capture-replay/design.md)的"应用特定驱动状态"。
- 0113 版里第 39、40 项的两个建栅栏入口与 0112 版同型，第 59、60、75 项与第 124 项的原型与 0111 版相同，装前面各档写好的入口（实现里用六个别名让按名单展开的装表宏找到它们）。0112 与 0113 两版的核心表大小不同（1000 与 1024 字节），装表只按建设备时选的档。

## 0115 档的隐含堆标志与 0118 档的 1095

0115 一节只有构建号与一条注释（"Implicit Buffer heap flag"、"Cooperative vector experiment"），用户态驱动的表与入口一项也没有变 [SDK: um/d3d12umddi.h:14723-14729]；变的是堆标志枚举里多一位 `D3D12DDI_HEAP_FLAG_0115_IMPLICIT`（0x80）[SDK: um/d3d12umddi.h:323]。这一位由运行时给提交资源的隐含堆带上，驱动在堆描述的校验里收下它，并用它区分两种"堆描述与资源描述都非空"的调用：带这一位的是提交资源，不带的是应用建 `ID3D12Heap` 时连带的覆盖缓冲。判定与拒绝见[堆的设计](../../memory/heaps/design.md)的"校验规则"与"放置资源怎样指明堆"。0115 档本身的核心表、命令列表表与回调都与 0114 档相同，只多一行。

0116 一节换核心表（第 39、40 项的两个建栅栏入口收 `D3D12DDIARG_CREATE_FENCE_0116`）并加回调表的第 20 项 `pfnOpenNativeFenceCb` [SDK: um/d3d12umddi.h:14739-14747、:14932-14975]，装表见"基表转换的骨架"。

0117 一节只有构建号与"Power Configuration"注释，用户态驱动的表与能力一项也没有变 [SDK: um/d3d12umddi.h:14980-14987]，因此 0117 档与 0116 档同表。

0118 一节只有构建号与能力 1095 的数据结构 `D3D12DDI_OPTIONS_DATA_0118`（一个 `BOOL`：`ShaderExecutionReorderingActuallyReorders`）[SDK: um/d3d12umddi.h:14989-14998]；表与入口不变。驱动对 1095 的回答见[能力回答](../../loading/caps/design.md)的 1095 一行。

平铺资源层级 4（`D3D12DDI_TILED_RESOURCES_TIER_0117_4`，0x00000004）只能在 0117 及以上报告 [SDK: um/d3d12umddi.h:725]。本驱动不报层级 4：1006 的 `TiledResourcesTier` 取判定结果与层级 2 中较小的一个（架构 10 上缺省为 1），任一档下都不回 4（[能力回答](../../loading/caps/design.md)的 1006 一行）。

## Agility SDK 运行时的装载

系统目录里的 `D3D12Core.dll` 决定运行时认得的最高 DDI 档。要在开发板上看较新的运行时选哪一档，探针改用 Agility SDK 运行时（`D3D12Core.dll` 随应用发布）：

- 应用以两个导出常量启用：`D3D12SDKVersion`（应用面向的 SDK 版本）与 `D3D12SDKPath`（`D3D12Core.dll` 相对 exe 的目录，UTF-8）。系统的 `d3d12.dll` 读到它们后，从 exe 目录下的这个子目录装载 `D3D12Core.dll` [参考: ext-src\DirectX-Specs\d3d\D3D12Redistributable.md:177-215]。
- 另一种做法是运行时选版本的接口（`D3D12GetInterface` 取 `ID3D12SDKConfiguration`，再 `SetSDKVersion`），它只在开发者模式下可用 [参考: 同文件:228-286]。开发板不开开发者模式，因此用导出常量。
- 探针 `d3d12probe-agility.exe` 与 `d3d12probe.exe` 是同一组源文件（`mesa\tests\d3d12probe\d3d12probe.c`、`d3d12probe_core.c`、`d3d12probe_device.c`、`d3d12probe_usage.c` 与 `d3d12probe_priv.h`），编译时多一个宏 `D12P_AGILITY=620`，打开两个导出：`D3D12SDKVersion = 620`、`D3D12SDKPath = ".\D3D12\"`。620 是运行时包 `microsoft.direct3d.d3d12` 1.620.2 的 SDK 版本（包内 `build\native\include\d3d12.h` 的 `D3D12_SDK_VERSION`）。
- `d3d12probe.exe` 不带导出，照旧使用系统运行时。带导出的程序在 `D3D12\` 下找不到版本相符的 `D3D12Core.dll` 时建设备失败 [参考: 同文件:283]；把导出加进 `d3d12probe.exe` 会改变它其余全部判据的条件。
- 两个程序在第一次建出设备之后各打印一行实际装载的运行时：`D12P loader core=<D3D12Core.dll 的全路径> sdk=<导出的 D3D12SDKVersion 或 none>`（`GetModuleHandleW(L"D3D12Core.dll")` 与 `GetModuleFileNameW`）。`D3D12Core.dll` 由 `d3d12.dll` 在第一次建设备时装载，因此在建设备之后取；没有装载时写 `core=not-loaded` 与 `GetLastError` 的值。
- 生成驱动包（`tools\build.ps1` 缺省打包）时，`d3d12probe-agility.exe` 与 `d3d12probe.exe` 放在同一处（ARM64 在包根，x64、x86 在 `probe-x64\`、`probe-x86\`），对应架构的 `D3D12Core.dll` 放在同目录的 `D3D12\` 下。`D3D12SDKLayers.dll`（调试层）不放：判据不开调试层。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一档一行、报告从新到旧 | 每档的表结构与大小由表给出；以后只加一行。次序按"取双方都认得的最高一档"推断 | 只报最高与最低两档；代码里比较固定版本常量 | 报告的次序按新到旧，运行时取双方都认得的最高一档 |
| 装表按建设备时选的档，不按 `tableSize` | 0111 与 0112、0113 与 0116 的表大小相同而原型不同 | 按表大小认版本 | 装表按建设备时选的档；`ddi_diff.out` 第 2、4 节 |
| 0112 的建栅栏只收监视栅栏 | 原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现；1093 报告不支持后运行时不应交来 | 收下原生栅栏再忽略；为原生栅栏另写一套建栅栏逻辑 | [SDK: um/d3d12umddi.h:14100-14120] |
| 0112 档的三个建资源入口沿用 0111 的入口 | 两档的原型都是 `D3D12DDIARG_CREATERESOURCE_0111`；换型入口名按档取，本文件用别名指到 0111 的入口，不重写一份 | 每档各写一套参数换算 | [SDK: um/d3d12umddi.h:13905-13917、:14125-14292] |
| 0113 的三个应用特定驱动状态入口交出固定数据块与建设备时定下的状态 | 规范只要求数据块是匹配标识头加驱动自定的部分；本驱动不按应用改变行为，固定内容即完整的回答 | 1094 报假、三项给"不支持"的答复（抓帧工具取不到数据块） | [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:119-180] |
| 0114 档的命令列表表装应用句柄入口，核心表沿用 0113 版 | 0114 版只改命令列表表的 39 项原型，核心表没有新版本；入口由模板生成并转调基表同一槽位，区函数不改 | 按 `tableSize` 认版本；每项手写一个入口 | [SDK: um/d3d12umddi.h:14549-14553、:14635-14720]；[参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:118-207] |
| 0116 档换核心表，0117 与 0118 档与之同表 | 0116 只换第 39、40 项的两个建栅栏入口；0117 没有用户态的结构或入口，0118 只加能力 1095 的数据结构。0115 档与 0114 档同表 | 为每一档各写一套转换；按 `tableSize` 认版本（0113 与 0116 都是 1024 字节） | [SDK: um/d3d12umddi.h:14723-14998] |
| 基表 + 按档转换 | 区函数与现有入口不改；同型项赋值有类型检查，写错一处即编译失败 | 每档各写一套区函数 | 新版表由同型赋值、换型入口与新增项从基表转换而来 |
