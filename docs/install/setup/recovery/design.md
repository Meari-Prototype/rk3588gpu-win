# 恢复脚本的设计

本文件写三个恢复脚本为什么这样做。参数与命令见 [reference.md](reference.md)。

- 文档号：`INS-SET-RECOV`。

## 概述

三个脚本按"Windows 能不能启动"分工：能启动就在 Windows 侧改状态，无法启动就在 Armbian 侧改 Windows 卷上的文件。Windows 侧的一支还要能拦得住拒掉全部进程，否则 dwm 没有合成器，桌面黑掉之后连 ssh 之外的入口都没有了。

## INS-SET-RECOV-UMD 用户态驱动与虚拟显示器开关

### 触发条件

系统能启动、桌面或合成坏了时，在 Windows 上运行 `resident-recover.ps1 -Mode <模式>`。

### 流程

| 模式 | 做什么 | 做完怎样确认 |
|---|---|---|
| `status` | 只读：两个开关、GPU 与 HDMI 显示设备、`rk3588disp` 的 `Start`、D3D 用户态驱动的注册与拒绝名单文件、虚拟显示器节点、dwm 进程、内核日志大小（`Show-Status`） | 看打印的行 |
| `umd-off` | 备份拒绝名单文件后写一行 `*`（缺省放行，`*` 拒所有进程，含 dwm），停用虚拟显示器（`-KeepIdd` 不停），结束 dwm（`Set-Deny`） | 新的 dwm 日志里没有 `ACCEPT process dwm.exe` |
| `umd-on` | 拒绝名单文件写回（`-PackageDir` 给了用包里的那一份，否则写只有注释头的缺省内容），启用虚拟显示器，结束 dwm | 日志有 `ACCEPT process dwm.exe (default)`，桌面回到 GPU 合成 |
| `idd-disable` | `pnputil /disable-device` 停用虚拟显示器；没有设备时打印 `no RK3588IDD device present: nothing to disable` 并以 0 结束 | 设备问题码 22；显示器集合只剩 GPU 内核驱动那一台 |
| `idd-enable` | `Enable-PnpDevice` 启用虚拟显示器，启用后核对状态（`Set-IddEnabled`） | 打印 `now: status OK`，问题码不是 22 |

- 拒绝名单文件在 D3D 用户态驱动所在目录。路径取 GPU 软件键 `UserModeDriverName` 的第一项，它由 INF 写成全路径。
- 原始内容备份到 `C:\rock5t\gpu\backup\umd-deny-<时间>.txt`。
- 改这个文件前要 `takeown /A` 与 `icacls` 授 `Administrators` 完全控制：驱动库目录缺省只有 SYSTEM 可写。
- `umd-off` 与 `idd-disable` 的状态跨重启保留。覆盖升级会带来新的驱动库目录与新的拒绝名单文件，`umd-off` 随之解除。
- 只有非 `status` 且不带 `-DryRun` 时写日志。

### 并发与加锁

- 结束 dwm 后由系统重新启动；脚本不等待新进程启动，只写日志路径供操作者核对。

## INS-SET-RECOV-OFFL Armbian 离线救援

### 触发条件

Windows 开不了机时，从 Armbian 对 `/workspace`（Windows 的 C:）操作。

### 流程

| 命令 | 做什么 | 改文件 |
|---|---|---|
| `status` | 挂载状态、表的哈希与表头、驱动库里的驱动文件、备份目录、内核日志末 60 行、最新 `gpudiag` 与 `stage0` 日志尾、`setupapi.dev.log` 里相关行、Minidump 列表 | 否 |
| `pull-logs` | 把上述文件拷到 `/root/gpu-logs/<时间>/`，写 `SHA256SUMS`，打印 `OUT=<目录>` | 否 |
| `disable-driver` | 把 `rk3588gpu.sys` 改名为 `rk3588gpu.sys.disabled-<时间>`：驱动库里 `rk3588gpu.inf_arm64_*` 与 `System32\drivers` 两处 | 是 |
| `enable-driver` | 把最新的 `.disabled-<时间>` 改回 `rk3588gpu.sys`；已存在同名文件时不动 | 是 |
| `remove-ssdt [--force]` | 是本项目的表时，把表挪到 `C:\rock5t\gpu\backup\ACPITABL.DAT.removed-<时间>`；不是本项目的表时拒绝，`--force` 才挪 | 是 |
| `steps` | 打印 Windows 开不了机时的完整步骤 | 否 |

