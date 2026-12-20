---
id: INS-HU-PROC
title: 热更新流程与检查
paths:
  - tools/install-gpu.ps1
  - tools/install-resident.ps1
  - driver/device.c
  - tools/resident-recover.ps1
  - idd/install-idd.ps1
  - tools/board/hot-update-check.ps1
---
# 热更新流程与检查

本文件说明不重启系统换驱动包时，安装脚本做哪些判断、什么时候仍要求重启。电脑上的单测与板上检查脚本的命令、输出见 [testing.md](testing.md)。

## 安装脚本不再多做一次设备重启

`install-gpu.ps1` 的 `pnputil /add-driver <INF> /install` 自己就会把匹配的设备重新启动一次。它带 `-NoRestart` 时，脚本不再主动重启设备，新版驱动包装完可能已经在新镜像上运行。

问题在判断：设备属性 `DEVPKEY_Device_DriverVersion` 在 `add-driver` 之后就变成新版本。开发板实测：同一轮装包里，装包前是旧版本，`add-driver` 之后已是新版本，本脚本重启设备之后也是新版本。新镜像没有载入时这个属性是否已是新版本，未确认。只看它会漏判。

`install-resident.ps1` 因此同时看三处：

| 判据 | 读哪里 | 含义 |
|---|---|---|
| 设备报告的驱动版本 | `DEVPKEY_Device_DriverVersion` | 设备挂的是哪个驱动包 |
| `start device: OK` 的条数 | add-driver 前记下的内核日志标记之后 | 设备真的重新启动过；驱动每次启动成功写一行（`driver/device.c`） |
| 系统有没有把基本显示适配器留下 | 拓扑查询（包里的 `display-topo.ps1 -Mode query`）与同一日志窗口里最后一条 `disp.post: acquire:` 行 | 新镜像起来了，但 dxgkrnl 没有撤销它的 MSBDD 回退：拓扑里有 `ROOT\BASICDISPLAY`，或 acquire 行宽度为 0 |

add-driver 前记录 `rk3588gpu-kernel.log` 的长度（字节）和 `fsutil file queryfileid` 返回的 NTFS File ID。装包后按 File ID 定位标记文件：当前日志 ID 相同就从标记长度数到尾；`.log.1` ID 相同就数 `.log.1` 标记长度以后的部分，再加当前日志全文；两个 ID 都不同表示轮转超过一次，计数记 `-1`。不使用创建时间，因为 NTFS 文件名隧道可能让新文件的创建时间来自旧文件。读取标记与日志失败也记 `-1`，按"没有新行"处理。装包前后各数一次 `start device: OK`，三条判据共同决定要不要再发一次 `pnputil /restart-device`：

| 情形 | 动作 | 结果行 |
|---|---|---|
| 版本已是本包，日志多了一条 `start device: OK`，拓扑里没有基本显示适配器、acquire 行宽度不为 0 | 不重启设备，核一次 `Status`、`Class`、问题码、版本 | `kmd  installed <版本>, no extra restart` |
| 版本已是本包，日志没有多 | 重启设备并核对 | `kmd  installed <版本>, device restarted` |
| 版本不是本包 | 重启设备并核对 | `kmd  installed <版本>, device restarted` |
| 拓扑里有 `ROOT\BASICDISPLAY`，或新映像的 `disp.post: acquire:` 行宽度为 0 | 重启设备一次并核对 | `kmd  installed <版本>, device restarted` |
| `Parameters\GpuDisplay` 改过 | 重启设备 | `kmd  installed <版本>, device restarted` |
| `install-gpu.ps1` 回 3010 | 不重启设备 | `kmd  installed <版本>, REBOOT PENDING (install-gpu 3010)` |
| 旧显示设备还有一台停不住 | 不重启设备 | `kmd  installed <版本>, REBOOT PENDING (the HDMI display device is still enabled)` |

判定写成纯函数：`Get-MsbddFallbackReason` 把拓扑原文与 acquire 行原文读成判据输入，`Get-HotUpdatePlan` 收 `start device: OK` 条数、版本、`GpuDisplay`、3010、换表这几项与它给出的原因串。`Get-HotUpdatePlan` 的入参因此是装前版本、装后版本、包版本、两次 `start device: OK` 条数、`GpuDisplay` 是否改过、`install-gpu` 是否回 3010、这次有没有换 ACPI 表，以及一组回退原因串。`DisableAutoAcpiPostDeivce` 的入参是 `add-driver` 返回时的值：新版 `install-gpu` 在 `add-driver` 之前已按 `GpuDisplay` 把它核到目标值（显示配置 0），旧脚本可能还是 1。日志读不到、File ID 无法对应或已轮转超过一次时条数记 -1，按"没有新行"处理：多启动一次设备比漏启动一次安全。

