# GPU 重启恢复与失败保护的测试

本文件写分级状态机、GPU 实例账本、失败计数与停滞看门狗的单元测试和开发板验收。

- 文档号：`VDP-DRV-RECOV`。

## 单元测试

- 用例在 `idd/test/idd_render_policy_test.cpp`，与另外三份单测编进同一个程序。
- 命令（电脑上）：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；脚本部分的倒数第二行是 `PASS vmon-config: <n> checks`，末行是 `Logs: <临时目录>`。

| 用例 | 覆盖什么 |
|---|---|
| `TestRenderPolicy` | 用驱动同一份状态机重放开发板上普通重启 5 次与失败点测试的派链序列：第 4 个 GPU 实例进入 Warp，请求 WARP 的那次放弃不计入放弃上限；改派到达后系统又派 GPU 时重新等待改派、不再请求，满 30 秒报严重错误（主码 0x14）；TDR 与同一 LUID 不算新实例；名额 0 表示不限；别家硬件适配器仍然接收；WARP 没找到、`NoSetRenderAdapter` = 1 时要改 WARP 即报严重错误。 |
| `TestRecoveryStages` | 硬件适配器上失败 4 次进入 Warp、WARP 上再失败 4 次报严重错误；换宿主名额用完时 `GiveUp` 并仍然接收，满 30 分钟后又能报；先因失败计数进入 Warp、改派之前又遇第 4 个 GPU 实例时只请求一次 WARP，之后的放弃不计入放弃上限；跨宿主记录（同一 GPU 连续 3 个宿主、LUID 不同、不能改 WARP；从 Warp 开始时等待改派从宿主启动起算）；硬件适配器上连续建不了设备、线程连续无法启动（中间没有首帧）时第 4 次进入 Warp 而不报严重错误，WARP 上接着连续失败按分级表报；开发板 4 台 `0x887a0026` 序列不离开 Gpu 阶段；一台取到首帧只清这一台。另含下面三项。 |
| `TestRecoveryStages` 8）开发板序列 | 按原序、原时刻输入开发板上 GPU 设备重启 3 次的派链与首帧各行（单台、4 台各一段，开发板实测）。两段都只请求一次 WARP；等待改派期间的放弃（单台 1 次、4 台 6 次）不计失败与放弃上限、每台只写一次原因；改派到达时等了 3794 毫秒、4524 毫秒；不报严重错误。4 台那段之后 WARP 上连续失败 4 次报严重错误（主码 0x11），中间一条迟到的硬件适配器派链不清 WARP 上的失败计数。 |
| `TestWarpWait` | 4 台在 30 秒等待时限内各连派 20 次不报严重错误、不计放弃上限；差 1 毫秒仍放弃，满 30 秒报严重错误（主码 0x14、原因 `still-on-hardware-adapter`）；名额用完时 `GiveUp`。 |
| `TestFailureInjection` | 失败注入开关为 4：单台开发板序列走到改派到达后，WARP 上 4 次建设备判为失败，第 4 次报严重错误（主码 0x11）；换宿主再来两遍，窗口内第 2 次照报、第 3 次 `GiveUp`；硬件适配器上不注入。 |
| `TestStallWatch` | 用开发板时间线重放开机加静止桌面、GPU 移除后 13～34 秒的正常恢复、停滞、拓扑切换、只撤交换链，以及 30 分钟内换宿主次数上限；D0 退出期间 4 条链自行出错退出（开发板日志的时刻）不开始计时。 |
| `TestFailureBudget` | 按原样重放开发板 4 台虚拟显示器的四段退出序列（两个宿主、GPU 与 WARP 上各一段）：新规则全程不记；同一序列按"非停止退出都记失败"的做法，正好在开发板上退回 WARP 的那一条记满 4 次；另测真失败、健康清零、换适配器重计。 |
| `TestD0RoundTrip` | D0 往返时复位恢复状态机：从 Warp 起步、名下有 1 个 GPU 实例、2 次失败、第 2 台放弃过 2 次、本宿主已记过一次的状态，调 `OnAdapterReinit` 后阶段回到 Gpu、失败预算与各台放弃计数清零、等改派的一段清空；GPU 实例账本、`hostArmed` 与跨宿主记录保留；之后再 `OnHostStart` 又按跨宿主记录从 Warp 开始，等待改派从新的时刻起算。退出前在 Critical 时复位后从 Gpu 阶段起，跨宿主记录不够时照常请求本 GPU。缺省状态上调用不改任何字段。 |
| `TestStopAndMultipleChains` | 停止事件手动复位且优先于帧；4 台时最后一条链结束才计时；一台在取帧时另一台出错退出不计时；停止请求带停止方，第一个停止方不变；线程先认领删除时停止方得到 `None`。 |

