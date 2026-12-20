# JPEG 编码的设计

本文件写 JPEG 编码库（`VID-ENC-JPEG`）的工作原理与设计选择。本文件先写标准表（四类数值表的来源、两处换序的分工与生成自检）、头和量化表、输入与裁剪、分段、寄存器映像、写表与结果判定；末两节是要上板核对的推断与设计选择。

## 概述

VEPU121 的四个核各自独立运行一次 JPEG 编码作业。库在用户态把一次编码的配置换成 JFIF 头与每段 184 个寄存器的映像，发成写表交内核核对与写入；熵编码段由硬件接在头之后写，码流的拼接由调用方做。库是纯 C，不分配内存、不写日志、没有全局可写状态。

## 标准表

库用四类数值表，数据是 T.81 附录 K 的标准表与图 A.6 的 Z 字形次序，生成在 `venc_jpeg_tables.c`，声明在 `venc_jpeg.h`：

| 表 | 内容 | 用途 |
|---|---|---|
| `venc_jpeg_k1`、`venc_jpeg_k2` | T.81 表 K.1、K.2 的基准量化表，各 64 项，光栅次序 | 质量换量化表的基数 |
| `venc_jpeg_zigzag` | Z 字形序号到光栅序号的映射，64 项（T.81 图 A.6） | 写 DQT 段时换序 |
| `venc_jpeg_hw_reorder` | 光栅序号到量化表寄存器 4 项装填序号的映射，64 项 | 写量化表寄存器时换序 |
| `venc_jpeg_dc_l_bits` 等 8 张 | T.81 表 K.3（亮度 DC）、K.5（亮度 AC）、K.4（色度 DC）、K.6（色度 AC）的 BITS 与 HUFFVAL | 拼 DHT 段 |

- 来源是 MPP 的 `hal_jpege_hdr.c`（`jpege_luma_quantizer`、`jpege_chroma_quantizer`、`zigzag`、`dc_li`、`dc_vij`、`ac_li`、`ac_vij`）与 `hal_jpege_base.c` 的 `qp_reorder_table`；这两个文件是 Apache-2.0，生成的 `.c` 保留 MPP 的版权行与许可声明，其余标识符与注释按本库自写。MPP 的量化表注释写"from RFC435 spec"，内容即 T.81 的 K.1、K.2 `[参考: ext-src/rockchip-mpp/mpp/hal/common/jpeg/hal_jpege_hdr.c:316-339]`。
- 两份参考都把两张基准量化表存成光栅次序、写两处时各自换序：MPP 写 DQT 取 `qtable[zigzag[i]]`（`write_jpeg_dqt_header`），写寄存器取 `qtables[0][qp_reorder_table[...]]`（`hal_jpege_vepu2_v2.c` 的 `hal_jpege_vepu2_gen_regs`）[参考: ext-src/rockchip-mpp/mpp/hal/common/jpeg/hal_jpege_hdr.c:717][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:557-569]。本库照这个分工：一张光栅表两处换序，两处不会不一致。
- MPP 的霍夫曼表与 T.81 K.3.3 一节抽出的字节、与 libjpeg 写出的 DHT 逐项相同；MPP 的 `zigzag` 与按图 A.6 生成的次序相同（三方对照由参考脚本完成，取法见 [testing.md](testing.md)）。K.3～K.6 的 BITS 之和依次 12、162、12、162，两张 DC 的 HUFFVAL 都是 0～11 `[参考: ext-src/itu-t81-w3c/itu-t81.pdf]`（第 162～163 页，K.3.3 一节，页码按 PDF 页序）。

### 生成与自检

`venc_jpeg_tables_import.py` 从 MPP 源码读数组生成 `venc_jpeg_tables.c`，参数与 H.264 一侧的导入脚本相同（`-m` 选 MPP 根、`-o` 选输出、`--check` 只比较不写）。`--check` 与提交的文件逐字节一致，来源改了会报错而不是悄悄生成别的表。生成前做结构自检，任一不过就报错退出、不生成：

| 自检项 | 期望 |
|---|---|
| K.1 的首、末项 | 16、99 |
| K.2 的首、末项 | 17、99 |
| `zigzag` | 与按 T.81 图 A.6 生成的次序一致（脚本内生成：第 s 条反对角线 s = 0～14，s 为偶数时行号从大到小） |
| `qp_reorder_table` | 0～63 的一个排列，前 16 项为 `0, 8, 16, 24, 1, 9, 17, 25, 32, 40, 48, 56, 33, 41, 49, 57` |
| 四张 BITS 之和 | 12、162、12、162，且等于对应 HUFFVAL 的项数 |
| 两张 DC 的 HUFFVAL | 都是 0～11 |

脚本不读 T.81 的 PDF（不依赖 PyMuPDF）；表与规范的一致性由三方对照保证，导入脚本只做结构自检。

