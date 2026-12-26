---
id: D11-CS-BIND
title: 着色器对象与绑定
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Compute.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ComputeState.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:meson.build
---
# 着色器对象与绑定

建删计算着色器，绑定它的资源视图、采样器和常量缓冲。

## 职责

- 负责：`pfnCreateComputeShader` 收字节码，建成 gallium 的计算状态；销毁走 `pfnDestroyShader` 的计算分支 `[SDK: um/d3d10umddi.h:2369-2370、:2540]`。
- 负责：DDI 没有单独的计算着色器私有区入口。运行时对 cs_5_0 也调 `pfnCalcPrivateShaderSize`，该实现回 `sizeof(Shader)`，足够放一个 `Shader` `[SDK: um/d3d10umddi.h:2479、:2540]`。
- 负责：`pfnCsSetShader`、`pfnCsSetShaderResources`、`pfnCsSetSamplers`、`pfnCsSetConstantBuffers` 四个绑定入口 `[SDK: um/d3d10umddi.h:2541-2544、:2967-2970]`，见[绑定计算阶段](#绑定计算阶段)。
- 负责：计算的 5 项状态刷新回调的取舍。运行时回调表里有 5 项（`pfnStateCsSrvCb`、`pfnStateCsUavCb`、`pfnStateCsShaderCb`、`pfnStateCsSamplerCb`、`pfnStateCsConstBufCb`）`[SDK: um/d3d10umddi.h:6867-6871]`。本驱动一处也不调，理由见同一节。
- 不负责：可读写资源的视图与绑定，归[可读写资源 › 绑定](../../uav/binding/README.md)（`D11-UAV-BIND`）。
- 不负责：派发，归[调度与间接调度](../dispatch/README.md)（`D11-CS-DISP`）。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。cs_5_0 的字节码由 `Shader_tgsi_translate` 翻成 TGSI。

`D3D11DDICAPS_SHADER` 里另有一位 `..._COMPUTE_PLUS_RAW_AND_STRUCTURED_BUFFERS_IN_SHADER_4_X`（0x2），报告的最高档不低于 11_0 时（缺省）报它，供运行时核对 11_0 档 `[SDK: um/d3d10umddi.h:7281]`。

## 建计算着色器

入口是 `Compute.cpp` 的 `CreateComputeShader`。函数表由 `Device.cpp` 在填完 11.0 新增段之后覆盖。步骤：

1. `ShaderObjectInit` 把整个 `Shader` 私有区清成空着色器，类型记 `MESA_SHADER_COMPUTE`，输出映射表与计数器映射表填"未用"。运行时给的私有内存不清零，`DestroyShader` 会读 `so_only` / `so_vs_handle`，留着旧值是隐患。图形阶段的建入口第一步调用同一个函数。
2. `Shader_tgsi_translate_info` 把 cs_5_0 字节码翻成 TGSI 并带出翻译元数据；`ShaderStoreTranslationInfo` 把元数据（计数器映射表等）记到对象上，与图形阶段的建后收尾是同一个函数。
3. 按屏交计算状态：
   - panfrost（`device->screen_cookie` 非空）：`tgsi_to_nir` 转 NIR，`ir_type = PIPE_SHADER_IR_NIR`。panfrost 的计算状态只收 NIR，`panfrost_create_compute_state` 断言 `ir_type == PIPE_SHADER_IR_NIR` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_shader.c:932-939]`。`nir->info.shared_size` 与 `static_shared_mem` 都取翻译元数据的 `tgsm_bytes`（g# 声明的总长）：panfrost 把 `static_shared_mem` 当 `req_local_mem`，先断言 `req_local_mem >= out->info.wls_size` 再记成 `wls_size` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_shader.c:244-245、:936]`。
   - 软件屏（`screen_cookie` 为空 = softpipe / llvmpipe）：`ir_type = PIPE_SHADER_IR_TGSI`，由驱动自己转。原因见[软件屏为什么交 TGSI](#软件屏为什么交%20TGSI)。
4. `pipe->create_compute_state` 建成 pipe 的计算状态。
5. 成功后 NIR 归 pipe 驱动（panfrost 在 create 里 `ralloc_free`）。TGSI 留在对象上，到 `DestroyShader` 才释放：带类接口的绑定（`CsSetShaderWithIfaces`）从令牌求类实例个数，与图形阶段同一做法，见[接口与类实例](../../sm5/interfaces/README.md)。

`Shader::type` 是 `MESA_SHADER_COMPUTE` 时，`Shader.cpp` 的 `DestroyShader` 调 `pipe->delete_compute_state`。建失败的着色器 `handle` 与 `state.tokens` 都是空，删、绑、派发对它是空操作。

### 软件屏为什么交 TGSI

softpipe 的 `create_compute_state` 收到 NIR 后调 `nir_to_tgsi` 转回 TGSI `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_state_shader.c:400-420]`。`nir_to_tgsi` 的 `ntt_setup_uniforms` 对纹理类型的 uniform 变量调 `glsl_sampler_type_is_shadow`，该函数只收采样器类型，纹理类型触发断言 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/nir_to_tgsi.c:1013-1024；mesa/src/mesa-26.0.8/src/compiler/glsl_types.h:756-759]`。

本项目的 `tgsi_to_nir` 给 D3D 式取数建的是纹理变量（D3D 的纹理与采样器分开声明，见[TGSI 到 NIR 的补充](../../sm5/t2n/README.md)）。含纹理取数的计算着色器因此在软件屏上会撞这条断言，进程 abort。该断言在 mesa 上游的 `nir_to_tgsi.c`，不在本模块可改的文件里；开发板上的 panfrost 直接收 NIR，走不到它。软件屏交 TGSI 后，softpipe 用同一份 TGSI 做解释执行，整条 DDI 链正常运行通过。

交 TGSI 时 `static_shared_mem` 取翻译元数据的 `tgsm_bytes`，与 panfrost 一侧同值。TGSI 的共享内存声明不带长度，softpipe 按这个字段分配。

## 失败处理

翻译、转 NIR、建 pipe 状态任一步失败，都经 `Shader.cpp` 的 `ShaderCreateFailed`（各阶段共用的失败出口）以 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，并把 `Shader` 留空。运行时只把 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` 当可恢复错误，别的码当致命错误移除设备；dwm 运行在这个驱动上，丢设备就是丢桌面。

