# 连接变化模型

- 文档号：`EXT-DXG-CCHG`。

本文件写 WDDM 2.2 起的连接变化模型里系统的行为：系统按什么条件改用驱动实现的两个接口、通知回调和两个接口的调用约束、系统自己的连接变化队列怎样工作、系统怎样把队列取空、启用热插拔与轮询在哪些路径调、驱动接管之后还调不调查询子设备状态、设置时序的输出里 `ConnectionStatusChanges` 这一位系统拿去做什么。事实来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。

## 两个模型

| 模型 | 驱动做什么 | 系统做什么 | 依据 |
|---|---|---|---|
| 子设备状态模型 | 调 `DxgkCbIndicateChildStatus` 报"子设备 n 接上或断开" | 收到上报后调 `DxgkDdiQueryChildStatus` 取当前态，自己把状态转成连接变化 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/monitor-hot-plug-detection]` |
| 连接变化模型 | 维护一个连接变化队列，调 `DxgkCbIndicateConnectorChange` 报"队列里有新条目"，再在 `DxgkDdiQueryConnectionChange` 里一条一条给出 | 反复调 `DxgkDdiQueryConnectionChange` 直到驱动回 `STATUS_ALREADY_COMPLETE`；用 `DxgkDdiDisplayDetectControl` 开关通知与要求轮询 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_queryconnectionchange.md:47-57]`、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_displaydetectcontroltype.md:67-73]` |

- 两个模型不是二选一：子设备状态上报在驱动实现连接变化接口之后**仍然收下并转成连接变化**，见"子设备状态上报在驱动实现接口之后"。
- 一条连接变化是 `DXGK_CONNECTION_CHANGE`：64 位编号、目标号（24 位）、状态（4 位，取值 0～0xE 的 `DXGK_CONNECTION_STATUS`）、一个描述接口类型的 32 位字 `[SDK: d3dkmddi.h:9012-9033]`。本驱动只会用到显示器类（`0x8`～`0xA`）与链路配置类（`0xC`～`0xE`）两组。

## 系统按哪一位改用驱动实现

适配器对象里有一组两个字节的能力标志，下文称"适配器能力标志"。走不走驱动实现看它第二个字节的位 3，下文简称"位 3"；"位 2"也指第二个字节。

| 项 | 内容 |
|---|---|
| 取变化的入口 | `DpiDxgkDdiQueryConnectionChange`：`DxgkDdiQueryConnectionChange` 的分发口 |
| 选驱动实现 | 读位 3：为 1 走驱动；为 0 转到 `DpiFdoHandleQueryConnectionChange` |
| 调驱动 | 取驱动接口表里 `DxgkDdiQueryConnectionChange` 的槽位间接调用，第一个参数是适配器的设备上下文 |
| 探测控制的入口 | `DpiDxgkDdiDisplayDetectControl` |
| 选驱动实现 | 同一位；为 0 转到 `DpiFdoHandleDisplayDetectControl` |
| 调驱动 | 取驱动接口表里 `DxgkDdiDisplayDetectControl` 的槽位间接调用 |
| 位 3 的写点 | `DpiFdoStartAdapter`：位 3 ← 位 2；位 2 为 1 时还要求驱动接口表里这两个槽位都非 0，否则记诊断码 `0x3D61` 并清位 3 |
| 驱动接口表的取法 | `DpiFdoStartAdapter` 从适配器对象取驱动接口表，槽位按 `DRIVER_INITIALIZATION_DATA` 的顺序摆 |

- 两个槽位在驱动初始化数据里相邻，`DxgkDdiDisplayDetectControl` 在前、`DxgkDdiQueryConnectionChange` 在后 `[SDK: dispmprt.h:2929-2930]`。位 3 的判据就是这两个槽位都非空：两次非空检查都过了才保留位 3。
- 位 3 的判据里没有版本项，也没有 `DxgkDdiSetTimingsFromVidPn`：这一段只有一次"位 2 复制到位 3"与两次非空检查。同一函数另一处按接口版本写适配器能力标志第一个字节的位 2（阈值 `0x2005`，另一路 `0x300E`），与位 3 所在的第二个字节不是同一个字节。另一处要求接口版本不小于 `0x960` 的地方是显示多路复用的特性判定，与连接变化接口无关。
- 位 2 的写入点没有查到：全映像写第二个字节的地方都保留位 2 的现值，没有单独置或清位 2 的写点。按 `DpiFdoStartAdapter` 的上下文推断这一位由适配器建立时的能力字节决定，位 3 于是等于"两个槽位都非空"`[推断]`。
- 结论一：两个槽位要么都挂、要么都不挂。只挂一个时位 3 被清掉，两个接口都走系统自己的队列，驱动已经挂上的那一个永远不被调。
- 结论二：挂这两个接口不要求挂 `DxgkDdiSetTimingsFromVidPn`，也不要求 WDDM 版本之外的任何条件；`DXGADAPTER::DriverSupportSetTimingsFromVidPn` 与 `ADAPTER_DISPLAY::CreateDisplayCore` 都不检查连接变化接口（另见 [vidpn-modes.md 的连接变化接口](vidpn-modes.md#连接变化接口)）。
- 结论三：位 3 为 0 时两个接口完全走系统自己的实现，驱动即使挂上也不会被调；因此"挂上"与"生效"是同一件事，调试时看到的驱动没被调，先查两个槽位是否都非空。

## 通知回调 DxgkCbIndicateConnectorChange

| 项 | 内容 |
|---|---|
| 实现 | `DpIndicateConnectorChange`：`DxgkCbIndicateConnectorChange` 的实现 |
| 参数检查 | 句柄为空、取不到系统上下文、上下文签名不是 `'Dprt'` 加类型 2 时回 `0xC000000D`（`STATUS_INVALID_PARAMETER`），诊断码 `0x5AD`、`0x5BA` |
| IRQL 处理 | 读当前 IRQL 并与 2 比较：不低于 DISPATCH_LEVEL 时用 DPC 版的取放锁，低于时用普通版 |
| 置"有待报" | 上下文里有一个连接变化的通知状态字（下文称"通知状态字"），这里置它的"有待报"位 |
| 排工作项 | 分配一个系统工作项并排进系统工作队列，例程是 `DpiIndicateConnectorChangeWorkItem`；分配与排队所用的两个导入函数名未核实`[推断]` |
| 合并 | 通知状态字的"查询中"位已置时不再排第二个工作项；"查询中"由查询一侧在开始时置，说明只排一个 |
| 工作项做什么 | 取放若干把锁之后调 `DxgkQueryConnectionChanges`，参数的第 5 个为 1（"由通知触发"） |

- 回调本身不做查询、不调驱动，只置位、排工作项。因此可以从 DISPATCH_LEVEL 调用（包括从 DDI 的调用栈里调），实际查询总在系统工作线程的 PASSIVE 上下文进行。
- 回调的返回值只有"排上工作项"与"参数不对"两种；`DxgkQueryConnectionChanges` 的结果不在回调的返回码里。
- 结论：驱动在任意 PASSIVE 或 DISPATCH 上下文里入队后调这个回调都可以，不需要另排工作项；多次调用会被合并成一次查询。

## 子设备状态上报在驱动实现接口之后

`DpIndicateChildStatus`（`DxgkCbIndicateChildStatus` 的实现）不检查位 3，也没有"驱动已接管"的分支。它按上报的类型分派，四类里三类都有落到转换路径的子路径（接上、未初始化、停止子设备），只有断开这一类不转：

| 上报的 `Type` | 系统的做法 |
|---|---|
| 0 `StatusUninitialized` | 上下文里的一个字节标志（含义未查明）非 0 时按下面的规则转换；为 0 时直接回 `STATUS_SUCCESS`，不转换、不写诊断码。这一类的用途未查到`[推断]` |
| 1 `StatusConnected` | `ChildUid` 与上下文里记下的"最近一次转换过的子设备"不同才转换，相同则记诊断码 `0x533` 并回 `0xC000000D` |
| 2 `StatusDisconnected` | 只记一条事件记录（诊断码 `0x541`），**不产生连接变化** |
| 3 `StatusStopDevice` | 主路径是停止子设备：按上下文里的几个状态字段、`ChildUid` 是否等于最近一次转换过的子设备、一次标志查询与 `ChildStatus` 分支，多数分支记诊断码后返回。其中两条子路径落到转换路径，同样产生一条连接变化：一条要求还没有转换过子设备、标志查询回 0 且 `ChildStatus` 不是 `0xF`；另一条要求 `ChildUid` 等于最近一次转换过的子设备、标志查询回 0 且 `ChildStatus` 不是 `0x10`／`0x11`。两条各另有上下文字段的前提，字段含义未查明 |

转换的字段：

| 项 | 内容 |
|---|---|
| 状态取值 | 上报里的 `Connected` 字节非 0 取 `0xA`（`MonitorStatusConnected`），为 0 取 `0x8`（`MonitorStatusDisconnected`） |
| 接口类型 | 固定传 `-2`（`D3DKMDT_VOT_UNINITIALIZED`）`[SDK: d3dkmdt.h:389]`；系统自己的队列不知道链路上挂的是什么 |
| 编号 | `DpiFdoInitializeConnectionChangePackage` 里对全局计数器做一次原子加，取加之前的值加 1 |
| 目标号 | 子设备上报里的 `ChildUid`，直接作为 `TargetId` |
| 入队 | `DpiFdoQueueConnectionChangePackage` 尾插 |

- 结论：驱动实现两个接口之后，子设备状态上报里的"接上"这一类仍然被系统收下并转成连接变化，与驱动自己入队的那一条信息等价，区别只在编号与接口类型（系统自己转的编号取自全局计数器、接口类型是"未初始化"）。
- 断开不在这一步转换：类型的 2 只记事件记录，显示器离开由系统随后的子设备状态查询与 PnP 处理完成。驱动实现连接变化接口时，断开要由驱动自己入队（`MonitorStatusDisconnected` 是合法状态）。
- 驱动同时用两种上报时，同一个插拔会在队列里出现两条（一条由驱动入队、一条由系统的转换产生）。驱动接管之后应只留一种，见 [连接变化的设计](../../display/monitors/connector-change/design.md)。

## 系统自己的队列（驱动实现的参考）

驱动不实现那两个接口时，系统用一套等价的结构：一个尾插链表加一把自旋锁，条目带编号。

| 函数 | 做什么 |
|---|---|
| `DpiFdoInitializeConnectionChangePackage` | 从旁视列表取一个条目、清零；写签名 `'Dprt'` 加类型 `0xD`，再写编号、目标号与状态（合成一个字）、接口类型；另带一段附加上下文与一个标记 |
| `DpiFdoQueueConnectionChangePackage` | 按当前 IRQL 取锁（IRQL 不低于 2 用 DPC 版），把条目尾插到上下文里的连接变化链表上，放锁；第 3 个参数非 0 且通知开关已开时调 `DpIndicateConnectorChange` |
| `DpiFdoHandleQueryConnectionChange` | 取锁、摘链表头、把条目里的连接变化拷进出参、放锁、释放条目；链表空时回 `0xFF` |
| `DpiFdoWaitConnectionChangeComplete` | 拆除时用：把 `DxgkQueryConnectionChanges` 当作回调交给一个在移除锁下执行的辅助，等队列处理完 |

| 语义 | 本映像的做法 | 依据 |
|---|---|---|
| 编号从哪里来 | 一个全局 64 位计数器，`DxgkIncrementGlobalConnectionChangeId` 原子地取后加 1；`DpiFdoInitializeConnectionChangePackage` 内联同一处原子加。**所有适配器共用一个计数器**，不是每适配器一个 | dxgkrnl `DxgkIncrementGlobalConnectionChangeId`、`DpiFdoInitializeConnectionChangePackage` |
| 同一目标多次变化是否合并 | 不合并，每次上报尾插一条 | dxgkrnl `DpiFdoQueueConnectionChangePackage` |
| 空队列回什么 | `STATUS_ALREADY_COMPLETE`（`0xFF`，`[SDK: ntstatus.h:259]`） | dxgkrnl `DpiFdoHandleQueryConnectionChange` |
| 取的顺序 | 链表头，即最老的一条 | dxgkrnl `DpiFdoHandleQueryConnectionChange` |
| 通知开关 | 上下文里的一个开关，`ENABLEHPD` 置 1、`DISABLEHPD` 置 0；为 0 时条目照样入队，只是不通知 | dxgkrnl `DpiFdoHandleDisplayDetectControl`、`DpiFdoQueueConnectionChangePackage` |

- 系统自己的队列没有容量上限、也不去重：快速插拔会让链表增长，取走多少销毁多少。驱动实现时要不要照搬这两条是设计选择，见 [连接变化的设计](../../display/monitors/connector-change/design.md)。

## 系统怎样把队列取空

`DxgkQueryConnectionChanges` 是唯一调 `DxgkDdiQueryConnectionChange` 的地方。

| 顺序 | 内容 |
|---|---|
| 1 | 取上下文、验签名；设备不在可查询状态或客户机未就绪时直接返回，诊断码 `0x4B2D` |
| 2 | 每轮先把出参整块清零 |
| 3 | 取锁、把通知状态字置 `2`（清"有待报"、置"查询中"）、放锁 |
| 4 | 调 `DpiDxgkDdiQueryConnectionChange`，一次一条 |
| 5 | 返回值为负时记诊断码 `0x4BCB` 并结束；等于 `STATUS_ALREADY_COMPLETE` 时结束 |
| 6 | 取变化的第二个字，按状态值分派 |
| 7 | 每处理完一条再看返回值：非负且不是 `STATUS_ALREADY_COMPLETE` 就回到第 2 步 |
| 8 | 队列取空后：刚刚结束的这一次查询期间有新通知（通知状态字的"有待报"位）就再查一遍，否则清通知状态字、复位事件并结束 |

- 停止条件只有两个：返回值是 `STATUS_ALREADY_COMPLETE`，或返回值为负。驱动在队列为空时必须回 `STATUS_ALREADY_COMPLETE`，回 `STATUS_SUCCESS` 而不填变化会让系统把清零后的缓冲区当成一条状态 0（未初始化）的变化。
- 变化里的状态值不在 `0x4`～`0xE` 之内（含 0）时：记诊断码 `0x4C95`，本次查询以 `STATUS_INVALID_PARAMETER`（`0xC000000D`）结束。
- 目标号查不到子设备描述符时：记诊断码 `0x4C16`，本次查询以 `STATUS_INVALID_DEVICE_REQUEST`（`0xC000000E`）结束。这就是"目标号必须先报告给系统"（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_connection_change.md:60]`）在本映像里的落点：查的是 `DpiFdoGetChildDescriptor` 维护的子设备表，由 `DxgkDdiQueryChildRelations` 的结果建成。
- **编号不校验**：整个循环只读变化里的第二个字（状态与目标号，`+0x8`）与接口类型（`+0xC`），没有读第一个 8 字节的 `ConnectionChangeId`，也没有与前一次比较的代码。因此"按编号最小取最老的一条、编号在全适配器内唯一且单调递增"（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_connection_change.md:56]`）完全由驱动自己保证，系统只依赖驱动按这个顺序给。
- 处理一条变化之后系统做什么，按状态值分三类：显示器类（`0x8`～`0xA`）先用目标号查子设备描述符（`DpiFdoGetChildDescriptor`），描述符里的设备类型为显示器（值为 1）时调 HPD 过滤 `DmmProcessHPDFiltering`，再由 `DpiPdoHandleChildConnectionChange` 更新子设备对象；目标类（`0x4`～`0x6`）经过另一条分支；链路配置类（`0xC`～`0xE`）只更新路径状态。
- 显示器类里过滤在前、更新子设备对象在后：`DmmProcessHPDFiltering` 返回 1 时跳过 `DpiPdoHandleChildConnectionChange`，返回其它值时两处都调。过滤的第 4 个参数取自适配器能力标志第二个字节的位 4；过滤函数取适配器所挂的一个对象的锁，再进 `VIDPN_MGR::ProcessHPDFiltering`。
- 显示管理一侧的显示器事件另有入口：`VIDPN_MGR::OnMonitorConnectionChanged` 调 `ADAPTER_DISPLAY::OnMonitorConnectionChanged`。连接变化这一侧进不到它们：`DmmProcessHPDFiltering` 在全映像里只有查询循环这一个调用者，`VIDPN_MGR::OnMonitorConnectionChanged` 的调用者都在显示器事件处理一侧`[推断]`。
- 显示器类变化带来的一次后续动作与 [ADS](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/automatic-display-switch) 写的一致：先调 `DxgkDdiQueryDeviceDescriptor` 读 EDID，再由显示管理决定是否提交时序。因此驱动的 EDID 缓存必须在入队之前就绪。

## 与开发板实测的次序对照

开发板实测（HDMI 口插拔一次）的次序：驱动的子设备状态上报说"子设备 0 断开"，同一行写明由系统把桌面移到其余显示器，约 1 ms 后系统提交一次新拓扑（目标 0 保留 3840x2160 但不活动）；0.115 s 后驱动自己的上报（escape `0xE03`）把拓扑掩码由 3 改成 2；接上时报"子设备 0 接上"，0.083 ms 后系统连续读 EDID 描述符（`QueryDeviceDescriptor` 读 `uid 0`，先 256 字节再三次 128 字节）。

| 实测的次序 | 本映像 | 结论 |
|---|---|---|
| 上报断开后桌面被移走，期间没有读描述符 | `Type` 2 只记事件记录、不产生连接变化；显示器事件的入口是 `ADAPTER_DISPLAY::OnMonitorConnectionChanged`，从连接变化队列到它的调用点没有查到 | 一致：断开不经队列也由系统处理，触发点未逐条核到`[推断]` |
| 拓扑掩码在断开 0.115 s 后变化，由驱动自己的上报产生 | 系统的队列不读这个上报，也没有对应的消费点 | 没有对应项：这是驱动侧的动作，系统侧不参与 |
| 接上后 0.083 ms 内读 EDID 描述符 | 显示器类变化在查询循环里处理，先 `DmmProcessHPDFiltering` 再更新子设备对象，读描述符由显示器类变化触发 | 一致：读描述符紧跟接上发生，驱动的 EDID 缓存必须在入队之前就绪 |

- 结论：实测次序与反汇编的分派一致。断开的可见动作来自子设备一侧，接上的读描述符来自显示器类变化。

## 启用热插拔与轮询

`DxgkDdiDisplayDetectControl` 在本映像里有四个调用点。

| 调用点 | 类型 | `TargetId` | `NonDestructiveOnly` | 场景 |
|---|---|---|---|---|
| `DpiFdoStartAdapter` 内 | 3（`ENABLEHPD`） | `0xFFFFFD` | 0 | 适配器启动，在 `DxgkDdiStartDevice` 的调用链里；前提是适配器对象里的一个字段非 0（含义未查明） |
| `DpiFdoStopAdapter` 内 | 4（`DISABLEHPD`） | `0xFFFFFD` | 0 | 适配器停止：适配器能力标志第一个字节的位 0 为 1 时直接落到这一处 `DISABLEHPD`，为 0 时由另一项比较决定是否跳过；函数内没有清位 0 的写点（对这个字节唯一的写点清的是位 2）；调用者是 PnP 停止（`DpiFdoHandleStopDevice`）与链式停止（`DpiKsrStopAdapter`、`DpiLdaStopAllAdaptersInChain`） |
| 单目标重检 | 1（`POLLONE`） | 指定目标号 | 0 或 1 | `DpiFdoInvalidateChildStatus`：失效一个子设备的状态后重检该目标；调用者是轮询工作项 `DpiPdoPollingWorkItem` 与 `DpiPollSingleDisplayChild` |
| 全量重检 | 2（`POLLALL`） | 全 0 | 由参数决定 | `DpiFdoInvalidateChildRelations`：失效整张子设备关系表后全量重检；调用者之一是 `DxgkPowerOnOffMonitor`，`DpiPollDisplayChildren` 也调它 |

- 启动时的次序是先枚举子设备、后启用 HPD，两处都在 `DpiFdoStartAdapter` 里：`DpiFdoEnumChildDevices` 先调 `DpiDxgkDdiQueryChildRelations`，之后才到位 3 的判据与 `ENABLEHPD`。两处各以适配器对象里的一个字段非 0 为前提，字段含义未查明。
- `ENABLEHPD` 在整份映像里只有启动适配器这一处。回到 D0 时重发 `ENABLEHPD` 的调用点没有查到：`DpiDxgkDdiSetPowerState` 的函数体里没有这个接口的调用，电源动作（`DxgkPowerOnOffMonitor`）一侧发的是 `POLLALL`。
- "用户检测"落到全量重检：`D3DKMT_POLLDISPLAYCHILDREN` 的入口 `DxgkPollDisplayChildren`（导出名 `NtGdiDdDDIPollDisplayChildren`）转到 `DxgkPollDisplayChildrenInternal`，再经 `PollDisplayChildrenForAdapter`、`DpiPollDisplayChildren` 到 `DpiFdoInvalidateChildRelations`，发出 `POLLALL`；`DpiPollDisplayChildren` 不调 `DpiFdoInvalidateChildStatus`。
- 单目标重检只由 `DpiFdoInvalidateChildStatus` 发出，它的两个调用者都在系统内部：`DpiPollSingleDisplayChild`（该函数只被链路训练超时工作项 `LinkTrainingTimeoutWorkItem` 调用）与轮询工作项 `DpiPdoPollingWorkItem`。后者由清理路径 `DpiCleanUpGlobalState` 直接调用，另由 `DpiPdoPollingDpc` 作为工作项登记（DPC 的触发点未查到，见"待核实"）。因此用户检测不经 `POLLONE`。
- 类型字与目标号在同一个 32 位字里：目标号 24 位、类型 4 位、`NonDestructiveOnly` 1 位、保留 3 位 `[SDK: d3dkmddi.h:9377-9383]`。`0xFFFFFD` 是本映像里"全部目标"的标记，与目标号 0 不同。
- `ENABLEHPD` 在启动链里、在系统请求启动功能 VidPn 之前调用；这与 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_displaydetectcontroltype.md:69]` 的"POST 适配器要在返回前把固件点亮的显示器报出去"对应。
- 驱动调用返回之后，系统按内部请求结构里的几个扩展字段决定是否再调一次 `DxgkQueryConnectionChanges`，参数也取自这几个字段（其中一项是"类型为 `POLLALL`"）。这几个字段只在系统内部的请求里有，公开的 `DXGKARG_DISPLAYDETECTCONTROL` 只有 4 个字节。

