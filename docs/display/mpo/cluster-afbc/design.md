# Cluster 窗口写表的设计

写表仅算不写：函数给出"块内偏移 + 掩码 + 值"的清单，寄存器的写与提交归调用方，与桌面窗口同一笔 `CFG_DONE` 提交。
寄存器的位定义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)的"Cluster 窗口"一节。

两张打开表：线性打开的 13 笔（`RkgDispCalcMpoClusterOpenWrites`）、AFBC 打开的 20 笔
（`RkgDispCalcMpoClusterAfbcWrites`）；另有关窗口的两笔（`RkgDispCalcMpoClusterCloseWrites`）。
写表只给要写的笔；执行侧的读回按写组逐笔比（`RkgDispVop2GroupCheck`，`driver/dispout_vop2.c`），比的是同一寄存器最后一笔写进去的整字。

## 打开的写清单

13 笔，顺序如下；全是影子寄存器，组内顺序不影响结果，使能放最后是本项目写窗口的固定做法（照光标与 Esmart 写表）：

| 笔 | 寄存器（块内偏移） | 掩码 | 值 |
|---|---|---|---|
| 0 | `WIN_CTRL0`（+0x00） | `[5:1]` 格式 | VOP2 格式码：线性表只收 21、22、32 三种 32 位 RGB，都是 ARGB8888 = 0；10 位只走下面的 AFBC 表 |
| 1 | `WIN_CTRL1`（+0x04） | `0x3000F00C`（`[15:12]`、`[3:2]`、bit28、bit29） | 两个缩放模式位（1 = 放大、2 = 缩小、0 = 1:1）；横向放大的双三次系数 `[3:2]`（`bic_coe_sel`）每次都写 0（PRECISE），横向放大的滤波由硬件固定为双三次（[叠加平面的滤波](../filter/platform.md)）；竖向隔行取位 GT2（bit28）、GT4（bit29）按本次缩放写，不隔行取时写 0（理由见下文"隔行取位每次都写"） |
| 2 | `WIN_CTRL2`（+0x08） | `0x1EF`（`[8:5]`、`[3:0]`） | 读通道号 `[3:0]` YRGB、`[8:5]` UV |
| 3 | `WIN_YRGB_MST`（+0x10） | 整字 | 扫描地址 |
| 4 | `WIN_VIR`（+0x18） | 整字 | 行距 ÷ 4 |
| 5～7 | `WIN_ACT_INFO`/`WIN_DSP_INFO`/`WIN_DSP_ST`（+0x20/+0x24/+0x28） | 整字 | 与 Esmart 同口径 |
| 8 | `WIN_SCL_FACTOR_YRGB`（+0x30） | 整字 | 12 位小数的因子，1:1 写 0 |
| 9 | `WIN_TRANSFORM_OFFSET`（+0x3C） | 整字 | 0（线性，AFBC 才用它） |
| 10 | `AFBCD_CTRL`（+0x6C） | bit7（`0x80`） | `0x80`：行缓冲半块模式，一条尾 8 行 |
| 11 | `CLUSTER_CTRL`（+0x100） | `0x20F3` | bit0 置 1、bit1（AFBC）清 0、`[7:4]` 行缓冲写 0、bit13 写总线号 |
| 12 | `WIN_CTRL0`（+0x00） | bit0 + bit14 | 使能置 1；RB 交换位（bit14）与它并成这一笔 |

行缓冲半块那一笔放在第 10 位、使能笔之前。关着的表与打开表出自同一个构造（`RkgDispMpoClOpenTable`），使能位由构造按
`On` = 0 直接写 0，不按笔的位置清位。

隔行取位每次都写：线性与 AFBC 两张表（桌面与叠加窗口共用）的 `WIN_CTRL1` 一笔，掩码总含 GT2、GT4，值取本次的隔行取档位，
不隔行取时两位写 0。厂商内核与主线每次更新窗口都按本次缩放写这两位
[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3737-3742、ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:605-606]。
只在隔行取时才盖这两位的话，读改写会把上一次隔行取写进的 1 留在寄存器里，窗口每隔一行取一行、画面只占上半屏（开发板实测：
CLUSTER1 桌面一次缩小置了 GT2，之后 3840×2160 1:1 读回 `0x10000000`）。同一个 Cluster 窗口之后换作叠加窗口时同样会继承
这一位；叠加窗口不隔行取（传 0），写表照样把两位写 0。

## AFBC 的写清单

20 笔（`RKG_DISP_MPO_CL_AFBC_WRITES`）。前 10 笔与线性表同口径，中间七笔是 AFBC 解码自己的寄存器，
行缓冲半块位与 AFBC 格式码并进 `AFBCD_CTRL` 那一笔，最后两笔仍是使能笔：

| 笔 | 寄存器（块内偏移） | 掩码 | AFBC 时的值 |
|---|---|---|---|
| 0 | `WIN_CTRL0`（+0x00） | `[5:1]`（`0x3E`） | 32 位三种写 0（ARGB8888），10 位写 3（XRGB101010）；字段值 3，寄存器里是 `0x06`（写表的值预先左移一位） |
| 1 | `WIN_CTRL1`（+0x04） | `0x3000F00C` | 两个缩放模式位、双三次系数 `[3:2]`（写 0）与两个隔行取位，口径同线性表 |
| 2 | `WIN_CTRL2`（+0x08） | `0x1EF` | 读通道号，口径同线性表 |
| 3 | `WIN_YRGB_MST`（+0x10） | 整字 | 缓冲基址 |
| 4 | `WIN_VIR`（+0x18） | `[15:0]` | `Pitch ÷ 4` = Wb × 16（AFBC 时硬件不用它，按原样写让字段确定） |
| 5～7 | `ACT_INFO`/`DSP_INFO`/`DSP_ST`（+0x20/+0x24/+0x28） | 整字 | 口径同线性表 |
| 8 | `SCL_FACTOR_YRGB`（+0x30） | 整字 | 口径同线性表 |
| 9 | `TRANSFORM_OFFSET`（+0x3C） | 整字 | 块内偏移：`块内 x \| (块内 y << 16)`，块内 x = 源左 ÷ 16 的余数、块内 y = 源上 ÷ 8 的余数（行缓冲半块模式一条超块 8 行）；源左上落在超块边界时为 0 |
| 10 | `AFBCD_OUTPUT_CTRL`（+0x50） | bit4（`0x10`） | `0x10`：RK3588 上这一位是"关自动门控"，开 AFBC 时写 1 |
| 11 | `AFBCD_ROTATE_MODE`（+0x54） | `[3:0]`（`0xF`） | 0 |
| 12 | `AFBCD_HDR_PTR`（+0x58） | 整字 | 缓冲基址（与 `WIN_YRGB_MST` 同值） |
| 13 | `AFBCD_VIR_WIDTH`（+0x5C） | 整字 | `[31:16]` = 超块列数 ⌈(源宽 + 块内 x) ÷ 16⌉、`[15:0]` = 按分配宽对齐的像素宽；整幅 1920×1080 为 `0x00780780`，1000 宽的源在 1920 宽的分配里为 `0x003F0780` |
| 14 | `AFBCD_PIC_SIZE`（+0x60） | 整字 | 同 `WIN_ACT_INFO`，按源矩形宽高写；整幅 1920×1080 为 `0x0437077F`，裁剪 1280×720 为 `0x02CF04FF` |
| 15 | `AFBCD_PIC_OFFSET`（+0x64） | 整字 | 源矩形 x \| (源矩形 y << 16)；(64,32) 为 `0x00200040`，整幅为 0 |
| 16 | `AFBCD_DSP_OFFSET`（+0x68） | 整字 | 目标 x \| (目标 y << 16)，与 `WIN_DSP_ST` 同值 |
| 17 | `AFBCD_CTRL`（+0x6C） | `[10:2]`（`0x7FC`） | AFBC 格式码 `[6:2]` 加行缓冲半块 bit7（`0x80`）；32 位 `0xD4`、10 位 `0xC8` |
| 18 | `CLUSTER_CTRL`（+0x100） | `0x20F3` | bit0 = 1、bit1（AFBC）= 1、`[7:4]` = 0、bit13 = 总线号 |
| 19 | `WIN_CTRL0`（+0x00） | `0x4001` | 使能 bit0 = 1；RB 交换位（bit14）与它并成这一笔 |


