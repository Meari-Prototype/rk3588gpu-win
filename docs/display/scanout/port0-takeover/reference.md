# 第一个口接管的参考

本文件写注册表开关、上报给系统的数目与日志行。

## 注册表开关

服务键 `Parameters`，类型 `REG_DWORD`。`GpuDisplay` 只在 DriverEntry 读一次，StartDevice 用 DriverEntry 记下的值；
`Vop2Irq` 只在 StartDevice 读。`HandbackFailAt` 由 StartDevice 开头的 `GpuReadHandbackFailAt` 读一次（与 `StartFailAt` 相邻）。

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `GpuDisplay` | 0 / 1 | 1 | DriverEntry 读一次。它决定挂不挂显示 DDI，也决定 StartDevice 建不建上下文、接不接管第一个口 |
| `Vop2Irq` | 0 / 1 | 0 | StartDevice 读一次；只置它时不访问第一个口的寄存器，也不报源 |
| `HandbackFailAt` | 0 / 1 / 2 | 0 | 只供测试的注入：StartDevice 读一次，作用在下一次停设备的交回上。1 = 写回一步判没读回确认、报告回滚确认；2 = 同一处判没确认、报告回滚也没确认。只在交回走到写回这一步时生效：第一个口在停设备时不出帧（VP2 待机、PHY0 没有像素时钟、关输出）时交回连写回都不做，另写一行 `W disp: port 0 release: fault injection HandbackFailAt … not used: port 0 is not scanning`。上一次开机留下的值在每次开机的第一次 StartDevice 按 0 处理（写一行 `W start device: HandbackFailAt … left over from the previous boot`），并把这台机器的这一次开机记进持久状态键 `HandbackFailAtBoot`；同一次开机内再写值并重启 GPU 设备照常注入 |

- 两个都为 0 时不建上下文，所有显示挂钩直接返回。
- 没有 `Parameters\GpuDisplay` 时按 1 走（长期 GPU 显示）；写 0 仍关掉显示功能，供排查用。其它显示开关的缺省值在
  `driver/dispout.h`。

### 只管一次开机的启动标记

本次开机的 `SystemStartOptions` 含 `RKGPUDISPLAY` 一词时，驱动按 `GpuDisplay` = 1 走，只管这一次开机。

- 位置：`HKLM\SYSTEM\CurrentControlSet\Control\SystemStartOptions`。按词匹配，不分大小写，词首可带一个 `/`。
- 没有这个标记时，读 `Parameters\GpuDisplay`；没有该值时按 1 走。
- 驱动不在开机时删注册表开关。DriverEntry 在 smss 之前运行，此时 `ZwFlushKey` 返回 `0xC000014D`
  （`STATUS_REGISTRY_IO_FAILED`），删除不能写盘。开发板实测如此。
- 标记由启动管理器的一次性启动项带进来：`loadoptions RKGPUDISPLAY`，再设 `bootsequence`。启动管理器用过一次就清掉
  `bootsequence`，下次开机不再带标记。开发板实测：开过一次机之后 `bootsequence` 为 `none`。
- `GpuDisplay` = 0 只作排查用，不切回旧显示路径。

## 上报给系统的数目

| 项目 | 条件 | 值 |
|---|---|---|
| 显示源数 | `GpuDisplay` = 1 且接管读到可用的扫描地址 | 1 |
| 显示源数 | 没接管、接管失败、`GpuDisplay` = 0 | 0 |
| 子设备数 | 端口表含第一个口 | 1（UID 0） |

子设备的类型与连接状态见[子设备与连接状态](../../topology/child-devices/README.md)。

## 日志行

前缀 `disp:` 与 `disp.vop2:`，级别 `I` / `W` / `E`。

