# 参数、各阶段的命令与失败处理

本文逐项说明 `new-guest-vm.ps1` 的参数与输出行、四个阶段各自执行什么、各纯函数的输入与输出、`-DryRun` 打什么、板上要满足什么、来宾账户与测试模式，以及脚本打 `FAIL` 时怎么处理。

## 用法

1. 把 `tools\virt\new-guest-vm.ps1` 拷到板上 `C:\rock5t\tmp\`。
2. 把映像拷到板上 `C:\rock5t\virt\iot-ltsc-arm64.iso`。
3. 以管理员打开 pwsh 7，按顺序运行要用的阶段。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Disk
   ```

   结果：末行是 `DONE Disk vhdx=C:\rock5t\virt\rk-guest.vhdx`。

`tools\virt\unattend-guest.xml` 不用拷到板上：脚本按参数自己生成 unattend 文本写进来宾，这个文件是同一份内容的参考副本。改来宾账户或密码时两处都要改，自测核对两边逐行相同。

参数：

| 参数 | 取值 | 缺省 | 说明 |
|---|---|---|---|
| `-Stage` | `Disk`、`Vm`、`Remove`、`Recover` | 必填 | 做哪一段 |
| `-DryRun` | 开关 | 关 | 只打印将执行的命令与将写的文件，不执行、不写文件 |
| `-Recreate` | 开关 | 关 | `Disk` 段用：已有的 `rk-guest.vhdx` 没挂着时删掉再建。不给时停下并说明 |
| `-DiskFacts` | 文件路径 | 空 | 只给自测用：用样例文件代替挂上的 VHDX、盘符与分区，只执行盘符空闲与分区布局两条判定。给了它不查系统、不写文件、不执行任何命令。见 `Invoke-DiskFactsMode`（`tools/virt/new-guest-vm.ps1`） |
| `-GuestRoot` | 绝对路径 | `C:\rock5t\virt` | 来宾硬盘、ISO、`diskpart` 脚本、虚拟机目录的父目录 |
| `-DriverImagePath` | 字符串 | 空 | 自测注入用：代替注册表里的 `ImagePath`。空表示从服务键 `rk3588gpu` 读，板上就是这样 |
| `-ImageNames` | 逗号分隔的字符串 | 空 | 自测注入用：代替 ISO 里的映像名，按顺序当作 `ImageIndex` 1..n。空表示运行时读 ISO |

> 注意：`-DriverImagePath`、`-ImageNames` 与 `-DiskFacts` 只给自测用，板上不要传。用处是在没有驱动、没有 ISO、没有可挂的 VHDX 的电脑上核对取值、命令清单与两条判定。

## 输出行

| 前缀 | 什么时候打 | 例子 |
|---|---|---|
| `STAGE` | 开头 | `STAGE Disk` |
| `INFO` | 需要说明时 | `INFO dry-run: no command runs, no file is written` |
| `DRIVERSTORE` | `Disk` 开头 | `DRIVERSTORE dir=rk3588gpu.inf_arm64_d5224e0122d4b74d` |
| `IMAGE` | `Disk` 取到映像列表之后 | `IMAGE index=2 name=Windows 11 IoT Enterprise LTSC` |
| `FILE`、`\|`、`END FILE` | 写一个文件之前，先打路径与全部内容 | `FILE C:\rock5t\virt\diskpart-disk.txt` |
| `CMD` | 执行一条命令之前 | `CMD bcdboot.exe W:\Windows /s S: /f UEFI` |
| `CHECK` | 运行时才知道的取值核对通过 | `CHECK iso-drive=G ok` |
| `DONE` | 阶段做完 | `DONE Vm name=rk-guest direct=ok` |
| `FAIL` | 停下 | `FAIL disk-iso missing C:\rock5t\virt\iot-ltsc-arm64.iso` |

命令清单里的 `<iso-drive>` 与 `<index>` 是运行时才知道的值：ISO 的盘符由 `Mount-DiskImage` 之后的重卷决定，映像索引由映像名从 ISO 里选。`-DryRun` 时这两个位置打占位符。真实运行时 `CMD` 行打的是当场的盘符与索引（命令项的运行时文本），另有 `CHECK` 行与 `IMAGE` 行写出取值。

> 注意：`FAIL` 行里只写退出码、英文状态词、异常类型名与 HRESULT，不写系统给的错误文字。理由：错误文字随系统语言变化，经 ssh 传回会乱码。

## Disk：做来宾硬盘

不需要虚拟机监控程序。命令清单可用 `-Stage Disk -DryRun` 打印。