字段取值：

- **格式码**：`WIN_CTRL0` 的 `[5:1]` 是线性格式码（32 位三种 = ARGB8888 = 0，10 位 = XRGB101010 = 3），
  `AFBCD_CTRL` 的 `[6:2]` 是 AFBC 格式码（ARGB8888 = 5、ARGB2101010 = 2）。本驱动只认一种修饰符
  `0x0800000000000051`（16×16|YTR|SPARSE），它带 YTR，因此 AFBC 格式码恒置 bit4（`0x10`）：
  32 位 `(5|0x10) << 2 | 0x80` = `0xD4`，10 位 `(2|0x10) << 2 | 0x80` = `0xC8`。
- **红蓝交换**：内核格式 21、22、35 写 0，32、31 写 1，与线性表同一张映射，只是 10 位的这一位差
  32 位格式那一档。对应关系按 Linux 的 ABGR 一族与 D3D 的 A8B8G8R8、A2B10G10R10 对齐 [推断]（位定义见
  [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)）。
- **超块与行距**：分配的超块列数 Wb = ⌈分配宽 ÷ 16⌉、行距 = Wb × 64 字节（panfrost 的 WSI 行距），不随源矩形改变；
  `WIN_VIR` = Wb × 16、`AFBCD_VIR_WIDTH` 的 `[15:0]` 也是 Wb × 16（按 16 对齐的分配宽）。
  1920×1080：Wb = 120，`0x00780780`；3840×2160：Wb = 240，`0x00F00F00`。
  行距不从调用方收：收进来就要与 Wb × 64 再核一次，两处算式一致才能用，本表自己算（内核核对分配时算的是同一个式子）。
  按源矩形算的只有 `AFBCD_VIR_WIDTH` 的 `[31:16]`（超块列数 ⌈(源宽 + 块内 x) ÷ 16⌉）与 `TRANSFORM_OFFSET`
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8569、:8609]。
- **裁剪网格**：源矩形只要求在分配之内（左、上非负，右、下不越出分配宽高）。右、下不要求落在超块边界，
  分配自己的尾块可以不足 16 像素；左、上不落在超块边界时由 `TRANSFORM_OFFSET` 的块内偏移补足，头表地址与行距不变。
  TRM 的 Crop 一节（7.4.1.9）列出裁剪要给的几个参数：源基址、`Vir_stride`、实际宽高与 `Act_x_offset`/`Act_y_offset`，
  末尾一句按字面是要求 AFBCD 编码层的实际宽高都按 16 像素对齐
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1321-1335]；紧接着的 Cluster 约束第 1 条要求的是**虚拟**宽高按
  16 对齐、按 16 对齐后的实际宽不超过 4096 或 2048 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1339]，本表按这一条：
  虚拟宽高就是分配宽高，按超块对齐（`WIN_VIR` 与 `AFBCD_VIR_WIDTH` 的 `[15:0]` 都是 Wb × 16，见上面"超块与行距"）。
  实际宽高与偏移不限不是 TRM 明说：按参考实现，厂商内核与主线对 RK3588 都不判源矩形的对齐
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8558-8609] [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1134-1177]；
  开发板实测的请求（第一个口层 0、窗口 CLUSTER2，源矩形 1920×1080；分配高按超块 16 对齐推定为 1088 行）被按 16 像素
  边界判的规则拒掉，本表按同一个源放行。
  核对与写表共用 `RkgDispMpoAfbcSource`；越出分配、或隔行取时源的顶边不合取行步长时，核对拒绝，
  写表回 `RKG_DISP_MPO_CL_REJ_LAYOUT`，一笔不写。隔行取的两条来自 TRM 的 Cluster 约束第 9、10 条：
  隔 3 行取（`yrgb_vsd_gt4`）时源的 y 偏移是 4 的倍数、隔 1 行取时是 2 的倍数
  [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1357-1358]，本表按块内 y 的余数判，字段 `SrcRect.top`。
- **起点与尺寸**：`AFBCD_PIC_OFFSET` 按厂商内核的位布局写源 x 到低 16 位、源 y 到高 16 位。厂商代码把
  `src->x1 >> 16` 与定点坐标 `src->y1` 按位或；`src->y1` 已是 y × 65536，因此最终整字是 `x | (y << 16)`，
  不是把像素 y 放在低 16 位 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8568、:8603-8606]。
  主线的相应表达式见 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1427-1434]；本表不采用"y 在低 16 位"的读法。
  `AFBCD_PIC_SIZE` 与 `WIN_ACT_INFO` 按源矩形宽、高各减 1 写，缩放按源矩形到目标矩形算。
- **块内偏移**：`TRANSFORM_OFFSET` = 块内 x | (块内 y << 16)。普通方向、行缓冲半块模式下厂商内核取
  `act_xoffset & 0xF` 与 `act_yoffset & 0x7`（半块一条超块 8 行）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3381-3395]，
  本表照它写；源左上落在 16×16 超块边界时整字为 0，与改前逐笔相同。垂直翻转与镜像本表仍不收（见下一条）。
- **翻转与旋转**：`AFBCD_ROTATE_MODE` 的四位（旋转、X 镜像、Y 镜像）整字写 0，核对也拒带翻转位的平面：
  层 0 无论线性还是 AFBC 都在 `RkgDispMpoLayer0Rects` 里拒（字段 `Flags`），Cluster 上的叠加平面在
  `RkgDispMpoPlaneTable` 里拒（字段 `Flags`）。按厂商内核，Y 镜像时块内 y 取的是
  `(bottom_crop_line_num - act_yoffset) & 0x7`（`bottom_crop_line_num` 由源高与分配高的余数算出）
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3359-3371]，本表没有镜像位，因此不写这一支；
  将来要收翻转，`TRANSFORM_OFFSET` 与 `PIC_OFFSET` 两格要一起改（Y 镜像的源起点不在 `PIC_OFFSET` 的低半部）。
