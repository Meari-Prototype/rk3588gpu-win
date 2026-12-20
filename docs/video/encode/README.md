---
id: VID-ENC
title: 硬件编码
paths: []
---
# 硬件编码

编码单元接内核的电源、时钟、复位、中断、IOMMU 与编码节点。H.264 与 HEVC 寄存器把编码参数换成寄存器。码率控制管 CBR、VBR 与 CQP。硬件 MFT 与注册把编码器接进 Media Foundation。JPEG 单独一路。共用数据：编码节点与视频引擎共用调度。硬件 MFT 接本项目的 D3D11 设备。编码的电源、时钟与 IOMMU 与解码共用[视频单元平台](../platform/README.md)与[视频 IOMMU](../iommu/README.md)。边界：解码归[解码寄存器库](../decode-regs/README.md)与[D3D11 视频接口](../d3d11-video/README.md)；注册与打包归安装与发布。上述各部分已实现，开发板记录见各微模块的 testing.md；限制见各微模块的边界一节。

## 下级模块

<!-- docs-tree:begin -->
- [编码单元（内核）](kernel/README.md)（`VID-ENC-KERN`）：VEPU580 两核的电源、时钟、复位、中断、IOMMU 与可写寄存器表；编码节点。
- [H.264 编码寄存器](h264-regs/README.md)（`VID-ENC-H264`）：编码参数换成 VEPU580 寄存器；参数集由软件写，片头由硬件按寄存器写。
- [HEVC 编码寄存器](hevc-regs/README.md)（`VID-ENC-HEVC`）：HEVC Main 编码。
- [码率控制](rate-control/README.md)（`VID-ENC-RC`）：CBR、VBR、CQP 与低延迟；帧级 QP 与宏块级参数。
- [硬件 MFT](hmft/README.md)（`VID-ENC-HMFT`）：沿用 mesa 上游的 Media Foundation 编码前端；它经 D3D12 视频编码接口使用编码核。本小模块负责 ARM64 构建、随驱动包打包，以及查证没有优先级证书的硬件 MFT 能否被系统与应用选中。x86 版另列一行。
- [MFT 注册](registration/README.md)（`VID-ENC-REG`）：注册硬件 MFT、绑适配器、设 merit；打包。
- [JPEG 编码](jpeg/README.md)（`VID-ENC-JPEG`）：VEPU121 四核 JPEG 编码。
- [JPEG 编码的系统接入](jpeg-system/README.md)（`VID-ENC-JSYS`）：系统组件经标准途径使用 VEPU121。按系统文档，硬件 JPEG 编码属于相机栈：相机驱动在拍照口直接输出 JPEG，或相机厂商提供的硬件 JPEG 编码组件由拍照流程加载；它们调用本驱动的 JPEG 编码。
- [硬件 MJPEG 解码 MFT](mjpeg-mft/README.md)（`VID-ENC-MJMFT`）：注册硬件 MJPEG 解码 MFT，摄像头与采集卡的 MJPEG 流在 JPEG 解码单元上解码。
- [硬件 MFT 的 x86 版](mft-x86/README.md)（`VID-ENC-MARCH`）：x86 程序也能用硬件 MFT；依赖 D3D12 用户态驱动的 x86 版。
<!-- docs-tree:end -->
