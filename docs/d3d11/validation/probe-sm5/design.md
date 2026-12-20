# 着色器模型 5.0 的探针的设计

本文件写 `-sm5` 六项子测试的负载怎么搭、期望值怎么算、为什么这样取。

## 概述

六项子测试共用一套搭法：八份字节码编一次（`t_sm5_all`），两个设备各建自己的着色器对象；计算着色器的结果写结构化缓冲，像素着色器的结果画进 64×64 的 `R32G32B32A32_FLOAT` 离屏目标；读回走框架的 `readback_buffer` 与 `readback_tex_compact`（行距压实，两边的行距不同不影响比对）。两边先互比，再对 CPU 算的固定期望值比一遍。

选 `R32G32B32A32_FLOAT` 做目标是因为浮点存储没有格式换算：0、1 与整数倍的浮点都能逐位比，`ddx` 一类的小数也能给出确定容差。UNORM 目标会把结果量化到 8 位，容差就没法定。

八份字节码：`sm5_bits`（`cs_5_0`）、`sm5_deriv`、`sm5_eval`、`sm5_gather`、`sm5_iface`、`sm5_call`（各 `ps_5_0`）、全屏三角的顶点着色器（`vs_5_0`）、带插值属性的顶点着色器（`vs_5_0`）。

## 各项的设计

### sm5_bits

- 取值由线程号计算（`t * 0x01010101 + 0x80000001` 与 `(t << 3) ^ 0x0F0F0F0F`），不读输入缓冲：输入路径由 `-cs` 与 `-uav` 覆盖，这一项只测指令。
- 每线程写 32 个字，64 个线程共 2048 字，一次派发。
- fxc 只对部分写法发 `ubfe`、`ibfe`、`bfi`：`(v >> off) & ((1 << wid) - 1)` 发 `ubfe`，掩码合并发 `bfi`，带符号的位移写法只在位移量是字面量时发 `ibfe`。因此带符号提取写成 `(asint(v) << 15) >> 23` 与 `(asint(v) << 24) >> 24`（偏移 8 位宽 9、偏移 0 位宽 8），期望值按 `ibfe` 的语义计算。
- 半精度转换的输入只取确定值：`f16tof32` 取 `0x7C00`、`0x0001`、`0x3C00`、`0xBC00` 与两个由线程号计算出的数（覆盖 +Inf、次正规数与正规数，-Inf 与 ±0 不测）；`f32tof16` 取 1.0、`1 + 3×2^-11`、-0.5、65504、1e-8 与小整数。NaN 的载荷两边可以不同，不测。
- `msad4` 按 D3D 文档的示例比 `.x` 与 `.w` 两个分量，按线程号计算出的值比全部四个分量（参考字节为 0 的那一项不计差）。

### sm5_deriv

- 属性 `a = (p.x/64)*3 + (p.y/64)*5` 是像素位置的线性函数，两种粒度的导数都应是常量：`ddx` 是 3/64，`ddy` 是 5/64。
- 四种导数各占一个通道，整幅 64×64 都写，读回整幅比。
- 不画图案、不建窗口：画面是常量色，符合[测试画面的防闪烁规则](../../../testing/display-safety.md)。

### sm5_eval

- 4 倍多重采样目标上画一个盖住整个视口的大三角（顶点 `(0,-16)`、`(16,16)`、`(-16,16)`），三条边都远离视口。顶点着色器另输出 `uv = pos * 0.5 + 0.5`，在像素中心正好是 `(x+0.5)/64`。
- 像素着色器写四个通道：`EvaluateAttributeSnapped(uv, int2(0,0))`、`EvaluateAttributeCentroid(uv)`、`EvaluateAttributeAtSample(uv, 1)`、`(float)SV_Coverage`。fxc 里前两个的名字是 `EvaluateAttributeSnapped` 与 `EvaluateAttributeCentroid`（不是 `EvaluateAttributeAtCentroid`），第三个是 `EvaluateAttributeAtSample`。
- 画完 `ResolveSubresource` 到同格式的单采样目标再读回：多重采样目标不能直接 `Map`（`CopyResource` 到多重采样 STAGING 后 `Map` 回 `E_INVALIDARG`，电脑实测）。像素着色器按像素频率运行，四个采样同色，解析结果与采样点位置无关。`ResolveSubresource` 没有返回值（`d3d11.h` 里是 `void`），解析后查一次 `GetDeviceRemovedReason`，设备掉了就把阶段名与 HRESULT 写进失败细节。
- 覆盖掩码不能全幅对 15 比：大三角盖满视口要靠裁掉视口外的部分，裁出的多边形再三角化时留下内部边，边上的像素按块各写自己那一部分采样（`SV_Coverage` 逐图元），解析后不是 15（WARP 实测是 7.5）。WARP 这样的像素在主对角线上有 64 个，NVIDIA 与 Intel 驱动那里是 0 个（全是 15）。两边给的值受裁剪与三角化的实现影响，因此覆盖通道不与 WARP 比，对固定期望只要求落在 0..15 且部分覆盖的像素不超过两条对角线（`2 × (64 + 64)`）。
- snapped 通道对 `(x+0.5)/64` 比：偏移 (0,0) 就是像素中心，插值结果二进制精确。centroid 与 sample 1 的位置由实现的采样点定，只与 WARP 比，容差取一个像素的属性梯度 1/64。

