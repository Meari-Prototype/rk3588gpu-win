# SM 6.7 的测试

本文件写四元组表决、含辅助线程的波操作、1079 两项与多重采样纹理 UAV 的单测、探针各项与上板核对项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | 四元组表决：两项能力为真时 `cs_6_7` 的 `QuadAny`、`QuadAll` 译出 `SPV_KHR_quad_control` 与两个 `OpGroupNonUniformQuad*KHR`；两项置假时没有这个扩展，`QuadAny` 走辅助函数。含辅助线程的波操作：`ps_6_7` 在两项为真时发出 `SPV_KHR_maximal_reconvergence`、`MaximallyReconvergesKHR`、`RequireFullQuadsKHR` 与 `QuadDerivativesKHR`。高级纹理操作与多重采样 UAV 的语料译成，SPIR-V 能力检查不报缺项；既有计算语料的 SPIR-V 在能力开关两侧逐字相同 |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe`、`d3d12_gfx_shader_compile_test.exe` | 真后端（假 kmod 设备）上 `sm67_quad_vote`、`sm67_texops`、`sm67_msaa_uav`、`sm67_raw_gather64` 经计算测试编成非空的 Mali 二进制；`sm67_helper_ps`、`sm68_start_vs` 与 `sm61_bary_*` 经图形测试编出两段并链接成功 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1079 按开发板实测的 `DataSize=8` 核对：缺省 `AdvancedTextureOpsSupported=TRUE`、`WriteableMSAATexturesSupported=TRUE`；把 1077 的可转换格式置假时两项都为假，前者的原因行写 1077 的取值、后者的原因行写前者回答假，查询两次各仅一行；最高档截到 6.6 时两项都为假并各写一行原因；存储图像采样数只报 1 倍时只写可写多重采样纹理的一条原因 |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | 假 kmod 设备（架构 10）上 PanVK 报告 `shaderStorageImageMultisample`，内部设备启用它；`panvk_d3d12_internal_shader_caps` 的存储图像采样数与彩色图像采样数取物理设备的属性 |
| 纹理与纹理视图的单测 | `d3d12_texture_test.exe`、`d3d12_texture_rules_test.exe`、`d3d12_texture_view_test.exe`、`d3d12_texture_view_rules_test.exe` | 4 倍、8x8、`R32_UINT`、`ALLOW_UNORDERED_ACCESS` 的多重采样纹理可以创建，资源的采样数记作 4；同时带 `ALLOW_DEPTH_STENCIL` 时拒绝并写出规范原文；UAV 视图的参数按 `Tex2D` 取，`MipSlice` 非 0 时拒绝；描述符记下采样数 4，详细日志行含 `samples 4` |
| `d3d12_cmd_clear_test.exe` | `d3d12_cmd_clear_test.exe` | 整张清除经 `cmd_clear_color_image` 一次清掉子资源范围的全部采样；矩形清除开一个采样数与资源相同的通道，矩形内的每个采样清成清除值、矩形外不动；两个矩形其一完全在资源外时只交一个；`NumRects = 0` 仍走整张清除；没有 `rect clear of a multisampled texture is not supported` 一类跳过行 |

运行方式：在 x64 档构建并运行这几个单测，末行分别为 `d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`d3d12_caps_test: PASS (0 checks failed)`、`RESULT PASS` 与各纹理单测的 `RESULT PASS`。

## 探针 `-sm6`

`d3d12probe.exe -sm6` 的首行、各项的判定与 WARP 上的结果见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。与本模块有关的九项：

