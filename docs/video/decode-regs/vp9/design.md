# VP9 解码寄存器的设计

本文件写 VP9 为什么走硬件概率自适应、概率表与参照源码的许可、库的接口总览、跨帧状态的所有者与规则、写表入口的流程。寄存器逐项的位表、条数与原因码在 [reference.md](reference.md)。

## 概述

与 H.264 相同，VP9 解码单元的输入是一张寄存器写表。库把标准 DXVA 的 `DXVA_PicParams_VP9`、`DXVA_Slice_VPx_Short` 与一帧的码流换成五段写表，另为每帧写一份差分概率表。压缩头由 CPU 用布尔解码器解出；帧后的概率自适应（按本帧计数更新概率并写回帧上下文）由硬件完成，CPU 不读计数区。

四个帧上下文的有效位与帧号、上一帧信息、段图轮换、帧号计数与上一帧 colmv 都在调用方保存的 `VCODEC_VP9_STATE` 里；库只在成功时更新它，失败时不变。

## 为什么帧后概率自适应走硬件

VP9 每帧解完，按本帧的计数更新概率，得到后续帧用的概率表。这个更新放在 CPU 还是硬件是两条实现路；本库走硬件：

| 理由 | 说明 |
|---|---|
| 这块芯片的既有做法 | MPP 在 RK3588 上恒走硬件概率路径：CPU 每帧只把压缩头解出的差分写进差分表，硬件按计数自适应并把结果写回 reg172 指向的帧上下文 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460-467][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:968-1007] |
| CPU 自适应把解码串行化 | CPU 读计数自己算，每帧要等上一帧完成才能给下一帧出表；硬件路径下每帧的差分表在提交前写好，作业之间不必为概率等待 |
| 没有可对照的 CPU 实现 | MPP 在这款芯片上没有 CPU 自适应这条路可对照；主线 Linux 的实现是 RK3399 的老单元，计数与概率的布局不同 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:1] |
| 计数区本来就是硬件的 | 计数区由硬件写、CPU 不读：每帧一块，差分表在偏移 0，计数区在 8192 起 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:59-61] |

代价是缺省表与差分表必须按硬件的布局逐字节写对；布局与写表逐项的依据在 [reference.md](reference.md) 第 2、4、5 节里逐行给出。

## 许可

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- MPP 的 VP9 HAL 与寄存器头（`hal_vp9d_vdpu34x.c`、`hal_vp9d_com.c`、`hal_vp9d_com.h`、`hal_vp9d_ctx.h`、`vdpu34x_com.h`）只有 Apache-2.0：位的位置、宽度与段的范围是硬件事实，据此自己写定义与换算，不复制代码段、注释原文或连续的语句。
- MPP 的解析器与编解码文件（`vp9d_parser.c`、`vp9d_codec.c`）虽标 `Apache-2.0 OR MIT`，但结构名与注释是 FFmpeg 的写法，出处有疑：当作只读参照，不整段复制；布尔解码器与压缩头解析照 libvpx 的结构自写。
- 缺省概率表（系数四张、模式与运动矢量）与关键帧三张表已从 libvpx（BSD-3，标签 v1.17.0）导入到库的 `vcodec_vp9_probs.c`：文件头保留 libvpx 的版权与许可原文和完整的 BSD-3 许可正文，逐表的来源与核对见 [reference.md](reference.md) 第 3 节。MPP 的同名表（`vp9d_codec.c`；关键帧三张表只在只有 Apache-2.0 的 `hal_vp9d_com.c` 有）与 mesa 的 MIT 缺省表（`ac_vcn_vp9_default.h`，缺关键帧三张表）只在导入时用来逐字节核对，不复制进库。

## 接口总览

库是纯 C（C11），只包含 C 标准头、`<windows.h>`、`<dxva.h>` 与共享契约头 `rk3588gpu_wddm.h`；不分配内存、不写日志、没有全局可写状态，可重入。出错返回原因码，出参给字段名与取值。接口分五组：

