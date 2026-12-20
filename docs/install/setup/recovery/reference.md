# 恢复脚本的参考

本文件写三个恢复脚本的参数、模式、退出码和输出。怎么选见 [troubleshooting.md](troubleshooting.md)。

- 文档号：`INS-SET-RECOV`。

## resident-recover.ps1

运行位置：开发板的 Windows，管理员 PowerShell 7。

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\resident-recover.ps1 -Mode <模式>
```

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Mode` | 必填 | 五个模式之一，见下表 |
| `-PackageDir` | 空 | `umd-on` 读 `<目录>\wddm\rk_umd_deny.txt` 写回 |
| `-KeepIdd` | 关 | 只用于 `umd-off`。不停用虚拟显示器 |
| `-DryRun` | 关 | 只打印将做什么，不改系统，不需要管理员 |
| `-GpuRoot` | `C:\rock5t\gpu` | 日志与备份的根目录 |

| 模式 | 做什么 | 做完怎样确认 |
|---|---|---|
| `status` | 只读：两个开关（`DisableAutoAcpiPostDeivce`、`Parameters\GpuDisplay`）、GPU 与 HDMI 显示设备、`rk3588disp` 的 `Start`、D3D 用户态驱动的注册与拒绝名单文件、虚拟显示器节点、dwm 进程、内核日志大小 | 不需要确认，看打印的行 |
| `umd-off` | 备份拒绝名单文件后写一行 `*`（缺省放行，`*` 拒所有进程含 dwm），停用虚拟显示器（`-KeepIdd` 不停），结束 dwm | 新的 dwm 日志 `C:\rock5t\tmp\d3d10umd-<新进程号>.log` 里没有 `ACCEPT process dwm.exe` |
| `umd-on` | 拒绝名单文件写回（`-PackageDir` 给了用 `<目录>\wddm\rk_umd_deny.txt`，否则写缺省内容，即只有注释头、不拦任何进程），启用虚拟显示器，结束 dwm | 日志有 `ACCEPT process dwm.exe (default)`，桌面回到 GPU 合成 |
| `idd-disable` | `pnputil /disable-device` 停用虚拟显示器；没有设备时打印 `no RK3588IDD device present: nothing to disable` 并以 0 结束 | 设备问题码 22；显示器集合只剩 GPU 内核驱动那一台 |
| `idd-enable` | `Enable-PnpDevice` 启用虚拟显示器，启用后核对状态 | 打印 `now: status OK`，问题码不是 22 |

- 拒绝名单文件在 D3D 用户态驱动所在目录。路径取 GPU 软件键 `UserModeDriverName` 的第一项，它由 INF 写成全路径。
- 拒绝名单文件的原始内容备份到 `C:\rock5t\gpu\backup\umd-deny-<时间>.txt`。
- 改这个文件前要 `takeown /A` 与 `icacls` 授 `Administrators` 完全控制：驱动库目录缺省只有 SYSTEM 可写。
- `umd-off` 与 `idd-disable` 的状态跨重启保留。覆盖升级会带来新的驱动库目录与新的拒绝名单文件，`umd-off` 随之解除。
- 只有非 `status` 且不带 `-DryRun` 时写日志，路径 `C:\rock5t\gpu\logs\resident-recover-<yyyyMMdd-HHmmss>.log`。
- `-Mode display-legacy` 与 `-Mode send-off` / `send-on` 不存在：旧显示路径已退役；送帧能力随虚拟显示器的送帧一起删除，`status` 不再报它。

| 退出码 | 末行 | 含义 |
|---|---|---|
| 0 | `RESULT: OK` 或 `RESULT: DRYRUN OK` | 全部步骤完成，或没有设备可动 |
| 1 | `RESULT: FAILED` | 有步骤失败，日志里有 `FAILED:` 行 |
| 3010 | `RESULT: REBOOT REQUIRED (exit 3010)` | `pnputil` 要求重启 |

## recover.sh

运行位置：开发板的 Armbian，root。Windows 的 C: 挂在 `/workspace`。

```
sh /workspace/rock5t/gpu/tools/recover.sh <命令>
```

| 命令 | 作用 | 改文件 |
|---|---|---|
| `status` | 挂载状态、`ACPITABL.DAT` 的哈希与表头、DriverStore 里的驱动文件、备份目录、内核日志末 60 行、最新 `gpudiag` 与 `stage0` 日志尾、`setupapi.dev.log` 里相关行末 40 行、Minidump 列表 | 否 |
| `pull-logs` | 把上述文件拷到 `/root/gpu-logs/<时间>/`，写 `SHA256SUMS`，打印 `OUT=<目录>` | 否 |
| `disable-driver` | 把 `rk3588gpu.sys` 改名为 `rk3588gpu.sys.disabled-<时间>`：DriverStore 里 `rk3588gpu.inf_arm64_*` 与 `System32\drivers` 两处 | 是 |
| `enable-driver` | 把最新的 `.disabled-<时间>` 改回 `rk3588gpu.sys`；已存在同名文件时不动 | 是 |
| `remove-ssdt [--force]` | 是本项目的表时，把 `ACPITABL.DAT` 挪到 `C:\rock5t\gpu\backup\ACPITABL.DAT.removed-<时间>`；不是本项目的表时拒绝，`--force` 才挪 | 是 |
| `steps` | 打印 Windows 开不了机时的完整步骤 | 否 |
| `-h`、`--help`、`help` | 打印用法 | 否 |

识别本项目的表：签名 `SSDT`（偏移 0，4 字节）、OEM ID `RKCP  `（偏移 10，6 字节）、OEM Table ID `RKGPU   `（偏移 16，8 字节）。表的字段见 [GPU 设备节点](../../acpi/gpu-node/reference.md)。

| 环境变量 | 缺省值 | 作用 |
|---|---|---|
| `WINROOT` | `/workspace` | Windows 卷的挂载点 |
| `GPU_LOGS_OUT` | `/root/gpu-logs/<时间>` | `pull-logs` 的输出目录 |
| `RECOVER_SKIP_MOUNT_CHECK` | 0 | 设为 1 时跳过 ntfs3 读写挂载检查，只在假目录上测试用 |

- 改动类命令要求 `/workspace` 是 ntfs3 的读写挂载。不是 ntfs3、或是只读时，脚本打印原因并退出码 1。
- 改动完都 `sync`；脚本不重启开发板。

## recover-disable-mcdm.sh

运行位置：开发板的 Armbian。挂载设备写死为 `/dev/nvme0n1p4`。

```
sh recover-disable-mcdm.sh [--force-rw]
```

| 参数 | 缺省 | 作用 |
|---|---|---|
| 无参数 | 是 | 只读挂到 `/mnt/winro`，列出将改名的文件，以及不动的 KMDF 留档包 |
| `--force-rw` | — | 卸掉只读挂载与 `/workspace`，用 `-t ntfs3 -o rw,force` 挂到 `/mnt/winrw`，改名后 `sync` 并卸载 |

- 目标：DriverStore 里每个 `rk3588gpu*.inf_arm64_*/` 目录中 INF 的 `Class` 为 `Display` 或 `ComputeAccelerator` 的 `rk3588gpu.sys`。
- 改名后的文件名是 `rk3588gpu.sys.disabled-<时间>`；结束打印 `renamed N file(s)`。
- `rw,force` 是不推荐的选项，有损坏文件系统的风险。开发板实测：用过之后 C 盘出现过交叉链接，新写的文件与其他文件共用簇。
