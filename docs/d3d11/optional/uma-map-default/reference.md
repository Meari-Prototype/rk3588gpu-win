# 统一内存与默认资源映射 › 接口

本文写三处对外接口的取值、日志行与拒绝条件：能力类型 145，`CreateResource11` / `ResourceMap` 对带 CPU 访问标志的默认缓冲的处理，以及默认纹理的 `TextureLayout` 与 `pfnGetResourceLayout`。

## 能力类型 145

| 项 | 取值 |
|---|---|
| 枚举名 | `D3DWDDM2_0DDICAPS_MEMORY_ARCHITECTURE` `[SDK: um/d3d10umddi.h:7223]` |
| 类型号 | 145 |
| 结构 | `D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS`，两个 `BOOL` `[SDK: um/d3d10umddi.h:7386-7390]` |
| `UMA` | `TRUE`（1） |
| `CacheCoherent` | `FALSE`（0） |
| 何时回答 | 接口不低于 2.0（`Adapter.cpp` 的 `GetCaps` 判据，与 143、146～157 同一段） |
| `DataSize` 的处理 | 按 `DataSize / 4` 折算字数并夹到 2；为 0 或 3 时不写 |

运行时的询问条件：接口序号大于 7，或序号为 7 且构建号不小于 1，即接口报到 2.0 之后（运行时判据见 `design.md`/`ddi-2-x/`）。应用看到的是 `D3D11_FEATURE_DATA_D3D11_OPTIONS2::UnifiedMemoryArchitecture`。

## 建资源：带 CPU 访问标志的默认缓冲

### 运行时送的字段

| 字段 | 位置 | 取值 |
|---|---|---|
| `Usage` | `D3D11DDIARG_CREATERESOURCE::Usage` | `D3D10_DDI_USAGE_DEFAULT`（0） |
| `MapFlags` | 同上 | `D3D10_DDI_CPU_ACCESS_WRITE`（0x1）/ `READ`（0x2）/ 两位同时 |
| `BindFlags` | 同上 | 只允许 `D3D10_DDI_BIND_SHADER_RESOURCE`（0x8）与 `D3D10_DDI_BIND_UNORDERED_ACCESS`（0x100） |
| `MiscFlags` | 同上 | 0，或只含 `BUFFER_ALLOW_RAW_VIEWS`（0x20）与 `BUFFER_STRUCTURED`（0x40） |
| `ResourceDimension` | 同上 | `D3D10DDIRESOURCE_BUFFER`（1） |
| `SampleDesc.Count` | 同上 | 1 |

`MapFlags` 的类型是 `D3D10_DDI_CPU_ACCESS` `[SDK: um/d3d10umddi.h:2167、:316-322]`。`D3D11DDIARG_CREATERESOURCE` 的字段表见 `[SDK: um/d3d10umddi.h:2159-2190]`。

放行的两个 `MISC` 位：

| 位 | 值 | DDI 名 | API 名 |
|---|---|---|---|
| `BUFFER_ALLOW_RAW_VIEWS` | 0x20 | `D3D11_DDI_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS` `[SDK: um/d3d10umddi.h:380]` | `D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS` `[SDK: um/d3d11.h:1254]` |
| `BUFFER_STRUCTURED` | 0x40 | `D3D11_DDI_RESOURCE_MISC_BUFFER_STRUCTURED` `[SDK: um/d3d10umddi.h:381]` | `D3D11_RESOURCE_MISC_BUFFER_STRUCTURED` `[SDK: um/d3d11.h:1255]` |

