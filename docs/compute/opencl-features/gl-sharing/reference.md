# OpenGL 共享的参考

- 文档号：`CMP-FEAT-GLSH`。

本文件写 `cl_khr_gl_sharing` 用到的接口、结构与错误码。做法见 [design.md](design.md)，开关与设备匹配见 [README.md](README.md)，外部规则与出处见 [platform.md](platform.md)，测试见 [testing.md](testing.md)。

## 扩展

| 扩展 | 版本 | 提供条件 |
|---|---|---|
| `cl_khr_gl_sharing` | 1.0.0 | 只在 Windows 上；`RUSTICL_FEATURES` 含 `gl`，且设备有 UUID、屏有 `resource_from_handle` 与 `resource_get_handle`、不是软件设备 |

缺省不报。没报时相关入口仍可从平台取到地址，调用按上下文检查拒绝。

## 入口

OpenCL 一侧的九个入口在 `cl_icd_dispatch` 里占固定槽位，按 `cl_icd.h` 的写法装入：

| 入口 | 作用 |
|---|---|
| `clCreateFromGLBuffer` | 把一个 GL 缓冲接到 `cl_mem` |
| `clCreateFromGLTexture`（1.2 起） | 把一张 GL 纹理接到 `cl_mem` |
| `clCreateFromGLTexture2D` | 同上，目标只收二维一类 |
| `clCreateFromGLTexture3D` | 同上，目标只收 `GL_TEXTURE_3D` |
| `clCreateFromGLRenderbuffer` | 把一个 GL 渲染缓冲接到 `cl_mem` |
| `clEnqueueAcquireGLObjects` | 把 GL 对象交给 OpenCL 使用 |
| `clEnqueueReleaseGLObjects` | 把 GL 对象交回 GL |
| `clGetGLObjectInfo` | 查对象的 GL 类型与名字 |
| `clGetGLTextureInfo` | 查 `CL_GL_MIPMAP_LEVEL` 与 `CL_GL_TEXTURE_TARGET` |

Mesa 的 GL 互操作入口经 `opengl32.dll` 的 `wglGetProcAddress` 取：

| 入口 | 作用 |
|---|---|
| `wglMesaGLInteropQueryDeviceInfo` | 取 GL 设备的 UUID（建上下文时用） |
| `wglMesaGLInteropExportObject` | 导出一个 GL 对象的 NT 句柄、行距与修饰符 |
| `wglMesaGLInteropFlushObjects` | 把此前的 GL 命令推下去，可选地交出一个 `GLsync` |
| `glClientWaitSync` | 等一个 `GLsync` 完成 |
| `glDeleteSync` | 删除一个 `GLsync` |
| `glGetError` | 等待失败时取 GL 的错误码，只用于日志 |

