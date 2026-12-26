# 功能等级的参考

本文件写开关、日志行原文与出现时机，以及本模块对外与对内的接口。检查表与判定次序见 [design.md](design.md)。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_D3D12_LEVEL` | 进程的环境变量 | `core`、`generic`、`11_0`；`11_1`、`12_0` 与其它取值写一行原因后按不设处理 | 未设（上限 `11_0`） | `OpenAdapter12` 放行之后读一次，存进适配器对象；最终等级在硬件事实填好之后算一次 |
| `RK_D3D12_COMPUTE_ONLY` | 进程的环境变量 | `0`、`1`；其它取值写一行原因后按 `0` | `0` | 同上 |

- `RK_D3D12_LEVEL` 只作上限：最终等级是逐项最高档与它的较小者；未设时上限是缺省 `11_0`。只计算开关为真时最终等级不高于 `1_0_CORE`。
- 取值的大小写敏感：`CORE` 是非法值。
- 两个开关都由 `GetEnvironmentVariableA` 读进 32 字节的缓冲：取值为空或长于 31 个字符时读不到完整取值，按未设处理，不写原因行。
- `11_0` 是测试开关，用于把等级限制到 11_0 观察运行时的行为。`11_1` 与 `12_0` 当前不被接受，按不设处理，等级仍是缺省上限 11_0。
- 最终等级与只计算开关的生效值、1006 回答的光线追踪层级写进适配器打开的关键行：`… caps level=<最终等级> compute_only=<0|1> shader_asm=<0|1> rt=<值>`。`shader_asm=` 是着色器注释的反汇编开关，`rt=` 是 1006 回答的 `RaytracingTier`（后端报光追管线时为 11，否则为 0）；整行见[适配器入口的参考](../adapter/reference.md)。
- 光线追踪层级没有开关：1006 的 `RaytracingTier` 按后端报不报光追管线回答 11 或 0。层级 1.1 的内容已全部实现：内联光线查询、经 `ExecuteIndirect` 的 `DispatchRays`、`AddToStateObject`、`GeometryIndex()`、两个跳过图元的光线标志、管线配置 1 与七种顶点格式 [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:3209-3212]。回答 11 之后两条一致性下限随之生效：报光追要报着色器模型 6.3，报层级 1.1 要报 6.5，本驱动报出的最高档是 6.9。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `fl check: <档> pass` | 这一档的全部项满足 | 每次打开适配器，每档一行 |
| `fl check: <档> unmet item=<项> field=<字段> need=<值> have=<值>` | 这一档的第一条不满足的项 | 同上；`<项>` 是本档的日志名，`<字段>` 是判定输入里的字段名，`need` 与 `have` 是十进制数（掩码与等级按数值写） |
| `fl check: <档> skipped (below <档>)` | 这一档低于前面某一档，未判定 | 同上 |
| `fl level: items=<档> switch=<开关原文或 unset> compute_only=<0\|1> answer=<档>` | 逐项最高档、开关原文、只计算开关与最终等级 | 每次打开适配器一行，写在三行判定行之后 |
| `caps switch: RK_D3D12_LEVEL=<原文> caps the feature level at <档>` | 设了开关时写出它的上限：`<档>` 是开关本身的档；逐项最高档更低时最终等级更低（例如 `12_0` 的最终等级仍是 11_1），最终等级见 `fl level` 行的 `answer=` | 每次调用 `d3d12_caps_read_switches` 一行：打开适配器时一行；每台设备第一次取平铺资源层级时、建设备后的核对写不一致行时、建离线编译设备时各再写一行。开关未设时不写 |
| `caps switch: RK_D3D12_LEVEL="<原文>": unknown value, ignored (accepted: core, generic, 11_0; the level stays <等级>)` | 开关取值无法识别，按不设处理，上限仍是缺省值 | 只写第一次，之后计数 |
| `caps switch: RK_D3D12_COMPUTE_ONLY="<原文>": unknown value, use 0 (accepted: 0, 1)` | 只计算开关的取值无法识别 | 只写第一次，之后计数 |
| `pfnGetCaps: Type=1006 OutputMergerLogicOp=TRUE: GPU id 0x<值> is arch <号>, PanVK reports logicOp and the internal device enables it; the blend translation maps all 16 logic operations` | 1006 的逻辑运算能力报真 | 只写第一次 |
| `pfnGetCaps: Type=1006 OutputMergerLogicOp=FALSE: the adapter private info carries no GPU id (hw.valid=0), the GPU architecture is unknown, PanVK reports logicOp on arch 10 only` | 没有硬件事实，逻辑运算报假 | 只写第一次 |
| `pfnGetCaps: Type=1006 OutputMergerLogicOp=FALSE: GPU id 0x<值> is arch <号>, PanVK reports logicOp on arch 10 only` | 架构不是 10，逻辑运算报假 | 只写第一次 |
| `pfnGetCaps: Type=1082 SupportedSampleCountsWithNoOutputs=0: hw.valid=<0\|1> arch=<号>, this driver has no measured sample counts for rendering without attachments (architecture 10 reports 0x1d); the runtime requires 1, 4, 8 and 16 from feature level 11_1` | 无输出渲染的采样数报 0（架构不是 10，或没有硬件事实） | 只写第一次 |
| `pfnGetCaps: Type=1082 answer <摘要> does not pass the D3D12 runtime check for driver level <档>: <校验串>; the runtime fails device creation with DXGI_ERROR_DRIVER_INTERNAL_ERROR (0x887a0020)` | 1082 的回答不满足运行时对本驱动等级的判定 | 只写第一次；现在的取值在 11_0 与 11_1 上都通过，这一行不应出现 |
| `pfnCreatePipelineState: graphics pipeline state <p>: <说明>; the pipeline state is built` | 强制采样数与多重采样目标或深度模板同用的规范未定义组合；说明为 `ForcedSampleCount=<值> with SampleDesc.Count=<值> is undefined, ForcedSampleCount ignored` 或 `ForcedSampleCount=<值> with a depth-stencil view or depth/stencil test is undefined, drawing anyway` | 每进程每种原因一行 |
| `panvk_d3d12: set forced sample count rejected: logical device is <NULL\|valid>, command buffer is <NULL\|valid>, requested value <值>` | 逻辑设备或命令缓冲为空，入口拒绝 | 只写第一次 |
| `panvk_d3d12: set forced sample count rejected: gpu_id 0x<值> is arch <号>; this file reads the v10 command buffer` | 运行中的设备不是 v10，入口拒绝 | 只写第一次 |
| `panvk_d3d12: set forced sample count: command buffer <p> requested value <值> is not 0, 1, 4, 8 or 16; recorded as 0 (logged once per process)` | 取值不合法，按 0 记 | 只写第一次 |
| `panvk_d3d12: set forced sample count: command buffer <p> is inside a render pass whose ForcedSampleCount is <旧值>; the new value <新值> is not applied, start a new render pass to change it (logged once per process)` | 通道已开，取值不能改，保留通道里的取值 | 只写第一次 |
| `panvk: framebuffer ForcedSampleCount=<值> descriptor=<值> fb_samples=<值> (logged once per value)` | 取值到达发射处；`ForcedSampleCount` 是命令缓冲上的取值，`descriptor` 是帧缓冲描述符的取值（取值 1 配单采样目标时归 0），`fb_samples` 是帧缓冲的采样数 | 每进程每种取值组合一行；两个取值都是 0 时不写 |
| `panvk: ForcedSampleCount>1 with a render target: fragment coverage widened to all samples` | 片元段的覆盖掩码已加宽 | 只写第一次 |
| `panvk_d3d12: graphics shader compile: fragment entry_point "<入口>" writes SV_Coverage (NIR output FRAG_RESULT_SAMPLE_MASK), ForcedSampleCount=<值> with <个数> color render targets does not widen the coverage mask; the shader's own coverage output is kept` | 片元段自己写覆盖，未加宽 | 只写第一次 |
| `d3d12_cmd_pass_open_for_draw: command list <p>: rendering pass split on ForcedSampleCount <旧值> -> <新值>` | 取值变化，通道结束并以加载方式重开 | 第一次是关键行；同一对取值之后只在详细开关下写 |
| `d3d12_cmd_pass_open_for_draw: command list <p>: the explicit render pass keeps ForcedSampleCount=<旧值>, the draw asked for <新值>; the value cannot change inside an explicit render pass` | 显式通道里取值不同，沿用开始时的取值 | 同一对取值只写第一次 |
| `fl check: device caps differ from the adapter verdict: <字段> adapter=<值> device=<值>; the runtime already uses level <档>` | 建设备后的核对不一致 | 每项每进程一行 |
| `pfnCreateDevice: the backend did not report the graphics capabilities of the internal device (<原因>), the device capabilities (dev <p>) cannot be checked against the adapter verdict` | 取不到设备一侧的图形能力，不做核对 | 只写第一次；原因为 `returned false` 或 `is not set` |
| `<入口>: this build has no command backend to set the forced sample count, command list <p>: ForcedSampleCount=<值> is not handed down, the rendering pass is not opened, report E_FAIL (0x80004005)` | 后端表没有强制采样数入口，取值无法下发；命令列表按后端失败处理（`E_FAIL`） | 只写第一次 |
| `<入口>: command list <p>: backend cmd_set_forced_sample_count returned HRESULT 0x<码> for ForcedSampleCount=<值>` | 后端下发取值失败，调用方按后端失败处理 | 只写第一次 |

