# 必需能力自查的接口与日志

本文写自查的调用点、进程缓存、日志行的原文与字段，以及快照行里格式位掩码的位序。检查表、预核输入与设计选择见 [design.md](design.md)。

## 调用点

### GetCaps（类型 130）

`Adapter.cpp` 的 `GetCaps` 在 `D3D11DDICAPS_3DPIPELINESUPPORT` 分支里先做预核，再填 `D3D11DDI_3DPIPELINESUPPORT_CAPS::Caps`。预核只读开关与进程缓存，不建屏，也不查屏能力。

| 输入 | 来源 | 对最高档的影响 |
|---|---|---|
| 回退开关 | `RK_UMD_FL100`、`C:\rock5t\rk_umd_fl100.txt`、DLL 同目录的 `rk_umd_fl100.txt`、适配器键的 `REG_DWORD`，或本进程里运行时拒过 10.1 设备的退路 | 最高档为 10_0 |
| D3D11.1 接口开关 | `RK_UMD_D3D11` 与两处关闭文件 | 关时为 10_1 |
| 软件屏 | `RK_D3D10_SW` 恰为 `1` | 为 10_1：软件屏没有外壳阶段、域阶段与强制采样数 |
| 几何着色器 | `RK_GS` 恰为 `0` 时为关 | 关时为 10_1：几何阶段是 11_0 的必需能力，`max_viewports` 也只有 1 |
| 上一次整套核对的结论 | 本进程缓存的原子量 | 不过的档及以上不报告；缓存初值为 11_1 |

两个关闭开关的上限不是预核的输入：`PrecheckHighest` 不收它，由 `HighestReportedFor` 在预核之后与预核结论合成（见下）。