驱动不实现这个接口时，`DpiFdoHandleDisplayDetectControl` 自己实现：

| 类型 | 系统的做法 |
|---|---|
| 3 `ENABLEHPD` | 通知开关置 1；队列非空就调一次 `DpIndicateConnectorChange`。**不查子设备状态，也不为"固件点亮的显示器"补一条** |
| 4 `DISABLEHPD` | 清通知开关；队列不动 |
| 2 `POLLALL` | 遍历目标表，对每个目标调 `DpiPdoIsChildConnected`（内部调 `DxgkDdiQueryChildStatus`）；与最近一次已知状态不同才入队；最后按通知开关调一次回调 |
| 1 `POLLONE` | 只查指定目标，其余同上 |
| 其它类型 | 回 `STATUS_INVALID_PARAMETER`，诊断码 `0x49E3` |

- 系统自己的实现里，`ENABLEHPD` 只把"关闭期间积压的条目"通知出去；关闭期间子设备状态上报仍然入队，积压随上报自然产生。这一点与"首次启用时把每个目标的当前状态补报一遍"不同：系统的队列只在收到过上报时才有积压。
- `POLLONE` 与 `POLLALL` 都只把请求交给硬件侧（系统侧是查子设备状态），不等结果；这与 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_displaydetectcontrol.md:68-70]` 一致。

## 驱动接管之后还调不调查询子设备状态

- `DpiDxgkDdiQueryChildStatus` 在整份映像里只有一个调用者：`DpiPdoIsChildConnected`，而后者只在 `DpiFdoHandleDisplayDetectControl` 里被调用（两处）。
- 结论：驱动实现连接变化接口之后，系统不再调 `DxgkDdiQueryChildStatus`。检测改由 `DxgkDdiDisplayDetectControl` 提出，状态由 `DxgkDdiQueryConnectionChange` 给出。驱动可以保留这个接口（系统在别的场合不排除会调它的可能性未核实`[推断]`），但不要指望它被调来发现插拔。
- 推论：`DxgkDdiQueryChildRelations` 仍然必须实现，系统用它建子设备表，"目标号必须先报告给系统"与"查不到子设备描述符就报错"都以这张表为准。

## 设置时序输出里的 ConnectionStatusChanges

`[SDK: d3dkmddi.h:9086-9097]` 的 `DXGK_SET_TIMING_RESULTS.ConnectionStatusChanges` 在 `VIDPN_MGR::SetTimingsFromVidPn` 里被读一次。

| 条件 | 结果 |
|---|---|
| 路径数不是 1 | 不进这条分支 |
| 客户端类型不是 1 或 3 | 不进这条分支 |
| 驱动返回非负且路径输出的状态不是 `0xD` | 不进这条分支 |
| 路径的 `Active` 为 0 | 不进这条分支 |
| `ConnectionStatusChanges` 为 0，且通知状态字的"有待报"与"查询中"两位都为 0 | 不进这条分支 |
| 以上都成立 | 把这条路径的 `InputFlags` 低 4 位改成 `1`／`0`／`1`（`VidPnPathUpdates` = 1、`Active` = 0、`IgnoreConnectivity` = 1），再调一次 `DxgkDdiSetTimingsFromVidPn`；第二次调用返回后把两次的 `ConnectionStatusChanges` 按位或 |

- 这一位**不会**导致系统调 `DxgkDdiQueryConnectionChange`：整份映像里调 `DxgkQueryConnectionChanges` 的只有四处（系统自己检测控制的轮询、显示多路复用、通知工作项、驱动探测控制返回之后），没有一处来自设置时序。
- 这一位本身也只在校验"是否再调一次设置时序"时被读，没有与驱动队列的编号比对，也没有"取了队列才清位"之类的配合。`DxgkDdiQueryConnectionChange` 的说明里那句"或当 `SetTimingsFromVidPn` 报出连接状态变化时系统来取"（`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_queryconnectionchange.md:47]`）在本映像里落不到这条路径上；那一段把字段写成 `OutputFlags.ConnectorStatusChanges`，而 `OutputFlags` 里只有 `RecheckMPO` 一位 `[SDK: d3dkmddi.h:9196-9204]`，文档与头文件对不上，本映像按整体结果里的这一位读。
- 结论一：置 1 的收益是零——系统不会因此多取一条变化。
- 结论二：置 1 有代价——驱动如果同时按失败路径报 `0xD`，系统会在同一次提交里再调一次 `DxgkDdiSetTimingsFromVidPn`（同一路径、改成不活动、忽略连接态），多一次链路动作。报 `0xE` 时不会重调，但也没有收益。
- 因此本驱动的做法是：链路状态照旧只体现在 `TargetState` 里（编号按驱动的连接变化编号规则给），`ConnectionStatusChanges` 恒 0；链路状态不放进队列。理由与依据见 [连接变化的设计](../../display/monitors/connector-change/design.md#设置时序的目标状态)。

## 与 automatic display switch 的次序对照

[ADS](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/automatic-display-switch) 的"切换次序"是唯一一份写出系统侧按连接变化队列交互的公开文档，它描述的是显示多路复用场景。

| ADS 写的 | 本映像 | 结论 |
|---|---|---|
| 系统可以临时停用与恢复 `DxgkDdiQueryConnectionChange`（第 5、11 步） | 多路复用管理器有 `SetDisableQueryConnectionDdiStatus`，与"停用查询"对应；停用时查询入口不取队列这一点未逐条核实 | 一致`[推断]` |
| 驱动把一条变化加进队列后，系统来取并逐条处理，取空为止（第 12 步） | `DxgkQueryConnectionChanges` 的循环，停止条件是 `STATUS_ALREADY_COMPLETE` | 一致 |
| 一条 `MonitorStatusConnected` 之后系统读描述符、枚举模式、再提交时序（第 20、22 步） | 显示器类变化分派到 `DmmProcessHPDFiltering` 与 `DpiPdoHandleChildConnectionChange`，随后按需读描述符与提交时序 | 一致 |
| 插入与拔出的变化由驱动自己入队，系统不做转换（第 7、17 步） | 驱动实现接口后系统不再调 `DxgkDdiQueryChildStatus`，但子设备状态上报仍会被转成变化 | 部分一致：两条上报路径并存，驱动应只用一条 |
| 多路复用专用回调（`DxgkDdiDisplayMuxPreSwitchAway` 等）协调整个切换 | 有一套独立的显示多路复用 DDI 与 `QUERYCONNECTIONCHANGE` 的专用通道（`ReportMdmConnectionChange`） | 本驱动不涉及，结论按"未涉及"记 |
| 系统在切换期间停用 HPD 引起的拓扑改动（第 3 步），切换完成后恢复（第 16 步） | 四个 `DxgkDdiDisplayDetectControl` 调用点（启动适配器、停止适配器、失效子设备状态、失效子设备关系）都不在切换序列里；显示多路复用管理器（`ReportMdmConnectionChange`、`SetDisableQueryConnectionDdiStatus`）也不调这个接口，"停拓扑改动"所用的开关没有查到 | 没有查到对应行为`[推断]` |

## 对驱动的要求（汇总）

| 要求 | 依据 |
|---|---|
| 两个接口都挂或都不挂；只挂一个时两个都走系统的实现 | dxgkrnl `DpiFdoStartAdapter` |
| 队列空时必须回 `STATUS_ALREADY_COMPLETE`；每次查询回一条，按编号最小给 | dxgkrnl `DxgkQueryConnectionChanges` |
| 状态值只能是 `0x4`～`0xE`，本驱动只出 `0x8`、`0xA` 与 `0xC`～`0xE` | dxgkrnl `DxgkQueryConnectionChanges`、`[SDK: d3dkmddi.h:8961-8974]` |
| 目标号必须是 `DxgkDdiQueryChildRelations` 报过的 | dxgkrnl `DxgkQueryConnectionChanges`、`DpiFdoGetChildDescriptor` |
| 编号唯一且单调递增由驱动自己保证，系统不查 | 本节"编号不校验" |
| `ENABLEHPD` 返回前把待报的变化通知出去；`DISABLEHPD` 期间不发新通知，启用时补 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_displaydetectcontroltype.md:69-73]` |
| 轮询请求只提交、不等结果；通知没开时可以直接回 `STATUS_INVALID_PARAMETER` | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_displaydetectcontrol.md:68-70]` |
| 上报之后按需还要能应答 `DxgkDdiQueryDeviceDescriptor`（EDID） | 显示器类变化的后续动作 |

## 待核实

- 适配器能力标志第二个字节位 2 的写入点。写这个字节的地方只有三处（置位 3、清位 3、置位 4），都保留位 2 的现值，没有单独置或清位 2 的写点，位 3 的判据只能按"两个槽位都非空"用。
- 通知状态字的"有待报"与"查询中"两位在显示器类变化处理中的具体作用，只查到"置 2、置位、清 0"与查询循环的配合。
- 上下文里"最近一次转换过的子设备"这一字段的写入点，只查到读点。
- 适配器能力标志第一个字节的位 6 与第二个字节的位 0、位 4 的用途。位 4 有置位点与读点（作为 `DmmProcessHPDFiltering` 的第 4 个参数），用途未查到；位 6 与位 0 只查到读点，用途未查到。
- 适配器能力标志第一个字节位 0 的置位点与清除点。写这个字节的地方共七处，只置清位 2 与位 6，没有一处写位 0；读点见"启用热插拔与轮询"一节的 `DpiFdoStopAdapter` 一行。位 0 由何处置位、何处清除未查到。
- 显示器类变化之后读描述符与提交时序的先后，只在 ADS 里查到文字描述，本映像里没有逐条核到调用次序。
- `DpiPdoPollingDpc` 的触发点：它把 `DpiPdoPollingWorkItem` 排进工作队列，判据是一个全局对象里的标志由 0 变 1（此前非 0 时跳过）。谁排这个 DPC 未查到。
