# 旧格式的接口

本文件写 VDPU121 公共段的对外接口：寄存器定义、原生布局、表面表项与寄存器映像。设计理由见 [design.md](design.md)，单测的覆盖见 [testing.md](testing.md)。

## 1. 寄存器定义

`vdpu121_regs.h` 给出寄存器号到写表偏移的换算、可写范围、拼字宏、格式号常量，以及三种格式用到的每个字段的起始位与位宽。

| 名字 | 取值 | 含义 |
|---|---|---|
| `VDPU121_REG(n)` | `((uint32_t)(n) * 4u)` | 寄存器号换算成写表里的字节偏移 |
| `VDPU121_REG_FIRST` | `50u` | 用户态可写寄存器的首号 |
| `VDPU121_REG_LAST` | `158u` | 用户态可写寄存器的末号 |
| `VDPU121_REG_COUNT` | `109u` | 用户态可写寄存器的个数，偏移 `0x0C8`～`0x278` |
| `VDPU121_PACK(value, shift, width)` | 取低 `width` 位后左移 `shift` 位 | 拼一个字段；`width` 为 32 或更大时整字保留 |
| `VDPU121_FIELD(name, value)` | `VDPU121_PACK((value), name##_SHIFT, name##_WIDTH)` | 按字段名拼一个字段，第一个参数不带 `_SHIFT`、`_WIDTH` |
| `VDPU121_DEC_MODE_MPEG4` | `1u` | MPEG-4 Part 2 的格式号 |
| `VDPU121_DEC_MODE_H263` | `2u` | H.263 短头的格式号 |
| `VDPU121_DEC_MODE_MPEG2` | `5u` | MPEG-2 的格式号 |
| `VDPU121_DEC_MODE_MPEG1` | `6u` | MPEG-1 的格式号 |
| `VDPU121_DEC_MODE_VP8` | `10u` | VP8 的格式号 |

宏名规则：字段常量按 `VDPU121_R<寄存器号>_<名>_SHIFT` 与 `VDPU121_R<寄存器号>_<名>_WIDTH` 命名，只给起始位与位宽，不给掩码；拼字走 `VDPU121_PACK` 或 `VDPU121_FIELD`。三种格式含义相同的字段不带格式段；只在某一种格式出现、或同一位在别的格式另有含义的字段带格式段 `M2`（MPEG-1/2）、`M4`（MPEG-4 Part 2 与 H.263 短头）、`VP8`。整字地址寄存器只给 `VDPU121_REG_<名>` 常量，定义成 `VDPU121_REG(n)`，不给起始位与位宽。头按公共段、MPEG-1/2 段、MPEG-4 段、VP8 段排列，段内按寄存器号升序。

宏名省去前缀 `VDPU121_` 与后缀 `_SHIFT`、`_WIDTH`；括号里是起始位到最高位。

