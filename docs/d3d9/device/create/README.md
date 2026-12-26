---
id: D9-DEV-CREAT
title: 设备创建与函数表
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9HeapCheck.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9HeapCheck.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9DdiResult.h
  - mesa:src/gallium/targets/d3d10umd/d3d10_gdi.c
  - mesa:src/gallium/targets/d3d10umd/d3d10_panfrost.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9HeapCheck_test.cpp
---
# 设备创建与函数表

D3D9 运行时建硬件设备时调 `pfnCreateDevice`（适配器函数表的第二项 [SDK: um/d3dumddi.h:4649-4654]）。本模块把它接到本项目的建屏幕与上下文路径：每设备一块 panfrost 屏，与 D3D10/11 前端同一条路；设备函数表按 `DriverVersion` 出参的值填，报 WDDM1_3 档时旧的拷贝、建资源、Flush、Present 六个入口按运行时的规则留空，其余没有空函数项。

## 建设备的步骤

`D3D9Adapter.cpp` 的 `D3D9CreateDevice` 按下面的顺序做；任一步失败都不向运行时返回设备，每一步失败都写一行关键日志（入参不全时是 `CreateDevice: REJECT reason=null-adapter|null-args|null-device-funcs …`）：

1. **版本门槛**：运行时要提供设备回调表（`D3DDDIARG_CREATEDEVICE.pCallbacks`），且 `Version` 不低于 0x6001（WDDM2_1_2 档）。门槛判定在 `D3D9FuncTable.h` 的 `ScreenCallbacksAccepted`。不过门槛时返回 `E_FAIL`，日志行包含对象与取值：`CreateDevice: REJECT Version=0x… pCallbacks=… (screen path reads runtime callbacks up to WDDM2_1_2, accept 0x6001-0x11000)`。开发板实测：运行时送 0x11000，门槛通过。
2. **收回调表副本**：把运行时回调表的开头若干个函数指针拷进设备（`D3D9Device::rt_callbacks`），项数按运行时报的 `Version` 定（`D3D9FuncTable.h` 的 `RtCallbackCopyCount`）：
   - 不低于 0x7000（WDDM2_2_1 档）时拷 62 项，到硬件队列一块的 `pfnSubmitSignalSyncObjectsToHwQueueCb` 为止 [SDK: shared/d3dukmdt.h:104；um/d3dumddi.h 的 `D3DDDI_DEVICECALLBACKS`]。系统打开硬件调度时，回调传输（`pan_wddm_xport_d3dddi.c`）要用其中的建队列与提交回调建硬件队列；拿不到这几项时它按未打开处理，建不带 `HwQueueSupported` 的上下文；硬件调度打开时这样的上下文建不成，运行时的 `pfnCreateContextVirtualCb` 回 `E_FAIL`，`CreateDeviceEx` 回 `D3DERR_NOTAVAILABLE`（开发板实测）。
   - 低于 0x7000 时拷 53 项，到 WDDM2_1_2 块的 `pfnReclaimAllocations3Cb` 为止，是回调传输建屏必需的前缀；版本达到 WDDM2_1_2 的运行时才有这些槽位 [SDK: shared/d3dukmdt.h:99]。
   - 副本按回调传输誊写的整张前缀开（64 项），拷之前清零：没拷的槽位是 0，传输读到 0 就按回调缺项处理，不会读到副本以外的内存。三个项数与传输誊写表的成员序号由两边的 `static_assert` 对齐。

   用函数指针数组而不是 WDK 结构收，是因为本驱动按编译档（WDDM1_3 档）编 D3D9 头，`D3DDDI_DEVICECALLBACKS` 声明到 WDDM1_3 段（29 项 [SDK: um/d3dumddi.h:4499-4532]），收不下前缀；成员全是函数指针，数组与结构的前缀布局相同。先收副本再建屏，是因为传输把传入指针记到拆屏为止，运行时的表活多久没有文档。运行时给的表按它自己的编译档分配，不随本驱动的 `DriverVersion` 出参裁剪（开发板实测：`DriverVersion=0x2003` 时 53 项前缀照样有值）。
