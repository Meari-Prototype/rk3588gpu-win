# 着色器模型 6.9 的测试

本文件写 6.9 判定、1012 与 1004 的回答、DXIL 程序头、语料的翻译与编译，以及探针 `-sm6` 两项的单测与上板核对项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-SM6-CAPS (rules)` | `d3d12_sm_rules_test.exe` | 架构 10、12、13 的表值长向量为真、上限 1024，判 6.9 且没有条件名；表值把 `long_vector` 置假、上限置 4 时停回 6.8 并写出条件名 `longVector`；`max_vector_components` 取 1023、`maintenance9`、`shader_int64` 与 `storageBuffer16BitAccess` 各缺一次时停回 6.8 并写出对条件名；列表在最高 6.9、容量 16 时返回十一项，前十项与最高 6.8 时相同，第十一项是 `0x00060095`；容量 10 时只写十项、第十一格保持调用前的值；截断输入 `(6.9, 110)` 返回 6.8 且 `capped` 为 1，`(6.9, 118)`、`(6.9, 119)` 原样返回，`(6.8, 110)` 与 `(6.5, 110)` 原样返回；`RK_D3D12_SM_MAX` 的取值表含 `6_9`，截到 6.2 之后列表连续 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 缺省输入（架构 10 的表值）判到 6.9：1012 回答十一项，回答行不带 `capped_by=`，没有"停在某一档"的原因行；只把构建号换成 110 时回答十项（到 6.8），回答行含 `capped_by=DDI build 0118`，截断原因行调两次只写一行；构建号 118 时十一项。`RK_D3D12_SM_MAX=6_8` 时回答十项，`capped_by=RK_D3D12_SM_MAX`。1004 在最高档 6.9 且 `Native16BitOps` 被强制置假时写一行自检原因，含 `Native16BitOps` |
| `D12-DXIL-CONT` | `d3d12_dxil_program_test.c` 的目标 | `sm69_isspecial_f16` 的程序头放行，`model_major = 6`、`model_minor = 9`、`dxil_version = 0x109`；同一份程序的低 16 位改成 `0x006a`（6.10）时拒绝，原因含 `6.9` |
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | `sm69_isspecial_f16` 在设备打开原生 16 位时翻译成功，SPIR-V 有 `OpCapability Float16`、`OpIsNan` 与 `OpIsInf` 的操作数是 16 位浮点，没有 5425；`sm69_vec4_native` 翻译成功、没有 5425；`sm69_long_vector8` 翻译成功，SPIR-V 有 `OpCapability` 5425 与 `OpExtension "SPV_EXT_long_vector"` |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe` | 真后端（假 kmod 设备）上三份 6.9 语料都编成非空的 Mali 二进制，工作组 16×1×1；`sm69_long_vector8` 调两次都编出。另建一台不启用长向量的内部设备（测试里把物理设备对扩展与 `longVector` 的报告改为不报告）：着色器能力为假与 4，`sm69_long_vector8` 返回 `VK_ERROR_FEATURE_NOT_PRESENT`、不交出对象，调两次都拒绝，原因行按能力编号去重、只写一次 |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | PanVK 报告 `VK_EXT_shader_long_vector`、`longVector` 与 `maxVectorComponents = 1024`，内部设备启用扩展与 `longVector`；着色器能力入口带回 `maintenance9` 真、`long_vector` 真、`max_vector_components` 1024，判定输入判到 6.9 且没有条件名，与按架构 10 的表值逐字段相等。物理设备不报告长向量时另建一台：设备建成，扩展与 `longVector` 都不启用，其余启用项与第一台相同，着色器能力为假与 4，判定停在 6.8、条件名 `longVector` |
| `D12-LOAD-DEV` | `d3d12_device_test.exe` | 假后端的缺省能力判到 6.9、没有条件名，建成行有 `shader model 6.9 (no condition unmet)`，没有"与适配器回答不同"一行；把 `long_vector` 置假、上限置 4 后判到 6.8、条件名 `longVector`，并写一行 `the shader model on the device is 6.8, the adapter answered 6.9` |

