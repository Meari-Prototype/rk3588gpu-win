# 垂直同步中断的硬件与系统事实

本文件写 VOP2 的中断寄存器、中断号与电平语义，以及系统对这个中断的规则。

VP 时序寄存器、图层 MST 与提交寄存器见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，本文件不复述。

## 中断号与资源

- VOP2 全模块共用一条 GIC SPI 156，电平高有效 `[参考: linux/dts/rk3588-base.dtsi:1635]`。
- VOP2 的专用 IOMMU（`vop_mmu`）声明同一条 SPI 156 `[参考: linux/dts/rk3588-base.dtsi:1693]`。
- ACPI 的资源编号是 GSIV = SPI + 32，因此这一条写 188 `[参考: acpi/gpu0-ssdt.asl:45、:56]`。
- 它挂在 GPU0 节点的 `_CRS` 里，是第 4 条中断 `[参考: acpi/gpu0-ssdt.asl:53-56]`。
- 前三条是 job、mmu、gpu（GSIV 124、125、126），中断数常量仍是 3。
- 第 4 条只登记资源信息，不进 `Irq[]`；`GpuParseResources` 单独交给显示侧。
- 中断由 dxgkrnl 按 `_CRS` 连接，驱动不建中断对象。
- 开发板上资源表里显示的是系统转换后的向量 2055，不是 188。
- ISR 按寄存器状态认领，不依赖这个向量。

## 中断寄存器

每个 VP 一组四个寄存器，步长 `0x10`，不在 VP 块内。

| VP | `INT_EN` | `INT_CLR` | `INT_STATUS` | `INT_RAW` |
|---|---|---|---|---|
| VP0 | `0xA0` | `0xA4` | `0xA8` | `0xAC` |
| VP1 | `0xB0` | `0xB4` | `0xB8` | `0xBC` |
| VP2（第一个口） | `0xC0` | `0xC4` | `0xC8` | `0xCC` |
| VP3 | `0xD0` | `0xD4` | `0xD8` | `0xDC` |

- 偏移与本地 EDK 的 `Vop2Regs.h` 一致。
- ISR 只读 `INT_STATUS`，清源写 `INT_CLR`。
- `INT_RAW` 有偏移，但驱动只定义并用到前三个选择子。
- 不认识的 VP 或选择子返回偏移 0，调用方按 0 拒绝读写。
- 第二个口（VP1）用同一组寄存器：点亮后开、待机前关，只写 VP1 的 `INT_EN`/`INT_CLR`。

系统中断两组，每组三个寄存器，步长 `0x10` `[参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h:1099-1104]`：

| 组 | `INT_EN` | `INT_CLR` | `INT_STATUS` |
|---|---|---|---|
| SYS0 | `0x80` | `0x84` | `0x88` |
| SYS1 | `0x90` | `0x94` | `0x98` |

- 写编码与 VP 中断相同。
- 与 VP 中断共用同一根中断线。参考使能其中的总线错误位，ISR 读清两组状态
  `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934、2429-2439]`。
- 总线错误位 `BUS_ERRPR` 是 bit1：厂商表 `rk3568_vop_axi_intrs` 的第 1 项，RK3588 的 `rk3588_vop` 用的就是这张表
  `[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:736-743、7495、7509]`；Linux 主线同样定义
  `VOP2_INT_BUS_ERRPR` 为 `BIT(1)` `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:771]`。
- 本驱动在初始化与恢复重设时先整组屏蔽（`INT_EN` 写 `0xFFFF0000`），按读到的 `INT_STATUS` 清一次，再照参考给
  `INT_CLR`、`INT_EN` 各写 `0x00020002`，只开总线错误位。固件是否使能系统中断，看初始化那一行屏蔽前的读数。
- 拆除显示上下文之前两组再整组屏蔽并清。

## 中断位

