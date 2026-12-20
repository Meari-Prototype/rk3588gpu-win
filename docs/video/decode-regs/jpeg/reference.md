# JPEG 的接口

本文件写 rkjpegd 的寄存器定义（单元与寄存器窗口、寄存器号到写表偏移的换算、字段宏与整字寄存器常量、三组取值常量，以及逐寄存器的字段与出处），以及接口头 `vcodec_jpeg.h` 的常量、原因码与量化表、霍夫曼派生表的接口与算式，码流解析（SOS 读取、SOF 逐段走读、码流尾）、表缓冲、17 个寄存器与提交入口的接口、判定次序和写表约定。

## 1. 寄存器定义

rkjpegd 是 RK3588 上 JPEG 解码的首选单元，MPP 内部名 `VDPU720`。厂商设备树把该单元记为 `jpegd@fdb90000` 节点，`compatible` 为 `rockchip,rkv-jpeg-decoder-v1` [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4733]。寄存器窗口起于 `0xFDB90000`，共 42 个 32 位寄存器，寄存器 n 在偏移 n × 4。寄存器 0 只读，寄存器 1 的启动位由内核最后写入 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:315-334]。

`RKJPEGD_REG(n)` 把寄存器号换算成写表里的字节偏移，取值为 n × 4。`RKJPEGD_REG_LAST` 给出最后一个寄存器号 41，`RKJPEGD_REG_COUNT` 给出寄存器个数 42；偏移范围是 `0x000` 到 `0x0A4`。

`RKJPEGD_PACK(value, shift, width)` 取 value 的低 width 位后左移 shift 位；width 为 32 或更大时整字保留。`RKJPEGD_FIELD(name, value)` 按字段名取该字段的 `_SHIFT` 与 `_WIDTH` 拼出一个字段，第一个参数是不带后缀的字段名。

字段宏按 `RKJPEGD_R<号>_<MPP 字段名的大写>_SHIFT` 与 `_WIDTH` 命名，分别给起始位与位宽；MPP 字段名里的拼写原样保留，例如 `R31_RD_TOTOAL_BYTES_MODE`。字段常量只给 `_SHIFT` 与 `_WIDTH`，不给掩码宏。整字寄存器只给 `RKJPEGD_REG_<名>` 形式的寄存器常量。

寄存器 0 只读，内核读取其中的产品号；寄存器 1 的启动位由内核最后写入 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:315-334]。`rkjpegd_regs.h` 的文件头注释另把寄存器 18、32～41 标为只读的状态与性能计数寄存器。

取值常量分三组，取自 MPP 的 `hal_jpegd_vpu7xx_com.h` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.h:15-48]。

寄存器 4 的 `jpeg_mode` 给出采样格式：

| 名字 | 取值 | 含义 |
|---|---|---|
| `RKJPEGD_JPEG_MODE_400` | 0 | 4:0:0 |
| `RKJPEGD_JPEG_MODE_411` | 1 | 4:1:1 |
| `RKJPEGD_JPEG_MODE_420` | 2 | 4:2:0 |
| `RKJPEGD_JPEG_MODE_422` | 3 | 4:2:2 |
| `RKJPEGD_JPEG_MODE_440` | 4 | 4:4:0 |
| `RKJPEGD_JPEG_MODE_444` | 5 | 4:4:4 |

寄存器 2 的 `yuv_out_format` 给出输出转换：

| 名字 | 取值 | 含义 |
|---|---|---|
| `RKJPEGD_YUV_OUT_NO_TRANS` | 0 | 不转换 |
| `RKJPEGD_YUV_OUT_RGB888` | 1 | 转 RGB888 |
| `RKJPEGD_YUV_OUT_RGB565` | 2 | 转 RGB565 |
| `RKJPEGD_YUV_OUT_NV12` | 3 | 转 NV12 |
| `RKJPEGD_YUV_OUT_YUYV` | 4 | 转 YUYV |

寄存器 2 的 `scaledown_mode` 给出缩小比例：

| 名字 | 取值 | 含义 |
|---|---|---|
| `RKJPEGD_SCALEDOWN_OFF` | 0 | 不缩小 |
| `RKJPEGD_SCALEDOWN_HALF` | 1 | 缩小到二分之一 |
| `RKJPEGD_SCALEDOWN_QUARTER` | 2 | 缩小到四分之一 |
| `RKJPEGD_SCALEDOWN_EIGHTH` | 3 | 缩小到八分之一 |

各寄存器的字段与出处见下表。宏名省去前缀 `RKJPEGD_` 与后缀 `_SHIFT`、`_WIDTH`；括号里是起始位到最高位；寄存器 19～29 保留，不给宏。

