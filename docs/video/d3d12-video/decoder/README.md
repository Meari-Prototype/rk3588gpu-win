---
id: VID-D12V-DEC
title: 视频解码
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_dec.c
  - mesa:src/panfrost/d3d12/d3d12_video_dec_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_dec_record.c
  - mesa:src/panfrost/d3d12/d3d12_video_dec_core.cpp
  - mesa:src/panfrost/d3d12/d3d12_video_dec_exec.c
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/rockchip/vcore/vcore_c.h
  - mesa:src/panfrost/d3d12/d3d12_video_dec.h
---
# 视频解码

解码器与解码器堆，`DecodeFrame` 的录制与在延后段里执行（H.264、HEVC、VP9、AV1），10 位参考面的转换，结果码。

## 职责

- 负责：设备视频表的解码器与解码器堆 6 项。建参的核对与能力回答同一来源（profile 计划、尺寸界、每行的输出格式），不合时回 `E_INVALIDARG` 并写原因。解码器只存配置；解码器堆持有公共层对象、绑定状态与 10 位的紧凑参考面表，块在第一次执行时建。
- 负责：解码列表的 `pfnDecodeFrame`：核对入参，把帧参数的副本与资源记进命令分配器里的一条记录，不合时让列表进入出错态并写原因。
- 负责：一帧在解码队列的延后段里执行：绑定堆与建块、参考改记、选作业槽、经 W 专用队列把码流拷进作业槽的码流块、经公共层组库并提交到影子上下文、10 位的转换，最后写结果并把结果记成队列上的"最近一帧"。
- 负责：结局码到 D3D12 解码状态的映射、宏块数、设备丢失的已移除标记；VP9 的跨堆参考（从参考帧所在的那个堆导入亮度地址、宽高、行距、对齐高度与位深），其它格式的跨堆参考拒绝并写原因。
- 不负责：视频队列、上下文组、命令列表容器、执行器与延后段本身，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。
- 不负责：视频资源的布局、32 位视频地址与堆的映射，归[视频资源](../resources/README.md)（`VID-D12V-RES`）；本模块按其布局取输出平面与参考地址。
- 不负责：解码统计查询、谓词、时间戳与 `WriteBufferImmediate`（辅助命令），以及视频处理与编码的帧。本模块只交出"一帧的结果"。
- 不负责：设备视频表的其余成员、能力回答与"已实现"常量，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）；公共层本身的格式判定与寄存器库调用在 `src/rockchip/vcore/`。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`，公共层的扩展在 `src/rockchip/vcore/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_dec.h` | 三个对象（解码器、解码器堆、命令记录）、一帧的结果、6 个 DDI 入口与执行、绑定、解绑、结果的声明 |
| `d3d12_video_dec.c` | 6 个 DDI 入口、堆的登记链、队列上的"最近一帧" |
| `d3d12_video_dec_rules.h` | 建参与录制的核对（纯函数）、结局码到解码状态的映射与宏块数 |
| `d3d12_video_dec_record.c` | `pfnDecodeFrame`：核对与参数副本 |
| `d3d12_video_dec_core.cpp` | 接点表的 D3D12 实现、建块与拆块、堆与队列的绑定、参考改记与跨堆参考、输出目标、10 位转换 |
| `d3d12_video_dec_exec.c` | 执行器表里 `DECODE_FRAME` 一行与工作线程上的整帧 |
| `vcore_decode.h`、`.cpp` | 公共层：换上下文句柄、改表面号表的亮度地址、VP9 表的查询与导入 |
| `vcore_c.h`、`.cpp` | 上面三项的 C 外壳 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：[视频辅助命令](../aux-commands/README.md)（`VID-D12V-AUX`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两个对象与命令记录、一帧的次序、三条时间线、接点表的 D3D12 实现、堆与队列的绑定、参考改记与跨堆参考、输出目标与 10 位转换、结果码与设备丢失、限制、设计选择。
- [reference.md](reference.md)：对外的入口、日志的关键行、拒绝与失败的原因短词、解码状态的映射、一帧的结果、单测入口。
- [testing.md](testing.md)：单测程序与覆盖、真实输入、命令、电脑上的检查、验证记录。
