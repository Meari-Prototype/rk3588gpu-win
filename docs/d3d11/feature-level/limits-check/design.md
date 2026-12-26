# 必需能力自查的设计

本文说明功能等级 11_0 与 11_1 的必需能力怎么核对：查哪些项、门槛值、预核与整套核对的分工，以及核对结论怎么决定报告哪一档、建不建设备。接口与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 代码位置

纯逻辑在 `src/gallium/frontends/d3d10umd/common/FlLimitCheck.h`，不依赖 WDK、D3D 与 gallium 头，也不读全局状态。单测 `FlLimitCheck_test.cpp` 由 `src/panfrost/lib/kmod/meson.build` 注册为 `d3d10umd_fl_limit`。系统侧读取开关与屏能力、写日志的部分在 `Adapter.cpp`、`Device.cpp` 与 `X3Smoke.cpp`。

## 检查表

11_0 与 11_1 的必需能力来自微软的功能等级表与 11.1 格式表。表中"门槛"是检查的判断值，屏上的取值由调用点按字段名从 `pipe_screen` 读出后填入快照。

| 项名 | 11_0 | 11_1 | 屏上取自 |
|---|---|---|---|
| `tex2d` | 2D 与立方纹理的边长不小于 16384 | 同 11_0 | `max_texture_2d_size`；立方纹理的边长由 `max_texture_cube_levels` 按 `1 << (级数 - 1)` 计算 |
| `tex3d` | 3D 纹理的边长不小于 2048 | 同 11_0 | `max_texture_3d_levels`，换算同立方纹理 |
| `layers` | 纹理数组的层数不小于 2048 | 同 11_0 | `max_texture_array_layers` |
| `rt` | 渲染目标不少于 8 | 同 11_0 | `max_render_targets` |
| `vp` | 视口与裁剪框不少于 16 | 同 11_0 | `max_viewports`；panfrost 在 v10 且几何模拟开着时报 16，`RK_GS=0` 时报 1（`pan_screen.c`） |
| `aniso` | 各向异性不小于 16 | 同 11_0 | `max_texture_anisotropy` |
| `input` | 顶点阶段的输入不少于 32 | 同 11_0 | 顶点阶段的 `max_inputs` |
| `so` | 流输出缓冲不少于 4 | 同 11_0 | `max_stream_output_buffers` |
| `cs` | 每组线程不少于 1024；组内共享内存不少于 32768 字节；每维组数不少于 65535 | 同 11_0 | `max_threads_per_block`、`max_local_size`、`max_grid_size[3]` |
| `stages` | 几何、外壳、域、计算四个阶段的 `max_instructions` 大于 0 | 同 11_0 | `shader_caps[<阶段>]` |
| `uav` | 像素与计算阶段的 `max_shader_images` 不少于 8 | 六个阶段都不少于 64 | `shader_caps[<阶段>]` |
| `ctr` | 像素与计算阶段的 `max_shader_buffers` 不少于 8 | 六个阶段都不少于 32 | `shader_caps[<阶段>]` |
| `bptc` | BC6H UF16、BC6H SF16、BC7 UNORM、BC7 UNORM_SRGB 可采样 | 同 11_0 | `is_format_supported`，绑定 `PIPE_BIND_SAMPLER_VIEW` |
| `msaa` | `R8G8B8A8_UNORM` 与 `R16G16B16A16_FLOAT` 的 4x、8x，`R32G32B32A32_FLOAT` 的 4x 可当渲染目标 | 另加 `B5G6R5_UNORM` 的 4x、8x | `is_format_supported`，采样数与存储采样数相同，绑定 `PIPE_BIND_RENDER_TARGET` |
| `bpp16` | 不检查 | `B5G6R5_UNORM` 可采样、可当渲染目标、可混合；`B5G5R5A1_UNORM` 与 `B4G4R4A4_UNORM` 可采样 | `is_format_supported`，绑定按用途取采样视图、渲染目标或混合 |
| `fsc` | 屏是 panfrost，强制采样数的私有入口在场 | 同 11_0 | 建屏时的 cookie 非空 |

依据：

