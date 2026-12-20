# RGA3 二维加速

RGA3 是 RK3588 内的二维加速器：按命令段的 48 个寄存器配置一次处理，读一个或两个窗口的图，做格式转换、色彩转换、缩放、旋转与镜像，叠加后写出一幅图。本文件记录命令段的位域、格式与字节序、朝向、缩放、色彩转换、叠加、写出、约束与启动次序，把手册、厂商驱动与主线驱动三份参考的事实并列，并列出三者互不一致之处以及本项目采用的一份。把一次视频处理请求换成这 48 个值的做法见[视频处理器](../../video/d3d11-video/video-processor/design.md)。

- 文档号：`EXT-VPU-RGA3`。
- `[TRM]`：RK3588 技术参考手册第二册第 5 章，`ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf`；文本为 `ext-src/rk3588-trm/text/part2-ch05-rga3.txt`（GBK 编码）。依据的行号指该文本文件。只在图里出现的排布与朝向写 PDF 页号，PDF 页号与页脚页码相同。
- `[V]`：厂商驱动，`ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/`，`SPDX-License-Identifier: GPL-2.0`，只读，只取事实。
- `[M]`：主线驱动，`ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/`，`GPL-2.0-only`，只读。
- `[LD]`：librga，`ext-src/librga/`（文档与头文件）与 `ext-src/librga-src/`（源码），`Apache-2.0`。
- 本文件只写硬件、驱动与库的事实，不写本项目驱动的做法；末节只写对照台与 `[V]` 离线核对的范围、结论与有意差异。使用这些事实的模块是[视频处理器](../../video/d3d11-video/video-processor/design.md)。

## 寄存器窗口

| 段 | 偏移 | 内容 | 依据 |
|---|---|---|---|
| 系统段 | `0x000`～`0x0FC`（厂商驱动列出其中 20 个） | 命令模式、命令参数、状态、中断、软复位 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3510-3512]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:12、16-30]` |
| 命令段 | `0x100`～`0x1BC`，48 个字 | 一次处理的功能配置 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3522]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:802]` |
| IOMMU | `0x0F00`～`0x0F28`，11 个 | 页表地址、状态、命令、中断 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:660-700]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:14]` |

- 命令段的偏移按系统段窗口的起点算，即相对窗口基址加 `0x100`；厂商驱动内部另按相对 `0x100` 的偏移写表 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2185]`。
- 系统段与 IOMMU 段由内核驱动配置，用户态不写这两个段。

### `SYS_CTRL`（`0x000`）

| 位 | 名称 | 取值 | 依据 |
|---|---|---|---|
| 0 | `rga_start` | 写 1 启动一次处理 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:749-750]` |
| 1 | `sw_cmd_mode` | 0 从模式（AHB 写寄存器），1 主模式（AXI 读命令缓冲） | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:742-747]` |
| 2 | `sw_rga_lgc_clk_on` | RGA 逻辑时钟常开 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:739-740]` |
| 3 | `sw_aclk_sreset` | AXI 时钟软复位 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:736-737]` |
| 4 | `sw_cclk_sreset` | 核心时钟软复位 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:733-734]` |
| 8 | `sw_rga_ram_clk_on` | RAM 时钟常开 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:728-729]` |
| 10:9 | `sw_rga_bic_mode` | 放大算法子模式：0 精确、1 Spline、2 Catrom、3 Mitchell | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:717-726]` |
| 11 | `sw_frmend_auto_rstn_en` | 一帧结束后自动复位 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:714-715]` |

### `CMD_CTRL`（`0x004`）与 `CMD_ADDR`（`0x008`）

| 位 | 名称 | 取值 | 依据 |
|---|---|---|---|
| 0 | `cmd_line_st_p` | 命令行开始脉冲，自身清零；主模式下 0 表示不启动 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:780-783]` |
| 1 | `cmd_incr_valid_p` | 命令条数增加的脉冲 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:777-778]` |
| 2 | `sw_cmd_stop_mode` | 命令停止模式 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:770-775]` |
| 12:3 | `sw_cmd_incr_num` | 命令缓冲里一次取多少条命令 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:761-762]` |

- `CMD_ADDR` 在主模式下是命令缓冲的 32 位地址；从模式下写 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2169-2181]`。

### 48 个命令寄存器

手册的寄存器总表与厂商头文件对同一偏移用了不同的名字。表中"手册名"取自 `[TRM]` 的寄存器总表与各寄存器的详表，"厂商名"取自 `[V]` 的宏名 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:503-685]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:32-71]`。

