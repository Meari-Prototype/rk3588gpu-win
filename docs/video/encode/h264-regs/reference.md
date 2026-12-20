# H.264 编码寄存器库的接口

本文件写编码寄存器库对外的定义与接口：可写区段与地址表、布局用到的寄存器与位、缓冲布局、参数集、每帧的 1341 条写表与其来源、入口与结果判定、ROI 配置块、原因码，以及与厂商调优补丁的差异。设计理由见 [design.md](design.md)。

## 1. 寄存器与写表

寄存器是单元内的 4 字节偏移，写表的 `Reg` 直接取这个偏移，寄存器号 = 偏移 / 4。字段常量按 `VENC_580_<段>_<字段>_SHIFT` 与 `_MASK` 成对给出，放在 `vepu580_regs.h`；移位与宽度取自 MPP 寄存器结构的位域，名字自定 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:24-47][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:87-984]。

写表的头是 16 字节：magic `'WKGR'`、版本 1、单元 3、格式 `0x100`、条目数、标志；其后是 2048 条以内的条目，每条 8 字节（偏移、标志、值）[参考: driver/rk3588gpu_wddm.h:1886-1894]。

### 1.1 可写区段

七段里具名、非保留的偏移共 1341 个，按偏移升序合并成 29 段，从 `0x030` 到 `0x347C`。内核自管的八个偏移（`0x000`、`0x010`、`0x014`、`0x020`、`0x024`、`0x028`、`0x02C`、`0x304`）不在其中。看门狗 `0x038` 在可写区段里，由用户态写。

| 段 | 偏移 | 条数 | 内容 |
|---|---|---|---|
| 1 | `0x0030`～`0x005C` | 12 | 控制：总线映射、看门狗、QoS、空闲与功能使能、RDO 门控、核号 |
| 2 | `0x0280`～`0x02DC` | 24 | 基础：输入、重建写、参考读、码流、滤波、ROI、错误缓冲地址 |
| 3 | `0x0300` | 1 | 基础：语法、QP、当前帧作参考 |
| 4 | `0x0310`～`0x0338` | 11 | 基础：尺寸、填充、输入格式、颜色转换、图片偏移与行距 |
| 5 | `0x0350`～`0x0358` | 3 | 基础：码率开关、QP 范围、块的目标位数 |
| 6 | `0x0360`～`0x0368` | 3 | 基础：片切分 |
| 7 | `0x0370` | 1 | 基础：运动搜索范围 |
| 8 | `0x0374`～`0x0378` | 2 | 基础：运动搜索配置与缓存 |
| 9 | `0x0380` | 1 | 基础：全局运动矢量 |
| 10 | `0x0390` | 1 | 基础：ROI 使能 |
| 11 | `0x03A0`～`0x03A4` | 2 | 基础：RDO 配置与帧内代价 |
| 12 | `0x03B0`～`0x03DC` | 12 | 基础：NAL、SPS、PPS、片头与参考标记 |
| 13 | `0x03F0`～`0x03F4` | 2 | 基础：片配置与片位置 |
| 14 | `0x1000`～`0x1028` | 11 | 码率：QP 调整与阈值 |
| 15 | `0x1030`～`0x1060` | 13 | 码率：ROI 的 QP 阈值、AQ 阈值与步进 |
| 16 | `0x1070`～`0x1074` | 2 | 码率：模式判决的 SAD 与 MADI 阈值 |
| 17 | `0x1080`～`0x10E0` | 25 | 码率：色度 KLUT 偏移与权重 |
| 18 | `0x1700`～`0x1728` | 11 | 参数：帧内代价阈值与权重 |
| 19 | `0x1730` | 1 | 参数：量化偏置 |
| 20 | `0x1740`～`0x1758` | 7 | 参数：ATR 阈值与权重 |
| 21 | `0x1760`～`0x177C` | 8 | 参数：运动搜索的 SQI 阈值与权重 |
| 22 | `0x1800`～`0x18CC` | 52 | 参数：帧内预测的逐 QP 权重 |
| 23 | `0x1900`～`0x19CC` | 52 | 参数：RDO 的逐 QP 权重 |
| 24 | `0x2000`～`0x21E4` | 122 | RDO：模式判决的阈值与代价 |
| 25 | `0x2200`～`0x2C98` | 679 | 缩放：缩放矩阵、量化与反量化表 |
| 26 | `0x3000`～`0x3008` | 3 | OSD：反色与配置 |
| 27 | `0x3010`～`0x304C` | 16 | OSD：八个区域的位置 |
| 28 | `0x3050`～`0x306C` | 8 | OSD：八个区域的地址 |
| 29 | `0x3080`～`0x347C` | 256 | OSD：256 色调色板 |

段内每个 4 字节偏移都可写，值可以为 0。区段之外的偏移（含 `0x347C` 之后的偏移）都按 `KERNEL` 拒绝，种类是 `not-writable`。

### 1.2 地址表

地址表是基础段的 24 个地址寄存器（`0x280`～`0x2DC`）与 OSD 的 8 个地址寄存器（`0x3050`～`0x306C`），共 32 条，按偏移升序。标了地址标志的条目只能落在表里，值另判两条：小于 `0xFFE00000`、不在本进程的预留区。地址表里的条目没标地址而值非 0 时，同样判这两条；写 0 表示这一路缓冲不用，能通过。两张表与判定都取自内核共享头 `driver/video_wtab.h`（`RkgVidValidVepu580Writable`、`RkgVidValidVepu580Address`、`RkgVidValidSubmit`）。

每帧带地址标志的恰是表里用到的 13 个：

| 偏移 | 内容 | 本帧的取值 |
|---|---|---|
| `0x280` | 输入亮度起点 | 调用方给的 `SrcLuma` |
| `0x284`、`0x288` | 输入的第二、三笔 | NV12 的两笔都是 `SrcChroma` |
| `0x28C`、`0x290` | 重建写的 FBC 头与体 | 本帧写的那一份；体 = 头 + `FbcHdrSize` |
| `0x294`、`0x298` | 参考读的 FBC 头与体 | P 帧是另一份；IDR 帧是本帧，不写 0 地址 |
| `0x2A4`、`0x2A8` | 缩略帧的写与读 | 与重建帧同一份编号；IDR 帧的读指向本帧 |
| `0x2B0` | 码流上界 | 起点 + 容量 − 1 |
| `0x2B4`、`0x2B8` | 码流下界与读起点 | 码流起点 |
| `0x2BC` | 码流写起点 | 起点 + `HeaderLen`（IDR 帧是参数集长度） |

其余 11 个地址寄存器（`0x29C`、`0x2A0`、`0x2AC`、`0x2C0`～`0x2D4`、`0x2D8`、`0x2DC`）与 OSD 的 8 个按普通值 0 写，不带地址标志。

### 1.3 布局用的寄存器

| 偏移 | 字段 | 位 | 本库的取值 |
|---|---|---|---|
| `0x0310` | `pic_wd8_m1` | 10:0（11 位） | `ALIGN(Width, 16) / 8 − 1` |
| `0x0310` | `pic_hd8_m1` | 26:16（11 位） | `AlignH / 8 − 1` |
| `0x0314` | `pic_wfill` | 5:0（6 位） | `ALIGN(Width, 16) − Width` |
| `0x0314` | `pic_hfill` | 21:16（6 位） | `AlignH − Height` |
| `0x0318` | `src_cfmt` | 5:2（4 位） | NV12 写 6 |
| `0x0318` | `out_fmt` | 7（1 位） | 带色度写 1 |
| `0x0334` | 亮度行距 | 16:0（17 位） | 调用方给的输入亮度行距 |
| `0x0338` | 色度行距 | 15:0（16 位） | 与亮度行距相同 |

- 宽、高先按 16 向上对齐，再除以 8 减 1；填充是这两者与原尺寸的差 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:742-745]。宽按 16 对齐，不是 `AlignW` 的 64：`AlignW` 只用于重建帧与缩略帧。两个字段各 11 位，能表到 16384 像素 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:365-370]。
- 输入格式的字段取自 MPP 的格式枚举：`VEPU5xx_FMT_YUV420SP` 是 6；除 YUV400 之外 `out_fmt` 都写 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu5xx_common.h:69-87][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:749-757]。

## 2. 缓冲布局

`venc_h264_layout(Width, Height, Profile, StrideY, &Layout, &Err)` 算 NV12 输入与重建帧的大小。`Width`、`Height` 是图像的像素尺寸；`Profile` 是 SPS 的 `profile_idc`（66、77、100）；`StrideY` 是调用方 NV12 输入亮度平面的行距（字节）。返回原因码，`Err` 给出字段名与取值；`Layout` 可省，省去时只做入参检查。

`VENC_H264_LAYOUT` 的字段：

| 字段 | 算式或来源 | 用途 |
|---|---|---|
| `Width`、`Height`、`Profile` | 调用方给的取值 | 原样回写，供后续的参数集与写表使用 |
| `AlignW` | `ALIGN(Width, 64)` | 重建帧与缩略帧的宽 |
| `AlignH` | `ALIGN(Height, 16)` | 输入行数、`0x310` 的取整方式、输入色度起点 |
| `FbcH` | `AlignH + 16` | 重建帧与缩略帧的行数，多出的 16 行给 FBC 硬件使用 |
| `StrideY`、`StrideC` | 调用方给的行距；色度行距与它相同 | 写 `0x334`、`0x338` |
| `ChromaStart` | `StrideY × AlignH` | 输入色度起点（相对输入缓冲区首字节） |
| `InputSize` | `ChromaStart × 3 / 2` | NV12 输入的最小大小 |
| `FbcHdrSize` | `ALIGN(AlignW × FbcH / 64, 8 KiB)` | 一份重建帧的 FBC 头 |
| `FbcBdySize` | `AlignW × FbcH × 3 / 2` | 一份重建帧的 FBC 体 |
| `RecnSize` | `FbcHdrSize + FbcBdySize` | 一份重建帧，体的地址 = 首地址 + `FbcHdrSize` |
| `ThumbSize` | `ALIGN(AlignW / 64 × FbcH / 64 × 256, 8 KiB)`，从左到右求值 | 一份缩略帧 |
| `StreamMin` | `Width × Height × 3 / 2 + 64 KiB` | 码流缓冲的最小容量 |

