# 视频处理查找表的设计

上级：[视频处理查找表](README.md)。

## 概述

查找表的复合级在一路取样之后、解码半之前替换取样值。复合级由三段组成：CSC、一维表、三维表；输入映射与输入流的格式有关，输出映射与 `ColorSpace3DLUTOutput` 有关。复合级之后的空间由 `ColorSpace3DLUTOutput` 定义，解码半按这个空间构造，原色与传输特性换算、编码半照视频处理的现行管线。多路叠层时，层与中间缓冲的混合在输出一侧的线性光上做 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:26]。

能力回答、建处理器与每帧录制取同一份纯逻辑（`d3d12_video_lut_rules.h`）。每帧把用到的表从应用给的纹理拷进命令分配器的临时缓冲，层着色器按缓冲地址读表；应用可以为每一路、每一帧给不同的表。

## 复合级的位置

D3D12 的 VPBlit 管线把复合级说成替换原来的去伽马与 CSC 两级 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:12]。本驱动的层着色器没有单独的去伽马级，颜色管线是"解码半 → 可选的原色与传输特性换算 → 编码半"，取样值直接进解码半。因此复合级插在取样与解码半之间，解码半改按 `ColorSpace3DLUTOutput` 构造：复合级的输出空间由这一项定义 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:22]，解码半本来就是"从某个已定义的颜色空间到全范围 RGB"。滤镜并进解码半，因此作用在复合级之后的全范围 RGB 上。

各段如下，着色器与 C 参照逐式相同：

1. 输入映射：输入格式是 YUV（NV12、P010、YUY2、AYUV）时 R = V、G = U、B = Y；RGB 格式按 R、G、B [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:363-367]。取样值按格式的全表示范围归一化，不做视频范围的展开，P010 取 `v10 / 1023` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:355、367]。
2. CSC：参数里给的是 `pCSCMatrix[4][3]`，`pCSCMatrix[x][y]` 是 `Mxy` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:426-432]。着色器读三行四列，第 c 行是 `(M0c, M1c, M2c, M3c)`，`O_c = M0c·R + M1c·G + M2c·B + M3c`。三个通道各钳到 [0, 1]。
3. 一维表：每通道用自己那一路的值查同一张表的自己那个通道，表项含 R、G、B 三个通道。没有间隔曲线时按均匀间隔，第 i 项对应 `i / 1023`，在相邻两项之间线性插值；有间隔曲线（`R16_FLOAT`、宽 1024）时按升序二分找 `s[i] < x ≤ s[i+1]` 的区间后插值，x 不大于首项取首项、不小于末项取末项。两种查法的输出都钳到 [0, 1]。规范只要求间隔曲线把 [0, 1] 映射到表的项，不要求一维表的表值单调。
4. 三维表：坐标是钳位后的三个通道各乘 `N − 1`，R 走宽、G 走高、B 走深，表按 z 外层、y 中层、x 内层排 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:473-500]。三线性取周围 8 个顶点；四面体按三个小数部分的大小次序选出六个四面体之一，取其中的 4 个顶点，立方体的对角线两端始终参与。
5. 输出映射：三维表的输出空间是 YCbCr 时按 Y = B、U = G、V = R 排回取样值的三个通道，是 RGB 时原样 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:664]。

色度上采样的取样位置取 `UpsampledChromaInput` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:16]，代替该路 `CUSTOM` 的颜色空间去调色度采样位置的换算。alpha 不参与复合级，仍然参与混合。走复合级的一路，其输入流的颜色空间是 `CUSTOM`，不能用来构造解码半；解码半的输入空间取 `ColorSpace3DLUTOutput`。解码半核对颜色空间类型时用的格式也取复合级之后的格式：`Format3DLUT`，该空间是 YCbCr 时取 AYUV，与建处理器时的格式对判定同一来源（`d3d12_video_lut_pair_input`）。不用输入流的格式：NV12 输入配 RGB 的 `ColorSpace3DLUTOutput` 时，按 NV12 核类型会判成不符，退回 NV12 缺省的 BT.601 有限范围 YCbCr 解码，复合级的输出被当成 YCbCr 再换算一次。

## 混合的空间

