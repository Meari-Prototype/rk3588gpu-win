# VP9 的接口

本文件写 VP9 解码寄存器库的缓冲布局、写表五段的逐项内容、导入的概率表、缺省概率表的布局与差分表的布局，以及入口的流程、条数、超时分档与原因码。设计理由见 [design.md](design.md)。

## 1. 缓冲布局

`vcodec_vp9_layout(Width, Height, BitDepth, Stride, HeightAligned, StreamLength, &Layout, &Err)` 算 VP9 的五类缓冲与码流的长度，调用方按这些数分配 [参考: mesa 的 src/rockchip/vcodec/vcodec_vp9_layout.c:71-146]。`Width`、`Height` 是图像的像素尺寸；`BitDepth` 取 8（profile 0）或 10（profile 2）；`Stride` 是调用方按表面或纹理自己的布局给的行距（字节），`HeightAligned` 是按 64 行对齐后的高度，本函数核对这两项而不计算；`StreamLength` 是这一帧码流的字节数。出错时返回原因码，`Err` 给出字段名与取值；`Layout` 可省（NULL），省时只做参数核对。

尺寸界：宽 64～8192、高 64～4352（VP9 的 8K），超出写原因拒绝。

拒绝的原因码与出参：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `SIZE_MIN` | 宽或高小于 64 | `width` 或 `height` |
| 2 | `SIZE_MAX` | 宽超过 8192 或高超过 4352 | `width` 或 `height` |
| 3 | `BIT_DEPTH` | 位深不是 8 或 10 | `bit_depth` |
| 4 | `STRIDE` | 行距不是 16 的倍数，或行距 / 16 超过 `0xFFFF`（reg018、reg019 的字段宽 16 位） | `stride` |
| 5 | `STRIDE_SMALL` | 行距小于 `align(字节宽, 64)` | `stride` |
| 6 | `HEIGHT_ALIGN` | 对齐高度不是 64 的倍数，或 `行距 × 对齐高度 / 16` 不小于 `2^28`（reg020 的字段宽 28 位） | `aligned_height` |
| 7 | `HEIGHT_SMALL` | 对齐高度小于 `align(高, 64)` | `aligned_height` |

`Err.Value` 是该字段的取值。判定的先后：宽的下限与上限、高的下限与上限、位深、行距的两判、对齐高度的两判、亮度平面的上界。行距与对齐高度的核对由公共的 `vcodec_layout_surface`（对齐步长 64）完成，见 [common/reference.md](../common/reference.md) 第 3.1 节。

### 1.1 输出表面

| 字段 | 算法 | 用途 |
|---|---|---|
| `ByteWidth` | 8 位为 `Width`；10 位为 `ceil(Width × 10 / 8)` | 亮度一行的字节数 |
| `Stride` | 调用方给的 `Stride`，须是 16 的倍数且不小于 `align(ByteWidth, 64)` | 行距（字节） |
| `StrideUnits` | `Stride / 16` | 写 reg018（亮度）与 reg019（色度） |
| `HeightAligned` | 调用方给的 `HeightAligned`，须是 64 的倍数且不小于 `align(Height, 64)` | 按 64 行对齐后的高度 |
| `YSize` | `Stride × HeightAligned` | 亮度平面大小 |
| `YSizeUnits` | `YSize / 16` | 写 reg020 |
| `ChromaOffset` | `YSize` | 色度起点，紧接亮度 |
| `ChromaSize` | `Stride × HeightAligned / 2` | 色度为 4:2:0，行数是亮度的一半 |
| `SurfaceSize` | `YSize + ChromaSize` | 整个表面 |

行距与亮度平面大小的寄存器值以 16 字节为单位，reg018、reg019 写行距 / 16，reg020 写亮度平面大小 / 16 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:644-648]。

10 位的输出是 RK 紧凑 10 位：像素间没有空隙，与 P010 不同 [参考: ext-src/rockchip-mpp/inc/mpp_frame.h:256-259]。一行是一条低位在前的位串，第 S 个样本占第 10 × S 到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本恰好 5 字节；亮度与色度两个平面排法相同，色度按 U、V 交替 [参考: ext-src/rockchip-mpp/utils/utils.c:77-90][参考: ext-src/rockchip-mpp/utils/utils.c:181-209]。开发板实测：160×90 的 profile 2 码流 10 个显示帧按这一排法拆出的每个样本与系统解码器的参照相同。MPP 的解析器把 profile 2 的 10 位排进 `MPP_FMT_YUV420SP_10BIT` 并按位深算每像素字节数 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:486-510]，本库的字节宽按 `ceil(宽 × 10 / 8)`。MPP 给输出表面自算行距与对齐高度。缺省走系统配置的一支：RK3588 上行距取 256 字节的奇数倍，对齐高度取 16 行 [参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:343-347][参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:378-383]。HAL 与解析器设的 256 字节奇数倍与 64 行对齐只在环境变量 `use_legacy_align` 打开时生效 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:247-248][参考: ext-src/rockchip-mpp/mpp/base/mpp_buf_slot.c:509]。本库的行距与对齐高度由调用方给（D3D11 的解码纹理与探针的表面各有自己的布局），核对 16 的倍数、`align(ByteWidth, 64)` 的下界与 64 行的对齐高度；对齐高度的要求比 MPP 的缺省严。reg018～020 与参考的 reg079～087 因此取调用方表面的布局，与 MPP 自己分配的表面不同：例如 352×240 的帧，两边的行距同为 768 字节，对齐高度本库是 256 行、MPP 是 240 行。

### 1.2 每帧 colmv

colmv 每帧一块。宽、高先各按 64 向上对齐；段宽 64、段高 64（超块），`head = ALIGN(段数宽, 16) × 段数高`，`payload = 段数宽 × 段数高 × 64 × 16`，`ColmvSize = ALIGN(head + payload, 128)`。段数宽 = `W64 / 64`，段数高 = `H64 / 64`。算式与 H.264 的压缩布局同形（公共函数 `vcodec_layout_colmv_size`，H.264 的段高是宏块行 16，VP9 是超块 64），MPP 的 VP9 以 `ctu_size` 64、压缩开调用同一个换算 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:198-220][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:380-386]。当前帧的地址写 reg131，上一帧的写 reg170（写表见第 2 节）。

### 1.3 上下文块

解码器级一块，装缺省概率表、四个帧上下文与一块全 0 段图区：缺省表在偏移 0，四个帧上下文依次在 8192、16384、24576、32768，每格 8192 字节（4864 字节的概率表按 4 KiB 向上取整）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:59-61][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:38-43][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:82-125]。全 0 段图区在偏移 40960（`VCODEC_VP9_ZERO_SEGMAP_OFFSET`），大小按尺寸上限 8192×4352 的一块段图算：128 × 68 个超块，每个 32 字节，共 278528 字节（`VCODEC_VP9_ZERO_SEGMAP_SIZE`，恰是 4 KiB 的倍数）。整块 319488 字节（`VCODEC_VP9_CTX_SIZE`），调用方按 `Layout.CtxSize` 分配；容量小于它时 `vcodec_vp9_ctx_init` 以 `SIZE` 拒绝，字段 `size`。`vcodec_vp9_ctx_init` 先把整块清 0，再按硬件布局写缺省表（第 4 节）；之后硬件只写四个帧上下文（reg172），全 0 段图区保持为 0，供帧内帧、容错帧与宽高变化的帧经 reg168 读作上一帧段图（规则与依据见 [design.md](design.md) 的"与过去独立的帧上的上一帧段图与上一帧 colmv"一节）。MPP 没有这一区，它的上下文块是 40960 字节。

### 1.4 段图块

解码器级两块轮换。每块装当前帧或上一帧的段图：每个 64×64 超块 32 字节（8×8 块，每块 4 位），即 `ALIGN(ceil(Width / 64) × ceil(Height / 64) × 32, 4096)` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:63-72]。8192×4352 时每块 278528 字节；MPP 按 8K 固定分配（`MAX_SEGMAP_SIZE` = 73728 × 4 字节）再取两块 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:63-72]，本库按实际尺寸算。轮换的条件与 reg168、reg169 的写法见第 2 节。

### 1.5 每帧块

每个在途作业一块。差分表在偏移 0，8192 字节；计数区在偏移 8192 起，16384 字节（`COUNT_SIZE` 13208 按 4 KiB 向上取整）；共 24576 字节。计数区由硬件写，CPU 不读 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:38-43][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:59-61]。差分表的布局见第 5 节；计数区的起点写 reg167（每帧块地址加 8192）。