| 子测试 | 档位与前提 | 输入 | 期望 |
|---|---|---|---|
| `sm67_quad_vote` | 6.7 | `[numthreads(64,1,1)]`；`condA = (gi % 5 == 0)`、`condB = (gi < 32)`；写 `QuadAny`、`QuadAll` 两组 | `condA`：`QuadAny` 的位掩码 `0xf0ffff0ffff0ffff`、`QuadAll` 全 0；`condB`：两项都是 `0x00000000ffffffff` |
| `sm67_helper_ps` | 6.7；核心级适配器另打 `SKIP reason=core_level` | 4x4、`R32G32B32A32_UINT` 目标，点列表画一个点，中心在像素 (0,0)；像素着色器写 `(WaveActiveCountBits(true), WaveActiveSum(IsHelperLane() ? 1 : 0), QuadAny(IsHelperLane()), QuadAll(!IsHelperLane()))`；一条管线带 `[WaveOpsIncludeHelperLanes]`，一条不带 | 带属性：像素 (0,0) 为 `(4, 3, 1, 0)`；不带：`(1, 0, 1, 0)`；其余 15 个像素保持清除值 0 |
| `sm67_cmp_level` | 6.7；`AdvancedTextureOpsSupported` 为假时 `SKIP reason=cap field=AdvancedTextureOpsSupported value=0` | `cs_6_7`；4x4、3 级 `R32_FLOAT`，第 i 级全填 `(i+1)*0.25`；比较采样器 `COMPARISON_MIN_MAG_MIP_POINT`、`LESS`；`SampleCmpLevel(uv=(0.5,0.5), ref=0.6, LOD=0/1/2)` | `0 0 1` |
| `sm67_raw_gather` | 同上 | 4x4 `R32_UINT`，`texel(x,y) = 0x200 + y*4 + x`；点采样器；`GatherRaw(uv=(0.5,0.5), offset 0)` | `0x209 0x20a 0x206 0x205` |
| `sm67_prog_offset` | 同上 | 16x16 `R32_UINT`，`texel = 0x1000 + y*16 + x`；`Load(int3(8,8,0), off)`，`off` 由根常量给 `(0,0) (1,-1) (7,7) (-8,-8) (9,-9) (15,16)` | `0x1088 0x1079 0x10ff 0x1000 0x10f1 0x1087`；偏移只取低 4 位 |
| `sm67_int_sample` | 同上 | 4x4 `R32_UINT`，`texel = 0x100 + y*4 + x`；点过滤、寻址 `BORDER`、`D3D12_SAMPLER_FLAG_UINT_BORDER_COLOR`、`UintBorderColor = (0xdead,0xbeef,0xcafe,0xf00d)`；`SampleLevel` 在 uv `(0.125,0.125)`、`(0.875,0.375)`、`(1.5,0.5)`，LOD 0 | `.r`：`0x100 0x107 0xdead` |
| `sm67_msaa_uav` | 6.7；`WriteableMSAATexturesSupported` 为假时 `SKIP reason=cap field=WriteableMSAATexturesSupported value=0` | 4 倍、8x8 `R32_UINT`、`ALLOW_UNORDERED_ACCESS` 的纹理；第一次派发写 `ms.sample[s][xy] = ((y*8+x)<<4)|s`，再对 `(0,0)` 的采样 0 做 `InterlockedAdd(..., 0x10000)`；第二次派发用 `Texture2DMS<uint,4>` 的 `Load(xy, s)` 读回。第一次派发时 t0 指空视图，纹理转成 `NON_PIXEL_SHADER_RESOURCE` 之后才把 t0 一张表改指纹理的 SRV：根签名 1.1 的 SRV 范围缺省是 `DATA_STATIC_WHILE_SET_AT_EXECUTE`，设表时纹理就须可读，否则调试层报错误 538。着色器要求两个特性位（高级纹理操作与可写多重采样纹理），检查的能力位只写后者，因为驱动按前者为前提回答后者 | `(0,0)` 采样 0 为 `0x00010000`，采样 1～3 为 `1 2 3`；`(7,7)` 采样 3 为 `0x3f3`；其余按公式 |
| `sm67_raw_gather64` | 6.7，另要 `Int64ShaderOps` | 4x4、`R32G32_UINT` 的纹理，纹素 `(0x300 + y*4 + x, 0xbeef0000 + y*4 + x)`；`Texture2D<uint64_t>` 的 `GatherRaw`，uv `(0.5,0.5)` | 四个 64 位值按纹素公式算得，次序同 `sm67_raw_gather`；`FAIL` 行写第一个不符的下标与实测、期望 |
| `sm67_msaa_uav_rect` | 6.7；`WriteableMSAATexturesSupported` 为假时 `SKIP reason=cap` | 照 `sm67_msaa_uav` 先写图样，再对 UAV 做 `ClearUnorderedAccessViewUint` 值 `0xabcd`、一个矩形 `left=2 top=2 right=6 bottom=5`，转成着色器资源后用 `Texture2DMS<uint,4>` 读回 | 矩形内 12 个纹素 × 4 个采样为 `0x0000abcd`，其余按图样；`FAIL` 行写第一个不符的纹素、采样、期望与实际 |

