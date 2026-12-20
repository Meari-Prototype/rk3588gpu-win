---
id: VDP-DRV-SWAP
title: 交换链处理
paths:
  - idd/rk3588idd.cpp
  - idd/idd_swapchain_policy.h
  - idd/test/idd_swapchain_test.cpp
  - idd/test/run.ps1
---
# 交换链处理

本模块接收 IddCx 分配的交换链，循环取帧后立即交还，并决定交换链由谁删除。它不读回帧、不计算 CRC、不保存位图，也不向 HDMI 显示驱动送帧。

## 职责

- 负责：把渲染适配器上的 D3D11 设备交给交换链，循环取帧并交还。
- 负责：交换链由谁删、让取帧线程停下的一方能不能等它退出。
- 不负责：渲染适配器选择、取帧失败计数与停滞看门狗，归 [GPU 重启恢复与失败保护](../recovery/README.md)（`VDP-DRV-RECOV`）。
- 不负责：显示器对象与标识，归 [显示器报告](../monitors/README.md)（`VDP-DRV-MON`）。

## 流程

1. 调用 `IddCxSwapChainSetDevice`，把渲染适配器上的 D3D11 设备交给交换链。
2. 调用 `IddCxSwapChainInSystemMemory` 判断缓冲位置。软件键 `UseSystemBuffer` = 1 且缓冲在系统内存时，采用系统内存路径取帧；否则采用表面路径。这个函数与系统内存取帧都是 IddCx 1.5 起的函数，本驱动的最低版本是 1.4：调用前照 IddCx.h 内联包装的写法用 `IDD_IS_FUNCTION_AVAILABLE` 判断，不可用时写一行 `IN_SYSTEM_MEMORY not queried` 并采用表面路径 [SDK: iddcx/1.10/IddCx.h:4514-4532]。
3. 同一交换链只用一种取帧调用。系统内存取帧失败时记下标记并退出本链，下一条链改用表面路径。
4. 循环取帧。成功时放掉表面引用，调用 `IddCxSwapChainFinishedProcessingFrame` 交还。
5. 返回 `E_PENDING` 时最多等 16 ms 再取帧，期间响应停止请求。
6. 取帧失败时退出循环，线程自己删除交换链，由 Windows 重新分配。被别的一方叫停时按"交换链的拆除"一节决定删不删。

- 每条交换链一个线程，以 `Distribution` 加入 MMCSS。
- 代码在 `idd/rk3588idd.cpp` 的 `SwapChainProcessor`（`Run`、`RunCore`）与 `IndirectMonitorContext`（派链、收回、离开）；删除与等待的判定在 `idd/idd_swapchain_policy.h`。

## 交换链的拆除

交换链句柄只在一段时间里归本驱动。删早了、删晚了或在错的线程里删，宿主进程会停止响应或访问违例。

### IddCx 的约定

下表的"临界区"指 IddCx 显示器对象里的临界区，每台一个。WDK 头文件只写了收回回调表示"交换链不再有效"，没有写持锁与句柄寿命 [SDK: iddcx/1.10/IddCx.h:1015-1031]。表中结论来自开发板转储与日志。

| 调用 | 临界区 | 能不能在里面等取帧线程 | 依据 |
|---|---|---|---|
| 派链回调 `EvtIddCxMonitorAssignSwapChain` | IddCx 在回调期间持有 | 不能：线程删交换链要进同一个临界区 | 开发板实测 |
| `WdfObjectDelete(交换链)` | IddCx 的清理代码进入交换链所属显示器的临界区 | — | 开发板实测 |
| 收回回调 `EvtIddCxMonitorUnassignSwapChain` | 不持有 | 能，而且必须等：回调返回前句柄有效 | 开发板实测 |
| `IddCxMonitorDeparture` | 先在调用线程上同步调收回回调，再进临界区；派链回调占着时等它返回 | 调用前必须等完线程；清理回调里不能等 | 开发板实测 |

- 转储里只有一个被占的临界区，所有者是派链回调线程。删交换链的线程和调 `IddCxMonitorDeparture` 的线程都在等它。
- 这个临界区在 IddCx 的显示器对象里。同一个对象还记着正在离开的那台的句柄，以及派链回调正在派的交换链。
- 删交换链的栈：`WdfObjectDelete` → WUDFx02000 → IddCx 内部两帧 → `RtlEnterCriticalSection`。参数里是同一个显示器对象和交换链对象。
- 收回回调期间，线程删交换链的 `WDF_DELETE before` 与 `after` 在同一毫秒。
- 离开途中的收回回调与 `IddCxMonitorDeparture` 在同一个线程上。它在派链回调持锁期间仍然进出。
- `IddCxMonitorDeparture` 回收这台的交换链，包括离开途中新派、未交给线程的那条，回收前不再调收回回调。线程之后再删，地址上已是释放的内存。
- 本驱动的显示器清理回调在 `IddCxMonitorDeparture` 里运行：第 2 台的离开在清理回调等的线程退出后 3 ms 返回。
- 释放的交换链地址立刻被下一条交换链重用。同一个句柄值在 0.6 秒内先后属于四条交换链。删一个过期句柄，删到的可能是别的显示器新派的交换链。
- IddCx 只在旧交换链被收回或被删除之后才给同一台派新链。开发板日志里没有例外 [推断]。

