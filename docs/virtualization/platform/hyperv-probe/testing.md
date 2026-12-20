# Hyper-V 状态探针的测试

本文件写探针的自测命令、板上如何运行、每一行检查什么，以及验证记录。输出的每一行怎么写见 [reference.md](reference.md)，读输出时容易走错的四种情况见 [troubleshooting.md](troubleshooting.md)。

## 主机自测

在电脑上按 [reference.md](reference.md#样例目录) 准备样例目录后，用 `-Sample` 直接运行探针核对输出格式，不查系统：

```
pwsh -NoProfile -File tools\board\virt-probe.ps1 -Sample <样例目录>
```

对板上基线快照，输出与板上基线逐行一致，末行 `RESULT hypervisor=absent pvgpu=0`。

离线回归验证覆盖的情形：

| 样例场景 | 覆盖什么 |
|---|---|
| 板上基线快照 | 板上基线的整份快照：系统版本、六个组件停用、当前项为 `Off`、本次从原启动项开机、没有 `rk-hv-probe`、没有一次性启动项、虚拟机监控程序未运行、`{5, 7}`、两个 CPU、没有事件、没有 Hyper-V 模块、两个注册表值都没有。取自开发板实测 |
| `CP 40xx` 十进制原值 | 开发板实测的原文：`CP 40xx` 的值是十进制（`286335522` 打成 `0x0000000011112222`），`EL2 2` 与 `VH 1` 两行分别紧跟各自的 `CP` 行；`CP 4030` 的值超过 32 位、cpu4 的值超过 Int64 也要读得对 |
| 从 `rk-hv-probe` 开机 | 从 `rk-hv-probe` 开机那一次的 bcd 五行：当前项是探针项（`Auto`），`bcd-boot-entry probe`，`bcd-original-launchtype Off`，探针项 `Auto`，没有一次性启动项。取自开发板实测 |
| `hv-probe-entry` | 已经有 `rk-hv-probe` 启动项的取值 |
| `cp-present` | 有 `CP 40xx` 值、能解出 EL2 与 VH 两个字段，表外的值名只打原值 |
| `cp-missing` | 注册表里没有这类值 |
| `cp-short` | 值比 8 字节小，仍补零到 16 位，字段照样解得出 |
| `cp-unparsable` | 一个值解析不出（`0xzzzz`），打 `unparsable`，不打字段行；另一个没有 `0x`、只有十六进制字符（`12ab34`），按十六进制读 |
| `deviceguard-more` | `AvailableSecurityProperties` 为 `{1, 2, 3, 5, 7}` |
| `vmhost-present` | 有 Hyper-V 模块，`Get-VMHost` 与 `Get-VMPartitionableGpu` 都有结果 |
| `vmhost-failed` | 模块在，两个 cmdlet 失败 |
| `events-some` | 有虚拟机监控程序的事件记录 |
| `events-unreadable` | 事件日志读不到 |
| `bcd-unreadable` | `bcdedit` 读不到；缺的那份文本对应的行不打 |

另有一组检查缺文件时整段不打、`RESULT` 行仍然打出，以及每个样例目录都运行一次、末行都是 `RESULT`。

## 开发板测试

工具：`tools\board\virt-probe.ps1`。它只读，不写注册表、不改启动项、不启停设备。

1. 把脚本拷到板上 `C:\rock5t\tmp\`。
2. 以管理员打开 pwsh 7，运行探针，把输出重定向到文件。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\1-baseline.txt
   ```

   结果：每行一个 `PROBE <名字> <值>`，末行 `RESULT hypervisor=<present|absent> pvgpu=<n>`，见 `tools/board/virt-probe.ps1` 的主流程。
3. 在启用可选组件、重启完成安装之后再运行一次，输出存 `2-after-feature.txt`。这一次当前启动项可能已经被组件安装改成 `Auto`（开发板实测）。
4. 在开虚拟机监控程序的那次启动里再运行一次，输出存 `3-hypervisor.txt`。`bcd-boot-entry` 应为 `probe`。
5. 在收尾、删掉 `GpuPv` 之后再运行一次，输出存 `4-final.txt`。

四份输出都放进同一个证据目录。看什么：

| 行 | 看什么 | 判据 |
|---|---|---|
| `PROBE feature-<组件名>` | 六个组件的状态 | 基线是 `disabled`（开发板实测）；启用组件之后 `Microsoft-Hyper-V-All` 与 `Microsoft-Hyper-V` 为 `enabled` |
| `PROBE bcd-current-launchtype` | 本次开机用的那一项的值 | 开发板实测的基线有两种取值：`Off`；`none`，此时那个启动项里没有 `hypervisorlaunchtype` 元素。从 `rk-hv-probe` 开机那一次是 `Auto`，因为那一项就是 `Auto`（开发板实测） |
| `PROBE bcd-boot-entry` | 本次从哪一项开机 | 平时是 `original`；从 `rk-hv-probe` 开机那一次必须是 `probe`（开发板实测）。不是 `probe` 说明 `arm` 设的一次性启动项没生效，或者这次被别人改过启动顺序 |
| `PROBE bcd-original-launchtype` | 原启动项的值 | 从 `rk-hv-probe` 开机那一次必须是 `Off`。`prepare` 把原启动项设成了 `Off`；组件安装之后如果又被改成 `Auto`，这里就是 `Auto`（开发板实测） |
| `PROBE bcd-probe-launchtype` | 一次性启动项里那次启动的开关 | `arm` 之后为 `Auto`；`cleanup` 之后为 `no-entry` |
| `PROBE bcd-bootsequence` | 有没有一次性启动项 | `arm` 之后是一个 GUID，正常启动之后为 `none` |
| `PROBE hypervisor` | 虚拟机监控程序是否在运行 | 基线 `absent`（开发板实测）；开了的那次启动为 `present` |
| `PROBE deviceguard-properties` | 系统认为能不能装虚拟机监控程序 | 基线 `5,7`，缺值 1（开发板实测）；监控程序运行时为 `1,5,7`（开发板实测） |
| `PROBE cpu<n>` | `CP 40xx` 的原值，以及紧跟其后的 `EL2`、`VH` 两行 | 原值一律 `0x` 加 16 位小写十六进制。开发板实测的原文按十进制读：`CP 4020` 是 `0x11112222`、`EL2` 为 2；`CP 4039` 是 `0x10212122`、`VH` 为 1。字段位置按 Arm 体系结构的定义，`EL2` 不为 0 说明有 EL2，`VH` 为 1 说明有 VHE `[推断]` |
| `PROBE event` | 虚拟机监控程序的事件 | 监控程序无法启动时按事件号与提供程序分两类：表的问题、特性缺口。开发板实测：从探针项开机那次有事件号 1、2、129、155、156、165 的记录 |
| `PROBE vmhost`、`PROBE pvgpu<n>` | 虚拟机监控程序与可分区 GPU | 模块不在时写 `vmhost unavailable`，这时 `pvgpu=0` 不能当作"GPU 不能半虚拟化"的结论 |
| `RESULT` | 两个结论字段 | 与逐行取值一致；`deviceguard-properties` 里有没有 1，是这次要查明的那一条 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 0.0.1028.2326 | 基线：组件未启用，`hypervisor absent`。`CP 4020`、`CP 4039` 的值是十进制却带 `0x`；按十进制解，EL2 字段为 2，VH 字段为 1（脚本已修正）。 |
| 2026-10-29 | 0.0.1028.2326 | 从 `rk-hv-probe` 开机：`RESULT hypervisor=present`，事件日志有监控程序 id 1、2、129、155、156、165。`VirtualizationFirmwareEnabled=False` 与 `SecondLevelAddressTranslationExtensions=False` 不影响监控程序起来。`deviceguard-status` 为 2，`deviceguard-services` 为 1。这次开机里 `bcd-current-launchtype` 读到的是探针启动项的 `Auto`；探针已另加 `bcd-original-launchtype` 一行读原来的启动项。 |
