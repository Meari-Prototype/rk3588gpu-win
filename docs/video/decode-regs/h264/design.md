# H.264 解码寄存器的设计

本文件写 H.264 模块的输入结构、私有表的分段与 CABAC 表的许可。

## 概述

H.264 的解码参数分三层：参数集（SPS/PPS）、图像级参数（POC、参考帧与场）与片级参数（码流地址与片数）。VDPU381 把这些参数分别放进寄存器、SPS/PPS 格、参考表与缩放表，再用一块私有表给硬件读。本模块把标准 DXVA 结构与表面表换成这些表项。

## 输入

- `DXVA_PicParams_H264`：图像级字段。
- `DXVA_Qmatrix_H264`：缩放表，标准 DXVA 用之字形次序，硬件用光栅次序；为空时按平坦 16。
- `DXVA_Slice_H264_Short`：每片的码流偏移与长度。
- 表面表：按 `Index7Bits` 给出亮度与 colmv 的 GPU 地址、该帧是否按场编码、colmv 是否有效。当前帧与有效参考用到的地址不能为 0。
- 码流：GPU 地址、只读的 CPU 指针、长度与缓冲容量；CPU 指针用来读第一个片的 NAL 头、查片表之外的片，容量非 0 时还用来核对按 16 字节对齐的填充段全为 0。

## 错误隐藏

出错的宏块由硬件从错误参考（reg132）隐藏，reg021 的 `error_intra_mode` 决定隐藏方式。本模块每帧按 MPP 的选法取错误参考：`FrameNumList` 小于当前 `frame_num` 的有效参考中最大的一个（non-existing 帧除外）；选中且不用加权预测时 `error_intra_mode` 为 0，出错宏块从这一参考拷贝；没有选中时错误参考是当前帧、`error_intra_mode` 为 1。位表与依据见 [reference.md](reference.md) 第 8.2、8.4 节。

## 片头核对

`vcodec_h264_check_slices` 按片表读每一片的起始码、NAL 头与片头的前三个 ue(v)，查出片头越界、片头不合规范、第一片缺失与片的次序错误。它与 `vcodec_h264_build` 分开：只报告，不改写表，也不拒绝这一帧；输入是应用交来的片表，在调用方按片表改排码流之前调用。RK3588 上解码核的 CABAC 出错检测关闭，这一类错误只能由驱动判出。核对的内容与依据见 [reference.md](reference.md) 第 8.9 节。

## 私有表

私有表的四段按 `vcodec_layout.h` 给出的偏移组织，段与段之间按 4 KiB 对齐：

| 段 | 偏移 | 大小 | 内容 |
|---|---|---|---|
| CABAC | 0 | 3840 | 928 个 32 位字加 128 字节 0 |
| 错误信息 | 4096 | 0 | 不使用 |
| SPS/PPS | 4096 | 12416 | 256 格，每格 48 字节，另加 128 字节 |
| RPS | 20480 | 384 | 16 个 frame_num 折算值、16 位 0、16 位层号位图与三张各 32 项的表 |
| 缩放表 | 24576 | 352 | 六张 4×4 表、两张 8×8 表，另加 128 字节 |

总大小 28672 字节。

### CABAC 表

- 表在私有表偏移 0，占 928 个 32 位字，共 3712 字节；段尾 128 字节为 0。
- 表的值是硬件事实，不能按标准重算；改动一个值会使 CABAC 码流解码出错。
- 表从 MPP 的 `hal_h264d_com.c` 按 MIT 导入；该文件用 `Apache-2.0 OR MIT` 发布，本库选择 MIT [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_com.c:1]。
- 主线的同名表是 GPL-2.0，不导入；与 MPP 的表同为 3712 字节，只用于核对 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:73-78]。

### 缩放表

八张表按光栅次序写进 352 字节的段：4×4 的六张各 16 个字节，8×8 的两张各 64 个字节，段尾 128 字节清 0。DXVA 给的是之字形次序，`vcodec_h264_scaling_write` 逐元素换回光栅次序：源表的第 j 个元素写到光栅位置 `zigzag[j]`。`DXVA_Qmatrix_H264` 为空时八张表全写 16。

该函数同时给出 PPS 格的缩放表使能位：八张表全为 16 时写 0，否则写 1。调用方把这个值传给 `vcodec_h264_spspps_write`。

### 初始参考表

`vcodec_h264_rps_lists` 按 H.264 8.2.4.2 从 `DXVA_PicParams_H264` 推出 P、B0、B1 三张初始参考表：帧图按 PicNum 与 POC 排序，场图先排帧表再按 8.2.4.2.5 交替取场，B 的 L1 与 L0 相同时交换 L1 的前两项。frame_num 跳号生成的 non-existing 帧进 P 表，只在 `pic_order_cnt_type` 为 0 时不进 B 表；`UsedForReferenceFlags` 两位都为 0 的项不参考。场图里一个参考帧的两场都参与参考（场对参考）时，RPS 里是同一个 DPB 下标的两项，底场位不同。三张表都不按 `num_ref_idx_active` 截断，因为参考表的修改命令与有效个数由硬件从片头读。

