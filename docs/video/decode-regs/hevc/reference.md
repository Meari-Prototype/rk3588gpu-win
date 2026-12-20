# HEVC 的接口

本文件写 HEVC 解码寄存器库的缓冲布局、私有表的四段偏移与行缓冲块、CABAC 表的生成与位置对应、SPS/PPS 格的位与来源、缩放表的布局与对角线扫描次序、片头解析的范围与字段、参考集表的布局与写法、参考与 POC 的写法，以及各层的原因码与出参。设计理由见 [design.md](design.md)。

## 1. 缓冲布局

`vcodec_hevc_layout(Width, Height, BitDepth, CtbSize, Stride, HeightAligned, StreamLength, &Layout, &Err)` 算输出表面、每帧 colmv、行缓冲块、私有表与码流的长度，调用方按这些数分配。`Width`、`Height` 是图像的像素尺寸；`BitDepth` 取 8（Main）或 10（Main10）；`CtbSize` 取 16、32 或 64；`Stride` 是调用方按输出表面自己的布局给的行距（字节）；`HeightAligned` 是按 8 行对齐后的高度，本函数核对这两项而不计算；`StreamLength` 是这一帧码流的字节数。出错时返回原因码，`Err` 给出字段名与取值；`Layout` 可省（NULL），省时只做参数核对。

尺寸界：宽 64～8192、高 64～4352，超出写原因拒绝。

拒绝的原因码与出参：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `SIZE_MIN` | 宽或高小于 64 | `width` 或 `height` |
| 2 | `SIZE_MAX` | 宽超过 8192 或高超过 4352 | `width` 或 `height` |
| 3 | `BIT_DEPTH` | 位深不是 8 或 10 | `bit_depth` |
| 4 | `CTB` | CTB 不是 16、32 或 64 | `ctb_size` |
| 5 | `STRIDE` | 行距不是 16 的倍数，或行距 / 16 超过 `0xFFFF`（reg018、reg019 的字段宽 16 位） | `stride` |
| 6 | `STRIDE_SMALL` | 行距小于 `align(字节宽, 64)` | `stride` |
| 7 | `HEIGHT_ALIGN` | 对齐高度不是 8 的倍数，或 `行距 × 对齐高度 / 16` 不小于 `2^28`（reg020 的字段宽 28 位） | `aligned_height` |
| 8 | `HEIGHT_SMALL` | 对齐高度小于 `align(高, 8)` | `aligned_height` |

`Err.Value` 是该字段的取值。判定的先后：宽的下限与上限、高的下限与上限、位深、CTB、行距的两判、对齐高度的两判、亮度平面的上界。行距与对齐高度的核对由公共的 `vcodec_layout_surface`（对齐步长 8）完成，见 [common/reference.md](../common/reference.md) 第 3.1 节。

### 1.1 输出表面

| 字段 | 算法 | 用途 |
|---|---|---|
| `ByteWidth` | 8 位为 `Width`；10 位为 `ceil(Width × 10 / 8)` | 亮度一行的字节数 |
| `Stride` | 调用方给的 `Stride`，须是 16 的倍数且不小于 `align(ByteWidth, 64)` | 行距（字节） |
| `StrideUnits` | `Stride / 16` | 写 reg018（亮度）与 reg019（色度） |
| `HeightAligned` | 调用方给的 `HeightAligned`，须是 8 的倍数且不小于 `align(Height, 8)` | 按 8 行对齐后的高度 |
| `YSize` | `Stride × HeightAligned` | 亮度平面大小 |
| `YSizeUnits` | `YSize / 16` | 写 reg020 |
| `ChromaOffset` | `YSize` | 色度起点，紧接亮度 |
| `ChromaSize` | `Stride × HeightAligned / 2` | 色度为 4:2:0，行数是亮度的一半 |
| `SurfaceSize` | `YSize + ChromaSize` | 整个表面 |

行距与亮度平面大小的寄存器值以 16 字节为单位，reg018、reg019 写行距 / 16，reg020 写亮度平面大小 / 16 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:956-969]。

10 位的输出是 RK 紧凑 10 位：每 4 个像素 5 字节，像素之间没有空隙，与 P010 不同 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_sps.c:585-586]。一行是一条低位在前的位串，亮度与色度两个平面排法相同，色度按 U、V 交替；本库的字节宽按 `ceil(宽 × 10 / 8)`。MPP 给输出表面自算行距，取 `align(编码宽, 64) × 位深 / 8` 再按 256 取整，纵向按 8 行对齐 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_dpb.c:83-84][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:114-117]；本库的行距由调用方给（D3D11 的解码纹理与探针的表面各有自己的布局），核对 16 的倍数与 `align(ByteWidth, 64)` 的下界。MPP 的 256 取整与 FBC 头行距本库不用，因为本库不使用 FBC 输出。

### 1.2 每帧 colmv

colmv 每帧一块。按 MPP 的压缩布局算，用公共函数 `vcodec_layout_colmv_compressed`（算法见[公共层的缓冲布局](../common/reference.md)第 3.2 节）：段宽 = `16384 / CTB`，段高 = CTB，段数宽 = `ceil(宽 / 段宽)`，段数高 = `ceil(高 / 段高)`，段头 = `align(段数宽, 16) × 段数高`，载荷 = 段数宽 × 段数高 × 64 × 16 字节，两者之和按 128 字节向上对齐 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:914][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:198-220]。

| CTB | 段宽（像素） | 段高（像素） |
|---|---|---|
| 16 | 1024 | 16 |
| 32 | 512 | 32 |
| 64 | 256 | 64 |

当前帧的 colmv 地址写 reg131（`0x20C`）。colmv 与参考 colmv 的地址段与 H.264 相同（reg131、reg164～179、reg181～196）。

### 1.3 私有表

每个在途作业一块，四段各按 4 KiB 对齐。偏移是本库自定，写表里的地址取这里的偏移；CABAC 段的大小按 3 种 initType 与 52 个 QP 取整，其余三段的偏移与 MPP 的第一个信息槽相同 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:89-99]。

| 段 | 大小（字节） | 对齐 | 偏移 | 地址寄存器 |
|---|---|---|---|---|
| CABAC 表 | 27,456（3 × 52 × 176） | 4 KiB | 0 | reg197（`0x314`） |
| SPS/PPS 格 | 7,168（64 × 112） | 4 KiB | 28,672 | reg161（`0x284`） |
| 参考集表 | 3,200（32 × 4 + 64 × 48） | 4 KiB | 36,864 | reg163（`0x28C`） |
| 缩放表 | 1,360（1,248 + 96 + 12 + 4） | 4 KiB | 40,960 | reg180（`0x2D0`） |
| 合计 | 45,056 | — | — | — |

- CABAC 表 27,456 字节 = 3 × 52 × 176，按 4 KiB 取整到 28,672 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:722][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:89-99]。
- SPS/PPS 每项 112 字节（14 × 64 位），写 64 项 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:219-442]。
- 参考集表 3,200 字节：先 32 个长期项（每个 4 字节），再 64 个短期集合（每个 48 字节）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:300-359]。
- 缩放表按 `scalingFactor_t` 的布局 1,248 + 96 + 12 + 4 = 1,360 字节 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_ctx.h:94-106][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:411-429]。

四段的偏移、大小与总长在 `vcodec_hevc.h` 的 `VCODEC_HEVC_PRIV_*` 常量与布局出参 `Priv` 里。

### 1.4 行缓冲块

解码器级一块，十类与 H.264 同一次序、同一套系数：宽、高先各按 64 向上对齐，每类 `align(系数 × 维度, 64)` 依次排进一块。算式与系数表见[公共层的缓冲布局](../common/reference.md)第 3.3 节（公共函数 `vcodec_layout_rcb`，H.264、VP9 与 HEVC 共用）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-73]。

MPP 的 HEVC 在基础系数之上另按位深、tile 数与 CTB 细化每类的大小（`h265d_refine_rcb_size`），细化值只用于 SRAM 的分配；本库不用 SRAM，按基础系数计算出的段排偏移即可 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:665-811]。十类分别写 reg133～142，块地址加该类的块内偏移。

### 1.5 码流长度

`StreamSize = align(StreamLength, 16) + 64`。硬件从码流的起点自己解析参数集与片头，reg016 写补齐后的长度，补齐的字节清 0；码流的起始地址写 reg128、reg129 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:944-954][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1015-1047]。`StreamLength` 取调用方的片表，按 H.265 附录 B.3 每片到 NAL 末尾为止，不含下一个四字节起始码的 `zero_byte` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 273～274 页]。MPP 的 NAL 切分把下一个四字节起始码的 `zero_byte` 计入前一个片段 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_flow.c:1279-1342][参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_syntax.c:422-456]，它的码流长度每片多 1 字节，补齐后的 reg016 与本库相同或大 16 的倍数；多出的 0 字节与补齐的 0 无法区分，两种长度硬件都能解 [推断]。

## 2. 原因码与出参

布局函数返回 `VCODEC_HEVC_LAYOUT_OK`（0）或第 1 节表里的原因码；`vcodec_hevc_layout_reason_name(Code)` 给出短名（`SIZE_MIN`、`STRIDE_SMALL` 等），未知码返回 `"?"`。出参 `VCODEC_LAYOUT_ERROR` 与 H.264、VP9 的布局共用：`Code` 与返回值相同，`Field` 是字段名（静态字符串），`Value` 是该字段的取值 [参考: mesa 的 src/rockchip/vcodec/vcodec_layout.h:109-113]。调用方据此写自己日志里的拒绝原因。

## 3. CABAC 表

`vcodec_hevc_priv_init(Cpu, Size, Err)` 在私有表偏移 0 生成 CABAC 表，占 27,456 字节 = 3 种 initType × 52 个 QP × 176 字节；其余三段（SPS/PPS、参考集、缩放表）清 0。initType 0 为 I、1 为 P、2 为 B；表按 initType、QP 依次排，一行 176 个字节属于同一个 QP。`Err` 可省（NULL）；`Cpu` 为空时返回 `VCODEC_HEVC_REJ_PRIV_NULL`，`Field` 为 `"priv.cpu"`、`Value` 为 0；`Size` 小于 45,056 时返回 `VCODEC_HEVC_REJ_PRIV_SIZE`，`Field` 为 `"priv.size"`、`Value` 为传入的 `Size`。

initValue 导入自 HM 参考软件的 `ContextTables.h`（文件 `vcodec_hevc_cabac.c` 的版权行与许可是该文件的 BSD-3-Clause 全文）。该文件的行按 B、P、I 三种 slice 排，本库取 initType 为 0、1、2 时依次读第 2、1、0 行。

### 3.1 生成算式

每个字节由规范 9.3.2.2 的算式从 initValue 与 QP 得出 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 206～208 页]：