| 寄存器 | 偏移 | 宏（字段按起始位从低到高） | 出处 |
|---|---|---|---|
| 0 | `0x000` | `R0_MINOR_VER`（7:0）、`R0_BIT_DEPTH`（8）、`R0_PROD_NUM`（31:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:23-26] |
| 1 | `0x004` | `R1_DEC_E`（0）、`R1_DEC_IRQ_DIS`（1）、`R1_DEC_TIMEOUT_E`（2）、`R1_BUF_EMPTY_E`（3）、`R1_BUF_EMPTY_RELOAD_P`（4）、`R1_SOFT_RST_EN_P`（5）、`R1_DEC_IRQ_RAW`（6）、`R1_WAIT_RESET_E`（7）、`R1_DEC_IRQ`（8）、`R1_DEC_RDY_STA`（9）、`R1_DEC_BUS_STA`（10）、`R1_DEC_ERROR_STA`（11）、`R1_DEC_TIMEOUT_STA`（12）、`R1_DEC_BUF_EMPTY_STA`（13）、`R1_SOFT_REST_RDY`（14）、`R1_BUF_EMPTY_FORCE_END_FLAG`（15）、`R1_CARE_STRM_ERROR_E`（16）、`R1_LOW_DELAY_OUT_STA`（17）、`R1_LKT_OPERATION_ERROR_STA`（18）、`R1_LKT_MODE_INT_STA`（19）、`R1_LKT_FORCE_STOP_STA`（20）、`R1_LKT_NODE_INT_STA`（21）、`R1_LKT_ERR_STOP_STA`（22）、`R1_LKT_DATA_ERR_STA`（23） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:30-53][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:46-62] |
| 2 | `0x008` | `R2_IN_ENDIAN`（0）、`R2_IN_SWAP32_E`（1）、`R2_IN_SWAP64_E`（2）、`R2_STR_ENDIAN`（3）、`R2_STR_SWAP32_E`（4）、`R2_STR_SWAP64_E`（5）、`R2_OUT_ENDIAN`（6）、`R2_OUT_SWAP32_E`（7）、`R2_OUT_SWAP64_E`（8）、`R2_OUT_CBCR_SWAP`（9）、`R2_OUT_BYTE_SWAP`（10）、`R2_SCALEDOWN_MODE`（13:12）、`R2_TIME_OUT_MODE`（16）、`R2_FORCE_SOFTREST_VALID`（17）、`R2_FBC_E`（20）、`R2_ALLOW_16X8_CP_FLAG`（21）、`R2_FBC_FORCE_UNCOMPRESS`（22）、`R2_BGR_SEQUENCE`（23）、`R2_FILL_DOWN_E`（24）、`R2_FILL_RIGHT_E`（25）、`R2_DEC_OUT_SEQUENCE`（26）、`R2_YUV_OUT_FORMAT`（29:27）、`R2_YUV2RGB_REC`（30）、`R2_YUV2RGB_RANGE`（31） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:58-85][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:65] |
| 3 | `0x00C` | `R3_PIC_WIDTH_M1`（15:0）、`R3_PIC_HEIGHT_M1`（31:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:90-91] |
| 4 | `0x010` | `R4_JPEG_MODE`（2:0）、`R4_PIXEL_DEPTH`（6:4）、`R4_QTABLES_SEL`（9:8）、`R4_HTABLES_SEL`（13:12）、`R4_DRI_E`（15）、`R4_DRI_MCU_NUM_M1`（31:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:95-104] |
| 5 | `0x014` | `R5_Y_HOR_VIRSTRIDE`（15:0）、`R5_UV_HOR_VIRSTRIDE`（31:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:108-109] |
| 6 | `0x018` | `R6_Y_VIRSTRIDE`（31:4） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:114] |
| 7 | `0x01C` | `R7_QTBL_LEN`（4:0）、`R7_HTBL_MINCODE_LEN`（12:8）、`R7_HTBL_VALUE_LEN`（21:16）、`R7_Y_HOR_VIRSTRIDE_H`（24） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:118-124] |
| 8 | `0x020` | `R8_STRM_START_BYTE`（3:0）、`R8_STREAM_LEN`（31:4） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:129-130] |
| 9 | `0x024` | `RKJPEGD_REG_QTBL_BASE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:133] |
| 10 | `0x028` | `RKJPEGD_REG_HTBL_MINCODE_BASE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:135] |
| 11 | `0x02C` | `RKJPEGD_REG_HTBL_VALUE_BASE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:137] |
| 12 | `0x030` | `RKJPEGD_REG_STRM_BASE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:139] |
| 13 | `0x034` | `RKJPEGD_REG_DEC_OUT_BASE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:141] |
| 14 | `0x038` | `R14_ERROR_PRC_MODE`（0）、`R14_STRM_R0_ERR_MODE`（2:1）、`R14_STRM_R1_ERR_MODE`（4:3）、`R14_STRM_FFFF_ERR_MODE`（6:5）、`R14_STRM_OTHER_MARK_MODE`（8:7）、`R14_STRM_DRI_SEQ_ERR_MODE`（9）、`R14_HFM_FORCE_STOP`（20:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:144-151] |
| 15 | `0x03C` | `R15_STRM_R0_MARKER`（7:0）、`R15_STRM_R0_MASK`（15:8）、`R15_STRM_R1_MARKER`（23:16）、`R15_STRM_R1_MASK`（31:24） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:156-159] |
| 16 | `0x040` | `R16_DEC_CLKGATE_E`（0）、`R16_DEC_STRM_GATE_E`（1）、`R16_DEC_HUFFMAN_GATE_E`（2）、`R16_DEC_IZQ_GATE_E`（3）、`R16_DEC_IDCT_GATE_E`（4）、`R16_BUSIFD_GATE_E`（5）、`R16_POST_PRS_GATE_E`（6）、`R16_DEC_SRAM_GATE_E`（7） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:164-171] |
| 17 | `0x044` | `R17_LOW_DELAY_OUTPUT`（16:0） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:178] |
| 18 | `0x048` | `R18_LOW_DELAY_OUTPUT_STATUS`（16:0） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:180] |
| 30 | `0x078` | `R30_AXI_PERF_WORK_E`（0）、`R30_AXI_PERF_CLR_E`（1）、`R30_AXI_PERF_FRM_TYPE`（2）、`R30_AXI_CNT_TYPE`（3）、`R30_RD_LATENCY_ID`（7:4）、`R30_RD_LATENCY_THR`（19:8） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:187-192] |
| 31 | `0x07C` | `R31_ADDR_ALIGN_TYPE`（1:0）、`R31_AR_CNT_ID_TYPE`（2）、`R31_AW_CNT_ID_TYPE`（3）、`R31_AR_COUNT_ID`（7:4）、`R31_AW_COUNT_ID`（11:8）、`R31_RD_TOTOAL_BYTES_MODE`（12） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:197-202] |
| 32 | `0x080` | `R32_MCU_POS_X`（15:0）、`R32_MCU_POS_Y`（31:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:207-208] |
| 33 | `0x084` | `R33_STREAM_DRI_SEQ_ERR_STA`（0）、`R33_STREAM_R0_ERR_STA`（1）、`R33_STREAM_R1_ERR_STA`（2）、`R33_STREAM_FFFF_ERR_STA`（3）、`R33_STREAM_OTHER_MARK_ERR_STA`（4）、`R33_HUFFMAN_MCU_CNT_L`（8）、`R33_HUFFMAN_MCU_CNT_M`（9）、`R33_HUFFMAN_EOI_WITHOUT_END`（10）、`R33_HUFFMAN_END_WITHOUT_EOI`（11）、`R33_HUFFMAN_OVERFLOW`（12）、`R33_HUFFMAN_BUF_EMPTY`（13）、`R33_FIRST_ERROR_IDX`（19:16） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:212-225] |
| 34 | `0x088` | `R34_RD_MAX_LATENCY_NUM_CH0`（15:0） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:230] |
| 35 | `0x08C` | `RKJPEGD_REG_PERF_RD_LATENCY_SAMP_NUM`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:234] |
| 36 | `0x090` | `RKJPEGD_REG_PERF_RD_LATENCY_ACC_SUM`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:236] |
| 37 | `0x094` | `RKJPEGD_REG_PERF_RD_AXI_TOTAL_BYTE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:238] |
| 38 | `0x098` | `RKJPEGD_REG_PERF_WR_AXI_TOTAL_BYTE`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:240] |
| 39 | `0x09C` | `RKJPEGD_REG_PERF_WORKING_CNT`（整字） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:242] |
| 40 | `0x0A0` | `R40_BUS_STATUS_FLAG`（18:0） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:245] |
| 41 | `0x0A4` | `R41_WORK_STATUS_FLAG`（17:0） | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:250] |

