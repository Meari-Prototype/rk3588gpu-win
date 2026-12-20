# 旧格式的设计

本文件写 VDPU121 公共段的原理与设计选择：寄存器定义的组织、原生布局的算式、寄存器映像的初值与映像发出。

## 概述

VDPU121 是 VDPU2 布局的解码器，MPEG-1/2、MPEG-4 Part 2（含 H.263 短头）与 VP8 三种格式共用同一个单元、一份寄存器定义与公共段。用户态可写的寄存器是 50～158 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:34-37]`。寄存器偏移以解码器基址 `0xFDB50400` 为零点，寄存器 n 在偏移 n × 4：厂商内核的设备树把解码器节点放在这个地址 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4600-4602]`，主线是 `0xFDB50000` 的窗口 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1244-1246]` 加 RK3568 兼容变体的 `dec_offset 0x400` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:774-775]`。

寄存器 55（`0x0DC`，中断与状态）由内核在中断里读出并清 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:581-585]`；寄存器 58（`0x0E8`，软复位）由内核在复位时写 1 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:631-632]`。库每帧写出可写区里除这两个之外的 107 个寄存器，头里仍给这两个寄存器的字段，供内核接入与诊断对照。

## 原生布局

VDPU121 没有行距与色度地址寄存器，输出与参考按隐含布局读写：两份参考都按 `MbWidth × 16` 的行距读写 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:120-121]`，色度紧接亮度；本项目的 NV12 解码表面行距是 256 的倍数，常见尺寸都对不上。因此解码写进按表面号的私有原生缓冲，再由调用方复制到应用表面。

`vcodec_vdpu121_layout` 按下面的次序计算，判定次序保证越界或接近 2^32 的输入不会在加法里回绕：

1. 出参 L 不为 NULL 时先整块清 0。
2. 依次核宽下限（`Width < 48`）、宽上限（`Width > 1920`）、高下限（`Height < 48`）、高上限（`Height > 1088`），任一条成立即返回 `VCODEC_VDPU121_REJ_SIZE`，L 保持全 0。四条都先于任何加法，因此不会回绕。
3. L 为 NULL 时到此返回 `VCODEC_VDPU121_OK`，仅核尺寸。
4. `MbWidth = (Width + 15) / 16`、`MbHeight = (Height + 15) / 16`，向上取整。`Height` 是帧高，场图也按整帧计算。
5. `Pitch = MbWidth × 16`。
6. `ChromaOffset = Pitch × MbHeight × 16`。
7. `FrameSize = Pitch × MbHeight × 24`，按 4096 字节向上取整（亮度 16 行加色度 8 行，按 4 KiB 页取整）。
8. `SegmapSize = ((MbWidth × MbHeight + 3) / 4)`，按 64 字节向上取整（每宏块 2 位，4 个宏块一字节）。
9. `DirectMvSize = MbWidth × MbHeight × 16`，按 64 字节向上取整（每宏块 16 字节）。

尺寸界是宽 48～1920、高 48～1088；越界时按第 2 步的次序返回 `VCODEC_VDPU121_REJ_SIZE`。两块辅助缓冲的大小：VP8 分段图与主线同式，`round_up(ceil(MbWidth × MbHeight / 4), 64)` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_vp8.c:153-156]`；MPEG-4 直接模式缓冲每宏块 16 字节，1920×1088 时等于 MPP 的 130560 字节 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_com.h:30]`（那一行是 `#define MPEG4_MAX_MV_BUF_SIZE ((1920/16)*(1088/16)*4*sizeof(RK_U32))`，即 120 × 68 × 16）；两块缓冲按 64 字节对齐是推断 `[推断]`。

## 寄存器映像

VDPU2 的寄存器在作业之间保持，各格式只写自己用到的子集。因此 `vcodec_vdpu121_img_init` 每帧先整块清 0，把可写区里未用到的寄存器一律写 0，不依赖上一帧留下的值。

初值写五个寄存器，取值与两份参考的公共段一致：

- 寄存器 54 = `0x3F`，六个端序与交换位全 1。主线把这六位都写 1 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:187-193]`；MPP 同样写 1，`DEC_LITTLE_ENDIAN` 是 1 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_base.h:31]` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:138-150]`。
- 寄存器 56 = `0x00100000`，突发长度 16。主线写 `VDPU_REG_DEC_MAX_BURST(16)` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:195-199]`；MPP 写 `DEC_BUS_BURST_LENGTH_16`，值是 16 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_base.h:36]`。
- 寄存器 57 = `0x30`，bit4 时钟门控、bit5 超时使能，bit0 启动位写 0。主线写 `VDPU_REG_DEC_TIMEOUT_E(1) | VDPU_REG_DEC_CLK_GATE_E(1)` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:209-211]`，并在最后读出 57 再或上 `DEC_E` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:244-245]`；本项目由内核最后写启动位。
- 寄存器 53 = 格式号的低 4 位。
- 寄存器 120 = 宏块宽 `[31:23]`、宏块高 `[18:11]`；VP8 另写宽、高的高位 `[5:3]` = `MbWidth >> 9`、`[2:0]` = `MbHeight >> 8` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:438-441]`。

格式号与宏块数都按字段宽度截断，不核对取值；`Img` 为 NULL 时什么也不做，布局为 NULL 时寄存器 120 留 0。

## 映像发出

`vcodec_vdpu121_emit` 把一份映像发成写表：头按格式号初始化，寄存器 50～158 里除 55、58 的 107 个各发一条，偏移是寄存器号 × 4，按偏移升序；值非 0 且偏移在本格式的地址表里时标地址标志（`RKG_VID_REG_F_IOVA`），其余写普通值。未用到的寄存器写 0，每帧都是完整的一份，不依赖上一帧留下的值——VDPU2 的寄存器在作业之间保持，只写用到的子集时，上一帧留下的值会参与这一帧的解码。最后排序并按内核共享头核对，与提交时内核判的是同一份规则。

