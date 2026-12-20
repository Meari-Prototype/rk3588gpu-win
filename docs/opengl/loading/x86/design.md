# 32 位程序的设计

本文件写 32 位程序五个微模块的工作原理、结构边界与设计选择。注册值与验证结论见 [README.md](README.md)。

## 概述

x86 程序不经垫片：加载器与 dxgkrnl 为它读 `*Wow` 注册值，值直接指 x86 实体。x64 模拟程序读名称里没有 `Wow` 的值，值指注册名，注册名上是 ARM64X 垫片 DLL。垫片有两个视图，原生视图装 `*_arm64.dll`，ARM64EC 视图装 `*_x64.dll`；两个视图共用一份源码与 `shimcore.h`，各自的导出表在 `wglshim.c` 里实现。

五个微模块按一条链衔接：构建与打包产出实体与清单，注册值与入包核对把文件与注册值对起来，垫片让 64 位进程装到实体，结构边界保证 x86 的 UMD 与 KMD 之间传的结构与 WDK 一致。

## GL-LOAD-X86-BLD x86 构建与多架构打包

### 触发条件

当需要 32 位程序或 x64 模拟程序的驱动件时，运行两档构建与一次多架构打包。

### 流程

1. `mesa\build.ps1 -Arch x86` 调 `vcvarsall x64_x86` 建立 32 位工具链。
2. 构建参数传入 `--cross-file cross\i686-clangcl.txt` 与 `--native-file cross\build-x64-clangcl.txt`；后者只供构建机上的探测。
3. 构建目录是 `mesa\build\x86`；`-Gl -Arch x86` 的目录是 `mesa\build\gl-x86`。
4. `mesa\package.ps1 -WithX86` 先核对 x86 Vulkan 驱动：机器类型为 14C、导出名与要求的一致、依赖只有系统 DLL 与 `api-ms-win-*`。
5. 加 `-WithGl` 时再核对 x86 的 `opengl32.dll` 与 `libgallium_wgl.dll` 的机器类型与依赖。这两个文件只核对，不进包。
6. 收件时 x86 Vulkan 实体改名为 `vulkan_panfrost_x86.dll`，WGL 实体改名为 `libgallium_wgl_x86.dll`。
7. i686 清单的字段照构建产物，`library_path` 先写板上路径；`tools/build.ps1` 组包时改写成相对形式 `.\vulkan_panfrost_x86.dll`。

### 为什么 x86 要单独的构建档

当主档以 ARM64 为目标时，编出的映像装不进 32 位进程，加载时返回错误 193。因此 x86 的 Vulkan 与 OpenGL 各有一档，都用 32 位工具链与 x86 的交叉文件。产物不经垫片，直接作为 `Wow` 值的目标。

### 为什么用混合 CRT

当目标机器上没有 VC 运行库时，依赖 `VCRUNTIME140.dll` 的 DLL 装载失败。因此 x86 档以 `/MT` 编译并链接 `ucrt.lib`，只依赖系统的 `ucrtbase.dll`。

## GL-LOAD-X86-SHIM 垫片的导出与分派

### 触发条件

当 64 位进程第一次调用注册名上的任一导出时，该导出先调 `rk_ensure`，初始化后转调实体。

### 流程

1. `rk_init` 调 `rk_load_entity` 装同目录实体。
2. 实体装载成功后，`rk_init` 用 `rk_proc` 逐个解析 51 个名字：19 个 `Drv*`、3 个 `st_*`、27 个 `stw_*`、2 个 `glapi`。
3. 每个导出按 Mesa 头文件写全原型；参数与返回值按原标量种类声明，枚举按 4 字节的 `int` 传。
4. 导出先调 `rk_ensure`。函数指针非空时直接转调，为空时返回本接口的失败值。
5. 失败值：`BOOL` 返回 FALSE，指针返回 NULL，`DHGLRC` 返回 0，`VOID` 直接返回。返回 `LONG`、`INT`、`int` 的导出中，像素格式与调色板的五个返回 0；三个 GL 互操作导出 `stw_interop_query_device_info`、`stw_interop_export_object`、`stw_interop_flush_objects` 返回 `MESA_GLINTEROP_UNSUPPORTED`（10），因为它们的 0 是 `MESA_GLINTEROP_SUCCESS` `[参考: mesa/src/mesa-26.0.8/include/GL/mesa_glinterop.h:83-95]`。逐个函数的失败值写在 `umdfwd/wglshim.c` 的文件头。

