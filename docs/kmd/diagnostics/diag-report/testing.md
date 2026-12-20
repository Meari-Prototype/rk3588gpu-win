# 诊断报告的测试

本文件写电脑上的单测、开发板上怎样触发两个 DDI 与判读日志，以及判据与验证记录。两个 DDI 只读写适配器上下文，没有可单独驱动的硬件，开发板上的判据全部取自日志。

## 电脑上的检查

支持表与 Control 的判定在 `driver/diagrep.h` 的纯函数里，主机自测编同一份。

| 项 | 内容 |
|---|---|
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 用例 | `test/core/test_ddi.c` 的 `TestDiagrep`，节名 `KMD-DIAG-DREP diag-report` |
| 判据 | 该节 `35 passed, 0 failed`，末行 `SELFTEST-CORE: PASS`，编译 0 警告 |

- 输入一：六组支持表的开关（三位全 0、只有 PSR 软件、只有 PSR 硬件、只有同步锁、三位都置、一位取 2），乘两个类别。三位全 0 是本驱动的取值。
- 输入二：类别 0、3、4 与最高位 0x80000000。头文件里两个已知位之外都是 `Reserved`，这四组覆盖"没有位""两位都置""第 2 位（`Reserved`）"与"最高位"。
- 输入三：类型的 `Reserved` 位 0x4 与最高位 0x80000000，在支持集合为 0 与全支持两种情况下各输入一遍。
- 输入四：两个类别各输入互相不属于的类型位（`Progressions` 请求 PSR 的 0x2），判"两类各自的类型位不通用"。
- 开发板实测：没有。现包不挂这两个 DDI，系统不调；上板后按下一节取第一次实测值。

## 开发板测试

开发板上没有专用测试程序。系统的 `Query` 只在跟踪会话打开诊断 provider 时来，因此用 `logman` 开会话触发，再读内核日志。

1. 装包、重启，确认适配器正常。

2. 开 `Notifications` 的会话，停 10 秒后关掉。

   ```
   logman start diagrep -p "{8d8551e7-55df-4f9e-b8cc-c6ee1653f004}" -o C:\rock5t\tmp\diagrep.etl -ets
   logman stop diagrep -ets
   ```

   正常：`logman start` 不报错。报"找不到提供程序"时先运行 `logman query providers`，核对 provider 的名字与 GUID；两个 GUID 是按 TraceLogging 元数据的布局从映像读出的 `[推断]`。

3. 读内核日志，找 `diag report: query` 行。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 log -All
   ```

   期望：出现 `diag report: query category 0x1 -> noninvasive 0x0 invasive 0x0`。会话打开时调一次，会话持续期间不再调。

4. 用 `8d8551e8-55df-4f9e-b8cc-c6ee1653f004` 重复第 2、3 步，期望 `category 0x2`，两组出参仍为 0。

5. 停设备或重载驱动，读停止设备时的计数行。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 log -All
   ```

   期望：`diag: stop device: diag report counts: query=<n> control=0 enabled_notifications=0 enabled_progressions=0 rejected_pointer=0 rejected_category=0 rejected_subset=0`。`<n>` 是第 2～4 步开会话的次数。

## 判据

| 项 | 期望 |
|---|---|
| 查询的回码与出参 | `diag report: query category 0x1 -> noninvasive 0x0 invasive 0x0`；`Progressions` 会话对应 `0x2` |
| 控制不被调用 | 日志里没有 `diag report: control` 行：支持集合为空，"请求 ∩ 支持"恒为空 |
| 拒绝不出现在正常路径 | 没有 `diag report: query rejected` 与 `diag report: control rejected` 行 |
| 计数 | 停止设备行的 `query` 等于开会话的次数，`control` 为 0，两个 `enabled_*` 为 0，三个 `rejected_*` 为 0 |
| 不起作用 | 开会话与不开会话时，显示与性能没有可观察的差别 |

- 会话触发不了 `Query` 时，按会话打开后读计数行判断：`query` 不增加说明系统没有调，先核对 provider 的名字与 GUID。
- 请求集合为空时 `Control` 不会来，这是本模块"报 0 种类型"的直接结果；`Control` 的判定只在电脑上的单测里覆盖。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 查询的回码与出参满足：开发板实测内核日志有 `diag report: query category 0x1 -> noninvasive 0x0 invasive 0x0` 与 `diag report: query category 0x2 -> noninvasive 0x0 invasive 0x0` 各一行，对应两次开会话 |
| 2026-11-26 | 30.0.1126.737 | 控制不被调用满足：日志里没有 `diag report: control` 行 |
| 2026-11-26 | 30.0.1126.737 | 计数未核对：`diag report counts` 一行只在停止设备时写出，本次上板没有停止设备 |

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/diagrep.c` `gpu-win:driver/diagrep.h` `gpu-win:driver/ddi.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `counts` | 切片 | `KMD-DIAG-DREP:counts` | `—` |

- `unit` 即"电脑上的检查"一表的命令。
- `counts` 是"开发板测试"第 2～5 步：先重启一次 GPU 设备，让计数从这次启动算起；两个 provider 各开一次跟踪会话、停 10 秒后关掉，再重启一次 GPU 设备写出计数行。判两个类别各一行 `query`、出参为 0，没有 `control` 与 `rejected` 行，计数行的 `query` 等于成功打开的会话数，`control`、两个 `enabled_*` 与三个 `rejected_*` 都是 0。"不起作用"一项靠观察，不在切片里。
