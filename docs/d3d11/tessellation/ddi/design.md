# 外壳与域着色器建与绑定入口的设计

本文件写外壳（hull shader，hs_5_0）与域（domain shader，ds_5_0）两个阶段在 DDI 上的建、删、私有区大小、绑定与补丁拓扑的流程、约束与设计选择。

## 概述

外壳与域的三个建入口在 11.0 设备函数表的 11.0 新增段里；11.1 表里这三项的签名又变（签名结构换成 `D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES`）。按 11.1 槽的类型写一份实现，两个接口版本共用（本驱动收的三个接口里运行时实际选 `0x000b000f`，11.0 只有不支持 11.1 的旧运行时才会选）`[SDK: um/d3d10umddi.h:2299-2304、:2796-2801]`。

| 层 | 做什么 | 代码 |
|---|---|---|
| 判定 | 程序类型、屏的阶段能力、三段签名的条数、绘制前的补丁检查 | `TessShaderPolicy.h`（纯逻辑） |
| 前端 | 清对象、拷签名、调翻译与 pipe 的建状态入口、失败出口；补丁拓扑的落值与绘制前的检查调用 | `Shader.cpp`、`InputAssembly.cpp`、`Draw.cpp` |
| pipe | 外壳与域各一个建状态入口，与几何着色器的 `create_gs_state` 同形；`set_patch_vertices` 收每补丁控制点数 | `src/gallium/include/pipe/p_context.h` |

三段签名（输入、输出、补丁常量）各含一个条目数组与条数 `[SDK: um/d3d10umddi.h:2004-2034]`；条目是 11.1 表的 `D3D11_1DDIARG_SIGNATURE_ENTRY2`（多了 `Stream`、`RegisterComponentType`、`MinPrecision` 三个字段）`[SDK: um/d3d10umddi.h:2658-2669]`。运行时只在建设备函数调用期间保证这块内存有效，创建入口要深拷。

签名有一个消费者：翻译层。普通控制点输入与输出在字节码里没有系统值名字（fxc 只写 `dcl_input v[..][..]`、`dcl_output o..`），翻译层按签名的输入、输出两段配对语义与分量，隐式直通只按这两段搬；第三段（补丁常量）是外壳补丁阶段 `o#` 与合并阶段、域的 `vpc#` 共用的（寄存器, 分量）映射表的数据来源（[外壳着色器](../../sm5/hull/design.md)的 `D11-SM5-HULL-FAC`）。外壳与域的建入口不走 10.x 的翻译入口，走带签名的 `Shader_tgsi_translate_tess`（mesa `ShaderTGSI.h`），把 `pSignatures` 原样传进去；签名只在建设备函数调用期间有效，翻译不保存它，着色器对象上的那份拷贝仍按上面一条进私有区。10.x 各阶段的翻译入口照旧不收签名（那份 `D3D11_1DDIARG_STAGE_IO_SIGNATURES` 转成 10.x 形状后没有消费者）。配对的规则与分量掩码的用法见[外壳着色器](../../sm5/hull/design.md)与[域着色器](../../sm5/domain/design.md)（`D11-SM5-HULL-PASS` 的隐式直通一节）。

## D11-TESS-DDI-CREATE 建与删

### 触发条件

应用以 11.0 或 11.1 接口建设备后调用 `CreateHullShader`、`CreateDomainShader`；运行时在此之前调 `CalcPrivateTessellationShaderSize`，销毁时调共用的 `DestroyShader`。

### 流程