| 寄存器 | 偏移 | 宏（字段按起始位从低到高） | 格式 | 出处 |
|---|---|---|---|---|
| 50 | `0x0C8` | `R50_OUT_TILED_E`（0）、`R50_LATENCY`（6:1）、`R50_FIXED_QUANT`（7）、`R50_FILTERING_DIS`（8）、`R50_SKIP_MODE`（9）、`R50_SCMD_DIS`（10）、`R50_ADV_PRE_DIS`（11）、`R50_REFBU2_THR`（24:13）、`R50_REFBU2_PICID`（29:25） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:28-37][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:311-321] |
| 51 | `0x0CC` | `R51_STREAM_LEN`（23:0）、`R51_INIT_QP`（30:25） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:42-44][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:323-325] |
| 52 | `0x0D0` | `R52_STARTMB_Y`（7:0）、`R52_STARTMB_X`（16:8）、`R52_APF_THRESHOLD`（30:17） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:49-51][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:327-329] |
| 53 | `0x0D4` | `R53_DEC_MODE`（3:0） | 三种 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:331][参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:56][参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:53] |
| 54 | `0x0D8` | `R54_IN_ENDIAN`（0）、`R54_OUT_ENDIAN`（1）、`R54_IN_SWAP32_E`（2）、`R54_OUT_SWAP32_E`（3）、`R54_STR_SWAP32_E`（4）、`R54_STR_ENDIAN_E`（5） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:60-65][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:333-338] |
| 55 | `0x0DC` | `R55_IRQ`（0）、`R55_IRQ_DIS`（1）、`R55_RDY_INT`（4）、`R55_BUS_INT`（5）、`R55_BUFFER_INT`（6）、`R55_ASO_INT`（8）、`R55_SLICE_INT`（9）、`R55_PIC_INF`（10）、`R55_ERROR_INT`（12）、`R55_TIMEOUT`（13） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:70-82][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:340-349] |
| 56 | `0x0E0` | `R56_AXI_RD_ID`（7:0）、`R56_AXI_WR_ID`（15:8）、`R56_MAX_BURST`（20:16）、`R56_DATA_DISC_E`（22） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:87-91][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:352-356] |
| 57 | `0x0E4` | `R57_DEC_E`（0）、`R57_OUT_DIS`（2）、`R57_CLK_GATE_E`（4）、`R57_TIMEOUT_E`（5）、`R57_WRITE_MVS_E`（10）、`R57_FWD_INTERLACE_E`（12）、`R57_PIC_TOPFIELD_E`（13）、`R57_PIC_INTER_E`（14）、`R57_PIC_B_E`（15）、`R57_PIC_FIELDMODE_E`（16）、`R57_PIC_INTERLACE_E`（17）、`R57_RLC_MODE_E`（20）、`R57_AHB_HLOCK_E`（31） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:96-120][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:358-385] |
| 58 | `0x0E8` | `R58_SOFT_RESET`（0） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:120] |
| 59 | `0x0EC` | `R59_M4_PFLT_TAP2`（11:2）、`R59_VP8_TAP_0_2`（11:2）、`R59_M4_PFLT_TAP1`（21:12）、`R59_VP8_TAP_0_1`（21:12）、`R59_M4_PFLT_TAP0`（31:22）、`R59_VP8_TAP_0_0`（31:22） | MPEG-4/H.263；VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:126-128][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:134-136][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:388-390] |
| 61 | `0x0F4` | `VDPU121_REG_QTABLE_BASE`（整字） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:127][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:392] |
| 62 | `0x0F8` | `VDPU121_REG_DIRECT_MV_BASE`（整字） | MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:133][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:393] |
| 63 | `0x0FC` | `VDPU121_REG_DST_BASE`（整字） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:135][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:394] |
| 64 | `0x100` | `VDPU121_REG_STREAM_BASE`（整字） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:139][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:395] |
| 120 | `0x1E0` | `R120_VP8_MB_H_EXT`（2:0）、`R120_VP8_MB_W_EXT`（5:3）、`R120_M2_TOPFIELDFIRST_E`（5）、`R120_M4_TOPFIELDFIRST_E`（5）、`R120_M2_ALT_SCAN_E`（6）、`R120_M4_MB_HEIGHT_OFF`（10:7）、`R120_PIC_MB_HEIGHT_P`（18:11）、`R120_M4_MB_WIDTH_OFF`（22:19）、`R120_PIC_MB_WIDTH`（31:23） | MPEG-1/2；MPEG-4/H.263；VP8；三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:146-151][参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:184-188][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:191-192][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:487-492][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:64-65] |
| 121 | `0x1E4` | `R121_VP8_BILIN_MC_E`（12）、`R121_VP8_REMAIN_MV`（13）、`R121_VP8_DCT2_START_BIT`（25:20）、`R121_VP8_DCT1_START_BIT`（31:26） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:205-209][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:494-497] |
| 122 | `0x1E8` | `R122_M2_FRAME_PRED_DCT`（0）、`R122_M4_VOP_TIME_INCR`（15:0）、`R122_VP8_BOOL_RANGE`（7:0）、`R122_M2_INTRA_VLC_TAB`（1）、`R122_M2_INTRA_DC_PREC`（3:2）、`R122_M2_CON_MV_E`（4）、`R122_VP8_BOOL_VALUE`（15:8）、`R122_M4_INTRADC_VLC_THR`（18:16）、`R122_VP8_STRM1_START_BIT`（23:18）、`R122_M4_CH_QP_OFFSET`（23:19）、`R122_M2_QSCALE_TYPE`（24）、`R122_M4_QUANT_TYPE_1_EN`（24）、`R122_M4_SYNC_MARKERS_EN`（25）、`R122_M2_STRM_START_BIT`（31:26）、`R122_M4_STREAM_START_BIT`（31:26）、`R122_VP8_STRM_START_BIT`（31:26） | MPEG-1/2；MPEG-4/H.263；VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:157-164][参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:205-210][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:213-219][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:67-72][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:499-502] |
| 124 | `0x1F0` | `R124_VP8_STREAM1_LEN`（23:0）、`R124_VP8_COEFFS_PART_AM`（27:24） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:228-229][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:504-505] |
| 125 | `0x1F4` | `R125_VP8_TAP_5_3`（11:2）、`R125_VP8_TAP_5_2`（21:12）、`R125_VP8_TAP_5_1`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:235-237][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:507-509] |
| 126 | `0x1F8` | `R126_VP8_TAP_6_2`（11:2）、`R126_VP8_TAP_6_1`（21:12）、`R126_VP8_TAP_6_0`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:242-244][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:511-513] |
| 127 | `0x1FC` | `R127_VP8_TAP_7_1`（11:2）、`R127_VP8_TAP_7_0`（21:12）、`R127_VP8_TAP_6_3`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:249-251][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:515-517] |
| 128 | `0x200` | `R128_VP8_TAP_6_4`（1:0）、`R128_VP8_TAP_6_M1`（3:2）、`R128_VP8_TAP_4_4`（5:4）、`R128_VP8_TAP_4_M1`（7:6）、`R128_VP8_TAP_2_4`（9:8）、`R128_VP8_TAP_2_M1`（11:10）、`R128_VP8_TAP_7_3`（21:12）、`R128_VP8_TAP_7_2`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:255-262][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:519-526] |
| 129 | `0x204` | `R129_VP8_FILT_LEVEL_3`（5:0）、`R129_VP8_FILT_LEVEL_2`（11:6）、`R129_VP8_FILT_LEVEL_1`（17:12）、`R129_VP8_FILT_LEVEL_0`（23:18） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:266-269][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:528-531] |
| 130 | `0x208` | `R130_VP8_QUANT_1`（10:0）、`R130_VP8_QUANT_0`（21:11）、`R130_VP8_QUANT_DELTA_1`（26:22）、`R130_VP8_QUANT_DELTA_0`（31:27） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:274-277][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:533-536] |
| 131 | `0x20C` | `VDPU121_REG_REF0_BASE`（整字） | 三种 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:170][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:537] |
| 132 | `0x210` | `R132_VP8_FILT_MB_ADJ_3`（6:0）、`R132_VP8_FILT_MB_ADJ_2`（13:7）、`R132_VP8_FILT_MB_ADJ_1`（20:14）、`R132_VP8_FILT_MB_ADJ_0`（27:21）、`R132_VP8_FILT_SHARPNESS`（30:28）、`R132_VP8_FILT_TYPE`（31） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:284-289][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:539-544] |
| 133 | `0x214` | `R133_VP8_FILT_REF_ADJ_3`（6:0）、`R133_VP8_FILT_REF_ADJ_2`（13:7）、`R133_VP8_FILT_REF_ADJ_1`（20:14）、`R133_VP8_FILT_REF_ADJ_0`（27:21） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:294-297][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:546-549] |
| 134 | `0x218` | `VDPU121_REG_REF2_BASE`（整字） | MPEG-1/2、MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:176][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:20] |
| 135 | `0x21C` | `VDPU121_REG_REF3_BASE`（整字） | MPEG-1/2、MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:180][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:21] |
| 136 | `0x220` | `VDPU121_REG_VP8_GOLDEN_BASE`（整字）、`R136_M4_PREV_PIC_TYPE`（0）、`R136_VP8_GOLDEN_SIGN_BIAS`（0）、`R136_M2_MV_ACCURACY_BWD`（1）、`R136_M4_ROUNDING`（1）、`R136_M2_MV_ACCURACY_FWD`（2）、`R136_M4_QUARTER_SAMPLE`（2）、`R136_M2_FCODE_BWD_VER`（6:3）、`R136_M4_FCODE_BWD_VER`（6:3）、`R136_M2_FCODE_BWD_HOR`（10:7）、`R136_M4_FCODE_BWD_HOR`（10:7）、`R136_M2_FCODE_FWD_VER`（14:11）、`R136_M4_FCODE_FWD_VER`（14:11）、`R136_M2_FCODE_FWD_HOR`（18:15）、`R136_M4_FCODE_FWD_HOR`（18:15）、`R136_M2_ALT_SCAN_FLAG_E`（19）、`R136_M4_ALT_SCAN_FLAG_E`（19） | MPEG-1/2；MPEG-4/H.263；VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:185-191][参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:296-303][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:550-551][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:304][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:74-80] |
| 137 | `0x224` | `VDPU121_REG_VP8_ALTREF_BASE`（整字）、`R137_M4_TRB_PER_TRD_D0`（26:0）、`R137_VP8_ALTREF_SIGN_BIAS`（0） | MPEG-4/H.263；VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:308][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:550-552][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:307] |
| 138 | `0x228` | `R138_M4_TRB_PER_TRD_DM1`（26:0） | MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:313] |
| 139 | `0x22C` | `R139_M4_TRB_PER_TRD_D1`（26:0） | MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:318] |
| 140 | `0x230` | `VDPU121_REG_VP8_DCT1_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:336] |
| 141 | `0x234` | `VDPU121_REG_VP8_DCT2_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:336] |
| 142 | `0x238` | `VDPU121_REG_VP8_DCT3_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:336] |
| 143 | `0x23C` | `VDPU121_REG_VP8_DCT4_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:336] |
| 144 | `0x240` | `VDPU121_REG_VP8_DCT5_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:336] |
| 145 | `0x244` | `VDPU121_REG_VP8_CTRL_PART_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:337][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:554] |
| 146 | `0x248` | `VDPU121_REG_VP8_DCT6_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:338] |
| 147 | `0x24C` | `VDPU121_REG_VP8_DCT7_BASE`（整字） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:338] |
| 148 | `0x250` | `VDPU121_REG_REF1_BASE`（整字） | MPEG-1/2、MPEG-4/H.263 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:198][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:22] |
| 149 | `0x254` | `VDPU121_REG_VP8_SEGMAP_BASE`（整字）、`R149_VP8_SEGMENT_E`（0）、`R149_VP8_SEGMENT_UPD_E`（1） | VP8 | [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:556-559][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:345] |
| 150 | `0x258` | `R150_VP8_DCT7_START_BIT`（5:0）、`R150_VP8_DCT6_START_BIT`（11:6）、`R150_VP8_DCT5_START_BIT`（17:12）、`R150_VP8_DCT4_START_BIT`（23:18）、`R150_VP8_DCT3_START_BIT`（29:24） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:349-353][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:561-565] |
| 151 | `0x25C` | `R151_VP8_QUANT_3`（10:0）、`R151_VP8_QUANT_2`（21:11）、`R151_VP8_QUANT_DELTA_3`（26:22）、`R151_VP8_QUANT_DELTA_2`（31:27） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:358-361][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:567-570] |
| 152 | `0x260` | `R152_VP8_QUANT_DELTA_4`（31:27） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:368][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:572] |
| 153 | `0x264` | `R153_VP8_TAP_1_1`（11:2）、`R153_VP8_TAP_1_0`（21:12）、`R153_M4_PFLT_TAP3`（31:22）、`R153_VP8_TAP_0_3`（31:22） | MPEG-4/H.263；VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:358][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:373-375][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:576-578] |
| 154 | `0x268` | `R154_VP8_TAP_2_0`（11:2）、`R154_VP8_TAP_1_3`（21:12）、`R154_VP8_TAP_1_2`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:380-382][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:580-582] |
| 155 | `0x26C` | `R155_VP8_TAP_2_3`（11:2）、`R155_VP8_TAP_2_2`（21:12）、`R155_VP8_TAP_2_1`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:387-389][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:584-586] |
| 156 | `0x270` | `R156_VP8_TAP_3_2`（11:2）、`R156_VP8_TAP_3_1`（21:12）、`R156_VP8_TAP_3_0`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:394-396][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:588-590] |
| 157 | `0x274` | `R157_VP8_TAP_4_1`（11:2）、`R157_VP8_TAP_4_0`（21:12）、`R157_VP8_TAP_3_3`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:401-403][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:592-594] |
| 158 | `0x278` | `R158_VP8_TAP_5_0`（11:2）、`R158_VP8_TAP_4_3`（21:12）、`R158_VP8_TAP_4_2`（31:22） | VP8 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:408-410][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:596-598] |

- 寄存器 53 的位宽取 4：MPP 的 MPEG-1/2 结构把整字声明成一个 32 位成员 `sw_dec_mode` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:56]`，MPEG-4 结构是 `reg53_dec_mode` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:53]`；主线按 `VDPU_REG_DEC_CTRL0_DEC_MODE(x) (((x) & 0xf) << 0)` 取低 4 位 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:331]`，厂商内核按 `VDPU2_GET_FORMAT(x) ((x) & 0xf)` 取格式号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:41]`。
- 寄存器 58 的位宽取 1：MPP 的 MPEG-4 结构是 `sw_soft_rst : 1` 加 31 位保留 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h:120]`，VP8 结构把整字声明成 `reg58_soft_rest` `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:130]`；主线只有偏移 `VDPU_REG_SOFT_RESET 0x0e8` `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h:386]`，复位时写 1。

