# 探针输出的读法与常见误判

本文列出读 [virt-probe.ps1](../../../../tools/board/virt-probe.ps1) 的输出时容易走错的四种情况，每种写现象、原因、怎么查、怎么看。每一行的取值与判据见 [reference.md](reference.md)，板上步骤见 [testing.md](testing.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `PROBE cpu0 CP 4020 0x286335522`。`0x` 后面一串看着像十六进制 | 这是旧版本的输出。注册表里的值是十进制，`0x` 是旧代码自己加的（开发板实测） | 把 `0x` 后面那串数字当十进制读：`286335522` 是 `0x11112222`，EL2 字段（bits 11:8）为 2（开发板实测）。当十六进制读，`0x286335522` 的 bits 11:8 是 5，EL2 没有 5 这个取值 | 用现在这份探针重跑：输出一律 `0x` 加 16 位小写十六进制，另有两行 `PROBE cpu0 EL2 <值>` 与 `PROBE cpu0 VH <值>`。旧输出按十进制作为判断依据，不要按十六进制 |
| `PROBE bcd-current-launchtype Auto`，可 `PROBE hypervisor absent` | 这次就是从 `rk-hv-probe` 启动项开的机。那一项本来就是 `Auto`，本次开机里它成了当前项，原来的启动项变成 `{default}`，值是 `Off`（开发板实测） | 看 `PROBE bcd-boot-entry` 与 `PROBE bcd-original-launchtype` 两行。`bcd-boot-entry probe` 说明本次是从探针项开机，`bcd-original-launchtype` 才是原启动项的值 | `Auto` 不代表下一次开机会开虚拟机监控程序。按 `bcd-original-launchtype` 判：它是 `Off`，下一次正常启动就不会开。`hypervisor absent` 要另找原因，先看 `event` 段的事件号 |
| `PROBE vmhost unavailable`，`RESULT … pvgpu=0` | 板上没有 Hyper-V 的 PowerShell 模块。组件没启用时就是这样，装上模块但没重启也会这样 | 看 `PROBE feature-Microsoft-Hyper-V` 是 `enabled` 还是 `disabled`；`Get-Module -ListAvailable Hyper-V` 有没有结果 | 这个结果不能说明"GPU 不能半虚拟化"。`pvgpu=0` 只是没查到清单，先启用组件、重启，再跑一次探针 |
| `PROBE` 行之间混进一行本地化文字，例如 `??: ??"Get-VMPartitionableGpu" ????This cmdlet is deprecated. Please use Get-VMHostPartitionableGpu instead.` | 旧版本没有关 `Get-VMPartitionableGpu` 的弃用警告，PowerShell 把警告写进了标准输出（开发板实测） | 那一行的开头是 `??: ??`，不是 `PROBE` | 用现在这份探针重跑：两条 cmdlet 与 `Import-Module` 都带 `-WarningAction SilentlyContinue`。按行首 `PROBE ` 取字段时，这类行本来就会被跳过 |

## 取结论时按哪一行

- 虚拟机监控程序这次开没开：`PROBE hypervisor` 与末行 `RESULT`。
- 下一次正常启动会不会开：看 `PROBE bcd-original-launchtype`，不看 `PROBE bcd-current-launchtype`。两者在从探针项开机时不一样（开发板实测）。
- GPU 能不能半虚拟化：看 `PROBE pvgpu<n>` 与 `PROBE vmhost`。`vmhost unavailable` 或 `pvgpu none` 都要先排除组件与驱动开关，再下结论。