| 组 | 作用 |
|---|---|
| 格式号 | `vcodec_wtab.h` 的 `VCODEC_WTAB_FMT_H264` = 1、`VCODEC_WTAB_FMT_VP9` = 2，与内核逐项相同；`vcodec_wtab_check` 收这两个号，其余按原因码 3 拒绝 |
| 缓冲布局 `vcodec_vp9_layout` | 输出表面的行距与对齐高度、上下文块、段图块、每帧块、行缓冲块与码流长度；尺寸收宽 64～8192、高 64～4352，超出写原因拒绝 |
| 缺省表 `vcodec_vp9_ctx_init` | 在上下文块的偏移 0 按硬件布局写缺省概率表，四个帧上下文清 0；解码器建立与设备重建后各调一次 |
| 跨帧状态 | `VCODEC_VP9_STATE` 由调用方每个解码器保存一份：四个上下文的有效位与帧号、上一帧信息、段图轮换标志、帧号计数、上一帧 colmv 地址；表面表 `VCODEC_VP9_SURFACE[128]` 按 `Index7Bits` 记亮度与 colmv 的 GPU 地址、行距、对齐高度、位深与最近一次解码的宽高 |
| 入口 `vcodec_vp9_build` | 每帧一次：核对码流并补零、解压缩头、写差分表、五段写表、地址标志、超时分档、本地核对；只在成功时更新跨帧状态 |

帧上下文按规范复位与选择：帧内帧与容错帧的上下文号取第 0 个；关键帧、容错帧或 `reset_frame_context` 为 3 时四个上下文全部置无效，intra_only 帧为 2 时只置当前一个无效，为 0、1 时不动。intra_only 帧恒从缺省概率表解码，读取本身不改写槽有效位；其余帧读缺省表时把该上下文置成由 `refresh_frame_context` 刷新。

## 状态

VP9 每帧要写的一部分寄存器取值来自上一帧：四个帧上下文的有效位与帧号、上一帧的显示与帧内标志、上一帧的段 feature 与两套环路滤波偏移、段图两块的轮换、一组帧号与上一帧的 colmv 地址。这些都在调用方保存的 `VCODEC_VP9_STATE` 里，库不分配内存、没有全局可写状态。

### 所有者与更新时机

`VCODEC_VP9_STATE` 由调用方每个解码器保存一份，解码器建立与设备重建时各调一次 `vcodec_vp9_state_init` 清成初值：四个上下文无效、帧号 0、段图轮换标志 1、参考 colmv 与最近输出 colmv 地址都为 0、两套环路滤波偏移取规范缺省值（参考 1、0、-1、-1，模式 0、0）。每帧两步：入口先调 `vcodec_vp9_state_frame` 按当前状态计算出本帧的全部跨帧取值（纯计算，不改状态），写表核对通过后由入口调 `vcodec_vp9_state_commit` 用本帧值更新状态；之前的任何一步失败都不经过这一步，状态不变。提交在库之外：提交失败时调用方把解码器当作"等关键帧"，下一个关键帧重写缺省表并把状态清成初值，状态是否已推进到本帧不影响这条路径的行为。

### 复位规则

复位与选择按规范"与过去独立"的语义（libvpx 的 `vp9_setup_past_independence`，MPP 的解析器同式），只在帧内帧与容错帧上发生；MPP 的 HAL 把它简化成"帧内帧与容错帧一律四个全无效"，本库按规范区分 `reset_frame_context` 的取值。intra_only 帧另有一条：不论第 0 个上下文是否有效，本帧恒从缺省概率表解码（reg162 指缺省表、读下标为 0），读取缺省表本身不破坏槽有效位（不改写四个上下文的有效位；`reset_frame_context` 的复位仍按规范作用在有效位上）：

| 帧 | 使用的上下文 | 复位 |
|---|---|---|
| 关键帧 | 第 0 个 | 四个全部无效 |
| 容错帧（任意类型） | 第 0 个 | 四个全部无效；并强制 `refresh_frame_context` 为 0、`frame_parallel_decoding_mode` 为 1 |
| intra_only 帧，`reset_frame_context` 为 0、1 | 恒读缺省表（不读第 0 个） | 不动：槽有效位保持原样 |
| intra_only 帧，`reset_frame_context` 为 2 | 恒读缺省表（不读第 0 个） | 只把帧头给出的 `frame_context_idx` 那一个置无效，其余槽有效位不变 |
| intra_only 帧，`reset_frame_context` 为 3 | 恒读缺省表（不读第 0 个） | 四个全部无效 |
| 帧间帧 | 帧头的 `frame_context_idx` | 不动（`reset_frame_context` 不起作用） |

