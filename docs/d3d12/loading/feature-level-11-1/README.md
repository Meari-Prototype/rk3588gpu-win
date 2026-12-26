---
id: D12-LOAD-FL111
title: 功能等级 11_1 的判定与上报
paths:
  - mesa:src/panfrost/d3d12/d3d12_fl_rules.h
  - mesa:src/panfrost/d3d12/d3d12_fsc_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_switches.c
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fl_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fsc_rules_test.c
---
# 功能等级 11_1 的判定与上报

本模块按三档逐项核对功能等级 11_0、11_1 与 12_0 的必需能力，定下驱动报告的功能等级与图形管线状态的强制采样数，并在建设备之后核对设备一侧的能力。

## 职责

- 负责：三档检查表与判定次序（`d3d12_fl_rules.h`）。每档的结论是"通过"或"第一条不满足的项"，更低档不满足时更高档不判定。
- 负责：最终等级的取法与实验开关 `RK_D3D12_LEVEL` 的截断语义。最终等级是逐项判定的最高档、开关上限与只计算开关的上限三者中最小的一个，在打开适配器时算一次。
- 负责：1007 与 1074 回答这个最终等级；打开适配器时写四行判定日志。
- 负责：图形管线状态的强制采样数计划（`d3d12_fsc_rules.h`）：有附件的三档、没有附件的一路、规范未定义组合的说明。
- 负责：片元覆盖掩码的加宽与它的缓存键一位；渲染通道按强制采样数切分；建设备之后按设备能力核对判定用的五项。
- 不负责：各能力的回答值。1002、1004、1006、1012、1060、1082 等由[能力回答](../caps/README.md)（`D12-LOAD-CAPS`）填写，本模块取同一份回答。
- 不负责：PanVK 帧缓冲描述符、采样位置表与绘制描述符的写法，归[内部接口](../../backend/internal-api/README.md)（`D12-PVK-API`）。
- 不负责：渲染通道的推断、待清、加载与存储方式，归[渲染通道推断](../../render-targets/pass-inference/README.md)（`D12-RT-PASS`）。本模块只给出"取值变化时结束并重开"这一条。
- 不负责：12_0 的平铺资源层级。它归[平铺与保留资源](../../tiled/README.md)（`D12-TILE`），判定已包含这一项。

步骤与理由见 [design.md](design.md)。开关、日志行与接口见 [reference.md](reference.md)。运行时规则见 [platform.md](platform.md)。单测与探针见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_fl_rules.h` | 三档的逐项判定、最终等级的取法与绑定层级 3 的等级前提（纯函数，不引 WDK 与 Vulkan 头） |
| mesa 的 `src/panfrost/d3d12/d3d12_fsc_rules.h` | 强制采样数计划、无附件采样数上限（纯函数） |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c`、`src/panfrost/d3d12/d3d12_caps_options.c`、`src/panfrost/d3d12/d3d12_caps_switches.c` | 1082 的无输出采样数（`d3d12_caps.c`）；1006 的 `OutputMergerLogicOp`（`d3d12_caps_options.c`）；判定输入的组装、两遍判定与四行判定日志（`d3d12_caps_switches.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | 等级数值与名称、开关原文的判定、1082 的运行时判定 |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | 打开适配器时把开关存进快照、算一次最终等级、写关键行 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c` | 建管线状态时按计划收强制采样数与无附件采样数、写未定义组合的说明、把加宽位交给编译与缓存键（采样数与校验在 `d3d12_pipeline_gfx_check.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c` | 把强制采样数交给图形着色器编译入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 建设备之后的五项核对；后端表强制采样数入口的探测 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_pass.c`、`.h` | 通道状态里的取值与"已绘制"标志；绘制前的取值下发与切分 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c` | 绘制前把管线状态的计划交给通道一侧 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_cmd_shader.c` | 内部接口的强制采样数入口（记进命令缓冲；只在 v10 上工作） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 片元覆盖掩码加宽的编译入口与两行说明 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 帧缓冲描述符的取值、采样位置表与发射处的日志行 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fl_rules_test.c`、`d3d12_fsc_rules_test.c` | 两份纯函数头的单测 |

