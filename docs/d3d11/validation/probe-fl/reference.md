# 上报与格式子测试的输出行与能力字段

`-rep` 打印的建设备结果、七类能力结构的字段说明，`-fmt` 的格式支持位、纹理初值、输出行与期望值，`-f111` 两组的数据布局、输出行与期望值，`-opt` 二十四项子测试的输出行、字段期望值与图样，以及 `-tile` 十一项的数据布局、输出行与期望值。判据与 SKIP 规则见 [README.md](README.md)。

- 文档号：`D11-VAL-PFL`。

## rep_levels 的输出行

每次建设备打一行，两侧各八行：

```
    rep_levels dut single 11_1                    hr=0x00000000 fl=11_1
    rep_levels dut {11_1, 11_0, 10_1, 10_0}       hr=0x00000000 fl=11_1
    rep_levels ref {10_1}                         hr=0x00000000 fl=10_1
```

| 列 | 含义 |
|---|---|
| `dut` / `ref` | 被测设备 / WARP 参照设备 |
| `single <等级>` | 只请求这一个等级建设备 |
| `{<等级>, …}` | 按这个等级列表建设备（列表按从高到低写） |
| `hr=` | `D3D11CreateDevice` 的返回值，原样打印 |
| `fl=` | 运行时给的等级；设备没建成时是 `none` |

等级值来自头文件：10_0 为 `0xa000`、10_1 为 `0xa100`、11_0 为 `0xb000`、11_1 为 `0xb100` `[SDK: um/d3dcommon.h:96-108]`。

`pFeatureLevels` 给一个数组时，运行时按数组里可支持的最高一档建设备 `[SDK: um/d3d11.h:15074-15084]`。因此判据写成"列表建出的等级等于成员里单档建出的最高一档"：这条规则不依赖驱动报到哪一档，驱动改档后同一判据仍然成立。只请求一个不支持的等级时 `D3D11CreateDevice` 失败，返回码原样打印；它与"列表能建成"并不矛盾。

## rep_options 的输出行

每类结构一到四行，两边各一遍：

```
    rep_options dut fl=11_1
    rep_options dut D3D11_OPTIONS OutputMergerLogicOp=1 UAVOnlyRenderingForcedSampleCount=1 DiscardAPIsSeenByDriver=1 FlagsForUpdateAndCopySeenByDriver=1
    rep_options dut THREADING DriverConcurrentCreates=1 DriverCommandLists=0
    rep_options dut D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
```

查询失败的类打一行 `query failed hr=<返回码>`，不打印该类的字段。第一个 `fl=` 是该设备实际获得的等级。

## D3D11_OPTIONS 的 14 个字段

`D3D11_FEATURE_DATA_D3D11_OPTIONS` 的字段按头文件的次序 `[SDK: um/d3d11.h:7589-7605]`：

| 字段 | 含义 |
|---|---|
| `OutputMergerLogicOp` | 输出合并阶段支持逻辑运算 |
| `UAVOnlyRenderingForcedSampleCount` | 只绑可读写资源的绘制支持强制采样数 |
| `DiscardAPIsSeenByDriver` | 驱动见过 `DiscardResource` 与 `DiscardView` |
| `FlagsForUpdateAndCopySeenByDriver` | 驱动见过 `UpdateSubresource` 与 `CopySubresourceRegion` 的 CPU 可写标志 |
| `ClearView` | 11.1 的 `ClearView` 可用 |
| `CopyWithOverlap` | 允许源与目标重叠的复制 |
| `ConstantBufferPartialUpdate` | 常量缓冲的部分更新 |
| `ConstantBufferOffsetting` | 常量缓冲的偏移绑定 |
| `MapNoOverwriteOnDynamicConstantBuffer` | 动态常量缓冲可用 `MAP_WRITE_NO_OVERWRITE` |
| `MapNoOverwriteOnDynamicBufferSRV` | 动态缓冲的着色器资源视图可用 `MAP_WRITE_NO_OVERWRITE` |
| `MultisampleRTVWithForcedSampleCountOne` | 多重采样渲染目标上可用 `ForcedSampleCount=1` |
| `SAD4ShaderInstructions` | 着色器有 `msad4` 一类指令 |
| `ExtendedDoublesShaderInstructions` | 双精度着色器指令（本项目的驱动不报双精度） |
| `ExtendedResourceSharing` | 扩展的资源共享 |

只有 `OutputMergerLogicOp` 由驱动应答：DDI 的选项结构 `D3D11_1DDI_D3D11_OPTIONS_DATA` 只有逻辑运算与调试二进制两项 `[SDK: um/d3d10umddi.h:7332-7337]`。其余字段由运行时按 DDI 接口版本、功能等级与着色器能力填，驱动改不了；完整来源表见[D3D11.1 接口的参考](../../../d3d-umd/loading/d3d11-1/reference.md#应用看到的%20D3D11%20选项由谁填)。

11.1 的设备要求下面八项为真，这是 `rep_options` 在被测侧 11_1 设备上的判据：`OutputMergerLogicOp`、`UAVOnlyRenderingForcedSampleCount`、`ClearView`、`ConstantBufferPartialUpdate`、`ConstantBufferOffsetting`、`MapNoOverwriteOnDynamicConstantBuffer`、`MapNoOverwriteOnDynamicBufferSRV`、`MultisampleRTVWithForcedSampleCountOne`。依据是功能等级表对 11_1 硬件的要求 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-devices-downlevel-intro]`。

## 其余六类结构与打印含义

| 结构 | 打印的字段 | 含义 |
|---|---|---|
| `D3D11_FEATURE_DATA_THREADING` | `DriverConcurrentCreates`、`DriverCommandLists` | 驱动支持并发创建、支持命令列表 `[SDK: um/d3d11.h:7547-7552]` |
| `D3D11_FEATURE_DATA_DOUBLES` | `DoublePrecisionFloatShaderOps` | 着色器支持双精度 `[SDK: um/d3d11.h:7554-7557]` |
| `D3D11_FEATURE_DATA_D3D10_X_HARDWARE_OPTIONS` | `ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x` | 10_x 档带计算与原始/结构化缓冲 `[SDK: um/d3d11.h:7570-7574]` |
| `D3D11_FEATURE_DATA_ARCHITECTURE_INFO` | `TileBasedDeferredRenderer` | 分块延迟渲染器 `[SDK: um/d3d11.h:7607-7610]` |
| `D3D11_FEATURE_DATA_SHADER_MIN_PRECISION_SUPPORT` | `PixelShaderMinPrecision`、`AllOtherShaderStagesMinPrecision` | 各阶段最低精度，按位：`0x1` 10 位、`0x2` 16 位 `[SDK: um/d3d11.h:7628-7633]` |
| `D3D11_FEATURE_DATA_D3D11_OPTIONS1` | `TiledResourcesTier`、`MinMaxFiltering`、`ClearViewAlsoSupportsDepthOnlyFormats`、`MapOnDefaultBuffers` | 平铺资源档（0～3）、最小值与最大值过滤、`ClearView` 收只深度格式、`DEFAULT` 缓冲可直接 `Map` `[SDK: um/d3d11.h:7644-7650]` |

这些字段只打印，不作判据：它们要么取决于运行时的选择，要么属于当前阶段未实现的可选能力。

## WARP 11_1 的取值

电脑实测，`fl11probe -warp -rep -fl 11_1` 的两侧取值相同：

| 结构 | 取值 |
|---|---|
| `D3D11_OPTIONS` 的八项必需字段 | 全为 1 |
| `D3D11_OPTIONS` 的其余六项 | `DiscardAPIsSeenByDriver=1`、`FlagsForUpdateAndCopySeenByDriver=1`、`CopyWithOverlap=1`、`ExtendedResourceSharing=1`、`SAD4ShaderInstructions=1`、`ExtendedDoublesShaderInstructions=1` |
| `THREADING` | `DriverConcurrentCreates=1`、`DriverCommandLists=0` |
| `DOUBLES` | `1` |
| `D3D10_X_HARDWARE_OPTIONS` | `1` |
| `ARCHITECTURE_INFO` | `0` |
| `SHADER_MIN_PRECISION_SUPPORT` | 两个字段都是 `0x3`（10 位与 16 位） |
| `D3D11_OPTIONS1` | `TiledResourcesTier=2`、`MinMaxFiltering=1`、`ClearViewAlsoSupportsDepthOnlyFormats=1`、`MapOnDefaultBuffers=1` |

这份取值是与本项目设备对照的参照：同一运行时下按功能等级与接口版本能给出的上限。

## opt 子测试的输出行与期望值

### opt_caps 的输出行

每类结构一到两行，两边各一遍；接口档在被测侧另打一行：

```text
    opt_caps dut fl=11_1
    opt_caps dut D3D11_OPTIONS1 TiledResourcesTier=2 MinMaxFiltering=1 ClearViewAlsoSupportsDepthOnlyFormats=1 MapOnDefaultBuffers=1
    opt_caps dut D3D11_OPTIONS2 PSSpecifiedStencilRefSupported=1 TypedUAVLoadAdditionalFormats=1 ROVsSupported=1 ConservativeRasterizationTier=3
    opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=3 MapOnDefaultTextures=1 StandardSwizzle=1 UnifiedMemoryArchitecture=1
    opt_caps dut D3D11_OPTIONS3 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=1
    opt_caps dut SHADER_CACHE SupportFlags=0x00000000
    opt_caps dut MARKER_SUPPORT Profile=1
    opt_caps dut GPU_VIRTUAL_ADDRESS_SUPPORT MaxGPUVirtualAddressBitsPerResource=32 MaxGPUVirtualAddressBitsPerProcess=47
    opt_caps dut interface=>=0x000b0011 (inferred; RK_UMD_DDI unset)
