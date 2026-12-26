# 复制模式的测试

## 主机单测

复制模式的纯函数与状态机都在 `test/hosttest_disp.c` 与 `hosttest_mpo`（`test/disp/mpo_pool.c`）的主机单测里。命令：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：脚本最后一行 `SELFTEST-DISP: PASS`。

| 组名 | 覆盖内容 |
|---|---|
| `DSP-TOP-VIDPN topology` | 两路 `0->0` 与 `0->1`、`1->0` 与 `1->1` 都是合法的复制拓扑；同一目标出现两条路径时拒绝 |
| `DSP-SCAN-VSYNC vsync targets` | 复制（`0->0` 加 `0->1`，目标位图 `0x3`）时 DPC 给目标 0、1 各报一张 `CRTC_VSYNC`；单路径 `0->1` 只报目标 1；没有路径时不报任何目标 |
| `DSP-TOP-VIDPN path feeds` | 每种拓扑的 `Tgt[t].Feed`：单路径；扩展配对 `0->0` 加 `1->1`；复制 `0->0` 加 `0->1` 与 `1->0` 加 `1->1` 时两个目标都由那个源提供像素；两条路径都到目标 1、路径数为 3、空指针均拒绝 |
| `DSP-SCAN-FLIP flip targets` | 翻页的目标位图：复制源 0 时 `0x3` 原样写两个口（两个口各写自己的扫描地址），另一个源的翻页不受影响；第二个口没点亮时拒绝；就绪位图筛选的两格 |
| `DSP-MON-MPWR power steps` | 显示器电源的端口 1 关停五步以关链路开头；带 `F_LIT` 的端口 1 恢复先走关停五步再核对（9 步，正好是 `RKG_DISP_PWR_STEP_MAX`） |
| `DSP-SCAN-FLIP flip per port` | 翻页逐口写与确认：就绪位图是位图的子集、就绪的口才写、每口读回自己的地址、需要确认的口都读回才算生效；关着的目标集合（关停、没就绪，复制时两个口各判自己的），输入用开发板实测的三块地址 |
| `DSP-HDMI-CLONE clone vidpn` | 复制源的源模式集 `RkgDispCalcCloneSrcModesPinned`（Linkr 256 字节与 Pixio 384 字节两份开发板 EDID 原文去重建表）：都没 pin、缩放未定时首条 1920×1080、每条对两个目标都可行、没有 4K；两条路径都 pin 为 Identity 时是共同上限内两张表都有的尺寸；主路径与复制旋转 |
| `DSP-HDMI-CLONE clone cofunc` | 协同模式枚举的两组开发板协商序列：两个目标都没 pin 时源模式集是并集（10 条）去掉超过共同上限 1920×1200 的 3840×2160 与 2560×1440，剩 8 条、顺序不变、1920×1080 排第一、留着 1600×1200，没收的两条拒因是 `RKG_DISP_CLONE_REJ_LARGER`、目标 0；保留两个目标模式（目标 1 = 3840×2160、目标 0 = 1920×1080）后源模式集 8 条，每条在两个 pin 住的目标上都可行（缩放未定时 Aspect、Stretched、Centered 之一可行即可，720×480 与 640×480 在 4K 上居中）、按系统的位规则可用，没收的只有超过上限的两条；缩放支持位没 pin 时按模式集逐对求并（`0x0f`），目标 1 pin 住 4K 而源没 pin 时没有 Identity；pin 住源 3840×2160 后目标 1 只报 Identity、目标 0 只报 Stretched 与 Aspect；`IsSupportedVidPn` 用的 `RkgDispCalcPathScale` 放行源 3840×2160 加目标 0 Aspect（Cluster 与 Esmart 各一例，未定缩放 254 一例）；已提交的复制（源 1080p）列模式时每条源尺寸在两条路径上都可用；第一个口开关为 0、空表、零尺寸、容量与拒绝格的边界；复制旋转位（另一条已 pin 的 1 只报 Identity，254、0、255 与偏移组合 5 四个都报） |
| `DSP-HDMI-CLONE clone source bound` | 复制源的共同上限 `RkgDispCalcCloneSrcBound`：开发板两份 EDID 建的表得 1920×1200，与目标顺序无关；只有一张表时取那张表的最大值，两张都空回 0；两维分开取最大（{1920×1080, 1600×1200} 得 1920 宽、1200 高，1920×1200 在上限之内而收下）；超出的那一维由哪个目标限住（目标 0 {2560×1080}、目标 1 {1920×1440, 1920×1080}：2560×1080 记目标 1，1920×1440 记目标 0，只收 1920×1080），零尺寸条目不参与，没收的条目带限住那一维的目标 pin 住的有效区；开发板协商序列（没 pin、保留两个目标模式）收下的尺寸都在上限之内，没收的里正是超过上限的那几条标 `RKG_DISP_CLONE_REJ_LARGER`；这个拒因与缩放计划的拒因不重号 |
| `DSP-TOP-VIDPN path scale` | 路径缩放的解析与核对：开发板组合 1920×1080 → 3840×2160 的 Aspect（矩形整幅、因子 `0x7FF7`/`0x7FF0`）、Centered（矩形居中）与 Stretched 各一例；Identity 相等与不等（后者按尺寸不配拒绝）；窗口类别 NONE 对未定缩放同尺寸接受；未定 0/254/255 按尺寸；目标 0 与目标 1 同一口径（2/3/4 都可执行，未定按尺寸）；5/253 是参数错；Cluster 5 倍与源宽 4098 由计划拒；3840 缩到 1920 隔 1 行取、因子 `0x2002`；窗口类别映射与说明字符串 |
| `DSP-TOP-VIDPN port1 bind scale` | 第二个口带缩放的绑定核对：源 1920×1080 行距 7680 绑 4K60（Aspect/Centered/Stretched/未定各一例，整面按源算 `1080×7680`；Identity 因尺寸不等不绑）；4K 源缩到 1080p 的生效模式（隔 2 行取、因子 `0x2002`）；Cluster 5 倍、缩放 5、行距 0、没有生效模式、没有行同步宽度与可选出参为空 |
| `DSP-TOP-VIDPN port0 scale` | 第一个口带缩放的窗口与比较：源 3840×2160（行距 15360）到目标 0 的 1920×1080@60 判"时序相同、只做第 6 步"；1:1 的 1080p 源沿用固件时序；Esmart 与 Cluster 两类桌面的窗口几何；"在等"的长度 33 177 600 字节（4K）与 8 294 400 字节（1080p） |

