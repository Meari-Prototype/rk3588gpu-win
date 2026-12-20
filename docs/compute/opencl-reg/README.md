---
id: CMP-REG
title: OpenCL 注册与多架构
paths: []
---
# OpenCL 注册与多架构

本模块解决一件事：让 OpenCL 的 ICD 被加载器按名字找到，并让原生 ARM64、x64 模拟与 32 位三类进程都装得进。三个小模块按注册、加载形态、入包三步衔接。

先后是这样的：[ICD 注册](icd/README.md)（`CMP-REG-ICD`）先把驱动名写进注册位置：普通变体写进 GPU 的 INF 软件键，只计算变体不在显示类，由安装脚本写 Khronos 全局键。[x64 与 x86](multi-arch/README.md)（`CMP-REG-ARCH`）再决定每一档的产物形态：x64 模拟进程经 ARM64X 转发 DLL，32 位进程要另编 x86 版。[打包](package/README.md)（`CMP-REG-PKG`）最后把这些文件收进驱动包，并核对机器类型与导出。

## 三类进程怎样加载

加载器由 Windows 提供，驱动包不带。三个进程各用一份加载器，读一个注册值，装一份实体。

| 进程 | 加载器 | 读的值 | 加载器装的文件 |
|---|---|---|---|
| 原生 ARM64 | `System32\OpenCL.dll`，原生视图 | `OpenCLDriverName` | `%13%\RusticlOpenCL.dll` 垫片，由它装 `RusticlOpenCL_arm64.dll` |
| x64 模拟 | 同一个 `OpenCL.dll`，ARM64EC 视图 | `OpenCLDriverName` | 同一个垫片的 ARM64EC 视图，由它装 `RusticlOpenCL_x64.dll` |
| 32 位 x86 | `SysWOW64\OpenCL.dll` | `OpenCLDriverNameWow` | `%13%\RusticlOpenCL_x86.dll`，不经垫片 |

- 三个进程都只看到一个 rusticl 平台，设备是 `Mali-G610 MC4 (Panfrost)`。三个架构的进程经加载器都在开发板上核过（开发板实测：`clprobe -loader` 都是 6/6，各一个 rusticl 平台；x64 模拟进程装的是垫片与 `_x64` 实体，32 位进程只装 `_x86` 实体）。验证记录见 [x64 与 x86 的测试](multi-arch/testing.md)。
- `System32` 那份是 ARM64X 映像，原生与 x64 模拟两个进程都用它；32 位进程装不进 ARM64X 映像，只能用 `SysWOW64` 的 x86 那份。
- 两个值写在 GPU 适配器软件键的同一段，类型都是 `REG_MULTI_SZ`；取值与依据见 [ICD 注册](icd/README.md)的"INF 里的注册值"一节。
- 两份加载器都是 Windows 组件；版本、大小与导出数见 [ICD 注册](icd/README.md)的"加载器由 Windows 提供"一节。
- 垫片的两个视图各装哪份实体，见 [x64 与 x86](multi-arch/README.md)的"垫片与三份实体的命名、谁装谁"一节。

## 带哪些文件

- OpenCL 包由 `mesa/package-opencl.ps1` 现出，有八件：四件 DLL、三个探针与一份 `build-info.txt`，另加一份 `SHA256SUMS`。
- 四件 DLL 是垫片 `RusticlOpenCL.dll` 与三份实体 `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll`。
- 四件 DLL 进驱动包的 `wddm\`，由 GPU 的 INF 装进 `%13%`；三个探针进包根的 `opencl\`，不装进系统，板上从包目录直接运行。
- 包里没有 `OpenCL.dll`：加载器用系统自带的那份。
- 每件的大小、收件清单与核对项见 [打包](package/README.md)的"包里的文件"一节。

## 两种变体怎样注册

| 变体 | 注册方式 | 文件装到哪 |
|---|---|---|
| 普通变体 | GPU 的 INF 写 `OpenCLDriverName` 与 `OpenCLDriverNameWow` | `%13%`，随 INF 装 |
| 只计算变体 | 安装脚本写两把 Khronos 全局键 | `C:\rock5t\gpu\opencl\`，装完驱动后拷贝 |

- 只计算变体的设备类是 `ComputeAccelerator`，不在显示类，加载器按适配器找不到它。
- 两把键、值名与取值见 [ICD 注册](icd/README.md)的"只计算变体的注册"一表；值名是 DLL 的绝对路径，类型 `REG_DWORD`，数据 0。
- 装回普通变体或卸载时，两把键与那个目录都删掉。
- 同一个 DLL 出现在两个路径上会被算成两个平台。一处只留一套。

## 共用什么

| 共用 | 内容 | 写在哪 |
|---|---|---|
| 加载器的查找来源 | 环境变量、D3DKMT、设备管理器、应用包、全局键五条来源，以及排序与去重 | [工具链](../opencl-build/toolchain/README.md)（`CMP-BLD-TOOL`） |
| 注册值的名字 | 64 位加载器读 `OpenCLDriverName`，32 位加载器在 WOW64 下读 `OpenCLDriverNameWow` | [计算接口](../README.md)（`CMP`）的[计算接口的注册规则](../README.md#计算接口的注册规则) |
| 被注册的产物 | `RusticlOpenCL.dll` 与各档实体，导出表只有三个 ICD 导出名 | [rusticl Windows 移植](../rusticl-win/README.md)（`CMP-RCL`） |
| 驱动包的结构 | 哪一档进哪个目录、核对脚本与自检行 | [驱动包](../../install/package/README.md)（`INS-PKG`） |

## 边界

| 不管什么 | 归谁 |
|---|---|
| DLL 的内容、导出表、版本资源与文件名 | [rusticl Windows 移植](../rusticl-win/README.md)（`CMP-RCL`） |
| ICD 加载器本身的查找规则 | [计算接口](../README.md)（`CMP`）与[工具链](../opencl-build/toolchain/README.md)（`CMP-BLD-TOOL`） |
| ARM64X 转发 DLL 的生成脚本、两个视图的核对 | [转发 DLL 与多架构](../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`） |
| 驱动包的组成、安装与恢复 | [安装与发布](../../install/README.md)（`INS`） |

## 下级模块

<!-- docs-tree:begin -->
- [ICD 注册](icd/README.md)（`CMP-REG-ICD`）：INF 写 OpenCL 的驱动名；只计算变体由安装脚本写 Khronos 全局键。
- [x64 与 x86](multi-arch/README.md)（`CMP-REG-ARCH`）：x64 进程经 ARM64X 转发 DLL；x86 版 rusticl。
- [打包](package/README.md)（`CMP-REG-PKG`）：打包时收件，核对机器类型与导出。
<!-- docs-tree:end -->
