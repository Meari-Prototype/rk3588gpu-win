---
id: D3D-PIPE-STATE
title: 管线状态
paths:
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/InputAssembly.cpp
  - mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
---
# 管线状态

把 D3D 的输入装配、视口、光栅化、深度模板、混合与采样器状态翻成 gallium 状态，并在绘制前绑定。

## 职责

- 建状态对象时翻译一次：D3D 的状态描述转成 `pipe_*_state`，再建成 CSO。
- 绑定时按当前帧缓冲挑变体：深度模板态看有没有深度模板附件，光栅化态看采样数。
- 输入布局与顶点缓冲的绑定推迟到绘制前，与缓冲步长一起提交。
- 视口与裁剪框按屏幕能力截断；个数为 0 时整个调用不交给驱动。
- 绑定入口按每阶段的槽上限截断要绑的个数：资源视图 128、采样器 16、常量缓冲 14、流输出目标 4。越界的不绑、不清理，写一行原因；界内的照绑。
- 不管：渲染目标与深度模板视图的创建、清除、绑定，以及帧缓冲的组装（见[多渲染目标与双源混合](../mrt-dual-source/README.md)）；多重采样的资源与解析（见[多重采样](../msaa/README.md)）；着色器与常量缓冲（见[着色器模型 4.0 与 4.1](../../shader-translation/sm4/README.md)）；查询（见[查询](../queries/README.md)）。

## 代码位置

下表的位置都相对于 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/`。

| 文件 | 内容 |
|---|---|
| `State.h` | 五个状态对象的结构；`Device` 上的当前绑定与变体指针 |
| `InputAssembly.cpp` | 图元拓扑、顶点缓冲、索引缓冲、输入布局 |
| `Rasterizer.cpp` | 视口、裁剪框、光栅化态、按采样数选变体 |
| `OutputMerger.cpp` | 深度模板态、混合态 |
| `Shader.cpp` | 采样器态；`"rasterizer"` 常量缓冲的更新；绑定入口按槽上限截断要绑的个数 |
| `Draw.cpp` | 绘制前提交输入布局与顶点缓冲 |

## 平台事实

### panfrost 怎样消费这些状态

| 事实 | 后果 | 代码 |
|---|---|---|
| 视口与裁剪框各存 16 组。`set_viewport_states` 与 `set_scissor_states` 接受任意起始槽与个数，超出 16 个或起始槽在 16 及以后的部分丢掉，不再断言 | 传 0 个不写任何槽；传 17 个截到 16 个 | `pan_context.c`、`pan_context.h` |
| `caps.max_viewports` 在 v10 且几何着色器模拟开着时为 16，其它情况是 gallium 的缺省值 1 | 前端能用的视口个数上限是 16 或 1 | `pan_screen.c`、`pan_viewport_array.h` |
| 硬件只有一组裁剪框与一组深度夹取。多个视口时驱动写所有活动视口"视口矩形 ∩ 裁剪框"的并集，深度范围也取并集；逐视口裁剪尚未接上，接上后由片元阶段按视口号判各视口自己的框 | 并集是外包络：某个视口的图元落在别的视口的框里时硬件不裁它 | `pan_cmdstream.c`、`pan_viewport_array.h` |
| 深度模板不看帧缓冲有没有深度附件。`depth_enabled` 为假时函数换成 ALWAYS，`depth_write_enable` 直接取 `depth_writemask` | 前端不屏蔽就会继续测深度、写深度 | `pan_cmdstream.c` |
| 深度偏移对定点深度格式乘 2，浮点格式原样 | `offset_units` 的 1 个单位是格式的最小可分辨差 | `pan_cmdstream.c` |
| 深度偏移的开关按到达光栅化的图元给出：三角形取 `offset_tri`，线与点图元不加；填充模式为 LINE 或 POINT 时按前端展开的多边形处理，照样取 `offset_tri`；panfrost 的线框展开（多边形模式几何着色器与线框几何着色器）画的线不开（偏移已在着色器里加） | 带偏移的光栅状态下画线与点，深度与不带偏移时相同（D3D11.3 功能规范第 15.10 节） | `pan_depth_bias.h`、`pan_cmdstream.c` |
| 没绑深度附件时，tile 的深度初值取帧缓冲描述里的 `Z Clear`，板上实测为 0 | 片元 z 为 0 时 `0 < 0` 不成立，early-ZS 会丢弃全部片元 | 开发板实测 |

### D3D 运行时的行为

这些行为由 D3D 运行时决定，几个模块共用。运行时建设备后依次建并绑混合态、深度模板态、光栅化态与采样器，之后才开始绘制。程序不建深度模板态时用的是默认态：深度测试开、比较函数 LESS、写掩码 ALL，模板关。复位视口与裁剪框时传 `Num = 0`、`Clear = 0`，一个都不设、也不清。完整规则见 [D3D 运行时](../../../external/d3d-runtime/README.md)。

- 渲染目标个数的上限见[多渲染目标与双源混合的支持范围](../mrt-dual-source/README.md#支持范围)。

## 日志

| 日志 | 含义 | 代码 |
|---|---|---|
| `SetViewports #N: Num=… Clear=…, driver max_viewports=… -> passing …` | 视口个数被截断；`skipping` 表示 0 个，没调驱动 | `Rasterizer.cpp` |
| `CreateElementLayout: gap` | 输入寄存器的编号不连续，元素数按最大编号 + 1 记 | `InputAssembly.cpp` |
| `CreateElementLayout:… XXX !pVertexElement->InstanceDataStepRate (#N)` | 逐实例数据的步进率为 0，数据不推进 | `InputAssembly.cpp` |
| `translateBlend:… XXX true (#N)` | 混合态用了 SRC1 因子，但驱动没有报告双源能力，因子退成 ZERO 或 ONE | `OutputMerger.cpp` |
| `CreateSampler:… XXX D3D10_DDI_DECODE_IS_TEXT_1BIT_FILTER(…) (#N)` | 1 位纹理过滤器未实现，按普通过滤处理 | `Shader.cpp` |
| `SetSamplers #N: REJECT slot out of range - stage=… start=… num=… limit=… - out-of-range slots not bound` | 绑定的个数越过该阶段的槽上限，只绑界内的部分。入口名随调用处变（`SetShaderResources`、`SetSamplers`、`SetConstantBuffers` 与 11.x 的 `VsSetConstantBuffers11_1` 一类），阶段名区分是哪一个阶段 | `Shader.cpp` 的 `TessClampSlots` |
| `SoSetTargets #N: REJECT slot out of range - SOTargets=… ClearTargets=… limit=… - out-of-range slots left untouched` | 流输出目标与紧跟其后要清的槽的个数越过 4；只绑与清到上限为止 | `Shader.cpp` 的 `SoSetTargets` |

