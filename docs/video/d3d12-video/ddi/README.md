---
id: VID-D12V-DDI
title: D3D12 视频接口
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/d3d12/d3d12_video_caps.h
  - mesa:src/panfrost/d3d12/d3d12_video_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_facts.cpp
  - mesa:src/panfrost/d3d12/d3d12_video_facts.h
  - mesa:src/panfrost/d3d12/d3d12_video_enc_layout.h
  - mesa:src/panfrost/d3d12/d3d12_video_area.c
  - mesa:src/panfrost/d3d12/d3d12_ext_features.c
  - mesa:src/panfrost/d3d12/d3d12_ddi_areas.h
---
# D3D12 视频接口

D3D12 运行时在视频扩展特性（VIDEO，特性 2）报出之后，按表类型向驱动要五张视频函数表：设备视频表、解码、处理与编码三张命令列表表，以及视频队列表。本模块负责设备视频表的 `pfnGetCaps`：56 类视频能力的分派与回答。回答中的编码标准、profile、格式、尺寸、编码器堆与不透明元数据取本项目的解码寄存器库、视频处理器状态与编码库的同一份常量，不另写数值。

本模块还负责视频事实的读取（节点映射、四个专利开关、`0xE08` 读数与实验开关）与三类视频的判定。三类视频各自有一个"已实现"常量，三个都为 1。不设实验开关时，有能力的类按能力报出；实验开关 `RK_D3D12_VIDEO_CAPS=1` 只顶替常量、不改能力门槛，供上板读能力与运行时的调用次序。

## 职责

- 负责：设备视频表 `pfnGetCaps` 的分派与 56 类能力的回答，包括能力类与编码的 15 类。
- 负责：视频事实的读取与只读缓存；三类视频（解码、处理、编码）的能力门槛与报出取值；扩展特性登记表 VIDEO 一行的"本设备报不报"。
- 负责：编码器堆的常量块字节数、一帧不透明元数据的结构与大小、码流缓冲与元数据缓冲的访问对齐。编码实现模块照用这一份。
- 不负责：解码、处理、编码三张命令列表表与视频队列表的具体命令项，由[视频解码](../decoder/README.md)、[视频处理](../video-processor/README.md)、[视频编码](../encoder/README.md)、[视频队列与执行](../queue/README.md)与[视频辅助命令](../aux-commands/README.md)各模块装上；列表一级的置错误与 `SetProtectedResourceSession` 归视频队列与执行。
- 不负责：填表入口的表类型与大小核对、按区填表的次序，归[函数表与未实现项](../../../d3d12/loading/ddi-tables/README.md)（`D12-LOAD-DDI`）。
- 不负责：扩展特性表四个函数的通用分派，归 `D12-LOAD-DDI`；本模块只提供 VIDEO 一行的"报不报"与启用函数。
- 不负责：解码寄存器库、视频处理器状态与编码库的实现，归[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）与[硬件编码](../../encode/README.md)（`VID-ENC`）。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_caps.c` | `pfnGetCaps` 的分派与 56 类的回答；视频事实经判定后写一行三类判定 |
| `d3d12_video_caps.h` | `pfnGetCaps`、扩展特性 VIDEO 一行的报不报、单测的"已实现"常量覆盖入口 |
| `d3d12_video_rules.h` | 两个编码开关的值名、四个开关的窄字符名、实验开关的取值判定、三个"已实现"常量与三类判定的纯函数 |
| `d3d12_video_facts.cpp` | 视频事实的读取：`gdi32` 的枚举、适配器信息、转义与关句柄；节点元数据、四个开关、`0xE08` 与实验开关 |
| `d3d12_video_facts.h` | 事实结构、读取入口、单测的假 `gdi32` 与实验开关注入 |
| `d3d12_video_enc_layout.h` | 编码器堆的块大小函数、不透明元数据结构的四个状态寄存器原值、访问对齐与子区域块大小 |
| `d3d12_video_area.c` | 视频区的按区填表：设备视频表装 `pfnGetCaps` |
| `d3d12_ext_features.c` | 扩展特性表的四个真函数与登记表；VIDEO 一行（特性 2，版本 0099_0） |
| `d3d12_ddi_areas.h` | `struct d3d12_ddi_tables` 的五个视频表指针与视频队列类型；十一个区函数的声明 |
| `tests/d3d12_video_caps_test.c` | 本模块的单测（套件 `d3d12`，名称 `VID-D12V-DDI (caps)`） |

## 本目录的文件

- [design.md](design.md)：报告的版本、五张视频表与表号、扩展特性表按特性分派、视频事实的读法、三类判定与"已实现"常量、能力分派、编码 15 类的回答与设计选择。
- [platform.md](platform.md)：D3D12 视频的运行时与规范规则、列表表句柄的出处、上板待读回的两项。
- [reference.md](reference.md)：`pfnGetCaps` 的接口、56 类的回答表、永久桩名单、日志行、实验开关与四个专利开关。
- [testing.md](testing.md)：单测的分组与覆盖、`-vcaps` 的上板步骤、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：[视频资源](../resources/README.md)（`VID-D12V-RES`）、[硬件 MFT](../../encode/hmft/README.md)（`VID-ENC-HMFT`）
<!-- docs-tree:deps:end -->
