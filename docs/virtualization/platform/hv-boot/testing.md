# 一次性启动与回退的测试

本文件写本模块的自测命令、板上如何运行、每一步检查哪些输出，以及验证记录。子命令与核对表见 [reference.md](reference.md)，启动失败时怎么办见 [troubleshooting.md](troubleshooting.md)。

## 主机自测

在电脑上核对命令对不对时用 `-WhatIf`，它不读启动项存储、不写文件：

```
pwsh -NoProfile -File tools\board\hv-boot.ps1 arm -WhatIf
```

结果：只打 `WHATIF` 行与一行 `NOTE whatif does not read the store, guids are placeholders`，GUID 的位置打 `<original-guid>`、`<probe-guid>`，见 `Invoke-Arm`（`tools/board/hv-boot.ps1`）。

离线回归通过 `-BcdeditCommand` 注入假 `bcdedit`、通过 `-StateFile` 与 JSON 启动项存储替身模拟各起点，并用 `-FeatureState` 注入组件状态，不读写真实的启动项、不依赖本机装没装 Hyper-V。

假存储是 JSON，包含三个顶层字段：`next`（下一次 `/copy` 生成的序号）、`current`（本次开机所用的 GUID，缺省取 `{bootmgr}` 的 `default`）与 `entries`（键为真实 GUID，`{bootmgr}` 与 `{fwbootmgr}` 为保留别名）。覆盖七个起点：

| 样例 | 起点 |
|---|---|
| `current-auto` | 原启动项的 `hypervisorlaunchtype` 是 `Auto`（组件启用之后的形状），没有 `rk-hv-probe`，没有一次性启动项 |
| `current-off` | 同上，值已是 `Off` |
| `current-none` | 原启动项里没有 `hypervisorlaunchtype` 这个值 |
| `probe-present` | 有 `rk-hv-probe`（`Auto`），`{bootmgr}` 的 `bootsequence` 指向它 |
| `probe-in-displayorder` | 同上，并且 `rk-hv-probe` 在显示顺序里 |
| `probe-uppercase-bootsequence` | 同 `probe-present`，但启动项的标识符是小写、`bootsequence` 是大写，用来核对 GUID 比较不区分大小写 |
| `booted-from-probe` | 从 `rk-hv-probe` 开机那一次：`current` 指向探针项（`Auto`），`default` 指向原启动项（`Off`），没有 `bootsequence`。照板上 `4-bcd-hv.txt` 的形状写 |

故障注入环境变量：`HV_BOOT_FAKE_IGNORE` 让指定的命令返回成功但不改存储，`HV_BOOT_FAKE_FAIL=1` 让所有命令返回退出码 1，`HV_BOOT_FAKE_NO_CURRENT=1` 只让 `/enum {current}` 返回退出码 1。

| 情形 | 判据 |
|---|---|
| `prepare` → `arm` → `disarm` → `cleanup` 一轮 | 每一步之后核对存储与状态文件，都对上 |
| 状态文件记原启动项的 GUID | `version` 为 `2`，`originalId` 是 GUID，`STATE` 行与 `DONE prepare` 行都带它 |
| 状态文件的版本 | `version 1` 打一行 `INFO state-file version=1 original-id=<GUID> from=bootmgr-default`，`arm` 仍然按 `{bootmgr}` 的 `default` 复制；版本不是 1 或 2 时 `FAIL state-file version=<值> expected=1 or 2`；`originalId` 写成别名时 `FAIL state-file originalId=…` |
| 从探针项开机 | `status` 报 `from=probe`、原启动项 `Off`、不打警告；`prepare` 与 `arm` 停下；`cleanup` 只改原启动项 |
| `{current}` 解析不到 | `status` 的 `current` 行写 `unreadable`、`RESULT` 的 `from=unknown`；`cleanup` 正常执行完毕；`prepare` 停下 |
| 组件状态与警告 | 原启动项不是 `Off` 且组件是 `enabled` 时打一行 `HVBOOT warn`，位置在 `boot` 行之后、`RESULT` 之前；组件是 `disabled`、`unknown`，或原启动项是 `Off` 时不打 |
| `arm` 运行两次 | 不重复建启动项，GUID 不变，输出里没有 `/copy` 行 |
| 原值是"没有这个值" | `cleanup` 删掉这个值，不写 `Off` |
| 写进去但读回不一致 | 退出码 1，末行 `FAIL <步骤>-verify` |
| `-WhatIf` | 一个字节都不写，`bcdedit` 一次都不调用，`arm` 的复制用 `<original-guid>` |
| 元素名被本地化 | 仍只按值找到 `rk-hv-probe`，`arm` 复用这个启动项，不另建一个 |

## 开发板测试

工具：`tools\board\hv-boot.ps1`，重启用 `tools\board\reboot-wait.sh`。

