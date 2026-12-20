# Cluster 窗口的硬件事实与板上读数

寄存器的块内偏移、字段与三个窗口的总线、读通道号见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)
的"Cluster 窗口"与"AXI 总线与读通道号"两节。本文写本模块用到的结论与开发板读数。

## 开发板读数

`gpudiag vop2` 的读数（`Mpo` 为 0，两个 Cluster 都关着）：

- `SYS_STATUS0`（`0x060`）= `0x00001002`：bit8～11 全 0，CLUSTER0～3 都已上电，电源核对放行。
- `SYS_PD_CTRL`（`0x034`）= 0：固件没有关任何一个 Cluster 域。
- `CLUSTER_DLY_NUM`：`0x6F0` 与 `0x6F4` 读回 `0x04040404`。
- CLUSTER1～3 块内的窗口字段当时都关着，`gpudiag vop2` 没有单读 CLUSTER 块内的字段；打开窗口前按写清单把每个用到的
  字段都写全，不依赖寄存器初值。

## 行缓冲半块模式（AFBCD_CTRL bit7）

| 项 | 值 | 依据 |
|---|---|---|
| 寄存器 | `RK3568_CLUSTER_WIN_AFBCD_CTRL`，块内 `+0x6C` | 厂商 `rockchip_vop_reg.h` 的 CLUSTER 窗口基址 |
| 位 | bit7 = `HALF_BLOCK_EN` | 主线 `rockchip_vop2_reg.c` 的 `REG_FIELD(RK3568_CLUSTER_WIN_AFBCD_CTRL, 7, 7)` |
| 取值 | 0 = 全块，一条尾 16 行；1 = 半块，一条尾 8 行 | 主线 `rockchip_drm_vop2.c` 的注释与 `vop2_half_block_enable` |
| 线性要不要写 | 要。主线在进 AFBC 分支之前对 Cluster 窗口无条件写；非 90°/270° 旋转回 1 | 主线 `rockchip_drm_vop2.c` |
| 厂商内核 | 注释 "rk3588 should set half_block_en to 1 in line and tile mode"，所有窗口都写 | 厂商 `rockchip_drm_vop2.c` |

开发板实测（`DeskCluster` = 3）：第一个口换到 CLUSTER2 之后，Linkr 截图是桌面，但每 16 行仅有第 0～7 行有内容、
第 8～15 行全黑，内容的位置本身没错；取 x=100 一列的前 64 行（`.` 正常、`#` 黑）是
`........########........########........########........########`。三张间隔约 1 秒的截图逐像素相同，重启 GPU 设备后再换到
CLUSTER2 黑带照旧。

原因：换窗当时写的 13 笔里没有 `AFBCD_CTRL` 这一笔，bit7 停在复位值 0，行缓冲按全块（16 行一条尾）切，而实际仅有
半个缓冲被填满，后 8 行没有数据就是黑的（开发板实拍的 13 笔清单）`[推断]`，与"每 16 行丢 8 行"的周期吻合。

判据：补上这一笔（块内 `+0x6C`、掩码 `0x80`、值 `0x80`）之后，`DeskCluster` = 3 的扩展与复制模式截图上没有黑带，
与缺省（桌面在 ESMART2）逐区域一致。`DeskCluster` = 2 的黑带没有用 Pixio 目视核对过，按同一张写表推断一样，一并看。

同一寄存器里别的位都是 AFBC 分支自己的（格式码 `[6:2]`、RB 交换 bit9、UV 交换 bit10、块拆分 bit8、RK3576 的 PLD 偏移
bit16），本模块的掩码仅盖 bit7，不访问它们（主线 `rockchip_vop2_reg.c`）。

## AFBC 时的取值与板上读数

用户态的 AFBC 主表面缺省打开，桌面缺省按 AFBC 扫描；关闭写法见 [AFBC 主表面](../../../d3d-umd/present/afbc-primary/README.md)的"开关"一节。写表照主线
`vop2_plane_atomic_update` 的 AFBC 分支算，写之后逐笔读回，结果写内核日志（每帧翻页与叠加平面的写表各写一行），上板按日志判。
开发板实测（1920×1080，8 位桌面）：第一个口 CLUSTER2 的 `AFBCD_CTRL`（`0xFDD9146C`）为 `0xD4`、`CLUSTER_CTRL`（`0xFDD91500`）的 bit1 为 1，
第二个口 CLUSTER1 的 `0xFDD9126C` 与 `0xFDD91300` 相同；关闭 AFBC 时 `AFBCD_CTRL` 为 `0x00000080`。