| 偏移 | 手册名 | 厂商名 | 用途 |
|---|---|---|---|
| `0x100` | `WIN0_CTRL` | `RGA3_WIN0_RD_CTRL` | 窗口 0 读控制 |
| `0x104`～`0x10C` | 未定义 | 未定义 | 保留 |
| `0x110` | `WIN0_Y_BASE` | `RGA3_WIN0_Y_BASE` | 亮度或 RGB 基址 |
| `0x114` | `WIN0_C_BASE` | `RGA3_WIN0_U_BASE` | 色度基址 |
| `0x118` | 未定义 | `RGA3_WIN0_V_BASE` | V 平面基址 |
| `0x11C` | `WIN0_VIR_STRIDE` | `RGA3_WIN0_VIR_STRIDE` | 亮度或 RGB 行距 |
| `0x120` | `WIN0_FBC_OFF` | `RGA3_WIN0_FBC_OFF` | FBCD 块偏移 |
| `0x124` | `WIN0_SRC_SIZE` | `RGA3_WIN0_SRC_SIZE` | 源图宽高 |
| `0x128` | `WIN0_ACT_OFF` | `RGA3_WIN0_ACT_OFF` | 实际读入的起点 |
| `0x12C` | `WIN0_ACT_SIZE` | `RGA3_WIN0_ACT_SIZE` | 实际读入的宽高 |
| `0x130` | `WIN0_DST_SIZE` | `RGA3_WIN0_DST_SIZE` | 目标宽高 |
| `0x134` | `WIN0_SCL_FAC` | `RGA3_WIN0_SCL_FAC` | 缩放系数 |
| `0x138` | `WIN0_C_VIR_STRIDE` | `RGA3_WIN0_UV_VIR_STRIDE` | 色度行距 |
| `0x13C` | 未定义 | 未定义 | 保留 |
| `0x140` | `WIN1_CTRL` | `RGA3_WIN1_RD_CTRL` | 窗口 1 读控制 |
| `0x144`～`0x14C` | 未定义 | 未定义 | 保留 |
| `0x150` | `WIN1_Y_BASE` | `RGA3_WIN1_Y_BASE` | 亮度或 RGB 基址 |
| `0x154` | `WIN1_C_BASE` | `RGA3_WIN1_U_BASE` | 色度基址 |
| `0x158` | 未定义 | `RGA3_WIN1_V_BASE` | V 平面基址 |
| `0x15C` | `WIN1_VIR_STRIDE` | `RGA3_WIN1_VIR_STRIDE` | 亮度或 RGB 行距 |
| `0x160` | `WIN1_FBC_OFF` | `RGA3_WIN1_FBC_OFF` | FBCD 块偏移 |
| `0x164` | `WIN1_SRC_SIZE` | `RGA3_WIN1_SRC_SIZE` | 源图宽高 |
| `0x168` | `WIN1_ACT_OFF` | `RGA3_WIN1_ACT_OFF` | 实际读入的起点 |
| `0x16C` | `WIN1_ACT_SIZE` | `RGA3_WIN1_ACT_SIZE` | 实际读入的宽高 |
| `0x170` | `WIN1_DST_SIZE` | `RGA3_WIN1_DST_SIZE` | 目标宽高 |
| `0x174` | `WIN1_SCL_FAC` | `RGA3_WIN1_SCL_FAC` | 缩放系数 |
| `0x178` | `WIN1_C_VIR_STRIDE` | `RGA3_WIN1_UV_VIR_STRIDE` | 色度行距 |
| `0x17C` | 未定义 | 未定义 | 保留 |
| `0x180` | `OVLP_CTRL` | `RGA3_OVLP_CTRL` | 叠加控制 |
| `0x184` | `OVLP_OFF` | `RGA3_OVLP_OFF` | 叠加偏移 |
| `0x188` | `OVLP_TOP_KEY_MIN` | `RGA3_OVLP_TOP_KEY_MIN` | 色键下限 |
| `0x18C` | `OVLP_TOP_KEY_MAX` | `RGA3_OVLP_TOP_KEY_MAX` | 色键上限 |
| `0x190` | `OVLP_TOP_COLOR_CTRL` | `RGA3_OVLP_TOP_CTRL` | 顶层颜色控制 |
| `0x194` | `OVLP_BOT_COLOR_CTRL` | `RGA3_OVLP_BOT_CTRL` | 底层颜色控制 |
| `0x198` | `OVLP_TOP_ALPHA_CTRL` | `RGA3_OVLP_TOP_ALPHA` | 顶层 alpha 控制 |
| `0x19C` | `OVLP_BOT_ALPHA_CTRL` | `RGA3_OVLP_BOT_ALPHA` | 底层 alpha 控制 |
| `0x1A0` | `WR_CTRL` | `RGA3_WR_CTRL` | 写出控制 |
| `0x1A4` | `WR_FBCE_CTRL` | `RGA3_WR_FBCE_CTRL` | FBCE 写出控制 |
| `0x1A8` | `WR_VIR_STRIDE` | `RGA3_WR_VIR_STRIDE` | 输出行距 |
| `0x1AC` | `WR_PL_VIR_STRIDE` | `RGA3_WR_PL_VIR_STRIDE` | 输出负载行距 |
| `0x1B0` | `WR_Y_BASE` | `RGA3_WR_Y_BASE` | 输出亮度或 RGB 基址 |
| `0x1B4` | `WR_C_BASE` | `RGA3_WR_U_BASE` | 输出色度基址 |
| `0x1B8` | 未定义 | `RGA3_WR_V_BASE` | 输出 V 平面基址 |
| `0x1BC` | 未定义 | 未定义 | 保留，写 0 |

- 手册没有 `0x118`、`0x158`、`0x1B8` 三个寄存器的详表，总表也没有列出这三个偏移；厂商驱动把头文件里的 V 平面基址写到这三个偏移 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2188-2224]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:380-385、1030-1031]`。
- 手册把窗口色度基址叫 `C_BASE`（色度合在一个平面），把 `0x1B4` 的字段叫 `sw_wr_u_base` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2214、3300]`。

## 窗口读控制的位域

`WINx_RD_CTRL`（窗口 0 为 `0x100`，窗口 1 为 `0x140`）：

