# DP 线路格式与 HDR 信令的测试

- 文档号：`DPA-OUT-HDR`。

本文件写本模块的判据汇总。单测的分组与覆盖写在 [README.md](README.md) 的"代码位置"表（`test/hosttest_dp.c`、`test/hosttest_disp.c`、`test/hosttest_mpo.c` 与 `test/disp/mpo_cluster.c`（程序 `hosttest_mpo`）三行），期望值的参考模型是 `test/dp_wire_ref.py`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | YCbCr 4:2:2 满足，DP HDR 不通过（开发板实测，Pixio 经 USB-C 转 HDMI 线）：① 写 `WireFormat=2` 后内核日志命中 `target 2 mode 0: wire rgb 0x00 yuv444 0x00 yuv422 0x02 yuv420 0x00`、`target 2 mode set: 1920x1080 ... as yuv422 8 bit on vp0`、`set timings: target 2 ... yuv422 8-bit cs 0 -> 0x00000000`，目视确认色彩正常无偏色，测完已删 `WireFormat` 回归缺省 RGB；② 缺省下执行 `advcolor.ps1 -Set on -Target 2` 报 `rc=0`、`hdrSupported=1`、`hdrUserEnabled=1`，但在 1080p60 与 4K60 下均停在 `active=0, activeColorMode=SDR(0)`、系统未下发 `cs 12`。根因：`driver/dispout_calc.c` 的 `RkgDispCalcDpWireFormat` 只按 EDID 1.4 字节 20 `DigitalBpc` 判定 `MaxBpc`（对经转接桥透传的 EDID 1.3 返回 0），未参考 VSDB `DC_30BIT` / CTA HDR 静态元数据块，导致模式表全为 8-bit、0 条 10-bit 线路格式位，Windows 11 拒绝激活 HDR |
| 2026-12-19 | 30.26.1219.1616，连接器驱动 0.22.19.28 | 通过（开发板实测，Pixio 经 USB-C 转 HDMI 线，合入 EDID 1.3 深色回退、`CLUSTER0` 10-bit AFBC 源模式放行、目标 2 类型 19 线路格式同源查询与 MPO 目标 2 HDR 色域放行后）：① 内核日志报 `QUERYCOLORIMETRYOVERRIDES: target 2 format bit depths 0x00018618 (union over 12 mode(s): rgb 0x06 yuv444 0x06 yuv422 0x06 yuv420 0x00, deep color 1 ... set timings 1)` 与 `enum: path 0->2 ... src added 12 mode(s) ... (6 size(s) also in fmt 31 for hdr, up to 3840x2160)`；② `advcolor.ps1 -Set on -Target 2` 返 `rc=0`、`active=1`、`hdrUserEnabled=1`、`colorEncoding=RGB(0)`、`bitsPerColorChannel=10`、`activeColorMode=HDR(2)`，内核日志命中 `pinned fmt 31`、`target 2 mode set: 1920x1080 ... as rgb 10 bit on vp0`、`output color space 0 -> 12 (G2084_P2020): switched; vsc colorimetry 6, wire rgb 10-bit, hdr static metadata sdp on` 与 `disp.dp: audio on: spdif 2ch 16bit, aud_config1 0x12001203`（`E=0`；转接桥仅报 DPCD 1.2 无 VSC 扩展，按预期记 1 条 `W` 并仍发 HDR 静态元数据 SDP），`gpudiag disp` 示 `flip 965 / reject 0`、`mpo v3 reject 0`、`VOP2 bus errors 0`，目视确认 HDR 画面变化；③ `advcolor.ps1 -Set off -Target 2` 返 `rc=0`、`active=0`、`bitsPerColorChannel=8`、`activeColorMode=SDR(0)`，内核日志 `output color space 12 -> 0 (G22_P709): switched; ... hdr static metadata sdp off`、`E=0` |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_dp.h`、`gpu-win:driver/dispout_dp.c`、`gpu-win:driver/dispout_dptgt.c`、`gpu-win:driver/dispout_vidpn.c` | — |
| `unit-dp` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |
| `unit-disp` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |

- `code` 取 README"代码位置"表里的驱动文件（不含单测与参考模型）。`dispout.h` 是显示各模块共用的公共头，不写进来；四个文件也装着 DP 控制器、显示目标接入或两个 HDMI 口的代码，那些模块改动时本模块的读数同样变旧。
- `unit-dp` 运行 `hosttest_dp`，本模块是其中 `DPA-OUT-HDR` 与 `DPA-OUT-HDR sdp` 两组；`unit-disp` 运行 `hosttest_disp` 与 `hosttest_mpo`，本模块是 `hosttest_disp` 的 `DPA-OUT-HDR` 组与目标 2 线路格式位、视频端口 dclk 的一组，以及 `hosttest_mpo` 里目标 2 的 CLUSTER0 窗口表。两个程序里别的组失败时对应的一项同样不通过。
- 本模块目录下没有判据文件，表里没有切片。
