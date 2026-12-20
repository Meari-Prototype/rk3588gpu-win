# 波操作扩展的测试

本文件写波操作的翻译、波大小核对与 1004 波宽的单测、探针与上板核对项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | `sm6_wavesize16`（`cs_6_6`，`[WaveSize(16)]`）按缺省能力译出，工作组 16×1×1；`sm6_wavesize32` 被拒，原因含 `requires wave size 32` 与 `fixed wave size of 16`，日志有 `wave size failed` 与着色器哈希，同一份程序译两次仅写一行 |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe` | 真后端（假 kmod 设备）上 `sm6_wave_match`、`sm6_wave_multiprefix`（都是 `cs_6_5`）与 `sm6_wavesize16` 按内部设备的能力译出并经 PanVK 编成非空的 Mali 二进制；`sm6_wave_ops32`、`sm6_wave_ops16`、`sm6_wave_ops64`、`sm6_quad_ops`、`sm6_quad_ops64` 五份语料同样译出、经能力检查放行并编成非空二进制，每份声明的 `OpCapability` 与 `OpExtension` 按 [reference.md](reference.md) 的清单逐一核对；`sm6_wavesize32` 被翻译入口按波大小要求拒绝 |
| `D12-GSH-COMP` | `d3d12_gfx_shader_compile_test.exe` | 顶点、外壳、域、几何四个阶段的五份 6.0 波操作语料（`sm60_wave_vs`、`sm60_wave_vs_uav`、`sm60_wave_hs`、`sm60_wave_ds`、`sm60_wave_gs`）编出非空的 Mali 二进制；顶点与域着色器带软件变体；几何着色器的主 GS 每次调用转交 1 个字；按几何链不可用的报告造的设备上顶点段仍编出并写一行降级原因 |
| `D12-SM6-CAPS (rules)` | `d3d12_sm_rules_test.exe` | 子组阶段的表值架构 10 是 `0x3f`、12 与 13 是 `0x30`；去掉四个图形阶段时判定不变 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1004 的 `WaveOps` 为真、波宽下限与上限都是 16、总通道数按核数乘 16；没有核掩码时总通道数为 16 并写一行原因 |

末行分别是 `d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`RESULT PASS`、`d3d12_sm_rules_test: PASS (0 checks failed)`、`d3d12_caps_test: PASS (0 checks failed)`。

## 探针

`d3d12probe.exe -sm6` 与本模块有关的六项（写法与判定见[探针：12_x](../../testing/probe-12x/README.md)）：

- `sm6_wave_match`（档位 6.5）：每个线程的值取线程下标的最低位，核对 128 位的分组掩码，每个线程四个双字。期望按设备报告的 `WaveLaneCountMin` 求得。
- `sm6_wave_multiprefix`（档位 6.5）：在同一分组内对线程下标求前缀和，不含自己。期望同样按 `WaveLaneCountMin` 求得。
- `sm6_wavesize16`（档位 6.6）：`[WaveSize(16)]` 的波宽与波内下标。开发板上最高档 6.8、波宽区间 16..16，这一项运行并判定；电脑上的 WARP 报告 6.8、波宽区间 4..4，这一项输出 `SKIP reason=wave_size need=16 lanes=4..4`。

- `sm60_wave_vs`、`sm60_wave_ds`、`sm60_wave_gs`（档位 6.0，另要 `WaveOps`）：顶点、域、几何着色器里的 `WaveActiveCountBits`、`WavePrefixCountBits`、`WaveReadLaneFirst`、`WaveActiveSum`，位置、varying 与 UAV 三处一致，按波分组的关系成立；判据不含固定数值。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`：首行 `highest=6_8`、`wave_ops=1`、`lanes=16..16`。
2. `sm6_wave_match`、`sm6_wave_multiprefix`、`sm6_wavesize16`、`sm60_wave_vs`、`sm60_wave_ds`、`sm60_wave_gs` 六项 `PASS`。
3. 驱动日志里没有 `uses subgroup operations whose result depends on the lane layout` 一行：几何开关缺省打开，顶点与域着色器的波操作改在计算上执行。
4. 驱动日志里没有 `wave size failed` 一行：波大小核对按 16 放行 `[WaveSize(16)]`，着色器声明其它固定波宽时到达翻译入口即被拒绝。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查见上一节。 |
