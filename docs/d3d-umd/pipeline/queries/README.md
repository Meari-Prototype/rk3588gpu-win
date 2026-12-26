---
id: D3D-PIPE-QRY
title: 查询
paths:
  - mesa:src/gallium/frontends/d3d10umd/Query.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
---
# 查询

D3D 的 8 种查询各翻成一种 gallium 查询，结果由 panfrost 从 GPU 计数或 CPU 计数给出。谓词查询还能让后续绘制、清除、拷贝按结果跳过。

## 职责

- 负责：查询对象的建、毁、开始、结束与取结果；事件查询的完成判定；谓词跳过；统计器查询的拒绝。
- 不负责：提交、栅栏与等待（见[Flush 与等待](../../gallium/flush-wait/README.md)）；设备丢失的检查点（见[设备丢失](../../gallium/device-lost/README.md)）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 查询对象 | `D3D-PIPE-QRY-OBJ` | 类型翻译、建毁、私有大小与统计器查询的拒绝 | `Query.cpp` 的 `TranslateQueryType`、`CreateQuery`、`DestroyQuery`、`CalcPrivateQuerySize`、`CheckCounterInfo`、`CheckCounter` |
| 计数与取结果 | `D3D-PIPE-QRY-EXEC` | 开始、结束（事件查询装 fence）与按类型取结果 | `Query.cpp` 的 `QueryBegin`、`QueryEnd`、`QueryGetData` |
| 谓词跳过 | `D3D-PIPE-QRY-PRED` | 设置谓词，在拷贝与生成类入口按结果跳过 | `Query.cpp` 的 `SetPredication`、`CheckPredicate` |

## 8 种查询

| D3D 查询 | gallium 查询 | 怎么实现 | 精度与限制 | 代码 |
|---|---|---|---|---|
| `EVENT` | `PIPE_QUERY_GPU_FINISHED` | panfrost 对这类查询什么也不做。结束时不带等待地冲一次，存下 fence；取结果时用 0 超时轮询 fence | 完成位等于 fence 是否完成。不阻塞 | `Query.cpp`、`pan_context.c` |
| `OCCLUSION` | `PIPE_QUERY_OCCLUSION_COUNTER` | 硬件遮挡计数通道，结果按核分开存，取结果时全部核求和 | 通过深度与模板测试的采样数。多重采样下按采样计，不折成像素 | `pan_context.c` |
| `OCCLUSIONPREDICATE` | `PIPE_QUERY_OCCLUSION_PREDICATE` | 同一条通道，取结果时判非 0 | 有采样通过即真 | `pan_context.c` |
| `TIMESTAMP` | `PIPE_QUERY_TIMESTAMP` | 结束时 GPU 往结果缓冲写一次时间戳，取结果时读回并换算成纳秒 | 分辨率由 GPU 计数器频率决定，板上量级 10 MHz | `pan_context.c` |
| `TIMESTAMPDISJOINT` | `PIPE_QUERY_TIMESTAMP_DISJOINT` | 频率恒报告每秒 10 亿，不连续恒为假 | 没有检测计数器跳变的来源，永远不报告不连续 | `pan_context.c` |
| `PIPELINESTATS` | `PIPE_QUERY_PIPELINE_STATISTICS` | 除 PS 外的十个字段都在 GPU 的计数缓冲里累加（输入装配统计内核、几何着色器前级、细分器与细分前缀和），查询的 `Begin`、`End` 由命令流拷快照，CPU 不读间接参数；PS 借遮挡计数通道。v10 以下没有这些内核，十个字段为 0 | 见下面"管线统计的字段" | `pan_context.c` |
| `STREAMOUTPUTSTATS` | `PIPE_QUERY_SO_STATISTICS` | 流输出一律经几何链，写出量与需要量由几何链的 pre-GS 在 GPU 上按流记，查询的 `Begin`、`End` 由命令流拷快照 | 只统计 0 号流 | `pan_context.c` |
| `STREAMOVERFLOWPREDICATE` | `PIPE_QUERY_SO_OVERFLOW_PREDICATE` | 写出量不等于需要的量，或 GPU 的溢出计数非 0，即为真 | 同上，只看 0 号流 | `pan_context.c` |

- D3D10 的查询是这 8 个值 [SDK: um/d3d10umddi.h:1023-1030]；枚举里另有 D3D11 的流变体与计数器常量，D3D10 设备不会用到 [SDK: um/d3d10umddi.h:1033-1041、1047]。枚举外的取值翻译时记一行不支持，不建 gallium 查询（`Query.cpp` 的 `TranslateQueryType`）。

### 管线统计的字段

