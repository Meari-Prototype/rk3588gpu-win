---
id: D12-LOAD-DEV
title: 设备创建与销毁
paths:
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/tests/d3d12_device_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
---
# 设备创建与销毁

建删设备，保存内核回调与核心层回调，按次序建与拆 PanVK 一侧的四个对象，再在内部逻辑设备上建与拆内部着色器的四套内部绑定布局，记下运行时要求预留的地址范围。

## 职责

- 负责：`pfnCalcPrivateDeviceSize`、`pfnCreateDevice`、`pfnDestroyDevice` 三个适配器函数；设备对象在运行时给的私有内存里的就地构造；两张回调表与保留地址范围的副本；进程内存活设备数的计数。
- 负责：建设备时按次序建 PanVK 一侧的四个对象（kmod 设备、内部 PanVK 实例、内部物理设备、内部逻辑设备），销毁时按相反次序拆除；任一步失败时拆掉已建成的部分并返回该步的结果，日志写出步号、步名、返回码与已建成的部分。
- 负责：建成之后写一行 GPU 参数（GPU 号、变体号、计算核心掩码、L2 切片数、GPU 地址位数）。
- 负责：销毁时写一行分配、上下文、同步对象、着色器与管线状态五类未释放计数，五项都应为 0。
- 负责：运行时要求预留的地址范围写进日志，按 64 KiB 取整、裁剪到 GPU 地址堆并合并后逐条交给内部逻辑设备的地址分配器预留，汇总行写出请求、合并后与预留成功的条数。
- 不负责：适配器对象的建立与关闭，归[适配器入口](../adapter/README.md)（`D12-LOAD-ADPT`）；版本的回答，归[版本协商](../versions/README.md)（`D12-LOAD-VER`）。
- 不负责：每一步怎样建、各条逆操作各自拆什么、kmod 设备与内部 PanVK 对象各自的所有权规则，以及收尾时五条逆操作的次序，归[内部设备](../../backend/device-mode/README.md)（`D12-PVK-DEV`）。本模块负责步表 `steps[]`（步名与建立次序）、失败行的步号与步名，以及写这一行的时机。
- 不负责：设备核心表、命令列表表、命令队列表与 DXGI 表的填写，归[函数表与未实现项](../ddi-tables/README.md)（`D12-LOAD-DDI`）；这些表里的项被运行时调用时如何工作，归各区所在的模块。

## 适配器函数

| 函数 | 行为 |
|---|---|
| `pfnCalcPrivateDeviceSize` | 返回 `sizeof(struct d3d12_device)`。`pArgs` 为空时写一行错误行并返回 0；`Interface` 与 `Version` 不是本驱动报告的版本时只写一行取值，不拒绝 |
| `pfnCreateDevice` | 校验参数与版本，把设备对象就地构造在 `pArgs->hDrvDevice.pDrvPrivate`，复制两张回调表，把保留地址范围复制到堆上并另分配合并用的数组，按步表建 PanVK 一侧的五个对象：内部逻辑设备之后逐条预留地址范围，再建零顶点缓冲与第六步的内部绑定布局，任一步失败时按相反次序拆掉已建成的部分并返回该步的结果（预留占不住回 `E_INVALIDARG`）；各步建成后写一行 GPU 参数并选架构函数表，定着色器模型并核对四项能力，存活设备数加一，建后台处理的状态 |
| `pfnDestroyDevice` | 销毁内部计算着色器，摘下保留资源残留的零页绑定，按与建立相反的次序拆内部绑定布局与 PanVK 一侧的四个对象，写一行五类对象的未释放计数，收尾后台处理与着色器缓存，释放保留地址范围的两个数组，设备被移除过时写一行汇总，存活设备数减一；句柄为空时写一行错误行 |

- 校验失败回 `E_INVALIDARG`，保留地址范围分配失败回 `E_OUTOFMEMORY`，预留有一条占不住回 `E_INVALIDARG`（运行时要求留空的地址没留成，不允许建成后静默继续）。逐条校验与取值见 [design.md](design.md) 的"校验"。
- 建设备的第一项（kmod 设备）经运行时的设备回调建，其余五步在 PanVK 内部完成。失败行的步号与步名取自本模块的步表；收尾时五条逆操作的次序、GPU 参数一行的取值与五类未释放计数见[内部设备](../../backend/device-mode/README.md)。本目录 design.md 的"创建流程"与"销毁流程"两节写两段流程的逐条次序，各步的细节链接到所属模块。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 三个适配器函数的实现、设备对象、两张回调表的副本、保留地址范围与存活设备数 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.h` | 设备对象 `struct d3d12_device`、设备后端表 `struct d3d12_device_backend`（定义在分节头 `d3d12_device_backend.h`，设备头在原位置包含它）与三个函数的声明；版本号不在这里，由[版本协商](../versions/README.md)的版本档表给出 |
| mesa 的 `src/panfrost/d3d12/d3d12_device_panvk.c` | 设备后端表的实现：六步与它们的逆操作、预留地址范围的转发（`d3d12_device_backend_panvk`） |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | 建设备时要交给 kmod 设备建立入口的两样东西：运行时适配器句柄与适配器回调表（`d3d12_adapter_rt_handle`、`d3d12_adapter_callbacks`）；三个适配器函数项指向本模块（`pfnCreateDevice` 把 0003 签名转成 0109 版参数） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_device_test.c` | 本模块的单测（`D12-LOAD-DEV`）；PC 上没有本驱动的适配器，各步用 `tests/d3d12_fake_backend.c` 的假后端表按次序核对，预留占不住的失败路径用换掉 `address_reserve` 一项的后端表 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_device.h` | 内部接口的"设备"与"着色器能力"两节（子头，只经伞头 `panvk_d3d12.h` 包含） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：设备对象、私有内存的大小、校验、创建与销毁流程、回调版本与设计选择。
- [reference.md](reference.md)：三个适配器函数的参数与返回值、日志行。
- [testing.md](testing.md)：单测的用例分组，以及开发板上要看的日志行。
- [platform.md](platform.md)：开发板上运行时对本设备的实际调用次序与入参。
