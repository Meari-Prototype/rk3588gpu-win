# YUV 平面的设计

本文件写 YUV 平面在 Esmart 叠加窗口上的格式表、矩阵选择、写表与整块长度，以及四张表的设计选择。
硬件事实见 [platform.md](platform.md)。

## 概述

NV12 与 YUY2 的叠加平面只能在 Esmart 窗口上扫描：Cluster 窗口的 YUV 只在其 AFBC 解码器里可用，本模块不用。
Esmart 窗口在相邻两帧可以分别承载 RGB 与 YUV 平面，写表按格式选一支：32 位 RGB 是 12 笔，YUV 是 14 笔
（多出 `SCL_FACTOR_CBCR` 与 `MST_CBCR`）。三样东西由纯函数给出，翻页与核对共用同一份：

- `RkgDispCalcMpoYuvFormat`：分配格式 → 格式描述（格式码、抽样倍数、平面数、亮度每像素字节、UV 交换、名字）。
- `RkgDispCalcMpoYuvCsc`：平面的颜色空间与本源的输出色彩空间 → 窗口的转换矩阵，或拒绝的原因。
- `RkgDispCalcMpoYuvWrites`：一个平面在 Esmart 窗口上的 14 笔写表与裁剪后的几何。
- `RkgDispCalcMpoPlaneSpan`：一个平面在分配里占的整块字节数。

函数都在 `driver/dispout_mpo_calc.c`，入参与出参在 `driver/dispout_mpo.h`。

## DSP-MPO-YUV-FMT 格式表

Windows 给叠加平面用的 YUV 分配格式只有两种，格式表因此只有两行：

| 分配格式 | 格式码 | hsub | vsub | 平面数 | 亮度每像素字节 | UV 交换 | 名字 |
|---|---|---|---|---|---|---|---|
| `'NV12'`（`0x3231564E`） | `0x04` YUV420 半平面 | 2 | 2 | 2 | 1 | 置位 | `NV12` |
| `D3DDDIFMT_YUY2`（`0x32595559`） | `0x0A` 打包 4:2:2 | 2 | 1 | 1 | 2 | 置位 | `YUY2` |

- 格式码写进 `REGION0_CTRL` 的 `[5:1]`，UV 交换是同一个寄存器的 bit16。主线把 NV12 写 `0x04`、NV16 写 `0x05`、
  NV24 写 `0x06`、`DRM_FORMAT_YUYV` 写 `0x0A`，四者都置 UV 交换；TRM 的 Esmart 格式交换表给 YUV 格式的缺省也是
  `uv_swap` = 1。依据见 [platform.md](platform.md) 的格式码一节。
- 平面数 2 是半平面：亮度平面在前，交错的 CbCr 平面在后，两个平面同一行距；平面数 1 是打包格式，没有色度平面，
  色度与亮度在同一行里交错。
- NV16（`0x05`、hsub 2、vsub 1）与 NV24（`0x06`、hsub 1、vsub 1）硬件能扫，Windows 没有对应的分配格式，
  核对收不到。写表按格式描述工作（不按格式码查表），单测用手写的这两行描述核对表的通用性；NV24 的色度行距是
  亮度行距的 2 倍。
- P010 不收，原因写 `p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only`：它的样点是
  16 位容器，Esmart 只读 8 位与瑞芯微紧凑的 10 位（4 个样点 5 字节）。别的格式（UYVY 等四字符码、AYUV）没有分配
  描述，按现有的"格式"一条拒，原因串为空，取值是格式原值。

## DSP-MPO-YUV-CSC 矩阵选择

平面的颜色空间只在 `ColorSpaceType` 一个字段里，Esmart 窗口只有一个 CSC 模式字段，因此一个平面只能选一个矩阵、
只能把 YUV 转一次。判定次序（第一条不合就停）：

