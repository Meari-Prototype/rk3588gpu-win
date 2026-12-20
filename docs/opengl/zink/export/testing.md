# zink 导出 GL 对象的测试

本文件写判定头的单测、`glprobe -glexport` 的判定、格式组的结果与验证记录。测试程序不开可见窗口，屏幕上不出现画面。

## 单元测试

判定头 `zink_export_win32.h` 仅依赖标准头与 `winsys_handle.h`，不包含 Vulkan 与 zink 的类型，因此可以单独编成主机程序。单测 `zink_export_win32_test` 仅编这一个 `.c`，不链接 zink 库，属于 meson 的 `zink` 套件。

构建与运行（`<MS>` 是 mesa 源码树的根，缺省 `mesa\src\mesa-26.0.8`；x64 构建目录要打开测试目标）：

```
pwsh -NoProfile -File mesa\build.ps1 -Gl -Arch x64 -Src <MS> -BuildDir <构建目录> -Target "zink_export_win32_test"
```

```
& "<构建目录>\src\gallium\drivers\zink\zink_export_win32_test.exe"
```

- 每组打印一行 `zink_export_win32_test: test <组名> checks=<n>`，之后一行 `zink_export_win32_test: <总数> checks, <n> failure(s)`。
- 通过时末行 `zink_export_win32_test: PASS (0 checks failed)`，退出码 0。
- 失败时打印每个不成立的检查与源文件行，末行 `zink_export_win32_test: FAIL (<n> checks failed)`，退出码 1。

| 组 | 检查数 | 覆盖什么 |
|---|---|---|
| `handle_values` | 11 | `winsys_handle.h` 每个句柄类型的取值与单测按数字给的输入一致（0～8，含 Windows 上才有的 6、7、8） |
| `handle_type` | 22 | 句柄类型 0～8 与 `0xffffffff` 逐个输入，仅 2 得"先换后备对象"；类型不对时后面的拒绝条件不起作用 |
| `object_kinds` | 16 | 窗口系统图像、导入、用户内存、稀疏逐条单独置位；两条同时置位时次序在前的胜出；已可导出不越过前面的拒绝条件 |
| `planes` | 8 | 图像的平面数 2、辅助平面；缓冲不看平面数；平面一条在采样数之前 |
| `samples` | 12 | 图像 `nr_samples` 0、1、2、4；缓冲不看采样数；已可导出的线性图像同样先过采样数一条 |
| `exportable` | 16 | 已可导出的缓冲与线性图像直接导出；已可导出的非线性图像拒绝；未可导出的各种对象先换后备对象；原因指针为空时不写 |
| `stride` | 12 | 行距核对：PanVK 线性布局的期望值、宽或每块字节为 0、宽 × 每块字节超出 32 位 |
| `reason_names` | 16 | 每个原因名；原因个数；越界为 `unknown` |
| `modifiers` | 2 | `ZINK_W32X_MOD_LINEAR` 为 0；`ZINK_W32X_MOD_INVALID` 为 `0x00ffffffffffffff` |

全部 9 组合计 115 条检查。

单测的输入：

- 尚无开发板实测：按 `winsys_handle.h` 把每个句柄类型的取值各输入一遍，另加表外的 `0xffffffff`；`nr_samples` 输入"未指定"的取值 0。
- 行距核对的期望值按 PanVK 的线性布局计算：(64, 4, 256)、(60, 4, 256)、(33, 4, 192)、(16, 16, 256) 成立；(60, 4, 236) 与 (64, 4, 0) 不成立。

分配、换后备对象与取句柄都在 Vulkan 调用路径上，没有可单独测的纯函数，由开发板上的 `glprobe -glexport` 覆盖。

## 探针 glprobe -glexport

