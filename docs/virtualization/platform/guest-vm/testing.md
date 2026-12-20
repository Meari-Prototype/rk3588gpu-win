# 来宾虚拟机搭建的测试

本文件写三个阶段的命令清单怎么核对、板上怎么跑、每一步看什么，以及验证记录。参数、各步命令与失败处理见 [reference.md](reference.md)，盘符与分区出过的问题见 [troubleshooting.md](troubleshooting.md)。

## 主机自测

在电脑上把三个阶段各运行一次 `-DryRun`，它不建盘、不挂卷、不连虚拟机：

```
pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DryRun
```

结果：打 `STAGE`、`INFO`、`DRIVERSTORE`、`IMAGE`、每个 `FILE` 段与每条 `CMD`，末行 `DONE Disk dry-run`。

离线回归验证覆盖的情形：

| 情形 | 判据 | 依据 |
|---|---|---|
| 建盘、卸盘、移除盘符三份 `diskpart` 脚本、unattend 文本、三个阶段的命令清单 | 与预期脚本与命令清单逐行一致 | `tools/virt/new-guest-vm.ps1` |
| 建盘脚本的分区 | `create partition msr` 只有一条，并且先 `select partition 1` 与 `delete partition override` 删掉 `convert gpt` 自己建的那个 | `tools/virt/new-guest-vm.ps1` |
| 宿主驱动库目录名 | 真实形式 `rk3588gpu.inf_arm64_<16 位十六进制>` 能取出目录名 | `Get-DriverStoreDirName`（`tools/virt/new-guest-vm.ps1`） |
| 形式不合的 `ImagePath` | 取不出目录名，`DRIVERSTORE` 行写原因 | `Get-DriverStoreDirName`（`tools/virt/new-guest-vm.ps1`） |
| 映像名 | 名字里含 `IoT Enterprise LTSC` 的恰好一项时才选中 | `Select-GuestImage`（`tools/virt/new-guest-vm.ps1`） |
| `-DiskFacts` 的五份现场事实 | 正常布局、EFI 盘符与卷 GUID 路径场景全部通过；双 MSR 场景打四行 `INFO partition` 与 `FAIL disk partition count=4 expected=3`；残留盘符场景打 `FAIL disk letter=S in use testpath=False logicaldisk=True`。针对 EFI 分区访问路径只有卷 GUID 路径、`mountvol S: /L` 给出同一路径的板上现场，不再误报 `FAIL disk letter=S type=none expected=System volume=none` | `Test-LetterFree`、`Test-DiskLayout` |
| 另造的六份事实 | 两个 `Reserved` 时打 `FAIL disk msr-count=2 expected=1`；`S` 落在 `Basic` 分区时打 `FAIL disk letter=S type=Basic expected=System volume=none`。另核对没有 `mountvol` 行、`mountvol` 报错、指向宿主 EFI 卷、指向 `Basic` 分区四种异常均准确报 `FAIL`，按卷 GUID 路径核对没有放宽判据 | `Test-DiskLayout` |
| `-Recreate` 的 `-DryRun` | 多一行 `INFO recreate: an existing vhdx is removed before creating`，命令清单不变 | `tools/virt/new-guest-vm.ps1` |
| `-DryRun` 在电脑上 | 三段的命令清单都能打出来，不报异常、不打中文，一个文件都不写 | `tools/virt/new-guest-vm.ps1` |

`-DiskFacts` 只给自测用。它把一份事实文件传给真实运行用的同一对判定函数（`Test-LetterFree` 与 `Test-DiskLayout`），不查系统、不写文件、不执行任何命令。手工运行一次：

```
pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DiskFacts <事实文件路径>
```

正常布局事实文件的输出固定为：

```
STAGE Disk
INFO disk-facts <事实文件路径>
CHECK letters S,W free ok
CHECK partition count=3 ok
CHECK msr count=1 ok
CHECK letter S type=System ok
CHECK letter W type=Basic ok
DONE Disk facts
```

事实文件按行书写（`#` 开头为注释，键值用空格分隔），包含盘符占用状态（`testpath`、`logicaldisk`）、分区表条目（编号、类型与访问路径）以及 `mountvol` 卷挂载路径。

## 开发板测试

工具：`tools\virt\new-guest-vm.ps1`。映像由操作者拷到板上 `C:\rock5t\virt\iot-ltsc-arm64.iso`。

