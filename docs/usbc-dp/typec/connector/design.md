# Type-C 连接器驱动的设计

本文件写连接器驱动的结构、ACPI 节点、FUSB302 到端口控制器接口（TCPCI）的映射、中断与请求的处理、5V 供电规则、交替模式通知的处理、与 GPU 内核驱动之间的接口，以及设计选择。

## 概述

连接器驱动 `rk3588usbc.sys` 是一个 KMDF 驱动，绑定测试 ACPI 表里的设备 `\_SB.USBC`（`ACPI\RKCP3007`），作为系统自带 UcmTcpciCx 的客户端运行：

- UcmTcpciCx 运行 Type-C 状态机、PD 协议层与策略，向本驱动发硬件请求。本驱动把请求译成 FUSB302 的 I2C 读写、5V 开关的 GPIO 写与组合 PHY 的设置，把 FUSB302 的中断译成告警交回 UcmTcpciCx。
- 组合 PHY 的代码（[USB 与 DP 组合 PHY](../usbdp-phy/README.md)，`DPA-TC-PHY`）编进同一个驱动，由本驱动在插头方向与引脚分配确定时调用。
- 本驱动向 GPU 内核驱动提供一个内核接口：DP 的连接状态、HPD 与引脚分配的事件，以及 PHY 的 DP 侧操作（上电、设速率、设摆幅）。

```
UcmCx ── UcmTcpciCx ──硬件请求──▶ rk3588usbc.sys ──I2C（rk3xi2c）──▶ FUSB302
                     ◀──告警────        │  ├─GPIO（rk3xgpio）──▶ 5V 开关、SBU 偏置
                                         │  ├─MMIO──▶ 组合 PHY0、GRF、CRU
                                         │  └─内核接口──▶ GPU 内核驱动（DP 目标）
```

## 组成

| 微模块 | 文档号 | 职责 |
|---|---|---|
| 设备与资源 | `DPA-TC-CONN-DEV` | 驱动入口、ACPI 资源解析、SPB 与 GPIO 目标、UcmTcpciCx 注册、电源回调 |
| FUSB302 与 TCPCI 映射 | `DPA-TC-CONN-MAP` | 每个硬件请求对应的 FUSB302 读写；CC 状态、电源状态、故障状态的生成 |
| 中断与告警 | `DPA-TC-CONN-ALERT` | 中断处理、告警数组的组装、PD 消息的接收 |
| 供电 | `DPA-TC-CONN-VBUS` | 5V 开关、VBUS 检测、VCONN、启动与停止时的供电规则 |
| 交替模式 | `DPA-TC-CONN-ALT` | 交替模式五个通知的处理、SBU 偏置、调用组合 PHY、生成 DP 事件 |
| 与 GPU 内核驱动的接口 | `DPA-TC-CONN-IF` | 设备接口、接口查询、事件通知与状态查询 |
| 日志与诊断 | `DPA-TC-CONN-DIAG` | 日志环、诊断请求、`usbcdiag` 工具 |

## DPA-TC-CONN-DEV 设备与资源

### ACPI 节点

节点写在本项目的测试 ACPI 表里（与 `\_SB.GPU0` 同一张表，见"设计选择"）：

```
Device (USBC) {
  Name (_HID, "RKCP3007")
  Name (_UID, 0)
  Name (_CRS, ResourceTemplate () {
    I2cSerialBusV2 (0x22, ControllerInitiated, 400000, AddressingMode7Bit, "\\_SB.I2C4", 0, ResourceConsumer, , Exclusive)
    GpioInt (Level, ActiveLow, Exclusive, PullNone, 0, "\\_SB.GPI3", 0, ResourceConsumer) { 12 }
    GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly, "\\_SB.GPI2", 0, ResourceConsumer) { 14 }
    GpioIo (Exclusive, PullNone, 0, 0, IoRestrictionOutputOnly, "\\_SB.GPI0", 0, ResourceConsumer) { 20, 21 }
    Memory32Fixed (ReadWrite, 0xFED80000, 0x00010000)
  })
  Device (CON0) {
    Name (_ADR, 0)
    Name (_UPC, Package () { 0x01, 0x09, 0, 0 })
    Name (_PLD, Package () { Buffer (0x14) { … } })
    Name (_DSD, Package () {
      Buffer (0x10) {
        0x62, 0x6E, 0x85, 0x6B, 0xF4, 0x40, 0x88, 0x46,   // 前三个字段 6b856e62、40f4、4688，小端
        0xBD, 0x46, 0x5E, 0x88, 0x8A, 0x22, 0x60, 0xDE    // 后两个字段 bd46、5e888a2260de，小端
      },
      Package () { … }
    })
  }
}
```

- `_DSD` 的 UUID 写成 `Buffer (0x10) { … }`，不用 `ToUUID()`：iasl 20230628 对该 UUID 出 Remark 2184，本表编译要求 0 Remarks（`tools/build-ssdt.ps1` 的 `0 Errors, 0 Warnings, 0 Remarks` 断言）。字节按 UUID 各字段小端排列，`acpi/gpu0-ssdt.asl` 的 `_DSD` 与此相同。