- **地址与长度**：只核基址：本表只判基址 < 4 GiB（`RKG_DISP_PA_MAX`），整块总长由光圈段的分配范围核对保证
  （驻留区间在 1 GiB 光圈内）。`WIN_YRGB_MST` 与 `AFBCD_HDR_PTR` 始终是分配基址，不叠加源偏移。
- **每帧两笔**：`WIN_YRGB_MST`（块内 +0x10）与 `AFBCD_HDR_PTR`（+0x58），两笔同一笔 `CFG_DONE` 提交
  （偏移常量 `RKG_DISP_MPO_CL_YRGB_MST_OFF` 与 `RKG_DISP_MPO_CL_HDR_PTR_OFF`）。翻页稳态就是这三笔
  （`RkgDispCalcBaseWriteTableLayout` 的 AFBC 清单），见下面"翻页与布局切换"。

## 从 AFBC 换回线性

没有专用的退回写表，两处都按线性打开表整张写：

- 蓝屏：Enable 把清单里的各口窗口切到线性的蓝屏缓冲，写线性整表（[蓝屏画面的设计](../../boot-bugcheck/bugcheck-screen/design.md)）。
- 停机交回保留第二个口：第二个口的桌面布局（`DeskState[1]`）是 AFBC 时，先经 `RkgDispSwitchDesk` 按固件帧缓冲的宽、高与
  行距把 CLUSTER1 整张写成线性并读回确认，再只写地址（`driver/dispout_post.c`）。

整张线性表清 `CLUSTER_CTRL` 的 AFBC 位，写格式、行距与几何；`AFBCD_CTRL` 只写行缓冲半块位（bit7），AFBC 格式码留着：
AFBC 使能位关掉之后解码器不看它，下次按 AFBC 表打开时同一张表会再写一遍。

## 目标 2 的桌面窗口（CLUSTER0）

目标 2（DP）的桌面窗口是 CLUSTER0，归 VP0。它的窗口块、字段、读通道号规则与 CLUSTER1～3 相同，因此上面两张打开表
（线性 13 笔与 AFBC 20 笔）直接接 CLUSTER0，不另写一份：

- 总线 0、读通道号 2/3 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1120-1140
  的 Cluster0-win0]；电源位是父域的 bit8（`SYS_STATUS0`），与 CLUSTER1～3 的"父域 + 本域"两步核对同一个函数。
- 点亮 VP0（`RkgDispDpLightUp`）在有扫描地址时按这块缓冲的布局开窗口：AFBC 写 20 笔、线性写 13 笔。AFBC 的 20 笔与
  混合级 4 笔单独一笔 `CFG_DONE` 提交（时钟、时序与后处理那一组 14 笔，两组都不超过 32 笔）；线性仍是 31 笔一组。
- 每帧翻页（`RkgDispFlipDp`）按分配记录的布局写整张表：写进的地址进 `WIN_YRGB_MST` 与 `AFBCD_HDR_PTR`，混合级四笔与
  窗口同一笔提交。分配记录读不到时按提交模式、线性写。
- 这块缓冲的布局、格式、分配宽高与行距由翻页写成之后记进一张记录（`RkgDispFlipDpSurface`，声明在 `dispout_scan_k.h`、
  实现在 `dispout_dpsurf.c`），点亮写窗口之前按扫描地址取回。没有记录时点亮按线性、提交模式的宽高与主表面行距写，与
  改动前相同。
- 叠加池不含 CLUSTER0：池的布局表只有 CLUSTER1～3 与四个 Esmart 窗口，`RkgDispCalcMpoWinIsCluster` 认 CLUSTER0 只
  影响窗口表本身，不影响池与能力查询的结论。两个口的桌面/叠加窗口记录（`DeskWin`、池）也不含 CLUSTER0，
  `RkgDispCalcAfbcScanout` 与 `RkgDispCalcAfbcOverlayScanout` 的集合仍是 CLUSTER1～3。

## 写表的执行

写表只给"偏移 + 掩码 + 值"，执行侧逐笔读改写：读现值，只改掩码里的位。窗口寄存器是影子寄存器，本口的 `CFG_DONE`
被取走之前，读到的是已生效的旧值，不是同一批刚写进去的值（开发板实测：第二个口写 MST 之后轮询 3 次、24 ms，读回才等于
新地址）。同一张表对同一寄存器写两笔时，后一笔因此不能以读到的值为底：

- 打开的两张表都对 `WIN_CTRL0` 写两笔：第 0 笔写格式码 `[5:1]`，最后一笔写使能 bit0 与红蓝交换 bit14。
- 后一笔以读到的旧值为底时，会把第 0 笔写进去的格式码改回旧值。8 位格式的格式码与旧值都是 0，结果看不出差别。
  8 位 AFBC 桌面换成 10 位时，开发板实测 `WIN_CTRL0` 读回 `0x00004001`（`[5:1]` = 0、bit14 = 1），`AFBCD_CTRL` 读回 `0xC8`；
  10 位换回 8 位时，格式码反过来停在 3。
