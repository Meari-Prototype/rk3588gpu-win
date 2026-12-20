# D3D 运行时

本文件记录 D3D 运行时与 Windows 对 D3D 用户态驱动的要求。每条写条件、系统的行为、对驱动的要求和依据。

- 文档号：`EXT-D3RT`。

本目录还有三个主题文件：

- [绘制与流输出的 DDI 约定](draw-ddi.md)
- [呈现与交换链的 DDI 规则](present-ddi.md)
- [系统建 DXGI 解码交换链的条件](decode-swapchain.md)

## 用户态驱动的分配日志

D3D 用户态驱动要用 ETW 报告"哪个 D3D 资源用着哪个内核分配"。分析工具据此把显存占用按 API 资源分开。

### 要求与 provider

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 分配日志是必需功能 | WDDM 1.2 起；完整图形驱动与只渲染驱动 | 硬件认证项 `Device.Graphics¦UMDLogging`，测试作业 `WGFVidMMWDDM1_2 - UMDLogging` 自带 `UMDEtw.man` | 实现下面的三个事件与 rundown | `[网页: learn User-mode Driver Logging；HLK d33f52c7-98d1-4d68-92fb-00e7b69e14df]` |
| provider 是固定的 | 任何情况 | 名字 `Microsoft-Windows-D3DUmdLogging`，GUID `a688ee40-d8d9-4736-b6f9-6b74935ba3b1`，基于 manifest | 用这个 GUID 注册，不能换成自己的 provider | `[SDK: um/umdetw.h:9-13；um/umdprovider.h:74-77]` |
| 先注册再输出 | 驱动要输出事件 | `UMDEtwRegister` 用 `EventRegister` 注册，并记下 rundown 回调 | 输出第一个事件之前注册；必须提供 rundown 回调 | `[SDK: um/umdprovider.h:125-134][网页: learn UMDEtwRegister]` |
| 随时能报告全部映射 | 会话发 `EVENT_CONTROL_CODE_CAPTURE_STATE` | 头文件在回调里临时打开日志，调驱动的 rundown 回调 | rundown 回调对每个现存映射报告一次事件 2 | `[SDK: um/umdprovider.h:109-121][网页: learn User-mode Driver Logging]` |
| 系统没装这个 provider 的 manifest | 解码事件 | `wevtutil gp Microsoft-Windows-D3DUmdLogging` 失败，发布者注册表键不存在；事件仍能按 GUID 采到 | 判读时按下面的负载格式自己解码 | 编译电脑（Windows 10.0.26100）实测：`wevtutil gp` 失败，`HKLM\…\WINEVT\Publishers` 下没有该发布者 |

- 头文件在本地 NuGet 包里：`if_re/packages/Microsoft.Windows.WDK.x64.10.0.26100.6584/c/Include/10.0.26100.0/um/`。
  - `umdprovider.h`：6640 字节，205 行，SHA256 `1a85bbad481ee6de47b5aebaca2428f9a4c8d938c10765133bac4310164f70f3`。
  - `umdetw.h`：2108 字节，52 行，SHA256 `2dee39e8dedd7f38857a79910ff71f70dd13324e7a8adf586e4347f629fd04f4`。消息编译器生成，只有 GUID、关键字与事件描述符。
  - ARM64 包里是同一份文件。
- 系统安装的 WDK 里没有这两个文件；不用下载。

### 事件

| 事件号 | 名字 | Opcode | 何时输出 |
|---|---|---|---|
| 1 | `MapAllocation` | 1（Start） | 资源或内部用途开始占用一个内核分配或它的一段 |
| 2 | `RundownAllocation` | 3（DC_Start） | rundown 时逐个报告现存的映射 |
| 3 | `UnmapAllocation` | 2（Stop） | 映射结束；分配销毁与否都要输出 |

- 三个事件共用：版本 0、通道 `0x10`、级别 0、任务 1（`MapAllocation`）、关键字 `0x8000000000000001`（通道位加 `MAPPING_KEYWORD` = `0x1`） `[SDK: um/umdetw.h:22-43]`。
- 解除映射时传与建立映射时相同的参数 `[网页: learn UMDEtwLogUnmapAllocation]`。

