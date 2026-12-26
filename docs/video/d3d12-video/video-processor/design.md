# 视频处理器的设计

上级：[视频处理](README.md)。

本文件写视频处理器的工作原理、流程、并发规则与设计选择。

## 概述

视频处理器把最多 8 路输入合成到一幅输出表面。每一路输入先按自己的颜色空间换成全范围 RGB，再按源与目标矩形缩放、按朝向摆放、按每像素 alpha 乘平面 alpha 混合；多路按输入次序叠加；输出是 YCbCr 时再换回 YCbCr 写两个平面。去隔行只报 bob，一个输入帧产生一个输出帧：仅取所选一场的行，在场内插值补出整帧。

绘制不经图形管线。每帧的颜色与几何换算在 CPU 上完成，写进参数块；三份内部计算着色器经缓冲设备地址读输入面、读写中间缓冲、写输出面。背景、各层与输出是三个独立的派发类别，同一份层着色器覆盖九种输入格式、逐行与按场取行、混合颜色与仅写 alpha。D3D11 视频处理器采用同一组纯逻辑函数与同一组逐值规则，区别仅在绘制机制，见[视频处理器的设计](../../d3d11-video/video-processor/design.md)。

## 分层与代码位置

| 层 | 文件 | 内容 |
|---|---|---|
| 对象与入口 | `d3d12_video_vp.h`、`d3d12_video_vp.c` | 处理器对象、三个 DDI 入口、建参核对 |
| 纯逻辑 | `d3d12_video_vp_rules.h` | 建参与每帧核对的函数、原因短词、格式码、两份参数块、组数、打包与拆包的参照 |
| 查找表 | `d3d12_video_lut_rules.h` | 见[视频处理查找表](../lut/README.md)：表格式、配置核对、参数块、CSC 与两种表的 C 参照 |
| 换算 | `d3d12_video_vp_state.cpp` | 描述与每帧参数换成 `VideoProcessorState.h` 的状态，填两份参数块 |
| 录制 | `d3d12_video_vp_record.c` | `pfnProcessFrame`：核对、平面信息、分流、硬件段与后备 PanVK 录制 |
| 分流 | `d3d12_video_vp_route.c`、`d3d12_vp_rga3.c` | 录制期 RGA3 预判、中性段记录打包、执行期 S1 取址与提交写表 |
| 着色器 | `internal_shaders/vp_background.comp`、`vp_layer.comp`、`vp_output.comp` | 背景、一层、输出 |
| 生成器 | `internal_shaders/gen_internal_spirv.py`、`d3d12_internal_spirv.h` | GLSL 离线编成 SPIR-V，码流存进头文件 |

纯逻辑与录制分开的原因：建参的核对、两份参数块的偏移与工作组的组数都能在电脑上逐值核对；录制一侧只剩资源、临时缓冲与派发次序。着色器不直接参与构建，由生成器编成码流；推常量的偏移从码流读出，参数块的偏移由 C 侧的静态断言与 GLSL 侧的结构逐字段对应。

## 处理器对象

对象存描述（输出描述一份、输入描述 8 份、魔数）及各路处理器自用的 RGA3 停用标志与按原因去重的日志掩码（同一原因每个处理器只写第一次，录制与执行共用这组状态）。建参大小返回 `sizeof(struct d3d12_video_processor)`，建参时清成零值再写魔数与副本，拆时清魔数。不建 GPU 对象，不需要按路数变长分配。`PROCESSOR_SIZE` 能力仍返回 0：每帧的参数在录制时换算，处理器不存常量块。

建参的核对次序固定，第一处不合即停并写一行原因：

1. 节点号是 0 或 1（本设备只有一个节点）。
2. 保护会话为空（本驱动不报受保护会话）。
3. 输入路数 1～能力回答的上限，描述数组非空。
4. 输出描述：立体为假、alpha 填充四种之一、`SOURCE_STREAM` 时流号小于路数。
5. 每一路：与输出组成的格式对（格式、颜色空间、尺寸、立体）经共用判定；立体格式为 MONO；去隔行只含 BOB；滤镜位只含亮度、对比度、色调、饱和度；亮度键关；过去与将来参考帧个数为 0；自动处理关。

场类型在每帧的输入参数里，建参时不核。格式对、颜色空间与尺寸的判定是 `d3d12_video_process_pair_check`（`d3d12_video_caps.c`），`PROCESS_SUPPORT` 的回答与建参都调它，回答与核对不会各写一份。

## 并发与加锁

- 调用与录制在创建处理列表的应用线程上，`pfnProcessFrame` 不改处理器对象里的描述与副本，只读它们并把换算结果写进这一帧的临时缓冲与命令缓冲；同一处理器可被多个处理列表在不同线程上引用。
- 处理器对象里的按原因去重日志掩码是唯一被改写的成员，写入是单字比较后写（见"处理器对象"一节），同一原因最多写一行；不引设备锁，也不在中断级调用。
- 暂存与临时缓冲按列表分配，不跨列表共享；列表的命令分配器由运行时保证同一时间只在一个线程录制，本模块不另加锁。
- IRQL：入口只在 `PASSIVE_LEVEL` 调用；`pfnProcessFrame` 不做等待与轮询，不访问中断级资源。

