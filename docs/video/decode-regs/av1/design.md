# AV1 解码寄存器的设计

本文件写 AV1 为什么经后处理器输出、每参考帧的 CDF 的做法、表面表与跨帧推导的取值、许可与库的接口总览。

## 概述

VDPU981 的 AV1 解码分两层：解码器把码流解成 4×4 分块的参考表面，后处理器把参考表面转成线性输出。硬件从码流缓冲的指定位置自己解析 tile，因此库只准备它查表要用的部分：序列与帧头参数、量化与分段、环路滤波、CDEF 与环路恢复、参考、运动矢量投影与全局运动、tile 信息、CDF 输入表与颗粒缓冲。

标准 DXVA 的输入是 `DXVA_PicParams_AV1`、`DXVA_Tile_AV1` 数组与一帧的 tile 数据，另加调用方保存的表面表与每参考帧的 CDF 副本。库把前两者与表面表换成写表与辅助缓冲，每帧调用一次。

| 组 | 内容 |
|---|---|
| 常量 | 格式号 17（与 reg003 的 `dec_mode` 同号）、单元号 2 |
| 布局 | 内部参考表面（4×4 分块的亮度、色度、mv 区）、后处理器输出、解码器级块、每作业的 CDF 两张表 |
| 表面表 | `VCODEC_AV1_SURFACE_TABLE`（128 项，按纹理号）：内部参考地址、宽高、位深、帧类型、order hint、`OrderHints[8]`、mi 尺寸、`Valid` 与 CDF 副本指针 |
| 写表 | `RKG_VID_SUB_PRIV`（单元 2、格式 17）；辅助缓冲由库写 CPU 指针 |
| 出参 | primary ref 的纹理号、是否用默认 CDF、缺失参考的位图、tile 数、推导出的 `tile_size_bytes`、颗粒是否施加 |

## 为什么经后处理器输出

