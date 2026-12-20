# 休眠诊断与上板步骤

本文件写只读诊断脚本 `tools/board/hiber-diag.ps1` 的用法、判读规则，以及在本板做一次真休眠的上板步骤。脚本不改任何系统设置。

- 文档号：`KMD-HIB-PLAT`。

## 诊断脚本

脚本收集这些系统事实：`powercfg /a`、`HibernateEnabled` 与 `HiberbootEnabled`、`Kernel-Boot` 16/20/27/29、`Kernel-Power` 40/41/42/107/109、`Power-Troubleshooter` 1、`volmgr` 46/161/162、`bcdedit /enum {current}` 的恢复对象。

```
pwsh -NoProfile -File tools\board\hiber-diag.ps1
pwsh -NoProfile -File tools\board\hiber-diag.ps1 -Since "<时刻>"
pwsh -NoProfile -File tools\board\hiber-diag.ps1 -Since "<时刻>" -EventFile <events.xml>
```

- 每项一行 `HIBER <key>=<value>`，全英文，末行是判读。
- `-Since <时刻>` 只过滤事件日志；`powercfg`、注册表与 BCD 读的是当前状态。时刻按本机区域格式解析。
- `-EventFile <文件>` 用文件里的事件代替本机系统日志，给单测和离线复诊用。文件是 `<Events>` 根下放若干条 `Get-WinEvent` 的 `ToXml()` 原文；`-Since` 照样过滤。给了这个参数时多一行 `HIBER event_file=<文件名> events=<条数>`，`powercfg`、注册表与 BCD 仍是本机的。
- `Kernel-Power` 41 单独取 `SleepInProgress` 与 `Checkpoint`：`SleepInProgress` 5 是 `PowerSystemHibernate`，即掉电时系统正在去 S4 的转换中 `[SDK: km/wdm.h:11062][推断]`。
- 只调用只读命令：`powercfg /a`、注册表读、`Get-WinEvent`、`bcdedit /enum`。不调用开休眠、改启动项或写注册表的命令。
- 退出码：0 正常；2 是参数用法不对：`-Since` 解析失败时输出 `HIBER error=bad-since ...`，`-EventFile` 读不了或不是 XML 时输出 `HIBER error=bad-event-file ...`，两种都不给判读。

输出键：

| 键 | 内容 |
|---|---|
| `since` | 过滤起点；没给 `-Since` 时为 `all` |
| `powercfg_s1`、`powercfg_s2`、`powercfg_s3`、`powercfg_s0_low_power_idle` | `yes` 或 `no`。按 `powercfg /a` 每段里有没有原因行判断可用性，不认各语言的状态名与段序 |
| `hibernate_enabled`、`hiberboot_enabled` | `0`、`1` 或 `missing`（值不存在） |
| `kernel_boot_16`、`kernel_boot_20`、`kernel_boot_27`、`kernel_boot_29` | 条数、最后一条时刻与关键字段 |
| `kernel_power_40`、`kernel_power_42`、`kernel_power_107`、`kernel_power_109` | 条数与最后一条时刻 |
| `kernel_power_41` | 条数、时刻、`sleep_in_progress`、`checkpoint`、`bugcheck` |
| `power_troubleshooter_1` | 条数与休眠写入、唤醒时刻 |
| `volmgr_46` | 转储栈初始化失败的条数与时刻 |
| `volmgr_161` | 转储写的过程中出错的条数、最后一条时刻与 `progress`（`BugCheckProgress`，事件的第 2 个插入串）；没有时 `count=0 last=none progress=none` |
| `volmgr_162` | 转储写成功的条数与最后一条时刻 |
| `event_file` | 只在给了 `-EventFile` 时出现：文件名与读到的事件条数 |
| `bcd_resume_object`、`bcd_recovery_sequence`、`bcd_recovery_enabled` | 恢复对象；没有该字段写 `none`，读不到 BCD 写 `unavailable` |
| `bcd_status` | `ok` 或 `unavailable`（非管理员常见） |
| `verdict` | 末行判读 |

## 判读

| 末行 | 含义 | 依据 |
|---|---|---|
| `HIBER verdict=resume-failed status=…` | 窗口内有 `Kernel-Boot` 16：恢复程序尝试过，状态码就是原因 | 16 表示从休眠恢复失败并带错误状态 |
| `HIBER verdict=resume-dump-failed progress=…` | 没有 16，窗口内有 `volmgr` 161：恢复尝试失败，失败时的蓝屏转储也没有写成，`progress` 是最后一条 161 的 `BugCheckProgress` | 161 的消息是“转储文件创建失败，因为在创建转储期间出错”`[SDK: shared/ntiologc.h:1002-1008]`；休眠映像与蓝屏转储共用同一条转储栈；实验 2 证实休眠结束时映像完整，161 来自恢复尝试里的蓝屏转储 |
| `HIBER verdict=image-not-written` | 没有 16，`Kernel-Boot` 27 的 `BootType` 为 0（冷启动），且 `Kernel-Power` 41 的 `SleepInProgress` 为 5（掉电时在去 S4） | 说明没有尝试恢复，映像没写完或恢复标志没设 |
| `HIBER verdict=resumed` | 窗口内有 `Kernel-Power` 107 或 `Power-Troubleshooter` 1 | 107 是已恢复；电源疑难解答 1 只在恢复成功后出现 |
| `HIBER verdict=unknown` | 以上都不成立，例如休眠关着、窗口里没有一次休眠尝试 | — |

