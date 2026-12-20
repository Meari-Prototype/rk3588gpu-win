# AV1 的接口

本文件写 AV1 解码寄存器库的缓冲布局：内部参考表面（4×4 分块）、后处理器输出、解码器级块、每作业块与码流长度，各块的大小与偏移，以及尺寸与位置的原因码；另写表面表与五个跨帧取值的算式，序列与帧头参数段写的寄存器、帧头开关与超分辨率的算式，tile 信息块、tile 的寄存器字段与码流起点，分段与环路滤波的每段参数、段图读地址与滤波调整，CDEF、环路恢复与五类行缓冲的地址，七个参考的地址、编码宽高与缩放、符号位、参考帧数与 skip 模式的两个参考，三组运动矢量投影的参考、开关、偏移与双向距离，七个参考的全局运动参数、shear 的四个参数与运动方式，以及高斯序列、随机数、亮度与色度颗粒块、自回归滤波、scaling LUT、颗粒缓冲的打包与颗粒寄存器，以及后处理器输出的格式、尺寸、行距、亮度与色度地址。设计理由见 [design.md](design.md)。

## 1. 缓冲布局

`vcodec_av1_layout(Width, Height, BitDepth, TileCols, OutputFormat, OutputStride, OutputHeightAligned, StreamLength, &Layout, &Err)` 算内部参考表面、后处理器输出、解码器级块、每作业块的字节数与码流长度，调用方按这些数分配。

| 参数 | 含义 |
|---|---|
| `Width`、`Height` | 图像的像素尺寸。宽 64～7680、高 64～4320，不要求是 16 的倍数 |
| `BitDepth` | 8 或 10。原生参考表面是 4×4 分块格式（8 位 `NV12_4L4`、10 位 `NV15_4L4`） |
| `TileCols` | 解码器配置的最大 tile 列数，1～64。行缓冲按它放大，每帧实际的 tile 列数不超过它 |
| `OutputFormat` | 后处理器输出的格式：`VCODEC_AV1_PP_FORMAT_NV12`（3）或 `VCODEC_AV1_PP_FORMAT_P010`（1） |
| `OutputStride` | 后处理器输出的行距（字节），由调用方给 |
| `OutputHeightAligned` | 后处理器输出按 8 行对齐后的高度，由调用方给 |
| `StreamLength` | 这一帧 tile 数据的字节数 |

尺寸界：宽、高各不小于 64，宽不超过 7680、高不超过 4320。依据是手册：5.4.6 节的特性表给 VDPU981 的支持尺寸是 64x64～7680x4320、步长 16 像素，5.1.1 节也写 AV1 Main8/10 最大 7680x4320（表里的 4K 60fps 指 3840x2160 的帧率档）[参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:55-57]。下限 64 两边一致（主线 `ROCKCHIP_VPU981_MIN_SIZE` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:21]）；上限 4096x2304 只在主线出现，那是 hantro 的通用 4K 尺寸常量 `FMT_4K_WIDTH`、`FMT_4K_HEIGHT`，同时也是 V4L2 队列登记的上限，不是芯片上限 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_hw.h:35-36]，因此本库按手册写实际值。步长 16 是尺寸颗粒：内部参考表面按 16 对齐宽高，宽度本身不要求是 16 的倍数（码流有 193x564 一类）。位深只收 8 与 10 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_drv.c:276]。

拒绝的原因码与出参：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `SIZE_MIN` | 宽或高小于 64 | `width` 或 `height` |
| 2 | `SIZE_MAX` | 宽超过 7680 或高超过 4320 | `width` 或 `height` |
| 3 | `BIT_DEPTH` | 位深不是 8 或 10 | `bit_depth` |
| 4 | `TILE_COLS` | tile 列数不是 1～64 | `tile_cols` |
| 5 | `PP_FORMAT` | 输出格式不是 NV12 或 P010 | `pp_format` |
| 6 | `STRIDE` | 行距不是 16 的倍数 | `stride` |
| 7 | `STRIDE_SMALL` | 行距小于亮度一行的字节宽 | `stride` |
| 8 | `HEIGHT_ALIGN` | 对齐高度不是 8 的倍数 | `aligned_height` |
| 9 | `HEIGHT_SMALL` | 对齐高度小于 `align(高, 8)` | `aligned_height` |

`Err.Value` 是该字段的取值。判定的先后：宽的下限与上限、高的下限与上限、位深、tile 列数、输出格式、行距的两判、对齐高度的两判。返回原因码时出参结构全部清 0。

`Layout` 与 `Err` 都可以省（NULL）；省 `Layout` 时只做参数核对。

布局的两部分另有单独的函数，入口按每帧的输入调用它们：

- `vcodec_av1_pp_layout(Width, Height, OutputFormat, OutputStride, OutputHeightAligned, &PpOut, &Err)`：只算 1.2 节的后处理器输出，核对输出格式、行距与对齐高度（原因码 5～9，判定的先后同上）。`vcodec_av1_layout` 的后处理器部分就是调用它。
- `vcodec_av1_stream_size(StreamLength)`：1.5 节的 `align(StreamLength, 16)`。

### 1.1 内部参考表面

原生输出只有 4×4 分块格式，不压缩；参考帧就是原生输出 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:327-353]。亮度在偏移 0，色度紧接亮度，mv 区在亮度与色度之后：

| 字段 | 算法 | 用途 |
|---|---|---|
| `LumaSize` | `align(align(Width, 16) × BitDepth, 128) / 8 × align(Height, 16)` | 亮度平面 |
| `ChromaOffset` | `LumaSize` | 色度起点 |
| `ChromaSize` | `LumaSize / 2` | 色度平面，4:2:0 |
| `MvOffset` | `align(LumaSize + ChromaSize, 64)` | mv 区起点 |
| `MvSize` | `align((⌈Width/64⌉ + 1) × (⌈Height/64⌉ + 1) × 384, 16) × 2 + 512` | mv 区 |
| `Size` | `align(MvOffset + MvSize, 4096)` | 整块，按 4 KiB 对齐 |

- 宽高先按 16 对齐。主线的亮度是解码格式的宽 × 高 × 位深 / 8，解码格式的宽高经 V4L2 按尺寸步长 16 对齐 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:217-227][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:75-122][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_v4l2.c:362-363]；MPP 一行按 `align(宽 × 位深, 128) / 8` 字节、行数按 `align(高, 16)` 算 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1814-1819]。本库取两式中较大的一式：8 位时两式相同，10 位时 MPP 的一式更大（352 宽：448 对 440 字节一行）。
- 色度紧接亮度、mv 区的起点同主线 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2186-2208]。亮度总是 256 字节的倍数，色度与 mv 区的起点因此都对齐。
- 不按原始宽高算：66×66 按原始宽高是 4356 字节，色度起点只按 4 字节对齐，亮度区也比两份参考实现小，硬件按对齐后的尺寸写分块行时会写进色度区。按对齐后的宽高算，66×66 是 80 × 80 = 6400 字节，1920×1080 是 1920 × 1088 = 2,088,960 字节。
- mv 区取 MPP 的较大算式：每个方向的超块数多算一个，每个超块 384 字节（24 × 128 / 8），两个方向各一份并按 16 字节对齐 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1814-1820]；512 字节的余量与主线的算式相同。
- 两种位深的色度都是亮度的一半。
- 限制：整块按 4 KiB 对齐是本库的约定，硬件只要求各平面与 mv 区落在各自的地址上。调用方为每个参考表面分配一块 `Size` 字节的显存。

### 1.2 后处理器输出

线性 NV12 与 P010 只由后处理器输出；解码器的参考表面保持 4×4 分块格式 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2281-2336]。

| 字段 | 算法 |
|---|---|
| `Format` | 调用方给的格式；P010 写 1、NV12 写 3 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2310-2323] |
| `ByteWidth` | NV12 为 `Width`，P010 为 `Width × 2` |
| `Stride` | 调用方给的 `OutputStride`，须是 16 的倍数且不小于 `ByteWidth` |
| `HeightAligned` | 调用方给的 `OutputHeightAligned`，须是 8 的倍数且不小于 `align(Height, 8)` |
| `YSize` | `Stride × HeightAligned` |
| `ChromaOffset` | `YSize`，即行距 × 对齐高度 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2292-2294] |
| `ChromaSize` | `Stride × (HeightAligned / 2)` |
| `Size` | `YSize + ChromaSize` |

- 行距与色度行距用同一个值，后处理器的亮度与色度行距寄存器都写它 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2306-2309]。
- 限制：后处理器输出的是 8 位 NV12 或 10 位 P010 的可见区；行距与对齐高度由调用方按自己的表面布局给，本层核对而不计算。对齐高度要求 8 的倍数，与 [HEVC 的接口](../hevc/reference.md)第 1.1 节的输出行对齐同档。
- 限制：P010 一个样本两个字节，色度按 U、V 交替；NV12 一个样本一个字节。

`vcodec_av1_pp_params(Pp, PpLayout, OutputAddr, Set, Out, Err)` 把后处理器的寄存器拼进 `Set`，只按位或：

| 寄存器 | 位 | 字段 | 取值 |
|---|---|---|---|
| 260 | 全部 | 总开关、上下变换、裁剪、混合、抖动、P010 格式位 | 0 |
| 320 | 0 | 输出开关 | 1 |
| 322 | 18～22 | 输出格式 | P010 写 1、NV12 写 3 |
| 322 | 27～31 | 输入格式 | 0（4×4 分块的参考表面） |
| 329 | 0～15 | 色度行距 | `Stride` |
| 329 | 16～31 | 亮度行距 | `Stride` |
| 331 | 0～15 | 输入高 | `(Height + 1) / 2` |
| 331 | 16～31 | 输入宽 | `(Width + 1) / 2` |
| 332 | 0～15 | 输出高 | 输入高 × 2 |
| 332 | 16～31 | 输出宽 | 输入宽 × 2 |
| 394 | 0～15 | 后处理器 1 的纵向、横向重复次数 | 0 |
| 394 | 16～31 | 后处理器 0 的纵向、横向重复次数 | 1 |

- 10 位输出与 MPP 不同：MPP 的 HAL 在 10 位帧写输出格式 0（按码流的位深输出，RK3588 上是紧凑 10 位），行距是 MPP 自己按 16 字节对齐的紧凑 10 位行距 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2208-2222][参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:385-389]；本库按调用方给的 P010 写 1、行距是 P010 表面的行距。D3D 的 10 位解码输出格式是 P010，没有紧凑 10 位的格式。8 位帧两边都写 3（NV12）。
- 输出格式取 1 是 P010、3 是 NV12，输入格式对 4×4 分块写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2297-2323]；寄存器 260 的 P010 位：主线不写这一位（复位值为 0），本库按写表规则写 0，取值与主线相同，格式只由寄存器 322 的字段选 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2325-2332]。寄存器 320 的场序、输出方式、块大小与 RGB 输出不写，保持 0。
- 输入宽高写图像宽高的一半并向上取整，输出宽高写输入的两倍（奇数的宽或高向上取偶），后处理器 0 的两个重复次数写 1。主线写 V4L2 输出格式的宽高与它的一半 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2283-2305]，这个宽高按 16 取整（`step_width`、`step_height` 为 `MB_DIM`）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:355-366]，一半总能整除；MPP 写 DXVA 的宽高与 `/ 2`，奇数时向下取整 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1855-1856][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2156-2159]。后处理器只输出输入宽高两倍的像素：开发板上 Argon `test1115`（142×67，10 位）按向下取整写 71×33、142×66 时，输出与参照解码器相比只有第 66 行亮度与第 33 行色度不同，那两行仍是提交前的填充值，其余逐字节相同。多出的一列或一行落在行距与对齐高度之内：行距是 16 字节的倍数且不小于一行的字节宽，对齐高度是 8 的倍数且不小于 `align8(Height)`（13.2 节）。寄存器 331 的高半是宽、低半是高，寄存器 394 自低向高依次是后处理器 1 的纵向、横向与后处理器 0 的纵向、横向 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:803-823]。
- 行距的单位是字节；寄存器 329 的高半是亮度、低半是色度 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:797-801]。
- 尺寸取 DXVA 的 `width` 与 `height`；超分时 `width` 是放大后的宽 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:63-69]。后处理器按这个宽写出，入口因此每帧按 `width`（不是编码宽）调用 `vcodec_av1_pp_layout` 核对行距（13.2 节）。
- 亮度地址是 `OutputAddr`，色度地址是 `OutputAddr + ChromaOffset`，即行距 × 对齐高度。入口把两个地址写进地址寄存器 326、328 的低半并标地址标志，高半 325、327 由内核写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2334-2335][参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:944-947]。
- 主线的色度起点是行距 × 输出高 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2292-2294]；本库按对齐高度算，因为表面按对齐高度分配，可见高度以下的行也在表面内。
- 原因码：0 `OK`；1 `POINTER`，`Pp`、`PpLayout` 或 `Set` 为空，`Err.Field` 为 `pp`、`pp_layout` 或 `set`；2 `ADDR`，输出地址为 0，`Field` 为 `output_addr`；3 `FORMAT`，布局的格式不是 NV12 或 P010，`Field` 为 `pp_format`，`Value` 是格式值。`Err.Value` 除 `FORMAT` 外为 0；`vcodec_av1_pp_reason_name(Code)` 给短名，未知码返回 `"?"`。返回原因码时 `Set` 不动、`Out` 清 0。
- 出参 `VCODEC_AV1_PP`：`LumaAddr` 与 `ChromaAddr`，都是 64 位 GPU 地址。

### 1.3 解码器级块

解码器级块由解码器分配一次，装五类行缓冲（每个配置的 tile 列一份）、全局运动、tile 信息、颗粒、MC 同步与全 0 段图区。各段按 4 KiB 对齐，偏移由本库自定。

行缓冲的高、超块行数与条带数按高算，取 `height = align(Height, 64)`、`height_in_sb = height / 64`、`stripe_num = (height + 8 + 63) / 64`；每段的大小再按 tile 列数放大 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:267-318]：

| 段 | 大小（字节） | 放大 | 依据 |
|---|---|---|---|
| `DbData` | `align(height × 12 × BitDepth / 8, 128)` | × `TileCols` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:280] |
| `DbCtrl` | `align(height × 2 × 16 / 4, 128)` | × `TileCols` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:288] |
| `Cdef` | `align(height_in_sb × 44 × BitDepth × 16 / 8, 128)` | × `TileCols` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:296] |
| `Sr` | `align(height_in_sb × (3040 + 1280), 128)` | × `TileCols` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:304] |
| `Lr` | `align(stripe_num × 1536 × BitDepth / 8, 128)` | × `TileCols` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:312] |
| `GlobalModel` | 2048 | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:16] |
| `TileInfo` | 2048（128 × 16） | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:18] |
| `FilmGrain` | 14,336（13,056 按 2048 取整） | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:398-407] |
| `McSync` | 4096（32 × 128 按 4096 取整） | — | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:24][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2154-2155] |
| `SegMapZero` | `Ref.MvSize`（同一布局的内部参考表面 mv 区大小，1.1 节） | — | 本库自定，见下 |

- 各段按上表的次序排进一块，起点按 4 KiB 对齐，`Size` 是最后一段之后按 4 KiB 取整的总长。
- 五类行缓冲按配置的最大 tile 列数分配；主线按当前帧的 tile 列数分配，本库按最大值一次分配，省去每帧重分配。
- 全局运动缓冲是 7 个参考 × 32 字节（6 个整型参数与 4 个 16 位参数），按 2048 取整；tile 信息 128 项 × 16 字节；颗粒缓冲是 3 × 256 字节的 scaling LUT 加 64 × 64 与两组 32 × 32 的 16 位块，按 2048 取整 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:13-22]。
- 128 项这个上限与两份参考实现一致：主线 `AV1_MAX_TILES 128`、块 `AV1_MAX_TILES * 16` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:17-18]；MPP 的 `AV1_MAX_TILES 128`、`MaxTiles 128` 与块 `AV1_MAX_TILES * 16` [参考: ext-src/rockchip-mpp/mpp/common/av1d_common.h:12][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:42、:45]。手册没有 VDPU981 的寄存器与上限章节（见 9.2 节末），这个数按主线与 MPP 的现状保留，未见芯片手册依据；列、行各 64 来自 AV1 规范的上限，DXVA 的 `widths[64]`、`heights[64]` 同宽。
- MC 同步的两块地址寄存器指向同一块 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2154-2155]。
- 全 0 段图区：primary ref 的 MI 网格与本帧不同时，上一帧的段号按规范全部取 0 [参考: ext-src/av1-spec/av1-spec.pdf:第 160 页]，入口让段图读地址（寄存器 81）指向这一区（7.2 节）。大小取 mv 区的大小，因为硬件按 mv 区的布局读段图。入口在指向它的那一帧把它清 0，硬件只读不写；调用方按 `Dec.Size` 分配即可，不需要自己清 0。`VCODEC_AV1_DEC_BLOCK` 的 `SegMapZero` 成员放在 `Size` 之后（结构末尾），块内的位置在 `McSync` 之后。
- 以 64×64、8 位、tile 列 1 为例：`DbData` 0/768、`DbCtrl` 4096/512、`Cdef` 8192/768、`Sr` 12288/4352、`Lr` 20480/3072、`GlobalModel` 24576/2048、`TileInfo` 28672/2048、`FilmGrain` 32768/14336、`McSync` 49152/4096、`SegMapZero` 53248/3584，整块 57,344 字节。

