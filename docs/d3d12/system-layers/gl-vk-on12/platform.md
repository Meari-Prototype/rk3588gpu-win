# Vulkan 加载器与 OpenGL 的选路规则

本文件写装了兼容包之后，Vulkan 加载器与系统 `opengl32.dll` 怎样在原生驱动与映射层之间选择。本模块的设计见 [design.md](design.md)。

## Vulkan 加载器

- 加载器从 AppX 包 `Microsoft.D3DMappingLayers_8wekyb3d8bbwe` 找驱动清单 `[参考: ext-src\khr-vulkan-loader-win\loader\loader_windows.c:1116-1160]`。开发板上兼容包的包根有 `dzn_icd.arm64.json`，即 Dozen 的清单。
- 同一 LUID 上有多个物理设备时，加载器按驱动是否声明 `VK_LAYERED_DRIVER_UNDERLYING_API_D3D12_MSFT` 排序：底层是 D3D12 的设备排在原生驱动之后 `[参考: ext-src\khr-vulkan-loader-win\loader\loader_windows.c:891-947]`。因此本适配器上的 PanVK 在第一个，Dozen 在它之后。
- 这条排序需要较新的加载器。开发板上的 `vulkan-1.dll` 文件版本是 `1.3.300.0`。
- 兼容包还给每个 Vulkan 进程加载隐式层 `VK_LAYER_MSFT_driver_sorting`（清单 `dzn_layer.arm64.json`）。设环境变量 `VK_DISABLE_VKON12_DRIVER_SORTING` 可关掉它。
- Dozen 的设备名是 `Microsoft Direct3D12 (<D3D12 适配器描述>)`，驱动名是 `Dozen` 或含 `dzn`。WARP 那一台的描述是 `Microsoft Basic Render Driver`。

## OpenGL

- 系统 `opengl32.dll` 按兼容数据库定 GLOn12 的模式：模式 2 先于原生 ICD 加载 `OpenGLOn12.dll`，模式 1 在原生 ICD 失败之后才用。两种模式的规则见[系统 opengl32 的选路](../../../external/apps-dwm/README.md)的"GLOn12 映射层"一行。开发板上装兼容包之前与之后的模式未在本模块核对。
- 每个进程只在第一次 `wglChoosePixelFormat`、`wglDescribePixelFormat`、`wglSetPixelFormat` 或 `wglSwapBuffers` 时选一次 ICD，选的是该 HDC 所属适配器的 ICD，结果存进全局变量。程序的第一个 GL 窗口要在本项目适配器的显示器上，否则整个进程都是 GDI Generic。
- 适配器的 ICD 名字由 dxgkrnl 从设备软件键的 `OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags` 回答，`D3DKMTQueryAdapterInfo` 的类型是 `KMTQAITYPE_UMOPENGLINFO`，见同一文档的"dxgkrnl 怎样回答 UMOPENGLINFO"。
- 兼容包的 GLOn12 是 `arm64\OpenGLOn12.dll`。`wgltri` 在 256×256 的隐藏窗口里清成蓝底、画一个红三角形，再读回判色；它要在包的 `vulkan\` 目录里运行，因为它从 exe 所在目录解析 GL 的两个 DLL。

## 开发板实测

- 兼容包 `Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe`。
- 包里 `arm64\` 有 `vulkan_dzn.dll`、`dzn_layer.dll`、`OpenGLOn12.dll`、`OpenCLOn12.dll`、`dxil.dll`（101.8.2403.18）与 `D3D12Core.dll`（1.614.1.0）。
- 包根有 `dzn_icd.arm64.json`（`api_version 1.1.217`）与 `dzn_layer.arm64.json`。
- 安装前后 `HKLM\SOFTWARE\Khronos`（含 `WOW6432Node`）、`OpenGLDrivers` 与显示类各子键的 `Vulkan*`、`OpenCL*`、`OpenGL*` 值都没有变化。
- `vulkan-1.dll` 的文件版本是 `1.3.300.0`。
