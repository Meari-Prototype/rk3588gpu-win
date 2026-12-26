---
id: VID-D12V-ENC
title: 视频编码
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_enc.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_exec.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_layout.h
  - mesa:src/panfrost/d3d12/d3d12_video_enc_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_area.c
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video.h
  - mesa:src/panfrost/d3d12/d3d12_video_enc.h
---
# 视频编码

编码器与编码器堆，`EncodeFrame` 在延后段里写表与提交，码率控制，不透明元数据与 `ResolveEncoderOutputMetadata`。

## 职责

- 负责：设备视频表的编码器与编码器堆六项（两个对象的建、拆与参数核对）。
- 负责：编码命令列表的 `EncodeFrame` 与 `ResolveEncoderOutputMetadata` 的录制；一帧的写表、在影子上下文上提交、按用户序号从内核取回结果、结果判定与一帧的不透明元数据。
- 负责：CQP、CBR、VBR 三种码率控制到编码库的换算与逐帧推进；能力答复里编码一节的三个码率支持位。
- 负责：输入不能直读时经伴随段拷进编码器堆内的输入副本面；H.264 POC 类型 2 的片头改写与片的拷回。
- 不负责：编码能力 15 类的判定与答复本身，归[D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。本模块只在能力答复里加三个码率支持位，并用同一份判定核对建对象与录制。
- 不负责：视频队列、上下文组、命令列表对象、执行器框架、伴随段与延后段，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。本模块只往执行器表装编码记录一行，并按延后段与伴随段的约定调用。
- 不负责：视频资源的布局、32 位视频地址与只供参考资源的每片大小，归[视频资源](../resources/README.md)（`VID-D12V-RES`）。
- 不负责：写表、片头改写与码率模型本身，归硬件编码模块的编码库（`src/rockchip/venc/`，见[H.264 编码库](../../encode/h264-regs/README.md)）。本模块只组合它们的入口。
- 不负责：参数集（VPS、SPS、PPS、SEI）的生成。调用方（上游 MFT 的前端或直接调用 D3D12 视频接口的应用）把它们写在码流缓冲的开头，驱动只从 `Offset` 起写片 NAL。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`，内核侧的取结果入口在 `src/panfrost/lib/kmod/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_enc.c`、`.h` | 编码器与编码器堆对象、六个设备项、`EncodeFrame` 与解析的录制、输入直读判定、码率参数换算、元数据槽与只读查询 |
| `d3d12_video_enc_exec.c` | 执行：执行器的编码记录分支、工作线程的一帧（取地址、写表、提交、等、取结果、判定、码率、元数据）、输入副本面与元数据、POC 类型 2 的伴随段 |
| `d3d12_video_enc_layout.h` | 输入副本面的布局、编码器堆的块字节数、重建帧每片的四块、不透明元数据的结构与两个访问对齐（纯函数与常量，能力答复与资源模块共用） |
| `d3d12_video_enc_rules.h` | 编码能力 15 类（单项查询与综合查询 `ENCODER_SUPPORT` / `ENCODER_SUPPORT1`）、建编码器、建堆与录制一帧共用的原子判定、码率参数换算、`SuggestedProfile` / `SuggestedLevel` 与验证位汇总纯函数 |
| `d3d12_video_area.c` | 设备视频表的编码六项、编码命令列表表的 `pfnEncodeFrame` 与 `pfnResolveEncoderOutputMetadata` |
| `d3d12_video_caps.c` | 编码能力答复里的三个码率支持位，以及堆大小、元数据大小与访问对齐的数值 |
| `lib/kmod/pan_wddm_kmod_video.c`、`.h` | 0xE0A 取结果的入口与出参核对 |
| `tests/d3d12_video_enc_test.c` | 对象与录制的单测 |
| `tests/d3d12_video_enc_exec_test.c` | 执行、码率、POC 类型 2 与解析的单测 |
| `tests/d3d12_video_enc_e2e_test.c` | 端到端单测：两条编码队列上从录制走到解析 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：[视频辅助命令](../aux-commands/README.md)（`VID-D12V-AUX`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两个对象与核对次序、编码器堆的驱动自有内存、重建帧的每片布局、一帧的录制与执行次序、输入直读与副本面、元数据与解析、POC 类型 2 的改写路径、码率控制、限制与设计选择。
- [platform.md](platform.md)：规范与 DDI 的规则原文、HEVC 经上游 MFT 不可用的硬件事实、上板待读回的项。
- [reference.md](reference.md)：六个设备项与两个列表项的拒绝原因、元数据布局逐字段、工作线程的日志行、码率参数换算表、提交私有数据与 0xE0A。
- [testing.md](testing.md)：单测程序与覆盖、开发板判据、验证记录。