| 资源 | 用途 | 依据 |
|---|---|---|
| `I2cSerialBusV2` 0x22，`\_SB.I2C4`，400 kHz | FUSB302 | 地址与总线见 [platform.md](platform.md#FUSB302%20与%205V) |
| `GpioInt` `\_SB.GPI3` 12，电平、低有效、不加内部上下拉 | FUSB302 的 `INT_N` | `GPIO3_B4`；板上已有 10 kΩ 上拉到 1.8 V |
| `GpioIo` `\_SB.GPI2` 14，输出 | 5V 开关 | `GPIO2_B6` |
| `GpioIo` `\_SB.GPI0` 20、21，输出 | SBU1、SBU2 的直流偏置 | `GPIO0_C4`、`GPIO0_C5` |
| `Memory32Fixed` `0xFED80000`，`0x10000` | 组合 PHY0 的 PCS 与 PMA | [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#地址与相关块) |

- GRF 与 CRU 是几个驱动共用的块，不写进资源，本驱动按固定地址映射（与 GPU 内核驱动相同的做法）。本驱动对它们仅做高 16 位写使能的写入，不做读改写，因此与 GPU 内核驱动之间没有写冲突。
- 能力表（`CON0` 的 `_DSD`）：

| 能力 ID | 取值 | 理由 |
|---|---|---|
| 1 工作方式 | `4`（DRP） | 本板既要向受电设备供电，也要接受向外供电的显示器；见"设计选择" |
| 2 供电电流 | `4`（3.0 A） | 设备树的供电能力为 5 V、3 A |
| 3 音频附件 | 0 | 没有模拟音频通路 |
| 4 PD | 1 | — |
| 5 电源角色 | `3`（受电与供电） | 同能力 ID 1 |
| 6 供电 PDO | `Package (0x01) { 0x0401912C }`，包内一个 PDO 元素：固定 5 V、3 A、支持 USB 通信 | 与开发板实测的 Armbian 设备树相同（`source-pdos = <0x401912c>`） |
| 7 受电 PDO | `Package (0x01) { 0x04019064 }`，包内一个 PDO 元素：固定 5 V、1 A、支持 USB 通信 | 与开发板实测的 Armbian 设备树相同（`sink-pdos = <0x4019064>`）。本板不从这个口取电，见 [platform.md](platform.md#FUSB302%20与%205V) |
| 8 交替模式 | SVID `0xFF01`，Mode `0x00001C46` | DFP_D、DP 1.3 信号、插座、支持引脚分配 C、D、E；按 DP 能力 VDO 的位组成 [推断]，见 [Type-C、PD 与 DP 交替模式](../../../external/typec-pd/README.md#DP%20能力%20VDO) |

- 节点不写 `_DEP`。原因：`_DEP` 要引用固件 DSDT 里的 `\_SB.I2C4` 等对象，这要在表里声明 `External`；本项目的测试表不使用 `External`（`acpi/gpu0-ssdt.asl` 的文件头注释）。I2C 资源与 GPIO 资源里的控制器路径是字符串，不需要 `External`。因此本驱动打开 I2C 目标失败时（I2C 控制器尚未启动），在进入 D0 与每次诊断请求时重试打开，并写一行日志 [推断]。
- `_UPC` 类型 `0x09`。`_PLD` 为 20 字节缓冲（物理位置描述符版本 2 的长度），组号 0、组内位置 1：按 Windows 的 `ACPI_PLD_BUFFER` 字段布局，组号占第 9 字节 bit7 与第 10 字节 bit6:0，组内位置占第 10 字节 bit7 与第 11 字节 bit6:0，因此第 10、11 字节为 `0x80`、`0x00`，系统的连接器 ID 为 1。固件的 `XHC0` 没有根集线器端口的 `_PLD`，UcmCx 无法把这个连接器与 xHCI 的端口对应，后果仅是系统的 USB 提示无法指向具体端口 [推断]。补上 `XHC0` 的端口节点归 ACPI 表模块，见"与其他模块的接口"。

### 驱动入口与电源

1. `EvtDriverDeviceAdd`：调 `UcmTcpciDeviceInitInitialize`，建 WDFDEVICE，调 `UcmTcpciDeviceInitialize`；建诊断用的设备接口。
2. `EvtDevicePrepareHardware`：按类型取资源（1 个 I2C 连接、1 个 GPIO 中断、2 个 GPIO 输出连接、1 块内存）。缺任何一项时失败，日志写出缺的资源类型与已取到的个数。打开 SPB 与两个 GPIO 目标（打开失败时按上一节重试）；映射 PHY 窗口与 GRF、CRU；建中断对象（`PassiveHandling` = TRUE）。在 `EvtDevicePrepareHardware` 里建中断时，`WDF_INTERRUPT_CONFIG` 的 `InterruptRaw` 与 `InterruptTranslated` 必须取 `_CRS` 的中断描述符：两者为 `NULL` 时 `WdfInterruptCreate` 回 `STATUS_INVALID_DEVICE_STATE`（`0xC0000184`），中断建不起来 [SDK: wdf/kmdf/1.15/wdfinterrupt.h:226-227][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfinterrupt/nf-wdfinterrupt-wdfinterruptcreate][参考: wdf/interruptobject.cpp:461-466]。建失败时插入检测退到定时轮询：进入 D0 后每 200 ms 读一次 FUSB302 的三个中断寄存器，运行与中断回调相同的状态机，日志写明退到轮询；中断对象可用时定时器不运行。框架在 `EvtDeviceReleaseHardware` 时删掉 `PrepareHardware` 期间建的中断对象，下一次 `PrepareHardware` 重新建 [参考: wdf/pnpstatemachine.cpp:3705-3708][参考: wdf/interruptobject.cpp:806-808]。
3. `EvtDeviceD0Entry`：
   1. 5V 开关写低（见 `DPA-TC-CONN-VBUS`）。
   2. FUSB302 软复位，`POWER` 写 `0xF`，读 `DEVICE_ID`；读不到或高 4 位不是 `0x8` 时不做第 5 步，日志写出读到的值。设备仍然启动：诊断请求要在这种情况下可用，否则无从查明原因。
   3. 两根 CC 断开（软复位后的缺省是都出 Rd，角色要等系统写 `ROLE_CONTROL`）；屏蔽全部中断，清三个中断寄存器。
   4. 读组合 PHY 的现状写日志并接管（`DPA-TC-PHY` 的只读探测）。
   5. 填端口控制器的身份与能力，调 `UcmTcpciPortControllerCreate`；建硬件请求队列，`UcmTcpciPortControllerSetHardwareRequestQueue`；`UcmTcpciPortControllerStart`。
   6. 启用给 GPU 内核驱动的设备接口。
   - 中断对象不在这里打开。框架在 `EvtDeviceD0Entry` 返回之后连接并打开中断对象；离开 D0 时先关闭并断开中断对象（等正在运行的中断回调与它的工作项返回），再调 `EvtDeviceD0Exit` [参考: wdf/interruptobject.cpp:1405-1418]。
   - 驱动不调 `WdfInterruptDisable`、`WdfInterruptEnable`：中断对象的连接、打开、关闭与断开都由框架在进入、离开 D0 时做。
4. `EvtDeviceD0Exit`：`UcmTcpciPortControllerStop`；5V 关；HPD 模拟位写低；SBU 偏置两脚写低；通知 GPU 内核驱动"连接器不可用"；FUSB302 软复位。不关中断对象：框架在此之前已关闭并断开它。
5. `EvtDeviceReleaseHardware`：解除映射（持组合 PHY 的 `PhyLock`，先把设备记为已停止再撤映射，见 [组合 PHY 的设计](../usbdp-phy/design.md#并发与加锁)），关目标；清掉框架已删除的中断对象句柄（下一次 `PrepareHardware` 重新建）。

- 本驱动是端口控制器的电源策略所有者，不支持运行时空闲断电：Type-C 口要随时检测插入 [推断]。

### 并发与加锁

- IRQL：全部入口在 PASSIVE。中断按 `PassiveHandling` 在 PASSIVE 运行。
- `SpbLock`（`WDFWAITLOCK`）：串行化对 FUSB302 的 I2C 访问，并保护端口控制器接口的映射状态。中断处理与请求处理都持它。
- `StateLock`（`WDFWAITLOCK`）：保护连接状态与 DP 状态。
- `EventLock`（`WDFWAITLOCK`）：保护事件订阅者表；调事件回调期间持有，注销回调因此能等到正在运行的回调返回。
- `AlertLock`（`WDFWAITLOCK`）：保护"端口控制器已交给 UcmTcpciCx 运行"的标志与上报的告警计数；调 `UcmTcpciPortControllerAlert` 期间持有。告警有三路来源：中断回调（或退到轮询时的定时回调）、硬件请求处理完之后补发的告警、取快照的诊断请求。UcmTcpciCx 要求告警依次上报、不在几个线程上同时调，并且只在端口控制器启动之后、停止之前调 [参考: ext-src/ms-learn-usb-typec/windows-driver-docs-ddi/wdk-ddi-src/content/ucmtcpciportcontroller/nf-ucmtcpciportcontroller-ucmtcpciportcontrolleralert.md:67-75][参考: ext-src/ms-learn-usb-typec/windows-driver-docs-ddi/wdk-ddi-src/content/ucmtcpciportcontroller/nf-ucmtcpciportcontroller-ucmtcpciportcontrollerstop.md:65]。离开 D0 时先在这把锁内清掉标志，再调 `UcmTcpciPortControllerStop`。UcmTcpciCx 可能在 `UcmTcpciPortControllerAlert` 里发硬件请求；本驱动的队列回调不取任何锁，只把请求交给工作线程，因此持这把锁上报不会死锁。微软示例同样在持锁的状态下上报：它在 `PassiveHandling` 的中断回调里调 `UcmTcpciPortControllerAlert`，框架调这个回调期间持中断对象的被动锁 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.cpp:138-140][参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Alert.cpp:91][参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Alert.cpp:326][参考: wdf/interruptobjectkm.cpp:349-363]。
- 组合 PHY 有自己的锁，见 [组合 PHY 的设计](../usbdp-phy/design.md#并发与加锁)。
- 五把锁互不嵌套，仅 `EventLock` 之内可以取 `StateLock`；另一个例外是 DP 授权按 `PhyLock` → `StateLock` 嵌套（不允许反向）。调组合 PHY、写 GPIO、发事件与上报告警都在释放 `SpbLock` 之后进行：UcmTcpciCx 收到告警后会立刻发新的硬件请求，请求的处理要取 `SpbLock`。
- 一次告警处理拆成持锁段与放锁段（`usbc/alert.c` 的 `UsbcAlertDispatchLocked`、`UsbcAlertDispatchUnlocked`）：持锁段在 `SpbLock` 内读三个状态寄存器、按当前屏蔽值算事件、改 `Tcpc` 并把要上报的告警装进批次，这一段不调 `UcmTcpciPortControllerAlert`；放锁之后依次做拔出清理（`UsbcAltDetach`）、上报告警与留存中断位的再处理。`UsbcAlertDispatch` 本身是"取锁、持锁段、放锁、放锁段"，中断回调、退到轮询的定时回调与留存位三处都走它，拆分前后的行为逐项相同。
- 诊断请求取 FUSB302 快照走另一个入口 `UsbcAlertFusbSnapshot`，锁序与次序固定为：锁外先调 `UsbcFusbSnapshotInit` 清零整份快照并写好头部的 `Size`、`Version`、`RegCount`（不碰硬件、不取锁；打开失败时只读段走不到，快照仍要是一份可交给用户态的空快照，初始化因此必须在打开之前，不在只读段里重复）；锁外再调 `UsbcSpbEnsureOpen`（它自己取 `SpbLock`）；取锁；读快照的只读段（`UsbcFusbSnapshotReadLocked`，读 22 个寄存器、不写日志）；快照读掉了待处理中断位（`UsbcFusbPendingAlerts` 非 0）时在同一把锁里调持锁段；放锁；处理了中断位时走放锁段；最后调快照的解码与日志段（`UsbcFusbSnapshotReport`，写日志要取日志锁，只在锁外做）。读快照与分发中断位必须在同一段锁里：三个中断寄存器读后清零，若分成两次持锁，中断回调与系统的 `SET_TRANSMIT` 都能插进来，而 `TX_SUCCESS` 只按 `TxPending` 判，旧位会记到下一笔发送上。持 `SpbLock` 时不调 `UcmTcpciPortControllerAlert`，与原 `UsbcAlertDispatch` 相同。没有待处理中断位时不进持锁段。
- DP 配置完成时先在 `StateLock` 内置 `DpConfigured`，放锁后按 `PhyLock` → `StateLock` 复核并置 DP 许可；拔出、退出 DP 模式、换引脚分配、换方向与离开 D0 时按同一顺序先收回许可、再清 `DpConfigured`。许可为 1 时同一代 `DpConfigured` 必为 1；接口表的 DP 操作只在 `PhyLock` 内查许可，不取 `StateLock`。

## DPA-TC-CONN-MAP FUSB302 与 TCPCI 映射

UcmTcpciCx 按 TCPCI 的寄存器语义发请求。下表是每个语义在 FUSB302 上的实现。FUSB302 的寄存器见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#寄存器)。

| TCPCI 语义 | FUSB302 上的实现 |
|---|---|
| `ROLE_CONTROL` 的 CC1、CC2（Ra、Rp、Rd、开路） | `SWITCHES0` 的 `CCx_PU_EN`（Rp）、`CCx_PD_EN`（Rd）；Ra 不支持，按开路处理 |
| `ROLE_CONTROL` 的 Rp 值 | `CONTROL0.HOST_CUR`：缺省 `01`、1.5 A `10`、3.0 A `11` |
| `ROLE_CONTROL` 的 DRP 位与命令 `Look4Connection` | 没有对端时用硬件轮询找对端：DRP 位为 1 时 `CONTROL2.MODE` = DRP；DRP 位为 0、两根 CC 都出 Rp 时 = DFP，都出 Rd 时 = UFP；`TOGGLE` 置 1。写 `ROLE_CONTROL` 时即开始轮询，`Look4Connection` 到来时已在轮询则不重新开始（重写 `TOGGLE` 会丢掉正要报告的结果）。其余组合（开路、Ra、两根不同）不轮询，CC 按取值固定。轮询期间（双角色、仅出 Rp 或仅出 Rd）`CC_STATUS.Looking4Connection` 报 1，发现对端（`TOGDONE`）后报 0 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 62 页 Table 4-22] |
| 有没有对端 | 由硬件轮询的结果（`TOGDONE`）加一次复核决定，见"中断与告警"；系统重新开始找对端或把两根 CC 写成开路时清掉 |
| `CC_STATUS`（本端出 Rp） | 对每根 CC 按 Rd、Ra 两档阈值比较：开路、Ra、Rd |
| `CC_STATUS`（本端出 Rd） | 对每根 CC 读 `BC_LVL`：开路、缺省、1.5 A、3.0 A |
| `CC_STATUS.ConnectResult` | 本端出 Rd 时为 1，出 Rp 时为 0 |
| `TCPC_CONTROL` 的插头方向 | `SWITCHES0.MEAS_CCx` 与 `SWITCHES1.TXCCx_EN` 选通信用的 CC；同时调组合 PHY 设方向、写 SBU 偏置（见 `DPA-TC-CONN-ALT`） |
| `POWER_CONTROL` 的 VCONN | `SWITCHES0.VCONN_CCx`，接到不用于通信的那根 CC。置上之后本驱动不因 CC 状态变化自行关闭；有对端期间写 `SWITCHES0` 一律保留 VCONN 位 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1160-1175][参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 54 页 4.4.5.4] |
| `POWER_CONTROL` 的放电、VBUS 电压报警 | bit6 `VBUS_VOLTAGE Monitor` 为 1 表示关闭电压监测（芯片缺省），bit5 `Disable Voltage Alarms` 为 1 表示关闭电压报警（缺省）：本板没有电压测量与报警，这两位不写警告 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 55 页 Table 4-19]。bit2 强制放电、bit3 泄放放电、bit4 断开时自动放电本板没有：置位时按成功完成，写一次警告并写出置位的位名 [SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:368-382] |
| `POWER_STATUS.VbusPresent` | `STATUS0.VBUSOK` |
| `POWER_STATUS.SourcingVbus` | 本驱动写入 5V 开关的值 |
| `POWER_STATUS.SinkingVbus` | 本驱动记录的受电状态（没有硬件动作） |
| `POWER_STATUS.VconnPresent` | `SWITCHES0` 的两个 VCONN 位任一为 1 |
| `POWER_STATUS.TCPCInitializationStatus` | 初始化完成后为 0 |
| `FAULT_STATUS` | `INTERRUPTA.OCP_TEMP`（VCONN 过流或过温）报为故障；其余为 0 |
| `MESSAGE_HEADER_INFO` | `SWITCHES1` 的 `POWERROLE`、`DATAROLE`、`SPECREV`，供自动回复 GoodCRC 使用。TCPCI 不在断开时清这个寄存器；开发板实测 UcmTcpciCx 每次接上先写它（`0x0B`），再写 `RECEIVE_DETECT` |
| `RECEIVE_DETECT` | SOP 接收打开时置 `SWITCHES1.AUTO_GCRC` 并打开 PD 中断；SOP'、SOP'' 对应 `CONTROL1.ENSOP1`、`ENSOP2`；全部位写 0 按 TCPCI 4.8.2 关闭 USB PD 消息投递，并与检测到断开、硬复位后的关闭共用同一份实现：清收发 FIFO、关 `AUTO_GCRC`、清本驱动缓存的待发送消息与未决发送，再重算中断屏蔽；规范没有要求这时保留 `TRANSMIT_BUFFER`。TCPCI 规定 TCPC 检测到断开时自己关 PD 投递：关自动回复 GoodCRC，丢弃未执行的 `RxOneMore`，`RECEIVE_DETECT` 与 `READABLE_BYTE_COUNT` 清 0；供电端不论 `MessageDisableDisconnect` 怎样设，都以通信用的 CC 变为 `SRC.Open` 为断开 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 78 页 4.4.13][参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 79 页 Table 4-36][参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 56 页 4.4.5.4.1]。UcmTcpciCx 按这条规定在拔出时不发 `SET_RECEIVE_DETECT`（开发板实测），因此本驱动在供电端看到通信 CC 开路时自己执行同一份关 PD 投递清理：复位待发送状态、清收发 FIFO、关 `AUTO_GCRC` 并屏蔽 PD 中断；回到轮询前再复核一次。硬复位共用这份实现 |
| `TRANSMIT_BUFFER` 与 `TRANSMIT` | 按令牌序列写 `FIFOS`；重发次数写 `CONTROL3.N_RETRIES`；硬复位写 `CONTROL3.SEND_HARDRESET`。`TRANSMIT_BYTE_COUNT` 与消息头里的数据对象个数不一致时拒绝。两种调试用的起始序列与 BIST 载波模式不支持，拒绝。发送请求带起始序列 [SDK: km/UcmTcpci/1.0/UcmTcpciPortControllerRequests.h:254-258]，取值为 SOP、SOP'、SOP''、两种调试序列、硬复位、线缆复位与 BIST 载波模式 [SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:73-82]；发送结果的告警只有失败、丢弃、成功一组，不分起始序列 [SDK: km/UcmTcpci/1.0/UcmTcpciPortController.h:52-54]，序列由驱动按请求记下。结果按起始序列（SOP、SOP'、SOP''、硬复位、线缆复位）分别计成功与失败，丢弃只计总数；失败时写一行起始序列、消息类型、消息头与重发次数，同一起始序列与消息类型只写第一次，之后只计数 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Alert.cpp:265-279] |
| `CONFIG_STANDARD_OUTPUT` | 取值记下。已进入 DP 模式、还没有收到 DP 配置通知时，复用器字段为"DP 4 通道"按引脚分配 C、为"USB3 加 DP 2 通道"按引脚分配 D 切组合 PHY [推断]：这个请求不带引脚分配，C 与 E 在组合 PHY 上相同 |
| 硬复位（收到或发完） | 置 `RESET.PD_RESET`，并按端口控制器接口的规定把 `RECEIVE_DETECT` 清 0（关 `AUTO_GCRC` 与 PD 的中断），等系统重新打开 |
| 命令 `EnableVbusDetect`、`DisableVbusDetect` | 打开或屏蔽 `VBUSOK` 中断 |
| 命令 `SourceVbusDefaultVoltage`、`DisableSourceVbus` | 5V 开关，见 `DPA-TC-CONN-VBUS` |
| 命令 `SourceVbusHighVoltage` | 不支持：本板仅有 5 V。请求失败，日志写出命令值 |
| 命令 `EnableSinkVbus`、`DisableSinkVbus` | 仅记录状态 |
| 命令 `RxOneMore` | FUSB302 的接收 FIFO 可存多包，按成功完成 |
| 设备能力 | 供电 VBUS、受电 VBUS、供 VCONN 都报告支持；高电压、VBUS 电压测量、放电、报警阈值报告不支持；角色按 DRP。`AutoDischargeDisconnect` 在 TCPCI 的设备能力里没有对应的位，本板也只能按硬件限制处理（没有放电电路）[SDK: km/UcmTcpci/1.0/UcmTcpciSpec.h:184-203][参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 55 页 Table 4-19] |

- 作为供电端判别对端的比较顺序与阈值按 Linux 的做法：先按 Rd 阈值判开路，再按 Ra 阈值判 Rd 与 Ra；阈值随 Rp 档变化，见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#作为供电端判别对端)。
- 有对端期间不因比较器的结果变化写 `MEASURE`，也不为测量重写 `SWITCHES0`：每写一次阈值，比较器的输出就越过阈值一次，芯片因此产生一次新的 `COMP_CHNG`；处理它又写阈值，形成自激（开发板实测接入期间每 30 s 约 3 900 次，`INTERRUPT` = `0x20`）。作为供电端时，`COMP` 为 1 表示 CC 电压越过 Rd 阈值，即通信用的 CC 开路：记该 CC 为开路并报 `CC_STATUS`；`COMP` 为 0 时什么也不做 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1571-1581]。
- 唯一需要重新测量的场合是角色或 Rp 档改变：这时只写 `MEASURE`（`SWITCHES0` 保留当前的 VCONN 位），测一次之后阈值留在 Rd 判别值上。发现对端（`TOGDONE`）时的复核不受此限：那时 VCONN 本来就是关的，按 Rd、Ra 两档测量两根 CC [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1373-1385][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:556-561]。
- CC 线上正在收发 PD（`STATUS0.ACTIVITY` 为 1）时，不切换比较器：两根 CC 沿用上一次有效值，只更新 `ConnectResult`，并标记待重测；这种未测量值不能按开路判拔出。待重测期间打开 `ACTIVITY` 中断，活动停止后的告警处理补测；电源角色已反转时，旧编码对未测的一根无效，补测结果只保留这次测得的通信 CC [推断]。
- `BC_LVL` 在 PD 报文期间会变化。Linux 在 `BC_LVL` 中断后延时复核再上报 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1079-1125]。本驱动同样延时复核：中断后等 1 ms 读两次，两次相同才报 `CCStatus` 告警 [推断]。
- SOP'、SOP'' 的发送序列由 `SYNC1`、`SYNC3` 组成，Linux 的 `fusb302.c` 没有实现。本驱动按 PD 规范的有序集组成：SOP' 为 `SYNC1 SYNC1 SYNC3 SYNC3`，SOP'' 为 `SYNC1 SYNC3 SYNC1 SYNC3`，线缆复位为 `RST1 SYNC1 RST1 SYNC3` [推断]。上板未验证；有源线缆的识别依赖它。
- 线缆复位只有起始序列，没有应答，芯片不报发送结果：写进 FIFO 之后即报 `TransmitSOPMessageSuccessful`，并且这一次不开自动重发 [推断]。
- 接收 FIFO 一包的首字节是起始序列的令牌，类型在 bit7:5：`111` SOP、`110` SOP'、`101` SOP''、`100` 与 `011` 为两种调试序列 [推断]。Linux 的 `fusb302.c` 读掉这个字节不判读 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1431-1482]，取值没有本地依据，要在开发板上核对；读到其余取值时本驱动清接收 FIFO 并把令牌写进日志。
- 有源线缆把 Ra 挂在一根 CC 上、受电设备的 Rd 在另一根上时，硬件轮询可能停在有 Ra 的那根：复核时两根都测，通信用的 CC 取有 Rd 的那根。两根都是 Ra（音频附件）或都没有 Rd 时重新开始轮询，不报告 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1307-1391]。
  - 两根都是 Ra 时也可以按 `CC_STATUS` 报 `Ra`/`Ra`，由系统按音频附件处理（TCPCI 的 `Potential_Connect_As_Src` 状态把这种 CC 组合视为发现对端）[参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 89 页 Figure 4-19]。本驱动沿用 Linux 的做法重启轮询：本板的能力表声明不支持音频附件（能力 ID 3 为 0），系统没有对应的处理路径，报文反而多一次"不支持的附件"。代价只是插入过程中的日志与 `CcPollRestarts`、`CcAudioAccessories` 计数（开发板实测一次插入 216 次），不影响接上。