### sm5_gather

- 源纹理是 64×64 的 `R32_FLOAT`，纹素值是 `x + y*64`；比较采样器的比较函数 `LESS_EQUAL`、比较值 2000.5（与任何纹素都不相等）。
- 偏移是寄存器值 `int2((int)p.x & 1, (int)p.y & 1)`，编出来是 `gather4_po_c`（带寄存器偏移的比较收集）。
- 采样点落在纹素中心（`uv = p.xy / 64`），2×2 覆盖的基准纹素是 `(x + offx, y + offy)`，越界按 `CLAMP` 取边上的纹素。
- 采样器要用比较过滤器：用非比较过滤器（`D3D11_FILTER_MIN_MAG_MIP_POINT`）时 WARP 的 `SampleCmp` 与 `GatherCmp` 恒回 0（电脑实测）。这条写进代码注释，避免后续改动删掉比较过滤器。
- 比较方向是"参考值 ≤ 纹素值"（参考值在左），与 GL 的影子采样一致。比较值与纹素都不相等，因此不依赖两边在相等时的严格性。
- 四个分量在 v 方向的次序由实现定：WARP 实测的次序与 D3D 文档的书写顺序不同（实测是 `(0,1)`、`(1,1)`、`(0,0)`、`(1,0)`）。因此与 WARP 比、与期望比都把四个分量排序后逐个比（多重集合比），次序不作为判据。

### sm5_iface

- HLSL 是一个接口 `IColor`、两个实现 `CRed` 与 `CGreen`，像素着色器返回 `g_color.Get()`。fxc 编出 `dcl_function_body`、`dcl_function_table`、`dcl_interface` 与 `fcall`。
- 选择哪个实现靠类实例：`CreateClassLinkage` 建类链接，再用 `CreateClassInstance` 按类名建 `CRed` 与 `CGreen` 两个零成员的实例。两个实现类没有数据成员，fxc 把它们优化成零尺寸对象，`GetClassInstance` 查不到现成的实例，因此采用 `CreateClassInstance`（偏移全 0）。`CreatePixelShader` 带类链接，`PSSetShader` 带类实例。运行时据此调 `*SetShaderWithIfaces`，把选择下标与 `D3D11DDIARG_POINTERDATA` 写进隐藏常量缓冲（布局见[接口与动态链接](../../sm5/interfaces/README.md)）。
- 两个实例各画一次，分别落在两个目标里，读回两幅。
- 两类 SKIP 分开写。负载没有启动（类链接、带接口的着色器或画建不起来）时，细节带阶段名与 HRESULT。目标先清成不透明黑，被测侧运行完两幅都还是清屏色时说明 PS 没绑上（`PsSetShaderWithIfaces` 未生效或槽 14 的布局不符），记 SKIP 并写明原因，排查看用户态驱动的日志；有写入才与 WARP 比。

### sm5_call

- HLSL 里一个带 `[call]` 的函数与两条分支（`p.x < 32` 与另一条），两条分支各覆盖半边屏幕。
- 本机 fxc（10.0.26100.0）对 `[call]` 只给 `warning X3554: unknown attribute call` 并内联，编出来的是分支各自的 `ret`，没有 `call`/`callc`。探针按实际编出的负载运行，并在标准输出打一行 NOTE。带真 `call`/`callc` 的形状由着色器单测的手写 token 流核。
- 期望值：`2 × 像素中心的 x`、分支常量 1 或 2、0、1，都是精确可表示的浮点。