1. 把脚本拷到板上 `C:\rock5t\tmp\`。
2. 启用可选组件，再重启一次，等组件安装完成。

   ```
   DISM /Online /Enable-Feature /All /FeatureName:Microsoft-Hyper-V /NoRestart
   tools/board/reboot-wait.sh reboot
   tools/board/reboot-wait.sh wait 600
   ```

   结果：退出码 0，回到 Windows。组件安装会在这次开机里把当前启动项改成 `Auto`（开发板实测）。
3. 看现状。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
   ```

   结果：六行 `HVBOOT` 之后一行 `RESULT`。没有探针项时逐项行是 `HVBOOT probe entries=0 id=none launchtype=none`，`RESULT` 的 `probe=0`。这一次原启动项通常是 `Auto`，于是 `RESULT original=Auto current=Auto probe=0 bootsequence=none from=original`，并多一行 `HVBOOT warn next-boot=hypervisor original=Auto feature=enabled`。此时没有状态文件，那一行是 `HVBOOT state-file missing`，见 `Invoke-Status` 与 `Get-StateText`（`tools/board/hv-boot.ps1`）。
4. 运行 `prepare`，把原启动项的 GUID 与原值记进状态文件，再把它设成 `Off`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 prepare
   ```

   结果：`STATE original=<原值> id=<GUID> file=C:\rock5t\virt\hv-boot-state.json`、`CHECK original-launchtype=Off ok`、末行 `DONE prepare original=<原值> id=<GUID> original-launchtype=Off`。
5. 运行 `arm`，建 `rk-hv-probe` 启动项并设为一次性启动项。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 arm
   ```

   结果：`RUN bcdedit.exe /copy <原启动项 GUID> /d rk-hv-probe`；末行 `DONE arm probe=<GUID> launchtype=Auto bootsequence=<GUID>`，两个 GUID 相同。
6. 重启并等结果。

   ```
   tools/board/reboot-wait.sh reboot
   tools/board/reboot-wait.sh wait 600
   ```

   结果：退出码 0 表示回到 Windows，2 表示进了 Armbian，退出码的含义见 `tools/board/reboot-wait.sh` 开头的用法说明。
7. 看这一次启动之后的状态。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
   ```

   结果：`HVBOOT boot from=probe current-id=<探针项 GUID> original-id=<原启动项 GUID>`；`HVBOOT current … launchtype=Auto`（当前项就是探针项）；`HVBOOT original … launchtype=Off`；`bootsequence=none`；末行 `RESULT original=Off current=Auto probe=1 bootsequence=none from=probe`；没有 `HVBOOT warn` 行。
8. 再运行一次探针，核对这两行。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\4-probe-hv.txt
   ```

   结果：`PROBE bcd-boot-entry probe` 与 `PROBE bcd-original-launchtype Off`（开发板实测）。
9. 收尾时先运行 `cleanup`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 cleanup
   ```

   结果：末行 `DONE cleanup current=<原值> probe=none`，状态文件已删。这一步改的是原启动项，不是本次开机的探针项。
10. 再运行一次 `status`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
   ```

   结果：`probe entries=0`，状态行是 `state-file missing`，见 `Get-StateText`（`tools/board/hv-boot.ps1`）。

看什么：

| 行 | 判据 |
|---|---|
| `HVBOOT boot from=` | 本次从哪一项开机。从探针项开机那一次必须是 `from=probe`，平时是 `from=original` |
| `HVBOOT original` | 原启动项的值。`prepare` 之后是 `Off`；组件安装若又把它改回 `Auto`，这里就是 `Auto` |
| `HVBOOT warn next-boot=hypervisor` | 有这一行说明下一次开机会开虚拟机监控程序。原启动项是 `Off` 时不该有 |
| `STATE original=`、`DONE prepare` | 原值记下来了，`id=` 是原启动项的 GUID |
| `DONE prepare … original-launchtype=Off` | `prepare` 做完后原启动项是 `Off` |
| `DONE arm` | `bootsequence` 指向 `rk-hv-probe`，原启动项仍是 `Off` |
| 重启后 `status` | `bootsequence=none` 说明一次性启动项按预期用完；`from=probe` 与 `original=Off` 说明这次从探针项开机、原启动项没被改 |
| `DONE cleanup`、`probe entries=0` | 启动项与状态文件都清掉了，原启动项回到原值 |
| 任何一个 `FAIL <步骤>` | 停下，按 [troubleshooting.md](troubleshooting.md) 的对应行处理 |

> 警告：开虚拟机监控程序的那次启动可能画面停止响应或蓝屏。出事按 [troubleshooting.md](troubleshooting.md) 恢复；画面停止响应时要有人手动断电再上电。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 0.0.1028.2326 | `prepare` 通过（`DONE prepare original=none current=Off`）。之后重启完成组件安装，系统把 `{current}` 改成 `Auto`，手工改回 `Off`。 |
| 2026-10-29 | 0.0.1028.2326 | `arm` 通过，`DONE arm` 的两个 GUID 相同。重启 76 秒进桌面，监控程序起来，`bootsequence=none`，原来的启动项（这次开机显示为 `{default}`）仍是 `Off`。这次开机里 `status` 把探针启动项当成 `{current}`，报 `current=Auto`，与第 6 步的预期不同（脚本已修正）。监控程序下回归只有 `T4b-6` 失败，是回归判据的问题。普通重启 62 秒回到原来的启动项，`hypervisor absent`。组件保留，没有运行 `cleanup`，探针启动项与状态文件留着。 |