读侧与写回：上下文有效时 reg162 指该上下文、reg028 的读下标为上下文号加 1、reg099 写该上下文的帧号；无效时 reg162 指缺省表、读下标为 0、reg099 写 0，并把有效位按刷新后的 `refresh_frame_context` 置上（容错帧强制 0，保持无效）。intra_only 帧例外：不论第 0 个槽是否有效都按读缺省表处理，且不改有效位。写回恒指向本帧上下文（reg172、写下标为上下文号加 1），写不写回由 reg103 的 `prob_save_en` 决定；上下文本帧被写回时，它的帧号记为本帧号，下次有效时经 reg099 交回。其余三个上下文的帧号保持各自最近一次写回时的值，不因本帧改变：例如上下文 0 在第 2 帧写回、第 3～5 帧用上下文 2，第 6 帧回到上下文 0 时 reg099 写 2。MPP 的 `prob_ref_poc` 同样只改本帧上下文的一项 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:582-597]。

### 段图轮换

两块段图按轮换标志切换（初值 1）：段使能且 `update_map`、尺寸变化、帧内帧、容错帧四个条件任一成立时，标志翻转、reg075 的 `segment_id_update` 置 1、reg100 写 0，并把段图帧号记为本帧号；条件都不成立时 `segment_id_update` 为 0、reg100 写记下的帧号。本帧的 reg168、reg169 按翻转前的标志选块（标志为 1 时 reg168 用第 0 块、reg169 用第 1 块，标志为 0 时相反），入口乘块大小加段图基址装配 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:524-532]。帧内帧、容错帧与宽高变化的帧是例外：reg168 不取上一块，而指上下文块里的全 0 段图区，原因见"与过去独立的帧上的上一帧段图与上一帧 colmv"一节；这些帧的轮换、reg169、reg100 与 reg075 的 `segment_id_update` 仍按上面的规则。

两块是对称的，规则只要求轮换帧的 reg169 在下一个轮换帧成为 reg168。MPP 的 `offset_segid_cur` 为 0、`offset_segid_last` 为第二块，`last_segid_flag` 为 1 时 reg168 取第二块 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:91-92]；本库标志为 1 时 reg168 取第 0 块。物理块次序与 MPP 相反，轮换关系相同，解码结果不受影响。

### 上一帧信息

本帧 reg075 的上一帧显示、上一帧与本帧尺寸相同、低 14 位的 mode_deltas（2 × 7 位）、reg094 的 ref_deltas（4 × 7 位）与 reg067～074 的段 feature 取状态里的上一帧值；帧内帧把 reg094 与 mode_deltas 两位写 0。reg075 的另外两位在帧内帧上按 MPP 的赋值次序改用本帧状态：`segmentation_enable_lstframe` 清 0、`last_intra_only` 置 1；reg103 的 `last_key_frame_flag` 更早取值，仍是上一帧是否帧内，不能用 reg075 的新值代替 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:469-484][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:762-778]。提交成功后用本帧值覆盖状态：显示、帧内（关键帧或 intra_only）、宽高、两套 delta、段 feature 掩码与数据、段绝对模式位。上一帧段使能照 MPP 的两步赋值更新：帧内帧先清 0，提交时只在它为 0 时取本帧的 `enabled`。因此帧内帧之后它等于该帧内帧的 `enabled`；之后一旦有一帧段使能就置 1，并保持到下一个帧内帧 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:770-775][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:822-823]。段关闭的帧不轮换段图，上一块段图在其后仍然有效；按本帧值覆盖时，"开段并更新段图 → 关段 → 开段且沿用或预测段图"的第三帧会读到上一帧段使能为 0。

colmv 在状态里分成两份：`PrevColmvAddr` 是 reg170 的参考地址，`LastColmvAddr` 是最近一次解码输出的地址，分别对应 MPP 的 `pre_mv_base_addr` 与 `mv_base_addr`。初始两者都为 0，首次出表时 reg170 回退到当前帧的 colmv，提交后两份都记下当前帧。之后，本帧是非帧内、非容错且上一帧显示时，reg170 取 `LastColmvAddr`；提交后把当前输出写进 `LastColmvAddr`。隐藏帧本身不显示，下一帧不会让 `PrevColmvAddr` 前进，但隐藏帧的输出仍记在 `LastColmvAddr` 中，直到后续一张显示帧把它变成参考。这样，关键帧后的隐藏帧及其下一张帧仍读关键帧的 colmv，不误读隐藏帧或当前输出面 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:649-669]。帧内帧与容错帧上 reg170 不取 `PrevColmvAddr`，而指本帧输出面自己的 colmv（见下一节）；两份地址在这些帧上仍按上面的规则推进。三个参考的帧号（reg095～097）取参考表面最近一次解码的帧号（状态里的表面帧号表，随每帧提交记在 `CurrPic` 的表面号上）；缺失参考写 0。