| 步 | 算式 |
|---|---|
| 1 | `slopeIdx = initValue >> 4`；`offsetIdx = initValue & 15` |
| 2 | `m = slopeIdx * 5 - 45`；`n = (offsetIdx << 3) - 16` |
| 3 | `preCtxState = Clip3(1, 126, ((m * Clip3(0, 51, QP)) >> 4) + n)` |
| 4 | `valMps = preCtxState <= 63 ? 0 : 1`；`pStateIdx = valMps ? preCtxState - 64 : 63 - preCtxState` |
| 5 | 字节 = `(valMps << 6) \| pStateIdx` |

式中的 QP 是 SliceQpY（片的亮度 QP），硬件表按 0～51 的顺序排列每行的 52 个字节。`Clip3(a, b, x)` 把 x 限制在 a～b；`m * QP` 为负时，式中的右移按向下取整。

### 3.2 位置与上下文

176 个位置与 initValue 的对应按 MPP 的成品表反推；位置 165～175 是行末的 0，不取 initValue。每个位置的来源是下表所列 HM 数组的一列，列号从 0 起：

| 位置 | HM 的数组与列 | 上下文 | 依据 |
|---|---|---|---|
| 0 | `INIT_SAO_MERGE_FLAG[0]` | `sao_merge_left_flag` 与 `sao_merge_up_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:444-449] |
| 1 | `INIT_SAO_TYPE_IDX[0]` | `sao_type_idx_luma` 与 `sao_type_idx_chroma` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:452-457] |
| 2～4 | `INIT_SPLIT_FLAG[0..2]` | `split_cu_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:180-185] |
| 5 | `INIT_CU_TRANSQUANT_BYPASS_FLAG[0]` | `cu_transquant_bypass_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:171-178] |
| 6～8 | `INIT_SKIP_FLAG[0..2]` | `cu_skip_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:188-193] |
| 9 | `INIT_PRED_MODE[0]` | `pred_mode_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:220-225] |
| 10～13 | `INIT_PART_SIZE[0..3]` | `part_mode` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:212-217] |
| 14 | `INIT_INTRA_PRED_MODE[0]` | `prev_intra_luma_pred_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:228-233] |
| 15～16 | `INIT_CHROMA_PRED_MODE[0..1]` | `intra_chroma_pred_mode` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:236-241] |
| 17 | `INIT_QT_ROOT_CBF[0]` | `rqt_root_cbf` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:317-322] |
| 18 | `INIT_MERGE_FLAG_EXT[0]` | `merge_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:196-201] |
| 19 | `INIT_MERGE_IDX_EXT[0]` | `merge_idx` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:204-209] |
| 20～24 | `INIT_INTER_DIR[0..4]` | `inter_pred_idc` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:244-249] |
| 25～26 | `INIT_REF_PIC[0..1]` | `ref_idx_l0` 与 `ref_idx_l1` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:260-265] |
| 27 | `INIT_MVP_IDX[0]` | `mvp_l0_flag` 与 `mvp_l1_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:436-441] |
| 28～30 | `INIT_TRANS_SUBDIV_FLAG[0..2]` | `split_transform_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:460-465] |
| 31～32 | `INIT_QT_CBF[0..1]` | `cbf_luma` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:306-315] |
| 33～36 | `INIT_QT_CBF[5..8]` | `cbf_cb` 与 `cbf_cr` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:306-315] |
| 37～38 | `INIT_MVD[0..1]` | `abs_mvd_greater0_flag` 与 `abs_mvd_greater1_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:252-257] |
| 39～41 | CNU | 没有对应的上下文 | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:163] |
| 42～43 | `INIT_TRANSFORMSKIP_FLAG[0..1]` | `transform_skip_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:468-473] |
| 44～61 | `INIT_LAST[0..17]` | `last_sig_coeff_x_prefix` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:340-348] |
| 62～79 | `INIT_LAST[0..17]` | `last_sig_coeff_y_prefix` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:340-348] |
| 80～83 | `INIT_SIG_CG_FLAG[0..3]` | `coded_sub_block_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:351-358] |
| 84～125 | `INIT_SIG_FLAG[0..26]` 与 `[28..42]` | `sig_coeff_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:383-394] |
| 126～127 | CNU | 没有对应的上下文 | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:163] |
| 128～151 | `INIT_ONE_FLAG[0..23]` | `coeff_abs_level_greater1_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:417-422] |
| 152～157 | `INIT_ABS_FLAG[0..5]` | `coeff_abs_level_greater2_flag` | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:425-432] |
| 158～164 | CNU | 没有对应的上下文 | [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:163] |
| 165～175 | 0 | 行末填空 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:722] |

- 表的行按 HM 的 B、P、I 排，`INIT_SIG_CG_FLAG`、`INIT_QT_CBF`、`INIT_LAST` 的后几列是 HM 为色度补的项；硬件表只取上表列出的列。`INIT_SIG_FLAG` 的列 27 与 43 是规范为 ctxIdx 126～127 给出的两项，硬件表不用，取列 0～26 与 28～42 共 42 项。`INIT_LAST` 每行 30 列：前 15 列是亮度、后 15 列是色度，宏见 [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:331-337]、数组见 [参考: ext-src/hm-hevc/source/Lib/TLibCommon/ContextTables.h:340-348]；硬件表取列 0～17，即 15 列亮度加色度前 3 项，`last_sig_coeff_y_prefix` 重复同一组 18 个值。
- 位置 39～41、126～127、158～164 在三种 initType 下的 initValue 都是 154（HM 的 CNU，不用的上下文模型）；MPP 的成品表在这些位置也是同一个字节 0x40，分不出它们属于哪一张未用的表。`cu_qp_delta_abs`、色度 QP 偏移的 `cu_chroma_qp_offset_flag` 与 `cu_chroma_qp_offset_idx`、以及 SCC 的调色板各项的 initValue 也都等于 154，因此这些槽位不按具体上下文命名。
- 本库生成的 27,456 字节与两处成品表逐字节相同：MPP 的 `hal_h265d_com.c` 的 `cabac_table` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:722] 与主线的 `rkvdec-cabac.c` 的 `rkvdec_hevc_cabac_table` [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-cabac.c:512]；后两者彼此也逐字节相同。

## 4. SPS/PPS 格

`vcodec_hevc_spspps_write(Pic, PpsId, Cpu, Size, Err)` 把一份 112 字节的参数集写进私有表的 SPS/PPS 段（偏移 28,672，见第 1.3 节）的 64 个格。硬件按片头的 `slice_pic_parameter_set_id` 取格，格的下标就是 pps_id；主线只写这一格 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:142-151]，MPP 把同一份内容写满 64 格 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:431-432]，本库照 MPP。`PpsId` 是片头解析出的 pps_id（片头解析之前由调用方按参数给），须小于 64；`Pic` 是 SDK 的 `DXVA_PicParams_HEVC` [SDK: um\dxva.h:1177-1279]；`Size` 是段的大小，须不小于 7,168 字节。

一格是 14 个 64 位字。位序号从 0 数起，从低位先写，字段可以跨字；这与 MPP 的 `mpp_put_bits` 按 64 位字从低位写起的做法一致 [参考: ext-src/rockchip-mpp/mpp/base/mpp_bitput.c:33-56]。SPS 段占 bit 0～127，PPS 段占 bit 128～255，tile 列宽占 bit 256～495，tile 行高占 bit 496～759，格尾占 bit 760～895。

字段名按本库的用途命名，次序与位宽照 MPP 的 v345 写包与主线的 `rkvdec_sps_pps_packet` 紧凑结构 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:18-108][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:219-442]。

### 4.1 SPS 段

宽高按最小编码块（MinCb）的个数与边长算：`width = PicWidthInMinCbsY × 2^log2_min_cb_size`，`height = PicHeightInMinCbsY × 2^log2_min_cb_size`，其中 `log2_min_cb_size` = `log2_min_luma_coding_block_size_minus3 + 3` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:253-258]。标准 DXVA 结构没有 VPS 号与 SPS 号，两个字段都写 0 [推断]；片头用它按 PPS 取格，这两个号硬件不检查。