- 地址表只有共享头一份：`vcodec_wtab_is_addr(Format, 偏移)` 查询某个偏移在本格式的地址表里有没有。库里不另存两张表，库与内核共用共享头的一张。
- 地址寄存器写 0 表示这一路缓冲不用，发普通值。共享头对"在地址表里、没标地址而值非 0"的条目同样判地址范围，两种写法的结论相同；地址标志只跟值非 0 的条目走。
- 55（中断与状态）与 58（软复位）由内核读与写，库里两条都不发；头里仍给这两个寄存器的字段，供内核接入与诊断对照。
- 发出的写表在单元 4 的范围 0x0C8～0x278 里，格式号写错时共享头按单元规则拒绝：格式号 0x300 的头把单元取成 5，范围变成 0x004～0x044，第一条 0x0C8 就按 `RANGE` 拒绝；格式号与映像里寄存器 53 的低 4 位不一致时按 `FORMAT` 拒绝，`Field` 为 `entry.dec_mode`。`emit` 自己不另判格式号。

## MPEG-1/2 量化表

MPEG-1/2 的量化表是跨帧状态。DXVA 只在矩阵变化时下发量化矩阵缓冲：`bNewQmatrix[i]` 为 1 才有第 i 张的新表，为 0 的沿用上一份 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:71-75]`；色度两张的标志为 0 而亮度两张本帧有新表时，色度取刚更新的亮度那张。这是与两份参考都不同的写法：MPP 由解析器从序列头与量化矩阵扩展读矩阵 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:987-999]`，主线由 V4L2 每帧交四张 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_mpeg2.c:21-36]`，本库按 DXVA 的规则跨帧持久，只在本帧交来的缓冲里更新。

状态初值直接放 MPEG-2 缺省表：帧内亮度与帧内色度是缺省帧内矩阵（H.262 第 6.3.11 节，与 MPP `m2vd_parser.c` 的缺省表同一张），帧间两张全 16。DXVA 规定加速器不得在宿主从未交过矩阵时假设缺省值 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:88]`；这里的缺省表只是宿主违规时作为最后的处理的确定结果，初值放缺省表让写出不分支于"是否收到过"。

四张表一律光栅次序：硬件按 8x8 行优先读寄存器 61 指向的 256 字节（四张各 64 字节），DXVA 的矩阵按 Z 字形次序给出 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:81]`，入状态前用公共的 `vcodec_vdpu121_zigzag` 把 Z 字形第 i 项放进光栅的表项。MPP 的 256 字节缓冲只填亮度两张、色度两张不填 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:188-189]`，本库照主线写满四张：写满无害，覆盖 4:2:0 以外的色度读法。矩阵的字只低 8 位有效 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:79]`，入状态时截断。交替扫描不改此次序：硬件按寄存器 120 的 alt_scan 位自己选扫描方向。

亮度两张的标志同为 0（DXVA 禁止 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:69]`）不拒绝，照规则处理：结果只改软件里的四张表，不涉及硬件；拒绝会让宿主的这类小错误直接停播。

## MPEG-1/2 映像

`vcodec_mpeg2_img` 自己调 `vcodec_vdpu121_img_init`，调用方只给布局：入口、单测与探针用同一条路径得到完整映像，单测直接比全部 109 项。映像是纯函数，假定输入已经入口核对过，没有拒绝出口。

码流位置照 MPP：寄存器 64 从第一片位置按 8 字节对齐的基准起、寄存器 51 的长度从基准算到各片末尾的最大值 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:279-280]`。DXVA 的第一片不一定在码流缓冲偏移 0，主线用缓冲起点、起始位 0 的写法 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:112-114]` 在偏移为 0 时与本库等价。`wMBbitOffset`、`wQuantizerScaleCode`、`wNumberMBsInSlice` 不用：硬件从第一个片的起始码起自己解片头与宏块；厂商 MPP 在 RK3588 上解 `matrixbench_mpeg2.lq1.mpg` 输出 1704 帧、VDPU121 中断计数正好 1704（开发板实测），一幅图一次作业。

寄存器 57 的图像类型各位、寄存器 122 的 PCE 各位与寄存器 136 的 f_code 与两份参考一致 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:200-236]`；寄存器 52 的预取阈值 8 与寄存器 51 的 `INIT_QP` 两份参考相同 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:153][参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:240]`。

与两份参考不同的三处，理由如下：

- `pic_interlace_e` 是推断：DXVA 不给 `progressive_sequence`，MPP 与主线都取 `!progressive_sequence`，本库按 `progressive_frame`（PCE bit3）与 `bPicStructure` 写——progressive_frame 为 0 或场图时为 1，MPEG-1 时为 0。开发板上用 `sony-ct3.bs` 单独验证过。
- `MODE_BOTH` 判 MPEG-1：PCE 的 picture_structure（bit13:12）为 0 判 MPEG-1。DXVA 说明页：PCE 对非 MPEG-2 码流不用且为 0 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_pictureparameters.md:238]`；两份参考由解析器知道格式，没有这个判定。
- MPEG-1 的全像素：DXVA 不给 full_pel_*_vector，按 `bMVprecisionAndChromaRelation == 2` 推断（说明页取值 2 是全像素精度），两个方向的 `mv_accuracy` 写 0、否则写 1；MPP 取码流里的 full_pel_*_vector。ffmpeg 把这个字段恒填 0 并注明未实现 `[参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_mpeg2.c:74]`，照它填的调用方交来全像素码流时按半像素解；本机没有全像素样本。

MPEG-1 与 MPEG-2 共用一份映像代码，按格式号分支，另有两条 MPEG-1 的缺省：

- MPEG-1 的 PCE 为 0：按 MPEG-1 的缺省写，`frame_pred_frame_dct` 为 1，其余 PCE 位（场序、扫描、量化、隔行）都 0。
- MPEG-1 的 f_code：调用方已按 MPEG-2 布局复制好（前向两个半字节相同、后向两个半字节相同，MPP 解析器同样按这两组读 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:785-788]`），前向水平与垂直都取 bit15:12、后向都取 bit7:4。一幅图不用的方向（I 图的前向、I 图与 P 图的后向）在码流里没有 f_code，DXVA 也没有规定这两格的值；本库照取 `wBitstreamFcodes`，解码探针在这两格给 `0xF`，硬件不读：I 图没有运动矢量，MPEG-1 的 P 图没有后向运动矢量。MPP 的解析器只在 P、B 图读 `forward_f_code`、只在 B 图读 `backward_f_code`，没有时保留上一幅图的值，第 0 幅之前为 0 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:1029-1037]`，两边在这两格上可以不同。

参考选择（寄存器 131、148、134、135）照主线的取法：缺失的参考填当前帧，I 图四个参考都是当前帧；P 图第二场的场图分顶底，顶场 131 = 前向、148 = 当前帧，底场 131 = 当前帧、148 = 前向 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:125-148]`。主线用 TOP_FIELD_FIRST 判第几场，DXVA 直接给 `bSecondField`，两者等价；I 图的第二场按同一条写，结果四个都是当前帧。场图的 `M2_TOPFIELDFIRST_E`（寄存器 120 的 bit5）不取 PCE bit11 的原值，按场对的次序写：ISO/IEC 13818-2 第 6.3.10 节把场图的 `top_field_first` 钉成 0 [参考: ext-src/itu-h262/T-REC-H.262-200002-S!!PDF-E.pdf 第 62 页]，它表达不了"这对场哪一场先"，而硬件要的正是场对次序——VDPU121 没有色度地址寄存器，底场的色度起始行由硬件按这一位自己算，场序写错时亮度靠调用方给的地址（底场加一行）仍然落在对的行上、色度落在错的行上（开发板实测：底场先的场对通过、顶场先的场对整帧色度超差）。本库按 DXVA 已给全的 `bPicStructure` 与 `bSecondField` 推：第一场是顶场写 1、是底场写 0，第二场与第一场同值（`(bPicStructure == 1) XOR (bSecondField != 0)`）。MPP 的解析器同样把码流这一位读掉不用、按自己数的场序写 1 或 0 [参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:795-807]，主线用它加 `picture_structure` 判"是不是第一场" [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:125-148]；帧图仍取码流原值，帧图的这一位就是场序，第 6.3.10 节只把场图钉成 0。探针的 DXVA 一侧照第 6.3.10 节填 PCE（码流原值），两边在场图上的这一位因此不同，是这一层按硬件口径换算的一次。

