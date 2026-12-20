# HEVC 解码寄存器的设计

本文件写 HEVC 为什么走硬件参考集模式、参考集表的做法、许可与库的接口总览。

## 概述

VDPU381 的 HEVC 解码参数分四层：参数集、图像级参数、片级参数与每帧私有表。硬件从码流起点自己解析片头，因此库只准备它查表要用的部分：SPS/PPS 格、SPS 级参考集表、缩放表与 CABAC 表，再连同 POC、参考地址与输出表面写进五段寄存器。

标准 DXVA 的输入是 `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC`、`DXVA_Slice_HEVC_Short` 与一帧的片段。库把前三者与表面表换成写表与私有表，每帧调用一次，不带跨帧状态。

## 参考集方式

### 选择

参考集走硬件参考集模式：库写一张 3200 字节的 SPS 级参考集表，硬件按片头的 `short_term_ref_pic_set_idx` 与 `lt_idx_sps` 查表，片头显式的集合由硬件自己解析。

| 理由 | 说明 |
|---|---|
| 这款芯片的既有做法 | MPP 在产品号 `0x53813f05` 与 `0x032a3f03` 时走硬件参考集：写 SPS 级表、reg012 的 `wait_reset_en` 置 1、reg103 的 `ref_pic_layer_same_with_cur` 写 `0xffff`、reg064 的 `rps_mode` 写 0。软件参考集的一支只在其它产品号进入，寄存器结构里没有软件参考集的字段 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:996-1007][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:283-296] |
| 主线的 VDPU381 同样 | 没有 SPS 参考集表时只打印一条告警，注释写着会输出错帧；为此给 V4L2 加了参考集表的控制 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:603-612] |
| 软件参考集没有可用的实现 | 每片一包的做法只在 RK3399 的老单元上实现过，VDPU381 上没有任何实现用过 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc.c:293-380] |

代价：标准 DXVA 没有 SPS 级参考集表，也没有 VPS、SPS、PPS 的号。库要从片头还原本帧的集合，按规范 7.4.8 反推被预测的集合，长期参考按 `RefPicSetLtCurr` 的次序配对。规范 8.3.2 允许不用于本帧的参考（Foll）在 DPB 里缺失，库只要求用于本帧的各项与 DXVA 一致。片头的参考集推不出时返回原因码，不写半张表。

### 表的内容

| 段 | 大小 | 内容 |
|---|---|---|
| 长期参考 | 32 × 32 位 | 16 位 POC 低位、1 位"用于本帧"、15 位 0 |
| 短期参考集 | 64 × 48 字节 | 4 位负数个数、4 位正数个数、15 组"16 位 delta POC + 1 位用于本帧"，共 263 位；按 64 位对齐到 40 字节，再补 8 字节 |

两段合计 32 × 4 + 64 × 48 = 3,200 字节。表里放展开后的 delta POC；SPS 里的帧间预测已先展开为具体集合 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:300-359][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-hevc-common.c:153-260]。

### 做法

1. 每帧解析第一个片段的片头（含防竞争字节）到长期参考一节，取 `pps_id`、`short_term_ref_pic_set_sps_flag` 与下标、片头参考集与长期参考各项；位数用 DXVA 的 `wNumBitsForShortTermRPSInSlice` 与 `ucNumDeltaPocsOfRefRpsIdx` 核对：显式集合时位数须相等；用 SPS 下标时位数填 0（MPP 的填法）或下标的位数都接受。依赖片段与其后各片段只核 NAL 类型。
2. 非 IDR 帧用 `RefPicList` 还原本帧的短期集合（IDR 不还原，整张表为 0）：有效且不是长期参考的项按 delta POC 排，负值降序为 S0、正值升序为 S1；在 `RefPicSetStCurrBefore` 或 `After` 里的项置"用于本帧"。
3. 片头用下标时写 `st[下标]`；片头显式且不做帧间预测时不写，硬件自己解析集合体；片头显式且做帧间预测时反推一组 `st[RefRpsIdx]`，使硬件按规范 7.4.8 由它、`delta_rps` 与两组标志推出的集合中用于本帧的各项等于还原的集合中用于本帧的各项；只推出 Foll 项的槽取单调值，DPB 缺失 Foll 参考时仍然反推。`RefRpsIdx = num_short_term_ref_pic_sets − (delta_idx_minus1 + 1)`，被反推的集合项数是 `ucNumDeltaPocsOfRefRpsIdx`，反推前要先把片头的 17 组标志按槽位与目标项对应起来。长期参考经 `lt_idx_sps` 引用时写 `lt[k]`：POC 低位取所配的长期参考，"用于本帧"按它是否在 `RefPicSetLtCurr`。配对按 `RefPicSetLtCurr` 的次序：用于本帧的长期参考按片头长期项的次序排在 `RefPicSetLtCurr` 里，片头用于本帧的显式长期项（`poc_lsb_lt`）是已知的锚点，带 `delta_poc_msb_present_flag` 时按 8.3.2 的完整 POC 定位、否则按 POC 低位定位，经 `lt_idx_sps` 引用的项按它与锚点之间的空隙确定用量；不用于本帧的项可以在 DPB 里缺失，不核对。显式长期项由硬件自己解析，不写表。
4. 其余项写 0。规范 7.4.8 规定一个短期集合最多 15 项，与表的 15 组相同；被预测集合的项数超过 15 时拒绝。反推无解、集合越界或用于本帧的长期参考配不上时返回原因码，出参给出片头的相关语法值（写了的 `st` 与 `lt` 下标、`RefRpsIdx` 与还原的集合），`Err` 给出字段名与取值。

