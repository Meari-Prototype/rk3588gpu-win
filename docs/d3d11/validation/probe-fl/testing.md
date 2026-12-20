# 上报、格式与功能等级探针的测试

本文件写 `-rep`、`-fmt`、`-f111`、`-opt` 与 `-tile` 的判据来源、运行方法与电脑上的输出原文。子测试的内容与判据见 [README.md](README.md)，数据布局与输出行见 [reference.md](reference.md)。

- 文档号：`D11-VAL-PFL`。

## 单元测试

本模块没有独立的单元测试：它是探针本身，判据是与 WARP 参照设备的读回比对。比较函数的地基由探针的 `compare_selfcheck` 项在每次运行时先钉住（相等、容差内、容差外、NaN 与多重集合）。

## 运行方法

- 电脑上与 WARP 比对：`mesa\tests\out\x64\fl11probe.exe -warp -rep -fmt -f111 -fl 11_1`。判末行 `RESULT` 的 `fail=0` 与 `fl=11_1`；`-f111` 的十一项全 PASS 时为 `pass=20 fail=0 skip=0`。`fmt_bptc` 里 `BC7_UNORM_SRGB` 按 8 位码比；WARP 对 WARP 时码相同，该项仍 PASS。
- 只运行点到名的子测试：在上面的命令后加 `-only <名>[,<名>…]`，例如 `-only fmt_bptc,tir_cov`。输出里只有 `compare_selfcheck`、`device_created` 和这两个名字的 `TEST` 行。没点到的 `fmt_16bpp`、`uavs_vs` 等不出现。
- 软件屏（`-swdll`）上 `fl11probe -f111 -fl 11_1` 有两项记 SKIP：`tir_cov` 的细节含 `software screen rejects ForcedSampleCount > 1`，`uavs_vs_indirect` 的细节含 `software screen stores typed buffer UAV by resource format, not view format`。`uavonly_fsc` 与 `fsc1_msaa` 也记 SKIP，细节见下文"软件屏上的输出原文"。软件屏报 `ClearViewAlsoSupportsDepthOnlyFormats=0`，`clearview` 因此不比深度矩形，PASS 行写明深度矩形没有运行。
- 电脑上只运行 `-f111`：`fl11probe.exe -warp -f111 -fl 11_1`，十一项全 PASS 为 `pass=13 fail=0 skip=0`；缺省请求 11_0 时只有 `uavonly_fsc` 运行，为 `pass=3 fail=0 skip=10`。
- 电脑上只运行 `-opt`：`fl11probe.exe -warp -opt -fl 11_1`，共二十四项子测试（缺省运行二十二项，`opt_clip_ps_partial`、`opt_clip_gs_read` 只按 `-only` 运行），缺省的二十二项全 PASS，末行 `pass=24 fail=0 skip=0`；不给 `-fl` 时同样请求 11_1。`-only` 点到名的项各自执行，`compare_selfcheck` 与 `device_created` 也执行。`-fl 11_0` 时 `opt_sref` 记 SKIP，其余项仍运行（WARP 的 `D3D11_OPTIONS3` 仍报 1）。
- 电脑上只运行 `-tile`：`fl11probe.exe -warp -tile -fl 11_1`，十一项全 PASS 为 `pass=13 fail=0 skip=0`。`-tile` 不给 `-fl` 时按缺省 11_0（WARP 报平铺档 1，十一项同样全 PASS）；`-opt -tile` 同时给出时按 `-opt` 的 11_1，为 `pass=35 fail=0 skip=0`（2 项框架自检、22 项 `-opt`、11 项 `-tile`）。被测设备报 `TiledResourcesTier=0` 时十一项都记 SKIP，细节写 `dut TiledResourcesTier=0`；`tile_mips` 的 `NOTE` 行打出总块数与打包信息的实际值。
- 软件屏（`-swdll`）上 `-opt` 的 `opt_tuav_set`、`opt_tuav_opt` 只打印格式清单与位表，逐位比对记 SKIP：softpipe 按指令格式读，有类型读的翻译把 FLOAT/UNORM/SNORM 改成 `PIPE_FORMAT_NONE`，`NONE` 读不出值；上板由 panfrost 判。`opt_map_buf` 在软件屏上也记 SKIP（`Map(READ)` 看不到计算 UAV 写），上板由 panfrost 判。
- 叠加回归：`fl11probe.exe -warp -cs -uav -sm5 -pipe` 为 `pass=35`，`-warp -rep -fmt -fl 11_1` 为 `pass=9`。`-f111` 与 `-opt` 的改动不影响这两组。
- 多视口与分层：`-warp -opt -fl 11_1` 的 `opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_cube`、`opt_vprt_vs`、`opt_vprt_ds` 全 PASS。软件屏（`-swdll`）用已有 x64 产物时，前三项按下标生效、PASS；`opt_vprt_vs`、`opt_vprt_ds` 因 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0` 记 SKIP。驱动还没有接上对应路径的项按 SKIP 规则记，不按失败处理。
- 编译：`pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only fl11probe`；x86 与 arm64 用 `-Arch x86`、`-Arch arm64`。三次都要退出码 0、`warnings=0`。
- 开发板：按缺省放行策略运行探针（未列在 `rk_umd_deny.txt` 的进程都放行，不需要额外环境变量）。离屏运行，不出可见画面。第二组的四项以板上 panfrost 路径的结果为准；驱动还没有接上的项按 SKIP 规则记，不按失败处理。

## 电脑上的输出原文

`fl11probe.exe -warp -rep -fmt -f111 -fl 11_1`（x64，退出码 0；省略首行程序版本行）：

```text
    fl requested: 11_1
    -warp: adapter = Microsoft Basic Render Driver (vendor 0x1414 device 0x008c)
    adapter[0]: "NVIDIA GeForce RTX 4070 SUPER" vendor=0x10de device=0x2783 luid=0x00000000:0x000140fe vmem=11997 MiB
    adapter[1]: "Intel(R) UHD Graphics 770" vendor=0x8086 device=0x4680 luid=0x00000000:0x0001532b vmem=128 MiB
    adapter[2]: "NVIDIA GeForce RTX 4070 SUPER" vendor=0x10de device=0x2783 luid=0x00000000:0x00020af2 vmem=11997 MiB
    adapter[3]: "NVIDIA GeForce RTX 4070 SUPER" vendor=0x10de device=0x2783 luid=0x00000000:0x00020323 vmem=11997 MiB
    adapter[4]: "Microsoft Basic Render Driver" vendor=0x1414 device=0x008c luid=0x00000000:0x000152eb vmem=0 MiB
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_1 ref=11_1
    rep_levels dut single 11_1                    hr=0x00000000 fl=11_1
    rep_levels dut single 11_0                    hr=0x00000000 fl=11_0
    rep_levels dut single 10_1                    hr=0x00000000 fl=10_1
    rep_levels dut single 10_0                    hr=0x00000000 fl=10_0
    rep_levels dut {11_1}                         hr=0x00000000 fl=11_1
    rep_levels dut {11_0}                         hr=0x00000000 fl=11_0
    rep_levels dut {10_1}                         hr=0x00000000 fl=10_1
    rep_levels dut {11_1, 11_0, 10_1, 10_0}       hr=0x00000000 fl=11_1
    rep_levels ref single 11_1                    hr=0x00000000 fl=11_1
    rep_levels ref single 11_0                    hr=0x00000000 fl=11_0
    rep_levels ref single 10_1                    hr=0x00000000 fl=10_1
    rep_levels ref single 10_0                    hr=0x00000000 fl=10_0
    rep_levels ref {11_1}                         hr=0x00000000 fl=11_1
    rep_levels ref {11_0}                         hr=0x00000000 fl=11_0
    rep_levels ref {10_1}                         hr=0x00000000 fl=10_1
    rep_levels ref {11_1, 11_0, 10_1, 10_0}       hr=0x00000000 fl=11_1
