# 跨进程共享资源的接口与日志

本文件写共享资源对应用与运行时暴露的接口、返回码、日志行与开关。流程与设计见 [design.md](design.md)。

## 两种句柄

| 句柄形态 | 应用接口 | 驱动看到什么 | 依据 |
|---|---|---|---|
| 旧式全局句柄 | `IDXGIResource::GetSharedHandle` 取，`ID3D11Device::OpenSharedResource` 打开 | 建资源时 `MiscFlags` 带 `SHARED`；打开时 `OpenResource` 给已打开的分配 | `[SDK: shared/dxgi.h:610；um/d3d11.h:14354][SDK: um/d3d10umddi.h:497-511]` |
| NT 句柄 | `IDXGIResource1::CreateSharedHandle` 取，`ID3D11Device1::OpenSharedResource1` 打开 | 同上 | `[SDK: shared/dxgi1_2.h:777；um/d3d11_1.h:4756]` |

- 驱动不区分两种句柄。DDI 的 `MiscFlags` 表里没有 NT 句柄的位，DDI 的 0x800 是 `RESTRICTED_CONTENT`（11.1 起）`[SDK: um/d3d10umddi.h:372-407]`。
- 取句柄、跨进程传值、在本进程打开分配都由运行时做。驱动收到的是本进程的分配句柄 `[SDK: um/d3d10umddi.h:497-511]`。

## 接口