| 顺序 | 动作 | 命令 | 核对 |
|---|---|---|---|
| 1 | 检查 ISO 在 | 无 | 不在时 `FAIL disk-iso missing <路径>`，一个字节都不写 |
| 2 | 检查驱动库目录名解析出来了 | 无 | 没解析出来时 `FAIL disk-driverstore dir=none reason=<原因> imagepath=<取值>`。原因见下文"驱动库目录名" |
| 3 | 处理已有的 `rk-guest.vhdx` | `Get-DiskImage -ImagePath <VHDX>` | 三种情况见下文"已有的 rk-guest.vhdx"。这一步在写任何文件、挂任何卷之前 |
| 4 | 检查宿主盘符 `S` 与 `W` 空着 | `Test-LetterFree S,W` | 通过时打 `CHECK letters S,W free ok`；被占用时 `FAIL disk letter=<盘符> in use testpath=<True\|False> logicaldisk=<True\|False>`。判据见下文"盘符空闲检查" |
| 5 | 写建盘的 `diskpart` 脚本到 `C:\rock5t\virt\diskpart-disk.txt` | 无 | 内容见下文 |
| 6 | 写卸盘的 `diskpart` 脚本到 `C:\rock5t\virt\diskpart-detach.txt` | 无 | 内容见下文。在 attach 之前写好 |
| 7 | 写移除盘符的 `diskpart` 脚本到 `C:\rock5t\virt\diskpart-letters.txt` | 无 | 内容见下文。同样在 attach 之前写好 |
| 8 | 建 40 GB 动态 VHDX、GPT 分区、格式化、分配盘符 | `diskpart.exe /s C:\rock5t\virt\diskpart-disk.txt` | 退出码 0 |
| 9 | 盘挂着、盘符还在时，按 VHDX 的磁盘号核对分区布局与两个盘符；两个盘符先用 `mountvol <盘符>: /L` 换成卷 GUID 路径 | `Get-Partition -DiskNumber <vhdx-disk> \| Select-Object PartitionNumber, Type, Size, AccessPaths` | 磁盘号不是正整数时 `FAIL disk-disknumber number=<号> path=<VHDX>`；四条 `CHECK` 全过才算通过。判据见下文"分区核对" |
| 10 | 挂 ISO | `Mount-DiskImage -ImagePath <ISO>` | 无 |
| 11 | 取 ISO 的盘符 | `Get-DiskImage -ImagePath <ISO> \| Get-Volume \| Select-Object -ExpandProperty DriveLetter` | 恰一个盘符，打 `CHECK iso-drive=<盘符> ok` |
| 12 | 取 ISO 里的映像列表 | `Get-WindowsImage -ImagePath <ISO 盘符>:\sources\install.wim` | 打 `CHECK install-wim count=<n> ok` |
| 13 | 按映像名选索引 | 无 | 名字里含 `IoT Enterprise LTSC` 的映像必须恰好一个，选不出时 `FAIL disk image-match ...`，原因写出匹配到的个数与每个映像的 `编号:名字` |
| 14 | 应用映像到 `W:\` | `dism.exe /Apply-Image /ImageFile:<ISO 盘符>:\sources\install.wim /Index=<索引> /ApplyDir:W:\` | 退出码 0 |
| 15 | 写 UEFI 启动文件 | `bcdboot.exe W:\Windows /s S: /f UEFI` | 退出码 0 |
| 16 | 开来宾的测试模式 | `bcdedit.exe /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on` | 退出码 0 |
| 17 | 放 unattend | 无 | 写到 `W:\Windows\Panther\unattend.xml`，内容见下文"unattend" |
| 18 | 建来宾的宿主驱动库目录 | `New-Item -ItemType Directory -Force -Path W:\Windows\System32\HostDriverStore\FileRepository` | 无 |
| 19 | 拷宿主驱动库目录 | `Copy-Item -Path C:\Windows\System32\DriverStore\FileRepository\<目录名> -Destination W:\Windows\System32\HostDriverStore\FileRepository -Recurse -Force` | 源目录不在时 `FAIL disk driver-store missing <源路径>` |
| 20 | 建来宾的固定路径 `C:\rock5t` 与 `C:\rock5t\tmp` | `New-Item -ItemType Directory -Force -Path W:\rock5t\tmp` | 无。`-Force` 连父目录一起建 |
| 21 | 移除两个盘符 | `diskpart.exe /s C:\rock5t\virt\diskpart-letters.txt` | 失败只打 `INFO letter-remove failed letters=S,W exit=<码>`，第 22 步仍然执行 |
| 22 | 卸 VHDX | `diskpart.exe /s C:\rock5t\virt\diskpart-detach.txt` | 退出码 0 |
| 23 | 卸 ISO | `Dismount-DiskImage -ImagePath <ISO>` | 退出码 0 |

建盘的 `diskpart` 脚本（`New-DiskpartScript` 的输出）：

```
create vdisk file="C:\rock5t\virt\rk-guest.vhdx" maximum=40960 type=expandable
select vdisk file="C:\rock5t\virt\rk-guest.vhdx"
attach vdisk
convert gpt
select partition 1
delete partition override
create partition efi size=260
format quick fs=fat32 label="System"
assign letter=S
create partition msr size=16
create partition primary
format quick fs=ntfs label="Windows"
assign letter=W
exit
```

卸盘的 `diskpart` 脚本（`New-DiskpartDetachScript` 的输出）：

```
select vdisk file="C:\rock5t\virt\rk-guest.vhdx"
detach vdisk
exit
```

卸盘之前移除两个盘符的 `diskpart` 脚本（`New-DiskpartLettersScript` 的输出）：

```
select vdisk file="C:\rock5t\virt\rk-guest.vhdx"
select volume=S
remove letter=S
select volume=W
remove letter=W
exit
```

- `convert gpt` 自己建一个 15 MB 的保留（MSR）分区（开发板实测）。建盘脚本先 `select partition 1` 与 `delete partition override` 删掉它，再按 EFI 260 MB、MSR 16 MB、其余 NTFS 建，最终 3 个分区。不删的话盘上有两个 MSR，一个是 `convert gpt` 建的 15 MB，一个是脚本建的 16 MB，分区数也变成 4（开发板实测）。
- `delete partition override` 里的 `override` 让 `diskpart` 删除非数据类的分区，例如 `convert gpt` 建的那个保留分区；不加时这类分区删不掉 `[推断]`。
- `maximum=40960` 是 40 GB 以 MB 计。`type=expandable` 是动态盘，先占很小，按写入增长。
- EFI 260 MB 与 MSR 16 MB 是微软对 UEFI 系统的建议大小。
- 盘符 `S` 与 `W` 是宿主上的临时盘符：`S` 给来宾的 EFI 分区，`W` 给系统分区。这两个字母被别的卷占用时第 4 步就停下，不会改掉那个卷的盘符；改脚本开头的 `$EfiLetter` 与 `$WindowsLetter`。
- 第 20 步建的两个目录是 D3D 用户态驱动在来宾里的固定路径：驱动只在 `C:\rock5t\tmp` 存在时写日志，开关文件也放在这两处，见 [D3D 用户态驱动](../../umd-guest/d3d/README.md)。建盘时就建好，因为 dwm 之类的进程提不了权，运行时建不了目录。建的是 `W:` 盘上的 `rock5t\tmp`，来宾启动后就是 `C:\rock5t\tmp`。
- 第 9 步核对分配好的两个盘符真的落在这块 VHDX 上：`diskpart` 的 `assign letter` 分配失败时不一定会让整份脚本回非 0 退出码，盘符落到别的卷上时后面的 `dism` 就写错卷 `[推断]`。
- 卸盘也用 `diskpart`：挂上是 `diskpart` 做的，卸下用同一个工具，避免两个工具对"挂上"的认定不一致 `[推断]`。

### 现有的 `rk-guest.vhdx`

第 3 步按 `Get-DiskImage` 的 `Attached` 与文件在不在分三种情况：

| 情况 | 输出 | 处理 |
|---|---|---|
| 文件不在 | 无 | 直接建盘 |
| 文件在，`Attached` 为 `True` | `FAIL disk-vhdx attached <VHDX>, detach it first` | 先卸下这块盘再重新运行。脚本不动别人的挂载 |
| 文件在，`Attached` 为 `False`，没给 `-Recreate` | `FAIL disk-vhdx exists <VHDX>, remove it or pass -Recreate` | 手工删掉这个文件，或给 `-Recreate`。脚本不自动删，免得误删做好的硬盘 |
| 文件在，`Attached` 为 `False`，给了 `-Recreate` | `INFO vhdx remove <VHDX>`，然后删掉重建 | 删不掉时 `FAIL disk-vhdx remove failed <VHDX> type=<异常类型> hresult=0x<十六进制>`。见 `Invoke-DiskRecreate` |

`-DryRun -Recreate` 只多打一行 `INFO recreate: an existing vhdx is removed before creating`：`-DryRun` 不查文件系统，看不出硬盘在不在。

### 盘符空闲检查

三个信号任一命中就算占用：`Test-Path S:\` 为真、`Win32_LogicalDisk` 里有这个盘符、`Get-Partition -DriveLetter` 查得到。取值见 `Get-LetterFacts`，判定见 `Test-LetterFree`（均在 `tools/virt/new-guest-vm.ps1`）。`FAIL` 行只写前两个的取值，第三个只参与判定。

理由：板上残留盘符的样子就是前两个一假一真。开发板实测：`Test-Path S:\` 为 `False`，`Win32_LogicalDisk S:` 有 1 条，`Get-Partition -DriveLetter S` 报找不到对象。只看 `Test-Path` 会判成空闲，随后的 `assign letter=S` 返回 `The specified drive letter is not free to be assigned.`（开发板实测）。

### 分区核对

不用 `Get-Partition -DriveLetter S` 与 `Get-Volume -DriveLetter S`：EFI 分区分配了 `S` 之后这两条都报找不到对象（开发板实测）。按它们核对，会把做对的盘判成失败。

分区按 VHDX 的磁盘号取：`Get-Partition -DiskNumber <号>` 取这块盘的全部分区，每个分区带 `AccessPaths`（访问路径）。见 `Get-DiskFactsFromImage`（`tools/virt/new-guest-vm.ps1`）。

盘符对到分区有两条路，任一条命中就算这个盘符落在这个分区：

1. 分区的访问路径里有 `S:\`（或 `W:\`）。
2. 分区的访问路径里有这个盘符所在卷的卷 GUID 路径（`\\?\Volume{…}\`）。卷 GUID 路径由 `mountvol <盘符>: /L` 查出。见 `Get-LetterVolume`、`ConvertFrom-MountvolOutput` 与 `New-DiskMountPlan` 的 `check-partition` 步。

只看第 1 条不够。板上盘挂着、`S` 与 `W` 都已分配时，EFI 分区的访问路径只有一条卷 GUID 路径，没有 `S:\`；`W` 所在的 `Basic` 分区有 `W:\`（开发板实测）。

按盘符查卷 GUID 路径只能用 `mountvol`。EFI 分区分配了 `S` 之后，各种查法的开发板实测结果如下：

| 查法 | 结果 |
|---|---|
| `Test-Path S:\`、`Win32_LogicalDisk` | 看得到 `S` |
| `mountvol S: /L` | `\\?\Volume{12be8bdd-…}\`，与分区 1 的 `AccessPaths` 逐字相同 |
| `Win32_Volume` | 列出这个卷，但 `DriveLetter` 为空，按 `DriveLetter='S:'` 查不到 |
| `Get-Partition` 的 `AccessPaths` | 只有卷 GUID 路径，没有 `S:\`；`Update-HostStorageCache` 之后也一样 |
| `Get-Partition -DriveLetter S`、`Get-Volume -DriveLetter S` | 报找不到对象 |
| `Win32_LogicalDiskToPartition` | `Disk #1, Partition #0` |