## 头与量化表

质量到量化表用 IJG 的非线性换算，与主线 `hantro_jpeg.c` 的 `jpeg_set_quality`、MPP `hal_jpege_hdr.c` 的 `qfactor_to_qf_table` 相同：`s = Q < 50 ? 5000 / Q : 200 - 2 × Q`（整数除），`q = clip((base × s + 50) / 100, 1, 255)`，base 为 `venc_jpeg_k1`（亮度）或 `venc_jpeg_k2`（色度）。Q50 时两张表就是 K.1、K.2 本身，Q1 全 255、Q100 全 1。调用方给的两张表（`Quality` 为 0 时）不换算直接用；质量的越界按边界值算（小于 1 按 1、大于 100 按 100），配置的核对与拒绝由 `venc_jpeg_plan` 做。

量化表寄存器每个 32 位字装 4 项、首项在高字节，项的装填次序按 `venc_jpeg_hw_reorder`：主线 `rockchip_vpu2_hw_jpeg_enc.c` 的 `rockchip_vpu2_jpeg_enc_set_qtable` 把重排后的表按大端 32 位字写入，并注明量化表寄存器必须成块连续写；写表按偏移升序发出，满足。亮度在 `0x000 + 4i`、色度在 `0x040 + 4i`（i = 0～15）。

头的次序照主线 `hantro_jpeg.c` 的头模板：SOI → APP0（JFIF 1.01、单位 0、密度 1:1、无缩略图；`VENC_JPEG_F_NO_APP0` 时不写）→ 一段 DQT 两张表（0 号亮度、1 号色度，各 64 项按 `venc_jpeg_zigzag` 换成 Z 字形次序，MPP `write_jpeg_dqt_header` 同样取 `qtable[zigzag[i]]`）→ SOF0（高 2 字节、宽 2 字节按编码方向：旋转 90°/270° 时宽高互换，照 MPP `mpp_enc_impl.c` 的 `proc_prep_cfg` 与 `hal_jpege_hdr.c` 的 `write_jpeg_SOFO_header`；Y 采样 0x22 用表 0，Cb、Cr 采样 0x11 用表 1）→ DRI（分段时；位置照 MPP `hal_jpege_hdr.c` 的 `write_jpeg_RestartInterval`，在 SOF0 与 DHT 之间）→ 四个 DHT 段（亮度 DC、亮度 AC、色度 DC、色度 AC）→ COM 补齐 → SOS。

头长由 `venc_jpeg_header_size` 按标志与有无 DRI 计算，COM 段补到 8 字节的倍数：不含 COM 的头长 L，`p = (-L) mod 8`，p 在 1～3 时加 8（按 FF FE、两字节长度域、其余为数据字节的写法，段最短 4 字节，长度域最小 2）。四种头长：

| 头 | 长度 |
|---|---|
| 有 APP0 无 DRI | 624（与主线 `hantro_jpeg.h` 的 `JPEG_HEADER_SIZE` 相同） |
| 有 APP0 有 DRI | 632 |
| 无 APP0 无 DRI | 608 |
| 无 APP0 有 DRI | 616 |

头由库写进输出缓冲的开头，熵编码段由硬件从紧接头的 8 字节对齐地址写（主线 `rockchip_vpu2_jpeg_enc_set_buffers` 的输出地址 = 缓冲 + 头长；主线头模板的注释写明用 COM 段补齐，使 SOS 段的载荷 8 字节对齐直接交给硬件），因此 `0x0CC`、`0x0D0` 与 `0x0F0` 的起始位偏移都写 0，分段与不分段同一写法，不走 MPP 的"头余字节"路径。`venc_jpeg_header` 先核计划里的头长与按标志、Dri 计算的一致、缓冲装得下，任一不符返回 0、一字节都不写：计划与头必须出自同一组参数，返回 0 让调用方不会把半个头交给硬件。

## 输入与裁剪