| 项 | 1920×1080 | 3840×2160 | 依据 |
|---|---|---|---|
| 超块列数 Wb | 120（`0x78`） | 240（`0xF0`） | 缓冲宽 + 15 再除以 16；缓冲宽高必须等于源宽高 |
| 行距 | 7 680 | 15 360 | Wb × 64 字节（panfrost 的 WSI 行距，与内核核对分配时同一个式子） |
| `WIN_VIR` | `0x780` | `0xF00` | 行距 ÷ 4；AFBC 时硬件不用它，按原样写让字段确定 |
| `AFBCD_VIR_WIDTH` | `0x00780780` | `0x00F00F00` | `[31:16]` = 超块列数 ⌈(源宽 + 块内 x) ÷ 16⌉、`[15:0]` = 按分配宽对齐的像素宽；整幅时两者与按分配宽算相同 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3558-3559 的 pic_vir_width 与 tile_num 两个字段、ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8569、:8579、:8608-8609] |
| `AFBCD_PIC_SIZE` | `0x0437077F` | `0x086F0EFF` | 同 `WIN_ACT_INFO`：`(高−1) << 16 \| (宽−1)` |
| `AFBCD_CTRL` | `0xD4` | `0xD4` | 32 位：`(5\|0x10) << 2 \| 0x80`；10 位换成格式码 2，得 `0xC8` |
| `CLUSTER_CTRL` | `0x0003`／`0x2003` | 同左 | bit1 = AFBC 使能；总线位 CLUSTER1 为 0、CLUSTER2/3 为 1 |

上板判据（开发板判据第 2 步）：`gpudiag rphys` 读 CLUSTER1、CLUSTER2 的 `AFBCD_CTRL`（`0xFDD9126C`、`0xFDD9146C`）
为 `0xD4`（10 位主表面时为 `0xC8`），`CLUSTER_CTRL`（`0xFDD91300`、`0xFDD91500`）的 bit1 为 1。

CLUSTER0（目标 2 的桌面窗口）用同一张表：窗口块在 `0x1000`～`0x1100`（`AFBCD_CTRL` `0x106C`、`CLUSTER_CTRL` `0x1100`），
读通道号 2/3、总线 0 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1120-1140]。
这几格的开发板读数还没有取过（目标 2 未上板验证）；上板判据是同一组读数换成 `0xFDD91000` 起的绝对地址，AFBC 主表面时
`AFBCD_CTRL` 为 `0xD4`、`CLUSTER_CTRL` 的 bit1 为 1，`WIN_CTRL2` 为 `0x62`。

## 3840×2160 时与厂商内核的对照

厂商内核给 Cluster 窗口的写法在 `vop2_win_atomic_update`（AFBC 分支、缩放与 `CLUSTER_CTRL` 几笔）
[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8558-8640、:8730-8771]。代入第二个口的桌面：CLUSTER1，缓冲 3840×2160
ARGB8888，整幅 1:1 扫到 (0,0)，修饰符 `0x0800000000000051`（ARM AFBC、16×16 超块、YTR、稀疏
[参考: mesa/src/mesa-b/include/drm-uapi/drm_fourcc.h:1205、:1222、:1233、:1254]），不旋转。本驱动一列取自写表的算式；"板上"一列是开发板实测
（第二个口画面只占上半屏时的读回，AFBC 一组 `0x1250`～`0x126C` 当时没有读）。

| 寄存器 | 厂商取值与依据 | 本驱动（改前） | 板上 |
|---|---|---|---|
| `WIN_CTRL1` `0x1204` | 两个缩放模式 0；`vsd_yrgb_gt2`/`gt4`（bit28/29）按本次缩放写，1:1 为 0 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3737-3742；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3622-3623] | 掩码只盖 `[15:12]`，不隔行取时 bit28/29 不写 | `0x10000000`（GT2 留着） |
| `WIN_VIR` `0x1218` | 头表行距 ALIGN(3840,16) ÷ 16 × 16 = `0xF00` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8579、:8734] | `0xF00` | `0xF00` |
| `WIN_ACT_INFO`、`WIN_DSP_INFO` | (高−1) << 16 \| (宽−1)：源 3840×2160 与目标 3840×2160 都是 `0x086F0EFF`（源宽高取源矩形、目标宽高取目标矩形 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8413-8414、:8421、:8443]，算式 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8498-8499]，写入 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8739-8740]） | 同 | 同 |
| `WIN_DSP_ST`、`SCL_FACTOR_YRGB` | 0（1:1 时缩放因子写 0 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3464]） | 0 | 0 |
| `TRANSFORM_OFFSET` `0x123C` | 0（不旋转、半块、源在 (0,0) [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3381-3393]）。源左上不在超块边界时写块内偏移 `(块内 x \| (块内 y << 16))`：普通方向、半块下取 `act_xoffset & 0xF` 与 `act_yoffset & 0x7` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3381-3395] | 0 | 0 |
| `AFBCD_OUTPUT_CTRL` `0x1250` | bit4 `auto_gating_en` = 1：厂商只在 RK3568 上写 0，其余型号写 1 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8590-8593]；字段位置 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3553] | `0x10` | 未读 |
| `AFBCD_ROTATE_MODE` `0x1254` | 0：四位依次是 `rotate_90`、`rotate_270`、`xmirror`、`ymirror` [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3563-3566]，按平面的旋转与镜像取值 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7696-7699]、写入 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8610-8613]，不旋转不镜像时四位都是 0 | 0 | 未读 |
| `AFBCD_VIR_WIDTH` `0x125C` | `[31:16]` 超块列数 240、`[15:0]` 3840 = `0x00F00F00` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8569、:8608] | `0x00F00F00` | 未读 |
| `AFBCD_PIC_SIZE` `0x1260` | 写 `act_info`，与 `WIN_ACT_INFO` 同值 `0x086F0EFF` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8601；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3557] | 同 | 未读 |
| `AFBCD_PIC_OFFSET`、`AFBCD_DSP_OFFSET` | 0：`pic_offset` = 源 x \| (源 y << 16)（RK3588 不走 `is_vop3` 一支），`dsp_offset` = 目标 x \| (目标 y << 16) [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8603-8607；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3560-3561]；源与目标都在 (0,0) | 0 | 未读 |
| `AFBCD_CTRL` `0x126C` | `[6:2]` 格式码按缓冲格式取（`vop2_convert_afbc_format`：ARGB8888 一族为 5，ARGB2101010 一族为 2）\| YTR 0x10，半块 bit7 = 1、块拆分 bit8 = 0、RB/UV 交换（bit9/bit10）对这几种 RGB 格式为 0：8 位 `0xD4`，10 位 `0xC8` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:200-208、:2759-2772、:2904-2930、:3228-3238、:8562-8565、:8580-8588] | 8 位 `0xD4`、10 位 `0xC8` | 未读（写组日志的现值 `0xD4`；10 位桌面开发板实测读回 `0xC8`） |
| `CLUSTER_CTRL` `0x1300` | 使能、AFBC 使能、行缓冲模式 0、总线号 0（CLUSTER1 的 `axi_id`）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3426-3433；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6112]；另写 bit31 `frm_reset_en` | `0x3`（bit31 不写，见 design.md"行缓冲模式与 AFBC 帧复位位"） | `0x3` |

