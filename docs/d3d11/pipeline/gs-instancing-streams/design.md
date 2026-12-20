# 几何着色器实例化与多流的设计

本文写几何着色器实例化（`[instance(n)]`）的执行与核对、间接绘制绑实例化几何着色器时的实例数上限、4 个流与带流输出的声明（流号、各缓冲步长、`RasterizedStream`）的收下与执行，以及按流的统计与溢出查询。

接口的取值与日志行见 [reference.md](reference.md)，测试记录见 [testing.md](testing.md)。

## D11-PIPE-GSIS-INST 实例化

### 触发条件

当 `CreateGeometryShader` 或 `CreateGeometryShaderWithStreamOutput`（字节码是真几何着色器的那条）收到带 `dcl_gs_instance_count` 的几何着色器字节码。

### 前端

1. 实例数由翻译层落成 `TGSI_PROPERTY_GS_INVOCATIONS`（`ShaderTGSI_sm5.c` 的 `sm5_dcl_gs_instance_count`），驱动按它放大；前端不另扫字节码，也不在着色器对象上另记实例数。声明 0 与大于 32 的着色器翻译层回错（`docs/d3d11/sm5/gs5/design.md`），能建出来的实例数都在 1～32，缺省 1。
2. 建着色器不再拒实例数大于 1：panfrost 侧的模拟按声明的个数执行（见下一节）。前端的临时拒绝只剩非 0 流，见 `docs/d3d11/sm5/gs5/design.md` 的"前端的临时拒绝"。

### 执行

几何着色器的模拟（[几何着色器与流输出](../../../d3d-umd/gs-so/gs-with-so/README.md)，`D3D-GSSO`）在实例数上按声明个数放大，前端放开拒绝并逐值核对，不改模拟：

| 环节 | 按实例数放大在哪 |
|---|---|
| 程序体 | poly 的改写把函数体包成 n 次的循环（`poly_nir_lower_gs.c` 的 `lower_gs_instancing`），`vGSInstanceID` 取循环号；每轮之间隐式切断；程序的最大输出顶点数按 声明的每实例顶点数 × n 计 |
| 派发大小 | 主 GS 的网格是（图元数，绘制实例数），声明的实例循环在每线程内，不进网格；count 缓冲的项数与输入图元数按 图元数 × 绘制实例数 计（`pan_gs.c` 的 `panfrost_gs_plan_init`） |
| 索引布局 | `((绘制实例 << ⌈log2 图元数⌉) + 图元) × pot(输出顶点数 × 声明实例数) + 输出顶点号`（`poly_nir_lower_gs.c` 的 `calc_unrolled_index_id`）；实例数加大只改乘数，32 位跨度在 `panfrost_gs_plan_init` 核（`index_span > 2^32` 时整次跳过并记日志） |
| 流输出写入 | rast 的写出位置按调用（绘制实例 × 图元）计，前缀和按输入图元数累加（`docs/d3d-umd/gs-so/gs-with-so/design.md` 与 `docs/d3d-umd/gs-so/stream-output/design.md`）；声明的实例展开进"输出顶点号"的跨度，写入槽位的算法不变 |

单测逐值：翻译层实例数 0 与 33 回错写取值、1～32 逐值落属性（`D11-SM5-GS5` 的用例）；实例数 2 与 32 各有一条整链用例（TGSI → NIR → poly 改写 → panfrost 编译，核 `max_indices` 随实例数放大），1 与 4（语料）在原有用例；间接绘制的上限判定逐值见下一节。

## D11-PIPE-GSIS-MULTI 多流

### 触发条件

当几何着色器字节码写了 0 号以外的流（`dcl_stream`、`emit_stream`、`cut_stream`、`emitthencut_stream` 的流号），或 11.0 的 `CreateGeometryShaderWithStreamOutput11_1` 收到带流号、每缓冲步长与 `RasterizedStream` 的流输出声明。

### 前端