3. **建屏**：调 `d3d10_create_device_screen`（target 层的每设备建屏入口）。编入 panfrost 时缺省建 panfrost 屏（`RK_D3D10_SW=1` 切软件屏），回调传输经 D3D9 运行时传入的同一份适配器与设备回调访问内核。建屏失败时返回 `E_FAIL`，日志行写运行时句柄：`CreateDevice: d3d10_create_device_screen failed hRTAdapter=… hRTDevice=…`。
4. **建上下文**：`screen->context_create`。失败时返回 `E_OUTOFMEMORY`（该入口只以 NULL 表示失败），并拆掉已建的屏。
5. **填设备函数表**（见下节），按运行时的整表规则自查，向运行时返回 `D3D9Device *`。前 3 次成功各写一行 `CreateDevice #n: ok device=… screen=… pipe=… DriverVersion=0x4002 runtime Version=0x… funcs: VolBlt/BufBlt/TexBlt/CreateResource/Flush/Present=000000 (1 = set) runtime-rule=ok (0x00)`；自查违规时每次都写，`runtime-rule=` 是违规的第一条规则名。

## 运行时对函数表的整表校验

`pfnCreateDevice` 回 `S_OK` 之后，d3d9.dll 按驱动在 `OpenAdapter` 报的 `DriverVersion` 查函数表，不合规就当驱动建设备失败：调 `pfnDestroyDevice` 销毁设备，`CreateDevice`/`CreateDeviceEx` 回 `D3DERR_NOTAVAILABLE`（0x8876086a），中间不再调任何设备入口，也不告诉驱动原因。规则取自电脑上 x64 `d3d9.dll` 10.0.26100.9549 建设备函数的反汇编，每条违规对应一个调试串 `UMD did not provide non-null pfnX1, and null pfnX.`；同版本的 x86 `d3d9.dll` 里也有这六个调试串。开发板上的是 10.0.26100.9444（`System32`，ARM64X，ARM64 与 x64 进程都用它）与 10.0.26100.8972（`SysWOW64`，x86 进程用），没有核对；两者同属 10.0.26100，按规则相同处理 [推断]。板上怎么确认见[设备创建排障](troubleshooting.md)。规则：

| 条件 | 要求 |
|---|---|
| `DriverVersion` >= 0x4002（WDDM1_3） | `pfnBufBlt`、`pfnTexBlt`、`pfnVolBlt`、`pfnCreateResource` 为空，`pfnBufBlt1`、`pfnTexBlt1`、`pfnVolBlt1`、`pfnCreateResource2` 非空 |
| 同上，且函数表带全 WDDM1_3 块（`pfnFlush1`、`pfnCheckCounterInfo`、`pfnCheckCounter`、`pfnUpdateSubresourceUP`、`pfnPresent1` 非空，0x4001 之上还要 `pfnSetMarker`、`pfnSetMarkerMode` 非空） | `pfnFlush`、`pfnPresent` 为空，`pfnFlush1`、`pfnPresent1` 非空 |
| `DriverVersion` >= 0x6001（WDDM2_1_2） | `pfnAcquireResource`、`pfnReleaseResource` 非空（本前端报不到这一档） |

- 电脑上实测：在运行时与 NVIDIA 的用户态驱动之间截调用，NVIDIA 的表本来合规（六个旧入口全空），只把 `pfnBufBlt` 置成非空，`CreateDeviceEx` 就回 0x8876086a。
- 开发板上实测：本驱动的表六个旧入口都非空时，用户态日志（`D3D10UMD_D3D9_TRACE=1`）最后两行是 `d3d9ddi: CreateDevice …` 与 `panfrost screen ok`，之后没有任何入口调用，`CreateDeviceEx` 回 0x8876086a。
- 本驱动的做法：`D3D9FillDeviceFuncs` 按适配器存下的 `DriverVersion` 填表，0x4002 起六个旧入口留空；`pfnVolBlt1`、`pfnBufBlt1`、`pfnTexBlt1` 拷出与旧结构相同的前缀转调旧实现（`CopyFlags` 的 `NO_OVERWRITE`、`DISCARD` 是可省同步或可丢旧内容的提示 [SDK: um/d3dumddi.h:2016-2020]，按普通拷贝做，第一次见到非 0 写一行 `d3d9ddi: VolBlt1 CopyFlags=…`），`pfnCreateResource2`、`pfnFlush1`、`pfnPresent1` 本来就有实现。退回 Win7 档（`RK_UMD_D3D9_WIN7=1`，`DriverVersion=0x2003`）时运行时不查这几条，照旧填旧入口。
- 规则在纯逻辑头 `D3D9FuncTable.h` 的 `RuntimeFuncsViolations`，单测第 5 组输入 NVIDIA 的表（电脑实测）、一项置非空后的表、旧入口全填的表（开发板实测）与缺省的表。
- 前 3 次 `pfnDestroyDevice` 各写一行 `DestroyDevice #n: device=…`。`CreateDevice #n: ok` 之后紧跟这一行、中间没有别的入口，是运行时建完设备又拒收，不是程序正常退出。

