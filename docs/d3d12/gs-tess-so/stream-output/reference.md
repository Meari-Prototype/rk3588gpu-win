# 流输出的接口

上级：[流输出](README.md)。步骤与理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 设备核心表的两个入口

两个入口在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h` 里声明，实现与其余建着色器入口共用一份代码（`d3d12_shader.c`），装表在 `d3d12_pipeline_area.c`。

| 设备核心表项 | 实现 | 接受的字节码 |
|---|---|---|
| `pfnCalcPrivateGeometryShaderWithStreamOutput` | `d3d12_shader_calc_private_stream_output_size` | 顶点 1、几何 2、域 4 或空 |
| `pfnCreateGeometryShaderWithStreamOutput` | `d3d12_shader_create_stream_output` | 顶点 1、几何 2、域 4 或空 |

- 两者的参数结构是 `D3D12DDIARG_CREATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026`：一份 `CreateShader` 加声明表、`NumEntries`、步长数组、`NumStrides` 与 `RasterizedStream`。
- 私有内存比同字节码的普通着色器多一段流输出段：段头（标记、声明条数、步长条数、四个步长、`RasterizedStream`）与声明副本。段头按 8 字节对齐（大小函数与偏移函数共用同一算法），签名条目区之后补齐到 8 的倍数。
- 只复制、不校验：声明与步长在建立管线状态时判。指针为空而条数不为 0 时写一行原因、按 0 条记；步长指针为空而条数不为 0 时同样记 0。
- 带流输出的入口收域字节码时，运行时的签名联合体给的是细分的三组，按程序头种类取签名组。
- 空字节码的私有内存含对象头、实际提供的输入与输出签名、流输出段。查询对象时，`kind` 为 `D3D12_SHADER_KIND_NO_PROGRAM`，`code` 为空，`code_size` 为 0。

带程序和无程序对象的建成行依次如下。

```
pfnCreateGeometryShaderWithStreamOutput: shader <地址> created: <程序版本> (0x<程序版本字>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>, so entries=<条数> strides=<a>,<b>,<c>,<d> rasterized=<流号或 none>
pfnCreateGeometryShaderWithStreamOutput: shader <地址> created: no program, so entries=<条数> strides=<a>,<b>,<c>,<d> rasterized=<流号或 none>
```

没有流输出的入口不带这一段。查询一个对象是否带流输出用 `d3d12_shader_get_stream_output`，它交出声明指针、条数、四个步长与 `RasterizedStream`；对象不带时回假。

## 命令列表表的入口

| 命令列表表项 | 实现 | 说明 |
|---|---|---|
| `pfnSOSetTargets`（下标 47） | `d3d12_cmd_list_so_set_targets` | 设捕获窗口，是设状态的入口，不结束开着的渲染通道；Bundle 上这一项在允许清单之外 |

`D3D12DDI_STREAM_OUTPUT_BUFFER_VIEW` 的三项各自换算：`BufferLocation` 经设备的地址查找表换成所在条目（放缓冲的堆或保留缓冲）的后端缓冲与其中的偏移；`SizeInBytes` 截到条目的剩余字节数与后端的 32 位上限；`BufferFilledSizeLocation` 换成计数缓冲与其中的偏移。地址按 4 字节对齐。`BufferLocation` 与 `BufferFilledSizeLocation` 都是 GPU 虚拟地址 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ns-d3d12-d3d12_stream_output_buffer_view.md:57-68]。两处查到保留缓冲时各经 `d3d12_cmd_list_track_reserved_write` 记一次写记录（同一份资源一次录制只记一次），层级 2 交出之后清它的零页（[层级 2](../../tiled/tier2/design.md)）；记录失败（主机内存不足）时列表已进入出错态，这个槽清成未绑定，余下的槽不再设。

判定次序：

1. 越出四个槽（`StartSlot` 不小于 4，或 `StartSlot + NumViews` 按 64 位算大于 4）：写一行原因、整次忽略。
2. `NumViews` 为 0：什么也不改，也不结束变换反馈。
3. 变换反馈活动：先结束，写回旧的计数缓冲。
4. `pViews` 为空：解除 `[StartSlot, StartSlot + NumViews)` 的绑定。
5. 逐槽：`BufferLocation` 为 0 或 `SizeInBytes` 为 0 时解除绑定；地址不是 4 的倍数或不在任何建成的缓冲里时写原因、解除绑定；大小截断时写原因；`BufferFilledSizeLocation` 为 0、不对齐或查不到时写原因，这个槽从 0 计数、结束不写回。窗口或填充大小落在保留缓冲里时记写记录（上一段）；`SizeInBytes` 为 0 的视图不查找、不记。

## 后端表的项

| 项 | 用途 |
|---|---|
| `gfx_shader_compile` | 多一个可空的流输出表参数。表非空时图形编译入口在最后一个光栅化前的阶段建 `nir_xfb_info` |
| `cmd_bind_xfb_buffers(dev, cmdbuf, buffers[4], offsets[4], sizes[4])` | 四个槽一次绑。空句柄由 PanVK 一侧换成设备级的 16 字节缓冲、偏移 0、大小 0 |
| `cmd_begin_xfb(dev, cmdbuf, counters[4], counter_offsets[4])` | 带四个计数缓冲开始；空计数缓冲按 Vulkan 的约定从 0 计数 |
| `cmd_end_xfb(dev, cmdbuf, counters[4], counter_offsets[4])` | 结束并把四个流的偏移槽写回计数缓冲 |
| `query_pool_create(dev, kind, count, statistics, out_pool)` | `kind` 为变换反馈时建 `VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT` 的池，`statistics` 为 0 |
| `cmd_begin_query`、`cmd_end_query` | 带流号；非流输出的池流号必须为 0 |
| `gfx_caps` | 变换反馈的十一个字段，见下 |

后端的失败（绑定、开始与结束三项）按命令列表的后端失败处理：列表进入出错态，这一次绘制不录。

## PanVK 一侧的入口

入口在 mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的"变换反馈"一节，实现在 `panvk_d3d12_draw.c`、`panvk_d3d12_device.c` 与 `panvk_d3d12_xfb.c`。

| 入口 | 前提与返回 |
|---|---|
| `panvk_d3d12_internal_cmd_bind_xfb_buffers` | 内部逻辑设备启用了 `transformFeedback`；变换反馈在这张命令缓冲上没有活动；空句柄换成 16 字节空缓冲、偏移 0、大小 0。参数为空或能力没有启用时回 `VK_ERROR_INITIALIZATION_FAILED` 并写原因 |
| `panvk_d3d12_internal_cmd_begin_xfb` | 同上；四个计数缓冲一次给全，偏移是 4 的倍数 |
| `panvk_d3d12_internal_cmd_end_xfb` | 同上 |
| `panvk_d3d12_internal_xfb_null_buffer` | 取设备级 16 字节空缓冲的句柄；设备为空或建设备时没有建出时回 `VK_NULL_HANDLE` |
| `panvk_d3d12_shader_spirv_to_nir` 的 `xfb` 参数 | 可空的流输出表。非空而项数不为 0 时在编译之前建 `nir_xfb_info`；比对裁剪与剔除个数、丢项、排序与置 `has_transform_feedback_varyings` 都在 `panvk_d3d12_xfb_apply` |

内部设备的两项启用特性是第 81 项 `transformFeedback` 与第 82 项 `geometryStreams`，随 `VkPhysicalDeviceTransformFeedbackFeaturesEXT` 交链，扩展 `VK_EXT_transform_feedback` 只在物理设备报告时启用。建设备时另建一块 16 字节的变换反馈空缓冲，随设备销毁。

图形能力（`struct d3d12_gfx_caps`）的十一个字段：`transform_feedback`、`geometry_streams`、`xfb_queries`、`xfb_rasterization_stream_select`、`xfb_streams_lines_triangles`、`max_xfb_streams`、`max_xfb_buffers`、`max_xfb_buffer_size`、`max_xfb_stream_data_size`、`max_xfb_buffer_data_size`、`max_xfb_buffer_data_stride`。前五项取启用特性与 `VkPhysicalDeviceTransformFeedbackPropertiesEXT` 的与，后六项在 `transformFeedback` 未启用时全为 0。

## 图形管线状态的日志行

建成行的流输出一段排在 `tess=` 之后：

```
pfnCreatePipelineState: pipeline state <地址> created: graphics <顶点程序> (0x<程序版本>)[ bytecode=DXBC] <字节数> bytes, <像素程序或 no pixel shader>, gs=<几何散列或 none>, hs=<外壳散列或 none> ds=<域散列或 none>, tess=<细分摘要>, so=<vs|gs|ds|none> items=<表项数> strides=<a>,<b>,<c>,<d> rasterized=<流号或 none> carrier=<vs|gs|gs-null|ds|none>, position table vs in=<条数> out=<条数> ps in=<条数> out=<条数> linked=<条数> unwritten=<条数>, …
```

`so=` 是源阶段，`carrier=` 是声明所在的句柄。几何句柄持有无程序对象时写 `carrier=gs-null`，`so=` 为 `vs` 或 `ds`。没有流输出时写 `so=none items=0 strides=0,0,0,0 rasterized=none carrier=none`。

原因行（同一原因只写第一次）：

| 触发 | 原文 |
|---|---|
| 句柄位置不相容 | `pfnCreatePipelineState: graphics pipeline state <地址> rejected: stream output in the vertex, geometry and domain handles (<p>, <p>, <p>) of kinds <u>, <u> and <u>: <路由给出的原因>` |
| 无程序对象放入顶点或域句柄，或顶点句柄为空 | `hVertexShader=<句柄> holds a shader of kind <种类> (program version=0x00000000), a graphics pipeline state needs kind 1`。域句柄写 `hDomainShader` 与 `needs kind 4`。顶点句柄为空时写 `hVertexShader=<句柄> is not a created shader object`。返回 `E_INVALIDARG` |
| 几何句柄持有无程序对象且缺少流输出段 | `hGeometryShader=<句柄> holds a shader of kind <种类> (program version=0x00000000), a graphics pipeline state needs kind 2 there, or a stream output object with vertex, domain or no program when there is no geometry stage`。返回 `E_INVALIDARG` |
| 域源而管线没有外壳与域段 | `... rejected: hGeometryShader=<句柄> holds a domain shader with stream output while hHullShader=<句柄> and hDomainShader=<句柄> are empty, so the pipeline state has no domain stage to write stream output` |
| 顶点源而管线有外壳与域段 | `... rejected: hGeometryShader=<句柄> holds a stream output vertex shader but hHullShader=<句柄> and hDomainShader=<句柄> are set; stream output has to be added to the last stage before rasterization, E_INVALIDARG ...` |
| 声明不合格 | `pfnCreatePipelineState: pipeline state <地址>: stream output entry <条目号> <字段>=<取值>: <原因短语> (declarations <条数>, strides <条数>, buffer end offsets <a>/<b>/<c>/<d>, stage <源阶段>, carrier <句柄位置>), <E_INVALIDARG 或 E_NOTIMPL> (0x<码>) returned to the runtime; nothing is translated` |
| 流输出表算不出来 | `... the stream output table cannot be built at item <已算出的项数>: declaration <条目号> Stream=<u> OutputSlot=<u> RegisterIndex=0x<x> RegisterMask=0x<x> (...), E_INVALIDARG ...` |
| 顶点句柄与几何句柄的代码不同 | `... hVertexShader=<句柄> (hash <哈希>) and hGeometryShader=<句柄> (hash <哈希>) hold different code while the geometry handle holds the stream output object; its code, signature and hash are taken for the vertex stage and the pipeline state is built`（域源同形，写 `hDomainShader` 与 `domain stage`） |
| 根签名缺允许流输出的位 | `... hRootSignature=<句柄> Flags=0x<x> lacks D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT (0x<x>); the pipeline state is built because this driver reserves no resource for the flag` |
| 不光栅化而有像素段 | `... hPixelShader=<句柄> (pixel shader hash <哈希>) is not compiled: RasterizedStream=0x<x> sends no stream to rasterization, the pipeline state drops the pixel stage and sets rasterizerDiscardEnable` |
| 不查不存运行时着色器缓存 | `... stream output present (<项数> entries, source stage <源阶段>, strides <a>/<b>/<c>/<d>): the shader cache is not used (the pipeline library stores these stages by entry), the stages are translated and compiled with the stream output table` |
| 管线库命中 | `pipeline library hit: stage composition <段组成>, topology type <拓扑类型>, stages <阶段名>`；流输出条目另在链接块里比对源阶段、`RasterizedStream`、项数、四个步长、裁剪与剔除距离个数与各项 |

## 命令列表一侧的日志行

`pfnSOSetTargets` 与三个钩子的行（详细开关下写）：

| 触发 | 原文 |
|---|---|
| 绑定写出 | `pfnSOSetTargets: command list <地址>: stream output buffers <a>..<b> set: sizes <u>, <u>, <u>, <u>, counters <p>, <p>, <p>, <p>` |
| 解除一段槽 | `pfnSOSetTargets: command list <地址>: stream output buffers <a>..<b> unbound (no views)` |
| `NumViews` 为 0 | `pfnSOSetTargets: command list <地址>: NumViews=0 at StartSlot=<u>, nothing is bound` |
| 空视图 | `pfnSOSetTargets: command list <地址>: stream output buffer slot <u> holds an empty view (BufferLocation=0x<x>, SizeInBytes=<u>), the slot is unbound` |
| 变换反馈开始 | `<入口>: command list <地址>: transform feedback begun: pipeline state <地址>, <u> stream output item(s), sizes <u>, <u>, <u>, <u>, counter buffers <p>, <p>, <p>, <p>` |
| 变换反馈结束 | `<入口>: command list <地址>: transform feedback ended, counter buffers <p>, <p>, <p>, <p>` |

原因行（同一原因只写第一次）：越出四个槽、地址不是 4 的倍数、地址不在任何建成的缓冲里、窗口截到堆末尾、窗口截到 32 位、填充大小缺失、填充大小不对齐、填充大小地址查不到、列表上没有流输出状态（分配失败）、后端缺三项之一、绑定或开始或结束失败。原文以 `pfnSOSetTargets` 或钩子名为前缀，写出槽号、字段与取值。

## 查询堆与查询类型

| 项 | 取值 |
|---|---|
| 堆类型 | `D3D12DDI_QUERY_HEAP_TYPE_SO_STATISTICS`（3） |
| 背后缓冲 | `Count × 16` 字节的内联缓冲，建堆时清零，不需要首次提交初始化 |
| 查询类型 | `D3D12DDI_QUERY_TYPE_SO_STATISTICS_STREAM0`～`STREAM3`，流号是类型减 `STREAM0` |
| 一项结果 | 16 字节：`NumPrimitivesWritten` 与 `PrimitivesStorageNeeded` |
| 规则头的结果大小 | 16 |
| 命令池的查询池 | 变换反馈组，槽 256 个一组 |

内部设备没有报 `xfb_queries` 时建堆写一行原因、回 `E_NOTIMPL`：`pfnCreateQueryHeap: query heap <地址> (type <u>, count <u>) rejected: gfx_caps.xfb_queries=FALSE (transformFeedbackQueries is not enabled on the internal device), return E_NOTIMPL (0x80004001)`。

## 屏障的位

| 来源 | 阶段 | 访问 |
|---|---|---|
| `D3D12DDI_RESOURCE_STATE_STREAM_OUT` | 间接绘制与变换反馈 | 写流输出缓冲、读计数缓冲、写计数缓冲 |
| `D3D12DDI_BARRIER_ACCESS_STREAM_OUTPUT` | 由同步掩码给出，按访问位补变换反馈（已点光栅化前的着色器时另加间接绘制） | 同样三位 |

三位的取值与 Vulkan 的同名位相等，有编译期断言。
