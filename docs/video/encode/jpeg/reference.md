# JPEG 编码的参考

本文件写 JPEG 编码库的常量、位域头 `vepu121_regs.h`、数值表与量化表和头、寄存器映像、码流尾与结果判定、写表的接口。设计理由见 [design.md](design.md)。

## 常量（`venc_jpeg.h`）

| 常量 | 取值 | 含义 |
|---|---|---|
| `VENC_JPEG_MIN_WIDTH`、`VENC_JPEG_MIN_HEIGHT` | 96、32 | 输入尺寸的下限 |
| `VENC_JPEG_MAX_DIM` | 8176 | 宽与高的上限；`0x19C` 宏块数字段 9 位，放不下 512 个宏块，比主线标称的 8192 小一档 |
| `VENC_JPEG_MAX_PARTS` | 4 | 分段数上限，对应 VEPU121 的四个核 |
| `VENC_JPEG_IN_NV12` ～ `VENC_JPEG_IN_RGBA` | 0～5 | 输入格式号（NV12、I420、YUY2、UYVY、BGRA、RGBA）；取值只在本库内用，与 `0x128[7:4]` 的硬件格式号无关，写寄存器时由库按格式表换算 |
| `VENC_JPEG_F_NO_APP0` | 0x1 | 不写 JFIF APP0 段 |
| `VENC_JPEG_HW_WRITES_EOI` | 1 | 末段的 EOI 由硬件写；为 0 时 `venc_jpeg_trailer` 写出 FF D9 两字节（见 [design.md](design.md) 的推断表） |
| `VENC_JPEG_DONE_LAST`、`VENC_JPEG_DONE_PART` | 0x06、0x06 | 末段与非末段作业结束时 `0x1B4` 里视为完成的位 |
| `VENC_JPEG_ROT_FIELD_90`、`VENC_JPEG_ROT_FIELD_270` | 1、2 | `0x128[3:2]` 旋转字段的取值 |

## 位域头（`vepu121_regs.h`）

偏移与位域照主线 `rockchip_vpu2_regs.h` 的 `VEPU_REG_*` 与 MPP `hal_jpege_vepu2_v2.c` 的 `hal_jpege_vepu2_gen_regs` 逐个核对，只列 JPEG 模式用到的寄存器。寄存器号 = 字节偏移 / 4，一张写表 184 条、覆盖 `0x000`～`0x2DC`。

