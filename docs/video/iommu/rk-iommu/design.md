# 瑞芯微 IOMMU 第 2 版的设计

本文件写表项编码、设备级的空页目录、打开与关闭分页的步骤表、作业开始时切换页目录、清除 TLB、页错误与总线错误的读取与清除，以及这些选择的理由。寄存器偏移、命令码与表项格式见 [platform.md](platform.md)。

## 概述

vdec0 有两组 IOMMU，分别在窗口的 `+0x700` 与 `+0x740`，各 `0x40` 字节，共用一路中断。编码核 0、1 各有一个 IOMMU 组窗口，两组在同一个窗口的 `+0x00` 与 `+0x40`，各 `0x40` 字节，每组各有一路中断 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]`。两组的作用相同，本模块对每一组执行同一套步骤，先组 0 后组 1，任一组失败时整条失败。

组基址与寄存器组是步骤表的入参：`driver/rk_iommu_v2.h` 的 `RKG_VID_MMU_BANK` 给出一份组基址表（窗口内偏移）与执行器访问的寄存器组，`RkgVidMmuOnTable`、`RkgVidMmuOffTable`、`RkgVidMmuSwitchTable` 按它建表，三个 `*RunBank` 入口按它执行。vdec0 的一份是 `RkgVidMmuBankVdec0`（`0x700`、`0x740`，寄存器组 `RKG_VID_SP_VDEC0`）；编码核的一份是 `RkgVidVencMmuBank`（`0x00`、`0x40`，寄存器组 `RKG_VID_SP_VENC_MMU`，在 `driver/video_venc_calc.h`）；vdec1 的一份是 `driver/video_vdec1_hw.c` 的 `vidVdec1MmuBank`（`0x700`、`0x740`，寄存器组 `RKG_VID_SP_VDEC1`，与 vdec0 同基址不同窗口）；VDPU121 的一份是 `driver/video_v121_calc.h` 的 `RkgVidMmuBankV121`（`0x800`，寄存器组 `RKG_VID_SP_VDPU121`，一组）；显示侧（VOP2 的 `vop_mmu`）的一份是 `driver/vopmmu_calc.c` 的 `RkgVopMmuBank`（`0x000`、`0x100`，寄存器组 `RKG_VID_SP_VOP_MMU`）。表本身对各个单元是同一份：组内偏移与判定不变，只有组基址、寄存器组与下面三项不同。显示侧的休眠恢复要按逐组的分类只写一组，另有单组的入口（`RkgVopMmuPagingOnGroupCb`、`RkgVopMmuDirSwitchGroupCb`，`driver/vopmmu_calc.c`）执行同一张表的一组。

`RKG_VID_MMU_BANK` 另有三项按单元给出：

| 字段 | 含义 | vdec0、编码核、vdec1 | VDPU121、rkjpegd | 显示侧（VOP） |
|---|---|---|---|---|
| `Groups` | 组数，三个 `*RunBank` 入口按它循环 | 2 | 1：设备树里两个 IOMMU 节点（物理地址 `0xFDB50800`、`0xFDB90480`）的 `reg` 长 `0x40`，每组 `0x40` 字节 | 2（两条 AXI 总线各一组） |
| `ForceReset` | 1 = 每组打开分页之前先强制复位（见"强制复位"） | 0：节点带 `rockchip,disable-mmu-reset` | 1：节点没有 `rockchip,disable-mmu-reset` | 由调用者给（接管时两组都还是复位值才不发）；VOP 的 Bank 每次打开复制一份再填这一项 |
| `GateNoCheck` | 1 = 打开分页第 7 步只写 `AUTO_GATING` 的 bit31、不按读回判失败 | 0（不写这一项，读回核对 bit31） | 0 | 1：Windows 下固件交来时读回 `0x00000003`，bit31 为 0 |

`RKG_VID_MMU_GROUPS`（2）是组数的上限：按组定长的数组（中断待处理位、故障读数、诊断读数、计数）按它取长度。只有两组的单元自己的代码（vdec0、编码核、vdec1 的 ISR、DPC、诊断读数与失败计划）仍按它循环两组。三个不带 Bank 参数的入口 `RkgVidMmuOnRun`、`RkgVidMmuOffRun`、`RkgVidMmuSwitchRun` 固定用 vdec0 的一份，vdec0 的调用点不传基址、写序列与改动前逐笔相同。

打开分页时先写进一张设备级的空页目录：1024 项全部无效。从打开分页到第一个作业之间，视频单元发起的任何访问都会触发页错误，这是预期的保护；作业开始时切换到影子页表（见[影子页表](../shadow-tables/README.md)），页表内容由那条路径提供。

| 操作 | 什么时候执行 | 是否轮询 |
|---|---|---|
| 打开分页 | 硬复位之后；上电链的末尾（vdec1 的经它的复位入口，见[复位的设计](../../platform/reset/design.md)的 vdec1 一节；探测模式 2 在读数之前） | 是，两个命令各有一个轮询点 |
| 关闭分页 | 下电链的开头；探测的下电阶段；vdec1 的复位入口在重新打开分页之前关闭已打开分页的组 | 是，两个命令各有一个轮询点 |
| 切换页目录 | 每个解码作业写启动位之前 | 是，进入与退出停顿各有一个轮询点 |
| 清除 TLB | 打开分页与切换页目录的中间（写页目录地址之后）；页错误处理 | 否，命令写入即完成 |
| 故障的读取与清除 | 视频中断的 ISR 中 | 否，ISR 不等待 |

## 表项编码

目录项与页表项用第 2 版的编码，能表示 40 位物理地址 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:190-234]`：

| 位 | 内容 |
|---|---|
| `[31:12]` | 物理地址 `[31:12]` |
| `[11:8]` | 物理地址 `[35:32]` |
| `[7:4]` | 物理地址 `[39:36]` |
| bit3 | 保留（目录项）或安全位（页表项） |
| bit2 | 页表项：可写 |
| bit1 | 页表项：可读 |
| bit0 | 1 表示有效 |

- 目录项有效位置 1；无效项的整字为 0。
- `DTE_ADDR` 寄存器用同一编码写页目录的物理地址，最高 40 位。
- 可读与可写位属于[影子页表](../shadow-tables/README.md)（`VID-MMU-SHAD`）；打开分页时写入的空页目录没有有效项，不需要这两种位，作业开始后由影子页表的表项使用。
- 编码与解码写成纯函数，放 `driver/rk_iommu_v2.h`，主机单测直接包含。编码之后解码必须回到原值，输入含 4 GiB 以上的两个物理地址与一个 4 GiB 以下的物理地址。

## 空页目录

| 项 | 内容 |
|---|---|
| 大小 | 1024 项 × 4 字节 = 4 KiB，按 4 KiB 对齐 |
| 内容 | 全部为 0，即 1024 项都无效 |
| 分配 | 沿用 [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md) 的预留区叶表做法：表页缓存分配，写合并映射 |
| 清零之后 | 执行一次 `dsb sy`，再把物理地址写进 `DTE_ADDR`；不做 DC 清理 |
| 释放 | 拆除设备时释放，在 `video_hw.c` 的 `RkgVidUnmapAll` 里调 |
| 分配时机 | vdec0 窗口识别成功之后第一次需要时（打开分页之前） |