寄存器 17、18 按 MPP 注释给 17 位字段。

## 2. 量化表与霍夫曼派生表

### 2.1 接口头的常量与原因码

`vcodec_jpeg.h` 只包含 C 标准头、`<windows.h>`、`<dxva.h>` 与 `rk3588gpu_wddm.h`，不包含 `vcodec_vdpu121.h`。

| 常量 | 取值 | 含义 |
|---|---|---|
| `VCODEC_JPEG_SAMP_420`、`_422`、`_444` | 0、1、2 | 采样格式，由解码 profile 定 |
| `VCODEC_JPEG_OUT_NV12`、`_YUY2` | 103、107 | 解码输出格式，取 `DXGI_FORMAT_NV12`、`DXGI_FORMAT_YUY2` 的值 |
| `VCODEC_JPEG_TABLE_SIZE` | 1280 | 表缓冲的字节数 |
| `VCODEC_JPEG_MIN_DIM`、`VCODEC_JPEG_MAX_DIM` | 16、4096 | 宽与高的界（像素） |

原因码依次为 `VCODEC_JPEG_OK` 0、`_REJ_POINTER` 1、`_REJ_COMPONENTS` 2、`_REJ_BIT_DEPTH` 3、`_REJ_SIZE` 4、`_REJ_SAMPLING` 5、`_REJ_OUTPUT` 6、`_REJ_MULTI_SCAN` 7、`_REJ_ALIGN` 8、`_REJ_SCAN` 9、`_REJ_SOS_PARAM` 10、`_REJ_SOF` 11、`_REJ_QTABLE` 12、`_REJ_HUFFMAN` 13、`_REJ_STREAM_TAIL` 14、`_REJ_WTAB` 15，`_REJ_TOTAL` 为 16。`vcodec_jpeg_reason_name` 回原因码名去掉前缀 `VCODEC_JPEG_` 或 `VCODEC_JPEG_REJ_` 的短名（`OK`、`POINTER` 等），16 及更大的码回 `?`。

出错结构 `VCODEC_JPEG_ERROR` 有五个成员：`Code` 是原因码，`Field` 是出错的字段名，`Value` 是它的取值；`Reg` 与 `SubCode` 只在 `Code` 为 `VCODEC_JPEG_REJ_WTAB` 时有效，分别是出错条目的寄存器偏移与写表核对层的原因码。

库读的三个 DXVA 结构的大小与布局由 `vcodec_jpeg_tbl.c` 的静态断言核对：`DXVA_PicParams_MJPEG` 64 字节，`DXVA_QMatrix_MJPEG` 512 字节（`quantvals[4][64]`，每项 16 位），`DXVA_HuffmanTable_MJPEG` 2176 字节（`bits_ac[4][16]`、`table_ac[4][256]`、`bits_dc[4][16]`、`table_dc[4][256]`，AC 在前、DC 在后，`bits_dc` 在偏移 1088）[SDK: um\dxva.h:1824-1856]。

### 2.2 量化表转光栅

`void vcodec_jpeg_qtbl_raster (const uint16_t Zz[64], uint16_t Raster[64])` 对 i = 0～63 写 `Raster[zigzag[i]] = Zz[i]`，`zigzag` 是 T.81 图 A.6 的 Z 字形次序（第 i 个系数在 8×8 块里的光栅位置）。

DXVA 的量化表按 DQT 原样给出，Z 字形次序，每项 16 位："This array is filled directly from the DQT marker of the input MJPEG bitstream. The order of entries is the same as defined in the standard JPEG DQT marker: zig-zag scan order. All values are stored in 16-bit WORDs" [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:56]。硬件按光栅次序读：MPP 写表缓冲时按 `table_tmp[zzOrder[i]] = q[i]` 换算 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:23-31]，`zzOrder` 与本库的 Z 字形表逐项相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_common.h:46-51]。

### 2.3 霍夫曼派生表

`void vcodec_jpeg_huff_derive (const uint8_t Bits[16], uint16_t MinCode[16], uint8_t Acc[16])` 由一张霍夫曼表的 BITS（`Bits[j]` 是码长 j + 1 的码字个数，即 DHT 的 L(j+1)）算硬件读的两组值：

1. `code = 0`，`addr = 0`。
2. 对 j = 0～15：`MinCode[j] = code`；`code += Bits[j]`；`addr += Bits[j]`；`Acc[j] = addr`；`code <<= 1`。
3. `MinCode[0]` 改写为 `Bits[15] != 0 ? MinCode[15] + Bits[15] − 1 : MinCode[15]`。

`MinCode[j]` 是码长 j + 1 的第一个码字（T.81 图 C.2 的码字生成规则），`Acc[j]` 是码长不超过 j + 1 的码字累计个数。码长 1 的第一个码字总是 0，硬件不读这一格，第 3 步把它改写为码长 16 的最后一个码字。`code` 与 `MinCode` 按 16 位运算，`Acc` 取低 8 位；合法的 DC 表至多 12 个码字，AC 表至多 162 个。