规范要求复合级之后的混合总在线性伽马上做：从 `ColorSpace3DLUTOutput` 换算到线性（已经在线性时不换算）、在线性上混合、再换算到 `D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC.ColorSpace` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:26]。本驱动的层与中间缓冲之间的混合因此在输出一侧的线性光上做，换算放在层着色器里：

1. 这一路的取样值照旧走完解码半、原色与传输特性换算、编码半，得到输出一侧传递特性上的全范围 RGB。
2. 混合系数 k 是平面 alpha 乘像素 alpha（启用流 alpha 时）。k 不小于 1 时直接覆盖中间缓冲里那一像素，k 为 0 时不动，两者都不做换算。
3. k 在 (0, 1) 时：这一路与中间缓冲里已有的值都按输出的传输特性解到线性（`trc_to_linear`，BT709 一档按 BT.1886 的 2.4 次幂，PQ 按 ST 2084 并乘 10000/203），按 k 加权，再编码回同一侧写回中间缓冲（`trc_from_linear`）。

中间缓冲的内容仍是输出一侧传递特性上的全范围 RGB（RGBA16F），因此背景一趟、中间缓冲的清理与最后 `vp_output.comp` 一趟的编码半都不变。选这条而不是"中间缓冲改存线性"的理由：单路与 alpha 全 1 的一路混合系数为 1，走第 2 条的覆盖，结果与改动前逐个相同；中间缓冲改存线性则每一路都要先解到线性，单路的读数会跟着 pow 的往返多出不到一个 8 位码值的漂移。

代价：只有 k 在 (0, 1) 的像素付换算，一个像素两侧各一次解到线性、一次编码回来，即 9 次 `pow`（每个通道 3 次）。1920×1080 一帧、一层次全透明叠层约 1900 万次 `pow`；不透明与完全透明的层次付零。同一口径的 C 参照（`d3d12_video_lut_blend_linear`）与三张表的参照放在同一个纯逻辑头里，由单测逐式核对。

## 表资源与暂存

两个资源标志与 WDK 头的 `D3D12DDI_RESOURCE_FLAG_0106_VIDEO_PROCESS_3DLUT_ONLY`（0x4000）、`D3D12DDI_RESOURCE_FLAG_0106_VIDEO_PROCESS_1DLUT_ONLY`（0x10000）同值 [SDK: um/d3d12umddi.h]。带 `1DLUT_ONLY` 的资源必须是 `TEXTURE1D`；带 `3DLUT_ONLY` 的资源必须是三边相等的 `TEXTURE3D`，边长取 17、33、45、65 之一。纹理的已知位因此是 0x17FFF。本驱动不为这两个标志选特别的布局，按普通纹理建；表的内容每帧经拷贝进缓冲。原因：内部着色器仅经缓冲设备地址访问；规范允许驱动多分配并按自己的布局透明处理 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:57]。

每次 `ProcessFrame` 对画了的一路拷用到的表，各一次 `cmd_copy_image_to_buffer`（经 `vp_image_copy`）：

- 一维表：宽 1024、高 1，区域是整行。
- 间隔曲线：应用给了才拷，格式固定 `R16_FLOAT`、宽 1024、高 1。
- 三维表：`N × N × N`，一次拷 N 层，`buffer_image_height` 取 N。

缓冲里的行距按 256 字节向上取整：一维表与间隔曲线各一行；三维表的层距等于行距乘 N，总字节数等于层距乘 N。例：65³ 的 RGBA16F 三维表行距 768、层距 49,920、共 3,244,800 字节；17³ 的 RGBA16F 三维表行距 256、层距 4,352。

拷完与非线性输入的暂存合成一条屏障（传输写 → 计算读）。表的内容可以在两帧之间被应用改写，`UpdateFlags` 不作缓存依据：每帧都拷。

## 参数块

查找表参数块是 `struct d3d12_video_vp_lut_params`，112 字节。成员按 std430 对齐（CSC 的三行四列占 48 字节，三个地址按 8 字节对齐），C 侧的静态断言锁住每个偏移，GLSL 侧的结构逐字段相同。字段与偏移见[参考](reference.md)的"参数块"。