| 入口 | 提供方 | 做什么 |
|---|---|---|
| `CreateResource` | 运行时的设备 DDI 表 | 判据（含 `UmdPolicy.h` 的 `SharedAllocShapeOk`）命中时采用共享路线，否则退回设备分配；带共享标志且属于不可共享组合的先过 `SharedRejectFor`，回 `E_INVALIDARG` 并写原因行；带主表面描述且格式不能扫描的在 `DriverFlags` 回 `NO_SCANOUT` |
| `CreateResource11` | 运行时的 11.x 设备 DDI 表 | 同一道 `SharedRejectFor` 判定先过（11.1 表收到 TEXTURECUBE、RESOURCE_CLAMP 位时，否则会被本入口的杂项位检查先按 `E_OUTOFMEMORY` 拒），再转 10.x 结构调 `CreateResource` |
| `CheckFormatSupport` | 运行时的设备 DDI 表 | 按屏的真实能力答格式能力位；声明 `DisplayableSupport` 后对必须支持的可显示格式里能建的四种 RGB 另报 `D3DWDDM3_0DDI_FORMAT_SUPPORT_DISPLAYABLE`（判定是 `UmdPolicy.h` 的 `DisplayableFormatOk`，见 [design.md](design.md) 的"格式能力报可显示位"一节） |
| `OpenResource` | 运行时的设备 DDI 表 | 判来源（`SourceOfOpen`）：描述块优先时按描述块还原（见下一行）；描述块不合格而头部有效时写一行原因退回头部；其余按 `RKG_SURF_PRIV` 头部还原资源描述（含多 mip、多层），借来导入 |
| `OpenResourceWithSharedDesc`（本模块内部） | `OpenResource` | D3D12 用户态驱动建的资源：描述块换算成模板与 `winsys_handle`，核格式、绑定与布局，借来导入 |
| `d3d10umd_shared_desc::SourceOf` | `SharedDesc.h` | 判来源：长度不小于 208 字节且描述块魔数为 `'D12S'` 时是描述块（头部有效与否都一样）；头部有效且标着呈现用途（`BindFlags` 带 `PRESENT`、`MiscFlags` 带 `DISPLAYABLE_SURFACE` 或头部 `flags` 非 0）的表面与其余情形是头部 |
| `d3d10umd_shared_desc::SourceOfOpen` | `SharedDesc.h` | `SourceOf` 判为描述块、头部魔数有效且给了分配 `Size` 时再调 `PlanOf`：不合格回头部，`Reject` 写描述块的第一处不合格；其余情形与 `SourceOf` 相同，`Reject.field` 为空 |
| `d3d10umd_shared_desc::PlanOf` | `SharedDesc.h` | 描述块按 `pan_wddm_shared_desc_check` 逐字段核（布局类别 4 即 D3D12 之间按同一组建图参数重建的布局，收深度模板、一维、三维与多采样四类形状，在这一步按专门的原因拒绝，字段 `layout_class`、原值 4），再调 `pan_wddm_shared_desc_d3d11_check`（依次要求带资源、二维、单采样、单平面、`CROSS_API`、不带深度模板、跨适配器与受保护内容标志），拒 AFBC 带 UAV，换算 `BindFlags` 与 `MiscFlags` |
| `DestroyResource` | 运行时的设备 DDI 表 | 共享资源先 flush；按本进程对该分配句柄的引用定这一档（`OWNED` / `DISOWN` / `BORROWED`）后放引用，再让 kmod 忘掉即将回收的运行时资源句柄（两侧都导入过的自有 BO 在那里交还归属） |
| `pfnAllocateCb` | 运行时的适配器回调表 | 建 KMT 分配，返回 `hAllocation` |
| `panfrost_wddm_shared_linear_layout` | panfrost（`pan_resource_wddm.c`） | 线性隐式布局的总大小与第 0 级行距；创建方按它定分配大小 |
| `panfrost_afbc_primary_layout` | panfrost（`pan_resource_wddm.c`） | AFBC 的 WSI 行距、头长、数据区偏移与总长；创建方与打开方各算一遍，打开方按它核行距与总长 |
| `pan_wddm_kmod_shared_priv_check_d3d_open` | kmod（`pan_wddm_kmod.c`） | 资源级私有数据的字段核对（D3D 打开档，多 mip、多层放行） |
| `SharedSyncBeforeCpuAccess` | 本模块内部 | `ResourceMap` 与 `UpdateSubresource` 访问跨进程共享资源之前的屏障；带 `DONOTWAIT` 时先按 `NowaitPoll` 复用未到点的信号包（没到点不排包、直接按忙返回） |
| `d3d10umd_sync::NowaitPoll` / `NowaitIssued` / `NowaitReused` / `NowaitPassed` | `SharedSync.h` | `DONOTWAIT` 轮询的三选一：排新包 `SHARED_SYNC_NOWAIT_ISSUE`、复用未到点的包 `SHARED_SYNC_NOWAIT_REUSE`（按忙返回）、复用判到点 `SHARED_SYNC_NOWAIT_PASSED`（放行）。包里记排队时刻与当时的提交点 / 完成点；`SHARED_SYNC_NOWAIT_REISSUE_NS`（32 ms）给包数一个上界。状态每台设备一份（`State.h` 的 `Device::nowait`，随设备建立与销毁） |
| `d3d10umd_shared_desc::OwnRefAdd` / `OwnRefDrop` / `OwnOfOpen` / `OwnReleaseOf` | `SharedDesc.h` | 同进程共享分配句柄的引用登记与归属判定（纯逻辑，定长 32 槽）：建资源登记创建方、打开登记打开方，销毁前判这一次怎么落（`OWN_RELEASE_OWNED` 按 `hRTResource` 发 `Deallocate2` / `OWN_RELEASE_DISOWN` 交还归属 / `OWN_RELEASE_BORROWED` 只放引用），打开时判这个句柄是不是本进程建的（`OWN_OPEN_SELF`）。调用点是 `Resource.cpp` 的 `CreateSharedResource`（登记创建方）、两处 `OpenResource`（认出自有 + 登记打开方）与 `DestroyResource`（定档 + 放这一档）；交还归属的实做在 kmod：`pan_wddm_kmod_bo_note_import`（两侧计数）与 `pan_wddm_kmod_dev_forget_rt_resource`（两侧都导入过的自有 BO 改为借来） |
| `PresentSyncBeforePresentCb` | 本模块内部 | 交帧前的诊断与实验开关 |

## 返回码

| 情形 | 返回 |
|---|---|
| 建资源时带共享标志、属于不可共享组合（规则见 [design.md](design.md) 的"带共享标志的不可共享组合按 DDI 回错"） | `E_INVALIDARG` |
| 建资源时分配失败、导入失败、格式不支持 | `E_OUTOFMEMORY` |
| 打开时入参不对、私有数据不合规、超过分配大小、格式不支持、导入失败 | `E_OUTOFMEMORY` |
| 打开软件档 | `E_OUTOFMEMORY` |
| 映射带 `DONOTWAIT`，屏障没立即满足 | `DXGI_DDI_ERR_WASSTILLDRAWING` |
| 屏障返回 `-ENODEV` | 交设备丢失检查，按它的口径报 `D3DDDIERR_DEVICEREMOVED` |

## 日志行

