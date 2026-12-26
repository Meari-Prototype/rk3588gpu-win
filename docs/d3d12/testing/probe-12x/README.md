---
id: D12-TEST-P12X
title: 探针：12_x
paths:
  - mesa/tests/d3d12probe/d3d12probe_sm6.h
  - mesa/tests/d3d12probe/d3d12probe.c
  - mesa/tests/d3d12probe/d3d12probe_priv.h
  - mesa/tests/d3d12probe/d3d12probe_core.c
  - mesa/tests/d3d12probe/d3d12probe_device.c
  - mesa/tests/d3d12probe/d3d12probe_usage.c
  - mesa/tests/d3d12probe/d3d12probe_sm6_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_ebar.h
  - mesa/tests/d3d12probe/d3d12probe_ebar_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_tile.h
  - mesa/tests/d3d12probe/d3d12probe_tile_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_rtas.h
  - mesa/tests/d3d12probe/d3d12probe_rq.h
  - mesa/tests/d3d12probe/d3d12probe_rq_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_rtp.h
  - mesa/tests/d3d12probe/d3d12probe_rtp_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_rtp11_dxil.h
  - mesa/tests/d3d12probe/hlsl/rtp_lib.hlsl
  - mesa/tests/d3d12probe/gen-pso-dxil.ps1
---
# 探针：12_x

本模块是测试程序 `d3d12probe` 中核对 D3D12 12_x 一组能力的子命令。`-sm6` 在每个目标适配器上建一次 `1_0_CORE` 设备，打印设备回答的最高着色器模型与几项能力，再用三十九个子测试核对 SM 6.2～6.9 的运算结果与资源绑定层级 3 的留空项、动态资源。`-ebar` 在每个目标适配器上建一次 `11_0` 设备，先打印增强屏障能力位，再用七项子测试核对缓冲、全局、纹理、子资源区间屏障与丢弃。`-tile` 在每个目标适配器上按 `11_0` 建一次设备与直接队列，先打印平铺能力，`TiledResourcesTier` 为 0 时其余基本子测试打 `SKIP reason=tier`；否则运行保留缓冲、四张保留纹理、`UpdateTileMappings`、多堆映射、`CopyTileMappings`、`CopyTiles`、别名屏障重用、先释放堆与队列等待期间的块映射共十七个子测试，带 `-tier2` 时并在 `tier >= 2` 下追加层级 2 的六项子测试，全部离屏、不开窗口。`-rtas` 在每个目标适配器上按 `11_0` 建一次设备，先打印光线追踪层级，再用六项子测试核对加速结构的预建信息、构建、构建后信息、四种拷贝、工具可视化的解码与更新。`-rq` 紧随其后，用十四项子测试在计算、像素、顶点三个阶段做内联光线查询，逐条光线写记录读回。`-rtp` 再在其后，建一个光追管线状态对象，先核对标识与栈大小，再派发九遍与六个变体；层级 1.1 时另运行十三项（`GeometryIndex()`、管线配置 1、`AddToStateObject` 的追加与经 `ExecuteIndirect` 的派发），逐条光线写记录读回。

## 职责

- 负责：`-sm6`、`-ebar`、`-tile`（含 `-tier2`）、`-rtas`、`-rq` 与 `-rtp` 的子测试、输出行与判定规则，以及各组所用着色器的生成方式。
- 不负责：程序的公共框架（适配器的选择、建设备、子测试的运行与换设备、`RESULT` 行）与构建登记，归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）。
- 不负责：被测驱动的行为。着色器模型的判定与回答归[着色器模型报告](../../sm6/sm-caps/README.md)（`D12-SM6-CAPS`），增强屏障的判定与回答归[增强屏障](../../cmd-12x/enhanced-barriers/README.md)（`D12-X12-EBAR`），光线追踪的判定与回答归[光线追踪](../../advanced/raytracing/README.md)（`D12-ADV-RT`），各项运算的翻译归 `D12-SM6` 下的各小模块。

## 子命令 -sm6