TEST rep_levels         PASS list builds match the highest single-level build
    rep_options dut fl=11_1
    rep_options dut D3D11_OPTIONS OutputMergerLogicOp=1 UAVOnlyRenderingForcedSampleCount=1 DiscardAPIsSeenByDriver=1 FlagsForUpdateAndCopySeenByDriver=1
    rep_options dut D3D11_OPTIONS ClearView=1 CopyWithOverlap=1 ConstantBufferPartialUpdate=1 ConstantBufferOffsetting=1
    rep_options dut D3D11_OPTIONS MapNoOverwriteOnDynamicConstantBuffer=1 MapNoOverwriteOnDynamicBufferSRV=1 MultisampleRTVWithForcedSampleCountOne=1
    rep_options dut D3D11_OPTIONS SAD4ShaderInstructions=1 ExtendedDoublesShaderInstructions=1 ExtendedResourceSharing=1
    rep_options dut THREADING DriverConcurrentCreates=1 DriverCommandLists=0
    rep_options dut DOUBLES DoublePrecisionFloatShaderOps=1
    rep_options dut D3D10_X_HARDWARE_OPTIONS ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x=1
    rep_options dut ARCHITECTURE_INFO TileBasedDeferredRenderer=0
    rep_options dut SHADER_MIN_PRECISION_SUPPORT PixelShaderMinPrecision=0x00000003 AllOtherShaderStagesMinPrecision=0x00000003
    rep_options dut D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
    rep_options ref fl=11_1
    rep_options ref D3D11_OPTIONS OutputMergerLogicOp=1 UAVOnlyRenderingForcedSampleCount=1 DiscardAPIsSeenByDriver=1 FlagsForUpdateAndCopySeenByDriver=1
    rep_options ref D3D11_OPTIONS ClearView=1 CopyWithOverlap=1 ConstantBufferPartialUpdate=1 ConstantBufferOffsetting=1
    rep_options ref D3D11_OPTIONS MapNoOverwriteOnDynamicConstantBuffer=1 MapNoOverwriteOnDynamicBufferSRV=1 MultisampleRTVWithForcedSampleCountOne=1
    rep_options ref D3D11_OPTIONS SAD4ShaderInstructions=1 ExtendedDoublesShaderInstructions=1 ExtendedResourceSharing=1
    rep_options ref THREADING DriverConcurrentCreates=1 DriverCommandLists=0
    rep_options ref DOUBLES DoublePrecisionFloatShaderOps=1
    rep_options ref D3D10_X_HARDWARE_OPTIONS ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x=1
    rep_options ref ARCHITECTURE_INFO TileBasedDeferredRenderer=0
    rep_options ref SHADER_MIN_PRECISION_SUPPORT PixelShaderMinPrecision=0x00000003 AllOtherShaderStagesMinPrecision=0x00000003
    rep_options ref D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
