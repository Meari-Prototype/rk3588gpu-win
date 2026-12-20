# HEVC 编码的接口

- 文档号：`VID-ENC-HEVC`。

本文件写 HEVC 编码寄存器库对外的接口：配置检查与布局、原因码与出参、level、参数集的字段、字节流、两个语法寄存器、写表核对、每帧写表要用的字段、调优段与每帧的控制段与基础段。设计理由见 [design.md](design.md)。

规范的引用写条款号与 `ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf` 印在页脚的页码。MPP 的引用写相对外置参考源码根目录（`ext-src/` 所在目录）的路径与行号。

## 1. 配置检查与布局

### 1.1 配置检查

`venc_h265_check_config(Width, Height, Profile, &Field, &Value)` 依次判：宽小于 64、宽大于 4096、高小于 64、高大于 2304、宽为奇数、高为奇数、profile 不是 1。第一条不满足就返回对应的码（1～7），`Field` 是字段名、`Value` 是该字段的原值；通过时返回 0，`Field` 为 NULL、`Value` 为 0。`Field`、`Value` 都不能省。布局与参数集都先调它。

### 1.2 布局

`venc_h265_layout(Width, Height, Profile, StrideY, &Out, &Err)` 算一份布局：

| 入参 | 含义 |
|---|---|
| `Width`、`Height` | 图像的像素尺寸：64～4096 × 64～2304，都是偶数 |
| `Profile` | `general_profile_idc`，只收 1 |
| `StrideY` | 调用方 NV12 输入亮度平面的行距（字节）：不小于宽、是 16 的倍数、不超过 `0xFFFF` |
| `Out` | 布局；可省（NULL），省去时只做入参检查。函数开头先清 0，拒绝时保持全 0 |
| `Err` | 出参；可省（NULL）。函数开头置为 0、NULL、0，拒绝时填码、字段名与取值 |

次序：先做配置检查，不通过时原样带出码 1～7；再判行距的三条（码 8～10）；最后计算各字段。返回 0 或原因码。

`VENC_H265_LAYOUT` 的字段（大小都按 64 位计算，乘法之前先转宽）：

| 字段 | 算式 | 用途 |
|---|---|---|
| `Width`、`Height`、`Profile` | 入参 | 原样回写 |
| `AlignW` | 宽按 64 向上对齐 | 重建帧与缩略帧的宽 |
| `AlignH` | 高按 16 向上对齐 | 输入色度起点的行数 |
| `CodedW` | 宽按 8 向上对齐 | `pic_width_in_luma_samples`；`0x310` 的取整方式 |
| `CodedH` | 高按 8 向上对齐 | `pic_height_in_luma_samples`；`0x310` 的取整方式 |
| `CtbW` | `AlignW / 64` | 宽方向的 CTU 数（规范 7.4.3.2.1 的 `PicWidthInCtbsY`） |
| `CtbH` | 高按 64 向上对齐后除以 64 | 高方向的 CTU 数（规范 7.4.3.2.1 的 `PicHeightInCtbsY`） |
| `FbcH` | `(CtbH + 1) × 64` | 重建帧与缩略帧的行数，比 CTU 行多一行 CTU |
| `StrideY` | 入参 | 输入亮度行距，写 `0x334` |
| `StrideC` | 等于 `StrideY` | 输入色度行距，写 `0x338` |
| `ChromaStart` | `StrideY × AlignH` | 输入色度起点（相对输入缓冲首字节） |
| `InputSize` | `ChromaStart × 3 / 2` | NV12 输入的最小大小 |
| `FbcHdrSize` | `CtbW × (CtbH + 1) × 64` 按 8 KiB 向上对齐 | 一份重建帧的 FBC 头 |
| `FbcBdySize` | `CtbW × (CtbH + 1) × 4096 × 3 / 2` | 一份重建帧的 FBC 体 |
| `RecnSize` | `FbcHdrSize + FbcBdySize` | 一份重建帧，体紧接在头之后 |
| `ThumbSize` | `CtbW × (CtbH + 1) × 256`，不对齐 | 一份缩略帧 |
| `CmvSize` | `CtbW × (CtbH + 1) × 96` 按 256 字节向上对齐 | 一份同位运动矢量缓冲，每份重建帧配一份 |
| `StreamMin` | `Width × Height × 3 / 2 + 64 KiB` | 码流缓冲的最小容量 |

`CtbW × (CtbH + 1)` 就是 MPP 的 `mb_wd64 × mb_h64`：`mb_wd64 = (宽 + 63) / 64`、`mb_h64 = (高 + 63) / 64 + 1` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:389-390]。`PicWidthInCtbsY`、`PicHeightInCtbsY` 的定义见规范第 78 页 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 78 页]。

### 1.3 缓冲

| 缓冲 | 寄存器偏移 | 一份的大小 | 对齐 | 依据 |
|---|---|---|---|---|
| NV12 输入 | `0x280` 亮度；`0x284`、`0x288` 色度（亮度起点加 `ChromaStart`） | `InputSize` | 色度起点按 16 对齐的高 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1661-1683][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2500-2502] |
| 重建帧 | 写：头 `0x28C`、体 `0x290`；读参考：头 `0x294`、体 `0x298`；体 = 头 + `FbcHdrSize` | `RecnSize` | 头按 8 KiB | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:406-407][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2507-2520] |
| 缩略帧 | 写 `0x2A4`、读 `0x2A8` | `ThumbSize` | 不对齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:408][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2517-2518] |
| 同位运动矢量 | 写 `0x29C`、读 `0x2A0` | `CmvSize` | 256 字节 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:409][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2515-2516] |
| 码流 | `0x2B0`～`0x2BC` 四笔 | 不小于 `StreamMin` | — | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2568-2572] |

重建帧、缩略帧与同位运动矢量各要几份由调用方定：本帧写一份、参考读一份，至少两份。运动搜索信息（`0x2AC`）、环路滤波缓冲（`0x2C0`、`0x2C4`）与外部行缓冲（`0x2D8`、`0x2DC`）在本库的范围里不用，不计算大小；ROI 的两块配置块（`0x2C8`、`0x2CC`）由调用方分配，大小由 `venc_roi_size` 给出（第 13 节），本库不计算。

### 1.4 四组尺寸的布局取值

大小的单位是字节。

| 宽×高 | `StrideY` | `AlignW` | `AlignH` | `CodedW` | `CodedH` | `CtbW` | `CtbH` | `FbcH` | `ChromaStart` | `InputSize` | `FbcHdrSize` | `FbcBdySize` | `RecnSize` | `ThumbSize` | `CmvSize` | `StreamMin` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 176×144 | 176 | 192 | 144 | 176 | 144 | 3 | 3 | 256 | 25344 | 38016 | 8192 | 73728 | 81920 | 3072 | 1280 | 103552 |
| 1280×720 | 1280 | 1280 | 720 | 1280 | 720 | 20 | 12 | 832 | 921600 | 1382400 | 24576 | 1597440 | 1622016 | 66560 | 25088 | 1447936 |
| 1920×1080 | 1920 | 1920 | 1088 | 1920 | 1080 | 30 | 17 | 1152 | 2088960 | 3133440 | 40960 | 3317760 | 3358720 | 138240 | 51968 | 3175936 |
| 4096×2304 | 4096 | 4096 | 2304 | 4096 | 2304 | 64 | 36 | 2368 | 9437184 | 14155776 | 155648 | 14548992 | 14704640 | 606208 | 227328 | 14221312 |

1920×1080 的手算：块数 30 × 18 = 540；头 540 × 64 = 34560，按 8192 向上取到 40960；体 540 × 4096 × 3 / 2 = 3317760；缩略帧 540 × 256 = 138240；同位运动矢量 540 × 96 = 51840，按 256 向上取到 51968。编码高是 1080（8 的倍数，不裁剪），输入的 `AlignH` 是 1088。

## 2. 原因码与出参

三层的出参结构相同：`VENC_H265_LAYOUT_ERROR` 与 `VENC_H265_PS_ERROR` 都是 `Code`（与返回值相同）、`Field`（英文字段名，字符串常量）、`Value`（该字段的取值，或所需的字节数）。短名函数先查配置检查的短名，再查本层的；`venc_h265_config_reason_name` 对 0～7 以外的码返回 NULL，另两个对未知码返回 `"?"`。

### 2.1 配置检查（`VENC_H265_CFG_REJ_*`）

| 码 | 短名 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | NULL |
| 1 | `WIDTH_MIN` | 宽小于 64 | `width` |
| 2 | `WIDTH_MAX` | 宽大于 4096 | `width` |
| 3 | `HEIGHT_MIN` | 高小于 64 | `height` |
| 4 | `HEIGHT_MAX` | 高大于 2304 | `height` |
| 5 | `WIDTH_ODD` | 宽不是偶数 | `width` |
| 6 | `HEIGHT_ODD` | 高不是偶数 | `height` |
| 7 | `PROFILE` | profile 不是 1（Main） | `profile` |

判定的先后就是上表的次序。码值与 H.264 一侧相同。

### 2.2 布局（`VENC_H265_LAYOUT_REJ_*`）

| 码 | 短名 | 条件 | `Err.Field` |
|---|---|---|---|
| 1～7 | 同 2.1 | 配置检查的拒绝原样带出 | `width`、`height`、`profile` |
| 8 | `STRIDE_MIN` | 行距小于宽 | `stride` |
| 9 | `STRIDE_ALIGN` | 行距不是 16 的倍数 | `stride` |
| 10 | `STRIDE_MAX` | 行距大于 `0xFFFF`，写不进 `0x338` 的 16 位 | `stride` |

行距的三条在配置检查之后判，次序是 8、9、10。亮度行距写 `0x334` 的 17 位、色度行距写 `0x338` 的 16 位，两者取同一个值，上限由 `0x338` 决定；又要求是 16 的倍数，实际能收的最大值是 65520 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:440-450]。

### 2.3 参数集（`VENC_H265_PS_REJ_*`）

| 码 | 短名 | 条件 | `Err.Field` | `Err.Value` |
|---|---|---|---|---|
| 1～7 | 同 2.1 | 配置检查的拒绝原样带出 | `width`、`height`、`profile` | 该字段的取值 |
| 8 | `BUFFER` | 缓冲装不下三个 NAL | `buffer` | 需要的字节数 |
| 9 | `LEVEL` | level 下限不是 0，也不是第 3 节十三档之一 | `level` | 下限的取值 |

`venc_h265_ps_init` 先做配置检查，再查 level 下限；拒绝时 `*Ps` 全部为 0。`venc_h265_write_headers` 另在写完之后查容量；`Buf` 为 NULL 时容量按 0 处理，可用来量长度。

## 3. level

### 3.1 十三档

Table A.8 的 `MaxLumaPs` 与 Table A.9 Main tier 的 `MaxLumaSr` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 263 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 265 页]。`general_level_idc` 是级数乘以 30 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 262 页]。

| 级 | `general_level_idc` | MaxLumaPs | MaxLumaSr |
|---|---|---|---|
| 1 | 30 | 36,864 | 552,960 |
| 2 | 60 | 122,880 | 3,686,400 |
| 2.1 | 63 | 245,760 | 7,372,800 |
| 3 | 90 | 552,960 | 16,588,800 |
| 3.1 | 93 | 983,040 | 33,177,600 |
| 4 | 120 | 2,228,224 | 66,846,720 |
| 4.1 | 123 | 2,228,224 | 133,693,440 |
| 5 | 150 | 8,912,896 | 267,386,880 |
| 5.1 | 153 | 8,912,896 | 534,773,760 |
| 5.2 | 156 | 8,912,896 | 1,069,547,520 |
| 6 | 180 | 35,651,584 | 1,069,547,520 |
| 6.1 | 183 | 35,651,584 | 2,139,095,040 |
| 6.2 | 186 | 35,651,584 | 4,278,190,080 |

`venc_h265_level_valid` 只对这十三个值返回 1。H.264 写法的 31（3.1 级）、规范这一版另有的 189（6.3 级）等都返回 0。

### 3.2 选档

`venc_h265_level_for_size(CodedW, CodedH)` 的入参是编码宽高（`PicWidthInLumaSamples`、`PicHeightInLumaSamples`）。它返回最小的、同时满足下面四条的一档；十三档都不满足时返回最高的 186：

1. `CodedW × CodedH` 不超过 `MaxLumaPs`（A.4.1 a)）。
2. `CodedW²` 不超过 `MaxLumaPs × 8`（A.4.1 b)，即宽不超过 `Sqrt(MaxLumaPs × 8)`）。
3. `CodedH²` 不超过 `MaxLumaPs × 8`（A.4.1 c)）。
4. `CodedW × CodedH × 30` 不超过 `MaxLumaSr`（A.4.2 a) 按 30 帧/秒）。

