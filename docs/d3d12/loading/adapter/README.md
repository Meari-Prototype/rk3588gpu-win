---
id: D12-LOAD-ADPT
title: 适配器入口
paths:
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_adapter.h
  - mesa:src/panfrost/d3d12/tests/d3d12_adapter_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_rt.h
---
# 适配器入口

本模块实现 D3D12 运行时调用的第一个函数 `OpenAdapter12`：校验参数、调用开关判定、建立适配器对象、读一次 GPU 内核驱动的适配器私有信息，并填写 8 个适配器函数。

## 职责

- 负责：`OpenAdapter12` 与 `CloseAdapter`；适配器对象的建立、保存与释放；适配器私有信息的读取；按进程记下适配器回答的光追层级，供光追状态对象的校验读取（`d3d12_adapter_rt_tier`）；适配器函数表的填写；8 个适配器函数中由本模块实现的版本协商与关闭，其余六个按[适配器函数的实现](design.md#适配器函数的实现)转交所属模块。
- 不负责：放行判定，归[开关与放行](../policy/README.md)（`D12-LOAD-POL`）。
- 不负责：DDI 版本的回答，归[版本协商](../versions/README.md)（`D12-LOAD-VER`）；能力回答，归[能力回答](../caps/README.md)（`D12-LOAD-CAPS`）。
- 不负责：可选表与必需表的填写，归[函数表与未实现项](../ddi-tables/README.md)（`D12-LOAD-DDI`）；设备的建立与销毁，归[设备创建与销毁](../device/README.md)（`D12-LOAD-DEV`）。
- 不负责：适配器私有信息的格式，归 GPU 内核驱动的[适配器私有信息](../../../kmd/uapi/adapter-private-info/README.md)（`KMD-UAPI-APRIV`）。

## 适配器函数与归属

| 适配器函数 | 实现的模块 |
|---|---|
| `pfnCalcPrivateDeviceSize` | 设备创建与销毁 |
| `pfnCreateDevice` | 设备创建与销毁 |
| `pfnCloseAdapter` | 本模块 |
| `pfnGetSupportedVersions` | 版本协商 |
| `pfnGetCaps` | 能力回答 |
| `pfnGetOptionalDDITables` | 函数表与未实现项 |
| `pfnFillDDITable` | 函数表与未实现项 |
| `pfnDestroyDevice` | 设备创建与销毁 |

- 表的结构是 `D3D12DDI_ADAPTERFUNCS` [SDK: um/d3d12umddi.h:2674-2684]。0109 版只把 `pfnCreateDevice` 的类型换成 0109 版参数 [SDK: um/d3d12umddi.h:13640-13650]，8 个函数的位置不变。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | `OpenAdapter12`、`CloseAdapter`、适配器对象 `struct d3d12_adapter`、8 个适配器函数、按进程记的光追层级（`d3d12_adapter_rt_tier`） |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.h` | 导出入口 `OpenAdapter12` 的声明、WDK 头的引入、供其他模块调用的适配器查询（含 `d3d12_adapter_rt_tier`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_adapter_test.c` | 本模块的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_rt.c`、`d3d12_fake_rt.h` | 模拟的运行时回调（[单测框架](../../testing/unit-harness/README.md)） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：`OpenAdapter12` 的流程、适配器对象、私有信息的读取、按进程记的光追层级、适配器函数的实现、`CloseAdapter`。
- [reference.md](reference.md)：入口的参数与返回值、日志行。
- [platform.md](platform.md)：开发板上运行时对本适配器的实际调用次序与入参。