算法与 MPP 的 `jpegd_vpu7xx_write_htbl` 相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:84-111]。MPP 对"本码长没有码字"取 `max(code, MinCode[j−1] << 1)`；第 2 步的 `code` 在进入码长 j + 1 时等于 `(MinCode[j−1] + Bits[j−1]) << 1`，不小于 `MinCode[j−1] << 1`，两式结果相同。MPP 把 `Acc` 两两拼进 16 位字写表缓冲（低字节是偶数下标）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:140-154]，因此每项占一个字节。

四张缺省表的派生结果：

| 表 | `MinCode[0..15]` | `Acc[0..15]` |
|---|---|---|
| K.3（亮度 DC） | `0xFF80`、0、2、`0xE`、`0x1E`、`0x3E`、`0x7E`、`0xFE`、`0x1FE`、`0x3FE`、`0x7FC`、`0xFF8`、`0x1FF0`、`0x3FE0`、`0x7FC0`、`0xFF80` | 0、1、6、7、8、9、10、11、12、12、12、12、12、12、12、12 |
| K.4（色度 DC） | `0xFFE0`、0、6、`0xE`、`0x1E`、`0x3E`、`0x7E`、`0xFE`、`0x1FE`、`0x3FE`、`0x7FE`、`0xFFE`、`0x1FFC`、`0x3FF8`、`0x7FF0`、`0xFFE0` | 0、3、4、5、6、7、8、9、10、11、12、12、12、12、12、12 |
| K.5（亮度 AC） | `0xFFFE`、0、4、`0xA`、`0x1A`、`0x3A`、`0x78`、`0xF8`、`0x1F6`、`0x3F6`、`0x7F6`、`0xFF4`、`0x1FF0`、`0x3FE0`、`0x7FC0`、`0xFF82` | 0、2、3、6、9、11、15、18、23、28、32、36、36、36、37、162 |
| K.6（色度 AC） | `0xFFFE`、0、4、`0xA`、`0x18`、`0x38`、`0x78`、`0xF6`、`0x1F4`、`0x3F6`、`0x7F6`、`0xFF4`、`0x1FF0`、`0x3FE0`、`0x7FC2`、`0xFF88` | 0、2、3、5、9、13、16、20、27、32、36、40、40、41、43、162 |

### 2.4 缺省表

DXVA 说明页规定主机不给量化表或霍夫曼表结构时，加速器用 T.81 附录 K 的缺省表："If DXVA_QMatrix_MJPEG is left unspecified by the host, the accelerator shall use the default quantization table as specified in Annex K of the JPEG specification" [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:62]；霍夫曼表一页是同一句 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_huffmantable_mjpeg.md:74]，按上下文指霍夫曼表。

`vcodec_jpeg_tbl.c` 存六张表，按表号排列：

| 表号 | 量化表 | DC 霍夫曼表 | AC 霍夫曼表 |
|---|---|---|---|
| 0 | 表 K.1（亮度），光栅次序 | 表 K.3：BITS `0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0`，HUFFVAL 0～11 | 表 K.5：BITS `0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7D`，162 个 HUFFVAL |
| 1 | 表 K.2（色度），光栅次序 | 表 K.4：BITS `0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0`，HUFFVAL 0～11 | 表 K.6：BITS `0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77`，162 个 HUFFVAL |

表 K.1、K.2 在 T.81 里按 8×8 的行列给出，即光栅次序，写表缓冲时不再换算；K.1 首行 16、11、10、16、24、40、51、61，K.2 首行 17、18、24、47、99、99、99、99 [参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 147 页（PDF 页码），K.1 节]；表 K.3、K.4 的码长与本表的 BITS 相符 [参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 153 页（PDF 页码），K.3.1 节]。表 K.3～K.6 的 BITS 与 HUFFVAL 与 MPP 缺 DHT 时装入的标准表逐项相同 [参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:608-674]。

## 3. 码流解析

本节三个函数在 `vcodec_jpeg.c`，只看码流的字节，不判 DXVA 字段；是否拒绝由入口决定。段的语法按 T.81：标记是 `FF` 后跟一个不为 `00`、`FF` 的字节，标记前可有任意个填充字节 `FF`（B.1.1.2）[参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 35 页（PDF 页码），B.1.1.2 节]；段长是标记之后的 2 字节大端数，含段长本身、不含标记。

### 3.1 SOS 读取

`uint32_t vcodec_jpeg_sos_parse (const uint8_t *Buf, uint32_t Length, uint32_t Off, VCODEC_JPEG_SOS *Sos, VCODEC_JPEG_ERROR *Err)` 读 `Buf` 偏移 `Off` 处的 SOS 段。`Off` 取 DXVA 的 `scanOffset[0]`："byte offset from the start of the bitstream buffer of the SOS marker (inclusive)" [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_picparams_mjpeg.md:80]。

SOS 段的语法（T.81 B.2.3）：`FF DA`、`Ls`（2 字节大端）、`Ns`、`Ns` 组 `(Cs, Td << 4 | Ta)`、`Ss`、`Se`、`Ah << 4 | Al`，`Ls = 6 + 2 × Ns` [参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 41-42 页（PDF 页码），B.2.3 节与表 B.3]。判定次序：

| 次序 | 条件 | 原因码 | `Field` | `Value` |
|---|---|---|---|---|
| 1 | `Off + 4 > Length` | `VCODEC_JPEG_REJ_SCAN` | `pp.scan_offset` | `Off` |
| 2 | `Buf[Off]`、`Buf[Off + 1]` 不是 `FF DA` | `VCODEC_JPEG_REJ_SCAN` | `sos.marker` | 两字节按大端拼成的值 |
| 3 | `Ls < 6`，或 `Off + 2 + Ls > Length`，或 `Ls != 6 + 2 × Ns` | `VCODEC_JPEG_REJ_SCAN` | `sos.length` | `Ls` |

先判 `Ls` 不小于 6 且整段在缓冲内，再读 `Ns`，因此读 `Ns` 与各分量时不越出 `Length`。成功时填 `Sos`：`Ls`、`Ns`、前 4 组的 `Cs[j]`、`TdTa[j]`（其余填 0）、`Ss`、`Se`、`AhAl`，`EntropyOffset = Off + 2 + Ls`（熵编码段的起点）。`Ns` 是否为 1 或 3、`Ss`/`Se`/`AhAl` 是否为基线的 0、63、0，由入口判。

