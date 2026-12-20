---
id: GL
title: OpenGL 库
paths: []
---
# OpenGL 库

OpenGL 库是 mesa 的 zink 驱动与 WGL 前端编成的 `libgallium_wgl.dll`。程序怎样加载这份库，与加载之后的转换、显示，分归两个中模块。

## 组件总览

| 中模块 | 管什么 | 下级小模块 |
|---|---|---|
| [OpenGL 加载方式](loading/README.md)（`GL-LOAD`） | 决定进程里加载哪一份 OpenGL 库 | 程序自带 opengl32、系统 opengl32 使用 GPU、32 位程序 |
| [OpenGL 转换与窗口](zink/README.md)（`GL-ZINK`） | 把 OpenGL 调用转换成 Vulkan 调用；双缓冲窗口的显示 | zink 转换、窗口显示 |

加载方式决定进程里取哪一份 `libgallium_wgl.dll`。这份库的 WGL 前端与 zink 再把 OpenGL 调用转换成 Vulkan 调用，由本项目的 Vulkan 驱动执行。zink 的代码本项目改了两处：导入 D3D11 纹理的 NT 句柄与全局句柄，把 D3D 的监视栅栏导入为时间线信号量；其余是构建配置与 Vulkan 驱动侧的扩展支持，见 [zink 转换](zink/translation/README.md)（`GL-ZINK-XLAT`）与 [D3D 互操作](zink/dx-interop/README.md)（`GL-ZINK-DXI`）。

## 跨中模块的流程：从进程启动到一帧上屏

1. 加载：Windows 加载器先找程序目录。程序目录放了 Mesa 的 `opengl32.dll` 时，加载经过程序自带路。程序目录没有时，系统 `opengl32.dll` 按 ICD 注册加载，注册值挂在 GPU 适配器的软件键上。见 [OpenGL 加载方式 › 怎样选择加载方式](loading/README.md#怎样选择加载方式)。
2. 渲染与显示：两条路加载的是同一份 `libgallium_wgl.dll`。一次 `SwapBuffers` 经 WGL 前端与 kopper 呈现后备缓冲，发出 `vkQueuePresentKHR`。之后的呈现归 Vulkan 驱动，见 [OpenGL 转换与窗口 › 一次 SwapBuffers 的全过程](zink/README.md#一次%20SwapBuffers%20的全过程)。

32 位程序的驱动件已编成。系统 opengl32 这一条路按 INF 的四个 `*Wow` 值注册；程序自带这一路用 x86 版两个 DLL。见 [32 位程序](loading/x86/README.md)。

## 与其他大模块的接口

### Vulkan 驱动

- zink 是 Vulkan 驱动之上的消费者：经系统的 `vulkan-1.dll` 取 `vkGetInstanceProcAddr` 与 `vkGetDeviceProcAddr`，由加载器按 ICD 注册找到本项目的 Vulkan 驱动 `[参考: src/gallium/drivers/zink/zink_screen.c:70]`。Vulkan 驱动本身见 [Vulkan 驱动](../vulkan/README.md)。
- kopper 用窗口句柄创建 `VkWin32SurfaceKHR` 与交换链，复用 [Vulkan 窗口显示与应用验证](../vulkan/wsi/README.md)的交换链，见 [窗口显示](zink/window/README.md)。
- 当进程里没有可用的 Vulkan 时，zink 无法创建上下文，画面不退回 GDI Generic。GLES、EGL、GLX 在构建时关闭，只有桌面 OpenGL，见 [zink 转换 › 构建开关](zink/translation/design.md#构建开关)。

### 用户态公共层

- 转换出的 SPIR-V 由 [Mali 编译器](../umd-common/shader-compiler/compiler/README.md)编成 Mali 指令。
- 建分配、提交与同步经 [kmod Windows 后端](../umd-common/kmod-win/README.md)，与 Vulkan 驱动同一条路径。

### 安装与发布

- 程序自带路：`opengl32.dll` 与 `libgallium_wgl.dll` 随 PanVK 出在驱动包里。`mesa/package.ps1` 的 `-WithGl` 段把两个文件放进包的 `vulkan\` 目录，用的时候手工复制到程序目录，见 [程序自带 opengl32 › 怎样用](loading/app-local/README.md#怎样用)。
- 系统 ICD 路：`OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags` 三个注册值挂在 GPU 内核驱动适配器的软件键上，`libgallium_wgl.dll` 随 ICD 三件一起装进驱动库。三个值写在 `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` 段，收件行在 `[Gpu_CopyFiles]` 段，见 [图形接口注册迁移](../install/package/api-registration/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [OpenGL 加载方式](loading/README.md)（`GL-LOAD`）
- [OpenGL 转换与窗口](zink/README.md)（`GL-ZINK`）
<!-- docs-tree:end -->