- 执行侧经 VOP2 访问层的 `RkgDispVop2WriteTable` 写表：读改写的底值取软件缓存，同一寄存器的后一笔取到前一笔写进去的
  值（缓存的区间与规则见[第一个口接管的设计 › VOP2 寄存器访问层与软件缓存](../../scanout/port0-takeover/design.md#VOP2%20寄存器访问层与软件缓存)）。
  格式 31 的 AFBC 表写完、提交之后，`WIN_CTRL0` 是 `0x00004007`，第 0 笔（格式码）与第 19 笔（使能与 RB 交换）的位都在。
- 桌面整张表（`RkgDispVop2IssueLayerWrites`，每帧翻页与慢路径共用）、第二个口绑定桌面（`RkgDispLayerBindCommon`，读回
  比对取同一寄存器最后一笔写进去的整字）与叠加平面的翻页清单（`RkgDispMpoFlipEmit`）都这样执行。
- 第一个口接管换窗（`RkgDispPort0DeskSwitchTo`）与换模式第 6 步（`driver/dispout_mode.c` 的第一个口图层）仍按读到的值逐笔
  读改写。换模式第 6 步只写 8 位线性表，格式码是 0，结果相同；接管换窗按 10 位格式打开 AFBC 表时会出现上面的问题，
  格式码那一笔会被使能笔按旧值覆盖。

## 翻页与布局切换

两个口的桌面窗口每笔翻页按本口的窗口描述与这块缓冲写整张表，布局随缓冲（判据见
[翻页 › 桌面窗口：一份描述、一个写点](../../scanout/flip/design.md#桌面窗口：一份描述、一个写点)）：

- AFBC 缓冲：写上面那张 20 笔的 AFBC 表，本帧地址写进 `WIN_YRGB_MST` 与 `AFBCD_HDR_PTR`，使能笔在最后，与本帧地址
  同一笔 `CFG_DONE`（每帧路径 `RkgDispIssueDeskTable`，慢路径 `RkgDispSwitchDesk`；排表 `RkgDispVop2DeskTableWrites`）。
  读通道号取池的同一张表，电源核对读 `SYS_STATUS0` 实值。线性进 AFBC、8 位与 10 位互换都随表写，不另作判定。
- 线性缓冲：写整张线性表（Cluster 13 笔、Esmart 11 笔），同样与本帧地址同一笔 `CFG_DONE`。整张表自己写 `WIN_VIR`
  （AFBC 取 Wb × 16、线性取缓冲行距）。源矩形、目标矩形与缩放与 AFBC 表一样取本口的窗口几何记录：带缩放的口退回线性
  （多平面叠加关掉后回到单层、换模式后第一次是线性翻页）时仍按缩放显示。
- 不写（`HOLD`）：AFBC 缓冲遇到 Esmart 桌面、宽高与窗口描述不等、布局值不认识。这一笔不写这个口，要写的口都不写时
  把地址记成已扫、仍然报完成，每口每种原因第一次写一行。
- 只写地址：窗口不归本驱动描述（第一个口沿用固件窗口、第二个口的桌面未绑定）且缓冲是线性时，线性一笔 `WIN_YRGB_MST`；
  休眠恢复写回上一次地址时按记下的布局，AFBC 另写 `AFBCD_HDR_PTR`。
- 绑定桌面与第一个口换窗：本口当前布局是 AFBC 时，缓冲宽高等于新几何的源宽高才按上面 20 笔 AFBC 表打开；不等时
  零写入、等下一帧并写原因。判断用纯函数 `RkgDispCalcDeskOpenPlan`（布局 × 宽高相等与否 × 端口）。换模式第 6 步
  只关窗口、记描述，由翻页按 AFBC 表或线性表重开。
- 各入口写线性表与 AFBC 表时的源矩形、目标矩形与缩放取同一份窗口几何，见下一节。

每口写成之后把布局与格式记进 `Disp->Desk.DeskState[Port]`（低 16 位布局、高 16 位格式，`InterlockedExchange` 写；
0 = 未记录，按线性、格式与本帧相同处理；线性重开窗口记 21，即 ARGB8888）。休眠恢复写回上一次地址时按这个记录
选只写地址的清单：AFBC 两笔加本口 `CFG_DONE`、线性一笔加本口 `CFG_DONE`（`RkgDispSwitchDesk` 的只写地址一支）；
写固件帧缓冲一律按线性。每口第一次切到 AFBC、
第一次切回线性各写一行日志，之后只计数。

整张表写成的日志：每帧翻页在 DIRQL 写表，`GpuLog` 在 DIRQL 丢弃日志；这一行由垂直同步 DPC 补写（`dispout_flip.c` 的
`RkgDispFlipDeskWatch`，判定是纯函数 `RkgDispCalcDeskTableNote`）。整张表写成时（每帧路径发出、慢路径读回确认、翻页之外的
重写）记下描述的提交号与这块缓冲；DPC 对每份描述写一行
`disp.flip: port <口> window description of commit #<n>: the whole window table is written by a flip (buffer <W>x<H> pitch <P>
layout <afbc|linear>, desktop window <w>)`。第二个口的描述在 DPC 第一次看到它之后 2000 ms 仍没写成时写一行
`port 1 window description … not written after <ms> ms (last whole table written for commit #<n>); the last flip that skipped
it: <原因>`；第一个口的这一行由原有的 2 秒守护写。第二个口没绑桌面时不看（绑定自己写窗口与日志）。

## 桌面窗口的窗口几何与缩放

桌面窗口的三张表（Esmart 11 笔、线性 Cluster 13 笔、AFBC 20 笔）用同一份窗口几何（`RKG_DISP_WIN_GEOM`：源宽高、源行距、
本口有效区与缩放计划）。AFBC 表只换格式、AFBC 解码与地址那几格；源矩形、目标矩形与缩放系数取自同一处，带缩放时三张表写出的
几何与缩放格逐格相同。

按源矩形写的格：AFBC 解码从分配中的源矩形起点取数，有效尺寸是源矩形尺寸，不再要求源等于整份分配。

- `WIN_ACT_INFO` 与 `AFBCD_PIC_SIZE`：源矩形宽高。主线 `AFBC_PIC_SIZE` 写的就是源的 `act_info`
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1340、:1429]。
- `AFBCD_VIR_WIDTH` 的 `[31:16]`（超块列数）按源矩形、`[15:0]` 与 `WIN_VIR` 按分配宽算
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8569、:8579、:8608-8609；:3381-3395 的块内偏移]。
- `WIN_YRGB_MST` 与 `AFBCD_HDR_PTR`：分配基址；`AFBCD_PIC_OFFSET` 写源矩形 x | (源矩形 y << 16)；
  `TRANSFORM_OFFSET` 写两个块内偏移（源左上落在超块边界时为 0）。

按目标矩形写的格：

- `WIN_DSP_INFO`：目标矩形的宽高；`WIN_DSP_ST` 与 `AFBCD_DSP_OFFSET`：目标矩形的左上角
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1341、:1432、:1472-1473]。
- `WIN_SCL_FACTOR_YRGB`、`WIN_CTRL1` 的两个缩放模式与隔行取位：按源与目标矩形算，算式与线性表相同
  （`RkgDispCalcScaleFactor`，竖向按隔行取之后的源高）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1468]。
- `WIN_CTRL1` 的隔行取位 bit28（GT2）与 bit29（GT4）每次都写：线性表与 AFBC 表本身的 `WIN_CTRL1` 一笔掩码已是 `0x3000F00C`
  （见"打开的写清单"之后的"隔行取位每次都写"），值取写表的计算结果，不隔行取时 bit28/29 为 0；叠加平面的两张 Cluster 写表
  不隔行取（传 0），同样把两位写 0，不留下桌面置的 GT2。桌面窗口的三处入口都经 `RkgDispVop2WinTable` 排表，Cluster 的两张表
  排好之后再由纯函数 `RkgDispCalcDeskClCtrl1` 核一次，保证桌面写入的 `WIN_CTRL1` 一笔掩码含这两位（开发板实测与分析见
  [platform](platform.md)"3840×2160 时与厂商内核的对照"）。
- AFBC 表是整幅 1:1 扫到 (0,0) 时，`RkgDispVop2WinTable` 再拿它与厂商取值逐项比（`RkgDispCalcClAfbcRef`、
  `RkgDispCalcClAfbcRefCheck`，格式取缓冲的格式，修饰符取用户态 AFBC 主表面的 `0x0800000000000051`）。厂商取值的
  `AFBCD_CTRL` 格式码按格式取（`vop2_convert_afbc_format`）：A8R8G8B8、X8R8G8B8、A8B8G8R8 为 5，A2R10G10B10、A2B10G10R10
  为 2，与写表的 AFBC 格式码同一张映射，因此 10 位桌面的 `0xC8` 与厂商相符，不误报；`AFBCD_CTRL` 的 RB/UV 交换位对这五种格式
  都是 0（A8B8G8R8、A2B10G10R10 的红蓝交换在 `WIN_CTRL0` bit14，不在比对之内）
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2759-2772、:2904-2930]。不符时每个窗口第一次写一行
  `disp.vop2: window <w> afbc table <W>x<H> format <f>: <字段> @0x… is 0x… in bits 0x…, the vendor driver writes 0x…`，
  之后只计数；表仍然写入。`CLUSTER_CTRL` 的 `frm_reset_en` 不在比对之内（见"行缓冲模式与 AFBC 帧复位位"）。