- 不做 DC 清理的原因：表页是写合并映射，写入不经过数据缓存；`dsb sy` 之后 IOMMU 从内存读到的是清零后的整页。GPU 页表的 KMD 叶表页同样在写合并映射上写表项，写完只做 `dsb sy`、不做 DC 清理，做法见 [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md) 的"DC 清理"一节。
- 此后不再写这张页目录：目前不建上下文，也不映射任何页。每次打开分页只把它的地址写进 `DTE_ADDR`。
- 分配失败时打开分页按失败处理：不写 `DTE_ADDR`，不打开分页，上电链按失败回退。

## 打开分页

两组各按同一张表执行，先组 0 后组 1。前提是"能否访问"判定已通过：两个域已上电、总线已撤出空闲、vdec0 的门控已打开、复位线已撤销。编码核的两组用同一张表，在它的 IOMMU 组窗口的 `+0x00` 与 `+0x40` 执行，前提是"能否访问编码核 0"（核 1 为"能否访问编码核 1"）判定已通过；探测的模式 2 持 `CtlLock` 打开两组分页，写进与 vdec0 同一张设备级空页目录。

| 步 | 动作 | 判定 |
|---|---|---|
| 1 | 读 `STATUS` | — |
| 2 | bit1（有未处理的页错误）为 1 时写命令 5（页错误已处理） | 读 `STATUS` 的 bit1 为 0，超时 10 ms |
| 3 | 分页已打开（`STATUS` 的 bit0 为 1）时写命令 2（进入停顿）；否则跳过本步 | 读 `STATUS` 的 bit2 为 1，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 4 | 写 `DTE_ADDR` ← 空页目录物理地址的编码 | 读回的 `[31:4]` 等于写值的 `[31:4]`（硬件不保存低 4 位，见本节第 5 条） |
| 5 | 写命令 4（清除整个 TLB） | — |
| 6 | 写 `INT_MASK` ← 0（固定值；探测与上电链都写 0） | 读回等于写值 |
| 7 | 读 `AUTO_GATING`，置 bit31 后写回 | 读回 bit31 为 1 |
| 8 | 写命令 0（打开分页） | 读 `STATUS` 的 bit0 为 1，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 9 | 第 3 步进入过停顿时写命令 3（退出停顿）；否则跳过本步 | 读 `STATUS` 的 bit2 为 0，超时 10 ms；超时之后重发本步，最多重发 3 次 |

- 第 2 步对应主线的做法：开机固件可能留下未处理的页错误，这样的组会忽略进入停顿的命令，一直停在超时上 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:421-432]`。开发板实测 `STATUS` = `0x00000018`，bit1 为 0，这一步在开发板上通常不写命令。
- 第 3、9 步只在分页已打开时执行：分页没有打开时硬件不接受进入停顿的命令，主线与厂商驱动都跳过这条命令，主线的注释写"Stall can only be enabled if paging is enabled" `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:417-419][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:460-462]`。退出停顿同样先看停顿位，不在停顿中时不写命令 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:452-453][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:493-494]`。硬复位之后两组寄存器已被清过一次，`STATUS` 的 bit0 为 0，打开分页时第 3 步跳过，第 9 步随之跳过。
- 第 3、8、9 步的轮询与重发见"超时与命令重发"。
- 第 4 步的写值与第 6 步的取值按组各写一次，两组的写值相同（同一张页目录）。
- 第 4 步的读回核对只比较 `[31:4]`。硬件不保存写入值的低 4 位。写入值在 bit0 置有效位，该位读回为 0。当按整字比较写值与读回值时，这一步必然判为失败。核对的掩码取 `0xFFFFFFF0`（`RKG_VID_MMU_DTE_RD_MASK`，`driver/rk_iommu_v2.h`），期望值取写值与该掩码相与的结果；写入值不变。开发板实测：写 `0x4BF1D401` 读回 `0x4BF1D400`、写 `0x08E67101` 读回 `0x08E67100`，读回的其余各位正确。主线的写入与读回核对用的形式不同：写入用 `mk_dtentries`（即 `rk_mk_dte_v2`，带有效位），读回核对用 `pt_address` 得到的地址形式（不带有效位），地址掩码 `RK_DTE_PT_ADDRESS_MASK_V2` 为 `GENMASK_ULL(31, 4)` `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:198、:233、:524-527、:959]`。主线在发强制复位命令之前把地址写进 `DTE_ADDR` 再轮询读回，确认这一寄存器能读出写入的地址编码 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:519-531]`。
- 第 6 步固定写 0：打开分页只清屏蔽，不打开页错误与总线错两位。这两位的打开放在上电链第 9 步，在置"视频在运行"标志之后，见[中断分派的设计](../../platform/interrupts/design.md)的"屏蔽与标志的先后"。
- 第 7 步沿用读改写：主线读到 `AUTO_GATING` 之后置 bit31 再写回，注释称该位缺省为 1、置 1 关闭取页目录的时限 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:964-967]`。写值不变，bit1:0（自动门控与 `mmu_cfg_mode`）保持寄存器里的现值。显示侧的 Bank 把 `GateNoCheck` 置 1：这一步只写不核，因为 VOP2 的这个 MMU 在 Windows 下固件交来时读回 `0x00000003`（bit31 为 0，开发板实测），按读回判失败会把正确的打开判成失败；视频各单元的 Bank 仍核对 bit31。
- 强制复位命令（命令 6）按 Bank 的 `ForceReset` 决定：vdec0、编码核与 vdec1 不发，VDPU121 与 rkjpegd 的 IOMMU 发。厂商驱动只对没有 `rockchip,disable-mmu-reset` 的节点发强制复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592、:1654-1655]`。vdec0 的 IOMMU 节点带这个属性，硬复位已经把两组寄存器清过一次。编码核 0、1 的 IOMMU 节点同样带这个属性 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]`；编码核的软复位只写编码核窗口的控制段，两组 `DTE_ADDR` 与分页位由打开分页的表自己写。VDPU121 与 rkjpegd 的 IOMMU 节点没有这个属性，步骤见"强制复位"。
- 第 9 步之后读一次 `STATUS`，把读数写进日志与探测出参。开发板实测打开分页之前是 `0x00000018`（空闲、重放缓冲为空）；打开分页之后是 `0x00000019`（bit0 分页已开，其余位不变，VEPU121 四核的探测实测）。
- 打开分页的每一笔写之前写一行 `D` 级日志并调用 `GpuLogPersist` 落盘，与上电链的规则相同：打开分页之后紧接着读产品号与两组的 `STATUS`、`DTE_ADDR`，卡在其中的写入时日志文件的最后一行指出停在哪一步。

## 强制复位