- 四个大小的算式取自 MPP 的 `setup_hal_bufs`：对齐宽 64、对齐高 16 后再加 16 行，FBC 头与缩略帧各按 8 KiB 向上对齐 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:441-456]。加 16 行的原因写在同一个函数的上方：重建帧是 FBC 数据，硬件要额外 16 行 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:441-444]。
- 缩略帧的算式按 C 的从左到右求值：先算 `AlignW / 64 × FbcH`，再除以 64，高度不先截成 64 的整数倍 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:456]。1280×720 得 58,880 字节，对齐后 65,536；1920×1080 的 `FbcH` 是 1104，得 132,352 字节，对齐后 139,264；4096×2304 得 593,920 字节，对齐后 598,016。两个方向各自整除（1080p 按 17 行块）会比 MPP 分配的少 8 KiB。
- 对齐宽大于 4096 时要另配外部行缓冲，本库的尺寸上限即取在 4096 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:467-478]。
- 高的上限 2304 取自厂商驱动看门狗的一档：4096×2304 与更小的一档之间是 200 毫秒与 100 毫秒，本库按 4096×2304 这一档定尺寸 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:712-718]。
- 重建帧至少 4 份：MPP 把份数初值取 4，有参考配置时取到参考帧数加 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:458-464]。本库只算一份的大小，份数与分配由探针决定。
- 码流缓冲的算式是按图像大小估一份再加固定余量：P 帧的码流通常远小于原图，固定余量覆盖参数集、片头与码率波动，按码率控制关闭时的最坏情况取 [推断]。实际长度由硬件写在状态段的 `0x4000`。

### 2.1 输入行距的两条要求

亮度行距写 `0x334` 的 17 位、色度行距写 `0x338` 的 16 位 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:440-451]。NV12 的色度行距与亮度行距相同：MPP 对 `VEPU5xx_FMT_YUV420SP` 把 `c_stride` 取成 `y_stride`，两个行距一起写进寄存器 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:782-786][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:833-834]。两个寄存器取同一个值，上限由 16 位的 `0x338` 决定：最大 `0xFFFF` 字节（65,535）；本库要求行距是 16 的倍数，实际上限取 65,520。

MPP 的亮度行距取调用方给的行距，没给时才按宽度算 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:760-777]。本库要求调用方给的行距不小于宽、是 16 的倍数：硬件按 16 像素一块取输入，行距按 16 对齐后各块才对得齐，这与解码侧对行距的要求相同 [推断]。色度起点是"行距 × 对齐高"：MPP 按帧的垂直行距（即对齐后的高）算色度的偏移 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1419-1424]。

### 2.2 布局的原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `WIDTH_MIN` | 宽小于 64 | `width` |
| 2 | `WIDTH_MAX` | 宽大于 4096 | `width` |
| 3 | `HEIGHT_MIN` | 高小于 64 | `height` |
| 4 | `HEIGHT_MAX` | 高大于 2304 | `height` |
| 5 | `WIDTH_ODD` | 宽不是偶数 | `width` |
| 6 | `HEIGHT_ODD` | 高不是偶数 | `height` |
| 7 | `PROFILE` | profile 不是 66、77、100 | `profile` |
| 8 | `STRIDE_MIN` | 行距小于宽 | `stride` |
| 9 | `STRIDE_ALIGN` | 行距不是 16 的倍数 | `stride` |
| 10 | `STRIDE_MAX` | 行距大于 65,535，写不进 `0x338` 的 16 位 | `stride` |

判定的先后就是上表的次序：先判宽、高的上下限，再判宽、高的奇偶，然后判 profile，最后判行距的三条。码 1～7 是布局与参数集共用的配置检查 `venc_h264_check_config`（常量 `VENC_H264_CFG_REJ_*`），两层用同一套码与同一个函数。`Err.Value` 是该字段的取值。被拒时出参的布局保持全 0。

## 3. 参数集

`venc_h264_write_headers(Width, Height, Profile, Buf, Cap, &Ps, &Err)` 按 7.3.2.1.1 与 7.3.2.2 的语法顺序写成 Annex B：每个 NAL 单元四字节起始码、NAL 头、RBSP 与 `rbsp_trailing_bits`，RBSP 里的 `00 00 00`～`00 00 03` 由位写入器插防竞争字节。SPS 在前、PPS 紧接在后。

### 3.1 字段与取值

| 字段 | 取值 | 说明 |
|---|---|---|
| `profile_idc` | 66、77、100 | 入参 |
| `constraint_set1_flag` | profile 66 为 1，其余为 0 | 66 是 Constrained Baseline |
| 其余五个 constraint 位 | 0 | 7.4.2.1.1 的 NOTE 1 要求 profile 100 的前三位为 0 |
| `level_idc` | 按 Table A-1 选最小一档 | 见 3.2 |
| `seq_parameter_set_id` | 0 | |
| `chroma_format_idc` | 1（4:2:0） | 只有 profile 100 写 |
| `bit_depth_luma_minus8`、`bit_depth_chroma_minus8` | 0 | 只有 profile 100 写 |
| `log2_max_frame_num_minus4` | 12 | `frame_num` 是 16 位 |
| `pic_order_cnt_type` | 0 | |
| `log2_max_pic_order_cnt_lsb_minus4` | 12 | `poc_lsb` 是 16 位 |
| `max_num_ref_frames` | 1 | 只有一个参考 |
| `gaps_in_frame_num_value_allowed_flag` | 0 | |
| `pic_width_in_mbs_minus1` | `ALIGN(Width, 16) / 16 − 1` | |
| `pic_height_in_map_units_minus1` | `ALIGN(Height, 16) / 16 − 1` | |
| `frame_mbs_only_flag` | 1 | 只编帧 |
| `direct_8x8_inference_flag` | 1 | A.3.2 的 c) |
| 裁剪 | 宽高不是 16 的倍数时写 | 单位是 2 像素 |
| `vui_parameters_present_flag` | 0 | 不写 VUI |
| PPS 的 `entropy_coding_mode_flag` | 66 为 0，77 与 100 为 1 | A.2.1 |
| PPS 的 `num_ref_idx_l0/l1_default_active_minus1` | 0 | 各一个参考 |
| PPS 的 `weighted_pred_flag` | 0 | 不用加权预测 |
| PPS 的 `pic_init_qp_minus26` | 0 | `pic_init_qp` 是 26 |
| PPS 的两个色度 QP 偏移 | 0 | |
| PPS 的 `deblocking_filter_control_present_flag` | 1 | 片头带去块开关与偏移 |
| PPS 的 `transform_8x8_mode_flag` | profile 100 为 1，其余不写 | |

### 3.2 level

`venc_h264_level_for_mbs(MbsW, MbsH)` 按 Table A-1 选出最小的、同时满足三条的一档的 `level_idc`：一帧的宏块数不超过 `MaxFS`；宏块数乘 30 帧/秒不超过 `MaxMBPS`；宽、高方向的宏块数都不超过 `Sqrt(MaxFS × 8)`（A.3.1 的 f) 与 g)）。1b 档与 1 档的两个上限相同，本库不选它。

### 3.3 与 `0x3B4`、`0x3B8` 的一致性

两份参数集与基础段的两个语法寄存器取自同一份 `VENC_H264_PS`，字节里的语法元素与寄存器字段逐项对应：

| 寄存器 | 字段 | 与参数集的哪一项相同 |
|---|---|---|
| `0x3B4` | `log2_max_frame_num_minus4` | SPS 的同名字段 |
| `0x3B4` | `direct_8x8_inference_flag` | SPS 的同名字段 |
| `0x3B4` | `log2_max_pic_order_cnt_lsb_minus4` | SPS 的同名字段 [推断] |
| `0x3B8` | `entropy_coding_mode_flag` | PPS 的同名字段 |
| `0x3B8` | `transform_8x8_mode_flag` | PPS 的同名字段 |
| `0x3B8` | `constrained_intra_pred_flag` | PPS 的同名字段（自写参数集时 0） |
| `0x3B8` | 参考列表 0、1 的缺省数减一 | PPS 的同名字段 |
| `0x3B8` | `pic_init_qp` | PPS 的 26 加偏移 |
| `0x3B8` | 两个色度 QP 偏移 | PPS 的同名字段 |
| `0x3B8` | `weighted_pred_flag` | PPS 的同名字段 |
| `0x3B8` | `deblocking_filter_control_present_flag` | PPS 的同名字段 |

单测把写出的字节解析回来，逐字段与 `VENC_H264_PS` 的字段、与两个寄存器的字段比较。

### 3.4 参数集的原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1～7 | `WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`PROFILE` | 配置检查，与布局同一套码（`VENC_H264_CFG_REJ_*`） | `width`、`height`、`profile` |
| 8 | `BUFFER` | 容量装不下两份参数集；`Err.Value` 是真实需要的字节数 | `buffer` |

## 4. 每帧的写表

一帧一张表，写满可写区段的 1341 个偏移，每个偏移一次。

| 段 | 条数 | 偏移 | 来源 |
|---|---|---|---|
| 控制段与基础段 | 83 | `0x0030`～`0x03F4` 中的具名偏移，加 OSD 的八个地址 | MPP 的 `setup_vepu580_normal`、`prep`、`codec`、`io_buf`、`recn_refr`、`me` |
| 调优段 | 1258 | `0x1000`～`0x347C` 中的具名偏移 | MPP 的 `setup_vepu580_rdo_pred`、`rdo_cfg`、`rdo_bias_cfg`、`rc_base`、`l2`，再经调优补丁覆盖（第 6 节） |
| 合计 | 1341 | 与可写区段的总数相同 | 入口核对每个可写偏移都在表里 |

各段的来源函数是厂商驱动在同一处写寄存器的那几个函数 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2164-2291]；本库按它们的语义自写码流与取值，不复用代码。