### 与过去独立的帧上的上一帧段图与上一帧 colmv

帧内帧（关键帧或 `intra_only`）与容错帧（`error_resilient_mode` 为 1）按规范做"与过去独立"：上一帧段号 `PrevSegmentIds` 全部取 0 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 64 页 第 7.2 节]，使用上一帧运动矢量的 `UsePrevFrameMvs` 取 0 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 66 页 第 7.2.6 节]。两个参考解码器同向：libvpx 在帧头把上一帧段图清 0 [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:424-436]，容错帧的 `use_prev_frame_mvs` 为 0 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2989-2992]；FFmpeg 在容错帧把预测的段号取 0 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9block.c:107-127]，`use_last_frame_mvs` 为 0 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:571]。

本帧宽高与上一次解码的帧不同时，两个参考解码器同样把上一帧段图当作全 0。FFmpeg 在宽高变化时丢掉段图参考 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:1692-1697]，此后预测的段号与 `update_map` 为 0 时沿用的段号都取 0 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9block.c:112-126]。libvpx 在宽高变化时调 `vp9_init_context_buffers` [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1485-1510]；这个函数在本机参考里查不到，它清 `last_frame_seg_map` 是 [推断]。规范第 7.2.6 节第 1 步在尺寸变化时只写清当前帧的 `SegmentId`，没有写清 `PrevSegmentIds` [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 66 页 第 7.2.6 节]。本库在这一处按两个参考解码器的做法，不按规范原文的字面。

硬件没有"本帧不读上一帧段图""本帧不用上一帧运动矢量"这样的寄存器。上一帧段图按 reg168 读，上一帧 colmv 按 reg170 读；reg075 的位 16～19 依次是上一帧的段使能、显示、帧内与"上一帧与本帧尺寸相同"。TRM 只写明位 17 用于推出 `use_prev_in_find_mv_refs`，没有写硬件是否按它自己从码流解析出的 `error_resilient_mode` 屏蔽这两项读取 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:7930-7975]。

本库的规则：

- reg168：帧内帧、容错帧与宽高与上一次解码的帧不同的帧，指上下文块里的全 0 段图区（[reference.md](reference.md) 第 1.3 节）；其余帧指轮换出的上一块。全 0 区由 `vcodec_vp9_ctx_init` 清 0，硬件的写地址（reg160、reg167、reg169、reg172）都不指向它；不论帧序如何，硬件在这些帧上读到的上一帧段号都是 0。段图轮换、reg169、reg100 与 reg075 的 `segment_id_update` 仍按"段图轮换"一节的规则：本帧写出的段图同样进轮换，下一张不属于这三类的帧仍读它。
- reg170：帧内帧与容错帧指本帧输出面自己的 colmv，与 Linux 主线相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:646-653]。`PrevColmvAddr`、`LastColmvAddr` 仍按上一节的规则推进。宽高变化而不容错的帧，reg170 取上一帧的 colmv；规范在这类帧上同样不使用上一帧运动矢量（第 7.2.6 节第 2 步 b），主线与 MPP 在这类帧上都不对 reg170 另作处理，本库按 reg075 位 19 由硬件推出不使用 [推断]。
- reg075 位 17、19：主线与 MPP 都照上一帧填、不看本帧是否容错，本库与两者相同，不改。

三种驱动在与过去独立的帧上给硬件的输入：

