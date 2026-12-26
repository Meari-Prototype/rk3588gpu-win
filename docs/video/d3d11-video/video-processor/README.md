---
id: VID-D11V-VP
title: 视频处理器
paths:
  - mesa:src/rockchip/vcore/VideoProcessorState.h
  - mesa:src/rockchip/vcore/VideoProcessorState_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoProcessor.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoProcessorBlt.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVp.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVp.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.cpp
---
# 视频处理器

把最多 8 路视频输入（NV12、P010、YUY2、AYUV 与五种 RGB）按颜色空间、缩放、旋转、镜像、平面 alpha 与 bob 去隔行合成到 6 种输出格式（NV12 与五种 RGB），在设备自己的 pipe 上下文上用前端自持的着色器绘制。

- 纯逻辑（格式表与能力、状态缺省值、颜色空间到 vl 枚举的对照、颜色管线、矩形与旋转镜像的换算、去隔行选场、四项滤镜并进颜色矩阵、alpha 填充的判定）在 `VideoProcessorState.h`，单测 `VideoProcessorState_test.cpp`。枚举器与能力查询、处理器对象与状态入口、输入输出视图、绘制与 pipe 状态还原都已接上（`VideoProcessor.cpp`、`VideoProcessorBlt.cpp`、公共绘制层 `VideoCoreVp.cpp`）。绘制支持 8 路叠层、旋转与镜像、平面 alpha 与四种输出 alpha 填充、按场取行的 bob 去隔行与 `OutputIndex` 选场、按色度采样位置取样、四项滤镜、2.0 版色彩空间之间的原色与传输特性换算（HLG 除外）、9 种输入与 6 种输出格式；NV12 输出与 RGB 输出一样支持多路与平面 alpha。开发板结果见 [RGA 与 IEP 的测试](../rga-iep/testing.md) 的 `hw-route` 切片（`vdecprobe -d3d11vp` 全部判据通过）。细节见 [视频处理器的设计](design.md) 与 [视频处理器参考](reference.md)。

## 职责

- 按内容描述建枚举器，按格式查输入输出支持，报设备能力、速率转换能力与滤镜范围。
- 建处理器对象，接收输出与每路输入的 `SetOutput*`、`SetStream*` 状态。
- 建输入输出视图，把输入资源的平面与层号记到视图上。
- 在绘制时按状态做颜色空间转换、缩放、旋转、镜像、平面 alpha 混合、bob 去隔行与多路合成，写到输出表面。

## 边界

- 解码与加密不归本模块：解码在 `VID-D11V-DEC`、`VID-D11V-SUB`，加密与认证通道在 `VID-D11V-CRYPT`。
- 格式的布局、映射与拷贝不归本模块：视频格式资源的平面、行距与总大小取 `VideoFormat.h`，本模块只按视图与状态取用。
- 10 位输出、RGA 与 IEP 的后处理不归本模块（`VID-D11V-B10`、`VID-D11V-RGA`）。
- 不报降噪、边缘增强、变形缩放、立体、亮度键、调色板、逆电视电影、帧率转换与 HDR 元数据；这些状态入口接收后只写原因，绘制时不起作用。

## 代码位置

- 纯逻辑：`src/rockchip/vcore/VideoProcessorState.h` 与同目录的 `VideoProcessorState_test.cpp`（视频前端公共层，D3D11、D3D9 与 D3D12 三侧共用。见 [视频前端公共层](../core/README.md)）。
- 入口：`VideoProcessor.cpp`（枚举器、能力、处理器对象与状态、视图）、`VideoProcessorBlt.cpp`（DDI 核对与换算）。
- 公共绘制层：`VideoCoreVp.h`、`VideoCoreVp.cpp`（分量视图、逐层准备、合成器、图层着色器与绘制，D3D9 的视频处理共用）；`VideoCore.h`、`VideoCore.cpp`（绘制前后的 pipe 状态保存与还原）。
- 绘制只用 `src/gallium/auxiliary/vl/` 的原色矩阵表（`vl_csc_get_primaries_matrix`），不用它的合成器。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 排障

`VideoProcessorBlt` 的每条拒绝原因只写前几行，之后按计数采样；`DestroyVideoDevice` 写一行合计 `video: VideoProcessorBlt totals …`。计数是 D3D11 一侧本进程各设备共用的一份（`VideoProcessorBlt.cpp` 的 `VideoCoreVpCounter`），建合成器时交给公共绘制层，绘制层的计数也记在这里；D3D9 的 DXVA2 视频处理与 DXVA-HD 每个处理对象另有一份，不计入这一行。合计行分三类：