### 4.1 控制段与基础段（83 条）

| 偏移 | 条数 | 取值 | 来源与说明 |
|---|---|---|---|
| `0x0030` | 1 | `0x08007000` | BS 写通道的端序 7、AFBC 块大小 1 |
| `0x0034` | 1 | `0x00000080` | 读通道未完成事务的判定位 |
| `0x0038` | 1 | 时限毫秒数 × 2320 | 看门狗；时限按 16 对齐后的像素数分 50、100、200、400 毫秒四档 |
| `0x003C`～`0x0050` | 6 | 0 | QoS 的开关、周期与三个阈值，以及空闲检测 |
| `0x0054` | 1 | `0x00000007` | 功能使能：时钟开、内部复位撤销、完成时更新运动矢量预测 |
| `0x0058`、`0x005C` | 2 | 0 | RDO 门控、核号 |
| `0x0280`～`0x02DC` | 24 | 见 1.2 与地址表 | 输入、重建写、参考读、缩略帧、码流的地址；`0x02C8`、`0x02CC` 在开 ROI 时写两块配置块的地址，其余写 0 |
| `0x0300` | 1 | `cur_frm_ref` 1、`roi_en`、`bs_scp` 1、`pic_qp` = QP | 语法 H.264（`enc_stnd` 0）、当前帧作参考（不作参考的帧写 0）、开 ROI 时 `roi_en` 1、带起始码、固定 QP |
| `0x0310`、`0x0314` | 2 | 见 1.3 | 尺寸与填充 |
| `0x0318` | 1 | `src_cfmt` 6、`src_range` 1、`out_fmt` 1 | NV12 输入、有限范围、输出带色度 |
| `0x031C`～`0x0330` | 6 | 0 | 颜色转换的三组系数与偏移、输入处理、图片偏移；NV12 输入时都不参与运算 |
| `0x0334`、`0x0338` | 2 | 亮度与色度行距 | 见 1.3 |
| `0x0350` | 1 | 0 | `rc_en` 0：固定 QP，码率控制不开 |
| `0x0354` | 1 | QP 的上下限都是本帧的 QP | `rc_qp_max`、`rc_qp_min` |
| `0x0358` | 1 | 0 | 块的目标位数 |
| `0x0360`～`0x0368` | 3 | 0 | 片切分关闭：开关、字节数、按块 |
| `0x0370` | 1 | 粗搜索与细搜索的范围 | 见 4.1.1 |
| `0x0374` | 1 | 预测运动矢量的范围、矢量上限、候选数 | P 帧的预测范围 5 × 5，I 帧 0；矢量上限按 level 取 0、1、2；候选 2 个 |
| `0x0378` | 1 | 粗搜索缓存的划分 | 见 4.1.1 |
| `0x0380` | 1 | 0 | 全局运动矢量 |
| `0x0390` | 1 | 开 ROI 时 bit0 置 1，其余 0 | ROI 的三个使能：按 QP 调整、调整运动矢量、运动矢量 |
| `0x03A0` | 1 | 六个开关 | Baseline 且 level 不超过 3.0 时用矩形块；Baseline 的 CAVLC 限制码字长度；色度单独处理、上下文自适应、自适应变换与帧内自适应变换都开 |
| `0x03A4` | 1 | 亮度 9、色度 63 | 帧内代价的两个阈值，与 QP 无关 |
| `0x03B0` | 1 | NAL 头 | `nal_ref_idc` 3（不作参考的 P 帧与 I 帧为 0，IDR 一律 3），类型 IDR 为 5、P 为 1 |
| `0x03B4`、`0x03B8` | 2 | 由参数集的字段给出 | 见 3.3 |
| `0x03BC` | 1 | 片类型、PPS 号与帧号 | I 片 2、P 片 0；PPS 号取参数集的 `pic_parameter_set_id`；`frame_num`（IDR 为 0）；`cabac_init_idc`（bit12～13）三种 profile 都写 0 |
| `0x03C0` | 1 | 片头后半 | IDR 写 `idr_pic_id`，P 写 `0xFFFF`；`poc_lsb`（IDR 为 0） |
| `0x03C4` | 1 | 去块与两个偏移 | 两个偏移是四位补码，取值 -6～6 |
| `0x03C8`～`0x03DC` | 6 | 0 | 参考标记与长期参考：一个参考、按滑动窗口移除 |
| `0x03F0`、`0x03F4` | 2 | `crs_en` 1、片位置 0 | 片配置与片位置 |
| `0x3050`～`0x306C` | 8 | 0（普通值） | OSD 的八个地址不用 |

`0x03BC` 的 `cabac_init_idc` 写 0 的原因：片头只在 `entropy_coding_mode_flag` 为 1、片类型不是 I 与 SI 时才带这个字段 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.3]。Baseline（profile 66）是 CAVLC，片头没有这个字段，硬件写出的码流里也没有，取什么值都不影响码流；Main 与 High 是 CABAC，P 片带这个字段，0 在 7.4.3 允许的 0～2 之内，选用第一组上下文初值。厂商驱动在熵编码关闭时把这一项置 -1，两位字段读出来是 3 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_slice.c:68]，因此 Baseline 段这两位与厂商驱动不同（厂商 3、本库 0），码流相同。

#### 4.1.1 运动搜索

粗搜索的范围按 level、硬件行缓冲（176 × 112 像素）与图像尺寸三步收缩：垂直方向的上限 level 1.0 与 1b 取 12 块（4 像素块），其余档取 28 块；水平方向 44 块。之后搜索窗口不超出硬件的行缓冲，再按图像本身收缩：水平按宽方向宏块数的两倍（取奇数上界），垂直按高度按 64 对齐后的值。细搜索固定 7 × 5。

粗搜索缓存的划分取全局运动矢量为 0：行缓冲覆盖整行，宽度是按 64 对齐的宽除以 64；RAM 的高度从一行（一个 4 像素块高）起加，直到覆盖当前搜索窗口或到达 2464 项的容量上限。

同一组取值与厂商的 `setup_vepu580_me` 相同 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1790-1840]。

### 4.2 调优段（1258 条）

| 段 | 偏移 | 条数 | 内容与取值 |
|---|---|---|---|
| 码率与 λ | `0x1000`～`0x10E0` | 51 | 固定 QP：九个 QP 调整量与九个偏差阈值写 0；八个 ROI 区的 QP 上下限都取本帧的 QP（开 ROI 时取 `VENC_ROI` 的两个上下限）、QP 图的模式写 1；活动度模式 0、阈值 25；AQ 的十六档阈值（两片相同）与十六档步长（I 片与 P 片各一张表）；模式判决的 SAD 阈值与活动度阈值各 4、9、15（`0x1070`、`0x1074`，调优补丁）；色度 KLUT 的偏移（I 片 0、P 片 3）与权重（I 片从第 0 项、P 片从第 4 项起各 24 个字） |
| 参数 | `0x1700`～`0x19CC` | 131 | 帧内代价的阈值与权重；量化偏置（I 片 683、P 片 583）；自适应变换的三个阈值（I 片 1、4、36，P 片 4、16、81）与三档权重（I 片 16、16、16 / 22、21、20 / 20、18、16，P 片 22、19、16 / 22、19、18 / 22、19、16）；运动搜索的 SQI 阈值与权重，粗搜索的 multi 权重 4、7、20、20，细搜索 4、16、64；帧内预测的逐 QP 权重都写 0；λ 表五十二个字，第 q 个是 λ 表的第 q + 6 项 |
| RDO | `0x2000`～`0x21E4` | 122 | 只写厂商设了值的偏移，其余写 0；帧内的十二个自适应变换权重 22、21、20 / 21、20、19 / 20、19、18 / 16、16、16，跳过的十三个都是 16 |
| 缩放 | `0x2200`～`0x2C98` | 679 | 前 576 个字整段取导入的缩放与量化表，其后 103 个偏移写 0 |
| OSD | `0x3000`～`0x304C`、`0x3080`～`0x347C` | 275 | 不叠加：反色的使能与阈值、八个区域的开关与位置、256 色调色板都写 0 |
| 合计 | | 1258 | |

I 片与 P 片不同的项有六组：色度 KLUT 的偏移（0 与 3）、KLUT 的权重表（第 0 项与第 4 项起）、AQ 的步长表、量化偏置、自适应变换的三个阈值、三档自适应变换权重。标了“调优补丁”的取值见第 6 节。

## 5. 入口与结果

### 5.1 入口

`venc_h264_build(const VENC_H264_ENCODE *In, VENC_H264_OUT *Out, VENC_H264_BUILD_ERROR *Err)` 每帧调用一次。

入参（`VENC_H264_ENCODE`）：

| 字段 | 内容 |
|---|---|
| `Width`、`Height`、`Profile` | 配置；布局与参数集都由它算 |
| `FrameType` | `VENC_H264_FRAME_IDR` 或 `VENC_H264_FRAME_P` |
| `Qp`、`DeblockIdc`、`DeblockBeta`、`DeblockAlpha` | 本帧的 QP（0～51）与去块三项 |
| `Seq` | 调用方保存的序列状态，见 5.3 |
| `SrcLuma`、`SrcChroma`、`SrcStride` | NV12 输入的亮度起点、色度起点与亮度行距 |
| `Recn[2]`、`Thumb[2]` | 两份重建帧与两份缩略帧的起点 |
| `Stream`、`StreamCpu`、`StreamCap` | 码流缓冲的 GPU 地址、可写的 CPU 指针与容量 |
| `ResvStart`、`ResvSize` | 本进程的预留区，传给本地核对 |
| `Layout`、`Ps`、`Priv` | 库写出布局、参数集与写表的存储，都由调用方分配 |

出参（`VENC_H264_OUT`）：`HeaderLen`（IDR 帧写出的参数集字节数、P 帧 0）、`FrameBytes`（结果判定通过后才有意义）、`EntryCount`（写表条数，通过时为 1341）、`AddressCount`（带地址标志的条数，本帧为 13）、`MaxFrameNum` 与 `MaxPocLsb`（按本帧参数集的两个位宽计算的模，都是 65,536，供结果判定推进序列状态）、`Slice`（本帧的片头字段，供探针把码流解析回来比较）。