负载是 40 字节，按下表顺序紧排 `[SDK: um/umdprovider.h:151-159]`：

| 偏移 | 字段 | 类型 | 含义 |
|---|---|---|---|
| 0 | `hD3DAllocation` | u64 | D3D10 驱动填 `CreateResource` 的 `hResource`；内部分配填 0 |
| 8 | `hDxgAllocation` | u64 | 内核分配的句柄 |
| 16 | `Offset` | u64 | 资源在内核分配里的起点，字节 |
| 24 | `Size` | u64 | 资源在内核分配里占的字节数 |
| 32 | `Usage` | u32 | 位 0 `Packed`：打包进更大的分配；位 1 `Renamed`：是某个 D3D 资源重命名出来的实例；位 2～15 保留；位 16～31 驱动自用 |
| 36 | `Semantic` | u32 | 0 = D3D 资源；1 = DMA 缓冲；2 = 上传暂存；3 = 只下载的暂存；4 = 上下文保存区；5～0xFFFF 驱动自定 |

`[SDK: um/umdprovider.h:27-55][网页: learn UMDEtwLogMapAllocation、UMDETW_ALLOCATION_USAGE、UMDETW_ALLOCATION_SEMANTIC]`

### 何时输出

| 情形 | 输出什么 | 依据 |
|---|---|---|
| 建资源，资源占用一个分配 | 事件 1，`hD3DAllocation` = 资源句柄，`Semantic` = 0 | `[网页: learn UMDEtwLogMapAllocation]` |
| 资源打包进一个更大的分配 | 事件 1，置 `Packed`，`Offset`、`Size` 写资源在其中的范围 | 同上 |
| 驱动自己建的分配（暂存面、命令缓冲等） | 事件 1，`hD3DAllocation` = 0，`Semantic` 写用途 | 同上 |
| D3D12 的堆与资源 | 堆、打开的堆、提交资源与打开出的资源按各自的驱动句柄报事件 1；资源打包进堆时置 `Packed`，写资源在堆那块分配里的偏移与范围；驱动自己建的内嵌堆的属主保持 0 | `[推断]` |
| 销毁资源，或分配改作他用 | 事件 3，参数同建立时 | `[网页: learn UMDEtwLogUnmapAllocation]` |
| 资源重命名到新分配（如带丢弃的映射） | 旧映射输出事件 3；新映射输出事件 1 并置 `Renamed` | `[网页: learn UMDETW_ALLOCATION_USAGE][推断: 文档只要求"分配每次变化都输出"]` |
| 会话要求 rundown | 每个现存映射输出一次事件 2 | `[网页: learn UMDEtwRegister]` |
| CPU 映射（Lock）本身 | 不输出。映射关系没变 | `[推断]` |

### 谁消费

| 消费方 | 怎样用 | 依据 |
|---|---|---|
| WPR 的内置 `GPU` 档 | 开这个 provider（关键字 `0xffff`、级别 5），并在采集开始时发 CaptureState，触发 rundown；`GPU.Light` 档不开它 | 编译电脑实测：`wpr -profiledetails GPU`、`wpr -profiledetails GPU.Light`（wpr 10.0.26100） |
| WPA | 读 WPR 采的跟踪，按资源分显存。具体怎样把 `hDxgAllocation` 与内核事件对上，未查到 | `[网页: learn User-mode Driver Logging]` |
| GPUView | 未查到。编译电脑没装 | — |
| HLK 测试 | 用自带的 `UMDEtw.man` 校验事件 | `[网页: HLK d33f52c7-98d1-4d68-92fb-00e7b69e14df]` |
| dxgkrnl 与 D3D 运行时 | 不读这些事件。这是用户态 provider，只进 ETW 会话 | `[推断]` |

- "编译电脑实测"指在编译电脑（Windows 10.0.26100，x64）上运行命令或程序得到的结果。开发板上的 WPR 档未核实。

