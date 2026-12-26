---
id: VK-RAST-CLIP
title: 裁剪与剔除距离
paths:
  - mesa:src/panfrost/vulkan/panvk_clip_cull.h
  - mesa:src/panfrost/vulkan/panvk_clip_cull.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_gs.c
  - mesa:src/panfrost/vulkan/panvk_passthrough_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/panvk_clip_cull_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_godot_spv_test.c
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/vulkan/tests/meson.build
---
# 裁剪与剔除距离

上级：[光栅化补齐](../README.md)。

Mali 没有裁剪平面。顶点阶段仍然写 `gl_ClipDistance`，"距离小于 0 就丢弃"的判断由片元着色器做：按 sysval 给的个数，逐个读插值后的裁剪距离。剔除距离没有对应的硬件判断，照 Asahi 的做法（`src/asahi/compiler/agx_nir_lower_cull_distance.c`，MIT 许可，只读参考）：顶点阶段按原样写剔除距离的原值，另写一组"在内侧"插值量；片元阶段在像素内三个点上读插值量，三处都为 0 就丢弃。Asahi 的片元一侧用屏幕空间导数，本驱动不用：带导数的片元着色器要硬件启动辅助线程，原因见 [design.md](design.md) 的"剔除判断不用导数"。两个能力位（`shaderClipDistance`、`shaderCullDistance`）与上限只在 v10 且 `RK_VK_GS` 打开时报，与多视口同一个开关（`panvk_vX_physical_device.c`）。

## 职责

- 负责：顶点阶段裁剪与剔除距离数组的槽形：紧凑数组换两个 vec4 槽；剔除距离挪进自己的两个槽，插值量另占两个槽。
- 负责：几何着色器交给 poly 拆段之前，距离输出的槽偏移必须是常量。
- 负责：片元着色器里按个数逐个判裁剪距离、按插值量判剔除距离的代码，以及它们读的 sysval。
- 负责：六个 vec4 槽（裁剪两个、剔除原值两个、剔除插值量两个）在 varying 缓冲里的固定槽排法。
- 负责：两个能力位与三个上限的报名。
- 不负责：多视口与逐视口裁剪框，归[多视口与裁剪数组](../viewports/README.md)（`VK-RAST-VPORT`）。
- 不负责：线框与点填充，归[线框与点填充](../fill-mode/README.md)（`VK-RAST-FILL`）。
- 不负责：层号与视口号的输出，归[着色器输出层号与视口号](../layer-viewport-output/README.md)（`VK-RAST-LVOUT`）。
- 不负责：采样位置，归[采样位置](../sample-locations/README.md)（`VK-RAST-SLOC`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 两组独立 vec4 槽 | `VK-RAST-CLIP-SPLIT` | 撤销 runtime 的合并位置，把裁剪与剔除分别降成独立 vec4 数组 | `panvk_clip_cull.c` 的 `panvk_nir_lower_clip_cull_distance_to_vec4s`、`restore_merged_cull_vars` |
| 剔除插值量 | `VK-RAST-CLIP-CULL` | 原值留在 `CULL_DIST0/1`，另写"距离 ≥ 0 ? 1 : 0"到两个独立槽 | `panvk_clip_cull.c` 的 `panvk_nir_lower_vs_cull_distances` |
| 几何输出的槽偏移 | `VK-RAST-CLIP-GSIO` | 降 I/O 前把输出的间接 deref 展开成 if-else 树，降完折叠常量 | `panvk_nir_lower_gs.c` 的 `panvk_nir_lower_gs_io` |
| 固定槽与个数 sysval | `VK-RAST-CLIP-SLOT` | 两组距离与插值量进固定槽的掩码、槽次序、`clip_count` 与 `cull_count` | `panvk_clip_cull.h` 的 `panvk_clip_cull_fixed_varying_mask`；`panvk_vX_cmd_draw.c` 的绘制准备；`panvk_shader.h` |
| 片元阶段的两组判断 | `VK-RAST-CLIP-FS` | 按输入形状读距离、8 个比较与个数门槛、丢弃 | `panvk_clip_cull.c` 的 `panvk_nir_lower_fs_clip_distances`、`load_fs_slot` |

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_clip_cull.h` | 个数 sysval 的布局、固定槽掩码、顶点与片元降低的接口 |
| `src/panfrost/vulkan/panvk_clip_cull.c` | 撤销 runtime merge 的位置并分别降低两组距离；VS/GS 剔除输出另写插值量；FS 按输入形状逐元素读取并加两组判断 |
| `src/panfrost/vulkan/panvk_nir_lower_gs.c` | 几何着色器降 I/O 前展开输出的动态下标、降完折叠槽偏移，交给 poly 时输出偏移都是常量 |
| `src/panfrost/vulkan/panvk_passthrough_gs.c` | 内部直通几何着色器按原样移动顶点段的全部输出，含两个插值量槽 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | 顶点阶段的两次降低调用点；固定槽掩码的能力位判断；片元阶段的调用点；几何着色器的个数 |
| `src/panfrost/vulkan/panvk_shader.h` | 图形 sysval 里的 `fs_clip_cull` |
| `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | 绘制准备填 `clip_count` 与 `cull_count` |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 绘制侧的固定槽掩码 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 两个能力位与三个上限的报名 |
| `src/panfrost/vulkan/tests/panvk_clip_cull_test.c` | 离线单测，直接在 NIR 上运行同一段降低 |
| `src/panfrost/vulkan/tests/panvk_godot_spv_test.c` | 离线单测，CTS 距离用例的真实 SPIR-V 按驱动次序编出各段二进制 |

