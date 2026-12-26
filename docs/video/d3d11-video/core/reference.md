# 视频前端公共层的接口参考

上级：[视频前端公共层](README.md)。设计见 [design.md](design.md)。

本文件逐项写四组入口：kmod 视频一层的 C 入口、解码器公共层的接点表 `VideoCoreOps` 的成员、
C 外壳 `vcore_c.h` 的入口与它转调的 C++ 函数、编码公共层 `vcore_encode.h` 的结构与入口。每组
每项一句用途。

## kmod 的视频一层

入口声明在 `src/panfrost/lib/kmod/pan_wddm_kmod_video_core.h`，实现在同名 `.c`。D3D11 与
D3D9 一侧经 `VideoCore.h` 的同名函数调用它们，那一层是薄包装：签名不变，把写一行、限频与
设备丢失接成回调。

| 入口 | 用途 |
|---|---|
| `pan_wddm_kmod_video_core_ctx_create` | 在指定节点上建该单元的视频上下文、命令缓冲与监视栅栏，失败按已建的部分逆序回退并写一行原因。`VideoCore.h` 一侧是 `VideoNodeCtxCreate`。 |
| `pan_wddm_kmod_video_core_ctx_destroy` | 拆一份上下文：栅栏、命令缓冲、上下文，各步尽力而为，拆完清句柄。`VideoNodeCtxDestroy`。 |
| `pan_wddm_kmod_video_core_map32` | 给一块分配映射 32 位视频地址；映射失败或地址为 0 都返回失败，不写日志。`VideoCoreMap32`。 |
| `pan_wddm_kmod_video_core_submit` | 一帧写表的提交：栅栏饱和判设备丢失、本帧栅栏值接在已提交作业的最高值之后、提交失败的 NT 码分类。`VideoCoreSubmitFrameTable`；作业槽的记账在 C++ 一侧。 |
| `pan_wddm_kmod_video_core_chain_fence` | 两个视频节点之间的栅栏接力：先 GPU 等前一个节点的栅栏，再在同一上下文上信号后一个节点的栅栏。`VideoCoreChainFence`。 |
| `pan_wddm_kmod_video_core_cpu_wait` | CPU 等栅栏到某值，不设上限；拒绝与等待失败两类行按调用点限频。`VideoCoreCpuWait`。 |
| `pan_wddm_kmod_video_core_fence_base` | 纯判定：下一次提交的栅栏值从已完成值与已提交最高值中较大的一个往上加一；单测直接传入取值。 |
| `pan_wddm_kmod_video_core_log_once` | 纯判定：同一原因每个对象仅写第一次，位由调用方给。 |

配合的结构与取值：

| 名称 | 内容 |
|---|---|
| `struct pan_wddm_kmod_video_core_log` | 三项回调：`line` 写一行（已格式化、带结尾换行）、`slot` 限频、`lost` 设备丢失上报；`ctx` 给前两项，`lost_ctx` 给第三项。`lost` 为 NULL 表示调用方没有上报口。 |
| `struct pan_wddm_kmod_video_core_ctx` | 一个节点在一台设备上的上下文：kmod 设备、上下文句柄、命令缓冲、监视栅栏与已提交作业的最高栅栏值。 |
| `enum pan_wddm_kmod_video_core_outcome` | 提交结果：`PAN_WDDM_VIDEO_CORE_OK`、`_FAILED`、`_DEVICE_LOST`。 |

## 接点表 VideoCoreOps

声明在 `vcore_decode.h`，调用方建解码器时填一份，`ctx` 是调用方自己的上下文，本层原样回传。
D3D11 与 D3D9 一侧的实现仅有一份（`VideoCoreDecodeOps.cpp`）。

