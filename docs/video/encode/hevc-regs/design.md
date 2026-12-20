# HEVC 编码寄存器库的设计

- 文档号：`VID-ENC-HEVC`。

本文件写 HEVC 编码寄存器库的三层、编码的范围、尺寸与布局的来由、参数集各项取值的理由、语法寄存器、许可与接口总览。接口与取值的逐项定义见 [reference.md](reference.md)。

## 概述

VEPU580 编 HEVC 时，VPS、SPS、PPS 由软件写进码流开头，片头与片数据由硬件按基础段的语法寄存器写。两边用的语法字段必须一致：硬件写片头时按寄存器里的标志决定片头出现哪些字段，解码器按参数集里的同名标志读片头。

库分三层：

| 层 | 函数 | 产出 |
|---|---|---|
| 配置检查与布局 | `venc_h265_check_config`、`venc_h265_layout` | 尺寸与 profile 的检查；NV12 输入、重建帧、缩略帧、同位运动矢量与码流缓冲的大小 |
| 参数集与字节流 | `venc_h265_ps_init`、`venc_h265_write_headers` 与三个 level 函数 | `VENC_H265_PS` 的全部字段；VPS、SPS、PPS 的 Annex B 字节 |
| 语法寄存器 | `venc_h265_ps_regs` | `0x3B4`、`0x3B8` 在 HEVC 下的取值 |

后两层取自同一份 `VENC_H265_PS`：`venc_h265_write_headers` 用它写字节，`venc_h265_ps_regs` 用它算寄存器。因此，参数集里的标志与硬件写片头用的标志不会写岔。

与 H.264 一侧（[H.264 编码寄存器](../h264-regs/README.md)）共用的写法：

- 原因码是一套：配置检查的码 1～7 两种编码相同，布局另有行距的码 8～10，参数集另有码 8～9。
- 出参结构相同：`Code` 与返回值相同，`Field` 是英文字段名，`Value` 是该字段的取值。
- 位写入器共用 `venc_bits.h`：它写四字节起始码，并在 RBSP 里插防竞争字节。
- 寄存器字段宏共用 `vepu580_regs.h`：值 = (寄存器 >> 移位) & 掩码；HEVC 的两个语法寄存器另起 `VENC_580_H265_` 前缀。

## 编码的范围

范围是 HEVC Main 的 I 帧与 P 帧，P 帧只参考前一帧；一个 VPS、一个 SPS、一个 PPS，编号都是 0；一帧一片。参数集里每个固定取值都照 MPP 的缺省配置，与 MPP 不同的只有不写 VUI 一项 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:66-99][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:114-503]。

| 不支持的项 | 处理 |
|---|---|
| 10 位（Main 10）与其它 profile | 配置检查按 `PROFILE`（7）拒绝 |
| tile 与宽 4096 以上 | 配置检查按 `WIDTH_MAX`（2）拒绝；`tiles_enabled_flag` 固定 0 |
| B 帧 | `sps_max_num_reorder_pics` 固定 0 |
| 多参考 | `num_ref_idx_l0/l1_default_active_minus1` 固定 0 |
| 长期参考 | `long_term_ref_pics_present_flag` 固定 0 |
| 多片 | `dependent_slice_segments_enabled_flag` 固定 0；码流按一帧一片 |
| WPP | `entropy_coding_sync_enabled_flag` 固定 0 |
| ROI 与 AQ | 参数集里没有对应的语法；本库不提供它们的寄存器取值 |
| 非平坦缩放表 | `scaling_list_enabled_flag` 固定 0 |
| VUI | `vui_parameters_present_flag` 固定 0 |

## 尺寸与配置检查

尺寸的范围是 64～4096 × 64～2304，宽、高都是偶数，profile 只收 1（Main）。判定的次序与 H.264 一侧相同：宽的上下限、高的上下限、宽的奇偶、高的奇偶、profile；第一条不满足就返回。

- 宽的上限 4096：MPP 在 RK3588 上编宽度大于 4096 的 HEVC 时开两列 tile，大于 8192 时开四列；不超过 4096 时按 `auto_tile` 取，缺省不开 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:472-482]。本库不做 tile，因此宽的上限取 4096。
- 高的上限 2304 与宽、高的下限 64 与 H.264 一侧相同。H.264 的高上限取自厂商内核看门狗的分档：4096×2304 是 200 毫秒的一档；HEVC 与 H.264 用同一个编码核、同一套看门狗分档。两种编码的尺寸范围相同，同一块 NV12 输入面可以给两种编码用。
- 宽、高为偶数：4:2:0 时色度平面的宽、高是亮度的一半（`SubWidthC = SubHeightC = 2`）[参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 22 页]。裁剪窗的偏移以 2 像素为单位，奇数的宽、高表达不出来 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 76 页]。
- profile 只收 1：`general_profile_idc` 为 1 表示码流符合 Main [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 89 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 248 页]。本库只编 8 位 4:2:0，2（Main 10）及其它值都拒绝。

## 缓冲布局

VEPU580 编 HEVC 时要的缓冲逐个对照 MPP 的 `vepu580_h265_setup_hal_bufs`、`vepu580_h265_set_hw_address`、`vepu580_h265_get_md_info_buf` 与 `vepu580_h265_set_patch_info`。MPP 的两个中间量是 `mb_wd64 = (宽 + 63) / 64` 与 `mb_h64 = (高 + 63) / 64 + 1`，高方向多一行 CTU [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:389-390]。

