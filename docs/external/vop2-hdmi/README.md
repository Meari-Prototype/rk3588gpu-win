# 显示控制器 VOP2 与 HDMI

本文件记录 VOP2 的寄存器、提交值、视频端口时序、叠加图层与光标（含 AXI 读通道号与窗口延迟）、地址约束、写读语义、TMDS 码率上限、两个口的 HDMI 控制器与 PHY 的地址与掩码，以及开发板实测值。

- 文档号：`EXT-VOP`。
- 读者：使用、排障或参与开发 `rk3588gpu-win` 的开发者。
- 只写 VOP2、HDMI 控制器与 PHY 的硬件事实。本项目驱动怎样应对这些行为，见 `docs/display/` 各模块的 `design.md` 与 `platform.md`；这里只留一句结论和链接。
- 依据的写法：`[参考: 路径:行号]` 指 `ref/` 下的源码与 EDK2；`[网页: URL]` 指 Linux 内核与厂商源码；`[推断]` 指没有直接依据。开发板实测写"开发板实测"与取值，不写证据目录。

## 主窗与口的对应关系

VOP2 主窗物理地址 `0xFDD90000`，长 `0x4200`，来自 ACPI `_CRS` 的第一窗（`acpi/gpu0-ssdt.asl` 的 `_CRS`；`driver/dispout_regs.h` 定义基址与长度）。窗口是一个连续的 MMIO 区，可整窗映射。

| 口 | 丝印 | 视频端口 | 图层 | MST 偏移 |
|---|---|---|---|---|
| 第一个口 | HDMI 1 | VP2 | ESMART2 | `0x1C14` |
| 第二个口 | HDMI 2 | VP1 | ESMART0 | `0x1814` |

- ESMART2 = ESMART0 + `0x400`；两个口的 MST 是同一个偏移加各自的窗口偏移。
- VP 块的基址 = `0xC00` + VP 号 × `0x100`；VP2 的块在 `0xE00`。

## 寄存器与提交值

| 名称 | 偏移 | 说明 |
|---|---|---|
| `CFG_DONE` | `0x000` | 提交寄存器 |
| ESMART0 `REGION0_YRGB_MST` | `0x1814` | 第二个口的扫描地址 |
| ESMART2 `REGION0_YRGB_MST` | `0x1C14` | 第一个口的扫描地址 |
| VP `DSP_CTRL` | VP 基址 + `0x00` | 待机、扫描顺序、dither 与输出格式 |
| VP `DSP_HTOTAL_HS_END` | VP 基址 + `0x48` | 总列数与行同步结束 |
| VP `DSP_HACT_ST_END` | VP 基址 + `0x4C` | 行有效区 |
| VP `DSP_VTOTAL_VS_END` | VP 基址 + `0x50` | 总行数与场同步结束 |
| VP `DSP_VACT_ST_END` | VP 基址 + `0x54` | 场有效区 |
| VP `PRE_SCAN_HTIMING` | VP 基址 + `0x30` | 背景延迟与 pre-scan 行时序 |
| `BG_MIX_CTRL` | `0x6E0` + VP 号 × 4 | `[31:24]` = 背景延迟 `bg_dly` |
| `LINE_FLAG` | `0x70` + VP 号 × 4 | 行标志比较值 |
| VP `DSP_CLK_CTRL` | VP 基址 + `0x0C` | `[1:0]` core 分频、`[3:2]` out 分频 |
| VP `DSP_BG` | VP 基址 + `0x2C` | 背景色，每通道 10 位（R `[29:20]`、G `[19:10]`、B `[9:0]`） |
| VP `POST_DSP_HACT_INFO` | VP 基址 + `0x34` | 后处理的行有效区 |
| VP `POST_DSP_VACT_INFO` | VP 基址 + `0x38` | 后处理的场有效区 |
| VP `POST_SCL_FACTOR_YRGB` | VP 基址 + `0x3C` | 后处理缩放因子（1:1 = `0x10001000`） |
| VP `POST_SCL_CTRL` | VP 基址 + `0x40` | 后处理缩放模式（`0` = 不缩放） |

`DSP_BG` 的通道划分取自 Linux `rockchip_drm_vop2.h` 的 `RK3568_VP_DSP_BG__*` 宏与 `vop2_bgcolor_setup` `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_VP_DSP_BG__* 宏）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_bgcolor_setup）]`。

`BG_MIX_CTRL` 与 `LINE_FLAG` 不按 VP 块基址排：两者每 VP 各差 4 字节（VP1 `0x6E4` / `0x74`，VP2 `0x6E8` / `0x78`）。

`CFG_DONE` 的提交值：

| 口 | 写值 | 组成 |
|---|---|---|
| 第一个口（VP2） | `0x00048004` | 使能位 bit15 + `BIT(2)` + `BIT(2) << 16` |
| 第二个口（VP1） | `0x00028002` | 使能位 bit15 + `BIT(1)` + `BIT(1) << 16` |

- 高 16 位是写使能，低 16 位是要提交的端口位。
- 端口位在该口的影子寄存器被取走后自清，读回只剩使能位。开发板实测：提交后 `CFG_DONE` 读回 `0x00008000`。

## 视频端口时序与 DSP_CTRL

- `DSP_CTRL` 的位：bit31 standby、bit28 开表、bit22 表更新、bit20 dither 模式、`[19:18]` dither 算法、bit17 `dither_down_en`、bit16 `pre_dither_down_en`、bit15 R2Y、bit13 水平镜像、`[12:8]` 数据交换（bit9 RB、bit10 RG）、bit7 隔行、bit6 场极性、bit5 P2I、bit3:0 `OUT_MODE`（输出格式）`[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1259-1277]`。
- 四个时序寄存器在 VP 基址 + `0x48`、`+0x4C`、`+0x50`、`+0x54`，`PRE_SCAN_HTIMING` 在 + `0x30`；这五个偏移的宏只在 `driver/dispout_regs.h` 一处。

字段布局：

| 寄存器 | 高 16 位 | 低 16 位 |
|---|---|---|
| `HTOTAL_HS_END` | 总列数 | 行同步结束 |
| `HACT_ST_END` | 行有效起点 | 行有效结束 |
| `VTOTAL_VS_END` | 总行数 | 场同步结束 |
| `VACT_ST_END` | 场有效起点 | 场有效结束 |

- 有效区 = 结束 − 起点，不是寄存器里的原值。
- 一格内的时间顺序是"同步脉冲 → 后肩 → 有效区 → 前肩"，因此低 16 位记的是同步宽度（结束 − 起点），
  有效起点 = 总数 − `HSyncStart`。这个口径与 DRM 的 `hsync_start` 不同，换算见
  [视频端口与图层](../../display/hdmi/vp-layers/design.md#DSP-HDMI-VP-TIME%20时序与提交)。
- 一格内的四个时序寄存器与 `PRE_SCAN_HTIMING` 都是影子寄存器，由一笔 `CFG_DONE` 一起提交。
- 写 `DSP_CTRL` 的口径：参考在启用时从 0 拼出 `out_mode`、数据交换、R2Y 与 dither 位，与时序同一笔提交后整字写
  `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1846-1856、1945-1947]`，停用只写 standby
  `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1033-1044]`。厂商在设模式时按总线格式定 `pre_dither_down_en`：
  RGB 8 位置位，10 位格式清，YCbCr 输出在没有 `VOP_FEATURE_POST_FRC_V2` 的 VP（RK3588）上清；`dither_down_sel` 写
  `DITHER_DOWN_ALLEGRO` `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11089-11158]`。HDMI 用到的总线格式
  （RGB888、RGB101010 与 8、10 位的 YCbCr 三种采样）都不开 `dither_down_en`；`dither_down_mode` 只在 RGB565、RGB666
  面板格式下写，HDMI 保持 0。取值：`DITHER_DOWN_ALLEGRO` = 0、`DITHER_DOWN_FRC` = 1，`RGB888_TO_RGB565` = 0、
  `RGB888_TO_RGB666` = 1 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h:335-343]`。因此 HDMI 下 `[20:17]` 恒为 0。
- 点亮时 `CLK_CTRL` 写 `2`（core 分频 2、out 分频 0），4:2:0 时 core 分频写 1。参考对 HDMI 用 PHY 时钟的上限是
  `VOP2_MAX_DCLK_RATE × 8 / bpc` `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1901-1904]`，像素时钟 600 MHz 以内这一组分频不变。
- 后处理 1:1：`POST_DSP_HACT_INFO` 与 `POST_DSP_VACT_INFO` 写与时序寄存器相同的有效区字，`POST_SCL_FACTOR_YRGB` 写
  `0x10001000`（4096 与 4096），`POST_SCL_CTRL` 写 0（不缩放）。

## 背景延迟与混合槽

- 混合槽总数 = 7（EDK2 的 `NrMixers`）。这个 7 只是背景延迟算式里的常量，不是槽数：`OVL_LAYER_SEL` 的槽号是 0～7，共 8 个槽。
- `OVL_PORT_SEL` 里每个 VP 的 port mux 占 4 位（`[3:0]` VP0、`[7:4]` VP1、`[11:8]` VP2），`OVL_LAYER_SEL` 里每 4 位一个混合槽。
- `pre_scan_max_dly` 是每 VP 的常量，按 HDR 模式分四档。无 HDR 时 VP0、VP1 是 54，VP2、VP3 是 52；VP2、VP3 没有 HDR 表，
  取第一档 `[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3048、3062、3078、3089；rockchip_drm_vop2.c:14645-14660]`。
  VP2 的 52 与开发板两笔读数解出的值一致（两笔都解出 52，与当时 mux 是否相容见本节末条）：开发板实测 `0x6E8` 读回 `0x34000000`（`bg_dly` 52）、`0x0E30` 读回 `0x03F3002C`。
- 两个算式（Linux `vop2_setup_dly_for_vp`）：
  `bg_ovl_dly = (混合槽总数 − port mux) << 1`；`bg_dly = pre_scan_max_dly − bg_ovl_dly`；
  `pre_scan_htiming = ((bg_dly + roundup(有效宽, 2)/2 − 1) << 16) | 行同步宽度`，RK3588 上行同步宽度小于 8 时按 8
  `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14638-14695（vop2_setup_dly_for_vp）]`。
- 开发板实测：1080p60、port mux 3 时，`bg_ovl_dly` 8、`bg_dly` 46、`PRE_SCAN_HTIMING` `0x03ED002C`。
  其中 `bg_dly` 见 `0x6E4` = `0x2E000000`，`PRE_SCAN_HTIMING` 见 `0x0D30` = `0x03ED002C`。
- 开发板实测：同一转储里 VP2 的 mux 读作 5，而它的 `0x6E8`、`0x0E30` 对应 mux 7 与 52。

## 叠加图层与光标

VOP2 没有独立的光标寄存器组。Linux 把光标做成一个普通叠加窗口：RK3588 的八个窗口之一，由设备树端口属性
`cursor-win-id` 指定，驱动把该窗口的平面类型设成 `DRM_PLANE_TYPE_CURSOR`，zpos 取最大值
`[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_create_crtc、vop2_cursor_plane_init）]`。

### 窗口、编号与各口的分配

- RK3588 的 VOP2 有八个窗口：CLUSTER0～3 与 ESMART0～3。每个窗口占 `0x200` 的寄存器块，Cluster 的块从
  `0x1000` 起、Esmart 的块从 `0x1800` 起。开发板实测（Armbian）的内核日志逐块列出这八个块。
- 每个 Cluster 可拆成 win0 与 win1 两个窗，win1 在块内 `+0x80`；开发板实测（Armbian）的内核日志有 "failed to init overlay plane Cluster0-win1" 等四行
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 里 Cluster0-win1～Cluster3-win1 的寄存器偏移）]`。
- 设备树的 `plane-mask` 位号、`primary-plane` 与 `cursor-win-id` 用同一套窗口编号；四个端口节点只用到编号
  0、1、2、3、6、7、8、9，`plane-mask` 的 bit4、bit5 都没有置位。开发板实测（Armbian 的运行 DT）如下。