编码方向：`Rotation` 为 90 或 270 时编码宽 `We = Height`、编码高 `He = Width`，否则 `We = Width`、`He = Height`。宽高上下限、分段计划的宏块数（`Plan->MbW`、`Plan->MbH`）与头里 SOF0 的宽高按编码方向计算；输入行距、平面偏移、硬件寄存器 `0x0F0` 的右侧与底部填充（`x_fill`、`y_fill`）以及 `0x19C` 的宏块宽高均按旋转前的输入方向（`Width`、`Height`）计算。原因：在 MPP 中，调用方设置的输入尺寸存于 `prep.width_set` 与 `prep.height_set`，`proc_prep_cfg` 在旋转 90°/270° 时先将其互换为编码方向尺寸 `prep.width` 与 `prep.height` 并传入 `syntax->width`、`syntax->height`（`write_jpeg_SOFO_header` 直接写入 SOF0），随后 `hal_jpege_vepu2_gen_regs` 在旋转分支将其交换回旋转前的输入方向尺寸，再计算输入行长、`x_fill`、`y_fill` 与 `0x19C` 的宏块宽高 `[参考: ext-src/rockchip-mpp/mpp/base/mpp_enc_cfg.c:102-103][参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_impl.c:566-578][参考: ext-src/rockchip-mpp/mpp/codec/enc/jpeg/jpege_api_v2.c:232-239][参考: ext-src/rockchip-mpp/mpp/hal/common/jpeg/hal_jpege_hdr.c:721-738][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:396-421,522-526]`；本库的 `Cfg->Width` 与 `Cfg->Height` 本身即为未旋转的输入方向尺寸，硬件按输入方向读取图像并在内部旋转输出，若在 `0x0F0` 与 `0x19C` 中再次交换宽高，硬件会将输入缓冲按错误宽高越界读取并旋转错位（开发板实测 640×480 旋转 90°、270° 亮度 PSNR 跌至 16.12 dB）。

六种输入的每像素字节数与行距对齐，取自 MPP `vepu_common.c` 的 `get_vepu_pixel_stride`（硬件按 8 个像素一行读输入）：

| 输入 | 每像素字节数 | 行距（字节）须为它的倍数 | 平面 |
|---|---|---|---|
| NV12 | 1 | 8 | Y；CbCr 在 `Plane1Offset` |
| I420 | 1 | 16 | Y；Cb 在 `Plane1Offset`、Cr 在 `Plane2Offset`，色度行距 = `Stride / 2` |
| YUY2、UYVY | 2 | 16 | 一个 |
| BGRA、RGBA | 4 | 32 | 一个 |

- 行长寄存器 `0x0F4` 的行长字段 14 位（`VEPU121_INPUT_INFO_ROW_LEN_MASK`），行距除以每像素字节数不得超过 16383。
- 行距不满足要求时拒绝，不照 MPP 向上对齐后继续编：MPP 的 `get_vepu_pixel_stride` 打一行告警后把行距向上对齐，但向上对齐出的行距与缓冲的实际行距不同，编出的图错位；本库拒绝时给出字段名与取值，由调用方决定行距。
- I420 的色度行距是亮度的一半，色度平面的偏移照 MPP `vepu_common.c` 的 `get_vepu_offset_cfg`（Cb 在 `hor_stride × ver_stride`，Cr 再加四分之一张）。
- 平面偏移须是 8 的倍数：`0x0F4` 的亮度、色度起始字节余数字段各 3 位，偏移不是 8 的倍数时余数装不下。
- 平面偏移的下限按输入方向的 `align16(Height)` 行算：硬件按 16 行的宏块读输入，底部填充行数虽由 `0x0F0` 告知，是否真的不读没有原文 [推断]，本库要求分配盖住整个宏块行。NV12 的 `Plane1Offset ≥ Stride × align16(Height)`；I420 的 `Plane1Offset` 同式，`Plane2Offset ≥ Plane1Offset + (Stride / 2) × (align16(Height) / 2)`。本项目的 NV12 纹理高度按 64 对齐、探针的分配按 16 对齐，都满足。
- 格式用不到的平面偏移必须是 0（YUY2、UYVY、BGRA、RGBA 的两个偏移，NV12 的 `Plane2Offset`）：偏移非 0 说明调用方把它当另一格式给了，按 `plane1_offset` / `plane2_offset` 拒绝。
- 裁剪填充：`x_fill = (align16(Width) − Width) / 4`（余下的列由头里的宽度裁掉）、`y_fill = align16(Height) − Height`，按旋转前的输入方向计算并写进 `0x0F0`（寄存器映像一节写取值）。

## 分段

配置核对通过后由 `venc_jpeg_plan` 给出分段计划。段数取调用方的 `MaxParts`（1～4，对应 VEPU121 的四个核；可用的核数由内核开关 `VideoJpegeCores` 定，可以少于 4）。下列任一成立时不分段（一段，`Dri = 0`）：