## 访问方式与暂存

三份内部计算着色器仅经缓冲设备地址读写内存，不给它们开描述符、图像视图或采样器。这样做的原因有三项：

- 内部着色器的现有机制只有推常量与缓冲指针。
- 纹理仅在带 `UNORDERED_ACCESS` 标志时才有存储用途，视频处理的输出通常仅带渲染目标标志，而且可能被选成 AFBC。
- 视频格式在 D3D12 一律线性，解码输出这一最常见的输入可以直接按地址读。

每个面的取用信息由录制入口填 `struct d3d12_video_vp_plane`：设备地址、一行的字节数、平面的纹素宽高、有内容的行数、是否线性。

- NV12 与 P010 的平面取视频布局：资源地址加层号乘 `array_stride` 再加平面偏移，行距取 `row_pitch`，一律线性。
- YUY2 与 AYUV 在视频资源一侧建成平面 0 的 `R8G8B8A8_UNORM` 线性取样别名，其余 RGB 格式取纹理模块返回的子资源信息：偏移与行距；布局类别为线性的面有行距，u-interleaved 与 AFBC 的面仅提供偏移。非线性的面仅出现在 RGB 纹理上。
- 单平面打包视频格式（YUY2、AYUV）的块几何与拷贝平面尺寸取公共层 `VideoFormat.h`：每个纹素占平面 0 的 4 字节，YUY2 平面宽为像素宽的一半、AYUV 与像素宽相等。当按 `PIPE_FORMAT_AYUV` 占位描述的 8 位块宽返回 1 字节时，纹理拷贝会将 256 字节行距换算成 256 个 4 字节纹素，导致源缓冲每行跨 4 行读取。因此，`d3d12_texture_rules_block_geometry` 与 `d3d12_tcopy_plane_mip_extent` 对视频格式统一取公共层的纹素字节数与平面尺寸。

非线性的输入面在合成之前复制进线性的暂存缓冲：仅复制源矩形覆盖的一块，行距是宽乘每像素字节数再按 256 字节向上取整；暂存的坐标原点随之平移，参数块的仿射重新按暂存的宽高与原点归一化，平面地址与行距改为暂存的值。暂存块的原点落在奇数行上时，场号取反，块内的行号与场号之和才与原绝对行号同奇偶。

非线性的输出面同样经暂存：输出一趟写进紧排的线性暂存，写完之后复制回输出面的目标矩形。目标 alpha 要保留时（不写 alpha，或 `SOURCE_STREAM` 的输出分两趟），输出一趟之前先把目标矩形复制进暂存，输出一趟读到原来的 alpha 才仅换 RGB。

暂存、中间缓冲与参数块都取自命令分配器的临时缓冲：线性分配、随分配器复位回收，不另建长期分配。大于 64 KiB 的请求单独一块。同一张处理列表可以执行多次，因此录制时写进临时缓冲的参数块与暂存内容在执行时不再修改。

## 每帧的派发次序

`pfnProcessFrame` 的次序：

1. 核对列表处于录制态，取得命令缓冲。
2. 核对处理器对象的魔数、两个参数块指针与路数。
3. 每帧核对（见 [视频处理器参考](reference.md) 的"每帧的核对"），第一处不合即停：列表进入出错态并写一行原因。
4. 取各路输入与输出的平面信息。
5. 分流接入点按设备事实、处理器停用状态、查找表复合级启用与平面布局选路；选 RGA3 时开硬件段把后备 PanVK 录进段内后备命令缓冲，结束前合拢硬件段。
6. 换算：失败时按状态码写原因；目标矩形整块落在输出面之外时整帧不录、写一行说明、不置出错。
7. 从临时缓冲分配非线性输入的暂存、中间缓冲、非线性输出的暂存与参数块。
8. 录命令：
   1. 非线性输入的复制入与它之后的一条屏障（传输写 → 计算读）。
   2. 参数块一次 `cmd_update_buffer` 写入，之后一条屏障（传输写 → 计算读）。
   3. 背景一趟：整块中间缓冲写背景色与要写的 alpha；之后一条屏障（计算写 → 计算读写）。
   4. 每路一趟层，按输入次序，第 0 路在最下。每趟只处理该路目标矩形与输出目标矩形的交，之后的屏障同上。
   5. `SOURCE_STREAM` 指定的那一路本帧画了、该路格式带 alpha、输出也带 alpha 时，再派一趟该路的层（仅写 alpha，平面 alpha 不参与），之后一条屏障。
   6. 输出一趟：RGB 输出一个调用一个像素；NV12 输出分亮度与色度两趟，色度一个调用一个色度样本，按输出的色度采样位置在中间缓冲上取 2×2 的平均。`SOURCE_STREAM` 的 alpha 流画了时 RGB 输出录两趟：第一趟整块仅写 RGB、保留目标的 alpha，第二趟仅在这一路的目标矩形内写 alpha，两趟之间一条屏障。
   7. 输出之后一条屏障（计算写 → 传输与计算读写）。
   8. 非线性输出的复制回。