| 位 | 字段 | 取值 | 依据 |
|---|---|---|---|
| 0 | 使能 | 0 关闭，1 读这个窗口 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2181-2186]` |
| 2:1 | 读模式 | 0 光栅，1 FBCD，2 Tile8x8 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2170-2179]` |
| 7:4 | 像素格式 | 见[格式与字节序](#格式与字节序) | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2142-2166]` |
| 9:8 | 存放方式 | 1 半平面（YUV 4:2:x），2 交错（RGB 或 YUYV） | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2131-2140]` |
| 10 | 10 位紧凑 | 0 不紧凑，1 紧凑 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2118-2123]` |
| 11 | 10 位字节序 | 0 小端，1 大端 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2108-2116]` |
| 12 | 像素交换 | RGB 做 R 与 B 交换，YUV 做 U 与 V 交换 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2102-2106]` |
| 13 | YC 交换 | YUYV 用 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2099-2100]` |
| 16 | 旋转 | 1 表示顺时针 90 度；注记：YUV422 与 YUYV 不支持旋转 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2087-2095]` |
| 17 | 水平镜像 | 1 镜像 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2080-2085]` |
| 18 | 垂直镜像 | 1 镜像 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2073-2078]` |
| 20 | 水平直通 | 1 不缩放 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2064-2069]` |
| 21 | 水平放大 | 1 放大 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2057-2062]` |
| 22 | 垂直直通 | 1 不缩放 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2050-2055]` |
| 23 | 垂直放大 | 1 放大 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2043-2048]` |
| 24 | YUV 转 RGB | 1 使能；注记：输入为 YUV 时叠加域按 RGB | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2030-2035]` |
| 25 | RGB 转 YUV | 1 使能；注记：输入为 RGB 时叠加域按 YUV | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2023-2028]` |
| 27:26 | 色彩转换模式 | 0 BT.601 有限、1 BT.709、2 BT.601 全幅、3 BT.2020 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2012-2021]` |
| 29 | 读性能优化关闭 | 0 使能优化 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2003-2008]` |
| 30 | 光栅读对齐关闭 | 0 使能对齐 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:1996-2001]` |

- `Y2R_EN` 与 `R2Y_EN` 不会同时为 1，两者共用一个模式字段：厂商驱动在 Y2R 时写 `y2r_mode`，在 R2Y 时写 `r2y_mode` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:283-291]`。
- 窗口 1 的同名字段与窗口 0 相同 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2389-2490]`。

`WINx_Y_BASE`（`0x110`、`0x150`）与 `WINx_C_BASE`（`0x114`、`0x154`）：基址占 31:4，低 4 位保留，即 16 字节对齐 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2194-2223]`。

- 基址是整幅表面（所选一层）的起点；裁剪由 `ACT_OFF` 给出，厂商驱动不平移输入基址 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:380-387]`。

`WINx_VIR_STRIDE`（`0x11C`、`0x15C`）与 `WINx_C_VIR_STRIDE`（`0x138`、`0x178`）：

- 行距占 14:0，单位是字（4 字节），按 16 字节对齐；手册写明"Word unit, 16byte align" `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2195-2203、2345-2349]`。
- 厂商驱动按 `align(宽 × 每像素字节数, 16) >> 2` 得出亮度或 RGB 的行距；半平面 4:2:0 的色度行距按 `align(宽, 16) >> 2`，其余格式与亮度行距相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:349-356、384-385]`。

`WINx_FBC_OFF`（`0x120`、`0x160`）：12:0 是水平块偏移，28:16 是垂直块偏移；只在 FBCD 读模式下使用，且 `fbc_xoff + 源宽`、`fbc_yoff + 源高` 各要对齐 16 像素 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2251-2263、3570-3572]`。

`WINx_SRC_SIZE`（`0x124`、`0x164`）、`ACT_OFF`（`0x128`、`0x168`）、`ACT_SIZE`（`0x12C`、`0x16C`）、`DST_SIZE`（`0x130`、`0x170`）：

- 宽占 12:0，高占 28:16，各 13 位，上限 8191 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2265-2333]`。
- `ACT_OFF` 是读入起点的 x、y，`ACT_SIZE` 是读入的宽、高，都按源图方向写 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2281-2317]`。
- `DST_SIZE` 是目标宽、高，按输出方向写。旋转 90 度或 270 度时它与 `ACT_SIZE` 的宽高互换 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1601-1618]` `[参考: ext-src/librga-src/core/NormalRga.cpp:961-983]`。
- 厂商驱动把 `SRC_SIZE` 写成 `align(裁剪 x + 裁剪宽, 16) | align(裁剪 y + 裁剪高, 16) << 16`，并在注释里写明"除 FBCD 外不用源尺寸"；主线驱动写成整幅源图的宽高。两者的差别见[参考之间的不一致](#参考之间的不一致) `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:394-397]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:203-209]`。

`WINx_SCL_FAC`（`0x134`、`0x174`）：31:16 是垂直系数，15:0 是水平系数 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2335-2369]`。

## 格式与字节序

`pic_format` 的取值（读写两侧同）：0 YUV420 8 位、1 YUV422 8 位、2 YUV420 10 位、3 YUV422 10 位、4 RGB565、5 RGB888、6 ARGB8888、7 RGBA8888、8 ABGR8888、9 BGRA8888，10～15 保留 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2142-2166、3162-3179]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.h:84-104]`。

- 手册的格式名按 32 位字的位序写，第一个字母是 31:24；厂商代码按内存字节序命名。两者因此对同一个数值用不同的名字：手册的 `ARGB8888`（值 6）在内存里依次是 B、G、R、A，即厂商的 BGRA；手册的 `ABGR8888`（值 8）在内存里依次是 R、G、B、A，即厂商的 RGBA `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2158-2164]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:145-168]`。
- `rd_format` 与 `wr_format` 的 1 表示半平面（两个平面，YUV 4:2:x），2 表示交错（一个缓冲，RGB 或 YUYV）`[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2131-2140、3151-3160]`。
- `pix_swap` 在 RGB 下交换 R 与 B，在 YUV 下交换 U 与 V；`yc_swap` 供 YUYV 在 Y 与 C 之间互换 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2099-2106]`。

五种与本项目相关的格式在两侧的字段取值。读侧、写侧的四元组依次是"像素格式、存放方式、像素交换、YC 交换"：

| 格式 | DXGI 值 | 每像素字节 | 平面数 | alpha | 读侧 | 写侧 | 依据 |
|---|---|---|---|---|---|---|---|
| NV12 | 103 | 1 | 2 | 无 | `0/1/0/0` | `0/1/0/0` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:224-226、906-908]` |
| YUY2 | 107 | 2 | 1 | 无 | `1/2/0/1` | 不收 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:206-212、888-894]` |
| B8G8R8A8 | 87 | 4 | 1 | 有 | `6/2/0/0` | `6/2/0/0` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:151-156、839-850]` |
| B8G8R8X8 | 88 | 4 | 1 | 无 | `6/2/0/0` | `6/2/0/0` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:151-156、839-850]` |
| R8G8B8A8 | 28 | 4 | 1 | 有 | `8/2/0/0` | `6/2/1/0` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:145-150、827-838]` |