A.4.1 见规范第 262 页，A.4.2 见第 264 页 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 262 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 264 页]。四条按次序判，第 1 条在前：判到第 4 条时乘积不超过 35,651,584，乘 30 不会溢出 64 位。平方比较代替开方，不用浮点。

### 3.3 下限

`venc_h265_level_select(LevelMin, CodedW, CodedH)` 返回 `LevelMin` 与 `venc_h265_level_for_size` 中较大的一个。

- `LevelMin` 为 `VENC_H265_LEVEL_NONE`（0）时只按尺寸取。
- `VENC_H265_LEVEL_MPP_DEFAULT`（120，即 4 级）是 MPP 的缺省下限；调用方要与 MPP 写出相同的 level 时传它 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:70]。
- `LevelMin` 的合法性由调用方先用 `venc_h265_level_valid` 判；`venc_h265_ps_init` 与 `venc_h265_write_headers` 对不合法的下限按码 9 拒绝。
- 码率相关的上限（MaxBR、MaxCPB、MinCr）在固定 QP 时不由库控制，由调用方给的下限保证。

### 3.4 六组尺寸选到的档

| 编码宽×高 | 选到的 `general_level_idc` | 说明 |
|---|---|---|
| 64×64 | 30 | 4096 个取样，1 级 |
| 176×144 | 60 | 25344 × 30 = 760320，超过 1 级的取样率 |
| 1280×720 | 93 | 921600 不超过 983040 |
| 1920×1080 | 120 | 2073600 不超过 2228224 |
| 4096×2176 | 150 | 8912896，正好等于 5 级的 MaxLumaPs；乘 30 正好等于 5 级的 MaxLumaSr |
| 4096×2304 | 180 | 本库的最大尺寸，6 级 |

## 4. 参数集的字段

`venc_h265_ps_init(Width, Height, Profile, LevelMin, &Ps, &Err)` 计算 `VENC_H265_PS` 的全部字段，不写字节；`venc_h265_write_headers` 调它之后再写字节，并填三份字节数。`NumRefIdxL0`、`NumRefIdxL1` 是减一之前的值，`PicInitQp` 是加 26 之后的值；`CbQpOffset`、`CrQpOffset`、`BetaOffsetDiv2`、`TcOffsetDiv2` 是 `int32_t`，其余是 `uint32_t`。

"规范"一列是语义所在的条款与页码。