```

查询失败的结构打一行 `query failed hr=<返回码>`，不打印该结构的字段。接口档行有两种形式：设了有效的 `RK_UMD_DDI` 时写 `interface=0x<版本> (RK_UMD_DDI=<取值>)`，否则写 `interface=<下界> (inferred; RK_UMD_DDI unset)` 或 `… is not a valid value`。

字段不等的判据行把各处不等串起来：

```text
TEST opt_caps           FAIL MapOnDefaultBuffers got=0 want=1; MaxGPUVirtualAddressBitsPerResource got=0 want=40
```

### opt_caps 的字段与期望值

| 结构 | 字段 | 期望值 |
|---|---|---|
| `D3D11_OPTIONS1` | `TiledResourcesTier` | `D3D11_OPTIONS2.TiledResourcesTier` 夹到 2；档由驱动回答，探针不钉死 0 或 1 |
| | `MinMaxFiltering` | 档为 2 以上时 1，否则 0 |
| | `ClearViewAlsoSupportsDepthOnlyFormats` | 档为 1 以上时 1，否则 0 |
| | `MapOnDefaultBuffers` | 接口档 1.3 以上为 1，否则 0 |
| `D3D11_OPTIONS2` | `PSSpecifiedStencilRefSupported` | 接口档 2.0 以上且功能等级 11_1 时为 1 |
| | `TypedUAVLoadAdditionalFormats` | 接口档 2.0 以上为 1 |
| | `ROVsSupported` | 0（本项目不报光栅化有序视图） |
| | `ConservativeRasterizationTier` | 0（本项目不报保守光栅化） |
| | `TiledResourcesTier` | 原始平铺档，见上 |
| | `MapOnDefaultTextures` | 接口档 2.0 以上为 1 |
| | `StandardSwizzle` | 0（本项目不报标准交错布局） |
| | `UnifiedMemoryArchitecture` | 接口档 2.0 以上为 1 |
| `D3D11_OPTIONS3` | `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` | 接口档 2.0 以上且功能等级 11_1 时为 1 |
| `SHADER_CACHE` | `SupportFlags` | 接口档 2.2 以上为 `D3D11_SHADER_CACHE_SUPPORT_AUTOMATIC_INPROC_CACHE`，否则 0 |
| `MARKER_SUPPORT` | `Profile` | 0（本项目不支持时间戳标记） |
| `GPU_VIRTUAL_ADDRESS_SUPPORT` | `MaxGPUVirtualAddressBitsPerResource`、`MaxGPUVirtualAddressBitsPerProcess` | 接口档 2.0 以上都为 40；1.1 与 1.3 接口档实测均为 38（运行时不查询类型 153） |

接口档的判定次序：`RK_UMD_DDI` 取 `111`、`13`、`20`、`21`、`22`、`26` 之一时按取值；否则看字段推断下界，见 [README.md](README.md) 的"-opt 的二十四项子测试"。

### WARP 11_1 上的取值

电脑实测，`fl11probe -warp -opt -fl 11_1` 的两侧取值相同：

| 结构 | 取值 |
|---|---|
| `D3D11_OPTIONS1` | `TiledResourcesTier=2`、`MinMaxFiltering=1`、`ClearViewAlsoSupportsDepthOnlyFormats=1`、`MapOnDefaultBuffers=1` |
| `D3D11_OPTIONS2` | `PSSpecifiedStencilRefSupported=1`、`TypedUAVLoadAdditionalFormats=1`、`ROVsSupported=1`、`ConservativeRasterizationTier=3`、`TiledResourcesTier=3`、`MapOnDefaultTextures=1`、`StandardSwizzle=1`、`UnifiedMemoryArchitecture=1` |
| `D3D11_OPTIONS3` | `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=1` |
| `SHADER_CACHE` | `SupportFlags=0` |
| `MARKER_SUPPORT` | `Profile=1` |
| `GPU_VIRTUAL_ADDRESS_SUPPORT` | 每资源 32 位、每进程 47 位（x64）；x86 为 31/31 |

WARP 不是本项目设备，`opt_caps` 只打印上述取值，不做字段核对，判据行是 `PASS dut is not the project device, printed only`。

### opt_map_buf 的数据与输出行

- 输入缓冲是 32 个 `R32_UINT` 元素，绑定 `D3D11_BIND_SHADER_RESOURCE`、CPU 访问写；输出缓冲同为 32 个元素，绑定 `D3D11_BIND_UNORDERED_ACCESS`、CPU 访问读。两个缓冲都 `D3D11_USAGE_DEFAULT`、`MiscFlags=0`。
- 输入的初值 `0x01010101×(i+1)+0xDEADBEEF`；计算着色器按 `out[i] = in[i] ^ 0x9E3779B9` 写输出，派发 32 个线程。
- Map 写输入、`Dispatch`、Map 读输出；读回按逐字节与 CPU 期望值比，再与参照侧比。
- PASS 行：`default buffer map write -> CS read/write -> map read, 128 bytes identical`。
- 不一致时的细节：`dut vs expected word <下标>: got 0x<实际> want 0x<期望>` 或 `dut vs ref word <下标>: …`；失败写 `dut <步骤> failed hr=<返回码>`。
- 软件屏（`-swdll`）上判据行写 `SKIP software screen Map(READ) does not see compute UAV writes; judged on panfrost`，逐位比对不运行；上板由 panfrost 判。

### opt_map_tex 的数据与输出行

- 纹理 16×16 `R8G8B8A8_UNORM`，`D3D11_TEXTURE_LAYOUT_ROW_MAJOR`、`D3D11_USAGE_DEFAULT`、CPU 访问读写、绑定标志为 0。`Map` 写时按 `RowPitch` 逐行写 64 字节；写入的图样是 R `(13x+7y+5)&0xFF`、G `(0xA5^(0x10x))&0xFF`、B `(37y+5x)&0xFF`、A `0xFF`。
- 采样经一份 `D3D11_BIND_SHADER_RESOURCE` 的副本：`CopyResource` 后以 16×16 线程、点采样、像素中心 UV 读每个纹素，换算回 8 位码写进 256 个 `uint4` 的结构化缓冲。
- 最后 `Map` 读原纹理，按 `RowPitch` 逐行压实；判据是与写入图样、采样结果及参照侧逐字节相同。`RowPitch` 小于 `宽×4` 时记 FAIL。
- PASS 行：`ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical`；参照侧不可用时末段是 `dut only; ref <原因>`。
- 这套做法沿用运行时的实测限制：带 CPU 访问标志的默认纹理在电脑上只有 `BindFlags=0` 能建，任一绑定标志都回 `E_INVALIDARG`。见 [README.md](README.md) 的"-opt 的二十四项子测试"。

### opt_sref 的数据与输出行

- 渲染目标 64×64 `R8G8B8A8_UNORM`，深度模板 64×64 `D24_UNORM_S8_UINT`；两遍都关深度测试，视口覆盖整张目标。
- 清屏色为不透明黑 0/0/0/1，模板清成 0。第一遍用 `ps_5_0` 写 `SV_StencilRef=90`，模板状态是 `ALWAYS` + `REPLACE`，只画左半幅（`SV_VertexID` 出的两个三角形，x 从 −1 到 0），颜色 (0.25, 0.75, 0, 1)。第二遍画全屏三角，模板状态是 `EQUAL`、参考值 90、`KEEP`，颜色 (0.75, 0.25, 0.5, 1)。
- 期望图：左 32 列是第二遍的颜色（0xBF、0x40、0x80、0xFF），右 32 列是清屏黑（0x00、0x00、0x00、0xFF）。左侧 32 列的像素中心 x 都是负值，右侧都是正值，分界线上没有像素中心。
- PASS 行：`ps_5_0 write SV_StencilRef=90 -> REPLACE -> EQUAL test, 16384 bytes match expected`；参照侧没有运行成功时末段是 `dut only; ref <步骤> failed hr=<返回码>`。
- 不一致时的细节：`dut vs expected pixel <下标>: got 0x<实际> want 0x<期望>` 或 `dut vs ref pixel <下标>: …`；失败写 `dut <步骤> failed hr=<返回码>`。

### opt_tuav_set 与 opt_tuav_opt 的数据与输出行

- 每张纹理 8×8、单 mip、单采样，绑定 `D3D11_BIND_UNORDERED_ACCESS`，初值由 `opt_tuav_init` 按格式的原始布局写进 `CreateTexture2D` 的初值。
- 计算着色器用 `RWTexture2D<元素类型>` 读每个纹素，并按分量数写进 64 个 `uint4` 的结构化缓冲（步长 16 字节）。输出统一成 `uint4`：float 格式写值本身的位样（`asuint`），uint / sint 写整数（sint 按补码），UNORM / SNORM 乘满量程、四舍五入回整数码，缺的分量补 0。
- 初值与期望值：每个纹素的每个分量按 `(纹素×3 + 分量×5) & 3` 取四种值之一。float 取 0、1、2、−1（`R11G11B10_FLOAT` 无符号，取 0、1、2、0.5）；uint 取 0、满量程、1、满量程−1；sint 取 0、有符号满量程、−1、−有符号满量程；UNORM / SNORM 取 0、满量程、1、满量程−1（SNORM 的负值取 −满量程）。这些值都能在对应格式里精确表示，CPU 期望值与设备读回逐位相同。
- 40 个格式的清单、分量数与位宽见 `mesa/tests/fl11probe/fl11probe_opt.h` 的 `g_opt_tuav_fmts`：前 15 个是 `opt_tuav_set` 的附加格式，其余 25 个由 `opt_tuav_opt` 逐个查询。`A8_UNORM` 的 typed load 按 `(0,0,0,A)` 映射；`RWTexture2D<float4>` 读取 `.w`（A 通道），写到输出 `uint4.x`，与 8 位 CPU 期望码比对。
- `opt_tuav_set` 的 PASS 行：`<15> grouped formats match expected, <n> also compared with ref`。`opt_tuav_opt` 每查一个格式打一行位表，PASS 行写 `n optional formats with UAV_TYPED_LOAD compared, bit tables printed`：

  ```text
      opt_tuav_opt R16G16B16A16_UNORM     dut=0x000006c0 ref=0x000006c0
      opt_tuav_opt A8_UNORM               dut=0x000006c0 ref=0x000006c0
  TEST opt_tuav_opt       PASS 25 optional formats with UAV_TYPED_LOAD compared, bit tables printed
  ```

  位值按 `D3D11_FORMAT_SUPPORT2`：`0x40` = `UAV_TYPED_LOAD`，`0x80` = `UAV_TYPED_STORE`，`0x400` = `SHAREABLE`，`0x100000` = `DISPLAYABLE`；R32 的几个格式另带原子位。
- 不一致时的细节：`<格式名>: dut vs expected word <下标>: got 0x<实际> want 0x<期望>` 或 `<格式名>: dut vs ref word <下标>: …`。被测侧读不回来时写 `<格式名>: dut reports UAV_TYPED_LOAD but <步骤> failed hr=<返回码>`。参照侧某个格式读不回来时打 `NOTE: … ref not run: <步骤> failed hr=<返回码>`，该格式只与 CPU 期望值比。
- 位表里的 `dut=0` / `ref=0` 表示该侧不报任何 `FORMAT_SUPPORT2` 位；运行时按 11_0 的格式表回答这些位，不读驱动 DDI 的 `UAV_WRITES` / `UAV_READS`。两边都报 `UAV_TYPED_LOAD` 的格式才做读回比对。
- 软件屏（`-swdll`）上只打印格式清单与位表，`opt_tuav_set` 的判据行写 `SKIP software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value`，`opt_tuav_opt` 的判据行在同句末加 `; <n> bit tables printed`；逐位比对不运行，上板由 panfrost 判。

### opt_vpidx_one、opt_clipdist、opt_vp16、opt_rtidx_*、opt_vprt_*、opt_vp16_ds、opt_culldist、opt_clip_psread、opt_clip_tess_cp、opt_clip_psread1、opt_vp_unset 的数据与输出行

- 每项在自己的绘制里设齐状态，画完解绑，不依赖先后：光栅化状态是实心填充、不剔除、开深度裁剪，只有 `opt_vp16` 与 `opt_vp16_ds` 开裁剪框并设 16 个裁剪框；`opt_vpidx_one`、`opt_rtidx_*`、`opt_culldist`、`opt_clip_psread` 与 `opt_clip_psread1` 设一个铺满目标的视口，`opt_clip_tess_cp` 同设一个铺满目标的视口（细分绘制），`opt_vp16`、`opt_vprt_*` 与 `opt_vp16_ds` 设 16 个视口，`opt_clipdist` 先设一个、再设 16 个，`opt_vp_unset` 设 4 个；不绑深度模板视图，混合与深度模板状态取缺省值；渲染目标绑好后先清屏再画。画完解绑渲染目标与各阶段着色器，光栅化状态复位为缺省值。`-only` 任选其中几项的结果与整组运行相同。
- 整组运行的次序是 `opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16`，再是 `opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube`、`opt_vprt_vs`、`opt_vprt_ds`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1` 与 `opt_vp_unset`。`opt_vp_unset` 之前换一对新建的被测与参照设备（`opt_dev_fresh`，与设备移除后的换法相同：同一适配器、同一等级、同一建法），它在新设备上运行；新设备无法创建时打 `opt_device <dut|ref>: new <dut|ref> device before opt_vp_unset failed hr=<返回码> fl=<等级> adapter=<kept|none|n/a>, opt_vp_unset runs on the current device`，换成功不打行。panfrost 的活动视口个数只增不减，`opt_vp16` 之后的各项都按多视口的着色器变体画：排在它之前的三项在整组运行与 `-only` 时都走单视口的变体（`opt_clipdist` 的单视口三遍在它自己的多视口三遍之前），排在它之后的 `opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube` 的单视口路径只在 `-only` 不带 `opt_vp16` 时覆盖。两种运行覆盖的驱动路径与板上判据见 [vp-rt-index 的测试](../../optional/vp-rt-index/testing.md)。
- 渲染目标统一是 `R8G8B8A8_UNORM`、单 mip、单采样、`D3D11_BIND_RENDER_TARGET`。整组视图按二维数组建：分层用例的二维数组 `ArraySize` 为层数；立方用例的资源带 `D3D11_RESOURCE_MISC_TEXTURECUBE`、`ArraySize=6`，视图仍是 `ArraySize=6` 的二维数组视图（D3D11 没有立方类型的渲染目标视图）。
- 颜色由实例号或层号的固定算式给出：R=`16+(id×37) mod 200`、G=`32+(id×83) mod 190`、B=`64+(id×29) mod 160`、A=255；清屏色是不透明黑。CPU 期望图用同一套算式，因此"两边都没画"不会被判为通过。
- `opt_vp16`：目标 128×128，16 个视口按 4×4 排列，第 i 个的左上角是 `(col×32+1+(i mod 3), row×32+1+((i/3) mod 3))`，宽 `28−(i mod 2)`，高 `28−((i/2) mod 2)`；裁剪框是 `(左上各再缩进 1～2, 右下各缩进 1)`。第一遍 `DrawInstanced(3,16)`，几何着色器把实例号写进 `SV_ViewportArrayIndex`；第二遍换成固定写 16 的几何着色器、画一个实例。期望图按 0～15 的裁剪框各涂一次，最后把第 0 个格子涂成实例 16 的颜色。
- `opt_vprt_*`：目标 64×64、16 层；16 个视口在 4×4 个 16×16 的格子里，每个是 12×12，左上角按格子的位置与序号 x、y 各缩进 1 或 2 像素。第 i 个实例写层号 i 与视口号 15−i，因此第 i 层只有第 15−i 个格子有颜色。着色器只写一个下标的绘制对不上期望图。
- `opt_rtidx_gs`：目标 16×16。16 层阶段画 16 个实例，层号取实例号，每层整幅涂色；256 层阶段画两个实例，几何着色器把实例 0 写第 0 层、其余写第 255 层，读回第 0、1、255 层。`SV_InstanceID` 从 0 起，`StartInstanceLocation` 只影响按实例读取顶点缓冲，首尾两层因此用着色器映射，不用起始实例参数。
- `opt_rtidx_cube`：9 层二维数组（跨过每 8 层一个 tiler 描述符的分界）与 6 面立方，各画与层数相同的实例，层号取实例号，每层整幅涂色。
- `opt_rtidx_ir`：目标 64×64；单层阶段提交 30000 个全屏三角形，9 层阶段提交 270000 个三角形，几何着色器以 `SV_InstanceID / 30000` 写层号。9 层批跨过每 8 层一个 tiler 描述符的分界，逐层读回 64×64 全幅。
- `opt_vprt_ds`：外壳着色器输出三个控制点、三角形域与全 1 的细分因子；域着色器按 `SV_DomainLocation` 插值出全屏三角，并同时写 `SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex`。外壳或域着色器建不成时整项 SKIP。
- `opt_vpidx_one`：目标 16×16、单层、一个视口，画一个实例的全屏三角，分两段。第一段由顶点着色器、第二段由几何着色器写 `SV_ViewportArrayIndex`（取实例号，值为 0），同时输出两个普通 varying：`o1` 为 `(64,128,192,255)/255`，`o2` 为 `(200,40,100,255)/255`。像素着色器不读视口号，输出 `(o1.x, o2.y, o1.z, 1)`，整幅期望 `(64,40,192,255)`；普通 varying 整体错开一槽时 G 读成 128，R、B 读成没写过的内容。顶点着色器那一段要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1，不满足时只运行几何着色器那一段。
- `opt_rtidx_psread`：目标 16×16、9 层二维数组、一个视口，画 9 个实例。第一段几何着色器按实例号写 `SV_RenderTargetArrayIndex`（与 `opt_rtidx_gs` 的 16 层阶段同一个几何着色器），第二段顶点着色器写同样的下标。像素着色器读 `SV_RenderTargetArrayIndex` 与 `COLOR0`，输出 `(颜色.R, 颜色.G, (40+13×层号)/255, 1)`：第 l 层的 R、G 按层号 l 的颜色算式，B 为 `40+13×l`。9 层跨过每 8 层一个 tiler 描述符的分界，第 8 层在第二个描述符里的层内序号是 0，像素着色器读到的仍应是 8。顶点着色器那一段的前提同上。
- `opt_clipdist`：目标 16×16、单层，画一个实例。两个普通 varying 与 `opt_vpidx_one` 相同，像素着色器同为 `opt_ps_ab`，只读这两个 varying。裁剪距离是 `float2 SV_ClipDistance0`，取 `(x+0.5, 0.5−y)`（x、y 是 NDC 位置）：左边 4 列与上边 4 行被裁掉，裁剪边落在像素边界上。期望图：x ≥ 4 且 y ≥ 4 的像素是 `(64,40,192,255)`，其余是清屏黑。六遍依次是一个视口的顶点着色器（全屏三角）、几何着色器（按顶点位置写裁剪距离）、域着色器（三个控制点、全 1 的细分因子、按插值出的位置写裁剪距离），再按 16 个视口各运行一遍；16 个视口里 0 号铺满目标，其余 15 个是 4×4 的小格，着色器不写视口号。外壳或域着色器建不成时只跳过域那两遍。
- `opt_vp16_ds`：目标 64×64、单层，16 个视口同 `opt_vprt_*`，16 个裁剪框在各自视口里左上缩进 1～2 像素、右下缩进 1 像素，开裁剪。顶点、外壳着色器同 `opt_vprt_ds`，域着色器只写位置与两个普通 varying（同 `opt_vpidx_one`），不写视口号；像素着色器是 `opt_ps_ab`。期望图只有 0 号裁剪框 `[2,12)×[2,12)` 是 `(64,40,192,255)`。
- `opt_culldist`：目标 16×16、单层、一个视口，`DrawInstanced(3,2)` 画两个全屏三角，分顶点着色器与几何着色器两遍。输出 `float SV_ClipDistance0`（`v.x+0.5`）与 `float2 SV_CullDistance0`，`fxc` 排成 `o3.x` 与 `o3.yz`。实例 0 的剔除距离是 `(k==0 ? 1 : −3, k==1 ? 1 : −3)`，实例 1 是 `(k==2 ? 1 : −3, −1)`（k 是顶点号）；实例 0 的两个普通 varying 同 `opt_vpidx_one`，实例 1 是 `(220,180,30,255)/255` 与 `(10,230,60,255)/255`。像素着色器是 `opt_ps_ab`。期望图：x < 4 的 4 列是清屏黑，其余是 `(64,40,192,255)`；实例 1 的第二个剔除距离三个顶点都为负，整个剔除。
- `opt_clip_psread`：目标 16×16、单层、一个视口，画一个实例的全屏三角。顶点着色器的输出与像素着色器的输入是同一个结构：`SV_Position`、`COLOR0`（同 `opt_vpidx_one` 的 `o1`）、`float4 SV_ClipDistance0` = `(40,80,120,160)/255`、`float2 SV_ClipDistance1` = `(200,220)/255`，`fxc` 排成 `o2`/`v2` 与 `o3.xy`/`v3`，像素着色器只声明 `v2.z` 与 `v3.x`。输出 `(a.x, c1.x, c0.z, 1)`，期望整幅 `(64,200,120,255)`。
- `opt_clip_tess_cp`：目标 16×16、单层、一个视口，`3_CONTROL_POINT_PATCHLIST` 画一个补丁，三角形域、整数划分、全 1 细分因子、`triangle_cw`。控制点结构是 `POSITION`（`float3`）、`COLOR0`、`COLOR1` 与 `float4 SV_ClipDistance0`（取 `(x+0.5, 0.5−y, 1, 1)`，x、y 是 NDC 位置），fxc 把裁剪距离排到 `o3`/`v3` 并把控制点阶段优化成隐式直通；域着色器按 `SV_DomainLocation` 插值位置与裁剪距离后写出。像素着色器是 `opt_ps_ab`，只读两个普通 varying。期望图与 `opt_clipdist` 的单视口一遍相同：x ≥ 4 且 y ≥ 4 是 `(64,40,192,255)`，其余清屏黑。外壳或域着色器建不成记 FAIL（细节 `dut CreateHullShader/CreateDomainShader failed hr=<返回码>`），不降级。
- `opt_clip_psread1`：目标 16×16、单层、一个视口，画一个实例的全屏三角。顶点着色器与 `opt_clip_psread` 同一份；像素着色器的输入类型保持完整结构（签名含 `v2`、`v3` 两条裁剪条目），指令只读 `c1`，`fxc` 只声明 `dcl_input_ps_siv linear v3.xy, clip_distance`。输出 `(c1.x, c1.y, 120/255, 1)`，期望整幅 `(200,220,120,255)`。
- `opt_clip_ps_partial`：目标与绘制同 `opt_clip_psread1`，顶点着色器同一份（`o0` 位置、`o1` `COLOR0`、`o2` `SV_ClipDistance0`、`o3.xy` `SV_ClipDistance1`）。两个像素着色器依次画：`hole` 的输入结构是位置、`COLOR0`、`TEXCOORD7`、`SV_ClipDistance1`（`v3.xy`），期望 `(200,220,120,255)`；`pack` 的输入结构只有位置与 `SV_ClipDistance1`（`v1.xy`），期望 `(64,128,120,255)`。期望按功能规范 4.4.3.2 节的寄存器直接对接求。两次都相同才 PASS，第一次不同就不画第二次。PASS 行 `PS input signatures holding only SV_ClipDistance1 read by register: v3 after a TEXCOORD7 hole reads o3 (200,220), v1 reads o1 COLOR0 (64,128), 256 pixels each match expected and reference, tolerance 1`。
- `opt_clip_gs_read`：目标与绘制同 `opt_clip_psread1`，顶点着色器同一份。三个几何着色器（`maxvertexcount(3)`，按三个输入顶点原样发出三角形，输出位置与 `COLOR0`）依次画，像素着色器 `opt_ps_clipread_col` 输出 `COLOR0`：`full` 的输入结构就是上游接口 `V`，`COLOR0` 写 `(c1.x, c1.y, c0.z, 1)`，期望 `(200,220,120,255)`；`hole` 的输入结构是位置、`COLOR0`、`TEXCOORD7`、`SV_ClipDistance1`（`v3.xy`），`COLOR0` 写 `(c1.x, c1.y, 120/255, 1)`，期望 `(200,220,120,255)`；`pack` 的输入结构只有位置与 `SV_ClipDistance1`（`v1.xy`），期望 `(64,128,120,255)`。期望按功能规范 4.4.3.2 节的寄存器直接对接求。三次都相同才 PASS，前一次不同就不画后面的。PASS 行 `GS reads upstream SV_ClipDistance by register: full interface (200,220,120), v3 after a TEXCOORD7 hole reads o3 (200,220), v1 reads o1 COLOR0 (64,128), 256 pixels each match expected and reference, tolerance 1`。
- `opt_vp_unset`：目标 64×64、单层，设 4 个视口（`opt_vprt_*` 的 0～3 号格子），不开裁剪框，`DrawInstanced(3,7)`。顶点着色器同 `opt_vp16`，几何着色器按实例号查表写视口号 `0, 4, 1, 8, 2, 15, 3`，`COLOR0` 是实例号的颜色算式，像素着色器是 `opt_ps`。期望图：0～3 号格子依次是实例 0、2、4、6 的颜色，其余清屏黑。
- PASS 行：`opt_vpidx_one` 为 `one viewport, VS and GS write SV_ViewportArrayIndex=0 with two generic varyings, 256 pixels match per stage, tolerance 1`；`opt_rtidx_psread` 为 `GS and VS write SV_RenderTargetArrayIndex, PS reads it with a generic varying, 9 layers match per layer, tolerance 1`。顶点着色器那一段没有运行时，PASS 行只写几何着色器，句末加 `; VS stage not run: <原因>`，原因与 `opt_vprt_*` 的 SKIP 细节相同。`opt_vp16` 为 `16 viewports/scissors, GS instance 16 out of range uses viewport 0, 65536 bytes match`；`opt_rtidx_gs` 为 `16 layers and 256 layers (first/last) match per layer, tolerance 1`；`opt_rtidx_ir` 为 `one layer and 9-layer incremental-rendering stress batch, 30000 triangles per layer, tolerance 1`；`opt_rtidx_cube` 为 `9-layer array and 6-face cube match per layer, tolerance 1`；`opt_vprt_vs`、`opt_vprt_ds` 为 `<阶段> writes viewport and render target array index, 16 layers match per layer`；`opt_clipdist` 为 `VS, GS and DS write SV_ClipDistance (left and top quarter clipped) with two generic varyings, PS reads the varyings only; 1 and 16 viewports, 256 pixels match per pass, tolerance 1`，域着色器那两遍没有运行时改为 `VS and GS write SV_ClipDistance with two generic varyings, 1 and 16 viewports, 256 pixels match per pass; DS passes not run: <原因>`；`opt_vp16_ds` 为 `16 viewports/scissors, DS does not write SV_ViewportArrayIndex: viewport and scissor 0 used, two generic varyings, 4096 pixels match, tolerance 1`；`opt_culldist` 为 `VS and GS write two SV_CullDistance and one SV_ClipDistance: the primitive whose second distance is negative at all vertices is culled, the mixed one is drawn unclipped, 256 pixels match per pass, tolerance 1`；`opt_clip_psread` 为 `VS writes SV_ClipDistance0 (float4) and SV_ClipDistance1 (float2), PS reads c0.z, c1.x and a generic varying, 256 pixels match, tolerance 1`；`opt_clip_tess_cp` 为 `VS writes SV_ClipDistance0 after generic outputs, HS passes it through control points, DS interpolates and writes it, left/top edges are clipped, 256 pixels match, tolerance 1`；`opt_clip_psread1` 为 `PS reads only SV_ClipDistance1 from the full upstream interface and outputs (c1.x,c1.y,120/255), 256 pixels match expected and reference, tolerance 1`；`opt_vp_unset` 为 `4 viewports set, GS writes viewport index 0-3 and 4/8/15: indices without a set viewport draw nothing, 4096 pixels match, tolerance 1`；`opt_vprt_oor` 见下一节。
- 不一致时的细节：`layer <层号> vs expected pixel <下标>: got 0x<实际> want 0x<期望>` 或 `layer <层号> vs ref pixel <下标>: …`；`pixel` 是层内像素线性下标，`got`、`want` 是首个不符通道的单个字节，不是完整 RGBA。`opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube` 的细节前另有 `16 layers:`、`256 layers:`、`one layer:`、`nine layers:`、`9 layers:`、`cube:` 之一；`opt_vpidx_one`、`opt_rtidx_psread` 与 `opt_vprt_oor` 的细节前另有 `vertex shader:` 或 `geometry shader:`；`opt_clipdist` 的细节前另有 `<阶段>, <1 或 16> viewport(s):`；`opt_culldist` 的细节前另有 `vertex shader:` 或 `geometry shader:`。被测侧建资源、绘制或读回不成功写 `dut <步骤> failed hr=<返回码>`；参照侧不成功时打 `NOTE: <项名> ref not run: <步骤> failed hr=<返回码>`。
- `opt_rtidx_ir`、`opt_rtidx_cube`、`opt_rtidx_gs`、`opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1`、`opt_vp_unset` 的每个不符层另写一行分布，位于最终 `TEST` 行之前。先与期望图比；只有期望图全部相符才与参照侧比，因此同一层不会同时写两套分布：

  ```text
      opt_rtidx_ir one layer: layer 0 vs expected: 4096/4096 pixels differ (tol 1); dut tl rgba 0x00 0x00 0x00 0xff tr rgba ... bl rgba ... br rgba ... center rgba ...; top 0x000000ff=4096
  ```