入口的顺序：入参检查 → 帧类型、QP、去块、序列状态（重建帧号、`HaveIdr`、`idr_pic_id`） → 布局 → 参数集 → P 帧的 `frame_num` 与 `pic_order_cnt_lsb` 按参数集的模判 → 码流容量与指针 → 控制段与基础段 → 调优段 → 排序与本地核对 → 核对全覆盖 → 写参数集。

- IDR 帧写进片头的 `frame_num` 与 `pic_order_cnt_lsb` 都是 0，入参的两项不看。
- P 帧要求 `Seq.HaveIdr` 为 1，否则按"序列里还没有 IDR"拒绝（字段 `seq.have_idr`）；`frame_num` 与 `pic_order_cnt_lsb` 要小于参数集的 `MaxFrameNum` 与 `MaxPicOrderCntLsb`。`frame_num` 回绕到 0 之后的 P 帧仍然可以编：规范按 `MaxFrameNum` 取模 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.4.3]。
- 参数集先写进本地缓冲，写表通过核对之后才拷进码流缓冲，被拒时码流缓冲不动。
- 写表通过时 1341 条正好覆盖 29 段的全部偏移。本地核对通过之后再核对全覆盖：有可写偏移没写时按 `TABLE` 拒绝，`Err.Field` 是 `table.missing`、`Err.Value` 是条目数、`Err.Inner` 是 `0xFFFFFFFF`（本地核对本身通过）、`Err.Detail` 是缺的第一个偏移。

### 5.2 结果

`venc_h264_finish(const VENC_H264_STATUS *Status, VENC_H264_OUT *Out, VENC_H264_SEQ *Seq, VENC_H264_FINISH_ERROR *Err)` 在作业完成之后调用。`VENC_H264_STATUS` 是内核读回的三个状态寄存器与本帧的容量：`Status`（`0x02C`）、`StreamBytes`（`0x4000`）、`WritePtr`（`0x402C`）、`StreamCap`。

判定次序：

| 次序 | 条件 | 结果 |
|---|---|---|
| 1 | `0x02C` 没有 bit0 | `INCOMPLETE`：没有完成过一帧 |
| 2 | `0x02C` 的 bit4～bit9 任一为 1 | `ERROR`：错误位在 `Err.Bits` 里 |
| 3 | `0x4000` 为 0 | `LENGTH_ZERO`：没有写出码流 |
| 4 | 参数集长度加 `0x4000` 超过容量 | `LENGTH_MAX`：`Err.Value` 是 `0x4000`、`Err.Limit` 是容量 |
| 5 | `0x402C` 的 bit0 为 1 | `OVERFLOW`：码流写指针溢出 |
| 6 | 以上都不成立 | 通过：`Out->FrameBytes` = 参数集长度 + `0x4000`，推进序列状态 |

- bit0 先于错误位：安全清除完成的 bit2 会与错误位一起出现，没有 bit0 就没有完成过一帧。
- `0x02C` 的位见[中断的设计](../../platform/interrupts/design.md)的"DPC 的解码与计数"一节：bit0 完成、bit1 链表节点完成、bit2 安全清除完成、bit3 片完成、bit4 码流溢出、bit5 总线写满、bit6 写总线错、bit7 读总线错、bit8 看门狗、bit9 链表错。错误位取 bit4～bit9。
- `0x402C` 的 bit0 是码流写指针溢出，`[30:3]` 是地址高位。

### 5.3 序列状态

`VENC_H264_SEQ` 由调用方在两帧之间保存，五项：`FrameNum`、`PocLsb`、`IdrPicId`、`RecnIndex`、`HaveIdr`。第一帧的取值全是 0；`HaveIdr` 为 0 时只能编 IDR。

结果判定通过时推进：

- `RecnIndex` 取反：下一帧写另一份重建帧。
- IDR 帧之后是第一帧 P：`FrameNum` 1、`PocLsb` 2、`IdrPicId` 在 0 与 1 之间换一个，`HaveIdr` 置 1。
- P 帧：`FrameNum` 加一、`PocLsb` 加二（帧的两个场的 POC 各差一），分别按出参的 `MaxFrameNum` 与 `MaxPocLsb` 取模。
- `Out` 的两个模为 0（不是入口通过后的出参）时按 `INPUT` 拒绝，字段 `out.max_frame_num` 或 `out.max_poc_lsb`。

不通过时序列状态不动，调用方可以用同一份状态重试同一帧。

### 5.4 入口的原因码

| 码 | 名字 | 条件 | `Err.Field` | `Err.Inner` |
|---|---|---|---|---|
| 0 | `OK` | 通过 | — | 0 |
| 1 | `INPUT` | 入参的指针为空 | `encode`、`out`、`layout`、`ps`、`priv` | 0 |
| 2 | `LAYOUT` | 布局拒绝 | 布局的字段名 | 布局的原因码 |
| 3 | `PS` | 参数集拒绝 | 参数集的字段名 | 参数集的原因码 |
| 4 | `TYPE` | 帧类型不是 IDR 或 P | `frame.type` | 0 |
| 5 | `QP` | QP 大于 51 | `qp` | 0 |
| 6 | `DEBLOCK` | 去块号大于 2 或偏移不在 -6～6 | `deblock.idc`、`deblock.beta`、`deblock.alpha` | 0 |
| 7 | `SEQ` | 序列状态越界；P 帧之前没有 IDR | `seq.recn`、`seq.have_idr`、`seq.frame_num`、`seq.poc_lsb`、`seq.idr_pic_id` | 0 |
| 8 | `STREAM_MIN` | 码流容量小于布局的最小值 | `stream.cap` | 0 |
| 9 | `STREAM_HDR` | IDR 帧没有可写的 CPU 指针 | `stream.cpu` | 0 |
| 10 | `FRAME` | 控制段与基础段的入参检查 | 该层的字段名 | 该层的原因码 |
| 11 | `TABLE` | 写表本地核对未通过，或有可写偏移没写 | 核对的字段名；没写时是 `table.missing` | `venc_wtab` 的原因码；没写时是 `0xFFFFFFFF` |
| 12 | `RC` | 码率出参的帧类型与本帧不同，或码率段的取值被拒 | `rc.frame_type`，或码率段的字段名 | 码率控制的原因码 |
| 13 | `EXT_PS` | 外部参数集的字段被拒（只有外部参数集入口产生） | 外部参数集的字段名 | 外部参数集的原因码 |

`Err.Detail` 是写表核对失败时的寄存器偏移（没写时是缺的第一个偏移），其余为 0；条目数与取值在 `Err.Value`。

### 5.5 结果判定的原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `INPUT` | 入参的指针为空 | `status`、`out`、`seq` |
| 2 | `INCOMPLETE` | `0x02C` 没有 bit0 | `status.reg`（`Err.Value` 是读数） |
| 3 | `ERROR` | `0x02C` 有错误位 | `status.reg`（`Err.Bits` 是错误位） |
| 4 | `LENGTH_ZERO` | `0x4000` 为 0 | `status.length` |
| 5 | `LENGTH_MAX` | 参数集长度加 `0x4000` 超过容量 | `status.length` |
| 6 | `OVERFLOW` | `0x402C` 的 bit0 为 1 | `status.writeptr` |

## 6. 厂商的调优补丁

MPP 每帧在五个 `setup_*` 函数之后无条件调用调优补丁 `vepu580_h264e_tune_reg_patch`，改写一部分已经写好的寄存器 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2147-2149]。本库的调优段取的是补丁之后的值。

补丁用两个标志选取值 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:111-130]：

- `ap_motion_flag`：场景模式不是 IPC 时为 1。MPP 的缺省场景模式是 `MPP_ENC_SCENE_MODE_DEFAULT`，不是 IPC，因此为 1 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_api_v2.c:108][参考: ext-src/rockchip-mpp/inc/rk_venc_cmd.h:1261-1262]。
- `curr_scene_motion_flag`：按前几帧的运动与纹理统计判出的“当前帧运动大”。初值为 0，静止内容保持 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:85-102]。
- 场景标志 `scene_motion_flag` = `ap_motion_flag` × 2 + `curr_scene_motion_flag`，四张权重表按它取一行。

本库取缺省场景、静止内容时的输出：场景标志 2，当前帧运动标志 0。本库没有跨帧的统计，不按内容切换。补丁在这组条件下写的值 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:46-81][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:131-217]：

| 补丁改的内容 | 取值 | 片类型 |
|---|---|---|
| 色度 KLUT 权重 | 当前帧运动标志为 0、不是 SMTRC 码率控制时取第 4 项起，与 `setup_vepu580_rdo_pred` 的 P 片取值相同 | 只改 P 片 |
| 模式判决的 SAD 阈值与活动度阈值（`0x1070`、`0x1074`） | 各 4、9、15 | 两片 |
| 帧内的十二个自适应变换权重（`0x20E4`～`0x20F0`） | 22、21、20、21、20、19、20、19、18、16、16、16（覆盖 `setup_vepu580_rdo_bias_cfg` 按模式偏置写的值） | 两片 |
| 跳过的十三个自适应变换权重（`0x2134`～`0x2140`） | 都是 16 | 两片 |
| 三档自适应变换权重（`0x1750`～`0x1758`） | 22、19、16 / 22、19、18 / 22、19、16 | 只改 P 片 |
| 粗搜索的 multi 权重（`0x1768`、`0x176C`） | 4、7、20、20 | 两片 |
| 细搜索的 multi 权重（`0x1774`） | 4、16、64 | 两片 |
| 帧内与跳过的 CIME 代价阈值 | 28、44、72 与 10、8、15、25，与 `setup_vepu580_rdo_cfg` 相同 | 两片 |