- 编号 4、5 是 RK3568 的 SMART0、SMART1（依据见本节 SMART 命名一条）；RK3588 没有这两个窗口，开发板上的 Linux 只注册八个图层（开发板实测）。

| 窗口 | 编号 | WinOffset | LayerSelWinID | WinSelPortOffset | `OVL_PORT_SEL` 字段 |
|---|---|---|---|---|---|
| CLUSTER0 | 0 | `0x1000` | 0 | 0 | `[17:16]` |
| CLUSTER1 | 1 | `0x1200` | 1 | 1 | `[19:18]` |
| ESMART0 | 2 | `0x1800` | 2 | 4 | `[25:24]` |
| ESMART1 | 3 | `0x1A00` | 3 | 5 | `[27:26]` |
| CLUSTER2 | 6 | `0x1400` | 4 | 2 | `[21:20]` |
| CLUSTER3 | 7 | `0x1600` | 5 | 3 | `[23:22]` |
| ESMART2 | 8 | `0x1C00` | 6 | 6 | `[29:28]` |
| ESMART3 | 9 | `0x1E00` | 7 | 7 | `[31:30]` |

- WinOffset 是开发板实测的寄存器转储里每个窗口块首行的地址减去 VOP2 基址 `0xFDD90000`；
  ESMART2 = ESMART0 + `0x400`。
- LayerSelWinID 是窗口在 `OVL_LAYER_SEL` 里的固定编号
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 的 layer_sel_id）]`；
  ESMART0 是 2。
- WinSelPortOffset 是窗口在归属字段里的序号，字段 = bit `16 + 2 × 序号`。
- SMART 命名：RK3568 头文件把 `0x1C14` 记作 SMART0 的 `REGION0_YRGB_MST`，即 `0x1C00` 块是 SMART0；
  `0x1E00` 块是 SMART1 按块内 `+0x14` 与 Esmart 的 `+0x400` 步长类推 `[推断]`。
  RK3588 把这两块当 ESMART2、ESMART3 用。

各口的窗口由设备树端口节点的三个属性提供。开发板实测（Armbian 的运行 DT）的取值：

| 口 | 端口节点 | `plane-mask` | `primary-plane` | `cursor-win-id` |
|---|---|---|---|---|
| 第一个口（VP2） | port@2 | `0x140` = CLUSTER2 + ESMART2 | 6 = CLUSTER2 | 8 = ESMART2 |
| 第二个口（VP1） | port@1 | `0x0a` = CLUSTER1 + ESMART1 | 1 = CLUSTER1 | 3 = ESMART1 |
| 其余口（VP0） | port@0 | `0x05` = CLUSTER0 + ESMART0 | 0 = CLUSTER0 | 2 = ESMART0 |
| 其余口（VP3） | port@3 | `0x280` = CLUSTER3 + ESMART3 | 7 = CLUSTER3 | 9 = ESMART3 |

另一份 DT 转储同值。

- 开发板实测（Armbian）：Linux 绑定日志把同样的掩码解成窗口名，并指出光标平面：`vp2 assign plane mask: Cluster2 | Esmart2[0x140],
  primary plane phy id: Cluster2[6]`、`Esmart2-win0 as cursor plane for vp2`。
- 每个口的 `cursor-win-id` 指向本口自己的 Esmart 窗口。
- 光标窗口要写的寄存器与普通叠加窗口相同，顺序按 EDK2 的 `Vop2SetSmartWin`：SCL_FACTOR → SCL_CTRL →
  CTRL1（YMIRROR）→ REGION0_CTRL（格式）→ VIR → YRGB_MST → ACT_INFO → DSP_INFO → DSP_ST →
  REGION0_CTRL（WIN_EN）→ CTRL0（CSC），最后一笔 `CFG_DONE`。
- 本驱动没有设备树，光标窗口的选法与写前核对见[硬件光标 › platform.md](../../display/scanout/cursor/platform.md)。

### Cluster 窗口

RK3588 的 VOP2 有四个 Cluster 窗口（CLUSTER0～3）与四个 Esmart 窗口（ESMART0～3）。两类窗口的差别如下；Cluster 窗口块的寄存器在第二张表，偏移是块内偏移，CLUSTER2 的块在 `0x1400`、CLUSTER3 在 `0x1600`。

| 项 | Cluster（CLUSTER0～3） | Esmart（ESMART0～3） | 依据 |
|---|---|---|---|
| 线性格式 | ARGB/XRGB/ABGR/XBGR8888、RGB888、RGB565；10 位 RGB 只能配 AFBC | 同左的 RGB；NV12/16/24、NV15/20/30、YUYV 一族 | `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（formats_cluster、formats_esmart）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（rockchip_vop2_mod_supported）]` |
| 线性扫描 | 能。主线只对 RK3568 的 Cluster 拒线性；厂商内核的修饰符表末尾有 `LINEAR`；开发板上的 Linux 用 Cluster 扫描线性桌面 | 只能线性 | `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（rockchip_vop2_mod_supported）；https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（format_modifiers_afbc）]`；开发板实测 |
| AFBC | 16×16 超块，可含 YTR、CBR、SPARSE；只有 YTR、SPARSE、SPLIT 三者同含的一种能含 SPLIT；没有 TILED、SC、32×8 | 不能 | `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（format_modifiers_afbc）]` |
| 缩放上限（放大 / 缩小） | 4 / 4 | 8 / 8 | `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data）]` |
| 旋转与翻转 | 90°/270°、水平、垂直；翻转位与旋转位都在 AFBC 解码的寄存器里，主线只在 AFBC 分支写，线性时都不用 | 只有垂直（`CTRL1` bit31） | 同上；`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_vop_cluster_regs 的 XMIRROR、YMIRROR 在 AFBCD_ROTATE_MODE）]` |
| 窗口延迟 | 缺省档 4 | 缺省档 23 | 同上（`.dly`） |
| 读通道号字段 | `CTRL2`（块内 `+0x08`）`[3:0]` YRGB、`[8:5]` UV | `CTRL1`（`+0x04`）`[8:4]` YRGB、`[16:12]` UV | `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_vop_cluster_regs、rk3568_vop_smart_regs）]` |
| 总线号 | `CLUSTER_CTRL`（块内 `+0x100`）bit13 | `AXI_CTRL`（`+0x08`）bit1 | 同上 |
| 电源域 | 各有一个；CLUSTER0 是父域，开 CLUSTER1～3 之前先开它 | ESMART1～3 共用 `PD_ESMART`，ESMART0 没有 | `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_pd_data 前的注释）]` |

Cluster 窗口的寄存器（块内偏移；CLUSTER2 的块在 `0x1400`，CLUSTER3 在 `0x1600`）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_CLUSTER_WIN_*、RK3568_CLUSTER_CTRL）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_vop_cluster_regs）]`：

| 寄存器 | 偏移 | 本项目用到的字段 |
|---|---|---|
| `WIN_CTRL0` | `+0x00` | bit0 窗口使能、`[5:1]` 格式、bit8 Y2R、bit9 R2Y、`[11:10]` CSC 模式、bit14 RB 交换 |
| `WIN_CTRL1` | `+0x04` | `[13:12]` 水平缩放模式、`[15:14]` 垂直缩放模式、bit28/29 垂直降采样 |
| `WIN_CTRL2` | `+0x08` | 读通道号 |
| `WIN_YRGB_MST`、`WIN_CBR_MST` | `+0x10`、`+0x14` | 扫描地址（AFBC 时写 0 偏移的缓冲基址） |
| `WIN_VIR` | `+0x18` | `[15:0]` 行距（32 位字） |
| `WIN_ACT_INFO`、`WIN_DSP_INFO`、`WIN_DSP_ST` | `+0x20`、`+0x24`、`+0x28` | 与 Esmart 同口径 |
| `WIN_SCL_FACTOR_YRGB` | `+0x30` | 缩放因子 |
| `WIN_TRANSFORM_OFFSET` | `+0x3C` | AFBC 用 |
| `AFBCD_OUTPUT_CTRL`、`ROTATE_MODE`、`HDR_PTR`、`VIR_WIDTH`、`PIC_SIZE`、`PIC_OFFSET`、`DSP_OFFSET`、`CTRL` | `+0x50`～`+0x6C` | AFBC 解码 |
| `CLUSTER_CTRL` | `+0x100` | bit0 Cluster 使能、bit1 AFBC 使能、`[7:4]` 行缓冲模式、bit13 总线号 |

