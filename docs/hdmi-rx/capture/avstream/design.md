# Windows 采集接口的设计

本文件写采集驱动的骨架与生命周期、资源与映射、日志、INF 与设备接口类别、过滤器与数据范围、引脚与帧交付、属性与诊断属性集，以及并发规则与设计选择。AVStream 与相机框架的规则见 [platform.md](platform.md)。

## 概述

采集驱动是 AVStream 小端口驱动，设备安装类为 `Camera`。一个过滤器，一个输出引脚（视频采集）。过滤器同时注册一个私有类别，`hrxdiag` 经它打开过滤器、发送诊断属性请求。

- 过滤器按 `KSCATEGORY_VIDEO_CAMERA`、`KSCATEGORY_VIDEO`、`KSCATEGORY_CAPTURE` 三个类别注册时，相机应用、Media Foundation（含 Frame Server）与 DirectShow 应用（含 OBS）都能枚举到它。四个类别都已注册（私有类别加相机三个类别，INF 各有一个 `AddInterface`）；引脚的处理函数与状态切换也已进入代码（`hdmirx/hrx_pin.c`），引脚可以建立、协商格式并进入运行交帧。
- 本模块不访问接收控制器；硬件操作经 `HRX-CAP-CTRL` 与 `HRX-CAP-FDMA` 的函数完成。

## HRX-CAP-AVS-DRV 驱动与设备

### 生命周期

