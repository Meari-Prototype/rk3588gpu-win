# 启用策略的测试

本文件写虚拟显示器在开发板上的验收：机器判据怎么采、不插拔的模拟、手工真插拔、远程软件的一次性确认，以及开发板探查项。

- 文档号：`VDP-CFG-POL`。

## 单元测试

- 用例在 `idd/test/idd_vmon_policy_test.cpp`，与另外三份单测编进同一个程序。
- 命令（电脑上）：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；脚本部分的倒数第二行是 `PASS vmon-config: <n> checks`，末行是 `Logs: <临时目录>`。

| 用例 | 覆盖什么 |
|---|---|
| `TestParsePresence` | 取值 0、1、2、超大值、类型不对；缺省为 1；开发板上三组真实配置各一遍。 |
| `TestParseCount` | 打开键回 0xC000000F、读值回 0xC0000034、读到值三种读法；取值 0、1、4、5、`0xFFFFFFFF`、类型 REG_SZ。 |
| `TestReconcileSlots` | 要报 / 不报、台数 1～4、各槽有无的组合；先离开后到达，离开按台号从大到小。 |
| `TestPresenceAlways`、`TestPresenceNoPhysical` | 两种 `Presence` 的到达与离开；序号不变不重算；读失败保持上一次判断。 |
| `TestArrivalDebounce` | 一次掩码 0 不到达，连续两次才到达；非 0 立即离开；两次之间夹一次读失败。 |
| `TestEscAdapter`、`TestEscAdapterFromInit` | 三个通道失败码各一遍重新查找；换 LUID 与找不到各写一次；初始化选到 GPU 时预置起点。 |
| `TestRegReadClass` | 注册表值的四类：开发板实测的 0xC000000F、0xC0000034 判不存在，0xC0000039 判读失败；缓冲不足一类（0x80000005、0xC0000023、长度大于缓冲）判类型不对；REG_SZ "10"（6 字节）判类型不对、按缺省，且不让同一周期的 `Count` 修改失效；类型不对的原因行初始化时写，运行中由 REG_DWORD 改成 REG_SZ 时写一次，同一结果不重复写（设想输入）。 |
| `TestDiffConfig`、`TestConfigReadFailure` | 开发板上真实配置两两组合；`Count` 1↔4；`Presence` 0→1 清序号；读失败保持当前配置。 |
| `TestPresenceSwitchSeq` | `Presence` 0→1 与 1→0 时序号与待到达的清理。 |
| `TestReadFailure` | 0xE03 读失败去重、恢复计数。 |
| `TestEscapeLayout`、`TestEscapeReply` | 0xE03 信封字段、掩码与序号的偏移、驱动拒绝与版面不符的原因；`rkgpu_disp_state` 第 1 版与第 2 版都认（只读前缀字段，两版相同），版本 0 与 3 不认。 |
| `TestPollHandoff` | 定时器、对账与采样工作的交接；采样阻塞时对账仍然运行。 |
| `TestVmonNotify` | 连接变化通知的状态机：首次即试、失败按 30 s 重试、同一失败只写第一次、LUID 变了（GPU 设备重启）重建、拆对象后退回 2 s 定时器；GPU 侧种类位 0x10。 |

## 板上的连接变化通知切片

`board-checks.psd1` 的 `notify` 切片只读日志，不写开关、不重启：最新的 `C:\rock5t\idd\logs\rk3588idd-<进程号>.log` 里应有
`VMON display change notification: CPU event registered on adapter <LUID> (kind 0x10)`、没有 `… unavailable …`，且
`VMON poll started: … the same timer stays as fallback` 在。驱动收下用途的那一行 `escape: CPUEVENTUSAGE object <对象>
(device <设备>, kinds 0x10, group filter 0)` 写在 IDD 首次注册时，比切片步骤窗口早；切片改为用包里的 `gpudiag.ps1` 的
`log -All`（`GET_LOG`，经 Escape/IOCTL 读本次开机的驱动日志环，最多 2 MB）取出这一行，步骤预算 60 s、切片预算 3 min，
读不到时输出 `CPUEVENTUSAGE-NONE` 与读到的字节数。插拔之后另有
`VMON display change: the GPU signaled the CPU event, sampling 0xE03 now`，只记录（要有人插拔才有）。

