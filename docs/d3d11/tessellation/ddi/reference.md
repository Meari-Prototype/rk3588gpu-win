# 外壳与域着色器接口的参考

本文件写外壳（hs_5_0）与域（ds_5_0）两个阶段的 DDI 入口、日志行与错误码。入口的流程与设计选择见[设计](design.md)。

## DDI 入口

三个建入口在 11.0 设备函数表的 11.0 新增段（表序 106～152）；11.1 表里签名又变，同一份实现按 11.1 槽的类型写，两个接口版本共用 `[SDK: um/d3d10umddi.h:2299-2304、:2523-2524、:2533、:2796-2801、:2949-2950、:2959]`。填表在 `Device.cpp` 的 `FillDeviceFuncs11_1`（在 `FillDeviceFuncs11_0New` 的桩之后覆盖），实现与判定在 `Shader.cpp` 与 `TessShaderPolicy.h`。

| 入口 | 签名 | 行为 |
|---|---|---|
| `pfnCalcPrivateTessellationShaderSize` | 11.1（收 `D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES`） | 返回着色器对象加三段签名条目的字节数。条数按 64 位累加再折回 `size_t`；本入口按约定不能失败 |
| `pfnCreateHullShader` | 11.1 | 只收 hs_5_0 的字节码与每段不超过 32 条的三段签名；屏有外壳阶段（`create_tcs_state` 非空且该阶段 `max_instructions` 非 0）时翻译并调 `create_tcs_state`，否则拒绝 |
| `pfnCreateDomainShader` | 11.1 | 同上，收 ds_5_0，屏有域阶段（`create_tes_state` 非空）时调 `create_tes_state` |
| `pfnDestroyShader` | 10.x 共用 | 着色器对象上记的阶段是 `MESA_SHADER_TESS_CTRL` 时调 `delete_tcs_state`，`MESA_SHADER_TESS_EVAL` 时调 `delete_tes_state`；创建被拒的空对象直接跳过 |

创建被拒的着色器对象保持全 0（无句柄、无签名）：运行时随后把它绑回时按空着色器处理，删除时跳过 pipe 的删除入口。

## 绑定入口

