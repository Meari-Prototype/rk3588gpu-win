# 输出位深与抖动的测试

主机单测在电脑上运行，不访问开发板。被测的是 `driver/dispout_calc.c` 的策略纯函数、`dispout_hdptx.h` / `dispout_hdmiqp.h` 的接线纯函数、`dispout_edid.c` 的点亮序列内读 EDID 判定（`RkgDispEdidLightPending`），测试组是 `test/hosttest_disp.c` 的 `D66` 组与 `DSP-CLR-DEEP default` 组。

## 运行

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：`SELFTEST-DISP: PASS`，`DSP-CLR-DEEP deep color` 组 `56 passed, 0 failed`，`DSP-CLR-DEEP default` 组 `15 passed, 0 failed`；正式构建 `tools\build.ps1` 两个变体 0 错误 0 警告、`SELFTEST: PASS`。

## D66 组覆盖什么

输入四格 = 开关、端口号、EDID 能力、像素时钟；输出三位 = 位深、码率、原因码。策略没有复制模式的输入。

| 用例 | 输入 | 期望 |
|---|---|---|
| Pixio 1080p60 | 开关 1、端口 1、`kEdidPixio` 解析的能力、148 500 kHz | 10 位、码率 1 856 250 |
| Pixio 2560×1440@60 | 同上、241 700 kHz | 10 位、码率 3 021 250（锁相环采用算式的一档） |
| Pixio 4K30 | 同上、297 000 kHz | 10 位、码率 3 712 500（10 位字符率 371 250 不超过 Pixio 的链路上限 600 000） |
| Pixio 4K60 | 同上、594 000 kHz | 8 位、原因“超过上限”（10 位字符率 742 500 > 600 000）、8 位码率 5 940 000 |
| Linkr 1080p60 | 开关 1、`kEdidLinkr`、148 500 kHz | 8 位、原因“显示器没有声明 DC_30BIT” |
| 开关 0 | Pixio、148 500 kHz、开关 0 | 8 位、原因“开关为 0” |
| 复制模式下的 Pixio 1080p60 | 开关 1、端口 1、`kEdidPixio` 解析的能力、148 500 kHz（与第一行的输入相同） | 10 位、码率 1 856 250：复制时每个口按自己的 EDID 定位深，没有“复制模式”这一原因 |
| 端口 0 | 开关 1、端口 0、Pixio、148 500 kHz | 10 位（第一个口的门槛在调用方，不在策略里） |
| 链路上限 165 MHz（压线） | 构造能力 `LinkMaxKhz = 165000`、132 000 kHz | 10 位、10 位字符率 165 000 恰好等于上限 |
| 链路上限 165 MHz（超线） | 同上、134 000 kHz | 8 位、原因“超过上限” |
| 没有链路上限 | `LinkMaxKhz = 0`、272 000 与 274 000 kHz | 按 340 MHz：前者 10 位、后者 8 位 |
| 链路上限 600 MHz | 构造能力 `LinkMaxKhz = 600000`、480 000 与 480 800 kHz | 源端上限也是 600 MHz：前者 10 位、后者 8 位 |
| 端口号越界 | 端口 = `RKG_DISP_PORT_COUNT` | 8 位、原因“端口号不在端口表里” |
| 能力结构为空 | `Info = NULL` | 8 位、原因与没有 `DC_30BIT` 相同 |
| 出参为空 | 只取原因码 | 原因码仍然返回 |
| 名表 | 五个原因码逐码 + 未知码 | 英文名逐条相同、未知返回 `unknown` |

## 接线用例

| 用例 | 输入 | 期望 |
|---|---|---|
| 10 位码率查表 | 码率 1 856 250（1080p60 × 12.5） | 查表命中：`mdiv` 155、`sdiv` 3 |
| 10 位码率采用算式 | 码率 3 021 250（2560×1440@60 × 12.5） | `mdiv` 126、sdiv 档 2，VCO 3 021 250 kHz 在 2～4 GHz |
| `0x218` 位深分频 | CMN 计划按码率 1 856 250、位深 10 | `[7:1]` 一笔读改写落值 `0x32`（掩码 `0xfe`）、`CLK_EN` 单独一笔 1；共 135 项（开头是 APB 复位脉冲三项）、步骤 5 下标 131 |
| 位深非法 | CMN 计划按位深 12 与 0 | 返回 0、一笔不写 |
| GRF 位深写入值 | `RkgDispHdmiQpDepthWrite(10)` / `(8)` | `0x00F00060` = `(0xF0 << 16) \| (6 << 4)`；8 位 `(0xF0 << 16) \| 0`（驱动侧不写） |