## 板上的到达去抖切片

`board-checks.psd1` 的 `presence1` 切片判 `Presence` 1（缺省）的报台决定：开关组写 `HpdForceMask` = 7（"不插拔的模拟"，两个 HDMI 口与 DP 输出都报没接），
驱动在下一个 2 s 轮询周期读到掩码 0，第一次只记 `VMON arrival pending (connected mask 0x00000000 seq <n>): confirm on the next check`，
下一次仍是 0 才写 `VMON arrival (connected mask 0x00000000)` 并建第 0 台。开关在第一步之前就已写好，切片读当前宿主最后一次
`D0_ENTRY` 起的经过（`vmon-log.ps1 -Mode current`），再用 `-From` 从最后一行"待确认"截起，等截取的行里第 0 台出首帧（最多
30 s），三种行的先后由 `vmon-log.ps1 -Order` 判（`VMON-ORDER ok=yes`）。截起的原因：运行器先跑没有开关的切片，再跑有开关的组
（`tools/ci/lib/board-checks.ps1` 文件头的"分组"），本片同一批里排在显示器报告各片之后；开关不重启，IDD 宿主不换，当前宿主里
已有前面切片在 `Presence` 0 下的到达（例如 `enable-cycle` 最后一次启用时一启动就报台），按整个宿主的第一次出现判先后会取到那
一次而误判。组末运行器删掉开关，第 0 台随之离开。预算 15 s：开发板实测写开关之后约 4 s 报台、再约 3 s 出首帧。

电脑上由 `idd/test/test-vmon-log.ps1` 回放这一片：开发板实测的开关之后 5 行（待确认、报台决定、建台、到达、首帧，取自同一开关
下旧 `arrive` 切片的那次运行）前面接按批内先后造出的经过（`Presence` 0 启动即报台并出首帧，还原成 `Presence` 1 后离开，设想值），
四项判 `PASS`、`VMON-ORDER-AT pending=0 decision=1 arrive=3`；同样的经过不截取时 `-Order` 取到前面的到达而判 `ok=no`；
5 行原样单独回放判 `PASS`；把建台与到达挪到报台决定之前（设想值）时 `order` 判 `FAIL`。
不画测试画面；Windows 把桌面扩展到虚拟显示器、删开关后收回，实体显示器每次拓扑变化可能黑屏一次。

## 板上的 DP 接着时不报告切片

`board-checks.psd1` 的 `dp-holds` 切片判"Type-C 的 DP 输出接着显示器时，两个 HDMI 口都没接也不报虚拟显示器"。开关组写
`HpdForceMask` = 3，只盖两个 HDMI 口；DP 上接着显示器时 0xE03 的掩码应是 `0x00000004`，不是 0。一步做完：

1. `display-topo.ps1 -Mode query` 读目标 2 有没有接着显示器（`DP-SINK yes|no`）与活动的虚拟显示器路径数，`vmon-config.ps1 -Show`
   读生效的 `Presence`（`VMON-PRESENCE <n>`）。
2. `gpudiag.ps1 disp` 读 0xE03 的掩码（`connected dp (mask 0x00000004)`）。
3. 等 8 s：虚拟显示器到达要连续两次读到掩码 0，2 s 一次的轮询至少读三次。
4. 再读一次掩码与活动的虚拟显示器路径数（`VMON-ACTIVE-PATHS 0`）。

DP 上没有显示器（`DP-SINK no`）或 `Presence` 不是 1 时判 SKIP：前者掩码本来就是 0，虚拟显示器到达是对的；后者不看掩码。
虚拟显示器不出现，屏幕不变；判 FAIL 时虚拟显示器会出现，组末删掉开关后离开。