场图的宏块高按整帧计（布局按帧高算），一幅场图一次作业，两场写同一个原生缓冲，底场的输出地址加一行的字节数（主线加 `ALIGN(width, 16)`，与本库的 `L->Pitch` 同值 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:117-122]`）。

非 16 倍数可见尺寸（例如 `matrixbench` 的 716×236）按宏块数向上取整（45×15，原生缓冲行距 720、对齐高 240），寄存器 120 不写宽高余数位：MPEG-2 码流编码区固定为整宏块，开发板实测厂商 MPP `hal_m2vd_vdpu2` 解码 716×236 第 0、1 幅时寄存器 120 同样为 `0x16807800`，除内核启动步并入的寄存器 57 bit0（`dec_e`）以及包内片起点偏移导致的 `STREAM_BASE`、`STRM_START_BIT`、`STREAM_LEN` 窗口差外，寄存器 50～158 的全部非地址字段与本库逐位一致 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c:211-281]`。

## MPEG-1/2 入口

`vcodec_mpeg2_build` 每帧调一次，按"核对 → 布局 → 映像 → 写辅助缓冲 → 发出"的次序做完整份作业，只在全部成功时把量化表状态写回。判定次序与原因码：

1. 指针：`In`、`Pp`、`Slices`、`Surfaces`、`QtableCpu`、`State`、`Priv` 依次核，空的报 `POINTER`，字段名写空的那个参数。
2. `Mode` 不在三个模式常量之内报 `MODE`。
3. `bChromaFormat` 不是 1 报 `CHROMA`。
4. `bPicStructure` 不在 1～3 报 `STRUCTURE`；MPEG-1 的场图报同一码，MPEG-1 没有场图。
5. 宽 = `(wPicWidthInMBminus1 + 1) × 16`、帧高 = `(wPicHeightInMBminus1 + 1) × 16`（场图乘 2）交 `vcodec_vdpu121_layout`，越界报 `SIZE`；字段名按宽或高是 `pic.width`、`pic.height`，取值是像素数。
6. 片表：片数为 0 报 `SLICE_COUNT`；逐片核 `wBadSliceChopping`（`SLICE_CHOP`）、`bStartCodeBitOffset`（`START_BIT`）、位长是 8 的倍数、片末不越过 `StreamLength`、片位置不递减（后三条 `SLICE_RANGE`）。
7. `StreamGpu` 不是 8 字节对齐、`QtableGpu` 不是 64 字节对齐报 `ALIGN`。
8. 当前表面号不小于 128 或没有原生缓冲报 `SURFACE`；P 与 B 图的前向、B 图的后向同样核，I 图的 `0xFFFF` 不取表。
9. 写表核对不通过报 `WTAB`，`SubCode` 与 `Reg` 取核对层的出参。

判定放在映像之前：映像函数假定输入已核对，没有拒绝出口。尺寸越界时字段名按布局的判定次序定（先宽后高），因此先判宽。

片表要求 `dwSliceDataLocation` 不递减是与两份参考不同的一处：两份参考交整帧码流、没有片表，硬件从第一片的起始码顺序往下解，乱序的片表会让前面的片被跳过。码流地址 8 字节对齐后，不足 8 字节的部分由起始位补，与 MPP 的注释 "hardware start address has to be 64 bit align" 一致 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:112]`；量化表按 64 字节对齐是推断 `[推断]`。

量化表写在发出之前：发出失败时作业槽的辅助块不会提交，写了也无害。状态只在发出成功后写回，拒绝与发出失败都不留痕——下一帧不会沿用一个没发出去的矩阵，量化表的跨帧持久规则也不会被失败的帧打断。状态先复制一份再更新，入口的每个拒绝路径都不改调用方的那一份。

格式号由 `vcodec_mpeg2_dec_mode` 定：MPEG-2 写 `0x205`、MPEG-1 写 `0x206`；`BOTH` 按 PCE 判的那一步与映像用的是同一个结论。


## MPEG-4 量化表与 B-VOP 比值

MPEG-4 的量化表没有跨帧状态：规范要求宿主对每幅图显式交量化矩阵、两张 `bNewQmatrix` 都为 1，以保证无状态运算 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 第 4.2 节]`；`quant_type = 1` 而矩阵没交或标志不全时入口拒绝，不像 MPEG-2 那样沿用上一份——库对 MPEG-4 没有跨帧状态，悄悄换成缺省表会解错。`quant_type = 0` 时不读矩阵，写 MPEG-4 的缺省帧内、帧间两张表（抄 MPP `hal_m4vd_com.c` 的 `default_intra_matrix`、`default_inter_matrix`）。

