# 转发 DLL 依赖的外部规则

本文件写只属于本模块的外部事实：D3D 运行时怎样装载 UMD、加载器怎样处理全路径与同名模块、各架构的进程读哪个软件键。各架构读哪套注册值的完整表格见[程序与 dwm 的不同架构一节](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)。

## 运行时怎样装载 UMD

| 步 | 运行时做什么 | 依据 |
|---|---|---|
| 1 | 用 `D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_UMDRIVERNAME`（值 1）向 dxgkrnl 要 UMD 文件名，出参是 `D3DKMT_UMDFILENAMEINFO`：一个 `KMTUMDVERSION` 加 `WCHAR UmdFileName[MAX_PATH]` | `[SDK: shared/d3dkmthk.h:1835-1839、:2358]` |
| 2 | 用 `LoadLibraryExW(UmdFileName, NULL, LOAD_WITH_ALTERED_SEARCH_PATH)` 装载，标志值 8 | `[SDK: um/libloaderapi.h:360]` |
| 3 | 只在失败且错误是 `0x80070057`（`E_INVALIDARG`）时，改用标志 0 重试一次 | 电脑的 `d3d11.dll` 反汇编 |
| 4 | 用 `GetProcAddress` 取 `OpenAdapter10_2` 或 `OpenAdapter10`，之后调它们的次第由 D3D 运行时决定 | `[SDK: um/libloaderapi.h:360]`；`mesa/src/mesa-26.0.8/src/gallium/targets/d3d10umd/d3d10.def.in` |

- 这条链在电脑的 x64 `d3d11.dll` 与 `dxgi.dll`、开发板上同代的 ARM64X `d3d11.dll` 上都核过：三份反汇编都是 `mov w2,#8` 再调 `LoadLibraryExW`。
- 注册名是全路径 `%13%\rk3588gpu_umd.dll`。标志 8 的"改变搜索路径"实际不改变装载本身，只影响后续按模块名的解析（`driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`）。
- `KMTUMDVERSION` 有 6 个取值（DX9、DX10、DX11、DX12、DX12_WSA32、DX12_WSA64）`[SDK: shared/d3dkmthk.h:1824-1832]`。本包的注册值写三项相同的全路径，取哪一项都指向同一个文件。

## 加载器怎样处理全路径与同名模块

| 规则 | 内容 | 依据 |
|---|---|---|
| 全路径优先 | `LoadLibraryExW` 的入参含目录分隔符时按全路径装载，不走搜索顺序 | 电脑上用同一基名两个目录先后装载核过 |
| 命名对象比较 | 加载器按模块的名字比较：已装载模块的文件全路径相同就复用，不同就另装一份 | 同上 |
| 按名字查 | `GetModuleHandleW(基名)` 仍返回先装的那份，与后装的全路径无关 | 同上 |
| 转发的目标 | 转发项按转发串里的模块名装载，不看全路径；进程里已有同名模块直接复用 | `[推断]`：转发项由加载器按模块名解析 |

- 前三条核出的结果：两个模块句柄不同、各运行各自代码。
- 第四条是纯转发失效的原因：驱动包原地升级后，dwm 里已有旧目录的同名实体，新目录的转发 DLL 解析到的是旧件。
- 装载顺序带来的后果：同一进程里新旧两份实体可以同时在，调用落到哪一份取决于谁去装载它。垫片按自己目录装，设备重建时得到新目录的那份（`umdfwd/shimcore.h` 的 `rk_load_entity`）。

## ARM64X 映像的两个视图

| 事实 | 内容 | 依据 |
|---|---|---|
| 视图选择 | 原生 ARM64 进程用 ARM64 视图，x64 模拟进程用 ARM64EC 视图；两视图由同一份源码编出 | `umdfwd/build-umdfwd.ps1` 的 `Invoke-Vc` |
| 动态重定位 | 装载器把文件头、导出目录、导入目录按 ARM64X 重定位换成当前视图的 | `umdfwd/peview.ps1` |
| 出口转换 | ARM64EC 视图调 x64 函数指针时由编译器生成 `__os_arm64x_dispatch_*`，符号在 SDK 的 x64 `kernel32.lib` 里 | `umdfwd/shimcore.h` 的文件头 |
| x64 主机装不进 | ARM64X 映像在 x64 Windows 上报 193，电脑上只能用同一份源码编的纯 x64 版演练 | 电脑实测：装载报 `ERROR_BAD_EXE_FORMAT` |

## 各架构的进程读哪个软件键

每个进程读哪个注册值见[程序与 dwm 的不同架构一节](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)。这里只补 dxgkrnl 内部怎样选：

- ARM64 的 dxgkrnl 把 `UserModeDriverName`、`Wow`、`Wow2`、`X64` 四个值各拆成一张表，按进程的机器类型选。
- `PsGetProcessMachine` 为 `0x8664`（x64 模拟）时用 `X64` 表；该值为空就用本机表。
- WoW64 进程按 `PsWow64GetProcessMachine`：`0x1C4`（ARM32）用 `Wow2` 表，其余（x86）用 `Wow` 表。
- 本包的 INF 不设 `X64` 值，x64 模拟进程落回 `UserModeDriverName`，装到垫片（`driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`）。
- DriverStore 目录不受 WoW64 文件重定向，32 位进程能按全路径读到同一目录里的 x86 驱动。