| 位 | 宽 | 字段 | 取值 | 依据 |
|---|---|---|---|---|
| 0～3 | 4 | `vps_id` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:249] |
| 4～7 | 4 | `sps_id` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:250] |
| 8～9 | 2 | `chroma_format_idc` | `Pic->chroma_format_idc` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:251] |
| 10～25 | 16 | `width` | MinCb 个数 × MinCb 边长 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:257] |
| 26～41 | 16 | `height` | 同上 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:258] |
| 42～45 | 4 | `bit_depth_luma` | `bit_depth_luma_minus8 + 8` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:259] |
| 46～49 | 4 | `bit_depth_chroma` | `bit_depth_chroma_minus8 + 8` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:260] |
| 50～54 | 5 | `log2_max_pic_order_cnt_lsb` | `log2_max_pic_order_cnt_lsb_minus4 + 4` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:261] |
| 55～56 | 2 | `log2_diff_max_min_luma_coding_block_size` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:262] |
| 57～59 | 3 | `log2_min_luma_coding_block_size` | `log2_min_luma_coding_block_size_minus3 + 3` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:263] |
| 60～62 | 3 | `log2_min_transform_block_size` | `log2_min_transform_block_size_minus2 + 2` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:264] |
| 63～64 | 2 | `log2_diff_max_min_transform_block_size` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:266] |
| 65～67 | 3 | `max_transform_hierarchy_depth_inter` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:267] |
| 68～70 | 3 | `max_transform_hierarchy_depth_intra` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:268] |
| 71 | 1 | `scaling_list_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:269] |
| 72 | 1 | `amp_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:270] |
| 73 | 1 | `sample_adaptive_offset_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:271] |
| 74 | 1 | `pcm_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:273] |
| 75～78 | 4 | `pcm_sample_bit_depth_luma` | PCM 开时 `pcm_sample_bit_depth_luma_minus1 + 1`，关时 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:274] |
| 79～82 | 4 | `pcm_sample_bit_depth_chroma` | 同上，取色度的 minus1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:275] |
| 83 | 1 | `pcm_loop_filter_disabled_flag` | 原样，不看 PCM 是否打开 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:276] |
| 84～86 | 3 | `log2_diff_max_min_pcm_luma_coding_block_size` | 原样，不看 PCM 是否打开 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:277] |
| 87～89 | 3 | `log2_min_pcm_luma_coding_block_size` | PCM 开时 `log2_min_pcm_luma_coding_block_size_minus3 + 3`，关时 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:278] |
| 90～96 | 7 | `num_short_term_ref_pic_sets` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:280] |
| 97 | 1 | `long_term_ref_pics_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:281] |
| 98～103 | 6 | `num_long_term_ref_pics_sps` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:282] |
| 104 | 1 | `sps_temporal_mvp_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:283] |
| 105 | 1 | `strong_intra_smoothing_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:284] |
| 106～112 | 7 | 保留 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:287] |
| 113～116 | 4 | `sps_max_dec_pic_buffering_minus1` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:289] |
| 117～119 | 3 | 保留 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:290] |
| 120～127 | 8 | 保留 | 全 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:291] |

### 4.2 PPS 段

| 位 | 宽 | 字段 | 取值 | 依据 |
|---|---|---|---|---|
| 128～133 | 6 | `pps_id` | 入参 `PpsId` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:293] |
| 134～137 | 4 | `sps_id` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:294] |
| 138 | 1 | `dependent_slice_segments_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:295] |
| 139 | 1 | `output_flag_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:296] |
| 140～152 | 13 | `num_extra_slice_header_bits` | 原样（SDK 的 3 位零扩展） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:297] |
| 153 | 1 | `sign_data_hiding_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:298] |
| 154 | 1 | `cabac_init_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:299] |
| 155～158 | 4 | `num_ref_idx_l0_default_active` | `num_ref_idx_l0_default_active_minus1 + 1` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:300] |
| 159～162 | 4 | `num_ref_idx_l1_default_active` | `num_ref_idx_l1_default_active_minus1 + 1` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:301] |
| 163～169 | 7 | `init_qp_minus26` | 原样，7 位补码 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:302] |
| 170 | 1 | `constrained_intra_pred_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:303] |
| 171 | 1 | `transform_skip_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:304] |
| 172 | 1 | `cu_qp_delta_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:305] |
| 173～175 | 3 | `log2_min_cb_size`（cu_qp_delta） | `log2_min_cb_size + log2_diff_max_min_luma_coding_block_size − diff_cu_qp_delta_depth` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:306-308] |
| 176～180 | 5 | `pps_cb_qp_offset` | 原样，5 位补码 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:313] |
| 181～185 | 5 | `pps_cr_qp_offset` | 原样，5 位补码 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:314] |
| 186 | 1 | `pps_slice_chroma_qp_offsets_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:315] |
| 187 | 1 | `weighted_pred_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:316] |
| 188 | 1 | `weighted_bipred_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:317] |
| 189 | 1 | `transquant_bypass_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:318] |
| 190 | 1 | `tiles_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:319] |
| 191 | 1 | `entropy_coding_sync_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:320] |
| 192 | 1 | `pps_loop_filter_across_slices_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:321] |
| 193 | 1 | `loop_filter_across_tiles_enabled_flag` | 原样。tile 关闭（位 190 为 0）时 FFmpeg 与 Mesa 的 DXVA 前端填 0 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_hevc.c:132][参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_dec_hevc.cpp:412]，MPP 的解析器按 H.265 7.4.3.3 推断为 1 并原样写入 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 85 页][参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_pps.c:35][参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_pps.c:177]，两边在 tile 关闭时这一位不同；一幅只有一个 tile 时没有 tile 边界，这一位不影响去块与 SAO [推断] | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:322] |
| 194 | 1 | `deblocking_filter_override_enabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:323] |
| 195 | 1 | `pps_deblocking_filter_disabled_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:324] |
| 196～199 | 4 | `pps_beta_offset_div2` | 原样，4 位补码 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:325] |
| 200～203 | 4 | `pps_tc_offset_div2` | 原样，4 位补码 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:326] |
| 204 | 1 | `lists_modification_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:327] |
| 205～207 | 3 | `log2_parallel_merge_level` | `log2_parallel_merge_level_minus2 + 2` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:328] |
| 208 | 1 | `slice_segment_header_extension_present_flag` | 原样 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:329] |
| 209～211 | 3 | 保留 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:330] |
| 212～216 | 5 | `num_tile_columns` | 有 tile 时 `num_tile_columns_minus1 + 1`，否则 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:331] |
| 217～221 | 5 | `num_tile_rows` | 有 tile 时 `num_tile_rows_minus1 + 1`，否则 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:332] |
| 222～225 | 4 | `sps_pps_mode` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:333] |
| 226～239 | 14 | 保留 | 全 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:334] |
| 240～255 | 16 | 保留 | 全 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:334] |

### 4.3 tile 与格尾

列宽与行高的单位是 CTB 数，各写满 20 项与 22 项，每项 12 位；格里的值是 CTB 数减 1，0 表示该项不用或只有 1 个 CTB [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:393-403]。

- 没有 tile：第 0 项写整幅的 CTB 列数、行数，其余项为 0。整幅的 CTB 数 = ⌈宽 / CTB⌉ 与 ⌈高 / CTB⌉，CTB = `2^(log2_min_cb_size + log2_diff_max_min_luma_coding_block_size)` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:387-391]。
- 均匀 tile（`uniform_spacing_flag` = 1）：第 i 列 = ⌊(i + 1) × 列数 / 总列数⌋ − ⌊i × 列数 / 总列数⌋，行同理；除不尽的余数落在末尾几列、几行 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.c:36-56][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:365-385]。
- 非均匀 tile：前「列数 − 1」列的宽取 `column_width_minus1[i] + 1`，末列取整幅的 CTB 列数减去这些列之和；行同理，末行取整幅的 CTB 行数减去前面的行 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.c:58-81][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:343-364]。
- 列数超过 20 或行数超过 22 时拒绝：硬件的两个数组就是 20 列、22 行。非均匀的前几项之和大于等于整幅的 CTB 数时也拒绝，因为末列、末行会算成 0 或负值。
- 格尾：bit 760～861 为 0，bit 862～863 为 1，bit 864～895 为 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:406-408]。主线的同名位段把这三段写成 `zeroes[3]`、`zeroes_bits`、`padding_bits` 与 `padding` [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:94-108]。

### 4.4 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `VCODEC_HEVC_OK` | 通过 | — | — |
| 1 | `VCODEC_HEVC_REJ_PRIV_NULL` | `Cpu` 为空 | `spspps.cpu` | 0 |
| 2 | `VCODEC_HEVC_REJ_PRIV_SIZE` | `Size` 小于 7,168 | `spspps.size` | 传入的 `Size` |
| 3 | `VCODEC_HEVC_REJ_PIC_NULL` | `Pic` 为空 | `pic` | 0 |
| 4 | `VCODEC_HEVC_REJ_PPS_ID` | `PpsId` 不小于 64 | `pps_id` | `PpsId` |
| 5 | `VCODEC_HEVC_REJ_TILE` | 列数超过 20、行数超过 22，或非均匀的宽度越界 | `num_tile_columns_minus1`、`num_tile_rows_minus1`、`tile.columns`、`tile.rows` | 对应的字段取值；`tile.columns` 与 `tile.rows` 为前面各项之和 |

色度格式与位深的取舍由入口 `vcodec_hevc_build` 检查：本函数只按 SDK 的取值写字段。同一私有表可以给多个在途作业共用，本函数只写 SPS/PPS 段，其余三段不动。

## 5. 缩放表

`vcodec_hevc_scaling_write(Pic, Qm, Cpu, Size, PresentOut, Err)` 把标准 DXVA 的量化矩阵写到私有表的缩放表段（偏移 40,960，1,360 字节，见第 1.3 节）。只在 `Pic->scaling_list_enabled_flag` 为 1 时写；为 0 时整段不动，`PresentOut` 写 0，调用方不写 reg180、也不置 reg012 的 `scanlist_addr_valid_en`。为 1 而没有 `Qm` 时拒绝，因为缺省表与预测矩阵已由主机推好，库不自己算 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:411-429] [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:687-720]。

`Qm` 是 SDK 的 `DXVA_Qmatrix_HEVC` [SDK: um\dxva.h:1315-1323]：`ucScalingLists0[6][16]` 为 4×4，`ucScalingLists1[6][64]` 为 8×8，`ucScalingLists2[6][64]` 为 16×16，`ucScalingLists3[2][64]` 为 32×32，`ucScalingListDCCoefSizeID2[6]` 与 `ucScalingListDCCoefSizeID3[2]` 为对应的 DC 项。这些矩阵与 mesa 的 `StdVideoH265ScalingLists` 一样按编码次序（对角线扫描）给出，本库不再做缺省或预测 [参考: mesa 的 src/vulkan/runtime/vk_video.c:1089-1167]。

### 5.1 布局

段内的偏移、字节数与来源；每项都是 8 位无符号字节，没有跨字节的位段：

| 偏移 | 字节数 | 内容 | 来源 | 处理 |
|---|---|---|---|---|
| 0 | 96 | 六张 4×4 | `ucScalingLists0` | 换回光栅后转置，按行写 |
| 96 | 384 | 六张 8×8 | `ucScalingLists1` | 同上 |
| 480 | 384 | 六张 16×16 | `ucScalingLists2` | 同上 |
| 864 | 384 | 两张 32×32，每张 64 字节；每张后跟 128 字节 0 | `ucScalingLists3` | 同上 |
| 1,248 | 96 | 六张 4×4 | `ucScalingLists0` | 只换回光栅，不转置 |
| 1,344 | 12 | 六个 16×16 的 DC 项，再是两个 32×32 的 DC 项，每项后跟两个 0 | `ucScalingListDCCoefSizeID2`、`ucScalingListDCCoefSizeID3` | 原样 |
| 1,356 | 4 | 0 | — | — |

前 1,248 字节是 `scalingFactor_t` 的 `scalingfactor0`，1,248～1,343 是 `scalingfactor1`，1,344～1,355 是 `scalingdc`，末 4 字节是 `reserverd` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_ctx.h:94-106]。四个矩阵块都先由对角线次序换回光栅次序，再转置（`Dst[列 × 边长 + 行] = Raster[行 × 边长 + 列]`）；`scalingfactor1` 只换回光栅次序 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:84-217]。32×32 的两张各自后面清 128 字节 0，是这个布局的一部分，不是段尾的保留区。

写了这一段之后，reg180 写缩放表段的 GPU 地址，reg012 的 `scanlist_addr_valid_en` 置 1；其余时候两者都不写 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:424-427]。reg180 的偏移见第 1.3 节，字段与地址标志见 `vdpu381_hevc_regs.h`。

### 5.2 对角线扫描次序

对角线扫描的次序按规范 6.5.3 的算法由代码生成（`vcodec_hevc_scl.c` 的 `build_diag_scan`），不抄成品表 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 29～30 页]。算法从 (0, 0) 起，沿 x 增、y 减走到一条对角线的尽头，再回到下一条对角线的右上角；扫描位置 j 的光栅位置是 `行 × 边长 + 列`。4×4 的次序：

| j | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 0 | 4 | 1 | 8 | 5 | 2 | 12 | 9 | 6 | 3 | 13 | 10 | 7 | 14 | 11 | 15 |

8×8 的次序：

| j | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 0 | 8 | 1 | 16 | 9 | 2 | 24 | 17 |

| j | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 10 | 3 | 32 | 25 | 18 | 11 | 4 | 40 |

| j | 16 | 17 | 18 | 19 | 20 | 21 | 22 | 23 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 33 | 26 | 19 | 12 | 5 | 48 | 41 | 34 |

| j | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 27 | 20 | 13 | 6 | 56 | 49 | 42 | 35 |

| j | 32 | 33 | 34 | 35 | 36 | 37 | 38 | 39 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 28 | 21 | 14 | 7 | 57 | 50 | 43 | 36 |

