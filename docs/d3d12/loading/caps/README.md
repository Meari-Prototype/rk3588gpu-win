---
id: D12-LOAD-CAPS
title: 能力回答
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_switches.c
  - mesa:src/panfrost/d3d12/d3d12_caps_priv.h
  - mesa:src/panfrost/d3d12/d3d12_caps.h
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/d3d12/d3d12_adapter.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
---
# 能力回答

本模块实现 `pfnGetCaps`：按类型回答 D3D12 运行时的适配器能力查询。适配器能力的 45 类在回答表内，头文件注明已移到视频能力的 4 类在分派处回 `E_NOTIMPL`：等级按逐项判定报出最高档（开发板上是 11_1；开关 `RK_D3D12_LEVEL` 只作上限，见[功能等级 11_1](../feature-level-11-1/README.md)），已实现的能力按实现回答，等级不要求、所属模块尚未实现的项报告不支持。表外的类型也回 `E_NOTIMPL`。

## 职责

- 负责：`pfnGetCaps` 的分派规则；回答表与 49 类的回答；能力回答所用开关的读取与判定：打开适配器时读一次的 `RK_D3D12_LEVEL`、`RK_D3D12_COMPUTE_ONLY`、`RK_D3D12_SM_MAX`、`RK_D3D12_SM_FALSE`、`RK_D3D12_SM_TRUE`、`RK_D3D12_RPASS` 与 PanVK 的 `RK_VK_RT`，以及回答时读的 `RK_D3D12_TILED_TIER` 与 PanVK 的 `RK_VK_GS`、`RK_VK_MESH`、`RK_VK_SPARSE`（取值见 [reference.md](reference.md) 的"开关"）。
- 不负责：DDI 版本的回答，归[版本协商](../versions/README.md)（`D12-LOAD-VER`）。
- 不负责：可选表与必需表的填写，归[函数表与未实现项](../ddi-tables/README.md)（`D12-LOAD-DDI`）。
- 不负责：视频能力（`D3D12DDICAPS_TYPE_VIDEO_0020` 的 56 个取值），经设备的视频函数表查询，归[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）。头文件注明已移到视频能力的 4 个适配器能力取值也不回答。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 分派、核心回答表 `d3d12_caps_answers`（37 类，连同选项段表 8 类与移到视频的 4 类共 49 类）、WDK 布局 `_Static_assert`、与选项段/开关段的接线 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 选项段回答表 `d3d12_caps_options_answers`（1005、1006、1009、1013、1059、1062、1067、1069 共 8 类）及 `d3d12_caps_tiled_tier_inputs`、`caps_sampler_feedback_from` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_switches.c` | 开关读取与渲染通道开关组（`d3d12_caps_default_state`、`d3d12_caps_read_env`、`d3d12_caps_read_switches`、`d3d12_caps_render_pass_supported`）、等级判定（`d3d12_caps_fl_inputs`、`d3d12_caps_level_decide`）与 `d3d12_caps_set_test_switches` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_priv.h` | 上述三份实现之间的私有类型、选项段回答表 `extern` 与 11 个提升函数原型 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.h` | 对本模块外的接口：`d3d12_caps_get`、`d3d12_caps_read_switches`、`d3d12_caps_level_decide` 与 `d3d12_caps_fl_inputs`、几何着色器与网格开关的查询（`d3d12_caps_gs_switch_on`、`d3d12_caps_mesh_switch_on`）、渲染通道的判定（`d3d12_caps_render_pass_supported`、`d3d12_caps_render_pass_feature_supported`）、模板参考值的查询（`d3d12_caps_shader_stencil_ref_supported`）、原因键的写法（`d3d12_type_key_format`）与单测钩子 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | 各类能力判定的纯函数（不引 WDK 头）：开关原文的判定、1074 的等级取低者、1002 的 `IOCoherent`、复制队列时间戳、1082 的运行时核对、资源绑定层级、总通道数、视口号与层号输出、逻辑运算、视图实例化、重心坐标、网格与光线追踪层级 |
| mesa 的 `src/panfrost/d3d12/d3d12_adapter.c` | `pfnGetCaps` 转交本模块；打开适配器时读一次开关 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 本模块的单测（`D12-LOAD-CAPS`） |

## 本目录的文件

- [design.md](design.md)：分派规则、回答表、实验开关与设计选择。
- [reference.md](reference.md)：`pfnGetCaps` 与对外接口的参数与返回值、开关、日志行。
- [testing.md](testing.md)：单测的用例表、开发板上要看的日志行与验证记录。
- [platform.md](platform.md)：开发板上运行时查询能力的实际次序与本驱动的回答。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->
