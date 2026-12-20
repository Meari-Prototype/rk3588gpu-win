# SRAM 行缓冲的平台事实

片上 SRAM 由两个解码核分用，厂商内核与用户态库各有分工。本文件记录两者的做法、两份设备树的取值与开发板实测的读数。

## 片上 SRAM 的分段

`syssram` 节点在 `0xFF001000` 起 `0xEF000`，两个子节点按解码核切开：

| 子节点 | 物理地址 | 长度 | 页数 |
|---|---|---|---|
| vdec0 | `0xFF001000` | `0x78000`（491520） | 120 |
| vdec1 | `0xFF079000` | `0x77000`（487424） | 119 |

- 两段相邻：vdec0 的末尾正好是 vdec1 的起点，合起来用满 `0xEF000`。
- 节点没有 `power-domains` 与 `clocks`：解码核的电源域下电不影响这一段 SRAM `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:8021-8034]`。
- 开发板运行时的设备树同值；开发板内核日志报出两个核的 `sram_start`、`sram_size` 与 `rcb_iova`（开发板实测）。
- 厂商设备树的 `ccu-mode` 为 1，即硬件 CCU（开发板 Armbian 内核日志实测 `ccu-mode: 1`）。

## 安全地带的固件

开发板的 SPI 固件用 Rockchip BL31 v1.56（`--open-tfa false`），由 EDK II 启动（开发板 Armbian 内核日志实测 `efi: EFI v2.70 by EDK II`）。UEFI 把 `0xF0000000` 以上整段当作设备区，SRAM 落在其中。

Windows 侧没有这一段的其他使用者：本驱动与 `acpi/`、`idd/`、`umdfwd/` 都不引用 SRAM。驱动因此不经 CPU 映射它，只把物理地址编进 IOMMU 页表项。

## 厂商内核的做法

- 探测时按设备树的 `rockchip,sram` 取出本核那一段，记下 `sram_start`、`sram_size`，并按 `rockchip,rcb-iova` 建一次 IOMMU 映射（`iommu_map(domain, iova, sram_start, sram_size, IOMMU_READ | IOMMU_WRITE)`），卸载时解除 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1860-1975、:2158]`。
- 每个作业启动之前把行缓冲地址换到窗口内（`mpp_set_rcbbuf`）：按会话的行缓冲表逐类累加块内偏移，某类放不下时跳过、偏移不前进、保留原来的系统内存地址；最后把窗口 IOVA 加偏移写进 `task->reg[reg_idx]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:382-418]`。
- 宽度小于 `rockchip,rcb-min-width`（512）时整表不换，全部用系统内存 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:396-397]`。
- 软 CCU 路径先选空闲核，再按该核的 `rcb_iova` 调 `mpp_set_rcbbuf` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:2201-2218]`。
- 硬件 CCU 路径按设备树的固定表一次写定各寄存器（`rkvdec2_ccu_link_fix_rcb_regs`），不看图像宽度 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:2563-2598]`。
- 设备树的 `rockchip,rcb-info` 给十类的寄存器号与大小（按宽度或高度 × 系数算得），`rockchip,rcb-iova` 给 1 MiB 的窗口 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5070-5076、:5124-5130]`。

## 厂商用户态库的做法

- 系数表 `rcb_coeff`：INTRA_ROW 6、TRANSD_ROW 1、TRANSD_COL 1、STRMD_ROW 3、INTER_ROW 6、INTER_COL 3、DBLK_ROW 22、SAO_ROW 6、FBC_ROW 11、FILT_COL 67 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-42]`。
- 大小 = `ALIGN(系数 × 维度, 64)`：行类按宽度、列类按高度，`vdpu34x_get_rcb_buf_size` 依次算十类 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:56-73]`。
- 库把十类的寄存器号、偏移与大小经 `MPP_DEV_RCB_INFO` 交给内核，次序取优先次序模式：DBLK_ROW、INTRA_ROW、SAO_ROW、INTER_ROW、FBC_ROW、TRANSD_ROW、STRMD_ROW、INTER_COL、FILT_COL、TRANSD_COL `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:113-171]`。
- 库的注释写明 INTER_ROW 放进 SRAM 会与系统内存中的其他行缓冲冲突、降低解码性能，RK3588 之后的芯片才解决 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:154-158]`。
- HEVC、VP9 的尺寸上界是 8192×4352，行缓冲按这个上界算得的大小就是本模块固定表的值；H.264 的上界是 65520。

## 与本驱动的关系

| 项 | 厂商 | 本驱动 |
|---|---|---|
| 窗口数 | 每核 1 MiB，所有会话共用一个 IOMMU 域 | 每核同一地址，映射进每进程的第 2 版影子 |
| 行缓冲表 | 用户态逐作业给寄存器号、偏移与大小 | 内核按固定表算定，不看图像尺寸 |
| 宽度下限 | 小于 512 时用系统内存 | 不看宽度 |
| 放不下的类 | 保留系统内存 | 同左 |
| 尾段 | 固定表放不进 SRAM 时用系统内存补满 1 MiB | 不映射，越界写按页错误复位本核 |
| 映射时机 | 探测时一次，卸载时解除 | 建每进程影子时，随影子释放 |
