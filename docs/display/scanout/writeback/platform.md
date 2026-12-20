# 画面回读的外部规则

本文件写 VOP2 写回通道的寄存器、厂商内核的取帧次序与 x 缩放位的两种写法。本模块自己的做法写在 [design.md](design.md)。

## 寄存器

四个写回寄存器都在 SYS_CTRL 块，偏移取自厂商的寄存器表。

| 寄存器 | 偏移 | 位 | 内容 |
|---|---|---|---|
| `WB_CTRL0` | 0x040 | bit0 | `wb_en`：0 关闭、1 使能 |
| | | `[3:1]` | `wb_fmt`：0 = ARGB888、1 = RGB888、2 = RGB565、4 = YCbCr420 |
| | | bit4 | `wb_dither_en`，只在 RGB565 时有效 |
| | | bit5 | `wb_rgb2yuv_en` |
| | | bit7 | `wb_xpsd_bil_en`，极性见下一节 |
| | | bit8 | `wb_ythrow_en`：0 不丢行、1 丢行 |
| | | bit9 | `wb_ythrow_mode`：0 丢奇数行、1 丢偶数行 |
| | | `[22:19]` | `wb_yrgb_id`，复位值 0xD |
| | | `[30:27]` | `wb_uv_id`，复位值 0xE |
| `WB_XSPD_FACTOR` | 0x044 | `[29:16]` | `wb_xpsd_bil_factor`，TRM 原文 `Factor = (src_width / dst_width) * 2^12` |
| | | `[9:0]` | `fifo_thold`，TRM 原文 `wb_width * fmt_byte / 16`；ARGB888 的 `fmt_byte` 是 4 |
| `WB_YRGB_MST` | 0x048 | `[31:0]` | YRGB 的起始地址 |
| `WB_CBR_MST` | 0x04C | `[31:0]` | CbCr 的起始地址；复位值 0。按 TRM，ARGB888 不用它 |

`WB_CTRL0` 的复位值是 0x70680000，只有两个 AXI id。厂商内核开机准备时再写一次 `axi_yrgb_id` = 0xD、`axi_uv_id` = 0xE。

厂商内核每次提交都写 `uv_mst`，RGB 格式时写的是 0（`uv_addr` 只在 YUV 帧缓冲时赋值）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4595-4602、4795-4796]。开发板实测：开机后第一次写回（VP2、ARGB888、半宽校准，叠加层上有 NV12）都在取缓冲后 10～15 ms 报 `vopmmu: grp0 fault … last iova 0x00000000 (write access)`，随后本口新置 `POST_BUF_EMPTY`。同一次开机里后面的写回没有页错误。同一块板的 4K 写回（ARGB888、缩放、丢行）还见过 UV FIFO 满（系统中断 0 的 bit3）。这两条读数说明，ARGB888 下 CbCr 通道并不总是闲着，或者地址与使能同一帧装填时第一帧用了旧地址；板上分不开是哪一种 [推断]。本驱动因此每次把 `WB_CBR_MST` 指到取帧缓冲的最后 23 页，并且让地址先于使能一个帧开始生效。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5791-5924（四个寄存器的位表与复位值）、:2183-2197（偏移与复位值）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h:1081-1090（偏移宏）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1158-1180（RK3568 的写回位表，RK3588 复用这一份）、:7518（RK3588 指向这份数据）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5512-5516（开机准备写两个 AXI id）]

### 写回选哪个视频端口

`LUT_PORT_SEL`（0x058）的 `[9:8]` 是 `wb_port_sel`：0 = VP0、1 = VP1、2 = VP2、3 = VP3。同一寄存器的 bit31 是第一个口 VP2 的像素时钟源（随 VP2 的 `reg_done` 在下一帧生效）、bit30 是 VP0 的、`[13:12]` 是 Gamma 选口。写回只改 `[9:8]`。