| 寄存器 | 偏移 | 字段 | 含义 |
|---|---|---|---|
| `VEPU121_QTAB_LUMA(i)`、`VEPU121_QTAB_CHROMA(i)` | `0x000 + 4i`、`0x040 + 4i`（i = 0～15） | 每个 32 位字装 4 项，首项在高字节 | 亮度、色度量化表，项序按 `venc_jpeg_hw_reorder` |
| `VEPU121_IN_PLANE0`、`_IN_PLANE1`、`_IN_PLANE2` | `0x0C0`、`0x0C4`、`0x0C8` | — | 输入平面 0、1、2 的地址；NV12 用前两个，I420 用三个，单平面格式只用平面 0，用不到的写 0 |
| `VEPU121_STRM_HDR_REM0`、`_STRM_HDR_REM1` | `0x0CC`、`0x0D0` | — | 输出起点前的头余字节；输出起点按 8 字节对齐时都写 0 |
| `VEPU121_STRM_BUF_LIMIT` | `0x0D4` | — | 写：输出缓冲的余量字节；完成后读：写出的位数，换字节数除以 8 |
| `VEPU121_AXI_CTRL` | `0x0D8` | `_BURST_SHIFT 8`、`_BURST_MASK 0x3F` | AXI burst 长度，写 16 |
| `VEPU121_OVER_FILL` | `0x0F0` | `_STRM_START_BIT_SHIFT 16`（6 位）、`_FILL_RIGHT_SHIFT 4`（2 位）、`_FILL_BOTTOM_SHIFT 0`（4 位） | 输出起始位偏移；右侧填充列数（÷4）；底部填充行数 |
| `VEPU121_INPUT_INFO` | `0x0F4` | `_ROW_LEN_MASK 0x3FFF`、`_LUMA_REM_SHIFT 16`（3 位）、`_CHROMA_REM_SHIFT 20`（3 位） | 输入行长（像素）；亮度、色度平面的起始字节余数，分配对齐时写 0 |
| `VEPU121_IN_CTRL` | `0x128` | `_FMT_SHIFT 4`（4 位）、`_ROT_SHIFT 2`（2 位） | 输入格式号（0 I420、1 NV12、2 YUY2、3 UYVY、7 四字节 RGB）；旋转（0、90°、270° 的字段值） |
| `VEPU121_OUT_STRM` | `0x134` | — | 输出码流地址，8 字节对齐 |
| `VEPU121_RGB_COEF_AB`、`_RGB_COEF_CE`、`_RGB_COEF_F` | `0x17C`、`0x180`、`0x184` | 各 16 位半字 | RGB 输入的 BT.601 全范围转换系数 A、B、C、E、F，恒写 19589、38443、7504、37008、46740 |
| `VEPU121_RGB_MASK` | `0x188` | `_R_SHIFT 0`、`_G_SHIFT 8`、`_B_SHIFT 16`（各 5 位） | RGB 分量的位掩码（最高有效位的位号），只在 RGB 输入时非 0 |
| `VEPU121_ENC_STATE` | `0x1A0` | — | 宏块计数，只读，内核读回 |
| `VEPU121_ENC_CTRL` | `0x19C` | `_MB_H_SHIFT 20`、`_MB_W_SHIFT 8`（各 9 位）、`_PIC_TYPE_SHIFT 6`（2 位，帧内 1）、`_ENC_FMT_SHIFT 4`（2 位，JPEG 2）、`_START` bit0 | 编码控制；不旋转时填编码方向本段行数与宏块宽，旋转时填旋转前输入方向的宏块高与宏块宽；bit0 是启动位，由内核写，库写 0 |
| `VEPU121_DATA_ENDIAN` | `0x1A4` | `_IN_SWAP8` bit31、`_IN_SWAP16` bit30、`_IN_SWAP32` bit29、`_OUT_SWAP_SHIFT 26`（3 位）、`_TEST_MASK 0x03FFFFFF` | 字节交换与测试位；输出交换恒写 7，测试位必须为 0 |
| `VEPU121_JPEG_RST` | `0x1AC` | `_SLICE_END_RST` bit24、`_ROWS_SHIFT 16`（8 位）、`_MARKER_MASK 0xFFFF` | 分段；非末段写 bit24，段内重启的宏块行数恒写 0，标记值是 RSTm 的低 16 位（0xFFD0 起按段号排） |
| `VEPU121_INT` | `0x1B4` | 状态 bit0 中断、1 帧完成、2 片完成、3 熔丝、4 总线错、5 缓冲满、6 超时；控制 bit8 关中断、9 清除、10 超时中断使能、12 时钟门控、16 片完成中断使能 | 中断；`VEPU121_INT_ERR_MASK 0x70` 是总线错、缓冲满与超时三位 |

