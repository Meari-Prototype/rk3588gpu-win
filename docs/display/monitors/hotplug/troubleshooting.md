# 热插拔的排障

## 开机时第二个口没接，之后打开显示器仍无信号

| 项 | 内容 |
|---|---|
| 现象 | 开机时第二个口的显示器关着，之后打开：日志有 `port 1 connect skipped: preflight did not report ready; no cleanup and no write` 与 `port 1 connect failed (port 1 preflight missing): hpd is high but child 1 is reported disconnected`，Pixio 无信号、系统里没有第二台。`port 1 preflight` 行里 `hpd 1 ok`，只有 `hdmi1_free 0x000a2029 miss`（值随固件不同），其余项都是 `ok`。重启 GPU 设备后点亮 |
| 原因 | 固件在开机时把 `DSP_IF_EN` 的 bit5（hdmi1_en）留着。启动时的就绪准备要把 hpd 与 `hdmi1_free` 一起看：HPD 低时 `hpd` 也是缺项，门判不成立，于是只读拒绝、不做收尾。显示器之后接上时，接上入口原先只核读数，不补做启动那一步收尾，缺项一直在，于是每次上升沿都跳过并报未接 |
| 检查 | `port 1 preflight` 行的 `hdmi1_free` 是否 `miss`、它的值 bit5 是否为 1；`hpd` 是否为 `ok`；其它项是否有 `miss`。有 `miss` 时看同一时刻的 `port 1 readiness:` 行，它列出缺的项名 |
| 处理 | 接上入口在读 EDID 之前调与设备启动同一个入口 `RkgDispPort1Preflight`：唯一缺项是 `hdmi1_free` 且 HPD 为高时，先复用停设备的第二个口收尾（关链路、关图层、撤回 VP1、PHY1 复位、恢复 TX_ON），再清 `DSP_IF_EN` 的 bit5、读回、复检一次，通过后读 EDID 并报告接上，系统的提交点亮。复检仍缺项时写 `port 1 readiness: <缺失项…>` 并报未接，等下一个 HPD 上升沿再试。旧驱动可以临时执行 `pnputil /restart-device "ACPI\RKCP3005\0"` |

## 只用第一个口时，第二台显示器黑屏但不待机

| 项 | 内容 |
|---|---|
| 现象 | 拓扑只有目标 0。第二个口关闭约 18 s 后，旧驱动在日志里依次写 `hdmi1 status change … -> connected 0`、`-> connected 1`、`port 1 lit at 1080p60 (1920x1080, vic 16), no layer bound: background black`、`port 1 connected at 1080p60, waiting for the os commit to apply a mode`；`gpudiag link` 的 `port1` 一直是 `lit on`，显示器有信号但全黑。现行做法同一场景只写一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`，没有 `port 1 lit at 1080p60` |
| 原因 | 信号停止后 Pixio 自己发一次 HPD 脉冲（低约 0.8 s，开发板实测）。旧驱动的接上入口总是按 1080p60 点亮，不看目标 1 在不在当前拓扑；系统不把目标 1 加回拓扑，没有提交，端口一直亮到下一次拓扑切换。点亮本身又会让显示器在约 18 s 后再发一次脉冲，形成循环 |
| 检查 | `display-topo.ps1 -Mode query` 的 `rk target 1` 是否 `active=False`；日志有没有脉冲忽略行；`gpudiag link` 的 `port1` 行是不是 `pixel_khz 0`、`mode 0x0`、`vp_total 0x0`、`vp_active 0x0`、`scrambler off`（`lit` 仍是 `on`：这一格只看 `PortMask` 与 `PortPowerOff`，不表示有输出）；VP1 的 `DSP_CTRL`（`0xFDD90D00`）是不是 `0x8000000F`（bit31 standby = 1） |
| 处理 | 接上只读 EDID、不点亮，口一直不亮到系统提交把目标 1 加进拓扑。低电平不超过 2 000 ms 的 HPD 脉冲整段忽略并重读 EDID 比对：不关输出、不清 EDID 缓存、不报告；超过 2 000 ms 按拔掉上报（晚 2 s 报出），回到高按接上（只读 EDID）。规则不看拓扑与点亮状态。判据与日志见 [设计](design.md) 的"第二个口的 HPD 脉冲" |

## 开机后第二台显示器从拓扑里消失

| 项 | 内容 |
|---|---|
| 现象 | 两台都开着重启，扩展模式。开机时第二个口按 3840×2160 点亮约 1.3 s 后，日志依次有 `hdmi1 status change … -> connected 0`、`port 1 edid cache cleared`、`child 1 reported disconnected`，约 0.5 s 后一行 `port 1 hpd pulse <N> ms ignored: target 1 is not in the topology …`（开发板实测 679 ms）。之后再没有 `-> connected 1`。`display-topo.ps1 -Mode query` 读到 `dbTopology=INTERNAL paths=1`、`rk target 1: available=False active=False`，桌面只在第一台 |
| 原因 | Pixio 收到 4K 信号后自己把 HPD 拉低约 0.7 s。旧驱动对拉低那一刻目标 1 在拓扑里、口点着的脉冲不过滤，按拔出处理并报告断开；系统约 14 ms 后提交了不含目标 1 的拓扑（开发板实测）。旧驱动在回到高时只看这一刻的拓扑与点亮状态，过滤条件已经成立，于是把上升沿按脉冲忽略。系统收到了断开，却收不到接上 |
| 检查 | 同一段日志里 `child 1 reported disconnected` 之后是否紧跟 `hpd pulse … ignored`，中间是否有 `commit: source 0 is not in the new topology`；`escape 0xE03` 行的 `Tgt[1].Connected` 是否变成 0 |
| 处理 | 开机时目标 1 在拓扑里且口点着，Pixio 那次不超过 2 000 ms 的拉低按显示器自己的脉冲整段忽略，不报告断开，只写一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`，见 [设计](design.md) 的"第二个口的 HPD 脉冲"。拉低超过 2 000 ms、已按拔出处理并报告了断开的一段，回到高时按接上处理（只读 EDID、报告连接），不论目标 1 在不在拓扑里，并在 `-> connected 1` 之前写一行 `port 1 hpd high again after a <N> ms low (over 2000 ms): handled as an unplug and a connect`，见 [设计](design.md) 的"第二个口的 HPD 脉冲"。规则不看拓扑、点亮状态与显示器电源 |

