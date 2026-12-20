---
id: GL-ZINK
title: OpenGL 转换与窗口
paths: []
---
# OpenGL 转换与窗口

本中模块覆盖 OpenGL 库的三件事：[zink 转换](translation/README.md)把 OpenGL 调用转换成 Vulkan 调用；[窗口显示](window/README.md)把画面经 kopper 送到 Vulkan 交换链；[OpenGL 4.x](gl4/README.md)报告并验证 4.0～4.6 的能力。

zink 建在本项目的 Vulkan 驱动之上：转换后的调用与画面都由 [Vulkan 驱动](../../vulkan/README.md)执行与呈现。程序怎样加载本项目的 OpenGL 库归 [OpenGL 加载方式](../loading/README.md)（`GL-LOAD`）。

## 一次 SwapBuffers 的全过程

前提：程序已加载本项目的 `libgallium_wgl.dll`，见[加载方式](../loading/README.md)。第一次建屏时，WGL 前端创建 zink 屏；zink 经系统的 `vulkan-1.dll` 取 `vkGetInstanceProcAddr` 与 `vkGetDeviceProcAddr`，由 Vulkan 加载器按 ICD 注册找到本项目的 Vulkan 驱动 `[参考: src/gallium/drivers/zink/zink_screen.c:70]`。kopper 用窗口句柄创建 `VkWin32SurfaceKHR` 与交换链 `[参考: src/gallium/frontends/wgl/stw_st.c:135；src/gallium/drivers/zink/zink_kopper.c:117]`。

每帧画面按下表到窗口。逐条依据见[窗口显示](window/README.md#SwapBuffers%20的调用链)。

| # | 组件 | 做什么 | 详细说明 |
|---|---|---|---|
| 1 | opengl32 与 WGL 前端 | `SwapBuffers` 到 `DrvSwapBuffers`；双缓冲先 flush，按交换间隔在 CPU 上等待 | [窗口显示](window/README.md#SwapBuffers%20的调用链) |
| 2 | wgl 目标与 zink | wgl 目标调 zink 的 `flush_frontbuffer`，kopper 呈现后备缓冲，发出 `vkQueuePresentKHR` | 同上 |
| 3 | Vulkan 驱动 | 提交命令并经硬件呈现交给 dwm | [Vulkan 窗口显示与应用验证](../../vulkan/wsi/README.md) |
| 4 | 窗口 | 画面到屏幕 | [桌面会话中的显示](../../vulkan/wsi/session-display/README.md) |

## GL 调用与 Vulkan 侧的分工

- 不经上一节呈现链的 GL 调用，由 zink 转换成 Vulkan 调用，由本项目的 Vulkan 驱动执行，见 [zink 转换](translation/README.md)。
- D3D 的纹理、渲染目标与缓冲可注册成 GL 对象，由 GL 与 D3D 分别读写；三条路线的选择与两侧的同步归 [D3D 互操作](dx-interop/README.md)（`GL-ZINK-DXI`）。
- GL 缓冲、纹理与渲染缓冲可导出为 NT 句柄，供 OpenCL 的 OpenGL 共享打开；导出时换成线性的可导出后备对象、报告修饰符与行距，归 [zink 导出 GL 对象](export/README.md)（`GL-ZINK-EXP`）。
- 转换出的 SPIR-V 由 Vulkan 驱动编译成 Mali 指令，见 [Mali 编译器](../../umd-common/shader-compiler/compiler/README.md)。
- 设备、显存、命令提交与交换链归 [Vulkan 驱动](../../vulkan/README.md)。

## 现在没实现的部分

| 项 | 现状 | 说明 |
|---|---|---|
| 会话 0 呈现 | 失败，交换链被锁存失败 | [窗口显示](window/README.md#现状) |
| GLES、EGL、GLX | 构建时关闭，只有桌面 OpenGL | [构建开关](translation/design.md#构建开关) |
| 4.0～4.6 的验证 | 按探针 `glprobe` 的各组代表功能验证，未运行 OpenGL 一致性测试 | [OpenGL 4.x](gl4/testing.md) |
| D3D 互操作的多重采样与深度模板 | 注册被拒绝：多重采样在判定阶段拒绝，深度模板没有副本路线 | [D3D 互操作](dx-interop/design.md#已知限制) |
| D3D9 立方体纹理的副本 | 只收应用交过共享句柄的立方体纹理 | [D3D 互操作](dx-interop/design.md#已知限制) |

- zink 的代码本项目改了三处，都仅在 Windows 上生效：导入 D3D11 纹理的 NT 句柄与全局句柄，把 D3D 的监视栅栏导入为时间线信号量，以及把 GL 对象导出为 NT 句柄。其余是构建配置与 Vulkan 驱动侧的扩展支持，见 [zink 转换](translation/README.md)、[D3D 互操作](dx-interop/README.md)与 [zink 导出 GL 对象](export/README.md)。
- OpenGL 库只编了 zink。当进程里没有可用的 Vulkan 时，zink 无法创建上下文，画面不退回 GDI Generic `[参考: src/gallium/targets/wgl/wgl.c:113]`。

## 下级模块

<!-- docs-tree:begin -->
- [zink 转换](translation/README.md)（`GL-ZINK-XLAT`）：把 OpenGL 调用转换为 Vulkan 调用。
- [窗口显示](window/README.md)（`GL-ZINK-WIN`）：双缓冲窗口的显示。
- [OpenGL 4.x](gl4/README.md)（`GL-ZINK-GL4`）：报告并验证 4.0～4.6：细分由 PanVK 模拟，双精度由 zink 软件降低。
- [OpenGL ES 上下文](gles/README.md)（`GL-ZINK-GLES`）：Windows 程序经 ANGLE 在 D3D11 上使用 OpenGL ES，本驱动只提供桌面 OpenGL。
- [D3D 互操作](dx-interop/README.md)（`GL-ZINK-DXI`）：WGL_NV_DX_interop2：OpenGL 直接使用 D3D9、D3D11 的资源。
- [zink 导出 GL 对象](export/README.md)（`GL-ZINK-EXP`）：zink 在 Windows 上把 GL 缓冲、纹理与渲染缓冲导出为 NT 句柄：导出时换成线性的可导出后备对象并专用分配，报 `DRM_FORMAT_MOD_LINEAR` 与真实行距，每块内存的句柄只取一次。OpenCL 的 OpenGL 共享用它。
<!-- docs-tree:end -->