- `R8G8B8A8` 在写侧用格式 6 加像素交换 1：厂商驱动对 RGBA 输出用格式 6 并把 `pix_swap` 置 1，对 BGRA 输出用格式 6 且交换位为 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:826-850]`。
- `R8G8B8A8` 的内存字节序与 librga 的 `RGBA_8888` 相同："color参数按照RGBA格式填写颜色值，由高到低位分别是A，B，G，R" `[参考: ext-src/librga/docs/Rockchip_Developer_Guide_RGA_CN.md:2384]`。
- 写侧支持的像素格式在手册里到 6（ARGB8888）为止，厂商写出格式表另有 RGB565、RGB888、YUYV 与四种 10 位格式 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3170-3179]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:41-62]`。
- 视频处理器的输出格式是 B8G8R8A8、B8G8R8X8、R8G8B8A8、R10G10B10A2、R16G16B16A16_FLOAT、NV12，没有 YUY2，因此写侧不收 YUY2，见[格式表与能力](../../video/d3d11-video/video-processor/design.md#格式表与能力)。

## 10 位格式的排布

| 排布 | 32 位或 40 位字内的位置 | 依据 |
|---|---|---|
| YUV422sp、YUV420sp 8 位 | 4 个 8 位样本占 32 位 | `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 704 页]` |
| YUV422sp、YUV420sp 10 位不紧凑 | 每个样本占一个 16 位容器，样本位是 25:16、9:0，31:26、15:10 为填充 | `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 704 页]` |
| YUV422sp、YUV420sp 10 位紧凑 | 4 个样本占 40 位（39:30、29:20、19:10、9:0） | `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 704 页]` |

- Tile8x8 模式下，10 位不紧凑的两种排布都标"read not support"；光栅模式下的同一张图没有这句注记 `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 708 页]` `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 704 页]`。
- 10 位不紧凑的样本放在 16 位容器的低位，高 6 位为填充，即上表的光栅排布。P010 的 10 位放在 16 位容器的高 10 位（低 6 位为 0），两种容器相反，P010 的缓冲不能按光栅排布读 `[推断]`。第 708 页的 Tile8x8 排布画法与第 704 页不同：样本同样占 16 位容器，但样本在高 10 位、低 6 位为 dummy（填充），与 P010 的容器相同。因此上面这条推断只对第 704 页的光栅排布成立；视频处理器的输入格式含 P010，见[格式表与能力](../../video/d3d11-video/video-processor/design.md#格式表与能力)。
- 10 位格式的裁剪起点与宽要对齐 4 像素，高与垂直起点对齐 2 像素 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3578-3580]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1993-1996]`。

## 朝向

`[TRM]` 用 3 位表示八种组合：bit0 是旋转、bit1 是水平镜像、bit2 是垂直镜像。八种组合与四个角（原图左上 A、右上 B、左下 C、右下 D）的去向如下 `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 709 页]` `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 710 页]`：

| 取值 | 手册名 | 左上 | 右上 | 左下 | 右下 |
|---|---|---|---|---|---|
| 0 | normal | A | B | C | D |
| 1 | ymirror | C | D | A | B |
| 2 | xmirror | B | A | D | C |
| 3 | rot180 | D | C | B | A |
| 4 | rot90 | C | A | D | B |
| 5 | rot90+ymirror | D | B | C | A |
| 6 | rot90+xmirror | A | C | B | D |
| 7 | rot-90（即 rot270） | B | D | A | C |

- 由上表得出：先按 bit0 做顺时针 90 度旋转，再按 bit1、bit2 在输出方向做水平、垂直镜像。取值 5 是把取值 4 的结果上下翻转，取值 6 是把取值 4 的结果左右翻转，取值 7 是取值 4 再转 180 度 `[推断]` `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 710 页]`。
- 与 D3D 视频处理器的换算：D3D 按顺时针 90 度步数旋转，镜像在旋转之后按输出的水平、垂直方向施加，两者规则相同，见[矩形、旋转与镜像](../../video/d3d11-video/video-processor/design.md#矩形、旋转与镜像)。设顺时针 90 度步数为 `rotation`（0～3）、水平翻转为 `hflip`、垂直翻转为 `vflip`，则 `ROT = rotation & 1`，`XMIRROR = hflip ^ (rotation >= 2)`，`YMIRROR = vflip ^ (rotation >= 2)` `[推断]`。
- 厂商驱动把 librga 的旋转方式换成这三位：顺时针 90 度对应 bit0，180 度对应 bit1 与 bit2，270 度对应三位全置 1 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1444-1477]`。
- 输入为 YUV422 或 YUYV 时只能镜像，不能置旋转位 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3567-3568]`。

## 缩放

每个轴各自有直通、放大、缩小三种状态，由 `RD_CTRL` 的四个模式位给出：水平直通 bit20、水平放大 bit21、垂直直通 bit22、垂直放大 bit23 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2043-2069]`。