`vcodec_h264_rps_write` 把这 16 个 frame_num 折算值、16 位 0、16 位层号位图与三张表（每项 7 位）打包成段，按 128 位对齐。段的位表见 [reference.md](reference.md) 第 7 节。

- 当 `Pic` 为空时，两个函数都返回 `PIC_NULL`，字段名 `pic`。
- 当出参 `Out` 为空时，`vcodec_h264_rps_lists` 返回 `PRIV_NULL`，字段名 `rps.lists`。
- 当 `Cpu` 为空时，`vcodec_h264_rps_write` 返回 `PRIV_NULL`，字段名 `rps.cpu`；段小于 384 字节时返回 `PRIV_SIZE`，字段名 `rps.size`。

### 场与 MBAFF

- `field_pic_flag` 决定按场还是按帧处理。为 1（当前图是顶场或底场）时，初始参考表按场的规则排，参考表项带底场标志（见 [reference.md](reference.md) 第 7.5 节），POC 高位按场排；为 0 时初始参考表与 POC 高位都按帧的规则排。
- `MbaffFrameFlag` 只写进 SPS/PPS 格的 `mb_adaptive_frame_field_flag` 位（见 [reference.md](reference.md) 第 2 节），不改变参考表、POC 高位与 colmv 压缩位。`field_pic_flag` 为 1 且 `MbaffFrameFlag` 为 1 时，本模块仍按场图处理。
- `frame_mbs_only_flag` 写进 SPS 格的同名位，同时决定 SPS 格的高度、reg012 的 colmv 压缩位与 `vcodec_layout` 的 colmv 布局：为 1 时 SPS 高度是帧的宏块行数、压缩位为 1、colmv 按帧编码布局；为 0（场或 MBAFF）时 SPS 高度是帧的宏块行数的一半（PicHeightInMapUnits）、压缩位为 0、colmv 按场高的块布局乘 2，与 MPP 相同。为 0 而帧的宏块行数为奇数时返回 `FIELD_HEIGHT`。MBAFF 与场编码共用一块行缓冲，尺寸算式与 MBAFF 的依据见 [common/reference.md](../common/reference.md) 第 3 节。
- POC 高位的三十二个格子按场排：场图时第 i 个参考的顶场位写 0、底场位写 1；帧图时槽位被替换成当前帧的写 3。当前图的格子在场图写 `CurrPic.AssociatedFlag`，帧图写 0。
- 参考信息每参考 8 位：`FieldCoded` 来自表面表，说明该参考按场编码（含场对参考）；顶场与底场的使用位来自 `UsedForReferenceFlags`，colmv 有效位来自表面表。

`vcodec_h264_priv_init` 把 CABAC 表写到偏移 0，其余字节清 0。调用方在分配私有表之后调用一次；这一部分在作业执行期间不变，同一块缓冲可以给多个作业共用。

- 当 `Cpu` 为空时，函数返回 `PRIV_NULL`，字段名 `priv.cpu`。
- 当 `Size` 小于 28672 时，函数返回 `PRIV_SIZE`，字段名 `priv.size`，取值是传入的大小。

## 许可

- 本模块按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- MPP 里只有 Apache-2.0 的文件与主线的 GPL-2.0 文件只读：位的位置、宽度与段的范围是硬件事实，可以据此自己写定义与换算。
- CABAC 表只从 `hal_h264d_com.c` 导入，文件头保留原版权行并写明按 MIT 取用。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| CABAC 表按原样导入 | 表是硬件事实，不能按标准推出 | 按 CABAC 上下文重算 | [推断] |
| 缩放表逐元素换回光栅次序 | 硬件读光栅次序，DXVA 给之字形次序 | 把 DXVA 的表原样拷给硬件 | [推断] |
| 私有表的偏移与大小由布局模块给出 | 段的大小与对齐只写一处 | 每个格式各写一份偏移 | [推断] |
| 片头核对只报告，不拒绝 | 解码核对出错的宏块做隐藏，拒绝这一帧会让后续帧失去参考；核对出错时也不改变写进寄存器的值 | 片头有错就拒绝提交 | [推断] |
| 出错检测的各使能位与 MPP 在 RK3588 上的写值相同（reference.md 第 8.10 节） | 厂商只对 RK3588 关闭 CABAC 出错检测，没有写原因；打开之后正常码流会不会误报没有参考 | 打开 reg024、reg025 | [推断] |
| 原因码由库返回，原因行由调用方写 | 库不写日志，不知道调用方的日志格式 | 库内打印日志 | [推断] |
| 初始参考表由库按 8.2.4.2 推出并写满 32 项 | 标准 DXVA 结构不带参考表；片头的修改命令与有效个数由硬件读 | 只按 `num_ref_idx_active` 填前几项 | [推断] |