### 头文件的限制

| 问题 | 后果 | 依据 |
|---|---|---|
| 全部是 `FORCEINLINE` 函数加 `__declspec(selectany)` 全局变量，名字是 `RegHandle`、`Enabled`、`InRundown`、`Rundown`、`EnableCallback` | 全局名进整个 DLL 的链接命名空间，可能与别处同名 | `[SDK: um/umdprovider.h:79-91]` |
| `CAPTURE_STATE` 分支在 `case` 标签后直接声明变量 | 只能在 C++ 里编；C17 编不过 | `[SDK: um/umdprovider.h:109-111]` |
| `Rundown()` 不判空 | 注册时传 NULL，收到 CaptureState 时崩溃 | `[SDK: um/umdprovider.h:115]` |
| `InRundown` 是普通全局变量 | rundown 期间别的线程输出的事件 1 会被记成事件 2 | `[SDK: um/umdprovider.h:86、164]` |
| 开关回调不看级别与关键字 | 任何会话开它都会让驱动去调 `EventWrite`；`EventWrite` 自己会再过滤 | `[SDK: um/umdprovider.h:101-108]` |

- 事件格式本身是公开的：GUID 与描述符在 `umdetw.h`，负载在 learn 的函数页里。不含 `umdprovider.h`，自己用 `EventRegister`、`EventWrite` 按同一描述符写，消费方无法区分 `[推断]`。
- 不能改用 TraceLogging：TraceLogging 的事件自带元数据、按事件名区分，消费方按 manifest 的事件号与固定负载解码 `[推断]`。

## 显存让出与收回