| 字段 | 语法元素 | 取值 | 规范 | MPP 的出处 | 说明 |
|---|---|---|---|---|---|
| `Width`、`Height` | — | 配置值 | — | — | |
| `Profile` | `general_profile_idc` | 1 | 7.4.4，第 89 页；A.3.2，第 248 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:69][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:172] | Main |
| `TierFlag` | `general_tier_flag` | 0 | 7.4.4，第 89 页；A.4.1，第 262 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:155] | Main tier |
| `LevelIdc` | `general_level_idc` | `venc_h265_level_select(LevelMin, PicWidthInLumaSamples, PicHeightInLumaSamples)` | 7.4.4，第 90 页；A.4，第 262 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:142-154] | 按编码宽高选，见第 3 节 |
| `MaxDecPicBufferingMinus1` | `vps_/sps_max_dec_pic_buffering_minus1[ 0 ]` | 2 | 7.4.3.1，第 73 页；7.4.3.2.1，第 77 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:136] | MPP 取 `Min(16, Max(num_reorder + 3, num_ref) + num_reorder)` = 3，写时减一；本库实际只要两份，不超过 `MaxDpbSize`（至少 6） |
| `MaxNumReorderPics` | `vps_/sps_max_num_reorder_pics[ 0 ]` | 0 | 同上 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:135] | 没有 B 帧，不重排 |
| `MaxLatencyIncreasePlus1` | `vps_/sps_max_latency_increase_plus1[ 0 ]` | 0 | 7.4.3.1，第 74 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:137][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:396] | 为 0 时不表示延迟上限 |
| `ChromaFormatIdc` | `chroma_format_idc` | 1 | 7.4.3.2.1，第 76 页；6.2，第 22 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:257] | 4:2:0 |
| `PicWidthInLumaSamples` | `pic_width_in_luma_samples` | 宽按 8 向上对齐 | 7.4.3.2.1，第 76 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:231-240][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:259] | 须是最小 CU（8）的整数倍 |
| `PicHeightInLumaSamples` | `pic_height_in_luma_samples` | 高按 8 向上对齐 | 同上 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:242-251][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:260] | |
| `ConfWinLeft`、`ConfWinTop` | `conf_win_left_offset`、`conf_win_top_offset` | 0 | 7.4.3.2.1，第 76 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:230] | 补的像素都在右边与下边 |
| `ConfWinRight` | `conf_win_right_offset` | `(PicWidthInLumaSamples − Width) / 2` | 同上 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:239] | 以 `SubWidthC`（2 像素）为单位；MPP 存像素数，写码流时除以 2 |
| `ConfWinBottom` | `conf_win_bottom_offset` | `(PicHeightInLumaSamples − Height) / 2` | 同上 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:250] | 以 `SubHeightC`（2 像素）为单位 |
| `Log2MaxPocLsbMinus4` | `log2_max_pic_order_cnt_lsb_minus4` | 12 | 7.4.3.2.1，第 77 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:317] | POC 低位 16 位；规范的取值范围是 0～12；`0x3B4` 的这个字段 4 位装得下 |
| `Log2MinCbMinus3` | `log2_min_luma_coding_block_size_minus3` | 0 | 7.4.3.2.1，第 77 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:207-276] | 最小 CU 8×8（由 MPP 的最大 CU 64 推出） |
| `Log2DiffMaxMinCb` | `log2_diff_max_min_luma_coding_block_size` | 3 | 同上 | 同上 | CTU 64×64 |
| `Log2MinTbMinus2` | `log2_min_luma_transform_block_size_minus2` | 0 | 7.4.3.2.1，第 78 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:195][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:285] | 最小 TU 4×4 |
| `Log2DiffMaxMinTb` | `log2_diff_max_min_luma_transform_block_size` | 3 | 7.4.3.2.1，第 78 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:211][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:284] | 最大 TU 32×32；规范要求 `MaxTbLog2SizeY` 不超过 `Min(CtbLog2SizeY, 5)` |
| `MaxTrDepthInter`、`MaxTrDepthIntra` | `max_transform_hierarchy_depth_inter`、`_intra` | 0、0 | 7.4.3.2.1，第 79 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:286-287] | MPP 存 1，写码流时减一 |
| `ScalingListEnabled` | `scaling_list_enabled_flag` | 0 | 7.4.3.2.1，第 79 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:315] | 不用缩放表（平坦） |
| `AmpEnabled` | `amp_enabled_flag` | 0 | 7.4.3.2.1，第 79 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:83][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:293] | 自写参数集写 0；外部参数集入口照调用方的值（0 或 1），两种取值下硬件的码流相同（见外部参数集一节） |
| `SaoEnabled` | `sample_adaptive_offset_enabled_flag` | 1 | 7.4.3.2.1，第 79 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:84][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:303] | 开 SAO |
| `PcmEnabled` | `pcm_enabled_flag` | 0 | 7.4.3.2.1，第 79 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:279] | |
| `NumShortTermRefPicSets` | `num_short_term_ref_pic_sets` | 0 | 7.4.3.2.1，第 80 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:266] | P 帧的参考集由硬件写在片头 |
| `LongTermRefsPresent` | `long_term_ref_pics_present_flag` | 0 | 7.4.3.2.1，第 80 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:283][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:320] | 不用长期参考 |
| `TemporalMvpEnabled` | `sps_temporal_mvp_enabled_flag` | 0 | 7.4.3.2.1，第 80 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:82][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:321] | |
| `StrongIntraSmoothing` | `strong_intra_smoothing_enabled_flag` | 1 | 7.4.3.2.1，第 80 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:94][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:322] | |
| （无字段，常量 0） | `vui_parameters_present_flag` | 0 | 7.4.3.2.1，第 80 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:99][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:340] | 与 MPP 不同：MPP 缺省 `vui_en = 1` |
| `DependentSliceSegments` | `dependent_slice_segments_enabled_flag` | 0 | 7.4.3.3.1，第 82 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:570] | 一帧一片 |
| `OutputFlagPresent` | `output_flag_present_flag` | 0 | 7.4.3.3.1，第 82 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:425] | |
| `NumExtraSliceHeaderBits` | `num_extra_slice_header_bits` | 0 | 7.4.3.3.1，第 82 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:456] | |
| `SignDataHiding` | `sign_data_hiding_enabled_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:426][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:452] | |
| `CabacInitPresent` | `cabac_init_present_flag` | 1 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:89][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:453] | 片头带 `cabac_init_flag` |
| `NumRefIdxL0`、`NumRefIdxL1` | `num_ref_idx_l0/l1_default_active_minus1` 加一 | 1、1 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:446-447] | 写码流时减一 |
| `PicInitQp` | `init_qp_minus26` 加 26 | 26 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:66][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:427] | 写码流时减 26（写 0）；与 H.264 一侧相同 |
| `ConstrainedIntraPred` | `constrained_intra_pred_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:71][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:408] | |
| `TransformSkip` | `transform_skip_enabled_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:449] | |
| `CuQpDeltaEnabled` | `cu_qp_delta_enabled_flag` | 1 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:412] | 留给码率控制按 CTU 调 QP |
| `DiffCuQpDeltaDepth` | `diff_cu_qp_delta_depth` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:98][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:413] | QP 的调整以 64×64 为单位 |
| `CbQpOffset`、`CrQpOffset` | `pps_cb_qp_offset`、`pps_cr_qp_offset` | 0、0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:418-420] | MPP 的 `cr` 取 `cb` 的值：硬件只有一个色度偏移 |
| `SliceChromaQpOffsetsPresent` | `pps_slice_chroma_qp_offsets_present_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:417] | |
| `WeightedPred`、`WeightedBipred` | `weighted_pred_flag`、`weighted_bipred_flag` | 0、0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:423-424] | |
| `TransquantBypass` | `transquant_bypass_enabled_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:448] | |
| `TilesEnabled` | `tiles_enabled_flag` | 0 | 7.4.3.3.1，第 83 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:457][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:472-482] | RK3588 宽不超过 4096 时 MPP 取 0 |
| `EntropyCodingSync` | `entropy_coding_sync_enabled_flag` | 0 | 7.4.3.3.1，第 84 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:422][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:451] | 不用 WPP |
| `LoopFilterAcrossTiles` | `loop_filter_across_tiles_enabled_flag` | 1（码流里不写） | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:461] | `tiles_enabled_flag` 为 0 时不出现，推断为 1；只给 `0x3B8` 用 |
| `LoopFilterAcrossSlices` | `pps_loop_filter_across_slices_enabled_flag` | 0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:428] | 一帧一片，不起作用 |
| `DeblockingControlPresent` | `deblocking_filter_control_present_flag` | 1 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:93][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:429] | |
| `DeblockingOverrideEnabled` | `deblocking_filter_override_enabled_flag` | 0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:431] | 片头不覆盖去块参数 |
| `PpsDeblockingDisabled` | `pps_deblocking_filter_disabled_flag` | 0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:432] | 去块打开 |
| `BetaOffsetDiv2`、`TcOffsetDiv2` | `pps_beta_offset_div2`、`pps_tc_offset_div2` | 0、0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:434-435] | |
| `ListsModificationPresent` | `lists_modification_present_flag` | 1 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:444] | 只有一个参考帧时片头里不出现参考表修改 |
| `Log2ParallelMergeLevelMinus2` | `log2_parallel_merge_level_minus2` | 0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:445] | |
| `SliceHeaderExtensionPresent` | `slice_segment_header_extension_present_flag` | 0 | 7.4.3.3.1，第 85 页 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:455] | |
| `VpsLen`、`SpsLen`、`PpsLen` | — | `venc_h265_ps_init` 写 0；`venc_h265_write_headers` 写字节数 | — | — | 各含四字节起始码 |

八组输入的尺寸相关字段：

| 宽×高 | `LevelMin` | `LevelIdc` | `PicWidthInLumaSamples` | `PicHeightInLumaSamples` | `ConfWinRight` | `ConfWinBottom` |
|---|---|---|---|---|---|---|
| 64×64 | 0 | 30 | 64 | 64 | 0 | 0 |
| 176×144 | 0 | 60 | 176 | 144 | 0 | 0 |
| 1280×720 | 0 | 93 | 1280 | 720 | 0 | 0 |
| 1920×1080 | 0 | 120 | 1920 | 1080 | 0 | 0 |
| 1918×1078 | 0 | 120 | 1920 | 1080 | 1 | 1 |
| 4096×2304 | 0 | 180 | 4096 | 2304 | 0 | 0 |
| 176×144 | 120 | 120 | 176 | 144 | 0 | 0 |
| 66×66 | 0 | 30 | 72 | 72 | 3 | 3 |

1920×1080 的编码高就是 1080，不裁剪；H.264 一侧按 16 对齐，要裁 8 行。

## 5. 字节流

`venc_h265_write_headers(Width, Height, Profile, LevelMin, Buf, Cap, &Ps, &Err)` 把三个 NAL 按 VPS、SPS、PPS 的次序紧接着写进 `Buf`，成功时 `Ps` 给出全部字段与三份的字节数，三者之和就是写出的总字节数。`Ps`、`Err` 都可省。

### 5.1 NAL 的次序与头

| 次序 | NAL | `nal_unit_type` | 起始码与 NAL 头 | 语法 |
|---|---|---|---|---|
| 1 | VPS | 32（`VPS_NUT`） | `00 00 00 01 40 01` | 7.3.2.1，第 34～35 页 |
| 2 | SPS | 33（`SPS_NUT`） | `00 00 00 01 42 01` | 7.3.2.2.1，第 35～37 页 |
| 3 | PPS | 34（`PPS_NUT`） | `00 00 00 01 44 01` | 7.3.2.3.1，第 38～39 页 |

- 起始码是四字节：VPS、SPS、PPS 前面必须有 `zero_byte` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 273 页]。
- NAL 头两个字节依次是 `forbidden_zero_bit` 0、`nal_unit_type` 6 位、`nuh_layer_id` 0（6 位）、`nuh_temporal_id_plus1` 1（3 位）[参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 34 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 65 页]。
- 每个 NAL 以 `rbsp_trailing_bits()` 结尾：写一个 1，再补 0 到字节边界 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 42 页]。
- MPP 的写法与次序见 `h265e_header_gen.c` 的 `h265e_vps_write`、`h265e_sps_write`、`h265e_pps_write` 与 `h265e_set_extra_info` [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:299-365][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:444-543][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:559-630][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:706-730]。

### 5.2 `profile_tier_level`

VPS 与 SPS 各写一次 `profile_tier_level( 1, 0 )`，内容相同 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 42～45 页][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:235-273]：

| 语法元素 | 位数 | 写的值 |
|---|---|---|
| `general_profile_space` | 2 | 0 |
| `general_tier_flag` | 1 | `TierFlag`（0） |
| `general_profile_idc` | 5 | `Profile`（1） |
| `general_profile_compatibility_flag[ 0..31 ]` | 32 | `0x60000000`：第 1、2 位为 1 |
| `general_progressive_source_flag` | 1 | 1 |
| `general_interlaced_source_flag`、`general_non_packed_constraint_flag`、`general_frame_only_constraint_flag` | 3 | 0 |
| `general_reserved_zero_7bits` | 7 | 0 |
| `general_one_picture_only_constraint_flag` | 1 | 0 |
| `general_reserved_zero_35bits` | 35 | 0（分 32 位与 3 位两次写） |
| `general_inbld_flag` | 1 | 0 |
| `general_level_idc` | 8 | `LevelIdc` |

- 兼容位第 1、2 位都置 1：A.3.2 的 NOTE 写明兼容位第 1 位为 1 时第 2 位也应为 1 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 248 页]。
- 第 2 位为 1，保留位按"兼容位第 2 位为真"的一支写（7 + 1 + 35 位）；`general_profile_idc` 是 1，接着写 `general_inbld_flag`。四项合起来是 44 个 0 位，与 MPP 直接写 44 个 0 位得到的位相同 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:261-263]。
- 只有一个子层（`maxNumSubLayersMinus1` 为 0），子层的存在位、`reserved_zero_2bits` 与子层的 profile、level 都不写。

### 5.3 防竞争字节

NAL 内任何字节对齐的位置都不能出现 `00 00 00`、`00 00 01`、`00 00 02`；以 `00 00 03` 开头的四字节序列只能是 `00 00 03 00`～`00 00 03 03`；NAL 的最后一个字节不能是 `00` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 65 页]。写的一侧：RBSP 里连着两个 `0x00` 之后要写的字节不大于 `0x03` 时，先插一个 `0x03`，再写这个字节，并从它起重新数零 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 34 页]。`venc_bits.h` 的位写入器这样做；起始码不经过这一步。

本库写出的防竞争字节：VPS 与 SPS 的 `profile_tier_level` 里各有一长串 0，各插三个；PPS 没有。下标按含起始码的整个 NAL 从 0 数，七组输入都相同：

| NAL | 防竞争字节的下标 |
|---|---|
| VPS | 14、19、22 |
| SPS | 11、16、19 |
| PPS | 无 |

### 5.4 176×144 的三个 NAL

`LevelMin` 为 0，level 60（`0x3C`），不裁剪；字节按十六进制写。VPS 27 字节、SPS 32 字节、PPS 11 字节，合计 70 字节：

```
VPS  00 00 00 01 40 01 0c 01 ff ff 01 60 00 00 03 00 80 00 00 03 00 00 03 00 3c bc 09
SPS  00 00 00 01 42 01 01 01 60 00 00 03 00 80 00 00 03 00 00 03 00 3c a0 16 20 24 58 db e4 93 29 20
PPS  00 00 00 01 44 01 c0 f3 c0 4d 90
```

- VPS 只在下标 24 的 level 一个字节上随尺寸变化。
- SPS 下标 21 是 level；其后 `a0 16 20 24 58 db e4 93 29 20` 依次是 `sps_seq_parameter_set_id` 0、`chroma_format_idc` 1、宽 176、高 144、`conformance_window_flag` 0、两个位深 0、POC 位宽 12、排序信息与 DPB 三项（2、0、0）、CU 与 TU 的六项、缩放表 0、AMP 0、SAO 1、PCM 0、短期参考集个数 0、长期参考 0、TMVP 0、强平滑 1、VUI 0、扩展 0，最后是 `rbsp_trailing_bits`。
- PPS 与尺寸无关，七组输入写出的 PPS 字节相同。

七组输入的长度（字节）：

| 宽×高 | `LevelMin` | VPS | SPS | PPS | 合计 |
|---|---|---|---|---|---|
| 64×64 | 0 | 27 | 31 | 11 | 69 |
| 176×144 | 0 | 27 | 32 | 11 | 70 |
| 1280×720 | 0 | 27 | 33 | 11 | 71 |
| 1920×1080 | 0 | 27 | 33 | 11 | 71 |
| 1918×1078 | 0 | 27 | 34 | 11 | 72 |
| 4096×2304 | 0 | 27 | 34 | 11 | 72 |
| 176×144 | 120 | 27 | 32 | 11 | 70 |

## 6. 语法寄存器

`venc_h265_ps_regs(&Ps, &Regs)` 由参数集的字段计算基础段两个语法寄存器在 HEVC 下的取值：`Regs.Sps` 写 `0x3B4`，`Regs.Pps` 写 `0x3B8`。`Ps`、`Regs` 都不能省。宏在 `vepu580_regs.h` 的 `VENC_580_H265_*` 一节，每个字段一对 `_SHIFT`、`_MASK`，掩码是右移之后的掩码。位与宽度取自厂商 HEVC 寄存器结构的 `reg0237_synt_sps`、`reg0238_synt_pps`，位域从 bit 0 起按声明次序排 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:150-179]；各字段的取值来源照厂商驱动的 `vepu580_h265_set_slice_regs` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2093-2114]。

### 6.1 `0x3B4`（`VENC_580_H265_REG_SPS`）

| 宏名（去掉 `_SHIFT`、`_MASK`） | 起始位 | 位宽 | 取自的字段 | 厂商的成员 |
|---|---|---|---|---|
| `VENC_580_H265_SPS_SAO_EN` | 0 | 1 | `SaoEnabled` | `smpl_adpt_ofst_e` |
| `VENC_580_H265_SPS_NUM_ST_REF_PIC` | 1 | 7 | `NumShortTermRefPicSets` | `num_st_ref_pic` |
| `VENC_580_H265_SPS_LT_REF_PIC_PRESENT` | 8 | 1 | `LongTermRefsPresent` | `lt_ref_pic_prsnt` |
| `VENC_580_H265_SPS_NUM_LT_REF_PIC` | 9 | 6 | 常量 0：`long_term_ref_pics_present_flag` 为 0，SPS 里没有 `num_long_term_ref_pics_sps` | `num_lt_ref_pic` |
| `VENC_580_H265_SPS_TMVP_EN` | 15 | 1 | `TemporalMvpEnabled` | `tmpl_mvp_e` |
| `VENC_580_H265_SPS_LOG2_MAX_POC_LSB_MINUS4` | 16 | 4 | `Log2MaxPocLsbMinus4`（减 4 之后的值） | `log2_max_poc_lsb` |
| `VENC_580_H265_SPS_STRONG_INTRA_SMOOTHING` | 20 | 1 | `StrongIntraSmoothing` | `strg_intra_smth` |

bit 21～31 保留，不写。七个字段合起来占 `0x001FFFFF`。

本库的取值 `0x001C0001`：SAO 1；POC 位宽字段 12（`12 << 16`），即 POC 低位 16 位；强平滑 1；其余 0。

### 6.2 `0x3B8`（`VENC_580_H265_REG_PPS`）

| 宏名（去掉 `_SHIFT`、`_MASK`） | 起始位 | 位宽 | 取自的字段 | 厂商的成员 |
|---|---|---|---|---|
| `VENC_580_H265_PPS_DEPENDENT_SLICE_EN` | 0 | 1 | `DependentSliceSegments` | `dpdnt_sli_seg_en` |
| `VENC_580_H265_PPS_OUTPUT_FLAG_PRESENT` | 1 | 1 | `OutputFlagPresent` | `out_flg_prsnt_flg` |
| `VENC_580_H265_PPS_NUM_EXTRA_SLICE_HDR_BITS` | 2 | 3 | `NumExtraSliceHeaderBits` | `num_extr_sli_hdr` |
| `VENC_580_H265_PPS_SIGN_DATA_HIDING` | 5 | 1 | `SignDataHiding` | `sgn_dat_hid_en` |
| `VENC_580_H265_PPS_CABAC_INIT_PRESENT` | 6 | 1 | `CabacInitPresent` | `cbc_init_prsnt_flg` |
| `VENC_580_H265_PPS_INIT_QP` | 7 | 6 | `PicInitQp`（加 26 之后的值） | `pic_init_qp` |
| `VENC_580_H265_PPS_CU_QP_DELTA_EN` | 13 | 1 | `CuQpDeltaEnabled` | `cu_qp_dlt_en` |
| `VENC_580_H265_PPS_SLICE_CHROMA_QP_OFFSETS` | 14 | 1 | `SliceChromaQpOffsetsPresent` | `chrm_qp_ofst_prsn` |
| `VENC_580_H265_PPS_LF_ACROSS_SLICES` | 15 | 1 | `LoopFilterAcrossSlices` | `lp_fltr_acrs_sli` |
| `VENC_580_H265_PPS_DEBLOCK_OVERRIDE_EN` | 16 | 1 | `DeblockingOverrideEnabled` | `dblk_fltr_ovrd_en` |
| `VENC_580_H265_PPS_LISTS_MOD_PRESENT` | 17 | 1 | `ListsModificationPresent` | `lst_mdfy_prsnt_flg` |
| `VENC_580_H265_PPS_SLICE_HDR_EXT_PRESENT` | 18 | 1 | `SliceHeaderExtensionPresent` | `sli_seg_hdr_extn` |
| `VENC_580_H265_PPS_CU_QP_DELTA_DEPTH` | 19 | 2 | `DiffCuQpDeltaDepth` | `cu_qp_dlt_depth` |
| `VENC_580_H265_PPS_LF_ACROSS_TILES` | 21 | 1 | `LoopFilterAcrossTiles`（码流里不写，推断值 1） | `lpf_fltr_acrs_til` |

bit 22～31 保留，不写。十四个字段合起来占 `0x003FFFFF`。

本库的取值 `0x00222D40`：CABAC 初始化存在 1（`0x40`）；起始 QP 26（`26 << 7` = `0xD00`）；CU 级 QP 1（`0x2000`）；参考表修改 1（`0x20000`）；跨 tile 环路滤波 1（`0x200000`）；其余 0。

两个寄存器的取值与尺寸无关。同一偏移在 H.264 下是 `VENC_580_SPS_*`、`VENC_580_PPS_*` 一组，按 `0x300` 的 `enc_stnd`（0 是 H.264，1 是 HEVC）选用 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2795]。

## 7. 每帧写表要用的字段

本节列出布局与参数集的字段在 HEVC 每帧写表里的去处，供编写每帧写表时对照；每帧写表的取值以每帧写表一层的文档为准。

寄存器成员名取自厂商的寄存器结构：地址寄存器 `0x280` 起到 `0x314` 的 `src_fill` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:259-378]，`0x334` 的 `src_strd0`、`0x338` 的 `src_strd1` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:440-450]，片头与参考的 `0x3BC`～`0x3D4` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:181-260]，`0x374` 的 `colmv_stor`、`colmv_load` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:69-80]。

| 字段 | 每帧写表里的去处 |
|---|---|
| `CodedW`、`CodedH` | `0x310` 的 `pic_wd8_m1 = CodedW / 8 − 1`、`pic_hd8_m1 = CodedH / 8 − 1`；`0x314` 的 `pic_wfill = CodedW − Width`、`pic_hfill = CodedH − Height` |
| `StrideY`、`StrideC` | `0x334` 的 `src_strd0`、`0x338` 的 `src_strd1` |
| `ChromaStart` | `0x284`（`adr_src1`）、`0x288`（`adr_src2`）= 亮度起点 `0x280`（`adr_src0`）加 `ChromaStart` |
| `FbcHdrSize` | 重建帧体的地址：`0x290`（`rfpw_b_addr`）= `0x28C`（`rfpw_h_addr`）加它；`0x298`（`rfpr_b_addr`）= `0x294`（`rfpr_h_addr`）加它 |
| `CtbW × CtbH` | `0x300` 的 `log2_ctu_num`：MPP 取 `ceil(log2(CTU 数))` |
| `RecnSize`、`ThumbSize`、`CmvSize`、`StreamMin` | 调用方分配的大小：重建帧（`0x28C`～`0x298`）、缩略帧（`0x2A4`、`0x2A8`）、同位运动矢量（`0x29C`、`0x2A0`）各一份的大小，码流缓冲（`0x2B0`～`0x2BC`）的最小容量 |
| `VENC_H265_PS_REGS` | `Sps` 写 `0x3B4`，`Pps` 写 `0x3B8` |
| `Log2MaxPocLsbMinus4` | 片头 POC 低位的回绕：`0x3C4` 的 `sli_poc_lsb` 16 位，POC 按 65536 取模 |
| `PicInitQp` | 片头的 `slice_qp_delta` = 本帧 QP 减 26 |
| `CabacInitPresent`（1） | `0x3BC` 的 `cbc_init_flg` 在 P 片的片头里出现 |
| `SaoEnabled`（1） | `0x3BC` 的 `sli_sao_luma_flg`、`sli_sao_chrm_flg` 在片头里出现 |
| `TemporalMvpEnabled`（0） | `0x3BC` 的 `sli_tmprl_mvp_e` 在片头里不出现，写 0；`0x374` 的 `colmv_stor`、`colmv_load` 写 0；`0x29C`、`0x2A0` 照 MPP 给本帧与参考帧各自的同位运动矢量缓冲地址 |
| `DeblockingOverrideEnabled`（0） | `0x3C0` 的 `dblk_fltr_ovrd_flg` 在片头里不出现；`0x3C0` 的 `sp_dblk_fltr_dis`、`sp_beta_ofst_div2`、`sp_tc_ofst_div2` 与 PPS 相同（0） |
| `NumShortTermRefPicSets`（0） | P 帧片头的 `short_term_ref_pic_set_sps_flag` 为 0，参考集由硬件按 `0x3C8`～`0x3D4` 直接写在片头 |

- `log2_ctu_num` 的算式与 `0x310`、`0x314` 的写法取自 MPP 的 `hal_h265e_v580_gen_regs` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2737-2740][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2788-2798]。
- 片头各字段出现的条件取自规范的片头语法：`slice_temporal_mvp_enabled_flag` 在 `sps_temporal_mvp_enabled_flag` 为 1 时出现，`slice_sao_luma_flag`、`slice_sao_chroma_flag` 在 SAO 打开时出现，`cabac_init_flag` 在 P、B 片且 `cabac_init_present_flag` 为 1 时出现，`deblocking_filter_override_flag` 在 `deblocking_filter_override_enabled_flag` 为 1 时出现 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 46～48 页]。
- `0x374` 的两位只在 `sps_temporal_mvp_enabled_flag` 为 1 时由 MPP 置位 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2419-2427]。

## 8. 写表核对

每帧写表在提交前由本库的 `venc_wtab.h`、`venc_wtab.c` 本地核对一遍。头 16 字节里的格式号收 `0x100`（H.264）与 `0x101`（HEVC），与契约头的 `RKG_VID_SUB_FMT_H264E`、`RKG_VID_SUB_FMT_H265E` 相同；`venc_wtab_init(Priv, Format)` 收其中之一，其它取值在核对第 1 步按 `VENC_WTAB_REJ_FORMAT` 拒绝。规则、可写区段表与地址表取自内核共享头 `driver/video_wtab.h`（`RkgVidValidSubmit` 的八步）；内核单元 3 的作业校验用同一份，本地核对与内核的结论相同。

### 8.1 可写区段表（按格式各一张）

| 格式号 | 段数 | 偏移数 | 共享头的表 | 覆盖 |
|---|---|---|---|---|
| `0x100`（H.264） | 29 | 1341 | `RkgVidValidVepu580Writable` | `0x030`～`0x347C` |
| `0x101`（HEVC） | 31 | 1419 | `RkgVidValidVepu580H265Writable` | `0x030`～`0x347C` |

两张表的段 1～17 与 22 以后相同（控制、基础、码率、RDO、缩放、OSD 各段，布局见 H.264 的 [reference.md](../h264-regs/reference.md) 第 1.1 节）。差别只在参数段的三处，来源是 MPP 的 HEVC 参数段结构（`hal_h265e_vepu580_reg.h` 的 `hevc_vepu580_wgt`）把 H.264 的两处具名寄存器写成保留，另有两个 H.264 没有的具名段：

| 偏移 | H.264 一张 | HEVC 一张 | MPP 的 HEVC 写法 |
|---|---|---|---|
| `0x1710`～`0x1718` | 可写（8×8 帧内代价阈值，段 18 的一部分） | 保留 | `reserved_0x1710_0x0x1718[3]` |
| `0x1740`～`0x1758` | 可写（ATR 阈值与权重，段 20） | 保留 | `reserved1485_1495[11]`（`0x1734`～`0x175C`） |
| `0x1B00`～`0x1B84` | 保留 | 可写，34 个偏移（段 24：帧内预分析的分类表 `pre_intra_cla`） | 具名段 |
| `0x1C00`～`0x1CD4` | 保留 | 可写，54 个偏移（段 25：帧内 Sobel 代价的阈值与逐 QP 权重 `intra_*_sobel_*`） | 具名段 |

HEVC 在参数段少 H.264 的 10 个偏移、多 88 个：1341 − 10 + 88 = 1419；段数 29 + 1（段 18 拆成 `0x1700`～`0x170C` 与 `0x171C`～`0x1728` 两段）− 1（原段 20 `0x1740`～`0x1758` 并进保留）+ 2（`0x1B00`、`0x1C00` 两个新段）= 31。段内每个 4 字节偏移都可写；区段之外的偏移（含内核自管的 `0x000`、`0x010`、`0x014`、`0x020`、`0x024`、`0x028`、`0x02C`、`0x304`，与状态段 `0x4000` 起）两种格式都按 `VENC_WTAB_REJ_KERNEL`、种类 `not-writable` 拒绝。

### 8.2 地址表（两种格式共用）

地址表是基础段的 24 个地址寄存器（`0x280`～`0x2DC`）与 OSD 的 8 个（`0x3050`～`0x306C`），共 32 条，与 H.264 共用共享头的 `RkgVidValidVepu580Address`，不随格式变：两种格式的地址寄存器都在厂商公共结构的 `Vepu580BaseCommon` 与 `Vepu580OsdReg` 里。标了地址标志的条目只能落在表里，值另判两条：小于 `0xFFE00000`、不在本进程的预留区；地址表里的条目没标地址而值非 0 时，同样判这两条，写 0 表示这一路缓冲不用。

### 8.3 八步核对与原因码

`venc_wtab_check`、`venc_wtab_finish` 调共享头的 `RkgVidValidSubmit`（单元 3）：头五项、条目数（为 0 也拒）、对齐与范围、可写表（第 4 步按头里的格式号选 `0x100` 或 `0x101` 的一张）、重复、条目标志位、地址、整表齐备（本格式可写区段的每个偏移各一条，H.264 1341 条、HEVC 1419 条）。原因码 `VENC_WTAB_REJ_*` 与内核的 `RKG_VID_REJ_*` 同号，种类码 `not-writable`（6）与 `not-address`（7）也同号；`VENC_WTAB_REJ_FORMAT` 出参的 `Field` 在头里的格式号不收时是 `header.format`、`Value` 是格式号本身，整表齐备缺条目时是 `entry.full_table`、`Reg` 是首个缺的偏移、`Value` 是 `0xFFFFFFFF`。

### 8.4 按格式号的查表

四个查表函数 `venc_wtab_segment_count`、`venc_wtab_segment`、`venc_wtab_writable`、`venc_wtab_writable_count` 仍指 H.264 一张，签名不变（编码探针直接调它们）；带 `_fmt` 后缀的一组按格式号选表：`0x101` 选 HEVC 一张，其余选 H.264 一张，与内核可写回调（共享头的 `RkgVidValidWrVepu580`）同一选法。全覆盖判定 `venc_wtab_complete` 按写表头里的格式号选表，对覆盖 HEVC 全部 1419 个偏移的一份写表返回 1、缺第一个偏移时在 `Missing` 给出该偏移。

## 9. 调优段（`venc_h265_tune_wtab`）

每一帧在每帧写表之后调 `venc_h265_tune_wtab`，把调优段的七段追加到同一张写表：码率段的预分析部分（`0x1040`～`0x10E0`）、参数（`0x1700`～`0x19CC`）、帧内预分析（`0x1B00`～`0x1CD4`）、RDO（`0x2000`～`0x21E4`）、缩放（`0x2200`～`0x2C98`）与 OSD（`0x3000`～`0x304C`、`0x3080`～`0x347C`）。条目从 `Priv->Count` 之后按偏移升序追加，段内的保留偏移与不属于调优段的偏移（码率段的 `0x1000`～`0x103C`、OSD 的八个地址 `0x3050`～`0x306C`）跳过不写；条目共 1321 条。

### 9.1 输入、原因码与分工

入参是 `VENC_H265_FRAME`（本层只用 `FrameType` 与 `Qp` 两项；其余字段由每帧写表的后续部分使用）与 `VENC_WTAB_PRIV`（`venc_wtab_init` 用格式号 `VENC_WTAB_FMT_H265E` 初始化）。IDR 帧按 I 片取值，P 帧按 P 片。原因码：`VENC_H265_TUNE_OK`（0）、`REJ_INPUT`（1，`In` 或 `Priv` 为空，字段 `frame`、`priv`）、`REJ_TYPE`（2，帧类型不是 IDR 或 P，字段 `frame.type`）、`REJ_QP`（3，QP 大于 51，字段 `qp`）、`REJ_BUFFER`（4，写表已满，字段 `table`、值为当时的条目数）；短名函数 `venc_h265_tune_reason_name`。

与每帧写表其它部分的分工：控制段与基础段、OSD 的八个地址归每帧写表层；码率段的 QP 调整、偏差阈值与 ROI（`0x1000`～`0x103C`）在固定 QP 时由每帧写表层按本帧的 QP 写（开了 ROI 时八个区的上下限取 `VENC_ROI` 的两个值，见第 13.4 节），接上码率控制后由码率出参给出；调优段写其余全部可写偏移。每帧写表与调优段两段合计覆盖 HEVC 可写表的 1419 个偏移；全覆盖由入口层核。

### 9.2 数值表（`venc_tables_data.c`）

七张表由 `venc_tables_import.py` 从 MPP 的 Apache-2.0 文件生成，生成的 `.c` 保留 MPP 的版权行与许可声明；`--check` 开关核对生成的数据与提交的文件相同。脚本对每张表核首末项与落点，来源改了就报错：

| 表（本库的取值函数） | MPP 的数组 | 出处 | 写进 |
|---|---|---|---|
| `venc_h265_scl_words`（678 字） | `vepu580_h265_scl_tab` | `hal_h265e_vepu580.c` 的 `vepu580_h265_scl_cfg` | 缩放段 `0x2200`～`0x2C94`，`0x2C98` 补 0 |
| `venc_h265_klut_weight`（24 字） | `klut_weight` | `vepu5xx_common.c`，`hal_h265e_v580_gen_regs` 整段拷 | `0x1084`～`0x10E0` |
| `venc_h265_lambda_satd`（52 项） | `lamd_satd_qp` | 同上（`vepu5xx_common.c`），`vepu580_h265_global_cfg_set` | `0x1800`～`0x18CC` |
| `venc_h265_lambda_mode`（52 项，按片类型） | `lamd_moda_qp`（I）、`lamd_modb_qp`（P） | 同上（`vepu5xx_common.c`） | `0x1900`～`0x19CC` |
| `venc_h265_aq_threshold`、`venc_h265_aq_step`（各 16 档） | `aq_thd_default`、`aq_qp_dealt_default` | `hal_h265e_vepu580.c`，按片类型选 `hw->aq_thrd_i/_p`，缺省两张同表 | `0x1044`～`0x1060`，步长按六位截断 |

缩放表的头 192 个字是六张 64 项的 16 位列表（帧内 Y、Cb、Cr 与帧间 Y、Cb、Cr），每项是正向量化的缩放值定点倒数 round_half_up(2^16/m)：反量化按 H.265 的式 8-309（d = 系数 × m × levelScale[qP%6] << (qP/6)，第 179 页），正量化取它的倒数；m 是规范 7.4.5 节的缺省缩放列表（第 94 页的两张表：4×4 全 16 的一张与 8×8 起的 scan 序一张），经 6.5.3 节的右上斜 scan（第 29～30 页）与式 7-45 映射到栅格（16×16 按 2×2、32×32 按 4×4 上采样，DC 由 `scaling_list_dc_coef_minus8 + 8` 给出）。逐项推导核对（tmp 的 `hevc_scl_ref.py`，脚本不入库）与 MPP 逐值一致（384 项无一差异）：MPP 的表就是规范的缺省列表，整表照 MPP 原样导入。其后的字（`0x2300`～`0x2C94`）是 16×16 与 32×32 的正反量化数据，16 位项与字节混排，打包次序无资料，与 H.264 缩放段的字节部分一样整段原样导入。

### 9.3 各段的取值（`vepu580_h265_global_cfg_set` 加调优补丁后的最终值）

取值的来由是厂商驱动的每帧最终值：先按 `hal_h265e_vepu580.c` 的五个设置函数（`vepu580_h265_sobel_cfg`、`vepu580_h265_rdo_cfg`、`vepu580_h265_rdo_bias_cfg`、`vepu580_h265_scl_cfg`、`vepu580_h265_global_cfg_set`），再按 `hal_h265e_vepu580_tune.c` 的 `vepu580_h265e_tune_reg_patch` 每帧最后无条件覆盖。补丁按场景标志（场景模式 ×2 + 当前帧运动标志）选权重表的一行：缺省场景（非 IPC）且静止内容时场景标志 2、运动标志 0，本库固定取这一组。按这个口径写出的值：

- 码率段的预分析部分：活动度的模式 0、阈值 25（`0x1040`）；AQ 的十六档阈值与步长两片同值，步长按六位补码（`0x1044`～`0x1060`）；模式判决的 SAD 阈值补丁后 7、15、25（`0x1070`），活动度阈值 4、9、15（`0x1074`）；色度 KLUT 的偏移 gen 按片类型写 0 与 3，补丁按场景覆盖成 0（`0x1080`），二十四笔权重整段（`0x1084`～`0x10E0`）。
- 参数段：32 与 16 变换块的帧内代价阈值 2、6、16、36（`0x1700`～`0x170C`）；帧内代价的权重补丁行 20、19、18、17、19、21、22、16（两级相同，`0x171C`～`0x1728`；这一行的第 8 个值 16 落在 `0x1720`、`0x1728` 的第四字节）；量化偏置补丁后 I 片 128、P 片 85（`0x1730`）；运动搜索的 SQI：配置（候选清零、候选三个）、粗搜索 MVD 阈值 32、80、128，粗搜索倍率补丁后 4、8、24、24，细搜索 SAD 阈值补丁后 0 与 MVD 阈值 3、8，细搜索倍率补丁后 4、32、128，三档块的 SAD 阈值补丁后 0、0、移动 λ 1（`0x1760`～`0x177C`）；帧内预测的逐 QP 权重 52 字（`0x1800`～`0x18CC`）；RDO 的逐 QP 权重 52 字按片类型（`0x1900`～`0x19CC`）。
- 帧内预分析：17 类的模式序号（每类两字、十个六位），前九类照 `vepu580_h265_sobel_cfg`，cla9～16 全 0（`0x1B00`～`0x1B84`）；Sobel 的阈值 64、200（16 块，`0x1C00`）与 64、400、8、100、100（32 块，`0x1C84`～`0x1C8C`），逐 QP 权重补丁后 A、C 全 16，B、D 全 0，E 的低半 20000、高半 0（`0x1C04`～`0x1CD4`）。
- RDO 段：分割与涂抹的开关打开（`0x2000`）；十一块自适应判决（64/32/16/8 四档乘帧内、帧间、跳过三类，每块 10 个字）：CIME 阈值帧内 24、48、64，帧间 32、144、300，跳过 1、2、4、6，方差阈值四组 31、400，权重取补丁场景标志 2 的一行（`0x2004`～`0x21B8`）；64 与 32 块的切分阈值 160、96、30、0、1 与减一的 4、11（32 块 2、3）（`0x21BC`～`0x21C8`）；切分与涂抹的倍率 22、22、6（`0x21CC`）；16 块涂抹的 SAD 阈值 64、32、36、64（`0x21D0`、`0x21D4`）；两档帧内预分析的方差 9、4、模式数 5、权重 31、30（`0x21D8`～`0x21E4`）。
- 缩放段与 OSD：见 9.2；OSD 不叠加，反色、八个区域的位置与 256 色调色板都写 0（`0x3000`～`0x304C`、`0x3080`～`0x347C`）。

### 9.4 原因码的短名与出参

`venc_h265_tune_reason_name` 返回 `OK`、`INPUT`、`TYPE`、`QP`、`BUFFER`；未知码返回 `"?"`。出参 `VENC_H265_TUNE_ERROR` 的三个字段（`Code`、`Field`、`Value`）与各拒绝路径的对应见 9.1；通过时三者清零。

## 10. 每帧的控制段与基础段（`venc_h265_frame_wtab`）

一帧一张表：先调本节的 `venc_h265_frame_wtab` 写控制段与基础段、码率段的固定 QP 取值与 OSD 的八个地址，再调第 9 节的调优段，两段合计恰好覆盖 HEVC 可写表的 1419 个偏移，条目数与全覆盖由入口层核。条目从 `Priv->Count` 之后按偏移升序追加，不写 `0x304`（双核握手由内核管）；排序、核对与提交由调用方做。

| 段 | 条数 | 偏移 | 来源 |
|---|---|---|---|
| 控制段 | 12 | `0x0030`～`0x005C` | 与 H.264 共用一份写法（`venc_common_frame.c`，两种格式同一函数） |
| 地址 | 24 | `0x0280`～`0x02DC` | 第 8.2 节的地址表两种格式共用；各笔的取值见 10.1，出自 MPP 的 `vepu580_h265_set_hw_address` |
| 基础段 | 39 | `0x0300`～`0x03F4` 中的具名偏移 | MPP 的 `hal_h265e_v580_gen_regs`、`vepu580_h265_set_pp_regs`、`vepu580_h265_set_slice_regs`、`vepu580_h265_set_ref_regs`、`vepu580_h265_set_me_regs`，`0x378` 另照提交前的 `vepu580_h265_set_me_ram` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2765-2855] |
| 码率段固定 QP | 15 | `0x1000`～`0x103C` | MPP 的 `vepu580_h265_set_rc_regs`：FIXQP 的分支只写 QP 上下限，调整量、偏差阈值与 ROI 的 QP 缺省都出自 `rc_cfg->quality_min` / `quality_max` 在固定 QP 时等于帧 QP [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1917-2006] |
| OSD 的八个地址 | 8 | `0x3050`～`0x306C` | 不叠加，按普通值 0 写（与 H.264 相同） |
| 合计 | 98 | | 加调优段 1321 条 = 1419 |

### 10.1 各段的取值

| 偏移 | 条数 | 取值 | 说明 |
|---|---|---|---|
| `0x0030` | 1 | `0x08007000` | 与 H.264 相同：BS 写通道的端序 7、AFBC 块大小 1 |
| `0x0034` | 1 | `0x00000080` | 与 H.264 相同：读通道未完成事务的判定位（MPP 的 HEVC 只在 P 帧写这一位，共用后两帧都写，见 design.md 的设计选择表） |
| `0x0038` | 1 | 时限毫秒数 × 2320 | 看门狗四档的像素数按编码宽高（布局的 `CodedW`、`CodedH`，8 对齐）计，档位与 H.264 相同的 50、100、200、400 毫秒 |
| `0x003C`～`0x0050`、`0x0058`、`0x005C` | 8 | 0 | QoS 的开关、周期与三个阈值、空闲检测、RDO 门控与核号 |
| `0x0054` | 1 | `0x00000007` | 功能使能：时钟开、内部复位撤销、完成时更新运动矢量预测 |
| `0x0280`～`0x02A8` | 11 | 见第 1.3 与第 7 节 | 输入三个（第二、三笔是色度起点）、重建写的头与体、参考读的头与体、同位运动矢量的写与读、缩略帧写与读；体是头加 FBC 头长度；IDR 帧三路读都指本帧 |
| `0x02AC` | 1 | 0 | 运动搜索信息不用（`mei_stor` 0），按普通值写 0 |
| `0x02B0`～`0x02BC` | 4 | 码流缓冲 | 上界 = 起点 + 容量 − 1；写起点 = 起点 + `HeaderLen`（IDR 帧的参数集长度） |
| `0x02C0`～`0x02DC` | 8 | 0（普通值）；`0x02C8`、`0x02CC` 在开 ROI 时写地址 | 环路滤波与外部行缓冲的地址不用（本库不做 tile，宽不超过 4096）；ROI 的两块配置块见第 13.4 节 |
| `0x0300` | 1 | `enc_stnd` 1、`cur_frm_ref` 1、`roi_en`、`bs_scp` 1、`pic_qp` = QP、`num_pic_tot_cur` P 帧 1、`log2_ctu_num` = ceil(log2(CTU 数)) | 语法号 HEVC；一帧不超过一个 CTU 时 log2 为 0；开 ROI 时 `roi_en` 置 1 |
| `0x0310`、`0x0314` | 2 | 见第 7 节 | 尺寸按编码宽高 `CodedW`、`CodedH`，填充是编码宽高与配置宽高之差 |
| `0x0318` | 1 | `src_cfmt` 6、`src_range` 1、`out_fmt` 1 | NV12 输入、有限范围、输出带色度 |
| `0x031C`～`0x0328`、`0x0330` | 5 | 0 | 颜色转换的三组系数与偏移、图片偏移：NV12 输入时不参与运算 |
| `0x032C` | 1 | `txa_en` 1 | 输入处理照厂商 gen 的写值 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2799-2802]；这一位的语义无资料，H.264 一侧写 0 |
| `0x0334`、`0x0338` | 2 | 亮度与色度行距 | |
| `0x0350`～`0x0358` | 3 | 0 / QP 的上下限 / 0 | 固定 QP：开关与 AQ 不开，QP 上下限都是本帧 QP，目标位数 0 |
| `0x0360`～`0x0368` | 3 | 0 | 片切分关闭：一帧一片 |
| `0x0370` | 1 | 粗搜索范围、细搜索 7 × 5、帧号差 1 | 见 10.2 |
| `0x0374` | 1 | P 帧预测范围 5 × 5、I 帧 0；候选 2；TMVP 两位 0 | 矢量上限不开 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2409-2415] |
| `0x0378` | 1 | 粗搜索缓存的划分 | 见 10.2 |
| `0x0380`、`0x0390` | 2 | 全局运动矢量 0；ROI 的使能在开 ROI 时 bit0 置 1，其余 0 | |
| `0x03A0` | 1 | 色度单独处理 1、帧间开关 0x06db、帧内 0xf、上下文自适应 1；长期参考与缩放列表 0 | RDO 配置照 gen 的写值 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2810-2823] |
| `0x03A4` | 1 | 0 | 帧内代价阈值：HEVC 的取值在参数段（9.3），这里保持 0 |
| `0x03B0` | 1 | IDR 19、P 1 | NAL 类型 IDR_W_RADL、TRAIL_R |
| `0x03B4`、`0x03B8` | 2 | 由参数集计算 | 见第 6 节；与码流开头的 VPS、SPS、PPS 同源 |
| `0x03BC` | 1 | I 帧 `0x00015C0D`、P 帧 `0x0000D80D` | 见正文 |
| `0x03C0` | 1 | QP 字段 = 本帧 QP，其余 0 | 去块关闭位、两个偏移与覆盖位与 PPS 相同（0）；合并候选上限 2；同位参考来自 L0 |
| `0x03C4` | 1 | POC mod 65536 | 片头扩展长度 0；`log2_max_pic_order_cnt_lsb` 是 16，回绕在 65536 |
| `0x03C8`～`0x03DC` | 6 | P 帧的 `0x3CC` = `0x21`，其余 0 | SPS 不带短期参考集：短期标志 0，P 帧的一个负向参考（使用位 1、张数 1、POC 差减一 0）由硬件按这六笔直接写在片头；IDR 全 0 |
| `0x03F0`、`0x03F4` | 2 | 0 | 不用 tile |
| `0x1000`、`0x1004` | 2 | 0 | 九个 QP 调整量 |
| `0x1008`～`0x1028` | 9 | 0 | 九个偏差阈值 |
| `0x1030`～`0x103C` | 4 | 每对 QP 上下限取本帧 QP（开 ROI 时取 `VENC_ROI` 的两个上下限），模式只有开 ROI 时为 1 | 八个 ROI 区；MPP 的缺省在 `qpmin_map` / `qpmax_map` 未配置时取码率的 QP 上下限，固定 QP 时两者都是帧 QP |
| `0x3050`～`0x306C` | 8 | 0（普通值） | OSD 的八个地址不用 |

`0x03BC` 的两个值：CABAC 初始化（bit0，照 MPP 缺省的 cabac_init_flag 1）、两个合并候选方向（bit2、bit3，照 MPP 缺省）、SAO 的两路（bit11、bit12）、输出标志（bit14）与片类型（bit15～16，I 片 2、P 片 1）两帧相同；参考号的覆盖位（bit10）I 帧 1、P 帧 0——照 MPP 的算法，它把片头的参考号与 PPS 的缺省值 1 比较：I 片没有参考集取 0、不等写 1，P 片取 1、相等写 0 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_syntax.c:172-176]。`0x03C0` 的 QP 字段是本帧的 QP，硬件按它减 PPS 的 26 写出片头的 slice_qp_delta（QP 30 时是 4）。

### 10.2 运动搜索

粗搜索的窗口 384 × 256 像素起步（厂商 cime_w 11、cime_h 7 各加一乘 32）：宽不小于窗口加 60 像素且大于 352、高不小于窗口加 60 且大于 288 时保持原窗口，否则把窗口收缩到图像的一半再对折；之后正负两个方向按 4 像素块取对称的较小者，寄存器按 32 像素一块写。1920×1080、1280×720、1918×1078 与 4096×2304 都是 11 × 7 块；176×144 收缩到 2 × 2。细搜索固定 7 × 5，帧号差写 1。算式取自 MPP 的 `vepu580_h265_set_me_regs` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2359-2413]。

`0x378` 写厂商提交前重算的最终值（`hal_h265e_v580_start` 调 `vepu580_h265_set_me_ram`，覆盖 `set_me_regs` 写的 RAM 高度与宽度并补上行缓冲宽度）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:283-374][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2950]。全局运动矢量为 0、不开 tile 时：

- 行缓冲宽度 `cme_linebuf_w`（bit18～26）是编码宽按 64 向上取整的 CTU 列数。
- 搜索窗口的宽（16 像素列）= (2 × 范围 + 15 + 补齐到 16 的余量) / 16 + 1，范围是 `cme_srch_h` × 4；窗口的高（4 像素行）= (2 × 范围 + 3 + 补齐到 4 的余量) / 4 + 4，范围是 `cme_srch_v` × 4。窗口宽超过行缓冲宽度时取行缓冲宽度。
- RAM 高度 `cme_rama_h`（bit11～15）从 4 起，每次加 4，直到不小于窗口的高按 4 对齐的值，或"已放下的行 × 行缓冲宽度 × 4 + 余下的窗口行 × 4 × 窗口宽"不再小于 2464；窗口的高恰为 4 时再加 4；超出 2464 时退回一档。
- RAM 宽度 `cme_rama_max`（bit0～10）=（RAM 高度 − 4）/ 4 × 行缓冲宽度 + 窗口宽。
- L2 标记 `cach_l2_tag`（bit16～17）由 `set_me_regs` 按 64 对齐的宽分四档：512 及以下 0、1024 及以下 1、2048 及以下 2、其余 3 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2446-2457]。

| 尺寸 | 粗搜索范围 | RAM 宽度 | RAM 高度 | L2 标记 | 行缓冲宽度 | `0x378` |
|---|---|---|---|---|---|---|
| 176×144 | 2 × 2 | 6 | 8 | 0 | 3 | `0x000C4006` |
| 1280×720 | 11 × 7 | 87 | 20 | 2 | 20 | `0x0052A057` |
| 1920×1080、1918×1078 | 11 × 7 | 127 | 20 | 2 | 30 | `0x007AA07F` |
| 4096×2304 | 11 × 7 | 135 | 12 | 3 | 64 | `0x01036087` |

行缓冲宽度写 0 时硬件的粗搜索装不进参考帧的行，P 帧的帧间预测失效、结果随缓存里的残留数据变化 [推断]。

### 10.3 输入、原因码与出参

入参是 `VENC_H265_FRAME` 的全部字段（调优段只用其中两项，见 9.1）：布局与参数集给出尺寸、行距、FBC 头长度与两个语法寄存器，POC 与重建帧编号给出片头与三路读的地址，`HeaderLen` 是 IDR 帧已写在码流开头的参数集字节数，`Rc` 是码率段的取值（见第 11.6 节；为空时按固定 QP 写）。原因码：`VENC_H265_FRAME_OK`（0）、`REJ_INPUT`（1，`In`、`Priv`、`In->Layout` 或 `In->Ps` 为空，字段 `frame`、`priv`、`layout`、`ps`）、`REJ_TYPE`（2，帧类型不是 IDR 或 P，字段 `frame.type`）、`REJ_QP`（3，QP 大于 51，或码率出参的帧 QP 与本帧不同，字段 `qp`、`rc.pic_qp`）、`REJ_RECN`（4，重建帧编号不是 0 或 1，字段 `recn.index`）、`REJ_STREAM`（5，码流容量为 0 或上界越过 4 GiB，字段 `stream.cap`）、`REJ_ADDRESS`（6，重建帧地址加 FBC 头长度或码流写起点越过 4 GiB，字段 `recn.write`、`recn.read`、`stream.start`）、`REJ_BUFFER`（7，写表已满，字段 `table`、值为当时的条目数）；短名函数 `venc_h265_frame_reason_name` 返回 `OK`、`INPUT`、`TYPE`、`QP`、`RECN`、`STREAM`、`ADDRESS`、`BUFFER`，未知码返回 `"?"`。

控制段由两种格式共用的内部函数写：`venc_common_frame.h` 声明、`venc_common_frame.c` 实现，不进 `venc_wtab.h`、不对外（编码探针直接编译库源文件，见不到它）；写表满时本层换成 `REJ_BUFFER`。

## 11. 每帧的入口与结果

### 11.1 入口

`venc_h265_build(const VENC_H265_ENCODE *In, VENC_H265_OUT *Out, VENC_H265_BUILD_ERROR *Err)` 每帧调用一次，实现与 H.264 的入口同一结构（`venc_h264_build`）。

入参（`VENC_H265_ENCODE`）：

| 字段 | 内容 |
|---|---|
| `Width`、`Height`、`Profile`、`LevelMin` | 配置；布局与参数集都由它算，`LevelMin` 为 0 时 level 只按尺寸取 |
| `FrameType` | `VENC_H265_FRAME_IDR` 或 `VENC_H265_FRAME_P` |
| `Qp` | 本帧的 QP（0～51）；有码率出参时不看，取码率决定的帧 QP |
| `Seq` | 调用方保存的序列状态，见 11.3 |
| `SrcLuma`、`SrcChroma`、`SrcStride` | NV12 输入的亮度起点、色度起点与亮度行距 |
| `Recn[2]`、`Thumb[2]`、`Cmv[2]` | 两份重建帧、两份缩略帧与两份同位运动矢量缓冲的起点 |
| `Stream`、`StreamCpu`、`StreamCap` | 码流缓冲的 GPU 地址、可写的 CPU 指针与容量 |
| `ResvStart`、`ResvSize` | 本进程的预留区，传给本地核对 |
| `Layout`、`Ps`、`Priv` | 库写出布局、参数集与写表的存储，都由调用方分配 |
| `Rc` | 码率控制的决定（`venc_rc_frame_start` 的出参）；为空时按固定 QP，见 11.6 |

出参（`VENC_H265_OUT`）：`HeaderLen`（IDR 帧写出的参数集字节数——VPS、SPS 与 PPS 合计，P 帧 0）、`FrameBytes`（结果判定通过后才有意义）、`EntryCount`（写表条数，通过时为 1419）、`AddressCount`（带地址标志的条数，本帧 15）、`MaxPocLsb`（65536，结果判定推进序列状态用）、`Slice`（本帧的片头字段：NAL 类型、片类型、POC 低位、QP 与 slice_qp_delta，供探针把码流解析回来比较）。

入口的顺序：入参检查 → 帧类型、QP、序列状态（重建帧号、`HaveIdr`、POC） → 布局 → 参数集 → 码率段的取值 → 码流容量与指针 → 控制段与基础段 → 调优段 → 排序与本地核对 → 核对全覆盖 → 写参数集。

- IDR 帧写进片头的 POC 是 0，入参的不看。
- P 帧要求 `Seq.HaveIdr` 为 1，否则按"序列里还没有通过判定的 IDR"拒绝（字段 `seq.have_idr`）；POC 要小于 65536（`log2_max_pic_order_cnt_lsb` 是 16），回绕到 0 之后仍然可以编 P 帧。
- 参数集先写进本地缓冲，写表通过核对之后才拷进码流缓冲，被拒时码流缓冲不动。176×144 的三个 NAL 合计 70 字节（第 5.4 节的表）。
- 写表通过时 1419 条正好覆盖 HEVC 可写表的 31 段全部偏移（`venc_wtab_complete` 返回 1，给探针的交接：`-dump` 的 HEVC 段条目数是 1419，1920×1080 的 `0x3B4` 是 `0x001C0001`、`0x3B8` 是 `0x00222D40`）。本地核对通过之后再核对全覆盖：有可写偏移没写时按 `TABLE` 拒绝，`Err.Field` 是 `table.missing`、`Err.Value` 是条目数、`Err.Inner` 是 `0xFFFFFFFF`（本地核对本身通过）、`Err.Detail` 是缺的第一个偏移。

### 11.2 结果

`venc_h265_finish(const VENC_H265_STATUS *Status, VENC_H265_OUT *Out, VENC_H265_SEQ *Seq, VENC_H265_FINISH_ERROR *Err)` 在作业完成之后调用，判定次序与 H.264 相同（同一组状态寄存器）。`VENC_H265_STATUS` 是内核读回的三个状态寄存器与本帧的容量：`Status`（`0x02C`）、`StreamBytes`（`0x4000`）、`WritePtr`（`0x402C`）、`StreamCap`。

| 次序 | 条件 | 结果 |
|---|---|---|
| 1 | `0x02C` 没有 bit0 | `INCOMPLETE`：没有完成过一帧 |
| 2 | `0x02C` 的 bit4～bit9 任一为 1 | `ERROR`：错误位在 `Err.Bits` 里 |
| 3 | `0x4000` 为 0 | `LENGTH_ZERO`：没有写出码流 |
| 4 | 参数集长度加 `0x4000` 超过容量 | `LENGTH_MAX`：`Err.Value` 是 `0x4000`、`Err.Limit` 是容量 |
| 5 | `0x402C` 的 bit0 为 1 | `OVERFLOW`：码流写指针溢出 |
| 6 | 以上都不成立 | 通过：`Out->FrameBytes` = 参数集长度 + `0x4000`，推进序列状态 |

- bit0 先于错误位：安全清除完成的 bit2 会与错误位一起出现，没有 bit0 就没有完成过一帧。
- `Out` 的 `MaxPocLsb` 为 0（不是入口通过后的出参）时按 `INPUT` 拒绝，字段 `out.max_poc_lsb`。
- 状态寄存器各位的含义见 H.264 接口的同一节（[h264-regs/reference.md](../h264-regs/reference.md) 第 5.2 节）与[中断的设计](../../platform/interrupts/design.md)：错误位取 bit4～bit9，`0x402C` 的 bit0 是码流写指针溢出。

### 11.3 序列状态

`VENC_H265_SEQ` 由调用方在两帧之间保存，三项：`Poc`、`RecnIndex`、`HaveIdr`。第一帧的取值全是 0；`HaveIdr` 为 0 时只能编 IDR。

结果判定通过时推进：

- `RecnIndex` 取反：下一帧写另一份重建帧。
- IDR 帧之后是第一帧 P：POC 1，`HaveIdr` 置 1。
- P 帧：POC 加一，按出参的 `MaxPocLsb`（65536）取模——`sli_poc_lsb` 从 65535 回绕到 0。
- 不通过时序列状态不动，调用方可以用同一份状态重试同一帧。

### 11.4 入口的原因码

| 码 | 名字 | 条件 | `Err.Field` | `Err.Inner` |
|---|---|---|---|---|
| 0 | `OK` | 通过 | — | 0 |
| 1 | `INPUT` | 入参的指针为空 | `encode`、`out`、`layout`、`ps`、`priv` | 0 |
| 2 | `LAYOUT` | 布局拒绝 | 布局的字段名 | 布局的原因码 |
| 3 | `PS` | 参数集拒绝 | 参数集的字段名 | 参数集的原因码 |
| 4 | `TYPE` | 帧类型不是 IDR 或 P | `frame.type` | 0 |
| 5 | `QP` | QP 大于 51（码率出参的字段是 `rc.qp`） | `qp`、`rc.qp` | 0 |
| 6 | `SEQ` | P 帧之前没有通过判定的 IDR，或序列状态越界 | `seq.have_idr`、`seq.poc`、`seq.recn` | 0 |
| 7 | `STREAM_MIN` | 码流容量小于布局的最小值 | `stream.cap` | 0 |
| 8 | `STREAM_HDR` | IDR 帧没有可写的 CPU 指针 | `stream.cpu` | 0 |
| 9 | `FRAME` | 控制段与基础段的入参检查 | 该层的字段名 | 该层的原因码 |
| 10 | `TABLE` | 写表本地核对未通过，或有可写偏移没写 | 核对的字段名；没写时是 `table.missing` | `venc_wtab` 的原因码；没写时是 `0xFFFFFFFF` |
| 11 | `RC` | 码率出参与本帧不符，或码率段的取值被拒 | 码率的字段名 | `venc_rc.h` 的原因码 |

`Err.Detail` 是写表核对失败时的寄存器偏移（没写时是缺的第一个偏移），其余为 0；条目数与取值在 `Err.Value`。

### 11.5 结果判定的原因码

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `INPUT` | 入参的指针为空，或 `Out` 不是入口通过后的出参 | `status`、`out`、`seq`、`out.max_poc_lsb` |
| 2 | `INCOMPLETE` | `0x02C` 没有 bit0 | `status.reg`（`Err.Value` 是读数） |
| 3 | `ERROR` | `0x02C` 有错误位 | `status.reg`（`Err.Bits` 是错误位） |
| 4 | `LENGTH_ZERO` | `0x4000` 为 0 | `status.length` |
| 5 | `LENGTH_MAX` | 参数集长度加 `0x4000` 超过容量 | `status.length`（`Err.Limit` 是容量） |
| 6 | `OVERFLOW` | `0x402C` 的 bit0 为 1 | `status.writeptr` |

### 11.6 码率接入

码率控制（[码率控制](../rate-control/README.md)）的接入与 H.264 相同的写法，两处取值不同：

- 入参的 `Rc` 是 `venc_rc_frame_start` 的出参：帧 QP 取 `Rc->Qp`（`In->Qp` 不看），帧类型须与 `FrameType` 相同；码率段的 15 条按 `venc_rc_hw_params_h265` 与布局的 CTU 数写（块是 64×64 的编码树单元，六处取值差异见码率控制的 `reference.md`）。`Rc` 为空时与不开码率控制的写法逐字节相同。
- `venc_h265_rc_result(const VENC_H265_OUT *Out, const VENC_H265_LAYOUT *Layout, uint32_t QpSum, VENC_RC_RESULT *Res, VENC_H265_FINISH_ERROR *Err)` 把一帧的结果换成 `venc_rc_frame_end` 的入参：位数是 `Out->FrameBytes` 乘 8，QP 和是内核读回的 `0x400C` 原样传入，块数是编码尺寸里的 8×8 块数 `(CodedW / 8) × (CodedH / 8)`（1920×1080 与 1918×1078 是 240 × 135 = 32400，176×144 是 396，1280×720 是 14400，4096×2304 是 147456），与 H.264 的 16×16 宏块数不同——这是结果里平均 QP 的除数。硬件的 QP 和只累加编码尺寸里的块（开发板实测 1920×1080 固定 QP 10 时 QP 和 324000）；MPP 的 `vepu580_h265_set_feedback` 除以 CTU 数乘 64（`mb8_num`，1920×1080 是 32640）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3051-3052]，本库不照它。`Out` 须是 `venc_h265_finish` 通过后的出参（`FrameBytes` 非 0）。

## 12. 外部参数集入口

编码组件的调用方把参数集写在码流缓冲的开头时用这组入口：库只写片的 NAL，不写参数集字节，也不推进序列状态。D3D12 视频编码规定宿主按 API 的载荷写出整条码流，包括 VPS、SPS、PPS 等 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50]。

调用次序：`venc_h265_ext_ps`（配置一次，或每帧一次，结果只取决于入参）→ `venc_h265_build_ext`（每帧一次，作业之前）→ `venc_h265_finish_ext`（每帧一次，作业完成之后）。`venc_h265_rc_result` 的结果换算照用，入参是 `venc_h265_finish_ext` 通过后的出参。

### 12.1 参数集的字段

`venc_h265_ext_ps(const VENC_H265_EXT_PS *Ext, uint32_t Width, uint32_t Height, VENC_H265_PS *Ps, VENC_H265_EXT_ERROR *Err)` 先取 `venc_h265_ps_init` 的缺省字段（宽高、裁剪、level 与硬件固定的九项都由它算），再按调用方给的字段替换，并核对范围。

| 字段 | 范围 | 写到哪里 |
|---|---|---|
| `Profile` | `general_profile_idc`，只收 1（Main） | SPS 的 `profile_tier_level` |
| `CodedWidth`、`CodedHeight` | 必须等于库按 8 对齐的编码宽高 | SPS 的 `pic_width_in_luma_samples`、`pic_height_in_luma_samples`（只核相等） |
| `Log2MaxPocLsbMinus4` | 0～12 | SPS 与 `0x3B4`；片头 POC 低位的位宽 |
| `SaoEnabled` | 0 或 1 | SPS 与 `0x3B4`；片头 SAO 的两路（`0x3BC`） |
| `LoopFilterAcrossSlices` | 0 或 1 | PPS 与 `0x3B8`；片头 `0x3C0` 的跨片环路滤波位 |
| `SliceChromaQpOffsetsPresent` | 0 或 1 | PPS 与 `0x3B8`；为 1 时片头带两个 `se(v)`，都写 0 |
| `ListsModificationPresent` | 0 或 1 | PPS 与 `0x3B8` |
| `StrongIntraSmoothing` | 0 或 1 | SPS 与 `0x3B4` |
| `AmpEnabled` | 0 或 1 | 只写进 SPS 的 `amp_enabled_flag`，不进寄存器：VEPU580 的帧间 CU 只用 `PART_2Nx2N`（每个 CTU 85 个 PU，即每个 CU 一个 PU [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt 第 5.6.8.3.1 节 ROI_FMV_STRUCT]），它的 `part_mode` 码字在两种取值下都是 "1"（H.265 表 9-45），码流相同 |
| `Log2MinCbMinus3`、`Log2DiffMaxMinCb`、`Log2MinTbMinus2`、`Log2DiffMaxMinTb` | 只收 0、3、0、3 | SPS 的 CU、TU 尺寸（只核相等） |
| `MaxTrDepthInter`、`MaxTrDepthIntra` | 只收 `VENC_H265_MAX_TR_DEPTH`（0） | SPS 的两个变换层次深度（只核相等） |
| `LongTermRefsPresent`、`TransformSkip`、`ConstrainedIntraPred` | 只收 0 | SPS 与 PPS 的同名标志（只核相等） |
| `PpsId` | 0～63 | PPS 的 `pps_pic_parameter_set_id` 与 `0x3BC` 的 PPS 号 |

填出的 `Ps` 里 `VpsLen`、`SpsLen` 与 `PpsLen` 是 0（本入口不写参数集字节）；`LevelIdc` 取 `venc_h265_level_for_size` 的结果；编码宽高与裁剪四项照 4 节的算法从 `Width`、`Height` 算（按最小 CU 的 8 对齐，裁剪只有右与下两项）；其余字段与缺省值相同。

编码宽高只比较、不改布局：布局定的是硬件的尺寸，宿主的 SPS 必须与它一致。宿主的 SPS 写的是 `align(宽, 子区域块)` 的值 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2688-2777]，VEPU580 按 8 对齐编；两者不等时边界上的 CU 划分不同，码流按错误的尺寸解。

两个变换层次深度的唯一取值由头文件的 `VENC_H265_MAX_TR_DEPTH` 定：`venc_h265_ps_init` 的两处赋值与这里的相等核对都取它。厂商驱动写出的深度是 0，VEPU580 的 `0x3B4`、`0x3B8` 里没有这一项，片数据按 SPS 的深度编；深度写大而硬件按 0 编时 `split_transform_flag` 的有无对不上，码流不可解。查到硬件能编更深的层次之后只改这一处常量：`venc_h265_ps_init` 写出的深度与这里收下的值随之变，写表与码率段不按深度分支。

### 12.2 参数集的原因码

判定的次序就是表的次序。被拒时 `Ps` 全为 0。

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1～7 | `WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`PROFILE` | 配置检查，与布局、自写参数集同一套码 | `width`、`height`、`profile` |
| 8 | `CODED_SIZE` | `CodedWidth`、`CodedHeight` 与库按 8 对齐的尺寸不等 | `pic_width_in_luma_samples`、`pic_height_in_luma_samples` |
| 9 | `LOG2` | `Log2MaxPocLsbMinus4` 大于 12 | `log2_max_pic_order_cnt_lsb_minus4` |
| 10 | `FIXED` | 硬件固定的九项之一不是规定值 | 该字段的语法元素名 |
| 11 | `PPS_ID` | `PpsId` 大于 63 | `slice_pic_parameter_set_id` |
| 12 | `FLAG` | `SaoEnabled`、`LoopFilterAcrossSlices`、`SliceChromaQpOffsetsPresent`、`ListsModificationPresent`、`StrongIntraSmoothing`、`AmpEnabled` 任一大于 1 | 该字段的语法元素名 |