层参数块的 `lut_params` 在偏移 40，8 字节，放这一层查找表参数块的设备地址；0 表示这一层不走复合级。该槽由两个 32 位填充位置合成，层参数块的总大小仍是 352 字节。`SOURCE_STREAM` 的只写 alpha 一趟不读颜色，`lut_params` 为 0。

查找表参数块接在输出参数块之后，与层参数块、输出参数块同一次 `cmd_update_buffer` 上传。每帧只为暂存了表的一路填一份；每份的序号按暂存的次序。

## 能力回答

类 52（`PROCESS_SUPPORT1`）的 `SupportLUT` 只在输入样本的颜色空间是 `CUSTOM` 时回答，其余情况四个出参全 0 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:719]。到 `FilterRangeSupport` 为止的字段交给类 5 的回答函数写，不另写一份判定。

输入是 `CUSTOM` 时，输入流没有已定义的颜色空间，共用判定里的输入一侧换成复合级之后的值：格式取 `Format3DLUT`，颜色空间取 `ColorSpace3DLUTOutput`；该空间是 YCbCr 时格式取 AYUV 作类型核对（表的格式都是 RGB，直接代入会被判成类型不符）。两张表的格式先各核一次，不合时整组不支持。通过时：

| 出参 | 取值 | 含义 |
|---|---|---|
| `Flags` | 0x7 | 做整个复合级；接受间隔曲线；不要求一维表的表值单调递增 |
| `Native1DLUTSize` | 1024 | 一维表与间隔曲线的项数 |
| `Interpolation3DLUTFlags` | 0x3 | 三线性与四面体 |
| `Dimension3DLUTFlags` | 0xF | 四种维度 |

1024 项的理由：10 位输入的每个码值各占一项，8 位输入在相邻两项之间插值；每项 8 字节时表为 8 KiB。

类 5（`PROCESS_SUPPORT`）对 `CUSTOM` 输入仍返回不支持：它的输入一侧不做代入，共用判定按 `color-space` 拒绝。两个表的格式在能力回答与建处理器里用同一组五种。

## 建处理器与每帧核对

建处理器 `_0106` 每路的 `ConfigurationLUT` 先与颜色空间核对，再按共用判定核格式对：

1. 输入颜色空间是 `CUSTOM` 时必须置 `ENABLE`，否则按 `color-space` 拒绝；置了之后按 `lut-flags`、`lut-format-1d`、`lut-format-3d`、`lut-interp`、`lut-dimension` 的次序核，第一处不合即停。
2. 颜色空间已定义的一路，配置必须不带任何位，否则按 `lut-flags` 拒绝：这一路走原来的颜色管线。
3. 格式对：`CUSTOM` 的一路按复合级之后的输入一侧核，其余按应用给的格式与颜色空间核。

查找表的核对放在格式对之前。原因：`CUSTOM` 而未开 `ENABLE` 时，`Format3DLUT` 还是 0，先核格式对会把它报成 `input-format`。每路的配置存进处理器对象，与描述同寿命。

`ProcessFrame` `_0106` 的每帧核对接在现有的每帧核对之后：

1. 逐路比对这一帧的 `LUTMode.Configuration` 与建处理器时存下的七项，第一处不同即按 `lut-config` 拒绝。
2. 没开 `ENABLE` 的一路不看其余，也不走复合级。
3. 开了的一路：一维表非空、是 `TEXTURE1D`、格式等于配置、宽 1024；间隔曲线给了就必须是 `TEXTURE1D`、`R16_FLOAT`、宽 1024；三维表非空、是 `TEXTURE3D`、格式等于配置、三边都等于维度码的 N。
4. 三张表的子资源都要能拆成平面 0、mip 0、层 0。三维表没有子资源下标，取 0。

