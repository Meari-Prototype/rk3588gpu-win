# 诊断计数与故障注入的测试

本文件写开发板回归的步骤、按计数判的判据、验证记录与未覆盖项。逐项计数与命令见 [reference.md](reference.md)。

## 单元测试

0xE01 的接口级自测归[诊断类 Escape 的测试](../diag-escapes/testing.md)：那里核码表大小、魔数、ABI 与块大小。

本模块多一条编译期核对：`escape.c` 用 `C_ASSERT` 把 `RKG_DIAG` 的每个槽数与共享头逐个对齐，编过就成立。

`RKG_WSTAT` 的变化签名由内核垫片程序 `test_kmd_sched`（`test/kshim/test_kmd_sched_slot.c`）的用例 `wstat-sig-unsigned` 核对。签名算法是纯函数
（`RkgWStatSigCalc`），用例按脚本算出的期望值核对五组输入：四个零计数配开发板实测的两个栅栏 87655；六十四个
`0x7FFFFFFF` 计数配 `0x7FFFFFFF` 栅栏；在此基础上末尾、开头各换一个 `0x80000000` 计数；四个 `-1` 计数配越过 `LONG`
上限的两个栅栏。用例另核对单个计数变化时签名随之改变。后四组是设想值，取有符号溢出与符号位的边界。

## 开发板回归：计数与注入

一键脚本 `tools/run-stage2-t4b.ps1` 在开发板上按固定顺序运行，退出码 = 失败步数。

```
pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本>
```

| 步骤 | 命令 | 用哪些计数或日志 | 判据 |
|---|---|---|---|
| KMD-DIAG-FINJ:2d | `kmtprobe counters`（计算变体另加 `-All`） | 0xE01 全块 | 只要求命令成功；这一份是 KMD-DIAG-FINJ:5 的基线 A |
| KMD-DIAG-FINJ:4a | `gpudiag engine info` | 0xC80 的 `reset_count`、`last_reset_reason` | 能解析出 `resets <N0>` |
| KMD-DIAG-FINJ:4b | `gpudiag engine fault 1` | 0xCC0 的 `reason` 回显 | 输出含 `engine fault: OK` 与 `reason 1 (` |
| KMD-DIAG-FINJ:4c | `kmtsmoke -Timeout 10000` | 不判计数 | 预期 RESULT FAIL：栅栏不推进 |
| KMD-DIAG-FINJ:4d | `gpudiag engine info` | `reset_count`、`last_reset_reason` | `resets` 等于 N0+1，且 last reason 是 1 |
| KMD-DIAG-FINJ:4e | `kmtsmoke -Timeout 5000` | 不判计数 | 正常链 PASS，说明引擎已恢复 |
| KMD-DIAG-FINJ:5 | `kmtprobe counters`（同 KMD-DIAG-FINJ:2d 的参数） | `alloc` 三项、`paging_ext` 的 `kobj_map` 与 `kobj_unmap`、`ddi` 三对创建与销毁 | 差值两两相等；不平衡打 `UNBALANCED` 并 FAIL |
| KMD-DIAG-FINJ:6 | `pnputil /restart-device` 后取日志窗口 | `diag: stop device: … counts` 行 | 用第 N 个 `ddi counts` 块的末行切窗口 |

- 对账用两次快照的差值，因此计数不必从 0 开始；但两次必须在同一次加载内取，重新枚举会把 `Diag` 清零。
- 注入后要等 Windows 判死：`-FaultSettleSec`（缺省 3 s）是 4c 与 4d 之间的等待，TDR 慢时调大。
- 跳过注入：`-SkipFaultInject` 让第 4 步记 INFO，同时把 KMD-DIAG-FINJ:6 里原因 1 的期望降到 0。
- 日志窗口里的计数块只用来切分；窗口内的 `E`/`W` 行按白名单计次数，判据不读 `Diag` 的值。

## 不在回归脚本里的手工项

| 项 | 命令 | 判据 |
|---|---|---|
| 手动复位 | `gpudiag engine reset` | `engine reset: OK`、`reason 7 (manual)`、引擎 READY；回 PENDING（`STATUS_TIMEOUT`）不算失败 |
| 按原因注入 | `gpudiag engine fault <2..6>` | 原因回显后等 TDR；判据同 KMD-DIAG-FINJ:4d |
| 读一份计数 | `gpudiag counters`、`kmtprobe counters` | 块大小 1048 或 1064，内容与停机汇总行对得上 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1122 | 判死注入全链通过：注入回 `engine fault: OK` 与 `reason 1`，重提交后 4c 记 FAIL 属预期，4d 的 `resets` 2→3 且 last reason 1，4e 正常链 PASS |
| 2026-10-22 | 0.0.1022.1122 | 计数对账通过：差值 alloc 61/61/61、`kobj_map` = `kobj_unmap` = 171、三对 DDI 各自相等（83、244、229） |
| 2026-10-22 | 0.0.1022.1122 | 同一套判据在 WDDM 变体上重复通过：4d `resets` 2→3、last reason 1，KMD-DIAG-FINJ:5 五组差值平衡 |
| 2026-10-08 | 0.0.1008.1731 | 手动复位通过：`engine reset: OK`（31282 us）、`reason 7 (manual)`、引擎 READY；日志有 `reset: requested (manual)` 与 `reset: done in 22581 us (manual) … reset_count 2` |

## 未覆盖项

- 判死注入只在开发板上用过原因 1；原因 2～6 经过同一条路径，未逐个触发。
- 手动复位只在 `gpudiag` 的 IOCTL 通道上验过；Escape 的 0xCC0 通道只多一层超时夹取，没有单独记录。
- 回归脚本不判 `qai[]`、三路 ISR、DPC、`paging.op[]` 与多数分页标量；这些值只进日志。
- 32 位计数的溢出没有压测：出参是 `uint32`，内核累加用 `LONG`。