Bank 的 `ForceReset` 为 1 时，`RkgVidMmuOnTable` 在每组"打开分页"表的第 1 步之前插入以下四步；为 0 时表与不带强制复位时逐笔相同。步号接在"打开分页"表的第 1～9 步之后，失败行按步号就能分出是哪一步。

| 步 | 动作 | 判定 |
|---|---|---|
| 10 | 写 `DTE_ADDR` ← `0xCAFEB000` | — |
| 11 | 读 `DTE_ADDR` | 读数与 `0xFFFFFFF0` 相与等于 `0xCAFEB000`，每 1 µs 读一次，超时 10 ms |
| 12 | 写命令 6（强制复位） | — |
| 13 | 读 `DTE_ADDR`（长轮询） | 读数为 0，每 100 µs 读一次，最多读 1000 次（约 100 ms） |

- 照厂商与主线的 `rk_iommu_force_reset`：先写 `DTE_ADDR_DUMMY` 并轮询读回，确认 `DTE_ADDR` 可写，再发命令 6，等 `rk_iommu_is_reset_done`（各组 `DTE_ADDR` 为 0）`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:437-446、:585-633][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:510-544]`。
- 第 10 步的写值：`DTE_ADDR_DUMMY` = `0xCAFEBABE`，厂商写的是第 2 版的 `pt_address` 换算后的值。`rk_dte_pt_address_v2` 把 `[31:12]` 原样保留，把 `[11:8]`、`[7:4]` 移到物理地址的 `[35:32]`、`[39:36]`，得到 `0xBACAFEB000`；写寄存器按 32 位，寄存器收到 `0xCAFEB000`，读回也按 32 位比较这个值 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:48、:232-241、:599-617]`。低 12 位为 0，"硬件只保存 `[31:4]`"不影响它；第 11 步仍按 `RKG_VID_MMU_DTE_RD_MASK` 比较，与第 4 步同一规则。
- 第 11 步用 10 ms 的普通轮询，比厂商的 1 ms（`RK_MMU_POLL_TIMEOUT_US`）宽，与本模块其余轮询点同一上限。
- 第 13 步的上限照厂商的 `RK_MMU_FORCE_RESET_TIMEOUT_US` = 100000 µs。厂商的轮询间隔是 1000 µs，本模块取 100 µs、1000 次，总时长相同。上限按读的次数计，不读系统时间：执行器是纯代码，主机单测按次数核对。
- 强制复位按组插在该组自己的打开步骤之前：组 0 复位、打开，再组 1。厂商对多组的 IOMMU 先逐组写 `DTE_ADDR_DUMMY`、再统一发一次命令；本模块的 vdec0、编码核、vdec1 与 VDPU121、rkjpegd 的 `ForceReset` 都是固定的（用到它的两个单元只有 1 组，两种次序没有差别）；显示侧的 VOP 是 2 组、接管时按读回决定发不发，这是本项目第一次出现"2 组且强制复位"的组合，单测覆盖按组"复位 → 打开"的次序。
- 长轮询的延时经硬件延时回调：`PASSIVE` 级用 `KeDelayExecutionThread`，每次至少等到下一个时钟节拍，等不到时整条长轮询会拉长到秒级（只在失败时发生）；更高的级拆成每次不超过 50 µs 的忙等（见[电源与时钟的设计](../../platform/power-clock/design.md)的"步骤表与执行器"）。因此 `ForceReset` 为 1 的 Bank 只能在 `PASSIVE` 级打开分页，见"并发与加锁"。
- 切换页目录不含强制复位：作业开始可能在 DPC 里（`DISPATCH`）。

## 关闭分页

两组各按同一张表执行，先组 1 后组 0：打开时先组 0 后组 1，关闭时相反。编码核的探测模式 2 在读数之后按同一顺序关闭它的两组分页；关闭失败时把该核标为失效（以后不再上电），出参记为分页阶段，随后仍然执行该核的下电表：这次上电由探测自己做、探测结束之后没有别的使用者，分页状态不明时更要断电。编码核不取 `PD_VDPU` 的公共段与低速段，下电表切断的是它自己的 `PD_VENC0` 与 `PD_VENC1`，别处的单元不受影响。

表照主线的 `rk_iommu_disable`：先 `rk_iommu_enable_stall`，再 `rk_iommu_disable_paging`，然后写 `INT_MASK` 与 `DTE_ADDR`，最后 `rk_iommu_disable_stall`。三个函数开头各读一次 `STATUS`，条件不成立时不写命令、直接返回；本表在第 1、2、5 步之前同样各读一次 `STATUS`，按读数决定写不写这一步的命令 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-466、:489-508、:922-936]`。

| 步 | 动作 | 判定 |
|---|---|---|
| 1 | 读 `STATUS`。bit0（分页已打开）为 0：写一行 `D`，说明这一组按已关闭处理，本步与第 2 步都不写命令。bit0 为 1、bit2（已停顿）为 0：写命令 2（进入停顿），bit1（有未处理的页错误）为 1 时先写命令 5。bit2 已为 1：不写命令 | 写了命令 2 时：读 `STATUS` 的 bit2 为 1，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 2 | 读 `STATUS`，bit0 为 1 时写命令 1（关闭分页），为 0 时不写 | 写了命令 1 时：读 `STATUS` 的 bit0 为 0，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 3 | 写 `INT_MASK` ← 0 | 读回为 0 |
| 4 | 写 `DTE_ADDR` ← 0 | 读回为 0 |
| 5 | 读 `STATUS`，bit2 为 1 时写命令 3（退出停顿），为 0 时不写 | 写了命令 3 时：读 `STATUS` 的 bit2 为 0，超时 10 ms；超时之后重发本步，最多重发 3 次 |