9. 写关键行：每种（输入格式、输出格式、路由、输出是否经暂存、是否 bob）第一次录制写一行，此后仅计数。

中间缓冲是线性 RGBA16F，宽高等于裁到输出面内的目标矩形，行距是宽乘 8 字节。一个像素两个 32 位字，低字放 r、g，高字放 b、a。

三份着色器都是 8×8 个调用的一组，一个调用一个输出像素；组数是宽高各按 8 向上取整。NV12 输出的色度一趟按 4:2:0 的边界向外取整：目标矩形的左、上边界按半值向下取整，右、下边界按半值向上取整，样本数是两者的差。

## 参数块与格式码

每层一份层参数块（352 字节），每帧一份输出参数块（160 字节）。`SOURCE_STREAM` 的仅写 alpha 一趟另占一份层参数块；输出分两趟时输出参数块两份。成员一律放进 `vec4` 或 8 字节对齐的 `uint64_t` 槽，C 侧的 `static_assert` 锁住每个成员的偏移，GLSL 侧的结构逐字段相同；生成器不读 `buffer_reference` 结构的偏移。

推常量三份着色器共用，16 字节：参数块的设备地址、趟别、对齐填充。参数块放地址而不放内容的原因：每层参数约 350 字节，超过推常量的 128 字节上限；同一趟内各调用读同一份参数块。

格式码为九种格式各分配一个值（1～9），DXGI 值与格式码的对照仅在 `d3d12_video_vp_fmt_of_dxgi` 一处，GLSL 侧的常量取同值。着色器按格式码在一份程序里分支取样与打包；同一趟内格式码不变，分支一致。两种单平面打包 YUV 输入在 `vp_layer.comp` 中按内存字节拆包：

- `DXGI_FORMAT_AYUV` `[SDK: shared/dxgiformat.h:113]`：每像素四个连续字节依次为 V、U、Y、A `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/recommended-8-bit-yuv-formats-for-video-rendering.md:94-96]`，对应 `R8G8B8A8_UNORM` 视图通道 V→R8、U→G8、Y→B8、A→A8 `[参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:363]`。着色器读取小端 32 位字后，取字节 2（B8）作 Y、字节 1（G8）作 U、字节 0（R8）作 V、字节 3（A8）作 A。
- `DXGI_FORMAT_YUY2`：每 4 字节包含两个相邻像素 Y0、U、Y1、V `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/recommended-8-bit-yuv-formats-for-video-rendering.md:119-123]`；偶数列取字节 0 作 Y，奇数列取字节 2 作 Y，U、V 分别取字节 1 与字节 3。

层参数块的成员分六组：

- 输入格式码、趟别、场号、标志位。
- 平面 alpha、色度的取样偏移 `du` 与 `dv`、是否换算原色与传输特性、两侧的传输特性码。
- 中间缓冲像素中心到源平面归一化坐标的仿射，两行 3×4；裁剪框，中间缓冲坐标。
- 颜色管线的三段矩阵，各三行四列：解码半（含滤镜）、原色矩阵、编码半。
- 三个平面各自的地址、行距、纹素宽高与有内容的行数。
- 中间缓冲的地址与行距。

输出参数块的成员分五组：

- 输出格式码、是否写 alpha、目标矩形在平面 0 的原点与宽高。
- 输出色度的取样偏移。
- 中间缓冲的地址与行距。
- 两个输出平面的地址与行距；平面 1 的原点。
- 背景色与 alpha（已按输出一侧换成全范围 RGB）、编码半的三行。

字段的完整表与偏移见 [视频处理器参考](reference.md)。

## 颜色与几何的换算

每一路按同一条换算链（`d3d12_video_vp_state.cpp`），每个数都取 `VideoProcessorState.h` 的函数：