程序可以把暂时不用的资源让出（offer）：系统在内存紧张时可以丢弃它们的内容。程序再用之前要先收回（reclaim），并得知内容是否已被丢弃。VidMm 怎样处理让出的分配，见 [dxgkrnl 的"让出与收回"](../dxgkrnl/paging-segments.md#让出与收回)。

- 头文件分在两个 NuGet 包里：`dxgiddi.h`、`dxgi1_2.h`、`dxgi1_5.h`、`d3dukmdt.h`、`d3dkmthk.h` 在 `if_re/packages/Microsoft.Windows.SDK.CPP.10.0.26100.1/c/Include/10.0.26100.0/`；`d3d10umddi.h`、`d3dumddi.h` 在 `if_re/packages/Microsoft.Windows.WDK.x64.10.0.26100.6584/c/Include/10.0.26100.0/`。下文的 `[SDK: …]` 写的是这两个目录下的相对路径。

### 从应用到内核的链路

| 层 | 让出 | 收回 | 依据 |
|---|---|---|---|
| 应用接口 | `IDXGIDevice2::OfferResources`；`IDXGIDevice4::OfferResources1` 多一个 `DXGI_OFFER_RESOURCE_FLAG_ALLOW_DECOMMIT` | `IDXGIDevice2::ReclaimResources` 返回 `pDiscarded`；`IDXGIDevice4::ReclaimResources1` 返回 `OK`、`DISCARDED`、`NOT_COMMITTED` 三态 | `[SDK: shared/dxgi1_2.h:969-974、:996-1010；shared/dxgi1_5.h:954-965、:987-1003]` |
| 运行时调 D3D10/11 用户态驱动 | DXGI DDI `pfnOfferResources`；1.5 表起这个槽位换成 `pfnOfferResources1` | `pfnReclaimResources`；1.5 表起末尾另加 `pfnReclaimResources1` | `[SDK: um/dxgiddi.h:285-297、:596-616、:685-703、:767-791]` |
| 运行时调 D3D9 用户态驱动 | D3D9 DDI `pfnOfferResources`。D3D11 运行在 D3D9 级硬件上时也经过这里 | `pfnReclaimResources` | `[SDK: um/d3dumddi.h:3183-3186、:3370-3371][网页: learn Video Memory Offer and Reclaim]` |
| 用户态驱动回调运行时 | `pfnOfferAllocationsCb`；`pfnOfferAllocations2Cb`（WDDM 2.1 起，带 `Flags`） | `pfnReclaimAllocationsCb`；`pfnReclaimAllocations2Cb`（WDDM 2.0 起，带分页队列，返回分页 fence）；`pfnReclaimAllocations3Cb`（WDDM 2.1 起，返回三态结果） | `[SDK: um/d3dumddi.h:3728-3753、:4057-4080、:4524-4525、:4554、:4559、:4562]` |
| 内核入口 | `D3DKMTOfferAllocations` | `D3DKMTReclaimAllocations`、`D3DKMTReclaimAllocations2` | `[SDK: shared/d3dkmthk.h:4731-4795、:5979-5980、:6035]` |

- 回调与内核入口都可以传运行时资源句柄（`pResources`）或分配句柄（`HandleList`），两者只能填一个 `[SDK: um/d3dumddi.h:3730-3731]`。
- 优先级：DXGI 只有 `LOW = 1`、`NORMAL`、`HIGH`；DDI 另有 `NONE = 0` 与 `AUTO = 4` `[SDK: shared/dxgi1_2.h:969-974；shared/d3dukmdt.h:493-500]`。

### 哪个接口版本有这组 DDI

| 规则 | 条件 | 运行时的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| DXGI 表的版本随 D3D DDI 接口 | `CreateDevice` 的 `Interface` | 只有接口主版本为 11、次版本不低于 `D3D11_1_DDI_MINOR_VERSION_RC`（14）时，`IS_DXGI1_2_BASE_FUNCTIONS` 才为真，驱动才获得 1.2 表 | 要提供让出与收回，先报告 D3D11.1 或更高的 DDI 接口 | `[SDK: um/d3d10umddi.h:7781、:7997-8006]` |
| D3D10.0、10.1 接口只有 1.0、1.1 表 | 接口主版本为 10 | 1.1 表只到第 8 项 `pfnResolveSharedResource`，没有让出与收回的槽位 | 只报告 D3D10.x 接口的驱动无法提供这组 DDI | `[SDK: um/d3d10umddi.h:7978-7993；um/dxgiddi.h:670-680]` |
| 1.5 表的变化 | 接口不低于 `D3DWDDM2_1_DDI_INTERFACE_VERSION` | 第 10 项变成 `pfnOfferResources1`，末尾加 `pfnReclaimResources1` | 两个都要填 | `[SDK: um/d3d10umddi.h:8050-8057；um/dxgiddi.h:767-791]` |
| 必需的出处 | WDDM 1.2 起的完整图形驱动与只渲染驱动 | 认证项 `Device.Graphics…OfferReclaim`。它还列出驱动必须自己让出分配的场景 | 支持 D3D10 级硬件的驱动实现 DXGI 的这两个 DDI | `[网页: learn Video Memory Offer and Reclaim；learn WDDM 1.2 Features]` |

### 对驱动的约束

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 绑定中的资源 | 应用让出仍绑在管线上的资源 | 资源被解绑 | — | `[网页: learn IDXGIDevice2::OfferResources][推断: 解绑由运行时做]` |
| 映射中的资源 | 应用让出已映射的资源 | 不允许 | — | `[网页: learn IDXGIDevice2::OfferResources]` |
| 不可变资源 | `IMMUTABLE` 资源 | 不能让出 | — | 同上 |
| 共享资源 | 资源被几个设备共享 | 只在一个设备上调，并且要先获得 `IDXGIKeyedMutex` | — | 同上 |
| 应用接口的返回码 | 任何情况 | 成功返回 `S_OK`；资源或优先级无效返回 `E_INVALIDARG` | — | `[网页: learn IDXGIDevice2::OfferResources、ReclaimResources]` |
| 可以延后让出 | 驱动没有排队的工作引用该分配 | — | 可以立即让出，也可以延到下次 `Flush` 或 `Present`。到了 `Flush`、`Present` 必须处理完积攒的让出 | `[网页: learn PFND3DDDI_OFFERRESOURCES]` |
| 重命名 | 驱动用 VidMm 的重命名服务 | — | 让出最后一个实例 | 同上 |
| 回调的时序 | 驱动调了 `pfnOfferAllocationsCb` | 系统在之前提交的渲染完成后才让出内存 | 锁定或提交引用它的渲染之前，先调收回回调 | `[网页: learn PFND3DDDI_OFFERALLOCATIONSCB]` |
| 不需要让出 | 驱动判断没必要调回调 | — | 返回 `S_OK` | 同上 |
| 设备移除 | 回调返回 `D3DDDIERR_DEVICEREMOVED` | — | 原样返回给运行时 | `[网页: learn PFND3DDDI_OFFERALLOCATIONSCB、PFND3DDDI_RECLAIMALLOCATIONSCB]` |
| 内容已丢弃 | 收回时 | `pDiscarded[i] = TRUE` 表示内容未定义 | 应用必须先重写再用；驱动不保留旧内容 | `[网页: learn IDXGIDevice2::ReclaimResources]` |

### 驱动没提供这组 DDI 时

| 情形 | 运行时的行为 | 依据 |
|---|---|---|
| Windows 7 平台更新 | 只校验非共享资源的用法，不执行让出 | `[网页: learn IDXGIDevice2::OfferResources、ReclaimResources]` |
| 开发板的 Windows 11，驱动只报告 D3D10.1 接口 | 应用能获得 `IDXGIDevice2`、`IDXGIDevice4`。两组让出与收回都返回 `S_OK`，`pDiscarded` 为 `FALSE`，结果为 `OK`，内容不变；映射中与不可变资源返回 `E_INVALIDARG`。每一项都与 WARP 上的值相同。运行时有没有替驱动调用内核的让出入口，无法判断：让出本身不调 GPU 内核驱动 | 开发板实测 |

- 一个公开实现的做法：virtio-win-mesa 的 d3d10umd 报告 D3D11.1 与 WDDM 1.3 接口，让出返回 `S_OK`、不调回调；收回把 `pDiscarded` 全写 `FALSE` `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/DxgiFns.cpp:937-962、ref/virtio-win-mesa/src/gallium/frontends/d3d10umd/Device.cpp:1285-1330]`。这符合"不需要让出时返回 `S_OK`"一条，但系统得不到可回收的内存。
- 本项目的 UMD 只报告 D3D10.1 接口，正落在上表第 2 行。开发板实测的探针确认：应用调这组接口不会出错，内容不丢，压力下也不丢弃；内核入口直调的结果见[分页与段的探针](../dxgkrnl/paging-segments.md#探针)。探针的用法、输出含义与退出码见[图形测试程序](../../testing/board/graphics-probes/README.md)与[内核测试工具](../../testing/board/kmt-tools/README.md)。驱动怎样实现让出与收回，见[显存让出与收回](../../d3d-umd/resources/offer-reclaim/README.md)。

## 建对象入口的错误码

建对象的入口不返回状态码，错误经 `pfnSetErrorCb` 上报。learn 在建着色器与建视图等入口写明了允许的码：

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 只许两个错误码 | 建对象的入口，如 `CreateVertexShader`、`CreatePixelShader`、`CreateGeometryShader`、`CreateRenderTargetView` | 只接受 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`；别的值视为 critical，运行时会移除设备 | 无法创建对象的内部原因（翻译失败、格式不支持等）一律报告 `E_OUTOFMEMORY`，真实原因写日志 | `[网页: learn PFND3D10DDI_CREATEVERTEXSHADER、PFND3D10DDI_CREATERENDERTARGETVIEW]` |
| 报告错误后句柄无效 | 驱动报告任何错误，含 `D3DDDIERR_DEVICEREMOVED` | 运行时认定句柄无效，不再调对应的 `Destroy*` | 失败路径要自己清理干净 | `[网页: learn PFND3D10DDI_CREATEVERTEXSHADER]` |

本项目的 d3d10umd 按上表实现：对象创建失败一律报告 `E_OUTOFMEMORY`，真实原因写日志。各入口的处理见[管线与绘制](../../d3d-umd/pipeline/README.md)与[着色器翻译](../../d3d-umd/shader-translation/README.md)。

## 建设备后的格式校验

10.1 设备建出来后、建任何对象之前，运行时按格式族核对驱动对查询的应答：

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 逐族核对 | 建 10.1 设备之后、建任何对象之前 | 对每个可互转格式族查询 `CheckFormatSupport` 与 `CheckMultisampleQualityLevels`（2～31）。族里能当渲染目标或深度模板的成员，每一档必须与 TYPELESS 母格式相等 | 族内答案必须一致；不确定的档，全族按较低的值报告 | 开发板实测 |
| 核对不过整体失败 | 任一族的核对不成立 | `D3D11CreateDevice` 返回 `0x887a0020`（`DXGI_ERROR_DRIVER_INTERNAL_ERROR`）；被拒的设备直接 `DestroyDevice`，不建任何对象 | 运行时容忍报告的值偏低，不容忍族内不一致 | 开发板实测 |
| 返回 1 时放行标准样式 | `CheckMultisampleQualityLevels` 返回 1 | 质量档 0 与 `D3D10_1_DDIARG_STANDARD_MULTISAMPLE_PATTERN` 都能用 | 不必另外报告私有样式 | `[SDK: um/d3d10umddi.h:1772-1780]` |
| 标准样式要有中心样式的兄弟 | 某个采样数支持标准样式 | 头文件要求同一采样数的中心样式也要支持 | 不实现中心样式的驱动照标准样式建资源 | `[SDK: um/d3d10umddi.h:1782-1785]` |

11.1 接口（功能等级仍 10_1）的设备上，`CheckFormatSupport` 的应答位图多出 11.1 的几位：`VERTEX_BUFFER`、`BUFFER`、`SHADER_GATHER`、`OUTPUT_MERGER_LOGIC_OP`、`UAV_WRITES` 等 `[SDK: um/d3d10umddi.h:431-453]`。编译电脑上实测（D3D11 运行时随 Win10 26100 SDK）：

| 事实 | 内容 | 依据 |
|---|---|---|
| 11.1 位不做族内一致性核对 | FL 11_1 的 WARP 设备对可互转格式族的应答族内本来就不同——`OUTPUT_MERGER_LOGIC_OP` 只在 UINT 上有、TYPELESS 母格式与有类型成员的位互有出入——运行时仍然接受该设备 | 编译电脑实测：`warp_fmt11.c` 的输出 |
| FL 10_1 加 11.1 接口同样放行逐格式应答 | 驱动逐格式报告真实能力（不取全族交集），建设备通过：`d3d11probe -swdll` 加 `RK_UMD_D3D11=1`、`RK_D3D10_FAKE_SCREEN=pan10`，`TEST device_created PASS`，用户态驱动日志有 `d3d11: runtime accepted the D3D11.1 DDI device (FL 10_1)` | 编译电脑实测：用户态驱动日志 |
| FL 10_1 上 `UAV_WRITES` 不该报告 | 可读写资源是 FL 11_0 特性；10_1 的必需格式表里没有 UAV | `[网页: learn Format support for Direct3D feature level 10.0/10.1 hardware]` |

## 术语

| 术语 | 定义 |
|---|---|
| ETW | Windows 的事件跟踪机制 |
| provider | 往 ETW 写事件的一方，用 GUID 标识 |
| rundown | 会话开始时，provider 把当前状态完整报告一遍 |
| manifest | 描述 provider 事件格式的 XML，注册后工具能按字段名解码 |
| WPR、WPA | Windows 自带的性能跟踪采集工具与分析工具 |
| 让出（offer） | 程序或驱动声明一组资源暂时不用，系统可以丢弃其内容、回收内存 |
| 收回（reclaim） | 再次使用让出的资源之前取回它，并得知内容是否已被丢弃 |
| DXGI DDI | 运行时调用户态驱动的 DXGI 函数表，按版本分 1.0～1.6 |