- 每个请求的拒绝都写日志：请求名、字段、取值与原因。同一原因仅写第一次，之后计数。

### 请求的处理

- UcmTcpciCx 同一时刻仅发一个请求。队列回调不做 I/O，把请求交给本驱动的工作线程后立即返回。
- 工作线程持 `SpbLock`，用同步 SPB 读写完成全部寄存器访问，再完成请求。代价：工作线程在 I2C 传输期间阻塞；I2C 400 kHz 时一次 30 字节的 FIFO 写约 1 ms [推断]。
- SPB 请求使用初始化时预先建好的请求对象，不转发 UcmTcpciCx 的请求对象。
- 同步 SPB 请求带 300 ms 超时，取值与微软 UcmTcpciCx 客户端示例相同（I2C 规范不规定超时）；超时后框架取消请求，读写按失败处理 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.h:29-31][参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.cpp:648-675]。本板的 I2C 控制器驱动另对每个转移等待 100 ms，不应答时自己以 `STATUS_IO_TIMEOUT` 完成请求 [参考: audio/Rockchip-Windows-Drivers/drivers/i2c/rk3xi2c/rockchipi2c.c:396-413][参考: audio/Rockchip-Windows-Drivers/drivers/i2c/rk3xi2c/rk3xi2c.h:107]。
- 请求完成后核对传完的字节数（写为地址加数据，读为 1 字节地址加读出的字节）。`IOCTL_SPB_EXECUTE_SEQUENCE` 中途出错时，控制器驱动可以按成功完成请求，只报出错之前传完的字节数 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/spb/spb-ioctls.md:32-36]；字节数不足时这次读写按失败处理，读出的缓冲不使用。微软示例同样核对 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.cpp:672-677]。

