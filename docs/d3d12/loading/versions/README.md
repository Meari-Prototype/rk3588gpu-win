---
id: D12-LOAD-VER
title: 版本协商
paths:
  - mesa:src/panfrost/d3d12/d3d12_ddi_version.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_version.h
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.c
  - mesa:src/panfrost/d3d12/gen_ddi_members.py
  - mesa:src/panfrost/d3d12/d3d12_ddi_members.h
  - mesa:src/panfrost/d3d12/d3d12_ext_features.c
  - mesa:src/panfrost/d3d12/d3d12_video_ddi_ver.c
  - mesa:src/panfrost/d3d12/d3d12_video_ddi_ver.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_core_ver.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_core_ver.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_bypass.cpp
  - mesa:src/panfrost/d3d12/d3d12_ddi_bypass.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.h
  - mesa:src/panfrost/d3d12/tests/d3d12_versions_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_device_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_bypass_test.cpp
  - mesa:src/panfrost/d3d12/tests/d3d12_video_ddi_ver_test.c
---
# 版本协商

本模块维护一张版本档表，并实现 `pfnGetSupportedVersions`：向 D3D12 运行时报告本驱动支持的 DDI 版本。运行时从中选一个，在建设备时告诉驱动；建设备与填表按选中的那一档取结构。

## 职责

- 负责：版本档表（一档一行）与经过它的三次查询：协商的报告、建设备的核对、填表的期望大小。
- 负责：`pfnGetSupportedVersions` 的两次调用约定与报告的版本。
- 负责：实验开关 `RK_D3D12_DDI_MAX` 的解析与原因行；打开适配器时读一次，生效上限记进适配器对象。
- 不负责：核对并记下运行时选择的版本（在 `pfnCreateDevice` 的参数里），归[设备创建与销毁](../device/README.md)（`D12-LOAD-DEV`）。
- 不负责：按版本选择函数表的结构，归[函数表与未实现项](../ddi-tables/README.md)（`D12-LOAD-DDI`）。

## 报告的版本

| 项 | 值 | 依据 |
|---|---|---|
| 版本档表的档数 | 9（0110～0118） | 见 [design.md](design.md) 的"版本档表" |
| 报告的版本个数 | 9 | 新的在前 |
| 版本 | `D3D12DDI_SUPPORTED_0118` = `0x000C005000760000` | [SDK: um/d3d12umddi.h:14992] |
| 版本 | `D3D12DDI_SUPPORTED_0117` = `0x000C005000750000` | [SDK: um/d3d12umddi.h:14984] |
| 版本 | `D3D12DDI_SUPPORTED_0116` = `0x000C005000740000` | [SDK: um/d3d12umddi.h:14735] |
| 版本 | `D3D12DDI_SUPPORTED_0115` = `0x000C005000730000` | [SDK: um/d3d12umddi.h:14728] |
| 版本 | `D3D12DDI_SUPPORTED_0114` = `0x000C005000720000` | [SDK: um/d3d12umddi.h:14553] |
| 版本 | `D3D12DDI_SUPPORTED_0113` = `0x000C005000710000` | [SDK: um/d3d12umddi.h:14348-14349] |
| 版本 | `D3D12DDI_SUPPORTED_0112` = `0x000C005000700000` | [SDK: um/d3d12umddi.h:14096-14097] |
| 版本 | `D3D12DDI_SUPPORTED_0111` = `0x000C0050006F0000` | [SDK: um/d3d12umddi.h:13844-13845] |
| 版本 | `D3D12DDI_SUPPORTED_0110` = `0x000C0050006E0000` | [SDK: um/d3d12umddi.h:13656-13657] |
| 接口号 | `D3D12DDI_INTERFACE_VERSION_R8` = `(12 << 16) \| 80` = `0xC0050` | [SDK: um/d3d12umddi.h:10148-10149] |
| 构建号 | 118、117、116、115、114、113、112、111、110 | [SDK: um/d3d12umddi.h:14992、:14984、:14735、:14728、:14552、:14348、:14096、:13843、:13656] |

