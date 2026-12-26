# D3D11.1 接口的设计

本文件写这个模块的原理、各微模块的流程与设计选择。用法与取值见 [reference.md](reference.md)。

## 概述

四件事分成四段。接口版本表决定运行时看到哪几套 DDI；能力应答决定运行时读到哪些 11.1 特性；建设备时按接口填 11.1 函数表，表里的每个槽要么指向 10.x 已有的实现，要么指向新写的转结构入口，要么指向拒绝桩；DXGI 基础函数表另按接口版本整张填 1.0～1.6.1 中的一张（`UmdPolicy.h` 的 `DxgiTableFor`，填表在 `DxgiFns.cpp` 的 `FillDxgiBaseFunctions`），缺省 2.6 接口填 1.6.1 表。开关只有一处判定，系统侧读值在 `X3Smoke.cpp`，判定在 `UmdPolicy.h`。

接口版本与功能等级是两条线：能力应答 `D3D11DDICAPS_3DPIPELINESUPPORT` 缺省报 `0xF`（10_0～11_1，运行时给 11_1），按预核与两个关闭开关降档（见[功能等级上报](../../../d3d11/feature-level/reporting/README.md)）。运行时按上报的最高接口版本用对应的设备函数表（缺省 2.6），与功能等级无关。

## D3D-LOAD-D111-VER 接口版本表

### 触发条件

当运行时调 `GetSupportedVersions` 时。

### 流程

