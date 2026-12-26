# 视频辅助命令的参考

本文件写五个入口的接口、执行器行、给其他模块的函数、日志行的原文、拒绝的原因、视频解码统计各字段的取值与内核调用。机制见 [design.md](design.md)。

## 入口

解码与编码两张视频命令列表表由视频区（`d3d12_video_area.c`）装上本模块的五个入口。入口都带 `APIENTRY`，装表处没有强制转换。

| 表项 | 函数 | 内容 |
|---|---|---|
| `pfnWriteBufferImmediate` | `d3d12_video_aux_write_buffer_immediate` | 一项写 4 字节；三种模式，`MARKER_OUT` 先录全局屏障 |
| `pfnBeginQuery` | `d3d12_video_aux_begin_query` | 写一行原因后忽略；时间戳没有开始阶段 |
| `pfnEndQuery` | `d3d12_video_aux_end_query` | 时间戳录进伴随段（写查询池、复制进内联缓冲、屏障，与 3D 列表同一个函数）；视频解码统计进延后段 |
| `pfnResolveQueryData` | `d3d12_video_aux_resolve_query_data` | 时间戳复制内联缓冲并录屏障（与 3D 列表同一个函数），统计复制内部缓冲；都录进伴随段 |
| `pfnSetPredication` | `d3d12_video_aux_set_predication` | 资源为空清除；非空把 8 字节值快照进命令池临时缓冲的一格 |

处理列表表的五项装 3D 列表的同名实现：`d3d12_cmd_list_set_predication`、`d3d12_cmd_list_begin_query`、`d3d12_cmd_list_end_query`、`d3d12_cmd_list_resolve_query_data`、`d3d12_cmd_list_write_buffer_immediate`。

执行器表里五行有实现：

| 记录种类 | 行名 | 实现 |
|---|---|---|
| `D3D12_VIDEO_CMD_WRITE_BUFFER_IMMEDIATE` | `WRITE_BUFFER_IMMEDIATE` | `d3d12_video_aux_exec_write_buffer_immediate` |
| `D3D12_VIDEO_CMD_END_QUERY` | `END_QUERY` | `d3d12_video_aux_exec_end_query` |
| `D3D12_VIDEO_CMD_RESOLVE_QUERY_DATA` | `RESOLVE_QUERY_DATA` | `d3d12_video_aux_exec_resolve_query_data` |
| `D3D12_VIDEO_CMD_SET_PREDICATION` | `SET_PREDICATION` | `d3d12_video_aux_exec_set_predication` |
| `D3D12_VIDEO_CMD_RESOLVE_ENCODER_METADATA` | `RESOLVE_ENCODER_METADATA` | 经视频子表的 `enc_resolve_metadata` 调 `d3d12_video_enc_exec_resolve_metadata`（编码执行一侧）；子表或这一项为空时按未实现处理 |

## 给其他模块的函数

| 函数 | 调用方 | 内容 |
|---|---|---|
| `d3d12_video_aux_copy_words(bytes)` | 单测 | 字节数按 4 向上取整后换算成 32 位字数；0 字节回 0 |
| `d3d12_video_aux_copy_words_dispatch(dev, cmdbuf, src, dst, bytes, what)` | 解码与编码执行、谓词判定 | 在给出的命令缓冲上派发 `video_copy_words`，组数取字数；0 字节不派发 |
| `d3d12_video_aux_predicate_skip(w, dev, snap, what)` | 解码帧、编码帧、元数据解析的执行 | 有谓词时把快照拷进暂存格、CPU 读回、按操作判；回 1 表示跳过 |

列表上的谓词状态在 `d3d12_video_list.h`：`d3d12_video_list_set_predicate` 记下动作与快照格地址，`d3d12_video_list_clear_predicate` 清掉，`d3d12_video_list_predicate` 读取。录工作命令时由解码、编码与处理三个模块取这一份快照。

## 查询堆与查询规则