| 缓冲 | 寄存器 | HEVC 下要不要 | 理由与依据 | 本库的字段 |
|---|---|---|---|---|
| NV12 输入 | `0x280` 亮度，`0x284`、`0x288` 色度；行距 `0x334`、`0x338` | 要 | MPP 对 NV12 取色度偏移 = 行距 × 垂直行距 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1661-1683]；本库取"行距 × 按 16 对齐的高"，与 H.264 一侧相同 | `StrideY`、`StrideC`、`ChromaStart`、`InputSize` |
| 重建帧（FBC 头与体） | 写 `0x28C`、`0x290`；读参考 `0x294`、`0x298` | 要 | 本帧写一份、参考读另一份；体的地址是头的地址加头的长度 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:406-407][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2507-2520] | `FbcHdrSize`、`FbcBdySize`、`RecnSize` |
| 缩略帧 | 写 `0x2A4`、读 `0x2A8` | 要 | 大小不对齐，与 H.264 不同 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:408] | `ThumbSize` |
| 同位运动矢量 | 写 `0x29C`、读 `0x2A0` | 要分配 | MPP 每份重建帧配一份并总是给地址 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:409][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2515-2516] | `CmvSize` |
| 运动搜索信息 | `0x2AC` | 不要 | 只在调优开 `deblur_en` 时分配，没有时地址写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2461-2468][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2555-2566] | 无 |
| 环路滤波缓冲 | `0x2C0`、`0x2C4` | 不要 | 只在 `tiles_enabled_flag` 为 1 时分配 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2522-2553] | 无 |
| 外部行缓冲 | `0x2D8`、`0x2DC` | 不要 | H.264 一侧只在对齐宽大于 4096 时用；MPP 的 HEVC 一侧没有这一项 | 无 |
| ROI | `0x2C8`～`0x2D4` | 不要 | 只在开 ROI 时用 | 无 |
| 码流 | `0x2B0`～`0x2BC` 四笔 | 要 | 调用方分配；本库给最小容量 `宽 × 高 × 3 / 2 + 64 KiB`，与 H.264 一侧相同 | `StreamMin` |

- 与 H.264 布局同名的字段含义相同，算式各照两种编码的 MPP 算式。例如 `FbcH` 都是重建帧与缩略帧的行数：H.264 取 `AlignH + 16`，HEVC 取 `(CtbH + 1) × 64`。`ThumbSize` 在 H.264 一侧按 8 KiB 对齐，HEVC 一侧不对齐。
- HEVC 另有四个字段：`CodedW`、`CodedH` 是宽、高各按 8 向上对齐的编码尺寸，也是 `0x310` 的取整方式；`CtbW`、`CtbH` 是两个方向的 CTU 数。
- 同位运动矢量缓冲照 MPP 分配，本库不开时域运动矢量预测（TMVP）。硬件只在 `0x374` 的 `colmv_stor`、`colmv_load` 置位时读写它，这两位只在 `sps_temporal_mvp_enabled_flag` 为 1 时置 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2419-2427]。本库该位为 0，这两位不置时硬件不访问这块缓冲；照 MPP 仍分配并给地址，与厂商实测的组合一致 [推断]。
- 重建帧、缩略帧与同位运动矢量各要几份由调用方定：本帧写一份、参考读一份，至少两份；MPP 的缺省份数是 4 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:385]。本库只算一份的大小，与 H.264 一侧相同。

## 参数集

### 固定取值的来由

参数集的固定取值照 MPP 的缺省配置：`h265e_api.c` 的初始化给出 profile、level 下限、起始 QP、SAO、CABAC 初始化、强帧内平滑、去块控制与 VUI 的开关 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:66-99]；`h265e_ps.c` 的 `h265e_set_vps`、`h265e_set_sps`、`h265e_set_pps` 给出其余各项 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:114-178][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:180-402][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:404-503]。每个字段的取值与出处见 [reference.md](reference.md) 第 4 节。

- 编码宽高按最小 CU 8 向上对齐；补的像素都在右边与下边，裁剪窗只有右、下两项，以 2 像素为单位。
- POC 低位取 16 位（`log2_max_pic_order_cnt_lsb_minus4` = 12），与 H.264 一侧的 12 相同。
- DPB 照 MPP 取 3 份（`sps_max_dec_pic_buffering_minus1` = 2）：本库实际只用本帧与参考帧两份，多留的一份不超过 A.4.2 的 `MaxDpbSize`（至少 6）。

### 三处取值的理由

1. `num_short_term_ref_pic_sets` 取 0，与 MPP 相同。MPP 在所有芯片上都把它设成 0，SPS 里只写个数、不写集合 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:266]。P 帧的参考集由硬件按 `0x3C8`～`0x3D4` 写在片头：`short_term_ref_pic_set_sps_flag` 为 0 时，本帧的短期参考集取自片头里的 `st_ref_pic_set()` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 96 页]。在 SPS 里放一个集合要让硬件写 `short_term_ref_pic_set_sps_flag` 为 1，这一组合 MPP 没有用过，没有厂商实测。
2. `vui_parameters_present_flag` 取 0，与 MPP 不同。MPP 缺省 `vui_en = 1`，写一段带时间信息的 VUI [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:99]。VUI 是 Annex E 的信息，不参与解码 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 80 页]。时间信息要帧率，本库的配置里没有帧率；H.264 一侧同样不写 VUI。
3. `lists_modification_present_flag` 取 1，与 MPP 相同 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:444]。片头里的 `ref_pic_lists_modification()` 只在这一位为 1 且 `NumPicTotalCurr` 大于 1 时出现 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 47 页]。本库只有一个参考帧，`NumPicTotalCurr` 是 1，片头里不出现；取 1 与取 0 写出的片头相同。照 MPP 取 1，寄存器组合与厂商实测的一致。

### level 的选法

level 按编码尺寸（宽、高各按 8 向上对齐）选出最小的一档，同时满足四条 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 262 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 264 页]：

- A.4.1 a)：`PicSizeInSamplesY`（宽乘高）不超过 Table A.8 的 `MaxLumaPs`。
- A.4.1 b)、c)：宽、高都不超过 `Sqrt(MaxLumaPs × 8)`。
- A.4.2 a) 的取样率：按 30 帧/秒，宽乘高乘 30 不超过 Table A.9 的 `MaxLumaSr`。Main tier 的 `fR` 是 1/300，小于 1/30，不起作用。
- A.4.1 d)（5 级以上 CTU 取 32 或 64）：本库的 CTU 是 64，总满足。