系数是 16 位小数，源长与目标长相等时为 0 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2335-2369]`：

| 情形 | 系数 | 依据 |
|---|---|---|
| 缩小 | `int(65536 × (d - 1) / (s - 1)) + 1` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:131-132]` |
| 放大 | `int(65536 × (s - 1) / (d - 1))`，整除时再减 1 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:126-130]` |
| 相等 | 0，并置直通位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:124-125]` |

- 式中 s 是旋转之后的源长度，d 是目标长度；旋转 90 度或 270 度时水平轴对源的高、垂直轴对源的宽 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:90-100]`。
- 手册把放大公式写成 `int(65536 × (d - 1) / (s - 1))`，与缩小公式相同 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:345-352]`。主线驱动的注释写明该式得到的值总超过 16 位、无法放大，交换两个因子才能放大 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:24-41]`。厂商驱动与主线驱动的实现都是交换后的式子 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:126-130]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:42-49]`。
- 倍数界：`(s >> 3) > d` 为缩小超过 8 倍，`(d >> 3) > s` 为放大超过 8 倍，两者都拒绝这次请求 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1822-1831]`。
- 缩小的算法是平均，放大的算法是双三次，最大倍数各 8 倍；双三次的子模式在 `SYS_CTRL[10:9]`，复位值 0 为"精确" `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:79-80、717-726]`。厂商驱动不写 `SYS_CTRL[10:9]`，该字段保持复位值 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2160]`。
- `SCL_FAC` 的低 16 位是水平系数、高 16 位是垂直系数；厂商头文件的两个宏名与此相反，代码按手册的位序写 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2335-2369]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:307]`。
- 系数在放大时可能让结果比目标多出不到一个像素，多出的部分被裁掉 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:30-36]`。

## 色彩转换

- 色彩转换只在窗口读侧发生，写侧没有色彩转换的寄存器 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2012-2035]`。每个窗口有两个使能位（`Y2R_EN`、`R2Y_EN`）与一个两位的模式字段。
- 模式字段的取值：0 BT.601 有限、1 BT.709、2 BT.601 全幅、3 BT.2020 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2016-2021]`。
- 叠加域的位在 `OVLP_CTRL` 的 bit2：0 RGB 域，1 YUV 域 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2814-2819]`。窗口的读控制注记同一件事：输入为 YUV 且做 Y2R 时叠加域按 RGB，输入为 RGB 且做 R2Y 时叠加域按 YUV `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2023-2035]`。厂商驱动按输出格式是否为 YUV 置这一位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1337-1340]`。
- 四个模式各有一对公式，Y2R 与 R2Y 各四组 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:290-334]`：
  - Y2R BT.601 有限：`R = 1.164(Y-16) + 1.596(V-128)`，`G = 1.164(Y-16) - 0.391(U-128) - 0.813(V-128)`，`B = 1.164(Y-16) + 2.018(U-128)`。
  - Y2R BT.601 全幅：`R = (Y-16) + 1.402(V-128)`，`G = (Y-16) - 0.344(U-128) - 0.714(V-128)`，`B = (Y-16) + 1.772(U-128)`。
  - Y2R BT.709：`R = 1.164(Y-16) + 1.793(V-128)`，`G = 1.164(Y-16) - 0.213(U-128) - 0.534(V-128)`，`B = 1.164(Y-16) + 2.115(U-128)`。
  - Y2R BT.2020：以 64、512 为偏移，`R = 1.1636(Y-64) + 1.6778(V-512)`，`G = 1.1636(Y-64) - 0.1872(U-512) - 0.6501(V-512)`，`B = 1.1636(Y-64) + 2.1406(U-512)`。
  - R2Y BT.601 有限：`Y = 0.257R + 0.504G + 0.098B + 16`，`Cb = -0.148R - 0.291G + 0.439B + 128`，`Cr = 0.439R - 0.368G - 0.071B + 128`。
  - R2Y BT.601 全幅：`Y = 0.299R + 0.587G + 0.114B`，`Cb = -0.1687R - 0.3313G + 0.500B + 512`，`Cr = 0.500R - 0.4187G - 0.0813B + 512`。
  - R2Y BT.709：`Y = 0.183R + 0.614G + 0.062B + 16`，`Cb = -0.101R - 0.338G + 0.439B + 128`，`Cr = 0.439R - 0.399G - 0.040B + 128`。
  - R2Y BT.2020：`Y = 0.225R + 0.5807G + 0.0508B + 64`，`Cb = -0.1223R - 0.3157G + 0.438B + 512`，`Cr = 0.438R - 0.4028G - 0.0352B + 512`。
- 手册的 BT.601 全幅 Y2R 公式仍减 16、减 128，与全幅的定义（不减 16、满幅 0～255）不符，按笔误处理 `[推断]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:297-302]`。主线驱动只对 BT.601 允许全幅，BT.709 与 BT.2020 一律按有限范围 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:459-478]`。
- 系数的小数位精度：RGA1 与 RGA2 为 8 位，RGA3 为 10 位，四舍五入后可能有 ±1 的差 `[参考: ext-src/librga/docs/Rockchip_FAQ_RGA_CN.md:1176]`。
- librga 的色彩空间到模式的对应：`IM_YUV_TO_RGB_BT601_LIMIT`、`BT601_FULL`、`BT709_LIMIT` 分别对应模式 0、2、1 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1690-1703]` `[参考: ext-src/librga/include/im2d_type.h:145-152]`。厂商驱动把 librga 的模式编号换成硬件模式：Y2R 的编号 1、2、3 分别取模式 0、2、1，R2Y 的编号 2、1、3 分别取模式 0、2、1；编号里没有 BT.2020 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1705-1718]`。硬件数据里 Y2R 与 R2Y 都支持四种模式，含 BT.2020 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:796-799]`。

## 叠加与 alpha

- 两种叠加方式：ABB 是 A 与 B 相加后写回 B，ABC 是 A 与 B 相加后写到 C；`OVLP_CTRL` 的 bit0 为 1 表示 ABB，为 0 表示 ABC `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:372-388、2821-2826]`。厂商驱动在两个窗口的写出地址相同时置 ABB `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1332-1335]`。
- `OVLP_OFF` 是叠加的偏移：12:0 为 x，28:16 为 y `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2828-2843]`。厂商驱动把 API 的目标矩形起点写在这里 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1595-1597、1351]`。
- 窗口 0 的输出尺寸就是输出图的尺寸；窗口 1 的目标宽高不得大于窗口 0 的目标宽高 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1409-1411]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3584-3586]`。
- 色键的两个寄存器按 10 位分量写：9:0 为 Y 或 G，19:10 为 U 或 B，29:20 为 V 或 R；8 位格式要把值左移 2 位 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2850-2879]`。
- 厂商驱动把 8 位色键的每个分量左移 2 位后写进这两个寄存器，并在分量非 0 时置 `OVLP_CTRL` 的色键使能位。该使能是 19:5 这 15 位，手册的分位表与厂商头文件的 `SW_TOP_KEY_EN` 掩码都是这 15 位；手册的说明按单个使能位写 0 关闭、1 打开，这 15 位各自的用途手册没有写。厂商驱动写值 1，只置 bit5 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1720-1726、1325-1330]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2753-2760]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:341、350]`。

### alpha 的计算流程

每个通道的 alpha 依次经过四步 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:419-493]`：