## DPA-TC-CONN-ALERT 中断与告警

### 流程

1. FUSB302 拉低 `INT_N`。GPIO 控制器触发本驱动的中断回调，回调在 PASSIVE 运行。
2. 持 `SpbLock`，依次读 `INTERRUPT`、`INTERRUPTA`、`INTERRUPTB`（读后清零），再读 `STATUS0`、`STATUS1`、`STATUS1A`。
3. 把三个中断值与当前屏蔽值的反码（`UsbcTcpcMasks` 给出的三个寄存器，1 表示屏蔽）取交，得到"已打开的位"；其余位既不处理，也不计进 `CcUnhandled`（次数看 `USBC_STATE.CcUnhandled`）。原因：FUSB302 的屏蔽只规定哪些位置起 `INT_N`，屏蔽的位仍会在中断寄存器里置位（开发板实测：屏蔽位全为 1 的阶段 `W cc: interrupt bits not handled` 仍出现 34 次），按"读到即处理"会把每次中断都视为未处理 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1502-1530]。
4. 按已打开的位组装告警数组：

| FUSB302 的位 | 告警 |
|---|---|
| `INTERRUPTA.TOGDONE` | `CCStatus`，附 `CC_STATUS`（复核两根 CC 之后的值） |
| `INTERRUPT.COMP_CHNG` 且 `STATUS0.COMP` = 1 | `CCStatus`：通信用的 CC 记为开路。`COMP` 为 0 时不产生事项，也不读写任何寄存器 |
| 复核后的 `BC_LVL` 变化（本端出 Rd） | `CCStatus`，附 `CC_STATUS` |
| `INTERRUPT.VBUSOK` | `PowerStatus`，附 `POWER_STATUS` |
| `INTERRUPTB.GCRCSENT`，FIFO 里不是 GoodCRC | `ReceiveSOPMessageStatus`，附读出的消息 |
| FIFO 里读出 GoodCRC；`INTERRUPTA.TX_SUCCESS` | `TransmitSOPMessageSuccessful`（同一次发送仅报一次） |
| `INTERRUPTA.RETRYFAIL` | `TransmitSOPMessageFailed` |
| `INTERRUPT.COLLISION` | `TransmitSOPMessageDiscarded` |
| `INTERRUPTA.HARDRESET` | `ReceivedHardReset`；同时置 `RESET.PD_RESET` |
| `INTERRUPTA.HARDSENT` | `TransmitSOPMessageSuccessful` |
| `STATUS1.RX_FULL` | `RxBufferOverflow` |
| `INTERRUPTA.OCP_TEMP` | `Fault`，附 `FAULT_STATUS` |

