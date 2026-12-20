# 恢复脚本的排障

本文件写出现哪种故障时用哪个恢复命令，以及做完怎样确认。

- 文档号：`INS-SET-RECOV`。

## 什么时候用 recover.sh

- 蓝屏后开发板自动重启，缺省启动项是 Armbian，Windows 无法启动。
- 整机停止响应（总线挂死）时没有看门狗，要断电重上电；之后也会进 Armbian。
- Windows 能启动时不用它：这时用 `resident-recover.ps1`。

## 出了什么问题用哪个命令

| 出了什么问题 | 用哪个模式或命令 | 做完怎样确认 |
|---|---|---|
| dwm 在 D3D 用户态驱动里崩溃循环 | `resident-recover.ps1 -Mode umd-off` | 新 dwm 的日志里没有 `ACCEPT process dwm.exe` |
| 停用的虚拟显示器无法启动 | `resident-recover.ps1 -Mode idd-enable` | 打印 `now: status OK`，问题码不是 22 |
| 虚拟显示器状态不对，要停掉 | `resident-recover.ps1 -Mode idd-disable` | `status` 里虚拟显示器问题码 22；显示器集合不再包含它 |
| 撤销 `umd-off` | `resident-recover.ps1 -Mode umd-on`，可加 `-PackageDir <驱动包>` | 日志有 `ACCEPT process dwm.exe (default)`，桌面回到 GPU 合成 |
| 桌面还能用，要看现状 | `resident-recover.ps1 -Mode status` | 打印两个开关、GPU 与 HDMI 显示设备、`rk3588disp` 的 `Start`、拒绝名单文件内容、虚拟显示器节点、dwm 进程 |
| Windows 开不了机，先留证据 | Armbian 下 `recover.sh status`，再 `pull-logs` | `pull-logs` 末行 `OUT=<目录>`；目录里有 `status.txt` 与 `SHA256SUMS` |
| 怀疑驱动使系统无法启动 | `recover.sh disable-driver` | 打印 `disabled <路径> -> rk3588gpu.sys.disabled-<时间>`；`status` 里能看到改名后的文件 |
| 怀疑测试 ACPI 表使系统无法启动 | `recover.sh remove-ssdt` | 打印 `moved <表> -> .../ACPITABL.DAT.removed-<时间>`；下次启动 Windows 没有 GPU 设备 |
| 只计算变体的驱动包使系统无法启动 | `recover-disable-mcdm.sh --force-rw` | 打印 `renamed N file(s)`；Windows 启动后设备报 Code 39，或退回 KMDF 留档包 |
| 桌面全黑，但 ssh 还能连上 | 先 `resident-recover.ps1 -Mode status`，按打印的现状选上面的模式 | 见对应的一行 |
| 以上都不行，退回只计算配置 | 见下一节 | 见下一节 |

## 退回只计算配置

1. 停用虚拟显示器（新包没有它时这条只打印 `no RK3588IDD device present`，以 0 结束）。

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\resident-recover.ps1 -Mode idd-disable
   ```

2. 安装只计算变体。

   ```
   pwsh -NoProfile -File <驱动包>\install-gpu.ps1 -Variant mcdm
   ```

3. 把注册表开关设为 0。

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers /v DisableAutoAcpiPostDeivce /t REG_DWORD /d 0 /f
   ```

4. 重启开发板进入 Windows。

   结果：GPU 内核驱动以 `ComputeAccelerator` 类安装；旧显示设备不被卸载。只计算变体不改全局开关，第 3 步要自己做。

5. 恢复当前配置时，重新运行 `install-resident.ps1`，见[常驻安装与升级](../resident/README.md)。

## 现象与处理

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 从旧显示路径升级的开发板报 `Cannot disable critical system device` | 旧 HDMI 显示设备 `ACPI\RKCP3006\1` 是关键设备，设备节点没有可停用位（`DevNodeStatus` = `0x0180000A`） | `pnputil /disable-device ACPI\RKCP3006\1` 看返回 | 把旧显示驱动服务（`rk3588disp`）的 `Start` 设为 4，重启开发板；`install-resident.ps1` 的旧显示设备步骤会自动这样做。新 ACPI 表上没有这个设备 |
| `The device is not connected` | 虚拟显示器既停用又未连接，`pnputil /enable-device` 拒绝 | `Get-PnpDevice` 看状态是 `Disconnected`，问题码是 `CM_PROB_DISABLED` | 用 `resident-recover.ps1 -Mode idd-enable`；它走 `Enable-PnpDevice` |
| `volume is dirty and "force" flag is not set` | 蓝屏后 Windows 卷带未正常关机标记，`/workspace` 不会自动挂上 | `findmnt /workspace`、`dmesg` | 强挂有损坏文件系统的风险（见下面的警告）；确要改卷上的文件时 `mount -t ntfs3 -o rw,force /dev/nvme0n1p4 /mnt/winrw`，改完 `sync` 并卸载 |
| C 盘出现交叉链接，新写的文件内容变成全零 | 在 Armbian 下用 `rw,force` 挂过脏卷 | 系统日志里 `Ntfs` 55、130；文件哈希与 `SHA256SUMS` 不符 | 排一次开机 `chkdsk`；之后按驱动包核对文件哈希 |
| 内核日志末行之后没有新行 | 驱动在风险点之前把日志写穿落盘，下一行没有写出 | `recover.sh status` 看 `rk3588gpu-kernel.log` 最后一行 | 最后一行之后的那一步就是停住的步骤；按上一节选 `disable-driver` 或 `remove-ssdt` |
| 蓝屏后 `rk3588gpu-kernel.log` 末尾读不出（I/O 错误） | 蓝屏时正在写的那一段坏了 | 在 Armbian 与 Windows 下都读不出同一段 | 把文件改名留作证据，驱动开机另写新文件；要看旧行时用 `dd … conv=noerror` 跳过坏块 |

> 警告：`rw,force` 强制以读写方式挂载未正常关闭的 NTFS 卷。开发板实测：用过之后 C 盘出现过交叉链接，新写的文件与其他文件共用簇。只在别无他法时强挂，强挂之前先取回要留的日志，强挂之后排一次开机 `chkdsk`。