第三个判据的两项各自独立：拓扑查询没有输出、或窗口里没有 `disp.post: acquire:` 行时记为"没查到"，写进日志与结果行，既不算"没有基本显示适配器"，也不算"宽度为 0"——读不到与读到 0 是两件事，后者才要求重启设备。宽度按窗口里最后一条 acquire 行取值：一次窗口里同时留着旧开机与新开机两行时，最后一条是这次装包起来的映像写的。

## 不经本脚本更新驱动时

`pnputil /add-driver <INF> /install` 直接换映像时，如果装包期间 `DisableAutoAcpiPostDeivce` 为 1，系统会留下基本显示适配器，拓扑里它占 (0,0)、本驱动的第一个口排在 (1920,0)；新设备没被记成 POST 设备，dxgkrnl 因此不撤销 MSBDD 回退（`DpiFdoDetectPostDevice` 的第 4 条规则与 `DpiFdoStartAdapterThreadImpl` 的撤销门，见 [dxgkrnl 适配器启动](../../../external/dxgkrnl/adapter-startup.md#装包换映像那一次为什么不撤销)）。开发板实测：四次连续原地升级每次都出现，`pnputil /restart-device "ACPI\RKCP3005\0"` 一次即恢复。

`install-gpu.ps1` 不再为显示配置写这个开关：`Parameters\GpuDisplay` 非 0（缺省）时装包前把它核到 0，于是 `add-driver` 自己那次设备启动就把本适配器记成 POST 设备，同一次启动里撤销回退，升级之后没有基本显示适配器，也不需要为它再重启一次设备。只有 `GpuDisplay` = 0 的只渲染配置仍写 1（否则 `StartAdapter` 回 `0xC01E0004`）。

这与接几个口无关：两个口都亮（复制拓扑）的那一次原地升级同样留下它——拓扑列出 `ROOT\BASICDISPLAY\0000`、适配器 `00000000:0000BAA1`（那一次它的路径 `targetAvailable=False`，没有桌面位置可写），新映像的 `disp.post: acquire:` 行 `w 0`、`target 4294967295`，重启设备一次后恢复；交回那一步按设计被拒（`keep port none (both ports are lit; …)`）并不改变这一点，见[停机交回的设计](../../../display/boot-bugcheck/stop-handback/design.md#返回码)。上一段“占 (0,0)、第一个口排在 (1920,0)”是只接第一个口那几次的取值。

- 处理：值在装包期间被写成 1 时（旧版本脚本、手工设置或只渲染配置），更新之后重启 GPU 设备一次，或重启系统；显示配置且装包前是 0 时不需要这一步。
- `install-resident.ps1` 的判定表保留这次重启作后备；`install-gpu.ps1` 不代替它做这件事。

重启设备的那一步统一走 `Restart-GpuDevice`：调 `pnputil /restart-device ACPI\RKCP3005\0`，等设备回到 `OK`，再核类 `Display`、版本等于包、问题码 0。

## GpuDisplay 改过时重启设备

`Parameters\GpuDisplay` 只在驱动的 `DriverEntry` 读一次。同包再次运行时这个值从 0 改成 1，只重启设备就够：`pnputil /restart-device` 会卸载再装载驱动，`DriverEntry` 重新运行就读到新值了，不必重启系统。

`DisableAutoAcpiPostDeivce` 也在设备启动时读：系统在 `add-driver` 那次设备启动的 `DpiAddDevice` 里读它一次。`install-gpu.ps1` 在 `add-driver` 之前就按 `Parameters\GpuDisplay` 把它核到目标值；装前不是 0 的板子也只伴随 `add-driver` 自己那一次设备重启，不再要求重启系统。旧版 `install-gpu` 没在设备启动之前核到 0、或同包跳过且没有设备重启时，这个 0 才要等下次启动。

## 结果行 hotupdate

汇总多一行 `hotupdate`，写这次到底要不要重启系统：

```
  hotupdate no-reboot (version <版本> and start device: OK 41 -> 42)
  hotupdate no-reboot (one device restart (GpuDisplay was not 1 and the driver reads it in DriverEntry))
  hotupdate no-reboot (one device restart (the topology after add-driver /install still lists the basic display adapter (devnode ROOT\BASICDISPLAY\0000, adapter 00000000:0000BB01, desktop position (0,0), board line: adapter 00000000:0000BB01 rk=no paths=1 adapterPath=\\?\ROOT#BasicDisplay#0000#{…}): dxgkrnl kept its MSBDD fallback on the firmware framebuffer, one restart of the GPU device withdraws it))
  hotupdate no-reboot (one device restart (the new image got no post geometry from the system (kernel log line "[ 5067.747073] I disp.post: acquire: status 0x00000000 w 0 h 0 pitch 0 fmt 0 pa 0x0000000000000000 target 4294967295 acpi 0": width 0, target 4294967295): the device was not recorded as the POST device this boot, one restart of the GPU device re-adds it and the system hands the firmware framebuffer back))
  hotupdate no-reboot (version <版本> and start device: OK 41 -> 42; unchecked: the display topology query gave no output: the basic display adapter was not checked (an empty topology is not counted as "absent"))
  hotupdate reboot (the ACPI table was replaced and the system reads it at boot)
```

- 重启系统时可以有几条原因，用分号隔开。顺序按 `Set-Reboot` 的调用次序：`install-gpu` 回 3010、`the HDMI display device is still enabled`、`restart-device` 回 3010、旧版 install-gpu 让 `DisableAutoAcpiPostDeivce` 在设备启动时仍不是 0，或同包跳过且没有设备重启、换了 ACPI 表、`resident-recover` 回 3010、`install-idd` 回 3010。
- `no-reboot` 的括号里写设备这次有没有被重启，以及为什么。回退判据触发时括号里写出触发了哪一条、对象与取值（devnode、适配器号、桌面位置或 acquire 行原文）；两条同时触发时都写。
- 判据读不到时写进 `unchecked:` 之后，不写成触发也不写成通过。
- `-DryRun` 打印 `hotupdate would judge (the device version and the kernel log decide after the install)`，不读设备、不读日志。

## 仍然要求重启系统的情形

| 情形 | 为什么设备重启不够 |
|---|---|
| `install-gpu.ps1`、`pnputil` 或 `resident-recover.ps1` / `install-idd.ps1` 回 3010 | 子系统自己说这次没生效 |
| 从旧显示路径升级的开发板，旧显示设备还有一台停不住 | 现在重启 GPU 设备会让两个驱动同时管第一个口；等重启开发板，旧显示驱动服务（`rk3588disp`）的 `Start` = 4 生效 |
| 旧版 install-gpu 在设备启动时仍让 `DisableAutoAcpiPostDeivce` 不是 0，或同包跳过且随后没有设备重启 | 这个 0 写在本开机那次设备启动之后，要等下次启动才生效；`install-gpu` 运行过的那一次在 `add-driver` 之前就写好了，不需要这一条 |
| 换了 `System32\ACPITABL.DAT` | ACPI 表在开机时由系统装载 |

## 上板检查

一次升级之后，`tools/board/hot-update-check.ps1` 在板上核对设备状态、安装前状态、日志交回、用户态驱动实体和呈现计数。判据是：

| 项 | 要的结果 |
|---|---|
| 升级后的设备 | 状态 `OK`、问题码 0；版本等于包 INF 的 `DriverVer`；INF 是 `oem<n>.inf` |
| 驱动日志窗口 | 交回行在；四类失败行各为 0；`stop device: disp leaks:` 的扫描块与显示上下文两个计数为 0（第三个计数只记录）；至少一条 `start device: OK (` |
| dwm 里的用户态驱动 | 本包驱动库目录的 `rk3588gpu_umd_arm64.dll` 已在 dwm 里；别的目录的同名实体每个目录记一行 `dwm.pinned`，只记录、不判 |
| dwm 的帧呈现计数 | 显示固定深灰静止窗口 3 秒，前后的 `gpudiag disp` `present calls` 增长大于 0 |

命令、输出原文与每项失败的含义见 [testing.md](testing.md)。

> 注意：`-Loop` 每轮让设备停一次、启动一次，画面黑约 2 s。轮间隔 20 s 是防闪烁的下限，不要改小。

## 边界

- 保存与恢复卡上内存的那一对 DDI 见[驱动热更新](../README.md)。
- 长寿命进程换用户态驱动见[用户态驱动按目录载入](../umd-reload/README.md)。
- 固件的落点与选路见[固件随驱动库目录](../firmware-store/README.md)。
- 交回与保留口的判据见[状态交回](../../../display/boot-bugcheck/stop-handback/README.md)。