- 进入时分页没有打开（`STATUS` 的 bit0 为 0）的组按已关闭处理：第 1、2 步都不写命令，只写第 3、4 步两笔，返回成功。分页没开时进入停顿的命令不生效，主线的注释写"Stall can only be enabled if paging is enabled" `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:414-419]`。开发板实测：VEPU121 核 0 经 CRU 复位之后这一组读到 `STATUS` `0x18`（bit3 空闲、bit4 重放缓冲为空、bit0 为 0）；仍写命令 2 并轮询 bit2 时四轮共 40000 次读都等不到，关闭判为失败。
- 第 1 步的 `D` 行：`video: <序列名> step 1 <寄存器组> 0x<STATUS 的偏移> = 0x<读数>: paging is not enabled; the stall and paging-off commands are skipped and the group counts as closed`。这一行由执行器的说明步（`RKG_VID_SEQ_NOTE`）经回调的 `Note` 写出：说明步只读不写，不落盘，之后第 3 步的写之前仍然写一行 `D` 并落盘；运行时电源的静默链（`Quiet`）不写。
- 停顿已生效（bit2 为 1）时不再写命令 2：主线 `rk_iommu_enable_stall` 先看停顿位，已停顿即返回，残留页错误的应答也一并跳过。分页已开、没有停顿而有残留页错误时先写命令 5：这样的组忽略进入停顿的命令（与"打开分页"第 2 步同一依据）；主线写完命令 5 不等待，本步同样不轮询 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:421-432]`。
- 第 5 步按它之前读到的停顿位决定：第 1 步进了停顿，或进入时已在停顿中（包括分页没开而停顿位为 1），都写命令 3。
- 状态位取 `driver/rk_iommu_v2.h` 的 `RKG_VID_MMU_ST_*`，与主线的 `RK_MMU_STATUS_*` 一致：bit0 `PAGING_ENABLED`、bit1 `PAGE_FAULT_ACTIVE`、bit2 `STALL_ACTIVE`、bit3 `IDLE`、bit4 `REPLAY_BUFFER_EMPTY`、bit5 `PAGE_FAULT_IS_WRITE` `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:51-57]`。
- 表是 `driver/rk_iommu_v2.h` 的 `RkgVidMmuOffTable`，一组 11 个子步：说明步、两个记录步（`RKG_VID_SEQ_RECNE`：一个记"不是分页已开且没有停顿"，一个记"不是分页已开、没有停顿且有残留页错误"）、命令 5、命令 2、记录分页位、命令 1、`INT_MASK`、`DTE_ADDR`、记录停顿位、命令 3。各单元（vdec0、编码核、vdec1、VDPU121、rkjpegd、VEPU121 四核）共用这一张表：入口是 `RkgVidMmuOffGroupBank` 与 `RkgVidMmuOffRunBank`（按 Bank 的组数先组 1 后组 0），`RkgVidMmuOnRunBank` 打开失败时关掉已打开的组、vdec0 硬复位之后的确认失败（`RkgVidSeqResetHard`）也走它。分页没开的组按已关闭返回，因此复位之后分页状态不明时也可以直接调用。
- 顺序与厂商驱动、主线的关闭路径相同：先停顿，再关分页，再清中断屏蔽与页目录地址，最后退出停顿 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1137-1150][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:922-937]`。厂商的 `rk_iommu_enable_stall` 同样在停顿已生效或分页没开时不写命令，但不先应答残留的页错误 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:448-482]`；本表照主线应答。
- 关闭分页之前视频中断已经屏蔽，`STATUS` 与命令的读写不会与 ISR 交错。
- 关闭分页的每一笔写之前写一行 `D` 级日志并调用 `GpuLogPersist` 落盘，与上电链的规则相同：下电链关闭分页之后紧接着下电，卡在其中的写入时日志文件的最后一行指出停在哪一步。
- 关闭分页不释放空页目录：设备拆除时才释放。

## 切换页目录

每个解码作业写启动位之前，把两组的 `DTE_ADDR` 换成该作业所属进程的[影子页目录](../shadow-tables/README.md)。两组各按同一张表执行，先组 0 后组 1；步骤表与执行在 `driver/rk_iommu_v2.h` 的 `RkgVidMmuSwitchTable` 与 `RkgVidMmuSwitchRun`，调用者是 `driver/vdec.c` 的启动作业。

| 步 | 动作 | 判定 |
|---|---|---|
| 1 | 读 `STATUS`，记下分页是否已打开 | — |
| 2 | bit1（有未处理的页错误）为 1 时写命令 5 | 读 `STATUS` 的 bit1 为 0，超时 10 ms |
| 3 | 分页已打开时写命令 2（进入停顿）；否则跳过本步 | 读 `STATUS` 的 bit2 为 1，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 4 | 写 `DTE_ADDR` ← 影子页目录物理地址的编码 | 读回的 `[31:4]` 等于写值的 `[31:4]` |
| 5 | 写命令 4（清除整个 TLB） | — |
| 6 | 第 1 步读到分页没有打开时写命令 0（打开分页）；否则跳过本步 | 读 `STATUS` 的 bit0 为 1，超时 10 ms；超时之后重发本步，最多重发 3 次 |
| 7 | 第 3 步进入过停顿时写命令 3（退出停顿）；否则跳过本步 | 读 `STATUS` 的 bit2 为 0，超时 10 ms；超时之后重发本步，最多重发 3 次 |

- 页目录地址只在停顿中或分页关闭时写。主线的 `rk_iommu_enable` 先进入停顿，再写 `DTE_ADDR`、命令 4、打开分页，最后退出停顿；挂接新的域之前，`rk_iommu_attach_device` 先经 `rk_iommu_identity_attach` 调 `rk_iommu_disable` 关闭分页 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:922-937、:939-977、:1025-1062]`。厂商驱动换域时同样先关闭再打开 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:611-624]`。两份参考代码都没有在分页打开、不在停顿中时改写 `DTE_ADDR` 的路径，[platform.md](platform.md) 的 TRM 摘要也没有写这种状态下写入是否生效。
- 开发板现象支持这一条：分页打开、不停顿就改写 `DTE_ADDR` 时，每个作业都在已映射的第一页上报读页错误（`STATUS` `0x4B`），开机时写进去的是全部无效的空页目录。
- 第 4 步读回不一致时停在这一步：不清 TLB、不退出停顿，后一组不再执行。调用者不写启动位，作业按失败完成并写一行原因（[作业执行与完成的设计](../../engine/jobs/design.md)的"启动作业"）。停在停顿中的组在下一个作业开始时从第 1 步重来：第 3 步读到停顿位已经是 1，立即通过。
- 第 6 步只在分页没有打开时执行。上电链与每次复位都会打开两组的分页，开始作业时分页没有打开属于异常；分页关闭时单元按物理地址直接访存，不能这样启动作业，因此先写地址、清 TLB，再打开分页。
- 不写 `INT_MASK` 与 `AUTO_GATING`：两者由打开分页与上电链设好，作业之间不变。
- 不发强制复位命令，`ForceReset` 为 1 的 Bank 也不发：强制复位只在打开分页之前做（见"强制复位"），切换页目录可能在 `DISPATCH` 级执行，不能做长轮询。
- 执行在提交入口（`PASSIVE`）或 DPC（`DISPATCH`）里，回调只用 `READ_REGISTER_ULONG`、`WRITE_REGISTER_ULONG` 与 `KeStallExecutionProcessor`。切换完成后写一行 `D` 级的页目录切换行，不逐笔写日志、不同步落盘；作业失败时由作业路径从写表补写一次（见[作业执行与完成](../../engine/jobs/design.md)）。最坏耗时：每组第 2 步 10 ms，第 3、6、7 步各 40 ms（第 3 步与第 6 步不会同时执行），两组最坏 180 ms；正常时停顿在数微秒内应答。

## 清除 TLB

- 写命令 4，清除整表。vdec0 的 IOMMU 节点带 `rockchip,shootdown-entire`，厂商驱动在这种情况下不做逐项清除 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:837-845]`。
- 不写 `ZAP_ONE_LINE`：逐项清除只在没有整表清除标志时使用，目前也没有需要单独清除的地址。
- 命令写入即完成，不轮询：Linux 在两处写这条命令之后都不等待 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:961、:641]`。

## 页错误与总线错误的读取与清除

在视频中断的 ISR 中按固定顺序执行，两组的顺序相同 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:593-653]`：

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读 `INT_STATUS` | 为 0 时本组没有中断，跳到下一组 |
| 2 | 读 `PAGE_FAULT_ADDR` | 最近一次页错误的 IOVA，对总线错误也读 |
| 3 | 读 `STATUS` | bit5 为 1 表示页错误由写访问引起 |
| 4 | 有页错误时把这个 IOMMU 两组的 `INT_MASK` 写 0 | 厂商的页错误回调在这一刻经 `rockchip_iommu_mask_irq` 屏蔽各组 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:715-738][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1542-1552]` |
| 5 | 有页错误时写命令 4（清除整个 TLB）；不写命令 5（页错误已处理） | `rk_iommu_irq` 只在屏蔽非 0 时发命令 5，第 4 步之后屏蔽为 0：IOMMU 停在页错误状态，作业由超时结束，复位重新打开分页之后写回屏蔽 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:729-738]` |
| 6 | 写 `INT_CLEAR` ← 第 1 步读到的 `INT_STATUS` | 只清本次认领的位 |

