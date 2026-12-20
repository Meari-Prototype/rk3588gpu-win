# SM 6.6～6.8 其它的测试

本文件写计算着色器导数、打包与解包、辅助线程判断、扩展比较采样与绘制起点的单测、探针各项与上板核对项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | 计算导数：一维四元组译出 `SPV_KHR_compute_shader_derivatives`、线性组能力与执行方式，没有 NV 扩展；二维四元组译出四元组能力与执行方式，工作组仍是 8x8x1；四元组能力置假时改成线性执行方式与 16x4x1 的工作组；线性能力置假时两个扩展都不发，求导退回 `GroupNonUniformQuad` 的四元组读；线程组 3x1x1 的求导不发扩展与执行方式（按假导数处理）。绘制起点：`sm68_start_vs` 译出 `BaseVertex`、`BaseInstance` 内建与 `DrawParameters` 能力。既有的计算语料在能力开关两侧的 SPIR-V 逐字相同 |
| `D12-DXIL-CONT` | `d3d12_dxil_program_test.exe` | 程序头的着色器模型：6.0～6.9 放行，5.1、6.10 与低 16 位带着高字节（`0x0160`）的取值拒绝，原因串含 `is outside 6.0 to 6.9` |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe` | 真后端（假 kmod 设备）上按内部设备的着色器能力译出并编成非空的 Mali 二进制：`sm66_deriv_1d`、`sm66_deriv_2d`、`sm66_pack`、`sm66_helper_cs`、`sm68_cmp`、`sm68_cmp_array`、`sm68_cmp_cube`、`sm68_cmp_offset`、`sm68_cmp_sampler_bias` 九项经计算测试，`sm68_start_vs` 经图形测试；`sm68_cmp_clamp` 不进真后端用例，翻译后能力检查按 `MinLod` 拒绝并写原因；SPIR-V 能力检查不报其它缺项 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1012 的列表是 5.1 与 6.0～6.9 十一项，逐项与[参考](reference.md)的列表相同；1091 的两项：最高档 6.8 且 1079 高级纹理操作回答真时 `ExtendedCommandInfoSupported=TRUE`、`SampleCmpGradientAndBiasSupported=TRUE`，把 1077 的可转换格式置假时后者为假并写一行原因，低于 6.8 时两项为假并写一行原因；回答行原文按开发板实测的 `DataSize=8` 输入 |
| `D12-SM6-CAPS (rules)` | `d3d12_sm_rules_test.exe` | 架构 10、12、13 的表值都判到 6.9、没有条件名；去掉 `shader_draw_parameters` 时停在 6.7 且条件名是 `shaderDrawParameters`；四元组导数与多重采样存储图像不参与判定；列表容量 16 时返回十一项，容量 7 时只写前七项、个数仍为 11 |
| PanVK LOD 查询 | `panvk_nir_lod_query_test.exe` | `OpImageQueryLod` 分量 0 的算式：采样器描述符按 v10 打包，算式经 NIR 常量折叠后与期望比较。开发板实测输入（7 级纹理，NEAREST，min LOD 0，max LOD `D3D12_FLOAT32_MAX`）`λ'` 为 2、-1、8 时得 2、0、6；LINEAR 下 2.5 得 2.5、8 得 6；NEAREST 下 2.5 得 2、2.75 得 3；None 得 0；采样器 min/max LOD 1.5/4 下 0 得 1.5、5 得 4，3 级纹理得 2；`VK_LOD_CLAMP_NONE` 下 16 级纹理 12 得 12（13 位定点回绕时会钳到 0）；单级纹理得 0；纹理描述符按 v10 打包视图最小 LOD 2.5：7 级、`λ'` 为 1 时 LINEAR 得 2.5、NEAREST 得 2（`nearest(2.5)`），`λ'` 为 4.25 时 LINEAR 得 4.25。描述符降级读描述符的部分依赖设备，由探针 `sm66_calc_lod` 在开发板上核对 |

运行方式：在 x64 档构建并运行这几个单测，末行分别为 `d3d12_shader_dxil_test: PASS (0 checks failed)`、`d3d12_dxil_program_test: PASS (0 checks failed)`、`RESULT PASS`、`d3d12_caps_test: PASS (0 checks failed)`、`d3d12_sm_rules_test: PASS (0 checks failed)`、`RESULT pass (0 failure(s))`。

## 探针 `-sm6`

`d3d12probe.exe -sm6` 的首行、各项的判定与 WARP 上的结果见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。与本模块有关的八项：