| 条件 | 依据 |
|---|---|
| `MaxParts < 2` | 仅有一个核可用 |
| `Rotation` 不为 0 | 旋转时分段须沿输入图像的水平列切分，而 MPP 的 `multi_core_start` 在 270° 分支中当末段较短时输入水平偏移式下溢为负 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:661-680]`；单核旋转路径自洽，旋转时整张图采用单段作业 |
| `We × He ≤ 1280 × 720` 且（`He ≤ 720` 或 `We ≤ 720`） | MPP `hal_jpege_vepu2_get_task` 的小图条件，逐字相同 |
| `MbW × ceil(MbH / N) > 0xFFFF` | DRI 的 `Ri` 是 16 位（T.81 B.2.4.4），放不下每段的宏块数时不分段；MPP 没有这一判（4 段时最大 511 × 128 = 65408，放得下），段数为 2、3 时 8176 宽的图放不下 |

分段时每段 `per = ceil(MbH / N)` 行，末段取余数，行数为 0 的段不计入（`Parts` 是实际段数，`FirstRow[k]` 是各段首行的行号）；`Dri = MbW × per`，写进头里的 DRI 段与各段作业的重启间隔。段数为 4 时每段行数与 MPP 的 `ALIGN(mb_h, 4) / 4` 相同。

每段输出缓冲的建议大小 `PartCap[k] = align(MbW × 16 × Rows[k] × 16 × 2, 4096)`：按本段每像素 2 字节估，4096 对齐。两份参考都按每像素 2 字节：主线 `rockchip_vpu_hw.c` 的 JPEG 编码格式 `.max_depth = 2`（`hantro_v4l2.c` 的缺省 `sizeimage = header_size + 宽 × 高 × max_depth`），MPP `hal_jpege_vepu2_get_task` 为第 1～3 段各分配 `width × height / 2` 字节（4 段时每段约 2 字节/像素）。纹理细、质量高的输入可能超出建议值：输出缓冲满（`0x1B4` 的 bit5）时，GPU 内核驱动按带状态的完成回写结果环且不复位引擎，库返回 `VENC_JPEG_RES_STATUS`，由调用方扩大余量重新编码。

判定次序与各拒绝的出参（原因码、字段名、取值）见 `venc_jpeg.h` 的 `venc_jpeg_plan` 注释与 [reference.md](reference.md)；同时违反两项时先判编号小的。

## 寄存器映像

每段一个作业，作业的输入是 184 个寄存器的映像（`VENC_JPEG_IMG`，`R[n]` 是核窗口内偏移 `n × 4` 的寄存器）。`venc_jpeg_img` 按计划与本步传入的地址写出第 `Part` 段的映像：先整个清 0，再写用到的寄存器——未用到的写 0，不依赖上一作业留下的值（照 MPP `hal_jpege_vepu2_gen_regs` 先清 0 再写整套）。`Plan` 假定来自同一个 `Cfg` 的 `venc_jpeg_plan`，不重核配置，只核本步新传入的段号、两个地址与容量（同一组参数核两遍，两处次序不同时原因会互相矛盾）；判定次序与各拒绝的出参见 `venc_jpeg.h` 与 [reference.md](reference.md)。地址须非 0 且 8 的倍数（写表的地址条目同一要求）；输入地址还要核"基址加平面偏移加本段偏移"不超出 32 位——地址寄存器 32 位，超出即回卷，硬件按回卷后的地址读内存。

| 偏移 | 写入 | 出处 |
|---|---|---|
| `0x000`～`0x07C` | 亮度、色度量化表各 16 个字（`venc_jpeg_qtab_regs`，取 `Plan->QtabY`、`Plan->QtabC`） | 头与量化表一节 |
| `0x0C0` | `InGpu + FirstRow × 16 × Stride` | MPP `multi_core_start` 的输入偏移 |
| `0x0C4` | NV12：`InGpu + Plane1Offset + FirstRow × 8 × Stride`；I420：`InGpu + Plane1Offset + FirstRow × 8 × Stride / 2`；其余格式 0 | MPP `get_vepu_offset_cfg`（色度偏移按半行数推进） |
| `0x0C8` | I420：`InGpu + Plane2Offset + FirstRow × 8 × Stride / 2`；其余格式 0 | 同上 |
| `0x0CC`、`0x0D0` | 0（输出起点 8 字节对齐，没有头余字节） | 头与量化表一节 |
| `0x0D4` | `OutCap`，从 `OutGpu` 起可写的字节数 | 主线 `rockchip_vpu2_jpeg_enc_set_buffers` 的 `size_left` |
| `0x0D8` | `0x00001000`（AXI burst 长度 16） | MPP `hal_jpege_vepu2_gen_regs` |
| `0x0F0` | 裁剪填充：`x_fill` 在位 5～4（列数以 4 像素为单位），末段再并 `y_fill`（位 3～0），非末段写 0（底部填充行属于末段，照 MPP `multi_core_start` 不旋转的一支）；`x_fill`、`y_fill` 按旋转前的输入方向计算；起始位偏移（位 21～16）写 0 | 输入与裁剪一节 |
| `0x0F4` | `Stride / Bpp`（每像素字节数按输入格式 1、1、2、2、4、4） | 输入与裁剪一节 |
| `0x128` | 输入格式码在位 7～4（I420 0、NV12 1、YUY2 2、UYVY 3、BGRA 与 RGBA 7），旋转字段在位 3～2（不旋转 0，旋转取 `VENC_JPEG_ROT_FIELD_*`） | MPP `vepu_common.h` 的 `VEPU_FMT_*` 与 `gen_regs` |
| `0x134` | `OutGpu`，本段熵编码段的起点（第 0 段 = 输出缓冲 + `HdrSize`） | 主线 `rockchip_vpu2_jpeg_enc_set_buffers` 的输出地址 |
| `0x17C`～`0x184` | BT.601 全范围的转换系数 A 19589、B 38443、C 7504、E 37008、F 46740（低、高半字装法见 `vepu121_regs.h`），六种输入都写 | 设计选择表第 10 条 |
| `0x188` | RGB 分量的位掩码（最高有效位的位号）：BGRA 写 R 23、G 15、B 7（`0x00070F17`），RGBA 写 R 7、G 15、B 23（`0x00170F07`），其余格式 0；R、G、B 依次装进低、中、高三个 5 位域 | 本节"BGRA 与 RGBA 的掩码" |
| `0x19C` | 不旋转时本段行数 `Rows[Part]` 在位 28～20、宏块宽 `MbW` 在位 16～8；旋转（单段）时输入方向的宏块高 `ceil(Height / 16)` 在位 28～20、宏块宽 `ceil(Width / 16)` 在位 16～8；帧内 1 与 JPEG 2 在低位；bit0 启动位写 0，由内核写 | MPP `gen_regs` 的编码控制 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:396-405,522-526]` |
| `0x1A4` | 输入按 8、16、32 位交换三位（bit31～bit29）加输出交换恒写 7（位 28～26）：YUV 输入三位全开（`0xFC000000`），BGRA、RGBA 只开 32 位（`0x3C000000`） | MPP `vepu_common.c` 的 `swap_8_in`、`swap_16_in`、`swap_32_in` |
| `0x1AC` | 非末段写 bit24（段末以重启标记收尾）加标记 `0xFFD0 + Part`，末段只写标记；位 23～16（段内重启的宏块行数）恒 0 | MPP `multi_core_start`；恒 0 见设计选择表第 7 条 |
| `0x1B4` | 时钟门控加超时中断使能（`0x00001400`），非末段再并片完成中断使能 bit16（`0x00011400`） | MPP `gen_regs`（门控与超时）；片完成只在非末段见设计选择表第 6 条 |