微软示例 `IddSampleDriver` 的做法与它不覆盖的情形：

- 取帧线程退出时一律删交换链，促使系统重派 [参考: Windows-driver-samples/video/IndirectDisplay/IddSampleDriver/Driver.cpp:360-363]。
- 派链回调先等旧线程退出；建设备失败时在回调里删交换链 [参考: 同一文件:611-626]。
- 收回回调等线程退出，线程在这期间删交换链 [参考: 同一文件:629-633]。
- 示例的显示器不会离开，没有调用 `IddCxMonitorDeparture`。示例因此不覆盖离开途中派链、离开时回收交换链这两种情形 [参考: Windows-driver-samples 下没有 `IddCxMonitorDeparture`]。
- 未查到微软文档对离开时交换链寿命的说明。搜过 `EvtIddCxMonitorUnassignSwapChain`、`EVT_IDD_CX_MONITOR_UNASSIGN_SWAPCHAIN`、`IddCxMonitorDeparture`，范围是工作区内的文档、参考源码与开发板固件仓库，以及 WDK 的 IddCx 1.10 头文件。

### 本驱动的规则

取帧线程停下时，"第一个停止方"决定交换链由谁删。线程退出时与停止方做一次原子比较交换，谁先到谁定，之后不变。

| 第一个停止方 | 停止方等不等线程 | 交换链由谁删 |
|---|---|---|
| 无：线程自己出错退出（SetDevice、取帧、交还失败） | — | 线程删，促使系统重派 |
| 收回回调 | 等 | 线程删，在回调返回之前 |
| 同一台的新派链回调 | 不等，交给设备上下文 | 不删，IddCx 已换链 |
| 对账线程让这台离开（调 `IddCxMonitorDeparture` 之前） | 等 | 不删，`IddCxMonitorDeparture` 回收 |
| 设备离开 D0（`OnD0Exit`，停止方记为 depart） | 等 | 不删，随旧适配器由 IddCx 回收 |
| 显示器对象的清理回调 | 不等，交给设备上下文 | 不删，IddCx 回收 |

- 表的两列是纯函数 `ThreadDeletesSwapChain` 与 `StopperWaits`。
- 离开中的显示器：对账线程决定离开后，这台标为离开中。之后的派链回调不起线程、不删、不建设备，返回 `STATUS_SUCCESS`，交换链留给 `IddCxMonitorDeparture` 回收。
- 派链回调建设备约要 250 ms。这期间开始离开时，装线程那一步在锁内再查一次，不装、不启动，同样返回成功。
- 不返回 `STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN`：这条交换链没有出错，回 ABANDON 会计入渲染失败恢复的放弃次数，见 [GPU 重启恢复与失败保护](../recovery/README.md)。也不返回其它错误码：派链回调返回 ABANDON 以外的错误时，宿主进程被结束（开发板实测）。
- 取帧线程无法启动（`CreateThread` 失败）：写 `RUN not started` 与错误码，派链回调回 `STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN` 让系统重建，不删交换链（回 ABANDON 时交换链不归本驱动）。这次放弃计入渲染失败恢复的放弃次数，连续放弃到上限时按分级状态机处理：Gpu 阶段改用 WARP，已请求 WARP 之后报严重错误。
- 交给设备上下文的线程：每次交接时放掉已经退出的，其余在设备离开 D0 时等；设备上下文析构时再等一次，用于设备未经 D0 退出就被清理的情形。从显示器上取走线程与登记到设备上下文在同一临界区（显示器的线程锁）里完成：D0 退出对每台取过一次线程锁之后，之前交出的线程都已登记、都会被等到。
- 设备停用、移除或睡眠时，D0 退出先停下并等完各台的线程（步骤见[显示器报告的设计](../monitors/design.md)"设备离开 D0 与再进入"），D0 退出返回时这些线程都已退出，显示器的清理回调运行时已没有线程。
- 派链回调不再等旧线程，因此它改写"本驱动的 GPU"的 LUID 时持 `m_PolicyLock`，旧线程可能还在读。

### 删除与停止的顺序

几台一起离开（例如 `Count` 4 → 1）：

1. 对每台要离开的显示器：标为离开中，向它的线程发停止请求（停止方 depart），不等。
2. 逐台等线程退出。线程不删交换链。等之前写 `MONITOR_STOP`，等完写 `MONITOR_DEPART begin`。
3. 调用 `IddCxMonitorDeparture`。IddCx 同步调收回回调，这时没有线程，回调直接返回；然后回收这台的交换链，删显示器对象。
4. 清理回调运行时这台没有线程，什么都不做。