| 步 | 条件 | 结论 |
|---|---|---|
| 1 | 颜色空间不是 YCbCr 类（0～4、12、14、17、20、21、22 以上的非 YCbCr 值、`0xFFFFFFFF`） | 拒，`a yuv plane needs a ycbcr color space` |
| 2 | HLG（18、19） | 拒，`hlg has no conversion in the esmart window` |
| 2 | G24（22～24） | 拒，`a gamma 2.4 plane differs from the output transfer function` |
| 3 | 输出 SDR（0）：5、6、7、8 | 收；5、7 → BT601F，6 → BT601L，8 → BT709L |
| 3 | 输出 SDR：9 | 拒，`full-range bt.709 has no esmart matrix` |
| 3 | 输出 SDR：10、11、15 | 拒，`bt.2020 primaries need a gamut conversion` |
| 3 | 输出 SDR：13、16 | 拒，`an st 2084 plane needs an hdr output` |
| 3 | 输出 HDR10（12）：13、16 | 收，BT2020 |
| 3 | 输出 HDR10：其余 | 拒，`an sdr plane on an hdr output needs tone mapping` |
| 3 | 输出是别的值 | 拒，`output color space takes no yuv plane` |
| 5 | 线路 RGB | 收下时 `Y2R` = 1、CSC = 上一步的矩阵 |
| 5 | 线路 YCbCr，矩阵等于线路的 CSC | 直通：`Y2R` = 0、CSC 字段写 0 |
| 5 | 线路 YCbCr，矩阵不同 | 拒，`the plane matrix differs from the ycbcr wire matrix` |

- 收下的集合按输出的传递函数分：SDR 只收窄色域（BT.601、BT.709 原色）、限幅或全幅的 BT.601、限幅的 BT.709；
  HDR10 只收 ST 2084 的 BT.2020。
- 四张矩阵对应 `CTRL0` 的 `[3:2]`：BT601L `0`、BT709L `1`、BT601F `2`、BT2020 `3`；`Y2R` 是 bit0。线路 RGB 的
  YUV 平面写 `0x1`、`0x5`、`0x9`、`0xD`（分别对应上述四个矩阵），线路 YCbCr 直通时整字写 0。
- 输出既不是 SDR 也不是 HDR10 时原因串不带数字，取值由调用方写进日志的字段。
- 颜色空间的名称与范围、各系的传递函数与原色见 [platform.md](platform.md) 的颜色空间一节；BT.2020 只有限幅见
  [platform.md](platform.md) 的 CSC 模式一节。

## DSP-MPO-YUV-WIN 写表

YUV 平面的 14 笔按下列次序写（全是影子寄存器，与桌面窗口同一笔 `CFG_DONE` 提交）：

| 步 | 寄存器（块内偏移） | 掩码 | 值 |
|---|---|---|---|
| 1 | `SCL_FACTOR_YRGB`（`+0x34`） | 整字 | 亮度两轴的缩放因子，1:1 写 0 |
| 2 | `SCL_FACTOR_CBCR`（`+0x38`） | 整字 | 色度两轴的缩放因子 |
| 3 | `SCL_CTRL`（`+0x30`） | `0x000FFFFF` | 亮度与色度两组各两轴的缩放模式与滤波，1:1 写 `0x44`；滤波按平面的拉伸质量选（2 时横向放大写双三次），两组双三次系数 `[19:16]` 写 0（[叠加平面的滤波](../filter/design.md)） |
| 4 | `CTRL1`（`+0x04`） | `0x8001F1F0` | YMIRROR（bit31）与两个读通道号 |
| 5 | `REGION0_CTRL`（`+0x10`） | `0x00014F3E` | 格式码 `[5:1]`、UV 交换（bit16）、两个色度隔行位（bit10、bit11，写 0）、RB 交换（bit14，写 0） |
| 6 | `REGION0_VIR`（`+0x1C`） | 整字 | 亮度行距 ÷ 4（低 16 位）\| 色度行距 ÷ 4（高 16 位） |
| 7 | `REGION0_YRGB_MST`（`+0x14`） | 整字 | 亮度扫描地址 |
| 8 | `REGION0_MST_CBCR`（`+0x18`） | 整字 | 色度扫描地址；打包格式写分配首地址 |
| 9 | `REGION0_ACT_INFO`（`+0x20`） | 整字 | `(源高−1) << 16 \| (源宽−1)` |
| 10 | `REGION0_DSP_INFO`（`+0x24`） | 整字 | `(目标高−1) << 16 \| (目标宽−1)` |
| 11 | `REGION0_DSP_ST`（`+0x28`） | 整字 | `(y << 16) \| x`，裁剪后非负 |
| 12 | `REGION0_CTRL` | `0x00000001` | `WIN_EN` = 1 |
| 13 | `CTRL0`（`+0x00`） | `0x0000000F` | `Y2R`（bit0）、`R2Y` 写 0、CSC 模式 `[3:2]` |
| 14 | `AXI_CTRL`（`+0x08`） | `0x00000002` | 总线号（bit1），取自池 |