## 判据怎么采

三路判据都这样采：

- 驱动日志：`C:\rock5t\idd\logs\rk3588idd-<进程号>.log` 里的 `VMON arrival`、`MONITOR_ARRIVE … slot=<i>`、`FIRST_FRAME`、`VMON config applied … reported=<k>`。
- 系统枚举：`Get-PnpDevice -Class Monitor -PresentOnly` 的在场显示器、`topo-q.ps1` 的路径与模式、`display-mode.ps1 -ListModes` 的模式表。
- 截屏：`paint-screen.ps1 -Color 808080` 画满整屏时，用 `screen-grab.ps1` 截同一块屏，`GRAB` 行的 `top` 应在 (128,128,128) 附近，`share` 不小于 0.95。

约定：

- 下文"虚拟显示器"指 `topo-q.ps1` 里 `idd=True`、`monitor="RK3588 VMon"` 那条路径的 `gdi=\\.\DISPLAYn`。`screen-grab.ps1 -List` 对所有屏都报 `monitor='Generic PnP Monitor'`，按名字无法识别（开发板实测）。
- 宿主进程没重启的证据：日志文件名不变，且没有新的 `D0_ENTRY`。
- 可见画面只有静止的整屏灰色，符合[测试画面的防闪烁规则](../../../testing/display-safety.md)。
- 三个开发板脚本的用法见[开发板辅助脚本](../../../testing/helpers/board-scripts/README.md)。

## 不插拔的模拟

- 在服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下写 REG_DWORD `HpdForceMask`，值为 7。
- 结果：0xE03 报两个 HDMI 口与 DP 输出都没接，驱动按"不接显示器"处理。值为 3 时只盖两个 HDMI 口：DP 上接着显示器时掩码仍是 `0x4`，虚拟显示器不报告。
- 这个值每次都重读，改完不用重启 GPU 设备。删掉它就回到真实的连接状态。
- Windows 仍看到接着的显示器，模拟因此只验证驱动的判断，不验证"只剩虚拟显示器"时的行为。
- 开关的取值与影响见[热插拔的开关说明](../../../display/monitors/hotplug/reference.md)的"开关"表。

## 开发板测试

前提：用待验收的提交生成驱动包，包里有 `idd\`。把驱动包根目录的 `screen-grab.ps1`、`display-mode.ps1`、`paint-screen.ps1`（`tools/board/` 下的同名脚本），以及仓库根的 `tools/resident-recover.ps1`，都拷到开发板的 `C:\rock5t\tmp\`。

1. 删掉现有设备，再按缺省策略重装：不给 `-VirtualMonitor`。

   ```
   pwsh -NoProfile -File <包目录>\idd\uninstall-idd.ps1
   pwsh -NoProfile -File <包目录>\install-resident.ps1
   ```

   结果：汇总里的 `vmon` 行是 `installed <版本>, enabled`，设备没有问题码；日志有 `VMON presence=1 (… source=missing …)`、`VMON count=1`、`VMON poll started`、`VMON config applied gen=0`。
2. 运行回归，确认没有别处被带坏。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident -Session1 -GlExpect pass
   ```

   结果：末行 `RESULT: PASS (0 failed step(s))`。
3. 模拟三处都没接：把 `HpdForceMask` 设为 7。

   结果：约 2～6 秒内日志依次有 `VMON arrival pending`、`VMON arrival`、`MONITOR_ARRIVE … slot=0`、`FIRST_FRAME`；在场显示器多一台 `Generic Monitor (RK3588 VMon)`；`topo-q.ps1` 报虚拟显示器路径活动、模式 `1920x1080@60`；主画面仍在 HDMI。
