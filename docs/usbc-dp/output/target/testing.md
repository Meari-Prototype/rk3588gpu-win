# 显示目标接入的测试

本文件写显示目标接入模块的单元测试与开发板测试。目标 2 的硬件事实见 [platform.md](platform.md)，设计见 [design.md](design.md)，日志行与开关见 [reference.md](reference.md)。

## 单元测试

主机单测在 `test/disp/test_link.c`、`test/disp/test_irq.c`、`test/disp/test_vop.c`（`hosttest_disp`）、`test/hosttest_dp.c` 与 `test/disp/mpo_pool.c`（`hosttest_mpo`），与驱动共用纯函数所在的头文件，在电脑上以 MSVC x64 用户态编译运行。输入除设想的取值外，还包括开发板实测的资源表、连接器快照、两个 HDMI 口的掩码组合与三份真实 EDID。DP 控制器一侧的单元测试见[DP 控制器与链路训练的测试](../controller/testing.md)。

| 组 | 测试程序与节 | 项数 | 覆盖 |
|---|---|---|---|
| `DPA-OUT-CTRL-RES` | `run-disp` 的 `DPA-OUT-CTRL-RES dp0 window` | 9 | DP0 窗口按基址识别。输入为开发板现有的 17 块内存加 20 路中断、加上 `0xFDE50000`/`0x4000`、长度 `0x1000`、基址 `0xFDE60000` 与空表；六块显示窗口的地址与长度不因 DP0 的窗口改变 |
| `DPA-OUT-TGT-MODE` | `run-dp` 的 `DPA-OUT-TGT-MODE timing` | 11 | DP 时序的核对：四个标准时序、隔行、行前肩为奇数、行同步与行后肩的边界、4096×2304 的上限与像素时钟为 0 |
| 同上 | `run-disp` 的 `DPA-OUT-TGT-MODE dp modes` | 92 | V0PLL 选频的 11 个频点与不可得的两档；带宽判据的 4 行时序 × 8 种通道与速率；时序的六条原因与三条边界；EDID 模式换成 DP 时序；三份开发板实测 EDID 的建表与去重；DPCD 上限取较小值；`Max` 截断与空指针；EDID 1.4 声明 6 位色深的显示器（位深上限不低于 8 位，与 8 位面板报同一张表、一条也不因线路格式被丢） |
| `DPA-OUT-TGT-HPD` | `run-disp` 的 `DPA-OUT-TGT-HPD dp events`、`dp link watch due` 与 `dp reconnect retry` | 88 | 两次连接器快照的比较（接上、断开、通道数变化、IRQ_HPD、序号回绕与判定次序；`HpdSeq` 单独变化不产生边沿事件，但前后都接着时判隐藏短拔插）与引脚分配的 12 个 SDK 取值；链路守护的触发（训练通过后每 1 s、IRQ_HPD 立即、未训练时只看序号）；快照不变但驱动连接态为 0 时按 1、2、4、8 秒退避重连，4 次用完停止，真实断开或 `HpdSeq` 暴露的短拔插、初次接上成功与恢复到 `DpAppliedValid` 重置预算 |
| `DPA-OUT-TGT-SET` | `run-disp` 的 `DPA-OUT-TGT-SET v0pll writes` 与 `dp vp0 and interface bits` | 100 | V0PLL 与 `dclk_vop0` 的十笔写入、与当前相同时不重写；VP0 的接口位、时序、两笔 `CFG_DONE` 提交、读回核对与失败收尾 |
| `DSP-TOP-CHILD` 的加项 | `run-disp` 的 `DSP-TOP-CHILD child` | 13（该节共 28） | 子设备 UID 2 只在 `PortMask` 含 bit2 时出现，顺序与表尾为空；源数按 bit2 报 3；目标 2 不按物理口定长 |
| `hosttest_mpo` 的 `DSP-MPO-POOL` | `run-disp` 的 `DSP-MPO-POOL slots` 与 `DSP-MPO-POOL apply` | 30 | 目标 2 报出来时的混合槽划分（VP0 槽 0、VP1 槽 1～3、VP2 槽 4～7）、第二个口在新槽区间下的池与层序、两笔立即生效的写法与读回超时 |
| `DPA-OUT-TGT-BOOT` 的加项 | `run-disp` 的 `DPA-OUT-TGT-BOOT firmware dp0 interface bit` | 9 | 开机清固件留下的 DP0 接口位，VP0 的接口字段与两个 HDMI 口不受影响 |
| `DPA-OUT-TGT` | `run-disp` 的 `DPA-OUT-TGT dp afbc` | 8 | 目标 2 的 CLUSTER0 桌面按 AFBC 扫描时的窗口集、翻页核对与复制到目标 2 的 1:1 尺寸判据 |
| `DPA-OUT-TGT` | `run-disp` 的 `DPA-OUT-TGT port 1 check` | 13 | 第二个口的关键状态快照的前后比较：两份相同的快照零变化（输入取开发板实测的 `clksel_con111` 0x00000303、`clksel_con112` 0x00001401、`dsp_if_en` 0x00040021、VP1 `dsp_ctrl` 0x0001000f、`bg_mix_ctrl` 0x2e000000、`pre_scan_htiming` 0x03ed002c、`ovl_port_sel` 0xa5a47730、`ovl_layer_sel` 0x74563120、`cmu_status` 0x00000255、`phy1_grf` 0x0000000e）；只改 `clksel_con112` 的 bit10:9 报一项、正文的名字与前后值；只改 DP0 自己的 `dsp_if_en` 字段不算变化、改第二个口的使能位要报；`ovl_layer_sel` 只比第二个口的槽（改槽 2 报、改槽 5 不报）；port mux、两个复位位与 PHY 状态按项的次序各报一项；有一侧没读到的项不比较、括号里写个数 |
| `DPA-OUT-TGT` 开关范围 | `run-disp` 的 `DPA-OUT-TGT dp0 source and target range` | 16 | `DpPort` 为 0 与 1 时 `RkgDispCalcSourceRange` 对开发板实测 `D3DDDI_ID_ALL`（`4294967293`）及各单源、特殊标识值的区间计算；`0xC01E0304` 判失败与 `0xC01E0339` 判关源的区分；复制提交输入源重建与复制枚举目标集合（`0x3` 与 `0x7`） |
| `DSP-MPO-POOL` 的加项 | `run-disp` 的 `DSP-MPO-POOL target 2 topology` | 15 | 目标 2 在不在已提交拓扑的三个判据（开关 `DpPort`、`PortMask` 的 bit2、`Tgt[2].Feed`）：开发板实测的两组位图（`DpPort` 为 0 时 `0x3`、缺省时 `0x7`）、复制（源 0 接目标 0 与 2）、源 2 单独驱动、开发板实测的扩展拓扑（目标 2 由源 1 供像素）、拔出后 `0xc01e0339` 的关源，空指针与四句英文名；`NoTopology` 两个方向的两笔（开发板实测 `0x74563120` / `0xA5A47730` 与由状态 A 算出的 `0x74563102` / `0xA5A57738`）；两个方向上第二个口的池（三个平面：桌面 CLUSTER1 槽 2、层 1 CLUSTER0 槽 1、层 2 ESMART0 槽 0；目标 2 在拓扑时两个平面加 `NO_OVER2`）与第一个口的三平面不变 |
| 复制与目标 2 叠加核对 | `run-disp` 的 `DSP-MPO-CHECK path map` | 37（该节共 59） | 复制掩码 `0x3`、`0x5`、`0x6`、`0x7` 多平面拒绝与单平面放行（原因名 `clone` 及目标号列表），`0x0`、`0x1`、`0x2`、`0x4` 与越界掩码边界；源 0、1、2 单独接目标 2（`0x4`）时无 HDMI 叠加池、多平面与非 0 层拒绝、CLUSTER0 单平面整幅 1:1 核对 |