- 第 6 步的写值不是常量：电平线在清掉之前一直是高，清掉之后才不再重复进入中断 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:652]`。
- 三条指令与一次读在 ISR 中执行，不轮询、不重发：Linux 同样不等待，DPC 里也没有第二次机会。
- 故障的解码写成纯函数放 `driver/video_calc.h`：页错误或总线错误、读或写、IOVA。解码的输入含开发板实测的 `STATUS` = `0x00000018`，另加设想的页错误与总线错误各一组。
- 第 1 步读 `INT_STATUS` 之前，本模块已经确认"视频在运行"为真、中断屏蔽只打开页错误与总线错误两位，见[中断分派的设计](../../platform/interrupts/design.md)。

显示侧（VOP 的 Bank）用同一个解码与同一条中断线，但处置不同：页错误时先写命令 4（清整表）再写命令 5（页错误已处理），最后写 `INT_CLEAR`；阈值以内每次都这么做，画面继续。不照视频的"屏蔽后等复位"：显示没有作业超时复位，不发命令 5 就会停在故障态、画面停住。只有一帧内同一组超过 256 次页错误时，才把两组 `INT_MASK` 写 0（风暴保护），之后的每个垂直同步里对 `STATUS` 页错误位仍为 1 的组补一次命令 5，再把两组屏蔽写回 3。说明见[光圈段与 vop_mmu 映射的设计](../../../kmd/memory/scanout-segment/design.md)的"故障中断与风暴保护"。

## 超时与命令重发

- 轮询每 1 µs 读一次，超时 10 ms，与上电、下电、复位序列共用执行器的同一个常量。Linux 用 100 µs 读一次、超时 1 ms `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:46-48]`。
- 命令没有生效时重发同一条命令，最多 3 次，每次重发之后重新按 10 ms 超时轮询。Linux 只在 `rockchip,enable-cmd-retry` 置位时重发，上限 10 次 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:90、:477、:509]`；vdec0 的 IOMMU 节点带这个标志。
- 重发 3 次的上限使一条命令的最坏耗时是 40 ms（重发 1 次与最初的 1 次共轮询 4 轮，每轮 10 ms）；第 2 步的轮询不重发，最坏 10 ms。打开分页两组共 8 个轮询点：每组第 2 步 10 ms，第 3、8、9 步各 40 ms，两组最坏 260 ms；分页未打开时第 3、9 步跳过，两组共 4 个轮询点，最坏 100 ms；进入时 `STATUS` 的 bit1 为 0 则第 2 步也不执行，只剩第 8 步，两组最坏 80 ms。关闭分页每组最多 3 个轮询点（第 1、2、5 步写了命令时），最坏 120 ms，两组共 6 个轮询点，最坏 240 ms；分页没开的组没有轮询点；上电链的打开分页与下电链的关闭分页合计最坏 500 ms（打开分页取 8 个轮询点都执行的最大值）。代价：比 Linux 的最坏耗时大约长 3 倍，好处是与执行器的 10 ms 超时一致，不需要为 IOMMU 单独加一个超时常量。
- 重发 3 次仍失败时停在失败步，返回步号、组的序号、寄存器偏移、期望值与最后读数；已打开的一组按"关闭分页"倒序关闭。
- 强制复位每组多两个轮询点：第 11 步最坏 10 ms，第 13 步的长轮询最坏 1000 次读与 1000 次 100 µs 的延时，在 `PASSIVE` 级按时钟节拍取整后可达秒级。只在单元不响应时出现。

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| 打开分页、关闭分页 | `PASSIVE` | 调用者持 `CtlLock`；此时没有作业，也没有视频中断 |
| 切换页目录 | `PASSIVE` 或 `DISPATCH` | 不持锁；"正在启动"的计数与"在执行"标志保证同一时间只有一个作业在切换，单元此时没有在执行的作业 |
| 故障的读取与清除 | `DIRQL` | 只读写上面六步的寄存器；不等待、不分配、不写日志 |
| 显示侧：打开、关闭分页、换目录 | `PASSIVE` | 生命周期的接管、停机交回与恢复路径持 `Disp->Lock`，并与 MAP/UNMAP、建表共用 `vop_mmu` 的互斥体。认领标志为 0 时 ISR 不读两组寄存器 |
| 显示侧：故障的读取与清除 | `DIRQL` | 只在窗口已映射且认领标志为真时读两组寄存器；页错误时写命令 4、命令 5 与 `INT_CLEAR`；超过风暴阈值时写两组 `INT_MASK` |
| 显示侧：清 TLB | `PASSIVE` | MAP/UNMAP 与打开、关闭分页共用同一把 `vop_mmu` 互斥体。每次一笔 32 位命令写，与 ISR 的命令写交错无害 |
| 表项编码与故障解码 | 任意 | 纯函数，不访问硬件 |