| 成员 | 用途 |
|---|---|
| `block_alloc` | 建一块指定字节数的分配，并在指定节点上映射 32 位地址；失败不留分配。 |
| `block_release` | 放一块：先解映射再放分配；`keep_va` 为 1 时保留 32 位地址。 |
| `map` | 把一块的指定范围映射给 CPU；`kind` 区分缓冲映射与纹理映射，`usage` 是读写与不等待的位。 |
| `unmap` | 解一次 CPU 映射，`kind` 与映射时相同。 |
| `fence_read` | 读某个节点上下文上视频栅栏的当前值；饱和值表示设备丢失。 |
| `node_bindings` | 把提交绑定里与 kmod 有关的几项（设备、上下文、命令缓冲、栅栏、已提交最高值）填给本层。 |
| `cpu_wait` | CPU 等某个节点上下文的栅栏到某值，不设上限。 |
| `bindings_wait` | 同上，等的是提交绑定里那份栅栏；提交之后的收尾与 VP9 的恢复用它。 |
| `sync_before` | 3D → 视频的等待，返回 `VideoSubmitOutcome` 的值。 |
| `sync_after` | 视频 → 3D 的等待：提交之后在 3D 上下文上排 GPU 等本帧的栅栏。 |
| `submit` | 写表提交，结果按 `VideoSubmitOutcome` 返回。 |
| `chain_fence` | 两个视频节点之间的接力；两份上下文都要给，给错一份会在错误的上下文上等。 |
| `log` | 写一行日志，`line` 是已格式化并带结尾换行的文字。 |
| `log_slot` | 限频：入参是调用点的计数器，返回这一次写不写。 |

## C 外壳

入口声明在 `vcore_c.h`，实现在 `vcore_c.cpp`，编进 `rkvcore`。每个函数仅转调下表的 C++ 入口
并转写字段，不加判定；出参的 C 结构见 `vcore_c.h` 的注释。

### 能力

| 入口 | 转调 | 用途 |
|---|---|---|
| `vcore_c_e08_request` | `VideoCoreVideoStateRequest` | 填一次 `0xE08` 的 `VIDEO_STATE` 请求（信封头加版本 2 的出参）。 |
| `vcore_c_e08_reply` | `VideoCoreVideoStateReply` | 通道返回之后从同一块缓冲取读数与五项原值。 |
| `vcore_c_node_map_add` | `VideoNodeMapAdd` | 按名字与引擎类型加一个节点，返回判定结果。 |
| `vcore_c_codec_node_ordinal` | `CodecNodeOrdinal` | 一个编码格式所在单元的节点序；没有该单元的节点返回 0。 |
| `vcore_c_switch_name` | `SwitchName` | 专利开关的值名，`idx` 区分 H.264 与 HEVC。 |
| `vcore_c_switch_on` | `SwitchOn` | 开关"存在且为 1 才开"的判定。 |
| `vcore_c_build_profile_plan` | `BuildProfilePlan` | 按两开关读数、`0xE08` 读数与节点映射计算要报的 profile 与每行原因短词。 |
| `vcore_c_codec_limits` | `LimitsForCodec` | 一个编码格式的解码尺寸界、偶数要求与像素率界。 |
| `vcore_c_decoder_size_supported` | `DecoderSizeSupportedFor` | 按编码格式核解码尺寸是否在界内。 |
| `vcore_c_decoder_caps` | `DecoderCapsForProfile` | 解码能力查询的答复：尺寸超界归不支持，像素率超界归非实时。 |
| `vcore_c_caps_lists` | `VideoCoreCapsLists` | 按计划拼两个列表：报出的行与没报的行（后者带原因）。 |
| `vcore_c_caps_summary_line` | `VideoCoreCapsSummaryLine` | 汇总行的正文，不含调用方的前缀与换行。 |

### 视频处理

| 入口 | 转调 | 用途 |
|---|---|---|
| `vcore_c_vp_find_format` | `FindFormat` | 查一种格式在表里的条目；不在表里返回 0。 |
| `vcore_c_vp_format_support_bits` | `FormatSupportBits` | 一种格式的支持位；未知格式返回 0。 |
| `vcore_c_vp_get_caps` | `GetCaps` | 本驱动报的视频处理能力。 |
| `vcore_c_vp_get_filter_range` | `GetFilterRange` | 一个滤镜的取值范围、缺省值与倍率，另带是否支持。 |
| `vcore_c_vp_map_dxgi_color_space` | `MapDxgiColorSpace` | 把 2.0 的 DXGI 色彩空间对照到处理一侧的读数。 |
| `vcore_c_vp_check_conversion` | `CheckConversion` | 两种格式之间能否转换：方向、两侧颜色空间与格式类型都要相符。 |