末行分别是 `d3d12_sm_rules_test: PASS (0 checks failed)`、`d3d12_caps_test: PASS (0 checks failed)`、`d3d12_dxil_program_test: PASS (0 checks failed)`、`d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`RESULT PASS`、`d3d12_device_test: PASS (0 checks failed)`。

## 探针 `-sm6`

首行、各项判定与 WARP 上的结果见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。与本模块有关的两项：

| 子测试 | 前提 | 输入 | 期望 |
|---|---|---|---|
| `sm69_isspecial_f16` | 最高着色器模型不低于 6.9，否则 `SKIP reason=shader_model need=6_9 have=<设备的最高档>` | `cs_6_9`，十二个 16 位输入：`0x0000`、`0x8000`、`0x0001`、`0x03ff`、`0x0400`、`0x3c00`、`0xbc00`、`0x7bff`、`0x7c00`、`0xfc00`、`0x7e00`、`0x7c01` | 见下表的四位结果 |
| `sm69_long_vector8` | 同上一行 | `cs_6_9`，两个线程，每线程八个 `float`，`out = in * 2 + 1`，`in[k] = k * 0.5 - 1` | 十六个元素依次为 `0xbf800000` 到 `0x41600000`（-1.0 到 14.0，步长 1.0） |

`sm69_isspecial_f16` 的四位：位 0 `isnan`、位 1 `isinf`、位 2 `isfinite`、位 3 `isnormal`。

| # | 输入 | 含义 | 结果 |
|---|---|---|---|
| 0 | `0x0000` | +0 | `0x4` |
| 1 | `0x8000` | -0 | `0x4` |
| 2 | `0x0001` | 最小非规格化数 | `0x4` |
| 3 | `0x03ff` | 最大非规格化数 | `0x4` |
| 4 | `0x0400` | 最小规格化数 | `0xc` |
| 5 | `0x3c00` | 1.0 | `0xc` |
| 6 | `0xbc00` | -1.0 | `0xc` |
| 7 | `0x7bff` | 最大有限值 65504 | `0xc` |
| 8 | `0x7c00` | +inf | `0x2` |
| 9 | `0xfc00` | -inf | `0x2` |
| 10 | `0x7e00` | 静默 NaN | `0x1` |
| 11 | `0x7c01` | 信号 NaN | `0x1` |

- 第 2、3 行依赖 D3D12 对 FP16 保留非规格化数（见[着色器模型报告](../sm-caps/design.md)的"6.2 一级不检查 denormBehaviorIndependence"）。
- 两项都是计算着色器，读回缓冲比对，不建窗口、不呈现，屏幕上没有画面。
- 电脑上的 WARP 报 `highest=6_8`，两项都是 `SKIP reason=shader_model need=6_9 have=6_8`。
- 现装运行时不识别 6.9 正式版，开发板上的 `highest` 同样是 `6_8`，两项是 `SKIP`。经 Agility SDK 加载的运行时也可能把 6.9 截到 6.8：开发板实测 Agility SDK 1.620.2 仍报 `highest=6_8`、两项 `SKIP`，原因见 [README.md](README.md) 的"已知限制"。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`：改动前已有的各项结果不变；`sm69_isspecial_f16` 与 `sm69_long_vector8` 为 `SKIP reason=shader_model need=6_9 have=6_8`，首行 `highest=6_8`，末行 `fail=0`。现装运行时不识别 6.9 正式版，因此最高档仍为 6.8。
2. 驱动日志有 1012 的回答行 `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8,6_9 count=11`，仅出现一次；没有 `shader model capped at 6.8: longVector is false` 一行。
3. 建设备成功；建成行是 `pfnCreateDevice: shader model 6.9 (no condition unmet)`，没有 `the adapter answered` 一行；1004 没有 `does not pass the D3D12 runtime check` 与 `lacks` 一类的自检行。
4. 运行 `d3d12probe.exe -compute` 与 `d3d12probe.exe -pso`：末行与上一个驱动包相同。
5. 有认 `0x00060095` 的运行时时，把它放进探针目录，运行 `d3d12probe-agility.exe -sm6`：`sm69_long_vector8` 为 `PASS`，十六个元素依次为 `0xbf800000` 到 `0x41600000`；`sm69_isspecial_f16` 为 `PASS`，结果同上面的十二行表。没有这样的运行时时，记录"未运行"与原因。

## 尚未确认的开发板事实

- 1012 首次列出 `0x00060095` 时现装运行时的反应：未确认。依据：静态反汇编表明运行时忽略不认识的正式版、不报错，最高档仍为 6.8（[运行时对能力的查询](../../loading/caps/platform.md)）；电脑上只有假 kmod 设备的单测。若建设备以 `0x887A0020` 失败，现装运行时不接受这份列表。
- 开发板上 PanVK 报告的长向量：未确认。依据是假 kmod 设备上的单测，判读方法见[着色器模型 6.x 的编译缺口的测试](../../../umd-common/shader-compiler/sm6-gaps/testing.md)。

## 验证记录

开发板上的结论记入下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.954 | 系统运行时（两个架构）：`highest=6_8`，`sm69_long_vector8`、`sm69_isspecial_f16` `SKIP reason=shader_model need=6_9 have=6_8`，`RESULT pass=62 fail=0 exit=0`；驱动日志 `shader model 6.9 (no condition unmet)`、1012 列出十一项且不带 `capped_by=`。Agility SDK 1.620.2：运行时协商到 0118 档，仍报 `highest=6_8`，两项 SKIP，原因见 README.md 的"已知限制"。`-compute` 16/0，`-pso` 16/0 |
