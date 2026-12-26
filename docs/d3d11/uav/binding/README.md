---
id: D11-UAV-BIND
title: 绑定
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavBindPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavBindPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Compute.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
---
# 绑定

计算侧与输出合并侧的可读写资源绑定、槽位约定与连续派发之间的可见性。

## 职责

- 负责：计算侧的 `pfnCsSetUnorderedAccessViews`，槽位按设备的功能等级取（11_0 为 8 个、11_1 为 64 个），含初始计数（`0xFFFFFFFF` 表示保持）`[SDK: um/d3d10umddi.h:2347-2348]`。
- 负责：输出合并侧的 `pfnSetRenderTargets`（11.0 版签名）收可读写资源：起始槽、个数与初始计数 `[SDK: um/d3d10umddi.h:2330-2345]`。
- 负责：11_1 与 12_x 设备上，把输出合并侧的同一批可读写资源与计数槽同时绑给顶点、外壳、域、几何与像素五个阶段；10_x 与 11_0 设备只绑像素阶段。
- 负责：输出合并侧按本批与运行时给的更新范围（`UAVRangeStart`、`UAVRangeSize`）的并集重绑，范围内、本批之外的槽解绑。
- 负责：把视图的图像模板绑到图像槽（`u#` 即图像槽号），把隐藏计数缓冲按着色器的映射表绑到紧排的着色器缓冲槽。
- 负责：连续派发之间，前一次派发对可读写资源的写与计数对后一次派发可见。
- 负责：建缓冲 UAV 视图时按用途设置标志：`AppendStructuredBuffer` 的视图用 `D3D11_DDI_BUFFER_UAV_FLAG_APPEND`，`ConsumeStructuredBuffer` 与 `IncrementCounter` 的视图用 `D3D11_DDI_BUFFER_UAV_FLAG_COUNTER` `[SDK: um/d3d10umddi.h:2247-2248]`。
- 不负责：视图的建与删，归[视图对象](../views/README.md)（`D11-UAV-VIEW`）。
- 不负责：清除与 `CopyStructureCount`，归[清除](../clear/README.md)（`D11-UAV-CLEAR`）与[计数器](../counters/README.md)（`D11-UAV-CNT`）。
- 不负责：视图格式的能力位，归[格式能力位](../format-caps/README.md)（`D11-UAV-FMT`）。
- 已有支撑：计算与片元两个阶段允许写内存，各提供 32 个着色器缓冲与 64 个图像槽；几何着色器模拟开着时顶点与几何阶段同样报 64 个图像槽、32 个着色器缓冲槽，关着时为 0（`panfrost_init_shader_caps`）`[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c]`。
- 已有支撑：图像与缓冲的绑定点已接上（`panfrost_set_shader_images`、`panfrost_set_shader_buffers`）`[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.c]`。
- 已有支撑：panfrost 的图像槽掩码是 64 位。描述符表的项数是最高已绑槽号加 1，槽 32～63 会发射。着色器按槽号取这一项。见[图像描述符表](../../fl11-1/uav-64/design.md)。
- 依赖：`D11-UAV-VIEW`（视图对象）。没有建出的视图，绑定无法进行。

## 计算侧的绑定

