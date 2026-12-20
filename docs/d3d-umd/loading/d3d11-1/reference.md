# D3D11.1 接口的参考

本文件写接口版本、能力应答、开关与日志行。设计见 [design.md](design.md)。

## 接口版本与能力应答

- 开关关：报 6 项，值与 [设备创建的接口版本](../device-creation/reference.md#报的接口版本)相同。
- 开关开：接口档关闭时报 7 项，接口档缺省 26 时报 12 项；前 6 项不动，追加下面 1 项，接口档再在 11.1 之后追加 WDDM 1.3～2.6 五项（`UmdPolicy.h` 的 `SupportedDDIVersions`）`[SDK: um/d3d10umddi.h:7786-7789]`。11.0 的两个接口（`0x000b000a`、`0x000b000b`）不报：本驱动只实现 11.1 的设备函数表，11.0 表比它少 5 项、16 个槽的函数类型不同，按 11.1 表填会越界写 `[SDK: um/d3d10umddi.h:2386-2561、:2812-2995]`。

| 次序 | 版本 | 值（`GetSupportedVersions` 返回的原值） |
|---|---|---|
| 6 | D3D11.1 | `0x000b000f00000000` |

- 次序 7～11 是 WDDM 1.3、2.0、2.1、2.2、2.6，值与追加条件见[设备创建的接口版本表](../device-creation/reference.md#报的接口版本)。

- 能力应答只覆盖下面五类；`D3D11DDICAPS_3DPIPELINESUPPORT`（130）不在此表，仍由设备创建按最终最高档回答（缺省 11_1 时 0xF；受两个关闭开关与预核约束，见[功能等级上报](../../../d3d11/feature-level/reporting/README.md)）`[SDK: um/d3d10umddi.h:7209-7216]`。

| 类型 | 值 | 应答 | 理由 |
|---|---|---|---|
| `D3D11DDICAPS_THREADING` | 128 | 全 0 | 不报自由线程与命令列表，运行时自己串行与模拟 `[推断]` |
| `D3D11DDICAPS_SHADER` | 129 | 最终最高档在 11_0 或 11_1 时报计算位 0x2，10_x 时不报 | 双精度不报（Mali 没有 FP64）；计算位是运行时核 11_0 档的判据（不报就不认 11_0 设备），见[功能等级上报](../../../d3d11/feature-level/reporting/README.md)（`D11-FL-REP`） |
| `D3D11_1DDICAPS_D3D11_OPTIONS` | 131 | 逻辑运算与调试二进制都报支持 | 对应入口（混合状态逻辑运算、`AssignDebugBinary`）都已接上 |
| `D3D11_1DDICAPS_ARCHITECTURE_INFO` | 132 | `TileBasedDeferredRenderer` = TRUE | Mali 是分块渲染器 `[推断]` |
| `D3D11_1DDICAPS_SHADER_MIN_PRECISION_SUPPORT` | 134 | 像素与其余阶段都报 16 位最低精度 | Mali 支持 16 位浮点 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c:585-588]` |

## 应用看到的 D3D11 选项由谁填

应用用 `CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS)` 读到 14 个字段（`D3D11_FEATURE_DATA_D3D11_OPTIONS`）`[SDK: um/d3d11.h:7587-7603]`。驱动只能回答其中两个：DDI 的选项结构 `D3D11_1DDI_D3D11_OPTIONS_DATA` 只有 `OutputMergerLogicOp` 与 `AssignDebugBinarySupport` `[SDK: um/d3d10umddi.h:7332-7337]`。开发板实测：dwm 查询 131 类时给的缓冲正好 8 字节。

14 个字段的来源如下。除逻辑运算外，其余字段都由运行时自己填，驱动改不了。

| 字段（探针 `d3d11probe -d3d111` 的简写） | 开关关（10.1 接口） | 开关开（11.1 接口） | 谁定 |
|---|---|---|---|
| `OutputMergerLogicOp`（`om_logic_op`） | 0 | 1 | 驱动的 131 类应答 |
| `DiscardAPIsSeenByDriver`、`FlagsForUpdateAndCopySeenByDriver`、`ClearView`、`CopyWithOverlap`、`ConstantBufferPartialUpdate`、`ConstantBufferOffsetting`、`MapNoOverwriteOnDynamicConstantBuffer`、`MapNoOverwriteOnDynamicBufferSRV`、`MultisampleRTVWithForcedSampleCountOne`（`ms_rtv_fsc1`）、`ExtendedResourceSharing` | 全 0 | 全 1 | 运行时按 DDI 接口版本填 |
| `UAVOnlyRenderingForcedSampleCount`（`uav_fsc`）、`SAD4ShaderInstructions`、`ExtendedDoublesShaderInstructions` | 0 | 0 | 运行时按功能等级与着色器能力填（同一运行时上 FL 11_1 的 WARP 报 1） |

- 依据：同一驱动包、同一设备，开关关与开两次探针的能力行只差接口版本（开发板实测）；同一运行时上 FL 11_1 的 WARP 在 `uav_fsc` 等三项上另有取值，见下一行。电脑上用软件档复现，读了 `om_logic_op`、`uav_fsc`、`ms_rtv_fsc1` 三项，结果相同。
- `MultisampleRTVWithForcedSampleCountOne` 的应答：运行时按 11.1 接口填 1，本驱动不作改动。它的含义是"多重采样渲染目标上可以用 `ForcedSampleCount=1`"。因此 11.1 接口下运行时把 `ForcedSampleCount=1` 交给驱动，驱动必须收下（见 [design.md](design.md#11.1%20状态与着色器创建的接法)）。
- 头文件注明，`MapNoOverwriteOnDynamicBufferSRV` 与 `MultisampleRTVWithForcedSampleCountOne` 总是同真同假 `[SDK: um/d3d11.h:7574-7586]`。

## 建设备与函数表

- 收哪些接口：`0x000b000f`（D3D11.1）与 WDDM 1.3 起的接口。条件是开关打开且回退开关关着。不满足时返回 `E_FAIL`，REJECT 日志列出可收的项（`Device.cpp` 的 `CreateDevice`）。11.1 之前的 11.x 接口写一行 `CreateDevice: REJECT device=… Interface=0x… Version=0x…: only the 11.1 table is implemented, …` 后返回 `E_FAIL`。
- 填 11.1 表：整表按 11.1 表的大小清零；填了 155 项，`pfnResetPrimitiveID` 与 `pfnSetVertexPipelineOutput` 留 NULL `[SDK: um/d3d10umddi.h:2386-2561、:2812-2995]`。
- 填法与各签名变化的接法、拒绝口径见 [design.md](design.md#D3D-LOAD-D111-SIG%2011.1%20签名变化与状态着色器创建)。
- 11.x 设备按 10_1 档回答格式问答与 MSAA（`Device::fl101` 同置真，`Device::d3d11` 记接口家族），11.1 的格式能力位是唯一例外；运行时认下设备的判据、一个对象都没建就被销毁的进程内退路都与 10.1 设备同一条代码。

## 开关

| 名称 | 关闭的取值 | 缺省 | 什么时候读 |
|---|---|---|---|
| 环境变量 `RK_UMD_D3D11` | 字符串 `0`（恰好 `0` 才算；`1` 与其它值都按缺省开） | 不设 | 每次 `GetSupportedVersions` 与 `GetCaps`；本适配器第一个 `CreateDevice`（记在适配器上） |
| 文件 `C:\rock5t\rk_umd_d3d11_off.txt` | 存在且不是目录 | 不存在 | 同上 |
| DLL 同目录的 `rk_umd_d3d11_off.txt` | 存在且不是目录 | 不存在 | 同上 |

- 判定次序：回退开关 → 环境变量 → 固定路径 → DLL 同目录。前面的赢，日志写起作用的那一处（`UmdPolicy.h` 的 `EvaluateD3D11Switch`）。
- 回退开关 `RK_UMD_FL100` 最优先。它开着时本开关判为关：不追加 11.x 项，也不应答 11.1 能力，即整段回到 10.0 的行为。运行时拒过 10.1 设备的进程内退路按同样处理。
- 旧的打开写法不再需要：`RK_UMD_D3D11=1`、`C:\rock5t\rk_umd_d3d11.txt`、DLL 同目录的 `rk_umd_d3d11.txt`。它们存在时等同缺省开，不报错；日志的来源写成 `default; … is no longer needed`。
- 开关每次 `GetSupportedVersions` / `GetCaps` 现读，`CreateDevice` 按适配器记一次。放或删关闭文件后，进程重开适配器才生效。

### 接口档（缺省 2.6）

接口档决定在 11.1 之后追加 WDDM 1.3～2.6 中的哪几项，缺省 26（报 12 项，dwm 与全部 D3D10/11 程序都走 2.6 接口）。

| 名称 | 关闭的取值 | 缺省 | 什么时候读 |
|---|---|---|---|
| 环境变量 `RK_UMD_DDI` | 字符串 `111`（也认 `13`、`20`、`21`、`22`、`26`，选一档上限） | 不设（26） | 每次 `GetSupportedVersions`、`GetCaps` 与 `CreateDevice` |
| 文件 `C:\rock5t\rk_umd_ddi111.txt` | 存在且不是目录 | 不存在 | 同上 |
| DLL 同目录的 `rk_umd_ddi111.txt` | 存在且不是目录 | 不存在 | 同上 |

- 判定次序同 D3D11.1 接口的关闭开关：环境变量 → 固定路径 → DLL 同目录。前面的赢，日志写起作用的那一处（`UmdPolicy.h` 的 `EvaluateDdiLimit`）。
- 环境变量设成六个字面量之一时以它为准（`111` 即关闭）；设成其它取值（`0`、空串、` 26`、`260` 等）按不设处理，限频写一行原因，再按两处关闭文件与缺省 26 判。
- 接口档只在 D3D11.1 接口开关开着、回退开关没开时起作用；关闭开关命中时回到 111 的 7 项，与起点相同。
- 日志：`GetSupportedVersions: ddi switch: on -> interface ceiling 26 (default; set RK_UMD_DDI=111, create C:\rock5t\rk_umd_ddi111.txt or rk_umd_ddi111.txt next to the dll to report 11.1 only)`；环境变量选档时括号里是 `env RK_UMD_DDI=<档>; the ceiling applies only while the D3D11.1 interface switch is on`；关闭文件命中时是 `file <路径>`。前 3 次全写，之后按采样口径，档位变化时必写并带 `[changed]`。

### 回退到 10.1 接口

开发板上 dwm 的环境变量改不了，用固定路径的关闭文件。

1. 在开发板上建关闭文件：

   ```
   New-Item -ItemType File -Path C:\rock5t\rk_umd_d3d11_off.txt
   ```

2. 结束 dwm，系统会起新的 dwm（约 3 秒回桌面）：

   ```
   Stop-Process -Name dwm -Force
   ```

   结果：新 dwm 的用户态驱动日志 `C:\rock5t\tmp\d3d10umd-<dwm 进程号>.log` 有 `d3d11 switch: off -> … (file C:\rock5t\rk_umd_d3d11_off.txt)` 与 `CreateDevice: Interface=0x000a000a`。

3. 恢复缺省时删掉关闭文件，再结束一次 dwm：

   ```
   Remove-Item C:\rock5t\rk_umd_d3d11_off.txt
   ```

> 注意：只重启 GPU 设备不够。dwm 有时不重启进程，沿用已记下开关答案的适配器，仍是原来的接口。

## 日志行

| 行 | 含义 |
|---|---|
| `<入口名>: d3d11 switch: on -> also report the D3D11.1 DDI, FL per the level line (default)` | 开关开，三处都没设（缺省）。功能等级不在这行，按等级行给出的档。入口名是 `GetCaps`、`GetSupportedVersions` 或 `CreateDevice`（`CreateDevice` 那次是记在适配器上的答案） |
| `… d3d11 switch: on -> … (default; env RK_UMD_D3D11=1 is no longer needed)`、`(default; file C:\rock5t\rk_umd_d3d11.txt is no longer needed)` | 开关开，旧的打开写法还在场（环境变量或旧打开文件；DLL 同目录的旧文件写全路径）。等同缺省，提示可以删掉 |
| `… d3d11 switch: off -> no D3D11.1 DDI, D3D10.x only (env RK_UMD_D3D11=0)`、`(file C:\rock5t\rk_umd_d3d11_off.txt)`、`(file <DLL 目录>\rk_umd_d3d11_off.txt)` | 开关关，括号里是关掉它的那一处 |
| `… d3d11 switch: off -> no D3D11.1 DDI, D3D10.x only (D3D10.0 fallback wins: …)` | 回退开关开着，本开关判为关。冒号后是回退开关的来源（`env RK_UMD_FL100=1`、文件路径，或 `runtime rejected an FL 10_1 device earlier in this process`） |
| 上面任一行带行尾 ` [changed]` | 本进程里判定或来源变了（例如放下关闭文件后重开适配器） |
| `GetSupportedVersions: reporting N versions` 与 `[i] 0x…` | 开关开、接口档关闭时报 7 项；接口档缺省 26 时报 12 项；关时仍是 6 项，行样不变 |
| `GetCaps: D3D11.1 caps type=… words=… w0=0x… w1=0x…` | 开关开时对 11.1 能力类型的应答原文 |
| `CreateDevice: D3D11.1 DDI device (FL 11_1)`（11.0 时是 `D3D11.0`） | 收下的是 11.x 接口，等级取自 `Flags`，写运行时实际选中的档（缺省 11_1，受关闭开关与预核约束；10_x 设备写 `10_1` 或 `10_0`）。运行时拒绝时也会输出，不能当判据 |
| `CreateDevice: using the D3D11.1 DDI device funcs table (11.0-new entries are reject stubs, 2 tail entries stay NULL as in 10.x)` | 选 11.1 表的说明行：11.0 新增段接的是拒绝桩，只剩 `pfnResetPrimitiveID` / `pfnSetVertexPipelineOutput` 两项 10.x 路径同样不填 |
| `CreateDevice: REJECT Interface=0x… (SUPPORTED: … + D3D11_1)` | 11.x 项在开关关着或回退开关开着时被拒。开关关时这一行与不报 11.x 的版本逐字相同 |
| `d3d11: runtime accepted the D3D11.1 DDI device (FL 11_1) …` | 运行时认下了 11.x 设备（第一个对象建过；每进程一行），括号里是设备实际选中的等级。开发板上判"运行时接受"看这一行 |
| `fl101 fallback: D3D11.1 DDI device (FL 11_1) destroyed before …` | 11.x 设备一个对象都没建就被销毁，本进程退回只报 10.0（10.1 设备的退路同一条，设备名不同，括号里是设备实际选中的等级） |
| `CreateResource11 #n: REJECT MiscFlags=0x… (unsupported bits 0x…) ByteStride=… dim=… bind=0x… hResource=…` | 11.x 接口建资源被拒（杂项标志接不了）。前 8 次全写，之后每 256 次一行 |
| `CreateResource11 #n: REJECT ByteStride=… dim=… MiscFlags=0x… bind=0x… hResource=…: <原因>` | 结构步长接不了：非 buffer 维度，或不是 4 的倍数（原因文本在行尾）。两种原因分别计数，前 8 次全写、之后每 256 次一行 |
| `CreateShaderResourceView11 #n: REJECT BufferEx fmt=… Flags=0x… first=… num=… ByteStride=… bufferSize=… hResource=… hView=…: <原因>` | 11.x 接口的原始 / 结构化缓冲 SRV 折算不了（缺步长、步长不是 4 的倍数、字下标越过缓冲）。前 3 次全写，之后限频 |
| `CreateDepthStencilView11 #n: Flags=0x… has bits outside D3D11_DDI_CREATE_DSV_FLAG_MASK (0x3), ignored (hView=…)` | 11.x 接口建深度模板视图时 `Flags` 带了只读两位以外的位，那些位被忽略，视图照建。前 3 次全写，之后限频 |
| `SetRenderTargets11 #n: REJECT a RTVs + b UAVs = t OM resources (device=11_0, limit 8, start slot s) - no UAVs bound` | 渲染目标个数加可读写资源个数超过 11_0 的 8 个 OM 槽（防御，运行时在 API 层就拦住），这批 UAV 一个都不绑，RTV / DSV 仍然绑。前 3 次全写，之后限频 |
| `SetRenderTargets11 #n: REJECT start=… num=… device=11_0 uav slots=8 - nothing bound` | 起始槽就越界（`UAVStartSlot >= 8`），一个槽都不绑。前 3 次全写，之后限频 |
| `SetRenderTargets11 #n: CLAMP start=… num=… device=11_0 uav slots=8 - binding k views` | 个数越过 11_0 的 8 个槽，钳到还剩的槽再绑。前 3 次全写，之后限频 |
| `VsSetConstantBuffers11_1 #n: window beyond buffer - first=… constants (x16 B), num=… constants, buffer=… B, slot=… - empty window bound` | 11.x 接口的常量缓冲窗口偏移越过缓冲末尾（运行时按 API 约定不该送的输入）：绑空窗口并在行里写 first / num / 缓冲大小 / 槽号。行首入口名区分 VS / PS / GS / CS。前 3 次全写，之后限频 |
| `CreateRasterizerState11_1 #n: REJECT ForcedSampleCount=… (accepted values are 0, 1, 4, 8, 16)` | 11.x 接口建光栅状态被拒：取值不在功能规范 3.5.6.1 节的 0、1、4、8、16 之内（含 2）。前 3 次全写，之后限频 |
| `CreateRasterizerState11_1 #n: REJECT ForcedSampleCount=… (software screen: no panfrost force_samples entry, target-independent rasterization needs the Mali driver)` | 11.x 接口建光栅状态被拒：软件屏上大于 1（软件屏没有 panfrost 的私有入口，做不出与目标无关的光栅化）。与上一行各用一个限频槽，前 3 次全写，之后限频 |
| `panfrost: framebuffer descriptor ForcedSampleCount batch=%u descriptor=%u fb_samples=%u attachments=%u (logged once per value)` | 发射帧缓冲描述符时写一行。`batch` 是批次记的强制采样数，`descriptor` 是写进描述符的 `force_samples`，`fb_samples` 是帧缓冲采样数，`attachments` 是颜色附件个数加上深度模板。每进程每种（`batch`，`descriptor`）一对一行，含 0。字段含义见[与目标无关的光栅化](../../../d3d11/fl11-1/tir/reference.md) |
| `SetRenderTargets #n: REJECT framebuffer samples=%u on a software screen (softpipe rejects sample_count>1; ForcedSampleCount=1 cannot rasterize at the pixel center)` | 软件屏上绑了采样数大于 1 的帧缓冲。前 3 次全写，之后限频 |
| `panfrost: line smoothing ignored for this batch, ForcedSampleCount=… takes precedence (logged once per process)` | 同一批里线平滑与强制采样数都要改光栅化采样数，以强制采样数为准。每进程一行 |
| `panfrost: rasterizer state <光栅 CSO 地址> force_samples=… ignored, accepted values are 0, 1, 4, 8 and 16 (#n)` | 私有入口 `panfrost_rasterizer_set_force_samples` 收到集合外的取值：按 0 记。前端已按同一集合收与拒（`UmdPolicy.h` 的 `ForcedSampleCountVerdictFor`：2 在前端就拒，v10 没有 2x 采样图样），这一行只在防御分支出现。前 8 次全写，之后不再写 |
| `shader create failed #n: hShader=… stage=geometry-so hash=… dwords=… reason=<原因> -> SetError(E_OUTOFMEMORY)` | 11.x 接口建 GS 带流输出被拒，原因写字段与取值：`stream output NumEntries=…`（超过 API 上限 512）、`stream output entry … Stream=… (streams are 0..3)`、`stream output entry … OutputSlot=… (slots 0..3)`、`… buffer slot … is fed by streams … and …`（两条流写同一个缓冲槽）、`RasterizedStream=… (0..3 or NO_RASTERIZED_STREAM)`、`stream output NumStrides=… (driver max 4)`、`stream output buffer slot … is written but has no stride`、`stream output stride for buffer … = … B (multiple of 4, 1..2048 B)`、`stream output entry … Stream=… (no geometry shader: …)`（无 GS 流输出声明了非 0 流）、`… entries that are not holes …`（非空洞条目超过 128）。同时写一行 `shader translation failure`。前 8 次全写，之后每 64 次一行 |
| `Discard11_1 #n: no-op hint (contents kept, allowed by DDI) HandleType=… hResourceOrView=… NumRects=…` | 11.1 的丢弃入口收下不做（提示类入口，内容留着也合规），行里带句柄类型与矩形数。前 3 次全写，之后限频 |
| `AssignDebugBinary11_1 #n: accepted size=… (shader debug not implemented, binary unused)` | 调试二进制收下丢弃（能力应答报告了支持，本驱动不消费它），行里带二进制大小。前 3 次全写，之后限频 |
| `CheckDirectFlipSupport11_1 #n: pSupported=TRUE (compatible) r1=[…] r2=[…] Flags=0x…` | 直接翻转询问回 `TRUE`：两份资源同尺寸同格式同行距，第一份是可显示资源、第二份是主表面，查询不带 `IMMEDIATE`。行里两份资源各一组取值：宽高、格式、行距、mip、array、采样数、`MiscFlags`、`BindFlags`、有没有 KMT 分配。前 3 次全写，之后限频 |
| `CheckDirectFlipSupport11_1 #n: pSupported=FALSE (…) r1=[…] r2=[…] Flags=0x…` | 直接翻转询问回 `FALSE`。括号里是第一项不满足的条件（英文原因串，例如 `format is not the same B8G8R8A8 family`、`the DWM resource is not a primary surface`、`immediate flip requested (this driver has no immediate flip)`），两份资源的取值同上一行；`Flags` 是 `CheckDirectFlipFlags` 原值。前 3 次全写，之后限频 |
| `CreateSharedResource #n: displayable surface, flags 0x20 …` | 建共享资源时给分配打了 `RKG_ALLOC_PRIV_F_DISPLAYABLE`（资源带 `MISC_SHARED | MISC_DISPLAYABLE_SURFACE`、不是主表面）。行里是分配标志、宽高、行距与分配句柄。前 8 次全写，之后每 256 次一行 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the view type is not a render-target view, a depth-stencil view or an unordered-access view` | 视图类型不是渲染目标、深度模板或无序访问视图（含表外值）。`viewType` 是原值。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: video views are not cleared` | 视频视图（类型 16、17、18）。`viewType` 是原值。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the view handle is NULL` | 视图句柄为空。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the color is NULL` | 颜色指针为空。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the device has no pipe context` | 设备没有 pipe 上下文。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the device has no depth clear` | 屏没有 `clear_depth_stencil`。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the device has no color clear` | 屏没有 `clear_render_target`。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the view handle is not a live depth-stencil view` | 深度模板句柄上没有表面。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… Color=…: the view handle is not a live render-target view` | 渲染目标句柄上没有表面。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… format=<名>(<值>): the depth-stencil format has a stencil channel (only depth-only formats are cleared)` | 深度模板带模板通道。行里是格式名与格式值。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT viewType=… hView=… format=<名>(<值>): the depth-stencil format has no depth channel` | 深度模板没有深度通道。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT hView=… res=… target=<值>: 3D textures are not cleared` | 无序访问视图的资源是 3D 纹理。`target` 是 `pipe_texture_target` 原值。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT hView=… stride=<值> pattern=<值>: the view element stride does not match the clear pattern` | 缓冲视图的元素步长与清除模式的字节数不同。前 3 次全写，之后限频 |
| `ClearView11_1 #n: REJECT hView=… …: <原因>` | 无序访问视图的格式、范围或映射接不了。行内字段与[清除](../../../d3d11/uav/clear/README.md)的拒绝行相同，入口名是 `ClearView11_1`。每种原因单独限频 |
| `<入口名> #n: REJECT …`（`CreateDeferredContext`、`CreateCommandList`、`RecycleCreateCommandList`、`RecycleCreateDeferredContext`） | 11.0 新增段的创建类入口被调到：拒绝（前两个经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，Recycle 两个直接返回 `HRESULT`），行里带关键参数。运行时在 10_1 等级不该调它们，看到这行说明口径有出入。前 3 次全写，之后限频 |
| `<入口名> #n: no-op …`（命令列表的 void 入口） | 11.0 新增段的 void 入口被调到：返回不了错误，记日志后不做事，行里带句柄或取值（例如 `RecycleCommandList #1: no-op hCommandList=… (command lists not reported)`）。前 3 次全写，之后限频 |
| `<入口名> #n: stub size N B, creation will be rejected (…)`（N = `sizeof(void*)`，ARM64 / x64 上 8、x86 上 4）（`CalcDeferredContextHandleSize`、`CalcPrivateDeferredContextSize`、`CalcPrivateCommandListSize`） | CalcPrivate 类入口返回桩值 `sizeof(void*)`：创建在对应 Create 里拒绝，私有区不会被用。前 3 次全写，之后限频 |
| `CreateDevice: DXGI base table <版本>`（1.0 / `1.1 (pfnResolveSharedResource filled)` / `1.2 (Blt1/offer/reclaim filled, offer/reclaim not wired yet, MPO unsupported)` / `1.3 (1.2 entries + Present1/CheckPresentDurationSupport, MPO unsupported)`） | DXGI 基础函数表填到哪一版。1.0 / 1.1 两档的串与 10.x 设备相同，开关关时日志不变 |
| `Blt1 #n: <路径> hr=… hDst=… DstSub=… dst=[…] dst[…] hSrc=… SrcSub=… src=[…] src[…] Flags=0x… Rotate=…` | 1.2 表的 `Blt1`：路径与两边的子资源、矩形；失败时为 `Blt1 FAILED #n:` 并写原因。前 3 次全写，之后限频 |
| `OfferResources #n: accepted, not offered to VidMm yet (resource-level offer not wired) hDevice=… Resources=… Priority=…` | 1.2 表的让出入口收下不动内容（资源级让出未接），行里写明没让出。前 3 次全写，之后限频 |
| `ReclaimResources #n: accepted, nothing was offered so nothing was discarded pDiscarded=… Resources=…` | 1.2 表的收回入口：`pDiscarded` 逐个写 `FALSE`（内容完好），回 `S_OK`。前 3 次全写，之后限频 |
| `GetMultiplaneOverlayCaps #n: unsupported (0 planes) …`、`GetMultiplaneOverlayGroupCaps #n: unsupported (0 planes) …`、`CheckMultiplaneOverlaySupport #n: unsupported (Supported=FALSE) …`、`PresentMultiplaneOverlay #n: unsupported -> DXGI_DDI_ERR_UNSUPPORTED …` | 多平面叠加四槽被调到：不支持（0 个平面 / `FALSE` / 返回错误）。前 3 次全写，之后限频 |
| `Present1 #n: surface <面号>/<面数> hSurface=… srcSub=… path=<路线> hr=0x…` | 1.3 表起的 `Present1` 只交第 0 个面，交完写这一行：面号恒为 0，`path` 是这个面选的呈现路线（取值同 `Present #n` 行的 `path=`），`hr` 是这个面的结果。`#n` 是 `Present1` 的调用序号。前 3 次调用、面数与上一次调用不同（按采样口径限次）、第 0 个面失败（按采样口径限次）时写，其余按采样口径 |
| `Present1 #n: surface <面号>/<面数> not presented: hSurface=… srcSub=… pDXGIContext=… reason=only surface 0 goes to pfnPresentCb, the runtime rejects a second PresentCb with the same pDXGIContext (E_INVALIDARG) (not presented #k)` | 面数大于 1 时，第 1 个面起每面一行：这个面不交给交帧回调。`#k` 是进程内不交的面的累计个数。写的时机同上一行；进程内第一个不交的面不在这些时机时也写一次 |
| `Present1 #n: SurfacesToPresent=… presented=… hDst=… dstSub=… DirtyRects=… Flags=0x… FlipInterval=… hr=0x…` | 同一次调用的汇总行，写在各面的行之后：`presented` 是实际交出的面数，为 0 或 1（第 0 个面成功为 1，失败为 0），`hr` 是 `Present1` 的返回值，即第 0 个面的结果。写的时机同第 0 个面的行 |
| `Present1 rejected: reason=<原因> phSurfacesToPresent=… SurfacesToPresent=… surface=… pDirtyRects=… DirtyRects=… hDst=… Flags=0x… -> E_INVALIDARG, no surface presented` | `Present1` 的入参无效，一个面都不交。`reason` 是 `no-surface-array`（面数组为空）、`zero-surfaces`（面数为 0）、`null-surface`（某面句柄为空，`surface=` 是第一个空句柄的下标）、`dirty-rects-without-array`（脏矩形个数非零而数组为空）。每种原因只写第一次，之后只计数。入参指针为空时写 `Present1 rejected: reason=no-argument …` |
| `CheckPresentDurationSupport #n: source=… desired=… -> smaller=… larger=… reason=… nt=0x… status=0x… hDevice=…` | 1.3 表的自定义呈现持续时间：经 kmod 的 Escape `0xC42` 取内核的回答，两个最接近的可达时长与原因码原样写出。`reason` 是内核的原因码名（`ok`、`target not capable` 等），取不到回答时是 `no wddm kmod device`、`escape send failed` 或 `escape refused`；`nt` 是通道的返回码，`status` 是信封里的状态。两个回答都为 0 表示不支持，运行时改走常规 Present。前 3 次全写，之后限频 |