TEST rep_options        PASS dut fl=11_1, 8 required options true
    fmt_bptc support BC6H_UF16     dut=0x009213e0 ref=0x009213e0
    fmt_bptc support BC6H_SF16     dut=0x009213e0 ref=0x009213e0
    fmt_bptc support BC7_UNORM     dut=0x009213e0 ref=0x009213e0
    fmt_bptc support BC7_UNORM_SRGB dut=0x009213e0 ref=0x009213e0
    fmt_bptc BC6H_UF16     texel[0..3] dut=(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1) ref=(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)
    fmt_bptc BC6H_SF16     texel[0..3] dut=(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1) ref=(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1)(2.1875 -0.000144005 4396 1)
    fmt_bptc BC7_UNORM     texel[0..3] dut=(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1) ref=(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1)(0.54902 0.0313726 0.611765 1)
    fmt_bptc BC7_UNORM_SRGB texel[0..3] dut=(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1) ref=(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1)(0.0307135 0.577581 0.165132 1)
TEST fmt_bptc           PASS 4 formats x 256 texels bitwise identical
    fmt_16bpp support B5G6R5        dut=0x02e6f3f3 ref=0x02e6f3f3
    fmt_16bpp support B5G5R5A1      dut=0x02e6f3f3 ref=0x02e6f3f3
    fmt_16bpp support B4G4R4A4      dut=0x02e6f3f3 ref=0x02e6f3f3
    fmt_16bpp B5G6R5        texel[0..3] dut=(0 0 0 1)(1 1 1 1)(0.548387 0.84127 0.16129 1)(0.16129 0.984127 0.677419 1) ref=(0 0 0 1)(1 1 1 1)(0.548387 0.84127 0.16129 1)(0.16129 0.984127 0.677419 1)
    fmt_16bpp B5G5R5A1      texel[0..3] dut=(0 0 0 0)(1 1 1 1)(0.967742 0.709677 0.83871 0)(0.322581 0.354839 0.935484 0) ref=(0 0 0 0)(1 1 1 1)(0.967742 0.709677 0.83871 0)(0.322581 0.354839 0.935484 0)
    fmt_16bpp B4G4R4A4      texel[0..3] dut=(0 0 0 0)(1 1 1 1)(0 0.733333 0.733333 0.266667)(0.8 0.866667 0.533333 0.266667) ref=(0 0 0 0)(1 1 1 1)(0 0.733333 0.733333 0.266667)(0.8 0.866667 0.533333 0.266667)
TEST fmt_16bpp          PASS 3 formats x 256 texels bitwise identical
    fmt_16bpp_rt565 support B5G6R5   dut=0x02e6f3f3 ref=0x02e6f3f3
TEST fmt_16bpp_rt565    PASS clear + blend draw and 4x MSAA resolve within 1 per byte
    fmt_16bpp_rt5551 support B5G5R5A1 dut=0x02e6f3f3 ref=0x02e6f3f3
TEST fmt_16bpp_rt5551   PASS clear + blend draw and 4x MSAA resolve within 1 per byte
    fmt_16bpp_rt4444 support B4G4R4A4 dut=0x02e6f3f3 ref=0x02e6f3f3
TEST fmt_16bpp_rt4444   PASS clear + blend draw and 4x MSAA resolve within 1 per byte
TEST uavs_vs            PASS 30x2 non-indexed calls = 60; indexed calls in [6, 12]; values bitwise identical
TEST uavs_gs            PASS 4 primitive ids written by the geometry shader, 8 words identical
TEST uavs_vs_ps         PASS VS u1 and PS u2 bitwise identical, rt within 1 per byte
TEST uavs_vs_indirect   PASS two indirect draws match the same-argument direct draws
TEST uav64_cs           PASS 64 compute UAV slots each wrote its slot index
TEST uav64_om           PASS PS wrote slots u1..u63 from one draw with one render target
TEST uav64_counter      PASS counts u0/u40/u63 = 64 each, appended contents match as multisets
NOTE: tir_cov ForcedSampleCount=2 not run: ref cannot create the rasterizer state, hr=0x80070057 (printed only)
NOTE: tir_cov ForcedSampleCount=2 not run: dut cannot create the rasterizer state, hr=0x80070057 (printed only)
TEST tir_cov            PASS countbits(SV_Coverage) identical at 4x, 8x and 16x on 64x64; 2x printed only
TEST uavonly_fsc        PASS coverage-bit atomics identical at 0/1/4/8/16 and the 8x8 patch at (4000,4000)
TEST fsc1_msaa          PASS 4x target with ForcedSampleCount=1, resolved pixels match the pixel-center image
TEST clearview          PASS UAV texture rects, 2-layer array, buffer element rect and D32_FLOAT depth rect exact
RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1 ref=WARP adapter="Microsoft Basic Render Driver"
```

`fl11probe.exe -warp -f111`（缺省请求 11_0，退出码 0）的判据行：

```text
TEST tir_cov            SKIP dut fl=11_0 ref fl=11_0: target-independent rasterization needs 11_1 on both sides
TEST uavonly_fsc        PASS coverage-bit atomics identical at 0/1/4/8 and the 8x8 patch at (4000,4000)
TEST fsc1_msaa          SKIP dut fl=11_0 ref fl=11_0: forced sample count 1 with a multisample target needs 11_1 on both sides
TEST clearview          SKIP dut fl=11_0 ref fl=11_0: ClearView needs 11_1 on both sides
RESULT pass=3 fail=0 skip=10 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"
```

x86 版的 `-warp -rep -fmt -f111 -fl 11_1` 与 x64 相同，末行也是 `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`。

## 电脑上 -opt 的输出原文

`fl11probe.exe -warp -opt -fl 11_1`（x64，退出码 0；省略版本行与适配器列表）：

```text
    fl requested: 11_1
    -warp: adapter = Microsoft Basic Render Driver (vendor 0x1414 device 0x008c)
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_1 ref=11_1
    opt_caps dut fl=11_1
    opt_caps dut D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
    opt_caps dut D3D11_OPTIONS2 PSSpecifiedStencilRefSupported=1 TypedUAVLoadAdditionalFormats=1 ROVsSupported=1 ConservativeRasterizationTier=3
    opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=3 MapOnDefaultTextures=1 StandardSwizzle=1 UnifiedMemoryArchitecture=1
    opt_caps dut D3D11_OPTIONS3 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=1
    opt_caps dut SHADER_CACHE SupportFlags=0x00000000
    opt_caps dut MARKER_SUPPORT Profile=1
    opt_caps dut GPU_VIRTUAL_ADDRESS_SUPPORT MaxGPUVirtualAddressBitsPerResource=32 MaxGPUVirtualAddressBitsPerProcess=47
    opt_caps ref fl=11_1
    opt_caps ref D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
    opt_caps ref D3D11_OPTIONS2 PSSpecifiedStencilRefSupported=1 TypedUAVLoadAdditionalFormats=1 ROVsSupported=1 ConservativeRasterizationTier=3
    opt_caps ref D3D11_OPTIONS2 TiledResourcesTier=3 MapOnDefaultTextures=1 StandardSwizzle=1 UnifiedMemoryArchitecture=1
    opt_caps ref D3D11_OPTIONS3 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=1
    opt_caps ref SHADER_CACHE SupportFlags=0x00000000
    opt_caps ref MARKER_SUPPORT Profile=1
    opt_caps ref GPU_VIRTUAL_ADDRESS_SUPPORT MaxGPUVirtualAddressBitsPerResource=32 MaxGPUVirtualAddressBitsPerProcess=47
    opt_caps dut interface=>=0x000b0011 (inferred; RK_UMD_DDI unset)