- 打开与关闭分页都在 `PASSIVE_LEVEL`：`CtlLock` 与探测入口的加锁规则见[电源域与时钟的设计](../../platform/power-clock/design.md)。
- 现有的打开分页调用路径都在 `PASSIVE`：上电链（启动设备与回到 D0）、探测（Escape `VIDEO_PROBE`）、复位入口经复位体（复位工作项、`DxgkDdiResetEngine`、`DxgkDdiResetFromTimeout`、慢复位，四条都在 `PASSIVE`）。DPC 里只有作业后的软复位与切换页目录，两者都不打开分页。`ForceReset` 为 1 的 Bank 的长轮询因此只会落在 `PASSIVE` 级；新的调用路径也必须在 `PASSIVE` 级打开这样的 Bank。
- 显示侧的休眠恢复按逐组执行：保持的组一笔不写，分页没开的组只执行那一组的打开表，目录不同的组只执行那一组换目录表（`RkgVopMmuPagingOnGroupCb`、`RkgVopMmuDirSwitchGroupCb`，`driver/vopmmu_calc.c`）。两组都写完之后才按现有分类重写桌面；补恒等窗口或关第一个口桌面窗口排在每一组写之前。
- 编码核的两组在探测的模式 2 里打开与关闭，持同一把 `CtlLock`：此时没有编码作业，软件中断也只由编码中断入口打开（目前还没有编码作业，见[编码单元（内核）](../../encode/kernel/README.md)）。
- ISR 与关闭分页不并发：下电链先写两组 `INT_MASK` 为 0，再经同步例程清"视频在运行"，之后才关闭分页。屏蔽写 0 失败的那条路径例外：标志保留到关闭分页之后，ISR 仍可能在此期间认领；两处都写同组的 `COMMAND`，关闭分页的命令有重发，ISR 写的命令丢失不影响结果。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 强制复位按 Bank 的 `ForceReset` 决定 | 照厂商的条件：节点带 `rockchip,disable-mmu-reset` 的（vdec0、编码核、vdec1）不发，没有的（VDPU121、rkjpegd）每组打开分页之前发；vdec0 的硬复位已经把两组寄存器清过一次 | 一律不发命令 6；一律每次打开分页之前发命令 6 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5081-5095]` |
| 组数按 Bank 给出，`RKG_VID_MMU_GROUPS` 只作上限 | VDPU121 与 rkjpegd 的 IOMMU 各 1 组；按组定长的数组与两组单元专用的循环不需要改 | 把常量改名为上限并改动全部用处 | 设备树里两个 IOMMU 节点（物理地址 `0xFDB50800`、`0xFDB90480`）的 `reg` 长 `0x40` |
| 强制复位的长轮询以读的次数计上限 | 执行器是纯代码，主机单测按次数核对；时钟节拍对时长的放大写在"强制复位"一节 | 读系统时间判 100 ms | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:51、:624-626]` |
| 用一张设备级的空页目录作为打开分页时的初值 | 本模块不建映射；作业开始时切换到影子页表，空页目录使打开到第一个作业之间的访问都触发页错误，出错时不会访问到别的内存 | 建一张映射全部 IOVA 的页目录 | — |
| 清零之后不做 DC 清理 | 表页是写合并映射，写入不经过数据缓存，`dsb sy` 之后 IOMMU 读到清零后的整页；与 GPU 页表 GPU 内核驱动的叶表做法一致 | 清零之后对整页做一次 `RkgDcCleanRange` | [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md) |
| 打开分页时固定写 `INT_MASK` 为 0 | 打开分页不打开页错误与总线错两位：第 6 步时"视频在运行"标志还没有置，这两位打开后到来的中断会被 ISR 直接返回，电平线无人撤。这两位由上电链第 9 步在置标志之后打开 | 打开分页时按阶段写 0 或 3 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:962]` |
| 分页没有打开时不写停顿命令 | 分页未打开时硬件不接受进入停顿的命令，主线与厂商驱动都跳过它；照表写命令 2 再轮询 bit2，会让上电链与探测模式 2 每次都白等 4 × 10 ms 之后判失败 | 无条件写命令 2 并轮询 bit2 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:417-419][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:460-462]` |
| 关闭分页照主线按 `STATUS` 决定每一步写不写命令，分页没开的组按已关闭返回 | 分页没开时停顿命令不生效，仍写命令 2 会在第 1 步超时判失败（开发板实测：VEPU121 经 CRU 复位之后关闭分页失败，探测因此没有下电）；分页没开就是关闭分页要达到的状态；表放在各单元共用的一处，所有调用点同时得到同一规则 | 由各调用点先读分页位、只在分页已开时调用关闭表；无条件写命令 2 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-466、:489-508、:922-936]` |
| 清 TLB 一律清整表 | 节点带 `rockchip,shootdown-entire`；目前没有需要单独清除的地址 | 按地址范围逐项清除 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:837-845]` |
| 命令重发最多 3 次、每次 10 ms 超时 | 与执行器已有的超时常量一致，不必为 IOMMU 单独加常量；最坏耗时仍在开发板上可接受的范围内 | 按厂商驱动的做法重发 10 次、每次 1 ms 超时 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:90]` |
| 故障的清除在 ISR 内完成 | 电平线在清掉之前一直是高；延后到 DPC 会重复进入中断，而 DPC 可能被推迟 | 在 DPC 里清 `INT_CLEAR` | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:593-653]` |
| 步骤表与编码写成纯函数 | 主机单测用模拟寄存器覆盖每个轮询点、重发分支与编码边界 | 在驱动函数里直接写寄存器 | — |
| 作业开始时在停顿中切换页目录并读回核对 | 参考代码只在停顿中或分页关闭时写 `DTE_ADDR`；读回不一致时写启动位就是让单元按别的目录访存 | 分页打开时直接写 `DTE_ADDR` 与命令 4；每个作业先关闭再打开分页 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:939-977、:1025-1062]` |
| 切换失败时不排复位 | 启动位没有写，单元没有执行这个作业，没有要靠复位才能清掉的状态；停顿命令可以重发，下一个作业从头再切换一次；排复位会让复位体清队列，连带清掉排在后面、本可正常执行的作业 | 失败时置"等复位"并排一次复位 | — |
| 组基址与寄存器组做成步骤表的入参 | 编码核的两组在它自己的 IOMMU 组窗口的 `+0x00` 与 `+0x40`，vdec1 的两组与 vdec0 同基址（`+0x700`、`+0x740`）不同窗口，组内偏移与判定都相同；参数化之后同一份表、同一套单测覆盖各单元，vdec0 的调用点不传基址、写序列逐笔不变 | 为编码核与 vdec1 各另写一套打开、关闭与切换的表 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]` |
| 编码核的两组打开分页也不发强制复位 | 编码核 0、1 的 IOMMU 节点同样带 `rockchip,disable-mmu-reset`；编码核的软复位只写编码核窗口的控制段，不改两组寄存器，`DTE_ADDR` 与分页位由打开分页的表自己写 | 打开之前发命令 6 清掉两组的状态 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]` |
| 显示侧的 Bank 对 `AUTO_GATING` 只写不核 | VOP2 的这个 MMU 在 Windows 下固件交来时读回 `0x00000003`（bit31 为 0）、Armbian 下 `0x80000003`；按读回判失败会把固件交来的正常状态判成打开失败。写值仍是读到的值置 bit31，bit1:0 保持不变 | 照视频读回核对 bit31；不写 bit31 | 开发板实测 `0xAUTO_GATING` 两组 `0x00000003`（Windows）与 `0x80000003`（Armbian） |
| 显示侧打开分页第 8 步超时后置 `mmu_cfg_mode` 并重试 | `mmu_cfg_mode`（`AUTO_GATING` bit1）为 0 时配置要等某个 VP 的帧起点才生效，打开分页的轮询可能一直等不到；显示侧的接管在 VOP2 正在扫描时进行，VOP 不一定有帧起点 | 判失败、放弃打开分页；照旧等轮询超时 | TRM 第二册第 1048、854 页；设计报告第 4.9 节 |
| 显示侧 2 组且强制复位时按组"复位 → 打开" | 两组各自有自己的窗口与中断，复位按组插在打开之前最接近厂商的单组次序；没有把两组的复位集中到最前面的写法可以依据 | 两组先一起复位，再一起打开 | 厂商 `rk_iommu_force_reset` 的单组流程 |

## 本模块读写的 vdec0 窗口寄存器

组 0 的基址是 `0xFDC38700`（窗口 `+0x700`），组 1 是 `0xFDC38740`（窗口 `+0x740`），两组偏移相同。表外不读写：不写 `ZAP_ONE_LINE`（`0x10`），不读 `INT_RAWSTAT`（`0x14`）。

| 寄存器 | 组 0、组 1 的窗口偏移 | 读写 | 写值 | Linux 在同一状态下读写它的依据 |
|---|---|---|---|---|
| `DTE_ADDR` | `0x700`、`0x740` | 读、写 | 打开分页：空页目录地址的编码；切换页目录：作业的影子页目录地址的编码；关闭分页：0 | 打开分页写它 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:959-960][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1202-1203]`；读回核对同主线的强制复位流程 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:519-531]`；关闭分页写 0 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:932]` |
| `STATUS` | `0x704`、`0x744` | 读 | — | 等停顿、等分页状态 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-484]`；故障时解读写位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:620-623]` |
| `COMMAND` | `0x708`、`0x748` | 写 | 0、1、2、3、4、5 | 打开与关闭分页、停顿、清 TLB、页错误已处理 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-491、:641-642]` |
| `PAGE_FAULT_ADDR` | `0x70C`、`0x74C` | 读 | — | 故障时读 IOVA `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:615]` |
| `INT_CLEAR` | `0x718`、`0x758` | 写 | 第 1 步读到的 `INT_STATUS` | 故障处理末尾清中断 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:652]` |
| `INT_MASK` | `0x71C`、`0x75C` | 读、写 | 打开分页：0；关闭分页：0；上电链末步：3 | 关闭分页写 0 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:931]`；Linux 在打开分页之后写 3 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:962]`，本项目把这一笔挪到上电链的末步；故障处理读它决定是否延后 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:736-738]` |
| `INT_STATUS` | `0x720`、`0x760` | 读 | — | 故障处理的第一笔读 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:609-612]` |
| `AUTO_GATING` | `0x724`、`0x764` | 读、写 | 读到的值置 bit31 | 打开分页时读改写 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:964-967]` |

### 编码核的 IOMMU 组窗口

编码核 0 的 IOMMU 组窗口是 `0xFDBDF000`，两组在窗口内 `+0x00` 与 `+0x40`；编码核 1 的是 `0xFDBEF000`，同样两组 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]`。每组 `0x40` 字节，组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24`。步骤表因而是同一份，按组基址 `0x00` 与 `0x40` 生成（`RkgVidVencMmuBank`）。

目前读写编码核两组的地方只有探测的模式 2：打开分页写 `DTE_ADDR`、`COMMAND`（清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`。每组各有一路中断，`INT_CLEAR` 与 `INT_STATUS` 留给编码中断（目前还没有编码作业，见[编码单元（内核）](../../encode/kernel/README.md)）。编码核还没有在开发板上过电，两组的读数没有资料。