## 2. 原生布局

`VCODEC_VDPU121_LAYOUT` 的七个字段：

| 字段 | 公式 | 单位 |
|---|---|---|
| `MbWidth` | `(Width + 15) / 16` | 宏块 |
| `MbHeight` | `(Height + 15) / 16` | 宏块 |
| `Pitch` | `MbWidth × 16` | 字节 |
| `ChromaOffset` | `Pitch × MbHeight × 16` | 字节 |
| `FrameSize` | `Pitch × MbHeight × 24`，按 4096 向上取整 | 字节 |
| `SegmapSize` | `(MbWidth × MbHeight + 3) / 4`，按 64 向上取整 | 字节 |
| `DirectMvSize` | `MbWidth × MbHeight × 16`，按 64 向上取整 | 字节 |

`vcodec_vdpu121_layout(Width, Height, L)` 的参数是图像的像素宽与帧高，返回值是原因码。判定次序：L 不为 NULL 时先整块清 0；依次核宽下限（`Width < 48`）、宽上限（`Width > 1920`）、高下限（`Height < 48`）、高上限（`Height > 1088`），任一条成立即返回 `VCODEC_VDPU121_REJ_SIZE`，L 保持全 0；四条都先于任何加法，不会回绕；L 为 NULL 时到此返回 `VCODEC_VDPU121_OK`，仅核尺寸；四条都通过时按上表计算七个字段并返回 `VCODEC_VDPU121_OK`。

尺寸常量：`VCODEC_VDPU121_MIN_DIM` 48、`VCODEC_VDPU121_MAX_WIDTH` 1920、`VCODEC_VDPU121_MAX_HEIGHT` 1088、`VCODEC_VDPU121_MAX_SURFACES` 128。

原因码与 `vcodec_vdpu121_reason_name` 的短名：

| 码 | 名字 | 短名 | 条件 |
|---|---|---|---|
| 0 | `VCODEC_VDPU121_OK` | `OK` | 尺寸合法 |
| 1 | `VCODEC_VDPU121_REJ_SIZE` | `SIZE` | 宽或高小于 48，或宽大于 1920，或高大于 1088 |
| 2 及以上 | — | `?` | 未知码 |

`VCODEC_VDPU121_REJ_TOTAL` 的值是 2，表示原因码的个数；`vcodec_vdpu121_reason_name` 对不在表内的码返回 `"?"`。

## 3. 表面表项

`VCODEC_VDPU121_SURFACE` 是表面表的一项，按 DXVA 表面号记原生缓冲，大小 8 字节。

| 字段 | 类型 | 含义 |
|---|---|---|
| `Luma` | `uint32_t` | 原生缓冲的 32 位 GPU 地址，0 表示这个号没有原生缓冲 |
| `VopType` | `uint8_t` | MPEG-4：最近一次解进这块的 `vop_coding_type`（0 I、1 P、2 B）；其它格式不用 |
| `Pad[3]` | `uint8_t` | 填充，使表项对齐到 8 字节 |

`VCODEC_VDPU121_MAX_SURFACES` 是表面表的项数，取值 128。

## 4. 寄存器映像

`VCODEC_VDPU121_IMG` 是寄存器 50～158 的 109 个 32 位字，`R[VCODEC_VDPU121_IMG_INDEX(n)]` 是寄存器 n 的值；`VCODEC_VDPU121_IMG_INDEX(n)` 等于 `n − 50`。

`vcodec_vdpu121_img_init(Img, DecMode, L)` 先整块清 0，再写五个寄存器：

| 寄存器 | 取值 | 内容 |
|---|---|---|
| 53 | 格式号的低 4 位 | `VDPU121_DEC_MODE_*` 的取值，按字段宽度截断 |
| 54 | `0x3F` | 六个端序与交换位全 1 |
| 56 | `0x00100000` | 突发长度 16 |
| 57 | `0x30` | bit4 时钟门控、bit5 超时使能，bit0 启动位写 0 |
| 120 | 宏块宽 `[31:23]`、宏块高 `[18:11]`；VP8 另写 `[5:3]` = `MbWidth >> 9`、`[2:0]` = `MbHeight >> 8` | 宏块数按字段宽度截断 |

`Img` 为 NULL 时什么也不做；`L` 为 NULL 时寄存器 120 留 0，其余四个寄存器的初值仍然写入。`DecMode` 不核对取值，只取低 4 位。

### 4.1 映像发出

```
uint32_t vcodec_vdpu121_emit (const VCODEC_VDPU121_IMG *Img, uint16_t Format,
                              RKG_VID_SUB_PRIV *Priv, uint64_t ResvStart,
                              uint64_t ResvSize, VCODEC_WTAB_ERROR *WErr);
```

`Format` 取 `VCODEC_WTAB_FMT_MPEG4`（0x201）、`_H263`（0x202）、`_MPEG2`（0x205）、`_MPEG1`（0x206）或 `_VP8`（0x20A），本函数不核对格式号（见下）。`Priv` 是写表，`ResvStart`、`ResvSize` 是本进程的预留区，`ResvSize` 为 0 表示没有预留区。返回 `VCODEC_WTAB_OK` 或核对层的原因码，`WErr` 可省。

行为：

1. 头按 `vcodec_wtab_init` 初始化（单元 4、格式 `Format`）。
2. 寄存器 50～158 里跳过 55（`VCODEC_VDPU121_REG_INTERRUPT`）与 58（`VCODEC_VDPU121_REG_SOFT_RESET`），其余 107 个按偏移升序各追加一条；偏移 = 寄存器号 × 4，值是映像的对应项。
3. 值非 0、且 `vcodec_wtab_is_addr(Format, 偏移)` 为 1 时用 `vcodec_wtab_add_addr`（条目 `Flags` 的 bit0 为 1），其余用 `vcodec_wtab_add`。地址寄存器写 0 表示这一路缓冲不用。
4. `vcodec_wtab_finish` 排序并按共享头核对。

返回与 `WErr`：

| 情形 | 返回值 | `WErr` |
|---|---|---|
| 通过 | `VCODEC_WTAB_OK` | `Code` 为 `VCODEC_WTAB_OK` |
| `Img` 为空 | `VCODEC_WTAB_REJ_MAGIC` | `Field` 为 `img` |
| `Priv` 为空 | `VCODEC_WTAB_REJ_MAGIC` | `Field` 为 `priv` |
| 表满（107 条，正常不会发生） | `VCODEC_WTAB_REJ_COUNT` | 追加的 `Field` 为 `header.count`，`Value` 为条目数 |
| 核对不通过 | 原因码（`RANGE`、`FORMAT`、`IOVA_HI`、`IOVA_RESV` 等） | 共享头的 `Reg`、`Value` 与本库的 `Field` |

核对不通过的两种典型情形：格式号写 `0x300`（JPEG）时头里的单元成 5，范围变成 0x004～0x044，第一条 `0x0C8` 按 `RANGE` 拒绝；映像按别的格式初始化（寄存器 53 的低 4 位与 `Format` 的低 4 位不同）时按 `FORMAT` 拒绝，`Field` 为 `entry.dec_mode`。

## 5. MPEG-1/2 量化表

公共 Z 字形表 `vcodec_vdpu121_zigzag[64]`（`vcodec_vdpu121.h`）：第 i 项是 Z 字形次序第 i 个系数在 8x8 光栅（行优先）里的位置，MPEG-1/2 与 MPEG-4 的量化矩阵重排共用。取 H.262 的 Z 字形扫描次序（第 7.3.1 节），与 MPP `m2vd_parser.c` 的 `scanOrder[0]`、主线 `hantro_mpeg2.c` 的 `zigzag` 同一张。前 8 项是 0、1、8、16、9、2、3、10，末项 63。

MPEG-1/2 的量化表状态在 `vcodec_mpeg2.h`，四张表一律光栅次序：

| 成员 | 含义 |
|---|---|
| `Qm[4][64]` | 四张表：帧内亮度、帧间亮度、帧内色度、帧间色度，各 64 字节 |
| `HaveQm` | 1 = 收到过量化矩阵；0 = 用缺省表 |

