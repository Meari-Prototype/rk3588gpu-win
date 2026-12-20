# 显示器报告的测试

本文件写槽位、标识与模式回调的单元测试、开发板判据、开发板切片与判据汇总。

- 文档号：`VDP-DRV-MON`。

## 单元测试

- 用例在 `idd/test/idd_vmon_policy_test.cpp`（`ReconcileSlots`）、`idd/test/idd_edid_test.cpp`（台号、模式表、两趟填表）与 `idd/test/idd_swapchain_test.cpp`（4 台改 1 台的离开顺序）。
- D0 往返时复位恢复状态机的适配器级状态与配置代号：用例 `TestD0RoundTrip` 在 `idd/test/idd_render_policy_test.cpp`，覆盖什么见[恢复的测试](../recovery/testing.md)。到达失败不调 `IddCxMonitorDeparture` 没有主机单测：IddCx 调用在电脑上没有替身，由开发板测试第 7 项的日志核对。
- 命令（电脑上）：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；其后 `idd/test/test-vmon-log.ps1` 一段以 `PASS vmon-log: <n> checks` 与 `Logs: <临时目录>` 结束，`idd/test/test-vmon-identity.ps1` 一段是 `PASS vmon-identity: <n> checks`；整个输出的倒数第二行是 `PASS vmon-config: <n> checks`，末行是 `Logs: <临时目录>`。

- 开发板切片取日志的脚本 `idd/vmon-log.ps1` 与五个切片本身由 `idd/test/test-vmon-log.ps1` 在电脑上验证，输入在 `idd/test/fixture/vmon-board/`：开发板实测的步骤输出、拓扑输出与驱动日志原行；开发板上没有出现过的几段（`Count` 4 改 1 的日志原行、`Presence` 0 下运行中改配置的那一段、`two-paths` 的配置与拓扑输出）按驱动与 `ccd-topo.ps1` 的格式串写成设想值，文件开头用 `#` 行写明来由。
  - 第一部分直接调用 `vmon-log.ps1`：标记之后的行（半行跳过、满 16 MiB 改名之后先读 `.1`）；进程号被重用的四份日志里前几天的旧行不算（开发板实测 615 行原样取回）；`-Mode current` 跳过同一文件里前几天的 `D0_ENTRY`；按台汇总（建立或到达失败、`earlier`、线程退出、D0 退出清空、下一次 `D0_ENTRY` 重来）；拆除计数只在同一宿主、同一次 D0 内配对；等待与参数错误的退出码；`-Order` 与 `-Count`（用开发板实测的设备重启那段 84 行）：各项行数与第一次出现的位置、次序颠倒或缺一项判 `ok=no`、只给 `-Count` 不输出次序行、名字错误、重名与无效正则报参数错误；`-From`（当前宿主按上板一批里的先后造出：前面切片在 `Presence` 0 下的到达与还原之后的离开，再接开发板实测的开关之后 5 行）：不截取时 `-Order` 取到前面的到达、判 `ok=no`，从最后一行"待确认"截起判 `ok=yes`，汇总、日志行与计数只算截取之后的行；截取之后到达写在报台决定之前仍判 `ok=no`；有几行匹配时取最后一行；没有匹配行时一行不留；等待只看截取之后的行。
  - 第二部分回放五个切片：每一步按开发板上的写法生成步骤脚本，板上路径换成临时目录后在电脑上运行；读注册表、改设备的步骤用开发板证据的原样输出代替，停用启用由替身按开发板实测的进程号次序起新宿主，读显示器与 ContainerId 由替身给出开发板实测的实例与 ContainerId；最后用判据运行器的判定库判定，期望全部 `PASS`（`info` 判据为 `INFO`）。另有四次回放核对判法：`arrive` 的开发板证据（开关 `HpdForceMask` 3、`Presence` 1）原样回放，`config`、`apply0`、`decision` 与 `identity` 判 `FAIL`（证据里没有设 `Presence` 0 的读回、Presence 0 的报台决定与标识行），没有 `restore` 一步的三项判 `INVALID`，其余判 `PASS`；`device-restart` 重启后第 0 台换成第 1 台的 ContainerId（设想值，末字节 `0x51`），`same` 判 `FAIL`；`enable-cycle` 的开发板证据原样回放（20 次，每次启用后只等 3 s 就停用，第 1～19 次没有到达）：`cycles` 判 `FAIL`（不是 3 次），`d0` 判 `PASS`，`cleanup`、`first`、`arrive` 判 `FAIL`（下限取读出的 20 次），`teardown` 判 `PASS`。同一脚本另回放启用策略的 `presence1` 切片，见[启用策略的测试](../../config/policy/testing.md)。