- 当前帧运动标志为 1 时补丁另改十二个标量（帧内代价阈值、量化偏置 P 341、两个方差阈值、KLUT 偏移、两个自适应变换开关、ATR 阈值 QP 51、运动搜索的三个阈值与移动 λ 8）；本库取标志 0，这些都保持 `setup_*` 的值。
- 量化偏置的配置开关 `qbias_en` 打开时补丁的最后一段改写量化偏置 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:219-222]。本库按它关闭取值：MPP 的 VEPU580 一路没有给它赋初值，VEPU510、VEPU511 两路把它初始化为 0 [推断]。
- 厂商在内容运动大时会换到标志 3 的一行；本库固定取标志 2，同一段内容在厂商驱动上可能得到不同的调优段。`0x300` 与基础段的语法字段、片头与参数集与此无关，码流的合规不受影响，只有压缩质量可能不同。

### 6.1 MaxVmvR 逐档

规范 Table A-1 的垂直运动矢量分量上限（亮度帧采样，范围 `−MaxVmvR`～`MaxVmvR − 0.25`）[参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf Table A-1]：

| level | MaxVmvR | 本库的档位（30 帧/秒，宽高各 64～4096 与 64～2304） |
|---|---|---|
| 1.0 | 64 | 一帧不超过 49 个宏块：64×64（16 个）、66×66（25 个） |
| 1b | 64 | 本库不选 |
| 1.1、1.2、1.3、2.0 | 128 | 176×144（99 个）、352×288（396 个） |
| 2.1、2.2、3.0 | 256 | |
| 3.1、3.2、4.0、4.1、4.2、5.0、5.1、5.2 | 512 | 1280×720（3600 个）、1920×1080（8160 个）、4096×2304（36864 个，选到 5.2） |
| 6.0、6.1、6.2 | 8192 | 本库的尺寸上限用不到 |

粗搜索的垂直块数不与 `MaxVmvR` 一一对应：硬件按 4 像素块给范围，厂商只把 level 1.0 与 1b 的 28 块收到 12 块，其余档一律 28 块（112 像素），再由行缓冲与图像高度收缩。1.1 档的 `MaxVmvR` 是 128 像素，厂商给的 112 像素仍在范围之内。

## 7. 外部参数集入口

编码组件的调用方把参数集写在码流缓冲的开头时用这组入口：库只写片的 NAL，不写参数集字节，也不推进序列状态。D3D12 视频编码规定宿主按 API 的载荷写出整条码流，包括 SPS、PPS 等 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50]。

调用次序：`venc_h264_ext_ps`（配置一次）→ `venc_h264_build_ext`（每帧一次，作业之前）→ `venc_h264_finish_ext`（每帧一次，作业完成之后）。`venc_h264_rc_result` 的结果换算照用，入参是 `venc_h264_finish_ext` 通过后的出参。

### 7.1 参数集的字段

`venc_h264_ext_ps(const VENC_H264_EXT_PS *Ext, uint32_t Width, uint32_t Height, VENC_H264_PS *Ps, VENC_H264_EXT_ERROR *Err)` 核对调用方的字段并填出一份 `VENC_H264_PS`。

| 字段 | 范围 | 写到哪里 |
|---|---|---|
| `Profile` | 66、77、100 | SPS 的 `profile_idc` |
| `PocType` | 0 或 2 | SPS 的 `pic_order_cnt_type`；不进寄存器（`0x3B4` 没有这个字段） |
| `Log2MaxFrameNumMinus4` | 0～12 | SPS 与 `0x3B4` |
| `Log2MaxPocLsbMinus4` | 0～12 | SPS 与 `0x3B4` |
| `EntropyCabac` | 0 或 1；profile 66 只能是 0 | PPS 与 `0x3B8` |
| `Transform8x8` | 0 或 1；只有 profile 100 收 1 | PPS 与 `0x3B8` |
| `ConstrainedIntra` | 0 或 1 | PPS 与 `0x3B8` |
| `Direct8x8` | 0 或 1 | SPS 与 `0x3B4` |
| `NumRefIdxL0`、`NumRefIdxL1` | 只收 1 | PPS 与 `0x3B8` |
| `PicInitQp` | 0～51 | PPS 的 `pic_init_qp_minus26` 与 `0x3B8` |
| `ChromaQpOffset`、`SecondChromaQpOffset` | -12～12 | PPS 的两个色度 QP 偏移与 `0x3B8` |
| `WeightedPred` | 只收 0 | PPS 与 `0x3B8` |
| `DeblockPresent` | 0 或 1 | PPS 与 `0x3B8` |
| `PpsId` | 0～255 | PPS 的 `pic_parameter_set_id` 与 `0x3BC` 的 PPS 号 |

填出的 `Ps` 里 `SpsLen` 与 `PpsLen` 是 0（本入口不写参数集字节）；宽高、宏块数与裁剪四项照 3.1 的算法从 `Width`、`Height` 算；`LevelIdc` 取 `venc_h264_level_for_mbs` 的结果，只供打印与运动搜索的矢量上限用，不写进寄存器；其余字段与表里的取值相同。

判定的次序就是 7.2 的表的次序。被拒时 `Ps` 全为 0。

### 7.2 参数集的原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1～7 | `WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`PROFILE` | 配置检查，与布局、自写参数集同一套码 | `width`、`height`、`profile` |
| 8 | `POC_TYPE` | `PocType` 不是 0 或 2 | `poc_type` |
| 9 | `LOG2` | 两个长度位任一大于 12 | `log2_max_frame_num_minus4`、`log2_max_poc_lsb_minus4` |
| 10 | `ENTROPY` | profile 66 而 `EntropyCabac` 为 1 | `entropy_coding_mode_flag` |
| 11 | `TRANSFORM` | `Transform8x8` 为 1 而 profile 不是 100 | `transform_8x8_mode_flag` |
| 12 | `REF_IDX` | `NumRefIdxL0` 或 `NumRefIdxL1` 不是 1 | `num_ref_idx_l0`、`num_ref_idx_l1` |
| 13 | `QP` | `PicInitQp` 大于 51，或两个色度偏移不在 -12～12 | `pic_init_qp`、`chroma_qp_index_offset`、`second_chroma_qp_index_offset` |
| 14 | `WEIGHTED` | `WeightedPred` 不是 0 | `weighted_pred_flag` |
| 15 | `PPS_ID` | `PpsId` 大于 255 | `pic_parameter_set_id` |
| 16 | `FLAG` | `EntropyCabac`、`ConstrainedIntra`、`Direct8x8`、`DeblockPresent` 任一大于 1 | 字段名 |

`Err.Value` 是该字段的取值。原因码的短名由 `venc_h264_ext_reason_name` 给出，1～7 与配置检查共用。

### 7.3 每帧的入口

`venc_h264_build_ext(const VENC_H264_ENCODE_EXT *In, VENC_H264_OUT *Out, VENC_H264_BUILD_ERROR *Err)` 每帧调用一次，写出的写表与自写参数集时同一份（1341 条、13 条带地址、全覆盖）。

| 字段 | 内容 |
|---|---|
| `Width`、`Height`、`SrcStride` | 配置；布局与宏块数由它算 |
| `Ps`、`PsOut` | 调用方给的参数集字段、库填出的参数集，都由调用方分配 |
| `FrameType`、`NonRef` | `VENC_H264_FRAME_IDR`、`VENC_H264_FRAME_P` 或 `VENC_H264_FRAME_I`；`NonRef` 为 1 表示本帧不作参考（P 帧与 I 帧可以；IDR 帧不看这一位，一律按作参考写片头） |
| `Qp`、`DeblockIdc`、`DeblockBeta`、`DeblockAlpha` | 本帧的 QP 与去块三项 |
| `FrameNum` | 片头要写的 `frame_num`，调用方已按 `MaxFrameNum` 回绕；按 7.4.3，非参考帧的 `frame_num` 等于前一个参考帧的 `frame_num`，只有参考帧才加一 |
| `Poc` | 完整的 POC，库取低位写片头 |
| `IdrPicId` | `idr_pic_id`，只有 IDR 帧写进片头 |
| `RecnWrite`、`ThumbWrite` | 本帧写的重建帧与缩略帧 |
| `RecnRef`、`ThumbRef` | 参考读的重建帧与缩略帧（IDR 帧不看） |
| `Stream`、`StreamCap` | 码流缓冲的起点加本帧的起始偏移、容量 |
| `ResvStart`、`ResvSize` | 本进程的预留区，传给本地核对 |
| `Layout`、`Priv` | 布局与写表的存储，由调用方分配 |
| `Rc` | 码率控制的决定，可省；与 `venc_h264_build` 相同 |

出参：`HeaderLen` 恒为 0；`FrameBytes` 在结果判定通过后才有意义；`EntryCount`、`AddressCount`、`MaxFrameNum`、`MaxPocLsb` 与 `Slice` 与自写参数集时同一个意思。

入口的顺序：入参的指针（`encode`、`out`、`layout`、`ps`、`ps_out`、`priv`）→ 布局 → 外部参数集（`EXT_PS`，内层码是 7.2 的码）→ 帧类型与 `NonRef` → QP 与码率出参 → 去块三项 → 帧号与 POC → 码率段的取值 → 两层写表、排序与本地核对、全覆盖判定。原因码与 5.4 同一套。

- `FrameNum` 要小于 `1 << (Log2MaxFrameNumMinus4 + 4)`，否则 `SEQ`、字段 `frame_num`；IDR 帧的 `frame_num` 必须是 0（7.4.3）。调用方给已回绕的值，库不猜回绕的结果。
- `Poc` 取低位写片头（`Poc & (MaxPocLsb − 1)`），大于 `MaxPocLsb` 的值按回绕收下，不拒绝。
- `IdrPicId` 大于 65,535 时 `SEQ`、字段 `idr_pic_id`。
- 码流容量只要求非 0 且上界不越过 4 GiB，不按布局的 `StreamMin` 判：缓冲大小由宿主定，容量不够由硬件的溢出位报出。
- 不作参考的帧：`0x3B0` 的 `nal_ref_idc` 与 `0x300` 的当前帧作参考位都写 0；出参的 `Slice.NalRefIdc` 是 0。IDR 帧不看 `NonRef`：7.4.1 要求 IDR 的 `nal_ref_idc` 不为 0，所以给它 `NonRef` 为 1 也写 3 与 1。