128 字节辅助缓冲前 64 字节帧内、后 64 字节帧间，一律光栅次序，重排用与 MPEG-1/2 共用的公共 Z 字形表。MPP 对次序两处不一致：自定义矩阵按码流次序原样交（`mpg4d_parser.c` 的 `mpg4d_set_intra_matrix`、`mpg4d_set_inter_matrix` 逐项直抄），缺省表却是光栅次序，本库一律取光栅，与缺省表一致 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:244-262]`。这是与两份参考都不同的写法；本机没有自定义量化表的 MPEG-4 码流，上板验证不到。帧内第 0 项强制为 8：MPEG-4 的量化矩阵扩展不传这一项，MPP 的 `mpg4d_set_intra_matrix` 同此强制 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:249-251]`。

B-VOP 的三个时间比值照 MPP `hal_m4vd_vdpu2.c` 的 `vdpu2_mpg4d_setup_regs_by_syntax` B-VOP 一支，DXVA 的 `TRB[0]`、`TRD[0]` 代 MPP 的 `time_bp`、`time_pp`：

- `D0 = (TRB << 27 + (TRD − 1)) / TRD`（寄存器 137）
- `Dm1 = ((2·TRB − 1) << 27 + 2·(TRD − 1)) / (2·TRD − 1)`（寄存器 138）
- `D1 = ((2·TRB + 1) << 27 + 2·TRD) / (2·TRD + 1)`（寄存器 139）

除法与 MPP 的 `MPP_DIV` 一样是截断除法 `[参考: ext-src/rockchip-mpp/osal/inc/mpp_common.h:24]`，向上取整的效果来自分子里的 `(TRD − 1)` 等项。中间值用 64 位：左移 27 位后分子可达 2^60，32 位会回绕。TRB 为 0、TRD 为 0 或 TRB 不小于 TRD 时入口拒绝——结果装不进 27 位字段，MPP 的 `2·time_bp − 1` 在 32 位无符号下回绕。比值单列成函数，单测能核边界（TRD 30000 时 TRB 取 1 与 29999）。规范写 TRB/TRD 以场周期计 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 的 TRB、TRD 成员说明]`，帧 B-VOP 只用比值、单位不影响 D0，交错 B-VOP 的 D1、Dm1 是已知风险。

## MPEG-4 映像

`vcodec_mpeg4_img` 自己调 `vcodec_vdpu121_img_init`，格式号按 `short_video_header` 分：短头是 H.263 的 2，其余是 MPEG-4 的 1；调用方只给布局。映像是纯函数，假定输入已经入口核对过，没有拒绝出口。短头只用规范第 3.3 节说短头时有意义的成员 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 第 3.3 节]`，其余成员不读。

宏块数据起点照 MPP 的三段式：寄存器 64 从 8 字节对齐的基准起、寄存器 122 的起始位是基准窗口内的位号、寄存器 51 的长度从基准算到缓冲末尾，MPP 的 `consumed_bytes_align`、`start_bit_offset`、`left_bytes` 是同一条算式 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:109-127]`。MPP 的偏移由解析器消耗的位数计算，DXVA 规范没有写码流缓冲从哪里起，本库按 `DXVA_SliceInfo` 的通用语义把宏块数据的绝对位号定为 `dwSliceDataLocation × 8 + bStartCodeBitOffset + wMBbitOffset`，短头与此共用一条算式（MPP 的 H.263 一支同式 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:72-91]`）。这是推断，上板由解码探针检验。码流缓冲从哪里起由调用方定，两种起点硬件都能解：基准之前的字节硬件不读，起始位落在 6 位字段内（0～63）。调用方的第一个 VOP 之前带序列头时，寄存器 51 的长度与寄存器 122 的起始位随缓冲起点不同，"长度 × 8 − 起始位"（从宏块数据起点到缓冲末尾的位数）不变：解码探针交给本库的第 0 个 VOP 从 VOP 起始码起，对照台交给 MPP 的第 0 个包从 VOS 起、多出序列头的字节，两边的寄存器 64、51、122 指向码流里的同一位、结束在同一字节。

寄存器 50、52 与四抽头系数（59 的 −1、3、−6 与 153 的 20）两种格式相同，MPP 两支写同一组 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:327-330][参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:201-204]`。寄存器 57 的 `pic_inter_e` 非 I-VOP 都置位；`pic_b_e`、`write_mvs_e` 与 `pic_interlace_e` 只在 MPEG-4 写——短头没有 B-VOP、没有场自适应编码，MPP 的 H.263 一支不写这几位。寄存器 61、62 在 MPEG-4 的三种 VOP 都写：量化表每幅图都读，直接模式缓冲 P-VOP 由硬件写、B-VOP 读，I-VOP 也指向缓冲、不留地址 0（MPP 三支都写 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:167-201]`）；短头不用这两样，保持 0（MPP 的 H.263 一支不写）。

寄存器 120 的低段按格式分支。MPEG-4 写 `topfieldfirst_e`，只在隔行时取 `top_field_first`、逐行清 0——MPP 只在隔行分支里写 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:211-215]`，本库恒写、值按隔行截断，逐行时同一结果。短头写宽高对 16 的余数，短头的尺寸可以不是 16 的倍数 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:61-64]`。MPEG-4 一支不写余数：MPP 只在 DivX 版本 4（`custorm_version == 4`）写余数 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:86-92]`，DXVA 不给 DivX 版本，没有按版本开关余数的依据。寄存器 120 的 alt_scan 位（bit6）MPEG-4 不写：MPP 注明按 C 模型只置寄存器 136 的 bit19 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:95-100]`。

