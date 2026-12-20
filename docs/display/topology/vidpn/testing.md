# VidPn 与模式枚举的测试

- 文档号：`DSP-TOP-VIDPN`。

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

纯函数在 `driver/dispout_calc.c`，测试在 `test/disp/test_path.c`、`test/disp/test_vop.c`、`test/disp/test_hdmi.c` 与 `test/disp/test_link.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`，关键行是 `hosttest_disp: <n> ok, 0 FAIL`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `DSP-TOP-VIDPN topology` | `RkgDispCalcPathAllowed` 与 `RkgDispCalcTopologyValid`：四种 HDMI 配对、越界 id、空拓扑、同目标两条路径、三条路径、空指针；源 0、1 可以接目标 2（复制），源 2 只能连目标 2（2→2 允许，2→HDMI 拒绝），含目标 2 的三条路径与目标重复 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN topology`（目标 2） | `RkgDispCalcDpTargetState` 与 `RkgDispCalcDpTargetStateName`：`PortMask` 含 bit2 且接上 → 可用；含 bit2 但断开 → 断开；不含 bit2 时不论连接态都判"没报出来"。断开的输入取开发板当前状态（DP 未接，`Tgt[2].Connected` 为 0），接上的输入取接上处置写 1 之后的状态 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN topology`（推荐与目标 2 的复制） | `RkgDispCalcRecommendPaths`：三个目标的 8 种连接组合，两个 HDMI 目标都接着才有推荐（2 条）；目标 2 报出来且接着时加第三条（PRIMARY、SECONDARY、TERTIARY），`PortMask` 不含 bit2 时不推荐它，容量不够或空数组回 0。`RkgDispCalcCloneDpModeSame`：开发板上报的 1920×1080@60（148 500 000 / 2 475 000）与 Pixio 3840×2160@60（594 000 000 / 9 900 000）相同与不同、60 与 59.94 Hz 同尺寸、没有目标 2 的复制、不同源、目标模式未 pin 与空数组 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN modes` | `RkgDispCalcModeValid`、`RkgDispCalcModeTable`、`RkgDispCalcModeFallback`：行距、格式、按 Max 截断、顺序保持 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN port1 modes` | `RkgDispCalcPort1Modes`：EDID 模式与锁相环参数取交集、有效宽高为 0 的模式丢弃、取不到时返回 1080p60 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN path feeds` | 由路径表得到每个目标的提供像素的源，按驱动的走法（`RkgDispCalcTopologyValid` 判拓扑、路径记进源的目标位图、`RkgDispCalcMaskFeeds` 重建）：单路径、复制、扩展三种拓扑与不合格输入 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN commit source off` | `RkgDispCalcCommitSource` 与 `RkgDispCalcMaskFeeds`：`SOURCE_NOT_IN_TOPOLOGY`、成功 0 条、成功 1/2 条、失败码与警告码，按位图重建提供像素的源与复制源；目标 2 的位图（bit2）与三个目标提供像素的源（0→0、1→1、2→2；0→0 与 0→2 复制；只有 0→2） | `test/run-disp.ps1` |
| `DSP-HDMI-P0SW port0 modes` | `RkgDispCalcPort0Table`：三份 EDID 解析出的模式都进表、保持 EDID 顺序与首选；开发板上验过的四种模式按宽高与刷新率挑得到；单条模式、缺 DTD、没有锁相环参数、容量为 1 与空表 | `test/run-disp.ps1` |
| `DSP-HDMI-CLONE clone vidpn` | 复制源的源模式集 `RkgDispCalcCloneSrcModesPinned` 用开发板两份 EDID 建的表：都没 pin 时首条 1920×1080、每条对两个目标都可行、没有 4K；两条路径都 pin 为 Identity 时是共同上限内两张表都有的尺寸；主路径 `RkgDispCalcPrimaryTarget`（含只接目标 2 的源回 2、与目标 3 和 `0xFFFFFFFF` 同列时跳过越界的、目标 2 与 HDMI 目标复制时按 `ImportanceOrdinal` 再按目标号）与复制旋转 | `test/run-disp.ps1` |
| `DSP-HDMI-CLONE clone cofunc` | 协同模式枚举：`RkgDispCalcCloneSrcModesPinned`（两个目标都没 pin 时是并集去掉超过共同上限的尺寸；目标 1 = 3840×2160、目标 0 = 1920×1080 已 pin 时源模式集有 1920×1080、没有 3840×2160 与 2560×1440，没收的尺寸带目标与拒因）、`RkgDispCalcScaleSupportSets`（没 pin 时按模式集逐对求并，pin 住的一对只报可行的几种）、`RkgDispCalcCloneRotSupport`；输入取开发板的两份 EDID、窗口类别与两组协商序列，详见[复制模式 › 测试](../../hdmi/clone-mode/testing.md) | `test/run-disp.ps1` |
| `DSP-HDMI-CLONE clone source bound` | 复制源的共同上限 `RkgDispCalcCloneSrcBound`：两维分开取最大、两个目标逐维取小、只有一张表与两张都空、零尺寸条目；超出的那一维由哪个目标限住；输入取开发板的两份 EDID 与保留两个目标模式时的协商，详见[复制模式 › 测试](../../hdmi/clone-mode/testing.md) | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN path scale` | `RkgDispCalcPathScale`：开发板组合 1920×1080 → 3840×2160 的 Aspect/Centered/Stretched/Identity 与未定缩放；Identity 而尺寸不等按尺寸不配拒绝；窗口类别 NONE 对 0/254/255 同尺寸接受；未定时三种都不可行回 Aspect 的拒因、只有 Centered 可行时取 Centered；计划拒绝与参数错，窗口类别映射 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN path pair` | 路径约束 `RkgDispCalcScalingPinned`、`RkgDispCalcPathPairOk`、`RkgDispCalcPathSideFits`、`RkgDispCalcPathFilter`：缩放取 SDK 的全部取值（0、1～5、253、254、255），源已 pin 过滤目标模式集、目标已 pin 过滤源模式集、复制两条路径各按自己的缩放核对；过滤结果带原下标（同步搬 EDID 时序用） | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN port0 scale` | `RkgDispCalcPort0Geom` 与 `RkgDispCalcPort0ChangeKind`：源 3840×2160 缩到目标 0 的 1920×1080@60 判"只做第 6 步"，1:1 的 1080p 源沿用固件时序，窗口几何与"在等"的长度；`RkgDispCalcPort0KeepFw` 的固件时序判定 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN port1 bind scale` | `RkgDispCalcPort1BindCheckScale`：源 1920×1080 绑到 4K60 的各种缩放、4K 源缩到 1080p、整面按源算与五种拒绝 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN port1 pick` | Pixio 的两份真实模式表的内容（测试按宽高与四舍五入的整数刷新率查表，表里没有 59 Hz 的 4K，查 59 Hz 标不精确）与 `RkgDispCalcPort1ReportModes` 按宽高与有理数刷新率的去重；提交时认模式由 `DSP-TOP-VIDPN` 核对 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN refresh rational` | `RkgDispCalcSignalFromMode` 的有理数刷新率（VIC 16 报 148500000/2475000，148 352 kHz 的 1080p59.94 报 148352000/2475000，开发板 Pixio 4K60 报 594000000/9900000）、`RkgDispCalcRefreshSame`；60 Hz 与 59.94 Hz 去重后两条都在；`RkgDispCalcModeMatch` 按整组时序精确认模式（约分后的 60/1 认得出 VIC 16，像素时钟是 59.94 那档而刷新率写 60/1 的一组识别不出）、空表与空指针 | `test/run-disp.ps1` |
| `DSP-HDMI-P0SW port0 4k60` | 3840×2160@60 进目标 0 的表：固件模式排第一、不给固件模式时按 EDID 顺序、回退开关与锁相环挡掉 4K60、CVT-RB 与 VIC 97 并存时去重留第一条 | `test/run-disp.ps1` |
| `DSP-HDMI-P0SW port0 edid table` | 目标 0 与目标 1 的表按宽高与有理数刷新率逐条相同（固件模式排第一的差异除外）；固件模式在表里与不在表里各一例；`HdmiMaxPixelKhz` = 297 000 时没有 4K60；表里同一宽高的 60 Hz 与 30 Hz 是各自的一条 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN target order for source` | `RkgDispCalcTargetOrderForSource`：源已 pin 时与源同尺寸的目标时序挪到第一条。输入由 Linkr 与 Pixio 的 EDID 原文按驱动的流水线建成，先逐条核对开发板日志里报告给系统的两张表（各 10 条）；Linkr 源 1280×720 首选 1280×720@60，Pixio 源 1920×1080 首选 1920×1080@60（不是 120 Hz 或 50 Hz），Pixio 源 1024×768 表不动、首选仍是 3840×2160@60；其余条目保持次序、EDID 时序同步挪；参照换成 50 Hz、没有参照、没有 EDID 时序、本来就在第一位、时序不可用的同尺寸条目与无效输入 | `test/run-disp.ps1` |
| `DSP-TOP-VIDPN target refresh clash for source` | `RkgDispCalcRefreshInt`、`RkgDispCalcRefreshKey`（开发板上报的有理数刷新率：1360×768 的 85500000/1424640 归 60、比较值 6001516；1080p60 与 720p60 都是 6000000；两种 59.94 Hz 归 59、比较值不同）；`RkgDispCalcScaleSupport` 的开发板几对（1280×720 → 1280×720 为 0x01，→ 1920×1080 为 0x06，→ 1360×768 为 0x0e，两个原生 0x01）与两个口原生源 pin 住、目标没 pin 时的并集（Linkr 0x0d、Pixio 0x0d，与改前逐对的旧口径相同）；`RkgDispCalcTargetDropForSource` 用 `DSP-TOP-VIDPN` 的两张开发板表，逐条核对去掉的下标、其余次序不变，首选时序不去掉：Linkr 源 1280×720 去掉 1360×768 与 1024×768@30，源 1360×768 只去掉 1280×720@60（留首选 1920×1080@60），源 1024×768 去掉 1920×1080@30、1600×1200@30、1280×720@30，源 640×480 去掉 720×480@59.94；Pixio 源 1920×1080 去掉 2560×1440@60，源 2560×1440 去掉 1920×1080@60 与 1280×720@60（留首选 3840×2160@60）；两个原生不动、Pixio 源 1024×768 不动、无效输入；按查明的比较链模拟系统的挑法：改前以开发板约束 85500000/1424640 只有 1 条过约束、选 1360×768（与开发板相同），改后不论约束取哪条 60 Hz 时序 Linkr 源 1280×720 都选 1920×1080、Pixio 源 1920×1080 仍选 3840×2160；上面六种源尺寸在同尺寸时序的整数赫兹下，约束取自任何一条留下的时序时选中的都是同尺寸或首选时序；规则之外的一例：Pixio 源 1920×1080、120 Hz 时 2560×1440@120 与 1920×1080@120 比较值相同，改前改后都选 2560×1440 | `test/run-disp.ps1` |
| `DPA-OUT-TGT-MODE dp modes` | 目标 2（DP）的模式表：`RkgDispCalcV0pllPick` 的 12 行（期望值由 `test/dp_v0pll_ref.py` 按 72 个频点与分频 1～128 计算，含 601 000 kHz 不可得）、`RkgDispCalcDpModeOk` 的带宽 4 行 × 2/4 通道 × RBR/HBR/HBR2/HBR3 与六条时序原因、三条边界、`RkgDispCalcDpTimingFromMode` 的行消隐段，以及 `RkgDispCalcDpModes` 用 Pixio、SAMZHE、Linkr 三份真实 EDID 建的表与 DPCD `MAX_LINK_RATE` 0x14/0x1E/0x08。Pixio 的 4K60 在 4 通道 HBR2 下保留、2 通道下丢掉；判据与期望值见[显示目标接入 › 设计](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-MODE%20模式表) | `test/run-disp.ps1` |
| `DSP-HDMI-VP window pitch` | `RkgDispCalcPrimaryPitch`：源模式报的行距等于系统给主表面分配的行距，宽 720、1360、1366、1920 对开发板实测的分配行距 3072、5632、7680；宽 0 与 65 536 回 0 | `test/run-disp.ps1` |

- `DSP-TOP-VIDPN` 的输入取开发板上的拓扑：扩展、复制、只用第二台三种顺序各输入一遍。
- `DSP-TOP-VIDPN` 用 Pixio 的 EDID 经带链路上限的新入口（600 000 kHz）与旧入口各解析一次，两份模式表都过一遍挑选与去重。
- `DSP-HDMI-P0SW` 的 port0 modes、port0 4k60 与 port0 edid table 三节用 Linkr（256 字节）与 Pixio（384 字节）的真实 EDID 与开发板实测的两组接管快照。`DSP-HDMI-P0SW` 的期望条数：Linkr 11 条、去重后 10 条；Pixio 12 条、去重后 10 条；开关为 297 000 时 Pixio 8 条、去重后 7 条。

## 开发板测试

1. 装包并重启开发板，两个口都接显示器。

   结果：日志有 `disp.vidpn: target 1 mode list: …` 与 `disp.vidpn: target 0 mode list: …`；`is supported` 的结束行是 `supported 1`、不带 `rejects:`；`commit` 行带 `target mask 0x3`。

   目标 2（DP）没接时另有两行：`disp.vidpn: target 2 mode list is empty: target 2 (displayport) is reported but not connected (Tgt[2].Connected 0, PortMask 0x7; later ones of this reason are not logged)`；系统送含目标 2 的候选路径时是 `disp.vidpn: is supported: path 2->2 rejected: target 2 (displayport) is reported but not connected (PortMask 0x7); status 0xc01e0306 (later ones of this reason are only counted)`，结束行的 `rejects:` 带 `target 2 not connected 次数`。两个 HDMI 口的行与改前相同（`target mask 0x3`、`supported 1`）。

2. 运行 `tools/board/display-topo.ps1 -Mode extend`，再切 `-Mode clone`、`-Mode extend`、`-Mode single -Target 1`。

   结果：每次 `VERIFY ok`，没有 `W disp.vidpn: commit` 行。扩展切复制时先有一行 `commit: source 1 is not in the new topology (path count status 0xc01e0339), handled as source off: target mask 0x1 -> 0x0`，返回 `0x00000000`；随后 `target mask 0x3`。

   目标 2（DP）接着时 `-Mode query` 的摘要里多一行 `rk target 2: available=True …`，没有目标 2 时写 `rk target 2: not present in QDC_ALL_PATHS …`；`-Mode extend -Targets 0,1,2` 交三条路径（目标 1、目标 0、目标 2 依次在 `(0,0)`、`(Width,0)`、`(2*Width,0)`），`-Swap` 只对调目标 0 与目标 1 的源号。本项在目标 2 的模块文档里另有判据，见[显示目标接入 › 测试](../../../usbc-dp/output/target/testing.md)。

3. 运行 `tools/board/display-mode.ps1 -Width 2560 -Height 1440`，再换回 1920×1080。

   结果：`disp.mode: port 1 commit: requested 2560x1440, applied 2560x1440 clk 241700 khz`；换回时 `requested 1920x1080, applied 1920x1080 clk 148500 khz`。没有 `no … in the target 1 mode list`。

4. 拔掉第二个口的线。

   结果：`commit: source 1 is not in the new topology` 或目标 1 没有提供像素的源时关第二个口的输出；系统只剩第一台显示器，第一个口不受影响。

5. 只改桌面分辨率：运行 `tools/board/display-mode.ps1 -Width 1280 -Height 720`（不带 `-Native`），把第一个口（Linkr）的桌面改成 1280×720，再改回 1920×1080；第二个口（Pixio）在设置页选 1920×1080。

   结果：源 pivot 的那一行是 `enum: path 0->0 … src pivot, pinned 1280x720, tgt added 8 mode(s) first 1280x720 (source size), 2 left out (refresh clash with the source size)`；提交行是 `commit: source 0 1280x720 target 0 mode 1920x1080 scaling 2 (stretched)`（按查明的规则预期选显示器首选的 1920×1080；系统选 `mode 1280x720 scaling 1 (identity)` 同样合格），`display-mode.ps1` 读回的 `target=` 与提交行一致，不是 `1360x768`，Linkr 画面完整。改回 1920×1080（`-Native`）时提交行的 `scaling` 与 `rect` 与改前相同。第二个口在设置页选 1920×1080 时提交行是 `target 1 mode 3840x2160`（加缩放）或 `target 1 mode 1920x1080 scaling 1 (identity)`；改回 3840×2160 时 `scaling 1 (identity)`。
   录同一次操作的 DxgDiagnostics（提供程序 {221d444c-d07e-4fde-b425-15b746cf535b}，关键字 0x200000000080，级别 5），按[设计](design.md#系统挑目标模式与缩放的规则)里 `BML_PACKET` 的布局解开：改 1280×720 那一包的"过了约束的目标模式条数"不小于 2，刷新率约束是 60.00000 Hz。

6. 复制模式下只改桌面分辨率：运行 `tools/board/display-topo.ps1 -Mode clone`，两个口的桌面都是 1920×1080 时看第二个口（Pixio）那条路径。

   结果：Pixio 路径源 pin 在 1920×1080 时的枚举行带 `1 left out (refresh clash with the source size)`（去掉 2560×1440@60.0002）；Linkr 路径（源 1920×1080 是 Linkr 的首选尺寸）不带 `left out`。两侧都 pin 住（源 1920×1080、目标 3840×2160）的那一行 `scaling support 0x06`（改前 0x0e）。目标 1 的提交行是 `target 1 mode 3840x2160 scaling 2 (stretched)` 或 `scaling 4 (aspect)`，两者画面相同，Pixio 画面完整、不变形；目标 0 的提交行与改前相同。

7. 显式指定源模式与目标模式：Linkr 接在第二个口时运行 `tools\board\display-mode.ps1 -Display <第二个口的 GDI 名> -Width 1280 -Height 720 -Target 1920x1080@60 -Scaling centered`（GDI 名取 `-Query` 里 `target=1` 的那条）：源 1280×720、目标 1920×1080、路径缩放 centered。两侧宽高比相同时驱动报的缩放支持位是 `0x06`（centered、stretched），不含 aspect，所以不用脚本缺省的 `aspect`。不用 stretched：脚本先以 `ChangeDisplaySettingsEx` 把源换成 1280×720，系统这时自己就选目标 1920×1080 加 stretched，脚本读到路径已是所要的组合便写 `nothing to set`，不走显式提交（开发板实测）；centered 不是系统自选的缩放，脚本必须以 `SetDisplayConfig` 交出目标模式与缩放。切片 `DSP-TOP-VIDPN:target-scale` 先存拓扑、最后按存档恢复。

   结果：`target supply:` 行（脚本交出组合时）或 `target before:` 行（系统改源模式时已经给出这个组合、脚本写 `nothing to set` 时）的源模式是 1280×720、目标模式是 1920×1080、总尺寸 2200×1125、像素时钟 148 500 000、`scaling=2`，`RESULT` 行的 `after=` 是读回的 1280×720、`target=1920x1080@60`、`failed=no`。提交行是 `commit: source <n> 1280x720 target 1 mode 1920x1080 scaling <值> (centered)`。画面：1280×720 的桌面居中显示在 1920×1080 里，四周黑边。

   不用 Linkr 的 1360×768（85500000/1424640，60.01516 Hz）作目标：源 pin 在 1280×720 时，它与同尺寸的 720p60 整数赫兹相同、有理数刷新率不同，枚举按"刷新率与同尺寸时序冲突"一条把它从目标模式集去掉（判读要点的 `left out (refresh clash with the source size)`，做法见 [design.md](design.md)），系统验证这一组合时回 `ERROR_BAD_CONFIGURATION`，允许改动时改成 1280×720 目标。1920×1080@60 是显示器的首选时序，刷新率与 720p60 同为 60/1，不在去掉之列。被协同枚举去掉的时序只是不在那次枚举里报，模式表与 `IsSupportedVidPn` 不变；失败时记下 `SetDisplayConfig` 的返回值与同一次的 `is supported` 行。

判读要点：

- `enum: path … rot … src … tgt … desktop …` 行里，单路径的源模式与目标模式同尺寸，桌面尺寸按角度对换；行末的 `scaling support` 是本次报告给系统的缩放支持位，源与目标都没 pin 时应是 `0x0f`（模式集里同宽高与不同宽高的组合都有；第一个口开关为 0 时目标 0 的路径是 `0x01`）。
- `disp.vidpn: target 1 mode list: … reported <n> after dedup …` 的 `reported` 是去重后的条数；`after dedup` 前后条数不同说明详细时序与 VIC 并成了同一条。
- `disp.vidpn: target 0 mode list:` 行与目标 1 那一行字段相同，`reported` 是去重后的条数；另写第一条是不是固件模式；内容不变时降为 `D`。Linkr 接第一个口时是 `11 mode(s) from edid (11 pll-usable), reported 10 after dedup, first 1920x1080 clk 148500 khz`。
- 复制时每个接目标的源有一行 `disp.vidpn: commit: source … target … scaling … rect … factors …`：两台显示器取各自的分辨率后，目标 1 的 `scaling` 是 2（stretched）或 4（aspect）（复制源 1920×1080 对目标 3840×2160 宽高比相同，两侧都 pin 住时缩放支持位只报 0x06）、`rect` 是整幅目标有效区、因子按倍率算；目标 0 也按自己的路径缩放（复制源的桌面取 1080p、目标 0 是 4K 时 `scaling` 是 4，反之是 1）。缩放不可行时提交返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`，该行写明路径、缩放、两侧尺寸与拒因。
- 系统开机时直接恢复保存的拓扑，`recommend functional` 行可以不出现；这不表示推荐入口有问题。
- 源已 pin 时 `tgt added … first WxH` 之后的括注：`(source size)` 表示第一条（首选）是与源同尺寸的时序；`(no source-size mode)` 表示表里没有同尺寸的时序，系统会缩放。系统不读首选标记，出现 `(source size)` 而提交行的目标模式不等于源属正常；目标模式既不是源尺寸也不是显示器首选时，查同一次的 `BML_PACKET` 里刷新率约束与过了约束的条数（规则见 [设计 › 系统挑目标模式与缩放的规则](design.md#系统挑目标模式与缩放的规则)）。
- `left out (refresh clash with the source size)` 是源已 pin 时因刷新率与同尺寸时序冲突而没报的目标时序条数；源是首选尺寸（原生分辨率）时不会出现。显示器首选的那条时序不计入（Linkr 源 1360×768 时 1920×1080@60 仍在表里）。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-TOP-VIDPN[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列 `driver/dispout_vidpn.c`（全部 VidPn DDI、两个口的模式表、提交记账）与纯函数所在的 `driver/dispout_calc.c`。`dispout_vidpn.c` 同时是[时序提交新接口](../set-timings/README.md)与复制模式的文件，`dispout_calc.c` 是显示各模块共用的纯函数文件，它们的改动同样让本模块的读数变旧。`dispout.h` 与 `dispout_regs.h` 是共用头，`test/` 下的单测，切片用的 `tools/board/display-mode.ps1` 与 `tools/board/display-topo.ps1` 是各模块共用的板上脚本，都不写进来。

`target-scale` 是"开发板测试"第 7 步的动态化切片，不带 `Attended`：`setup` 一步从 `gpudiag.ps1 ports`、`display-mode.ps1 -Query` 与 `-ListModes` 动态选出活动 HDMI 目标的原生（preferred）模式及最大一个较小同宽高比同刷新率逐行源模式，不写死目标号、1280×720 与 1920×1080（无匹配组合时停在 `setup` 并列出读数）。两张 Linkr 截图只记录，判定取脚本的 `target supply` 或 `target before` 行与 `RESULT` 行、内核日志的提交行与拓扑恢复的读回，预算 60 s，自动批次收它；前提是有活动 HDMI 目标与已登录的控制台会话。第 1～6 步还没有写成切片。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `target-scale` | 切片 | `DSP-TOP-VIDPN:target-scale` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1515 | 开机恢复保存的拓扑，第一次提交是一条 `0->1` 路径；`is supported` 全是 `supported 1`，`enum` 的源模式与目标同尺寸，桌面尺寸按角度对换 |
| 2026-10-23 | 0.0.1023.1208 | 扩展、复制、只用第二台三种拓扑都切成功；扩展切复制时去掉源 1 的提交按关源处理并返回成功，随后进复制 |
| 2026-10-29 | 0.0.1029.1713 | Pixio 接第二个口时模式表按 EDID 建；同一宽高的详细时序与 VIC 并成一条，系统按刷新率选中对应模式 |
| 2026-10-30 | 0.0.1030.33 | 第一个口的模式表按已验四档与固件时序建；固件点成 640×480 时表为空，接上 Linkr 后首选 1080p60，系统看得到 1080p60 |
| 2026-11-01 | 0.0.1101.2156 | 主机单测：目标 0 的模式表与目标 1 同一条规则，两张表按宽高与整数刷新率逐条相同（固件模式排第一的差异除外），`HdmiMaxPixelKhz` = 297 000 时没有 4K60；有 EDID 模式表的目标都按对齐的去重列表报告。未上板 |
| 2026-11-18 | 30.0.1118.6 | 只用第一个口、桌面改 1280×720（不交目标模式）：系统提交目标 1920×1080 加拉伸（`scaling 3`，两者宽高比相同），不再是 1360×768；画面铺满、完整。源 1280×720 的枚举去掉 2 条与同尺寸时序刷新率冲突的目标；同时录的 DxgDiagnostics 里路径的刷新率约束是 60.00000 Hz，8 条目标有 2 条满足约束。改回 1920×1080 时提交行与改动前相同。第二个口作主屏：桌面 2560×1440 时提交 3840×2160 加拉伸，改回 3840×2160 时为 `scaling 1`。两个口在原生尺寸时枚举都不去掉目标。复制模式：第二个口那条路径去掉 1 条，缩放从按宽高比放大变为拉伸（两者宽高比相同）；第一个口那条路径不去掉 |
| 2026-12-05 | 30.0.1205.343 | 第 7 步通过（切片 `DSP-TOP-VIDPN:target-scale`，Linkr 接第二个口）：`target supply:` 源 1280×720、目标 1920×1080、总尺寸 2200×1125、像素时钟 148 500 000、`scaling=2`；提交行 `commit: source 0 1280x720 target 1 mode 1920x1080 scaling 2 (centered) rect (320,180,1280,720)`；`RESULT` 读回 1280×720、`target=1920x1080@60`；截图是居中的 1280×720 桌面、四周黑边；拓扑按存档恢复，内核日志没有 E 行。同包先按 stretched 运行时系统自选了同一组合，脚本写 `nothing to set`，没有走显式提交 |