### 3.2 SOF 逐段走读

`uint32_t vcodec_jpeg_sof_walk (const uint8_t *Buf, uint32_t ScanOffset, VCODEC_JPEG_SOF *Sof)` 从 SOI 起按段长逐段走到 `ScanOffset`，返回 1 表示找到 SOF 并填 `Sof`，返回 0 表示没有可核的 SOF。调用方已在 `ScanOffset` 处读出 SOS，`Buf` 至少有 `ScanOffset + 4` 字节；函数读到的字节都在开头两字节与 `[2, ScanOffset)` 内。

1. `Buf[0]`、`Buf[1]` 不是 `FF D8`（SOI）：回 0。
2. `P = 2`。当 `P + 4 ≤ ScanOffset` 时逐段：
   1. `Buf[P]` 不是 `FF`：回 0。
   2. `Buf[P + 1]` 是 `FF`（填充字节）：`P += 1`，继续。
   3. 段长 `L` 取 `Buf[P + 2..P + 3]`；`L < 2` 或 `P + 2 + L > ScanOffset`：回 0。
   4. 标记是 `C0`～`CF` 中除 `C4`（DHT）、`C8`（JPG，保留）、`CC`（DAC）以外的一个（T.81 表 B.1 的 SOF0～SOF15）[参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 36 页（PDF 页码），表 B.1]：`L < 8` 或 `L != 8 + 3 × Nf`（T.81 表 B.2 的 `Lf`）时回 0；否则记下 `Marker`、`Precision`（`P`）、`Nf` 与前 4 个分量的 `C`、`H`（高 4 位）、`V`（低 4 位），其余填 0。多个 SOF 以最后一个为准。
   5. `P += 2 + L`。
3. 循环结束时 `P != ScanOffset`：回 0；否则回"是否记下过 SOF"。

帧头的语法（T.81 B.2.2）：`SOFn`、`Lf`、`P`、`Y`、`X`、`Nf`、`Nf` 组 `(C, H << 4 | V, Tq)`，`Lf = 8 + 3 × Nf` [参考: ext-src/itu-t81-w3c/itu-t81.pdf 第 39-40 页（PDF 页码），B.2.2 节与表 B.2]。`Sof` 的 `C`、`H`、`V` 依次取自偏移 `P + 10 + 3i`、`P + 11 + 3i` 的高 4 位与低 4 位。

### 3.3 码流尾

`uint32_t vcodec_jpeg_tail (uint8_t *Buf, uint32_t Length, uint32_t Capacity, uint32_t Entropy, uint32_t AppendAt, uint32_t *DataEnd, uint32_t *Appended, VCODEC_JPEG_ERROR *Err)` 定码流的数据末尾 `DataEnd`。`Length` 是码流字节数，`Capacity` 是缓冲容量，`Entropy` 是熵编码段起点，`AppendAt` 是缺 EOI 时补的位置（入口给 `scanOffset[0] + scanSize[0]`，`scanSize[0]` 为 0 时给 `Length`），不大于 `Length`。

1. 从 `Length − 2` 往下到 `Entropy`，找第一个 `Buf[p] = FF`、`Buf[p + 1] = D9`。找到：`DataEnd = p + 2`，`Appended = 0`，返回 `VCODEC_JPEG_OK`，缓冲不变。
2. `AppendAt < Entropy`：`VCODEC_JPEG_REJ_STREAM_TAIL`，`Field` `stream.tail`，`Value` = `AppendAt`。
3. `end = AppendAt + 2`，`hw = Entropy & ~15`，`aligned = hw + ((end − hw + 15) & ~15)`。`aligned > Capacity`：`VCODEC_JPEG_REJ_STREAM_TAIL`，`Field` `stream.capacity`，`Value` = `aligned`；缓冲不变。
4. 在 `AppendAt` 写 `FF D9`，`[end, aligned)` 清 0；`DataEnd = end`，`Appended = 1`。

`hw` 与 `aligned` 是硬件读码流的范围：码流基址取熵编码段起点向下对齐到 16 字节，`stream_len` 按 `DataEnd − hw` 向上取整到 16 字节读 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:339-352]，补进去的两字节与读到的余量都要落在缓冲以内。

testorig.jpg（5770 字节）的取值：SOS 在 609，`Ls` 12，`Ns` 3，`TdTa` 依次 `0x00`、`0x11`、`0x11`，`EntropyOffset` 623；SOF0 在 158，分量 (1,2,2)、(2,1,1)、(3,1,1)；EOI 在末尾，`DataEnd` 5770。去掉末尾的 EOI 后在 5768 补 `FF D9`，`hw` 608，`aligned` 5776。

## 4. 表缓冲与寄存器

本节两个函数假定输入已经核对过（分量数 1 或 3、表号不大于 1、行距除以 16 不超过 `0xFFFF` 等），不再判定、不返回错误。

### 4.1 表缓冲

`void vcodec_jpeg_tbl_write (const DXVA_PicParams_MJPEG *Pp, const DXVA_QMatrix_MJPEG *Qm, const DXVA_HuffmanTable_MJPEG *Huff, const VCODEC_JPEG_SOS *Sos, uint8_t Out[1280])` 在 `vcodec_jpeg_tbl.c`，先把 `Out` 整块清 0，再对分量 j = 0 ～ `numComponents − 1` 各写一组：

| 区 | 分量 j 的位置 | 内容 |
|---|---|---|
| 量化区 | `128 × j` 起 128 字节 | 64 个 `uint16_t`（小端，光栅次序）。`Qm` 非空时取 `quantvals[quantizationTableSelector[j]]` 经 `vcodec_jpeg_qtbl_raster` 换算；`Qm` 为 NULL 时表号 0 取表 K.1、1 取表 K.2 |
| min code 区 | `384 + 96 × j` 起 96 字节 | DC 表的 `MinCode[16]`（`uint16_t`，小端）、DC 表的 `Acc[16]`（16 字节）、AC 表的 `MinCode[16]`、AC 表的 `Acc[16]`，由 `vcodec_jpeg_huff_derive` 计算 |
| 值区 | `704 + 192 × j` 起 192 字节 | 字节 0～11 是 DC 表的 HUFFVAL，16～177 是 AC 表的 HUFFVAL，其余为 0 |