分段时第 0 段与第 k 段同一写法：段 0 的输出接在头之后（同一块缓冲），其余段各写一块 4096 对齐的区域；库只给每段的起点（`OutGpu`）与余量（`OutCap`），拼接由调用方做。两边写进本段寄存器的余量取法不同：MPP 的第 0 段取整块输出缓冲减去头长、其余段取各段自己缓冲的大小（`multi_core_start`），本库每段取调用方给这一段缓冲的容量；调用方的输出缓冲装得下各段时，MPP 第 0 段得到的是整块的余量，不小于一段的容量。片完成中断只开在非末段：作业校验要求 `0x1B4` bit16 与 `0x1AC` bit24 一致，片完成中断只出现在以 RST 收尾的作业里，使内核把 bit2 当完成时不会在帧中途报完成。

### BGRA 与 RGBA 的掩码

DXGI 的 `B8G8R8A8` 在内存里的字节次序是 B、G、R、A，对应 MPP `vepu_common.c` 里注释为 `ff: bgra` 的 `MPP_FMT_BGRA8888` 一行（非 `LE` 表 `vepu_rgb_cfg`）：掩码 r 23、g 15、b 7，交换只开 `swap_32_in`。容易看错的地方：`LE` 表 `vepu_rgb_le_cfg` 里 `MPP_FMT_BGRA8888LE` 的注释也写 `ff: bgra`，掩码却是 r 15、g 23、b 31。两张表是一致的：`LE` 表按"小端 32 位字"命名，`MPP_FMT_ARGB8888LE`（字 `0xAARRGGBB`，内存字节依次 B、G、R、A）一行正是 r 23、g 15、b 7，与非 `LE` 表的 `BGRA8888` 同一内存次序、同一掩码；`BGRA8888LE` 一行的注释沿用了非 `LE` 表的字样，按掩码它对应内存字节 A、R、G、B。RGBA（内存字节 R、G、B、A）同理：非 `LE` 表 `MPP_FMT_RGBA8888` 与 `LE` 表 `MPP_FMT_ABGR8888LE` 都是 r 7、g 15、b 23。本库照非 `LE` 表两行写。

硬件读法（推断，探针上板核对，见"要上板核对的推断"）：32 位 RGB 只开 `swap32` 时一个像素按小端 32 位字读，B、G、R、A 依次落在位 7:0、15:8、23:16、31:24，与 r 23、g 15、b 7 一致。

### 结果判定