### 7.4 每帧的结果

`venc_h264_finish_ext(const VENC_H264_STATUS *Status, VENC_H264_OUT *Out, VENC_H264_FINISH_ERROR *Err)` 的判定次序与原因码与 5.2、5.5 相同（没有 `seq` 一项）；通过时 `Out->FrameBytes` 是 `0x4000` 的读数，因为本入口的 `HeaderLen` 是 0。库不接收也不推进序列状态，帧号、POC 与重建帧由调用方逐帧给。

### 7.5 给调用方的两件事

- 参数集由宿主按 D3D12 规范第 6.0.0 节的期望值写出（`pic_order_cnt_type` 只收 0 与 2、`pic_init_qp_minus26` 0、两个色度 QP 偏移 0、`weighted_pred_flag` 0、`deblocking_filter_control_present_flag` 1、`constrained_intra_pred_flag` 按配置标志）。本库只把同一份字段写进寄存器，字节由宿主写。
- 本帧的 `Stream` 是缓冲地址加本帧的起始偏移（参数集之后）；`StreamCap` 是到缓冲末尾的字节数。库不写参数集，也就不检查参数集长度。

## 8. 片头改写（POC 类型 2）

宿主的 SPS 写 `pic_order_cnt_type` 2 时，片的 NAL 里没有 `pic_order_cnt_lsb`，硬件却按 POC 类型 0 写了它。作业完成之后用这一节改写：读回硬件写出的片 NAL，另写一份 POC 类型 2 的片 NAL。

`venc_h264_slice_poc2(const VENC_H264_PS *Ps, const uint8_t *Src, uint32_t SrcLen, uint8_t *Dst, uint32_t DstCap, uint32_t *DstLen, VENC_H264_POC2_ERROR *Err)`。

| 入参 | 内容 |
|---|---|
| `Ps` | 参数集。用到 `PocType`（必须是 2）、`Log2MaxFrameNumMinus4`、`Log2MaxPocLsbMinus4`、`EntropyMode`、`DeblockPresent` 五个字段，其余不看 |
| `Src`、`SrcLen` | 硬件写出的一个片 NAL：四字节起始码 `00 00 00 01`、NAL 头、按 POC 类型 0 写的片头与片数据 |
| `Dst`、`DstCap` | 改写后的 NAL 写到哪、容量多少。`Dst` 与 `Src` 不能是同一块：改写后的 NAL 可能比原来长 |
| `DstLen` | 出参，改写后的字节数；被拒时写 0 |

写出的 NAL 是四字节起始码、与 `Src` 相同的 NAL 头、不含 `pic_order_cnt_lsb` 的片头与移动之后的片数据。片头的其余字段（`frame_num`、`idr_pic_id`、`ref_pic_list_modification_flag_l0`、参考标记、片类型与帧号、CABAC 的起始上下文、QP 差、去块三项）按读到的值原样写回；`DstLen` 与 `SrcLen` 可以不同。一个片 NAL 只有一个起始码，一帧一片。

### 8.1 调用约定

- 调用时机：`Ps->PocType` 为 2 时，作业完成且 `venc_h264_finish_ext` 通过之后调用一次；`Src` 是 `venc_h264_finish_ext` 给出的本帧长度内的码流，`Dst` 另给一块缓冲。改写后的 `DstLen` 替换本帧的字节数，写进元数据。POC 类型 0 时不必调用，硬件的片头就是对的。
- 缓冲：`DstCap` 不小于 `SrcLen` 加"位移之后可能补的防竞争字节"。最坏的情况是每两个零字节之后一个 `0x03`，按 `SrcLen` 的两倍留出余量一定够；容量不足时按 `BUFFER` 拒绝并在 `Err.Value` 给出所需的字节数，调用方据此放大缓冲再调一次。
- 码流缓冲是 `READBACK` 堆时可直接映射读写；`DEFAULT` 堆时的拷贝路径由调用方安排。库不读写缓冲之外的内存。

### 8.2 片头改写的拒绝

判定的次序就是下表的次序。

| 码 | 名字 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 0 | `OK` | 通过 | — | — |
| 1 | `INPUT` | 指针为空，或 `Src` 与 `Dst` 两段重叠 | `ps`、`src`、`dst`、`dst_len`（重叠时是 `src`） | 指针为空时为 0；两段重叠时为重叠的字节数 |
| 2 | `POC_TYPE` | `Ps->PocType` 不是 2 | `ps.poc_type` | 该字段的取值 |
| 3 | `START_CODE` | 开头不是 `00 00 00 01`，或之后还有起始码 | `start_code` | 出错的位置（开头的起始码不对时为 0） |
| 4 | `NAL` | `forbidden_zero_bit` 为 1、`nal_unit_type` 不是 1 或 5、类型 5 而 `nal_ref_idc` 为 0 | `forbidden_zero_bit`、`nal_unit_type`、`nal_ref_idc` | NAL 头字节或该字段的取值 |
| 5 | `TRUNCATED` | 片头没读完就到了末尾，或末字节没有 `rbsp_stop_one_bit` | 正在读的字段名、`rbsp_stop_one_bit`、`nal_unit_type` | 已读的位数（片头读到末尾时）；连 NAL 头字节都没有时为 `SrcLen` |
| 6 | `FIELD` | `first_mb_in_slice` 不为 0、片类型不是 I 或 P、P 片的 `num_ref_idx_active_override_flag` 或 `ref_pic_list_modification_flag_l0` 为 1、非 IDR 帧的 `adaptive_ref_pic_marking_mode_flag` 为 1、`cabac_init_idc` 大于 2、`disable_deblocking_filter_idc` 大于 2 | 字段名 | 该字段的取值 |
| 7 | `BUFFER` | `DstCap` 小于写出所需的字节数 | `dst_cap` | 所需的字节数 |

`NAL` 与 `TRUNCATED` 的先后按上表：NAL 头字节只要在（`SrcLen` 5，即四字节起始码加一个头字节）就先按第 4 行判 `forbidden_zero_bit`、`nal_unit_type` 与类型 5 的 `nal_ref_idc`，`Err.Value` 取头字节或该字段的取值；`SrcLen` 只有 4（连头字节都没有）时才按第 5 行报 `TRUNCATED`，`Err.Field` 是 `nal_unit_type`、`Err.Value` 是 `SrcLen`。片头读到末尾时 `Err.Value` 是已经读出的 RBSP 位数（不含跳过的防竞争字节），例如 `idr-cabac` 截到前 7 字节时报 16 位。

原因码的短名由 `venc_h264_poc2_reason_name` 给出。片头之外的不合规（例如多片、长期参考、多参考）都在 `FIELD` 与 `START_CODE` 里拒绝：本库不编这些配置，改写时不猜它们的语义。

## 9. D3D12 编码枚举的换算

D3D12 视频编码的前端（`d12v-ddi` 的能力回答与 `d12v-enc` 的建编码器）收到的配置与图像控制是 D3D12 的枚举；本库的入参是普通结构。`venc_d3d12.h` 把这些枚举的取值另定成 `VENC_D3D12_*` 常量，`venc_d3d12.c` 提供换算与支持与否的判定。

常量不引用 WDK 头：本库在普通 x64 单测档、ARM64 档与编码探针里都要编，那些档的 INCLUDE 里没有 `d3d12umddi.h`。D3D12 前端必须对每个 `VENC_D3D12_*` 常量写一条编译期断言，与 WDK 头里的枚举相等；漏写断言时，枚举取值的变化不会被本库的常量发现。

### 9.1 换算表

| 组（D3D12 的枚举） | 收 | 换成 | 拒绝 |
|---|---|---|---|
| H.264 profile（`D3D12DDI_VIDEO_ENCODER_PROFILE_H264_0080`） | `MAIN` 0、`HIGH` 1 | `profile_idc` 77、100 | `HIGH_10` 2 |
| H.264 level（`D3D12DDI_VIDEO_ENCODER_LEVELS_H264_0080`，0～19） | 0～16 | `level_idc` 10、11（1b）、11、12、13、20、21、22、30、31、32、40、41、42、50、51、52 | 17～19（6、6.1、6.2：超过库的尺寸上限 5.2） |
| HEVC profile / tier（`..._PROFILE_HEVC_0080`、`..._TIER_HEVC_0080`） | `MAIN` 0 / `MAIN` 0 | `general_profile_idc` 1 / `general_tier_flag` 0 | `MAIN10` 1；`HIGH` 1 |
| HEVC level（`D3D12DDI_VIDEO_ENCODER_LEVELS_HEVC_0080`，0～12） | 0～10 | `general_level_idc` = 30 × 级数（30、60、63、90、93、120、123、150、153、156、180） | 11、12（6.1、6.2） |
| 帧类型（`..._FRAME_TYPE_H264_0080`、`..._FRAME_TYPE_HEVC_0080`，两者同值） | `I_FRAME` 0、`P_FRAME` 1、`IDR_FRAME` 3 | 库的 I、P、IDR | `B_FRAME` 2 |
| HEVC CU（`..._CODEC_CONFIGURATION_HEVC_0080_CUSIZE`） | 最小 `8x8` 0、最大 `64x64` 3 | `Log2MinCbMinus3` 0、`Log2DiffMaxMinCb` 3 | 其余组合 |
| HEVC TU（`..._HEVC_TUSIZE_0082_0`） | 最小 `4x4` 0、最大 `32x32` 3 | `Log2MinTbMinus2` 0、`Log2DiffMaxMinTb` 3 | 其余组合 |
| H.264 去块（`..._H264_SLICES_DEBLOCKING_MODES_0082_0`） | 0、1、2 | `disable_deblocking_filter_idc` 0、1、2，两个偏移 0 | 3～6 |
| H.264 直接预测（`..._H264_DIRECT_MODES_0080`） | 0、1、2 | 不进入寄存器（没有 B 片） | 无 |
| 码率模式（`D3D12DDI_VIDEO_ENCODER_RATE_CONTROL_MODE_0080`） | `CQP` 1、`CBR` 2、`VBR` 3 | `VENC_RC_MODE_CQP` 3、`VENC_RC_MODE_CBR` 0、`VENC_RC_MODE_PEAK_VBR` 1 | `ABSOLUTE_QP_MAP` 0、`QVBR` 4 |
| 子区域方式（`..._FRAME_SUBREGION_LAYOUT_MODE_0080`） | `FULL_FRAME` 0 | 一帧一片 | 1～4 |
| H.264 配置标志（`..._H264_FLAG`） | `USE_CONSTRAINED_INTRAPREDICTION` 0x1、`USE_ADAPTIVE_8x8_TRANSFORM` 0x2（只在 HIGH）、`ENABLE_CABAC_ENCODING` 0x4 | `ConstrainedIntra`、`Transform8x8`、`EntropyCabac` | `ALLOW_REQUEST_INTRA_CONSTRAINED_SLICES` 0x8 与未定义位 |
| HEVC 配置标志（`..._HEVC_FLAG_0082_0`） | `DISABLE_LOOP_FILTER_ACROSS_SLICES` 0x1、`ENABLE_SAO_FILTER` 0x4、`USE_ASYMETRIC_MOTION_PARTITION` 0x10 | `LoopFilterAcrossSlices = !0x1`、`SaoEnabled`、`AmpEnabled` | 0x2、0x8、0x20、0x40 与未定义位 |

