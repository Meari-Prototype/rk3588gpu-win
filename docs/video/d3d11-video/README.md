---
id: VID-D11V
title: D3D11 视频接口
paths: []
---
# D3D11 视频接口

D3D11 视频接口是程序放视频的主路径。函数表与能力报告 profile 与格式，视频格式资源建解码输出，解码器与输出视图管参考表面。帧提交与同步把 DXVA 结构交给寄存器库，并经视频上下文提交；解码与 3D 上下文之间用监视栅栏做三个方向的同步。视频处理器把解码输出与其它输入合成到桌面格式；10 位输出把紧凑 10 位转成 P010，RGA 与 IEP 做后处理。加密会话与认证通道如实报告不支持。共用数据：解码输出的 NV12、P010 由多个小模块共用；帧提交调[解码寄存器库](../decode-regs/README.md)，与 3D 上下文用监视栅栏同步。边界：视频节点与调度归[视频引擎与调度](../engine/README.md)；D3D11 DDI 的其余部分归 D3D 用户态驱动。现状：函数表、能力与开关（解码 profile 按内核报出的视频节点取舍：H.264、VP9 在节点 1，AV1 在节点 2）、视频格式资源（共享打开按创建方的行距排布局）、解码器与输出视图、H.264、VP9 与 AV1（8 位，节点 2，后处理器写 NV12）的帧提交与三个方向的同步、视频处理器（8 路叠层、颜色空间、缩放、旋转、镜像、平面 alpha 与四种输出 alpha 填充、bob 去隔行、四项滤镜、9 种输入与 6 种输出）已就位；10 位输出、RGA 与 IEP 也已接入，加密会话返回不支持。开发板结果见各子模块的 testing.md。

## 下级模块

<!-- docs-tree:begin -->
- [函数表与能力](caps/README.md)（`VID-D11V-CAPS`）：视频子对象、profile 枚举与解码格式核对。
- [视频格式资源](formats/README.md)（`VID-D11V-FMT`）：NV12、P010、YUY2、AYUV 等资源与平面视图；解码缓冲资源。
- [解码器与输出视图](decoder/README.md)（`VID-D11V-DEC`）：解码器建毁、输出视图、纹理数组片与参考表面跟踪。
- [帧提交与同步](submit/README.md)（`VID-D11V-SUB`）：开始帧、提交缓冲、结束帧；调寄存器库，经视频上下文提交，与 3D 上下文用监视栅栏同步。
- [10 位输出](ten-bit/README.md)（`VID-D11V-B10`）：VDPU381 的紧凑 10 位输出用 GPU 着色器转 P010；AV1 由后处理器直出。
- [旧格式解码](legacy/README.md)（`VID-D11V-LEGCY`）：VDPU121 的 MPEG-1/2、MPEG-4 Part 2、VP8 解码：解码器状态、按表面号的原生缓冲，原生布局经 3D 拷贝到应用表面；D3D11 与 DXVA2 两侧接入。
- [JPEG 解码](jpeg/README.md)（`VID-D11V-JPEG`）：rkjpegd 的六个 MJPEG/JPEG profile：霍夫曼表缓冲，直接写 NV12 与 YUY2，4:0:0 的色度填充。
- [视频处理器](video-processor/README.md)（`VID-D11V-VP`）：颜色空间、缩放、去隔行、alpha 与旋转，用 gallium vl 合成器运行在 GPU 上。
- [RGA 与 IEP 视频处理](rga-iep/README.md)（`VID-D11V-RGA`）：用 RGA、IEP2 硬件做缩放、颜色转换与去隔行，多一套 IOMMU 与电源域。
- [加密会话与认证通道](crypto/README.md)（`VID-D11V-CRYPT`）：返回不支持并写原因。
- [视频前端公共层](core/README.md)（`VID-D11V-CORE`）：与 D3D 无关的格式布局、profile 计划、解码组库与视频处理状态，D3D9、D3D11、D3D12 共用。
<!-- docs-tree:end -->