| 函数 | 内容 |
|---|---|
| `d3d12_query_heap_video_decode_stats_buffer(heap)` | 视频解码统计堆的内部缓冲；别的堆回空 |
| `d3d12_query_heap_video_decode_stats_address(heap)` | 这块缓冲的 GPU 地址 |
| `d3d12_query_heap_video_decode_stats_cpu(heap)` | 常驻 CPU 映射；工作线程写这一项 |
| `d3d12_query_result_size(type)` | 视频解码统计一项 32 字节；表外与流输出统计回 0 |
| `d3d12_query_type_matches_heap(heap_type, query_type)` | 视频解码统计堆只收视频解码统计查询 |

## 日志的关键行

详细开关下，录制与执行各写一行。命令已经录在伴随段里，详细行不再提命令。

### 立即写入

```
pfnWriteBufferImmediate: video command list <列表>: <n> write(s) recorded into the companion segment (<m> parameter(s) skipped)
pfnExecuteCommandLists: write <i>/<n> of the companion segment: Dst=0x<目的> value=0x<值> mode=<模式>
```

### 时间戳

```
pfnEndQuery: video command list <列表>: timestamp recorded into the companion segment: heap <堆> index=<下标>
pfnExecuteCommandLists: timestamp of the companion segment: heap <堆> pool <池> index=<下标>
```

结束或汇集的一步失败时，列表进入出错态，原因行写出失败的那一步（`backend cmd_write_timestamp`、`backend cmd_copy_query_results`、`backend cmd_copy_buffer` 或 `backend cmd_barrier`）：

```
pfnEndQuery: the timestamp is not recorded: <那一步> failed with HRESULT 0x<返回码> (heap <堆>, pool <池>, index=<下标>)
pfnResolveQueryData: the <n> result(s) of heap <堆> are not recorded: <那一步> failed with HRESULT 0x<返回码> (buffer <缓冲>, offset=<偏移>, source <源>, source offset=<偏移>, <字节数> byte(s))
```

汇集的区间里有本进程从没有结束过的下标时，与 3D 列表同一行（同一原因只写第一次）：`pfnResolveQueryData: command list <列表>: the resolve of timestamp query heap <堆> range [<起>, <止>) includes index <n> that has never been ended in this process; it resolves to 0`。

### 视频解码统计

```
pfnEndQuery: video command list <列表>: video decode statistics recorded: heap <堆> index=<下标> frame <帧记录>
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标> seq=<序号>: the job completed, Status 0
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: the frame was predicated off (skipped=1), there is no job; the item is written as all zeros
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: context 0x<句柄> user sequence <序号> completed with errors: stream-error=0x<位> error-mbs=<出错宏块数> status-read=0x<读数> slice-errors=0x<片头错误位> missing-mbs=<没有片数据的宏块数>; the item is written as Status <取值> with <块数> block(s)
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: the kernel result of context 0x<句柄> user sequence <序号> is not read: NT 0x<NT 码>; the item is written as Status 3 (RESTART) with <块数> block(s)
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: the kernel result of context 0x<句柄> user sequence <序号> does not have the result layout this driver reads (field=<字段> value=<取值>; Size=<长度> expected <期望长度>, Version=<版本> expected <期望版本>, UserSeq=<序号> expected <期望序号>); the kernel driver and the user-mode driver are not from the same package; the item is written as Status 3 (RESTART) with <块数> block(s)
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: the kernel result ring of context 0x<句柄> has no user sequence <序号> (Found 0); the item is written as Status 3 (RESTART) with <块数> block(s)
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: context 0x<句柄> user sequence <序号> verdict=<判定> (1 is done; 0, 2, 3, 4 and 5 are failures), status-read=0x<读数> mmu=0x<读数> read-ok=<读数>; the item is written as Status 3 (RESTART) with <块数> block(s)
pfnExecuteCommandLists: video decode statistics: heap <堆> index=<下标>: the frame's job result is not available (reason=<原因>, seq=<序号>, fence=<栅栏值>, role=<角色>); the item is written as Status 3 (RESTART) with <块数> block(s)
```