三个函数，矩阵的更新规则照 DXVA：`bNewQmatrix[i]` 为 1 才有第 i 张的新表 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md:60-75]`。

| 函数 | 行为 |
|---|---|
| `vcodec_mpeg2_state_init(State)` | 帧内亮度与帧内色度放缺省帧内矩阵（H.262 第 6.3.11 节，首项 8、末项 83），帧间两张放全 16，`HaveQm` 清 0；State 为 NULL 时什么也不做 |
| `vcodec_mpeg2_qm_update(State, Qm)` | Qm 为 NULL（本帧没交）不变；i = 0、1 中 `bNewQmatrix[i]` 非 0 的表按 Z 字形重排替换，第 i 项进光栅的 `zigzag[i]` 位、只取低 8 位；i = 2、3 中标志非 0 的替换，否则亮度两张本帧有新表时取刚更新的亮度那张，否则不变；任一标志非 0 时 `HaveQm` 置 1。State 或 Qm 为 NULL 时不做任何事 |
| `vcodec_mpeg2_qm_write(State, Out)` | 抄出 `VCODEC_MPEG2_QTABLE_SIZE`（256）字节，次序与状态相同，不分支于 `HaveQm`；State 或 Out 为 NULL 时什么也不做 |

入口原因码与 `vcodec_mpeg2_reason_name` 的短名：

| 码 | 常量 | 短名 |
|---|---|---|
| 0 | `VCODEC_MPEG2_OK` | `OK` |
| 1 | `VCODEC_MPEG2_REJ_POINTER` | `POINTER` |
| 2 | `VCODEC_MPEG2_REJ_MODE` | `MODE` |
| 3 | `VCODEC_MPEG2_REJ_CHROMA` | `CHROMA` |
| 4 | `VCODEC_MPEG2_REJ_STRUCTURE` | `STRUCTURE` |
| 5 | `VCODEC_MPEG2_REJ_SIZE` | `SIZE` |
| 6 | `VCODEC_MPEG2_REJ_SLICE_COUNT` | `SLICE_COUNT` |
| 7 | `VCODEC_MPEG2_REJ_SLICE_RANGE` | `SLICE_RANGE` |
| 8 | `VCODEC_MPEG2_REJ_SLICE_CHOP` | `SLICE_CHOP` |
| 9 | `VCODEC_MPEG2_REJ_START_BIT` | `START_BIT` |
| 10 | `VCODEC_MPEG2_REJ_ALIGN` | `ALIGN` |
| 11 | `VCODEC_MPEG2_REJ_SURFACE` | `SURFACE` |
| 12 | `VCODEC_MPEG2_REJ_WTAB` | `WTAB` |
| 13 | `VCODEC_MPEG2_REJ_TOTAL` | — |

`VCODEC_MPEG2_REJ_TOTAL` 是原因码的个数；`vcodec_mpeg2_reason_name` 对不在表内的码返回 `"?"`。

## 6. MPEG-1/2 映像

`vcodec_mpeg2_dec_mode(Mode, Pp)` 与 `vcodec_mpeg2_img(In, DecMode, L, Img)` 的取值。映像是纯函数：先调 `vcodec_vdpu121_img_init` 写公共段与宏块数，再写下表各位；假定输入已经入口核对过（指针、模式、图像结构、片表、对齐、表面都合法），不出错、没有拒绝出口。`Pp` 只在 `Mode` 为 `BOTH` 时读，`In` 只为取表面表、片表与码流、量化表地址。

`vcodec_mpeg2_dec_mode` 的结果（寄存器 53 的格式号）：

| Mode | 结果 |
|---|---|
| `VCODEC_MPEG2_MODE_MPEG2` | `VDPU121_DEC_MODE_MPEG2`（5） |
| `VCODEC_MPEG2_MODE_MPEG1` | `VDPU121_DEC_MODE_MPEG1`（6） |
| `VCODEC_MPEG2_MODE_BOTH` | PCE 的 picture_structure（bit13:12）为 0 时 6，非 0 时 5 |

`vcodec_mpeg2_img` 写的寄存器。记号：PCE = `Pp->wBitstreamPCEelements`，`loc` = `Slices[0].dwSliceDataLocation`，`base` = `loc & ~7`，`end` = 各片 `dwSliceDataLocation + dwSliceBitsInBuffer / 8` 的最大值；场图指 `bPicStructure` 不为 3。

| 寄存器 | 取值 |
|---|---|
| 50 | `FILTERING_DIS` = 1 |
| 51 | `STREAM_LEN` = `end − base`，`INIT_QP` = 1 |
| 52 | `APF_THRESHOLD` = 8，起始宏块 0 |
| 57 | `PIC_INTERLACE_E`：MPEG-2 时 PCE bit3（progressive_frame）为 0 或场图写 1，MPEG-1 时 0；`PIC_FIELDMODE_E` = 场图；`PIC_TOPFIELD_E` = 顶场（bPicStructure == 1）；`PIC_B_E` = `bPicBackwardPrediction`；`PIC_INTER_E` = 非 I 图 |
| 61 | `In->QtableGpu` |
| 63 | 当前表面（`wDecodedPictureIndex`）的 `Luma`；底场（bPicStructure == 2）加 `L->Pitch` |
| 64 | `In->StreamGpu + base` |
| 120 | `M2_TOPFIELDFIRST_E`：帧图取 PCE bit11，场图按场对次序写——第一场是顶场（`bPicStructure` 1）为 1、是底场为 0，第二场（`bSecondField` 非 0）取同一场对的相反结构，即"是顶场"与"是第二场"异或，规则见下；`M2_ALT_SCAN_E` = PCE bit6；宏块数由 `img_init` 按 `L` 写 |
| 122 | `M2_FRAME_PRED_DCT` = PCE bit10、`M2_INTRA_VLC_TAB` = bit7、`M2_INTRA_DC_PREC` = bit15:14、`M2_CON_MV_E` = bit9、`M2_QSCALE_TYPE` = bit8、`M2_STRM_START_BIT` = `(loc & 7) × 8` |
| 131、148 | 前向参考，规则见下 |
| 134、135 | 后向参考：B 图（`bPicBackwardPrediction` 为 1）取 `wBackwardRefPictureIndex` 的表面，其余取当前表面 |
| 136 | `M2_MV_ACCURACY_FWD`、`_BWD`：MPEG-2 都为 1，MPEG-1 在 `bMVprecisionAndChromaRelation == 2` 时都为 0、否则都为 1。`M2_FCODE_FWD_HOR`、`_FWD_VER`、`_BWD_HOR`、`_BWD_VER`：MPEG-2 依次取 `wBitstreamFcodes` 的 bit15:12、11:8、7:4、3:0；MPEG-1 前向水平与垂直都取 bit15:12、后向都取 bit7:4。`M2_ALT_SCAN_FLAG_E` = PCE bit6 |

参考规则（缺失的参考填当前帧，I 图四个参考都是当前帧）：帧图与 B 图 131 = 148 = 前向；P 图第二场的场图分顶底——顶场 131 = 前向、148 = 当前帧，底场 131 = 当前帧、148 = 前向 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:125-148]`。主线用 TOP_FIELD_FIRST 判第几场，DXVA 直接给 `bSecondField`，两者等价；I 图的第二场按同一条写，结果四个都是当前帧。

场图的 `M2_TOPFIELDFIRST_E`（寄存器 120 的 bit5）不取 PCE bit11：ISO/IEC 13818-2 第 6.3.10 节把场图的这一位钉成 0，它表达不了"这对场哪一场先"，而硬件要的正是场对的次序——VDPU121 没有色度地址寄存器，底场的色度起始行由硬件按这一位自己算。本库按 DXVA 已经给全的两项推：第一场是顶场写 1、是底场写 0，第二场与第一场同值（`(bPicStructure == 1) XOR (bSecondField != 0)`）。MPP 的解析器同样把码流这一位读掉不用、按自己数的场序写 1 或 0 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:795-807]`，主线用它加 `picture_structure` 判"是不是第一场" `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:125-148]`。帧图仍取码流原值：帧图的这一位就是场序，第 6.3.10 节只把场图钉成 0。

MPEG-1 的 PCE 为 0 `[SDK: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_pictureparameters.md:238]`，按 MPEG-1 的缺省写：`frame_pred_frame_dct` = 1，其余 PCE 位（场序、扫描、量化、隔行）都为 0。

场图的宏块高按整帧计：布局 `L` 由调用方按帧高 `2 × (wPicHeightInMBminus1 + 1) × 16` 计算，一幅场图一次作业，两场写同一个原生缓冲，底场的输出地址加一行的字节数（主线加 `ALIGN(width, 16)`，与本库的 `L->Pitch` 同值 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c:117-122]`）。硬件从第一个片的起始码起自己解片头与宏块，库不用 `wMBbitOffset`、`wQuantizerScaleCode`、`wNumberMBsInSlice`。

### 6.1 入口

`vcodec_mpeg2_build(In, State, Priv, Err)` 每帧调一次：按次序核对、把量化表更新到状态副本、算布局与映像、把副本抄成 `In->QtableCpu`、发出写表（格式 `0x205` 或 `0x206`），最后把副本写回 `State`。返回 `VCODEC_MPEG2_OK` 或原因码；`Err` 可省（NULL），入口开始时把它的五项清 0。

输入成员：`Pp`、`Qm`（本帧没交量化矩阵时为 NULL）、`Slices` 与 `SliceCount`、`Mode`、`StreamGpu`、`StreamLength`、`Surfaces`（`VCODEC_VDPU121_MAX_SURFACES` 项）、`QtableGpu`、`QtableCpu`、`ResvStart` 与 `ResvSize`（写表核对用的预留区，不设时两者都为 0）。