旧脚本写过的 `image-write-failed` 已改名为 `image-not-written`；验证记录里的旧值只作历史读数。

- `Kernel-Boot` 27 的 `BootType`：0 冷启动、1 快速启动、2 休眠恢复。
- `Kernel-Boot` 20 的 `LastShutdownGood` 为假、`Kernel-Power` 41 带检查点 16，都只是辅助信息；检查点 16 的含义未查到。
- `volmgr` 46 表示转储栈初始化失败。休眠映像与蓝屏转储共用同一条转储栈，这条出现时先查存储栈。
- 判读按表中顺序取第一条成立的。`resume-dump-failed` 排在 `image-not-written` 前面：本板恢复失败那一轮两条都成立，161 更具体。
- 蓝屏转储写失败也记 161。窗口里同时有蓝屏时，看 `kernel_power_41` 的 `sleep_in_progress`：5 是休眠，0 是别的原因。
- `progress` 的格式与本板的取值见 [platform.md](platform.md) 的“休眠写盘”。
- 本板休眠后的 161 来自断电后那次恢复尝试里的蓝屏转储，不表示映像没写完（实验 2 已验证）；映像与文件头是完整的，见 [platform.md](platform.md) 的“休眠写盘”。末行的名字 `resume-dump-failed` 在本板上要按这一条理解：恢复尝试失败，失败时的蓝屏转储也没有写成。

## 上板步骤

改系统设置，并按约定时间做一次人工断电。

1. 开休眠并关快速启动：`powercfg /h on`，确认 `HiberbootEnabled` 为 0。
2. 在 Armbian 的 `/etc/fstab` 里给 Windows 分区那一行临时加 `noauto`，先备份原文件。断电后会先进 Armbian，它缺省以读写方式挂 Windows 分区，有效的休眠映像不能被这样挂。
3. 运行 `hiber-diag.ps1` 记下起点，保存完整输出。
4. 设一次性从 Windows 启动，运行 `shutdown /h`。
5. 板子写完会自己断电（蓝绿灯闪烁后转绿灯常亮），按电源键开机。一次性启动项断电后会丢，开机进 Armbian。
6. 在 Armbian 里只读看休眠文件头，不挂分区：`ntfscat /dev/nvme0n1p4 hiberfil.sys | head -c 64 | od -A x -t x1z`。前 4 字节 `HIBR` 是可恢复的映像，`WAKE` 是映像已被恢复程序用过或已作废。
7. 重启开发板进入 Windows（设一次性启动项后重启），再用 `tools/board/reboot-wait.sh wait 600` 等 Windows 起来。
8. 运行 `hiber-diag.ps1 -Since <休眠时刻>` 复诊，按“判读”一节的五种结论记录。恢复尝试失败、失败时的蓝屏转储没有写成时，末行是 `HIBER verdict=resume-dump-failed progress=<值>`。
9. 测完关休眠：`powercfg /h off`；把 Armbian 的 `fstab` 换回原文件。

- 要比较硬盘的上电与非正常断电计数时，在 Armbian 里运行 `smartctl -A /dev/nvme0`。每进一次 Armbian 非正常断电也加一，要用同样进出 Armbian 的正常关机作对照。
- 关系统盘写缓存的设置会存进硬盘：只删注册表里的 `UserWriteCacheSetting` 不会恢复，要先设回 1、重启确认打开，再删。

- 恢复成功时，内核日志有温路径的 D3 与 `warm resume OK`，显示恢复入口有判定行，桌面与休眠前一致，dwm 没有丢设备。
- 恢复不成功时，按诊断脚本的判读记录是映像没写完、恢复被拒及状态码，还是恢复时的蓝屏转储没写成。归入平台问题，不作休眠驱动改造的失败判据。
- 第 4 步设了一次性启动项，断电后按电源键会先尝试恢复，第 6 步读到的已是恢复之后的文件头 `[推断]`。要读休眠刚结束时的文件头，按下一节的实验 2 不设一次性启动项。

## 休眠恢复的分辨实验

按代价从低到高排。原理与要分辨的推断见 [platform.md](platform.md) 的“休眠写盘”。三个实验都在开发板上做；Armbian 一侧以 root 运行。

### 实验 1：这块盘是否拒绝 Identify CNS 06h

只在 Armbian 里发三条 Identify 命令，不重启，不改设置，不需要批准。每条被拒的命令会在硬盘错误日志里多记一条。

1. 读错误日志与计数：

   ```
   smartctl -A -l error /dev/nvme0
   ```

2. 经 NVMe 管理命令透传发 Identify `CNS 01h`、`CNS 06h`（`NSID` 为 `0xFFFFFFFF`）、`CNS 06h`（`NSID` 为 0），打印返回值：

   ```
   python3 - <<'EOF'
   import ctypes, fcntl, os, struct
   fd = os.open('/dev/nvme0', os.O_RDONLY)
   buf = ctypes.create_string_buffer(4096)
   def identify(cns, nsid, csi):
       cmd = bytearray(struct.pack('<BBHIIIQQIIIIIIIIII', 0x06, 0, 0, nsid, 0, 0, 0, ctypes.addressof(buf), 0, 4096, cns, csi << 24, 0, 0, 0, 0, 0, 0))
       try:
           return 'status=0x%x' % fcntl.ioctl(fd, 0xC0484E41, cmd)
       except OSError as e:
           return 'errno=%d' % e.errno
   for cns, nsid in ((0x01, 0), (0x06, 0xFFFFFFFF), (0x06, 0)):
       print('cns=0x%02x nsid=0x%08x %s' % (cns, nsid, identify(cns, nsid, 0)))
   EOF
   ```