| 行 | 级别 | 含义 |
|---|---|---|
| `disp: GpuDisplay 1 from the boot option RKGPUDISPLAY in SystemStartOptions (this boot only; Parameters\GpuDisplay 0)` | I | 本次开机带启动标记，按 `GpuDisplay` = 1 走 |
| `disp: GpuDisplay 1 from Parameters\GpuDisplay (persistent switch; no RKGPUDISPLAY boot option)` | I | 没有启动标记，用的是长期开关；注册表写 0 时同一行写 `GpuDisplay 0` |
| `disp: GpuDisplay 1 by default (no Parameters\GpuDisplay; write 0 for the render-only path)` | I | 注册表没有这个值，按缺省 1 走 |
| `disp: SystemStartOptions not readable (0x…): the RKGPUDISPLAY boot option was not checked` | W | 读不到启动参数，只看长期开关 |
| `disp: cannot allocate the display context` | W | 上下文分配失败，显示功能关闭 |
| `disp: cannot map VOP2 at …` | W | VOP2 主窗映射失败，显示功能关闭 |
| `disp: context created: GpuDisplay … VOP2 mapped at …` | I | 上下文已建、主窗已映射 |
| `disp: vp2 timing: …` | I | 读到的四个时序寄存器与 `DSP_CTRL`，只读 |
| `disp: port 0 taken over: <the acquire receipt\|the per-boot record\|the esmart2 readback> 0x…` | I | 接管成功，地址记为交还目标；后面带 standby 位 |
| `disp: port 0 takeover skipped: …` | W | 读到的地址不可用，不接管、不报源 |
| `disp: port 0 takeover scan state: vp2 is scanning out\|is NOT scanning out (<依据>; dsp_ctrl 0x…, phy0 <结论>, cfg_done probe not needed\|cleared\|TIMEOUT, polls N M ms, cfg_done 0x…)` | I | 接管时 VP2 是否出帧的判定与依据：待机位、PHY0 快照结论；PHY0 没读全且不带待机位时只发一次 VP2 的 `CFG_DONE` 等它自清，`cleared` 判出帧，`TIMEOUT` 判不出帧 |
| `disp: port 0 desktop window N at the takeover (<vp2 is not scanning out\|closed before paging …>): <the record moved to cluster2 …\|the record stays on esmart2 (…), esmart2 is closed\|… esmart2 is left as the firmware set it and vp2 does not scan it out>; …` | I | 接管走只移记录一路的结果，按搬没搬成写；没搬成的原因在前一行 W（`DeskCluster` bit0 为 0 时没有 W） |
| `disp: port 0 released: … (no write)` | I | 交还时地址已等于交还目标，只读不写 |
| `disp: port 0 released: wrote back …` | I | 交还成功，已等 40 ms |
| `disp: port 0 release FAILED: … reboot required` | E | 回写没确认，光圈页表与池故意不释放 |
| `start device: HandbackFailAt … armed (fault injection: the hand back of the first port reports its write back as not confirmed…; nothing is written)` | W | 测试注入装上（`Parameters\HandbackFailAt`），这一次加载之后的停设备按写回没确认处理。紧接下一行的 `left over from the previous boot: ignored` 是上一次开机留下的值按 0 处理，那一次不注入 |
| `disp: port 0 release: fault injection HandbackFailAt N: the write back of 0x… is reported as not confirmed, rollback confirmed\|NOT confirmed (nothing was written, the port keeps scanning 0x…)` | W | 注入生效：写回一步一笔没写、读回保持当前地址，紧跟 `port 0 release FAILED` 的 E 行；屏幕停在最后一幅画面上 |
| `disp: port 0 release: fault injection HandbackFailAt N not used: port 0 is not scanning, so this stop never reaches the write back step (nothing was injected)` | W | 注入装上了但这一次停设备用不上：端口 0 不出帧，交回在 `released while not scanning` 那一支就返回，写回一步不执行。上一行 `released while not scanning` 带着三项读数（目标 0 撤出拓扑、VP2 待机、关输出）；行为与没有注入时完全相同 |
| `disp: context destroyed` | I | 上下文与全部映射已释放 |
| `disp.vop2: switch port 0 -> 0x… confirmed` | I | 慢路径换地址读回一致；`TIMEOUT` 时级别 W |
| `disp.vop2: port 0 desktop switch -> cluster2 (takeover): esmart2 mst 0x… act_info 0x… vir 0x… (window WxH pitch P), 13 writes: cluster2 @0x1400 opens with the same geometry and address, esmart2 @0x1c10 win_en -> 0, one cfg_done` | I | `DeskCluster` bit0 = 1 且前提四条都满足时，接管之后开始换桌面窗口；后面每笔写一行（与图层绑定同一格式） |
| `disp.vop2: port 0 desktop moved to cluster2 (takeover): cfg_done confirmed (polls N M ms), readback matches (11 cluster item(s), esmart2 win_en 0); flips and the irq readback use mst 0x1410 from the next frame` | I | 换窗成功：提交确认且读回一致，"当前桌面窗口"的记录已改成 CLUSTER2 |
| `disp.vop2: port 0 desktop switch skipped (takeover): <原因>; the desktop stays on esmart2` | W | 开关 bit0 设了但前提不满足（没接管、VP2 待机、没快照、快照缺 Cluster 项、记录不是 ESMART2）或 ESMART2 的地址与几何读不出、写表拒绝、ESMART2 的 REGION0_CTRL 没进快照 |
| `disp.vop2: port 0 desktop switch to cluster2 FAILED\|TIMEOUT (takeover): …` | W | 读回比对不符或提交没确认；紧跟 `desktop rollback` 的逐笔行，桌面留在 ESMART2，记录不动 |
| `disp.vop2: port 0 desktop switch back -> esmart2 (stop\|handover): cluster2 mst 0x…, 4 writes: esmart2 @0x1c14 opens with the live address, cluster2 @0x1400 closes, one cfg_done` | I | 停止设备（整组写回与交回固件之前）把桌面换回 ESMART2；已在 ESMART2 时是空操作、没有这几行。Cluster2 的电源域关着时（停设备开电超时之后）是 `firmware fb 0x…, <n> writes: … cluster2 @0x1400 is left as it is (its power domain is off, it does not scan)`：Cluster2 的块不读不写，只开 ESMART2 |
| `disp.vop2: port 0 desktop moved back to esmart2 (stop): cfg_done confirmed …` | I | 换返回成功；`NOT confirmed` 时级别 W，记录照样移回 ESMART2（'W' 行带读回值），随后的写回与交回按 ESMART2 走 |
| `disp.vop2: base write rejected (#N): …` | W | 参数不合格、一笔都没写；前 8 次逐条，之后每 256 次一条 |
| `disp.vidpn: commit: port 0 scan address 0x… -> 0x… (firmware framebuffer) confirmed: target 0 left the topology (source N -> none); port 0 mode WxH pitch P (firmware\|applied by the port 0 mode change) fits the framebuffer WxH pitch P; mst and cfg_done only, timing unchanged` | I | 目标 0 离开拓扑，第一个口换到固件帧缓冲并读回确认；前面紧跟一行 `disp.vop2: switch port 0 -> 0x… confirmed`。括注在换模式成功过（已有生效模式且 PHY0 写过）时是 `applied by the port 0 mode change`；其余情况是 `firmware`，包括第一次提交只记录了固件时序 |
| `disp.vidpn: commit: port 0 scan address is already the firmware framebuffer 0x… (no write): target 0 left the topology (source N -> none)` | I | 目标 0 离开拓扑，第一个口本来就在扫描固件帧缓冲（目标 0 进来后没有翻过页） |
| `disp.vidpn: commit: target 0 still has no source; port 0 scan address 0x… (the firmware framebuffer\|NOT the firmware framebuffer), not written` | I | 目标 0 这次提交前后都没有源，只读端口 0 记下当前地址 |
| `disp.vidpn: commit: port 0 scan address kept at 0x…, not switched to the firmware framebuffer 0x…: target 0 left the topology (source N -> none) but <原因>`，能不能换判断不过时末尾另有 `(window WxH pitch P = N bytes[ (not known)]; framebuffer WxH pitch P = N bytes; applied WxH pitch P, record R)` | W | 目标 0 离开拓扑但不换。不带括号时原因是没接管、复制还开着。带括号时原因是窗口比固件帧缓冲长（`the port 0 window is longer than the firmware framebuffer (pitch x height)`）或缓冲几何未知；窗口不知道时按已生效的模式判断，原因还可能是已生效的宽或高大于缓冲、行距不等于缓冲。括号里是端口 0 的窗口（`Port0Win`，不知道时全 0 并注 `not known`）与长度、固件帧缓冲的几何与长度、已生效模式的记录 |
| `disp.vidpn: commit: port 0 scan address 0x… -> 0x… (firmware framebuffer) FAILED (status 0x…), rollback confirmed\|NOT confirmed: …` | W | 换地址没读回确认；不置 `Dev->Leaked` |

- 中断与垂直同步的日志归[垂直同步中断](../vsync/README.md)，每帧翻页的日志归[翻页](../flip/README.md)。
- 本模块没有自己的计数器。接管结果的查询经诊断 Escape，见[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)。