### 1.4 每作业块

每作业块装 CDF 输入表与输出表，各 12,288 字节：主表 12,256 字节，按 2048 取整 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:409-429]。

| 段 | 偏移 | 大小（字节） |
|---|---|---|
| `CdfIn` | 0 | 12,288 |
| `CdfOut` | 12,288 | 12,288 |
| 合计 | — | 24,576 |

### 1.5 码流长度与补零

`StreamSize = align(StreamLength, 16)`，`StreamLength` 原样带回。长度的取整与起点的对齐是两件独立的事：

- 长度：主线把缓冲容量写 `strm_buffer_len`、实际载荷长度写 `stream_len`，两个寄存器分开写，可以不等 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2171-2180]。`start_bit` 以 16 字节为单位给出起始位（见下一条），硬件按 16 字节的单位取码流，载荷最后一个字节所在的单位未必随载荷结束；缓冲按载荷长度向上取整到 16 字节，`StreamLength` 之后到 `StreamSize` 的字节清 0，这个末尾单位才完整且全 0，硬件读它不会越出缓冲。本库把 `StreamSize` 写 `strm_buffer_len`、`StreamLength` 写 `stream_len`；MPP 把两者都按 128 字节取整 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2120-2123]，本库只要求 16 字节。
- 起点：首 tile 偏移按 16 字节向下取整（`偏移 & ~0xf`）后写进码流地址，`start_bit = (偏移 & 15) × 8` 由偏移的低 4 位定，给出该 16 字节单位内的起始位 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2175-2182]。起点因此比载荷起点早 0～15 个字节，硬件会读到载荷之前的这段字节；调用方须保证码流缓冲的起点不晚于该对齐地址。本层只给长度，不给地址。

## 2. 原因码与出参

布局函数返回 `VCODEC_AV1_LAYOUT_OK`（0）或第 1 节表里的原因码；`vcodec_av1_layout_reason_name(Code)` 给出短名（`SIZE_MIN`、`STRIDE_SMALL` 等），未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与 H.264、VP9、HEVC 的布局共用：`Code` 与返回值相同，`Field` 是字段名（静态字符串），`Value` 是该字段的取值。调用方据此写自己日志里的拒绝原因。

## 3. 各块与地址寄存器

写表里各块的 GPU 地址取块的起点加块内偏移，高半由内核在启动序列写 0，库只写低半 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:454-475]。

| 块 | 地址寄存器的低半 |
|---|---|
| 内部参考表面：当前帧亮度、色度、mv | 65、99、133 |
| 内部参考表面：参考 i（0～6）的亮度、色度、mv | 67 + 2i、101 + 2i、135 + 2i |
| 段图读（primary ref 的 mv 区，或 `SegMapZero`） | 81 |
| `GlobalModel` | 83 |
| `Cdef` | 85 |
| `Sr` | 89 |
| `Lr` | 91 |
| `FilmGrain` | 95 |
| `TileInfo` | 167 |
| 码流 | 169 |
| `Job.CdfOut` | 171 |
| `Job.CdfIn` | 173 |
| `McSync` | 175、177（同一块） |
| `DbData` | 179 |
| `DbCtrl` | 183 |
| 后处理器输出的亮度、色度 | 326、328 |

- 左列的五类缓冲地址（87、93、97、115、117）主线不用，本库也不写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:454-475]。
- 参考表面的三组地址与 tile 输出的三组地址是两套寄存器；左列的缓冲不分配。
- 限制：各块的高半寄存器在写表里不出现；库不写 `swreg0`、`swreg1` 与 cache、afbc 段。

## 4. 表面表与跨帧推导

标准 DXVA 的 `DXVA_PicParams_AV1` 给本帧的图像参数、8 个 DPB 槽到纹理号的映射与 7 个参考的槽号，不给参考帧解码时的 order hint、`OrderHints[8]`、`frame_type` 与 mi 尺寸，也不给 `ref_frame_sign_bias`、`skip_mode_frame[2]`、`coded_lossless`、`last_active_seg`、`preskip_segid` [参考: ext-src/rockchip-mpp/mpp/common/av1d_syntax.h:178-231]。前一组由调用方按纹理号跨帧保存，后一组由 `vcodec_av1_state_derive` 按规范推导。跨帧状态只在调用方给的表面表与 CDF 副本里，库不分配、不写日志、没有全局可写状态。

### 4.1 表面表与表面提交

表面表是 `VCODEC_AV1_SURFACE_TABLE`，即 128 项 `VCODEC_AV1_SURFACE`，下标是纹理号：`CurrPicTextureIndex` 与 `RefFrameMapTextureIndex[槽]` 的取值 0～127，`0xFF` 无效 [SDK: um\dxva.h:1573][SDK: um\dxva.h:1641]。调用方给这段内存并维护各表面的地址与 CDF 副本；库只按纹理号读写其中一项。

| 字段 | 含义 | 依据 |
|---|---|---|
| `LumaAddr`、`ChromaAddr`、`MvAddr` | 内部参考表面（4×4 分块）的亮度、色度、mv 区 GPU 地址 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:832-839] |
| `Width`、`Height`、`BitDepth` | 最近一次解码的编码宽、高与位深。宽取 DXVA 的 `width`，超分辨率时换成水平下采样后的宽（5.4 节）；高取 `height`；位深取 `bitdepth` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:165-166][SDK: um\dxva.h:1567-1576] |
| `FrameType` | 最近一次解码的 `frame_type`，0～3 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:170][SDK: um\dxva.h:1624] |
| `OrderHint` | 该帧自己的 order hint，下一帧作为 `RefOrderHint[槽]` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:171][SDK: um\dxva.h:1637] |
| `OrderHints[8]` | 该帧解码时按参考帧类型 0～7 的 order hint，`[0]` 恒 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:174-175] |
| `MiCols`、`MiRows` | MI 网格尺寸，见 4.2 节 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:167-168] |
| `Valid` | 最近一次解码已提交且尺寸相同；`vcodec_av1_surface_commit` 置 1，调用方为该表面重新分配（尺寸变化）时清 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:176] |
| `Cdf` | 12,544 字节 CDF 副本的 CPU 指针，可为 NULL；副本的排法见 [design.md](design.md) 的“每参考帧的 CDF”一节 | [参考: ext-src/rockchip-mpp/mpp/common/av1d_syntax.h:232] |

`vcodec_av1_surface_commit(Pp, Surfaces, Frame, LumaAddr, ChromaAddr, MvAddr, Cdf)` 只在提交成功后调，写 `Surfaces[CurrPicTextureIndex]` 的上述字段；`OrderHints[8]` 取自 `vcodec_av1_state_derive` 的结果。纹理号无效（`0xFF` 或 ≥ 128）或 `Pp`、`Surfaces`、`Frame` 任一为空时什么也不做。失败路径不调，表面表保持上一帧的值。

### 4.2 相对距离与 mi 尺寸

`vcodec_av1_relative_dist(A, B, OrderHintBits)` 是规范 5.9.3 的 `get_relative_dist`：

```
若 OrderHintBits == 0：返回 0
m = 1 << (OrderHintBits - 1)
diff = (A - B) mod 2^32
返回 (diff & (m - 1)) - (diff & m)   作为有符号数
```

`OrderHintBits` 取 `DXVA_PicParams_AV1.order_hint_bits`：0 表示不启用 order hint，1～8 是位数；超出 8 的取值按 8 处理，避免位移越界 [SDK: um\dxva.h:1638][参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:136-147][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:724-740]。回绕由 `diff & m` 自动处理，结果落在 −m～m−1。8 位（m = 128）时 `get_relative_dist(10, 5) = 5`、`get_relative_dist(5, 10) = -5`、`get_relative_dist(10, 250) = 16`、`get_relative_dist(250, 10) = -16`；7 位（m = 64）时 `get_relative_dist(2, 125) = 5`、`get_relative_dist(30, 100) = 58`。

mi 尺寸按规范 5.9.9 的 `compute_image_size`：`MiCols = 2 × ceil(宽 / 8)`、`MiRows = 2 × ceil(高 / 8)`，单位是 4 个像素，宽用编码宽度（5.4 节的 `down`）。主线的 `frame_refs[].mi_cols` 是 8 像素单位（本库值的一半），换算相差 2 倍 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:167-168]。DXVA 的 `width` 在超分辨率时是放大后的宽，不能用它算 MI 网格：网格会偏大，运动矢量投影挑参考时会判成尺寸不同；写表宽度的换算由序列与帧头参数段处理。

### 4.3 RefOrderHint 重建、ref_frame_sign_bias 与 OrderHints

重建 `RefOrderHint[槽]`（0～7）：`Tex = RefFrameMapTextureIndex[槽]`；`0xFF`、≥ 128 或 `Surfaces[Tex].Valid == 0` 时该槽为 0 且不计入 `RefValidMask`，否则 `RefOrderHints[槽] = Surfaces[Tex].OrderHint`。`frame_refs[i].Index` 就是 `ref_frame_idx[i]`，是 DPB 槽号，不是纹理号 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:477-482][SDK: um\dxva.h:1560]。

规范 5.9.2 末尾：对 `refFrame = LAST_FRAME + i`（1～7），`hint = RefOrderHint[ref_frame_idx[i]]`，`OrderHints[refFrame] = hint`，`RefFrameSignBias[refFrame] = enable_order_hint 且 get_relative_dist(hint, OrderHint) > 0`。`enable_order_hint` 为假（`order_hint_bits` 为 0）、帧内帧（`frame_type` 为 KEY 或 INTRA_ONLY）或该槽无效时，`OrderHints` 与 `RefFrameSignBias` 都取 0；`[0]`（INTRA）恒 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:742-766][SDK: um\dxva.h:1624]。例如当前 hint 100、8 位、七槽 hint 为 80、90、120、70、110、100、200 时，符号位是 0、0、1、0、1、0、1。

### 4.4 skip_mode_frame[2]（规范 5.9.22）

允许条件：`FrameIsIntra` 为假、`reference_select`（DXVA 的 `coding.reference_mode`）为 1、`order_hint_bits` 不为 0。任一不满足，或有效参考里没有前向参考时，`SkipModeAllowed = 0`、两帧都是 0。`coding.skip_mode` 是块级的 `skip_mode_present`，不参与推导，由写表层决定是否使用这两帧 [SDK: um\dxva.h:1608-1609][参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:447-448]。

| 步骤 | 做法 |
|---|---|
| 前向 | `get_relative_dist(refHint, OrderHint) < 0` 的参考里，取 `get_relative_dist(refHint, forwardHint) > 0` 者，得离当前帧最近的前向下标 |
| 后向 | `get_relative_dist(refHint, OrderHint) > 0` 的参考里，取 `get_relative_dist(refHint, backwardHint) < 0` 者，得最近的后向下标 |
| 有后向 | `SkipModeFrame[0] = LAST_FRAME + Min(前向下标, 后向下标)`，`[1] = LAST_FRAME + Max(前向下标, 后向下标)` |
| 无后向 | 再找 `get_relative_dist(refHint, forwardHint) < 0` 的次近前向；找到则两块取 `Min`、`Max`，找不到则不允许 |

每一步的依据是 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:319-385]。无效或未提交的参考不参与前向、后向的挑选。`LAST_FRAME` 为 1，故两帧取值为 1～7；不允许时两个都是 0。例如当前 hint 100、8 位、七槽 hint 为 80、90、120、70、110、100、60 时，最近前向是下标 1、最近后向是下标 4，得 `SkipModeFrame = {2, 5}`（LAST2 与 BWDREF）。

### 4.5 coded_lossless、last_active_seg 与 preskip_segid

`coded_lossless`（规范 5.9.2）：当且仅当五个 `delta_q`（`y_dc`、`u_dc`、`u_ac`、`v_dc`、`v_ac`）全 0，且八段的 `qindex` 全 0 时为 1。`qindex = Clip3(0, 255, base_q_idx + FeatureData[段][SEG_LVL_ALT_Q])`；只有 `segmentation.enabled` 为 1 且该段 ALT_Q 的 feature 有效时才加，否则 `qindex = base_q_idx` [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:387-416][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1125-1152][SDK: um\dxva.h:1679-1684]。

`last_active_seg` 与 `preskip_segid`（规范 5.9.14）：`segmentation.enabled` 为 0 时两者都是 0；为 1 时遍历八段 × 八个 feature，`feature_mask[段].mask` 的位 j 为 1 就把 `last_active_seg` 置为该段号（最大段号胜出），j ≥ 5 时把 `preskip_segid` 置 1。位 5、6、7 依次是参考帧、跳过、全局运动 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:972-983][SDK: um\dxva.h:1737-1749][SDK: um\dxva.h:1727]。

### 4.6 推导的出参与原因码

`vcodec_av1_state_derive(Pp, Surfaces, &Frame, &Err)` 写 `VCODEC_AV1_FRAME`：`RefFrameSignBias[8]` 与 `OrderHints[8]` 按参考帧类型 0～7，`RefOrderHints[8]` 按 DPB 槽 0～7，`RefValidMask` 的位 j 表示槽 j 有效，`SkipModeAllowed` 与 `SkipModeFrame[2]`，以及 `CodedLossless`、`LastActiveSegId`、`SegIdPreSkip`。`Out` 可省（NULL），省时只做参数核对；`Err` 可省（NULL）。

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp` 或 `Surfaces` 为空 | `pp` 或 `surfaces` |

`Err.Value` 是 0；`vcodec_av1_state_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与 H.264、VP9、HEVC 的布局共用，见第 2 节。

## 5. 序列与帧头参数段

`vcodec_av1_frame_params(Pp, Frame, Set, &Err)` 每帧调一次，把序列头与帧头里的图像级参数换成寄存器值：公共与模式的固定值（寄存器 50、56 写 0，见 5.1 节）、帧头的一批开关、量化与量化矩阵、无损、以 8 像素为单位的宽高与补零（宽度用编码宽度）、超分辨率的步长与初值，以及插值滤波、复合预测方式与变换方式。`Frame` 只取跨帧推导的 `CodedLossless` 与 `SegIdPreSkip`，其余从 `Pp` 算。

写表的值按寄存器号累积在 `VCODEC_AV1_REG_SET` 的 `Value[寄存器号]` 里（下标 3 是寄存器 3）。各段只把自己的字段按位或进去，入口最后按偏移升序发条目：同一寄存器的字段分属几段（寄存器 5 的 CDEF 开关、delta lf 与码流起始位，寄存器 7 的差分量化和 CDEF、颗粒，寄存器 9 的缩放分母和符号、投影、tile），各段各发一条会重复。清 0 由调用方做，本段不清表也不发条目。

