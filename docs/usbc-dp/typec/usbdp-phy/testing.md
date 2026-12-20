# USB 与 DP 组合 PHY 的测试

本文件写组合 PHY0 的单元测试与开发板测试。寄存器、位与读前的前提见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md)，实现见 [design.md](design.md)，诊断命令与日志行见[连接器驱动的 reference.md](../connector/reference.md)。

## 单元测试

主机单测在 `test/hosttest_usbc.c`，与驱动共用 `usbc/phy_calc.h` 与 `usbc/usbc_ioctl.h`（都不含内核头），在电脑上以 MSVC x64 用户态编译运行。组名为 `DPA-TC-PHY-PROBE`（只读探测）与 `DPA-TC-PHY-ORIEN`（通道映射、VO0 GRF 的取值与 DP 参数）。

`DPA-TC-PHY-ORIEN` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 通道映射 | 两种模式与两个方向的四种组合；模式为未初始化、方向不明 | USB3 加 DP 2 通道：正插通道用途 `0xC`、反插 `0x3`；DP 4 通道 `0xF`；正插 DP 通道 0～3 在 PHY 通道 2、3、1、0 且 AUX 不反相，反插在 0、1、3、2 且反相；不合格的输入被拒绝且不改输出；写出的用途位由只读探测的解码解回同一个模式与方向 |
| DP 发送使能 | 上面的映射取 2、4、1 个通道 | `0xC`、`0x3`、`0xF`、`0x4` |
| VO0 GRF 的写入值 | 四种映射、HPD 高与低 | 正插 2 通道 `0x0FFF0440`（HPD 低）与 `0x0FFF0C40`（高），通道选择 `0x40` 与固件留下的相同；反插 2 通道 HPD 高 `0x0FFF0F04`；4 通道的通道选择正插 `0x4B`、反插 `0xB4`；只写 HPD 时 `0x0C000C00` 与 `0x0C000400` |
| 引脚分配到模式 | 系统枚举的 0 与 1～11 各一遍 | C、E 为 DP 4 通道，D 为 USB3 加 DP 2 通道，其余不支持 |
| 速率与通道数 | 1620、2700、5400、8100 与两个别的值；通道数 0～4 配 2 或 4 个可用通道 | 四档速率对应 0～3，其余被拒绝；通道数只接受 1、2、4 且不大于可用通道数 |
| 驱动参数表 | 四档速率 × 摆幅 0～3 × 预加重 0～3 | 两者之和不大于 3 的 40 种组合各有四个非零的值，其余取不到；RBR 与 HBR 在摆幅 2、预加重 0 上用 Type-C 的那一组（`0x43`、`0x67`）；发送时钟反相位仅在 RBR、HBR 的 DP 通道上为 1 |

驱动参数表、初始化序列与 24 MHz 参考时钟序列的取值来自 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#初始化序列)所引的主线驱动；单测核对表的形状与几个代表值，不逐项核对序列。

`DPA-TC-PHY-PROBE` 的各项：