日志一行写失败计数、对象句柄与原因，前 8 次全打，之后每 64 次一行：

```
shader create failed #1: hShader=<对象地址> stage=compute hash=70319a39 dwords=89 reason=<原因> -> SetError(E_OUTOFMEMORY)
```

- `hash` 是字节码前 16384 个字的 FNV-1a，能对上 `ShaderDump` 写出的 `.dxbc` 文件。
- 原因来自三处：`dx10_shader_fatal_reason()`（翻译失败，含操作码名与编号）、`tgsi_to_nir_last_error()`（转 NIR 失败）、`create_compute_state failed`（驱动不收）。

## 绑定计算阶段

四个入口与 VS / PS 的同名入口走同一份实现，阶段参数是 `MESA_SHADER_COMPUTE`。设备里的 `samplers` 与 `sampler_views` 两张表按 `MESA_SHADER_STAGES` 分阶段，计算是索引 5（`State.h`）。

| 入口 | 做什么 | 依据 |
|---|---|---|
| `CsSetShader` | `pipe->bind_compute_state` 绑 `Shader::handle`；`hShader` 为空或着色器没建成时绑 NULL（D3D11 的 `CSSetShader(NULL, NULL, 0)` 就是解绑） | `Compute.cpp` 的 `CsSetShader`；`pan_shader.c` 的 `panfrost_bind_compute_state` |
| `CsSetShaderResources` | `SetShaderResources(MESA_SHADER_COMPUTE, …)`：写 `sampler_views[COMPUTE]` 后按整段重绑 | `Shader.cpp` 的 `CsSetShaderResources` |
| `CsSetSamplers` | `SetSamplers(MESA_SHADER_COMPUTE, …)`：写 `samplers[COMPUTE]` 后按整段重绑 | `Shader.cpp` 的 `CsSetSamplers` |
| `CsSetConstantBuffers` | `SetConstantBuffersRange("CsSetConstantBuffers", MESA_SHADER_COMPUTE, …)`：逐槽 `set_constant_buffer` | `Shader.cpp` 的 `CsSetConstantBuffers` |