- 分量 j 的 DC 表号取 `Sos->TdTa[j] >> 4`，AC 表号取 `Sos->TdTa[j] & 15`。
- `Huff` 非空时 DC 表取 `bits_dc[Td]`、`table_dc[Td]` 的前 12 字节，AC 表取 `bits_ac[Ta]`、`table_ac[Ta]` 的前 162 字节，第一维是表号；`Huff` 为 NULL 时 DC 表号 0、1 取表 K.3、K.4，AC 表号 0、1 取表 K.5、K.6。DXVA 说明页把 `table_ac[j][i]` 的 i、j 说反了（"value associated with each Huffman code j for Huffman table slot I"）[参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_huffmantable_mjpeg.md:60]，结构声明 `[4][256]` 的第一维只能是表号 [SDK: um\dxva.h:1848-1856]。
- 未写的分量组与各区之间的空隙保持 0。单分量时只写第 0 组。

布局与 MPP 的表缓冲常量相同：量化区 `8 × 8 × 2 × 3` = 384 字节，min code 区 `16 × 3 × 2 × 3` = 288 字节、按 64 字节对齐占 320 字节，值区 `16 × 12 × 3` = 576 字节，合计 1,280 字节 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.h:68-74]。各组按帧的分量次序写，不按表号；min code 区每组的次序与 MPP 写霍夫曼表的次序相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:140-166]。MPP 让第三个分量复用第二个分量的霍夫曼表 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:71-78]，本库按 Cr 自己的 Td/Ta 写第三组，理由见 [design.md](design.md)。

### 4.2 寄存器 1～17

`void vcodec_jpeg_regs (const VCODEC_JPEG_BUILD_IN *In, const VCODEC_JPEG_SOS *Sos, uint32_t DataEnd, uint32_t Regs[17])` 在 `vcodec_jpeg.c`，`Regs[i]` 是寄存器 i + 1（偏移 `0x004 + 4i`）。每个字段用 `RKJPEGD_FIELD(<宏名>, 值)` 拼，按字段宽截断；表里未列的字段写 0。

先定几个中间量（`Gray` 即 `numComponents == 1`）：

| 量 | 取值 |
|---|---|
| `JPEG_MODE` | `Gray` 为 0（4:0:0）；否则按 `Sampling`：4:2:0 为 2，4:2:2 为 3，4:4:4 为 5 |
| `YUV_OUT_FORMAT` | 4:0:0 或 4:2:0 为 0（不转换）；4:2:2 输出 NV12 为 3、输出 YUY2 为 4；4:4:4 为 3 |
| `fill_bottom` | `JPEG_MODE` 为 4:2:2、4:4:4 或 4:0:0，且 `height % 16` 在 1～8 |
| `fill_right` | `JPEG_MODE` 为 4:4:4 或 4:0:0，且 `width % 16` 在 1～8 |
| `QTABLES_SEL` | `Gray` 为 1，否则 3 |
| `HTABLES_SEL` | `Gray` 为 1；三分量时 `Sos->TdTa[2] == Sos->TdTa[1]` 为 2，否则 3 |
| `hw` | `Sos->EntropyOffset & ~15` |

| 寄存器 | 偏移 | 取值 |
|---|---|---|
| 1 | `0x004` | `DEC_TIMEOUT_E` 1、`BUF_EMPTY_E` 1，即 `0x0000000C`；启动位 `DEC_E` 为 0，由内核最后一笔写 |
| 2 | `0x008` | `YUV_OUT_FORMAT`；`FILL_DOWN_E`：4:2:0 不转换或转 NV12 时 1，否则 `fill_bottom`；`FILL_RIGHT_E` = `fill_right` |
| 3 | `0x00C` | `PIC_WIDTH_M1` = `width − 1`，`PIC_HEIGHT_M1` = `height − 1` |
| 4 | `0x010` | `JPEG_MODE`、`QTABLES_SEL`、`HTABLES_SEL`；`restartInterval` 非 0 时 `DRI_E` 1、`DRI_MCU_NUM_M1` = `restartInterval − 1` |
| 5 | `0x014` | `Y_HOR_VIRSTRIDE` = `OutputPitch / 16`；`UV_HOR_VIRSTRIDE` 在 NV12 且非 `Gray` 时同值，YUY2 或 `Gray` 时 0 |
| 6 | `0x018` | `OutputChromaOffset` 原值；YUY2 时 0。字段 `Y_VIRSTRIDE` 从 bit4 起、以 16 字节为单位，寄存器原值即字节数 |
| 7 | `0x01C` | `QTBL_LEN` = `QTABLES_SEL × 8 − 1`，`HTBL_MINCODE_LEN` = `HTABLES_SEL × 6 − 1`，`HTBL_VALUE_LEN` = `HTABLES_SEL × 12 − 1`，`Y_HOR_VIRSTRIDE_H` 0 |
| 8 | `0x020` | `STRM_START_BYTE` = `EntropyOffset & 15`，`STREAM_LEN` = `(((DataEnd − hw + 15) & ~15) − 1) >> 4` |
| 9 | `0x024` | `TableGpu`（量化区） |
| 10 | `0x028` | `TableGpu + 384`（min code 区） |
| 11 | `0x02C` | `TableGpu + 704`（值区） |
| 12 | `0x030` | `StreamGpu + hw` |
| 13 | `0x034` | `OutputGpu` |
| 14 | `0x038` | `ERROR_PRC_MODE` 1、`STRM_FFFF_ERR_MODE` 2、`STRM_OTHER_MARK_MODE` 2，即 `0x00000141` |
| 15 | `0x03C` | 0 |
| 16 | `0x040` | 八个自动门控使能全为 1，即 `0x000000FF` |
| 17 | `0x044` | 0 |

