# 复位的硬件事实

本文件写 vdec0 的硬复位（经复位线）与软复位（写解码核的寄存器）涉及的寄存器、位与 Linux 的做法，以及复位对 IOMMU 的影响。复位序列的设计见 [design.md](design.md)；复位线在 CRU 里的地址公式与写协议见[电源域与时钟的硬件事实](../power-clock/platform.md#CRU)；IOMMU 的寄存器见[瑞芯微 IOMMU 第 2 版的硬件事实](../../iommu/rk-iommu/platform.md)。

## 依据的来源

下表的参考源码位于仓库旁的外置参考目录（`ext-src/`，只读，不随本仓库分发）。

| 简称 | 内容 | 本地路径 | 版本 | 许可证 |
|---|---|---|---|---|
| 厂商内核 | 瑞芯微内核的 MPP 服务驱动 `drivers/video/rockchip/mpp/` 与 IOMMU 驱动 | `ext-src/rockchip-kernel-6.1-mpp/` | `develop-6.1` 分支，内核 6.1.172 | MPP 驱动为 `GPL-2.0+ OR MIT` |
| 主线源码 | Linux 主线的 `rkvdec` 驱动与 RK3588 的复位线定义 | `ext-src/linux-mainline-video/` | Linux 7.4-rc1 | GPL-2.0，仅阅读 |

## 两条复位路径

| 路径 | 复位什么 | 由谁写 | 依据 |
|---|---|---|---|
| 硬复位 | 经 CRU 的复位线复位 `PD_RKVDEC0` 的整个单元，含两组 IOMMU | 写 `SOFTRST_CON(40)` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1505-1534]` |
| 软复位 | 只复位解码核内部，不动 IOMMU | 写 vdec0 function 段的 `0x2C` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1839-1845]` |

## 硬复位的复位线

`SOFTRST_CON(40)` 的地址是 `0xAA0`，位为 1 表示复位保持。RK3588 的软复位寄存器用高 16 位作逐位写使能：拉住一条复位线时写 `BIT(位) | (BIT(位) << 16)`，撤销时写 `BIT(位) << 16` `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/softrst.c:37-38、:69-70]`。RK3588 按这个协议登记软复位寄存器 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:851-857]`。

| 位 | 复位线 | 设备树的 `resets` 编号与名字 | 依据 |
|---|---|---|---|
| bit3 | `H_RKVDEC0` | `0x283` `video_h` | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:420-428]` |
| bit4 | `A_RKVDEC0` | `0x284` `video_a` | 同上 |
| bit5 | `H_RKVDEC0_BIU` | 开发板设备树没有列出 | 同上 |
| bit6 | `A_RKVDEC0_BIU` | 开发板设备树没有列出 | 同上 |
| bit7 | `RKVDEC0_CA` | `0x287` `video_cabac` | 同上 |
| bit8 | `RKVDEC0_HEVC_CA` | `0x288` `video_hevc_cabac` | 同上 |
| bit9 | `RKVDEC0_CORE` | `0x289` `video_core` | 同上 |

- 设备树的编号等于 16 × 寄存器号 + 位。vdec0 节点列出五根复位线，名字是 `video_a`、`video_h`、`video_core`、`video_cabac`、`video_hevc_cabac`。
- 开发板的 vdec0 节点没有 `niu_a`、`niu_h` 两根复位线，厂商驱动取这两根时各写一行错误日志，取到的句柄为空 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1299-1304][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:640-667]`。空句柄的复位与撤销都不写寄存器。
- 厂商驱动拉住与撤销复位线的顺序都是先总线（`A`、`H`）、后核内（`core`、`cabac`、`hevc_cabac`），两者之间 `udelay(5)` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1515-1529]`。
- 拉住复位线之前，厂商驱动先写 PMU 的总线空闲请求，撤销之后取消请求 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1514、:1530]`。开发板的 vdec0 节点带 `rockchip,skip-pmu-idle-request`，`mpp_pmu_idle_request` 在这种情况下直接返回，不写 PMU `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]`。

## 软复位的寄存器

偏移相对 vdec0 function 段，段的基址是 `0xFDC38100`，窗口基址是 `0xFDC38000`。

| 寄存器 | 位 | 含义 | 依据 |
|---|---|---|---|
| `0x2C` | bit20 | `RKVDEC_SOFTREST_EN`，写 1 启动软复位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:38]` |
| `0x380` | bit9 | `RKVDEC_SOFT_RESET_READY`，软复位已完成 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:60]` |
| `0x380` | bit0、bit1 | `RKVDEC_IRQ`、`RKVDEC_IRQ_RAW`，中断与中断原状态 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:68-69]` |
| `0x380` | bit2～bit8 | 就绪、总线、错误、超时、缓冲空、运动矢量错误、CABAC 完成七种状态 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:61-67]` |
| `0x440` | bit0 | 总线空闲 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.h:23-25]` |