每个作业完成后，内核把九个寄存器读数与 `0x1B4` 的原值填进结果环一项（`rkgpu_video_enc_result`）。`venc_jpeg_result` 逐项判定（次序见 `venc_jpeg.h` 的注释，同时违反两项时先判编号小的）：出参结构的指针、长度与版本；`ReadOk`（0 = 未读到，编码核未上电或窗口未映射）；`Verdict` 不是 `RKGPU_VID_ENC_RD_DONE`（含"未判定"与表外取值）；`Status` 有错误位 `0x70` 之一（总线错 `0x10`、缓冲满 `0x20`、硬件超时 `0x40`）；完成位（末段与非末段的掩码分别取 `VENC_JPEG_DONE_LAST`、`VENC_JPEG_DONE_PART`）；字节数为 0 或大于 `OutCap`（容量是余量，恰好写满不计为溢出）。当发生纯输出缓冲满（开发板实测 `0x1B4 = 0x00001421`）时，GPU 内核驱动按带状态的完成回写结果环（`Verdict` 为 `RKGPU_VID_ENC_RD_DONE`、`ReadOk` 为 1、不复位引擎），`venc_jpeg_result` 在第 4 步命中 `VEPU121_INT_ERR_MASK`（`0x70`）并返回 `VENC_JPEG_RES_STATUS`（`Field` 为 `result.status`、`Value` 为 `0x00001421`、`SubCode` 为 `0x20`）。通过时 `*Bytes` 给出该段码流的字节数（内核已将 `0x0D4` 除以 8），不通过时写 0：段失败或缓冲满时不将坏段拼入码流（MPP 的 `multi_core_wait` 仅取错误位并按 `0x0D4 / 8` 复制拼接 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:759-789]`，本库不采用；见设计选择表第 12 条）。

### 码流的尾

末段的 EOI 由硬件写（推断，见"要上板核对的推断"）：库不出尾，`venc_jpeg_trailer` 直接返回 0。推断不符（`VENC_JPEG_HW_WRITES_EOI` 改 0）时由 `venc_jpeg_trailer` 写出 FF D9 两字节，调用方把它接在拼好的码流之后。

## 写表

每段一个作业，作业的写表由 `venc_jpeg_emit` 从该段的映像发出：先按单元 6、格式号 `0x402` 初始化头，再按偏移升序发 184 条（`0x000`～`0x2DC` 各一条，值为 0 的照样发），最后按单元 6 的规则排序并核对。一次作业写全 184 个寄存器，覆盖由发出的条目数保证，不需要另核"每个可写偏移都在表里"。

| 项 | 取值 |
|---|---|
| 单元号 | 6（`VENC_WTAB_UNIT_VEPU121`，与共享头的 `RKG_VID_SUB_UNIT_VEPU121` 相同） |
| 格式号 | `0x402`（`VENC_WTAB_FMT_JPEGE`） |
| 条目数 | 184，单元 6 的条目上限 384（`VENC_WTAB_MAX_ENTRIES_VEPU121`） |
| 带地址标志的条目 | 值为非 0 的 `0x0C0`、`0x0C4`、`0x0C8`、`0x134`：NV12 三条，I420 四条，单平面格式与 32 位 RGB 两条 |

用不到的输入平面在映像里是 0，按普通值发：内核的地址一步对"在地址表里、没标地址而值为 0"的条目直接放行，写 0 与不写一样表示这一路缓冲不用。MPP 把三个平面都填同一块缓冲（`hal_jpege_vepu2_gen_regs` 从 `regs[VEPU2_REG_INPUT_Y]` 起三笔同值），本库不照（见设计选择表第 8 条）。

单元 6 的规则与单元 3 的差别都在共享头 `driver/video_wtab.h` 的单元描述里；本地核对调用其中的 `RkgVidValidSubmit`，结论与内核相同：

| 步 | 单元 3（VEPU580） | 单元 6（VEPU121） |
|---|---|---|
| 范围 | 没有这一步（偏移是 16 位），段外的偏移按可写表拒绝 | `0x000`～`0x2DC`，越界按 `RANGE`（6）拒绝 |
| 可写表 | 按头里的格式号选 H.264 或 HEVC 一张 | 范围内 184 个偏移全部可写 |
| 条目上限 | 2048 | 384 |
| 格式号 | `0x100`、`0x101` | 只收 `0x402` |
| 地址表 | 32 个（基础段 24 个与 OSD 8 个） | 10 个（厂商 JPEG 模式的地址表），本库写到的只有四个 |
| 整表核对 | 没有 | `0x19C`、`0x1A4`、`0x1AC`、`0x1B4` 四个控制寄存器，不通过按 `FORMAT` 拒绝 |

单元 6 的整表核对四条，只报第一条不符；缺条目时条目下标是 `VENC_WTAB_NO_ENTRY`、取值是 `0xFFFFFFFF`：

| 条 | 条件 | 字段名 |
|---|---|---|
| ① | `0x19C` 存在、位 5～4 等于 2（JPEG 格式码）、宏块宽与宏块高都不为 0 | `entry.enc_format`、`entry.mb_size` |
| ② | `0x1A4` 与 `0x03FFFFFF` 相与为 0（数据交换的测试位必须为 0） | `entry.data_endian.test` |
| ③ | `0x1B4` 只有位 16、12、10（与 `0x00011400` 相与等于自身），且位 10（超时中断使能）为 1 | `entry.int_ctrl` |
| ④ | `0x1AC` 的位 23～16 为 0，且 `0x1B4` 的位 16 等于 `0x1AC` 的位 24 | `entry.rst_ctrl` |

第 ④ 条是本库分段写法的直接约束：片完成中断使能只开在非末段，段末 RST 也只写在非末段，两位因此总是相等（寄存器映像一节）。第 ③ 条要求超时中断使能恒开：映像恒写 `0x00001400`，末段与非末段都不关它。

格式号一项的字段名分两种：原因在头上（格式号不是 `0x402`）时是 `header.format`，原因来自整表核对时是上表第三列的字段名。范围一步的字段名是 `entry.reg`，与单元 3 的段外偏移同一字段名。

## 要上板核对的推断

三组推断各做成 `venc_jpeg.h` 里的一处常量，改一处就切换；每条写依据、核对办法与核对后的改法。核对由探针一包（`VID-TEST-VENC`）在开发板上做，结论回来后按结论改常量。

| 常量（缺省值） | 推断与依据 | 核对 | 不符时改什么 |
|---|---|---|---|
| `VENC_JPEG_HW_WRITES_EOI`（1） | 末段的 EOI（FF D9）由硬件写。两份参考都不写 EOI：MPP 的 `hal_jpege_hdr.c` 只有 EOI 的枚举、没有写它的代码，主线的 `rockchip_vpu2_jpeg_enc_done` 只把 `header_size + 0x0D4 / 8` 交给用户 [推断] | 探针 `-jpege` 与 `-jpegemc` 每个末段的段尾判定（失败行提示 hardware did not write EOI）与 INFO 行的末 8 字节 | 改 0：`venc_jpeg_trailer` 写出 FF D9 两字节，由调用方接在拼好的码流之后 |
| `VENC_JPEG_DONE_LAST`、`VENC_JPEG_DONE_PART`（都是 0x06） | 末段与非末段作业结束时 `0x1B4` 里视为完成的位，与内核作业描述的 `DoneBit = 0x06` 相同。推断是末段报 bit1（帧完成）、非末段报 bit2（片完成）[推断] | 探针 `-jpege` 每个用例与 `-jpegemc` 每段 `0x1B4` 原值的 INFO 行 | 把对应常量收窄到实测那一位；内核的 `DoneBit` 由两类作业共用，保持 0x06 不改 |
| `VENC_JPEG_ROT_FIELD_90`、`VENC_JPEG_ROT_FIELD_270`（1、2） | `0x128[3:2]` 旋转字段的取值，照 MPP 的 `hal_jpege_vepu2_gen_regs`（`MPP_ENC_ROT_90` 写 1、`MPP_ENC_ROT_270` 写 2）。本库按"90° 是顺时针"写头与文档 | 探针 `-jpege` 的两个旋转用例（顺时针与逆时针参照各算一次 PSNR） | 板上若解出的方向相反，互换这两个常量 |

旋转 90°/270° 时整张图采用单段作业：MPP 的多核旋转分支（`multi_core_start`）将沿编码高切分的段宏块数填入 `0x19C` 宏块宽、编码宽填入宏块高（对应输入图像沿水平列切分），但其 270° 输入水平偏移式在末段较短时下溢为负；单核旋转路径（`hal_jpege_vepu2_gen_regs` 按输入方向填 `0x0F0` 与 `0x19C`）自洽 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:396-421,522-526,661-680]`。代价：旋转的大图仅使用一个核，耗时约为四段并行时的 4 倍 `[推断]`。