| 日志行（原文） | 含义 |
|---|---|
| `CreateResource[11]: shared resource rejected: MiscFlags=0x… BindFlags=0x… Usage=… SampleDesc.Count=… Format=%s (…) hResource=%p: <原因>` | 带共享标志、属于不可共享组合，建资源回 `E_INVALIDARG`；`<原因>` 是一段英文的规则说明（判定与规则见 [design.md](design.md)） |
| `CreateSharedResource #n: WxH pitch P size S hAllocation=0x… hRTResource=…` | 自建分配并导入成功（单 mip、单层） |
| `CreateSharedResource #n: WxH mips M array A pitch P size S hAllocation=0x… hRTResource=…` | 同上，多 mip、多层的形态，中间多 mips/array 两个数 |
| `CreateSharedResource #n: linear layout failed WxH mips M array A bpp B` | panfrost 算不出隐式布局，建资源失败 |
| `CreateSharedResource #n: pfnAllocateCb failed hr=0x… (WxH pitch P size S)` | 运行时拒绝建分配，带尺寸与返回码 |
| `CreateSharedResource #n: resource_from_handle failed (hAllocation=0x…)` | 导入失败，随后按资源销毁分配 |
| `CreateSharedResource: cleanup Deallocate2 hr=0x…` | 收尾销毁也失败，带返回码 |
| `CreateSharedResource #n: scanout primary src N WxH hAllocation=0x…` | 可扫描主表面，带显示源编号 |
| `CreateSharedResource #n: displayable surface, flags 0x… WxH pitch P hAllocation=0x…; Misc=0x… Bind=0x…, alloc2 Flags=0x… VidPnSourceId=…, pPrimaryDesc %s Flags=0x…` | 共享可显示缓冲建成。`flags` 是分配私有标志（0x20 或 0x21）；`Misc`、`Bind` 是请求的 `MiscFlags` 与 `BindFlags` 原值；`alloc2` 之后是 `D3DDDI_ALLOCATIONINFO2.Flags`、`VidPnSourceId` 与主表面描述的 `Flags` |
| `CreateSharedResource #n: pPrimaryDesc VidPnSourceId=… is not a valid source id, allocation VidPnSourceId set to … (dxgkrnl requires a Primary allocation's source id below the device's VidPn source count)` | 主表面描述的源号是运行库的无效回答 0xFFFFFFFF、换算改填 0 的首次原因行（同一原因只写第一次）：描述原值与填进分配的值都在行里。取值判定在 `UmdPolicy.h` 的 `SharedAllocPlanFor`；系统侧拒无效源号的检查见 [可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md) |
| `CreateSharedResource #n: displayable candidate built as plain shared: WxH dxgi fmt N misc 0x… bind 0x… scanout=no (alloc priv flags 0x…, kernel places segment 1; alloc2 Primary=… VidPnSourceId=…, pPrimaryDesc %s Flags=0x… DriverFlags=0x…)` | 带可显示位的资源因格式不能扫描（或选 plain 档）按普通共享建的原因行（同一原因只写第一次）：宽高、格式原值、`MiscFlags`、`BindFlags`、私有标志、`alloc2` 的 `Primary` 与 `VidPnSourceId`、主表面描述的 `Flags` 与 `DriverFlags` 都在行里。这一类仍置 `Primary`——dxgkrnl 对带 `SharedDisplayable` 的建分配要求它，缺它回参数无效；内核按私有标志 0 放普通共享的段 1；主表面描述由 `CreateResource` 回 `NO_SCANOUT` |
| `OpenResource #n: bad args (NumAllocations=… hAlloc=0x… privSize=… need 56)` | 入参不对，带实际长度与需要长度 |
| `OpenResource #n: D3D12 shared description rejected: <字段>=<取值> (<原因>) hAllocation=0x… hRTResource=…` | D3D12 描述块一路的拒绝；同一"字段\|原因"只写第一次，之后只计数 |
| `OpenResource: D3D12 shared description rejected: the 16 reason buckets are full, later reasons are counted only` | 原因分桶满了之后的原因只计数 |
| `OpenResource #n: opened D3D12 shared description WxH mips M layers A pitch P size S modifier 0x… hAllocation=0x… hRTResource=… cpu_invisible=…` | 描述块一路打开成功 |
| `OpenResource #n: bad RKG_SURF_PRIV (magic=… ver=… mip=… array=… samples=… WxH pitch P mod 0x…)` | 资源级私有数据不合规（前端上限，或 kmod D3D 打开档核对没过），逐字段打出实际值；kmod 侧同一次另有一行只报字段与取值 |
| `OpenResource: RKG_SURF_PRIV <字段>=<值>, expected …` | kmod D3D 打开档的拒绝原因行（mesa 日志），每项不过一条 |
| `OpenResource #n: RKG_SURF_PRIV pitch P x height H = N > allocation size S, refuse` | 描述的尺寸超过分配本身 |
| `OpenResource #n: M mips x A layers cannot be cross-checked without RKG_ALLOC_PRIV2 (ptr, N bytes), refuse` | 多 mip、多层的打开拿不到分配级私有数据，没得核总大小，拒 |
| `OpenResource #n: opened allocation carries no RKG_ALLOC_PRIV2 (ptr, N bytes); size not cross-checked` | 无法获得分配级私有数据（单 mip、单层），尺寸没核，不拒。四种视频格式不写这一行：视频格式在这一核对之前分流到视频打开，缺分配级私有数据时由视频打开拒绝并写原因 |
| `CreateSharedResource #n: AFBC primary WxH dxgi fmt N modifier 0x… pitch P header H body B size S hAllocation=0x…` | 按 AFBC 建并导入成功：尺寸、DXGI 格式、修饰符、WSI 行距、头长、数据区偏移与总长都在行里 |
| `CreateResource #n: AFBC primary not eligible: …: <原因> (falls back to linear)` | 开关打开、资源是可显示候选，但资格判定第一条不满足；按线性建（同一原因只写第一次） |
| `CreateResource #n: AFBC primary not used: … (falls back to linear)` | 开关打开、资源是可显示候选，但形状或回调不满足自建共享分配的条件；按线性建 |
| `CreateResource #n: AFBC layout failed: …: <原因> (falls back to linear)` | panfrost 的布局函数拒绝（格式不能 AFBC、布局初始化失败等）；按线性建 |
| `OpenResource #n: unsupported modifier 0x… (only linear 0 and AFBC 0x…), refuse` | 打开时修饰符既不是线性也不是 AFBC，拒 |
| `OpenResource #n: AFBC surface rejected (layout <原因>, …), refuse` | AFBC 的布局算不出来，或私有数据不是单 mip/层/采样，拒 |
| `OpenResource #n: AFBC pitch P != layout WSI pitch Q (WxH fmt %s), refuse` | AFBC 的 `Pitch` 与布局给出的 WSI 行距不一致，拒 |
| `OpenResource #n: AFBC allocation check failed: <原因> (pitch P, allocation S, layout total T), refuse` | AFBC 的分配长度小于布局总长，拒 |
| `OpenResource #n: unsupported format %s (DXGI %u)` | 格式翻不出来或屏不支持 |
| `OpenResource #n: opened WxH pitch P hAllocation=0x… hRTResource=…` | 打开成功（单 mip、单层）。行里的 `hRTResource` 是运行时给的入参，资源对象里存的是 `NULL` |
| `OpenResource #n: opened WxH mips M array A pitch P hAllocation=0x… hRTResource=…` | 打开成功，多 mip、多层 |
| `panfrost: resource_from_handle refused WDDM_ALLOCATION (#n): template WxH mips M array A fmt %s needs N > allocation S` | panfrost 模板路线算出的总大小超过分配大小，拒（mesa 日志） |
| `OpenResource #n: allocation 0x… was created by this process and is opened again here; the shared BO keeps the creator's ownership, and once the creator is released its runtime resource handle is not used for Deallocate2` | 同一进程打开自己建的共享资源（运行时回了同一个分配句柄）：`OwnOfOpen` 认出 `OWN_OPEN_SELF`。这一档就是 [design.md](design.md) 已知限制里那条的前提，开发板据此判断它到底复现了没有 |
| `DestroyResource #n: shared allocation 0x… released as OWNED\|DISOWN\|BORROWED (creator\|opened, hRTResource=…)` | 共享分配句柄这一次的放怎么落。`OWNED` = 创建方且再没有别的引用（按 `hRTResource` 发 `Deallocate2`）；`DISOWN` = 创建方但本进程还有打开来的别名活着，行尾补 `; an opened alias is still alive, the last release only unlocks the allocation`；`BORROWED` 不写行。表里没记过的句柄（例如视频格式资源）也不写 |
| `OwnHandles #n: 32 handle slots are full, allocation 0x… (creator\|opened) is not recorded; …` | 定长 32 槽的句柄表满了，这个句柄没记上：打开自己建的分配时认不出来，退回到 kmod 现有的归属处置 |
| `pan_wddm: allocation handle=0x… is imported as owned and opened by this process at the same time (N owned, M opened imports); …` | kmod 记下这块 BO 两侧都导入过（只写第一次，mesa 日志出口） |
| `pan_wddm_kmod: allocation handle=0x… (S bytes) was created and opened by this process (N owned imports, M opened imports); the runtime resource handle … its ownership is given up: the last release only unlocks the allocation and does not Deallocate2 it (#n)` | 创建方销毁时把这块自有 BO 交还归属（改为借来），最后一次放只 `Unlock2`。前 8 条全写，之后每 256 条一条 |
| `SharedSync #n (入口): hAllocation=0x… MiscFlags=0x… BindFlags=0x… opened=0\|1 barrier on group=… fence=0x… value=… -> ret=… wait=… ms (ctx vm point=… completed=…) \| n=… blocked(>=0.5ms)=… timeouts=… reused=… passed=… errors=… nosys=… max=… ms` | 一次屏障。`MiscFlags`、`BindFlags` 与 `opened` 是判为跨进程共享的依据；`value` 是本上下文屏障 fence 的第几次信号，每次加 1；`ret=-138` 是 `-ETIMEDOUT`（MSVC 的取值）。竖线后是本设备的累计值（`Device::sync_stats`，每台设备一份）：`n` 是排包次数，`reused` 是 `DONOTWAIT` 复用未到点的包（没排包）的轮询次数，`passed` 是由复用判到点、就此放行的次数 |
| `SharedSync nowait reuse #n (入口): hAllocation=0x… pending packet value=… issued … us ago still not reached (ctx point=… completed=…) -> still drawing, no new packet \| n=… reused=… timeouts=…` | `DONOTWAIT` 的一次轮询复用了未到点的信号包：没排新包、没访问，调用方报 `DXGI_DDI_ERR_WASSTILLDRAWING`。`issued … us ago` 是这个包排进去多久了；`ctx point`/`completed` 是这次读到的本上下文时间线 |
| `SharedSync nowait reuse #n (入口): hAllocation=0x… pending packet reached (value=…, ctx point=… completed=…, waited … ms) -> access allowed, no new packet \| n=… reused=… passed=…` | 复用的那个包已被队列走到（本上下文时间线栅栏走过了排队时的提交点）：这次 `DONOTWAIT` 的 CPU 访问放行，仍不排新包。`waited` 是从排包到放行的总时长 |
| `SharedSync skip #n (入口): hAllocation=0x… MiscFlags=0x… BindFlags=0x… opened=0: created by this process without MISC_SHARED/SHARED_KEYEDMUTEX/BIND_PRESENT, not shared across processes; no context barrier, …` | 资源是 KMT 分配（例如视频格式资源）、但不是跨进程共享的，不做屏障；映射按资源各自的访问记录判忙 |
| `ResourceMap #n: DONOTWAIT and the resource is still in use (<原因>): hResource=… hAllocation=0x… SubResource=… MiscFlags=0x… BindFlags=0x…, reporting DXGI_DDI_ERR_WASSTILLDRAWING` | 带 `DONOTWAIT` 的映射报"还在画"。原因三种：`shared barrier not yet satisfied`（跨进程共享资源的屏障 1 ms 内没到点）、`video fence not yet satisfied`（视频作业没完成）、`driver map would block`（panfrost 的映射要等 GPU） |
| `PresentSync #n: hContext=… group=… vm fence=0x… submit_point=… completed=… behind=… qpc_us=… ret=…` | 交帧这一刻还差几个渲染提交没完成（抽样；进程环境变量 `RK_UMD_PRESENT_TRACE=1` 时每帧一行）。`qpc_us` 是写这一行时的 `QueryPerformanceCounter` 换成的微秒，与应用的帧时刻同一时基。内核日志行首是中断时间（`KeQueryInterruptTimePrecise`），与 QPC 差一个每次开机不同的偏移（开发板实测约 148 ms），对表前要先求出这个偏移 |
| `ResourceMap #n: shared barrier did not complete, map refused: hResource=… hAllocation=0x… SubResource=… reporting E_FAIL` | 同步映射的屏障没有到点（等待原语自身超时）；映射回 `E_FAIL` |