1. `ResolveColorSpace`：D3D12 只有 2.0 版色彩空间，版本恒为 2.0。2.0 版的类型与所在侧的格式不符时按该格式的缺省画、不返回错误，每个处理器写一行说明。保留值与表外值不可用，拒绝。
2. `BuildColorPipeline`：解码半（含四项滤镜）、可选的原色与传输特性换算、编码半。有效原色或传输特性不同时才做这一段；传输特性之一为 HLG 时不可换算，拒绝并写 `color-space`。
3. 三个矩形：源矩形按输入面的坐标解释（旋转之前），目标矩形按输出面的坐标解释，输出目标矩形在输出面上裁剪。D3D12 没有"未启用矩形"这一说，源与目标矩形一律按启用传入。
4. `PlanLayer`：按朝向把源与目标对应起来，镜像在旋转之后施加；目标矩形与输出目标矩形不相交的一路不画。
5. `NormalizeSourceRect`：源矩形按平面 0 的像素宽高归一化（单平面格式在录制入口把资源描述的像素宽高填入 `plane[0].width` 与 `height`）。
6. `ChromaSamplingOf`：4:2:0 的色度在"水平左"时补半个亮度像素，即色度的取样坐标向右补 `0.5 / 纹理宽`；"垂直上"同理补 `0.5 / 纹理高`；YUY2、AYUV 与 RGB 不偏移。
7. `ResolveDeinterlace` 与 `BobField`：按场类型与本帧的输出帧号定场号；描述没有开 BOB 而本帧是隔行时按逐行画并写一行说明。
8. `StreamPixelAlpha` 与 `StreamPlanarAlpha`：平面 alpha 裁到 [0, 1]，像素 alpha 是否参与混合。

仿射的构造：中间缓冲的像素中心 (x + 0.5, y + 0.5) 先按该路的目标矩形化成 [0, 1] 的 s、t，再按朝向映到归一化源矩形的 [u0, u1] 与 [v0, v1]。顺时针 90 度与 270 度交换输出与输入的两个轴，180 度把两个轴同时反向；镜像由 `PlanLayer` 换过源矩形的两端。

矩阵与传输特性曲线在层着色器里施加：解码半、可选的原色变换与编码半由 `BuildColorPipeline` 选定，曲线用 `trc_to_linear` 与 `trc_from_linear` 按参考的 `cs_trc_to_linear`、`cs_trc_from_linear` 同一组式子实现，C 侧只填系数，不按像素换算。

输出一侧：

1. `ResolveAlphaFill`：四种 alpha 填充模式。
2. `ResolveBackgroundColor` 与 `BackgroundTargetColor`：背景色按 RGBA 解释（D3D12 的输出描述没有 YCbCr 背景色），换成输出一侧的全范围 RGB；不做原色与传输特性换算。
3. `EncodeFromFullRgb`：全范围 RGB 换成输出的取样值。RGB 输出的编码半是单位阵，换算已在各层的层参数块里做完；NV12 输出的编码半把全范围 RGB 换成输出的 YCbCr 取值与范围。
4. `OutputChromaSampling`：输出色度一趟的取样偏移。

NV12 输出的各层先合成到 RGBA16F 中间缓冲：多路叠加、平面 alpha、YUV 之间的矩阵与范围换算都在全范围 RGB 上做，与 RGB 输出同一条路。输入是 YCbCr 画到 NV12 输出因此同样按两侧的矩阵与范围换算。

## alpha 填充

输出 alpha 由 alpha 填充模式决定：

- `OPAQUE`：输出 alpha 固定 1.0。
- `BACKGROUND`：取背景色的 alpha。
- `DESTINATION`：不写 alpha，保留目标表面原来的 alpha。
- `SOURCE_STREAM`：输出 alpha 取自指定的那一路输入。

输出 alpha 由输出一趟按 `alpha_write` 写。`alpha_write` 为 1 时取背景一趟写进中间缓冲的 alpha：`OPAQUE` 与 `SOURCE_STREAM` 写 1.0，`BACKGROUND` 写背景 alpha。`DESTINATION` 的 `alpha_write` 为 0，输出面原来的 alpha 保留。层一趟仅写中间缓冲的 RGB。

`SOURCE_STREAM` 分三种情况：

| 指定的那一路 | 背景一趟 | 各层之后 | 输出 |
|---|---|---|---|
| 本帧画了，格式带 alpha | 仅写 RGB | 该路再派一趟层，仅写 alpha；平面 alpha 不参与 | 两趟：整块仅写 RGB，再在这一路的目标矩形内写 alpha；矩形之外的 alpha 不改 |
| 本帧画了，格式不带 alpha | 连同 alpha 1.0 写满输出目标矩形 | 无 | 一趟，写 alpha |
| 本帧没有画（源矩形为空、目标矩形整块在输出面外、与输出目标矩形不相交） | 仅写 RGB | 无 | 保留目标 alpha |

格式带 alpha 的判定是 `d3d12_video_vp_fmt_has_alpha`：AYUV、R8G8B8A8、B8G8R8A8、R10G10B10A2、R16G16B16A16_FLOAT 带；NV12、P010、YUY2、B8G8R8X8 不带。

层的混合系数是每像素 alpha 乘平面 alpha：`Cd = Cs·(As·Ap) + Cd·(1 − As·Ap)`。`AlphaBlending.Enable` 为假时这一层直接覆盖，像素 alpha 不参与；为真时格式带 alpha 的一路取采样到的像素 alpha，否则 As 为 1。调色板 alpha 本驱动不报，按 1。