### 为什么每个导出都要写全原型

当 ARM64EC 视图调 x64 实体时，调用经函数指针间接进行，编译器按原型生成出口转换。原型与实体不一致时，转换按错误的参数布局执行，参数错位。因此每个导出按 Mesa 头文件写全原型，不用无原型的汇编跳转。

### 并发与加锁

- 不加锁。初始化由 `InitOnceExecuteOnce` 保证每进程一次，导出指针在初始化完成后只读。
- 导出本身不做状态维护，转调实体后由实体处理线程与上下文。

## GL-LOAD-X86-ENT 实体装载与失败诊断

### 触发条件

当 `rk_ensure` 第一次调用 `InitOnceExecuteOnce` 时，回调 `rk_init` 运行一次。

### 流程

1. `rk_load_entity` 用 `GetModuleFileNameW` 取垫片自己的全路径。垫片以 `/NOENTRY` 装载，无法获得 `HINSTANCE`，因此用链接器提供的 `__ImageBase`。
2. 把路径里的文件名换成视图对应的实体名，保留目录前缀，得到实体全路径。
3. 用 `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)` 装载实体。
4. 装载失败不重试，`g_rkEntity` 留 NULL，各导出按失败值返回。
5. `rk_proc` 解析失败时只记第一个名字与缺失总数，`rk_report_missing` 一次写进诊断。
6. `rk_fail` 用 `OutputDebugStringA` 输出一行：`RKSHIM <注册名> view <视图>: <操作> failed for <实体全路径>, GetLastError <码>`。

### 视图与实体名

| 编译期宏 | 视图 | 实体 |
|---|---|---|
| `_M_ARM64` | `arm64` | `RK_FWD_ARM64` 加 `.dll` |
| `_M_ARM64EC` | `arm64ec` | `RK_FWD_X64` 加 `.dll` |
| `_M_AMD64` | `x64` | `RK_FWD_X64` 加 `.dll` |

- 三个宏由构建脚本以 `/D` 传入，都是不含扩展名的基名。

### 为什么不放在 DllMain

当在 DllMain 里装载 DLL 时，进程持有加载器锁，装载可能死锁。因此垫片以 `/NOENTRY` 装载，没有 DllMain，初始化放在第一次导出调用的 `InitOnceExecuteOnce` 回调里。

### 为什么不引入 CRT

当垫片依赖 CRT 时，会引入 VC 运行库依赖，机器上没有该运行库就装载失败。因此以 `/Zl` 编译，字符串处理只用 `lstrcpyW`、`WideCharToMultiByte` 与自写的十进制转换，导入表只有 `kernel32.dll`。

## GL-LOAD-X86-REG 注册值与入包核对

### 触发条件

当安装驱动包时，INF 写注册值；当 `tools/build.ps1` 组包时，核对包内文件。

### 流程

1. `[Gpu_Software_AddReg]` 段写四个 `*Wow` 值，都是 `%13%` 全路径：`VulkanDriverNameWow` 指 i686 清单，`OpenGLDriverNameWow` 指 `libgallium_wgl_x86.dll`，`OpenGLVersionWow` 与 `OpenGLFlagsWow` 是 DWORD。
2. `[Gpu_CopyFiles]` 段收六个实体、两个注册名与两份清单。
3. `Test-PeMachine` 核六个实体的机器类型：`0xAA64`、`0x8664`、`0x014C` 各两个。
4. `Test-ShimDll` 经 `Get-PeViews` 读两个视图：`Arm64X` 为真、视图数为 2；每个视图的机器类型对、导出名与同目录实体逐条相同、没有转发导出、导入只有系统 DLL。
5. 两份 ICD 清单在包内改写 `library_path`：aarch64 指 `.\vulkan_panfrost.dll`，i686 指 `.\vulkan_panfrost_x86.dll`。

### 为什么要核视图而不是只核机器类型