- 行中的阶段名是 `16 layers`、`256 layers`、`one layer`、`nine layers`、`9 layers`、`cube`、`vertex shader`、`geometry shader`、`16 viewports`、`4 viewports`、`<阶段>, <1 或 16> viewport(s)` 之一，层号取被读回的真实层号。`<不符像素数>/<总像素数>` 按任一 RGBA 通道与另一侧绝对差大于 1 计。五个采样点是左上 `(0,0)`、右上 `(w−1,0)`、左下 `(0,h−1)`、右下 `(w−1,h−1)` 与中心 `(w/2,h/2)`，值为被测侧四字节 RGBA。`top` 是整层被测侧实际颜色的精确直方图，按像素数取前三项，值按 `R | G<<8 | B<<16 | A<<24` 打印；不足三种实际颜色时少打印。行尾的像素数只用于说明分布，不参与 PASS/FAIL 判定。
- `opt_vprt_*` 的 SKIP 细节写 `dut` 或 `ref VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0`（查询失败时写返回码）；`opt_vprt_ds`、`opt_vp16_ds` 建不成外壳或域着色器时写 `dut CreateDomainShader failed hr=<返回码>: domain shader not buildable`（建外壳失败时步骤名是 `CreateHullShader`）。

### opt_vprt_oor 的数据与输出行