第四条上板核对项不在常量里：BGRA、RGBA 的分量掩码与字节交换。本库照 MPP 非 `LE` 表 `vepu_rgb_cfg` 的 `MPP_FMT_BGRA8888`、`MPP_FMT_RGBA8888` 两行写（取值与两表的对照见"寄存器映像"一节"BGRA 与 RGBA 的掩码"），硬件读法是推断——32 位 RGB 只开 `swap32` 时按小端 32 位字读。核对用探针 `-jpege` 的 BGRA、RGBA 用例（另按交换 R、B 的参照各算一次 PSNR）；不符时把 `venc_jpeg_img` 里 `0x188` 的 BGRA、RGBA 两支的 R、B 掩码互换。

## 设计选择

本库照 MPP 与主线的结构和做法写（头注"来源"一节的参考实现）。下表是全部与参考不同之处及其理由；照参考、与两份参考都相同的（不另写理由）：先清 0 再写全 184 个寄存器（MPP `hal_jpege_vepu2_gen_regs`）；IJG 质量公式；量化表的 Z 字形与硬件重排；标准霍夫曼表；`0x0D8` 写 `0x1000`；输入格式码、交换位与 RGB 掩码（MPP `vepu_common.c`）；裁剪的 `x_fill`、`y_fill`（MPP 单核路径）；长度取 `0x0D4 / 8`、不另写 EOI（两份参考都不写 EOI，主线的 `rockchip_vpu2_jpeg_enc_done` 把头长加 `0x0D4 / 8` 直接交给用户）。