枚举的取值与起始行取自 WDK 的 `d3d12umddi.h`：H.264 profile 15511、HEVC profile 15518、HEVC tier 15548、H.264 level 15524、HEVC level 15554、帧类型 15752 与 15788、CU 15647、TU 16552、去块 16584、码率 15436、H.264 标志 15672、HEVC 标志 16663、直接预测 15682、子区域 15607 [SDK: d3d12umddi.h:15511]。

### 9.2 参数集与每帧的换算

| 函数 | 入参 | 出参 |
|---|---|---|
| `venc_d3d12_h264_ps` | `VENC_D3D12_H264_CONFIG`：profile、level、三个配置枚举、GOP 的五个字段与图像控制的 `pic_parameter_set_id` | `VENC_H264_EXT_PS` 的全部十六个字段；`Ext` 可为 NULL，只判支持与否 |
| `venc_d3d12_h264_frame` | `VENC_D3D12_H264_PIC`：帧类型、编解码数据标志、作参考位、`idr_pic_id`、POC、解码顺序号、时间层、两个列表的个数、参考描述符的个数、参考标记与列表修改的个数、QP 图的个数、GOP 的帧号位宽 | `VENC_D3D12_H264_FRAME`：库的帧类型、`NonRef`、`FrameNum`、`Poc`、`IdrPicId`、参考的下标 |
| `venc_d3d12_hevc_ps` | `VENC_D3D12_HEVC_CONFIG`：profile、level、tier、配置标志、CU/TU 的四个尺寸、两个变换层次深度、子区域方式、GOP 的字段与图像的宽高 | `VENC_H265_EXT_PS` 的全部字段；`CodedWidth`、`CodedHeight` 按 8 对齐 |
| `venc_d3d12_hevc_frame` | `VENC_D3D12_HEVC_PIC`：与 H.264 一侧同构，参考帧的 POC 来自参考描述符 | `VENC_D3D12_HEVC_FRAME`：库的帧类型、`NonRef`、`Poc`、`RefPoc`、参考的下标 |

参数集的固定值照 D3D12 规范第 6.0.0、6.0.1 节：H.264 的 `PicInitQp` 26、两个色度偏移 0、`WeightedPred` 0、`DeblockPresent` 1、`Direct8x8` 1、两个 `NumRefIdx` 1；HEVC 的片级色度 QP 偏移存在 1、参考表修改存在 0、强帧内平滑 0、长期参考 0、变换跳过 0、受限帧内预测 0；`AmpEnabled` 按配置标志 `USE_ASYMETRIC_MOTION_PARTITION` 填 0 或 1，只写进参数集字段，不改硬件的分割方式（VEPU580 的帧间 CU 只用 `PART_2Nx2N`，依据见 `venc_h265.h` 中 `VENC_H265_EXT_PS` 的说明）。H.264 的去块方式与片头的 `disable_deblocking_filter_idc` 同值（0、1、2），`DeblockPresent` 仍写 1，D3D12 的编码前端把配置里的去块方式原样填进 `VENC_H264_ENCODE_EXT.DeblockIdc`。HEVC 的 `PpsId` 写 0：GOP 结构里没有 PPS 编号，后端的参数集编号从 0 起。

每帧的换算：

- `FrameNum = FrameDecodingOrderNumber mod MaxFrameNum`，`MaxFrameNum = 1 << (Log2MaxFrameNumMinus4 + 4)`；`Poc` 取 `PictureOrderCountNumber` 的原值，由每帧入口再取低位。`FrameDecodingOrderNumber` 300、位宽 4 时 `FrameNum` 是 44。
- `NonRef` 为图像控制标志 `USED_AS_REFERENCE_PICTURE`（0x1）取反：作参考的帧写 0，不作的写 1。
- 参考：一帧最多引用一张参考图。P 帧的 `List0ReferenceFramesCount` 是 1，IDR 帧与 I 帧是 0；`List1ReferenceFramesCount` 两种帧都是 0。参考的下标取 `pList0ReferenceFrames[0]`，是描述符表的下标，必须小于 `ReferenceFramesReconPictureDescriptorsCount`。描述符表是主机管理的 DPB，条目数没有上限：规范的限制是 L0 与 L1 引用的唯一参考图数 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3446]。上游 mesa 的 Media Foundation 编码前端在 P 帧的表里放上一帧与本帧两条，L0 只有一项。IDR 帧与 I 帧的描述符个数任意，换算结果不使用它。
- HEVC 的 `RefPoc` 取 L0 的下标所指的那一条描述符的 `PictureOrderCountNumber`，由调用方取出后传入。

### 9.3 level 与码率模式

| 函数 | 换算 |
|---|---|
| `venc_d3d12_h264_level_idc` | 枚举 0～16 → `level_idc` 的对照表（9.1）；1b（枚举 1）换 11，`constraint_set3_flag` 由宿主写进 SPS；17～19 按 `LEVEL` 拒绝 |
| `venc_d3d12_hevc_level_idc` | 枚举 0～10 → `general_level_idc` = 30 × 级数；11、12 按 `LEVEL` 拒绝 |
| `venc_d3d12_h264_level_for_size` | 宽高按 16 对齐算宏块数，调 `venc_h264_level_for_mbs`，再把 `level_idc` 反查成枚举；反查跳过 1b 档 |
| `venc_d3d12_hevc_level_for_size` | 调 `venc_h265_level_for_size`，再把 `general_level_idc` 反查成枚举 |
| `venc_d3d12_rc_mode` | `CQP` → 3、`CBR` → 0、`VBR` → 1；`ABSOLUTE_QP_MAP` 与 `QVBR` 按 `RC_MODE` 拒绝 |

按尺寸取的结果：H.264 1920×1080 → 枚举 11（4 档），4096×2304 → 枚举 16（5.2 档）；HEVC 1920×1080 → 枚举 5（4 档），4096×2304 → 枚举 10（6 档）。尺寸要求的档位超出支持范围时按 `LEVEL` 拒绝，`Err.Value` 是得到的 `level_idc`。

### 9.4 拒绝

每个换算函数的出参 `VENC_D3D12_ERROR` 是 `{ Code, Field, Value }`：`Code` 与返回值相同，`Field` 是 D3D12 结构的字段名，`Value` 是该字段的取值或读到的计数。判定次序由各函数的注释给出（`venc_d3d12.h` 每个声明上方）；下表按原因码列出条件，两个参数集换算里子区域方式先于 GOP 判（同时违反时返回 `SUBREGION`），两个每帧换算里时间层先于参考判（同时违反时返回 `TEMPORAL`）。

| 码 | 名字 | 条件 |
|---|---|---|
| 0 | `OK` | 通过 |
| 1 | `INPUT` | 入参或出参的指针为空；`Field` 是 `cfg`、`pic`、`out`、`level`、`level_idc`、`rc_mode`、`width`、`height` |
| 2 | `PROFILE` | profile 不是本库支持的一档，字段 `profile` |
| 3 | `LEVEL` | level 超出支持范围，或按尺寸得到的档位超出范围，字段 `level` |
| 4 | `TIER` | tier 不是 `MAIN`，字段 `tier` |
| 5 | `FLAG` | 配置标志含不支持的位，或 8×8 变换不在 HIGH，字段 `ConfigurationFlags` |
| 6 | `DIRECT` | 直接预测方式大于 2，字段 `DirectModeConfig` |
| 7 | `DEBLOCK` | 去块方式大于 2，字段 `DisableDeblockingFilterConfig` |
| 8 | `GOP` | `PPicturePeriod` 大于 1（含 B 帧，字段 `PPicturePeriod`）；`PPicturePeriod` 为 0（全帧内）而 `GOPLength` 不是 1（字段 `GOPLength`）；`pic_order_cnt_type` 不是 0 或 2；两个长度位大于 12。字段是对应的字段名 |
| 9 | `SUBREGION` | 子区域方式不是 `FULL_FRAME`，字段 `FrameSubregionLayoutMode` |
| 10 | `CU` | 最小 CU 不是 8×8 或最大 CU 不是 64×64，字段 `MinLumaCodingUnitSize`、`MaxLumaCodingUnitSize` |
| 11 | `TU` | 最小 TU 不是 4×4 或最大 TU 不是 32×32，字段 `MinLumaTransformUnitSize`、`MaxLumaTransformUnitSize` |
| 12 | `TR_DEPTH` | 两个变换层次深度之一不是 0，先判 `max_transform_hierarchy_depth_inter`，再判 `max_transform_hierarchy_depth_intra` |
| 13 | `FRAME_TYPE` | 帧类型不是 I、P 或 IDR（B 帧与枚举之外的值），字段 `FrameType` |
| 14 | `PIC_FLAG` | 编解码数据标志含不支持的位，字段 `Flags` |
| 15 | `REF` | `List1ReferenceFramesCount` 不为 0、P 帧的 `List0ReferenceFramesCount` 不是 1、IDR 帧与 I 帧的 `List0ReferenceFramesCount` 不是 0、P 帧的描述符表为空、P 帧的 L0 下标不小于描述符个数；字段是对应的计数或下标 |
| 16 | `MARKING` | 参考标记存在、参考标记的操作个数不为 0、两个列表的修改个数不为 0；字段是对应的字段名 |
| 17 | `QP_MAP` | 图像控制带 QP 图，字段 `QPMapValuesCount` |
| 18 | `TEMPORAL` | 时间层不为 0，字段 `TemporalLayerIndex` |
| 19 | `RC_MODE` | 码率模式不是 `CQP`、`CBR`、`VBR`，字段 `RateControlMode` |