### 解码器

| 入口 | 转调 | 用途 |
|---|---|---|
| `vcore_c_dec_size` | `sizeof(struct VideoCoreDecoder)` | 解码器对象的字节数，C 一侧据此分配。 |
| `vcore_c_dec_build` | `VideoCoreDecBuild` | 按编码格式建块与跨帧状态。 |
| `vcore_c_dec_destroy` | `VideoCoreDecDestroy` | 拆一份解码器：先等最后一个作业，再放块与状态。 |
| `vcore_c_dec_pick_slot` | `VideoCoreDecPickSlot` | 开始帧选作业槽，写出本帧的槽与等过的栅栏值。 |
| `vcore_c_dec_end_frame` | `VideoCoreDecEndFrame` | 结束帧，写出结果、哪一步与相关的栅栏值。 |

### 格式布局

格式布局不包一层：`VideoFormat.h` 仅用标准头与 `static inline`，按 C 编得过，使用者直接包含
它计算布局。`vcore_c.h` 因此包含这个头，`vcore_c_test.c` 以 C 文件编译它。

## 编码的码率状态与 POC 类型 2（`vcore_encode.h`）

入口声明在 `vcore_encode.h`，实现在 `vcore_encode.c`，编进 `rkvcore`；D3D12 编码
（`d3d12_video_enc.c`、`d3d12_video_enc_exec.c`）与 PanVK 编码（`panvk_video_enc_rc.c`、
`panvk_video_enc_exec.c`、`panvk_video_enc_h264.c`）调用。纯 C，C 与 C++ 都能包含。设计理由与
两端的用法见 [design.md](design.md) 的"编码的码率状态与 POC 类型 2 改写（vcore_encode）"。

结构：

| 名称 | 内容 |
|---|---|
| `struct vcore_enc_rc` | 一路编码的码率模型：`VENC_RC_STATE model`（第一个成员，偏移 0）与 `bool configured`（模型已按某份配置写过初值）。D3D12 每个编码器一份，PanVK 每个会话一份。 |
| `struct vcore_enc_rc_frame` | 一帧的进度：`VENC_RC_FRAME decision`（交给 `*_ENCODE_EXT` 的 `Rc`、重编与帧结束）、`bool started`（帧开始过，还没有帧结束或丢帧）、`bool reencoded`（本帧已重编一次）。D3D12 在工作线程栈上，PanVK 在会话里。 |

状态枚举 `enum vcore_enc_rc_status`：

| 取值 | 含义 |
|---|---|
| `VCORE_ENC_RC_OK` | 通过；重编判定时表示不重编。 |
| `VCORE_ENC_RC_REENCODE` | 重编判定：要重编，`decision` 的 `Qp`、`Ratio`、`CurScaleQp` 已更新。 |
| `VCORE_ENC_RC_LIMIT` | 重编判定：本帧已重编过一次，第二遍为准，`decision` 不动。 |
| `VCORE_ENC_RC_NOT_CONFIGURED` | 帧开始：模型没有写过初值。 |
| `VCORE_ENC_RC_NOT_STARTED` | 重编判定与帧结束：本帧没有开始，或已结束、已丢。 |
| `VCORE_ENC_RC_REJECTED` | 编码库拒绝，原因在 `*err`。 |
| `VCORE_ENC_RC_INPUT` | 指针入参为空。 |

入口。下表的 `err` 都可为 NULL；非 NULL 时入口先置成 `{VENC_RC_OK, NULL, 0}`。指针入参（`err`
之外）为空时回 `INPUT`，`err` 写 `{VENC_RC_REJ_INPUT, 字段名, 0}`，不动任何状态。

