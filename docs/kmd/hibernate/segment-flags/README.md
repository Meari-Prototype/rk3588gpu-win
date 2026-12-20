---
id: KMD-HIB-SEGF
title: 段的保留标志
paths:
  - driver/pwrsave.h
  - driver/pwrsave_calc.c
  - driver/qai.c
  - test/hosttest_core.c
  - tools/kmtprobe.c
---
# 段的保留标志

驱动向系统报光圈段一个显存段。段描述符里有三个保留位，决定系统在待机与休眠前要不要把段里的内容逐出到系统内存。本模块给光圈段设 `PreservedDuringStandby` 与 `PreservedDuringHibernate`（组合 1/1/0），并用一个纯函数核对组合只落在四种合法取值里。

光圈段由操作系统内存构成，内容在休眠映像里，不需要逐出。

- 合法组合只有 1/1/0、1/0/1、1/0/0、0/0/0（待机、休眠、部分休眠）。两个休眠位都要求同时设待机位 `[SDK: shared/d3dkmddi.h:2571-2574]`。
- `start device` 时光圈段写一行日志，带 `flags` 与 `keep` 的值。
- `kmtprobe -segpower` 从 VidMm 读回光圈段的 `PowerFlags`，用来核对驱动报的值。用法见 [reference.md](reference.md)。

## 职责

- 负责：给光圈段求保留位。入参是“要设哪些保留位”；缺待机位时补上，两个休眠位同时设或带三个保留位以外的位时拒绝。
- 负责：核对结果只可能是四种合法组合之一；不是时不设任何保留位，并写一行 `W` 说明是哪个段、取值多少。
- 负责：在 `QUERYSEGMENT4` 的第二趟把保留位拼进光圈段描述符，并写一行段日志。
- 不负责：段的大小、基址与 `CpuVisible`、`PopulatedFromSystemMemory` 等其它标志，归 `QUERYSEGMENT4` 的段描述。
- 不负责：待机与休眠时保留组、页表与内存池的温路径，归[温断电与温重启](../warm-power/README.md)。
- 不负责：段内容的逐出与再驻留，归 VidMm；本模块只通过标志告诉系统不需要逐出。
- 不负责：显示用的直接翻转位，归[翻页与呈现](../../../display/present/flip-present/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/pwrsave.h` | `RKG_PS_SEG_KEEP_*` 位值、`RKG_PS_SEG_LEGAL`、`NORMALIZED`、`REFUSED` 与三个纯函数原型。 |
| `driver/pwrsave_calc.c` | `RkgPsSegPreserve`、`RkgPsSegPreserveLegal`、`RkgPsSegPreserveName`。 |
| `driver/qai.c` | `RkgQaiSegPreserve`：求保留位、核对合法组合、拒绝时写原因；`RkgQaiQuerySegment4` 写光圈段的描述符与段日志。 |
| `test/hosttest_core.c` | 主机单测 `KMD-HIB-SEGF pwseg`。 |
| `tools/kmtprobe.c` | 子命令 `segpower`：用 `D3DKMTQueryStatistics` 读光圈段的 `PowerFlags`。 |

## 依赖

- 依赖 `QUERYSEGMENT4` 的两趟报段：首趟只回段数，第二趟才有描述符。
- 系统一侧的规则见 [dxgkrnl 的分页与段](../../../external/dxgkrnl/paging-segments.md)；位值见 WDK 的 `DXGK_SEGMENTFLAGS` `[SDK: shared/d3dkmddi.h:2571-2574]`。
- 段标志的读取工具归[内核测试工具](../../../testing/board/kmt-tools/README.md)。

## 本目录的文件

- [design.md](design.md)：三个保留位的含义、四种合法组合、归一与拒绝规则、为什么光圈段设 1/1/0。
- [reference.md](reference.md)：纯函数返回值、段的标志值、段日志行、`kmtprobe -segpower` 的用法与判据。
- [testing.md](testing.md)：主机单测覆盖表与板上原值、命令、开发板判据、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 保留位 | `DXGK_SEGMENTFLAGS` 的 `PreservedDuringStandby`、`PreservedDuringHibernate`、`PartiallyPreservedDuringHibernate` |
| 合法组合 | 1/1/0、1/0/1、1/0/0、0/0/0（顺序为待机、休眠、部分休眠） |
| 光圈段 | 段 1，`Aperture` 置位的系统内存段，只作簿记 |