判定次序。每一条都填原因码、字段名（`Err->Field`）与取值（`Err->Value`）：

| # | 判定 | 原因码 | 字段名 | 取值 |
|---|---|---|---|---|
| 1 | `In`、`In->Pp`、`In->Slices`、`In->Surfaces`、`In->QtableCpu`、`State`、`Priv` 依次核空指针 | `POINTER` | `in`、`pp`、`slices`、`surfaces`、`qtable_cpu`、`state`、`priv` | 0 |
| 2 | `Mode` 不是 0、1、2 | `MODE` | `mode` | `Mode` |
| 3 | `bChromaFormat` 不是 1 | `CHROMA` | `pp.chroma_format` | 该字段 |
| 4 | `bPicStructure` 不在 1～3；MPEG-1 且不为 3 | `STRUCTURE` | `pp.pic_structure` | 该字段 |
| 5 | 宽 `(wPicWidthInMBminus1 + 1) × 16` 不在 48～1920，或帧高 `(wPicHeightInMBminus1 + 1) × 16`（场图乘 2）不在 48～1088 | `SIZE` | 宽越界时 `pic.width`、否则 `pic.height` | 像素数 |
| 6 | `SliceCount` 为 0 | `SLICE_COUNT` | `slice_count` | 0 |
| 7 | 某片 `wBadSliceChopping` 非 0 | `SLICE_CHOP` | `slice.bad_slice_chopping` | 该字段 |
| 8 | 某片 `bStartCodeBitOffset` 非 0 | `START_BIT` | `slice.start_code_bit_offset` | 该字段 |
| 9 | 某片位长不是 8 的倍数 | `SLICE_RANGE` | `slice.bits_in_buffer` | 该字段 |
| 10 | 某片 `dwSliceDataLocation + dwSliceBitsInBuffer / 8` 大于 `StreamLength`，或位置比前一片小 | `SLICE_RANGE` | `slice.data_location` | 该字段 |
| 11 | `StreamGpu` 不是 8 的倍数 | `ALIGN` | `stream_gpu` | 该地址 |
| 12 | `QtableGpu` 不是 64 的倍数 | `ALIGN` | `qtable_gpu` | 该地址 |
| 13 | 当前表面号不小于 128 或该号没有原生缓冲 | `SURFACE` | `pp.decoded_picture_index` | 表面号 |
| 14 | P 与 B 图的前向、B 图的后向同样核（I 图不核两个参考） | `SURFACE` | `pp.forward_ref_index`、`pp.backward_ref_index` | 表面号 |
| 15 | 写表核对不通过 | `WTAB` | 核对层的字段名 | 核对层的取值 |

`WTAB` 另填 `Err->Reg`（出错条目的寄存器偏移）与 `Err->SubCode`（核对层的原因码，见 `vcodec_wtab.h` 的 `VCODEC_WTAB_REJ_*`）；其它原因码的这两项为 0。

成功时：`Priv` 是整份 107 条的写表（`vcodec_vdpu121_emit` 的产物），`In->QtableCpu` 是 256 字节的量化表（状态副本的四张表），`State` 换成副本（`In->Qm` 已并入，`HaveQm` 已更新）。拒绝与写表发出失败都不改 `State`；写表发出失败时 `QtableCpu` 已写过，但作业槽的辅助块不会提交。

## 7. MPEG-4 Part 2

MPEG-4 Part 2（含 H.263 短头）的量化表与 B-VOP 时间比值，接口在 `vcodec_mpeg4.h`。库没有跨帧状态：量化矩阵按规范每帧显式交（见 [design.md](design.md)），上一参考 VOP 的类型由调用方按表面号记在 `VCODEC_VDPU121_SURFACE.VopType` 里、本库只读。

`VCODEC_MPEG4_QTABLE_SIZE` 是量化表辅助缓冲的大小，取值 128；前 64 字节帧内、后 64 字节帧间，一律光栅次序。

| 函数 | 行为 |
|---|---|
| `vcodec_mpeg4_qtable(Pp, Qm, Out)` | `Pp` 的 `quant_type` 为 0 时写 MPEG-4 缺省帧内、帧间矩阵；为 1 时用公共的 `vcodec_vdpu121_zigzag` 把 `Qm->Qmatrix[0]`、`[1]` 从 Z 字形换成光栅次序（第 i 项进光栅的 `zigzag[i]` 位，字只取低 8 位）。两种情形帧内第 0 项都强制写 8。矩阵是否合规由入口判，本函数不判；`Qm` 为 NULL 时取缺省表作为确定的结果。Pp 或 Out 为 NULL 时什么也不做 |
| `vcodec_mpeg4_trb_ratios(Trb, Trd, D0, Dm1, D1)` | B-VOP 的三个时间比值（寄存器 137、138、139 的 27 位字段）：`D0 = (TRB << 27 + (TRD − 1)) / TRD`、`Dm1 = ((2·TRB − 1) << 27 + 2·(TRD − 1)) / (2·TRD − 1)`、`D1 = ((2·TRB + 1) << 27 + 2·TRD) / (2·TRD + 1)`，截断除法、64 位中间值。调用方保证 `0 < Trb < Trd`（入口对其余取值拒绝）；前提不成立时三个出参全写 0，单个出参为 NULL 时只跳过那一个 |
| `vcodec_mpeg4_img(In, L, Img)` | 由 DXVA 输入算整份映像：先 `vcodec_vdpu121_img_init`（`short_video_header` 为 1 用 `VDPU121_DEC_MODE_H263`、否则 `_MPEG4`），再写下表各位。纯函数、假定输入已经入口核对过（指针、VOP 类型、工具位、量化、尺寸、量化矩阵、片表、B-VOP 比值、对齐、表面都合法），不出错、没有拒绝出口。记号：`B` = `Slices[0].dwSliceDataLocation × 8 + bStartCodeBitOffset + wMBbitOffset`（宏块数据的绝对位号），`base` = `(B >> 3) & ~7`，`start` = `B − base × 8` |
| `vcodec_mpeg4_build(In, Priv, Out, Err)` | 每帧一次的入口：按次序核对（指针、N-VOP、VOP 类型、工具位、量化、尺寸、量化矩阵、片表、B-VOP 比值、对齐、表面），通过后算布局、写量化表（短头不写）、算映像、发出写表（MPEG-4 `0x201`、短头 `0x202`），成功时填 `Out`。判定次序与原因码见 [design.md](design.md) 的 MPEG-4 入口一节与下表 |

`vcodec_mpeg4_img` 写的寄存器：

| 寄存器 | 取值 |
|---|---|
| 50 | `FILTERING_DIS` = 1 |
| 51 | `STREAM_LEN` = `In->StreamLength − base`，`INIT_QP` = `vop_quant` |
| 52 | `APF_THRESHOLD` = 1，起始宏块 0 |
| 57 | `PIC_INTER_E` = 非 I-VOP；MPEG-4 另写 `PIC_B_E` = B-VOP、`WRITE_MVS_E` = P-VOP、`PIC_INTERLACE_E` = `interlaced`（短头这三位不写） |
| 59、153 | `M4_PFLT_TAP0..2` = −1、3、−6，`M4_PFLT_TAP3` = 20（10 位补码低位） |
| 61 | MPEG-4：`In->QtableGpu`（I、P、B 都写）；H.263 保持 0 |
| 62 | MPEG-4：`In->DirectMvGpu`（I、P、B 都写）；H.263 保持 0 |
| 63 | 当前表面（`wDecodedPictureIndex`）的 `Luma` |
| 64 | `In->StreamGpu + base` |
| 120 | MPEG-4：`M4_TOPFIELDFIRST_E` = `interlaced` 为 1 时 `top_field_first`、否则 0，宽高余数不写；H.263：`M4_MB_WIDTH_OFF` = `vop_width & 15`、`M4_MB_HEIGHT_OFF` = `vop_height & 15` |
| 122 | MPEG-4：`M4_VOP_TIME_INCR` = `vop_time_increment_resolution`、`M4_INTRADC_VLC_THR` = `intra_dc_vlc_thr`、`M4_QUANT_TYPE_1_EN` = `quant_type`；H.263 这三位写 0；两种格式都写 `M4_SYNC_MARKERS_EN` = 1 与 `M4_STREAM_START_BIT` = `start` |
| 131、148 | 前向参考：非 I-VOP 取 `wForwardRefPictureIndex` 的表面，I-VOP 写当前表面 |
| 134、135 | 后向参考：B-VOP 取 `wBackwardRefPictureIndex` 的表面，其余写当前表面（短头也写当前表面） |
| 136 | MPEG-4：`M4_PREV_PIC_TYPE`（P-VOP 取前向表面、B-VOP 取后向表面的 `VopType == 1`，I-VOP 写 0）、`M4_ROUNDING`（B-VOP 写 0，其余取 `vop_rounding_type`）、`M4_QUARTER_SAMPLE` = `quarter_sample`、`M4_FCODE_FWD_HOR/VER`（I-VOP 写 1，其余取 `vop_fcode_forward`）、`M4_FCODE_BWD_HOR/VER`（B-VOP 取 `vop_fcode_backward`，其余 0）、`M4_ALT_SCAN_FLAG_E` = `alternate_vertical_scan_flag`；H.263：`M4_PREV_PIC_TYPE`（P-VOP 取前向表面的 `VopType == 1`，I-VOP 写 0）、`M4_FCODE_FWD_HOR/VER` = 1，其余位不写 |
| 137～139 | B-VOP：`vcodec_mpeg4_trb_ratios(TRB[0], TRD[0], …)` 的三个出参依次进 137（D0）、138（Dm1）、139（D1）；其余 VOP 不写 |

