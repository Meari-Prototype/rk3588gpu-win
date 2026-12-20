# 热插拔的硬件与开发板事实

## 采样点

- `SYS_GRF` 基址 `0xFD58C000`，偏移 `+0x384`（`SOC_STATUS1`），bit24 是 hdmi1 的 HPD 电平，bit16 是 hdmi0 的。寄存器与位定义见外部组件 VOP2 与 HDMI 的[第二个口的上电前提](../../../external/vop2-hdmi/README.md#第二个口的上电前提)。
- bit 为 1 表示显示器接上。旧路径的探测与 DDC 读 EDID 前的挡板用同一位。
- EDK2 把这两位叫 `RK3588_HDMI0_LEVEL_INT`（bit16）与 `RK3588_HDMI1_LEVEL_INT`（bit24），按端口号取其中一位判连接 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:36]。
- 轮询线程读 bit24；`Port0Hotplug` 非 0 时同一次读数再取 bit16。0xE03 查询时读一次 bit16。
- 前提核对另记一行 `hpd 0/1 ok/miss`，那是模式设置的日志。

## 开发板实测

- 同一条寄存器里其它位会变，采样值不只有 bit24。拔掉时读到 `0x005f2240`、`0x009f2240`、`0x00df2240`，插回时读到 `0x1d7f2240`、`0x1dbf2240`、`0x1dff2240`。因此判连接只看 bit24，不比较整字。
- 另一次开机后拔插的取值为 `0x005f2240`（断开）与 `0x1d7f2250`（接上），低字节也会变。
- 第一个口接 Linkr 采集卡、能检测到时，开机播种值 `0x1d3f2240` 的 bit16 为 1。上一条的 `0x005f2240` 是第二个口拔线时的读数：bit24 为 0，bit16 仍为 1。
- 第一个口接 Linkr、热插拔一直为低的那次开机，播种值为 `0x1d200240`：bit16～20 全为 0，`[15:13]` 为 0；同一次 0xE03 查询读到 `0x1d200270`，这几位相同。各位的含义见下一节。
- 实测延迟：拔掉不少于 2 s 报告出：第二个口的低电平要超过 `RKG_DISP_HPD_PULSE_MS` = 2000 ms 才按拔掉处置（`dispout_hpd.h` 的脉冲规则），第一个口要连续 8 个 250 ms 采样（即 2 s）；早于这条脉冲规则的读数是拔掉约 1 s。插回约 0.3 s 报告出，接上方向的轮询与去抖最多占 500 ms。其余延迟在系统侧（显示器对象的消失与出现）。
- 显示器关机但线接着时 HPD 电平是否变化未确认。若不变，驱动仍然输出，系统把桌面延伸到黑屏上 [推断]。
- Pixio PX27U Wave 会自己发 HPD 脉冲。TMDS 停止约 18 s 后，它把 HPD 拉低约 0.8 s，推断是进入待机。待机时重新点亮，约 2 s 后再拉低一次，同样约 0.8 s。换模式时 TMDS 只停不到 1 s，没有这个脉冲。从无信号收到信号约 1.3～1.6 s 后，它也把 HPD 拉低约 0.65 s（开发板实测 631、642、679 ms），开机第一次点亮与第二个口关着之后被提交点亮时都有。去抖后的下降沿先压着：低电平不超过 2 000 ms（`RKG_DISP_HPD_PULSE_MS`）又回到高时整段忽略，不关输出、不清 EDID 缓存、不报告，并按"EDID 可能变了"重读比对，不同才按一次拔插上报；超过 2 000 ms 按拔掉处置。规则不看拓扑、点亮状态与显示器电源，见[第二个口的 HPD 脉冲](design.md#第二个口的%20HPD%20脉冲)。

## `SOC_STATUS1` 里两个口的各位

| 位（hdmi0） | 位（hdmi1） | EDK2 的名称 | 说明 |
|---|---|---|---|
| 16 | 24 | `LEVEL_INT` | 本驱动与 EDK2 判连接用的一位 |
| 17 | 25 | `OHPD_INT` | 未确认说明 |
| 18 | 26 | `IHPD_PORT` | 未确认说明 |
| 19 | 27 | `HPD_PORT_LEVEL` | 按名称是引脚上的电平 [推断] |
| 20 | 28 | `LOW_MORETHAN100MS` | 未确认说明；开发板实测接上时为 1 |
| `[15:13]` | `[23:21]` | `INTR_CHANGE_CNT` | 按名称是电平变化的计数 [推断] |

- 位名取自 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:36-48]。本机的 TRM 文本没有 `SYS_GRF` 一章，各位的确切含义未确认。
- 开发板实测的读数：

