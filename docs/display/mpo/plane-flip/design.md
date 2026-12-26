# 多平面翻页的设计

本文件写适配器报告了多平面叠加以后，一帧多平面翻页从 dwm 呈现到系统认定完成的流程，叠加窗口的写表，翻页本体怎样带上平面编号，
一次翻页仅提部分平面时怎样处理，平面关掉时怎样关窗口，以及拒绝的计数与日志。
每帧翻页接三个平面：层 0 是桌面，层 1、层 2 是两个叠加平面，三者的写清单由同一笔 `CFG_DONE` 提交。
完成上报见[多平面完成上报](../plane-vsync/design.md)。

## 概述

一次第 3 版翻页由两个阶段组成：设扫描地址的入口核对平面、按层号排写清单；翻页本体的写点写寄存器并发 `CFG_DONE`。
两个阶段之间不访问寄存器，因此拒绝时一笔都不写。桌面与叠加层必须在同一个帧起点生效，因此共用一笔提交。
拒绝之后这一笔仍然要报完成（见"拒绝之后"一节）：两个入口把平面表里每一层的编号记成已扫，翻页本体把层 0 的地址
与编号记成已扫，都由垂直同步的 DPC 报出去。

## DSP-MPO-FLIP-TABLE 一次翻页提哪些平面

WDK 对多平面设扫描地址有三条要求
[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation]：

- 平面的 `Enabled` 为假时，驱动关掉这个平面。
- 前一次开着、这一次没提的平面，驱动继续显示它，不翻页。
- 同一个垂直同步里系统可以调两次，一次翻一个平面，驱动两次都要处理。

因此第 3 版的平面表可以只有一个叠加层（应用换了叠加平面的缓冲、桌面没变），也可以不按层号排。驱动按层号归位
（纯函数 `RkgDispCalcMpoLayerSet`，核对与翻页共用），再按下表处理（`driver/dispout_flip.c` 的第 3 版入口）：

