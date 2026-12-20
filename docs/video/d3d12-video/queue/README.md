---
id: VID-D12V-QUE
title: 视频队列与执行
paths:
  - mesa:src/panfrost/d3d12/d3d12_queue_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_queue_rules.h
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_video_queue_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_video_cmd.h
  - mesa:src/panfrost/d3d12/d3d12_video_list.c
  - mesa:src/panfrost/d3d12/d3d12_video_list_cmds.c
  - mesa:src/panfrost/d3d12/d3d12_video_area.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pool.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_video_exec.c
  - mesa:src/panfrost/d3d12/d3d12_video_exec_table.c
  - mesa:src/panfrost/d3d12/d3d12_video_deferred.c
  - mesa:src/panfrost/d3d12/d3d12_video_backend.h
  - mesa:src/panfrost/d3d12/d3d12_video_res_panvk.c
---
# 视频队列与执行

三类视频队列与上下文组、三种视频命令列表、执行器与伴随队列接力、延后段（工作线程、影子上下文、三条栅栏）。

## 职责

- 负责：解码、视频处理、编码三类视频队列的识别与建拆。解码队列至多四个视频上下文、编码队列两个，两者都加一条伴随 PanVK 队列；处理队列是一条节点 0 的 PanVK 队列，不建上下文组。
- 负责：上下文组的三条栅栏与段号（`seg_start`、`deferred_done`、`companion_done`），以及执行器对写表提交、从属上下文接力、伴随段与延后段的次序。
- 负责：三种视频命令列表的对象与表项分派。解码与编码列表的录制结果是命令分配器 CPU 内存区里的一串记录；处理列表沿用 3D 列表对象（PanVK 命令缓冲）。三张列表表的公共项由本模块装上，列表一级的 11 个永久桩调到时置列表错误。
- 负责：延后段的工作线程、影子上下文提交、暂存块与诊断开关 `RK_D3D12_VIDEO_SEGMENT_PROBE`。
- 不负责：三类能力的判定与视频事实的读数，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。上下文组计划只读它的结果。
- 不负责：视频资源的布局与 32 位视频地址，归[视频资源](../resources/README.md)。本模块只为上下文组与暂存块向内核申请上下文、栅栏与内部缓冲。
- 不负责：解码一帧、编码一帧、视频处理一帧、查询与谓词的录制与执行。执行器表里对应的一行留给那些模块替换，本模块只提供表与调用次序。
- 不负责：命令分配器本身、3D 列表的状态机与命令缓冲的归属，归[命令分配器](../../../d3d12/commands/allocators/README.md)（`D12-CMD-ALLOC`）与[命令列表](../../../d3d12/commands/command-lists/README.md)（`D12-CMD-LIST`）；本模块只在分配器的 CPU 内存区里存记录。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_queue_rules.h` | `QueueFlags` 的类型判定：一个视频位优先于 3D、COMPUTE、COPY；类型名 `video_decode`、`video_process`、`video_encode` |
| `d3d12_video_queue_rules.h` | 上下文组计划、角色、节点映射与单元号（纯函数，单测直接包含） |
| `d3d12_queue.c` | 队列对象与视频分支：按类型建组、建成行、段号计数器、拆队列的次序 |
| `d3d12_video_queue_panvk.c` | 上下文组的建、拆与只读查询；执行器的提交、等与信号、伴随段；延后段的 CPU 信号与等待、暂存块 |
| `d3d12_video_cmd.h` | 视频列表的记录格式：记录头、九种记录与伴随段载荷 |
| `d3d12_video_list.c`、`.h` | 解码与编码列表的对象、四态、复位与关闭、记录追加、伴随段命令缓冲 |
| `d3d12_video_list_cmds.c` | 三张视频列表表的公共项：关闭、复位、丢弃、标记、两种屏障、受保护会话、两个扩展命令、运动估计与运动矢量解析 |
| `d3d12_video_area.c` | 视频表的填表：设备视频表、三张命令列表表、三张视频队列表 |
| `d3d12_cmd_pool.c` | 分配器的 CPU 内存区（64 KiB 块、16 字节对齐）与视频列表的录制登记 |
| `d3d12_cmd_list.c` | 建、拆、复位、关闭按 `QueueFlags` 与对象魔数分派到视频列表对象 |
| `d3d12_video_exec.c`、`.h` | 解码与编码队列表的提交入口、执行器、写表提交、接力、伴随段、延后段 |
| `d3d12_video_exec_table.c` | 九行执行器表：一行实现（伴随段）、八行未实现 |
| `d3d12_video_deferred.c`、`.h` | 延后段的工作线程、任务表、暂存块与诊断开关 |
| `d3d12_video_backend.h` | 后端表视频子表的后 12 项：上下文组、执行器与延后段 |
| `d3d12_video_res_panvk.c` | 视频子表的 PanVK 实例（含本模块追加的 12 项） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频资源](../resources/README.md)（`VID-D12V-RES`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：[视频解码（H.264、HEVC、VP9、AV1）](../decoder/README.md)（`VID-D12V-DEC`）、[视频处理](../video-processor/README.md)（`VID-D12V-VP`）、[视频编码](../encoder/README.md)（`VID-D12V-ENC`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：三类队列与上下文组、区段与建立次序、三条栅栏与段号、执行器与执行器表、伴随段、延后段、暂存块、诊断开关、设计选择。
- [platform.md](platform.md)：规范与说明页的原文、运行时的信号与等待落在哪个上下文、视频节点的时钟校准、上板取回的读数。
- [reference.md](reference.md)：建成行、组建成行、拆除行、执行器与延后段的拒绝行与诊断行的原文，记录种类与执行器表，对外函数清单。
- [testing.md](testing.md)：单测程序与覆盖、`-vaux` 的 `vaux_queue` 与诊断开关的上板步骤、验证记录。
