# 接口

能力位、上下文本地句柄的大小、开关的来源与优先次序、日志行与错误码。

## 能力位

| 名称 | 值 | 含义 |
|---|---|---|
| `D3D11DDICAPS_FREETHREADED` | `0x1` | 运行时可在多个线程上同时调用创建、打开、销毁与 `CalcPrivate*` 入口 |
| `D3D11DDICAPS_COMMANDLISTS` | `0x2` | 命令列表的构建版本 1（旧位）；构建版本 2 起不再使用，本驱动不报 |
| `D3D11DDICAPS_COMMANDLISTS_BUILD_2` | `0x4` | 命令列表的构建版本 2；报它必须同时支持建立与操作延迟上下文 |
| 开关打开时的能力字 | `0x5` | `D3D11DDICAPS_FREETHREADED` 与 `D3D11DDICAPS_COMMANDLISTS_BUILD_2` 的并集 |
| 开关关闭时的能力字 | `0` | 运行时不调延迟上下文与命令列表入口，由它自己串行化并模拟 |
| `D3D11DDI_CREATEDEVICE_FLAG_SINGLETHREADED` | `0x10` | 建设备时 `Flags` 的这一位：运行时不并发调用、也不建延迟上下文；装不装转发看它 |
| `D3D11DDICAPS_THREADING` | `128` | 能力类型；`GetCaps` 对它取一个 32 位字。依据：`[SDK: um/d3d10umddi.h:7209、:7268-7271、:7548]` |

- 能力在建设备之前回答。取能力时还没有设备，因此开关由 `Device.cpp` 的 `d3d10umd_threading_enabled` 读取，单线程标志不影响能力字。
- 应用经 `CheckFeatureSupport(D3D11_FEATURE_THREADING)` 看到 `DriverConcurrentCreates` 与 `DriverCommandLists`。能力返回 `0x5` 时两项都是 1；返回 0 时都是 0。
- 应答的写入受 `CapsAnswerFitsDataSize` 约束：类型 128 应答一个 32 位字，`DataSize` 小于 4 时不写入，缓冲区保持 `GetCaps` 进来时的 0，接口仍返回 `S_OK`。`DataSize` 足够时写入，并写一行日志。

## 上下文本地句柄的大小

| 类型号 | DDI 名称 | 驱动私有区 |
|---|---|---|
| 0 | `D3D10DDI_HT_RESOURCE` | `sizeof(void*)` |
| 1 | `D3D10DDI_HT_SHADERRESOURCEVIEW` | 同上 |
| 2 | `D3D10DDI_HT_RENDERTARGETVIEW` | 同上 |
| 3 | `D3D10DDI_HT_DEPTHSTENCILVIEW` | 同上 |
| 4 | `D3D10DDI_HT_SHADER` | 同上 |
| 5 | `D3D10DDI_HT_ELEMENTLAYOUT` | 同上 |
| 6 | `D3D10DDI_HT_BLENDSTATE` | 同上 |
| 7 | `D3D10DDI_HT_DEPTHSTENCILSTATE` | 同上 |
| 8 | `D3D10DDI_HT_RASTERIZERSTATE` | 同上 |
| 9 | `D3D10DDI_HT_SAMPLERSTATE` | 同上 |
| 10 | `D3D10DDI_HT_QUERY` | 同上 |
| 11 | `D3D11DDI_HT_COMMANDLIST` | 同上；本驱动不使用这块区，命令列表句柄按立即上下文的私有区理解 |
| 12 | `D3D11DDI_HT_UNORDEREDACCESSVIEW` | `sizeof(void*)` |
| 13 | `D3D11_1DDI_HT_DECODE` | 同上 |
| 14 | `D3D11_1DDI_HT_VIDEOPROCESSORENUM` | 同上 |
| 15 | `D3D11_1DDI_HT_VIDEOPROCESSOR` | 同上 |
| 16 | `D3D11_1DDI_HT_VIDEODECODEROUTPUTVIEW` | 同上 |
| 17 | `D3D11_1DDI_HT_VIDEOPROCESSORINPUTVIEW` | 同上 |
| 18 | `D3D11_1DDI_HT_VIDEOPROCESSOROUTPUTVIEW` | 同上 |
| 19 | `D3DWDDM2_2DDI_HT_CACHESESSION` | 同上 |

- `sizeof(void*)` 在 ARM64 与 x64 为 8，x86 为 4。
- 本地句柄只存立即上下文对象的指针，每一项只有一个指针的大小。`CheckDeferredContextHandleSizes` 第一次（`pHandleSizes` 为空）只报个数 20，第二次报全 20 项；`CalcDeferredContextHandleSize` 对类型 0～19 回答 `sizeof(void*)`，表外类型返回 0 并写原因。
- 类型 13～19 在旧的头版本里条件编译掉；本驱动按 2.6 档的头一律按 20 项报。

## 开关