### VDPU121 的 IOMMU 组窗口

开发板实测（探测模式 2）：强制复位之后第 1 次读 `DTE_ADDR` 就是 0；打开分页之后 `STATUS` 为 `0x19`（分页已开、空闲），`AUTO_GATING` 为 `0x80000003`；关闭分页没有失败。上电前、没有打开分页时读到 `STATUS` `0x18`、`AUTO_GATING` `0x3`。

VDPU121 的 IOMMU 在它的窗口 `0xFDB50000` 内 `+0x800`（物理 `0xFDB50800`），一组 `0x40` 字节 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4578-4632]`。组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24`。步骤表的组基址是 `0x800`（`RkgVidMmuBankV121`），寄存器组 `RKG_VID_SP_VDPU121`；节点没有 `rockchip,disable-mmu-reset`，`ForceReset` 为 1，打开分页之前先发强制复位四步。

读写这一组的地方是探测的模式 2、VDPU121 的上电链与下电链、复位入口与它的中断分支：打开分页写 `DTE_ADDR`、`COMMAND`（强制复位、清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`。一组只有一路中断，`INT_CLEAR` 与 `INT_STATUS` 由 VDPU121 的中断分支读写（`RkgVidMmuIsrGroup`，组基址 `0x800`）。VDPU121 还没有在开发板上过电，这一组的读数没有资料。

### rkjpegd 的 IOMMU 组窗口

rkjpegd 的 IOMMU 在它的窗口 `0xFDB90000` 内 `+0x480`（物理 `0xFDB90480`），一组 `0x40` 字节，落在设备树给 `jpegd` 节点的 `reg`（长 `0x400`）之外 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4745]`。组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24`。步骤表的组基址是 `0x480`（`RkgVidMmuBankJpgd`），寄存器组 `RKG_VID_SP_JPEGD`；节点没有 `rockchip,disable-mmu-reset`，`ForceReset` 为 1，打开分页之前先发强制复位四步。

读写这一组的地方是按需探测的模式 2 与 rkjpegd 的上电链、下电链、复位入口和它的中断分支：打开分页写 `DTE_ADDR`、`COMMAND`（强制复位、清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`。一组只有一路中断，`INT_CLEAR` 与 `INT_STATUS` 由 rkjpegd 的中断分支读写（`RkgVidMmuIsrGroup`，组基址 `0x480`；该函数按 `RKG_VID_MMU_GROUPS` 写每一组的 `INT_MASK`，调用者给的两项基址都是 `0x480`，第二遍是对同一个寄存器的写 0）。rkjpegd 的软复位表只写 `0x004` 与 `0x008`，不经过这一组：软复位之后分页保持原状态，作业后的软复位因而不重开分页。rkjpegd 还没有在开发板上过电，这一组的读数没有资料。

### VEPU121 四核的 IOMMU 组窗口

四个 JPEG 编码核的 IOMMU 各在自己的窗口 `0xFDBA0000 + n×0x4000` 内 `+0x800`（物理 `0xFDBA0800`、`0xFDBA4800`、`0xFDBA8800`、`0xFDBAC800` 依次），一组 `0x40` 字节 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881]`。组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24`。四份 Bank（`RkgVidMmuBankJpe0`～`3`）的组基址都是 `0x800`，寄存器组分别是 `RKG_VID_SP_JPEGE0`～`3`；四个 IOMMU 节点都没有 `rockchip,disable-mmu-reset`，`ForceReset` 都为 1，打开分页之前先发强制复位四步。