调用方给下限 `LevelMin`（0 表示不给），库取下限与按尺寸选出的一档中较大的一个。这与 MPP 的做法相同：MPP 按配置的宽乘高找第一个 `maxLumaSamples` 不小于它的档，配置的 level（缺省 120，即 4 级）小于它时取它，否则取配置的 level [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:142-154][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:70]。本库比 MPP 严：MPP 只核 a)，本库另核 b)、c) 与取样率。`general_level_idc` 越大表示 level 越高 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 90 页]，因此按数值取较大者。码率相关的上限（MaxBR、MaxCPB、MinCr）在固定 QP 时不由库控制，由调用方给的下限保证。

本库只用到 6.2 级为止的十三档。规范这一版另有 6.3、7、7.1、7.2 四档（`general_level_idc` 189、210、213、216），本库不用：最大的 4096×2304 在 6 级之内；这四档是较新版本的规范才有的，较早的解码器不一定接受。本机只有这一版规范，没有核对各版的修订记录 [推断]。MPP 的 level 表同样只到 6.2（另有一档 8.5），两列数值与本库相同 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:43-58]。

### 字节流的写法

- 三个 NAL 按 VPS、SPS、PPS 的次序紧接着写，与 MPP 的次序相同 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:706-730]。
- 每个 NAL 前面是四字节起始码 `00 00 00 01`：VPS、SPS、PPS 前面必须有 `zero_byte` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 273 页]。
- NAL 头两个字节：`forbidden_zero_bit` 0、`nal_unit_type`（32、33、34）、`nuh_layer_id` 0、`nuh_temporal_id_plus1` 1 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 34 页]。
- 防竞争字节由位写入器插：RBSP 里连着两个 `0x00` 之后要写的字节不大于 `0x03` 时，先插一个 `0x03` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 65 页]。
- `profile_tier_level` 的兼容位第 1、2 位都置 1，保留位按规范里"兼容位第 2 位为 1"的一支写：`general_reserved_zero_7bits`、`general_one_picture_only_constraint_flag`、`general_reserved_zero_35bits`、`general_inbld_flag` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 42～45 页]。规范注明三种保留位写法的总位数相同，MPP 不分支、直接写 44 个 0 位，得到的位与本库相同 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:261-263]。按规范的分支写，读回测试可以逐项对照。
- 本库不写 VUI，也不写任何扩展。

## 语法寄存器

基础段的 `0x3B4`、`0x3B8` 在 HEVC 下的字段划分与 H.264 不同：同一偏移在 H.264 下是 `vepu580_regs.h` 已有的 `VENC_580_SPS_*`、`VENC_580_PPS_*`，在 HEVC 下是 `VENC_580_H265_SPS_*`、`VENC_580_H265_PPS_*`。硬件按 `0x300` 的语法号 `enc_stnd`（0 是 H.264，1 是 HEVC）选用其中一组 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2795]。位与宽度照厂商的 HEVC 寄存器结构 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:150-179]，各字段的取值来源照厂商驱动的 `vepu580_h265_set_slice_regs` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2093-2114]。

两个寄存器的字段全部取自参数集，与尺寸无关：本库的取值是 `0x3B4` = `0x001C0001`、`0x3B8` = `0x00222D40`。逐字段的划分见 [reference.md](reference.md) 第 6 节。

## 许可

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- MPP 是 Apache-2.0：本库只取其中的事实与取值（缓冲大小的算式、参数集的缺省取值、寄存器字段的位与宽度、调优段与数值表的取值），代码、宏名与注释自写，不复制代码段、注释原文或连续的语句 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1-15]。
- 数值表（缩放表、色度 KLUT 的权重、三张 λ 表、AQ 的两张表）由 `venc_tables_import.py` 从 MPP 的 Apache-2.0 文件生成，落在 `venc_tables_data.c`，那份文件保留 MPP 的版权行与 Apache-2.0 声明；出处是 `mpp/hal/rkenc/common/vepu5xx_common.c`、`mpp/hal/rkenc/h264e/hal_h264e_vepu580.c`（H.264 的表）与 `mpp/hal/rkenc/h265e/hal_h265e_vepu580.c`（HEVC 的表）。调优补丁改写的取值出自 `mpp/hal/rkenc/h265e/hal_h265e_vepu580_tune.c`，本库只取数值，脚本不读那份文件。
- 字段宏的名字按本库的用途自定，不沿用厂商的拼写；位与宽度逐个与厂商的寄存器结构核对。

## 调优段

调优段是每帧流程里的一段：写参数、RDO、缩放与帧内预分析这些不随帧内容变的设置，取值照厂商驱动的每帧最终值。厂商驱动每帧把六段寄存器整段重算重写一遍（`hal_h265e_vepu580.c` 的 `hal_h265e_v580_gen_regs` 开头清零整套寄存器，随后无条件调 `vepu580_h265_global_cfg_set` 与调优补丁），没有"只写一次"的段；本库把与帧无关的常量放在调优段，随帧变化的放在每帧写表与码率段，两合一次覆盖厂商的全部写值。