寄存器 122：MPEG-4 写 `vop_time_increment_resolution`、`intra_dc_vlc_thr` 与 `quant_type`；短头只写同步标记使能与起始位——规范要求短头时 `vop_time_increment_resolution` 为 0 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 的 vop_time_increment_resolution 成员说明]`，本库写 0、不信入参。

参考选择：131、148 装前向参考，134、135 在 B-VOP 装后向参考、其余写当前帧。I-VOP 的四个寄存器都写当前帧：规范要求 I-VOP 的两个参考号为 `0xFFFF`（"没有这个参考"），不取表 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 的 wForwardRefPictureIndex、wBackwardRefPictureIndex 成员说明]`。短头的 134、135 与 MPEG-4 一样写当前帧：MPP 的 H.263 一支不写这两个寄存器 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:95-121]`，本库写当前帧——与 MPEG-4 的 P-VOP 同一写法，IOMMU 下不留地址 0；61、62 保持 0 则照 MPP。

寄存器 136 的 `prev_pic_type` 是与参考不同的一处：MPP 读解析器记下的上一参考 VOP 类型 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:217]`，本库没有跨帧状态，按参考表面的 `VopType` 判——P-VOP 取前向表面、B-VOP 取后向表面，表面最近解进的是 P 型 VOP（`VopType == 1`）时写 1，I-VOP 写 0。`VopType` 由前端在本帧提交成功后按表面号记（B-VOP 不作参考，值为 2 的表面不会作参考出现），本库只读。f_code：I-VOP 写 1（硬件不读运动矢量仍要合法值，MPP 的 I-VOP 一支同此），P、B 取 `vop_fcode_forward`；B-VOP 的后向两个半字节取 `vop_fcode_backward`，`rounding` 写 0（B-VOP 的舍入由直接模式的算式固定，不取码流的 `vop_rounding_type`）；`quarter_sample` 与 `alternate_vertical_scan_flag` 直取。短头：`rounding` 写 0、f_code 前向写 1、`prev_pic_type` 只在 P-VOP 按前向表面判 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:68][参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2.c:118-120]`。寄存器 137～139 只在 B-VOP 写三个比值（DXVA 的 `TRB[0]`、`TRD[0]`，规范写渐进 B-VOP 只用第 0 对 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 的 TRB、TRD 成员说明]`）。

## MPEG-4 入口

`vcodec_mpeg4_build` 每帧调一次，按"核对 → 布局 → 写量化表 → 映像 → 发出"的次序做完整份作业：先按次序核对输入，算布局，MPEG-4 写 128 字节量化表（短头不写），算映像，发出格式 `0x201`（MPEG-4）或 `0x202`（H.263 短头）的写表，成功时才填出参的格式号与本帧 `VopType`。判定次序与原因码：

1. 指针：`In`、`Pp`、`Slices`、`Surfaces`、`Priv` 依次核，空的报 `POINTER`；MPEG-4（非短头）时 `QtableCpu` 为空报同一码，短头不用量化表、空的不算。
2. `vop_coded` 为 0（N-VOP）报 `NOT_CODED`：N-VOP 不起作业，由调用方把前向参考的原生缓冲拷到当前表面 `[SDK: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 的 vop_coded 成员说明]`。
3. `vop_coding_type` 为 3（S-VOP），或短头时为 2（B）报 `VOP_TYPE`：硬件没有 S-VOP 与短头 B-VOP 的寄存器写法，短头的 134、135 也按当前帧写，放进 B 分支会取后向参考。
4. MPEG-4 的 `sprite_enable`、`data_partitioned`、`reversible_vlc`、`reduced_resolution_vop_enable` 任一非 0 报 `TOOL`，字段名是第一个非 0 的那个：硬件没有对应的寄存器。
5. `vop_quant` 不在 1～31 报 `QUANT`。
6. `vop_width`、`vop_height` 交 `vcodec_vdpu121_layout`，越界报 `SIZE`，字段名按宽或高是 `pic.width`、`pic.height`，取值是像素数。
7. MPEG-4 且 `quant_type` 为 1 时，`Qm` 为空或 `bNewQmatrix[0]`、`[1]` 有 0 报 `QMATRIX`（规范要求每幅图显式交矩阵，见上一节）。
8. 片表：片数为 0 报 `SLICE_COUNT`；逐片核 `wBadSliceChopping` 报 `SLICE_CHOP`；第一片的 `bStartCodeBitOffset` 大于 7、宏块数据起点 `B / 8` 已达到或越过 `StreamLength`、或某片的末尾（位置加位长向上取整到字节）越过 `StreamLength` 报 `SLICE_RANGE`。
9. B-VOP 的 `TRD[0]` 为 0、`TRB[0]` 为 0 或 `TRB[0]` 不小于 `TRD[0]` 报 `TRB`（见上一节）。
10. 码流地址不是 8 字节对齐；MPEG-4 时量化表或直接模式缓冲地址不是 64 字节对齐，报 `ALIGN`。
11. 当前表面、P 与 B 的前向、B 的后向表面号不小于 128 或没有原生缓冲报 `SURFACE`；I-VOP 的参考号是 `0xFFFF`（"没有这个参考"），不取表。
12. 发出失败报 `WTAB`，`SubCode` 与 `Reg` 取核对层的出参。

设计选择与理由：

- 短头不收量化表指针与直接模式缓冲地址：短头固定 8x8 量化、没有直接模式，映像里寄存器 61、62 写 0，地址对齐也不判。`QtableCpu` 为空在短头不算指针错。
- 直接模式运动矢量缓冲每个解码器一块，P-VOP 由硬件写、B-VOP 读：B-VOP 读到的是最近一个 P-VOP 的矢量，正是后向参考的矢量；后向参考是 I 时由 `prev_pic_type` 告诉硬件。
- 出参只在发出成功后填：拒绝与发给硬件失败都不改调用方的 `Out`。`VopType` 由调用方在作业提交成功之后记到当前表面号（库不写表面表）。
- 量化表写在发出之前：发出失败时作业槽的辅助块不会提交，写了也无害。
- 码流地址 8 字节、量化表与直接模式缓冲 64 字节对齐：与辅助块按 64 字节取整的布局一致 `[推断]`。

## VP8 帧头

VP8 的第一分区帧头由库在 CPU 上用布尔解码器走读：DXVA 给概率、分段、滤波、量化与分区个数，不给布尔解码器的续读状态与 DCT 分区表，而硬件要从控制分区继续读码流，这两样必须自己解。帧头第一层只解帧标记、关键帧头与布尔解码器本身；帧头字段的走读次序与分区表归走读层。

