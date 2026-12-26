# 必需能力自查的测试

本文写单元测试、电脑上的自查日志与开发板判据。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

测名 `d3d10umd_fl_limit`，源码 `src/gallium/frontends/d3d10umd/common/FlLimitCheck_test.cpp`。覆盖：

- `TextureExtent`：级数与边长的换算，级数 15 得 16384。
- 检查表逐项取门槛与门槛减一：16 个项名各在 11_0 与 11_1 上核第一条不满足项、要求值与实际值；11_1 另收 `bpp16`。`bpp16` 在 11_0 不检查。`vp` 取 15 与 16 两个值，两档都要求 16。
- 按代码计算的 Mali-G610 快照（板上尚无整份快照）：外壳与域阶段不在阶段表里时两档都停在 `stages`；两阶段在场而各阶段 UAV 未接时 11_0 过、11_1 停在顶点阶段的 `max_shader_images`；六阶段 UAV 与计数槽齐全时两档都过。`max_viewports` 按 `pan_screen.c` 取 16；`RK_GS=0` 的快照取 1，两档都停在 `vp`。`HighestPassed` 与进程缓存依次得 10_1、11_0、11_1。
- 软件屏快照：外壳与域阶段为 0、没有强制采样数的私有入口时第一条不满足项是 `stages`；只有 `fsc` 一项不满足时报 `fsc`。
- 预核：回退开关、D3D11.1 接口开关、软件屏、几何着色器与缓存结论的各种组合取最小值；缓存初值按 11_1。
- 结论：`DecideLevels` 对测试开关两态 × 预核四档 × 关闭开关三档逐个核对模式、最终最高档与报告档；OFF 模式只报到 10_1，测试开关只免预核。屏种类 `ScreenKindFor` 的逐值输入在 `d3d10umd_umd_policy` 第 18e 节。
- 两个关闭开关：`FlLevelCapFor` 的六个输入组合（env/固定文件/DLL 文件 × 两个开关）、两个同时在场的次序、环境变量其它取值的按不设处理。
- 自查模式与最高档：`ModeFor` 的测试开关、预核 10_x 与 11_x 的组合；`HighestReportedFor` 在缺省模式、测试模式与 OFF 下对关闭开关上限的取值。
- 结论到"报不报、建不建"的判定：测试开关下不拒，缺省模式下不过时拒。
- 项名与阶段名：`ItemName` 的 15 个值与 `StageName` 的 6 个值逐个核。

