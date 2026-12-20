# USB 与 DP 组合 PHY 的设计

本文件写组合 PHY0 的状态、何时由谁初始化与切换、USB 一侧的保护、失败时的回退、DP 侧的上电与速率设置，以及设计选择。寄存器与序列的取值见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md)。

## 概述

组合 PHY 的代码编进[连接器驱动](../connector/README.md)（`rk3588usbc.sys`），仅有它写 PHY0 的 PMA、USBDPPHY GRF、USB GRF 中 `usb3otg0_cfg` 一字、VO0 GRF 中 PHY0 的一字与 PHY0 的五个复位。调用方有两个：

- 连接器驱动自己：插头方向确定、DP 配置、退出 DP 模式与拔出时。
- GPU 内核驱动：经连接器驱动的接口调 DP 侧的上电、下电、设速率与设摆幅。

状态（`RKUSBC_PHY`，持 `PhyLock` 访问）：

| 字段 | 含义 |
|---|---|
| `Mode` | `None`（未初始化）、`UsbDp2`（USB3 加 DP 2 通道）、`Dp4`（DP 4 通道） |
| `Flip` | 0 正插，1 反插 |
| `LaneMux[4]`、`DpLaneSel[4]`、`DpLanes` | 每个 PHY 通道的用途；每个 DP 通道所在的 PHY 通道；DP 通道数 |
| `DpPowered`、`LinkRate`、`Lanes` | DP 侧是否上电；当前速率与通道数 |
| `HpdHigh`、`VoGrfPending` | 要写进 VO0 GRF 的 HPD 电平；VO0 GRF 不可写时记下的待写标志 |
| `U3Disabled` | USB3 OTG0 的 SuperSpeed 口是否被本模块关闭 |
| `Failed`、`FailStep`、`FailValue` | 最近一次失败的步号与读数 |

## DPA-TC-PHY-PROBE 只读探测与接管固件状态

### 触发条件

连接器驱动进入 D0 时执行一次；诊断请求也可以触发。

### 流程

1. 读 CRU：`GATE_CON02` bit8、`GATE_CON72` bit2（PHY0 的两个时钟门），`SOFTRST_CON02` bit8～11 与 `SOFTRST_CON72` bit2（五个复位）。
2. 两个时钟门都开、`pma_apb` 与 `pcs_apb` 复位已放开时，读 PMA 的 `CMN_LANE_MUX_AND_EN`、`CMN_DP_LINK`、`CMN_DP_RSTN`、`CMN_ANA_LCPLL_DONE`、`CMN_ANA_ROPLL_DONE`、PHY 通道 0 与 2 的 CDR 锁定；否则不读 PMA。
3. 读 USBDPPHY GRF `+0x0004` 与 USB GRF `+0x001C`。
4. PMU1 的 `PD_VO0` 已上电且 `GATE_CON55` bit10 门开时，读 VO0 GRF `+0x0000`；否则不读。
5. 解码并写一行日志：模式、方向、DP 通道、LCPLL 与 ROPLL 是否锁定、SuperSpeed 口开关。
6. 进入 D0 时按解码结果接管：结果是"USB3 加 DP 2 通道、方向明确、LCPLL 锁定"时，`Mode` 记 `UsbDp2`、`Flip` 记读到的方向，不重新初始化。固件留下的是正插；驱动重新进入 D0（重启设备、从睡眠恢复）时读到的可能是它自己上一次设的反插，同样沿用。其余情况 `Mode` 记 `None`，第一次设方向时完整初始化。日志里"是否沿用固件状态"一行只按正插判定，用于与固件的状态对照。

- 判定是纯函数，输入为上述寄存器读数，主机单测按固件状态、全部复位、时钟关闭三组读数覆盖。
- 不读的块在日志里写明原因（时钟门关、复位中、电源域断电）与当时的读数。

## DPA-TC-PHY-ORIEN 方向与缺省映射

### 触发条件

连接器驱动收到 UcmTcpciCx 设插头方向的请求时。

### 流程

1. 按方向算缺省映射（引脚分配 D）：正插 DP 通道 0～3 在 PHY 通道 2、3、1、0，PHY 通道 0、1 为 USB；反插 DP 通道 0～3 在 PHY 通道 0、1、3、2，PHY 通道 2、3 为 USB；AUX 正插不反相、反插反相。
2. `Mode` 已是 `UsbDp2` 且 `Flip` 相同：不动硬件，返回。
3. 否则按"带 USB 保护的重新初始化"一节执行，目标模式 `UsbDp2`。

- 拔出时不重新初始化，映射保持；下一次接上方向相同时不动硬件。原因：每次重新初始化都要关一次 SuperSpeed 口。例外：拔出时停在 `Dp4`（没有通道分给 USB）要回到 `UsbDp2`，否则下一个 USB3 设备没有通道。
- 时钟门（`GATE_CON02` bit8、`GATE_CON72` bit2）关着时不重新初始化，记失败并写出两个门控寄存器的读数：本模块不开关这两个门，固件留着它们开。