裁剪与缩放沿用 RGB 一支的同一组函数，之后的四步是 YUV 独有的：

1. 裁剪之后按色度抽样把源起点取整：hsub = 2 时源起点 x 为奇数则加 1、源宽减 1；vsub = 2 时源起点 y 同理；
   vsub = 2 且垂直翻转时，(起点 y + 源高) 为奇数则源高再减 1。取整之后仍按 4×4 的下限与降采样的源宽偶数码判。
2. 行距按亮度每像素字节判：非 0、4 的倍数，且装得下从分配左边到源矩形右边的一行（NV12 乘 1，YUY2 乘 2）。
   `VIR` 的两段各 16 位、单位 32 位字，因此亮度行距与色度行距都不超过 `0xFFFF × 4`；超过时按行距一条拒绝（`REJ_PITCH`）。
3. 亮度地址 = 首地址 + 首行 × 行距 + 源起点 x × 亮度每像素字节；垂直翻转时首行是要扫区域的最后一行。
   色度地址 = 首地址 + 色度起点 + 色度首行 × 色度行距 + (x ÷ hsub) × 2；色度首行不翻转时是起点 y ÷ vsub，
   翻转时是 (起点 y + 源高) ÷ vsub − 1。色度行距 = 亮度行距 × 2 ÷ hsub。
4. 4 GiB 的上限按色度平面最后一个字节判：不翻转是首行加色度行数减一的那一行，翻转是首行（地址最高的一行）。

- 半平面格式没有色度起点（`ChromaOffset` 为 0）时整次拒绝，日志的字段写 `allocation chroma offset`、取值 0：算不出色度地址。
- 不写 `SCL_OFFSET`（`+0x3C`）：色度位置差在半个色度样本以内，TRM 没有写这一项的单位，主线与厂商内核都不写它，
  复位值是 0。`LEFT`、`TOPLEFT`、`NONE` 三种色度位置因此按同一套写法处理（无参考，按复位值处理）。
- `SCL_CTRL` 的例值：1:1 的 NV12（色度一组 2 倍放大）拉伸质量 1 是 `0x5544`、质量 2 是 `0x5944`；
  NV12 1280×720 放大到 1920×1080 分别是 `0x5555` 与 `0x5959`；1:1 的 YUY2 分别是 `0x4544` 与 `0x4944`。
- 不写 `yuv_clip`（bit17）：主线写 0，本表同样不置这一位。
- 写表不区分 `Mpo` 档位、不写层序与归属，也不改混合器取值。

## DSP-MPO-YUV-SPAN 整块长度

`RkgDispCalcMpoPlaneSpan` 给一个平面在分配里占的字节数，翻页的段地址换算按它判整块是否落在段内：

| 布局与格式 | 长度 |
|---|---|
| 线性 RGB | 行距 × 高 |
| 打包的 YUV（YUY2） | 行距 × 高 |
| 半平面的 YUV（NV12、NV16、NV24） | 色度起点 + 色度行距 × ceil(高 ÷ vsub)，色度行距 = 行距 × 2 ÷ hsub |
| AFBC | `RkgDispCalcAfbcTotal` 的同一算式；AFBC 的行距是超块列数 × 64，由它取回超块列数 |

不认识的格式或不合格的参数回 0。半平面格式的色度起点为 0 时回 0：长度要按色度平面的末行算。

## 分派

