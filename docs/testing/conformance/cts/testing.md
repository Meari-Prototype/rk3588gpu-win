# API 一致性测试的测试

本文件写 Vulkan CTS 三个脚本的自测覆盖什么、开发板上怎么验证，以及验证记录。构建、运行与比对的要求见 [README.md](README.md)。

- 文档号：`TST-CONF-CTS`。

## 单元测试

三个脚本都在电脑上运行，不连接开发板。

```
pwsh -NoProfile -File tools\cts\test\run-tests.ps1
```

结果：每条用例一行 `PASS`；末行 `ALL PASSED`；有失败时退出码 1。加 `-Keep` 保留临时目录。

覆盖内容：

| 组名 | 覆盖内容 |
|---|---|
| qpa 解析 | 六条用例的时长换算（微秒到秒）、没有结束标记的用例记 `Crash`、终止标记区分 `Crash` 与 `Timeout` |
| 抽样与切批 | 30 条假清单按 `-Fraction 3` 起点 1、2、3 各取 10 条，`-Fraction 4` 取 8 条；10 条按每批 4 条切成 4、4、2 三批；选中的用例各出现一次 |
| 零结果批次 | 整批连用例开头都没有时重新排队、不写 `results.csv`、日志行的批次号与退出码、连续 3 批后停止、停下前收尾在运行的批次（板上 b0426 的空 `.out` 原样回放）；stderr 中的中文换成 `?` 而 `.err` 保留中文 |
| 崩在第一批的批次 | 板上 b0419、b0421、b0423 的 `.out` 原样回放（只有一行用例开头、qpa 一条结果都没有）：算这条用例的一次尝试、不写结果、不算零结果；6 条这样的用例分别排在各批第一条时整轮走完，各记一次 `Crash` |
| 崩溃后重排 | 第 6 条崩溃后只记这一条 `Crash`，其余重新排队；qpa 里已有别的结果时，stdout 最后开头的那条直接记 `Crash`；缺 `Test run totals:` 或出现 `Test run was ABORTED!` 时不算走完 |
| 结果表被占用 | 另一个进程以只读共享方式占住 `results.csv` 8 秒：按间隔重试，放开后写入，整轮不停下；写进去的 30 行都是完整的行 |
| 进度日志 | `run-deqp-vk.log` 开头一行分隔带时刻与参数、内容与脚本写进控制台的每一行一致、继续运行时接着写同一个文件 |
| 继续运行 | 批次号接着 `logs\` 下已有的日志编，不覆盖上一次的日志；已有结果的用例跳过 |
| 假进程整条流程 | `tools/cts/test/fake-deqp.ps1` 冒充 `deqp-vk.exe`，核对崩溃后重排、`done` 行三个数与 `results.csv` 只多出开始过的用例 |
| 板上回放 | 用开发板的 qpa、stdout 与批次清单回放冒烟一轮的三批，以及 `-Fraction 3` 一轮的 b0009、b0096、b0097、b0010、b0098、b0099 六批；b0419、b0421、b0423 的 `.out` 按本表"崩在第一批的批次"一行回放，b0426 的空 `.out` 按"零结果批次"一行回放 |
| 与 Mesa 基线比对 | 三段的输出、4 份清单的优先级、`asan-` 前缀跳过、通配符与正则匹配、`NotSupported` 与 Warning 单列 |

自测需要 `tools-dl\vk-gl-cts\src` 下的 `vk-default.txt` 与 Mesa 源码树的 4 份清单；缺这些文件时自测失败。

## 开发板测试

1. 把构建产物目录整个拷到开发板，再把 `run-deqp-vk.ps1` 拷到板上。
2. 先运行冒烟清单，不设 `GALLIUM_DRIVER`。判据：`results.csv` 有 6 条用例，末行 `RUN-DEQP-VK: DONE`。
3. 运行 `-Fraction 3` 一轮。判据：能继续运行，批次日志完整，崩溃后重排的 `done` 行与本文"单元测试"的板上回放一致。
4. 把 `results.csv` 拷回电脑，运行 `compare-baseline.ps1`。判据：退出码 0 或 2，报告能逐条列出本项目独有的失败。
5. 重新运行 16 位存储一组的抽样。判据：运行器不再因为零结果停下（退出码 0）；编译期 assert 的用例在 3 次之后记为 `Crash`，日志里能看到该批的 `attempt` 行。同时核对该次的 `<WorkDir>\run-deqp-vk.log`：有进度行、每批的 `done`、`attempt` 行与结尾的汇总行，开头一行带本次运行的时刻与参数。
6. 以 `-Jobs 4` 运行一轮之后核对着色器缓存文件。判据：`<WorkDir>\run-deqp-vk.log` 里每批的 `start` 行以 `shader cache shadercache\jN.bin` 结尾，N 是 0 到 3，同时在运行的批次 N 各不相同；`<WorkDir>\shadercache\` 下有 `j0.bin` 到 `j3.bin`；产物目录下的 `shadercache.bin` 不存在，或修改时间早于这次运行的开始时刻；各批的 `.err` 里没有 `SPIR-V parsing FAILED`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-26 | 0.0.1026.2020 | 冒烟一轮 6 条用例：未设 `GALLIUM_DRIVER` 时 6 条中崩溃 4 条，设 `softpipe` 后 6 条全部通过；`-Fraction 3` 一轮运行到 b0009 崩溃后重排，`results.csv` 与批次日志核对一致 |
| 2026-10-26 | 0.0.1026.2243 | 同一进程的多个 Vulkan 设备共用一份 GPU 地址预留之后，不设 `GALLIUM_DRIVER`：冒烟 6 条全部通过，上一行崩溃的用例不再崩溃 |
| 2026-11-12 | 30.0.1112.1216 | 每个并行进程一个着色器缓存文件：`-Jobs 4 -BatchSize 5000` 的 4 个 `start` 行分别是 `shadercache\j0.bin`～`j3.bin`；运行完的 3 批 15,000 条 `.err` 里没有 `SPIR-V parsing FAILED`，没有崩溃 |
| 2026-11-12 | 30.0.1112.1216 | `-Jobs 4 -BatchSize 10000` 一轮 56,767 条、6 批：前 4 批的 `start` 行依次是 `j0.bin`～`j3.bin`，第 5、6 批接用先结束的批次空出的 `j3.bin`、`j2.bin`；6 批的 `done` 行都是 `0 failed, 0 not run`，末行 `RUN-DEQP-VK: DONE` |
