---
id: DSP-MPO-FILT
title: 叠加平面的滤波
paths:
  - driver/dispout_mpo.h
  - driver/dispout_mpo_calc.c
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - tools/gen-disp-calc-decls.py
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_win.c
  - test/disp/mpo_pool.c
  - test/run-disp.ps1
---
# 叠加平面的滤波

本模块决定叠加平面与层 0 的桌面缩放时用哪一档滤波：能力位连同双线性一起报"高于双线性的滤波"，
Esmart 窗口的横向放大按平面的拉伸质量在双线性与双三次之间选，Cluster 窗口的横向放大写明双三次的系数。
滤波只改两个寄存器里的几位，缩放因子、倍率上限与裁剪都不变（见[多平面翻页](../plane-flip/README.md)）。

## 职责

- 能力：凡报双线性滤波的分支同时报高于双线性的滤波（`RKG_DISP_MPO_CAP_HIGH_FILTER`，`0x0080`）。平面数 2～3 时
  能力位是 `0x00D4`，池里有 Esmart 叠加窗口时加拉伸 YUV 得 `0x00F4`；只有层 0 时报 `0x00D0`；平面数为 0 时仍是 0。
  能缩放的平面两种滤波都要支持，DWM 的硬件要求原文是 "Planes that support scaling must support both bilinear
  filtering and filtering quality that is better than bilinear."
  [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:23]；
  两个能力位的含义是 "the hardware supports bilinear filtering" 与 "the hardware supports better than bilinear
  filtering"
  [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplaneoverlaycaps.md:83-89]
  （`RkgDispCalcMpoCaps`，`driver/dispout_mpo_calc.c`）。