## 期望值怎么算

- 位运算按 D3D 的语义在 CPU 上实现：`popc`、`clz`、`ctz`、位反转、`ubfe`/`ibfe`/`bfi`（偏移与位宽各取低 5 位、位宽 0 的处理、符号扩展）、半精度的正规数与次正规数、`msad4` 的掩码规则。算式与 HLSL 逐条对应，改一边要改另一边。
- 半精度的 `f32tof16` 按 D3D 向零舍入：截掉尾数的低 13 位，下溢得 ±0，上溢得 ±Inf。
- 导数与 snapped 通道是解析值；centroid 与 sample 1 没有固定期望（采样点由实现定）。
- gather 的期望按多重集合；覆盖掩码的期望按"0..15 且部分覆盖像素不超过两条对角线"。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 像素着色器的结果画进 RGBA32F 目标 | 浮点存储没有格式换算，0、1 与整数倍浮点能逐位比，小数能给确定容差 | 用 `R8G8B8A8_UNORM`：结果被量化到 8 位，容差要放宽 | `mesa/tests/fl11probe/fl11probe.c` 的 `sm5_mk_rt` |
| 位运算的期望值在 CPU 上按 D3D 语义重写一遍 | 两边同错时与 WARP 的比对抓不住；对固定期望比能捕获"两边都错成一样" | 只与 WARP 比 | `sm5_bits_expect` |
| 带符号提取写成字面量位移 | fxc 只在位移量是字面量时发 `ibfe`，寄存器位移会拆成 `ishl`/`ishr`，测不到这条指令 | 用寄存器位移：编不出 `ibfe` | 电脑上用 fxc 编 `bits.hlsl` 核过 |
| 比较值取 2000.5 | 纹素值是整数，比较值不与任何纹素相等，避开两边在相等时的严格性差别 | 取 2000：相等时 WARP 与文档的严格性不同 | 电脑实测 |
| gather 的结果按多重集合比（与 WARP 比、与期望比都先排序） | 四个分量在 v 方向的次序由实现定，WARP 实测与文档的书写顺序不同；排序后次序不受影响 | 按固定次序比：WARP 上就过不去 | 电脑实测 |
| 覆盖掩码不与 WARP 比，只对"0..15 且部分覆盖不超过两条对角线"判 | 裁出的多边形三角化留下内部边，边上的像素按块各写一部分采样，值不是 15；硬件驱动给 15，WARP 给 7.5 | 全幅对 15 比：WARP 上就过不去；与 WARP 逐位比：NVIDIA 与 Intel 驱动都过不去 | 电脑实测，WARP 的主对角线上 64 个像素是 7.5，NVIDIA 与 Intel 是 0 个 |
| 比较采样器用比较过滤器 | 非比较过滤器下 WARP 的 `SampleCmp` 与 `GatherCmp` 恒回 0 | 用 `D3D11_FILTER_MIN_MAG_MIP_POINT`：恒回 0，测不出东西 | 电脑实测 |
| `sm5_eval` 的 centroid 与 sample 只与 WARP 比 | 采样点位置由实现定，没有可写的固定期望 | 对像素中心比：两边可以差一个像素 | `sm5_eval` 的容差表 |
| 接口用类实例选实现 | 应用侧只有这条路能让运行时调 `*SetShaderWithIfaces`，Effects 框架不在探针的依赖里 | 用 Effects 库：多一个依赖 | `d3d11.h` 的 `ID3D11ClassLinkage` |

## 已知限制

- `sm5_call` 测不到真正的 `call`/`callc`：本机 fxc 内联 `[call]`。等编译器换了或用手写字节码再补。
- `sm5_gather` 测的是 2×2 块的位置与偏移的 x 分量；四个分量在 v 方向的排列次序由实现定，期望值按多重集合比，与 WARP 的比也先排序，次序不作为判据。
- `sm5_eval` 的覆盖掩码在三角形内部边上不是 15，判据只约束范围与数量。
- 接口的隐藏常量缓冲布局归[接口与动态链接](../../sm5/interfaces/README.md)，探针只按应用侧的接口用它，不直接读写那个缓冲。