| j | 40 | 41 | 42 | 43 | 44 | 45 | 46 | 47 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 29 | 22 | 15 | 58 | 51 | 44 | 37 | 30 |

| j | 48 | 49 | 50 | 51 | 52 | 53 | 54 | 55 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 23 | 59 | 52 | 45 | 38 | 31 | 60 | 53 |

| j | 56 | 57 | 58 | 59 | 60 | 61 | 62 | 63 |
|---|---|---|---|---|---|---|---|---|
| 光栅位置 | 46 | 39 | 61 | 54 | 47 | 62 | 55 | 63 |

换回光栅的写法是 `Raster[Scan[j]] = Src[j]`，转置的写法是 `Dst[列 × 边长 + 行] = Raster[行 × 边长 + 列]`。单测用一张元素号即光栅位置、再由上表排成编码次序的矩阵做往返核对：`scalingfactor1` 应等于原矩阵，`scalingfactor0` 应是它的转置。

### 5.3 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `VCODEC_HEVC_OK` | 通过 | — | — |
| 1 | `VCODEC_HEVC_REJ_PRIV_NULL` | 使能后 `Cpu` 为空 | `scaling.cpu` | 0 |
| 2 | `VCODEC_HEVC_REJ_PRIV_SIZE` | 使能后 `Size` 小于 1,360 | `scaling.size` | 传入的 `Size` |
| 3 | `VCODEC_HEVC_REJ_PIC_NULL` | `Pic` 为空 | `pic` | 0 |
| 6 | `VCODEC_HEVC_REJ_SCALING` | `scaling_list_enabled_flag` 为 1 而 `Qm` 为空 | `scaling.qm` | 0 |

`PresentOut` 只在写了这一段时为 1；关着时与拒绝时都为 0，可以是 NULL。`Cpu` 是段的首字节，`Size` 是段的大小；写了这一段时其余字节不动。

## 6. 片头解析

`vcodec_hevc_slice_parse(Pic, Slices, SliceCount, Stream, StreamSize, &Slice, &Err)` 解析一帧第一个片段的片头，取出参考集表要用的语法。`Pic` 是 SDK 的 `DXVA_PicParams_HEVC`，`Slices` 是 `DXVA_Slice_HEVC_Short` 数组，`Stream` 是这一帧码流的 CPU 指针，`StreamSize` 是码流的字节数。语法次序按 H.265 7.3.6.1 与 7.3.7 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 46、50 页]。

### 6.1 范围

- 每帧只解析第一个片段。起点是 `Slices[0].BSNALunitDataLocation`，长度是 `SliceBytesInBuffer`；片段首字节起是起始码，接受 `00 00 01` 与 `00 00 00 01` 两种，随后是两字节 NAL 头。
- 读到长期参考一节的末项（`delta_poc_msb_cycle_lt`）为止。其后的 `slice_temporal_mvp_enabled_flag`、参考表修改命令与 CABAC 数据不读。
- RBSP 的防竞争字节在看字节时去掉：前两个字节是 `00 00` 时，随后的 `03` 丢弃 [参考: ext-src/rockchip-mpp/mpp/base/mpp_bitread.c:43-51]。
- 依赖片段与其后的片段只核对 NAL 类型（0～9、16～21），不解析片头。依赖片段（`first_slice_segment_in_pic_flag` 为 0）不在第一个片段里出现，因此本库不读 `dependent_slice_segment_flag` 与 `slice_segment_address`。
- IDR 片段（NAL 类型 19、20）没有 POC 与参考集两节，两个参考集结构为 0。

### 6.2 字段

第一个片段的语法与出参：

| 语法 | 条件 | 位数 | 出参 |
|---|---|---|---|
| `first_slice_segment_in_pic_flag` | 总是 | 1 | `FirstSliceSegmentInPicFlag`，必须为 1 |
| `no_output_of_prior_pics_flag` | NAL 类型 16～23 | 1 | 只读掉，不保存 |
| `slice_pic_parameter_set_id` | 总是 | ue(v) | `PpsId`，须小于 64 |
| `slice_reserved_flag[i]` | `Pic->num_extra_slice_header_bits` 项 | 每项 1 | 只读掉，不保存 |
| `slice_type` | 总是 | ue(v) | `SliceType`，取 0、1、2 |
| `pic_output_flag` | `output_flag_present_flag` 为 1 | 1 | `PicOutputFlag` |
| `colour_plane_id` | `separate_colour_plane_flag` 为 1 | 2 | `ColourPlaneId` |
| `slice_pic_order_cnt_lsb` | 非 IDR | `log2_max_pic_order_cnt_lsb_minus4 + 4` | `PicOrderCntLsb` |
| `short_term_ref_pic_set_sps_flag` | 非 IDR | 1 | `ShortTermRefPicSetSpsFlag` |
| `short_term_ref_pic_set_idx` | 非 IDR、上一位为 1、`num_short_term_ref_pic_sets > 1` | `ceil(Log2(num_short_term_ref_pic_sets))` | `ShortTermRefPicSetIdx` |
| `st_ref_pic_set(num_short_term_ref_pic_sets)` | 非 IDR、上一位为 0 | 见 6.2.1 | `StRps` |
| 长期参考一节 | 非 IDR、`long_term_ref_pics_present_flag` 为 1 | 见 6.2.2 | `LtRps` |

`first_slice_segment_in_pic_flag` 为 0 的片段不在本库的解析范围：第一个片段必须是整幅的第一个片段，否则写原因拒绝。

`no_output_of_prior_pics_flag` 的语法条件是 NAL 类型 16～23；本库只收 0～9、16～21 的片段，因此这一位在 16～21 时读，22、23 不会出现在本库接受的片段里。

### 6.2.1 短期参考集

片头显式给出集合时，`stRpsIdx` 等于 `num_short_term_ref_pic_sets`；因此该数不为 0 时，集合体前面有一位 `inter_ref_pic_set_prediction_flag`。两种写法：

| 语法 | 条件 | 位数 | 出参 |
|---|---|---|---|
| `inter_ref_pic_set_prediction_flag` | `num_short_term_ref_pic_sets` 不为 0 | 1 | `StRps.InterRefPicSetPredictionFlag` |
| `delta_idx_minus1` | 预测时 | ue(v) | `StRps.DeltaIdxMinus1`，须小于 `num_short_term_ref_pic_sets` |
| `delta_rps_sign` | 预测时 | 1 | 参与 `StRps.DeltaRps` |
| `abs_delta_rps_minus1` | 预测时 | ue(v) | 参与 `StRps.DeltaRps`：`DeltaRps = (sign ? -1 : 1) × (abs_delta_rps_minus1 + 1)` |
| `used_by_curr_pic_flag[j]` | 预测时，j = 0～`ucNumDeltaPocsOfRefRpsIdx` | 每项 1 | `StRps.UsedByCurrPicFlag` |
| `use_delta_flag[j]` | 上一位为 0 时 | 每项 1 | `StRps.UseDeltaFlag` |
| `num_negative_pics` | 不预测时 | ue(v) | `StRps.NumNegativePics` |
| `num_positive_pics` | 不预测时 | ue(v) | `StRps.NumPositivePics` |
| `delta_poc_s0_minus1[i]` | 不预测时，i < `num_negative_pics` | ue(v) | `StRps.DeltaPocS0Minus1` |
| `used_by_curr_pic_s0_flag[i]` | 同上 | 每项 1 | `StRps.UsedByCurrPicS0Flag` |
| `delta_poc_s1_minus1[i]` | 不预测时，i < `num_positive_pics` | ue(v) | `StRps.DeltaPocS1Minus1` |
| `used_by_curr_pic_s1_flag[i]` | 同上 | 每项 1 | `StRps.UsedByCurrPicS1Flag` |

预测的循环项数是 `NumDeltaPocs[RefRpsIdx] + 1`，`RefRpsIdx = num_short_term_ref_pic_sets − (delta_idx_minus1 + 1)`；标准 DXVA 不给出 SPS 集合的内容，只给 `ucNumDeltaPocsOfRefRpsIdx`，因此循环项数取它。`DeltaPocS0Minus1`、`DeltaPocS1Minus1` 是语法里的减一值，不是累积后的 delta POC；累积由参考集表一层按 7.4.8 算 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_flow.c:376-400][参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_syntax.c:100-101]。

### 6.2.2 长期参考

`long_term_ref_pics_present_flag` 为 1 时读长期参考一节：

| 语法 | 条件 | 位数 | 出参 |
|---|---|---|---|
| `num_long_term_sps` | `num_long_term_ref_pics_sps > 0` | ue(v) | `LtRps.NumLongTermSps`，须不大于 `num_long_term_ref_pics_sps` |
| `num_long_term_pics` | 总是 | ue(v) | `LtRps.NumLongTermPics` |
| `lt_idx_sps[i]` | i < `num_long_term_sps`，`num_long_term_ref_pics_sps > 1` | `ceil(Log2(num_long_term_ref_pics_sps))` | `LtRps.LtIdxSps`，须小于 `num_long_term_ref_pics_sps` |
| `poc_lsb_lt[i]` | i ≥ `num_long_term_sps` | `log2_max_pic_order_cnt_lsb_minus4 + 4` | `LtRps.PocLsbLt` |
| `used_by_curr_pic_lt_flag[i]` | i ≥ `num_long_term_sps` | 1 | `LtRps.UsedByCurrPicLtFlag` |
| `delta_poc_msb_present_flag[i]` | 每一项 | 1 | `LtRps.DeltaPocMsbPresentFlag` |
| `delta_poc_msb_cycle_lt[i]` | 上一位为 1 | ue(v) | `LtRps.DeltaPocMsbCycleLt` |

`LtRps.Count` 是 `num_long_term_sps` 与 `num_long_term_pics` 之和，不超过 32；前 `NumLongTermSps` 项经 SPS 的列表引用，其余各项带 `poc_lsb_lt` 与 `used_by_curr_pic_lt_flag`。

### 6.3 与 DXVA 的核对

- `wNumBitsForShortTermRPSInSlice` 从 `short_term_ref_pic_set_sps_flag` 之后起算，到集合体（显式时）或集合下标（用 SPS 时）结束为止。本解析器读掉的位数写在 `ShortTermRpsBits`，DXVA 的值写在 `ShortTermRpsBitsDxva`。这个字段只用于核对，硬件自己解析片头：
  - 片头显式给出集合时，字段是集合体的位数，须与 `ShortTermRpsBits` 相等，不等说明本库的解析与主机不一致，写原因拒绝。MPP 的 `short_term_ref_pic_set_size` 与硬件跳过片头集合的口径相同 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_flow.c:373-400][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:480-490]。
  - 片头用 SPS 下标时接受两种填法：0，或下标的位数 `ceil(Log2(num_short_term_ref_pic_sets))`（即 `ShortTermRpsBits`）；其它值写原因拒绝。MPP 的解析器只在 `short_term_ref_pic_set_sps_flag` 为 0 时填这个字段，SPS 下标时为 0；MPP 的 HAL 在 SPS 下标时按 `ceil_log2(num_short_term_ref_pic_sets)` 读下标，不读这个字段 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_syntax.c:99-102][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:484-497]。