- 目标 64×64、4 层二维数组，16 个视口同 `opt_vprt_*`，不开裁剪，画 5 个实例。几何着色器那一遍：第 i 个实例写视口号 `5, 16, 3, 0xffffffff, 7` 的第 i 个与层号 `2, 1, 4, 0xffffffff, 257` 的第 i 个，`COLOR0` 是实例 i 的颜色算式。顶点着色器那一遍（两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1 才运行）层号相同，视口号取 `5, 0, 3, 0, 7`：WARP 在顶点着色器写不小于 16 的视口号时不按 D3D 的规则画，不能当参照。
- 像素着色器读 `COLOR0`、`SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex`，输出 `(颜色.R, (16 + 视口号 mod 200)/255, (64 + 层号 mod 160)/255, 1)`。
- 期望图：视口号不小于 16 时取 0 号视口，层号不小于 4 时取第 0 层，在该层涂满所选视口的 12×12 格子；G、B 按读到的原值算：视口号 5、16、3、0xffffffff、7 的 G 依次是 21、32、19、111、23，层号 2、1、4、0xffffffff、257 的 B 依次是 66、65、68、159、161。夹到 0 的值对应 G 16、B 64。五个实例落到的（层，视口）依次是 (2,5)、(1,0)、(0,3)、(0,0)、(0,7)，互不相同。只取层号低 8 位而不夹时，257 落到第 1 层的 7 号格子。
- PASS 行：`GS writes viewport index 16/0xffffffff and array index 4/0xffffffff/257 on 4 layers, VS writes the same array indices: viewport 0 and layer 0 used, PS reads the written values, 4 layers match per layer, tolerance 1`；顶点那一遍没有运行时只写几何着色器，句末加 `; VS stage not run: <原因>`。