脚本不用 `Win32_LogicalDiskToPartition`。它的分区序号从 0 起，而且 `Win32_DiskPartition` 不列 MSR，换成 `Get-Partition` 的 `PartitionNumber` 还要另加规则。开发电脑上一块 GPT 盘的 `PartitionNumber` 是 1 System、2 Reserved、3 Basic，`Win32_DiskPartition` 的 `Index` 是 0 System、1 Basic。这组取值是开发电脑实测，没有开发板记录 `[推断]`。卷 GUID 路径则与访问路径同一写法，直接比对。

`mountvol` 的输出这样处理：退出码 0 且只有一行卷 GUID 路径时，去掉首尾空白取这条路径。没有挂载点时 `mountvol` 回退出码 1，输出一行错误文字，例如 `The system cannot find the file specified.`；这种情况和其它输出一律按查不到处理。错误输出取自开发电脑上的 `mountvol Q: /L`，没有开发板记录 `[推断]`。

判据没有放宽：分区只取这块 VHDX 的，一个卷只有一条卷 GUID 路径。盘符换到的卷不在这块盘上时，照样判 `type=none`。

判据四条，按顺序核，通过一条打一行 `CHECK`：

| 判据 | 通过时的行 | 不通过时的 `FAIL disk` |
|---|---|---|
| 分区数 3 | `CHECK partition count=3 ok` | `partition count=<个数> expected=3` |
| `Reserved` 分区恰好 1 个 | `CHECK msr count=1 ok` | `msr-count=<个数> expected=1` |
| `S` 落在 `System` 分区 | `CHECK letter S type=System ok` | `letter=S type=<实际类型> expected=System volume=<卷 GUID 路径或 none>` |
| `W` 落在 `Basic` 分区 | `CHECK letter W type=Basic ok` | `letter=W type=<实际类型> expected=Basic volume=<卷 GUID 路径或 none>` |

