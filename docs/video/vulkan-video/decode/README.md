---
id: VID-VKV-DEC
title: 视频队列与解码
paths:
  - mesa:src/panfrost/vulkan/panvk_video.h
  - mesa:src/panfrost/vulkan/panvk_video_facts.cpp
  - mesa:src/panfrost/vulkan/panvk_video_rules.h
  - mesa:src/panfrost/vulkan/panvk_video_physical.c
  - mesa:src/panfrost/vulkan/panvk_video_image.c
  - mesa:src/panfrost/vulkan/panvk_video_device.c
  - mesa:src/panfrost/vulkan/panvk_video_queue.c
  - mesa:src/panfrost/vulkan/panvk_video_queue.h
  - mesa:src/panfrost/vulkan/panvk_video_gpu.c
  - mesa:src/panfrost/vulkan/panvk_video_gpu.h
  - mesa:src/panfrost/vulkan/panvk_video_cmd.c
  - mesa:src/panfrost/vulkan/panvk_video_cmd.h
  - mesa:src/panfrost/vulkan/panvk_video_layer.c
  - mesa:src/panfrost/vulkan/panvk_video_session.c
  - mesa:src/panfrost/vulkan/panvk_video_dec.h
  - mesa:src/panfrost/vulkan/panvk_video_core.cpp
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/panfrost/vulkan/panvk_video_decode.c
  - mesa:src/panfrost/vulkan/panvk_video_h264.c
  - mesa:src/panfrost/vulkan/panvk_video_h265.c
  - mesa:src/panfrost/vulkan/panvk_video_vp9.c
  - mesa:src/panfrost/vulkan/panvk_video_b10.c
  - mesa:src/panfrost/vulkan/panvk_video_av1.c
---
# 视频队列与解码

视频队列与解码队列，H.264、H.265、AV1、VP9 解码，复用解码寄存器库与视频节点。

## 职责

- 负责：Vulkan 视频解码队列族与队列的创建、提交与拆除；视频会话、会话参数与结果状态查询；物理设备的能力、视频格式与图像格式查询；视频图像的布局与建图像核对；视频命令缓冲与入口层；`vkCmdDecodeVideoKHR` 的录制与执行；把 H.264、H.265、VP9、AV1 的 StdVideo 参数换成 DXVA 结构；10 位紧凑参考面与应用 P010 图像之间的转换；内部 GPU 队列上的码流拷贝。
- 不负责：解码寄存器库与跨帧状态（公共层的 `src/rockchip/vcore`：H.264、H.265、VP9、AV1 的寄存器写表，VP9 的概率与分段图，AV1 的 CDF、参考次序与内部参考面）；视频节点、电源、时钟与寄存器窗口（GPU 内核驱动）；视频上下文、提交、栅栏与 32 位映射的内核原语（`src/panfrost/lib/kmod` 的视频一层）；运行时的视频会话参数与查询池公共实现（`src/vulkan/runtime/vk_video.c`）；3D 命令缓冲的录制与提交；视频编码。

## 代码位置

