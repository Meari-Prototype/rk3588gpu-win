---
id: VID-D12V-AUX
title: 视频辅助命令
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_aux.c
  - mesa:src/panfrost/d3d12/d3d12_video_aux.h
  - mesa:src/panfrost/d3d12/d3d12_video_area.c
  - mesa:src/panfrost/d3d12/d3d12_video_exec_table.c
  - mesa:src/panfrost/d3d12/d3d12_video_list.h
  - mesa:src/panfrost/d3d12/d3d12_query_heap.c
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.h
  - mesa:src/panfrost/d3d12/d3d12_internal_spirv.h
---
# 视频辅助命令

三类视频列表的查询、时间戳与 `WriteBufferImmediate`、视频解码统计查询堆、谓词。

## 职责

- 负责：解码与编码两张视频命令列表表的 `pfnWriteBufferImmediate`、`pfnBeginQuery`、`pfnEndQuery`、`pfnResolveQueryData` 与 `pfnSetPredication` 的录制与执行。三张视频命令列表表都有这五项 [SDK: um/d3d12umddi.h:17238-17279]。
- 负责：三类视频列表的时间戳查询（`D3D12DDI_QUERY_TYPE_TIMESTAMP`）与解码列表的视频解码统计查询（`D3D12DDI_QUERY_TYPE_0020_VIDEO_DECODE_STATISTICS`），以及两种查询的结果汇集。
- 负责：查询堆收视频解码统计一类（`D3D12DDI_QUERY_HEAP_TYPE_0020_VIDEO_DECODE_STATISTICS`）时的内部缓冲、清零与结果大小；查询堆的其余类型归 D3D12 查询堆模块。
- 负责：解码与编码列表的谓词：设谓词记录的录制、8 字节谓词值的快照、工作线程上的判定，以及受谓词管的整字拷贝。
- 负责：为处理列表提供同一套谓词规则：处理列表复用 3D 列表的谓词状态与条件渲染区间。
- 不负责：三类视频队列、上下文组、视频命令列表对象、执行器、伴随段与延后段本身，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。
- 不负责：解码帧与编码帧的执行、一帧的结果与元数据，归[视频解码](../decoder/README.md)（`VID-D12V-DEC`）与[视频编码](../encoder/README.md)（`VID-D12V-ENC`）；本模块只在两处判定点调用谓词判定。
- 不负责：处理列表的 `ProcessFrame` 录制，归[视频处理](../video-processor/README.md)（`VID-D12V-VP`）；本模块只在它的派发处加谓词区间。
- 不负责：3D 列表的五个同名入口与 3D 列表的谓词状态，归 D3D12 的命令与查询模块；处理列表直接装 3D 列表的同名实现。

## 五个入口的去处

解码与编码两张列表装本模块的五个入口；处理列表背后是 3D 列表对象，装 3D 列表表的同名实现。

| 入口 | 解码列表 | 编码列表 | 处理列表 |
|---|---|---|---|
| `pfnWriteBufferImmediate` | 伴随段 | 伴随段 | 3D 列表实现（处理列表的 PanVK 命令缓冲） |
| `pfnBeginQuery` | 写一行原因，忽略这一次调用 | 同解码列表 | 3D 列表实现 |
| `pfnEndQuery`（`TIMESTAMP`） | 伴随段 | 伴随段 | 3D 列表实现 |
| `pfnEndQuery`（`VIDEO_DECODE_STATISTICS`） | 延后段 | 写一行原因，忽略这一次调用 | 3D 列表实现（按查询类型拒绝，日志写 `QueryType`） |
| `pfnResolveQueryData` | 伴随段 | 伴随段 | 3D 列表实现 |
| `pfnSetPredication` | 命令池临时缓冲里的一格快照加一条记录 | 同解码列表 | 3D 列表实现 |

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_aux.c` | 五个 DDI 入口、执行器表四行的实现、谓词判定、整字拷贝的派发 |
| `d3d12_video_aux.h` | 两个记录的载荷、谓词快照、给解码与编码执行一侧的三个入口 |
| `d3d12_video_area.c` | 三张视频命令列表表装上五个入口 |
| `d3d12_video_exec_table.c` | 执行器表的 `WRITE_BUFFER_IMMEDIATE`、`END_QUERY`、`RESOLVE_QUERY_DATA`、`SET_PREDICATION` 四行 |
| `d3d12_video_list.h`、`.c` | 列表上的谓词状态（动作、快照格地址）与读取 |
| `d3d12_query_heap.c`、`d3d12_query_rules.h` | 视频解码统计堆的内部缓冲、映射与结果大小 32 字节 |
| `d3d12_internal_shader.h`、`.c` | 内部着色器 `video_copy_words` 的派发入口与推常量结构体 |
| `internal_shaders/video_copy_words.comp` | 按 32 位字拷贝的 GLSL |
| `internal_shaders/gen_internal_spirv.py`、`d3d12_internal_spirv.h` | 由 GLSL 生成的 SPIR-V 码流与推常量偏移 |
| `tests/d3d12_video_aux_test.c` | 本模块的单测 |
| `tests/d3d12_query_heap_test.c` | 视频解码统计堆的单测 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频解码（H.264、HEVC、VP9、AV1）](../decoder/README.md)（`VID-D12V-DEC`）、[视频编码](../encoder/README.md)（`VID-D12V-ENC`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：五项入口的录制与执行、伴随段与延后段的分工、解码统计的取值、谓词的三种做法、整字拷贝、限制与设计选择。
- [platform.md](platform.md)：规范与 API 原文、内核对视频节点时钟标定与解码结果的现状、开发板读数。
- [reference.md](reference.md)：入口、执行器行、日志行、拒绝原因、解码统计各字段的取值与内核调用。
- [testing.md](testing.md)：单测程序与覆盖、电脑上的检查、开发板判据与验证记录。