- 退回设备分配那一行由[资源与上传 › reference.md](../resources-upload/reference.md#日志行)记，本模块不重复。
- 日志由 `Resource.cpp` 的 `CreateSharedResource`、`OpenResource`、`SharedSync.cpp` 与 kmod、panfrost 侧的 `pan_wddm_kmod.c`、`pan_resource.c` 写出；mesa 日志（`OpenResource: RKG_SURF_PRIV …`、`panfrost: resource_from_handle refused …`）走 mesa 的日志出口，与 `DebugPrintf` 行不同文件。

## 限频

| 范围 | 口径 |
|---|---|
| `CreateSharedResource`、`OpenResource` 的成行 | 每个调用点前 8 次全打，之后每 256 次一次，行里带序号（`Resource.cpp` 的 `SharedLogSlot`） |
| AFBC 的建资源行与回退原因行 | 每个原因前 8 次全打，之后每 256 次一次（`SharedLogSlot`）；打开侧的 AFBC 拒绝行与 `bad RKG_SURF_PRIV` 共用同一个计数器 |
| 共享请求的拒绝行（`shared resource rejected`） | 每个原因前 8 条全打，之后每 256 条一条，原因之间互不挤占（`Resource.cpp` 的 `SharedRejectLog`，计数器按原因各一份） |
| kmod D3D 打开档的拒绝行 | 前 8 次全打，之后每 256 次一次（`pan_wddm_kmod.c` 的 `wddm_d3d_priv_log_due`）；NT 导入档不限频 |
| `resource_from_handle` 的模板路线拒绝行 | 前 8 次全打，之后每 1000 次一次（`pan_resource.c` 的 `refuse_count`） |
| 屏障行、`DONOTWAIT` 的两条 `nowait reuse` 行（三者共用一个计数器）、不做屏障的 `SharedSync skip` 行、交帧行与 `DONOTWAIT` 的"还在画"行 | 各自计数（进程内各设备共用、原子自增），前 3 次，之后详细模式每 60 次、缺省每 1024 次（`SharedSync.cpp` 的 `LogSlotAtomic`，口径同 `Debug.h` 的 `d3d10umd_log_slot`） |
| `OpenResource` 的"打开自己建的分配"行、`DestroyResource` 的档位行、`OwnHandles` 的满表行 | 各一个计数器，前 8 次全打、之后每 256 次一次（`Resource.cpp` 的 `SharedLogSlot`） |
| kmod 的"两侧都导入过"行 | 只写第一次（`pan_wddm_kmod.c` 的 `wddm_log_now`） |
| 屏障与交帧的出错行 | 另记前 8 条，之后只看累计值 |

## 开关

| 开关 | 取值 | 缺省 | 生效时机 | 说明 |
|---|---|---|---|---|
| AFBC 主表面的关闭开关：进程环境变量 `RK_UMD_AFBC_PRIMARY=0` | 恰好为 `0` = 关 | 开 | 进程内第一次建资源时读一次，之后用缓存 | 缺省可显示的二维资源按 AFBC 建，关闭后按线性建，见 [AFBC 主表面](../../present/afbc-primary/README.md) |
| 详细日志 `C:\rock5t\tmp\rk_umd_verbose.txt` 或环境变量 `RK_UMD_VERBOSE=1` | 存在 = 开 | 关 | 进程内每 5 s 复核 | 只影响限频的抽样间隔与上游那段详细诊断 |

## 资源对象里的共享字段

| 字段 | 创建方 | 打开方 |
|---|---|---|
| `shared` | `true` | `true` |
| `hRTResource` | 运行时资源句柄 | `NULL` |
| `hAllocation` | `pfnAllocateCb` 返回的句柄 | 打开侧的分配句柄 |
| `MiscFlags`、`BindFlags` | 建资源时的原值 | 资源级私有数据里的原值 |

字段定义见 `State.h` 的 `Resource`。视频格式资源的 `shared` 不论共享与否恒为 `true`（分配一律由前端建），所以 `shared` 只表示"KMT 分配、销毁前先 flush"；CPU 访问前要不要屏障另由 `SharedSyncCrossProcess` 按 `hRTResource` 与两组标志判，见 [design.md](design.md) 的跨进程同步一节。