`Err.Value` 是该字段的取值。原因码的短名由 `venc_h265_ext_reason_name` 给出，0 与 1～7 与配置检查共用。

### 12.3 每帧的入口

`venc_h265_build_ext(const VENC_H265_ENCODE_EXT *In, VENC_H265_OUT *Out, VENC_H265_BUILD_ERROR *Err)` 每帧调用一次，写出的写表与自写参数集时同一份（1419 条、15 条带地址、全覆盖）。

| 字段 | 内容 |
|---|---|
| `Width`、`Height`、`SrcStride` | 配置；布局由它算 |
| `Ps`、`PsOut` | 调用方给的参数集字段、库填出的参数集，都由调用方分配 |
| `FrameType`、`NonRef` | `VENC_H265_FRAME_IDR` 或 `VENC_H265_FRAME_P`；`NonRef` 为 1 表示本帧不作参考（只有 P 帧可以，IDR 必然作参考） |
| `Qp` | 本帧的 QP（0～51） |
| `Poc` | 完整的 POC，写片头时按参数集的位宽取低位 |
| `RefPoc` | P 帧参考帧的完整 POC，用来算参考集的 `delta_poc_s0_minus1` |
| `RecnWrite`、`ThumbWrite`、`CmvWrite` | 本帧写的重建帧、缩略帧与同位运动矢量缓冲 |
| `RecnRef`、`ThumbRef`、`CmvRef` | 参考读的那三块（IDR 帧不看） |
| `Stream`、`StreamCap` | 码流缓冲的起点加本帧的起始偏移、容量 |
| `ResvStart`、`ResvSize` | 本进程的预留区，传给本地核对 |
| `Layout`、`Priv` | 布局与写表的存储，由调用方分配 |
| `Rc` | 码率控制的决定，可省；与 `venc_h265_build` 相同 |