### 5.1 本段写的寄存器

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 2 | 时钟门控 | 1 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2247] |
| 3 | 解码方式 | 17（与格式号同号） | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2243] |
| 3 | 输出不压缩、写运动矢量、按字节对齐 | 1、1、0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2244-2246] |
| 3 | skip mode | `coding.skip_mode` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2048-2049] |
| 4 | 宽、高（以 8 像素为单位） | 编码宽度与高的 `ceil(宽 / 8)`、`ceil(高 / 8)`；超分辨率时宽用水平下采样后的编码宽度（见 5.4、5.5 节） | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1663-1671][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1210-1213] |
| 5 | 帧头的 18 个开关 | 见 5.2 节 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2048-2094] |
| 7 | 差分量化 | `quantization.delta_q_present`、`delta_q_res` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2097-2100] |
| 7 | 黑白（单色） | 0；单色序列在建解码器时按 `CHROMA` 拒（5.6 节与 13.6 节），这一位不会写出 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2096][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258] |
| 8 | 位深（两处） | `bitdepth − 8` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2104-2105] |
| 8 | 基础量化指数 | `quantization.base_qindex` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2103] |
| 8 | 帧内帧 | `frame_type` 为 KEY 或 INTRA_ONLY 时 1 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2102] |
| 8 | 放大后的宽度 | DXVA 的 `width`（超分辨率时是放大后的宽） | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1634] |
| 9 | 缩放分母 | 分母减 9；不缩放时 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1636-1640] |
| 11 | 复合预测方式 | `coding.reference_mode` 为 1 时 2，否则 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2110-2111] |
| 11 | 高精度运动矢量 | `coding.high_precision_mv` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2108-2109] |
| 11 | 插值滤波 | `interp_filter` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2107] |
| 11 | 变换方式 | 见 5.3 节 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2113-2114] |
| 12 | 最大、最小块尺寸 | 128×128 超块时 7、否则 6；3 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2115-2118] |
| 12 | 固定参考 | 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2120] |
| 12 | 宽、高补零 | 见 5.5 节（宽按编码宽度补零） | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1665-1673] |
| 13 | 无损 | `CodedLossless` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2145] |
| 13 | 亮度直流、色度直流与交流的差值 | `y_dc_delta_q`、`u_dc_delta_q`、`u_ac_delta_q` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2132-2134] |
| 28、29 | V 的直流与交流差值 | `v_dc_delta_q`、`v_ac_delta_q` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2146-2147] |
| 47～49 | 量化矩阵级 | `qm_y`、`qm_u`、`qm_v` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2135-2143] |
| 50 | 最大输出宽度、AV1 profile | 0（不写，见表下） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:1994-1998] |
| 51、52 | 超分辨率的步长与初值 | 见 5.4 节 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1642-1651] |
| 55 | 自适应滤波的阈值、关闭位 | 8、0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2253-2254] |
| 56 | 最大输出高度与总线位宽一组 | 0（不写，见表下） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:2032-2042] |
| 58 | burst、总线宽 | 16、2 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2255-2256] |
| 265 | 两个未完成事务阈值 | 64、64 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2258-2259] |
| 266 | 错误隐藏 | 0 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2257] |
| 298 | 超分辨率的反向步长 | 见 5.4 节 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1197-1200] |
| 314 | 解码对齐 | 64 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2252] |

- 量化矩阵级的“不用”是 0xFF，四位字段截成 15；0～15 原样写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2135-2143]。
- 差值是有符号的七位字段，负数按补码写。
- 寄存器 50 与 56 写 0，DXVA 的 `max_width`、`max_height`、`seq_profile` 不进这两个寄存器。依据：MPP 的寄存器结构里这两个寄存器的字段（`SW_DEC_MAX_OWIDTH`、`SW_DEC_AV1_PROF`、`SW_DEC_MAX_OHEIGHT` 与总线位宽一组）与寄存器 54、57 的硬件配置字段同为大写命名 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:1994-1998][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:2017-2048]，HAL 不给它们赋值，整份寄存器结构写下去就是 0；主线不定义这两个寄存器，寄存器 49 之后是 51、55 之后是 58 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:315-332]。按命名推断它们是硬件配置的回读寄存器 [推断]。写表仍按可写表为它们各发一条值为 0 的条目。
- 参考帧数（寄存器 4 的低 4 位）、参考缩放（寄存器 5 的 bit0）、CDEF 开关（bit14）、delta lf 的三位、分段、环路滤波、CDEF 与颗粒的参数、tile（含码流起始位与上下文更新的 tile 号）、参考的符号与投影、全局运动、后处理器、地址寄存器与超时都不在本段，由各自的段写。

### 5.2 帧头开关

寄存器 5 的 18 个一位开关：

| 字段 | 取值 |
|---|---|
| 错误恢复 | SWITCH 帧与显示的关键帧为 1；`use_ref_frame_mvs` 为 1 的帧为 0（规范 5.9.2）；其余：不显示的关键帧与 INTRA_ONLY 帧写 1、帧间帧取 `primary_ref_frame` 是否为 7 [推断] |
| 整数运动矢量 | 帧内帧为 1（规范 5.9.2 读完该位后对帧内帧强制 1）；帧间帧在 `coding.screen_content_tools` 为 1 时取 `coding.integer_mv`，否则 0 |
| 允许帧内块复制 | `coding.intrabc` |
| 允许屏幕内容工具 | `coding.screen_content_tools` |
| 受限变换集 | `coding.reduced_tx_set` |
| 双向滤波 | `coding.dual_filter` |
| 联合复合预测 | `coding.jnt_comp` |
| 允许滤波帧内 | `coding.filter_intra` |
| 帧内边缘滤波 | `coding.intra_edge_filter` |
| 时间运动矢量 | `coding.use_ref_frame_mvs`；三组投影的开关与偏移见第 10 节 |
| 允许帧内帧间复合 | `coding.interintra_compound` |
| 允许掩码复合 | `coding.masked_compound` |
| 可切换运动方式 | `coding.switchable_motion_mode` |
| 显示本帧 | `format.show_frame` |
| 允许翘曲运动 | `coding.warped_motion` |
| 不更新 CDF | `coding.disable_cdf_update` |
| preskip 段号 | 跨帧推导的 `SegIdPreSkip` |
| 超分辨率已缩放 | 见 5.4 节 |

整数运动矢量在帧内帧与 MPP 不同：规范读完 `force_integer_mv` 之后对帧内帧强制为 1 [参考: ext-src/av1-spec/av1-spec.pdf:第 51 页]；MPP 的解析器只在 `allow_screen_content_tools` 为 1 时读这一位、否则写 0，不对帧内帧强制 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:1614-1621]，HAL 原样写进寄存器 5 的 bit3 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1960]，帧内帧因此是 0。本库照规范在帧内帧写 1。帧内帧没有帧间运动矢量，帧内块复制的运动矢量按规范本来就是整数，这一位在帧内帧上不改变解码结果 [推断]。

错误恢复的方式（`error_resilient_mode`）DXVA 不提供，按规范 5.9.2 能推出的约束依次取：

1. SWITCH 帧与显示的关键帧恒为 1：规范在这两种帧里不读这一位，直接置 1 [参考: ext-src/av1-spec/av1-spec.pdf:第 38 页]。
2. `use_ref_frame_mvs` 为 1 的帧为 0：规范在 `error_resilient_mode` 为 1 时令 `use_ref_frame_mvs = 0` [参考: ext-src/av1-spec/av1-spec.pdf:第 41 页]，反过来 `use_ref_frame_mvs` 为 1 的帧一定不是错误恢复帧。
3. 其余帧在规范上两种取值都可能，按推断取 [推断]：帧间帧按 `primary_ref_frame` 是否为 7 写（错误恢复帧的 `primary_ref_frame` 必为 7；不是 7 的帧间帧不可能是错误恢复帧；是 7 的帧间帧按错误恢复帧处理）。不显示的关键帧与 INTRA_ONLY 帧写 1：帧内帧不使用参考的时间运动矢量与上下文，这一位不影响输出 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:1590-1600][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:913-914]。

第 2 条排在第 3 条之前：非错误恢复的帧间帧可以显式编码 `primary_ref_frame = 7`，此时 `use_ref_frame_mvs` 可以为 1；只按第 3 条写会得到"错误恢复为 1、时间运动矢量为 1"这一规范上不可能的组合。MPP 写码流里的原值（MPP 自己的 DXVA 扩展带这一位，标准 DXVA 不带）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1235]。硬件见到第 3 条推断错的帧时输出是否不同，只能在开发板上比较（`testing.md`）。帧头段与分段段（7.2 节的 `use_temporal3_mvs`）共用 `vcodec_av1_frame_error_resilient` 这一推导。

### 5.3 变换方式与插值滤波

`coding.tx_mode` 两位换成硬件的三位码：

| `coding.tx_mode` | 方式 | 硬件码 |
|---|---|---|
| 0 | ONLY_4X4 | 0 |
| 1 | LARGEST | 3（32×32） |
| 2 | SELECT | 4 |
| 3 | 不是规范的取值 | 3（按 LARGEST 写） |

[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:76-80][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2027-2039]

`interp_filter` 0～4 原样写进三位字段。

### 5.4 超分辨率

放大宽度 `up` 取 DXVA 的 `width`（超分辨率时它是放大后的宽），编码宽度 `down` 由分母计算；`coding.superres` 为 0 或分母不在 9～16 时不缩放。

```
down = (up × 8 + 分母 / 2) / 分母，小于 16 时取 16
缩放：down ≠ up
upC = (up + 1) / 2，downC = (down + 1) / 2
步长（14 位定点）：luma = ((down << 14) + up / 2) / up，色度同理
误差：err = up × 步长 − (down << 14)
初值（14 位，按掩码回绕）：((-((up − down) << 13) + up / 2) / up + 128 − err / 2) & 0x3FFF
反向步长（16 位）：((up << 14) + down / 2) / down
```

- 不缩放（超分辨率关闭、分母不在 9～16，或 `down` 等于 `up`）时，两个步长与两个反向步长都写 `RS_SCALE_SUBPEL_BITS`（14），两个初值写 0：寄存器 51 为 `0x0003800E`、寄存器 298 为 `0x000E000E`，与主线和 MPP 相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1565-1568][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1125-1130][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1181-1186]。这时 `superres_is_scaled` 为 0，硬件不用这几个值 [推断]。
- 分母的寄存器放分母减 9，字段只有 3 位；分母只收 9～16，`coding.superres` 为 0 或分母不在 9～16 时写 0（不缩放）。放大后的宽度无条件写。
- 依据：[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1558-1655][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1091-1201]；步长与初值的定点位数见 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:2000-2012]。
- 例：352 宽、分母 9 时 `down` 是 313，亮度步长 14569、初值 15557，色度步长 14615、初值 15653，反向步长 18425 与 18367。4096 宽、分母 16 时 `down` 是 2048，两个步长都是 8192、初值 12417、反向步长 32768。
- 编码宽度同时是 5.5 节以 8 像素为单位的宽与补零的输入；放大后的宽度只写寄存器 8，缩放分母写寄存器 9。

### 5.5 宽高与补零

宽用编码宽度（不缩放时就是 DXVA 的 `width`；超分辨率时是 5.4 节给出的 `down`，DXVA 的 `width` 那时是放大后的宽），高用 DXVA 的 `height`（超分辨率只作用在水平方向）。两者以 8 像素为单位写进寄存器 4，差值是寄存器 12 的补零：

```
宽单位 = ceil(编码宽度 / 8)      高单位 = ceil(height / 8)
宽补零 = align(编码宽度, 8) − 编码宽度    高补零 = align(height, 8) − height
```

宽高不是 8 的倍数时补零是 1～7。例：352 宽、分母 9 时编码宽度 313，宽 40 个单位、补零 7；4096 宽、分母 16 时编码宽度 2048，宽 256 个单位、补零 0。

依据：[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1657-1676] 用 `frame_width_minus_1 + 1`；[参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1203-1220] 用 `dxva->width`，而 MPP 的解析器在 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:622-623] 把 `ctx->frame_width` 换成水平下采样后的宽、另存 `upscaled_width`，[参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:877] 再把它写进 `pp->width`。V4L2 的 `frame_width_minus_1` 是编码宽，放大后的宽另由 `upscaled_width` 给（超分辨率函数用它，见 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1579-1596]）。

### 5.6 原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Frame` 或 `Set` 为空 | `pp`、`frame` 或 `set` |

