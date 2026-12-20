# 测试

编译期核对、单测、探针与电脑上的运行。

## 编译期核对

`Adapter.cpp` 的 `static_assert` 把 `UmdPolicy.h` 的 `CAPS_SHADER_TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 与 WDK 的 `D3D11DDICAPS_SHADER_TYPED_UAV_LOAD_ADDITIONAL_FORMATS` 绑定；`UavFormatCaps.h` 的两位由 `Device.cpp` 的另外两个 `static_assert` 与 `d3d10umddi.h` 的 `D3D11_1DDI_FORMAT_SUPPORT_UAV_WRITES`、`D3DWDDM2_0DDI_FORMAT_SUPPORT_UAV_READS` 绑定。位值漂移时编不过。

## 单测

- `d3d10umd_uav_format_caps`（`UavFormatCaps_test.cpp`，`panfrost` 套件）：39 个读格式逐个核读位，15 个成组格式另按清单逐个核一遍；读写位组合三档（两位都不报、只报写位、写位加读位）；0～115 的格式号逐个扫描，写集合 40 个、读集合 39 个；九个管线等级枚举值与枚举外的值；读集合与 `pan_pipe_format_v10` 的 `PAN_BIND_STORAGE_IMAGE` 位逐格式一致。
- `d3d10umd_shader`（`ShaderTGSI_test.c`）：五种返回类型在写入、有类型读、原子三种用法下的格式逐项核（读：`FLOAT`、`UNORM`、`SNORM` 是 `NONE`，`UINT`、`SINT` 是 `R32G32B32A32_UINT`、`R32G32B32A32_SINT`）；`uav_trw_r32s` 的读格式是 `R32G32B32A32_SINT`、`nir_opt_shrink_stores` 后写入 4 个分量（同槽先读后写不再被截成一个分量）。
- `d3d10umd_shader_sm5`：`ps_uav_read`、`vs_uav_read`、`gs_uav_read` 的读格式是 `NONE`；`ps_uav_write`、`cs_rwtexture` 的写入格式是 `NONE`、分量数 4；`FLOAT` UAV 上的原子返回错误。
- `UmdPolicy_test` 第 32 节：类型 129 的回答按 `D3D11CapsAnswer` 的参数 `fl11_caps`（最终最高档不低于 11_0）核对，为真时是 `0x32`（计算位 `0x2`、模板参考值位 `0x10`、附加格式位 `0x20`），为假时是 0。

mesa 单测（`mesa\build.ps1 -Arch x64 -Test`）：120 条，`Ok: 119  Fail: 0  Skipped: 1`；比基线的 119 条多 1 条，多出的是 `pan_viewport_array`。着色器单测档（`d3d10umd_shader`、`d3d10umd_shader_sm5`）都是 OK。

## 探针

全部离屏运行，不建窗口。

| 子测试 | 负载 | 判据 |
|---|---|---|
| `opt_tuav_set` | 15 个成组格式各一张 8×8 纹理，计算着色器用 `RWTexture2D` 读每个纹素，按格式写 `float4` 或 `uint4` 结构化缓冲 | 与被测格式的 CPU 期望值、与 WARP 参照都逐位相同；`TypedUAVLoadAdditionalFormats` 两侧都为 1 才运行 |
| `opt_tuav_opt` | 其余 25 个写格式逐个查 `D3D11_FORMAT_SUPPORT2`，两边都有 `UAV_TYPED_LOAD` 位的做同样的读回比对 | 逐位相同；两边的位表打印，被测侧报告了位而比对不同判失败 |

- 负载与比对口径的完整写法见[功能等级探针](../../validation/probe-fl/README.md)（`D11-VAL-PFL`）。
- 被测侧 `TypedUAVLoadAdditionalFormats` 为 0 时 `opt_tuav_set` 记 SKIP，细节写字段名与取值；`opt_tuav_opt` 仍打印两边的位表，只在两边都有 `UAV_TYPED_LOAD` 位时做读回比对。

## 电脑上的运行

设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`，用 x64 DLL 运行 `-swdll <DLL> -opt -fl 11_1`，看三处：

- `opt_caps` 的 `D3D11_OPTIONS2.TypedUAVLoadAdditionalFormats`：接口 11.1 上为 0，因为运行时不读这一位；接口 2.0 起为 1，要看到 1 用 `RK_UMD_DDI=20` 再运行。
- 驱动日志的 `GetCaps: D3D11.1 caps type=129` 行 `w0=0x32`，行样见[接口](reference.md)。
- `CheckFormatSupport` 的 `caps=` 行在 39 个格式上带 `0x20000`，行样见[格式能力位](../../uav/format-caps/README.md)的"日志"一节。

dwm 着色器重放（`d3d10umd_shader_test.exe` 加 59 个板上取的 `.dxbc`）：59 行 `RESULT` 的 `bin_hash` 与基线相同。dwm 的着色器不用 UAV，这一项证明翻译改动没有波及它们。

## 开发板切片

`D11-OPT-TUAV:uav`（同目录 `board-checks.psd1`）在开发板上运行 `fl11probe -uav`（设 `RK_UMD_FL11=1`）：UAV 组没有 FAIL，`uav_typed` 判 PASS；它的九个变体里含 `R8G8B8A8_UINT` 的先读后写，四个分量都要写回。
