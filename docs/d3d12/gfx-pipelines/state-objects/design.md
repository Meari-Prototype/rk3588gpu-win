# 状态对象的设计

上级：[状态对象](README.md)。接口、日志行与计数见 [reference.md](reference.md)。

本模块管三组共九个设备核心表项：混合、深度模板与光栅化各三项（算私有内存大小、建立、销毁）。参数结构的版本按 DDI 的设备核心表 0109 取：混合是 0010，深度模板是 0095，光栅化是 0102 [SDK: um/d3d12umddi.h:13461-13471]。三种对象走同一份代码，差别只在描述结构、合法性规则与建成行的字段。

开发板实测（`RK_D3D12_LEVEL=11_0` 建设备）：运行时建内部图形管线时依次调用这六个建立与大小入口，全部落在通用桩上，描述取值没有记下。因此本模块的建成行负责把取值记进下一包日志；单测的缺省描述按 SDK 头的 `D3D12_DEFAULT` 取值构造，属按 SDK 头设想的值，开发板上待记。

## 为什么只复制描述

运行时的次序是：建三种状态对象 → 建图形管线状态 → 建完之后立即销毁着色器对象与状态对象。三种描述要等到图形管线状态建立时才翻译，那时运行时给的描述缓冲可能已经释放。因此建立对象时把整份描述复制进对象，对象不保存运行时的描述指针。

这样有两点后果：

- 翻译模块与图形管线状态按查询函数取对象里的副本，不读运行时的描述缓冲。对象销毁之后副本里面的数据随对象失效，管线状态在建立时就要取出它需要的状态。
- 三种对象不建后端对象，也不引用 PanVK 的设备对象。销毁只按建成标记减计数。代价：图形管线状态每次建立都要重新翻译一次，管线缓存归 `D12-CACH`。

## 三种对象的私有内存与内容

运行时按 `pfnCalcPrivate*Size` 的返回值分配私有内存，随后的建立入口在这块内存里就地构造对象。两处用同一个大小，与描述的内容无关。

| 对象 | 内容 | 大小 |
|---|---|---|
| 混合状态 | 对象头（建成标记与设备对象指针）加 `D3D12DDI_BLEND_DESC_0010` | `sizeof(struct d3d12_blend_state)` |
| 深度模板状态 | 对象头加 `D3D12DDI_DEPTH_STENCIL_DESC_0095` | `sizeof(struct d3d12_depth_stencil_state)` |
| 光栅化状态 | 对象头加 `D3D12DDI_RASTERIZER_DESC_0102` | `sizeof(struct d3d12_rasterizer_state)` |

对象头是两个字段：32 位建成标记与设备对象指针。描述副本的起点是 `sizeof(struct state_object_header)`（16 字节），三个结构里 `desc` 的偏移在编译期核对该值。运行时给的私有内存按 16 字节对齐，描述副本里 8 字节字段因此按对齐读。

对象头里记下：

| 字段 | 来源 | 用途 |
|---|---|---|
| 建成标记 | 常量 `0x444E4C42`（混合）、`0x53545344`（深度模板）、`0x54534152`（光栅化） | 销毁时判断对象是否建成过 |
| 设备对象指针 | `hDevice` | 销毁时找到对应的存活计数 |
| 描述副本 | 参数结构整份复制，含 `LibraryReference` | 翻译模块与图形管线状态的输入 |

描述副本里含 `LibraryReference`，原值随副本保存；图形管线状态在取到四种对象（三种状态对象与输入布局）之后判它，非空时回 `E_NOTIMPL`（管线库没有实现）。对象不引用运行时描述里的任何指针；描述结构的字段都是值与句柄，没有指向别的运行时缓冲的指针。

## 建立入口不校验字段

建立入口只复制描述，不按枚举值域校验字段，也不判库引用。字段的取值规则只在三个翻译模块里（[混合](../blend/design.md)、[深度模板](../depth-stencil/design.md)、[光栅化](../rasterizer/design.md)），建图形管线状态时只判被使用的字段。原因：

- 开发板实测，运行时对经 `pfnSetErrorCb` 报告的错误以 `0x887A0020` 移除设备 （[D3D 运行时](../../../external/d3d-runtime/README.md)）；建状态对象时的任何拒绝都使设备被移除。
- 建状态对象时还不知道这份描述会被怎样使用：独立混合的未用槽、关着的深度或模板里常是 0 或表外值，只有建图形管线状态时才知道哪些字段被使用。
- vkd3d-proton 建这三种状态同样只保存描述，翻译与取舍在建管线状态时做 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3937-3968, 4082-4108]。

## 拒绝与返回码

两个大小入口只回对象的字节数，不看描述。建立入口只拒绝没法复制的调用，写出原因并经核心层回调 `pfnSetErrorCb(hRTDevice, hr)` 把错误交给运行时：

| 条件 | 返回给运行时的码 |
|---|---|
| 描述为空 | `E_INVALIDARG` |
| 对象句柄为空 | `E_INVALIDARG` |
| 设备句柄为空 | 只写日志，没有回调可调 |