- 版本值的高 32 位是接口号，第 16～31 位是构建号。
- 0110 是 WDK 10.0.26100.6584 的最新构建号；WDK 10.0.28000 的头继续定义到 0119。九档对应的表结构：0110 的设备核心表是 0109 版 [SDK: um/d3d12umddi.h:13606-13630]、0111 的是 0111 版 [SDK: um/d3d12umddi.h:13923-14048]、0112 的是 0112 版 [SDK: um/d3d12umddi.h:14125-14292]、0113、0114 与 0115 档都是 0113 版 [SDK: um/d3d12umddi.h:14375-14546]、0116、0117 与 0118 档都是 0116 版 [SDK: um/d3d12umddi.h:14752-14923]；命令列表表 0110～0113 档是 0108 版 [SDK: um/d3d12umddi.h:13458-13532]，0114 及以后各档是 0114 版 [SDK: um/d3d12umddi.h:14635-14720]；九档的命令队列表都是 0001 版 [SDK: um/d3d12umddi.h:2729-2738]，适配器函数表都是 0109 版 [SDK: um/d3d12umddi.h:13640-13650]；核心层回调 0110 与 0111 档是 0062 版 [SDK: um/d3d12umddi.h:8759-8800]，0112～0115 档是 0112 版 [SDK: um/d3d12umddi.h:14300-14342]，0116 及以后各档是 0116 版 [SDK: um/d3d12umddi.h:14932-14975]。

## 两次调用约定

1. 运行时先传空的数组指针。驱动把 `*puEntries` 置为版本个数，返回 `S_OK`。
2. 运行时再传数组。当 `*puEntries` 小于版本个数时，返回 `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`，不写数组；否则写入数组并把 `*puEntries` 置为版本个数，返回 `S_OK`。

- 约定的依据：微软示例驱动的实现 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:98-122]。
- `puEntries` 为空时写一行错误行，返回 `E_INVALIDARG`。
- `puEntries` 非空时，每次调用写一行详细行：入参个数与返回值。第一次成功调用另写一行关键行，列出个数、生效上限、上限来源与全部版本值。

## 建设备时记下的版本

运行时从报告的版本中选一个，在 `pfnCreateDevice` 的参数里把 64 位版本值拆成两个 `UINT` 传回：

| 字段 | 值 | 依据 |
|---|---|---|
| `Interface` | `0xC0050`（786512），即版本值的高 32 位、`D3D12DDI_INTERFACE_VERSION_R8` | 开发板实测；[SDK: um/d3d12umddi.h:10148-10149] |
| `Version` | `0x006E0000`（7208960），即版本值的低 32 位、构建号 110 左移 16 位 | 开发板实测；[SDK: um/d3d12umddi.h:13656-13657] |

