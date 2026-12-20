---
id: D12-LOAD-DDI
title: 函数表与未实现项
paths:
  - mesa:src/panfrost/d3d12/gen_ddi_members.py
  - mesa:src/panfrost/d3d12/d3d12_ddi_members.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_stubs.cpp
  - mesa:src/panfrost/d3d12/d3d12_ddi_stubs.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_areas.h
  - mesa:src/panfrost/d3d12/d3d12_present_area.c
  - mesa:src/panfrost/d3d12/d3d12_texture_area.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.h
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_stubs_test.cpp
  - mesa:src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c
  - mesa:src/panfrost/d3d12/d3d12_ext_features.c
  - mesa:src/panfrost/d3d12/tests/d3d12_ext_features_test.c
---
# 函数表与未实现项

填设备核心、命令列表、命令队列、DXGI、扩展特性与视频五张表共十张表；未实现项有类型正确的桩，第一次调用写一行，之后只计数。另有渲染通道表（表类型 20）与着色器缓存函数表（表类型 30）两张表没有桩，由填表入口直接装上真函数。设备的格式能力两个入口由 textures 区装实现，见 [格式表与格式能力](../../textures/formats/README.md)（`D12-TEX-FMT`）；本驱动不支持、但答复确定的查询（节点映射、元命令三项、`pfnGetMipPacking`、工作图内存需求这个 void 查询、扩展特性两个查询）是真函数，见 [design.md](design.md) 的"有确定答复的查询"；光线追踪的两项查询（`pfnCheckDriverMatchingIdentifier` 与 `pfnGetRaytracingAccelerationStructurePrebuildInfo`）已改为实现，答复随适配器回答的光线追踪层级，见[光线追踪的参考](../../advanced/raytracing/reference.md)；光线追踪状态对象的两个追加入口（设备核心表下标 115、116）由 pipelines 区装成实现，不再是桩。桩写在 `d3d12_ddi_stubs.cpp`，填桩函数的单测直接调用它。按区填表的次序见 [design.md](design.md) 的"填表的次序与按区"。

- `pfnFillDDITable` 与 `pfnGetOptionalDDITables` 已实现：核对表类型与表大小、先填桩再按区覆盖、把命令列表表的运行时表句柄记进适配器对象。做法见 [design.md](design.md) 的"填表的次序与按区"与"表大小"，第 27 号表（扩展特性 0096）见 [design.md](design.md) 的"扩展特性表（表类型 27）"。
- 扩展特性表的四个函数按登记表分派，登记表现有 VIDEO、着色器缓存与渲染通道三行；缺省报着色器缓存与渲染通道两个特性（`[4, 10]`），VIDEO 报出时报三个（`[2, 4, 10]`）。

## 职责

- 负责：十张表（十二个表结构）的成员名单（生成脚本与生成的头文件）、每项的类型正确的桩与返回值规则、按区填表的头与十一个区的填表函数。
- 负责：`pfnFillDDITable` 与 `pfnGetOptionalDDITables`：表类型与表大小的核对、设备核心表与命令列表表按版本档取结构、视频三张表按 VIDEO 启用版本取结构、DXGI 表按大小选版本、命令列表表号的记录、可选表回 0 张。
- 不负责：格式能力与多重采样质量的回答，归[格式表与格式能力](../../textures/formats/README.md)（`D12-TEX-FMT`）；它的 textures 区覆盖设备核心表的两个格式入口。
- 不负责：能力的回答，归[能力回答](../caps/README.md)（`D12-LOAD-CAPS`）。
- 不负责：设备的创建与销毁，归[设备创建与销毁](../device/README.md)（`D12-LOAD-DEV`）。
- 不负责：各区的具体实现。以后实现某一区的模块把自己的项从桩换成实现，见 [design.md](design.md) 的"填表的次序"。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/gen_ddi_members.py` | 从头文件读出十张表（十二个表结构，DXGI 三版与视频五张）共十二份名单的成员名，另把八张新版表与各自的基表逐项比较，生成 `d3d12_ddi_members.h`；`--check` 与已提交的文件比对 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_members.h` | 生成的头文件：十二份名单各一个 X 宏与项数，八张新版表各三个 X 宏（同型、换型、新增），另有视频永久桩的名单。不要手改 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_stubs.cpp` | 桩的实现：按成员的函数指针类型生成，返回值与日志 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_stubs.h` | 十二个填桩函数的 C 接口（设备核心、命令列表、命令队列、DXGI 三版、扩展特性 0096 与视频五张） |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_areas.h` | 十三个表指针的容器（十二个有桩的表结构与渲染通道表）与十一个区的填表函数声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_area.c` | present 区：设备核心表的 `pfnGetPresentPrivateDriverDataSize`、命令列表表的 `pfnBlt` 与 `pfnPresent`、DXGI 表的十九项（1.6.1 表另多 `pfnReclaimResources1`）。见[DXGI 函数表](../../present/dxgi-ddi/README.md)与[flip 呈现](../../present/flip-present/README.md) |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_area.c` | textures 区：设备核心表的四项，即两个格式入口（见[格式表与格式能力](../../textures/formats/README.md)）、`pfnGetMipPacking` 与 `pfnCreateSamplerFeedbackUnorderedAccessView` |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_tables.c` | 填表入口：表类型与表大小核对、按区填表、命令列表表号的记录、可选表回 0 张 |
| mesa 的 `src/panfrost/d3d12/d3d12_ddi_tables.h` | 填表入口的声明与适配器对象内嵌的状态 `struct d3d12_ddi_tables_state`：命令列表表与三张视频命令列表表的运行时表句柄、DDI 构建号与 VIDEO 启用版本 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ddi_stubs_test.cpp` | 成员名单与桩的单测（`D12-LOAD-DDI`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c` | 填表入口的单测（`D12-LOAD-DDI (fill)`） |
| mesa 的 `src/panfrost/d3d12/d3d12_ext_features.c`、`.h` | 扩展特性表的四个函数与按特性号升序的登记表（VIDEO、着色器缓存与渲染通道三行） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_ext_features_test.c` | 扩展特性表四个函数的单测（`D12-LOAD-DDI (ext features)`） |

## 本目录的文件

- [design.md](design.md)：十张表（十二个表结构）的版本与项数、成员名单的生成、桩的做法、返回值与日志、填表入口与按区填表、表大小、扩展特性表（表类型 27）与设计选择。
- [reference.md](reference.md)：接口、填表入口、生成脚本的用法、生成的宏、日志行与返回值规则。
- [testing.md](testing.md)：单测的用例表、电脑上的检查与开发板上要看的日志行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->
