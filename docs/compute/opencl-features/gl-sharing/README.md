---
id: CMP-FEAT-GLSH
title: OpenGL 共享
paths:
  - mesa:src/gallium/frontends/rusticl/rusticl_wgl.h
  - mesa:src/gallium/frontends/rusticl/rusticl_wgl.c
  - mesa:src/gallium/frontends/rusticl/core/gl.rs
  - mesa:src/gallium/frontends/rusticl/core/memory.rs
  - mesa:src/gallium/frontends/rusticl/core/context.rs
  - mesa:src/gallium/frontends/rusticl/api/memory.rs
  - mesa:src/gallium/frontends/rusticl/mesa/pipe/screen.rs
  - mesa:src/gallium/frontends/rusticl/api/context.rs
  - mesa:src/gallium/frontends/rusticl/core/device.rs
  - mesa:src/gallium/frontends/rusticl/core/platform.rs
---
# OpenGL 共享

让 OpenCL 经 mesa WGL 的 GL 互操作接口与 OpenGL 共享对象：GL 一侧交出 NT 句柄，OpenCL 一侧按句柄导入。

## 职责

- 负责：`cl_khr_gl_sharing`。OpenGL 的缓冲、二维纹理与渲染缓冲当 OpenCL 内存对象读写，取得与释放时与 GL 一侧同步。
- 不负责：GL 对象的导出（zink 按 NT 句柄与布局交出对象），归 [zink 导出 GL 对象](../../../opengl/zink/export/README.md)（`GL-ZINK-EXP`）。
- 不负责：按句柄导入分配并算布局，归 [外部内存](../external/README.md)（`CMP-FEAT-EXTM`）与 gallium panfrost 的句柄导入一路。
- 不负责：EGL 与 GLX 两支。Windows 上只有 WGL。

## 开关

`cl_khr_gl_sharing` 在 Windows 上缺省报出，环境变量只作恢复手段。要关掉，在 `RUSTICL_FEATURES` 里写 `gl=0`：

```
RUSTICL_FEATURES=gl=0
```

- 只在 Windows 上认这个开关。别的平台设了也不报扩展，只写一行说明。
- 生效时机：`RUSTICL_FEATURES` 在每个进程里只读一次，在 `clGetPlatformIDs` 建平台时读；`clGetExtensionFunctionAddress` 早于建平台被调用时，在那一刻读，见 `src/gallium/frontends/rusticl/core/platform.rs`。进程启动之后改环境变量不影响本进程，要重启进程才生效。
- 缺省（不设环境变量）时不写开关行；写成 `gl=0` 时向 stderr 写一行：

  ```
  rusticl: RUSTICL_FEATURES=gl=0: cl_khr_gl_sharing is turned off
  ```

- 报扩展还要设备满足四个条件：设备有 UUID、屏能按句柄导入（`resource_from_handle` 与 `resource_get_handle` 都在）、不是软件设备、进程里有 `opengl32.dll` 的 `wglGetProcAddress` 与 `wglGetCurrentContext`（判据是 `rusticl_wgl_interop_loaded()`，见 `src/gallium/frontends/rusticl/rusticl_wgl.c` 与 `core/device.rs` 的 `is_gl_sharing_supported`）。没有 UUID 或没有 WGL 入口的设备缺省也不报，不会因为缺省报出而多报出来。电脑上的 llvmpipe 档有 UUID、也能按句柄导入，但它是软件设备，因此照样不报扩展。
- 报的扩展名与版本：`cl_khr_gl_sharing` 1.0.0 `[SDK: include/CL/cl_gl.h:51-55]`。

## 设备匹配

`clCreateContext` 与 `clGetGLContextInfoKHR` 收 `CL_GL_CONTEXT_KHR`（`HGLRC`）与 `CL_WGL_HDC_KHR`（`HDC`）：

| 步 | 做什么 |
|---|---|
| 1 | 读属性表。`CL_WGL_HDC_KHR` 缺省（或值为 NULL）时取调用线程当前的 `HDC`（`wglGetCurrentDC`） |
| 2 | 经 `wglGetProcAddress` 取 `wglMesaGLInteropQueryDeviceInfo` 等入口。取入口要求调用线程有当前 WGL 上下文 |
| 3 | 调 `wglMesaGLInteropQueryDeviceInfo`，`interop_dev_info.version` 取 4，得到 GL 设备的 UUID |
| 4 | GL 设备的 16 字节 UUID 与 OpenCL 设备的 `CL_DEVICE_UUID_KHR` 逐字节比；相同才算同一台设备 |