错误一行的 `<位>` 是 `RKGPU_VDEC_SERR_*` 的组合，`<片头错误位>` 是 `VCODEC_H264_SLICE_ERR_*` 的组合（[H.264 解码寄存器的接口](../../decode-regs/h264/reference.md)第 8.9 节）；`<取值>` 为 2（整帧出错、缓冲空或片头核对的较重一类）或 1（其余）。这一行按两个来源（解码核、片头核对）的组合各写第一次。片头核对查出错误时公共层另写一行（每个解码器只写第一次）：`video: DecodeFrame h264 slice header errors 0x<位> (object=<对象> field=<字段> value=<取值> slice=<片序号> of <片数> bad=<条数> missing-mbs=<宏块数> stream=<字节数> frame=<帧号> slot=<作业槽>; the frame is submitted, its decode status reports the errors)`。NT 码一行只在转义本身失败或内核拒绝时出现；内核驱动与用户态驱动的结果布局不同时写布局不符一行，`<字段>` 是第一个不符的字段（`Size`、`Version` 或 `UserSeq`），例如内核写回上一版 40 字节、版本 1 的结果项时为 `field=Size value=40; Size=40 expected 56, Version=1 expected 2`。

最后一行的 `<原因>` 取 `notSubmitted`（那一帧没有提交，用户序号为 0）、`noContext`（上下文组里没有那一帧所在角色的上下文）或 `noDevice`（设备取不到 kmod 设备，转义无处可发）。日志键按原因区分（`video decode statistics unavailable <原因>`）：各种原因各在第一次出现时写一行，先出现的一种不挡住另一种；判定行的键按判定取值区分，8 与更大的值共用一个键。

### 汇集

```
pfnResolveQueryData: video command list <列表>: resolved <n> result(s) into the companion segment: heap <堆> first=<首下标>, buffer <缓冲> offset=<偏移>, source <源> offset=<源偏移>, <字节数> byte(s)
pfnExecuteCommandLists: resolve of the companion segment: heap <堆> first=<首下标> count=<个数>, buffer <缓冲> offset=<偏移>, source <源> offset=<源偏移>, <字节数> byte(s), stride=<步长>
```

### 谓词

```
pfnSetPredication: video command list <列表>: predication set: buffer <缓冲> offset <偏移> (GPU address 0x<应用地址>), operation <操作>, the 8 byte value is snapshotted into the command pool temporary buffer at 0x<快照地址>
pfnSetPredication: video command list <列表>: predication cleared
pfnExecuteCommandLists: predication of the companion segment: value 0x<快照地址> (buffer GPU address 0x<应用地址>), operation <操作>
video: <命令名>: predication value 0x<值>, operation <操作>: the command is skipped
video: <命令名>: predication value 0x<值>, operation <操作>: the command executes
```

跳过时的详细行由执行一侧写：

```
video: DecodeFrame SKIPPED object=video decoder heap heap=<堆> field=predication value=1 codec=<编码格式> frame=<帧号> queue=<队列> (the frame is predicated off; it is not submitted and the 10-bit conversion does not run)
pfnEncodeFrame: encoder <编码器> heap <堆>: the frame is predicated off, it is not submitted and nothing is copied
pfnResolveEncoderOutputMetadata: <n> byte(s) from <源> to <目的> are predicated off, nothing is copied
```

不跳过时的拷贝：

```
pfnEncodeFrame: encoder heap <堆>: the predicated copies ran on the worker queue: <n> byte(s) of the POC type 2 slice, <m> byte(s) of the metadata
d3d12_video_aux_copy_words_dispatch: <名>: <n> byte(s) (<m> word(s)) from 0x<源> to 0x<目的>
```

POC 类型 2 的片余量放不下末字时，录制时一行：

```
pfnEncodeFrame: the bitstream resource <缓冲> at offset <偏移> has <n> byte(s) left and the predicated copy of the POC type 2 slice copies whole 32-bit words: the last <m> byte(s) do not fit the rounding and are not copied (this frame is predicated; the unpredicated path copies the exact byte count)
```