## DPA-TC-PHY-MODE 引脚分配与模式

| 引脚分配 | 目标模式 | DP 通道 | 动作 |
|---|---|---|---|
| D | `UsbDp2` | 2 | 当前已是 `UsbDp2`：不动；否则重新初始化 |
| C、E | `Dp4` | 4 | 重新初始化为纯 DP；SuperSpeed 口保持关闭 |
| 退出 DP 模式 | `UsbDp2` | 2 | 当前是 `Dp4` 时重新初始化并打开 SuperSpeed 口；当前是 `UsbDp2` 时仅关 DP 侧 |

- `Dp4` 时没有 USB3 的通道，USB 仅剩 USB2。这是引脚分配 C、E 本身的规定，不是故障；USB2 设备与集线器保持连接。

### 带 USB 保护的重新初始化

1. USB GRF `+0x001C` 写 `0x1100`（掩码 `0xFFFF`），关闭 USB3 OTG0 的 SuperSpeed 口；`U3Disabled` 置 1；等 10 µs。
2. 按组合 PHY 文档的"初始化序列"执行：置位五个复位、等 10 ms、`rx_lfps`（目标模式含 USB 时）、`low_pwrn`、放开 `pma_apb` 与 `pcs_apb`、写初始化表与 24 MHz 参考时钟表、写通道用途、放开 `init`（含 USB）或置 `CMN_DP_RSTN.bit3`（含 DP）、放开 `cmn` 与 `lane`（含 USB）。
3. 目标模式含 USB 时，轮询 LCPLL 锁定（前 2 ms 每 200 µs 一次，之后每 1 ms 一次，100 ms 超时）。LCPLL 锁定后读一次当前方向的 CDR 锁定位并记下，不为它等待：主线驱动为它再轮询 100 ms，没有接 USB3 设备时必然超时，而超时也不判失败 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:765-779]。
4. LCPLL 不锁定时重做一次第 2、3 步。主线驱动注明：之前的软件用过 USB 时，PLL 第一次可能锁不上 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:745-763]。
5. 成功且目标模式含 USB：USB GRF `+0x001C` 写 `0x0188`，打开 SuperSpeed 口，`U3Disabled` 清 0。
6. 成功：更新 `Mode`、`Flip`、映射；DP 侧记为下电。

### 失败时的回退

| 失败 | 处理 |
|---|---|
| 切到 `Dp4` 失败 | 按同一方向重新初始化为 `UsbDp2`；成功则打开 SuperSpeed 口。DP 记为失败，GPU 内核驱动按断开处理 |
| 切到 `UsbDp2` 失败（两次） | `Mode` 记 `None`，SuperSpeed 口保持关闭，USB2 仍可用；`Failed` 记步号与读数。下一次设方向时再试 |
| CDR 不锁定（LCPLL 已锁） | 仅写日志，不判失败：没有接 USB3 设备时 CDR 不会锁定 [推断] |

- 每个失败写一行日志：步号、寄存器、期望值与读数。同一原因仅写第一次，之后计数。
- 切到纯 DP（`Dp4`）时不清 `rx_lfps`，与主线相同：`rk_udphy_init` 只在目标模式含 USB 时置这一位，纯 DP 时不写它 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:798-800]；主线全文只有这一处写 `rx_lfps`（其余是字段定义）。留着它的影响未查到；推断只关系 LFPS 接收电路的功耗，纯 DP 时 SuperSpeed 口已由 USB GRF 关闭 [推断]。

## DPA-TC-PHY-DP DP 侧

### 上电与下电

上电（GPU 内核驱动调 `DpPhyPowerOn`）：

1. `Mode` 为 `None` 或 DP 未配置时返回 `STATUS_DEVICE_NOT_READY`。
2. 核对 PHY 的两个时钟门开、`PD_VO0` 已上电、`GATE_CON55` bit10 门开；不满足时返回 `STATUS_DEVICE_NOT_READY`，日志写出读数，不写任何寄存器。
3. `CMN_LANE_MUX_AND_EN.bit3:0` 打开承载 DP 的 PHY 通道（当前映射的全部 DP 通道）；写 VO0 GRF `+0x0000`：DP 通道选择、AUX 两个极性位、HPD 模拟位（按 `HpdHigh`）；清 `VoGrfPending`。
4. 等 10 ms 后返回。原因：PHY 上电后立即发 AUX 会出错 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1065-1070]。

下电：`CMN_LANE_MUX_AND_EN.bit3:0` 清 0，`CMN_DP_RSTN.bit2` 清 0。