NV12 输出没有 alpha 通道：要写的 alpha 小于 1 时不生效，每个处理器写一行 `not-applied field=AlphaFillMode`。`SOURCE_STREAM` 的逐像素 alpha 在换算一侧看不到取值，不写这一行。

## bob 与滤镜

bob 的场号由场类型与本帧的输出帧号定：顶场先时帧号偶数取顶场（0）、奇数取底场（1）；底场先时相反。`RateInfo.OutputIndex` 按 0、1、0、1 依次给出。

按场取行在着色器里按 `BobRowsAt` 的同一组算式逐像素计算：

- 所选一场的行是帧里的第 f、f + 2、f + 4……行，f 是场号；序号 k 的行中心在帧行坐标 2k + f + 0.5。
- 输出像素的纵坐标 v 对应的帧行坐标是 p = v × 平面的纹理行数，它在场里的连续位置是 q = (p − f − 0.5) / 2。取 k0 = floor(q) 与 k0 + 1 两行，后一行的权重是 q 的小数部分。
- 两个序号都夹在 [0, 最后一行的序号] 内。最后一行的序号按有内容的行数算，不按纹理行数：解码表面对齐出来的行一行也不取。
- 色度用色度平面自己的行数算；隔行的 4:2:0 内容色度也按场排，色度第 c 行属于第 c & 1 场。
- 两场各自落在原来的行位置上，交替输出两场时画面不上下跳动。

四项滤镜在下标 0～3：亮度、对比度、色调、饱和度，`FilterLevels` 按下标取。未报的四个滤镜即使取值非 0 也不参与。描述开了的滤镜本帧取值越界时裁到范围，每个处理器每个下标写一行 `clamp field=FilterLevels`。滤镜并进解码半，作用在全范围 RGB 上：亮度加偏移，对比度按 0.5 为中心缩放，色调与饱和度按 luma 权重的矩阵换算。

## 分流接入点

分流接入点在录制入口里调一次，位置在每帧核对、查找表核对与取各面平面信息之后、换算层与输出参数块之前：

```c
enum d3d12_video_vp_route
d3d12_video_vp_route_of(struct d3d12_device *dev,
                        struct d3d12_video_processor *proc,
                        const D3D12DDIARG_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS_0032 *out,
                        const D3D12DDIARG_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS_0043 *in,
                        UINT n, const struct d3d12_video_vp_planes *planes,
                        bool lut_composite, const char **why);
```

枚举含 `D3D12_VIDEO_VP_ROUTE_PANVK = 0` 与 `D3D12_VIDEO_VP_ROUTE_RGA3 = 1`。录制期预判与执行期提交由 `d3d12_vp_rga3.c` 协同处理：

1. **开关与节点门控**：适配器事实不可用或 `VideoVpHw` 为 0 时直接返回 PanVK（`*why = "panvk"`），不调用公共层判定，也不写硬件日志。
2. **处理器停用与查找表**：`proc->rga3_disabled` 非 0 时直接回 `"disabled"`；任一输入流启用了查找表复合级时直接回 `"lut-composite"`，两类原因都在处理器维度只写第一次。
3. **公共层预判与硬件段**：将帧参数、色彩空间、滤镜与面内偏移换算为 `struct vcore_rga3_route_in`，用 32 位占位基址调 `vcore_rga3_route`。不通过则写一次原因并按 PanVK 录制；通过则将基址清 0 的中立描述与输入输出资源句柄、偏移存进段记录，经 `d3d12_vp_hw_seg_begin` 切出后备命令缓冲录制整帧 PanVK 作为回退，帧尾调 `d3d12_vp_hw_seg_end`。
4. **队列执行**：`d3d12_vp_rga3_run` 经 `d3d12_video_res_va32` 取各面的真实 32 位地址并拼入偏移，再调 `vcore_rga3_route` 与 `rga3_build` 生成 48 条寄存器写表，交 `D3D12_VIDEO_ROLE_HW_RGA3` 提交并接力栅栏。取址失败、最终判定不过或建表不过写一次原因后回 `S_FALSE` 执行后备；`group_submit` 或接力非设备丢失失败时原子置位 `proc->rga3_disabled` 并写一次 `rga3 context` 日志后回 `S_FALSE`，设备丢失原码返回停止整批。

## 查找表

一层的层参数块的 `lut_params` 非 0 时，取样得到的三个通道先走查找表的复合级（输入映射、CSC、一维表、三维表、输出映射），再进解码半；解码半按 `ColorSpace3DLUTOutput` 构造，类型核对用的格式取 `Format3DLUT`（该空间是 YCbCr 时取 AYUV），不取输入流的格式。复合级关闭时（`lut_params` 为 0）代码路径与没有查找表时相同。复合级的判定、参数块、三张表资源的暂存与能力回答归[视频处理查找表](../lut/README.md)（`VID-D12V-LUT`）。本模块只提供层着色器中的这一段与层参数块的这个槽，`_0106` 入口的每路 `LUTMode` 由该模块核对。

