---
id: D12-TEX
title: 纹理与格式
paths: []
---
# 纹理与格式

格式表决定 DXGI 格式到 Mali 格式的对应、格式族与格式能力。纹理资源与布局决定资源、子资源与放置对齐：提交与放置的一维、二维、三维、立方、数组、mip 链与多重采样纹理建在 D3D12 堆的内存上，设备回答堆层级 2。多重采样、放置与别名、图像互通与 CPU 访问纹理覆盖纹理的资源侧。

共用数据：布局决定屏障与拷贝的合法状态，与[渲染目标与渲染通道](../render-targets/README.md)和[绘制、拷贝与 Bundle](../draw/README.md)共用。图像互通把纹理包成 PanVK 图像，供绑定与绘制使用。纹理视图给出 SRV、UAV 与 RTV、DSV 的 CPU 侧描述；采样器把动态采样器写进采样器堆的记录，并给出静态采样器的编码。纹理与采样器在着色器里的降低与放置归 `D12-GSH-LOWER`。

边界：缓冲资源归[内存与缓冲资源](../memory/README.md)；平铺与保留纹理归[平铺与保留资源](../tiled/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [格式表](formats/README.md)（`D12-TEX-FMT`）：DXGI 格式到 Mali 格式、格式能力查询、多重采样质量。
- [纹理资源](texture-resources/README.md)（`D12-TEX-TRES`）：各维纹理与数组的资源与放置对齐；超大资源按单资源上限拒绝。
- [纹理布局](layouts/README.md)（`D12-TEX-LAYT`）：选 u-interleaved 或 AFBC；行主序布局与子资源信息。
- [多重采样资源](msaa/README.md)（`D12-TEX-MSAA`）：2、4、8、16 倍多重采样资源与 D3D 标准采样位置。
- [放置与别名](placed-aliasing/README.md)（`D12-TEX-ALIAS`）：堆层级 2 混放、别名与首次使用前的初始化。
- [图像互通](image-interop/README.md)（`D12-TEX-INTOP`）：按给定布局与地址把 D3D12 纹理包成 PanVK 图像。
- [纹理视图](texture-views/README.md)（`D12-TEX-TVIEW`）：纹理的 SRV、UAV 与 RTV、DSV 的 CPU 侧描述。
- [采样器](samplers/README.md)（`D12-TEX-SAMP`）：过滤、比较、最小最大、各向异性、边框色与静态采样器。
- [CPU 访问纹理](texture-cpu-access/README.md)（`D12-TEX-TCPU`）：自定义堆上纹理的映射与子资源读写。
- [紧密放置对齐](tight-alignment/README.md)（`D12-TEX-TALN`）：紧密放置对齐：放置资源按实际大小对齐。
- [可转换格式列表](relaxed-cast/README.md)（`D12-TEX-CAST`）：RelaxedFormatCastingSupported 与建资源时给出的可转换格式表；AFBC 与 u-interleaved 下的允许范围。
<!-- docs-tree:end -->