- 从 `graphics` 到 `layer-shader` 是各种拒绝原因的次数：`graphics` 屏没有图形能力，`save` pipe 状态保存不了，`compositor` 合成器无法创建，`output-colorspace` 输出颜色空间不可用，`intermediate` NV12 输出的中间表面无法创建，`layer` 顶点或常量上传失败，`layer-shader` 图层着色器无法创建，其余按字段名对应输入与输出的核对。
- `not-applied-*` 是"收下但没有生效"的次数。
- 末尾的 `drawn-backgrounds`、`drawn-layers` 是实际发出的绘制：背景的次数与图层的趟数（NV12 输出另加亮度、色度两趟）。

先看合计行哪一项拒绝非 0，再找对应的 `REJECT` 行。拒绝都是 0 而输出不对时，看 `drawn-layers` 是否为 0，再看 `draw` 行。

每种（输入格式，输出格式，哪一趟，着色器）的组合第一次绘制时写一行 `video: VideoProcessorBlt draw …`：

| 字段 | 含义 |
|---|---|
| `stream`、`pass` | 流号；这一趟写到哪里：`rgb` 是 RGB 输出，`intermediate` 是 NV12 输出的中间表面 |
| `in-format`、`view` | 输入视图的 DXGI 格式与逻辑宽高 |
| `sample-extent` | 取样坐标的分母：第一个分量所在纹理这一级的宽高（解码表面上比 `view` 的行数多） |
| `y=` | 第一个分量的采样视图的 pipe 格式 |
| `out-format`、`target` | 输出视图的 DXGI 格式，这一趟绘制目标的宽高 |
| `shader` | 图层着色器的名字：逐行或按场取行，是否换算原色与传输特性 |
| `src`、`dst`、`clip` | 取样坐标的左、上、右、下；目标矩形；裁剪框（绘制目标的坐标） |
| `rotation`、`chroma-offset`、`alpha`、`pixel-alpha`、`pre-row0` | 旋转步数、色度偏移、平面 alpha、像素 alpha 是否乘进混合系数（1 或 0）、颜色管线第一段的第一行 |

| 现象 | 原因 | 处理 |
|---|---|---|
| 每次 `VideoProcessorBlt` 都回 `E_FAIL`（`0x80004005`），合计行 `compositor` 非 0，日志 `REJECT object=device field=compositor …` | 合成器的顶点着色器、背景着色器或某个状态对象无法创建，行里写缺的那一项 | 查屏对这一项的创建：panfrost 的日志里同一时刻的着色器编译错误 |
| 日志有 `REJECT object=input stream=<流号> field=fragment-shader value=NULL shader=<名字> …`，合计行 `layer-shader` 非 0，这一次回 `E_FAIL` | 这一路要的图层着色器无法创建，或缓存已满（行里的 `cached`） | 查屏对这个片元着色器的编译；着色器的写法见 `VideoCoreVp.cpp` 的 `VpCreateLayerShader` |
| 2.0 版色彩空间的输入或输出被拒，`reason=7` | 传输特性要换算而有一侧是 HLG（`GHLG`），本驱动不换算这一档 | 应用改用同一传输特性的两侧，或不经视频处理器换算 |
| NV12 输出回 `E_FAIL`，合计行 `intermediate` 非 0 | 与输出目标矩形同尺寸的 `R16G16B16A16_FLOAT` 中间表面无法创建 | 查显存是否不足；行里写宽高 |
| `VideoProcessorBlt` 回 `S_OK`、合计行各项为 0，输出表面没有变化或图形残缺 | 绘制没有到达硬件，或图元不对 | 在 `panfrost_draw_vbo` 记图元类型与顶点数，核对到硬件的是 4 个顶点的三角形扇 |
| 应用（例如浏览器）绑着几何着色器、外壳与域着色器、流输出目标，或采样掩码为 0 时调 `VideoProcessorBlt`，回 `S_OK` 而输出不对 | 这几项状态没有在保存之后解绑 | 核对 `VideoPipeStateSave` 是否返回成功；合计行 `save` 非 0 时是保存失败 |
| 隔行输入的输出整幅偏色、上下错位或只有一条条的横纹，逐行输入正常，日志没有 `REJECT` | 按场取行的参数（常量 9、10：场号、色度行数比、内容行数与纹理行数）不对 | 用探针的 `vp_deint_bob` 复现；取 `draw` 行核对 `view` 与 `sample-extent` 的高 |
| 日志有 `REJECT object=input view stream=<流号> field=texture-size value=0x0 …` | 输入视图的分量视图没有纹理，或纹理的宽高为 0，取样坐标没有分母 | 查建输入视图时的资源：`CreateVideoProcessorInputView` 的日志行给出格式与尺寸 |

## 本目录文件

- [design.md](design.md)：数据结构、状态归属、颜色空间与几何换算、绘制流程与设计选择。
- [reference.md](reference.md)：能力表、格式表、颜色空间对照表、矩形规则、状态缺省值与滤镜范围。
