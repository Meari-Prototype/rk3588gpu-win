---
id: VID-D12V
title: D3D12 视频
paths: []
---
# D3D12 视频

D3D12 视频只有一个可选函数表，调用本大模块的解码寄存器库与视频节点。前提是 D3D12 驱动已经能建图形设备。共用数据与 D3D11 视频接口相同：解码格式、参考表面与视频节点。边界：D3D9 与 D3D11 的接口归各自的模块。视频能力查询与五张视频函数表的结构、成员名单、桩与填表入口已就位：设备视频表的 `pfnGetCaps` 回答 56 类能力，编码器堆与一帧不透明元数据的布局也定下。编码已实现：设备视频表的编码器与编码器堆、`EncodeFrame` 与 `ResolveEncoderOutputMetadata`、码率控制，见[视频编码](encoder/README.md)。解码已实现：解码器与解码器堆、解码列表的 `DecodeFrame`（录制与在延后段里执行一帧，H.264、HEVC、VP9、AV1），见[视频解码](decoder/README.md)。视频处理已实现：处理器对象与处理列表的 `ProcessFrame` 按 PanVK 的内部计算着色器录制颜色、缩放、旋转、镜像、alpha 填充与 bob 去隔行，见[视频处理](video-processor/README.md)。辅助命令已实现：三类视频列表的时间戳、`WriteBufferImmediate`、查询与谓词，解码列表的视频解码统计查询，见[视频辅助命令](aux-commands/README.md)。三个"已实现"常量都已是 1，三类视频都已实现；不设实验开关 `RK_D3D12_VIDEO_CAPS` 时，VIDEO 扩展特性按能力报出，有能力的类在缺省配置下即可见，扩展特性表报 VIDEO 与着色器缓存两行。实验开关 `RK_D3D12_VIDEO_CAPS=1` 只顶替三个常量、不改能力门槛，供上板读能力与运行时的调用次序。NV12 与 P010 已进 D3D12 资源模型：纹理建成两个平面的线性多平面图像，平面视图与平面拷贝可用，格式支持报视频位，解码与编码的只供参考资源可以建出，见[视频资源](resources/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [D3D12 视频接口](ddi/README.md)（`VID-D12V-DDI`）：D3D12 视频的可选函数表，调用本大模块的寄存器库与视频节点。
- [视频资源](resources/README.md)（`VID-D12V-RES`）：NV12 与 P010 进 D3D12 资源模型：两个平面的线性多平面图像、平面视图与平面拷贝、格式支持的视频位、堆的 32 位视频映射。
- [视频队列与执行](queue/README.md)（`VID-D12V-QUE`）：三类视频队列与上下文组、三种视频命令列表、执行器与伴随队列接力、延后段（工作线程、影子上下文、三条栅栏）。
- [视频解码（H.264、HEVC、VP9、AV1）](decoder/README.md)（`VID-D12V-DEC`）：解码器与解码器堆，`DecodeFrame` 的录制与在延后段里执行（H.264、HEVC、VP9、AV1），10 位参考面的转换，结果码。
- [视频处理](video-processor/README.md)（`VID-D12V-VP`）：处理器对象与 `ProcessFrame`：用 PanVK 的内部计算着色器做颜色、缩放、alpha 与 bob 去隔行；RGA3、IEP2 的分流接入点。
- [视频编码](encoder/README.md)（`VID-D12V-ENC`）：编码器与编码器堆，`EncodeFrame` 在延后段里写表与提交，码率控制，不透明元数据与 `ResolveEncoderOutputMetadata`。
- [视频辅助命令](aux-commands/README.md)（`VID-D12V-AUX`）：三类视频列表的查询、时间戳与 `WriteBufferImmediate`、视频解码统计查询堆、谓词。
- [旧格式与 JPEG 解码](legacy/README.md)（`VID-D12V-LEGCY`）：D3D12 视频的 MPEG-1/2、MPEG-4 Part 2、VP8、MJPEG 与 JPEG 解码。
- [解码直方图与解码时转换](histogram/README.md)（`VID-D12V-HIST`）：解码直方图与解码时格式转换的能力查询与执行；解码单元不出直方图、不缩放，在 GPU 上做。
- [视频处理查找表](lut/README.md)（`VID-D12V-LUT`）：视频处理的一维、三维查找表，在 GPU 着色器上执行。
- [编码扩展](encode-ext/README.md)（`VID-D12V-ENCX`）：QP 图（ROI）、子区域通知、统计元数据、可读重建帧。
- [运动估计](motion-estimation/README.md)（`VID-D12V-ME`）：D3D12 视频运动估计：没有查到 VEPU580 单独输出运动矢量的用法。
<!-- docs-tree:end -->