## 开发板测试

前提与脚本见[启用策略的测试](../../config/policy/testing.md)的"开发板测试"。

1. 正常开机后确认渲染适配器选到本 GPU。

   结果：日志有 `RENDER_SELECT ours=found`、`HOST_STATE … recovery stage gpu`、`SET_RENDER_ADAPTER gpu luid=<LUID> (adapter init)`。
2. 重启 GPU 设备后再模拟两个 HDMI 口与 DP 输出都没接（`HpdForceMask` = 7）。

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：约 6 秒内虚拟显示器到达；日志有 `RENDER_REBIND` 或 `GPU_INSTANCE`，首帧正常。
3. 不停用设备改成 4 台。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 4
   ```

   结果：4 台各有 `FIRST_FRAME`；系统收回交换链的 `0x887a0026` 记 `budget=ignore`；2 分钟内没有 `RENDER_FALLBACK_WARP`、没有 `RECOVER_RECYCLE`、没有宿主重启。
4. 在同一宿主进程里连续重启 GPU 设备 4 次。

   结果：前 3 个实例在 GPU 上；第 4 个实例写 `SET_RENDER_ADAPTER warp …` 与一行 `RENDER_FALLBACK_WARP + ABANDON_SWAPCHAIN slot=… cause=gpu-instance-quota`。系统改派之前在旧 GPU 上派来的链各台只写一行 `ABANDON_SWAPCHAIN slot=… cause=waiting-for-software-adapter`，放弃次数不增加；改派到达时写 `RECOVER_WARP_ARRIVED … <毫秒> ms after it was requested; <n> swapchains … abandoned while waiting`；WARP 上有 `FIRST_FRAME`，没有 `RECOVER_RECYCLE`。`SET_RENDER_ADAPTER warp` 全程只有一行，`Count` = 4 时也是一行。此后不再使用 GPU，桌面仍可用。全程 `SET_RENDER_ADAPTER` 只来自 `RequestRenderAdapter`（行首格式为 `SET_RENDER_ADAPTER <gpu|warp> luid=`）。
5. 把软件键 `GpuInstancesPerHost` 写成 0（只在测试包上做），重复第 4 步。

   结果：第 4 次移除后桌面中断约 70 秒，由停滞看门狗换宿主后恢复；日志有 `WATCHDOG armed`、`RECOVER_RECYCLE`。
6. 制造 60 秒没有首帧：停掉 dwm 的显示路径或让 GPU 长时间不返回首帧，观察看门狗。

   结果：日志依次有 `WATCHDOG armed`、`RECOVER_RECYCLE … major=0x10 stall`；同一宿主内不再重复回收；30 分钟内第 3 次达到条件时写 `RECOVER_GIVEUP`，此后仍然接收交换链。
7. 用失败注入开关在 WARP 上制造连续失败。开关只用于这一步，测后必须删除。
   1. 写开关：在设备软件键写 `InjectWarpDeviceFailures` = 4（REG_DWORD；4 是 WARP 上报严重错误所需的失败次数，更大的值同样可用），再重启虚拟显示器设备。软件键路径取法同 `install-idd.ps1`：

      ```
      $dev = Get-PnpDevice -PresentOnly | Where-Object InstanceId -match 'RK3588IDD'
      $key = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName DEVPKEY_Device_Driver).Data
      Set-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$key" -Name InjectWarpDeviceFailures -Value 4 -Type DWord
      pnputil /restart-device $dev.InstanceId
      ```

      结果：新宿主的初始化日志有 `REG_SWITCH InjectWarpDeviceFailures … value=4` 与 `INJECT InjectWarpDeviceFailures=4 …`。
   2. 按第 4 步重启 GPU 设备，直到进入 Warp。

      结果：改派到达后，WARP 上每次建设备写 `INJECT CREATE_DEVICE on the software adapter … treated as failed`；前 3 次回 ABANDON，第 4 次写 `RECOVER_RECYCLE … major=0x11 warp-failures`，WER 生成 1 份报告（错误码 `(0x111 << 8) + 次码`）；UMDF 起新宿主，新宿主在 GPU 上取到首帧。
   3. 在新宿主上重复第 2 小步。开关每次适配器初始化后从写入的值重新计。

      结果：30 分钟内第 2 次照样写 `RECOVER_RECYCLE`；第 3 次写 `RECOVER_GIVEUP`，此后仍然接收交换链，不再换宿主。
   4. 删除开关，再重启虚拟显示器设备：

      ```
      Remove-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$key" -Name InjectWarpDeviceFailures
      pnputil /restart-device $dev.InstanceId
      ```

      结果：初始化日志的 `REG_SWITCH InjectWarpDeviceFailures` 为 `source=missing value=0`，没有 `INJECT` 行。重新运行 `install-idd.ps1` 也会删掉这个值。
8. 停用、启用虚拟显示器设备 3 次。

   结果：每台的 `MONITOR_CLEANUP … d0=…` 行写出清理在 D0 退出的哪一步；`D0_EXIT poll timer, work items and watchdog stopped` 之后到下一次 `D0_ENTRY` 之前没有 `WATCHDOG armed`。

## 板上的第 4 次移除切片

`board-checks.psd1` 的 `fourth-removal` 切片把第 5 步与下一节定案证据的第 1 步做成一片：关掉“上限 3 就换宿主”的规避，在同一宿主进程里连续移除 GPU 设备 4 次，读出第 4 次之后交换链有没有交回、dwm 有没有反复崩溃，组末把上限装回去。与第 2 步一样，组首写 `HpdForceMask` = 7 模拟物理输出都没接，等虚拟显示器到达并出首帧（判据 `arrive`）之后才开始移除；接着显示器的开发板上不写它时一台虚拟显示器也没有，4 次移除都没有交换链可收。A 还是 B 用它的读数再定性。

| 步 | 做什么 | 读什么、判什么 |
|---|---|---|
| `setup` | 按设备的 `DEVPKEY_Device_Driver` 打开虚拟显示器的软件键，原值记进 `C:\rock5t\tmp\t21-original.txt`，写 `GpuInstancesPerHost` = 0，再 `pnputil /restart-device` 重启虚拟显示器设备 | 判 `quota`：新宿主的 `REG_SWITCH GpuInstancesPerHost … value=0 (default 3)`（缺省 3 见 `idd_render_policy.h`）。没有这一行，这一片的读数是在规避下取的，作不了数 |
| `mark`、`mark4` | 4 次移除之前、第 4 次之前各打一个日志标记（`vmon-log.ps1 -Mode mark`） | — |
| `removal1`～`removal4` | `pnputil /restart-device ACPI\RKCP3005\0` 4 次 | 每步一条 `restart` 行：设备问题码回 0、固件启动行出现 |
| `all` | 4 次移除这一段的计数 | 判 `instances`：`GPU_INSTANCE #<n>` 或 `RENDER_REBIND gpu instance #<n>` 至少 4 条 —— 4 次移除都记进了同一宿主进程的账本，第 4 次真的到了 |
| `tail` | 第 4 次之后的 dwm 进程号与崩溃事件、宿主日志清单；等首帧、`RECOVER_RECYCLE` 或 `RECOVER_GIVEUP` 之一（上限 150 s）；这一段的行数与先后 | 判 `recovered`：`VMON-ORDER ok=yes`（首帧晚于这一次的实例行，桌面回来了）。`counts-fourth`、`events`、`dwm` 只记录，供定 A 或 B |
| `restore`（Finally） | 按记录装回原值、读回、重启虚拟显示器设备 | 判 `restore`：`IDD-RESTORE ok=yes`（原来没有这个值就删掉；组末规避恢复，无论前面成败都跑） |

