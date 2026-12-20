---
id: VID-D9V
title: D3D9 视频
paths: []
---
# D3D9 视频

D3D9 的视频路径：DXVA2 解码用 D3D9 设备函数表，视频处理与 DXVA-HD 供增强型视频渲染器。共用数据：与 D3D11 视频共用解码寄存器库、视频节点与解码输出格式。边界：D3D9 的其余接口归 D3D9 用户态驱动。适配器层读视频状态（`0xE08`）与两个专利开关，视频类能力类型走进视频分流；解码组的八个能力类型按与 D3D11 一侧同一份 profile 表、同一套开关与同一个节点门槛回答（GUID、解码目标格式、压缩缓冲与解码配置，见[解码能力与格式](decode/reference.md)），视频处理的九类按驱动级常量回答（设备 GUID、输出与子流格式、能力、ProcAmp 与滤镜范围，见[视频处理能力与格式](video-process/reference.md)），扩展设备的 GUID 数为 0；DXVA-HD 六类按驱动级常量回答（设备能力、输入与输出格式、两个处理器、0 项自定帧率、四个 ProcAmp 滤镜的范围，见[视频处理能力与格式](video-process/reference.md)第 11 节），`Caps3` 置 `D3DCAPS3_DXVAHD`；格式表已报 NV12、P010、YUY2、AYUV 四种视频格式（见[d3d9 能力与格式表](../../d3d9/loading/caps/README.md#视频类类型与视频格式)）。解码的 7 个函数表成员已接上有实现（[解码设备与帧](decode/design.md)），H.264、HEVC、VP9 与 AV1 Main 四种格式都已接通：AV1 在节点 2 上解码、由后处理器直出 8 位或 10 位，HEVC 与 VP9 的 10 位目标由 3D 上下文把紧凑区转成 P010；视频处理的 6 个函数表成员已接上有实现（[视频处理设备与绘制](video-process/design.md)），绘制最多 8 路（主流加 7 个子流），bob 设备按场取行；DXVA-HD 的 7 个函数表成员也已接上有实现，`Caps3` 置位后按保存的 blt 状态与流状态绘制。

## 下级模块

<!-- docs-tree:begin -->
- [DXVA2 解码](decode/README.md)（`VID-D9V-DEC`）：D3D9 设备函数表的解码项与视频类能力查询。
- [DXVA2 视频处理与 DXVA-HD](video-process/README.md)（`VID-D9V-VP`）：增强型视频渲染器用的视频处理与 DXVA-HD 设备。
<!-- docs-tree:end -->