探针的运行方法、输出行与每个子测试的完整判据见[图形测试程序 › glprobe -glexport](../../../testing/board/graphics-probes/README.md#glprobe%20-glexport)。本节写它与本模块的对应关系。

探针在同一进程里把导出的句柄交给 D3D12 打开（二维纹理另交 D3D11），读回的内容与 GL 写进去的图样逐字节比对。

| 子测试 | 对象 | 核对本模块的哪一项 |
|---|---|---|
| `glx_buf` | 16384 字节的缓冲 | 缓冲的导出；`buf_offset` 0、`buf_size` 16384；内容相同 |
| `glx_tex2d` | 64×64 `GL_RGBA8` 二维纹理 | 修饰符 0、行距 256；D3D11 能打开（专用分配写了资源描述） |
| `glx_tex_npot` | 60×40 与 33×7 二维纹理 | 非 2 的幂的行距：256、192 |
| `glx_rb` | 128×32 渲染缓冲 | 渲染缓冲的导出，行距 512 |
| `glx_rebind_keep` | 64×64 纹理，导出前后各清成一种颜色 | 换后备对象时内容被复制；导出之后 GL 的渲染落在导出的内存上（重新绑定生效） |
| `glx_twice` | 同一纹理导出两次 | 两个句柄不同、可分别关闭；句柄仅取一次、交出副本 |
| `glx_array` | 4 层 64×64 二维数组 | 二维数组的导出，层距 16384 |
| `glx_3d` | 16×16×8 三维纹理 | 三维纹理的导出，行距 64、片距 1024 |
| `glx_formats` | 37 种格式各一个 16×16 纹理 | 每个格式能否导出、行距与首行内容 |
| `glx_reject` | 4 采样纹理；`GL_DEPTH_COMPONENT24` 纹理 | 多重采样被拒绝（驱动日志的原因名为 `multisample`），进程不崩溃；深度纹理记录结果 |

整组通过条件：`GLX-INFO` 的 `rc` 为 `0(SUCCESS)`；十项逐项 `PASS`；末行 `RESULT pass=10 fail=0 exit=0`。驱动日志另核：第一次成功导出行的 `rebind=1`；拒绝行的原因名为 `multisample`。

电脑上的系统 OpenGL 没有 `wglMesaGLInterop*` 入口，整组记 `SKIP reason=no_interop_entry`，末行 `RESULT pass=0 fail=0 exit=0`。

## 判读

| 现象 | 先查 |
|---|---|
| 导出返回 `MESA_GLINTEROP_OUT_OF_HOST_MEMORY`（2） | `zink: win32 export rejected` 行的原因名与字段；PanVK 的 `vkGetMemoryWin32HandleKHR` 拒绝行 |
| 读回错位（行首对、其后错） | 报告的 `stride` 与本文件期望的行距；`vkGetImageSubresourceLayout` 的取值 |
| `glx_rebind_keep` 第二次读回仍是红 | 换后备对象后帧缓冲是否重新取（`image_rebind_counter`）；`copy_context` 是否 flush |
| D3D11 打不开二维纹理 | 导出的图像是否专用分配；PanVK 是否写了资源描述 |
| `GLX-D3D12 … step=map hr=0x80070057`，行距大于每行字节数的纹理才出现 | 探针的读范围是否超出读回缓冲：`GetCopyableFootprints` 的总长在末行不补到行距，读范围应到最后一行的 `row_bytes` 为止 |
| `GLX-D3D12 … step=OpenSharedHandle hr=0x8007000e`（缓冲、三维与深度纹理） | D3D12 用户态驱动日志的 `pfnOpenHeapAndResource: opened heap rejected` 行；`size` 小于 64 KiB 的堆说明 PanVK 没有把只写堆的导出按 64 KiB 取整（[Win32 外部内存的设计](../../../vulkan/device-memory/win32-external/design.md)） |
| 某格式记 `rejected` | 同一原因在一个屏上只写第一次拒绝行，此后只计数。第一个被拒的格式看 `zink: win32 export rejected` 行的原因名与字段（原因名为 `no_linear_backing` 时，PanVK 对这个格式没有线性能力）；其余被拒的格式没有单独的行，只计入屏销毁时 `zink: win32 export summary` 行里对应原因的次数（例如 `no_linear_backing=<次数>`） |

## 格式组结果

开发板上 `glx_formats` 的 `GLX-FMT` 各行。记为 `rejected` 的格式即导出不支持的格式。

| 内部格式 | 结果 | 行距 | 期望行距 | 说明 |
|---|---|---|---|---|

未验证：开发板上尚未取 `GLX-FMT` 读数，验证记录见本文"验证记录"。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module GL-ZINK-EXP:glexport` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`源码` 行列导出的判定头 `zink_export_win32.h`、导出与换后备对象的 `zink_resource.c` 和 flush 一侧的 `zink_context.c`。主机单测 `zink_export_win32_test` 需要 GL 档构建目录（见"单元测试"一节），未列入下表，改动这三份文件时按"单元测试"一节手动运行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/drivers/zink/zink_export_win32.h`、`mesa:src/gallium/drivers/zink/zink_resource.c`、`mesa:src/gallium/drivers/zink/zink_context.c` | — |
| `glexport` | 切片 | `GL-ZINK-EXP:glexport` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 电脑，NVIDIA 610.88，系统 OpenGL | `-glexport` 整组 `SKIP reason=no_interop_entry`，末行 `RESULT pass=0 fail=0 exit=0`；系统 OpenGL 没有 `wglMesaGLInterop*` 入口，不验证本模块 |
| 2026-11-29 | 开发板，30.0.1129.1724 | `RESULT pass=5 fail=5 exit=1`：`glx_tex2d`、`glx_rb`、`glx_rebind_keep`、`glx_twice`、`glx_array` 通过；`glx_tex_npot` 与 34 个格式在 `Map` 返回 `0x80070057`（探针的读范围超出读回缓冲）；`glx_buf`、`glx_3d`、`glx_reject` 的深度纹理在 `OpenSharedHandle` 返回 `0x8007000e`（只写堆的导出小于 64 KiB）。两处都已修改，待下一包 |
| 2026-12-10 | 开发板，30.26.1210.1834 | 通过：切片 `GL-ZINK-EXP:glexport` 十项全过，`RESULT pass=10 fail=0 exit=0`；上一行的五项失败没有再出现 |
| 未验证 | — | 开发板会话 0：`-glexport` 十项与驱动日志的判据见本文件"探针 glprobe -glexport"一节 |