| 硬件输入 | 本库 | MPP 的 HAL | Linux 主线 rkvdec（RK3399 的同族 VP9 单元） | 规范与两个参考解码器 |
|---|---|---|---|---|
| reg168 指的段图 | 上下文块里的全 0 段图区（宽高变化的帧同样） | 仍然轮换，指上一帧写过的那一块，内容是上一帧的真实段号 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:534-543] | 不轮换，指另一块；码流的帧全是帧内帧或容错帧时，这一块从未被硬件写过 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:538-543][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:638-643] | 预测段号取 0 |
| reg075 位 16（上一帧段使能） | 与 MPP 相同 | 帧内帧清 0，之后一旦有一帧开段即为 1 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:769-775] | 非帧内帧取上一帧的段使能 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:594-596] | 不适用 |
| reg170 指的 colmv | 本帧输出面自己的 colmv | 不前进：保持最近一次非容错显示帧之后的参考；全部是容错帧的码流里一直是关键帧的 colmv [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:649-669] | 本帧输出面自己的 colmv [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:646-653] | 不使用上一帧运动矢量 |
| reg075 位 17、18、19 | 与 MPP 相同 | 照上一帧填，不看本帧是否容错 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:776-778] | 照上一帧填，不看本帧是否容错 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vp9.c:598-609] | 不适用 |

这样给出的输入在规范上恒成立：硬件若自行按容错位屏蔽这两项读取，输出不变；若不屏蔽，输出与规范一致 [推断]。硬件是否自行屏蔽仍未查明。全部帧都是容错帧、开段且预测段号的码流在开发板上是否因此逐帧通过，可以判定 testing.md 验证记录里该组码流第 8 帧起的出错是否来自段号预测，判法见 [testing.md](testing.md) 的"容错帧变分辨率码流的离线核对"一节。

### 参考与缩放

参考按表面号在 `ref_frame_map` 里找槽，取该槽的编码宽高；三个参考的帧号取表面帧号表。帧内帧（关键帧与 intra_only 帧）同样查槽：MPP 的 HAL 在帧内帧上同样写参考的行距、平面大小、宽高与地址，只不写缩放 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:672-747][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:782-790]。

尺寸界、缩放与参考位深只在帧间帧上核对。MPP 的解析器与 libvpx 都只在帧间分支里核对并算缩放 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:638-662][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2738-2753]。帧内帧不使用参考；标准 DXVA 的宿主在关键帧上可能沿用旧的 `frame_refs`，关键帧把分辨率降到原来的一半以下时，参考比本帧大 2 倍以上，不核对才不会把关键帧拒掉。

缺失参考（`Index7Bits` 为 127 或不在 `ref_frame_map` 里）不拒绝：内部的缺失位图记下它，写表层把亮度与 colmv 地址回退到当前帧，缩放写 `1 << 14`，参考帧号写 0，参考行距、平面大小与宽高寄存器写 0。帧内帧也记位图（地址回退要用），但出参 `MissingMask` 只报帧间帧的缺失，帧内帧恒为 0。

缩放寄存器 reg088～093 写 `(参考宽 << 14) / 本帧宽` 与 `(参考高 << 14) / 本帧高`，即规范的 `xScale`、`yScale`（`REF_SCALE_SHIFT` 为 14）；参考宽高 reg106～111 写参考槽的编码宽高，参考行距与亮度平面大小 reg079～087 取参考表面自己的行距与对齐高度，不取本帧的 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 85～86 页 第 8.5.2.3 节]。参考读到图像之外时，规范按参考自己的宽高夹到边缘样本 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 86～87 页 第 8.5.2.4 节]；硬件按 reg106～111 夹取 [推断]，依据是高不是 8 的倍数的 66×66 与 160×90 两段开发板实测逐帧通过。

#### 尺寸界：至少一个参考在界内

规范要求三个参考里至少一个同时满足四个条件：`2 × FrameWidth ≥ RefFrameWidth`、`2 × FrameHeight ≥ RefFrameHeight`、`FrameWidth ≤ 16 × RefFrameWidth`、`FrameHeight ≤ 16 × RefFrameHeight`；即使本帧的块全部帧内编码，这一条也成立 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 65～66 页 第 7.2.5 节]。块实际用到的参考同样须满足这四个条件 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 85～86 页 第 8.5.2.3 节]，因此越界参考在符合规范的码流里不会被任何块读到。

本库的规则：