- `PD_VO0` 与 VO0 的时钟由 GPU 内核驱动在使用 DP 控制器之前打开（[DP 控制器的设计](../../output/controller/design.md)）。本模块仅核对，不打开。

### 设速率与设摆幅

按组合 PHY 文档的"设速率"与"设摆幅与预加重"执行。

- 入参核对：速率仅接受 1620、2700、5400、8100（Mbps 每通道）；通道数仅接受 1、2、4 且不大于 `DpLanes`；摆幅与预加重各 0～3、两者之和不大于 3。不合格时返回 `STATUS_INVALID_PARAMETER`，日志写出字段与取值。
- 次序：设速率要在 DP 上电之后，设摆幅要在设过速率之后（摆幅表按速率档取）；次序不对时返回 `STATUS_DEVICE_NOT_READY`。
- ROPLL 1 ms 内不锁定时返回 `STATUS_IO_TIMEOUT`，日志写出 `CMN_ANA_ROPLL_DONE` 的读数。
- 摆幅表在 RBR、HBR 时使用 Type-C 的那一张。

### HPD 模拟位

- 连接器驱动收到 HPD 变化时调本模块写 VO0 GRF 的 bit11:10：高写 `3`，低写 `1`。VO0 GRF 不可写时（`PD_VO0` 断电）仅记 `HpdHigh` 与 `VoGrfPending`，在下一次 DP 上电时写入。
- 本模块不模拟 IRQ_HPD 脉冲。DP 控制器的 `FORCE_HPD` 为 1，IRQ_HPD 以事件交给 GPU 内核驱动，见[连接器驱动的设计](../connector/design.md#DPA-TC-CONN-ALT%20交替模式)。

## 并发与加锁

- IRQL：全部在 PASSIVE。重新初始化含 10 ms 等待与最长 100 ms 的轮询，不能在 DISPATCH 调用。
- `PhyLock`（`WDFWAITLOCK`）：串行化全部 PHY 操作。连接器驱动的请求处理与 GPU 内核驱动的接口调用都经它。持 `PhyLock` 时不取连接器驱动的 `SpbLock`；唯一允许的嵌套是 DP 授权按 `PhyLock` → `StateLock` 复核许可与配置，不允许反向。
- GPU 内核驱动在链路训练中逐次调设摆幅，每次持锁时间为四次寄存器写，不阻塞连接器的请求处理超过 1 ms [推断]。
- 重新初始化期间收到的 DP 调用等锁完成后执行；若模式已变，DP 调用按新状态核对。
- 映射的建立与撤销都在 `PhyLock` 内。GPU 内核驱动经接口表的调用不经过框架的电源管理，可能与连接器驱动释放硬件资源同时发生：释放时持 `PhyLock` 先把设备记为已停止、再撤映射，正在持锁访问 PHY 的调用因此先做完；之后的调用在映射处被拒绝（`STATUS_DEVICE_NOT_READY`），不会重新映射。每个 PHY 操作取到 `PhyLock` 后再核对一次映射还在，映射已撤掉时同样拒绝。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 接上时按引脚分配 D 的缺省映射初始化，引脚分配 D 不再重新初始化 | 当 DP 配置为 D 时，若再重新初始化，USB3 设备要断开一次。按 D 的映射先初始化，之后进入 DP 仅打开 DP 侧，USB3 不受影响 | 接上时仅按 USB 4 通道初始化（PHY 不支持 4 通道 USB）；进入 DP 时重新初始化 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:626-650] |
| 重新初始化前后关、开 SuperSpeed 口 | 当 PHY 被复位而 USB3 OTG0 仍在 SuperSpeed 工作时，控制器会看到链路异常。主线驱动在重新初始化前后这样做 | 不关 SuperSpeed 口直接复位 PHY | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1014-1025] |
| 接管固件状态，固件已按正插初始化时不重新初始化 | 当开机时设备正插接着，USB3 已在 SuperSpeed 工作；驱动启动时重新初始化会使它断开一次 | 驱动启动时一律重新初始化 | [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#UEFI%20固件交给系统时的状态) |
| 拔出时不重新初始化 | 当下一次以相同方向接上时，不必再关一次 SuperSpeed 口 | 拔出时恢复固件状态 | [推断] |
| 切到 DP 4 通道失败时回到 USB3 加 DP 2 通道 | 当 PHY 切换失败时，保留 USB 比保留 DP 重要（设计要求 USB 一侧不因 DP 而断开） | 停在失败状态 | [USB-C DisplayPort 输出](../../README.md) |
| VO0 GRF 不可写时延后写入 | 当 `PD_VO0` 断电时访问 VO0 GRF 有使总线停止响应的风险。DP 上电前 GPU 内核驱动必定打开 `PD_VO0`，届时一次写入 | 由本模块打开 `PD_VO0`（与 GPU 内核驱动争管同一电源域） | [推断] |