- `D24` 的输入取开发板上提交过的两组拓扑：`0->1` 与复制候选 `0->0` 加 `0->1`。这一组覆盖"同一扫描地址报两个目标"：只报目标 0 时 `0->1` 的翻页项等不到目标 1 的 cookie（`Present` 的完成凭据）。
- `D28` 的状态机按 Commit 与关输出的真实路径构造：复制时两个目标都由那个源提供像素，翻页写两个口；复制源是 0 时源 1 的翻页没有目标可写，复制源是 1 时源 0 的翻页没有目标可写。
- `D25` 的复制用例用的是开发板上出现过的候选拓扑；单路径用例同样保留，防止把"源到目标 1"误判成复制。
- `DSP-HDMI-CLONE` 的交集按表 A（Linkr）的顺序输出（原有交集规则仍保留其纯函数与用例）；并集先取 Linkr 表的条目，再取 Pixio 独有的尺寸，同宽高只留一条，1920×1080 挪到第一条。
- `DSP-HDMI-CLONE` 的输入全部取开发板实测：两份 EDID 原文；`gpudiag disp` 读回的 `DeskCluster 3`、`FirstPortModeset 1`（两个口的桌面窗口都是 Cluster）；扩展转复制并保留目标模式时系统送来的目标 1 = 3840×2160、目标 0 = 1920×1080 与两条路径的缩放 1、4；已提交的复制（源 1920×1080）；路径旋转 1 与 254。判据按系统列模式的规则（同宽高要 Identity 位，不同宽高要任一种非 Identity 位），并保留改动前的一条对照：按第一条源模式 1920×1080 与第一条目标模式 3840×2160 计算得到的 `0x0e` 没有 Identity。
- `DSP-HDMI-CLONE` 的开发板输入与 `DSP-HDMI-CLONE` 相同（两份 EDID 建表、保留两个目标模式时的 1920×1080 与 3840×2160）；判据按系统选复制源的规则（两台显示器各自最大宽、高逐维取小），开发板上系统在这组输入下选的源是 1920×1080。构造的两组表分别核对"两维分开取最大"与"超出的那一维由哪个目标限住"。
- `test/disp/mpo_pool.c` 的 `DSP-MPO-POOL pool` 另有复制的一例：源接两个目标（`TargetMask` `0x3`）时第一个口仍报本口池（该用例三个平面），
  第二个口只报桌面一个平面（原因 `RKG_DISP_MPO_R_DUAL_TARGET`）；源接单个目标（`0x1`、`0x2`）时按本口的池回答。
  `DSP-MPO-CHECK path map` 核复制源含叠加层时 `RkgDispCalcMpoCloneReject` 返回拒绝，仅桌面层与单目标叠加放行；
  两个 VP 仍各取各的目标，拒绝 MPO 不等于 VP1 停止扫描。