- 识别本项目的表看表头：签名 `SSDT`、OEM ID `RKCP  `、OEM Table ID `RKGPU   `。表的字段见 [GPU 设备节点](../../acpi/gpu-node/reference.md)。
- 改动类命令要求 `/workspace` 是 ntfs3 的读写挂载。不是 ntfs3、或是只读时，脚本打印原因并退出码 1。
- 改动完都 `sync`；脚本不重启开发板。
- 只计算变体的包另用 `recover-disable-mcdm.sh`：DriverStore 里每个 `rk3588gpu*.inf_arm64_*/` 目录中 INF 的 `Class` 为 `Display` 或 `ComputeAccelerator` 的 `rk3588gpu.sys` 改名成 `.disabled-<时间>`。按 `Class` 挑目录而不写死哈希，因为包一换目录名里的哈希就变。
- 两个 INF 的 `Class` 分别是 `Display` 和 `ComputeAccelerator`（`driver/rk3588gpu.inf`、`driver/rk3588gpu-mcdm.inf`）。

### 并发与加锁

- 脚本独占 Windows 卷；`--force-rw` 会卸掉只读挂载再以读写方式挂上，此时不能有其他进程在用该卷。

## 为什么 `recover.sh` 不覆盖只计算变体

`recover.sh` 的文件名匹配是 `rk3588gpu.inf_arm64_*`，只匹配 Display 类的那个包。只计算变体的 INF 叫 `rk3588gpu-mcdm.inf`，包目录名不落在匹配里。因此另写一个脚本，按 INF 的 `Class` 挑目录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `umd-off` 把拒绝名单写成一行 `*` | 缺省放行下 `*` 拒所有进程（含 dwm）；GPU 是唯一显示适配器时 dwm 被拒就没有合成器，停用必须拦得住它 | 清空文件、只写注释（缺省放行下那样不拦任何进程） | `Set-Deny` |
| `umd-off` 同时停用虚拟显示器，`-KeepIdd` 可不停 | 虚拟显示器在场时 dwm 一定要在本项目的 D3D 用户态驱动上建设备，被拒后每 30～60 秒崩一次 | 只改拒绝名单、留着虚拟显示器 | `tools/resident-recover.ps1` |
| 启用虚拟显示器走 `Enable-PnpDevice` | 设备既停用又未连接时，`pnputil /enable-device` 回 `The device is not connected` | 启用也走 `pnputil` | 开发板实测：`pnputil` 返回 `The device is not connected` |
| 没有虚拟显示器时 `idd-disable` / `idd-enable` 以 0 结束 | 新包不装虚拟显示器，恢复命令不该因为对象不存在就报失败 | 返回失败并让调用方判断 | `Set-IddEnabled` |
| 删除 `display-legacy` 与送帧开关 | 旧显示路径已退役；送帧随虚拟显示器的送帧一起删除 | 留在恢复脚本里转交或改注册表 | `tools/resident-recover.ps1` 的模式表 |
| `remove-ssdt` 把表挪到备份目录 | 挪而不删留证据；同卷改名保留 NTFS 权限 | 直接删表 | `tools/recover.sh` |
| `/workspace` 不是 ntfs3 读写挂载时停下 | ntfs3 对未正常关闭的卷不带 `force` 拒绝读写挂载，用不用 `force` 由用户定 | 脚本自己 `mount -o remount,rw,force`（`[推断]`） | 开发板实测：强挂之后 C 盘出现过交叉链接 |
| `disable-driver` 只改名，不删文件 | 设备变成"无驱动"，表仍然加载；驱动包还在库里，改回即可 | 删掉 `rk3588gpu.sys` | `tools/recover.sh` |
| 只计算变体按 INF 的 `Class` 挑目录 | 包一换，目录名里的哈希就变；早期 KMDF 留档包的 `Class` 是 `System`，不能改名 | 写死一个 WDDM 目录哈希 | `tools/recover-disable-mcdm.sh` |