1. 逐像素 alpha `As` 按 `alpha_mode` 取 `As` 或 `255 - As`，得到 `As'`。
2. 按混合方式取全局 alpha：0 取全局值 `Ags`，1 取 `As'`，2 取 `(As' × Ags) >> 8`，得到 `As''` 的输入。
3. 按 alpha 选择方式取饱和或不饱和：饱和为 `a + (a >> 7)`（即 255 当 256 用），不饱和为原值。
4. 颜色按 `Cd = Fs × Cs' + Fd × Cd'` 计算；不预乘时 `Cs' = Cs × As''`。因子取值为 0、256、对方 alpha、256 减对方 alpha、自身 alpha。

- 顶层与底层各有一套同样的流程，顶层的输出 alpha 为 `Ad = Fs1 × As1'' + Fd1 × Ad1''` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:457-493]`。

### 两个控制寄存器的位布局

`OVLP_TOP_CTRL`（`0x190`）与 `OVLP_BOT_CTRL`（`0x194`）的位相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:380-408]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2887-3003]`：

| 位 | 字段 | 取值 |
|---|---|---|
| 0 | `color_mode` | 0 预乘，1 不预乘 |
| 1 | `alpha_mode` | 0 取逐像素 alpha，1 取 255 减逐像素 alpha |
| 3:2 | `blend_mode` | 0 全局 alpha，1 逐像素 alpha，2 逐像素乘全局 |
| 4 | `alpha_cal_mode` | 0 饱和，1 不饱和 |
| 7:5 | `factor_mode` | 0 零、1 一（256）、2 对方 alpha、3 1 减对方 alpha、4 自身 alpha |
| 23:16 | `global_alpha` | 全局 alpha 值 |

`OVLP_TOP_ALPHA`（`0x198`）与 `OVLP_BOT_ALPHA`（`0x19C`）没有 `color_mode` 与 `global_alpha`，其余字段的位与上表相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:410-430]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3005-3107]`。

- 枚举值：`color_mode` 0 预乘、1 不预乘；`blend_mode` 0 全局、1 逐像素、2 逐像素乘全局；`alpha_cal_mode` 0 饱和、1 不饱和；`factor_mode` 0 零、1 一、2 对方、3 1 减对方、4 自身 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga.h:263-295]`。

### 输出 alpha 的两种设法

- 单层、输出不透明：把底层的全局 alpha 置 255，`TOP_CTRL` 与两个 alpha 寄存器全 0。厂商驱动在输入或输出格式没有 alpha 时用全局 alpha 把输出 alpha 置为 255 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1663-1688]`。
- 单层、输出取输入的逐像素 alpha：底层的 alpha 寄存器取"逐像素、不饱和"（`blend_mode` 1、`alpha_cal_mode` 1），全局 alpha 为 0，`TOP_ALPHA_EN` 为 0。厂商驱动在单层且输入输出都带 alpha 时置 `bg_alpha_pass`，由底层的 alpha 寄存器透传逐像素 alpha `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1268-1286、1681-1687]`。主线驱动在输入带 alpha 时对顶层与底层的 alpha 寄存器写同一组值 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:91-98]`。
- 两层、SRC_OVER：`OVLP_CTRL` 的 bit4（顶层 alpha 使能）为 1，不预乘；顶层 `factor_mode` 取 1、底层取 3（1 减对方 alpha）；`blend_mode` 按有无逐像素 alpha 与全局 alpha 取 0、1 或 2；`OVLP_OFF` 取顶层的目标起点 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1070-1082、1124-1136、1346-1351]`。结果是 `Cd = Cs × α + Cd × (1 - α)`，α 为顶层的逐像素 alpha 乘全局 alpha `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:451-493]`。

## 写出

- 写出段没有目标矩形起点的偏移寄存器；写出位置只有两个来源：`WR_*_BASE` 与 `OVLP_OFF`。写到整幅输出面的子区域时，把子区域的起点折算进基址 `[推断]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3275-3307]`。
- `WR_Y_BASE`（`0x1B0`）与 `WR_C_BASE`（`0x1B4`）占 31:0，注记 16 字节对齐 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3281-3307]`。
- 厂商驱动把写出基址取 API 给出的表面起点，把 API 的目标矩形起点写进 `OVLP_OFF` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1030、1595-1597、1351]`。

`WR_CTRL`（`0x1A0`）：

| 位 | 字段 | 取值 | 依据 |
|---|---|---|---|
| 1:0 | 写模式 | 0 光栅，1 FBCE，2 Tile8x8 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3190-3199]` |
| 2 | FBCE 稀疏 | 1 稀疏 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3183-3188]` |
| 7:4 | 像素格式 | 与读侧同表 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3162-3179]` |
| 9:8 | 存放方式 | 1 半平面，2 交错 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3151-3160]` |
| 10 | 10 位紧凑 | 1 紧凑 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3144-3149]` |
| 11 | 10 位字节序 | 0 小端，1 大端 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3137-3142]` |
| 12 | 像素交换 | RGB 交换 R 与 B，YUV 交换 U 与 V | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3131-3135]` |
| 18:13 | `sw_outstanding_max` | 0～63 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3128-3129]` |
| 20 | YC 交换 | YUYV 用 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3117-3118]` |

