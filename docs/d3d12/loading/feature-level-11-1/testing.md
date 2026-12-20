# 功能等级的测试

本文件写单测清单、探针 `-fl` 的子测试与判据、开发板判据与验证记录。检查表与判定次序见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；下面各 exe 的末行与"末行"一列相同 |
| ARM64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；改动的文件 0 警告；`rk3588gpu_umd12.dll` 的导出与改动前相同 |
| 探针 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>`，同一命令把 `-Arch` 换成 `arm64` | 两次退出码 0，`d3d12probe.exe` 0 警告 |

## 单测清单

| exe | 覆盖什么 | 末行 |
|---|---|---|
| `d3d12_fl_rules_test` | 14 项在各自档位与次序上的判定；每档只记第一条不满足项；低档不满足时更高档为跳过；最高档只落在 `1_0_CORE`、`11_0`、`11_1`、`12_0`；最终等级的开关上限、只计算上限、未认出的取值；绑定层级 3 的等级前提；开发板实测的一组回答（1082 的无输出采样数 `0x1`、逻辑运算格式 0/11、类型化 UAV 读格式 18/18、1006 的平铺资源层级 0）与它把要判定的四项改成满足值（逻辑运算 11/11、强制采样数路径、1082 的 `0x1d`、1006 的平铺资源层级 2）的一组；全组合 | `d3d12_fl_rules_test: PASS (0 checks failed)` |
| `d3d12_fsc_rules_test` | 五条判定的全组合（取值、`SampleDesc.Count`、颜色目标个数、深度模板、片元写覆盖）；取值不在五个合法值时按 0；无附件采样数 `max(取值, Count)` 与 0、1 按 1；加宽的条件；两种未定义组合的说明原文；架构 10 的无附件上限 `0x1d` 与其它架构的 0；开发板实测的十二份 `fl_pso_*` 入参原样输入 | `d3d12_fsc_rules_test: PASS (0 checks failed)` |
| `d3d12_caps_test` | 适配器快照按开发板实测的 GPU 号 `0xa8670005` 与核掩码 `0x50005` 填；1007 与 1074 回答最终等级；只计算开关与 `generic` 的两支；开关取五个认出值与非法值；四行判定行的内容与次序（每档第一条不满足项、跳过的档、最终行）；1006 的 `OutputMergerLogicOp` 按架构；1082 的无输出采样数按架构（架构 10 为 `0x1d`，其它为 0 并写原因）与 11_1 的判定；判定输入与回答值逐项相等 | `d3d12_caps_test: PASS (0 checks failed)` |
| `d3d12_walk_test` | 按开发板上运行时的查询序列走一遍分派与回答：1074、1006、1077～1081、1013、1087、1088、1004、1012、1005、1062、1067、1002、1003、1059、1082 的 `DataSize` 与入参按原样输入，逐类的返回值与摘要与回答表一致；1074 与 1007 的回答是最终等级 | `d3d12_walk_test: PASS (0 checks failed)` |
| `d3d12_format_support_test` | 逻辑运算位只在"设备的逻辑运算能力为真、输出类型是纯 UINT、已有渲染目标位"时置；带符号整数格式不置；0 到 132 号逐格式只有这一位不同；逻辑运算不可用时一个格式也不置 | `d3d12_format_support_test: PASS (0 checks failed)` |
| `d3d12_pipeline_gfx_test` | 建管线状态时计划进管线对象（`forced`、`widen`、无附件采样数）；无附件管线按架构上限收采样数、上限为 0 时退回格式能力；取值大于 1 配多重采样目标按 0 并写说明；加宽位进缓存键与编译状态；管线信息的光栅化采样数与交给编译的采样数相同：开发板实测的无附件管线（`ForcedSampleCount` 取 4、8、16，`SampleDesc.Count=1`，`SampleMask=0xffffffff`）为取值、`sample_count` 仍为 1，取值 0 配 `SampleDesc.Count=4` 的无附件管线为 4，取值 4 配单采样渲染目标为 1 | `d3d12_pipeline_gfx_test: PASS (0 checks failed)` |
| `d3d12_rasterizer_vk_test` | 五个取值原样交出；表外取值按 0 并记 `note`；五个取值下输出结构逐字段不变 | `d3d12_rasterizer_vk_test: PASS (0 checks failed)` |
| `d3d12_cmd_pass_test`、`d3d12_cmd_draw_test` | 通道未绘制时改值、相同不重复下发、不同则结束并重开、显式通道不切分并写原因、无附件通道不切分、取值归 0；绘制前把计划交给通道；全 0 命令流的通道次序与改动前相同 | `d3d12_cmd_pass_test: PASS (0 checks failed)`、`d3d12_cmd_draw_test: PASS (0 checks failed)` |
| `d3d12_device_test` | 建设备后五项核对：两侧相同不写、逐项不一致各写一行、取不到设备能力写一行；等级不因核对改变 | `d3d12_device_test: PASS (0 checks failed)` |
| `d3d12_panvk_api_test_c`、`d3d12_panvk_api_test_cpp` | 头文件单独包含；强制采样数入口的声明与四个纯函数的取值（0 与 1 的归一、位置表、`multisample_enable`、`sample_mask`） | `RESULT PASS` |
| `d3d12_panvk_device_test`、`d3d12_shader_compile_test` | 内部设备的强制采样数路径；编译状态里的取值交给 PanVK；设图形状态时交给 PanVK 的 `rasterizationSamples` 取管线信息的光栅化采样数（同一组开发板实测入参，读回 4、8、16、4、1） | `RESULT PASS` |

- 真实输入：判定与计划的单测除边界值外，另按开发板实测的 GPU 号、1006 与 1082 的回答、十二份 `fl_pso_*` 的入参原样输入一组。尚无实测的枚举按头文件把"未定""未指定"取值各输入一遍，例如 `ForcedSampleCount` 取 2、3、17、`0xFFFFFFFF`，等级取 0、3 到 9、15。
- 纯函数头不读环境变量、不调 PanVK、不建设备；两份单测直接包含头文件，因此可以在电脑上单独编译。

## 探针 `-fl`

`d3d12probe.exe -fl` 对每个目标适配器建一台 11_0 设备（建不成时改核心级），查询等级、逐项能力与两组格式能力，建十三份管线状态（不绘制），再另建一台设备（11_1 优先，建不成改 11_0）做十六项离屏绘制。全部离屏，不开窗口，不调用 `Present`。

| 阶段 | 子测试 | 判据 |
|---|---|---|
| 设备与查询 | `fl_device`、`fl_levels`、`fl_options` | `fl_levels` 打印 `D12P-FL max=0x<值>`；`fl_options` 打印 `OutputMergerLogicOp`、`ResourceBindingTier`、`TiledResourcesTier`、`TypedUAVLoadAdditionalFormats`、`ROVsSupported`、`ConservativeRasterizationTier`、`PSSpecifiedStencilRefSupported` 与 `OPTIONS19.SupportedSampleCountsWithNoOutputs` |
| 格式能力 | `fl_fmt_logicop`、`fl_fmt_uavload` | 11 种 UINT 格式逐个打印 `OUTPUT_MERGER_LOGIC_OP` 位，18 种格式逐个打印 `UAV_TYPED_LOAD` 位，各有一行 `count=<有位的个数>/<总数> query_errors=<个数>` |
| 建管线状态 | `fl_pso_logicop`、`fl_pso_fsc_1`、`_4`、`_8`、`_16`、`fl_pso_fsc_1_msaa4`、`fl_pso_uavonly_1`、`_4`、`_8`、`_16`、`fl_pso_noout_4`、`_8`、`_16` | 逐个打印 `stage=pso hr=… object=<present\|null> removed=…`。给了 `D12P_FL_EXPECT` 且期望等级不低于 11_1 时，或不给 `D12P_FL_EXPECT` 而在 WARP 上运行时，按 `hr == S_OK`、对象非空且设备未移除判；其余情况只记录 |
| 绘制 | `fl_logicop`、`tir_cov_4`、`_8`、`_16`、`fsc1_msaa`、`uavonly_fsc_0`、`_1`、`_4`、`_8`、`_16`、`noout_samples_4`、`_8`、`_16`、`fsc_sampleinfo_4`、`_8`、`_16` | 与被测设备同一适配器上另建的 WARP 参照设备逐像素比对，打印 `side=warp` 与 `side=driver` 两行与判定行 |

- 记录模式：`fl_options` 与两组格式能力一律只记录，打 `SKIP reason=record_only`。`fl_levels` 只在给了 `D12P_FL_EXPECT` 时按期望等级判，否则只记录。建管线状态的判法见上表。给 `D12P_FL_EXPECT=0x<b100>` 时按该等级判等级查询与建管线状态的结果。
- 绘制组不跟随记录模式，开发板上不设开关也逐项判定。
- 十三份管线状态不按设备等级跳过，照建照判。绘制设备只建成 11_0 时，需要 11_1 的四项绘制打 `SKIP` 并写字段与取值：`tir_cov_16`、`fsc1_msaa`、`uavonly_fsc_16`、`fsc_sampleinfo_16`。
- 无输出渲染的三项按 1082 的掩码判：探针读 `D3D12_FEATURE_D3D12_OPTIONS19` 的 `SupportedSampleCountsWithNoOutputs`，掩码不含该采样数时打 `SKIP` 并写 `SampleDesc.Count`、位号与掩码。位号按 `log2(采样数)` 计算（1 是 0 号位，4 是 2 号位，16 是 4 号位）。
- `fsc_sampleinfo_<N>`：无附件、`ForcedSampleCount=N`、`SampleDesc.Count=1`，像素着色器写出 `GetRenderTargetSampleCount()` 与 `GetRenderTargetSamplePosition(1)`；期望与 WARP 相同，采样数为 1、1 号采样位置为 (0, 0)。
- WARP 上全部子测试执行：`-fl -warp` 的末行是 `RESULT pass=<个数> fail=0 exit=0`，参与判定的是十三份管线状态与十六项绘制；`max=0xc100`，两组格式是 11/11 与 18/18，十三份管线状态都是 `S_OK`，无输出采样掩码是 `0x1f`。
- 绘制组全部离屏：渲染目标与 UAV 都是进程自建的 16×16 纹理，不建交换链，不画到屏幕。

## 开发板上的检查

设 `RK_D3D12=1`，两个架构各运行一次 `d3d12probe.exe -fl`。`-fl` 不开窗口、不画到屏幕，直接运行。

| 看什么 | 输出或日志 | 判据 |
|---|---|---|
| 等级 | `D12P-FL max=0x…` | 不设等级开关时 `0xb000`；`RK_D3D12_LEVEL=11_0` 时 `0xb000`；`=core` 时 `0x1000`；`=12_0` 时仍是 `0xb000`（不被认出，按不设处理） |
| 判定行 | 驱动日志 | 四行：`fl check: 11_0 pass`、`fl check: 11_1 pass`、`fl check: 12_0 unmet item=tiled_tier2 field=tiled_tier need=2 have=1`、`fl level: items=11_1 switch=unset compute_only=0 answer=11_0` |
| 1006 | 驱动日志 `pfnGetCaps: Type=1006 DataSize=124 answer=`；探针 `fl_options` 的 `feature=OPTIONS` 一行 | 摘要含 `ResourceBindingTier=2` 与 `OutputMergerLogicOp=TRUE`，另有 `OutputMergerLogicOp=TRUE` 的说明行一行；`fl_options` 打印 `OutputMergerLogicOp=1`、`ResourceBindingTier=2`、`PSSpecifiedStencilRefSupported=1` |
| 1082 | `pfnGetCaps: Type=1082 DataSize=16 answer=` | `samples_no_out=29`（掩码 `0x1d`），没有 `does not pass` 行，也没有 `SupportedSampleCountsWithNoOutputs=0` 行 |
| 格式能力 | `fl_fmt_logicop`、`fl_fmt_uavload` 的汇总行 | `count=11/11` 与 `count=18/18`，`query_errors=0` |
| 管线状态 | `fl_pso_*` 的 `stage=pso` 行 | 十三份都是 `hr=0x00000000 object=present removed=0x00000000` |
| 绘制 | `TEST <名> PASS` 行 | `fl_logicop`、`tir_cov_4`、`_8`、`_16`、`fsc1_msaa`、`uavonly_fsc_0`、`_1`、`_4`、`_8`、`_16`、`noout_samples_4`、`_8`、`_16`、`fsc_sampleinfo_4`、`_8`、`_16` 全部 `PASS`，逐像素与 WARP 参照相同 |
| 取值到达发射处 | 驱动日志 | 有颜色目标且取值 4、8、16 时各有一行 `panvk: framebuffer ForcedSampleCount=<值> descriptor=<值> fb_samples=1`；大于 1 时另有 `panvk: ForcedSampleCount>1 with a render target: fragment coverage widened to all samples` |
| 建设备后的核对 | 驱动日志 | 没有 `fl check: device caps differ from the adapter verdict` 行；建设备 `hr=0` |
| 11_1 多查的类型 | 两份 `-device` 的 `pfnGetCaps` 序列 | 不设开关与 `RK_D3D12_LEVEL=11_0` 各运行一次，对照 `Type` 与 `DataSize` 的序列，记下 11_1 多查的类型 |
| 回归 | `-pso`、`-gfx`、`-draw`、`-tex` 的末行 | 与上一包相同 |

- 判读次序：`max` 不是 `0xb000` 时先看四行判定行的第一条不满足项；建设备回 `0x887a0020` 时先看 1082 的回答与自检行。
- 渲染目标内容丢失时先看切分时的存储与加载方式，日志有 `rendering pass split on ForcedSampleCount <旧值> -> <新值>` 一行；`fsc1_msaa` 不符时先看取值 1 是否只在单采样目标上归 0，再看 `sample_mask`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 电脑（x64 单测） | 无附件管线的光栅化采样数：`d3d12_pipeline_gfx_test` 中 `uavonly_fsc_4/8/16` 的管线信息与编译收到的采样数为 4、8、16；`d3d12_panvk_device_test` 设状态后读回的 `rasterization_samples` 为 4、8、16，`noout_samples_4` 为 4，取值 4 配单采样渲染目标为 1；三个单测末行 `d3d12_pipeline_gfx_test: PASS (0 checks failed)`、`RESULT PASS`、`d3d12_fsc_rules_test: PASS (0 checks failed)` |
