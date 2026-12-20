# 模式设置：硬件与外部事实

- 文档号：`DSP-TOP-MODE`。

本文件写前提核对读的寄存器块与开发板实测值。

## 前提核对读的块

| 块 | 物理基址 | 读的寄存器 | 寄存器事实在哪 |
|---|---|---|---|
| CRU | `0xFD7C0000` | `GATE_CON59`、`GATE_CON61`、`GATE_CON72`、`GATE_CON73` | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#第二个口的上电前提) |
| PMU1 | `0xFD8D8000` | `+0x150`、`+0x290` | 同上 |
| PMU1CRU | `0xFD7F0000` | `GATE_CON5`、`SOFTRST_CON03`、`SOFTRST_CON04` | 门见同上；三个 PHY1 复位见 [HDMI PHY 与锁相环](../../hdmi/phy-pll/platform.md#PMU1CRU%20的%20PHY%20软复位) |
| SYS_GRF | `0xFD58C000` | `SOC_STATUS1` | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#第二个口的上电前提) |
| VOP_GRF | `0xFD5A4000` | `VOP_CON2` | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#共享寄存器里的%20hdmi1%20字段) |
| VOP2 主窗 | `0xFDD90000`（新表取 `GPU0` `_CRS` 给的资源地址） | `DSP_IF_EN`、`DSP_IF_CTRL`、`SYS_STATUS0` | [视频端口与图层](../../hdmi/vp-layers/platform.md)与[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#寄存器与提交值) |

## 开发板实测值

旧路径（HDMI 显示驱动）的只读探测给出“前提满足”时的基线。新路径开机时读到的值与此相同，只有 PMU1 `+0x290` 是 `0xFFFF8001`（bit1 属于别的电源域，bit18 仍为 1）。

| 项目 | 值 |
|---|---|
| `GATE_CON59` / `61` / `72` / `73` | 全 `0x00000000`（门全开） |
| PMU1 `+0x150` / `+0x290` | `0x00000000` / `0xFFFF8003`（`PD_VO1` 请求开、完成） |
| `SOC_STATUS1` | `0x1DBF6240`（bit24 = 1，HPD 高） |
| `DSP_IF_EN` | `0x00020008`（bit5 = 0，hdmi1 空闲） |
| `SYS_STATUS0` | `0x00001002`（bit15 = 0，ESMART 已上电） |
| PHY1 三个复位（开机） | `SOFTRST_CON03` = `0x00008000`、`SOFTRST_CON04` = `0x00000003`（三个都在复位中） |
| 旧路径 `hdmi1 light gate` 全满足 | `switch 1 hpd 1 port_free 1 row 1 clk 1 phy1_pclk 1` |

- 三个 PHY1 复位开机时是置位，由点亮序列自己放开；前提核对只记现值。
- `PD_VO1` 的请求位 `+0x150` 读 0、完成位 `+0x290` 读 1 是“已上电”的口径；`+0x290` 的其余位是别的域的完成位，只取 bit18。
