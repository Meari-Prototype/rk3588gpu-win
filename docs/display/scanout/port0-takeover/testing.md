# 第一个口接管的测试

本文件写主机单测、开发板测试与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：脚本输出 `SELFTEST-DISP: PASS`，`hosttest_disp: N ok, 0 FAIL`。

| 组 | 覆盖什么 |
|---|---|
| `DSP-HDMI-VP vop2` | 换基址两笔写的偏移与值；非法端口与非法地址时零写入；读回顺序 |
| `DSP-SCAN-PORT0 takeover` | 地址是否可用：0、正好 4 GiB、超过 4 GiB、两份非页对齐判不可用；页首与 4 GiB 下最后一页判可用 |
| `DSP-SCAN-PORT0 port0 fw scan` | 目标 0 离开拓扑：输入开发板上复制 → 只用第二台、扩展 → 只用第二台、开机直接只用第二台三种提交序列，核对端口 0 落在固件帧缓冲 `0xe76e0000`、只写 MST 与 `CFG_DONE`、第二台换 2560×1440 时端口 0 不动、目标 0 再进拓扑时下一次翻页换回源的地址；另按驱动给的窗口（换过模式时是已生效模式的窗口，没换过时是固件窗口）核对能不能换：四档已验模式 1920×1080、1280×720、1360×768、1600×1200 与行距少 4 字节都判换（窗口的行距 × 高不超过 7680 × 1080），2560×1440 与多一列、多一行、行距多 4 字节判不换；换过 1600×1200、1280×720 再离开拓扑都换到固件帧缓冲 |
| `DSP-SCAN-PORT0 port0 desk switch` | 第一个口换 CLUSTER2：换窗计划的矩阵逐格核对（接管 × VP2 待机 × 快照 × 快照缺 Cluster 项 × 开关 bit0 × 当前记录，14 格）；结果码的英文名；正向读回不符时的当场写回清单（ESMART2 的 `REGION0_CTRL` 按快照的掩码 `0x33F` 合入、CLUSTER2 关窗两笔，3 笔）；反向换回 ESMART2 的 4 笔（MST 写退役前板上换过的扫描段块地址、`REGION0_CTRL` 按快照合入、CLUSTER2 关窗两笔）；接管时 VP2 是否出帧（PHY0 读不到时等一次提交位：等到判出帧、当场换窗，等不到只移记录）与分页关窗等不等提交的口径，逐格见[10 位主表面扫描的测试](../../hdr/argb10-scanout/testing.md)"桌面窗口的来源" |
| `DSP-SCAN-PORT0 handback fail` | 停机交回的失败注入（`Parameters\HandbackFailAt`）的四个判定函数：参数键的值归一（1、2 是注入点，0、3、0x101、0xFFFFFFFF 按关）；开机标记的八种组合（本次开机的第一次读到、标记与进程内缓存各说本次开机已处理过、标记或缓存来自上一次开机），上一次开机留下的值只在第一次开始设备时按 0 处理；写回一步与回滚结论（1 报告确认、2 报告没确认，关与越界值不注入）；归一之后每个注入点都进失败分支且只报一种回滚结论。组的来由见[停机交回的失败注入](#停机交回的失败注入) |
| `DSP-HDMI-P0SW snap`（换窗取基准的几条） | 换窗取快照基准按块号与块内序号查（`RkgDispCalcSnapFind`）：开关 `ColorTransform` 为 0 与为 1 都取到窗口块槽 3（ESMART2 的 `REGION0_CTRL`，开发板实测偏移 `0x1c10`，掩码 `0x33F`，表前多一项不影响）；GRF 块槽 1 取到 `VO1_GRF` `CON3`；窗口块槽 43、不存在的块号与空出参都回 0；按下标"表长减窗口块项数加 3"取到的是别的槽（偏移不是 `0x1c10`），这条反例故意让它留在失败状态，锁住表尾算式在表尾有别的块时取错 |
| `DSP-HDMI-P0SW port0 fw fit` | 按长度判断能否改为扫描固件帧缓冲：四档已验模式的窗口判换、2560×1440 判不换、长度正好相等判换、窗口说了算；窗口不知道时十组输入与按长度判断之前的结果和原因相同；开关为 0 时开发板固件窗口与没有窗口结果相同；窗口放不进时端口 0 留在源的缓冲上、一笔不写。组归[第一个口的模式切换](../../hdmi/port0-mode-switch/testing.md#主机单测) |

## 开发板测试

1. 安装驱动包，重启开发板。
2. 打开内核日志，找接管的三行。结果：有 `disp: context created`、`disp: vp2 timing:`、`disp: port 0 taken over:`。
3. 查 VidPn 用的时序。结果：有 `disp.vidpn: target 0 timing (VP2 readback): total 2200x1125 active 1920x1080`。
4. 查当前扫描地址。

   ```
   gpudiag disp
   ```

   结果：`scan pa` 与扫描段块基址相同。开发板实测块基址 `0xDEC20000`，换地址行也写这个值。

> 注意：新驱动下 `GpuDisplay` 写 0 只关显示功能供排查，不切回旧显示路径。

判据：

- 没有 `disp: port 0 takeover skipped`。
- 没有 `disp: port 0 release FAILED`。
- `disp.vop2:` 的换地址行是 `confirmed`，不是 `TIMEOUT`。

> 注意：新路径下第一个口的时序由固件决定，判据不假设 1080p60。判读时序要看 `disp: vp2 timing:` 的实际读回。

### 目标 0 离开拓扑

工具：`tools/board/display-topo.ps1`，复制到开发板的 `C:\rock5t\tmp\` 再运行。只看采集卡与内核日志，不插拔线缆。

1. 切到扩展（或 `-Mode clone`），等两台都出桌面。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode extend
   ```

2. 切到只用第二台。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode single -Target 1
   ```

   结果：内核日志有 `disp.vop2: switch port 0 -> 0xe76e0000 confirmed`，紧跟
   `disp.vidpn: commit: port 0 scan address 0x… -> 0x00000000e76e0000 (firmware framebuffer) confirmed`。
   采集卡上是固件帧缓冲的静止画面。
3. 在第二台的显示设置里换到 2560×1440。结果：日志有
   `disp.vidpn: commit: target 0 still has no source; port 0 scan address 0x00000000e76e0000 (the firmware framebuffer), not written`；
   采集卡上仍是同一幅静止画面，不是画面错乱。
4. 按第 1 步切回扩展。结果：之后有 `disp.vop2: switch port 0 -> 0x…` 或翻页行 `targets 0x1`，采集卡回到桌面。

判据：

- 第 2 步之后没有 `port 0 scan address kept at` 与 `FAILED`。
- 第 3 步那一行写的是 `the firmware framebuffer`，不是 `NOT the firmware framebuffer`。

上面这一节已上板通过，见[验证记录](#验证记录)。

> 注意：`display-topo.ps1` 带 `-Width 2560 -Height 1440` 时源模式没换成，返回 `VERIFY mismatch`。第 3 步改用
> `display-mode.ps1 -Width 2560 -Height 1440`，结果行 `after=2560x1440@60Hz`。

### 接管后换桌面窗口

缺省配置（`DeskCluster` bit0 = 1）重启 GPU 设备一次，判据：

- 内核日志有 `port 0 desktop switch -> cluster2 (takeover)`，没有 `desktop switch skipped`。
- `gpudiag disp` 的 `desk:` 行是 `port0 desktop CLUSTER2 … ->cluster2 tries 1 ok 1`；Linkr 截图是桌面，没有竖条噪点。

接着换模式两次，判据：

- `tools/board/display-mode.ps1 -Width 1280 -Height 720 -Native` 再换回 1920×1080：没有
  `window description … not written after`，每次换完 Linkr 截图是桌面。

显示器电源往返，判据：

- `PowerCycleTest` = 1 时 `kmtprobe dispresume`：末行 `RESULT pass=<n> fail=0 skip=0 exit=0`，内核日志有
  `port 0 timing unchanged, desktop window rewritten and settled`。

## 停机交回的失败注入

交回的失败一支（`port 0 release FAILED`）只在写回没读回确认时走到，而硬件读回总是确认，开发板上造不出来。驱动因此加了注入 `Parameters\HandbackFailAt`（缺省 0 = 关；判定是 `driver/dispout_calc.c` 的 `RkgDispCalcHandbackFailPoint`、`RkgDispCalcHandbackFailStale`、`RkgDispCalcHandbackFailWriteback`、`RkgDispCalcHandbackFailRollback`，读参数键与开机标记在 `driver/device.c` 的 `GpuReadHandbackFailAt`）：取 1 时 `RkgDispStopHandover` 把写回这一步按没读回确认处理——一笔不写、读回保持当前地址，然后走同一个失败分支；取 2 再把这句报成回滚也没确认。

注入只在交回走到写回这一步时生效。第一个口在停设备时不出帧（`RkgDispPort0NotScanning`：VP2 待机、PHY0 没有像素时钟、关输出三者任一）时，交回写一行 `disp: port 0 released while not scanning …` 就返回，写回一步不执行，注入也不生效，驱动另写一行 `W disp: port 0 release: fault injection HandbackFailAt N not used: port 0 is not scanning, so this stop never reaches the write back step (nothing was injected)`（行为与没有注入时完全相同）。

所以这一片的前提是**第一个口接着显示器、醒着、并在出图**。上一次上板判 `FAIL` 就是这个原因，不是驱动不注入了：`restart-klog.txt` 里 `stop+release` 那一段写着 `port 0 connected 1 active 0`，紧接着 `disp.mode: port 0 edid read: no sink on port 0 (soc_status1 0x1d228240, hpd bit16 0)`（第一个口的 HDMI 接收端当时不在）、`disp.mode: port 0 disconnected: … target 0 mode list emptied (0 mode(s))`，目标 0 没有模式可用、系统一次都没点亮它，停设备时 `vp2 … standby 1`，交回在不出帧那一支就返回。也就是说：`hpd bit16 0` + `edid read: no sink` 说明的是**显示器没接或没醒**，不是驱动的错。

切片因此先把第一个口叫回来：按 `display-topo.ps1 -Mode query` 的目标 0 活动路径行判它在不在桌面上（与 `DSP-HDMI-P0SW` 同一判法），不在时依次 `monitor-power.ps1 -On`（唤醒显示器）、`display-topo.ps1 -Mode detect`（照显示设置的“检测”要系统重新认一次）、两个 HDMI 口都 `available=True` 时 `display-topo.ps1 -Mode extend -Targets 0,1`，再复判一次；判到就写一行 `P0 target=<T> gdi=<G> mode=<WxH@Hz>`。叫不回来时**判 `INVALID` 而不是 `FAIL`**，判词里带日志里那句原始读数（`P0 sink: port 0 edid read: no sink on port 0 …`），操作者一眼看出是显示器没接。

拓扑：`prep` 只在第一个口不在桌面上时才切一次拓扑，那是别人的桌面状态。所以切片开头 `save` 一步按 `display-topo.ps1 -Mode save -File C:\rock5t\tmp\dsp-p0-handback\topo.json` 存下开始时的显示配置，片末 `resback` 一步按同一个文件还原（与 `DSP-HDMI-P0SW` 的 save/resback 同一写法）。这两步只记 `info`，还原失败不让这一片红。

开关按 `StartFailAt` 的同一个依据处理上一次开机留下的值：每次开机的第一次 `StartDevice` 读到它时按 0 处理（写一行 `W start device: HandbackFailAt 0x… left over from the previous boot: ignored`），并把这台机器的这一次开机记进持久状态键 `HandbackFailAtBoot`。所以开机加载时这个值不生效，一次失败不会变成每次开机都失败；同一次开机内写值并重启 GPU 设备照常注入。

上板由切片 `DSP-SCAN-PORT0:handback-fail` 走：

1. 组首写 `HandbackFailAt` = 1 并重启 GPU 设备。这一次重启的停设备按关走：注入在重启之后的这次加载里才装上，日志有一行 `start device: HandbackFailAt 1 armed …`。
2. 切片先 `save` 存下显示配置（`RES TOPO RESULT mode=save … verify=ok`），再由 `prep` 点亮并读出第一个口（一行 `P0 target=… gdi=… mode=WxH@Hz`；不在桌面上时先唤醒、检测、必要时扩展）。
3. 切片自己重启一次 GPU 设备，这一次的停设备走进注入。内核日志按次序有 `disp: port 0 release: fault injection HandbackFailAt 1: the write back of 0x… is reported as not confirmed, rollback confirmed (nothing was written, the port keeps scanning 0x…)` 与 `disp: port 0 release FAILED: write back 0x… over 0x… (status 0xc00000b5), rollback confirmed; the scanout block is kept (leaked on purpose, VOP2 may still scan it): reboot required (scanout block leaks N)`。
4. 之后的显示状态：注入一笔都没写，端口 0 继续扫源的主表面，交回之后屏幕停在最后一幅画面上；块与池故意不还（`Dev->Leaked`），设备重新起来时重新接管第一个口，桌面回来。
5. 片末 `resback` 按 `save` 存下的文件还原显示配置（只记 `info`）。
6. 组末由运行器删开关并重启。那一次的停设备仍按上一次加载里读到的值失败一次，多留一块扫描块；之后的加载读到 0，整机重启之后这个值也不再生效。

判据：

- `prep` 有 `P0` 行（第一个口在活动路径上）；没有时判 `INVALID`，判词里是 `P0 sink: port 0 edid read: no sink on port 0 …` 与 `T0 none: …`——显示器没接、没醒，不是驱动的问题。
- 有上面这三行，状态码是 `0xc00000b5`（`STATUS_IO_TIMEOUT`），写的是 `rollback confirmed`，泄漏计数不为 0（`scanout block leaks N` 在这一行里判）。
- 同一次停设备的汇总行 `stop device: disp leaks: scanout block N` 只记录：同一次开机里别的停设备也可能漏过块。
- 没有 `not used: port 0 is not scanning`：注入真的用掉了，不是又一次落在不出帧那一支上（上一次上板就是这样判 `FAIL` 的：`restart-klog.txt` 里 `stop+release: … port 0 connected 1 active 0`，停设备时 VP2 待机，交回在不出帧那一支返回，注入一次也没生效）。
- 没有 `went in with the write back`：走的是失败一支，不是写回成功那一支。
- 设备回到问题码 0、状态 OK；重启之后第一个口重新接管（`disp: port 0 taken over: <the acquire receipt|the per-boot record|the esmart2 readback> 0x… recorded as the firmware scan address`）。

判据本身在电脑上有回归自测：`pwsh -NoProfile -File tools\ci\test\test-port0-handback-fail.ps1`（`tools/ci/host-ci.py`
的 `test-port0-handback-fail` 项，约 2 秒，不连开发板）。它读这一片的 `Extract` 与 `Checks` 原文，把驱动
（`driver/device.c` 的 `armed` 行、`driver/dispout_core.c` 的注入行与失败分支 E 行）写出的样子写成临时证据交判据库判：
`inject` 与 `failed` 两行各自命中一次、各不命中一次（状态码换成 `0xc0000001`、泄漏计数换成 0、`rollback` 换成没确认）；
开机闸门（只有 `left over from the previous boot` 那一行时取不到 `armed`，本片判 `INVALID`）；注入装上却没被用掉那一支
（`not used: port 0 is not scanning` 出现时 `used` 判 `FAIL`）；第一个口一开始就不在出图时 `prep` 的前提判 `INVALID`、本片
不出别的判定；以及每一条 `From=` 都是这一片的步骤名（`restart.on:klog` 对应 `Switches` 的 `Restart = gpu-device`）。
末行 `TEST-PORT0-HANDBACK-FAIL: PASS (33 checks)`。板上读数仍待补：这一片改到"先点亮第一个口再重启"之后上一次上板
（包 30.26.1214.2325）的读数判 `FAIL`，原因见上一段。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-SCAN-PORT0[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行列接管与交还所在的 `driver/dispout_core.c`。它也承载别的显示模块的代码，改动会把本模块的读数判旧；目标 0 离开拓扑所在的 `driver/dispout_vidpn.c` 与寄存器访问层 `driver/dispout_vop2.c` 归别的模块为主，只写进判据文件的 `Paths`。

`handback-wb` 判停机交还的写回一支：停止设备时第一个口的扫描地址不是固件帧缓冲，整组写回把固件帧缓冲的地址放进同一笔 `CFG_DONE`，交还写一行 `disp: port 0 released: the firmware scan address 0x… went in with the write back's cfg_done (was 0x…), settled … ms`，括号里的旧地址不是固件值。平常重启 GPU 设备走不到这一支：系统先把目标 0 撤出拓扑，驱动随即把第一个口换到固件帧缓冲，交还只见到“已经是固件值”一支（`DSP-HDMI-P0SW:stop-restore` 的 `stop.release` 判这一支）。切片不写开关，而是把第一个口换到比固件帧缓冲大的模式（不保存）：窗口放不进帧缓冲，目标 0 撤出拓扑时端口 0 留在源的缓冲上，停止设备时地址就不是固件值。

- 第一个口的目标号与 GDI 名取 `display-route.ps1` 的 `ROUTE` 行；固件帧缓冲的几何取内核日志文件里最后一次驱动加载之后的 `target 0 timing (VP2 readback)` 行的有效区；模式取这台显示器模式表里面积大于它的逐行模式中最小的一个。固件已点成这台显示器最大的模式时没有这样的模式，判 `INVALID`。
- 判写回一支那一行（固件地址取重启之后新起的这一次接管行）、没有 `port 0 release FAILED`、停止汇总的扫描块与上下文计数为 0、重启之后第一个口接管并回到桌面；`port 0 scan address kept at …` 与写回一步的地址行只记录。

交还失败一支（`port 0 release FAILED`）由测试开关造出来，判据是切片 `handback-fail`：驱动在交回的写回一步加了注入 `Parameters\HandbackFailAt`（`driver/device.c` 的 `GpuReadHandbackFailAt` 在 StartDevice 读一次，缺省 0 = 关），取 1 时写回这一步一笔不写、按没读回确认处理，走同一个失败分支（置 `Dev->Leaked`、计一块扫描块泄漏、写 E 行）。不经整组写回、由交还自己写地址的一支（`wrote back the firmware scan address`）仍没有开关：它只在 `FirstPortModeset` 为 0、跳过写回一步时可能走到，而那时第一个口不换模式，目标 0 离开拓扑总能换到固件帧缓冲。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_core.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `handback` | 切片 | `DSP-SCAN-PORT0:handback-wb` | — |
| `handback-fail` | 切片 | `DSP-SCAN-PORT0:handback-fail` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.954 | 接管成功，读到旧 HDMI 显示驱动在扫描的缓冲 `0xEE6F7000`；系统在目标模式上返回 `STATUS_GRAPHICS_INVALID_FREQUENCY`，没有提交、没有翻页 |
| 2026-10-21 | 0.0.1021.1139 | 退役前板上读数：接管读到 `0xE76E0000`；扫描地址换到扫描段块 `0xDEC20000` 并读回确认；约 0.4 秒后因扫描段换出蓝屏，原因不在本模块 |
| 2026-10-21 | 0.0.1021.1558 | 一次性启动项进新路径，只用一次；接管读到 `0xE76E0000`，换到 `0xDEC20000` 并确认；433 s 不蓝屏；`-Path legacy` 重启后回旧路径。桌面全黑，原因在呈现，不在本模块 |
| 2026-10-21 | 0.0.1021.1745 | 同 0.0.1021.1558：接管、换地址、回旧路径都通过；桌面仍全黑 |
| 2026-10-21 | 0.0.1021.2025 | 同 0.0.1021.1558：换到 `0xDEC20000` 并确认（`polls 2 8 ms`），回旧路径通过；桌面仍全黑 |
| 2026-10-21 | 0.0.1021.2124 | 同 0.0.1021.1558：换到 `0xDEC20000` 并确认（`polls 2 11 ms`）；结束 dwm 后 CDD 再次模式切换到 `0xDF409000` 并确认；回旧路径通过；桌面仍全黑 |
| 2026-10-21 | 0.0.1021.2245 | 同 0.0.1021.2124：开机换到 `0xDEC20000`、结束 dwm 后换到 `0xDF409000`，都确认；回旧路径通过；桌面仍全黑 |
| 2026-10-21 | 0.0.1021.2323 | 开机 4 次模式切换都确认（`polls 1 0 ms`）；之后由每帧翻页接着换地址，Linkr 出桌面。在新路径上直接运行 `-Path legacy` 蓝屏（多平面叠加接口没挂），重启后再运行通过 |
| 2026-10-24 | 0.0.1024.805 | 目标 0 离开拓扑通过。扩展切只用第二台：`commit: port 0 scan address 0x00000000dec20000 -> 0x00000000e76e0000 (firmware framebuffer) confirmed: target 0 left the topology (source 1 -> none)`，模式核对 `fits the framebuffer 1920x1080 pitch 7680`。第二台换 2560×1440 后，采集卡整屏 `(1, 1, 1) 100.00%`，不是画面错乱。切回扩展 `verify=ok`，第一个口回到桌面 |

- 验证记录最后一行：内核日志没有存档，换地址行引自当次上板记录。第 3 步的 `still has no source` 一行与第 4 步的
  换回行没有存档，未核对。整屏颜色由 `tools/board/linkr-pix.py <截图> solid` 统计。

停机交还在开发板上只走到过"扫描地址已是固件值"一支：每次重启 GPU 设备的内核日志都有 `disp: port 0 released: scan address is already the firmware value 0x…`。要写回接管地址的一支仍没有上板记录（切片 `DSP-SCAN-PORT0:handback-wb` 走）；交还失败一支上过一次板（驱动包 30.26.1214.2325）：切片 `DSP-SCAN-PORT0:handback-fail` 判 `FAIL`，注入装上了（`restart-on-klog.txt` 有 `start device: HandbackFailAt 1 armed`）却没有生效——第一个口当时没有接收端（`hpd bit16 0`，`stop+release: … port 0 connected 1 active 0`），停设备时 VP2 待机，交回在 `released while not scanning` 那一支就返回，写回一步没执行。切片因此改成先点亮第一个口再重启设备，并加了一条"注入装上却没被用掉"的判据（见[停机交回的失败注入](#停机交回的失败注入)）。