## tile 子测试的数据与输出行

### tile_caps 的输出行

两侧各打若干行。`TiledResourcesTier` 是 `D3D11_OPTIONS1` 的取值，第二个值同名的字段来自 `D3D11_OPTIONS2`（WARP 上前者是夹到 2 的 2，后者是原始的 3）：

```text
    tile_caps dut TiledResourcesTier=2 D3D11_OPTIONS2.TiledResourcesTier=3
    tile_caps dut texture tiles=28 shape=128x128x1 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
    tile_caps dut buffer bytes=131072 tiles=2 shape=65536x1x1
    tile_caps dut R8_UNORM               support2=0x000006c0 tiled=1
    ...
```

- 纹理是 512×512 `R8G8B8A8_UNORM`、10 个 mip；`shape`、`tiles`、`packed_*`、`standard_mips` 直接取 `GetResourceTiling` 的输出。缓冲是 131072 字节的平铺缓冲，`shape=65536x1x1` 表示一块按 64 KiB 线性划分。
- 格式行写 `FORMAT_SUPPORT2` 的完整值与 `tiled` 位（`0x200`）。7 个格式是 `R8_UNORM`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`、`R32G32B32A32_FLOAT`、`BC1_UNORM`、`BC7_UNORM`、`R32_UINT`。
- PASS 行的细节是 `texture <形状>, <块数> tiles, buffer <形状>, <块数> tiles`，参照侧不可用时末段加 `, dut only`。块形状或缓冲块数两边不同时写 `texture shape got=<实际> want=<参照>`、`buffer shape got=…`、`buffer tiles got=…`。纹理总块数只打印、不判定：实现可以把小于块的 mip 打包，两边的纹理总块数可以不同；打包 mip 的个数与打包块起点同样只打印。

### tile_map_tex2d 的数据与输出行

- 纹理 512×512 `R8G8B8A8_UNORM`、1 个 mip、`D3D11_BIND_SHADER_RESOURCE`；平铺池 4 块。资源开头一行的 4 块里，前 3 块映到池的 0～2 块，第 4 块映成 NULL。映射用 `UpdateTileMappings`，区域是 `NumTiles=4`、`bUseBox=TRUE`、`Width=4`、`Height=Depth=1`。
- 图样按块连续存放（每块 64 KiB、块内行主序），`UpdateTiles` 的区域是 `NumTiles=3`、`Width=3`。每个纹素是 R=`(61·块号+13x+7y+5)&0xFF`、G=`(29·块号+3x+11y+0xA5)&0xFF`、B=`(17·块号+5x+37y)&0xFF`、A=`0xFF`，`x`、`y` 是块内坐标。
- 计算着色器用 `Texture2D.Load` 读 384×128 个纹素（前 3 块），把 RGBA 乘 255 加 0.5 取整回 8 位码，写进 384×128 个 `uint4` 的结构化缓冲。CPU 期望值按同一算式生成 4 个 32 位字对应一个纹素。
- PASS 行：`3 of 4 tiles mapped, UpdateTiles then SRV read of the mapped range, 384x128 match`；参照侧不可用时末段是 `dut only; ref <步骤> failed hr=<返回码>`。
- 不一致时的细节：`dut vs expected word <下标>: got 0x<实际> want 0x<期望>` 或 `dut vs ref word <下标>: …`。被测侧失败写 `dut <步骤> failed hr=<返回码>`。

### tile_map_buf、tile_copy_tiles、tile_copy_mappings 的数据与输出行

- 三项的平铺缓冲都是 4 块、256 KiB。`tile_map_buf` 的资源带 `SHADER_RESOURCE|UNORDERED_ACCESS`，4 块全部映射到池的 0～3 块；`tile_copy_tiles` 的 A 不带绑定标志、B 带 `SHADER_RESOURCE`，A 映到池的 0～3 块、B 映到 4～7 块；`tile_copy_mappings` 的 A、B 都带 `SHADER_RESOURCE`，只映射 A 的 4 块到池的 0～3 块，B 的映射由 `CopyTileMappings` 复制得到。
- 字图样是 `((i>>14)·0x01010101 + i·0x9E3779B9 + 0x5A5A5A5A) mod 2^32`，`i` 是整份资源里的字序号；跨块、跨池位置的错位能被这个序号捕获。`UpdateTiles` 的源按块连续排列（4 × 64 KiB）。
- `tile_map_buf` 先经 `RWBuffer<uint>` 的 UAV 写完整份资源，再经 `Buffer<uint>` 的 SRV 读进结构化输出缓冲；两次 `Dispatch` 之间解绑全部 UAV。
- `tile_copy_tiles` 的线性缓冲是 256 KiB、`DEFAULT`、无绑定标志。第一遍 `CopyTiles` 把 A 拷进线性缓冲（`D3D11_TILE_COPY_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER`），第二遍把线性缓冲拷进 B（`D3D11_TILE_COPY_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE`）。读回线性缓冲后再经 B 的 SRV 读 B。
- `tile_copy_mappings` 先用 `UpdateTiles` 写 A，再经 A 的 SRV 读一遍；然后 `CopyTileMappings` 把 A 的映射复制到 B，在 A、B 之间调用 `TiledResourceBarrier`，最后经 B 的 SRV 读一遍。
- PASS 行：`tile_map_buf` 为 `4 mapped tiles, UAV write then SRV read, 262144 bytes identical`；`tile_copy_tiles` 为 `CopyTiles both directions via a linear buffer, 262144 bytes identical`；`tile_copy_mappings` 为 `CopyTileMappings A to B, barrier then read via B, 262144 bytes identical`。参照侧不可用时末段加 `dut only; ref <步骤> failed hr=<返回码>`。
- 不一致时的细节：`dut vs expected word <下标>: …`、`dut vs ref word <下标>: …`；`tile_copy_tiles` 写 `linear buffer vs expected …` 与 `tiled buffer B vs expected …`；`tile_copy_mappings` 写 `A vs expected …`、`B vs expected …`、`A vs B …`，以及 `dut A vs ref …`、`dut B vs ref …`。被测侧失败写 `dut <步骤> failed hr=<返回码>`。

### tile_alias、tile_resize、tile_barrier 的数据与输出行

- `tile_alias` 的缓冲是 4 块、池 2 块。`UpdateTileMappings` 一次给三个范围：块 0 与块 1 各一块都映到池块 0（前两个范围），块 2、3 用一个 `D3D11_TILE_RANGE_REUSE_SINGLE_TILE` 范围映到池块 1。写池块 0 用 `UpdateTiles` 经资源块 0 写一块的图样（盐 0），写池块 1 用资源块 2 写（盐 `0x11111111`）。读回 4 块 262144 字节。
- 别名下资源块 1 与块 0 是同一个物理块，两者读回同一个块内图样；CPU 期望值把块 0 的图样复制给块 1，块 2 的复制给块 3。按资源全局字序号排会被判失败（电脑实测过）。
- `tile_resize` 的 A、B、C 各 2 块，池从 4 块开始。依次：映射 A 到池 0～1 并写入盐 `0x11111111`；池增至 8 块；映射 B 到池 4～5 并写入盐 `0x22222222`；池缩回 4 块；读 A 与 B（B 的映射在池尾外，规格 5.9.2.2.2 仍可读）；池再增至 8 块；映射 C 到池 6～7 并写入盐 `0x33333333`；读 A、B、C。五次读回各 131072 字节。
- `tile_barrier` 的 A、B 各 4 块，都映到池 0～3，读回 262144 字节。A 用 `RWBuffer<uint>` 的 UAV 写 `tile_word` 图样，`TiledResourceBarrier(A, B)` 之后经 B 的 SRV 读，再经 A 的 SRV 读。A、B、期望值三者两两相同；参照侧也比。
- PASS 行：`tile_alias` 为 `one pool tile mapped twice and a REUSE_SINGLE_TILE range, 4 tiles identical`；`tile_resize` 为 `grow, map new tiles, shrink (old mappings still readable), grow again, 5 x 131072 bytes identical`；`tile_barrier` 为 `write via A, TiledResourceBarrier, read via B on the same pool tiles, 262144 bytes identical`。参照侧不可用时末段是 `dut only; ref <步骤> failed hr=<返回码>`；参照侧平铺档为 0 时是 `dut only; ref TiledResourcesTier=0`。
- 不一致时的细节：`<段名> vs expected word <下标>: got 0x<实际> want 0x<期望>`、`<段名> vs ref word …`；`tile_resize` 的段名取 `A after shrink`、`B after shrink`、`A after regrow`、`B after regrow`、`C after regrow`；`tile_barrier` 写 `B vs expected …`、`A vs expected …`、`A vs B …`、`dut A vs ref …`、`dut B vs ref …`。

### tile_mips 的数据与输出行

- 纹理 512×512、10 个 mip、`R8G8B8A8_UNORM`，绑定 `SHADER_RESOURCE|RENDER_TARGET`，杂项 `TILED|GENERATE_MIPS`。`GetResourceTiling` 给总块数与打包信息后，全部块用 `UpdateTileMappings`（`bUseBox=FALSE`、`NumTiles=总块数`）映到同样块数的池。
- `UpdateTiles` 经资源块 0 写 mip 0 的 16 块；图样与 `tile_map_tex2d` 相同，块号按 4×4 排列。随后创建覆盖全部 mip 的 SRV 并调用 `GenerateMips`。
- 每个 mip 用单级 SRV（`MostDetailedMip=mip`、`MipLevels=1`）由一个计算着色器逐像素 `Load`，UNORM 乘 255 加 0.5 取回 8 位码，写进 `uint4` 结构化缓冲。宽度与高度由常量缓冲传入，同一份着色器读各级，mip 之外的线程不写输出（见"tile_msaa4x 与 tile_rt_uav 的着色器"一节的末条）。各级尺寸从 512×512 到 1×1。
- mip 0 另与 CPU 期望值逐位比（两侧都比）；各级与参照侧逐字节容差 1。打包信息只打两行 `NOTE`：

  ```text
      NOTE: tile_mips dut tiles=28 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
      NOTE: tile_mips ref tiles=28 packed_mips=0 packed_tiles=0 packed_start=0 standard_mips=10
  ```

  WARP 不打包，10 个 mip 都是标准 mip，共 28 块。实现打包时 `packed_mips`、`packed_tiles`、`packed_start` 与 `tiles` 随之不同，只打印、不判定；打包布局由开发板上的 panfrost 验证。
- PASS 行：`10 mips all mapped, GenerateMips, every mip within 1 per byte of WARP`。参照侧不可用时记 SKIP，细节 `ref tiling unavailable, generated mips have no reference`：mip 0 以外的各级没有独立的 CPU 期望值。
- 不一致时的细节：mip 0 为 `dut mip 0 vs expected word <下标>: …`、`ref mip 0 vs expected word …`；其余为 `mip <级> dut vs ref word <下标>: got 0x<实际> want 0x<参照> (tol 1)`。

### tile_msaa4x 的数据与输出行

- 纹理 128×128、`R8G8B8A8_UNORM`、`SampleDesc.Count=4`、杂项 `TILED`、绑定 `RENDER_TARGET`。4 采样时 32 位格式的块形状是 64×64（规格 5.9.2.8.2），总块数 4，全部映射到 4 块池。
- 目标清成不透明黑，画右半幅三角形：顶点由 `SV_VertexID` 给出，NDC 覆盖 x≥0；像素着色器返回 `(0.25, 0.5, 0.75, 1)`。解析到 128×128 单采样普通目标后走公共读回。
- 期望图左 64 列是清屏黑 `0x00 0x00 0x00 0xFF`，右 64 列是 `0x40 0x80 0xBF 0xFF`；两侧都按每字节容差 1 与期望图、与参照侧比。
- PASS 行：`4x MSAA tiled render target resolved to single sample, 128x128 within 1 per byte`。
- 不一致时的细节：`dut vs expected pixel <下标>: got 0x<实际> want 0x<期望> (tol 1)` 或 `dut vs ref pixel …`。被测侧失败写 `dut <步骤> failed hr=<返回码>`，步骤取 `CreateTexture2D(tiled 4x MSAA)`、`ResolveSubresource`、`readback` 等。

### tile_rt_uav 的数据与输出行

- 资源 128×128、单 mip、`R32_UINT`，杂项 `TILED`、绑定 `RENDER_TARGET|UNORDERED_ACCESS|SHADER_RESOURCE`；32 位、1 采样的块形状是 128×128，资源一块。池 2 块。
- 辅助平铺纹理（同尺寸、`R32_UINT`、只读）映到池块 1，用 `UpdateTiles` 写满 `tile_word(字序号)+0x0F0F0F0F` 的图样。渲染目标先映到池块 0，整幅画颜色 A（`0x55667788`）；再改映射到池块 1，调用 `TiledResourceBarrier(辅助纹理, 渲染目标)`，画右半幅颜色 B（`0x11223344`）；最后 UAV 把左上 16×16 个纹素写成 `0xAABBCCDD`，经 SRV 读回整张 128×128 个字。
- 期望图：左上 16×16 是 UAV 值；右 64 列（x≥64）是颜色 B；其余是辅助纹理的图样。颜色 A 不应出现在任何像素上：第一次绘制若没在改映射之前完成，就会落到池块 1 上，左半幅的图样变成 A，期望值能抓出来。
- PASS 行：`draw, remap, draw, UAV patch on the same tiled texture, 128x128 identical`。
- 不一致时的细节：`dut vs expected pixel (<列>,<行>): got 0x<实际> want 0x<期望>` 或 `dut vs ref pixel …`。被测侧失败写 `dut <步骤> failed hr=<返回码>`，步骤取 `UpdateTileMappings(rt -> pool 1)`、`TiledResourceBarrier(init, rt)`、`UAV patch dispatch` 等。

### tile_msaa4x 与 tile_rt_uav 的着色器

- 右半幅顶点：`id==0 → (0,-1)`、`id==1 → (2,-1)`、`id==2 → (0,3)`；三条边围住 NDC x≥0 的区域，128 宽的像素中心都落在某一侧。
- `tile_msaa4x` 的像素着色器返回 float4 常量色；`tile_rt_uav` 的两个像素着色器返回 `uint`（`R32_UINT` 目标），UAV 补丁着色器用 `RWTexture2D<uint>` 写固定值，读回着色器用 `Texture2D<uint>` 逐像素 `Load`。
- `tile_cs_tex_read` 的着色器用 `cbuffer C { uint g_w; uint g_h; }` 传宽度与高度，输出 `uint4`（UNORM）或 `uint`（`R32_UINT`）的结构化缓冲，派发组数是 `(宽+15)/16` 与 `(高+15)/16`。
- 线程组是 16×16，`x ≥ g_w` 或 `y ≥ g_h` 的线程直接返回，不写输出。宽小于 16 的 mip（`tile_mips` 的第 6～9 级）里，`x ≥ g_w` 的线程计算的下标 `y×g_w + x` 与下一行某个像素的下标相同，它的 `Load` 越界读回 0；两个线程写同一个元素时，同一次派发内的先后没有定义，WARP 按线程号顺序执行总留下 mip 内的值，GPU 上可能留下 0。

## fmt 子测试的纹理初值与期望值

### 纹理初值

七个格式的 16×16 纹理都由固定种子生成，两侧与两次运行得到同一份初值；只有纹理初值相同，逐位比对才有意义。

- 16 位格式（`B5G6R5_UNORM`、`B5G5R5A1_UNORM`、`B4G4R4A4_UNORM`）：256 个纹素，前两个是 `0x0000` 与 `0xFFFF`（满量程两端），其余取 xorshift32 每步输出的高 16 位。三个种子依次是 `0x165667B1`、`0xD3A2646C`、`0xFD7046C5`。
- 块压缩格式：16 个 4×4 块，每块 16 字节。块内 16 字节先填 xorshift32 输出的高 8 位，再按块号钉块首的模式位：
  - `BC6H_UF16`、`BC6H_SF16` 用低 5 位的 14 个合法模式码 `0x00`、`0x01`、`0x02`、`0x03`、`0x06`、`0x07`、`0x0A`、`0x0B`、`0x0E`、`0x0F`、`0x12`、`0x16`、`0x1A`、`0x1E` 轮流，块首字节高 3 位保持随机；种子依次是 `0x9E3779B9`、`0x85EBCA6B`。
  - `BC7_UNORM`、`BC7_UNORM_SRGB` 的块首字节取 `1 << (块号 % 8)`（模式 0～7；`0x00` 是保留模式，避开它），种子依次是 `0xC2B2AE35`、`0x27D4EB2F`。
- 块压缩格式的 `Load` 必须按 4×4 块对齐：着色器把坐标向下取整到块首，读回的是该块首纹素的解码值，因此每个块内的 16 个纹素相同。输出缓冲仍是 256 个 `float4`，判据是两边逐位相同。

### 期望值（渲染项）

渲染项按 D3D 的固定功能算期望值，与实测值按每字节差 ≤ 1 比：

| 量 | 取值 |
|---|---|
| 像素着色器输出 | `(0.375, 0.25, 0.875, 0.75)` |
| 混合清屏色 | `(0.0, 0.5, 0.25, 1.0)` |
| 多重采样清屏色 | `(0.125, 0.25, 0.5, 1.0)` |
| 混合因子 | 颜色 `SRC_ALPHA` / `INV_SRC_ALPHA`、`ADD`；alpha `ONE` / `INV_SRC_ALPHA`、`ADD` |

- 混合项期望值：颜色 `源α×源 + (1-源α)×目标`，alpha `源α + (1-源α)×目标α`。以像素着色器输出的 alpha 为 0.75 算，得到 `(0.28125, 0.3125, 0.71875, 1.0)`。
- 多重采样项期望值：全屏三角盖满每个像素的全部采样、不开混合，解析后整张都是像素着色器输出的颜色 `(0.375, 0.25, 0.875, 0.75)`。
- 上述取值乘满量程（5、6、4、1 位）后都不是半格（例如 0.28125×31 = 8.71875），UNORM 的四舍五入方向因此不影响期望值，按"加 0.5 取整"算。
- 位布局按 `DXGI_FORMAT`：三个格式的低位都是 B；`B5G6R5` 是 `R5(15:11) G6(10:5) B5(4:0)`，`B5G5R5A1` 是 `A1(15) R5(14:10) G5(9:5) B5(4:0)`，`B4G4R4A4` 是 `A4(15:12) R4(11:8) G4(7:4) B4(3:0)`。
- 两次绘制都在同一台设备上下文上：多重采样项绘制前把混合状态设回缺省（不混合）。工作项之间共用上下文，上一项留下的混合状态会让这一项的结果变成"输出与清屏色按 0.75 混合"，电脑实测曾因此报出 4 倍解析与期望值不符。

## fmt 子测试的输出行

每个格式先打一行支持位，两侧各一遍：

```
    fmt_bptc support BC6H_UF16     dut=0x009213e0 ref=0x009213e0
    fmt_16bpp support B5G6R5        dut=0x02e6f3f3 ref=0x02e6f3f3
    fmt_16bpp_rt4444 support B4G4R4A4 dut=0x02e6f3f3 ref=0x02e6f3f3
