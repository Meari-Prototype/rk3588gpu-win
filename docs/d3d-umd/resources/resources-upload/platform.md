# 资源与上传的平台规则

本文件只写属于资源与上传的硬件与系统行为。几个模块共用的外部事实写在 `docs/external/`。

## D3D 运行时的规则

| 规则 | 条件 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 丢弃映射的内容未定义 | 应用用 `D3D10_DDI_MAP_WRITE_DISCARD` 映射 | 驱动可以不保留旧内容，可以换掉背后的分配 | `[SDK: um/d3d10umddi.h:409-416][网页: learn D3D11_MAP]` |
| 不覆盖映射只写新内容 | 应用用 `D3D10_DDI_MAP_WRITE_NOOVERWRITE` | 不必等旧内容被读完，不必同步 | `[SDK: um/d3d10umddi.h:409-416][网页: learn D3D11_MAP]` |
| 不阻塞映射要报告"还在画" | 带 `D3D10_DDI_MAP_FLAG_DONOTWAIT`，资源还在被用 | 经 `pfnSetErrorCb` 报 `DXGI_DDI_ERR_WASSTILLDRAWING`，不给指针 | `[SDK: um/d3d10umddi.h:418-421][网页: learn PFND3D10DDI_RESOURCEMAP]` |
| 上传的行距由调用方给 | `UpdateSubresource` 的 `RowPitch`、`DepthPitch` | 按调用方给的行距复制，行距可以大于一行内容的字节数 | `[SDK: um/d3d10umddi.h:1481-1482]` |
| 整资源拷贝要求两边同型 | `CopyResource` | 运行时保证源与目标的目标类型、尺寸、级数、层数、格式兼容；驱动可以断言 | `[网页: learn ID3D11DeviceContext::CopyResource]` |
| 解析只对多重采样源 | `ResolveSubresource` | 源是多采样、目标是单采样、尺寸相同；整数格式不许解析 | `[网页: learn ID3D11DeviceContext::ResolveSubresource]` |
| 映射与去映射成对 | 同一个子资源 | 运行时保证先 `Map` 后 `Unmap`，不重复映射 | — |
| `ResourceIsStagingBusy` 的调用时机 | 应用要读回 staging 资源 | 运行时可能先向它查询再决定要不要映射。文档没写这条次序 | `[推断]` |

- 缓冲的格式：D3D 的缓冲没有格式，建资源时 `Format` 为 `DXGI_FORMAT_UNKNOWN`。
- 丢弃映射在板上没有触发换 BO 的证据：应用一般用 `NOOVERWRITE` 写动态缓冲，`DISCARD` 多在 `UpdateSubresource` 内部 `[推断]`。

## Mali 与 panfrost 的行为

| 事实 | 后果 | 依据 |
|---|---|---|
| AFBC 的超块是 16x16 像素，另有 YTR 与稀疏位 | 压缩布局对 CPU 不透明，映射要经暂存纹理与 blit | `[参考: src/panfrost/lib/pan_afbc.h:156-171]`，选择见 `panfrost_should_afbc` |
| 16x16 U-interleaved 平铺按块重排（`panfrost_should_tile`） | 映射要给一块线性的暂存副本，去映射时再平铺回去，每次映射多一次整块复制 | — |
| 线性布局的偏移按级与层算 | 只有线性资源能把 CPU 指针直接交给应用 | — |
| 建 BO 时不建常驻 CPU 映射（`panfrost_resource_create`） | 第一次映射才向内核要指针（`panfrost_ptr_map`） | — |

- 32 位 UNORM 当不了渲染目标与采样视图，依据见[格式能力的平台规则](../formats/platform.md)的"Mali-G610 的硬件事实"一节。
- 显存与系统内存的关系、`Lock2` 与 `Unlock2` 的语义见[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）。
- 采样数与格式的组合上限由色 tile buffer 的大小定，见[格式能力](../formats/README.md)（`D3D-RES-FMT`）。