### 1.6 行缓冲块

解码器级一块，十类与 H.264 同一次序、同一套系数：宽、高先各按 64 向上对齐，每类 `ALIGN(系数 × 维度, 64)` 依次排进一块。算式与系数表见[公共层的缓冲布局](../common/reference.md)第 3.3 节（公共函数 `vcodec_layout_rcb`，H.264 与 VP9 共用）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:44-74]。MPP 的 VP9 在基础系数之上另按位深与 tile 数细化每类的大小（`vp9d_refine_rcb_size`），细化值只用于 SRAM 的分配；本库不用 SRAM，按基础系数计算出的段排偏移即可 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:269-406]。

### 1.7 码流长度

`StreamSize = ALIGN(StreamLength, 16) + 0x80`。硬件从帧的第 0 字节自己解析非压缩头，reg016 写补齐后的长度，补齐的字节清 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:611-617]。

## 2. 写表的五段内容

入口每帧写五段的每个可写偏移，值可以为 0：公共 23 条、参数 49 条、地址 70 条、POC 高位 5 条、统计 17 条，共 164 条。内核自管的 `0x028`、`0x02C`、`0x380`、`0x41C`、`0x424`～`0x430` 不写（集合见 [common/reference.md](../common/reference.md) 第 4 节）[参考: mesa 的 src/rockchip/vcodec/vcodec_wtab.h:57-63]。内核只写条目里给出的偏移，上一个作业留在寄存器里的值不会被清掉；H.264 用过的 POC 高位段 reg200～204 由 VP9 全写 0 清残留。MPP 的 VP9 HAL 每帧先把整份寄存器组清 0 再写非零字段，本库每个偏移都写一条、条目不重复 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460]。字段的移位与宽度在 mesa 的 src/rockchip/vcodec/vdpu381_vp9_regs.h 与 vdpu381_regs.h。

### 2.1 公共段（寄存器 8～32，23 条）

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x020` | reg008 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x024` | reg009 | 2（VP9 的解码格式号，与内核的格式号 2 同号） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:610] |
| `0x030` | reg012 | `colmv_compress_en` 1、`wait_reset_en` 1，其余 0（FBC 关） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:608][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:797][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:643] |
| `0x034` | reg013 | `timeout_mode` 1；`cur_pic_is_idr` 为关键帧（`frame_type` 是 0） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:798][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:609] |
| `0x038`、`0x03C` | reg014、015 | 0（FBC 关；码流参数不用） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x040` | reg016 | 码流长度按 16 字节对齐再加 `0x80`（补齐的字节由库写 0，第 6.3 节） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:611-618] |
| `0x044` | reg017 | 0（片数上限，MPP 的 VP9 不设） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x048` | reg018 | 行距 / 16 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:644] |
| `0x04C` | reg019 | 行距 / 16（4:2:0 色度与亮度同行距） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:645] |
| `0x050` | reg020 | 对齐高度 × 行距 / 16（亮度平面大小） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:646] |
| `0x054`～`0x064` | reg021～025 | 0（错误处理、错误 ROI 与 CABAC 纠错，MPP 的 VP9 不设） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x068` | reg026 | `0x800FFFEF`：RK3588 的块门控 `0xfffef` 加寄存器配置门控（位 31） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:800-802] |
| `0x06C` | reg027 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x070` | reg028 | 位 0～2 写概率写下标（上下文号 + 1）、位 4～6 写读下标（读该上下文时为号 + 1，读缺省表时 0） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:584][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:589][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:600] |
| `0x074`～`0x07C` | reg029～031 | 0（缩放控制与缩放行距，VP9 的缩放在参数段） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x080` | reg032 | 超时阈值，按像素数分四档（第 6.4 节）；不用 MPP 的 `0x3ffff` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:803] |

### 2.2 参数段（寄存器 64～112，49 条）

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x100` | reg064 | 0：压缩头偏移，硬件从帧的第 0 字节自己解析非压缩头 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:671] |
| `0x104` | reg065 | 当前帧号（1～`0xffff` 循环；MPP 的解析器给帧号的范围相同，概率与段图的帧号字段是 16 位） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:491][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:329-333] |
| `0x108` | reg066 | 0（VP9 不用） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x10C`～`0x12B` | reg067～074 | 上一帧的段 feature：`abs_delta` 在 reg067 位 0；每段位 1～22 依次是量化使能与 9 位量化值、环路滤波使能与 7 位值、参考帧使能与 2 位号、跳过使能，掩码位 0～3 对应这四项。取值随调用方的 DXVA：libvpx 与 FFmpeg 在关键帧、帧内帧与容错帧把段 feature 清 0，MPP 的解析器不清（段关闭时只清段 0 的四个使能），容错码流上 MPP 写出更早一帧的 feature | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:748-757][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2822-2823][参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:424-430][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:675-683][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:680-688][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:808-813][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:759] |
| `0x12C` | reg075 | 低 14 位上一帧两套模式偏移（各 7 位，帧内帧写 0）；位 15 段图轮换；位 16 上一帧段使能（帧内帧清 0）；位 17 上一帧显示；位 18 帧内帧置 1、其余帧取上一帧帧内标志；位 19 上一帧与本帧尺寸相同。reg103 的上一帧帧内标志独立取状态，不随这里的帧内置位改变 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:469-484][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:762-778][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:541][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:543] |
| `0x130` | reg076 | 压缩头解出的变换模式（0～4）与参考方式（单、复合、选择为 0、1、2） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:760-761] |
| `0x134` | reg077 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x138` | reg078 | 帧长减去压缩头长度（`lasttile_size`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:779] |
| `0x13C`～`0x150` | reg079～084 | 三个参考的行距（亮度与色度各一格，/16），取参考表面自己的行距；无效参考保持 0（只回退地址） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:701-746] |
| `0x154`～`0x15C` | reg085～087 | 三个参考的亮度平面大小（行距 × 对齐高度，/16），无效参考保持 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:701-746] |
| `0x160`～`0x174` | reg088～093 | 三个参考的运动矢量缩放，横、竖各一个 16 位值；本库按 `(参考宽 << 14) / 宽`、`(参考高 << 14) / 高` 自算（标准 DXVA 没有 `mvscale`），只在帧间帧算并写、帧内帧写 0（帧内帧不核参考的尺寸界） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:782-790][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:647-660] |
| `0x178` | reg094 | 上一帧的四个参考环路滤波偏移（各 7 位补码），帧内帧写 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:762-767] |
| `0x17C`～`0x184` | reg095～097 | 三个参考的帧号，取参考表面最近一次解码的帧号；缺失参考写 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:496-514] |
| `0x188` | reg098 | colmv 的参考帧号（上一个显示帧的帧号，还没有时取本帧号） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:517-520] |
| `0x18C` | reg099 | 概率表的参考帧号：读该上下文时为它的帧号，读缺省表时 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:585][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:590] |
| `0x190` | reg100 | 段图的参考帧号：轮换帧写 0，其余写记下的帧号 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:522][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:538-540] |
| `0x194`、`0x198` | reg101、102 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x19C` | reg103 | 位 20～31 十二个开关：更新使能 1；刷新使能（非容错且非并行解码）；写回使能（刷新后的 `refresh_frame_context`）；帧内帧标志；变换刷新（非帧内且变换模式为逐块选择）；参考方式、单参考与复合参考刷新各 1；插值滤波刷新（非帧内且 `interp_filter` 为 4）；高精度运动矢量；上一帧帧内；系数刷新恒 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:469-484] |
| `0x1A0`、`0x1A4` | reg104、105 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x1A8`～`0x1BC` | reg106～111 | 三个参考的编码宽、高（DXVA 的 `ref_frame_coded_width/height`），无效参考保持 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:701-746] |
| `0x1C0` | reg112 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |

段参数 `DXVA_segmentation_VP9` 的四个标志位（`wSegmentInfoFlags` 的位 0～3：`enabled`、`update_map`、`temporal_update`、`abs_delta`）[SDK: um\dxva.h:1376-1391] 在本库里的用法：