`Err.Value` 是 0；`vcodec_av1_frame_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用。取值的拒绝（profile、位深、单色、尺寸、tile、超分辨率分母）由入口 `vcodec_av1_build_ex` 统一做，本段不重复。

单色的依据（入口按 `CHROMA`、`Err.Field` 为 `mono_chrome` 拒）：手册 5.4.6 节的特性表给 VDPU981 的输入是 AV1 字节流，输出格式只有 YCbCr 4:2:0 半平面、FBC 与 YCbCr Tiled 半平面，没有 4:0:0；5.1.1 节写的是「AV1 Main8/10 Profile yuv420」[参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:55-57]。同一章给其他 IP 的表把 4:0:0 单列出来（VDPU121/VDPU381 的 H.264 表写 `YCbCr 4:0:0 (monochrome)` [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:537]，VDPU720 的表写 `YCbCr 4:0:0` [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1069、:1075]），AV1 的表里没有，因此按手册不支持处理；主线同样把寄存器 7 的 bit30 一律写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2096]。这一个位在本机的另一份参考实现里写成 `mono_chrome`：MPP 的 RK3588 路径 `regs->swreg7.sw_blackwhite_e = dxva->format.mono_chrome` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2051]，说明解码核认这个开关；但手册没有给单色序列的输出格式与后处理器用法，单色码流能不能整段解出要上板验（做法与判据见 [testing.md](testing.md)「开发板」一节）。

## 6. tile

`vcodec_av1_tile_params(Pp, Tiles, TileCount, StreamLength, TileInfo, Set, Out, Err)` 每帧调一次：核对 tile 的覆盖范围，把 `DXVA_Tile_AV1` 数组换成 tile 信息块，推导 `tile_size_bytes` 与码流起点，并把 tile 的寄存器字段拼进 `Set`。`TileInfo` 是解码器级块的 `TileInfo` 段（2048 字节，128 项 × 16 字节，见 1.3 节）；`Out` 可省，省时只写块与寄存器；`Err` 可省。

### 6.1 tile 信息块

`DXVA_Tile_AV1` 给每个 tile 的数据在码流缓冲里的偏移与长度，不给宽高 [SDK: um\dxva.h:1796-1804]。tile 的宽高取 `DXVA_PicParams_AV1.tiles.widths[列]` 与 `tiles.heights[行]`，单位是超块、不减 1 [SDK: um\dxva.h:1578-1585][参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:396-404]。

每项 16 字节，按列优先排：外层是列、内层是行，第 i 项对应光栅次序的 `行 × 列数 + 列`。硬件按转置后的次序读描述项，`tile_transpose` 写 1 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:668-706][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1544-1599]。

| 字节 | 内容 |
|---|---|
| 0 | tile 的宽，单位超块 |
| 1～3 | 0 |
| 4 | tile 的高，单位超块 |
| 5～7 | 0 |
| 8～11 | 起点：该 tile 的 `DataOffset` 减首 tile 的 `DataOffset`，小端 |
| 12～15 | 终点：起点加该 tile 的 `DataSize`，小端 |

- 起点与终点相对首 tile 的数据起点，不是相对码流缓冲的起点 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:691-702]。
- `DataOffset` 指 tile 数据本身，tile 的大小字段在它之前：规范 5.11.1 在 tile 数据之前先读 `tile_size_minus_1`；主线按 `tile_offset` 与 `tile_size` 写描述项的起点与终点 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:691-702]。
- 块里其余项清 0；本层不核对 `tiles.widths`、`tiles.heights` 的和与图像尺寸。

### 6.2 context_update_tile_id 转置

`tiles.context_update_id` 是光栅次序的下标，硬件按转置后的下标读：

```
y = id / 列数    x = id % 列数    转置后 = x × 行数 + y
```

`x` 为 0 时 `multicore_expect_context_update` 写 1，否则 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:657-664][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1463-1481]。

### 6.3 tile_size_bytes 推导

标准 DXVA 不给 `tile_size_bytes`。主线与 MPP 写帧头里的 `tile_size_bytes_minus_1`（只有一个 tile 时帧头不带这一项，按 3 写）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:715-719][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1481][参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:832-835]。`dec_tile_size_mag` 只有 2 位，写 `tile_size_bytes − 1` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:123]。

规范 5.11.1：同一 tile 组里除最后一个 tile 外，每个 tile 的数据前紧挨着一个 `tile_size_bytes` 字节的小端 `tile_size_minus_1`；组内最后一个 tile 前没有 [参考: ext-src/av1-spec/av1-spec.pdf:第 59 页]。DXVA 的码流缓冲里仍有这些大小字段，`DataOffset` 指向字段之后的 tile 数据。本库从缓冲读出：

1. 对每个 tile 与 k = 1～4，`DataOffset` 前的 k 个字节按小端读出的值等于 `DataSize − 1` 时记 k 一票；k 个字节放不下 `DataSize − 1` 时不按 k 读。取票数最多的 k，票数相同时取较大者。
2. 没有一票时写 4（`dec_tile_size_mag` = 3）：只有一个 tile，或每组只有一个 tile，码流里没有大小字段。

- 组内最后一个 tile 前是上一个 tile 的数据或下一组的组头，偶然相符的概率随 k 增大而变小（k = 1 时约 1/256），所以平票时取较大的 k。
- 大小字段与 `DataSize` 不符只影响票数，不作为拒绝的原因。
- 不能按相邻两个 tile 的间隙推导：组内最后一个 tile 前没有大小字段，一组两个 tile 时间隙是 0；一帧分成几个 tile 组时，组间间隙另含 OBU 头、`obu_size` 与组头，DXVA 不标出组的边界。
- 开发板实测：Argon `test1115`（142×67、10 位、一组两个 tile、帧头 `tile_size_bytes` 为 2）按间隙写成 4 时整帧摘要不符。同一帧在寄存器对照台上，MPP 的寄存器 11 为 `0x60000800`（`dec_tile_size_mag` = 1），按间隙推导时本库为 `0xE0000800`；其余差别是关键帧的参考距离（寄存器 184～188、257、262，MPP 写 `0x0003EE09`，本库写 0）与 tile 信息块的起点基准（MPP 相对 tile 组数据的起点，本库相对首 tile 的数据，码流起点随之不同）。改为从大小字段读出、写 2 之后，这一帧的输出逐字节不变：tile 的起止由 tile 信息块给出，硬件在这一帧上没有用到 `dec_tile_size_mag` [推断]；整帧摘要不符另有原因。

### 6.4 码流起点与 start_bit

```
码流起点 = 首 tile 的 DataOffset & ~0xF
start_bit = (首 tile 的 DataOffset & 0xF) × 8
```

- `Out.StreamOffset` 是码流起点，入口把它加到码流 GPU 地址上写地址寄存器 169。
- `start_bit` 写寄存器 5 的 bit25～31，给出该 16 字节单位内的起始位 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2175-2182][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:70]。
- `Out.StreamLength` 是首 tile 到末 tile 末尾的字节数，只作诊断，不写寄存器；寄存器 6 与 258 的取值见 1.5 节（入参 `StreamLength` 与 `align(StreamLength, 16)`）。

### 6.5 覆盖范围核对

`StreamLength` 是调用方给的码流缓冲长度（从偏移 0 算）。按光栅次序逐项核对：

| 项 | 条件 | 原因码 |
|---|---|---|
| 越界 | `DataOffset` 超过 `StreamLength`，或 `DataSize` 为 0、`DataOffset + DataSize` 超过 `StreamLength` | `RANGE` |
| 乱序 | 后一个 tile 的 `DataOffset` 小于前一个的 | `ORDER` |
| 重叠 | 后一个 tile 的 `DataOffset` 小于前一个的终点 | `OVERLAP` |

`anchor_frame` 按大尺度 tile 判定：DXVA 规定不属于 tile list OBU 的 tile 写 255 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_tile_av1.md:72]，0 是调用方没填这一项。两者都收，其余取值是 tile list OBU 的 `anchor_frame_idx`，即大尺度 tile，本层不支持，写 `ANCHOR` 拒绝。只在 tile 段看得见 `anchor_frame`：`DXVA_PicParams_AV1` 没有 `large_scale_tile` 这一项 [SDK: um/dxva.h:1566]，同一个信息在 DXVA 里只由 `anchor_frame` 表示。残余情形：`anchor_frame` 取值 0 而确为大尺度 tile 的帧（`anchor_frame_idx` 为 0）仍会被收下，这是 DDI 信息不足导致的收法，与本库判据一致。

### 6.6 写的寄存器

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 5 | `start_bit`（bit25～31） | 6.4 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:200-201][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2175-2182] |
| 9 | `context_update_tile_id`（bit20～31） | 6.2 节转置后的下标 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:482-483][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:657-664] |
| 10 | `tile_transpose`（bit0） | 1 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:683-684][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:714] |
| 10 | `tile_enable`（bit1） | 列数或行数大于 1 时 1 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:685-686][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:709-710] |
| 10 | 行数（bit10～16）、列数（bit17～23） | `tiles.rows`、`tiles.cols`，直接写项数、不减 1 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:689-692][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:711-712] |
| 11 | `multicore_expect_context_update`（bit11） | `x` 为 0 时 1 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:699-700][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:708] |
| 11 | `dec_tile_size_mag`（bit30～31） | `tile_size_bytes − 1` | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:705-706][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:715-719] |

单核的 `multicore_full_width`、`multicore_tile_start_x`、`multicore_tile_col`、`multicore_tile_width` 不写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:708-719]。

### 6.7 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Tiles`、`Stream`、`TileInfo` 或 `Set` 为空 | `pp`、`tiles`、`stream`、`tile_info` 或 `set` |
| 2 | `COUNT` | 列数或行数不在 1～64，或列数 × 行数超过 128，或 `TileCount` 与之不同 | `tiles.cols`、`tiles.rows` 或 `tile_count` |
| 3 | `RANGE` | `DataOffset` 超过 `StreamLength` | `tile.data_offset` |
| 3 | `RANGE` | `DataSize` 为 0，或 `DataSize` 超过 `StreamLength − DataOffset` | `tile.data_size` |
| 4 | `ORDER` | 起点不按光栅次序递增 | `tile.data_offset` |
| 5 | `OVERLAP` | 与前一个 tile 的数据重叠 | `tile.data_offset` |
| 6 | `SIZE_FIELD` | 保留编号，本段不返回（大小字段不作为拒绝原因，6.3 节） | — |
| 7 | `CONTEXT_ID` | `context_update_id` 不小于 tile 数 | `tiles.context_update_id` |
| 8 | `ANCHOR` | `anchor_frame` 既不是 0 也不是 255 | `tile.anchor_frame` |

`Err.Value` 是该字段的取值；`vcodec_av1_tile_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用，见第 2 节。

`VCODEC_AV1_TILE`：`Cols`、`Rows`、`Count`、`Enable`、`Transpose`（恒 1）、`ContextUpdateId`（转置后）、`TileSizeBytes`、`TileSizeMag`、`StreamOffset`、`StartBit`、`StreamLength`（首 tile 到末 tile 末尾的字节数，只作诊断）。返回原因码时出参清 0，`TileInfo` 不动。

## 7. 分段与环路滤波

`vcodec_av1_filter_params(Pp, Frame, Surfaces, Set, Out, Err)` 每帧调一次：把八个段的 feature、分段的开关、环路滤波的参数与 delta lf 换成寄存器值，并给出段图的读地址。`Frame` 只用跨帧推导的 `CodedLossless`，其余从 `Pp` 与表面表算。`Out` 可省（NULL），省时只写寄存器；`Err` 可省（NULL）。

主线一帧的写入次序是 parameters、global_model、tile_info、reference_frames、segmentation、loopfilter、dimensions、cdef、lr、fgs、prob，本段对应其中的 segmentation 与 loopfilter 两次 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2231-2241]。本库把这两次合成一段：两者写同一份寄存器值，各段只按位或，次序不影响结果。

### 7.1 分段的开关与每段的参数

三个开关写寄存器 13 的 bit0～2：`segmentation.enabled`、`update_map`、`temporal_update` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:906-911][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1230-1232]。`update_data` 没有对应的寄存器：段数据总是从本帧的参数寄存器读。

每段的八个 feature 按 `feature_mask[段]` 的位取用，`feature_data` 是 16 位有符号数 [SDK: um\dxva.h:1737-1751]：

| feature | 号 | 寄存器字段 | 换算法 |
|---|---|---|---|
| `ALT_Q` | 0 | 段参数寄存器 bit0～7 | 绝对值截到 0～255；该段为负时把寄存器 12 的 bit（2 + 段号）置 1 |
| `ALT_LF_Y_V` | 1 | 段参数寄存器 bit19～25 | 截到 −63～63，按补码写 |
| `ALT_LF_Y_H` | 2 | 段差值寄存器 bit0～6 | 同上 |
| `ALT_LF_U` | 3 | 段差值寄存器 bit7～13 | 同上 |
| `ALT_LF_V` | 4 | 段差值寄存器 bit14～20 | 同上 |
| `REF_FRAME` | 5 | 段参数寄存器 bit15～18 | `frame_type` 非 0 时写 `feature_data + 1`，否则 0 |
| `REF_SKIP` | 6 | 段参数寄存器 bit14 | 1 |
| `REF_GLOBALMV` | 7 | 段差值寄存器 bit21 | 1 |

- 段 0～3 的参数在寄存器 14～17，段 4、5 在 18、19，段 6、7 在 31、32；差值 1～3 与全局运动在寄存器 20～27，段号与寄存器一一对应 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:302-342]。
- 段参数寄存器的 bit8～13 是每段的滤波基准级，主线写 0，本库也写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2123-2130]。
- 四个滤波级差值是有符号的。主线先取绝对值再截到 −63～63，负值因此变成正值，符号丢了 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:936-956]；MPP 直接截到 −63～63，保留符号 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1270-1284]。本库照 MPP，七位字段按补码写。
- 量化的符号只有一位，绝对值另存：`seg_quant_sign` 的 bit s 表示段 s 的 `ALT_Q` 为负 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:930-931][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:985]。
- 参考帧 feature 只在 `frame_type` 非 0 时写，帧内帧的段不使用这一项；取值加 1 是因为 0 表示该段不指定参考帧 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:958-960][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1286-1289]。
- 分段不启用时每段的五个 feature 都是 0，三个开关也都是 0。

`last_active_seg` 是 feature 有效的最大段号，写寄存器 9 的 bit17～19；分段不启用时写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:972-983][参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:344-346]。主线与 MPP 的这次扫描不看 `enabled`，掩码非 0 时也会置位；解析器不会产生这种组合，本库按 0 写，与 4.5 节的推导一致。

`preskip_segid` 由帧头段写（5.2 节），值来自跨帧推导的 `SegIdPreSkip`；本段不重复写。

### 7.2 段图读地址

分段启用且 `primary_ref_frame` 不是 7 时，段图在 primary ref 的 mv 区里：硬件从那里读上一帧的段图，同时置 `use_temporal3_mvs`（寄存器 11 的 bit0）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:888-904][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1034-1053]。

| 步骤 | 做法 |
|---|---|
| 槽号 | `frame_refs[primary_ref_frame].Index`，即 `ref_frame_idx[primary_ref_frame]`，0～7 |
| 纹理号 | `RefFrameMapTextureIndex[槽号]` |
| 网格 | `Surfaces[纹理号].MiCols`、`MiRows` 与本帧的 MI 网格（4.2 节，编码宽口径）比较 |
| 地址 | 网格相同：`Surfaces[纹理号].MvAddr`，即该表面 mv 区的 GPU 地址；网格不同：解码器级块的全 0 段图区（1.3 节） |

- 槽号不小于 8、纹理号为 `0xFF` 或越界、表面没有提交过（`Valid` 为 0）、mv 地址为 0 时，段图读不出来，按缺失参考拒绝（`MISSING_REF`），原因里写出 `frame_refs.index`、`RefFrameMapTextureIndex`、`surface.valid` 或 `surface.mv_addr` 与取值。主线的对应分支在找不到帧时什么也不写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:892-903]；本库把这种情形写成拒绝，避免寄存器 81 指向 0。
- 网格不同：规范的 `load_previous_segment_ids` 只在 `RefMiCols[prevFrame] == MiCols` 且 `RefMiRows[prevFrame] == MiRows` 时取上一帧保存的段号，否则上一帧的段号全部为 0 [参考: ext-src/av1-spec/av1-spec.pdf:第 160 页]。按本帧网格读尺寸不同的 mv 区会越界、读到错的段号。这时不读该表面：`Out.SegMapZero` 置 1、`Out.SegMapAddr` 为 0，入口把寄存器 81 写成全 0 段图区的地址并在这一帧把该区清 0，`use_temporal3_mvs` 写 0。MPP 也算尺寸是否变化（`resolution_change`）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1054-1062]。寄存器 81 不写 0：分段启用、`update_map` 为 0 或 `temporal_update` 为 1 时硬件要读上一帧的段号，寄存器 81 为 0 时会去读地址 0。
- `use_temporal3_mvs` 在写了地址之后，对帧内帧与错误恢复帧再清 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:913-919]。这两类帧的 `primary_ref_frame` 必为 7，正常走不到置 1 的分支；本库仍按同一条件算，结果与主线相同。错误恢复的推导见 5.2 节。
- `Out.SegMapUsed` 为 1 时，入口把段图读地址的低半写进寄存器 81 并标地址标志（第 3 节）：`SegMapZero` 为 0 时取 `Out.SegMapAddr`，为 1 时取全 0 段图区；`SegMapUsed` 为 0 时寄存器 81 写普通值 0。

### 7.3 环路滤波

四个基准级写寄存器 14～17 的 bit26～31，与段 0～3 的量化同寄存器：`filter_level[0]`（亮度竖直）、`filter_level[1]`（亮度水平）、`filter_level_u`、`filter_level_v` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1167-1170][参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:358-365]。

| 字段 | 寄存器 | 取值 |
|---|---|---|
| 滤波关闭 | 3 的 bit14 | 亮度两个基准级都为 0 时 1 |
| 基准级大于 32 | 5 的 bit1 | `filter_level[0] > 32` |
| 锐度 | 30 的 bit28～30 | `sharpness_level` |
| delta lf | 5 的 bit21 | `delta_lf_present` |
| 按平面分别调整 | 5 的 bit22 | `delta_lf_multi` |
| delta lf 的步长 | 5 的 bit23～24 | `delta_lf_res` |

- 关闭位与大于 32 的依据 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1160-1165]；锐度的字段见 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:376-377]。
- delta lf 的三项在主线写参数的那一段 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2052-2059]，本库放在本段。

参考与模式的调整只在 `mode_ref_delta_enabled` 为 1、不是无损（`CodedLossless` 为 0）、且不允许帧内块复制（`coding.intrabc` 为 0）时写，其余情形写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1172-1206]。MPP 只看 `mode_ref_delta_enabled` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1392-1414]；本库照主线，无损与帧内块复制的帧不做这些调整。

| 项 | 寄存器 | 字段（位） |
|---|---|---|
| 参考 0～3 的调整 | 59 | 0 在 bit21～27、1 在 bit14～20、2 在 bit7～13、3 在 bit0～6 |
| 参考 4、5 的调整 | 30 | 4 在 bit7～13、5 在 bit0～6 |
| 参考 6、7 的调整 | 49 | 6 在 bit0～6、7 在 bit7～13 |
| 模式 0、1 的调整 | 30 | 0 在 bit21～27、1 在 bit14～20 |

- 字段的位置见 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:367-392]；主线按同一位置写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1175-1194]。
- MPP 把参考 6、7 的取值写反了：`ref_deltas[6]` 写进 7 的字段、`ref_deltas[7]` 写进 6 的字段，与它自己的字段名不符 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1399-1400][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:1988-1989]。本库照主线与字段名写。
- 调整值是有符号的八位，截成七位：−128 因此变成 0，127 原样。

### 7.4 写的寄存器

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 3 | 滤波关闭（bit14） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:66-67][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1163] |
| 5 | 基准级大于 32（bit1） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:154-155][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1164] |
| 5 | delta lf 三项（bit21～24） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:194-199][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2052-2059] |
| 9 | `last_active_seg`（bit17～19） | 7.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:344-346][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:982] |
| 11 | `use_temporal3_mvs`（bit0） | 7.2 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:629-630][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:902] |
| 12 | `seg_quant_sign`（bit2～9） | 7.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:218-219][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:985] |
| 13 | 分段的三个开关（bit0～2） | 7.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:266-272][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:906-911] |
| 14～17 | 每段的量化、跳过、参考帧、竖直差值（bit0～25） | 7.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:325-340][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:988-1122] |
| 14～17 | 四个基准级（bit26～31） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:358-365][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1167-1170] |
| 20～27 | 其余三个差值（bit0～20）、全局运动（bit21） | 7.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:323][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:990-1122] |
| 30 | 参考 4、5、模式 0、1 的调整、锐度（bit28～30） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:367-377][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1183-1194] |
| 49 | 参考 6、7 的调整（bit0～13） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:389-392][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1187-1190] |
| 59 | 参考 0～3 的调整（bit0～27） | 7.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:379-387][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1175-1182] |
| 81 | 段图读地址的低半 | 7.2 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:888-889][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:901] |

寄存器 81 是地址寄存器，由入口按第 3 节加地址标志；其余是普通值。寄存器 49 的 bit14～17 是量化矩阵级 V（5.1 节），寄存器 59 的 bit28～31 是参考 0～3 的符号（由参考帧那一段写），寄存器 31、32 的 bit26～29 是 skip 模式的两个参考，各段只写自己那几位。

### 7.5 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Frame`、`Surfaces` 或 `Set` 为空 | `pp`、`frame`、`surfaces` 或 `set` |
| 2 | `MISSING_REF` | 段图要读的 primary ref 表面无效 | `frame_refs.index`、`RefFrameMapTextureIndex`、`surface.valid` 或 `surface.mv_addr` |

