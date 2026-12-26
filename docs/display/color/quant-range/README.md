---
id: DSP-CLR-QUANT
title: 量化范围与 AVI 颜色字段
paths:
  - driver/dispout_edid.c
  - driver/dispout_calc.c
  - driver/dispout_hdmiqp.h
  - driver/dispout_color.c
  - driver/dispout_mode.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
---
# 量化范围与 AVI 颜色字段

本模块按显示器的 EDID 选 RGB 量化范围，写 AVI 信息帧的量化范围位，并在有限范围输出时把查找表压到 10 位的 64～940。按三套机制分成三个微模块。

## 职责

- 解析 CTA 扩展块里的视频能力数据块，记下 RGB 与 YCbCr 量化范围是否可选；同时记下 CTA 块头声明的 YCbCr 444/422 支持位。
- 按 EDID 与开关 `RgbRange` 选 AVI 的 Q 值：0 缺省、1 有限、2 全范围。
- 构造 17 字节的 AVI 信息帧并写进 HDMI 控制器；EDID 读到后只重写 AVI 与使能位。
- Q 为 1 且是 CE 格式时，把查找表压到 10 位的 64～940，并保证缺省斜坡也开着表。
- 启动时只读一次第一个口固件写好的 AVI，把 Q 与 VIC 记进日志，不改寄存器。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| EDID 能力与选 Q | `DSP-CLR-QUANT-EDID` | 解析 VCDB 与 CTA 头的能力位，按 EDID 与开关提供 Q 与来源 | `driver/dispout_edid.c` 的 CTA 块解析；`driver/dispout_calc.c` 的 `RkgDispCalcAviRangePlan`、`RkgDispCalcAviRangeSourceName`、`RkgDispCalcAviQFromContents` |
| AVI 信息帧 | `DSP-CLR-QUANT-AVI` | 造 17 字节帧，写五个控制器字与使能位；EDID 读到后只重写 AVI；写量化范围日志 | `driver/dispout_hdmiqp.h` 的 `RkgDispHdmiQpAviFrame`；`driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCtrlConfig` 步骤 4、`RkgDispHdmiQpAviRewrite`、`RkgDispHdmiQpAviQuantNote` |
| 查找表压缩 | `DSP-CLR-QUANT-RANGE` | 维护每个口的压缩状态（Gamma 表期望状态的一项），装表时逐项压缩，没有系统斜坡时装压缩后的恒等表；整组写回后按快照的 Q 同步 | `driver/dispout_color.c` 的 `RkgDispColorRange`、`RkgDispColorApply`、`RkgDispColorTableEntry`；`driver/dispout_calc.c` 的 `RkgDispCalcGammaWant`；`driver/dispout_calc.c` 的 `RkgDispCalcGammaRampCompress10`、`RkgDispCalcGammaRampCompress`；`driver/dispout_mode.c` 的 `RkgDispModeSyncRangeFromSnap` |

## 边界

- EDID 的 DDC 读取、校验与模式解析归 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）。本模块只用解析结果里的两个量化范围位与两个 YCbCr 支持位。
- AVI 之外的帧（VSI、音频、HDR 静态元数据）不在本模块。本驱动只发 AVI，不发 VSI。
- Gamma 斜坡的换算与按目标装表归 [Gamma 斜坡接口](../gamma-ramp/README.md)（`DSP-CLR-RAMP`）。本模块只把“有限范围”这一步叠在装表的值上。
- 查找表的寄存器写法、装表与关表的时机归 [Gamma 查找表](../gamma-lut/README.md)（`DSP-CLR-LUT`）。本模块不另写一套寄存器序列。
- 输出位深与 YCbCr 线路格式归 [输出位深与抖动](../deep-color/README.md)（`DSP-CLR-DEEP`）。量化范围只描述 RGB 数值的刻度。
- 第一个口在 `FirstPortModeset` 为 0 时不写 AVI，归 [第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）。

## 代码位置

| 位置 | 作用 |
|---|---|
| `driver/dispout_edid.c`、`.h` | 解析 VCDB 与 CTA 头的 YCbCr 支持位，结果放进 `RKG_DISP_EDID_INFO` |
| `driver/dispout_calc.c` | `RkgDispCalcAviRangePlan` 选 Q 与来源；`RkgDispCalcAviQFromContents` 从 5 个寄存器字解出 Q 与 VIC；有限范围压缩的纯函数 |
| `driver/dispout_hdmiqp.h`、`.c` | `RkgDispHdmiQpAviFrame` 造 17 字节帧；控制器配置写 AVI 与 `avi quant` 日志；`RkgDispHdmiQpAviRewrite` 在 EDID 读到后只重写 AVI |
| `driver/dispout_color.c` | `RkgDispColorRange` 维护压缩状态；装表时逐项压缩；缺省斜坡的压缩表 |
| `driver/dispout_mode.c` | 读 `RgbRange`；按 EDID 与模式填 AVI 参数；启动时记录第一个口的固件 AVI；整组写回后按快照的 Q 同步压缩状态 |
| `driver/dispout.h` | 开关名与缺省值（`RgbRange`） |
| `driver/dispout_state.h` | 压缩状态字段（`RKG_DISP` 的 `InfoFrame.QuantCompress` 等）；只经 `driver/dispout.h` 包含；AVI 计划结构与常量在 `driver/dispout_calc.h` |
| `driver/dispout_mode_k.h` | `RkgDispColorRange` 的原型；只经 `driver/dispout.h` 包含 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[线路格式与 HDR](../../hdr/README.md)（`DSP-HDR`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

现象一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 第二个口第一次点亮后一直是 `q 0` | 接上时 EDID 没读到，点亮时缓存为空 | 看接上那一拍的 `port 1 connect:` 行与 `disp.ddc: read failed` 行 | 正常时接上一行写 `edid <N> byte(s) read`，随后点亮的 `avi infoframe` 行是 `q 2`；读失败时查 EDID 读取与时钟守卫 |
| 显示器声明可选，日志却是 `q 1 (edid declared non-selectable)` | 解析到的 EDID 没有 VCDB，或 QS 位为 0 | 看 `disp.ddc: edid ...` 的原文与 `edid_test` 的 VCDB 段 | 核对 EDID 原文的扩展标签 0 数据块 |
| 同一个口反复出现 `avi quant` 行 | 来源在变（例如强制开关与 EDID 交替） | 看行末的来源名 | 正常现象；来源相同只计数，不再写行 |
| 画面发灰或高光过曝 | AVI 写 Q = 1，但查找表没压 | 看 `range compression on` 与 `gamma table installed ... range compression on` | 检查 `GammaLut`、Gamma 窗口映射与端口是否待机；三者正常时压缩会生效 |
| 找不到 `port 0 firmware avi` 行 | 第一个口的快照跳过了 hdmi0 块 | 看 `port 0 snapshot: hdmi0 block skipped` 或 `window map failed` | 时钟没全开时驱动不补读，Q 记为未知 |
| 帧校验和不对 | 改了帧的字节但没有重新计算校验和 | 单测的 `avi frame ... checksum` 三条 | `RkgDispHdmiQpAviFrame` 末尾按 256 取模重新计算 |

## 本目录的文件

- [design.md](design.md)：三套机制的流程、并发规则与设计选择。
- [reference.md](reference.md)：EDID 字段、AVI 帧字节、Q 取值、开关与日志行。
- [testing.md](testing.md)：主机单测与验证记录。