1. 字节码里的流号不再拒：SM5 的翻译已把流号带进 `EMIT`、`ENDPRIM`（`docs/d3d11/sm5/gs5/design.md`），范围（0～3）由翻译层核，越界在翻译时报错写取值；前端不另扫字节码：实例数与流号都由翻译层核，实例数落成 `GS_INVOCATIONS` 属性。
2. 声明按 `GsStreamPolicy.h` 的纯逻辑判定收下与拒绝（PC 单测 `d3d10umd_gs_stream` 逐值传入核过）：
   - 每条声明的流号 0～3，越界拒绝并写条目号与取值；
   - 同一个缓冲只收一条流（同一条流的多条声明放行）：两条流写同一个缓冲时都按各自的偏移写，写入互相覆盖，拒绝并写槽号与两个流号；
   - `RasterizedStream` 是 0～3 或 `~0u`（`D3D11_SO_NO_RASTERIZED_STREAM`，都不光栅化），越界拒绝并写取值；
   - 每缓冲的步长（`BufferStridesInBytes`）4 的倍数、不超过 2048 字节（`D3D11_SO_BUFFER_MAX_STRIDE_IN_BYTES` `[SDK: um/d3d11.h:955]`；panfrost 的几何链按 `nir_xfb_info` 的字节步长写，不经 8 位 dword 的 `shader_info.xfb_stride`）；声明的缓冲槽号是 0～3；被写的缓冲槽必须有步长（槽号 ≥ `NumStrides` 时拒绝并写槽号与 `NumStrides`，没有步长的缓冲按步长 0 算，写不进元素），被写到的缓冲步长为 0 时也拒绝并写槽号与取值。
   - 声明的空洞条目（`RegisterIndex` 为 `0xffffffff`）不占输出，不参与缓冲归属的判定。
3. 声明的流号进 `pipe_stream_output_info` 每条输出的 `stream` 字段，步长按缓冲进 `stride[]`（10.x 的单步长路径不动）；字节码是 VS 的（`so_only`，D3D11 的无 GS 流输出）只收流 0 的声明——VS 只有一条流。
4. 拒绝的入口报 `E_OUTOFMEMORY`（D3D10 的建着色器入口只允许这个错误码，沿用 `docs/d3d11/sm5/gs5/design.md` 的做法），原因行写对象、字段与取值。

### 执行

poly 的几何着色器改写本来就按流执行（`docs/d3d11/sm5/gs5/design.md` 的 D11-SM5-GS5-STRM），panfrost 一侧要接的是三处：

| 环节 | 做法在哪 |
|---|---|
| 流输出按流写各自的缓冲 | xfb_info 的 `buffer_to_stream`：顶点着色器、几何着色器与域字节码建的对象的声明都经 `pan_gs.h` 的 `panfrost_xfb_from_decl` 转——分量占用按 (流号， 输出) 记（不同流写同一个输出放行：两个流各把自己的位置写进各自的缓冲；同一流内写两次拒绝），缓冲的流归属与 `streams_written` 按声明填（全是流 0 时每缓冲记流 0）；输出可以是 32 位标量或从 `location_frac` 起的向量（裁剪距离、标量的系统值），声明的分量落在变量占的分量里即收；步长上限 2048 字节（`PANFROST_XFB_MAX_STRIDE_DWORDS`，即 `D3D11_SO_BUFFER_MAX_STRIDE_IN_BYTES`）：几何着色器模拟开着时顶点着色器的流输出经几何链（没有应用几何着色器时绑只做流输出的内部直通几何着色器），模拟关着（`RK_GS=0`）时由硬件 XFB 程序写，两路都按 `nir_xfb_info` 的字节步长算地址，上限相同。拒绝时日志写条目号、字段与取值。poly 的 rast 与 pre-GS 按它把每个缓冲的写与截断归到那条流 |
| 各流分别截断 | pre-GS 按流算 `xfb_verts[stream]`、按流累加溢出与写出数（poly 的 `poly_pre_gs` 已按流，`src/poly/geometry.cl`）；panfrost 填的每缓冲基址、大小与偏移槽本来就按缓冲槽分开（`pan_gs.c` 的 `panfrost_gs_plan_upload`） |
| 光栅化的流 | `RasterizedStream` 记在 GS 的 CSO 上（`pan_context.h` 的 `rasterized_stream`，d3d10umd 建完状态后经 `panfrost_gs_set_rasterized_stream` 补记——gallium 的 `pipe_shader_state` 没有这个字段；内部直通几何着色器取来源 CSO 上的值；顶点着色器来源的只做流输出对象同样经 `panfrost_gs_set_rasterized_stream` 记在顶点着色器的 CSO 上，取直通几何着色器时复制过去），绘制时填进顶点参数缓冲的保留字（`poly_vertex_params::_pad`）；多流的 rast 程序从它选送光栅化的流，其余流的顶点把位置置成 NaN（poly 已做）。另外按程序写到的流判一次（`pan_gs.c` 的 `panfrost_gs_rasterized_stream_off`）：`RasterizedStream` 是 `~0u` 或指向程序不写的流时（单流程序与内部直通几何着色器只写流 0），这一笔按丢弃光栅化处理——交给 `pan_tess_cull_decide` 的 `rasterizer_discard` 输入，rast 那一次 IDVS 不运行像素着色器、剔除全部图元（`ctx->gs_rast_discard`），流输出照写（D3D11 功能规范 14.3 节："It is valid for no stream to set this true"）。不带几何着色器的流输出对象（`so_only`）的取值在绘制时记到来源阶段的变体上：域来源是"域 + 流输出"几何状态，顶点来源是"顶点 + 流输出"的顶点状态，两种都经同一个私有入口记。 |

