# 段的保留标志的测试

本文件写本模块的主机单测、开发板判据与验证记录。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-SEGF`。

## 主机单测

保留标志的组合判定是不含内核头的纯函数，在 `driver/pwrsave_calc.c`，由驱动与主机单测共编。组名 `KMD-HIB-SEGF pwseg`，用例在 `test/hosttest_core.c`。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core: 3827 ok, 0 FAIL`、`SELFTEST-CORE: PASS`，其中 `KMD-HIB-SEGF pwseg` 57 条。

纯函数也要能过内核态编译：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\pwrsave_calc.c
```

结果：`RESULT: OK (1 file(s), /kernel ARM64 /W4 /WX)`。

| 项 | 输入 | 期望 |
|---|---|---|
| 光圈段（段 1） | 待机加休眠（0x180），基值 `Aperture \| CpuVisible`（0x5，不含 `PopulatedFromSystemMemory`），就绪后另加 `DirectFlip` | `legal`、0x180；基值加保留位为 0x185，其中的保留位是合法组合；标志字见 design.md |
| 四种合法组合 | 1/1/0、1/0/1、1/0/0、0/0/0（0x180、0x280、0x080、0x000） | 原样返回 `legal`，出参与入参相同 |
| 只设休眠位 | 0x100（0/1/0） | 补待机位，`normalized`、0x180 |
| 只设部分休眠位 | 0x200（0/0/1） | 补待机位，`normalized`、0x280 |
| 两个休眠位都设、没设待机位 | 0x300（0/1/1） | `refused`、出参 0；补待机位后是 1/1/1，不合法 |
| 三个位全设 | 0x380（1/1/1） | `refused`、出参 0 |
| 三个保留位以外的位 | 0x400 | `refused`、出参 0 |
| 三种位取值的全部 8 种组合 | 0x000～0x380 逐位枚举 | 4 种原样合法、2 种补待机位后合法、2 种拒绝；出口只落在四种合法组合里 |
| 返回值名 | 三个结果码与不认识的值 | `legal`、`normalized`、`refused`、`?` |

光圈段的基值取自驱动自己的报段代码，不是设想值。保留位 0x180 是目标值，开发板上读回的值按“开发板测试”一节核对。

## 开发板测试

1. 装包并重启后查内核日志：

   ```
   grep -a "qai: segment" kmd.log
   ```

   结果：一行，`keep 0x180 (standby 1 hibernate 1 partial 0)`，光圈段（段 1）一行。

2. 读回 VidMm 记的值：

   ```
   kmtprobe-arm64.exe segpower
   ```

   结果：`segments=1`，`seg=0` 是 `retain=1/1/0`、`legal=1`，末行 `RESULT PASS`。

3. 核对两处一致：段日志的 `standby 1 hibernate 1 partial 0` 与 `-segpower` 的 `retain=1/1/0` 逐位相同。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | — | 主机单测 `KMD-HIB-SEGF pwseg` 57 条全部通过，纯函数过内核态编译；在电脑上 `kmtprobe -segpower` 对非本项目适配器能读回每段的 `PowerFlags` |