出参：`HeaderLen` 恒为 0；`FrameBytes` 在结果判定通过后才有意义；`EntryCount`、`AddressCount` 与 `Slice` 与自写参数集时同一个意思；`MaxPocLsb` 是 `1 << (Log2MaxPocLsbMinus4 + 4)`（按调用方的参数集，自写参数集时是 65536）。

入口的顺序：入参的指针（`encode`、`out`、`layout`、`ps`、`ps_out`、`priv`）→ 布局 → 外部参数集（`PS`，内层码是 12.2 的码）→ 帧类型与 `NonRef` → QP 与码率出参 → POC 与参考帧的 POC → 码率段的取值 → 两层写表、排序与本地核对、全覆盖判定。原因码与 11.4 同一套。

- `Poc` 取低位写片头：`Poc mod 2^(Log2MaxPocLsbMinus4 + 4)`，大于模的值按回绕收下，不拒绝。POC 300、位宽 8 时写 44。
- P 帧的 `RefPoc` 必须小于 `Poc`，且差不超过 32768（7.4.8 的 `delta_poc_s0_minus1` 取 0～2^15−1），否则 `SEQ`、字段 `ref_poc`。片头参考集的 `delta_poc_s0_minus1` 是 `Poc − RefPoc − 1`；IDR 帧没有参考集，`RefPoc` 不看。
- 任一参考读的地址给 0 时按重建帧的编号取另一份（自写参数集时的取法）；IDR 帧的三路读都指本帧。
- 码流容量只要求非 0 且上界不越过 4 GiB，不按布局的 `StreamMin` 判：缓冲大小由宿主定，容量不够由硬件的溢出位报出。
- 不作参考的帧：`0x300` 的当前帧作参考位写 0，NAL 类型仍是 `TRAIL_R`（D3D12 规范把 P 帧写 `TRAIL_R` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3150-3155]）。
- 片头里随参数集变的字段按参数集写：SAO 的两路、PPS 号、跨片环路滤波；片级色度 QP 偏移项写 0。