- 三行判定行（`fl check`，每档一行）与最终行（`fl level`）共四行，在每次打开适配器时写一组，与 `OpenAdapter12` 的关键行同一时机。运行时重建适配器时再写一组。
- 下发强制采样数的两行里，`<入口>` 是下发取值的函数：绘制前开通道或切分时是 `d3d12_cmd_pass_open_for_draw`，结束通道把取值归 0 时是 `d3d12_cmd_pass_end`。
- `fl check` 的 `<档>` 取 `11_0`、`11_1`、`12_0`；`fl level` 的 `items=` 是逐项最高档，`answer=` 是最终等级，两者可能不同。
- 设备一侧的图形管线建成行另带四个字段：`forced-samples=` 是光栅化描述的原值，`fsc-forced=` 是计划交给后端的取值，`fsc-widen=` 是加宽位，`fsc-no-attach=` 是无附件渲染的采样数。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_caps_read_switches` | `OpenAdapter12`；`d3d12_reserved.c`（每台设备第一次取平铺资源层级时）；`d3d12_device.c`（建设备后的核对写不一致行时）；`d3d12_compile_device.c`（建离线编译设备时） | 入：开关快照指针。无返回值 | 读能力回答的两个实验开关（`RK_D3D12_LEVEL`、`RK_D3D12_COMPUTE_ONLY`）、三个着色器模型诊断开关、渲染通道开关 `RK_D3D12_RPASS` 与 PanVK 的光追开关 `RK_VK_RT`，判定原文并写原因行 |
| `d3d12_caps_level_decide` | `OpenAdapter12` | 入：开关快照（硬件事实已填好）。无返回值 | 组装判定输入、算两次最终等级、写三行判定行与最终行，把最终等级写回快照 |
| `d3d12_caps_level_compute`（声明在 `d3d12_reserved.h`） | `d3d12_reserved.c` | 入：开关快照（硬件事实已填好）。无返回值 | 与 `d3d12_caps_level_decide` 同一两遍判定，把最终等级写回快照；不写判定行 |
| `d3d12_caps_fl_inputs` | `d3d12_caps_level_decide`、`d3d12_caps_level_compute`；`d3d12_device.c` 的等级重算；单测 | 入：开关快照与输出结构。无返回值 | 从各能力回答的同一来源取判定输入；不写原因行（行首留给各回答路径）。`typed_uav_formats` 恒填 0 |
| `d3d12_fl_decide` | `d3d12_caps_level_decide`、`d3d12_caps_level_compute`；`d3d12_device.c` 的等级重算；单测 | 入：判定输入；出：三档结论与最高档。无返回值 | 按档、档内按项判定；低档不满足时更高档置跳过 |
| `d3d12_fl_final_level` | `d3d12_caps_level_decide`、`d3d12_caps_level_compute`；`d3d12_device.c` 的等级重算；单测 | 入：逐项最高档、开关上限、开关是否被认出、开关是否设了、只计算开关；返回最终等级 | 三者取最小；未认出的开关按 `1_0_CORE`；低于 11_0 时只落在 `1_0_CORE`（`generic` 除外） |
| `d3d12_fl_binding_tier_allowed` | 单测 | 入：最终等级与要报的绑定层级；返回能否报 | 层级 3 要求等级不低于 11_1；层级 1 与 2 不要求。1006 的回答不调用本函数，按 `d3d12_caps_rules.h` 的 `d3d12_caps_bind_tier` 判同一条件（等级低于 11_1 时报 2） |
| `d3d12_fsc_decide` | 建管线状态；单测 | 入：`ForcedSampleCount`、`SampleDesc.Count`、非空颜色渲染目标个数、有无深度模板附件、深度或模板测试是否开着、片元段是否写覆盖（建管线状态时一律传假）；出：计划。无返回值 | 按 [design.md](design.md) 的五条填计划（交给后端的取值、无附件采样数、是否加宽、未定义组合的说明） |
| `d3d12_fsc_no_attachment_sample_counts` | 建管线状态的采样数校验、1082 的回答、单测 | 入：架构号；返回无附件渲染可用的采样数掩码 | 架构 10 返回 `0x1d`；其它架构返回 0，调用方退回格式能力 |
| `d3d12_device_forced_sample_count_path`（声明在 `d3d12_caps.h`） | 判定输入的组装；建设备后的核对 | 无参数；返回 1 表示本构建的后端表有强制采样数入口 | 读编译期的后端表，不建设备 |
| 后端表 `cmd_set_forced_sample_count` | `d3d12_cmd_pass.c`：绘制前开通道或切分时下发取值，结束通道时归 0 | 入：设备、命令缓冲、取值（0、1、4、8、16）；返回 `HRESULT` | 实现在 `d3d12_device_panvk.c`，直接调 PanVK 的入口；单测的假后端记下最后一次取值 |

- 判定头 `d3d12_fl_rules.h` 与计划头 `d3d12_fsc_rules.h` 都是 header-only，不引 `windows.h`、`d3d12umddi.h` 与 Vulkan 头，单测直接包含。
- 等级数值与 `D3D12DDI_3DPIPELINELEVEL` 相同：`1_0_GENERIC` 为 1、`1_0_CORE` 为 2、`11_0` 为 10、`11_1` 为 11、`12_0` 为 12。