- 一个参考"在界内"指四个条件同时成立，宽与高不分开算。
- 帧间帧上，找到槽的参考逐个判定。越界的参考记进越界位图，在界内的参考照式算缩放。
- 找到槽的参考至少一个、却没有一个在界内时，按 `REF_DIM` 拒绝整帧。字段写第一个越界参考（按 LAST、GOLDEN、ALTREF 的次序）不成立的那一维：宽的条件不成立写 `ref_frame_coded_width`，否则写 `ref_frame_coded_height`；取值是该参考的宽或高。
- 三个参考都缺失时不在此列，照缺失参考处理，不拒绝：宿主没给参考与码流的参考尺寸不合法是两类原因。
- 越界参考按缺失参考的同一回退写寄存器（宽高取本帧、缩放 `1 << 14`、帧号 0、地址回退到当前帧、行距、平面大小与宽高寄存器写 0），两者共用同一个回退函数。

这与 libvpx 与 FFmpeg 相同：两者都是一个也不在界内才拒绝整帧，越界参考只在块用到时报错 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1579-1590][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:870-889][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:738-740][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9recon.c:584-589]。与 MPP 不同：MPP 的解析器任一参考越界即拒绝整帧 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:651-656]。

越界参考的回退取值没有参考实现可照：libvpx 给它记无效缩放、FFmpeg 记 `REF_INVALID_SCALE`（`0xFFFF`），都在块级报错 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2755-2770][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9dec.h:43]；硬件不能在块级报错，算式值又可能超出 16 位的缩放寄存器（参考宽大于本帧 4 倍时 `xScale` 不小于 65536）。回退到当前帧让硬件的读取落在一块已分配的有效表面里，不越界访存；缺失参考的回退已是三处前端共用、上板验证过的路径。代价：不符合规范、确有块用到越界参考的码流，这些块按当前帧预测，输出错误，不报块级错误。库在出参 `RefDimMask` 里报出越界参考（位 0～2 = LAST、GOLDEN、ALTREF），与 `MissingMask` 互不包含；调用方逐位写日志，不静默（探针的行形见 `docs/video/testing/vdecprobe/` 的说明，D3D 与 Vulkan 前端在结束帧的完成行里写 `ref_dim_invalid=0x<掩码>`；完成行每个解码器只写首帧，首帧是关键帧、掩码恒为 0；掩码不为 0 时每个解码器另写一次原因行，写出掩码值、三个位对应的参考与回退方式）。

#### 参考的位深

规范要求参考帧与本帧的位深与次采样相同，否则不允许参考缩放 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 21～22 页 第 5.16 节]；参考槽保存的位深是该帧解码时的取值 [参考: ext-src/vp9-bitstream-spec/vp9-bitstream-specification-v0.7-20170222-draft.pdf:第 110 页 第 8.10 节]。libvpx 与 FFmpeg 在任一参考与本帧格式不同时拒绝整帧 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1547-1553][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1591-1600][参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:861-866]；MPP 的解析器在格式不同的一支什么也不做 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:644-646]。

本库的规则：

- 跨帧状态按表面号记各表面最近一次解码的位深（`SurfaceBitDepth[128]`，提交成功后随本帧输出面记 `8 + BitDepthMinus8Luma`，与表面帧号同一记法），不读调用方的表面表。
- 帧间帧上，对每个找到槽的参考（含越界参考，照 libvpx 对三个参考逐个核），状态里的位深非 0 且与本帧不同即按 `REF_FORMAT` 拒绝整帧，字段 `ref_bit_depth`，取值是参考的位深。
- 位深为 0 表示本状态里还没有解码过这一表面（例如设备重建或解码器新建后宿主沿用旧表面），无从判定，不核对。
- 次序照 libvpx：先判尺寸界，再判位深；两条都成立的帧只报 `REF_DIM`。
- 次采样不核对：库只收 4:2:0（`SUBSAMPLING`），参考的次采样不会不同。

不满足时 `vcodec_vp9_build` 返回 `STATE`（子码 `REF_DIM` 或 `REF_FORMAT`），状态不变，调用方按"等关键帧"处理，与 libvpx 的 "Referenced frame has invalid size"、"Referenced frame has incompatible color format" 同为整帧错误。

### 帧号

帧号在 1～`0xffff` 循环。MPP 的解析器同样把帧号限在这个范围，原因是概率与段图的帧号字段是 16 位 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:329-333]；HAL 把这个值写进 reg065 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:491]。寄存器结构里 reg065 是 32 位，只说明容器宽度。

## 写表流程