| 子命令 | 做什么 |
|---|---|
| `-sm6` | 对每个硬件适配器建一次 `1_0_CORE` 设备，打印首行，再按次序运行三十九个子测试；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-ebar`、`-present`、`-dflip` 互斥 |
| `-sm6 -warp` | 同上，仅测试 WARP 适配器，用于电脑上的自测 |

- `-sm6` 排除软件适配器；不带 `-warp` 时不会测试 Basic Render Driver。`-warp` 的选择路径不变，只测试 WARP。
- 不建窗口，不在屏幕上绘制任何内容，不提交呈现命令。
- 写入仅限于本程序自建的缓冲；各子测试在同一台设备上建拆自己的对象，返回前全部释放。

### 首行（-sm6）

每台设备先打印一行能力：

```
D12P-SM6 a<n> highest=<x_y> wave_ops=<0|1> lanes=<min>..<max> native16=<0|1> binding_tier=<1|2|3> int64_atomic_groupshared=<0|1> int64_atomic_typed=<0|1> adv_tex=<0|1> writeable_msaa=<0|1> cmp_grad_bias=<0|1> bary=<0|1> ext_cmd_info=<0|1> sm_hr=0x<hr> opt0_hr=0x<hr> opt1_hr=0x<hr> opt4_hr=0x<hr> opt9_hr=0x<hr> opt14_hr=0x<hr> opt21_hr=0x<hr>
```

| 字段 | 来源 |
|---|---|
| `highest` | `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` 写回的 `HighestShaderModel`，写成 `6_8` 的形式；查询失败时为 `none` |
| `wave_ops`、`lanes` | `D3D12_FEATURE_D3D12_OPTIONS1` 的 `WaveOps`、`WaveLaneCountMin` 与 `WaveLaneCountMax` |
| `native16` | `D3D12_FEATURE_D3D12_OPTIONS4` 的 `Native16BitShaderOpsSupported` |
| `binding_tier` | `D3D12_FEATURE_D3D12_OPTIONS` 的 `ResourceBindingTier`；查询失败时为 0 |
| `int64_atomic_groupshared`、`int64_atomic_typed` | `D3D12_FEATURE_D3D12_OPTIONS9` 的 `AtomicInt64OnGroupSharedSupported` 与 `AtomicInt64OnTypedResourceSupported` |
| `adv_tex`、`writeable_msaa` | `D3D12_FEATURE_D3D12_OPTIONS14` 的 `AdvancedTextureOpsSupported` 与 `WriteableMSAATexturesSupported` |
| `cmp_grad_bias`、`ext_cmd_info` | `D3D12_FEATURE_D3D12_OPTIONS21` 的 `SampleCmpGradientAndBiasSupported` 与 `ExtendedCommandInfoSupported` |
| `bary` | `D3D12_FEATURE_D3D12_OPTIONS3` 的 `BarycentricsSupported`；查询失败时为 0 |
| `sm_hr`、`opt0_hr`、`opt1_hr`、`opt4_hr`、`opt9_hr`、`opt14_hr`、`opt21_hr` | 七次查询的返回值；查询失败时对应的能力按 0 打印 |

查询最高着色器模型时，输入须为运行时识别的最高一档：传入运行时无法识别的值时返回 `E_INVALIDARG`。因此程序从 SDK 的 `D3D_HIGHEST_SHADER_MODEL` 起逐档往下试，取第一次成功时的写回值。

### 子测试（-sm6）

| 子测试 | 档位 | 着色器 | 期望 |
|---|---|---|---|
| `sm6_wave_match` | 6.5 | `WaveMatch`，每个线程的值取线程下标的最低位，写出 128 位的分组掩码（每个线程四个双字），64 个线程 | 按设备报告的 `WaveLaneCountMin` 与线程下标铺位 |
| `sm6_wave_multiprefix` | 6.5 | `WaveMultiPrefixSum`，在同一分组内对线程下标求前缀和（不含自己），64 个线程 | 按 `WaveLaneCountMin` 求同组中排在之前的线程之和 |
| `sm6_fp16` | 6.2 | `-enable-16bit-types`，FP16 的乘与减，64 个线程 | 低 16 位是整数 `2×下标+1` 的 FP16 位模式，高 16 位是 `0x3c00` |
| `sm6_denorm` | 6.2 | 两份着色器（`-denorm ftz` 与 `-denorm preserve`），各派发一轮 | 见下文"sm6_denorm 的输入与期望" |
| `sm6_dot4add` | 6.4 | `dot4add_u8packed`，64 个线程 | 第一项四个字节都是下标加 1，第二项是 2、3、4、5，累加值是 3 乘下标，逐字节相乘求和 |
| `sm6_int64_atomic` | 6.6 | 原始缓冲上的 `InterlockedAdd64` 与 `InterlockedCompareExchange64`，64 个线程 | 双字 0 起的 64 位值为 64；双字 2 起为 1 到 64 之和；双字 4 起为着色器里比较交换写入的常量 `0x1122334455667788` |
| `sm6_wavesize16` | 6.6 | `[WaveSize(16)]`，写出波宽与波内下标 | 波宽为 16，波内下标为线程下标模 16 |
| `sm66_deriv_1d` | 6.6 | `[numthreads(64,1,1)]`，一维四元组上的细导数与粗导数 | 通道 0～3、60～63 的四个值与四列之和，见 [SM 6.6～6.8 其它](../../sm6/sm66-68/testing.md) |
| `sm66_deriv_2d` | 6.6 | `[numthreads(8,8,1)]`，二维 2x2 四元组上的细导数与粗导数 | 五个位置的四个值与四列之和，见 [SM 6.6～6.8 其它](../../sm6/sm66-68/testing.md) |
| `sm66_calc_lod` | 6.6 | 64x64、7 级 `R32_FLOAT` 点采样纹理，`CalculateLevelOfDetailUnclamped`、`CalculateLevelOfDetail` 与隐式 LOD 的 `Sample`；采样器 `MipLODBias` 先取 0、再取 1，`S` 都依次取 4、0.5、256，共六轮 | 偏置 0：`2 2 2`、`-1 0 0`、`8 6 6`；偏置 1：`3 3 3`、`0 0 0`、`9 6 6`（本机 WARP 的读数） |
| `sm66_pack` | 6.6 | 六个打包与解包函数，单线程 | 四组边界值与两个解包，见 [SM 6.6～6.8 其它](../../sm6/sm66-68/testing.md) |
| `sm66_helper_cs` | 6.6 | `IsHelperLane()`，64 个线程 | 64 个 0 |
| `sm66_int64_heap` | 6.6 | 描述符表里的 `RWByteAddressBuffer` 上的 `InterlockedAdd` 与 `InterlockedMax` | 偏移 0 为 `0x00000040000007e0`，偏移 8 为 `0x00003f0000000000` |
| `sm67_quad_vote` | 6.7 | `QuadAny`、`QuadAll` 在四元组内的 64 位掩码 | `0xf0ffff0ffff0ffff` 与全 0；第二组两项都是 `0x00000000ffffffff` |
| `sm67_helper_ps` | 6.7 | 4x4 离屏目标上画一个点，像素着色器写 `WaveActiveCountBits`、`WaveActiveSum(IsHelperLane())`、`QuadAny(IsHelperLane())`、`QuadAll(!IsHelperLane())`；一条管线带 `[WaveOpsIncludeHelperLanes]`，一条不带 | 带属性 `(4, 3, 1, 0)`，不带 `(1, 0, 1, 0)` |
| `sm67_cmp_level` | 6.7，另要 `AdvancedTextureOpsSupported` | `SampleCmpLevel` 在三个 LOD 上的比较结果 | `0 0 1` |
| `sm67_raw_gather` | 同上 | `GatherRaw` 取 2x2 的四个 32 位整数 | `0x209 0x20a 0x206 0x205` |
| `sm67_prog_offset` | 同上 | `Load` 的变量偏移只取低 4 位 | `0x1088 0x1079 0x10ff 0x1000 0x10f1 0x1087` |
| `sm67_int_sample` | 同上 | 整数采样与整数边框色，`.r` 三个值 | `0x100 0x107 0xdead` |
| `sm67_msaa_uav` | 6.7，另要 `WriteableMSAATexturesSupported` | 4 倍、8x8 `R32_UINT` 纹理的写、整数原子与 `Texture2DMS` 的读回 | `(0,0)` 采样 0 为 `0x00010000`，采样 1～3 为 `1 2 3`，`(7,7)` 采样 3 为 `0x3f3` |
| `sm68_cmp` | 6.8，另要 `SampleCmpGradientAndBiasSupported` | 64x64、七级 `R32_FLOAT` 比较采样，`SampleCmpGrad` 与 `SampleCmpBias` 的四个取值 | 每个线程为 `1 0 1 0` |
| `sm68_start_vertex` | 6.8 | 4x4 离屏目标上画一个满屏三角形，顶点段读 `SV_StartVertexLocation` 与 `SV_StartInstanceLocation` | 逐像素核对顶点段写出的值 |
| `sm61_bary` | 6.1；`BarycentricsSupported` 为假时 `SKIP reason=cap` | 4x4、`R32G32B32A32_UINT` 目标，一个三角形（`w = 1, 4, 1`），两条管线分别写透视与线性的 `SV_Barycentrics` | 内部像素各分量的大小次序与期望相同，外部像素保持 0；读数与期望之差写进明细，最大差写进 `PASS` 行，不设门槛 |
| `sm61_attr_at_vertex` | 6.1，同上 | 同一三角形，`nointerpolation uint4` 属性；一条管线写 `GetAttributeAtVertex(a,0～2).x` 与平直插值的 `a.x`，另一条写重建值与普通插值之差的绝对值乘 20 | 内部像素为 `0x100`、`0x101`、`0x102`、`0x100`；差乘 20 写进 8 位 UNORM 后为 0 |
| `sm61_bary_strip` | 6.1，同上 | 4 个顶点的三角形带，屏幕 `(0,0) (0,4) (4,0) (4,4)`，按顶点属性取顶点号 | 第一个三角形为 `0 1 2`，第二个为 `1 3 2`，边上像素只记录 |
| `sm68_cmp_sampler_bias` | 6.8；`SampleCmpGradientAndBiasSupported` 为假时 `SKIP reason=cap` | 64x64、七级 `R32_FLOAT` 纹理（第 i 级 `(i+1)*0.1`），采样器 `MipLODBias = 1`；写 `SampleCmpGrad`（梯度 1/64）、`SampleGrad`（同一梯度）与 `SampleCmpLevel`（LOD 0） | `1`、`0x3e4ccccd`、`1`；不含偏置时为 `0`、`0x3dcccccd`、`0`，`FAIL` 行写出三项读数 |
| `sm67_raw_gather64` | 6.7，另要 `AdvancedTextureOpsSupported` 与 `Int64ShaderOps` | 4x4、`R32G32_UINT` 纹理，纹素 `(0x300 + y*4 + x, 0xbeef0000 + y*4 + x)`；`Texture2D<uint64_t>` 的 `GatherRaw`，uv `(0.5,0.5)` | 四个 64 位值按纹素公式算得，次序同 `sm67_raw_gather` |
| `sm67_msaa_uav_rect` | 6.7；`WriteableMSAATexturesSupported` 为假时 `SKIP reason=cap` | 4 倍、8x8 `R32_UINT` 纹理，先写图样，再对 UAV 做 `ClearUnorderedAccessViewUint` 值 `0xabcd`、矩形 `left=2 top=2 right=6 bottom=5`，用 `Texture2DMS<uint,4>` 读回 | 矩形内 12 个纹素 × 4 个采样为 `0x0000abcd`，其余按图样；`FAIL` 行写第一个不符的纹素、采样、期望与实际 |
| `bt3_unpopulated` | 层级 3（`ResourceBindingTier` 不小于 3） | 根签名两张表：四个 UAV 的范围与两个 CBV 的范围，两个范围都标 `DESCRIPTORS_VOLATILE`；只填 UAV 0 与 CBV 0，其余四个堆项从不写入；`cs_6_0` 只访问这两项，16 个线程写 UAV 0，值取 CBV 0 的 `base`（`0x100`）加线程号 | 16 个 `uint` 依次为 `0x100` 到 `0x10f` |
| `bt3_heap_srv_uav` | 层级 3 且最高着色器模型不低于 6.6 | `cs_6_6`；输入 SRV 在堆的第 1 项、目的 UAV 在第 0 项；16 个输入为 `0x1000` 加下标 | 输出等于输入，`0x1000` 到 `0x100f` |
| `bt3_heap_sampler` | 同上；另要适配器能到 `11_0` | `cs_6_6`；2x2 的 `R8G8B8A8_UNORM` 纹理四个纹素都是红，`SamplerDescriptorHeap` 的点采样器，坐标 `(0.25, 0.25)` | `float4(1, 0, 0, 1)` |
| `sm69_isspecial_f16` | 6.9 | `cs_6_9`，十二个 16 位输入的 `isnan`、`isinf`、`isfinite`、`isnormal` 四位 | 见 [SM 6.9](../../sm6/sm69/testing.md) 的输入与结果表 |
| `sm69_long_vector8` | 6.9 | `cs_6_9`，两个线程，每线程八个 `float`，`out = in * 2 + 1`，`in[k] = k * 0.5 - 1` | 十六个元素依次为 `0xbf800000` 到 `0x41600000` |
| `sm66_typed_i64_tex` | 6.6，另要 `AtomicInt64OnTypedResourceSupported` | 4x4 `R32G32_UINT` 二维纹理，`RWTexture2D<uint64_t>`；`numthreads(16,1,1)`，派发 4 组，线程 `t` 对纹素 `i = t % 16` 按 `i / 4` 做 `InterlockedAdd`、`InterlockedMax`、`InterlockedOr`、`InterlockedXor` | 16 个纹素的 64 位终值，见下文"类型化资源 64 位原子的输入与期望" |
| `sm66_typed_i64_buf` | 同上 | 16 个元素的缓冲，`R32G32_UINT` 的类型化 UAV，`RWBuffer<uint64_t>`；运算与上一项相同 | 与上一项相同的 16 个终值 |
| `sm66_typed_i64_cmpxchg` | 同上 | 4x4 `R32G32_UINT` 二维纹理上的 `InterlockedCompareExchange`，16 个线程各访问一个纹素，返回的原值写进 `RWByteAddressBuffer` | 16 个纹素终值与 16 个返回的原值，见下文 |
| `sm60_wave_vs` | 6.0，另要 `WaveOps` | 顶点着色器（`vs_6_0`）里的 `WaveActiveCountBits`、`WavePrefixCountBits`、`WaveReadLaneFirst`、`WaveActiveSum`；16 个点 | 位置、varying 与 UAV 三处一致，按波分组的关系成立，见下文"各图形阶段波操作的输出与判据" |
| `sm60_wave_ds` | 同上 | 域着色器（`ds_6_0`）里的同一组波操作；5 个一控制点的三角形补丁，细分因子都是 1，输出拓扑是点，共 15 个域点 | 同上 |
| `sm60_wave_gs` | 同上 | 几何着色器（`gs_6_0`）里的同一组波操作；16 个输入点，每个发出一个点 | 同上 |

- 期望值都按同一输入在程序里用 C 求得，不手写结果。`sm66_typed_i64_*` 三项例外：期望是按下文的运算规则用 64 位整数计算得到的终值表，程序里存表，不在运行时重算。
- 每项先查最高着色器模型。当它低于该项的档位时，输出 `TEST <名> SKIP reason=shader_model need=<档位> have=<设备的最高档>`，不建管线。
- `bt3_*` 三项先查设备回答的 `ResourceBindingTier`：低于 3 时输出 `TEST <名> SKIP reason=binding_tier tier=<读到的值>`，不判定；层级够而档位不够时按上一行的 `reason=shader_model` 跳过。层级查询失败时记 `FAIL`。
- 6.7、6.8 的纹理项另查一位能力（`D3D12_FEATURE_D3D12_OPTIONS14` 的 `AdvancedTextureOpsSupported` 或 `WriteableMSAATexturesSupported`，`D3D12_FEATURE_D3D12_OPTIONS21` 的 `SampleCmpGradientAndBiasSupported`），`sm66_typed_i64_*` 三项另查 `D3D12_FEATURE_D3D12_OPTIONS9` 的 `AtomicInt64OnTypedResourceSupported`，`sm60_wave_*` 三项另查 `D3D12_FEATURE_D3D12_OPTIONS1` 的 `WaveOps`，`sm61_*` 三项另查 `D3D12_FEATURE_D3D12_OPTIONS3` 的 `BarycentricsSupported`，`sm67_raw_gather64` 另查 `D3D12_FEATURE_D3D12_OPTIONS1` 的 `Int64ShaderOps`。能力为假时输出 `TEST <名> SKIP reason=cap field=<字段名> value=0`，不判定；能力查询本身失败时记 `FAIL`。
- 九项纹理与八项图形项另要求适配器能到 `11_0`：核心级适配器上运行时在调用驱动之前拒绝采样器堆、RTV 堆、带采样器范围的根签名（纹理项）与图形对象（图形项），这些项输出 `TEST <名> SKIP reason=core_level`。判定看适配器报出的最高等级与 `-core` 开关，不是建设备时请求的等级。`bt3_heap_sampler` 用采样器堆，按同一判定跳过。
- 其余各项建一条计算管线状态，派发一组（`sm66_typed_i64_tex` 与 `sm66_typed_i64_buf` 派发四组），把输出缓冲复制到回读缓冲，与期望逐项比对。全部相符为 `PASS`；否则为 `FAIL`，原因写第一处不符的下标、实测值与期望值，或失败的那一步与返回值。
- 八项图形项只画进 4x4 的离屏渲染目标，拷进回读缓冲逐像素比，不建交换链、不呈现，屏幕上没有可见画面。渲染目标建资源时给出与清屏相同的清除值（四个分量都是 0）；管线状态不绑深度模板视图，深度测试关闭。
- `bt3_unpopulated` 的范围标 `DESCRIPTORS_VOLATILE` 的原因：
  - 1.1 版根签名不带这个标志时描述符是静态的。原文要求根描述符表所指的描述符在设表时（录制期间）就已初始化，没有按绑定层级区分 [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:3233-3245]。
  - 层级 3 的原文只要求着色器执行时实际访问的项有效，其余项可以不初始化 [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:2858-2867]。
  - 规范没有写这两条怎样叠加。本项按"静态描述符的要求同样适用于层级 3"处理，让留空的项落在可变的范围里 `[推断]`。不标时，本机 WARP 的 D3D12 调试层对静态范围里的留空项报错误 646。
- 各计算项都先调 `SetDescriptorHeaps`，再设根签名：根签名带 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` 或 `SAMPLER_HEAP_DIRECTLY_INDEXED` 时这是规范要求的次序 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md 的 "SetDescriptorHeaps and Set*RootSignature" 一节]，次序反了调试层报错误 1419。
- 波相关两项要求 `OPTIONS1` 查询成功且报告波宽，否则记 `FAIL`：没有波宽时无法计算期望值。
- `sm6_wavesize16` 在档位够时另核波宽区间：D3D12 运行时按设备报告的 `[WaveLaneCountMin, WaveLaneCountMax]` 校验着色器声明的波宽，区间外的在 `CreateComputePipelineState` 上以 `E_INVALIDARG` 拒绝 [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_WaveSize.md]。因此 16 不在区间内时这一项输出 `TEST sm6_wavesize16 SKIP reason=wave_size need=16 lanes=<min>..<max>`，不建管线。档位的判断在前，区间的判断在后。

### sm6_denorm 的输入与期望