- 厂商驱动的软复位顺序：写 `0x2C` 为 bit20（整字直写）→ `udelay(5)` → 读 `0x380` 查 bit9 → 写 `0x380` 为 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1839-1845]`。
- 写 `0x380` 为 0 同时清掉中断状态与软复位就绪位。中断处理里也写 0：读到 `0x380` 之后写 0 撤掉电平线 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-659]`。
- 软复位之后厂商驱动还读 `0x440` 核对总线空闲，不通过时写一行错误 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1848-1850]`。

## Linux 复位时的状态与顺序

厂商驱动复位一个解码核时按固定顺序做四件事 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:689-726]`：

1. 关闭本单元与 IOMMU 的硬中断。
2. 取 IOMMU 与复位组的写锁。
3. 调本硬件的复位回调。
4. 重新打开 IOMMU，再解锁并打开中断。

- 第 3 步在 RK3588 上是 `rkvdec2_sip_reset`：固件服务可用时经 SMC 调 `sip_smc_vpu_reset`，否则走复位线 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1487-1503、:1591-1598]`。
- 第 4 步是关闭 IOMMU 再打开，即 `rockchip_iommu_disable` 与 `rockchip_iommu_enable` 各一次 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:611-624]`。
- 复位时电源域已上电、时钟已打开、中断已关闭；复位线撤销之后寄存器可以读写。
- 主线 `rkvdec` 驱动不使用复位线，仅打开时钟与电源域 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1791-1810]`。它在出错后重新挂接 IOMMU 以恢复映射 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1422-1434]`。

## 复位对 IOMMU 的影响

- 硬复位的复位线覆盖 `PD_RKVDEC0` 的总线接口（`A_RKVDEC0`、`H_RKVDEC0`）。两组 IOMMU 在同一电源域、用同一对总线时钟，因此硬复位之后 IOMMU 的设置不再可信，厂商驱动每次复位之后都重新打开 IOMMU `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:719]`。
- 软复位只写 function 段的 `0x2C` 与 `0x380`，IOMMU 的寄存器在窗口的 `+0x700` 与 `+0x740`，不在软复位的范围内 `[推断]`。
- vdec0 的 IOMMU 节点带 `rockchip,disable-mmu-reset`，打开分页时不发强制复位命令 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5081-5095]`。

## 开发板读数

- Windows 冷启动与运行中，`SOFTRST_CON(40)` 都是 0：没有复位线保持（开发板实测，[电源域与时钟的硬件事实 › 读数](../power-clock/platform.md#读数)）。
- Linux 空闲时 `SOFTRST_CON(40)`、`(44)` 都是 0（开发板实测）。
- 软复位之后 `0x2C` 与 `0x380` 的取值没有资料：厂商驱动不读回 `0x2C`，读完 `0x380` 就写 0。复位后的产品号是否变化未确认。

## 术语

| 术语 | 定义 |
|---|---|
| 硬复位 | 拉住 CRU 的复位线若干微秒再撤销，复位该线上挂的全部电路 |
| 软复位 | 写单元内部的复位位，只复位解码核，不动总线接口与 IOMMU |
| 复位保持 | 复位线为 1 的状态；这段时间里该单元的寄存器不可访问 |

其余术语见[视频编解码](../../README.md#术语)。