1. `CalcPrivateTessellationShaderSize` 返回着色器对象加三段条目的字节数（`TessShaderPolicy.h` 的 `PrivateSize`）。条数按 64 位累加再折回 `size_t`，超上限的坏条数不会把 32 位档（x86）的大小回绕成小值。
2. `CreateHullShader`、`CreateDomainShader` 先把整个着色器对象清零。运行时给的私有内存不清零（与计算着色器的建同一做法）：签名指针不能留旧值，拒绝出口之后绑定与删除都无害。
3. 程序类型判定：字节码首字的高 16 位是程序类型（外壳 3、域 4）`[SDK: um/d3d11TokenizedProgramFormat.hpp:71-73]`。外壳建入口只收 hs（3），域建入口只收 ds（4），其它程序类型（含保留值 `D3D11_SB_RESERVED0`）拒绝并写收到的类型值。版本门槛（只认 5.0）在翻译层的头部放行。
4. 屏的阶段能力判定：pipe 的建状态钩子为空，或屏报的该阶段能力为 0（`pipe_shader_caps` 的 `max_instructions` 为 0 表示阶段不支持），两者占一即拒绝。软件屏 softpipe 的两个阶段钩子与能力都没有；panfrost 的两个阶段能力全 0。
5. 签名条数判定：每段上限 32（D3D 的输入、输出与补丁常量各 32 个寄存器，外壳与域同一上限）。越界拒绝并写段名、收到的条数与上限。
6. 签名拷贝：三段条目按输入、输出、补丁常量的次序拷进私有区尾部（着色器对象之后），条数与三个指针记在着色器对象上。这块内存是运行时按 `CalcPrivateTessellationShaderSize` 的结果分配的，对象生命周期内有效，删除入口不释放。
7. 翻译与建状态：带签名的翻译入口 `Shader_tgsi_translate_tess`（mesa `ShaderTGSI.h`）把三段签名传进翻译层后翻成 TGSI，pipe 的 `create_tcs_state` / `create_tes_state` 建状态。翻译失败或建状态失败走与 VS / PS / GS 相同的失败出口（`ShaderCreateFailed`：限频行带字节码哈希与原因，原因取自翻译器或 `tgsi_to_nir`）。
8. `DestroyShader` 按着色器对象上记的阶段调 `delete_tcs_state` / `delete_tes_state`。DDI 没有单独的外壳 / 域销毁入口，运行时对两种着色器都调 `pfnDestroyShader` `[SDK: um/d3d10umddi.h:1555、:2525、:2911]`。

### 约束

- 建着色器的入口经 `pfnSetErrorCb` 只报 `E_OUTOFMEMORY`。运行时把这个码当资源不足，其它码当致命错误移除设备；桌面合成运行在本驱动上，移除设备就是整个桌面消失。真实原因写日志。
- 翻译前拒绝的三种输入（程序类型、阶段能力、签名条数）各写一行带取值的原因，然后走同一失败出口。这些输入没有消费者，先翻译是白做一遍。
- 屏没有外壳或域阶段时创建被拒，不翻译、不拷签名。签名与翻译的消费者都在这两个阶段的执行路径上。
- 签名条目数上限 32 按段核，不夹到合法值：超出的条目没有寄存器可放，夹小了会改应用的语义。
- 私有区尾部的布局（次序输入、输出、补丁常量）在 `PrivateSize` 与拷贝函数两处一致；两处不一致时创建会写越界。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 签名条目放私有区尾部，大小按条数计算 | 条数最多 96 条（三段各 32），其余阶段的着色器对象不为此膨胀 | 在 `Shader` 结构里放 32×3 的定长条目数组：所有阶段的着色器对象多约 1.5 KiB，与 D3D 上限绑死 | `[SDK: um/d3d10umddi.h:2004-2034]` |
| 程序类型在建入口判定，版本在翻译层判定 | 类型决定阶段归属，走错阶段（例如把 vs_5_0 送进外壳建入口）翻译不会失败；版本检查翻译层已有（hs_4_0 在头部放行回错） | 两道都在建入口核：版本判定要在两处维护同一口径 | `[SDK: um/d3d11TokenizedProgramFormat.hpp:71-73]` |
| 阶段能力用钩子与 `max_instructions` 双重判定 | 钩子为空表示 pipe 没有建状态的入口；能力为 0 表示屏不报这个阶段。两者占一即无消费者 | 只判钩子：屏接了入口但能力全 0 时，后续绑定与资源表阶段没有依据 | `src/gallium/include/pipe/p_context.h`、`src/gallium/include/pipe/p_defines.h` 的 `pipe_shader_caps` |
| 条目类型保留 11.1 的 `D3D11_1DDIARG_SIGNATURE_ENTRY2` 原样拷贝 | `RegisterComponentType`、`MinPrecision` 与 `Stream` 是签名的一部分，翻译入口按签名配对时用得上；折成 10.x 条目再拷会丢字段 | 折成 `D3D10DDIARG_SIGNATURE_ENTRY`（与 10.x 的 `Create*Shader` 对齐）：丢 `MinPrecision` 等字段，翻译层要另想办法取回 | `[SDK: um/d3d10umddi.h:2658-2669]` |
| 错误码统一 `E_OUTOFMEMORY` | 建着色器的入口只允许这个码，别的码让运行时移除设备 | 按原因细分错误码（`E_INVALIDARG` 一类）：运行时会把设备移除 | `[SDK: um/d3d10umddi.h]` 的 `PFND3D10DDI_SETERROR_CB` 说明 |