读写这四组的地方是按需探测的模式 2、每核的上电链与下电链、复位入口与它的中断分支：打开分页写 `DTE_ADDR`、`COMMAND`（强制复位、清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`（分页没开时只写 `INT_MASK` 与 `DTE_ADDR`）。上电链打开分页之后把该组 `INT_MASK` 写 0，置"在运行"之后写 3（与其余单元同一先后）；下电链先写 0 再关闭分页。每组只有一路中断，`INT_CLEAR` 与 `INT_STATUS` 由该核的中断分支读写（`RkgVidMmuIsrGroup`，组基址 `0x800`；调用者给的两项基址都是 `0x800`）。强制复位的长轮询只在这四条 PASSIVE 路径上执行（链、复位入口、探测模式 2，调用者持 `CtlLock`；整卡复位那一条持 `HwGate`），DPC 里没有打开分页。开发板实测（探测模式 1 与模式 2，四核读数相同）：

| 时刻 | `DTE_ADDR` | `STATUS` | `INT_MASK` | `AUTO_GATING` |
|---|---|---|---|---|
| 上电之后、强制复位之前（探测模式 1） | `0x00000000` | `0x00000018` | `0x00000000` | `0x00000003` |
| 强制复位并打开分页之后（探测模式 2） | `0x511F0400` | `0x00000019` | `0x00000000` | `0x80000003` |
| CRU 复位之后（探测模式 2） | `0x00000000` | `0x00000018` | — | — |

- 强制复位的长轮询第 1 次读 `DTE_ADDR` 就是 0（第 13 步读 1 次；探测模式 2 四核相同）。
- 打开分页之后的 `DTE_ADDR` 是设备级空页目录的编码去掉低 4 位（例如写 `0x511F0401`；各次启动分配的目录地址不同）。
- CRU 复位清掉这一组 IOMMU 的页目录并关掉分页：分页关闭，`DTE_ADDR` 与 `STATUS` 回到上电时的初值。CRU 复位之后关闭分页读到分页没开，按已关闭处理（见"关闭分页"），不写 `COMMAND`。复位的步骤与这条结论见[复位的设计](../../platform/reset/design.md)的 VEPU121 四核一节。

### RGA3 两核的 IOMMU 组窗口

RGA3 两个核的 IOMMU 各在自己的窗口内 `+0xF00`（物理 `0xFDB60F00`、`0xFDB70F00`），两组各一，组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24` `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]`、`[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1265-1307]`。两份 Bank（`RkgVidMmuBankRga30`、`RkgVidMmuBankRga31`）的组基址都是 `0xF00`，寄存器组分别是 `RKG_VID_SP_RGA3_0`、`_1`；两个 IOMMU 节点都没有 `rockchip,disable-mmu-reset`，`ForceReset` 都为 1，打开分页之前先发强制复位四步。

- 主线的 IOMMU 节点 `reg` 长 `0x100`，厂商的 `reg` 长 `0x40` 起于 `0xF00`；两组都落在本核那块 `0x1000` 窗口内，测试 ACPI 表因此一核一块、不另列 IOMMU 块。
- 读写这两组的地方是每核的上电链、下电链、复位入口、探测的模式 2 与中断分支：打开分页写 `DTE_ADDR`、`COMMAND`（强制复位、清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`。每组只有一路中断，与所属单元共用：`INT_CLEAR` 与 `INT_STATUS` 由该核的中断分支读写（`RkgVidMmuIsrGroup`，组基址 `0xF00`）。
- 强制复位的长轮询只在这些 PASSIVE 路径上执行。RGA3 还没有在开发板上过电，这一组的读数没有资料；模式 2 读出之后补进本节。

### IEP2 的 IOMMU 组窗口

IEP2 的 IOMMU 在它的窗口 `0xFDBB0000` 内 `+0x800`（物理 `0xFDBB0800`），一组 `0x40` 字节，落在设备树 `iep` 节点 `reg`（长 `0x500`）之外、`iep_mmu` 节点（`0xFDBB0800`，长 `0x100`）的范围里 `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4916]`。组内偏移与上表相同：`DTE_ADDR` `0x00`、`STATUS` `0x04`、`COMMAND` `0x08`、`PAGE_FAULT_ADDR` `0x0C`、`INT_CLEAR` `0x18`、`INT_MASK` `0x1C`、`INT_STATUS` `0x20`、`AUTO_GATING` `0x24`。Bank（`RkgVidMmuBankIep2`）的组基址是 `0x800`，寄存器组 `RKG_VID_SP_IEP2`；`iep_mmu` 节点没有 `rockchip,disable-mmu-reset`，`ForceReset` 为 1，打开分页之前先发强制复位四步。

- 读写这一组的地方是 IEP2 的探测模式 2、上电链与下电链、复位入口和它的中断分支，与其余单元同一做法：打开分页写 `DTE_ADDR`、`COMMAND`（强制复位、清 TLB、打开分页）、`INT_MASK`、`AUTO_GATING`，读 `STATUS` 与 `AUTO_GATING`；关闭分页写同样的四笔，读 `STATUS`。
- 一组只有一路中断，与 IEP2 的单元共用：设备树里 `iep` 与 `iep_mmu` 都是 `GIC_SPI 117`（GSIV 149），`INT_CLEAR` 与 `INT_STATUS` 由 IEP2 的中断分支先按组处理（`RkgVidMmuIsrGroup`，组基址 `0x800`），再读单元的中断状态。
- 开发板读数（探测模式 1、2，视频单元都不上电时由探测为 IEP2 上电）：
  - 上电之后、强制复位之前：`DTE_ADDR` `0x00000000`、`STATUS` `0x00000018`、`INT_MASK` `0x00000000`、`AUTO_GATING` `0x80000003`，与其余单元的复位值相同。
  - 强制复位读 1 次 `DTE_ADDR` 即归 0。
  - 打开分页之后：`DTE_ADDR` 为设备级空页目录的地址、`STATUS` `0x00000019`（bit0 分页打开）、`AUTO_GATING` `0x80000003`。
  - 软复位与 CRU 复位对这一组的影响见[视频单元的复位](../../platform/reset/design.md)的 IEP2 一节：软复位关掉分页、保留 `DTE_ADDR`，CRU 复位把 `DTE_ADDR` 清零。

## 依赖

- 依赖[电源域与时钟](../../platform/power-clock/README.md)：读写寄存器之前两个域已上电、总线已撤出空闲。
- 依赖[复位](../../platform/reset/README.md)：硬复位之后必须重新打开分页。
- 依赖 GPU 内核驱动的表页缓存与写合并映射：空页目录的分配与映射。
- 被[中断分派](../../platform/interrupts/README.md)依赖：视频 ISR 按本模块的顺序读故障寄存器并清源。
- 被[编码单元（内核）](../../encode/kernel/README.md)的探测模式 2 使用：打开与关闭编码核的两组分页，用与 vdec0 同一张设备级空页目录。
- 被[视频页错误](../page-faults/README.md)（`VID-MMU-PF`）与[影子页表](../shadow-tables/README.md)（`VID-MMU-SHAD`）依赖：本模块只提供打开分页时的空页目录，两条路径的页表内容归它们。