- `enabled` 与 `update_map` 定 reg075 位 15 的段图轮换（两者都为 1 时轮换，见上表）；`enabled` 还进入 reg075 位 16 所用的跨帧段使能状态，`abs_delta` 存为下一帧 reg067 位 0 的上一帧值（见上表）。
- 本库不读 `temporal_update`，写表里没有由它决定的寄存器或表字节。段预测概率 `pred_probs` 由调用方给，库按原样写进差分表（第 5.2 节第 368 字节），不按 `temporal_update` 改写。MPP 在 RK3588 的 HAL（`hal_vp9d_vdpu34x.c`）同样不用这一位；只有 vdpu38x 一类按软件拼非压缩头的 HAL 把它写进头数据 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:2228,2299-2302][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu383.c:321-322]。
- `update_map` 为 0 的帧，各方填这一位的取法不同：
  - DXVA 规范的原文是 "update_map and temporal_update in stVP9Segments: Indicate whether tree_probs[] and pred_probs[] are to be updated by syntax elements in the frame or not." [参考: ext-src/ms-dxva-specs/DXVA_VPx.pdf 第 21 页（PDF 页码）]。按这句，本帧不更新段概率时这一位为 0。
  - FFmpeg 只在 `update_map` 为 1 时读 `temporal`，其余帧沿用上一次的值，段关闭时清 0 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:724-753]；填 DXVA 时原样放进 `wSegmentInfoFlags` 位 2 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_vp9.c:122-135]。
  - MPP 的解析器每帧清 `update_map`，不清 `temporal`，`update_map` 为 0 的帧沿用上一次的值 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:745-774][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1278]。
  - 探针 `vdecprobe_vp9.h` 每帧清零帧头，只在 `update_map` 为 1 时读 `temporal_update`，其余帧填 0；段预测与段树概率按跨帧值填，与 FFmpeg、MPP 给的值相同。
- 填法不同不影响写表：对照台在 `vp90-2-09-aq2`（107 帧，`update_map` 为 0 而上一次 `temporal_update` 为 1 的帧 87 帧）与 `vp90-2-15-segkey_adpq`（169 帧，这类帧 149 帧）上按 `-ours … -codec vp9 -v` 比较，末行分别是 `mem_tables=107 mem_equal=107 … unknown=0 … mem_unknown=0` 与 `mem_tables=169 mem_equal=169 … unknown=0 … mem_unknown=0`，寄存器与差分表两边相同。
- 内置 VP9 段（`vp9-conf-lf-deltas`、`vp9-conf-size-66x66`、`vp9-conf-10bit-yuv420`，共 54 帧）都不开段，探针改为沿用上一次的 `temporal_update` 时这 54 帧的 DXVA 不变，`-dump` 不变。

### 2.3 地址段（寄存器 128～197，70 条，44 条带地址标志）

带地址标志的恰是内核 VP9 地址寄存器集合的 44 个：reg128～142、160、162、164～172、180～197 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:105-123]。其余地址段偏移（reg143～159、161、163、173～179）写普通值 0。

| 偏移 | 寄存器 | 值 | 标志 | 依据 |
|---|---|---|---|---|
| `0x200`、`0x204` | reg128、129 | 码流起点（两处同值） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:656-657] |
| `0x208` | reg130 | 当前帧输出表面 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:655] |
| `0x20C` | reg131 | 当前帧 colmv | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:664] |
| `0x210` | reg132 | 0（MPP 的 VP9 不写本寄存器，保持整段清 0 的 0；本库同样带地址标志写 0） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x214`～`0x238` | reg133～142 | 行缓冲十类的起点，块地址加该类的块内偏移（算式见第 1.6 节） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:44-74] |
| `0x23C`～`0x27C` | reg143～159 | 0（保留） | 普通 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x280` | reg160 | 本帧差分表，每帧块的偏移 0 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:603] |
| `0x284` | reg161 | 0（SPS/PPS 格是 H.264 的段） | 普通 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x288` | reg162 | 读的概率表：上下文有效指上下文块加（号 + 1）× 8192，无效指上下文块偏移 0 的缺省表 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:577-591] |
| `0x28C` | reg163 | 0（初始参考表是 H.264 的段） | 普通 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x290`～`0x298` | reg164～166 | LAST、GOLDEN、ALTREF 的亮度地址；无效参考（帧号 127 或不在 `ref_frame_map`）填当前帧的，不填 0 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:672][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:736-745] |
| `0x29C` | reg167 | 本帧计数区，每帧块加 8192 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:659] |
| `0x2A0`、`0x2A4` | reg168、169 | 上一帧与本帧的段图块，两块按轮换标志对调（标志 1 时 reg168 用第 0 块、reg169 用第 1 块，标志 0 时相反）；物理块次序与 MPP 相反，两块对称，轮换关系相同。帧内帧、容错帧与宽高与上一帧不同的帧，reg168 改指上下文块加 40960 的全 0 段图区（与 MPP 不同，第 1.3 节），reg169 不变 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:524-531][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:1692-1697] |
| `0x2A8` | reg170 | 参考 colmv 地址。帧内帧与容错帧指本帧输出面自己的 colmv（与 Linux 主线相同，与 MPP 不同）；其余帧首次出表回退到当前帧，非帧内、非容错且上一帧显示时取最近一次输出的 colmv；隐藏帧不让该参考前进，当前输出另存供后续显示帧使用 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:649-669][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:646-653] |
| `0x2AC` | reg171 | 0（多核命令，MPP 的单核路径不写） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:793] |
| `0x2B0` | reg172 | 写回的概率表，恒为上下文块加（号 + 1）× 8192 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:598-600] |
| `0x2B4`～`0x2CC` | reg173～179 | 0（参考槽 3～15 的剩余位，VP9 不用；内核不把它们列为 VP9 的地址寄存器） | 普通 | [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:105-123] |
| `0x2D0` | reg180 | 0（缩放表是 H.264 的段；寄存器仍在内核的地址集合里，带标志写 0） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x2D4`～`0x2DC` | reg181～183 | 三个参考的 colmv 地址，无效参考填当前帧的 | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:742][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:744-745] |
| `0x2E0`～`0x310` | reg184～196 | 0（参考 colmv 槽 3～15，VP9 不用；带标志写 0） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |
| `0x314` | reg197 | 0（CABAC 表是 H.264 的段；带标志写 0） | 地址 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460] |

缺失参考与越界参考的判定与填法在跨帧决策里给出（缺失位图、越界位图、尺寸与缩放，见 [design.md](design.md) 的"参考与缩放"一节），地址段的填址在入口按两个位图之或落到当前帧。帧内帧同样查槽并按位图回退地址，参考的行距、平面大小与宽高照原样写，只不写缩放 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:672-747]。

### 2.4 POC 高位段与统计段

POC 高位段是寄存器 200～204，五条全写 0：这是 H.264 的段，VP9 不用，写 0 清掉上一个 H.264 作业留下的值（内核只写条目里的偏移，见第 2 节开头）。MPP 的 VP9 同样不写这五条 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460]。

统计段写 17 个可写偏移，与 H.264、HEVC、VP9 共用同一份（`vcodec_regs.c` 的 `vdpu381_write_stat`，取值与依据见 [common/reference.md](../common/reference.md) 第 1.1 节）：

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x400` | reg256 | `0xB`：`axi_perf_work_e`、`axi_perf_clr_e`、`axi_cnt_type` 各 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:183-185] |
| `0x404` | reg257 | 1：`addr_align_type` 为 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:187] |
| `0x408`、`0x40C`、`0x410`、`0x414`、`0x418` | reg258～262 | 0 | — |
| `0x420` | reg264 | 0 | — |
| `0x434` | reg269 | 0 | — |
| `0x438` | reg270 | `0x311300FF`：`bus2mc_buffer_qos_level` 255、`axi_rd_hurry_level` 3、`axi_wr_qos` 1、`axi_wr_hurry_level` 1、`axi_rd_qos` 3，按字段拼出 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:189-194][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:972-983] |
| `0x43C` | reg271 | 0（`wr_wait_cycle_qos`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:195] |
| `0x440`～`0x454` | reg272～277 | 0 | — |



## 3. 导入的概率表

库的概率表在 mesa 的 src/rockchip/vcodec/vcodec_vp9_probs.c，共 21 张、合计 3077 字节，值逐字节取自 libvpx（BSD-3 许可，标签 v1.17.0；本地路径 `ext-src/libvpx-vp9/`）的三份源文件，文件头保留 libvpx 的版权与许可原文和完整的 BSD-3 许可正文。表名冠以本库的前缀，行序、维数与取值都同原表。单测（`rkvcodec_vp9`）核对每张表的字节数与 CRC32（多项式 `0xEDB88320`），下表的 CRC32 就是单测的期望值。

