# 旧格式与 JPEG 解码的参考

本文件写旧格式与 JPEG 的格式名、原因短词、日志行的原文，以及对外的函数与结构。设计与流程见 [design.md](design.md)。

## 格式名

格式号是 `d3d12_video_dec_rules.h` 的 `enum d3d12_video_dec_codec`；名字取 `d3d12_video_dec_codec_name` 的返回值，与 `VideoCaps.h` 的 profile 表同字。

| 格式号 | 格式名 | 单元 | 输出格式 |
|---|---|---|---|
| 6 | `MPEG-2` | VDPU121 | NV12 |
| 7 | `MPEG-1` | VDPU121 | NV12 |
| 8 | `MPEG-2 and 1` | VDPU121 | NV12 |
| 9 | `MPEG-4 Part 2 Simple` | VDPU121 | NV12 |
| 10 | `MPEG-4 Part 2 Advanced Simple` | VDPU121 | NV12 |
| 11 | `VP8` | VDPU121 | NV12 |
| 12 | `MJPEG 4:2:0` | rkjpegd | NV12 |
| 13 | `MJPEG 4:2:2` | rkjpegd | NV12、YUY2 |
| 14 | `MJPEG 4:4:4` | rkjpegd | NV12 |
| 15 | `JPEG 4:2:0` | rkjpegd | NV12 |
| 16 | `JPEG 4:2:2` | rkjpegd | NV12、YUY2 |
| 17 | `JPEG 4:4:4` | rkjpegd | NV12 |

表外的格式号在日志里写 `unknown`。

## 原因短词

录制拒绝的原因短词进 `pfnDecodeFrame: reject` 行，判定次序固定、第一处不合即停。本模块新增的短词：

| 短词 | 含义 | 取值 |
|---|---|---|
| `arg-type` | 帧参数种类不合：种类大于 3，或非 JPEG 格式交种类 3 | 种类 |
| `huff-size` | 霍夫曼表的字节数与 `DXVA_HuffmanTable_MJPEG` 的大小不合 | 字节数 |
| `huff-count` | 霍夫曼表多于一份 | 份数 |
| `slice-size` | 片控制的字节数与片控制结构不合；JPEG 交片控制也按这一支处理（该格式没有片控制结构） | 字节数 |

`pic-size`、`qm-size`、`pic-count`、`slice-count`、`codec` 与其余格式相同，见[视频解码的参考](../decoder/reference.md)。

执行前的角色核对写两行之一，对象是队列，不是解码器堆：

| 字段 | 含义 | 取值 |
|---|---|---|
| `role` | 队列的上下文组里缺本帧所需的一个角色 | 角色名（`SHADOW_LEG` 或 `SHADOW_JPG`） |
| `codec` | 格式号在角色表之外，没有角色可核 | 格式号 |

拷贝、整块拷贝、色度填充与计数的原因短词写在对应的失败行里：

| 短词 | 出现处 | 含义 |
|---|---|---|
| `worker` | 拷贝、整块拷贝、填充 | 不在工作线程的任务里，取不到 W 专用队列的命令缓冲 |
| `source` | 拷贝 | 源块、`gpu_va` 或缓冲为空 |
| `source-size` | 拷贝 | 源装不下色度末行末字的字节号，或超过块的 `size` |
| `output` | 拷贝、填充 | 输出资源或它的描述为空 |
| `layout` | 拷贝、填充 | 输出资源没有视频布局 |
| `subresource` | 拷贝、填充 | 输出子资源拆不出层与平面 |
| `size` | 拷贝、填充、整块拷贝 | 宽高或行距为 0；填充的整段超过一维派发上限；整块拷贝的字节数为 0 或超过任一块 |
| `dest-pitch` | 拷贝 | 目的行距小于本趟 `row_words × 4` 或超过 32 位 |
| `block` | 整块拷贝 | 两块记录、两块缓冲为空 |
| `backend` | 拷贝、整块拷贝、填充 | 后端缺派发或缓冲复制的入口 |
| `cmdbuf` | 拷贝、整块拷贝、填充 | 取 W 专用队列的命令缓冲失败 |
| `copy` | 整块拷贝 | `cmd_copy_buffer` 返回失败 |
| `dispatch-luma`、`dispatch-chroma` | 拷贝 | 亮度或色度那一趟派发失败 |
| `dispatch` | 填充 | `CLEAR` 派发失败 |
| `submit` | 拷贝、整块拷贝、填充 | 提交或等完成失败 |
| `lost` | 拷贝、整块拷贝、填充 | 提交或等完成时设备丢失 |
| `ref-heap`（日志字段写 `refHeap`） | 参考改记 | 仅 VP9 支持跨堆导入；旧格式与 JPEG 的跨堆参考一律按这一支拒绝 |
| `v121Counts` | 计数口 | VDPU121 的计数读不到；取值 `device`、`no-backend` 或 `read` |

## 日志行

录制的详细行：

```
pfnDecodeFrame: video command list %p: decoder %p heap %p frame %u recorded: codec=%s bytes=%llu refs=%u pic=%u qm=%u huff=%u slices=%u ref_bytes=%llu
```

`huff` 是霍夫曼表的字节数，JPEG 未交时为 0；`slices` 是片控制的总字节数（`slice_count × slice_size`），JPEG 为 0。

录制拒绝：

```
pfnDecodeFrame: reject field=%s value=%llu codec=%s frame=%u, the frame is not recorded
```