## 拔插后系统把显示器当成无名显示器，任务栏不回来

| 项 | 内容 |
|---|---|
| 现象 | 第二台显示器拔下几秒以上再插回后有桌面，但任务栏与主显示器留在另一台上，分辨率是 1920×1080。`display-topo.ps1 -Mode query` 里目标 1 的 `monitor=""`、`monitorPath` 含 `Default_Monitor`；内核日志有 `QueryDeviceDescriptor uid 1 … -> 0xc01d0001`、`monitor modes: target 1 added 1 of 1`，按原排列恢复时有 `is supported: … rejects: path scaling fit` |
| 原因 | 插回时口关着（拔下期间系统撤了路径，或显示器电源关闭），驱动在上报连接之前没有读到 EDID。系统查询描述符得到“没有描述符”，把这台显示器建成通用显示器，用另一份排列；模式表只有 1080p60，原排列的放大模式因此被拒 |
| 检查 | 插回那一刻的 `port 1 connected while the port is off …` 行。正常是 `edid <N> byte(s) read before the report`；`W` 行 `the edid read before the report failed (<失败的一步>, …)` 写明失败在哪一步，再看它上面 `disp.mode: port 1 edid while off:`、`disp.phy:` 与 `disp.ddc:` 的原因行 |
| 处理 | 重启 GPU 设备（`pnputil /restart-device "ACPI\RKCP3005\0"`）或再拔插一次，系统重新查询描述符后恢复原排列。反复出现时按“检查”一项的失败步骤排查：`phy pll failed` 看锁相环的日志，`edid read failed` 看 DDC 的超时与应答计数 |

## 显示器改了设置（EDID 变了）之后模式表还是旧的

| 项 | 内容 |
|---|---|
| 现象 | 显示器在菜单里改设置后自己拉低 HPD 一次（约 0.5～1 s 的短拉低）。日志有一行脉冲忽略、一行 `port 1: the edid re-read after the ignored <N> ms pulse differs from the cache at byte <位置> (cached 0x<值>, read 0x<值>; …)`，随后 `child 1 reported disconnected (the edid changed during an ignored pulse)` 与一次接上报告；系统重新枚举之后按新的 EDID 提交 |
| 原因 | 显示器用一次短拉低通知"我的 EDID 变了"。脉冲本身被忽略（不当作拔插），但忽略之后驱动重读一次 EDID 与缓存逐字节比对，不同就按一次拔插处理：报断开、新 EDID 换进缓存、报接上。比对相同（多数设置改动不修改 EDID）只写一行 `… identical to the cache …`，模式表不动 |
| 检查 | 差异行的位置与两边的值；重读失败时看 `the edid re-read … failed (status 0x…)` 行与同一时刻 DDC 那侧的原因行，缓存保留、不报告；口没点着（时钟关着）与缓存为空时分别是一行 `no edid re-read …: port 1 is not lit` 与 `…: the cache is empty`，同一原因只写第一次 |
| 处理 | 无需处理。要在开发板上复现"不同"的分支：把另一份 EDID 写进 `EdidTestPort1`（重读入口每次读完都按它替换缓存），再用 `HdmiTestMask` bit1 把第二个口按低读 1 s 左右（不超过 2 000 ms，口点着时）后设回 0，等提交窗口里或出图中的那次忽略之后就是差异行与断开、接上两次报告 |

