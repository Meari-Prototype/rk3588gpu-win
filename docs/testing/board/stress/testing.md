# 压力与启动注入的运行方法与判读

本文件写两个脚本在开发板上的运行方法与失败时取哪些证据。

- 文档号：`TST-BRD-STRES`。

## 运行压力循环

1. 装好要测的驱动包并重启开发板。装法见[首次安装](../../../install/setup/first-install/README.md)。
2. 把脚本复制到开发板：

   ```
   scp tools/board/stress.ps1 <开发板>:C:/rock5t/tmp/stress.ps1
   ```

   结果：板上有了 `C:\rock5t\tmp\stress.ps1`。

3. 在开发板上用管理员 pwsh 7 启动循环：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\stress.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Minutes 30"
   ```

4. 等循环结束。30 分钟的实测是 280 次步骤，约 56 轮（开发板实测）。
5. 看日志末行。结果：`stress done <时刻> runs 280 fails 0`；控制台最后一行同时给出 `RESULT runs=280 fails=0`。
6. 有 `FAIL` 行时，打开它写的文件，看失败的步骤与完整输出。
7. 取回证据。清单见本文件"失败时取哪些证据"一节。

> 注意：日志每次运行覆盖。要留上一次的结果，先改名或换 `-Log`。

- 压力脚本不写逐步骤进度：运行期间日志只有开始行与失败行，出现 `stress done` 行表示结束。脚本不给测试程序设超时，程序停止响应时只能结束整个循环。
- 等待期间 ssh 不通时停止等待，按[安装与恢复](../../../install/setup/recovery/README.md)处理；等开机用 `bash tools/board/reboot-wait.sh wait 280`，仍返回 `TIMEOUT` 时用 Linkr 截图看画面。

## 运行启动失败注入

1. 装好驱动包并重启。包要支持 `StartFailAt`；旧包忽略这个开关，脚本报 `failed_as_expected=0`。
2. 复制脚本到开发板：

   ```
   scp tools/board/startfail.ps1 <开发板>:C:/rock5t/tmp/startfail.ps1
   ```

3. 全部注入点各运行一次：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\startfail.ps1 -Smoke C:\rock5t\drivers\rk3588gpu\<版本>\kmtsmoke-arm64.exe"
   ```

   结果：每个点一行 `RESULT point=…`，末行 `RESULT points=10 pass=10 fail=0`。10 个点约 3 分钟（开发板实测）。