十个绑定入口的实现都在 `Shader.cpp`（外壳与域的绑定一组），填表在 `Device.cpp` 的 `FillDeviceFuncs11_1`。流程与设计选择见[设计 › 绑定](design.md#D11-TESS-DDI-BIND%20绑定)。

| 入口 | 签名 | 行为 |
|---|---|---|
| `pfnHsSetShader` / `pfnDsSetShader` | 10.x（`PFND3D10DDI_SETSHADER`） | 按 pipe 的 `bind_tcs_state` / `bind_tes_state` 绑，绑完接 `"rasterizer"` 的采样数常量缓冲（`RasterCbForShader`，槽 15）；NULL 与空着色器都绑 NULL；屏没有该阶段时忽略绑定并写原因。绑着的记在 `bound_hs` / `bound_ds`（`State.h` 的 `Device`） |
| `pfnHsSetShaderResources` / `pfnDsSetShaderResources` | 10.x（`PFND3D10DDI_SETSHADERRESOURCES`） | 槽号核上限 128，界内走共用的 `SetShaderResources`（阶段 `MESA_SHADER_TESS_CTRL` / `MESA_SHADER_TESS_EVAL`） |
| `pfnHsSetSamplers` / `pfnDsSetSamplers` | 10.x（`PFND3D10DDI_SETSAMPLERS`） | 同上，上限 16，走共用的 `SetSamplers` |
| `pfnHsSetConstantBuffers` / `pfnDsSetConstantBuffers` | 11.1（`PFND3D11_1DDI_SETCONSTANTBUFFERS`） | 槽号核上限 14，走 `SetConstantBuffersRange`（偏移与个数按 `CbWindowFor` 折成窗口，与 VS / PS / GS 的 `*11_1` 同一套） |
| `pfnHsSetShaderWithIfaces` / `pfnDsSetShaderWithIfaces` | `PFND3D11DDI_SETSHADER_WITH_IFACES` | 先写槽 14 的类实例数据（与 VS / PS / GS / CS 同一个 `IfaceCbBind`），再按阶段绑着色器 |

槽号上限取 SDK 头 d3d11.h 每阶段的 `COMMONSHADER_*_SLOT_COUNT`（资源视图 128、采样器 16、API 常量缓冲 14）`[SDK: um/d3d11.h:370、:408、:418]`，判定在 `TessShaderPolicy.h` 的 `CheckSlotRange`（纯函数）。越界不绑并写一行原因，六个绑定入口各有一个计数（StubLog 的口径），限频同 `d3d10umd_log_slot`（每个计数前 3 次全写，之后每 1024 次一行）。原因行写入口名、pipe 阶段名与起槽、个数、上限：

```
HsSetShaderResources #0: REJECT slot out of range - stage=hull start=… num=… limit=… - out-of-range slots not bound
```

同一份截断也在四个公共绑定函数开头做（`SetShaderResources`、`SetSamplers`、`SetConstantBuffers`、`SetConstantBuffersRange`，VS / PS / GS / CS 与外壳、域共用），判定同走 `TessClampSlots`，计数按函数各一个（不分阶段，全部阶段共用这一个函数与这一个计数），原因行的入口名是函数名、阶段名区分是哪一个阶段。外壳与域的入口先截过一次，函数里的第二次一定在界内，不重复写原因。

屏没有该阶段时 `SetShader` 忽略绑定（解绑不写），HS 与 DS 共用一个计数，限频口径同上：

```
HsSetShader #0: hShader=…: the screen has no hull stage (bind hook missing), ignoring
```

## 绘制入口与补丁检查

七个绘制入口（`Draw`、`DrawIndexed`、`DrawInstanced`、`DrawIndexedInstanced`、`DrawInstancedIndirect`、`DrawIndexedInstancedIndirect`、`DrawAuto`）各调一次 `Draw.cpp` 的 `TessDrawAllowed`，判定是 `TessShaderPolicy.h` 的纯函数 `CheckDraw`；两个间接绘制共用 `DrawIndirectArgs`，检查在参数缓冲的可用性与偏移范围核过之后、按几何着色器与流输出分流之前。流程与设计选择见[设计 › 补丁拓扑与绘制前检查](design.md#D11-TESS-DDI-TOPO%20补丁拓扑与绘制前检查)。

| `IaSetTopology` 收到的拓扑值 | 外壳与域的绑定 | 绘制的结果 |
|---|---|---|
| 33～64（1～32 个控制点的 `PATCHLIST`） | 两个阶段都绑着且句柄非 0，外壳声明的输入控制点数与拓扑的每补丁控制点数相等 | 仍然绘制，图元是 `MESA_PRIM_PATCHES` |
| 33～64 | 缺外壳或缺域（含绑着创建被拒的空着色器） | 整次不画，写原因 |
| 33～64 | 两个阶段都绑着，外壳声明的输入控制点数与拓扑不等 | 整次不画，写原因 |
| 0（UNDEFINED）、1～13（普通图元）、14～32（保留）、65 以上 | 两个阶段都绑着 | 整次不画，写原因（拓扑不是补丁） |
| 同上 | 只绑一个阶段或都没绑 | 仍然绘制（10.x 与普通管线的行为不变） |

四种拒绝各一个限频计数（`d3d10umd_log_slot`：前 3 次全写，之后每 1024 次一行），原因行写入口名、收到的拓扑值、每补丁控制点数、两个阶段的驱动侧句柄与两个阶段声明的输入控制点数（句柄与绑定入口日志的 `hShader=` 是同一个东西）：

```
Draw #0: tess draw skipped (patch topology without a hull shader) - topology=… patch vertices=… hs=… (input control points …) ds=… (input control points …)
```

`IaSetTopology` 的补丁段换算在 `TessShaderPolicy.h` 的 `PatchVerticesFromTopology`（33～64 落 1～32，段外 0），每补丁控制点数经 pipe 的 `set_patch_vertices` 交给屏（非补丁拓扑清 0）；屏没有这个钩子时补丁拓扑不发给屏并写一行原因（一个计数，限频同上）：

```
IaSetTopology #0: patch topology … with … control points, but the screen has no set_patch_vertices hook - not sent to the pipe
```

段外的拓扑值（14～32 的保留值与 65 以上）不是补丁，`IaSetTopology` 保持原有断言、图元落 `MESA_PRIM_COUNT`；`ia_topology` 记的仍是收到的值本身，绘制前的检查与原因行都读它。

## 拒绝与错误码

创建入口的拒绝一律经 `pfnSetErrorCb` 报 `E_OUTOFMEMORY`，真实原因写日志。四种拒绝：

| 条件 | 日志里的原因 |
|---|---|
| 字节码的程序类型不是本阶段的（外壳收 3、域收 4；含保留值 `D3D11_SB_RESERVED0`） | `bytecode program type <取值> is not this stage's (hs_5_0 / ds_5_0 only)` |
| 屏没有外壳或域阶段（建状态钩子为空，或该阶段 `max_instructions` 为 0；softpipe 即如此） | `screen has no <hull/domain> stage (create hook or shader caps missing)` |
| 三段签名有一段条数超过 32（D3D 每段的寄存器上限） | `<input/output/patch constant> signature has <条数> entries (max 32)` |
| 翻译失败或 `create_tcs_state` / `create_tes_state` 返回空 | `shader create failed #<序号>: hShader=<对象地址> stage=<hull/domain> hash=<哈希> dwords=<字数> reason=<翻译器或 tgsi_to_nir 的原因> -> SetError(E_OUTOFMEMORY)` |

前三条走同一失败出口（`ShaderTessReject` → `ShaderCreateFailed`），第四条是 `ShaderCreateFailed` 自己的限频行：前 8 次全写，之后每 64 次一行；哈希与着色器转储文件的文件名一致，用于对日志与转储。

## 私有区布局

`CalcPrivateTessellationShaderSize` 返回的字节数里，着色器对象（`Shader` 结构）在前，三段条目紧随其后，次序输入、输出、补丁常量，每条 20 字节（`D3D11_1DDIARG_SIGNATURE_ENTRY2`）。条数与三个段的指针记在着色器对象上（`tess_input_entries` 等六个字段）；指针指向同一块运行时内存，对象生命周期内有效，`DestroyShader` 不释放。

三段签名的条目数组与条数由运行时在创建入口传入，创建入口深拷。翻译入口按签名配对时读输入、输出两段，补丁常量段是外壳与域补丁常量映射表的数据来源；规则见[外壳着色器](../../sm5/hull/design.md)与[域着色器](../../sm5/domain/design.md)的隐式直通、补丁常量与输入各节。