三个表长以 16 字节为单位、减 1：每块量化表 128 字节即 8 个单位，每组 min code 96 字节即 6 个，每组值 192 字节即 12 个。MPP 在 `HTABLES_SEL` 为 2 时按 `(分量数 − 1) × 6 − 1` 算 min code 长度，为 1 或 3 时按 `分量数 × 6 − 1` 算，本库的单分量与三分量下两式同值 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:304-327]。

取值照 MPP 的 `setup_output_fmt` 与 `jpegd_gen_regs`：寄存器 1 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:167-169]，补齐位 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:147-152]，表选择与重启间隔 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:178-193]，行距 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:215-302]，码流与表地址 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:339-354]，寄存器 14、16 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:356-361]。与 MPP 不同之处（启动位、表选择、行距与色度偏移的来源、`Y_HOR_VIRSTRIDE_H`、输出格式）及理由见 [design.md](design.md)。

testorig.jpg（227×149，4:2:0）输出到行距 256、色度偏移 49152 的 NV12 时，17 个寄存器依次为 `0x0000000C`、`0x01000000`、`0x009400E2`、`0x00002302`、`0x00100010`、`0x0000C000`、`0x00170B17`、`0x0000142F`、`0x30000000`、`0x30000180`、`0x300002C0`、`0x10000260`、`0x40000000`、`0x00000141`、0、`0x000000FF`、0（`StreamGpu` `0x10000000`、`TableGpu` `0x30000000`、`OutputGpu` `0x40000000`；`hw` 608，`STRM_START_BYTE` 15，`STREAM_LEN` 322）。

### 4.3 4:4:0 的图

本库不出 `JPEG_MODE` 4（4:4:0）。三分量的采样格式只能是 `Sampling` 的三个取值，由解码 profile 定；D3D11 的 MJPEG 与 JPEG 解码 profile 只有 4:2:0、4:2:2、4:4:4（另有 MJPEG 4:4:4:4）[SDK: um\d3d11.h:10078-10084]，没有 4:4:0。

- 能逐段走读到 SOF 时，4:4:0 的图（分量 0 为 1×2，分量 1、2 为 1×1）在入口第 11 步按 `VCODEC_JPEG_REJ_SOF` 拒绝，字段 `sof.sampling`，取值 `0x1211`。三个 `Sampling` 期望的分量 0 依次是 2×2、2×1、1×1，都不是 1×2，因此任何 profile 下都拒绝，不写寄存器。
- 读不到可核的 SOF 时（缓冲不从 SOI 起，或段长对不上 SOS），库按 profile 的采样写 `JPEG_MODE`，4:4:0 的数据会按 2、3 或 5 解码，结果不对 [推断]。这是调用方的 profile 与码流不符的情形，库没有依据判断。
- MPP 接受 4:4:0：解析器按 SOF 的采样因子 1×2、1×1、1×1 定为 `JPEGDEC_YUV440`，输出格式 `MPP_FMT_YUV440SP`，宽 `% 16` 在 1～8 时置 `fill_right` [参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:108-118]；HAL 写 `JPEG_MODE` 4 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:204-206]。不转换时 `UV_HOR_VIRSTRIDE` 是亮度行距的两倍（与 4:4:4 同一分支）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:236-240]，转 NV12 时与亮度行距同值 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:252-253]。这几项是按源码推算的取值，没有在对照台上运行 MPP 核对 [推断]。
- 两边对 4:4:0 的寄存器无从比较：本库拒绝，不出写表。对照台的已知差异 `jpeg-nv12-uv-stride` 只在 `JPEG_MODE` 为 5 时放通，与 4:4:0 无关。
- 没有实测：对照台的 JPEG 只有内置段，探针的 `-jpeg -file` 只解一张、不比对整段参照，`-jpegreject` 的四张图里没有 4:4:0；本机 `ext-src\jpeg-testimages`、`chromium-jpeg-testimages`、`jpeg-restart-420`、`ms-camera-photo-jpeg-refs`、`intel-mediasdk-mjpeg-enc`、`intel-vpl-gpu-rt-mjpeg-enc` 下按 SOF 走读的 24 张 JPEG 里也没有 4:4:0 的图。

## 5. 提交入口

`uint32_t vcodec_jpeg_build (const VCODEC_JPEG_BUILD_IN *In, RKG_VID_SUB_PRIV *Priv, VCODEC_JPEG_BUILD_OUT *Out, VCODEC_JPEG_ERROR *Err)` 每帧调用一次。输入的 `Pp`、`StreamCpu`、`TableCpu` 与 `Priv` 不能为空；`Qm`、`Huff` 可空，分别表示使用 T.81 的缺省量化表与霍夫曼表。`StreamCpu` 必须可写，因为缺 EOI 时入口会在 `StreamCapacity` 允许的余量里补 `FF D9` 并清 0 到 16 字节对齐。

入口先清空非空的 `Out` 与 `Err`，再按下列次序判定。任一拒绝立即返回，不再执行后续步骤；`Err.Code` 与返回值是同一个 `VCODEC_JPEG_REJ_*` 原因码。除写表拒绝外，`Err.Reg` 与 `Err.SubCode` 为 0。

