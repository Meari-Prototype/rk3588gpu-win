---
id: DSP-HDR-WIRE
title: YCbCr 线路格式
paths:
  - driver/dispout_calc.c
  - driver/dispout_vidpn.c
  - driver/dispout_mode.c
  - driver/dispout_vop2.c
  - driver/dispout_hdmiqp.c
  - driver/dispout_edid.c
  - driver/dispout_core.c
  - driver/dispout.h
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - test/hosttest_disp.c
---
# YCbCr 线路格式

目标模式报告各编码的位深，视频端口输出 YCbCr，AVI 写编码字段。

本模块分三步：目标模式集按显示器的 EDID 与链路上限报告每种编码的位深，系统在提交时序时从中选一种；换模式时视频端口按选中的编码输出；HDMI 控制器写 AVI 的编码字段。开关 `WireFormat` 的 1、2、3 是测试用的偏好档；`HdrCaps` 为 1（缺省）且开关为 0 时按 4 算，YCbCr 三组只报 8 位，HDR 的 10 位以上线路只剩 RGB。因此缺省配置下开关按 4 算；`HdrCaps` 写 0（或 `SetTimings` 写 0，这时 `HdrCaps` 按 0 处理）才按 0 自动算。

## 职责

- 负责：目标模式集的每条模式填 `D3DKMDT_WIRE_FORMAT_AND_PREFERENCE` 的编码字段：RGB 8 位恒报、10 位取输出位深策略；YCbCr 4:4:4 报 8/10 位、4:2:2 报 8/10/12 位，各按 EDID 的 YCbCr 位与链路上限；开关 `SetTimings` 非 0 时，Y420CMDB 里的模式另加 4:2:0 的位、Y420VDB 里的模式只报 4:2:0 的位；开关按 4 算时（见下一条）YCbCr 三组只报 8 位；`Preference` 仍只标模式本身。
- 负责：开关 `WireFormat`（0 自动；1、2、3 只报所选的一种编码——1 = 4:4:4、2 = 4:2:2、3 = 4:2:0——凡报告所选编码的模式把 RGB、其余编码与 4:2:0 置 0，没有所选编码的模式照旧报 RGB；测试用；其它值按 0 算；`HdrCaps` 不改这个开关）。
- 负责：模式表日志每条带各编码的位深位。
- 负责：系统选中 YCbCr 4:4:4、4:2:2 或 4:2:0 时按目标记录的编码输出：视频端口的 `POST_DSP_OUT_R2Y` 与 `OVL_CTRL`、背景色转 YUV、窗口的 R2Y 与 CSC（并在每个窗口的整张写表里）、VO GRF 的编码字段、AVI 的 Y 字段；4:2:0 另要视频端口的 `OUT_MODE` 与 core 分频、PHY 的半速字符率。换回 RGB 时逐项按 RGB 写。只作用在第二个口与 `FirstPortModeset` = 1 的第一个口，每个口按自己目标的记录出编码，复制与扩展没有区别。
- 不负责：输出位深的策略与抖动的判定，归[输出位深与抖动](../../color/deep-color/README.md)（`DSP-CLR-DEEP`）；本模块只调它的策略取 RGB 10 位。
- 不负责：EDID 的读取与 YCbCr 能力位的解析，归[EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）。
- 不负责：系统的时序提交路径与 `SelectedWireFormat` 的校验，归[时序提交新接口](../../topology/set-timings/README.md)（`DSP-TOP-STIM`）。
- 不负责：PHY 的锁相环参数表本身，归 [HDMI PHY 与锁相环](../../hdmi/phy-pll/README.md)（`DSP-HDMI-PHY`）；本模块只按编码选全速或半速的码率交给它。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcWireCharKhz`、`RkgDispCalcWireY420PhyRateKhz`、`RkgDispCalcWirePhyRateKhz` 与 `RkgDispCalcWireFormat`：按位深策略、EDID 能力与链路上限算各编码的字符率、4:2:0 的 PHY 码率与位深位；`RkgDispCalcYuvEncoding`、`RkgDispCalcYuvCsc`、VP 级与窗口的写清单（`RkgDispCalcYuvVpWrites`、`RkgDispCalcYuvWinWrite`）与把窗口那一笔并进整张窗口写表（`RkgDispCalcWinTableYuv`）：本口出什么编码与每一笔写什么；`RkgDispCalcLinkPlanWire`：按实际编码算链路计划 |
| `driver/dispout_vidpn.c` | 目标模式集与推荐模式集按它填 `WireFormatAndPreference`；两个建表函数的模式表日志写编码位；开关 `SetTimings` 的取值在建表时读一次 |
| `driver/dispout_mode.c` | `RkgDispModeWireSame`：提交比较时要出的编码与位深是否与 `Disp->Output.Wire.Port[]` 相同，不同按换模式整次重做；点亮序列 `RkgDispModeProgram` 按同一个编码与码率写 PHY、VP、控制器与链路；第一个口的快照写回按快照值还原 VO1_GRF `CON3 [7:0]` |
| `driver/dispout_vop2.c` | VP 级四笔（点亮时随时序整字写、换编码时补写）；桌面整张表、第二个口桌面绑定与两个口光标绑定的写表把窗口转换位并在 `CTRL0` 那一笔里、随写表读回 |
| `driver/dispout_hdmiqp.c` / `.h` | VO GRF 的编码字段（控制器配置与只改编码的入口）、AVI 的 Y 字段 |
| `driver/dispout_edid.c` | Y420CMDB、Y420VDB 与论坛块 4:2:0 深色位的解析（归 EDID 模块） |
| `driver/dispout_core.c` | 显示上下文建立时读开关 `WireFormat` 并写一行启动日志 |
| `driver/dispout.h` | 位深标志、字段偏移与开关取值；纯函数原型在生成的 `driver/dispout_calc_decls.h`（由 `driver/dispout_calc.h` 包含） |
| `test/hosttest_disp.c` | `DSP-HDR-WIRE` 组 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：目标模式的线路格式位、输出规则与开关。
- [platform.md](platform.md)：YCbCr 输出的寄存器字段与 4:2:0 的厂商依据。
- [reference.md](reference.md)：开关、字段位置与日志行。
- [testing.md](testing.md)：单元测试、开发板测试与判据。
