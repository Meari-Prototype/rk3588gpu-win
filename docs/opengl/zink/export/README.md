---
id: GL-ZINK-EXP
title: zink 导出 GL 对象
paths:
  - mesa:src/gallium/drivers/zink/zink_export_win32.h
  - mesa:src/gallium/drivers/zink/zink_export_win32_test.c
  - mesa:src/gallium/drivers/zink/zink_resource.c
  - mesa:src/gallium/drivers/zink/zink_types.h
  - mesa:src/gallium/drivers/zink/zink_batch.c
  - mesa:src/gallium/drivers/zink/zink_screen.c
  - mesa/tests/glprobe/glprobe_glx.h
---
# zink 导出 GL 对象

zink 在 Windows 上把 GL 缓冲、纹理与渲染缓冲导出为 NT 句柄：导出时换成线性的可导出后备对象并专用分配，报告 `DRM_FORMAT_MOD_LINEAR` 与真实行距，每块内存的句柄仅取一次。OpenCL 的 OpenGL 共享使用这条路径。

## 职责

- 负责：`pipe_screen::resource_get_handle` 在 Windows 上的实现，即 `wglMesaGLInteropExportObject` 经 `st_interop_export_object` 调到 zink 的那一段。
- 负责：判定一个 GL 对象能否导出；不能导出时写出原因。
- 负责：没有按可导出方式建的对象，在导出时换成可导出的线性后备对象，内容复制过去，各上下文重新取绑定。
- 负责：取 NT 句柄并交出副本，报告修饰符、行距与缓冲的偏移。
- 不负责：导入一侧。OpenCL 按句柄、行距与修饰符打开对象，归 [OpenGL 共享](../../../compute/opencl-features/gl-sharing/README.md)（`CMP-FEAT-GLSH`）。
- 不负责：两侧的同步。OpenCL 经 `wglMesaGLInteropFlushObjects` 取得 `GLsync`，在 CPU 上等待它完成；本模块不导出同步对象。
- 不负责：Vulkan 内存的导出与私有数据，归 [内存的 Win32 外部句柄](../../../vulkan/device-memory/win32-external/README.md)（`VK-DEV-W32X`）。
- 不负责：方向相反的导入（D3D 资源注册成 GL 对象），归 [D3D 互操作](../dx-interop/README.md)（`GL-ZINK-DXI`）。

## 导出的结果

| 对象 | 句柄 | 修饰符 | 行距 | 偏移 |
|---|---|---|---|---|
| 缓冲 | NT 句柄的副本 | `0x00ffffffffffffff`（`DRM_FORMAT_MOD_INVALID`） | 不填 | 后备对象在内存里的偏移；`st_interop` 把它加进 `buf_offset` |
| 二维纹理、矩形纹理、渲染缓冲、二维数组、三维纹理 | NT 句柄的副本 | `0`（`DRM_FORMAT_MOD_LINEAR`） | Vulkan 驱动对层 0、级 0 报告的行距 | 层 0、级 0 的偏移；专用分配时为 0 |

- 句柄由调用方关闭（`mesa_glinterop.h` 的约定）。同一对象导出多次，每次交出一个独立的副本。
- 导出不报告 mip 偏移与层距：`st_interop` 的输出结构仅有 `stride` 与 `modifier` 两项布局字段。导入方按线性布局规则自行计算层距。
- 不能导出的对象（多重采样、多平面、窗口系统图像、导入来的对象、用户内存、稀疏资源、建不成线性后备对象的格式）返回失败，`wglMesaGLInteropExportObject` 返回 `MESA_GLINTEROP_OUT_OF_HOST_MEMORY`（2），日志写出原因。判定次序见[设计 › 判定次序](design.md#判定次序)。

## 日志

日志经 mesa 的 `mesa_log` 写出，前缀 `MESA: error:` 或 `MESA: info:`。

- 拒绝行：`zink: win32 export rejected: res=<指针> target=<pipe 目标> format=<格式名> <字段>=<取值> (<原因名>)`。同一原因仅写第一次，此后计数。
- 第一次成功导出写一行 `zink: win32 export: … stride=<行距> rebind=<0|1>`，此后计数。
- 屏销毁时写一行汇总：`zink: win32 export summary: screen=<指针> exported=<次数> rejected=<次数> <原因名>=<次数>…`。

逐个原因的触发条件与字段见[参考 › 拒绝原因](reference.md#拒绝原因)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/zink/zink_export_win32.h` | 判定用的纯函数：判定次序、原因名、行距核对、两个修饰符常量 |
| `src/gallium/drivers/zink/zink_export_win32_test.c` | 判定头的主机单测 |
| `src/gallium/drivers/zink/zink_resource.c` | `win32_get_handle` 与它的辅助函数（导出入口的 Windows 一支）；`get_export_flags`、`create_image`、`add_resource_bind`、`zink_destroy_resource_object`、`zink_resource_get_param` 中只在 `_WIN32` 下生效的几段 |
| `src/gallium/drivers/zink/zink_types.h` | `struct zink_resource_object` 的 `imported`、`from_user_mem`、`export_handle`；`struct zink_screen` 的计数数组 |
| `src/gallium/drivers/zink/zink_batch.c` | 提交时 Windows 上不为导出的资源建 `SYNC_FD` 信号量 |
| `src/gallium/drivers/zink/zink_screen.c` | `log_win32_export_counts`：屏销毁时的汇总行 |
| `mesa/tests/glprobe/glprobe_glx.h` | 探针的 `-glexport` 子命令 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
被依赖：[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [内存的 Win32 外部句柄](../../../vulkan/device-memory/win32-external/README.md)（`VK-DEV-W32X`）：NT 句柄由 PanVK 的 `vkGetMemoryWin32HandleKHR` 取得；专用于图像的导出内存上写资源描述与布局，D3D11 与 D3D12 据此打开句柄。
- 依赖 [zink 转换](../translation/README.md)（`GL-ZINK-XLAT`）：GL 对象就是 zink 的 pipe 资源，换后备对象使用 zink 的复制上下文与重新绑定机制。
- 被 [OpenGL 共享](../../../compute/opencl-features/gl-sharing/README.md)（`CMP-FEAT-GLSH`）使用：`cl_khr_gl_sharing` 经 `wglMesaGLInteropExportObject` 取得句柄与布局。

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：一次导出的全过程、判定次序、为什么改为线性布局、专用分配、句柄仅取一次、与上游 Linux 一支的不同、提交时的处理、已知限制与设计选择。
- [reference.md](reference.md)：报告的字段与取值、拒绝原因与日志行原文。
- [testing.md](testing.md)：判定头的单测、`glprobe -glexport` 的判定、格式组结果与验证记录。