厂商注释写这个寄存器"配置立即生效"（`the vp_id register config done immediately`）。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5959-6014]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4789-4794（vp_id 的写入位置与注释）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1170（`vp_id` = LUT_PORT_SEL 的 `[9:8]`，掩码 0x3）]

### 提交与生效

写回寄存器有影子：写完一组之后写 `CFG_DONE`（0x000）的 bit14 `reg_load_wb_en`，bit30 是它的写掩码；下一个帧开始才把影子装进生效寄存器。厂商的写回提交值是 `RK3568_VOP2_WB_CFG_DONE`（bit14）、它的写掩码（bit30）与 `RK3568_VOP2_GLB_CFG_DONE_EN`（bit15）。本驱动的各口提交值都带 bit15，因此写回提交值是 0x4000C000，不含任何视频端口的提交位。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4281-4304]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h:1063-1064]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2272-2290（`vop2_wb_cfg_done`）]

开发板实测（驱动包 30.0.1207.1129，三片一致）：只写 `0x4000C000` 时，只有 `WB_CTRL0` 的 bit0 在下一个帧开始生效。`WB_CTRL0` 的其余位、`WB_YRGB_MST` 与 `WB_CBR_MST` 每一步都读回上电值 `0x68600000`/0/0，写回按地址 0 写到 iova 0，报写缺页。读回的是生效值：`0x68600000` 的 `wb_yrgb_id` 是 0xC，与缺页的 `bus_id 0x0c` 相同，而驱动写的是 0xD。同一读数 10 月固件交来时就有（`wb_ctrl = 0x68600000`），硅片的上电值与 TRM 的复位值 0x70680000 不同。

`SYS_CTRL_AUTO_GATING_CTRL_IMD`（0x008，立即生效）复位值 0x9FFF7DFF：bit31 `auto_gating_en` 是总开关，bit11 是 `wb_aclk_gating_en`。EDK2 不写它。厂商内核在 `vop2_initial` 里把 bit31 清 0，注释写这是为了避免打开窗口时画面偏移；RK3576 的单帧写回另把 bit11 清 0。本驱动在一次取帧期间清这两位，结束后换回原值。开发板实测（驱动包 30.0.1207.1243，三片一致）：0x008 读回 `0xffffffff`，清两位后 `0x7ffff7ff`，只写 `0x4000C000` 时两个地址一个帧开始之后仍读 0。门控不是装不上的原因。

厂商在 RK3588 上打开写回不靠 bit14。`vop2_crtc_atomic_flush` 里先 `vop2_wb_commit`（写序：`vp_id`、`format`、`yrgb_mst`、`uv_mst`、`fifo_throd`、`scale_x_factor`、几个缩放与转换位、`enable`、两个 FIFO 满中断、`wb_dma_finish_and_en`），紧接着 `vop2_cfg_done`。RK3588 的常规分支写的是写回所选端口自己的提交值 `GLB_CFG_DONE_EN | BIT(vp) | BIT(vp) << 16`，VP2 是 0x00048004。保留面分支（平面留给另一个系统的模式）先写 `SYS_WIN_REG_CFG_DONE`，再写 bit14 加该口的 sys 提交位 `BIT(4 + vp)`，不写端口位。bit14 单独一笔（`vop2_wb_cfg_done`）只用在两处：开机写两个 AXI id 之后，以及帧开始里关写回（`vop2_wb_disable`：`enable` = 0、`wb_dma_finish_and_en` = 0、bit14）。

本驱动照此改：预装填与打开的提交值是 bit14 加本口提交位（`RkgDispCalcWbCommit` 的 `PORT`，VP2 是 0x4004C004），整表在中断同步里写，与翻页串行。每个帧开始之后核对两个地址、因子与 `WB_CTRL0` 的 `[9:1]`，最多等两个帧开始；装不上就不打开写回（`NOT_LATCHED`），打开之后同样核对 `WB_CTRL0` 的生效 bit0，没生效就关闭并拒绝。关闭照厂商只写 `0x4000C000`。

