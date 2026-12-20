# 恢复脚本的测试

本文件写单元测试覆盖什么、开发板上怎么验，以及验证记录。运行入口见 [README.md](README.md)。

- 文档号：`INS-SET-RECOV`。

## 离线校验规则

| 组名 | 覆盖内容 |
|---|---|
| 缺省拒绝名单一致 | 取 `tools/build.ps1` 的 `$denyText` 与 `tools/resident-recover.ps1` 的 `$DefaultDeny` 比较。判据：两份逐字节相同，`umd-on` 写回的正是包里带的那一份 |
| 拒绝名单的两种内容 | 用单行 `*` 与缺省内容各造一份文件，核对 `-Mode umd-off` 与 `umd-on` 的写回内容。判据：`*` 拒所有进程，缺省内容只留注释头、不拦进程 |
| 不在场记录 | 取出 `Get-NotPresentNote`，并核 `Show-Status` 调用它。判据：`Present False`、`Unknown`、问题码 45 得到 `not-present PnP record: ...`；在场设备返回空 |

- `recover.sh` 与 `recover-disable-mcdm.sh` 没有电脑上的单元测试：它们要挂载真实的 Windows 卷。判据以开发板上的步骤为准。

## 开发板测试

1. 在 Windows 上运行 `pwsh -NoProfile -File C:\rock5t\gpu\tools\resident-recover.ps1 -Mode status`。结果：打印两个开关、GPU 与 HDMI 显示设备、拒绝名单文件内容、虚拟显示器节点与 dwm 进程。
2. 运行 `-Mode umd-off`。结果：拒绝名单文件变成一行 `*`，新的 dwm 日志里没有 `ACCEPT process dwm.exe`；内置放行的探针被拒，日志写 `REJECT process <程序> (denied by *, from file)`。
3. 运行 `-Mode umd-on`。结果：拒绝名单文件恢复包里的内容，dwm 日志有 `ACCEPT process dwm.exe (default)`，桌面回到 GPU 合成。
4. 运行 `-Mode idd-disable` 与 `-Mode idd-enable`。结果：停用后设备问题码 22，启用后打印 `now: status OK`。
5. Windows 开不了机时，在 Armbian 里运行 `recover.sh status`、再 `pull-logs`。结果：`pull-logs` 末行 `OUT=<目录>`，目录里有 `status.txt` 与 `SHA256SUMS`。
6. 怀疑驱动无法启动时运行 `recover.sh disable-driver`。结果：打印 `disabled <路径> -> rk3588gpu.sys.disabled-<时间>`，`status` 能看到改名后的文件；用 `enable-driver` 可改回。

判据：

| 项 | 要的结果 |
|---|---|
| `umd-off` | 拒绝名单文件为一行 `*`；新 dwm 不打开本驱动；内置放行的探针被拒 |
| `umd-on` | 拒绝名单文件恢复；dwm 回到 `ACCEPT process dwm.exe`；桌面正常 |
| `idd-disable` | 设备问题码 22；没有设备时以 0 结束 |
| `idd-enable` | 打印 `now: status OK`，问题码不是 22 |
| `recover.sh status` | 打印挂载状态、表头、驱动文件、内核日志末 60 行 |
| `recover.sh disable-driver` | 打印改名后的文件名；Windows 启动后设备报无驱动 |
| `recover.sh remove-ssdt` | 表被挪到备份目录；不是本项目的表时拒绝，`--force` 才挪 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | `0.0.1021.954` | `-Mode umd-off` 后拒绝名单文件为 `!*`，dwm 不再打开本驱动，内置放行的探针被拒（`REJECT process d3d11probe.exe (denied by !*, from file)`）；`-Mode umd-on` 后拒绝名单文件恢复四项，dwm `ACCEPT process dwm.exe (allowlist: default)`（当时的日志原文；当前输出为 `ACCEPT process dwm.exe (default)`），桌面正常 |
| 2026-10-21 | `0.0.1021.954` | 虚拟显示器既停用又未连接时 `pnputil /enable-device` 回 `The device is not connected`，改用 `Enable-PnpDevice` 启用成功 |
| 2026-10-21 | `0.0.1021.1139` | Armbian 下 `recover.sh disable-driver` 把 `rk3588gpu.sys` 改名为 `rk3588gpu.sys.disabled-<时间>`；Windows 启动后 GPU 设备报 `CM_PROB_DRIVER_FAILED_LOAD` |