| 文件 | 内容 |
|---|---|
| `panvk_video.h` | 视频模块的公共头：物理设备读到的视频事实、编码格式号与就绪位、设备级视频对象、解码会话对象、任意内存的 32 位视频地址入口。 |
| `panvk_video_facts.cpp` | 物理设备初始化时经已打开的 WDDM kmod 设备读一次视频事实：节点映射、四个专利开关、一次 `0xE08 VIDEO_STATE`、环境变量 `RK_VK_VIDEO`；读完写一行汇总。 |
| `panvk_video_rules.h` | 纯函数判定：报告计划叠就绪位与环境变量、profile 受理、每种 profile 的 DPB 槽与活动参考数、级别、访问粒度、视频格式、解码尺寸。 |
| `panvk_video_physical.c` | 视频能力与视频格式两个物理设备入口、图像格式查询的视频用途、队列族的编解码操作位与报告计划。 |
| `panvk_video_image.c` | 视频图像的布局（公共层的 `vfmtComputeD3d12Layout`）、建图像入口的受理与拒绝、建成后逐平面核对偏移、行距与层距。 |
| `panvk_video_device.c` | 设备级视频对象；任意 `VkDeviceMemory` 的 32 位视频地址的建立与解开。 |
| `panvk_video_queue.c`、`panvk_video_queue.h` | 视频解码队列：上下文组、两条组栅栏、工作线程、一次提交的五步、任务的执行次序、设备丢失与拆除。 |
| `panvk_video_gpu.c`、`panvk_video_gpu.h` | 工作线程在 Mali 一侧的内部 GPU 队列、复用的一张内部命令缓冲、内部块与码流拷贝。 |
| `panvk_video_cmd.c`、`panvk_video_cmd.h` | 视频命令缓冲（独立类型、录制是线性链表）、四条视频命令、视频队列上允许的其余命令与查询记录。 |
| `panvk_video_layer.c` | 设备分派表最前面的视频入口层：视频命令缓冲按本模块记录，其余原样转到下一层。 |
| `panvk_video_session.c` | 视频会话的建与拆、会话参数入口、会话内存的 0 个绑定、公共层接点表的 C 一侧（块、CPU 等栅栏、写表提交）。 |
| `panvk_video_dec.h` | PanVK 与解码器公共层之间的纯 C 交接面：块、栅栏等待、写表提交与四个入口名。 |
| `panvk_video_core.cpp` | 唯一包含 `vcore_decode.h` 的 C++ 文件：把公共层的 `VideoCoreOps` 表接到 PanVK 一侧，处理 RESET 的重建与 10 位转换的调用。 |
| `panvk_video_decode.c` | 工作线程执行一条解码记录的八步，以及 `BEGIN_CODING` 与 `CONTROL`（RESET）的执行。 |
| `panvk_video_h264.c` | H.264 的换算：StdVideo 参数集、图像信息与槽表换成 `DXVA_PicParams_H264`、`DXVA_Qmatrix_H264`、`DXVA_Slice_H264_Short`。 |
| `panvk_video_h265.c` | H.265 的换算：SPS、PPS、图像信息与槽表换成 `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC`、`DXVA_Slice_HEVC_Short`。 |
| `panvk_video_vp9.c` | VP9 的换算：图像信息、参考名与槽表、三个偏移换成 `DXVA_PicParams_VP9` 与一条片控制。 |
| `panvk_video_b10.c` | 10 位格式的紧凑参考面（按表面号懒建）与经 `vk_meta` 的计算着色器转换（紧凑面到应用的 P010）。 |
| `panvk_video_av1.c` | AV1 的换算：图像信息与活跃序列头、七个参考名与槽表、tile 数组换成 `DXVA_PicParams_AV1` 与 `DXVA_Tile_AV1` 数组。 |
| `tests/` | 十六个主机单测：`panvk_video_rules`、`format`、`physical`、`image`、`memory`、`queue`、`gpu`、`cmd`、`session`、`decode`、`query`、`h264`、`h265`、`vp9`、`b10`、`av1`。 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panfrost` 套件的十六个 `panvk_video_*` 目标 | 视频事实、格式、图像、内存、队列、GPU、命令缓冲、会话、解码、查询与四种格式的换算 | `meson test -C <构建目录> --suite panfrost` |
| L3 | 探针 `vkvdec` 的解码组 | 开发板上的能力、格式与解码 | `vkvdec.exe -caps`，解码组命令见 [testing.md](testing.md) |

## 依赖

本模块在 Windows 档编进 `libpanvk` 静态库，Vulkan 驱动与 D3D12 用户态驱动各链接一份。构建依赖：

- `idep_rkvcore`：`src/rockchip/vcore` 的解码器公共层与 C 外壳 `vcore_c.h`。节点映射、`0xE08` 的信封、profile 计划、按格式的尺寸界、`VideoCoreDecEndFrame`、`VideoCoreDecBuild` 与块的生命周期都在这里。
- `src/gallium/frontends/d3d10umd` 的包含目录：`panvk_video_core.cpp` 经 `vcore_decode.h` 带入 `VideoCaps.h`，其中引用该目录的 `UmdPolicy.h` 与 `TileLayout.h`。`idep_rkvcore` 不导出这个目录。
- `src/panfrost/lib/kmod` 的视频一层：`pan_wddm_kmod_video*.c/.h` 提供视频命令缓冲、视频上下文的建拆、提交、组栅栏、32 位映射与分页点。本模块只调用，不修改。

运行时一侧：会话参数与结果状态查询池的写入沿用 `src/vulkan/runtime/vk_video.c`；本模块只实现把记录里的结果交给查询池、以及视频队列上的事件。

主机单测另取 `mesa/tests/vdecprobe` 的向量头（只包含头文件，不编译其中的源文件）作为真实输入；探针 `vkvdec` 同样只包含这些头。

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责、代码位置与依赖。
- [design.md](design.md)：现行设计：队列与提交、图像与内存、会话与参数换算、10 位、AV1、结果与事件、限制与设计选择。
- [platform.md](platform.md)：本模块引用的规范规则与原文，以及规范文件的本地路径。
- [reference.md](reference.md)：能力表、日志行、入口与结构、环境变量与参考脚本的期望值。
- [testing.md](testing.md)：主机单测、探针命令、开发板步骤与验证记录。
- [troubleshooting.md](troubleshooting.md)：出现过的故障的现象、原因与处理。