| 读数 | 场景 | hdmi0 的 bit16～20 | hdmi0 的 `[15:13]` | hdmi1 的 bit24 |
|---|---|---|---|---|
| `0x1d3f2240` | Linkr 接第一个口，能检测到 | 全 1 | 1 | 1 |
| `0x1d7f6240` | Pixio 接第一个口 | 全 1 | 3 | 1 |
| `0x005f2240` | 第二个口拔线 | 全 1 | 1 | 0 |
| `0x1d200240` | Linkr 接第一个口，热插拔一直为低 | 全 0 | 0 | 1 |

## 第一个口的 HPD 电路

| 项 | 内容 | 依据 |
|---|---|---|
| 引脚 | `GPIO1_A5`，复用号 5（`hdmim0_tx0_hpd`）；第二个口是 `GPIO1_A6`（`hdmim0_tx1_hpd`）。UEFI 在点亮前设复用并设"无上下拉" | [参考: edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c:333-357] |
| Linux 设备树 | hdmi0 节点的 pinctrl 含 `hdmim0_tx0_hpd` | [参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:185-188] |
| HPD 路径 | 接口的 HPD 脚经一级 2SK3018 电平转换接到 SoC 一侧的网络 `HDMITX0_HPDIN_M1`；网络名带 `M1`，原理图上它标在 `GPIO1_A5`（功能名 `HDMI_TX0_HPD_M0`）一侧 | [参考: edk2-rock5t/radxa_rock5t_schematic_v1.2_20250109.pdf:PDF 第 14、17 页] |
| 接口 +5V | 接口的 +5V 脚接 `VCC5V_HDMI_TX0`，由 `VCC5V0_SYS` 经 1N5819W 肖特基二极管供给；原理图文本里这一路没有开关管或使能脚。本板第一个口的这颗二极管（丝印 D2）开路，接口 +5V 脚没有电（实测，按永久损坏处理；见 [troubleshooting.md](troubleshooting.md#Linkr%20接第一个口时热插拔一直为低)） | [参考: edk2-rock5t/radxa_rock5t_schematic_v1.2_20250109.pdf:PDF 第 17 页] |
| `SOC_CON7` | `SYS_GRF` `+0x31C` 的 `[13:12]` 是两个口的 HPD 通路位；EDK2 点亮任一口时两位一起置 1，本驱动只在本口那一位为 0 时置 1，不清 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:34-35、145-167]；`RkgDispHdmiQpGrfIomux`（`driver/dispout_hdmiqp.c`） |
| `SOC_CON2` | `SYS_GRF` `+0x308` 有两个口的 HPD 中断位：bit13、bit12 是 hdmi0 的屏蔽与清除，bit15、bit14 是 hdmi1 的屏蔽与清除。EDK2 只定义了这几个位，没有写这个寄存器；本驱动也不写它（只轮询 `SOC_STATUS1`，不用 HPD 中断） | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:29-33]；`driver/dispout_hpd.c` |

- 软件能改的只有引脚复用、上下拉、`SOC_CON7` 的通路位与 `SOC_CON2` 的 HPD 中断屏蔽、清除位；本驱动与 EDK2 都不写 `SOC_CON2`。本驱动不写 `GPIO1` 的复用与上下拉：DDC/CI 只把本口的 DDC 两根线临时切成 GPIO，事务结束后切回（`driver/dispout_ddcci.c`）。
- 接口 +5V 没有软件开关 [推断]：原理图文本里这一路只有二极管。
- 接收端的 HPD 由它自己驱动。有的接收端靠源端的 +5V 给 HPD 与 EDID 存储器供电，有的接收端自带电源 [推断]；本机参考没有 Linkr 与 Pixio 的电源设计。开发板实测：Linkr 在没有 +5V 的第一个口拉不高 HPD，Pixio 接同一个口正常。

## 电源与时序前提

- 读 HPD 不要求 hdmi1 的 TMDS 端接（TX_ON 是 GPIO0_PB7，只管端接）。
- HPD 只表示线缆与显示器在不在，不表示端口已点亮。点亮与读 EDID 的顺序见模式设置的[设计](../../topology/mode-set/design.md)。