- 分区数与 MSR 数先判：这两条不过时后面两行不打，前面已经通过的 `CHECK` 照打。
- 盘符两条路都对不上任何分区时，类型写 `none`。
- `volume=` 是盘符换到的卷 GUID 路径；`mountvol` 报错、或输出不是一行卷 GUID 路径时写 `none`。`type=none volume=none` 表示 `mountvol` 没查到这个盘符的卷；`type=none volume=\\?\Volume{…}\` 表示查到了，但那个卷不在这块盘上。
- 四条判据任一条不过，`FAIL` 之前每个分区打一行 `INFO partition number=<号> type=<类型> size_mb=<MB> access=<访问路径，逗号分隔，没有写 ->`。用它核对盘符为什么对不上。
- 磁盘号必须是正整数：0 是系统盘，用 0 调用 `Get-Partition` 会把系统盘的分区当来宾盘核对。因此先核对 `Get-DiskImage` 的 `Number`，不是正整数时先收尾，再打 `FAIL disk-disknumber number=<号> path=<VHDX>`。见 `New-DiskMountPlan` 的 `check-partition` 步。

这一步失败时的输出顺序是：两行已通过的 `CHECK`、每个分区一行 `INFO partition`、`INFO step check-partition failed, cleanup follows`、收尾的两条 `CMD diskpart.exe`、末行 `FAIL disk …`。收尾的 `CMD` 行打在 `FAIL` 行之前，核对本身是在盘挂着、盘符还在时做的。

### 移除盘符与卸盘分成两份脚本

`diskpart` 的 `/s` 脚本里一条命令出错，后面的命令都不执行（开发板实测）。两项写在同一份脚本里时，移除盘符失败会连带 `detach vdisk` 也不执行，盘一直挂着。因此分成两份：移除失败只打 `INFO letter-remove failed letters=S,W exit=<码>`，接着仍然卸盘。见 `New-DiskApplyPlan` 的 `diskpart-letters` 步。

必须先移除盘符再卸盘：直接 detach 会把 `S` 留成残留盘符，`Win32_LogicalDisk` 里一直有它（开发板实测）。残留盘符到重启才消失，期间下一次 `assign letter=S` 报盘符不空闲（开发板实测）。先移除再 detach 就没有残留（开发板实测）。


## unattend

写到来宾系统盘的 `Windows\Panther\unattend.xml`，内容由 `New-UnattendText` 生成，仓库里的 `tools\virt\unattend-guest.xml` 是缺省取值下的同一份内容。

| 设置 | 值 | 作用 |
|---|---|---|
| `specialize` 的 `ComputerName` | `rk-guest` | 来宾机器名与虚拟机名一致 |
| `oobeSystem` 的 `OOBE` 三个 Hide 页 | `true` | 跳过许可协议、联网账户、无线设置页 |
| `oobeSystem` 的 `ProtectYourPC` | `3` | 不提示更新与隐私选项 |
| `LocalAccounts` | `rkguest`，组 `Administrators`，`<PlainText>true</PlainText>` | 来宾里的本地管理员。`PlainText=true` 是 unattend 的写法：口令交给系统建账户时不经加密字段，不是把值写进仓库或日志；仓库与日志里是 `&lt;redacted&gt;`。PowerShell Direct 要用它 |
| `AutoLogon` | `true`，账户 `rkguest` | 开机自动登录，省掉每次进来宾点一次 |

> 警告：密码不写在仓库里。`-GuestPassword` 不给时，`new-guest-vm.ps1` 读 `%LOCALAPPDATA%\gpu-win\guest-password.txt`，没有就在真正运行前生成一个 20 位随机密码并写回这个文件（用户目录，不入库；`-DryRun` 只在内存里生成、不落盘）。`FILE` 段与真实运行的日志把密码换成 `&lt;redacted&gt;`，明文只出现在真正写进来宾系统盘的 `unattend.xml` 里。

## Vm：建虚拟机

要 Hyper-V 在运行。命令清单可用 `-Stage Vm -DryRun` 打印。

| 顺序 | 动作 | 命令 |
|---|---|---|
| 1 | 检查硬盘在 | 无。不在时 `FAIL vm-vhdx missing <路径>, run -Stage Disk first` |
| 2 | 导入 Hyper-V 模块 | 无。失败时 `FAIL vm-module Hyper-V module unavailable type=<异常类型> hresult=0x<十六进制>` |
| 3 | 检查同名虚拟机不存在 | 无。存在时 `FAIL vm-exists vm rk-guest exists, run -Stage Remove first` |
| 4 | 建第 2 代虚拟机 | `New-VM -Name rk-guest -Generation 2 -MemoryStartupBytes 4GB -VHDPath <VHDX> -Path C:\rock5t\virt\guest` |
| 5 | 设处理器数 | `Set-VM -Name rk-guest -ProcessorCount 2` |
| 6 | 开来宾控制缓存类型 | `Set-VM -Name rk-guest -GuestControlledCacheTypes $true` |
| 7 | 设低 MMIO 空间 | `Set-VM -Name rk-guest -LowMemoryMappedIoSpace 1GB` |
| 8 | 设高 MMIO 空间 | `Set-VM -Name rk-guest -HighMemoryMappedIoSpace 8GB` |
| 9 | 关检查点 | `Set-VM -Name rk-guest -CheckpointType Disabled` |
| 10 | 关安全启动 | `Set-VMFirmware -VMName rk-guest -EnableSecureBoot Off` |
| 11 | 加 GPU 分区适配器 | `Add-VMGpuPartitionAdapter -VMName rk-guest` |
| 12 | 启动 | `Start-VM -Name rk-guest` |
| 13 | 等 PowerShell Direct 可用 | `Wait-PowerShellDirect -VMName rk-guest -Account rkguest -TimeoutSeconds 900`（`-DirectTimeoutSec`，缺省 900） |

第 6 到 11 步是 GPU 半虚拟化对来宾的设置：第 2 代虚拟机、关安全启动、`GuestControlledCacheTypes`、低 MMIO 1 GB、高 MMIO 至少 8 GB、关检查点、加 GPU 分区适配器 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-paravirtualization]`。

第 13 步不是 cmdlet，是脚本里的等待循环：用 `Invoke-Command -VMName rk-guest -Credential rkguest` 到 `{ $env:COMPUTERNAME }` 试一次，每次尝试之后等 15 秒再试下一次，成功时打 `CHECK powershell-direct name=<来宾机器名> ok`。总时限是参数 `-DirectTimeoutSec`，缺省 900 秒：板上实测 600 秒不够（新盘第一次开机要跑首次设置并重启两次，见 [troubleshooting.md](troubleshooting.md)），按 1.5 倍留余量取 900。到时打 `FAIL powershell-direct timeout=900s vm=rk-guest attempts=<n>`，`attempts=` 是这次试了几次。每一次尝试本身也有上限（15 秒，或时限前剩下的秒数）：来宾整体不响应时 `Invoke-Command -VMName` 不会自己返回，只有外层循环的时限拦不住它。来宾首次启动要装设备并重启一次，起来之前这个调用一直失败。

## Remove：删虚拟机

命令清单可用 `-Stage Remove -DryRun` 打印。

| 顺序 | 动作 | 命令 |
|---|---|---|
| 1 | 让来宾自己关机 | `Stop-VM -Name rk-guest`（集成服务的关机请求，等来宾关完） |
| 2 | 等它变成 `Off`，60 秒还不关就断电 | `Stop-VM -Name rk-guest -TurnOff -Force`。关成了打 `CHECK vm-state=Off ok`；断电后 60 秒还不到 `Off` 时 `FAIL remove-step1 vm-state=<状态> expected=Off` |
| 3 | 删虚拟机 | `Remove-VM -Name rk-guest -Force` |
| 4 | 核对硬盘还在 | 无。末行 `DONE Remove name=rk-guest vm=removed vhdx=kept` |