5. 释放 `SpbLock`，调 `UcmTcpciPortControllerAlert` 上报整个数组。
6. 返回。`INT_N` 在三个中断寄存器读完后回到高电平；电平触发的中断不会重入。

- 硬件告警在第二步读三个中断寄存器时已经清掉，上报在其后，与微软示例的"先取出告警与相关寄存器、再清除硬件告警"的次序一致；上报期间新到的告警由下一次中断或定时轮询处理 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/Alert.cpp:239-327]。
- 接收 FIFO 里可能连续有多包：读完一包后 `STATUS1.RX_EMPTY` 仍为 0 时继续读，每包一项告警。一次最多取 11 包：接收 FIFO 共 80 字节，最短的一包（不带数据对象的控制消息）占 7 字节（令牌、消息头、CRC）[参考: ext-src/fusb302b-datasheet/fusb302b-d.pdf:第 11 页]，读中断寄存器时已在 FIFO 里的包因此一次都能取完。上限在读下一包之前判，到了上限就不再读，余下的包留在芯片里，不会读出再丢掉。
- GoodCRC 与发送完成的判断按 Linux 的做法以 FIFO 里的消息类型为准，因为 `TX_SUCCESS` 与 `GCRCSENT` 的先后偶尔颠倒，见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#接收)。
- 中断回调读不到 FUSB302 的三个中断寄存器（I2C 目标没打开，或一次传输失败）时，回调只排一次工作项；工作项写一行 `W cc:` 日志后调 `WdfDeviceSetFailed(..., WdfDeviceFailedAttemptRestart)`，由框架拆除设备、父总线重新枚举，重新枚举之后 `EvtDevicePrepareHardware` 重新打开 I2C 目标并重建中断对象。之后的读数不再排工作项，等框架拆除 [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.cpp:1041]。为什么不能只返回：读不出寄存器就清不掉中断源，电平触发的被动中断在回调返回后会被内核解除屏蔽，中断不停重入 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/spb/interrupts-from-spb-connected-peripheral-devices]。
  - 不在中断工作项里关中断对象：`WdfInterruptDisable` 断开中断时冲刷中断对象的工作项，冲刷等的那个事件要在这个工作项的回调返回之后、运行计数回到 0 且没有再排队时才置位，工作项在自己的回调里等它，永远等不到，中断对象关不掉，离开 D0 的电源请求也随之完不成 [参考: wdf/interruptobject.cpp:1479-1509][参考: wdf/interruptobject.cpp:1767-1774][参考: ext-src/wdf-fxsystemworkitem/fxsystemworkitem.cpp:235-282][参考: ext-src/wdf-fxsystemworkitem/fxsystemworkitem.cpp:353-378]。另建一个框架工作项去关它也不行：这类工作项同样是任意线程上下文，且会与框架离开 D0 时的断开并发 [参考: ext-src/ms-ddi-wdfinterrupt-disable/nf-wdfinterrupt-wdfinterruptdisable.md:72]。
  - 框架之后的处置：设备进入失败状态后，框架请父总线移除并重新枚举设备，60 秒内至多 5 次，超过就不再请求，设备停在失败状态；父总线不支持重新枚举时同样停在失败状态，要停用再启用或重启系统 [参考: wdf/pnpstatemachine.cpp:2936-2985][参考: wdf/pnpstatemachine.cpp:4551-4552][推断]。
  - 代价：日志环与轨迹环在设备上下文里，设备重启后随设备对象重建，失败之前写的行读不到；从报失败到框架断开中断对象之间，电平中断仍会重入，每次照样读一次、照样写一行读失败的原因。
- 中断对象建不起来时，插入与方向检测由定时轮询驱动：进入 D0 后每 200 ms 读一次三个中断寄存器与状态，与中断回调共用同一个状态机，日志写明退到轮询；中断对象可用时定时器不运行 [推断]。
- 诊断另有一个不去重的轨迹环：每项带毫秒时间与类别，记收到的硬件请求、上报的告警、发送与接收的起始序列及消息头、发送结果、本驱动改动的 CC 状态、5V、VCONN、VBUS 检测与受电的开关、交替模式的五个通知。它与日志环分开：日志环按文本去重、只有 32 行，没有时间线，查不出 UcmTcpciCx 每一步做了什么（本板打开 `Microsoft-Windows-USB-UCMUCSICX/Operational` 之后记录数为 0，系统日志也查不到）。布局与 `usbcdiag trace` 的输出见 [reference.md](reference.md)。

## DPA-TC-CONN-VBUS 供电

### 规则

1. 驱动进入 D0 时，先把 5V 开关写低，再初始化 FUSB302。之后由 UcmTcpciCx 重新检测对端。
2. 收到 `SourceVbusDefaultVoltage` 时，先读 `STATUS0.VBUSOK`：
   - 为 0：写高 5V 开关，`POWER_STATUS.SourcingVbus` 置 1，请求成功。
   - 为 1：对端或残余电压在 VBUS 上。不开 5V，请求失败，日志写出 `STATUS0` 的值。
3. 收到 `DisableSourceVbus`、驱动离开 D0、驱动停止或卸载时，写低 5V 开关。本板没有放电电路：TCPCI 要求这条命令把 VBUS 放电到 vSafe0V，本驱动做不到，关断后由负载放电；`AutoDischargeDisconnect` 同样只能忽略。
4. 本端没有开 5V、`VBUSOK` 却从 0 变为 1 时，按对端供电处理，仅上报 `PowerStatus`。
5. VCONN 仅在供电端、且 UcmTcpciCx 请求时打开；回到轮询的断开清理在硬件开关与驱动缓存两处都关闭，见"交替模式"。

- 代价：驱动启动（开机、更新驱动、重启设备）时，接在这个口上的受电设备断电一次并重新枚举。
- 第 2 条的判据是 `VBUSOK`，FUSB302 没有 vSafe0V 的判别 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:426-437]。`VBUSOK` 的门槛电压未查到；刚关掉的 5V 在门槛之下仍有残余电压时，第 2 条会判为没有电压 [推断]。
- 系统在受电状态下发 `SourceVbusDefaultVoltage` 时 TCPCI 规定该命令无效 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 68 页 Table 4-27]。本驱动以 `VBUSOK` 为 1 拒绝（`STATUS_DEVICE_BUSY`），日志写出原因；受电状态不另判，因为本板不从口上取电。
- 5V 开关只有开与关，没有放电与电压测量：`POWER_CONTROL` 的 bit4（断开时自动放电）与 bit6（电压监测）按 [FUSB302 与 TCPCI 映射](#dpa-tc-conn-map-fusb302-与-tcpci-映射)处理。

### 与固件检测的关系

- 固件的 FUSB302 检测在开机时决定一次 5V，规则与第 2 条相同（对端供电时不开），见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#UEFI%20固件的检测)。本驱动启动后由 UcmTcpciCx 接管，运行中插拔的设备也按规则供电。
- 本驱动不加载时（例如安装前），5V 停在固件的状态，与现在相同。

## DPA-TC-CONN-ALT 交替模式

### 插头方向

当 UcmTcpciCx 以 `SET_CONTROL`（`TCPC_CONTROL`）设插头方向时：

1. 设 FUSB302 的通信 CC（见映射表）。
2. 按方向写 SBU 偏置：正插时 `GPIO0_C4` 低、`GPIO0_C5` 高；反插时相反 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:626-650]。
3. 调组合 PHY 的"设方向"：PHY 按方向切到"USB3 加 DP 2 通道"的缺省映射。方向与 PHY 现状不同时 PHY 重新初始化，见[组合 PHY 的设计](../usbdp-phy/design.md)。