1. `EvaluateD3D11Switch` 给出开关结果：开（缺省或旧写法）或关（回退、环境变量取 `0`、两处关闭文件之一）。
2. 开关关时返回 10.x 的 6 项，与 [设备创建](../device-creation/reference.md#报的接口版本)的表相同。
3. 开关开时返回 7 项（接口档关闭时）；接口档缺省 26 时在 11.1 之后再追加 WDDM 1.3～2.6 五项，共 12 项。前 6 项不动，只追加 D3D11.1 一项。11.0 的两个接口（`0x000b000a`、`0x000b000b`）不报：本驱动只实现 11.1 的设备函数表，11.0 表比它少 5 项、16 个槽的函数类型不同，按 11.1 表填会越界写 `[SDK: um/d3d10umddi.h:2386-2561、:2812-2995]`。
4. 版本值与能力类型写死在 `UmdPolicy.h`，单测不需要 WDK 头；`Adapter.cpp` 用 `static_assert` 对齐 WDK 头的取值。

三项的原值见 [reference.md](reference.md#接口版本与能力应答)。

## D3D-LOAD-D111-CAP 能力应答与格式能力位

### 触发条件

当运行时调 `GetCaps` 查询 11.1 新增的能力类型，或对 11.x 设备调 `CheckFormatSupport` 时。

### 流程

1. `GetCaps` 只回答五类 11.1 能力，其余类型返回全 0。
2. `D3D11DDICAPS_3DPIPELINESUPPORT`（130）不在这里回答，仍由设备创建的 `PipelineSupportCaps` 给两档。
3. 11.x 设备的 `CheckFormatSupport` 在 10.x 的应答位之外另置四位，逐格式按屏能力查询；`UAV_WRITES` 不报。

### 格式能力位

| 位 | 取值 | 什么时候报 |
|---|---|---|
| `VERTEX_BUFFER` | `0x100` | 该格式能做顶点拾取——按 `PIPE_BUFFER` 目标查询渲染屏的 `is_format_supported`（`PIPE_BIND_VERTEX_BUFFER`）。panfrost 的支持逐格式记在格式表的 VB 位；softpipe 对顶点拾取不挑格式 |
| `BUFFER` | `0x400` | 该格式能建有类型的缓冲视图——按 `PIPE_BUFFER` 目标查询 `PIPE_BIND_SAMPLER_VIEW`，与建资源的判据同一条 |
| `SHADER_GATHER` | `0x4000` | 能当采样视图就能 gather4，整数格式也报（gather4 不过滤；D3D11 起可取多分量格式的任一分量 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 第 22.4.2 节]`），不跟 `SHADER_SAMPLE` 走：纯整数格式不报 `SHADER_SAMPLE`。SM4.1 的 gather4 已在翻译链里（`ShaderTGSI.c` 译成 `TGSI_OPCODE_GATHER4`，`tgsi_to_nir` 接手），panfrost 报 gather 上限 4 分量 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:848-852]` |
| `OUTPUT_MERGER_LOGIC_OP` | `0x2000` | 能当渲染目标且是纯 UINT 格式：逻辑运算只能用在纯 UINT 的渲染目标上（D3D11.1 的 API 规则），`CreateBlendState11_1` 按同一口子接进 panfrost 的 blend CSO |
| `UAV_WRITES` | `0x200` | 功能等级是 10_x 时不报；11_x 时按 11_0 硬件格式表里的有类型 UAV 写格式报，三种 R32 另报有类型读 `UAV_READS`（`0x20000`），能不能当存储图像再按 Mali 的图像格式规则判——判据与用例见[可读写资源的格式能力](../../../d3d11/uav/format-caps/README.md) |

- 这几位逐格式按屏的真实能力查询，与建资源同一条 `is_format_supported`——报告了的位要真能用。仿 panfrost v10 的测试屏（`RK_D3D10_FAKE_SCREEN=pan10`）走同一入口，开发板上的格式能力与族内核对由它在电脑上复现（`Device.cpp` 的 `CheckFormatSupportCaps`）。
- 族内一致：运行时对 10.1 设备的族内核对是对 `CheckMultisampleQualityLevels` 的（[D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验)），11.1 位不在其列——WARP 的 11.1 位族内本来就不同（如 `OUTPUT_MERGER_LOGIC_OP` 只在 UINT 上有），运行时照样接受设备。本驱动的回答与 WARP 同为逐格式报真实能力，不做全族取交。
- 电脑上的复现：`RK_UMD_D3D11=1` 加 `RK_D3D10_FAKE_SCREEN=pan10`，`d3d11probe -swdll <x64 的 rk3588gpu_umd_x64.dll>` 缺省套的 `TEST device_created PASS`、用户态驱动日志有 `d3d11: runtime accepted the D3D11.1 DDI device (FL 10_1) …`——运行时的族内核对带着新位通过。

## D3D-LOAD-D111-FUNC 设备函数表与 11.0 签名变化的入口

### 触发条件

当 `CreateDevice` 收下 11.0 或 11.1 接口时。

### 流程

1. 收哪些接口：`0x000b000f`（D3D11.1）与 WDDM 1.3 起的接口。条件是开关打开且回退开关关着——与上报口径一致。不满足时返回 `E_FAIL`，REJECT 日志列出可收的项。11.1 之前的 11.x 接口（11.0、Win7 版 11.0、11.1 RC）不报，运行时选了也写一行原因（`only the 11.1 table is implemented`）后返回 `E_FAIL`（`UmdPolicy.h` 的 `DdiInterfaceIsPre11_1`）。
2. 开关的答案记在适配器上：本适配器第一个 `CreateDevice` 读一次（`Adapter::d3d11`），之后不再读，一个适配器内建的设备口径一致；`GetSupportedVersions` 与 `GetCaps` 仍每次现读。
3. 填 11.1 表，整表按 `D3D11_1DDI_DEVICEFUNCS` 的大小清零后逐项填 `[SDK: um/d3d10umddi.h:2812-2995]`。
4. 填 155 项，两项留 NULL。函数指针类型与 10.0 / 10.1 表完全相同的 79 项里，77 项直接填 10.1 已在用的实现，`pfnResetPrimitiveID` 与 `pfnSetVertexPipelineOutput` 照 10.x 路径清成 NULL（槽类型是 `PFND3D10DDI_RESETPRIMITIVEID`、`PFND3D10DDI_SETVERTEXPIPELINEOUTPUT`）。其余是新写的入口：`RelocateDeviceFuncs11_1` 是空实现，11.0 新签名的 7 项、11.1 新签名的 8 槽 6 函数、11.1 变签名的状态与着色器创建 10 项、11.1 表尾新增的 5 项，以及 11.0 新增段 47 项的接线。
5. 填表语句赋给的是 11.1 表的成员类型，签名不符编不过；没有一项把旧签名的函数强转进新槽。

### 11.0 签名变化的接法

10.1 → 11.0 同名但签名变了 10 项（机器 diff `D3D10_1DDI_DEVICEFUNCS` 与 `D3D11DDI_DEVICEFUNCS`）`[SDK: um/d3d10umddi.h:1855-1980、:2386-2561]`：

| 项 | 11.0 起的类型 | 实现 |
|---|---|---|
| `pfnRelocateDeviceFuncs` | `PFND3D11DDI_RELOCATEDEVICEFUNCS` | 空实现 |
| `pfnSetRenderTargets` | `PFND3D11DDI_SETRENDERTARGETS` | `SetRenderTargets11`，另绑像素阶段的可读写资源 |
| `pfnCalcPrivateResourceSize`、`pfnCreateResource` | `PFND3D11DDI_CALCPRIVATERESOURCESIZE` / `_CREATERESOURCE` | `CalcPrivateResourceSize11`、`CreateResource11` |
| `pfnCalcPrivateShaderResourceViewSize`、`pfnCreateShaderResourceView` | `PFND3D11DDI_CALCPRIVATESHADERRESOURCEVIEWSIZE` / `_CREATESHADERRESOURCEVIEW` | `CalcPrivateShaderResourceViewSize11`、`CreateShaderResourceView11` |
| `pfnCalcPrivateDepthStencilViewSize`、`pfnCreateDepthStencilView` | `PFND3D11DDI_CALCPRIVATEDEPTHSTENCILVIEWSIZE` / `_CREATEDEPTHSTENCILVIEW` | `CalcPrivateDepthStencilViewSize11`、`CreateDepthStencilView11` |
| `pfnCalcPrivateGeometryShaderWithStreamOutput`、`pfnCreateGeometryShaderWithStreamOutput` | 11.1 表里又变（`PFND3D11_1DDI_*`） | 按 11.1 签名实现 `*WithStreamOutput11_1` |

- 11.0 的签名到 11.1 表没有再变（这 7 槽在 `D3D11_1DDI_DEVICEFUNCS` 里仍是 `PFND3D11DDI_*` 类型），同一份实现服务两张表 `[SDK: um/d3d10umddi.h:2812-2995]`。
- 声明与填表都在 `Device.cpp`：`Resource.h`、`Shader.h`、`OutputMerger.h` 不给新入口加声明。
- GS 带流输出的两项例外：11.1 表把参数里的 IO 签名结构换成 `D3D11_1DDIARG_STAGE_IO_SIGNATURES`，写 11.0 签名版没有可填的槽，直接按 11.1 签名实现 `[SDK: um/d3d10umddi.h:2792-2795]`。

不支持输入的拒绝，回错都是 `E_OUTOFMEMORY`（经 `pfnSetErrorCb`）：运行时只把这个错当资源不足，别的错误码会当致命错误丢设备。

| 入口 | 拒绝的输入 | 动作 | 日志写什么 |
|---|---|---|---|
| `CreateResource11` | MiscFlags 里接不了的位（资源钳制、GDI 兼容、受保护内容、平铺、跨适配器、`NO_SHADER_ACCESS`、`PHYSICALLY_CONTIGUOUS` 等）；`ByteStride` 不是 4 的倍数，或非 0 却用在非 buffer 维度 | 建资源失败 | MiscFlags 原值、不认识的位、ByteStride、维度、BindFlags、资源句柄 |
| `CreateShaderResourceView11` | `BUFFEREX` 既不是原始视图（缺 RAW）、资源也没有结构步长；原始或结构化视图的字下标越过缓冲 | 建视图失败 | 格式、Flags、FirstElement、NumElements、ByteStride、缓冲字节数、资源与视图句柄 |
| `SetRenderTargets11` | 渲染目标个数加可读写资源个数超过该等级的 OM 槽数（11_0 为 8，11_1 为 64）；更新段的起点就越界 | 这批 UAV 一个都不绑，RTV / DSV 仍然绑 | 两个个数、合计、上限、起始槽 / `UAVStartSlot`、`NumUAVs` 与更新范围 |

- MiscFlags 里转发给 10.x 路径的位：`AUTO_GEN_MIP_MAP`（带 `MISC_GENERATE_MIPS` 的资源，`pfnGenMips` 在 11.1 与 10.x 两张表都接）、`SHARED`、`DISCARD_ON_PRESENT`、`REMOTE`、`DISPLAYABLE_SURFACE`（flip 模型后备缓冲的判据要读它）与 `SHARED_KEYEDMUTEX`（折成 `SHARED`：keyed mutex 的获取释放全在 DXGI 层，DDI 没有对应调用）。
- `CreateDepthStencilView11` 收下 `Flags` 的只读深度与只读模板两位（11_0 起的必备功能），记在视图上；绑定时只读的面照测不写，见 [design.md 的只读深度模板视图](#只读深度模板视图)。
- `SetRenderTargets11` 的可读写资源按等级绑：11_1 绑顶点、外壳、域、几何与像素五个阶段，11_0 只绑像素；本批与 `UAVRangeStart` / `UAVRangeSize` 的并集整段重绑，范围内、本批之外的槽解绑，`NumUAVs` 为 0 时也按范围解绑。初始计数与解绑复用计算侧的代码。槽位与计数缓冲的约定见 [可读写资源的声明与读取 › 槽位约定](../../../d3d11/sm5/uav-load/README.md#槽位约定)，实现见 [绑定 › 输出合并侧的绑定](../../../d3d11/uav/binding/README.md#输出合并侧的绑定)。
- 转发并收下的位：`DRAWINDIRECT_ARGS`（资源加 `PIPE_BIND_COMMAND_ARGS_BUFFER`）、`BUFFER_ALLOW_RAW_VIEWS`、`BUFFER_STRUCTURED`；`ByteStride` 非 0 是结构化缓冲，只对 `BUFFER` 维度成立且必须是 4 的倍数。收下集合与步长判定在 `UavPolicy.h` 的 `UavCreatePolicyFor`，`CreateResource11` 只按结论行动。
- 原始与结构化缓冲的 SRV 建成 `R32_UINT` 的缓冲采样视图（`CreateShaderResourceView11`），槽位约定见 [可读写资源的声明与读取 › 槽位约定](../../../d3d11/sm5/uav-load/README.md#槽位约定)。
- `SetRenderTargets11` 按约定不该返回错误（`pfnSetErrorCb` 只用于设备移除一类），"拒绝"就是不绑这批 UAV `[SDK: um/d3d10umddi.h:2330-2346]`。`NumUAVs` 与 `UAVRangeSize` 都为 0 时这条路径先走 10.x 的渲染目标与深度模板视图，然后立即返回，不修改可读写资源状态、不写日志。运行时只在 11_0 起的功能等级上传非 0 的 `NumUAVs`。
- 这 7 个函数的接法移植自 `ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/`：转结构后走 10.x 实现的骨架沿用；接不了的输入按本驱动的口径改成拒绝并记日志（virtio 是折成相近格式继续建），它的虚拟 GPU 层（UAV 绑定、计数器）没有带入 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Resource.cpp:611-617、:1098-1134；ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/Shader.cpp:3671-3675、:3971-4026；ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/OutputMerger.cpp:565-569、:642-670、:1350-1400]`。

### 只读深度模板视图

`D3D11DDIARG_CREATEDEPTHSTENCILVIEW::Flags` 的两位 `D3D11_DDI_CREATE_DSV_READ_ONLY_DEPTH`（0x1）与 `_READ_ONLY_STENCIL`（0x2） `[SDK: um/d3d10umddi.h:690-692]` 是 11_0 起的必备功能：同一深度面可以同时作深度附件与着色器资源，只读的面只测不写。

- `CreateDepthStencilView11` 把两位记在 `DepthStencilView::read_only`；两位以外的位 DDI 没有定义，写一行后忽略。10.x 的建视图入口记 0。
- `SetRenderTargets` 把当前视图的标志记到 `Device::zs_read_only`，`BindDepthStencilState` 按 `UmdPolicy.h` 的 `DsaVariantFor` 取深度模板状态的变体：没绑视图时关深度与模板；视图格式没有模板分量时关模板；只读深度时 `depth_writemask` 为 0；只读模板（且格式有模板分量）时两面的模板写掩码为 0。
- 变体在第一次用到时建，改出来与原状态相同时复用原状态的 CSO（`DepthStencilState::variant`），销毁状态时一并删除。
- 同一资源同时作采样源与深度附件时，panfrost 是否引入额外的同步或解压，要上板核对（深度测试结果、读回的深度值、内核日志无页错误）。

## D3D-LOAD-D111-SIG 11.1 签名变化与状态着色器创建

### 11.1 签名变化的接法

11.0 → 11.1 同名但换了签名的项里，常量缓冲偏移、拷贝与上传的标志、`Flush` 的标志共 8 槽；混合状态、光栅状态与各着色器创建的 10 项；其余 6 项（HS / DS / CS 常量缓冲与外壳 / 域着色器创建）是 11.0 新增阶段的入口，随各自的模块按 11.1 槽的类型接上：CS 常量缓冲归[计算着色器 › 着色器对象与绑定](../../../d3d11/compute/shader-binding/README.md)，外壳与域的创建三项与 HS / DS 常量缓冲两槽归[外壳与域着色器的接口](../../../d3d11/tessellation/ddi/README.md)（机器 diff `D3D11DDI_DEVICEFUNCS` 与 `D3D11_1DDI_DEVICEFUNCS`）`[SDK: um/d3d10umddi.h:2386-2561、:2812-2995]`：

| 项 | 11.1 起的类型 | 接法 |
|---|---|---|
| `pfnVsSetConstantBuffers`、`pfnPsSetConstantBuffers`、`pfnGsSetConstantBuffers` | `PFND3D11_1DDI_SETCONSTANTBUFFERS`（多 `pFirstConstant` / `pNumConstants` 两个数组） | `VsSetConstantBuffers11_1` 等三个入口（`Shader.cpp`），偏移与个数接进 `pipe_constant_buffer` |
| `pfnResourceCopyRegion`、`pfnResourceConvertRegion` | `PFND3D11_1DDI_RESOURCECOPYREGION`（多 `CopyFlags`） | 同一个 `ResourceCopyRegion11_1` 兼填两槽：转掉标志走 10.x 的 `ResourceCopyRegion`（10.1 表的 Convert 槽填的也是 `ResourceCopyRegion`） |
| `pfnResourceUpdateSubresourceUP`、`pfnDefaultConstantBufferUpdateSubresourceUP` | `PFND3D11_1DDI_RESOURCEUPDATESUBRESOURCEUP`（多 `CopyFlags`） | 同一个 `ResourceUpdateSubResourceUP11_1` 兼填两槽：转掉标志走 10.x 的 `ResourceUpdateSubResourceUP` |
| `pfnFlush` | `PFND3D11_1DDI_FLUSH`（多 `FlushFlags`，返回 `BOOL`） | `Flush11_1`（`Device.cpp`）：标志不读、照冲并返回 `TRUE` |

- 常量缓冲的窗口：`pFirstConstant` / `pNumConstants` 的单位是着色器常数（一个 16 字节），折成 `pipe_constant_buffer` 的 `buffer_offset` / `buffer_size`。panfrost 认 16 字节对齐的偏移（能力 `constant_buffer_offset_alignment` = 16），常数正好 16 字节，天然满足 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:786；mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c:1012-1021]`。窗口是纯函数 `CbWindowFor`：两个数组都没给时窗口等于整个缓冲（与 10.x 路径同值）；个数钳到缓冲剩余长度；偏移按 64 位计算（32 位乘 16 会回绕）。
- panfrost 把 0 号槽里的常量推送进着色器（CPU 在绘制时从缓冲的映射里取着色器用到的字）。取数按窗口截：窗口外的字按 0 推送，窗口也截到缓冲末尾，不读缓冲之外的内存（功能规范 7.5 节：越界读按绑定的大小判定，结果为 0 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:7323]`；`pan_push_const.h`）。缓冲拷贝走 GPU 时常量缓冲可以由 GPU 写，读映射之前先登记读（写者是别的批时提交它）并等 BO 上的写完成；写者就是本批时取到的是写之前的内容，写一行原因（`pan_cmdstream.c` 的 `panfrost_push_const_source`）。
- 没有 CPU 映射的缓冲取不到推送字：只有 GPU 地址的平铺缓冲与导入时标了 `PIPE_RESOURCE_FLAG_UNMAPPABLE` 的分配作 0 号槽时，推送字按 0 推送，第一次写一行 `push constants: buffer ... has no CPU mapping` 并写出是哪一类（`pan_push_const.h` 的 `pan_push_const_source_of`）。着色器读哪几个字在编译时定，编好的程序从推送区读，发绘制时不能改回 UBO 读取。按 D3D11 的规则这两类不会作常量缓冲：平铺资源不允许常量缓冲绑定（功能规范 5.9.2.3 节，`panfrost_resource_create_gpu_va_buffer` 对带 `PIPE_BIND_CONSTANT_BUFFER` 的平铺缓冲拒绝建立并写原因），不可映射的共享分配只有可显示候选的二维纹理 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 5.9.2.3 "Supported Bind Flags ... (not _CONSTANT_BUFFER ...)"]`。
- D3D11 运行时在 API 层把 `first` / `num` 非 16 常数（256 字节）倍数的调用整个丢掉，DDI 侧只会收到 16 的倍数；驱动的算法不依赖这条规则，任何值都计算得出结果（单测输入了非倍数值）。
- `CopyFlags`（`NO_OVERWRITE` / `DISCARD` / `TILEABLE`）与 `FlushFlags`（`UNLESS_NO_COMMANDS`）都是性能提示 `[SDK: um/d3d10umddi.h:2572-2578、:2638-2643]`；头文件对 Flush 标志写的总原则是不认识新位的驱动保守地按原样做 `[SDK: um/d3d10umddi.h:2568-2570]`，拷贝标志按同一条原则对待 `[推断]`。本驱动上传仍按 `DISCARD_RANGE` 映射、Flush 仍冲一次，没有要拒绝的输入，不写拒绝日志。
- 接不了的输入只有一种：常量缓冲窗口的偏移越过缓冲末尾（`first`×16 ≥ 缓冲字节数）。运行时按 API 约定不该送；送了就绑空窗口（`SetConstantBuffers` 是 void 入口，返回不了错误）并按"拒绝要写原因"记日志。
- 这 6 个函数的骨架移植自 `ref/virtio-win-mesa`：`Shader.cpp` 的 `SetConstantBuffersRange` 与三个 `*SetConstantBuffers11_1`、`Resource.cpp` 的 `ResourceCopyRegion11_1` / `ResourceUpdateSubResourceUP11_1`、`Device.cpp` 的 `Flush11_1`；它的发布缓冲与绑定追踪是它虚拟 GPU 层的东西，没有带入 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Shader.cpp:1952-2069；ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/Resource.cpp:1931-1980]`。

### 11.1 状态与着色器创建的接法

11.1 把混合状态、光栅状态与四个着色器创建的参数结构换了版（`D3D11_1_DDI_BLEND_DESC`、`D3D11_1_DDI_RASTERIZER_DESC`、IO 签名结构换成 `D3D11_1DDIARG_STAGE_IO_SIGNATURES`，GS 带流输出的声明结构换成 11.0 版的 `D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT`）`[SDK: um/d3d10umddi.h:2580-2636、:2763-2795、:1986-2002]`。10 个槽各接一个 `*11_1` 函数，转成 10.x 结构后走现有路径：

| 项 | 接法 |
|---|---|
| `pfnCalcPrivateBlendStateSize`、`pfnCreateBlendState` | `CalcPrivateBlendStateSize11_1` / `CreateBlendState11_1`（`OutputMerger.cpp`）：逐 RT 抄成 10.1 结构走 `CreateBlendStateFrom10_1`（10.1 的 `CreateBlendState1` 挪出的共用主体）；逻辑运算单独传 |
| `pfnCalcPrivateRasterizerStateSize`、`pfnCreateRasterizerState` | `CalcPrivateRasterizerStateSize11_1` / `CreateRasterizerState11_1`（`Rasterizer.cpp`）：`ForcedSampleCount` 收 0、1、4、8、16（软件屏上只收 0 与 1，其余拒绝并记值），取值记在光栅状态上；其余 10 个字段逐字段抄成 10.x 结构走现有 `CreateRasterizerState` |
| `pfnCalcPrivateShaderSize`、`pfnCreateVertexShader`、`pfnCreateGeometryShader`、`pfnCreatePixelShader` | `*11_1` 四个入口（`Shader.cpp`）：IO 签名参数没有消费者，直接调 10.x 的同名实现并传 NULL |
| `pfnCalcPrivateGeometryShaderWithStreamOutput`、`pfnCreateGeometryShaderWithStreamOutput` | `CalcPrivateGeometryShaderWithStreamOutput11_1` / `CreateGeometryShaderWithStreamOutput11_1`（`Shader.cpp`）：多流与非 0 光栅化流拒绝并记值，声明逐条抄成 10.x 结构（丢 `Stream`），步长取 `BufferStridesInBytes[0]`，转调 10.x 的 `CreateGeometryShaderWithStreamOutput` |

- 混合状态的逻辑运算：能力应答里 `OutputMergerLogicOp` 报告了支持，这里接上——`LogicOpEnable` 与 `LogicOp` 映射进 `pipe_blend_state` 的 `logicop_enable` / `logicop_func`（`D3D11_1_DDI_LOGIC_OP` 16 个值与 `PIPE_LOGICOP_*` 一一对应，`translateLogicOp`）。gallium 的逻辑运算只有全管线一份、不是每个 RT 一份：取第一个开了 `LogicOpEnable` 的 RT 的值（运行时建混合状态时要求各 RT 的 `LogicOp` 一致 `[推断]`）；panfrost 的 blend CSO 认这两个字段 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_blend_cso.c:70-71]`。同一 RT 上 `LogicOpEnable` 与 `BlendEnable` 互斥（头文件注明运行时不送两个都开的组合）`[SDK: um/d3d10umddi.h:2605]`：开了逻辑运算就把 `blend_enable` 关掉再按原样写。
- 光栅状态的 `ForcedSampleCount`（强制采样数）：判定是纯函数 `ForcedSampleCountVerdictFor`（输入取值与是否软件屏）。取值记在光栅状态上；panfrost 屏上建完 CSO 后经私有入口 `panfrost_rasterizer_set_force_samples` 把大于 0 的取值记到光栅 CSO（gallium 的 `pipe_rasterizer_state` 没有这个字段），由绘制时的批次与帧缓冲描述符使用，见[与目标无关的光栅化](../../../d3d11/fl11-1/tir/design.md)。

| 取值 | 处理 | 理由 |
|---|---|---|
| 0 | 收下 | 不强制采样数，即 10.x 的行为 |
| 1 | 收下，取值记在光栅状态上，panfrost 屏上交私有入口；配多重采样目标时绑多重采样变体 | 按 1 采样图样光栅化，SampleMask 生效（功能规范 3.5.6.2 节）。运行时在 11.1 接口下报 `MultisampleRTVWithForcedSampleCountOne=TRUE`，不挡 1，dwm 就送 1；单采样目标上与 0 结果相同 |
| 4、8、16（panfrost 屏） | 收下，取值记在光栅状态上 | 独立于目标的光栅化：只绑可读写资源时是 FL 11_0，带渲染目标时是 FL 11_1 |
| 大于 1（软件屏） | 拒绝并记值 | 软件屏没有 panfrost 的私有入口与采样图样，做不出与目标无关的光栅化 |
| 2 与其它值 | 拒绝并记值 | 功能规范 3.5.6.1 节的合法值只有 0、1、4、8、16；WARP 对 2 同样拒绝 |

- `ForcedSampleCount=1` 配多重采样渲染目标：运行时放行这个组合。绑 `multisample = 1` 的变体，绘制描述符取应用的采样掩码；panfrost 的帧缓冲描述符按目标采样数存、按单采样图样光栅化。单采样目标上绑原来那一份，与 0 相同；dwm 的渲染目标是单采样，命令流不变。
- 大于 1 时绑的也是多重采样变体。单采样变体的 `multisample` 为 0，v10 会把绘制描述符的 `sample_mask` 填成 `0xFFFF`，覆盖位数等于强制采样数。做法见[与目标无关的光栅化](../../../d3d11/fl11-1/tir/design.md)。
- 大于 1 的取值到电脑上的现状：同一版运行时在 FL 10_1 设备上对 4、8、16 在 API 层直接返回 `E_INVALIDARG`，走不到驱动的收下分支；11_1 设备上运行时放行。无附件帧缓冲的尺寸与帧缓冲描述符的取值见[与目标无关的光栅化](../../../d3d11/fl11-1/tir/design.md)。
- IO 签名结构换成 11.1 版（条目 `D3D11_1DDIARG_SIGNATURE_ENTRY2` 多了 `RegisterComponentType` / `MinPrecision` / `Stream`）`[SDK: um/d3d10umddi.h:2655-2705]`：转成 10.x 结构后没有消费者——本驱动的 10.x 着色器路径从字节码自身的声明取输入输出，从不读 `pSignatures`。11.x 入口把 NULL 传给 10.x 实现，不做逐条目转换。virtio-win-mesa 的 `ConvertStageSignatures11_1` 转了再传，因为它的 10.x 路径要读；本驱动不读，转了也是丢弃。
- GS 带流输出的收下与拒绝：11.0 版声明结构每条输出多了 `Stream`、步长换成数组、多了 `RasterizedStream`（0..3 = 哪条流送光栅化，~0u = 都不送）`[SDK: um/d3d10umddi.h:1986-2002]`。几何着色器实例化与多流的三样字段都收下：声明的流号进 `pipe_stream_output_info` 每条输出的 `stream` 字段、步长按缓冲进 `stride[]`、`RasterizedStream` 记到 panfrost 的着色器对象上（多流的几何着色器按它选送光栅化的流，见[几何着色器实例化与多流](../../../d3d11/pipeline/gs-instancing-streams/design.md)）；形状判定（流号 0..3、同一缓冲只收一条流、`RasterizedStream` 越界、缓冲槽号 0..3、被写缓冲槽有步长、步长 4 的倍数且不超过 2048 字节）在 `GsStreamPolicy.h`，违反时建着色器失败并写取值。`RasterizedStream` = ~0u 且无 GS 字节码（D3D11 无 GS 流输出的唯一写法）走现有 so_only 路径，与 10.1 接口上 ANGLE 的流输出同一条代码。

回错同 11.0 那节的口径：`E_OUTOFMEMORY`（经 `pfnSetErrorCb`）。每个原因只写第一次，之后按 `d3d10umd_log_slot` 限频。

| 入口 | 拒绝的输入 | 动作 | 日志写什么 |
|---|---|---|---|
| `CreateRasterizerState11_1` | `ForcedSampleCount` 不在 0、1、4、8、16 之内（含 2）；软件屏上大于 1 | 建状态失败 | `ForcedSampleCount` 原值；软件屏的原因写没有 panfrost 的私有入口，集合外的原因写允许的取值 |
| `SetRenderTargets` | 软件屏、帧缓冲采样数大于 1 | 仍记下绑定，回 `E_OUTOFMEMORY` | `samples` 的取值；softpipe 不支持 `sample_count` 大于 1 |
| `CreateGeometryShaderWithStreamOutput11_1` | 某条输出声明的 `Stream` 不是 0..3 | 建着色器失败 | 声明序号、`Stream` 原值（非 0 流收下，只拒越界） |
| 同上 | 两条不同的流写同一个缓冲槽（同一缓冲只收一条流） | 建着色器失败 | 声明序号、缓冲槽、两个流号 |
| 同上 | `RasterizedStream` 不是 0..3 也不是 ~0u | 建着色器失败 | `RasterizedStream` 原值 |
| 同上 | `NumStrides` 超过 4；被写的缓冲槽没有对应步长（槽号 ≥ `NumStrides`）；被写到的缓冲步长为 0 / 不是 4 的倍数 / 超过 2048 字节 | 建着色器失败 | 缓冲槽与步长原值（`NumStrides` 越界时写 `NumStrides` 与驱动上限；槽无步长时写槽号与 `NumStrides`） |
| 同上 | 字节码是 VS 的（so_only）而某条声明带非 0 流 | 建着色器失败 | 声明序号、`Stream` 原值（VS 只有一条流） |
| 同上 | `NumEntries` 超过 `PIPE_MAX_SO_OUTPUTS`（128） | 建着色器失败 | `NumEntries`、驱动上限 |

- `NumEntries` 上限是防御：API 的声明条数上限是 64（0～64），运行时不会送超 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d10/nf-d3d10-id3d10device-creategeometryshaderwithstreamoutput]`；10.x 路径按 128 项（`PIPE_MAX_SO_OUTPUTS`）的定长数组收，超上限先拒，免得越界。
- 移植来源：`translateLogicOp`（16 值 switch）与 GS 带流输出的转结构骨架（步长取 `BufferStridesInBytes[0]`、`RasterizedStream` 判 ~0u）移植自 `ref/virtio-win-mesa`（MIT）；它的多路拒绝没有——它把多流原样送虚拟 GPU 层，本驱动按 10_1 的口径自己加 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/OutputMerger.cpp:898-940、:1074-1110；ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/Shader.cpp:2090-2130]`。