`B` 的算式按 `DXVA_SliceInfo` 的通用语义推断（规范没有写码流缓冲从哪里起），与 MPP 的三段式（基地址 8 字节对齐、起始位在 64 位窗口内、长度自基准到缓冲末尾）合用；算式的取舍见 [design.md](design.md)。

入口的输入与输出结构（`VCODEC_MPEG4_BUILD_IN`、`VCODEC_MPEG4_BUILD_OUT`）与入口函数的取值见 [design.md](design.md) 与头文件注释。`Out` 只在写表发出成功后填：`Format` 是 `0x201` 或 `0x202`，`VopType` 是本帧的 `vop_coding_type`，由调用方在作业提交成功之后记到当前表面号。拒绝的原因落在某个 DXVA 成员上时，`Err.Field` 写该成员的路径（如 `pp.vop_coding_type`、`pp.sprite_enable`、`qm.bNewQmatrix[1]`、`slice.data_location`），`Err.Value` 写它的取值。

入口原因码与 `vcodec_mpeg4_reason_name` 的短名：

| 码 | 常量 | 短名 |
|---|---|---|
| 0 | `VCODEC_MPEG4_OK` | `OK` |
| 1 | `VCODEC_MPEG4_REJ_POINTER` | `POINTER` |
| 2 | `VCODEC_MPEG4_REJ_SIZE` | `SIZE` |
| 3 | `VCODEC_MPEG4_REJ_VOP_TYPE` | `VOP_TYPE` |
| 4 | `VCODEC_MPEG4_REJ_TOOL` | `TOOL` |
| 5 | `VCODEC_MPEG4_REJ_QUANT` | `QUANT` |
| 6 | `VCODEC_MPEG4_REJ_NOT_CODED` | `NOT_CODED` |
| 7 | `VCODEC_MPEG4_REJ_QMATRIX` | `QMATRIX` |
| 8 | `VCODEC_MPEG4_REJ_SLICE_COUNT` | `SLICE_COUNT` |
| 9 | `VCODEC_MPEG4_REJ_SLICE_RANGE` | `SLICE_RANGE` |
| 10 | `VCODEC_MPEG4_REJ_SLICE_CHOP` | `SLICE_CHOP` |
| 11 | `VCODEC_MPEG4_REJ_TRB` | `TRB` |
| 12 | `VCODEC_MPEG4_REJ_ALIGN` | `ALIGN` |
| 13 | `VCODEC_MPEG4_REJ_SURFACE` | `SURFACE` |
| 14 | `VCODEC_MPEG4_REJ_WTAB` | `WTAB` |
| 15 | `VCODEC_MPEG4_REJ_TOTAL` | — |

`VCODEC_MPEG4_REJ_TOTAL` 是原因码的个数；`vcodec_mpeg4_reason_name` 对不在表内的码返回 `"?"`。

## 8. VP8 帧头

布尔解码器状态 `VCODEC_VP8_BOOL`（`vcodec_vp8.h`）：

| 成员 | 含义 |
|---|---|
| `Buf`、`Len` | 第一分区的起点与字节数；越过 `Len` 的字节按 0 读 |
| `Value` | 32 位窗口，高位在内 |
| `Range` | 当前区间 |
| `Count` | 窗口低位还剩的位数 |
| `Shifts` | 已从窗口移出的位数 |
| `Pos` | 下一个待并入窗口的字节下标 |

四个函数：

| 函数 | 行为 |
|---|---|
| `vcodec_vp8_bool_init(Bool, Buf, Len)` | `Value` 取 `Buf` 前 4 字节大端拼成（不足 4 字节的位按 0），`Range` = 255、`Count` = 8、`Shifts` = 0、`Pos` = 4；`Bool` 为 NULL 时什么也不做 |
| `vcodec_vp8_bool_read(Bool, Prob)` | 解一位：`split = 1 + (((Range − 1) × Prob) >> 8)`，`Value ≥ split << 24` 时出 1、区间取下半，否则出 0、区间取上半；随后区间不足 `0x80` 时左移规格化，每移一次 `Shifts` 加 1、`Count` 减 1，`Count` 到 0 时并入 `Buf[Pos]`（越过 `Len` 按 0）并重新计 8 |
| `vcodec_vp8_bool_literal(Bool, N)` | N 位字面量：N 位、高位在前，每位概率 128；N = 0 返回 0 |
| `vcodec_vp8_bool_signed(Bool, N)` | 先读 N 位绝对值，再读一位符号（1 为负） |

一帧的解析结果 `VCODEC_VP8_HDR`（`vcodec_vp8.h`）：帧标记四项 `KeyFrame`、`Version`、`ShowFrame`、`FirstPartSize`；关键帧的尺寸与缩放 `Width`、`Height`、`HorizScale`、`VertScale`（低 14 位是尺寸、高 2 位是缩放；帧间帧这四项为 0）；`FirstPartOffset`（关键帧 10、帧间帧 3）。走读字段：`HeaderBits`（s，走完帧头时已移出的位数）、`BoolValue`、`BoolRange`、`CtrlBit = FirstPartOffset × 8 + s + 8`（控制分区续读位的绝对位号）、`Log2Parts`、`PartCount`、`PartOffset[8]`、`PartSize[8]`（各 DCT 分区自帧起点的字节偏移与长度），以及只作与 DXVA 核对与诊断的 `FilterType`、`FilterLevel`、`Sharpness`、`MbNoCoeffSkip`、`YAcQi`。`VCODEC_VP8_PROBS_SIZE` 是概率表辅助缓冲的大小，取值 1208。

`vcodec_vp8_frame_tag(Frame, Length, Hdr, Err)` 解帧标记与关键帧头，判定次序：`Length < 3` 拒绝 `FRAME_SHORT`（`frame.length`，值是帧长）；版本大于 3 拒绝 `VERSION`（`frame_tag.version`）；关键帧 `Length < 10` 拒绝 `FRAME_SHORT`，起始码不是 `9D 01 2A` 拒绝 `START_CODE`（`frame.start_code`，值是实际的三字节）；`FirstPartSize` 为 0 或加上 `FirstPartOffset` 越出帧拒绝 `PART_SIZE`（`frame_tag.first_part_size`）。成功时 `Hdr` 填帧标记、尺寸与 `FirstPartOffset`，走读字段清 0；`Err` 可省（NULL）。

`vcodec_vp8_hdr_parse(Frame, Length, Hdr, Err)` 在 `frame_tag` 之后按 RFC 6386 第 19.2 节的次序走完第一分区的帧头（次序与 MPP 的 `vp8_header_parser` 相同）：

| 段 | 读法 |
|---|---|
| 关键帧头 | `color_space`、`clamping_type` 各 1 位 |
| 分段 | `segmentation_enabled` 1 位；为 1 时读段图更新、段特征数据各 1 位，段特征数据为 1 时读段模式 1 位、四个量化段特征（标志后 7 位带符号）、四个滤波段特征（标志后 6 位带符号），段图更新为 1 时读三个树概率（标志后 8 位） |
| 滤波 | `filter_type` 1 位、`loop_filter_level` 6 位、`sharpness_level` 3 位；差值使能 1 位，为 1 时读更新标志，更新为 1 时读八个差值（标志后 6 位带符号） |
| 分区数 | `log2_nbr_of_dct_partitions` 2 位 |
| 量化 | `y_ac_qi` 7 位，五个差值各有 1 位标志（标志后 4 位带符号），次序 ydc、y2dc、y2ac、uvdc、uvac |
| 刷新 | 关键帧读 `refresh_entropy_probs` 1 位；帧间帧读刷新黄金、刷新替代各 1 位，为 0 的读 2 位拷贝项，再读两个符号偏置、`refresh_entropy_probs`、`refresh_last` 各 1 位 |
| 系数概率 | 1,056 个更新以 `vcodec_vp8_coeff_update_probs` 对应项读标志，为 1 再读 8 位 |
| 跳块 | `mb_no_coeff_skip` 1 位，为 1 再读 `prob_skip_false` 8 位 |
| 帧间余下 | `prob_intra`、`prob_last`、`prob_gf` 各 8 位；两个模式树概率段（标志后 4 个、3 个 8 位）；38 个运动矢量概率更新以 `vcodec_vp8_mv_update_probs` 对应项读标志，为 1 再读 7 位 |