- 厂商驱动写出的常量：读模式 0（光栅）、FBCE 稀疏位 1、像素格式与存放方式按输出格式、10 位紧凑位 1、`OUTSTANDING_MAX` 为 `0xF` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:938-960]`。
- 光栅模式下 `WR_VIR_STRIDE` 为 `align(输出宽 × 每像素字节数, 16) >> 2`，`WR_PL_VIR_STRIDE` 为 `align(输出宽, 16) >> 2`；两者对 RGB 与 YUV 用同一个式子 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:985-992、1033-1034]`。`WR_PL_VIR_STRIDE` 占 16:0，单位是字 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3260-3273]`。
- `WR_FBCE_CTRL`（`0x1A4`）只在 FBCE 输出时有用；厂商驱动只把 bit1 写 0，其余字段保持 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:979-983]`。手册对该寄存器 bit0 与 bit1 的取值说明互相矛盾（bit0 的 1 同时写作"Disable"与"Enable"） `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3228-3241]`。

## 约束

| 项 | 取值 | 依据 |
|---|---|---|
| 输入尺寸 | 68×2～8176×8176（厂商）；128×128 起（手册与主线） | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:783]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:65-69]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.h:14-19]` |
| 输出尺寸 | 68×2～8128×8128（厂商）；最大为 8192 减 64（手册） | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:784]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:65-69]` |
| 行距 | 16 字节对齐，上限 32768 字节 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:792-793]` |
| 虚拟宽度 | 上限 8192 字 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:75]` |
| 基址 | 16 字节对齐 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2201、2221、3288]` |
| 4:2:0 裁剪 | 起点 x、y 与宽、高都要对齐 2 像素 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3574-3577]` |
| 4:2:2 裁剪 | 起点 x 与宽要对齐 2 像素 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3582-3583]` |
| 4:2:2 朝向 | 不能旋转，只能镜像 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3567-3568]` |
| 10 位裁剪 | 起点 x 与宽对齐 4 像素，起点 y 与高对齐 2 像素 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3578-3580]` |
| 两层的尺寸 | 窗口 0 的目标宽高不小于窗口 1 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3584-3586]` |
| 倍数 | 缩小与放大都不超过 8 倍 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1822-1831]` |
| 逐周期像素数 | 不缩放 4 个，缩放 2 个 | `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:108]` |

- 厂商驱动对尺寸的核对：窗口的源尺寸、目标尺寸与"源尺寸加起点"三组都要落在输入范围内；写出的目标尺寸落在输出范围内 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1852-1878]`。
- 厂商驱动的对齐核对只写日志、不拒绝请求：8 位 YUV 的起点与宽高不是 2 的倍数、10 位 YUV 的起点与宽高不是 4 与 2 的倍数时，各写一行日志 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1991-2010]`。
- 厂商驱动的行距核对把 `宽 × 每像素字节数` 与 `max_byte_stride` 的 8 倍比较（即 262144 字节），比 32768 字节的上限宽 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1866-1872、1880-1886]`。
- 主线驱动的行距要求按 16 字节对齐，最小宽高取自 `RGA3_MIN_WIDTH`、`RGA3_MIN_HEIGHT`（128） `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:492-503]`。
- librga 的对齐表：行距对 16 取整；RGBA 的宽度行距按 4 字节、RGB565 按 8 字节、RGB888 按 16 字节；YUV 4:2:x 半平面的行距按 16 字节，且起点与宽高按 2 像素对齐；10 位 YUV 的行距按 64 字节、起点与宽高按 4 与 2 像素对齐 `[参考: ext-src/librga/docs/Rockchip_Developer_Guide_RGA_CN.md:539-583]`。
- librga 的对齐要求取各格式要求的最小公倍数：`lcm(bpp, byte_stride × 8) / pixel_stride` `[参考: ext-src/librga/docs/Rockchip_Developer_Guide_RGA_CN.md:589]`。
- RGA3 没有颜色填充功能；RK3588 上的颜色填充与 YUV422/420 平面格式只有 RGA2 支持 `[参考: ext-src/librga/docs/Rockchip_FAQ_RGA_CN.md:1443]`。

## 从模式的启动次序