读数怎么用（下一节的第 1 步，`tail` 的计数与 `events` 的原文）：

- `assign-enter`（`ASSIGN_SWAPCHAIN … (enter)`）在第 4 次移除之后一条也没有：系统没有再派链，本驱动没有可放弃也没有可拒绝的环节。
- 有 `(enter)` 而没有收尾（`accepted`、`ignored: …`、`ABANDON_SWAPCHAIN …`）：派链回调没有返回。
- `abandon` 与 `events` 里的 `cause=` 给出哪条分支；`gpu-instance-quota` 只在开着上限时出现，本片关了上限，看到它说明写值没生效（`quota` 也会不过）。
- `watch`（`WATCHDOG armed`）与 `recycle`（`RECOVER_RECYCLE`）说明第 4 次之后是停滞看门狗换的宿主，即第 5 步的“桌面中断约 70 秒”；`giveup` 是 30 分钟内换宿主次数用完、此后仍接收并交回首帧的一支。
- `dwm` 的 `restarted=yes` 与 `DWM-EVENT`（Application 日志里提到 `dwm.exe` 的条目）是“dwm 反复崩溃”的读数。

本片只取定案证据的第 1 步。第 2～4 步不在切片里：宿主进程的用户态转储要在第 4 次之后立刻取（看门狗 60 s 后换宿主，累积的状态随之消失）、要 `WER LocalDumps` 一类系统设置；ETW 要人在板上采；对照机器要另一台机器装同一个 idd 包。A 还是 B 由这三步的读数定，本片给出的是“系统有没有派链”“dwm 崩溃没有”“桌面回来了没有”。

