# 热更新流程与检查的测试

本文件写电脑上的单测、板上检查脚本的命令与输出，以及验证记录。判据与流程见 [README.md](README.md)。

- 文档号：`INS-HU-PROC`。

## 离线校验与判定规则

`install-resident.ps1` 中的 `Get-HotUpdatePlan`、`Get-StartOkCount`、`Get-StartOkReadPlan`、`Get-StartOkFileCount`、`Get-KernelStartOkCount`、`Format-HotUpdateRow` 均为纯函数，可按开发板原文输入做离线校验：

| 输入 | 期望 |
|---|---|
| 装前版本与包版本不同 | 版本不是本包：重启设备，不重启系统 |
| `add-driver` 之后的版本仍是装前版本 | 同上 |
| 本脚本重启之后的版本等于包版本、日志里没有 `start device: OK` | 版本对、日志没多：仍要重启设备 |
| 上面再加一行开发板上真有的 `start device: OK` | 版本对、日志多一条：不重启设备、不重启系统 |
| `GpuDisplay` 改过 | 重启设备一次 |
| 装前已有 `DisableAutoAcpiPostDeivce` 不是 0，但 `install-gpu` 运行过 | 不判重启系统（`install-gpu` 已在 `add-driver` 之前把值核到目标，设备启动时读到它） |
| 换过 ACPI 表且 `install-gpu` 回 3010 | 结果行 `reboot (...)` 带两条原因 |

- 假包上运行 `install-resident.ps1 -DryRun` 输出 `hotupdate would judge (...)`。
- 检查脚本 `tools\board\hot-update-check.ps1` 的判定函数同样为纯函数，覆盖交回行的三种结果（正常交回、两口都亮按设计拒绝、其它拒绝）、四类失败行、`stop device: disp leaks:` 的三个计数与 `start device: OK (` 的条数。

## 板上的一次升级切片

`board-checks.psd1` 的 `upgrade-once` 切片只读最近一次升级留下的证据，不在切片里再装一次包：

- 最新的 `C:\rock5t\gpu\logs\resident-*.log` 要有 `kmd installed … no extra restart` 与 `hotupdate no-reboot`，没有 `REBOOT PENDING`。
- 最新的 `install-*.log` 里 `POST device switch: DisableAutoAcpiPostDeivce` 的目标值由读到的 `Parameters\GpuDisplay` 推出：非 0（显示配置，缺省）要 0，0（只渲染）要 1。安装日志不得出现与它相反的那一行（切片输出 `INST-SWITCH-OK 1`）。
- 当前的 `DisableAutoAcpiPostDeivce` 是 REG_DWORD，且等于同一个目标值（切片输出 `SWITCH-WANT <值>` 与 `SWITCH-OK 1`）。
- 包里的 `display-topo.ps1 -Mode query` 输出里没有 `ROOT\BASICDISPLAY`。
- 切片再运行一次 `hot-update-check.ps1 -InstallLog <最新的 resident 日志> -Package <包目录>`，末行 `RESULT pass=<n> fail=0`。

## 上板检查脚本 hot-update-check.ps1
一次升级之后，脚本在板上核对下表的项。每项一行英文 `HOTUPD <key>=<value>`，末行 `RESULT pass=<n> fail=<n>`。有失败项时退出码 1。