| 子测试 | 档位 | 输入 | 期望 |
|---|---|---|---|
| `sm66_deriv_1d` | 6.6 | `[numthreads(64,1,1)]`，`f = (float)(gi*gi)`，写 `ddx_fine`、`ddy_fine`、`ddx_coarse`、`ddy_coarse` | 通道 0～3 为 `1 4 1 4`、`1 8 1 4`、`5 4 1 4`、`5 8 1 4`；通道 60～63 为 `121 244 121 244`、`121 248 121 244`、`125 244 121 244`、`125 248 121 244`；四列之和 `4032 8064 3904 7936` |
| `sm66_deriv_2d` | 6.6 | `[numthreads(8,8,1)]`，`f = x*y + x*x` | `(0,0)` 为 `1 0 1 0`，`(1,1)` 为 `2 1 1 0`，`(2,1)` 为 `6 2 5 2`，`(3,3)` 为 `8 3 7 2`，`(7,7)` 为 `20 7 19 6`；四列之和 `672 224 640 192` |
| `sm66_calc_lod` | 6.6 | 64x64、7 级 `R32_FLOAT`，点采样，`uv = (xy + 0.5) * S / 64`；写 `CalculateLevelOfDetailUnclamped`、`CalculateLevelOfDetail` 与隐式 LOD 的 `Sample`；前三轮采样器 `MipLODBias = 0`，后三轮 `MipLODBias = 1`，`S` 都依次取 4、0.5、256 | 前三轮 `2 2 2`、`-1 0 0`、`8 6 6`；后三轮 `3 3 3`、`0 0 0`、`9 6 6`（本机 WARP 的读数：两个查询与隐式 LOD 都含偏置）；LOD 两项容差 1/256，`Sample` 精确 |
| `sm66_pack` | 6.6 | 单线程，六个打包与解包函数 | `pack_u8(0x112,0x34,0x56,0x178)=0x78563412`；`pack_s8(-1,2,-128,127)=0x7f8002ff`；`pack_clamp_u8(-200,-1,100,300)=0xff640000`；`pack_clamp_s8(同上)=0x7f64ff80`；`unpack_u8u32(0x7f64ff80)=(0x80,0xff,0x64,0x7f)`；`unpack_s8s32(同上)=(0xffffff80,0xffffffff,0x64,0x7f)` |
| `sm66_helper_cs` | 6.6 | `[numthreads(64,1,1)]`，写 `IsHelperLane() ? 1 : 0` | 64 个 0 |
| `sm68_cmp` | 6.8 | 64x64、七级 `R32_FLOAT` 比较采样（`COMPARISON_MIN_MAG_MIP_POINT`、`LESS`），`SampleCmpGrad` 与 `SampleCmpBias` 的四个取值 | 每个线程为 `1 0 1 0`（依次 `cmp_grad_4`、`cmp_grad_1`、`cmp_bias_2`、`cmp_bias_0`） |
| `sm68_cmp_sampler_bias` | 6.8；`SampleCmpGradientAndBiasSupported` 为假时 `SKIP reason=cap` | 同一张 64x64、七级 `R32_FLOAT` 纹理（第 i 级 `(i+1)*0.1`），比较采样器 `MipLODBias = 1`、`LESS`、参考值 0.15；另一个点采样器同样 `MipLODBias = 1`；写 `SampleCmpGrad`（梯度 1/64）、`SampleGrad`（同一梯度）与 `SampleCmpLevel`（LOD 0）三项 | `1`、`0x3e4ccccd`、`1`；不含偏置时是 `0`、`0x3dcccccd`、`0`，`FAIL` 行写出三项读数 |
| `sm68_start_vertex` | 6.8 | 4x4、`R32G32B32A32_UINT` 目标，点列表画一个满屏三角形，顶点段读 `SV_StartVertexLocation` 与 `SV_StartInstanceLocation` | 逐像素核对顶点段写出的值；画进离屏目标，不建交换链、不呈现 |

