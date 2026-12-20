---
id: VK-CMD-COND
title: 条件渲染
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_cond_render.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c
  - mesa:src/panfrost/vulkan/csf/panvk_cmd_buffer.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_meta.c
  - mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/panvk_cond_render_test.c
  - mesa/tests/vkcompute/vkcompute.c
  - mesa/tests/vkgfx/vert_vbo.spv
  - mesa/tests/vkgfx/frag_push.spv
---
# 条件渲染

VK_EXT_conditional_rendering：绘制、派发与清除附件按缓冲里的 32 位谓词决定执行或跳过。D3D12 的预测复用同一段跳过包装。

## 职责

- 负责：把一次发作业包进条件跳过。谓词开着时，每次发作业之前录"读 32 位谓词、按执行条件跳过整段"；谓词不开时一条指令也不录。包装本身在 `csf/panvk_cond_render.h` 的 `panvk_cond_render_begin` 与 `panvk_cond_render_end`。
- 负责：受影响的命令清单。规范里带条件渲染标记的命令共 37 条 [参考: ext-src/vulkan-docs/xml/vk.xml:15592]；本驱动报告 11 条（七条绘制、三条派发、一条清除附件），全部有包装；其余 26 条属于本驱动不报告的扩展。逐条的入口与包装点、以及不受影响的命令，见 [design.md](design.md) 的"被包住的命令"与"不受影响的命令"。
- 负责：`vkCmdBeginConditionalRenderingEXT` 与 `vkCmdEndConditionalRenderingEXT`。两个入口只改命令缓冲上的状态，不录指令（`csf/panvk_vX_cmd_cond_render.c`）。
- 负责：次级命令缓冲的继承。主命令缓冲执行次级命令缓冲时，把本次执行的谓词结果写进子队列上下文的 `cond_render_flag`；次级命令缓冲每次发作业之前从这一格读。
- 负责：meta 与预编译内核的处理。meta 的作业默认不受谓词控制，绘制与派发录制期间发出的预编译内核受控。要包住哪些命令见 [design.md](design.md) 的"被包住的命令"与"meta 与预编译内核"。
- 负责：扩展与两项特性的报告。`VK_EXT_conditional_rendering`、`conditionalRendering` 与 `inheritedConditionalRendering` 在 `PAN_ARCH >= 10` 时报告（`panvk_vX_physical_device.c`）。
- 不负责：D3D12 一侧的设谓词入口，以及同一段包装的接口与日志行，归 [CSF 条件与循环辅助](../../../d3d12/queries-indirect/csf-helpers/README.md)（`D12-QRY-CSF`）。
- 不负责：D3D12 预测的谓词区间、meta 覆盖的理由与回退，归[预测](../../../d3d12/queries-indirect/predication/README.md)（`D12-QRY-PRED`）。
- 不负责：绘制的录制、渲染通道与几何分支，归[图形](../graphics/README.md)（`VK-CMD-GFX`）。
- 不负责：派发的录制与长派发拆片，归[计算](../compute/README.md)（`VK-CMD-COMP`）。
- 不负责：谓词缓冲的 GPU 地址换算与显存分配，归[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）。
- 不负责：命令缓冲切段、提交与设备丢失判定，归[计算](../compute/README.md)（`VK-CMD-COMP`）与[设备丢失](../device-lost/README.md)（`VK-CMD-LOST`）。

## 扩展与特性

| 项 | 现状 |
|---|---|
| `VK_EXT_conditional_rendering` | `PAN_ARCH >= 10` 报告 |
| `conditionalRendering` | 与扩展同条件报告，应用启用扩展后可用 |
| `inheritedConditionalRendering` | 与扩展同条件报告；启用之后次级命令缓冲可在继承信息里要求按调用方的谓词执行 |
| 内部逻辑设备（D3D12） | 只启用 `conditionalRendering`，不启用 `inheritedConditionalRendering`：D3D12 的谓词只设在主命令缓冲上 |

扩展未报告时应用看不到这一项，条件渲染的入口不会被调用，命令流与没有这段代码时相同。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_cond_render.h` | 跳过包装的开始与结束，只依赖命令流构造器 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c` | `CmdBeginConditionalRenderingEXT` 与 `CmdEndConditionalRenderingEXT` |
| `src/panfrost/vulkan/csf/panvk_cmd_buffer.h` | 命令缓冲上的条件渲染状态、`cond_render_flag` 的偏移、包装宏、预编译内核的标志与两个覆盖标志 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` | 开始命令缓冲时清状态并读继承信息；执行次级命令缓冲时写继承标志；阶段到子队列的映射与等待 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 直接与间接绘制的包装（`emit_idvs`）、录制绘制时的预编译内核标志 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c` | 派发的包装、录制派发时的预编译内核标志 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c` | 预编译内核的包装 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c` | 几何段的计算作业包装 |
| `src/panfrost/vulkan/panvk_vX_cmd_meta.c` | meta 开始时关谓词、结束时恢复；`vkCmdClearAttachments` 在发出清除之前恢复 |
| `src/panfrost/vulkan/panvk_cmd_gs_params.h`、`src/panfrost/vulkan/csf/panvk_cmd_buffer.h` | 三条子队列的阶段掩码含条件渲染阶段 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 扩展与两项特性的报告 |
| `src/panfrost/vulkan/tests/panvk_cond_render_test.c` | 主机单测 `panvk_cond_render_test` |
| `mesa/tests/vkcompute/vkcompute.c` | 探针 `vkcompute -cond`（绘制与清附件项的着色器复用 `mesa/tests/vkgfx/` 的 `vert_vbo` 与 `frag_push`） |
| `mesa/tests/vkgfx/vert_vbo.spv`、`frag_push.spv` 与同名 `*_spv.h` | 探针 `vkcompute -cond` 的绘制项用的顶点段与片元段 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panvk` | 主机单测 `panvk_cond_render_test`：跳过包装的指令序列与不包装时逐字相同 | `pwsh -NoProfile -File mesauild.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` |
| L3 | `VK-CMD-COND:cond` | 探针 `vkcompute -cond` 的 26 项（派发、基工作组、填充、继承、离屏绘制与清附件），两个架构各一次 | `pwsh -NoProfile -File tools\cioard-run.ps1 -Run -Module VK-CMD-COND:cond` |
| L3 | `VK-CMD-COND:cts-cond` | `dEQP-VK.conditional_rendering.*` 整组 1000 条：没有硬失败、NotSupported 的原因都在清单内、Pass 不少于实测下限 | `pwsh -NoProfile -File tools\cioard-run.ps1 -Run -Module VK-CMD-COND:cts-cond` |

判据、读数与记录见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：谓词的读取与跳过的指令序列、被包住的命令与不受影响的命令、meta 与预编译内核、次级命令缓冲的继承、屏障、D3D12 的两个覆盖标志、设计选择。
- [testing.md](testing.md)：主机单测、探针 `vkcompute -cond` 的 26 项、一致性测试的分组与板上读数、开发板判据与验证记录。