### 只有流 0 时不变

只有流 0 的几何着色器，索引布局、输出缓冲大小与流输出写入与多流接入前逐值相同（验收要点）：poly 的索引布局是"调用号 × 2 的幂 + 条带内顶点序号"，流号占索引低位、位数是 `pot(流数)`（`poly_nir_lower_gs.c` 的 `stream_multiplier`）；只有流 0 时 `pot(1) = 1`，流号位不占位，rast 的 `load_rasterization_stream` 也不发。单测核旧的几个形状（`ShaderSM5_test.c` 的 gs5 布局用例：隐式流 0 与显式 `dcl_stream m0` 翻出的程序逐字段相同；实例 4、三角形条带重开两条语料的形状断言照旧），dwm 的 59 个 `bin_hash` 与起点相同。

单测逐值：流号 0～3 的发射与切断逐值落 NIR 的 `stream_id` 与 `active_stream_mask`（整链过 panfrost 编译；流 1～3 带 poly 的多流标志），流号 4 在翻译层回错写取值；声明的流号 0～3、`RasterizedStream` 0～3 与 `~0u` 逐值放行，越界逐值拒绝并写取值（`GsStreamPolicy_test.cpp`）；多流声明的 xfb_info 转换逐字段核（`ShaderSM5_test.c` 的 gs_xfb 用例）。

## D11-PIPE-GSIS-QUERY 按流的统计与溢出查询

### 触发条件

当 11.0 的 `CreateQuery` 收到按流的枚举取值：四个流各自的统计（`D3D11DDI_QUERY_STREAMOUTPUTSTATS_STREAM0..3`，DDI 值 9～12）与溢出谓词（`STREAMOVERFLOWPREDICATE_STREAM0..3`，DDI 值 13～16）[SDK: um/d3d10umddi.h:1033-1041]。运行时只在应用于功能等级 11_0 下按流建查询时才发这些取值；按流谓词也能进 `SetPredication`（D3D 允许谓词的查询类型是遮挡与流输出溢出，含按流取值）。

### 翻译

翻译收在纯逻辑头 `QueryPolicy.h`（`d3d10umd_query::Translate`），PC 单测 `d3d10umd_query` 逐值传入；写死的取值在 `Query.cpp` 用 `static_assert` 与 WDK 头、gallium 头对齐（做法同 `D3D9Query.h`）：

| DDI 取值 | gallium 查询类型 | index（流号） |
|---|---|---|
| `STREAMOUTPUTSTATS_STREAM0..3` | `PIPE_QUERY_SO_STATISTICS` | 0～3 |
| `STREAMOVERFLOWPREDICATE_STREAM0..3` | `PIPE_QUERY_SO_OVERFLOW_PREDICATE` | 0～3 |
| `STREAMOVERFLOWPREDICATE`（非流号） | `PIPE_QUERY_SO_OVERFLOW_ANY_PREDICATE` | 0 |
| 其余类型（0～8，含非流号统计） | 与多流接入前相同 | 0 |