报告错误的函数 `d3d12_state_object_report_error`（`d3d12_state_objects.h`）由三种状态对象与输入布局共用：核心层回调不在时只写一行（入口名、设备与错误码）。

私有内存的清零在拒绝检查之后：拒绝的调用不写运行时的私有内存。运行时若在失败的建立路径上仍调用销毁入口，对象头里的建成标记不是常量，销毁只写一行原因，不改计数。

## 建成行

混合的八个渲染目标逐项写一行。全部字段写进一行会超过日志的单行预算，行会被截断，末尾的渲染目标因此丢字段。建成行是一组行：

```
pfnCreateBlendState: blend state <地址> created: AlphaToCoverageEnable=<值>, IndependentBlendEnable=<值>, render targets=<项数>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>
pfnCreateBlendState: blend state <地址>: RT[<序号>]: BlendEnable=<值>, LogicOpEnable=<值>, SrcBlend=<值>, DestBlend=<值>, BlendOp=<值>, SrcBlendAlpha=<值>, DestBlendAlpha=<值>, BlendOpAlpha=<值>, LogicOp=<值>, WriteMask=0x<两位十六进制>
pfnCreateBlendState: blend state <地址>: RT[1..7] are not used, IndependentBlendEnable=0 reuses the first render target entry
```

第一行每个对象一行，其后八个渲染目标各一行。第三条只在独立混合为 0 时写；那时其余七项的取值不被使用，但照样写出，供开发板上核对运行时给的值。

深度模板与光栅化各写一行：

```
pfnCreateDepthStencilState: depth stencil state <地址> created: DepthEnable=<值>, DepthWriteMask=<值>, DepthFunc=<值>, StencilEnable=<值>, FrontEnable=<值>, BackEnable=<值>, FrontFaceStencilReadMask=0x<值>, FrontFaceStencilWriteMask=0x<值>, BackFaceStencilReadMask=0x<值>, BackFaceStencilWriteMask=0x<值>, FrontFace: StencilFailOp=<值>, StencilDepthFailOp=<值>, StencilPassOp=<值>, StencilFunc=<值>, BackFace: StencilFailOp=<值>, StencilDepthFailOp=<值>, StencilPassOp=<值>, StencilFunc=<值>, DepthBoundsTestEnable=<值>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>
pfnCreateRasterizerState: rasterizer state <地址> created: FillMode=<值>, CullMode=<值>, FrontCounterClockwise=<值>, DepthBias=<值>, DepthBiasClamp=<值>, SlopeScaledDepthBias=<值>, DepthClipEnable=<值>, ScissorEnable=<值>, LineRasterizationMode=<值>, ForcedSampleCount=<值>, ConservativeRasterizationMode=<值>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>
```

三行末尾都写 `LibraryReference` 的两项，是运行时给的原值；非空时由图形管线状态拒绝。

三个浮点项按 `%.9g` 写出，float 的取值可以原样读回。描述只进建成行与对象副本，不进别的日志。

## 计数

建立成功时把设备对象的对应计数加一，销毁时按建成标记减一。设备对象按八类对象记未释放计数：原有的五类（分配、上下文、同步对象、着色器、管线状态）与混合、深度模板、光栅化三项。`pfnDestroyDevice` 的未释放行只写原有五项，文字不变；三项经 `d3d12_device_live_objects` 可查。计数只用于日志与查询，不参与返回码。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三种对象走同一份代码 | 三组入口的差别只有描述结构与建成行字段；共用一套拒绝、计数与销毁 | 三组各自复制一份建立与销毁 | 三组原型形状相同 |
| 只复制描述、不建后端对象 | 运行时的描述缓冲在管线状态建立前可能释放，后端对象要到翻译时才有内容 | 建立时翻译成 Vulkan 状态并保存 | 运行时先建状态对象、后建管线状态 |
| 私有内存与描述内容无关 | `pfnCalcPrivate*Size` 在建立之前调用，大小必须能先回答 | 按字段内容算大小 | 三种描述都是定长结构 |
| 大小入口只回字节数 | 大小只取决于对象类型 | 对描述不合法的返回 0 | — |
| 只复制描述，规则在建管线状态时判 | 运行时对建立入口报告的错误移除设备；建立时还不知道哪些字段被使用 | 描述按 DDI 枚举值域逐项校验 | 开发板实测；vkd3d-proton 的做法 |
| 混合建成行分多行写 | 八个渲染目标写成一行超过日志的单行预算 | 写一行并让末尾截断 | 日志模块的单行上限 |
| 库引用留到建图形管线状态时回 `E_NOTIMPL` | 参数形式没有错，缺的是管线库；建立时拒绝同样移除设备 | 建立入口拒绝 | — |
| 对象头写建成标记 | 运行时可能在失败路径上销毁未建成的对象 | 不检查，直接读字段 | — |
| 三项计数不进设备销毁行 | 原有五项的日志行文字保持不变，旧的日志判据不受影响 | 把八项都写进那一行 | 既有日志判据 |