## 自定义去隔行

除计算着色器的按场 `BOB` 去隔行外，当适配器的 `IEP2` 硬件引擎节点可用且未关闭硬件加速开关（`d3d12_vp_hw_available(facts, D3D12_VIDEO_UNIT_IEP2)` 为真）时，视频处理器向运行时开放硬件自定义去隔行（`CUSTOM`）的能力查询与处理器建立支持。

### 能力回答

- **`PROCESS_SUPPORT`（第 5 类）与 `PROCESS_SUPPORT1`（第 52 类）**：两处共用 `process_support_answer` 回答 `DeinterlaceSupport`。当且仅当同时满足 `IEP2` 可用、输入格式为 `NV12` 且样本尺寸不超过 1920×1088 时，`DeinterlaceSupport` 置为 `BOB | CUSTOM`（`0x80000001`）；不满足任一条件或 `IEP2` 不可用时仍只报 `BOB`（`0x1`）。对于 `PROCESS_SUPPORT1` 中输入颜色空间为 `CUSTOM` 的查找表复合流，判定使用的是替换后的输入格式与输出空间，因此不触发 `CUSTOM` 去隔行。
- **`PROCESS_REFERENCE_INFO`（第 7 类）**：以按位与检测入参 `DeinterlaceMode` 是否包含 `CUSTOM` 位（调用方可能按整组去隔行标志查询）。含 `CUSTOM` 位且 `IEP2` 可用时回答 `PastFrames = 1`、`FutureFrames = 1`；否则回答 `0` 与 `0`，其中在入参带 `CUSTOM` 位但 `IEP2` 不可用时记录一行去重原因日志。

### 建处理器与流规则

- **纯规则校验**：`d3d12_video_vp_check_stream_deint` 接收调用方允许的去隔行掩码（收敛至 `BOB | CUSTOM` 的子集）。掩码允许 `CUSTOM` 时放行 `NONE`、`BOB`、`CUSTOM` 与 `BOB | CUSTOM`，并仅在流标志未包含 `CUSTOM` 时拒绝非零参考帧数，带 `CUSTOM` 位时允许按运行时声明的 `NumPastFrames` 与 `NumFutureFrames` 建立处理器；其余去隔行位及不带 `CUSTOM` 的非零参考帧仍按原短词拒绝。既有入口 `d3d12_video_vp_check_stream` 保持签名不变，内部以只允许 `BOB` 调用新函数。
- **帧核对规则**：`d3d12_video_vp_frame_stream_view` 记录对应输入流在建处理器时的 `desc_deinterlace` 位；`d3d12_video_vp_check_frame` 在 `desc_deinterlace` 不含 `CUSTOM` 位时继续拒绝非零 `past_frames` 或 `future_frames`，含 `CUSTOM` 位时放行参考帧数。
- **处理器建立**：`d3d12_video_vp_create` 与 `_0106` 建立入口逐路核查输入流；仅当 `IEP2` 可用、流格式为 `NV12` 且源尺寸上限 `SourceSizeRange.MaxWidth <= 1920`、`SourceSizeRange.MaxHeight <= 1088` 时该路允许 `BOB | CUSTOM`，否则仅允许 `BOB`。不合时按标准拒绝路径写一次原因（对象、流号、字段与取值）并返回 `E_INVALIDARG`。

### IEP2 会话与内部资源

- **每流会话与按需建立**：`struct d3d12_video_processor` 按流下标维护指针数组 `iep2_sessions`（建处理器时全为空，未启用 `CUSTOM` 的流不占内部显存）。`d3d12_vp_iep2_session_get` 在首次需要或输入尺寸变更时为对应流建立会话：先核对尺寸范围，若已有会话且宽高相符直接复用，否则先同步销毁旧会话再重建，使同一时间至多持有一套尺寸的内部显存；任意一步失败释放已建资源、写一次含处理器指针、流号、尺寸与 `HRESULT` 的原因行并返回空。
- **5 份内部资源（纹理与缓冲拆路）**：每套会话固定持有 2 张与源图同规格的 `NV12` 内部输出纹理以及 MD、MV、ROI 三块内部状态缓冲。内部纹理通过 `d3d12_video_res_create_internal` 经提交纹理路径建立（`L0` 不可映射、`D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES` 堆 + `d3d12_resource_create`，避免只含 `BUFFERS` 标志的堆被纹理安置规则拒绝）；三块内部缓冲通过 `d3d12_video_res_create_internal_buffer` 经 `d3d12_heap_create_runtime`（`L0`、`WRITE_COMBINE`、`D3D12DDI_HEAP_FLAG_BUFFERS`）建立并整块映射写零后解除映射，再在其上建 D3D12 缓冲资源，使纹理与缓冲都走既有的 `d3d12_video_res_va32` 32 位映射路径。
- **拆处理器等待与队列先拆防护**：`d3d12_video_vp_destroy` 经视频子表的 `iep2_proc_destroy`（子表或这一项为空时不调）逐路销毁已建立的 IEP2 会话。若会话仍绑定了视频处理队列组且最近 `HW_IEP2` 作业围栏值非 0，销毁前先按无超时限制调 `group_cpu_wait` 等到该围栏完成再释放 5 个内部资源；若队列先于处理器销毁，队列销毁钩子 `d3d12_vp_hw_queue_gone` 会触发会话注册的回调将匹配的队列组指针与围栏值置空（销毁会话时在会话锁外先行注销回调，避免回调锁序冲突与悬空指针解引用）。