## 点亮序列内的 EDID 读取用例

第二条是判定纯函数 `RkgDispEdidLightPending(端口号, 开关, 缓存有效, 缓存长度)` 与三条序列的取值模拟。序列本身在 `dispout_mode.c`（要硬件），主机单测按序列的三段取值核对：进序列时（缓存空或有效）、序列内读完 EDID 之后、读失败。结论与依据见 [design.md 的“位深在什么时候定”](design.md#DSP-CLR-DEEP-WIRE%20接线与点亮序列)。

真实输入：开关 `DeepColor` 为 1 与 384 字节的缓存字节数取自开发板日志；三条序列进序列时缓存为空的板上形状取自开发板日志；像素时钟 148 500 kHz 与 Pixio 能力沿用上表。

| 用例 | 输入 | 期望 |
|---|---|---|
| 判定矩阵 | 端口 0/1/2 × 开关 × 缓存（空、不足一块、384 字节有效） | 只有“端口 1、开关非 0、缓存无效（含不足 128 字节）”要读，其余都不读；判定没有复制模式的输入，复制时的点亮与其它点亮一样读 |
| 序列 1/3：设备启动、关着期间插拔 | 先按空缓存、再按 Pixio 能力取值 | 先 8 位、码率 1 485 000（先配的缺省）；读到后 10 位、1 856 250；位深变了 = 重锁一次；读完判定转否（同模式再提交不点亮） |
| 序列 2：显示器打开、没插拔 | 缓存有效 | 不读，按已有能力一次定 10 位、1 856 250 |
| 开关 0 的三条序列 | 开关 0、缓存空 | 不读；一次 8 位、原因“开关为 0”；点亮次数、寄存器写入与没有这个开关时相同 |
| 读失败 | 开关 1、缓存空、读失败 | 位深停在先配的 8 位（不重锁、不重试成环）；结论行原因名 `edid read failed`（固定英文字符串，核对内容） |
| 不声明深色的显示器 | Linkr 能力 | 序列内读到也按策略返回 8 位、不重锁 |

## 真实输入

- `kEdidPixio`（384 字节，3 块）：第二个口 Pixio PX27U Wave 的 EDID，`DC_30BIT` 与 `DC_Y444` 为 1、VSDB 最大 TMDS 330 MHz。
- `kEdidLinkr`（256 字节）：第一个口 Linkr 采集端的 EDID，没有深色位，VSDB 未声明最大 TMDS。
- 像素时钟 148 500 kHz 取自开发板快照的 1080p60；241 700 与 297 000 取自 Pixio 模式表里的 2560×1440@60 与 4K30。
- 构造能力（未声明上限、声明 400 MHz）只用于真实 EDID 覆盖不到的边界，不替代真实输入。

## 开关缺省值的用例

`DSP-CLR-DEEP default` 组核对“没有写开关时 10 位输出打开，写 0 时关闭”。缺省值只引用 `driver/dispout_regs.h` 的 `RKG_DISP_DEF_DEEP_COLOR`，即 `RkgDispCreate` 读开关时使用的同一个常量；单测不另写缺省值。常量经 `RkgDispCalcDisplaySwitch` 归一后，交给位深策略 `RkgDispCalcDeepColor` 与点亮序列内读 EDID 的判定 `RkgDispEdidLightPending`。

开关的读法（注册表开关没有“未定”取值，五种输入各一遍）：

| 输入 | 期望 |
|---|---|
| 没有写（值参数分别为 0 与 `0xFFFFFFFF`） | 1 |
| 写 0 | 0 |
| 写 1 | 1 |
| 写 2 | 1（非 0 都记 1） |
| 写 `0xFFFFFFFF` | 1 |

读到的值交给策略与判定：

| 用例 | 输入 | 期望 |
|---|---|---|
| 没有写，Linkr 1080p60 | 端口 0、`kEdidLinkr`、148 500 kHz | 8 位、码率 1 485 000、原因“显示器没有声明 DC_30BIT” |
| 没有写，Pixio 1080p60 | 端口 1、`kEdidPixio`、148 500 kHz | 10 位、码率 1 856 250 |
| 没有写，Pixio 3840×2160@60 | 端口 1、`kEdidPixio`、594 000 kHz | 8 位、码率 5 940 000、原因“超过显示器上限”（7 425 000 > 3 300 000） |
| 没有写，复制模式 1080p60 | 两个口各按自己的 EDID、148 500 kHz | Pixio 10 位，Linkr 8 位：策略没有复制模式的输入，结论与扩展模式相同 |
| 写 0，Pixio 1080p60 | 端口 1、`kEdidPixio`、148 500 kHz | 8 位、码率 1 485 000、原因“开关为 0” |
| 写 0，Linkr 1080p60 | 端口 0、`kEdidLinkr`、148 500 kHz | 8 位、码率 1 485 000、原因“开关为 0” |
| 没有写，点亮序列内读 EDID | 端口 1 缓存空；端口 1 缓存有效（384 字节）；端口 0 缓存空 | 读；不读；不读 |
| 写 0，点亮序列内读 EDID | 端口 1 缓存空 | 不读 |

真实输入：两份开发板 EDID 与开发板模式的像素时钟（148 500 kHz 是 1080p60，594 000 kHz 是 3840×2160@60）。期望与开发板实测的结论行相同：Pixio 1080p60 `10 bit, tmds 1856250 khz`，3840×2160@60 `the 10-bit char rate exceeds min(the monitor's link maximum, 600 mhz)`，Linkr `the monitor does not declare dc_30bit`，开关 0 `8 bit, tmds 1485000 khz (the DeepColor switch is 0)`（原因名照 `RkgDispCalcDeepColorWhyName` 的当前固定英文串）。

`RkgDispCalcDisplaySwitch` 本身的组合另在 `D47` 组覆盖。

## 10 位线路与高级颜色的区别

线路上 10 位不代表系统进入广色域或自动颜色管理。系统把 10 位整数主表面归入"高色深 SDR"（`SourcePixelFormatSupportsSDRHighBpp` 认 `D3DDDIFMT_A2B10G10R10` 与 `A2R10G10B10`），广色域只认 16 位整数与 FP16（`SourcePixelFormatSupportsWCG` 认 36 与 113）。本模块的板上判据只核对位深、码率与抖动位，不核对类型 15 的 `wideColorSupported` 与 `activeColorMode`；那两项的判定与结论见[自动颜色管理](../../hdr/auto-color/platform.md#主表面像素格式与线路)。

## 开发板测试

接线：两个 HDMI 口一个接 Linkr 采集器（没有声明 `DC_30BIT`），一个接 Pixio PX27U Wave（声明 `DC_30BIT`，最大 TMDS 330 MHz），扩展模式；哪台接哪个口不固定。切片 `wire-depth` 与 `settimings-off` 先运行 `display-route.ps1`（用法见[开发板辅助脚本](../../../testing/helpers/board-scripts/README.md)），从读数认出 Pixio，推出它的目标号与口号 `<P>`、Linkr 的口号 `<L>`、Pixio 的 GDI 名与它所在 VP 的 `DSP_CTRL` 地址；读不到 Pixio 时在前提一步判 INVALID，不判 FAIL。开发板实测：Pixio 在目标 0（第一个口），Linkr 在目标 1（第二个口）。切片 `deepcolor-off` 仍按 Pixio 接第二个口写（目标 1、口 1）。切片 `wb-hdr1080` 不运行 `display-route.ps1`，见下文"HDR 的画面回读"。除 `wb-hdr1080` 外，本测试不在屏幕上绘制内容，只读内核日志与 `gpudiag disp` 的颜色行。

缺省（注册表没有 `DeepColor`）的判据：

1. 启动日志有一行 `disp: DeepColor 1 (default): …`。
2. Pixio 那一口 1080p60 的点亮日志是 `port <P> wire depth: 10 bit (deep color policy: 10 bit), encoding 0, char 185625 khz, tmds 1856250 khz`；`gpudiag disp` 的颜色行是 `port<P> 10 bit, vo_grf[7:0] 0x60, phy 0x218 0x33, tmds 1856250 khz`。
3. Pixio 那一口换到 3840×2160@60 时是 8 位，点亮日志是 `port <P> wire depth: 8 bit (deep color policy: the 10-bit char rate exceeds min(the monitor's link maximum, 600 mhz)), encoding 0, char 594000 khz, tmds 5940000 khz`。
4. Linkr 那一口是 8 位，重启 GPU 设备后的日志是 `port <L> wire depth: 8 bit (deep color policy: the monitor does not declare dc_30bit), encoding 0, char 148500 khz, tmds 1485000 khz`；Linkr 截图是桌面。Linkr 在第一个口时，重启后第一次提交沿用固件时序、不经点亮，这一行由提交补写（[design](design.md) 的“三条序列的取值”）。

关闭（`DeepColor` 写 0，重启 GPU 设备）的判据：

1. 启动日志有一行 `disp: DeepColor 0 (registry): 10-bit output is off, …`。
2. 第二个口 1080p60 的点亮日志是 `port 1 wire depth: 8 bit (deep color policy: the DeepColor switch is 0), encoding 0, char 148500 khz, tmds 1485000 khz`；颜色行是 `port1 8 bit, vo_grf[7:0] 0x00, phy 0x218 0x31`。
3. 删掉 `DeepColor` 并重启 GPU 设备后，回到缺省的判据第 1、2 条。

HDR 的画面回读（切片 `DSP-CLR-DEEP:wb-hdr1080`）：切片按 `advcolor.ps1` 的 `color2` 行 `hdrSupported=1` 认 Pixio
（恰好一个，`<P>` 是它的目标号，也是口号），截屏取不是主屏的那一台（主显示器是 Linkr），把该目标换成 1920×1080@60 并保存、打开 HDR，然后判：

1. `gpudiag disp` 的颜色行 `port<P> 10 bit, … tmds 1856250 khz`：现行提交入口下 1080p60 打开 HDR 选 RGB 10 位（本文件
   “现行提交入口的线路位深”一节；读数的出处是上面的开发板实测行）。GRF 与 `0x218` 随端口可能不同，切片把原行另记一行。
2. `gpudiag wire -Port <P>` 的 `avi` 行 `checksum=ok Y=0 C=3 EC=6`、`drm` 行 `checksum=ok eotf=2(ST2084) smd=0`：AVI 是
   BT.2020 RGB、DRM 信息帧的 EOTF 是 ST 2084、描述符类型 0（[HDR10 信令的设计](../../hdr/hdr10-signaling/design.md)的
   “信息帧”；[HDR10 信令的测试](../../hdr/hdr10-signaling/testing.md)的“源端的线上格式”一段）。
3. `dsp_ctrl` 行 `r2y=0`、`pkt_en` 行 `avi_tx=1 drmi_tx=1`：输出是 RGB（不写 `POST_DSP_OUT_R2Y`），两种信息帧在发
   （`PKTSCHED_PKT_EN` 的 bit13 与 bit17，位表见 `driver/dispout_hdmiqp.h`）。
4. `capture-check.ps1 -Scene hdr10 -Method wb -NonPrimary` 的 `CAPCHECK scene=hdr10 method=wb … verdict=PASS`，以及
   `capprobe wb display` 行的 `target` 与 `port` 都是 `<P>`：画面由写回取帧判，判读规则与门槛见
   [写回取帧的测试](../../scanout/writeback/testing.md)的“capprobe -method wb 的判读”一节。取帧期间 `vp_raw` 前后没有
   新置 `POST_BUF_EMPTY`、`tail_dirty=0`（同一节的原因码一行），内核日志干净。

## 抖动位的开发板判据

抖动位只在设模式时按线路格式写，颜色模块不改它：

1. Pixio 那一口 4K60（RGB 8 位线路）点亮之后，`gpudiag rphys` 读 Pixio 所在 VP 的 `DSP_CTRL`（`display-route.ps1` 的 `dsp_ctrl=` 一项）bit16 为 1；1080p60（RGB 10 位线路）为 0。开发板实测：Pixio 在第一个口时是 VP2 的 `DSP_CTRL`（`0xFDD90E00`）。
2. `advcolor.ps1 -Set on -Target <P>` 与 `-Set off` 前后，bit16 不变；内核日志里颜色模块写 `DSP_CTRL` 的行（`disp.color: … dsp_ctrl <写前> -> <写后>`）写前写后 bit16 相同。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 无（未上板，仅主机单测） | `D66` 组 16 条全过；`run-disp.ps1` PASS；策略未接线，板上行为不变 |
| 2026-10-29 | 无（未上板，仅主机单测） | 接线：`D66` 组 24 条全过（含 8 位路径逐笔金标准、10 位查表与算式、`0x218` 与 GRF 写入值）；`run-disp.ps1` 0 FAIL |
| 2026-10-29 | 无（未上板，仅主机单测） | 抖动：`D66` 组 29 条全过（含线路位深 × 表开关四种组合与两个非法位深）；`run-disp.ps1` 0 FAIL |
| 2026-10-30 | 0.0.1029.2353 | 开关 0：两口 8 位，GRF `[7:0]` 0x00、`0x218` 0x31，回归 0 失败。开关 1、扩展模式下换模式：2560×1440@60 与 1080p60 是 10 位（GRF 0x60，`0x218` 的 `[3:1]` = 1，码率 3 021 250 与 1 856 250），4K60 是 8 位、原因“超过显示器上限”。Gamma 表在 10 位线路不置抖动位，在 8 位线路置 bit16、关表清掉。重启设备与显示器打开时第一次点亮早于读 EDID，先写 8 位、原因“显示器没声明 dc_30bit”，系统再提交同一模式不重配 |
| 2026-10-30 | 无（未上板，仅主机单测） | 序列：`D66` 组 43 条全过（判定矩阵、三条序列的取值、读失败与开关 0 不变）；`run-disp.ps1` 0 FAIL。点亮前读不了 EDID 的查证结论与板上依据写进 design.md 的“位深在什么时候定” |
| 2026-10-30 | 0.0.1030.321 | 序列上板（扩展模式，Pixio 接第二个口）：开关 1 重启设备三次，每次第二个口只点亮一次、直接 10 位（同一次点亮内 `the edid read changed the wire depth from 8 to 10 bit: re-locking the phy pll once`），颜色行 `10 bit, vo_grf[7:0] 0x60, phy 0x218 0x33, tmds 1856250 khz`。开机第一次点亮就是 10 位；随后系统提交 4K60，按策略 8 位（超过显示器上限）。显示器关再开，打开后直接 10 位。开关删掉后 8 位、原因“开关为 0”，只点亮一次，读数同开关 0 那一行。额外的点亮都来自 Pixio 自己拉低热插拔：断信号约 12 秒后拉一次，关着期间每 12～13 秒一次；驱动按重连处理，每次都一次定对位深 |
| 2026-11-08 | 30.0.1109.2126 | HDR 打开后第二个口 4K60 是 RGB 8 位线路、系统送恒等斜坡（`identity ramp, table off`），抖动位只在查找表开着时置，10 位主表面在 8 位线路上按截断输出。改为扫描 10 位时也置 bit16（装表、关表与扫描位深跟随同一个判定）之后只有主机单测（`DSP-CLR-DEEP deep color` 56 条全过），板上未验证 |

## 现行提交入口的线路位深

现行提交入口（`DxgkDdiSetTimingsFromVidPn`）的线路位深取系统在 `SelectedWireFormat` 里选定的值，不经位深策略
（`RkgDispCalcWireBits`）；位深策略只用于旧入口。第二个口接 Pixio、1080p60 时，SDR 选 8 位，打开 HDR 选 10 位；
3840×2160@60 无论 SDR 还是 HDR 都是 8 位（码率容不下 10 位）。依据：注册表该行“正在做”的开发板实测（线路
`wire rgb 10-bit`、系统 `bitsPerColorChannel=10`），与 [HDR10 信令的测试](../../hdr/hdr10-signaling/testing.md)
里 1080p60 与 3840×2160@60 两轮的线路读数。本文件前面“开发板测试”的缺省与关闭判据、以及“抖动位的开发板判据”
仍按各自的条件判；其中的 10 位读数指旧入口（位深策略）的取值，两条入口的判据不互相替代。旧入口的读数把
`SetTimings` 写成 0（`DxgkDdiSetTimingsFromVidPn` 没挂，系统走 `DxgkDdiCommitVidPn`）；切片 `settimings-off` 按这个
条件判缺省判据第 1～4 条，切片 `deepcolor-off` 在同样条件下判关闭判据第 1、2 条。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-CLR-DEEP[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块的驱动代码（`dispout.h` 与 `dispout_regs.h` 是共用头，`test/` 下的单测与读数的 `gpudiag.ps1`
是别的模块也用的，都不写进来）。`wb-hdr1080` 的画面由写回取帧判（`capprobe -method wb`），线上位深、AVI 与 DRM
信息帧、`DSP_CTRL` 与 `PKT_EN` 由寄存器判；切片不带 `Attended`，自动批次收它。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_calc.c`、`gpu-win:driver/dispout_core.c`、`gpu-win:driver/dispout_mode.c`、`gpu-win:driver/dispout_hdptx.h`、`gpu-win:driver/dispout_hdptx.c`、`gpu-win:driver/dispout_hdmiqp.h`、`gpu-win:driver/dispout_hdmiqp.c`、`gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/escape.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `wire-depth` | 切片 | `DSP-CLR-DEEP:wire-depth` | — |
| `settimings-off` | 切片 | `DSP-CLR-DEEP:settimings-off` | — |
| `deepcolor-off` | 切片 | `DSP-CLR-DEEP:deepcolor-off` | — |
| `wb-hdr1080` | 切片 | `DSP-CLR-DEEP:wb-hdr1080` | — |