0x1AC 在主线定义为 H.264 的运动矢量罚分（`VEPU_REG_ENC_CTRL4`），JPEG 模式下只有 MPP 写（`hal_jpege_vepu2_gen_regs` 的 regs[107]），含义以 MPP 为准 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:271-274][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c]`。

## 数值表（`venc_jpeg_tables.c`）

由 `venc_jpeg_tables_import.py` 从 MPP 生成，不手改；`--check` 与提交的文件一致。

| 数组 | 类型与项数 | 内容 |
|---|---|---|
| `venc_jpeg_k1`、`venc_jpeg_k2` | `const uint8_t`，各 64 | T.81 表 K.1、K.2 的基准量化表，光栅次序 |
| `venc_jpeg_zigzag` | `const uint8_t`，64 | Z 字形序号到光栅序号的映射（T.81 图 A.6） |
| `venc_jpeg_hw_reorder` | `const uint8_t`，64 | 光栅序号到量化表寄存器 4 项装填序号的映射 |
| `venc_jpeg_dc_l_bits`、`venc_jpeg_dc_l_vals` | `const uint8_t`，16、12 | T.81 表 K.3（亮度 DC）的 BITS 与 HUFFVAL |
| `venc_jpeg_ac_l_bits`、`venc_jpeg_ac_l_vals` | `const uint8_t`，16、162 | T.81 表 K.5（亮度 AC）的 BITS 与 HUFFVAL |
| `venc_jpeg_dc_c_bits`、`venc_jpeg_dc_c_vals` | `const uint8_t`，16、12 | T.81 表 K.4（色度 DC）的 BITS 与 HUFFVAL |
| `venc_jpeg_ac_c_bits`、`venc_jpeg_ac_c_vals` | `const uint8_t`，16、162 | T.81 表 K.6（色度 AC）的 BITS 与 HUFFVAL |

## 配置、计划与核对（`venc_jpeg.h`、`venc_jpeg_hdr.c`、`venc_jpeg.c`）

`VENC_JPEG_CFG` 是一次编码的配置，字段的核对与拒绝由 `venc_jpeg_plan` 做：

| 字段 | 含义 |
|---|---|
| `Width`、`Height` | 可见宽高；旋转之前的输入尺寸 |
| `Input` | 输入格式，`VENC_JPEG_IN_*` |
| `Stride` | 输入行距（字节） |
| `Plane1Offset`、`Plane2Offset` | 色度平面相对亮度平面的字节偏移；单平面格式为 0 |
| `Rotation` | 0、90、270 |
| `Quality` | 质量 1～100；0 = 用 `QtabY`、`QtabC` 两张表 |
| `QtabY`、`QtabC` | 质量为 0 时的亮度、色度量化表，光栅次序 |
| `MaxParts` | 调用方能并行的核数，1～`VENC_JPEG_MAX_PARTS` |
| `Flags` | `VENC_JPEG_F_*` |

`VENC_JPEG_PLAN` 是一次编码的计划，由 `venc_jpeg_plan` 填满；头与每段的寄存器映像都从计划取值：`MbW`、`MbH`（编码方向的宏块数）、`Parts`（实际段数）、`Rows[4]`、`FirstRow[4]`（每段的宏块行数与首行行号；`Parts` 之后的槽为 0）、`Dri`（DRI 段的 Ri 值，0 = 不写 DRI 段）、`QtabY`、`QtabC`（实际用的两张表，光栅次序）、`HdrSize`（头长，含 COM 补齐，8 的倍数）、`PartCap[4]`（每段输出缓冲的建议大小，字节，4096 对齐）。

`venc_jpeg_plan` 按下面的次序核对配置（编号即次序，同时违反两项时先判编号小的），通过时填满计划并返回 `VENC_JPEG_OK`；拒绝时计划整个清 0、`VENC_JPEG_ERROR` 给出原因：

| 码 | 名字 | 条件 | `Field` | `Value` | `SubCode` / `Reg` |
|---|---|---|---|---|---|
| 0 | `OK` | 通过 | — | — | — |
| 1 | `INPUT` | `Cfg` 或 `Plan` 为空 | `"cfg"` / `"plan"` | 0 | — |
| 2 | `ROTATION` | `Rotation` 不是 0、90、270 | `"rotation"` | 取值 | — |
| 3 | `WIDTH` | 编码宽不在 96～8176 | 编码宽来自哪个字段：`"width"`（不旋转）或 `"height"`（旋转） | 取值 | — |
| 4 | `HEIGHT` | 编码高不在 32～8176 | `"height"` 或 `"width"`（编码高来自哪个字段） | 取值 | — |
| 5 | `FORMAT` | `Input` 大于 5 | `"input"` | 取值 | — |
| 6 | `STRIDE` | 1：`Stride < Width × Bpp`；2：不是对齐要求的倍数（NV12 8、I420 16、YUY2 与 UYVY 16、BGRA 与 RGBA 32）；3：`Stride / Bpp > 16383` | `"stride"` | `Stride` | 1～3 |
| 7 | `PLANE` | 1：格式用不到的偏移非 0；2：不是 8 的倍数；3：小于下限（NV12、I420 的 `Plane1Offset ≥ Stride × align16(Height)`；I420 的 `Plane2Offset ≥ Plane1Offset + (Stride / 2) × (align16(Height) / 2)`） | `"plane1_offset"` / `"plane2_offset"`（先判 1 号平面） | 偏移 | 1～3 |
| 8 | `QUALITY` | `Quality > 100`；或 `Quality` 为 0 且表里有 0 | `"quality"`；`"qtab_y"` / `"qtab_c"` | 取值 | 表的下标放 `Reg` |
| 9 | `PARTS` | `MaxParts` 为 0 或大于 4 | `"max_parts"` | 取值 | — |
| 10 | `FLAGS` | `Flags` 有 `VENC_JPEG_F_NO_APP0` 以外的位 | `"flags"` | 取值 | — |

`VENC_JPEG_ERROR` 的成员：`Code`（原因码，与返回值相同）、`Field`（字段名，静态字符串）、`Value`（字段的取值）、`Reg`（原因落在量化表的某一项时放该项的下标；结果的长度超限时放 `OutCap`）、`SubCode`（行距与平面偏移同一原因下的细分；结果判定的错误位与完成掩码也放在这里）。不用的成员为 0。

| 函数 | 行为 |
|---|---|
| `venc_jpeg_plan (const VENC_JPEG_CFG *Cfg, VENC_JPEG_PLAN *Plan, VENC_JPEG_ERROR *Err)` | 按上表次序核对配置，通过时填满计划（分段规则见 [design.md](design.md) 的"分段"）；拒绝时返回原因码、计划清 0，`Err` 可省（NULL） |
| `venc_jpeg_reason_name (uint32_t Code)` | 原因码的短名（`OK`、`INPUT`、`ROTATION`、`WIDTH`、`HEIGHT`、`FORMAT`、`STRIDE`、`PLANE`、`QUALITY`、`PARTS`、`FLAGS`、`PART`、`ADDRESS`、`OUT_CAP`）；未知值返回 `"?"` |
| `venc_jpeg_qtable (const uint8_t Base[64], uint32_t Quality, uint8_t Out[64])` | 质量换量化表（IJG 公式，见 [design.md](design.md)）；Quality 小于 1 按 1、大于 100 按 100 算 |
| `venc_jpeg_qtab_regs (const uint8_t Q[64], uint32_t R[16])` | 量化表的 16 个寄存器字：每字装 4 项、首项在高字节，装填次序按 `venc_jpeg_hw_reorder` |
| `venc_jpeg_header_size (uint32_t Flags, uint32_t Dri)` | 头长（含 COM 补齐，8 的倍数）；`Dri` 非 0 即有 DRI 段 |
| `venc_jpeg_header (const VENC_JPEG_CFG *Cfg, const VENC_JPEG_PLAN *Plan, uint8_t *Out, uint32_t Cap)` | 写 JFIF 头进 `Out`，返回写出的字节数（等于 `Plan->HdrSize`）或 0；计划里的头长与按 `Flags`、`Dri` 计算的不一致或 `Cap` 装不下时返回 0、一字节都不写 |

头内各段的次序、字节与四种头长见 [design.md](design.md) 的"头与量化表"一节。

## 寄存器映像、尾与结果（`venc_jpeg.h`、`venc_jpeg.c`）

`VENC_JPEG_IMG` 是一段作业的寄存器映像：`R[184]`，`R[n]` 是核窗口内偏移 `n × 4` 的寄存器（`0x000`～`0x2DC`）；每段写全 184 个寄存器，未用到的写 0。寄存器写法见 [design.md](design.md) 的"寄存器映像"。

| 函数 | 行为 |
|---|---|
| `venc_jpeg_img (const VENC_JPEG_CFG *Cfg, const VENC_JPEG_PLAN *Plan, uint32_t Part, uint32_t InGpu, uint32_t OutGpu, uint32_t OutCap, VENC_JPEG_IMG *Img, VENC_JPEG_ERROR *Err)` | 写第 `Part` 段的 184 个寄存器映像，返回 `VENC_JPEG_OK` 或拒绝码。假定 `Plan` 出自同一个 `Cfg` 的 `venc_jpeg_plan`，不重核配置，只核段号、两个地址与容量；拒绝时映像整个清 0，`Err` 可省（NULL） |
| `venc_jpeg_trailer (uint8_t *Out, uint32_t Cap)` | 码流的尾：`VENC_JPEG_HW_WRITES_EOI` 为 1（缺省）时返回 0、不写缓冲；为 0 时写出 FF D9 两字节、返回 2（`Out` 为空或 `Cap` 小于 2 时返回 0） |
| `venc_jpeg_result (const rkgpu_video_enc_result *R, uint32_t Last, uint32_t OutCap, uint32_t *Bytes, VENC_JPEG_ERROR *Err)` | 按结果环一项判定该段是否成功，返回 `VENC_JPEG_RES_*`；通过时 `*Bytes` 为 `BsBytes`（内核已除以 8），不通过时写 0。`Last` 非 0 表示末段作业；`Err` 可省（NULL） |
| `venc_jpeg_result_reason_name (uint32_t Code)` | 结果原因码的短名（`OK`、`INPUT`、`READ`、`VERDICT`、`STATUS`、`NOT_DONE`、`LENGTH_ZERO`、`LENGTH_MAX`）；未知值返回 `"?"` |

映像的拒绝接配置核对的码（判定次序即编号次序，同时违反两项先判编号小的）：

| 码 | 短名 | 条件 | `Field` | `Value` |
|---|---|---|---|---|
| 11 | `PART` | `Part` 不小于 `Plan->Parts` | `"part"` | `Part` |
| 12 | `ADDRESS` | `InGpu` 或 `OutGpu` 为 0 或不是 8 的倍数；或输入地址加最大的平面偏移与本段偏移超出 32 位 | `"in_gpu"` / `"out_gpu"`（先 InGpu 后 OutGpu） | 取值 |
| 13 | `OUT_CAP` | `OutCap` 小于 8 | `"out_cap"` | `OutCap` |

`Cfg`、`Plan`、`Img` 为空按码 1 `INPUT`（`Field` `"cfg"`、`"plan"`、`"img"`）。

结果判定的原因码（判定次序即编号次序，同时违反两项先判编号小的）：

| 码 | 短名 | 条件 | `Field` | `Value` | `SubCode` / `Reg` |
|---|---|---|---|---|---|
| 0 | `OK` | 通过，`*Bytes` = `BsBytes` | — | — | — |
| 1 | `INPUT` | `R` 或 `Bytes` 为空；`Size` 不是 64（`sizeof(rkgpu_video_enc_result)`）；`Version` 不是 `RKGPU_VIDEO_ENC_RESULT_VERSION` | `"result"`、`"bytes"`、`"result.size"`、`"result.version"` | 取值 | — |
| 2 | `READ` | `ReadOk` 为 0 | `"result.read_ok"` | 0 | — |
| 3 | `VERDICT` | `Verdict` 不是 `RKGPU_VID_ENC_RD_DONE` | `"result.verdict"` | `Verdict` | — |
| 4 | `STATUS` | `Status` 与 `VEPU121_INT_ERR_MASK`（0x70）相与非 0 | `"result.status"` | `Status` | `SubCode` = Status 与 0x70 相与 |
| 5 | `NOT_DONE` | `Status` 与（`Last` 选择的 `VENC_JPEG_DONE_LAST` / `_PART`）相与为 0 | `"result.status"` | `Status` | `SubCode` = 用到的掩码 |
| 6 | `LENGTH_ZERO` | `BsBytes` 为 0 | `"result.bs_bytes"` | 0 | — |
| 7 | `LENGTH_MAX` | `BsBytes` 大于 `OutCap` | `"result.bs_bytes"` | `BsBytes` | `Reg` = `OutCap` |

输出缓冲满时，GPU 内核驱动（`driver/vdec.c`）每个核只在第一次写一行，之后只计数：

| 日志行 | 级别 | 含义 |
|---|---|---|
| `video: jpe<n> job <fence> buffer full: pid <pid>, 0x1b4 = 0x<读数>, bs_bytes <字节数> (read_ok <0/1>); core registers quiesced and result written back, no engine reset; first time, later ones are only counted` | `I` | 核 `<n>` 的作业以缓冲满（`0x1B4` bit5）结束：核的寄存器已停住，结果环按带状态的完成回写，没有复位引擎。行里不含子串 `engine reset (`：探针与开发板脚本按这个子串判定"发生过引擎复位" |

## 写表（`venc_jpeg.h`、`venc_jpeg.c`、`venc_wtab.h`、`venc_wtab.c`）

| 函数 | 行为 |
|---|---|
| `venc_jpeg_emit (const VENC_JPEG_IMG *Img, VENC_WTAB_PRIV *Priv, uint64_t ResvStart, uint64_t ResvSize, VENC_WTAB_ERROR *WErr)` | 把一段的映像发成单元 6、格式号 `0x402` 的写表：按单元 6 初始化头、按偏移升序发 184 条（值为 0 的照样发）、排序并核对，返回 `VENC_WTAB_OK` 或写表的原因码。`ResvStart`、`ResvSize` 是本进程的预留区（`ResvSize` 为 0 表示没有预留区）；`WErr` 可省（NULL）；`Img` 或 `Priv` 为空按 `MAGIC` 拒绝，字段名 `img` / `priv` |

写表的常量与函数在 `venc_wtab.h`、`venc_wtab.c`，与单元 3 共用同一份私有数据结构（`VENC_WTAB_PRIV`，条目数组 2048 项）：

| 名字 | 取值或行为 |
|---|---|
| `VENC_WTAB_UNIT_VEPU121` | 6，与共享头的 `RKG_VID_SUB_UNIT_VEPU121` 相同 |
| `VENC_WTAB_FMT_JPEGE` | `0x402`，与 `RKG_VID_SUB_FMT_JPEGE` 相同 |
| `VENC_WTAB_MAX_ENTRIES_VEPU121` | 384，与 `RKG_VID_SUB_MAX_ENTRIES_VEPU121` 相同；条目数组仍是 2048 项，上限由共享头的单元描述收 |
| `VENC_WTAB_REJ_RANGE` | 6，短名 `RANGE`：偏移越过单元的范围；单元 3 没有范围一步，不产生这一码 |
| `venc_wtab_init_unit (Priv, Unit, Format)` | 按单元初始化头：magic `'WKGR'`、版本 1、单元号、格式号、条目数 0、标志 0 |
| `venc_wtab_check_unit (Priv, Unit, ResvStart, ResvSize, Err)` | 按单元核对整份写表；`venc_wtab_check` 是它以单元 3 调用的薄包装 |
| `venc_wtab_finish_unit (Priv, Unit, ResvStart, ResvSize, Err)` | 先排序再按单元核对；`venc_wtab_finish` 是它以单元 3 调用的薄包装 |

单元 6 的整表核对不通过按 `FORMAT`（3）拒绝，字段名取共享头给出的 `entry.enc_format`、`entry.mb_size`、`entry.data_endian.test`、`entry.int_ctrl`、`entry.rst_ctrl`；格式号本身不是 `0x402` 时字段名是 `header.format`。范围一步的字段名是 `entry.reg`。四条规则与判定次序见 [design.md](design.md) 的"写表"。

地址的两条拒绝与单元 3 相同：标了地址的条目必须落在地址表里（否则 `KERNEL`，种类 `not-address`），地址值要小于 `0xFFE00000`（`IOVA_HI`）且不在本进程的预留区（`IOVA_RESV`）；后两项的字段名是 `entry.value`。

## 术语

- **分段**：把一张图按编码方向的宏块行切成至多四段，每段一个核、一个作业；段 0 的输出接在 JFIF 头之后，其余段各写一块缓冲，由调用方拼接。
- **硬件重排表**：量化表寄存器每个 32 位字装 4 项、首项在高字节，项的装填次序不是光栅次序；`venc_jpeg_hw_reorder` 给出光栅序号到装填序号的映射。
- **映像**：一段作业要写的 184 个寄存器取值（`VENC_JPEG_IMG`）；先清 0 再写，未用到的为 0。
- **结果环一项**：内核按作业回填的一条读数（`rkgpu_video_enc_result`，`rk3588gpu_wddm.h`），九个寄存器读数加判定（`Verdict`）、状态（`Status`）与标志（`ReadOk`）。
- **写表**：一段作业提交的"偏移 + 值"条目表，接在提交私有数据的 16 字节头之后；单元 6 的写表一次写全 184 个寄存器，带地址标志的条目只有用到的输入平面与输出。