| 表 | 维数（字节） | CRC32 | 内容 | 来源 |
|---|---|---|---|---|
| `vcodec_vp9_coef_probs_4x4` | `[2][2][6][6][3]`（432） | `0xCA584F26` | 4×4 变换的系数缺省表 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropy.c:370-533] |
| `vcodec_vp9_coef_probs_8x8` | 同形（432） | `0x8F958C5F` | 8×8 变换的系数缺省表 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropy.c:535-698] |
| `vcodec_vp9_coef_probs_16x16` | 同形（432） | `0xC4020131` | 16×16 变换的系数缺省表 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropy.c:700-863] |
| `vcodec_vp9_coef_probs_32x32` | 同形（432） | `0x73978971` | 32×32 变换的系数缺省表 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropy.c:865-1028] |
| `vcodec_vp9_kf_y_mode_probs` | `[10][10][9]`（900） | `0x3AF89697` | 关键帧的帧内 y 模式概率：上邻模式 × 左块模式 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:16-147] |
| `vcodec_vp9_kf_uv_mode_probs` | `[10][9]`（90） | `0x0914178D` | 关键帧的帧内 uv 模式概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:149-160] |
| `vcodec_vp9_kf_partition_probs` | `[16][3]`（48） | `0x352F8EFF` | 关键帧的分割概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:182-207] |
| `vcodec_vp9_y_mode_probs` | `[4][9]`（36） | `0x82DB1F28` | 帧内 y 模式的缺省概率，按块大小分组 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:162-167] |
| `vcodec_vp9_uv_mode_probs` | `[10][9]`（90） | `0xF2C4C54E` | 帧内 uv 模式的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:169-180] |
| `vcodec_vp9_partition_probs` | `[16][3]`（48） | `0xF1AD3E8D` | 分割的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:209-231] |
| `vcodec_vp9_inter_mode_probs` | `[7][3]`（21） | `0x5EEB9CDD` | 帧间模式的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:233-242] |
| `vcodec_vp9_intra_inter_probs` | `[4]`（4） | `0xC02A8299` | 帧内/帧间的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:266-268] |
| `vcodec_vp9_comp_inter_probs` | `[5]`（5） | `0x9AF25C2E` | 复合运动的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:270-272] |
| `vcodec_vp9_comp_ref_probs` | `[5]`（5） | `0xB41574E3` | 复合参考的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:274-275] |
| `vcodec_vp9_single_ref_probs` | `[5][2]`（10） | `0xA72C036F` | 单一参考的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:277-279] |
| `vcodec_vp9_interp_filter_probs` | `[4][2]`（8） | `0xC9B19042` | 插值滤波可切换时的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:315-321] |
| `vcodec_vp9_skip_probs` | `[3]`（3） | `0x23B19689` | skip 的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:313] |
| `vcodec_vp9_tx_probs_32x32` | `[2][3]`（6） | `0xE27C3AF3` | 32×32 变换块的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:281-286] |
| `vcodec_vp9_tx_probs_16x16` | `[2][2]`（4） | `0xB77F7F84` | 16×16 变换块的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:281-286] |
| `vcodec_vp9_tx_probs_8x8` | `[2]`（2） | `0xD89A9CE0` | 8×8 变换块的缺省概率 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:281-286] |
| `vcodec_vp9_mv_probs` | 结构（69） | `0xAAADBABA` | 运动矢量的缺省上下文：联合加垂直、水平两个分量 | [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymv.c:30-54] |

- 系数表第 0 频带在码流里只有 3 个上下文，第 3～5 个上下文写 0（mesa 的 `ac_vcn_vp9_default.h` 与 MPP 的 `vp9d_codec.c` 同形），补零计入字节数与 CRC32；变换三张表在 libvpx 是一个结构（32×32、16×16、8×8 依次），库里拆成三张表。
- 段概率没有缺省表，它是逐帧值：标准 DXVA 的 `DXVA_segmentation_VP9` 自带 `tree_probs[7]` 与 `pred_probs[3]` [SDK: um\dxva.h:1376-1391]；libvpx 对未更新位取 255 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1334-1358]；MPP 的缺省表把这两个槽写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1265-1271]。
- 导入时的核对：mesa 的 MIT 缺省表（`ac_vcn_vp9_default.h`，无关键帧三张表；系数表的第 0 频带补零由编译器完成）与 MPP `vp9d_codec.c` 的同名表逐字节一致；MPP 的 uv_mode 行序是 FFmpeg 的内部行序（v、h、dc、d45、d135、d117、d153、d63、d207、tm，CDC 源码里第 7、8 行的注释与实际值的次序相反），按行序换算后一致，MPP 的解析器写表前也按这个换算把 uv_mode 换回本表的行序 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1249-1271][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1419-1421]；关键帧三张表在 MPP 只在只有 Apache-2.0 的 `hal_vp9d_com.c` 里 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:839-988]，逐字节一致，只核对不复制。

## 4. 缺省概率表的布局

`vcodec_vp9_ctx_init(Cpu, Size, Err)` 把缺省概率表写进上下文块（第 1.3 节）的偏移 0，并把四个帧上下文清 0；解码器建立时与设备重建后各调一次，之后帧间帧的概率更新由硬件落在帧上下文里，缺省表本身不再变化 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460-467]。`Cpu` 是上下文块的 CPU 指针，`Size` 是块的容量（字节），小于 40960 时写原因拒绝；返回码与出参：`OK`（0，通过）、`POINTER`（1，`Cpu` 为空，`Err.Field` 为 `cpu`）、`SIZE`（2，容量不足，`Err.Field` 为 `size`，`Err.Value` 为传入值）。实现在 mesa 的 src/rockchip/vcodec/vcodec_vp9_ctx.c，段偏移常量 `VCODEC_VP9_DEF_*` 在同目录的 vcodec_vp9.h。

整表 4864 字节（`PROB_SIZE`）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:59-61]。表以 128 位（16 字节）为一行，各段的起点都在行界上；数据结束在偏移 2448，段间空隙、两个孤立的零字节（偏移 2336、2432）与表尾全部写 0，起点与行长都同 MPP 的缺省表写函数逐字节相同 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1236-1434]。段的偏移、长度与写入来源：

| 偏移 | 字节 | 内容 | 依据 |
|---|---|---|---|
| 0 | 48 | 分割概率，16 个上下文各 3 个树节点，8×8 块的 4 个上下文在前（第 3 节的 `vcodec_vp9_partition_probs`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1261-1263] |
| 48 | 3 | 段预测概率槽，写 0（无缺省值，见本节末） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1265-1266] |
| 51 | 7 | 段树概率槽，写 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1268-1269] |
| 58 | 3 | skip 概率，3 个上下文 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1271-1272] |
| 61 | 6 | 32×32 变换块概率，2 个上下文各 3 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1274-1276] |
| 67 | 4 | 16×16 变换块概率，2 个上下文各 2 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1278-1280] |
| 71 | 2 | 8×8 变换块概率，2 个上下文各 1 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1282-1283] |
| 73 | 4 | 帧内/帧间概率，4 个上下文；73 加 4 得 77，77～79 补齐到行界 80 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1285-1288] |
| 80 | 36 | 帧内 y 模式概率，4 个块组各 9 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1291-1293] |
| 116 | 5 | 复合运动概率，5 个上下文 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1295-1296] |
| 121 | 5 | 复合参考概率，5 个上下文 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1298-1299] |
| 126 | 10 | 单一参考概率，5 个上下文各 2 个位 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1301-1303] |
| 136 | 21 | 帧间模式概率，7 个上下文各 3 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1305-1307] |
| 157 | 8 | 插值滤波概率，4 个上下文各 2 个位；157 加 8 得 165，165～175 补齐到行界 176 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1310-1314] |
| 176 | 1024 | 系数帧内八块，每块 128 字节：变换 4×4→32×32 依次、块内先亮度后色度 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1318-1333] |
| 1200 | 1024 | 系数帧间八块，块次序同上行 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1334-1351] |
| 2224 | 27 | uv 模式概率第 0～2 行（dc、v、h），2251～2255 补齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1354-1357] |
| 2256 | 27 | uv 模式第 3～5 行（d45、d135、d117），2283～2287 补齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1359-1362] |
| 2288 | 27 | uv 模式第 6～8 行（d153、d207、d63），2315～2319 补齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1364-1367] |
| 2320 | 9 | uv 模式第 9 行（tm），2329～2335 补齐；偏移 2336 一行写一个零字节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1368-1374] |
| 2352 | 69 | 运动矢量：联合 3 个节点（2352）；符号（2355）；类别树（2357）；类别 0（2377）；高位逐位（2379）；类别 0 小数位（2399）；小数位（2411）；类别 0 高精度位（2417）；高精度位（2419）。除联合外每格两分量相邻（垂直在前），各 1、10、1、10、6、3、1、1 字节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1377-1412] |