`Disk` 段不需要虚拟机监控程序。它放在组件安装完成的那次重启之前或之后都行，前提是驱动已装、映像已拷到 `C:\rock5t\virt\`。

1. 把脚本拷到板上 `C:\rock5t\tmp\`，把映像拷到 `C:\rock5t\virt\`。
2. 核对 C 盘空闲空间够 60 GB。
3. 以管理员打开 pwsh 7，运行 `Disk` 段。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Disk
   ```

   结果：`DRIVERSTORE dir=rk3588gpu.inf_arm64_<十六进制>`；`CHECK letters S,W free ok`；`CHECK partition count=3 ok`、`CHECK msr count=1 ok`、`CHECK letter S type=System ok`、`CHECK letter W type=Basic ok`；`CHECK iso-drive=<盘符> ok`；末行 `DONE Disk vhdx=C:\rock5t\virt\rk-guest.vhdx`。
4. 看盘符与分区的五行核对。判据见下表"盘符与分区"一行。
5. 确认这一次运行结束之后没有留下盘符。

   ```
   Get-CimInstance Win32_LogicalDisk | Select-Object DeviceID
   mountvol
   ```

   结果：`Win32_LogicalDisk` 里没有 `S:`、`W:`；`mountvol` 列出的盘符里没有 `S:\`、`W:\`，只有 `C:\` 这类系统盘符（开发板实测）。留下任何一个都算没收尾干净，按 [troubleshooting.md](troubleshooting.md) 处理。

`Vm` 段要有正在运行的虚拟机监控程序，在开了虚拟机监控程序的那次启动里做。

6. 运行 `Vm` 段。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Vm
   ```

   结果：`CHECK powershell-direct name=rk-guest ok`，末行 `DONE Vm name=rk-guest direct=ok`。这一步最多等参数 `-DirectTimeoutSec` 的缺省值 900 秒（板上实测 600 秒不够，见 `docs/virtualization/platform/guest-vm/troubleshooting.md` 的 powershell-direct 一节），超时的 `FAIL` 行带 `attempts=<n>`。
7. 运行 `Get-VM rk-guest`，核对 `State` 为 `Running`、`Generation` 为 `2`、`ProcessorCount` 为 `2`。

收尾。

8. 运行 `Remove` 段。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Remove
   ```

   结果：`CHECK vm-state=Off ok`，末行 `DONE Remove name=rk-guest vm=removed vhdx=kept`。
9. 用 `Get-Item C:\rock5t\virt\rk-guest.vhdx` 核对硬盘还在。

看什么：

| 项 | 判据 |
|---|---|
| 驱动库目录 | `DRIVERSTORE dir=` 是 `rk3588gpu.inf_arm64_` 加 16 位十六进制。取不出目录名时 `Disk` 段停下，硬盘做出来也没用 |
| 盘符与分区 | 五行 `CHECK` 都打出来：`letters S,W free ok`、`partition count=3 ok`、`msr count=1 ok`、`letter S type=System ok`、`letter W type=Basic ok`。少一行说明那一条没过，脚本打每个分区一行 `INFO partition` 与 `FAIL disk …` 停下 |
| 收尾后的盘符 | `Win32_LogicalDisk` 里没有 `S:`、`W:`，`mountvol` 也看不到它们 |
| 映像 | `IMAGE index=<n> name=Windows 11 IoT Enterprise LTSC`，索引就是 `dism` 那一条的 `/Index=` |
| 来宾 | `powershell-direct` 核对通过，来宾账户 `rkguest` 能进来 |
| 虚拟机设置 | 第 2 代、2 个处理器、4 GB、MMIO 低 1 GB 高 8 GB、关安全启动、关检查点、有一个 GPU 分区适配器 |
| 收尾 | 虚拟机删掉，硬盘保留 |

## 开发板切片

切片 `VRT-PLAT-VM:recover`（同目录 `board-checks.psd1`）把 `-Stage Recover` 整段运行一次，之后在来宾里清点一次，判定全部取读数，不需要有人在场。它要的环境是开虚拟机监控程序的那次启动（`hv-boot.ps1 arm` 之后的一次性启动项，前提与恢复见[平台与工具的测试](../testing.md)）与已按 `Vm` 段建好的 `rk-guest`；切片自己不改启动项、不重启整板。普通启动下第一步的前提（监控程序与 `vmms` 在运行）不满足，切片判 INVALID，同一批里写同一句前提的来宾切片只记 SKIP。

1. 只读一步：这次开机有没有监控程序与 `vmms`、`rk-guest` 的状态与 GUID、密码文件在不在（不读文件内容），以及宿主驱动库目录名。前三项是切片的前提。
2. 把电脑上打好的 `virt-tools.zip` 展开到板上 `C:\rock5t\tmp\virt-tools\`，打印各文件的 SHA-256。包在电脑上按判据文件里 `Make` 一行生成：先用 `tools\wsl\build-dxgprobe.ps1` 编出 `dxgprobe`，再把 `tools\virt\new-guest-vm.ps1`、`tools\virt\run-in-guest.ps1` 与 aarch64 的 `dxgprobe` 打成 `mesa\tests\out\virt\virt-tools.zip`；来宾 ICD 与 WSL 的切片用同一个包。
3. 运行 `new-guest-vm.ps1 -Stage Recover`，取这一步的内核日志。
4. 运行 `run-in-guest.ps1 -Inventory`，再核对宿主 GPU 设备的问题码为 0。

| 项 | 判据 |
|---|---|
| Recover 七步 | 关成 `Off`、`gpup-count=0 ok`、不带 GPU 开机到 `heartbeat=Ok…`、加回之后 `gpup-count=<n> ok`（n 不为 0）、末行 `DONE Recover name=rk-guest heartbeat=Ok…`，没有 `FAIL` 行 |
| 虚拟机数据 | 这一步的内核日志有一行 `SetVirtualMachineData`，GUID 等于第 1 步读到的 `(Get-VM rk-guest).Id`，`secure 0 linux 0` |
| 内核日志 | 没有 `E` 级行，没有页错误与超时恢复 |
| 来宾清点 | 末行 `RESULT inventory` 三个计数都不为 0；`DRIVERSTORE dir=` 等于宿主驱动库目录名（宿主驱动的精确同步版本以此为准，即 `HostDriverStore` 目录名）；有一个 `RK3588 GPU` 的 `status=OK` 显示适配器并报合法的四段驱动版本号（Windows 11 24H2 GPU-P 下来宾 `RK3588 GPU` 绑定系统虚拟渲染驱动 `vrd.inf`，版本号恒为 OS 构建号如 `10.0.26100.1`，不要求等于宿主 INF 版本） |

[reference.md](reference.md)"已知不确定项"里 Recover 一段的三条（回车注入、`Remove-VMGpuPartitionAdapter` 不带 `-AdapterId`、`Stop-VM` 等不等来宾关完）由这一片的读数回答：第 2 步与第 5 步的 `CHECK` 行在，说明删得干净、关得下来；第 4 步心跳没有超时时，回车注入只在 `INFO key` 一行里留下记录。

## 判据汇总

本表列出本模块的源码范围与开发板切片：`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VRT-PLAT-VM:recover`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/virt/new-guest-vm.ps1`、`gpu-win:tools/virt/unattend-guest.xml` | — |
| `recover` | 切片 | `VRT-PLAT-VM:recover` | — |