布尔解码器的算式照 MPP：初始化取前 4 字节大端拼成 32 位窗口、区间 255，解一位按 `split = 1 + (((Range − 1) × Prob) >> 8)` 拆区间，区间不足 `0x80` 时左移规格化并把新字节并入窗口低位 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:38-107]`。概率 128 的字面量走通用算式，与 MPP 对 128 的专用算子 `vp8hwdDecodeBool128` 同值（`split = (Range + 1) >> 1`）`[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:110-160]`。与 MPP 的一处差别：MPP 读尽输入后停止并入并标记流错误，本库把越过分区的字节按 0 读——并入 0 与停止并入对状态的作用相同，而使结果只取决于第一分区；帧头是否越出第一分区由走读层按已移出的位数判，解码器本身不判。

帧标记按 RFC 6386 第 9.1 节：3 字节小端，1 位类型（0 是关键帧）、3 位版本、1 位显示、19 位第一分区长度 `[参考: ext-src/rfc6386/rfc6386.txt:1664-1692]`；关键帧在标记后另有 7 字节——起始码 `9D 01 2A`、宽高各 2 字节小端，低 14 位是尺寸、高 2 位是缩放 `[参考: ext-src/rfc6386/rfc6386.txt:1719-1729]`。版本号 RFC 只定义 0～3 四种档次 `[参考: ext-src/rfc6386/rfc6386.txt:1671-1672]`，大于 3 的按未定义格式拒绝；第一分区长度为 0 或加上偏移越出帧拒绝。

两张常量更新概率表是码流事实，帧头走读以它们的对应项读概率更新标志：`coeff_update_probs` 1,056 项（RFC 第 13.4 节 `[参考: ext-src/rfc6386/rfc6386.txt:3819]`）、`mv_update_probs` 38 项（第 17.2 节 `[参考: ext-src/rfc6386/rfc6386.txt:6174]`），与 MPP 的 `CoeffUpdateProbs`、`MvUpdateProbs` 同一张 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_data.h:63][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_data.h:30]`。表定义在 `vcodec_vp8_hdr.c`、声明在 `vcodec_vp8.h`，与公共 Z 字形表同法，单测核项数与抽样项。

第一分区帧头的走读次序照 RFC 6386 第 19.2 节，MPP 的 `vp8_header_parser` 是同一次序 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:818-1000]`：关键帧先色彩空间与钳位；分段使能时段特征数据与段图概率；滤波类型、档位与锐度；按宏块的滤波差值；DCT 分区数；量化索引；刷新与符号偏置；1,056 个系数概率更新；跳块标志；帧间帧最后是三个模式概率、两组模式树概率与 38 个运动矢量概率更新。走读只为三样输出：布尔解码器的续读状态、DCT 分区表，以及与 DXVA 核对用的滤波、量化、跳块字段；分段、差值与概率更新的取值只为走完位流而解，不保存——概率、分段、滤波、量化一律取 DXVA 的值，存了也不用。

控制分区续读位取 `CtrlBit = FirstPartOffset × 8 + s + 8`，s 是走完帧头时已从窗口移出的位数。MPP 由并入位置反推：`pos × 8 + (8 − count)` 是 s 加窗口预读的 4 字节，关键帧再加关键帧头的 56 位 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:495-503]`，展开后与本库的算式代数相等。

帧头是否越出第一分区按已移出的位数判（s 越过 `FirstPartSize × 8` 即拒绝），不按并入位置判：解码器预读最多 4 字节，并入位置比实际用到的位置靠前。分区判定照第 9.5 节：大小表在第一分区之后，n−1 项、每项 3 字节小端；分区 0 起于大小表之后，分区 i 起于前一分区的终点，最后一个分区到帧尾。大小表或任一分区终点越出帧拒绝；最后一个分区长度可以为 0，MPP 要求最后一个分区的起点严格小于帧长 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:1181]`，本库照参考脚本放行长 0 的尾分区。

## VP8 概率表与帧级寄存器

概率表辅助缓冲 1,208 字节，布局与两份参考逐字节相同（主线 `hantro_vp8.c` 的 `hantro_vp8_prob_update`、MPP `hal_vp8d_vdpu2.c` 的 `hal_vp8hw_asic_probe_update`）：前三段各 8 字节——跳块、帧内与段树概率一段，亮度与色度模式概率一段，运动矢量概率两段；系数概率按 (i,j,k) 分 96 组，前 4 项排 56 起的 4 字节一档、后 7 项排 440 起的 8 字节一档（末位补 0）。运动矢量概率的下标在表里散开：两个上下文的 is_short、sign 两对与短到长的两支交错排 16 起，各上下文的 9～16 八项排 24 起，2～8 七项加一个 0 排 40 起。DXVA 的 `vp8_coef_update_probs`、`vp8_mv_update_probs` 名字带 update，语义是当前帧用的概率——前向概率更新是累计的，更新对后续各帧一直生效，宿主每帧交的是累计后的结果 `[SDK: ext-src/ms-dxva-specs/DXVA_VPx.pdf 的 vp8_coef_update_probs、vp8_mv_update_probs 成员说明]`，本库原样抄进表里，不做累计。

帧级寄存器（滤波、量化、分段、模式与参考差值、版本相关位与六抽头）写法照主线 `cfg_lf`、`cfg_qp`、`cfg_tap` 与 MPP `gen_regs`：不分段时段 0 用整帧的 `filter_level` 与 `base_qindex`、其余段为 0；分段时按 DXVA 的 `mb_segement_abs_delta` 取绝对值或差值，差值加整帧基值。MPP 解析器把"段特征模式"装进自己的 `update_mb_segmentation_data` 字段、把量化基值装进 `y1ac_delta_q` 字段，语义错位 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:523-533]`，本库直接读 DXVA 的字段、语义以主线为准。五个量化差值按 y1dc、y2dc（寄存器 130）、y2ac、uvdc（151）、uvac（152）的次序写 5 位补码低位，滤波差值写 7 位补码低位。

与两份参考不同的一处，理由如下：

- 分段绝对值模式也钳位：参考在绝对值分支写原值、靠 6 位与 7 位字段宽截断，差值分支钳到 0～63 与 0～127；本库两种模式都钳。合法输入两种写法相同；越界的 CHAR 输入钳位后的值仍在字段范围内、对硬件有意义，截断则取到无意义的低位。