走读之后的判定，接在 `frame_tag` 的五步之后：已移出的位数 s 越出第一分区拒绝 `HDR_OVERRUN`（`first_partition.bits`，值是 s）；分区大小表的终点 `FirstPartOffset + FirstPartSize + 3 × (PartCount − 1)` 越出帧拒绝 `PARTITION`（`partition.table`，值是该终点）；分区 0 起于大小表之后、逐个累加分区终点，任一终点越出帧拒绝 `PARTITION`（`partition.size`，值是该终点），最后一个分区到帧尾、长度可以为 0。成功时 `Hdr` 填 `HeaderBits`（s）、`BoolValue`（窗口高 8 位）、`BoolRange`（区间低 8 位）、`CtrlBit`、`Log2Parts`、`PartCount`、`PartOffset[0..PartCount−1]`、`PartSize[0..PartCount−1]` 与 `FilterType`、`FilterLevel`、`Sharpness`、`MbNoCoeffSkip`、`YAcQi`，其余走读字段保持 0；`Err` 可省（NULL）。

入口与解析的原因码，`vcodec_vp8_reason_name` 的短名：

| 码 | 常量 | 短名 |
|---|---|---|
| 0 | `VCODEC_VP8_OK` | `OK` |
| 1 | `VCODEC_VP8_REJ_POINTER` | `POINTER` |
| 2 | `VCODEC_VP8_REJ_FRAME_SHORT` | `FRAME_SHORT` |
| 3 | `VCODEC_VP8_REJ_VERSION` | `VERSION` |
| 4 | `VCODEC_VP8_REJ_START_CODE` | `START_CODE` |
| 5 | `VCODEC_VP8_REJ_PART_SIZE` | `PART_SIZE` |
| 6 | `VCODEC_VP8_REJ_HDR_OVERRUN` | `HDR_OVERRUN` |
| 7 | `VCODEC_VP8_REJ_PARTITION` | `PARTITION` |
| 8 | `VCODEC_VP8_REJ_SLICE` | `SLICE` |
| 9 | `VCODEC_VP8_REJ_SIZE` | `SIZE` |
| 10 | `VCODEC_VP8_REJ_ALIGN` | `ALIGN` |
| 11 | `VCODEC_VP8_REJ_TAG` | `TAG` |
| 12 | `VCODEC_VP8_REJ_DIMENSION` | `DIMENSION` |
| 13 | `VCODEC_VP8_REJ_SURFACE` | `SURFACE` |
| 14 | `VCODEC_VP8_REJ_WTAB` | `WTAB` |
| 15 | `VCODEC_VP8_REJ_TOTAL` | — |

`VCODEC_VP8_REJ_TOTAL` 是原因码的个数；`vcodec_vp8_reason_name` 对不在表内的码返回 `"?"`。

两张常量更新概率表定义在 `vcodec_vp8_hdr.c`、声明在 `vcodec_vp8.h`：`vcodec_vp8_coeff_update_probs[4][8][3][11]`（RFC 6386 第 13.4 节，1,056 项）与 `vcodec_vp8_mv_update_probs[2][19]`（第 17.2 节，38 项），帧头走读以它们的对应项读概率更新标志。

## 9. VP8 概率表与帧级寄存器

`vcodec_vp8_probs_pack(Pp, Out)` 把 DXVA 给的概率与计数抄成 `VCODEC_VP8_PROBS_SIZE`（1208）字节的概率表辅助缓冲，整表先清 0、参考没有写到的空位保持 0；`Pp` 或 `Out` 为 NULL 时什么也不做。布局与两份参考逐字节相同（主线 `hantro_vp8.c` 的 `hantro_vp8_prob_update`、MPP `hal_vp8d_vdpu2.c` 的 `hal_vp8hw_asic_probe_update`）：

| 偏移 | 内容 |
|---|---|
| 0 | `prob_skip_false`、`prob_intra`、`prob_last`、`prob_golden`、段树三支（`mb_segment_tree_probs[0..2]`），[7] 补 0 |
| 8 | 四个亮度 16x16 模式概率（`intra_16x16_prob`）、三个色度模式概率（`intra_chroma_prob`），[15] 补 0 |
| 16 | 两个上下文的 is_short（`mv[i][0]`）、sign（`mv[i][1]`）与短到长的两支（`mv[i][17]`、`mv[i][18]`），按上下文交错排 8 字节 |
| 24 | 各上下文的 `mv[i][9..16]` 八项，共 16 字节 |
| 40 | 各上下文的 `mv[i][2..8]` 七项加一个 0，共 16 字节 |
| 56 | 系数概率每组（`[i][j][k]`）的前 4 项（`[0..3]`）：96 组 × 4 字节，共 384 字节 |
| 440 | 系数概率每组的后 7 项（`[4..10]`）加一个 0：96 组 × 8 字节，共 768 字节 |

DXVA 的 `vp8_coef_update_probs`、`vp8_mv_update_probs` 名字带 update，语义是当前帧用的概率：前向概率更新是累计的，宿主每帧交的是累计后的结果 `[SDK: ext-src/ms-dxva-specs/DXVA_VPx.pdf 的 vp8_coef_update_probs、vp8_mv_update_probs 成员说明]`；本库原样抄进表里，不做累计。

关键帧的码流没有 `prob_intra`、`prob_last`、`prob_golden`，关键帧也不解 `is_inter_mb` 与参考帧选择 `[参考: ext-src/rfc6386/rfc6386.txt:6855-6858][参考: ext-src/rfc6386/rfc6386.txt:7245-7250]`，表的第 1～3 字节在关键帧上不被使用；本库按原样写调用方的值，解码探针在关键帧上给 0。MPP 的解析器只在非关键帧更新这三项，关键帧沿用上一帧间帧解出的值 `[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:967-973]`，两边在第 0 帧之后的关键帧上这三个字节不同。帧间帧硬件从这张表读这三项，两边必须相同。

`vcodec_vp8_img_lfq(Pp, Img)` 在已初始化的映像上写帧级寄存器，纯函数、假定输入已经入口核对过；`Seg` 指 `Pp->stVP8Segments`。分段各值都钳位：绝对值模式取 `Seg.segment_feature_data` 的原值、差值模式加整帧基值，钳到滤波 0～63、量化 0～127（与两份参考不同的一处，理由见 design.md）。

| 寄存器 | 取值 |
|---|---|
| 50 | `FILTERING_DIS` = `filter_level == 0`；`SKIP_MODE` = `mb_no_coeff_skip == 0` |
| 121 | `VP8_REMAIN_MV` = `version != 3`；`VP8_BILIN_MC_E` = `(version & 3) != 0` |
| 129 | 四个段的滤波强度（6 位）：不分段时段 0 = `filter_level`、其余为 0；分段且 `mb_segement_abs_delta` = 1 时取 `segment_feature_data[1][i]`，差值时取 `filter_level + segment_feature_data[1][i]` |
| 130 | `QUANT_DELTA_0` = `y1dc_delta_q`、`QUANT_DELTA_1` = `y2dc_delta_q`（5 位补码低位）；`QUANT_0`、`QUANT_1` 按段取，基值 `base_qindex` |
| 151 | `QUANT_DELTA_2` = `y2ac_delta_q`、`QUANT_DELTA_3` = `uvdc_delta_q`；`QUANT_2`、`QUANT_3` 同寄存器 130 的段 2、3 |
| 152 | `QUANT_DELTA_4` = `uvac_delta_q` |
| 132 | `FILT_TYPE` = `filter_type`、`FILT_SHARPNESS` = `sharpness_level` 恒写；`mode_ref_lf_delta_enabled` 时 `FILT_MB_ADJ_0..3` = `mode_lf_deltas[0..3]`（7 位补码低位） |
| 133 | `mode_ref_lf_delta_enabled` 时 `FILT_REF_ADJ_0..3` = `ref_lf_deltas[0..3]`，否则整字为 0 |
| 59、125～128、153～158 | `version == 0` 时写六抽头系数，其余版本这 11 个寄存器保持 0 |

六抽头系数是 RFC 6386 第 16 页的 8 行六抽头滤波器：每行第 1～4 列进 10 位字段，32 个字段按行优先依次落在寄存器 59、153、154、155、156、157、158、125、126、127（各三个，起始位 22、12、2）与 128（两个，起始位 22、12）；第 0、5 列只有 2、4、6 行非 0，进 128 的六个 2 位字段 `TAP_2_M1`、`TAP_2_4`、`TAP_4_M1`、`TAP_4_4`、`TAP_6_M1`、`TAP_6_4`。有符号值先转 `uint32_t` 再按字段宽截断，即补码低位。帧标记的版本号大于 3 已在入口拒绝，到映像层 version 只取 0～3。