| 来源 | 命中条件 | 日志里的来源 |
|---|---|---|
| 环境变量 `RK_UMD_THREADING` | 值恰好是 `0`（一个字符） | `env RK_UMD_THREADING=0` |
| 固定路径的关闭文件 | `C:\rock5t\rk_umd_threading_off.txt` 存在且不是目录 | `file C:\rock5t\rk_umd_threading_off.txt` |
| DLL 同目录的关闭文件 | 与 DLL 同目录的 `rk_umd_threading_off.txt` 存在且不是目录 | `file <DLL 所在目录>\rk_umd_threading_off.txt` |

- 优先次序：环境变量先于固定路径的文件，固定路径的文件先于 DLL 同目录的文件。日志写第一处命中的来源；任一命中都把开关拨到关闭。
- 三处都没有命中时缺省打开。环境变量设成 `0` 以外的值按没有设处理，不悄悄改变功能。
- 每次询问都重新读三处来源，不缓存取值；每进程只在第一次判定时写一行日志。取能力与建设备各调一次判定，两次的来源一致时取值一致。
- 开关关闭后的行为：能力返回 0；建设备不装加锁的转发，运行时的表里直接是原实现；13 个延迟上下文与命令列表槽位保留拒绝桩，日志原文与没有这套能力时相同。

## 日志行

### 开关与能力

| 场景 | 日志 |
|---|---|
| 第一次判定开关（`DeviceLock.cpp`） | `threading switch: ON\|off (<来源>, read at <调用点>): <说明>`；关闭时来源写 `env RK_UMD_THREADING=0`、`file <路径>` 或 `default (no RK_UMD_THREADING=0, <固定路径> or <文件名> next to the dll)` |
| 第一次回答能力类型 128（`Device.cpp`） | `D3D11DDICAPS_THREADING: 0x5 (switch ON, source <来源>, read at D3D11DDICAPS_THREADING): the immediate context table carries the deferred-context and command list implementations`；关闭时能力字为 `0x0`，说明写 `the slots keep the rejection stubs and the runtime serializes calls and emulates command lists itself` |
| 每次 `GetCaps` 写入类型 128 | `GetCaps: D3D11.1 caps type=128 words=1 w0=0x5 w1=0x0`；关闭时 `w0=0x0` |

### 设备锁

| 场景 | 日志 |
|---|---|
| 装了转发 | `d3d10umd_device_locks_install: device lock installed (device=<地址> Interface=<接口值>) with threading switch on and no single-threaded flag; the immediate context entry points take the lock, CalcPrivate/Check and DestroyDevice do not; amortized processing callback available` |
| 没装转发 | `d3d10umd_device_locks_install: device lock not installed (device=<地址> Interface=<接口值> Flags=<Flags>, threading switch on\|off, single-threaded flag set\|clear); the runtime table keeps the plain implementations` |
| 接口档没有对应的表 | `d3d10umd_device_locks_install: no device funcs table for device=<地址> Interface=<接口值>; the device lock is not installed` |

### 拒绝桩（能力返回 0 时）

| 入口 | 日志原文 |
|---|---|
| `CommandListExecute` | `CommandListExecute #<n>: no-op hCommandList=<地址> (command lists not reported, D3D11DDICAPS_THREADING=0)` |
| `CreateDeferredContext` | `CreateDeferredContext #<n>: REJECT (deferred contexts not reported, D3D11DDICAPS_THREADING=0, runtime emulates them)` |
| `CreateCommandList` | `CreateCommandList #<n>: REJECT (command lists not reported, D3D11DDICAPS_THREADING=0, runtime emulates them)` |
| `AbandonCommandList` | `AbandonCommandList #<n>: no-op (command lists not reported, D3D11DDICAPS_THREADING=0)` |
| `DestroyCommandList`、`RecycleCommandList` | `<入口> #<n>: no-op hCommandList=<地址> (command lists not reported)` |
| `RecycleCreateCommandList` | `RecycleCreateCommandList #<n>: REJECT (command lists not reported, D3D11DDICAPS_THREADING=0)` |
| `RecycleCreateDeferredContext` | `RecycleCreateDeferredContext #<n>: REJECT (deferred contexts not reported, D3D11DDICAPS_THREADING=0)` |
| `CheckDeferredContextHandleSizes` | `CheckDeferredContextHandleSizes #<n>: no-op *pHSizes=<个数> (deferred contexts not reported, D3D11DDICAPS_THREADING=0)` |
| `CalcPrivateDeferredContextSize` | `CalcPrivateDeferredContextSize #<n>: stub size <sizeof(void*)> B, creation will be rejected (deferred contexts not reported, D3D11DDICAPS_THREADING=0)` |
| `CalcPrivateCommandListSize` | `CalcPrivateCommandListSize #<n>: stub size <sizeof(void*)> B, creation will be rejected (command lists not reported, D3D11DDICAPS_THREADING=0)` |
| `CalcDeferredContextHandleSize` | `CalcDeferredContextHandleSize #<n>: stub size <sizeof(void*)> B, creation will be rejected (deferred contexts not reported, type=<类型号> handle=<地址>)` |

- `#<n>` 是该入口自己的限频计数器：前 3 次全打，之后按详细开关每 60 或每 1024 次一行。