- 预测集合的循环项数取 `ucNumDeltaPocsOfRefRpsIdx`；超过 16（解析缓冲的上限）时拒绝。规范 7.4.8 的上限是 15 项，写参考集表时按 15 核对（第 7.3 节）。
- `pps_id` 须小于 64：SPS/PPS 格的 `pps_id` 字段是 6 位，硬件按它取格 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:293]。
- 短期集合的项数按解析缓冲的上限 16 收、长期参考不超过 32；超过时写原因拒绝，不写半张表。规范 7.4.8 要求负数项与正数项之和不超过 `sps_max_dec_pic_buffering_minus1`（不超过 15），因此一个短期集合最多 15 项，与参考集表每个集合的 15 组相同 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 102～103 页]。

### 6.4 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `VCODEC_HEVC_OK` | 通过 | — | — |
| 7 | `VCODEC_HEVC_REJ_SLICE_NULL` | `Pic`、`Slices`、`Stream` 或 `Out` 为空 | `pic`、`slices`、`stream`、`out` | 0 |
| 8 | `VCODEC_HEVC_REJ_SLICE_COUNT` | 片数为 0，或片段越出码流、长度不足 | `slice_count`、`BSNALunitDataLocation`、`SliceBytesInBuffer` | 该字段的取值 |
| 9 | `VCODEC_HEVC_REJ_SLICE_START` | 片段没有起始码或 NAL 头不完整 | `start_code` | 0 |
| 10 | `VCODEC_HEVC_REJ_SLICE_NAL` | NAL 类型不是片段（0～9、16～21） | `nal_unit_type` | 该类型 |
| 11 | `VCODEC_HEVC_REJ_SLICE_FIRST` | 第一个片段的 `first_slice_segment_in_pic_flag` 不是 1 | `first_slice_segment_in_pic_flag` | 0 |
| 12 | `VCODEC_HEVC_REJ_SLICE_BITS` | `wNumBitsForShortTermRPSInSlice` 与片头不符：显式集合时不等于读掉的位数，SPS 下标时既不是 0 也不是下标的位数 | `wNumBitsForShortTermRPSInSlice` | 该字段的值 |
| 13 | `VCODEC_HEVC_REJ_SLICE_SYNTAX` | 其它语法值越界，或码流在片头里耗尽 | 见下 | 该字段的值；`rbsp` 为 0 |

码 13 的字段名：`rbsp`（码流在片头里耗尽或 `ue(v)` 的前导 0 超过 31 位）、`log2_max_pic_order_cnt_lsb_minus4`（大于 12）、`slice_pic_parameter_set_id`（不小于 64）、`slice_type`（不是 0～2）、`num_short_term_ref_pic_sets`（用 SPS 下标而 SPS 没有集合）、`short_term_ref_pic_set_idx`（不小于集合数）、`delta_idx_minus1`（不小于集合数）、`abs_delta_rps_minus1`（大于 32,767）、`ucNumDeltaPocsOfRefRpsIdx`（大于 16）、`num_negative_pics` 或 `num_positive_pics`（超过 16）、`num_negative_pics + num_positive_pics`（两者之和超过 16，取和）、`delta_poc_s0_minus1` 或 `delta_poc_s1_minus1`（大于 32,767）、`num_long_term_sps`（超过 SPS 的项数）、`num_long_term_pics`（合计超过 32）、`lt_idx_sps`（不小于 SPS 的项数）。

成功时 `Err` 的 `Code` 为 0、`Field` 为 NULL、`Value` 为 0。失败时 `Slice` 不保证完整：已经读到的字段保留，调用方不要用它写参考集表。

## 7. 参考集表

`vcodec_hevc_rps_write(Pic, Slice, Cpu, Size, &Rps, &Err)` 把本帧的参考集写进私有表的参考集段（偏移 36,864，3,200 字节，见第 1.3 节）。`Pic` 是 SDK 的 `DXVA_PicParams_HEVC`，`Slice` 是第 6 节片头解析的结果；`Cpu` 是段的首字节，`Size` 是段的大小，须不小于 3,200 字节。表里放展开后的 delta POC，负数用 16 位补码 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:300-359][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.c:153-260]。

### 7.1 布局

先 32 个长期项，每项 32 位：

| 位 | 宽 | 字段 |
|---|---|---|
| 0～15 | 16 | 长期参考的 POC 低位，取 `PicOrderCntValList` 的低 `log2_max_pic_order_cnt_lsb` 位 |
| 16 | 1 | "用于本帧"（该项是否在 `RefPicSetLtCurr`） |
| 17～31 | 15 | 0 |

长期项之后是 64 个短期集合，每个 384 位（48 字节），第 i 个从表的 bit 1,024 + 384 × i 起：

| 位（集合内） | 宽 | 字段 |
|---|---|---|
| 0～3 | 4 | `num_negative_pics` |
| 4～7 | 4 | `num_positive_pics` |
| 8～262 | 15 × 17 | 15 组"16 位 delta POC + 1 位用于本帧"；负数项按降序在前，正数项按升序在后，不足 15 组的写 0 |
| 263～319 | 57 | 0（按 64 位对齐） |
| 320～383 | 64 | 0（段尾补位） |

两段合计 32 × 4 + 64 × 48 = 3,200 字节。位从字节的低位数起，字段从低位先写，与 SPS/PPS 格一致（第 4 节）[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.h:24-36]。

### 7.2 还原本帧的短期集合

`vcodec_hevc_rps_current(Pic, &Set, &Err)` 只从 DXVA 还原，不读表：遍历 `RefPicList` 的 15 项，`bPicEntry` 不是 `0xFF` 或 `0x7F` 且 `AssociatedFlag` 为 0 的项是短期参考，delta = `PicOrderCntValList[i] − CurrPicOrderCntVal`。负值按 delta 降序排为 S0（-1、-2 依次），正值按升序排为 S1；两项的 delta 相同时拒绝，因为规范要求集合里的 delta 严格单调。项出现在 `RefPicSetStCurrBefore` 或 `After` 里时置"用于本帧"；这两个列表里指向空槽或无效槽的项按缺失参考处理，不出现在还原的集合里 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 102～103 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 120～122 页]。

### 7.3 写哪一项与反推

- IDR 片段（NAL 类型 19、20）没有 POC 与参考集两节，整张表为 0。IDR 不还原 `RefPicList`（8.3.2 规定 IDR 的五个列表都为空），主机在 IDR 帧留在列表里的项不影响这一帧，出参 `Set` 为 0。
- 片头用 SPS 下标（`ShortTermRefPicSetSpsFlag` 为 1）：写 `st[ShortTermRefPicSetIdx]` = 还原的集合，其余项为 0。这一组里只需要用于本帧的项，不用于本帧的 Foll 项写不写不影响解码：参考图列表只由 `RefPicSetStCurrBefore`、`RefPicSetStCurrAfter` 与 `RefPicSetLtCurr` 构造（8.3.4），片头 `list_entry_lX` 的位数取决于只数用于本帧各项的 `NumPicTotalCurr`（式 (7-57)），`RefPicSetStFoll` 与 `RefPicSetLtFoll` 里是不用于本帧帧间预测的图（8.3.2 NOTE 3）[参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 100～101 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 122 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 125 页]。本库写的是从 DXVA 还原的集合，Foll 项只在它的图仍在 DPB 时出现；MPP 写 SPS 的原集合，含全部 Foll 项，两边的表在这一组上可以只差 Foll 项 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:299-353]。
- 片头显式且不做帧间预测（`StRps.Present` 为 1、`InterRefPicSetPredictionFlag` 为 0）：st 段为 0，集合体由硬件自己解析；长期项仍按 7.4 节写。
- 片头显式且做帧间预测：被引用的集合不在 DXVA 里，反推一组 `st[RefRpsIdx]`，使硬件按规范 7.4.8 由它、`delta_rps` 与两组标志推出的集合中"用于本帧"的各项（S0、S1 各自保持次序）等于还原的集合中"用于本帧"的各项。`RefRpsIdx = num_short_term_ref_pic_sets − (delta_idx_minus1 + 1)`，被反推的集合项数是 `ucNumDeltaPocsOfRefRpsIdx`（片头标志组的项数减 1）。反推按槽位与目标项的对应关系构造：7.4.8 的输出次序固定（负数项先来自正数槽、再是 `delta_rps`、最后是负数槽；正数项对称），推出项的"用于本帧"取源槽的 `used_by_curr_pic_flag`，因此 `used_by_curr_pic_flag` 为 1 的槽与目标项按次序一一对应，取值只能是目标项减 `delta_rps`（其中至多一个槽取 `delta_rps` 的相反数，推出 0、不产出）；其余的槽（不参与，或只有 `use_delta_flag`、推出 Foll 项）取单调值。构造后用同一套 7.4.8 的算式推出整组集合，比较两边"用于本帧"的子序列，枚举负数槽的个数直到有一组相同 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 102～103 页]。反推的 `st[RefRpsIdx]` 与 SPS 的原集合只在三处可以不同：被 `use_delta_flag` 为 0 丢掉的槽（取任意单调值）、负数槽与正数槽的分配（总数相同），以及参照项各槽的"用于本帧"位（本库写 0）。7.4.8 推出的项只取 `use_delta_flag` 为 1 的槽，推出项的"用于本帧"取片头的 `used_by_curr_pic_flag`、不取参照项的这一位，因此按 7.4.8 推出的本帧集合与按 SPS 原集合推出的相同；MPP 写 SPS 的原集合，两边的表在这一项上字节不同 [推断，依据规范式 (7-61)(7-62)、`vcodec_hevc_rps.c` 的 `solve_predicted` 与 MPP 的 `hal_h265d_slice_hw_rps`][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 102～103 页][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:320-351]。
- Foll 项缺失：8.3.2 允许 `RefPicSetStFoll` 与 `RefPicSetLtFoll` 里出现"no reference picture"（随机接入、丢帧之后），只要求 Curr 各列表里不出现；DXVA 的 `RefPicList` 只列 DPB 里实际存在的图。参考图列表只由 `RefPicSetStCurrBefore`、`RefPicSetStCurrAfter` 与 `RefPicSetLtCurr` 构造（8.3.4），因此反推不要求 Foll 项与 DPB 对应：表推出的 Foll 项取值可以与码流的原集合不同，不影响解码 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 120～125 页]。