```

采样项每个格式再打一行头四个纹素（`float4`，两侧各一串）：

```
    fmt_bptc BC6H_UF16     texel[0..3] dut=(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1) ref=(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)(330.5 245.25 308.5 1)
```

不一致时的判据行细节：

- 非 sRGB 采样项：`<格式> texel <号> (x=<列> y=<行> block=<块号>) byte <字节>: got 0x<实测> want 0x<参照>`。块号是 `(行/4)×4 + 列/4`，只在块压缩格式上写。
- `BC7_UNORM_SRGB`：RGB 按 sRGB 曲线换回 8 位码，alpha 按 UNORM 满量程换回 8 位码，四舍五入。码相同即通过。开发板实测块首纹素本侧 `0.0307692 0.577534 0.165079 1`、参照 `0.0307135 0.577581 0.165132 1`，两侧 8 位码都是 `49 200 113 255`。码不同时打出两侧的浮点与码，形状如下（浮点取这次实测）：

```
BC7_UNORM_SRGB texel 0 (x=0 y=0 block=0) dut (0.0307692 0.577534 0.165079 1) codes 49 200 113 255, ref (0.0307135 0.577581 0.165132 1) codes 49 200 113 255
```

四个数依次是 R、G、B、A。`codes` 后面是换回的 8 位码。上面这行的浮点是开发板实测；两侧码相同，探针不打这一行。码不同时同一形状，码按各自换算填写。
- 渲染项：`<格式> blend texel …`（清屏加混合）与 `<格式> 4x resolve texel …`（多重采样解析），末段 `(tol 1)` 表示两边比对、`(expected)` 表示对 CPU 算的期望值。
- 格式支持位不足：`ref <格式> lacks <位名> (bits=0x…)` 记 SKIP；`dut <格式> lacks …` 记 FAIL。位名取 `TEXTURE2D`、`RENDERTARGET`、`BLENDABLE`、`MULTISAMPLE_RENDERTARGET`。

## WARP 的格式支持位

电脑实测，`fl11probe -warp -fmt -fl 11_1` 的两侧取值相同：

| 格式 | 支持位 |
|---|---|
| `BC6H_UF16`、`BC6H_SF16`、`BC7_UNORM`、`BC7_UNORM_SRGB` | `0x009213e0` |
| `B5G6R5_UNORM`、`B5G5R5A1_UNORM`、`B4G4R4A4_UNORM` | `0x02e6f3f3` |

七个格式都带采样项要求的 `TEXTURE2D`，也都带渲染项要求的 `RENDERTARGET`、`BLENDABLE`、`MULTISAMPLE_RENDERTARGET`，因此本机上五项都实际运行过，没有 SKIP。本项目设备不报其中某一位时，该项按 [README.md](README.md) "判据与 SKIP" 一节的规则记。

## f111 子测试的数据布局与期望值

两组都把写入读回到主存后比对，判据行只写结论，不一致时写首个不同的字、纹素或像素。两侧的初值与期望值完全相同。第一组十项（各阶段的 UAV 与 64 个槽）的布局如下，第二组四项的布局见"第二组的数据布局与期望值"。

### 输出缓冲的布局

| 项 | 资源与布局 | 期望值 |
|---|---|---|
| `uavs_vs` | 两个原始缓冲各 32 个字：`[0]` 是顶点着色器的调用计数（初值 0），`[1+顶点号]` 是写的值（初值 `0x5a5a5a5a`）。非索引绘制写第一个缓冲（30 个顶点），带索引绘制写第二个（6 个顶点） | 计数 60 与 [6, 12]；值 `顶点号×7+3` |
| `uavs_gs` | 一个结构化缓冲 8 个字（初值 `0xdeadbeef`），`[图元号]` 写成 `图元号×5+1` | `1, 6, 11, 16`，其余 `0xdeadbeef` |
| `uavs_gs_ret`、`uavs_gs_ret_idx`、`uavs_gs_ret_ind` | `g_count` 是 2 字的原始缓冲：`[0]` 初值 0，`[1]` 是哨兵；`g_seen` 是 8 字的结构化缓冲，初值全为 `0xdeadbeef`。GS 把四次原子的旧值经输出交给 PS，PS 写 `g_seen[r] = r×3+1`。16×16 渲染目标只用于光栅化，不进判据 | `g_count = {4, 0xdeadbeef}`；`g_seen = {1, 4, 7, 10, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef, 0xdeadbeef}` |
| `uavs_vs_ps` | `u1` 的结构化缓冲 3 个字：`[顶点号]` 写成 `顶点号×3+1`；`u2` 的 64×64 `R32_UINT` 纹理（初值 `0xdeadbeef`）：`[x, y]` 写成 `x + y×64 + 7`；渲染目标 64×64 `R8G8B8A8_UNORM`，像素着色器返回 `(0.25, 0.75, 0, 1)` | `u1`、`u2` 逐位；渲染目标字节 `0x40`、`0xBF`、`0x00`、`0xFF`，容差 1 |
| `uavs_vs_indirect` | 四个原始缓冲同 `uavs_vs` 的布局：两个给间接绘制（非索引、带索引），两个给同参数的直接绘制 | 计数与值同 `uavs_vs`；间接与直接逐位相同 |
| `uav64_cs` | 64 个 1 元素的结构化缓冲，槽 i 写成 i；逐槽拷进一个 64 字缓冲读回 | `0`～`63` |
| `uav64_om` | 同上的 64 个槽，`u0` 不绑；`u1`～`u63` 写成槽号 | `[0]` 仍是 `0xdeadbeef`，`[1..63]` 等于槽号 |
| `uav64_counter` | 三个 64 元素的结构化追加缓冲（初值 `0xcdcdcdcd`），追加的值为线程号 0～63；计数读到 16 字节缓冲的 0、4、8 三个偏移，该缓冲初值 `0x5a5a5a01`～`0x5a5a5a04` | 三个计数都是 64；第 4 个字仍是 `0x5a5a5a04`；三个缓冲的多重集合都是 0～63 |

间接绘制的参数由计算着色器写进 `DRAWINDIRECT_ARGS` 缓冲的前 9 个字：前 4 个字给 `DrawInstancedIndirect`（30 顶点、2 实例），后 5 个字给 `DrawIndexedInstancedIndirect`（12 索引、1 实例），偏移 16 字节。索引缓冲是 0～5 各两遍的 16 位索引。`uavs_gs_ret_idx` 改用 0～11 的 16 位索引；`uavs_gs_ret_ind` 的参数缓冲初值直接是 `{12, 1, 0, 0}`。

### 易错的几处与原因

- 调用计数要单独给初值 0：整块填哨兵时计数从哨兵起加，读回的是 `0x5a5a5a5a + 调用次数`，看起来像没写。
- 64 个槽逐槽建独立的 1 元素缓冲。把一个缓冲切成 64 个不重叠的单元素视图绑到 64 个槽，运行时判为重叠，计算着色器与像素着色器的写入都不落地（电脑实测：整块停在哨兵）。
- 资源数组的下标只能是常量：`RWStructuredBuffer<uint> g[64]` 用线程号动态下标编不过（fxc 报 `array reference cannot be used as an l-value; not natively addressable`），改用一个线程配合 `[unroll]` 展开成 64 条常量下标的写。
- 只绑 UAV、不绑渲染目标的绘制在 WARP 上仍然执行顶点阶段（`uavs_vs` 与 `uavs_vs_indirect` 都靠这一点）；`uavs_gs`、`uavs_gs_ret*` 与 `uavs_vs_ps` 带渲染目标只为让光栅化这一段也运行，渲染目标内容不进判据。`uavs_gs_ret*` 的 PS 输入同时声明 `SV_Position` 与原子返回值使用的 `TEXCOORD0`，避免输入签名链接后返回值恒为 0。

### 输出行

每项一行判据，正常时只写结论：

```
TEST uavs_vs            PASS 30x2 non-indexed calls = 60; indexed calls in [6, 12]; values bitwise identical
TEST uav64_counter      PASS counts u0/u40/u63 = 64 each, appended contents match as multisets
```

不一致时细节写到首个不同的位置：

- 字比较：`<段名> word <下标>: got 0x<实测> want 0x<参照>`，末段 `(expected)` 表示对 CPU 算的期望值比。
- 渲染目标：`rt dut vs ref px (<x>,<y>) ch <通道>: got 0x<实测> want 0x<参照> (tol 1)`。
- 计数：`non-indexed count dut=<n> ref=<n>, want 60`、`indexed count dut=<n>, want in [6, 12]`、`slot <槽> count dut=<n> ref=<n>, want 64`。
- 两侧等级低于 11_1：十项都打 `SKIP`，细节写 `dut fl=<等级> ref fl=<等级>: per-stage UAV and 64 UAV slots need 11_1 on both sides`。字节码编不出时细节写 `no D3DCompile / shader compile failed, see line above`，上一行另有一行 `NOTE` 说明编不了哪一份。
- 用 `-swdll` 时 `uavs_vs_indirect` 记 `SKIP`，其余九项照旧运行：

```
TEST uavs_vs_indirect   SKIP software screen stores typed buffer UAV by resource format, not view format
```

软件屏把有类型缓冲 UAV 的存储按资源格式 `R8_UINT` 落字节，计算着色器写进参数缓冲的绘制参数因此无法按 32 位字读出。原因见[间接绘制的设计](../../pipeline/indirect-draw/design.md)，该文件写两个间接绘制入口的参数结构、分流条件与软件屏上的存储。这一项的判据以板上 panfrost 路径为准，开发板上通过。
- `uav64_cs`、`uav64_om`、`uav64_counter` 失败时，判据行仍写第一处差异。前面另有一行，列出全部不对的槽号：

```
    uav64_cs wrong slots: 32 33 34 63
    uav64_counter wrong slots: 40 63