- 格式码：ARGB8888 = 0、XRGB101010 = 3；AFBC 格式码 ARGB8888 = 5、ARGB2101010 = 2，含 YTR 时 AFBC 格式码再置 bit4 `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（enum vop2_data_format、vop2_convert_afbc_format、vop2_plane_atomic_update）]`。
- AFBC 分支的写法（`HDR_PTR` = 缓冲基址、`VIR_WIDTH` 按超块头的行距、`TILE_NUM`、`HALF_BLOCK`、`BLOCK_SPLIT`、RK3588 上 `AUTO_GATING` 写 1）按主线 `vop2_plane_atomic_update` 的 AFBC 分支。主线写 `AFBC_PIC_OFFSET` 时 y 没有移位，与 x 的口径不一致，未确认 `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update）]`。
- 行缓冲模式：主线只在 90°/270° 旋转时写 2，其余写 0，不随宽度改；主线用 Cluster 做 4K 桌面 `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_get_cluster_lb_mode）]`。4K 宽线性 Cluster 在本板未上板验证。
- 行缓冲半块位：`AFBCD_CTRL`（块内 `+0x6C`，表里写作 `CTRL`）的 bit7 = `HALF_BLOCK_EN`，0 是全块（一条尾 16 行）、1 是半块（一条尾 8 行）。RK3588 的线性扫描也要写 1：主线 `vop2_plane_atomic_update` 在进 AFBC 分支**之前**对 Cluster 窗口无条件调 `vop2_half_block_enable`，非 90°/270° 旋转就回 1，线性分支只多写 `AFBC_ENABLE` = 0 与 `TRANSFORM_OFFSET` = 0，不改这一位；厂商内核同函数的注释写明 "rk3588 should set half_block_en to 1 in line and tile mode"，并在所有窗口上都写它 `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update、vop2_half_block_enable）；https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（同名函数）]`。停在复位值 0（全块）时每 16 行只有前 8 行有内容、后 8 行全黑，内容位置本身正确（开发板实测）。同一个寄存器里的 AFBC 格式码 `[6:2]`、块拆分 bit8、RB/UV 交换、PLD 偏移都是 AFBC 分支自己的位，写这一位只盖 bit7。
- AFBC 分支各寄存器的取值：`AFBC_HDR_PTR`（`+0x58`）= 缓冲基址（与 `YMST` 同一个值）；`AFBC_PIC_VIR_WIDTH`（`+0x5C`）的 `[15:0]` 由 `pitches[0]` 换算（按 16 对齐的缓冲宽，16×16 超块时为 Wb × 16），`[31:16]` 是超块列数（源宽按 16 对齐后除以 16，即 Wb），1920×1080 整字 `0x00780780`；`AFBC_PIC_SIZE`（`+0x60`）= `ACT_INFO`；`AFBC_PIC_OFFSET`（`+0x64`）主线写 `(src->x1 >> 16) | src->y1`，源从 (0,0) 起时为 0；`AFBC_DSP_OFFSET`（`+0x68`）= 目标 x \| (目标 y << 16)；`AFBC_CTRL`（`+0x6C`）的 `[6:2]` 是 AFBC 格式码，带 YTR 时再置 bit4，加行缓冲半块 bit7（块拆分 bit8 为 0）之后 32 位格式为 `0xD4`、10 位为 `0xC8` `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update、vop2_convert_afbc_format、AFBC_PIC_VIR_WIDTH 与 AFBC_TILE_NUM 的两次写）]`。两个整字由格式码（5 或 2）、YTR 的 `0x10` 与半块的 `0x80` 合成 [推断]。

- 行缓冲模式 `lb_mode`（`CLUSTER_CTRL` `[7:4]`）写 0 是对的：主线与厂商内核对非旋转（厂商还对非子窗口）都回 0，它决定行缓冲怎么在两只 win 之间分配，与上面那个半块位是两件事；`CLUSTER_CTRL` 的 `frm_reset_en`（厂商内核对 Cluster 窗口写 1）主线不写，本驱动也不按它写。
- 一次提交能写多少笔没有硬件限制：窗口的每笔都是写影子寄存器，最后写 `CFG_DONE` 时整组同时生效（主线 `vop2_plane_atomic_update` 逐笔 `vop2_win_write`，`vop2_crtc_atomic_flush` 里写 `vop2_cfg_done`）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update、vop2_crtc_atomic_flush）]`。写表里放多少笔由软件定。
- 每个 Cluster 还能拆成 win0、win1 两个窗（win1 在块内 `+0x80`，读通道号厂商用 4/5 与 8/9）；这里只用 win0 `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data）]`。
- 电源域：`SYS_PD_CTRL`（`0x034`）bit0～3 是 CLUSTER0～3、bit7 是 `PD_ESMART`，置 1 关电；状态在 `SYS_STATUS0`（`0x060`）bit8～11 与 bit15 `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_cluster0_pd_regs～rk3588_esmart_pd_regs）]`。主线在 VOP2 启用时把这五位全清（全开）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（rk3588_vop2_power_domain_enable_all）]`。开发板实测（Windows）：`SYS_PD_CTRL` = 0、`SYS_STATUS0` = `0x00001002`，bit8～11 与 bit15 都是 0，即四个 Cluster 与 Esmart 都开着。
- 窗口延迟：开发板实测（Linux 会话）：`0x6F0`、`0x6F4` 都是 `0x04040404`，`0x6F8` 是 `0x17171717`；Windows 下没有读取。
- Windows 下 Cluster 的寄存器没有开发板读数；读法与字段见[诊断 Escape › 0x811 READ_PHYS](../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS)。

### Esmart 窗口的 YUV

Esmart 窗口能线性扫描 YUV：`0x04`～`0x06` 是三个半平面格式（YUV420、YUV422、YUV444），`0x08`～`0x0B` 是打包的
4:2:2 与 4:2:0，`0x14`～`0x16` 是紧凑 10 位（4 个样点占 5 字节）。Cluster 窗口的 YUV 只在 AFBC 解码器里可用，本驱动不用。
Windows 只给叠加平面建 NV12 与 YUY2 两种分配，驱动一侧的规则见
[YUV 平面的平台事实](../../display/mpo/yuv-planes/platform.md)。

- 格式码在 `REGION0_CTRL`（块内 `+0x10`）的 `[5:1]`；同一寄存器的 bit16 是 UV 交换，bit17 是 `yuv_clip`（转换前把 Y
  夹到 16～235、CbCr 夹到 16～239，主线写 0），`[9:8]`、`[11:10]` 是亮度与色度的垂直隔行取样。主线把 NV12 写 `0x04`、
  NV16 写 `0x05`、NV24 写 `0x06`、`DRM_FORMAT_YUYV`（字节序 Y0 U Y1 V，即 DXGI 的 YUY2）写 `0x0A`，四者都置 UV 交换
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_convert_format、vop2_win_uv_swap）]`。
  TRM 的 Esmart 格式交换表给 YUV 的缺省 `uv_swap` 都是 1、`rb_swap` 都是 0。
- 地址与行距：亮度地址在 `REGION0_YRGB_MST`（`+0x14`）、色度地址在 `REGION0_MST_CBCR`（`+0x18`）。`REGION0_VIR`
  （`+0x1C`）低 16 位是亮度行距、高 16 位是色度行距，单位都是 32 位字（`ceil(行距 ÷ 4)`）。色度地址 = 分配首地址 +
  色度平面偏移 + (源 x ÷ hsub) × 2 + (源 y ÷ vsub) × 色度行距；半平面的两个平面同一行距，色度行距 = 亮度行距 × 2 ÷ hsub。
  打包格式没有色度平面，色度地址写分配首地址、色度行距写 0
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update 的 UV 地址）]`。
- 缩放：`SCL_CTRL`（`+0x30`）低 8 位是亮度两轴的模式与滤波，`[15:8]` 是色度两轴；`SCL_FACTOR_YRGB`（`+0x34`）与
  `SCL_FACTOR_CBCR`（`+0x38`）分开写。色度一组按"色度源宽高 = 亮度源宽高 ÷ hsub、÷ vsub"另算，目标宽高不变，滤波与
  亮度相同；放大上限 8 倍、缩小下限 1/8
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_scale）]`。
- CSC：`CTRL0`（`+0x00`）bit0 `yuv2rgb_en`、bit1 `rgb2yuv_en`、`[3:2]` 模式（`0` BT601_L、`1` BT709_L、`2` BT601_F、
  `3` BT2020；BT2020 只有限幅）。输入 YUV、输出 RGB 时窗口做 Y2R；线路也是 YCbCr 且矩阵相同时直通，两位都写 0。
  一个窗口只有一个模式字段，不能在两种 YUV 矩阵之间换算。
- 对齐：YUV420 的源 x、y 偏移要是 2 的倍数；YUV422 的源 x 偏移要是 2 的倍数。源起点是奇数时驱动向上取整到 2 的倍数
  （厂商内核在提交之前对齐并打一行警告）；主线直接拒绝奇数源 x
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_linear_yuv_format_check）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check）]`。

- 各寄存器的位、复位值与 TRM 页码，以及开发板上的读数见
  [YUV 平面的平台事实](../../display/mpo/yuv-planes/platform.md)；写表与格式表见
  [YUV 平面的设计](../../display/mpo/yuv-planes/design.md)。

### 层序

- `OVL_LAYER_SEL`（`0x604`）每 4 位一个混合槽，共 8 个槽（0～7）；这个 8 与背景延迟算式里的 `NrMixers` 7 不是同一个数。
  槽里放的值 = 窗口的 LayerSelWinID，ESMART0 的 ID 是 2
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_OVL_LAYER_SEL__LAYER(layer, x) = x << ((layer) * 4)）]`。
- 一个 VP 的槽区间从"前一个口的 port mux + 1"到"本口 port mux"。port mux 记的是该 VP 最后一个混合槽号，
  8 表示该 VP 没有层。
- 槽号小的在下。Linux 按 zpos 排序后依次填槽，光标取最大 zpos，落在最后一个槽
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_layer_mixer_for_vp、vop2_cursor_plane_init）]`。
- Linux 按每个 VP 的层数累加分槽：port mux = 该 VP 之前各 VP 层数之和加本 VP 层数减一，槽位从 0 起连续排
  `[网页: https://www.mail-archive.com/barebox@lists.infradead.org/msg50386.html（rockchip_drm_vop2.c 的 vop2_setup_layer_mixer 与 vop2_create_crtcs 的 nlayers = win_size / nvps）]`。
  开发板实测：本板固件采用的另一种分法是每个 VP 四个槽，`OVL_LAYER_SEL` = `0x76543210`、VP0 无槽、VP1 占 0..3、VP2 占 4..7、
  VP3 无槽；还有一种每个 VP 两个槽，`OVL_LAYER_SEL` = `0x75643120`、VP0 占 0..1、VP1 占 2..3、VP2 占 4..5、VP3 占 6..7。