| 入口 | 入参与出参 | 什么时候回什么 |
|---|---|---|
| `vcore_enc_rc_reset` | `rc` | 整份清零，`configured` 为假；`rc` 为空时不做事。 |
| `vcore_enc_rc_configured` | `rc` | 模型写过初值回真；`rc` 为空回假。 |
| `vcore_enc_rc_configure` | `rc`、`cfg`、`err` | 已配过时 `venc_rc_reinit`（保留 `NextIRatio`），否则 `venc_rc_init`；通过置 `configured`、回 `OK`；库拒绝回 `REJECTED`，`*rc` 整份不动，`err` 是库的出参。 |
| `vcore_enc_rc_progress` | `rc`；出参 `frames`、`last_qp`（都可为 NULL） | 没配过（或 `rc` 为空）回假、不写出参；否则写模型的 `FrameCount` 与 `LastQp`，回真。 |
| `vcore_enc_rc_frame_reset` | `f` | 只清 `started`、`reencoded`，不动 `decision`；`f` 为空时不做事。 |
| `vcore_enc_rc_frame_start` | `rc`、`f`、`rc_frame_type`（`VENC_RC_FRAME_I` 或 `_P`）、`err` | 先清 `f` 的两个标志；没配过回 `NOT_CONFIGURED`，`err` 写 `{VENC_RC_REJ_INPUT, "configured", 0}`；`venc_rc_frame_start` 拒绝回 `REJECTED`（`decision` 被库清零）；通过置 `started`、回 `OK`，`decision` 是本帧的决定。 |
| `vcore_enc_rc_reencode` | `rc`、`f`、`result`（第一遍的结果）、`err` | 依次：本帧没开始回 `NOT_STARTED`，`err` 写 `{VENC_RC_REJ_INPUT, "started", 0}`；已重编过回 `LIMIT`，`err` 不写；`venc_rc_reencode` 拒绝回 `REJECTED`，`decision` 不动；不需要重编回 `OK`；要重编时置 `reencoded`、回 `REENCODE`。 |
| `vcore_enc_rc_frame_end` | `rc`、`f`、`result`（最终一遍的结果）、`extra_bits`、`err` | 本帧没开始回 `NOT_STARTED`，`err` 写 `{VENC_RC_REJ_INPUT, "started", 0}`；否则把 `extra_bits` 加进 `FrameBits` 调 `venc_rc_frame_end`，无论通过与否都清 `started`；通过回 `OK`，库拒绝回 `REJECTED`、模型不动。 |
| `vcore_enc_rc_skip` | `f` | 本帧已开始时清 `started`、回真；否则（或 `f` 为空）回假。 |
| `vcore_enc_h264_poc2_bound` | `src_len`、`dst_cap` | 改写结果的长度上界 `min(dst_cap, src_len + src_len / 2 + 16)`，按 64 位算。 |
| `vcore_enc_h264_poc2_host_bytes` | `src_len`、`dst_cap` | 主机工作区的字节数：`src_len` 加上界；超过 `size_t` 时（32 位进程）取 `SIZE_MAX`。 |
| `vcore_enc_h264_poc2` | `ps`、`src`、`src_len`、`dst`、`dst_cap`、出参 `dst_len`、`want`（可为 NULL）、`host`、`host_bytes`、`err`（`VENC_H264_POC2_ERROR`，可为 NULL） | `host` 非空且 `host_bytes` 不小于 `src_len`：片拷进 `host` 前段、在后段改写，通过后整段拷到 `dst`（可与 `src` 相同）；`host` 非空但小于片长：回 `VENC_H264_POC2_REJ_BUFFER`，`err` 的 `Field` 为 `"host"`、`Value` 为 `host_bytes`；`host` 为空：直接 `venc_h264_slice_poc2`。返回值与 `err` 的其余语义同 `venc_h264_slice_poc2`；不通过时 `dst` 不写（`host` 为空时以库为准），`*dst_len` 为 0。 |