- 常量缓冲的 11.1 偏移：`pfnCsSetConstantBuffers` 在 11.1 表里是 `PFND3D11_1DDI_SETCONSTANTBUFFERS`，带 `pFirstConstant` / `pNumConstants` `[SDK: um/d3d10umddi.h:2970、:2755-2757]`。偏移与个数由 `UmdPolicy.h` 的 `CbWindowFor` 折成 `buffer_offset` / `buffer_size`，规则与 VS / PS / GS 的 `*SetConstantBuffers11_1` 完全相同。三种情形：
  1. 两样都没给（11.0 语义的调用）：窗口是整个缓冲。
  2. 个数越过缓冲末尾：`size` 钳到剩余长度，不报错。
  3. 偏移本身就在缓冲外（`first × 16 ≥ 缓冲字节数`）：绑空窗口，并写一行 `CsSetConstantBuffers #n: window beyond buffer - …`。运行时在 API 层不做这项校验，实测 `CSSetConstantBuffers1(first=32, num=16)` 打到 32 个常量的缓冲会走到这条日志。
- 解绑：四个入口收到空句柄都当解绑。三条 pipe 路径都收 NULL——panfrost 清 `ctx->uncompiled[MESA_SHADER_COMPUTE]`，softpipe 与 llvmpipe 同样 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_shader.c:948-955；mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_state_shader.c:433-441；mesa/src/mesa-26.0.8/src/gallium/drivers/llvmpipe/lp_state_cs.c:1048-1057]`。计算没有 `empty_vs` / `empty_fs` 那样的空着色器作为最后的处理。
- 立即绑给 pipe，前端不存"待绑"状态：与 `VsSetShader` / `PsSetShader` 的做法相同。panfrost 在 `launch_grid` 时才按绑着的状态编译，绑定本身只置阶段脏位。

### 状态刷新回调

运行时回调表里计算有 5 项 `[SDK: um/d3d10umddi.h:6867-6871]`。本驱动一处也不调：

| 回调 | 本驱动的处理 |
|---|---|
| `pfnStateCsSrvCb` | 不调。资源视图由 `CsSetShaderResources` 立即绑 |
| `pfnStateCsUavCb` | 不调。UAV 由 `CsSetUnorderedAccessViews` 立即绑 |
| `pfnStateCsShaderCb` | 不调。着色器由 `CsSetShader` 立即绑 |
| `pfnStateCsSamplerCb` | 不调。采样器由 `CsSetSamplers` 立即绑 |
| `pfnStateCsConstBufCb` | 不调。常量缓冲由 `CsSetConstantBuffers` 立即绑 |

理由：这些回调是驱动程序把状态改在运行时背后之后，要求运行时重送状态用的。本驱动在每个设状态入口里立即绑给 pipe，不保留待重送的状态。全前端只调 `pfnSetErrorCb` 一个回调（`State.h`），VS / PS / GS 也一样。运行时自己的脏位在运行时一侧；它重送状态时仍经过这四个入口，落进同一批表与 pipe 调用，结果与初次设置相同。另外，设备只拷了 10.x 大小的回调表（`Device::UMCallbacks` 的类型是 `D3D10DDI_CORELAYER_DEVICECALLBACKS`，CS 的 5 项在 11.0 版结构体末尾），调不到它们。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Compute.cpp` | `CreateComputeShader`、`ComputeCreateFailed`、`CsSetShader` |
| 同目录 `ComputeState.h` | `ComputeNirState`：交 NIR 时 `static_shared_mem` 取 `nir->info.shared_size` |
| 同目录 `Device.cpp` | 四个绑定入口的声明；`FillDeviceFuncs11_1` 填 `pfnCreateComputeShader` 与四个 `pfnCsSet*` 槽 |
| 同目录 `Shader.cpp` | `DestroyShader` 的 `MESA_SHADER_COMPUTE` 分支；CS 段的 `CsSetShaderResources`、`CsSetConstantBuffers`、`CsSetSamplers` |
| 同目录 `meson.build` | `Compute.cpp` 进静态库；`idep_nir` 给 `tgsi_to_nir` 的头 |

## 日志与排障

