# 输出位深与抖动的设计

本文件写位深策略的输入输出、点亮序列里什么时候定 EDID、抖动位的判定，以及四套机制之间的分工。

## 概述

一个纯函数把“这一口、这个模式”的线路位深定下来，点亮与换模式的路径取同一份结果，不各自判第二遍。位深决定三处寄存器：PHY 锁相环的码率、PHY `0x218` 的位深分频、VO GRF 的位深字段。线路是 8 位、而查找表开着或扫描 10 位的主表面与叠加窗口时，`DSP_CTRL` 的预降位抖动打开：装表、关表与第二个口的扫描位深跟随取同一个判定。

## DSP-CLR-DEEP-POL 位深策略

### 输入与输出

`RkgDispCalcDeepColor(DeepColor, Port, Info, PixelKhz, *BitsPerColor, *RateKhz)`：

| 输入 | 含义 |
|---|---|
| `DeepColor` | 开关 `Parameters\DeepColor` 的值（0 或 1，启动设备时已归一；没有写时为缺省值 1） |
| `Port` | 端口号（0 = 第一个口，1 = 第二个口）；越界返回 8 位加 `BAD_PORT` 原因 |
| `Info` | 显示器的 EDID 能力（`RKG_DISP_EDID_INFO`）；`NULL` 与“没有声明 `DC_30BIT`”同一条原因 |
| `PixelKhz` | 模式的像素时钟（kHz） |

策略、目标模式集、点亮与换模式、类型 19 的 `FormatBitDepths` 都取上下文里的这一个值。HDR10 开关 `HdrCaps` 不改它：`DeepColor` 由注册表写 0 时，即使 `HdrCaps` 为 1（缺省）也按 0 算。这时目标模式不报 RGB 10 位，系统打开 HDR 时选 RGB 8 位，10 位扫描经抖动降到 8 位，与码率容不下 10 位的 3840×2160@60 同一条路。不由 `HdrCaps` 带成 1 的理由：`DeepColor` 写 0 是 10 位输出的回退手段，`HdrCaps` 缺省为 1 之后若把它改回 1，这个回退就失效。

### 开关与启动日志

- 缺省值是 1，常量 `RKG_DISP_DEF_DEEP_COLOR` 定义在 `driver/dispout_regs.h` 末尾的“显示开关的缺省值”一块。主机单测不能包含 `driver/dispout.h`（它要内核头），缺省值放在单测能包含的头文件里，驱动与单测引用同一个常量。
- `RkgDispCreate` 用 `RkgDispReadSwitch` 读一次：没有写这个值时取缺省值 1；写了时 0 为关，非 0 都记 1（纯函数 `RkgDispCalcDisplaySwitch`）。`GpuDisplay` 为 0 时不读注册表。
- 启动日志每次写一行，按取值分两种（`<来源>` 是 `default` 或 `registry`）：

  | 取值 | 日志原文 | 含义 |
  |---|---|---|
  | 1 | `disp: DeepColor 1 (<来源>): the per-port output depth comes from the deep color policy at lightup and mode set; 10 bit needs the switch, the monitor's dc_30bit and a 10-bit rate within the limits` | 10 位输出打开，每个口每个模式的位深由策略定 |
  | 0 | `disp: DeepColor 0 (<来源>): 10-bit output is off, both ports stay at 8 bit at lightup and mode set and the target modes do not report rgb 10 bit` | 10 位输出关闭：点亮与换模式都按 8 位，目标模式集的 RGB 一组不报 10 位 |
  | 0，且 `HdrCaps` 的有效值为 1 | 上一行之后另写 `disp: DeepColor 0 (<来源>) with HdrCaps 1: hdr output keeps an 8-bit wire, a 10-bit scan is dithered` | HDR 输出保持 8 位线路 |