- `XXX` 开头的行由同一个宏输出：前 8 次逐条，之后每 256 次一条，带次数（`Debug.h`）。
- 视口截断的行另有一套计数，限频口径相同（`Rasterizer.cpp`）。没有这一行表示传入的个数都在上限内；上限是 `caps.max_viewports` 与 `PIPE_MAX_VIEWPORTS`（16）的较小值。

## 排障

先看 UMD 日志的最后一行是哪个入口，再看崩溃事件的出错模块。日志止于某个入口，说明问题在它或它之后。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| dwm 反复崩溃，事件码 `0xc0000409`；UMD 日志最后一行是 `SetViewports` | 旧驱动只接受 1 个视口，运行时复位默认状态时传 `Num=0`、`Clear=0`，0 个也断言。驱动改存 16 组之后不再断言；日志里出现截断行说明前端与驱动的上限不一致 | 日志里找 `SetViewports #N: Num=… Clear=…, driver max_viewports=… -> nothing to set` 或 `-> passing`。有这行说明前端按 `caps.max_viewports` 与 `PIPE_MAX_VIEWPORTS` 的较小值截断；没有且日志止于 `SetViewports`，说明崩溃发生在进入驱动之前 | 前端按 `caps.max_viewports` 与 `PIPE_MAX_VIEWPORTS` 的较小值截断，0 个时不调驱动 |
| 绘制有提交，但像素全是清屏色或 0 | 没绑深度模板视图时，运行时给的默认深度模板态仍开着深度测试（LESS）与写深度。tile 深度从 0 起，z = 0 的片元在 early-ZS 被丢弃 | pandecode 里看 DCD 的 `Depth function: Less`，同一批的 FBD 没有 ZS 附件且 `Z Clear: 0.000000` | 深度模板态建三个变体，绑定时按当前视图选 |
| 绘制时访问违例，寄存器 `x19 = 0`，栈顶是 `panfrost_emit_vertex_data` | 没有输入布局的绘制（例如只靠 `SV_VertexID`）原先不绑顶点元素状态，panfrost 每次绘制都解引用它 | 反汇编窗口看 `ldr w8,[x19]`，`x19` 为 0 | 没有布局时也绑一份 0 元素的顶点元素状态 |
| 第一次调 `IASetVertexBuffers` 就崩溃，崩在发射顶点缓冲时 | 未绑的槽原先填静态 user 指针。user 指针只在驱动报告 `caps.user_vertex_buffers` 时合法，panfrost 发射顶点缓冲时断言它不是 user 指针 | 看崩溃时是哪个槽：未绑的槽有 `buffer.user` 非空、`buffer.resource` 为空 | 未绑的槽改指一块 4 KiB 全零缓冲，步长 0 |
| 深度测试关掉之后，深度附件仍被改写 | 前端原先原样把 `DepthWriteMask` 交给驱动，panfrost 按写掩码开深度写 | 采集 `GALLIUM_TRACE`，看 `depth_enabled` 为 0 时 `depth_writemask` 是不是 1 | 写掩码改成 `DepthEnable && DepthWriteMask` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）、[计算着色器](../../../d3d11/compute/README.md)（`D11-CS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：状态对象对照、各类状态的翻译与绑定、变体与销毁。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