被引用的集合项数 `ucNumDeltaPocsOfRefRpsIdx` 超过 15 组（规范上限 15 项，与表的 15 组相同），或反推无解（用于本帧的项对不上）时拒绝。本库只写本帧要读的项（上面各条的短期集合与第 7.4 节的长期项），其余短期集合与长期项写 0。MPP 与主线内核把 SPS 的全部短期集合与长期候选写进表：MPP 靠它自己的 DXVA 结构里的非标准字段 `sps_st_rps`、`sps_lt_rps` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:299-353][参考: ext-src/rockchip-mpp/mpp/common/h265d_syntax.h:187-188]，主线靠 V4L2 的 `ext_sps_st_rps`、`ext_sps_lt_rps` 控件 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.c:153-197]；标准 DXVA 不带这两份清单 [SDK: um\dxva.h:1202-1207]，两边在本库整项写 0 的项上不同。硬件按片头的 `short_term_ref_pic_set_idx`（预测时按 `RefRpsIdx`）与 `lt_idx_sps` 取项，H.265 7.4.7.1 要求一幅的各片段取同一个集合 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 95 页]，因此其余项的取值不影响解码 [推断]。

### 7.4 长期参考

只写经 `lt_idx_sps` 引用的项：`lt[k]` 的 POC 低位取所配的长期参考，"用于本帧"按它是否在 `RefPicSetLtCurr`。显式给出的长期项（`poc_lsb_lt` 与 `used_by_curr_pic_lt_flag`）由硬件自己解析，不写表；但它们是配对时的锚点。其余项写 0。

长期参考取 `RefPicList` 里 `AssociatedFlag` 为 1 的有效项。用于本帧的长期参考按规范 8.3.2 以片头长期项的次序排在 `RefPicSetLtCurr` 里 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 120～122 页]。配对规则：

- 片头的显式长期项带 `poc_lsb_lt` 与 `used_by_curr_pic_lt_flag`；用于本帧的显式项是已知的锚点，在 `RefPicSetLtCurr` 里从上一个锚点之后找到它的位置；它前面剩下的 `RefPicSetLtCurr` 项按次序配给排在它前面的 `lt_idx_sps` 项。
- 锚点的定位按 8.3.2 的 `pocLt`：`delta_poc_msb_present_flag` 为 1 时 `pocLt = PicOrderCntVal − DeltaPocMsbCycleLt × MaxPicOrderCntLsb − (PicOrderCntVal & (MaxPicOrderCntLsb − 1)) + poc_lsb_lt`，与 `PicOrderCntValList` 的完整 POC 比较；为 0 时与 POC 低位比较。`DeltaPocMsbCycleLt` 按 7.4.7.1 式 (7-52)：第 0 项与第 `num_long_term_sps` 项取本项的 `delta_poc_msb_cycle_lt`，其余各项加上前一项的 `DeltaPocMsbCycleLt`。规范要求同一低位的候选多于一个时带 MSB，按完整 POC 比较才能分开两个同低位的长期参考 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 120 页]。
- 锚点之后的 `lt_idx_sps` 项，与末尾剩下的 `RefPicSetLtCurr` 项按次序配对。
- 还有剩余的 `lt_idx_sps` 项按"不用于本帧"处理，POC 低位取一个不在 `RefPicSetLtCurr` 里的长期参考，没有这样的长期参考时写 0；同一 POC 低位有多个长期参考时按 `RefPicSetLtCurr` 的次序区分"用于本帧"。
- 不用于本帧的项属于 `RefPicSetLtFoll`，8.3.2 允许它在 DPB 里不存在：不用于本帧的显式项不核对，不用的 `lt_idx_sps` 项找不到候选也不拒绝。
- 配不上（用于本帧的显式项在 `RefPicSetLtCurr` 里找不到、`RefPicSetLtCurr` 指向无效槽、同一 `lt_idx_sps` 项两次要求不同的值）时拒绝。

SPS 侧的 `used_by_curr_pic_lt_sps_flag` 不在标准 DXVA 结构里；本库按上面的次序推断，推断不出时拒绝，不写半张表。限制：在这个推断下，本帧使用的 `lt_idx_sps` 项总是按片头次序取的前几项（或被显式锚点分隔的各段的前几项）；码流若只把后一项标为使用而把前一项标为不用，DXVA 只给出使用的参考（`RefPicSetLtCurr`），不会给出 SPS 的使用标志，本库会把前一项写成"用于本帧"。

### 7.5 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `VCODEC_HEVC_OK` | 通过 | — | — |
| 1 | `VCODEC_HEVC_REJ_PRIV_NULL` | `Cpu` 为空 | `rps.cpu` | 0 |
| 2 | `VCODEC_HEVC_REJ_PRIV_SIZE` | `Size` 小于 3,200 | `rps.size` | 传入的 `Size` |
| 3 | `VCODEC_HEVC_REJ_PIC_NULL` | `Pic` 为空 | `pic` | 0 |
| 7 | `VCODEC_HEVC_REJ_SLICE_NULL` | `Slice` 为空 | `slice` | 0 |
| 14 | `VCODEC_HEVC_REJ_RPS` | 还原、反推或写表前的检查不通过 | 见下 | 该字段的取值 |
| 15 | `VCODEC_HEVC_REJ_RPS_LT` | 长期参考配不上 | 见下 | 该字段的取值 |

码 13 的字段名（写表时也可能返回）：`log2_max_pic_order_cnt_lsb_minus4`（大于 12，`vcodec_hevc_rps_write` 入口检查，长期项按它取低位）、`delta_idx_minus1`（不小于 `num_short_term_ref_pic_sets`）。这两项与第 6.4 节列出的是同一组字段。

码 14 的字段名：`PicOrderCntValList`（参考的 POC 等于当前帧、delta 重复或超出 16 位，`Value` 是该参考的槽号）、`short_term_ref_pic_set_idx`（不小于 64）、`delta_idx_minus1`（推导出的 `RefRpsIdx` 不小于 64，`Value` 是 `delta_idx_minus1`）、`ucNumDeltaPocsOfRefRpsIdx`（大于 15，表里放不下）、`st_ref_pic_set`（反推无解，`Value` 是 `RefRpsIdx`）。还原路径的短期参考最多 15 项（`RefPicList` 15 个槽），没有"集合超过 16 项"一类的拒绝。

码 15 的字段名：`RefPicSetLtCurr`（指向无效槽、重复同一项、或本帧使用的项超过列表的项数）、`num_long_term_sps`（本帧使用的经 `lt_idx_sps` 引用的项超过 `num_long_term_sps`）、`lt_idx_sps`（不小于 `num_long_term_ref_pics_sps`，或同一项要求不同的值）、`poc_lsb_lt`（用于本帧的显式长期项在 `RefPicSetLtCurr` 里找不到，`Value` 是它的 POC 低位）。

出参 `VCODEC_HEVC_RPS`：

| 字段 | 含义 |
|---|---|
| `StWritten` | 写了的 `st` 下标；IDR、显式且不预测或反推失败时为 `VCODEC_HEVC_RPS_NO_INDEX` |
| `LtWritten`、`LtIndex[32]` | 写了的 `lt` 项数与下标，按片头 `lt_idx_sps` 首次引用的次序（不保证升序；同一个项重复引用只记一次） |
| `RefRpsIdx` | 片头预测反推出的被预测集合下标；没有反推时为 `VCODEC_HEVC_RPS_NO_INDEX` |
| `Set` | 还原本帧短期集合的结果，供调用方核对；IDR 帧不还原，为 0 |

拒绝时 `Cpu` 不动，出参里已经填好的项保留（例如反推失败时 `RefRpsIdx` 与 `Set` 已填），调用方据此写日志。

## 8. 参考与 POC

`vcodec_hevc_refs_write(Pic, Surfaces, Gray, Table, &Refs, &Err)` 写参考与 POC 的寄存器：reg021 的 `error_intra_mode`、reg065 的当前图 POC、reg067～082 的十六个参考 POC、reg099 的参考有效位、reg103 的 `ref_pic_layer_same_with_cur`、reg132 的错误参考、reg164～179 的参考帧地址、reg181～196 的参考 colmv 与 reg200～204 的 POC 高位。`Pic` 是 SDK 的 `DXVA_PicParams_HEVC`，`Surfaces` 是 128 项的表面表（按 `Index7Bits` 取，字段见 `vcodec_hevc.h` 的 `VCODEC_HEVC_SURFACE`），`Gray` 是调用方给的错误参考表面（可为 NULL，含义见 8.2 节），`Table` 是已初始化的写表。函数只追加条目，不排序、不核对；入口在五段写完以后排序并核对。出参 `VCODEC_HEVC_REFS` 的 `ErrorGray`、`ErrorIsCurrent` 与 `ErrorRef` 一起区分错误参考是灰色表面、当前帧还是可用参考。

写表失败时把条目数恢复为调用前的值，表里不留半份参考条目。`Out` 与 `Err` 可省（NULL）。

### 8.1 参考的选取

- `RefPicList` 的十五项按 DXVA 的次序对应参考格 0～14。`bPicEntry` 为 `0xFF`（未指定）或 `0x7F`（`Index7Bits` 为无效值）的槽是空槽，不是参考。
- 表面已分配：`LumaGpu` 与 `ColmvGpu` 都不为 0。
- 参考可用：表面已分配，`ColmvValid` 为 1，且 `Stride`、`HeightAligned`、`BitDepth` 都与当前表面相同。`ColmvValid` 为 1 表示该号最近一次解码已提交且尺寸相同；为 0 的参考不能作参考，按缺失处理。硬件对全部参考只用一套行距与亮度平面大小（reg018～020，取自输出表面），布局不同的参考会按输出的行距读错位置，同样按缺失处理、记进 `MissingRefs`，也不参与错误参考的挑选。
- 空槽与不可用的参考槽（表面缺失、colmv 无效或布局与当前表面不同）都换成错误参考的亮度地址与 colmv 地址，其中的空槽在 reg099 的对应位写 0，有 `bPicEntry` 的槽仍写 1。因此 reg164～179 与 reg181～196 的每个地址都不为 0。
- 空槽的 POC 写 0；有 `bPicEntry` 的槽即使表面缺失，也保留 `PicOrderCntValList[i]` 的 POC。
- 第十六格（下标 15）不是 DXVA 的结构项：POC 写 0，亮度与 colmv 地址填错误参考，POC 高位写 0。它没有 reg099 有效位，硬件不把它当参考 [推断]。MPP 把结构扩成十六项（`RefPicList` 与 `PicOrderCntValList` 都是十六项），HAL 的循环也走十六次，空槽（含第十六格）在 POC 高位写 3 [参考: ext-src/rockchip-mpp/mpp/common/h265d_syntax.h:172][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1053][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1114-1120]；本库的第十六格不是 DXVA 的项，也没有 reg099 的有效位，因此写 0。
- reg099 的 bit i 对应参考格 i，位序是每四位一组、组后四位 0，最高位在 bit 26（`VDPU381_HEVC_REF_VALID_SHIFT`）。十五个参考都有效时整字为 `0x070F0F0F` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:474-492][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:46-65]。
- reg103 的低十六位全写 1，表示当前图与参考在同一层 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:999]。主线按有效参考逐位或 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:478]；HEVC 只解一层，全 1 与逐位或等价，无效槽由 reg099 屏蔽（第十六格没有有效位，见 8.1 节）。

