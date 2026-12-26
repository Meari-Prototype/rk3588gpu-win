# 显示单元测试：测试

- 文档号：`TST-HOST-DISP`。

本文件写 8 个测试程序怎样运行、看哪一行算通过、分组方式、覆盖哪些模块、怎样加一节。

## 主机单测

### 怎样运行

在电脑上运行，不访问开发板：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：控制台输出一行 `asan: on (default; -NoAsan turns it off)`，再依次输出 8 行 `compile: ok (0 warnings), <可执行文件路径>`、各节标题、各程序的小计与汇总，末行 `SELFTEST-DISP: PASS`，退出码 0。

不开 AddressSanitizer 时加 `-NoAsan`：这一行改为 `asan: off (-NoAsan)`，产物在 `test\out\disp\build-noasan\`，判定不变。只在排查 ASan 本身时用。

整套主机自测也包含这一步：

```
pwsh -NoProfile -File test\run.ps1
```

结果：末行 `SELFTEST: PASS`，其中一行是 `stage 1 display: hosttest_disp: …`。只运行这一组时加 `-Only disp`。

### 看哪一行算通过

| 检查 | 通过的样子 | 依据 |
|---|---|---|
| 编译 | 8 行 `compile: ok (0 warnings)`；出现任何 warning 或 error 就报错停止，不输出 `SELFTEST-DISP` 行，退出码非 0 | `test/run-disp.ps1` |
| `hosttest_disp` | `hosttest_disp: <数> ok, 0 FAIL, exit 0`，测试程序自己的末行是 `RESULT: PASS` | `test/run-disp.ps1`；`test/hosttest_disp.c` 的 `Section`、`Check` |
| 各节 | `=== summary` 下每节一行，形如 `DSP-SCAN-SLINE scanline   <数> passed, 0 failed` | 各程序的 `Section` |
| `edid_test` | `edid_test: <数> checks, 0 failures`；模糊行里 `0 violations` | `test/edid_test.c` 的 `main` |
| `hosttest_mpo`、`hosttest_ctm`、`hosttest_ddcci`、`hosttest_s3d`、`hosttest_hwfq`、`hosttest_vrr` | `<程序>: <数> ok, 0 FAIL, exit 0`，测试程序自己的末行是 `RESULT: PASS` | `test/run-disp.ps1`；各测试源文件 |
| 总结 | `SELFTEST-DISP: PASS`，退出码 0 | `test/run-disp.ps1` |

- 运行次序：`hosttest_disp`、`edid_test`、`hosttest_mpo`、`hosttest_ctm`、`hosttest_ddcci`、`hosttest_s3d`、`hosttest_hwfq`、`hosttest_vrr`。后 6 个程序各自运行完就判：退出码 0、失败条数 0、输出含 `RESULT: PASS`，任一条不成立即输出 `SELFTEST-DISP: FAIL` 并以 1 退出，后面的程序不再运行。`hosttest_disp`（同上三条）与 `edid_test`（退出码 0、小计以 `, 0 failures` 结尾）放在最后一起判。
- 缺省开 ASan：越界、释放后使用等内存错误由 ASan 写出报告，程序以非 0 退出，按上面的条件判失败；报告与程序输出写在同一个 `.txt` 里。
- 控制台不打印逐条 `ok`，只打印节标题、`FAIL` 行与汇总。各程序的完整逐条结果在 `test\out\disp\<程序>.txt`；`edid_test` 只输出失败行、模糊行与小计。

### 产物

`test\out\disp\` 下；`-NoAsan` 时 `build\` 换成 `build-noasan\`：

| 路径 | 内容 |
|---|---|
| `build\hosttest_disp.exe`、`edid_test.exe`、`hosttest_mpo.exe`、`hosttest_ctm.exe`、`hosttest_ddcci.exe`、`hosttest_s3d.exe`、`hosttest_hwfq.exe`、`hosttest_vrr.exe` | 8 个测试程序 |
| `build\cl.log`、`cl-edid.log`、`cl-mpo.log`、`cl-ctm.log`、`cl-ddcci.log`、`cl-s3d.log`、`cl-hwfq.log`、`cl-vrr.log` | 8 次编译的命令行、是否开 ASan、退出码与编译器输出 |
| `hosttest_disp.txt`、`hosttest_mpo.txt`、`hosttest_ctm.txt`、`hosttest_ddcci.txt`、`hosttest_s3d.txt`、`hosttest_hwfq.txt`、`hosttest_vrr.txt` | 逐条 `ok`/`FAIL`、节标题、各节小计、`RESULT` |
| `edid_test.txt` | 只记 `FAIL` 行与失败说明，另有模糊行与小计 |

### 分组方式

- 一个题材一节。测试函数开头调用 `Section("<节名>")`，组内每条 `Check` 输出一行 `ok` 或 `FAIL`。下一节开始时把上一节的小计写进汇总表。
- 全部节运行完输出 `=== summary`，一节一行，末行 `RESULT: PASS` 或 `RESULT: FAIL (n)`。退出码等于失败条数。
- 节名以被测模块的文档号开头（例如 `DSP-SCAN-SLINE scanline`、`DSP-SCAN-CURS cursor layer`、`DSP-MPO-POOL pool`、`DSP-TOP-ILACE timing`），按文档号即可到该模块的 `testing.md` 查测试结论；同一模块的几组按描述区分。`Section` 的前缀用来找节，`main` 的调用顺序不按它排；`hosttest_ddcci` 的 `DSP-MON-DDCCI` 各节与 `hosttest_disp` 的同名前缀无关。
- 各程序的汇总表容量：
  - `hosttest_disp` 256 行，`hosttest_mpo` 64 行，由各自源文件的 `HT_SUMMARY_ROWS` 定义；现有节数为 215 节、42 节。当这两个程序的节数超过容量时，多出的每一节各输出一条 `FAIL summary table full …: raise HT_SUMMARY_ROWS`，`RESULT` 为 `FAIL`，`run-disp.ps1` 输出 `SELFTEST-DISP: FAIL`。出现这条 `FAIL` 时，加大 `HT_SUMMARY_ROWS`。
  - `hosttest_ctm`、`hosttest_ddcci`、`hosttest_s3d`、`hosttest_hwfq`、`hosttest_vrr` 各 8 行，现有节数均不超过 8。这五个程序超出容量的节不进汇总表，逐条结果、失败条数与 `RESULT` 仍然计入。
- `hosttest_disp` 的源文件：`test/hosttest_disp.c` 只有检查骨架、跨节共用的辅助与 `main`；各节按子系统分在 `test/disp/test_*.c`，每份单独编成目标文件，只改一份时只重编这一份；改 `test/disp/hosttest_disp.h` 或它包含的驱动头时全部重编。`run-disp.ps1` 按文件名取 `test/disp/` 下全部 `test_*.c`。

| 源文件 | 子系统 |
|---|---|
| `test/disp/test_vop.c` | VOP2 基础与扫描输出：中断写字编码、子设备表、拓扑、模式表、换基址、扫描行、直接翻转、时序、蓝屏画面与目的地、锁相环、视频端口时序、旋转、图层与缩放、后级区域、快照、窗口行距、隔行模式 |
| `test/disp/test_path.c` | 路径与提交：第二个口的模式表与挑选、路径喂源、关源提交、换模式、克隆、停止设备次序、路径缩放与配对、有理刷新率、线速率、提交失败的回退与恢复、设定时序、目标次序 |
| `test/disp/test_port0.c` | 第一个口的接管与桌面：固件扫描输出、重锁、图层快照与挑选、固件适配、簇快照、桌面切换与图层、写回、关闭等待、VP 停止、关屏时读 EDID、重启时的 EDID 与克隆垂直同步 |
| `test/disp/test_hdmi.c` | 第一个口的 HDMI：PHY 写入序列、端口描述与访问白名单、DDC、模式表与 4K60、等待时序、控制器参数、EDID 表、HDCP 解码、音频包、ELD、ACR、音频回调、CMU 保护 |
| `test/disp/test_link.c` | 链路：链路计划与写入判定、接线表、SCDC 看护、宽限与失败等级、重连与 TDR 门、TDR 之后的桌面使能、HDMI 2.0 返工，以及 DP 口的模式、线格式、事件、链路看护、锁相环写入、设定模式、目标 2 收尾时关掉 CLUSTER0 的窗口与快照不变时的重连预算 |
| `test/disp/test_irq.c` | 中断、热插拔与资源：垂直同步目标、中断的初始化与重装、周期帧通知与中断镜像、热插拔的去抖与脉冲、测试开关、连接状态、资源窗口与视频中断资源、显示诊断、连接器变化队列 |
| `test/disp/test_flip.c` | 翻页与叠加：光圈翻页核对、多平面叠加、按口翻页、翻页目标、桌面簇、源可见性、立体翻页写表、AFBC 与缩放、恢复布局、桌面打开计划、翻页拒绝、按口的翻页计划、簇的桌面控制与调整大小 |
| `test/disp/test_cursor.c` | 硬件光标：图层绑定与写表、形状、位置裁剪、IOVA、写回之后的重绑、开关门、两个口、开关与光标的读 ID |
| `test/disp/test_color.c` | 色彩：深色、YUV 与 4:2:0 输出、线格式、伽马表与读回、伽马时序与斜坡、色彩变换、目标伽马、量化范围、内容类型、HDR10 与 DRM 信息帧、HDR 能力与元数据、色域覆盖、HDR 源模式 |
| `test/disp/test_power.c` | 电源、恢复与复位：上下电步骤与事件、恢复接管与模拟、扫描状态、停止与释放时保留、清理、第二个口待机、设定时序的电源、重试、端口 0 的断链、唤醒几何与上电失败、CMU 恢复、TDR 关扫描、引擎复位、显示控制器电源 |

### 覆盖哪些模块

`hosttest_disp` 与 `edid_test`：

| 模块 | 节 |
|---|---|
| [垂直同步中断](../../../display/scanout/vsync/testing.md) | `DSP-SCAN-VSYNC irq`、`DSP-SCAN-VSYNC vsync targets`、`DSP-SCAN-VSYNC irq init`、`DSP-SCAN-VSYNC rearm`、`DSP-SCAN-VSYNC mirror`、`DSP-SCAN-VSYNC setup` |
| [周期帧通知](../../../display/scanout/periodic-frame/testing.md) | `DSP-SCAN-PFN pfn mirror` |
| [子设备与连接状态](../../../display/topology/child-devices/testing.md) | `DSP-TOP-CHILD child` |
| [VidPn 与模式枚举](../../../display/topology/vidpn/testing.md) | `DSP-TOP-VIDPN topology`、`DSP-TOP-VIDPN modes`、`DSP-TOP-VIDPN port1 modes`、`DSP-TOP-VIDPN path feeds`、`DSP-TOP-VIDPN commit source off`、`DSP-TOP-VIDPN port1 pick`、`DSP-TOP-VIDPN path scale`、`DSP-TOP-VIDPN port1 bind scale`、`DSP-TOP-VIDPN port0 scale`、`DSP-TOP-VIDPN path pair`、`DSP-TOP-VIDPN refresh rational`、`DSP-TOP-VIDPN target order for source`、`DSP-TOP-VIDPN target refresh clash for source` |
| [模式设置](../../../display/topology/mode-set/testing.md) | `DSP-TOP-MODE port1 mode switch`、`DSP-TOP-MODE commit fail back`、`DSP-TOP-MODE commit fail switch`、`DSP-TOP-MODE commit fail recovery` |
| [时序提交新接口](../../../display/topology/set-timings/testing.md) | `DSP-TOP-STIM target content type`、`DSP-TOP-STIM set timing paths`、`DSP-TOP-STIM set timings output`、`DSP-TOP-STIM set timings kept fields`、`DSP-TOP-STIM default`、`DSP-MON set timings connection change id` |
| [复制模式](../../../display/hdmi/clone-mode/testing.md) | `DSP-HDMI-CLONE clone vidpn`、`DSP-HDMI-CLONE clone cofunc`、`DSP-HDMI-CLONE clone source bound` |
| [隔行输出](../../../display/topology/interlace/testing.md) | `DSP-TOP-ILACE`、`DSP-TOP-ILACE timing`、`DSP-TOP-ILACE vidpn`、`DSP-TOP-ILACE scanline` |
| [屏幕旋转](../../../display/topology/rotation/testing.md) | `DSP-TOP-ROT rotation`、`DSP-TOP-ROT path fields` |
| [视频端口与图层](../../../display/hdmi/vp-layers/testing.md) | `DSP-HDMI-VP vop2`、`DSP-HDMI-VP vp timing`、`DSP-HDMI-VP layer`、`DSP-HDMI-VP layer geom`、`DSP-HDMI-VP post region`、`DSP-HDMI-VP window pitch`、`DSP-HDMI-VP scaled writes`、`DSP-HDMI-VP scale factor`、`DSP-HDMI-VP scale plan`、`DSP-HDMI-VP scale support` |
| [HDMI PHY 与锁相环](../../../display/hdmi/phy-pll/testing.md) | `DSP-HDMI-PHY phy`、`DSP-HDMI-PHY pll`、`DSP-HDMI-PHY pll sdiv` |
| [HDMI 控制器](../../../display/hdmi/controller/testing.md) | `DSP-HDMI-CTRL port0 ctrl`、`DSP-HDMI-CTRL hdmi qp cmu guard` |
| [第一个口的模式切换](../../../display/hdmi/port0-mode-switch/testing.md) | `DSP-HDMI-P0SW snap`、`DSP-HDMI-P0SW port0`、`DSP-HDMI-P0SW port0 modes`、`DSP-HDMI-P0SW stop order`、`DSP-HDMI-P0SW port0 relock`、`DSP-HDMI-P0SW port0 layer snap`、`DSP-HDMI-P0SW port0 scan pick`、`DSP-HDMI-P0SW port0 fw fit`、`DSP-HDMI-P0SW port0 scdc watch`、`DSP-HDMI-P0SW port0 4k60`、`DSP-HDMI-P0SW port0 wait timing`、`DSP-HDMI-P0SW port0 write back`、`DSP-HDMI-P0SW port0 cluster snap`、`DSP-HDMI-P0SW port0 desk layer`、`DSP-HDMI-P0SW port0 edid table`、`DSP-HDMI-P0SW port0 1080p30 config`、`DSP-HDMI-P0SW port0 close wait`、`DSP-HDMI-P0SW port0 restore cmu` |
| [接管开机画面](../../../display/boot-bugcheck/boot-takeover/README.md) | `DSP-BOOT-TAKE timing`（模块文档列了被测函数，未列节名） |
| [蓝屏画面](../../../display/boot-bugcheck/bugcheck-screen/testing.md) | `DSP-BOOT-BUGC bugscreen`、`DSP-BOOT-BUGC blue screen buffer`、`DPA-OUT-TGT-BOOT bugcheck destinations`、`desk enable after tdr`、`desk enable after tdr, target 2`、`desk enable after tdr, blue screen` |
| [第一个口接管](../../../display/scanout/port0-takeover/testing.md) | `DSP-SCAN-PORT0 takeover`、`DSP-SCAN-PORT0 port0 fw scan`、`DSP-SCAN-PORT0 port0 desk switch`、`DSP-SCAN-PORT0 handback fail` |
| [翻页](../../../display/scanout/flip/testing.md) | `DSP-SCAN-FLIP flip`、`DSP-SCAN-FLIP directflip`、`DSP-SCAN-FLIP flip targets`、`DSP-SCAN-FLIP flip per port`、`DSP-SCAN-FLIP flip refuse`、`DSP-SCAN-FLIP resume layout`、`DSP-SCAN-FLIP port1 window description`、`DSP-SCAN-FLIP port0 flip plan`、`DSP-SCAN-FLIP port1 flip plan` |
| [扫描行](../../../display/scanout/scanline/testing.md) | `DSP-SCAN-SLINE scanline` |
| [多平面翻页](../../../display/mpo/plane-flip/testing.md) | `DSP-MPO-FLIP mpo`、`DSP-MPO-FLIP mpo3`、`DSP-MPO-FLIP mpo source 1` |
| [多平面完成上报](../../../display/mpo/plane-vsync/testing.md) | `DSP-MPO-VSYNC mpo flip done` |
| [Cluster 窗口与 AFBC](../../../display/mpo/cluster-afbc/testing.md) | `DSP-MPO-AFBC desk cluster`、`DSP-MPO-AFBC desk open plan`、`DSP-MPO-AFBC flip afbc`、`DSP-MPO-AFBC afbc scanout`、`afbc overlay scanout`、`DSP-MPO-AFBC cluster desktop ctrl1`、`DSP-MPO-AFBC cluster afbc vendor values`、`DSP-MPO-AFBC desktop resize` |
| [硬件光标](../../../display/scanout/cursor/testing.md) | `DSP-SCAN-CURS cursor layer`、`DSP-SCAN-CURS cursor shape`、`DSP-SCAN-CURS cursor place`、`DSP-SCAN-CURS cursor after restore`、`DSP-SCAN-CURS switches + cursor read ids`、`DSP-SCAN-CURS cursor gate`、`DSP-SCAN-CURS cursor two ports`、`DSP-SCAN-CURS cursor iova` |
| [热插拔](../../../display/monitors/hotplug/testing.md) | `DSP-MON-HPD hpd`、`DSP-MON-HPD hpd pulse`、`DSP-MON-HPD conn state`、`DSP-MON-HPD port0 hotplug`、`DSP-MON-HPD port 1 connect readiness`、`DSP-MON-HPD port0 edid while off`、`DSP-MON-HPD port0 vp halt`、`port0 edid no sink`、`scdc relink tdr gate` |
| [连接变化](../../../display/monitors/connector-change/testing.md) | `DSP-MON connector change queue` |
| [显示器电源](../../../display/monitors/monitor-power/testing.md) | `DSP-MON-MPWR power steps`、`DSP-MON-MPWR power events`、`DSP-MON-MPWR set timings power`、`DSP-MON-MPWR default`、`DSP-MON-MPWR resume retry`、`DSP-MON-MPWR retry thread`、`DSP-MON-MPWR color`、`DSP-MON-MPWR port 0 link off`、`DSP-MON-MPWR port 0 wake geometry`、`port 0 power-on fail`、`port 0 power-on fail disconnect`、`port 0 restart edid and clone vsync` |
| [EDID 读取与解析](../../../display/monitors/edid/testing.md) | `edid_test.c` 的全部用例 |
| [显示节点](../../../install/acpi/display-node/testing.md) 与 [合并显示](../../../install/acpi/merge-display/testing.md) | `INS-ACPI-DISP resource windows`、`INS-ACPI-DISP gamma window resource`；`INS-ACPI-DISP video irq resources` 只在显示节点 |
| [停机交回](../../../display/boot-bugcheck/stop-handback/testing.md) | `DSP-BOOT-HAND post stop+release keep`、`DSP-BOOT-HAND post cleanup`、`DSP-BOOT-HAND port 1 standby hold` |
| [恢复接管](../../../display/boot-bugcheck/resume-takeover/testing.md) | `DSP-BOOT-RESM resume takeover`、`DSP-BOOT-RESM resume simulation` |
| [Gamma 查表](../../../display/color/gamma-lut/testing.md) | `DSP-CLR-LUT gamma LUT`、`DSP-CLR-LUT gamma timing`、`DSP-CLR-LUT gamma DSP readback` |
| [Gamma 斜坡](../../../display/color/gamma-ramp/testing.md) | `DSP-CLR-RAMP gamma ramp`、`DSP-CLR-RAMP target gamma` |
| [色彩变换矩阵](../../../display/hdr/color-transform/testing.md) | `DSP-HDR-CTM ctm preset`、`DSP-HDR-CTM default` |
| [量化范围](../../../display/color/quant-range/testing.md) | `DSP-CLR-QUANT quant range` |
| [深色](../../../display/color/deep-color/testing.md) | `DSP-CLR-DEEP deep color`、`DSP-CLR-DEEP default` |
| [YCbCr 线路格式](../../../display/hdr/wire-format/testing.md) | `DSP-HDR-WIRE wire format`、`DSP-HDR-WIRE yuv output`、`DSP-HDR-WIRE yuv420 output`、`DSP-HDR-WIRE wire rate` |
| [HDR10 信令](../../../display/hdr/hdr10-signaling/testing.md) | `DSP-HDR-HDR10 hdr caps`、`DSP-HDR-HDR10 monitor link caps`、`DSP-HDR-HDR10 colorimetry overrides`、`DSP-HDR-HDR10 colorimetry overrides in board order`、`DSP-HDR-HDR10 hdr10 infoframe`、`DSP-HDR-HDR10 drm infoframe`、`DSP-HDR-HDR10 hdr metadata handoff`、`DSP-HDR-HDR10 hdr source mode`、`DSP-HDR-HDR10 hdr source mode per size`、`DSP-HDR-HDR10 default` |
| [HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/testing.md) | `DSP-HDMI-H20 ddc ictrl0`、`DSP-HDMI-H20 link plan`、`DSP-HDMI-H20 link write decision`、`DSP-HDMI-H20 port1/0 wiring tables`、`DSP-HDMI-H20 scdc watch step`、`DSP-HDMI-H20 hpd test switches`、`DSP-HDMI-H20 hdmi20 rework`、`DSP-HDMI-H20 scdc grace`、`DSP-HDMI-H20 scdc watch edid gate`、`DSP-HDMI-H20 scdc relink`、`DSP-HDMI-H20 scdc fail level`、`DSP-HDMI-H20 port 0 write-back link order` |
| [接收端 HDCP 能力探测](../../../display/protected/hdcp-sink-probe/testing.md) | `DSP-PROT-SINK hdcp sink decode` |
| [音频包与时钟再生](../../../display/audio/packets/testing.md) | `DSP-AUD-PKT audio pkt`、`DSP-AUD-PKT audio acr`、`DSP-AUD-PKT audio port 0 points` |
| [ELD 与插拔通知](../../../display/audio/eld/testing.md) | `DSP-AUD-ELD eld`、`DSP-AUD-ELD audio callback msg` |
| [显示目标接入](../../../usbc-dp/output/target/testing.md) | `DPA-OUT-TGT dp afbc`、`DPA-OUT-CTRL-RES dp0 window`、`DPA-OUT-TGT dp0 source and target range`、`DPA-OUT-TGT-MODE dp modes`、`DPA-OUT-TGT-HPD dp events`、`DPA-OUT-TGT-HPD dp link watch due`、`DPA-OUT-TGT-SET v0pll writes`、`DPA-OUT-TGT-SET dp vp0 and interface bits`、`DPA-OUT-TGT-BOOT firmware dp0 interface bit` |
| [显示引擎复位](../../../display/topology/display-reset/testing.md) | `DSP-TOP-RST plan`、`DSP-TOP-RST restore`、`DSP-TOP-RST words` |
| [显示控制器电源组件](../../../display/topology/display-power/testing.md) | `DSP-TOP-PWR`、`DSP-TOP-PWR refs`、`DSP-TOP-PWR ensure` |
| [光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/testing.md) | `vis close and vopmmu fault test`、`tdr scanout close` |
| [显示诊断接口](../../../kmd/diagnostics/display-diag/testing.md) | `KMD-DIAG-DDIAG` |

- 以 `DPA-OUT-HDR` 开头的三节（`DPA-OUT-HDR`、`DPA-OUT-HDR dp wire format`、`DPA-OUT-HDR vp0 wire`）与 `DSP-TOP-S3D flip writes` 由文档号指明被测模块，模块的 `testing.md` 没有写这几个节名。
- 下列节在模块文档里没有找到节名，覆盖的模块未确认：`D118 stereo source pairing`、`D154 flip aperture`、`D139 source visibility`、`D127 resume scan state`，以及 `test_color.c` 里核对各显示开关注册表取值种类（`RkgDispCalcSwitchValue`）的一节，它的节名所用的前缀不是已登记的文档号。

`hosttest_mpo`：

| 模块 | 节 |
|---|---|
| [图层池与槽位规划](../../../display/mpo/layer-pool/testing.md) | `DSP-MPO-POOL pool`、`DSP-MPO-POOL order`、`DSP-MPO-POOL enable`、`DSP-MPO-POOL slots`、`DSP-MPO-POOL apply` |
| [能力与配置核对](../../../display/mpo/caps-check/testing.md) | `DSP-MPO-CHECK caps`、`DSP-MPO-CHECK check`、`DSP-MPO-CHECK ports`、`DSP-MPO-CHECK ddi count`、`DSP-MPO-CHECK layers`、`DSP-MPO-CHECK defaults`、`DSP-MPO-CHECK path map` |
| [多平面翻页](../../../display/mpo/plane-flip/testing.md) | `DSP-MPO-FLIP win`、`DSP-MPO-FLIP flip`、`DSP-MPO-FLIP close`、`DSP-MPO-FLIP refuse`、`DSP-MPO-FLIP desk off`、`DSP-MPO-FLIP reset`、`DSP-MPO-FLIP raw kind`、`DSP-MPO-FLIP desk only`、`DSP-MPO-FLIP all planes off` |
| [多平面完成上报](../../../display/mpo/plane-vsync/testing.md) | `DSP-MPO-VSYNC vsync`、`DSP-MPO-VSYNC commit`、`DSP-MPO-VSYNC wait`、`DSP-MPO-VSYNC close id` |
| [Cluster 窗口与 AFBC](../../../display/mpo/cluster-afbc/testing.md) | `DSP-MPO-AFBC cluster`、`DSP-MPO-AFBC desk layer`、`DSP-MPO-AFBC cluster afbc`、`DSP-MPO-AFBC flip afbc overlay` |
| [合成后缩放](../../../display/mpo/post-composition/testing.md) | `DSP-MPO-PSCL post composition switch`、`DSP-MPO-PSCL post composition fold` |
| [YUV 平面](../../../display/mpo/yuv-planes/testing.md) | `DSP-MPO-YUV yuv format`、`DSP-MPO-YUV yuv csc`、`DSP-MPO-YUV yuv win`、`DSP-MPO-YUV assign`、`DSP-MPO-YUV yuv check`、`DSP-MPO-YUV yuv flip`、`DSP-MPO-YUV yuv board` |
| [叠加平面的滤波](../../../display/mpo/filter/testing.md) | `DSP-MPO-FILT scl filter`、`DSP-MPO-FILT scl flip chain`、`DSP-MPO-FILT flip stretch quality` |

另有 `DPA-OUT-HDR dp desk table` 一节，由文档号指明被测模块。

其余 5 个程序：

| 程序 | 节 | 模块 |
|---|---|---|
| `hosttest_ctm` | `DSP-HDR-CTM ctm check`～`DSP-HDR-CTM ctm port action` | [色彩变换矩阵](../../../display/hdr/color-transform/testing.md) |
| `hosttest_ddcci` | `DSP-MON-DDCCI target`～`DSP-MON-DDCCI bus clear` | [DDC/CI 与 I2C 接口](../../../display/monitors/ddc-ci/testing.md) |
| `hosttest_s3d` | `DSP-TOP-S3D HDMI VSDB`～`DSP-TOP-S3D stereo windows` | [立体 3D](../../../display/topology/stereo/testing.md) |
| `hosttest_hwfq` | `DSP-SCAN-HWFQ-CAP`、`DSP-SCAN-HWFQ-SUB`、`DSP-SCAN-HWFQ-EXEC`、`DSP-SCAN-HWFQ-LOG`、`DSP-SCAN-HWFQ-RPT`、`DSP-SCAN-HWFQ-CAN`、`tdr display order` | [硬件翻转队列](../../../display/scanout/hw-flip-queue/testing.md)；`tdr display order` 另见[热插拔](../../../display/monitors/hotplug/testing.md) |
| `hosttest_vrr` | `switch`、`DSP-SCAN-VRR-CAP`、`DSP-SCAN-VRR-ENG`、`DSP-SCAN-VRR-FLIP` | [可变刷新率](../../../display/scanout/vrr/testing.md) |
| `hosttest_vrr` | `DSP-SCAN-PDUR-CALC`、`DSP-SCAN-PDUR-KMD` | [呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/testing.md) |
| `hosttest_vrr` | `DSP-SCAN-PFN-LINE`、`DSP-SCAN-PFN-OBJ` | [周期帧通知](../../../display/scanout/periodic-frame/testing.md) |

链接的 `testing.md` 写明对应节输入什么、期望值与依据。模块文档没写节名的，以测试源码各节开头的注释与断言为准。

### 新增一节

1. 在 `test/disp/` 下对应子系统的 `test_*.c` 里加一个 `TestXxx` 函数：开头调用 `Section("<节名>")`，每条断言用 `Check(条件, "英文说明")`。节名与说明都用英文，测试输出经 ssh 传回不会乱码。新的子系统可以新建一份 `test_<子系统>.c`，`run-disp.ps1` 按文件名自动取到，不用改脚本。
2. 在 `test/disp/hosttest_disp.h` 里声明它，在 `test/hosttest_disp.c` 的 `main` 里调用它，调用位置放在同题材的节之后；`main` 的调用顺序就是输出顺序。节名以被测模块的文档号开头。
3. 两份以上源文件共用的常量、类型与辅助函数放进 `hosttest_disp.h`；只在一份源文件里用到的保持 `static`。
4. 换成新的纯函数文件时，把该 `.c` 加进 `test/run-disp.ps1` 的 `$srcs`；头文件目录由 `/I` 给出，现在是 `driver`。
5. 要用的常量或结构如果在 `driver/dispout.h` 或只由它包含的 `dispout_state.h`、`dispout_scan_k.h`、`dispout_mode_k.h`、`dispout_diagout.h` 里，测试文件不能包含它（那里要 `ntddk.h`）。照现在的做法在测试文件里按同值重写一份，并注明两处要同时改。
6. 多平面叠加的用例按主题加在 `test/disp/mpo_*.c` 里（新起一份也照 `mpo_<主题>.c` 命名，`run-disp.ps1` 按文件名收进来）：同样用 `Section`，入口原型写进 `test/disp/hosttest_mpo.h`，在骨架 `test/hosttest_mpo.c` 的 `main` 里调用；新增的纯函数文件加进 `test/run-disp.ps1` 的 `$mpoArgs`。色彩变换矩阵、DDC/CI、立体 3D、硬件翻转队列、可变刷新率的用例分别加在各自的测试源文件，编译参数在 `$ctmArgs`、`$ddcciArgs`、`$s3dArgs`、`$hwfqArgs`、`$vrrArgs`。新增节之前核对该程序的汇总表容量（见"分组方式"）。
7. 输入要按驱动实际收到的值输入一遍：开发板上读到的寄存器值、显示器送来的 EDID 原始字节照原样输入；未上过板的，按 SDK 头文件把每个枚举的“未定”“未指定”取值都输入一遍。
8. 运行 `test\run-disp.ps1`，再到被测模块的 `testing.md` 记这一节覆盖什么、依据是什么。

## EDID 单测

- `test/edid_test.c` 单独编成 `edid_test.exe`，用自己的 `CHECK` 宏与 `main`，不按节分组，也不随 `hosttest_disp` 的节增减而变。
- 判据是 `edid_test: <数> checks, 0 failures` 与退出码 0；模糊循环另输出一行 `0 violations`。
- 用例组、测试数据（SAMZHE、Pixio 与其他构造样本）与逐条依据写在 [EDID 读取与解析](../../../display/monitors/edid/testing.md)。

## 虚拟显示器的单测

`idd\test\run.ps1` 直接编译虚拟显示器驱动的纯函数，产物放在 `%TEMP%`，不写仓库。它不在生成驱动包时的自测里：`tools/build.ps1` 只运行 `test\run.ps1`。旧显示驱动已退役，它的单测不在仓库里。

渲染策略与停止响应看门狗（虚拟显示器驱动）：

```
pwsh -NoProfile -File idd\test\run.ps1
```

结果：`<数> checks, 0 failed` 与 `ALL PASSED`，退出码 0。

## 出问题时

- 报 `vcvars64.bat not found`：电脑上没装 BuildTools 或装在别处。脚本里的路径是固定的，装在别处时改脚本里的路径。
- 报找不到 `clang_rt.asan_dynamic-x86_64.dll`：MSVC 没装 AddressSanitizer 组件。补装组件，或临时加 `-NoAsan` 运行。
- 编译失败：`/W4 /WX` 把警告当错误；先看 `build\` 下对应 `cl*.log` 里第一条 `warning` 或 `error`。
- 只看到 `SELFTEST-DISP: FAIL`：按「看哪一行算通过」的条件逐个看。各程序的失败行写在 `test\out\disp\<程序>.txt`，控制台的 `ok` 行已被过滤；ASan 报告也在同一个文件里。
