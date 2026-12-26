---
id: VK-CMD-GFX
title: 图形
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/panvk_passthrough_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_poly.c
  - mesa:src/panfrost/vulkan/panvk_io16.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_gs.c
  - mesa:src/panfrost/vulkan/panvk_viewport_array.h
  - mesa:src/panfrost/vulkan/panvk_draw_set_mask.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_desc_state.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
---
# 图形

本模块写图形管线的绘制命令在 Windows 上的形态。绘制命令的录制与执行以 PanVK 上游实现为基础。

## 职责

- 负责：绘制命令与渲染通道。`vkCmdDraw`、`vkCmdDrawIndexed`、四类间接绘制与渲染通道的进入退出都在上游文件里（`csf/panvk_vX_cmd_draw.c` 的 `panvk_per_arch(CmdDraw)`、`panvk_per_arch(CmdDrawIndexed)`、`panvk_per_arch(CmdDrawIndirect)`、`panvk_per_arch(CmdBeginRendering)`、`panvk_per_arch(CmdEndRendering)`）。
- 负责：几何、流输出与管线统计的绘制分支。绑内部直通几何着色器，上传参数缓冲。在顶点/分块命令流上发几何各段，再发 rast 的 IDVS。间接绘制与含计数的间接绘制按 `maxDrawCount` 逐个发链。统计的输入装配计数在 `prepare_draw` 之前发。代码在 `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_launch_chain`、`csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough` 与 `panvk_passthrough_gs.c`。派发链、heap 与各段的条件见[几何着色器模拟](../../gs-tess-so/geometry/README.md)（`VK-GTS`）。
- 负责：把绘制流按子队列拆分。顶点与曲面细分进子队列 0，片元进子队列 1，同一命令缓冲的流在同一次提交里（`csf/panvk_queue.h` 的 `panvk_subqueue_id`）。
- 负责：Windows 上 tiler heap 的建立与销毁，见下一节。
- 负责：着色器阶段之间的接口在 PanVK 里的两项处理。一是 16 位输入输出经过 `src/poly` 的内存时放宽到 32 位、几何着色器写硬件 varying 时收窄回 16 位；二是片元着色器读 varying 时选 `LD_VAR_BUF_IMM` 还是 `LD_VAR`。原理见 [design.md](design.md)。
- 负责：绘制时上传推送描述符集。上传掩码取这次绘制所有建资源表的着色器段的并集，包括顶点着色器与域着色器的软件变体。原理与图像越界访问的处理见 [design.md](design.md#推送描述符在各着色器段的送法)。
- 不负责：片元与顶点流在 GPU 上的次序，由上游 CSF 的子队列机制保证，本项目没有改。
- 不负责：一次提交本身的形态（流数组、等待与信号、流数上限、分页点），归[计算 › 一次提交在 Windows 上的形态](../compute/README.md#一次提交在%20Windows%20上的形态)（`VK-CMD-COMP`）。
- 不负责：队列族、扩展与特性的现状，归[计算 › 队列族与相关特性](../compute/README.md#队列族与相关特性)（`VK-CMD-COMP`）。
- 不负责：着色器的编译与缓存，归[着色器编译](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC`）与[预编译着色器](../../../umd-common/shader-compiler/precompiled/README.md)。
- 不负责：绘制用到的显存与地址映射，归[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）。
- 不负责：窗口与交换链的呈现，归[窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）。本模块只管离屏与渲染通道内的执行。

## Windows 上的差异：tiler heap

- 建队列时建 tiler heap：经内核驱动的 Escape `TILER_HEAP_CREATE`（`0xC0B`，建与销两个码的接口见 [GPU 内核驱动的渲染类 Escape](../../../kmd/uapi/render-escapes/README.md)），出参为堆句柄、堆上下文 GPU 地址与首块 GPU 地址（`csf/panvk_vX_gpu_queue.c` 的 `init_tiler`，WDDM 创建钩子在 `csf/panvk_vX_gpu_queue_wddm.c`）。
- 销毁经 Escape `TILER_HEAP_DESTROY`（`0xC0C`）。TDR 之后销毁时，设备与堆一起消失，Escape 必然失败。销毁失败只记一条 debug 日志，不中止进程（同文件的 `cleanup_tiler`）。
- 调度组的参数含 tiler 核掩码，恒 1 个 tiler 核（同文件的 `create_group`）。
- 顶点与片元队列的上下文里预置堆上下文地址与几何缓冲地址，几何缓冲紧接堆描述符之后 4 KiB（同文件的 `init_subqueue`）。

## 测试

- `mesa/tests/vkgfx`（`vkgfx.c`）：8 项测试——清除、内置顶点三角形、顶点缓冲加索引缓冲加 push constant、深度测试、纹理采样、同命令缓冲不重录再提交一次，以及 16 位 varying 的两条（`io16poly` 走线框多边形、`io16store` 走写缓冲的顶点着色器）。逐像素比对，三角形边缘 1 像素范围不判。
- 开发板实测：三个架构都是 `RESULT pass=9 fail=0`，两条 16 位 varying 用例与无附件 256 层的一项都通过，判据与结果见 [testing.md](testing.md)。
- `mesa/tests/vkgeom`（`vkgeom.c`）：几何、变换反馈与管线统计的 25 项离屏测试，电脑上的两台设备各运行一次，25 项全部通过。判据与结果见[几何着色器模拟的测试](../../gs-tess-so/geometry/testing.md)。
- 阶段之间 16 位输入输出与片元着色器读 varying 的单测、一致性测试的开发板判据与验证记录见 [testing.md](testing.md)。
- 开发板上出过的问题、原因与处理见 [troubleshooting.md](troubleshooting.md)（多层无附件通道用满平铺器堆后的设备移除）。
- 代码审查查出的缺陷：附件数未知时，输入附件读可能被判为不存在的颜色附件，开发板上未出现过；原因与处理见 [troubleshooting.md](troubleshooting.md)，输入附件读的目标判定见 [design.md](design.md#输入附件读的目标)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 绘制命令录制、渲染通道（上游实现）；几何与统计分支接在 `panvk_cmd_draw`、间接绘制入口与 `panvk_per_arch(CmdEndRendering)` |
| `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | 图形 sysval 的打包；几何参数地址、统计地址、provoking vertex 与光栅化流号 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c` | 几何各段的派发链、参数缓冲与 heap、直通几何着色器的绑定 |
| `src/panfrost/vulkan/panvk_passthrough_gs.c` | 内部直通几何着色器的生成与键 |
| `src/panfrost/vulkan/panvk_vX_device.c` | 直通几何着色器的按键缓存 |
| `src/panfrost/vulkan/panvk_vX_shader.c`、`panvk_nir_lower_poly.c` | 片元调用的统计计数 |
| `src/panfrost/vulkan/panvk_io16.h` | 阶段之间 16 位输入输出：各阶段哪一侧经过 poly 的内存，rast 段各槽的分量类型 |
| `src/panfrost/vulkan/panvk_nir_lower_poly.c` | 16 位读写的放宽（`panvk_nir_widen_io16`）；几何着色器 16 位输出槽的收集与 rast 段的收窄（`panvk_nir_collect_io16_outputs`、`panvk_nir_fixup_rast_outputs`） |
| `src/panfrost/vulkan/panvk_nir_lower_gs.c` | 几何着色器交给 poly 之前放宽 16 位读写 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | 外壳、域着色器交给 poly 之前放宽 16 位读写；片元着色器选 `LD_VAR_BUF_IMM` 还是 `LD_VAR` |
| `src/panfrost/vulkan/panvk_viewport_array.h` | varying 缓冲的槽号算式；`LD_VAR_BUF_IMM` 放不放得下的判断（`panvk_fs_ld_var_buf_imm_fits`） |
| `src/panfrost/vulkan/panvk_draw_set_mask.h` | 一次绘制要上传哪些推送描述符集（`panvk_draw_push_set_mask`） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` 的 `prepare_draw` | 按上面的掩码上传推送描述符集 |
| `src/panfrost/vulkan/panvk_vX_cmd_desc_state.c` | 推送描述符集的记录、上传与资源表的建立（上游实现，资源表项的检查是本项目加的） |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c` | tiler heap 的建立与销毁、调度组的 tiler 核掩码（本项目改） |
| `src/panfrost/lib/` | 图像布局与压缩等公共工具（上游） |
| `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` | 内核驱动的 tiler heap Escape（见[任务提交](../../../umd-common/kmod-win/submission/README.md)） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->