- 已经关着的虚拟机不做第 1、2 步。
- 第 1 步的命令不能带 `-NoWait`：`Stop-VM` 没有这个参数，带上它整步 `FAIL remove-step1 type=ParameterBindingException`，虚拟机运行时必现（开发板实测）；虚拟机已关时不执行这条命令，同一阶段因此通过（开发板实测）。
- 第 1 步与第 2 步的 `Stop-VM` 都按 60 秒限时（`$StopVmTimeoutSec`）：来宾没应答时 `Stop-VM` 自己不返回，超时打一行 `INFO stop-vm timeout=60s`，第 2 步改用 `-TurnOff -Force` 断电。关机请求发不出时只打一行 `INFO stop-vm request failed type=<异常类型名>`，接着按第 2 步等待：60 秒还不关时打 `INFO vm-state=<状态> stop=force`，再用 `-TurnOff -Force` 直接断电。来宾可能卡在装设备的中间状态，随后就删，等它自己关没有意义。
- 虚拟机不存在时不做第 1 到 3 步，打一行 `INFO vm rk-guest not found` 与末行 `DONE Remove name=rk-guest vm=none vhdx=kept`，退出码 0。理由：这一步要能重复运行。
- `Remove-VM` 不删硬盘文件。硬盘留给下一次使用，要删时手工删 `C:\rock5t\virt\rk-guest.vhdx`。

## Recover：来宾卡在启动画面后的重开

虚拟机停止后再开机，来宾停在 Hyper-V 标志与转圈（原理与依据见 [故障归属与虚拟机退出清理的设计](../../kmd-pv/fault-cleanup/design.md) 的"已知限制"一节：停在这一步的是系统虚拟 PCI 打开流程，与本驱动无关）。板上能开的做法是绕 GPU 分区适配器重开一次，本阶段按它自动执行，命令清单可用 `-Stage Recover -DryRun` 打印。

| 顺序 | 动作 | 命令与核对 |
|---|---|---|
| 1 | 强制关闭（停在启动画面的来宾对关机请求没有应答） | `Stop-VM -Name rk-guest -TurnOff -Force`。已是 `Off` 时跳过。打 `CHECK vm-state=Off ok` |
| 2 | 去掉 GPU 分区适配器 | `Remove-VMGpuPartitionAdapter -VMName rk-guest`。之前打 `CHECK gpup-count-before=<n>`，之后打 `CHECK gpup-count=0 ok` |
| 3 | 不带 GPU 开机 | `Start-VM -Name rk-guest` |
| 4 | 等来宾起来 | `Wait-VmHeartbeat -VMName rk-guest -KeyIfNoContact 13 -TimeoutSeconds 210`。90 秒心跳还是 `NoContact`（来宾常停在修复界面）时经 Hyper-V 的 `Msvm_Keyboard` 发一次回车（键码 13，同板上 19c 的 `KEY 13`），再等 120 秒。到了打 `CHECK heartbeat=<心跳值> ok`，210 秒没到 `FAIL recover-step4 heartbeat=<值> timeout=210s` |
| 5 | 正常关机 | 同 `Remove` 第 1、2 步 |
| 6 | 加回 GPU 分区适配器 | `Add-VMGpuPartitionAdapter -VMName rk-guest`，之后核对个数并打 `CHECK gpup-count=<n> ok` |
| 7 | 再开机并等心跳 | `Start-VM -Name rk-guest`；`Wait-VmHeartbeat -VMName rk-guest -TimeoutSeconds 180`。板上带 GPU 的开机 18～32 秒能到心跳。末行 `DONE Recover name=rk-guest heartbeat=<心跳值>` |

- 心跳是 `Get-VM` 的 `Heartbeat` 属性：`NoContact` 表示集成服务没有应答，`Ok` 开头（如 `OkApplicationsUnknown`）表示来宾在运行。
- 回车注入无法获得键盘实例或失败时只打一行 `INFO key <原因>` 并继续等：来宾不在修复界面时不需要回车。
- 虚拟机不存在时在开始前停下：`FAIL recover-vm vm rk-guest not found, run -Stage Vm first`。

## 纯函数

生成文本的逻辑、取值的解析与两条判定（盘符空闲、分区布局）都是纯函数，不读系统、不写文件，自测直接核对它们的输出。

| 函数 | 输入 | 输出 | 规则 |
|---|---|---|---|
| `Get-DriverStoreDirName` | 一个 `ImagePath` 字符串 | 目录名或 `$null` | 对上 `^\\SystemRoot\\System32\\DriverStore\\FileRepository\\(rk3588gpu\.inf_arm64_[0-9a-fA-F]{16})\\rk3588gpu\.sys$`（不区分大小写）时取目录段，否则 `$null`。目录段必须是 `rk3588gpu.inf_arm64_` 加 16 位十六进制 |
| `Get-DriverStoreInfo` | 注入的 `ImagePath` 或空 | `Dir`、`ImagePath`、`Reason` | 空时读服务键 `rk3588gpu` 的 `ImagePath`；`Reason` 为 `empty`、`format`、`value-missing`、`key-missing`、`read-failed` 之一，成功时为空 |
| `Select-GuestImage` | 映像列表（每项有 `ImageIndex`、`ImageName`）与名字片段 | 一项或 `$null` | 名字里含片段的必须恰好一项，否则 `$null` |
| `New-ImageTable` | 名称列表 | 映像列表 | 按顺序当作 `ImageIndex` 1..n，自测注入用 |
| `New-DiskpartScript` | 配置 | 建盘的 `diskpart` 脚本行 | 见上文 |
| `New-DiskpartDetachScript` | 配置 | 卸盘的 `diskpart` 脚本行 | 见上文 |
| `New-DiskpartLettersScript` | 配置 | 移除两个盘符的 `diskpart` 脚本行 | 见上文 |
| `New-UnattendText` | 配置 | unattend 的 XML 行 | 见上文。账户名与密码做 XML 转义 |
| `Test-LetterFree` | 一个盘符与事实对象 | `Free` 与 `Reason` | 三个信号任一命中就不空闲，见上文"盘符空闲检查" |
| `Test-DiskLayout` | 事实对象 | `Ok`、`Checks`、`Reason` | 四条判据，见上文"分区核对"。盘符按访问路径里的 `S:\`，或事实对象 `Volumes` 里这个盘符的卷 GUID 路径，对到分区。`Checks` 是已经通过的那几行 `CHECK` 的文字 |
| `Format-PartitionLines` | 事实对象 | `INFO partition …` 行 | 每个分区一行，判据不过时打在 `FAIL` 之前 |
| `ConvertFrom-MountvolOutput` | `mountvol` 的退出码与输出行 | 卷 GUID 路径或空串 | 退出码 0 且去掉空白后只有一行 `\\?\Volume{<36 位>}\` 时返回这一行，否则空串。live 与事实文件共用 |
| `Read-DiskFacts` | 一个事实文件的路径 | 事实对象 | 把文件读成与 live 同一个形状，只给自测用。`mountvol` 行经 `ConvertFrom-MountvolOutput` 填 `Volumes`。无法识别的行跳过 |
| `New-DiskMountPlan` | 配置 | 计划项数组 | `Disk` 前半段：第 4 到 12 步 |
| `New-DiskApplyPlan` | 配置与映像索引 | 计划项数组 | `Disk` 的后半段：第 14 到 23 步。索引为 0 时命令里写 `<index>` |
| `New-VmPlan` | 配置 | 计划项数组 | `Vm` 的第 4 到 13 步 |
| `New-RemovePlan` | 配置 | 计划项数组 | `Remove` 的两条命令：第 1、2 步的关机与等待核对，第 3 步的删虚拟机 |
| `New-RecoverPlan` | 配置 | 计划项数组 | `Recover` 的八条命令：Recover 表的第 1 到 7 步 |

计划项有两类：命令项带命令文本、运行时文本与执行它的脚本块，文件项带路径与全部内容。两种运行按同一个计划项、同一顺序走，`CMD` 行的条数与顺序一致。命令文本与脚本块是两处分别写的字符串：命令文本不由脚本块生成。改了脚本块的参数，要同时改同一项的命令文本，否则 `-DryRun` 打出的内容与真实执行不符。

配置是脚本开头的一组固定取值，自测与文档都以它们为准：

| 取值 | 值 |
|---|---|
| 虚拟机名 | `rk-guest` |
| 来宾账户与密码 | `rkguest`；密码按参数或用户目录里的值，不写进仓库 |
| 来宾机器名 | `rk-guest` |
| 来宾硬盘 | `C:\rock5t\virt\rk-guest.vhdx`，40 GB 动态 |
| 映像 | `C:\rock5t\virt\iot-ltsc-arm64.iso`，`sources\install.wim` |
| 映像名片段 | `IoT Enterprise LTSC` |
| 分区 | EFI 260 MB、MSR 一个 16 MB、其余 NTFS |
| 宿主的临时盘符 | `S`（EFI）、`W`（系统） |
| 处理器与内存 | 2 个、4 GB |
| MMIO | 低 1 GB、高 8 GB |
| 等 PowerShell Direct | 900 秒（参数 `-DirectTimeoutSec` 的缺省值；每次尝试另有 15 秒上限） |

## 驱动库目录名

宿主驱动库目录名从注册表取，不解析 `pnputil` 的本地化输出：

```
HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu
    ImagePath = \SystemRoot\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<16 位十六进制>\rk3588gpu.sys