## 10. VP8 映像

`vcodec_vp8_img(In, Hdr, L, Img)` 由 DXVA 输入与解析结果算整份映像：先 `vcodec_vdpu121_img_init(Img, VDPU121_DEC_MODE_VP8, L)`、再 `vcodec_vp8_img_lfq(In->Pp, Img)`，再写作业层。纯函数，假定输入已经入口核对过。`Loc` 指 `In->Slice->BSNALunitDataLocation`，一切码流偏移按 `Loc + 帧内偏移` 算、再加 8 字节对齐（帧不一定在缓冲起点；`Hdr` 是 `vcodec_vp8_hdr_parse` 的解析结果，分区布局取码流解出值）。作业层写入的寄存器：

| 寄存器 | 取值 |
|---|---|
| 64、140～144、146、147 | 分区 i（0 → 64，1～5 → 140～144，6、7 → 146、147）= `StreamGpu + ((Loc + Hdr.PartOffset[i]) & ~7)` |
| 122 | `VP8_STRM_START_BIT` = `((Loc + Hdr.PartOffset[0]) & 7) × 8`；控制分区一行另写三个字段 |
| 121 | 分区 1、2 的起始位 `((Loc + Hdr.PartOffset[i]) & 7) × 8` 进 `VP8_DCT1_START_BIT`、`VP8_DCT2_START_BIT`；`img_lfq` 写的 `VP8_REMAIN_MV`、`VP8_BILIN_MC_E` 保留 |
| 150 | 分区 3～7 的起始位进 `VP8_DCT3_START_BIT`～`VP8_DCT7_START_BIT` |
| 145 | `StreamGpu + cbase`，`c = Loc × 8 + Hdr.CtrlBit`（自帧起点的绝对位号），`cbase = (c >> 3) & ~7` |
| 122（控制分区） | `VP8_STRM1_START_BIT` = `c − cbase × 8`；`VP8_BOOL_VALUE` = `Hdr.BoolValue`、`VP8_BOOL_RANGE` = `Hdr.BoolRange` |
| 124 | `VP8_STREAM1_LEN` = `(Loc + Hdr.FirstPartOffset + Hdr.FirstPartSize) − cbase + 1`；`VP8_COEFFS_PART_AM` = `Hdr.PartCount − 1` |
| 51 | `STREAM_LEN` = Σ `Hdr.PartSize` + 3 × (`Hdr.PartCount` − 1) + `((Loc + Hdr.PartOffset[0]) & 7)` |
| 57 | 帧间帧置 `PIC_INTER_E`；`img_init` 写的时钟门控与超时位保留 |
| 61 | `In->ProbGpu` |
| 63 | 当前表面（`Pp->CurrPic.Index7Bits`）的 `Luma` |
| 131、136、137 | 关键帧三个都写当前帧；帧间帧按 `lst_fb_idx`、`gld_fb_idx`、`alt_fb_idx` 取 `Luma`，号 ≥ 0x7F 写当前帧；136 或上 `ref_frame_sign_bias_golden`（bit0）、137 或上 `ref_frame_sign_bias_altref`（bit0） |
| 149 | `In->SegmapGpu` 或上 `segmentation_enabled`（bit0）与 `update_mb_segmentation_map`（bit1） |

算式的出处与两份参考的差异（偏移加 `Loc`、分区布局取码流解出值、关键帧的参考写当前帧、两个长度的取整与加 1）见 [design.md](design.md)。

## 11. VP8 入口

`vcodec_vp8_build(In, Priv, Out, Err)` 每帧调一次，成功时把本帧的 107 条写表放进 `Priv`（头按格式号 `0x20A` 初始化），返回 `VCODEC_VP8_OK`；`Err`、`Out` 可省（NULL）。`In` 的成员见第 8 节的 `VCODEC_VP8_BUILD_IN`：DXVA 的 `Pp` 与片 `Slice`、码流缓冲的地址与 CPU 指针、表面表、本帧的概率表辅助块（`ProbGpu`、`ProbCpu`）、解码器级的分段图（`SegmapGpu`、`SegmapCpu`、`SegmapSize`）与预留区。

判定次序与各码的字段名、取值：

| 步 | 条件 | 码 | `Field`、`Value` |
|---|---|---|---|
| 1 | `In`、`Pp`、`Slice`、`StreamCpu`、`Surfaces`、`ProbCpu`、`SegmapCpu`、`Priv` 为空 | `POINTER` | 空的那个参数名，0 |
| 2 | `Slice->wBadSliceChopping` 非 0 | `SLICE` | `slice.bad_slice_chopping`，值 |
| 2 | `BSNALunitDataLocation + SliceBytesInBuffer > StreamLength`（64 位算） | `SLICE` | `slice.bytes_in_buffer`，`SliceBytesInBuffer` |
| 3 | `vcodec_vdpu121_layout(Pp->width, Pp->height)` 越界 | `SIZE` | `pic.width` 或 `pic.height`，像素数 |
| 3 | `SegmapSize < 布局的 SegmapSize` | `SIZE` | `segmap_size`，`SegmapSize` |
| 4 | `StreamGpu & 7` | `ALIGN` | `stream_gpu`，值 |
| 4 | `ProbGpu & 63` 或 `SegmapGpu & 63` | `ALIGN` | `prob_gpu` / `segmap_gpu`，值 |
| 5 | `vcodec_vp8_hdr_parse(StreamCpu + BSNALunitDataLocation, SliceBytesInBuffer)` 的拒绝 | `FRAME_SHORT`～`PARTITION` | 解析层的字段名与取值原样带出 |
| 6 | `Pp->frame_type` 与码流不符（DXVA 0 = 关键帧、1 = 帧间帧） | `TAG` | `frame_type`，码流一侧的 0 或 1 |
| 6 | `version`、`show_frame`、`first_part_size` 与码流不符 | `TAG` | 同名，码流一侧的取值 |
| 7 | 关键帧的 `width` 或 `height` 与码流不符 | `DIMENSION` | `width` / `height`，码流一侧的取值 |
| 8 | 当前表面（`CurrPic.Index7Bits`）不小于 128 或 `Luma` 为 0 | `SURFACE` | `CurrPic.Index7Bits`，表面号 |
| 8 | 帧间帧的三个参考号小于 `0x7F` 而没有原生缓冲 | `SURFACE` | `lst_fb_idx` / `gld_fb_idx` / `alt_fb_idx`，表面号 |
| 9 | 写表核对不通过 | `WTAB` | 核对层的字段名与取值；`SubCode` 是核对层原因码、`Reg` 是出错条目的偏移 |

参考号 `0x7F` 不拒绝：DXVA 用它表示"这个参考无效"，映像里写当前帧的地址。

不拒绝的比对：`log2_nbr_of_dct_partitions` 与 `Hdr.Log2Parts`、`filter_level`、`filter_type`、`sharpness_level`、`mb_no_coeff_skip`、`base_qindex` 与 `Hdr.YAcQi`，第一个不符的写进 `Out->Mismatch`（DXVA 的字段名）、`Out->MismatchHdr`（码流解出的值）、`Out->MismatchDxva`（DXVA 给的值）；全部相符时 `Mismatch` 为 NULL。

成功路径：`Out->Hdr` 是 `vcodec_vp8_hdr_parse` 的解析结果（帧标记、关键帧尺寸、布尔解码器状态、控制分区位、DCT 分区表与比对字段）；关键帧把 `SegmapCpu` 的 `SegmapSize` 字节整块清 0；`vcodec_vp8_probs_pack` 写 `ProbCpu`；`vcodec_vp8_img` 算映像；`vcodec_vdpu121_emit` 发出格式 `0x20A` 的写表。拒绝与发出失败都不改 `Out`。

## 12. 依据

寄存器字段的起始位与位宽取自下列参考源码；逐字段的行号见第 1 节的出处表。

- VP8 的码流格式与两张常量概率表：`[参考: ext-src/rfc6386/rfc6386.txt]`。
- MPP 的布尔解码器与两张概率表：`[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c]`、`[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_data.h]`。
- MPP 的 VP8 HAL（概率表打包、帧级寄存器与六抽头位置表）：`[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c]`。
- 主线 hantro 的 VP8（概率表打包与滤波、量化、六抽头的写法）：`[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_vp8.c]`、`[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_vp8_dec.c]`。
- MPP 的四份寄存器结构：`[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h]`、`[参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2_reg.h]`、`[参考: ext-src/rockchip-mpp/mpp/hal/vpu/h263d/hal_h263d_vdpu2_reg.h]`、`[参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h]`。
- 主线 hantro 的两份文件：`[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_regs.h]`、`[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_mpeg2_dec.c]`。
- 厂商内核：`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c]`。