- 开关为 0 时的行为：策略对每个口每个模式返回 8 位与原因 `the DeepColor switch is 0`；第二个口的点亮序列内不读 EDID，点亮次数与寄存器写入是 8 位的那一套（见下面“位深在什么时候定”）。
- 缺省打开只改变声明了 `DC_30BIT` 的显示器：没有声明的显示器（原因 `the monitor does not declare dc_30bit`）与码率超限的模式仍按 8 位输出。

| 输出 | 含义 |
|---|---|
| `BitsPerColor` | 线路位深，8 或 10 |
| `RateKhz` | 交给 PHY 的码率 = 字符率 × 10（`RkgDispCalcWirePhyRateKhz` 的 RGB 一行）：8 位 = 像素时钟 × 10，10 位 = × 12.5 |
| 返回值 | 原因码 |

### 判序与原因码

按顺序判，命中即返回：端口号越界（`BAD_PORT`）、开关为 0（`SWITCH_OFF`）、显示器没有声明 `DC_30BIT`（`NO_SINK`）、10 位字符率超过 min(显示器的链路上限, 源端 600 MHz)（`OVER_SINK`）、全部通过按 10 位输出（`IS_10`）。

每个 8 位的原因码都有英文短句（`RkgDispCalcDeepColorWhyName`），点亮、换模式与诊断各行印同一个名字。开关为 0 时也返回原因：注册表写 0 的开发板判据就是两个口的点亮日志写 8 位与“开关为 0”。另有一个不在码表里的固定原因名 `edid read failed`：点亮序列内读 EDID 失败时，结论行用它替掉策略对空缓存返回的“没声明 dc_30bit”，原因是读取失败，不是显示器的能力。

### 显示器上限的取法

按厂商驱动的模式能力判 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:3233-3236、3284、3300-3302]：10 位字符率 = 像素时钟 × 10 ÷ 8，上限 = min(EDID 解析给出的链路上限 `LinkMaxKhz`, 源端 600 MHz)。`LinkMaxKhz` 由 HDMI 1.4 VSDB 与论坛块的最大 TMDS 字符率合成，Pixio 是 600 000 kHz（论坛块）。4K30 的 371 250 kHz 走 10 位，4K60 的 742 500 kHz 不走；没有链路上限（字段 0）时按 340 MHz。只看 HDMI 1.4 VSDB 的最大 TMDS（Pixio 是 330 MHz）会把论坛块放行的模式误判成超限。

## DSP-CLR-DEEP-WIRE 接线与点亮序列

### 触发条件

当第二个口点亮、换模式、回落 1080p60、显示器电源恢复，或第一个口的 `FirstPortModeset` 非 0 并换模式时，各序列调用 `RkgDispModeDeepPick` 取位深与码率；点亮之前的模式可用性判定（`RkgDispModeUsable`）调同一个 `RkgDispModeDeepPickEx`（不写结论行），两处的位深与 PHY 码率是同一份。

