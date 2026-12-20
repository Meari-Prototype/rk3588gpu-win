# OpenGL 共享的设计

- 文档号：`CMP-FEAT-GLSH`。

本文件写 `cl_khr_gl_sharing` 在 Windows 上的做法。外部规则与出处见 [platform.md](platform.md)，接口、错误码与日志见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。依据里的代码路径相对 mesa 源码树 `src/`；`driver/` 与 `docs/` 相对主仓库。

共享的对象有缓冲、纹理与渲染缓冲三种。应用建上下文时用 `CL_GL_CONTEXT_KHR` 与 `CL_WGL_HDC_KHR` 指定本进程的 GL 上下文，设备匹配按 GL 设备的 16 字节 UUID 与 `CL_DEVICE_UUID_KHR` 逐字节比，不按 LUID。导入与导出都走 mesa 的 GL 互操作接口，不另开通道。

## 导入

应用用 `clCreateFromGLBuffer` 或 `clCreateFromGLTexture` 把一个 GL 对象接到 OpenCL 内存对象上。OpenCL 一侧从 GL 对象取到 `mesa_glinterop_export_out` 的几项：NT 句柄、行距（`stride`）、偏移（`offset`）、修饰符、宽高深与 `internal_format`。前四项交给屏的 `resource_from_handle`（`WINSYS_HANDLE_TYPE_WIN32_HANDLE`）当 `winsys_handle` 用，修饰符为 `DRM_FORMAT_MOD_INVALID` 时按线性处理。zink 在这些对象上装的 `resource_get_handle` 给出 NT 句柄，修饰符与行距照导出的值，见 [zink 导出 GL 对象](../../../opengl/zink/export/README.md)（`GL-ZINK-EXP`）。

