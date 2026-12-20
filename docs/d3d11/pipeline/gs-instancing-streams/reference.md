# 几何着色器实例化与多流的参考

本文件写实例化与多流的入口声明判定、按流查询的翻译取值与日志行。设计见 [design.md](design.md)。

## DDI 入口

| 入口 | 收什么 | 实现 |
|---|---|---|
| `pfnCreateGeometryShader` / `pfnCreateGeometryShaderWithStreamOutput` | 几何着色器字节码带 `dcl_gs_instance_count`（声明实例数 1～32，缺省 1） | `Shader.cpp`；实例数由翻译层落成 `GS_INVOCATIONS`，驱动按它放大，前端不另记 |
| `pfnCreateGeometryShaderWithStreamOutput`（11.0 段） | 每条声明的流号（0～3）、每缓冲步长、`RasterizedStream`（0～3 或 `D3D11_SO_NO_RASTERIZED_STREAM` = 都不光栅化） | `Shader.cpp` 的 `CreateGeometryShaderWithStreamOutput11_1`，判定在 `GsStreamPolicy.h` |
| `pfnCreateQuery` | 按流的统计与溢出谓词（11.0 段取值 9～16） | `Query.cpp`，翻译在 `QueryPolicy.h` |
| `pfnSetPredication` | 按流溢出谓词与普通查询同路（D3D 允许谓词的查询类型含按流取值） | `Query.cpp`，谓词句柄按建查询时翻出的类型与流号 |

字节码里的流号（`emit_stream` / `cut_stream` / `emitthencut_stream` 的操作数）与 `vGSInstanceID` 由翻译层处理，见[几何着色器 5.0 指令](../../sm5/gs5/README.md)；前端不再拒实例数与非 0 流。

## 多流声明的判定（GsStreamPolicy.h）

`CreateGeometryShaderWithStreamOutput11_1` 先核对条目数（次序 1，超过即拒绝），再把声明抄进 `DeclEntry` 数组并调 `CheckDeclaration` 判次序 2～8；命中一条即拒绝，经 `ShaderCreateFailed` 回 `E_OUTOFMEMORY`（D3D10 的建着色器入口只允许这个错误码）并写一行带对象句柄与原因的日志。共用实现再按 gallium 的容量核非空洞条目数（次序 9）。

| 次序 | 条件 | 拒绝原因 |
|---|---|---|
| 1 | 条目数超过 API 上限 512（`D3D11_SO_STREAM_COUNT` × `D3D11_SO_OUTPUT_COMPONENT_COUNT` `[SDK: um/d3d11.h:965、:967、:14251]`） | `NumEntries` 与上限 |
| 2 | 某条目的 `Stream` 不是 0～3 | 条目号与取值 |
| 3 | 某条目的 `OutputSlot` 不是 0～3（空洞条目同样核，先于作下标） | 条目号与槽号 |
| 4 | 两条不同的流写同一个缓冲槽（同一条流的多条声明放行；`RegisterIndex` 为 `0xffffffff` 的空洞条目不参与） | 槽号与两个流号 |
| 5 | `RasterizedStream` 不是 0～3 也不是 `~0u` | 取值 |
| 6 | `NumStrides` 超过 4 | 条数与上限 |
| 7 | 被写到的缓冲槽没有步长（槽号 ≥ `NumStrides`） | 槽号与 `NumStrides` |
| 8 | 被写到的缓冲步长为 0、不是 4 的倍数或超过 2048 字节（`D3D11_SO_BUFFER_MAX_STRIDE_IN_BYTES`，功能规范 14.1 节） | 槽号与取值 |
| 9 | 非空洞条目超过 `PIPE_MAX_SO_OUTPUTS`（128，gallium `pipe_stream_output_info` 的容量；空洞不占输出、不计入） | 非空洞条目数、总条数与上限 |

`so_only`（没有字节码或字节码是顶点、域着色器的无 GS 流输出）另有一步：声明里出现非 0 流号时拒绝（几何阶段之前那一级只有一条流）。

## 按流查询的翻译（QueryPolicy.h）

`Translate` 把 DDI 的 `D3D10DDI_QUERY` 取值翻成 gallium 查询类型与流号（流号经 `create_query` 的 index 参数交给后端）。写死的取值在 `Query.cpp` 用 `static_assert` 与 WDK 头、gallium 头对齐。