`PicOrderCntValList[i]` 原样写进 reg067～082；DXVA 的 POC 是 32 位有符号数，写到寄存器时按补码当作 32 位无符号字 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1059]。

槽 i 的 POC、地址、colmv 与有效位都取 `RefPicList[i]`，槽的次序由主机的 DPB 决定，硬件按 POC 找参考 [推断]。依据：片头与参考集表只给参考与当前图的 POC 差，参考的地址只能按 POC 在 reg067～082 里找到；MPP 的 HAL 与主线内核都把同一项的 POC、地址与有效位写进同一个槽，槽的次序各取自己的 DPB 次序 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1053-1104][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:462-479]。MPP 的 DPB 要等图离开参考集且已输出才空出，同一帧的槽次序因此可以与本库的调用方不同；本库不依赖这一次序。

### 8.2 错误参考

reg132 的错误参考取 POC 与当前帧最接近的可用参考，距离为 `|PicOrderCntValList[i] − CurrPicOrderCntVal|`。距离按 64 位有符号数算，避免两个 32 位 POC 相差超过 2^31 时溢出；距离相同时取 `RefPicList` 中靠前的一项。一个可用参考也没有时，错误参考是调用方在入参里给的灰色表面（解码器自有的一块灰色表面，见 [D3D11 视频解码器的设计](../../d3d11-video/decoder/design.md)），reg021 的 `error_intra_mode` 写 0；没有给灰色表面（或它的亮度与 colmv 地址不全）时，错误参考就是当前帧的亮度地址，`error_intra_mode` 写 1；有可用参考时同样写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1049-1122]。灰值照 FFmpeg 软件解码的缺失参考：8 位 128、10 位 512 [参考: ext-src\ffmpeg-libavcodec\libavcodec\hevc\refs.c 的 `generate_missing_ref`]。reg021 的另外两位固定：`inter_error_prc_mode` 为 0，`error_deb_en` 为 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:947-949]。

### 8.3 POC 高位

reg200～204 每格 4 位，每个寄存器 8 格：reg200 放参考 0～7，reg201 放参考 8～15，reg202 与 reg203 放参考 16～31（HEVC 不用，写 0），reg204 是当前图（写 0）。RK3588 上这一段每帧写 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1237-1246]。

错误参考就是当前帧时，换成错误参考的参考格在对应格写 3，其余格写 0。这个值把"换成当前帧的槽"与当前图自己的 POC 分开 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1114-1120][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:806-852]。错误参考是调用方给的灰色表面时不写 3：它不是当前帧，POC 高位保持 0。

MPP 只对空槽（`bPicEntry` 为 `0xFF` 或 `0x7F`）写 3 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1114-1120]；本库对有 `bPicEntry` 但表面缺失或 colmv 无效的槽也写 3。原因是这种槽保留自己的 POC 低位（8.1 节），它可能与当前帧的 POC 相同，只有写 3 才能让它与当前帧分开。

### 8.4 位与宽度

| 寄存器 | 偏移 | 宽 | 内容 | 来源 |
|---|---|---|---|---|
| reg021 | `0x054` | bit0～2 | 帧间错误处理方式 1 位、`error_intra_mode` 1 位、`error_deb_en` 1 位 | `VDPU381_REG021_*` |
| reg065 | `0x104` | 32 | 当前图的 POC（`CurrPicOrderCntVal`） | `VDPU381_REG_CUR_TOP_POC` |
| reg067～082 | `0x10C`～`0x148` | 16 × 32 | 参考格 0～14 的 `PicOrderCntValList[i]`，格 15 写 0 | `VDPU381_HEVC_REF_POC_REG` |
| reg099 | `0x18C` | 15 位，分组 8 | 参考有效位，bit i 对应格 i | `VDPU381_HEVC_REF_VALID_SHIFT` |
| reg103 | `0x19C` | bit0～15 | `ref_pic_layer_same_with_cur`，全 1 | `VDPU381_REG103_HEVC_REF_SAME_LAYER_*` |
| reg132 | `0x210` | 32 | 错误参考的亮度地址（带地址标志） | `VDPU381_REG_ERROR_REF_BASE` |
| reg164～179 | `0x290`～`0x2CC` | 16 × 32 | 参考格 0～15 的亮度地址（带地址标志） | `VDPU381_REG_REF_BASE` |
| reg181～196 | `0x2D4`～`0x310` | 16 × 32 | 参考格 0～15 的 colmv 地址（带地址标志） | `VDPU381_REG_REF_COLMV_BASE` |
| reg200～204 | `0x320`～`0x330` | 5 × 32 | POC 高位，每格 4 位 | `VDPU381_REG_REF_POC_HIGH`、`VDPU381_REG_CUR_POC_HIGH` |

寄存器常量与位序在 `vdpu381_hevc_regs.h` 里。reg021、reg103 与 reg132 的写入属于本函数，入口不再重复写这三个偏移（reg021 在公共段、reg103 在参数段、reg132 在地址段）。

### 8.5 原因码与出参

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 3 | `VCODEC_HEVC_REJ_PIC_NULL` | `Pic` 为空 | `pic` | 0 |
| 16 | `VCODEC_HEVC_REJ_TABLE_NULL` | `Table` 为空 | `refs.table` | 0 |
| 17 | `VCODEC_HEVC_REJ_SURFACE_NULL` | `Surfaces` 为空 | `refs.surfaces` | 0 |
| 18 | `VCODEC_HEVC_REJ_CUR_PIC` | `CurrPic.bPicEntry` 为 `0xFF` | `CurrPic` | 该值 |
| 18 | `VCODEC_HEVC_REJ_CUR_PIC` | `CurrPic.Index7Bits` 为 `0x7F`，或当前图的表面没有分配 | `CurrPic.Index7Bits` | 该下标 |
| 19 | `VCODEC_HEVC_REJ_WTAB` | 写表的条目数已达 384 | 写表层给出的字段名 | 该字段的取值 |

出参 `VCODEC_HEVC_REFS`：

| 字段 | 含义 |
|---|---|
| `MissingRefs` | bit i 为 1：`RefPicList[i]` 有 `bPicEntry`，但不可用（表面缺失、colmv 无效，或 `Stride`、`HeightAligned`、`BitDepth` 与当前表面不同）。调用方按这一位图对每个缺失参考各写一条日志；空槽不算缺失 |
| `ValidRefs` | 写进 reg099 的整字；bPicEntry 有效的格置 1，包括换成错误参考的格 |
| `ErrorRef` | 错误参考的 `Index7Bits`；没有可用参考时是 `CurrPic.Index7Bits` |
| `ErrorIsCurrent` | 1 表示错误参考就是当前帧 |
| `ErrorIntraMode` | 1 表示没有可用参考，reg021 的 `error_intra_mode` 写 1 |

调用方按 `ErrorIsCurrent` 与 `ErrorIntraMode` 写一条选择结果，不为每个替换的参考格重复写日志。

## 9. 图像级寄存器与写表

`vcodec_hevc_build(In, Priv, Out, Err)` 是这一层的入口，每帧调用一次：先核对并补齐码流，把 SPS/PPS 格、参考集表与缩放表写进这一帧的私有表，再把五段的每个可写偏移写进 `RKG_VID_SUB_PRIV`，按偏移升序排好，最后按内核的规则核对一遍。`In`、`Out` 与原因码见 `vcodec_hevc.h` 的 `VCODEC_HEVC_BUILD_IN`、`VCODEC_HEVC_BUILD_OUT` 与 `VCODEC_HEVC_REJ_*`。

### 9.1 条数

写表共 163 条，其中地址条目 50 条；`scaling_list_enabled_flag` 为 1 时多写 reg180 一条，是 164 条与 51 条。按段分：

| 段 | 偏移 | 条数 | 不写的偏移 |
|---|---|---|---|
| 公共 | `0x020`～`0x080` | 23 | 内核自管的 `0x028`、`0x02C` |
| 参数 | `0x100`～`0x1C0` | 49 | — |
| 地址 | `0x200`～`0x314` | 69（有缩放表 70） | 没有缩放表时的 `0x2D0` |
| POC 高位 | `0x320`～`0x330` | 5 | — |
| 统计 | `0x400`～`0x454` | 17 | 内核自管的 `0x41C`、`0x424`～`0x430` |

- 内核自管的 `0x028`、`0x02C`、`0x380`、`0x41C` 与 `0x424`～`0x430` 不出现在写表里 [参考: driver/video_calc.h:2956-2961][参考: driver/video_calc.h:3115-3124]。
- 参考与 POC 的偏移（reg021、reg065、reg067～082、reg099、reg103、reg132、reg164～179、reg181～196 与 reg200～204）由 `vcodec_hevc_refs_write` 写，入口不重复写，因此这五个段合起来每个可写偏移出现一次。
- 每个可写偏移都写一遍，值可以为 0；内核只写条目里的偏移，不靠寄存器的缺省值。唯一的例外是 `0x2D0`：缩放表关闭时这一段本帧不用，不写 reg180，也不计为可写偏移，因此地址段是 69 条而不是 70 条。

### 9.2 码流缓冲

- 码流缓冲只放这一帧的片段：每片段以三字节或四字节起始码开头，NAL 类型为 0～9 或 16～21，按片表次序首尾相接，覆盖整个 `StreamLength`；片表覆盖范围之外不能有字节，片段之间不能有空隙或重叠。
- `StreamSize = align(StreamLength, 16) + 64`，reg016 写这个长度，reg128 与 reg129 写缓冲起点；`StreamCpu` 从 `StreamLength` 到 `StreamSize` 的字节清 0，`StreamCapacity` 小于 `StreamSize` 时拒绝 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:944-954][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1015-1047]。
- reg017 写片数。硬件从缓冲起点自己解析参数集与片头，不读片表的位置；因此每次提交只放这一帧的片段，不能整段交含多帧的码流（见 [README.md](README.md) 的"边界"）。
- 片头解析（第 6 节）核对每个片段的起始码与 NAL 类型、第一个片段的 `first_slice_segment_in_pic_flag`、参考集位数，并取 `pps_id` 与参考集语法。每个片段的 `wBadSliceChopping` 必须是 0；1～3 表示片被切开，返回 `SLICE_CHOP`。