为什么不用切片的 `Switches` 写这个开关：`GpuInstancesPerHost` 在虚拟显示器设备的软件键里（`HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-…}\<编号>`），运行器 `Switches` 的 `Scope = 'ClassKey'` 取的是 GPU 适配器 `ACPI\RKCP3005\0` 的类键，写进去驱动读不到。所以本片自己写、自己删，组末恢复用 Finally 步。写完要重启虚拟显示器设备才生效：驱动只在适配器初始化时读这个值（`IddAdapterInitFinished`），重启 GPU 设备不会重读它；重启虚拟显示器设备同时换一个宿主进程，账本从 0 起算。

画面：不画测试图。重启虚拟显示器设备与 4 次重启 GPU 设备各黑屏一次，第 4 次之后可能黑约 70 s 再回来，相隔都在数秒以上，按 `slow` 记（[测试画面的防闪烁规则](../../../testing/display-safety.md)的界限：任何 1 秒内大面积变化不超过 3 次）。

## 第 4 次移除后不再收到交换链：定案证据

未上板执行。四步都不在主机上做，主机上只读日志、转储与 etl。第 1 步由上一节的切片 `fourth-removal` 自动取数，第 2～4 步仍要人做。前提：软件键 `GpuInstancesPerHost` 写成 0（第 4 次移除才不被规避），`Count` 写成 1（一条链，日志与转储都简单），然后用 `pnputil /restart-device ACPI\RKCP3005\0` 连续重启 GPU 设备 4 次。

1. 分辨有没有派链。取第 4 次重启时那个宿主进程的 `C:\rock5t\idd\logs\rk3588idd-<pid>.log`，在最后一条 `GPU_INSTANCE` 或 `RENDER_REBIND` 之后查 `ASSIGN_SWAPCHAIN` 的 `(enter)` 行：
   - 一条也没有：系统没有再派链，本驱动没有可放弃也没有可拒绝的环节。按第 2、3 步判层。
   - 有 `(enter)`、同一 `tid` 没有对应的 `(exit)` 行（`ASSIGN_SWAPCHAIN accepted …`、`ABANDON_SWAPCHAIN …`、`ignored: …`）：派链回调没有返回。看这条线程停在 `CREATE_DEVICE` 之前还是 `RUN enter` 之前，按第 2 步的转储判层。
   - 有 `(enter)` 也有 `ABANDON_SWAPCHAIN … cause=`：本驱动的动作，按 `cause=`、阶段与放弃次数判断是哪条分支；等待改派（`waiting-for-software-adapter`）那一支满 30 s 转主码 0x14。