真正取入口要调用线程有当前 WGL 上下文。本实现第一次取到时记下全部入口，之后没有当前上下文也能用；第一次就取不到时回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR`，日志写入口名或 `no current WGL context on the calling thread`。

`clCreateContext` 的属性循环认 `CL_CONTEXT_PLATFORM`、`CL_CONTEXT_INTEROP_USER_SYNC`、GL 的两项与 D3D 的互操作项（同时指定多种互操作时按互斥拒绝）。`clGetGLContextInfoKHR` 只认 `CL_CONTEXT_PLATFORM`（用 `get_ref()` 校验平台对象）、`CL_EGL_DISPLAY_KHR`、`CL_GL_CONTEXT_KHR`、`CL_GLX_DISPLAY_KHR` 与 `CL_WGL_HDC_KHR`，带 `CL_CONTEXT_INTEROP_USER_SYNC` 或 D3D 项回 `CL_INVALID_PROPERTY`。测试程序先带平台查，失败再按不带平台查一次，兼容不认平台的实现；NVIDIA 的驱动要求带上平台。

## 导出的结果

`mesa_glinterop_export_out`（`include/GL/mesa_glinterop.h`）里与导入有关的字段：

| 字段 | 缓冲 | 图像 |
|---|---|---|
| `win32_handle` | NT 句柄副本，归调用方关闭 | 同左 |
| `internal_format` | `GL_NONE` | GL 的内部格式，换算成 CL 格式 |
| `buf_offset` / `buf_size` | 缓冲起点与长度 | 0 |
| `width` / `height` / `depth` | 0 | 纹理的宽高深 |
| `stride` | 0 | 真实行距 |
| `modifier` | `0x00ffffffffffffff`（`DRM_FORMAT_MOD_INVALID`） | `0`（`DRM_FORMAT_MOD_LINEAR`） |
| `view_numlevels` / `view_numlayers` | 0 | `view_numlevels` 是视图的级数，用于判断多层纹理的级数；`view_numlayers` 本实现不读，层数取自 `depth` 与 `array_size` |

`st_interop_export_object` 只在 `in->version >= 2` 时填 `stride`、`modifier`，本项目取版本 2。缓冲的起点是 `buf_offset + winsys_handle.offset`。

## 对象与格式

| GL 目标 | `pipe_texture_target` | 要求 |
|---|---|---|
| `GL_ARRAY_BUFFER`、`GL_TEXTURE_BUFFER` | `PIPE_BUFFER` | 长度非 0 |
| `GL_TEXTURE_2D`、`GL_TEXTURE_RECTANGLE` | `PIPE_TEXTURE_2D`、`PIPE_TEXTURE_RECT` | 采样数 1；只导入第 0 级（层数为 1），mip 级数不限 |
| `GL_RENDERBUFFER` | `PIPE_TEXTURE_2D` | 采样数 1 |
| `GL_TEXTURE_2D_ARRAY` | `PIPE_TEXTURE_2D_ARRAY` | 一级 mip |
| `GL_TEXTURE_3D` | `PIPE_TEXTURE_3D` | 一级 mip |
| `GL_TEXTURE_CUBE_MAP` | `PIPE_TEXTURE_CUBE`，6 层 | 一级 mip |

一维纹理与一维数组不在支持范围。格式由 `internal_format` 换出 CL 图像格式，再换成 pipe 格式；`panfrost_resource_from_handle` 只收平面数为 1、屏能建的格式。

## 错误码

| 错误码 | 什么时候 |
|---|---|
| `CL_INVALID_CONTEXT` | 上下文不是从 GL 上下文建的 |
| `CL_INVALID_VALUE` | `flags` 不合、纹理目标不属于该入口、`clGetGLTextureInfo` 的查询项不认识 |
| `CL_INVALID_PROPERTY` | `clGetGLContextInfoKHR` 或 `clCreateContext` 的属性表带了不认识的项 |
| `CL_INVALID_PLATFORM` | 属性表里的 `CL_CONTEXT_PLATFORM` 不是有效的平台对象 |
| `CL_INVALID_MIP_LEVEL` | `miplevel` 大于 0 |
| `CL_INVALID_GL_OBJECT` | 对象不是 GL 对象；导入失败（目标、级数、层数、修饰符、格式、行距、偏移、大小不合，或分配打不开）；多层纹理的分配比一级 mip 的布局大 |
| `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` | 取不到 WGL 入口，或上下文与设备的共享组不符 |
| `CL_OUT_OF_RESOURCES` | `glClientWaitSync` 回 `GL_WAIT_FAILED` |
| `CL_OUT_OF_HOST_MEMORY` | `internal_format` 换不出 CL 格式，或立方体的影子拷贝分配失败 |

## 句柄与同步的所有权

- `win32_handle` 由 OpenCL 一侧关：导入成功之后立即关，导入在任何一步失败时由 `GLExportManager` 的 `Drop` 关。gallium panfrost 导入之后 BO 自己持有打开的引用，不接管这个句柄。
- `GLsync` 由 `st_interop_flush_objects` 建，rusticl 等到完成后删除；等待失败时同样删除。
- `fence_fd` 不用：Windows 上没有可导入的 fence fd。
- release 不同步；应用在 `clEnqueueReleaseGLObjects` 之后要自己 `clFinish` 或 `clWaitForEvents`，再使用 GL 对象。

## 依据

- `include/GL/mesa_glinterop.h`：`mesa_glinterop_export_out` 的字段与 `win32_handle` 的关闭约定、`mesa_glinterop_flush_out` 的 `sync` 与 `fence_fd`。
- `src/mesa/state_tracker/st_interop.c`：`st_interop_export_object` 填 `stride`、`modifier` 的条件；`st_interop_flush_objects` 在没有当前上下文时回空 `GLsync`。
- `src/gallium/frontends/wgl/stw_ext_interop.c`、`stw_getprocaddress.c`：三个 `wglMesaGLInterop*` 入口的换算与给出方式。
- `src/gallium/drivers/panfrost/pan_resource.c`：没有表面描述时的布局与拒绝。
- `src/gallium/frontends/rusticl/core/gl.rs`、`api/memory.rs`、`rusticl_wgl.c`：导出、导入与取得、释放。