- 多一层会改本口的 port mux，跟着重算 `bg_ovl_dly`，再写 `bg_dly` 与 `PRE_SCAN_HTIMING`（公式见"背景延迟与混合槽"）。
  这两笔寄存器是 VP 级的，不属于任何窗口。槽区间里本来就空着的槽再放一层时，mux 不变，这两笔也不必重算。

### 端口归属

- `OVL_PORT_SEL`（`0x608`）的 `[3:0]` 是 VP0 的 port mux、`[7:4]` 是 VP1、`[11:8]` 是 VP2、`[15:12]` 是 VP3
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3588_OVL_PORT_SET__PORT3_MUX = GENMASK(15, 12)）]`。
- 同一寄存器还按窗口记 2 位归属，从 bit16 起，序号是窗口的 WinSelPortOffset，取值见"窗口、编号与各口的分配"表。
  ESMART0 的序号是 4，字段在 `[25:24]`，值写目标口（归 VP1 写 1）；第一个口的桌面 ESMART2 序号 6、字段 `[29:28]`，归 VP2 写 2。
- 归属字段只有 `[31:16]` 八组，正好对上 RK3588 的八个窗口。每个窗口都能在这一笔里定归属；`[29:28]`、`[31:30]`
  两组在 RK3588 上是 ESMART2、ESMART3。开发板实测（Armbian 内核日志）确认这两个字段。
- 开发板实测的两笔读数：`0xa5a47738` 的四个 port mux 是 8、3、7、7，八个归属字段是 CLUSTER0→0、CLUSTER1→1、
  CLUSTER2→2、CLUSTER3→2、ESMART0→1、ESMART1→1、ESMART2→2、ESMART3→2；`0xE4E47531` 的四个 port mux 是 1、3、5、7，
  八个归属字段是每个窗口归同号的 VP（CLUSTER0～3 → 0～3、ESMART0～3 → 0～3）。
  两笔读数说明归属与 port mux 的取值随谁最后写过而变，改前先读。
- Linux 5.10 的 `win_vp_id[phys_id]` 就是这八组字段，没有单独的一组寄存器
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_ctrl 的 win_vp_id 数组，CLUSTER0 在 [17:16]，ESMART3 在 [31:30]）]`。
- Linux 在 VOP2 上把一个窗口移动到另一个 VP 时先关闭窗口，再改归属，并等一帧让 port mux 生效（`skip_vsync`）
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_crtc_atomic_begin、vop2_setup_port_mux）]`。
  关窗口与等一帧的先后：`vop2_disable_all_planes_for_crtc` 关完所有窗口后轮询到全部关闭才继续，最多等 500 ms
  `[网页: https://www.mail-archive.com/barebox@lists.infradead.org/msg50386.html（rockchip_drm_vop2.c 的同名函数；厂商分支的 struct vop2_video_port 注释写明窗口移动到另一个 VP 后要等一个 vsync 才能再开）]`。

### AXI 总线与读通道号

两个窗口同时取数时，它们的 AXI 读通道号必须不同。第一个口的桌面 ESMART2 与光标 ESMART3 开机时读通道号相同。

- VOP2 有两条 AXI 总线。总线 0 可读可写、带宽更高，连接 Cluster0/1、ESMART0/1 与写回；总线 1 只读，连接 Cluster2/3、ESMART2/3
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 前的注释）]`。
- 同一条总线上，每个窗口要两个独一无二的读通道号（YRGB 一个、UV 一个），有效值 `0x1`～`0xE`
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（同名数组前的注释）；https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/refs/heads/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（同名数组前的注释）]`。
- RK3588 的缺省读通道号会互相冲突，Linux 每次更新窗口都按自己的表写一遍总线号与两个读通道号
  `[网页: https://lkml.iu.edu/hypermail/linux/kernel/2412.1/05307.html（补丁 "drm/rockchip: vop2: Set AXI id for rk3588"）；https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/refs/heads/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update）]`。

ESMART 窗口块里的字段（Cluster 窗口的字段不在本表）：

| 寄存器 | 块内偏移 | 字段 | 含义 |
|---|---|---|---|
| `CTRL1` | `+0x04` | `[8:4]` | AXI YRGB 读通道号 |
| `CTRL1` | `+0x04` | `[16:12]` | AXI UV 读通道号 |
| `CTRL1` | `+0x04` | bit31 | YMIRROR |
| `AXI_CTRL` | `+0x08` | bit1 | AXI 总线号。RK3568 上是保留寄存器 |

`[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_esmart_win_data 的 axi_yrgb_id、axi_uv_id、axi_id、ymirror）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_vop_smart_regs）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_SMART_CTRL1 = 0x04、RK3588_SMART_AXI_CTRL = 0x08）]`

- `AXI_CTRL` 的 `[11:2]` 可写，开发板实测写 `0x6B2` 读回 `0x6B2`，含义未查到。

Linux 对 RK3588 八个窗口的分配（主线与厂商 develop-6.1 相同）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data）；https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data）]`：

| 窗口 | 总线 | YRGB | UV |
|---|---|---|---|
| CLUSTER0 | 0 | `0x2` | `0x3` |
| CLUSTER1 | 0 | `0x6` | `0x7` |
| ESMART0 | 0 | `0x0A` | `0x0B` |
| ESMART1 | 0 | `0x0C` | `0x01` |
| CLUSTER2 | 1 | `0x2` | `0x3` |
| CLUSTER3 | 1 | `0x6` | `0x7` |
| ESMART2 | 1 | `0x0A` | `0x0B` |
| ESMART3 | 1 | `0x0C` | `0x0D` |

开发板读数：

| 窗口 | `CTRL1` | `AXI_CTRL` | 解读 |
|---|---|---|---|
| ESMART0 | `0x0000B0A0` | `0x0` | 总线 0，`0x0A`/`0x0B`；Linux 与 Windows 下相同（开发板实测） |
| ESMART1 | `0x000010C0` | `0x0` | 总线 0，`0x0C`/`0x01`；Linux 写的，Windows 下没有读取（开发板实测） |
| ESMART2 | `0x0000D0C0` | `0x2` | 总线 1，`0x0C`/`0x0D`；Linux 与 Windows 下相同（开发板实测） |
| ESMART3 | `0x0000D0C0` | `0x2` | 总线 1，`0x0C`/`0x0D`；Linux 与 Windows 下相同（开发板实测） |

- ESMART0、ESMART1 的读数等于 Linux 的表，印证了上面的位域。
- Linux 会话没有使用 ESMART2、ESMART3，EDK2 只改 `CTRL1` 的 bit31，因此 `0xD0C0` 是开机时的值 `[推断]`
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:3252-3259]`。
- 开发板实测：第一个口在 ESMART2 出桌面时打开 ESMART3，画面整屏变黑，前两行是"64 像素桌面 + ESMART3 一行宽的一段黑"交替。
  这与"ESMART3 读回的数据按通道号送进了 ESMART2"相符 `[推断]`。
- 修法：在 ESMART3 关着时，把它的两个读通道号改成与同一总线上正在取数的窗口不冲突的值，与打开窗口同一笔 `CFG_DONE` 提交。
  ESMART2 正在取数，不改它的号。写前核对见[硬件光标 › platform.md](../../display/scanout/cursor/platform.md#写前的只读核对)，
  上板验证见[硬件光标 › testing.md](../../display/scanout/cursor/testing.md#验证记录)。
- 按"读现值、改几位"写 `CTRL1` 时，提交前读到的可能还是旧值（见"写与读的语义"）。因此读通道号要与同一寄存器的其它改动并成一笔写，
  写表见[硬件光标 › platform.md › 绑定写表](../../display/scanout/cursor/platform.md#绑定写表)。
- 以后再开别的窗口，同样要与同一总线上在取数的窗口错开读通道号，核对规则见[图层池 › platform.md › 总线与读通道号](../../display/mpo/layer-pool/platform.md#总线与读通道号)。

### 窗口延迟 SMART_DLY_NUM

- `SMART_DLY_NUM`（`0x6F8`）每个 ESMART 一字节：ESMART0 `[7:0]`、ESMART1 `[15:8]`、ESMART2 `[23:16]`、ESMART3 `[31:24]`。Cluster 的延迟在
  `CLUSTER_DLY_NUM`（`0x6F0`、`0x6F4`）`[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_SMART_DLY_NUM 与 RK3568_SMART_DLY_NUM__* 字段；RK3588 的 ESMART2/3 用 SMART0/1 两个字段）]`。
- Linux 按窗口表为每个窗口写延迟，RK3588 的四个 ESMART 都是 23
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_vop2_setup_dly_for_windows；rk3588_vop_win_data 的 .dly = { 23, 45, 48 }）]`。
- 开发板实测（Linux 会话）：`0x6F0` = `0x04040404`、`0x6F4` = `0x04040404`、`0x6F8` = `0x17171717`。
- EDK2 只定义不写这几个寄存器 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:170-171]`。Windows 下没有读取。
- `0x6F0`、`0x6F4` 按"每窗一字节"解释：`0x6F0` 是 CLUSTER0/1、`0x6F4` 是 CLUSTER2/3，win0 在低字节 `[推断]`。另一次开发板实测与 Linux 会话相同，两处整字都是 `0x04040404`。逐字节的布局没有单独核对过；逐字节写之前先核对布局，再只改本窗那一字节。

### ESMART 的行缓冲、拼接、多区域与电源域

- RK3588 的四个 ESMART 都是 4K 窗口 `[网页: https://patchew.org/linux/20231211115547.1784587-1-andyshrk@163.com（"4 4K Esmart windows with line RGB/YUV support"）]`。
- Linux 的 RK3588 数据里没有 ESMART 行缓冲模式（`esmart_lb_mode`）`[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop）]`。
  "ESMART2/3 共用行缓冲合成一个 4K 窗口"是 RK3576 的功能 `[网页: https://lkml.rescloud.iu.edu/2503.0/00938.html]`。
- 行缓冲模式只对 Cluster 窗口有：2048×16 全宽或 4096×8 半宽 `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_get_cluster_lb_mode 前的注释）]`。
- 拼接配对：ESMART0 配 ESMART1、ESMART2 配 ESMART3、Cluster0 配 Cluster1、Cluster2 配 Cluster3，VP0 配 VP1
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 的 splice_win_id、rk3588_vop_video_ports 的 splice_vp_id）]`。
  拼接用于宽度超过 4096 的模式 `[推断]`。拼接使能在哪个寄存器未查到。
- 多区域：每个 ESMART 有 4 个区域，region1～3 的 `CTRL` 在块内 `+0x40`、`+0x70`、`+0xA0`
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data 前的注释）][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:408、:424、:435]`。
  开发板实测（Linux 会话）：ESMART3 这三处都是 0。
- 电源域：ESMART1、ESMART2、ESMART3 共用 `PD_ESMART`，ESMART0 没有电源域；Cluster0～3 各有一个，Cluster0 是父域
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_pd_data 前的注释）]`。
- `PD_ESMART` 的开关是 `SYS_PD_CTRL`（`0x034`）bit7 `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_esmart_pd_regs）；https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（VOP2_PD_ESMART）]`。
  开发板实测（Windows）：`0x034` 读 0，即开。

### Alpha

- Alpha 在混合器上编程，每个混合器四个寄存器：`src_color_ctrl`、`dst_color_ctrl`、`src_alpha_ctrl`、
  `dst_alpha_ctrl`。
- 基址在 `0x650`：`src_color_ctrl` = `0x650`、`dst_color_ctrl` = `0x654`、`src_alpha_ctrl` = `0x658`、
  `dst_alpha_ctrl` = `0x65C`，组内相差 4 字节，往后每 `0x10` 一组。RK3588 与 RK3568 用同一组基址
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_MIX0_SRC_COLOR_CTRL、MIX0_DST_COLOR_CTRL、MIX0_SRC_ALPHA_CTRL、MIX0_DST_ALPHA_CTRL）]`。
- 同一区里 `0x610`～`0x61C` 是 CLUSTER0 的混合级、`0x6C0`～`0x6CC` 是 HDR0，与普通图层无关
  `[网页: https://raw.githubusercontent.com/torvalds/linux/master/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h（RK3568_CLUSTER0_MIX_*、RK3568_HDR0_*）]`。RK3576 起改成按 VP 分开的 `RK3576_OVL_MIX*`
  `[网页: https://lists.freedesktop.org/archives/dri-devel/2025-January/484780.html（版本 ≤ RK3588 时仍用 RK3568_MIX0_*）]`。