TEST opt_caps           PASS dut is not the project device, printed only
TEST opt_map_buf        PASS default buffer map write -> CS read/write -> map read, 128 bytes identical
TEST opt_map_tex        PASS ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical
TEST opt_sref           PASS ps_5_0 write SV_StencilRef=90 -> REPLACE -> EQUAL test, 16384 bytes match expected
TEST opt_tuav_set       PASS 15 grouped formats match expected, 15 also compared with ref
    opt_tuav_opt R16G16B16A16_UNORM     dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16G16B16A16_SNORM     dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R32G32_FLOAT           dut=0x000002c0 ref=0x000002c0
    opt_tuav_opt R32G32_UINT            dut=0x000003c0 ref=0x000003c0
    opt_tuav_opt R32G32_SINT            dut=0x000002c0 ref=0x000002c0
    opt_tuav_opt R10G10B10A2_UNORM      dut=0x000106c0 ref=0x000106c0
    opt_tuav_opt R10G10B10A2_UINT       dut=0x000007c0 ref=0x000007c0
    opt_tuav_opt R11G11B10_FLOAT        dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R8G8B8A8_SNORM         dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16G16_FLOAT           dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16G16_UNORM           dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16G16_UINT            dut=0x000007c0 ref=0x000007c0
    opt_tuav_opt R16G16_SNORM           dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16G16_SINT            dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R32_FLOAT              dut=0x000006c8 ref=0x000006c8
    opt_tuav_opt R32_UINT               dut=0x000007ff ref=0x000007ff
    opt_tuav_opt R32_SINT               dut=0x000006ff ref=0x000006ff
    opt_tuav_opt R8G8_UNORM             dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R8G8_UINT              dut=0x000007c0 ref=0x000007c0
    opt_tuav_opt R8G8_SNORM             dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R8G8_SINT              dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16_UNORM              dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R16_SNORM              dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt R8_SNORM               dut=0x000006c0 ref=0x000006c0
    opt_tuav_opt A8_UNORM               dut=0x000006c0 ref=0x000006c0