填法（三张表同一套口径：屏宽高取本口有效区，源取几何的源宽高，目标矩形取缩放计划的矩形，隔行取取计划的档位）：

- Esmart 11 笔：`RkgDispCalcLayerWindowWrites` 直接收窗口几何。
- 线性 Cluster 13 笔：纯函数 `RkgDispCalcDeskLinearGeom` 由窗口几何填写表的几何入参（行距、本口有效区、源矩形
  (0, 0, 源宽, 源高)、目标矩形的左上角与右下角、隔行取）。写表按左上角写 `WIN_DSP_ST`、按右下角减左上角写 `WIN_DSP_INFO` 与
  缩放因子：居中与保持宽高比时左上角不在原点（源 1280×1024 在 1920×1080 上保持宽高比，目标矩形 (285, 0, 1350, 1080)，
  `WIN_DSP_ST` = `0x0000011D`、`WIN_DSP_INFO` = `0x04370545`）。第一个口 CLUSTER2 桌面换模式第 6 步的两张全量表
  （`dispout_mpo_calc.c`）按同一口径填。
- AFBC 20 笔：纯函数 `RkgDispCalcDeskAfbcGeom` 由窗口几何填几何入参，另加分配宽高；桌面几何的源左上为 (0,0)。
  多平面叠加翻页由 `RkgDispMpoFlipPlane` 直接搬平面的完整源矩形，因此也填非零左上。

各入口的几何来源：

| 入口 | 几何来源 |
|---|---|
| 翻页与慢路径写整张表（`RkgDispVop2DeskTableWrites`，线性表与 AFBC 表都经这里；多平面叠加关掉之后回到单层、换模式之后的那一次翻页、AFBC 与线性之间换布局） | 本口的窗口几何记录（见下）；记录的源宽高与窗口记录（`Port0Win`/`Port1Win`）不同或没有记录时，按窗口记录的源宽高 1:1 |
| 翻页写整张表，层 0 带缩放的那一支（`RkgDispVop2DeskTableWritesL0`） | 层 0 平面复合后的几何（`RkgDispCalcMpoLayer0Geom`：平面的目标矩形按窗口几何记录的映射换到本口有效区），写表经 `RkgDispVop2WinTable` 的 L0 参数调同一批底层排表函数（Esmart 11 笔、Cluster 线性 13 笔、AFBC 20 笔；线性支的源矩形按核对同式整块填入，宽高按右下 − 左上含偏移）；AFBC 的 `AFBCD_PIC_OFFSET` 与线性表的扫描地址按源矩形左上算 |
| 第二个口绑定（`RkgDispLayerBindGeom` → `RkgDispLayerBindCommon`） | 绑定的窗口几何（`RkgDispPort1Bind` 由源提交的模式、生效模式与缩放计算）；AFBC 判定时缓冲宽高与几何的源宽高比，不与生效模式比 |
| 第一个口接管换窗（`RkgDispPort0DeskSwitchTo`） | ESMART2 正在扫的窗口，1:1（接管时扫的是固件帧缓冲，没有缩放计划），线性表与 AFBC 表相同 |
| 换模式第 6 步（`RkgDispModePort0Layer`）与只换窗口的提交 | 不写表：本次几何记成待写描述与窗口几何记录，由翻页按它写整张 AFBC 表或线性表 |

窗口几何记录（`Disp->Desk.DeskGeom[Port]`）：

- 绑定与换模式第 6 步按窗口几何写完桌面窗口、提交确认之后记下这一份（`RkgDispDeskGeomPublish`）。第一个口在 `Port0Win`
  之前记，第二个口在 `Port1Win` 之前记：翻页一看到新的窗口记录，同一份几何就已经在了。
- 写入方在 PASSIVE、持 `Disp->Lock`；翻页在 DISPATCH 或 DIRQL、不拿锁，记录因此按序号保护：写入前后 `DeskGeomSeq` 各加 1
  （奇数表示正在改写），读取前后各读一次序号。两次不同或为奇数时这一帧不排整张表（线性表与 AFBC 表相同），按写点拒绝，
  下一帧再排；第一次与之后每 256 次写一行 `port <口> afbc desktop table not built ... was being rewritten while this flip
  read it`（线性表写 `linear desktop table not built`）。

### 层 0 带缩放时的桌面窗口写表

虚拟模式下系统让平面 0 自己放大（源矩形可以是分配中的一块、目标矩形可以不铺满源模式）。翻页一侧为此每口记一份
"上一次写进桌面窗口的层 0 几何"（`Disp->Desk.DeskL0[Port]`，只由翻页一侧读写，与上面的窗口几何记录分开，同样按序号
保护；桌面窗口被关掉时由 `RkgDispDeskClose` 清掉，下一笔翻页重写整张表把窗口重开）：

- 这一次层 0 的几何与上一次相同（原始矩形、行距、格式与布局都相同，且窗口描述的提交号没换）：只换扫描
  地址——AFBC 连 `AFBCD_HDR_PTR`，线性一笔 `WIN_YRGB_MST`。
- 不同：写整张表。整幅 1:1（源矩形是整幅分配、目标矩形铺满源模式）按窗口几何记录写（与"多平面叠加关掉
  之后回到单层"一支相同）；带缩放按复合几何排表（经 `RkgDispVop2WinTable` 的 L0 参数调与核对同一批
  底层排表函数），与本帧地址同一笔 `CFG_DONE`。
- 换模式与第二个口绑定换过窗口描述之后，第一次翻页照现行写整张表；这一次层 0 若带缩放，以层 0 的复合
  几何为准。
- 判定的核心是纯函数 `RkgDispCalcMpoLayer0How`（与主机单测共用）；复合是 `RkgDispCalcMpoLayer0Geom`
  （与核对共用）。
- 日志（`I`，经日志环由 DPC 写出）：带缩放的那几笔写 `disp.mpo: flip3 source <源> port <口>: layer 0
  geometry <sx>,<sy> <sw>x<sh> -> <dx>,<dy> <dw>x<dh> (scale 0x<hor> 0x<ver>)`，从带缩放回到整幅 1:1 的
  那一笔写 `layer 0 geometry whole allocation 1:1`；每口前 32 次写出，之后只计数。正常桌面整幅 1:1 不变，
  日志里没有 layer 0 geometry 行。

## 一次提交的容量

`RKG_DISP_MPO_FLIP_WRITES` 是每帧翻页与关层那张清单的容量，取最坏的两个叠加平面组合：

    桌面 1 + 桌面混合器 4 + 2 ×（AFBC 的 Cluster 20 + 混合器 4 + Cluster 混合级 4）= 61