## 驱动热更新后第一个口画面还在，但换模式一直被拒（旧驱动包）

| 项 | 内容 |
|---|---|
| 现象 | 旧驱动包热更新（驱动重新启动）后第一个口画面仍在 1920×1080，换模式被拒：`port 0 snapshot clock check FAILED: 25200 khz (refresh 0 hz, 0 = 60 assumed) … 7 of 12 phy0 item(s) differ …; snapshot clock set to 0`、`port 0 commit … refused at step 0: snapshot pixel clock 0 khz`；`gpudiag link` 同时报 `port0: lit on, pixel_khz 148500` |
| 原因 | 旧实现按 VP2 定时与 60 Hz 计算出 25 200 kHz，与 PHY0 记着的 25 175 kHz 有 7 项对不上，就把时钟记 0；1000/1001 一档只在第一个口 HPD 上升沿补核，没有新的边沿就一直为 0。上一个驱动实例停止时写回的是它启动时取的那份快照（开机时固件的 640×480 定时与窗口），PHY0 按 25 175 kHz 重走 |
| 检查 | 当前驱动包的取快照行应是 `port 0 snapshot clock check ok: 25175 khz (refresh 0 hz, 0 = 60 assumed), ropll rate 251750 khz matches all 12 phy0 items (candidate 1000/1001)`，计数行写 `pixel clock 25175 khz … relock 25175 khz`，没有 `snapshot clock check FAILED` |
| 处理 | 当前驱动包在取快照时就把 1000/1001 作为候选，开机即认，不需要拔插线缆。仍出现 `FAILED` 时按 [第一个口的模式切换 › 排障](../../hdmi/port0-mode-switch/troubleshooting.md) 查 PHY0 的 12 项有没有读全（`UNREAD`）与 PHY0 在不在出像素时钟（`DARK` 不会记 `FAILED`） |

## 第一个口上电两次都失败后已关输出，拓扑查询里目标 0 仍显示可用

| 项 | 内容 |
|---|---|
| 现象 | 第一个口在唤醒时请求模式与 1080p60 回落均失败并关停输出后，桌面移至第二个口（目标 0 `active=False`），但运行 `display-topo.ps1 -Mode query` 查询 `QDC_ALL_PATHS` 时目标 0 仍为 `available=True` 并保留原监视器名称，且日志中连续出现三次 `commit: path 0->0 invalid (status 0xc01e0300)` 与 `target 0 mode list: 12 mode(s) from edid` |
| 原因 | 旧实现在 `DxgkDdiSetTimingsFromVidPn` 调用栈内同步调用 `DxgkCbIndicateChildStatus` 上报断开，但同次调用返回时 `TargetState.ConnectionStatus` 仍填写 `0xE`（`LinkConfigurationSucceeded`），且未清空 `Tgt[0]` 的 EDID 缓存与目标 0 模式表；系统在本次时序提交收尾时保留了目标 0 的监视器可用态，并在重新枚举时继续从缓存获取模式表 |
| 检查 | 核对失败后的日志是否包含 `port 0 disconnected (power-on failure): edid cache cleared …, target 0 mode list emptied …`、`set timings: path … target 0 wake-up failed: TargetState.ConnectionStatus 0xe -> 0xd` 与 DDI 返回后的 `disp.hpd: child 0 reported disconnected (source: power-on failure, context: hpd thread, connected 0; …)` |
| 处理 | 当前驱动在关停端口 0 输出时同步清空目标 0 的 EDID 缓存与模式表并置 `Port0EdidTried = 1`，将本次唤醒失败路径的 `TargetState.ConnectionStatus` 写为 `0xD`，并在离开 DDI 调用栈后由热插拔线程（或工作项）上报子设备 0 断开。需要恢复第一个口输出时，排除链路故障（或删除测试开关 `DispTestCommitFail`）后插拔一次线缆或重启 GPU 设备（`pnputil /restart-device "ACPI\RKCP3005\0"`） |

## Linkr 接第一个口时热插拔一直为低