- 取值口径：厂商驱动的五个设置函数（`vepu580_h265_sobel_cfg`、`vepu580_h265_rdo_cfg`、`vepu580_h265_rdo_bias_cfg`、`vepu580_h265_scl_cfg`、`vepu580_h265_global_cfg_set`）先写一遍，厂商的调优补丁（`hal_h265e_vepu580_tune.c` 的 `vepu580_h265e_tune_reg_patch`）每帧最后无条件覆盖一批。补丁按场景标志选权重表的一行：场景标志是"场景模式 ×2 + 当前帧运动标志"，厂商的缺省场景（不是 IPC）且静止内容时为 2、运动标志为 0，本库固定取这一组，不做跨帧的运动与纹理统计（与 H.264 一侧编码第一段的口径相同）。
- I 片与 P 片不同的项只有 RDO 的逐 QP λ（0x1900～0x19CC，I 片 `lamd_moda_qp`、P 片 `lamd_modb_qp`），随帧类型写在调优段。AQ 的阈值与步长厂商也按片类型选表，缺省两张相同；色度 KLUT 的偏移厂商的 gen 按片类型写 0 与 3，补丁按场景标志覆盖成 0。因此调优段的入参只有帧类型与 QP。
- 码率段的 QP 调整、偏差阈值与 ROI（0x1000～0x103C）出自厂商的 `vepu580_h265_set_rc_regs`，归码率控制（`VID-ENC-RC`），不在调优段。
- 数值表整段照 MPP 原样导入（`venc_tables_data.c`）。缩放表（`vepu580_h265_scl_tab`）的头 192 个字是六张 8×8 列表，每项是正向量化里缩放值的定点倒数 round_half_up(2^16/m)——反量化按 H.265 的 8-309（d = 系数 × m × levelScale[qP%6] << (qP/6)），正量化取它的倒数；m 取规范 7.4.5 节的缺省缩放列表（第 94 页的两张表，经 6.5.3 节的 scan 与式 7-45 映射到栅格）。逐项推导核对（tmp 的 `hevc_scl_ref.py`，脚本不入库）与 MPP 逐值一致（384 项无一差异）：MPP 的表就是规范的缺省列表，整表原样导入。

## 每帧的控制段与基础段

每一帧先写控制段与基础段、码率段的固定 QP 取值与 OSD 的八个地址，再写调优段，两段合计覆盖 HEVC 可写表的 1419 个偏移。厂商驱动每帧从清零的寄存器整段重算（`hal_h265e_vepu580.c` 的 `hal_h265e_v580_gen_regs` 依次调地址、prep、码率、片头、参考、运动搜索与全局设置），本库按它的语义自写：

- 控制段与 H.264 共用一份写法（`venc_common_frame.c` 的内部函数，内部头 `venc_common_frame.h` 声明，不进 `venc_wtab.h`、不对外）：两种格式的控制段都是厂商公共结构的 `Vepu580CtlCommon`，取值与格式无关，H.264 上板若查出控制段的错，一处改两边生效。与 MPP 的 HEVC 写值有两处有意不同：看门狗照 H.264 的四档时限写（MPP 写固定的负载阈值 0x1fffff，不是超时计数），`0x34` 的判定位两帧都写 1（MPP 的 HEVC 只在 P 帧写）。基础段与地址不共用：HEVC 的基础段结构与 H.264 不同（`hevc_vepu580_base` 对 H.264 的同名结构），共用只会多出按格式的分支。
- 片头与参考集照参数集一包定的三件事写：SPS 不带短期参考集，P 帧的短期标志写 0、参考集由硬件按 `0x3C8`～`0x3D4` 直接写在片头（本库只有一个负向参考）；去块覆盖位、关闭位与两个偏移与 PPS 相同（0）；TMVP 关，`0x374` 的两位写 0，两份同位运动矢量缓冲的地址照 MPP 照给（`0x29C`、`0x2A0`）。
- 片头的取值照 MPP 的每帧最终值：NAL 类型 IDR 19（IDR_W_RADL）、P 1（TRAIL_R）；片类型帧内帧 2、P 片 1；SAO 两路开；CABAC 初始化开、合并候选上限 2（MPP 的缺省 `cabac_init_flag` 与 `max_mrg_cnd`）。参考号的覆盖位照 MPP 的算法随片类型变（I 片 1、P 片 0）：它把片头参考号与 PPS 的缺省值比较，I 片没有参考集取 0。
- 码率段的固定 QP 取值（`0x1000`～`0x103C`）在本层按本帧 QP 写，与 H.264 固定 QP 同一口径；接上码率控制后由码率出参给出。`0x350`～`0x358` 的三个寄存器同口径：开关 0、QP 上下限都是本帧 QP、目标位数 0。
- 运动搜索照 MPP 的算式自算：粗搜索窗口 384 × 256 起步、随图像收缩，细搜索固定 7 × 5（`vepu580_h265_set_me_regs`）。`0x378` 的缓存划分取厂商提交前的重算：`hal_h265e_v580_start` 对每个 tile 调 `vepu580_h265_set_me_ram`，它覆盖 `set_me_regs` 按宽分档写的 RAM 高度与宽度，并写行缓冲宽度 `cme_linebuf_w` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:283-374][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2950]。全局运动矢量为 0、不开 tile 时，行缓冲宽度是编码宽按 64 向上取整的 CTU 列数；RAM 高度从一行 CTU（4 个 4 像素行）起加，直到装下搜索窗口或达到 2464 项的容量。算法与 H.264 一侧的 `calc_cime_parameter` 相同，只是一行的高度 H.264 取 1、HEVC 取 4，搜索窗口的行数另加一行 CTU 并按 4 对齐作上限；两边各写一份，不共用。L2 标记 `set_me_ram` 不改，仍照 `set_me_regs` 按 64 对齐的宽分四档。
- 行缓冲宽度写 0 时硬件的粗搜索装不进参考帧的行，搜索结果取决于缓存里残留的数据：帧间预测找不到平移，P 帧接近帧内编码的大小，同一输入两遍编出的 P 帧不同（残留数据由同一次运行里排在前面的作业决定）[推断]。平滑渐变的图样对搜索结果不敏感，两遍仍相同。
- 看门狗的像素数按编码宽高（`CodedW`、`CodedH`）计：HEVC 的语法按 8 对齐，与 H.264 的 16 对齐各自取本格式的取整方式，档位本身相同。

### 帧间预测相关的寄存器与缓冲对照

下表逐项对照帧间预测用到的缓冲与寄存器：MPP 的写法（`hal_h265e_vepu580.c`，除非另注）、本库或编码探针的写法、H.264 一支的同一项。MPP 在 `hal_h265e_v580_gen_regs` 里把寄存器清零后整段重算，提交前在 `hal_h265e_v580_start` 里再调 `vepu580_h265_set_me_ram`。