| 项 | 输入 | 判据 |
|---|---|---|
| 读前核对 | 固件状态（`GATE_CON02` = `0x50`、`GATE_CON72` = `0x0`、五个复位全 `0`、`PMU1 +0x290` = `0xFFFF8003`）；全部复位（`SOFTRST_CON02` = `0xF00`、`SOFTRST_CON72` = `0x4`）；时钟门关（`GATE_CON02` = `0x150`、`GATE_CON72` = `0x4`） | 第一组两项都不跳过；第二组只给出 `USBC_PHY_SKIP_PMA_RESET`；第三组只给出 `USBC_PHY_SKIP_PMA_GATE` |
| VO0 GRF 的前提 | `PD_VO0` 上电位为 0、`GATE_CON55` bit10 为 1、两者同时 | 分别为 `USBC_PHY_SKIP_VO0_POWER`、`USBC_PHY_SKIP_VO0_GATE`、两者之和 |
| 固件状态解码 | `0x0288` = `0xC0`（PHY 通道 2、3 给 DP）、`0x028C` = `0x0`、`0x0350` bit7 置位、`0x0354` 为 `0`、`0x038C` bit3 与 bit2 置位、`0x0B84` bit0 置位、`USBDPPHY GRF +0x0004` = `0x6000`、`USB GRF +0x001C` = `0x0188`、`VO0 GRF +0x0000` = `0x40` | 模式 `usbdp2`、方向 `normal`、2 个 DP 通道、LCPLL 锁定、ROPLL 未锁、`dp-reset` 放开、CDR 通道 0 锁定、`low_pwrn` 与 `rx_lfps` 为 1、SuperSpeed 口 `open`、VO0 的通道选择 `0x40`、AUX 未反相、判定为沿用固件状态 |
| 全部复位后解码 | 去掉 PMA 的八项 | 模式 `none`、方向 `unknown`、不沿用固件状态 |
| 用途位的其余取值 | `0x03`（通道 0、1 给 DP）、`0x0F`（四个通道都给 DP）、`0x00`、`0x07`（三个通道）、`0x06`（相邻通道各一个） | 前者为 `usbdp2` 且方向 `flip`；第二个为 `dp4` 且方向不由读数决定；后三个为 `none` |
| DP 通道数 | `0x0F`、`0x0C`、`0x03`、`0x05`、`0x00` | 4、2、2、2、0 |
| SuperSpeed 口 | `0x0188`、`0x1100`、`0x0180`、`0xFFFF0188` | `open`、`closed`、`other`；只按 bit15:0 判定 |
| 沿用固件状态 | 三个条件全中、LCPLL 未锁、反插、`dp4`、什么都没读到 | 只有全中时为 1 |
| VO0 的 AUX 极性 | `VO0 GRF +0x0000` = `0x300` | 输出与输入都反相，通道选择为 0 |

运行：

```
pwsh -NoProfile -File test\run-usbc.ps1
```

判据：`compile: ok (0 warnings)`、`0 FAIL`、最后一行 `SELFTEST-USBC: PASS`，退出码 0。逐条输出在 `test\out\usbc\hosttest_usbc.txt`，其中 `[DPA-TC-PHY-PROBE]` 与 `[DPA-TC-PHY-ORIEN layout]` 两节的小计不得有 FAIL。

## 开发板测试

前提：连接器驱动已按[连接器驱动的测试](../connector/testing.md)装好，设备状态为 `OK`。

1. USB-C 口不接任何设备，运行：

   ```
   pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 phy
   ```

   判据：`phy: snapshot v1, 17 registers, 17 read, mapped yes`；`skipped: none`；五个 CRU 与 PMU1 的六个原值与 [platform.md](platform.md) 的"时钟与电源"一节的开发板实测（Windows 运行中，USB-C 口未接设备）一条一致（`CRU_GATE_CON02` 的 bit8、`CRU_GATE_CON72` 的 bit2、两个软复位寄存器的五个位按位判读，不核对整个字）；`mode=usbdp2 direction=normal dp-lanes=2`、`lcpll=locked`、`superspeed=open`、`reuse-firmware: yes`。读数的原文写进 [platform.md](platform.md) 的"时钟与电源"一节的开发板实测（Windows 运行中，USB-C 口未接设备）一条，并作为真实输入补进单测（另起一张小修单）。

2. 运行 `usbcdiag.ps1 state`。判据：`phy: mapped yes, probes=` 的探测次数大于 0（进入 D0 时探测一次，取 `phy` 再探测一次）；`phy last:` 一行与第 1 步一致。

3. 运行 `usbcdiag.ps1 log`。判据：有 `I phy: mapped (...)`、`I phy: probe (mode usbdp2, normal, 2 dp lanes, lcpll locked, ropll unlocked, superspeed open)` 与 `I phy: firmware state reused (usbdp2, normal, lcpll locked)` 三行。