- index 带流号是 gallium 的既有约定（`pipe_context::create_query` 的第三参；softpipe 按 `so_stats[sq->index]`、d3d12 按 `SO_STATISTICS_STREAM0 + index` 取）。
- 非流号的溢出谓词的 DDI 语义就是"任一流输出溢出"（[网页: github.com/MicrosoftDocs/windows-driver-docs-ddi ne-d3d10umddi-d3d10ddi_query.md]：TRUE if any stream output overflowed；D3D 的截断是一处放不下全部流都停），翻成 gallium 的任一流谓词；10.x 只有流 0，行为不变。
- 非流号的统计（`D3D10DDI_QUERY_STREAMOUTPUTSTATS`）仍按流 0 取数：gallium 没有跨流聚合的统计查询类型，聚合要前端建 4 个按流查询再相加，超出本模块的范围。10.x 只有流 0，行为不变；API 对非流号统计的语义是跨流聚合，本驱动暂不满足这一语义，11.x 的应用把非流号统计用在多流上时，获得的是流 0 的数（限制，探针 `so_stat_stream` 采用按流查询，不经这一项）。
- 按流的段内偏移 ≥ 4 不认：枚举段没有"流 4"的取值，段基址 + 4 的值是另一段的流 0（枚举值连续排布），由下一段收下；真正的枚举外取值（17 以上与计数器区 0x1000 起）拒绝。

### 拒绝

不认识的查询类型在 `CreateQuery` 里限频写原因（对象是查询对象、字段是 Query 类型、取值是枚举值；前 3 次全打，之后每 1024 次一行）并回错。`CreateQuery` 经 `pfnSetErrorCb` 只允许 `E_OUTOFMEMORY` 一类错误码（[网页: learn.microsoft.com PFND3D10DDI_CREATEQUERY]，其余错误码运行时按致命处理，dwm 运行在本驱动上），沿用建着色器拒绝的做法报 `E_OUTOFMEMORY`；运行时随后把句柄当无效，不会再调这个查询的 Begin/End/GetData/Destroy。

### 读回（panfrost）

`panfrost_get_query_result`（`pan_context.c`）按 `query->index` 取按流的 GPU 计数：

- pre-GS 在 GPU 上按流累加四个计数（`poly/cl/geometry.cl`）：`generated[s]` 是该流要写的图元数（NumPrimitivesNeeded）、`written[s]` 是放得下写出的（NumPrimitivesWritten）、`overflow[s]` 是该流的截断次数、`any_overflow` 是任一流截断的累计——存在 `panfrost_so_counters`（`pan_context.h`），计数器接线在 `pan_gs.c`。几何着色器模拟开着时全部流输出（含顶点着色器的）都经几何链，只有这一套计数。
- 查询的 Begin / End 由命令流把这组计数拷进查询的结果缓冲（`panfrost_query_gpu_snapshot`），CPU 不在 Begin / End 等 GPU；取结果时等结果缓冲写完再读两份快照。
- 按流的统计取 `written[s]` 与 `generated[s]` 的差；按流的溢出谓词取 `written[s] != generated[s]` 或 `overflow[s]` 有增长；任一流溢出取 `any_overflow` 有增长（`pan_so_stats.h`）。
- `index` 越界夹到流 0：取值在前端核过 0～3，越界只会来自内部误用，夹住保证读不出数组外。

结果布局按流与非流号相同（`D3D10_DDI_QUERY_DATA_SO_STATISTICS`，两 UINT64 [SDK: um/d3d10umddi.h:1104-1108]），`QueryGetData` 的按流取值与非流号共用一个分支。

单测逐值：固定段与 11_0 段逐值核翻译的类型与流号、按流两段 0～3 逐值、"流 4"位置（统计段基址 + 4 翻成谓词段的流 0，谓词段基址 + 4 拒绝）、全部可翻译取值的流号恒小于 4、枚举外取值（段后空档、计数器区、0x7fffffff、0xffffffff）逐个拒绝（`QueryPolicy_test.cpp`，注册 `d3d10umd_query`）。

## D11-PIPE-GSIS-LIMIT 实例数的上限

D3D 的 32 个实例的上限（`D3D11_GS_MAX_INSTANCE_COUNT`）只针对几何着色器的 `dcl_gs_instance_count` 声明，由翻译层在建着色器时核（`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:19570-19580]`）。绘制参数里的 `InstanceCount` 没有这个上限：直接绘制与间接绘制都不在前端核，间接绘制的参数前端也不读（[间接绘制](../indirect-draw/design.md)）。模拟规模过大时由 panfrost 的几何着色器路径按 32 位跨度与每批 heap 大小核对，越界整次跳过并记日志（`pan_gs.c` 的 `PAN_GS_SKIP_TOO_LARGE`）。