| 项 | MPP 的写法与出处 | 本库或探针的写法 | H.264 一支 | 是否一致 |
|---|---|---|---|---|
| 缩略帧的大小 | `vepu580_h265_setup_hal_bufs`：`mb_wd64 × mb_h64 × 256`，不对齐 | `ThumbSize` = `CtbW × (CtbH + 1) × 256` | 按 8 KiB 对齐（H.264 的算式） | 一致 |
| 缩略帧的行距 | 没有行距或大小寄存器，硬件按 `0x310` 的尺寸自定 | 同 | 同 | 一致 |
| 缩略帧的写读配对（`0x2A4`、`0x2A8`） | `vepu580_h265_set_hw_address`：写本帧槽的 `buf[1]`，读参考槽的 `buf[1]` | 写 `Thumb[RecnIndex]`，读 `Thumb[RecnIndex ^ 1]` | 同本库 | 一致 |
| 重建帧的写读（`0x28C`～`0x298`） | 同上，`buf[0]`；体 = 头 + `fbc_header_len` | 写 `Recn[RecnIndex]`，读 `Recn[RecnIndex ^ 1]`；体 = 头 + `FbcHdrSize` | 同本库 | 一致 |
| IDR 帧的三路读地址 | 没有参考帧时参考槽取本帧槽（`h265e_syntax.c` 的 `fill_ref_parameters`），三路读都指本帧 | 三路读都指本帧 | 参考读与缩略帧读指本帧 | 一致 |
| P 帧的三路读地址 | 参考槽取 `m_refPicList[0][0]` 的槽，即上一帧写的那一份 | `RecnIndex ^ 1`，即上一帧写的那一份（`venc_h265_finish` 每帧翻转） | 同本库 | 一致 |
| 同位运动矢量的写读（`0x29C`、`0x2A0`） | `vepu580_h265_set_hw_address`：写本帧槽的 `buf[2]`，读参考槽的 `buf[2]` | 写 `Cmv[RecnIndex]`，读 `Cmv[RecnIndex ^ 1]` | 没有这一项 | 一致 |
| `colmv_stor`、`colmv_load`（`0x374`） | `vepu580_h265_set_me_regs`：只在 `sps_temporal_mvp_enabled_flag` 为 1 时置；`tmvp_enable` 缺省 0（`h265e_api.c`） | TMVP 关，两位 0 | 没有这一项 | 一致 |
| `enc_done_tmvp_en`（`0x54` bit2） | `hal_h265e_v580_gen_regs` 写 1 | `0x54` = 7 | 同 | 一致 |
| 粗搜索范围（`0x370` 的 `cme_srch_h`、`cme_srch_v`） | `vepu580_h265_set_me_regs` 的算式 | `me_search_range` 同一算式：1280×720 是 11 × 7，176×144 是 2 × 2 | 按 level 与行缓冲另算 | 一致 |
| 细搜索与帧号差（`0x370`） | `rme_srch_h` 7、`rme_srch_v` 5、`dlt_frm_num` 1 | 同 | `dlt_frm_num` 0 | 一致 |
| 预测运动矢量（`0x374`） | `pmv_mdst_h`、`pmv_mdst_v` 5，`mv_limit` 0，`pmv_num` 2 | P 帧同；I 帧范围写 0 | — | 一致 |
| RAM 高度与宽度（`0x378` 的 `cme_rama_h`、`cme_rama_max`） | `vepu580_h265_set_me_ram` 覆盖 `set_me_regs` 的分档值 | 照 `set_me_ram` 算；按 `set_me_regs` 写时 176×144 是 20 行、9 项（应为 8 行、6 项），其余四组尺寸取值相同 | `calc_cime_parameter`，同一算法 | 按 `set_me_ram` 写之后一致 |
| 行缓冲宽度（`0x378` 的 `cme_linebuf_w`） | `vepu580_h265_set_me_ram`：搜索窗口覆盖的 CTU 列数，全局运动矢量 0 时为整行（1280×720 是 20） | 照 `set_me_ram` 写整行的 CTU 列数；按 `set_me_regs` 写时为 0 | `calc_cime_parameter` 写整行 | 按 `set_me_ram` 写之后一致；写 0 是 P 帧过大、两遍不同的原因 [推断] |
| L2 标记（`0x378` 的 `cach_l2_tag`） | `set_me_regs` 按 64 对齐的宽分四档，`set_me_ram` 不改 | 同 | — | 一致 |
| 全局运动矢量（`0x380`） | 不写，清零后为 0 | 0 | 0 | 一致 |
| 读通道判定位（`0x34` 的 `dspr_otsd`） | HEVC 只在 P 帧写 1；H.264 两帧都写 1（`hal_h264e_vepu580.c`） | 两帧都写 1（控制段与 H.264 共用） | 两帧 1 | IDR 帧不同（见设计选择表）；P 帧一致 |
| 粗搜索与细搜索的 SQI 阈值与倍率（参数段） | `vepu580_h265_global_cfg_set` 加调优补丁 | 取补丁后的最终值（调优段） | — | 一致（调优段单测逐寄存器核） |
| 探针的缓冲份数与轮换 | DPB 缺省 4 份，按槽号配对 | 编码探针每段每遍新建两份重建帧、缩略帧与同位运动矢量缓冲，地址全部交给库，由库的 `RecnIndex` 轮换；第二遍重新分配、序列从 IDR 起 | 同 | 配对一致；份数少于 MPP 不影响只有一个参考帧的配对 |

## 每帧的入口与结果

入口与结果判定照 H.264 的入口与结果同一结构（`venc_h264_build`、`venc_h264_finish`、`venc_h264_rc_result`）：判定读同一组状态寄存器（`0x02C`、`0x4000`、`0x402C`）并按同一判定次序，两种格式共用内核结果环的读数；调用方在这两种编码之间的迁移只换前缀。