一块系数 128 字节的排法：数据是 6 频带 × 6 上下文 × 3 个节点共 108 字节（频带在外层，与第 3 节系数表的 `[频带][上下文][节点]` 维序一致），按每 27 字节一段排在两个 16 字节行上，段尾补 0 到 32 字节，共 4 段 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1320-1332]。每段 27 字节取自一张系数表 `[平面][参考]` 展平后的连续字节：第一段是频带 0 全部 6 个上下文加频带 1 的前 3 个上下文，其后各段接续排下去，一段跨一个半频带。

uv 模式十行的行序是规范次序 dc、v、h、d45、d135、d117、d153、d207、d63、tm，与第 3 节导入表的行序相同；MPP 解析器的内部行序与规范不同，它在写表前把行换回去 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1419-1421]，本库的表本来就是规范次序，不需要换。分割概率同样按导入表的行序照搬：8×8 块的 4 个上下文在前 [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:209-231]。

段预测与段树两槽写 0 的原因：段概率是逐帧值，没有缺省表——码流在段使能时才在非压缩头里给出段树概率，标准 DXVA 的 `DXVA_segmentation_VP9` 自带 `tree_probs[7]` 与 `pred_probs[3]` [SDK: um\dxva.h:1376-1391]；差分表只在帧内帧写这两槽，硬件只在段使能时读它们，非段帧读到的 0 不参与解码。MPP 的缺省表同样把这两槽写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1265-1271]。

整表（4864 字节，含空隙、孤立零字节与表尾）的 CRC32 为 `0x1A1C9F0C`（多项式 `0xEDB88320`，初值与终值 `0xFFFFFFFF`）。单测（`rkvcodec_vp9`）以这个值为期望核对整表，并抽查各段起点的字节。

## 5. 差分表的布局

每帧一次，库把压缩头解出的概率更新写进本帧每帧块（第 1.5 节）偏移 0 的差分表，硬件按这张表把更新落在当前帧上下文里；差分表的地址写 reg160 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:603]。库的入口按帧型分两个：帧内帧（关键帧与 intra_only 帧）用 mesa 的 `vcodec_vp9_delta_intra(Cpu, Size, Hdr, Seg, Err)`，其余帧用 `vcodec_vp9_delta_inter`（同在 src/rockchip/vcodec/vcodec_vp9_delta.c，参数与返回码相同）：`Cpu` 是每帧块的 CPU 指针，`Size` 是块的容量，小于 8192 时写原因拒绝；`Hdr` 是压缩头解析结果（同目录 vcodec_vp9_hdr.c 的 `VCODEC_VP9_HDR`，每项带更新标志 `Update` 与映射前的原始差分 `Raw`）；`Seg` 是段概率，取标准 DXVA 的 `DXVA_segmentation_VP9` 自带的 `tree_probs[7]` 与 `pred_probs[3]` [SDK: um\dxva.h:1376-1391]。两个函数都只写每帧块偏移 0 的 8192 字节，计数区不动。返回码与出参：`OK`（0，通过）、`POINTER`（1，`Cpu`、`Hdr` 或 `Seg` 为空，`Err.Field` 为 `cpu`、`header` 或 `seg`）、`SIZE`（2，容量不足，`Err.Field` 为 `size`，`Err.Value` 为传入值）。本节按帧内布局（5.1）与帧间布局（5.2）分写；两半结构、整块清 0 与差分值的来源是两份布局的公共规则。

表分两半，各自以 128 位（16 字节）为一行、行尾补 0：前半是每项 1 位的更新标志，按字节内从低位到高位的位序装配 [参考: ext-src/rockchip-mpp/mpp/base/mpp_bitput.c:33-56]；后半是每项 8 位的差分值，字节直写。整表先清 0，未更新项的标志为 0、差分字节为 0（MPP 的解析器每帧把差分结构清 0 后只填更新项 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:936]）。段的排布对照 MPP 的差分表写函数（帧内分支）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1437-1906]。

### 5.1 帧内布局（关键帧与 intra_only 帧）

前半各组的位次（帧内帧）：

| 位 | 项数 | 内容 | 依据 |
|---|---|---|---|
| 0 | 48 | 分割更新标志，帧内帧全 0：码流的压缩头不更新分割，分割概率直写固定表 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1463-1465] |
| 48 | 3 | 段预测标志，恒 0：段概率是直写值，不走差分更新 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1467-1468] |
| 51 | 7 | 段树标志，恒 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1470-1471] |
| 58 | 3 | skip 更新标志 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1473-1474] |
| 61 | 6 | 32×32 变换更新标志，2 个上下文各 3 个节点，上下文在外层 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1476-1478] |
| 67 | 4 | 16×16 变换更新标志，2 个上下文各 2 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1480-1482] |
| 71 | 2 | 8×8 变换更新标志，2 个上下文各 1 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1484-1485] |
| 73 | 4 | 帧内/帧间更新标志，帧内帧全 0（只有帧间帧读这组） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1487-1488] |
| 77 | 3 | 保留 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1490] |
| 80 | 16 块 × 108 位 | 系数标志块，紧跟头部不另对齐（第 0 块在字节 10）：先帧内参考八块后帧间参考八块，块次序变换 4×4→32×32、块内先亮度后色度；每块 108 位按 27 位一段、段尾补 5 位，恰 16 字节一块 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1492-1512] |

标志半区到 2176 位（272 字节，17 行）结束；系数标志块内的第 n 位对应后半同一块的差分第 n 字节。

后半各段的偏移（帧内帧；段偏移常量 `VCODEC_VP9_DELTA_*` 在 mesa 的 vcodec_vp9.h）：

| 偏移 | 字节 | 内容 | 依据 |
|---|---|---|---|
| 272 | 48 | 关键帧分割概率，16 个上下文各 3 个树节点，直写第 3 节的 `vcodec_vp9_kf_partition_probs` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1516-1518] |
| 320 | 3 | 段预测概率，调用方的逐帧值直写 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1520-1521] |
| 323 | 7 | 段树概率，调用方的逐帧值直写 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1523-1524] |
| 330 | 3 | skip 差分，取解析结果的 `Raw` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1526-1527] |
| 333 | 6 | 32×32 变换差分，2 × 3 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1529-1531] |
| 339 | 4 | 16×16 变换差分，2 × 2 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1533-1535] |
| 343 | 2 | 8×8 变换差分，2 × 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1537-1538] |
| 345 | 4 | 帧内/帧间差分，帧内帧全 0；345 加 4 得 349，349～351 补齐到行界 352 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1540-1543] |
| 352 | 1024 | 系数帧内参考八块，每块 128 字节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1544-1561] |
| 1376 | 1280 | 关键帧 y/uv 模式十段，每段 128 字节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1563-1586] |
| 2656 | 1024 | 系数帧间参考八块，块次序同帧内参考 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1588-1603] |
| 3680 | 4512 | 数据到此结束，其后全 0（表的 8192 字节整块先清 0） | — |

一块系数 128 字节的排法与第 4 节缺省表的段长相同：数据是 6 频带 × 6 上下文 × 3 个节点共 108 字节（频带在外层，与第 3 节系数表的 `[频带][上下文][节点]` 维序一致），按每 27 字节一段排在 128 位行上，段尾补 0 到 32 字节，共 4 段。压缩头对三个节点都给出更新标志；第 0 频带只读前 3 个上下文，补的第 3～5 个上下文不读 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:978-1017]。

关键帧 y/uv 模式十段每段 128 字节：y 模式一行 90 字节（10 × 9，按 27、27、27、9 四段排，段尾补齐），其后段内偏移 105 处接 uv 模式切片——十行 uv 模式按展平次序切片分给前四段，前三段各 23 字节、第四段 21 字节加 2 个 0，切片恰顶到段界；其余六段的切片位置全 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1563-1586]。这一排法与第 4 节缺省表的 uv 模式（三行一段）不同：缺省表与差分表是硬件读法不同的两张表。

### 5.2 帧间布局（其余帧）