## D11-PIPE-GSIS-NORT 没有渲染目标时的流输出绘制

### 触发条件

当带流输出的几何着色器绘制没有绑任何渲染目标与深度模板目标：流输出探针与逐流查询的负载画在离屏之外（`fl11probe -pipe` 的 `so_stat_stream`），`RasterizedStream` 选"不光栅化"的一轮，以及应用里"只写流输出不画东西"的几何着色器绘制。

### 行为

rast 一侧照发：流输出的写出发生在 rast 的 IDVS 作业里（`docs/d3d-umd/gs-so/gs-with-so/design.md`），没有渲染目标也绕不开。没有附件时前端在各功能等级都交非零的宽高（该等级的最大渲染目标尺寸），驱动对这种批不做特殊处理，只有一条规则：绘制范围是视口与剪刀截到批的帧缓冲后的范围，范围为空的绘制不产生像素（`pan_fb_size.h`）。

| 位置 | 取什么 |
|---|---|
| 帧缓冲描述符的 `width` / `height`、`frame_bounding_box` 与分块器描述符的宽高、层次掩码（`panfrost_batch_to_fb_info`、`csf_emit_tiler_desc`、`jm_emit_tiler_desc`） | `batch->fb_size`：批次建立时由 `pan_fb_batch_size()` 计算一次，宽或高为 0 时取 1（两个描述符的字段下限是 1，上界取尺寸减 1，按 0 算会得到 `0xffffffff`）。宽或高为 0 只在别的前端交来时出现 |
| 视口与剪刀截出的绘制范围（`panfrost_emit_viewport`） | `pan_fb_clip_range`：视口或剪刀与帧缓冲无交（含没有设视口，translate 与 scale 全 0）时收成 `[1, 1)` |
| "剪刀剪掉全部"的判定（`scissor_culls_everything`） | 绘制范围为空时为真，有没有附件都一样 |
| 几何链 rast 段的绘制范围（`panfrost_batch_empty_fb_rast_range`） | 范围为空的这一笔收成 `[0, 1)`，片元作业因此发得出去（分块的收尾与分块堆空闲块的回收在片元作业里）；这一笔的 IDVS 只写流输出，图元全部剔除、不运行像素着色器（`pan_tess_cull.h`） |
| 片元作业前的绘制范围（`emit_fragment_job`） | `pan_fb_job_range`：批累计的范围截到 `batch->fb_size`，截完断言非空 |
| 清屏的范围、Midgard 多边形表的尺寸（`panfrost_batch_clear`、`batch_get_polygon_list`） | `batch->fb_size` |

批的 key 保留前端给的原值：批的复用按 key 比较（`util_framebuffer_state_equal`），改它会让同一组附件每次绘制都换新批，`panfrost_get_batch_for_fbo` 里 `batch->key` 与 `ctx->pipe_framebuffer` 相等的断言也会失败。

批的范围只由帧缓冲、视口与剪刀决定：绘制模式、顶点数、流输出槽数都不进这个算法，只有流输出的绘制与普通绘制在这条路径上没有区别。设了视口的无附件绘制正常光栅化，遮挡查询正常计数 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:18118]。

带流输出的几何着色器绘制不看"剪刀剪掉全部"这个判定（流输出必须写），其余绘制照这个判定跳过光栅化。

### 取舍