运行显示一侧的单元测试：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`；`hosttest_disp: 6117 ok, 0 FAIL`；`hosttest_mpo: 1338 ok, 0 FAIL`；最后一行 `SELFTEST-DISP: PASS`。

运行 DP 一侧的单元测试：

```
pwsh -NoProfile -File test\run-dp.ps1
```

结果：`compile: ok (0 warnings)`；`hosttest_dp: 331 ok, 0 FAIL`；最后一行 `SELFTEST-DP: PASS`。

## 开发板测试

1. 验证 `DpPort` 为 0 时的双 HDMI 兼容性：两个 HDMI 口接显示器为复制模式，写入 `Parameters\DpPort = 0`（`REG_DWORD`）并重启 GPU 设备，确认内核日志中 `path count failed` 为 0 行、复制枚举日志不含 `target 2`、`display-topo.ps1 -Mode query` 返回 `dbTopology=CLONE paths=2` 且两个目标均为 1920×1080、Linkr 截图正常、内核 `E` 行为 0；随后删除 `DpPort` 并再次重启 GPU 设备，确认查询与截图保持一致。
2. USB-C 连接器驱动装好、接上 DP 显示器后，按下列次序确认目标 2 点亮日志行，完整行与含义见 [reference.md 的日志行](reference.md#日志行)：
   1. 确认有 `disp.dp: power-on ok`：DP0 的电源域、时钟与控制器基本设置完成。
   2. 确认有 `disp.dp: dpcd rev`：AUX 通道可用，能力区已读到。
   3. 确认有 `disp.dp: edid read`：EDID 已读完，写出缓存的字节数。
   4. 确认有 `disp.vidpn: target 2 mode list`：目标 2 的模式表非空。
   5. 确认有 `disp.dp: link trained`：链路训练通过。
   6. 确认有 `disp.dp: video on`：视频流已打开，显示器出画面。
3. DP 显示器经 USB-C 出图后，验证源连接目标 2 时的叠加层拒绝与复制尺寸约束：
   1. 当源同时连接目标 2 与其他目标（复制掩码 `0x5`、`0x6` 或 `0x7`）时，运行 `d3d11probe -mpo`，确认 `SupportsOverlays=0`，核对拒绝行写 `field clone targets (bit mask)` 与 `clone: targets 0 and 2`（或 `targets 1 and 2`、`targets 0, 1 and 2`），同一组合仅首次输出日志，各输出画面由 `dwm` 统一合成。
   2. 当源单独连接目标 2（源 2 或目标掩码 `0x4` 的源 0、1）时，确认单平面层 0 整幅 1:1 正常扫描，多于 1 个平面或非 0 层号按 `target 2 (displayport) has no overlay plane` 拒绝。
   3. 当复制源模式尺寸与目标 2 已点亮的模式有效区不同时，确认内核日志在首次及每 1024 次输出 `copied to target 2 ... cluster0 not written: the source size ... differs from the target 2 mode ...`。
4. 缺省配置（注册表里没有 `SetTimings` 与 `DpPort`）下接上 DP 显示器：系统经时序设置入口提交含目标 2 的拓扑，逐条判据见[时序提交新接口的测试](../../../display/topology/set-timings/testing.md#开发板测试)的第 6 条；随后第 2 条的六行都出现，DP 显示器出桌面（目视确认）。
5. 点亮之后拔出一次、再插回一次（不翻转插头）：
   1. 拔出时目标 2 的收尾在 `vp0 standby` 之前关掉 CLUSTER0（关窗读回 `win_en 0`）。
   2. 插回后重新点亮，从重新点亮到停机交回之间没有 `vopmmu: grp0 fault`，`gpudiag` 的 `vopmmu` 故障计数不增加。
   3. 拔插全程第二个 HDMI 口的 Linkr 截图保持桌面；DP 显示器回到桌面（目视确认）。
   4. 停机交回时没有 `grp0 active fault … cleared by force reset`。
6. 切片 `DPA-OUT-TGT:linkr-keep`（`board-checks.psd1`，判据由 `tools\ci\board-run.ps1` 执行）：目标 2 出图、换模式与
   显示器关开的全程里第二个口保持画面。接法与插拔次数与发现问题的那一场相同，测试者只插拔三次：
   1. 开始前 Pixio 接第一个 HDMI 口、Linkr 接第二个 HDMI 口、USB-C 不接。
   2. 测试者拔下第一个 HDMI 口上 Pixio 的线（步骤 `hdmi0-off`），再把 Pixio 改接开发板的 USB-C（步骤 `dp-plug`）。
   3. 测试者把 USB-C 拔下、翻转后插回（步骤 `dp-flip`）。此后全部自动：设成第二个口加 DP 的扩展桌面、DP 换
      到接收端的首选模式、换回它下面最大的一个模式、显示器关开一次、再换首选、再换回，每步之后 Linkr 截一张图。
   4. 测试者拔下 USB-C，把 Pixio 接回第一个 HDMI 口（步骤 `restore`）。
   - 判读：每次换模式与关输出都有 `disp.dp: port 1 check (` 行，且没有任何 `W disp.dp: port 1 check`（第二个口在用的字段
     一项都没被改，各项见 [reference.md 的"port 1 check 一行"](reference.md#port%201%20check%20一行)）；两个口没有
     `disp.mode: port 1 mode change`、`set timings: power: target 1 active` 与 `disp.hpd: hdmi1 status change`（显示器
     关开那一步本来就关停再点亮，不核）；DP 两次都点亮接收端模式表给出的首选模式（判据从 `dp-native` 的
     `DP-NATIVE <宽>x<高>@<刷新率>` 读宽高，本机实测为 `disp.dp: target 2 mode set: 3840x2160`），两次换回它下面
     最大的一个模式（`dp-alt` 的 `DP-ALT` 行，本机实测 `1920x1080`）。
   - 模式不写死：切片先由步骤 `dp-native`、`dp-alt` 各运行一次 `display-mode.ps1 -ListModes`（输出契约见
     [板上的脚本 › `-ListModes`](../../../testing/helpers/board-scripts/README.md)，每项一行 `MODE <宽>x<高>[i]@<刷新率>`，
     其后 `MODES count=<n> display=<设备名>` 与 `RESULT` 一行），逐个列 `DISPLAY1`～`DISPLAY16` 的模式表，取
     "最大像素面积最大"的那台当作 USB-C 的 DP 接收端（本场先拔下第一个口的 Pixio，桌面上只剩 Linkr（最高
     1920×1080）与 DP 接收端）；首选模式取该台面积最大的模式（同面积取刷新率最高的），备选模式取面积小于首选
     的最大一个。两行 `DP-NATIVE`、`DP-ALT` 由判据按 `ForEach` 读入，换模式的参数串由 `Capture` 交给后续步骤。
   - Linkr 有没有画面看 Linkr 截图判，不靠人看屏幕。Linkr 固件已升到 1.7，截图仍黑而新日志全为
     `unchanged` 时，先在 Linkr 一侧核对（换线、换口、固件），再定是否算驱动的问题。

7. 目标 2 进出已提交拓扑（第二个口的 AFBC 叠加窗口由 `DSP-MPO-POOL` 的 CLUSTER0 提供）：不插拔，用 `tools\board\display-topo.ps1` 改拓扑，全程没有 TDR、没有蓝屏，Linkr 截图是桌面。
   1. `display-topo.ps1 extend -Targets 0,1,2`：目标 2 进入之前日志有搬口一行（给 VP0，读回等于目标值）；`gpudiag.ps1 vop2` 是 `OVL_LAYER_SEL 0x604 = 0x74563120, OVL_PORT_SEL 0x608 = 0xA5A47730`、`port VP0 mux 0 slots 0..0`；第二个口的池两个平面、第一层叠加 `ESMART0`；DP 显示器显示扩展桌面（目视确认）。
   2. 在第二个口运行 `d3d11probe -dflip`：探针 `RESULT` 的 `fail=0`；内核日志有 `an afbc plane needs a cluster window`（目标 2 在拓扑时的预期拒绝，AFBC 应用缓冲由 dwm 合成），画面正常。
   3. `display-topo.ps1 extend -Targets 0,1`：日志有搬口一行（还给第二个口）；两笔回到 `0x74563102`、`0xA5A57738`；第二个口的池三个平面；再运行一次 `-dflip`，第 2、3 段的 `overlay` 计数不少于 1。
   4. 前提是 DP 显示器接在 USB-C 口并能出图（[点亮日志行](#开发板测试)的第 2 条与[时序提交新接口的测试](../../../display/topology/set-timings/testing.md#开发板测试)的第 6 条通过）；不满足时记"等 DP 出图"，不算不满足。

## 验证记录

USB-C 口不接显示器时的记录、接 Pixio PX27U Wave（USB-C 直连与 USB-C 转 HDMI 线）的记录见下表。上一节第 1～7 条均已有上板记录（其中第 3 条的尺寸不匹配拒写未额外构造异尺寸复制源）。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | 30.0.1122.648 | 两个 HDMI 口复制模式、USB-C 口不接，`DpPort` = 0 并重启 GPU 设备后的提交：满足。`path count failed` 0 行，提交失败行 0 行；源 2 为 `handled as source off`（`path count status 0xc01e0339`） |
| 2026-11-22 | 30.0.1122.648 | `DpPort` = 0 时的拓扑查询：满足。`display-topo.ps1 -Mode query` 为 `dbTopology=CLONE paths=2`，两个目标 1920×1080，没有 `ERROR` 行 |
| 2026-11-22 | 30.0.1122.648 | 删去 `DpPort` 再重启 GPU 设备：满足。查询与 `DpPort` = 0 时逐行相同；三次 Linkr 截图正常；内核 E 行 0 |
| 2026-11-22 | 30.0.1122.648 | `DpPort` = 1（缺省）的开机日志：满足。`DpPort 1 (default): target 2 (displayport) and source 2 are reported …`，DP0 窗口行与分区行与 30.0.1121.2340 换 ACPI 表之后的开机逐行相同 |
| 2026-11-22 | 30.0.1122.648 | `DpPort` = 1 时的复制拓扑：满足。`dbTopology=CLONE paths=2`，两个目标 1920×1080；`rk target 2: not present in QDC_ALL_PATHS` |
| 2026-11-22 | 30.0.1122.648 | 源连接目标 2 时的叠加层拒绝与复制尺寸约束：未运行，等 DP 显示器能出图 |
| 2026-11-30 | 30.0.1130.2029 | 第 4 条（缺省配置点亮）：不满足。接上处置正常（`dpcd rev 0x12: max 4 x 540000`、`edid read: 384 bytes`、`target 2 mode list: 12 mode(s) from edid … reported 10 after dedup`、`child 2 is reported connected`），系统三次设置时序都被拒（`path 1 target 2 port 2 field target value 0x2 -> target: request rejected`，`-> status 0xc000000d`），没有 `link trained` 与 `video on` |
| 2026-11-30 | 30.0.1130.2029 | 第 2 条（点亮日志行）：在 `SetTimings` = 0（系统改走 `DxgkDdiCommitVidPn`）下满足，插头正反两个方向都通过。六行依次出现（`power-on ok`、`dpcd rev`、`edid read`、`target 2 mode list`、`link trained: 4 x 540000`、`video on: 1920x1080, clock 148500 kHz`）；拓扑 `dbTopology=EXTEND paths=2`，目标 2 `active=True source=1 … monitor="PX27U Wave"`；Linkr 截图正常，没有 `vopmmu` 故障。Pixio 有信号没有画面：三次点亮的提交都没有扫描地址（`scan address 0x0000000000000000`，`cluster0 linear window 0 write(s)`） |
| 2026-11-30 | 30.0.1130.2029 | 第 5 条（拔出再插回）：不满足，两个方向各一次。拔出时只写了 VP0 待机与接口位，没有 CLUSTER0 关窗；插回点亮约 6 ms 后 `W vopmmu: grp0 fault: 1 page fault(s) … last iova 0xa5756200 (read access), outside every mapped interval`；目视 Pixio 有信号没有画面，第二个 HDMI 口的 Linkr 截图全黑；停机交回时 `grp0 active fault (status 0x0000010b) cleared by force reset during handback after stall timed out`，随后 `E fw: Failed to boot MCU (status=enabled) within 1000 ms`。原因见 [design.md 的"收尾时 CLUSTER0 的状态"](design.md#收尾时%20CLUSTER0%20的状态) |
| 2026-12-09 | 30.0.1208.2355 | 第 6 条（切片 `DPA-OUT-TGT:linkr-keep`）：满足。同一包上早 15 分钟的一次运行在第二次换回首选模式时没有读到 `target=3840x2160@60`，判不满足；紧接着重跑满足，下一行也没有复现 |
| 2026-12-10 | 30.0.1209.2345 | 第 4、6 条满足，第 5 条的拔出与插回读数满足。缺省配置（`Parameters` 里没有 `SetTimings` 与 `DpPort`）：系统经时序设置入口提交含目标 2 的拓扑（`set timings: … path(s)`），五次 `link trained: 4 x 540000`，首选模式 `target 2 mode set: 3840x2160 clk 594000 khz as rgb 8 bit` 与备选模式各点亮两次；每次换模式与关输出都有 `port 1 check (`，没有 `W disp.dp: port 1 check`，Linkr 截图由切片核对。翻转插头再插回后重新点亮，拔出时有 `overlay CLUSTER0 disabled: … win_en 0 …, commit confirmed`，全程没有 `vopmmu: grp0 fault`。拔出后连接器寄存器、断开计数与解绑行的核对没有记录 |
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | 缺省配置、Pixio 经 USB-C 转 HDMI 线（`DPCD branch 1`）接 USB-C 且 Linkr 接第二个 HDMI 口，累计稳挂约 30 分钟：第 2、3、4、5、7 条全过（不含第 3 条异尺寸复制源与 Driver Verifier 关开）。点亮 6 行齐备（`power-on ok (cctl = 0x00000010)`、`dpcd rev 0x12: max 4 x 540000 ... branch 1, sink count 1`、`edid read: 384 bytes`、`target 2 mode list: 12 mode(s) ... reported 10 after dedup`、`link trained: 4 x 540000, cr 2 reads, eq 2 reads, status 77 77 81 00 55 55`、`video on: 3840x2160, clock 594000 kHz, 52.8 bytes per tu`），`set timings reject = 0`；持续点亮约 30 分钟 `vopmmu: grp0 fault = 0`、`watch: link lost = 0`、`aux failed = 0`、`klog E = 0`；4K60↔1080p60 换模式来回通过（`train ok 5, failed 0, retrain 0`）；`monitor-power.ps1 -Off`（15 s）→ `-On` 恢复 4K60、`vp0 stays in standby = 0`、`wait timed out = 0`。第 7 条搬口满足：目标 2 入拓扑时 `OVL_LAYER_SEL=0x74563120`、`OVL_PORT_SEL=0xA5A47730`、`port VP0 mux 0 slots 0..0`，第二个口缩为 2 平面 `ESMART0`，`d3d11probe -dflip` 命中 `an afbc plane needs a cluster window`；拔出后日志打出 `output off (sink present 0)`、`target 2 disconnected ... connected 1 -> 0`、`cluster0 moved (target 2 left the topology, to the second port): ovl_layer_sel 0x74563120 -> 0x74563102 ... ovl_port_sel 0xa5a47730 -> 0xa5a57738`，第二个口恢复 3 平面 `overlay CLUSTER0`，拔出增量 34,905 行 `klog E=0`、`vopmmu: grp0 fault=0`。第 3 条满足：目标 2 单连 `d3d11probe -mpo -display 2` 得 `SupportsOverlays=0, composed=1 overlay=0`；复制模式（`targets 1 and 2`）下 `d3d11probe -mpo` 得 `composed=1 overlay=0`，命中 `W disp.mpo: check source 0 rejected (Mpo 1): ... field clone targets (bit mask), value 6 (0x00000006); clone: targets 1 and 2 share this source` |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DPA-OUT-TGT:linkr-keep` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_dpconn.c`、`gpu-win:driver/dispout_dptgt.c`、`gpu-win:driver/dispout_dp.h`、`gpu-win:driver/dispout_core.c`、`gpu-win:driver/dispout_child.c`、`gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_calc.c` | — |
| `unit-dp` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |
| `unit-disp` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `linkr-keep` | 切片 | `DPA-OUT-TGT:linkr-keep` | — |

- `code` 取 [README.md](README.md)"代码位置"表里目标 2 的绑定、热插拔、换模式与点亮（`dispout_dpconn.c`、`dispout_dptgt.c`、`dispout_dp.h`），以及放着目标 2 主要判定的四个文件（启动与开关 `DpPort`、子设备、VidPn、纯函数）。`dispout.h`、`dispout_regs.h` 是显示各模块共用的公共头；表最后一行的 `dispout_hpd.c`、`dispout_flip.c`、`dispout_irq.c`、`dispout_mpo.c`、`dispout_cursor.c`、`dispout_color.c`、`dispout_post.c`、`qai.c` 只含目标 2 的分支与 `DpPort` 为 0 时的范围守卫；这些都不写进来。`dispout_dp.h` 也装着 DP 控制器等模块的代码，`dispout_core.c`、`dispout_child.c`、`dispout_vidpn.c`、`dispout_calc.c` 与两个 HDMI 口共用，那些模块改动时本模块的读数同样变旧。
- 判据文件的 `Paths` 写的是 `linkr-keep` 所判写入的路径，另含 `dispout_vop2.c`、`dispout_dp.c` 与 `dispout_regs.h`，改动它们时切片照样入选；它们归 VOP2 与 [DP 控制器](../controller/README.md)，不写进 `code`。
- `unit-dp` 运行 `hosttest_dp`，本模块是其中 `DPA-OUT-TGT-MODE timing` 一组；`unit-disp` 运行 `hosttest_disp` 与 `hosttest_mpo`，本模块是上面"单元测试"表里 `run-disp` 的各组。两个程序里别的组失败时对应的一项同样不通过。
- `linkr-keep` 带 `Attended`，需要操作者在场插拔：切片运行时拔下第一个 HDMI 口上的显示器线、改接到 USB-C、翻转 USB-C 再插回，最后拔下 USB-C 接回 HDMI 口（约 15 分钟），不进入无人值守批次。第二个口（Linkr）有没有画面通过截图判读。