### 12.4 每帧的结果

`venc_h265_finish_ext(const VENC_H265_STATUS *Status, VENC_H265_OUT *Out, VENC_H265_FINISH_ERROR *Err)` 的判定次序与原因码与 11.2、11.5 相同（没有 `seq` 一项）；通过时 `Out->FrameBytes` 是 `0x4000` 的读数，因为本入口的 `HeaderLen` 是 0。库不接收也不推进序列状态，POC 与重建帧由调用方逐帧给。

### 12.5 给调用方的三件事

- 参数集由宿主按 D3D12 规范第 6.0.1 节的期望值写出（`strong_intra_smoothing_enabled_flag` 0、`pps_slice_chroma_qp_offsets_present_flag` 1、`pps_loop_filter_across_slices_enabled_flag` 按配置标志、`lists_modification_present_flag` 无修改时 0、`cu_qp_delta_enabled_flag` 1、`diff_cu_qp_delta_depth` 0、`pic_init_qp_minus26` 0、两个色度 QP 偏移 0、`sps_temporal_mvp_enabled_flag` 0、`num_short_term_ref_pic_sets` 0）。本库只把同一份字段写进寄存器，字节由宿主写。
- 能力回答的 `SubregionBlockPixelsSize` 必须给 8：宿主的 SPS 按它对齐编码宽高，而 VEPU580 按 8 对齐编。给成 64 一类更大的值时，1080 高的编码高会变成 1088，本入口按 `CODED_SIZE` 拒绝。
- 本帧的 `Stream` 是缓冲地址加本帧的起始偏移（参数集之后）；`StreamCap` 是到缓冲末尾的字节数。库不写参数集，也就不检查参数集长度。
- 外部参数集的字段由 D3D12 的枚举换算而来（profile、level、tier、CU/TU 的尺寸、配置标志、编码宽高与 POC 位宽），换算表与拒绝见 [h264-regs/reference.md](../h264-regs/reference.md) 的"D3D12 编码枚举的换算"一节。