```

脚本只认 `rk3588gpu.inf_arm64_<16 位十六进制>` 这种目录名，取它拷到来宾的 `%windir%\system32\HostDriverStore\FileRepository\` 下。`FileRepository` 下别的名字（例如 `foo`）或哈希位数不对的目录按 `format` 处理，不拷。这一条是 GPU 半虚拟化的要求：正式版系统不自动把宿主驱动库拷进来宾 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-paravirtualization]`。来宾系统把注册值里的宿主全路径翻译成这个目录。INF 的注册值保持宿主路径，不为来宾另写一套；板上在 OpenCL 上已确认装入的是 `HostDriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\` 下的文件（开发板实测）。

`DRIVERSTORE` 行的五种原因：

| 原因 | 含义 | 处理 |
|---|---|---|
| `key-missing` | 服务键 `rk3588gpu` 不在 | 驱动没装。先装驱动再做硬盘 |
| `value-missing` | 键在但没有 `ImagePath` 值 | 同上，查 `pnputil /enum-drivers` 的原文 |
| `empty` | `ImagePath` 是空串 | 同上 |
| `format` | 形式不合（例如指向别处） | 行里带 `imagepath=<取值>`，照它核对 |
| `read-failed` | 读注册表抛异常 | 多半不是管理员 |

Disk 阶段没解析出目录名时停下：来宾缺驱动库就看不到 GPU，硬盘做出来也没用。

## -DryRun 的输出

`-DryRun` 打三类内容，都不执行、不写文件：

1. `STAGE` 与 `INFO`，`Disk` 还打 `DRIVERSTORE` 与 `IMAGE`。
2. 每个将写的文件：`FILE <路径>`、每行内容以 `| ` 开头、`END FILE`。
3. 每条将执行的命令：`CMD <命令>`，顺序与真实运行相同。

> 警告：`FILE` 段打出来的来宾 `unattend.xml` 里密码位已换成 `&lt;redacted&gt;`；真实运行也按同一规则打日志。真密码只在真正写进来宾系统盘的那份文件里，输出不要外贴。

在电脑上运行一次（没有驱动、没有 ISO）：

```
pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DryRun
```

输出（省略中间的文件内容）：

```
STAGE Disk
INFO dry-run: no command runs, no file is written
DRIVERSTORE dir=none reason=key-missing imagepath=-
CMD Test-LetterFree S,W
FILE C:\rock5t\virt\diskpart-disk.txt
| create vdisk file="C:\rock5t\virt\rk-guest.vhdx" maximum=40960 type=expandable
| ...
END FILE
FILE C:\rock5t\virt\diskpart-detach.txt
| ...
END FILE
FILE C:\rock5t\virt\diskpart-letters.txt
| ...
END FILE
CMD diskpart.exe /s C:\rock5t\virt\diskpart-disk.txt
CMD Get-Partition -DiskNumber <vhdx-disk> | Select-Object PartitionNumber, Type, Size, AccessPaths
...
IMAGE index=<index> name=<name>
CMD dism.exe /Apply-Image /ImageFile:<iso-drive>:\sources\install.wim /Index=<index> /ApplyDir:W:\
...
CMD New-Item -ItemType Directory -Force -Path W:\rock5t\tmp
CMD diskpart.exe /s C:\rock5t\virt\diskpart-letters.txt
CMD diskpart.exe /s C:\rock5t\virt\diskpart-detach.txt
CMD Dismount-DiskImage -ImagePath C:\rock5t\virt\iot-ltsc-arm64.iso
DONE Disk dry-run
```

三份 `FILE` 段都在第一条 `CMD diskpart.exe` 之前打出来：真实运行时它们也在 attach 之前写好，中途任何一步失败都能靠后两份收尾。

要看具体索引时给 `-ImageNames` 与 `-DriverImagePath` 注入取值：

```
pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DryRun -DriverImagePath "\SystemRoot\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_d5224e0122d4b74d\rk3588gpu.sys" -ImageNames "Windows 11 Enterprise,Windows 11 IoT Enterprise LTSC"
```

结果里有 `DRIVERSTORE dir=rk3588gpu.inf_arm64_d5224e0122d4b74d`、`IMAGE index=2 name=Windows 11 IoT Enterprise LTSC`，`dism` 那一行是 `/Index=2`。自测核对的就是这一份输出。

## 宿主机要求

| 项 | 要求 |
|---|---|
| 系统 | Windows 11 IoT 企业版 LTSC ARM64，26100（开发板实测） |
| Shell | pwsh 7，以管理员身份运行。`diskpart`、`bcdedit` 与建虚拟机都要管理员 |
| 驱动 | 本项目 GPU 内核驱动已装，服务键 `rk3588gpu` 有 `ImagePath` |
| 磁盘空间 | ISO 5,121,449,984 字节，VHDX 上限 40 GB。C 盘空闲按 60 GB 核 |
| 映像 | `C:\rock5t\virt\iot-ltsc-arm64.iso`，先用 `Get-WindowsImage` 核对里面 IoT 企业版 LTSC 的映像名 |
| 盘符 | 宿主上 `S` 与 `W` 没被占用，也没有此前失败留下的残留盘符。脚本在建盘之前查三个信号，占用时 `FAIL disk letter=<盘符> in use testpath=<True\|False> logicaldisk=<True\|False>` |
| 已有的 `rk-guest.vhdx` | 要么删掉，要么给 `-Recreate`。挂着时脚本不动它，打 `FAIL disk-vhdx attached ...` |
| Vm 阶段 | Hyper-V 组件已启用，虚拟机监控程序在运行（`Get-VMHost` 能出结果），`vmms` 服务在运行 |
| Remove 阶段 | 同上。虚拟机不存在时也能运行，退出码 0 |
| Recover 阶段 | 同上，且虚拟机必须已按 `Vm` 阶段建好。等心跳与回车注入都经 Hyper-V，第 4 步最长约 3.5 分钟 |

## 来宾账户与测试模式

- 来宾账户 `rkguest`，本地管理员，密码由 `new-guest-vm.ps1` 的参数或用户目录里的 `guest-password.txt` 提供（不写进仓库），由 unattend 建立，开机自动登录。PowerShell Direct 用这个账户进来宾。
- 密码不在仓库里：`tools\virt\new-guest-vm.ps1` 把值（`-GuestPassword` 或生成的）写进 `%LOCALAPPDATA%\gpu-win\guest-password.txt`，另两份脚本从那里读。只有来宾用它，板上的 `Administrator` 与开发板自己的账户不受影响。该文件的 ACL 收紧到当前用户、`Administrators`（S-1-5-32-544）与 `SYSTEM`（S-1-5-18）完全控制（去掉继承的其它 ACE；照 `tools\board\sdwin\write-sd.ps1` 的做法）。换密码时删掉这个文件再重建来宾，或在来宾里改密码并同步这个文件。
- 来宾 BCD 开测试模式（`testsigning on`）：本项目的驱动不是微软签名的，来宾里没有测试模式就加载不了。宿主的测试签名说明见[签名](../../../install/package/signing/README.md)。
- 来宾不做激活、不联网、不加域。它只用来运行屏幕外的命令行测试。

## 失败处理

| `FAIL` 的步骤 | 原因 | 处理 |
|---|---|---|
| `usage` | `-GuestRoot` 不是绝对路径，或含 `"`、`<`、`>`、`\|` | 改成 `C:\rock5t\virt` 一类的绝对路径 |
| `disk-iso` | 映像不在那个路径 | 把映像拷到 `C:\rock5t\virt\iot-ltsc-arm64.iso`，再用 `Get-Item` 核对大小 |
| `disk` + `letter=<盘符> in use testpath=… logicaldisk=…` | 宿主盘符 `S` 或 `W` 被占用，或此前失败留下了残留盘符 | 两个取值一假一真是残留盘符，重启后消失；都是 `True` 是别的卷占着，腾出这个盘符，或改脚本开头的 `$EfiLetter` 与 `$WindowsLetter`。见 [troubleshooting.md](troubleshooting.md) |
| `disk-driverstore` | 驱动库目录名没解析出来 | 见上文"驱动库目录名"的五行原因 |
| `disk-vhdx` | 已有的 `rk-guest.vhdx` 挂着、没给 `-Recreate`、或删不掉 | 行里写的是 `attached`、`exists`、`remove failed` 三者之一。挂着先卸下；`exists` 时删掉文件或加 `-Recreate` |
| `disk-disknumber` | `Get-DiskImage` 给出的磁盘号不是正整数 | 行里带磁盘号与路径。多半是这块 VHDX 没真的挂上，重新运行 `-Stage Disk` |
| `disk` + `partition count=`、`msr-count=`、`letter=<盘符> type=… volume=…` | 建盘脚本没有全部生效，或盘上的分区布局与预期不同 | 行里带实际个数或实际类型。`FAIL` 之前的 `INFO partition` 行列出这块盘每个分区的类型与访问路径。`type=none` 时按 `volume=` 的取值判断，见上文"分区核对"。先按 `diskpart-disk.txt` 的实际内容核对，再用 `-Recreate` 重做 |
| `disk` + `vhdx not attached` | 第 9 步取分区时这块 VHDX 没挂着 | 前面某一步把它卸下了，或别处动过它。重新运行 `-Stage Disk` |
| `disk` | `diskpart`、`dism`、`bcdboot`、`bcdedit` 之一回了非 0 退出码，或映像名选不出 | 行里带工具名与退出码。`disk` 打在前面几条 `CMD` 之后，按最后一条 `CMD` 判断是哪一步 |
| `vm-vhdx` | 硬盘不在 | 先运行 `-Stage Disk` |
| `vm-module` | 没有 Hyper-V 的 PowerShell 模块 | 启用 Hyper-V 组件并重启 |
| `vm-exists` | 同名虚拟机已经在了 | 运行 `-Stage Remove` 再建；或给虚拟机改名 |
| `vm-step<n>` | 第 n 条命令失败 | 行里带异常类型或脚本写的英文原因。常见原因：`vmms` 没起来、内存不够、`Add-VMGpuPartitionAdapter` 时虚拟机没关（本脚本按顺序建，不会出现）、驱动没报半虚拟化能力 |
| `powershell-direct` | `-DirectTimeoutSec`（缺省 900 秒）内没能用 `rkguest` 进来宾，行里带试了几次（`attempts=<n>`） | 见下一节 |
| `remove-module` | 没有 Hyper-V 的 PowerShell 模块 | 同上 |
| `remove-step<n>` | 关机或删虚拟机失败 | 先看 `Get-VM rk-guest` 的状态。删不掉时用 `Get-VM rk-guest \| Stop-VM -Force` 再运行一次 |
| `recover-vm` | 虚拟机不存在 | 先运行 `-Stage Vm` |
| `recover-module` | 没有 Hyper-V 的 PowerShell 模块 | 同 `vm-module` |
| `recover-step<n>` | 第 n 条命令失败 | 常见的是第 1 步断电后仍不到 `Off`（`Get-VM rk-guest` 看状态）、第 2 步适配器删不干净（看 `Get-VMGpuPartitionAdapter`）、第 4 或 7 步心跳超时（看虚拟机窗口停在哪个画面）。第 4 步超时且 `INFO key` 显示注入失败时，手工在虚拟机窗口按一次回车再运行 |

