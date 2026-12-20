# zink 导出 GL 对象的字段与日志

本文件逐项写导出时报告的字段与取值、拒绝原因与触发条件、日志行原文。原理与判定次序见 [design.md](design.md)。

## 报告的字段

`resource_get_handle` 成功时写 `struct winsys_handle` 的下列字段，`st_interop_export_object` 再转写进 `mesa_glinterop_export_out`（第 2 版）：

| `winsys_handle` 字段 | 缓冲 | 图像 | 转写到 |
|---|---|---|---|
| `handle` | 留存的 NT 句柄的副本 | 同左 | `win32_handle`，由调用方关闭 |
| `modifier` | `0x00ffffffffffffff`（`ZINK_W32X_MOD_INVALID`） | `0`（`ZINK_W32X_MOD_LINEAR`） | `modifier`（仅 `out->version >= 2`） |
| `stride` | 不写，保持 0 | 层 0、级 0 的行距（`PIPE_RESOURCE_PARAM_STRIDE`） | `stride`（仅 `out->version >= 2`） |
| `offset` | 后备对象在内存里的偏移（`obj->offset`） | 层 0、级 0 的偏移（`PIPE_RESOURCE_PARAM_OFFSET`），专用分配时为 0 | 缓冲加进 `buf_offset`；图像不转写 |

- 两个修饰符常量定义在 `zink_export_win32.h`，取值与 `drm_fourcc.h` 的 `DRM_FORMAT_MOD_LINEAR`、`DRM_FORMAT_MOD_INVALID` 相同。`zink_resource.c` 在 Windows 上把这两个名字都定义成 0，因此不使用它们。
- 导出失败时 `st_interop_export_object` 返回 `MESA_GLINTEROP_OUT_OF_HOST_MEMORY`（2），`win32_handle` 不写。
- PanVK 线性布局下的期望行距：行距 = 宽 × 每像素字节向上取整到 64 的倍数（格式行对齐大于 64 时取格式行对齐）。例：64×64 `GL_RGBA8` 为 256，60×40 为 256，33×7 为 192，128×32 为 512，16×16×8 为 64。

## 拒绝原因

原因枚举是 `zink_export_win32.h` 的 `enum zink_w32x_reason`。前 9 项由判定给出（`zink_w32x_decide`），后 4 项由导出入口在判定之后的步骤给出。

| 原因名 | 触发条件 | 字段 |
|---|---|---|
| `handle_type` | 句柄类型不是 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`（2） | `handle_type=<值>` |
| `display_target` | 后备对象带显示目标（窗口系统图像） | `display_target=1` |
| `imported` | 资源建时携带 `winsys_handle` | `imported=1` |
| `user_memory` | 资源建自用户内存 | `user_memory=1` |
| `sparse` | 资源带 `PIPE_RESOURCE_FLAG_SPARSE` | `flags=0x<资源标志>` |
| `multi_plane` | 图像的格式平面数大于 1，或后备对象是辅助平面 | `planes=<平面数> is_aux=<0\|1>` |
| `multisample` | 图像的 `nr_samples` 大于 1 | `nr_samples=<值>` |
| `optimal_exportable` | 后备对象已可导出，图像不是线性 | `exportable=1 linear=0` |
| `no_linear_backing` | `bind` 已含 `ZINK_BIND_DMABUF` 而后备对象不可导出 | `bind=0x<绑定位> exportable=0` |
| `no_linear_backing` | 屏的复制上下文为空 | `copy_context=null` |
| `no_linear_backing` | `add_resource_bind` 建不成新的后备对象 | `size=<宽>x<高>x<深或层数> last_level=<最后一级>` |
| `no_linear_backing` | 换完之后新对象仍不可导出，或图像仍不是线性 | `exportable=<0\|1> linear=<0\|1> after rebind` |
| `bad_stride` | 行距为 0，或小于一行的字节数 | `width_blocks=<一行的块数> block_bytes=<每块字节> stride=<行距>` |
| `get_handle_failed` | `vkGetMemoryWin32HandleKHR` 返回非 `VK_SUCCESS` | `result=<VkResult 名>` |
| `duplicate_failed` | `DuplicateHandle` 失败 | `error=<GetLastError 的十进制值>` |

- `none` 表示不拒绝，不出现在日志里。越界的原因值的名字是 `unknown`。
- `<深或层数>`：三维纹理写深度，其余写层数。
- 屏上的计数数组有 16 个槽位（`zink_types.h` 的 `ZINK_W32X_COUNT_SLOTS`）。`zink_resource.c` 用 `static_assert` 保证原因的个数（`ZINK_W32X_REASON_COUNT`，现为 13）不超过槽位数；加原因时超过 16 个即无法编译。

## 日志行

日志经 `mesa_log` 写出，前缀 `MESA: <级别>:`。

### 拒绝行

```
MESA: error: zink: win32 export rejected: res=<指针> target=<pipe 目标> format=<格式名> <字段> (<原因名>)
```

- `target` 取 `util_str_tex_target` 的短名：`buffer`、`1d`、`2d`、`3d`、`cube`、`rect`、`1d_array`、`2d_array`、`cube_array`。
- `format` 取 `util_format_name`，例如 `PIPE_FORMAT_R8G8B8A8_UNORM`。
- `<字段>` 按上表。
- 每种原因仅在第一次出现时写一行，此后仅计数。

例（4 采样的二维多重采样纹理）：

```
MESA: error: zink: win32 export rejected: res=<指针> target=2d format=PIPE_FORMAT_R8G8B8A8_UNORM nr_samples=4 (multisample)
```

### 成功行

```
MESA: info: zink: win32 export: res=<指针> target=<pipe 目标> format=<格式名> <宽>x<高>x<深或层数> stride=<行距> rebind=<0|1>
```

- 仅在屏的第一次成功导出时写，此后仅计数。
- `rebind=1` 表示这次导出换了后备对象；`rebind=0` 表示后备对象原本可导出。
- 缓冲的 `stride` 为 0。

### 汇总行

```
MESA: <级别>: zink: win32 export summary: screen=<指针> exported=<成功次数> rejected=<拒绝总次数> <原因名>=<次数>…
```

- 屏销毁时（`zink_destroy_screen` 开头，`log_win32_export_counts`）写一行。成功与拒绝都为 0 时不写。
- 有拒绝时级别为 `error`，仅有成功导出时为 `info`。
- 仅列次数非 0 的原因，按枚举次序排列。

## 相关的 Vulkan 规则

| 规则 | 原文 | 本模块的做法 |
|---|---|---|
| `VUID-VkMemoryGetWin32HandleInfoKHR-handleType-00662` | "handleType must have been included in VkExportMemoryAllocateInfo::handleTypes when memory was created" | 导出前确认后备对象可导出，否则换后备对象 |
| `VUID-VkMemoryGetWin32HandleInfoKHR-handleType-00663` | "If handleType is defined as an NT handle, vkGetMemoryWin32HandleKHR must be called no more than once for each valid unique combination of memory and handleType" | 每个后备对象仅取一次，交出副本 |
| `VUID-vkGetImageSubresourceLayout-image-07790` | "image must have been created with tiling equal to VK_IMAGE_TILING_LINEAR or VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT" | 导出的图像一律按线性建 |

出处：[参考: ext-src/vulkan-docs/chapters/memory.adoc:2614-2621]；[参考: ext-src/vulkan-docs/chapters/resources.adoc:5193-5196]。