- 四个寄存器的位域相同：bit0 `color_mode`、bit1 `alpha_mode`、`[3:2]` `blend_mode`、bit4 `alpha_cal_mode`、
  `[7:5]` `factor_mode`、bit8 `alpha_en`、bit9 `src_dst_swap`、`[15:10]` 保留、`[23:16]` 全局 Alpha
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（union vop2_alpha_ctrl 的位域注释）]`。
- `0x650`～`0x6BC` 是 7 个混合器（MIX0～MIX6），8 个槽共用，按槽号统一编号，不按 VP 各自从 0 起。EDK2 只定义 `MIX0` 一组，
  下一组寄存器是 `0x6C0` 的 HDR0，中间正好 7 组；`NrMixers` 是 7
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:157-164][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:382]`。
- 混合器号的算法：
  1. VP 的起始混合器号 = 编号更小的 VP 占用的槽数之和，也就是本 VP 的首槽号。port mux 是该 VP 的最后一个槽号，8 表示没有槽。
  2. 本 VP 内槽位 zpos（从 0 起）的层用混合器"起始号 + zpos − 1"；zpos 0 是本 VP 的最底层，不经混合器。
  3. 寄存器地址 = `0x650` + 混合器号 × `0x10`。槽里放着没有打开的窗口时仍然占一个槽。

  EDK2 按 VP 顺序连续填槽、port mux 写"累计层数 − 1"，`bg_ovl_dly` 按"7 − port mux"个混合器补
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:884-900、:927-949]`。
  Linux 驱动的起始号来自 `vop2_find_start_mixer_id_for_vp`，厂商分支的偏移写作 `(mixer_id + i - 1) * 0x10`
  `[网页: https://www.mail-archive.com/barebox@lists.infradead.org/msg50386.html（rockchip_drm_vop2.c 的 vop2_find_start_mixer_id_for_vp 与 vop2_setup_alpha）]`。
  本地没有 Linux 的 vop2 源码，上面的算法按 EDK2 与开发板转储定。本项目的混合器号计算见[图层池 › platform.md](../../display/mpo/layer-pool/platform.md#混合器)。
- 开发板实测：状态 A（`0x76543210` / `0xa5a47738`）下 VP0 没有槽，VP1 占槽 0～3，VP2 占槽 4～7，VP2 的起始号是 4。
  桌面 ESMART2（槽 6）用混合器 5（`0x6A0`），光标 ESMART3（槽 7）用混合器 6（`0x6B0`）。
- 混合器号只随 port mux 与层序变，不随别的 VP 开关窗口变。
- 写进待机的 VP 的混合器无法读回：开发板实测把第一个口的光标写进 `0x660`（VP1 的混合器 1）时 VP1 在待机，提交确认之后
  四个 Alpha 读回不符。混合器跟着所属 VP 的提交生效，这一条是推断 `[推断]`。
- 源格式含 Alpha（ARGB8888、ABGR8888）时用像素 Alpha；平面 Alpha 属性小于 `0xff` 时再乘全局 Alpha
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（is_alpha_support、vop2_parse_alpha）]`。
- 直通像素 Alpha、全局 Alpha `0xff` 时四组的值依次是 `0x00FF0124`、`0x00FF0060`、`0x00000024`、
  `0x00000074`；混合式是 `Cd = Cs + (1 − As) × Cd`
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_parse_alpha）]`。
  开发板实测（Armbian，值由 Linux 驱动写入）：`0x650`、`0x660`、`0x670` 三组同值。
- 这份转储与上面的算法相符：`OVL_PORT_SEL` = `0xE4E47531`，四个 VP 各占两个槽，起始号 0、2、4、6；VP0、VP1 各开一个 CLUSTER（zpos 0）
  与一个 ESMART 光标（zpos 1），光标用混合器 0（`0x650`）与 2（`0x670`），VP2、VP3 没有窗口，混合器 4、6 读 0。
  `0x660`（混合器 1）也是这四个值，它对应 VP1 的首槽，按当时的状态推不出，来由未确认。
- 开发板实测（Windows）：开机时 `0x660`～`0x66C` 读 0；`0x6A0`、`0x6B0` 没有读取。
- 展开一例：`0x00FF0124` = 全局 Alpha `0xFF` + `alpha_en` 1 + `factor_mode` 1（源因子取 1）
  + `blend_mode` 1（按像素混合）。

### 位置、尺寸与缩放

- 层位置在 `DSP_ST`：x 在 `[15:0]`、y 在 `[31:16]`，单位是该 VP 有效区内的像素
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_win_atomic_update 的 dsp_st）]`。
- 源尺寸在 `ACT_INFO`（`(高-1) << 16 | (宽-1)`），目标尺寸在 `DSP_INFO`，同一口径。
- 行距在 `VIR`，单位是 32 位字，即行距 ÷ 4
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（VOP_WIN_SET(..., yrgb_vir, DIV_ROUND_UP(fb->pitches[0], 4))）]`。
- 尺寸下限是源与目标都 4×4，上限是 SoC 的 `max_input`：RK3588 是 4096×4320（输出同样 4096×4320）
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check）；https://www.mail-archive.com/barebox@lists.infradead.org/msg50386.html（rockchip_vop2_reg.c 的 rk3588_vop：max_input = {4096, 4320}）]`。
- 缩放倍率限在 1/8 到 8 之间；每个窗口另有 8 倍放大与 8 倍缩小的上限
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check：min_scale = FRAC_16_16(1, 8)、max_scale = FRAC_16_16(8, 1)）；https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（RK3588 各窗口 max_upscale_factor = max_downscale_factor = 8）]`。
- `DSP_ST` 不装负坐标。x 或 y 小于 0 时由裁剪解决：Linux 调 `drm_atomic_helper_check_plane_state`
  把目标矩形裁到 CRTC 有效区，再把源矩形的起点前移、宽高缩小（`src->x1`、`src->y1` 增加），
  之后写的是裁剪后必然非负的 `dest->y1 << 16 | (dest->x1 & 0xffff)`
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check 的 drm_atomic_helper_check_plane_state(pstate, cstate, min_scale, max_scale, true, true)，注释 "Co-ordinates have now been clipped"；vop2_plane_atomic_update 的注释写明裁剪由该 helper 的 drm_rect_clip_scaled 完成，并 WARN 目标越界）]`。
- 裁剪会同时改动扫描地址：`YRGB_MST` = 缓冲基址 + 裁剪后的 `src->x1` × 每像素字节 + `src->y1` × 行距，
  `ACT_INFO` 用裁剪后的源宽高
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_update：offset = (src->x1 >> 16) * cpp + (src->y1 >> 16) * pitch）]`。
  因此贴边时是"少扫描一部分源"，不是把整张图挪到屏幕外。
- 光标窗口同样经过 `vop2_setup_scale`，硬件可以缩放光标
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_win_atomic_update 调 vop2_setup_scale）]`。
  Esmart 类窗口降采样时源宽不能是奇数（`Esmart windows cannot downscale odd-width source regions`）
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check）]`。
- 1:1 的写法：`SCL_FACTOR` 写 0、`SCL_CTRL` 写 `0x44`（模式不缩放、滤波降采样双线性）。

窗口的缩放能力（按窗口类别）：

| 窗口类别 | 放大上限 | 缩小上限 | 源宽上限 | 滤波 | 竖向 2 倍及以上的缩小 | 缩放寄存器（块内偏移） |
|---|---|---|---|---|---|---|
| Esmart（ESMART0～3） | 8 倍 | 8 倍 | 4096 | 横向放大双三次，竖向放大双线性，缩小双线性 | `REGION0_CTRL` bit8 隔 1 行取，bit9 隔 3 行取 | `SCL_FACTOR_YRGB`（`+0x34`）；`SCL_CTRL`（`+0x30`）：`[1:0]` 横向模式，`[3:2]` 横向滤波，`[5:4]` 竖向模式，`[7:6]` 竖向滤波；`[17:16]` 与 `[19:18]` 是横向与竖向的双三次系数 |
| Cluster（CLUSTER0～3 的 win0） | 4 倍 | 4 倍 | 4096 | 横向放大双三次（硬件固定，系数由 `WIN_CTRL1` `[3:2]` 选），竖向与缩小双线性 | `WIN_CTRL1` bit28 隔 1 行取，bit29 隔 3 行取 | `SCL_FACTOR_YRGB`（`+0x30`）；`WIN_CTRL1`（`+0x04`）：`[13:12]` 横向模式，`[15:14]` 竖向模式，`[3:2]` 横向放大的双三次系数，bit28/bit29 隔行取 |

`[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3588_vop_win_data、rk3568_esmart_win_scl、rk3568_cluster0_win_scl、rk3588_cluster2_win_scl）][网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop.h（enum scale_mode、VOP2_SCALE_UP_*、VOP2_SCALE_DOWN_*）]`

- 模式取值：0 不缩放，1 放大，2 缩小。放大的滤波：0 最近邻，1 双线性，2 双三次。缩小的滤波：0 最近邻，1 双线性，2 平均。
- 双三次系数的四档由系数位选：0 PRECISE、1 SPLINE、2 CATROM、3 MITCHELL。本驱动的叠加窗口与桌面窗口都写 0（PRECISE）
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15257-15275（Esmart 的 `[17:16]`、`[19:18]`）、:13760-13770（Cluster 的 `[3:2]`）]；
  厂商内核每次也写 `bic_coe_sel = 0` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3759]。
- `SCL_FACTOR_YRGB` 的 `[15:0]` 是横向因子，`[31:16]` 是竖向因子，相等的轴写 0。
- 因子照 `vop2_scale_factor` 的算式：放大 `((源 − 1) << 16) / (目标 − 1)`（16 位小数），双线性缩小
  `((源 − 1) << 12) / (目标 − 1)`（12 位小数）；按式求得初值后逐次减 1，直到「因子 × (目标 − 1)」右移 16 位
  （缩小为 12 位）小于「源 − 1」
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_scale_factor）]`。
  算例：1920×1080 放大到 3840×2160，横向因子 `0x7FF7`，竖向因子 `0x7FF0`，`SCL_FACTOR_YRGB` = `0x7FF07FF7`；
  3840 横向缩小到 1920，因子 `0x2002`。