帧间帧（非关键帧、非 intra_only）的压缩头多带帧间各组的更新，差分表随内容改排：分割与帧内/帧间两位组的标志取解析结果（帧内帧全 0），前半在头部 80 位之后多出帧间各组，后半多出帧间各组的差分与运动矢量段；关键帧三张表（关键帧分割表、y/uv 模式十段）帧间不写 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1604-1889]。uv 模式在压缩头里没有更新（规范如此，解析器不读这一组），前半的标志槽与后半的差分槽都写 0。段偏移常量 `VCODEC_VP9_DELTA_INTER_*` 在 mesa 的 vcodec_vp9.h。

前半各组的位次（帧间帧；头部 80 位与 5.1 同位）：

| 位 | 项数 | 内容 | 依据 |
|---|---|---|---|
| 0 | 48 | 分割更新标志，取解析结果（帧间帧的压缩头读这组） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1609-1611] |
| 48 | 3 | 段预测标志，恒 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1613-1614] |
| 51 | 7 | 段树标志，恒 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1616-1617] |
| 58 | 3 | skip 更新标志 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1619-1620] |
| 61 | 6 | 32×32 变换更新标志，2 个上下文各 3 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1622-1624] |
| 67 | 4 | 16×16 变换更新标志，2 个上下文各 2 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1626-1628] |
| 71 | 2 | 8×8 变换更新标志，2 个上下文各 1 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1630-1631] |
| 73 | 4 | 帧内/帧间更新标志，取解析结果 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1633-1634] |
| 77 | 3 | 保留 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1636] |
| 80 | 36 | y 模式更新标志，4 个块组各 9 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1639-1641] |
| 116 | 5 | 复合运动更新标志 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1643-1644] |
| 121 | 5 | 复合参考更新标志 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1646-1647] |
| 126 | 10 | 单一参考更新标志，5 个上下文各 2 个位 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1649-1651] |
| 136 | 21 | 帧间模式更新标志，7 个上下文各 3 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1653-1655] |
| 157 | 8 | 插值滤波更新标志，4 个上下文各 2 个位；157 加 8 得 165，165～175 保留 11 位补到字节 22 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1658-1662] |
| 176（字节 22） | 16 块 × 108 位 | 系数标志块，先帧内参考八块（字节 22 起）后帧间参考八块（字节 150 起），块次序同 5.1，每块 108 位按 27 位一段、段尾补 5 位 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1664-1685] |
| 2224 | 128 位 | uv 模式标志槽，恒 0：三段各 27 位加 5 位补齐，末段 9 位加 23 位补齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1687-1704] |
| 2352 | 69 | 运动矢量更新标志：联合 3、符号 2、类别树 2×10、类别 0 共 2、高位逐位 2×10、类别 0 小数位 2×2×3、小数位 2×3、类别 0 高精度位与高精度位各 2（同字段两分量相邻，垂直在前）；其后 11 位补齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1706-1739] |
| 2432 | 128 位 | 保留（8 × 16 位），标志半区补到 2560 位（320 字节，20 行） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1741-1743] |

标志半区各组的位次与第 4 节缺省表同名段的字节偏移相同（y 模式 80、复合运动 116、复合参考 121、单参考 126、帧间模式 136、插值滤波 157、系数 176）；标志半区结束在 320 字节，差分半区从那里起，两半的系数块同为 16 块，块内第 n 位对应差分第 n 字节。

后半各段的偏移（帧间帧；与第 4 节缺省表同构，同名段的偏移都是缺省表偏移加 320）：

| 偏移 | 字节 | 内容 | 依据 |
|---|---|---|---|
| 320 | 48 | 分割差分，取解析结果的 `Raw`（帧内布局的同一槽位写关键帧固定表） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1745-1747] |
| 368 | 3 | 段预测概率，调用方的逐帧值直写。调用方按 libvpx 给保留值：`update_map` 为 0 的帧给最近一次 `update_map` 为 1 的帧带的值；`update_map` 为 0 时硬件不读 [推断] | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1749-1750][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1343-1358] |
| 371 | 7 | 段树概率，调用方的逐帧值直写。调用方按 libvpx 给保留值（同上一行）；`update_map` 为 0 时硬件不读 [推断] | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1752-1753][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1343-1358] |
| 378 | 3 | skip 差分，取解析结果的 `Raw` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1755-1756] |
| 381 | 6 | 32×32 变换差分，2 × 3 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1758-1760] |
| 387 | 4 | 16×16 变换差分，2 × 2 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1762-1764] |
| 391 | 2 | 8×8 变换差分，2 × 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1766-1767] |
| 393 | 4 | 帧内/帧间差分，取解析结果的 `Raw`；393 加 4 得 397，397～399 补齐 3 字节到 400 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1769-1772] |
| 400 | 36 | y 模式差分，4 个块组各 9 个节点 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1775-1777] |
| 436 | 5 | 复合运动差分 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1779-1780] |
| 441 | 5 | 复合参考差分 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1782-1783] |
| 446 | 10 | 单一参考差分，5 × 2 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1785-1787] |
| 456 | 21 | 帧间模式差分，7 × 3 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1789-1791] |
| 477 | 8 | 插值滤波差分，4 × 2；477 加 8 得 485，485～495 补齐 11 字节到 496 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1794-1798] |
| 496 | 1024 | 系数帧内参考八块，每块 128 字节，块次序同 5.1（帧内布局的对应块在 352） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1800-1815] |
| 1520 | 1024 | 系数帧间参考八块，紧接帧内参考（帧内布局隔关键帧 y/uv 十段，在 2656） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1816-1830] |
| 2544 | 128 | uv 模式差分槽：三段各 27 字节加 5 字节补齐，末段 9 字节之后、运动矢量段之前的 23 个保留字节写 `0xFF` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1832-1850] |
| 2672 | 69 | 运动矢量差分，写解析解出的绝对概率（未更新项写 0），排法同前半的标志位；2672 加 69 得 2741，2741～2767 补齐 27 字节，数据到此结束（2768），其后全 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1852-1886] |

一块系数 128 字节的排法与 5.1 相同（108 项按 27 字节一段排四段，段尾补齐）；压缩头对三个节点都给出更新标志 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:978-1017]。参考方式取舍后没有读到的组（复合参考不允许时的复合两组、非可切换滤波时的插值滤波）解析结果停在基准值，标志与差分写 0，硬件保持当前值。

差分值取映射前的原始值（`Raw`）：系数与模式概率的差分由硬件按当前帧上下文换算（inv_map_table 加围绕旧概率重排）[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_codec.c:1159-1184]；运动矢量概率不走映射，差分槽写解出的绝对值（7 位换算成 (位值 << 1) | 1），未更新项写 0（MPP 的解析器只填更新项 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1125-1192]）。

压缩头里更新标志自身的读取概率按 libvpx 用 `DIFF_UPDATE_PROB` = 252 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_dsubexp.c:64-70]；MPP 的解析器同样按 252 读全部更新标志，其 128 只用于压缩头的标记位与差分值展开的分支位 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:948]；本库取 252（vcodec_vp9.h 的 `VCODEC_VP9_DIFF_UPDATE_PROB` 与 `VCODEC_VP9_MV_UPDATE_PROB`）。

单测（`rkvcodec_vp9`）核对整表：全不更新、单项更新（系数与模式各一项）与段概率三例的标志位与差分字节逐位与手算相同；关键帧三张表与第 3 节的导入表逐字节相同；各段的偏移常量自洽。

## 6. 写表的入口与原因码

`vcodec_vp9_build(In, State, Priv, Out, Err)` 每帧一次，实现在 mesa 的 src/rockchip/vcodec/vcodec_vp9.c。In 是 mesa 的 vcodec_vp9.h 里的 `VCODEC_VP9_BUILD_IN`：图像参数、一项片控制、码流的两处地址与容量、表面表、输出行距与对齐高度、上下文块、段图块、行缓冲块与每帧块的地址、预留区、超时阈值。成功的出参 `VCODEC_VP9_BUILD_OUT` 带本帧的上下文号、读缺省表还是上下文、段图是否轮换与两个参考位图，调用方逐位写日志：

| 出参字段 | 含义 |
|---|---|
| `Ctx` | 本帧用的上下文号（0～3） |
| `CtxValid` | 1 = reg162 读该上下文，0 = 读缺省表 |
| `SegRotate` | 1 = 本帧轮换了段图 |
| `MissingMask` | 缺失参考位图（位 0～2 是 LAST、GOLDEN、ALTREF）：宿主没给参考，或参考的表面号不在 `ref_frame_map` 里。只报帧间帧，帧内帧恒为 0 |
| `RefDimMask` | 越界参考位图（位 0～2 同上）：找到槽、但越出规范第 7.2.5 节尺寸界的参考，按缺失参考同样回退。与 `MissingMask` 互不包含；只报帧间帧，帧内帧恒为 0 |