| 这次的平面表 | 驱动做什么 |
|---|---|
| 层 0 开着 | 层 0 的地址交给翻页本体；开着的叠加层写窗口、提了而关着的叠加层关窗口，与桌面地址同一笔 `CFG_DONE`；没提的叠加层不动 |
| 没有层 0，或层 0 关着，而有叠加层要写或要关 | 桌面地址不动，仅写叠加窗口与要关的层，再发本口一笔 `CFG_DONE`（`RkgDispMpoOverlayFlip`） |
| 层 0 提了而关着，且本源没有仍开着的叠加层；或平面数为 0 | 全部平面关闭：关本口开着的叠加窗口；桌面窗口扫描光圈地址时一并关闭并发 `CFG_DONE`，`PASSIVE_LEVEL` 下等自清再返回，其余情况桌面层保持开启（[全部平面关闭的规则](#全部平面关闭的规则)） |

归位的规则只有一份：开着的平面层号小于本口放行的平面数（`Mpo` = 1 是池的平面数，开关 0 与探测档是 1），同一个层号不能
出现在两个平面上。核对按同一个函数判层号，因此核对放行的组合翻页不会再按层号拒（`RkgDispCalcMpoLayerSet` 与
`RkgDispCalcMpoCheck3`，`driver/dispout_mpo_calc.c`）。

### 一帧提交放行的平面数

平面数多于 1 时，第 1 版与第 3 版的入口都按开关与池判放行数，判据是纯函数 `RkgDispCalcMpoPlaneAllow`
（`driver/dispout_mpo_calc.c`）：

| `Mpo` | 本口放行的平面数 | 超过时 |
|---|---|---|
| 0（缺省） | 1 | 拒，原因 `more planes than this port allows` |
| 1 | 本口池的平面数（0～3，三平面布局是 3）；池报 0 个也放行 1 | 拒，同上 |
| 2（探测档） | 1 | 拒，原因 `probe mode` |
| 其它非 0 值 | 同 1 | 同 1 |

- 池报 0 个平面时仍放行一个：能力那一档报 0 个平面，可桌面那一层照样要换帧。
- 放行数也是层号的上限（归位按它判层号）。平面数不到 2、开着的平面又都在层 0 时不读池、直接放行：本口放行的平面数
  至少是 1；仅提一个叠加层的那一次要读池，层号上限才对。
- 第 1 版放行的多平面提交仅写平面 0，并记一行 `this version writes plane 0 only`：叠加平面的写入点仅在第 3 版
  （`driver/dispout_flip.c` 的第 1 版入口）。
- 第 3 版的放行判据在归位与排写清单之前，原因写 `probe mode` 或 `more planes than this port allows`
  （`RkgDispMpoAllowCheck`，`driver/dispout_flip.c`）。

### 叠加窗口的分派与换窗口

每层这一次写哪个叠加窗口按这一次调用算，判定在纯函数 `RkgDispCalcMpoAssign`（`driver/dispout_mpo_calc.c`），核对与翻页
调同一个函数。池里桌面之下的两个叠加窗口自上而下记为"上窗口"（`Pool.Overlay`）与"下窗口"（`Pool.Overlay2`；第二个口
没有）。每层的需要：线性 YUV 只能进 Esmart（Y2R 与色度平面在它里面），AFBC 只能进 Cluster（AFBC 解码器在它里面），
线性 RGB 两种都行（`RkgDispCalcMpoPlaneNeed`）。

判定次序（第一条不合就停）：

| 这一步之后开着的叠加层数 n | 分到的窗口 | 拒的情形 |
|---|---|---|
| n = 2 | 层 1 → 上窗口、层 2 → 下窗口（与按层号固定取相同） | 列出的层不合窗口类别（`a yuv plane needs an esmart window`、`an afbc plane needs a cluster window`）；没列出而开着的层不在层号要求的窗口上（`layer 1 is not in this call and sits on ESMART2; the layer order needs it on CLUSTER3`） |
| n = 1 | 没列出而开着的那层留在原窗口；列出的那层取层号对应的缺省窗口（层 1 上、层 2 下）→ 另一个叠加窗口，第一个合需要的 | 两个叠加窗口都不合需要，原因与上一行相同 |
| n = 0 | 没有层写窗口 | — |

- n 是这次列出而开着的层加上没列出而原来开着的层：系统的每一次调用可以只提一层，没提的层照旧显示。
- "原来开着、在哪个窗口"取翻页的记录（`MpoFlipWin` 与待生效、已生效两笔里关掉的层，`RkgDispMpoOpenBits`）。核对没有
  这份记录，只按列出的平面判，因此上面两行里"没列出而开着"的两条在核对里不会出现。
- 线性 RGB 因此总回到层号对应的缺省窗口，与按层号固定取的结果相同；只有线性 YUV 与 AFBC 会用到另一个窗口。下窗口的
  槽号低于上窗口，单层放到下窗口时仍在桌面之下，上下次序不变。
- 理由：第一个口的两个叠加窗口一个 Cluster、一个 Esmart（[图层池 › 槽位表：按 CLUSTER0 的归属分两组](../layer-pool/design.md#槽位表：按%20CLUSTER0%20的归属分两组)），而系统
  只给一个叠加层时多用层 1（开发板实测：Chrome 的视频层 0 `Blend 0x1`、层 1 `Blend 0x0`）；按层号固定取时第一个口收不
  下 YUV 平面。其它厂商的驱动同样按平面能力分配硬件平面 `[推断]`。

原来开着、这一笔没有层再落在它上面的池叠加窗口关掉，**按窗口关，不按层关**：关窗的笔排在写清单的最前面（第 0 笔桌面
地址之后、各层的写表之前），与各层、桌面地址同一笔 `CFG_DONE`，硬件看到的次序是先关窗再写各层。同一个窗口不会既写又关
（分派保证；写表再核一次，冲突时按 `RKG_DISP_MPO_FL_LAYER` 拒）。层换窗口时有这两条记录：

- `MpoFlipWin[源][层]` 在同一次中断同步里改成分到的窗口，关掉的层记成关掉（编号 0）；
- 日志写一行 `disp.mpo: flip3 source <N> port <P>: layer <L> moved from <旧窗口> to <新窗口>`，同一层同一对窗口只在变化
  时写；关掉一个不再用的窗口写 `disp.mpo: flip3 source <N> port <P>: overlay <窗口> closed, no layer lands on it
  (region0_ctrl win_en 0 and uv_swap 0, ctrl0 y2r 0)`。两类都是补充行，每口前 32 行写出、之后只计数。

例（第一个口，CLUSTER2 桌面，上窗口 CLUSTER3、下窗口 ESMART2）：层 1 的 RGB 换成 NV12 时清单是 CLUSTER3 的两笔关窗 +
ESMART2 的 14 笔 + 桌面混合器 4 笔；再下一帧换回 RGB 时是 ESMART2 的两笔关窗 + CLUSTER3 的 13 笔加混合器与 Cluster
混合级。层 1 的 NV12 在 ESMART2 而这一帧只列层 2 的 RGB 时整次拒绝（层 1 没列出而开着、不在层号要求的 CLUSTER3 上）。

## DSP-MPO-FLIP-WIN 叠加窗口的写表

叠加平面（层 1、层 2）写到本口池里桌面之下的两个叠加窗口（层 0 在最上，见[图层池](../layer-pool/design.md#上下次序)）：
第一个口缺省是 CLUSTER3 加 CLUSTER2，CLUSTER2 桌面时是 CLUSTER3 加 ESMART2；第二个口缺省是 CLUSTER1，CLUSTER1 桌面时是
ESMART0。每一层这一次写哪个窗口由分派算（[叠加窗口的分派与换窗口](#叠加窗口的分派与换窗口)），不按层号固定取：
第一个口的两个叠加窗口一个 Cluster、一个 Esmart，系统只给一个叠加层时多用层 1，固定对应收不下 YUV 平面。
写表按窗口类别与平面分配的布局选，都是纯函数：

- Esmart 窗口用 `RkgDispCalcMpoWindowWrites`：输入窗口、格式、翻转、两个读通道号与总线号、行距、分配宽高、本口
  有效区、源与目标矩形、分配首地址与本口线路编码，输出 12 笔窗口寄存器与裁剪后的几何（格式是 NV12、YUY2 时
  14 笔，见[下一节](#YUV%20平面的%2014%20笔)；目标矩形可以一部分在屏外，写表先裁）。
- Cluster 窗口用 `RkgDispCalcMpoClusterOpenWrites`：输出 13 笔；目标矩形整个要在屏内（不裁剪），
  打开前用调用方读的 `SYS_STATUS0` 实值核对 Cluster 的电源位，翻转一位都不收（线性的翻转位在 AFBC 解码寄存器里）。
  源矩形起点不为 0 时扫描地址按它后移，算式与 Esmart 相同。
  第 10 笔是 `AFBCD_CTRL` 的行缓冲半块位，线性也要写 1，见[Cluster 窗口与 AFBC](../cluster-afbc/design.md#行缓冲半块模式)。
- Cluster 窗口扫 AFBC 的分配时用 `RkgDispCalcMpoClusterAfbcWrites`：20 笔，前 10 笔与线性表同口径，
  中间七笔是解码器自己的寄存器，`CLUSTER_CTRL` 的 AFBC 位同时置上（[Cluster 窗口与 AFBC](../cluster-afbc/design.md#AFBC%20的写清单)）。

选中哪一张只看两项：窗口是不是 Cluster，以及平面分配记录的布局（`RKG_DISP_FLIP_ALLOC.Layout`，0 线性、1 AFBC）。
Esmart 窗口没有 AFBC 解码器，AFBC 的平面落在 Esmart 叠加窗口上时整次拒绝（原因
`an AFBC plane cannot be scanned on an Esmart window`），不降级成线性：按线性扫描一块 AFBC 的缓冲会画出超块头的字节。

AFBC 的源矩形可以是分配内的一块，只要求在分配之内：源矩形的左上写进 `AFBCD_PIC_OFFSET`、块内偏移写进
`TRANSFORM_OFFSET`，超块列数按源宽加块内偏移算，头表地址与行距仍按分配宽高定（`RkgDispMpoAfbcSource`，核对与写表共用）；
越出分配、或隔行取时源的顶边不合取行步长才拒绝，字段取 `SrcRect.right`、`SrcRect.bottom`、`SrcRect.top` 等。
写入点与提交不受影响：AFBC 的笔与线性一样是影子寄存器，与桌面地址同一笔 `CFG_DONE`。

### 地址与分配

翻页把平面上下文的段地址换成分配首地址交给写表（`RkgDispMpoFlipPrepare`，`driver/dispout_mpo.c`），写表按主线
`vop2_plane_atomic_update` 的算式从分配首地址算扫描地址 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1293-1307]`。
段地址怎么来：段号必须是光圈段（1），段地址就是 IOVA，不做换算；按 `RkgDispCalcApCheck` 核整面落在 `[B, B + 1 GiB)`
  内，小于基址的数值按段内偏移口径（2）拒绝（见 `RkgDispCalcApCheck`），再由 `RkgVopMmuScanCheck` 核首页与末页的表项
  有效且不指向哑页。长度规则：`RkgDispCalcMpoPlaneSpan` 按格式与布局给整块长度（线性是行距 × 高，
  半平面 YUV 加色度平面，AFBC 是超块头加数据区）。

| 情形 | 首行 | 扫描地址 |
|---|---|---|
| 不翻转 | 源矩形上边 + 上裁剪的源行数 | 首地址 + 首行 × 行距 + （源矩形左边 + 左裁剪的源列数）× 4 |
| 垂直翻转 | 要扫区域的最后一行 | 同上；硬件从首行起逐行向上取 |

- 垂直翻转时屏上的上边对应源的下边：目标上边被裁掉的行从源矩形的下边扣，目标下边被裁掉的行从源矩形的上边扣。
- 源矩形必须在分配之内（右边不超过分配宽、下边不超过分配高），行距要装得下从分配左边到源矩形右边的一行；
  不合就拒绝，字段 `SrcRect against the allocation record`。线性的 Cluster 表在给了分配宽高时同样判（叠加平面给，
  桌面窗口整幅扫、不给）。
- 翻页对叠加平面不另调分配判据：分配记录的宽高、行距、格式与布局进写表入参，源矩形在不在分配之内、行距与格式能不能扫，
  由写表判（与核对同一份入参拼法、同一张写表）；分配宽高不要求等于源矩形宽高：系统把一块大缓冲的一部分交给叠加平面是
  合法的用法。旋转由核对拒绝（翻页的写表不写旋转位）。

关窗口按类别由 `RkgDispCalcMpoWinCloseWrites`（Esmart 两笔：清 `WIN_EN` 与 UV 交换，再清 `Y2R`）或
`RkgDispCalcMpoClusterCloseWrites`（Cluster 两笔）提供，混合器由 `RkgDispCalcMpoMixerWrites` 提供四笔，Cluster 窗口
自己的混合级由 `RkgDispCalcMpoClusterMixWrites` 提供四笔（`driver/dispout_mpo_calc.c` 的写表一节）。

Esmart 的 12 笔，字段位置按主线的 Esmart 字段表 `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:349-372]`：

| 步 | 寄存器（块内偏移） | 掩码 | 值 |
|---|---|---|---|
| 1 | `SCL_FACTOR_YRGB`（`+0x34`） | 整字 | 缩放因子，1:1 写 0 |
| 2 | `SCL_CTRL`（`+0x30`） | `0x000FFFFF` | 每个轴 4 位 = 模式与滤波（滤波 << 2）：1:1 写 `0x44`，双线性放大 `0x55`，双三次放大 `0x59`，缩小 `0x66`。滤波按平面的拉伸质量选（2 时横向放大写双三次，竖向与缩小一律双线性），色度一组的位按色度源宽高另算，两组双三次系数 `[19:16]` 写 0（[叠加平面的滤波](../filter/design.md)）；RGB 一支的色度位与系数写 0 |
| 3 | `CTRL1`（`+0x04`） | `0x8001F1F0` | YMIRROR（bit31）与两个读通道号 `[8:4]`、`[16:12]` |
| 4 | `REGION0_CTRL`（`+0x10`） | `0x00014F3E` | 格式码 0（ARGB8888），GT2/GT4 = 0，RB 交换（bit14）；UV 交换与两个色度隔行位写 0 |
| 5 | `REGION0_VIR`（`+0x1C`） | 整字 | 行距 ÷ 4 |
| 6 | `REGION0_YRGB_MST`（`+0x14`） | 整字 | 扫描地址（见[地址与分配](#地址与分配)） |
| 7 | `REGION0_ACT_INFO`（`+0x20`） | 整字 | `(源高−1) << 16 \| (源宽−1)` |
| 8 | `REGION0_DSP_INFO`（`+0x24`） | 整字 | `(目标高−1) << 16 \| (目标宽−1)` |
| 9 | `REGION0_DSP_ST`（`+0x28`） | 整字 | `(y << 16) \| x`，裁剪后非负 |
| 10 | `REGION0_CTRL` | `0x00000001` | `WIN_EN` = 1 |
| 11 | `CTRL0`（`+0x00`） | `0x0000000F` | Y2R 0；输出 RGB 时 R2Y 0、CSC BT709L（`0x4`）；输出 YCbCr 时 R2Y 1、CSC 按输出色彩空间（`0x6` 是 BT709L，`0xE` 是 BT2020） |
| 12 | `AXI_CTRL`（`+0x08`） | `0x00000002` | 总线号（bit1），取自池 |

寄存器位定义见[硬件光标的平台事实](../../scanout/cursor/platform.md)与
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)的主窗一节。

- 全是影子寄存器，由调用方与桌面窗口同一笔 `CFG_DONE` 提交，组内顺序不影响结果。
- 读通道号与 YMIRROR 并在 `CTRL1` 一笔：提交之前同一寄存器的读改写可能读到旧值，与开窗口分开写会被盖掉。
- 本表写出的 `CTRL1` 值可以直接用板上读数核对：ESMART0 的 `0x0000B0A0` 就是 YRGB `0x0A`、UV `0x0B`（开发板实测）；
  ESMART2 的开机值 `0x0000D0C0` 就是 `0x0C`/`0x0D`。
- 写表不写层序与归属（`OVL_LAYER_SEL`、`OVL_PORT_SEL`）：层序与归属归图层池的判据。窗口的身份（两个读通道号与
  总线号）随每帧写表带上，与主线每次平面更新都写 `AXI_BUS_ID`、`AXI_YRGB_R_ID`、`AXI_UV_R_ID` 相同
  `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]`：Esmart 在 `CTRL1` 与 `AXI_CTRL`，Cluster 在
  `CTRL2` 与 `CLUSTER_CTRL` 的 bit13。图层池的启用只写窗口延迟。
- 窗口的线路格式转换位（R2Y 与 CSC）也在表里，编码取 `Disp->Output.Wire.Port[口].Encoding`（没写过时按 RGB），CSC 按本口
  目标记录的输出色彩空间：主线在同一次平面更新里写 CSC `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1475]`。
  表外不再对叠加窗口补写转换位。Cluster 的 `WIN_CTRL0` 第一笔同时写格式、R2Y（bit9）与 CSC（`[11:10]`）。
- 第 4 笔与第 2 笔的掩码比改动前宽：同一个窗口在相邻两帧可能承载 RGB 与 YUV 平面（[叠加窗口的分派与换窗口](#叠加窗口的分派与换窗口)），
  RGB 一支把 UV 交换、两个色度隔行位与色度缩放位一起写 0，换回 RGB 时不会留下 YUV 专用的位。值是 0 与改动前相同。

### YUV 平面的 14 笔

格式是 NV12 或 YUY2 的平面走 YUV 的 14 笔（`RkgDispCalcMpoYuvWrites`，同上文件）：多出 `SCL_FACTOR_CBCR`
（`+0x38`）与 `MST_CBCR`（`+0x18`）两笔，`VIR` 的高低 16 位分别是亮度与色度的行距，`SCL_CTRL` 的掩码加宽到
`0x000FFFFF`（色度一组、亮度一组与两组双三次系数一起写，系数写 0），`REGION0_CTRL` 的格式一笔同时写 UV 交换与
两个色度隔行位，`CTRL0` 写 Y2R 与平面的矩阵。次序是 `SCL_FACTOR_YRGB` → `SCL_FACTOR_CBCR` → `SCL_CTRL` → `CTRL1` →
`REGION0_CTRL` → `VIR` → `MST_YRGB` → `MST_CBCR` → `ACT_INFO` → `DSP_INFO` → `DSP_ST` → `REGION0_CTRL`（`WIN_EN`）→
`CTRL0` → `AXI_CTRL`。

- 裁剪与缩放与 RGB 一支共用同一组函数；裁剪之后按色度抽样把源起点取整（hsub = 2 时 x 为奇数加 1、源宽减 1，
  vsub = 2 时 y 同理），行距按亮度每像素字节判，色度地址 = 首地址 + 色度起点 + 色度首行 × 色度行距 +
  (x ÷ hsub) × 2，4 GiB 的上限按色度平面的最后一个字节判。
- 矩阵由平面的颜色空间与本源的输出色彩空间选（`RkgDispCalcMpoYuvCsc`）：线路 RGB 时窗口做 YUV 到 RGB；线路是
  YCbCr 且矩阵相同时直通，`CTRL0` 写 0。规则与注册见[YUV 平面的设计](../yuv-planes/design.md#DSP-MPO-YUV-CSC%20矩阵选择)。
- 关窗口是两笔：`REGION0_CTRL` 清 `WIN_EN` 与 UV 交换，`CTRL0` 清 `Y2R`。同一个窗口下一帧扫 RGB 平面时 UV 交换与
  `Y2R` 不能留着，否则按 YUV 解读 RGB 数据；规则见[关平面与平面数变化](#关平面与平面数变化)。

### 负坐标与越界裁剪

叠加平面先处理系统给的 `ClipRect`，再处理路径坐标映射，最后才按下表做屏外裁剪：

1. `ClipRect` 与 `DstRect` 都在源模式坐标空间；四个字段全 0 表示没有附加裁剪。否则两矩形求交，源矩形按同一比例前移并缩短。
   垂直翻转时，屏上上边对应源的下边，源行区间从原 `SrcRect.bottom` 反向换算。求交为空时以原因 `clip` 拒绝。
2. 本口窗口几何记录有效、且记录的源宽高等于本源桌面宽高时，目标坐标按
   `x' = Plan.DstX + x × Plan.DstW ÷ Rec.SrcW`（64 位中间量）换到本口有效区；竖轴同式。记录为空、正赶上改写或
   属于上一个源模式时按 1:1。与层 0 使用同一份 `DeskGeom` 记录，但不改层 0 的几何分支。
3. 前两步由 `RkgDispCalcMpoPathMap`（`driver/dispout_calc.c`）与 `RkgDispCalcMpoOverlayPath`
   （`driver/dispout_mpo_calc.c`）完成；核对与 `RkgDispMpoFlipPrepare` 调同一个函数。源与目标尺寸相同、没有附加裁剪时，
   输出与输入逐项相同。
4. 路径换算后再按本口有效区裁屏外部分。`DSP_ST` 不装负坐标，因此目标矩形的左、上为负时先裁，右、下越过本口有效区时也裁：
   目标矩形裁到屏内，源矩形按同一比例前移并缩短（`源偏移 = 被裁掉的目标像素 × 源长 ÷ 目标长`，向下取整），
   扫描地址按[地址与分配](#地址与分配)的算式跟着变，`ACT_INFO` 用裁剪后的源宽高。

1:1 时屏外裁剪的源比例就是 1，与光标的裁剪同形（仅多按倍率换算这一条）（`RkgDispMpoWinClipAxis`、
`RkgDispMpoWinClipProbe`，`driver/dispout_mpo_calc.c`）。裁剪后源或目标小于 4×4 时拒绝，一个寄存器都不写。

### 缩放因子与模式

路径映射后的源矩形与目标矩形决定叠加窗口自己的倍率。例如桌面 1920×1080、目标 3840×2160 时，全屏平面的
`dst 0,0,1920,1080` 写成 `0,0,3840,2160`，两轴因子为 `0x7FF7`、`0x7FF0`；开发板实测的窗口输入
`src 0,0,1535,1004 dst 93,0,1628,1004` 写成 `dst 186,0,3256,2008`，因子为 `0x7FF5`、`0x7FEF`。
路径函数对合计倍率超过 1/8～8 的输入返回 `scale`；核对与翻页仍把换算后的矩形交给原写表拒绝，保留原有字段与日志口径。

`SCL_FACTOR` 的因子按[显示控制器 VOP2 与 HDMI › 位置、尺寸与缩放](../../../external/vop2-hdmi/README.md#位置、尺寸与缩放)的算式：放大是 16 位小数 `((源 − 1) << 16) / (目标 − 1)`，双线性缩小是 12 位小数 `((源 − 1) << 12) / (目标 − 1)`，初值逐次减 1 校准，相等的轴写 0；两个轴的函数走同一个 `RkgDispCalcScaleFactor`。
`SCL_CTRL` 的模式位在 `[1:0]`（X）与 `[5:4]`（Y），滤波位在 `[3:2]` 与 `[7:6]`：放大档 1 是双线性、2 是双三次，
缩小档 2 是平均。滤波按平面的拉伸质量选：2 时横向放大写双三次、其余写双线性，1 与不缩放一律双线性
（[叠加平面的滤波](../filter/design.md)）。因此 1:1 的整字是 `0x44`，与板上 EDK2 写的值相同；拉伸质量 2 时
双轴放大的整字是 `0x59`（`0x55` 再加横向的双三次位）。叠加窗口不隔行取（隔行取只在桌面写表）。

| 情形 | `SCL_FACTOR` | `SCL_CTRL` |
|---|---|---|
| 1:1（源 100×100 到目标 100×100） | 0 | `0x44` |
| 2 倍放大（源 100×100 到目标 200×200） | `0x7F5B7F5B`（每轴 `0x7F5B` = `((100 − 1) << 16) / (200 − 1)`） | `0x55` |
| 4 倍缩小（源 400×300 到目标 100×100） | `0x407C`（x，`((400 − 1) << 12) / (100 − 1)`）、`0x3052`（y，`((300 − 1) << 12) / (100 − 1)`） | `0x66` |
| 2 倍双轴放大、拉伸质量 2 | 同上 `0x7F5B7F5B` | `0x59`（横向双三次、竖向双线性） |

- 放大与缩小的因子都按 `vop2_scale_factor` 的算式（此前放大曾按"源 << 12 / 目标"的 12 位小数写）。
- 倍率限在 1/8 到 8 之间，超出就拒绝；Cluster 的窗口是 1/4 到 4。
- 降采样（裁剪之后源宽大于目标宽）时源宽必须是偶数，奇数时拒绝：Esmart 的硬件要求
  见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

### 格式与 RB 交换

三种 32 位 RGB 的窗口格式码都是 0（ARGB8888）：`A8R8G8B8`（21）与 `X8R8G8B8`（22）在内存里就是 B、G、R、A；
`A8B8G8R8`（32）在内存里是 R、G、B、A，同一个格式码再加 RB 交换位（`driver/dispout_regs.h` 的窗口格式码）。

- Esmart 的 RB 交换是 `REGION0_CTRL` 的 bit14，与格式码同一笔写 `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:353]`；
  Cluster 的 RB 交换是 `WIN_CTRL0` 的 bit14 `[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:284]`。
- 这一位写错时的表现是红蓝互换（画面上的红色显示成蓝色），排障见 `troubleshooting.md`。

### 混合器

每个叠加窗口（不在本口首槽时）有一个混合器，把这个窗口混到它下面各层的结果上；桌面窗口在叠加窗口之上，它的混合器决定
桌面盖不盖住叠加层。混合器偏移来自池（`Desktop.MixerOff`、`Overlay.MixerOff`、`Overlay2.MixerOff`），本口首槽的窗口记 0、
不经混合器（第一个口的层 2 在槽 4）。四个寄存器（`src_color`、`dst_color`、`src_alpha`、`dst_alpha`）的取值照 Linux
`vop2_parse_alpha` 算（`RkgDispCalcMpoAlpha`）[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1804-1861]：

| 混合 | 对应 vop2_setup_alpha 的入参 | 四个寄存器 |
|---|---|---|
| 不透明（`Blend` = 0） | 源不用像素 Alpha、全局 Alpha `0xFF`；目标预乘、像素 Alpha 往上传 | `0x00FF01A0`、`0x00FF0060`、`0x20`、`0x74` |
| 预乘 Alpha（`Blend` = 1） | 源预乘、用像素 Alpha；目标同上；`Cd = Cs + (1 − As) × Cd` | `0x00FF0124`、`0x00FF0060`、`0x24`、`0x74` |
| 桌面隐藏（只给层 0） | 源全局 Alpha 0：源的颜色与 Alpha 都乘 0，下层原样透出 | `0x000001A0`、`0x00FF0060`、`0x20`、`0x74` |

叠加窗口按自己平面的 `Blend` 写。桌面窗口按 `RkgDispCalcMpoDeskBlend` 定（硬件要求：每个平面单独开关 Alpha 混合，平面之间
按预乘 Alpha 混合 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:16-17]）：

| 层 0 的状态 | 这一帧之后本口有开着的叠加层 | 桌面混合器 |
|---|---|---|
| 开着，`Blend` = 1 | 有 | 预乘 Alpha |
| 开着，`Blend` = 0 | 有 | 不透明 |
| 列在表里而关着（系统只让叠加层显示） | 有 | 桌面隐藏：桌面窗口仍扫上一帧，但不遮挡叠加层；没有平面覆盖的地方是背景色（黑） |
| 任意 | 没有（叠加层全关、单平面的普通设扫描地址） | 不透明：桌面之下只有背景，桌面的 Alpha 会让背景透出来 |
| 这次没列 | 有 | 沿用本口上一次列出时的状态（初值按预乘 Alpha：系统把桌面放在层 0 时开发板实测 `Blend 0x1`；按同一份清单关窗的各调用点之后回到初值，见[复位时关掉全部叠加窗口](#复位时关掉全部叠加窗口)） |

谁写桌面混合器：

- 多平面提交的写清单（`RkgDispCalcMpoFlipTable`）：排在清单最后，与各层同一笔 `CFG_DONE`。"这一帧之后开着的叠加层"是这次
  开着的层加上这次没提而原来开着的层（`RkgDispMpoFlipPrepare`，`driver/dispout_mpo.c`）。
- 只提层 0 的翻页（`RkgDispCalcMpoDeskOnlyTable`，见[只提层 0 的翻页](#只提层-0-的翻页)）：本口有开着的叠加层时写四笔，
  与桌面地址同一笔 `CFG_DONE`；没有开着的叠加层时一笔不写。
- 关窗口的清单经 `RkgDispMpoFlipEmit` 写完之后，本源再没有开着的叠加层时写回不透明（`RkgDispMpoDeskMixOpaque`），
  与关窗同一笔提交；各条关窗路径（平面数变少、关平面翻页、普通设扫描地址、模式切换的慢路径）都经过它。
- 复位与蓝屏的清单（`RkgDispCalcMpoResetWrites`）：本口关过窗口时同一笔写回不透明。
- 第一个口换窗与第二个口绑桌面：写成不透明（见[图层池](../layer-pool/design.md#层序计划)）。

### 层 0 带缩放的桌面窗口写表

虚拟模式下系统让平面 0 自己放大：核对收下的层 0 可以只扫分配中的一块、目标矩形不铺满源模式（见
[能力与配置核对的设计](../caps-check/design.md)第 10 条）。翻页一侧每口记一份"上一次写进桌面窗口的层 0 几何"
（`Disp->Desk.DeskL0[Port]`，只由翻页一侧读写，不拿锁，与窗口几何记录分开）：这一次层 0 的几何与上一次相同就只换
扫描地址，不同就写整张表——整幅 1:1 按窗口几何记录，带缩放按复合几何排表（`RkgDispMpoLayer0Table`，与核对
同一张表，经 `RkgDispVop2DeskTableWritesL0` 执行），与本帧地址同一笔 `CFG_DONE`；换模式与第二个口绑定换过
窗口描述之后第一次翻页照现行写整张表，这一次层 0 若带缩放，以层 0 的复合几何为准。几何变化的那几笔经日志环由
DPC 写一行（每口前 32 次，之后只计数），正常桌面整幅 1:1 不变时没有这一行。细节与日志格式见
[Cluster 窗口与 AFBC](../cluster-afbc/design.md#层%200%20带缩放时的桌面窗口写表)。

### 只提层 0 的翻页

系统只提层 0（不提任何叠加层）而层 0 开着时，驱动这一次不换任何叠加窗口，但层 0 的状态可能变了（例如系统把桌面
关掉一帧再打开）。驱动按这一次的状态记下层 0，本口有开着的叠加层时把桌面混合器的四笔排进写清单：第 0 笔留给翻页
本体的桌面地址，第 1～4 笔是混合器（`RkgDispCalcMpoDeskOnlyTable`），四笔与桌面地址同一笔 `CFG_DONE` 生效，与列出
叠加层的翻页走同一个写点（`RkgDispMpoDeskOnlyPrepare`，`driver/dispout_mpo.c`）。

层 0 的状态由 `RkgDispCalcMpoLayer0Plan` 算，与列出叠加层的翻页是同一个纯函数：

| 这一次的平面表 | 层 0 的状态 |
|---|---|
| 层 0 列着而关着 | 隐藏 |
| 层 0 列着而开着，`Blend` = 1 | 预乘 Alpha |
| 层 0 列着而开着，`Blend` = 0 | 不透明 |
| 层 0 没列 | 沿用本口上一次的状态 |

- 本口没有开着的叠加层时一笔混合器都不写：桌面之下只有背景，混合器留下不透明（`RkgDispCalcMpoDeskBlend` 回 0）。
- 桌面窗口在本口首槽（`Desktop.MixerOff` 为 0）时不经混合器，同样一笔不写。
- 每次这样的翻页都写四笔，不只在取值变化时写：Linux 每次提交都按全部平面重算并写混合器
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2005-2011]
  [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2357-2382]。每帧多四笔，与列出叠加层的翻页相同。
- 层 0 的状态在这一次里改变时记一行日志：`disp.mpo: flip3 source <源> port <口>: layer 0 only, layer 0
  <hidden|opaque|premultiplied> -> <同样三种之一>, desktop mixer <同上> with overlay(s) 0x<位图> open`。
  每口前 16 次写出，之后只计数。
- 层 0 提了而关着、叠加层也没有开着的那一次不经过这一支：它按关平面处理（本口叠加窗口全关、桌面地址不写，桌面窗口
  按[全部平面关闭的规则](#全部平面关闭的规则)关闭或保持开启），
  桌面混合器由 `RkgDispMpoDeskMixOpaque` 写回不透明。

与参考不同的一处：Linux 对 Cluster 窗口一律用像素 Alpha（"Mix output data only have pixel alpha"）
[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2035-2040]。本驱动 `Blend` = 0 时 Cluster 窗口同样按不透明配：
`X8R8G8B8` 与视频平面的缓冲按 ARGB8888 取数，Alpha 字节没有约定，用它会让不透明的平面透出下层。

Cluster 窗口自己的混合级（`CLUSTERn_MIX_*`，CLUSTER1 在 `0x620`、CLUSTER2 在 `0x630`、CLUSTER3 在 `0x640` 起四个寄存器）：
Linux 每次提交都给 Cluster 窗口写一遍，单窗口模式下把窗口的像素 Alpha 往主混合器传
[参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1893-1954、2365-2374]。平面没有全局 Alpha，四个值固定是
`0x000001A1`、`0x00FF0061`、`0x20`、`0x74`；叠加的 Cluster 窗口随写表每帧写，Cluster 桌面在换窗与绑定时写。

- 预乘 Alpha 的那四个值与光标绑定写的相同，开发板 Linux 会话在 `0x650`、`0x660`、`0x670` 读到过同一组。
- 窗口在本口首槽（`MixerOff` = 0）时不经混合器，四笔都不写。

## DSP-MPO-FLIP-FIELD 拒绝字段与原因名

拒绝时返回原因码、一个寄存器都不写，`Writes` 是 0。原因码的英文名见 `RkgDispCalcMpoWinName`
（Esmart 表）与 `RkgDispCalcMpoClName`（Cluster 表），两表共有的条目在翻页的清单里按字段码归并：
Cluster 的电源域不过落成字段 `the cluster power-domain check`（取值是电源子结论），Cluster 平面带翻转落成
字段 `Flags (a cluster window takes no flip)`（`RkgDispMpoFlipPlane`，`driver/dispout_mpo_calc.c`）。

Esmart 表的原因码：

| 原因 | 何时 |
|---|---|
| `the window is not one of the esmart windows` | 窗口是 CLUSTER2 等非 Esmart 窗口 |
| `the format is not one of the three 32-bit rgb formats` | 格式不是 21、22、32 |
| `the source rect is negative, empty or larger than 4096x4320, or the mode is empty` | 源矩形左上为负、宽高不为正、超过 4096×4320，或本口有效区为 0 |
| `the destination rect is entirely outside the mode` | 目标矩形整块在屏幕外 |
| `the clipped source or destination is smaller than 4x4` | 裁剪后源或目标小于 4×4 |
| `the pitch is 0, not a multiple of 4, or shorter than one source row` | 行距为 0、不是 4 的倍数，或装不下一行 |
| `the scan address is 0, not page aligned, or the window runs past 4 GiB` | 地址不合格，或最后一行越过 4 GiB |
| `a read channel id is 0 or above 0xE, or the two ids of the window are equal` | 读通道号越界或两个同号 |
| `the scale factor is outside 1/8 to 8` | 倍率越界 |
| `the source width is odd in a downscale` | 降采样时源宽是奇数 |

窗口写表的 11 条拒绝码里，"源矩形不合"一个码盖住四种字段错（源左为负、源上为负、宽高不为正、超过 4096×4320）
另加本口有效区为 0，因此驱动按入参再判一遍是哪一个字段，日志写出字段名与取值
（`RkgDispCalcMpoWinRejectField`、`RkgDispCalcMpoWinFieldName`，`driver/dispout_mpo_calc.c`）。

叠加平面的布局与窗口类别不配时的两条，原因在排表这一层判、不进写表：

| 原因 | 何时 | 字段与取值 |
|---|---|---|
| `an AFBC plane cannot be scanned on an Esmart window` | 分配记录的布局是 AFBC，而这个叠加平面的窗口是 Esmart | `the allocation layout (0 linear, 1 afbc)`，取值 1 |
| `the overlay window write table rejected the plane` | Cluster 窗口的 AFBC 平面源矩形越出分配 | `SrcRect against the allocation record`，取值是越出的坐标 |

两条都整次拒绝、写清单 0 笔，回给系统仍是 `STATUS_SUCCESS` 并记成已扫（与其余拒绝同一套口径，见"拒绝之后"）。
不降级成线性：AFBC 的缓冲按线性扫会画出超块头的字节，而 Esmart 窗口没有解码器可用。

## DSP-MPO-FLIP-EMIT 桌面与叠加平面一笔提交

一个源同时接目标 0 与目标 1 时，现行 `RKG_DISP_MPO_FLIP` 只有一个 `Port`，待生效与已生效记录也是每源每层一份，
不能把同一层只写到第一个口。`RkgDispMpoFlipPrepare` 因此对含层 1 或层 2 的复制源调用走既有拒绝路径：补充原因以
`clone: targets 0 and 1` 开头，一笔寄存器都不写，仍按原规则登记完成；仅层 0 的翻页与关窗请求不受影响。
两个 VP 在复制时仍各自扫描桌面，拒绝叠加不等于 VP1 停止取数。

第 3 版设扫描地址的平面表里，层 0 是桌面、层 1 与层 2 是叠加平面；平面在表里的次序不限，
驱动按层号归位后取。带叠加层（要写或要关）的那一次，驱动分两步做：

1. 先排写清单（不访问寄存器）：读各开着的叠加平面的分配记录，把段内地址换算成 PA（整块长度按格式与布局取：
   `RkgDispCalcMpoPlaneSpan`——线性 RGB 与打包 YUV 是行距 × 高，半平面 YUV 是色度起点加色度平面，AFBC 是超块头加数据区
   的总长），再按分派给每层定窗口、按窗口类别与布局排写表。这次要让出的窗口按窗口读一次使能位（已经关着的不排笔），
   它的关窗笔排在各层之前。任一条不合就整次拒绝，写清单 0 笔——连桌面的地址都不写。
2. 再写寄存器：先核一次桌面地址，`RkgDispCalcBaseWriteTable` 返回 0 就整次拒绝、叠加窗口的笔一笔不写。
   地址合格才写关窗的笔、各叠加平面的写表与混合器四笔（影子寄存器，不发 `CFG_DONE`），紧接着写桌面窗口的地址并发那一笔
   `CFG_DONE`。各层的内容同一个帧起点生效。

第 0 笔是桌面窗口的 MST，偏移按桌面窗口的类别（Esmart 的 `REGION0_YRGB_MST` 在 `+0x14`，DeskCluster 换的
CLUSTER1/CLUSTER2 的 `YRGB_MST` 在 `+0x10`）；之后是先关窗的笔，再按层 1、层 2 依次接各叠加平面的窗口写表（Esmart
12 笔、YUV 14 笔、Cluster 线性 13 笔、Cluster AFBC 20 笔）、混合器四笔（本口首槽的窗口没有）与 Cluster 窗口自己的
混合级四笔，最后是桌面混合器四笔（桌面在本口首槽时没有）。例：开发板原文的两平面（CLUSTER2 桌面加线性 CLUSTER3）是
1 + 13 + 4 + 4 + 4 = 26 笔；三平面（AFBC 的 CLUSTER3 加线性的 ESMART2，ESMART2 在槽 4 没有混合器）是
1 + 20 + 4 + 4 + 12 + 4 = 45 笔；第一个口单层 NV12 在 ESMART2 是 1 + 14 + 4 = 19 笔，层 1 的 RGB 换成 NV12 时多
CLUSTER3 的两笔关窗（`RkgDispCalcMpoFlipTable`，`driver/dispout_mpo_calc.c`）。
清单数组的容量是 61 笔：桌面地址 1 + 桌面混合器 4 + 两个叠加平面都按 AFBC 的 Cluster 写（各 20 + 4 + 4）。第一个口缺省布局的
两个叠加窗口 CLUSTER3、CLUSTER2 都可以按 AFBC 打开；CLUSTER2 在槽 4 没有混合器，实际最多 57 笔。关窗的笔挤不进这张最坏
组合：池里只有两个叠加窗口，两个都写着的时候没有窗口可关，只关不写时最多 1 + 2 + 2 + 4 = 9 笔。
这条不变式靠调用方按池分派窗口成立，排表函数本身不依赖它：关窗、各层写表、各层混合器、Cluster 混合级与桌面混合器
每一段追加之前都核一次余量，装不下时整次拒绝，原因是 `the overlay write list has no room for these writes`，
`value` 是排进这一段需要的总笔数，写清单 0 笔、一个寄存器都不写。

- 第 0 笔进清单仅为让单测能逐笔核对"两平面与单平面写的是同一笔桌面地址"。真正写它的是翻页本体，
  写清单里这一笔不由驱动重写一遍（`driver/dispout_flip.c` 的每帧写点）。这次不换桌面时第 0 笔全 0，清单的
  `Desk` 为 0。
- 第 0 笔的取值是层 0 上下文里的段内地址，翻页本体写的是核对后的扫描地址：光圈段的 IOVA，两者逐位相同。
- 这次没有叠加层要写或要关（仅换桌面）时驱动不经过这张表，交给本体一张空清单：写点写桌面窗口的 MST 与那一笔
  `CFG_DONE`，没提的叠加窗口一笔不动。
- 层 0 的判据与单平面相同（源号、开着、有上下文），由 `RkgDispCalcMpo3Check` 按平面数 1 核一遍。不合就整次拒绝，
  叠加窗口也不写。
- 层号越过本口放行的平面数或同一层出现两次、池里对不上这一层的窗口、平面数超过本口放行的平面数（开关 `Mpo` = 0 与
  探测档仅放行一个平面）、开着的叠加平面没有上下文、分配记录与源矩形不符、段地址换算不出来、窗口写表拒绝——都整次拒绝，
  一笔寄存器都不写。
- 同一层既要写又要关（`Layer` 与 `CloseMask` 同时置了这一层）时写表按 `RKG_DISP_MPO_FL_LAYER` 拒：归位已经排除了这种
  组合，这一条仅防调用方填错。同一个窗口既在 `CloseWin` 里又分给了开着的一层时同样拒。
- 每个开着的叠加平面的编号与写表计算的窗口 MST 记进本源"待生效的一笔"（`RkgDispMpoPend`），与同一次调用的层 0
  一起，由本口 `CFG_DONE` 在这一笔之后自清的那一次帧起点整笔生效（见[多平面完成上报](../plane-vsync/design.md#编号的流转)）。
  层号到窗口的对应另记在 `MpoFlipWin`：翻页写表带窗口的全部身份，关窗与复位按这份记录找窗口，不经过图层池的启用
  （`RkgDispMpoFlipEmit`，`driver/dispout_mpo.c`）。写清单先进硬件、再改这两份记录：先记的话，PASSIVE 的写点与垂直同步
  之间插进一次锁存时，完成会在写入之前上报一帧。

开关 `Mpo` = 0 与探测档仅放行一个平面，系统仍可能带两个平面来，也可能仅带一个叠加层：前者按放行数拒
（`more planes than this port allows` 或 `probe mode`），后者按层号拒（层 1 越过放行数 1），寄存器一笔不写。

拒绝写对象、字段与取值，每一次拒绝都计数，日志按源限频（见"拒绝的计数与日志"）。

### 只换叠加平面

这次没有层 0（或层 0 关着）而有叠加层要写或要关时，走 `RkgDispMpoOverlayFlip`，不经翻页本体
（`driver/dispout_flip.c`）：

1. 写清单仍然由 `RkgDispMpoFlipPrepare` 排，桌面地址传 0，第 0 笔留空。
2. 口关着（显示器关）时一笔不写：叠加层的编号与 MST 直接记成已扫，完成由还在出帧的口代报，与翻页本体的关口分支同一个
   口径。第一个口没接管、第二个口没点亮时拒绝。
3. `RkgDispMpoFlipEmit` 写各叠加层的写表与关窗的笔、记待确认的编号与地址（写清单里关窗的笔已经在各层之前）；
   最后发本口一笔 `CFG_DONE`。桌面窗口的 MST 不写，桌面照旧扫上一帧。

生效与完成上报与带桌面的那一次相同：这一笔整笔生效后，DPC 仍然报层 0（编号不变）与这一层（新编号）。

层 0 列在平面表里而 `InputFlags.Enabled` = 0（系统把桌面层关掉、只让叠加层显示，例如无边框全屏的程序放在层 1）时，
系统照样给层 0 一个 `PresentId`，翻页项的图层位图里有层 0。驱动不写桌面窗口：叠加层压在桌面窗口上面显示，桌面窗口
继续扫上一帧。层 0 这一笔的编号由 DDI 入口记进同一笔（只有编号、没有地址，`RkgDispMpoCallRecord`，
`driver/dispout_flip.c`），与开着的叠加层一起生效、一起报出；这一笔一个寄存器都没写时（层 0 关着且没有开着的叠加层），
本口 `CFG_DONE` 早已自清，下一个帧起点就生效。被拒时由拒绝路径直接记成已生效（`RkgDispMpoFlipRefusePages`）。
不记层 0 时，DPC 一直报层 0 上一笔的编号，这次翻页等不到完成，约 2 秒后按翻页队列超时进入超时恢复
（开发板实测：`d3d11probe -dflip` 的一笔层 0 关、`present id 984`，层 1 在 CLUSTER3 开着、`present id 19970`；19970 已报出，
984 没有报出，2.35 秒后超时恢复）。

### 关平面与平面数变化

叠加窗口开着以后，系统用三种方式不再要这一层：平面数为 0 的关平面翻页、第 3 版把这一层提出来而 `InputFlags.Enabled` = 0、
普通的设扫描地址（WDK 要求这时关掉全部非主平面）。这三种都要把那几层叠加窗口关掉，不关的话窗口停在最后一张叠加画面上，
而且它还在取数。第 3 版这一次没提的层不算"不要"：WDK 要求它照旧显示，驱动不动它的窗口
[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation]。

关窗口按窗口类别：Esmart 两笔——`REGION0_CTRL` 清 `WIN_EN` 与 UV 交换，`CTRL0` 清 `Y2R`；Cluster 两笔清 `WIN_CTRL0` 与
`CLUSTER_CTRL` 的使能位。格式位与其它位保持现值，由 `RkgDispCalcMpoWinCloseWrites` 或
`RkgDispCalcMpoClusterCloseWrites` 提供。Esmart 清 UV 交换与 `Y2R` 的原因：同一个窗口在相邻两帧可能承载 RGB 与 YUV
平面，第一位留着会让下一个平面按 YUV 解读，Y2R 留着会让 RGB 平面先做一次 YUV 到 RGB 的转换；桌面窗口的写表不管这两位，
停设备、交回固件与第一个口换回 ESMART2 桌面之前都先关叠加窗口。
清单类型与多平面提交相同：第 0 笔留位（桌面地址归翻页本体写），关窗口的笔从第 1 笔起，`Layer` 写
`RKG_DISP_MPO_LAYER_NONE`，因此写点不为它记编号与地址；关窗那一处（`RkgDispMpoClosePort`）把这一层记进待生效的
一笔，记成关掉、编号 0（见[多平面完成上报](../plane-vsync/design.md#编号的流转)）。
第 3 版提了而关着的叠加层也带一个 `PresentId`：系统的翻页项同样比这一层。第 3 版 DDI 入口在写点之后把它补进同一笔
（`RkgDispMpoCallRecord`；窗口早已关着、这一笔没写关窗时也一样），与同一笔的层 0 编号一起生效、一起报出
（见[多平面完成上报](../plane-vsync/design.md#关掉的平面的编号)）。
清单的 `Port` 取自调用方，就是要关的那个口：写点按清单的 `Port` 判本口，端口对不上一笔都不写。

| 情形 | 走哪一处 | 提交 |
|---|---|---|
| 平面数为 0，或层 0 提了而关着、本源也不剩任何开着的叠加层（含未列出的叠加层；第 1 版与第 3 版核对均返回 `RKG_DISP_MPO_OFF`） | `RkgDispMpoApply` 的全部平面关闭分支 → `RkgDispMpoAllOffRun`（纯函数 `RkgDispCalcMpoAllOffPlan`、`RkgDispCalcMpoAllOffDesk`）：在同一次中断同步内关闭开着的叠加窗口；桌面窗口按下面的[全部平面关闭的规则](#全部平面关闭的规则)关闭或保持开启 | 关了叠加窗口或桌面窗口的口各一笔 `CFG_DONE`；关了桌面窗口的口在 `PASSIVE_LEVEL` 等自清 |
| 第 3 版提了而关着的叠加层、以及层换窗口时让出的窗口（写清单的 `CloseWin`），层 0 开着 | 写清单里（`RkgDispCalcMpoFlipTable` 排在各个平面之前），由每帧写点的 `RkgDispMpoFlipEmit` 写出去，紧接着 `IssueBase` 写桌面地址；记账也在 `RkgDispMpoFlipEmit` | 与桌面地址同一笔 `CFG_DONE` |
| 第 3 版提了而关着的叠加层与让出的窗口，没有层 0 | `RkgDispMpoOverlayFlip` 里 `RkgDispMpoFlipEmit` 写整张清单 | 本口一笔 `CFG_DONE` |
| 普通的设扫描地址与第 1 版（没有清单） | 每帧写点里两层各关一遍，紧接着 `IssueBase` | 与桌面地址同一笔 `CFG_DONE` |
| 模式切换的慢路径（普通的设扫描地址，`RkgDispFlipApply` 的端口循环，PASSIVE） | `RkgDispMpoCloseRun` 只关本口：两层各关一遍，写、本口 `CFG_DONE` 与记账在同一次中断同步里；本口这次不写桌面（缓冲配不上描述）时同样关 | 每口一笔 `CFG_DONE`，桌面窗口随后由 `RkgDispSwitchDesk` 另发一笔 |
| 第一个口换模式与关停，进待机之前（`RkgDispPort0SetMode`、显示器关停的关图层一步） | `RkgDispMpoPortClose` → `RkgDispMpoCloseRun` 只关第一个口：两层各关一遍，在同一次中断同步里；随后关桌面窗口的入口等提交位 | 本口一笔 `CFG_DONE` |
| 超时恢复两个阶段、停止设备、蓝屏 | `RkgDispMpoPlanesReset` 或 `RkgDispMpoBsClose`，见下一节 | 每口一笔 `CFG_DONE` |
| 第 3 版这一次没提的叠加层 | 一笔不写：照旧显示 | 无 |
| 开关 `Mpo` = 0、本口没有翻页写过的叠加窗口、适配器上未发生过两平面提交 | 一笔不写，也不读寄存器；跳过时每口写一次原因 | 无 |

- 第 1 版与第 3 版的关平面入口归一处：两个核对的纯函数各返回一个 `RKG_DISP_MPO_OFF`，两个 DDI 都把它交给同一个
  `RkgDispMpoApply`，关窗口仅在那一处做。WDK 显示 DDI 的 `DXGK_MULTIPLANE_OVERLAY_PLANE3` 与
  `DXGK_PLANE_SPECIFIC_INPUT_FLAGS` 仅定义逐平面的显示使能位，未规定全部平面 `Enabled` 为 0 或平面数为 0 时关闭显示源
  （显示源可见性归 `DxgkDdiSetVidPnSourceVisibility`）
  [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-66]
  [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_plane_specific_input_flags.md:58-61]。
  因此全部平面关闭本身不要求关桌面窗口；桌面窗口是否关闭只取决于它扫描的地址会不会在报完成之后被撤下，见下面的
  [全部平面关闭的规则](#全部平面关闭的规则)。集合变化行在层 0 的 `InputFlags.Enabled` 为 0 时末尾附注
  `(input flag only; the desktop window disposition is in the all planes off line)`，区分入参平面位与桌面硬件窗口状态。

#### 全部平面关闭的规则

全部平面关闭（系统关平面，以及第 1 版、第 3 版关掉全部平面的呈现）时，每个接着本源的口按下面的次序判定桌面窗口，
目标 2 的 CLUSTER0 按同一次序判定（纯函数 `RkgDispCalcMpoAllOffDesk`，`driver/dispout_calc.c`）。桌面窗口的使能位与
扫描地址（`YRGB_MST`；AFBC 时与 `AFBCD_HDR_PTR` 同值）在中断同步里读寄存器取得。两项分开取值：关不关桌面窗口由
口就绪一项定，关窗之后等不等本口 `CFG_DONE` 由待机一项定。

1. 本口的桌面窗口没有开着：只关开着的叠加窗口。
2. 口就绪、显示 IOMMU 就绪（`RkgVopMmuReady`），且桌面窗口的扫描地址在光圈之内（页表规划的光圈
   `[ApertureBase, ApertureBase + ApertureSize)`，开发板上是 `[0x40000000, 0x80000000)`）：同一笔提交关掉桌面窗口与开着的
   叠加窗口，清 `DeskL0` 几何缓存（下一笔开着层 0 的翻页写整张表重开），发本口 `CFG_DONE`；待机一项为 0（本口在出帧）时，
   DDI 入口在记录完成编号与发布写组之后、且处于 `PASSIVE_LEVEL`，经 `RkgDispMpoAllOffWait` 轮询等待 `CFG_DONE` 自清，
   之后才返回、报这次呈现完成；`DIRQL` 下不睡眠，完成随同帧的 `PresentId` 锁存后上报。理由：上报完成之后，系统就可以撤下
   这块缓冲（VidMm 发 `UNMAP_APERTURE_SEGMENT`，光圈表项改指哑页）；窗口若仍以 AFBC 扫描，会把哑页的非零内容当作超块偏移
   加到基址上，读出光圈之外的地址并触发显示 IOMMU 页错误（见[可上屏缓冲的设计](../../../kmd/memory/scanout-segment/design.md#关窗锁存先于撤下映射与-unmap-在扫核对)）。
3. 其余情况（扫描地址是固件画面或退役前扫描段留下的旧地址，经恒等窗口；IOMMU 没有就绪；口没有就绪，写进去也不会自清）：桌面层保持
   开启、继续扫描上一帧，只关叠加窗口。理由：这些地址不会因报完成而被撤下，保持开启可以避免整帧变成背景色。

当第一个口不出帧（PHY0 不出像素时钟或 VP2 待机）时，口就绪一项仍为 1，关窗照写进影子寄存器。因此，这一项只问"已接管且未关停"（调 `RkgDispCalcVp2Scanning`，待机两项按 0 传），口恢复出帧的第一帧就按关窗生效。若这一项也带上待机两项，不出帧的口就不写关窗，恢复出帧之后 VP2 会按旧表扫描已经撤下的主表面缓冲。

待机一项由纯函数 `RkgDispCalcMpoAllOffVpStandby` 给出（`In.VpStandby`）：第一个口取停扫描读窗口与页错误注入选口共用的
判据 `RkgDispCalcVp2Scanning` 的反值（`RkgDispVpScanning` 对 VP2 的结论），第二个口仍看 VP1 `DSP_CTRL` 的待机位 bit31。
第一个口在 PHY0 不出像素时钟（`Port0VpStandby` 非 0）或 VP2 待机时不在帧起点取影子寄存器，本口 `CFG_DONE` 不会自清，
等它只会等满 100 ms 的轮询预算；这一支与停扫描那一支读同一组输入、经同一个纯函数。处置行的 `wait mask` 因此不再包含这样的口。

处置行由 `RkgDispMpoAllOffNote`（`driver/dispout_mpo.c`）经 DPC 日志环写出，按（源，调用分类，处置类别）只写第一次，
此后仅计数（日志见下面"日志"一节）。
- Esmart 叠加窗口每次由关变开或由开变关时，`RkgDispMpoFlipEmit` 在写寄存器前后读取窗口使能位与地址，经 DPC 日志环输出
  `esmart window <窗口名> opened|closed: luma 0x<地址> chroma 0x<地址>, commit seq <序号>`；稳态逐帧翻页保持窗口开启，
  不重复输出该行。
- Esmart 叠加窗口的缩放行：`RkgDispMpoFlipPrepare` 排好写清单后，每个落在 Esmart 窗口上的层把（窗口、写表用的拉伸质量、
  写进 `SCL_CTRL` 的值）三项与这一层上一次写出的三项比较，不同时经 DPC 日志环输出
  `disp.mpo: flip3 source <源> port <口>: layer <层> window <窗口名> StretchQuality <原值>-><生效值> SCL_CTRL 0x<8 位十六进制>
  (plane <序号> InputFlags 0x<平面的 InputFlags>, change <n> of at most 32)`。原值是系统翻页给的
  `PlaneAttributes.StretchQuality`，生效值是 `RkgDispCalcMpoFlipQuality` 换算后写表用的值（1 照用，其余按 2，理由见
  [filter › design.md](../filter/design.md) 的"翻页时的拉伸质量"），例如 `StretchQuality 0->2 SCL_CTRL 0x00005959`。
  每口前 32 次变化写出，之后仅计数；窗口关掉时清记录，再开后的第一行把计数清零，每次开窗之后的稳态值都能写出。
  核对行只有核对时的拉伸质量，这一行给出翻页时的原值与写表实际用的值；`InputFlags` 的 `0x10` 是
  `IndependentFlipExclusive`，用来区分经桌面合成的翻页与独立翻页 [SDK: d3dkmddi.h:6284-6305]。
- 关窗口不需要另记状态：写点先读一次这一层窗口的使能位（偏移按窗口类别），是 0 就一笔不写。读仅在
  开关非 0、这一层翻页写过的窗口记录（`MpoFlipWin`）非 0、而且适配器上有过两平面提交（`MpoFlipCount` 非 0）时
  发生，没有叠加窗口的口每帧一笔不多读。
- 门看 `MpoFlipWin`（翻页或关窗写下的"这一层用哪个窗口"），不看启用标记 `MpoOverlayOn`：每帧写叠加窗口的那一路
  也不看启用标记，若按它关门，启用那一步没置位时写出去的窗口就永远关不掉。`DeskCluster` bit0 换窗后
  `HwCursor` = 1 的第一个口没有启用调用点，翻页照样写窗口，门按写过的记录走才关得掉。
- 第 3 版报的叠加平面没开时整次不拒绝：前提是本口放行这些平面（`RkgDispMpoAllowCheck` 返回 OK），
  `Mpo` = 1 而池给得少时仍按放行数拒。放行时桌面按原样写，关着的层由写点关掉。拒绝会把这一帧留在翻页队列里每帧
  重发，桌面也跟着不换帧。
- 第 3 版的判序是放行判据在前、关窗在后：仅当 `RkgDispMpoAllowCheck` 返回放行、层号归位也合格时才关窗；
  探测档返回 `probe mode`、开关 0 返回超过放行数，两者照原样拒，桌面地址与叠加窗口一笔都不写。
- 写窗口之前先把桌面地址按 `RkgDispCalcBaseWriteTable` 核一遍：不合格就整次拒绝，关窗口那一笔也不进影子寄存器。
- 关窗口先写后记：窗口笔与本口 `CFG_DONE` 写完之后才把这一层记进待生效的一笔（`RkgDispMpoClosePort`），调用方都在中断
  同步里，ISR 不会把未写的关窗与上一笔一起提前锁存。
- 模式切换的慢路径也关窗，原因：WDK 规定普通的设扫描地址只留主平面；超时恢复之后系统先发的就是这一次模式切换，
  只列层 0 的第 3 版翻页随后才来，那一次不动没列的平面。

## 复位时关掉全部叠加窗口

超时恢复之后，系统按只有主平面重新开始，只列层 0 的第 3 版翻页按 WDK 不动没列的平面。驱动不关的话，复位前开着的
叠加窗口一直盖在桌面上。开发板实测：TrackMania 超时恢复前的一笔把画面放在层 1 的 CLUSTER3（`pa 0xd81cb000`）上、
层 0 关着；超时恢复之后整屏全黑，之后几分钟系统不再发第 3 版翻页。另一个原因：第一个口的桌面换到 CLUSTER2 且
`HwCursor` = 1 时，叠加窗口没经池启用（`MpoOverlayOn` 为 0），只记在翻页记录 `MpoFlipWin` 里，停止设备的撤回与
蓝屏路径看不到它。因此复位、停止设备与蓝屏都按同一份清单关窗。

调用点：

| 调用点 | 日志里的调用点名 | 做法 |
|---|---|---|
| `DxgkDdiResetFromTimeout`（`driver/dispout_core.c` 的 `RkgDispTdrReset`） | `tdr reset` | `RkgDispMpoPlanesReset` |
| `DxgkDdiRestartFromTimeout`（`driver/dispout_core.c` 的 `RkgDispTdrRestart`） | `tdr restart` | `RkgDispMpoPlanesReset`；两个阶段之间若来过叠加翻页，这里再收掉 |
| `RkgDispStop` 关表那一步，在 `RkgDispMpoPoolDisableAll` 之前（交回固件与重启 GPU 设备都经过） | `stop` | `RkgDispMpoPlanesReset` |
| 第一个口整组写回之后（`RkgDispCursorAfterRestore`，`HwCursor` = 0）、恢复重放叠加池之前（`RkgDispResumeLayers`） | `port 0 write back`、恢复的调用点名 | `RkgDispMpoPortReset`：只取本口的候选，只清本口的池窗口与本口上的源的记录，并清本口的池启用记录，随后按池重新启用 |
| `RkgDispPostSystemDisplayEnable`（蓝屏画面） | 不写日志 | `RkgDispMpoBsClose`：任意 IRQL，不等待、不拿锁、不分配、不写日志、不改记录 |

清单由纯函数 `RkgDispCalcMpoResetWrites`（`driver/dispout_mpo_calc.c`）排：

1. 每口六个候选：池启用记录的两格（`MpoOverlayOn` 为 1 时的 `MpoOverlayWin`），两个源各两层的翻页记录（`MpoFlipWin` 的
   层 1、层 2，只放进该源所在的口，取口与翻页写表同一个函数）。
2. 跳过 0、前面已出现过的同一个窗口（两份记录常记同一个窗口）、已经关着的窗口。
3. 跳过等于任一口当前桌面窗口的候选，计进 `DeskSkip`：记录万一错位，也不能关掉正在扫桌面的窗口。
4. 每个要关的窗口按 `RkgDispCalcMpoCloseTable` 排关窗的笔：Esmart 三笔（第 0 笔留位加清 `WIN_EN` 与 UV 交换、清 `Y2R`
   两笔）、Cluster 三笔，都是只改那几位的读改写。
5. 本口有笔时加一笔本口的 `CFG_DONE`。

`RkgDispMpoPlanesReset`（PASSIVE）在中断同步里收集记录、读回使能位、清记录、写寄存器；中断没连上或同步没执行时直接做。
不等待提交自清。清掉的记录是层 1、层 2 在待生效与已生效两笔里的编号和地址、收下记录、这一层用哪个窗口（`RkgDispMpoRecordsClear`）；
层 0 的记录（源记录里的那一份）不动，桌面窗口照旧扫描、层 0 的翻页照旧确认；池启用记录不动，窗口的身份（读通道号等）
还在，下一次翻页仍写内容与 `WIN_EN`。复位之后系统发单平面翻页时只换桌面地址。
被复位的口的层 0 状态（只提叠加层的翻页沿用的那一份，见上面"这次没列"一行）回到初值预乘 Alpha：复位之后叠加层都关了，
复位前"层 0 关着"的状态留着的话，复位之后第一笔只提叠加层的翻页会把桌面窗口混合成隐藏。只复位一个口
（`RkgDispMpoPortReset`）时只回这一个口。

日志（`I`，每次一行）：

```text
disp.mpo: planes reset (<调用点>): overlay windows closed: port <口> <窗口>[, …]|none (no overlay window was open);
<n> write(s), CFG_DONE on port mask 0x<位>; <n> overlay record(s) cleared, <n> record(s) equal to a desktop window left
alone; desktop windows keep scanning (port 0 <窗口>, port 1 <窗口>); Mpo <K>, synchronized with the interrupt|done
directly (interrupt sync not available)
```

## 拒绝之后

多平面那两路的翻页项带多平面标志，系统按图层位图逐层比 `PresentId`；被拒的这次翻页仍在队列里等完成，不报就每帧
重发、约 2 秒后按翻页队列超时进入超时恢复（开发板实测，见[多平面完成上报](../plane-vsync/design.md#翻页被拒与超时恢复)）。
因此两个入口的每一次拒绝都仍然报完成，与[翻页](../../scanout/flip/design.md#拒绝之后)同一套口径：

| 拒绝发生在 | 记成已扫的 | 回给系统 |
|---|---|---|
| 层 0 的地址（`RkgDispFlipApply` 的每一支拒绝：口没就绪、段号不对、块不存在、模式不可用、地址越界、写点拒绝、慢路径超时） | 层 0 的地址与编号（`Src[].ScanPa` / `ScanPresentId`），平面表里各叠加层的编号（`MpoScanId`） | `STATUS_SUCCESS` |
| 两个入口自己的核对（放行数、层号、上下文、分配记录、窗口写表） | 整个平面表：层 0 的编号 + 各叠加层的编号 | `STATUS_SUCCESS` |
| 只换叠加平面的那一路的口没就绪 | 各叠加层的编号（层 0 不记，这一笔没提它） | `STATUS_SUCCESS` |
| 平面表读不出来（表为空、某个平面为空、平面数超过 3、源号越界、没有显示上下文） | 不记 | `STATUS_INVALID_PARAMETER`（保留改动前的返回码） |

- "读不出来"的四类输入按 WDK 由系统与用户态保证（平面的数据已经由可信的一方核过），出现就说明是缺陷；没有编号
  可读就没有可报的完成。判据在纯函数 `RkgDispCalcMpoCallReadable`。
- 层 0 的编号由翻页本体记（`RkgDispFlipRefuseMark`），它决定改报哪种通知；叠加层的编号按平面表记
  （`RkgDispCalcMpoRefusePlan` 从平面表计算各层编号与开着的层 0 的段/地址/编号，`RkgDispMpoFlipRefusePages` 把叠加层
  与关着的层 0 直接合进已生效的一笔）。开着的层与关掉的层都记：关掉的层也带一个 `PresentId`，翻页项的图层位图里有它。
- 入口自己的拒绝（放行数、层号、上下文、分配记录、窗口写表、口没就绪）这些记录不写任何寄存器：窗口、混合器与
  桌面地址都停在上一帧。开着的叠加层继续显示上一张内容；关掉的层窗口也还开着，下一帧翻页会重新写或关。这几层从
  待生效的一笔里去掉（这一笔没写窗口，帧起点的生效不能再按它们搬编号）。第 3 版入口跳过收下的编号
  （`RkgDispMpoCallRecord`）与集合变化行：各层编号已经直接记成已生效，DPC 下一张通知就报。
- 翻页本体拒绝时，本口的扫描地址可能已经写过（慢路径超时），或这次调用的叠加窗口笔已经进了影子寄存器、前一个口
  已经写过（每帧写点拒绝）；这些情况下面向目标的完成记账不变，拒绝行按实际写到的位置写（见
  [翻页 › 拒绝之后](../../scanout/flip/design.md#拒绝之后)的表）。
- `MpoCount` / `Mpo3Count` 不加（拒绝不算放行）；拒绝计数（`MpoReject` / `Mpo3Reject`、按（源，原因）的
  `MpoFlipRejects`）照旧加，翻页本体拒绝时也加（入口经 `RkgDispMpoFlipRefuseNote` 写那条行）。
- 拒绝行的原因、字段、取值不变，`status` 改写成 `0x00000000`，行尾补一句这笔怎样报完成（地址、编号、由谁报）；
  由本体拒绝时行尾还写清已经写进硬件的是什么（`RkgDispCalcFlipWroteName`）。
- 翻页本体拒绝时，入口另写一条 `the port cannot take this flip`：原因用本体留下的那一句，`value` 沿用本体原先回给
  系统的 `0xc000000d`，`status` 是这次的 `0x00000000`；这条行经日志环由 DPC 写出。本体自己那一行在多平面这一路
  不写（`RkgDispFlipRejectNote` 的 `Log` 参数为假），否则 PASSIVE/DISPATCH 下会同时出两行；非多平面路径仍只写
  本体那一行。
  本体只剩"没有源记录"（源号越界、参数为空、`GpuDisplay` 为 0）会返回失败，那种情况入口同样写一条拒绝行。

## DSP-MPO-FLIP-LOG 拒绝的计数与日志

每帧翻页在中断同步里进来（DIRQL），`GpuLog` 在 DISPATCH 以上直接丢弃，因此设扫描地址那几个函数自己写的日志行在板上
看不到（`GpuLogWrite`，`driver/log.c`）。两个多平面设扫描地址 DDI 的入口自己的拒绝经 `RkgDispMpoFlipRejectNote`，
翻页本体拒绝的那一条经 `RkgDispMpoFlipRefuseNote`（两者共用 `RkgDispMpoFlipNoteWrite`：计数与行只有一份），
带叠加层而收下的第 3 版翻页经 `RkgDispMpoFlipPassNote`（`driver/dispout_mpo.c`）：

1. 计数：本版本的拒绝数（`MpoReject` 或 `Mpo3Reject`）、按（源，原因）分格的 `MpoFlipRejects`、0xE03 的"最近一次拒绝"。
   每一次拒绝都计一格，因此 `gpudiag disp` 的 `mpo:` 行的 `rejects` 等于 `mpo v1 … v3` 那一行两个 `reject` 之和。
2. 限频：每源各计一份拒绝次数与通过次数，第 Nth 次按 `RkgDispCalcMpoFlipLogDue` 判，前 16 次、之后每 256 次写一条。
3. 写出：PASSIVE 与 DISPATCH 直接写；DIRQL 记进显示上下文里 8 条的日志环（`MpoLog`），DPC 每次进来先写出环里的记录
   （`RkgDispDpc`，`driver/dispout_irq.c`）。环满时最早的记录被盖掉，DPC 写一行被盖掉的条数。

一条记录是一次调用：第一行写源、平面数、口，拒绝时加造成拒绝的平面与层号、原因、字段、取值与返回码；之后每个平面一行，
写层号、是否开着与输入标志、平面标志、选中的窗口、上下文数、段号、分配句柄、段内地址与换计算的物理地址（仅换算首页）、
源与目标矩形、`PresentId`。

### 日志

- 拒绝（`W`）：`disp.mpo: flip<版本> source <N> rejected #<n> (Mpo <K>): <P> plane(s) in the call, port <口|none>; plane <i>
  layer <L>, reason <原因>, field <字段>, value <v> (0x<v>), status <返回码>[; <补充>][; <完成那一句>]`。入口自己的
  拒绝在平面表读得出来时 `status` 是 `0x00000000`、补充是 `no register written, recorded as scanned, <由谁报>`；
  读不出来时 `status` 是 `0xc000000d`、补充说明这次不报、系统会重发。本体拒绝的那一条 `reason` 是
  `the port cannot take this flip`、`value` 是本体原先回给系统的 `0xc000000d`、补充先是本体的原因，再是
  `<已写入的笔>, recorded as scanned, <由谁报>`（各平面的地址与编号在同一条记录后面的平面行里；已写入的一句按支不同：预核之前是
  `no register written`，慢路径超时是本口地址已写，每帧写点拒绝是叠加窗口笔进了影子寄存器或前一个口已写）。之后每个平面一行
  `disp.mpo: flip<版本> source <N> rejected #<n> plane <i>: layer <L> enabled <0|1> (InputFlags 0x<f>) Flags 0x<f> window <窗口>,
  ctx <c> seg <s> alloc <句柄> addr <段内地址> pa <物理地址>, src <l,t,r,b> dst <l,t,r,b>, present id <id>`。
- 通过（`I`，第 3 版写或关了叠加窗口的那一次）：`disp.mpo: flip3 source <N> pass #<n> (Mpo <K>): <P> plane(s) in the call,
  port <口>, overlay layers closed 0x<位图>, status 0x00000000`，之后每个平面一行，格式同上，`window` 是选中的 VOP2 窗口
  （层 0 是本口的桌面窗口，叠加层取写清单）。
- 平面集合变化（`I`，适配器报告了多平面叠加时；每次都写、不限频）：第 3 版收下之后本源开着的叠加层变了（开或关），
  `disp.mpo: flip3 source <N> set #<n> (Mpo <K>): overlay layers 0x<前> -> 0x<后>, <P> plane(s) in the call, port <口>,
  status 0x00000000[; layer <L> closed, unconfirmed present id <id> carried (reported once at the close) | ; layer <L>
  closed, nothing carried]`，之后每个平面一行，格式同上（`set #<n>`）。通过行限频，叠加层开与关的那一次靠这一行看；
  `carried` 的含义见[多平面完成上报](../plane-vsync/design.md#诊断：集合变化行、等待行与%20gpudiag%20记录)
  （`RkgDispMpoSetNote`，`driver/dispout_mpo.c`）。
- 路径几何（`I`）：路径映射或 `ClipRect` 真正改变源或目标矩形时，在有限频的平面行之后写
  `disp.mpo: flip3 source <源> port <口>: plane <层> -> port <口> dst <l,t,r,b> (scale 0x<x> 0x<y>)`。
  取值来自实际写表的 `DSP_ST`、`DSP_INFO` 与 `SCL_FACTOR`，不是源模式里的原始 `DstRect`；通过行没到限频写出次数时，
  几何变化仍保留这一行。按（源，层）记上一份口、矩形与因子，同一几何只写一次；平常 1:1 且无附加裁剪的路径不写
  （`RkgDispMpoPathNote`，`driver/dispout_mpo.c`）。
- 环被盖掉：`disp.mpo: flip log: <k> record(s) were overwritten before the DPC wrote them (<合计> so far)`。
- 关窗口：`disp.flip: mpo source <N> port <P> layer <L>: overlay <窗口> closed, ctrl @0x<偏移> 0x<现值> -> enable 0
  (<笔数> write(s) at 0x<偏移> and 0x<偏移>; commit sent here (no plane to write)|together with the desktop address)`，按层记
  （层 1、层 2），Esmart 与 Cluster 的关窗都是两笔；前 8 条逐条记，之后降 'D'。这一行在 DIRQL 同样被丢弃，关了哪一层看
  通过行的 `overlay layers closed`（`RkgDispMpoClosePort`，`driver/dispout_flip.c`）。`<窗口>` 由 `RkgDispCalcMpoWinLabel`
  按窗口编号取名，例如窗口 7 是 `CLUSTER3`；`RkgDispCalcMpoWinName` 收的是写表结果码，两套编号不能混用。
  第 3 版翻页自己关的窗口不写这一行，见本节末的补充行。
- 第 3 版翻页的补充行（`I`，每口前 32 行写出、之后只计数）：
  - 层换窗口：`disp.mpo: flip3 source <N> port <P>: layer <L> moved from <旧窗口> to <新窗口>`，同一层同一对窗口只在变化
    时写；
  - 关掉不再用的窗口：`disp.mpo: flip3 source <N> port <P>: overlay <窗口> closed, no layer lands on it (region0_ctrl
    win_en 0 and uv_swap 0, ctrl0 y2r 0)`；
  - YUV 平面：`disp.mpo: flip3 source <N> port <P>: plane <i> layer <L> window <窗口> yuv <NV12|YUY2> y2r <0|1> csc
    <bt601l|bt709l|bt601f|bt2020> uv 0x<色度地址>`，色度地址是写进 `MST_CBCR` 的整字。

  三行都由 `RkgDispMpoFlipPrepare` 记进日志环（`RKG_DISP_MPO_LOG_NOTE`，`driver/dispout_mpo.c`）。
- 关窗口跳过：`disp.flip: mpo port <P>: overlay close skipped (<原因>), no register read or write (Mpo <K>,
  layer <L>, two-plane commits <C>)`，原因有两种：`this layer has no overlay window`、`no two-plane commit on this
  adapter yet`。每口仅写第一次，之后仅计数，免得每帧一行（`RkgDispMpoCloseWin`，`driver/dispout_flip.c`）。
- 关平面翻页：`disp.flip: mpo<版本> source <N> planes <P>: all planes off, open overlay windows closed; desktop closed on
  0x<目标位图> (aperture address, wait mask 0x<掩码>), kept on 0x<目标位图>, not open on 0x<目标位图>; call: <分类>`。
  目标位图 bit0 是第一个口、bit1 是第二个口、bit2 是目标 2。`<分类>` 第 1 版写 `version 1 call (no present id)`；第 3 版写
  下一节的调用分类与 `plane 0 present id <id>`。前 8 条记 `I`，之后降 `D`；在 `DIRQL` 进入的一笔不写这一行
  （`RkgDispMpoApply`，`driver/dispout_flip.c`）。
- 全部平面关闭的处置行（经 DPC 日志环写出，按源、调用分类与处置类别只写第一次，此后仅计数；`RkgDispMpoAllOffNote`，
  `driver/dispout_mpo.c`），`<原因>` 是 `version 1 call`、`plane count 0`、`present with all planes disabled` 或
  `system plane-off call`：
  - 有目标按规则第 2 条关了桌面窗口：`all planes off (<原因>, plane 0 present id <id>): aperture address, desktop window
    closed on target mask 0x<位图> (mst 0x<地址>, wait mask 0x<掩码>), stays enabled on 0x<位图>, not open on 0x<位图>;
    open overlay windows closed, commit seq <序号>`。
  - 没有目标关桌面、有目标按第 3 条保持开启：`all planes off (<原因>, plane 0 present id <id>): not an aperture address,
    desktop window stays enabled (window <窗口名>) on target mask 0x<位图> scanning 0x<地址>, not open on 0x<位图>; open
    overlay windows closed, commit seq <序号>`。
  - 桌面窗口都没有开着：`all planes off (<原因>, plane 0 present id <id>): desktop window not open on target mask 0x<位图>;
    open overlay windows closed, commit seq <序号>`。

### 第 3 版调用的原始参数行

第 3 版设扫描地址的 DDI 入口在做任何判断之前，按限次把系统送来的结构原样记一组日志（`RkgDispMpoRawNote`）。只读系统给的
结构，不改任何记录与寄存器，不影响这次调用的处理与返回值。用途：核对系统实际送来的字段（平面是否开着、`PresentId`、
上下文与地址），不依赖翻页本体的判读；判断"平面关闭"的调用是哪一种。DIRQL 时经日志环由 DPC 写出。

调用的分类（`RkgDispCalcMpoRawKind`）。依据：dwm 的每一次呈现都带非 0 的 `PresentId`；系统自己发的关平面（例如销毁一块
正在平面配置里的分配之前）没有对应的呈现，`PresentId` 是 0。

| 分类 | 判据 | 日志里的名字 |
|---|---|---|
| 呈现 | 前 3 个平面里至少一个开着 | `present (a plane is enabled)` |
| 关掉平面的呈现 | 没有开着的平面，至少一个平面带非 0 的 `PresentId` | `present that turns the planes off (no plane enabled, a present id is set)` |
| 系统关平面 | 没有开着的平面，`PresentId` 全是 0，含平面数 0、平面表或平面指针为空 | `system plane off (no plane enabled, every present id is 0)` |

限次（`RkgDispCalcMpoRawDue`）：显示上下文建好之后的前 6 次第 3 版调用都记；之后只记没有开着的平面的调用，再记 4 次。
计数是 `RKG_DISP` 的 `PlaneDiag.MpoRawSeen` 与 `MpoRawOffSeen`。另外，本源翻页带的合成后参数与上一次不同时（指针为空按全 0 比）
不受限次再记一组，第一行括号里带 `post composition change <k> of at most 64`，每源每次加载最多 64 组
（`RkgDispCalcMpoFlipPostDue`；用途见[合成后缩放](../post-composition/README.md)）。

一组日志的第一行是调用本身，之后每个平面两行（一行超过日志单行上限 512 字节会被截断）：

```text
disp.mpo: flip3 source <N> raw #<n> (<分类>; Mpo <K>, irql <I>[, post composition change <k> of at most 64]): <P> plane(s), InputFlags 0x<f> OutputFlags 0x<f>
duration <d> target flip time <t> hdr metadata <指针> post composition none|<指针> (flags 0x<f> src <l,t,r,b> dst <l,t,r,b> rot <r>)
disp.mpo: flip3 source <N> raw #<n> plane <i>: layer <L> word@4 0x<值> present id <id> InputFlags 0x<f> (enabled <0|1>)
OutputFlags 0x<f> max immediate line <n>, ctx <c> hContext <句柄> alloc <句柄> seg <s> addr <段内地址> pa <物理地址>,
private data <n> bytes
disp.mpo: flip3 source <N> raw #<n> plane <i> attributes: Flags 0x<f> src <l,t,r,b> dst <l,t,r,b> clip <l,t,r,b> rotation <r>
blend <b> color space <c> stretch <s> sdr white <w> dirty rects <n>
```

- 平面指针为空时那一行写 `plane <i>: null`。
- `word@4` 是平面结构偏移 4 处的 4 字节，即 `LayerIndex` 与 `PresentId` 之间的对齐填充，不保证为 0。系统若按另一种布局
  填写，这里会出现本应是 `PresentId` 低位的值，可与 `present id` 一项对照。
- 查看方法：在内核日志里搜 `disp.mpo: flip3 source <N> raw #`。

拒绝行的 `status` 是被拒之后回给系统的值：正常是 `0x00000000`（完成已登记）；平面表读不出来时仍是
`0xc000000d`。行尾的完成一句由 `RkgDispCalcFlipRefuseName` 给，已写入的部分由 `RkgDispCalcFlipWroteName` 给，
与翻页本体那一行同一个口径。

拒绝的原因（`RkgDispCalcMpoFlipName`）里，与层号、口和写清单容量有关的几条：

| 原因 | 何时 |
|---|---|
| `the layer index is beyond what this port allows or used twice` | 开着的平面层号不小于本口放行的平面数，或同一层出现两次；补充说明写放行的层号范围 |
| `more planes than this port allows` / `probe mode` | 平面数超过本口放行的平面数；探测档另写 `probe mode` |
| `the source id is out of range` | 源号不是 0 或 1 |
| `the plane has no context data with a segment address` | 开着的平面没有上下文（层 0 与叠加层同一条） |
| `the port cannot take this flip` | 第一个口没接管、第二个口没点亮，或翻页本体拒了层 0 的地址（补充说明是本体的原因） |
| `the overlay write list has no room for these writes` | 写清单余量不够下一段的笔（容量 61 笔）；`value` 是需要的总笔数。按池分派窗口时不会出现，出现说明调用方给了池以外的窗口 |

## 依赖

- 依赖[图层池](../layer-pool/design.md)（`DSP-MPO-POOL`）：每层的窗口、混合器偏移与读通道号取自池。
- 依赖[能力与配置核对](../caps-check/design.md)（`DSP-MPO-CHECK`）：层号归位与逐平面判据由核对的纯函数提供。
- 依赖[Cluster 窗口与 AFBC](../cluster-afbc/design.md)（`DSP-MPO-AFBC`）：Cluster 叠加窗口的 13 笔写表与电源核对。
- 依赖[翻页](../../scanout/flip/design.md)（`DSP-SCAN-FLIP`）：桌面地址的核对、写点与读回确认由翻页本体
  `RkgDispFlipApply` 做；本模块只在它的写点前后接上叠加窗口的写表。
- 被依赖：[多平面完成上报](../plane-vsync/design.md)（`DSP-MPO-VSYNC`）读本模块记下的地址与编号。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 编号经翻页本体跟地址一起记 | 降级、扫描固件帧缓冲、关着的口这些分支已经决定"地址算不算已扫"，编号跟着同一个决定走，不另写一套 | 第 3 版入口自己记编号：本体走到降级分支时，编号与地址的状态会对不上 | `driver/dispout_flip.c` 的翻页本体 |
| 本体改成静态函数，`SetVidPnSourceAddress` 仅做转调 | 第 3 版要多传一个编号，DDI 的入参结构里没有这一项 | 在 `DXGKARG_SETVIDPNSOURCEADDRESS` 的保留字段里夹带编号 | `driver/dispout_flip.c` 的翻页本体 |
| 叠加窗口的寄存器在翻页本体的写点里写，写清单在设扫描地址的入口排 | 桌面与叠加要同一笔 `CFG_DONE`，两批写必须在同一个口、前后相邻；排表要用池、分配记录与纯函数，写寄存器要用本口的 `CFG_DONE` | 第 3 版入口自己写寄存器再发第二笔 `CFG_DONE`：叠加平面会晚一帧出现，且多一次提交 | `driver/dispout_flip.c` 的每帧写点；`RkgDispMpoFlipEmit` |
| 叠加平面被拒时整次拒绝，桌面地址也不写 | 仅写一半会让桌面换帧而叠加停在上一帧，画面与系统的记录都对不上；一笔不写的拒绝界限最清楚 | 桌面按原样写、叠加跳过：窗口留在上一帧的内容上，且没有完成上报的依据 | `RkgDispMpoApply` |
| 被拒的这次翻页把各层编号记成已扫、返回成功 | 翻页项在队列里等完成，不报就每帧重发、超时恢复；系统按图层位图逐层比编号，少报一层就有一层等不到 | 返回 `STATUS_INVALID_PARAMETER`（见[多平面完成上报](../plane-vsync/design.md#翻页被拒与超时恢复)）；只记层 0 | 维护者决定 |
| 层号的规则只有一份，核对与翻页都调 `RkgDispCalcMpoLayerSet` | 核对放行的组合翻页不能再拒：两套判据迟早分叉，分叉的那一刻就是一次被拒的翻页与一次超时恢复 | 翻页另判"平面表第 0 项必须是层 0"：系统仅提叠加层或不按层号排时整次被拒 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation] |
| 第 3 版没提的叠加层照旧显示 | WDK 写明前一次开着、这一次没提的平面要继续显示、不翻页 | 按"平面数变少"关掉：应用每换一帧叠加平面之间的桌面翻页都会把叠加窗口关掉 | [网页: 同上] |
| 只提层 0 的翻页每次都写桌面混合器四笔 | Linux 每次提交都按全部平面重算并写混合器，每帧只多四笔，与列出叠加层的翻页相同；不必另记每口写过的值 | 只在取值变化时写：多一份每口的写入记录，复位、换窗与关窗各路径都要同步它 | [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2357-2382] |
| 层 0 列在表里而关着时，它的编号随同一笔生效 | 关掉层 0 时驱动不写桌面窗口；系统的图层位图里有层 0，不报它这次翻页等不到完成；与叠加层同一笔生效，一张通知里两层都对得上 | 写一笔关桌面窗口：桌面窗口关掉后叠加层之外的区域变黑；当场记成已扫：叠加层生效之前层 0 先报出，两层分在两张通知里；不报层 0：开发板实测 2 秒后超时恢复 | `RkgDispMpoCallRecord`；`RkgDispCalcMpoSetLatch` |
| 复位、停止设备与蓝屏都按同一份清单关掉全部叠加窗口，清单同时看池启用记录与翻页记录 | 复位之后只列层 0 的翻页不动没列的平面；第一个口 CLUSTER2 桌面且 `HwCursor` = 1 时叠加窗口只在翻页记录里 | 只按池启用记录撤回：开发板实测超时恢复后 CLUSTER3 一直盖在桌面上、整屏黑 | `RkgDispCalcMpoResetWrites` |
| 第 3 版调用的原始参数按限次另记一组 | 板上判断"系统送来的是什么"不能依赖驱动自己的判读；关平面调用要分清是呈现还是自己关 | 每次调用都记：每帧一组，日志被重复行占满 | `RkgDispCalcMpoRawDue` |
| 换窗口的关窗笔排进同一张清单，按窗口关 | 层换窗口时旧窗口必须与新内容同一帧关掉，否则旧窗口会一直盖在桌面之上取数；同一笔 `CFG_DONE` 里先关后写，硬件看到的次序确定 | 换窗口时另发一笔关窗提交：两次提交之间桌面与叠加层对不上，而且多一次提交 | `RkgDispCalcMpoFlipTable` |
| 写完清单再改 `MpoFlipWin` 与待生效的一笔 | 先记再写时，PASSIVE 的写点与垂直同步之间插进一次锁存，完成会在写入之前上报一帧 | 先记后写：完成上报可能早于硬件生效 | `RkgDispMpoFlipEmit` |
| Esmart 关窗清 UV 交换与 `Y2R` | 同一个窗口在相邻两帧可能承载 RGB 与 YUV 平面；桌面窗口的写表不管这两位，留着会让桌面按 YUV 解读 RGB 数据 | 只在 RGB 表的掩码里清：停设备与交回固件之后桌面窗口没人重写这两位，画面偏色 | `RkgDispCalcMpoWinCloseWrites`；`docs/display/mpo/README.md` 的"复位与蓝屏时关掉叠加窗口" |
| DIRQL 的拒绝行记进日志环，由 DPC 写出 | 每帧翻页在中断同步里进来，`GpuLog` 在那里丢弃；DPC 每个垂直同步都运行，延迟一帧 | 返回 `STATUS_RETRY` 并置 `PrePresentNeeded` 让系统在 PASSIVE 重调：改变翻页时序，仅为写日志不值得 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay3]；`GpuLogWrite` |
| 全部平面关闭时按桌面窗口的扫描地址分两类：光圈地址关桌面窗口，`PASSIVE_LEVEL` 下且本口在出帧时，在发布写组后等待 `CFG_DONE` 自清再报完成；其余地址（恒等窗口、退役前扫描段留下的旧地址，或 IOMMU 没有就绪）桌面层保持开启 | 光圈段主表面在报完成之后可以被 VidMm 撤下改指哑页；桌面窗口若继续以 AFBC 扫描，会用哑页非零内容加基址读越界 IOVA 触发 `vop_mmu` 页错误。经恒等窗口或退役前扫描段留下的旧地址不会因报完成而被撤下，保持开启可以避免整帧变成背景色。清 `DeskL0` 后下一笔正常翻页写整张表即可重开，`DIRQL` 下不睡眠而随同帧 `PresentId` 锁存完成 | 一律只关叠加窗口：光圈段 AFBC 下触发页错误；一律关桌面窗口：恒等窗口与退役前扫描段旧地址下整帧无故变成背景色 | `RkgDispCalcMpoAllOffDesk`；`RkgDispCalcMpoAllOffVpStandby`；`RkgDispCalcMpoAllOffPlan`；`RkgDispMpoAllOffRun` |