线性 YUV 只能进 Esmart 窗口（Y2R 与色度平面在它里面），AFBC 只能进 Cluster 窗口（AFBC 解码器在它里面），线性 RGB
两种都行。每层分到哪个叠加窗口按这一次调用算，不按层号固定取：第一个口的单个 YUV 叠加层因此可以落到 ESMART2，
单个 AFBC 叠加层仍在 CLUSTER3。规则与槽位见[图层池 › 层与叠加窗口的对应按调用分派](../layer-pool/design.md#层与叠加窗口的对应按调用分派)；
核对按同一份分派判窗口，见[能力与配置核对 › 逐平面核对](../caps-check/design.md#DSP-MPO-CHECK-PLANE%20逐平面核对)。

## 翻页

每帧把 14 笔写清单写进 Esmart 窗口，与桌面地址同一笔 `CFG_DONE` 提交；换窗口时旧窗口的关窗笔排在写清单最前，
与各层的写表同一笔提交。色度地址取翻页快照里的色度起点，整块长度按 `RkgDispCalcMpoPlaneSpan` 判。
`REGION0_YRGB_MST` 与 `REGION0_MST_CBCR` 均为窗口块内的影子寄存器，在同一张写表中顺序写入、由本口同一笔
`CFG_DONE` 在下一个帧起点原子生效，不会出现亮度与色度来自不同缓冲的情况。Esmart 叠加窗口每次由关变开或由开变关时，
`RkgDispMpoFlipEmit` 经 DPC 日志环输出窗口名、亮度与色度物理地址以及本次提交所在的生效序号；稳态逐帧翻页保持窗口开启，
不重复输出开关边沿行。YUV 平面的窗口、格式或转换矩阵变化时同样经日志环输出一行格式与色度地址。
写表次序、换窗口与关窗的规则见[多平面翻页 › 叠加窗口的写表](../plane-flip/design.md#DSP-MPO-FLIP-WIN%20叠加窗口的写表)。

## 用户态

D3D 用户态驱动对 NV12、YUY2 按 DXGI 格式直接报告叠加格式位与可显示格式位，格式表项与 GPU 内核驱动是否报告 YUV 平面无关；
GPU 内核驱动的 `MaxYUVPlanes` 大于 0 时，能力查询才提供第二个能力组。1.4 表的叠加颜色空间核对与 GPU 内核驱动使用同一张
收下集合表；共享的可显示视频表面按可扫描规则创建分配。当合成交换链每次呈现后调用 `RotateResourceIdentities` 轮换缓冲身份时，
`ShiftIdentities` 将 `Resource::video`（含亮度别名、色度别名与 YUY2 全宽取样别名）随 `resource` 与 `hAllocation` 一并循环前移：
当 `Resource::video` 未随槽轮换时，持久挂在槽 0 上的视频处理器输出视图与逐平面拷贝会一直写入首块分配，第二块分配保持清零态
（BT.709 限幅下全零 Y、Cb、Cr 显示为深绿色，双缓冲交替送显时画面闪烁）。将 `Resource::video` 纳入身份轮换后，每次输出视图刷新
与拷贝都指向当前槽持有的缓冲；销毁资源时放掉槽当前持有的 `video`、`resource` 与 `hAllocation`，分配按所在槽的 `hRTResource` 销毁。上述设计分别见
[多平面叠加呈现的设计](../../../d3d-umd/present/mpo-present/design.md#能力怎么折)、
[flip 与合成交换链的设计](../../../d3d-umd/present/flip-swapchain/design.md#D3D-PRES-FLIP-ROT%20缓冲身份轮换)、
[视频格式的设计](../../../video/d3d11-video/formats/design.md#可显示的视频表面)与
[共享资源的设计](../../../d3d-umd/resources/shared-resources/design.md#YUV%20共享表面)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 矩阵按输出的传递函数收：输出 SDR 收 5、6、7、8，输出 HDR10 收 13、16；BT.709 全幅、BT.2020 原色、HLG 与 G24 拒绝 | Esmart 只有 BT.601 限幅、BT.601 全幅、BT.709 限幅与 BT.2020 四个矩阵，BT.2020 只有限幅；换矩阵之后颜色偏得看得出来：青绿方块 `(0,204,179)` 按 BT.709 全幅写、按 BT.601 全幅转会变成 `(17,227,178)`。拒绝时由桌面窗口管理器用视频处理器合成，颜色正确 | 照厂商内核把 BT.709 全幅退成 BT.601 全幅并只打调试行；把 BT.2020 原色的平面按 BT.709 转 | [platform.md](platform.md) 的 CSC 模式与格式码两节 |
| 线路是 YCbCr 时矩阵相同才直通，不同就拒 | 窗口只有一个 CSC 模式字段，不能在两套 YUV 矩阵之间换算；直通时 `CTRL0` 整字写 0，与主线相同 | 用 VP 级的颜色矩阵再换一次：HDR 与 BCSH 模块整口生效，不能只给一个平面用 | [platform.md](platform.md) 的 CSC 模式一节 |
| 格式表只有 NV12 与 YUY2 两行；写表按格式描述工作，NV16、NV24 只用手写描述的单测覆盖 | Windows 给叠加平面用的 YUV 分配格式只有这两种；硬件能扫 NV16、NV24，但系统没有对应的分配格式，核对收不到 | 为 NV16、NV24 也留表行并让核对收下；把 P010 换成紧凑 10 位再扫 | [platform.md](platform.md) 的格式码与"Windows 一侧的格式编号"两节 |
| 叠加窗口按这一次调用的平面分派，不按层号固定取 | 第一个口的两个叠加窗口一个 Cluster、一个 Esmart，系统只给一个叠加层时多用层 1；固定对应时第一个口收不下 YUV。下窗口的槽号低于上窗口，单层放到下窗口仍在桌面之下 | 把第一个口的层 1 固定到 ESMART2、层 2 固定到 CLUSTER3：单个 AFBC 叠加层（全屏游戏）会被拒 | [图层池 › 层与叠加窗口的对应按调用分派](../layer-pool/design.md#层与叠加窗口的对应按调用分派) |
| YUV 平面写 14 笔，RGB 平面 12 笔；裁剪之后按色度抽样把源起点与源宽高取整 | 半平面格式多一个色度地址与一组色度缩放因子；源起点是奇数时色度地址会落在半个样点上 | 只写 12 笔、让色度跟着亮度：色度地址与色度行距都不对；拒绝奇数源起点：厂商内核对齐后照样接受 | [platform.md](platform.md) 的行距、色度地址与对齐三节 |
| RGB 表的掩码加宽到与 YUV 表相同（值仍写 0），Esmart 关窗由 1 笔改为 2 笔 | 同一个窗口在相邻两帧可能承载 RGB 与 YUV 平面；桌面窗口的写表不管 UV 交换与 Y2R，留下这两位会让桌面按 YUV 解读 RGB 数据 | 只在 YUV 表里清这两位：停设备、交回固件与第一个口换回 ESMART2 桌面之前都会走关窗，没人重写 | [platform.md](platform.md) 的寄存器一节；[多平面翻页 › 叠加窗口的写表](../plane-flip/design.md#DSP-MPO-FLIP-WIN%20叠加窗口的写表) |
| P010 拒绝，不做 P010 到紧凑 10 位的替换 | 硬件只读瑞芯微紧凑的 10 位，P010 是 16 位容器；紧凑区与两个 P010 平面是否同步只有用户态驱动知道，内核不拿它扫描 | 把 P010 的紧凑区当扫描缓冲 | [platform.md](platform.md) 的 10 位一节 |
| 色度位置（`LEFT`、`TOPLEFT`、`NONE`）按同一套写法，`SCL_OFFSET` 保持复位值 0 | 无参考：TRM 没有写 `SCL_OFFSET` 的单位，主线与厂商内核都不写它；复位值是 0，位置差在半个色度样本以内，推断为不需要调相位 | 按色度位置算 `SCL_OFFSET` 的四个 8 位偏移：没有可依据的单位与取值 | 无参考；推断依据是 TRM 的 `SCL_OFFSET` 一页、主线与厂商内核的写表都不写这一项，开发板读数也是 0 |
| 能力报 YUV 平面数与拉伸 YUV，平面数按池里 Esmart 叠加窗口的个数；`MaxPlanes`、`MaxRGBPlanes` 与倍率不变 | 系统按 `MaxYUVPlanes` 与 `StretchYUV` 决定提不提 YUV 平面；线性 YUV 只能进 Esmart，倍率由 Esmart 的缩放器给 | 恒报 0：系统从不用 YUV 平面，核对里的 YUV 判据没有调用方 | [能力与配置核对 › 能力与档位](../caps-check/design.md#DSP-MPO-CHECK-CAPS%20能力与档位) |
| 整块长度按色度平面的末行算 | 亮度平面的末行之后还有色度平面；只按亮度算会让色度平面的最后一页落在段外 | 按亮度平面的行距 × 高 | 半平面格式的布局见 `driver/surfdesc.h` 的 `RkgSurfYuvLayout` |