### 延迟上下文与命令列表（能力上报之后）

| 场景 | 日志 |
|---|---|
| 建延迟上下文 | `DcCreateDeferredContext: context=<地址> Interface=<接口值> state=recording, table filled` |
| 建延迟上下文失败 | `DcCreateDeferredContext: REJECT (device=<地址> args=<地址> context=<地址>, reason=missing device, arguments or private storage)` |
| 回收重建 | `<入口>: context=<地址> state <原状态> -> recording, <n> recorded records dropped, table refilled`；`<入口>` 是 `DcRecycleCreateDeferredContext`（立即上下文的表）或 `DcTableRecycleCreateDeferredContext`（延迟上下文的表） |
| 延迟上下文的表里的回收重建缺参数 | `DcTableRecycleCreateDeferredContext: REJECT (hDevice=<地址> args=<地址> context=<地址> device=<地址>, reason=missing arguments, private storage, or the context was destroyed and has no immediate context)`，返回 `E_OUTOFMEMORY` |
| 放弃 | `d3d10umd deferred context record <地址>: member=pfnAbandonCommandList (#<n>): context=<地址>: <n> recorded records dropped, state <原状态> -> recording (ok); recording continues from an empty stream` |
| 销毁延迟上下文 | `d3d10umd deferred context record <地址>: member=pfnDestroyDevice (#<n>): context=<地址> state=<状态>: destroying, <n> recorded records dropped` |
| 设备级两项照收 | `d3d10umd deferred context <地址>: member=pfnSetShaderCacheSession (#<n>): accepted on a deferred context; nothing to do`（`pfnRelocateDeviceFuncs` 同） |
| 句柄大小两次轮询 | `DcCheckDeferredContextHandleSizes: device=<地址> count poll: 20 handle types` 与 `… array poll: filled 20 handle types` |
| 句柄类型越界 | `DcCalcDeferredContextHandleSize: REJECT (device=<地址> type=<类型号> handle=<地址>, reason=unknown deferred-context handle type); answer 0` |
| 延迟上下文表的桩与拒绝 | `d3d10umd deferred context <地址>: member=<成员> (#<n>): <原因>` |
| 延迟上下文的录制、命令列表与 `Map` | `d3d10umd deferred context record <地址>: member=<成员> (#<n>): <原因>` |

- `MapInfo` 失败时，日志是 `resource=<句柄> subresource=<号> map=<类型>: <原因>`，没有 `dynamic` 与 `has-previous-slice`。原因取 `the resource can not be mapped on a deferred context`、`the resource has no immediate-context pipe object`、`the deferred context has no device screen`、`the screen can not report subresource strides`、`the subresource is out of range`、`the screen did not report usable strides` 之一。
- `DcMapRule` 拒绝时，日志是 `resource=<句柄> subresource=<号> map=<类型> dynamic=<0|1> has-previous-slice=<0|1>: <原因>`。原因取 `not-dynamic`、`map-type`、`no-overwrite-before-discard` 之一。
- 建立本地句柄时找不到对象：`local handle or immediate-context object is missing (local region or hRT handle is NULL)`。
- 视图的依赖句柄不是本上下文的本地资源：`dependency handle region=<地址> object=<地址> is not a local resource handle created by this deferred context`。
- 命令列表的句柄查不到：`hCommandList=<地址> is not a command list created on this immediate context (<n> registered); executed as an empty list`。
- 立即上下文的执行入口（`CommandList.cpp`）：`ImmediateCommandListExecute: REJECT (device=<地址> command list=<地址>, reason=this device has no original function table copy (…)); nothing is executed`；`… reason=hDevice has no device`；`… reason=D3D10 devices and interfaces before 11.1 do not create command lists`。

## 错误码

| 名称 | 值 | 出现处 |
|---|---|---|
| `E_INVALIDARG` | `0x80070057` | 延迟上下文表的 10 项设备级原因桩（`pfnRelocateDeviceFuncs` 与 `pfnSetShaderCacheSession` 照收，不报）；延迟上下文上被拒绝的 `Map` |
| `E_NOTIMPL` | `0x80004001` | 录制类的占位（录制入口全部接入之后正常不出现） |
| `E_OUTOFMEMORY` | `0x8007000E` | 建延迟上下文、建命令列表、回收重建、`Map` 切片分配失败 |
| `D3DDDIERR_DEVICEREMOVED` | `0x88760870` | 命令列表入口允许上报的另一码；本驱动没有设备移除的来源，不报 |

- `CreateDeferredContext`、`CreateCommandList`、`CommandListExecute` 只允许 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`。其它码被运行时当作致命错误，因此句柄查不到、记录长度不认识时只写日志，按空列表继续，不报错。
- `RecycleCreateCommandList` 与 `RecycleCreateDeferredContext` 的不足经返回值报 `E_OUTOFMEMORY`，不走上一条的限制。
- 延迟上下文与命令列表的错误经本上下文自己的 `pfnSetErrorCb` 与 `hRTCoreLayer`；建上下文失败时还没有延迟上下文，报的是立即上下文的回调。