功能等级测试开关打开时，预核的结论不改变上报：最高档取 11_1 与关闭开关上限的较小值，预核低于 11_1 时只写一行说明。没有测试开关时按预核结论与关闭开关上限决定报的最高档，见[功能等级上报](../../../d3d11/feature-level/reporting/README.md#报的档与能力)。预核只到 10_x 时不核对、不写自查行。

### CreateDevice

`Device.cpp` 的 `CreateDevice` 在建屏成功、`pDevice->screen` 与 `pDevice->screen_cookie` 赋值之后做整套核对。条件是自查模式不是 OFF，且运行时选中的等级 `Extract3DPipelineLevel(Flags)` 恰为 11_0 或 11_1。10_x、9_x 与 12_x 不核对，也不写自查行。

整套核对从屏读一份快照（`pipe_screen` 的 `caps`、`shader_caps`、`compute_caps` 与 `is_format_supported`），依次核对 11_0 与 11_1，然后把两档都过的最高档写进进程缓存。测试开关打开时结论只用于日志与缓存，不拒绝建设备；缺省模式下运行时选中的这一档不过时回 `E_FAIL`，写原因行并拆掉本设备的屏。快照里的 `max_viewports` 取 `caps.max_viewports`：v10 且几何模拟开着时 16，`RK_GS=0` 时 1，两档都要求不小于 16。

### 进程缓存

- 变量：`X3Smoke.cpp` 的 `flcheck_cached_passed`，类型 `volatile LONG`。
- 读：`d3d10umd_flcheck_cached_passed`，用 `InterlockedCompareExchange` 原子读；初值 `-1` 按 11_1 返回。
- 写：`d3d10umd_flcheck_note_passed`，用 `InterlockedExchange` 原子写。
- 取值：两档都过是 11_1（3），只过 11_0 是 11_0（2），都不过记 10_1（1）。

## 快照行

每进程第一次整套核对写一行。字段次序与 `ScreenSnapshot` 的声明次序相同。

```text
flcheck: snapshot 2d=%u cube_levels=%u 3d_levels=%u layers=%u rt=%u vp=%u aniso=%u so=%u cs_threads=%u cs_local=%u cs_grid=%u/%u/%u input=%u stage_ins=%u/%u/%u/%u/%u/%u images=%u/%u/%u/%u/%u/%u buffers=%u/%u/%u/%u/%u/%u formats=0x%04x force_samples=%d
```

| 字段 | 含义 |
|---|---|
| `2d` | `caps.max_texture_2d_size` |
| `cube_levels` | `caps.max_texture_cube_levels`；边长按 `1 << (级数 - 1)` 计算 |
| `3d_levels` | `caps.max_texture_3d_levels`；换算同立方纹理 |
| `layers` | `caps.max_texture_array_layers` |
| `rt` | `caps.max_render_targets` |
| `vp` | `caps.max_viewports`；v10 且几何模拟开着时 16，`RK_GS=0` 时 1 |
| `aniso` | `caps.max_texture_anisotropy` 的整数部分 |
| `so` | `caps.max_stream_output_buffers` |
| `cs_threads` | `compute_caps.max_threads_per_block` |
| `cs_local` | `compute_caps.max_local_size` |
| `cs_grid` | `compute_caps.max_grid_size[0..2]` |
| `input` | 顶点阶段的 `max_inputs` |
| `stage_ins` | 六个阶段的 `max_instructions`，次序是顶点、外壳、域、几何、像素、计算 |
| `images` | 六个阶段的 `max_shader_images`，次序同上 |
| `buffers` | 六个阶段的 `max_shader_buffers`，次序同上 |
| `formats` | 格式问答的 16 个布尔值，位序见下表 |
| `force_samples` | 1 = 建屏时的 cookie 非空，强制采样数的私有入口在场；0 = 软件屏 |

`formats` 的位序（低位在前）：

| 位 | 含义 |
|---|---|
| 0 | BC6H UF16 可采样 |
| 1 | BC6H SF16 可采样 |
| 2 | BC7 UNORM 可采样 |
| 3 | BC7 UNORM_SRGB 可采样 |
| 4 | `R8G8B8A8_UNORM` 4x 可当渲染目标 |
| 5 | `R8G8B8A8_UNORM` 8x 可当渲染目标 |
| 6 | `R16G16B16A16_FLOAT` 4x 可当渲染目标 |
| 7 | `R16G16B16A16_FLOAT` 8x 可当渲染目标 |
| 8 | `R32G32B32A32_FLOAT` 4x 可当渲染目标 |
| 9 | `B5G6R5_UNORM` 4x 可当渲染目标 |
| 10 | `B5G6R5_UNORM` 8x 可当渲染目标 |
| 11 | `B5G6R5_UNORM` 可采样 |
| 12 | `B5G6R5_UNORM` 可当渲染目标 |
| 13 | `B5G6R5_UNORM` 可混合 |
| 14 | `B5G5R5A1_UNORM` 可采样 |
| 15 | `B4G4R4A4_UNORM` 可采样 |

## 结论行

每一档一行，紧跟在第一次核对的快照行之后。

```text
flcheck: level 11_0 pass
flcheck: level 11_0 fail item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096
```

- `level`：等级名，取自 `Fl3DPipelineLevelName`（10_0、10_1、11_0、11_1）。
- `item`：第一条不满足的项名，取自 `ItemName`：`tex2d`、`tex3d`、`layers`、`rt`、`vp`、`aniso`、`input`、`so`、`cs`、`stages`、`uav`、`ctr`、`bptc`、`msaa`、`bpp16`、`fsc`。
- `subject`：出问题的字段名或格式名。
- `stage`：出问题的阶段名（`vertex`、`tess_control`、`tess_eval`、`geometry`、`fragment`、`compute`）；不按阶段检查的项写 `-`。
- `required` 与 `actual`：要求值与实际值。

通过的一档只写 `pass`，不写项名与取值。

## 最高通过档变化行

同一进程里之后的设备，核对结论与缓存相同时不写行；最高通过档变化时写一行。行首是入口名 `CreateDevice`。

```text
CreateDevice: flcheck: highest passed level 11_1 -> 11_0
```

## 拒绝行（缺省模式）

缺省模式下运行时选中的 11_0 或 11_1 这一档的整套核对不过时，`CreateDevice` 写一行原因再回 `E_FAIL`，并拆掉本设备的屏。对象是设备与运行时选中的档；项名、字段名、阶段、要求值与实际值取自这一档的第一条不满足项。同一原因第一次写全，之后按采样口径带次数（`d3d10umd_log_slot` 的计数器）。

```text
CreateDevice: REJECT device pipeline level 11_1 (3): item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096 (default mode, the full check for this level failed; close switches fall back to 10_1 or 11_0)
CreateDevice: REJECT device pipeline level 11_0 (2) again for the same reason (#3)
```

测试模式不写拒绝行（`BuildVerdictFor` 只写日志、照建）。

## 预核说明行

功能等级测试开关打开、预核给出的最高档低于 11_1 时写一行。行首是入口名 `GetCaps`；限频同其它开关行（前 3 次全写，之后按采样口径）。

```text
GetCaps: flcheck precheck: highest FL 10_1; the test switch reports 11_1 anyway
```

## 代码位置

| 位置 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/common/FlLimitCheck.h` | 快照结构、预核、整套核对与判定，纯逻辑 |
| `src/gallium/frontends/d3d10umd/common/FlLimitCheck_test.cpp` | PC 单测，注册在 `src/panfrost/lib/kmod/meson.build` 的 `d3d10umd_fl_limit` |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | 打开适配器时 `AdapterDecideLevels` 读预核与两个关闭开关，调 `DecideLevels` 把结论存进适配器；`GetCaps` 的类型 130、129 与 136 按结论的 `reported` 回答 |
| `src/gallium/frontends/d3d10umd/Device.cpp` | `CreateDevice` 建屏后填快照、核对、按自查模式判建不建、写日志 |
| `src/gallium/frontends/d3d10umd/common/X3Smoke.cpp` | 预核输入、关闭开关与进程缓存的读取（原子量） |
