# 运行时对适配器的调用

上级：[适配器入口](README.md)。本文件写 Windows 的 D3D12 运行时（`D3D12Core.dll`，Windows 11 26100）在开发板上对本驱动适配器的实际调用，是能力回答、函数表与设备创建的实现依据。取值来自 `d3d12probe -caps` 与本驱动的日志（详细开关打开）。

## 装载

- 运行时按 `UserModeDriverName` 第 4 项装载注册名 `rk3588gpu_umd12.dll`（ARM64X 垫片）。垫片从同一目录装载实体：ARM64 进程装 `rk3588gpu_umd12_arm64.dll`，x64 进程装 `rk3588gpu_umd12_x64.dll`。
- 每次 `D3D12CreateDevice` 都装载一次垫片，调用返回时卸载垫片；实体第一次装载后留在进程里。
- 注册了第 4 项之后，DXCore 把本项目适配器列进 `d3d12_graphics`、`d3d12_core_compute`、`d3d12_generic_ml` 三个属性的列表；没有第 4 项时这三个列表只有 WARP。
- 适配器私有信息的应答头为 `magic=0x514B4752`、`version=1`、`type=1`、载荷 152 字节（开发板实测，当时的内核只回 `struct rkgpu_version`）。现行内核对 188 字节缓冲回 168 字节，多出 GPU 号与核掩码，尚未在开发板上读过。

## 每次建设备的调用次序

运行时每次 `D3D12CreateDevice` 都重新调用 `OpenAdapter12`，结束时调用 `CloseAdapter`。一次建设备里的调用如下：

| 次序 | 调用 | 入参 | 本驱动现在的回答 |
|---|---|---|---|
| 1 | `OpenAdapter12` | — | 放行后打开适配器，读一次私有信息 |
| 2 | `pfnGetCaps` | `Type=1074`（`D3D12DDICAPS_TYPE_0081_3DPIPELINESUPPORT1`），`DataSize=8` | 见[能力回答的参考](../caps/reference.md) |
| 3 | `pfnGetCaps` | `Type=1007`（`D3D12DDICAPS_TYPE_3DPIPELINESUPPORT`），`DataSize=4` | 见[能力回答的参考](../caps/reference.md) |
| 4 | `pfnGetSupportedVersions` | `*puEntries=0`（取个数） | 1 个 |
| 5 | `pfnGetSupportedVersions` | `*puEntries=1` | `0x000C0050006E0000` |
| 6 | `pfnCalcPrivateDeviceSize` | `Flags=0` | `sizeof(struct d3d12_device)` |
| 7 | `pfnCreateDevice` | `Interface=0xC0050`，`Version=0x6E0000`，`Flags=0` | 建出设备，保存回调与保留地址范围，存活设备数加一 |
| 8 | `CloseAdapter` | — | 写关闭行（含存活设备数），放掉运行时的引用；第 7 步建出的设备仍持有引用，适配器对象留到设备销毁时释放。计数汇总改到最后一次放引用、且没有存活设备时写（这里是设备销毁时，见[设计](design.md)的 `CloseAdapter` 一节） |

- 第 6、7 步只在请求的功能等级为 `D3D_FEATURE_LEVEL_1_0_GENERIC` 时出现。设备创建实现之前，运行时在第 7 步返回 `0x80004001`（`E_NOTIMPL`）；现在的回答见[设备创建与销毁的参考](../device/reference.md)。
- 请求 `1_0_CORE`、`11_0`、`12_0` 时，运行时在第 5 步之后直接调用 `CloseAdapter`，返回 `0x887A0004`（`DXGI_ERROR_UNSUPPORTED`），不调用 `pfnCalcPrivateDeviceSize` 与 `pfnCreateDevice`。由此推断运行时按第 2、3 步的两项能力决定能否建这些等级的设备 `[推断]`。
- 第 7 步的 `Interface` 与 `Version` 正是第 5 步报告的版本的高、低两半。
- ARM64 与 x64 进程的调用次序与入参相同。
- 第 5 步报告的版本表上限与开发板实测的运行时选档是两回事：驱动报告的版本表最高是 0118；开发板运行时只认到 0110，按双方都认得的最高一档选了 `0x006E0000`（0110）。运行时支持的最高构建号未核实，见[版本协商](../versions/README.md)。

## 对后续模块的要求

- [能力回答](../caps/README.md) 已实现 `Type=1074` 与 `Type=1007` 两项；运行时在 `1_0_CORE` 上走到第 6、7 步的前提由此成立。
- [设备创建与销毁](../device/README.md) 已按第 6、7 步的入参实现；同一进程里每次建设备都会重新打开适配器，适配器对象不能假设在进程里只有一个。
