---
id: VID-VKV
title: Vulkan 视频
paths: []
---
# Vulkan 视频

本大模块让程序经 Vulkan 视频接口用芯片的视频单元解码与编码。解码与编码都已实现：视频解码与编码的队列族、会话（编码一侧另有会话参数的覆盖与取回）、能力与视频格式查询、视频图像布局、命令录制与执行；解码报 H.264、H.265、VP9、AV1 四种格式，编码报 H.264、H.265 两种格式。

## 职责

- 负责：Vulkan 驱动的视频解码与编码队列族及其队列；视频会话、视频会话参数与结果状态查询；编码会话参数的字段覆盖与取回；物理设备的视频能力、视频格式与图像格式查询；视频图像的布局约束；`vkCmdDecodeVideoKHR` 与 `vkCmdEncodeVideoKHR` 的录制与执行；H.264、H.265、VP9、AV1 的码流参数换算与 `VK_KHR_video_decode_*`、`VK_KHR_video_encode_*` 扩展的报出；编码的码率控制与编码反馈查询。
- 不负责：解码寄存器库与跨帧状态（公共层 `src/rockchip/vcore`，H.264、H.265、VP9、AV1 的寄存器值、VP9 概率、AV1 的 CDF 与内部参考面都在那里）；编码库的写表、片头写法、结果判定与码率模型（`src/rockchip/venc`）；视频单元的节点、电源、时钟、复位与寄存器窗口（GPU 内核驱动）；视频提交与栅栏的内核入口（`src/panfrost/lib/kmod` 的视频一层）；D3D9、D3D11、D3D12 的视频接口（各自的模块）。

## 一帧解码从应用到视频单元

1. 应用按 `vkGetPhysicalDeviceVideoCapabilitiesKHR` 与 `vkGetPhysicalDeviceVideoFormatPropertiesKHR` 报出的 profile、格式与尺寸建视频会话、会话参数与线性多平面图像。
2. 应用在视频队列族的命令缓冲里录 `vkCmdBeginVideoCodingKHR`、`vkCmdControlVideoCodingKHR`、`vkCmdDecodeVideoKHR` 与 `vkCmdEndVideoCodingKHR`。解码参数在录制时换成 DXVA 结构，存进命令记录。
3. 应用把命令缓冲提交到视频解码队列。主上下文只排应用给的等待与信号，以及段起点 `P` 与段完成 `X`；工作线程等 `P` 到点后执行记录，结束时信号 `X`。
4. 工作线程把码流经内部 GPU 队列拷进公共层的作业槽，再调公共层的结束帧 `VideoCoreDecEndFrame`。公共层把 DXVA 结构换成寄存器写表并交给视频节点。
5. 8 位格式的解码单元直接写应用图像；10 位格式先写会话自有的紧凑面，再由计算着色器转成应用的 P010 图像。每帧的结果写进结果状态查询：成功回 `VK_QUERY_RESULT_STATUS_COMPLETE_KHR`，失败回 `VK_QUERY_RESULT_STATUS_ERROR_KHR`。

## 与其他大模块的接口

| 模块 | 关系 |
|---|---|
| GPU 内核驱动 › 调度与提交 | 视频节点的序由节点元数据给出；视频上下文、提交、等待与设备丢失经 `src/panfrost/lib/kmod` 的视频一层转到内核。视频解码队列族在报出节点之后才报。 |
| GPU 内核驱动 › 显存管理 | 视频单元只认 4 GiB 以下的地址。任意 `VkDeviceMemory` 第一次被视频一侧要地址时，驱动把整个 BO 映射一次。 |
| D3D12 驱动 | `libpanvk` 静态库由 Vulkan 驱动与 D3D12 用户态驱动共用，视频文件只加进这个静态库。D3D12 的视频路径不经过本模块。 |
| Vulkan 驱动 › 运行时 | 视频会话参数的深拷贝、维护 2 的内联参数、查询池的结果状态写入与 `vk_video.c` 的 profile 组合约束沿用运行时；视频命令缓冲与设备分派表按本模块另加。 |
| 视频编解码 › 视频引擎与调度 | 视频节点的上电与专利开关由 GPU 内核驱动报告；本模块按 `VideoEnable`、`VideoAv1`、`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc` 的读数决定报不报。 |

## 下级模块

<!-- docs-tree:begin -->
- [视频队列与解码](decode/README.md)（`VID-VKV-DEC`）：视频队列与解码队列，H.264、H.265、AV1、VP9 解码，复用解码寄存器库与视频节点。
- [视频编码](encode/README.md)（`VID-VKV-ENC`）：编码队列与 H.264、H.265 编码。
<!-- docs-tree:end -->