## 许可

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- 只有 Apache-2.0 的文件只读：MPP 的 `hal_h265d_vdpu34x.c`、`hal_h265d_com.c`、`hal_h265d_com.h`、`hal_h265d_vdpu34x.h`、`vdpu34x_com.h` 与 `vdpu34x_com.c`。位的位置、宽度与段的范围是硬件事实，据此自己写定义与换算，不复制代码段、注释原文或连续的语句 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1-15]。
- `Apache-2.0 OR MIT` 的文件按 MIT 取用：`hal_h265d_ctx.h`、`common/h265d_syntax.h` 与 `codec/dec/h265/*` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_ctx.h:1-15][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/h265d_syntax.h:1-15]。与 VP9 时一致，这些文件只作只读参照。
- 主线 Linux 的 `rkvdec-vdpu381-hevc.c`、`rkvdec-hevc-common.c` 是 GPL-2.0，厂商内核是 `GPL-2.0+ OR MIT`：都只读，不复制。
- CABAC 初始化值从 HM 参考软件的 `ContextTables.h`（HM-19.0）导入（BSD-3-Clause），放在 `vcodec_hevc_cabac.c`，文件头保留原版权行与许可全文。硬件表按规范 9.3.2.2 由 initValue 生成，176 个位置的顺序按 MPP 的成品表反推；MPP 与主线的成品表分别是 Apache-2.0 与 GPL-2.0，只用于逐字节核对，不导入。
- 缺省缩放表由探针的主机侧按 MIT 取用 mesa 的 `vk_video.c`，文件头写明出处。库不需要缺省表：DXVA 的量化矩阵是主机推好的最终值。

## 接口总览

库是纯 C（C11），只包含 C 标准头、`<windows.h>`、`<dxva.h>` 与共享契约头 `rk3588gpu_wddm.h`；不分配内存、不写日志、没有全局可写状态，可重入。出错返回原因码，出参给字段名与取值。

| 组 | 作用 |
|---|---|
| 格式号 | `vcodec_wtab.h` 的 `VCODEC_WTAB_FMT_HEVC` = 0，与 reg009 的 `dec_mode`、厂商内核的 `RKVDEC_FMT_H265D` 同号；`vcodec_wtab_check` 收 0、1、2 |
| 缓冲布局 `vcodec_hevc_layout` | 输出表面的行距与对齐高度、私有表四段、colmv、行缓冲块与码流长度；宽收 64～8192、高收 64～4352，超出写原因拒绝 |
| 私有表 | 每帧一块，四段按 4 KiB 对齐：CABAC 表 27,456 字节（偏移 0，取整到 28,672）、SPS/PPS 格 64 × 112 字节（偏移 28,672，取整到 8,192）、参考集表 3,200 字节（偏移 36,864，取整到 4,096）、缩放表 1,360 字节（偏移 40,960，取整到 4,096），共 45,056 字节 |
| 表面表 | `VCODEC_HEVC_SURFACE[128]` 按 `Index7Bits` 记亮度与 colmv 的 GPU 地址、行距、对齐高度、位深与 `ColmvValid`；当前表面的行距、对齐高度与位深须等于输出布局，参考表面的三项与当前表面不同时按缺失参考处理 |
| 入口 `vcodec_hevc_build` | 每帧一次：核对码流并补零、写私有表三段、五段写表、标地址标志、超时分档、本地核对；出参给 `pps_id`、写了哪几项参考集、缺失参考的位图与片数 |

- 限制：没有跨帧状态。参考集表每帧按本帧的片头重建，调用方不必保存 SPS 的集合。
- 限制：私有表每个在途作业一份，`vcodec_hevc_priv_init` 在建立作业槽与设备重建后各调一次。
- 现状：上述八组都已实现并有主机单测。入口每帧写 163 条（没有缩放表）或 164 条（有缩放表），其中地址条目 50 或 51 条；条数、分段与原因码见 [reference.md](reference.md) 第 9 节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 硬件参考集，库按片头补写 SPS 级表 | 这款芯片的既有实现都走硬件参考集 | 软件参考集，每片一包 | [推断] |
| CABAC 表在运行时按 initValue 生成 | 本机可导入的来源只有 HM 的表，MPP 与主线的成品表许可不允许 | 导入成品表 | [推断] |
| 参考集表每帧重建，库不带跨帧状态 | 标准 DXVA 只给本帧的参考，库没有跨帧的 SPS 缓存 | 在库里缓存 SPS 的集合 | [推断] |