真实输入：BPTC 的四项按开发板实测的纹理特性寄存器 `0xc1ffff9e` 的第 14、15、16 位求出；格式位掩码与阶段槽数取 `pan_screen.c`、`pan_model.c` 与 `pan_format.c` 的值；开关取值按单测要求的逐值组合（不设、`0`、`1`、空串、` 1`、`00`、`true`、`110`）。格式问答的其余项按检查表的门槛与门槛减一各输入一遍。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\<源目录> -BuildDir mesa\build\<构建目录>
```

结果（第二段，x64 构建目录）：`Ok: 118 / Fail: 0 / Skipped: 1`，`d3d10umd_fl_limit` 与 `d3d10umd_umd_policy` 都是 `OK`。

## 电脑上的自查日志

电脑上的整链用 `fl11probe -swdll`，进程设 `RK_D3D10_FAKE_SCREEN=pan10`（不设 `RK_UMD_FL11`，缺省报 11_1），`-fl 11_1` 请求 11_1 设备。仿真屏的外壳与域阶段为 0、立方纹理边长 4096，两档都停在 `tex2d`。原文：

```text
flcheck: snapshot 2d=16384 cube_levels=13 3d_levels=12 layers=256 rt=8 vp=16 aniso=16 so=4 cs_threads=1024 cs_local=32768 cs_grid=65535/65535/65535 input=32 stage_ins=2147483647/0/0/2147483647/2147483647/2147483647 images=64/0/0/64/64/64 buffers=32/0/0/32/32/32 formats=0xf80f force_samples=0
flcheck: level 11_0 fail item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096
flcheck: level 11_1 fail item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096
```

快照行每进程只在第一次整套核对时写一行；两行结论紧跟其后。`force_samples=0` 是仿真屏没有 panfrost 的私有入口。`vp=16` 是仿真屏的 `max_viewports`。

## 开发板判据

### 测试开关（第一段已过）

不设 `RK_UMD_FL11`（缺省报 11_1）时，用户态驱动日志必须有快照行与 11_0、11_1 各一行结论。Mali-G610 的立方纹理边长是 16384、外壳与域阶段的指令数取曲面细分的实现：

- 包里没有曲面细分时，11_0 的结论是 `stages` 不满足（预期）。其余项不满足会挡住缺省改档。
- 包里有曲面细分时，两档都应通过，或停在 `uav`、`ctr` 一类尚未接的项上。按实际原文判。

开关打开、panfrost 屏上的自查记录如下。ARM64、x64、x86 三架构的四行相同。

| 日期 | 驱动包 | 条件 | 结论 |
|---|---|---|---|
| 2026-11-04 | 0.0.1104.1335 | panfrost 屏，三架构相同 | 立方纹理级数 15，边长 16384，`force_samples` 为 1。外壳与域阶段指令数为 0。11_0 与 11_1 都停在 `stages` 的 `tess_control`。没有曲面细分，与上面“没有曲面细分时 11_0 停在 `stages`”一致 |
| 2026-11-05 | 0.0.1105.405 | panfrost 屏，三架构相同 | 快照行与两档结论行与上一行相同 |

开发板实测原文（第一段）：

```text
CreateDevice: FL11 switch on -> device pipeline level 11_1 (3, Flags=0x00000006, env RK_UMD_FL11=1)
flcheck: snapshot 2d=16384 cube_levels=15 3d_levels=15 layers=2048 rt=8 vp=16 aniso=16 so=4 cs_threads=1024 cs_local=32768 cs_grid=65535/65535/65535 input=32 stage_ins=16384/0/0/16384/16384/16384 images=64/0/0/64/64/64 buffers=32/0/0/32/32/32 formats=0xffff force_samples=1
flcheck: level 11_0 fail item=stages subject=max_instructions stage=tess_control required=1 actual=0
flcheck: level 11_1 fail item=stages subject=max_instructions stage=tess_control required=1 actual=0
```

快照行在 `rt` 之后加了 `vp` 字段；上表的板上原文记录于加字段之前，Mali-G610 的 `max_viewports` 按 `pan_screen.c` 是 16（v10 且几何模拟开着），`RK_GS=0` 时是 1。加字段后的行样如上，其余字段与当时相同。

第一段的等级行前缀是 `CreateDevice: device pipeline level … (… source …)`，两种前缀的含义相同。

### 缺省模式（第二段）

1. 缺省重启：dwm 的日志有快照行与 11_0、11_1 两档 `pass`；`CreateDevice` 的等级行是 11_x、来源 `default`。有一档不是 `pass` 时不合并，按[设备创建的测试 › 开机黑屏的恢复](../../../d3d-umd/loading/device-creation/testing.md#开机黑屏的恢复)恢复后提交问题并附日志原文。
2. 整套核对不过时的拒绝分支：电脑上未复现（电脑没有 panfrost 屏；软件屏的预核只到 10_1，走不到缺省模式）。板上在运行时选中的这一档不过时出现，日志应是上面的拒绝行与 `CreateDevice` 返回 `E_FAIL`；同一进程再建一次的结果一并记下。
3. 关闭开关：`rk_umd_fl11_off.txt` 与 `rk_umd_fl111_off.txt` 分别把等级行压到 10_1 与 11_0，见[设备创建的测试](../../../d3d-umd/loading/device-creation/testing.md#开发板判据第二段)。

缺省档的自查记录如下。

| 日期 | 驱动包 | 条件 | 结论 |
|---|---|---|---|
| 2026-11-08 | 30.0.1108.135 | 缺省档（不设开关），panfrost 屏，dwm，两次开机 | 通过：`flcheck: level 11_0 pass`、`flcheck: level 11_1 pass`；等级行 `device pipeline level 11_1 (3, Flags=0x00000006, source default)` |
| 2026-11-14 | 30.0.1114.155 | 缺省档，Edge 157（`--disable-gpu-sandbox`，取 GPU 进程的用户态驱动日志） | 通过：`edge://gpu` 的 `D3D11 Feature Level` 为 `11_1`，`GL_RENDERER` 为 `… Direct3D11 vs_5_0 ps_5_0, D3D11-30.0.1114.155`；Canvas、Compositing、WebGL、WebGPU、Video Decode 为 `Hardware accelerated`；Rasterization 与 Skia Graphite 为 `Unavailable`，原因是浏览器的策略（只对部分厂商开 GPU 光栅化；Graphite 要求 D3D11 等级 12.0 以上）。GPU 进程日志 `device pipeline level 11_1 (3, Flags=0x00000006, source default)`、`runtime accepted the D3D11.1 DDI device (FL 11_1)` |