- 标识固定由 `idd/test/test-vmon-identity.ps1` 验证，只读源码与写在文件里的开发板读数：`rk3588idd.cpp` 的 `kMonitorContainerIds` 有 4 项、第 i 项末字节 `0x50` + i；`ccd-topo.ps1` 的 `$IddContainers` 与之逐项相同并认作 `connector-<i>`；`CreateMonitor` 按台号取表、`ConnectorIndex` 取台号，代码里没有按次生成的 GUID；开发板实测三次拓扑读数（整板重启前后与另一天的一次到达）的 `container` 与 `connector` 都等于表的第 0 项，而适配器 LUID 三次各不相同。
- 板上配置脚本 `idd/vmon-config.ps1` 由 `idd/test/test-vmon-config.ps1` 验证。其中“硬件键”一段不替换系统边界，直接调用脚本里打开硬件键的函数：开发板实测的首行 `=== vmon-config key=HKLM:\SYSTEM\CurrentControlSet\Enum\SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0 device=… (enabled) …`（写的是设备实例键本身，之后 20 s 内 `RESULT: TIMEOUT`）判为写错了键；开发板上的设备在电脑上不存在，打开时报 `CR_NO_SUCH_DEVNODE`；再取电脑上一台有 `Device Parameters` 的在场设备，核对脚本打开的键是 `Enum\<设备实例路径>\Device Parameters`、不是实例键本身，值的名字与该键相同。`count` 切片另按开发板实测的那次失败的步骤输出（`idd/test/fixture/vmon-board/count-board/`）回放一次，新判据判出配置没有生效、没有建台，还原之后没有 `readback` 行。

| 用例 | 覆盖什么 |
|---|---|
| `TestReconcileSlots` | 要报 / 不报、台数 1～4、各槽有无的组合；先离开后到达，离开按台号从大到小，到达从小到大；重建时在场的槽全部离开。 |
| `TestD0ExitReentry` | 报过一组后 D0 退出：`VmonState::OnD0Exit` 清掉"已报"、序号与待到达；Presence 0 下再次初始化即重新报 4 台，Presence 1 下用开发板读数（掩码 0x0、序号 3，与 D0 退出前相同）连读两次后重新到达。 |
| `TestReconcileExitGate` | 对账的退出闸：4 台改 1 台、1 台改 4 台、改模式重建 4 台，各自在第几步之前见到 D0 退出之后执行了哪几步与 `done`、`skipped` 的计数；退出标志先真后假之后不再执行；没有退出时整份计划照走。 |
| `TestEdidSlots` | 台号 0～3 的序列号与显示器名，越界台号按最近的边界。 |
| `TestModeListPlan` | 三个回调两趟调用的动作、项数与首选下标。 |
| `TestBoardReplays` | 按开发板日志重放 4 台改 1 台时每台的停止与离开顺序，线程与停止方得到同一个结果。 |

## 开发板测试

前提与脚本见[启用策略的测试](../../config/policy/testing.md)的"开发板测试"。

1. 设 `Presence` 0、`Count` 1（`vmon-config.ps1 -Presence 0 -Count 1`），确认一台到达。

   结果：`Get-PnpDevice -Class Monitor -PresentOnly` 多一台 `Generic Monitor (RK3588 VMon)`；日志有 `MONITOR_CREATE … slot=0`、`MONITOR_ARRIVE 0x00000000 slot=0`、`FIRST_FRAME`。
2. 用拓扑脚本认出这台与连接器号。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\idd\ccd-topo.ps1 -Mode query
   ```

   结果：活动路径里有一条 `idd=True`、`monitor="RK3588 VMon"`、`connector-0`；ContainerId 末字节为 `0x50`。
3. 不停用设备改成 4 台。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 4
   ```

   结果：在场 4 台，名字为 `RK3588 VMon`、`RK3588 VMon 2`～`4`；日志的 `MONITOR_ARRIVE` 带 `slot=0`～`slot=3`，每台各有 `FIRST_FRAME`。