执行时再一行，这一帧按片没有拷成处理：片那一路不派发，元数据置错误位 `0x1` 与 `Reason` `0x200`：

```
pfnEncodeFrame: encoder <编码器> heap <堆>: the predicated copy of the POC type 2 slice is not dispatched: the bitstream resource <缓冲> at offset <偏移> has <n> byte(s) left and the whole word copy covers <m> byte(s) of the <k> byte(s) this frame copies, so the last <j> byte(s) of the slice do not fit and writing them would run past the buffer; the frame metadata carries error flag 0x1, reason 0x200
```

## 拒绝的原因

入口写一行原因并忽略这一次调用，同一原因仅在第一次写出。原因行写出对象、字段与取值。

| 入口 | 条件 | 日志写出的对象与字段 |
|---|---|---|
| `pfnWriteBufferImmediate` | 列表没有设备 | 列表指针、参数个数 |
| `pfnWriteBufferImmediate` | 项数非 0 但参数指针为空 | 列表指针、`Count` |
| 一项立即写入 | 模式不在 0～2 | 列表、`pParams[<i>]`、`mode` |
| 一项立即写入 | 目的地址不是 4 字节对齐 | 列表、`pParams[<i>]`、`Dst` |
| 一项立即写入 | 地址不在任何建出的缓冲里 | 列表、`pParams[<i>]`、`Dst` |
| 一项立即写入 | 4 字节越过缓冲末尾 | 列表、`pParams[<i>]`、`Dst`、`offset`、缓冲大小 |
| `pfnBeginQuery` | 时间戳 | 列表、`QueryType`、`Index`；时间戳没有开始阶段 |
| `pfnBeginQuery` | 其余类型 | 列表、`QueryType`、`Index`；视频列表不收 |
| `pfnEndQuery` | 列表没有设备 | 列表、`QueryType` |
| `pfnEndQuery` | 堆句柄为空 | 列表、`QueryType`、`EndIndex` |
| `pfnEndQuery` | 堆没有建出 | 列表、堆指针、`QueryType`、`EndIndex` |
| `pfnEndQuery` | 查询类型不收 | 列表、`QueryType`、堆、`EndIndex` |
| `pfnEndQuery` | 堆类型与查询类型不配 | 列表、堆、`Type`、`QueryType` |
| `pfnEndQuery` | 下标越界 | 列表、`EndIndex`、堆、堆的个数 |
| `pfnEndQuery` | 视频解码统计录在非解码列表上 | 列表、`QueryType`、堆、`EndIndex`、`QueueFlags` |
| `pfnEndQuery` | 统计堆没有 CPU 映射 | 列表、堆、`EndIndex` |
| `pfnEndQuery` | 本列表上没有 `DecodeFrame` | 列表、堆、`index`；这一项写全 0 |
| `pfnResolveQueryData` | 列表没有设备 | 列表、`QueryType` |
| `pfnResolveQueryData` | 堆句柄为空 | 列表、`QueryType`、`StartElement`、`ElementCount` |
| `pfnResolveQueryData` | 堆没有建出 | 列表、堆、`QueryType`、`StartElement`、`ElementCount` |
| `pfnResolveQueryData` | 查询类型不收 | 列表、`QueryType`、堆、`StartElement`、`ElementCount` |
| `pfnResolveQueryData` | 堆类型与查询类型不配 | 列表、堆、`Type`、`QueryType` |
| `pfnResolveQueryData` | 视频解码统计汇集的列表不是解码列表 | 列表、`QueryType`、堆、区间、`QueueFlags` |
| `pfnResolveQueryData` | 起始下标加个数越过堆 | 列表、`StartElement`、`ElementCount`、堆、堆的个数 |
| `pfnResolveQueryData` | 目的句柄为空、没建出、不是缓冲、没有后端缓冲 | 列表、目的资源、`ResourceType` |
| `pfnResolveQueryData` | 目的偏移不是 8 字节对齐 | 列表、`DestinationOffset` |
| `pfnResolveQueryData` | 目的区间越过缓冲 | 列表、`DestinationOffset`、字节数、目的缓冲、缓冲大小 |
| `pfnSetPredication` | 资源没建出、不是缓冲 | 列表、资源、`ResourceType` |
| `pfnSetPredication` | 偏移不是 8 的倍数 | 列表、缓冲、`AlignedBufferOffset` |
| `pfnSetPredication` | 偏移加 8 字节越过缓冲 | 列表、缓冲、`AlignedBufferOffset`、缓冲大小 |
| `pfnSetPredication` | 操作不在 0～1 | 列表、`Operation` |
| 谓词判定 | 取不到工作线程、设备、快照或暂存格、命令缓冲 | 命令名、`worker`、`device`、快照地址、HRESULT；按无谓词执行 |
| 整字拷贝 | 设备、命令缓冲或名字为空 | 三者；回 `E_INVALIDARG` |
| 整字拷贝 | 源或目的不是 4 字节对齐，或地址为 0 | 名字、源、目的、字节数；回 `E_INVALIDARG` |
| 整字拷贝 | 派发失败 | 名字、字节数、字数、源、目的、HRESULT |