| 字段 | 来源 | 精度 | 代码 |
|---|---|---|---|
| `IAVertices`、`VSInvocations` | 每笔绘制由 libpan 的输入装配统计内核（`panlib_increment_ia`，带图元重启时 `panlib_increment_ia_restart`）在 GPU 上读这一笔的数量，加顶点数 × 实例数（照 asahi 的 `agx_ia_update` 与 PanVK） | 直接、间接与 `DrawAuto` 都精确；带图元重启时只数不是切断值的索引 | `pan_cmdstream_gs.c` 的 `panfrost_ia_stats` |
| `IAPrimitives` | 同一个内核按拓扑分解算图元数 × 实例数；带图元重启时按切断值分段算；补丁拓扑按补丁数（顶点数 ÷ 每补丁控制点数），不按细分出来的三角形数 | 细分出来的图元数进 C 的两格 | 同上 |
| `GSInvocations`、`GSPrimitives` | 几何着色器前级在 GPU 上累加 | 只统计经过几何着色器的绘制，其余记 0 | `pan_context.c` |
| `CInvocations`、`CPrimitives` | 每笔绘制只由一个写者在 GPU 上累加：顶点着色器的输出直接进光栅化器时是输入装配统计内核（IA 图元数），经几何链时是前级（pre-GS）的输出图元数，细分且没有几何着色器时是细分链的前缀和内核（索引数 ÷ 每图元顶点数，点不除） | 按送进光栅化器的图元数计，裁剪掉的仍计入；两者同值 | `pan_context.c` |
| `PSInvocations` | 遮挡计数通道的采样通过数 | 下界：不含被深度与模板测试丢掉的采样；多重采样下按采样计 | `pan_context.c` |
| `HSInvocations`、`DSInvocations` | `HSInvocations` 是补丁总数：输入装配统计内核在补丁绘制时把补丁数 × 实例数加进这一格，外壳每个补丁调用一次、与细分因子无关。`DSInvocations` 是细分器写出的域点数：在 GPU 上累加（`poly_tess_params::statistic` 指第五格，每分配一个域点加一，点模式下与索引数同值） | 只统计补丁绘制，其余记 0。11.0 的查询类型才写这两项；10.x 的 64 字节结构只有 IA / VS / GS / C / PS 那 8 项，没有这两项，10.x 路径一条也不写 `[SDK: um/d3d10umddi.h:1075-1085]` | `Query.cpp`、`pan_context.c`、`pan_tess.c` |
| `CSInvocations` | 前端按计算派发在 CPU 累计 | 线程组数乘每组线程数，取 `Begin` 与 `End` 之间的差值；只计直接派发，间接派发不计（三组数由驱动从参数缓冲读）。11.0 的查询类型才写这一项，10.x 的 64 字节结构不写；结构里这一项是否存在未确认（SDK 头文件不在仓库中）。规则见[调度与间接调度](../../../d3d11/compute/dispatch/README.md#管线统计的%20CS%20调用数) | `Query.cpp`、`Compute.cpp` |

## 按谓词跳过绘制

| 命令 | 在哪拦 | 代码 |
|---|---|---|
| 全部 `Draw*` | gallium 的条件渲染，panfrost 在 `draw_vbo` 入口查 | `pan_cmdstream.c` |
| `ClearRenderTargetView`、`ClearDepthStencilView` | 前端把条件渲染开关传 true，panfrost 在清除入口查 | `OutputMerger.cpp`、`pan_resource.c` |
| `CopyResource`、`CopySubresourceRegion`、`ResolveSubresource`、`UpdateSubresource` | 各入口自己调 `CheckPredicate` | `Resource.cpp` |
| `GenerateMips` | 入口自己调 `CheckPredicate` | `Shader.cpp` |

- 解析（`ResolveSubresource`）也在入口自己调 `CheckPredicate`。它填的 `pipe_blit_info` 先清零，`render_condition_enable` 恒为 0，因此 panfrost 的 blit 入口不再查一次（`Resource.cpp`）。
- 比较规则两边一致：查询的布尔结果等于比较值就跳过。D3D 的比较值为假时，查询非 0 才画（`Query.cpp`）。
- `PREDICATEHINT` 置位时不等待查询结果，否则等待。
- 谓词只可能是遮挡谓词或流输出溢出谓词。
- 查询对象没建出来时仍然执行，并记一行日志。

## 代码位置

| 文件 | 内容 |
|---|---|
| `Query.cpp` | 8 种查询的翻译、建毁、开始结束、取结果、谓词与跳过判断 |
| `State.h` | `Query` 对象；`Device` 上的查询序号、当前谓词与比较值 |
| `Draw.cpp` | 绘制入口，本身不查谓词，交给 gallium 的条件渲染 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.c` | 查询对象的建毁、开始结束、取结果、条件渲染检查 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c` | 绘制描述符里的遮挡查询模式与结果缓冲 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c` | 绘制入口的条件渲染检查；管线统计的 IA 与 VS 计数 |

## 日志

| 日志 | 含义 | 代码 |
|---|---|---|
| `CheckPredicate: query data %d equals PredicateValue %d, call skipped (predicate type %u #%u)` | 谓词命中，这条命令被跳过 | `Query.cpp` |
| `CheckPredicate: predicate type %u has no pipe query, call executed (#%u)` | 查询对象没建出来，命令仍然执行 | `Query.cpp` |
| `TranslateQueryType:83 XXX true (#N)` | 查询类型不受支持；`true` 是被判定的条件原文；`83` 是产生这行的源码行号 | `Query.cpp` |

- 上面两条 `CheckPredicate` 日志经过采样口：前 3 次全部输出，之后按详细开关每 60 或每 1024 次一行（`Debug.cpp`）。

## 排障

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `query_occl` 输出 `count=0 want 1024, pixels match`，遮挡谓词恒为假 | 结果缓冲按核分开存，每个核只写自己那一格；只看 0 号核会读成没通过 | 用 `query_occl` 项比对计数与读回的像素；计数 0 而像素正常就是这条 | 取结果时把全部核的数求和 |
| 谓词判反：查询有 1024 个采样通过，却按"不通过"处理 | 用像素数直接与比较值比，比较值为真时只有恰好 1 个采样通过才成立 | 看 `query_pred_true` 与 `query_pred_false` 是否一正一反 | 先把结果折成布尔再比 |
| 时间戳计算出的间隔比墙上时间大 100 倍左右 | 频率被上报成硬件计数器频率（板上量级 10 MHz），而时间戳结果已经是纳秒 | 看 `query_timestamp` 输出的 `freq=`；不是 1000000000 就是这条 | 不连续查询的频率报告每秒 10 亿 |
| 时间戳算出的间隔只有同一段墙钟的 0.1 倍上下，`wall` 恰好是 12～16 ms 的整数倍 | 墙钟被 `Sleep` 的系统节拍量化（没 `timeBeginPeriod(1)` 时一次等 12～16 ms），或者两次时间戳之间是轻负载、GPU 只忙几十微秒 | 看结果行的 `wall=` 与 `submit=`：`wall` 贴着节拍、`submit` 远小于 `wall` 是前者；`gpu_ms` 远小于 `submit` 是后者 | 探针在计时段内 `timeBeginPeriod(1)` 并用自旋等完成，负载换成全屏重片元、按量放大到 GPU 约 8 ms（见 testing.md 的"负载与判据"） |
| 两次时间戳读出倒退 | 换算先乘后除，计数器值超过约 30 分钟就溢出回绕 | 运行长进程后比对两次时间戳 | 先除后乘，余数单独换算 |
| `query_pipeline` 输出 `PSInvocations=0 want>=1024`，或明显偏小 | PS 借遮挡计数通道；开始统计时没占住通道，或被驱动内部绘制摘掉了 | 看 `query_pipeline` 输出的 `PSInvocations=`；同时有遮挡查询在进行时会互相抢通道 | 开始统计时占住通道；内部绘制期间当作没有查询 |
| `GetData` 一直返回 `S_FALSE`，应用自旋 | 带 `DONOTFLUSH` 时不许提交驻留的命令，查询永远不完成 | 看 `query_donotflush` 的三个测点；提交前必须 `S_FALSE` | 应用侧去掉 `DONOTFLUSH`，或自己先 `Flush` |
| `GetData` 阻塞几百毫秒 | panfrost 的取结果不看等待参数，遮挡、时间戳、管线统计都会等缓冲写完 | 用事件查询对比：事件查询经过 fence，不阻塞 | 现在不改；需要不阻塞时用事件查询 |
| 事件查询刚 `End` 就返回完成，没等 GPU | panfrost 对"GPU 完成"这类查询是空操作，取结果恒为已完成 | 看 `query_donotflush` 的第二个测点是否返回 `S_FALSE` | 结束时存一个 fence，取结果时轮询它 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）、[计算着色器](../../../d3d11/compute/README.md)（`D11-CS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：查询对象、计数与取结果、谓词跳过三个微模块与已知限制。
- [reference.md](reference.md)：DDI 入口、错误码、序号与计数器。
- [testing.md](testing.md)：探针项、板上测试与验证记录。