3. 再读一次错误日志与计数：

   ```
   smartctl -A -l error /dev/nvme0
   ```

- 看哪一行：第 2 步的三行 `cns=… status=…`；第 3 步与第 1 步的 `Error Information Log Entries` 之差，第 3 步最新一条的 `CmdId` 与 `Status`。
- `0xC0484E41` 是 Linux 的 `NVME_IOCTL_ADMIN_CMD`；返回值大于 0 时是 NVMe 状态，低 8 位是状态码，`0x2` 是 Invalid Field in Command。
- 判读：
  - `cns=0x01` 为 `status=0x0`，两条 `cns=0x06` 的状态码都是 `0x2`，条数多 2：这块盘拒绝 `CNS 06h`。Windows 每次初始化控制器都发这条命令，休眠一轮多出的两条错误来自休眠时的两次转储模式初始化，是副作用。
  - `cns=0x06` 返回 `status=0x0`：盘接受这条命令，被拒的是别的命令，错误计数的解释要另查；与恢复失败的推断无关。
  - `cns=0x01` 也失败或返回 `errno`：透传本身没通，结论作废。

### 实验 2：不设一次性启动项休眠，再单独做一次恢复

需要批准开休眠（改系统设置），并在休眠断电后按一次电源键。

1. 在 Armbian 里按“上板步骤”第 2 步处理 `fstab`：备份原文件，给 Windows 分区那一行加 `noauto`。
2. 切回 Windows，开休眠：

   ```
   powercfg /h on
   ```

3. 查看转储设置里有没有 `ResumeCapable`（缺省没有）：

   ```
   reg query HKLM\SYSTEM\CurrentControlSet\Control\CrashControl
   ```

4. 运行 `hiber-diag.ps1`，保存完整输出，记下时刻。结果：`HIBER hiberboot_enabled=0`。
5. 不设一次性启动项，直接休眠：

   ```
   shutdown /h
   ```

6. 板子断电后按电源键。结果：按启动顺序进 Armbian，中途不进 Windows。
7. 在 Armbian 里读文件头前 64 字节：

   ```
   ntfscat /dev/nvme0n1p4 hiberfil.sys | head -c 64 | od -A x -t x1z
   ```

8. 读进度变量：

   ```
   od -A x -t x1 /sys/firmware/efi/efivars/BugCheckProgress-ba57e015-65b3-4c3c-b274-659192f699e3
   ```

9. 读硬盘计数与错误日志：

   ```
   smartctl -x /dev/nvme0
   ```

10. 用 Linkr 每 2 秒截一张屏，持续 3 分钟。
11. 在 Armbian 里切到 Windows（设一次性启动项并重启）。

12. 板子起来后：进的是 Armbian，重做第 7 至第 9 步；进的是 Windows，运行 `hiber-diag.ps1 -Since <第 5 步的时刻>`。
13. 测完在 Windows 里关休眠：

    ```
    powercfg /h off
    ```

14. 把 Armbian 的 `fstab` 换回第 1 步备份的原文件。

- 看哪一行：第 7 步前 4 字节；第 8 步第 5～8 字节；第 9 步的 `Power Cycles`、`Unsafe Shutdowns` 与最新错误条目；第 10 步截屏里的恢复进度与蓝屏的停止代码；第 12 步的同样三项或诊断末行。
- 判读：
  - 第 7 步是 `HIBR`，第 8 步为 0：映像与文件头写完且有效，以前读到的 `WAKE` 与 `0x00040049` 都来自断电后那次恢复尝试。第 9 步与普通关机相比若不再多一次上电与非正常断电，多出的那次也来自恢复尝试。
  - 第 7 步已是 `WAKE`，或第 8 步已是 `0x00040049`：问题在休眠这一次内部，恢复尝试的推断不成立，改用内核调试器（需要批准）。
  - 第 10 步截到蓝屏 `INTERNAL_POWER_ERROR`，第 12 步文件头为 `WAKE`、进度为 `0x00040049`：恢复时第二次初始化转储小端口失败的推断成立，做实验 3。
  - 恢复成功，桌面回来，诊断末行为 `HIBER verdict=resumed`：恢复本身可用，以前的失败另有原因，记录现象后再查。
  - 第 10 步一直黑屏：截屏不能分辨，按第 12 步的文件头与进度判读。

> 注意：第 6 步之后 Windows 分区里有一份有效的休眠映像。Armbian 不得以读写方式挂这个分区，否则映像作废，恢复时可能损坏文件系统。

### 实验 3：关掉转储栈的“可恢复”后重做实验 2

改系统注册表，开休眠，并在休眠断电后按一次电源键。改的是一个转储设置值，测完删除。