## D11-TESS-DDI-BIND 绑定

### 触发条件

应用在 11.0 或 11.1 接口下调 `HSSetShader` / `DSSetShader` 与两个阶段的 `SetShaderResources` / `SetSamplers` / `SetConstantBuffers`；带类链接的着色器走 `HsSetShaderWithIfaces` / `DsSetShaderWithIfaces`。运行时在 10_1 功能等级下不调这些入口。

### 流程

1. 资源三类与 VS / PS / GS / CS 走同一份实现（`Shader.cpp` 的 `SetShaderResources` / `SetSamplers` / `SetConstantBuffersRange`），阶段参数 `MESA_SHADER_TESS_CTRL` / `MESA_SHADER_TESS_EVAL`：采样器与资源视图的两张设备表按阶段下标（`State.h`），常量缓冲逐槽 `set_constant_buffer`；绑下去的同时 pipe 驱动置自己的阶段脏位，前端不另存"待绑"状态。`SetConstantBuffers` 两槽是 11.1 签名（`PFND3D11_1DDI_SETCONSTANTBUFFERS`），偏移与个数走 `CbWindowFor` 的窗口规则（与 VS / PS / GS 的 `*11_1` 同一套）。
2. `HsSetShader` / `DsSetShader` 按 pipe 的 `bind_tcs_state` / `bind_tes_state` 绑；绑 NULL（解绑）与绑创建被拒的空着色器（handle 为空）都落 NULL。绑完接上 `"rasterizer"` 的采样数常量缓冲（`Shader.cpp` 的 `RasterCbForShader`，槽 15，与 `VsSetShader`、`GsSetShader`、`PsSetShader` 的同一处）：外壳与域也读采样数（`sampleinfo` 一类指令的 rasterizer 一侧），这两条入口原先不接，读到的采样数是 0。只在着色器用到它时才绑（翻译元数据 `uses_raster_cb`），渲染目标的采样数变化时由 `RasterCbUpdate` 重绑已接上的阶段。屏没有这一阶段时不接（函数在这一步之前已返回）。绑着的着色器记在 `bound_hs` / `bound_ds`；绘制前的补丁检查按"绑着且 handle 非 0"认有外壳 / 有域（判定在补丁拓扑与绘制前检查，见本目录 README 的职责表）。屏没有这一阶段（bind 钩子为空）时忽略绑定并写原因，解绑不写。
3. 带类接口的两个入口先按类实例布局写隐藏常量缓冲槽 14（与 VS / PS / GS / CS 同一个 `IfaceCbBind`），再按阶段绑着色器。
4. 槽号越界：资源视图超过 128、采样器超过 16、API 常量缓冲超过 14 的槽不绑，写一行原因（限频，`d3d10umd_log_slot`），原因行写入口名、pipe 阶段名与起槽、个数、上限。判定是 `TessShaderPolicy.h` 的纯函数 `CheckSlotRange`（单测逐值核），调用方只写日志。上限取 SDK 头 d3d11.h 的三个 `COMMONSHADER_*_SLOT_COUNT`；应用常量缓冲到 13 为止，槽 14（接口的隐藏常量缓冲）与槽 15（rasterizer 采样数）是驱动保留的两个隐藏槽。同一份截断也在公共的 `SetShaderResources`、`SetSamplers`、`SetConstantBuffers`（10.x）与 `SetConstantBuffersRange`（11.x）开头做一遍，四个阶段与外壳、域共用这几个函数（见[管线状态 › 绑定的槽上限截断](../../../d3d-umd/pipeline/state/design.md#绑定的槽上限截断)）；外壳与域的入口先截过一次，函数里的第二次一定在界内，不重复写原因。

### 约束

- 槽号越界不绑、不夹到合法值：越界的槽没有语义，夹进合法范围会改应用的绑定；界内的槽照绑（越界整批不绑会连应用的合法绑定一起丢）。
- 绑定类入口是 void，返回不了错误：越界与"屏没有阶段"两种情形都只写日志，不改其它状态。
- 状态刷新回调（`pfnStateHsSrvCb` 等 8 项）一处不调，见下节。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 空着色器与 NULL 都绑 NULL，不建空外壳 / 空域状态 | D3D11 的 `HSSetShader(NULL)` 就是解绑；创建被拒的空着色器运行时会绑回来，两者同义。这两个阶段没有"必须绑着东西"的要求，缺外壳或缺域的补丁绘制由绘制前检查拒绝 | 给两个阶段各建一份空状态（照 `empty_vs` / `empty_fs`）：多两份状态没有消费者 | `pipe/p_context.h` 的 `bind_tcs_state` / `bind_tes_state` 认 NULL |
| 槽号越界截住个数而不是整批拒绝 | 越界之外的槽是应用的合法绑定，整批不绑会连合法部分一起丢 | 越界整批不绑 | SDK 头 d3d11.h 的 `_In_range_`（运行时只送合法槽位，这个分支是防御） |
| 外壳与域在绑着色器时接采样数常量缓冲 | 这两个阶段的 `sampleinfo` 一类指令同样读 rasterizer 的采样数；不接时读到 0，与顶点、几何、像素三个阶段不一致。按需接（看翻译元数据 `uses_raster_cb`）时，不用采样数的着色器一个调用都不多 | 在建入口就接：那时还不知道这个阶段会绑进哪条管线 | `Shader.cpp` 的 `RasterCbForShader`、`ShaderParse.h` 的 `D3D10UMD_RASTER_CB_SLOT` |
| 绑定槽号上限放纯逻辑头，建入口与绑定共用一个单测 | 上限是 SDK 常量，判定是无状态的纯函数；与建入口的三组判定（条数、大小、程序类型）同文件同测法 | 判定写进入口函数：电脑上单测不到，验收藏到日志 | `TessShaderPolicy.h` 的 `CheckSlotRange` |

## D11-TESS-DDI-TOPO 补丁拓扑与绘制前检查

### 触发条件

应用在 11.0 接口下调 `IASetPrimitiveTopology` 送补丁拓扑（33～64，1～32 个控制点的 `PATCHLIST` `[SDK: um/d3d10umddi.h:1149-1196]` 的 `D3D11_DDI_PRIMITIVE_TOPOLOGY_1～32_CONTROL_POINT_PATCHLIST`；同一段里 0 是 UNDEFINED、1～13 是普通图元、14～32 没有具名的取值）后绘制；运行时对每个绘制入口（`Draw`、`DrawIndexed`、`DrawInstanced`、`DrawIndexedInstanced`、两个间接绘制与 `DrawAuto`）各调一次。

### 流程

1. `IaSetTopology` 把收到的 D3D 拓扑值记在设备上（`State.h` 的 `ia_topology`，UNDEFINED 记 0）；补丁拓扑段落 `MESA_PRIM_PATCHES`，每补丁控制点数（拓扑值 − 32，`TessShaderPolicy.h` 的 `PatchVerticesFromTopology`）经 pipe 的 `set_patch_vertices` 交给屏；非补丁拓扑清 0（`patch_vertices` 只在补丁绘制里被读）。段外的值（保留的 14～32、65 以上）不是补丁，保持原有断言、落 `MESA_PRIM_COUNT`，运行时不会送。屏没有这个钩子时忽略并写一行原因（限频）——这种屏无法创建外壳与域着色器（建状态钩子或着色器能力缺），补丁绘制随后被绘制前的检查拦下。
2. 外壳（与域）的字节码声明 `dcl_input_control_point_count`，翻译层已解析并核对取值（1～32）；建入口随翻译把它带出（`ShaderTGSI.h` 的 `Shader_tgsi_translate_tess` 多收一个出参），记在着色器对象上（`State.h` 的 `tess_input_cp_count`）。翻译失败或字节码没有声明时记 0。
3. 每个绘制入口调 `TessDrawAllowed`（`Draw.cpp`），判定在 `TessShaderPolicy.h` 的纯函数 `CheckDraw`：
   - 补丁拓扑缺外壳或缺域：补丁绘制整条管线要有外壳与域；
   - 绑着外壳与域而拓扑不在补丁段：细分链只在补丁拓扑上派发；
   - 补丁拓扑下外壳声明的输入控制点数与拓扑的每补丁控制点数不等：网格形状对不上，GPU 端算不出补丁数。
   "有外壳 / 有域"按绑着且 handle 非 0 认（绑定的流程见 [D11-TESS-DDI-BIND](#D11-TESS-DDI-BIND%20绑定)）；三种拒绝整次不画，一行原因（限频，`d3d10umd_log_slot`）写入口名、拓扑值、两个阶段的句柄与两个阶段声明的输入控制点数；四种原因各一个计数（同一入口的多条原因不互相吞配额，口径同绑定槽号的 `TessClampSlots`）。日志行原文见[参考 › 绘制入口与补丁检查](reference.md#绘制入口与补丁检查)。

### 约束

- 非补丁拓扑的绘制行为不变：检查只拦"外壳与域都绑着的非补丁绘制"，其余非补丁绘制（10.x 的普通管线、只绑一个阶段的）仍然绘制。
- 拒绝不夹值：拓扑与控制点数不等时不改绘制参数凑合画，整次不画并写取值。
- 域声明的输入控制点数记在域着色器对象上，判定不读它、原因行写它：D3D 里它是外壳声明的复核，网格形状由外壳与拓扑定。
- 检查在解析状态（`ResolveState`）与建索引缓冲之前：状态不对时不做多余的工作。两个间接绘制的公共实现（`DrawIndirectArgs`）里，检查在参数缓冲的可用性与偏移范围核过之后。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 外壳的输入控制点数随翻译带出，不第二次扫描字节码 | 翻译层已解析这条声明并核过取值（1～32），第二遍扫描重复劳动 | 建入口自己按指令长度扫描字节码：同一份字节码读两遍，且扫描入口在 `ShaderParse.c`，不在这次允许改的文件里 | `ShaderTGSI_hs.c` 的 `hs_dcl_input_control_point_count` |
| 拓扑值记 D3D 的原值（`ia_topology`），每补丁控制点数由它现算 | 原因行写的是运行时收到的值；`MESA_PRIM_PATCHES` 看不出控制点数 | 记换算后的 `patch_vertices` 一个值：日志里的拓扑值要现编回去 | SDK 头 d3d10umddi.h 的拓扑枚举 |
| `set_patch_vertices` 跟着 `IaSetTopology` 走（含清 0） | 每补丁控制点数是拓扑的一部分，两个入口分离时中间状态可能对不上；gallium 的 `set_patch_vertices` 与绘制同批生效 | 只在补丁拓扑时调，非补丁不清：换回普通拓扑后 pipe 留着旧值 | `pipe/p_context.h` 的 `set_patch_vertices` 说明 |
| 32 个补丁拓扑值走同一段换算，不逐个列 `case` | 段是连续的 33～64，换算是一个减法；判定放纯逻辑头才能在本机逐值单测 | 照参考实现写 32 个 `case` 标号（`ref/virtio-win-mesa` 的 `InputAssembly.cpp` 的 `IaSetTopology`）：判定留在入口里，本机测不到，且要引 32 个 SDK 枚举名 | `TessShaderPolicy.h` 的 `PatchVerticesFromTopology` |
| 收到的拓扑值记在 `State.h` 的 `Device`（`ia_topology`），`InputAssembly.h` 不加字段 | 读它的是 `Draw.cpp` 的绘制前检查，与 `primitive`、`bound_hs` / `bound_ds` 同属设备状态；`InputAssembly.h` 只有本阶段入口的原型 | 在 `InputAssembly.h` 里记一份或加一层取值接口：同一个值两处维护，或为一个字段多开一层声明 | `State.h` 的 `Device` |

## 状态刷新

运行时的状态刷新回调表里外壳与域各 4 项（`pfnStateHsSrvCb` / `pfnStateHsShaderCb` / `pfnStateHsSamplerCb` / `pfnStateHsConstBufCb` 与 DS 同名四项 `[SDK: um/d3d10umddi.h:6858-6865]`）。本驱动一处也不调，与 VS / PS / GS / CS 相同：每个设状态入口立即把状态绑给 pipe，不保留待重送的状态；运行时自己的脏位重送状态时仍走同一批设状态入口，结果与初次设置相同。理由全文见 `Shader.cpp` 计算着色器一段的注释。

## D11-TESS-DDI-SHAREDREG 因子寄存器与补丁常量共用

### 触发条件

外壳的补丁阶段把同一个输出寄存器的不同分量分给两个用途：`.x` 用 `dcl_output_siv` 声明成十二个细分因子之一，其余分量用 `dcl_output` 声明成补丁常量。这不是手写字节码才有的形状，fxc 自己就会这样分配。

已验证的那一种形状取探针 `tess_primid` 的外壳：三条边因子、一个内部因子与一个 `TEXCOORD0` 组成的补丁常量结构体，fxc 10.0.26100.0 编成 `dcl_output_siv o0.x`（第一条边因子）之后的 `dcl_output o0.y`（补丁常量的那个 `TEXCOORD0`），共 65 个字——补丁常量落在**第一个**因子寄存器空着的 `.y` 上。开发板上同一份源码经运行时编译的字节码也是 65 个字，报的原因行写的是同一个寄存器 `o0`；两边合起来钉住的是"同一个寄存器上既是因子又是补丁常量"与分量不重叠这两点，具体落在哪个因子寄存器由 fxc 的分配定 [推断]。

同一份字节码在 WARP 上建得出外壳并画出像素（本机实测），D3D11 因此允许这种声明。本驱动此前按"同一输出既是因子又是补丁常量"拒绝它，探针那一项因此报 `hr=0x8007000e`。

### 做法

外壳补丁阶段的 `o#` 与合并阶段、域的 `vpc#` 查同一张以（寄存器, 分量）为键的补丁常量映射表，数据只取自 DDI 补丁常量签名（字节码的声明只与表核对），见[外壳着色器](../../sm5/hull/design.md)的 `D11-SM5-HULL-FAC`：

| 分量 | 落点 |
|---|---|
| 系统值是细分因子（只占 `.x`） | `TESSOUTER` 或 `TESSINNER` 的一个元素（`hs_tess_factor_slot` 的表） |
| 补丁常量 | `TGSI_SEMANTIC_PATCH` 的同名分量，语义下标是同一个 D3D 寄存器号 |

写的目的先换成临时寄存器，指令收尾时按表逐分量搬到各自的 TGSI 输出：一笔写同时盖住因子与补丁常量的分量时各落各的。同一个分量不能既是因子又是补丁常量，声明时回错。合并阶段读回 `vpc#` 时按表取（因子读 `TESSOUTER`/`TESSINNER` 输出）。带下标的写（`dcl_indexrange` 加 `o[r#.x + n]`）对范围里的每个寄存器展开成条件写，按表落点。

### 约束

- 因子在 D3D 里是标量：声明掩码必须恰为 `.x`。
- 共用只在补丁阶段：控制点阶段的输出仍各自独立，同一个 D3D 输出下标在两个阶段可以是不同的东西。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按（寄存器, 分量）建一张映射表，数据取自补丁常量签名 | 按写掩码含不含 `.x` 二分落点、带下标写分因子与补丁常量两张范围表时，每种 fxc 形态都要加一支特例；dxbc-spirv 按补丁常量签名逐分量登记落点，写、读、带下标的读写都查同一张表 | 按写掩码二分、两张范围表 | `ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp` 的 `handleDclIndexRange`、`declareTessFactor`、`selectSignature`；`ShaderTGSI_hs.c` 的“补丁常量”一节 |
| 同一分量既是因子又是补丁常量时回错 | 一个 D3D 分量只能有一个落点，否则域侧读到的是哪一个没有定义 | 让后声明的覆盖先声明的 | `hs_pc_set` |