`Err.Value` 是该字段的取值；`vcodec_av1_filter_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用，见第 2 节。

`VCODEC_AV1_FILTER`：`SegMapUsed`、`SegMapAddr`（primary ref 表面的 mv 区地址）、`LastActiveSegId`、`SegQuantSign`、`LfDeltaApplied`（参考与模式的调整是否写了）、`FilteringDisabled`、`SegMapZero`（primary ref 的网格与本帧不同，段图读全 0 区）。返回原因码时出参清 0。

## 8. CDEF、环路恢复与行缓冲地址

`vcodec_av1_filter_cdef_lr(Pp, Dec, DecAddr, Set, Out, Err)` 每帧调一次：把 CDEF 的开关、阻尼、强度组数与四组强度、环路恢复（LR）的方式与单位换成寄存器值，并给出五类行缓冲的 GPU 地址。`Dec` 是解码器级块（1.3 节）的块内偏移，`DecAddr` 是该块的 GPU 起点。超分辨率的三个寄存器（寄存器 5 的 bit17、寄存器 8、寄存器 9）由序列与帧头参数段写（5.4 节），本段只给超分辨率列缓冲的地址。

### 8.1 CDEF

强度组数 `bits` 决定用几组：`组数 = 1 << bits`，`bits` 0～3 对应 1、2、4、8 组。每组的亮度与色度各有一个主强度与一个次级强度 [SDK: um\dxva.h:1692-1719]。

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 5 | CDEF 开关（bit14） | 见下 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1491-1497] |
| 7 | 阻尼（bit3～4） | `cdef.damping`（阻尼减 3） | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1498] |
| 7 | 强度组数（bit5～6） | `cdef.bits` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1499] |
| 263 | 亮度的主强度（整字） | 组 i 占 bit 4i～4i+3 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1501-1517] |
| 264 | 色度的主强度（整字） | 组 i 占 bit 4i～4i+3 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1508-1521] |
| 53 | 亮度的次级强度（bit16～31） | 组 i 占 bit 2i～2i+1 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1503-1518] |
| 53 | 色度的次级强度（bit0～15） | 组 i 占 bit 2i～2i+1 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1509-1521] |

- 开关在 `bits`、`damping` 与第 0 组的四个强度全为 0 时为 0，否则为 1 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1491-1497]。
- 组数之外的强度不读。主强度是四位字段，取低四位；规范 5.9.19 的主强度也是 `f(4)`。
- DXVA 的次级强度是规范编码后的两位取值，3 表示规范里的 4（规范 5.9.19 在读完两位后把 3 加 1），原样写进两位字段 [SDK: um\dxva.h:1703-1717]。主线的输入是 V4L2 的实际强度（0～4），因此它把 4 写成 3 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1503-1512]；DXVA 不需要这一步。
- 字段的位置见 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:60][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:76-77][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:325-326][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:398-400]。

### 8.2 环路恢复

三个平面的方式与单位各两位，按亮度、U、V 的次序 [SDK: um\dxva.h:1663-1664]。

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 18 | 方式（bit26～31） | `frame_restoration_type[平面]`，0～3 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1547-1553] |
| 19 | 单位（bit26～31） | 三个平面都不用恢复时都写 3；否则 `log2_restoration_unit_size[平面] − 5` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1539-1554] |

- 方式按规范的 `FrameRestorationType` 原样写：0 不用（NONE）、1 维纳（WIENER）、2 自导向（SGRPROJ）、3 可切换（SWITCHABLE）；DXVA 给的就是这一次序，MPP 用 `av1_remap_lr_type` 把编码值映射到同一次序 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1043-1045]。
- 单位：规范的亮度单位是 `256 >> (2 − lr_unit_shift)`（64、128、256 像素），色度单位是亮度单位右移 `lr_uv_shift` [参考: ext-src/av1-spec/av1-spec.pdf:第 52 页]，亮度 64、`lr_uv_shift` 为 1 时色度是 32 像素。DXVA 的 `log2_restoration_unit_size` 是单位的 log2 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:517-525]。寄存器写 `log2 − 5`：32、64、128、256 像素写 0、1、2、3。主线写亮度 `1 + lr_unit_shift`、色度 `1 + lr_unit_shift − lr_uv_shift`，三个平面都不用恢复时都写 3 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1539-1554]；MPP 同式 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1047-1049]。两者与 `log2 − 5` 相同。
- 三个平面都不用恢复时（规范的 `UsesLr` 为 0）DXVA 给 8，也可能给 0，单位不看 log2、都写 3。
- 使用恢复时 log2 不在 5～8 是规范不允许的取值，按 `LR_UNIT` 拒绝（8.4 节）；单位先核对再写寄存器，拒绝时 `Set` 不动。
- 字段的位置见 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:176][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:183]。

### 8.3 五类行缓冲的地址

地址取 `DecAddr + Dec.<段>.Offset`，段与偏移见 1.3 节。五类都无条件给出，主线也每帧写这五个地址 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1208-1209][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1524][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1554][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1654]。

| 段 | 地址寄存器的低半 | 依据 |
|---|---|---|
| `DbData` | 179 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:472] |
| `DbCtrl` | 183 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:473] |
| `Cdef` | 85 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:458] |
| `Sr` | 89 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:459] |
| `Lr` | 91 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:460] |

- 超分辨率的列缓冲（`Sr`）是五类之一，地址写寄存器 89；超分辨率的步长、初值与放大宽度由 5.4 节写。
- 入口把这五个地址的低半写进地址寄存器并标地址标志（第 3 节）；高半由内核在启动序列写 0。
- 左列的五类缓冲（87、93、97、115、117）主线不用，本库也不写 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:454-475]。

### 8.4 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Dec` 或 `Set` 为空 | `pp`、`dec` 或 `set` |
| 3 | `LR_UNIT` | 使用环路恢复时某平面的 `log2_restoration_unit_size` 不在 5～8 | `loop_filter.log2_restoration_unit_size[0]`～`[2]` |

`POINTER` 的 `Err.Value` 是 0，`LR_UNIT` 的是该平面的 log2；原因码与分段段共用一组编号（2 是分段段的 `MISSING_REF`）。`vcodec_av1_filter_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用，见第 2 节。

`VCODEC_AV1_CDEF_LR`：`CdefEnabled`、`LrType`、`LrUnit`（后两个各三个平面，两位一组，按亮度、U、V 的次序），以及五类行缓冲的 GPU 地址 `DbDataAddr`、`DbCtrlAddr`、`CdefAddr`、`SrAddr`、`LrAddr`。返回原因码时出参清 0。

## 9. 参考帧

`vcodec_av1_refs_params(Pp, Frame, Surfaces, Set, Out, Err)` 每帧调一次：把七个参考换成寄存器值（参考帧数、每个参考的编码宽高与缩放、符号位、skip 模式的两个参考），并给出七个参考的亮度、色度、mv 区地址。`Frame` 只用跨帧推导的 `RefFrameSignBias[8]`、`SkipModeAllowed` 与 `SkipModeFrame[2]`。`Out` 可省（NULL），省时不给出地址；`Err` 可省（NULL）。

### 9.1 参考帧数

七个参考的槽号是 `frame_refs[i].Index`（即 `ref_frame_idx[i]`），槽到纹理号的映射是 `RefFrameMapTextureIndex[槽]` [SDK: um\dxva.h:1640-1641]。参考帧数是七个参考用到的不同帧缓冲数；标准 DXVA 里与帧缓冲对应的是纹理号，不是 DPB 槽：

| 情形 | 取值 |
|---|---|
| 帧内块复制（`coding.intrabc` 为 1） | 1（只有当前帧） |
| 帧内帧（`frame_type` 为 KEY 或 INTRA_ONLY，且不是帧内块复制） | 0 |
| 其余 | 七个参考里表面可用者的不同纹理号个数，0～7 |

- 表面可用指：槽号小于 8、纹理号小于 128、表面已提交（`Valid` 为 1）、三个地址都不为 0。
- 帧内帧不用参考，DXVA 的 `frame_refs` 在这类帧没有意义：本库把七个参考一律按无效处理，参考帧数为 0、缺失位图为 0，七个参考的地址与宽高填当前帧。调用方填无效值（`Index` 为 `0xFF` 或 ≥ 8）与填上一帧留下的值，结果相同。主线对帧内帧直接跳过写参考的一组寄存器 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1962-1963]；MPP 照 `frame_refs` 数，无效的槽不计数 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:783-794]。
- 同一帧占几个槽时只计一次：关键帧刷新全部槽之后，下一帧的七个参考指向七个槽，七个槽的纹理号相同，参考帧数为 1。MPP 按 `frame_refs[i].Index` 计数、再数非 0 的项 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:783-794]，而 MPP 的解析器把 `Index` 填成它自己的帧缓冲号 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:976]；主线按槽的时间戳找到帧缓冲号，再按帧缓冲号去重计数 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:118-138][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1965-1976]。主线不看表面是否可用；本库只数可用的表面，缺失的参考填当前帧，不需要硬件取参考。
- 值写寄存器 4 的低 4 位 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:144-145]。

### 9.2 地址、编码宽高与缩放

参考 i 的地址与宽高取表面项 `Surfaces[RefFrameMapTextureIndex[frame_refs[i].Index]]` 的 `LumaAddr`、`ChromaAddr`、`MvAddr` 与 `Width`、`Height`。地址由入口写进地址寄存器 67 + 2i、101 + 2i、135 + 2i 的低半并标地址标志（第 3 节）。

宽高寄存器一个装两个 16 位字段，高在低半、宽在高半（寄存器 33～35、43～46）；缩放同理，竖直在低半、水平在高半（寄存器 36～42）[参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:557-569]。

缩放是 14 位定点，1 倍是 16384：

```
水平 = (参考宽 << 14 + 当前宽 / 2) / 当前宽
竖直 = (参考高 << 14 + 当前高 / 2) / 当前高
```

- 缩放字段是 16 位，最大 65535（约 4 倍）：参考与当前帧的尺寸比超过 4 倍时值装不下。本库按原因码 `SCALE` 拒绝，原因里写出 `ref.hor_scale` 或 `ref.ver_scale` 与该字段的取值，不静默截断。主线把值直接写进 16 位字段，超出部分被截掉 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:780-790]。
- 宽高都用编码宽高：DXVA 的 `width` 在超分辨率时是放大后的宽，而内部参考表面与解码都按水平下采样后的宽算，参考的缩放也按它。表面表的 `Width` 存的就是编码宽（4.1 节），当前帧的宽取 `vcodec_av1_coded_width`（5.4 节）。主线的 `frame_refs[].width` 也是编码宽 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:165-166][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:778-783]。
- 主线的两个寄存器写反了：竖直字段写宽度的缩放、水平字段写高度的缩放 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:789-790]；MPP 按字段名写 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:816-822]。本库照 MPP。
- 参考缩放的开关（寄存器 5 的 bit0）在七个参考都不缩放时为 0，否则为 1。主线逐参考判 `scale_width`/`scale_height` 是否等于 1 倍再或起来 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:780-783][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:841-843][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2000-2007]。MPP 的 RK3588 路径把这一位初值写 1、把主线那三行判据注释掉，只留一句 `Keep ref_scale_e always 1 for hw bug` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:778][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:824-828][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1087]；那处注释没有给缺陷编号、触发条件，也没写受影响的码流，MPP 仓库里没有别的说明。手册给不出判据：第一册 5.5 节的寄存器表只有 VDPU121（5.5.2、5.5.3）、VDPU381（5.5.9、5.5.10）、VDPU720（5.5.19、5.5.20）与 VEPU121、VEPU580（5.5.25～5.5.29），没有 VDPU981；5.4.6 节只有一张特性表 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1454、:5383、:12607、:14277、:16270]。本库按 MPP 恒写 1（帧内帧写 0）：开发板上 Argon 的 `test656`（七个参考都不缩放）两段整段 MD5 仍不符，逐帧分面 MD5 与 libaom 参照对齐后第一坏帧是第一个帧间帧，该帧的写表与 MPP 只差这一位（本库 0、MPP 1），而同一段的帧内帧正确——开关为 0 时硬件对帧间帧的预测整体出错，与七个参考是否真的缩放无关。两种写法的上板对照见 [testing.md](testing.md)「开发板」一节的两行。
- 例：当前帧 352 宽、超分辨率分母 9，编码宽 313。参考 313 宽时水平缩放 16384（1 倍）；参考 352 宽时 (352 × 16384 + 156) / 313 = 18425。参考 144 高、当前 288 高时竖直缩放 (144 × 16384 + 144) / 288 = 8192。

### 9.3 符号位与 skip 模式的两个参考

| 项 | 寄存器 | 字段 |
|---|---|---|
| 参考 0～3 的符号位 | 59 | bit28～31 |
| 参考 4～6 的符号位 | 9 | bit2～4 |
| skip 模式的两个参考 | 31、32 | bit26～29 |

- 符号位取跨帧推导的 `RefFrameSignBias[1～7]`（4.3 节）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:845-876]。
- skip 模式的两个参考取 `SkipModeFrame[2]`（4.4 节），取值 1～7；不允许 skip 模式时两个都写 1（LAST）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2149-2152]。

### 9.4 无效参考与帧内块复制

- 槽号越界、纹理号无效、表面没有提交过、三个地址有一个为 0 时，参考按无效处理：三个地址与本帧的编码宽高都填当前帧，缩放是 1 倍，缺失位图（`Out.MissingMask` 的位 i）置位。硬件对帧内帧与缺失的参考也会读这些寄存器，填 0 地址会让它读到未映射的地址。
- 当前帧的地址取 `Surfaces[CurrPicTextureIndex]` 的三个地址（调用方在提交之前写好），宽高取本帧的编码宽高，不取表面项里上一帧的值。入口在开头无条件核对这三个地址，不看本帧有没有缺失参考：当前帧的三个地址总是以地址标志写进 65、99、133，帧间帧的七个参考全部有效时本段不会回填当前帧，只有入口能拦住 0 地址。入口按原因码 `REFS` 拒绝，原因里写出为 0 的那一项；直接调用 `vcodec_av1_refs_params` 时，某个参考用到当前帧（`UseCur`）才核对这三个地址，按 `CUR_ADDR` 拒绝（9.6 节）。
- 帧内块复制（`coding.intrabc` 为 1）时七个参考都是当前帧，参考帧数为 1，缺失位图为 0。主线在帧内块复制时也把七个参考都指向当前帧 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1989-1992]。
- 帧内帧（`frame_type` 为 KEY 或 INTRA_ONLY，且不是帧内块复制）不用参考：七个参考都按无效处理，缺失位图为 0，地址与宽高填当前帧。DXVA 的 `frame_refs` 在这类帧没有意义，调用方填无效值即可；填上一帧留下的值结果也相同。
- 帧内帧与 MPP 不同：MPP 的 HAL 只在帧间帧与帧内块复制的帧上进参考那一段 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1965-1968]，帧内帧的七个参考的亮度、色度与 mv 地址（寄存器 67 + 2i、101 + 2i、135 + 2i 的低半，i 为 0～6）、编码宽高、缩放与三组投影的参考类型都留 0。本库按上一条填当前帧，不写 0 地址，理由见本节第一条。

### 9.5 写的寄存器

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 4 | 参考帧数（bit0～3） | 9.1 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:144-145][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1980] |
| 5 | 参考缩放的开关（bit0） | 9.2 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:152-153][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2007] |
| 9 | 参考 4～6 的符号位（bit2～4） | 9.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:467-473][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:866-871] |
| 31、32 | skip 模式的两个参考（bit26～29） | 9.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:231-237][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2149-2152] |
| 33～35、43～46 | 参考 0～6 的高与宽 | 9.2 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:557-563][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:787-827] |
| 36～42 | 参考 0～6 的竖直与水平缩放 | 9.2 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:565-569][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:789-826] |
| 59 | 参考 0～3 的符号位（bit28～31） | 9.3 节 | [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:590-598][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:852-862] |

寄存器 59 的 bit0～27 是参考 0～3 的滤波调整（7.3 节），寄存器 9 的其余位是缩放分母、投影与 tile 的字段，各段只写自己那几位。七个参考的地址寄存器（67 + 2i、101 + 2i、135 + 2i）由入口写低半并标地址标志。

### 9.6 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Frame`、`Surfaces` 或 `Set` 为空 | `pp`、`frame`、`surfaces` 或 `set` |
| 2 | `CUR_ADDR` | 某个参考用到当前帧（`UseCur`）且当前帧的亮度、色度或 mv 地址为 0；入口另在开头无条件核对这三个地址，按原因码 `REFS` 拒绝 | `surface.luma_addr`、`surface.chroma_addr` 或 `surface.mv_addr` |
| 3 | `SCALE` | 参考与当前帧的尺寸比超过 4 倍，缩放值超过 65535 | `ref.hor_scale` 或 `ref.ver_scale` |

