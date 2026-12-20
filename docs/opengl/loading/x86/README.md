---
id: GL-LOAD-X86
title: 32 位程序
paths:
  - mesa/build.ps1
  - mesa/cross/i686-clangcl.txt
  - mesa/package.ps1
  - umdfwd/wglshim.c
  - umdfwd/shimcore.h
  - driver/rk3588gpu.inf
  - tools/build.ps1
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
---
# 32 位程序

为 x86 程序与 x64 模拟程序提供 OpenGL 与 Vulkan 驱动：x86 进程加载 x86 实体，x64 模拟进程经 ARM64X 垫片加载 x64 实体。

## 职责

- 负责：x86 的 Vulkan 驱动与 OpenGL 库的构建档、多架构打包、四个 `*Wow` 注册值与入包核对。
- 负责：注册名 `libgallium_wgl.dll` 与 `vulkan_panfrost.dll` 上的 ARM64X 垫片：导出、分派、实体装载与失败诊断。
- 负责：32 位进程与其余两档共用的 KMD 结构边界。
- 不负责：ARM64 原生程序的加载，归[程序自带 opengl32](../app-local/README.md)（`GL-LOAD-LOCAL`）与[系统 opengl32 使用 GPU](../system-icd/README.md)（`GL-LOAD-SYS`）。
- 不负责：D3D 用户态驱动的多架构，归[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`）。
- 不负责：注册值写进哪个 INF，归[图形接口注册迁移](../../../install/package/api-registration/README.md)（`INS-PKG-APIR`）。

## 各类进程读什么

| 进程 | OpenGL（dxgkrnl 提供的值） | Vulkan（加载器读的值） | 依据 |
|---|---|---|---|
| x86（WOW64） | `OpenGLDriverNameWow`、`OpenGLVersionWow`、`OpenGLFlagsWow` | `VulkanDriverNameWow` | `dxgkrnl` 的反汇编 |
| x64 模拟 | `OpenGLDriverName` 一组：dxgkrnl 没有 OpenGL 的 x64 值 | `VulkanDriverName`：x64 模拟进程的 `IsWow64Process` 为 FALSE | `dxgkrnl` 反汇编中的字符串 |

- 逐条依据见[程序与 dwm](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| x86 构建与多架构打包 | `GL-LOAD-X86-BLD` | x86 两档的交叉构建；包收 x86 实体与 i686 清单 | `mesa/build.ps1` 的 `-Arch x86` 分支；`mesa/package.ps1` 的 `-WithX86` 段；`mesa/cross/i686-clangcl.txt` |
| 垫片的导出与分派 | `GL-LOAD-X86-SHIM` | 注册名上的 51 个导出逐个转调同目录实体；实体缺失时返回各接口的失败值 | `umdfwd/wglshim.c` 的 `rk_init`、`DrvSwapBuffers`、`stw_make_current` |
| 实体装载与失败诊断 | `GL-LOAD-X86-ENT` | 按视图选实体名，用全路径装载；缺导出时写一行诊断 | `umdfwd/shimcore.h` 的 `rk_load_entity`、`rk_proc`、`rk_report_missing`、`rk_ensure` |
| 注册值与入包核对 | `GL-LOAD-X86-REG` | 四个 `*Wow` 值与收件行；包内垫片两个视图、六个实体与两份清单的核对 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`、`[Gpu_CopyFiles]`；`tools/build.ps1` 的 `Test-ShimDll`、`Test-IcdShim` |
| 32 位结构边界 | `GL-LOAD-X86-ABI` | 25 个结构与回调表在 i686、x86_64、aarch64 三档下的字段偏移 | mesa 源码 `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` 的结构誊写、`D3DDDI_DEVICECALLBACKS`、`D3DDDI_ADAPTERCALLBACKS` |

## 组件现状

| 进程 | 已有组件 | 尚未完成 |
|---|---|---|
| x86 | x86 版 `libgallium_wgl_x86.dll`、`vulkan_panfrost_x86.dll` 与 `panfrost_icd.i686.json`；INF 的四个 `*Wow` 值；驱动包 `wddm\` 收齐 | 无。开发板上已通过，见 [testing.md](testing.md) |
| x64 模拟 | x64 版实体与 ARM64X 垫片 DLL；Mesa 多架构包；驱动包 `wddm\` 收齐 | 无。开发板上已通过，见 [testing.md](testing.md) |

- 64 位注册名 `vulkan_panfrost.dll`、`libgallium_wgl.dll` 是 ARM64X 垫片 DLL：每个导出是原型完整的函数。第一次调用时装同目录实体，ARM64 视图装 `*_arm64.dll`，ARM64EC 视图装 `*_x64.dll`，之后直接转调。
- 垫片与 D3D 用户态驱动的纯转发不同。D3D 运行时用 `LOAD_WITH_ALTERED_SEARCH_PATH` 装载，转发串的目标能解析到同目录。系统 Vulkan 加载器 1.3.300 与系统 `opengl32` 都用标志 0 装载；纯转发在开发板上取不到导出，返回错误 127，原生程序与 x64 程序都退到 GDI Generic 或找不到设备。因此这两个注册名改成含代码的垫片（开发板实测）。
- D3D 用户态驱动已有 x86 与 x64 版。Vulkan 硬件呈现在进程里创建 D3D11 设备，x86、x64 版会用到它们。
- 开发板已有 `System32` 与 `SysWOW64` 两套 Vulkan 加载器，也有 `SysWOW64\opengl32.dll`（开发板实测）。

## 注册与驱动包集成

- INF 在适配器软件键写四个 `*Wow` 值：`VulkanDriverNameWow` 指 `%13%\panfrost_icd.i686.json`，`OpenGLDriverNameWow` 指 `%13%\libgallium_wgl_x86.dll`，`OpenGLVersionWow` 为 2，`OpenGLFlagsWow` 为 1。类型与取值与原生四个值一一相同。
- 驱动包 `wddm\` 收整套 ICD 件：注册名 `vulkan_panfrost.dll`、`libgallium_wgl.dll` 是 ARM64X 垫片 DLL；三架构实体（`*_arm64`、`*_x64`、`*_x86`）与两份 ICD 清单同目录装进 `%13%`。i686 清单的 `library_path` 是 `.\vulkan_panfrost_x86.dll`，原生程序读到的 aarch64 清单仍指 `.\vulkan_panfrost.dll`。
- 32 位进程不经垫片：ARM64X 映像装不进 32 位进程，`Wow` 值直接指 x86 实体。

## 构建

1. 在仓库根目录构建 x86 Vulkan 驱动：

   ```
   pwsh -File mesa\build.ps1 -Arch x86
   ```

   结果：`mesa\build\x86\src\panfrost\vulkan\` 生成驱动与 `panfrost_icd.i686.json`。

2. 构建 x86 OpenGL 库：

   ```
   pwsh -File mesa\build.ps1 -Gl -Arch x86
   ```

   结果：`mesa\build\gl-x86\src\gallium\targets\` 生成 `opengl32.dll` 与 `libgallium_wgl.dll`。

3. 核对三个 DLL 的机器类型、导出与依赖：

   ```
   pwsh -File umdfwd\peview.ps1 -Quiet -Path <用分号分隔的三个 DLL 路径>
   ```

   结果：每个 `VIEW` 行均为 `machine=x86`。Vulkan 驱动有 3 个 `vk_icd*` 导出。`dumpbin /dependents` 只列系统 DLL；`opengl32.dll` 还可依赖同目录的 `libgallium_wgl.dll`。

4. 打多架构 Mesa 包，x86 实体与 i686 清单由此进驱动包：

   ```
   pwsh -File mesa\package.ps1 -WithGl -WithX64 -WithX86
   ```

   结果：`mesa\out\<时间戳>\` 中生成 `vulkan_panfrost_x86.dll`、`libgallium_wgl_x86.dll` 与 `panfrost_icd.i686.json`，机器类型与依赖在打包时核对。

- 独立源码工作树的构建命令要同时传入 `-Src` 与 `-BuildDir`。
- 混合 CRT 不引入 VC 运行库依赖，工具链写在 `mesa/cross/i686-clangcl.txt`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build.ps1` | `-Arch x86` 与 `-Gl -Arch x86` 两档：`x64_x86` 工具链、交叉文件、`-Test` 拒绝 |
| `mesa/cross/i686-clangcl.txt` | x86 的 meson 交叉文件：目标三元组、链接器与混合 CRT |
| `mesa/package.ps1` | `-WithX86`：核对 x86 驱动的机器类型、导出与依赖，收 x86 实体与 i686 清单，改写清单的 `library_path` |
| `umdfwd/wglshim.c`、`umdfwd/shimcore.h` | 注册名 `libgallium_wgl.dll` 的 ARM64X 垫片 |
| `driver/rk3588gpu.inf` | `[Gpu_Software_AddReg]` 的四个 `*Wow` 值；`[Gpu_CopyFiles]` 的收件行 |
| `tools/build.ps1` | `Test-ShimDll`、`Test-IcdShim` 核两个视图与实体；`Test-PeMachine` 核六个实体的机器类型 |
| mesa 源码 `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` | 25 个结构与回调表的誊写，三档字段偏移一致 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenGL 转换与窗口](../../zink/README.md)（`GL-ZINK`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：五个微模块的工作原理、依赖的原因与设计选择。
- [testing.md](testing.md)：开发板验证记录。