TEST opt_tuav_opt       PASS 25 optional formats with UAV_TYPED_LOAD compared, bit tables printed
TEST opt_vp16           PASS 16 viewports/scissors, GS instance 16 out of range uses viewport 0, 65536 bytes match
TEST opt_rtidx_gs       PASS 16 layers and 256 layers (first/last) match per layer, tolerance 1
TEST opt_rtidx_cube     PASS 9-layer array and 6-face cube match per layer, tolerance 1
TEST opt_vprt_vs        PASS VS writes viewport and render target array index, 16 layers match per layer
TEST opt_vprt_ds        PASS DS writes viewport and render target array index, 16 layers match per layer
RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1 ref=WARP adapter="Microsoft Basic Render Driver"
```

x86 版的 `-warp -opt -fl 11_1` 的 RESULT 与判据相同，`RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1`，x86 的 `GPU_VIRTUAL_ADDRESS_SUPPORT` 为 31/31（x64 为 32/47）。`-only opt_sref` 的运行是 `pass=3 fail=0 skip=0`。`-fl 11_0` 时 `opt_sref` 记 SKIP，其余十项仍运行，末行 `pass=12 fail=0 skip=1 exit=0 fl=11_0`。

`fl11probe.exe -swdll <DLL> -opt -fl 11_1`（x64，`<DLL>` 是 `mesa\out\20261108-072110-x4umd\x64\rk3588gpu_umd_x64.dll`，`source.txt` 的 `head=6692a968`、`dirty=0`；探针进程设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`、`RK_UMD_DDI=13`）：`opt_caps`、`opt_vp16`、`opt_rtidx_gs`、`opt_rtidx_cube` PASS；`opt_map_buf` 记 SKIP（`software screen Map(READ) does not see compute UAV writes; judged on panfrost`），`opt_map_tex`、`opt_sref` 因能力位为 0 记 SKIP，`opt_tuav_set`、`opt_tuav_opt` 记 SKIP（`software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value`，只打印格式清单与位表），`opt_vprt_vs`、`opt_vprt_ds` 因 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0` 记 SKIP，末行 `pass=6 fail=0 skip=7 exit=0 fl=11_1`。用户态驱动日志的 `CreateDevice: Interface=0x000b0010` 与 `RK_UMD_DDI=13` 一致。这个产物只有 WDDM 1.3 表，接上 2.x 表与任意阶段写下标的驱动之后按开发板结果另记；上板时按 [README.md](README.md) 的 SKIP 规则判。

```text
TEST opt_map_buf        SKIP software screen Map(READ) does not see compute UAV writes; judged on panfrost
TEST opt_tuav_set       SKIP software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value
TEST opt_tuav_opt       SKIP software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value; 25 bit tables printed
RESULT pass=6 fail=0 skip=7 exit=0 fl=11_1 ref=WARP adapter="swdll:rk3588gpu_umd_x64.dll"
```

`opt_tuav_set` 的 15 行格式清单（`opt_tuav_set <格式> grouped format`）与 `opt_tuav_opt` 的 25 行位表省略；这两项的逐位比对在软件屏上不运行，上板由 panfrost 判。

## 电脑上 -tile 的输出原文

`fl11probe.exe -warp -tile -fl 11_1`（x64，退出码 0；省略版本行与适配器列表）：

```text
    fl requested: 11_1
    -warp: adapter = Microsoft Basic Render Driver (vendor 0x1414 device 0x008c)
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_1 ref=11_1
    tile_caps dut TiledResourcesTier=2 D3D11_OPTIONS2.TiledResourcesTier=3
    tile_caps dut texture tiles=28 shape=128x128x1 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
    tile_caps dut buffer bytes=131072 tiles=2 shape=65536x1x1
    tile_caps dut R8_UNORM               support2=0x000006c0 tiled=1
    tile_caps dut R8G8B8A8_UNORM         support2=0x000106c0 tiled=1
    tile_caps dut R16G16B16A16_FLOAT     support2=0x000106c0 tiled=1
    tile_caps dut R32G32B32A32_FLOAT     support2=0x000006c0 tiled=1
    tile_caps dut BC1_UNORM              support2=0x00000600 tiled=1
    tile_caps dut BC7_UNORM              support2=0x00000200 tiled=1
    tile_caps dut R32_UINT               support2=0x000007ff tiled=1
    tile_caps ref TiledResourcesTier=2 D3D11_OPTIONS2.TiledResourcesTier=3
    tile_caps ref texture tiles=28 shape=128x128x1 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
    tile_caps ref buffer bytes=131072 tiles=2 shape=65536x1x1
    tile_caps ref R8_UNORM               support2=0x000006c0 tiled=1
    tile_caps ref R8G8B8A8_UNORM         support2=0x000106c0 tiled=1
    tile_caps ref R16G16B16A16_FLOAT     support2=0x000106c0 tiled=1
    tile_caps ref R32G32B32A32_FLOAT     support2=0x000006c0 tiled=1
    tile_caps ref BC1_UNORM              support2=0x00000600 tiled=1
    tile_caps ref BC7_UNORM              support2=0x00000200 tiled=1
    tile_caps ref R32_UINT               support2=0x000007ff tiled=1
TEST tile_caps          PASS texture 128x128x1, 28 tiles, buffer 65536x1x1, 2 tiles
TEST tile_map_tex2d     PASS 3 of 4 tiles mapped, UpdateTiles then SRV read of the mapped range, 384x128 match
TEST tile_map_buf       PASS 4 mapped tiles, UAV write then SRV read, 262144 bytes identical
TEST tile_copy_tiles    PASS CopyTiles both directions via a linear buffer, 262144 bytes identical
TEST tile_copy_mappings PASS CopyTileMappings A to B, barrier then read via B, 262144 bytes identical
TEST tile_alias         PASS one pool tile mapped twice and a REUSE_SINGLE_TILE range, 4 tiles identical
TEST tile_resize        PASS grow, map new tiles, shrink (old mappings still readable), grow again, 5 x 131072 bytes identical
    NOTE: tile_mips dut tiles=28 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
    NOTE: tile_mips ref tiles=28 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