脚本随驱动包进包根，`install-resident.ps1` 第 7 步把它拷到 `C:\rock5t\gpu\tools\`（`tools\build.ps1`）。

| 读什么 | 键 | 判据 |
|---|---|---|
| 升级前的设备状态、版本、`oem*.inf` | `before.state`、`before.version`、`before.inf` | 只记录，不判。`-InstallLog` 指定 `resident-*.log` 时取它装之前那一条设备状态行；没给时自动选最新的 `resident-*.log`。指定其它安装日志或读不到时写 `unknown` 并带原因 |
| 升级后的同样三项 | `after.state`、`after.version`、`after.inf` | 状态 `OK` 且问题码 0；版本等于包 INF 的 `DriverVer`（不给 `-Package` 时不判）；INF 是 `oem<n>.inf` |
| 驱动日志窗口 | `kernel.window`、`kernel.handback`、`kernel.not-post-display`、`kernel.leaked-on-purpose`、`kernel.context-kept`、`kernel.standby-not-confirmed`、`kernel.stop-summary`、`kernel.start-device` | 从安装标记读到尾，覆盖其间每段停启；正常交回或两个口都亮时按设计拒绝交回可通过；其它拒绝失败；无交回回调记 INFO；四类失败行各为 0；`stop device: disp leaks:` 的扫描块与显示上下文两个计数为 0（第三个计数只记录）；至少一条 `start device: OK (` |
| dwm 进程里本包目录的用户态驱动实体 | `dwm.modules`、`dwm.module`、`dwm.umd`、`dwm.pinned` | `dwm.umd` 通过的条件是本包驱动库目录的 `rk3588gpu_umd_arm64.dll` 已在 dwm 里。别的目录的同名实体每个目录记一行 `dwm.pinned`，只记录、不判 |
| dwm 的帧呈现计数 | `dwm.presents` | 在会话 1 显示固定深灰静止窗口 3 秒，比较前后的 `gpudiag disp` `present calls`；增长大于 0 通过。读数或会话 1 任务不可用时记 `n/a` 和原因，不判失败 |

- 用户态驱动是 ARM64X 垫片，按自己目录的全路径装载同目录的 `rk3588gpu_umd_arm64.dll`。实体把自己钉在进程里，旧目录那份要等 dwm 重开才卸载；旧件留着不是升级失败。
- 只有旧目录、没有本包目录的实体时才判失败：设备重建后 dwm 还在用旧包的驱动。
- 包目录由 `DEVPKEY_Device_DriverInfPath` 的 `oem<n>.inf` 到 `Get-WindowsDriver -Online` 里查。读不到时只判形状：任一实体所在目录是 `DriverStore\FileRepository\rk3588gpu(-mcdm).inf_arm64_<哈希>` 即通过，值里写明"只判形状"。
- `-Package` 给的包根没有 INF：普通变体的 INF 在 `wddm\rk3588gpu.inf`，只计算变体在 `mcdm\`，虚拟显示器在 `idd\idd\`。脚本先识别 `wddm\rk3588gpu.inf`，其次按路径顺序识别任意 `*.inf`；老布局（INF 在包根）也照读。
- `install-resident.ps1` 在 add-driver 前写 `klog mark <字节长度> <NTFS File ID>`。给 `-InstallLog` 时检查脚本从该位置读到日志尾，覆盖其间每一段停止与启动，交回行可在任一段出现；一次轮转时先读 `.log.1` 的标记尾，再读当前日志。读不到有效标记时退回旧窗口取法，并在 `kernel.window` 写出原因。给 `-Since <分钟>` 仅在没有可用标记时按日志行首秒数截取。
- 不给 `-InstallLog` 时，前一态与内核日志标记都从最新的 `resident-*.log` 取。`install-gpu` 自身日志不是 resident 日志，不能提供装前状态；指定它时 `before.*` 写 `unknown` 和原因。同一进程里设备已经是升级后的状态，现读一次只会得到同一个值。
- 复制模式下第二个口本来就在待机，驱动写 `port 1 was already in standby before the close`。这一行不是失败行。
- 第一次关没读到待机回执时驱动写 `port 1 standby was not confirmed by the close`。再关一次读到就正常释放，这一行只记个数。
- 判失败只识别 `port 1 standby still NOT confirmed after the second close`。它表示两次都没读到回执，扫描块被留下。
- 交回行的正常格式是 `disp.post: stop+release: target <入参> -> keep port <保留口> (<规则>)`。两个口都连接且驱动写 `keep port none (both ports are lit;...)` 时是按设计拒绝，记为通过并说明 `StopDevice` 清理两个口。
- 旧串 `is not the POST display` 与其它 `keep port none (` 拒绝行判失败。窗口内没有拒绝行也没有交回调用计数时记 `INFO`，表示系统这次没有调用交回入口。
- `dwm.presents` 在会话 1 用一次性交互计划任务显示窗口；计划任务隐藏 PowerShell 宿主，只显示测试窗体。窗口客户区为 256×256，左上角屏幕坐标 (64,64)，置顶，纯 `0x404040` 深灰，无文字、图形或动画，保持 3 秒后关闭。脚本在开窗前读 `gpudiag disp`，关闭后等 1 秒再读；`present calls` 增长才通过。计划任务或任一读数不可用时给 `n/a` 与原因，不算失败。
- `-Loop <N>` 每 20 s 重启一次设备，每轮记 `\Memory\Pool Nonpaged Bytes`（键 `loop.<轮>`）。每轮都比前一轮高时判失败，写在键 `loop.pool-nonpaged`。
- 某一轮两个计数器都读不到时 `loop.<轮>` 写 `n/a`；没有读到值的那一轮不参与走势判断。
- `-LoopGapSec` 给得比 20 s 小时按 20 s 运行。20 s 是防闪烁的下限。
- 装 Driver Verifier 后运行 `-Loop 10`：不蓝屏，末行 `RESULT fail=0`，非分页池的用量不逐轮增长。

命令（板上，管理员 pwsh 7）：

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -InstallLog C:\rock5t\gpu\logs\resident-<时间>.log -Package C:\rock5t\drivers\rk3588gpu\<版本>
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -InstallLog C:\rock5t\gpu\logs\resident-<时间>.log -Loop 10
pwsh -NoProfile -File C:\rock5t\gpu\tools\hot-update-check.ps1 -DryRun
```

结果：每项一行 `HOTUPD ...`，包括 `dwm.presents`；不可读时该项为 `n/a` 并说明原因。正常交回例子如 `HOTUPD kernel.handback=[  228.862616] I disp.post: stop+release: target 1 -> keep port 0 (clone: fall back to the first port): ...`，末行 `RESULT pass=<n> fail=<n>`。

> 注意：`-Loop` 每轮让设备停一次、启动一次，画面黑约 2 s。轮间隔 20 s 是防闪烁的下限，不要改小。

## 板上的一次升级输出什么样

1. 装包：`install-resident.ps1` 的 `kmd` 行要么 `no extra restart`，要么 `device restarted`。
2. 结果行：`hotupdate no-reboot (...)`；从已是长期 GPU 显示的包升级时不该出现 `REBOOT PENDING`。
3. 内核日志：交回与保留口那几行按[状态交回](../../../display/boot-bugcheck/stop-handback/README.md)的判据看。
4. 长寿命进程：设备重启后 dwm 载入的 D3D 用户态驱动来自新目录，见[用户态驱动按目录载入](../umd-reload/README.md)。
5. 检查：`hot-update-check.ps1` 的末行 `RESULT fail=0`，`kernel.handback` 通过，`dwm.umd` 的包目录是本包且本包目录的实体已在，`dwm.presents` 增长；旧目录只出现在 `dwm.pinned` 行里。给这次升级的 `resident-*.log`（或不给参数由脚本自动选最新文件），`before.*` 才有装前值。

> 注意：设备重启期间画面黑约 2 s。反复重启设备的循环每轮间隔不少于 20 s，见[开发板脚本](../../../testing/helpers/board-scripts/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | `0.0.1027.34` | `kmd` 行 `no extra restart`，`hotupdate no-reboot (version … and start device: OK 41 -> 42)`；`hot-update-check.ps1` 的 `kernel.handback` 通过，`dwm.presents` 增长 |
| 2026-11-01 | `0.0.1101.9` | 原地升级与只重启设备各一次：`hotupdate no-reboot (version 0.0.1101.9 and start device: OK 0 -> 1)`；`hot-update-check.ps1` `RESULT pass=12 fail=0`（只重启设备的一次 `pass=11`），`dwm.presents` 增长 68～74；长时 D3D11 窗口的探针收到移除并重建成功 |