- 隐式 LOD 一列（`sm66_calc_lod` 的第三列）在 WARP 上通过说明着色器与期望正确；在开发板上它核对[设计](design.md)的 [推断]。
- 期望值都在程序里按同一输入用 C 求得，不手写结果；粗导数的四列之和用于开发板判读取行（列）的方式。
- 电脑上的 WARP 上一轮运行 `RESULT pass=30 fail=0 exit=0`，除 `sm6_wavesize16` 因波宽区间 4..4 打 `SKIP reason=wave_size`、两项 6.9 因最高档位 6_8 打 `SKIP reason=shader_model` 外全部 `PASS`，本模块的八项全 `PASS`（含 `sm68_cmp_sampler_bias`）。
- `sm66_calc_lod` 的 WARP 读数（`d3d12probe.exe -sm6 -warp`，供开发板对照）：

  ```
  D12P-SM6 a1 test=sm66_calc_lod round=0 S=4 bias=0 got=2,2,2 want=2,2,2
  D12P-SM6 a1 test=sm66_calc_lod round=1 S=0.5 bias=0 got=-1,0,0 want=-1,0,0
  D12P-SM6 a1 test=sm66_calc_lod round=2 S=256 bias=0 got=8,6,6 want=8,6,6
  D12P-SM6 a1 test=sm66_calc_lod round=3 S=4 bias=1 got=3,3,3 want=3,3,3
  D12P-SM6 a1 test=sm66_calc_lod round=4 S=0.5 bias=1 got=0,0,0 want=0,0,0
  D12P-SM6 a1 test=sm66_calc_lod round=5 S=256 bias=1 got=9,6,6 want=9,6,6
  ```

## 开发板上的检查

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

全部离屏，没有可见画面。开发板上核对下列各项，验证记录见验证记录表。

1. 运行 `d3d12probe.exe -sm6`：首行 `highest=6_8`；`sm66_deriv_1d`、`sm66_deriv_2d`、`sm66_calc_lod`、`sm66_pack`、`sm66_helper_cs`、`sm6_int64_atomic`、`sm6_wavesize16` 为 `PASS`；`sm68_start_vertex` 为 `PASS`；`sm68_cmp` 与 `sm68_cmp_sampler_bias` 为 `PASS`；末行 `fail=0`。
2. `sm66_calc_lod` 的 `S=256 bias=0` 一轮为 `got=8,6,6`：第二列是 LOD 查询按纹理级数钳位后的值（见[设计](design.md)"LOD 查询的钳位值"），为 8 时说明钳位没有生效。隐式 LOD 一列与期望不符时，[设计](design.md)里关于隐式 LOD 的推断不成立，纹理指令要改写成显式梯度，验证记录里写出各轮的实测值。
3. `sm66_calc_lod` 后三轮（`bias=1`）为 `3,3,3`、`0,0,0`、`9,6,6`，与 WARP 相同：LOD 查询的 `TEX_GRADIENT` 加采样器偏置。`sm68_cmp_sampler_bias` 为 `PASS`，明细行 `got=0x3f800000,0x3e4ccccd,0x3f800000`，即三项依次为 `1`、`0x3e4ccccd`、`1`：两项梯度采样（`SampleCmpGrad`、`SampleGrad`）与显式 LOD 的 `SampleCmpLevel` 都只加一次采样器偏置。编译器的做法见 [Mali 编译器的设计](../../../umd-common/shader-compiler/compiler/design.md)的"梯度采样的采样器偏置"。两项梯度采样读数为 `0`、`0x3dcccccd`（不含偏置）时按 [troubleshooting.md](troubleshooting.md) 处理；`SampleGrad` 读数为 `0x3e99999a`（第 2 级的值 0.3）时，说明偏置加了两次，验证记录里写出三项读数。
4. 驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 有 `Type=1091 DataSize=8 answer=ExtendedCommandInfoSupported=TRUE SampleCmpGradientAndBiasSupported=TRUE` 一行，没有 1091 的原因行，各仅出现一次。
5. 1012 的回答行为 `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8 count=10`，没有 `capped_by` 一段。
6. 建成的计算管线状态里，`sm66_deriv_2d` 一项在驱动日志中没有 `shader compile rejected` 与 `OpCapability` 一类缺项行。

## 验证记录

开发板上的结论记入下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | 30.0.1127.640 | ARM64 与 x64 各一次，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`，两个适配器。第 1 条：`highest=6_8`；所列各项 `PASS`，`sm68_cmp` `SKIP reason=cap field=SampleCmpGradientAndBiasSupported value=0`；末行 `RESULT pass=32 fail=0 exit=0`。第 2 条：`sm66_calc_lod` round 2 `got=8,6,6`，钳位生效。第 3 条：后三轮 `3,3,3`、`0,0,0`、`9,6,6`，与 WARP 相同，硬件 LOD 含采样器偏置。第 4 条：`Type=1091 DataSize=8 answer=ExtendedCommandInfoSupported=TRUE SampleCmpGradientAndBiasSupported=FALSE` 一行与原因一行。第 5 条与本表不符：回答行是 `models=5_1,...,6_8 count=10 capped_by=longVector`（着色器模型 6.9 的长向量未实现，回答封顶在 6.8）。第 6 条：没有 `shader compile rejected` 行。除第 5 条的写法外通过 |