### 9.3 公共段（寄存器 8～32）

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x020` | reg008 | 0（字节序与交换都关） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:48-60] |
| `0x024` | reg009 | `dec_mode` = 0（HEVC） | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:20-23] |
| `0x030` | reg012 | bit0 `wr_ddr_align_en` = 没有 tile 时 1、有 tile 时 0，bit1 `colmv_compress_en` = 1，bit7 `wait_reset_en` = 1，bit8 `scanlist_addr_valid_en` = 缩放表打开 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:998][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1030-1032][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:425] |
| `0x034` | reg013 | bit0 `timeout_mode`、bit9 `h26x_streamd_error_mode`、bit15 `colmv_error_mode`、bit18 `h26x_error_mode` 各 1；bit24 `cur_pic_is_idr` 取 `IdrPicFlag` | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:944-946][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1142-1143] |
| `0x038`、`0x03C` | reg014、reg015 | 0（不做 FBC，`rlc_mode` 与起始位为 0） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:139-148] |
| `0x040` | reg016 | 码流长度按 16 字节对齐再加 64 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1018-1027] |
| `0x044` | reg017 | 片数 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:951] |
| `0x048`、`0x04C` | reg018、reg019 | 行距 / 16（色度与亮度同一行距） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:966-967] |
| `0x050` | reg020 | 行距 × 对齐高度 / 16 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:968] |
| `0x054` | reg021 | 由参考层写，见第 8 节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:947-949] |
| `0x058`、`0x05C` | reg022、reg023 | 0（不用错误 ROI） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:203-215] |
| `0x060`、`0x064` | reg024、reg025 | 0（RK3588 的 CABAC 错误使能） | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1034-1037] |
| `0x068` | reg026 | `0x800FFFEF`：低 20 位块门控 `0xfffef`，bit31 `reg_cfg_gating_en` 为 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1035][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1046] |
| `0x06C`～`0x07C` | reg027～031 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:233-274] |
| `0x080` | reg032 | 超时阈值，见 9.7 | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:281-290] |

### 9.4 参数段（寄存器 64～112）

| 偏移 | 寄存器 | 值 |
|---|---|---|
| `0x100` | reg064 | 0（整帧、硬件参考集、整包与非末包；首片标志由硬件从片头解析） |
| `0x104` | reg065 | 由参考层写 `CurrPicOrderCntVal` |
| `0x108` | reg066 | 0（HEVC 没有底场 POC） |
| `0x10C`～`0x148` | reg067～082 | 由参考层写十六个参考的 POC，第十六格写 0 |
| `0x14C`～`0x188` | reg083～098 | 0（H.264 的其余场 POC） |
| `0x18C` | reg099 | 由参考层写十五个参考的有效位 |
| `0x190`～`0x198` | reg100～102 | 0（H.264 的参考场信息） |
| `0x19C` | reg103 | 由参考层写 `0xffff` |
| `0x1A0` | reg104 | 0（HEVC 只解一层） |
| `0x1A4`～`0x1BC` | reg105～111 | 0（reg105 属 AVS2 与 VP9，reg106～111 仅 VP9；H.264 不使用这一组，也写 0） |
| `0x1C0` | reg112 | 0（错误参考的场信息） |

寄存器与保留段的划分见 `vdpu381_hevc_regs.h` 与 [common/design.md](../common/design.md)。

### 9.5 地址段（寄存器 128～197）

| 偏移 | 寄存器 | 内容 | 标志 |
|---|---|---|---|
| `0x200`、`0x204` | reg128、129 | 码流起点（两处同值） | 地址 |
| `0x208` | reg130 | 当前帧输出表面 | 地址 |
| `0x20C` | reg131 | 当前帧 colmv | 地址 |
| `0x210` | reg132 | 错误参考的表面，由参考层写 | 地址 |
| `0x214`～`0x238` | reg133～142 | 行缓冲十类的起点，块地址加该类的块内偏移 | 地址 |
| `0x23C`～`0x27C` | reg143～159 | 0（保留） | 普通 |
| `0x280` | reg160 | 0（仅 VP9 用） | 普通 |
| `0x284` | reg161 | SPS/PPS 格段（私有表偏移 28,672） | 地址 |
| `0x288` | reg162 | 0（仅 VP9 用） | 普通 |
| `0x28C` | reg163 | 参考集表段（私有表偏移 36,864） | 地址 |
| `0x290`～`0x2CC` | reg164～179 | 十六个参考帧的表面，由参考层写 | 地址 |
| `0x2D0` | reg180 | 缩放表段（私有表偏移 40,960），只在缩放表打开时写 | 地址 |
| `0x2D4`～`0x310` | reg181～196 | 十六个参考的 colmv，由参考层写 | 地址 |
| `0x314` | reg197 | CABAC 表段（私有表偏移 0） | 地址 |

- 行缓冲十类的偏移与大小由 `vcodec_hevc_layout` 给出，见第 1.4 节 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:57-111]。
- reg180 的写法取 MPP 的分支：缩放表关闭时寄存器不写、`scanlist_addr_valid_en` 为 0，硬件不读这一段 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:411-429]。H.264 的库恒写 reg180，两者不同。
- 参考槽的地址由参考层按第 8.1 节填；任何参考地址都不为 0。

### 9.6 POC 高位与统计段

POC 高位段是寄存器 200～204，由参考层写：每格 4 位，reg200 放参考 0～7，reg201 放参考 8～15，reg202 与 reg203 放参考 16～31（HEVC 不用，写 0），reg204 是当前图（写 0）。没有可用参考、错误参考是当前帧时，换成当前帧的参考格写 3，其余写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1114-1120][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1237-1246]。

统计段写 17 个可写偏移，与 H.264、HEVC、VP9 共用同一份（`vcodec_regs.c` 的 `vdpu381_write_stat`，取值与依据见 [common/reference.md](../common/reference.md) 第 1.1 节）：

| 偏移 | 寄存器 | 值 | 依据 |
|---|---|---|---|
| `0x400` | reg256 | `0xB`：`axi_perf_work_e`、`axi_perf_clr_e`、`axi_cnt_type` 各 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:183-185] |
| `0x404` | reg257 | 1：`addr_align_type` 为 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:187] |
| `0x408`～`0x418`、`0x420`、`0x434` | reg258～262、reg264、reg269 | 0 | — |
| `0x438` | reg270 | `0x311300FF`：`bus2mc_buffer_qos_level` 255、`axi_rd_hurry_level` 3、`axi_wr_qos` 1、`axi_wr_hurry_level` 1、`axi_rd_qos` 3，按字段拼出 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:189-194][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:972-983] |
| `0x43C` | reg271 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:195] |
| `0x440`～`0x454` | reg272～277 | 0 | — |

### 9.7 超时阈值

- 像素数是 `align(宽, 64) × align(高, 16)`，宽高是 `PicWidthInMinCbsY`、`PicHeightInMinCbsY` 乘最小编码块的边长；不按 CTB 对齐。按主线的四档（公共的 `vdpu381_timeout_threshold`）：小于 1920×1088 写 `0xefffff`，小于 4096×2304 写 `0x2cfffff`，小于 7680×4320 写 `0x4ffffff`，其余写 `0xffffffff` [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:448-457][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.h:28-30]。
- 对齐口径与主线相同：主线的像素数取解码格式的宽高，解码格式按编码格式的步长（宽 64、高 16）向上取整 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-529]。320×240 的帧按 320×240 判，落在 1080P 档；1920×1040、CTB 64 的帧按 1920×1040 判，落在 1080P 档（按 CTB 对齐会是 1920×1088）；1920×1080 按 1920×1088 判，恰等于第一档的上界，按"小于"落在 4K 档。
- 调用方给出非 0 的 `TimeoutThreshold` 时原样写入，故障用例写 1。

### 9.8 入口的拒绝

除各层的检查（布局、私有表、片头解析、参考集表、参考与 POC）外，入口按下面的次序检查，遇到第一个不通过就返回，出参给出字段名与取值：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 16 | `TABLE_NULL` | 写表为空 | `table` |
| 17 | `SURFACE_NULL` | 表面表为空 | `surfaces` |
| 18 | `CUR_PIC` | `CurrPic.bPicEntry` 为 `0xFF`，或 `CurrPic.Index7Bits` 为 `0x7F`；当前表面没有分配；当前表面的 `Stride`、`HeightAligned`、`BitDepth` 不等于 `OutputStride`、`OutputHeight` 与码流的位深 | `CurrPic`、`CurrPic.Index7Bits`、`CurrPic.Stride`、`CurrPic.HeightAligned`、`CurrPic.BitDepth` |
| 20 | `INPUT_NULL` | 输入结构为空 | `in` |
| 21 | `STREAM_NULL` | 码流的 CPU 指针为空 | `stream.cpu` |
| 22 | `STREAM_CAP` | 缓冲容量小于补齐后的码流长度 | `stream.capacity` |
| 23 | `CHROMA` | `chroma_format_idc` 不是 1，或 `separate_colour_plane_flag` 为 1 | `chroma_format_idc`、`separate_colour_plane_flag` |
| 24 | `BIT_DEPTH` | 两个位深不同，或不是 8 位、10 位 | `bit_depth_luma_minus8`、`bit_depth_chroma_minus8` |
| 25 | `LAYOUT` | 布局层拒绝：尺寸、CTB、行距或对齐高度 | 布局层的字段名 |
| 26 | `SLICE_CHOP` | `wBadSliceChopping` 不是 0 | `wBadSliceChopping` |
| 27 | `SLICE_ORDER` | 片段之间有间隙或重叠 | `slice.location` |
| 28 | `STREAM_EXTRA` | 片表覆盖范围之外还有字节 | `stream.extra` |
| 19 | `WTAB` | 写表的本地核对不通过 | 核对层的字段名 |

- 判定的先后：输入、图像参数、写表与私有表指针、表面表、片表、码流指针、4:2:0 与位深、当前图、`wBadSliceChopping`、布局、当前表面的布局、码流容量与补零、片表覆盖、片头解析、私有表三段、写表五段、本地核对。
- 码 1～15 属于布局、私有表、片头解析、参考集表与参考层的检查，见各自的章节；`vcodec_hevc_reason_name(Code)` 给出短名（`OK`、`CHROMA` 等），未知码返回 `"?"`。
- 本地核对用调用方给的预留区 `[ResvStart, ResvStart + ResvSize)`；开发板上预留区是 `[0x200000, 0x10200000)`，落在其中的地址返回 `WTAB`，字段名 `entry.value` [参考: driver/video_calc.h:3167-3172]。

### 9.9 出参

| 字段 | 含义 |
|---|---|
| `PpsId` | 片头解析出的 `pps_id`，也是 SPS/PPS 格的取项下标 |
| `StWritten` | 参考集表写了的 `st` 下标；没有写时为 `VCODEC_HEVC_RPS_NO_INDEX` |
| `LtWritten`、`LtIndex` | 参考集表写了的长期项数与下标，按片头首次引用的次序 |
| `RefRpsIdx` | 片头预测反推出的被预测集合下标；没有反推时为 `VCODEC_HEVC_RPS_NO_INDEX` |
| `MissingRefs` | bit i 为 1：`RefPicList[i]` 有 `bPicEntry`，但不可用（表面缺失、colmv 无效，或 `Stride`、`HeightAligned`、`BitDepth` 与当前表面不同） |
| `SliceCount` | 本帧的片段数 |

调用方按 `MissingRefs` 对每个缺失参考各写一条日志，不重复写每个替换的参考格。