4. 改回 1 台。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 1
   ```

   结果：3 台离开，日志的 `MONITOR_STOP` 与 `MONITOR_DEPART` 从 `slot=3` 到 `slot=1`；留下的第 0 台仍在取帧。
5. 重启开发板后重复第 1、2 步（开发板切片不整板重启：标识只取自驱动的常量表，由单测核对，开发板上由设备重启前后比较，见"开发板判据"第 3 条）。

   结果：ContainerId 与连接器号不变，系统恢复存过的位置。
6. 在有两条虚拟显示器路径时运行 `ccd-topo.ps1 -Mode idd`。

   结果：脚本报错并提示用 `-IddLuid` + `-IddTargetId` 指定一条。
7. 重启虚拟显示器设备一次。设备实例 ID 用 `(Get-PnpDevice -PresentOnly | Where-Object InstanceId -match 'RK3588IDD').InstanceId` 取得（与 `install-idd.ps1` 的匹配规则相同）。

   ```
   pnputil /restart-device "<虚拟显示器设备实例 ID>"
   ```

   结果：日志依次有 `D0_EXIT target=…`、`D0_EXIT poll timer, work items and watchdog stopped after <毫秒> ms`、`D0_EXIT recovery reset for the next adapter: …`、`D0_EXIT done: <n> monitor slots cleared …`，之后第二次 `ADAPTER_INIT_FINISHED`、`MONITOR_CREATE` 与各台 `FIRST_FRAME`。`D0_EXIT … stopped after` 一行要记下毫秒数：它是 D0 退出等对账与采样两项工作实际用的时长。对账或采样正在运行时，这一段里还可能出现 `VMON reconcile skipped: D0 exit has begun (no config apply, no 0xE03 decision, no IddCx call)`（对账整项没做）、`VMON reconcile stopped: D0 exit has begun while waiting for the 0xE03 sample (no 0xE03 decision, no render adapter request, no IddCx call)`（已经开始的对账在等读数之后返回）、`VMON reconcile stopped: D0 exit has begun after <已执行的步数> of <总步数> slot steps (<跳过的步数> skipped; …)`（对账执行槽位计划时停下）与 `VMON 0xE03 sample skipped: D0 exit has begun (no D3DKMT open or escape)`（采样没发 D3DKMT）；这几行都说明这项工作没有在 D0 退出里开始新的 IddCx 显示器调用或 D3DKMT 往返。复位那行写清复位前后的阶段、失败数、四台的放弃数、等改派、GPU 实例与配置代号；重启前已在 Warp 或 Critical 时，重启后首次 `HOST_STATE` 从 `stage gpu` 起，`IddAdapterInitFinished` 只在跨宿主记录记满 3 个宿主时才请求 WARP。睡眠唤醒在这块板上测不了，见"开发板判据"的已知限制。
8. 停用、启用虚拟显示器设备 3 次（次数的来由见"开发板判据"第 5 条）。

   结果：日志里不出现 `THREAD_HANDOFF … by=cleanup`，也不出现紧随其后的 `WDF_DELETE before … stopped_by=none`；每次启用后各台有 `FIRST_FRAME`。每台的 `MONITOR_CLEANUP` 行写出 `processing_thread` 与 `d0`，由它们看出清理在 D0 退出的哪一步；`D0_EXIT … watchdog stopped` 之后没有 `WATCHDOG armed`。

显示器到达失败时（开发板上不专门制造，遇到时看日志）：只有 `MONITOR_ARRIVE 0x<返回码> slot=<n>` 与 `MONITOR_ARRIVE slot=<n> failed … (the monitor never arrived: it is not departed and its object is released with the adapter; the slot stays empty until the next reconcile)` 两行，没有 `MONITOR_DEPART`；该槽在下一次对账时重新尝试，成功则照常 `MONITOR_ARRIVE 0x00000000 slot=<n>`，失败则写 `MONITOR_CREATE slot=<n> failed` 与返回码。

## 开发板判据

依据：注册表 `VDP-DRV-MON` 一行、上面的"开发板测试"第 1～8 项与"验证记录"，以及[启用策略的测试](../../config/policy/testing.md)的"判据怎么采"与之第 7 项（宿主进程没重启的证据：日志文件名不变、没有新的 `D0_ENTRY`）。

前提：驱动包里带 `idd\`，虚拟显示器以组件设备装上并启用；设备硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）的 `Presence` 为缺省 1、`Count` 为缺省 1、`Mode` 为缺省 `1920x1080@60`（值不存在时按缺省值生效：`Presence` 与 `Count` 不存在按缺省 1，`Mode` 不存在按缺省 `1920x1080@60`；`vmon-config.ps1 -Reset` 会删掉这三个值）；开发板有已登录的控制台会话 1，拓扑查询与 `-Mode idd` 在该会话运行。切片不写开关：第一步用 `vmon-config.ps1 -Presence 0 -Count 1` 设产品设置（设备启用就报，不看 HDMI 口接了什么，任意接法都能跑）并读回 `readback` 与 `applied` 行，末步 `vmon-config.ps1 -Reset` 回到缺省并读回；`Presence` 1 时的到达去抖（接着显示器时用 `HpdForceMask` = 7 模拟两个 HDMI 口与 DP 输出都没接）在[启用策略的测试](../../config/policy/testing.md)判。

1. `Presence` 0、`Count` 1 下一台到达。`vmon-config.ps1` 读回 `readback presence=0 count=1` 与 `RESULT: applied … presence=0 count=1 … reported=1`；`Get-PnpDevice -Class Monitor -PresentOnly` 里有一台名字带 `RK3588 VMon` 的显示器，它的 ContainerId（`DEVPKEY_Device_ContainerId`，从全部在场的虚拟显示器读，与显示路径是否活动无关）末字节为 `0x50`；当前宿主的日志有 Presence 0 的报台决定（运行中改成 0 时 `VMON config gen=… presence=0 … (changed: …presence…)`，启动时已是 0 时 `VMON arrival (presence=0: reported without reading the connected mask)`）、`MONITOR_CREATE 0x00000000 slot=0`、`MONITOR_ARRIVE 0x00000000 slot=0`、`FIRST_FRAME … slot=0`；`ccd-topo.ps1 -Mode query` 的活动路径有 `idd=True`。末尾 `-Reset` 读回 `readback presence=- count=- mode=-`。
2. 不停用设备改台数。先用 `vmon-config.ps1 -Presence 0 -Count 1` 设好（设备启用就报，不看 HDMI 口接了什么），脚本读回 `readback presence=0 count=1` 与驱动的 `RESULT: applied … presence=0 count=1 … reported=1`；改之前第 0 台已到达并有 `FIRST_FRAME … slot=0`。`vmon-config.ps1 -Count 4` 后读回 `readback … count=4` 与 `RESULT: applied … count=4 … reported=4`，在场 4 台，名字为 `RK3588 VMon`、`RK3588 VMon 2`～`4`；这次改动之后的日志里第 1～3 台各有 `MONITOR_CREATE 0x00000000`、`MONITOR_ARRIVE 0x00000000` 与 `FIRST_FRAME`，第 0 台不重新建立、不重新到达，也没有 `MONITOR_STOP`。`-Count 1` 后 3 台离开，`MONITOR_STOP` 与 `MONITOR_DEPART` 从 `slot=3` 到 `slot=1`；留下的第 0 台没有 `MONITOR_STOP`，它的取帧线程仍在运行（`RUN enter` 之后没有 `RUN exit`）；两次改动之后只有同一份日志有新行、没有新的 `D0_ENTRY`。最后 `vmon-config.ps1 -Reset` 删掉三个值，读回 `readback presence=- count=- mode=-` 与 `RESULT: applied … presence=1 count=1 mode=1920x1080@60`。
3. 标识固定：每台的 ContainerId 与连接器号只取自驱动的常量表（第 i 台 ContainerId 末字节 `0x50` + i、连接器号 i），不随开机、宿主进程与适配器变化。由单测 `idd/test/test-vmon-identity.ps1` 核对源码与开发板实测的拓扑读数；开发板上由第 4 条在设备重启前后比较（设备重启换了宿主进程并重新初始化适配器）。
4. 重启虚拟显示器设备一次（`Presence` 0、`Count` 1）。重启之前第 0 台已出首帧。日志依次有 `D0_EXIT target=…`、`D0_EXIT poll timer, work items and watchdog stopped after <毫秒> ms`、`D0_EXIT recovery reset for the next adapter: …`、`D0_EXIT done: <n> monitor slots cleared …`，之后再一次 `ADAPTER_INIT_FINISHED status=0x00000000`、`MONITOR_CREATE 0x00000000 slot=0` 与 `FIRST_FRAME … slot=0`；没有 `MONITOR_CREATE slot=… failed` 与 `MONITOR_ARRIVE slot=… failed`。 次序由 `vmon-log.ps1 -Order` 判（`VMON-ORDER ok=yes`）。新宿主有 `D0_ENTRY`、`MONITOR_ARRIVE 0x00000000 slot=0` 与带活动路径的 `COMMIT_MODES`（系统把它接回桌面）；重启前后第 0 台的 ContainerId 逐字相同、末字节 `0x50`，在场一台；驱动报的适配器 LUID 前后各记一次（`VMON-LUID`，变不变只记录）。
5. 停用、启用虚拟显示器设备 3 次（`Presence` 0、`Count` 1），每次启用后等到第 0 台到达并有 `FIRST_FRAME … slot=0` 再停用下一次（最多等 30 s）。每次启用各有一次 `D0_ENTRY`、`MONITOR_ARRIVE 0x00000000 slot=0` 与 `FIRST_FRAME … slot=0`，每次停用各有一行 `MONITOR_CLEANUP`，写 `processing_thread` 与 `d0`；日志没有 `THREAD_HANDOFF … by=cleanup`；同一宿主的同一次 D0 里，`by=cleanup` 的交接之后没有同一台的 `WDF_DELETE before … stopped_by=none`，`D0_EXIT … watchdog stopped` 之后没有 `WATCHDOG armed`（与上面"开发板测试"第 8 项相同）。取帧线程自己出错退出时以 `stopped_by=none` 删交换链是设计行为（[交换链处理](../swapchain/README.md)的停止方表第一行），开发板实测设备重启与停用时各见到一行，都紧接在 `THREAD_EXIT acquire failed … hr=0x887a0026` 之后，因此只记录。 次数取 3：要防的几种拆除问题在开发板上没有复现率可依，推不出更多次数的出处，3 次覆盖停用、启用的来回与连续两次之间的交接；四种行的行数下限取实际做的次数。
6. 两条虚拟显示器路径同时在活动路径里时，`ccd-topo.ps1 -Mode idd -DryRun` 报错并提示用 `-IddLuid` + `-IddTargetId` 指定一条（返回码 2，`hint: several IDD monitors are active (Count > 1); …`），一次 APPLY 都没有调。切片自己设两台并把它们放进活动路径：`vmon-config.ps1 -Presence 0 -Count 2` 读回 `readback presence=0 count=2` 与 `RESULT: applied … presence=0 count=2 … reported=2`，在场两台（`VMON-MONITORS 2`）；`ccd-topo.ps1 -Mode extend` 后 `ccd-topo.ps1 -Mode query` 的 `idd identity` 行有两条（`VMON-IDD-PATHS 2`）。`ccd-topo.ps1` 的 `-WaitSec` 只给 `-Mode idd` 等"恰好一条活动路径"用，`-Mode extend` 不看它，因此切片在切换之后自己重查 `-Mode query`，最多等 10 s。末步 `vmon-config.ps1 -Reset` 读回 `readback presence=- count=- mode=-` 与 `RESULT: applied … presence=1 count=1 mode=1920x1080@60`；第 1 台离开，在场至多一台（`VMON-MONITORS-AFTER`），活动 IDD 路径至多一条（`VMON-IDD-PATHS-AFTER`）：`Presence` 回 1 之后第 0 台留不留看 HDMI 口的连接。

已知限制：睡眠唤醒在这块板上测不了。开发板实测 `powercfg /a` 的读数：S1～S3 被图形组件禁用；固件不支持低电量待机；休眠未启用。因此 `D0_EXIT` 只由设备停用、设备重启与整板重启触发，不写睡眠唤醒的切片。

## 开发板切片

上面第 1、2、4、5、6 条写成同目录 [board-checks.psd1](board-checks.psd1) 的五个切片（第 3 条在电脑上由单测核对，开发板上并入第 4 条），由判据运行器 `tools/ci/board-run.ps1` 执行；切片不写开关：`arrive`、`count`、`device-restart`、`enable-cycle` 第一步设 `Presence` 0、`Count` 1（`two-paths` 设 `Presence` 0、`Count` 2），末步 `restore` 用 `-Reset` 还原；运行器没有 finally，执行层"一步失败或超时只记这一步，后面的步骤照常运行"，这几片不写 `Premise`，前面任何一步失败都不跳过 `restore`。五个切片都不画测试画面，桌面由系统合成；虚拟显示器到达、离开与增减时系统扩展、收回桌面（五个切片的 `Visible` 都为 `slow`，见各片的 `Screen`），实体显示器每次拓扑变化至多黑一下，两次变化相隔数秒。

| 切片 | 判据 | 改不改开发板 | 要人看着屏幕 |
|---|---|---|---|
| `arrive` | 第 1 条 | 设 `Presence` 0、`Count` 1，末步 `-Reset`；读设备、显示器、标识与拓扑（30 s） | 否 |
| `count` | 第 2 条 | 不设开关：用 `vmon-config.ps1` 设 `Presence` 0、`Count` 1，改 `Count` 到 4 再回 1，末步 `-Reset` 回到缺省；系统随之扩展、收回桌面（`Visible` 为 `slow`，见切片的 `Screen`） | 否 |
| `device-restart` | 第 3、4 条 | 同 `arrive` 设值与还原，另 `pnputil /restart-device` 一次，前后比较标识（30 s） | 否 |
| `enable-cycle` | 第 5 条 | 同 `arrive` 设值与还原，另停用、启用 3 次，末次保持启用（40 s） | 否 |
| `two-paths` | 第 6 条 | 同 `arrive` 设值与还原，但 `Count` 设 2；另用 `ccd-topo.ps1 -Mode extend` 切拓扑（复原之后 Windows 按数据库恢复原拓扑 `[推断]`），`-Mode idd` 带 `-DryRun` | 否 |

- `arrive` 与 `two-paths` 的拓扑步骤在会话 1 运行，前提是要有已登录的控制台会话。`ccd-topo.ps1` 的每行以 `[yyyy-MM-dd HH:mm:ss.fff] ` 开头，拓扑判据的正则写上这段前缀。
- `enable-cycle` 的停用、启用次数是本模块自己的判据；`D0_ENTRY`、`MONITOR_CLEANUP`、`MONITOR_ARRIVE`（第 0 台）与 `FIRST_FRAME`（第 0 台）的行数由 `vmon-log.ps1 -Count` 算出（`VMON-COUNTS`），判据以 `Kind = 'value'` 要求各不少于 `cycles` 一步读出的次数（`VMON-CYCLES <n> ok=<n>` 的 n）；拆除计数读 `VMON-TEARDOWN` 一行，`stopped_by=none` 的删除只记录（`info`）。
- 判"已到达"读当前宿主的经过（第 0 台可能在切片之前就已在场）；判"某一步引起的变化"在那一步之前打标记，读标记之后的行。等首帧最多 30 s：开发板实测从 `D0_ENTRY` 到 `FIRST_FRAME` 约 7 s（`Presence` 1 时连读两次掩码、间隔 2 s 才报台；`Presence` 0 启动即报台，到达之后约 3 s 出首帧），30 s 留四倍余量，又短于驱动自己的 60 s 首帧看门狗。
- 不写整板重启的切片（开发板实测一次整板重启连等开机约 240 s）。重启前后要看的各项由以下判定覆盖：配置读回是 `device-restart` 的 `config`、`apply0`；重启前在场一台是 `monitors`；重启前的活动路径是 `arrive` 的 `idd`；重启前标识（ContainerId 末字节 `0x50`、`connector-0`）是 `device-restart` 的 `ident-before`、`arrive` 的 `identity` 与单测 `test-vmon-identity.ps1`；重启后在场一台是 `monitors2`；重启后的活动路径是 `commit`（新适配器上 `COMMIT_MODES` 有活动路径）与 `first`；前后标识相同是 `same` 与单测 `test-vmon-identity.ps1`（常量表、没有按次生成的 GUID、开发板实测三次读数 LUID 各不同而标识相同）；新宿主的 `D0_ENTRY`、第 0 台到达与台状态是 `d0`、`arrive`、`slot0`。
- `Presence` 1 的报台决定（连读两次掩码 0 才报台）属启用策略，在[启用策略的测试](../../config/policy/testing.md)的 `presence1` 切片判。

### 取驱动日志：vmon-log.ps1

驱动每个宿主进程写一份 `C:\rock5t\idd\logs\rk3588idd-<进程号>.log`：行首只有 `HH:mm:ss.fff`、没有日期；每写一行开关一次文件；满 16 MiB 改名为 `<同名>.1` 再开新文件；进程号会被之后的宿主重用，新宿主接着旧文件追加。所以按行首时刻截取会把前几天同名文件里的行算进来，也取不到切片开始之前已经写下的行。切片改用驱动包里的 `idd\vmon-log.ps1`（pwsh 7，只读日志，只写标记文件）：

```
pwsh -NoProfile -File <驱动包>\idd\vmon-log.ps1 -Mode mark
pwsh -NoProfile -File <驱动包>\idd\vmon-log.ps1 -Mode since [-From <正则>] [-Match <正则>] [-NoLines] [-WaitFor <正则> -WaitSec 30]
pwsh -NoProfile -File <驱动包>\idd\vmon-log.ps1 -Mode current [-From <正则>] [-Match <正则>] [-NoLines] [-WaitFor <正则> -WaitSec 30]
```

`since` 与 `current` 另可加 `-Count <名>=<正则>,…` 与 `-Order <名>=<正则>,…`（数组参数，在 pwsh 里以 `&` 调用脚本传入；名字是小写字母、数字与 `-`，以字母开头，同一次调用里不重复）。

| `-Mode` | 取哪些行 |
|---|---|
| `mark` | 不取行：把每份日志此刻的字节数写进 `-MarkFile`（缺省 `C:\rock5t\tmp\vmon-logmark.txt`），输出 `VMON-MARK files=<份数> bytes=<字节数> file=<标记文件>`。 |
| `since` | 标记之后写入的行。标记里有的文件从记下的字节数读起（标记恰在一行中途时跳过那半行），没有的从头读；文件比记下的短（标记之后满 16 MiB 改过名）时先读 `.1` 里记下位置之后的部分，再从头读新文件。各份按最后写入时刻从旧到新。 |
| `current` | 最新一份日志（按最后写入时刻）里最后一行 `D0_ENTRY` 起的行，即当前宿主、当前适配器的全部经过；这份日志里没有 `D0_ENTRY` 时连同它的 `.1` 一起找。 |

`-From <正则>` 把上表取出的行再从最后一条匹配行起截取（含这一行）；没有匹配行时一行不留，不退回全部行。它用于 `current` 里只看某件事之后的经过：开关不重启时，同一宿主里可能已有前面切片引起的同类行（例如更早的一次到达），不截取时汇总、`-Count` 与 `-Order` 会把它们算进去。

输出先是日志行，每行 `VMONLOG <文件名> <原行>`（`-Match` 只留匹配的行，`-NoLines` 一行不写）；再是下表的汇总行，按所取的全部行（给了 `-From` 时是截取之后的行）计算，不受 `-Match` 与 `-NoLines` 影响。给了 `-WaitFor` 时每 0.5 秒重取一次，直到某一行日志（不受 `-Match` 影响）或某一行汇总匹配，最多等 `-WaitSec` 秒（缺省 30），末尾多一行 `VMON-WAIT found=<yes|no> ms=<毫秒>`。退出码：0 正常；1 `-WaitFor` 没等到；2 参数不对、日志目录或标记文件不存在（输出一行 `ERROR: …`）。

| 汇总行 | 含义 |
|---|---|
| `VMON-FROM found=<yes\|no> skipped=<行数>` | 只在给了 `-From` 时写，排在最前：有没有匹配行，截取时去掉了前面几行。 |
| `VMON-LOGSEL mode=<模式> files=<文件,…\|none> lines=<行数>` | 所取的行来自哪几份文件（改名出来的写 `<同名>.1`）、共几行。 |
| `VMON-D0-ENTRY <n>` | 所取的行里 `D0_ENTRY` 的次数。 |
| `VMON-CREATE-SLOTS <台号,…\|none>` | `MONITOR_CREATE 0x00000000` 的台号，从小到大、不重复。 |
| `VMON-ARRIVE-SLOTS <台号,…\|none>` | `MONITOR_ARRIVE 0x00000000` 的台号，同上。 |
| `VMON-FIRST-SLOTS <台号,…\|none>` | `FIRST_FRAME` 的台号，同上。 |
| `VMON-STOP-ORDER <台号,…\|none>` | `MONITOR_STOP` 的台号，按出现的先后。 |
| `VMON-DEPART-ORDER <台号,…\|none>` | `MONITOR_DEPART` 的台号，按出现的先后。 |
| `VMON-SLOT <台号> state=<状态> create=<0x返回码\|-> arrive=<0x返回码\|-> first=<yes\|no> thread=<线程号\|none> running=<yes\|no>` | 每台一行，只列所取的行里出现过的台。状态：`created`、`arrived`、`failed`（建立或到达的返回码不为 0）、`stopping`、`departed`、`cleared`（其后有 `D0_EXIT done`）、`earlier`（第一次出现时前面没有它的 `MONITOR_CREATE`：是在所取的行之前建的）。`thread` 是最近一次 `RUN enter` 的线程，其后有同一线程的 `RUN exit` 时 `running=no`。每个 `D0_ENTRY` 清空全部台：新适配器从头报台。 |
| `VMON-TEARDOWN cleanup=<n> handoff=<n> wdf=<n> watch=<n>` | `MONITOR_CLEANUP` 行数；`THREAD_HANDOFF … by=cleanup` 行数；同一宿主同一次 D0 里同一台 `by=cleanup` 交接之后的 `WDF_DELETE before … stopped_by=none` 行数；同一宿主同一次 D0 里 `D0_EXIT … watchdog stopped` 之后的 `WATCHDOG armed` 行数。换一份文件（`.1` 与新文件算同一宿主）或遇到 `D0_ENTRY` 时后两项重新配对。 |
| `VMON-COUNTS <名>=<行数> …` | 只在给了 `-Count` 或 `-Order` 时写：每个正则匹配的行数，先列 `-Order` 的名字，再列 `-Count` 的，各按给出的先后。 |
| `VMON-ORDER ok=<yes\|no>` | 只在给了 `-Order` 时写：第一项出现，且其后每一项的第一次出现都晚于前一项的第一次出现时为 `yes`；缺任何一项为 `no`。 |
| `VMON-ORDER-AT <名>=<位置\|-> …` | 同上：`-Order` 每一项第一次出现在所取的行里的第几行（从 0 起；没出现写 `-`）。 |

各切片的用法：`arrive` 读 `current` 并等第 0 台出首帧；`count` 先设 `Presence` 0、`Count` 1 并读回 `applied` 行，确认第 0 台已出首帧，在 `Count` 4 之前打标记，`Count` 4 与 `Count` 1 之后各读一次 `since`，最后读 `current` 看第 0 台的线程仍在运行；`device-restart` 先读 `current` 等第 0 台出首帧并记下标识与 LUID，在重启设备之前打标记，重启之后读 `since` 并用 `-Order` 判 D0 退出到新宿主首帧的先后；`enable-cycle` 在 3 次之前打一个总标记，每次启用之前另打一个，启用后读那一个之后的 `since` 等第 0 台出首帧，3 次之后读总标记之后的全部行，用 `-Count` 数四种行。启用策略的 `presence1` 读 `current`，用 `-From` 从最后一行 `VMON arrival pending …` 截起，再用 `-Order` 判"待确认"、报台决定与到达的先后。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-03 | 30.0.1203.1332 | 设备在场且启用时 `pnputil /restart-device` 一次，D0 往返满足：旧实例 `D0_EXIT target=5: stopping the poll timer, its work items (reconcile running=0, 0xE03 sample running=0) and the watchdog`、`D0_EXIT poll timer, work items and watchdog stopped after 0 ms`、`D0_EXIT recovery reset for the next adapter: …`、`D0_EXIT done: 0 monitor slots cleared without IddCx calls, 0 handed-off threads joined`；约 0.1 s 后新实例 `D0_ENTRY`、`ADAPTER_INIT_FINISHED status=0x00000000`、`VMON config applied gen=0 presence=1 count=1 mode=1920x1080@60`；没有 `MONITOR_ARRIVE slot=… failed`。到达失败一支本次没有触发。 |
| 2026-12-09 | 30.0.1209.1931 | 切片 `arrive`、`count`、`device-restart`、`enable-cycle`、`two-paths` 都满足。`count` 由 1 台改 4 台再改回 1 台：槽 1～3 都建起、到达并出首帧（`VMON-FIRST-SLOTS 1,2,3`），改回 1 台时离开顺序完成（`VMON-STOP-ORDER 3,2,1`、`VMON-DEPART-ORDER 3,2,1`，三台都是 `state=departed`），第 0 台的线程仍在运行 |
| 2026-12-06 | 30.0.1206.1242 | 切片 `arrive`、`count`、`device-restart`、`enable-cycle` 满足，是 4 台改回 1 台第一次走完离开顺序 |
| 2026-10-29 | 0.0.1029.1713 | 一台到达后 `ccd-topo` 的 `connector-0` 与 ContainerId 末字节 0x50 相符；拔线重启后同一台仍按固定标识出现。显示器名在会话里报成 `Generic PnP Monitor`，要按 `-Display` 认。 |
| 2026-10-28 | 0.0.1028.242 | 4 台到达各有 `FIRST_FRAME`；4 台改回 1 台时两次都停在交换链拆除，离开顺序未能完成，不通过。 |
| 2026-10-27 | 0.0.1027.2148 | 一台到达、槽 0 的标识与模式正确；`Count` 4 时 4 台到达；`Count` 1 时宿主不再写日志，未完成离开。 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VDP-DRV-MON[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`rk3588idd.cpp` 同时放着交换链与恢复的代码，`idd_vmon_policy.h` 同时供[启用策略](../../config/policy/testing.md)使用；这三个路径都是本模块"代码位置"表里列出的，别的微模块改动会让本模块的读数变旧，重跑本表即可。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:idd/rk3588idd.cpp`、`gpu-win:idd/idd_vmon_policy.h`、`gpu-win:idd/ccd-topo.ps1`、`gpu-win:idd/vmon-log.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File idd/test/run.ps1` | `^Logs: .+$` |
| `arrive` | 切片 | `VDP-DRV-MON:arrive` | — |
| `count` | 切片 | `VDP-DRV-MON:count` | — |
| `device-restart` | 切片 | `VDP-DRV-MON:device-restart` | — |
| `enable-cycle` | 切片 | `VDP-DRV-MON:enable-cycle` | — |
| `two-paths` | 切片 | `VDP-DRV-MON:two-paths` | — |

- `unit` 运行四份单测、标识表的核对与两份板上脚本（`vmon-log.ps1`、`vmon-config.ps1`）的自测，其中 `vmon-log.ps1` 的自测另按开发板证据回放五个切片；末行是 `Logs: <临时目录>`，退出码 0。
- `two-paths` 自己设台数与拓扑并在末步复原，不需要人到场：`Presence` 0、`Count` 2 由 `vmon-config.ps1` 写进设备硬件键，末步 `-Reset` 删掉并读回；`ccd-topo.ps1 -Mode extend` 应用 `SDC_TOPOLOGY_EXTEND`，把两台虚拟显示器的活动路径留给 `-Mode idd -DryRun` 判。复原之后 Windows 按数据库里这组显示器的记录恢复原拓扑 `[推断]`；首次上板后用 `display-topo.ps1 -Mode query` 核一次。