PanVK 导出的分配没有 `RKG_SURF_PRIV`：资源级私有数据的前 56 字节（头部）全 0，其后另带描述块。gallium panfrost 按 NT 句柄打开之后按头部把这种分配识别为"没有表面描述"，按句柄给出的行距、偏移、修饰符与模板算布局；判定次序、支持的形状、大小核对与拒绝原因写在[外部内存与信号量的做法 › 没有表面描述的分配](../external/design.md#没有表面描述的分配)，这里不重复。要点：

- 布局用 D3D12 与 gallium 两个前端共用的 `pan_wddm_shared_layout`，不在 gallium panfrost 里另写一份。
- 线性时行距要装得下一行像素；布局总长加偏移不超过分配字节数，按字节精确比较。
- 本进程建出的布局要与共用布局函数计算出的布局逐项相同，不同时按不可信输入拒绝。
- 拒绝时 rusticl 返回 `CL_INVALID_GL_OBJECT`，日志写模板格式与采样数、目标、宽高深、层数、`view_numlevels` 与原因。

目标是按 GL 对象换算出来的：缓冲对应 `PIPE_BUFFER`，`GL_TEXTURE_2D` 与 `GL_TEXTURE_RECTANGLE` 对应二维与矩形，`GL_TEXTURE_2D_ARRAY`、`GL_TEXTURE_3D` 与 `GL_TEXTURE_CUBE_MAP` 对应二维数组、三维与立方体。采样数大于 1 的图像拒绝，与有表面描述一路的 `check_layers` 同一口径。二维数组、三维与立方体只收一级 mip。立方体导入整张六层；按单个面建的 OpenCL 对象由 rusticl 建影子拷贝，工作队列在取得与释放时把该面拷进、拷回影子。多级 mip 加多层的组合拒绝，因为导出结果只给视图的 `view_numlevels`，不给纹理的 mip 级数，层距算不对。

句柄的所有权归 OpenCL：`mesa_glinterop_export_out.win32_handle` 的注释写明"must be closed by the caller using CloseHandle()"。导入成功或失败之后都由 OpenCL 一侧关掉这个句柄；gallium panfrost 导入之后 BO 自己持有打开的引用，不接管这个句柄。这与外部内存的导入方向相反：那里的 NT 句柄由应用持有，导入不转移所有权。

## 多层纹理的 mip 级数

多层纹理（`GL_TEXTURE_2D_ARRAY`、`GL_TEXTURE_3D`、`GL_TEXTURE_CUBE_MAP`）的层距由 mip 级数决定，只收一级 mip。级数取 `mesa_glinterop_export_out.view_numlevels`。普通纹理在 Mesa 里没有填这一项（`Attrib.NumLevels` 为 0），导出结果也是 0，导入侧按 1 级处理；`glTextureView` 报的是视图自己的级数，可能少于底层纹理实际有的级数。

这两种"导出的级数不能证明只有一级"的情形用分配大小作为最后的判据：布局按一级 mip 算，`RKG_ALLOC_PRIV2.Size` 正好等于一级布局的字节数时才收；更大说明分配里还有没报出的 mip，rusticl 回 `CL_INVALID_GL_OBJECT`，gallium 的拒绝行写层数、级数（未知写 0）、一级布局需要的字节数与分配字节数。`RKG_ALLOC_PRIV2.Size` 是请求字节数，多级 mip 的分配更大；按字节相等判，不按页取整。

已知限制：分配本来就比分给这张纹理的一级布局大（例如纹理从更大的分配里子分配）时，这种输入与"有没报出的 mip"无法区分，按不可信输入拒绝。本实现只为导出用专用分配的情形保证能收：zink 在 Windows 上可导出的对象用专用分配。单层纹理（二维、矩形、缓冲）不受这条限制：只导入第 0 级，第 0 级的布局与级数无关。

## 导出

`clCreateFromGLBuffer`、`clCreateFromGLTexture` 与两个旧入口（`clCreateFromGLTexture2D`、`clCreateFromGLTexture3D`）先把应用的 GL 对象交给 `GLCtxManager::export_object`，由它调 WGL 的 `wglMesaGLInteropExportObject`。入口经 `opengl32.dll` 的 `wglGetProcAddress` 取，第一次取要求调用线程有当前 WGL 上下文；取到之后把入口记下来，之后没有当前上下文也能用。原因：取得与释放 OpenCL 对象不要求 GL 上下文是当前的，规范只说有当前上下文时此前的 GL 命令要排在取得之前完成。取不到入口时回 `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` 并在日志写入口名。

导出之前先 flush 一次。flush 用 `mesa_glinterop_flush_out` 的版本 1，`sync` 指向一个 `GLsync`，`fence_fd` 为 `NULL`；Windows 上没有可导入的 fence fd，zink 的 `fence_get_fd` 取的是 SYNC_FD，Windows 上没有这种句柄。Mesa 只在调用线程有当前上下文时建 `GLsync`：取得之后在同一线程上用 `glClientWaitSync(sync, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED)` 等到完成，再 `glDeleteSync`；为空（调用线程没有当前上下文）时不等。原因：`st_interop_flush_objects` 在没有当前上下文时直接返回空 sync，有当前上下文时在同一个线程上就能等，不需要另建共享上下文与隐藏窗口。

`glClientWaitSync` 回 `GL_ALREADY_SIGNALED` 或 `GL_CONDITION_SATISFIED` 表示完成；`GL_TIMEOUT_EXPIRED` 在限时等待里才出现，这里不限时，出现时再等一次；`GL_WAIT_FAILED` 与表外的值按失败处理，回 `CL_OUT_OF_RESOURCES`，日志写 `glGetError` 的值与对象。`glDeleteSync` 无论等完还是失败都调用一次，免得泄漏 sync 对象。

导出结果与导入有关的有：NT 句柄、`internal_format`、`buf_offset` 与 `buf_size`、宽高深、`stride`、`modifier`。缓冲的 `internal_format` 为 `GL_NONE`，宽高深为 0，`buf_size` 是长度；图像报真实宽高深，行距为真实值，修饰符报 `0`（`DRM_FORMAT_MOD_LINEAR`），缓冲的修饰符报 `0x00ffffffffffffff`（`DRM_FORMAT_MOD_INVALID`，导入侧按线性处理）。`offset` 为缓冲的 `buf_offset`，图像为 0。每次导出交出一个由调用方关闭的 NT 句柄副本。

## 取得与释放

`clEnqueueAcquireGLObjects` 在应用调用它的线程上 flush（见"导出"），取得 `GLsync` 时等完再入队；没有当前上下文时不等，规范要求应用自己保证此前的 GL 命令做完。`clEnqueueReleaseGLObjects` 不做额外同步：规范要求应用在释放之后自己用 `clWaitForEvents` 或 `clFinish` 保证 CL 做完，再使用 GL 对象。立方体单面的对象在取得时把该面拷进影子，释放时拷回。

成功入队后各写一行日志，格式照 D3D11 共享的两行，扩展名换成 `cl_khr_gl_sharing`：

```
rusticl: cl_khr_gl_sharing: clEnqueueAcquireGLObjects: memory object = <地址> count = <个数> sync path = gl sync result = CL_SUCCESS
rusticl: cl_khr_gl_sharing: clEnqueueReleaseGLObjects: memory object = <地址> count = <个数> sync path = none result = CL_SUCCESS
```

`sync path` 为 `gl sync` 表示导出得到 `GLsync` 并在应用线程上等完，为 `none` 表示没有当前上下文、或这是 release。对象数为 0 时不写这一行。

## 日志与错误码

- 拒绝导入时 rusticl 回 `CL_INVALID_GL_OBJECT`；具体原因（目标、级数、层数、修饰符、格式、行距、偏移、大小）由 gallium panfrost 的拒绝行写出，写对象、字段与取值。
- `glClientWaitSync` 失败时写 `GLsync` 的地址、`glGetError` 的值与 `glClientWaitSync failed`。
- `wglMesaGLInterop*` 的失败按 `MESA_GLINTEROP_*` 换成 OpenCL 错误码，与上游 `interop_to_cl_error` 逐项相同；入口取不到时单独写入口名或"没有当前上下文"。