放行范围取自 D3D11.3 功能规格 5.6.1.3：缓冲"can have MiscFlags BUFFER_ALLOW_RAW_VIEWS, BUFFER_STRUCTURED or nothing" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:4044]`。微软文档的 "Mappable default buffers" 一段写"不能带任何 `D3D11_RESOURCE_MISC_FLAG`" `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_feature_data_d3d11_options1]`，比运行库的实际放行范围窄；开发板上 Edge 的 D3D11 后端建缓冲时带 `0x20`，运行库把它交给了驱动。

### 拒绝条件与回错

| 条件 | 回错 | 日志里的原因 |
|---|---|---|
| 不是缓冲 | `E_OUTOFMEMORY` | `not a buffer (default textures are judged by TextureLayoutVerdictFor)` |
| `MiscFlags` 含 `0x20` / `0x40` 以外的位 | `E_OUTOFMEMORY` | `MiscFlags other than BUFFER_ALLOW_RAW_VIEWS / BUFFER_STRUCTURED cannot be used with CPU access on a default buffer` |
| 绑定位含 `SHADER_RESOURCE` / `UNORDERED_ACCESS` 以外的位 | `E_OUTOFMEMORY` | `BindFlags other than SHADER_RESOURCE / UNORDERED_ACCESS cannot be used with CPU access on a default buffer` |
| 多重采样 | `E_OUTOFMEMORY` | `a mappable default buffer must be single-sampled` |

回 `E_OUTOFMEMORY` 而不是 `E_INVALIDARG`：建资源入口只报这一个码（运行时把别的码当致命错误，口径同未映射格式与共享路径）。判定为"不是这一类资源"（`MapFlags` 没有 CPU 访问位，或 `Usage` 不是 `DEFAULT`）时不进这张表，照原路径建。默认纹理不经过这张表，见下一节。

### 日志行

拒绝时写一行，前 8 条全打、之后每 256 条一条带累计数（同共享路径的限频口径）：

```
CreateResource11 #<序号>: mappable default resource rejected: Usage=<值> BindFlags=0x<值> MiscFlags=0x<值> MapFlags=0x<值> dim=<值> samples=<值> hResource=<指针>: <原因>
```

## 建资源：默认纹理的 `TextureLayout`

### 字段与取值

| 项 | 取值 |
|---|---|
| 字段 | `D3D11DDIARG_CREATERESOURCE::TextureLayout` `[SDK: um/d3d10umddi.h:2187]` |
| 类型 | `D3DWDDM2_0DDI_TEXTURE_LAYOUT` `[SDK: um/d3d10umddi.h:2150-2156]` |
| 何时存在 | 接口不低于 2.0（结构里的版本宏 `[SDK: um/d3d10umddi.h:2186-2188]`）；低接口下不读 |
| 读它的入口 | `CreateResource11Wddm2_0`（2.0、2.1、2.2、2.6 四张表的 `pfnCreateResource`） |
| 不读它的入口 | `CreateResource11`（11.x 表）、`CreateResource`（10.x 表） |

| `TextureLayout` | 值 | 处理 |
|---|---|---|
| `D3DWDDM2_0DDI_TL_UNDEFINED` | 0 | 不带 CPU 访问位时照原路径；带 CPU 访问位时照原路径，映射走 panfrost 的暂存副本 |
| `D3DWDDM2_0DDI_TL_ROW_MAJOR` | 1 | 建线性布局（`DRM_FORMAT_MOD_LINEAR`） |
| `D3DWDDM2_0DDI_TL_STANDARD_SWIZZLE_64K_TILE` | 3 | 回 `E_OUTOFMEMORY` 并写原因（类型 156 回全 0，不报这一档） |
| `D3DWDDM2_0DDI_TL_DEVICE_DEPENDENT_SWIZZLE_0` 起 | 0x100 起 | 同上 |
| 表外值 | 其余 | 同上 |

### 带 CPU 访问标志时的限制

电脑实测（WARP 参照，`opt_map_tex`）：带 CPU 访问标志的默认纹理只有 `BindFlags=0` 能建，任一绑定标志都回 `0x80070057`（`E_INVALIDARG`，运行时在 API 层拒绝，驱动收不到）。探针因此经一份不带 CPU 访问的副本采样，见[探针 › `opt_map_tex`](../../validation/probe-fl/reference.md#opt_map_tex%20的数据与输出行)。

驱动侧仍按同一口径作最后一道检查：带 CPU 访问标志的默认纹理只收不带绑定标志、不带 `MISC` 位、单采样的请求，其余回 `E_OUTOFMEMORY` 并写原因。

### 拒绝条件与回错

| 条件 | 回错 | 日志里的原因 |
|---|---|---|
| 标准 64 KiB 交错、设备相关布局或表外值 | `E_OUTOFMEMORY` | `TextureLayout is a standard 64 KiB swizzle or a device-dependent layout (type 156 reports none)` |
| 带 CPU 访问位且 `MiscFlags` 非 0 | `E_OUTOFMEMORY` | `MiscFlags cannot be used with CPU access on a default texture` |
| 带 CPU 访问位且 `BindFlags` 非 0 | `E_OUTOFMEMORY` | `BindFlags cannot be used with CPU access on a default texture (the runtime rejects it with E_INVALIDARG)` |
| 带 CPU 访问位且多重采样 | `E_OUTOFMEMORY` | `a mappable default texture must be single-sampled` |

判定次序：接口与维度、布局、`MISC`、绑定、采样数。建出线性布局时另写一行：

```
CreateResource #<序号>: row-major default texture built with a linear layout: <格式> <宽>x<高> mips <级数> array <层数> samples <采样数> hResource=<指针>
```

拒绝时写一行（限频口径同上）：

```
CreateResource #<序号>: default texture layout rejected: TextureLayout=<值> Usage=<值> BindFlags=0x<值> MiscFlags=0x<值> MapFlags=0x<值> dim=<值> samples=<值> hResource=<指针>: <原因>
```

## `pfnGetResourceLayout`

| 项 | 取值 |
|---|---|
| 签名 | `PFND3DWDDM2_0DDI_GETRESOURCELAYOUT` `[SDK: um/d3d10umddi.h:5406-5412]` |
| 出参 `pAllocation` | 资源上记的 KMT 分配句柄；共享路线有，设备分配的资源为 0 |
| 出参 `pTextureLayout` | 线性资源报 `ROW_MAJOR`（1），其余报 `UNDEFINED`（0） |
| 出参 `pMipLevelSwizzleTransition` | 恒 0（不支持标准交错） |
| 出参 `pSubresourceLayouts` | 线性资源逐子资源填 `BaseOffset`、`RowPitch`、`DepthPitch`；其余全 0 |

子资源号 = 层 × 级数 + 级。三个值的来源：

- `RowPitch`：该级的 `PIPE_RESOURCE_PARAM_STRIDE`（panfrost 的 `pan_image_get_wsi_row_pitch`）；
- `BaseOffset`：该级的 `PIPE_RESOURCE_PARAM_OFFSET` 加上层 × 层步长；层步长是整条 mip 链的大小向上取 64 字节（`pan_layout.c` 的 `array_stride_B`）；
- `DepthPitch`：行距 × 该级的高（2D 的整级大小、3D 的 Z 步长）。

每次调用写一行：

```
GetResourceLayout #<序号>: object=<指针> hAllocation=0x<值> TextureLayout=<值> modifier=0x<值> SubresourceCount=<值> mips=<值>: <linear layout reported (row-major) | no D3D layout (undefined; panfrost private layout)>
```

## 映射

映射仍走 `ResourceMap`，没有新增入口，也没有改它的行为。次序由 gallium 的映射入口负责：panfrost 的 `panfrost_ptr_map` 按 BO 等（`panfrost_flush_writer` 加 `panfrost_bo_wait`），资源解绑之后也等得到。`DONOTWAIT` 时不阻塞，交给驱动的映射自己报忙（`DXGI_DDI_ERR_WASSTILLDRAWING`）。线性纹理直接映射 BO；平铺与压缩布局的纹理走 panfrost 的暂存副本。

`DYNAMIC` / `STAGING` 资源与改前的映射路径、日志逐行相同。

## 已知限制

- 带 CPU 访问标志的默认纹理只支持不带绑定标志的请求。这是运行时的限制（电脑实测），应用要采样或当 UAV 用时先拷到一份普通资源。
- 标准 64 KiB 交错与设备相关布局不支持：能力类型 156 回全 0，运行时不会送这两种取值。
- `pfnGetResourceLayout` 对设备分配的资源回分配句柄 0。运行时只在共享句柄的元数据里用这个句柄，设备分配的资源不经过那条路。
- 软件屏（llvmpipe）上，计算着色器的写落到资源上，但 `Map(READ)` 看不到这次写；加栅栏无效，确切原因未定，上板判。开发板上的 panfrost 屏不受影响（按 BO 等）。