原因码的短名由 `venc_d3d12_reason_name` 给出。被拒时出参的结构全为 0。

### 9.5 支持与否的判定只有一份

D3D12 的能力回答与建编码器调同一组换算函数：能否支持某个 profile、level、tier、CU/TU 组合、配置标志或码率模式，由这些函数的返回值决定，前端不再另写一份判定。参数集的换算通过之后再交 `venc_h264_ext_ps` 或 `venc_h265_ext_ps`，两个入口的核对仍然有效（例如 PPS 编号的范围）。

## 10. ROI 配置块

ROI 配置是编码核按每 16×16 块读的 QP 调整表，分基础块与 QP 块两块；这两块就是地址表里的 `0x02C8`（基础块）与 `0x02CC`（QP 块）指向的缓冲（见 1.2）。`venc_roi_size(Codec, Width, Height, &Size, &Err)` 给出两块的大小，`venc_roi_build(Codec, Width, Height, Map, MapCount, Absolute, Base, BaseCap, Qp, QpCap, &Err)` 按图生成。图是每 16×16 块一个 `int8_t`，按行存，项数是宏块列数乘宏块行数；相对模式的取值 −51～51 是加在帧 QP 上的调整量，绝对模式的 0～51 是该块的最终 QP。

### 10.1 大小与下标

宏块列数是 `ceil(Width / 16)`、行数是 `ceil(Height / 16)`。行距 `stride_h = ALIGN(宏块列数, 4)`、行数 `stride_v = ALIGN(宏块行数, 4)`；基础块 `stride_h × stride_v × 8` 字节，QP 块 `stride_h × stride_v × 2` 字节，QP 块每行 `stride_h × 2` 字节。宏块 (x, y) 的下标是 `y × stride_h + x`；图以外的列（x 不小于宏块列数）与行（y 不小于宏块行数）两块都写 0 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:463-512]。

| 尺寸 | 宏块 | 行距 × 行数 | 基础块（字节） | QP 块（字节） |
|---|---|---|---|---|
| 64×64 | 4×4 | 4×4 | 128 | 32 |
| 352×288 | 22×18 | 24×20 | 3,840 | 960 |
| 1280×720 | 80×45 | 80×48 | 30,720 | 7,680 |
| 1920×1080 | 120×68 | 120×68 | 65,280 | 16,320 |
| 4096×2304 | 256×144 | 256×144 | 294,912 | 73,728 |

1920×1080 的宏块 (119, 67) 下标是 8159，基础块偏移 65,272，QP 块偏移 16,318。

### 10.2 位表

基础块每宏块 64 位，按宏块下标取；字段排布取自 MPP 的 `Vepu5xxRoiH264BsCfg` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu5xx_common.h:109-116]，本库只写 `qp_adj_en`：

| 位 | 字段 | 本库的取值 |
|---|---|---|
| 0～41 | `force_inter` | 0 |
| 42～50 | `mode_mask` | 0 |
| 51～60 | 保留 | 0 |
| 61 | `force_intra` | 0 |
| 62 | `qp_adj_en` | 相对模式取值非 0 时 1，绝对模式恒 1 |
| 63 | `amv_en` | 0 |

QP 块每宏块 16 位，按同一宏块下标取；字段排布取自 MPP 的 `Vepu580RoiQpCfg` [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:100-123]：

| 位 | 字段 | 取值 |
|---|---|---|
| 0～3 | 保留 | 0 |
| 4～7 | `qp_area_idx` | 0 |
| 8～14 | `qp_adj`，7 位补码 | 调整量或绝对 QP |
| 15 | `qp_adj_mode` | 0 相对、1 绝对 |

| 输入 | QP 项 | 基础项 |
|---|---|---|
| 相对 −10 | `0x7600` | `0x4000000000000000` |
| 相对 +5 | `0x0500` | `0x4000000000000000` |
| 相对 −51 | `0x4D00` | `0x4000000000000000` |
| 相对 +51 | `0x3300` | `0x4000000000000000` |
| 相对 0 | `0x0000` | 0 |
| 绝对 0 | `0x8000` | `0x4000000000000000` |
| 绝对 30 | `0x9E00` | `0x4000000000000000` |
| 绝对 51 | `0xB300` | `0x4000000000000000` |

- 位一律按移位写，不用 C 位域：MPP 的位域按 GCC 的低位先排，MSVC 对相邻的不同声明类型另起存储单元，两种编译器的布局可能不同。
- 相对模式的 0 表示不调整，`qp_adj_en` 为 0，两块都留 0；绝对模式的 0 是一个有效的块 QP，`qp_adj_en` 与 `qp_adj_mode` 都是 1。MPP 写 `!!qp_adj`，绝对 0 会被当作不调整，本库在绝对模式恒置调整位 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:490-494]。
- 生成前先按图逐项检查取值，第一个越界的项把下标与取值写进 `Err`（`Code` 为 `VENC_ROI_REJ_ADJUST`，`Field` 是 `map`，`Index` 是下标，`Value` 是取值），此时两块不改动。其余原因码是 `VENC_ROI_REJ_POINTER`、`CODEC`、`WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`COUNT`、`BASE_CAP`、`QP_CAP`，短名由 `venc_roi_reason_name` 给出。

### 10.3 写表

两块缓冲的地址与八个区的 QP 上下限由调用方用 `VENC_ROI` 交给每帧写表：`BaseAddr`、`QpAddr` 是两块缓冲的 GPU 地址，`AreaQpMin`、`AreaQpMax` 是八个区允许的 QP 范围。`VENC_H264_ENCODE_EXT.Roi` 为空时不开 ROI，写表与改动前逐条相同：`0x02C8`、`0x02CC` 写普通值 0，`0x0300` 的 `roi_en` 与 `0x0390` 的 `roi_qp_en` 都是 0。

给出时写表加两处、改三处：

| 偏移 | 取值 |
|---|---|
| `0x02C8` | `BaseAddr`，带地址标志 |
| `0x02CC` | `QpAddr`，带地址标志 |
| `0x0300` | `roi_en`（bit1）1，帧 QP 不变 |
| `0x0390` | `roi_qp_en`（bit0）1，另两位 0 |
| `0x1030`～`0x103C` | 八个区的 QP 上下限取 `AreaQpMin`、`AreaQpMax`，`qpmap_mode` 仍为 1 |

码率控制开（码率出参不为空）时八个区仍取码率出参的上下限，`VENC_ROI` 的两个值不看：码率控制按行调整块 QP，区的上下限要跟着帧的上下限走。八个区只写固定 QP 与绝对 QP 图时需要放宽——不开 ROI 时这八个区都夹在本帧 QP 上，配置块的调整量会被夹回帧 QP。

两个地址与两个上下限由每帧写表核对：地址非 0 且按 8 字节对齐（地址寄存器的最低三位与码流写指针同样不可用 [推断]：MPP 每帧换 dma-buf 句柄，没有对齐要求的说明），下限不大于上限、上限不大于 51。不通过时返回 `VENC_H264_FRAME_REJ_ROI`，`Err.Field` 是 `roi.base_addr`、`roi.qp_addr`、`roi.area_min` 或 `roi.area_max`，`Err.Value` 是该字段的取值；从入口进来时外层是 `VENC_H264_BUILD_REJ_FRAME`，内层码在 `Err.Inner`。

## 11. 依据

- 可写区段、地址表与写表构造：[design.md](design.md) 的"可写区段与地址表"与"每帧的写表"两节；MPP 寄存器结构 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:24-47][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:87-984]。
- 尺寸、行距与填充的取值：[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:737-834]。
- 重建帧、缩略帧与码流缓冲的大小：[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:441-478]。
- 尺寸的上限与看门狗分档：[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:712-718]。
- 运动搜索的范围与缓存：[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1790-1840]。
- 基础段的语法字段与片头：[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:915-1127]。
- SPS 与 PPS 的语法：H.264 规范 7.3.2.1.1、7.3.2.2、7.4 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.2.1.1、7.3.2.2]。
- level 的档位与 `MaxVmvR`：Table A-1 与 A.3.1 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf Table A-1]。
- 片头改写的语法：片头 7.3.3、CABAC 的对齐位 7.3.4、片尾 7.3.2.10 与防竞争字节 7.4.1 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.3、7.3.4、7.3.2.10、7.4.1]；厂商驱动的同一种改写 [参考: ext-src/rockchip-mpp/mpp/hal/common/h264/hal_h264e_stream_amend.c:137-340] 与片数据的移动 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_slice.c:975-1092]。
- ROI 配置块的宏块序、行距、位偏移与 QP 项的字段：[参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:31-33、83-123、171-187、357-512]；基础项的字段：[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu5xx_common.h:109-116]。
- 状态段的三个寄存器：状态段从 `0x4000` 起，由内核在完成时读回[编码单元的平台](../kernel/platform.md)；`0x02C` 的十位见[中断的设计](../../platform/interrupts/design.md)。