```

槽号与参照或期望值不同即列入。`uav64_counter` 的三个槽是 `u0`、`u40`、`u63`。计数缓冲末尾的哨兵字不是槽，不进这行。

### 第二组的数据布局与期望值

四项共用一组顶点：左下与右上各一块三角形，两块之间留空隙。

| 项 | 资源与布局 | 期望值 |
|---|---|---|
| `tir_cov` | 64×64 单采样 `R32_UINT` 渲染目标，先清成 0。顶点按 `SV_VertexID` 取左下 `(-1,-1) (0.8,-1) (-1,0.6)` 与右上 `(1,1) (-0.5,1) (1,-0.8)` 两个三角形，一次 `Draw(6,0)`。像素着色器输出 `countbits(SV_Coverage)` | 强制采样数 4、8、16 各一次，逐像素与参照相同；每侧的最大值等于强制采样数（左下角等最内侧像素被全部采样覆盖）。0 表示没画到 |
| `uavonly_fsc` | 两张 64×64 `R32_UINT` 纹理（主图与补丁），先清成 0。主图视口 (0,0,64,64) 画两个三角形，覆盖位数原子加到 `u[0]` 的对应纹素；补丁视口 (4000,4000,8,8)，用盖满视口的三角形，像素着色器把 `SV_Position` 减去 4000 后写 `u[0]` | 主图逐纹素相同且每侧有写入；补丁左上 8×8 等于 max(1, 取值)，其余为 0。取值 0、1、4、8，两侧都是 11_1 时加 16 |
| `fsc1_msaa` | 64×64 4 倍多重采样 `R8G8B8A8_UNORM` 目标，清成 `(0.125, 0.375, 0.625, 1)`；强制采样数 1 画同一对三角形，像素着色器输出 `(0.25, 0.75, 0, 1)`；`ResolveSubresource` 到单采样目标 | 像素中心在三角形内的像素是 `0x40 0xBF 0x00 0xFF`，其余是 `0x20 0x60 0x9F 0xFF`；两侧逐字节相同 |
| `clearview` | 三份视图：8×8 `R32_UINT` 纹理填 `0xAAAAAAAA`，两个矩形 `{1,1,4,4}` 与 `{5,2,8,7}`；8×8 `R8G8B8A8_UNORM` 二维数组（2 层）填 `0x5A`，矩形 `{2,2,6,6}`；32 元素的 `R32_UINT` 缓冲填 `0x11111111`，矩形 `{4,0,12,1}`。被测设备报 `D3D11_OPTIONS1.ClearViewAlsoSupportsDepthOnlyFormats` 为 1 时另加第四份：8×8 `D32_FLOAT` 深度先清成 0.25，矩形 `{2,2,6,6}` | 矩形内的纹素是 235、数组是 `0x40 0x66 0x99 0xFF`（两层都清）、缓冲元素 4～11 是 7、深度那份是 0.5（只在清它时比）；矩形外停在哨兵 |

- `tir_cov` 的覆盖位图取决于采样位置图样，因此只与参照比，不比 CPU 算的图；"最大值等于强制采样数"只钉"确实上报了这么多位"。
- `uavonly_fsc` 的补丁是固定的：视口完全在 64×64 纹理之外，只有驱动按 `draw_extent` 运行片元才能着色。主图的覆盖图样同样只与参照比。
- `clearview` 的颜色换算按微软文档：整数格式的浮点颜色向零取整、越界与 INF 夹到范围、NaN 为 0（`235.7` 落到 235）；UNORM 按满量程四舍五入；深度只用 `Color[0]`。缓冲的矩形 `top`=0、`bottom`=1，`left`～`right` 是元素范围 `[left, right)` [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/nf-d3d11_1-id3d11devicecontext1-clearview]。
- 强制采样数写在 `D3D11_RASTERIZER_DESC1.ForcedSampleCount`，由 `ID3D11Device1::CreateRasterizerState1` 建状态。WARP 接受 1、4、8、16，拒绝 2（`0x80070057`），因此 `tir_cov` 的 2 遍只打 `NOTE`。
- `fsc1_msaa` 的 4 倍多重采样目标与强制采样数 1 的组合按 `D3D11_OPTIONS.MultisampleRTVWithForcedSampleCountOne` 判断，该字段在 WARP 上为 1（见上文"WARP 11_1 的取值"）。
- `clearview` 的深度矩形按被测设备的 `D3D11_OPTIONS1.ClearViewAlsoSupportsDepthOnlyFormats` 判断。该字段为 0 时，运行时不把只含深度的 `ClearView` 送进驱动，深度停在调用前的值，比出来的差异不是驱动的行为。因此两侧都不建这份深度资源、都不发这一条 `ClearView`，只比其余三份，PASS 行写明深度矩形没有运行。字段为 1 时四份都比。WARP 报 1（见上文"WARP 11_1 的取值"）；开发板实测 ARM64、x64、x86 都报 0，电脑上的软件屏也报 0。该字段查询失败时整项记 `SKIP`，细节写返回码：没有这份数据就无法判断深度矩形该不该比。

### 第二组的输出行

每项一行判据，正常时只写结论；`tir_cov` 的 2 遍另有 `NOTE` 行：

```
NOTE: tir_cov ForcedSampleCount=2 not run: ref cannot create the rasterizer state, hr=0x80070057 (printed only)
NOTE: tir_cov ForcedSampleCount=2 not run: dut cannot create the rasterizer state, hr=0x80070057 (printed only)
NOTE: tir_cov ForcedSampleCount=2: 1234 of 4096 pixels differ (printed only, not in the verdict)
NOTE: tir_cov ForcedSampleCount=2 dut only: max coverage 4, 3800 of 4096 pixels nonzero (printed only, not in the verdict)
TEST tir_cov            PASS countbits(SV_Coverage) identical at 4x, 8x and 16x on 64x64; 2x printed only
TEST uavonly_fsc        PASS coverage-bit atomics identical at 0/1/4/8/16 and the 8x8 patch at (4000,4000)
TEST fsc1_msaa          PASS 4x target with ForcedSampleCount=1, resolved pixels match the pixel-center image
TEST clearview          PASS UAV texture rects, 2-layer array, buffer element rect and D32_FLOAT depth rect exact
```

`clearview` 的这行是被测设备报 `ClearViewAlsoSupportsDepthOnlyFormats` 为 1 时的结论，WARP 上就是它。报 0 时不比深度矩形，结论行换成：

```
TEST clearview          PASS UAV texture rects, 2-layer array and buffer element rect exact; depth rect not run: dut ClearViewAlsoSupportsDepthOnlyFormats=0
```

四条 `NOTE` 按两侧能否创建状态出现其中一条或两条：两侧都能建时是 differ，仅本侧能建时是 dut only。

不一致时的细节写到首个不同的位置。失败时，判据行之前另有若干行，把这一项里每个取值或每个槽都打出来：

```
    tir_cov fsc 4x: differ 128/4096; dut 0=3900 2=96 4=1000; ref 0=3800 2=196 4=1000
    uavonly_fsc fsc 4: main differ 128/4096 dut 0=3900 4=196 ref 0=3800 2=100 4=196; patch differ 0/4096 dut 0=4032 4=64 ref 0=4032 4=64
    fsc1_msaa: 1536 of 4096 pixels differ
    fsc1_msaa px 0 (x=0 y=0): dut rgba 0x08 0x18 0x28 0xff ref rgba 0x20 0x60 0x9f 0xff
