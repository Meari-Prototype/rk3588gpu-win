# 瑞芯微 IOMMU 第 2 版的硬件事实

本文件写瑞芯微 IOMMU 第 2 版的寄存器、命令、页表格式、厂商设备树给出的特性标志，以及 Linux 在什么状态下读哪些寄存器。哪些视频单元使用这种 IOMMU、它们的窗口与中断见[视频单元的硬件事实](../../platform/platform.md)。

## 使用这种 IOMMU 的单元

vdec0、vdec1、VDPU121、JPEG 解码、四个 JPEG 编码核、两个 VEPU580、两个 RGA3 与 IEP2。设备树兼容串为 `rockchip,rk3588-iommu` 与 `rockchip,rk3568-iommu`，后者在主线驱动中对应第 2 版的页表格式 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1366-1381]`。AV1 解码器用 Verisilicon IOMMU 1.2，格式不同，见[Verisilicon IOMMU 1.2](../vsi-iommu/README.md)（`VID-MMU-VSI`）。

- 一个 IOMMU 可以有多组寄存器。vdec0 有两组，分别在 `0xFDC38700` 与 `0xFDC38740`，各 `0x40` 字节；两组共用一路中断。Linux 对每一组执行相同的操作 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1422-1430]`。
- IOMMU 的时钟就是所属单元的总线时钟：vdec0 的 IOMMU 用 `ACLK_RKVDEC0` 与 `HCLK_RKVDEC0`，电源域是 `PD_RKVDEC0`。

## 寄存器

每组寄存器的偏移 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:33-42]`：

| 偏移 | 名称 | 内容 |
|---|---|---|
| `0x00` | `DTE_ADDR` | 页目录的物理地址（第 2 版编码，见"页表格式"） |
| `0x04` | `STATUS` | 状态位，见下表 |
| `0x08` | `COMMAND` | 写命令码，见下表 |
| `0x0C` | `PAGE_FAULT_ADDR` | 最近一次页错误的 IOVA |
| `0x10` | `ZAP_ONE_LINE` | 清除一条 TLB 表项 |
| `0x14` | `INT_RAWSTAT` | 屏蔽前的中断状态 |
| `0x18` | `INT_CLEAR` | 写 1 清中断 |
| `0x1C` | `INT_MASK` | 中断使能 |
| `0x20` | `INT_STATUS` | 屏蔽后的中断状态 |
| `0x24` | `AUTO_GATING` | 自动门控；bit31 关闭取页目录的时限 |

`STATUS` 的位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:49-56]`：

| 位 | 名称 | 含义 |
|---|---|---|
| bit0 | `PAGING_ENABLED` | 分页已打开 |
| bit1 | `PAGE_FAULT_ACTIVE` | 有未处理的页错误 |
| bit2 | `STALL_ACTIVE` | 已停顿 |
| bit3 | `IDLE` | 空闲 |
| bit4 | `REPLAY_BUFFER_EMPTY` | 重放缓冲为空 |
| bit5 | `PAGE_FAULT_IS_WRITE` | 页错误由写访问引起 |
| bit31 | `STALL_NOT_ACTIVE` | 未停顿 |

`COMMAND` 的命令码 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:58-65]`：0 打开分页，1 关闭分页，2 进入停顿，3 退出停顿，4 清除整个 TLB，5 页错误已处理，6 强制复位全部寄存器。

中断位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:67-70]`：bit0 页错误，bit1 总线读错误。

## 页表格式

- 两级表，每级 1024 项，页为 4 KiB。IOVA 为 32 位：`[31:22]` 是目录项下标，`[21:12]` 是页表项下标，`[11:0]` 是页内偏移 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:313-327]`。
- 第 2 版的目录项与页表项能表示 40 位物理地址：`[31:12]` 放物理地址 `[31:12]`，`[11:8]` 放物理地址 `[35:32]`，`[7:4]` 放物理地址 `[39:36]`，bit0 为有效位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:190-234]`。`DTE_ADDR` 寄存器用同一编码。
- 页表项另有 bit1 可读、bit2 可写 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:258-260、:288-296]`。

## 厂商设备树的特性标志

vdec0 与 vdec1 的 IOMMU 节点带以下标志 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5081-5095]`：

| 标志 | 含义 |
|---|---|
| `rockchip,disable-mmu-reset` | 打开 IOMMU 时不发强制复位命令 |
| `rockchip,enable-cmd-retry` | 命令没有生效时重发 |
| `rockchip,shootdown-entire` | 清 TLB 一律清除整表 |
| `rockchip,master-handle-irq` | 中断由所属解码核的驱动处理 |

- 主线驱动不读这些标志；解码核复位会清除 IOMMU 的设置，主线 `rkvdec` 在出错后重新挂接 IOMMU 以恢复映射 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1422-1434]`。

## Linux 读这些寄存器的状态

主线驱动仅在打开 IOMMU 的时钟（所属单元的总线时钟）且电源域上电之后读写寄存器：

| 场合 | 读的寄存器 | 依据 |
|---|---|---|
| 打开 IOMMU | `STATUS`（等停顿、等分页状态）、`DTE_ADDR`（强制复位前后的核对）、`AUTO_GATING` | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-591、:939-975]` |
| 中断处理 | `INT_STATUS`、`PAGE_FAULT_ADDR`、`STATUS` | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:593-630]` |

- 主线驱动不读 `INT_RAWSTAT` 与 `INT_MASK`。
- `AUTO_GATING` 的 bit31 在打开 IOMMU 时被置 1；源码注释称该位缺省为 1 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:963-967]`。
- 复位后各寄存器的取值没有资料，需要开发板读数。