## 13. ROI 配置块

ROI 配置是编码核按每 16×16 块读的 QP 调整表，分基础块与 QP 块两块；这两块就是地址表里的 `0x02C8`（基础块）与 `0x02CC`（QP 块）指向的缓冲（见第 8.2 节）。`venc_roi_size(Codec, Width, Height, &Size, &Err)` 给出两块的大小，`venc_roi_build(Codec, Width, Height, Map, MapCount, Absolute, Base, BaseCap, Qp, QpCap, &Err)` 按图生成。图是每 16×16 块一个 `int8_t`，按行存，项数是图块列数乘行数；相对模式的取值 −51～51 是加在帧 QP 上的调整量，绝对模式的 0～51 是该块的最终 QP。

### 13.1 大小与下标

基础块按 CTU 排：CTU 列数是 `ceil(Width / 64)`、行数是 `ceil(Height / 64)`，每个 CTU 基础项 64 字节、QP 项 192 字节，QP 块按每 CTU 256 字节分配（多出的 64 字节不写）[参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:535-541][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1873-1876]。CTU 的地址是 `(CTU 行 × CTU 列数 + CTU 列) × 64`（基础块）与同一个下标乘 192（QP 块）。

| 尺寸 | CTU | 图块 | 基础块（字节） | QP 块（字节，按 256/CTU 分配） |
|---|---|---|---|---|
| 64×64 | 1×1 | 4×4 | 64 | 256 |
| 352×288 | 6×5 | 22×18 | 1,920 | 7,680 |
| 1280×720 | 20×12 | 80×45 | 15,360 | 61,440 |
| 1920×1080 | 30×17 | 120×68 | 32,640 | 130,560 |
| 4096×2304 | 64×36 | 256×144 | 147,456 | 589,824 |

