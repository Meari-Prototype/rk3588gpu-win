# DP AUX 系统接口的测试

本文件写 AUX 系统接口的单元测试与开发板测试。接口逐项见 [reference.md](reference.md)，请求序列见 [design.md](design.md)。

## 单元测试

主机单测在 `test/hosttest_dp.c` 的 `DPA-OUT-AUXI` 组，与驱动共用 `driver/dispout_dp.h` 的前半（不含内核头），在电脑上以 MSVC x64 用户态编译运行。被测的是三个纯函数：入参核对两个、请求序列一个。

五个 DDI 与两个通用入口是内核代码，主机单测覆盖不到；它们的行为在开发板上按下面的步骤核对。

| 项 | 输入 | 判据 |
|---|---|---|
| DPCD 的核对 | 16 字节于 `0x000`、1 字节于 `0x2210`、`0xFFFFF` 处 1 与 2 字节、根端口 1、长度 0 与 17、写 `0x600`、写配根端口 1 | 前三组合格；其余各给出对应的原因码；写配根端口 1 报根端口（次序在前） |
| I2C 的核对 | E-DDC 读 128 字节于 `0xA0` 与 `0xA4`；MCCS 写 5 读 11 偏移长 1；写 `0xA0`；地址 `0x6F`；缓冲 129；读写都为 0；E-DDC 配 `0x6E`；偏移长 5 | 前三组合格；其余各给出对应的原因码 |
| 偏移长的全部取值 | 3 位字段，0～7 各一遍（MCCS 的写读请求） | 0～4 合格，5～7 报偏移长 |
| 地址枚举的全部取值 | `DXGK_I2C_ADDRESS_TYPE` 的 `0x60`、`0x6E`、`0xA0`、`0x7F` 各一遍（只读请求） | 前三个合格，`0x7F`（奇数）报地址不合法 |
| 请求序列：EDID 段 1 | 段指针 1、`WordOffset` `0x80`、读 128 | 11 步：写 `0x30` 1 字节、写 `0x50` 1 字节、8 笔读 `0x50` 16 字节（缓冲偏移 0～112）、零长度读 `0x50` |
| 请求序列：EDID 段 0 | 段指针 0、`WordOffset` 0、读 128 | 10 步：没有段指针那一笔，其余同上 |
| 请求序列：MCCS | 地址 `0x6E`、偏移长 1、偏移 `0x51`、写 5 读 11 | 3 步：写 `0x37` 6 字节（1 个偏移字节加 5 个数据字节）、读 `0x37` 11 字节、零长度读 `0x37` |
| 请求序列的边界 | 4 步的数组放 128 字节读；只写 2 字节；空指针 | 前两者返回 0 或 2 步（只写以零长度的写结束）；空指针返回 0 |

- 入参结构没有开发板实测值：`OffsetSizeInBytes` 是 3 位字段、`I2CAddress` 是四值枚举，按 SDK 头把每个取值各输入一遍 [SDK: km/dispmprt.h 的 DXGKARG_DPI2CIOTRANSMISSION]。
- 期望值按 [design.md](design.md#DPA-OUT-AUXI-PLAN%20I2C-over-AUX%20的请求序列)的三个例子逐笔对应：每一笔的类型、7 位地址、字节数、偏移字节数、缓冲偏移与是否带"事务未结束"。

运行：

```
pwsh -NoProfile -File test\run-dp.ps1
```

判据：`compile: ok (0 warnings)`、`0 FAIL`、最后一行 `SELFTEST-DP: PASS`，退出码 0。逐条输出在 `test\out\dp\hosttest_dp.txt`。

改动 `driver/dispout_dp.c`、`driver/dispout_dpaux.c`、`driver/ddi_misc.c` 之后，交回前做一次正式构建（`tools\build.ps1`，或带 LTCG 的 msbuild Release ARM64），结果为 0 警告。

## 开发板测试

前提：目标 2 接着 DP 显示器并已出画面（[显示目标接入的测试](../target/testing.md)），`DpPort` 为 1。本模块的五个 DDI 只在系统查询 `GUID_DXGK_DP_INTERFACE` 时被调用，而系统是否查询没有公开文档：本板现有用法下，开机日志里没有任何 `QueryInterface … DisplayPort` 行（从开发板取回的两份内核日志都从这里查过）。因此开发板上分两种情形：

1. 系统查询（日志出现 `ddi: QueryInterface DisplayPort … handed out, one root port (dp0)`）：判据是这一行返回成功、版本 1、大小是 `DXGK_DP_INTERFACE` 的大小，之后每个 DDI 的第一行结果能对上系统的动作；`gpudiag disp` 的 `dp counts` 中 `aux failed` 在全部步骤之后仍为 0。
2. 系统不查询（日志里没有这一行）：判据只有一条：驱动启动、两个 HDMI 口与 DP 显示器出图都不受影响，`aux failed` 仍为 0。这一情形下五个 DDI 一次都没有执行，见"待核对"。

若要把这一支的实际调用走一遍，用 `DpPort` 的两档对照：

1. `DpPort` 写 0，重启 GPU 设备一次。判据：日志里有 `ddi: QueryInterface DisplayPort …: the dp target is not reported (port mask 0x…)`（系统还会查询时）或没有任何这一 GUID 的行（系统不查询时）；两个 HDMI 口与改前相同。
2. 改回 1，重启一次。判据：DP 显示器恢复出图。

待核对（没有可用于判读的开发板读数）：

- 系统在本板的现有用法下是否查询这个接口、何时查询、几次。这一条决定上面的第 1 种情形是否出现。
- 系统送来的 `OffsetSizeInBytes` 与 `I2CAddress` 的实际取值（只在真的调用 I2C 一支时才有）。日志的 `i2c io rejected` 一行写出全部字段，用它可以替换单元测试里的设想值。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | 情形 1 满足（缺省 `DpPort=1`，Pixio 经 USB-C 转 HDMI 线点亮约 30 分钟）：系统实际查询了接口，内核日志出现 `I ddi: QueryInterface DisplayPort {2d09818e-dfeb-4173-b5e9-aefd66b202f3}: version 1 (72 bytes) handed out, one root port (dp0)`，全过程 `aux failed = 0`、无拒绝行 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_dpaux.c`、`gpu-win:driver/dispout_dp.h`、`gpu-win:driver/dispout_dp.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |

- `code` 取 [README.md](README.md)"代码位置"表里五个 DDI 所在的 `dispout_dpaux.c`，以及入参核对与两个通用入口所在的 `dispout_dp.h`、`dispout_dp.c`（不含单测）。`ddi_misc.c` 里只有 `RkgDxgkQueryInterface` 的一支，这个文件装着多个杂项 DDI，不写进来；`dispout_dp.h`、`dispout_dp.c` 也装着 DP 控制器等模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 运行 `hosttest_dp`，本模块是其中 `DPA-OUT-AUXI` 一组；同一程序里别的组失败时这一项同样不通过。
- 本模块目录下没有判据文件，表里没有切片："开发板测试"一节的两种情形还没有写成判据文件。