任一不合即拒绝整帧，写一行原因，列表进入出错态。这一帧画了的一路才暂存表并填参数块：源矩形为空、目标矩形在输出面外、与输出目标矩形不相交的一路不画，也不暂存。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 复合级插在取样之后、解码半之前，解码半按 `ColorSpace3DLUTOutput` 构造 | 本驱动的颜色管线没有单独的去伽马级；规范说复合级替换去伽马与 CSC，输出空间由 `ColorSpace3DLUTOutput` 定义 | 在解码半之后另插一级 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:12]、[推断] |
| 表每帧拷进命令分配器的临时缓冲，层着色器按缓冲地址读 | 内部着色器只有推常量与缓冲地址；表的内容可以在两帧之间被应用改写 | 给着色器开描述符直接采样表；按 `UpdateFlags` 缓存 | 内部着色器的访问方式 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:608-668] |
| 一维表 1024 项 | 10 位输入每个码值一项、8 位输入插值；8 KiB 以内 | 报更小的项数 | 规范不限定 `Native1DLUTSize` |
| 能力回答、建处理器与每帧核对用同一份纯逻辑 | 三份写法会漂移 | 各写一份判定 | — |
| 两个表资源标志只判维度，不选布局 | 规范允许驱动多分配并按自己的布局透明处理 | 为两个标志另建布局 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:57] |
| 多路混合在层着色器里换算到输出一侧的线性光，中间缓冲仍按输出的传递特性存 | 规范要求混合在线性上做；只改混合一处，背景、清理与输出一趟都不动，混合系数为 1 的一路结果与改动前逐个相同 | 中间缓冲改存线性、输出一趟再编码；或混合前另起一遍把中间缓冲解到线性 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:26]；代价见"混合的空间" |

## 限制

- 混合已在输出一侧的线性光上做（见“混合的空间”），与 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:26] 一致。两路半透明叠加的读数因此与改动前不同：先画的一路是 0.2、后画的一路是 0.8、平面 alpha 0.5 时，改动前在读数上加权得 0.5（8 位 128），改动后得 0.608（8 位 155）。探针 `d3d12probe -vproc` 的 `vproc_alpha_blend.plane_0.5` 用的是同一组代数，其 CPU 参照仍按伽马上加权，这一项在开发板上因此读成超差，直到参照改到线性为止；参照在 `mesa/tests/d3d12probe/d3d12probe_vpure.h` 的 `d12v_pure_vp_expect`（平面 alpha 一段），归探针模块。`vproc_alpha_blend.multi_stream` 的两路都不透明，结果与改动前逐个相同。
- 查找表的 DDI 在视频特性版本 37（`D3D12DDI_FEATURE_VERSION_VIDEO_0106_0`）引入，本驱动按版本 44（`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`）填表 [SDK: um/d3d12umddi.h]。运行时支持的视频特性版本低于 37 时，处理器与一帧的新入口不存在，应用侧的 `ID3D12VideoDevice5`、`ID3D12VideoProcessCommandList5` 也取不到，查找表无法使用。此时本驱动按版本 30 的入口工作，查找表一项不存在。各份运行时接受的视频特性版本：
  - Windows 11 24H2 的系统运行时（ARM64 `D3D12Core.dll` 10.0.26100.9457）：25、27～32、43，不收 44；本驱动报 `[44, 30]` 时它启用 30，查找表不可用。反汇编这一份 `D3D12Core.dll` 确认：扩展特性协商的判定只收 25～43 再扣掉封锁表 18～21、26、33～42；开发板实测启用 30。
  - Agility SDK 正式版 1.620.2：25、27～32、43～51，收 44。反汇编这一份 `D3D12Core.dll` 确认：判定放宽到 25～51，封锁表与系统运行时相同；开发板实测按应用本地装载这一份时启用 44，查找表可用。
  - Agility SDK 预览版 1.722.1：与 1.620.2 相同（反汇编这一份 `D3D12Core.dll` 确认）。这一份要求开发者模式：开发者模式关闭时它输出 `Preview releases of D3D12Core require Developer Mode.`，`d3d12.dll` 取不到核心模块，建设备失败（反汇编确认；建设备失败而不退回系统运行时一点为 [推断]）。
  - 应用要用查找表，须按应用本地装载 1.620.2 以上的 Agility SDK 运行时（导出 `D3D12SDKVersion` 与 `D3D12SDKPath`）[参考: ext-src/DirectX-Specs/d3d/D3D12Redistributable.md:177-215]。
- P010 只作视频处理的输入，不作输出，查找表这一路的输出不会落到 P010。视频处理的格式表把 P010 列为仅输入（[视频处理的参考](../video-processor/reference.md)的"格式码"，`VideoProcessorState.h` 的 `FormatTableAt`），格式对判定对 P010 输出按 `output-format` 拒绝。