```

- `tir_cov`：每个已运行的取值一行。`differ` 是两侧不同的像素数。`dut` 与 `ref` 后面是覆盖位数与该位数的像素数，没出现的位数不写。判据行仍是 `fsc <取值>x word <下标> (x=<列> y=<行>): got 0x<实测> want 0x<参照>`；最大值不符写 `fsc <取值>x max count dut=<n> ref=<n>, want <取值>`。
- `uavonly_fsc`：每个已运行的取值一行。主图与补丁各写不同的像素数，以及两侧覆盖位数的像素数。判据行仍是 `fsc <取值> main word …`、`fsc <取值> patch word …`；补丁与期望值不符写 `fsc <取值> patch dut|ref (x=<列> y=<行>): got <实测> want <期望> (expected)`。
- `fsc1_msaa`：先写不同的像素数，再写前 4 个不同像素两侧的 RGBA。对照一侧是 `ref` 或 `expected`。判据行仍是 `byte <下标>: got 0x<实测> want 0x<参照> (dut vs ref)`，末段换成 `(dut vs expected)` 或 `(ref vs expected)`。
- 用 `-swdll` 时 `tir_cov` 记 SKIP，细节是 `software screen rejects ForcedSampleCount > 1`。这一项不再运行 4、8、16，也不打强制采样数 2 的 `NOTE`。
- `clearview`：`<资源名> byte <下标>: got 0x<实测> want 0x<参照> (dut vs ref)`，资源名取 `R32_UINT texture`、`R8G8B8A8 array`、`R32_UINT buffer`，被测设备报 `ClearViewAlsoSupportsDepthOnlyFormats` 为 1 时另取 `D32_FLOAT depth`。尺寸不符写 `size dut=<三个尺寸> ref=<三个尺寸>`，深度那份单独写 `depth size dut=<尺寸> ref=<尺寸>, want <尺寸>`。
- 等级不足时打 `SKIP`，细节写两侧等级与该项要求的等级；组合无法创建时细节写 `ForcedSampleCount` 与 HRESULT。

`-only` 点到名的子测试才有上面的 `TEST` 行和失败附加行。没点到的子测试不运行，这些行都不出现。`compare_selfcheck` 与 `device_created` 不受 `-only` 影响。

### WARP 上的取值

电脑实测，`fl11probe -warp -rep -fmt -f111 -fl 11_1` 的两侧取值相同：各项全 PASS，`pass=20 fail=0 skip=0`。`-warp -f111`（缺省请求 11_0）时第一组十项与 `tir_cov`、`fsc1_msaa`、`clearview` 记 SKIP，`uavonly_fsc` PASS（0/1/4/8），`pass=3 fail=0 skip=13`。`-warp -f111 -fl 11_1` 为 `pass=13 fail=0 skip=0`。完整输出原文见 [testing.md](testing.md)。