1. 在 Windows 里新建设置值：

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Control\CrashControl /v ResumeCapable /t REG_DWORD /d 0 /f
   ```

2. 用 `tools/board/reboot-wait.sh` 重启一次，让新值在载入休眠栈时生效。
3. 做实验 2 的第 1 至第 12 步。
4. 在第 7 步之后另读文件头前 1024 字节：

   ```
   ntfscat /dev/nvme0n1p4 hiberfil.sys | head -c 1024 | od -A x -t x4
   ```

5. 测完删除设置值：

   ```
   reg delete HKLM\SYSTEM\CurrentControlSet\Control\CrashControl /v ResumeCapable /f
   ```

6. 用 `tools/board/reboot-wait.sh` 重启一次。
7. 做实验 2 的第 13、14 步。

- 看哪一行：第 4 步 `000280` 一行的第 3 个字（文件头偏移 `0x288`，`NoMultiStageResumeReason`）；实验 2 第 10、12 步的结果。
- 判读：
  - `0x288` 不为 0，恢复成功：规避办法有效，可以作为本板开休眠的平台设置，风险见 [platform.md](platform.md) 的“修法”。
  - `0x288` 不为 0，恢复仍以 `INTERNAL_POWER_ERROR` 蓝屏：单阶段恢复也失败，另有原因，改用内核调试器（需要批准）。
  - `0x288` 仍为 0：设置没有生效，先核对第 1 步写入的位置与类型。
  - `0x288` 为 0，但 `BugCheckProgress` 不再是 `0x00040049`，恢复走到内核后另有蓝屏：设置已经生效，偏移 `0x288` 不足以判断。开发板读到的就是这一种，见验证记录。

## 退出固件前静默 NVMe 控制器的实验

本实验查证[platform.md](platform.md) 的"恢复止于 NVMe 控制器的中断风暴"中的推断：固件用过控制器之后没有关闭它，`winresume` 退出固件时控制器仍是启用状态，留下的完成项让传统 PCIe 中断一直有效。程序在 `ExitBootServices` 通知里读寄存器，或按 NVMe 规范关闭控制器，把结果写入一个固件变量。程序仅经一次性启动项运行，不进固件启动顺序；出错时下一次开机回到原状。

> 警告：每次仅用 `BootNext` 启动，不把程序写进 `BootOrder`；改启动项与系统设置需要批准。程序在固件阶段操作开机盘的控制器，出错时下一次开机回到原状。

### 程序与构建

两个文件由同一份源码编出，仅差一个编译开关：

| 文件 | 退出固件时的动作 |
|---|---|
| `nvmeobserve.efi` | 只读寄存器并记录，不改任何状态 |
| `nvmequiesce.efi` | 读寄存器、按 NVMe 规范关闭控制器、再读一次，并记录 |

源码、UEFI 类型定义、纯函数、构建脚本与主机单测在 `tools/board/efi/nvmequiesce/`。构建与自测：

```
pwsh -NoProfile -File tools\board\efi\nvmequiesce\build.ps1
```

构建在 `tmp/` 下生成两个 `.efi`，产物不纳入版本管理。`dumpbin /headers` 核对 machine 为 `AA64`、subsystem 为 `EFI Application`（10）。主机单测核对写入次序、等待上限、`CAP.TO` 边界与只读模式。枚举测试使用模拟 UEFI 协议，核对类代码字节次序、失败诊断、8 个诊断记录与 2 个控制器的上限，以及版本 2 的长度和全部字段偏移；不执行 ARM64 固件程序。

枚举使用 `LocateHandleBuffer(ByProtocol, ...)`，PCI I/O 协议 GUID 为 `4cf5b200-68b8-4ca5-9eec-b23e3f50029a`。配置空间按 `EfiPciIoWidthUint8` 从 `0x09` 读取 3 字节，依次为编程接口、子类、基类；NVMe 必须是 `02 08 01`，不能按常见显示顺序写成 `01 08 02`。调用、GUID 与字节判定均与固件定义一致 `[参考: /root/fw-poweroff/edk2-rk3588/edk2/MdePkg/Include/Protocol/PciIo.h:15-18、217-236][参考: /root/fw-poweroff/edk2-rk3588/edk2/MdePkg/Include/Uefi/UefiSpec.h:1514-1528、1625-1633][参考: /root/fw-poweroff/edk2-rk3588/edk2/MdeModulePkg/Bus/Pci/NvmExpressDxe/NvmExpress.c:880-895]`。

### 变量 `Rk5tNvmeQuiesce`

程序每次运行覆盖同一个变量，不增加变量个数。变量名 `Rk5tNvmeQuiesce`，自定义 GUID 为 `{0x2B1A5F0E, 0x6D3A, 0x4E77, {0x9C, 0x41, 0x72, 0x0B, 0x55, 0x8E, 0x31, 0xD0}}`，属性为 `EFI_VARIABLE_NON_VOLATILE`、`EFI_VARIABLE_BOOTSERVICE_ACCESS` 与 `EFI_VARIABLE_RUNTIME_ACCESS`，合值 `0x7`。版本 2 的内容固定为 584 字节，按小端解析；下表偏移不含 efivarfs 文件开头的 4 字节属性。

| 偏移 | 长度 | 字段 | 含义 |
|---|---|---|---|
| 0 | 4 | `Version` | 结构版本，取 2 |
| 4 | 4 | `Mode` | 0 只读，1 静默 |
| 8 | 4 | `ControllerCount` | 选中的控制器数，最多 2 |
| 12 | 4 | `PciIoRecordCount` | 已开始处理的前 8 个句柄的记录数；包含失败的当前句柄 |
| 16 | 8 | `PciIoHandleCount` | 枚举成功时返回的句柄总数，不受 8 条记录的上限限制 |
| 24 | 8 | `LocateHandleStatus` | `LocateHandleBuffer` 返回状态 |
| 32 | 8 | `PciReadStatus` | 最近一次 `Pci.Read` 返回状态；遇到首次失败即停止枚举 |
| 40 | 8 | `PciReadIndex` | 最近一次读取所在句柄的索引，从 0 开始；未读取时无效 |
| 48 | 4 | `ExitBootServicesSeen` | 1 已执行退出固件通知；0 为入口失败时保存，控制器寄存器无效 |
| 52 | 4 | `Reserved` | 保留，取 0 |
| 56 | 384 | `PciIoRecords[8]` | 每条 48 字节，第 i 条偏移为 `56 + 48*i` |
| 440 | 72 | `Controllers[0]` | 第一个控制器记录，仅当 `ExitBootServicesSeen=1` 时有效 |
| 512 | 72 | `Controllers[1]` | 第二个控制器记录，仅当 `ExitBootServicesSeen=1` 时有效 |

诊断状态以完整的 64 位值保存：0 为成功，UEFI 错误的最高位为 1。`0xFFFFFFFFFFFFFFFF` 是程序自定义的“未调用”标记，不是固件返回状态。未用记录的数值字段为 0，状态字段为“未调用”。`PciReadStatus` 与 `PciReadIndex` 同时覆盖前 8 条记录之外的配置读取失败。

每个 PCI I/O 诊断记录长 48 字节，包含非 NVMe 设备：

| 相对偏移 | 长度 | 字段 | 含义 |
|---|---|---|---|
| 0 | 4 | `Segment` | PCI 段号 |
| 4 | 4 | `Bus` | PCI 总线号 |
| 8 | 4 | `Device` | PCI 设备号 |
| 12 | 4 | `Function` | PCI 功能号 |
| 16 | 1 | `ClassCode[0]` | 配置空间 `0x09`：编程接口，NVMe 为 `0x02` |
| 17 | 1 | `ClassCode[1]` | 配置空间 `0x0A`：子类，NVMe 为 `0x08` |
| 18 | 1 | `ClassCode[2]` | 配置空间 `0x0B`：基类，NVMe 为 `0x01` |
| 19 | 5 | `Reserved` | 保留，取 0 |
| 24 | 8 | `HandleProtocolStatus` | 获取 PCI I/O 协议的返回状态 |
| 32 | 8 | `GetLocationStatus` | 获取位置的返回状态；仅成功时段、总线、设备、功能有效 |
| 40 | 8 | `PciReadStatus` | 读取类代码的返回状态；仅成功时三个类代码字节有效 |

入口失败时也尝试写变量，并保留原有的错误返回与 10 秒等待。配置空间读取失败时，前 8 个句柄仍尝试取得位置，便于定位失败设备。变量写入失败时，入口输出 `SetVariable diagnostics` 及完整状态码；退出固件通知不能输出控制台。变量缺失或仍为旧内容时，不将其视为本次采样。

每个控制器记录长 72 字节，布局如下：

| 相对偏移 | 长度 | 字段 | 含义 |
|---|---|---|---|
| 0 | 4 | `Segment` | PCI 段号 |
| 4 | 4 | `Bus` | PCI 总线号 |
| 8 | 4 | `Device` | PCI 设备号 |
| 12 | 4 | `Function` | PCI 功能号 |
| 16 | 8 | `Cap` | `CAP`（偏移 `0x00`） |
| 24 | 4 | `IntmsBefore` | 关闭前的 `INTMS`（`0x0C`） |
| 28 | 4 | `CcBefore` | 关闭前的 `CC`（`0x14`） |
| 32 | 4 | `CstsBefore` | 关闭前的 `CSTS`（`0x1C`） |
| 36 | 4 | `IntmsAfter` | 关闭后的 `INTMS` |
| 40 | 4 | `CcAfter` | 关闭后的 `CC` |
| 44 | 4 | `CstsAfter` | 关闭后的 `CSTS` |
| 48 | 4 | `CapTo` | `CAP.TO`，单位 500 ms |
| 52 | 4 | `ShnResult` | 第一步结果 |
| 56 | 4 | `ShnPolls` | 第一步轮询次数 |
| 60 | 4 | `EnResult` | 第二步结果 |
| 64 | 4 | `EnPolls` | 第二步轮询次数 |
| 68 | 4 | `IoStatusLow` | 寄存器读写失败状态码的低 32 位，成功为 0 |

结果的取值：0 未执行（只读），1 到达目标，2 到达上限仍未到达目标，3 寄存器读写失败。第一步把 `CC.SHN` 写成 01b，等 `CSTS.SHST` 到 10b，上限 500 ms；第二步把 `CC.EN` 写成 0，等 `CSTS.RDY` 到 0，上限为 `max(CAP.TO, 1)`×500 ms；`CAP.TO=0` 表示未指定，按固件取 1×500 ms。两步都仅等到上限，超时记进结果后继续。该取值依据固件源码树 `NvmExpressHci.c` 的 `NvmeDisableController` 与 `NvmeEnableController` `[参考: /root/fw-poweroff/edk2-rk3588/edk2/MdeModulePkg/Bus/Pci/NvmExpressDxe/NvmExpressHci.c:344-353、420-424]`。

在 Armbian 下读变量，文件名的 GUID 段用小写连字符形式；前 4 字节是属性：

```
od -A x -t x1 /sys/firmware/efi/efivars/Rk5tNvmeQuiesce-2b1a5f0e-6d3a-4e77-9c41-720b558e31d0
```

efivarfs 文件总长应为 588 字节。开发板实测的旧变量为 `attributes=0x7, version=1, mode=0, controllers=0`，数据长 160 字节；该格式没有枚举诊断，不能按版本 2 解析。以下命令仅读取变量，先核对版本、长度与记录数，再输出诊断及寄存器：

```bash
python3 - <<'EOF'
from pathlib import Path
import struct
raw = Path('/sys/firmware/efi/efivars/Rk5tNvmeQuiesce-2b1a5f0e-6d3a-4e77-9c41-720b558e31d0').read_bytes()
if len(raw) < 8:
    raise SystemExit('invalid variable header')