4. 时钟门关、APB 复位中或 `PD_VO0` 断电时驱动不读对应的块。开发板上这三项前提由固件与系统其他驱动决定，本模块不改，因此以读数为准：出现 `W phy: pma not read (...)` 或 `W phy: vo0 grf not read (...)` 时，`usbcdiag.ps1 phy` 对应的寄存器行写 `not read`，`skipped:` 一行列出原因，`state` 的 `skipped-pma` 或 `skipped-vo0` 加 1。判据是这三处内容互相一致，日志行里带当时的读数。

5. 恢复设备的判据：`pnputil /restart-device "ACPI\RKCP3007\0"` 之后设备回到 `OK`，`usbcdiag.ps1 phy` 仍有完整的 17 项读数（释放硬件资源时撤掉映射，重新进入 D0 时重新映射）。

方向与模式切换的步骤并在[连接器驱动的测试](../connector/testing.md#开发板测试)的第 4～6 步里，尚未执行：

- 反插（第 5 步）：`phy counters:` 的 `reinits` 加 1、`failures` 为 0；`usbcdiag.ps1 phy` 读到 `PMA_LANE_MUX` 的 bit7:4 为 `0x3`、`lcpll=locked`、`USB_GRF1C` 为 `0x0188`。
- 引脚分配 C、E（第 4 步）：`phy now: mode=dp4`，`USB_GRF1C` 为 `0x1100`（SuperSpeed 口关闭，USB2 仍可用）；拔出后回到 `usbdp2`，`USB_GRF1C` 回到 `0x0188`。
- 重新初始化期间 USB3 OTG0 的 SuperSpeed 口关开各一次：接着的 USB3 设备重新枚举一次属正常。
- `phy failure: yes` 时 `step` 与 `value` 给出失败的步号与读数，日志有对应的 `E phy:` 行；LCPLL 两次都不锁定时 SuperSpeed 口保持关闭，USB2 设备不受影响。
- DP 侧（上电、设速率、设摆幅）由 GPU 内核驱动调用，要等显示目标接入之后才能在开发板上运行。

## 验证记录

方向与模式切换、DP 侧的记录见下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-01 | 30.0.1130.2029，连接器驱动 0.23.42.58 | 通过，开发板实测，显示器的 USB-C 线直连：反插 `phy: reinit ok (dp4, flip)`、`phy now: mode=dp4 direction=flip dp-lanes=4 superspeed-port closed by driver`，正插 `mode=dp4 direction=normal`，方向改变时 `reinits` 增加，`failures=0`，`phy failure: no`；DP 侧 `phy dp: powered=1 rate=hbr2 lanes=4 hpd=1`，两个方向的四通道 5.4 Gbps 链路训练通过；拔出后回到 `mode=usbdp2`、`superspeed-port open`。一个方向在一次接上后链路丢失三次，摆幅与预加重的取值是否照参考采用还没有审查 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:usbc/phy_usbdp.c`、`gpu-win:usbc/phy_calc.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-usbc.ps1` | `^SELFTEST-USBC: PASS$` |

- `code` 取 [README.md](README.md)"代码位置"表的两个文件。PHY0 读数的诊断布局在 `usbc_ioctl.h`，DP 侧的入口表在 `usbc/dpif.c`，两者都归[连接器驱动](../connector/README.md)（`DPA-TC-CONN`），不写进来。
- `unit` 运行整份 `hosttest_usbc`，本模块是其中 `DPA-TC-PHY-PROBE` 与 `DPA-TC-PHY-ORIEN layout` 两组；连接器的各组失败时这一项同样不通过。
- 本模块目录下没有判据文件，表里没有切片："开发板测试"一节的五步还没有写成判据文件。插头方向的读数（`phy now: … direction=…`）由连接器的切片 `DPA-TC-CONN:flip-detect` 判，写在[连接器驱动的测试](../connector/testing.md)，不写进本表。