每帧的次序（与第 1、4、5 节的各层衔接）：

1. 输入核对（第 6.1 节的清单），出参带字段名与取值：指针、片控制、帧长与容量（在读任何码流字节之前）、DXVA 字段、两个头大小。
2. 码流与 DXVA 一致（第 6.2 节）：读非压缩头到帧尺寸为止。
3. 缓冲布局：`vcodec_vp9_layout` 核对宽高、行距、对齐高度并算补零后的码流长度；容量装不下补零后的长度时拒绝。
4. 解压缩头：`vcodec_vp9_hdr_parse`，差分基准取缺省表——差分表写映射前的原始值，基准只影响映射结果（第 5 节）；越界与标记位非 0 由该层拒绝。
5. 跨帧决策：`vcodec_vp9_state_frame`（纯计算），帧间帧上找到槽的参考全部越出尺寸界、或参考位深与本帧不同时在此拒绝。
6. 五段写表（第 2 节）按偏移升序追加进 `RKG_VID_SUB_PRIV`，格式号 2；`vcodec_wtab_finish` 按内核的规则核对一遍。
7. 写缓冲：码流补零到 `align(帧长, 16) + 0x80`；每帧块清计数区（偏移 8192 起 16384 字节），按帧型调 `vcodec_vp9_delta_intra` 或 `vcodec_vp9_delta_inter` 写差分表。
8. 落状态（`vcodec_vp9_state_commit`）并填出参；提交在库之外，提交失败时调用方把解码器当作"等关键帧"。

第 1～6 步任何一步拒绝都不改 `State`，也不写码流补零区、计数区与差分表。

### 6.1 输入核对

片控制只收一项：`BSNALunitDataLocation` 与 `wBadSliceChopping` 都必须是 0，帧长取 `SliceBytesInBuffer`。其余按下面的次序逐项核对，遇到第一个不通过就返回：

| 条件 | 处理 |
|---|---|
| `State` 为空 | 拒绝 |
| 帧长大于 `StreamCapacity` | 拒绝，在读任何码流字节之前 |
| `profile` 不是 0 或 2（1、3 与未定义的 4～255） | 拒绝 |
| `BitDepthMinus8Luma`、`BitDepthMinus8Chroma` 不是 profile 0 的 0 或 profile 2 的 2，或两路不同 | 拒绝，字段名是先查到的一路 |
| `subsampling_x`、`subsampling_y` 不全为 1 | 拒绝 |
| `extra_plane` 是 1 | 拒绝 |
| `CurrPic` 无效（`Index7Bits` 为 127，`bPicEntry` 的 `0xFF` 与 `0x7F` 两种写法同判） | 拒绝 |
| `uncompressed_header_size_byte_aligned` 为 0，或它与 `first_partition_size` 之和超出帧长 | 拒绝 |
| 码流与 DXVA 不一致（第 6.2 节） | 拒绝 |
| 宽高、行距、对齐高度、补零后的码流容量 | 布局层与容量核对拒绝 |
| 压缩头解析越过 `first_partition_size` 或首位标记位不为 0 | 压缩头层拒绝 |
| 帧间帧上找到槽的参考至少一个、却没有一个满足"参考不大于本帧 2 倍、本帧不大于参考 16 倍"（宽与高同时成立） | 跨帧决策层拒绝（`REF_DIM`）；只有部分参考越界时不拒绝，越界参考按缺失参考回退并记进 `RefDimMask` |
| 帧间帧上找到槽的参考，跨帧状态里记的位深非 0 且与本帧不同 | 跨帧决策层拒绝（`REF_FORMAT`） |

### 6.2 码流与 DXVA 的一致

硬件从帧的第 0 字节自己解析非压缩头，按码流里的 profile、位深与帧尺寸写输出、colmv 与段图；库的缓冲按 DXVA 核对，两边必须一致（理由见 [design.md](design.md) 的"写表流程"一节）。入口按 libvpx 的 `read_uncompressed_header` 读非压缩头，只读到帧尺寸为止，读取范围限在 `uncompressed_header_size_byte_aligned` 字节内 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2638-2753]。位按高位在前读（f(n)），次序与核对如下：

| 次序 | 字段（位数） | 核对 |
|---|---|---|
| 0 | 末字节 | 高三位 `0b110` 是超帧索引（VP9 附录 B），拒绝（超帧由调用方拆开，每次提交只放一帧） |
| 1 | `frame_marker`（2） | 须是 `0b10` |
| 2 | `profile_low_bit`、`profile_high_bit`（各 1） | profile 须等于 DXVA 的 `profile`（码流的 1、3 因此也被拒绝） [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2951-2956] |
| 3 | `show_existing_frame`（1） | 须是 0 |
| 4 | `frame_type`、`show_frame`、`error_resilient_mode`（各 1） | `frame_type` 须等于 DXVA 的 `frame_type`，否则按 `FRAME_TYPE` 拒绝（字段 `stream.frame_type`，`Expected` 为 DXVA 的值）；其余两位不核对 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2682-2684] |
| 5 | 非关键帧：`intra_only`（`show_frame` 为 0 时 1 位，`show_frame` 为 1 时取 0）、`reset_frame_context`（非容错时 2 位） | `intra_only` 须等于 DXVA 的 `intra_only`，否则按 `FRAME_TYPE` 拒绝（字段 `stream.intra_only`）；关键帧不带这一位，不核对 DXVA 的 `intra_only` [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2706]。`reset_frame_context` 不核对 |
| 6 | 关键帧与 intra_only 帧：同步码（24） | 须是 `0x49 0x83 0x42` [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2939-2943] |
| 7 | 关键帧，与 profile 大于 0 的 intra_only 帧：`color_config` | profile 2 的 `ten_or_twelve_bit` 给出的位深（10 或 12）须等于 DXVA 的 `8 + BitDepthMinus8Luma`；色彩空间（3 位）不能是 RGB（7，profile 0、2 不允许 4:4:4）；再读 `color_range` 1 位 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2578-2622]。profile 0 的 intra_only 帧不带 `color_config`，规范固定 8 位 4:2:0 |
| 8 | intra_only 帧：`refresh_frame_flags`（8） | 不核对 |
| 9 | 关键帧与 intra_only 帧：`frame_width_minus_1`、`frame_height_minus_1`（各 16） | 加 1 后须等于 DXVA 的 `width`、`height` |
| 10 | 帧间帧：`refresh_frame_flags`（8）、三个参考的 `ref_frame_idx`（3）与符号位（1） | 不核对 |
| 11 | 帧间帧：三个 `found_ref`（各 1，第一个为 1 的停止） | 选中第 i 个时，帧尺寸是 `ref_frame_idx[i]` 那个参考的尺寸：`ref_frame_idx[i]` 是参考池号，在整张 8 项 `ref_frame_map` 里找 `Index7Bits` 等于它的那一项，该项的 `ref_frame_coded_width/height` 须等于 `width`、`height`；表里没有这一项时 DXVA 没有给出尺寸，不核对。三个都为 0 时随后是显式尺寸，按第 9 行核对 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1555-1573] |

要读的位超出非压缩头时按 `HEADER_SIZE` 拒绝。

### 6.3 码流缓冲

帧长取片控制的 `SliceBytesInBuffer`，库把帧尾补零到 `align(帧长, 16) + 0x80` 并核对容量 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:611-618]。reg016 写补齐后的长度，reg078 写帧长减去 `first_partition_size` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:779]。

### 6.4 超时阈值

`TimeoutThreshold` 非 0 时原样写 reg032（故障用例写 1）；为 0 时按 64 对齐宽高的像素数分四档，用公共的 `vdpu381_timeout_threshold`，档位与比较方式与 H.264、HEVC 相同，像素数取 `align(宽, 64) × align(高, 64)`。H.264 与 HEVC 照主线取宽 64、高 16 对齐的解码格式尺寸；VP9 在主线的 VDPU381 上没有对应实现（主线 VDPU381 只注册了 HEVC 与 H.264）[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-543]，本库按超块 64 铺行的单位把高也按 64 对齐。比较用"小于"：1920×1080 按 1920×1088 判，恰等于第一档的上界，落在第二档。