| 事实 | 依据 |
|---|---|
| 原生输出只有 4×4 分块的 `NV12_4L4`（8 位）与 `NV15_4L4`（10 位），不压缩；参考帧就是原生输出 | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:327-353]` |
| 线性 NV12 与 P010 由后处理器输出，输出格式由后处理器的格式字段选择 | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:80-122；ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2281-2349]` |
| 序列带颗粒参数时经后处理器输出，颗粒加在后处理器的输出上 | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_drv.c:363-365]` |

当参考表面是 4×4 分块格式时，把它直接交给系统会得到画面错乱的输出，因为 4×4 分块的排法不是线性的行序。因此，库把参考表面留在分块格式，另写后处理器的输出格式、行距、亮度与色度地址，由后处理器转成线性 NV12 或 P010 输出。

限制：胶片颗粒只加在后处理器的输出上，参考不带颗粒 `[推断]`。当调用方需要参考与输出逐像素相同时，必须另经后处理器取回参考。

## 胶片颗粒的输入

库按帧施加颗粒：`film_grain.apply_grain` 为 1 的帧在本帧的后处理器输出上加颗粒，为 0 的帧不加。规则如下：

- DXVA 的颗粒字段都是规范读到的原值：`ar_coeffs_y`、`ar_coeffs_cb`、`ar_coeffs_cr` 与 `cb_mult`、`cb_luma_mult`、`cr_mult`、`cr_luma_mult` 是加 128 之后的值，`cb_offset`、`cr_offset` 是加 256 之后的值。库读时减去 128 或 256。依据：MPP 的 DXVA 填写原样放 `*_plus_128`，读出时减 128 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1123-1135][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1722-1762]。mesa 的 d3d12 解码器把 VA 的有符号系数原样填进 `ar_coeffs_*` [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:605-611]，与此不同。调用方按有符号系数填写时，每个系数被多减一次 128，颗粒块整体错误，每个施加颗粒的显示帧的输出都与参照不同。
- `update_grain` 为 0 时由调用方从 `film_grain_params_ref_idx` 那一槽取回参数、换上本帧的 `grain_seed` 再填 DXVA（规范 7.21 的 load_grain_params）；库只看 DXVA，不按参考找参数。
- 隐藏帧（`show_frame` 为 0、`showable_frame` 为 1）照样按自己的参数施加颗粒，结果留在该表面的后处理器输出里。以后经 `show_existing_frame` 显示时，规范用同一份参数与同一个种子施加颗粒，结果与解码时的输出相同，因此不重新提交。
- 参照：libaom 测试向量的 `.md5` 是施加颗粒之后的输出 `[推断：libaom 的解码器缺省施加颗粒]`。

## 每参考帧的 CDF

[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:1212-1280；ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_entropymode.c:4198-4424；ext-src/rockchip-mpp/mpp/common/av1d_common.h:219-316]

硬件只有两个 CDF 指针：输入表（`swreg173`）与输出表（`swreg171`）。解码前硬件从输入表读概率，解码后把更新过的概率写到输出表。AV1 的概率按参考帧继承，而标准 DXVA 不提供上一帧的 CDF。因此，库在调用方的表面表里为每个表面保存一份 CPU 侧 CDF 副本，并在每次提交前后各做一步。

| 项 | 大小 | 内容 |
|---|---|---|
| 主表 | 12,256 字节 | 硬件布局的概率表，MV 区在偏移 2192 |
| MV CDF | 138 字节 × 2 | 普通 MV 一组、intrabc 一组 |
| 副本 | 12,544 字节 | 主表加两组 MV CDF，按 64 字节对齐（本库设计） |

副本的排法：主表在前，普通 MV 组在偏移 12,256，intrabc 组在偏移 12,394；有内容的字节是 12,532，末尾 12 字节是填充。主表的 MV 区与普通 MV 组在解码后保持一致。输入表与输出表各是每作业的 12,288 字节块，只用到前 12,256 字节的主表。

- `vcodec_av1_cdf_prepare(Pp, SrcCdf, InTable)`：把源副本（或默认表）组装进本作业的 CDF 输入表。`primary_ref_frame` 为 7（帧内帧与错误恢复帧）或调用方不给副本时用默认表，默认表按 `base_q_idx` 分四档（≤ 20、≤ 60、≤ 120、其余）；否则用调用方给的 primary ref 那一帧的副本。帧内帧（`frame_type` 为 KEY 或 INTRA_ONLY）另把输入表的 MV 区换成源的 intrabc 组，其余帧用普通 MV 组；错误恢复的帧间帧虽然 `primary_ref_frame` 也为 7，仍用普通 MV 组。默认表的两组 MV 取默认值。
- `vcodec_av1_cdf_finish(Pp, SrcCdf, OutTable, DstCdf)`：把输出表取回到本帧表面的副本。`disable_frame_end_update_cdf` 为 0 时主表取输出表，帧内帧把输出的 MV 区存为 intrabc 组、主表的 MV 区与普通 MV 组取源；其余帧把输出的 MV 区存为主表的 MV 区与普通 MV 组、intrabc 组取源。为 1 时本帧副本取源；源为默认表时按 `base_q_idx` 组装。
- 这两个函数已实现并有主机单测（`vcodec_av1_cdf_test.c`），单测覆盖帧类型 0～3、`primary_ref_frame` 0～7、两种 `disable_frame_end_update_cdf`、四个档、默认 intrabc 组与源为空。

限制：当本帧继承某一参考的 CDF 时，输入表要等该参考那一帧的作业完成之后才能组装，因为参考的副本由它的输出表取回。探针一帧一交，天然满足；D3D11 视频接口要按参考帧的作业栅栏等完成。

默认表由入库脚本 `vcodec_av1_cdf_import.py` 从主线 `rockchip_av1_entropymode.c` 的表段生成到 `vcodec_av1_cdf_data.c`（BSD-2-Clause，AOM 2016，附 AOM 专利许可 1.0），生成的文件头保留 AOM 版权行、BSD-2 全文与专利许可说明 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_av1_entropymode.c:60-4196]。硬件布局的结构体写在 `vcodec_av1.h`，以 MPP `common/av1d_common.h`（`Apache-2.0 OR MIT`）的字段大小与次序为对照自写，不读主线 GPL 的结构头。MPP 的 `av1d_entropy.c`（`Apache-2.0 OR MIT`）与 mesa 的 `ac_vcn_av1_default.h`（MIT）的表只用于逐值核对，不导入。

## 表面表与跨帧推导

标准 DXVA 的 `DXVA_PicParams_AV1` 给本帧的图像参数，另给 8 个 DPB 槽到纹理号的映射（`RefFrameMapTextureIndex[8]`）与 7 个参考的槽号（`frame_refs[i].Index`，即 `ref_frame_idx[i]`）。它不给每个参考帧解码时的 `order_hint`、它自己的 `OrderHints[8]`、`frame_type` 与 mi 尺寸，也不给 `ref_frame_sign_bias`、`skip_mode_frame[2]`、`coded_lossless`、`last_active_seg`、`preskip_segid` [参考: ext-src/rockchip-mpp/mpp/common/av1d_syntax.h:178-231]。前一组要跨帧保存，后一组要按规范从本帧参数与保存的值推导。

库不保存状态。调用方给一张 128 项的表面表（`VCODEC_AV1_SURFACE_TABLE`），按纹理号记一项；每帧提交成功后调 `vcodec_av1_surface_commit` 写本帧的元数据，下一帧调 `vcodec_av1_state_derive` 读这张表重建 `RefOrderHint[]` 并推导取值。CDF 副本的 CPU 指针也放在表面项里，由调用方按 64 字节对齐分配，库只保存指针、不分配。跨帧状态因此只存在于调用方给的表面表与 CDF 副本里，库本身没有全局可写状态。

| 项 | 做法 | 依据 |
|---|---|---|
| `order_hint`、`OrderHints[8]`、`frame_type`、mi 尺寸 | 提交成功时写进本帧表面项；下一帧按 DPB 槽的纹理号读回 | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:158-176]` |
| `ref_frame_sign_bias` | 规范 5.9.2 末尾与 5.9.3 的 `get_relative_dist`：符号位等于 `get_relative_dist(RefOrderHint[ref_frame_idx[i]], OrderHint) > 0` | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:724-766]` |
| `skip_mode_frame[2]` | 规范 5.9.22：在有效参考里找最近前向与后向，没有后向时找次近前向，两块取下标较小、较大者加 `LAST_FRAME` | `[参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:319-385]` |
| `coded_lossless` | 规范 5.9.2：五个 `delta_q` 全 0，且八段的 `qindex` 全 0；`qindex` 是 `Clip3(0, 255, base_q_idx + FeatureData[段][ALT_Q])` | `[参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:387-416]` |
| `last_active_seg`、`preskip_segid` | 规范 5.9.14：有任一 feature 的最大段号，feature 号 ≥ 5 时置 preskip | `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:972-983]` |

判定用的 DXVA 字段：`order_hint_bits` 为 0 表示不启用 order hint，此时 `get_relative_dist` 恒为 0、符号位全 0、skip mode 不允许；`coding.reference_mode` 是规范的 `reference_select`，为 0 时 skip mode 不允许；帧内帧（`frame_type` 为 KEY 或 INTRA_ONLY）不执行符号位与 `OrderHints` 的推导，两者全 0。`coding.skip_mode` 是块级的 `skip_mode_present`，不参与 `skip_mode_frame` 的推导，写表层按它决定是否使用推导出的两帧。这三项的对应关系见 mesa d3d12 前端 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:447-448]。

`preskip_segid` 的 feature 号用规范 5.9.14 节的 `>= SEG_LVL_REF_FRAME`（即 ≥ 5），feature 5（参考帧）、6（跳过）、7（全局运动）任一有效即置 1。MPP 的解析器写作 `> 5`，只覆盖 6、7；主线与规范一致用 `>= 5` [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_codec.c:977-987][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:972-980]。本库按规范取 `>= 5`。

mi 尺寸按规范 5.9.9 的 `compute_image_size`：`MiCols = 2 × ceil(宽 / 8)`、`MiRows = 2 × ceil(高 / 8)`，单位是 4 个像素，宽用编码宽度（超分辨率时是水平下采样后的宽）。DXVA 的 `width` 在超分辨率时是放大后的宽，用它算会让 MI 网格偏大，运动矢量投影挑参考时也会跟着错；写表宽度的换算由序列与帧头参数段处理。

## 许可

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- 主线 Linux 的 `rockchip_vpu981_regs.h`、`rockchip_vpu981_hw_av1_dec.c`、`rockchip_vpu_hw.c` 与 `hantro*` 是 GPL-2.0，只读：寄存器的位、宽度与段的范围是硬件事实，据此自己写定义，不复制代码段、注释原文或连续的语句。
- MPP 的 `hal/vpu/av1d/*` 只有 Apache-2.0，只读：寄存器的位与宽度是硬件事实，据此自己写字段定义与换算。MPP 的 `codec/dec/av1/*` 与 `common/av1d_common.h`、`common/av1d_syntax.h` 是 `Apache-2.0 OR MIT`，按 MIT 取用或只作参照。
- 默认 CDF 表只经上述脚本从主线生成；MPP 与 mesa 的表只用于逐值核对，不导入。核对结论：主线与 MPP 的 72 张表逐值相同；mesa 的同一批表在去掉 libaom 每组的末尾 0 与计数器后数值相同，排法差异只有四处：partition 第 0 行打包 LR 的 3 张、`intra_ext_tx` 合成一张、色板颜色索引按尺寸打包、`eob_extra` 的 22 个上下文中只用第 3～11 个。mesa 另有一张均匀的 `default_seg_tree_cdf`，硬件布局不用。普通 MV 组与 intrabc 组的默认值相同。
- 胶片颗粒的高斯序列从 mesa 的 `ac_vcn_av1_default.h`（MIT）导入，文件头保留 mesa 的版权与 MIT 全文 [参考: mesa/src/amd/common/ac_vcn_av1_default.h:2779-2967]；与规范的附加表逐项相同。颗粒块的生成（随机数、白噪声、自回归滤波与裁剪）、scaling LUT 与缓冲打包按规范 7.18.3.2～7.18.3.5 自写，以主线 `rockchip_av1_filmgrain.c`（`GPL-2.0-only OR Apache-2.0`，只读）与 mesa 的 `ac_vcn_dec.c`（MIT）为对照，不复制代码段。
- mesa 的 d3d12 与 va 前端（Microsoft 编写，MIT）用于核对标准 DXVA 的语义 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:400-426]。

## 接口总览

库是纯 C（C11），只包含 C 标准头、`<windows.h>`、`<dxva.h>` 与共享契约头 `rk3588gpu_wddm.h`；不分配内存、不写日志、没有全局可写状态，可重入。出错返回原因码，出参给字段名与取值。

| 组 | 作用 |
|---|---|
| 常量 | `vcodec_wtab.h` 的 `VCODEC_WTAB_UNIT_VDPU981` = 2、`VCODEC_WTAB_FMT_AV1` = 17；`vcodec_wtab_init` 按格式号取单元号，`vcodec_wtab_check` 按单元核对 |
| 寄存器字段 | `vdpu981_regs.h`：前半是公共与模式、序列与帧头标志、量化与量化矩阵、无损、分段、环路滤波；后半是 CDEF 与胶片颗粒、位深与超分辨率、参考的尺寸与缩放、参考的符号与复合预测、运动矢量投影与全局运动方式、tile、后处理器与自适应滤波、超时，以及全部 64 位地址寄存器的高半与低半 |
| 缓冲布局 `vcodec_av1_layout` | 内部参考表面（亮度、色度、mv 区的偏移与大小）、后处理器输出（行距与对齐高度）、解码器级块（含全 0 段图区）、每作业的 CDF 两张表、码流长度；宽收 64～4096、高收 64～2304，超出写原因拒绝。后处理器部分另有 `vcodec_av1_pp_layout`，码流长度另有 `vcodec_av1_stream_size`，入口按每帧的输入调用。算式与偏移见 [reference.md](reference.md) 第 1 节 |
| 表面表 `vcodec_av1_surface_commit` | 提交成功后按纹理号把本帧元数据写进 `VCODEC_AV1_SURFACE_TABLE` 的一项：三个 GPU 地址、宽高位深、`frame_type`、`order_hint`、`OrderHints[8]`、mi 尺寸、`Valid` 与 CDF 副本指针 |
| 跨帧推导 `vcodec_av1_state_derive` | 每帧一次：按表面表重建 `RefOrderHint[]`，推导 `ref_frame_sign_bias`、`OrderHints[8]`、`skip_mode_frame[2]`、`coded_lossless`、`last_active_seg`、`preskip_segid`；纯计算，不改表面表。`vcodec_av1_relative_dist` 是规范 5.9.3 的相对距离 |
| 序列与帧头参数段 `vcodec_av1_frame_params` | 把序列头与帧头的图像级参数换成寄存器值：公共与模式的固定值（寄存器 50、56 写 0）、帧头开关、量化与量化矩阵、无损、以 8 像素为单位的宽高与补零（宽度用编码宽度）、超分辨率的步长与初值、插值滤波、复合预测方式与变换方式。写进 `VCODEC_AV1_REG_SET`，各段按位或，入口按偏移升序发条目；寄存器与算式见 [reference.md](reference.md) 第 5 节 |
| tile 段 `vcodec_av1_tile_params` | 把 `DXVA_Tile_AV1` 数组换成 tile 信息块，推导 `tile_size_bytes`（一帧可以有多个 tile 组）与码流起点，写 tile 的寄存器字段；核对越界、重叠与乱序。见 [reference.md](reference.md) 第 6 节 |
| 分段与环路滤波段 `vcodec_av1_filter_params` | 八个段的量化与符号、四个平面的滤波级差值、参考帧、跳过与全局运动、`last_active_seg`、段图读地址，以及四个基准级、锐度、参考与模式的调整与 delta lf。见 [reference.md](reference.md) 第 7 节 |
| CDEF 与 LR 段 `vcodec_av1_filter_cdef_lr` | CDEF 的开关、阻尼、强度组数与四组强度，环路恢复的方式与单位，以及五类行缓冲的 GPU 地址。见 [reference.md](reference.md) 第 8 节 |
| 参考帧段 `vcodec_av1_refs_params` | 七个参考的地址、编码宽高与缩放、符号位、参考帧数与 skip 模式的两个参考；无效的参考填当前帧并记进缺失位图，帧内块复制时七个参考都是当前帧，帧内帧的七个参考按无效处理。见 [reference.md](reference.md) 第 9 节 |
| 运动矢量投影段 `vcodec_av1_mfmv_params` | 挑出最多三个可用的参考帧作为三组投影的源，写三组的开关与参考类型、三组各七个偏移，以及当前帧与七个参考的双向距离。见 [reference.md](reference.md) 第 10 节 |
| 全局运动段 `vcodec_av1_gm_params` | 把七个参考的 `wmmat` 按硬件次序写进解码器级块的 `GlobalModel` 段，按规范 7.11.3.6 计算 shear 的四个参数，并把 `wmtype` 写进寄存器 184～188、257、262 的 bit27～28。见 [reference.md](reference.md) 第 11 节 |
| 胶片颗粒段 `vcodec_av1_fg_blocks`、`vcodec_av1_fg_params` | 按规范 7.18.3.3 生成亮度 64 × 64、Cb 与 Cr 各 32 × 32 的颗粒块：11 位的随机数取高斯序列，按 `ar_coeff_lag` 做自回归滤波，色度另加一个亮度项，结果裁剪到颗粒范围。`vcodec_av1_fg_params` 另按规范 7.18.3.4 生成三张 scaling LUT，按硬件布局把 LUT 与颗粒块打包进颗粒缓冲，并写寄存器 7、8、28、29 的颗粒字段与地址 95。见 [reference.md](reference.md) 第 12 节 |
| CDF | `vcodec_av1_cdf_prepare` 与 `vcodec_av1_cdf_finish`，见上节 |
| 入口 `vcodec_av1_build_ex` | 每帧一次：核对不支持的取值、核对本帧装得下调用方建解码器时的布局（见"解码器级布局"一节）、按本帧核对后处理器输出、核对码流并补零、调跨帧推导与各段、写入口负责的寄存器、按可写表逐条发出 218 条条目、标地址标志、写超时、本地核对；出参见"概述"一节的表。出错结构另带写表出错的寄存器偏移与核对层原因码 |

- 单元 2 的可写表 218 条、地址表 45 条，与内核的作业校验逐项相同，见 [公共层接口](../common/reference.md)第 2 节。库里只有 `vcodec_wtab.c` 的一份，入口经 `vcodec_wtab_vdpu981_writable` 按序遍历它。
- 限制：库不分配内存；调用方为每个表面提供一份 12,544 字节的 CDF 副本，为每个在途作业提供 CDF 输入表与输出表。
- 限制：标准 DXVA 不提供 `refresh_frame_flags`、参考的 order hint、`OrderHints[8]`、`frame_type`、mi 尺寸、`ref_frame_sign_bias`、`skip_mode_frame`、`coded_lossless`、`last_active_seg`、`preskip_segid` 与 `tile_size_bytes`。前一组由库按表面跨帧保存或推导（见"表面表与跨帧推导"一节），`tile_size_bytes` 从码流缓冲里每个 tile 前的大小字段读出：取与 `DataSize − 1` 相符次数最多的字段宽度，码流里没有大小字段时写 4（[reference.md](reference.md) 第 6.3 节）。

## 解码器级布局

内部参考表面与解码器级块在建解码器时按解码器的宽、高、位深与最大 tile 列数分配一次，表面表的色度与 mv 地址也按这份布局的偏移填；之后每帧的尺寸可以更小（参考的宽高按帧记在表面表里），但不能更大。入口因此按这份布局工作，不按本帧另算：

- 调用方把建解码器时的布局经 `VCODEC_AV1_BUILD_IN.DecoderLayout` 传入，不能为 NULL（为 NULL 时按 `POINTER` 拒绝，字段 `decoder_layout`）。入口核对本帧放大后的宽、高、位深与 `tiles.cols` 都不超过它，超出时写出字段与取值拒绝（`DECODER`）；解码器级块各段的偏移都取它。本帧比建解码器时大的码流（中途增大分辨率、`frame_size_override`、配置错误的应用）因此在入口被拦下，不会让硬件写出分配的末尾。
- 后处理器输出与码流长度按每帧的输入另行核对：后处理器按放大后的宽写出，行距按 `width` 核对。
- 这一核对保护的范围：入口写进 `DecCpu` 的全局运动、tile 信息与颗粒缓冲三块，以及 primary ref 的 MI 网格与本帧不同时对全 0 段图区（`DecCpu` 加 `SegMapZero.Offset` 起、`SegMapZero.Size` 字节，大小为一帧的 mv 大小，1080p 约 1.9 MB）的清 0，以及硬件按布局偏移写的去块（`DbData`、`DbCtrl`）、CDEF、超分辨率、环路恢复与 `McSync` 各段，都落在按这份布局建的分配之内。
- primary ref 那一帧是否可用（决定用哪份 CDF）由 `vcodec_av1_primary_ref_texture` 一处判定，含表面的 `Valid`；入口的出参与调用方取 CDF 副本用同一判定。

### 全 0 段图区

primary ref 与本帧的 MI 网格不同时（参考缩放的码流），规范规定上一帧的段号全部取 0（[reference.md](reference.md) 第 7.2 节）。段图读地址（寄存器 81）不能写 0：分段启用、`update_map` 为 0 或 `temporal_update` 为 1 时硬件要读上一帧的段号，写 0 会去读地址 0。因此解码器级块末尾留一块与 mv 区一样大的全 0 段图区，这时寄存器 81 指向它。

- 由谁清 0：库的入口。调用方按 `Dec.Size` 分配即可，不需要自己清 0，也不需要知道这一区的存在。
- 何时清 0：每一帧只要寄存器 81 指向这一区，入口就在写表之前把它整块清 0（解码器级块是调用方给的可写 CPU 映射 `DecCpu`）。硬件只读这一区、不写它；清 0 只发生在 primary ref 的网格与本帧不同的帧，其余帧不写它，最大 7680×4320 时约 6.1 MB。
- 不在建解码器时清一次就算：库没有跨帧状态，不知道这一区是否被调用方的其它代码动过；按帧清 0 不依赖调用方的分配方式与初值。

## 写表与各段的分工

各段只把本段的字段按位或进 `VCODEC_AV1_REG_SET` 的 `Value[寄存器号]`，不清表、不发条目；入口最后按可写表的偏移升序一次发出条目。同一寄存器的字段分属几段（寄存器 5 的 CDEF 开关、delta lf 与码流起始位，寄存器 7 的差分量化和 CDEF、颗粒，寄存器 9 的缩放分母和符号、投影、tile），各段各发一条会重复，因此只在入口发一次。

| 项 | 做法 |
|---|---|
| 可写表 | 单元 2 的 218 个偏移，每个偏移一条，值可以为 0；条目按偏移升序、不重复 |
| 地址标志 | 只标本帧用到的低半地址寄存器；其余地址寄存器写普通值 0 |
| 帧内帧的参考 | 七个参考填当前帧、按普通值写，不标地址标志，因此没有 0 地址 |
| 缺失参考 | 填当前帧，仍标地址标志（硬件会读这七个寄存器） |
| 地址范围 | 地址超过 32 位按原因拒绝；写表只存低半，高半由内核写 0 |
| 超时 | 寄存器 318、319 写固定周期数 `0xfffffff` 并置覆盖位，不按像素数分档，与主线和 MPP 的 VDPU981 相同；调用方给出非 0 的阈值时原样写 |
| 本地核对 | 出表前调 `vcodec_wtab_finish`，规则、次序与原因码与内核的作业校验相同 |

各段的分工：

| 段 | 写的寄存器与缓冲 | 依据 |
|---|---|---|
| 序列与帧头参数段 | 公共与模式的固定值（寄存器 50、56 写 0）、帧头开关、量化与量化矩阵、无损、尺寸与补零、超分辨率、插值滤波、复合预测与变换方式 | [reference.md](reference.md) 第 5 节 |
| tile 段 | tile 信息块、tile 的寄存器字段、`context_update_tile_id`、`tile_size_bytes`、码流起始位 | 第 6 节 |
| 分段与环路滤波段 | 八个段的参数、分段开关、量化差值的符号、`last_active_seg`、段图读地址、环路滤波的级别与调整、delta lf | 第 7 节 |
| CDEF 与 LR 段 | CDEF 的开关、阻尼、强度组数与强度，LR 的方式与单位，五类行缓冲的地址 | 第 8 节 |
| 参考帧段 | 参考帧数、七个参考的宽高与缩放、符号位、skip 模式的两个参考 | 第 9 节 |
| 运动矢量投影段 | 三组投影的开关、参考类型、偏移与两个距离 | 第 10 节 |
| 全局运动段 | `GlobalModel` 缓冲的七个参考、shear 的四个参数、运动方式 | 第 11 节 |
| 胶片颗粒段 | 颗粒缓冲的 LUT 与两块颗粒、颗粒的寄存器字段与地址 | 第 12 节 |
| 后处理器输出段 | 输出开关、格式、行距、输入与输出尺寸、重复次数 | 第 1.2 节 |
| 入口 | 码流长度、缓冲长度、起始偏移、两档超时、全部地址寄存器与写表条目 | 第 13 节 |

原因码分两层：各段有自己的原因码（`VCODEC_AV1_FRAME_*`、`VCODEC_AV1_TILE_*` 等），入口把它们映射成自己的码（`VCODEC_AV1_BUILD_REJ_FRAME`、`..._TILE` 等），`Err.Field` 与 `Err.Value` 保留该段的字段名与取值。调用方只看入口的码就能知道哪一段拒绝，看 `Field` 与 `Value` 就知道是哪个字段。入口自己的参数检查（profile、位深、色度、当前纹理号、超分辨率分母、地址、布局、码流容量）各有独立的码。见 [reference.md](reference.md) 第 13.6 节。

## 地址的来源与范围

写表里带地址标志的条目都是调用方给的 GPU 虚拟地址（进程的 GPU 页表里的地址），不是物理地址，也不是影子页表的地址。AV1 单元的读写经它自己的 Verisilicon IOMMU（VSI）翻译，VSI 的页表是内核按进程的 GPU 页表同步出来的影子页表，同一个 GPU 虚拟地址因此在 GPU 与 AV1 单元上指向同一块显存。

| 项 | 范围 | 由谁保证 |
|---|---|---|
| 地址宽度 | 32 位：VSI 的 IOVA 是 32 位，写表只存低半，高半寄存器由内核写 0 | 库拒绝超过 32 位的地址；内核拒绝高半寄存器 |
| 地址区间 | 本进程预留区之后、`0xFFE00000` 之下 | 内核的作业校验与影子页表用同一组范围条件 |
| 映射 | 地址落在调用方映射过的分配里 | 调用方；没有映射的地址在开发板上报成总线错误，见下 |
| 物理页 | 可以在 4 GiB 以上：VSI 的页表项能表示 40 位物理地址 | 内核的影子同步 |

- 进程的其它分配（例如用户态驱动在 `0x8000_0000_0000` 附近的堆）在 4 GiB 以上，不进影子页表；内核的影子同步对它们写一行"clipped at 0xFFE00000 or 4 GiB"的 `D` 级日志。这些分配不在写表里，被剪掉不影响 AV1 的作业。
- 开发板实测：探针在节点 2 上的地址都在 `0x10200000` 附近（预留区 `[0x200000, 0x10200000)` 之后），17 个地址条目都在范围内；物理页在 `0x4_0000_0000`～`0x5_FFFF_F000` 之间。
- 翻译不到的地址：开发板实测，VSI 打开了 AHB 异常应答（`0x380` 的 bit0），后处理器输出写到没有映射的 `0xFFC00000` 时由 VSI 回总线错误，AV1 报 swreg1 = `0x00003101`（bit13 总线错误与 bit12 完成同时置起，另有 bit8 与 bit0），VSI 的中断状态 `0x384` 保持 0。驱动按失败判这一作业并复位 AV1，不判页错误；探针的 `av1_fault_badaddr` 把总线错误与页错误都视为预期结果，不接受只有完成位的读数。
- 判定之后迟到的中断：同一帧在判定之后，ISR 又读到 swreg1 = `0x00001100`（开发板实测，`0xE08` 的读数）。这时作业已经出队，这一读数不属于任何作业。`0xE08` 的 `Av1Last` 因此取最近一次判过的作业所依据的读数，不取 ISR 的最近读数；否则总线错误的一帧在探针看来只有完成位，也会被清源之后的 0 盖掉。
- 内部参考表面的宽高按 16 对齐（[reference.md](reference.md) 第 1.1 节），色度与 mv 区的地址因此都是 256 字节的倍数。

## 第一帧的影子页表

进程第一次在节点 2 上建视频上下文时，内核建立它的 VSI 影子页表。此时 dxgkrnl 还没有设置过根页表，首次填充没有可走的表，内核写一行"root page table unknown … first fill skipped"的 `W` 级日志并跳过。此后的每一次 GPU 页表更新（各级的 UPDATE）都经分页执行路径的同一个钩子同步进影子，根页表的第一次 UPDATE 到来时重走整棵表。

开发板实测：第一帧提交之前，根、1 GiB 与 2 MiB 三级的重走都已执行（每级 2 页写入），各解码缓冲的叶级更新也已同步，影子页表在第一帧之前已经完整，不需要另做补全。作业要用上它，还要求作业开始时 VSI 切到本进程的 PTA：PTA 基址只在分页由关到开时生效，切换的写法见 [Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md)的"切换页目录"。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参考表面是 4×4 分块格式，线性输出经后处理器 | 原生输出只有分块格式 | 让硬件输出线性格式 | [推断] |
| 每参考帧的 CDF 用 CPU 副本 | 标准 DXVA 不提供参考帧的概率；硬件只有输入、输出两个指针 | 在库里缓存全部参考的概率 | [推断] |
| 跨帧状态放调用方给的表面表 | 库不分配、不写日志、没有全局可写状态；表面表与 CDF 副本由调用方按纹理号维护 | 库内另设一份全局状态 | [推断] |
| 写表的值按寄存器号累积，各段只按位或 | 同一寄存器的字段分属几段（CDEF 开关与 delta lf、差分量化和颗粒、缩放分母与符号），各段各发条目会重复 | 各段各自追加条目，最后再合并 | [推断] |
| `preskip_segid` 取规范 5.9.14 的 `>= 5` | 规范与主线一致；MPP 的 `> 5` 遗漏 feature 5（参考帧） | 按 MPP 的 `> 5` | [推断] |
| 每次提交只收一帧的全部 tile | 硬件按 `DXVA_Tile_AV1` 的次序从码流缓冲自己的位置解析 tile，跨帧的 tile 无法归属 | 按 tile 分批提交 | [推断] |
| 写表填进程的 GPU 虚拟地址，经 VSI 的影子页表翻译 | 每个进程一份影子页表，GPU 与 AV1 单元看到同一组地址；作业校验与影子页表共用范围条件 | 为 AV1 缓冲另分配 4 GiB 以下的物理地址并填物理地址（要在分页之外另管一套地址，无法按进程隔离） | [推断] |
| 参考表面的宽高按 16 对齐，一行再按 128 位对齐 | 主线与 MPP 都按对齐后的尺寸算亮度；按原始宽高算时色度起点只按 4 字节对齐、亮度区偏小 | 按原始宽高算亮度 | [推断] |
| 入口按调用方建解码器时的布局工作，核对本帧装得下 | 内部参考表面与解码器级块按建解码器时的尺寸分配；按本帧另算的布局与实际分配无关，本帧更大时硬件写出分配末尾 | 每帧另算一份布局（不核对调用方的分配） | [推断] |
| 尺寸不同的 primary ref 的段图读全 0 区 | 规范在网格不同时取全 0 段号；寄存器 81 写 0 会读地址 0 | 置段图不用、寄存器 81 写 0；照旧读尺寸不同的 mv 区（越界、段号错） | [推断] |
| `tile_size_bytes` 从每个 tile 前的大小字段读出，按票数取宽度 | 码流缓冲里有大小字段，DXVA 的 `DataOffset` 指向字段之后；组内最后一个 tile 前没有大小字段，相邻 tile 的间隙不等于它（一组两个 tile 时间隙是 0，开发板实测 Argon `test1115` 因此写错） | 按相邻 tile 的间隙推导（一组两个 tile 时推不出）；恒写 4（多 tile 的帧与帧头不符） | [推断] |
| 没有映射的地址按总线错误判失败 | 开发板上这类访问由 VSI 回 AHB 异常，单元报 bit13，VSI 不报故障，驱动无从区分总线错误与翻译失败 | 把 bit13 一律当作页错误上报 | [推断] |