这一项核对着色器模型 6.2 一级的硬件前提：FP32 冲零与保留有差别，FP16 的反规格化在两种模式下都保留（见[着色器模型报告的设计](../../sm6/sm-caps/design.md)的"6.2 一级不检查 denormBehaviorIndependence"）。

输入由程序在派发前写进同一个原始 UAV，避免编译期把乘法折叠掉：

| 双字 | 取值 | 含义 |
|---|---|---|
| 0 | `0x00000001` | FP32 最小的反规格化数 |
| 1 | `0x3F800000` | FP32 的 1.0 |
| 2 | `0x00000001`（低 16 位 `0x0001`） | FP16 最小的反规格化数 |
| 3 | `0x00003C00`（低 16 位 `0x3C00`） | FP16 的 1.0 |

着色器把双字 0 与 1 按 FP32 相乘写进双字 4，把双字 2 与 3 的低 16 位按 FP16 相乘写进双字 5：

| 着色器 | 双字 4 | 双字 5 |
|---|---|---|
| `sm6_denorm_ftz` | `0x00000000` | `0x00000001` |
| `sm6_denorm_preserve` | `0x00000001` | `0x00000001` |

两份都对才 `PASS`。一份失败时另一份仍然运行，两份的明细行都写出。

### 类型化资源 64 位原子的输入与期望

D3D12 规定类型化资源上的 64 位原子只用 `R32G32_UINT` 格式，着色器里声明为 `int64_t` 或 `uint64_t` [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:125-127]。三项的目标都按这条规则建：纹理与缓冲 UAV 视图的格式都是 `R32G32_UINT`，一个 64 位值占一个纹素或一个元素（8 字节）。

- 初值：下标 `i`（纹理坐标 `(i % 4, i / 4)`）处为 `v0[i] = (i << 32) | 0xFFFFFFF0`，经上传缓冲拷进目标。纹理按 `GetCopyableFootprints` 给出的行距上传与读回。
- `sm66_typed_i64_tex` 与 `sm66_typed_i64_buf`：线程 `t = 0..63`，目标下标 `i = t % 16`，按行号 `i / 4` 选运算。四种运算都可交换，终值与线程的执行次序无关。0 行初值的低 32 位是 `0xFFFFFFF0`，加法向高 32 位进位，按两路 32 位相加得不出这个终值。

  | 行 | 运算 | 操作数 |
  |---|---|---|
  | 0 | `InterlockedAdd` | `0x0000000100000001 * (t + 1)` |
  | 1 | `InterlockedMax` | `(t << 40) \| t` |
  | 2 | `InterlockedOr` | `1 << t` |
  | 3 | `InterlockedXor` | `t * 0x9E3779B97F4A7C15`，按 2^64 回绕 |

- `sm66_typed_i64_cmpxchg`：线程 `t = 0..15` 只访问纹素 `t`。偶数线程的比较值是 `v0[t]`，交换成功；奇数线程是 `v0[t] + 1`，交换失败。交换值是 `0xC0DE000000000000 | t`。返回的原值写进 `u1` 原始缓冲的第 `t` 个 64 位，低 32 位在前。

前两项的期望终值（下标 0～15，每行四个）：

```
0x0000006500000054 0x0000006A00000058 0x0000006F0000005C 0x0000007400000060
0x0000340000000034 0x0000350000000035 0x0000360000000036 0x0000370000000037
0x01000108FFFFFFF0 0x02000209FFFFFFF0 0x0400040AFFFFFFF0 0x0800080BFFFFFFF0
0x0000886CD11FFA30 0x986180CDD6EFE230 0x11104E2EE83FFA70 0x8E7E310FED5FF2B0
```

`sm66_typed_i64_cmpxchg` 的期望：偶数 `t` 的纹素终值为 `0xC0DE000000000000 | t`，奇数 `t` 保持 `v0[t]`；16 个线程取得的原值都是 `v0[t]`（`0x00000000FFFFFFF0` 到 `0x0000000FFFFFFFF0`）。

三项都用两张单范围描述符表：`u0` 是目标的类型化 UAV，`u1` 是原值缓冲的原始 UAV；前两项的着色器不访问 `u1`，根签名的形状与第三项相同。每项在 `TEST` 行之前写一行运行明细与一行结果明细：

```
D12P-SM6 a<n> test=<名> stage=run close_hr=0x<hr> fence_hr=0x<hr> wait=<n>
D12P-SM6 a<n> test=<名> target=<texture2d|buffer> groups=<4|1> row_pitch=<字节> got0=0x<值> got15=0x<值> first_diff=<下标> ret0=0x<值> ret15=0x<值> first_ret_diff=<下标>
```

`first_diff` 与 `first_ret_diff` 是第一处不符的下标，全部相符时为 16；`ret0`、`ret15` 只在比较交换一项有意义，其余两项为 0；`row_pitch` 在缓冲一项为 0。失败时 `TEST` 行的原因写 `field=value index=<下标>`（纹理另写 `texel=(x,y)`）或 `field=returned index=<下标>`，以及十六进制的 `got` 与 `want`；建对象失败时写 `shader=<名> stage=<步> hr=0x<hr>`。

### 各图形阶段波操作的输出与判据

D3D 规定除四元组操作以外的波操作在所有着色器阶段可用 [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:16]。`sm60_wave_vs`、`sm60_wave_ds`、`sm60_wave_gs` 三项在顶点、域、几何着色器里各算四个值：`c = WaveActiveCountBits(true)`、`p = WavePrefixCountBits(true)`、`f = WaveReadLaneFirst(v)`、`s = WaveActiveSum(v)`。`v` 是这一项的调用号：

| 子测试 | 绘制 | 调用号 `v` | 调用数 |
|---|---|---|---|
| `sm60_wave_vs` | `POINTLIST`，16 个顶点 | `SV_VertexID` | 16 |
| `sm60_wave_ds` | `1_CONTROL_POINT_PATCHLIST`，5 个补丁；外壳着色器 `domain("tri")`、`outputtopology("point")`，细分因子都是 1，每个补丁只有三个角上的域点 | `SV_PrimitiveID * 3 + k`，`k` 是域坐标中等于 1 的分量的序号 | 15 |
| `sm60_wave_gs` | `POINTLIST`，16 个点，几何着色器每个输入点发出一个点 | `SV_PrimitiveID` | 16 |

每个调用画一个点，落在 4x4 渲染目标的像素 `(v % 4, v / 4)`。四个值写进三处：

- 位置：着色器把四个值按位打包（`c` 5 位、`p` 与 `f` 各 4 位、`s` 7 位，共 20 位），以 `打包值 / 2^20` 写进 `SV_Position.z`；像素着色器从 `SV_Position.z` 解出打包值，写进渲染目标 1 的 `x`。这个值来自算位置的那一段着色器。
- varying：`nointerpolation` 的四个值由像素着色器写进渲染目标 0；调用号写进渲染目标 1 的 `y`。
- UAV：着色器把四个值写进根 UAV 原始缓冲的第 `v` 项（16 字节）。

两个渲染目标都是 `R32G32B32A32_UINT`。硬件把一个着色器拆成算位置与算 varying 两段分别执行，或者多执行了不存在的调用时，三处的值会不同。判据与一个波里有哪些调用无关，不写固定数值，次序如下：

1. 每个 `v`：渲染目标 1 的 `y` 等于 `v`；渲染目标 0 与 UAV 第 `v` 项相同；渲染目标 0 按同一规则打包后等于渲染目标 1 的 `x`。调用数以外的像素保持清除值 0。
2. 按 `f` 分组（`f` 是波内某个调用的 `v`，同一个波的 `f` 相同），对每个 `v`：
   - `1 <= c <= min(调用数, WaveLaneCountMax)`；
   - 组内各调用的 `c` 相同，且等于组的大小；
   - 组内的 `p` 恰好是 `0..c-1` 各一次；
   - `s` 等于组内 `v` 之和；
   - 组内恰有一个调用的 `p` 为 0，它的 `v` 等于 `f`。

最后一条的依据：`WaveReadLaneFirst` 返回下标最小的活动非辅助通道的值，`WavePrefixCountBits` 在下标最小的活动非辅助通道上为 0 [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:191-194] [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:300-303]，两者指同一个通道。通道下标与 `v` 的大小次序无关，因此不要求 `f` 是组内最小的 `v`。本机 NVIDIA 的 `sm60_wave_ds` 一个波 15 个调用，`f` 是 2，不是最小的 0。

能力不足时打 `SKIP`：最高档低于 6.0 写 `reason=shader_model`，`WaveOps` 为假写 `reason=cap field=WaveOps value=0`，适配器只到核心级写 `reason=core_level`。D3D12 在 `11_0` 及以上没有单独的几何与细分能力位，这两段不另查。

每项在 `TEST` 行之前写根签名、管线状态与运行三行明细，判读完再写一行分组：

```
D12P-SM6 a<n> test=<名> item=rs stage=<serialize|create> hr=0x<hr>
D12P-SM6 a<n> test=<名> stage=pso hr=0x<hr> removed=0x<hr>
D12P-SM6 a<n> test=<名> stage=run close_hr=0x<hr> fence_hr=0x<hr> wait=<n>
D12P-SM6 a<n> test=<名> calls=<调用数> lanes_max=<WaveLaneCountMax> groups=<波数> waves=<f>:<c>,...
```

`waves` 按 `v` 的次序列出每个波 `p` 为 0 的那个调用所在组的 `f` 与 `c`。失败时 `TEST` 行的原因写 `check=<vid|uav|position|undrawn|count_range|count_vs_group|prefix|sum|first>`、第一个不符的 `v` 与四个值；`uav` 另写 UAV 的四个值，`position` 另写两个打包值，分组各项另写组的大小、组内 `v` 之和与 `c` 的上限。建对象失败时写 `stage=<步> hr=0x<hr>`。

### 明细行（-sm6）

每个子测试在 `TEST` 行之前写几行明细，`D12P-SM6 a<n> test=<名> shader=<着色器>` 开头：

| 阶段 | 行内字段 |
|---|---|
| `stage=setup` | 队列与命令对象、缓冲、预填映射、描述符堆的返回值，描述符增量与缓冲字节数 |
| `stage=view` | 建 UAV 视图之后 `GetDeviceRemovedReason` 的返回值 |
| `stage=pso`（或 `container`、`serialize`） | 建根签名与计算管线状态的返回值 |
| `dispatch=1,1,1` | 关闭列表、栅栏与等待的结果，回读映射的返回值，不符的个数 `diff`、第一处不符的下标 `first`、实测值 `got` 与期望值 `want` |
| `readback=` | 仅在有不符时写：回读的前 8 个双字与期望 |

## 子命令 -ebar