| 项 | 内容 |
|---|---|
| 现象 | Linkr 接第一个口（丝印 HDMI 1）开机：`poll thread started (… port 0 bit16 initial hpd 0 …; soc_status1 0x1d200240)`、`status: uid 0 connection = connected 0 (debounced hpd)`，之后一直没有 `hdmi0 status change … -> connected 1`；UEFI 没有从这一口读到 EDID（一次按 640×480 点亮，一次把第二个口 Pixio 的 3840×2160 时序克隆到这一口）；Linux 下 hdmi0 同样检测不到。同一块板上 Pixio 接第一个口时 bit16 为 1，Linkr 接第二个口时正常 |
| 原因 | 硬件：第一个口接口 +5V 那颗肖特基二极管（丝印 D2）开路，接口 +5V 脚没有电（用万用表量 D2 两端判定；元件太小，按永久损坏处理，不修）。Linkr 靠源端的 +5V 拉高 HPD，所以在第一个口一直为低；Pixio 自带电源，接同一个口正常。驱动与固件留在 SoC 寄存器里的状态已排除 |
| 检查 | 开机日志的 `initial hpd` 与 `soc_status1` 整字，按 [platform.md](platform.md#SOC_STATUS1%20里两个口的各位) 拆出 hdmi0 的 bit16～20 与 `[15:13]`；Linkr 断电重插前后的同两项；UEFI 画面是否出现在 Linkr 上 |
| 处理 | Linkr 只接第二个口。要第一个口的判据时让 Pixio 接第一个口（例如 `DSP-HDMI-P0SW:attended-pixio-port0`）；要 Linkr 接第一个口的判据（换线、`clone-oversize`）在本板上不运行，记为已知限制 |

已判定：

- SoC 一侧读到的 HPD 为低：这次开机 hdmi0 的 bit16～20 全为 0，`[15:13]` 也为 0；能检测到时这几位全为 1、计数不为 0（开发板实测，见 [platform.md › SOC_STATUS1 里两个口的各位](platform.md#SOC_STATUS1%20里两个口的各位)）。
- 不是本驱动或固件留在 SoC 里的状态。主依据：两次 Linkr 接第一个口读不到之间，01:44 与 01:50 两次由 Pixio 接同一个口，hdmi0 的 bit16～20 全为 1（`soc_status1 0x1d7f6240`，开发板实测）；同一块板、同一个口、同一份驱动与固件下 SoC 一侧能读到高电平，因此 SoC 寄存器里没有留下让这一口读成低的状态。旁证：本驱动对热插拔通路只读 `SOC_STATUS1`，只会把 `SOC_CON7` 的本口通路位置 1，不写 `GPIO1_A5` 的复用与上下拉，接口 +5V 没有软件开关 [推断]；整机重启之后 UEFI 重新设复用与通路位，仍读不到 EDID，Linux 也检测不到，这些寄存器的状态不会跨过整机重启 [推断]。
- SCDC 守护没有写过 Linkr：
  - Linkr 的 EDID 没有 HDMI 论坛能力块，第一个口在 Linkr 下扰码状态为"关"，守护整拍跳过。
  - `FirstPortModeset` 缺省为 1，这一档第一个口读 EDID，EDID 没声明 SCDC 时守护整拍跳过、一个 DDC 事务都不发。
  - SCDC 的两个入口在传输开始前查本口的 HPD，为低就直接返回"显示器没接"（`RkgDispDdcHpdHigh`，`driver/dispout_ddc.c`）；HPD 一直为低时守护不会到达 Linkr。
  - 例外只有一档：`FirstPortModeset` = 0 且第一个口没有有效 EDID，这一档不读 EDID，守护仍可能读写显示器的 SCDC（[HDMI 2.0 高码率 › 第一个口](../../hdmi/hdmi20-tmds/design.md#第一个口)）。缺省配置不在这一档。
- 第一个口的板上通路能工作：Pixio 接同一个口时 bit16～20 全为 1。

查明的结果是下表第二种：第一个口的接口 +5V 没有送出（D2 开路，实测）。下表留作排查时的记录。

可能的原因，与能区分它们的下一项读数：

| 原因 | 区分的读数 |
|---|---|
| Linkr 的输入停在异常状态，不再拉高 HPD | Linkr 断电重插后 bit16 变为 1、读到 EDID、点亮 1080p60 |
| 第一个口的接口 +5V 没有送出：Pixio 自带电源、不依赖它，Linkr 依赖它给 HPD 或 EDID 存储器供电 [推断] | Linkr 断电重插后仍为低；用万用表量 HDMI 1 接口 +5V 脚对地的电压，与 HDMI 2 比较 |
| 线缆或 HDMI 1 接口的 HPD、+5V 触点接触不良 | 断电重插后仍为低、+5V 正常时，换另一根线接 HDMI 1。每次读数记下用的是哪根线；同一根线接 HDMI 2 正常即排除线缆 |

本机参考查不到：

- `SOC_STATUS1` 的 bit17～20 与 `[15:13]` 的确切含义：本机的 TRM 文本没有 `SYS_GRF` 一章。
- Linkr 的 HPD 由谁供电、在什么条件下拉高：没有 Linkr 的说明书或电路资料。
- HDMI 规范对接收端何时拉高 HPD、何时复位 SCDC 的要求：本机没有 HDMI 规范原文。