备用写法 `PORT_SYS`（本口提交位再加 sys 提交位，VP2 是 0x4044C044）不是厂商写法：厂商写 sys 位时不带端口位，而且先写 `SYS_WIN_REG_CFG_DONE`。TRM 对这一位只写了 "system2 register"，在正在出图的口上写它会不会黑屏没有排除，因此缺省不试；只在 `Parameters\DiagWbCommitSys` 为 `REG_DWORD` 1 时，第一种写法装不上才试一次（每次校准与取帧之前重读，装载记录的上下文行写出开关状态）。每次取帧写 `disp.wb: latch` 几行，记录提交位写上之后是否自清、哪一种写法装上、全局提交使能 bit15，以及 PMU 的写回存储器电源（`SUBMEM_PWR_GATE_SFTCON2` bit6、`SUBMEM_PWR_GATE_STS` bit26）。本口提交位能装上写回寄存器，依据只有厂商代码，开发板未证实 [推断]。

- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16629-16631（`vop2_wb_commit` 之后 `vop2_cfg_done`）、2241-2270（`rk3588_vop2_cfg_done` 两个分支；2250-2256 是保留面分支）、4793-4851（`vop2_wb_commit`）、5512-5516（开机）、17248-17256（`vop2_wb_disable`）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:2909-2911（VP2 的 `cfg_done` bit2、`sys_cfg_done` bit6）]
- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:732-756（写回存储器电源链）；part1-ch07-pmu.txt:11742-11860]

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2145、4421-4530]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5574-5577（清 `auto_gating_en`）、4826-4843（RK3576 写回清 `auto_gating`）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6870（RK3588 的 `auto_gating_en` = 0x008 bit31）、1243（RK3576 写回的 `auto_gating` = 0x008 bit11）]

### 中断

系统中断 0 的三位：bit5 `intr_clr_wb_dma_finish` / `intr_raw_status_wb_dma_finish`、bit4 YRGB FIFO 满、bit3 UV FIFO 满。CLR 在 0x084、RAW_STATUS 在 0x08C，高 16 位是写掩码。写回 DMA 完成的使能是 `VAR_FREQ_CTRL`（0x038）bit3 `wb_dma_finish_and_en`。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6342-6370、6403-6430]
- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5730-5760]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6873]

## x 缩放位的两种写法

TRM 的位表：

> `wb_xpsd_bil_en`
> 1'b0: Enable scale
> 1'b1: Disable scale

厂商内核的位表把 bit7 命名为 `scale_x_en`，缩小时写 1：

```c
.scale_x_en = VOP_REG(RK3568_WB_CTRL, 0x1, 7),
```

```c
wb_state->scale_x_en = (fb->width < source_width) ? 1 : 0;
```

因此同一位在两种读法下含义相反：TRM 读法是"0 = 缩放、1 = 不缩放"，厂商读法是"1 = 缩放、0 = 不缩放"。本驱动不先选一种，第一次取帧用一次校准请求判出是哪一种；结论写进显示上下文，设备重启后清零。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5835-5840]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1163-1164]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4583、4799]

## 尺寸与因子

厂商的写回只支持：

- 输出最大 1920×1080（`max_output`）。
- 宽度不是 16 的倍数时硬件向下取整到 16 的倍数，内核只写一行告警。
- 源宽只能缩小或不变，不能放大；源高只能不变或减半。
- 输出帧的 `fifo_thold` 取 `fb->pitches[0] >> 4`，超过 `fifo_depth` 时按 `fifo_depth`；`fifo_depth` = `1920 * 4 / 16` = 480。
- 因子照 `vop2_scale_factor` 的双线性缩小：

  ```c
  #define VOP2_BILI_SCL_DN(src, dst) (((src - 1) << 12) / (dst - 1))
  #define VOP2_BILI_SCL_FAC_CHECK(src, dst, fac) (fac * (dst - 1) >> 12 < (src - 1))
  ```

  先算 `VOP2_BILI_SCL_DN`，再逐次减一，直到 `VOP2_BILI_SCL_FAC_CHECK` 成立，最多 100 次；`dst < 2` 时按 2 算避免除零。

- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4459-4481、4560-4590、3447-3480]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1158-1180（`max_output`、`fifo_depth`）]

开发板实测的两种时序与计算出的写值：

| 端口与源 | 输出 | 行距 | 字节数 | x 缩放 | 丢行 | 因子 | `WB_XSPD_FACTOR` | `WB_CTRL0`（厂商 / TRM） |
|---|---|---|---|---|---|---|---|---|
| VP2，Pixio 3840×2160 | 1920×1080 | 7680 | 8,294,400 | 1 | 1 | 8194（0x2002） | 0x200201E0 | 0x70680181 / 0x70680101 |
| VP1，Linkr 1920×1080 | 1920×1080 | 7680 | 8,294,400 | 0 | 0 | 0 | 0x000001E0 | 0x70680001 / 0x70680081 |
| VP1 校准，1920×1080 | 960×1080 | 3840 | 4,147,200 | 1 | 0 | 8196（0x2004） | 0x200400F0 | 0x70680081（两种读法都按厂商写 1） |

## 厂商内核的取帧次序

RK3588 不用 `wb_oneframe_mode`（只在 RK3576 起的版本用），取帧按下面的次序：

1. 提交写回：写端口选择、格式、YRGB 与 CbCr 地址、`fifo_thold`、因子、缩放与丢行位，再写 `wb_en` = 1 与 `wb_dma_finish_and_en` = 1。
2. 提交后启用写回中断。
3. 第 1 个帧开始中断里把 `wb_en` 与 `wb_dma_finish_and_en` 清 0，并发一次写回 `CFG_DONE`。
4. 第 2 个帧开始中断里认为写回完成。

没有打开的图层时写回不工作，内核写一行告警并立即回完成。

- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4712-4853（`vop2_wb_commit`）]
- [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:17249-17295（`vop2_wb_disable` 与 `vop2_wb_handler`）]

写回取的是叠加域的数据：从视频端口写回时，厂商内核按 `vcstate->yuv_overlay` 判输入是不是 YUV；从图层写回时按该图层的 `y2r_en` / `r2y_en` 与格式判。写回看到的是叠加之后的 8 位数据，后处理与线上格式不在其中。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4770-4775]；[推断]

### 写回与出图

`fifo_thold` 的说明是：写回 FIFO 不足门槛时保持预扫描时序。因此写回可能拖住本口的出图 [推断]；本驱动要求取帧期间该口没有新的 `POST_BUF_EMPTY` 与写回 FIFO 满位，门槛是 0 次。

- [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5895-5899]

### 安全模式

写回走 AXI0；厂商的 `vop_wb_dis` 可以在安全模式下关掉写回。本驱动不打开这个开关。 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:400、796-812、890]

## 本地参考

| 事实 | 本机路径 |
|---|---|
| 写回能力、输出上限与缩放规则 | `ext-src/rk3588-trm/text/part2-ch07-vop.txt` 第 1694～1740 行 |
| 四个写回寄存器与 LUT_PORT_SEL 的位表 | 同文件第 5791～5924、5959～6014 行 |
| `CFG_DONE` 与帧开始生效 | 同文件第 4281～4304 行 |
| 系统中断 0 的写回三位 | 同文件第 6342～6370、6403～6430 行 |
| 厂商写回的提交、关闭与完成 | `ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c` 第 4712～4853、17249～17295 行 |
| 厂商的写回位表与 `fifo_depth` | `ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c` 第 1158～1180 行 |
| 写回走 AXI0 与安全模式的关断 | `ext-src/rk3588-trm/text/part2-ch07-vop.txt` 第 400、796～812、890 行 |