## 开发板测试

两台都用 1080p60 复制后读 `gpudiag disp`、`gpudiag link` 与内核日志：

1. 日志没有 `port 1 clone on` 一行；有第二个口按自己模式表点亮 1920×1080@60 的日志。
2. `gpudiag link` 两个口都是 `pixel_khz 148500`；Pixio 换用表里 1920×1080 的其它刷新率时两个口的像素时钟不同，两台都出图。
3. 日志出现 `disp.irq: source <s> vsync target mask 0x3`：两个口各自上报自己目标的垂直同步。
4. 复制与扩展来回切换时，模式不变的口不重写时序；60 秒内没有 `0x117`、`0x116`。

两台不同分辨率复制（Linkr 1080p60 与 Pixio 3840×2160@60）的枚举与系统选择：

1. 扩展下把 Pixio 设成 3840×2160@60，运行 `display-topo.ps1 -Mode clone -Width 1920 -Height 1080 -KeepTargetModes`。

   结果：`VERIFY ok`，源 0 是 1920×1080；`commit: source 0 1920x1080 target 1 mode 3840x2160 scaling 4 … target 0 mode 1920x1080 scaling 1`；内核日志的 `enum: clone source 0 source mode set …` 行有 `common bound 1920x1200`，收进来的尺寸里没有 3840×2160 与 2560×1440，`left out` 里列出的超出者写 `(over the common bound, target 0)`。

