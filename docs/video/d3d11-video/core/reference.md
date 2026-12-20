# 视频前端公共层的接口参考

上级：[视频前端公共层](README.md)。设计见 [design.md](design.md)。

本文件逐项写三组入口：kmod 视频一层的 C 入口、解码器公共层的接点表 `VideoCoreOps` 的成员、
C 外壳 `vcore_c.h` 的入口与它转调的 C++ 函数。每组每项一句用途。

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