- 全覆盖判定在入口做：H.264 与 HEVC 都要求写表恰好覆盖本格式可写表的每一个偏移，漏写的寄存器保留上一帧的值，错在板上才暴露。缺第一个偏移时按 `TABLE` 拒绝并给出偏移，调用方在出表之前就取得它，不等内核拒绝。
- P 帧与非 IDR 的帧内帧之前必须有通过结果判定的 IDR：没有参考帧时硬件会读未初始化的重建缓冲，编出的码流不可解；码流也须从 IDR 开始。这与 H.264 的 `HaveIdr` 同一理由、同一个原因码位置（`SEQ`）。
- 序列状态比 H.264 少两项：HEVC 一帧一片、只用 POC 排序，没有 frame_num 与 idr_pic_id；POC 每帧加一、按 65536 回绕（`log2_max_pic_order_cnt_lsb` 是 16），IDR 帧的片头写 0。只有通过结果判定的帧推进 POC 与参考帧，失败帧可以原状态重试。
- 码率接入照 H.264 的 `Rc` 字段写法：入口收可省的 `venc_rc_frame_start` 出参，码率段的 15 条按 `venc_rc_hw_params_h265` 与布局的 CTU 数写；`Rc` 为空时与不开码率控制的写法逐字节相同，两种码率方式的差异都留在码率层。结果换算函数把块数填成编码尺寸（宽、高各按 8 对齐）里的 8×8 块数 `(CodedW / 8) × (CodedH / 8)`，H.264 填 16×16 宏块数——这是 `venc_rc_frame_end` 里平均 QP 的除数，两种格式的硬件口径不同。硬件的 QP 和只累加编码尺寸里的块：开发板实测 1920×1080 固定 QP 10 时 `0x400C` 读回 324000，即 32400 块。MPP 的 `vepu580_h265_set_feedback` 除以 CTU 数乘 64（`mb8_num`，1920×1080 是 32640）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3051-3052][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3103]，宽或高不是 64 的倍数时计算的平均 QP 偏小，本库不照它。

## 外部参数集入口

编码组件的调用方不总是让库自己写参数集。D3D12 视频编码规定宿主按 API 的载荷写出整条码流，包括 SEI、VUI、VPS、SPS、PPS 等 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50]；宿主把参数集写在码流缓冲的开头，把"缓冲地址 + 本帧的起始偏移"作为本帧的码流起点交给驱动。因此库另有一条入口：参数集的字段由调用方逐帧给，库只写片的 NAL。

- 参数集的字段（`VENC_H265_EXT_PS`）是 SPS 与 PPS 的语法元素，期望值由 D3D12 规范第 6.0.1 节给出 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2688-2777]，取值由调用方的换算给出；本层只核范围，硬件固定的九项（两个 CU 与两个 TU 的尺寸、两个变换层次深度、长期参考、变换跳过、受限帧内预测）只核相等；`AmpEnabled` 收 0 与 1，只写进参数集（硬件的帧间 CU 只用 `PART_2Nx2N`，两种取值下码流相同，依据见 `reference.md`）。
- 编码宽高必须与库按 8 对齐的尺寸相等。宿主的 SPS 写的是 `align(宽, 子区域块)` 的值 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2688-2777]，VEPU580 按 8 对齐编；两者不等时边界上的 CU 划分不同，码流按错误的尺寸解。不一致时按 `CODED_SIZE` 拒绝，不按调用方的值改布局：布局定的是硬件的尺寸，改它等于让硬件按另一个尺寸编。
- 每帧的写表与自写参数集时是同一份：布局、两层写表、排序、本地核对与全覆盖判定都是同一组函数，两条路径只在参数集与 POC 两项的取值来源上不同。字段相同、地址相同时两张表逐条相同；码流缓冲的下界与读起点两个地址条目按调用方给的 `Stream` 与 `StreamCap` 写，外部参数集入口的起点在参数集之后。
- POC 与参考帧的 POC 由调用方逐帧给：片头的 POC 低位按参数集的位宽取模，参考集的 `delta_poc_s0_minus1` 是两者之差减一（不填时写 0，参考帧就是上一帧）。库不推进、不保存跨帧状态，同一组入参每次写出的表相同。
- 非 IDR 的帧内帧（帧类型 `VENC_H265_FRAME_I`，取值与 H.264 共用 `venc_rc.h` 的 `VENC_FRAME_*`）：
  - NAL 类型写 21（`CRA_NUT`）。D3D12 视频编码规范为 HEVC 的 I 帧给出的取值就是 `CRA_NUT` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3150-3155]，mesa 的 Vulkan 视频公共层对非 IDR 的 I 帧也取 `CRA_NUT` [参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_video.c:1863-1869]。厂商驱动的 HEVC 编码只把 IDR 编成帧内帧（`h265e_slice_init` 按 `is_idr` 置 `is_intra` [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_slice.c:242-246]，`h265e_get_nal_type` 对帧内帧一律取 `IDR_W_RADL` [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_syntax.c:26-38]），没有 CRA 的写法可照。
  - 片类型、参考读与调优段与 IDR 相同（帧内帧同一套取值，`0x3CC` 的使用位与负向张数写 0，参考集六笔全 0）。同一 POC 的 IDR 帧与 I 帧写表只有 `0x3B0` 不同。
  - CRA 的片头有 `no_output_of_prior_pics_flag`（NAL 类型在 16～23 时出现）与 `slice_pic_order_cnt_lsb`、短期参考集（NAL 类型不是 IDR 时出现）[参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 7.3.6.1，第 46 页]。前者由 `0x3BC` 的 `no_out_pri_pic` 写 0；POC 低位写主机给的 POC；参考集是空集，满足"CRA 的 NumPicTotalCurr 须等于 pps_curr_pic_ref_enabled_flag（0）" [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 8.3.2，第 122 页]。硬件按哪一个寄存器字段决定写不写这几项，无参考：芯片手册的 `VEPU580_SYNT_NAL_HEVC`（`0x3B0`）与 `VEPU580_SYNT_SLI0_HEVC`（`0x3BC`）只列出字段名与位置 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:19150-19158][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:19335-19354]；MPP 各代编码核的 HEVC 一侧都由 `h265e_get_nal_type` 或同义的写法取 NAL 类型，帧内帧一律是 `IDR_W_RADL` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2824][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu541.c:1639][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu511.c:822-831]，从不产生 CRA；MPP 自己的软件片头写法（只用于跳过帧）按片类型而不按 NAL 类型决定写不写 POC 与参考集 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_slice.c:392]，说明厂商一侧把 I 片等同于 IDR，硬件也可能这样写。本库按规范的条件写 [推断]；由开发板判据裁定：编码探针 `-h265e` 的 `hevc_intra_352x288` 一段（IDR、CRA、CRA、P），判据见 [testing.md](testing.md) 的“非 IDR 帧内帧的片头”一节。
  - 可以不作参考，NAL 类型仍是 `CRA_NUT`。