查询、立即写入与谓词的参数不合法都不把列表置入出错态；后端缺失或后端调用失败才置列表错误。

## 视频解码统计的取值

| 情形 | `Status` | `NumMacroblocksAffected` | `FrameRate` | `BitRate` |
|---|---|---|---|---|
| 判定为完成 | 0 | 0 | 0 | 0 |
| 判定为失败（2）、超时（3）、页错误（4）、无判定（0）或枚举外的 5 | 3 | 整帧块数 | 0 | 0 |
| 内核结果环里 `Found` 为 0 | 3 | 整帧块数 | 0 | 0 |
| 作业栅栏等不到、取不到上下文句柄、没有提交 | 3 | 整帧块数 | 0 | 0 |
| 帧被谓词跳过 | 0 | 0 | 0 | 0 |
| 同一列表上这条查询之前没有 `DecodeFrame` | 0 | 0 | 0 | 0 |

整帧块数按格式与对齐尺寸算：

| 格式 | 块 | 1920×1080 的块数 |
|---|---|---|
| H.264 | 16×16 宏块（高按 16 对齐，1088） | 8160 |
| HEVC | 64×64 CTB（高按 64 对齐，1088） | 510 |
| VP9 | 64×64 块 | 30 × 17 |
| AV1 | 64×64 超块 | 30 × 17 |

## 内核的解码结果读回

提交的私有数据为 `RKG_VID_SUB_DEC_PRIV`（3096 字节）：3088 字节的写表之后接 8 字节用户序号。内核接受 3088 与 3096 两种长度；3096 要求用户序号非 0，判定与硬件读数写进该上下文的 16 项结果环。

```
转义码 0xE0B：解码作业结果读回
入参：上下文句柄、用户序号
出参：rkgpu_video_dec_result（56 字节，版本 2）
  Size、Version、Found、Fence、Verdict、Status、MmuStatus、ReadOk、UserSeq、
  ErrRead、StreamErr、ErrMbs、Reserved
```

`Verdict`：0 无判定、1 完成、2 失败、3 超时、4 页错误。`ErrRead` 为 1 时 `StreamErr` 与 `ErrMbs` 是解码核报告的码流错误与出错宏块数（只有 VDPU381；页错误、软件超时与未执行的作业为 0）。`StreamErr` 的位：`0x01` 整帧出错、`0x02` 码流解析检测到错误、`0x04` 码流解析出错状态非 0、`0x08` colmv 参考出错、`0x10` 缓冲空、`0x20` 出错宏块数非 0。`Found` 为 0 表示环里没有这一项，用户态按失败报。出参的长度、版本与用户序号不符时用户态拒绝，写字段与取值。