| 次序 | 核对内容与动作 | 原因码、`Field` 与 `Value` |
|---|---|---|
| 1 | `In`、`Pp`、`StreamCpu`、`TableCpu`、`Priv` 依次判空 | `POINTER`；字段依次为 `in`、`pp`、`stream.cpu`、`table.cpu`、`priv`，值为 0 |
| 2 | `numComponents` 必须为 1 或 3 | `COMPONENTS`，`pp.num_components`，实际分量数 |
| 3 | `bitDepth` 必须为 8 | `BIT_DEPTH`，`pp.bit_depth`，实际位深 |
| 4 | 宽、高依次核对，都必须在 16～4096 | `SIZE`，`pp.width` 或 `pp.height`，实际尺寸 |
| 5 | `Sampling` 必须为 0～2 | `SAMPLING`，`sampling`，实际值 |
| 6 | 依次核对输出格式、`OutputGpu`、行距与色度偏移 | 都为 `OUTPUT`；字段依次为 `output_format`、`output_gpu`、`output_pitch`、`output_chroma_offset`，值为相应的输入值 |
| 7 | `scanSize[1..3]` 必须全为 0 | `MULTI_SCAN`，`pp.scan_size`，第一个非 0 项的下标 |
| 8 | `StreamGpu` 必须 16 字节对齐，`TableGpu` 必须 64 字节对齐 | `ALIGN`，`stream_gpu` 或 `table_gpu`，实际地址 |
| 9 | 调 `vcodec_jpeg_sos_parse(StreamCpu, StreamLength, scanOffset[0])` | 原样返回 `SCAN` 及其字段与取值 |
| 10 | 依次核对 SOS 的分量数、基线参数、分量号与表号 | `SOS_PARAM`；详见下表 |
| 11 | `vcodec_jpeg_sof_walk` 找到 SOF 时核对其标记、精度、分量数与采样因子 | `SOF`；找不到可核的 SOF 时不判，详见下表 |
| 12 | 核对各分量的量化表选择子与选中的量化表 | `QTABLE`；详见下表 |
| 13 | `Huff` 非空时，核对各分量用到的 DC、AC 表 | `HUFFMAN`；详见下表 |
| 14 | 定 `AppendAt` 并调 `vcodec_jpeg_tail` | 原样返回 `STREAM_TAIL` 及其字段与取值 |
| 15 | 写表缓冲、算 17 个寄存器并发出写表 | 写表核对失败返回 `WTAB`，另填 `SubCode` 与 `Reg` |

第 6 步的输出规则如下，按表中从上到下的次序执行：

1. `OutputFormat` 必须为 `VCODEC_JPEG_OUT_NV12`（103）或 `VCODEC_JPEG_OUT_YUY2`（107）；YUY2 只接受三分量 4:2:2。
2. `OutputGpu & 63` 必须为 0。
3. `OutputPitch` 必须为 16 的倍数，不小于 `align16(width) × (YUY2 ? 2 : 1)`，且 `OutputPitch / 16` 不超过 `0xFFFF`。
4. NV12 的 `OutputChromaOffset` 必须为 16 的倍数，且不小于 `OutputPitch × align16(height)`；YUY2 的该字段必须为 0。乘法的中间值按 64 位计算。

第 10～13 步的字段与取值如下：

| 步骤 | 条件 | `Field` 与 `Value` |
|---|---|---|
| 10 | `Ns != numComponents` | `sos.ns`，`Ns` |
| 10 | `Ss`、`Se`、`AhAl` 不是 0、63、0 | 依次为 `sos.ss`、`sos.se`、`sos.ahal`，实际值 |
| 10 | 分量 j 的 `Cs != componentIdentifier[j]` | `sos.component_id`，SOS 里的 `Cs` |
| 10 | 任一分量的 Td 或 Ta 大于 1 | `sos.table`，该分量的 `TdTa` 字节 |
| 11 | `Marker != 0xC0` | `sof.marker`，`Marker` |
| 11 | `Precision != 8` | `sof.precision`，`Precision` |
| 11 | `Nf != numComponents` | `sof.components`，`Nf` |
| 11 | 三分量时，分量 1、2 不是 1×1，或分量 0 不符合 profile 的采样因子 | `sof.sampling`，`H0 << 12 \| V0 << 8 \| H1 << 4 \| V1`；4:2:0 期望分量 0 为 2×2，4:2:2 为 2×1，4:4:4 为 1×1 |
| 12 | 选择子大于 3，或 `Qm` 为空而选择子大于 1 | `pp.qtable_selector`，选择子 |
| 12 | `Qm` 非空而选中的 64 项全为 0 | `qmatrix.empty`，表号 |
| 13 | 用到的 DC 或 AC 表的 BITS 全为 0 | `huffman.empty`，DC 为表号，AC 为 `0x10 \| 表号` |
| 13 | DC 的 BITS 之和大于 12 | `huffman.dc_count`，码字总数 |
| 13 | AC 的 BITS 之和大于 162 | `huffman.ac_count`，码字总数 |

`AppendAt` 在 `scanSize[0]` 非 0 时取 `min(scanOffset[0] + scanSize[0], StreamLength)`，否则取 `StreamLength`；加法按 64 位计算。`vcodec_jpeg_tail` 先从数据末尾往前找 EOI，只有找不到时才在 `AppendAt` 补 EOI。第 14 步是第一次可能改写码流的地方，因此此前的所有拒绝都不改调用方的码流；容量不足也在写入之前拒绝。

码流尾成功后，入口依次调用 `vcodec_jpeg_tbl_write` 写 `TableCpu`、`vcodec_jpeg_regs` 算寄存器，再调 `vcodec_wtab_init(Priv, VCODEC_WTAB_FMT_JPEG)`。格式 `0x300` 对应单元 5。入口对偏移 `0x004`～`0x044` 逐个追加，共 17 条，包括值为 0 的寄存器；值非 0 且 `vcodec_wtab_is_addr(0x300, 偏移)` 为 1 时调 `vcodec_wtab_add_addr`，否则调 `vcodec_wtab_add`。最后调 `vcodec_wtab_finish` 排序并按共享规则核对。正常输入的地址条目是 `0x024`、`0x028`、`0x02C`、`0x030`、`0x034` 五条。

追加或最终核对失败时，`Err.Field` 与 `Err.Value` 取 `VCODEC_WTAB_ERROR` 的同名字段，`Err.SubCode` 取其 `Code`，`Err.Reg` 是出错条目的偏移；最终核对取 `VCODEC_WTAB_ERROR.Reg`。写表失败可能发生在补 EOI 之后，补写的字节都在调用方给出的码流余量里。

全部成功后填非空的 `Out`：`Gray = (numComponents == 1)`，`EntropyOffset = Sos.EntropyOffset`，`EoiAppended` 取码流尾函数的 `Appended`。`Gray` 为 1 时硬件只写亮度，调用方负责把 NV12 色度填为 `0x80`。

## 6. 依据

- 单元、设备树节点与兼容字符串取自厂商设备树 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4733]。
- 寄存器窗口、寄存器个数、只读与由内核写入的寄存器，以及寄存器 1 的位取自厂商内核 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:315-334][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:46-62]。
- 字段位域与逐寄存器的出处取自 MPP 的 `JpegRegSet` 结构 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:21-254]。
- 三组取值常量取自 MPP 的公共取值定义 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.h:15-48]。
