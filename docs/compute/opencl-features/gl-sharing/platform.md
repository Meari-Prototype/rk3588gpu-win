# OpenGL 共享的外部规则

- 文档号：`CMP-FEAT-GLSH`。

本文件收本模块依据的外部规则与出处，不写本项目的做法：OpenCL 规范对 `cl_khr_gl_sharing` 的规定、mesa 的 GL 互操作接口，以及 Windows 上 WGL 对上下文与入口的要求。本项目的做法见 [README.md](README.md)、[design.md](design.md) 与 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## OpenCL 规范

### 扩展与上下文

| 项 | 规则 | 出处 |
|---|---|---|
| 扩展名与版本 | `cl_khr_gl_sharing` 1.0.0 | [SDK: include/CL/cl_gl.h:51-55] |
| 与 GL 上下文关联的属性 | `CL_GL_CONTEXT_KHR` 是 OpenGL 的上下文句柄，`CL_WGL_HDC_KHR` 是创建该上下文用的 Windows `HDC`；缺省值都是 0 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3314-3348] |
| 三种窗口系统绑定 | 同一份属性表只能指定 CGL、EGL、GLX、WGL 中的一种；与 D3D10、D3D11 的互操作属性同时指定时回 `CL_INVALID_OPERATION` | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3383-3400、3469-3496] |
| 不支持用户同步 | OpenCL 与 OpenGL 共享不支持 `CL_CONTEXT_INTEROP_USER_SYNC`，带这一项建上下文回相应的错误码 | [参考: ext-src\opencl-docs\api\opencl_platform_layer.asciidoc:3414-3417] |

### clGetGLContextInfoKHR