`Err.Value` 是 0；`vcodec_av1_refs_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用，见第 2 节。

`VCODEC_AV1_REFS`：`RefFrames`（寄存器 4 的低 4 位）、`ScaleEnabled`（寄存器 5 的 bit0）、`MissingMask`（位 i 对应参考 i）、`Intrabc`，以及七个参考的 `LumaAddr`、`ChromaAddr`、`MvAddr`。返回原因码时出参清 0。

## 10. 运动矢量投影

`vcodec_av1_mfmv_params(Pp, Frame, Surfaces, Set, Out, Err)` 每帧调一次，写在参考帧段之后、分段段之前（与主线在 `set_reference_frames` 末尾调 `set_other_frames` 相同）：规范 7.9 的运动场投影让解码器从参考帧的 mv 区取运动矢量，硬件按三组「投影参考帧」做。本段挑出最多三个参考帧，写三组的开关与参考类型、三组各七个偏移，以及当前帧与七个参考的双向距离。

### 10.1 三组投影的参考

按 LAST、BWDREF、ALTREF2、ALTREF、LAST2 的次序挑，最多三帧：

| 次序 | 参考 | 条件 |
|---|---|---|
| 1 | LAST | 可用、mi 尺寸与本帧相同、不是帧内帧，且不是 GOLDEN 的叠加帧 |
| 2 | BWDREF | 同上，另要在本帧之后 |
| 3 | ALTREF2 | 同上，另要在本帧之后 |
| 4 | ALTREF | 同上，另要在本帧之后，且计数不小于 0 |
| 5 | LAST2 | 可用、mi 尺寸与本帧相同、不是帧内帧，且计数不小于 0 |

- 可用与 9.1 节同一判定：槽号小于 8、纹理号小于 128、表面已提交、三个地址都不为 0。
- mi 尺寸与本帧相同：参考表面项的 `MiCols`、`MiRows`（4.2 节，按编码宽算）与本帧的 `2 × ceil(编码宽 / 8)`、`2 × ceil(高 / 8)` 相等。
- 叠加帧：LAST 自己解码时记下的 ALTREF 的 order hint（`OrderHints[7]`）等于本帧 GOLDEN 参考的 order hint 时，LAST 不参选。GOLDEN 不可用时它的 order hint 按 0 比，与主线相同；若 LAST 记下的 ALTREF 的 order hint 也是 0，则 LAST 被跳过。
- 在本帧之后指 `get_relative_dist(参考的 order hint, 本帧的 order hint) > 0`（4.2 节）。
- 计数从 2 起：LAST 存在减 1，其余四帧每选中一帧再减 1；ALTREF 与 LAST2 只在计数不小于 0 时参选。因此最多三帧，三组的数组够用。
- 帧内帧（KEY、INTRA_ONLY）不用参考帧的 mv：七个参考都按不可用处理，三组都不选、距离全 0。
- 例：当前 order hint 100、8 位，七个参考的 order hint 是 90、80、70、110、120、130、60。LAST（90）、BWDREF（120）、ALTREF2（130）入选；ALTREF（60）不在本帧之后，LAST2 因计数用尽不参选。

挑选的次序、条件与计数取自主线 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1706-1787]，MPP 的写法相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:904-988]。

### 10.2 开关与参考类型

| 项 | 寄存器 | 字段 | 值 |
|---|---|---|---|
| 三组投影的开关 | 11 | bit3、bit2、bit1 | `use_temporal0`～`2`：`coding.use_ref_frame_mvs` 为 1、选中了该组、且该组当前帧到参考的距离在 ±31 之内时为 1 |
| 三组的参考类型 | 9 | bit5～7、bit8～10、bit11～13 | 选中参考的编号减 1（LAST 为 0、ALTREF 为 6）；没选中的组写 7 |

- ±31 是规范的 `MAX_FRAME_DISTANCE`，主线用同名常量 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:22][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1817-1819]。
- 帧内帧的三组开关一律为 0。
- `use_temporal3_mvs`（寄存器 11 的 bit0）是段图读 primary ref 的 mv 区，由分段段写（7.2 节），本段不写。
- 没选中的组写 7，帧间帧上与主线、MPP 相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1945-1947][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1082-1084]；硬件在该组开关为 0 时不读这个字段 [推断]。
- 帧内帧（不是帧内块复制）与 MPP 不同：MPP 的 HAL 在这类帧不进参考那一段，三组的参考类型留 0 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1965-1968]；本库照样运行本段，三组都不选，写 7（寄存器 9 的 bit5～13 为 `0x3FE0`）。帧内帧的三组开关都为 0，类型不起作用。

### 10.3 三组偏移与两个距离

- 第 g 组的七个偏移：`get_relative_dist(选中参考的 order hint, 选中参考解码时参考 i 的 order hint)`，i 为 1～7（LAST～ALTREF）。参考的 `OrderHints[8]` 由表面表保存（4.1 节）。
- 当前帧到参考 i 的距离 `cur_offset = get_relative_dist(本帧的 order hint, 参考 i 的 order hint)`；反向距离 `cur_roffset = get_relative_dist(参考 i 的 order hint, 本帧的 order hint)`。
- 无效的参考：两个距离都写 0。
- 三个值都是有符号的 9 位字段，按补码写。
- 例（接 10.1 的例子）：第一组是 LAST（order hint 90），它解码时七个参考的 order hint 是 85、75、65、105、115、125、55，偏移是 +5、+15、+25、−15、−25、−35、+35。当前帧到七个参考的距离是 +10、+20、+30、−10、−20、−30、+40，反向距离是它们的相反数。

依据 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1820-1846][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1929-1943]。

### 10.4 写的寄存器

| 寄存器 | 字段 |
|---|---|
| 11 | 三组开关（bit3、bit2、bit1） |
| 9 | 三组的参考类型（bit5～7、bit8～10、bit11～13） |
| 20～26 | 第一组的七个偏移（bit22～30），依次是 last、last2、last3、golden、bwdref、交替参考 2、交替参考 |
| 27 | 第二组的 last 偏移（bit22～30） |
| 47 | 第二组的 last2、last3、golden 偏移（bit0～8、bit9～17、bit18～26） |
| 48 | 第二组的 bwdref、交替参考 2、交替参考偏移（同上三段） |
| 184～188、257、262 | 参考 0～6 的第三组偏移（bit18～26）、当前帧到参考的距离（bit9～17）与反向距离（bit0～8） |

- 寄存器 20～27 的低 22 位是段 0～7 的滤波级差值与全局运动位（7.1 节），47、48 的高 4 位（bit27～30）是量化矩阵级（5.1 节），184～188、257、262 的 bit27～28 是全局运动方式（由全局运动段写）；各段只写自己那几位。
- 依据 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:622-673][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1809-1947]。

### 10.5 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`Frame`、`Surfaces` 或 `Set` 为空 | `pp`、`frame`、`surfaces` 或 `set` |

`Err.Value` 是 0；`vcodec_av1_mfmv_reason_name(Code)` 给短名，未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与布局、跨帧推导共用，见第 2 节。

`VCODEC_AV1_MFMV`：`UseTemporal[3]`（三组开关）、`MfKind[3]`（三组选中的参考，1～7；没选中为 0）、`MfOffset[3][7]`（三组各七个偏移）、`CurOffset[7]` 与 `CurROffset[7]`（当前帧与七个参考的双向距离）。返回原因码时出参清 0。

## 11. 全局运动

`vcodec_av1_gm_params(Pp, GlobalModel, Set, Out, Err)` 每帧调一次，写在运动矢量投影段之后。标准 DXVA 把每个参考的全局运动参数放在 `DXVA_PicEntry_AV1` 的 `wmmat[6]`、`wmtype` 与 `wminvalid` 里；硬件从解码器级块的 `GlobalModel` 段读七个参考各 32 字节，另从寄存器 184～188、257、262 的 bit27～28 读运动方式。本段把参数按硬件次序写进缓冲，按规范 7.11.3.6 计算 shear 的四个参数，并把运动方式拼进 `Set`。

### 11.1 缓冲布局

| 项 | 值 |
|---|---|
| 缓冲 | 解码器级块的 `GlobalModel` 段，2048 字节（1.3 节） |
| 每参考 | 32 字节，参考 0～6 依次是 LAST、LAST2、LAST3、GOLDEN、BWDREF、ALTREF2、ALTREF |
| 参数次序 | `wmmat[0]`、`wmmat[1]`、`wmmat[3]`、`wmmat[2]`、`wmmat[4]`、`wmmat[5]`，各 4 字节有符号 |
| shear | `alpha`、`beta`、`gamma`、`delta`，各 2 字节有符号，接在 24 字节之后 |
| 其余 | 七项之后到 2048 字节清 0 |

- 依据 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:13-16][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:588-617][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1421-1457]。
- 六个参数的次序与 DXVA 的 `wmmat` 下标不同：硬件把 `wmmat[3]` 放在第三项、`wmmat[2]` 放在第四项 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1431-1440]。
- `wmtype` 为 0（恒等）时本库按 AV1 规范第 5.9.24 节写单位矩阵 `{0, 0, 1 << 16, 0, 0, 1 << 16}`，不读 `wmmat`；其余方式照原样取 `wmmat[0..5]`，不做恒等覆写。`wminvalid` 为 1、参考被缩放、旋转缩放与仿射的 shear 越界这三类输入都不再改写码流给的 `wmtype`/`wmmat`（旧行为见 11.4 节的历史注）。规范先把七个参考的参数置成单位矩阵，只有 `is_global` 为 1 的参考才覆盖，帧内帧到此返回；恒等方式的参数因此按定义就是单位矩阵 [参考: ext-src/av1-spec/av1-spec.pdf:第 54 页]。前端对无效参考的填法不同：mesa 的 D3D12 前端先把 `frame_refs` 清 0、只在参考存在时拷 `wmmat` [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:471-492]，本项目的 Vulkan 前端在参考无效时把 `wmmat` 与 `wmtype` 填 0 [参考: mesa/src/panfrost/vulkan/panvk_video_av1.c:384-388]；MPP 与 FFmpeg 对七个参考无条件拷解析出的参数，帧内帧也是单位矩阵 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:258-266][参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:990-994][参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_av1.c:145-150]。恒等项仍按规范写成第 12～15、20～23 字节为 `00 00 01 00`、其余 24 字节为 0、四个 shear 为 0；其余方式原样落码流值。

### 11.2 shear 参数（规范 7.11.3.6）

`warpParams` 是 `wmmat[0..5]`，`WARPEDMODEL_PREC_BITS` 为 16，`WARP_PARAM_REDUCE_BITS` 为 6。算式：

| 项 | 算式 |
|---|---|
| `alpha0` | `Clip3(-32768, 32767, wmmat[2] - (1 << 16))` |
| `beta0` | `Clip3(-32768, 32767, wmmat[3])` |
| `divShift`、`divFactor` | resolve divisor（11.3 节），入参 `wmmat[2]` |
| `v` | `wmmat[4] << 16` |
| `gamma0` | `Clip3(-32768, 32767, Round2Signed(v × divFactor, divShift))` |
| `w` | `wmmat[3] × wmmat[4]` |
| `delta0` | `Clip3(-32768, 32767, wmmat[5] - Round2Signed(w × divFactor, divShift) - (1 << 16))` |
| `alpha` | `Round2Signed(alpha0, 6) << 6` |
| `beta` | `Round2Signed(beta0, 6) << 6` |
| `gamma` | `Round2Signed(gamma0, 6) << 6` |
| `delta` | `Round2Signed(delta0, 6) << 6` |

- `Round2Signed` 按规范 4.7：负数按绝对值取整后取反，即远离 0 取整。
- `wmmat[2]` 不大于 0 时 resolve divisor 没有定义：只跳过 shear 计算，四个参数写 0、`ShearValid` 为 0，运动方式与六个参数照码流直通，不做恒等覆写（与主线 `get_shear_params` 的早退相同）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:551-576]。`ShearValid` 只表示“是否算出了 shear 参数”，不表示模型可用；四个参数越出规范 5.9.24 的 `is_shear_params_valid` 范围时也照算出的值直写。
- 依据 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:542-576]。
- 例：`wmmat` 为 0、0、73728、4096、−4096、73728 时，`alpha` 8192、`beta` 4096、`gamma` −3648、`delta` 8448；`wmmat` 为 0、0、57344、−2048、3072、66560 时，四个参数是 −8192、−2048、3520、1152。单测按这两个例子核对。

### 11.3 Div_Lut 与 resolve divisor（规范 7.11.3.7）

- `Div_Lut` 有 257 项，第 i 项是 `round(2^14 × 256 / (256 + i))`，i 为 0～256。本库用算式生成，不抄表；首项 16384、第 2 项 16320、末项 8192，与规范的表逐项相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:91-116][参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:25-50]。
- resolve divisor：`n = FloorLog2(|d|)`、`e = |d| - (1 << n)`、`f = n > 8 ? Round2(e, n - 8) : e << (8 - n)`、`divShift = n + 14`、`divFactor = ±Div_Lut[f]`（d 为负时取负）。本段只在 `wmmat[2]` 大于 0 时调用，`d` 恒为正。
- `f` 的最大值是 256，落在 257 项的范围内。

### 11.4 运动方式（gm_mode）

| 寄存器 | 字段 | 值 |
|---|---|---|
| 184、185、186、187、188、257、262 | bit27～28 | `wmtype`：0 恒等、1 平移、2 旋转缩放、3 仿射；原样直通，不归零 |

- 七个寄存器与运动矢量投影段共用：bit0～8、9～17 是当前帧的双向距离，bit18～26 是第三组偏移，本段只按位或 bit27～28 [参考: mesa/src/rockchip/vcodec/vdpu981_regs.h:673-674][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2009-2022][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:851-857]。
- 方式原样照码流给的 `wmtype` 写；缓冲里的六个参数与四个 shear 也原样写（`wmtype` 为 0 的项按 11.1 节写规范单位矩阵）。`wminvalid`、参考被缩放、shear 越界这三类输入都不再触发“整项换恒等”的覆写。
  - DXVA 的 `wminvalid` 为 1：规范把这个参考的全局运动参数定义为无效，参考解码的 `allow_warp` 因 `invalid` 不用它 [参考: ext-src/libaom/av1/common/reconinter.c:33-52]；本段不改写码流值，是否采用由前端与参考帧状态决定。MPP 的 `set_current_global_motion_params` 会在解析侧整项换 `default_warp_params` [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:291-305]，与本库的直通口径不同。
  - 旋转缩放与仿射的 shear 越界：规范 5.9.24 的 `is_shear_params_valid` 判 `4|alpha| + 7|beta|` 与 `4|gamma| + 4|delta|` 是否都小于 `2^16`；不成立时主线把该参考的 `invalid` 置 1、`allow_warp` 不用它 [参考: ext-src/libaom/av1/decoder/decodeframe.c:4453-4470]。本段只照算出的四个参数写，`ShearValid` 仍按 11.2 节只表示“算出了 shear”。主线 `rockchip_vpu981_hw_av1_dec.c` 同样只照抄 V4L2 的 `type`、不做归一 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2009-2022]。
  - 参考与本帧尺寸不同（规范 5.9.8 的 `is_scaled`）：前端可能在 `frame_refs[].width` 填参考放大后的宽（RefUpscaledWidth）、`height` 填 RefFrameHeight。主线 `allow_warp` 的第一条就是 `av1_is_scaled(sf)` 为真即返回 0 [参考: ext-src/libaom/av1/common/reconinter.c:40]；MPP 对 `ref_uses_scaling` 的参考在解析侧写恒等 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:299-305]。本段不读宽高、不覆写，参数照码流直通。
- 历史注：曾有一版把上述三类输入整项改成恒等（缓冲写单位矩阵、寄存器写方式 0），该行为已回退；本库现在与 Linux 主线的直通一致。
- 平移不看 shear，照 `wmtype` 写 1；恒等写 0，参数按 11.1 节写单位矩阵。
- 帧内帧的全局运动按规范不参与预测；本段不另判帧类型，按 `frame_refs` 的 `wmtype` 写（帧内帧前端填 0，落到上面的恒等），恒等项按 11.1 节写单位矩阵 [推断]。

### 11.5 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `Pp`、`GlobalModel` 或 `Set` 为空 | `pp`、`global_model` 或 `set` |

`Err.Value` 是 0；`vcodec_av1_gm_reason_name(Code)` 给短名，未知码返回 `"?"`。返回原因码时 `Out` 清 0、缓冲不动。

`VCODEC_AV1_GM`：`WmType[7]`、`WmMat[7][6]`（硬件次序）是写进缓冲和寄存器的值（`wmtype` 与 `wmmat` 直通，`wmtype` 为 0 时是规范单位矩阵）、`Alpha[7]`、`Beta[7]`、`Gamma[7]`、`Delta[7]`、`ShearValid[7]`（`Mat[2]` 大于 0、算出了 shear 参数时为 1；它不表示模型可用）。

## 12. 胶片颗粒

`vcodec_av1_fg_blocks(Pp, Out, Err)` 每帧调一次：按 `DXVA_PicParams_AV1` 的 `film_grain` 与 `bitdepth` 生成三块颗粒（亮度 64 × 64、Cb 与 Cr 各 32 × 32）。`vcodec_av1_fg_params(Pp, FilmGrain, Dec, DecAddr, Set, Out, Err)` 在它之上生成三张 scaling LUT，按硬件布局把 LUT 与颗粒块打包进颗粒缓冲，并把颗粒的字段拼进寄存器写表。算式按规范 7.18.3.2～7.18.3.5 自写，高斯序列从 mesa 的 `ac_vcn_av1_default.h`（MIT）导入，见 `vcodec_av1_fg_data.c`。

### 12.1 高斯序列与随机数

| 项 | 值 |
|---|---|
| 高斯序列 | 2048 项，零均值、标准差约 512，取值裁剪到 -2048～2047 并取 4 的倍数；与规范的附加表逐项相同 |
| 随机数 | 11 位，下标 0～2047 |
| 亮度种子 | `grain_seed` |
| Cb 种子 | `grain_seed ^ 0xb524` |
| Cr 种子 | `grain_seed ^ 0x49d8` |

规范 7.18.3.2 的 `get_random_number`：

```
bit = ((r >> 0) ^ (r >> 1) ^ (r >> 3) ^ (r >> 12)) & 1
r = (r >> 1) | (bit << 15)
返回 (r >> (16 - bits)) & ((1 << bits) - 1)
```

- 寄存器先推进一格再取值，`vcodec_av1_fg_random` 按这个次序实现；`bits` 取 1～16，颗粒块只用 11 位。
- 例：种子 0x0001 推进一次是 0x8000，取 11 位是 1024；种子 0 的寄存器恒为 0，取到的都是第 0 项 56。
- 依据 [参考: ext-src/av1-spec/av1-spec.pdf:第 338～339 页][参考: ext-src/av1-spec/av1-spec.pdf:第 411～414 页][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_filmgrain.c:207-230][参考: mesa/src/amd/common/ac_vcn_dec.c:414-425]。

### 12.2 白噪声与颗粒范围

| 项 | 算式 |
|---|---|
| 移位量 | `shift = 12 - bitdepth + grain_scale_shift` |
| 亮度块 | 82 宽 73 高，每项 `Round2(g, shift)` |
| 色度块 | 44 宽 38 高，每项 `Round2(g, shift)` |
| 颗粒中心 | `GrainCenter = 128 << (bitdepth - 8)` |
| 颗粒范围 | `GrainMin = -GrainCenter`、`GrainMax = (256 << (bitdepth - 8)) - 1 - GrainCenter` |

- `Round2(x, n)` 按规范 4.7 是 `(x + (1 << (n - 1))) >> n`，负数向下取整。8 位时移位量是 4～7，10 位时是 2～5。
- 颗粒范围：8 位 -128～127，10 位 -512～511。
- `num_y_points` 为 0 时亮度块整块 0，不取随机数；`num_cb_points` 为 0 且 `chroma_scaling_from_luma` 为 0 时 Cb 块整块 0，Cr 同理。
- 依据 [参考: ext-src/av1-spec/av1-spec.pdf:第 339～341 页][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_filmgrain.c:243-343][参考: mesa/src/amd/common/ac_vcn_dec.c:466-537]。

### 12.3 自回归滤波

亮度从 (3, 3) 到 (72, 78)、色度从 (3, 3) 到 (37, 40) 逐点做：

```
s = 0，pos = 0
对 deltaRow = -ar_coeff_lag～0、deltaCol = -ar_coeff_lag～ar_coeff_lag：
    (0, 0) 跳过；色度在这一格加亮度项
    c = ar_coeffs_*[pos] - 128
    s += 块[y + deltaRow][x + deltaCol] × c
    pos++