attrs, version = struct.unpack_from('<II', raw)
if version != 2 or len(raw) != 588 or attrs != 7:
    raise SystemExit(f'expected attributes=7 version=2 data_size=584; got attributes={attrs:#x} version={version} data_size={len(raw)-4}')
data = raw[4:]
version, mode, count, records, handles, locate, read, index, seen, reserved = struct.unpack_from('<4I4Q2I', data)
if mode not in (0, 1) or seen not in (0, 1) or count > 2 or records > 8 or records > handles or count > handles:
    raise SystemExit('invalid mode, notification flag or record count')
print(f'version={version} mode={mode} controllers={count} pci_handles={handles} pci_records={records} exit_seen={seen}')
print(f'locate={locate:#018x} last_pci_read={read:#018x} read_index={index}')
for i in range(records):
    seg, bus, dev, fun, pi, sub, base, protocol, location, status = struct.unpack_from('<4I3B5x3Q', data, 56 + 48*i)
    print(f'pci[{i}] {seg:04x}:{bus:02x}:{dev:02x}.{fun:x} class[09..0b]={pi:02x} {sub:02x} {base:02x} protocol={protocol:#018x} location={location:#018x} read={status:#018x}')
if not seen:
    print('no ExitBootServices snapshot; controller registers are invalid')