1. 写 `SYS_CTRL`：逻辑时钟常开位、帧结束自动复位位，命令模式位为 0（从模式） `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2160、2179]`。
2. `CMD_ADDR` 写 0，`CMD_CTRL` 写 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2180-2181]`。
3. 按偏移升序逐个写 48 个命令寄存器：第 i 个写到 `0x100 + i × 4` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2183-2185]`。
4. 再写 `SYS_CTRL`，在步骤 1 的值上置启动位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2187-2189]`。

- 主模式的次序是另一条：先写 `CMD_ADDR` 为命令缓冲地址，`SYS_CTRL` 的命令模式位写 1，`CMD_CTRL` 写命令条数减 1、停止模式 0 与命令行开始脉冲 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2169-2176]`。
- 手册写这两种模式的设置顺序与主模式的命令计数器 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:3530-3564]`。
- 系统段、启动位、中断与 IOMMU 由内核驱动配置；用户态只提供 48 个命令寄存器的值。

## 参考之间的不一致

| 项目 | 手册 | 厂商驱动 | 主线驱动 | 本项目采用 |
|---|---|---|---|---|
| `SCL_FAC` 的高低半字 | 31:16 垂直，15:0 水平 | 头文件的宏名把两个半字写反，代码按手册写 | 31:16 垂直，15:0 水平 | 手册与主线，即低半字水平、高半字垂直 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2335-2369]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:244-249]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.h:153-154]` |
| 放大的系数公式 | `(d-1)/(s-1)` | `(s-1)/(d-1)`，整除时减 1 | 同厂商，注释写明手册的式子无法放大 | 厂商与主线 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:345-352]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:24-49]` |
| `SRC_SIZE` 的含义 | 源图宽高 | 裁剪起点加裁剪宽高，对齐 16 像素 | 整幅源图宽高 | 厂商：`align(裁剪 x + 宽, 16) \| align(裁剪 y + 高, 16) << 16` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:394-397]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:207-209]` |
| 最小尺寸 | 128×128 | 68×2 | 128×128 | 厂商的 68×2，理由见下 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_hw_config.c:783-784]` |
| BT.601 全幅的 Y2R 公式 | 仍减 16 与 128 | 有该模式，公式不在驱动内 | 允许 BT.601 全幅 | 按全幅的定义不减偏移，手册的式子按笔误处理 `[推断]` `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:297-302]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:465-468]` |
| 窗口与写出的 `V_BASE` | 没有 `0x118`、`0x158`、`0x1B8` | 有，按 32 位写地址 | 只写 Y 与 U 两个基址 | 与厂商相同，按 32 位写，不用时写 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:36、48、71]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:110-132]` |
| `OVLP_CTRL` 的 bit3 与 bit20～23 | 保留 | 头文件有 bit3 的顶层交换与 bit20～23 的 Y2R、R2Y、模式；代码不用这几位 | 不用这几位 | 写 0 `[参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:2796-2826]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:336-353]` |
| 厂商头文件的笔误 | 无 | 色键下限的宏写成 `((x & 0x3f)f << 0)` | 无此宏 | 不使用该宏，按手册的 10 位分量写 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:367]` |
| 单层时输出 alpha 的设法 | 在叠加段 | 用底层的全局 alpha 或逐像素透传，`TOP_ALPHA_EN` 为 0 | 输入带 alpha 时改写两个 alpha 寄存器 | 与厂商相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1663-1688]` `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:91-106]` |

- 最小尺寸取厂商的 68×2：厂商驱动是开发板上实际运行过的一份，手册写的 128×128 没有在开发板上核过 `[推断]`。代价是 68～127 的尺寸没有在硬件上验证。
- `V_BASE` 与两个 `OVLP_CTRL` 位的取舍理由相同：手册没有定义这些偏移与位的行为。厂商驱动写 V 平面基址，用户态按 32 位写地址、不用时写 0，与厂商一致；`OVLP_CTRL` 的 bit3 与 bit20～23 写 0 `[推断]`。

## 与厂商驱动的离线对照

对照台在电脑上运行时从 `[V]`、厂商的 IOMMU 驱动与 `[LD]` 抽取代码原样编译，对拷贝、格式转换、缩放、旋转与镜像等 20 个任务用厂商路径生成 48 个命令值与从模式写序，做两类比较：

- 内核一侧：本项目驱动的可写表、地址表、提交核对（`RkgVidValidSubmit`）、作业写序和影子页表项与 `[V]` 及厂商的 IOMMU 驱动逐项比较。
- 写表取值：厂商路径生成的格式、朝向、缩放系数、色彩转换与行距与本文件的公式逐项比较，范围是 19 个单窗口任务；写到目的子矩形的两窗口任务只比较叠加偏移。1280×720 的拷贝任务另与探针的拷贝表逐个比较 48 个值。

本项目生成 48 个命令值的写表库（mesa 树的 `src/rockchip/rga3/rga3_build.c`）不在对照台的范围内：对照台不编译也不运行它，写表库的输出没有与 `[V]` 逐项比较，只经本文件的公式与 `[V]` 间接相关。用例与运行方法见[RGA 与 IEP 视频处理的测试](../../video/d3d11-video/rga-iep/testing.md)的"与厂商实现的离线对照"一节。

- 有意的差异一处：`[V]` 的从模式每个作业先写一次 `INT_EN`，值为帧完成、命令行完成与错误位，即 `0x3F3FCEEF` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2162-2167]`；本项目驱动不在作业里写 `INT_EN`，改在上电链与单元复位入口写同一个值。对照台核对两核中断打开表写的偏移与值等于厂商值，比较作业写序时略过厂商的这一笔，其余写序逐笔相同。
- 页目录：本项目驱动在作业开始切换页目录时先写 `DTE_ADDR`，再清整个 TLB。对照台核对两核的这段写序：`DTE_ADDR` 的值等于厂商 IOMMU 驱动的 `rk_mk_dte_v2` 对目录物理地址的编码 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:253]`，清 TLB 的命令在它之后。