六抽头系数照 RFC 6386 第 16 页的 8 行滤波器，只在 version 0 写（帧标记的版本号大于 3 已在入口拒绝，到映像层 version 只取 0～3，与两份参考的 `version & 3 == 0` 等价）。每行第 1～4 列进 10 位字段、按行优先依次落在寄存器 59、153～158、125～127 与 128 的高段，列 0、5 只有 2、4、6 行非 0、进 128 的六个 2 位字段；两份参考用同一张位置表 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:179-230]`。10 位与 2 位都先转 `uint32_t` 再按字段宽截断，即补码低位。

## VP8 映像

`vcodec_vp8_img` 自己调 `vcodec_vdpu121_img_init` 与 `vcodec_vp8_img_lfq`，调用方给 DXVA 输入、解析结果与布局：入口、单测与探针用同一条路径得到完整映像，单测直接比全部 109 项。映像是纯函数，假定输入已经入口核对过，没有拒绝出口。

作业层的写法照主线 `rockchip_vpu2_hw_vp8_dec.c` 的 `cfg_parts`、`cfg_ref`、`cfg_buffers` 与 MPP `hal_vp8d_vdpu2.c` 的 `hal_vp8d_dct_partition_cfg`（分区地址与起始位、两个长度、参考与分段图的落位同 MPP：分区 0 装寄存器 64，1～5 装 140～144，6、7 装 146、147，起始位落 122、121、150）。MPP 的解析层 `vp8hwdSetPartitionOffsets` 计算出的 `dctPartitionOffsets` 不含关键帧头的 7 字节，hal 里再加 `extraBytesPacked` 补回 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:1154-1177][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:232-320]`；本库的 `Hdr->PartOffset` 已是帧内绝对偏移（走读层算），两步合成一步。

与两份参考不同的四处，理由如下：

- 一切码流偏移先加 `BSNALunitDataLocation` 再做 8 字节对齐：DXVA 的帧可以不在码流缓冲起点，寄存器要的是缓冲内 8 字节对齐的绝对地址，先加再对齐才与硬件的读法一致；两份参考的帧总在缓冲起点，`Loc` 为 0 时与本库等价。前端照 VP9 的做法把帧复制到码流块偏移 0，那时 `Loc` = 0。
- DCT 分区的个数与位置取码流解出的 `Hdr`（`PartCount`、`PartOffset`）：硬件按分区地址读码流，分区表在码流里；DXVA 的 `log2_nbr_of_dct_partitions` 只在入口与码流解出值比对、不一致只报告，不进寄存器。MPP 取自己解出的值，同一取舍。
- 关键帧的三个参考寄存器（131、136、137）都写当前帧：关键帧不读参考，当前帧总是已映射的地址，不越界。MPP 写"当前帧 + 宏块数"，含义没有查到；主线按时间戳找参考、找不到写当前帧 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_vp8_dec.c:446-480]`。
- `stream1_len`（寄存器 124）自对齐基准数到第一分区终点再加 1，`stream_len`（寄存器 51）的对齐余数按分区 0 的起点算：MPP 的写法 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:253-265]`；主线少 1、余数按分区大小表的起点 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_vp8_dec.c:384-400]`。照 MPP 是取上界，厂商在这块硬件上用。

参考选择：关键帧三个都写当前帧；帧间帧按 `lst_fb_idx`、`gld_fb_idx`、`alt_fb_idx` 取，号 `0x7F`（DXVA 的"无效"）写当前帧；136、137 的 bit0 写黄金帧、替代帧的符号偏置，149 的 bit0、bit1 写分段使能与段图更新——地址寄存器的低位兼作标志，主线 `cfg_ref`、`cfg_buffers` 同此。有效表面号而 `Luma` 为 0 的输入由入口拒绝，映像函数不再判。

控制分区：续读位的绝对位号是 `Loc × 8 + CtrlBit`，寄存器 145 装 8 字节对齐基准的地址、寄存器 122 的 `STRM1_START_BIT` 装基准内的位号，连同走读解出的布尔窗口与区间一起交硬件；第一分区的余长 `STREAM1_LEN` 与分区数 `COEFFS_PART_AM` 装寄存器 124。

## VP8 入口

`vcodec_vp8_build` 每帧调一次，按"核对 → 解析帧头 → 与 DXVA 比对 → 写辅助缓冲 → 布局 → 映像 → 发出"的次序做完整份作业：先按次序核对输入，再在 CPU 上走读第一分区的帧头，把码流解出值与 DXVA 比对，通过后关键帧清分段图、写概率表、算映像、发出格式 `0x20A` 的写表，映像发出成功之后才填出参。

判定次序（每条填原因码、字段名与取值）：

1. 指针：`In`、`Pp`、`Slice`、`StreamCpu`、`Surfaces`、`ProbCpu`、`SegmapCpu`、`Priv` 依次核，空的报 `POINTER`，字段名写空的那个参数。
2. 片：`wBadSliceChopping` 非 0，或片的位置加片长越出 `StreamLength`（64 位算）报 `SLICE`。
3. 宽高取 DXVA 的 `width`、`height` 交 `vcodec_vdpu121_layout`，越界报 `SIZE`；调用方给的分段图字节数小于布局的 `SegmapSize` 报同一码。
4. 码流地址不是 8 字节对齐、概率表或分段图地址不是 64 字节对齐报 `ALIGN`。
5. 帧头解析的拒绝原样返回（`FRAME_SHORT`～`PARTITION`）。
6. 帧标记四项与 DXVA 不符报 `TAG`：依次核 `frame_type`（DXVA 的 0 是关键帧）、`version`、`show_frame`、`first_part_size`，取值是码流一侧。
7. 关键帧的宽或高与 DXVA 不符报 `DIMENSION`。
8. 当前表面没有原生缓冲报 `SURFACE`；帧间帧三个参考里号小于 `0x7F` 而没有原生缓冲的同样报；号 `0x7F`（DXVA 的"无效"）不拒绝，映像里填当前帧。
9. 发出失败报 `WTAB`，`SubCode` 与 `Reg` 取核对层的出参。

不拒绝的比对：依次比 `log2_nbr_of_dct_partitions` 与走读的 `Log2Parts`、`filter_level`、`filter_type`、`sharpness_level`、`mb_no_coeff_skip`、`base_qindex` 与 `YAcQi`，第一个不符的字段名与两侧取值写进出参，全部相符时 `Mismatch` 为 NULL。

设计选择与理由：

- 只有帧标记四项与关键帧尺寸不符时拒绝，其余解出值不符只报告。帧标记决定硬件走哪条解码路径、关键帧尺寸决定输出缓冲与宏块数，对不上会解错或写越界；概率、分段、滤波、量化一律取 DXVA 的值 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:818-1000]`，码流一侧的解出值只作诊断，前端把 `Mismatch` 写成一行 D 级日志。这是与两份参考都不同的一处：两份参考只有一个来源，没有两处比对。
- 布局用 DXVA 的 `width`、`height`：DXVA 给的是本帧的编码宽高，帧间帧也有 `[SDK: ext-src/ms-dxva-specs/DXVA_VPx.pdf 的 width、height 成员说明]`，不必分关键帧与帧间帧两种取值；关键帧的尺寸在比对之后以码流为准。
- 关键帧把分段图整块清 0：分段图跨帧持久，硬件在 `update_mb_segmentation_map` 为 0 时读上一帧的图；关键帧重建整张图，未写到的块取确定值。两份参考都在关键帧清整块（主线 `rockchip_vpu2_vp8_dec_run`、MPP `hal_vp8d_vdpu2.c` 的 `gen_regs`）。清 0 的前提是调用方在关键帧之前 CPU 等本解码器上一个作业完成，这一步在前端做。
- 概率表与分段图写在发出之前：作业不提交时作业槽的辅助块不会进硬件，写进去无害；代价是成功路径只有一条，出参只在最后填。
- 码流地址与两块辅助缓冲的对齐要求：硬件从 64 位对齐的窗口读码流，不足 8 字节的部分由起始位补；概率表与分段图的布局按 64 字节取整，传给硬件的地址必须与布局的取整一致。

