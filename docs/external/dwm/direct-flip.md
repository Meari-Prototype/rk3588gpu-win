# dwm 的直接翻转（独立翻转）

- 文档号：`EXT-DWMC-DFLIP`。

本文件写桌面窗口管理器（dwm）把一个应用的交换链缓冲从"候选"提升为"直接翻转"的判定：它读哪些数据、在哪个组件与函数里判、事件号与拒绝原因各表示什么。判定链在 `dwmcore.dll` 内；`dcomp.dll` 把应用的交换链缓冲交给 dwm，没有查到判定代码（只按字符串与导入表核对，未逐函数反汇编）。

## 映像与依据的写法

| 映像 | 来源 | 核对方式 |
|---|---|---|
| `dwmcore.dll` | 开发板 `System32`，与开发板上运行的映像相同 | 反汇编，无公开符号 |
| `udwm.dll`、`dwmapi.dll`、`dcomp.dll`、`dwmredir.dll` | 同上 | 只按字符串与导入表核对，未逐函数反汇编 |

- 映像版本见 [README](README.md#映像版本)。依据为反汇编的条目写"dwmcore 的反汇编"。
- 事件号、任务名与字段名取自同版本 Windows 的事件清单（`wevtutil gp Microsoft-Windows-Dwm-Core /ge:true`）。
- dwmcore 写下表的事件都经同一个入口函数，调 `api-ms-win-eventing-provider` 的 `EventWriteTransfer`。

## 事件

| 事件号 | 任务名 | 含义 |
|---|---|---|
| 289 | `DISPLAYSURFACE_SWAPCHAINCANDIDATE` | 一次输出上看到一个可翻转的交换链缓冲，带四个兼容位与缓冲的边界 |
| 291 | `DISPLAYSURFACE_CANDIDATEATTRIBUTES` | 候选的完整属性：源矩形、目标矩形、裁剪矩形、旋转、混合、色彩空间、`fNoOverlappingContent` |
| 186 | `ETWGUID_DIRECTFLIP_CANDIDATERECORDEVENT` | 直接翻转管理器记下一个候选 |
| 187 | `ETWGUID_DIRECTFLIP_CANDIDATEOVERWRITEVENT` | 候选被另一个候选覆盖 |
| 290 | `DISPLAYSURFACE_REJECTCANDIDATE` | 候选被拒，带一个拒绝原因。几何判定与直接翻转管理器里共有七处写它 |
| 144 | `ETWGUID_DIRECTFLIP_TRANSITIONEVENT` | 直接翻转的状态转变，`fDirectFlip` 1 为进入、0 为退出；进入与退出各由一处写 |
| 146 | `ETWGUID_DIRECTFLIP_SUPPORTEVENT` | 一次候选的支撑判定，字段有 `fSupported`、`fDirectFlipEnabledSurface`、`rotation`、`alphaMode`、`fStereoContent`、`fMonitorSpecificContent`、`surfaceWidth`、`surfaceHeight` |
| 217 | `OVERLAY_CHECKOCCLUSION` | 一次遮挡检查 |
| 218～220 | `OVERLAY_CHECKSUPPORT` | 一次叠加支撑检查的起、信息、止 |
| 221～222 | `OVERLAY_CANDIDATECOLLECTION` | 一轮叠加候选收集的起、止 |
| 147～148、453～457 | `Pinning_*` | 应用缓冲的固定与解固定；直接翻转进入后才会出现 |
| 476 | `Dx_DirectFlip_Consumed` | 一次应用缓冲的直接翻转被消费 |

- 289、290、291、186、187、144 六个事件的描述符关键字都是 `0x8000000000000200`（事件清单里的 `Overlays`），任务号连续，属于同一条叠加/直接翻转判定链。
- 146、218～220、`Pinning_*` 与 476 在 dwmcore 里没有定位到写事件的代码。

## 从候选到转变的检查

判定的主函数是输出对象的一个方法（没有公开符号，下称"输出的判定函数"）：它先收集候选，再决定是否进入直接翻转，进入时把输出的直接翻转状态置 2，随后写事件 144。候选的几何判定在另一个函数里（下称"几何判定函数"），写 289 与 290。

| 次序 | 条件 | 依据或观察 | 数据来自 |
|---|---|---|---|
| 1 | 这个输出上的候选表只有一个表项 `[推断]`：按表项长度算出表项数，与 1 比较 | dwmcore 的反汇编（输出的判定函数），不成立时跳过 | dwm 自己的合成树 |
| 2 | 候选的状态字段等于 2 | dwmcore 的反汇编（输出的判定函数） | dwm 自己的候选记录 |
| 3 | 候选的矩形非空 | dwmcore 的反汇编（输出的判定函数） | dwm 自己的几何 |
| 4 | 候选矩形与这个输出的裁剪矩形相交后非空 | dwmcore 的反汇编（几何判定函数），两个方向任一为空就进拒绝 | dwm 自己的合成树与显示集 |
| 5 | 叠加候选的支撑检查（事件 218～220）是否出现 | 开发板的事件观察：唯一录到的一轮里一次都没有；另一轮（开关为 1）没有录 ETW，是否有未录到 `[推断]` | 开发板实测、未录到 |
| 6 | 用户态驱动对两份资源回兼容 | 由 dwm 经运行库调 `pfnCheckDirectFlipSupport` | 用户态驱动 |

- 第 4 条为空时写事件 290，拒绝原因为 3。事件清单把原因 3 写作 `REJECT_CANDIDATE_REASON_EMPTY_FINAL_CLIP`。
- 直接翻转管理器另有两条拒绝：原因 11 与原因 4。这两条只在管理器已经接手候选之后才会出现。
- 事件 146 只在候选通过前面的检查之后才写。一次运行里没有 146、没有 144、也没有 `Pinning_*`，表示 dwm 没有尝试提升这个候选，而不是提升失败 `[推断]`。
- 第 5 条与转变的关系是 `[推断]`：没有录到开关为 1 的那一轮的事件，不能证明 218～220 是转变的必要条件。

## 一次运行的事件计数

下表是一次失败运行的读数（开发板实测），用于区分"候选出现"与"候选被拒"：

| 事件 | 计数 | 说明 |
|---|---|---|
| 289 `DISPLAYSURFACE_SWAPCHAINCANDIDATE` | 452 | 每帧两条 |
| 291 `DISPLAYSURFACE_CANDIDATEATTRIBUTES` | 226 | 每帧一条 |
| 186 `ETWGUID_DIRECTFLIP_CANDIDATERECORDEVENT` | 226 | 每帧一条 |
| 290 `DISPLAYSURFACE_REJECTCANDIDATE` | 226 | 全部为原因 3 |
| 144、146、147～148、218～220、453～457、476 | 0 | 没有转变、没有固定、没有支撑检查 |
| Dwm-Compositor `Present_Legacy` | 511 | 两个输出都经这一路呈现 |
| Dwm-Compositor `Present_MPO` | 0 | 这次运行没有 |

- 290 的条数与 186、291 相等，与 289 不等：289 每帧两条，290 每帧一条。
- 直接翻转确实发生过的一轮（另一份包，开发板实测）：`setenv=[RK_UMD_DISPLAYABLE_PRIMARY=1]`、`hwcomp outputs=1`，`flip_displayable=191`，`disp.flip: trace trans #2` 为 `dwm primary surface -> displayable allocation`、`priv 0x21`；Dwm-Core 的 144 `fDirectFlip=1` 4 次，Dwm-Compositor 的 `Pinning_Stop hr=0x0` 1 次，145 `ETWGUID_DIRECTFLIP_PRESENTEVENT` 131 次，186 188 次。

## 原因未确认

已确认的是 dwm 一侧的门：候选在最终裁剪判定被拒（原因 3），没有进入支撑检查与转变。驱动侧的原因没有隔离。开发板上三组读数与它们之间的变量如下。

| 变量 | 一组读数 | 另一组读数 | 能否单独解释 |
|---|---|---|---|
| 多平面叠加开关 `Mpo` | 开关为 1 的一次运行：`disp.mpo: Mpo 1 (registry)`、`qai: multi-plane overlay support 1` | 开关为 0 的一次运行：`disp.mpo: Mpo 0 (default)`、没有能力行 | 不能。另一份包的运行里没有 `disp.mpo` 与 `multi-plane overlay support` 行，直接翻转仍然发生（144 `fDirectFlip=1`、`Pinning_Stop hr=0x0`、`flip_displayable=191`；那次 `setenv=[RK_UMD_DISPLAYABLE_PRIMARY=1]`、`hwcomp outputs=1`） |
| 共享可显示分配的 Primary 位与源号 | 现行包：`flip_displayable=0`；应用缓冲 `flags 0x21`、`alloc2 Flags=0x1`、`VidPnSourceId=0` | 旧包：`flip_displayable=128`；`-dflip` 探针的用户态日志没有留档 | 未确认。旧包无法逐字段对照 |
| 显示 DDI 的其它改动（时序提交、内容类型、HDR 能力扩展） | — | — | 未确认。这些改动与返工同在两包之间，与直接翻转的判定链没有直接联系 |
| 系统状态：虚拟显示器适配器 | 适配器列表 2 项的一次运行 | 适配器列表 3 项的一次运行 | 未确认。dwm 仍只有两个输出（`TargetStats` 两个 target），虚拟显示器的路径全部 inactive |

- 直接翻转分类的代码没有随这两组读数的差别改动：`driver/alloc.c` 与 `driver/dispout_flip.c` 不在改动里；改动集中在用户态的共享可显示分配判据、以及内核的显示 DDI 与能力报告。
- 三组读数不能把变量分开：`flip_displayable=128` 的那次 `Mpo=1` 但没有录 ETW；`flip_displayable=191` 的那次有 144 与 `Pinning_Stop` 但没有 `disp.mpo` 行，且只有一个输出（`hwcomp outputs=1`）。两者不能合成一组对照。结论写"未确认"，不把任何一个变量当成原因。
- 需要的板上对照与判据见[直接翻转的排障](../../display/present/independent-flip/troubleshooting.md#未确认的原因与板上对照)。

## 驱动的参与

| 数据 | 谁提供 | 系统的用法 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 直接翻转询问 | 用户态驱动 `pfnCheckDirectFlipSupport`（D3D11.1 表） | dwm 在尝试直接翻转前、每次模式切换后、重建自己的交换链后查询两份资源是否兼容；一次运行里查询 3 次，都回 `TRUE` | 同尺寸、同格式族、行距满足、不带 `IMMEDIATE` 时回 `TRUE` | 开发板实测、`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_checkdirectflipsupport]` |
| `DXGK_DRIVERCAPS.SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes` | 内核驱动 `qai.c` | dwm 是否采用叠加平面呈现；没有这一位的运行里直接翻转也发生过 | 报告与否不改变候选的最终裁剪判定 | 开发板实测、`[SDK: d3dkmddi.h:2407-2441]` |
| `CheckHardwareCompositionSupport` | 用户态驱动 | 报告显示适配器对硬件合成的支持 | 与直接翻转的判定无关：开发板实测两个输出都返回 `flags=0x0`，直接翻转在别的运行里发生过 | 开发板实测、`[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_5/nf-dxgi1_5-idxgioutput5-checkhardwarecompositionsupport]` |
| 显示能力扩展结构（查询类型 16） | 内核驱动 `qai.c` | 系统每次启动查询一次（开发板实测两次运行都是 1 次）；本驱动缺省全 0，只声明 HDR 能力 | 缺省不置位。未查到 dwm 读它决定直接翻转的代码 | 开发板实测、`[SDK: d3dkmddi.h:2792-2828]` |
| 接口级别与 DXGI 基础表 | 用户态驱动 | dwm 的设备建在同一份用户态驱动上，日志为 `CreateDevice: DXGI base table 1.2 (… MPO unsupported)` | 未查到接口级别作为转变条件；判定函数不调 DDI `[推断]` | 开发板实测、见下一条 |
| 日志串 `MPO unsupported` | 用户态驱动 `UmdPolicy.h` 的 `DxgiTableName` | 只是日志文字：1.2 表的四个多平面叠加槽位都已赋值，其中三个是实现（`DxgiFns.cpp` 的 `_GetMultiplaneOverlayCaps`、`_CheckMultiplaneOverlaySupport`、`_PresentMultiplaneOverlay`），`pfnGetMultiplaneOverlayFilterRange` 是保留项（`_DxgiReserved`）；dwm 不调用它们（dwm 的用户态日志里没有一次这类调用） | 不需要按这行文字改能力 | 代码与开发板实测 |
| 应用的交换链缓冲 | 用户态驱动建分配，就绪后内核放光圈段 1 | dwm 只读两份资源的描述，不读分配的段 | 可显示缓冲按 `0x21` 建、带 `Primary` 位 | 见[直接翻转](../../display/present/independent-flip/README.md) |

- 类型 19 与类型 28 都返回 1 不保证直接翻转发生：失败的那次运行里两者都是 1。
- `dwmcore.dll` 的常规导入表有 `D3DKMTQueryAdapterInfo`，dwm 直接查询内核；未定位它的调用点与查询的类型号（该导入经函数指针调用）。`QueryDisplayConfig` 出现在延迟导入表（`ext-ms-win-rtcore-ntuser-sysparams-l1-1-0`），调用方式未定位。
- 类型 16 与接口级别：在 `dwmcore.dll` 的导入表、字符串与已定位的判定函数里搜索，未查到把这两项作为转变条件的代码；搜索过的位置是 `dwmcore.dll` 与 `dcomp.dll` 的字符串、`dwmcore.dll` 的导入表、输出的判定函数与几何判定函数。

## 未核实

- 事件 146 的字段与判定函数之间的一一对应：`fDirectFlipEnabledSurface`、`fMonitorSpecificContent` 由哪个字段赋值未核。
- 候选记录里状态字段与其后几个标志字段的含义未核，只按比较的取值（等于 2、等于 0）记录。
- 拒绝原因 4、10、11 的名称：事件清单只给出了实际出现过的 3 的名称，其余按反汇编里传给事件的取值记录。
- 输出对象引用的一个子对象与它的第一个字节的含义未核。
- `D3DKMTQueryAdapterInfo` 的调用点与查询的类型号；`dcomp.dll` 在判定链中的具体作用。