当注册名上是纯 ARM64 或纯 x64 文件时，另一侧进程加载失败，报告错误 193，找不到驱动。因此核两个视图的机器类型，不能只看文件头的 machine。

## GL-LOAD-X86-ABI 32 位结构边界

### 触发条件

当 x86 的用户态驱动与内核驱动之间传回调结构与参数结构时。

### 结构对照

- GPU 虚拟地址与 GPU 大小的字段固定为 64 位，不随 CPU 指针缩窄 `[SDK: shared/d3dukmdt.h:206-209]`。
- Windows 的 `D3DKMT_PTR` 保留本机指针类型，WOW64 转换层处理布局差异 `[SDK: shared/d3dukmdt.h:153-177]`。
- `D3DDDI_DEVICECALLBACKS`、`D3DDDI_ADAPTERCALLBACKS` 与参数结构共 25 个，按 i686、x86_64、aarch64 三档逐成员对照 WDK。字段偏移一致；预留尾部的结构只要求不比 WDK 短。
- 回调参数结构的尾部照 WDK 保留联合形式。`UINT64` 成员使联合 8 字节对齐，32 位 x86 上 `D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` 的联合落在偏移 16；把指针单独誊成字段会落在偏移 12，运行时按偏移 16 读，读到 0。
- 回调表只读前缀内的成员，调用方按任何不低于该块的接口版本编译，成员偏移都相同。

### 为什么尾部用联合

当结构按 WDK 的联合誊写时，`UINT64` 成员决定对齐与偏移，三档都与运行时一致。因此保留联合形式，不把联合展开成单个字段。

### 与 WGL 路径无关的编译警告

- x86 编译器报告 `glthread_draw_unroll.c` 的调用约定警告。只有 DRI 前端的 `dri_create_context` 初始化 `glthread` `[参考: src/gallium/frontends/dri/dri_context.c:211]`。WGL 路径不用 DRI 前端，这条警告不影响本模块。

## 依赖的原因

- 依赖 [zink 转换](../../zink/translation/README.md)（`GL-ZINK-XLAT`）：x86 的 OpenGL 库是同一套 zink 与 WGL 前端；缺了它，32 位程序没有可加载的 OpenGL 实现。
- 依赖 [Vulkan 驱动](../../../vulkan/README.md)（`VK`）：x86 实体由 Vulkan 驱动的 x86 构建档产出；缺了它，i686 清单指向的文件不存在。
- 依赖 [驱动包](../../../install/package/README.md)（`INS-PKG`）：实体与清单经驱动包装进 `%13%`；缺了它，注册值指不到文件，本模块无法在开发板上验证。
- 依赖 [kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）：结构边界对的是用户态驱动与内核驱动之间的接口；缺了它，x86 的提交无法发出。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 注册名放含代码的垫片 | 当系统加载器用标志 0 装载时，转发串的目标解析不到驱动库目录，取导出时返回错误 127。因此垫片自己用全路径装同目录实体，再按完整原型转调。 | 纯转发导出 | 开发板实测 |
| 初始化放在首次调用的 `InitOnceExecuteOnce` 回调 | DllMain 里进程持有加载器锁，在锁内装载 DLL 会死锁。因此以 `/NOENTRY` 装载，初始化延到首次导出调用。 | 在 DllMain 里装载实体 | `umdfwd/shimcore.h` 的文件头说明 |
| 32 位进程直接装 x86 实体，不经垫片 | ARM64X 映像装不进 32 位进程。因此 `Wow` 值直接指 x86 实体与 i686 清单。 | 让 32 位进程也经垫片加载 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` 段 |
| x86 用混合 CRT | 当机器上没有 VC 运行库时，依赖 `VCRUNTIME140.dll` 的 DLL 装载失败。因此 `/MT` 编译加 `ucrt.lib`。 | 动态链接 VC 运行库 | `mesa/cross/i686-clangcl.txt` |
| 回调参数结构的尾部保留联合 | 32 位 x86 上单独誊指针会让联合落在偏移 12，运行时按偏移 16 读，读到 0。因此保留联合，由 `UINT64` 成员决定对齐。 | 把指针单独誊成字段 | `pan_wddm_xport_d3dddi.c` 的 `D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` |