线路位深的来源（`RkgDispCalcWireBits`）：经新接口提交、线路格式记录有效时取系统选定的 `SetTimingBits`，不经本策略；旧入口才取本策略，策略给 10 位而锁相环表对 10 位码率没有参数时回 8 位。详见[线路格式 › 字符率与位深](../../hdr/wire-format/design.md#字符率与位深)。

### 位深在什么时候定

第二个口点亮之前读不了 EDID。DDC 经过本口 HDMI 控制器里的 I2CM，可读要三个前提，满足时刻各不相同：

| 前提 | 满足时刻 | 依据 |
|---|---|---|
| `PD_VO1` 上电，CRU 的 `clk_vo1`、`clk_hdmitx1`、`clk_hdmihdp1`、`clk_hdptx1`、`clk_vo1grf` 五个门与 `clk_gpio0` 开 | 点亮之前就满足，上电前提核对判的就是它们 | 开发板实测 |
| PHY1 的三个复位放开 | 点亮序列的锁相环相先置位再放开 | 开发板实测：PHY1 在复位中时读 I2CM/MAINUNIT 触发 ARM SError，蓝屏 0x124 |
| 控制器三路内部时钟（`CMU_STATUS` `0xB0` 的 ipi/vidqp/linkqp）全开 | 最早在点亮序列 VP1 出时序之后。PHY 锁相后只有 linkqp 开（`0x25a`），ipi/vidqp 要 VP1 出时序才开 | 开发板实测：PHY 锁相后读 `CMU_STATUS` 为 `0x25a`，VP1 出时序之后为 `0x255` |

PHY 锁相后、VP1 出时序前这一档，访问控制器 `0xB0` 以上的寄存器同样触发 SError（写 `0x8E0`/`0x968` 时蓝屏）。因此 I2CM 在这一档里不读。结论：点亮序列开始之前不能读 EDID；序列内 VP1 出时序之后、控制器配置之前可以读。开关为 0 的路径在点亮完成之后的收尾读，是同一时钟状态的另一个时刻，位置不动。

三条序列的读取时机由纯函数 `RkgDispEdidLightPending(端口号, 开关, 缓存有效, 缓存长度)` 定，只有“端口 1、开关非 0、缓存无效”为真：

| 序列 | 开关与缓存 | 做法 |
|---|---|---|
| 设备启动、关着期间插拔后的第一次点亮 | 开关非 0、缓存无效 | 先按“没读 EDID”的 8 位缺省配锁相环（策略对空缓存恒返回 8 位与像素时钟 × 10）→ VP1 出时序 → 序列内读一次 EDID → 按策略定一次（结论行只写这一次）→ 位深变了把锁相环按新码率重锁一次，模式与点亮次数不变 |
| 显示器打开（关着期间没有插拔） | 开关非 0、缓存有效 | 不读，按已有能力一次定（一次点亮、一行结论） |
| 开关为 0 的所有点亮 | — | 序列内不读；收尾在点亮完成之后读一次，位置与次数与开关为 0 的路径相同 |

- 每次连接只写一行位深结论。序列内读失败按 8 位点亮，结论行写 `edid read failed`，不重试成环，缓存留给下一次连接。
- 序列内的读持着 `Disp->Lock`（点亮序列本就持锁；KMUTEX 可重入，DDC 的写缓存段再拿一次合法）：384 字节约 0.2 s，最长 2 s（DDC 的总时限 `RKG_DISP_DDC_BUDGET_MS`）。只在“缓存无效且开关非 0”的第一次点亮发生，期间 Commit 与热插拔被挡。
- 第一个口不在这套里，它的缓存由描述符查询读。

### 端口与第一个口

策略对两个口相同：第一个口能不能按 10 位输出，由点亮调用方按开关 `FirstPortModeset` 判（那个开关为 0 时第一个口归固件管，本模块一行寄存器都不写），不归策略函数。这样 `FirstPortModeset` 为 1 的换模式路径能复用同一份策略结果。

### 三条序列的取值

三条序列共用一份策略结果，判据只计算一遍。策略只看这个口自己的 EDID 与开关，复制与扩展没有区别：复制时两个口各按自己的 EDID 定各自的位深。

| 序列 | 入口 |
|---|---|
| 第二个口的点亮（接上） | `RkgDispModeProgram` |
| 第二个口的换模式与回落 1080p60 | 同上 |
| 第二个口的显示器电源恢复 | 同上（`RkgDispPowerProgram`） |
| 第一个口的换模式（`FirstPortModeset` 非 0） | `RkgDispPort0SetMode` |

- 取值与日志收在 `RkgDispModeDeepPick` 一处：读 EDID 解析一次存下的能力 `Tgt[].EdidInfo`、调用策略、写一行 `port N wire depth: <位深> bit (<来源>: <原因>), encoding <编码>, char <字符率> khz, tmds <码率> khz`。每次点亮一行，原因印 `RkgDispCalcDeepColorWhyName` 的固定英文名。
- 第一个口还没有生效模式（启动后第一次提交，或换模式失败写回之后）而提交沿用固件时序时不经点亮（窗口 1:1 时只记录，要缩放时只写窗口）。这一次提交由 `RkgDispModeWireNote` 补写同一格式的一行，取值与 `RkgDispModeWireSame` 同一份，即第一个口正在出的位深；何时补写由纯函数 `RkgDispCalcPort0WireNote` 判定：提交前没有生效模式、沿用固件时序、显示器没有关。这样不论 Pixio 还是 Linkr 接第一个口，重启 GPU 设备之后日志里都有第一个口的位深结论行。
- PHY 锁相环按 `RkgDispCalcWirePhyRateKhz` 的码率写（RGB 8 位 = 像素时钟 × 10、10 位 = × 12.5；4:2:2 恒为像素时钟 × 10），`0x218` 的 `[3:1]` 按位深写并与 sdiv 合成同一次读改写；GRF 位深字段随控制器配置写（10 位补 `(0xF0 << 16) | (6 << 4)`）。细节见 [platform.md](platform.md) 的“寄存器落点”。
- 链路计划（扰码判定）的位深也取同一份结果：字符率按 `RkgDispCalcWireCharKhz` 算，高于 340 MHz 时扰码，日志里的字符率与码率按真实位深写。
- 第一个口的快照按原样写回与诊断入口不取策略：快照是固件的 8 位时序，始终按像素时钟 × 10、位深 8 重新执行。

### 并发与加锁

- 三条序列都在 PASSIVE，调用方持 `Disp->Lock`。
- 序列内读 EDID 会睡眠，不能在 DISPATCH 或每帧路径调用。

## DSP-CLR-DEEP-DITH 8 位线路的抖动

### 触发条件

抖动位（`DSP_CTRL` 的 `[20:16]`）只在设模式时按线路格式写一次，与厂商内核相同；颜色模块的装表与关表不动这几位，热插拔轮询线程也不跟随扫描位深改写。

### 判定依据

- 厂商内核 develop-6.1 的 `vop2_dither_setup` 在设模式时按输出总线格式判：RGB888 各档（含 default）置 `pre_dither_down_en`（bit16），降位抖动（bit17）与 `[19:20]` 保持 0；10 位格式档（`RGB101010_1X30`、`YUV10_1X30`、`UYYVYY10_0_5X30`、`YUYV10_1X20`）全部回 false，`[20:16]` 全 0；YCbCr 输出且没有 `VOP_FEATURE_POST_FRC_V2` 时同样清。位定义与本项目的 `DSP_CTRL` 位图一致。[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11110-11151、rockchip_vop2_reg.c:1269-1272]
- RK3588 的四个 VP 都没有 `VOP_FEATURE_POST_FRC_V2`，因此 FRC2.0 的“10→8 交给 FRC 抖动”分支不采用。
- 主线的同名函数多一个条件：只在输出模式不是 `ROCKCHIP_OUT_MODE_AAAA` 时置 bit16。HDMI RGB 采用 AAAA，因此主线 8 位 HDMI 不开。两个内核对 10 位线路的结论相同：全关。两个内核都只按输出总线格式判，不看扫描位深与查找表开关。
- bit17（降位抖动）与 `[19:20]` 在两条线路下都是 0：bit17 只在 RGB565/RGB666 这类窄总线面板上用，bit20 模式无人置位。`[19:18]` 是 `dither_down_sel`，取值 `DITHER_DOWN_ALLEGRO` = 0、`DITHER_DOWN_FRC` = 1；没有 `VOP_FEATURE_POST_FRC_V2` 时写 ALLEGRO，写入值为 0。[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h:335-343]

### 并发与加锁

- 写抖动位与设模式的其它 `DSP_CTRL` 写入同在设模式序列里，PASSIVE、持 `Disp->Lock`，随本口那一次 `CFG_DONE` 提交。每帧翻页不写 `DSP_CTRL`。

## DSP-CLR-DEEP-DIAG 诊断

### 触发条件

当 `gpudiag disp` 查询 0xE04 或 `DRIVERCAPS` 与监视器连接信息时，本微模块给出位深与抖动状态。

### 流程

1. 0xE04 出参尾部的 `DeepPack[2]` 与 `DeepTmdsKhz[2]` 包含每口的 GRF 颜色字段、PHY `0x218`、`DSP_CTRL` 抖动位、线路 10 位标志与码率读回。
2. 查询时驱动现场只读 VO1 GRF、PHY 与 VOP2 三处。
3. `UpdateMonitorLinkInfo` 的 `DitheringSupport`：RGB 编码上报 8 bpc 一档，YCbCr 上报 0。抖动位由设模式按线路格式写（RGB 8 位线路置位），与查找表开关无关：查找表开关为 0 时同样上报。

### 并发与加锁

- 查询在 PASSIVE 运行，只读寄存器，不取 `Disp->Lock`。

## 依赖

- 依赖 [扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）：位深决定视频端口的输出，VP 的映射与接管先于点亮。
- 依赖 [HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）：PHY 与控制器按位深配置。
- 被 [线路格式与 HDR](../../hdr/README.md)（`DSP-HDR`）依赖：HDR 的线路格式与 10 位输出复用同一套位深与抖动设置。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判定收进一个纯函数 | 点亮、换模式、显示器电源恢复与诊断共用一份结果，判据改了只改一处 | 各序列各判一遍 | 维护者决定 |
| 原因码包含英文名表 | 上板判据要逐口逐模式读原因；一个名字只对应一个写法 | 只写结论不写原因 | 维护者决定 |
| 显示器上限不夹源端 | 两条超限原因要分得开，排障时知道放宽哪一边 | `min()` 之后只留一条超限原因 | 维护者决定 |
| 10 位码率乘 25 除 2 | 无浮点；EDID 的时钟单位是 10 kHz，都是偶数；VIC 表里奇数 kHz 的档向下取整，误差 0.5 kHz，不影响判定与锁相环档位 | 浮点（`driver/` 不用浮点） | `[推断]` |
| 开关缺省打开，写 0 关闭 | 10 位输出只在显示器声明 `DC_30BIT` 且码率不超限时生效，其余情况策略本身返回 8 位；写 0 保留回到 8 位的手段 | 缺省关闭，由使用者逐台打开 | 开发板实测（Pixio 1080p60 按 10 位输出正常，Linkr 按 8 位） |
| 缺省值常量放在 `dispout_regs.h` | 主机单测能包含这个头文件，驱动与单测引用同一个常量，缺省值只定义一次 | 缺省值留在 `dispout.h`，单测另写一份数值（两处不一致时单测仍通过） | `DSP-CLR-DEEP default` 组 |
| 开关只在启动设备读一次 | 与其它显示开关同一口径；改开关要重启 GPU 设备，避免点亮与换模式取到不同的值 | 每次点亮重读注册表 | 维护者决定 |
| EDID 在点亮序列内读，不在点亮前读 | 点亮前读不了：I2CM 要控制器三路时钟与 PHY 出复位，最早在 VP1 出时序之后；点亮前读触发 SError | 连接序列先读 EDID 再点亮 | 开发板实测 |
| 序列内读 EDID 持 `Disp->Lock` | 点亮序列本就持锁，KMUTEX 可重入；拆开锁会让点亮序列的原子性没有着落 | 拆成两段锁、读前后各一段（热插拔与 Commit 插进来会改同一批状态） | 维护者决定 |
| 位深变了只重锁一次锁相环，不重新点亮 | VP 不撤回，监视器只见到点亮完成时的最终位深；点亮次数与结论行数不变 | 点亮完成后按新位深整条序列重做一遍 | 维护者决定 |
| 开关为 0 时不把读挪进序列 | 点亮次数、寄存器写入与没有这个开关时相同 | 三条序列统一在序列内读 | 维护者决定 |
| 抖动位在设模式时按线路格式写一次 | 两个内核都在设模式时按输出总线格式决定，不看查找表与扫描格式；一处写入，没有按现象补出的跟随路径 | 装表、关表与轮询线程按查找表开关与扫描位深各判一次 | `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11110-11151]` |
