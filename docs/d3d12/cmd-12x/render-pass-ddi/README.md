---
id: D12-X12-RPASS
title: 渲染通道接口
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_rpass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rpass.h
  - mesa:src/panfrost/d3d12/d3d12_rpass_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_resolve.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_resolve.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.h
  - mesa:src/panfrost/d3d12/d3d12_ddi_tables.c
  - mesa:src/panfrost/d3d12/d3d12_ext_features.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_switches.c
---
# 渲染通道接口

显式加载、存储、解析与挂起恢复的渲染通道接口：命令列表表的 `pfnBeginRenderPass` 与 `pfnEndRenderPass`（表类型 20），把应用的渲染通道接到本驱动的渲染通道推断上。

## 职责

- 负责：`pfnBeginRenderPass` 一次调用里的全部输入——各渲染目标与深度模板两面的开始、结束访问，五个标志位：判定哪些附件上光栅、按出现次序排成槽位、取各附件的加载方式与清除值、判定深度模板的哪几面上光栅、收集结束时要做的解析、处理挂起与恢复位，以及取值不合法时的拒绝。
- 负责：按计划操作命令列表——与设渲染目标同一处建法的绑定快照、在入口处立即开 Vulkan 渲染、记下显式通道状态与解析清单的深拷贝。
- 负责：`pfnEndRenderPass` 的结束——结束 Vulkan 渲染、按清单逐子资源解析、清空绑定快照与显式状态。
- 不负责：没有显式通道时按绑定推断开通道的规则、待清表、通道开与结束的时机，归[渲染通道推断](../../render-targets/pass-inference/README.md)（`D12-RT-PASS`）。
- 不负责：绑定快照的建法、渲染目标槽位与深度模板视图的读取，归[渲染目标绑定](../../render-targets/rt-binding/README.md)（`D12-RT-BIND`）。
- 不负责：解析的方式、格式族与 sRGB 规则、后端项的选择，归[多重采样解析](../../render-targets/resolve/README.md)（`D12-RT-RSLV`）；本模块按清单逐项调它的公共主体。
- 不负责：扩展特性 10 的"报不报"、表类型 20 的填表、1006 的 `RenderPassTier` 与回退开关，归[加载与设备](../../loading/README.md)的 `D12-LOAD-DDI`、`D12-LOAD-CAPS` 与[12_x 命令与状态扩展](../README.md)（`D12-X12`）。
- 负责：通道的视图掩码（视图实例化的多视图通道）按绘制一侧的有效掩码提交。显式通道在入口处开成单视图，之后由绘制一侧按掩码重开，见[视图实例化](../view-instancing/README.md)（`D12-X12-VINST`）。
- 边界：显式通道与推断共用同一份通道状态与绑定快照。通道中途被屏障、查询、立即写入等断开之后，重开按推断的规则做，加载方式一律 `LOAD`，深度模板的面仍按本通道记下的面。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_cmd_rpass.c`、`d3d12_cmd_rpass.h` | 两个入口、显式通道状态、解析清单的深拷贝与释放 |
| `d3d12_rpass_rules.h` | 纯函数（header-only，`static inline`）：通道计划 `struct d3d12_rpass_plan` 的判定 |
| `d3d12_cmd_pass.c`、`d3d12_cmd_pass.h` | `d3d12_cmd_pass_open_explicit`（按计划开通道）、`d3d12_cmd_pass_explicit_end`、显式两面标志 |
| `d3d12_cmd_rt.c`、`d3d12_cmd_rt.h` | 绑定快照的建法 `d3d12_cmd_rt_targets_fill` 与 `d3d12_cmd_rt_targets_clear` |
| `d3d12_cmd_resolve.c`、`d3d12_cmd_resolve.h` | 解析的公共主体 `d3d12_cmd_resolve_record`（谓词区间可关） |
| `d3d12_cmd_list_state.h`、`d3d12_cmd_list_state.c`、`d3d12_cmd_list.c`、`d3d12_cmd_list.h` | 显式通道状态内嵌在列表对象里（对象定义在 `d3d12_cmd_list_state.h`，访问器在 `d3d12_cmd_list_state.c`）；复位与销毁的收尾在 `d3d12_cmd_list.c` |
| `d3d12_ddi_tables.c` | 表类型 20 的填表（`d3d12_ddi_fill_render_pass`） |
| `d3d12_ext_features.c` | 扩展特性 10 的登记行 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c`、`src/panfrost/d3d12/d3d12_caps_switches.c` | 1006 的 `RenderPassTier`（`d3d12_caps_options.c`）与回退开关 `d3d12_caps_render_pass_supported`（`d3d12_caps_switches.c`） |
| `tests/d3d12_rpass_rules_test.c` | 规则头的单测（`D12-X12-RPASS (rules)`） |
| `tests/d3d12_cmd_rpass_test.c` | 两个入口的单测（`D12-X12-RPASS`） |

## 与 PanVK 的接法

前端不调 PanVK 一侧的函数：开与结束走渲染通道推断已有的后端项 `cmd_begin_rendering`（渲染参数带视图掩码）与 `cmd_end_rendering`，解析走 `cmd_resolve_image`。前端不含 Vulkan 头。

## 本目录的文件

- [design.md](design.md)：两个入口的判定次序、上光栅与槽位、加载方式与面、存储一律 `STORE` 与解析的位置、挂起与恢复、不受谓词控制，以及设计选择。
- [reference.md](reference.md)：表项与结构、计划的字段、全部原因行与详细行、扩展特性 10 与表类型 20。
- [platform.md](platform.md)：运行时对层级与表的核对、层级 0 时应用的调用照样可用（由运行时换算）、通道里允许与不允许的命令、挂起与恢复的规则、运行时的调用次序。
- [testing.md](testing.md)：两个单测的分组、探针 `-x12` 的渲染通道八项、WARP 上的结果、上板时要核对与判读的项，以及验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
