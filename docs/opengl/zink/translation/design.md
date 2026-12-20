# zink 转换的设计

本文件写 zink 转换的输入与输出、能提供的 OpenGL 版本、本项目的构建开关与产物、已知限制与设计选择。职责与代码位置见 [README.md](README.md)。

## 概述

zink 是 mesa 的 Gallium 驱动：一次 OpenGL 调用在 zink 里换成一组 Vulkan 命令，着色器编成 SPIR-V 送进 Vulkan 驱动。zink 在第一次建屏时打开系统的 `vulkan-1.dll`，从中取 `vkGetInstanceProcAddr`、`vkGetDeviceProcAddr`，不直接链接 Vulkan 驱动。加载器找驱动的规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md) `[参考: src/gallium/drivers/zink/zink_screen.c:70]`。

本项目对 zink 本身做了两处导入与一处导出，另在 zink 之外做了两件事：单开一套 OpenGL 构建档；让 Vulkan 驱动打开 zink 要求的设备扩展。两处导入是 D3D11 纹理的 NT 句柄与全局共享句柄，以及把 D3D 的监视栅栏导入为时间线信号量，见 [D3D 互操作](../dx-interop/design.md#zink%20一侧的改动)。一处导出是把 GL 缓冲、纹理与渲染缓冲导出为 NT 句柄，导出时换成线性的可导出后备对象，见 [zink 导出 GL 对象](../export/design.md)。

编译结果在 Windows 上存进 mesa 的磁盘缓存：zink 的屏用模块文件的最后写入时间作驱动标识，换驱动包后旧条目不命中；下层的 PanVK 隐式缓存同时生效，见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`）。

## 转换的输入与输出

- 输入：程序的 OpenGL 调用，以及程序提供的窗口与像素格式。
- 输出：Vulkan 命令与 SPIR-V。SPIR-V 由 Vulkan 驱动编译成 Mali 指令，见 [Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)。
- Vulkan 命令提交到哪个设备、用哪条交换链，归 [Vulkan 驱动](../../../vulkan/README.md) 与 [Vulkan 窗口显示](../../../vulkan/wsi/README.md)。

## 能提供的 OpenGL 版本

- 版本由 mesa 的 `compute_version` 按扩展位与常量下限逐级判定，报告满足的最高一级。zink 把这些值从 Vulkan 的特性与限值换算而来，见 [OpenGL 4.x 的设计](../gl4/design.md)（`GL-ZINK-GL4`）。
- 3.2 起要求几何着色器。Mali-G610 没有这个硬件，PanVK 用计算着色器模拟几何着色器与变换反馈，zink 因此能报告到 3.3。
- 4.0 起要求曲面细分与双精度。细分由 PanVK 模拟，双精度由 zink 换成软件实现，因此 4.0 成立。
- 4.1 起要求五个常量：最大纹理与渲染缓冲 16384、立方体 15 级、三维 12 级、数组 2048 层。PanVK 在 v10 上原报 16383、16383、14 级、10 级，前四项不足；图像上限放开后满足，数组层数为 65536。
- 核心与兼容两种配置的上下文都能建。开发板上报告的版本见 [OpenGL 4.x 的测试](../gl4/testing.md)（`GL-ZINK-GL4`）的验证记录。

## 构建开关

OpenGL 库与 Vulkan 驱动用两套 meson 配置，由一个脚本参数选一套。

| 项 | 取值 | 说明 | 依据 |
|---|---|---|---|
| 脚本参数 | `pwsh -File mesa\build.ps1 -Gl -Arch arm64` | 打开 OpenGL 档 | `mesa/build.ps1` 的 `-Gl` 与 `-Arch` 参数 |
| 构建目录 | `mesa/build/gl-arm64` | 与 Vulkan 驱动的 `mesa/build/arm64` 分开 | `mesa/build.ps1` 的构建目录计算 |
| 图形 API | `-Dplatforms=windows -Dopengl=true` | 只要桌面 OpenGL；GLES、EGL、GLX、GBM 关闭 | `mesa/build.ps1` 的 OpenGL 档参数 |
| Gallium 驱动 | `-Dgallium-drivers=zink` | 只编 zink，没有软件光栅化 | `mesa/build.ps1` 的 OpenGL 档参数 |
| Vulkan 驱动 | `-Dvulkan-drivers=`（空） | OpenGL 档不编 Vulkan 驱动 | `mesa/build.ps1` 的 OpenGL 档参数 |
| panfrost Windows 后端 | `-Dpanthor-win=disabled` | 理由见下一节 | `mesa/build.ps1` 的 OpenGL 档参数 |
| mesa-clc | `-Dmesa-clc=auto` | 没有 `pan-precomp-dir` 时用系统装的那一份 | `mesa/build.ps1` 的 OpenGL 档参数 |
| 词法与语法分析器 | `win_flex`、`win_bison`（`C:\winflexbison`） | 编 GLSL 编译器要用，脚本自己补 PATH | `mesa/build.ps1` 的 PATH 段 |

### 为什么单开一档

当主档加 `-Dpanthor-win=enabled` 时，该选项在 Windows 上定义 `HAVE_LIBDRM`（mesa 根目录 `meson.build` 的 `HAVE_LIBDRM` 定义）。同一份配置里 zink 会编 libdrm 分支，用到 `drmGetDevice2`、`major()` 这类 Linux 接口 `[参考: src/gallium/drivers/zink/zink_screen.c:3819]`，clang-cl 下无法通过编译。OpenGL 档关闭这个选项，zink 经过上游的 Windows 路径。

### ARM64 档另加的两个编译参数

- `-I mesa/build/gl-arm64/shim`：脚本在这里生成 `arm_neon.h` 替身。当 UCRT 的 `wchar.h` 与 mesa 的 `ir.h` 一起编时，`float16_t` 定义冲突；替身提供同名类型绕开冲突。
- `-DXXH_VECTOR=0`：xxhash 的 C++ 部分经过标量实现，不依赖 NEON 内建。

## 产物

| 文件 | 内容 | 落点 | 依据 |
|---|---|---|---|
| `opengl32.dll` | 薄壳，导出 WGL 与 GL 1.1 入口，链接 `libgallium_wgl.dll` | `mesa/build/gl-arm64/src/gallium/targets/libgl-gdi/` | `mesa/build.ps1` 的产物检查 |
| `libgallium_wgl.dll` | 主体，含 WGL 前端与 zink | `mesa/build/gl-arm64/src/gallium/targets/wgl/` | `mesa/build.ps1` 的产物检查 |

- `libgallium_wgl.dll` 的名字取 meson 选项 `gallium-wgl-dll-name` 的缺省值（mesa 根目录 `meson.options`）。
- 打包用 `pwsh -File mesa\package.ps1 -WithGl`，两个 DLL 与 Vulkan 驱动进同一个驱动包的 `vulkan\` 目录。
- 打包时核对依赖：除系统 DLL 外只允许 `vulkan-1.dll` 与包内另一支 DLL。

## 已知限制

| 项 | 内容 | 依据 |
|---|---|---|
| 架构 | 打包只取 `build\gl-arm64`；x86 与 x64 模拟见 [32 位程序](../../loading/x86/README.md) | `mesa/package.ps1` 的 `-WithGl` 段 |
| 桌面会话 | 会话 0 的呈现失败 | [窗口显示](../window/README.md#现状) |
| NEON 替身 | 只覆盖 UCRT `wchar.h` 用到的 7 个向量类型与 15 个内建；C++ 头用到别的内建时要扩 | `mesa/build.ps1` 的替身生成段 |
| 构建档用途 | OpenGL 档是测试与打包档 | `mesa/build.ps1` 的 `-Gl` 说明 |
| 双精度 | 本 GPU 没有双精度单元，双精度运算由 zink 换成软件实现，性能低于硬件 | [OpenGL 4.x 的设计](../gl4/design.md#双精度) |
| 大图像 | 单个图像的字节数受 `maxResourceSize`（`2^32 - 1`）限制，超过时建图像返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | [OpenGL 4.x 的设计](../gl4/design.md#4.1%20的图像上限) |
| D3D 互操作 | 只在 `_WIN32` 下生效：D3D11 纹理的两种共享句柄与 D3D 监视栅栏的导入是本项目对 zink 的改动；`zink_fence_server_sync` 的点值处理在 `_WIN32` 之外也编译，二值信号量的行为不变；除这一处外，其他平台的编译路径与 `winsys_handle` 的布局不变 | [D3D 互操作 › zink 一侧的改动](../dx-interop/design.md#zink%20一侧的改动) |
| GL 对象导出 | 仅在 `_WIN32` 下改变行为：导出时换成线性的可导出后备对象，导出过的图像此后都是线性布局；多重采样、多平面与建不成线性图像的组合不能导出，仅出 NT 句柄，不报告 mip 偏移与层距 | [zink 导出 GL 对象 › 已知限制](../export/design.md#已知限制) |

- zink 硬性要求 5 个设备扩展：`VK_KHR_maintenance1`、`VK_KHR_create_renderpass2`、`VK_KHR_imageless_framebuffer`、`VK_KHR_dynamic_rendering`、`VK_KHR_descriptor_update_template` `[参考: src/gallium/drivers/zink/zink_device_info.py:62]`。Vulkan 驱动在 `src/panfrost/vulkan/panvk_vX_physical_device.c` 的扩展表里把五个全部打开。

## 设备丢失之后的批次

Vulkan 驱动报出 `VK_ERROR_DEVICE_LOST` 后，zink 置 `screen->device_lost`，日志末行为 `MESA: error: zink: DEVICE LOST!`。此后 `glFinish`、`glFlush` 结束的批次不再提交到 Vulkan 队列。

- 处置：`zink_batch.c` 的 `zink_end_batch` 在 `screen->device_lost` 时不提交，但照 `submit_queue` 结束处的状态转换把这一批标成已结束：取批号，在 `usage.mtx` 下清 `usage.unflushed` 并广播 `usage.flush`，置 `fence.submitted`；`submit_count` 不加，与提交失败的一支相同。
- 原因：不清 `unflushed` 时，`flush_batch` 随后换上新批，丢掉的那一批不再是当前批。映射这一批写过的缓冲（例如 `glGetQueryObjectui64v(GL_QUERY_RESULT)` 映射查询结果缓冲）进 `zink_batch_usage_unflushed_wait` 的多上下文分支，在 `cnd_wait(&u->flush, …)` 上无限等待，进程不退出。
- 完成判定：丢掉的批号对应的时间线值永远不会到达。`last_finished` 不更新，`fence.completed` 不置；等待方经 `zink_screen_timeline_wait` 与 `fence_wait` 返回，这两处在 `device_lost` 时一律按已完成返回，是 zink 原有的约定。查询结果等读回的内容没有被 GPU 写过，按 OpenGL 设备复位之后的未定义结果处理，不是有效数据。
- 上游：`zink_end_batch` 在同一位置直接返回，没有这一段 [参考: ext-src\mesa-main\src\gallium\drivers\zink\zink_batch.c:1009-1010]；上游的等待方改成 `while (u->unflushed)` 循环等待 [参考: 同文件:1363-1364]，同样不会因设备丢失返回。因此这一段无参考。
- 复现条件：设备丢失之后再录一批并结束它（`glFinish`），再映射这一批写过的缓冲。本树的 zink 没有主机单测框架，这一条由开发板上的设备丢失场景验证：GPU 页错误使调度组被杀之后，`glbench` 应在取查询结果处返回并退出，而不是等到运行器超时。

## 依赖的原因

- 依赖 [Vulkan 驱动](../../../vulkan/README.md)（`VK`）：zink 把每个 OpenGL 调用转成 Vulkan 调用，设备、内存、命令与交换链都由它提供；缺了它，zink 没有可用的 Vulkan 设备。
- 依赖 [Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）：kopper 复用它的交换链呈现后备缓冲；缺了它，画面无法上屏。
- 依赖 [Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）：zink 只产出 SPIR-V，Mali 指令由 Vulkan 驱动里的编译器生成；缺了它，着色器无法编译。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 单开一套 OpenGL 构建档 | 当主档加 `-Dpanthor-win=enabled` 时会定义 `HAVE_LIBDRM`，同一份配置里 zink 编 libdrm 分支，clang-cl 下无法通过编译。因此单开一档并关闭该选项。 | 在主档里加 `-Dopengl=true` | `mesa/build.ps1` 的 `-Gl` 段；mesa 根目录 `meson.build` 的 `HAVE_LIBDRM` 定义 |
| 只编 zink，不编软件光栅化 | 当进程里没有可用的 Vulkan 时，zink 无法创建上下文。因此 OpenGL 档只编 zink，画面不退回 GDI Generic。 | 同时编 softpipe | `mesa/build.ps1` 的 `-Dgallium-drivers=zink` |
| ARM64 档加 NEON 替身与 `-DXXH_VECTOR=0` | 当 UCRT 的 `wchar.h` 与 mesa 的 `ir.h` 一起编时 `float16_t` 定义冲突，xxhash 的向量实现又要 NEON 内建。因此生成头替身并把 xxhash 改用标量实现。 | 改 mesa 的头文件 | `mesa/build.ps1` 的替身生成段 |