2. 对照：运行 `display-topo.ps1 -Mode clone -Width 3840 -Height 2160 -KeepTargetModes`。

   结果：`VERIFY mismatch`，源 0 是 1920×1080，与第 1 步的提交相同。这是系统选复制源的规则，见 [design.md › 复制源的共同上限](design.md#复制源的共同上限)。

3. 在复制状态下运行 `tools/board/display-mode.ps1 -ListModes`，再打开"设置 › 系统 › 屏幕"。

   结果：列出的模式里没有 3840×2160 与 2560×1440，最大是 1920×1080 与 1600×1200；在设置页选 1280×720 并保留，两台都显示同一桌面（两个口都放大），提交行是 `commit: source 0 1280x720 …`。

4. 结果不对时按 [troubleshooting.md](troubleshooting.md) 查。

### 时序不变、只换窗口（复制模式改分辨率）

复制模式下在设置页改分辨率时，两个口都不能在旧缓冲上先套新几何，第二个口也不能先关窗口再开。上板切片是 `DSP-HDMI-CLONE:mode-switch`（见下文“上板切片 `mode-switch`”），无人值守；下面第 1 条的 Linkr 连拍是补充记录，不代替程序判据。

1. 按下面的切换顺序与判据运行：复制 1920×1080 后依次改 1280×720、1920×1080、1600×900、1920×1080，每次 Linkr 连拍约 8 秒。判据：换模式时允许短暂黑屏，不允许旧像素——连拍里没有旧桌面按新几何读出的错乱帧（没有图标重复、逐行错开或上下错开），可以有连续一两张全黑；Pixio 的画面不能采集，按内核日志判。改大分辨率时可能有一张新桌面左上角仍是旧尺寸桌面窗口的画面（其余窗口已按比例移到新位置），这是系统换模式后桌面窗口尚未放大的合成结果，不算错乱帧。
2. 每次切换的内核日志：
   - 第一个口有 `port 0 window description of commit #<n>: the whole window table is written by a flip` 一行，与同一次切换的 `switch port 0 0x… -> 0x… confirmed` 一行；没有 `window description <宽>x<高> pitch <行距> of commit #<n> not written after` 一行（2 秒守护）。
   - 第二个口没有 `layer unbind (window … port 1)` 一行；有 `port 1 window description of commit #<n>: … the whole window table is written by a flip (…, desktop window <n>)` 一行，随后同一次切换的 `switch port 1 0x… -> 0x… confirmed: whole … table` 一行。
   - 内核日志 E 0。
3. 扩展模式下用 `display-mode.ps1` 改分辨率一次：两个口正常出图，内核日志 E 0。

### 上板切片 `mode-switch`

切片写在同目录 `board-checks.psd1`，上板判据写 `DSP-HDMI-CLONE:mode-switch`。不需要人在场，约 4 分钟；屏幕上是桌面，进复制、换分辨率与片末恢复时第一个口可能黑约 1 s，不绘制测试画面。

- 前提：两台显示器都在桌面里（目标 0 与 1 各有一条活动路径）。`Needs` 先核对控制台会话与活动路径数（少于两条判 SKIP，例如 Pixio 关着）。开发板的标准拓扑是扩展，切片自己进复制，开跑时不必已是复制。
- 进复制（第一步 `clone`）：照 `DSP-HDMI-P0SW:clone-flip-window`，先 `display-topo.ps1 -Mode query` 读目标 0、1 的桌面尺寸，`-Mode save` 存下当前拓扑，再 `display-topo.ps1 -Mode clone -Width <W> -Height <H> -KeepTargetModes`（两个目标保留各自时序），等 5 秒进 `before`。
  - `<W>×<H>` 是两台桌面尺寸逐维取小，也就是系统选复制源的规则。两台都是 1080p，或第一个口是较小的一台时，它就是第一个口的桌面尺寸。第一个口是 4K 显示器时，3840×2160 超过复制源的共同上限，按它进复制是 `VERIFY mismatch`（上文“两台不同分辨率复制”第 2 步）。
  - 目标 0 或 1 没有活动路径时写 `CLONE-ENTER none`、不改拓扑，前提 `enter` 判 INVALID。开始时两个目标已同源时写 `CLONE-ENTER already`，不改拓扑，片末也不恢复。
  - 进复制之后 `-Query` 仍没有两条同源路径时，`before` 的 Capture 判 INVALID，后续步骤不运行（片末恢复照样运行）。
- 恢复（末步 `restore`，`Finally = $true`，前序成败都运行）：`clone` 切过拓扑才恢复，按它存下的文件 `display-topo.ps1 -Mode restore`。恢复没有交上去时退到 `display-topo.ps1 -Mode extend -Targets 0,1 -KeepTargetModes`（源用进复制时的尺寸）：VALIDATE 不过时不 APPLY、画面不变，所以两种情形画面都只变一次。切片自己恢复，不等批末运行器按 `topo.saved` 的恢复：批末那一下在整批跑完才做，同批排在这片之后的切片会在复制里跑。
- 切换次数：一片换 4 次，依次是进复制、换到一个不同的桌面尺寸、换回原来的尺寸、恢复。每两次之间至少隔一个控制台步骤（10 s 以上），任何 1 秒内至多 1 次亮暗变化，在[测试画面的防闪烁规则](../../../testing/display-safety.md)的界限（1 秒内不超过 3 次）之内；P0 不闪烁。换回那一次照旧在复制里单独判，不拿恢复扩展顶替：它是改大分辨率的方向，下文验证记录里改小、改大两个方向都出过错乱帧。
- 换哪个尺寸、换的是哪台显示器都不写死：`before` 从 `-Query` 读出第一个口的 GDI 名、当前桌面宽高、目标时序，从 `-ListModes` 的模式表里取第一个宽高既不同于桌面也不同于目标时序的模式（排除隔行）；一个都没有时整片判 SKIP（`CLONE-REQ none`）。模式表由驱动的复制源模式集给出，已按共同上限筛过。
- 判据（来源是切换前后的两次 `-Query`、`gpudiag.ps1 link` 与两次切换的内核日志）：
  - `copied`、`target0`、`target1`：`-Query` 的两条路径是同一个源、两个目标，源尺寸与目标时序都读得到。
  - `after1-source`、`after1-second`：第一次切换后两条路径仍在，`sourceMode` 等于请求的尺寸，两个目标的 `targetMode` 与切换前相同（复制时目标时序不跟着桌面走）。期望的尺寸与目标时序由 `before` 的读数代入，不写死。
  - `second-table`、`second-switch`：第二个口的整张窗口表由翻页写入（`whole window table` 与 `switch port 1 … confirmed: whole … table`），`second-unbind` 确认没有 `layer unbind (window … port 1)`——第二个口不先关窗再开，不闪黑一帧。
  - `first-table`、`first-switch`：第一个口也有整张窗口表的翻页行与 `switch port 0 … confirmed` 行，地址与几何同一笔写。
  - `written1`：两个口都没有 2 秒没写成窗口描述的行（`RkgDispFlipPort0Watch`、`RkgDispFlipDeskWatch`）。
  - `after2-source`、`after2-second`、`second-table2`、`second-unbind2`、`second-switch2`、`first-table2`、`first-switch2`、`written2`：换回原来的桌面尺寸后同样成立，源尺寸回到切换前的宽高。
  - `link0`、`link1`：两个口的 `pixel_khz` 与切换前相同（只改桌面尺寸，不改目标时序）。切换前的值由 `link0` 的读数代入。
  - `clean1`、`clean2`：两次切换的内核日志都没有 E 行。
- 只记录：`enter`（进复制前读到的两台桌面尺寸、存拓扑与进复制的 RESULT 行）、`restore`（恢复或退到扩展的 RESULT 行）、`paths`（切换前的活动路径原文）、`request`（请求的模式）、`sw1`/`sw2`（`display-mode.ps1` 的 RESULT 与 request 行）、两张 Linkr 连拍（`snap1`、`snap2` 的 INFO 行）。
- 画面判读不需要人看屏：第一个口的错乱帧由“整张窗口表与地址同一笔写、2 秒守护没有写出”判；第二个口由“不先解绑、整张表由翻页写入”判。Linkr 连拍只留在证据里，供排障时对照。
- `-Query` 的路径行里 `targetMode` 写成 `WxH total=… vsync=…`（`Format-CcdPath`），切片按宽高比对；刷新率只在取请求模式时从 `-ListModes` 的 `MODE WxH@Hz` 取。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.17 | 复制拓扑由系统的 `SetDisplayConfig` 提交：两个目标都按目标 0 的 1920×1080 出图；`gpudiag link` 两个口都是 `pixel_khz 148500`、`lane 1/10`、`scrambler off`，`writes`、`fails`、`restores` 都是 0 |
| 2026-11-06 | 30.0.1106.1358 | 复制拓扑没有测到：第二个口没有接通显示器（`hpd` 低，`target 1` `available=False`），系统以 `rc=87` 拒绝复制拓扑，以 `rc=1610` 拒绝只用第二个口。只接第一个口时切拓扑、`HdmiTestMask`、开关显示器与重启设备共 14 步，内核日志没有 `E` 行，截图都是桌面 |
| 2026-11-06 | 30.0.1106.1358 | 接通 Pixio 后复制拓扑通过：两台 1080p60 时两个口 `pixel_khz 148500`，翻页 `confirm 0x3`，垂直同步由各自的口上报，`SCL_CTRL` = `0x44`，`DSP_IF_EN` 的 `[19:18]` 是 1，两个窗口的扫描地址相同；Pixio 从 4K60 转复制后用自己表里的 1080p，切 120 Hz 后两个口的像素时钟是 148500 与 297000；来回切换翻页拒绝 0；`HdmiTestMask` 模拟拔线、开关显示器、重启 GPU 设备后都恢复复制；`Mpo` = 1 时复制源报 `MaxPlanes 1`。全程没有 `E` 行，没有 4101、141 事件。操作者确认 Pixio 在 1080p60 复制（同一桌面、有指针）、120 Hz 复制、扩展加 4K60 三种状态下都正常 |
| 2026-11-10 | 30.0.1110.1831 | 复制 1920×1080（Pixio 保持 3840×2160 时序放大）后依次改 1280×720、1920×1080、1600×900、1920×1080：内核日志里第一个口的窗口几何与同一次切换的新主表面地址在同一笔 `cfg_done` 写入，第二个口不再先关窗口（`window kept open … went in one cfg_done`），E 0。Linkr 连拍在 1920→1280 与 1280→1920 两次各有一帧错乱：一帧是旧的 1920 宽桌面按 1280×720 的几何读出，一帧是 1920 宽桌面上下错开 360 行。原因是新主表面在 DWM 第一次画之前上屏，它所在的内存还是刚被丢弃内容的旧主表面的像素；扫描段丢弃内容时不清内存。1600×900 两台显示器的模式表里都没有。恢复扩展后改 1280×720 再改回，两个口正常 |
| 2026-11-10 | 30.0.1110.2202 | 扫描段丢弃内容时清零之后同一套切换：1920→1280 连拍里切换处两张全黑，之后是正常的 1280×720 桌面；1280→1920 一张全黑，下一张是新桌面左上角仍为 1280 布局的桌面窗口（系统合成，命令行窗口已按比例移位），再下一张正常。没有旧像素错乱帧。1600×900 仍被拒；扩展模式两次切换正常；E 0 |
| 2026-11-22 | 30.0.1122.648 | `DpPort` = 1（缺省）时复制模式的路径与模式：满足。`dbTopology=CLONE paths=2`，两个目标 1920×1080 |
| 2026-11-22 | 30.0.1122.648 | 开关 `DpPort` = 0（不报告目标 2 与源 2）并重启 GPU 设备后的复制拓扑：满足。`dbTopology=CLONE paths=2`，两个目标 1920×1080，与删去开关后的查询逐行相同 |
| 2026-12-03 | 30.0.1203.2008 | 第一个口 Pixio（时序 3840×2160）、第二个口 Linkr，复制拓扑 1920×1080（两个目标保留各自时序、放大）。换 1280×720、换回 1920×1080，每次从切换前 1 s 起 Linkr 连拍 9 s（每次约 39 张）：每张不是旧画面、新画面、全黑，就是系统外壳重排的过渡帧（图标正在重排，或桌面窗口还停在旧尺寸、左上角是未重排的桌面），没有旧像素错乱与斜错。两次换模式两个口都在同一次提交里整张窗口表随翻页写入新缓冲（`window description of commit #3: the whole window table is written by a flip (buffer 1280x720 pitch 5120 …)`），没有 `layer unbind`、`address only` 与 `E` 行。1600×900 不在复制模式的模式表里，换模式报失败、画面不变 |

- 读扫描地址时要一次读完：`gpudiag rphys 0xFDD91814 257` 一次覆盖两个窗口。分两次调用时中间可能翻页，两个读数不能比较。
- 限制：两个口都已按缩放计划接上；切片 `mode-switch` 的结果上板后补进上表。Linkr 是两台里较小的一台，系统不会让桌面大于它，第一个口在复制里因此只做放大：用桌面 1280×720 核对第一个口"时序相同、只做第 6 步"与放大的窗口写表，桌面 3840×2160 缩到 Linkr 的组合在这套接线下做不出来。