单测由 `src/panfrost/vulkan/tests/meson.build` 注册为 `panvk_clip_cull`，只在 x86_64 主机、开了单测时编。

## 限制

- 判据是"插值后的距离小于 0"（裁剪）与"插值量在像素内三个点上都为 0"（剔除）。裁剪距离的插值按位置做，剔除的插值量按线性做；裁剪边两侧的判定与规范一致，开发板上按 CTS 判。
- 剔除判断的后两个点按 `interpolateAtOffset` 的读法求值。开发板上这种读法只在多采样目标的 CTS 用例上核对过，单采样目标上的剔除结果未核对。诊断开关 `RK_VK_CULL_DERIV=1` 把后两个点改成屏幕空间导数，供对照。
- 片元着色器与顶点阶段分开编时，个数靠运行时 sysval：一次绘制只有"全有或全无"的个数，来自绑定的预光栅化阶段，这与规范一致（个数是绘制状态的一部分）。
- 应用几何着色器当生产者时，PanVK 已在 poly 拆段前把 GS 输入与输出分别换成独立 vec4 槽、把输出偏移折成常量，并只给 GS 的剔除输出另写插值量；单测覆盖 0+8、8+0、4+4、5+3 及 I/O lowering 后的 NIR 校验。实际图像与 CTS 结果仍需上板确认。
- 直通几何着色器按键移动距离输出时，`num_slots` 用的是"裁剪加剔除的距离个数"而不是槽数；合计不超过报名的 8 时两组各最多两个槽，单槽内分量数正确，跨槽的分量落在下一组固定槽上，偏移与片元端一致；这一路未在开发板核对。
- 片元读 varying 的 8 位偏移：驱动按"片元着色器的输入个数不超过 16"选 `LD_VAR_BUF_IMM`（`panvk_vX_shader.c`），偏移却是 16 × (固定槽数 + VAR 号)。多视口、裁剪、剔除、多边形模式四项全开时固定槽是 8 个，`VARYING_SLOT_VAR8` 起的偏移超过 255，打包时溢进相邻字段（`va_pack.c`）；没有剔除插值量槽时是 6 个，从 `VAR10` 起越界。驱动现在不挡这种情形；改走带属性描述符的 `LD_VAR` 也要先核对那条路：`emit_varying_descs` 按"固定槽数 + 一般 varying 数"写描述符，`prepare_fs_driver_set` 按片元着色器的输入个数分配（`csf/panvk_vX_cmd_draw.c`），固定槽多时前者大于后者 `[推断]`。
- 架构 10 上报 `tessellationShader`；域着色器当距离的生产者时，距离槽形、剔除插值量与软件变体见[细分模拟的设计](../../gs-tess-so/tessellation/design.md#裁剪与剔除距离)。

做法、算式与设计选择见 [design.md](design.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panvk_clip_cull`、`panvk_godot_spv` | 距离算式与 CTS 着色器的离线单测 | `meson test -C <构建目录> panvk_clip_cull panvk_godot_spv` |
| L1 | `vkgeom -raster` | 裁剪距离与剔除距离两个用例 | `mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000` |

## 本目录的文件

- 本文件：职责、组成、代码位置与限制。
- [design.md](design.md)：槽形、插值量、几何输出偏移、固定槽与片元判断的做法与设计选择。
- [testing.md](testing.md)：离线单测的分组与用例，`vkgeom -raster` 里裁剪与剔除的用例、判据与验证记录。
