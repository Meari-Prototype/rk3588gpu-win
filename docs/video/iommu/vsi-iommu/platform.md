# Verisilicon IOMMU 1.2 的硬件事实

本文件写 Verisilicon IOMMU 1.2 的寄存器、页表格式，以及 Linux 在什么状态下读写哪些寄存器。哪些视频单元使用这种 IOMMU、它的窗口与中断见[视频单元的硬件事实](../../platform/platform.md)；第 2 版（瑞芯微自有格式）见[瑞芯微 IOMMU 第 2 版](../rk-iommu/platform.md)。

## 使用这种 IOMMU 的单元

AV1 解码器（VDPU981）一个单元。设备树兼容串为 `verisilicon,iommu-1.2` 与 `rockchip,rk3588-av1-iommu` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1478-1486]`。

- 寄存器窗口 `0xFDCA0000` 长 `0x600`，中断是 SPI 109（GSIV 141），与解码器的中断（SPI 108）不共用 `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1478-1486]`。
- 时钟与解码器相同（`ACLK_AV1` 与 `PCLK_AV1`），电源域同为 `PD_AV1` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1478-1486]`。读写寄存器之前两个时钟已打开、电源域已上电，判定见[电源域与时钟](../../platform/power-clock/README.md)的 AV1 部分。
- 没有 ID、屏蔽与命令寄存器，没有停顿：清 TLB 与切换页目录都不能像第 2 版那样用命令与停顿保护。

## 寄存器

窗口内的偏移 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:73-89]`，厂商驱动同名同值 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:65-85]`：

| 偏移 | 名称 | 内容 |
|---|---|---|
| `0x184` | 刷 TLB | 写 BIT4 启动整表清除，再写 0 结束；两次写之间不轮询 |
| `0x1AC` | 配置 1 | 打开分页时写 BIT28（主线命名 out of bound，确切语义没有资料） |
| `0x380` | AHB 异常控制 | 写：打开分页时写 BIT0；读：故障 IOVA。同一偏移读的含义与写不同 |
| `0x384` | 中断状态 | 低 3 位是三个状态位（含义未查到），掩码 `0x7`；写 0 清除 |
| `0x388` | AHB 控制 | bit0 = 分页打开；写 0 关闭。可读，厂商驱动读过它再决定写不写打开序列 |
| `0x38C` | PTA 基址（低半） | PTA 的物理地址（编码同 PTA[0]，见"页表格式"） |
| `0x390` | PTA 基址（高半） | 不写：表页都在 4 GiB 以下，高半恒为 0 |
| `0x3B4` | 上下文页目录 | 不写 |

- 中断状态没有屏蔽位，也没有"页错误已处理"一类的命令：清源只有写 `0x384` ← 0 一条路 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:204-210]`。
- 三个状态位的含义两份驱动都没有解读：主线把原值交给 `report_iommu_fault`，厂商同样原样上报 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:204-208][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:304-316]`。

## 页表格式

三级：PTA（页表基址表，只用第 0 项）→ 目录 → 页表，目录与页表各 1024 项 × 4 字节，三张表页各 4 KiB `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:67-68、:240-262]`。

| 项 | 编码 | 依据 |
|---|---|---|
| `PTA[0]` | 目录物理地址 `& 0xFFFFFC00`，低位 0 = 4 KiB 页模式 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:146-152]` |
| 目录项（32 位） | 页表页物理地址 `& 0xFFFFFFC0` 加 bit0 有效 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:91-105]` |
| 页表项（32 位） | `[31:12]` = 物理地址 `[31:12]`，`[11:4]` = 物理地址 `[39:32]`，bit2 可写、bit0 有效，没有可读位 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:94-126]` |
| IOVA（32 位） | `[31:22]` 选目录项、`[21:12]` 选页表项、`[11:0]` 页内偏移 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:170-184]` |

- 目录、页表页与 PTA 页必须在 4 GiB 以下：目录项与 `PTA[0]` 只存 32 位，主线用 `GFP_DMA32` 分配这三种表页 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:246、:258]`。页表项能表示 40 位物理地址，数据页没有这个限制。
- 目录项没有可读位：第 2 版的可读位 bit1 在 VSI 没有定义，硬件是否忽略未确认。可写位 bit2 在两份驱动里都按 `IOMMU_WRITE` 置起 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:117-126]`。
- 与[第 2 版](../rk-iommu/platform.md#页表格式)的页表项差异：第 2 版把高 8 位物理地址拆成两个半字节（`[11:8]` = 物理地址 `[35:32]`、`[7:4]` = 物理地址 `[39:36]`），VSI 合成一个半字节放在 `[11:4]`；两个半字节次序相反。物理地址在 4 GiB 以下时两种表项只差 bit1（第 2 版的可读位）。

## Linux 读这些寄存器的状态

主线驱动在电源域上电、时钟打开之后读写寄存器；厂商驱动在同一个前提下多一次读：

| 场合 | 读写 | 依据 |
|---|---|---|
| 打开（挂接） | 写四笔：`0x38C` ← PTA、`0x1AC` ← BIT28、`0x380` ← BIT0、`0x388` ← BIT0；挂接之后刷 TLB | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:537-568]` |
| 挂接已打开的 IOMMU | 照上面四笔重写（分页可能已打开，主线照样写），再刷 TLB | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:551-568]` |
| 打开（厂商，电源管理恢复） | 先读 `0x388`，bit0 为 0 时才写上面的四笔打开序列 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:186-203]` |
| 关闭 | 写 `0x388` ← 0，只此一笔 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:493-496][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:162-170]` |
| 刷 TLB | 写 `0x184` ← BIT4，再写 0（映射、去映射与挂接之后） | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:374-379、:567-568]` |
| 中断 | 读 `0x384`，`& 0x7` 非 0 时读 `0x380` 得故障 IOVA；写 `0x384` ← 0 清源 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:192-210]` |

- 不读 `0x38C`、`0x1AC` 与 `0x380` 的写后状态：两份驱动写完都不读回，读回的期望值没有资料。
- `0x388` 是唯一的读回依据：厂商驱动读它判断分页是否已打开 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:195-197]`。
- 故障之后主线不复位 IOMMU，也没有恢复命令；厂商的上层在软件超时之后复位解码器并重新打开分页 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:474-503]`。