- [设备创建与销毁](../device/README.md)（`D12-LOAD-DEV`）按这两个值查版本档表，记进设备对象的 `ddi_build`；不在表里时回 `E_INVALIDARG`，见[设备创建与销毁的设计](../device/design.md#报告的版本与两张回调表)。开发板实测的运行时选的是 0110（`Version=0x006E0000`；这一版运行时只认到 0110，驱动报告的版本表上限是 0118）；认出 0111 的运行时选 0111（`Version=0x006F0000`），填表按 0111 档装核心表；认出 0112 的运行时选 0112（`Version=0x00700000`），填表按 0112 档装核心表；认出 0113 的运行时选 0113（`Version=0x00710000`），填表按 0113 档装核心表；认出 0114 的运行时选 0114（`Version=0x00720000`），填表按 0114 档装（核心表与 0113 档同一版，命令列表表换成 0114 版）；认出 0115 的运行时选 0115（`Version=0x00730000`），填表与 0114 档相同；认出 0116 的运行时选 0116（`Version=0x00740000`），核心表换成 0116 版（第 39、40 项是两个收 `D3D12DDIARG_CREATE_FENCE_0116` 的入口）；认出 0117、0118 的运行时各选 `0x00750000`、`0x00760000`，填表与 0116 档相同。档不低于 0112 时核心层回调另记 `pfnCreateNativeFenceCb`，不低于 0116 时再记 `pfnOpenNativeFenceCb`（两项只记下，本驱动不调用）；0113～0115 档的回调版本与 0112 相同，0116～0118 档是 0116 版。
- `pfnCalcPrivateDeviceSize` 也收到这两个字段；查不到时它只写一行取值，不拒绝，因为返回值类型装不下错误码，随后由 `pfnCreateDevice` 拒绝。
- 版本在表里时，适配器入口另把这一档记进适配器对象的 `ddi.build`，填表按它取期望大小；同一适配器上前后两次不同时写一行，取后一次。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnGetSupportedVersions: invalid argument: puEntries is NULL, return E_INVALIDARG (0x80070057)` | `puEntries` 为空 | 只写第一次 |
| `pfnGetSupportedVersions: supported <个数> DDI versions (max <构建号>, source <default\|RK_D3D12_DDI_MAX>): 0x<16 位十六进制>, …` | 报告的版本值；`max` 是生效上限，`source` 说明上限来自缺省还是开关 | 第一次成功调用只写一次 |
| `pfnGetSupportedVersions: switch RK_D3D12_DDI_MAX="<原文>": value is not a build in <最小>..<最大>, report all versions` | 开关取值非法，按不设处理 | 每个非法取值只写一次（打开适配器时） |
| `pfnGetSupportedVersions: in *puEntries=<个数>, ret=0x<8 位十六进制>` | 每次调用的入参个数与返回值 | 详细开关打开时，`puEntries` 非空的每次调用 |
| `adapter <地址> DDI build: recorded <构建号> (previous <上一档>)` | 建设备时选中的档记进适配器对象；与上一档不同才写 | 首次与换档时 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 0114 档的命令列表表装应用句柄入口 | 0114 版把 39 个高频录制入口的原型改成应用对象句柄；入口由模板按成员类型生成，转调基表同一槽位的现有函数，同型 36 项逐项复制。核心表与 0113 档相同 | 按 `tableSize` 认版本；为每项手写一个入口 | [SDK: um/d3d12umddi.h:14635-14720]；[参考: ext-src/DirectX-Specs/d3d/D3D12RuntimeBypass.md:118-207] |
| 0115 与 0114 同表，0117、0118 与 0116 同表 | 0115 只加堆标志位（0x80），0117 只有构建号，0118 只加能力 1095 的数据结构；0116 只换核心表第 39、40 项的两个建栅栏入口并加回调表第 20 项 | 为每档各写一套转换；按 `tableSize` 认版本（0113 与 0116 都是 1024 字节） | [SDK: um/d3d12umddi.h:14723-14998] |
| 0112 档的建栅栏入口只收监视栅栏 | 原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现；1093 报告不支持后运行时不应交来原生栅栏 | 收下原生栅栏再忽略 | [SDK: um/d3d12umddi.h:14105-14120]、[SDK: um/d3d12umddi.h:14100-14104] |
| 一档一行的版本档表，报告时从新到旧 | 每档的表结构与大小由表给出；以后只加一行，不散落版本常量比较 | 代码里比较固定的版本常量 | [SDK: um/d3d12umddi.h:13656-13657]；报告的次序按新到旧（运行时取双方都认得的最高一档）；装表按建设备时选的档，不按 `tableSize` |
| 一档一行的版本档表 | 每档的表结构与大小由表给出；0111 档在 0110 档之上加核心表与三项换型入口 | 一次加全部档 | 一档一行的表；报告按新到旧（运行时取双方都认得的最高一档） |

- 限制：当运行时不支持 0110 时，协商没有交集，建设备失败。开发板的 D3D12 运行时支持的最高构建号：未核实（见[testing.md](testing.md)的"开发板上要看"）。驱动报告的版本表上限是 0118，开发板实测的运行时从双方都认得的档里选了 0110；两者不同义，前者是驱动能报的最高档，后者是这一版运行时认得的最高档。[适配器的平台页](../adapter/platform.md)按同一口径写。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_version.c` | 版本档表、按 Interface/Version 与按构建号查表、报告、开关 `RK_D3D12_DDI_MAX` 的解析与原因行 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_version.h` | 版本档表的一行 `struct d3d12_ddi_build_row`、`D3D12_DDI_BUILD_LOWEST` 与 `D3D12_DDI_BUILD_HIGHEST`、五个函数声明（查表两个、报告、开关的生效上限、单测钩子） |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | `pfnGetSupportedVersions` 的实现；打开适配器时读一次开关；`pfnCalcPrivateDeviceSize` 与 `pfnCreateDevice` 把选中的档记进适配器对象 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 建设备时按版本档表核对 `Interface` 与 `Version`，把构建号记进 `dev->ddi_build` |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_tables.c` | 核心表与命令列表表的期望大小按适配器上记下的档取，基表按档转换 |
| mesa 的 `src/panfrost/d3d12/gen_ddi_members.py` | 成员名单的生成脚本：按 WDK 头计算各新版核心表与命令列表表的同型、换型、新增三类名单 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_members.h` | 生成的名单（`<表宏>_SAME`、`_CHANGED`、`_NEW`），填表按它展开 |
| mesa 的 `src/panfrost/d3d12/d3d12_ext_features.c` | 扩展特性登记表的 VIDEO 一行：可报版本表 `[44, 30]`，启用时把版本记进设备对象与适配器对象 |
| mesa 的 `src/panfrost/d3d12/d3d12_video_ddi_ver.c` | 启用 44 的三张视频表的转换：设备视频表 0110 版的四个换型入口，处理列表表 0106 版的 `pfnProcessFrame`，编码列表表 0103 版的两个换型入口（`pfnResolveEncoderOutputMetadata`、`pfnEncodeFrame`）与新增项 `pfnResolveInputParamLayout` 的拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_video_ddi_ver.h` | 八个视频表入口（`d3d12_ddi_0110_*` 四个、`d3d12_ddi_0106_pfnProcessFrame`、`d3d12_ddi_0103_*` 三个）与三个视频表转换函数（`d3d12_video_ddi_ver_fill_device_0110`、`_process_0106`、`_encode_0103`）的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_core_ver.c` | 0111 档：把按基表填好的核心表写成 0111 版（121 个同型项逐项赋值、三个换型入口、新增的 `pfnGetTextureLayouts`）；换型入口的前缀复制与 GUID 布局的拒绝。0112 档：写成 0112 版（119 个同型项、五个换型入口、`pfnGetTextureLayouts`），两个栅栏入口只收监视栅栏。0113 档：写成 0113 版（119 个同型项、五项换型、四项新增），三个应用特定驱动状态入口（交出固定数据块与建设备时定下的状态）。0116 档：写成 0116 版（119 个同型项、五项换型、四项新增），两个栅栏入口收 `D3D12DDIARG_CREATE_FENCE_0116` |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_core_ver.h` | `d3d12_ddi_core_ver_fill_0111`、`_0112`、`_0113`、`_0116` 与各档表项的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_bypass.cpp` | 0114 档的命令列表表：39 个应用句柄入口（C++ 模板按成员类型生成）、基表快照与按档装表，见[函数表与未实现项的设计](../ddi-tables/design.md#应用句柄入口) |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_bypass.h` | `d3d12_ddi_bypass_snapshot` 与 `d3d12_ddi_bypass_fill_0114` 的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_tables.h` | 适配器对象内嵌的记录区 `struct d3d12_ddi_tables_state`（表句柄与记下的 `build`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_versions_test.c` | 两次调用约定、报告值与开关取值的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_device_test.c` | 建设备时版本核对的单测（`D12-LOAD-DEV`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c` | 按档填表的期望大小、同型项与换型入口的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ddi_bypass_test.cpp` | 0114 档命令列表表的应用句柄入口的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_video_ddi_ver_test.c` | 启用 44 时三张新版视频表与换型入口的单测 |

## 本目录的文件

- [design.md](design.md)：版本档表、协商与开关、建设备的核对与记档、填表按档取大小与基表转换骨架、设计选择。
- [reference.md](reference.md)：版本档表的值、函数与常量、日志行原文、生成脚本的用法。
- [testing.md](testing.md)：单测的用例表、电脑上的检查与开发板上要看的日志行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->