| 做法 | 结论 |
|---|---|
| 无附件的批按前端交来的尺寸正常处理 | 采用。前端在各功能等级交同一种形态（非零宽高、1 层、采样数取强制采样数），驱动只按视口与剪刀截范围；空范围的流输出绘制收成一格让片元作业发得出去 |
| 这类批次不发片元作业 | 不采用。片元作业里的 `cs_finish_tiling` 与 `cs_finish_fragment` 负责收尾分块、把分块堆的空闲块收回堆上下文；跳过它，IDVS 写出的分块结果没有作业消费，分块堆的块也收不回来，后续分块会耗尽堆 |
| 没有渲染目标就不建分块器 | 不成立。IDVS 硬件一定执行 tiler 一级（这次画的是真图元），`TILER_CTX` 指向空会页错误；要省掉分块器得把流输出从 rast 挪走（改回计算派发写流输出），那是"流输出在 rast 写"这条设计层面的约定，不在本模块内改 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 无附件帧缓冲不另作特例，绘制范围只按视口与剪刀截 | 两种形态（0×0 与最大尺寸）叠加"换成 1×1""范围收成 [0, 1)""剪空批全剔除"多层特例，10_x 上不绑附件的绘制遮挡查询恒为 0，违反功能规范"没有渲染目标也正常计数"；前端统一交非零宽高后一条规则即可 | 0×0 换成 1×1 并令整批剪空；这类批不发片元作业（分块结果没有作业消费，分块堆的块收不回来）；没有渲染目标就不建分块器（IDVS 硬件一定执行 tiler 一级，`TILER_CTX` 指向空会页错误） | `pan_fb_size.h` 的 `pan_fb_batch_size`、`pan_fb_clip_range`、`pan_fb_job_range`；`panfrost_emit_viewport`；D3D11 功能规范 18118 行 |
| 前端不再拒实例数大于 1，实例数记在着色器对象上 | 模拟侧按声明个数执行（poly 的实例循环、派发与索引布局的放大）在几何着色器 5.0 的翻译单里已接好并经离线编译核对，继续拒是多余的失败 | 继续拒，等多流一起放开 | `ShaderSM5_test.c` 的实例 4 语料整链（`run_gs5_corpus_tests`） |
| 声明的实例在程序体内循环，不进派发网格、不改索引布局的拆法 | 循环只把"输出顶点号"的跨度乘上 n，网格仍是（图元数，绘制实例数），索引值的移位与取余拆法不变，rast 一侧不用改 | 把声明的实例数放进派发网格的第三维 | `poly_nir_lower_gs.c` 的 `lower_gs_instancing` |
| 字节码的流号不由前端拒，范围由翻译层核 | SM5 的翻译已把流号带进 EMIT、ENDPRIM（tgsi_to_nir 落成 stream_id），翻译层的回错写取值，前端再拒一遍只多一条日志 | 前端按流号拒绝建着色器（原 `ShaderRejectGs5Streams`）：离线编译核不了多流，日志也只有前端这一条 | `ShaderSM5_test.c` 的 gs5_stream_0..3 用例；流号 4 的翻译回错 |
| 声明的流号、步长与 RasterizedStream 的形状判定抽成纯逻辑头（`GsStreamPolicy.h`） | 判定只看数值，PC 单测逐值传入（流号 4、0xFFFFFFFF、两流同槽、步长 1024、RasterizedStream 4）；入口只做抄结构、日志与回错 | 判定内联在 11.x 入口里：单测要建设备才能触到 DDI | `GsStreamPolicy_test.cpp`（`d3d10umd_gs_stream`） |
| 同一个缓冲只收一条流，违反时拒绝 | 两条流按各自的偏移写同一个缓冲，写入互相覆盖，D3D 的运行时规则也是这样禁的；同一条流的多条声明放行（一个顶点写多个元素） | 收下后按先到的流写：后到的声明的元素丢失，且没有日志 | `GsStreamPolicy.h` 的 `GS_DECL_REJECT_BUFFER_SHARED` |
| RasterizedStream 走顶点参数缓冲的保留字（`poly_vertex_params::_pad`），绘制时按 CSO 上的值填 | gallium 的 pipe_shader_state 没有这个字段；值是每个着色器固定的，经 `panfrost_gs_set_rasterized_stream` 在建完后补记，rast 程序从参数缓冲读（多流的 rast 本来就读顶点参数的 grid）。poly 的结构不动（Vulkan 驱动共用），_pad 在 Vulkan 里恒 0 = 流 0 | 内联常数进 rast 程序：建着色器时无法获得值（没有通道）；改 poly 的参数结构：src/poly 是 Vulkan 驱动共用的 | `pan_gs.c` 的 `lower_rasterization_stream_poly`；`poly/geometry.h` 的 `poly_vertex_params` |
| 声明转换只有一份（`panfrost_xfb_from_decl`），顶点着色器与几何链同一步长上限 | 单流是多流规则在流 0 上的特例（D3D11 功能规范 14.3 节："as long as the RegisterMask does not overlap for repeated registers within a Stream"），两份同构的转换改一处漏一处 | 单流与多流各一份：判定次序相同、拒绝日志不同，改动时容易只改一处 | `pan_gs.h` 的 `panfrost_xfb_from_decl`；`pan_shader.c` 的 `panfrost_nir_xfb_from_stream_output` |
