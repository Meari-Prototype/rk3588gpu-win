---
id: CMP-RCL-PCAPS
title: panfrost 计算能力
paths:
  - mesa:src/gallium/drivers/panfrost/pan_compute_caps.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_compute_caps_test.c
  - mesa:src/gallium/drivers/panfrost/pan_subgroup_caps.h
  - mesa:src/gallium/drivers/panfrost/pan_subgroup_caps_test.c
  - mesa:src/gallium/drivers/panfrost/pan_nir_lower_num_subgroups.h
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/drivers/panfrost/pan_nir_lower_num_subgroups_test.c
  - mesa:src/gallium/frontends/rusticl/util/math.rs
  - mesa:src/gallium/frontends/rusticl/core/kernel.rs
  - mesa:src/gallium/frontends/rusticl/core/platform.rs
  - mesa:src/panfrost/lib/kmod/meson.build
---
# panfrost 计算能力

本模块给出计算任务的工作组上限：一组多少个线程、每个方向多大、一组能用多少共享内存。

## 职责

- 负责：在 gallium panfrost 建屏时把三个上限填进 `pipe_compute_caps`，让 rusticl 报告为 `CL_DEVICE_MAX_WORK_GROUP_SIZE`、`CL_DEVICE_MAX_WORK_ITEM_SIZES`、`CL_DEVICE_LOCAL_MEM_SIZE`，并与 Vulkan 驱动报告的上限对齐。
- 负责：取值与硬件一致。上限报告得偏小，能运行的内核无法运行；报告得偏大，内核按上限声明工作组时硬件派发不了。
- 负责：报告子组能力（子组宽、每组最多几个子组、支持的阶段与运算），让 rusticl 报告 `__opencl_c_subgroups` 与 `CL_DEVICE_MAX_NUM_SUB_GROUPS`；并在进 Mali 编译器之前把内核里的子组数换成按工作组大小算的式子，工作组大小可变的内核也能编译。
- 负责：线程数超过上限的派发切成多个提交，使单个提交在 GPU 上的执行时间短于系统的超时检测（缺省 2 s），见 [设计](design.md) 的"超大派发的分段提交"一节。
- 不负责：设备从哪来，归[设备探测](../device-probe/README.md)（CMP-RCL-PROBE）。
- 不负责：Windows 上的 POSIX 收口，归[POSIX 收口](../posix/README.md)（CMP-RCL-POSIX）。
- 不负责：计算单元数、全局内存这类设备属性由 panfrost 屏自己填，本模块不改。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_compute_caps.h` | `pan_compute_limits_for_arch` 与 `struct pan_compute_limits`（`static inline`，单测只包含它） |
| `src/gallium/drivers/panfrost/pan_screen.c` | `panfrost_init_compute_caps` 调用上面的函数填 `pipe_compute_caps` |
| `src/gallium/drivers/panfrost/pan_compute_caps_test.c` | 上面那个头的单测 |
| `src/gallium/drivers/panfrost/pan_subgroup_caps.h` | `pan_subgroup_caps_for_arch`：子组能力的四个字段；单测 `pan_subgroup_caps_test.c` |
| `src/gallium/drivers/panfrost/pan_nir_lower_num_subgroups.h` | `pan_nir_lower_num_subgroups`：子组数的降级；`pan_shader.c` 的 `panfrost_shader_compile` 对计算程序调用；单测 `pan_nir_lower_num_subgroups_test.c` |
| `src/gallium/frontends/rusticl/util/math.rs` | `launch_grid_steps`、`launch_grid_pieces`：超大派发的分段步长与段数，单测在同一个文件 |
| `src/gallium/frontends/rusticl/core/kernel.rs` | `Kernel::launch` 按步长循环调 `launch_grid`，第一次切分时写一行日志 |
| `src/gallium/frontends/rusticl/core/platform.rs` | 环境变量 `RUSTICL_MAX_LAUNCH_THREADS`：一个提交的线程数上限，缺省 16,777,216，0 表示不切 |
| `src/panfrost/lib/kmod/meson.build` | 单测的注册；只 x64 host、suite `panfrost`，套在 `if not with_gallium_panfrost` 里 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->

## 参考

三个上限按架构取值：

| 字段 | arch >= 6（含 Mali-G610） | arch < 6（Midgard） |
|---|---|---|
| `max_block_size[0..2]`（每个方向的线程数） | 1024 | 128 |
| `max_threads_per_block`（一组的总线程数） | 1024 | 128 |
| `max_local_size`（一组的共享内存，字节） | 32768 | 32768 |

取值由 `pan_compute_limits_for_arch`（`pan_compute_caps.h`）按架构计算得出，`panfrost_init_compute_caps`（`pan_screen.c`）把它填进 `pipe_compute_caps`。rusticl 再报告为 `CL_DEVICE_MAX_WORK_GROUP_SIZE`、`CL_DEVICE_MAX_WORK_ITEM_SIZES`、`CL_DEVICE_LOCAL_MEM_SIZE`。

子组能力按架构取值：

| 量 | arch >= 9（含 Mali-G610） | arch 7 | arch 6 | arch < 6（Midgard） |
|---|---|---|---|---|
| 子组宽 | 16 | 8 | 4 | 不报告子组 |
| 每组最多几个子组（`CL_DEVICE_MAX_NUM_SUB_GROUPS`） | 64 | 128 | 256 | 0 |

内核里 `get_num_sub_groups()` 的返回值是工作组的线程数向上取整除以子组宽。工作组大小在入队时才确定的内核（不带 `reqd_work_group_size`）按当次派发的工作组大小算。

## 本目录的文件

- [design.md](design.md)：为什么这样报告、与硬件和 Vulkan 报告上限的对齐依据、子组能力与子组数的降级、设计选择与依赖原因。
- [testing.md](testing.md)：与板上 Vulkan 报告上限的对照、单测与验证记录。