| 现象 | 看什么 |
|---|---|
| 应用建计算着色器失败 | 日志里 `stage=compute` 的 `shader create failed` 行：`reason` 写原因，`hash` 对转储目录下的 `.dxbc`（转储开关打开时才写，见[着色器模型 4.0 与 4.1 的开关](../../../d3d-umd/shader-translation/sm4/reference.md#开关)） |
| 软件屏上进程 abort，断言是 `glsl_type_is_sampler` | 走了 NIR 一侧。整链自测不应出现：软件屏交 TGSI，见[软件屏为什么交 TGSI](#软件屏为什么交%20TGSI) |
| 日志里还有 `CreateComputeShader` 的 `REJECT words=…` 行 | 装的不是本版本的驱动。本驱动建计算着色器走真实现，不写这一行 |
| 日志里还有 `CsSetShader #n: no-op …` 之类的行 | 装的不是本版本的驱动。本驱动的四个 CS 绑定入口都走真实现 |
| `CsSetConstantBuffers #n: window beyond buffer - first=… constants (x16 B), num=… constants, buffer=… B, slot=… - empty window bound` | `CSSetConstantBuffers1` 的 `first × 16` 已经在缓冲之外。运行时不做这项校验，会原样送到驱动；驱动绑空窗口。前 3 次全打，之后每 1024 次一行 |
| 计算着色器里 `t32` 以上的资源视图读不到 | 本驱动的 `set_sampler_views` 上限是 32 个槽（`PIPE_MAX_SHADER_SAMPLER_VIEWS`），与 PS 相同。越界的非空视图记 `LOG_UNSUPPORTED` 并停止绑后续槽 |

## 测试

- 单测：标准自测 1（`gallium-drivers=[]`）记 `Ok=64 Fail=0 Skipped=1`；该配置不构建 `d3d10umd_shader` 与 `d3d10umd_shader_sm5`。本模块没有新的纯逻辑函数，用例条数不变。
- `d3d10umd_shader` 与 `d3d10umd_shader_sm5` 只在 `with_gallium_d3d10umd` 且 `with_gallium_panfrost` 的构建里运行，本模块在其中只做编译检查。
- 交 NIR 的 `static_shared_mem`：`d3d10umd_shader_sm5` 的 `check_compute_nir_state` 把 `cs_tgsm_raw` 翻成 NIR，按 `ComputeNirState` 填一遍状态，核 `static_shared_mem` 等于 `nir->info.shared_size`，也等于各 `g#` 声明的总字节数（`cs_tgsm_raw` 64、`cs_tgsm_two_decls` 48、`cs_tgsm_structured` 32、`cs_tgsm_unaligned_decl` 16）。翻译链 harness 直调 `pan_shader_compile`，测不到 `CreateComputeShader` 的这条接线。
- 三架构编过：x64、x86、arm64 的用户态驱动构建退出码 0，构建日志没有 `FAILED`。
- 整链（`fl11probe -swdll`，`RK_UMD_FL11=1`，x64 驱动）：`-cs` 九项子测试全过，末行 `RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0`（另两项是 `compare_selfcheck` 与 `device_created`）。探针的每个工作负载先建 UAV，这四个绑定入口由此走到。
- 绑定入口的整链冒烟：同一份 x64 驱动与 `-swdll` 软件档，建 11_0 设备、建 cs_5_0、建结构化缓冲 SRV、32 个常量的常量缓冲与采样器，然后依次调四个入口、`CSSetConstantBuffers1(first=16, num=16)`、`CSSetConstantBuffers1(first=16, num=64)`（个数钳到剩余长度）、`CSSetConstantBuffers1(first=32, num=16)`（偏移越界）、换第二个计算着色器再绑、最后用空句柄全部解绑。结果 `RESULT t9_cs_bind_smoke PASS fail=0`，详细日志里有四个入口行，越界那次写出 `CsSetConstantBuffers #1: window beyond buffer - first=32 constants (x16 B), num=16 constants, buffer=512 B, slot=0 - empty window bound`。
- `RK_D3D10_FAKE_SCREEN=pan10` 加开关：`TEST device_created PASS`、末行 `fl=11_0`。
- 不设开关：`-swdll` 建 11_0 设备失败，`TEST device_created FAIL dut hr=0x887a0004`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[管线与绘制](../../../d3d-umd/pipeline/README.md)（`D3D-PIPE`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->

## 术语

- TGSI：gallium 的着色器中间表示。本驱动的图形阶段一直交 TGSI。
- NIR：mesa 的新着色器中间表示。panfrost 的计算状态只收 NIR。
- `screen_cookie`：设备上记的屏标识，非空表示 panfrost 屏，空表示软件屏。