之所以按两个 AFBC 的 Cluster 定：第一个口缺省布局的两个叠加窗口 CLUSTER3、CLUSTER2 都可以按 AFBC 打开；线性
Cluster 13 笔、Esmart 12 笔（YUV 14 笔）都比 20 笔少，装得下。关窗的笔不计入：池里只有两个叠加窗口，两个都写着时
没有窗口可关。排表函数不依赖这一条：每一段追加之前核余量，装不下时整次拒绝（见[叠加平面的翻页](../plane-flip/design.md#DSP-MPO-FLIP-EMIT%20桌面与叠加平面一笔提交)）。
关层那一支（`RkgDispCalcMpoCloseTable`）另用同一张数组的 1 号位往后，关一个窗口两笔。

61 只是软件数组的容量：每笔写影子寄存器，`CFG_DONE` 之后整组同时生效，硬件没有写表深度限制（依据见
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)）。`dispout_mpo.h` 末尾的编译期断言
（`RkgDispMpoFlipWritesCheck`）钉住这个等式，写表笔数或混合器笔数改动时编译不过。

## 行缓冲半块模式

`AFBCD_CTRL` 的 bit7 决定 Cluster 的行缓冲怎么切：0 是全块模式，一条尾 16 行；1 是半块模式，一条尾 8 行
[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:416-427]。这一位不只在 AFBC 时有效，线性扫描同样按它取行：

- 主线在进 AFBC 分支**之前**对 Cluster 窗口无条件写这一位，非 90°/270° 旋转回 1；线性分支仅额外写 `AFBC_ENABLE` = 0
  与 `TRANSFORM_OFFSET` = 0，不改这一位 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1361-1362、:1438-1441]。
- 这一位是 `RK3568_CLUSTER_WIN_AFBCD_CTRL` 的 bit7 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:317-322]。
  该寄存器在块内 `+0x6C`，四个块的绝对偏移是 CLUSTER0 `0x106C`、CLUSTER1 `0x126C`、CLUSTER2 `0x146C`、
  CLUSTER3 `0x166C` [参考: ext-src/rockchip-kernel-vop2/rockchip_vop_reg.h:1606、:1667、:1708、
  ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1120-1140]。
- 厂商内核的注释写明 "rk3588 should set half_block_en to 1 in line and tile mode"，并在所有窗口上都写这一位
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8637-8638]；`vop2_afbc_half_block_enable` 非 90°/270° 旋转回 1
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3228-3238]。

本驱动补上这一笔之前，该位停在复位值 0（全块、16 行一条尾），开发板上表现为每 16 行仅有前 8 行有内容、后 8 行全黑，
位置本身正确（开发板实拍）。现在这一笔在写表里，掩码仅盖 bit7：同一个寄存器里的 AFBC 格式码、RB/UV 交换、块拆分、
PLD 偏移都是 AFBC 分支自己的位 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:317-322、:459]。

## 行缓冲模式与 AFBC 帧复位位

- `CLUSTER_CTRL` 的 `[7:4]` 是行缓冲模式（`CLUSTER_LB_MODE`），本表写 0：主线对非旋转回 0
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:512-521]，厂商内核对非旋转、非子窗口也回 0
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3426-3433]。
  写 0 与两个内核一致；`[7:4]` 仅影响行缓冲怎么在两只 win 之间分配，与每 16 行丢 8 行无关（那个由上面 bit7 决定）。
- `CLUSTER_CTRL` 的 `frm_reset_en`（厂商内核对 Cluster 窗口写 1）本驱动不写：主线根本不写这一位，本驱动的基址与总线号
  来自固件的既有配置，抄厂商的写法会改掉一位主线从未验证过的使能
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1483-1486]；厂商写这一位
  [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8758-8771]。上板判据里没有它也不影响画面。

## 桌面不在 Cluster 时用户态退回线性

VOP2 只在 Cluster 窗口解 AFBC，Esmart 窗口按线性读；桌面不在 Cluster 窗口时，dwm 按 AFBC 建的主表面扫不出来——翻页对"AFBC 缓冲 + 非 Cluster 窗口"判 `HOLD`（见"翻页与布局切换"），一帧都不写。用户态因此在建主表面之前就知道要不要退回线性，链路三段：

1. 内核在 `QueryAdapterInfo` 类型 0 的 `VERSION` 应答里报两位（`driver/qai.c` 的 `RKG_QAI_VERSION` 一支）：设备已启动且显示上下文存在时置 `RKGPU_ADAPTER_HW_F_AFBC_KNOWN`；两个口的桌面窗口记录（`Disp->Desk.DeskWin[口]`）都是 Cluster 窗口时再置 `RKGPU_ADAPTER_HW_F_AFBC_SCANOUT`。判定是 `driver/dispout_calc.c` 的纯函数 `RkgDispCalcAfbcScanout`，Cluster 的口径与 10 位源模式的门控同一个函数；答案与上一次不同才写一行 `qai: afbc scanout <0|1>: port <n> desktop window <w> …`（接口见[适配器私有信息](../../../kmd/uapi/adapter-private-info/reference.md)）。
2. D3D10/D3D11 用户态驱动在 `OpenAdapter` 时发同一次查询（`Adapter.cpp` 的 `AdapterQueryAfbcScanout`，与 D3D9 前端取 LUID 是同一个子类型），把答案记进进程内状态。桌面窗口在 `StartDevice` 里定（第一个口的换窗也在那一笔里完成），打开适配器在其后，取到的就是换窗之后的答案；重启 GPU 设备后 dwm 重新打开适配器，答案跟着更新。
3. 建可显示资源时合判（`UmdPolicy.h` 的 `AfbcPrimaryWanted`）：环境变量关 → 线性；内核没有报告（查询失败或旧驱动，没有 `KNOWN` 位）→ 按原来的缺省；有 `KNOWN` 没有 `SCANOUT` → 线性，`Resource.cpp` 写一行 `afbc primary: off (kernel hw flags 0x…: a port's desktop window is not a cluster window): displayable resources are created linear, 10-bit resources are not scannable`。

翻页与写表一侧不变：AFBC 缓冲遇到 Esmart 桌面仍判 `HOLD` 并写原因，这一链路只是让用户态不再造出这种组合。AFBC 的资格判定、布局量与修饰符不受影响；10 位资源的可扫描判定仍按格式与布局（10 位只在 Cluster 加 AFBC 上扫）。

上面两位只管 dwm 主表面：用户态只对带主表面描述的资源按它们判。应用的可显示缓冲另有一组位，见下一节。

## 叠加窗口不在 Cluster 时应用缓冲退回线性

应用的全屏缓冲由 dwm 先放到叠加平面，由口的池里第一层叠加窗口扫描。这个窗口与桌面窗口不一定同类：`DeskCluster` 缺省 3 时，第一个口的池是桌面 CLUSTER2、第一层叠加 CLUSTER3，第二个口的池是桌面 CLUSTER1、第一层叠加 ESMART0（开发板实测，`disp.mpo: port 1 pool ok: 2 plane(s), desktop CLUSTER1 …, overlay ESMART0 …`）。第二个口的应用缓冲按 AFBC 建时，叠加核对按"AFBC 平面要 Cluster 窗口"拒绝（`an afbc plane needs a cluster window`，这条拒绝是对的），dwm 一直合成，进不了独立翻转。因此内核另报一组位，用户态对应用的可显示缓冲另判：