### 10_1 设备上收下的中性取值

11.x 接口建状态、视图与资源的入口多了 10.x 没有的字段。字段取中性值、行为与 10.x 相同时，一律收下，不记拒绝。

| 入口 | 新字段 | 收下的取值（等同 10.x） | 仍拒绝的取值与理由 |
|---|---|---|---|
| `CreateBlendState11_1` | 每个 RT 的 `LogicOpEnable` / `LogicOp` | `LogicOpEnable=FALSE`（此时不读 `LogicOp`）；`LogicOpEnable=TRUE` 的 16 种运算也收（能力应答报告了逻辑运算） | 无 |
| `CreateRasterizerState11_1` | `ForcedSampleCount` | 0、1；panfrost 屏上 4、8、16 也收（取值记在状态上，不是 10.x 的中性值，见[与目标无关的光栅化](../../../d3d11/fl11-1/tir/design.md)） | 不在 0、1、4、8、16 之内（含 2，功能规范 3.5.6.1 节）；软件屏上大于 1：软件屏没有 panfrost 的私有入口 |
| `CreateDepthStencilView11` | `Flags` | 0；只读深度、只读模板两位也收（11_0 起的必备功能，运行时在 10_x 等级不送） | 无；两位以外的位写一行后忽略 |
| `CreateShaderResourceView11` | 维度 `BUFFEREX` | 原始视图（`Flags` 带 RAW）与结构化视图（资源有 `ByteStride`）建成 `R32_UINT` 的缓冲采样视图；其余维度原样转 10.x | `BUFFEREX` 既无 RAW、资源也没有结构步长；字下标越过缓冲 |
| `CreateResource11` | `MiscFlags` 的 11.x 位、`ByteStride` | `MiscFlags` 含 10.x 的位、`SHARED_KEYEDMUTEX` 与 `DRAWINDIRECT_ARGS` / `BUFFER_ALLOW_RAW_VIEWS` / `BUFFER_STRUCTURED`；`ByteStride=0`，或 buffer 维度上 4 的倍数 | 资源钳制、GDI 兼容、受保护内容、平铺、跨适配器、`NO_SHADER_ACCESS` 等位；`ByteStride` 非 4 的倍数或非 buffer 维度 |
| `SetRenderTargets11` | 6 个 UAV 参数 | `NumUAVs=0` 且 `UAVRangeSize=0`：不改 UAV 状态，与 10.x 逐句相同；句柄全空或只给范围：把这段槽绑空（解绑） | 超过该等级 OM 槽数的组合（防御）：这批 UAV 不绑。10_1 设备上运行时不会传非 0 的 `NumUAVs` |
| `CreateGeometryShaderWithStreamOutput11_1` | 声明的 `Stream`、`RasterizedStream`、步长数组 | `Stream=0`；`RasterizedStream` 为 0 或 ~0u | `Stream` 非 0、`RasterizedStream` 为 1～3：多流输出是 FL 11_0 |
| `CreateVertexShader11_1` 等三项 | 11.1 版 IO 签名 | 任意（本驱动不读） | 无 |