| 项 | 规则 | 出处 |
|---|---|---|
| 属性表 | 与 `clCreateContext` 的属性表格式和合法内容相同，必须指向一个有效的 GL 上下文或 GL share group | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:17234-17237] |
| 两项查询 | `CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR` 回当前对应的那一台设备，`CL_DEVICES_FOR_GL_CONTEXT_KHR` 回全部可能对应的设备 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:17255-17270] |
| 没有对应设备 | 不报错，`param_value_size_ret` 为 0 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:17275-17278] |
| 错误码 | 上下文与 share group 无效、同一块 GPU 上不能共享时回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR`；窗口系统绑定不支持时回 `CL_INVALID_OPERATION` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:17279-17300] |

规范没有把 `CL_CONTEXT_PLATFORM` 单列进这一项的属性表，但说合法内容与 `clCreateContext` 相同。NVIDIA 的驱动要求带上平台，本项目的 rusticl 也认这一项；测试程序先带平台查、失败再按不带平台查一次，兼容不认平台的实现。

### 建对象

| 项 | 规则 | 出处 |
|---|---|---|
| 缓冲 | `clCreateFromGLBuffer` 的错误表含 `CL_INVALID_CONTEXT`、`CL_INVALID_VALUE`、`CL_INVALID_GL_OBJECT`（不是 buffer、没有数据存储、长度为 0） | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:1974-2036] |
| 纹理 | `clCreateFromGLTexture` 按 `target` 与 `miplevel` 建对象；`miplevel` 大于 0 而实现不支持时回 `CL_INVALID_MIP_LEVEL` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5221-5360] |
| 渲染缓冲 | `clCreateFromGLRenderbuffer` 对多重采样的渲染缓冲回 `CL_INVALID_OPERATION`，不是渲染缓冲回 `CL_INVALID_GL_OBJECT` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:5405-5480] |
| 格式表 | GL 内部格式与 OpenCL 图像格式一一对应；表外格式由实现决定收不收 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:3556-3630] |

### 取得与释放

| 项 | 规则 | 出处 |
|---|---|---|
| 取得前的 GL 命令 | 调用线程绑定了 GL 上下文时，取得之前在这个上下文上发出的、影响这些对象的 GL 命令要在取得之后的 CL 命令之前完成 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7698-7712] |
| 取得与释放的错误表 | `CL_INVALID_VALUE`、`CL_INVALID_MEM_OBJECT`、`CL_INVALID_COMMAND_QUEUE`、`CL_INVALID_CONTEXT`、`CL_INVALID_GL_OBJECT`、`CL_INVALID_EVENT_WAIT_LIST`、`CL_OUT_OF_RESOURCES`、`CL_OUT_OF_HOST_MEMORY` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7722-7745、7824-7847] |
| 释放后的 GL 命令 | 释放之后的 GL 命令要排在 CL 的写之后；实现不做额外同步时，应用要在释放后用 `clWaitForEvents` 或 `clFinish` 保证 CL 做完 | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7790-7822] |
| 0 个对象的空调用 | `num_objects` 为 0 且对象表为 `NULL` 时什么也不做、回 `CL_SUCCESS` | [参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:7720-7722、7822-7824] |

## mesa 的 GL 互操作接口

`include/GL/mesa_glinterop.h` 是 mesa 给 OpenCL 一侧的接口，只用 C 结构体与函数指针，不依赖 GLX 或 EGL 头：

| 项 | 规则 | 出处 |
|---|---|---|
| 导出结果 | `mesa_glinterop_export_out` 给出 NT 句柄（Windows）、`internal_format`、缓冲的 `buf_offset` 与 `buf_size`、宽高深、`stride`、`modifier`、视图的 `view_minlevel` 与 `view_numlevels` | [参考: mesa\src\mesa-26.0.8\include\GL\mesa_glinterop.h:226-293] |
| NT 句柄的关闭 | `win32_handle` 的注释写明"must be closed by the caller using CloseHandle()" | [参考: mesa\src\mesa-26.0.8\include\GL\mesa_glinterop.h:247-250] |
| flush 的输出 | `mesa_glinterop_flush_out` 的 `sync` 是调用方给的非空指针时，由实现填入一个 `GLsync`；`fence_fd` 是 POSIX 的 fence fd，Windows 上不用 | [参考: mesa\src\mesa-26.0.8\include\GL\mesa_glinterop.h:295-315] |
| WGL 三个入口 | `wglMesaGLInteropQueryDeviceInfo`、`wglMesaGLInteropExportObject`、`wglMesaGLInteropFlushObjects` 的签名与 GLX、EGL 的同名入口一一对应，只是把 display 与 context 换成 `HDC` 与 `HGLRC` | [参考: mesa\src\mesa-26.0.8\include\GL\mesa_glinterop.h:341-418] |
| 三个入口的给出方式 | WGL 前端的 `stw_getprocaddress.c` 把三个 `wglMesaGLInterop*` 放进 `wglGetProcAddress` 的表 | [参考: mesa\src\mesa-26.0.8\src\gallium\frontends\wgl\stw_getprocaddress.c:98-103] |
| 设备查询 | `st_interop_query_device_info` 填 `mesa_glinterop_device_info`，版本 4 起带 16 字节 `device_uuid` | [参考: mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c:37-70] |
| 导出的目标与对象 | `st_interop_export_object` 只接受 `mesa_glinterop_export_in` 列出的目标；渲染缓冲的宽或高为 0 时回 `MESA_GLINTEROP_INVALID_OBJECT` | [参考: mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c:80-161] |
| 多重采样的渲染缓冲 | 渲染缓冲的 `NumSamples > 1` 时回 `MESA_GLINTEROP_INVALID_OPERATION` | [参考: mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c:156-161] |
| 视图的级数与层数 | 导出的是纹理视图时，`view_numlevels` 与 `view_numlayers` 取视图自己的 `Attrib.NumLevels` 与 `Attrib.NumLayers`；普通纹理不填 `NumLevels` | [参考: mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c:244-249] |
| 没有当前上下文时的 flush | `st_interop_flush_objects` 只在调用线程有当前 GL 上下文、且调用方给了 `sync` 指针时建 `GLsync`；没有当前上下文时回空 | [参考: mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c:381-410] |
| 返回码到 OpenCL 错误码 | `MESA_GLINTEROP_INVALID_TARGET` 与 `INVALID_OBJECT` 换成 `CL_INVALID_GL_OBJECT`，`INVALID_OPERATION` 换成 `CL_INVALID_OPERATION`，`INVALID_MIP_LEVEL` 换成 `CL_INVALID_MIP_LEVEL` | [参考: mesa\src\mesa-26.0.8\src\gallium\frontends\rusticl\core\gl.rs:912-924] |

## WGL

Windows 上向后起的 GL 入口只能用 `wglGetProcAddress` 取，它要求调用线程有当前 WGL 上下文；GL 1.1 的入口仍在 `opengl32.dll` 的导出表里。应用建上下文要一个窗口或设备上下文的 `HDC` 与 `ChoosePixelFormat`、`SetPixelFormat`，这三项在 `gdi32.dll` 与 `user32.dll`。测试程序为此建一个 1x1、`WS_POPUP` 的隐藏窗口，从不 `ShowWindow`、不 `SwapBuffers`；`mesa_glinterop.h` 已给出需要的三个 WGL 入口类型，不必包含 `<GL/wglext.h>`。

`get_proc_address` 的取法与返回空时的原因写在 [design.md](design.md) 的"导出"一节；`glClientWaitSync` 的四种返回值与超时语义见 `GL/glext.h` 的 `PFNGLCLIENTWAITSYNCPROC` 与 OpenGL 4.6 规范第 4.1 节。

## 出处的本地路径

| 文件 | 内容 |
|---|---|
| `ext-src\opencl-docs\api\cl_khr_gl_sharing.asciidoc` | 扩展规约：新增入口、上下文属性、Issues |
| `ext-src\opencl-docs\api\opencl_platform_layer.asciidoc` | 平台层：上下文属性、互操作互斥 |
| `ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc` | 运行时层：`clGetGLContextInfoKHR`、建对象、取得与释放 |
| `mesa\src\mesa-26.0.8\include\GL\mesa_glinterop.h` | mesa 的 GL 互操作结构体与三个 WGL 入口 |
| `mesa\src\mesa-26.0.8\src\mesa\state_tracker\st_interop.c` | 导出、设备查询、flush 的同步语义 |
| `mesa\src\mesa-26.0.8\src\gallium\frontends\wgl\stw_ext_interop.c`、`stw_getprocaddress.c` | 三个 WGL 入口的换算与给出方式 |
| `mesa\src\mesa-26.0.8\include\CL\cl_gl.h` | OpenCL 一侧的类型、常量与错误码 |