每帧的成功行沿用[视频解码的参考](../decoder/reference.md)的 `video: DecodeFrame exec codec=…`，`codec` 取上表的格式名。

执行前的角色核对：

```
video: DecodeFrame FAIL object=queue queue=%p field=role value=%s codec=%s frame=%u (the decode queue has no context on that unit, so the frame is not decoded)
video: DecodeFrame FAIL object=queue queue=%p field=codec value=%u codec=%s frame=%u (the record has no queue role for this codec; the frame is not decoded)
```

跨堆参考的拒绝（`%s` 为 `DecodeFrame`）：

```
video: DecodeFrame FAIL object=video decoder heap heap=%p field=refHeap value=%p index=%u codec=%s frame=%u (a reference frame from another decoder heap is only supported for VP9; the frame is not submitted)
```

原生缓冲的拷贝，首次成功一行：

```
video: DecodeFrame native copy luma=%ux%u chroma=%ux%u words (object=video decoder heap heap=%p codec=%s frame=%u slot=%u layer=%u src=0x%llx dst=0x%llx)
```

拷贝失败，每种原因的首次一行：

```
video: DecodeFrame FAIL object=video decoder heap heap=%p field=native-copy value=%s result=0x%08lx codec=%s frame=%u slot=%u subresource=%u src=%p size=%u pitch=%u %ux%u (the native buffer of this frame is not copied into the application surface; the output keeps its previous content, the native buffer and the references stay valid)
```

`value` 取上表的短词；`src`、`size`、`pitch` 与宽高是 `VideoCoreNativeSrc` 的值。

整块拷贝，首次成功一行：

```
video: DecodeFrame block copy bytes=%llu (object=video decoder heap heap=%p codec=%s frame=%u slot=%u dst=%p src=%p)
```

整块拷贝失败，每种原因的首次一行：

```
video: DecodeFrame FAIL object=video decoder heap heap=%p field=block-copy value=%s result=0x%08lx codec=%s frame=%u slot=%u dst=%p src=%p bytes=%llu (the whole-block copy of an uncoded picture did not run; the frame is not decoded)
```

色度填充，首次成功一行：

```
video: DecodeFrame chroma fill words=%u dst=0x%llx (object=video decoder heap heap=%p codec=%s frame=%u slot=%u layer=%u fmt=%u)
```

色度填充失败，每种原因的首次一行：

```
video: DecodeFrame FAIL object=video decoder heap heap=%p field=chroma-fill value=%s result=0x%08lx codec=%s frame=%u slot=%u subresource=%u fmt=%u %ux%u (the chroma plane of the 4:0:0 image is not filled; the frame is not submitted and the output keeps its previous content)
```

计数口读不到，每个堆一行：

```
video: DecodeFrame FAIL object=video decoder heap heap=%p field=v121Counts value=%s codec=%s (the VDPU121 job counts are not available; a job that the kernel completed without executing inside a unit reset window is not detected and is not resubmitted)
```

## 对外的函数与结构

| 名字 | 位置 | 内容 |
|---|---|---|
| `d3d12_video_dec_roles_of(codec, &home, &job)` | `d3d12_video_dec_rules.h` | 格式到 `node_home` 与 `node_job` 的角色值；表外格式返回 0，两个出参不写 |
| `d3d12_video_dec_struct_sizes(codec, &pic, &qm, &slice, &huff)` | 同上 | 四份帧参数结构的大小；没有该类的格式返回 0 |
| `d3d12_video_dec_coded_mb_count(codec, pic)` | 同上 | 本帧码流的编码尺寸换成的 16×16 块数 |
| `d3d12_video_dec_status_of(outcome, stage)` | 同上 | 结局码到解码状态；`FAILED` 且阶段为 `native-copy` 报 `CONTINUE` |
| `d3d12_video_dec_core_queue_has_role(queue, role)` | `d3d12_video_dec_core.cpp` | 队列的上下文组里有没有这个角色；执行前的核对用它 |
| `d3d12_video_dec_core_frame(heap, cmd, slot, out, &stage)` | 同上 | 一帧的公共层调用；装 `sink` 的 `target`、`convert`、`native_copy`、`block_copy` 与 `chroma_fill` |
| `struct d3d12_video_v121_counts` | `d3d12_video_backend.h` | 七项计数：`ok`、`start`、`fail`、`timeout`、`fault`、`reject`、`last` |
| `d3d12_panvk_video_v121_counts(dev, out)` | 同上 | 读 `0xE08` 的旧格式段；设备没有 kmod 设备、读通道失败或版本不到 5 时返回失败并清零 |
| `struct d3d12_internal_video_copy_rows_push` | `d3d12_internal_shader.h` | 拷贝着色器的推常量，偏移 0、8、16、20、24、28，总长 32 字节 |
| `D3D12_INTERNAL_SHADER_VIDEO_COPY_ROWS` | 同上 | 内部着色器表里 `video_copy_rows` 的序号 |
| `d3d12_format_support_video_bits(format, classes)` | `d3d12_format_support.c` | 一个格式的四个视频位；`DECODER_OUTPUT` 的 YUY2 一位取 `classes->decode_yuy2_reported` |
| `struct d3d12_video_classes` 的 `decode_yuy2_reported` | `d3d12_video_rules.h` | 本设备报出的解码 profile 里有没有收 YUY2 的行（JPEG 4:2:2 两行） |
