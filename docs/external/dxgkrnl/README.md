# dxgkrnl 与 dxgmms2

- 文档号：`EXT-DXG`。

本目录记录系统显示内核对 GPU 内核驱动的要求。这些要求多数没有公开文档，来自板上映像的反汇编、ETW 事件跟踪和开发板上的现象。

## 组件分工

| 组件 | 做什么 | 与驱动的关系 |
|---|---|---|
| dxgkrnl | 分发 DDI；建适配器、显示与渲染内核对象；管 VidPn、监视器和子设备 | 显示与能力查询的 DDI 由它调 |
| dxgmms2 | VidMm 管显存与段；VidSch 管调度、分页包执行和 TDR | 分配、分页、提交与 fence 的 DDI 由它调 |

- 下文说的"系统"指这两个组件，不再区分调用方。
- 两个映像随系统一起加载，版本相同。

## 映像版本

| 项 | 值 |
|---|---|
| dxgkrnl.sys | 10.0.26100.9444（ARM64），取自开发板 |
| Windows 11 26H2 官方 ARM64 映像（26300.9457） | 带的 `dxgkrnl.sys` 与上一行是同一个文件，本目录的条件同样适用 |
| Windows 11 26300.10251 | 带 `dxgkrnl.sys` 10.0.26100.10248。仅核对过设备添加时取 I2C 接口的部分（见 [DDC/CI › 系统取哪一版接口](../../display/monitors/ddc-ci/platform.md#系统取哪一版接口)），本目录的其他条件未核对 |
| dxgmms2.sys、win32kbase.sys、win32kfull.sys | 与 dxgkrnl 同一批版本，映像取自开发板 |

- 本目录的结论按上表版本得出。换系统版本后要重新核对。
- 本目录的条件以二进制加函数名为判据，不写二进制内的地址。

## 依据的写法

| 标签 | 含义 |
|---|---|
| `[SDK: 头文件:行号]` | WDK 头文件或它的注释 |
| `[网页: URL]` | 微软文档等网页 |
| `[参考: 路径:行号]` | 第三方源码：`ref/` 下的参考源码、mesa 上游代码 |
| `[推断]` | 没有直接证据 |

- 依据为反汇编结果的条目不加标签：句中写明二进制（dxgkrnl、dxgmms2）与函数名；没有函数名时写"dxgkrnl 的反汇编"。映像版本见上表。
- 本机 WDK 10.0.26100 的安装里没有 km 头目录。`[SDK: …]` 的行号因此分两种：早期条目的行号来自存档的头文件；新条目从驱动代码注释转引，出处写在各表前的统一声明里。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [adapter-startup.md](adapter-startup.md) | 启动时系统查什么、驱动类特性的打开判定、询问的时机与长度、启动失败之后、失败对应哪个返回码与事件原因、显示能力查询的约束、运行时电源组件、启动与电源回调的 IRQL |
| [advanced-color.md](advanced-color.md) | 高级颜色与 HDR 两个读数的判定：类型 9/15 的调用链、条件与数据来源、`MonitorLinkInfo` 的位要求 |
| [displayable.md](displayable.md) | 声明可显示分配能力（`MiscCaps.DisplayableSupport`）之后，dxgkrnl、dxgmms2 与 D3D 运行时各自怎样使用这一位 |
| [vidpn-modes.md](vidpn-modes.md) | VidPn 组的成组约束、目标模式与监视器源模式的校验、提交失败时的返回码与系统的处理 |
| [connection-change.md](connection-change.md) | 连接变化模型：系统按哪一位改用驱动实现的两个接口、通知回调与两个接口的调用约束、系统自己的队列怎样工作、系统怎样把队列取空、启用热插拔与轮询的调用点、驱动接管之后还调不调查询子设备状态、设置时序输出里 `ConnectionStatusChanges` 的去向 |
| [rotation.md](rotation.md) | 旋转时的三个尺寸、VidPn 校验的尺寸核对、主表面怎么建、`DescribeAllocation` 的旋转、提交还是摘掉 |
| [virtual-mode.md](virtual-mode.md) | `VirtualModeSupport` 的读取与启动前提、虚拟模式的判定与使用者；合成后参数在呈现、核对、独立翻页与光标四处的处理 |
| [flip-vsync.md](flip-vsync.md) | 翻页输入的语义、垂直同步的上报与中断开关 |
| [paging-segments.md](paging-segments.md) | 段、扫描光圈、分配与已有系统内存堆，分页包、GPU 地址、驻留计数与预算，显存让出与收回 |
| [scheduling.md](scheduling.md) | 提交入口与私有数据、提交顺序、上下文优先级、抢占、完成上报与超时、调度日志缓冲的设置、更换与解除、monitored fence 对象 |
| [tdr.md](tdr.md) | TDR 的阶段、判死的前提与调用约束、期间仍会来的调用、注册表键、fence 契约、单引擎复位、硬件调度下的复位窗口与整卡收尾 |
| [other.md](other.md) | 可选 DDI 与缺省桩、诊断与性能数据、进程与上下文拆除、适配器枚举与适配器私有信息、Escape 的准入、ACPI 方法求值 |

## 中断与 DPC 的系统规则

dxgkrnl 负责连接中断，并按固定原型调 ISR 与 DPC。寄存器、位定义与屏蔽值属于具体硬件，见各模块的 `platform.md`。每条写条件、系统的行为、对驱动的要求和依据。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| ISR 的原型与 IRQL | 中断线触发 | 调 `BOOLEAN (PVOID MiniportDeviceContext, ULONG MessageNumber)`，在 DIRQL | 返回 `TRUE` 表示这次中断是自己的 | `[SDK: dispmprt.h:2287-2295]` |
| DPC 的原型与 IRQL | ISR 排了 DPC | 调 `VOID (PVOID MiniportDeviceContext)`，在 DISPATCH | 不在 DPC 里等 PASSIVE 的资源 | `[SDK: dispmprt.h:2297-2303]` |
| 线中断的 `MessageNumber` | 中断不是 MSI | 恒为 0；只有 MSI 才有意义 | ISR 自己读状态寄存器分辨来源 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_interrupt_routine]` |
| 连几路没有文档 | 适配器有多条中断线 | dxgkrnl 是否把每条都连上没有公开文档 | 按"连一路也够用"写 | `[推断]` |
| ISR 里能调的例程 | 在 ISR 里 | 只保证 `DxgkCbQueueDpc` 与 `DxgkCbNotifyInterrupt` 可用。ISR 非分页，不能访问分页内存 | 其余工作下放 DPC 或同步例程 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_interrupt_routine]` |
| 与 ISR 共享的数据 | 驱动要读写 ISR 也访问的状态 | 用 `DxgkCbSynchronizeExecution` 的同步例程访问。该回调在 DIRQL 与 ISR 互斥；调用它的 IRQL 不高于 DISPATCH | 共享状态都在同步例程里改 | `[SDK: dispmprt.h:1774-1780]` |
| 上报中断必须配 DPC | 要向系统报告中断 | `DxgkCbNotifyInterrupt` 只能在 ISR 或同步例程里调，之后必须 `DxgkCbQueueDpc` | 两条一起调，顺序不能反 | `[SDK: d3dkmddi.h:1212-1217]` |
| DPC 末尾要调 notify | DPC 返回前 | 必须调 `DxgkCbNotifyDpc`。VidSch 在这里处理 ISR 与同步例程上报的事件 | 遗漏时系统看不到这次上报 | `[SDK: d3dkmddi.h:1221-1227]` |
| 资源取自翻译后的表 | 驱动查设备信息 | `DxgkCbGetDeviceInformation` 的 `TranslatedResourceList`，顺序与 `_CRS` 相同 | 按索引识别中断，不按 ACPI 里的 GSIV。本驱动在 `RkgDxgkStartDevice`（`driver/device.c`）里取这张表 | — |