## 诊断日志与开关

建设备从头到尾，本驱动每一个返回点都写一行关键行（缺省就写，不用开关）：

| 行 | 什么时候写 |
|---|---|
| `OpenAdapter: d3d9 log switches: trace=0\|1 … verbose=0\|1 … heapcheck=0\|1 …` | 每个进程第一次放行适配器时，写三个开关的现值 |
| `OpenAdapter: REJECT reason=null-args\|null-adapter-funcs …` | `OpenAdapter` 入参不全 |
| `CreateDevice: REJECT reason=null-adapter\|null-args\|null-device-funcs …` | `pfnCreateDevice` 入参不全 |
| `CreateDevice: device alloc failed bytes=…` | 设备对象分配失败 |
| `CreateDevice: REJECT Version=0x… pCallbacks=…` | 版本门槛不过 |
| `CreateDevice: d3d10_create_device_screen failed hRTAdapter=… hRTDevice=…` | 建屏失败（前一行是 target 层的 `panfrost screen failed`） |
| `CreateDevice: context_create failed screen=…` | 建上下文失败 |
| `CreateDevice #n: ok … runtime-rule=…` | 前 3 次交回设备；自查违规时每次都写 |
| `DestroyDevice #n: device=…` | 前 3 次销毁设备 |
| `DDI <入口名> returned hr=0x… owner=d3d9-ddi reason=entry-failed …` | 设备函数表里有实现的入口返回失败码时，按入口第 1、2、4、8……次各写一行；包装在填表时装上，见[设备与状态](../README.md#失败码的记录行) |

`D3D9` 前端的逐入口行（`d3d9ddi: CreateDevice …`、`d3d9ddi: GetCaps …` 一类）只在开关打开时写：

| 开关 | 读法 | 行的种类 |
|---|---|---|
| `D3D10UMD_D3D9_TRACE=1` | 进程环境变量，每行现读 | 关键行（日志上限 1 MiB） |
| `RK_UMD_VERBOSE=1`，或文件 `C:\rock5t\tmp\rk_umd_verbose.txt` 存在 | 进程内每 5 秒复核一次，对已在运行的进程也生效 | 详细行（日志上限 64 MiB） |
| `RK_UMD_HEAPCHECK=1` | 进程环境变量，适配器创建时读一次（缺省关） | 每个 D3D9 设备 DDI 的入口与出口各校验一次进程堆；第一次失败写一行 X1 日志后 `abort()` |

- 日志头第二行 `=== log mode: key lines only, … (verbose: file … or RK_UMD_VERBOSE=1, …)` 只写缺省口径与开关的名字。详细开关打开时日志里另有一行 `=== log mode: verbose ON`。
- 排障步骤见[设备创建排障](troubleshooting.md)。

### 进程堆校验（`RK_UMD_HEAPCHECK=1`）

堆损坏的崩溃点在系统发现块头被改的地方，写坏堆的代码不在栈上。这个开关把校验放到每个 D3D9 设备 DDI 的调用前后，把范围缩到一次调用：

- 开关缺省关。关着时 `D3D9FillDeviceFuncs` 照旧填原函数，不产生额外调用，也不做任何堆校验；只在 `OpenAdapter` 第一次放行适配器时读一次环境变量，值恰为 `1` 才打开，并写进上面那行 `heapcheck=0|1`。
- 打开时给设备函数表里全部非保留成员装一层包装：表按编译档（WDDM1_3，0x4002）有 140 项，`pfnReserved1` 是运行时的保留槽（不是函数，恒 NULL），其余 139 项（有实现的入口与未实现桩）都装。有实现的入口外面另有失败码包装（缺省就装，见上表），套在堆校验包装外面。包装在调用实现前（入口）与返回后（出口）各做一次 `HeapValidate(GetProcessHeap(), 0, NULL)`；出口用作用域守卫，实现里提前 `return` 也一定执行。
- 第一次校验失败写一行关键行，随后 `abort()`，由 `Debug.cpp` 的 SIGABRT 钩子把 48 帧栈写进同一份 X1 日志。行格式：

  ```
  === d3d10umd heapcheck: FAILED ddi=<成员名> call#<n> (<entry|exit>) HeapValidate FALSE; last passed ddi=<成员名> call#<n> (<entry|exit>); aborting
  ```

  `ddi` 与 `call#` 是本次调用（调用序号按入口递增，入口与出口同号）；`last passed` 是上一次校验通过的检查。出口失败时它通常是同一次调用的入口，说明写坏堆的就是这次实现；入口失败时它是上一次调用的出口，元凶在两者之间。没有通过的检查时写 `no check has passed yet`。同一进程只写第一次失败。
- 开关的操作是查堆损坏用，不用于正常运行：每次 DDI 调用两次 `HeapValidate`，x86 示例会明显变慢，板上没有量过它的开销。行的读法与后续取数见[实际程序的测试](../../testing/apps/testing.md#包-3001107944-的三项-c0000374)。


## 设备函数表

设备函数表 `D3DDDI_DEVICEFUNCS` 在本驱动按编译档（WDDM1_3，0x4002）布局可见 140 个成员：基础段 99 + WIN7 块 22 + WIN8 块 10 + WDDM1_3 块 7（含保留槽）+ WDDM1_3 MP 块 2 [SDK: um/d3dumddi.h:3240-3397]。档的决定与关闭开关见[入口与接口版本](../../loading/open-adapter/README.md)（`D9-LOAD-OPEN`）。处置表里每个成员是下面三种之一；报 WDDM1_3 档时填完再把 `pfnVolBlt`、`pfnBufBlt`、`pfnTexBlt`、`pfnCreateResource`、`pfnFlush`、`pfnPresent` 置空（见上一节）：

| 处置 | 项数 | 行为 |
|---|---|---|
| 有实现 | 129 | 正常入口（其中 DrawRectPatch、DrawTriPatch 与 CheckCounter 一族 6 个是手写桩形态：签名盖不进桩宏，行为与未实现桩相同；另外 36 个是让出、收回、`CreateResource2`、`Present1`、`Flush1`、转调旧拷贝入口的 `VolBlt1`、`BufBlt1`、`TexBlt1`、DXVA2 解码的 7 项、视频处理的 6 项、DXVA-HD 的 7 项，以及直接翻转询问、叠加核对、叠加呈现、呈现时长、丢弃、系统内存上传、单色卷积核与按位合成这 8 项（后四项的判定次序、收下不做的理由与返回码见[可选资源入口](../../resources/optional/README.md)）；`Rename` 已换成空操作实现，见[设备与状态](../README.md#rename)） |
| 未实现桩 | 10 | 第一次被调记一行函数名（`WARNING: d3d9ddi: unsupported <成员名> -> E_NOTIMPL`），之后同一成员只计数不再记，恒返回 `E_NOTIMPL` |
| 保留槽 | 1 | `pfnReserved1` 是运行时的 `void*` 保留槽 [SDK: um/d3dumddi.h:3378]，不是函数入口，恒 NULL，运行时不调它 |

- 未实现的成员集中在：视频（扩展设备的 3 项；DXVA2 解码的 7 项已由[解码设备与帧](../../../video/dxva2/decode/design.md)接上有实现，视频处理的 6 项与 DXVA-HD 的 7 项已由[视频处理设备与绘制](../../../video/dxva2/video-process/design.md)接上有实现）、叠加层、状态块（`StateSet`：运行时只在纯设备下调用它，本驱动报着色器 3.0，运行时用固定功能转换器、纯设备关闭，状态块由运行时自己保存与重放，见[渲染与采样状态](../state/README.md#状态块)）。认证通道与加解密的十三个入口已有实现：能力报“没有”，建认证通道与加密会话失败，问答表与原因行见[用户态内容保护能力](../../../display/protected/umd-caps/README.md)（`DSP-PROT-UCAPS`）。WIN8 块的十项都有实现；WDDM1_3 块剩下的只有 4 个手写桩（`pfnCheckCounterInfo`、`pfnCheckCounter`、`pfnSetMarker`、`pfnSetMarkerMode`）。`Rename` 不在其中：它已换成空操作实现。
- WIN7 档之上各块加的设备函数与处置：

  | 块 | 新增成员 | 处置 |
  |---|---|---|
  | WIN8（0x3004 起）[SDK: um/d3dumddi.h:3365-3375] | `pfnVolBlt1`、`pfnBufBlt1`、`pfnTexBlt1`、`pfnDiscard`、`pfnOfferResources`、`pfnReclaimResources`、`pfnCheckDirectFlipSupport`、`pfnCreateResource2`、`pfnCheckMultiPlaneOverlaySupport`、`pfnPresentMultiPlaneOverlay` | 十项都有实现：让出、收回、`CreateResource2`、丢弃（`Discard`）、直接翻转询问、叠加核对与叠加呈现；`VolBlt1`、`BufBlt1`、`TexBlt1` 转调旧拷贝入口 |
  | WDDM1_3 M1（0x4002 起）[SDK: um/d3dumddi.h:3377-3384] | `pfnReserved1`（保留槽）、`pfnFlush1`、`pfnCheckCounterInfo`、`pfnCheckCounter`、`pfnUpdateSubresourceUP`、`pfnPresent1`、`pfnCheckPresentDurationSupport` | `pfnReserved1` 恒 NULL；`pfnCheckCounterInfo`/`pfnCheckCounter` 手写桩；`pfnPresent1`/`pfnFlush1` 有实现（交帧与冲批见[窗口呈现](../../present/windowed/README.md)）；`pfnUpdateSubresourceUP` 有实现（系统内存上传见[可选资源入口](../../resources/optional/README.md)）；`pfnCheckPresentDurationSupport` 有实现（呈现时长见[直接翻转、叠加与呈现时长](../../present/mpo/README.md)） |
  | WDDM1_3 MP [SDK: um/d3dumddi.h:3386-3388] | `pfnSetMarker`、`pfnSetMarkerMode` | 手写桩（单参 / 三参） |

  `pfnPresent1` 收 CONST 版入参（WDDM2_1_4 起签名改非 CONST，本档不到）[SDK: um/d3dumddi.h:3213-3218]。
- 成员与处置的清单在 `D3D9FuncTable.h` 的处置表（纯逻辑，WIN8 与 WDDM1_3 块按编译档宏 `D3D9_UMD_COMPILED_VERSION` 展开；旧档 0x2003 编译时缩回 121 项）。`D3D9State.cpp` 用同一张表生成桩并填表：表的项数用 `static_assert` 对齐 SDK 结构的成员数（结构全是函数指针，成员数等于大小除以指针宽）。表里缺了哪个成员，编译就过不去——两层一起保证没有空函数项。
- 判定（记一次后计数、门槛、前缀长度）与处置表的核对在单测 `D3D9FuncTable_test.cpp`：140 项逐项核对处置与名字唯一性（总数对齐盖不住名字重复），"记一次后计数"按第一次记、之后只计数核对，门槛按 SDK 头的实际档位值核对，新档新成员的入参矩阵逐值输入（Flush1 的 `D3DDDI_FLUSH_FLAGS`、让出收回的 `D3DDDI_COPY_FLAGS` 与 `D3DDDI_OFFER_PRIORITY`、`CreateResource2` 的 `D3DDDI_RESOURCEFLAGS2` 位值、`Present1` 的源数组形态）——板上没实收过这些入口的调用，按 SDK 逐值并注明，上板后回填。让出、收回与 `CreateResource2` 的逐值语义另在 `D3D9Offer_test.cpp`，`Present1` 与 `Flush1` 的逐值判定另在 `D3D9Present_test.cpp`。

## 能力应答随档的变化

编译档升到 WDDM1_3 后，`D3DDDICAPS_TYPE` 枚举编进 45～51（架构信息、着色器最小精度、多平面叠加、简单实例化、标记 [SDK: um/d3dumddi.h:2133-2143]）。运行时按高档建设备时可能查询这些类型。类型 47（每源叠加能力）与 49（叠加能力组）由[直接翻转、叠加与呈现时长](../../present/mpo/README.md)回答；类型 48 是系统保留的类型，写一行原因后回 `E_NOTIMPL`；45、46、50、51（架构信息、着色器最小精度、简单实例化、标记能力）仍由 `D3D9GetCaps` 的 default 分支回 `E_NOTIMPL` 并按类型记一次原因（`GetCaps: unsupported type=… -> E_NOTIMPL`）。最后四类运行时是否接受这个回答，开发板上没有核对。

## 拆设备

`D3D9State.cpp` 的 `D3D9DestroyDevice` 反序拆：先销毁 gallium 上下文，再 `d3d10_destroy_device_screen` 拆屏（panfrost 屏凭建屏时存下的 cookie 进入对应的收尾），最后释放设备对象。资源与分配归运行时，这里不代拆。

## 换显示模式

`pfnSetDisplayMode` 先核对新主表面（资源带 `Flags.Primary`、子资源有 KMT 分配句柄、格式是 21 或 22），再把主分配的内核句柄填进 `D3DDDICB_SETDISPLAYMODE.hPrimaryAllocation`，`PrivateDriverFormatAttribute` 填 0，调运行时回调 `pfnSetDisplayModeCb`。成功后记下当前扫描主表面并记换模式日志；失败写资源、子资源、分配句柄、格式、宽高与返回码。新主表面由运行时在调它之前用 `CreateResource` 按新模式建好；私有格式属性的转换未实现。细节见[全屏独占与换模式](../../present/fullscreen/README.md)（`D9-PRES-FULL`）。

## 测试

单测 `D3D9FuncTable_test.cpp`（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）五组：

- 处置表：140 项逐项核对处置只取 REAL、NOTIMPL、RESERVED 三值，成员名两两不同，并按 SDK 结构的顺序抽查首尾与分段界碑；旧档 0x2003 编译时缩回 121 项，未实现桩的期望值随档分支。
- 记一次后计数：同一槽位连续输入 3 次，第一次要写日志、之后只计数，槽位之间互不影响。
- 建屏回调门槛：`ScreenCallbacksAccepted` 输入 0x11000、0x6001、0x6000、0x5002、0x2003 与 0；回调前缀长度 `RT_CALLBACK_COUNT` 核对 53。
- 回调副本项数：`RtCallbackCopyCount` 输入 0x11000 与 0x7000 得 62，0x6002 与 0x6001 得 53；副本容量 64 不小于 62。
- 新档入参矩阵：Flush1 的 `D3DDDI_FLUSH_FLAGS`、让出收回的 `D3DDDI_COPY_FLAGS` 与 `D3DDDI_OFFER_PRIORITY`、CreateResource2 的 `D3DDDI_RESOURCEFLAGS2` 位值、Present1 的源数组形态逐值输入；板上未实收这些入口，按 SDK 值。
- 运行时整表校验：`RuntimeFuncsViolations` 输入电脑实测的 NVIDIA 表（DriverVersion 0x11000，运行时接受；只把 `pfnBufBlt` 改成非空则判 `BufBlt-must-be-null-BufBlt1-set`）、开发板上那一版的表（0x4002，判六条违规）、现在按处置表填并留空旧入口的表，以及各档 `DriverVersion`（0x2003、0x4000、0x4001、0x4002、0x11000）；退回 Win7 档（0x2003）不查。

堆校验开关的单测是 `D3D9HeapCheck_test.cpp`（同一目录，注册在同一条件）：在私有堆上真做一次前向越界写，覆盖入口已损坏、出口损坏（写坏堆的就是这次调用）、正常调用不误报、开关关时不校验、失败只写一次、开关只认 `RK_UMD_HEAPCHECK=1`，以及填表覆盖（开关打开时 140 项里除 `pfnReserved1` 的 139 项都装包装，关着时为 0）。入口已损坏的用例在两次调用之间越界写，下一次调用的入口检查报出它；出口损坏的用例在实现里越界写，这次调用的出口检查报出 DDI 名、序号与阶段。同一文件另有失败码包装的两例：包装本身的计数与限频，以及经真实填表的入口在堆校验关与开两种情况下各报一行（见[设备与状态](../README.md#失败码的记录行)）。

开发板测试：`d3d9probe -clear` 建设备，判 `RESULT … fail=0`，用户态日志有 `panfrost screen ok` 与 `CreateDevice #n: ok … runtime-rule=ok`，中间没有 `DestroyDevice`。运行时整表规则的确认：电脑上把 NVIDIA 表的一项置成非空复现 `0x8876086a`；开发板上本驱动的六个旧入口都非空时同样复现，用户态日志停在 `CreateDevice` 与 `panfrost screen ok` 之后。退回 Win7 档（`RK_UMD_D3D9_WIN7=1`）时运行时不查这几条，可作对照。

开发板切片：`D9-DEV-CREAT:trackmania`（`board-checks.psd1`）判 TrackMania 第一帧后退出这一现象的两件读数——第 15 秒窗口采样里游戏窗口还在、本进程到内核的呈现次数大于 1；驱动日志（适配器放行、建屏、建设备、设备销毁时的 `d3d9 exit trace:` 与失败码记录行）与窗口列表只记录。判读次序见[设备与状态](../README.md#上板判据)。

以上按当前实现的 140 项函数表统计。

## 代码位置

| 内容 | 位置 |
|---|---|
| 编译档宏、回调前缀长度、处置表、"记一次后计数"判定、新档入参矩阵 | `src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h`（纯逻辑） |
| 建设备（门槛、收副本、建屏、建上下文）、能力应答 | 同目录 `D3D9Adapter.cpp` 的 `D3D9CreateDevice`、`D3D9GetCaps` |
| 日志与堆校验开关的读取点、开关行 | 同目录 `D3D9Adapter.cpp` 的 `D3D9LogSwitchesOnce` |
| 函数表生成与填表、手写桩、拆设备、换显示模式、入参矩阵的 `static_assert` 对齐、堆校验包装与 DDI 名数组 | 同目录 `D3D9State.cpp` |
| 堆校验的开关、包装模板、入口/出口校验与失败行 | 同目录 `D3D9HeapCheck.h`、`D3D9HeapCheck.cpp` |
| 失败码包装（按函数指针类型推参数的模板、每入口原子计数、报告钩子） | 同目录 `D3D9DdiResult.h`；报告去处 `D3D9State.cpp` 的 `D3D9ReportDdiFailure` |
| 屏的建与拆（panfrost 与软件屏的分派） | `src/gallium/targets/d3d10umd/d3d10_gdi.c`、`d3d10_panfrost.c` |
| 单测 | 同目录 `D3D9FuncTable_test.cpp`、`D3D9HeapCheck_test.cpp` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D9-LOAD`）
被依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[着色器翻译](../../shaders/README.md)（`D9-SHD`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [troubleshooting.md](troubleshooting.md) | 建设备失败的现象、原因与查法；D3D9 的 0 号适配器怎样随显示归属变；受持久状态影响的步骤 |
| [board-checks.psd1](board-checks.psd1) | 开发板判据的切片（`trackmania`）：TrackMania 第 15 秒仍在出窗口、呈现次数大于 1；由 `tools\ci\board-run.ps1` 读取 |

## 术语

| 术语 | 定义 |
|---|---|
| 处置表 | 函数表每个成员记一行"有实现""未实现桩"或"保留槽"的清单 |
| 编译档 | D3D9 文件编 `d3dumddi.h` 用的档（`D3D9Private.h` 定为 WDDM1_3），决定本驱动看到的结构布局与函数表成员数 |
| 手写桩 | 签名盖不进两参桩宏（返回类型、参数个数不同）而按桩行为手写的未实现入口 |
| 回调前缀 | 运行时设备回调表开头连续的一段函数指针，回调传输按它访问内核 |
| 桩 | 记一次函数名后只计数、恒返回 `E_NOTIMPL` 的替身函数 |
| cookie | 建屏入口提供的标记，区分 panfrost 屏与软件屏，拆屏时传入拆屏入口 |

其余术语见[上级文档](../README.md#术语)。