- 能力位为假时的 `SKIP` 行原文是 `TEST <名> SKIP reason=cap field=<字段名> value=0`；能力查询本身失败时记 `FAIL`，不当作驱动回答假。
- 九项纹理与五项图形项在核心级适配器上另打 `SKIP reason=core_level`；判定看适配器报出的最高等级与 `-core` 开关，不是建设备时请求的等级。
- 五项图形项只画进 4x4 的离屏渲染目标，拷进回读缓冲逐像素比，不建交换链、不呈现，屏幕上没有画面。
- 电脑上的 WARP 上一轮运行 `RESULT pass=30 fail=0 exit=0`，本模块的九项全 `PASS`（含 `sm67_raw_gather64` 与 `sm67_msaa_uav_rect`）。

## 开发板上的检查

全部离屏，没有可见画面。开发板上核对下列各项，验证记录见验证记录表。

1. 运行 `d3d12probe.exe -sm6`：首行 `highest=6_8`、`adv_tex=1`、`writeable_msaa=1`、`cmp_grad_bias=1`、`bary=1`、`ext_cmd_info=1`。
2. `sm67_quad_vote`、`sm67_helper_ps` 为 `PASS`；`sm67_cmp_level`、`sm67_raw_gather`、`sm67_prog_offset`、`sm67_int_sample`、`sm67_msaa_uav`、`sm67_raw_gather64`、`sm67_msaa_uav_rect` 按探针表的期望值运行，全部为 `PASS`；末行 `fail=0`。
3. 驱动日志有 `Type=1077 DataSize=4 answer=RelaxedFormatCastingSupported=TRUE`、`Type=1079 DataSize=8 answer=AdvancedTextureOpsSupported=TRUE WriteableMSAATexturesSupported=TRUE` 与 `Type=1091 DataSize=8 answer=ExtendedCommandInfoSupported=TRUE SampleCmpGradientAndBiasSupported=TRUE` 三行，没有这三类的原因行。1079 回答假时的两行原因（1077 回答假、高级纹理操作回答假），以及最高档低于 6.7 与存储图像采样数不覆盖两条拒绝，仍由单测覆盖，开发板上缺省不出现。
4. `sm67_msaa_uav` 与 `sm67_msaa_uav_rect` 为 `PASS`，运行时的驱动详细日志有 `multisampled UAV view: ResourceDimension=<值>, MipSlice=0, FirstArraySlice=<值>, ArraySize=<值>, PlaneSlice=<值>, samples 4` 一行，还有矩形清除的一行 `... samples 4 cleared in a single-attachment pass: N rect(s), class ...`。这两行的原文上板核对时取到并抄进 [reference.md](reference.md)；取值与 `Tex2D`、`MipSlice` 0 的规则不符时记入验证记录。
5. 一批 4 倍 `R32_UINT` 纹理带 `ALLOW_UNORDERED_ACCESS` 时可以创建，`ClearUnorderedAccessView*` 的整张清除清掉全部采样，带矩形的清除清掉矩形内每个采样、矩形外保持原值；同时带 `ALLOW_DEPTH_STENCIL` 的建资源按规范原文拒绝。

## 验证记录

开发板的结论写入下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | 30.0.1127.640 | ARM64 与 x64 各一次，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`，两个适配器。第 1 条：`highest=6_8 ... adv_tex=0 writeable_msaa=0 cmp_grad_bias=0 ext_cmd_info=1`。第 2 条：`sm67_quad_vote`、`sm67_helper_ps` `PASS`；高级纹理操作四项 `SKIP reason=cap field=AdvancedTextureOpsSupported value=0`；`sm67_msaa_uav` `SKIP reason=cap field=WriteableMSAATexturesSupported value=0`；末行 `RESULT pass=32 fail=0 exit=0`。第 3 条：`Type=1079 DataSize=8 answer=AdvancedTextureOpsSupported=FALSE WriteableMSAATexturesSupported=FALSE` 一行，两行原因各一次（前者写 `RelaxedFormatCastingSupported (type 1077) is answered FALSE`，后者写 `AdvancedTextureOpsSupported is answered FALSE`）。第 1～3 条通过；第 4、5 条要高级纹理操作回答真，没有运行。另用系统调试层运行 `-sm6 -debuglayer`：`sm67_msaa_uav` 前后没有 `D12P-DBG` 行 |