1. 内核在同一个 `VERSION` 应答里置 `RKGPU_ADAPTER_HW_F_AFBC_OVL_KNOWN`（设备已启动且显示上下文存在时），每个有叠加池的口，池的第一层叠加窗口都是 Cluster 窗口时再置 `RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT`；不满足时把第一个不满足的口号写进 `hw.flags` 的 bit 7..6、它的第一层叠加窗口编号（`RKG_DISP_WIN_*`）写进 bit 11..8（`driver/rk3588gpu_uapi.h` 的 `RKGPU_ADAPTER_HW_AFBC_OVL_*`）。判定是 `driver/dispout_calc.c` 的纯函数 `RkgDispCalcAfbcOverlayScanout`，Cluster 的口径与桌面那一位同一个函数（CLUSTER1～3）。答案与上一次不同才写一行 `qai: afbc overlay scanout <0|1>: …`：不许可时写出口号、窗口名与编号，许可时写出两个口的第一层叠加窗口。
2. 每个口的池由 `driver/dispout_mpo.c` 的 `RkgDispMpoPoolOverlay` 给出：有池（池可用、有叠加窗口）时回 1 与第一层叠加窗口。它调用与能力查询、核对同一个池的纯函数，只把"源接两个目标"一项固定为 0，即按窗口布局算、不看当前拓扑。理由：这个答案在打开适配器时读一次，之后显示拓扑可以变（复制与扩展互换），答案要在设备的整个生命期里都对；池的窗口布局在启动设备时定下，之后不变。
3. 没有叠加池的口（开关 `Mpo` = 0、口不在 `PortMask` 里、池不可用或只有桌面）不设条件：那时应用缓冲只走层 0，由桌面窗口扫描，归上一节的两位管。
4. 用户态按资源种类挑位：dwm 主表面（带主表面描述）只看上一节的两位；应用的可显示缓冲与 dwm 自己的交换链缓冲（直接翻转询问里的一方，修饰符要与应用缓冲相同）两组都看（这类缓冲也可能在层 0 由桌面窗口扫描）。内核没有报告 `OVL_KNOWN`（旧内核）时，所有可显示资源都按上一节的两位判，行为与只有一组位时相同。规则在两个前端共用的 `pan_wddm_display.h`（`pan_wddm_afbc_app_kernel_allows`），见 [AFBC 主表面](../../../d3d-umd/present/afbc-primary/README.md) 的"按资源种类分两位"。

- 代价：按"每个有叠加池的口"回答，不按当前接着的口回答。`DeskCluster` 缺省时只用第一个口，应用缓冲也按线性建（第一个口的叠加 CLUSTER3 原本能扫 AFBC）；换来两个口都能进入独立翻转 [推断]，待开发板判据确认。ESMART0 作第二个口的桌面窗口时，线性缓冲能在层 0 进入直接翻转（开发板实测，`DeskCluster` = 1 时 `fDirectFlip=1`、`IndependentFlipTransition Entering=true … VidPnSourceId=1`）。
- 叠加核对、窗口归属与池的组成不变；本节只让用户态不再造出"AFBC 应用缓冲 + Esmart 叠加窗口"的组合。

## 依赖

- 依赖：窗口编号与块基址（`dispout_regs.h` 的窗口表，经 `RkgDispCalcLayerWindow` 取块偏移）。
- 被依赖：[多平面翻页](../plane-flip/design.md)（`DSP-MPO-FLIP`）的 Cluster 叠加窗口写表；
  [第一个口接管](../../scanout/port0-takeover/design.md)（`DSP-SCAN-PORT0`）换 CLUSTER2 桌面窗口。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 总线号按窗口推导，不收输入 | 四个窗口挂哪条总线是接线定的：CLUSTER0、CLUSTER1 总线 0，CLUSTER2、CLUSTER3 总线 1 [参考: docs/external/vop2-hdmi/README.md]。传错总线会让窗口从只读总线之外取数 | 收调用方的总线号，另加"与窗口一致"的核对 | `RkgDispCalcMpoClusterOpenWrites` |