- TCPCI 的规则是先设方向、再开 VBUS [推断]。因此第 3 步在受电设备得电之前完成，USB3 设备从上电起就看到正确的通道。

- 系统对正插（方向位为 0）可能不写 `TCPC_CONTROL`：取值与复位后的相同。因此收到开 5V（`SourceVbusDefaultVoltage`）与开始受电（`EnableSinkVbus`）两个命令时，也按硬件轮询得出的 CC 走一遍上面的第 2、3 步 [推断]。
- 这两处调用共用同一个跳过判定（`usbc/usbc_calc.h` 的 `UsbcAltOrientationMaySkip`）：有对端、记下的方向与这一次要设的方向相同、组合 PHY 已按这个方向初始化成功（`Alt.OrientationApplied`）三者都成立时什么也不做；任一不成立就重做第 1～3 步。`Alt.Attached` 与 `Alt.Orientation` 在设 PHY 之前写入（对端在、方向已知，供 GPU 内核驱动与诊断读），`Alt.OrientationApplied` 在 `UsbcPhySetOrientation` 的结果出来之后按成功与否写；`UsbcAltDetach`、`UsbcAltStop` 与进入 D0 的 `UsbcAltStart` 清 0。
- PHY 设方向失败时 SuperSpeed 口保持关闭、USB2 仍可用，`Attached` 与 `Orientation` 照写，日志 `I alt: orientation <normal|flip> (phy failed)` 记下那一次失败；开 5V 之前那一次调用因此真的重设（纯 USB3 设备没有 DP 配置这一步顺带重试），不必重插。`UsbcPhyReinit` 失败时把模式记成未初始化，所以重设会完整初始化一次。

拔出时：端口控制器接口没有"方向清除"的请求。本驱动以"系统重新开始找对端"（`Look4Connection`，或有对端时把 `ROLE_CONTROL` 写回 DRP 或开路）为拔出的时刻：两个 SBU 偏置写低；HPD 模拟位写低；组合 PHY 保持当前映射，仅在停在 DP 4 通道时回到"USB3 加 DP 2 通道"（否则下一个 USB3 设备没有通道）；向 GPU 内核驱动发"断开"事件。

开发板实测的一次拔出（本端供电，接 USB-C 转 HDMI 转接头，DP 交替模式引脚分配 C），按时间先后：

1. 告警处理读到通信用的 CC 开路，报 `CCStatus`（`0x09` → `0x01`），`DetachCount` 加 1；本端出 Rp，按 TCPCI 4.4.13 同时关 PD 投递。
2. 16 ms 后 UcmTcpciCx 发 `ALTERNATE_MODE_EXITED`：HPD 写低，组合 PHY 离开 DP，向 GPU 内核驱动发事件。
3. 再 4 ms，`POWER_CONTROL` 写 `0x70`（VCONN 关）、`DisableSourceVbus`（5V 关）。
4. 约 0.8 s 后 `POWER_CONTROL` 写 `0x60`、`CONFIG_STANDARD_OUTPUT` 写 `0x60`、`ROLE_CONTROL` 写 `0x6A`（DRP）：本驱动回到硬件轮询，清"有对端"，做上面一段的清理；这是同一次拔出的后半段，`DetachCount` 不再加。
5. `Look4Connection`：已在轮询，不动作；若它到来时仍记着有对端，则同样回到轮询并做清理，计数仍受"本次接上只计一次"约束。

- 固定角色下重新开始找对端由 `Look4Connection` 触发，`ROLE_CONTROL` 保持不变 [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 67 页 4.4.8]；本驱动在 `Look4Connection` 到来而仍记着有对端时同样做上面的清理。固定角色的 `ROLE_CONTROL` 写入到来时，若缓存的 `CC_STATUS` 已经开路，也不再按"有对端期间换角色"处理，而是走同一份回到未发现状态的清理。
- VCONN 的开关由 TCPM 写 `POWER_CONTROL` 控制，TCPC 不因 VBUS 撤掉或 CC 变化自行关 VCONN [参考: ext-src/usb-typec-specs/USB_TCPCI_R2_V1p3_30122_CLEAN.pdf:第 54 页 4.4.5.4]。开发板实测 UcmTcpciCx 在 CC 开路后 20 ms 内写了；但回到轮询的 `SWITCHES0` 不含 VCONN 位（芯片要求轮询期间关闭），因此断开清理同时把本驱动的 `Vconn` 标志与 `POWER_CONTROL` 缓存的 bit0 清 0，避免上一次连接的 VCONN 跨次残留。
- Linux 回到轮询的写入次序（`fusb302_set_toggling`）：清 `CONTROL2.TOGGLE` → `MASK` 置 `BC_LVL`、`COMP_CHNG` → 写 `CONTROL2.MODE` → `MASKA` 清 `TOGDONE` → 置 `CONTROL2.TOGGLE` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:500-585]。断开时 TCPM 先关 PD 接收：清收发 FIFO、清 `SWITCHES1.AUTO_GCRC`、屏蔽 PD 的中断 [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/tcpm.c:5161-5205][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:804-875]。Linux 不复原 `MEASURE`（只在出 Rp 时写）与 `CONTROL3`（初始化时打开自动重发后一直保持）[参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:665][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:405]。

开机空闲（开发板实测）与拔出后回到轮询时的 FUSB302 寄存器：

| 寄存器 | 开机空闲（设备启动后没有接过设备） | 回到轮询的写入计划 | 芯片复位值 |
|---|---|---|---|
| `SWITCHES1` | `0x00` | `0x00` | `0x20` |
| `MEASURE` | `0x31` | `0x31` | `0x31` |
| `CONTROL2` | `0x03` | 先 `0x02` 停轮询，最后 `0x03` 开始 DRP | `0x02` |
| `CONTROL3` | `0x06` | `0x06` | `0x06` |
| `MASK` | `0x7F` | `0x7F`（VBUS 检测打开时） | `0x00` |
| `MASKA` | `0x3F` | `0x3F` | `0x00` |
| `MASKB` | `0xFF` | `0xFF` | `0x00` |

- 复位值取自手册的寄存器表 [参考: ext-src/fusb302b-datasheet/fusb302b-d.pdf:第 20～24 页]。`SWITCHES1` 的复位值不是空闲值：没有对端时不收发 PD，空闲计划写 `0x00`；`MESSAGE_HEADER_INFO` 的角色位只在 `AUTO_GCRC` 打开时有用。
- 写入次序按 `UsbcTcpcIdleWrites` 生成并由单测逐项核对：先写 `CONTROL2`（`TOGGLE` 为 0）停轮询，再写 `SWITCHES0`、`SWITCHES1`、`MEASURE`、`CONTROL3` 与三个屏蔽寄存器，最后写 `CONTROL2 = MODE | TOGGLE`；最后一条之前读清三个中断寄存器。`SWITCHES0` 在可轮询时为 0；固定开路、Ra 或两根不同的组合无硬件轮询时按 `ROLE_CONTROL` 固定。
- 读清中断寄存器时，`VBUSOK` 与 `OCP_TEMP` 两位不丢：先留在 `HeldInterrupt*`，请求完成或本次告警处理结束之后按一次新的告警输入处理；属于刚结束连接的 PD、CC 与 `TOGDONE` 位丢弃。

### 五个通知

| 请求 | 处理 |
|---|---|
| `ALTERNATE_MODE_ENTERED`（SVID `0xFF01`） | 记"已进入 DP 模式"，向 GPU 内核驱动发事件；PHY 不动 |
| `DISPLAYPORT_CONFIGURED` | 按引脚分配调组合 PHY：C、E 为 DP 4 通道（USB3 的 SuperSpeed 关闭，USB2 保留）；D 为 DP 2 通道加 USB3；其余值按不支持拒绝并写日志。每次通知都是新的一代，包括 C 与 E 这种 PHY 映射相同的变化：先收回旧授权，配置成功后复核当前代再放行；成功后记 DP 通道数，发事件 |
| `DISPLAYPORT_HPD_STATUS_CHANGED` | 记 HPD 电平，写 VO0 GRF 的 HPD 模拟位（经组合 PHY），HPD 序号加 1，发事件 |
| `DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED` | 记输出开关与引脚分配，写日志，发事件 |
| `ALTERNATE_MODE_EXITED`（SVID `0xFF01`） | HPD 写低；组合 PHY 回到"USB3 加 DP 2 通道"的缺省映射（从 C、E 返回时重新初始化并打开 SuperSpeed）；发"断开"事件 |