- 11_0 与 11_1 的必需能力项见功能等级表 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-devices-downlevel-intro]`。
- 格式与多重采样的行见 11.1 格式表 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/format-support-for-direct3d-11-1-feature-level-hardware]`；11_0 的表在同一目录。
- `fsc` 一项对应强制采样数的私有入口 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/ns-d3d11_1-d3d11_rasterizer_desc1]`；软件屏没有这个入口，也画不出与目标无关的光栅化。
- panfrost 屏的取值来源：`src/gallium/drivers/panfrost/pan_screen.c` 的 `panfrost_init_shader_caps`、`panfrost_init_compute_caps` 与屏能力赋值；计算上限另见 `pan_compute_caps.h`；格式行见 `src/panfrost/lib/pan_format.c`。

检查次序与上表相同。返回第一条不满足的项，日志写项名、该字段或格式的名称、要求值与实际值。不满足的项可能不止一条，第一条是修复后最可能改变结论的那一条：例如外壳与域阶段不在阶段表里时，11_0 停在 `stages`，而不是后面的 `uav`。几何模拟关闭（`RK_GS=0`）时 `max_viewports` 也报 1，`vp` 在 `stages` 之前，第一条不满足项是 `vp`。

## 快照

`ScreenSnapshot` 保存 `pipe_screen` 与 `pipe_compute_caps` 的取值，字段名与结构同名。`stage[6]` 的次序与 `shader_caps` 数组相同，依次是顶点、外壳、域、几何、像素、计算。`max_viewports` 直接取 `pipe_screen` 的 `caps.max_viewports`：v10 且几何模拟开着时是 16，`RK_GS=0` 时是 1。

格式问答的结果保存为布尔值，不保存格式号。原因：检查表按采样数与绑定逐格要求，每个格式在不同采样数下是不同的能力；调用点用 `is_format_supported` 查完填入，纯逻辑不需要包含 gallium 头，也不需要知道格式枚举。

`max_texture_anisotropy` 在 `pipe_screen` 里是浮点数，快照取整数部分。门槛是 16，截断不会把低于 16 的取值变成通过。

## 预核

预核在 `GetCaps` 查询 3D 管线等级能力时执行，此时还没有屏。输入与影响如下。回退开关最优先；其余各项是上限，取最小值。

| 输入 | 来源 | 对最高档的影响 |
|---|---|---|
| 回退开关 | `RK_UMD_FL100`、两处 `rk_umd_fl100.txt`、适配器键的 `REG_DWORD`（`X3Smoke.cpp` 的 `x3_fl100_switch` 第四处）或进程内退路 | 最高档为 10_0 |
| D3D11.1 接口开关 | `RK_UMD_D3D11` 与两处关闭文件 | 关时为 10_1：11_x 的设备要经 11.x 的 DDI 接口收 |
| 软件屏 | 屏种类（`X3Smoke.cpp` 的 `d3d10umd_screen_kind`，判定是 `UmdCaps.h` 的 `ScreenKindFor`：`RK_D3D10_SW` 恰为 `1`；同时 `RK_D3D10_FAKE_SCREEN` 恰为 `pan10` 时是 pan10 仿真，按硬件屏回答；不带 panfrost 的构建一律软件屏，环境变量本来会得出硬件屏或 pan10 仿真时每进程写一行降级原因） | 为 10_1：软件屏没有外壳阶段、域阶段与强制采样数 |
| 几何着色器 | `RK_GS` 恰为 `0` 时为 10_1 | 为 10_1：几何阶段是 11_0 的必需能力，`RK_GS=0` 时 `max_viewports` 也只有 1 |
| 上一次整套核对的结论 | 进程缓存的原子量 | 不过的档及以上不报告 |

两个关闭开关的上限不是预核的输入：`PrecheckHighest` 不收它，由 `HighestReportedFor` 在预核之后与预核结论合成（见下）。

没有核对过时，缓存取 11_1：尚未发现任何一个档不过。

预核的结论与关闭开关的上限合成报告的最高档（`HighestReportedFor`）：测试开关开着时取 11_1 与关闭开关上限的较小值；否则取预核结论与关闭开关上限的较小值。自查模式由 `ModeFor` 定：测试开关开 → 测试模式；预核只到 10_x → 不核对；其余是缺省模式。关闭开关把上限压到 10_1 时，运行时只会选 10_x，不触发整套核对；压到 11_0 时只核对 11_0。

## 整套核对

整套核对在 `CreateDevice` 建屏之后执行，条件是自查模式不是 OFF，且运行时选中的等级是 11_0 或 11_1。过程：

1. 按检查表从屏能力填一份快照。
2. 依次核对 11_0 与 11_1，每档得到通过或第一条不满足的项。
3. 把两档都过的最高档记进进程缓存：两档都过是 11_1，只过 11_0 是 11_0，都不过记 10_1。之后的预核用它。

每进程第一次核对写一行快照，每档写一行结论。结论行的项名与字段名取自 `ItemName` 与 `LevelCheck::subject`，阶段名取自 `StageName`。

## 结论怎么用

| 模式 | 何时 | 核对 | 报告 11_x | 建 11_x 设备 |
|---|---|---|---|---|
| 不核对 | 预核只到 10_x：回退开关开、D3D11.1 接口关、软件屏、几何着色器关 | 不做，不写自查行 | 不报告 | 不涉及 |
| 测试开关 | 功能等级测试开关 `RK_UMD_FL11=1` | 两级核对都写日志 | 照报到 11_1（关闭开关的上限仍压着） | 允许：测试需要 11_x 设备，整套核对不过也不拒 |
| 缺省模式 | 没有测试开关、预核到 11_x | 两级核对都写日志 | 按预核结论与关闭开关的上限 | 这一档的整套核对通过才允许；不过时返回 `E_FAIL` 并写原因 |

10_0 与 10_1 的报告与建设备不受自查影响：`DecideLevels` 给出的报告档至少是 10_1，`BuildVerdictFor` 对这两档恒为允许。

模式、最终最高档与报告的档由 `FlLimitCheck.h` 的 `DecideLevels` 一处计算得出。`Adapter.cpp` 的 `AdapterDecideLevels` 在打开适配器时读一次各开关、预核与屏种类，把结论存进适配器（`GetSupportedVersions` 重读注册表之后再算一次）；`GetSupportedVersions`、`GetCaps`（类型 129、130、136、143～157）与 `CreateDevice` 只读这份结论，不再各自现读开关。运行时选了高于报告档的 11_x 档时，`CreateDevice` 写一行 `REJECT … pipeline level … is above the reported level …` 后返回 `E_FAIL`。

缺省模式拒绝时，先按最高通过档写进程缓存，再回 `E_FAIL`。同一进程随后再建设备时，`GetCaps` 的预核已降到通过的档；运行时是否自动改试应用数组里的低档：未查到，`[推断]` 不作为恢复手段。开机黑屏的恢复次序见[设备创建的测试 › 开机黑屏的恢复](../../../d3d-umd/loading/device-creation/testing.md#开机黑屏的恢复)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 预核与整套核对分成两个纯函数 | 查 3D 管线等级能力时还没有屏，建屏要等 `CreateDevice`；两级各用当时能取得的信息 | 在 `GetCaps` 建一次屏再核对 | `Device.cpp` 的 `CreateDevice` 在建设备时建屏；`d3d10_gdi.c` 的建屏入口要设备句柄与内核回调 |
| 整套核对只看 11_0 与 11_1 | 这两档是本次要报告的上限，10_x 的既有行为不变 | 同时核对 10_0 与 10_1 的必需能力 | 10_x 的报值与改动前相同，多核对只会多写日志 |
| 返回第一条不满足的项 | 日志有限，一次写完全部缺口会占满日志；第一条足以定位修复的起点 | 返回全部不满足项 | 避免重复行占满日志并保留首条定位原因 |
| 格式能力存布尔值 | 纯逻辑不包含 gallium 头，格式枚举与采样数的组合由调用点查询 | 在纯逻辑里带格式号与采样数，自行推算格式支持 | `pan_screen.c` 的 `panfrost_is_format_supported` 按图块大小、纹理特性位与绑定综合判断，前端不应重算 |
| 每个阶段单独记录失败阶段 | 同一项在六个阶段的取值不同，日志要写清是哪个阶段 | 只写阶段数组的下标 | 检查表的 `uav`、`ctr`、`stages` 三项按阶段判 |
| 各向异性取整数部分 | 门槛是整数 16，`pipe_screen` 的取值实际是整数 | 快照保存浮点数并在日志里按浮点打印 | `pan_screen.c` 的 `max_texture_anisotropy` 赋值为 16.0 |
| 测试模式不因整套核对失败拒绝建设备 | 测试用的 11_0 设备在只有外壳与域阶段缺失时也要建得出来；拒绝会把整轮测试挡在建设备这一步 | 测试模式同样按整套核对拒绝 | 现有测试开关的目的就是在能力未齐时建设备 |