| 回调 | 做什么 |
|---|---|
| `DriverEntry` | 初始化日志环，写一行 `driver entry: version <a.b.c.d>`（版本与 `STATE` 出参的版本四段、`.sys` 的 `FileVersion` 同一个数）；`KsInitializeDriver`，设备描述只含分派表，不含静态过滤器表 |
| `Add` | 分配设备上下文 `HRX_DEVICE`，挂在 `KSDEVICE` 的 `Context` 上；初始化锁与计数；建日志的落盘工作项。落盘工作项建不成时 `Add` 返回失败，AVStream 的 `AddDevice` 随之失败、之后不调移除回调 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nc-ks-pfnksdevicecreate.md:59,69]，因此在返回之前清掉 `Context`、释放设备上下文与缓存更新的工作项，写一行 `add device: log work item -> 0x…; the device context … is released` |
| `Start` | 解析资源；映射寄存器块；连接 `dma` 与 5V 中断并启动专用高优先级引脚唤醒线程；建过滤器工厂（引用串 `GLOBAL`）；读一次快照写日志；读开关；按开关 `ConvBands` 建立格式转换的工作线程；`HdmiRxEnable` 为 1（缺省）时只建信号线程，线程上电、写 EDID 后运行状态机，本回调不等它们 |
| `DriverUnload` | 最后一个设备移除之后（驱动更新、停用）：写一行 `driver unload: …`、落盘并关日志文件，再调 `KsInitializeDriver` 填入的卸载例程（[采集驱动](../README.md#禁用设备)） |
| `Stop`、`Remove` | 停止帧 DMA；停止信号线程（最多等 2 秒）；不是 `OFF` 时撤销 HPD、下电；断开中断；释放缓冲并停止专用高优先级引脚唤醒线程与格式转换的工作线程（各最多等 2 秒）；解除映射 |
| `SetPower` | 进入 D3：同 `Stop` 但保留映射；回到 D0：按开关重新上电 |

- 每个回调的开头与结尾各写一行日志；失败时写出步骤名与 `NTSTATUS`。

### 资源与映射

资源解析是纯函数，输入是转换后资源表的描述符（类型、起点、长度、中断的向量与标志），输出窗口、两个中断的下标与第一个不合格的描述符：

| 规则 | 不满足时 |
|---|---|
| 恰好一块内存，起点 `0xFDEE0000`，长度不小于 `0x6000` | 启动设备失败，`STATUS_DEVICE_CONFIGURATION_ERROR`；日志写出序号、类型、起点、长度 |
| 至少一个中断；第一个中断是 `dma` | 同上 |
| 第二个中断（若有）是 5V 的 GPIO 中断，其标志含 `CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT` | 没有时写一行说明，5V 改为轮询；设备仍然启动 |
| 其他类型的描述符 | 忽略并写一行说明 |

自映射的块（`MmMapIoSpaceEx`，`PAGE_READWRITE | PAGE_NOCACHE`）：

| 块 | 物理基址 | 长度 | 访问 |
|---|---|---|---|
| 接收控制器 | 取自资源 | `0x6000` | 读写，仅在"能否访问"通过后 |
| PMU1 | `0xFD8D8000` | `0x1000` | 只读 |
| CRU | `0xFD7C0000` | `0x1000` | 读；写仅限本模块的位 |
| PMU1CRU | `0xFD7F0000` | `0x1000` | 同上 |
| SYS_GRF | `0xFD58C000` | `0x1000` | 同上 |
| VO1_GRF | `0xFD5A8000` | `0x1000` | 同上 |
| BUS_IOC 与 VCCIO3_5_IOC | `0xFD5F8000` | `0x3000` | 同上 |
| GPIO2 | `0xFEC30000` | `0x1000` | 只读（`EXT_PORT`） |

- 映射只建立地址，不访问。某块映射失败时写一行（块名、物理地址、长度），设备仍然启动，依赖该块的功能返回 `STATUS_DEVICE_NOT_READY`。
- 映射在 `Stop` 时解除。

### 开关

开关在 `Start` 时从服务键的 `Parameters` 子键读取（`IoOpenDriverRegistryKey` 的 `DriverRegKeyParameters`，即 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters`），取值与含义见 [采集驱动](../README.md#开关)。`HdmiRxEnable` 缺省 1：读不到、类型不是 `REG_DWORD` 或取值不在 0、1 时都按 1；`EdidProfile` 缺省 0。取值无效时写一行日志（开关名、读到的值与改用的值）。改值之后重启设备即生效。

`ConvBands`（`REG_DWORD`，1～4，缺省 2）是格式转换的条带数（[帧写入与缓冲的设计](../frame-dma/design.md#性能)的"性能"一节）：不设时用缺省 2、不写原因行；类型不对或取值不在 1～4 时用 2，并写一行 W 级原因（读到的值与改用的值）。实际条带数另受能效等级最高一组核的个数限制（见"处理线程与处理器"）。它用于上板对照 1、2、4 三档的耗时与 FIFO 上溢次数，不是功能开关；改后重启设备生效。

### 日志

- 内存环 256 KB，每行一个时间戳（`KeQueryInterruptTimePrecise`，微秒）、级别字母（`E`、`W`、`I`、`D`）与正文，正文以 `hdmirx: ` 开头，英文。
- 落盘：工作项把新增的行追加到 `C:\rock5t\hdmirx\logs\hdmirx-kernel.log`；文件超过 8 MB 时改名为 `.1` 再新建。`HrxLogPersist` 同步落盘，供写 PMU、CRU、IOC、GRF 与接收控制器之前调用（`PASSIVE_LEVEL`）。
- 同一原因的拒绝只写第一次，之后计数，见 [采集驱动](../README.md#日志与拒绝原因)。

### INF 与安装

- `Class=Camera`，`ClassGuid={ca3e7ab9-b4c3-4ae6-8251-579ef933890f}`；硬件 ID `ACPI\RKCP3008`；`Include=ks.inf, kscaptur.inf`，`Needs=KS.Registration, KSCAPTUR.Registration.NT`。
- 每个注册的类别 `AddInterface` 一次，引用串 `GLOBAL`；三个标准类别的接口键写 `FriendlyName` = `ROCK 5T HDMI Input` 与 ksproxy 的 `CLSID`。私有类别不写 `CLSID`。
- INF 与 `.rc` 文件保持 ASCII，注释为英文，文件开头一行英文注释说明这一点。
- 驱动包新增 `hdmirx\` 目录（`.sys`、`.inf`、`.cat`），由 `tools/build.ps1` 编译、签名与打包；安装脚本用 `pnputil /add-driver <inf> /install` 安装。设备不存在时（没有新表）只把包装进驱动库，不报错。

## HRX-CAP-AVS-FLT 过滤器与数据范围

### 过滤器

| 项 | 值 |
|---|---|
| 类别 | 私有类别（`hrxdiag` 用）加 `KSCATEGORY_VIDEO_CAMERA`、`KSCATEGORY_VIDEO`、`KSCATEGORY_CAPTURE` 三个相机类别 |
| 处理方式 | 以引脚为中心，过滤器没有处理函数；`Create` 分派生成数据范围（见"数据范围"） |
| 自动化表 | 私有诊断属性集与 `PROPSETID_VIDCAP_VIDEODECODER` 的合成表（`hrx_filter.c` 的 `HrxFilterAutomation`，见"标准属性"）；引脚的自动化表是 `PROPSETID_VIDCAP_DROPPEDFRAMES`（`hrx_pin.c` 的 `HrxPinAutomation`） |
| 引脚 | 1 个：输出，`PIN_CATEGORY_CAPTURE`（GUID 与 `PINNAME_VIDEO_CAPTURE` 同值，定义在 `hrx_filter.c`），`PINNAME_VIDEO_CAPTURE`，实例数 1，标志 `KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY` |
| 引脚的分配器帧描述 | 非分页内核内存，4 帧（与硬件 DMA 环 4 块对齐，保留 `KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY`，消除 Frame Server 合成占住 1 帧时的 2 帧乒乓饥饿）；帧大小在引脚建立与 `STOP` 状态下的 `SetDataFormat` 时改为协商的图像大小 |

描述模板是静态的、所有过滤器实例共用。每个过滤器实例创建时（`Create` 分派），按当前信号与 EDID 档位生成数据范围表，用 `KsEdit` 复制本实例的过滤器描述与引脚描述再换上它（生成的表挂进本实例的对象包，随实例释放）；引脚建立时同样用 `KsEdit` 复制引脚描述、把分配器帧描述的帧大小改为图像大小，并把协商的宽、高、子类型与帧间隔记进引脚上下文（`HRX_PIN_CONTEXT` 的 `Format`，`hrx.h`；上下文还放运行状态，见下文），同时初始化无信号节拍的定时器与 DPC（`hrx_pin.c` 的 `HrxPinNoSignalDpc`）。引脚的处理函数与状态切换在 `hdmirx/hrx_pin.c`（见"引脚与帧交付"）。

### 数据范围

数据范围在每个过滤器实例创建时按当前信号与 EDID 档位生成（`hrx_calc_pin.h` 的 `HrxModeTableBuild`）：应用每次打开设备都新建过滤器实例，在创建时生成就不必在实例存活时改描述；信号变化后重新打开设备即得到新的首选模式。数据范围是"模式表"与三种子类型的乘积，格式块一律为 `FORMAT_VideoInfo`（`KS_DATARANGE_VIDEO`）：

- 子类型顺序：NV12、YUY2、RGB32（子类型 GUID：RGB32 取 SDK 的 `KSDATAFORMAT_SUBTYPE_RGB32` 同值 GUID，NV12 与 YUY2 按 FOURCC 的 GUID 自定义）。OBS 与相机管线按此优先。
- 模式表：当前信号（已锁定且受支持时）排第一，`AvgTimePerFrame` 用实测帧率 round(10⁷ × FrameDen ÷ FrameNum)；其后是 EDID 当前档位声明的视频模式：1920×1080 的 60、50、30、25、24 Hz，1280×720 的 60、50 Hz，3840×2160 的 60、50、30、25、24 Hz（其中 60 与 50 Hz 仅第 1 档声明），720×480 60 Hz，720×576 50 Hz，640×480 60 Hz（第 0 档 13 个模式，第 1 档 15 个）。当前信号已在表中时不重复：实测帧间隔落在哪一档的容差范围内，那一档就由当前信号替换并保留该档的帧间隔范围；受支持但不在表中的信号排第一，帧间隔范围按实测值加同样的容差。
- 帧间隔：每个模式的 `MinFrameInterval` 与 `MaxFrameInterval` 覆盖该档的两个场频（60 Hz 一档覆盖 60 与 59.94 Hz，30 Hz 一档覆盖 30 与 29.97 Hz，24 Hz 一档覆盖 24 与 23.976 Hz；50 与 25 Hz 只有一个标称值），加 ±0.5% 的容差：`MinFrameInterval` = floor(高场频间隔 × 0.995)、`MaxFrameInterval` = ceil(低场频间隔 × 1.005)。原因：CTA-861 允许像素时钟有偏差，信号源的实际帧率落在标称值两侧（实测 1080p60 的帧间隔是 166 662，低于标称下限 166 666）；容差不使相邻两档重叠（60 档上限 167 668 < 50 档下限 199 000）。`AvgTimePerFrame` 为标称值。
- `biHeight`：三种输出都为正（RGB32 的正号表示自下而上，输出按自下而上写）。`biSizeImage` 按紧密排列计算（NV12 宽 × 高 × 1.5，YUY2 × 2，RGB32 × 4）。
- 信号描述的代号变化后更新设备接口的缓存：一个工作项（`IoQueueWorkItem`，`PASSIVE_LEVEL`）调用 `KsFilterFactoryUpdateCacheData`，使应用重新打开设备时看到新的首选模式；已打开的实例不受影响，它在创建时已换上当时的数据范围。触发有三处：引脚处理函数发现代号变化（`hrx_pin.c`）、`FRAME` 诊断发现代号变化（`hrx_diag.c`）与一个 1 秒周期的检查（`hrx_filter.c` 的定时器 DPC，没有引脚运行时也更新）；三处走同一个排队判定（`hrx_filter.c` 的 `HrxFilterCacheUpdateQueue`），同一代号只更新一次，成功写一行 `filter: cache data updated for generation N`。锁、定时器、DPC 与工作项是设备级资源，添加设备时建立（`hrx_filter.c` 的 `HrxFilterCacheInit`）；第一个过滤器实例的 Create 开动 1 秒检查，最后一个实例的 Close 停检查（清启用标志与目标代号、取消定时器、等排队的 DPC），检查因此只在有过滤器实例的期间运行，没有实例时不排队，实例建立后的检查对当时的代号补一次更新。工作项的上下文是设备上下文。Close 不等在队的工作项：AVStream 调过滤器的 Close 时代持设备互斥体与该过滤器的控制互斥体，`IRP_MN_QUERY_REMOVE_DEVICE`、`IRP_MN_QUERY_STOP_DEVICE` 与 `IRP_MN_SET_POWER` 也要先取同一个设备互斥体再调本驱动的回调 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/device-mutex-in-avstream.md:19-35][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md:20-34]；停用设备时相机应用与 Frame Server 在 PnP 的查询移除通知里关闭过滤器实例，Close 若在这里等一个工作项（`KsFilterFactoryUpdateCacheData` 所需的锁未查到 [推断]），设备互斥体一直被占，查询移除与关机时的进入 D3 都到不了回调，PnP 与关机一起停住。工作项随设备上下文保留，释放设备上下文时（`HrxFilterCacheRelease`，移除回调或信号线程调用，不持设备互斥体）先停检查、清工厂指针，再等它退出，最多 2 秒（`hdmirx/hrx_calc_sigfsm.h` 的 `HRX_CACHE_WORKER_WAIT_MS`）；退出了就释放工作项，到时限仍在运行时写一行原因，工作项与设备上下文都保留不释放（有意泄漏：它退出前还会访问二者）。每次 Close 写一行 `filter: closed, N instance(s) left (cache update worker M active, …)`。

### 交集处理

数据交集由本驱动处理（`KSPIN_DESCRIPTOR_EX` 的 `IntersectHandler`，`hrx_filter.c` 的 `HrxIntersectHandler`）：

- 接受：格式块为 `FORMAT_VideoInfo` 且调用方数据范围长度足够；子类型为三者之一（调用方给通配符时取描述项的子类型）；宽高与模式相同；帧间隔在该模式的容差范围内。调用方的 `AvgTimePerFrame` 为 0 表示不限帧率，按模式的标称值返回。
- 两段式调用：缓冲长度为 0 时返回所需长度与 `STATUS_BUFFER_OVERFLOW`；缓冲不够返回 `STATUS_BUFFER_TOO_SMALL`。
- 返回的格式：调用方给出的宽高与帧间隔；`biSizeImage` 与样本大小按紧密排列重新计算。
- 拒绝时返回 `STATUS_NO_MATCH`（视频头 `biSize` 越过缓冲时返回 `STATUS_INVALID_PARAMETER`），原因写出子类型、宽、高、帧间隔（同一原因只写第一次）。

## HRX-CAP-AVS-PIN 引脚与帧交付

引脚的运行上下文是 `HRX_PIN_CONTEXT`（`hrx.h`，引脚建立时分配并挂进引脚的对象包）：协商格式、单调引脚序号 `PinSerial`、持有的信号代号、转换计划、CPU 工作区、流时间锚点与单调检查状态、本次采集流的帧与丢帧细分统计。纯格式转换耗时 `ConvTiming`、读前缓存维护耗时 `CacheTiming`、处理函数内本帧起点到转换开始的等待耗时 `WaitTiming` 及完成中断到转换开始的调度延迟 `SchedTiming` 四组计数与五档直方图放在设备上下文，成功 `ACQUIRE` 时持 `RingLock` 清零，处理函数同锁累计，`FRAME` 同锁读取，停止采集时的汇总日志一并写出；正常 `STOP` 后保留，避免采集结束后丢失读数。设备上下文的 `DmaOwnerToken` 为非零时表示 DMA 已被独占，引脚仅记自己取得的整数凭据；设备不保存所有者的引脚指针。`RunningPin` 与 `KickState` 仅用于专用高优先级线程唤醒通知与关闭排空，都持 `RingLock` 设与清。不同过滤器实例共享这条 DMA，第二个引脚在 `ACQUIRE` 返回 `STATUS_DEVICE_BUSY`，日志写请求引脚及占用凭据。拒绝实例的 `STOP` 不停止所有者的 DMA。

### 状态

| 切换 | 做什么 |
|---|---|
| `STOP` → `ACQUIRE` | 先等信号线程的帧 DMA 自检让出凭据（自检最长约 200 ms，等待上限 300 ms，[接收控制器](../controller/design.md#就绪结论)的"就绪结论"），再在 `RingLock` 下取得独占所有权，设备资源释放期间拒绝领取；准备 CPU 工作区与映射表，固定工作区仅挂引脚对象包一次。映射表需要增大时先成功分配再替换指针与实际容量，失败保留旧表。登记 `RunningPin` 与 `KickState` 前复核凭据与释放状态，清零四组耗时与五档直方图并按当前 `DmaRunEpoch` 初始化流统计基线，再建转换计划并调用 DMA 的"开始"。准备失败仅清本引脚仍能匹配的所有权，不停止其他引脚。不重置信号锁定起点：开流前信号已稳定满 1 秒时首帧直接交付输入画面；DMA 开始失败仍由原入口写原因，输出无信号帧。计划已建成而"开始"没有打开 DMA（单飞闸 200 ms 内取不到、设备已进入收尾（挡标志置位），或"开始"成功返回却因控制状态不是 `IDLE` 未打开）时置"开始"待重试，进入 `RUN` 后由处理函数重试（见下文"同一代号内的恢复"）；清"已进过 `RUN`"标志 |
| `ACQUIRE` → `PAUSE` → `RUN` | `PAUSE` → `RUN` 时先持 `RingLock` 丢弃 `ACQUIRE` 以来无人取走、留在缓冲环里的完成块（`HrxRingDiscardDone`，不计丢帧；本次 `ACQUIRE` 之后第一次进入 `RUN` 时同时清零缓冲环的完成帧、丢帧与覆盖计数。"第一次"按 `ACQUIRE` 时清、首次进 `RUN` 时置的标志判定（`HrxPinRunEnterFirst`），不按已交出帧数为 0 判定，`RUN` → `PAUSE` → `RUN` 且暂停前一帧也没有交出时不再清零），并把流统计的环计数基线对齐到当前值（`HrxPinStreamStatsSyncBaseline`，不改 `PictureNumber` 与 `DropCount`），使预热期间的环回收不计入本次采集的丢帧；再重置流时间锚点，开启无信号节拍（见下文），并取得参考时钟接口 `IKsReferenceClock`（无法取得时没有参考时钟，不置 `TIMEVALID`） |
| `RUN` → `PAUSE` | 停止无信号节拍：先清节拍的启用标志，再 `KeCancelTimer`，再 `KeFlushQueuedDpcs`；随后持 `RingLock` 把运行期间的环计数同步进流统计。`PAUSE` 期间（以及 `PAUSE` → `STOP` 之间）丢帧属性查询不再同步环计数，暂停期间的环回收不计入丢帧 |
| 引脚建立后的 `SetDataFormat` | 只在 `STOP` 状态记下新格式并改分配器帧描述，下一次 `ACQUIRE` 按新格式建转换计划。离开 `STOP` 后（`ACQUIRE`、`PAUSE`、`RUN`），与当前格式的子类型、宽、高、帧间隔、图像字节数全部相同的请求仍然接受、不改任何字段，写一行 `pin: format set again in state N, same as the current format …`；不同的请求返回 `STATUS_INVALID_DEVICE_STATE`，写一行原因（状态、当前与请求的格式）。原因：AVStream 调用 `SetDataFormat` 时持过滤器控制互斥体，处理互斥体的文档没有列出它，处理函数可能同时按当前格式与转换计划取帧；转换计划与帧 DMA 在 `ACQUIRE` 时已按当前格式建好，运行中改格式会让转换按旧计划写进按新大小分配的帧缓冲；`avshws` 在非 `STOP` 时同样拒绝 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md:30-44][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/processing-mutex-in-avstream.md:18][参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:1266-1289]。进入 `RUN` 之前的第二次设置"If possible, the minidriver should not fail this second format change" [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/data-range-intersections-in-avstream.md:40]，与当前格式相同时不会被拒绝 |
| 任何 → `STOP` | 停节拍；当前整数凭据匹配时先在 `RingLock` 内清 `RunningPin` 并调 `HrxPinKickUnregister` 解除唤醒登记（绝不在持 `Processing Mutex` 的 `SetDeviceState` 内阻塞等待唤醒线程），再停 DMA 并等排队 DPC 结束，随后持 `RingLock` 同步最后一轮环计数、写出含分段五档直方图的 `pin: stop summary` 汇总行，成功后才清占用；非所有者不修改活动通知或 DMA。停止失败保留整数占用并返回原状态，关闭引脚不会遗留所有者指针；再次停止或成功释放设备 DMA 适配器后才能恢复采集。`KeFlushQueuedDpcs` 仅等 DPC，帧缓冲的释放另由活动复制计数与完成事件等待 `Process` 归还，`PKSPIN` 对象的销毁排空由 `KSPIN_DISPATCH.Close`（`HrxPinClose`）在外层 `Filter Control Mutex` 下有界等待完成。释放自己的参考时钟接口并重置时间锚点；CPU 工作区保留至引脚关闭，下次 `ACQUIRE` 复用 |

### 处理函数

处理函数在 `PASSIVE_LEVEL` 运行（不设 `KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING`），进入循环前锁定一次领先边沿流指针，循环内交出后由 `KsStreamPointerAdvance` 推进并保持锁定，丢弃不完整帧或时间戳不符帧时复用当前已锁定的流指针继续取下一帧 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-ksstreampointeradvance.md:60-66][参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:344-508]。每帧的输出地址取领先边沿流指针的 `OffsetOut.Data`：引脚不置 `KSPIN_FLAG_GENERATE_MAPPINGS`，此时它是写出数据的缓冲，与可写字节数 `OffsetOut.Remaining` 同属一组 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/ns-ks-_ksstream_pointer_offset.md:62-74]。`OffsetOut.Data` 为 `NULL` 的帧没有数据区，照 `avshws` 跳过：`DataUsed` 记 0 交出，写一行 `pin: frame data null: …`（同一原因只写第一次）[参考: ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp:354-361]；`OffsetOut.Remaining` 小于图像大小时写一行 `pin: frame size: …` 并返回 `STATUS_PENDING`。其后按以下次序处理：

1. 信号描述的代号与引脚持有的不同时：按"拔插与改分辨率"一节的规则停、建、开；防闪烁的"锁定满 1 秒"持续时长取信号状态机记录的 `SignalLockedSince`。代号未变时按下文"同一代号内的恢复"重试"开始"、处置被错误停止或不出帧的 DMA。输入画面能否交出另要求转换计划已建成、代号已处理、帧 DMA 已打开；任一不满足时按黑帧节拍交黑帧。DMA 开着却不出帧时，没有完成帧的那几轮同样按黑帧节拍交黑帧。
2. 有完成的帧：调用"取帧"并同步环内部丢帧增量；帧标为"可能不完整"时归还并计入 `incomplete` 丢帧、置数据不连续标志，继续取下一帧。
3. 时间戳校验：在像素转换之前，以 `KeQueryInterruptTimePrecise` 为统一时间源计算样本流时间（完成帧与稳定期换黑帧均取 ISR 记录的完成时刻，纯节拍黑帧取黑帧节拍上的时刻，见下文"无信号节拍"）。相邻两个交出样本差小于半个协商帧间隔（例如 1080p60 的 83,333）或发生倒退时不交出该样本，已取的缓冲块经统一入口归还，在 `RingLock` 内按动作记账（`HrxPinRecordTsGuard`）：输入画面帧计入 `ts_guard` 丢帧并置不连续标志；稳定期换黑帧记入 `stabilize_black`；纯节拍黑帧只跳过这一次节拍。后两种不是输入帧的丢失，不计入 `dropped`。
4. 输入画面可交出时：先在 `RingLock` 外对取到的完成块调用 `HrxDmaCacheSyncForCpu` 做整块缓存失效，再直接从可缓存帧缓冲转换到领先边沿的数据区，最后经统一归还入口结束活动复制；CPU 只读帧缓冲，归还前不再做缓存维护（理由见 [帧写入与缓冲的设计](../frame-dma/design.md#HRX-CAP-FDMA-CACHE%20缓存维护)）。尺寸与方向按协商格式处理；输出行距固定为紧密值，`lSurfacePitch` 为 0、正负短值或更长的补齐值时都夹到同一紧密值，RGB32 仍按协商方向自下而上。每帧分别记录纯格式转换 `ConvTiming`、读前缓存失效 `CacheTiming`、从本帧处理起点（首帧取 `HrxPinProcess` 入口时刻，同一循环后续帧取上一帧 `KsStreamPointerAdvance` 返回时刻）到缓存失效开始的等待 `WaitTiming`，以及完成中断到缓存失效开始的调度延迟 `SchedTiming`。
5. 输入画面不能交出（未锁定、不受支持或自信号进入锁定态以来不足 1 秒）时取到的帧：直接向领先边沿写出无信号黑帧，完成块经统一入口归还，在 `RingLock` 内单独记入 `stabilize_black`，不计入 `dropped`。没有完成的帧而黑帧节拍到期（`HrxPinBlackDue`）时同样写出无信号黑帧，已到期的黑帧在同一次处理中逐一交出；画面可交出时不因节拍写黑帧。帧 DMA 每交出一个样本（输入画面或稳定期换黑帧），把下一张黑帧推到该样本采集时刻之后 1.5 个帧间隔（`HrxPinBlackDefer`），DMA 按帧率出帧时黑帧节拍不会到期，稳定期内不会两路交错插入密集黑帧。
6. 都没有：返回 `STATUS_PENDING`，等下一次 `KsPinAttemptProcessing`。
7. 填流头与交出：`DataUsed` 为图像大小；在 `RingLock` 内递增 `PictureNumber`、消费不连续标志并读取 `PictureNumber` 与 `DropCount` 快照：自上一交出样本以来发生过丢帧时，或这是信号代号变化、重开 DMA 之后的第一张输入画面时，置 `KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY`，否则清除复用流头残留的该位（`HrxPinConsumeSampleDiscontinuity`）[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/capturing-video.md:36-43][参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/ns-ks-ksstream_header.md:90]；有参考时钟时填通过校验的 `PresentationTime`、置 `TIMEVALID` 与 `DURATIONVALID`、`Duration` 为帧间隔，没有参考时钟时不置 `TIMEVALID`；`KS_FRAME_INFO` 的 `PictureNumber` 与 `DropCount` 填入上述快照；最后调用 `KsStreamPointerAdvance` 交出该帧。

- 无信号节拍：一个按协商帧间隔触发的定时器 DPC（`KTIMER` 加 `KDPC`，单次到期、DPC 内重排）。DPC 在以下任一情形调用 `KsPinAttemptProcessing`（`HrxPinTickWantsProcess`）：信号未锁定、不受支持或自 `SignalLockedSince` 起锁定不足 1 秒；信号代号与引脚持有的不同（还没有处理）；转换计划未建成或帧 DMA 没有打开；帧 DMA 开着却超过 3 个帧间隔没有 DMA 空闲中断（`HrxPinDmaStall`）。这样应用在没有信号时仍按帧率收到黑色帧，不会因超时关闭设备；代号变化即使错过了通知，也由下一次节拍补上。`RUN` → `PAUSE` 与 `STOP` 的取消次序是先清启用标志、再 `KeCancelTimer`、再 `KeFlushQueuedDpcs`：已排队未运行的 DPC 执行完时标志已清，不会再用已停的引脚。DPC 重排之后原子复查启用标志，闭合与取消次序的交错。
- 黑帧节拍：定时器的到期受系统时钟粒度限制（缺省 15.625 ms），16.67 ms 的相对到期常要等第二个时钟中断，只按到期次数交黑帧会降到约 32 帧/秒。因此黑帧的张数与采集时刻由处理函数按 `NextBlack` 决定（`HrxPinBlackDue`）：节拍从 `RUN` 后第一张黑帧起按协商帧间隔排开，每次处理把已到期的黑帧逐一交出，采集时刻取节拍上的时刻，相邻黑帧的时间戳恰差一个帧间隔；落后超过 4 个帧间隔（例如"停止"等了 500 ms）时不补交积压，从此刻重新排节拍。
- 时间戳约束与规则：当稳定期黑帧在填充后取当前时刻而完成帧取更早的 ISR 时刻、或 DMA 完成帧与节拍定时器双路密集触发时，样本流时间会发生倒退或间隔仅数毫秒；若将倒退样本夹为上一帧加 1（100 ns），从 `10000k tbn` 重标度到 `60 tbn` 时会落入同一整数刻度产生重复 DTS。因此，真实完成帧、稳定期替换黑帧与纯节拍黑帧统一使用 `KeQueryInterruptTimePrecise` 与同一锚点换算：本次 `RUN` 第一个样本到来时，紧邻读取 `IKsReferenceClock::GetCorrelatedTime` 的流时间与精确中断时间，记为一对（`HrxPinTimestampAnchor`），样本的流时间 = 锚点流时间 +（样本时刻 − 锚点中断时间）；第一个样本的结果为负（首帧帧龄大于锚点流时间）时钳为 0，并把锚点流时间向后平移同样的量，使第二个样本起与第一个样本相差真实的采集间隔。不平移时，帧龄大于"锚点流时间 + 半帧"的首帧被钳为 0 后，第二帧与它相差不到半帧，被守护丢弃并计为真实丢帧。平移量不超过首帧帧龄（进入 `RUN` 时已丢弃预热完成块，首帧帧龄约在一个帧间隔以内），即此后的样本最多超前参考时钟这么多。稳定期替换黑帧沿用该完成帧的 ISR 时刻并推迟黑帧节拍，间隔小于半个协商帧间隔或倒退的样本不交出 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/avstream-clocks.md:28][参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-iksreferenceclock-getcorrelatedtime.md:59-69]。

CPU 工作区是固定大小的 `HRX_PIN_WORKSPACE`，由引脚对象包持有一项，仅管理独立分配的行列映射表指针（CPU 直接读取可缓存连续帧缓冲转换）。`MapBytes` 仅记映射表的实际分配容量，本次格式需要量由 `HrxPinMapBytes` 另算。输出格式从 1280×720 改为 1920×1080 时，需要量从 8,000 增至 12,000 字节：`ACQUIRE` 先分配新表，成功后才释放旧表、替换指针并把实际容量改为 12,000；失败保留旧指针和 8,000 容量，不替换对象包项，也不让大计划按虚增容量写 3,000 项。相同或较小格式复用现有容量。对象包释放回调依次释放当前映射表和固定工作区，扩容期间不增删对象包项。[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-ksadditemtoobjectbag.md:66-80][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/processing-mutex-in-avstream.md:18-24]

占用序列 `DmaClaimSerial` 每次取得空闲 DMA 时递增，跳过 0。占用者有三类：采集引脚、`FRAME` 导出与锁定后的帧 DMA 自检，按同一规则领、放（`hrx_calc_pin.h` 的 `HrxPinDmaClaimGated` 与 `HrxPinDmaRelease`，两者都持 `RingLock`）：领到时记下自己的整数凭据，`STOP` 成功之后放回；停止失败时保留凭据，采集与导出都拒绝新的一轮，直到之后某次停止成功或设备释放适配器成功。凭据被占的一方领不到时结果为 `STATUS_DEVICE_BUSY`，日志写对象、凭据与释放状态。`DmaResourceRelease` 在适配器释放开始时置 1、资源与 owner 清理完成后清 0，持 `RingLock` 修改；即使未失效旧引脚的迟到 `STOP` 在等待期间清了 owner，释放中状态仍拒绝新凭据。`ACQUIRE` 登记 `RunningPin` 前再次核对凭据和释放状态，避免释放末尾留下无效运行引脚。成功释放适配器不清序列；释放后的未失效旧引脚凭据不匹配，不能停止新一轮。`HrxDmaAdapterRelease` 在 `DmaOpen` 非零时不设置释放中状态、不等待也不释放资源，停止失败保留的占用不能靠新应用抢占解除。

可缓存连续帧缓冲的生命周期不依赖“设备 STOP/REMOVE 与引脚 `Process` 已由框架串行化”这一未得到直接参考证明的前提。设备上下文在首次 `HrxDmaAdapterInit`、还没有缓冲或引脚处理时一次初始化 `DmaBufferMutex` 与 `DmaCopyDone`，此后不随停止重新初始化。事件是 `NotificationEvent`，初始为置位；它位于非分页设备上下文，手动复位使等待前完成的通知不丢失，并允许多个等待者同时唤醒。[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/defining-and-using-an-event-object.md:15-31][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/introduction-to-mutex-objects.md:15-29]

锁序是 `DmaBufferMutex` → `RingLock`；`HrxDmaStart` 持缓冲互斥体时也可取单飞闸，任何路径都不得持 `RingLock` 取缓冲互斥体、单飞闸或等待事件。`HrxDmaStop` 放单飞闸后，设备释放才取缓冲互斥体，避免反向等待。`KMUTEX` 允许同一线程递归取得，因此开始、缓冲重分和释放可共用入口；每次取得都有对应释放。[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/introduction-to-mutex-objects.md:19-45][参考: ext-src/windows-driver-samples-stream/avstream/avscamera/sys/Mutex.cpp:39-68][SDK: km/wdm.h:23183-23230][SDK: km/wdm.h:23588-23600]

引脚与 `FRAME` 导出的生产取帧路径都经 `HrxDmaRingTake` / `HrxDmaRingReturn`。调用方持 `RingLock`：成功取帧把块改为 `COPYING`、增加 `CopyGate.Active` 并清完成事件；有效归还减少计数，最后一次归还置完成事件。缓存维护、格式转换与诊断写文件都在锁外进行。释放或重新开始先持 `RingLock` 把 `CopyGate.Closed` 置 1，此后不再产生新 `COPYING`，再放锁在 `PASSIVE_LEVEL` 无限等待活动计数归零；等待不设超时，因为超时后仍释放缓冲及其 `MDL` 会造成释放后访问。`HrxDmaStart` 仅在继续打开 DMA 前才复位缓冲环、递增 `DmaRunEpoch`、固定布局并重新打开取帧；缓冲准备已关闭取帧后，后续开始或分配失败保持关闭，旧 `DONE` 块不能在空池或重分期间被取走。正常 `Abort` 不释放池，保留活动块到原路径归还；布局不符、不完整帧、时间戳守护丢弃与黑帧路径都经同一归还入口。

无帧、无节拍、无领先边沿时返回 `STATUS_PENDING`。没有处理数据却返回成功会使 AVStream 立即再次回调，不能把它当作等下一次中断的办法；DMA 完成 DPC、无信号节拍 DPC 与代号变化通知 DPC 在放开 `RingLock` 后调用 `HrxPinRequestProcess` 置位 `PinKickEvent`（`IO_VIDEO_INCREMENT`），唤醒设备启动时建立的专用高优先级系统线程（`LOW_REALTIME_PRIORITY` = 16，经 `IoCreateSystemThread` 创建），在 `PASSIVE_LEVEL` 同步调用 `KsPinAttemptProcessing(Pin, FALSE)` 直接在该高优先级线程上执行 `HrxPinProcess`，消除 `DISPATCH_LEVEL` 下 `KsPinAttemptProcessing(Pin, TRUE)` 排入普通优先级系统工作项被媒体与合成线程抢占引起的数十毫秒延迟尖峰 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/restarting-processing-in-avstream.md:27-29][参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-kspinattemptprocessing.md:56-65]。

建转换计划与开始 DMA 分别读取信号描述，两次读取间可能切换分辨率。取帧时在同一 `RingLock` 内核对计划布局、DMA 布局与该块实际容量；宽高、色彩、Y/UV 行距与偏移、UV 行数或缓冲字节数不符时经统一入口归还、结束活动复制计数并计丢帧，日志列双方字段和值，返回 `STATUS_PENDING`。后续 DMA 完成再次触发处理，下一次复制当前信号描述后会因代号变化重建计划，不按旧计划读取新缓冲。若设备释放正在等待，这次归还同样置完成条件；`COPYING` 的所有权与归还次序不因布局检查改变。

### 交帧率

驱动持续统计应用实际收到的帧，随时一读即得，判据不必为统计专门跑一段采集（`hdmirx/hrx_calc_pin.h` 的 `HrxPinRateRecord`）：

- 处理函数每交出一个样本（输入画面或黑帧）在 `RingLock` 内记一次；窗口里第一个样本只定起点，窗口满 1 秒时结算一份：样本数 ÷ 用时（交帧率）、其中的输入画面数、窗口内单帧格式转换的最长用时、引脚流统计的丢帧增量与缓冲环的 FIFO 上溢增量（帧 DMA 重开时环计数清零，按从 0 起算），存进设备上下文的"最近一秒"，以这一刻为下一窗的起点。
- 按交出的样本计、不按完成中断计：应用归还帧缓冲慢时交帧率低于信号的帧率，读数就是应用收到的帧率；应用关掉之后引脚停止，"最近一秒"作废，读数随之变为没有。
- 读法：诊断属性 `READY` 带出最近一秒的读数与结算距今的毫秒数（`hrxdiag ready` 的第二行 `perf: last second (N ms ago): X fps delivered, input N, conversion max N us, dropped N, fifo overflow N`）；没有应用在采集时为 `perf: last second: none`。
- 停止时另写一行本次 `RUN` 的总数：`pin: stop rate: N sample(s) after the first in T ms (X fps), input N, negotiated interval I`。开发板实测：Edge 一轮的停止汇总 `delivered 7752` 距 `acquired` 310.40 s，合 24.97 帧每秒，而 Edge 在打开约 60 秒时已关窗，引脚 250 秒之后才停；整段的平均值不能代表 Edge 打开期间的帧率，按"最近一秒"读数判读。

### 处理线程与处理器

处理函数由设备级专用唤醒线程同步调用（优先级 16，`LOW_REALTIME_PRIORITY`；DMA 完成 DPC 置位 `PinKickEvent` 唤醒它）。格式转换在这个线程上单线程运行，一帧的耗时取决于线程所在的核：

- RK3588 有 4 个 Cortex-A55（处理器 0～3）与 4 个 Cortex-A76（处理器 4～7）。固件 MADT 的 GICC 项把 A55 的 "Processor Power Efficiency Class" 写为 0，A76 写为 1 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Madt.aslc:55-166]。驱动启动时的日志行写出实际读到的等级表，以它为准。Windows 把它报告为 `PROCESSOR_RELATIONSHIP.EfficiencyClass` [SDK: km/wdm.h:22397-22403]。
- 线程启动前（`HrxPinKickStart`，`PASSIVE_LEVEL`）用 `KeQueryLogicalProcessorRelationship(NULL, RelationProcessorCore, …)` 读处理器组 0 内每个逻辑处理器的等级 [SDK: km/wdm.h:24620-24628]，由 `HrxCpuPickFastest`（`hrx_calc_pin.h`）选出等级最高的一组。等级不全相同时，线程在进入等待循环之前调用 `KeSetSystemGroupAffinityThread` 把自己固定在这一组上，退出前调用 `KeRevertToUserGroupAffinityThread` 恢复 [SDK: km/wdm.h:23397-23413]。本板的结果是亲和性 `0xF0`（处理器 4～7）。
- 读不到等级、所有处理器等级相同（没有大小核之分），或线程没有建成而回退到 AVStream 的异步处理时，不限制亲和性。查询失败写一行 W 级原因（状态码与长度）。
- 理由：同一份 NEON 转换在两类核上的耗时相差约 3 倍（开发板实测见[帧写入与缓冲的设计](../frame-dma/design.md#性能)的"性能"一节），落在 A55 上的帧超过一个帧间隔。只固定处理线程，不改 DPC 与其他线程；A76 上有 4 个处理器可选，一个被优先级更高的线程占住时线程仍可换到另一个。
- 计数：每帧转换前后各读一次当前处理器编号（`KeGetCurrentProcessorNumberEx`），在 `RingLock` 内按结束时所在处理器的等级计入 `fast`（最高等级）或 `slow`（较低等级，或不在处理器组 0 的能效表内），起止编号不同时另计 `migrated`（`HrxConvCpuCountRecord`）。计数在 `ACQUIRE` 清零，停止时写成 `pin: stop conv cpu` 一行。判定按处理器自身的等级而不按亲和性，没有限制亲和性时也能看出转换落在哪一类核上。分带并行时每个条带各计一组（第 0 条带是处理线程，第 i 条带是工作线程 i），空条带不计。

格式转换分带并行（理由与条带规则见[帧写入与缓冲的设计](../frame-dma/design.md#性能)的"性能"一节）：处理线程做第 0 条带，其余条带交给设备级的工作线程池。

- 建立：`Start` 在启动专用处理线程（读出处理器等级）与读开关之后调用 `HrxConvPoolStart`，按 `HrxConvBandCount`（`hrx_calc_pin.h`）计算条带数 n = min(`ConvBands`, 能效等级最高一组核的个数)，至少 1；能效等级最高一组核的个数按 `HrxCpuFastCount`：有大小核之分时数 `FastMask` 的位，所有处理器等级相同时为全部处理器数，读不到等级时为 0（按 1 条带）。随后建立 n − 1 个系统线程，写法与专用处理线程相同：`IoCreateSystemThread`（驱动对象引用保持到线程退出），优先级 `LOW_REALTIME_PRIORITY`，亲和性与专用处理线程相同（`PinKickCpu.FastMask`，为 0 时不限制）。建立结果写一行 `pin: conversion bands …`。
- 建不起来：某个线程建立失败时停在这里，实际条带数 = 已建线程数 + 1，写一行 W 级原因（线程序号、状态码、已建个数）；一个都建不起来时单线程转换，仍然正常工作。取线程对象引用失败时整个池停掉、单线程转换（没有引用就不能有界等待它退出）。
- 同步：每个工作线程有一个"有活"自动复位事件与一个"做完"手动复位事件，全部工作线程共用一个退出事件。工作线程以 `WaitAny` 等"有活"与"退出"，"有活"在前：两者都满足时先做完已派发的工作项。处理函数以比较交换取得派发权（`ConvPoolBusy`）且池可用（`ConvPoolReady`）时才派发；取不到（另一路处理正在用，例如专用线程没有建成而回退到 AVStream 的异步处理）时这一帧单线程转换。派发与等待见[帧写入与缓冲的设计](../frame-dma/design.md#并发与加锁)的"并发与加锁"。
- 退出：`HrxPinKickStop`（`Stop` 与释放设备上下文时调用）先停专用处理线程，再停工作线程：清 `ConvPoolReady`，等派发权回收（正在转换的一帧做完），再置退出事件，按与专用处理线程相同的时限 `HRX_PIN_KICK_WAIT_MS`（2 秒）有界等待每个线程退出。等派发权回收的时限从第一次停止请求起算，等线程退出的时限从退出事件置位起算。派发权到时限仍未回收时不置退出事件（工作线程先退出会让处理线程一直等它的"做完"），线程与设备上下文都保留并写 E 级原因；之后再次停止时，派发权已回收就在这次置退出事件，等线程退出的 2 秒从这次置位起算，不扣除第一次停止已经用掉的时间。某个线程到时限仍未退出时保留它的对象引用、写 E 级原因，设备上下文同样保留（与专用处理线程的处置相同）。下一次 `Start` 发现上一次的工作线程没有退出时不重建，单线程转换并写一行 W 级原因。建池时派发权应为 0；不为 0 说明还有一路处理持有它，不强制清零（会与本次建池并发改写工作项），这次不建池、单线程转换，写一行 W 级原因（只写第一次）。

### 拔插与改分辨率

流运行期间拔线、失锁、重新插回或信号源改分辨率时，引脚保持 `RUN`，流不结束，协商的格式不变（"设计选择"表"采集中不改变协商的格式"一行）。系统的动态格式变化事件只用于硬件编解码器 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/ksevent-dynamic-format-change.md:24]，`avshws` 也没有格式变化的路径，采集引脚不在流中途换格式。

- 谁让引脚处理：信号线程每次发布新的信号描述（代号加 1）之后放闸并通知运行引脚（[接收控制器](../controller/design.md#线程)的"代号变化的通知"，`HrxPinSignalNotify` 排队 `PinNotifyDpc`，DPC 放 `RingLock` 后调 `KsPinAttemptProcessing`）；无信号节拍在代号未处理时也调处理函数（`HrxPinTickWantsProcess`）。两条路都不依赖帧完成中断：无信号时帧 DMA 关着，没有完成中断。
- 怎么处理：规则写成纯函数 `HrxPinStreamRule`（`hdmirx/hrx_calc_pin.h`），输入是引脚持有的代号、上一次建成的计划的源一侧布局（`HeldSource`）、当前信号描述与协商的宽高，输出是模式与"停止 / 重建源一侧 / 开始 / 重开后第一张输入画面置不连续标志 / 是否缩放"几项。只看新信号描述，引脚错过中间的代号（例如从第 4 代直接见到第 6 代）时动作与逐代处理相同。

| 新信号描述 | 动作 | 交出 |
|---|---|---|
| 无信号（拔线、失锁、状态机正在重新配置）、不受支持或无法计算帧布局 | "停止"，不"开始" | 按黑帧节拍持续交黑帧 |
| 锁定，源一侧布局（宽、高、色彩格式、行距、UV 偏移、缓冲大小）与上一次计划相同 | "停止"，按新信号重建计划，"开始" | 锁定满 1 秒前黑帧，之后输入画面；第一张输入画面置 `KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY` |
| 锁定，源一侧布局不同（例如 1920×1080 改为 1280×720） | "停止"，重建源一侧（输出一侧仍为协商的宽高，不同时按最近邻缩放），"开始" | 同上，输入画面是缩放后的画面 |

- "停止"因单飞闸被占返回 `STATUS_DEVICE_BUSY` 时，引脚不接受新代号、照样交黑帧，下一次节拍重来；失败原因写一次。
- 不连续标志：`KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY` 表示这一包之前数据流不连续，下游可能需要复位内部状态 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/ns-ks-ksstream_header.md:90]。重新锁定后的输入画面与此前的画面来自不同的信号，因此第一张置该标志；其间的黑帧不消费它。
- 日志：每接受一次代号变化写一行 `pin: generation <旧> -> <新>: signal locked <0|1> <宽>x<高> (unsupported <原因码> <字段名> <取值>, layout reason <原因码>); <动作>; stop <状态>, plan <0|1>, scaled <0|1>, start <状态>`，动作为 `no signal: dma stopped and not reopened, black frames`、`locked, same source layout: plan rebuilt, dma reopened` 或 `locked, new source layout: source side rebuilt, dma reopened`。
- 过滤器的模式表与设备接口缓存照旧在代号变化后更新，应用重新打开设备时取新的首选模式。

为什么代号变化要单独通知：无信号时帧 DMA 关着，没有完成中断；节拍若只在"交不出输入画面"时调处理函数，重新锁定且锁定已满 1 秒（或锁定时长按别的起点算得已满 1 秒）之后就不再调用，而引脚还持有无信号的那一代、DMA 关着，新的一代无人处理，流停住，之后连黑帧也不再交出。开发板实测：拔线约 9 秒再插回，`ffmpeg` 的帧数一直增加到重新锁定的时刻（拔线期间黑帧仍然交出），此后停住；驱动日志只有拔线那一次代号变化的处理行，重新锁定的那一代没有。因此信号线程在代号变化后直接通知引脚，节拍也在代号未处理或 DMA 未开时调处理函数，锁定时长一律取信号状态机记录的 `SignalLockedSince`。

### 同一代号内的恢复

代号不变时 `HrxPinStreamRule` 不动作；以下三种情形下帧 DMA 没有打开或不出帧，处理函数按 `hdmirx/hrx_calc_pin.h` 的纯函数恢复（`hrx_pin.c` 的 `HrxPinRecoverSameGeneration`，在第 1 步代号处理之后、交帧之前调用；代号变化尚未处理时不做）。不恢复时整段 `RUN` 都只有黑帧，直到下一次代号变化。

| 情形 | 判定 | 处置 |
|---|---|---|
| "开始"没有打开 DMA 而计划已建成：单飞闸 200 ms 内取不到（`STATUS_DEVICE_BUSY`），或"开始"成功返回却按条件未打开（取闸前后控制状态不是 `IDLE`、等闸期间信号变化） | `HrxPinStartNeedsRetry` | 置"开始"待重试；处理函数每隔 200 ms 重试一次（`HrxPinStartRetryDue`），直到 DMA 打开或代号变化。其余失败（帧布局被拒、适配器或中断不可用、缓冲分配失败、访问检查失败）已由"开始"写出原因，同一信号下重试不会成功，不重试 |
| DMA 在引脚没有停它时被关掉：帧 DMA 的 DPC 遇总线错误时在 DPC 里关 DMA（[帧写入与缓冲的设计](../frame-dma/design.md)的"中断与 DPC"一节） | `HrxPinDmaLost`：引脚打开过 DMA 且没有停它，DMA 却已关闭，代号未变 | 同步环计数，立即重试"开始"，计 `error_restart`。环已被"中止"时是信号线程一轮里的"停止 DMA"动作（随后通常发布新代号），同样重试，但不计 `error_restart` |
| DMA 开着、计划已建成，却超过 3 个帧间隔没有 DMA 空闲中断（与这次打开 DMA 的时刻取较晚者为起点） | `HrxPinDmaStall` | 节拍仍调处理函数，按黑帧节拍补交黑帧，时间戳规则不变；满 500 ms 时"停止"DMA，同步环计数，计 `stall_restart`，立即重试"开始"。"停止"闸忙时推后 200 ms 再试 |

- 阈值：3 个帧间隔与 500 ms 都是【推断】。500 ms 取"停止"等最后一次中断的时长，与开发板拔线时 `dma: stop: no interrupt within 500 ms` 一行相同；判定取"超过 3 个帧间隔"与"满 500 ms"的较大者，帧率很低时不把正常的帧间隔判为不出帧。重试间隔 200 ms 取"开始"等单飞闸的最长时长，闸长期被占时处理函数至多一半时间等闸，其余时间仍正常交黑帧【推断】。
- 黑帧的时间戳：最后一帧交出时黑帧节拍已推到它之后 1.5 个帧间隔（`HrxPinBlackDefer`），判为不出帧时从该时刻起按协商帧间隔补交。开发板实测帧间隔 166,666：最后一帧之后第 4 个帧间隔判为不出帧，一次补交 3 张，此后每个帧间隔 1 张，首张与最后一帧相差 249,999，此后相差 166,666，都通过时间戳守护；第 31 个帧间隔满 500 ms，停 DMA 并重新"开始"。
- 恢复之后的第一张输入画面置 `KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY`（与代号变化重开 DMA 相同）。
- 日志：同一原因只写第一次（`pin: dma stall`、`pin: dma stall restart`、`pin: dma stall stop busy`、`pin: dma error stop`、`pin: dma aborted`、`pin: start retry`），次数见停止时汇总行的 `stall_restart` 与 `error_restart`。
- 信号仍锁定而 DMA 不出帧的一个来源是拔线：信号线程要在下一轮才发布无信号的代号，这期间 DMA 开着却没有中断。恢复的作用是这段时间里仍正常交黑帧；新代号发布后按"拔插与改分辨率"停 DMA。

## HRX-CAP-AVS-PROP 属性与诊断

### 标准属性

两个标准属性集都已进入代码：过滤器的自动化表是私有诊断属性集与 `PROPSETID_VIDCAP_VIDEODECODER` 的合成表，引脚的自动化表是 `PROPSETID_VIDCAP_DROPPEDFRAMES`。三个属性都只读，flags 只接受 GET，flags 不符或出参缓冲不足时写一行原因（同一原因只写第一次）：

| 属性 | 返回 |
|---|---|
| `KSPROPERTY_VIDEODECODER_CAPS` | `Capabilities` = `KS_VIDEODECODER_FLAGS_CAN_INDICATE_LOCKED`（只声明"能报告锁定状态"）；`StandardsSupported`、`SettlingTime`、`HSyncPerVSync` 为 0——HDMI 接收没有模拟视频的场频标准，后两项对数字输入没有意义 |
| `KSPROPERTY_VIDEODECODER_STATUS`、`STATUS2` | 信号描述持 `SigLock` 复制一份后判定：`SignalLocked` = 已锁定且受支持（`hrx_calc_sig.h` 的 `HrxSignalUnsupported` 为 NONE：采集能力、帧布局之外，HDR 的 EOTF 与 YCbCr 的 BT.2020 也判为不支持，见[接收控制器的设计](../controller/design.md#时序与色彩格式)）；`NumberOfLines` = 信号的高（未锁定时信号描述已清，为 0）；`STATUS2` 的 `ChromaLock` 随锁定状态——HDMI 的信号锁定后色度与亮度同时可恢复，没有单独的色度锁定态 |
| `KSPROPERTY_DROPPEDFRAMES_CURRENT`（引脚上） | `PictureNumber` 与 `DropCount` 持 `RingLock` 同步当前环计数后从引脚流统计读出，`AverageFrameSize` = 协商的图像大小（分配器帧描述按它分配帧，每帧大小相同） |

### 私有诊断属性集

属性集 GUID 与结构定义在 `hdmirx/hrx_diag.h`，驱动与 `hrxdiag` 共用。改变状态的属性仅接受管理员发起的请求：处理函数取请求者的令牌，`SeTokenIsAdmin` 为假时返回 `STATUS_ACCESS_DENIED` 并写一行。

所有属性都只支持 `KSPROPERTY_TYPE_GET`。`SET` 请求的属性数据由调用者从**输入**缓冲交给处理函数，`ks.sys` 不把调用者的出参缓冲交给处理函数，也不把它回写：开发板实测，`hpd on` 与 `edid write` 被驱动拒绝（日志分别写 `STATUS_DEVICE_NOT_READY` 与 `STATUS_DEVICE_DATA_ERROR`）时，工具读到的出参缓冲是全 0，出参的 `Result` 因此永远是 0，看起来像成功。改变状态的属性改为把参数作为紧跟 `KSPROPERTY` 的 4 字节专属输入、出参结构照 `GET` 返回（与 `PROBE` 同一做法）：`PROBE` 的 `GET` 带入参在开发板上一直是通的，出参结构仍然返回。`POWER`、`PROBE`、`HPD` 与 `EDID_WRITE` 这四个请求因此在实现上都是"读"，名字保留属性表的叫法。

属性请求的输入缓冲是 `KSPROPERTY` 后紧跟属性专属输入：`KSPROPERTY` 占 24 字节（GUID 16、`Id` 4、`Flags` 4），属性表的 `MinProperty` 取它的长度 [SDK: shared/ks.h:114-129][SDK: shared/ks.h:2670-2685]。`ks.sys` 把请求的输入与输出缓冲核对后以系统地址交给处理函数：`KsPropertyHandler` 承担属性请求的访问核对 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspropertyhandler]，`IOCTL_KS_PROPERTY` 虽然定义为 `METHOD_NEITHER`，属性数据仍由 `ks.sys` 探测后交出 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ni-ks-ioctl_ks_property] [推断]。因此处理函数只核对 `InputBufferLength` 是否容得下 `KSPROPERTY` 加专属输入（`hrx_diag.h` 的 `HRX_DIAG_KSPROPERTY_SIZE` 与 `HrxDiagInputOffset`），不对缓冲做用户地址探测：`ProbeForRead` 只接受用户地址，对系统地址会抛异常（开发板实测：28 字节请求的专属输入被探测时抛 `0xC0000005`）。输入不足时属性请求返回 `STATUS_INVALID_PARAMETER`，日志写出请求的长度与所需长度；多出的字节不参与。

| 属性 | 方向 | 入参 | 出参 | 说明 |
|---|---|---|---|---|
| `STATE` | 读 | 无 | 驱动版本、资源与映射、开关、接收控制器状态、快照（29 个寄存器与"已读"掩码）、各计数 | 任何时候 |
| `LOG` | 读 | 起始位置 | 日志正文、下一位置 | — |
| `POWER` | 读（带入参） | 1 上电、0 下电 | 结果 `NTSTATUS`、失败步号与读数 | 管理员 |
| `PROBE` | 读（带入参） | 模式：0 上电后立即下电；1 在两者之间读只读探测的 11 个寄存器 | 三次快照、11 个读数、结果 | 管理员；原为 `OFF` 时探测后下电 |
| `EDID` | 读 | 无 | 回读的 256 字节、最近一次写入的档位 | 管理员；需已上电 |
| `EDID_WRITE` | 读（带入参） | 档位 | 结果、第一个不符的偏移 | 管理员；需已上电 |
| `HPD` | 读（带入参） | 1 置位、0 撤销 | 结果、操作后的电平 | 管理员；需已上电 |
| `FIVEV` | 读 | 无 | 结果、去抖结果、10 个采样、GPIO 中断计数、是否轮询 | — |
| `SIGNAL` | 读 | 无 | 状态机状态、是否由状态机管理、信号描述的全部字段、最近一次的原始读数、三个锁定条件、连续失败次数、未锁定原因与进入当前状态以来的毫秒数 | 只读；开关为 0 且已上电时读一次接收控制器并解析，不写寄存器；未上电时结果为 `STATUS_DEVICE_NOT_READY` |
| `FRAME` | 读（带入参） | 模式：0 只读计数；1 导出一帧；2 导出并对照转换 | 缓冲环的七个计数与两个事件计数、缓冲池的布局与块数；模式 1 另导出一帧：按引脚的同一规则领取 DMA 占用凭据、开始 DMA、等第一个完成帧（最多 2 秒）、把整块缓冲写成 `C:\rock5t\hdmirx\frames\frame-<序号>.bin`、读回"开始"后的六个寄存器，出参带导出帧的序号、时刻与文件路径；模式 2 在同一流程里另等第二块完成帧，对第一块数毒值残留并算覆盖率、行差、越界与网格哈希，对两块比像素，源是 BGR24 时再用同一份 `hrx_conv.c` 生成 NV12、YUY2、RGB32 三份并写文件 | 模式 0 只读；模式 1、2 管理员；需 DMA 的占用凭据未被占用（采集引脚或其他导出持有时结果为 `STATUS_DEVICE_BUSY`）；模式 2 的转换对照在画面在动或源不是 BGR24 时不导出（工具判 `SKIP`） |
| `DDC` | 读 | 无 | 结果、状态与 HPD 电平、DDC 两脚的 4 个引脚寄存器、DDC 从机相关的 10 个接收控制器寄存器 | 引脚任何时候；接收控制器一段需已上电 |
| `READY` | 读 | 无 | 就绪结论的代码、画面与音频两项、一行英文结论（640 字节）、引脚最近一秒的交帧率、输入画面数、转换最长用时、丢帧与 FIFO 上溢增量及结算距今的毫秒数；版本 2 另带信号与音频代号、状态转换总数、调试开关的剩余毫秒数与驱动计数（808 字节，`hdmirx/hrx_diag.h` 的 `HRX_DIAG_READY`） | 只读，不要求管理员，不访问硬件；结论的判定见[接收控制器](../controller/design.md#就绪结论)的"就绪结论"，读数见上文"交帧率" |
| `EVENTS` | 读 | 无 | 驱动计数、信号与音频代号、拷出时的中断时刻、调试开关的剩余毫秒数与最近 32 次状态转换（2192 字节，`HRX_DIAG_EVENTS`） | 只读，不要求管理员，不访问硬件；计数与环见[接收控制器](../controller/design.md#计数、事件环与调试开关)的"计数、事件环与调试开关" |
| `DEBUG` | 读（带入参） | 秒数：0 关；1～600 打开；0xFFFFFFFF 只查询 | 是否开着、剩余毫秒数、最近一次打开的秒数（24 字节，`HRX_DIAG_DEBUG`） | 开与关要管理员，查询不要求；不访问硬件、不写注册表、不重启设备，到期自动关 |
| `REPLUG` | 读（带入参） | 8 字节：低电平毫秒（按 143～2000 规整）+ EDID 变体号（0 = EdidProfile，1～5） | 结果、变体、低电平、撤销/置位/失锁/重锁/就绪时刻、序号与代号、两块校验和、解析结果与档位（64 字节，`HRX_DIAG_REPLUG`，结构版本 1） | 管理员；开关 `HdmiRxEnable` 为 1 且有信号线程时允许（与其它改变状态的请求不同，本属性不经过 `HrxDiagSwitchBusy`）；由信号线程持单飞闸执行一次 HPD 脉冲；handler 只登记参数并等完成事件 `ReplugDoneEvent` 或退出事件 `SigExitEvent`，不取 `HrxDiagPowerInFlight`；等完成事件的上限 `HRX_REPLUG_WAIT_MS` 为 6000 ms，设备停止、移除或进入 D3 时返回 `STATUS_CANCELLED` |

- 属性号：`STATE` 0、`LOG` 1、`POWER` 2、`PROBE` 3、`EDID` 4、`HPD` 5、`FIVEV` 6、`EDID_WRITE` 7、`SIGNAL` 8；`FRAME` 是 9；`DDC` 是 10（先于 `SIGNAL`、`FRAME` 实现，不占它们的号）；`PHY` 11、`DDC_RESET` 12、`AUDIO` 13、`READY` 14、`EVENTS` 15、`DEBUG` 16、`REPLUG` 17。`EDID` 与 `EDID_WRITE` 共用一个出参结构，读与写分成两个属性号，因为同一个属性号没法既不带入参（读）又带入参（写）。
- 处理函数在 `PASSIVE_LEVEL` 调用接收控制器模块的函数，返回值放进出参的 `Result`，属性请求本身返回成功；入参不合法时属性请求返回 `STATUS_INVALID_PARAMETER`，日志写出字段与取值。改变状态的诊断操作（上电、下电与探测）经单飞闸互斥，共享字段的拷入拷出持 `CtlLock`；`REPLUG` 是例外，它由信号线程执行、handler 只等完成/退出事件（见上表）。

### hrxdiag

`tools/hrxdiag.ps1`（PowerShell 7，管理员），经 `SetupDiGetClassDevs` 找到私有类别的接口路径，打开过滤器，以 `IOCTL_KS_PROPERTY` 发送请求，解码后打印英文结果：

| 命令 | 属性 | 退出码 |
|---|---|---|
| `hrxdiag state` | `STATE` | 0 成功 |
| `hrxdiag log [-Follow]` | `LOG` | 0 |
| `hrxdiag power on`、`hrxdiag power off` | `POWER` | 结果为成功时 0，否则 1 |
| `hrxdiag probe <0或1> [次数]` | `PROBE` | 全部成功时 0；打印每次的读数与汇总 |
| `hrxdiag edid write [档位]` | `EDID_WRITE` | 回读一致时 0，否则 1 |
| `hrxdiag edid read` | `EDID` | 结果为 0 时 0，否则 1；打印结果、档位、256 字节与解码，失败时不打印字节 |
| `hrxdiag hpd on`、`hrxdiag hpd off` | `HPD` | 结果为成功时 0，否则 1 |
| `hrxdiag replug <毫秒> [变体]` | `REPLUG` | 结果为 0 时 0，否则 1；变体 0 = EdidProfile、1～5 五种变体；由信号线程执行 HPD 脉冲并打印 `REPLUG ...` 一行 |
| `hrxdiag 5v` | `FIVEV` | 结果为成功时 0；未上电或采样失败时 1 |
| `hrxdiag ddc` | `DDC` | 引脚已读且接收控制器一段成功时 0，否则 1 |
| `hrxdiag signal` | `SIGNAL` | 结果非成功时 1；已锁定时 0，未锁定时 2；末尾另打印 `READY` 的三行 |
| `hrxdiag ready` | `READY` | 就绪时 0，不就绪时 2；打印 `verdict: <结论>`、`perf: last second …` 与 `readycode code=<代码> video=<画面> audio=<音频> rate_age_ms=<毫秒或 ->` 三行，第三行是同一出参里结论与读数的数值，判据脚本按它分类（`state` 末尾同样打印；驱动没有该属性时打印 `verdict: not available (…)`）；版本 2 另打印第四行 `counters …`（驱动计数） |
| `hrxdiag events` | `EVENTS` | 0；打印计数一行、`events count= total= now=` 一行与最近 32 次状态转换各一行 |
| `hrxdiag debug`、`hrxdiag debug on [秒数]`、`hrxdiag debug off` | `DEBUG` | 0；不带参数只查询，`on` 打开 1～600 秒（缺省 10），`off` 关闭；打印一行说明与 `debugstate active= remaining_ms= seconds=` |
| `hrxdiag dump` | 只读的各属性与 `LOG` | 日志环读出时 0，否则 1；依次打印 `state`、`signal`、`ready`、`5v`、`ddc`、`frame stats`、`audio`、`events` 与日志环的末 200 行，每段以 `dump: <段> begin`、`dump: <段> end exit=<该段的退出码>` 包住 |
| `hrxdiag frame [stats]` | `FRAME` | 结果为 0 时 0，否则 1；`stats` 打印计数与缓冲池现状（模式 0，不需要管理员），不带参数导出一帧（模式 1，管理员）并把 `.bin` 转成同名 `.bmp`（BGR24 为 24 位自下而上，NV12、NV16、NV24 只取 Y 平面为 8 位灰度） |

- 找不到设备时打印 `hrxdiag: device not found (ACPI\RKCP3008)` 并以 3 退出。
- 出参结构的版本与大小核对不符时打印一句说明并以 1 退出，不再解码。核对函数只返回这句话，不把说明与布尔值一起输出：写在 `if (-not ...)` 的条件里时 `-not` 取到的是一个非空数组、恒为假，版本与大小不符的响应会被当成成功解码（开发板实测：`SET` 请求的全 0 出参被当成 `STATUS_SUCCESS`）。
- `hrxdiag edid read` 的 256 字节每行 16 字节，行首是该行第一个字节的十六进制偏移（`0000`、`0010`……），不是行号乘 16 之后再拼一个 `0`（后者会写成 `00`、`160`、`320`……）。
- `probe 0` 判"下电后的快照与上电前相同"时排除 `SYS_GRF 0x384` 与 `GPIO2 0x070`（`hrx_diag.h` 的 `HrxDiagSnapCompareSkip`，下标 20 与 28）：这两项是实时输入状态，上电序列不写它们，两次读数可以不同（开发板实测：`probe 0 20` 有 15 次判为不同，43 份快照里上电下电前后变化的只有这两项）。比较的行只写这两项的名字，不写两次的取值（它们不参与比较）。主机单测用同一组下标与同一份开发板快照核对。

## 并发与加锁

- 诊断属性与信号线程经 `CtlLock` 互斥。设备 STOP/REMOVE 与引脚 `Process` 对可缓存连续帧缓冲及其 `MDL` 的生命周期同步由本驱动内部的 `DmaBufferMutex`、`CopyGate` 和 `DmaCopyDone` 闭合，不把冲洗排队 DPC 或未经直接参考证明的框架串行化视为释放依据。
- 处理函数不取 `CtlLock`；它仅读信号描述（持 `SigLock` 复制一份）与帧缓冲环（经帧写入与缓冲的函数）；"取帧""归还"与引脚流统计 `Stats` 的全部读写持 `RingLock`（闭合引脚处理函数、停止汇总与丢帧属性查询的多核并发），持锁期间不复制、不睡眠。设备上下文的运行引脚指针 `RunningPin` 与专用唤醒状态机 `KickState`（`hrx_calc_pin.h` 的 `HRX_PIN_KICK_STATE`）持 `RingLock` 设与清：
  - 专用高优先级唤醒线程在 `RingLock` 内检查 `RunningPin` 非空并经 `HrxPinKickAcquire` 取得本引脚单调序号 `PinSerial` 的活动占用、清除 `PinKickDoneEvent`，放开 `RingLock` 后在 `PASSIVE_LEVEL` 调用 `KsPinAttemptProcessing(Pin, FALSE)`（内部获取 `Processing Mutex`），返回后再持 `RingLock` 调 `HrxPinKickRelease` 归还占用并置位 `PinKickDoneEvent`。
  - `HrxPinSetDeviceState` 运行期间 AVStream 已持有 `Filter Control Mutex` 与非递归的 `Processing Mutex` [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md:30-46][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/processing-mutex-in-avstream.md:18-24]；因此在 `KSSTATE_STOP`（及 `KSSTATE_PAUSE`）中只在 `RingLock` 内清除 `RunningPin` 与 `HrxPinKickUnregister`，绝不在 `SetDeviceState` 内等待唤醒线程完成 `KsPinAttemptProcessing`（否则与等待 `Processing Mutex` 的唤醒线程发生死锁；且此时 `PKSPIN` 仍存活，离开 `RUN` 时 AVStream 已先关闭处理控制门）。
  - `KSPIN_DISPATCH.Close`（`HrxPinClose`）在引脚已停止、仅持有外层 `Filter Control Mutex`（不持 `Processing Mutex`）时运行 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nc-ks-pfnkspinirp.md:69]；若 `HrxPinKickIsActiveFor` 显示唤醒线程仍在对该引脚序号执行 `KsPinAttemptProcessing`，则按 AVStream 正向锁序 `Device Mutex -> Filter Control Mutex -> Processing Mutex` 有界等待 `PinKickDoneEvent`（`HRX_PIN_KICK_DRAIN_WAIT_MS` = 2000 ms，经 `HrxPollStep` 判定，超时写警告原因行），确保 `PKSPIN` 销毁后无悬垂访问。设备停止与移除时经 `HrxPinKickStop` 有界等待唤醒线程退出（`HRX_PIN_KICK_WAIT_MS` = 2000 ms，超时写原因行并保留设备上下文）。
  - 无信号节拍的 DPC 持 `RingLock` 读 `RunningPin`，持 `SigLock` 读信号描述，再原子读节拍的启用标志；启用标志先清后取消定时器，DPC 在重排之后原子复查（见"引脚与帧交付"）。代号变化的通知 DPC（`PinNotifyDpc`，信号线程放闸之后排队）同样持 `RingLock` 读 `RunningPin`、放锁之后调 `HrxPinRequestProcess` 唤醒专用线程；信号线程排队时不持 `RingLock` 与 `DmaBufferMutex`，锁序 `DmaBufferMutex` → `RingLock` 不变。
- 设备接口缓存的更新：1 秒周期的检查 DPC 持 `SigLock` 复制信号描述后比较代号，与引脚处理函数、`FRAME` 诊断共用 `hrx_filter.c` 的排队判定。排队判定与最后一个过滤器实例关闭时的"停检查"经设备上下文的 `CacheLock` 互斥——排队方在锁内占住"在队"标志并递增在队计数，关闭方在锁内清启用标志、取消定时器、等排队的 DPC 执行完，再等在队计数回 0 才释放工作项：不会留下在队却无人运行的工作项，也不会释放仍在队的工作项。
- `Stop` 先停止帧 DMA，再走控制器的收尾序列：停止信号线程并等它退出（最多 2 秒）、撤销 HPD、下电。次序与线程不在时限内退出时的处置见 [控制器的设计 › 上电与下电](../controller/design.md#HRX-CAP-CTRL-PWR%20上电与下电) 的"调用者"一小节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| AVStream 小端口驱动，安装类 `Camera`，注册三个标准类别 | 当设备注册在 `KSCATEGORY_VIDEO_CAMERA` 时，相机应用与 Frame Server 能枚举它；同时注册另两个类别时，OBS 等 DirectShow 应用也能枚举。因此采用 AVStream 并注册三个类别 | 只注册 `KSCATEGORY_VIDEO_CAMERA`（DirectShow 应用看不到）；用户态虚拟相机（需要另一个内核接口取帧，DirectShow 应用看不到） | 2026-11-02 | [设备接口类别与 INF](../../../external/windows-capture/README.md#设备接口类别与%20INF) |
| 采集中不改变协商的格式；无信号或尺寸不符时仍按帧率输出 | 当信号在采集中变化时，Frame Server 与 ksproxy 是否支持采集引脚的动态格式变化未查到，OBS 拒绝子类型变化。因此协商的格式在运行期间不变，信号状态另经属性报告，应用重新打开设备即得到新的首选模式 | `KSSTREAM_HEADER_OPTIONSF_TYPECHANGED`；信号变化时以错误结束流 | 2026-11-02 | [采集中的格式变化与信号状态](../../../external/windows-capture/README.md#采集中的格式变化与信号状态) |
| 数据范围列出 EDID 声明的全部模式 | 当应用保存了分辨率（例如 OBS 的自定义分辨率）而设备不再列出它时，应用无法打开设备。因此列出 EDID 声明的模式，不只列出当前信号 | 只列出当前信号的模式 | 2026-11-02 | [OBS](../../../external/windows-capture/README.md#OBS) |
| 诊断经私有 KS 属性集 | 当驱动由 `ks.sys` 接管分派表时，另建控制设备会增加一套生命周期。因此诊断请求作为过滤器上的属性发送 | 另建控制设备对象与 IOCTL | 2026-11-02 | [AVStream 小端口驱动](../../../external/windows-capture/README.md#AVStream%20小端口驱动) |
| 先只注册私有类别，引脚完成后加相机的三个类别 | 当过滤器没有引脚却注册了相机类别时，相机应用会列出一个无法打开的相机。因此引脚完成之前只注册私有类别，引脚与帧交付进入代码后（现状）四个类别一起注册 | 一开始就注册三个类别 | 2026-11-02 | [推断] |