块[y][x] = Clip3(GrainMin, GrainMax, 块[y][x] + Round2(s, ar_coeff_shift))
```

- 系数是 DXVA 的 `ar_coeffs_y`、`ar_coeffs_cb`、`ar_coeffs_cr`，存的是加 128 的值；`ar_coeff_shift = ar_coeff_shift_minus6 + 6`，即 6～9。
- 邻点个数：`ar_coeff_lag` 为 0、1、2、3 时亮度是 0、4、12、24 个，色度多一个亮度项，是 1、5、13、25 个。
- 色度的亮度项在 `num_y_points` 不为 0 时加：取列 `2 × (x - 3) + 3`、行 `2 × (y - 3) + 3` 处的 2 × 2 个亮度样本，`Round2(和, 2)` 后乘该位置的系数。4:2:0 的两个下采样参数都是 1。
- 未用的平面不做滤波、保持 0：规范不读这两块，主线也保持 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_filmgrain.c:387-398]。
- 依据 [参考: ext-src/av1-spec/av1-spec.pdf:第 339～342 页][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_filmgrain.c:263-398][参考: mesa/src/amd/common/ac_vcn_dec.c:493-571]。
- 例（8 位、种子 0、`ar_coeff_lag` 1、左邻的系数 64）：白噪声全是 `Round2(56, 4) = 4`，滤波是 `L[y][x] = 4 + L[y][x-1]`，从第 2 列的 4 起每列加 4，到第 33 列得 128 被裁剪成 127。

### 12.4 裁剪

- 硬件缓冲里的两块是整块中间的部分：亮度从 (9, 9) 取 64 × 64，色度从 (6, 6) 取 32 × 32 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1451-1464]。
- 规范 7.18.3.5 加噪声时从整块取一窗：亮度取 34 × 34、色度取 17 × 17，亮度起点是 `9 + 2 × offsetX`、色度是 `6 + offsetX`，offset 取 0～15；用到的区域正是从 (9, 9) 起的 64 × 64 与从 (6, 6) 起的 32 × 32 [参考: ext-src/av1-spec/av1-spec.pdf:第 344～345 页]。

### 12.5 scaling LUT

`vcodec_av1_fg_params` 按规范 7.18.3.4 生成三张 256 项的 scaling LUT（亮度、Cb、Cr），每项一个字节：

```
if num_points == 0: 整张表 0
for x = 0 .. point[0].value - 1: lut[x] = point[0].scaling
for i = 0 .. num_points - 2:
    delta_y = point[i+1].scaling - point[i].scaling
    delta_x = point[i+1].value - point[i].value
    delta = delta_y * ((65536 + (delta_x >> 1)) / delta_x)
    for x = 0 .. delta_x - 1:
        lut[point[i].value + x] = point[i].scaling + ((x * delta + 32768) >> 16)