- 源只有 1 像素的轴因子写 0：「源 − 1」为 0，每个目标像素都取这一个源像素。主线的 `vop2_scale_factor` 对源小于 2
  直接回 0 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:533-534]；厂商内核的同名函数没有这一支，
  校准判据「… < 0」恒不成立，32 位的因子从 0 逐次减 1 回绕，截成 16 位得 `0xFF9C`
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3457-3492]。本驱动的因子函数按主线写 0。
  1×2 拉伸到 8×8：横向因子 0，竖向因子 `0x2492`，`SCL_FACTOR_YRGB` = `0x24920000`。
- 竖向源高不小于目标高的 2 倍时，先隔 1 行取；不小于 4 倍时隔 3 行取。因子与竖向模式按取行之后的源高计算，
  `ACT_INFO` 仍是完整的源高。3840×2160 缩小到 1920×1080 时，竖向隔 1 行取，之后竖向不再缩放
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_scale 的 ygt2/ygt4）]`。
- Esmart 窗口横向缩小时，源宽与目标宽都要是偶数；Cluster 窗口没有这条要求

### 提交与地址

- 窗口的写由本口的 `CFG_DONE` 位提交（第一个口 `0x00048004` = 使能位 bit15 + `BIT(2)` + `BIT(2) << 16`）。
- 地址约束：非 0、页对齐、末字节不超过 4 GiB。
- Linux 把光标平面的更新当作 legacy 光标提交，并在一帧经过 15/16 时把它推迟到下一帧，避免部分寄存器跨 VSYNC 生效
  `[网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_crtc_atomic_begin 的 legacy_cursor_update 分支）]`。

## 同步极性

- 两个口的行场极性都在 `VO1_CON0`（`VO1_GRF` 页，物理 `0xFD5A8000`）：hdmi0（第一个口）在 `[6:5]`，hdmi1（第二个口）在
  `[8:7]`，hiword 写只动本口的两位 `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1716-1719、1729-1732；
  ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6862-6863]`。
- 字段内低位是行同步、高位是场同步，负极性时置位：1080p60 是行场双正，写 0
  `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1678-1686（rk3588_get_hdmi_pol）]`。
- RK3588 的 `DSP_IF_POL` 里没有 hdmi 的极性字段：厂商 `rk3588_vop_ctrl` 只定义了 `rgb_pin_pol` 与 `dp0/dp1_pin_pol`
  `[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6929-6932]`。

## 共享寄存器里的 hdmi1 字段

`CRU`、`VOP_GRF`、`VO1_GRF` 与 VOP2 的接口寄存器是两个口共用的，改写时只能动本口的那几位。GRF 与 CRU 用
hiword 写（`(mask << 16) | (val & mask)`），VOP2 里的接口寄存器读改写。hdmi0 的对应字段：`VOP_CON2` bit1、`VO1_CON0`
`[6:5]`、`DSP_IF_EN` bit3 与 `[17:16]`、`DSP_IF_CTRL` `[18:16]`
`[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:685-704]`。

| 寄存器 | 物理页与偏移 | hdmi1 的字段 | 写入值 |
|---|---|---|---|
| `CLKSEL_CON112` | CRU `0xFD7C0000` + `0x4C0` | `[10:9]` = DCLK_VOP1 的时钟源 | `2` = `clk_hdmiphy_pixel1`（PHY1 的像素时钟） |
| `VOP_CON2` | `VOP_GRF` `0xFD5A4000` + `0x08` | bit4 = `HDMITX1_ENABLE` | `1` = 打开 hdmi1 的接口 |
| `VO1_CON0` | `VO1_GRF` `0xFD5A8000` + `0x00` | `[8:7]` = 同步极性 | 见上一节 |
| `DSP_IF_EN` | VOP2 `0x028` | bit5 = `hdmi1_en`、`[19:18]` = 由哪个 VP 驱动 | `1` 与 `1`（VP1） |
| `DSP_IF_CTRL` | VOP2 `0x02C` | `[23:20]` = hdmi1 的 dclk / pixclk 分频 | `0x6`（dclk 2、pixclk 1） |
| `OVL_PORT_SEL` | VOP2 `0x608` | 每个 VP 的 port mux，每 VP 4 位 | 只读，见"背景延迟与混合槽" |

- `CLKSEL_CON112` 的 mux 值 2 出自 Linux `clk-rk3588.c` 的 `DCLK_VOP1` 表 `[参考: linux/soc/clk-rk3588.c:505-507、:2108-2118]`。
- `DSP_IF_EN` 的 `[19:18]` = 2 表示同一个口改由 VP2 驱动（复制模式要用）
  `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:44、:51][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:1400、:1491]`。
- `DSP_IF_CTRL` 的 `[23:20]` 里哪两位是 dclk、哪两位是 pixclk 按写入值 `0x00600000` 反推，
  位序未上板核对 `[推断]`。
- PHY 的复位、锁相环档位与算式不在本文件，见 [HDMI PHY 与锁相环 › platform.md](../../display/hdmi/phy-pll/platform.md)。
  第一个口要恢复的锁相环偏移与掩码见本文件下一节。

## 端口 0 的窗口、复位与 HPD

端口 0（丝印 HDMI 1）的多数项有 EDK2 与 Linux 设备树两处同值。

| 项 | 取值 | 依据 |
|---|---|---|
| 视频端口与图层 | VP2、ESMART2；提交值 `0x00048004`（见[主窗与口的对应关系](#主窗与口的对应关系)） | — |
| HDMI0 控制器 | `0xFDE80000`，一页 `0x1000` | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:1096][参考: linux/dts/rk3588-base.dtsi:1868-1870]` |
| PHY0 本体 | `0xFED60000`，64 KiB（`RKG_DISP_PHY_WIN_LEN`） | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:901][参考: linux/dts/rk3588-base.dtsi:3381-3383]` |
| VO GRF 页 | `VO1_GRF` `0xFD5A8000`。两个口的 HDMI 字段都在这一页：hdmi0 在 `CON3`（`+0x0C`）、hdmi1 在 `CON6`（`+0x18`） | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:143、:761][参考: linux/dts/rk3588-base.dtsi:608-610]` |
| HDPTXPHY0 GRF | `0xFD5E0000`，一页 `0x1000` | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:904][参考: linux/dts/rk3588-base.dtsi:724-726]` |
| PHY0 的三个软复位 | `PMU1CRU` `SOFTRST_CON03`（`+0xA0C`）：init bit11、cmn bit12、lane bit13 | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:825、:849、:860、:1268][参考: linux/dts/rk3588-base.dtsi:3388-3393]` |
| HPD 电平 | `SYS_GRF` `+0x384` 的 bit16（hdmi1 是同寄存器的 bit24） | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:36-47、:185-191]` |

- 两个口的控制器与 PHY 布局相同，寄存器偏移两个口通用。
- 两个口的复位位不在同一处：第二个口是 `SOFTRST_CON03` bit15 加 `SOFTRST_CON04` bit0/bit1，端口 0 的三个位都在
  `SOFTRST_CON03`。
- 端口 0 的三个复位分两笔写同一个偏移：步骤 2 先写 `0x800`、再写 `0x3000`，合起来是 `0x3800`；init 与 cmn 两笔也各写 `+0xA0C`。`SOFTRST_CON04` 一位都不改。
- 每口的 HPD 电平位是一张按端口取值的常量表，DDC 每读一个字节前查它一次。
- 第一个口只访问第二个口访问过的偏移。读了会让总线停止响应的偏移与判据见[第一个口的模式切换 › design.md](../../display/hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)。
- 访问控制器 `0xB0` 以上的偏移之前先读 `CMU_STATUS`（`0xB0`，它本身可读）。三路时钟任一路关着时不读不写
  `0xB0` 以上的偏移；读改写会蓝屏 `0x124`（参数 1 = `0x12`），开发板实测。`CMU_STATUS` 的位定义见
  [HDMI 控制器 › platform.md](../../display/hdmi/controller/platform.md)。
- 快照与写回用只读、读写两种映射，读法与越界处理见[第一个口的模式切换 › design.md](../../display/hdmi/port0-mode-switch/design.md)。

## 端口 0 的 TX_ON 引脚

第一个口的 TX_ON 是 `GPIO4_PB1`（GPIO4 的 bit9，PB1 = 8 + 1）。

| 项 | 取值 | 依据 |
|---|---|---|
| Linux 设备树 | hdmi0 节点 `frl-enable-gpios = <&gpio4 RK_PB1 GPIO_ACTIVE_LOW>`；pinctrl `hdmi0_tx_on_h` = `<4 RK_PB1 RK_FUNC_GPIO &pcfg_pull_none>`。Linux 里不叫 TX_ON | `[参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:186、:515-517]` |
| 原理图 | 第 14 页 `GPIO4_B1_d` 的网络名 `HDMI0_TX_ON_H` | 原理图第 14 页 |
| GPIO4 基址 | `0xFEC50000`；`SWPORT_DR_L` `+0x00`、`SWPORT_DDR_L` `+0x08`、`EXT_PORT` `+0x70`（只读电平） | — |
| GPIO4 的时钟门 | CRU `0xFD7C0000` 的 `GATE_CON17`（`+0x844`）bit4 = `PCLK_GPIO4`，0 = 门开。读 GPIO4 之前先看它 | — |
| 归属 | GPIO4 整组是 ACPI 设备 `GPI4`，由 Windows 的 GPIO 驱动持有 | `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Gpio.asl:118-127]` |
| 电平的含义 | 物理高 = 普通 HDMI（TMDS）模式。Linux 开机时写逻辑 0，即物理高（上一行的 `GPIO_ACTIVE_LOW`） | `[推断]` |

开发板读数（固件开机后、驱动未访问）：

| 寄存器 | 值 | bit9 |
|---|---|---|
| `GATE_CON17` | `0x00000000` | bit4 = 0，门开 |
| `SWPORT_DR_L` | `0x00004124` | 0 |
| `SWPORT_DDR_L` | `0x00004124` | 0，方向输入 |
| `EXT_PORT` | `0x3f73df24` | 1，电平高 |

- 固件没有访问这根脚，读出来已是高电平。本项目的模式都在 TMDS 范围内（像素时钟上限 600 MHz，见"TMDS 码率与档位上限"），换模式不用改它。
  本模块只读核对、不写这根脚，见[HDMI 控制器 › design.md › 引脚通路与 TX_ON](../../display/hdmi/controller/design.md)。
- 驱动怎么核对这根脚见 [HDMI 控制器 › design.md › 数据结构与归属](../../display/hdmi/controller/design.md#数据结构与归属)。

## 第一个口点亮与写回用的寄存器字段

第一个口点亮与整组写回涉及的寄存器字段分五块：PHY0 锁相环 12 项、VOP2 接口位 2 项、VP2 16 项、HDMI0 11 项、窗口块 43 项，
本节列出其中 15 项（ESMART2 9、光标 6），CLUSTER2/3 与混合器 4/5 另 28 项，共 84 项；项表、写回顺序与跳过原因见
[第一个口的模式切换 › reference.md](../../display/hdmi/port0-mode-switch/reference.md)。

- 掩码 `0xFFFFFFFF` 表示整字读写。其余掩码表示只改这几个位，同一寄存器里别的字段保持现值。
- 序号是块内序号，也是点亮时写这些寄存器的顺序。
- 写回的先后、分组与提交点见[第一个口的模式切换 › design.md](../../display/hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-TAB%20项表与写回顺序)。

PHY0 锁相环，12 项：

| 序号 | 偏移 | 掩码 | 字段 |
|---|---|---|---|
| 0 | `0x144` | `0xFFFFFFFF` | Mdiv |
| 1 | `0x154` | `0xFFFFFFFF` | MdivAfc |
| 2 | `0x164` | `0xFFFFFFFF` | Pdiv 与 Refdiv |
| 3 | `0x168` | `0xFFFFFFFF` | Sdiv |
| 4 | `0x178` | `0x0000004F` | SDM_EN bit6 与 `[3:0]` 小数分频 |
| 5 | `0x190` | `0x00000008` | SDM_NUM_SIGN bit3 |
| 6 | `0x194` | `0xFFFFFFFF` | SdmNum |
| 7 | `0x180` | `0xFFFFFFFF` | SdmDeno（分子先于分母写） |
| 8 | `0x1A4` | `0x00000007` | SDC_N `[2:0]` |
| 9 | `0x1B0` | `0xFFFFFFFF` | SdcNum |
| 10 | `0x1C0` | `0xFFFFFFFF` | SdcDeno |
| 11 | `0x218` | `0x000000FF` | PLL_PCG 的 POSTDIV `[7:4]`、CLK_SEL `[3:1]`、CLK_EN bit0 |

`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:1158-1234]`

其中四项是读改写：`0x178`、`0x190`、`0x1A4`、`0x218`。其余八项整字写。

VOP2 接口位，2 项。先写 `DSP_IF_CTRL`，再写 `DSP_IF_EN`：

| 序号 | 偏移 | 掩码 | 字段 |
|---|---|---|---|
| 0 | `0x02C` | `0x000F0000` | `DSP_IF_CTRL` 的 `[19:16]`：hdmi0 的 dclk 与 pixclk 分频 |
| 1 | `0x028` | `0x00030008` | `DSP_IF_EN` 的 bit3 = `hdmi0_en`、`[17:16]` = hdmi0 的 VP mux |

`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:33、:50、:91-94]`

- `DSP_IF_EN` 里 hdmi1 的字段在 bit5 与 `[19:18]`，见"共享寄存器里的 hdmi1 字段"。两个口各占各的位。

VP2，16 项。前 12 项是时序、背景与后处理，后 4 项是层序与背景延迟：

| 序号 | 偏移 | 掩码 | 字段 |
|---|---|---|---|
| 0 | `0x0E00` | `0xFFFFFFFF` | `DSP_CTRL`（含 standby bit31） |
| 1 | `0x0E0C` | `0xFFFFFFFF` | `DSP_CLK_CTRL` |
| 2 | `0x0E2C` | `0xFFFFFFFF` | `DSP_BG` |
| 3 | `0x0E30` | `0xFFFFFFFF` | `PRE_SCAN_HTIMING` |
| 4 | `0x0E34` | `0xFFFFFFFF` | `POST_DSP_HACT_INFO` |
| 5 | `0x0E38` | `0xFFFFFFFF` | `POST_DSP_VACT_INFO` |
| 6 | `0x0E3C` | `0xFFFFFFFF` | `POST_SCL_FACTOR_YRGB` |
| 7 | `0x0E40` | `0xFFFFFFFF` | `POST_SCL_CTRL` |
| 8 | `0x0E48` | `0xFFFFFFFF` | `DSP_HTOTAL_HS_END` |
| 9 | `0x0E4C` | `0xFFFFFFFF` | `DSP_HACT_ST_END` |
| 10 | `0x0E50` | `0xFFFFFFFF` | `DSP_VTOTAL_VS_END` |
| 11 | `0x0E54` | `0xFFFFFFFF` | `DSP_VACT_ST_END` |
| 12 | `0x0078` | `0x00001FFF` | `LINE_FLAG` 的 `[12:0]` 比较值 |
| 13 | `0x0604` | `0xFFFF0000` | `OVL_LAYER_SEL` 的混合槽 4～7 |
| 14 | `0x0608` | `0xF0000F00` | `OVL_PORT_SEL` 的 `[11:8]` = VP2 的 port mux、`[31:28]` = ESMART2 与 ESMART3 的归属字段 |
| 15 | `0x06E8` | `0xFF000000` | `BG_MIX_CTRL` 的 `[31:24]` = `bg_dly` |

`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:49-57、:256-259、:400-404]`

- VP2 的块基址 = `0x0C00` + 2 × `0x100` = `0x0E00`。
- `LINE_FLAG` 与 `BG_MIX_CTRL` 不按 VP 块基址排，每 VP 各差 4 字节：VP2 是 `0x78` 与 `0x6E8`。
- `OVL_LAYER_SEL` 与 `OVL_PORT_SEL` 是两个口共用的寄存器，这里只覆盖第一个口的那几个字段。
- 前 12 项与 `BG_MIX_CTRL`、`OVL_LAYER_SEL`、`OVL_PORT_SEL` 都是影子寄存器，由一笔 `CFG_DONE` 一起提交。

HDMI0 控制器，11 项：

| 序号 | 偏移 | 掩码 | 字段 |
|---|---|---|---|
| 0 | `0x864` | `0x00000300` | `FRAME_COMPOSER_CONFIG9` 的 `KEEPOUT_REKEY_CFG` `[9:8]` |
| 1 | `0x8E0` | `0x00000001` | `HDCP2LOGIC_CONFIG0` 的 `HDCP2_BYPASS` bit0 |
| 2 | `0x968` | `0x00000010` | `LINK_CONFIG0` 的 `OPMODE_DVI` bit4 |
| 3 | `0xA9C` | `0x00001000` | `PKTSCHED_PKT_CONFIG1` 的 `AVI_FIELDRATE` bit12 |
| 4 | `0xAA8` | `0x00003008` | `PKTSCHED_PKT_EN` 的 AVI bit13、VSI bit12、GCP bit3 |
| 5 | `0xAAC` | `0xFFFFFFFF` | `PKTSCHED_PKT_CONTROL0`（写 2 = 清 avmute） |
| 6 | `0xBE0` | `0xFFFFFFFF` | `PKT_AVI_CONTENTS0` |
| 7 | `0xBE4` | `0xFFFFFFFF` | `PKT_AVI_CONTENTS1` |
| 8 | `0xBE8` | `0xFFFFFFFF` | `PKT_AVI_CONTENTS2` |
| 9 | `0xBEC` | `0xFFFFFFFF` | `PKT_AVI_CONTENTS3` |
| 10 | `0xBF0` | `0xFFFFFFFF` | `PKT_AVI_CONTENTS4` |

`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/DwHdmiQpLib.h:43-58]`

- 前六项只改掩码列出的字段，AVI 的五个字整字写回。
- 每项的含义与点亮时的写法见 [HDMI 控制器 › platform.md](../../display/hdmi/controller/platform.md)。

窗口块 43 项，本节列出其中 15 项（ESMART2 9、光标 6），CLUSTER2/3 与混合器 4/5 另 28 项。前 9 项是 ESMART2（块基址 `0x1C00`）换模式时改写的窗口几何，后 6 项是硬件光标改到的寄存器：

| 序号 | 偏移 | 掩码 | 字段 |
|---|---|---|---|
| 0 | `0x1C34` | `0xFFFFFFFF` | ESMART2 `SCL_FACTOR_YRGB` |
| 1 | `0x1C30` | `0x000000FF` | ESMART2 `SCL_CTRL` 的 `[7:0]` |
| 2 | `0x1C04` | `0x80000000` | ESMART2 `CTRL1` 的 YMIRROR bit31 |
| 3 | `0x1C10` | `0x0000033F` | ESMART2 `REGION0_CTRL` 的格式与 `WIN_EN` |
| 4 | `0x1C1C` | `0xFFFFFFFF` | ESMART2 `REGION0_VIR` |
| 5 | `0x1C20` | `0xFFFFFFFF` | ESMART2 `REGION0_ACT_INFO` |
| 6 | `0x1C24` | `0xFFFFFFFF` | ESMART2 `REGION0_DSP_INFO` |
| 7 | `0x1C28` | `0xFFFFFFFF` | ESMART2 `REGION0_DSP_ST` |
| 8 | `0x1C00` | `0x0000000E` | ESMART2 `CTRL0` 的 `[3:1]` |
| 9 | `0x06B0` | `0xFFFFFFFF` | 混合器 6 的 `src_color_ctrl` |
| 10 | `0x06B4` | `0xFFFFFFFF` | 混合器 6 的 `dst_color_ctrl` |
| 11 | `0x06B8` | `0xFFFFFFFF` | 混合器 6 的 `src_alpha_ctrl` |
| 12 | `0x06BC` | `0xFFFFFFFF` | 混合器 6 的 `dst_alpha_ctrl` |
| 13 | `0x1E10` | `0x0000033F` | ESMART3 `REGION0_CTRL` 的格式与 `WIN_EN` |
| 14 | `0x1E00` | `0x0000000E` | ESMART3 `CTRL0` 的 `[3:1]` |

- ESMART2 的扫描地址 `YRGB_MST`（`0x1C14`）不在表里：写回时一律写成固件帧缓冲。
- ESMART3 的其余窗口寄存器不在表里：`WIN_EN` 为 0 后它们不参与合成。
- 窗口块的寄存器都是影子寄存器，与接口位、VP2 两块由同一笔 `CFG_DONE` 提交。

## 第二个口的上电前提

点亮第二个口之前要核对的只读前提：电源域、hdmi1 与 PHY1 的时钟门、HPD 电平。这些块不属 VOP2 主窗，也不属
HDMI 控制器或 PHY 本体，必须由固件或别的驱动预先满足。PHY1 的三个软复位由点亮序列自己置位与放开，见
[HDMI PHY 与锁相环 › platform.md](../../display/hdmi/phy-pll/platform.md#PMU1CRU%20的%20PHY%20软复位)。

CRU（`0xFD7C0000`）的门寄存器：`GATE_CON(n)` = `0x800` + 4 × n；GFLAGS 语义下 bit = 0 门开、1 门关。

| 寄存器 | 偏移 | 位 | 含义 |
|---|---|---|---|
| `GATE_CON59` | `+0x8EC` | 2 / 4 / 9 | `HCLK_VO1_ROOT` / `PCLK_VO1_ROOT` / `HCLK_VO1`（VO1 行） |
| `GATE_CON59` | `+0x8EC` | 12 | `PCLK_VO1GRF`（VO1_GRF 守卫） |
| `GATE_CON61` | `+0x8F4` | 2 / 7 | `PCLK_HDMITX1` / `CLK_HDMITX1_REF` |
| `GATE_CON72` | `+0x920` | 6 | `PCLK_HDPTX1` |
| `GATE_CON73` | `+0x924` | 13 | `CLK_HDMIHDP1` |

电源域与 HPD：

| 块 | 基址 | 寄存器 | 位 | 含义 |
|---|---|---|---|---|
| PMU1 | `0xFD8D8000` | `+0x150` | 3 | `PD_VO1` 请求位，0 = 请求开 |
| PMU1 | `0xFD8D8000` | `+0x290` | 18 | `PD_VO1` 上电完成位，1 = 已完成 |
| PMU1CRU | `0xFD7F0000` | `+0x814` | 5 | `PCLK_GPIO0`，0 = 门开 |
| SYS_GRF | `0xFD58C000` | `+0x384` | 24 | HDMI1 的 HPD 电平 |

VOP2 侧另有两处接口位属"固件在不在用 hdmi1"与 ESMART 电源域。`DSP_IF_EN` 的 bit5 是 `hdmi1_en`
（0 = 固件没有使用），字段见[视频端口与图层 › platform.md](../../display/hdmi/vp-layers/platform.md)；
`SYS_STATUS0` 的 bit15 是 ESMART 的 PD 状态（0 = 已上电），核对见
[视频端口与图层 › design.md](../../display/hdmi/vp-layers/design.md#DSP-HDMI-VP-BIND%20图层绑定执行)。

## TMDS 码率与档位上限

- TMDS 码率 = 像素时钟 × 10（8bpc）`[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:968]`。
- HDMI PHY 的锁相环按码率选档。EDK2 的表有 20 档，最低 251 750 kHz、最高 5 940 000 kHz `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:662-705]`；Linux 的表多 461.10125 MHz 与 50.25 MHz 两档 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:455-480]`。
- 驱动用 EDK2 的 20 档加 461.10125 MHz 一档：像素时钟上限 600 MHz，即码率 6 000 000 kHz。这个数是 HDMI 2.0 的 TMDS 字符率上限，也是 VP1 与 VP2 的点时钟上限，与视频端口一侧对得上 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:190-201]`。
  超过上限的模式驱动不报也不写 PHY，见[HDMI PHY 与锁相环 › platform.md](../../display/hdmi/phy-pll/platform.md#锁相环参数)。
- 报告给系统的模式表还要按每台显示器的链路上限再收一次：显示器没有 HDMI 论坛能力块时按 340 MHz，有则按它声明的字符率。600 MHz 是本模块的上限，不是每台显示器都能收到，见 [EDID 读取与解析 › 参考](../../display/monitors/edid/reference.md)。
- 字符率高于 600 MHz 的模式（4K@120 与 8K）属 HDMI 2.1 FRL 的速率，本项目不实施，一律不报告，也不写 PHY；见 [HDMI 的 FRL](../../display/hdmi/frl/README.md)。
- 字符率高于 340 MHz 时，PHY 的 lane 使用 1/40 时钟档（LNTOP `0x804`～`0x814` = `00 00 0f ff ff`），其余使用 1/10 档；这一档与开扰码用同一个门槛。EDK2 的 lane 分支条件是码率不低于 3 400 000 kHz `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:1301-1326]`。
- 这 21 档的数值、表外的算法与高码率档的字段见 [HDMI PHY 与锁相环](../../display/hdmi/phy-pll/platform.md)。

## 地址约束

- MST 是 32 位寄存器；`vop_mmu` 打开分页时装进光圈段的 IOVA，未启用分页时装 4 GiB 以下的物理地址。
- 地址必须是页首，且不能为 0。
- 整面的末字节也必须落在 4 GiB 以下。
- VOP2 有自己的 IOMMU `vop_mmu`（`iommu@fdd97e00`，`0xFDD97E00`）`[参考: linux/dts/rk3588-base.dtsi:1652、:1690-1699]`。启用它之后 VOP2 按 IOVA 扫描，缓冲由驱动散页映射进光圈段；不启用时直接按物理地址扫描，缓冲必须物理连续 `[推断]`。

## 写与读的语义

- 写 MST 后必须写 `CFG_DONE` 才提交；先提交后改 MST 不生效。
- 写后立刻读回可能仍是旧值：影子寄存器要在本口的提交位被取走后更新。
- 读 MST 得到的是已生效的扫描地址，可以在中断里读。

## 开发板实测值

| 项目 | 值 | 依据 |
|---|---|---|
| 冷启动读到的第一个口 MST | `0x00000000E76E0000` | 开发板实测 |
| 归档的 HDMI 显示驱动运行时读到的 MST | `0x00000000EE6F7000` | 开发板实测 |
| VP2 时序读回 | `0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461` | 开发板实测 |
| VP2 `DSP_CTRL` 读回 | `0x0000000F`（standby 0、非隔行、`OUT_MODE` = 0xF） | 开发板实测 |
| 时序换算结果 | 总 2200×1125、有效 1920×1080、60 Hz、行频 67 500 Hz、像素时钟 148.5 MHz、逐行 | 开发板实测 |

- 退役前换到段 2 的块时写 `0xDEC20000`，轮询 3 次、22 ms，读回一致，`cfg_done` 读回 `0x00008000`；段 2 已删除，这组读数不再适用。

- 开发板实测：固件为第一个口设的就是 1080p60。
- 开发板实测：`DSP_CTRL` 的 `OUT_MODE` 读回 0xF，standby 为 0 表示第一个口在出图。

## 术语

| 术语 | 定义 |
|---|---|
| VOP2 | RK3588 的显示控制器，负责图层合成与视频端口输出 |
| VP | 视频端口。时序、待机与中断按 VP 分组 |
| ESMART | VOP2 的图层窗口类型。每个窗口有独立的控制与扫描地址寄存器 |
| MST | `REGION0_YRGB_MST`，图层的扫描起始物理地址 |
| `CFG_DONE` | 提交寄存器。写本口的端口位后，影子寄存器在该位被取走时生效 |
| 影子寄存器 | 写入后不立即生效的寄存器。本口的提交位被取走后才更新 |
| 混合槽 | 叠加模块的一个合成级。`OVL_LAYER_SEL` 里每 4 位一个槽，槽号小的在下 |
| port mux | 每个 VP 占用的最后一号混合槽，记在 `OVL_PORT_SEL` 的 4 位一组里。8 表示该 VP 没有层 |
| WinOffset | 窗口寄存器块的偏移。VOP2 基址 + WinOffset + 块内偏移 = 该窗口的寄存器 |
| LayerSelWinID | 窗口在 `OVL_LAYER_SEL` 里的编号。ESMART0 是 2 |
| WinSelPortOffset | 窗口在 `OVL_PORT_SEL` 里的归属字段序号，字段 = bit `16 + 2 × 序号`，共 2 位 |
| AXI 读通道号 | 窗口发 AXI 读请求时携带的编号，读回的数据按它分配给窗口。每个 ESMART 有 YRGB、UV 两个，在 `CTRL1` 里 |