## 12_0 还缺的项与归属

判定已包含 12_0 的四项，判定在 `tiled_tier2` 一项停下。余下的工作有两处：平铺资源层级 2 与类型化 UAV 读一项的判定输入。

| 项 | 现状 | 归属 |
|---|---|---|
| 平铺资源层级 2 | 架构 10 上 1006 的 `TiledResourcesTier` 缺省报 1（`RK_VK_SPARSE=0` 或没有硬件事实时报 0），判定在第 2 项停下（`need=2 have=1`）。层级 2 的条件里原始与结构化缓冲的带状态读不满足：根描述符上的缓冲映射成缓冲设备地址，翻译库在这种取址上没有稀疏反馈 | [平铺与保留资源](../../tiled/README.md)（`D12-TILE`） |
| 资源绑定层级 2 | 1006 报 3（不低于 2） | 已满足 |
| 类型化 UAV 读 18 种格式 | 1004 的 `TypedUAVLoadAdditionalFormats` 报真；格式能力对 18 种格式报读位（开发板实测 `count=18/18`）。判定输入的格式个数（`typed_uav_formats`）没有接到格式能力的回答，恒为 0，因此平铺资源层级报到 2 之后，12_0 停在 `typed_uav_load`（`need=18 have=0`） | 本模块：`d3d12_caps_fl_inputs` 按格式能力的回答填这一个数。两处都满足后 12_0 的四项都满足，等级随之报到 `0xc000` |
| 着色器模型 6.0 | 1012 的最高档是 6.9（架构 10） | 已满足 |
| Min/Max 过滤 | 取样器的归约类型已收下（`d3d12_sampler_rules.h`）；D3D12 没有单独的能力位，开发板上没有单独验证 | [取样器](../../textures/samplers/README.md)（`D12-TEX-SAMP`）。12_0 报出之前加一项探针子测试（最小与最大归约各一）与 WARP 比对 |

- 12_1 报不出：保守光栅化与光栅化有序视图的硬件能力没有，归高级能力模块，不实施。
- 12_0 的运行时核对另有三条（资源绑定层级 2、平铺资源层级 2、类型化 UAV 读），见 [platform.md](platform.md) 的"按功能等级的核对函数"。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：三档检查表、判定次序、最终等级与开关的截断、强制采样数的三档与无附件一路、渲染通道的切分、建设备后的核对、设计选择。
- [reference.md](reference.md)：开关、日志行原文与时机、接口的调用条件。
- [platform.md](platform.md)：运行时对 1082、功能等级、强制采样数与逻辑运算的核对原文与地址，以及开发板实测。
- [testing.md](testing.md)：单测清单、探针 `-fl` 的子测试与判据、开发板判据、验证记录。

## 术语

| 术语 | 含义 |
|---|---|
| 逐项判定 | 按档、档内按检查表的次序比较各能力的回答，得出每档的结论与最高通过档 |
| 最终等级 | 驱动对 1007 与 1074 回答的功能等级：逐项最高档、开关上限与只计算上限三者取最小 |
| 开关上限 | `RK_D3D12_LEVEL` 的取值。它只向下截断，不使等级高于逐项最高档 |
| 强制采样数 | `ForcedSampleCount`：光栅化按这个采样数进行，与渲染目标的采样数无关 |
| 无附件渲染 | 管线状态没有颜色渲染目标也没有深度模板附件时的绘制。Vulkan 的光栅化采样数必须等于管线定下的采样数 |
| 覆盖掩码加宽 | 把片元写渲染目标用的覆盖掩码改成"非零则全 1"，使单采样目标在任一采样被覆盖时写入 |
| 切分 | 一个渲染通道只有一个强制采样数。取值变化时结束当前通道（存储）并以加载方式重开同一组附件 |