for x = point[last].value .. 255: lut[x] = point[last].scaling
```

- 点是 DXVA 的 `scaling_points_y[14][2]`、`scaling_points_cb[10][2]`、`scaling_points_cr[10][2]`：`[i][0]` 是取值、`[i][1]` 是缩放值 [SDK: um\dxva.h:1773-1778][参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:591-603]。
- 三个点数按数组的第一维设上限：`num_y_points` 不大于 14，`num_cb_points` 与 `num_cr_points` 不大于 10。超过时 `vcodec_av1_fg_params` 返回原因码 `POINTS`，`Err.Field` 写 `num_y_points`、`num_cb_points` 或 `num_cr_points`，`Err.Value` 写取值，不读 `scaling_points_*` [SDK: um\dxva.h:1773-1778]。
- `chroma_scaling_from_luma` 为 1 时 Cb 与 Cr 的表直接复制亮度表：规范 7.18.3.4 的 `get_x` 与 `get_y` 对两个色度平面都取亮度的点 [参考: ext-src/av1-spec/av1-spec.pdf:第 343～344 页]。
- 首点之前的一段取首点的缩放值。主线 `rockchip_vpu981_hw_av1_dec.c` 少了这一段（表在分配时清零，首点的取值不为 0 时开头一段是 0），MPP 与规范相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1288-1310][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1662-1663]。
- 点值不是递增的（DXVA 的坏数据）时跳过该段，写表不越界；有效输入不受影响。
- 依据 [参考: ext-src/av1-spec/av1-spec.pdf:第 342～344 页][参考: mesa/src/amd/common/ac_vcn_dec.c:427-451]。

### 12.6 颗粒缓冲的打包

`vcodec_av1_fg_params` 把三张 scaling LUT 与两块颗粒块按硬件布局写进 `FilmGrain` 缓冲（`VCODEC_AV1_FILM_GRAIN_SIZE` = 14,336 字节）：

| 段 | 偏移（字节） | 大小（字节） | 内容 |
|---|---|---|---|
| 亮度 LUT | 0 | 256 | 每项一个字节 |
| Cb LUT | 256 | 256 | 每项一个字节 |
| Cr LUT | 512 | 256 | 每项一个字节 |
| 亮度块 | 768 | 8,192 | 64 × 64 个有符号 16 位，小端 |
| 色度块 | 8,960 | 4,096 | 32 行 × 32 列，每列 Cb、Cr 各一个 16 位，交错 |
| 清 0 | 13,056 | 1,280 | 到缓冲末尾 |

- 亮度块从整块的 (9, 9) 取 64 × 64，色度块从 (6, 6) 取 32 × 32 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1451-1464]。
- 色度块每行 64 个 16 位：第 2j 个是 Cb 的第 j 列、第 2j+1 个是 Cr 的第 j 列 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1457-1464]。
- 偏移与大小同主线的 `struct rockchip_av1_film_grain`（三张 LUT 各 256 字节、`cropped_luma_grain_block[4096]`、`cropped_chroma_grain_block[2048]`）[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:83-89]；MPP 的 `AV1FilmGrainMemory` 相同 [参考: ext-src/rockchip-mpp/mpp/common/av1d_common.h:318-324]。
- 限制：缓冲按 2048 取整到 14,336 字节，硬件只读前 13,056 字节；末尾清 0 是为了缓冲内容确定。

### 12.7 颗粒寄存器与地址

`vcodec_av1_fg_params` 把颗粒字段拼进 `Set`，只按位或：

| 寄存器 | 位 | 字段 | 取值 |
|---|---|---|---|
| 7 | 7 | 施加颗粒 | `apply_grain` |
| 7 | 8 | 亮度点数非 0 | `num_y_points > 0` |
| 7 | 9 | Cb 点数非 0 | `num_cb_points > 0` |
| 7 | 10 | Cr 点数非 0 | `num_cr_points > 0` |
| 7 | 11 | 重叠 | `overlap_flag` |
| 7 | 12 | 裁剪到受限范围 | `clip_to_restricted_range` |
| 7 | 13 | 从亮度缩放 | `chroma_scaling_from_luma` |
| 7 | 14～29 | 随机种子 | `grain_seed` |
| 8 | 0～3 | 缩放移位 | `scaling_shift_minus8 + 8` |
| 28 | 0～8 | Cb 偏移 | `cb_offset - 256`（9 位补码） |
| 28 | 9～16 | Cb 的亮度乘数 | `cb_luma_mult - 128`（8 位补码） |
| 28 | 17～24 | Cb 乘数 | `cb_mult - 128` |
| 29 | 0～8 | Cr 偏移 | `cr_offset - 256` |
| 29 | 9～16 | Cr 的亮度乘数 | `cr_luma_mult - 128` |
| 29 | 17～24 | Cr 乘数 | `cr_mult - 128` |

- 字段的位与宽度按寄存器定义（`vdpu981_regs.h` 的 `VDPU981_GRAIN_*`），取值与写入次序与主线相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1332-1420][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1719-1745]。
- 地址寄存器 95 的低半是颗粒缓冲的 GPU 地址，高半 94 由内核写 0。本段在出参给出地址（解码器级块起点加颗粒段的块内偏移），入口把它写进低半并标地址标志 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1466][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1804-1805]。
- 位深（寄存器 8 的 bit4～7）由序列与帧头参数段写，黑白颗粒（寄存器 7 的 bit30）由帧头段写 0，本段不写这两位 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2096][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2104-2105]。
- `chroma_scaling_from_luma` 为 1 时两个乘数与偏移写 0、两个亮度乘数写 64（寄存器 28、29 的低 25 位都是 `0x8000`），与 MPP 相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1728-1735]；码流里没有这六项，DXVA 里的值不读。规范此时令 `merged = averageLuma` [参考: ext-src/av1-spec/av1-spec.pdf:第 347 页]，硬件却不看 bit13，照寄存器算 `((平均亮度 × 亮度乘数 + 色度 × 乘数) >> 6) + 偏移` 作 LUT 下标，只有 0/64/0 等于平均亮度。主线写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1384-1391]，下标恒为 0。开发板实测（驱动包 `30.0.1205.615`）：六项写 0 时，Argon `test8625` 的两个 8 位关键帧与 `test24115` 第 6 帧（10 位）的输出，与"不带颗粒的参考帧按规范加颗粒、色度下标取 0"的模拟逐字节相同；按 0/64/0 模拟则与参考相同。亮度表只有一个点（表是常数）或画面亮度都在第一个点之下时两种写法输出相同，此前相符的 `test24115` 第 4、5 帧与 `test9228` 第 2 帧属于这种情形。
- `apply_grain` 为 0 时寄存器各字段写 0，颗粒缓冲一个字节也不写，出参的地址为 0。与主线相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1332-1350]。
- 施加颗粒（寄存器 7 的 bit7）与 MPP 不同：MPP 的 HAL 写其余颗粒字段，但给施加位赋值的一行被注释掉，施加位恒为 0，MPP 的输出不带颗粒 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1699-1716]。本库按 `apply_grain` 写，与主线相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1332-1350]；参照输出是 libaom 施加颗粒之后的 MD5（见 [design.md](design.md) 的"胶片颗粒的输入"一节）。

### 12.8 原因码与出参

- 出参 `VCODEC_AV1_FG_BLOCKS`：`Luma[64][64]`、`Cb[32][32]`、`Cr[32][32]`，都是有符号 16 位，单位是像素值；Cb 与 Cr 分开存，由 `vcodec_av1_fg_params` 交错打包。
- 出参 `VCODEC_AV1_FG`：`ApplyGrain`（是否施加颗粒）、`FilmGrainAddr`（缓冲的 GPU 地址，不施加时为 0）。
- 原因码：0 `OK`；1 `POINTER`，`Pp`、`FilmGrain`、`Dec` 或 `Set` 为空，`Err.Field` 为 `pp`、`film_grain`、`dec` 或 `set`（`vcodec_av1_fg_blocks` 只检查 `Pp` 与 `Out`）；2 `POINTS`，施加颗粒时 `num_y_points` 大于 14 或 `num_cb_points`、`num_cr_points` 大于 10，`Err.Field` 为对应字段名、`Err.Value` 为取值。`POINTER` 的 `Err.Value` 是 0；`vcodec_av1_fg_reason_name(Code)` 给短名，未知码返回 `"?"`。返回原因码时 `Out` 清 0、`Set` 与颗粒缓冲不动。
- 限制：整块与两张色度块在栈上，约 18 KiB。

## 13. 入口与写表

`vcodec_av1_build_ex(In, Out, Err)` 每帧调一次：核对不支持的取值，核对本帧装得下解码器级布局（13.2 节），按本帧核对后处理器输出，核对并补零码流，调跨帧推导与第 5～12 节的各段，写入口负责的寄存器，按可写表逐条发出写表条目，出表前按内核的规则核对一遍。写表是单元 2、格式 17。`In`、`Out` 与原因码见 `vcodec_av1.h` 的 `VCODEC_AV1_BUILD_IN`、`VCODEC_AV1_BUILD_OUT` 与 `VCODEC_AV1_BUILD_*`。

### 13.1 输入与出参

`VCODEC_AV1_BUILD_IN`：

| 字段 | 内容 |
|---|---|
| `Pp`、`Tiles`、`TileCount` | 标准 DXVA 的图像参数与这一帧的全部 tile；`TileCount` 等于 `tiles.cols × tiles.rows` |
| `StreamGpu`、`StreamCpu`、`StreamLength`、`StreamCapacity` | 码流缓冲的 GPU 地址、可写的 CPU 指针、载荷长度与容量 |
| `Surfaces` | 128 项的表面表；当前帧的三个地址由调用方在提交之前写进 `CurrPicTextureIndex` 项 |
| `OutputAddr`、`OutputStride`、`OutputHeightAligned`、`OutputFormat` | 后处理器输出的亮度地址与布局，与 `vcodec_av1_layout` 的同名参数相同 |
| `DecGpu`、`DecCpu` | 解码器级块的两处地址；全局运动、tile 信息与颗粒缓冲由入口写进 `DecCpu` 加布局的块内偏移 |
| `CdfInGpu`、`CdfOutGpu` | 每作业块两张 CDF 表的 GPU 地址；输入表的内容由调用方先用 `vcodec_av1_cdf_prepare` 组装 |
| `Priv` | 调用方给的写表缓冲，入口填满它 |
| `ResvStart`、`ResvSize` | 本进程的预留区，只用于本地核对 |
| `TimeoutThreshold` | 0 表示写固定周期数 `0xfffffff`（13.5 节）；非 0 时原样写，故障用例写 1 |
| `DecoderLayout` | 调用方建解码器时用 `vcodec_av1_layout` 算的布局（内部参考表面与解码器级块都按它分配），见 13.2 节；不能为 NULL（为 NULL 时按 `POINTER` 拒绝，`Err.Field` 是 `decoder_layout`） |

`VCODEC_AV1_BUILD_OUT`：

| 字段 | 内容 |
|---|---|
| `PrimaryRefTexture` | primary ref 的纹理号；用默认 CDF 时为 `VCODEC_AV1_INVALID_TEXTURE`（0xFF） |
| `DefaultCdf` | 1 表示本帧用默认 CDF：判定见下文的 `vcodec_av1_primary_ref_texture` |
| `MissingRefs` | 位 i 为 1 表示参考 i 缺失、已填当前帧 |
| `TileCount` | 本帧的 tile 数 |
| `TileSizeBytes` | 推导出的 tile 大小字段的字节数（6.3 节） |
| `ApplyGrain` | 1 表示本帧施加胶片颗粒 |

- `PrimaryRefTexture` 与 `DefaultCdf` 按 `vcodec_av1_primary_ref_texture(Pp, Surfaces)` 给出：`primary_ref_frame` 不小于 7、`frame_refs[primary_ref_frame].Index` 不在 0～7、该槽的纹理号不在 0～127、该表面 `Valid` 为 0（没有提交过或已作废）时用默认 CDF。调用方取 CDF 副本时用同一判定，两处结论一致。
- `Out` 可省（NULL），省时只写写表与辅助缓冲；`Err` 可省。
- 出错结构 `VCODEC_AV1_ERROR` 在 `Code`、`Field`、`Value` 之后另有 `Reg` 与 `SubCode`：原因码是 `WTAB` 时，`Reg` 是出错条目的寄存器偏移（头的字段出错时为 0），`SubCode` 是写表核对层的原因码（`VCODEC_WTAB_REJ_*`，例如地址落在预留区为 `IOVA_RESV`）；入口开始时把两者清 0，其它原因码不写这两项。命名与 H.264、HEVC、VP9 出错结构的同名成员相同。
- 入口不分配内存、不写日志、没有全局可写状态；跨帧状态只在调用方给的表面表与 CDF 副本里。

### 13.2 解码器级布局、后处理器输出与码流

调用方在建解码器时按解码器的宽、高、位深与最大 tile 列数算一份布局，内部参考表面与解码器级块都按它分配，表面表的色度与 mv 地址也按它的偏移填。入口的做法：

- 核对本帧放大后的宽（`width`）、高、位深与 `tiles.cols` 都不超过它的 `Width`、`Height`、`BitDepth` 与 `TileCols`，超出时按 `DECODER` 拒绝，`Err.Field` 是 `width`、`height`、`bitdepth` 或 `tiles.cols`，`Value` 是本帧的取值。编码宽不大于放大后的宽，上界随之满足；编码宽与高的下界 64 照布局的规则核对（`LAYOUT`，字段 `coded_width` 或 `height`）。解码器级块各段的偏移都取这份布局，入口不另算。
- 按本帧的放大宽与高调用 `vcodec_av1_pp_layout` 核对后处理器输出（1.2 节），不合格时按 `LAYOUT` 拒绝：后处理器按放大宽写出，行距按编码宽核对会偏松。
- MPP 同样按序列的最大尺寸分配参考表面，不按每帧的尺寸 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1811-1817]。

码流：

- `StreamSize = vcodec_av1_stream_size(StreamLength) = align(StreamLength, 16)`（1.5 节）；`StreamCapacity` 小于它时按 `STREAM_CAP` 拒绝。
- `StreamCpu` 的 `StreamLength` 到 `StreamSize` 之间的字节清 0；补齐的字节让硬件读到的最后一个 16 字节单位完整且全 0。
- 首 tile 的偏移由 tile 段核对（6.5 节）；码流地址取 `StreamGpu + StreamOffset`，`StreamOffset` 是首 tile 偏移按 16 向下取整（6.4 节）。
- 依据：主线把缓冲容量写 `strm_buffer_len`、载荷长度写 `stream_len`、起始偏移写 0，地址取 `src_dma + offset` [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2158-2183]。

### 13.3 入口负责的寄存器

| 寄存器 | 字段 | 值 | 依据 |
|---|---|---|---|
| 6 | 码流载荷长度 | `StreamLength` | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2171-2180] |
| 258 | 缓冲长度 | `StreamSize` | 同上 |
| 259 | 起始偏移 | 0 | 同上 |
| 318 | 扩展超时的周期数与覆盖位 | 13.5 节 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:417-421] |
| 319 | 普通超时的周期数与覆盖位 | 13.5 节 | 同上 |

- 起始位（寄存器 5 的 bit25～31）由 tile 段写（6.4 节），入口不重复写。
- 入口不写 `swreg0`（产品号）、`swreg1`（启动与中断状态）与 64 位地址的高半：内核在启动序列写这些偏移。也不写 cache 与 afbc 段。
- 其余寄存器的固定值与各段的分工见第 5～12 节。

### 13.4 写表与地址标志

写表覆盖单元 2 可写表的全部 218 个偏移，按偏移升序、每个偏移一条，值可以为 0。可写表是 MPP 寄存器结构中具名、号不大于 394 的寄存器，去掉 `swreg0`、`swreg1` 与 64 位地址的高半。库里只有 `vcodec_wtab.c` 的一份：入口经 `vcodec_wtab_vdpu981_writable` 按序遍历它，本地核对也用它（[公共层接口](../common/reference.md) 第 2 节），条数与内核的作业校验相同。

带地址标志的只有本帧用到的低半地址寄存器：

| 组 | 寄存器（低半） | 何时标 |
|---|---|---|
| 当前帧的亮度、色度、mv | 65、99、133 | 总是 |
| 全局运动、CDEF、超分辨率、环路恢复的列缓冲 | 83、85、89、91 | 总是 |
| tile 信息、码流、CDF 输出、CDF 输入 | 167、169、171、173 | 总是 |
| 两块 MC 同步 | 175、177（同一块） | 总是 |
| 去块数据、去块控制 | 179、183 | 总是 |
| 后处理器输出的亮度、色度 | 326、328 | 总是 |
| 段图读地址 | 81 | 分段启用且 `primary_ref_frame` 不是 7；primary ref 的网格与本帧不同时取全 0 段图区（7.2 节） |
| 颗粒缓冲 | 95 | `apply_grain` 为 1 |
| 参考 i 的亮度、色度、mv（i 0～6） | 67 + 2i、101 + 2i、135 + 2i | 帧间帧与帧内块复制 |

- 地址条数：帧内帧（KEY、INTRA_ONLY，且不是帧内块复制）17 条，帧间帧与帧内块复制 38 条；再加段图与颗粒各至多 1 条，最多 40 条。
- 帧内帧不用参考：七个参考地址填的是当前帧（9.4 节），按普通值写、不标地址标志，因此没有 0 地址。
- 帧间帧的缺失参考也填当前帧，但硬件会读这七个寄存器，故仍然标地址标志。
- 其余地址寄存器（左列缓冲 87、93、97、115、117 与 tile 方式输出的基址）本帧不用，写普通值 0。
- 地址不小于写表核对的上界 `VCODEC_WTAB_IOVA_LIMIT`（`0xFFE00000`）时按 `ADDR` 拒绝：写表只存低半，高半由内核写 0，超过 32 位的地址会被静默截断；最上面 2 MiB 留给以后的 SRAM 行缓冲。
- 依据：地址表与主线一致 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:454-475]；内核的作业校验只接受可写表里的偏移 [参考: driver/video_calc.h:3494-3512]，标了地址的还须落在地址表里 [参考: driver/video_calc.h:3544-3557]；两张表见 [参考: driver/video_calc.h:3264-3312]。

### 13.5 超时

`TimeoutThreshold` 为 0 时，两个超时寄存器写固定周期数，不按像素数分档：

| 寄存器 | 周期字段（bit0～30） | 覆盖位（bit31） | 寄存器值 |
|---|---|---|---|
| 318（0x4F8，扩展超时） | `0xfffffff` | 1 | `0x8fffffff` |
| 319（0x4FC，普通超时） | `0xfffffff` | 1 | `0x8fffffff` |

- `TimeoutThreshold` 非 0 时，两个寄存器的周期字段原样写它，覆盖位仍为 1；故障用例写 1，寄存器值为 `0x80000001`。超过 31 位的值截成低 31 位，例如 `0xffffffff` 写成 `0x7fffffff`，寄存器值为 `0xffffffff`。
- VDPU381 的超时分档函数 `vdpu381_timeout_threshold`（[公共层参考](../common/reference.md)第 1.1 节）只用于 H.264、HEVC 与 VP9，AV1 不调用。
- 依据：主线的 VDPU981 给 `av1_ext_timeout_cycles` 与 `av1_timeout_cycles` 写 `0xfffffff`，给 `av1_ext_timeout_override_e` 与 `av1_timeout_override_e` 写 1 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2261-2264]；MPP 给 `swreg318.sw_ext_timeout_cycles` 与 `swreg319.sw_timeout_cycles` 写 `0xfffffff`，两个 `override_e` 写 1 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2146-2149]。字段位置：周期数是低 31 位，覆盖位是 bit31 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_regs.h:417-421]。

### 13.6 原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `In`、`Pp`、`Priv`、`Surfaces`、`Tiles`、`StreamCpu` 或 `DecCpu` 为空 | `in`、`pp`、`priv`、`surfaces`、`tiles`、`stream.cpu`、`dec.cpu` |
| 2 | `ADDR` | 码流、解码器级块、两张 CDF 表或当前帧的亮度、色度、mv 的 GPU 地址为 0，或某个地址不小于 `0xFFE00000` | `stream.gpu`、`dec.gpu`、`cdf_in.gpu`、`cdf_out.gpu`、`surface.luma_addr`、`surface.chroma_addr`、`surface.mv_addr` 等 |
| 3 | `PROFILE` | `seq_profile` 不是 0 | `seq_profile` |
| 4 | `BIT_DEPTH` | `bitdepth` 不是 8 与 10 | `bitdepth` |
| 5 | `CHROMA` | `mono_chrome` 为 1，或 `subsampling_x`、`subsampling_y` 不全是 1 | `mono_chrome`、`subsampling_x`、`subsampling_y` |
| 6 | `CUR_PIC` | `CurrPicTextureIndex` 为 0xFF 或不小于 128 | `CurrPicTextureIndex` |
| 7 | `SUPER_RES` | `superres_denom` 不在 8～16 | `superres_denom` |
| 8 | `LAYOUT` | 布局拒绝：尺寸、位深、tile 列数、输出格式、行距（按放大宽核对）或对齐高度 | 布局的字段名，或 `coded_width` |
| 9 | `STREAM_CAP` | 补齐后的长度超过 `StreamCapacity` | `stream.capacity` |
| 10 | `STATE` | 跨帧推导拒绝 | 该段的字段名 |
| 11 | `FRAME` | 序列与帧头段拒绝 | 该段的字段名 |
| 12 | `TILE` | tile 段拒绝：个数、次序、覆盖范围、上下文号、`anchor_frame` | 该段的字段名 |
| 13 | `FILTER` | 分段与环路滤波段拒绝 | 该段的字段名 |
| 14 | `CDEF_LR` | CDEF 与 LR 段拒绝：环路恢复的单位越界 | 该段的字段名 |
| 15 | `REFS` | 参考帧段拒绝：缩放值装不下等 | 该段的字段名 |
| 16 | `MFMV` | 运动矢量投影段拒绝 | 该段的字段名 |
| 17 | `GM` | 全局运动段拒绝 | 该段的字段名 |
| 18 | `FG` | 胶片颗粒段拒绝：点数超过数组上限 | 该段的字段名 |
| 19 | `PP` | 后处理器输出段拒绝：输出地址为 0、格式不在范围 | 该段的字段名 |
| 20 | `WTAB` | 写表本地核对不通过 | 核对结果的字段名；`vcodec_av1_build_ex` 另给 `Reg` 与 `SubCode`（13.1 节） |
| 21 | `DECODER` | 本帧的放大宽、高、位深或 `tiles.cols` 超过 `DecoderLayout` | `width`、`height`、`bitdepth` 或 `tiles.cols` |

- `Err.Value` 是字段的取值；`vcodec_av1_build_reason_name(Code)` 给短名，未知码返回 `"?"`。
- 当前帧的三个地址由入口无条件核对，为 0 时按 `ADDR` 拒绝：帧间帧的七个参考全部有效时，参考帧段不会把当前帧的地址回填给任何参考；若不在入口无条件核对，调用方没填当前帧地址（0）时，写表仍会以地址标志把 0 写进 65、99、133。
- 判断次序：指针、不支持的取值、地址（含当前帧的三个地址）、解码器级布局（或按本帧另算的布局）、后处理器输出、码流容量、跨帧推导、各段、写表核对。
- 返回原因码时写表与辅助缓冲可能已部分写入，调用方不提交；表面表与 CDF 副本不变。
- 本地核对用 `vcodec_wtab_finish`，规则、次序与原因码与内核的作业校验相同（见 [公共层接口](../common/reference.md) 第 2 节）。