入口 `vcodec_vp9_build`（实现在 mesa 的 src/rockchip/vcodec/vcodec_vp9.c）每帧一次，把标准 DXVA 的输入换成第 2 节的五段写表与第 5 节的差分表，逐层的职责如下：

| 步骤 | 内容 | 所在 |
|---|---|---|
| 输入核对 | 片控制只收一项（位置与 chopping 都是 0，帧长取 `SliceBytesInBuffer`）；`State` 非空；帧长不超过码流缓冲容量（在读任何码流字节之前）；profile（只收 0、2）、位深、次采样、`extra_plane`、`CurrPic` 逐一核对；两个头大小；不支持的取值逐项拒绝并给出字段名与取值 | 入口本身 |
| 码流与 DXVA 一致 | 按 libvpx 的 `read_uncompressed_header` 读非压缩头到帧尺寸为止：末尾超帧索引、帧标记、profile 等于 DXVA、`show_existing_frame` 为 0；帧内帧的同步码、profile 2 的位深、色彩空间不是 RGB；帧尺寸（关键帧与 intra_only 帧的显式尺寸，帧间帧 `found_ref` 选中的参考槽尺寸或显式尺寸）等于 DXVA 的 `width`、`height`。理由见下文 | 入口本身 |
| 缓冲布局 | `vcodec_vp9_layout` 核对宽高、行距、对齐高度，算补零后的长度；容量装不下补零后的长度时拒绝 | 入口加布局层 |
| 压缩头 | `vcodec_vp9_hdr_parse` 解出各组的更新标志与差分值；差分基准取缺省表（差分表写映射前的原始值，硬件按当前帧上下文自己换算），CPU 不维护概率 | 压缩头层 |
| 跨帧决策 | `vcodec_vp9_state_frame` 按当前状态计算本帧的上下文选择、参考尺寸与缩放、段图轮换、上一帧信息、帧号与缺失位图；帧间帧的参考尺寸越界在此拒绝 | 跨帧状态层 |
| 五段写表 | 公共 23、参数 49、地址 70、POC 高位 5、统计 17，共 164 条，按偏移升序；地址标志恰是内核 VP9 集合的 44 个；内核自管的偏移与 `0x380` 不出现；`vcodec_wtab_finish` 按内核的规则核对整份表；逐项内容与依据见 [reference.md](reference.md) 第 2 节 | 入口加写表层 |
| 写缓冲 | 以上全部通过后才写：帧尾补零、计数区清 0、按帧型调 `vcodec_vp9_delta_intra` 或 `vcodec_vp9_delta_inter` 写差分表 | 入口加差分表层 |
| 提交状态 | 调 `vcodec_vp9_state_commit` 落状态、填出参（上下文号、读缺省表还是上下文、段图是否轮换、帧间帧的缺失参考位图）；提交在库之外，失败按"等关键帧"处理 | 入口本身 |

任何一步拒绝都不改状态，也不写码流补零区、计数区与差分表。

码流与 DXVA 的一致性核对的理由：硬件从帧的第 0 字节自己解析非压缩头（reg064 为 0），按码流里的 profile、位深与帧尺寸写输出、colmv 与段图；库的行距、对齐高度、colmv 与段图块只按 DXVA 的取值核对。MPP 的 HAL 与解析器同源，参数与码流天然一致 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1324-1342]；标准 DXVA 的参数由宿主给出，库没有解析器，一致性只能靠核对。宿主给出 DXVA profile 0 而码流是 profile 2，或 DXVA 的尺寸小于码流的尺寸时，硬件按 10 位或更大的尺寸写，越过按 DXVA 核对过的缓冲。读取的次序与位宽照 libvpx [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2638-2753][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2578-2622][参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1555-1573]。帧间帧 `found_ref` 选中第 i 个参考时，按码流的 `ref_frame_idx[i]`（参考池号）在整张 8 项 `ref_frame_map` 里找 `Index7Bits` 相等的那一项，取它的编码宽高核对；表里没有这一项时 DXVA 没有给出尺寸，不核对。

与 MPP 的 HAL 只有一项有意差异：超时阈值不用 MPP 的恒值 `0x3ffff`，按与 H.264 相同的像素数四档取值（[reference.md](reference.md) 第 6.4 节）。reg132 同样写 0；无效参考只回退地址与 colmv，reg079～087 和 reg106～111 保持 0。