| 子命令 | 做什么 |
|---|---|
| `-ebar` | 对每个硬件适配器建一次 `11_0` 设备，打印首行，再按次序运行七个子测试；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-qry`、`-gts`、`-sm6`、`-present`、`-dflip` 互斥 |
| `-ebar -warp` | 同上，仅测试 WARP 适配器，用于电脑上的自测 |

- 整组只在设备报增强屏障（`D3D12_FEATURE_D3D12_OPTIONS12` 的 `EnhancedBarriersSupported`）时运行；查询失败或取不到 `ID3D12GraphicsCommandList7` 时整组打 `SKIP`。
- 不建窗口，不在屏幕上绘制任何内容，不提交呈现命令。写入仅限于本程序自建的缓冲与纹理；各子测试在同一台设备上建拆自己的对象，返回前全部释放。
- 每个目标适配器在建首行之后运行七个子测试；某个子测试开始前设备被移除时，重建一台 `11_0` 设备。

### 首行（-ebar）
每台设备先打印一行能力：

```
D12P-EBAR a<n> enhanced_barriers=<0|1> options12_hr=0x<hr> list7=<0|1> device10=<0|1>
```

| 字段 | 来源 |
|---|---|
| `enhanced_barriers` | `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12)` 写回的 `EnhancedBarriersSupported`；查询失败时为 0 |
| `options12_hr` | 查询的返回值 |
| `list7` | 在临时命令列表上查询 `ID3D12GraphicsCommandList7` 的结果 |
| `device10` | 查询 `ID3D12Device10` 的结果；建资源时要给初始布局，这一接口用于建这类资源 |

`11_0` 设备建不成时这一行只有 `enhanced_barriers=0 device_hr=0x<hr>`，随后打 `SKIP`。

整组不运行时打印一行 `D12P-EBAR a<n> SKIP <原因>`，不计入 `RESULT`。四种原因：

| 原因 | 条件 |
|---|---|
| `reason=enhanced_barriers_not_supported` | 设备不报增强屏障，或取不到 `ID3D12GraphicsCommandList7` |
| `reason=device10_unavailable` | 取不到 `ID3D12Device10` |
| `reason=core_level` | 适配器的最高等级只到核心级，或给了 `-core` |
| `reason=device_create_11_0 hr=0x<hr>` | `11_0` 设备建不成 |

### 子测试（-ebar）
| 子测试 | 做什么 | 期望 |
|---|---|---|
| `buffer_uav_to_srv` | 计算着色器把 `i*3+1` 写进 1024 个 `uint` 的 UAV；缓冲屏障从 `COMPUTE_SHADING`、`UNORDERED_ACCESS` 到 `COMPUTE_SHADING`、`SHADER_RESOURCE`；第二个着色器按 SRV 读、乘 2 写进第二个 UAV；缓冲屏障到 `COPY`、`COPY_SOURCE`；拷进回读缓冲 | 每个元素是 `(i*3+1)*2` |
| `global_uav` | 同一个 UAV 上两次派发：第一次写 `i*3+1`，第二次加 1，中间一个全局屏障（两侧都是 `COMPUTE_SHADING`、`UNORDERED_ACCESS`） | 每个元素是 `i*3+2` |
| `texture_rt_to_srv` | 64×64 的 `R32G32_UINT` 渲染目标，像素着色器把列与行写进两个通道；纹理屏障 `RENDER_TARGET` → `SHADER_RESOURCE`（`SyncBefore` 为 `RENDER_TARGET`、`SyncAfter` 为 `COMPUTE_SHADING`）；计算着色器 `Load` 纹理，把 `列*100+行` 写进 UAV 缓冲 | 4096 个元素，第 `i` 个是 `(i%64)*100 + i/64` |
| `subresource_range` | 4 级 mip 的 64×64 `R8G8B8A8_UNORM` 纹理建在 `COPY_DEST` 布局，从上传缓冲只拷进 mip 2；纹理屏障只对 mip 2（`{2, 1, 0, 1, 0, 1}`）从 `COPY_DEST` 到 `COPY_SOURCE`；拷回逐字节比对 | mip 2 的每个字节按 `x*3 + y*7 + c*11 + 5`，只判 mip 2 |
| `aliased_discard` | 资源堆层级 2 的堆上偏移 0 放 64 KiB 缓冲与 64×64 渲染目标纹理；先把上传缓冲里的伪随机字节拷进放置缓冲；缓冲屏障从 `COPY`、`COPY_DEST` 到 `NONE`、`NO_ACCESS`；纹理屏障从 `NONE`、`NO_ACCESS`、`UNDEFINED` 到 `RENDER_TARGET`、`RENDER_TARGET`、`RENDER_TARGET`，`Flags` 含 `D3D12_TEXTURE_BARRIER_FLAG_DISCARD`；整幅画一个常量颜色；`RENDER_TARGET` → `COPY_SOURCE`；拷回逐像素比对 | 每个像素是常量颜色在 `R8G8B8A8_UNORM` 上的字节值，每个通道容差 1 |
| `aliased_discard_compute` | 计算列表与普通堆，偏移 0 放 64 KiB 缓冲与 64×64 的 `D32_FLOAT` 深度模板纹理 B；先写旧缓冲数据并停用它，再以 `UNDEFINED` → `COPY_SOURCE` 的 `DISCARD` 激活 B，最后把整个子资源复制进回读缓冲 | 建立、录制、执行与读回均成功，`removed=0x00000000`；打印行内字节数与非零字节数，不按非零字节数判定 |
| `aliased_discard_copy` | 复制列表与只 RT/DS 纹理堆，偏移 0 放 64×64 的 `R8G8B8A8_UNORM` 渲染目标纹理 A 与同尺寸的 `D32_FLOAT` 深度模板纹理 B；伪随机字节按 A 的足迹复制进 A，A 从 `COMMON` 停用到 `UNDEFINED`，再以 `UNDEFINED` → `COMMON` 的 `DISCARD` 激活 B，最后把整个子资源复制进回读缓冲 | 与上一项相同 |

- 资源堆层级不是 2 时 `aliased_discard`、`aliased_discard_compute`、`aliased_discard_copy` 打 `SKIP`，不建堆，不计数。查询失败时原因写 `reason=heap_tier_hr`，查询成功而层级不是 2 时写 `reason=heap_tier1`；两种都带 `heap_tier=<取值> heap_tier_hr=0x<hr>`。
- `aliased_discard_copy` 的纹理 A 在所有适配器上都带 `ALLOW_RENDER_TARGET`，堆都使用 `D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES`。运行时拒绝只设 `D3D12_HEAP_FLAG_DENY_BUFFERS` 的堆；这种只 RT/DS 纹理堆不放缓冲，驱动仍在丢弃写零时按需建立覆盖整个堆的 `VkBuffer`。
- 两个新项的纹理 B 都是 64×64、1 级 mip、带 `ALLOW_DEPTH_STENCIL` 的 `D32_FLOAT`，以 `UNDEFINED` 初始布局放在堆的偏移 0。深度模板纹理的 `CopyTextureRegion` 必须复制整个子资源矩形 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-copytextureregion.md:114]。回读缓冲的足迹由 `GetCopyableFootprints` 取 B 的子资源 0；`bytes` 只累计各行的 `Width × 4` 字节，不计行距填充，`nonzero` 是其中的非零字节数。
- 两个新项只按建立、录制、执行与读回的返回值以及 `removed=0x00000000` 判定，`nonzero` 仅用于观察。WARP 不用 AFBC，读回内容可以包含旧数据；开发板另要求 `nonzero=0`，用于核对 AFBC 头部已经写零。
- 需要比对内容的项，其期望值都在探针里按同一输入用 C 计算：缓冲按元素下标计算，纹理按像素坐标计算。
- 每项一行 `D12P-EBAR a<n> test=<名> PASS|FAIL|SKIP <详情>`，失败时详情写失败的那一步与返回值，或第一处不符的下标（纹理写列、行）、实测值与期望值。
- 组末的 `RESULT` 行由 `main` 打印，`pass` 与 `fail` 只计 `PASS` 与 `FAIL`，`SKIP` 不计数。

### 明细行（-ebar）
每个子测试在判定行之前写几行明细，`D12P-EBAR a<n> test=<名>` 开头：

| 阶段 | 行内字段 |
|---|---|
| `stage=setup` | 队列、列表、`ID3D12GraphicsCommandList7`、`ID3D12Device10`、资源、描述符堆、根签名与管线状态的返回值，元素数或字节数 |
| `stage=run` | 关闭的返回值 `close_hr`、栅栏与等待的结果 `fence_hr`、`wait`，以及 `GetDeviceRemovedReason` 的 `removed` |
| `stage=read` | 回读映射的返回值 `read_hr`；按元素比对的项另写不符的个数 `diff`、第一处不符的下标 `first_bad`、实测值 `got` 与期望值 `want`；两个整张读回项写 `bytes`、`nonzero` |

## 子命令 -tile

| 子命令 | 做什么 |
|---|---|
| `-tile` | 对每个硬件适配器按 `11_0` 建一次设备与直接队列，打印平铺能力并按次序运行十七个基本子测试；与 `-sm6`、`-ebar` 等其余子命令开关互斥 |
| `-tile -tier2` | 在 `-tile` 十七项之后按次序追加层级 2 的六个子测试（五个计算着色器子测试与一个拷贝子测试，共二十三项）；不带 `-tile` 只给 `-tier2` 时按参数错误处理并退出码 2 |
| `-tile -t <毫秒>` | 同上，把整组看门狗限时改为指定毫秒数（1000～600000，缺省 60000）；不带 `-tile`、`-share` 或 `-sharefence` 时按参数错误处理 |
| `-tile -warp` | 同上，仅测试 WARP 适配器，用于电脑上的自测（可与 `-tier2` 同用） |

- `-tile` 排除软件适配器；不带 `-warp` 时不会测试 Basic Render Driver。`-warp` 只测试 WARP 适配器。
- 不建窗口，不在屏幕上绘制任何内容，不提交呈现命令；写入仅限于本程序自己建立的资源与堆。
- 运行前启动看门狗线程，缺省限时 60000 毫秒（可由 `-t` 改）；超时未完成时打印 `D12P-TILE WATCHDOG a<n> test=<名> step=<步> elapsed_ms=<毫秒>` 与 `RESULT pass=<n> fail=<n> exit=4 skip=<n>`，随后以退出码 4 终止进程。
- 每个目标适配器按 `11_0` 建设备后先查一次能力；某项子测试开始前设备已被移除时，重建一台 `11_0` 设备继续其余子测试。

### 首行（-tile）

每台设备先运行 `tile_caps` 并打印一行平铺能力：

```
D12P-TILE a<n> test=tile_caps tier=<0|1|2|3> rgba8_tiled=<0|1> bgra8_tiled=<0|1> rgba16f_tiled=<0|1> bc1_tiled=<0|1> r32f_tiled=<0|1> msaa4_tiled_quality=<档数> opt0_hr=0x<hr> rgba8_hr=0x<hr> bgra8_hr=0x<hr> rgba16f_hr=0x<hr> bc1_hr=0x<hr> r32f_hr=0x<hr> msaa4_hr=0x<hr>
```

| 字段 | 来源 |
|---|---|
| `tier` | `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS)` 的 `TiledResourcesTier`；查询失败时按 0 打印 |
| `rgba8_tiled`、`bgra8_tiled`、`rgba16f_tiled`、`bc1_tiled`、`r32f_tiled` | `D3D12_FEATURE_FORMAT_SUPPORT` 在对应格式下的 `Support2 & D3D12_FORMAT_SUPPORT2_TILED` 位 |
| `msaa4_tiled_quality` | `R8G8B8A8_UNORM` 4 倍采样加 `D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_TILED_RESOURCE` 查得的 `NumQualityLevels` |
| `opt0_hr`、`rgba8_hr`、`bgra8_hr`、`rgba16f_hr`、`bc1_hr`、`r32f_hr`、`msaa4_hr` | 上述七次 `CheckFeatureSupport` 调用的返回值 |

整组或余下子测试不运行时的跳过行与原因：

| 跳过输出 | 条件 |
|---|---|
| 本组全部十七项（带 `-tier2` 时二十三项） `TEST <名> SKIP a<n> reason=core_level` | 适配器的最高等级只到核心级，或命令行给了 `-core` |
| 本组全部十七项（带 `-tier2` 时二十三项） `TEST <名> SKIP a<n> hr=0x<hr>` | `11_0` 设备建不成且适配器不是核心级 |
| 除 `tile_caps` 外的其余基本十六项（带 `-tier2` 时连同六项 `tier2_*` 共二十二项） `TEST <名> SKIP a<n> reason=tier` | 设备回答的 `TiledResourcesTier` 为 0（`tile_caps` 仍按七次查询成功与否输出 `PASS` 或 `FAIL`） |
| 六项 `tier2_*` 子测试 `TEST <名> SKIP a<n> reason=tier` | 命令行带 `-tier2` 且设备回答的 `TiledResourcesTier` 小于 2（基本十七项正常执行） |
| 本组全部十七项（带 `-tier2` 时二十三项） `TEST <名> SKIP a<n> reason=no_watchdog` | 看门狗线程初始化失败 |

### 子测试（-tile）

| 子测试 | 做什么 | 期望 |
|---|---|---|
| `tile_caps` | 查上述 `TiledResourcesTier`、五种格式的 `D3D12_FORMAT_SUPPORT2_TILED` 位与 `R8G8B8A8_UNORM` 4 倍采样平铺质量档，打印首行 | 七次 `CheckFeatureSupport` 全部返回成功即 `PASS`；各项取值只打印，不按取值本身判定 |
| `tile_create_buffer` | 建 200000 字节保留缓冲（`D3D12_RESOURCE_STATE_COMMON`），调 `GetResourceTiling` 并打印总块数与 `D3D12_PACKED_MIP_INFO` | 建立成功、`removed=0x00000000`、`num_tiles == 4` 且 `NumPackedMips == 0` |
| `tile_create_tex_a` | 建 1024×1024 `R8G8B8A8_UNORM` 11 级保留纹理（`D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE`），打印总块数、`D3D12_PACKED_MIP_INFO` 五项与各标准级的块数、起始块号 | 按 `tier` 取层级 1 或层级 2（`tier` 为 1 取层级 1，不小于 2 取层级 2）：标准块形状 `128x128x1`，`NumStandardMips >= 4` 且与 `NumPackedMips` 之和为 11，前 4 级为 `8x8@0`、`4x4@64`、`2x2@80`、`1x1@84`，`NumPackedMips == 0` 时打包起点为 0、非 0 时接在最后一个标准级之后；`NumPackedMips` 与 `NumTilesForPackedMips` 只打印 |
| `tile_create_tex_c` | 同上，建 2048×2048 `BC1_UNORM` 12 级保留纹理 | 标准块形状 `512x256x1`，`NumStandardMips >= 3` 且总级数 12，前 3 级为 `4x8@0`、`2x4@32`、`1x2@40`，打包起点规则同上 |
| `tile_create_tex_d` | 同上，建 512×256 `R16G16B16A16_FLOAT` 10 级保留纹理 | 标准块形状 `128x64x1`，`NumStandardMips >= 3` 且总级数 10，前 3 级为 `4x4@0`、`2x2@16`、`1x1@20`，打包起点规则同上 |
| `tile_create_tex_e` | 同上，建 4096×4096 `R8_UNORM` 13 级保留纹理 | 标准块形状 `256x256x1`，`NumStandardMips >= 5` 且总级数 13，前 5 级为 `16x16@0`、`8x8@256`、`4x4@320`、`2x2@336`、`1x1@340`，打包起点规则同上 |
| `tile_map_rw` | 512×512 `R8G8B8A8_UNORM` 3 级保留纹理配 2 MiB（32 块）`D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES` 默认堆，按序执行四步 `UpdateTileMappings`（用例 1：(1,1) 2×2 映到堆块 10..13；用例 2：mip 0 (2,3) 起线性 4 块跨 mip 1 前两块用 `REUSE_SINGLE_TILE` 7×2、`SKIP`×1、`NULL`×1；用例 3：(0,0) 2×1 映 0..1 再用 (1,0) 单块覆盖映 30；第 4 步：(1,0) 1×2 用 `SKIP`×1、`NULL`×1）；前 3 步经上传缓冲与 `CopyTextureRegion` 把已映射块写成 `堆内块号 × 0x01010101`（`REUSE_SINGLE_TILE` 两块只写其一），每步读回整张 mip 0 与 mip 1 比对 | 已映射块逐字节等于对应堆块图样；`REUSE_SINGLE_TILE` 两块读回相等（用例 2 写前块、用例 3 写后块均相符）；`SKIP` 保留的块仍等于原图样、`NULL` 解映块与未映射块不判；`removed=0x00000000` |
| `tile_map_two_heaps` | 同规格 512×512 保留纹理配两块堆 H1、H2（各 16 块），mip 0 前 8 块 `(0,0) 4×2` 映 H1 的 0～7、后 8 块 `(0,2) 4×2` 映 H2 的 4～11，分别写入不同字节图样后整张读回 | 16 块逐字节等于各自堆块写入的图样，且 `removed=0x00000000` |
| `tile_copy_mappings` | 两张同规格 512×512 保留纹理 `src` 与 `dst` 配 1 块 2 MiB 堆：先把 `src` mip 0 盒 `(1,1) 2×2` 映到堆块 10..13 并写入四组图样，等队列完成后用 `CopyTileMappings` 将映射拷到 `dst` `(0,0)`，直接从 `dst` 读回 mip 0 | `dst` `(0,0) 2×2` 四块逐字节等于写入 `src` 的图样，且 `removed=0x00000000` |
| `tile_copytiles_to_buffer` | 512×512 `R8G8B8A8_UNORM` 1 级保留纹理 16 块全映射并写入唯一像素图样后，用 `CopyTiles` 把盒 `(1,2) 2×1` 拷到缓冲偏移 `131072` 处；另用 200000 字节全映射保留缓冲写唯一图样后，将第 3 块经 `CopyTiles` 拷到线形缓冲 | 纹理盒两块按规则算出的期望值与行距 512（偏移 `131072`、`196608`，覆盖区 `(128..255, 256..383)` 与 `(256..383, 256..383)`）逐像素相符；200000 字节保留缓冲仅校验第 3 块前 3392 有效字节相符（余下 62144 字节不判），且 `removed=0x00000000` |
| `tile_copytiles_from_buffer` | 同规格 512×512 保留纹理全映射并先以 `0x11223344` 填充后，用 `CopyTiles` 把源缓冲偏移 `131072` 处的两块图样拷入盒 `(1,2) 2×1`；另用 200000 字节保留缓冲先以 `0x77` 填充再从线形缓冲用 `CopyTiles` 写入第 3 块并整缓冲读回 | 纹理 `mip 0` 在 `(128..383, 256..383)` 读回图样等于源缓冲两块、盒外仍为 `0x11223344`；200000 字节保留缓冲前 3 块仍为 `0x77`、第 3 块前 3392 有效字节等于写入图样（余下 62144 字节不判），且 `removed=0x00000000` |
| `tile_alias_reuse` | 建 256 KiB（4 块）堆与两张 512×512 `R8G8B8A8_UNORM` 1 级保留纹理，将同一堆块 2 同时映给两张纹理的块 `(1,1)`：经资源 1 上传写入图样、插入 `D3D12_RESOURCE_BARRIER_TYPE_ALIASING` 屏障后，直接从资源 2 读回 | 资源 2 读回逐字节等于经资源 1 写入的图样，且 `removed=0x00000000` |
| `tile_heap_first` | 建 512×512 `R8G8B8A8_UNORM` 1 级保留纹理与 1 MiB（16 块）堆，把全部 16 块映到堆并对块 `(0,0)` 完成一次写入与队列同步；先 `Release` 堆，随后将全部 16 块 `UpdateTileMappings` 解映为 `NULL`、再做一次队列同步并释放资源 | 全部步骤返回成功（并打印堆与资源的 `Release` 返回引用计数），不发生设备移除且 `GetDeviceRemovedReason` 为 `S_OK`（`removed=0x00000000`） |
| `tile_queued_wait` | 128 KiB（2 块）保留缓冲 R，两块 64 KiB `ALLOW_ONLY_BUFFERS` 堆 H1、H2 先经放置缓冲分别写满 `0xA1A1A1A1` 与 `0xB2B2B2B2`。先在队列上把 R 块 0 映到 H1，`Signal(D, 1)` 并等到。再起看护线程（见下文"队列等待期间的两项"），在同一队列上依次：`Wait(F, 1)`（F 由 CPU 以后才信号）、提交 L1（R 块 0 拷到回读缓冲 RB1）、`UpdateTileMappings`（R 块 0 改映 H2）、提交 L2（R 块 0 拷到 RB2）、`CopyTileMappings`（R 块 1 取块 0 的映射）、提交 L3（R 块 1 拷到 RB3）、`Signal(D, 2)`；随后主线程信号 F，等 D 到 2 | 看护未触发（`guard_fired=0`）；D 在 10000 毫秒内到 2；RB1 全为 `0xA1A1A1A1`，RB2、RB3 全为 `0xB2B2B2B2`（块映射与映射拷贝按队列次序生效）；`removed=0x00000000`。`calls_ms` 只记 |
| `tile_queued_pending` | 看护线程同上；队列先 `Wait(F, 1)`，再建一份新的 128 KiB 保留缓冲 R2（驱动在建立时挂上待做的零页绑定），提交一次把 R2 块 0 拷到回读缓冲的列表（这次提交执行待做绑定），`Signal(D, 1)`；随后主线程信号 F，等 D 到 1 | 看护未触发（`guard_fired=0`）；D 在 10000 毫秒内到 1；`removed=0x00000000`。层级 1 上读未映射块的结果未定义，回读的首 4 字节 `rb_head` 只记，不判 |
| `tile_reserved_write_immediate` | 两块（128 KiB）保留缓冲 R，块 0 映到一块 64 KiB 的 `ALLOW_ONLY_BUFFERS` 堆、块 1 映为 `NULL`。第一次执行把 R 转到 `COPY_DEST`，用 `ID3D12GraphicsCommandList2::WriteBufferImmediate` 按 GPU 地址（`GetGPUVirtualAddress` 加偏移）在块 0 与块 1 的偏移 `0x40` 各写一个值（`0x12345678`、`0x9ABCDEF0`）；第二次执行用 `CopyBufferRegion` 把两处各 4 字节拷进回读缓冲。分两次执行，是因为写到 `NULL` 块的值落在零页上，驱动在这一批交出之后才把零页清回 0。软件适配器（WARP）上只写块 0：本机实测 WARP 在 `WriteBufferImmediate` 写 `NULL` 块时进程访问违例（退出码 `0xC0000005`），明细行写 `null_tile_write=0` | 块 0 读回 `0x12345678`；层级 2 且不是 WARP 时块 1 读回 0（层级 2 规定写 `NULL` 块的值被丢弃、读 `NULL` 块为 0）；层级 1 或 WARP 时块 1 的读数只记，明细行在 `null_tile=` 之后写 `(not_judged)`；两次 `Close` 成功、两次执行在限时内完成、`removed=0x00000000` |
| `tile_reserved_so` | 同上的两块保留缓冲 R 作流输出目标：`D3D12_STREAM_OUTPUT_BUFFER_VIEW` 的 `BufferLocation` 取 R 的地址（窗口 64 字节）、`BufferFilledSizeLocation` 取 R 的地址加 `0x100`，都在映到堆的块 0 里。着色器与流输出声明沿用 `-gts` 组 `gts_so_vs` 一项（位置的 x、y，一个间隔，`TEXCOORD0` 的后三个分量，步长 24，见[图形探针](../probe-graphics/README.md)），拓扑换成点、画一个点。录制前经上传缓冲把窗口填成 `0xCDCDCDCD`、填充大小写 0；画完把窗口与填充大小拷进回读缓冲 | 窗口 16 个双字逐个相符：第 0～5 个双字是顶点 0 的 24 字节，其余仍为 `0xCDCDCDCD`；填充大小 24；`removed=0x00000000`。运行行沿用 `-gts` 组的格式，以 `D12P-GTS a<n> test=tile_reserved_so stage=run` 开头 |
| `tier2_null_read` | 仅带 `-tier2` 运行（`tier < 2` 时 `SKIP reason=tier`）：512×512 `R8G8B8A8_UNORM` 1 级保留纹理仅映射块 `(0,0)` 并写入固定颜色；计算着色器 `tile_feedback_cs` 用 `Load` 分别读块 `(0,0)` 与 `NULL` 块 `(1,1)` 中心纹素 | `(0,0)` 读回写入颜色，`(1,1)` 读回全 0，且 `removed=0x00000000` |
| `tier2_filter_straddle` | 仅带 `-tier2` 运行：同上资源在块 `(0,0)` 全写 `255`；计算着色器用线性采样 `SampleLevel` 采样 `uv=(127.5/512, 64.5/512)`、`uv=(128.25/512, 64.5/512)` 与纹素中心 `(128/512, 128/512)` | 第一点 R 等于 `255`；后两点按 `NULL` 纹素为 0 参与双线性过滤在 C 里算得期望 `63.75`（8 位 `UNORM` 读回允许 `[63, 64]` 与对应浮点误差范围），且 `removed=0x00000000` |
| `tier2_feedback` | 仅带 `-tier2` 运行：512×512 `R8G8B8A8_UNORM` 仅映射块 `(1,1)`，用 `tile_feedback_cs` 的 `SampleLevel(..., out status)` 与 `Load(..., out status)` 分别测试规则算出的足迹四点与块内/外坐标，另测一张全映射非平铺纹理 | `NULL` 足迹点若 `CheckAccessFullyMapped` 回真则立即 `FAIL`；非平铺纹理必须回真；期望为真但返回保守假时输出 `PASS conservative=1 count=<n>` |
| `tier2_minlod` | 仅带 `-tier2` 运行：512×512 `R8G8B8A8_UNORM` 3 级全映射，mip 0/1/2 分别写 `0x10`/`0x20`/`0x30`；`tile_minlod_cs` 用点采样 `SampleGrad` 取计算 LOD 为 0 的梯度并在根常量中将逐采样钳制分别设为 `0`、`1`、`2` | 分别读回 `0x10`、`0x20`、`0x30`，且 `removed=0x00000000` |
| `tier2_minmax` | 仅带 `-tier2` 运行：2×2 `R32_FLOAT` 非平铺纹理填入 `1, 2, 3, 4`，`tile_minmax_cs` 用根签名中的 `MINIMUM_MIN_MAG_MIP_LINEAR` 与 `MAXIMUM_MIN_MAG_MIP_LINEAR` 两个静态采样器在中心 `(0.5, 0.5)` 采样 | 最小与最大分别读回 `1.0` 与 `4.0`，且 `removed=0x00000000` |
| `tier2_copy_dst_null` | 仅带 `-tier2` 运行：128 KiB（2 块）保留缓冲，资源标志只有 `NONE`（不带 `ALLOW_UNORDERED_ACCESS`），块 0 映到 64 KiB `ALLOW_ONLY_BUFFERS` 堆、块 1 映为 `NULL`；第一次执行用 `CopyBufferRegion` 把写满 `0xC3` 的上传缓冲拷到整个 128 KiB，第二次执行把块 1 拷到回读缓冲 | 回读 64 KiB 全为 0（D3D11.3 功能规范 5.9.2.6："writes to unmapped tiles are dropped" [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:4946]，层级 2 读 `NULL` 块为 0），且 `removed=0x00000000` |

### 判定与输出行（-tile）

- 每项子测试的明细行均以 `D12P-TILE a<n> test=<名>` 开头，随后按该项阶段输出建对象返回值、步号、块数、标准 mip 条目或读回比对状态。
- 每个子测试最终输出一行判定：`TEST <名> PASS`、`TEST <名> PASS conservative=1 count=<n>`（仅 `tier2_feedback` 允许保守返回假时使用）、`TEST <名> FAIL <原因>` 或上述跳过行 `TEST <名> SKIP a<n> ...`。
- 组末的 `RESULT pass=<n> fail=<n> exit=<n> skip=<n>` 行由 `main` 打印；`pass` 与 `fail` 只计 `PASS` 与 `FAIL`，`SKIP` 行的条数写在 `skip=`，看门狗超时由看门狗线程在终止进程前单独打印 `exit=4`。

### 队列等待期间的两项（-tile）

`tile_queued_wait` 与 `tile_queued_pending` 核对：队列上排着一条 GPU 等待（等一个以后才由 CPU 信号的栅栏 F）时，块映射、映射拷贝与执行待做零页绑定的提交都立即返回，不在入口里等到 F 被信号。D3D12 允许应用先排这样的等待再改映射；WDDM 设计文档写明页表更新"will be queued behind an arbitrary long GPU wait (the app could even deadlock and never signal)"[参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\tile-resources.md:41]。

- 看护线程：在 `Wait(F, 1)` 之前起动，等 10000 毫秒后若 F 仍为 0，先置"看护触发"标志，再由 CPU 把 F 信号到 1。主线程在 `Signal(D, …)` 返回时读这个标志，记为 `guard_fired`。
- 10000 毫秒的来由：这个值只用于区分"入口一直阻塞、直到 F 被信号才返回"与"入口立即返回"两种行为，任何远大于一次入口调用耗时的值都可以；在入口里阻塞的实现在看护触发之前不会返回，因此 `guard_fired=1`。两项各最多多占 10000 毫秒，仍在整组看门狗的缺省 60000 毫秒之内。
- 主线程放开 F 之后等 D 的上限同为 10000 毫秒，只用于判"队列在上限内排空"。没有在上限内排空时，这一项不释放 GPU 可能仍在使用的对象，留给进程退出时回收。

输出行：

```
D12P-TILE a<n> test=tile_queued_wait calls_ms=<毫秒> guard_fired=<0|1> rb1=<ok|偏移:实测值> rb2=<…> rb3=<…> queue_wait_hr=0x<hr> signal_hr=0x<hr> done_wait=<等待结果> removed=0x<hr>
D12P-TILE a<n> test=tile_queued_pending calls_ms=<毫秒> guard_fired=<0|1> res_hr=0x<hr> close_hr=0x<hr> queue_wait_hr=0x<hr> signal_hr=0x<hr> done_wait=<等待结果> read_hr=0x<hr> rb_head=0x<首 4 字节> removed=0x<hr>
```

| 字段 | 含义 |
|---|---|
| `calls_ms` | 从 `Wait(F, 1)` 到 `Signal(D, …)` 返回的一串入口调用的耗时，只记 |
| `guard_fired` | 读取时看护是否已经触发；`1` 说明某个入口一直阻塞、直到 F 被看护信号 |
| `rb1`、`rb2`、`rb3` | 三张回读缓冲逐双字比对的结果：全部相符为 `ok`，否则为首个不符的字节偏移与读到的值 |
| `done_wait` | CPU 等 D 的 `WaitForSingleObject` 结果（`0` 为到达，`258` 为超时） |
| `rb_head` | `tile_queued_pending` 回读的首 4 字节，只记 |

## 子命令 -rtas

| 子命令 | 做什么 |
|---|---|
| `-rtas` | 对每个硬件适配器按 `11_0` 建一次设备，打印首行，再按次序运行六项子测试；与其余子命令开关互斥 |
| `-rtas -force` | 层级低于 1.1 时仍然建资源与管线，把每一步的返回值打进判定行；用于记录层级为 0 时运行时把哪些调用交给驱动 |
| `-rtas -t <毫秒>` | 把整组看门狗限时改为指定毫秒数（1000～600000，缺省 60000） |
| `-rtas -warp` | 同上，仅测试 WARP 适配器，用于电脑上的自测 |
| `-rtas -only <名字,…>` | 只运行列出的子测试，其余打 `SKIP reason=not_selected`；规则见[探针：能力与计算的参考](../probe-compute/reference.md)的"命令行"一节 |

- 不开窗口，不画任何内容：加速结构只建、拷贝、更新与读回。写入仅限于本程序自建的缓冲。
- 场景：底层结构 0 两份几何，各一个 `R32G32B32_FLOAT`、无索引的三角形，几何 0 带 `OPAQUE`、几何 1 不带；底层结构 1 一个 `D3D12_RAYTRACING_AABB`，不带 `OPAQUE`；顶层结构 4 个实例。场景与 `-rq` 组共用。
- 加速结构的缓冲按 DXR 的"Acceleration structure memory restrictions"建：默认堆、带 `ALLOW_UNORDERED_ACCESS`、初始状态就是 `RAYTRACING_ACCELERATION_STRUCTURE`，此后不再转换，读写之间用 UAV 屏障同步。

### 首行（-rtas）

```
D12P-RTAS a<n> test=rtas_caps tier=<0|11> max_sm=0x<hr> opt5_hr=0x<hr> removed=0x<hr>
```

| 字段 | 来源 |
|---|---|
| `tier` | `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5)` 写回的 `RaytracingTier` |
| `max_sm` | `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` 写回的最高着色器模型 |
| `opt5_hr` | 光线追踪层级查询的返回值 |
| `removed` | `GetDeviceRemovedReason`；没有设备移除时为 0 |

层级低于 1.1（值 11）时其余子测试整组 `SKIP reason=raytracing_tier_<值>`，`-force` 时仍然运行。

### 子测试（-rtas）

| 子测试 | 尝试什么 | 判据 |
|---|---|---|
| `rtas_caps` | 打印层级与最高着色器模型 | 层级查询成功；层级低于 11 时整组跳过 |
| `rtas_prebuild` | 三份结构各查一次预建信息 | 三个大小都非 0；结果大小是 256 的倍数时同一行打印 `aligned=1`，只记录 |
| `rtas_build` | 三份结构各构建一次，两份底层结构带 `ALLOW_COMPACTION` 与 `ALLOW_UPDATE`，同一次调用带 `COMPACTED_SIZE` 与 `CURRENT_SIZE` 两项内联构建后信息 | 两项都非 0，压缩后大小不大于预建的结果大小 |
| `rtas_postbuild` | 三份结构各发一次四种构建后信息 | `SERIALIZATION` 的底层指针个数顶层为 4、底层为 0，序列化大小不小于压缩后大小加 56（顶层再加 4 个 8 字节指针）；`TOOLS_VISUALIZATION` 只打印，解码结果由 `rtas_vis` 判定 |
| `rtas_copy` | 克隆、按压缩后大小压缩、序列化后读回、按读回的头反序列化 | 序列化头的总大小等于构建后信息的序列化大小；克隆与压缩副本的当前大小分别与原件、压缩后大小相符；驱动匹配标识对刚读回的头回兼容，GUID 取反后返回无法识别或版本不兼容 |
| `rtas_vis` | 对三份结构与顶层结构的压缩副本各发一次 `TOOLS_VISUALIZATION` 构建后信息，按报告的解码大小建目的缓冲（整块先填 0xcd，解码大小之后留 256 字节保护区），再用 `VISUALIZATION_DECODE_FOR_TOOLS` 解码后读回 | 两层判定。规范层面的对所有适配器都判：头的 `Type` 与 `NumDescs`、各描述的 `Type` 与 `Flags`、描述里的地址落在目的缓冲之内、三角形的顶点集合与输入逐位相同、AABB 包含输入的盒子、顶层结构的实例描述与构建输入逐字节相同、压缩副本的解码结果与原件相同。逐字节的只在本驱动上判：解码大小 192、88、264，以及各字段、数据区偏移与位型。`-warp` 时逐份写出 WARP 的解码大小与这三个期望值（WARP 有自己的解码格式）；构建后信息回 0 时记 `SKIP reason=no_visualization` |
| `rtas_update` | 底层结构 0 的三角形沿 z 平移 +1 后原地更新 | 调用不移除设备，当前大小不变 |

- 每个子测试在判定行之前写几行明细，前缀 `D12P-RTAS a<n>`。判定行写 `TEST <名> PASS|FAIL|SKIP <详情>`，失败时详情写失败的那一步与返回值。
- 组末的 `RESULT` 行由 `main` 打印，`pass` 与 `fail` 只计 `PASS` 与 `FAIL`，`SKIP` 行的条数写在 `skip=`。WARP 上一个适配器时 `pass=10`、`skip=0`：3 项框架检查、1 项能力项与 6 项子测试。

## 子命令 -rq

| 子命令 | 做什么 |
|---|---|
| `-rq` | 对每个硬件适配器按 `11_0` 建一次设备，先运行 `rq_caps`，再按次序运行十四项子测试；与其余子命令开关互斥 |
| `-rq -force` | 层级低于 1.1 时仍然建资源与管线状态，把每一步的返回值打进判定行 |
| `-rq -t <毫秒>` | 把每一步的看门狗限时改为指定毫秒数（1000～600000，缺省 60000） |
| `-rq -warp` | 仅测试 WARP 适配器 |
| `-rq -only <名字,…>` | 只运行列出的子测试，其余打 `SKIP reason=not_selected`；规则同 `-rtas -only` |

- 看门狗按步计时：每开始一个子测试或一步（建设备、能力查询、建场景、建管线状态、各子测试的运行）就重新计时，同一步用时超过限时仍未结束时打印 `D12P-RQ WATCHDOG a<n> test=<名> step=<步> elapsed_ms=<这一步的毫秒数>` 与 `RESULT pass=<n> fail=<n> exit=4 skip=<n>`，随后以退出码 4 终止进程。看门狗用来发现挂住，不限整组的总用时：转译运行的 x64 探针在开发板上建一份管线状态要数秒，整组的总用时随管线状态的个数增长。
- 不开窗口：像素一支画进 16×16 的离屏渲染目标，不呈现；屏幕上不绘制任何内容。
- 场景与加速结构复用 `-rtas` 组的建法：三份结构由同一组函数建出，顶层结构的克隆、压缩与反序列化三份副本由拷贝往返建出。
- 光线：16×16 的网格，第 `j*16+i` 条光线的起点是 `((i+0.3)*0.25, (j+0.3)*0.25, 0)`，方向 `(0,0,1)`，`tmin` 0.001；每个线程、像素或顶点一条光线。遍历规则：非不透明三角形候选一律提交，程序化候选按 AABB 沿 +z 的进入距离提交。
- 记录是 8 个 `uint`：状态（0 未命中、1 三角形、2 程序化）、`InstanceID`、`InstanceIndex`、`PrimitiveIndex`、`GeometryID`、`asuint(t)`、`asuint(重心 x)`、`asuint(重心 y)`。

### 首行（-rq）

```
D12P-RQ a<n> test=rq_caps tier=<0|11> max_sm=0x<hr> opt5_hr=0x<hr> sm_hr=0x<hr> removed=0x<hr>
```

字段与 `-rtas` 的首行相同，`sm_hr` 是最高着色器模型查询的返回值。层级低于 1.1 时其余整组 `SKIP reason=raytracing_tier_<值>`，`-force` 时仍然运行并把每一步的 `hr` 打进判定行。

### 子测试（-rq）

| 子测试 | 光线的掩码、tmax 与标志 | 判据 |
|---|---|---|
| `rq_caps` | — | 层级查询成功；低于 11 时整组跳过 |
| `rq_cs_A`（`A_none` 遍） | 掩码 0xff，`tmax` 100，无标志 | 分组计数与整数校验和等于期望 |
| `rq_cs_B`（`B_mask01` 遍） | 掩码 0x01 | 同上 |
| `rq_cs_C`（`C_cull_back` 遍） | `CULL_BACK_FACING_TRIANGLES` | 同上 |
| `rq_cs_D`（`D_cull_front` 遍） | `CULL_FRONT_FACING_TRIANGLES` | 同上 |
| `rq_cs_E`（`E_skip_procedural` 遍） | `SKIP_PROCEDURAL_PRIMITIVES` | 同上 |
| `rq_cs_F`（`F_skip_triangles` 遍） | `SKIP_TRIANGLES` | 同上 |
| `rq_cs_G`（`G_cull_non_opaque` 遍） | `CULL_NON_OPAQUE` | 同上 |
| `rq_cs_H`（`H_tmax_4_5` 遍） | `tmax` 4.5 | 同上 |
| `rq_cs_I`（`I_force_opaque_first_hit` 遍） | `FORCE_OPAQUE` 与 `ACCEPT_FIRST_HIT_AND_END_SEARCH`，掩码 0x01 | 同上 |
| `rq_cs_root_A` | 与 A 遍相同 | 加速结构从根描述符的 t2 取，结果与计算段的 A 遍相同 |
| `rq_ps_A` | 与 A 遍相同 | 像素段，结果与计算段的 A 遍相同 |
| `rq_ps_C` | 与 C 遍相同 | 像素段，旁证正反面约定 |
| `rq_vs_A` | 与 A 遍相同 | 顶点段 256 个点，结果与计算段的 A 遍相同 |
| `rq_copies` | 与 A 遍相同 | 顶层结构的克隆、压缩、反序列化三份副本各运行一遍，结果与原件相同 |

- 判据：每遍的分组计数（状态、`InstanceID`、几何号三元组的条数）与整数校验和等于期望值；各组首条光线的 t 与重心坐标与期望相差不超过 1e-5；其余光线按同一公式在程序里算（`d12p_rq_reference_ray`），整数字段逐位相同、浮点字段相差不超过 1e-5。不符时打印前四条不符光线的下标与记录。
- 每组一行判定，前缀 `D12P-RQ a<n> test=<名>`。计算一支按一个线程一个工作组派发，合计 256 条光线；像素一支的渲染目标输出常量色，不读回比对。
- WARP 上一个适配器时 `pass=18`：3 项框架检查、1 项能力项与 14 项子测试。

## 子命令 -rtp

| 子命令 | 做什么 |
|---|---|
| `-rtp` | 对每个硬件适配器按 `11_0` 建一次设备，打印首行，先核对状态对象的七个标识与管线栈大小，再派发九遍与六个变体；层级 1.1 时另运行十三项；与其余子命令开关互斥 |
| `-rtp -t <毫秒>` | 把每一步的看门狗限时改为指定毫秒数（1000～600000，缺省 60000） |
| `-rtp -warp` | 同上，仅测试 WARP 适配器，用于电脑上的自测 |
| `-rtp -only <名字,…>` | 只运行列出的子测试，其余打 `SKIP reason=not_selected`。`rtp_caps` 与组的准备（根签名、场景）总是运行；选中 `rtp_stack` 或任何派发项（`rtp_A`～`rtp_bundle`）时 `rtp_so` 一并运行；一个函数判的几项一起运行（`rtp_gi_*`、`rtp_cfg1_none`/`_tri`/`_proc`、`rtp_ei_*`）；选中 `rtp_add_orphan` 时 `rtp_add` 一并运行 |
| `-rtp -fresh` | 每个子测试都自己建状态对象，不取同一次运行里描述相同的那一份；用来对照状态对象缓存是否改变了结果 |

- 看门狗按步计时，与 `-rq` 相同：每开始一个子测试或一步（建设备、能力查询、建根签名与场景、建状态对象、各遍的派发）就重新计时，同一步超时打印 `D12P-RTP WATCHDOG a<n> test=<名> step=<步> elapsed_ms=<这一步的毫秒数>` 与 `RESULT pass=<n> fail=<n> exit=4 skip=<n>`，以退出码 4 终止进程。
- 不开窗口，不绘制：派发的结果写进 UAV 后读回比对。写入仅限于本程序自建的缓冲。
- 状态对象缓存：同一台设备上描述相同的状态对象只建一次，按描述（DXIL 容器的字节、库、显式导出、命中组、局部根签名的关联、三份根签名、递归深度、管线配置的种类与 `Flags`、是否允许追加、状态对象的类型）的哈希查。完整状态对象由 `rtp_so` 建，它判 `CreateStateObject` 本身，总是自己建、建好后存进缓存；`rtp_ei_*` 与它描述相同，取缓存里的那一份；`rtp_cfg1_both` 判建立被拒，总是自己建；`rtp_add`、`rtp_add_orphan` 与 `rtp_collection` 的对象不进缓存。每次取打一行 `D12P-RTP a<n> test=<子测试> so=cached from=<建它的子测试> key=<哈希>` 或 `D12P-RTP a<n> test=<子测试> so=built ms=<CreateStateObject 的毫秒数> key=<哈希> hr=0x<8 位>`，读者据此知道哪一项省了建立、每一次建立用了多久。`-fresh` 时不查也不存。
- 场景与加速结构复用 `-rtas` 组：底层结构 0 两份三角形几何，底层结构 1 一个 AABB，顶层结构 4 个实例；实例 12 的贡献值是 2，光线打到它的 AABB 时取命中组表第 2 条记录。
- 状态对象：一个 DXIL 库子对象（`NumExports` 为 0，库里十一个函数都成为导出）、三个命中组（HG0 三角形、HG1 三角形带任意命中、HG2 程序化）、着色器配置（载荷 36 字节、命中属性 8 字节）、管线配置（递归深度 2）、一份全局根签名（`b0` 根常量、`t2` 根 SRV、`u0` 描述符表）与两份局部根签名。第一个局部根签名（`b1` 一个根常量，命中组的标签）关联三个命中组与单体变体的最近命中；第二个（`b2` 根常量、`t3` 根 SRV、`t4` 描述符表、`b3` 三个根常量）关联局部根参数变体的光线生成。
- 着色器表：光线生成记录 32 字节（没有局部根参数），未命中与可调用的步长 32，命中组步长 64（32 字节标识加一个双字的标签），各表起点按 64 字节对齐；局部根参数变体的光线生成记录 68 字节、步长 96。表建在默认堆上、状态 `NON_PIXEL_SHADER_RESOURCE`，内容经上传堆拷进去。
- 层级 1.1 的十三项各自建自己的状态对象与派发，不依赖上面那一份：`rtp_gi_A` 与 `rtp_gi_mul0` 换用 `lib_6_5` 的库与一份只含四个根常量的全局根签名，`rtp_cfg1_*` 只把管线配置换成 `RAYTRACING_PIPELINE_CONFIG1`，`rtp_add` 与 `rtp_add_orphan` 先建带 `ALLOW_STATE_OBJECT_ADDITIONS` 的父对象再追加，`rtp_ei_*` 另建命令签名与参数缓冲。

### 首行（-rtp）

```
D12P-RTP a<n> test=rtp_caps tier=<0|10|11> max_sm=0x<hr> opt5_hr=0x<hr> sm_hr=0x<hr> removed=0x<hr>
```

| 字段 | 来源 |
|---|---|
| `tier` | `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5)` 写回的 `RaytracingTier` |
| `max_sm` | `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` 写回的最高着色器模型 |
| `opt5_hr` | 光线追踪层级查询的返回值 |
| `sm_hr` | 最高着色器模型查询的返回值 |
| `removed` | `GetDeviceRemovedReason`；没有设备移除时为 0 |

层级低于 1.0（值 10）时其余子测试整组 `SKIP reason=raytracing_tier_<值>`；层级为 1.0 时整组正常运行，`rtp_E`、`rtp_F` 与十三项层级 1.1 记 `SKIP reason=tier_1_0`。

### 子测试（-rtp）

| 子测试 | 尝试什么 | 判据 |
|---|---|---|
| `rtp_caps` | 打印层级与最高着色器模型 | 层级查询成功；低于 10 时整组跳过 |
| `rtp_so` | 建完整状态对象，取七个标识，另取命中组里的单个着色器名与一个不存在的名字 | 建立返回 0；七个标识非空、两两不同、都不全为 0；另两个名字回空 |
| `rtp_stack` | 对六个名字取着色器栈大小，另取九个读数供公式使用；读 `GetPipelineStackSize`；`SetPipelineStackSize(4096)` 之后重读 | 不带后缀的命中组名与不存在的名字回 `0xffffffff`；缺省栈大小等于按规范公式由这些读数计算出的值；设定之后读回 4096。栈大小的读数只记录，不设门槛 |
| `rtp_A`～`rtp_J` | 九遍派发，每遍 16×16×1，各用一组光线标志、掩码与 `tmax` | 分组计数、整数校验和与各组首条记录等于期望值 |
| `rtp_flat_A` | 递归深度 1、HG0 用单体最近命中、不含可调用记录的状态对象 | 校验和等于期望值；第 7 个字（从 0 计）一律为 0 |
| `rtp_partial` | A 遍派发 13×7×1，记录缓冲先填 0xdeadbeef | 91 条写入结果，165 条保持预填值；校验和等于期望值 |
| `rtp_stride` | 命中组步长 128 | 判据同 `rtp_A` |
| `rtp_local` | 只含光线生成的状态对象，光线生成读四个局部根参数 | 读到的值与写进记录的值相同 |
| `rtp_collection` | 集合 1（光线生成与两个未命中）与集合 2（三个命中组与可调用）链接成光追管线 | 判据同 `rtp_A`；集合与管线对同名导出的标识是否相同只记录 |
| `rtp_bundle` | 在 Bundle 里录 `SetPipelineState1` 与 `DispatchRays`，直接列表设根签名与根参数后执行 Bundle | 判据同 `rtp_A` |
| `rtp_gi_A`、`rtp_gi_mul0` | 层级 1.1：用 `lib_6_5` 编的那一份库（四个最近命中按 `GeometryIndex()` 写记录第 4 个字）建一个与 `rtp_so` 同样组合的状态对象，几何号乘数取 1，另一遍取 0 | 判据同 `rtp_A`；乘数取 0 时底层结构 0 的两份几何都落到 HG0 |
| `rtp_cfg1_none`、`rtp_cfg1_tri`、`rtp_cfg1_proc` | 管线配置换成 `RAYTRACING_PIPELINE_CONFIG1`，`Flags` 分别取 0、`SKIP_TRIANGLES`（0x100）与 `SKIP_PROCEDURAL_PRIMITIVES`（0x200），各派发一遍 A | 管线标志等同于给每一次 `TraceRay` 加上同名的光线标志，因此三者的记录与 A、F、E 三遍相同 |
| `rtp_cfg1_both` | `Flags` 取 0x300 | 两个标志互斥，`CreateStateObject` 回非 `S_OK` |
| `rtp_add` | 父对象带 `ALLOW_STATE_OBJECT_ADDITIONS`，设过管线栈大小 4096 之后经 `AddToStateObject` 追加 HG1 与 HG2 | 回 `S_OK`；新对象对父对象的五个名字回的标识与父对象相同，HG1 与 HG2 的标识非空且与这五个两两不同，父对象对 HG1 回空，当前管线栈大小仍是 4096（WARP 对追加出来的对象回 0，软件适配器上这一项不判，明细行写 `stack_check=warp-skip`）；再经新对象派发一遍 A |
| `rtp_add_orphan` | 先销毁父对象，再经追加出来的对象派发一遍 A；然后把一个集合追加进去得到第四个对象 | 判据同 `rtp_A`；七个旧名字的标识与追加后的对象相同，追加进来的命中组标识非空 |
| `rtp_ei_A`、`rtp_ei_partial`、`rtp_ei_zero`、`rtp_ei_count`、`rtp_ei_state` | 经 `ExecuteIndirect` 的 `DispatchRays`：命令签名只含一项 `DISPATCH_RAYS`（步长 104、不带根签名），参数缓冲依次放一条 16×16×1、一条 13×7×1、一条 0×16×1 与两条带计数缓冲的命令（计数取 0、1、2、5 各派发一遍）；最后一项换命令签名，含两个根常量再加 `DISPATCH_RAYS`（步长 112、带全局根签名） | 前三条分别与 `rtp_A`、`rtp_partial`、整份保持预填值相符；计数缓冲那一项四次校验和都对才通过；最后一项判分组计数、校验和与各组首条记录（直接列表先把 `tmax` 设成 100） |

- 每个子测试在判定行之前写几行明细，前缀 `D12P-RTP a<n>`。判定行写 `TEST <名> PASS|FAIL|SKIP <详情>`，失败时详情写失败的那一步与返回值。
- 记录是 8 个 `uint`：状态（0 未命中、1 三角形、2 程序化、0xffffffff 光线生成写的初值）、实例自定义号、实例号、图元号、几何号（着色器模型 6.3 没有 `GeometryIndex()`，最近命中按局部根常量里的标签换算；`rtp_gi_A` 与 `rtp_gi_mul0` 用的是 `lib_6_5` 的那一份库，直接写 `GeometryIndex()`）、`asuint(t)`、命中种类与标签（标签在 bit 8..15）、第 7 个字（HG0 写可调用输出与第二条光线命中的实例自定义号）。
- 组末的 `RESULT` 行由 `main` 打印，`pass` 与 `fail` 只计 `PASS` 与 `FAIL`，`SKIP` 行的条数写在 `skip=`。WARP 上一个适配器时 `pass=34`、`skip=0`：3 项框架检查、1 项能力项、2 项属性子测试、九遍、6 个变体与层级 1.1 的十三项。

## 着色器的生成

- `-sm6` 的 HLSL 在 `mesa/tests/d3d12probe/hlsl/`（`sm6_*`、`sm60_*`、`sm61_*`、`sm66_*`、`sm67_*`、`sm68_*`、`bt3_*` 与 `sm69_*`），共五十一份（`sm6_denorm` 两份，`sm67_helper_ps` 带与不带属性各一份，`sm67_msaa_uav` 写与读各一份，开始顶点的顶点段与像素段各一份，重心坐标三项的顶点段与像素段共八份，采样器偏置与 64 位原始 gather 各一份，图形阶段波操作六份，类型化资源 64 位原子三份）；`-ebar` 的七份在 `hlsl/ebar_*.hlsl`；`-tile` 层级 2 的三份在 `hlsl/tile_*.hlsl`（`tile_feedback_cs`、`tile_minlod_cs` 与 `tile_minmax_cs`）；`-rq` 的四份源码在 `hlsl/rq_*.hlsl`（`rq_cs` 编两次：一次从描述符表取加速结构，一次加 `-DRQ_ROOT_SRV` 从根 SRV 取；`rq_ps`、`rq_vs` 与 `rq_quad_vs` 各一次）。`-rtp` 的库源码是 `hlsl/rtp_lib.hlsl` 一份，按 `lib_6_3` 编成一个 DXIL 库，库里十一个函数都成为导出；同一份源码另定义 `RTP_TIER11` 按 `lib_6_5` 编一份，四个最近命中改为按 `GeometryIndex()` 写记录第 4 个字、两条 `TraceRay` 的几何号乘数取自根常量（`GeometryIndex()` 只在着色器模型 6.5 及以上的库里可用，同一份源码按 `lib_6_3` 编会被 dxc 拒绝），这一份由十三项层级 1.1 中的 `rtp_gi_A` 与 `rtp_gi_mul0` 使用。
- 由 `gen-pso-dxil.ps1` 用 dxc 编成容器：`-Set sm6` 写入 `d3d12probe_sm6_dxil.h`，`-Set ebar` 写入 `d3d12probe_ebar_dxil.h`，`-Set tile` 写入 `d3d12probe_tile_dxil.h`，`-Set rq` 写入 `d3d12probe_rq_dxil.h`，`-Set rtp` 写入 `d3d12probe_rtp_dxil.h`，`-Set rtp11` 写入 `d3d12probe_rtp11_dxil.h`。`-sm6` 的各份按自己的档位编（6.0、6.2、6.4、6.5、6.6、6.7、6.8、6.9）；6.2 起的三份与 6.9 的两份加 `-enable-16bit-types`，`sm6_denorm_ftz` 与 `sm6_denorm_preserve` 另加 `-denorm ftz` 与 `-denorm preserve`；奇数线程组的求导加 `-Vd`，本机 dxc 对它按默认参数会报错。6.9 的两份只能用 Vulkan SDK 1.4.363.0 的 dxc `1.9.0.5512`，由 `-Dxc69` 指定；缺这个参数时跳过这两份并保留已生成的内容，其余条目的字节不变。`-ebar` 的七份与 `-tile` 的三份均按 `cs_6_0` 档位编；其中 `-tile` 因 `cs_6_0` 不允许计算着色器使用隐式求导的 `Sample`，改用等价的 `SampleLevel`、`Load` 与显式梯度 `SampleGrad`。`-rq` 的五份按 `cs_6_5`、`ps_6_5`、`vs_6_5` 与 `vs_6_0` 编，带内联光线查询。`-rtp` 的一份按 `lib_6_3` 编，`-rtp11` 的一份按 `lib_6_5` 加 `-DRTP_TIER11=1` 编。脚本不进入构建；重新生成一套不改其它几套的字节。
- 六份容器都随 `d3d12probe.c` 编译进程序。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/d3d12probe/d3d12probe_sm6.h` | `-sm6` 的首行、三十九个子测试、期望值的计算（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_sm6_dxil.h` | 五十一份着色器的容器（由脚本生成） |
| `mesa/tests/d3d12probe/d3d12probe_ebar.h` | `-ebar` 的首行、七个子测试、期望值的计算、整组运行器（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_ebar_dxil.h` | 七份着色器的容器（由脚本生成） |
| `mesa/tests/d3d12probe/d3d12probe_tile.h` | `-tile` 的平铺能力首行、十七个基本子测试、`-tier2` 的六个子测试、期望值的计算、看门狗、看护线程与整组运行器（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_tile_dxil.h` | `-tile` 层级 2 三份着色器的容器（由脚本生成） |
| `mesa/tests/d3d12probe/d3d12probe_rtas.h` | `-rtas` 的场景、缓冲与构建函数的共用部分、六项子测试、看门狗与整组运行器（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_rq.h` | `-rq` 的十四项子测试、期望值的计算、看门狗与整组运行器（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_rq_dxil.h` | `-rq` 组五份着色器的容器（由脚本生成） |
| `mesa/tests/d3d12probe/d3d12probe_rtp.h` | `-rtp` 的根签名、状态对象、着色器表、九遍与六个变体、十三项层级 1.1、期望值的计算、看门狗与整组运行器（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_rtp_dxil.h` | `-rtp` 组 DXIL 库的容器（由脚本生成） |
| `mesa/tests/d3d12probe/d3d12probe_rtp11_dxil.h` | `-rtp` 组层级 1.1 那一份 DXIL 库（`lib_6_5`）的容器（由脚本生成） |
| `mesa/tests/d3d12probe/hlsl/`（`sm6_*`、`sm60_*`、`sm61_*`、`sm66_*`、`sm67_*`、`sm68_*`、`bt3_*`、`sm69_*`） | 五十一份着色器的源码 |
| `mesa/tests/d3d12probe/hlsl/ebar_*.hlsl` | 七份着色器的源码 |
| `mesa/tests/d3d12probe/hlsl/tile_*.hlsl` | `-tile` 层级 2 三份计算着色器的源码 |
| `mesa/tests/d3d12probe/hlsl/rq_*.hlsl` | `-rq` 组的四份着色器源码 |
| `mesa/tests/d3d12probe/hlsl/rtp_lib.hlsl` | `-rtp` 组的 DXIL 库源码（十一个导出；同一份源码另按 `lib_6_5` 编出层级 1.1 的那一份） |
| `mesa/tests/d3d12probe/gen-pso-dxil.ps1` | `-Set sm6`、`-Set ebar`、`-Set tile`、`-Set rq`、`-Set rtp` 与 `-Set rtp11` 六套的名单与编译参数 |
| `mesa/tests/d3d12probe/d3d12probe.c` | `-sm6`、`-ebar`、`-tile`（含 `-tier2`）、`-rtas`、`-rq` 与 `-rtp` 的参数解析与分派（共用辅助与用法说明已拆到 `d3d12probe_core.c`、`d3d12probe_device.c`、`d3d12probe_usage.c` 与 `d3d12probe_priv.h`） |

## 本目录的文件

- [testing.md](testing.md)：电脑上的自测命令与 WARP 上的结果、开发板上的判据、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