2. 宿主进程的用户态转储。看门狗满 60 s 换宿主后累积的状态随之消失：第 4 次重启之后立即取转储，任务管理器 → `WUDFHost.exe`（哪个宿主按日志文件名里的 `<pid>` 认）→ 创建转储文件；或先在 `HKLM\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps` 给 `WUDFHost.exe` 配 `DumpType`=2（改注册表前先备份）。看三件事：
   - 有没有线程停在 `WdfObjectDelete` → `IddCx+…` → `RtlEnterCriticalSection`：[交换链的拆除](../swapchain/README.md)记录过这个形状，出现即在 IddCx 的显示器临界区上互等。
   - 派链回调线程停在哪个模块：`rk3588idd` 是本驱动的建设备或装线程；`d3d11`、`dxgi` 或 D3D 用户态驱动的 dll 是运行时或用户态驱动。
   - 还有没有取帧线程活着：活着说明本驱动握着交换链，系统因此不派新链；没有线程说明本驱动手上没有链，等的是系统。
3. ETW，与第 2 步同一次复现。板上用 `tools\board\etw-capture.ps1` 采 `Microsoft-Windows-D3DUmdLogging` 与 `DxgKrnl` 的 DriverEvents，电脑上用 `tools\etw-umd-decode.ps1 -Path <etl> -ProcessId <宿主 pid>` 只看宿主进程：
   - 第 4 次移除之后还有该驱动上的分配：宿主进程仍在建 D3D 对象，D3D 已走到用户态驱动。
   - 一条分配也没有：D3D 没有走到用户态驱动，状态在 IddCx 或系统显示栈。
4. 对照机器，定在哪一层。在一台不加载本项目 D3D 用户态驱动的机器上装同一个 idd 包（同架构：ARM64 包只能装 ARM64 机器），同样 `GpuInstancesPerHost`=0、`Count`=1，用 `pnputil /restart-device` 重启那台机器的显示适配器 4 次。那台机器的适配器不认 0xE03，本驱动找不到本 GPU，日志有 `SET_RENDER_ADAPTER gpu skipped (…): the target adapter is not in the DXGI list`，交换链照旧按派链、收回、取帧处理。
   - 第 4 次仍不再派链：状态在 Windows（IddCx 或 D3D 运行时），与本项目的 D3D 用户态驱动无关，上限 3 的规避照旧。
   - 第 4 次能恢复：状态在宿主进程里加载的 D3D 用户态驱动，定位在 mesa 的 `src/gallium/frontends/d3d10umd`。
5. 测后删掉 `GpuInstancesPerHost`（`install-idd.ps1` 与 `uninstall-idd.ps1` 也删这个值）。

还缺的一条证据：第 4 次移除之后到看门狗换宿主之前那 60 s 里，宿主进程内是谁在等——本驱动、IddCx 还是 D3D 用户态驱动。第 1 步分开"系统没有再派链"与"本驱动没有接收"，第 2、3 步给出线程与分配，第 4 步定层。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-17 | 0.0.1017.1041 | 关闭 GPU 实例上限后，第 4 次移除仍然出现：本驱动不再收到交换链，dwm 反复崩溃，桌面中断约 70 秒后由停滞看门狗恢复。关闭上限时首选渲染适配器每次都改为新 GPU，因此旧的首选渲染适配器已排除。只更换宿主进程即可恢复，累积的状态在宿主进程中；它属于 Windows 还是 D3D 用户态驱动，未确认。移除次数只在交换链位于被移除的 GPU 上时累计，因此上限 3 有效。 |
| 2026-10-28 | 0.0.1028.242 | 4 台不再退回 WARP：系统收回交换链的 `0x887a0026` 记 `budget=ignore`，2 分钟内没有宿主重启。4 台改回 1 台时两次停在交换链拆除，与失败预算无关。 |
| 2026-10-27 | 0.0.1027.2148 | `Count` 4 后各交换链反复 `SET_DEVICE … hr=0x887a0026`，约 70 秒后宿主进程重启；新宿主同样退回 WARP，两条交换链停车。按"所有非停止退出都记失败"的做法，与开发板上的 `teardowns=4` 对上。 |
| 2026-10-26 | 0.0.1026.1455（虚拟显示器驱动 0.0.1026.1546） | 新显示路径上启用设备约 2 分钟再停用：启用后第一条交换链在 `SET_DEVICE` 回 `0x887a0026`，重新分配后取到首帧；停用时取帧回 `0x887a0026`，看门狗判为系统撤链，不重启宿主进程。 |