- 本帧不作参考时（D3D12 的 `USED_AS_REFERENCE_PICTURE` 为 0）`0x300` 的当前帧作参考位写 0，NAL 类型仍是 `TRAIL_R`：D3D12 规范把 P 帧写 `TRAIL_R` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3150-3155]，厂商驱动在不作参考时改 `TRAIL_N` [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_syntax.c:31-35]；片头与寄存器按宿主的参数集写，片数据无关的 NAL 类型照规范。
- 片头里随宿主参数集变的字段按参数集写：SAO 的两路、PPS 号、跨片环路滤波；片级色度 QP 偏移的两项都写 0（PPS 声明了这两项，寄存器只有一项，厂商按它写片头的两个 `se(v)`）。
- 变换层次深度只收 0（`VENC_H265_MAX_TR_DEPTH`）：厂商驱动把两个 quadtree 深度置 1、写进 SPS 时减 1 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:286-287][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:494-495]，VEPU580 的 `0x3B4`、`0x3B8` 里没有这一项，片数据按 SPS 的深度编。深度写大而硬件按 0 编时 `split_transform_flag` 的有无对不上，码流不可解。
- 码流容量不按布局的 `StreamMin` 判：缓冲大小由宿主定，容量不够由硬件的溢出位报出，结果判定按 `OVERFLOW` 与 `LENGTH_MAX` 拒绝。

## 接口总览

| 函数 | 作用 |
|---|---|
| `venc_h265_check_config` | 配置检查：宽、高的上下限与奇偶，profile 是 1；返回码 0～7，出参给出字段名与取值 |
| `venc_h265_config_reason_name` | 配置检查原因码 0～7 的短名；其它码返回 NULL |
| `venc_h265_layout` | 先做配置检查与行距检查，再计算 `VENC_H265_LAYOUT` 的全部字段 |
| `venc_h265_layout_reason_name` | 布局原因码 0～10 的短名；未知码返回 `"?"` |
| `venc_h265_level_for_size` | 按编码宽高选出满足 A.4.1 a)～c) 与 30 帧/秒取样率的最小一档 |
| `venc_h265_level_valid` | 判断 `general_level_idc` 是不是本库用的十三档之一 |
| `venc_h265_level_select` | 取调用方的下限与按尺寸选出的一档中较大的一个 |
| `venc_h265_ps_reason_name` | 参数集原因码 0～9 的短名；未知码返回 `"?"` |
| `venc_h265_ps_init` | 做配置检查与 level 下限检查，计算 `VENC_H265_PS` 的全部字段，不写字节 |
| `venc_h265_ext_ps` | 核对调用方给的参数集字段，填出一份 `VENC_H265_PS`（不写字节，三个长度 0）；返回码 0～12 |
| `venc_h265_ext_reason_name` | 外部参数集原因码的短名；1～7 与配置检查同一组 |
| `venc_h265_write_headers` | 按配置计算参数集，把 VPS、SPS、PPS 写成 Annex B 的字节流，给出三者各自的字节数 |
| `venc_h265_ps_regs` | 由 `VENC_H265_PS` 计算 `0x3B4`、`0x3B8` 的取值 |
| `venc_h265_tune_wtab` | 按一帧的片类型把调优段七段追加到写表（码率段预分析、参数、帧内预分析、RDO、缩放与 OSD），返回码 0～4，出参给出字段名与取值 |
| `venc_h265_tune_reason_name` | 调优段原因码 0～4 的短名；未知码返回 `"?"` |
| `venc_h265_frame_wtab` | 按一帧的输入把控制段、基础段、码率段的固定 QP 取值与 OSD 的八个地址追加到写表（98 条），返回码 0～7，出参给出字段名与取值 |
| `venc_h265_frame_reason_name` | 每帧写表原因码 0～7 的短名；未知码返回 `"?"` |
| `venc_h265_build` | 每帧的入口：合成整份写表（1419 条）、IDR 帧把参数集写进码流开头、核全覆盖；返回码 0～11，出参给出字段名、取值、内层码与偏移 |
| `venc_h265_build_reason_name` | 入口原因码 0～11 的短名；未知码返回 `"?"` |
| `venc_h265_build_ext` | 外部参数集入口的每帧入口：参数集字段由调用方给，不写参数集字节、不推进序列状态；返回码与 `venc_h265_build` 同一套 |
| `venc_h265_finish_ext` | 外部参数集入口的结果判定：判定次序与原因码与 `venc_h265_finish` 相同，不推进序列状态 |
| `venc_h265_finish` | 结果判定：按内核读回的 `0x02C`、`0x4000`、`0x402C` 判成败，通过时给出码流总长度并推进序列状态；返回码 0～6 |
| `venc_h265_finish_reason_name` | 结果判定原因码 0～6 的短名；未知码返回 `"?"` |
| `venc_h265_rc_result` | 把一帧的结果换成 `venc_rc_frame_end` 的入参：位数、QP 和与 8×8 块数 |
| `venc_h265_scl_words` | 取缩放表的 678 个字（`venc_tables_data.c`，照 MPP 原样） |
| `venc_h265_klut_weight` | 取色度 KLUT 的 24 个已打包权重 |
| `venc_h265_lambda_satd` | 取帧内预测的逐 QP 权重 52 项 |
| `venc_h265_lambda_mode` | 取 RDO 的逐 QP 权重 52 项，按片类型取 I 片或 P 片的一张 |
| `venc_h265_aq_threshold`、`venc_h265_aq_step` | 取 AQ 的十六档阈值与步长（两片同值） |

