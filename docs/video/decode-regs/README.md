---
id: VID-REG
title: 解码寄存器库
paths: []
---
# 解码寄存器库

公共层给出写表构造、缓冲布局与寄存器定义；各格式小模块把 DXVA 结构换成对应解码单元的寄存器。共用数据：公共层的写表与缓冲布局是各格式共用的。H.264、HEVC、VP9、AV1、旧格式与 JPEG 各自只写本格式的寄存器和导入表。边界：提交与节点归[视频引擎与调度](../engine/README.md)；对外接口与格式能力归[D3D11 视频接口](../d3d11-video/README.md)。公共层、H.264、HEVC、VP9 与 AV1 已实现并有主机单测，寄存器库编进 mesa 供探针与 D3D 用户态驱动调用；旧格式（VDPU121）与 JPEG（rkjpegd）的寄存器定义、原生布局与寄存器映像也已实现并有主机单测，格式入口经 D3D11 与 D3D9 接线（JPEG 只走 D3D11 一侧）。各格式的能力见 [D3D11 视频接口](../d3d11-video/README.md)，上板记录见各自 testing.md。VP9 的入口是 mesa 的 `vcodec_vp9_build`：每帧一次，把图像参数、一项片控制与一帧码流换成五段写表与差分概率表（见 [vp9/design.md](vp9/design.md) 的"写表流程"）；HEVC 的入口是 `vcodec_hevc_build`，每帧一次，把图像参数、量化矩阵、片表与一帧片段换成五段写表与私有表三段（见 [hevc/reference.md](hevc/reference.md) 第 9 节）；AV1 的入口是 `vcodec_av1_build_ex`，每帧一次，把图像参数、tile 表、一帧 tile 数据与表面表换成 VDPU981 的 218 条写表与辅助缓冲（见 [av1/reference.md](av1/reference.md) 第 13 节）。

## 下级模块

<!-- docs-tree:begin -->
- [公共层](common/README.md)（`VID-REG-COM`）：写表构造、缓冲布局与对齐规则、VDPU381 寄存器定义。
- [H.264](h264/README.md)（`VID-REG-H264`）：DXVA 结构换成 VDPU381 寄存器：参数集、POC 与参考表、缩放表，场与 MBAFF。
- [HEVC](hevc/README.md)（`VID-REG-HEVC`）：Main 与 Main10；硬件参考集模式，按片头补写参考集表；tile 与 WPP。
- [VP9](vp9/README.md)（`VID-REG-VP9`）：profile 0 与 2；概率表与段图；压缩头在 CPU 上解析，帧后概率自适应由硬件完成。
- [AV1](av1/README.md)（`VID-REG-AV1`）：VDPU981 寄存器、每参考帧的 CDF、胶片颗粒、后处理器输出。
- [旧格式](legacy/README.md)（`VID-REG-LEGCY`）：VDPU121：MPEG-1/2、MPEG-4 Part 2、VP8。
- [JPEG](jpeg/README.md)（`VID-REG-JPEG`）：rkjpegd 解 MJPEG 4:2:0、4:2:2、4:4:4。
<!-- docs-tree:end -->