| 像素数 | reg032 |
|---|---|
| 小于 1920×1088 | `0xEFFFFF` |
| 小于 4096×2304 | `0x2CFFFFF` |
| 小于 7680×4320 | `0x4FFFFFF` |
| 其余 | `0xFFFFFFFF` |

档位值取主线 H.264 的分档 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:281-290][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.h:28-30]；不用 MPP 的 VP9 恒值 `0x3ffff`（比 1080p 档小很多，内核另有软件超时）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:803]。

### 6.5 原因码

返回 `VCODEC_VP9_OK`（0）或下表的原因码；`Err` 是 `VCODEC_VP9_ERROR`（`Code`、`Field`、`Value`、`Reg`、`SubCode`、`Expected`），`Field` 是静态字符串，调用方原样打印，`Value` 是字段取值。布局、压缩头、跨帧决策、差分表与写表核对各层的原因经 `LAYOUT`、`HDR`、`STATE`、`DELTA`、`WTAB` 透传，字段名与取值保留该层的，`SubCode` 是该层的原因码（例如压缩头的 `SIZE` 与 `RANGE` 字段名都是 `size`，靠 `SubCode` 区分）；`Reg` 只在 `WTAB` 时有效，是出错条目的寄存器偏移。码流与 DXVA 不一致的拒绝（第 6.2 节的 profile、位深与帧尺寸）中，`Value` 是码流一侧的取值，`Expected` 是 DXVA 一侧的取值；其它拒绝 `Expected` 为 0。

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `INPUT_NULL` | 入参结构为空 | `in` |
| 2 | `PIC_NULL` | 图像参数为空 | `pic` |
| 3 | `PRIV_NULL` | 写表结构为空 | `priv` |
| 4 | `SLICE_NULL` | 片数组为空或片数为 0 | `slices` |
| 5 | `SLICE_COUNT` | 片数不是 1 | `slices` |
| 6 | `SLICE_LOCATION` | `BSNALunitDataLocation` 不是 0 | `slice[0].BSNALunitDataLocation` |
| 7 | `SLICE_CHOP` | `wBadSliceChopping` 不是 0 | `wBadSliceChopping` |
| 8 | `STREAM_NULL` | 码流的 CPU 指针为空 | `stream.cpu` |
| 9 | `STREAM_CAPACITY` | 帧长大于容量；或容量装不下补零后的长度 | `slice[0].SliceBytesInBuffer`，值为帧长；或 `stream.capacity`，值为需要的字节数 |
| 10 | `SURFACE_NULL` | 表面表为空 | `surfaces` |
| 11 | `PERFRAME_NULL` | 每帧块的 CPU 指针为空 | `perframe.cpu` |
| 12 | `PROFILE` | DXVA 的 profile 不是 0、2；或码流的 profile 与 DXVA 不同 | `profile`；或 `stream.profile`（`Expected` 为 DXVA 的值） |
| 13 | `BIT_DEPTH` | 位深不是 profile 对应的 0 或 2；或码流的位深与 DXVA 不同 | `BitDepthMinus8Luma` 或 `BitDepthMinus8Chroma`；或 `stream.bit_depth`（值 10 或 12，`Expected` 为 DXVA 的位深） |
| 14 | `SUBSAMPLING` | `subsampling_x`、`subsampling_y` 不全为 1；或码流的色彩空间是 RGB | `subsampling_x` 或 `subsampling_y`；或 `stream.color_space`（值 7） |
| 15 | `EXTRA_PLANE` | `extra_plane` 是 1 | `extra_plane` |
| 16 | `CUR_PIC` | `CurrPic` 无效（127） | `CurrPic.Index7Bits` |
| 17 | `STREAM_MARKER` | 帧标记不是 `0b10` | `stream.frame_marker` |
| 18 | `SHOW_EXISTING` | 码流的 `show_existing_frame` 是 1 | `show_existing_frame` |
| 19 | `SUPERFRAME` | 码流末尾是超帧索引 | `stream.superframe_index`，值为末字节 |
| 20 | `HEADER_SIZE` | 非压缩头为 0、两头之和越帧长，或非压缩头装不下第 6.2 节要读的字段 | `uncompressed_header_size_byte_aligned` 或 `first_partition_size` |
| 21 | `LAYOUT` | 布局拒绝 | 布局层的字段名（`width`、`stride`、`aligned_height` 等） |
| 22 | `HDR` | 压缩头解析不通过 | 压缩头层的字段名（`marker`、`size`、`interp_filter`） |
| 23 | `STATE` | 跨帧决策不通过 | 跨帧决策层的字段名（`ref_frame_coded_width`、`ref_frame_coded_height`、`ref_bit_depth` 等），`SubCode` 见下表 |
| 24 | `DELTA` | 差分表写入不通过 | 差分表层的字段名（`cpu`、`size`、`header`、`seg`） |
| 25 | `WTAB` | 写表的本地核对不通过 | 核对层的字段名（`entry.reg`、`entry.value` 等） |
| 26 | `STATE_NULL` | 跨帧状态为空 | `state` |
| 27 | `SYNC_CODE` | 帧内帧的同步码不是 `0x49 0x83 0x42` | `stream.frame_sync_code`，值为读到的 24 位 |
| 28 | `FRAME_SIZE` | 码流的帧尺寸与 DXVA 的 `width`、`height` 不同 | `stream.frame_width`、`stream.frame_height`（显式尺寸），或 `ref_frame_coded_width`、`ref_frame_coded_height`（帧间帧 `found_ref` 选中的槽）；`Expected` 为 DXVA 的宽或高 |
| 29 | `FRAME_TYPE` | 码流的 `frame_type` 与 DXVA 的 `frame_type` 不同，或非关键帧码流的 `intra_only` 与 DXVA 的 `intra_only` 不同。硬件按码流的帧型解析，写表按 DXVA 的帧型选差分表、上下文、参考缩放与参考尺寸界，两者须一致 | `stream.frame_type` 或 `stream.intra_only`，`Value` 为码流的值，`Expected` 为 DXVA 的值 |

跨帧决策层的原因码（`STATE` 的 `SubCode`，短名由 `vcodec_vp9_state_reason_name` 给出）：

| 码 | 名字 | 条件 | `Err.Field` 与 `Err.Value` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `POINTER` | `In` 或 `State` 为空 | `in` 或 `state`，值 0 |
| 2 | `SIZE` | 本帧宽或高为 0 | `width`，值为宽 |
| 3 | `REF_DIM` | 帧间帧上找到槽的参考全部越出尺寸界（三个都缺失时不在此列） | 第一个越界参考（LAST、GOLDEN、ALTREF 的次序）的宽不成立写 `ref_frame_coded_width`，否则写 `ref_frame_coded_height`；值为该参考的宽或高 |
| 4 | `REF_FORMAT` | 帧间帧上找到槽的参考，状态里记的位深非 0 且与本帧的 `8 + BitDepthMinus8Luma` 不同；在 `REF_DIM` 之后判 | `ref_bit_depth`，值为参考的位深 |

### 6.6 主机单测

单测（写表入口在 `vcodec_vp9_build_test.c`，程序 `rkvcodec_vp9_build`；"失败不改状态"那一条在 `vcodec_vp9_state_test.c`，程序 `rkvcodec_vp9_state`；都在 `rkvcodec` 套件里）按两帧逐条手算核对写表：320×240 的关键帧与第一个帧间帧各 164 条（偏移、值、地址标志），期望值的手算过程写在用例注释里；带地址标志的恰是 44 个且都过 `vdpu381_vp9_reg_is_addr`；整份表再过一遍 `vcodec_wtab_check`。其余用例：`frame_context_idx` 0～3 的读缺省表与写回地址、profile 2 的 10 位行距、段 feature 的负值与段概率直写、超时四档与 fault 用例、第 6.1、6.2 节的每一种拒绝（码、字段名、取值，并核对失败不改状态）、预留区与地址上界的本地核对、保留字段不影响输出。用例清单见 [testing.md](testing.md)。

## 7. 依据

- 布局各算式的位置已随行给出。寄存器段、字段的移位与宽度见 [common/reference.md](../common/reference.md) 第 1 节；VP9 用到的字段定义在 mesa 的 src/rockchip/vcodec/vdpu381_vp9_regs.h，布局换算在 mesa 的 src/rockchip/vcodec/vcodec_vp9_layout.c，与 H.264 共用的 colmv、行缓冲算式在 mesa 的 src/rockchip/vcodec/vcodec_layout.c。