- 滤波选择：按轴与拉伸质量给 0～2 的滤波码，模式不是放大、竖向、拉伸质量不是 2 这三种情形都回 1（双线性），
  只有"横向放大且拉伸质量 2"回 2（双三次）（`RkgDispCalcMpoSclFilter`，`driver/dispout_mpo_calc.c`；
  次序见 [design.md](design.md#滤波选择)）。
- Esmart 叠加窗口：`SCL_CTRL`（`+0x30`）的每个轴写"模式 | 滤波 << 2"，亮度两个轴与色度两个轴各一组，色度按色度的
  源宽高另算模式、滤波按同一规则；两组双三次系数 `[19:16]` 写 0（PRECISE），掩码因此盖到 `0x000FFFFF`。RGB 与 YUV
  两张表用同一个滤波函数（`RkgDispCalcMpoWindowWrites`、`RkgDispCalcMpoYuvWrites`，`driver/dispout_mpo_calc.c`）。
- 层 0 的 Esmart 桌面：只有这一条路径按层 0 的拉伸质量把横向滤波交给桌面写表（`RkgDispMpoLayer0Table`；写表的入口是
  `RkgDispCalcLayerWindowWritesFilter`，`driver/dispout_calc.c`）。桌面写表只写 `SCL_CTRL` 的低 8 位，掩码仍是
  `RKG_DISP_LAYER_SCL_CTRL_MASK`（`0xFF`），`[19:16]` 由固件留下的值决定。复制第二个口的窗口、光标与整幅扫不填滤波，
  照旧双线性。
- Cluster 窗口：`WIN_CTRL1`（`+0x04`）的 `[3:2]` 是横向放大的双三次系数，每次写 0（PRECISE），值里不带这一位；
  横向放大的滤波由硬件固定为双三次，没有双线性档，不随拉伸质量变。两张 Cluster 表（线性与 AFBC，桌面与叠加窗口共用）
  的 `WIN_CTRL1` 掩码因此是 `0x3000F00C`。
- 拉伸质量的判据不变：缩放时收 1 与 2，不缩放时 0、1、2 都放行，0 在缩放时拒，3 起拒（字段 `StretchQuality`，
  见[能力与配置核对的设计](../caps-check/design.md#DSP-MPO-CHECK-PLANE%20逐平面核对)第 12 条）。
- 日志：写表结论不另写行，每帧走通不写日志；能力行的 `OverlayCaps` 取值随能力位变化，核对放行行与翻页的集合变化行
  已经写出 `StretchQuality`。

## 组成

| 名称 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 滤波选择 | — | 能力位 `HighFilter` 报在哪几个分支；一个轴的滤波码按模式、轴与拉伸质量判定；Esmart 的 `SCL_CTRL` 与 Cluster 的 `WIN_CTRL1` 怎么写滤波与系数；层 0 的 Esmart 桌面怎么带上横向滤波 | `driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoCaps`、`RkgDispCalcMpoSclFilter`、`RkgDispCalcMpoWindowWrites`、`RkgDispCalcMpoYuvWrites`、`RkgDispMpoLayer0Table`；`driver/dispout_calc.c` 的 `RkgDispCalcLayerWindowWritesFilter`；`driver/dispout_mpo.h` 的 `RKG_DISP_MPO_CAP_HIGH_FILTER`、`RKG_DISP_MPO_CL_CTRL1_BIC_COE` |

## 边界

- 缩放因子、倍率上限、裁剪与写表的其余各笔归[多平面翻页](../plane-flip/README.md)。
- 缩小一律双线性，"平均"一档不用：两份参考实现在 RK3588 上所有窗口的两个缩小都用双线性
  [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050]。能力报的缩小倍率是 1.0，核对拒降采样。
- 光标窗口与复制第二个口的窗口缩放、VP 后处理缩放不填滤波（系统不给这几处拉伸质量），照旧双线性。
- 合成后参数折算进各窗口（`DSP-MPO-PSCL`）：折算后的平面照本模块的规则选滤波。
- 拉伸质量的取值收放、拒绝的原因与日志归[能力与配置核对](../caps-check/README.md)。
- 两类窗口的寄存器位定义与开发板读数见 [platform.md](platform.md)。

## 代码位置

| 文件 | 本模块的部分 |
|---|---|
| `driver/dispout_mpo.h` | 能力位 `RKG_DISP_MPO_CAP_HIGH_FILTER` 与 `RKG_DISP_MPO_CAP_DEFAULT`、拉伸质量的两个常量、写表入参 `RKG_DISP_MPO_WIN_IN.StretchQuality`、层 0 写表入参 `RKG_DISP_MPO_LAYER0_TABLE_IN.StretchQuality`、`RKG_DISP_MPO_CL_CTRL1_BIC_COE`、滤波函数 `RkgDispCalcMpoSclFilter` 的原型 |
| `driver/dispout_mpo_calc.c` | `RkgDispCalcMpoCaps`、`RkgDispCalcMpoSclFilter`、`RkgDispCalcMpoWindowWrites` 与 `RkgDispCalcMpoYuvWrites` 的 `SCL_CTRL`、`RkgDispCalcMpoPlaneWinIn`（搬拉伸质量）、Cluster 两张表的 `WIN_CTRL1` 掩码、`RkgDispMpoLayer0Table` 的 Esmart 一支 |
| `driver/dispout_calc.c` | `RkgDispCalcLayerWindowWritesFilter`（横向滤波由调用方给）与同族的两个入口 |
| `driver/dispout_calc_decls.h` | 上列三个入口的原型（由 `tools/gen-disp-calc-decls.py` 生成，经 `driver/dispout_calc.h` 包含） |
| `test/hosttest_mpo.c`、`test/disp/hosttest_mpo.h` | `hosttest_mpo` 的骨架（`Check`、`Section`、影子寄存器夹具与 `main`）与共用头（用例原型、板上读数宏） |
| `test/disp/mpo_win.c` | 主机单测 `DSP-MPO-FILT scl filter`、`DSP-MPO-FILT scl flip chain`、`DSP-MPO-FILT flip stretch quality` |
| `test/disp/mpo_pool.c` | 能力位的断言在 `DSP-MPO-CHECK caps` |
| `test/run-disp.ps1` | 第 4 段编译并运行 `hosttest_mpo`，本模块的用例与多平面叠加的其它小模块共用同一支可执行文件 |

## 本目录的文件

- `design.md`：滤波的判定次序、两类窗口的写法与设计选择。
- `platform.md`：两类窗口的滤波位与系数字段、参考实现的选择与开发板现值。
- `testing.md`：主机单测的覆盖与开发板判据。