### 录制与执行（IEP2 硬件段与 bob 后备）

- **每帧流描述与参考帧核对**：`vp_frame_view_fill` 将建处理器时保存的 `DeinterlaceMode` 填入 `d3d12_video_vp_frame_stream_view` 的 `desc_deinterlace` 字段，使启用了 `CUSTOM` 的流在每帧核对中放行非零参考帧数。
- **内部 bob 入口（`d3d12_video_vp_record_bob`）**：在既有派发辅助函数外包一层，按同尺寸 `NV12` 到 `NV12`、整帧、无色彩变更与给定场序（`0` 顶场、`1` 底场）构造单层与输出参数块，从命令池临时缓冲分配中间缓冲与参数块，依次经计算着色器录制参数上传、背景、单层 `bob` 采样、亮度输出与色度输出，不修改底层派发辅助函数或计算着色器。
- **录制期去隔行计划与硬件段**：`vp_process_frame_core` 在取齐平面信息之后、整帧硬件分流判定之前，逐路检查输入流；对 `DeinterlaceMode` 含 `CUSTOM` 的流构造公共层 `VcoreCDeintRequest` 调 `vcore_c_vp_deint_plan`。当计划选用 `IEP2` 且当前帧具备有效的过去帧（下标 `NumPastFrames - 1`）与将来帧（下标 `0`）资源句柄及偶数宽高时，先经视频子表的 `iep2_session_get` 取得该流的会话（会话资源经 `iep2_session_get_resources`、开段经 `iep2_seg_begin`，录制只按这三项在不在判定，不按编译宏），将流号、尺寸、三帧资源句柄与子资源下标、场序、`OutputIndex` 与流标志写入 `d3d12_vp_iep2_rec` 并调 `d3d12_vp_hw_seg_begin` 切出后备命令缓冲；调用 `d3d12_video_vp_record_bob` 将当前帧按 `use_dst` 对应场写入会话输出纹理，再调 `d3d12_vp_hw_seg_end` 结束段并通过 `d3d12_cmd_list_recording_target` 刷新主线命令缓冲指针。此后该路在局部工作副本中将输入纹理与平面信息切换为该会话输出纹理并标为逐行，供后续整帧 RGA3 分流或 PanVK 合成读取；在未启用 `CUSTOM`、缺参考帧、会话或参考句柄无效以及设备后端表的视频子表缺 `iep2_session_get`、`iep2_session_get_resources`、`iep2_seg_begin` 三项中任一项（不带 PanVK 设备库的档与单测的纯前端后端）时，仅在局部工作副本补全 `BOB` 位并清零参考帧数，按起点计算 `bob` 录制。未走成 `IEP2` 的每一路按原因写一行 `d3d12: video-hw iep2 proc=%p stream=%u reason=%s field=%s value=%u, fallback=bob`（原因取 `refs-missing`、`hw-unavailable`、`format`、`size`、`base-state`、`invalid-refs` 与 `session`，尺寸原因写作 `field=size value=%ux%u`）；同一处理器同一原因只写第一次。逐行帧不需要去隔行，计划不给出退回原因，不写这一行。
- **队列执行与结果反馈（`d3d12_vp_iep2_run`）**：`d3d12_vp_hw_table` 只在带 PanVK 设备库的档为 `D3D12_VP_HW_IEP2` 登记执行入口（保持纯前端测试可零未定义符号链接）。一次运行的编排在 vcore 的 `vcore_iep2_runner`（与 D3D11/D3D9 共用），本文件做会话资源、三帧与内部取址、组提交与接力、`0xE0C` 取数四个回调。执行器运行一段 `IEP2` 记录时：首先经 `group_info` 确认队列组内含 `HW_IEP2` 上下文；若流标志带 `FRAME_DISCONTINUITY` 则调用 `vcore_iep2_runner_init` 重置会话（清除运动矢量历史、作业序号、复用状态与上一作业的两个序号）；经 `d3d12_video_res_va32` 解析三帧 `NV12` 的 32 位首帧或子资源平面地址（源行距变化时按新行距重置会话），核对结论连同地址交给编排。编排先做复用判定：若为 `REUSE`（同一会话紧接着的第二场且三帧亮度地址与场序未变），不提交新作业并累加复用计数后返回 `S_OK`；否则采纳三帧核对结论，当存在上一已提交作业时先按它的用户序号非阻塞读 Escape `0xE0C`（`pan_wddm_kmod_video_iep_result`）并交给会话的反馈，再取会话两帧输出纹理与三块内部缓冲的 32 位地址、建 60 条写表、按队列分配用户序号（`d3d12_vp_hw_next_iep2_user_seq`，同一队列组的处理器共用一个 `HW_IEP2` 上下文，两路流或两个处理器不重号，会话重置后也不回到 1），填充 `RKG_VID_SUB_ENC_PRIV` 提交至 `HW_IEP2` 上下文；提交成功即记下作业围栏，再经 `d3d12_video_exec_join` 接力回伴随队列，最后累加运行计数。除设备丢失原样返回外，缺少 `HW_IEP2` 上下文、任一资源取址或布局不合、写表建表失败以及非设备丢失的提交/接力失败只作废复用状态（防止后续场误复用；真运动矢量表与作业序号保留，接力失败时作业围栏已记），按处理器去重写出原因并返回 `S_FALSE` 由批执行器提交录好的 `bob` 后备；日志行原文不变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 内部着色器仅经缓冲设备地址读写，非线性的面经暂存 | 现有内部着色器只有推常量与缓冲指针；输出通常仅带渲染目标标志，可能被选成 AFBC；视频格式一律线性 | 把平面包成 PanVK 图像并给着色器开描述符 | 内部着色器的机制；纹理的用途位换算；视频格式的布局 |
| 每帧先合成到 RGBA16F 中间缓冲，再输出一趟 | 多路叠加、平面 alpha、YUV 之间的矩阵与范围换算都在全范围 RGB 上做，层着色器与输出格式无关 | 每层直接写目标并在目标上读改写混合 | 与 D3D11 视频处理器的 NV12 输出同一条路 |
| 源矩形按输入面的坐标（旋转之前）解释，目标矩形按输出面的坐标 | D3D12 的字段说明写源矩形相对输入面；两个已知调用方都把源矩形原样交给 D3D12，不旋转 | 把源矩形当作旋转后的坐标 | 运行时接口的字段说明；两个调用方的用法 |
| 建参核对与 `PROCESS_SUPPORT` 的回答调同一个函数 | 回答与核对两份写法会漂移 | 各写一份判定 | 能力回答与建参的字段是同一组 |
| 每帧参数放临时缓冲，处理器只存描述，`PROCESSOR_SIZE` 返回 0 | 参数随分配器复位回收，处理器不需要按路数分配 | 处理器持有常量块 | 命令分配器的临时缓冲 |
| 三份着色器按参数块在运行期分支，不做多份变体 | 内部着色器表一项一份码流，变体数会乘出数十份；同一趟内分支一致 | 每种格式、每种模式各一份程序 | 着色器表的组织形式 |
| 暂存仅复制源矩形或目标矩形覆盖的一块 | 1080p 的 BGRA 整面约 8 MB，多路时带宽与空间都要省 | 复制整面 | 暂存与中间缓冲的带宽代价 |
| 背景一趟整块写中间缓冲 | 计算路径不经过渲染目标，按 D3D11 的"在输出目标矩形上画背景" | 经渲染目标清脏区 | D3D11 视频处理器的背景绘制 |
| 原色矩阵的表照 vl 的 `vl_csc_get_primaries_matrix` 抄在 C++ 文件里 | D3D12 前端不链接 gallium，系数是同一份 | 链接 gallium 的 vl 库 | vl 的原色矩阵表 |
| 着色器按地址读平面，双线性取样自己做 | 内部着色器只经缓冲设备地址访问，平面是线性块或经暂存拷成线性块 | 把平面包成采样器图像，用固定的线性过滤取样 | 内部着色器的访问方式；参考的合成器按采样器取样 |
| 层在 RGBA16F 中间缓冲上读改写，系数取像素 alpha 与平面 alpha 的乘积 | 各层的混合都在全范围 RGB 上做，层着色器与输出格式无关 | 在目标上读改写，按源 alpha 插值后写回 | 参考的合成器做法；D3D11 视频处理器的混合系数 |
| 颜色矩阵与传输特性曲线在层着色器里施加，选取来自 `BuildColorPipeline`，曲线照参考的 `cs_trc_to_linear`、`cs_trc_from_linear` | 同一份层程序覆盖九种输入与各种输出，换算系数在换算一侧定 | 在 C 侧按像素换算，或按曲线与矩阵各做一份变体 | 参考的曲线式子；纯逻辑头的换算链 |