库是纯 C，只包含 C 标准头与本目录的 `venc_bits.h`、`vepu580_regs.h`、`venc_h265.h`、`venc_wtab.h`；不分配内存、不写日志、没有全局可写状态，可重入。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| SPS 不带短期参考集，P 帧的参考集由硬件写在片头 | MPP 在所有芯片上都这样写，是厂商实测过的组合 | 在 SPS 里放一个集合，片头写 `short_term_ref_pic_set_sps_flag` 为 1 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:266] |
| 不写 VUI | VUI 不参与解码；时间信息要帧率，配置里没有帧率；H.264 一侧同样不写 | 照 MPP 写一段带时间信息的 VUI | [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 80 页] |
| level 按编码尺寸核 A.4.1 a)～c) 与 30 帧/秒的取样率 | 只核取样数时，窄长的尺寸会选到宽、高越限或取样率越限的一档 | 照 MPP 只拿配置的宽乘高比 `MaxLumaPs` | [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 262 页][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:142-154] |
| 尺寸上限 4096×2304 | 宽超过 4096 时 MPP 在 RK3588 上要开 tile；高的上限与 H.264 一侧的看门狗分档相同 | 支持宽 4096 以上并实现 tile | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:472-482] |
| 输入色度起点按 16 对齐的高 | 与 H.264 一侧相同，同一块 NV12 输入面两种编码都能用 | 按编码高（8 对齐）放色度 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1661-1683] |
| 同位运动矢量缓冲照 MPP 分配，不开 TMVP | 照 MPP 给地址与厂商实测的组合一致；不开 TMVP 时参数集与片头都简单 | 不分配、地址写 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2419-2427][推断] |
| `lists_modification_present_flag` 取 1 | 只有一个参考帧时片头相同；照 MPP 保持寄存器组合与厂商实测一致 | 取 0 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:444] |
| DPB 照 MPP 取 3 份 | 与 MPP 写出的参数集相同；不超过 `MaxDpbSize` | 按实际用到的两份取 2 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:136] |
| 参数集与寄存器取自同一份 `VENC_H265_PS` | 写字节与算寄存器各自取值时容易写岔，片头与参数集不一致时解码失败 | 两处各自写常量 | 无 |
| 调优段固定取场景标志 2、运动标志 0 的一行 | 厂商的缺省场景（非 IPC）加静止内容；本库没有跨帧统计，H.264 一侧同口径 | 做跨帧的运动与纹理分析再选行 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_tune.c 的 vepu580_h265e_tune_reg_patch] |
| 调优段写 RDO 的逐 QP λ 与 AQ 表，按片类型选 | MPP 每帧整段重写这些寄存器；每帧写表之后调优段随之每帧执行；每帧写表层不写参数段 | 把 λ 与 AQ 放进每帧写表层 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c 的 hal_h265e_v580_gen_regs 与 vepu580_h265_global_cfg_set] |
| 缩放表整表照 MPP 原样导入 | 表与规范 7.4.5 的缺省缩放列表（第 94 页，经 6.5.3 节的 scan 与式 7-45 映射）逐值一致，tmp 的推导脚本 384 项核对无一差异；硬件基准与规范同源 | 推导后另行生成、不用 MPP 的字面值 | [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 94 页][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c 的 vepu580_h265_scl_cfg] |
| 控制段与 H.264 共用一份写法 | 两种格式的控制段都是厂商公共结构的 `Vepu580CtlCommon`，取值与格式无关；H.264 上板查出控制段的错时一处改两边生效 | 各写一份 | 无 |
| 看门狗照 H.264 的四档时限写，`0x34` 的判定位两帧都写 1 | 随控制段共用而来；MPP 的 HEVC 写固定负载阈值、判定位只在 P 帧写，与帧类型无关的设置不宜随帧变 | 照 MPP 的 HEVC 写值 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2779-2781] |
| 基础段与地址不共用 | HEVC 的基础段结构与 H.264 不同（`hevc_vepu580_base`），共用只会多出按格式的分支 | 控制段与基础段一起共用 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:56-280] |
| 参考号的覆盖位照 MPP 的算法随片类型写 | 硬件按它决定片头是否出现参考号覆盖的语法元素；I 片不出现该元素，写值与厂商保持一致方便对照 | 两帧都写 0 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_syntax.c:172-176] |
| 另有外部参数集入口，不写参数集、字节数只是片 NAL | D3D12 规范要求宿主写参数集与整条码流；库只管寄存器写表 | 让宿主也调自写参数集的入口，参数集被写两遍 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50] |
| 外部参数集入口与自写入口共用写表构造 | 同一帧同一组字段时两条路径的写表逐条相同，只有一处算法要改 | 另写一份写表构造，两边容易写岔 | 无 |
| 编码宽高按 `CODED_SIZE` 拒绝，不按调用方的值改布局 | 布局定的是硬件的尺寸；宿主的 SPS 与硬件不等时码流按错误的尺寸解，改布局等于让硬件按另一个尺寸编 | 按调用方给的编码宽高改 `0x310` 与裁剪 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2688-2777] |
| 外部参数集入口不按 `StreamMin` 拒绝容量 | 码流缓冲的大小由宿主定；容量不够由硬件的溢出位报出 | 按布局的最小值拒绝，宿主无法用更紧的缓冲 | 无 |
| 外部参数集的 POC 与参考帧的 POC 由调用方给，结果判定不推进 | 与宿主写的 SPS 的位宽相合；库没有跨帧状态 | 库自己推进，与调用方的计数打架 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_syntax.c:202-203] |
| 变换层次深度只收 0，常量写在头文件一处 | 厂商驱动写出的深度就是 0，硬件不收这一项；深度写大而硬件按 0 编时码流不可解。查证有结论后改这一个常量 | 先按 mesa 依次试的一组报支持 | [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:286-287][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_header_gen.c:494-495] |