4. 列模式表。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -ListModes -Display \\.\DISPLAYn
   ```

   结果：`MODES count=28`，各项与[模式配置](../modes/README.md)的"模式表"一节一致。
5. 改两个模式各一次，再改回缺省。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 2560 -Height 1440 -Hz 60
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 1920 -Height 1080 -Hz 144
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 1920 -Height 1080 -Hz 60
   ```

   结果：每次 `changed=yes`；`topo-q.ps1` 报的模式与请求一致；日志有对应的 `SURFACE … <宽>x<高>`。
6. 截一块虚拟显示器的屏：会话 1 里画灰，同时截屏。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\paint-screen.ps1 -Screen \\.\DISPLAYn -Color 808080 -Seconds 40
   pwsh -NoProfile -File C:\rock5t\tmp\screen-grab.ps1 -Display \\.\DISPLAYn -Name vmon-gray
   ```

   结果：`GRAB` 行 `top` 约 (128,128,128)，每通道容差 6，`share` 不小于 0.95；PNG 取回电脑后用 `python -I tools\board\linkr-pix.py <PNG> solid` 复核，结论一致。
7. 不停用设备改台数。先记下日志文件名，再改。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 4
   ```

   结果：`RESULT: applied … count=4 … reported=4`；在场有 4 台 `RK3588 VMon`；日志文件名不变，没有新的 `D0_ENTRY`；4 个槽各有 `FIRST_FRAME`。
8. 记一次显存用量，再改回一台。

   ```
   Get-Counter '\GPU Adapter Memory(*)\Shared Usage'
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 1
   ```

   结果：3 台离开，`reported=1`。用量只记录，与 1 台时对比，超过 200 MB 时记下来。