- Disk 阶段中途失败时，先打一行 `INFO step <步骤名> failed, cleanup follows`，再收尾，末行才是 `FAIL`。见 `Invoke-DiskStage`（`tools/virt/new-guest-vm.ps1`）。收尾的 `CMD` 行因此排在 `FAIL` 行之前，不表示失败的核对排在收尾之后。
- 收尾按 `Get-DiskImage` 的 `Attached` 判断盘挂上没有，不看脚本里的运行时标记：`diskpart /s` 中途出错时那一步不返回，标记无法置上。见 `Invoke-DiskCleanup`（`tools/virt/new-guest-vm.ps1`）。挂着的先运行 `diskpart-letters.txt` 移除 `S` 与 `W`，再运行 `diskpart-detach.txt`，各打一条 `CMD` 行。移除失败打 `INFO letter-remove failed letters=S,W exit=<码>`，卸下失败打 `INFO detach-vdisk failed path=<VHDX>`；挂过 ISO 的再卸 ISO，失败打 `INFO dismount-iso failed path=<ISO>`。收尾不影响原来的 `FAIL` 行与退出码。
- 排除原因后重新运行 `-Stage Disk` 之前，先确认 VHDX 没被挂着：`(Get-DiskImage -ImagePath C:\rock5t\virt\rk-guest.vhdx).Attached` 为 `False`。已经被上一次失败留在挂上状态时，删掉它再重新运行：`Remove-Item C:\rock5t\virt\rk-guest.vhdx`。脚本不自动删，免得误删做好的硬盘。
- 修好之后如果 `Test-Path S:\` 为 `False` 但 `Win32_LogicalDisk` 里还有 `S:`，那是残留盘符，重启开发板才会消失。见 [troubleshooting.md](troubleshooting.md)。

### PowerShell Direct 进不去

按顺序查：

1. 看 `Get-VM rk-guest` 的 `State` 与 `Heartbeat`。`Off` 说明来宾没起来或被关掉，看虚拟机的启动画面。
2. 来宾的系统盘是 `-Stage Disk` 做的那块，若做的时候驱动库或 unattend 没拷进去，来宾会停在 OOBE 或登录页。挂上硬盘核对这些文件在不在。
3. 来宾账户 `rkguest`，本地管理员，开机自动登录。密码按 `-GuestPassword` 或 `%LOCALAPPDATA%\gpu-win\guest-password.txt` 里的值（不写进仓库）。来宾的 `rkguest` 密码与这个文件里的值不一致时（来宾是上一次用别的密码做的），PowerShell Direct 用它进不去：删除该文件并重新做硬盘，或在来宾里改密码后把同一个值写回文件。
4. 虚拟机监控程序没起来时（`HypervisorPresent` 为 `False`），`vmms` 无法启动，第 4 步就失败，执行不到这一步。

## 已知不确定项

- 用 `diskpart` 挂上的 VHDX 能不能用 `Dismount-VHD` 卸下：没有开发板记录。因此卸下也用 `diskpart`，见上文。
- 开发板实测：改用 `mountvol` 之后的 `-Stage Disk` 通过，`S`、`W` 两个盘符核对通过。手工实验中，`mountvol S: /L` 的输出与 EFI 分区的访问路径逐字相同（开发板实测）。`W` 的 `mountvol` 输出没有原文，那次实验只给 `S` 分配了盘符；`W` 按访问路径里的 `W:\` 就对得上。
- `mountvol` 没有挂载点时的退出码与错误文字只在开发电脑上看过：退出码 1，输出 `The system cannot find the file specified.`。脚本只认"退出码 0 且一行卷 GUID 路径"，其余都按查不到处理，因此错误文字的语言不影响判定。
- `delete partition override` 在 `convert gpt` 没有建出分区 1 时的行为 `[推断]`：开发板实测中每次 `convert gpt` 都建了一个 15 MB 的 `Reserved`，没遇到过没有的情况。那时这一条以非 0 退出码停下，还是删掉别的分区，没有原文。
- ISO 里 `install.wim` 的映像名与个数：开发板实测 `-Stage Disk` 通过。名字里含 `IoT Enterprise LTSC` 的映像不是恰好一个时第 13 步会停下，因此这块 ISO 里恰好一个。开发板实测：`install.wim` 有 3 个映像，选中第 2 个（`Windows 11 IoT Enterprise LTSC`）。其余 2 个映像名没有开发板记录。
- `Get-WindowsImage` 的 `ImageIndex` 与 `-ImageNames` 注入列表的顺序一致：按 DISM 的编号规则推断，只影响自测，板上不用。
- 来宾首次启动到 PowerShell Direct 可用要多久：10 分钟是按"装设备并重启一次"估的，超时后可以加大 `$DirectTimeoutSec`。
- `Windows\Panther\unattend.xml` 在应用映像后的首次启动被读：开发板实测 `-Stage Vm` 以 `rkguest` 经 PowerShell Direct 进入来宾。这个账户由 unattend 建立，据此 unattend 被读过 `[推断]`。
- 高 MMIO 8 GB 与板上 12 GB 内存的余量：按微软要求的"至少 8 GB"取最小值，来宾用 4 GB 内存。开发板实测按这组取值 `-Stage Vm` 通过；宿主与来宾同时高负载时的余量没有开发板记录。
- Recover 阶段的回车注入经 Hyper-V WMI（`Msvm_Keyboard` 的 `PressKey`，键码 13）实现：开发板实测中的 `KEY 13 return=0` 是监控程序发的，注入实现不在本仓库，`Msvm_Keyboard` 在第 2 代虚拟机上可用未验证。注入失败只打 `INFO key <原因>` 继续等心跳，等待超时才 `FAIL`；到时手工在虚拟机窗口按一次回车再运行。
- Recover 阶段第 2 步的 `Remove-VMGpuPartitionAdapter -VMName rk-guest` 省略 `-AdapterId`：按微软文档该参数可选 `[网页: https://learn.microsoft.com/en-us/powershell/module/hyper-v/remove-vmgpupartitionadapter]`，省略时删这台虚拟机的 GPU 分区适配器；本机没有 Hyper-V 组件，未实际运行过，删后按 `Get-VMGpuPartitionAdapter` 个数为 0 核对。
- Recover 阶段第 5 步的 `Stop-VM`（不带 `-TurnOff`）等不等来宾关完没有开发板记录：若它等待，第 2 步的等待立即通过；若不等待，由第 2 步一直等到来宾关完。两种行为下脚本都能结束。来宾对关机请求没有应答时它可能一直等待，此时手工断电再运行。