## 寄存器定义的组织

字段常量按 `VDPU121_R<寄存器号>_<名>_SHIFT` 与 `VDPU121_R<寄存器号>_<名>_WIDTH` 命名，只给起始位与位宽，不给掩码；拼字走 `VDPU121_PACK` 或 `VDPU121_FIELD`。三种格式含义相同的字段不带格式段；只在某一种格式出现、或同一位在别的格式另有含义的字段带格式段 `M2`（MPEG-1/2）、`M4`（MPEG-4 Part 2 与 H.263 短头）、`VP8`。寄存器 120 的 `[6:0]` 因此按格式分别给宏：MPEG 系是 bit6、bit5 的扫描与场序，VP8 是 `[5:3]`、`[2:0]` 的宏块数高位；MPEG-4 的 `[22:19]`、`[10:7]` 两个宽高余数同样按格式给宏。整字地址寄存器只给寄存器常量，定义成 `VDPU121_REG(n)`。地址寄存器 136、137、149 除整字地址外还各带低位标志：136 是黄金帧的符号偏置，137 是替代帧的符号偏置，149 是段使能 `[0]` 与段图更新 `[1]`。头按公共段、MPEG-1/2 段、MPEG-4 段、VP8 段排列，段内按寄存器号升序。

字段的起始位与位宽从 MPP 的寄存器结构按字序与位序计算，再与主线逐个核对。两份参考写法不同的两处按下面取：

- 寄存器 53 取起始位 0、位宽 4。MPP 的 MPEG-1/2 结构把整字声明成一个 32 位成员 `sw_dec_mode` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:56]`，MPEG-4 结构是 `reg53_dec_mode` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:53]`；主线按 `VDPU_REG_DEC_CTRL0_DEC_MODE(x) (((x) & 0xf) << 0)` 取低 4 位 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:331]`，厂商内核按 `VDPU2_GET_FORMAT(x) ((x) & 0xf)` 取格式号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:41]`。
- 寄存器 58 取起始位 0、位宽 1。MPP 的 MPEG-4 结构是 `sw_soft_rst : 1` 加 31 位保留 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:120]`，VP8 结构把整字声明成 `reg58_soft_rest` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:130]`；主线只有偏移 `VDPU_REG_SOFT_RESET 0x0e8` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:386]`，复位时写 1。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 字段常量只给起始位与位宽 | 与公共层同一选择；拼接只走一个宏，掩码不会在调用方各写一遍而写错 | 设计初稿写的 `_SHIFT/_MASK` | `[推断]` |
| 同一寄存器在不同格式下含义不同时按格式分别给宏 | 寄存器 120 的低位在 MPEG 系是扫描与场序、在 VP8 是宏块数高位，通用名会让调用方按格式换算 | 一个寄存器一组通用名，调用方按格式换算 | `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:146-151]` |
| `VDPU121_FIELD` 按字段名拼 | 格式包拼字时只写一次字段名 | 调用方各写一次 `_SHIFT`、`_WIDTH`，易写成两个字段的 | `vdpu121_regs.h` 的 `VDPU121_FIELD` |
| 布局只有一个原因码 `SIZE`、出参可省 | 调用方本来就有宽高的取值，写拒绝原因时带上即可；`L` 为 NULL 时仅核尺寸 | 按下限与上限分两个码 | `[推断]` |
| 映像不核对格式号、按字段截断 | `void` 函数没有出错出口，截断让结果只取决于入参、不会越界写到别的字段 | 核对取值并返回错误 | `[推断]` |
| VP8 布尔解码器越过分区的字节按 0 读 | 并入 0 与 MPP 的停止并入对状态的作用相同；结果只取决于第一分区，越界由走读层判 | 读尽即标记流错误并停止（MPP 的 `strmError`） | `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:88-95]` |
| VP8 两张常量更新概率表取外部链接并在头里声明 | 单测直接核项数与抽样项（与公共 Z 字形表同法）；走读按下标遍历，维度在编译期锁住 | 全 static 藏在 `.c` 里，单测够不着 | `[推断]` |
| VP8 分段绝对值模式与差值模式都钳到字段范围 | 合法输入两种写法相同；越界的 CHAR 输入钳位后的值仍在字段范围内，截断取到无意义低位 | 绝对值分支写原值靠 6 位、7 位字段宽截断（两份参考的做法） | `[推断]` |
| 映像发出的 107 条每帧全发，值非 0 的地址寄存器才标地址 | 硬件寄存器在作业之间保持；全发让每帧不依赖上一帧，也省去"这一帧改过哪些寄存器"的记录 | 只发本帧用到、值非 0 的寄存器 | `[推断]` |
| 地址判定取共享头，库里不另存地址表 | 写表核对只留一份：内核与库用同一张表，改表只改一处 | 设计初稿的 `vcodec_vdpu121_addr_regs` 两张表 | `vcodec_wtab_is_addr` |