结论：

- 除 `frm_reset_en` 外，只有 `WIN_CTRL1` 与厂商不同。AFBC 解码的各字段（块大小、半块、头地址、超块数、`pic_vir_width`、
  `pic_size`、`dsp_offset`）与厂商一致；2560×1440（`0x00A00A00`、`0x059F09FF`）与 1920×1080（`0x00780780`、`0x0437077F`）
  两次绑定的写组日志同样一致（开发板实测）。
- `WIN_CTRL1` 的 bit28 是竖向隔 1 行取（`vsd_yrgb_gt2`）：窗口每隔一行取一行，2160 行的输出只用了一半的源行，整幅画面被压进
  上半屏 `[推断]`，与"全屏被缩放到只有上半部分"一致。来历（开发板实测）：第二个口一度换到 720×480，2560×1440 的桌面缩到
  720×404，源高超过目标高 2 倍，写表置 GT2（`0x1000A000`，掩码 `0x1000F000`）；之后不再隔行取，写表的掩码只剩 `0x0000F000`，
  `0x1000A000 -> 0x10005000`、`0x10000000 -> 0x10000000`，GT2 一直留着，重启 GPU 设备也不清（寄存器不复位，绑定与翻页的写表
  掩码相同）。桌面回 ESMART0 后画面正常：ESMART0 不读 CLUSTER1 的寄存器。
- 第一个口 CLUSTER2 1920×1080 一直正常：它从没有隔行取过，读回 `0x1404` = 0，与厂商一致。
- 现在 Cluster 的两张写表（线性与 AFBC，桌面与叠加窗口共用）的 `WIN_CTRL1` 一笔总盖 bit28/29（掩码 `0x3000F000`），不隔行取时
  写 0；桌面表排好之后 `RkgDispCalcDeskClCtrl1` 再核一次。厂商取值放在纯函数 `RkgDispCalcClAfbcRef`（窗口、宽高、格式、修饰符、
  旋转 → 15 项），桌面 AFBC 表整幅 1:1 时按缓冲的格式与它逐项比，不符时写一行
  `disp.vop2: window <w> afbc table <W>x<H> format <f>: <字段> @0x… is 0x… in bits 0x…, the vendor driver writes 0x…`。

## 窗口延迟

`0x6F0` 是 CLUSTER0/1、`0x6F4` 是 CLUSTER2/3 的窗口延迟，按"每窗一字节、win0 在低字节"解释 `[推断]`。
Linux 给每个 Cluster 写 4，开发板实测两处整字都是 `0x04040404`，每窗那一字节已经是 4。

本驱动的写表不动这几个寄存器：每窗一字节的布局没有在板上逐字节核对过，写错会改到别的窗口的延迟。打开 Cluster 之前
不写，读回核对也不含它。以后要写时，先单独核对布局，再仅改本窗那一字节。

## 缩放

Cluster 仅写亮度一组：`SCL_FACTOR_YRGB`（12 位小数，1:1 写 0）与 `WIN_CTRL1` 的两个模式位（`[13:12]` 水平、
`[15:14]` 垂直，1 = 放大、2 = 缩小）。滤波位与色度设置 Cluster 窗口没有（主线对 Cluster 跳过），倍率上限 4 倍，
超出 1/4～4 的请求拒绝 见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 的缩放一节。