TEST tile_mips          PASS 10 mips all mapped, GenerateMips, every mip within 1 per byte of WARP
TEST tile_msaa4x        PASS 4x MSAA tiled render target resolved to single sample, 128x128 within 1 per byte
TEST tile_rt_uav        PASS draw, remap, draw, UAV patch on the same tiled texture, 128x128 identical
TEST tile_barrier       PASS write via A, TiledResourceBarrier, read via B on the same pool tiles, 262144 bytes identical
RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1 ref=WARP adapter="Microsoft Basic Render Driver"
```

x86 版的 `-warp -tile -fl 11_1` 与 x64 相同，末行也是 `RESULT pass=13 fail=0 skip=0 exit=0 fl=11_1`。`-warp -tile -fl 11_0` 的两侧平铺档为 1，十一项仍全 PASS，末行 `pass=13 fail=0 skip=0 exit=0 fl=11_0`。`-warp -opt -tile -fl 11_1` 的末行是 `pass=24 fail=0 skip=0 exit=0 fl=11_1`。`tile_mips` 的两行 `NOTE` 里 WARP 的 `packed_mips=0`：WARP 不打包，10 个 mip 全是标准 mip；实现打包时这三个字段与 `tiles` 随之改变，只打印、不判定。

`fl11probe.exe -swdll <DLL> -tile -fl 11_1`（x64，`<DLL>` 是 `mesa\out\20261108-072110-x4umd\x64\rk3588gpu_umd_x64.dll`，`source.txt` 的 `head=6692a968`、`dirty=0`；`RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`）：这个产物只有 WDDM 1.3 表且没有上报平铺资源，十一项都记 SKIP，末行 `pass=2 fail=0 skip=11 exit=0 fl=11_1`：

```text
TEST tile_caps          SKIP dut TiledResourcesTier=0
TEST tile_map_tex2d     SKIP dut TiledResourcesTier=0
TEST tile_map_buf       SKIP dut TiledResourcesTier=0
TEST tile_copy_tiles    SKIP dut TiledResourcesTier=0
TEST tile_copy_mappings SKIP dut TiledResourcesTier=0
TEST tile_alias         SKIP dut TiledResourcesTier=0
TEST tile_resize        SKIP dut TiledResourcesTier=0
TEST tile_mips          SKIP dut TiledResourcesTier=0
TEST tile_msaa4x        SKIP dut TiledResourcesTier=0
TEST tile_rt_uav        SKIP dut TiledResourcesTier=0
TEST tile_barrier       SKIP dut TiledResourcesTier=0
RESULT pass=2 fail=0 skip=11 exit=0 fl=11_1 ref=WARP adapter="swdll:rk3588gpu_umd_x64.dll"
```

SKIP 由被测侧判：运行时按 `D3D11_OPTIONS1.TiledResourcesTier` 决定是否放行平铺资源，档为 0 时负载无法创建。上报 Tier 1 之后，电脑上按 WARP 一组判，上板按 panfrost 一组判。

## 软件屏上的输出原文

`fl11probe.exe -swdll <DLL> -f111 -fl 11_1`（x64，退出码 0）。`<DLL>` 是 D3D10/11 用户态驱动的 x64 产物。探针进程设 `RK_UMD_FL11=1` 与 `RK_D3D10_FAKE_SCREEN=pan10`。下面省略版本行、适配器行与看门狗行：

```text
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_1 ref=11_1
TEST uavs_vs            PASS 30x2 non-indexed calls = 60; indexed calls in [6, 12]; values bitwise identical
TEST uavs_gs            PASS 4 primitive ids written by the geometry shader, 8 words identical
TEST uavs_vs_ps         PASS VS u1 and PS u2 bitwise identical, rt within 1 per byte
TEST uavs_vs_indirect   SKIP software screen stores typed buffer UAV by resource format, not view format
TEST uav64_cs           PASS 64 compute UAV slots each wrote its slot index
TEST uav64_om           PASS PS wrote slots u1..u63 from one draw with one render target
TEST uav64_counter      PASS counts u0/u40/u63 = 64 each, appended contents match as multisets
TEST tir_cov            SKIP software screen rejects ForcedSampleCount > 1
TEST uavonly_fsc        SKIP software screen coverage read is 0: the fragment executor does not write SV_Coverage
TEST fsc1_msaa          SKIP software screen rejects sample_count>1: multisample render target creation returns 0x8007000e
TEST clearview          PASS UAV texture rects, 2-layer array and buffer element rect exact; depth rect not run: dut ClearViewAlsoSupportsDepthOnlyFormats=0
RESULT pass=9 fail=0 skip=4 exit=0 fl=11_1 ref=WARP adapter="swdll:rk3588gpu_umd_x64.dll"
```

四项 SKIP 的原因各写在细节里：`uavs_vs_indirect` 是软件屏按资源格式存有类型缓冲 UAV，`tir_cov` 是软件屏拒绝大于 1 的强制采样数，`uavonly_fsc` 是软件屏的片元执行器不写 `SV_Coverage`，`fsc1_msaa` 是软件屏无法创建多重采样渲染目标。`clearview` 的 PASS 行写明深度矩形没有运行：软件屏报 `ClearViewAlsoSupportsDepthOnlyFormats=0`。这四项的判据以板上 panfrost 路径为准。

## 验证记录

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-04 | 电脑，`-warp -rep -fmt -f111 -fl 11_1`，x64 与 x86 | 十一项全 PASS，`pass=20 fail=0 skip=0`，`fl=11_1`；`tir_cov` 的 2 遍打 `NOTE` 说明 WARP 无法创建该组合 |
| 2026-11-04 | 电脑，`-warp -f111`（缺省 11_0） | `uavonly_fsc` PASS；第一组七项、`tir_cov`、`fsc1_msaa`、`clearview` 记 SKIP，`pass=3 fail=0 skip=10` |
| 2026-11-04 | 电脑，`-warp -cs -uav -sm5 -pipe` 与 `-warp -rep -fmt -fl 11_1` | `pass=35` 与 `pass=9` 不变，`-f111` 的改动不影响这两组 |
| 2026-11-04 | 电脑，探针三架构构建 x64、x86、arm64 | 三次退出码 0，`warnings=0`，机器类型 X64、X86、ARM64 |
| 2026-11-05 | 电脑，`-warp -rep -fmt -f111 -fl 11_1`，x64 | 十一项全 PASS，`pass=20 fail=0 skip=0`，`fl=11_1`；WARP 报 `ClearViewAlsoSupportsDepthOnlyFormats=1`，`clearview` 仍比深度矩形 |
| 2026-11-05 | 电脑，软件屏 `-swdll <x64 产物> -f111 -fl 11_1` | `pass=9 fail=0 skip=4`，`fl=11_1`；SKIP 是 `uavs_vs_indirect`、`tir_cov`、`uavonly_fsc`、`fsc1_msaa`；`clearview` PASS，行内写明深度矩形没有运行 |
| 2026-11-05 | 电脑，`-warp -cs -uav -sm5 -pipe`，软件屏 `-swdll <x64 产物> -rep -fl 11_1` 与 `-swdll <x64 产物> -cs -uav` | `pass=35`、`pass=4` 与 `pass=21` 不变 |
| 2026-11-05 | 电脑，探针三架构构建 x64、arm64、x86 | 三次退出码 0，`warnings=0`，机器类型 X64、ARM64、X86 |
| 2026-11-05 | 开发板，包 0.0.1105.405，开关开，`-rep -fmt -f111 -fl 11_1`，ARM64、x64、x86 | 三个架构都是 `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`；`clearview` PASS，行内写 `depth rect not run: dut ClearViewAlsoSupportsDepthOnlyFormats=0`；内核日志 0 条错误 |
| 2026-11-05 | 开发板，包 0.0.1105.405，开关开，ARM64，`-f111 -fl 11_0` | `pass=3 fail=0 skip=10`，`uavonly_fsc` PASS |
| 2026-11-05 | 开发板，包 0.0.1105.405，开关开，ARM64，`-cs -uav -sm5 -pipe` | `pass=33 fail=2`，失败的是 `ind_draw`、`ind_draw_idx`；这个包不含间接绘制读参数的修复 |
| 2026-11-05 | 开发板，包 0.0.1105.405，开关不设，缺省套 | `TEST device_created FAIL dut hr=0x887a0004`，`pass=1 fail=1 skip=3`，`fl=none`；这时驱动不报 11_x，探针无法创建 11_0 设备；用户态驱动日志没有功能等级行与自查行 |
| 2026-11-07 | 电脑，`-warp -opt -fl 11_1`，x64 与 x86 | 六项全 PASS，`pass=8 fail=0 skip=0`，`fl=11_1`；WARP 的 `D3D11_OPTIONS2.TiledResourcesTier=3`，`D3D11_OPTIONS1.TiledResourcesTier=2`；`opt_tuav_opt` 有 25 个格式两边都报 `UAV_TYPED_LOAD` 并比对通过 |
| 2026-11-07 | 电脑，`-warp -opt`（不给 `-fl`） | 请求 11_1，六项全 PASS，`pass=8 fail=0 skip=0` |
| 2026-11-07 | 电脑，`-warp -rep -fmt -f111 -fl 11_1` 与 `-warp -cs -uav -sm5 -pipe -fl 11_1` | `pass=20` 与 `pass=35` 不变，`fail=0`，`-opt` 的改动不影响这两组 |
| 2026-11-07 | 电脑，探针三架构构建 x64、arm64、x86 | 三次退出码 0，`warnings=0`，机器类型 X64、ARM64、X86 |
| 2026-11-07 | 电脑，`-warp -opt -only opt_sref -fl 11_1`；软件屏 `-swdll <x64 产物> -rep -fl 11_1`（`RK_UMD_DDI` 不设、`13`、`26`） | `-only opt_sref` 为 `pass=3 fail=0`；`-rep` 在不设与 `13` 时为 `pass=4 fail=0`（驱动日志 `Interface=0x000b000f` / `0x000b0010`），`26` 时 `device_created FAIL dut hr=0x80004005`（这个产物只有 WDDM 1.3 表，日志写 `REJECT Interface=0x000b0027`） |
| 2026-11-08 | 电脑，`-warp -opt -fl 11_1`，x64 与 x86 | 十一项全 PASS，`pass=13 fail=0 skip=0`，`fl=11_1`；`opt_vp16` 的越界实例落到第 0 个视口，`opt_rtidx_gs` 的 16 层与 256 层首尾、`opt_rtidx_cube` 的 9 层与 6 面、`opt_vprt_vs`/`opt_vprt_ds` 的 16 层都与期望图和 WARP 逐像素相同 |
| 2026-11-08 | 电脑，`-warp -opt -fl 11_0`，x64 | `opt_sref` 记 SKIP，其余十项 PASS，`pass=12 fail=0 skip=1 exit=0 fl=11_0` |
| 2026-11-08 | 电脑，`-warp -rep -fmt -f111 -fl 11_1` 与 `-warp -cs -uav -sm5 -pipe -fl 11_1` | `pass=20` 与 `pass=35` 不变，`fail=0`，`fl=11_1` |
| 2026-11-08 | 电脑，探针三架构构建 x64、arm64、x86 | 三次退出码 0，`warnings=0`，机器类型 X64、ARM64、X86 |
| 2026-11-08 | 电脑，软件屏 `-swdll` 的 x64 产物（`head=6692a968`、`dirty=0`），`-opt -fl 11_1`（`RK_UMD_DDI=13`） | `pass=6 fail=0 skip=7 exit=0 fl=11_1`；`opt_map_buf`、`opt_tuav_set`、`opt_tuav_opt` 记 SKIP（软件屏限制，上板由 panfrost 判），`opt_map_tex`、`opt_sref` 因能力位为 0 记 SKIP，`opt_vprt_vs`、`opt_vprt_ds` 因 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0` 记 SKIP；驱动日志 `Interface=0x000b0010` |
| 2026-11-08 | 电脑，软件屏 `-swdll <x64 产物> -rep -fl 11_1`（`RK_UMD_DDI` 不设、`13`、`26`） | 不设与 `13` 为 `pass=4 fail=0`（驱动日志 `Interface=0x000b000f` / `0x000b0010`）；`26` 时 `device_created FAIL dut hr=0x80004005`，日志 `REJECT Interface=0x000b0027`，这个产物只有 WDDM 1.3 表 |
| 2026-11-08 | 电脑，`-warp -tile -fl 11_1`，x64 与 x86 | 五项全 PASS，`pass=7 fail=0 skip=0`，`fl=11_1`；`tile_caps` 的纹理块形状 128×128×1、28 块，缓冲 65536×1×1、2 块，两边相同（当时五项） |
| 2026-11-08 | 电脑，`-warp -tile -fl 11_0`、`-warp -opt -tile -fl 11_1`，x64 | `-fl 11_0` 时两侧平铺档为 1，`pass=7 fail=0`；`-opt -tile` 为 `pass=18 fail=0 skip=0`（当时五项） |
| 2026-11-08 | 电脑，`-warp -rep -fmt -f111 -fl 11_1` 与软件屏 `-swdll <x64 产物> -tile -fl 11_1` | `pass=20 fail=0 skip=0` 不变；软件屏五项 SKIP（`dut TiledResourcesTier=0`），`pass=2 fail=0 skip=5`（当时五项） |
| 2026-11-08 | 电脑，探针三架构构建 x64、arm64、x86 | 三次退出码 0，`warnings=0`，机器类型 X64、ARM64、X86 |
| 2026-11-08 | 电脑，`-warp -tile -fl 11_1`，x64 与 x86 | 十一项全 PASS，`pass=13 fail=0 skip=0`，`fl=11_1`；`tile_caps` 的纹理块形状 128×128×1、28 块，`tile_mips` 的 WARP 打包信息为 `packed_mips=0`、10 个标准 mip |
| 2026-11-08 | 电脑，`-warp -opt -tile -fl 11_1` 与 `-warp -rep -fmt -f111 -fl 11_1` | 前者为 `pass=24 fail=0 skip=0`；后者为 `pass=20 fail=0 skip=0`，不受 `-tile` 改动影响 |
| 2026-11-08 | 电脑，软件屏 `-swdll <x64 产物> -tile -fl 11_1`（`head=6692a968`、`dirty=0`） | 产物未上报平铺档，十一项 SKIP（`dut TiledResourcesTier=0`），`pass=2 fail=0 skip=11` |
| 2026-11-09 | 电脑，`-warp -opt -fl 11_1`，x64 | 二十项全 PASS，`pass=22 fail=0 skip=0 exit=0 fl=11_1`；新加的 `opt_culldist`、`opt_clip_psread`、`opt_vp_unset` 与期望图和 WARP 逐像素相同，`-only` 这三项为 `pass=5 fail=0 skip=0` |
| 2026-11-09 | 电脑，探针构建 x64、arm64 | 两次退出码 0，`warnings=0`，机器类型 X64、ARM64 |
| 2026-11-10 | 电脑，`-warp -opt -fl 11_1`，x64（`fix.vprt7`，二十二项） | 二十二项全 PASS，`pass=24 fail=0 skip=0 exit=0 fl=11_1`；新加的 `opt_clip_tess_cp`、`opt_clip_psread1` 与期望图和 WARP 逐像素相同，`-only` 各自为 `pass=3 fail=0 skip=0`。`-warp -opt -tile -fl 11_1` 为 `pass=35 fail=0 skip=0` |
| 2026-11-10 | 开发板，30.0.1110.148，`-opt` 三个架构 | 二十二项全 PASS，`pass=24 fail=0 skip=0`；`opt_vp_unset`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1` 三个架构各单跑一次都 `pass=3 fail=0`，用户态驱动日志没有 `shader create failed` 与 `Assertion failed`；`d11-opt-regress.ps1` `RESULT: PASS (0 failed step(s))` |
| 2026-11-15 | 电脑，`-warp -opt -only opt_clip_ps_partial,opt_clip_psread1,opt_clip_psread`，x64 | 三项全 PASS，`RESULT pass=5 fail=0 skip=0 exit=0 fl=11_1 ref=WARP`：WARP 对两种只含 `SV_ClipDistance1` 的像素着色器输入签名都建出管线，按寄存器号读到上游同号寄存器的值（(200,220) 与 `COLOR0` 的 (64,128)）。本机没有 D3D11 调试层（`d3d11_3SDKLayers.dll` 不在），调试层的链接检查没有运行 |
| 2026-11-15 | 电脑，`-warp -opt -only opt_clip_gs_read,opt_clip_ps_partial`，x64 | 两项全 PASS，`RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1 ref=WARP`：WARP 对三种几何着色器输入签名（完整上游接口、只含 `SV_ClipDistance1` 且在 `v3`、只含 `SV_ClipDistance1` 且排在 `v1`）都建出管线，按寄存器号读到上游同号寄存器的值。本机没有 D3D11 调试层 |
| 2026-11-20 | 开发板，包 30.0.1120.4，ARM64，`-f111 -only uavs_gs,uavs_gs_ret,uavs_gs_ret_idx,uavs_gs_ret_ind -fl 11_1` 连跑两次 | 两次都 `RESULT pass=6 fail=0 skip=0 exit=0 fl=11_1`；内核日志页错误、超时与复位 0 行 |