- 显示侧的垂直同步上报有同一要求，另有扫描地址的约束，见 [翻页与垂直同步](flip-vsync.md#垂直同步的上报)。

## 不写在这里

- VOP2 与 HDMI 的寄存器、时序、写读语义：见[显示控制器 VOP2 与 HDMI](../vop2-hdmi/README.md)。
- 只有一个模块要守的约束：写在那个模块的 `platform.md`。这里只收两个以上模块要用的规则。
- 本项目的做法与理由：见各模块自己的 `design.md`。

## 待核实

- GpuMmu 的其他显示路径是否会为未声明物理访问的主表面映射光圈，以及 IoMmu 显示前映射的实测路径，见 [分页、段与 GPU 地址](paging-segments.md#gpummu-主表面的放段与光圈映射)。
- 已有堆通过标准分配查询后的创建参数与 DRED 内部调用的实测结果，见 [已有系统内存堆](paging-segments.md#从已有系统内存打开-d3d12-堆)。
- 不同设备共享分配、异步驻留及预算压力下的引用与用量变化，见 [驻留引用与预算](paging-segments.md#运行时堆的驻留引用与预算)。
- 适配器对象的半虚拟化标志字节的确切含义。只查到 `InitializeParavirtualizedAdapter` 写它；两个变体都为 0，不影响结论。
- `ContextCount` 在系统侧的定义，见 [flip-vsync.md](flip-vsync.md)。
- 适配器能力标志第二个字节的位义、`DpGlobals` 里各字段的用途，只查到写入点，没查到全部读者，见 [connection-change.md](connection-change.md) 与 [adapter-startup.md](adapter-startup.md)。
- 类型 24 与 25 的轮询周期。板上有约每秒一次与约 90 ms 一次两种结果，两处证据不一致，见 [adapter-startup.md](adapter-startup.md#询问的时机)。
- 移除设备期间系统是否还并发调其它 DDI。只有驱动代码里的一句注释，反汇编与头文件都没核到。

## 术语

| 术语 | 定义 |
|---|---|
| dxgkrnl | Windows 图形内核。负责 DDI 分发、适配器与显示对象、VidPn 与监视器 |
| dxgmms2 | 显存与调度子系统，包含 VidMm 与 VidSch |
| VidMm | 显存管理器。管段、分配、GPU 地址空间、页表、驻留与驱逐 |
| VidSch | 调度器。管节点、上下文、DMA 包、TDR 与分页包的执行 |
| DDI | 系统内核调用驱动的一组函数 |
| triage 事件 | dxgkrnl 的内部诊断记录，有编号和一句文字，用来定位失败点 |
| 段 | VidMm 管理的一块内存区域。驱动在 `QUERYSEGMENT4` 里描述它 |
| aperture 段 | 由系统内存填充、CPU 可见的段 |
| 显示内核对象 | `ADAPTER_DISPLAY` 对象。报告 0 个显示源时不建 |
| 渲染内核对象 | `ADAPTER_RENDER` 对象。非只计算适配器必须建成 |