各线程的退出在第 1 步同时开始，不按台数累加等待。

系统收回交换链（收回回调）：

1. 向线程发停止请求（停止方 unassign）。
2. 等线程退出。第一个停止方是 unassign，或线程已先认领删除时，线程在这期间删交换链。
3. 调看门狗的 `OnUnassign`。线程的 `OnSwapChainEnded` 因此总在它前面。

系统派新交换链（派链回调）：

1. 这台在离开：写 `ASSIGN_SWAPCHAIN … ignored`，返回成功。
2. 有旧线程时（正常没有）：发停止请求（停止方 reassign），交给设备上下文，不等。
3. 建设备。在锁内确认这台没在离开，装上新线程并启动。

### 为什么不让线程一律删交换链

如果取帧线程退出时无条件 `WdfObjectDelete(交换链)`，在 `Count` 4 → 1 时会出现两种后果：

| 后果 | 原因 |
|---|---|
| 宿主停止响应，停用设备回 3010 | 第 2 台离开时，清理回调停下离开途中新起的线程 8860。8860 删的句柄已被第 1 台新派的链重用，删掉了它。第 1 台的线程 1944 随后删同一地址，这时它属于派链回调正在派的链；派链回调持锁并等 1944。第 1 台的离开等同一个临界区。 |
| 宿主访问违例，UMDF 重启宿主 | 第 1 台离开途中新起的线程 6076 被清理回调停下。它删的交换链已被 `IddCxMonitorDeparture` 回收，在 `ntdll!RtlpWaitOnCriticalSection` 里访问违例。 |

- 派链回调属于哪一台按转储和先后判断：转储里派链回调持第 1 台的临界区。第 2 台的离开被 21.356 的派链挡住，到它返回才继续 [推断]。
- 单元测试按日志原样重放这两段序列：线程一律删交换链时复现删错两次、互等一次、访问违例一次；本驱动的规则全程没有。

## 日志

- `ASSIGN_SWAPCHAIN`、`SET_DEVICE`、`ACQUIRE_PATH`、`SURFACE`：交换链建立和第一帧的形状。`ASSIGN_SWAPCHAIN … (enter)` 带 `slot=` 与 `swapchain=`。
- `FIRST_FRAME`、`FRAMES`：取到第一帧、每 600 帧一行。`FIRST_FRAME` 带 `tid=` 与 `slot=`，开发板上按台核对首帧。
- `THREAD_EXIT`：退出原因与帧数。

拆除相关的行：

| 前缀 | 含义 |
|---|---|
| `RUN enter … slot=<i>` | 取帧线程启动，属于第 i 台。 |
| `THREAD_STOP slot=<i> by=<停止方> first=<第一个停止方> wait=<0\|1>` | 让线程停下。`wait=1` 表示等到了线程退出。 |
| `THREAD_HANDOFF slot=<i> by=<停止方> exited=<0\|1>` | 派链或清理回调不等线程，交给设备上下文。`released=` 是这次放掉的已退出线程数，`pending=` 是未退出的。 |
| `WDF_DELETE before … stopped_by=<停止方>`、`WDF_DELETE after` | 线程删交换链。停止方只会是 `none` 或 `unassign`。 |
| `WDF_DELETE skipped … stopped_by=<停止方>: IddCx reclaims it` | 线程不删，交换链由 IddCx 回收。 |
| `ASSIGN_SWAPCHAIN slot=<i> … ignored` | 给离开中的显示器派的链，不起线程。 |
| `UNASSIGN_SWAPCHAIN enter tid=<t> slot=<i>` | 收回回调，属于第 i 台。 |

停止方的取值：`none`、`unassign`、`reassign`、`depart`、`cleanup`。日志只用于观察，回归脚本不依赖本模块的日志。

## 测试

单元测试 `idd/test/idd_swapchain_test.cpp` 随 `pwsh -NoProfile -File idd\test\run.ps1` 运行：

- 裁决：两条真线程抢 2000 次，线程与停止方每次得到同一个结果。
- 按日志原样重放五段序列：宿主 1268 与 1148 的 `-Count 4` → `-Count 1`，只离开一台，宿主正常停止（收回回调与取帧失败同一毫秒，两种先后），派链后立即收回。
- 本节的拆除规则在开发板上未验证。

开发板上启用设备约 2 分钟，再停用（开发板实测）：

- 启用后系统分配交换链；第一条在 `SET_DEVICE` 时回 `0x887a0026`，被系统撤掉后重新分配，第二条取到第一帧 `FIRST_FRAME mode=dxgi`，表面 `1920x1080 fmt=87`。
- 停用时取帧回 `0x887a0026`，线程退出 `frames=115`，看门狗判为系统撤链、不重启宿主进程。桌面静止时 dwm 只在画面变化时交帧，两分钟因此只有 115 帧。
- 每次拓扑变化有一行 `VEH_EXCEPTION ... code=0xe06d7363`：C++ 异常在别的模块里抛出并被接住，没有后果。