| 项 | 取值 | 依据 |
|---|---|---|
| 入口 | `pfnCsSetUnorderedAccessViews`：设备、起始槽、个数、视图句柄数组、初始计数数组（可为空） | `[SDK: um/d3d10umddi.h:2347-2348]` |
| 阶段 | `MESA_SHADER_COMPUTE` | — |
| 图像槽 | 第 `StartSlot + i` 号，`pipe_image_view` 原样取自视图对象 | `Uav.cpp` 的 `CsSetUnorderedAccessViews` |
| 计数槽 | 按计算着色器的映射表绑到紧排的槽 0、1、2……（最多 32 个），`pipe_shader_buffer` 指向 4 字节计数缓冲，偏移 0、大小 4 | [可读写资源的声明与读取 › 槽位约定](../../sm5/uav-load/README.md#槽位约定) |
| 初始计数 | 数组为空或某槽是 `0xFFFFFFFF` 时保持当前值；别的值写进计数缓冲 | `[SDK: um/d3d10umddi.h:2340-2341]` |
| 解绑 | 句柄为空或视图没建成时把图像槽绑空，映射表里对应的计数槽也绑空 | — |

- 图像槽原样用 D3D 的 `u#`：着色器把 `u#` 读成图像槽 `#`。计数槽不取 `u#`，按程序次序紧排——着色器缓冲槽只有 32 个而 `u#` 有 64 个，追加与消耗指令的槽号由翻译侧给出 [槽位约定](../../sm5/uav-load/README.md#槽位约定) 第 3 条，映射表存在着色器对象上。
- 换视图（本入口）与换着色器（`CsSetShader`）都按当前计算着色器的映射表重绑计数槽：前者的图像与计数一起绑，后者只重绑计数。映射表里没有对应视图的槽、以及上一张表用到而这一张没用的槽，都绑空。
- 没配计数缓冲的视图要把它的计数槽绑空。上一份计数留在槽里会被本次的着色器读到。
- 前端另存各阶段绑着的视图（`Device::uav_views`），只为了换着色器时能按新表取计数缓冲；`DestroyUnorderedAccessView` 把这些登记清掉。图像与计数缓冲的引用由 pipe 的状态持有，视图对象销毁不会留下野指针。
- 计算的 5 项状态刷新回调（含可读写资源那一项）本驱动一处也不调，与 VS / PS / GS 相同：设状态入口里立即绑给 pipe，不保留待重送的状态 `[SDK: um/d3d10umddi.h:6867-6871]`。

### 初始计数怎么写

初始计数是绑定参数，不是视图参数。绑定时把它写进视图的隐藏计数缓冲（4 字节的 `R8_UINT` 缓冲，布局见[视图对象](../views/README.md)的"隐藏计数缓冲"一节）。

| 情形 | 做法 |
|---|---|
| 有 `clear_buffer` 的屏（panfrost、llvmpipe） | 调 `pipe->clear_buffer` 在偏移 0 写 4 字节 |
| 只有 `buffer_map` 的屏（softpipe） | 映射计数缓冲写 4 字节再解映射 |

- 用 `clear_buffer` 而不是自己映射：panfrost 的写映射按 `valid_buffer_range` 判这段有没有被 GPU 写过。计数缓冲绑成着色器缓冲之后，驱动在发描述符时就把范围记成有效 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c:1156]`。这时上一批若还在执行，panfrost 给这次写换一块新 BO，旧 BO 留给那一批（`pan_resource.c` 的 `create_new_bo` 分支）。CPU 直接写同一块 BO 会与上一批的原子加并发，计数会丢。
- softpipe 不设 `clear_buffer`（`sp_context.c`）。软件屏在 CPU 上按程序顺序执行，映射写没有并发问题。
- 回退路径映射失败时记一行原因（对象是入口名，字段是缓冲字节数，取值是初始计数），这一次的初始计数丢弃。`clear_buffer` 路径在 `u_default_clear_buffer` 内部才映射，映射失败时函数直接返回，前端察觉不到这次丢弃 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_transfer.c:42]`。

## 输出合并侧的绑定

11.0 的 `pfnSetRenderTargets` 在 10.x 的四个参数之后多了六个可读写资源参数：视图句柄数组、初始计数数组、起始槽 `UAVStartSlot`、个数 `NumUAVs`，以及"含绑空在内的全部更新槽"的起点 `UAVRangeStart` 与个数 `UAVRangeSize` `[SDK: um/d3d10umddi.h:2330-2346]`。运行时只在 11_0 起的功能等级上传非 0 的 `NumUAVs`。

11.1 起，这一批 UAV 不只为像素着色器可见：运行时用同一个 OM 的 UAV 段把同一批 `u#` 交给顶点、外壳、域、几何与像素五个阶段 `[SDK: um/d3d11.h:7968、:8883]`。前端按设备等级决定绑给哪些阶段（`UavBindPolicy.h` 的 `OutputMergerUavStages`）：11_1 与 12_x 绑五个阶段，10_x、11_0 与表外等级只绑像素。

| 项 | 取值 | 依据 |
|---|---|---|
| 入口 | `pfnSetRenderTargets`（11.0 签名；11.1 表同槽同类型） | `[SDK: um/d3d10umddi.h:2330-2345]` |
| 阶段 | 11_1 与 12_x：`MESA_SHADER_VERTEX`、`MESA_SHADER_TESS_CTRL`、`MESA_SHADER_TESS_EVAL`、`MESA_SHADER_GEOMETRY`、`MESA_SHADER_FRAGMENT`；10_x 与 11_0：只有 `MESA_SHADER_FRAGMENT` | `UavBindPolicy.h` 的 `OutputMergerUavStages` |
| 更新段 | `[UAVStartSlot, +NumUAVs)` 与 `[UAVRangeStart, +UAVRangeSize)` 的并集，按该等级的槽数钳位 | `UavBindPolicy.h` 的 `OmUavUpdateRange` |
| 图像槽 | 更新段里在本批内的第 `UAVStartSlot + i` 号取视图对象的 `pipe_image_view`，不在本批内的槽绑空 | `Uav.cpp` 的 `UavBindOutputMerger`；`OmUavBatchIndex` |
| 计数槽 | 按该阶段当前着色器的映射表绑到紧排的槽，`pipe_shader_buffer` 指向 4 字节计数缓冲 | [可读写资源的声明与读取 › 槽位约定](../../sm5/uav-load/README.md#槽位约定) |
| 初始计数 | 数组为空或某槽是 `0xFFFFFFFF` 时保持当前值；别的值写进计数缓冲 | `[SDK: um/d3d10umddi.h:2333-2336 的注释]` |
| 解绑 | 句柄为空或视图没建成时把图像槽绑空，映射表里对应的计数槽也绑空 | — |

- 渲染目标、深度模板视图照旧走 10.x 的 `SetRenderTargets`：`ClearSlots` 就是 10.x 的 `ClearTargets`。
- 本批之外被解绑的槽只经 `UAVRangeStart` / `UAVRangeSize` 传达：功能规范的同一 DDI 写本批之外的槽"all others unbound" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:3240-3256]`。`NumUAVs` 为 0 而范围非空时，范围内的槽全部解绑。例如先绑 3 个、再绑 1 个时，运行时给的范围覆盖上一次的 3 个槽，本批之外的 2 个槽被解绑。
- `NumUAVs` 与 `UAVRangeSize` 都为 0 时不修改 UAV 状态（API 的 `D3D11_KEEP_UNORDERED_ACCESS_VIEWS`，或 `OMSetRenderTargets` 不涉及 UAV）。这条路径 `SetRenderTargets` 之后立即返回，不写日志，dwm 每帧走的就是它。
- 每个阶段的图像槽与计数槽各绑一次，各阶段共用同一批视图。初始计数属于视图而不属于阶段：同一批视图的计数缓冲只有一个，初始计数因此只写一次。
- 初始计数、计数槽与解绑的写法与计算侧同一套代码：`UavBindOutputMerger` 复用 `UavWriteInitialCount`，计数槽由 `UavBindCounterSlots` 按该阶段当前着色器的映射表绑。换顶点、外壳、域、几何或像素着色器时各按新表重绑该阶段一次。

## 槽位上限与拒绝

| 项 | 11_0 | 11_1 |
|---|---|---|
| 每个阶段的 UAV 槽数 | 8 | 64 |
| 输出合并侧的渲染目标加可读写资源 | 8 | 64 |
| 计数槽（着色器缓冲） | 紧排的槽，最多 32 个 | 同左 |
| 当前实现 | 按等级取槽数；图像槽 8 或 64，计数槽按映射表紧排 | 同左 |

- 11_0 的槽数取自 `D3D11_PS_CS_UAV_REGISTER_COUNT` `[SDK: um/d3d11.h:842]`，11_1 的取自 `D3D11_1_UAV_SLOT_COUNT` `[SDK: um/d3d11.h:1054]`。WDK 头只在 SAL 注解里引用后者，驱动里没有这个宏，槽数在 `UavBindPolicy.h` 里写常量。
- `NumViews` 为 0 时不绑、不写日志：运行时用它表示"这一段没变"。
- 起始槽就越界（`StartSlot >= 该等级的槽数`，11_0 是 8、11_1 是 64）时一个槽都不绑，记一行 `REJECT`。
- 个数越过阶段上限时钳到还剩的槽，记一行 `CLAMP`。运行时保证范围合法，这两条是防御。
- 输出合并侧的渲染目标与可读写资源共用该等级的槽：11_0 是 8 个，API 侧的 `UAVStartSlot` 范围是 0～7、`NumUAVs` 是 0～(8 - `UAVStartSlot`)；11_1 是 64 个 `[SDK: um/d3d11.h:7968]`。前端按"渲染目标个数 + `NumUAVs` 超过该等级的槽数"再检一次，超了这批 UAV 一个都不绑，日志写出两个个数、合计、上限与起始槽。运行时在 API 层就拦住这种组合，这条是防御。
- 计数槽不再按 `u#` 取号，也不再受"槽号超过 31 就绑不上"的限制：映射表已经把 32 个以内的计数器紧排到 0～31。翻译侧超过 32 个计数器时建着色器就失败了（原因写着色器类型、`u#` 与上限），走不到绑定。

入口是 void，回不了错，拒绝只写日志。日志按"拒绝要写原因"记对象、字段与取值，每种原因各一个限频计数器（前 3 次全打，之后每 1024 次一行）：

```
CsSetUnorderedAccessViews #1: REJECT start=8 num=1 device=11_0 uav slots=8 - nothing bound
CsSetUnorderedAccessViews #1: CLAMP start=7 num=2 device=11_0 uav slots=8 - binding 1 views
SetRenderTargets11 #1: REJECT 4 RTVs + 5 UAVs = 9 OM resources (device=11_0, limit 8, start slot 4) - no UAVs bound
SetRenderTargets11 #1: REJECT start=8 num=1 device=11_0 uav slots=8 - nothing bound
SetRenderTargets11 #1: CLAMP start=6 num=4 device=11_0 uav slots=8 - binding 2 views
```

## 连续派发之间的可见性

D3D11 要求前一次派发对可读写资源的写、以及追加与消耗计数器的改动，对后一次派发可见。前端不插屏障，靠驱动侧的批边界：

1. panfrost 的 `launch_grid` 在派发前后各 flush 一次全部批 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c:4768、:4773]`。一次派发就是一批。
2. 每批提交都挂在 VM 时间线的新点上，GPU 执行新批前等前一个点（`pan_csf.c` 的 `csf_submit_batch`）。因此后一次派发开始时，前一次派发的写与计数缓冲的原子加都已落地。
3. 同一资源的读写在批之间也有处理：panfrost 按批记读写集合，读一个还有写者的资源时先提交写者批（`pan_job.c` 的 `panfrost_batch_update_access`）。
4. 软件屏按程序顺序在 CPU 上执行，没有这个问题。

- 前端不在 `Dispatch` 里调 `memory_barrier`：panfrost 实现了该钩子，调用会 flush 全部批；但 `launch_grid` 前后已各 flush 一次，前端不再额外插屏障。真正的顺序由上面的批与时间线保证，依据写在 `Compute.cpp` 的 `Dispatch` 注释里 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.c:1254-1258、:1489]`。
- 判据是探针的 `cs_chain`：第一次派发把 64 个字写进缓冲，解绑后同一缓冲改接 SRV，第二次派发读它写另一个缓冲，逐字比对正确。
- 绘制之间同理：D3D11 要求前一次绘制的可读写资源写对后一次绘制可见。绘制走的是同一套批与读写集合（上表第 3、4 条），前端不额外插屏障。像素阶段的判据是探针的 `uav_ps`：绘制后解绑，读回 4096 个纹素与期望值逐字一致。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Uav.cpp` | `CsSetUnorderedAccessViews`、`UavBindOutputMerger`、`UavWriteInitialCount`；按映射表重绑的 `UavBindCounterSlots`（映射表由 `Shader.cpp` 的 `ShaderStoreTranslationInfo` 存进着色器对象）；拒绝与钳位日志 |
| 同目录 `OutputMerger.cpp` | `SetRenderTargets11`：先走 10.x 的渲染目标与深度模板视图，再把六个 UAV 参数转 `UavBindOutputMerger` |
| 同目录 `UavBindPolicy.h` | 纯逻辑：槽范围折算、输出合并侧的更新段（`OmUavUpdateRange`、`OmUavBatchIndex`）、初始计数是否写、计数器映射表折成按槽的绑定表 |
| 同目录 `UavBindPolicy_test.cpp` | 上者的 PC 单测 |
| 同目录 `Shader.cpp` / `Compute.cpp` | 各建着色器入口存映射表；`VsSetShader`、`GsSetShader`、`PsSetShader`、`CsSetShader` 换着色器时按表重绑 |
| 同目录 `Compute.cpp` | `Dispatch` 的注释写明可见性的依据 |
| 同目录 `Device.cpp` | 把 `pfnCsSetUnorderedAccessViews` 接到 11.1 表 |
| 同目录 `State.h` | `UnorderedAccessView` 的图像模板与计数缓冲；`Shader::uav_counter_map`、`Device::uav_views` 与 `uav_counter_slots` |

## 测试

- PC 单测 `d3d10umd_uav_bind`（`src/panfrost/lib/kmod/meson.build`）：11_0 的 8 槽与 11_1 的 64 槽各核一遍，含 0 个视图、起始槽越界、个数越过上限、正好用满最后一个槽；初始计数的空数组、`0xFFFFFFFF`、0、3 与 `0x7FFFFFFF`。输入取自探针 `fl11probe -uav` 的实际值（`uav_initial_count` 用 3 与 `0xFFFFFFFF`）。
- 同上的单测另核计数器映射表（第七组）：表为空、整张未用、`u0` 一个计数器、`u7`/`u2` 依次用（槽 0/1）、`u63` 取槽 0、32 个计数器占满 0～31、表里的槽号超出 32 个、最大已用槽之前的空槽。输入取自翻译单测 `d3d10umd_shader_sm5` 的 `counters_order`、`counters_u63`、`counters_32` 的实际结果。
- 整链 `fl11probe -swdll <x64 DLL> -cs`：`RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0`。`cs_ids`、`cs_1024`、`cs_tgsm`、`cs_indirect`、`cs_cb_offset`、`cs_srv`、`cs_zero`、`cs_chain`、`cs_stats` 全过。
- 整链 `fl11probe -swdll <x64 DLL> -uav`：`RESULT pass=12 fail=0 skip=0 exit=0 fl=11_0`。`uav_raw`、`uav_structured`、`uav_typed`、`uav_3d_array`、`uav_atomics`、`uav_ps`、`uav_append`、`uav_initial_count`、`uav_clear` 通过（另有 `compare_selfcheck`、`device_created`、`uav_fmt`）。
  - `uav_ps` 通过：一个渲染目标加起始槽 1 的一个 `RWTexture2D`，像素着色器写满 4096 个纹素，与本项目设备、WARP 参照和期望值逐字一致。输出合并侧未接时，这一项的哨兵探测（RWTexture2D 全是预填哨兵）会记 `SKIP`。
  - `uav_append`、`uav_initial_count` 通过：`CopyStructureCount` 两次读到的计数是 64 与 0，后者读到 7，见[计数器](../counters/README.md)。
  - `uav_clear` 通过：缓冲与纹理的清除内容逐字节一致，见[清除](../clear/README.md)。
  - `uav_typed` 的九个变体通过：五个只写格式（`R32_FLOAT`、`R32_UINT`、`R32_SINT`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`）、三个 R32 读改写与一个 `R8G8B8A8_UINT` 读改写（四个字节都写回）。`RWTexture2D<float4>` 的写入不带格式，四个分量按视图的格式转换，规则见[有类型 UAV 的格式](../design.md)。
  - `R8G8B8A8_UNORM` 变体按视图格式读回四个通道。写入指令带 `PIPE_FORMAT_NONE`，四个分量都交给图像描述符转换，规则见[有类型 UAV 的格式](../design.md)。
  - 离线着色器工具 `d3d10umd_shader_test --nir` 编 `R8G8B8A8_UNORM` 变体的着色器，最后一条写入是 `ST_CVT.slot1.v4.auto.end @r6:r7:r8:r9`（四个寄存器）。
- `fl11probe -warp -cs` 与 `-warp -uav` 全过（`pass=11`、`pass=12`，`fail=0`），说明探针的期望值本身没问题。
- 不设功能等级开关时，`-swdll` 建 11_0 设备失败：`TEST device_created FAIL dut hr=0x887a0004`，探针退出码 1。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->

## 术语

- UAV：无序访问视图，D3D 的 `u#`。
- 图像槽：`TGSI_FILE_IMAGE` 的槽位，`u#` 落在这里。
- 着色器缓冲槽：`TGSI_FILE_BUFFER` 的槽位，追加与消耗计数器落在这里。
- 隐藏计数缓冲：带追加或计数标志的视图配的 4 字节缓冲，存一个 32 位元素计数。
- 初始计数：绑定时写进隐藏计数缓冲的值，`0xFFFFFFFF`（API 的 -1）表示保持当前值。
