---
id: D12-ADV-SFB
title: 采样器反馈
paths:
  - mesa:src/panfrost/d3d12/d3d12_feedback_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_shared.c
  - mesa:src/panfrost/d3d12/d3d12_texture_view.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_clear.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_copy.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_resolve.c
  - mesa:src/panfrost/d3d12/d3d12_resolve_rules.h
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_bindings.h
  - mesa:src/panfrost/d3d12/tests/d3d12_feedback_rules_test.c
---
# 采样器反馈

采样器反馈（sampler feedback）：纹理取样时记录每个 mip 区域实际请求过的最细一级 mip。应用在下一帧按记录只取用到的 mip，省下带宽。本驱动按层级 0.9 实现：反馈图按驱动私有的编码存储，着色器写入记录，驱动用六份内部计算着色器把编码图转码成应用可读的 `R8_UINT`。本适配器的可编程采样位置层级是 0，运行时在这一层级下不把 `ResolveSubresourceRegion`（转码的唯一入口）交给驱动，因此能力回答层级 0。

## 职责

- 负责：两种反馈图（MinMip 与 MipRegionUsed）的描述校验、私有编码图像的建立与分配信息。
- 负责：反馈 UAV 的建立、空配对资源的空描述符与拒绝。
- 负责：反馈纹理的着色器绑定、64 位图像原子的能力放行与纹素地址的降低（与[图形资源访问降低](../../gfx-shaders/gfx-lowering/README.md)、[编译接入](../../shaders/compile-hook/README.md)分工）。
- 负责：反馈图的清除、拷贝、丢弃，以及方式 4 与 5 的转码（与[解析](../../render-targets/resolve/README.md)分工）。
- 负责：能力 1070 与 1006 的 `SamplerFeedbackTier` 回答。
- 不负责：配对纹理本身的建立、视图与取样，归[纹理与格式](../../textures/README.md)（`D12-TEX`）。
- 不负责：转码的外层分派与屏障换算，归[解析](../../render-targets/resolve/README.md)（`D12-RT-RSLV`）与[屏障](../../render-targets/texture-barriers/README.md)。
- 不负责：`Int64ImageEXT` 与 64 位图像原子在 Mali 上的实现，归 [mesa 的编译后端与 PanVK 能力](../../../vulkan/README.md)；本模块只要求设备报出这些能力。
- 未实现：`pfnCheckFormatSupport` 对两种不透明格式（189、190）的回答。两种格式的 DDI 能力位表没有二维纹理、mip 与采样器反馈三项，本驱动按现有 20 位表回答 0。运行时的 `CheckFeatureSupport` 与 `CheckFormatSupport` 因此在两种格式上报不支持，即使反馈图能建立。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_feedback_rules.h` | 描述校验、mip 区域、填充尺寸、子资源换算、描述相等、转码核对（只含 `static inline` 纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_rules.h` | 描述校验入口按格式或 `SAMPLER_FEEDBACK` 位交给反馈规则 |
| mesa 的 `src/panfrost/d3d12/d3d12_texture.c` | 反馈图建图像参数与资源信息查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_shared.c` | 共享描述跳过反馈图（`d3d12_shared_plan_texture`） |
| mesa 的 `src/panfrost/d3d12/d3d12_texture_view.c` | `pfnCreateSamplerFeedbackUnorderedAccessView` |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_clear.c`、`d3d12_cmd_copy.c`、`d3d12_cmd_rt.c` | 清除、拷贝、丢弃的反馈图分支 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_resolve.c`、`d3d12_resolve_rules.h` | 方式 4、5 的核对、派发次数、逐趟派发与级间屏障 |
| mesa 的 `src/panfrost/d3d12/d3d12_internal_shader.c`、`.h`、`internal_shaders/sfb_*.comp` | 六份转码着色器、推常量与派发助手 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c`、`src/panfrost/d3d12/d3d12_caps_options.c` | 1070（`d3d12_caps.c`）与 1006 的层级回答、判定与报 0 的原因行（`d3d12_caps_options.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h` | 反馈纹理的绑定映射（与 UAV 纹理同一条路径） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_feedback_rules_test.c` | 规则头的单测 |

## 本目录的文件

- [design.md](design.md)：编码与位图、填充尺寸、四种操作、着色器一侧的降低与前提、层级的判定、路径审查、与 vkd3d-proton 的不同、转码两端要求 UAV 的限制、格式能力的缺口。
- [reference.md](reference.md)：DDI 入口、资源描述与接受的取值、能力回答、日志行。
- [testing.md](testing.md)：单测的用例、探针 `-sfb` 的步骤与开发板上的检查。
- [troubleshooting.md](troubleshooting.md)：反馈图建立失败的现象、原因、查法与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