| # | 本库 | 参考的做法 | 理由 |
|---|---|---|---|
| 1 | 头由库写进输出缓冲开头、用 COM 段补到 8 字节的倍数；熵编码段从 8 字节对齐处写；`0x0CC`、`0x0D0`、`0x0F0[21:16]` 写 0 | 照主线（`hantro_jpeg.c` 的头模板以 COM 段补齐，注释写明 SOS 段的载荷 8 字节对齐直接交给硬件；`rockchip_vpu2_jpeg_enc_set_buffers` 的输出地址 = 缓冲 + 头长）。MPP 不补齐，头尾不对齐的字节经 `0x0CC`、`0x0D0` 与起始位偏移交给硬件 | 照主线。分段时第 0 段与第 k 段同一写法，不走只在不对齐时才用到的寄存器 |
| 2 | 分段时写 DRI、非末段以 RST 收尾 | 照 MPP（`hal_jpege_hdr.c` 的 DRI，`multi_core_start` 的 `0x1AC`）；主线不分段 | 照 MPP |
| 3 | 段数取调用方的 `MaxParts`（1～4），每段 `ceil(MbH / N)` 行 | MPP 固定按 `MAX_CORE_NUM`（4）分，每段 `ALIGN(mb_h, 4) / 4` 行 | 可用的核数由内核开关 `VideoJpegeCores` 定，可以少于 4；`N = 4` 时与 MPP 逐项相同 |
| 4 | `MbW × 每段行数 > 0xFFFF` 时不分段 | MPP 没有这一判（4 段时最大 511 × 128 = 65408，放得下） | T.81 B.2.4.4 的 `Ri` 是 16 位；`N` 为 2、3 时 8176 宽的图放不下 |
| 5 | 旋转时不分段 | MPP 的旋转多核分支（`multi_core_start`）沿输入水平列切分 | MPP 多核旋转分支中 270° 的水平偏移式在末段较短时为负，单核旋转路径自洽 |
| 6 | 片完成中断（`0x1B4` bit16）只在非末段开 | MPP 多核时每段都开（`low_delay = 1`），末段不写 `0x1AC` bit24 | 作业校验要求 bit16 与 `0x1AC` bit24 一致，使内核把 bit2 当完成时不会在帧中途报完成 |
| 7 | `0x1AC[23:16]`（段内重启的宏块行数）恒 0 | MPP 按 CTU 切片（`split_mode == MPP_ENC_SPLIT_BY_CTU`）时写 | 段内重启是给逐片输出的低延迟用的；本库一次交回整张图，没有这种调用方 |
| 8 | 用不到的输入平面地址写 0 | 照主线（`rockchip_vpu2_jpeg_enc_set_buffers` 按平面数只写用到的地址）；MPP 三个平面都填同一块缓冲 | 照主线；写表的地址条目随之只有用到的几条 |
| 9 | 行距不满足对齐时拒绝 | MPP `get_vepu_pixel_stride` 打一行告警后把行距向上对齐、继续编 | 向上对齐后的行距与缓冲的实际行距不同，编出的图错位；拒绝时给出字段名与取值，由调用方决定行距 |
| 10 | 颜色转换恒取 BT.601 全范围的系数 | MPP 另有 BT.709 与自定义系数（`color_conversion_type` 1、2） | JFIF 规定 YCbCr 按 BT.601 全范围解释；写别的系数编出的文件解码后偏色 |
| 11 | 宽高上限 8176 | 主线标称 8192（`rockchip_vpu_hw.c` 的 `frmsize`） | `0x19C` 的宏块数字段 9 位（掩码 0x1FF），放不下 512 个宏块 |
| 12 | `venc_jpeg_result` 逐段核 `Verdict`、错误位、完成位与长度上限 | MPP `multi_core_wait` 只取 `0x1B4` 与 `0x70` 相与、按 `0x0D4 / 8` 拷接 | 段失败或缓冲满时不把坏段拼进码流；拒绝写原因 |
| 13 | `PartCap` 每像素 2 字节 | 照主线（`rockchip_vpu_hw.c` 的 JPEG 编码格式 `max_depth = 2`）与 MPP（每段 `width × height / 2` 字节） | 两份参考一致；按 1.5 字节时纹理细、质量高的输入更容易缓冲满、多走一次重编 |