| 位 | 名称 | TRM 位名 | 用途 |
|---|---|---|---|
| BIT(0) | 帧开始 | `intr_en_fs`、`intr_status_fs`（"Frame start interrupt status"） | 未使用 |
| BIT(2) | 行标志 0 | `intr_en_line_flag0` | 未使用 |
| BIT(3) | 行标志 1 | `intr_en_line_flag1` | 周期帧通知：比较行 1 到时上报类型 14 |
| BIT(4) | 后处理缓冲空 | `intr_en_post_buf_empty` | 未使用 |
| BIT(5) | 帧开始（场） | `intr_en_fs_field`、`intr_status_fs_field`（"Field start interrupt status"） | 系统垂直同步用的一位，Linux 用它报 vblank |
| BIT(6) | 待机完成 | `intr_en_dsp_hold_valid`、`intr_status_dsp_hold_valid` | 未使用 |

- 已知位合起来是 `0x7D`；BIT(1) 不在表里，不动它。
- 行标志 1 由周期帧通知按目标打开，可以与帧开始（场）位同时使能；关掉它时先清这一位的 pending，再写屏蔽值。
- 位值的来源是 Linux 的 `rockchip_drm_vop2.h` `[参考: linux/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h]`。
- TRM 的寄存器名是 `SYS_CTRL_PORT0_INTR_EN`（`0xA0`）、`SYS_CTRL_PORT0_INTR_CLR`、`SYS_CTRL_PORT0_INTR_STATUS`；位名与状态名的原文见 `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6597-6732]`。
- 帧开始（场）记作 Linux 报 vblank 的位；它是不是帧首没有核实 `[推断]`。

## 写编码

高 16 位是写使能，低 16 位是数据。

| 动作 | 写值 | 例子（帧开始（场）） |
|---|---|---|
| 使能 | `(bits << 16) \| bits` | `0x00200020` |
| 清源 | `(bits << 16) \| bits` | `0x00200020` |
| 屏蔽 | `bits << 16` | `0x00200000` |

- 三个函数是 ISR 与 `ControlInterrupt` 的唯一写值来源。
- 寄存器一律 4 字节整字访问。

## 电平中断的规矩

- 先屏蔽、再清 pending、最后使能。
- 顺序反了会一开就中断风暴，因为电平线在高电平上不会自己落下。
- 固件不用 VP 中断，进 Windows 时 VP 的这些位是关的。系统中断的固件取值没有实测，驱动不依赖它。

## 系统（dxgkrnl）的规则

系统侧的规则由外部组件文档统一收集，这里只留结论与链接：

- `ControlInterrupt` 与 `GetScanLine` 成组，挂上 `ControlInterrupt` 就按有硬件垂直同步处理。见
  [组 DDI 的成组约束](../../../external/dxgkrnl/vidpn-modes.md#组%20DDI%20的成组约束)。
- 有硬件垂直同步时，目标模式的三频不能留未指定；校验与取值范围见
  [目标模式的频率校验](../../../external/dxgkrnl/vidpn-modes.md#目标模式的频率校验)。
- 中断成对开关，上报走 `DxgkCbNotifyInterrupt` 之后必须排 DPC。见
  [中断的开关](../../../external/dxgkrnl/flip-vsync.md#中断的开关)与
  [上报必须配 DPC](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报)。

本模块自己的一条：

- 驱动侧另设了 16384 与 1000 的上限，那是自己的判断，不是系统的要求。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 只设 `Vop2Irq` 时的初始化行 | `VP0-VP3 INT_EN masked, pending cleared (bits 0x7d); VP2 FS_FIELD enabled (INT_EN 0x00200020, GpuDisplay 0, Vop2Irq 1)` |
| 同步频率 | 14.94 s 增 898 次，约 60.1 次/秒 |
| `VsyncCount` 与 `IsrCount` | 两次读数都相等（6491 → 7389） |
| 设 `GpuDisplay` 时的开关写值 | 开 `0x00200020`、关 `0x00200000` |
| 关中断后的镜像 | `IrqEnable 0x00` |

- 只设 `Vop2Irq` 时 `scan pa` 为 0，DPC 不上报，计数仍然增加。
- 60.1 次/秒与固件给的 1080p60 时序相符：`vtotal_vs_end 0x04650005` 的总行数是 1125。
- 两个口都点亮时每帧认领两次：`IsrCount` 的增量约为 `VsyncCount` 的两倍，`VsyncCount` 仍只量第一个口。
- 复制时第二个口待机、VP1 的 FS_FIELD 关着，`IsrCount` 与 `VsyncCount` 仍相等。