| DDI 取值 | 值 | gallium 类型 | 流号 |
|---|---|---|---|
| `D3D10DDI_QUERY_EVENT` | 0 | `PIPE_QUERY_GPU_FINISHED` | 0 |
| `D3D10DDI_QUERY_OCCLUSION` | 1 | `PIPE_QUERY_OCCLUSION_COUNTER` | 0 |
| `D3D10DDI_QUERY_TIMESTAMP` | 2 | `PIPE_QUERY_TIMESTAMP` | 0 |
| `D3D10DDI_QUERY_TIMESTAMPDISJOINT` | 3 | `PIPE_QUERY_TIMESTAMP_DISJOINT` | 0 |
| `D3D10DDI_QUERY_PIPELINESTATS` | 4 | `PIPE_QUERY_PIPELINE_STATISTICS` | 0 |
| `D3D10DDI_QUERY_OCCLUSIONPREDICATE` | 5 | `PIPE_QUERY_OCCLUSION_PREDICATE` | 0 |
| `D3D10DDI_QUERY_STREAMOUTPUTSTATS` | 6 | `PIPE_QUERY_SO_STATISTICS`（按流 0 取数） | 0 |
| `D3D10DDI_QUERY_STREAMOVERFLOWPREDICATE` | 7 | `PIPE_QUERY_SO_OVERFLOW_ANY_PREDICATE`（语义即"任一流溢出"） | 0 |
| `D3D11DDI_QUERY_PIPELINESTATS` | 8 | `PIPE_QUERY_PIPELINE_STATISTICS` | 0 |
| `D3D11DDI_QUERY_STREAMOUTPUTSTATS_STREAM0..3` | 9～12 | `PIPE_QUERY_SO_STATISTICS` | 0～3 |
| `D3D11DDI_QUERY_STREAMOVERFLOWPREDICATE_STREAM0..3` | 13～16 | `PIPE_QUERY_SO_OVERFLOW_PREDICATE` | 0～3 |

其余取值拒绝：计数器区（`0x1000` 起，本前端 `CheckCounter` 恒不支持）与枚举外取值回错；按流两段的段内偏移 4 不认（枚举连续排布，那一位已是下一段的流 0，由下一段收下）。

结果的读回按流号取 panfrost 计数（`pan_context.c` 的 `panfrost_get_query_result` 按 `query->index`）；结果布局与 10.x 的单流统计相同（`D3D10_DDI_QUERY_DATA_SO_STATISTICS`，两个 `UINT64` `[SDK: um/d3d10umddi.h:1104-1108]`）。

## 日志行

| 日志行 | 含义 | 限频 |
|---|---|---|
| `shader create failed #n: hShader=%p stage=geometry-so hash=%08x dwords=%u reason=<原因> -> SetError(E_OUTOFMEMORY)` | 声明被拒，原因是下面几种之一；同时有一行 `shader translation failure: stage=geometry … (<原因>)` | 前 8 次全写，之后每 64 次一条 |
| 原因 `stream output NumEntries=%u (D3D11 max 512)` | 条目数超 API 上限 | 同上 |
| 原因 `stream output declaration has %u entries that are not holes (of %u entries; driver max 128)` | 非空洞条目超 gallium 的 `PIPE_MAX_SO_OUTPUTS` | 同上 |
| 原因 `stream output entry %u Stream=%u (streams are 0..3)` | 声明的流号越界 | 同上 |
| 原因 `stream output entry %u OutputSlot=%u (slots 0..3)` | 缓冲槽号越界 | 同上 |
| 原因 `stream output entry %u: buffer slot %u is fed by streams %u and %u (a buffer takes a single stream)` | 两条流写同一个缓冲 | 同上 |
| 原因 `RasterizedStream=%u (0..3 or NO_RASTERIZED_STREAM)` | `RasterizedStream` 越界 | 同上 |
| 原因 `stream output NumStrides=%u (driver max 4)` | 步长条数超 4 | 同上 |
| 原因 `stream output buffer slot %u is written but has no stride (NumStrides=%u)` | 被写缓冲没有步长 | 同上 |
| 原因 `stream output stride for buffer %u = %u B (multiple of 4, 1..2048 B)` | 步长为 0、非 4 倍数或超 2048 字节 | 同上 |
| 原因 `stream output entry %u Stream=%u (no geometry shader: the stage before it only has stream 0)` | 无 GS 流输出声明了非 0 流 | 同上 |
| 原因 `stream output entry %u reads output register %u, which the shader does not declare` | 带代码的几何着色器的声明读了它没声明的输出寄存器 | 同上 |
| 原因 `stream output object: bytecode program type %u is not a geometry, vertex or domain shader` | 字节码的程序类型不是这个入口能收的 | 同上 |
| `CreateQuery #n: REJECT query type %u not recognized, no query object created` | 查询类型不认识；回 `E_OUTOFMEMORY`，运行时随后把句柄当无效，不再调这个查询的 Begin / End / GetData / Destroy | 前 3 次全写，之后每 1024 次一条 |

## 开关与注册表

本模块没有注册表开关。按流的声明与查询只经 11.0 接口的入口进来；功能等级 11_0 及以上缺省上报（见[功能等级上报](../../feature-level/reporting/README.md)）；关闭开关把等级压到 10_1 时，运行时不送这些输入。