else:
    for i in range(count):
        seg, bus, dev, fun, cap, *r = struct.unpack_from('<4IQ12I', data, 440 + 72*i)
        print(f'nvme[{i}] {seg:04x}:{bus:02x}:{dev:02x}.{fun:x} CAP={cap:#018x} CAP.TO={r[6]}')
        print(f'  before CC={r[1]:#010x} EN={r[1]&1} CSTS={r[2]:#010x} RDY={r[2]&1} INTMS={r[0]:#010x}')
        print(f'  after  CC={r[4]:#010x} EN={r[4]&1} CSTS={r[5]:#010x} RDY={r[5]&1} INTMS={r[3]:#010x}')
        print(f'  SHN result={r[7]} polls={r[8]} EN result={r[9]} polls={r[10]} io_status_low={r[11]:#010x}')
EOF
```

诊断按下列顺序判读。控制器数仍为 0 时保存输出并结束，不执行静默与真休眠步骤。

| 字段或现象 | 判读 |
|---|---|
| `LocateHandleStatus != 0` | 句柄枚举失败；`0x800000000000000E` 为 `EFI_NOT_FOUND`，表示没有匹配该协议的句柄 `[参考: /root/fw-poweroff/edk2-rk3588/edk2/MdePkg/Include/Uefi/UefiSpec.h:1606-1622]` |
| 枚举成功，`PciIoHandleCount=0` | 固件返回空句柄列表，没有配置空间读取 |
| `HandleProtocolStatus != 0` | 无法取得该句柄的协议；未调用的读配置和位置字段无效 |
| `PciReadStatus != 0` 且不是“未调用” | 配置空间读取失败，不能根据类代码零值判断设备类型；总表的 `PciReadIndex` 给出失败索引 |
| `GetLocationStatus != 0` | 位置无效；类代码是否有效仍按本条记录的 `PciReadStatus` 判断 |
| 读取成功，`class[09..0b]=02 08 01` | 该句柄是 NVMe；`01 08 02` 不是 NVMe |
| 读取均成功，但无匹配类代码 | 枚举到的句柄不符合 NVMe 类代码；仅前 8 个句柄保留明细，句柄更多时不能据此前 8 条推断其余设备的类型 |
| `ExitBootServicesSeen=0` | 程序在入口流程中返回；控制器寄存器不是退出固件时的读数，结合控制台错误定位步骤 |
| `ExitBootServicesSeen=1` 且控制器数非零 | 可以检查寄存器；先确认 `IoStatusLow=0`，再判读启用位、就绪位与关闭结果 |

### 上板步骤

改启动项与注册表需要批准。Armbian 一侧以 root 运行。

1. 把 ESP 分区 `/dev/nvme0n1p2` 挂到临时目录。
2. 把两个 `.efi` 复制进 `\EFI\rock5t\`。
3. 卸载临时目录。
4. 用 `efibootmgr` 建临时启动项。
5. 核对临时启动项没有进 `BootOrder`。
6. 每次都用 `BootNext` 启动。
7. 正常开机对照：先启动 `nvmeobserve.efi` 一次，再启动 `nvmequiesce.efi` 一次。
8. 每次都确认 Windows 正常进桌面，没有蓝屏。
9. 读 `Rk5tNvmeQuiesce`：`nvmeobserve.efi` 这一次记下退出固件时 `CC.EN`、`CSTS.RDY`、`INTMS` 的实际值。
10. 读 `Rk5tNvmeQuiesce`：`nvmequiesce.efi` 这一次确认关闭两步都成功，`Unsafe Shutdowns` 不因它增加。
11. 真休眠：按 [休眠恢复的分辨实验](#休眠恢复的分辨实验) 的实验 3 准备，`fstab` 加 `noauto`、`ResumeCapable` 为 0、启动顺序 Armbian 优先。
12. 按电源键进 Armbian，核对文件头 `HIBR`。
13. 用 `BootNext` 启动 `nvmequiesce.efi`，Linkr 连续截屏。

### 判读

| 现象 | 结论 |
|---|---|
| 桌面恢复，`hiber-diag` 末行 `verdict=resumed` | 推断成立。另写固件的改动单，修法是固件在 `ExitBootServices` 时关闭 NVMe 控制器；同时验证 GPU 驱动的休眠恢复，查内核日志的 D3 与 `warm resume` |
| 仍是 `0x133`，转储里 NVMe 中断计数同样高 | 推断不成立，记下读数，这条路径到此为止 |
| 恢复经过 NVMe，停在别的设备或蓝屏 | 推断成立，按新的现场另写单 |

### 恢复现场

1. 删除 `ResumeCapable`。
2. 运行 `powercfg /h off`。
3. 把启动顺序恢复为 Windows 优先。
4. 把 `fstab` 恢复为原文件。
5. 删除临时启动项。
6. 删除 `\EFI\rock5t\` 里的两个文件。
7. 删除 `Rk5tNvmeQuiesce` 变量。

## 开发板判据

本节的判据对应同目录 `board-checks.psd1` 的三个切片；判定只取 `hiber-diag.ps1` 的输出与整板动作的结果，判读按“判读”一节。`state` 只读；两个真休眠切片要在人工断电循环做完之后运行，读的是恢复失败后重启进 Windows 的系统日志。整板操作会断电，需要人在场并批准；失败后的处理见[恢复脚本](../../../install/setup/recovery/README.md)。

| 切片 | 条件 | 判据 | 出处 |
|---|---|---|---|
| `state` | 不需要人在场；休眠与快速启动关着 | `powercfg_s1`、`powercfg_s2`、`powercfg_s3`、`powercfg_s0_low_power_idle` 都是 `no` 或 `unknown`；`hibernate_enabled` 与 `hiberboot_enabled` 为 `0` 或 `missing` | README.md 的“现在能不能用”与“休眠的现状”（开发板实测 `powercfg /a`）。`unknown` 是 `powercfg /a` 不列出该状态，同样说明不可用 |
| `hibernate-default` | 开休眠，板子断电后按电源键；按“上板步骤”做一次默认转储设置的真休眠 | `-Since <休眠前时刻>` 窗口内 `volmgr` 161 的 `progress=0x00040049`，末行 `HIBER verdict=resume-dump-failed progress=0x00040049`；`kernel_boot_27` 的 `boot_type=0`；末步 `powercfg /h off` 后读回 `HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)` | 判读一节的 `resume-dump-failed` 一行；验证记录 2026-11-01 与 2026-11-07（实验 2） |
| `hibernate-resumecapable` | 改注册表、开休眠，板子断电后按电源键；按“实验 3”做 `ResumeCapable` = 0 的真休眠 | `ResumeCapable` 在循环期间为 `0`、清理后为 `absent`；窗口内 `volmgr_161` 为 `count=0`、`volmgr_162` 非 0；`kernel_power_41` 的 `bugcheck=0x00000133`；清理末步 `powercfg /h off` 后读回 `HIBR-OFF hibernate_enabled=(0|missing) hiberboot_enabled=(0|missing)` | 验证记录 2026-11-07（实验 3：蓝屏 `DPC_WATCHDOG_VIOLATION (0x133)`，写出完整转储） |

- 三个切片都从驱动包根运行 `hiber-diag.ps1`：生成驱动包时 `tools/build.ps1` 把 `tools/board/hiber-diag.ps1` 复制到包根。不从板上的 `C:\rock5t\gpu\tools\board\` 取，驱动包与安装脚本都不写那个目录，那里的脚本不随包更新。
- 判据 `exit` 认的是运行器在步骤输出末尾写的 `exit=<进程退出码>` 一行：脚本正常结束时以 0 退出，只有 `-Since` 或 `-EventFile` 用法不对时以 2 退出；脚本不在给定路径时 `pwsh` 报找不到文件、打印用法并以 64 退出（开发板实测），这一条判 FAIL。
- 两个真休眠切片的整板动作不在切片里：运行器没有“休眠断电、按电源键、从 Armbian 切回 Windows”这一步。运行前按“上板步骤”或“实验 3”做完循环，把 `shutdown /h` 之前的时刻写进 `C:\rock5t\tmp\hib\since.txt`；切片用 `-Since` 读这个时刻，只核对恢复后的日志并清理（关休眠；`ResumeCapable` 那一组另删除自设的值）。
- 文件头（`HIBR` 或 `WAKE`）、硬盘计数与蓝屏画面在 Armbian 里的读数按“上板步骤”第 6 步记录，不写进切片判定。
- `hibernate-resumecapable` 只核对恢复后的系统日志，不分析蓝屏转储；转储分析需要内核调试器另行排查。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-HIB-PLAT[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

本模块不带驱动代码，`README.md` 没有“代码位置”表。本模块自己的代码是“退出固件前静默 NVMe 控制器”实验的源码；`tools/board/hiber-diag.ps1` 是开发板辅助脚本（`TST-HLP-SCRPT`）的代码，不写进本表，免得辅助脚本的改动牵连本模块。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/board/efi/nvmequiesce/`、`!gpu-win:tools/board/efi/nvmequiesce/test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File tools\board\efi\nvmequiesce\build.ps1 && pwsh -NoProfile -Command "Get-Content -Path 'tmp\nvmequiesce\test.log' -Tail 1"` | `^\d+ checks, 0 FAIL$` |
| `state` | 切片 | `KMD-HIB-PLAT:state` | — |
| `hibernate-default` | 切片 | `KMD-HIB-PLAT:hibernate-default` | — |
| `hibernate-resumecapable` | 切片 | `KMD-HIB-PLAT:hibernate-resumecapable` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | — | 经批准开休眠测了两次：GPU 进 D3 两次都走完，休眠结束时板子不断电、按电源键后冷启动；休眠文件头停在 `WAKE`，`Kernel-Power` 41 的 `SleepInProgress` 为 5 |
| 2026-10-27 | — | 诊断脚本在电脑上运行：休眠可用、快速启动开着、窗口内没有休眠尝试；输出 23 行 `HIBER`，末行 `HIBER verdict=unknown`；`hibernate_enabled=missing` 是注册表值不存在，不影响休眠可用；`bcd_status=unavailable`（非管理员）。未改任何设置 |
| 2026-11-01 | 0.0.1101.1602 | 换成关机断电的固件后休眠四次：每次都自己断电，按电源键后进 Armbian；文件头都是 `WAKE`，切回 Windows 都是冷启动，`HIBER verdict=image-not-written`，开机记 `volmgr` 161、`BugCheckProgress 0x00040049`（10-25 两次也是这个值）；关掉系统盘写缓存后结果相同。GPU 每次按温路径进 D3，四步做完。蓝屏转储 23 次都是 `volmgr` 162 |
| 2026-11-01 | 无（只在电脑上运行自测） | 诊断脚本加 `volmgr_161`、`volmgr_162` 与 `image-write-failed` 后在电脑上运行：25 行 `HIBER`，退出码 0；用开发板的 161、162、`Kernel-Boot` 20/27 与 `Kernel-Power` 41 原文作 `-EventFile` 输入，`-Since` 取休眠前的时刻时末行 `HIBER verdict=image-write-failed progress=0x00040049`，161 在窗口外时不计入 |
| 2026-11-01 | 0.0.1101.1952 | 第五次真休眠与一次普通关机对照（休眠前后在 Armbian 读硬盘计数、`DumpStack.log`、固件变量与文件头）：诊断末行 `HIBER verdict=image-write-failed progress=0x00040049`；休眠比普通关机多一次上电、多一次非正常断电、多两条管理命令错误；`BugCheckProgress` 休眠后为 `0x00040049`；`DumpStack.log` 不记休眠写盘。分辨结果见 [platform.md](platform.md) 的“假设与上板分辨实验” |
| 2026-11-05 | 0.0.1105.158 | 实验 1：`cns=0x01` 为 `status=0x0`，两条 `cns=0x06` 都是 `status=0x2002`；`Error Information Log Entries` 由 811 变为 813，新增两条 `Invalid Field in Command`。判读为第一种：这块盘拒绝 `CNS 06h`，透传正常 |
| 2026-11-07 | 30.0.1106.2320 | 实验 2：断电后第一次进 Armbian，文件头 `HIBR`，`BugCheckProgress` 为 0，映像与文件头写完且有效。恢复时固件画面保持约 13 秒后整机复位，2 秒一张的截屏没有截到蓝屏；复位后文件头 `WAKE`、进度 `0x00040049`。判读：以前读到的这两个值都来自恢复尝试 |
| 2026-11-07 | 30.0.1106.2320 | 实验 3（`ResumeCapable` = 0）：断电后文件头 `HIBR`、进度 0，`000280` 一行是 `00036a7b 00000002 00000000 00000000`。恢复时加载动画约 30 秒，内核接管后停约 2 分钟，蓝屏 `DPC_WATCHDOG_VIOLATION (0x133)`，参数 `1, 0x1e00`，写出完整转储。进度 `0x00000004`。转储：系统正在把设备唤醒回工作状态，NVMe 控制器的 D0 请求未完成；`!intstats /w` 看门狗周期内它的中断 `IRQ(GSIV) 0x11f`（ISR 在 `storport` 里）在 CPU 0 上 115955295 次，DPC 1 次。判读：规避绕过了 `0x00040049`，恢复止于 NVMe 控制器的中断风暴 |
| 2026-11-07 | 30.0.1107.944 | 退出固件前静默 NVMe 控制器的实验，版本 1 变量：`nvmeobserve.efi` 经一次性启动项运行后 Windows 正常进桌面，变量为 `version 1, mode 0, controllers 0`，程序没有找到控制器（类代码三字节按反序比较）。真休眠没有做 |
| 2026-11-07 | 30.0.1107.1147 | 退出固件前静默 NVMe 控制器的实验，版本 2 变量：`nvmeobserve.efi` 找到 1 个控制器 `0001:1a:00.0`（14 个 PCI 句柄，类代码 `02 08 01`），退出固件时 `CC=0x00460001`（`EN` 1）、`CSTS=0x00000001`（`RDY` 1）、`INTMS=0`。`nvmequiesce.efi` 关闭两步都到位（落缓存轮询 2 次，清 `EN` 轮询 1 次），之后 `CC`、`CSTS` 都是 0。两次正常开机都进桌面；`Unsafe Shutdowns` 两轮各加 1，与不关控制器的对照轮相同。真休眠（`ResumeCapable` = 0）：断电后文件头 `HIBR`、进度 0；经 `nvmequiesce.efi` 恢复，画面变暗约 2 分钟后蓝屏 `0x133`，文件头变为 `WAKE`、`BugCheckProgress` 为 `0x4`；转储里 D0 请求仍停在 `\Driver\rk3588nvme`，`IRQ(GSIV) 0x11f` 在 CPU 0 上 ISR 87352202 次、DPC 970 次。判读：推断不成立，中断风暴不来自固件留下的控制器状态 |