9. 改首选模式，再回到缺省。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Mode 1280x720@60
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
   ```

   结果：`RESULT: applied`，日志有 `MONITOR_CREATE … mode=1280x720@60`；`-Reset` 后回到 `1920x1080@60`。
10. 两个 `Presence` 各试一次（先删掉 `HpdForceMask`）。

    ```
    pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 0
    pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 1
    ```

    结果：`Presence` = 0 时虚拟显示器出现；改回 1 且两个口都接着时它离开。
11. 设备停用时只写值。

    ```
    pwsh -NoProfile -File C:\rock5t\tmp\resident-recover.ps1 -Mode idd-disable
    pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 2
    pwsh -NoProfile -File C:\rock5t\tmp\resident-recover.ps1 -Mode idd-enable
    ```

    结果：第二条末行是 `RESULT: saved (device disabled; applies when enabled)`。启用后设 `HpdForceMask` = 7，两台到达。
12. 加固：`Presence` = 1、没有 `HpdForceMask`。重启 GPU 设备后再模拟三处都没接。

    ```
    pnputil /restart-device ACPI\RKCP3005\0
    ```

    结果：约 6 秒内虚拟显示器到达，日志有 `VMON 0xE03 adapter <旧> -> <新>`；删掉开关后它离开。
13. 连续 3 次只短暂模拟断开：设 3，0.8 秒后删掉，每次间隔 10 秒。

    结果：没有 `VMON arrival` 行。到达去抖挡住了这几次。
14. 类型写错的值不冻结配置：把 `Presence` 写成 REG_SZ "10"，再改 `Count`。测完删掉这个值、改回原来的 `Count`。

    ```
    reg add "HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters" /v Presence /t REG_SZ /d 10 /f
    pnputil /restart-device "<虚拟显示器设备实例 ID>"
    reg add "HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters" /v Count /t REG_DWORD /d 2 /f
    ```

    结果：初始化的 `VMON presence=1 (… type=1 length=6 … source=bad-type …)` 与一行 `Presence is type 1, 6 bytes`；改 `Count` 后 2 秒内有 `VMON config applied … count=2`，没有 `VMON config read failed`。

## 真插拔（手工）

需要有人在场。拔与插各一下，中间不动线缆。

1. 拔掉两个口的 HDMI 线。
2. 判：日志有 `VMON arrival`。同时记录 Windows 是否仍认为第一个口接着显示器、主画面在哪台，并截虚拟显示器与主屏。
3. 用 RustDesk 连一次，按下一节的四条确认。线保持拔着。
4. 只读查 `AutoAdminLogon`，判断开机后会不会自动登录。

   ```
   Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon' -Name AutoAdminLogon
   ```

   结果：`AutoAdminLogon` 的值记下来，作为第 6 步看锁屏还是看登录界面的依据。
5. 重启开发板，等它回到 Windows。

   ```
   tools/board/reboot-wait.sh reboot
   tools/board/reboot-wait.sh wait 600
   ```

   结果：脚本退出码 0。
6. 判开机后的结果：日志有 `RENDER_SELECT`、`VMON arrival`、`FIRST_FRAME`；内核日志里第一个口的接管行与 `gpudiag.ps1 disp` 的 `connected`、`scan` 两行；控制台用户登录后能截到虚拟显示器的屏。
7. 再用 RustDesk 连一次：开机后能连上并看到桌面。开发板不自动登录时，在登录界面能连上并登录。
8. 插回两根线。
9. 判：日志有 `VMON departure`；在场显示器回到 Linkr 与 PX27U Wave；两个口回到复制，主画面在 HDMI；Linkr 截图是正常桌面。

> 注意：第 5 步的重启要有人在场。脚本退出码 2 表示开发板进了 Armbian，需要重启回 Windows。

## 用 RustDesk 的一次性确认

四条都是看一眼就够的检查：

- 连上后看到 Windows 桌面，鼠标能动，开始菜单能打开。
- 记下 RustDesk 显示器菜单里有几台、默认显示哪台。这是"只有虚拟显示器时它截哪台"的答案。
- 在设置 › 系统 › 屏幕里选虚拟显示器：分辨率下拉有 12 种；1920×1080 的刷新率有 30、60、120、144 Hz。
- 在 RustDesk 里锁屏，能看到锁屏界面；输入密码能解锁。

## 开发板探查项

| 探查项 | 怎么取 | 判什么 |
|---|---|---|
| 1. 不接显示器开机时第一个口的状态 | 真插拔第 5、6 步：内核日志的接管行、`gpudiag.ps1 disp` 的 `connected` 与 `scan` 两行、Windows 的在场显示器 | 固件是否点亮第一个口、接管是否成功、主画面在哪台。结果决定是否要另做显示输出的改动 |
| 2. 开发板是否自动登录 | 真插拔第 4 步的 `AutoAdminLogon` | 决定"登录前"是看锁屏还是看登录界面 |
| 3. 开机时 GPU 与本驱动的启动先后 | 开机后日志的 `RENDER_SELECT` 一行，以及 `VMON 0xE03 adapter` 或 `VMON render adapter found late` | GPU 是否晚于本驱动启动 |
| 4. 改 `Mode` 后系统用哪个模式 | 改 `Mode` 后 `topo-q.ps1` 报的模式 | 系统用新首选模式，还是沿用显示数据库里存的模式。只记录 |
| 5. 4 台 1920×1080 时的显存用量 | 开发板测试第 8 步的 `Get-Counter` | 与 1 台时对比，dwm 是否正常。只记录 |
| 6. GDI 截屏能不能截到虚拟显示器 | 开发板测试第 6 步 | 截不到时改用 DXGI 桌面复制 |
| 7. 复制模式下的来回 | 真插拔第 9 步的 `display-topo.ps1` | 虚拟显示器到达再离开后，两个 HDMI 口能否回到复制 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-10 | 30.0.1209.2345 | DP 接着时不报告（`dp-holds`）：通过。Pixio 经 USB-C 接 DP、Linkr 接第二个 HDMI 口，`HpdForceMask` = 3 只盖两个 HDMI 口，等 8 s 前后 0xE03 都读 `connected dp (mask 0x00000004)`，活动的虚拟显示器路径数 0，`Presence` 1；开关复原为未设。整片约 55 s |
| 2026-11-03 | 0.0.1103.242 | 不接显示器开机（第二台显示器关着、Linkr 的线拔着）：两个口开机时都报没接，Windows 只认到虚拟显示器，主屏在它上面（1920×1080@60）；开机后约 5 秒到达、出帧。RustDesk 连上后看到桌面，系统里只有这一台显示器，分辨率 12 种、1920×1080 下 144/120/60/30 Hz。插回 Linkr 后第一个口报已接、提交 1920×1080，虚拟屏离开。探查项 1 的问题不再出现。同日设备启用状态下的整套回归没有与虚拟显示器有关的失败。缺省启用放行 |
| 2026-10-29 | 0.0.1029.1713 | 真插拔：拔掉两根线后约 2 秒 `VMON arrival`、出帧，插回后 `VMON departure`；RustDesk 能看到桌面，虚拟屏 12 种分辨率、1920×1080 下 144/120/60/30 Hz，锁屏与解锁正常。线拔着重启后虚拟屏仍然到达（`RENDER_SELECT ours=found`），开发板自动登录；开机后 RustDesk 连接因有线网卡不通没验成。探查项 1：固件把第一个口点成 640×480，驱动按此接管、模式表为空，Windows 仍认为第一个口接着显示器，主屏留在它上面，RustDesk 截的是它；插上显示器后仍是 640×480。探查项 2：`AutoAdminLogon` = 1。探查项 3：GPU 先于本驱动启动。会话里显示器名报成 `Generic PnP Monitor`，`screen-grab.ps1 -Monitor 'RK3588 VMon'` 找不到，要用 `-Display`。显示输出可用前缺省启用不放行 |
| 2026-10-28 | 0.0.1028.242 | 两处修复后的复测：翻页窗口不再黑，4 台不再退回 WARP，`-Reset` 与回归判法都对；4 台改回 1 台时两次都停在交换链拆除，设备启用时 Vulkan 多出一个 Mali，不通过。真插拔与 RustDesk 确认未做。明细见下 |
| 2026-10-27 | 0.0.1027.2148 | 13 步里 10 步通过；第 2 步回归 4 项失败、第 7 步之后不稳、第 8 步超时，不通过。真插拔与 RustDesk 确认未做。明细见下 |

复测的逐项结论（第二台显示器关着，Windows 里只有 Linkr，第二个口按没接处理）：

| 项 | 结果 | 原文 |
|---|---|---|
| 设备启用、没报虚拟显示器时的翻页窗口 | 通过 | `d3d11probe -window 60 2`：`RESULT pass=7 fail=0`，`screen px tri(64,64) = 0,255,153; bg(192,192) = 255,0,77 ok`；dwm 读回应用缓冲采用 `gpu_readback`，没有 `D3DKMTLock2` 失败 |
| 虚拟显示器到达后的翻页窗口 | 通过 | 同上，7/7 |
| 设备停用时的翻页窗口 | 通过 | 同上，7/7 |
| 回归，设备启用 | R1、R9、2a、V12 通过；V4w、S6、S7 不通过 | `mali 2 (want 1)`：Vulkan 把虚拟显示器的适配器也当作本驱动 |
| 回归，设备停用 | 通过 | `RESULT: PASS (0 failed step(s))` |
| 第 7 步 `-Count 4` | 通过（两次） | 4 台到达各有 `FIRST_FRAME`；系统收回交换链的 `0x887a0026` 记 `budget=ignore`；2 分钟内没有退 WARP、没有宿主重启 |
| 第 8 步 `-Count 1` | 不通过（两次） | 第一次宿主死锁：派链回调等旧取帧线程，旧线程在 `WdfObjectDelete(交换链)` 里与离开显示器的调用等同一把 IddCx 锁，停用设备回 3010。第二次宿主在 `ntdll!RtlpWaitOnCriticalSection` 里访问违例，UMDF 重启宿主 |
| `-Reset`，生效配置不变 | 通过 | `RESULT: applied gen=0 presence=1 count=1 mode=1920x1080@60 reported=0 (unchanged)` |

- 只离开一台（删掉 `HpdForceMask`）时正常离开。
- 开发板上虚拟显示器设备保持停用。

逐步结果（内核与上一次同包，虚拟显示器驱动与开发板脚本为当次构建）：

| 步 | 结果 | 原文 |
|---|---|---|
| 1 | 通过 | `vmon installed <版本>, enabled`；日志 `VMON presence=1 (… source=missing …)`、`VMON count=1`、`VMON config applied gen=0 … reported=0`、`VMON poll started` |
| 2 | 不通过 | `RESULT: FAIL (4 failed step(s))`：R1、R9 仍按"虚拟显示器不在或停用"判；2a 的适配器枚举把 `RK3588 Virtual Monitor`（`indirect=1 render=0`）当成本驱动的适配器；V12 翻页窗口屏上 `0,0,0`（见下） |
| 3 | 通过 | 设开关后 1.8 秒 `VMON arrival pending`，再 2 秒 `VMON arrival`、`MONITOR_ARRIVE … slot=0`、`FIRST_FRAME`；拓扑里虚拟显示器 `1920x1080@60` 扩展在 (1920,0)，主屏仍是 HDMI |
| 4 | 通过 | `MODES count=28`，顺序与模式表一致 |
| 5 | 通过 | 三次 `changed=yes`，拓扑与请求一致，日志 `SURFACE … 2560x1440`、`1920x1080` |
| 6 | 通过 | `GRAB … top=(128,128,128) share=1.0000`；电脑上 `linkr-pix.py solid` 同为 (128,128,128)、100% |
| 7 | 判据成立，之后不稳 | `RESULT: applied gen=1 … count=4 … reported=4`，在场 4 台，日志文件不变、没有新的 `D0_ENTRY`。随后各交换链反复 `SET_DEVICE … hr=0x887a0026`、`THREAD_EXIT acquire failed … hr=0x887a0026`，`SET_RENDER_ADAPTER fallback … (warp)`；约 70 秒后宿主进程重启，新宿主同样退回 WARP，两条交换链 `PARK_SWAPCHAIN` |
| 8 | 不通过 | `RESULT: TIMEOUT (no 'VMON config applied' within 10 s …)`：重启后的宿主在 22:23:06 之后不再写日志，`Count` = 1 没被读到。4 台时共享显存 101 MB（只记录） |
| 9 | 通过 | `MONITOR_CREATE … mode=1280x720@60`，系统随即改用 1280×720（探查项 4）；`-Reset` 后回到 1920×1080@60 |
| 10 | 通过 | `Presence` = 0 时出现；改回 1 且两个口都接着时 `VMON departure` |
| 11 | 通过 | `RESULT: saved (device disabled; applies when enabled)`；启用后设开关，两台到达、各有 `FIRST_FRAME` |
| 12 | 通过 | `VMON 0xE03 adapter 00000000:00373f14 -> 00000000:0093f677`；设开关后约 3 秒到达，删开关后离开 |
| 13 | 通过 | 三次短暂断开只出现一次 `VMON arrival pending`，没有 `VMON arrival` |

- 第 8 步之前停用再启用了一次设备，第 9～13 步在新宿主上运行。
- 翻页窗口全黑：虚拟显示器设备启用时，即使它没有报任何显示器，`d3d11probe -window` 的两个翻页模型窗口在物理屏上整块是黑的，BitBlt 模型窗口正常。停用设备后同一探针 7/7。设 `NoSetRenderAdapter` = 1、换用含交帧拷贝缓存写回的构建都还是黑（开发板实测）。
- 旧包记录：`vmon-config.ps1 -Reset` 在生效配置不变时等不到 `VMON config applied`，报 `TIMEOUT`；之后的包报 `RESULT: applied … (unchanged)`（见上面"复测的逐项结论"的「`-Reset`，生效配置不变」一行），现行行为见 [runtime-apply](../runtime-apply/README.md) 的"生效配置不变"一条。
- 开发板上虚拟显示器设备保持停用。
