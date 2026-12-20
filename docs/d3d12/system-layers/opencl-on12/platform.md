# OpenCL 加载器与 OpenCLOn12 的平台规则

本文件写系统的 OpenCL 加载器怎样找到兼容包里的 OpenCLOn12、平台与设备怎样枚举，以及开发板上实测到的文件。本模块的设计见 [design.md](design.md)。

## 加载器怎样找 ICD

- 加载器先按注册表找原生 ICD，再按 AppX 包找映射层。包的系列名固定是 `Microsoft.D3DMappingLayers_8wekyb3d8bbwe`，加载器用的就是这个串 `[参考: ext-src\khr-opencl-icd-loader-win\loader\windows\icd_windows_apppackage.c:63]`。
- 找到包之后，加载器按架构取包里的 `OpenCLOn12.dll`：ARM64 进程取 `arm64\`，x64 取 `x64\`，x86 取 `x86\`。
- 兼容包不经注册表登记；开发板实测，安装前后 `HKLM\SOFTWARE\Khronos` 下的 `OpenCL*` 值不变。
- 原生 ICD 与 OpenCLOn12 两个平台并列列出，顺序由加载器决定。程序要按平台名或设备名选，不能按序号 0 选。

## 平台与设备的属性

- OpenCLOn12 按 DXCore 的 `D3D12_CORE_COMPUTE` 属性列适配器 `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:138]`。这一属性由 DXCore 从 D3D12 用户态驱动的能力回答推导；本驱动在开发板上的回答未验证。
- 平台名含 `OpenCLOn12`，`clprobe -platform OpenCLOn12` 用它选中。设备名是本项目适配器的名称。
- 设备报 `cl_khr_device_uuid` 时，`CL_DEVICE_LUID_KHR` 与 `CL_DEVICE_LUID_VALID_KHR` 可读，用于核对选中的是本 GPU 还是同名的虚拟显示器。OpenCLOn12 的设备是否报这一扩展未验证。
- 内核编译要 `DXIL.dll`。开发板的 `C:\Windows\System32` 下没有它，只能用兼容包里的一份 `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:295]`。

## 开发板实测

- 兼容包 `Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe`，`InstallLocation` 是 `C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe`。
- 包里 `arm64\`、`x64\`、`x86\` 各有一份 `OpenCLOn12.dll`；包里另有 `clon12compiler.dll` 与 `dxil.dll`（101.8.2403.18）。
- DXCore 只列出本 GPU 与 Microsoft Basic Render Driver 两台适配器。DXGI 则列出三台：与本 GPU 同名同 ID 的虚拟显示器、本 GPU 与 Microsoft Basic Render Driver。
- 兼容包安装前后 `HKLM\SOFTWARE\Khronos`（含 `WOW6432Node`）下的 `OpenCL*`、`OpenGL*` 与 `Vulkan*` 值没有变化。