- `code` 取本模块的脚本与 unattend 的参考副本；`run-in-guest.ps1` 归[来宾运行](../guest-run/README.md)，不写进来。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1606 | 通过：`-Stage Disk` 只建一个 MSR，S、W 两个盘符核对通过，收尾后不留盘符；`-Stage Vm` 建好虚拟机，PowerShell Direct 可用 |
| 2026-12-18 | 30.26.1217.1818 | 部分通过（宿主与 GPU-P 链路全绿，抓出 3 处来宾侧/脚本问题）：① `-Stage Vm` 建机并连通 PowerShell Direct 通过（`DONE Vm name=rk-guest direct=ok`），`VRT-PLAT-VM:recover` 宿主与 Recover 七步全部 PASS（`vm-state=Off`、`gpup-count=0→1`、无 GPU 与带 GPU 启动心跳、`SetVirtualMachineData` 命中 VM GUID、宿主内核日志 `E=0`，开发板实测）；② `inventory` 步失败查明是旧包内 `run-in-guest.ps1` 用 `Start-ThreadJob` 建 `New-PSSession` 致临时 Runspace 销毁把会话关成 `Closed`，已改用持久 Runspace 修复并通过主机单测及板端实测（`RESULT inventory adapters=2 pnp=3 driverstore=1`、`GUEST DRIVERSTORE dir=rk3588gpu.inf_arm64_67a0675443b7d551`，待随下包更新 `virt-tools.zip`）；③ 同步在来宾内查明三项待修：`Win32_VideoController` 的 `RK3588 GPU` 绑定 Windows 11 内置虚拟渲染驱动 `vrd.inf`（版本号恒为 `10.0.26100.1`，不等于宿主 INF 版本号，需校准 `guest.adapter` 判据口径）；`unattend-guest.xml` 首次开机停在 `defaultuser0` OOBE 未自动进 `rkguest` 桌面致 `wgltri-console` `desktop=0`；来宾 HwSch 下 `vkmini` 正常、`vkcompute` 前两项（`dispatch`/`fill+copy`）PASS，第 3 项 `resubmit` 暴露 `vk_wddm_sync.c:761` 跨 VMBus `SignalFromCpu` 异步可见竞态（`current=3` 误判 `already signaled`） |