- 第一次取入口时调用线程要有当前 WGL 上下文；取到之后本进程记下入口，之后没有当前上下文也能用。第一次就没有当前上下文时回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` 并写原因 `no current WGL context on the calling thread`。本实现不临时建上下文：建上下文要像素格式与窗口，代价大于收益 `[推断]`。
- 两个 UUID 不等时回 `CL_INVALID_OPERATION`，日志写两个 UUID。
- `clGetGLContextInfoKHR` 按 UUID 找设备：`CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR` 给一台或空，`CL_DEVICES_FOR_GL_CONTEXT_KHR` 给同一台；找不到时回空。
- `CL_WGL_HDC_KHR`、`CL_EGL_DISPLAY_KHR`、`CL_GLX_DISPLAY_KHR` 三项同时出现两个以上时回 `CL_INVALID_OPERATION`。Windows 上 EGL 与 GLX 两支不提供，单独出现时回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` 并写原因。
- 开关没开时 `CL_GL_CONTEXT_KHR` 不被接受，`clCreateContext` 与 `clGetGLContextInfoKHR` 回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` 并写原因。
- 同时指定 D3D10、D3D11 或 D3D9 的互操作属性时按互斥回 `CL_INVALID_OPERATION`，日志写冲突的那一项。
- 上下文只支持一台设备：带 GL 上下文建上下文时，设备多于一台回 `CL_INVALID_OPERATION`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/rusticl_wgl.h` | 上下文属性的组合、互操作返回码到 OpenCL 错误码的换算；只依赖标准头，主机单测包含它 |
| `src/gallium/frontends/rusticl/rusticl_wgl.c` | 取 `opengl32.dll` 的模块句柄与六个入口：三个 `wglMesaGLInterop*`、`glClientWaitSync`、`glDeleteSync`、`glGetError`，第一次取到后记下；关导出的 NT 句柄副本；只在 Windows 编 |
| `src/gallium/frontends/rusticl/core/gl.rs` | `GLCtx::WGL`、`GLCtxManager::new` 的 Windows 一支、导出、flush 与等待 `GLsync`、设备的 UUID 比对与日志 |
| `src/gallium/frontends/rusticl/core/memory.rs` | `MemBase::from_gl`：按导出结果建 OpenCL 对象、导入成功或失败后关 NT 句柄、立方体单面的影子拷贝 |
| `src/gallium/frontends/rusticl/core/context.rs` | `import_gl_buffer`：把导出的句柄与布局交给屏的 `resource_import_win32_handle`；导入失败回 `CL_INVALID_GL_OBJECT` |
| `src/gallium/frontends/rusticl/api/memory.rs` | 六个 `clCreateFromGL*`、`clGetGLObjectInfo`、`clGetGLTextureInfo` 与取得、释放的入口检查 |
| `src/gallium/frontends/rusticl/mesa/pipe/screen.rs` | `resource_import_win32_handle` 的模板：目标、格式、行距、层数、mip 级数与偏移 |
| `src/gallium/frontends/rusticl/api/context.rs` | `clCreateContext` 与 `clGetGLContextInfoKHR` 的属性循环、开关判定与互斥 |
| `src/gallium/frontends/rusticl/core/device.rs` | `is_gl_sharing_supported` 的 Windows 一支 |
| `src/gallium/frontends/rusticl/core/platform.rs` | 开关 `gl` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：无
<!-- docs-tree:deps:end -->

- GL 对象的 NT 句柄与布局（修饰符、行距、缓冲的偏移）由 OpenGL 库的 zink 交出，见 [zink 导出 GL 对象](../../../opengl/zink/export/README.md)（`GL-ZINK-EXP`）。

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：导入、导出、取得与释放的做法与理由。
- [platform.md](platform.md)：`cl_khr_gl_sharing`、`mesa_glinterop.h` 与 WGL 的外部规则与出处。
- [reference.md](reference.md)：接口、导出结果、格式、错误码与句柄所有权。
- [testing.md](testing.md)：`clinterop` 的五项、每项判据、开发板判据、判据汇总与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板判据的机器可读写法（切片 `clinterop-gl`），由 `tools/ci/board-run.ps1` 读取；判据的文字在 [testing.md](testing.md) 的"开发板判据"一节。