- 其他 SVID 的进入与退出仅写日志。
- 组合 PHY 的操作失败（PLL 不锁定）时，请求仍按成功完成，避免 UcmTcpciCx 反复重试；DP 状态记为"PHY 失败"，日志写出 PHY 返回的步号与读数，GPU 内核驱动按断开处理。引脚分配 C、E 的切换失败时，PHY 回到缺省映射，使 USB 保持可用。
- IRQ_HPD：UcmTcpciCx 的 HPD 通知里没有 IRQ_HPD（见 [Windows Type-C 连接器框架](../../../external/windows-typec/README.md#硬件请求)）。HPD 为高期间收到第二次"高"时，本驱动按一次 IRQ_HPD 计数并发事件 [推断]。另由 GPU 内核驱动每秒读一次链路状态作为补充，见 [DP 控制器的设计](../../output/controller/design.md)。

## DPA-TC-CONN-IF 与 GPU 内核驱动的接口

### 发现与绑定

1. 本驱动在 D0 时启用一个设备接口。GUID、接口表与状态快照定义在两个驱动共用的头文件 `usbc/usbc_dpif.h` 里；设备接口类与 `IRP_MN_QUERY_INTERFACE` 的接口类型共用同一个 GUID。
2. GPU 内核驱动启动设备时登记该接口的到达通知。接口到达后，它打开该设备并立即登记目标设备的移除通知，之后才发 `IRP_MN_QUERY_INTERFACE` 取得接口表、登记事件回调：查询接口与登记回调是锁外慢操作，目标移除必须能在这期间撤销本次绑定。绑定失败或发布被撤销时按相反顺序释放（事件、接口引用、目标通知、文件对象）。
3. 本驱动离开 D0 前关闭设备接口，并向已登记的回调发"连接器不可用"事件。GPU 内核驱动收到移除通知时释放接口引用。
4. 连接器驱动没有安装或没有启动时，GPU 内核驱动把 DP 目标报告为断开。

### 接口表

| 函数 | 调用方 | 说明 |
|---|---|---|
| `InterfaceReference`、`InterfaceDereference` | GPU 内核驱动 | 接口表随设备对象存在，引用与释放不计数；调用方打开本设备得到的文件对象使设备在它关闭之前不会被移除 |
| `RegisterEvent(Callback, CallbackContext)`、`UnregisterEvent(CallbackContext)` | GPU 内核驱动 | 登记事件回调，最多两个订阅者。回调在 PASSIVE 调用，不带内容；回调内仅能置事件、不能调接口里的其他函数。注销返回后没有正在运行的回调 |
| `QueryState(&State)` | GPU 内核驱动 | 返回状态快照，见下表 |
| `DpPhyPowerOn()`、`DpPhyPowerOff()` | GPU 内核驱动 | 组合 PHY 的 DP 侧上电与下电；通道数取当前引脚分配提供的。下电不要求 DP 已配置：拔出之后关输出时配置已经清掉 |
| `DpPhySetRate(LinkRate, Lanes, Ssc)` | GPU 内核驱动 | 设链路速率，等 ROPLL 锁定 |
| `DpPhySetVoltages(Lanes, Swing[4], PreEmphasis[4])` | GPU 内核驱动 | 设每通道的摆幅与预加重 |

状态快照：

| 字段 | 含义 |
|---|---|
| `Version` | 接口版本 |
| `Available` | 连接器驱动在 D0 且 PHY 可用 |
| `Attached`、`Orientation` | 有对端；插头方向 |
| `DpEntered` | 已进入 DP 交替模式 |
| `DpConfigured`、`PinAssignment`、`DpLanes` | 已按某个引脚分配完成 DP 配置且组合 PHY 已切到对应的模式；DP 通道数 2 或 4 |
| `HpdHigh` | 当前 HPD 电平 |
| `HpdSeq`、`IrqHpdSeq` | HPD 变化与 IRQ_HPD 的累计次数 |
| `DisplayOut` | 系统通知 DP 输出已打开 |
| `PhyFailed`、`PhyLastStep`、`PhyLastValue` | 组合 PHY 的最近一次失败、步号与当时读到的寄存器值 |

- 所有函数在 PASSIVE 调用，内部持 `StateLock` 或 PHY 的锁；不在 GPU 内核驱动的任何锁内回调。
- PHY 的上电、设速率、设摆幅三个函数先按状态快照拒掉明显未配置的调用；取到 `PhyLock` 之后再查一次 DP 许可（`Phy.DpAllowed`）。许可没有无条件放行入口：配置路径在 `PhyLock` → `StateLock` 内复核当前仍为已配置的一代才置 1；拔出、退出 DP 模式、换引脚分配、换方向与离开 D0 都在同一段锁内先收回许可再清配置，因此快照与清理之间的调用不会重新操作 PHY，迟到的同通道数配置通知也不能把已收回的许可重新置 1。被拒绝时返回 `STATUS_DEVICE_NOT_READY`，日志写出接口名（`dp power-on`、`dp set-rate` 或 `dp set-voltages`）与当时的许可、模式、供电与通道状态。`DpPhyPowerOff` 仍不要求已配置：拔出之后关输出时配置已经清掉。

## DPA-TC-CONN-DIAG 日志与诊断

- 日志环：固定大小，每行带序号与时间（毫秒）；同一原因的重复行仅写第一次并计数。
- 停止行落盘：`I tcpc: port controller stopped` 与 `I tcpc: chip stopped (d0 exit)` 在 D0 退出时追加到 `C:\rock5t\usbc\logs\usbc-kernel.log`，每行带距驱动加载的秒与微秒；系统关机（电源动作为关机）时不写，设备停用、重启与移除同样以 `WdfPowerDeviceD3Final` 离开 D0，这时照写。日志环随设备对象重建，停止之后再启动读不到旧实例的行，判据从文件读。
- 轨迹环：256 项，回绕覆盖最旧的一项；不去重，每项带序号、毫秒时间与类别。记收到的硬件请求、上报的告警、发送与接收的起始序列及消息头、发送结果、本驱动改动的 CC 状态、5V、VCONN、VBUS 检测与受电的开关、交替模式的五个通知。用途：UcmTcpciCx 的内部状态不可见，只能从它发出的请求与收到的告警推出每一步；日志环去重且只有 32 行，没有时间线，本板的 UCM 事件通道也没有记录。
- 诊断请求：经诊断设备接口，仅管理员可开。请求有五种：取状态（驱动版本、资源分类结果、SPB 状态、端口控制器、5V 与 SBU、组合 PHY0、交替模式的状态与计数）、取日志、取轨迹、取 FUSB302 快照（22 个寄存器的原值与解码）、取组合 PHY0 读数（17 个寄存器的原值与解码）。`USBC_STATE` 不含两个快照，快照每次请求单独读。
- FUSB302 快照里的三个中断寄存器读后清零。诊断入口 `UsbcAlertFusbSnapshot` 读快照与把读到的中断位交给告警处理在同一段 `SpbLock` 里完成（锁序见"并发与加锁"），与中断回调读到它们一样处理，告警不丢；日志 `I fusb: snapshot read pending interrupt bits, handed to the alert handler` 写在告警处理之后，次数在 `USBC_STATE` 的 `FusbAlertsSwallowed`。
- 诊断队列先按缺省队列建；UcmTcpciCx 已占用缺省队列时改建普通队列并把设备控制请求分派给它；两种都建不起来时没有诊断接口，设备仍然启动 [推断]。
- `tools/usbcdiag.ps1`：`state`、`log`、`trace`、`fusb`、`phy` 五个命令，经 `DeviceIoControl` 发诊断请求并解码。程序输出用英文。
- 接入结论：每次接上开始跟踪，输出打开（`DISPLAYPORT_DISPLAY_OUT_STATUS_CHANGED` 且 DP 已配置）、拔出或 2000 ms 期限到时写一行，格式为 `connector 1: ready in <毫秒> ms (<CC、方向、PD 合约、引脚分配与通道数>)` 或 `connector 1: not ready: <步骤> (<读数>)`。ready 指 DP 输出这条链路已配置；`not ready` 只说明这一步没有走完（设方向、DP 配置、没有进入 DP 交替模式、结论之前拔出），USB2 与供电不因此不可用。期限取自产品指标（接上 3 秒内判断出连接是否正常），开发板实测检测到输出打开为 950 ms。判定是纯函数 `usbc_calc.h` 的 `UsbcConnectOutcome`、`UsbcConnectStep`，主机单测按开发板读数核对。
- PD 合约由驱动旁听同一组 PD 消息解出：`Source_Capabilities` 的固定电压档给出电压，`Request` 的序号选出那一档、执行电流给出电流；本端作为供电端时两条消息的方向相反。系统仍是协商的一方，驱动不改变任何消息；只有固定电压档报出数值，其余档按 `pd none` 报。最近一次的结论与日志同一组字段，经 `usbcdiag state` 的 `connect:` 一行读回。

## 与其他模块的接口

| 模块 | 本模块要的东西 |
|---|---|
| 测试 ACPI 表（`INS-ACPI`） | 在 `acpi/gpu0-ssdt.asl` 里加 `\_SB.USBC` 与 `CON0`；可选：在 `\_SB.XHC0` 下加根集线器端口与 `_PLD` |
| 驱动包（`INS-PKG`） | 连接器驱动的 INF、签名与安装 |
| GPU 内核驱动的 DP 目标（`DPA-OUT-TGT`） | 绑定本模块的接口，见"与 GPU 内核驱动的接口" |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 写 UcmTcpciCx 的客户端驱动，FUSB302 的寄存器语义按 TCPCI 映射 | 当连接器没有 PD 状态机时，微软的划分是写 UcmTcpciCx 客户端，并写明非 TCPCI 的芯片可以映射。PD 协议层、策略与 DP 交替模式由系统实现，本驱动仅写硬件映射，规模约为自写 PD 栈的三分之一。代价：UcmTcpciCx 的内部行为不可见，IRQ_HPD 与 `DR_Swap` 的行为未确认 | 写 UcmCx 客户端并自写 Type-C、PD 与 DP 交替模式状态机（约 3 000 行，参照 Linux `tcpm.c` 重写）；不接 UCM 的独立驱动（系统看不到连接器，不符合正常的驱动架构） | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/developing-windows-drivers-for-usb-type-c-connectors]、[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver] |
| 连接器驱动是独立的驱动，不放进 GPU 内核驱动 | 当 GPU 内核驱动没有运行（例如安全模式）时，USB3 的插头方向仍要切换，5V 仍要按对端决定。UcmTcpciCx 客户端必须是 KMDF 驱动，GPU 内核驱动是显示微端口。因此分成两个驱动，以内核接口连接 | 在 GPU 内核驱动里实现 Type-C | [推断] |
| 组合 PHY 的代码放在连接器驱动里，GPU 内核驱动经接口调 DP 侧操作 | 当插头方向确定时，USB3 的通道要在受电设备得电之前切好，这一步与显示无关。PHY 的寄存器仅有一个写入者，换模式与 DP 设速率不会交错。代价：链路训练每次调摆幅都是一次跨驱动调用 | PHY 的 DP 侧代码放进 GPU 内核驱动（两个驱动写同一块 PMA，要另行约定先后）；PHY 全部放进 GPU 内核驱动（USB3 方向依赖 GPU 内核驱动） | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:652-679] |
| ACPI 节点写在本项目的测试 ACPI 表里 | 本项目不修改 SPI 上的固件。开发板上同一时间仅能有一个 `ACPITABL.DAT`。因此节点加在 `acpi/gpu0-ssdt.asl` 里 | 改固件 DSDT（要写 SPI）；另建第二张表（仅能加载一张） | `acpi/gpu0-ssdt.asl` 的文件头注释 |
| 硬件 ID 取 `RKCP3007` | `RKCP3001`～`RKCP3005` 已分配；`RKCP3006` 是已删除的显示控制器节点，驱动库里可能还有绑定它的旧包。取下一个未用的号 | 复用 `RKCP3006` | [Rockchip Windows 社区驱动与固件 ACPI](../../../external/rockchip-windows-drivers/README.md#硬件%20ID%20的分配) |
| I2C 经社区驱动 `rk3xi2c`，400 kHz | Windows 没有系统自带的 RK3588 I2C 驱动；`rk3xi2c` 已装在开发板上，按资源里的速率设 SCL。FUSB302 支持快速模式。代价：依赖社区驱动包 | 本驱动直接写 I2C4 控制器的寄存器（与 `rk3xi2c` 抢同一个控制器） | [Windows Type-C 连接器框架](../../../external/windows-typec/README.md#社区现状) |
| 请求在工作线程里用同步 SPB 处理 | 当队列回调里做 I/O 时，UcmTcpciCx 的策略线程会被阻塞。同一时刻仅有一个请求，一个工作线程即可。同步 SPB 比异步完成链简单 | 在队列回调里同步读写；每个请求拼异步 SPB 请求链 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/write-a-usb-type-c-port-controller-driver] |
| 进入 D0 先关 5V，停止与卸载时关 5V | 当驱动没有在监视时，接着的设备可能换成供电端，两边同时供电。关 5V 总是安全的 | 保留固件留下的 5V（之后的检测可能晚于对端供电） | [参考: fusb302/README-zh.md:3-4] |
| 能力表写 DRP 与双电源角色 | 当对端是仅供电的显示器时，本端仅能作受电端接上，再交换数据角色发起 DP。设备树也是双角色。代价：本端作受电端时 Windows 没有 USB 功能栈，USB 数据不可用 | 仅写 DFP（仅供电）：仅供电的显示器接不上 | [Windows Type-C 连接器框架](../../../external/windows-typec/README.md#USB%20双角色)；开发板实测的 Armbian 设备树 |
| HPD 经事件交给 GPU 内核驱动，同时写 GRF 的 HPD 模拟位 | 当 DP 控制器的 `FORCE_HPD` 为 1 时，AUX 与链路不依赖 HPD 输入，HPD 以软件事件为准；GRF 模拟位使控制器的 `HPD_STATUS` 与实际一致，便于诊断 | 仅写 GRF 模拟位、由 GPU 内核驱动读控制器的 HPD 中断（要加中断资源，IRQ_HPD 要软件模拟脉冲） | [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1436-1455] |
| 接口以设备接口加 `IRP_MN_QUERY_INTERFACE` 提供 | 当连接器驱动先于或晚于 GPU 内核驱动启动、或被单独停止时，接口要有到达与移除通知和引用计数。这是 WDM 的标准做法 | 内核回调对象（`ExCreateCallback`）：没有移除通知与版本 | [推断] |
| 有对端期间不因比较器的结果变化写 `MEASURE`，`COMP` 为 0 时不动作 | 每写一次阈值都会产生一次 `COMP_CHNG`，处理它又写阈值时自激；重测还会清掉 `SWITCHES0` 的 VCONN 位，使靠 VCONN 供电的有源线缆反复掉电。Linux 只在 `COMP` 为 1 时按拔出处理 | 每次 `COMP_CHNG` 都重测两根 CC（自激、VCONN 每秒断开上百次） | [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1571-1581]、[参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1373-1385]、开发板实测 |
| 诊断增加一个不去重的轨迹环 | UcmTcpciCx 不发可读的系统事件（本板 UCM 通道记录数为 0），日志环去重且没有时间线，查不出它每一步发了什么请求、收到什么告警 | 只靠 32 行的日志环；开 ETW 提供程序 | 开发板实测 |
| I2C 读失败时请框架重启设备 | 中断工作项里关中断对象每次都会等自己（冲刷等的事件在工作项的回调返回之后才置位）；报设备失败由框架拆除并重新枚举，重新枚举之后 I2C 目标与中断对象一并重建。代价：重启后日志环与轨迹环重建，报失败到框架断开中断之间中断仍会重入 | 在中断工作项里调 `WdfInterruptDisable`；另建框架工作项去关中断对象（同样是任意线程上下文，还与框架离开 D0 时的断开并发）；读失败后只返回（电平中断不停重入） | [参考: ext-src/windows-driver-samples-typec/usb/UcmTcpciCxClientSample/I2C.cpp:1041]、[参考: wdf/interruptobject.cpp:1767-1774] |