CTU 内的 16 个 16×16 块按光栅序编号（`cnt = (y mod 4) × 4 + x mod 4`），换算成 z 序用 MPP 的两张表：16×16 块之间是 `{0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15}`，8×8 块之间是 64 项的一张 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:171-187]。1920×1080 的图块 (5, 6) 在 CTU 31、块内第 9 个 16×16 块、z 序 9，QP 项下标 73，字节偏移 6,098；(119, 67) 在 CTU 509、块内第 15 个、z 序 15，字节偏移 97,886 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:570-586]。

画面宽或高不是 64 的倍数时，最后一个 CTU 行或列里越出画面的 16×16 块取同列最后一行或同行最后一列的值，使 CTU 内的相等判定不因裁剪而强制分裂。

### 13.2 位表

基础块每 CTU 512 位，按单元取：`i` 为 0～63 时是 cu8、64～79 是 cu16、80～83 是 cu32、84 是 cu64。字段取自 MPP 的 `Vepu580RoiH265BsCfg` 与四个置位宏 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:83-98、357-422]：

| 位 | 字段 | 本库的取值 |
|---|---|---|
| `2i` | `force_inter` | 0 |
| `170 + 2i` | `force_intra` | 0 |
| `340 + i` | `force_split` | 见 13.3 |
| `425 + i` | `qp_adj` | 相对模式取值非 0 时 1，绝对模式恒 1 |
| 511 | `amv_en` | 0 |

QP 块每 CTU 96 项：下标 0～63 是 cu8（z 序）、64～79 是 cu16（z 序）、80～83 是 cu32、84 是 cu64。每项 16 位，字段与 H.264 相同 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:100-123]：

| 位 | 字段 | 取值 |
|---|---|---|
| 0～3 | 保留 | 0 |
| 4～7 | `qp_area_idx` | 0 |
| 8～14 | `qp_adj`，7 位补码 | 调整量或绝对 QP |
| 15 | `qp_adj_mode` | 0 相对、1 绝对 |

| 输入 | QP 项 |
|---|---|
| 相对 −10 | `0x7600` |
| 相对 +5 | `0x0500` |
| 相对 −51 | `0x4D00` |
| 相对 +51 | `0x3300` |
| 相对 0 | `0x0000` |
| 绝对 0 | `0x8000` |
| 绝对 30 | `0x9E00` |
| 绝对 51 | `0xB300` |

### 13.3 各层单元的写法

- 每个 cu16 的四个 cu8 子块写同一 QP 项、同一调整位。本库的图逐 16×16 可以各不相同，因此逐 cu16 写自己的项；MPP 只在整 CTU 全调整时才写 cu8 的项 [推断] [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:584-604]。
- cu32 的四个 cu16 取值相等时写 cu32 的 QP 项，否则置该 cu32 的 `force_split`；cu64 的十六个取值相等时写 cu64 的 QP 项，否则置 cu64 的 `force_split`。MPP 只在十六个全调整时写 cu32、cu64，且取第十六个的值 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:591-614]。
- 不置 cu16 的 `force_split`：cu16 已有自己的值、四个 cu8 子块同值，cu16 可以继续分裂也可以不分裂。MPP 在部分调整时置全部十六个 cu16 的 `force_split`。
- 64×64 均匀取 +5 时的期望：八十五个 QP 项都是 `0x0500`，没有 `force_split`；基础块第 13～15 个字是 `0xFFFFFE00`、`0xFFFFFFFF`、`0x3FFFFFFF`，其余为 0。
- 64×64 的光栅第 0 个 cu16 取 −8 时的期望：非零 QP 项是下标 0～3 与 64，值都是 `0x7800`；`force_split` 位 420 与 424，调整位 425～428 与 489；基础块第 13 个字是 `0x00001F10`，第 15 个字是 `0x00000200`，其余为 0。
- 位一律按移位写，不用 C 位域：MPP 的位域按 GCC 的低位先排，MSVC 对相邻的不同声明类型另起存储单元，两种编译器的布局可能不同。
- 相对模式的 0 表示不调整，`qp_adj` 位为 0，QP 项为 0；绝对模式的 0 是一个有效的块 QP，`qp_adj` 与 `qp_adj_mode` 都是 1。MPP 写 `!!qp_adj`，绝对 0 会被当作不调整，本库在绝对模式恒置调整位。

原因码与 H.264 一侧同一套：`VENC_ROI_REJ_POINTER`、`CODEC`、`WIDTH_MIN`、`WIDTH_MAX`、`HEIGHT_MIN`、`HEIGHT_MAX`、`WIDTH_ODD`、`HEIGHT_ODD`、`COUNT`、`BASE_CAP`、`QP_CAP`、`ADJUST`；短名由 `venc_roi_reason_name` 给出。取值越界时 `Field` 是 `map`、`Index` 是第一个越界图块的下标、`Value` 是取值，此时两块不改动。

### 13.4 写表

两块缓冲的地址与八个区的 QP 上下限由调用方用 `VENC_ROI` 交给每帧写表：`BaseAddr`、`QpAddr` 是两块缓冲的 GPU 地址，`AreaQpMin`、`AreaQpMax` 是八个区允许的 QP 范围。`VENC_H265_ENCODE_EXT.Roi` 为空时不开 ROI，写表与改动前逐条相同：`0x02C8`、`0x02CC` 写普通值 0，`0x0300` 的 `roi_en`、`0x0390` 的 `roi_qp_en` 与 `0x103C` 的 `qpmap_mode` 都是 0。

给出时改五处：

| 偏移 | 取值 |
|---|---|
| `0x02C8` | `BaseAddr`，带地址标志 |
| `0x02CC` | `QpAddr`，带地址标志 |
| `0x0300` | `roi_en`（bit1）1，帧 QP 不变 |
| `0x0390` | `roi_qp_en`（bit0）1，另两位 0 |
| `0x1030`～`0x103C` | 八个区的 QP 上下限取 `AreaQpMin`、`AreaQpMax`，`qpmap_mode` 写 1 |

码率控制开（码率出参不为空）时八个区仍取码率出参的上下限，`VENC_ROI` 的两个值不看：码率控制按行调整块 QP，区的上下限要跟着帧的上下限走。八个区只在固定 QP 与绝对 QP 图时需要放宽——不开 ROI 时这八个区都夹在本帧 QP 上，配置块的调整量会被夹回帧 QP。

两个地址与两个上下限由每帧写表核对：地址非 0 且按 8 字节对齐（地址寄存器的最低三位与码流写指针同样不可用 [推断]：MPP 每帧换 dma-buf 句柄，没有对齐要求的说明），下限不大于上限、上限不大于 51。不通过时返回 `VENC_H265_FRAME_REJ_ROI`，`Err.Field` 是 `roi.base_addr`、`roi.qp_addr`、`roi.area_min` 或 `roi.area_max`，`Err.Value` 是该字段的取值；从入口进来时外层是 `VENC_H265_BUILD_REJ_FRAME`，内层码在 `Err.Inner`。