- `CreateResource11` 的边界位里，GDI 兼容（`0x200`）仍在拒绝集，keyed mutex（`0x100`）收下后折成 `SHARED`；两位在 DDI 头里只是保留值 `[SDK: um/d3d10umddi.h:384-385]`。开发板上 10.1 接口的建资源日志只见过 `MiscFlags` 为 `0x0`、`0x2`、`0x8`、`0x20000`、`0x20002` 五种；11.1 接口下是否会送 `0x200` 未验证。
- `ClearView11_1` 是新入口，不在本表。它收渲染目标、无序访问视图和只含深度的深度模板视图。做法见[按矩形清视图](#按矩形清视图)。

## D3D-LOAD-D111-NEW 11.1 新增入口与直接翻转询问

### 11.1 新增入口的接法

11.1 表比 11.0 表多的 5 项在表尾 `[SDK: um/d3d10umddi.h:2778-2782、:2802-2806、:1467-1468]`：

| 项 | 接法 |
|---|---|
| `pfnDiscard` | `Discard11_1`（`Device.cpp`）：收下不做。丢弃是提示（丢弃后内容规格上"未定义"，留着不清同样满足），记原因日志 |
| `pfnAssignDebugBinary` | `AssignDebugBinary11_1`（`Device.cpp`）：收下丢弃。能力应答报告了 `AssignDebugBinarySupport=TRUE`，运行时会送调试二进制；本驱动没有消费它的路径（着色器级调试未做），记原因日志 |
| `pfnDynamicConstantBufferMapNoOverwrite` | 直填 10.x 的 `ResourceMap`：槽类型就是 `PFND3D10DDI_RESOURCEMAP`（不是变签名项），运行时带 `D3D10_DDI_MAP_WRITE_NOOVERWRITE` 调进来，`ResourceMap` 的映射已认这个值（`PIPE_MAP_WRITE`、`PIPE_MAP_UNSYNCHRONIZED`）——与 `pfnDynamicIABufferMapNoOverwrite` 同一填法 |
| `pfnCheckDirectFlipSupport` | `CheckDirectFlipSupport11_1`（`Resource.cpp`）：按十二项条件判断，条件与返回值见[直接翻转询问](#直接翻转询问)。回 `TRUE` 与回 `FALSE` 都写一行日志（回 `FALSE` 写第一项不符与两份资源的取值），限频同 `d3d10umd_log_slot` |
| `pfnClearView` | `ClearView11_1`（`OutputMerger.cpp`，UAV 的填写在 `Uav.cpp`）：收渲染目标、无序访问视图、只含深度的深度模板视图。矩形、换算与拒绝见[按矩形清视图](#按矩形清视图) |

- 四个新写入口的"不做 / 不支持"路径都按"拒绝要写原因"记日志，限频同 `d3d10umd_log_slot`；`DynamicConstantBufferMapNoOverwrite` 直填现成函数，没有新日志。
- 移植来源：五个入口的骨架对照过 `ref/virtio-win-mesa`（`Device.cpp` 的 `Discard11_1` / `AssignDebugBinary11_1` / `CheckDirectFlipSupport11_1` / `ClearView11_1`、`OutputMerger.cpp` 的 `ClearView`，MIT）。它的四个入口都不写日志，本驱动按拒绝口径补。它的逐矩形清除分“GPU 收矩形”与“CPU 上传”两支。本驱动的渲染目标与深度走 `clear_render_target` / `clear_depth_stencil`（panfrost 用 blitter，收子矩形）；UAV 按元素字节填写 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Device.cpp:641-670；ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/OutputMerger.cpp:482-548；mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_resource.c]`。

### 按矩形清视图

`ClearView11_1` 的参数是视图类型、视图句柄、4 个浮点颜色、矩形表与矩形个数 `[SDK: um/d3d10umddi.h:2805-2806]`。入口是 `void`。拒绝只写日志，日志行见 [reference.md](reference.md)。

视图类型按 `D3D11DDI_HANDLETYPE` 区分 `[SDK: um/d3d10umddi.h:2036-2062]`。

| 类型 | 取值 | 做法 |
|---|---|---|
| 渲染目标 | 2 | `clear_render_target`。颜色经 `TranslateClearColor`。10.x 的 `ClearRenderTargetView` 仍用同一换算 |
| 深度模板 | 3 | 格式有深度且没有模板时，只清深度。标志是 `PIPE_CLEAR_DEPTH`，深度值取 `Color[0]`。NaN 写成 0，小于 0 写成 0，大于 1 写成 1。带模板或没有深度通道时写格式名与格式值，不做事 |
| 无序访问视图 | 12 | 纹理与缓冲都清。换算在 `UavClearPolicy.h` 的 `PackClearViewColor`。开发板实测运行时送的 `viewType` 是 12 |
| 视频视图 | 16、17、18 | 解码器输出、视频处理器输入、视频处理器输出。写类型原值与原因，不做事 |
| 其余取值与表外值 | | 写 `viewType` 原值，不做事 |

矩形按下面五条处理。

- `pRects` 为空，或 `NumRects` 为 0 时，清整张视图。个数为 0 时不读指针。
- 左右相等或上下相等的矩形是空矩形，跳过。`right` 小于 `left`，或 `bottom` 小于 `top`，同样跳过。
- 越界的部分夹掉。只清与视图相交的区域。
- 纹理与深度模板的矩形按像素。缓冲的矩形里 `top` 为 0、`bottom` 为 1，`left` 到 `right` 是元素范围 `[left, right)`。
- 数组视图的每个矩形只调一次清除，交整个视图的层范围，与 `ClearRenderTargetView`、`ClearDepthStencilView` 相同。层的处理在驱动：软件屏的 `util_clear_render_target` / `util_clear_depth_stencil` 逐层清；panfrost 在 blitter 不能一次画多层时逐层调 blitter。

无序访问视图的颜色换算按微软对 `ClearView` 的规定 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/nf-d3d11_1-id3d11devicecontext1-clearview]`。

- 浮点、UNORM、SNORM 与 `ClearUnorderedAccessViewFloat` 相同，由 `util_format_pack_rgba` 打包。
- 整数格式把浮点当成该通道的整数值。向零取整。越界与正负无穷夹到该通道的范围。NaN 为 0。235.0 落到 235，235.7 也落到 235。
- 3D 纹理写资源的 `target` 原值后不做。

缓冲用 `clear_buffer` 填元素范围；驱动没有 `clear_buffer` 时改为映射写。纹理用 `texture_subdata` 填子矩形；没有该入口时改为映射写。子矩形只覆盖框内的像素，框外保持原值。细节见[清除](../../../d3d11/uav/clear/README.md)。

本驱动类型 136 在平铺档上报 Tier 1，因此运行时由该回答推出的 `TiledResourcesTier` 与 `ClearViewAlsoSupportsDepthOnlyFormats` 均为 1，`MinMaxFiltering` 仍为 0。运行时会按 `ClearViewAlsoSupportsDepthOnlyFormats` 把只含深度的 ClearView 送进 `ClearView11_1`；驱动按 `viewType` 3 清深度，深度矩形随之改变。

这份选项不由驱动填写。WDK 的 `d3d10umddi.h` 没有 `ClearViewAlsoSupportsDepthOnlyFormats`。WDDM 1.3 的能力结构 `D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1` 只有 `TiledResourcesSupportFlags` 一项，没有这个字段 `[SDK: um/d3d10umddi.h:7372-7375]`。运行时的判据是类型 136 的回答：回答的 `& 1` 置位时（上报了平铺资源 Tier 1）`ClearViewAlsoSupportsDepthOnlyFormats` 为 1，`& 6` 不为 0 时（Tier 2 以上）`MinMaxFiltering` 为 1；不是按接口版本决定。本驱动在平铺档（接口不低于 1.3、功能等级 11_0 及以上、不是软件屏）上报 Tier 1，因此 `TiledResourcesTier` 与 `ClearViewAlsoSupportsDepthOnlyFormats` 为 1、`MinMaxFiltering` 为 0；接口报到 1.3（`0x000b0010`）时，运行时另将 `MapOnDefaultBuffers` 放行为 1。软件屏与 FL 11_0 以下类型 136 回 0，上述三项均为 0。实测见[WDDM 1.3 接口表 › 测试](../../../d3d11/optional/ddi-1-3/testing.md)。

### 直接翻转询问

dwm 在尝试直接翻转前、每次模式切换后、以及重建自己的交换链后，经 11.1 表的 `pfnCheckDirectFlipSupport` 向驱动查询：应用交换链的缓冲能不能不经拷贝直接翻到屏幕上。`hResource1` 是应用的交换链资源，`hResource2` 是 dwm 的交换链资源，`pSupported` 回 `TRUE` 表示可以 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_checkdirectflipsupport]`。微软页还写明：带 `D3D11_1DDI_CHECK_DIRECT_FLIP_IMMEDIATE`（0x1）时，翻页要立即发生、不跟垂直同步对齐。

判定是纯函数 `CheckDirectFlipSupportFor`，`Resource.cpp` 的 `CheckDirectFlipSupport11_1` 用 `DirectFlipSnapshot` 从两个 `Resource` 取字段、调它、按结果设 `*pSupported`、写日志。条件、次序与原因串只写在 mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h` 的 `pan_wddm_dflip_check` 一处，`CheckDirectFlipSupportFor` 是它在 `UmdPolicy.h` 名字空间里的包装；D3D12 用户态驱动判交换链缓冲能不能作直接翻转的候选时调同一个函数（[D3D12 的直接翻转](../../../d3d12/present/direct-flip/design.md)）。条件按下表次序判，第一个不满足的项就是日志写出的原因。

| 次序 | 条件 | 取值来源 |
|---|---|---|
| 1 | 两份资源的句柄都非空 | `hResource1` / `hResource2` 的驱动私有指针 |
| 2 | 两份都带 KMT 分配（内核按它翻页，没有分配就翻不了） | `Resource::hAllocation` 非 0 |
| 3 | 都是 2D 纹理 | `pipe_resource::target` |
| 4 | 都是单级 mip | `Resource::MipLevels` |
| 5 | 都是单层 | `pipe_resource::array_size` |
| 6 | 都是单采样（采样质量不计） | `pipe_resource::nr_samples` |
| 7 | 同宽同高 | `pipe_resource::width0` / `height0` |
| 8 | 同格式 | `Resource::Format` |
| 9 | 同修饰符（线性与 AFBC） | `resource_get_param` 的 `PIPE_RESOURCE_PARAM_MODIFIER` |
| 10 | 同行距，且行距取得到 | `resource_get_param` 的 `PIPE_RESOURCE_PARAM_STRIDE`（panfrost 布局的行距，AFBC 是 WSI 行距） |
| 11 | 格式在这种布局下能扫描 | `pan_wddm_display.h` 的 `pan_wddm_display_format_scannable`，与共享分配的分类（`UmdPolicy.h` 的 `FormatScanoutOkFor`）同一条判定：六个 32 位 RGB 线性即可扫描，`R10G10B10A2_UNORM` 只在 AFBC 时；依据是内核显示一侧的段选择（`driver/dispout_calc.c` 的 `RkgDispSegFormatScannable`） |
| 12 | 查询标志不带 `D3D11_1DDI_CHECK_DIRECT_FLIP_IMMEDIATE` | 本驱动没有立即翻页，带这一位一律回 `FALSE`。`DRIVERCAPS` 只置 `SupportDirectFlip` 与 `FlipCaps.FlipIndependent`，`FlipImmediateMmIo` 保持 0（`driver/qai.c` 的 `RkgDxgkQueryAdapterInfo`） |

- 条件 7～10 按 rosumd 的 `CheckDirectFlipSupport`：同 mip0 尺寸、同格式、同硬件布局、同行距 [参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:888-914]；rosumd 另比总大小，单级单层资源在这四项相同时总大小也相同，不另判。
- 不判资源的主表面身份与可显示杂项位：rosumd 不判，运行时只用交换链缓冲查询。共享与主表面分配的分类见[跨进程共享资源](../../resources/shared-resources/design.md)。
- 开发板上两份资源的实际描述：应用的可显示缓冲是 `B8G8R8A8_UNORM` 1920×1080、`MiscFlags` 0x20002、`BindFlags` 0xa8、行距 7680、单级单层单采样；dwm 的交换链缓冲是同样尺寸、格式与行距、`MiscFlags` 0x0、`BindFlags` 0xa8。两份按同一种布局建时判 `TRUE`。
- 限制：回 `TRUE` 之后是否真的进直接翻转还取决于内核侧的翻页核对（[直接翻转](../../../display/present/independent-flip/README.md#职责)）。

### 并发与加锁

- 函数表在建设备时一次填完，之后只读。
- 开关的答案按适配器记一次；`GetSupportedVersions` 与 `GetCaps` 每次现读（`State.h` 的 `Adapter::d3d11`）。
- 纯函数不持锁，输入是调用方给的副本。

## D3D-LOAD-D111-STUB 11.0 新增段的拒绝桩

D3D11.0 表比 10.1 表多的 47 项（表序 106～152，机器 diff `D3D10_1DDI_DEVICEFUNCS` 与 `D3D11DDI_DEVICEFUNCS` 核出）里 13 个槽填拒绝桩（12 个桩函数；延迟上下文与命令列表的 13 个槽由 12 个函数填，`DestroyCommandList` 兼填 `pfnRecycleDestroyCommandList`），桩函数与填表都在 `Device.cpp`（`CommandListExecute` 一组与 `FillDeviceFuncs11_1`）`[SDK: um/d3d10umddi.h:2812-2995]`。47 项里 6 项在 11.1 表里签名又变（HS / DS / CS 的 `SetConstantBuffers` 三槽与 `CreateHullShader` / `CreateDomainShader` / `CalcPrivateTessellationShaderSize`），按 11.1 槽的类型写。

用真实现的 34 项：`CreateComputeShader` 在 `Compute.cpp`；`CsSetShader` 在 `Compute.cpp`，`CsSetShaderResources` / `CsSetSamplers` / `CsSetConstantBuffers` 在 `Shader.cpp`（见[计算着色器 › 着色器对象与绑定](../../../d3d11/compute/shader-binding/README.md)）；`Dispatch` / `DispatchIndirect` 在 `Compute.cpp`（见[调度与间接调度](../../../d3d11/compute/dispatch/README.md)）；`CalcPrivateUnorderedAccessViewSize` / `CreateUnorderedAccessView` / `DestroyUnorderedAccessView` 在 `Uav.cpp`（见[视图对象](../../../d3d11/uav/views/README.md)）；`CsSetUnorderedAccessViews` 在 `Uav.cpp`（见[绑定](../../../d3d11/uav/binding/README.md)）；`ClearUnorderedAccessViewUint` / `ClearUnorderedAccessViewFloat` 在 `Uav.cpp`（见[清除](../../../d3d11/uav/clear/README.md)）；`CopyStructureCount` 在 `Uav.cpp`（见[计数器](../../../d3d11/uav/counters/README.md)）；六个 `*SetShaderWithIfaces` 在 `Shader.cpp`（见[接口与动态链接 › DDI 绑定](../../../d3d11/sm5/interfaces/README.md#DDI%20绑定)，写隐藏常量缓冲槽 14 再按阶段绑着色器）；两种间接绘制在 `Draw.cpp`（见[间接绘制](../../../d3d11/pipeline/indirect-draw/README.md)）；`SetResourceMinLOD` 在 `Resource.cpp`（见[资源最小细节级别](../../../d3d11/pipeline/min-lod/README.md)）；`CalcPrivateTessellationShaderSize` / `CreateHullShader` / `CreateDomainShader` 与外壳 / 域的八个绑定槽（`HsSetShaderResources` 等，按 `MESA_SHADER_TESS_CTRL` / `MESA_SHADER_TESS_EVAL` 绑）都在 `Shader.cpp`（见[外壳与域着色器的接口](../../../d3d11/tessellation/ddi/README.md)）。输出合并侧的可读写资源绑定不在 47 项之内：`pfnSetRenderTargets` 是 11.0 的变签名项，它的 UAV 五参接进 `Uav.cpp` 的 `UavBindOutputMerger`。

| 组 | 项 | 接法 |
|---|---|---|
| 外壳与域（0） | 无 | 创建三项与八个绑定槽全部用真实现（见[外壳与域着色器的接口](../../../d3d11/tessellation/ddi/README.md)） |
| 延迟上下文与命令列表（13） | `CommandListExecute`、`CheckDeferredContextHandleSizes`、`CalcDeferredContextHandleSize`、`CalcPrivateDeferredContextSize`、`CreateDeferredContext`、`AbandonCommandList`、`CalcPrivateCommandListSize`、`CreateCommandList`、`DestroyCommandList`、`RecycleCommandList`、`RecycleCreateCommandList`、`RecycleCreateDeferredContext`、`RecycleDestroyCommandList`（末项的槽类型与 `DestroyCommandList` 相同，填同一个函数） | 能力应答 `D3D11DDICAPS_THREADING` 回 0，运行时不会建延迟上下文，桩只是保险 |
| 可读写资源（0） | 无 | 这一段全部用真实现 |
| 调度与 MinLOD（3） | `Dispatch`、`DispatchIndirect`、`SetResourceMinLOD` | 三项都用真实现：派发接 `launch_grid`；`SetResourceMinLOD` 见[资源最小细节级别](../../../d3d11/pipeline/min-lod/README.md) |
| 间接绘制（0） | 无 | 两项都用真实现（见[间接绘制](../../../d3d11/pipeline/indirect-draw/README.md)） |

13 个槽由 12 个桩函数填：延迟上下文与命令列表 13 个槽由 12 个函数填（`DestroyCommandList` 兼填 `pfnRecycleDestroyCommandList`），槽数比函数数多 1。计算着色器的 5 个槽（建与四个绑定）、两个派发槽、UAV 视图的三个槽、计算侧的 UAV 绑定槽、两个清除槽、计数拷贝槽、六个 `*SetShaderWithIfaces` 槽、两种间接绘制的两个槽、`SetResourceMinLOD` 槽与外壳 / 域的十一个槽（建与私有区大小三项、八个绑定槽）不在本表。

三类处理：

- CalcPrivate 类 3 项按约定不能失败，返回 `sizeof(void*)`——创建一律在对应的 Create 里拒绝，运行时不会真用这块私有区；
- Create 类 2 项经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`（运行时只把这个码当资源不足，口径同本模块其余拒绝分支）；`RecycleCreateCommandList`、`RecycleCreateDeferredContext` 两个 Recycle Create 的槽类型直接返回 `HRESULT`，回同一个码；
- 其余 void 入口（设置器、命令列表）返回不了错误，记日志后不做事；口径同 `SetRenderTargets11` 与 `CsSetUnorderedAccessViews` 的越界分支（不绑、不返回错误）。

- 每个入口的日志带入口名与关键参数（句柄、槽号、个数、取值），限频同 `d3d10umd_log_slot`（前 3 次全写，之后每 1024 次一行）。
- 缺省功能等级 11_1 时，运行时会调用外壳、域、计算、UAV 与类接口的入口。延迟上下文与命令列表的 13 个桩由 `D3D11DDICAPS_THREADING` 返回 0 挡住，运行时不建延迟上下文。外壳与域的创建与绑定已全部换成真实现（创建在屏没有这两个阶段时拒绝，绑定的槽号越界不绑并写原因，见[外壳与域着色器的接口](../../../d3d11/tessellation/ddi/README.md)）。类接口的六个绑定入口已换成真实现（见[接口与动态链接 › DDI 绑定](../../../d3d11/sm5/interfaces/README.md#DDI%20绑定)），但最高档只到 10_x 时运行时不送带类链接的着色器。
- 没有移植 `ref/virtio-win-mesa` 的代码：它这 47 项是真实现（virgl 上有细分 / 计算 / UAV），没有可按原样复制的桩；对照点只有它的 `FillDeviceFuncs11_1` 表序 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/Device.cpp:745-830]`。

## D3D-LOAD-D111-DXGI DXGI 基础函数表

`CreateDevice` 时运行时按所选 D3D 接口给一张 DXGI 基础函数表（`DXGI_DDI_BASE_ARGS` 的 union 四个指针共用一块内存）。填到哪一版由 WDK 的 `IS_DXGI1_x_BASE_FUNCTIONS` 等版本宏定，判法抽成 `UmdPolicy.h` 的纯函数 `DxgiTableFor`，`DxgiFns.cpp` 用 `static_assert` 拿真实宏在代表性 Interface / Version 上同判，并按成员个数核四张表的项数——判错就是运行时按没填的槽调用，桌面无法显示 `[SDK: um/dxgiddi.h:658-667、:670-680、:685-703、:710-730；um/d3d10umddi.h:7984-7987、:7999-8002、:8028-8029]`。1.2 表的让出与收回没接，未接时的应答（回 `S_OK`、收回的 `pDiscarded` 逐个 `FALSE`）也是 `UmdPolicy.h` 的纯函数 `DxgiOfferReclaimReplyFor` / `DxgiReclaimDiscardedFor`，回执值与真实宏同判在 `DxgiFns.cpp` 用 `static_assert`。

| 表版本 | 何时判到 | 比低一版多填的项 | 接法 |
|---|---|---|---|
| 1.0（7 项） | 10.x 接口且 Version 低 16 位不到判线（10.x 看 ≥ 6009、11.x 看 ≥ 9） | —（Present、GetGammaCaps、SetDisplayMode、SetResourcePriority、QueryResourceResidency、RotateResourceIdentities、Blt 七项一直填） | 现有实现 |
| 1.1（8 项） | 10.x 接口 Version 低 16 位 ≥ 6009（开发板实测 dwm 的 `Version=0x177a`）；11.x ≥ 9 | `pfnResolveSharedResource` | `_ResolveSharedResource` |
| 1.2（15 项） | 接口 11 且 minor ≥ 14（11.1 RC 起），与 Version 无关——本驱动收的三个接口里只有 11.1（`0x000b000f`）到 | `pfnBlt1`、`pfnOfferResources`、`pfnReclaimResources`、多平面叠加四槽 | 见下 |
| 1.3（18 项） | 接口 ≥ WDDM 1.3（`0x000b0010`）——本驱动不收，判法与分支保留 | `pfnPresent1`、`pfnCheckPresentDurationSupport`（另补 GroupCaps、Reserved1/2） | 见下 |

1.2 / 1.3 新增项的接法（骨架对照 `ref/virtio-win-mesa` 的同名入口，MIT）`[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/DxgiFns.cpp:840-1050]`：

| 项 | 接法 |
|---|---|
| `pfnBlt1` | `_Blt1`（`DxgiFns.cpp`）：与 `_Blt` 同一套处理（解析、格式转换、拉伸），另带 `DXGI_DDI_ARG_BLT1` 的源矩形；见 [blit 交换链 › `_Blt`](../../present/blt-swapchain/design.md#D3D-PRES-BLT-BLIT%20_Blt) |
| `pfnOfferResources` | `_OfferResources`：资源级让出未接（`pan_resource.c` 没有钩子），收下不动内容、回 `S_OK`（应答是 `UmdPolicy.h` 纯函数 `DxgiOfferReclaimReplyFor`，与收回共用），日志写明没让出。应用仍然能用这些资源 |
| `pfnReclaimResources` | `_ReclaimResources`：没让出过就没有内容被丢弃——`pDiscarded` 给了就逐个写 `FALSE`（内容完好，每项的值是纯函数 `DxgiReclaimDiscardedFor`），回 `S_OK` |
| 多平面叠加四槽（1.2：Caps / FilterRange / CheckSupport / PresentMPO；1.3 再加 GroupCaps、Reserved1/2） | 不支持：GetCaps / GroupCaps 清零回 `S_OK`（0 个平面），CheckSupport 回 `Supported=FALSE`，PresentMPO 回 `DXGI_DDI_ERR_UNSUPPORTED`（同 `_Blt` 的"不支持"码），FilterRange / Reserved 是没有文档的占位槽（`_DxgiReserved`），回 `E_NOTIMPL`。四槽都填不留空——`IS_DXGI_MULTIPLANE_OVERLAY_FUNCTIONS` 对 `0x000b000f` + build>0 为真（开发板实测：dwm 的 Version 就是 build 1）`[SDK: um/d3d10umddi.h:8010-8017]`，运行时可能调 |
| `pfnPresent1` | `_Present1`：只交第 0 个面，把它转成 `DXGI_DDI_ARG_PRESENT`，经与 `_Present` 共用的 `PresentSurface` 交出并返回它的结果；第 1 个面起不交，只记日志。开发板实测：2.6 接口下 dwm 每次带 1 个面，LogonUI 一次带 2 个或 3 个面；每面交一次时第二次 `pfnPresentCb` 返回 `0x80070057`，LogonUI 停在登录界面。入参先核对（面数组为空、面数为 0、某面句柄为空、脏矩形个数非零而数组为空返回 `E_INVALIDARG`）；脏矩形只核对、不交给内核（交帧回调没有这个字段）；`BackBufferMultiplicity` 是多适配器链接专用的输出，不写。做法与理由见 [flip 与合成交换链的设计](../../present/flip-swapchain/design.md)的"`pfnPresent1` 交多个面" |
| `pfnCheckPresentDurationSupport` | `_CheckPresentDurationSupport`：把源号与请求的时长原样经 kmod 的渲染类 Escape `0xC42`（`RKG_PRESENT_DURATION_QUERY`）转给内核，两个最接近的可达时长与原因码原样写回；取不到内核的回答时两个值都写 0（运行时按不支持走常规 Present），一律回 `S_OK`，日志行写原因。判定与原因串在 `UmdPolicy.h` 的 `PresentDurationAnswerFor`，与 D3D9 一侧共用 |

- 填表语句在 `Device.cpp` 的 `CreateDevice`（判一次版本，按档递增填），赋给的是 `DXGI1_2/1_3_DDI_BASE_FUNCTIONS` 的成员类型，无强转。
- 开关关时只收 10.x 接口，判出的表是 1.0 / 1.1，日志行两档的串与 10.x 设备相同。
- 让出与收回的 UMD 侧收下不动内容，只是应用级让出没有真正送达 VidMm（不省显存也不丢内容）；传输层（KMT / 回调）与 BO 缓存级的让出已经就位，见[显存让出与收回 › 现状](../../resources/offer-reclaim/README.md#现状)。
- 软件屏不走资源级让出：`SetAllocationOwner` 与 `OfferResolve` 都先看 `screen_cookie`。当 `screen_cookie` 为空（软件屏）时，不设属主、按"没接资源级让出"应答并记原因日志。软件屏的资源是 `softpipe_resource`，按 panfrost 资源解引用 `bo` 字段会类型混淆，建第一个资源就访问违例。

## D3D-LOAD-D111-FLAG 开关

D3D11.1 接口缺省开：三处都没设时，驱动报 7 项接口（接口档缺省 26 时报 12 项）、应答 11.1 能力、收 11.x 接口建设备。三处任一处关即关：报 6 项、不应答 11.1 能力，11.x 接口建设备返回 `E_FAIL`。三处的取值与读取时机见 [reference.md](reference.md#开关)；判定结果是 `D3D11SwitchSource` 的六个取值，对外只查询 `D3D11SwitchIsOn`。

- 判定次序：回退开关 → 环境变量 → 固定路径 → DLL 同目录。前面的赢，日志写起作用的那一处（`UmdPolicy.h` 的 `EvaluateD3D11Switch`）。
- 回退开关 `RK_UMD_FL100`（只报 10.0 的那个）最优先。它开着时本开关判为关：不追加 11.x 项，也不应答 11.1 能力，即整段回到 10.0 的行为。运行时拒过 10.1 设备的进程内退路按同样处理（`X3Smoke.cpp` 的 `d3d10umd_d3d11_enabled`）。
- 旧的打开写法不再需要：`RK_UMD_D3D11=1`、`C:\rock5t\rk_umd_d3d11.txt`、DLL 同目录的 `rk_umd_d3d11.txt`。它们存在时等同缺省开，不报错；日志的来源写成 `default; … is no longer needed`。
- 开关每次 `GetSupportedVersions` / `GetCaps` 现读，`CreateDevice` 按适配器记一次。放或删关闭文件后，进程重开适配器才生效。
- 开与关都写日志。前 3 次全写，之后按采样口径；判定或来源变了必写，行尾带 `[changed]`（`X3Smoke.cpp` 的 `x3_d3d11_switch`）。

## D3D-LOAD-D111-DDI 接口档开关

接口档缺省 2.6：不设、也没有关闭文件时，`GetSupportedVersions` 在 11.1 之后追加 WDDM 1.3、2.0、2.1、2.2、2.6 五项，共报 12 项；`CreateDevice` 收 2.6 接口，`GetCaps` 回答 143～157。dwm 与全部 D3D10/11 程序都经过这条缺省路径。

- 三处关闭开关按 D3D11.1 接口关闭开关的读法与优先次序：环境变量 `RK_UMD_DDI=111`、固定路径 `C:\rock5t\rk_umd_ddi111.txt`、DLL 同目录的 `rk_umd_ddi111.txt`。前面的赢，任一处命中即回到 111（报 7 项，只到 11.1）。
- 环境变量还认 `13`、`20`、`21`、`22`、`26`，选一档上限；设成其它取值（`0`、空串、` 26`、`260` 等）按不设处理并限频写一行原因，再按关闭文件与缺省 26 判。
- 判定是纯函数：`UmdPolicy.h` 的 `DdiLimitFromEnv` 解析环境变量，`EvaluateDdiLimit` 合入两处关闭文件与缺省值，结果是 `DdiSwitchSource` 与 `DdiLimit`。系统侧取输入与写日志在 `X3Smoke.cpp` 的 `d3d10umd_ddi_limit`。
- 接口档只在 D3D11.1 接口开关开着、回退开关没开时起作用。关闭开关命中时列表回到起点 7 项，日志写明是环境变量还是哪一处文件关的。
- 版本值仍写死，`Adapter.cpp` 用 `static_assert` 对齐 WDK 头；上限只抬高上报的最高项，低档各项照旧全部列出（运行时自己挑最高）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 缺省上报 11.x 接口，带回 10.1 的关闭文件 | 11.x 接口是应用级让出、直接翻转与视频解码的前提；出问题时不重装就能退回 10.1 | 缺省关，按测试开关打开 | 应用级让出、直接翻转与视频解码的接口前提 |
| 11.0 与 11.1 接口都填 11.1 函数表 | 两张表前 152 项同名同序同偏移，运行时按所选接口分配表的大小 | 两份表各写一套填法 | `Device.cpp` 的 `FillDeviceFuncs11_1` |
| 签名不符的入口按新签名写，不把旧函数强转进槽 | 强转后参数个数与类型不符，运行时会读错栈 | 复用 10.x 实现并强转 | `Device.cpp` 的 `FillDeviceFuncs11_1` |
| 能力应答按功能等级上报一节报（缺省 11_1），11.0 新增段里只剩延迟上下文与命令列表的 13 个拒绝桩 | 那 13 个槽另有一道挡：能力应答的 `D3D11DDICAPS_THREADING` 回 0，运行时不建延迟上下文，桩只是保险；外壳与域、计算、UAV、间接绘制与六个类接口绑定已是真实现，几何与流输出的 11.0 变签名项也在既有入口上 | 无条件报 11_0 与 11_1，让运行时自由调用 | `UmdPolicy.h` 的 `PipelineSupportCaps`、`FlLevelCapFor` 与 `Fl11SwitchIsOn`；`Device.cpp` 的 `CommandListExecute` 一组 |
| 接不了的输入拒绝并记日志 | 运行时只把 `E_OUTOFMEMORY` 当资源不足，别的码会当致命错误丢设备 | 折成相近格式继续建（virtio 的做法） | `Resource.cpp` 的 `CreateResource11` |
| `ForcedSampleCount` 收 0、1、4、8、16，软件屏上大于 1 与集合外的值拒；大于 1 或帧缓冲多重采样时绑多重采样变体；1 也交 `force_samples` | 功能规范 3.5.6 节：合法值不含 2，1 按 1 采样图样光栅化、SampleMask 生效；运行时在 11.1 接口下报 `MultisampleRTVWithForcedSampleCountOne=TRUE`，不挡 1 | 收 2 并按 4 光栅化；1 配多重采样目标绑单采样变体（`sample_mask` 被填成 `0xFFFF`，SampleMask 不生效） | `Rasterizer.cpp` 的 `CreateRasterizerState11_1` 与 `BindRasterizerState`；`UmdPolicy.h` 的 `RasterizerUsesMultisampleVariant` |
| 软件屏的多重采样目标在绑定入口拒绝并写采样数 | softpipe 的 `is_format_supported` 在 `sample_count` 大于 1 时返回 false，建资源已经失败 | 无附件绘制也返回错误（顶点着色器写可读写资源的项经过同一条绑定，设备会被拆掉） | `OutputMerger.cpp` 的 `SetRenderTargets`；`UmdPolicy.h` 的 `SoftwareRasterRejectFor` |
| 直接翻转按 rosumd 的条件加本驱动的扫描与形状条件判，`IMMEDIATE` 一律回 `FALSE` | 两份资源同尺寸、同格式、同布局、同行距且能扫描时才可省掉拷贝；本驱动没有立即翻页 | 直接回 `TRUE`；按建资源时推断的主表面身份判 | `UmdPolicy.h` 的 `CheckDirectFlipSupportFor` |
| DXGI 表版本由 WDK 宏判，判法抽成纯函数 | 判错就是按没填的槽调用，桌面无法显示；抽成纯函数可在电脑上单测 | 按接口硬编码表版本 | `UmdPolicy.h` 的 `DxgiTableFor`；`DxgiFns.cpp` |