| 读通道号收输入，不写死 | 号来自图层池（与同总线其它窗口错开的那张表），池以后换分配时不用改这张表 | 按窗口写死 Linux 的那组号 | `RkgDispCalcMpoClusterOpenWrites` |
| 目标矩形整个要在屏内，不裁剪 | 这张表给桌面窗口用，桌面不会有一部分在屏外；屏外裁剪是 Esmart 叠加平面的需求 | 照 Esmart 表做按倍率的屏外裁剪 | `RkgDispCalcMpoClusterOpenWrites` |
| 电源核对放进打开函数 | 有一位不是 0 就一笔不写，返回值写清是父域（CLUSTER0）还是本域；调用方仅要写一条日志 | 电源核对单独留在调用方，容易漏 | `RkgDispCalcMpoClusterPower` |
| `TRANSFORM_OFFSET` 整字写 0 | 线性不用它；Windows 下这一块从没写过，不依赖初值 | 仅写格式与使能，依赖寄存器初值 | `RkgDispCalcMpoClusterOpenWrites` |
| 写 `AFBCD_CTRL` 的 bit7，掩码仅盖这一位 | 线性的 Cluster 也按它取行；停在复位值 0 时每 16 行丢 8 行。掩码仅盖 bit7，AFBC 的其它位不动 | 整字写这个寄存器（AFBC 格式码与块拆分会被一并改掉）；不写，靠复位值 | 本文件"行缓冲半块模式"一节 |
| 新增的这一笔排在使能笔之前 | 使能笔放在表尾，与 Esmart 表的顺序一致 | 追加到表尾 | `RkgDispMpoClOpenTable` |
| 不写窗口延迟（`0x6F0`、`0x6F4`） | 开发板实测每窗一字节已经是 4，等于 Linux 要写的值；"每窗一字节"的布局没有在板上逐字节核对过，写错会动到别的窗口的延迟。见 [platform.md](platform.md#窗口延迟) | 每窗一字节写 4 | `RkgDispCalcMpoClusterOpenWrites` |
| 不写 `frm_reset_en` | 主线不写；写它会改掉一位没有验证过的帧复位使能 | 照厂商内核写 1 | 本文件"行缓冲模式与 AFBC 帧复位位"一节 |
| 关窗口仅清两个使能位 | `WIN_CTRL0` bit0 与 `CLUSTER_CTRL` bit0；格式、行缓冲、总线号是共享位，关窗口不该动它们 | 整字清 0 | `RkgDispCalcMpoClusterCloseWrites` |
| AFBC 写表可以裁源矩形，只要求裁剪后的矩形在分配之内 | `PIC_OFFSET` 与 `PIC_SIZE` 表达裁剪起点与有效尺寸，`TRANSFORM_OFFSET` 表达块内偏移，`AFBCD_VIR_WIDTH` 的 `[31:16]` 按源宽给超块列数；头表地址与行距仍按分配算，头表行距不会错。参考实现（主线与厂商内核）对 RK3588 没有"右、下落在超块边界"这一条，本表也不加，`TRANSFORM_OFFSET` 的块内偏移补足左上不在边界的情况 | 按裁剪后的宽度另算行距与头表位置（会脱离原分配的超块网格）；保留"右、下落在超块边界"的限制（参考里没有这一条，第 79 包把 1080 高的桌面层拒掉） | `RkgDispCalcMpoAfbcSource`、`RkgDispCalcMpoClusterAfbcWrites`；本文件"AFBC 的写清单"一节 |
| 行距由本表按 Wb × 64 算，不收调用方的行距 | 收进来就要再与 Wb × 64 核一次，两处算式一致才能用；内核核对分配时已经核过同一个式子 | 收行距并另加一条核对 | `RkgDispCalcMpoClusterAfbcWrites` |
| AFBC 格式码恒带 YTR | 本驱动只认一种修饰符 `0x0800000000000051`，它带 YTR；不带 YTR 的 AFBC 分配在内核核对时就被拒 | 另收一个"带不带 YTR"的入参 | 本文件"AFBC 的写清单"一节 |
| AFBC 表的源矩形、目标矩形与缩放取线性表同一份窗口几何 | 两张表写同一个窗口，几何格的口径相同；分开取时，带缩放的口换成 AFBC 布局后按源尺寸 1:1 显示（开发板实测：第一个口 1280×720 停在 1920×1080 画面的左上角；第二个口 CLUSTER1 读回 `DSP_INFO` `0x0437077F`、缩放系数 0，目标是 3840×2160） | AFBC 表固定按源尺寸 1:1；带缩放时不按 AFBC 打开 | `RkgDispCalcDeskAfbcGeom`；本文件"桌面窗口的窗口几何与缩放"一节 |
| 翻页写整张线性表也取窗口几何记录，与 AFBC 表相同 | 带缩放的口从 AFBC 退回线性、多平面叠加关掉后回到单层时，整张线性表按源尺寸 1:1 写时画面不缩放、停在左上角，直到下一次整张表；稳态只写地址，之后一直是线性缓冲时停在 1:1 | 线性表固定按源尺寸 1:1 | `RkgDispVop2DeskTableWrites`、`RkgDispCalcDeskGeomPick` |
| 线性 Cluster 13 笔的目标矩形左上角与右下角都按缩放计划填 | 写表按左上角写 `WIN_DSP_ST`、按右下角减左上角写 `WIN_DSP_INFO` 与缩放因子；只填右下角时居中与保持宽高比的画面贴在左边或上边，宽高多出左上角的偏移 | 只填右下角（目标矩形在原点时两者值相同） | `RkgDispCalcDeskLinearGeom` |
| 翻页读窗口几何记录按序号保护，读到正在改写时这一帧不排表 | 翻页可能在 DIRQL 打断同一处理器上正在改写记录的线程，半份几何照样能过写表的核对；稳态只写地址，写错的几何会一直留到下一次整张表 | 直接拷 `Port0Geom`/`Port1Geom`（PASSIVE 一侧不加保护地整份改写）；翻页拿 `Disp->Lock`（翻页可能在 DIRQL） | `RkgDispDeskGeomPublish`、`RkgDispVop2DeskTableWrites` |
| 执行写表时，同一寄存器的后一笔以本表前一笔写进去的值为底 | 提交之前读到的是影子寄存器的旧值；以它为底时，`WIN_CTRL0` 的使能笔把格式码改回旧值，10 位 AFBC 桌面按 `[5:1]` = 0 扫描（开发板实测 `0x00004001`） | 把格式码并进使能笔，表里只写一次 `WIN_CTRL0`（两张打开表、读回比对表与按"最后两笔是使能笔"清位的"在等"表都要跟着改，执行侧别的表仍有同样的问题）；每写一笔先提交一次（一张表拆成多帧生效） | `RkgDispVop2WriteTable`；本文件"写表的执行"一节 |
| 换回线性不清 `AFBCD_CTRL` 的 AFBC 格式码 | AFBC 使能位在 `CLUSTER_CTRL`，关掉之后解码器不看 `AFBCD_CTRL` 的格式码；线性表只写其中的行缓冲半块位 | 换回线性时同时清 AFBC 格式码 | 本文件"从 AFBC 换回线性"一节 |
| 四个 Cluster 窗口共用这两张表，CLUSTER0 不再另写一份 | CLUSTER0 与 CLUSTER1～3 的窗口块、字段与解码器相同，只差块基址、总线号与电源位；目标 2 的桌面要按同一块缓冲的布局（AFBC 或线性）扫，另写一份就会分叉（例如一处支持 AFBC、另一处只写线性，用户态按 AFBC 建的 dwm 主表面在目标 2 上不出画面） | 目标 2 的点亮与翻页各排一份 CLUSTER0 的表 | `RkgDispCalcMpoWinIsCluster`、`RkgDispCalcMpoWinIds`；`driver/dispout_vop2.c` 的 `RkgDispVp0DeskTable`、`driver/dispout_flip.c` 的 `RkgDispFlipDpTable` |
| 点亮 VP0 时 AFBC 表与混合级单独一笔提交 | 时钟、时序、后处理与 AFBC 的 20 笔加混合级 4 笔共 38 笔，超过写组上限（32）；线性仍是 31 笔一组、与改动前逐笔相同。两组都在视频流打开之前生效，画面不会看到中间状态 | 提高写组上限（读回不一致的笔数用 32 位掩码表示，要改纯函数接口）；线性也拆成两组（改动已验证的那条路径） | `RKG_DISP_VP0_LIGHT_WRITES`、`RKG_DISP_VP0_CLUSTER_WRITES` |
| 目标 2 的桌面缓冲描述由翻页记下、点亮按地址取回 | 点亮只有扫描地址（属于同一笔提交的翻页写进去的那块缓冲），布局、格式、分配宽高与行距只有翻页知道；不记时点亮会把 AFBC 的主表面按线性扫描。记录按扫描地址匹配、序号挡半份记录 | 点亮读回 CLUSTER0 的寄存器猜布局（读回是硬件事实，但换模式后的几何与这块缓冲无关）；不写窗口、在第一笔翻页之前不补（点亮到第一笔翻页之间 VP0 已在出帧，窗口是固件或上一模式留下的） | `RkgDispFlipDpSurface`；[翻页的设计](../../scanout/flip/design.md#目标%202（DP）的翻页) |

## 关闭的写清单

两笔读改写，掩码都是 bit0、值都是 0：`WIN_CTRL0`（块内 +0x00）与 `CLUSTER_CTRL`（块内 +0x100）。停设备、交回固件与
整组写回之后，两个 Cluster 必须都落在这两笔之后的状态。

行缓冲半块那一笔不在关闭表里：它是数据位，关窗口仅清使能位，留在 1 与格式、行距、总线号一致；下次打开时同一张表
会再写一遍。

## 与快照的关系

第一个口的寄存器快照（换模式整组写回用）取 CLUSTER2、CLUSTER3 各 10 项，不含 `AFBCD_CTRL`：换桌面窗口那一笔已经把
bit7 写成 1，整组写回不访问它就不会退回全块模式。快照的项表见 `driver/dispout_calc.c` 的项表一节。