4. 读 `summary.txt`，按[参考](reference.md)里的五条判据逐点核对。
5. 让最深的注入点连续运行 5 轮，看池与线程数：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\startfail.ps1 -Smoke <包>\kmtsmoke-arm64.exe -Points 8 -Cycles 5 -Out C:\rock5t\tmp\startfail-p8"
   ```

   结果：`RESULT points=1 pass=1 fail=0`；每个点前后各一行 `METRICS`。

6. 确认收尾。结果：`summary.txt` 有 `cleanup: StartFailAt present 0, device status OK`。
7. 运行一次回归，确认功能没有被撤销路径带坏。
8. 桌面通常改由 WARP 合成。按[安装与恢复](../../../install/setup/recovery/README.md)重启虚拟显示器设备。

> 警告：`-Broken` 让撤销进 BROKEN。每个注入点因此永久占用 4 MB 连续内存到重启。运行完成先重启开发板，再做回归。

> 注意：脚本被强行结束或开发板蓝屏时，`StartFailAt` 会留在注册表。下一次开机的第一次 `StartDevice` 会把它按 0 处理并写一行
> `left over from the previous boot: ignored`，不会让这台机器每次开机都启动失败；同一次开机内重写值并重启 GPU 设备照常注入。
> 要清掉这个值（或换了驱动之后不再用同一个注入点）时，按下面做：
>
> ```
> reg delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v StartFailAt /f
> pnputil /disable-device ACPI\RKCP3005\0
> pnputil /enable-device ACPI\RKCP3005\0
> ```

## 失败时取哪些证据

| 脚本 | 证据 | 位置 |
|---|---|---|
| 压力 | 汇总日志与 `-fail` 文件 | `-Log` 指定的文件及同目录 |
| 压力 | 内核日志；运行得久时带轮转出的 `.1` | `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` |
| 压力 | 桌面截图 | Linkr |
| 注入 | 整个 `-Out` 目录 | 缺省 `C:\rock5t\tmp\startfail` |
| 注入 | 内核日志全文 | `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` |
| 注入 | 桌面截图 | Linkr |

- `fetch-logs.ps1` 收集 `C:\rock5t\gpu\logs\` 与系统状态，不含 `C:\rock5t\tmp\`。
- 两个脚本的输出在 `C:\rock5t\tmp\` 下，用 scp 拷回电脑。
- 压力运行得久时内核日志会轮转，取回时两个文件都要带上（开发板实测）。
- 注入的 `inject.log` 与 `recover.log` 已按轮转拼好。
- 先看哪个文件：压力看 `-fail` 文件里的 `SMOKE-` 与 `TEST` 行；注入看 `result.txt` 的 `status=`、`state=`、`ddi=` 与 `pnp_` 字段。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-17 | 0.0.1017.427 | 594 MHz 缺省档，30 分钟压力 280 次步骤 0 失败 |
| 2026-10-17 | 0.0.1017.427 | 750 MHz 档，10 分钟 97 次步骤 2 失败，都是 `smoke-long` |
| 2026-10-17 | 0.0.1017.851 | 10 个注入点各一次，`RESULT points=10 pass=10 fail=0` |
| 2026-10-17 | 0.0.1017.851 | 点 8 运行 5 轮，`RESULT points=1 pass=1 fail=0`；结束时 `rRKG=6656B/8`、`threads=1464`，低于开始的 64528B/515 与 1787 |
| 2026-10-17 | 0.0.1017.1041 | 10 个注入点复测，`RESULT points=10 pass=10 fail=0` |
| 2026-10-23 | 0.0.1022.2300 | 750 MHz 档，30 分钟压力 280 次步骤 0 失败 |
| 2026-10-23 | 0.0.1023.120 | 10 分钟压力 95 次步骤 0 失败 |
| 2026-11-06 | 30.0.1106.355 | 30 分钟压力 305 次步骤 0 失败，没有蓝屏；`vkgfx` 一步用 0.0.1105.2337 包里的旧版，新版的 16 位用例在这个包的 Vulkan 驱动上断言 |
| 2026-12-12 | 30.26.1212.1450 | 注入的 BROKEN 路径由切片 `KMD-LC-START:broken-recover` 判过一次，全项通过：`RESULT point=6 failed_as_expected=1 problem=43 unwind_errors=0 recovered=1 smoke=PASS cycles=1/1 pass=1`，随后整板重启回到 Windows（等 88 s，会话 1 已登录）。内核日志三段：`W start device: fault injection StartFailAt 6 (after fw start) + simulated teardown timeout`，`E BROKEN: start device failed. Pool kept (cpu=FFFFF6F186C00000 pa=00000000ee7b0000 used 0xe9000), GPU registers no longer touched, power left as is: reboot required`，重启后 `I start device: leftover GPU state cleared: CLEAN after the soft reset (MCU_STATUS 0, GPU_STATUS 00000000)` 与 `I start device: OK (rk3588gpu 30.26.1212.1450: … HwState FW_RUNNING, engine READY)`；`cleanup: StartFailAt present 0, device status OK`。出处 `20261212-1457-board-run/summary.txt` 第 84～99 行（日志不入库） |

- 压力与注入证明的特性结论写在对应模块的 testing.md：[电源与时钟](../../../kmd/power/clock-rate/testing.md)、[启动、停止与撤销](../../../kmd/lifecycle/start-stop/testing.md)。
- `-Broken` 的 BROKEN 路径由[启动、停止与撤销](../../../kmd/lifecycle/start-stop/testing.md)模块的切片 `KMD-LC-START:broken-recover` 判：它从驱动包根运行 `startfail.ps1 -Points 6 -Broken`，随后整板重启。这一段不再另写切片：`-Broken` 与压力运行器用的是同一个 `startfail.ps1`，BROKEN 只是它的第四个注入点，切片已经把它与重启后的恢复一起判了（读数见上表最后一行）。
