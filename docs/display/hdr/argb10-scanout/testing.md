# 10 位主表面扫描的测试

本文件列 10 位主表面的主机单测、覆盖哪些取值，以及开发板判据。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
pwsh -NoProfile -File test\run-core.ps1
```

结果须为 `SELFTEST-DISP: PASS` 与 `SELFTEST-CORE: PASS`，`hosttest_disp`、`hosttest_mpo`、
`hosttest_core` 都是 0 FAIL。

### `DSP-PRES-IFLIP flipalloc`（`test/hosttest_core.c`）

翻页按分配核对的 10 位用例（`TestFlipAlloc`）：

1. 1920×1080、格式 31、AFBC、行距 7680（Wb = 120 × 64）：CLUSTER1、CLUSTER2 桌面与 CLUSTER3 叠加窗口都放行。
2. 同一个分配、提交模式 22：放行。
3. 同一个分配、桌面窗口 ESMART2：降级，原因码 `RKG_DISP_DFLIP_R_10BIT_WINDOW`，原因名
   `10-bit afbc needs a cluster window`。
4. 同一个分配改成线性布局：降级，原因码 `RKG_DISP_DFLIP_R_10BIT_LINEAR`，原因名
   `10-bit linear cannot be scanned`。
5. 格式 35、线性：同一个原因。
6. 窗口号 0（未知）：按非 Cluster 降级。
7. 原有的 8 位用例一条不删：宽、高、行距、格式各差一点，旋转，记录未填，入参为空。

### `DSP-MPO-CHECK check`（`test/disp/mpo_check.c`）

第 3 版核对的 10 位与 AFBC 平面用例（`TestMpoCheck`）：

1. 单平面、层 0、CLUSTER2 桌面、格式 31、AFBC、源矩形整幅 1920×1080：放行。
2. 同一个平面改成线性布局：拒，字段 `Format`、取值 31，原因 `10-bit linear cannot be scanned`。
3. 格式 35：拒，字段 `Format`、取值 35，同一个原因。
4. 31 加 AFBC、桌面 ESMART2：拒，字段 `Format`、取值 31，原因 `10-bit afbc needs a cluster window`。
5. 8 位 AFBC、桌面 ESMART2：拒，字段 `window for the layer`、取值 `ESMART2`，原因
   `an afbc plane needs a cluster window`。
6. Cluster 桌面上的 AFBC 平面：源左 16、源上 8、源宽 1919、源高 1079 各拒一次，字段与取值分别是
   `SrcRect.left` 16、`SrcRect.top` 8、`allocation width` 1920、`allocation height` 1080。
7. 布局值 2：拒，字段 `allocation layout`、取值 2。
8. 叠加平面（层 1、CLUSTER3）格式 31 加 AFBC、源矩形整幅 1920×1080：放行；只取分配里 100×100 的一块：
   拒，字段 `allocation width`、取值 1920。
9. 两屏扩展的原值（源 0 对 CLUSTER1、源 1 对 CLUSTER2）把两个桌面平面换成格式 31 加 AFBC：放行；
   源 1 改成线性 31：失败源 1、整次调用的平面 1、字段 `Format` 取值 31，原因
   `10-bit linear cannot be scanned`。
10. 颜色空间 12、14 与 `0xFFFFFFFF` 各拒一次（本批平面只收 SDR 的 0）；输出色彩空间 0 与 12 的
    判据不在本节。
11. 原有的 21、22、32 格式、窗口、矩形、倍率、旋转、翻转、混合、颜色空间、拉伸质量、白点用例一条不删。

### `DSP-HDR-HDR10 hdr source mode`（`test/hosttest_disp.c`）

打开 HDR 时的源模式像素格式（`TestHdrSourceMode`，`test\run-disp.ps1`）：

1. 两份板上 EDID 现场算链路能力位：Pixio `0x6`、Linkr `0x0`（与开发板实测的 `link info: target 1 caps 0x6`、
   `target 0 caps 0x0` 相同）。
2. `RkgDispCalcHdrSourceFormat`：`HdrCaps` 取 0、1、2、`0xFFFFFFFF`，`SetTimings` 取 0、1，能力位取 0、2、4、6，
   全部组合里只有 `HdrCaps` 1、`SetTimings` 非 0、能力位含 4 时回 31；板上开关下 Pixio 回 31、Linkr 回 0。
3. `RkgDispCalcCommitSourceFormatOk`：21（开发板实测提交行的 `fmt 21`）与 22 在任何开关下都收；31 只在两个开关都满足时
   收；`D3DDDIFMT_UNKNOWN`（0）、35、113、20 与 `0xFFFFFFFF` 在两个开关都满足时也不收。
4. `RkgDispCalcCommitScanFormat`：31 记成 21；21、22、35、0 与 `0xFFFFFFFF` 原样。

源模式集真的多出 31、提交行写出 `pinned fmt 31` 在 DDI 层，不进电脑单测，归开发板判据。

### 桌面窗口的来源（`DSP-SCAN-PORT0 port0 desk switch`，`test/hosttest_disp.c`）

接管走哪条路（`RkgDispCalcPort0DeskTakeoverHow`）与两个窗口都关着时移记录的判定（`RkgDispCalcPort0DeskClosedPlan`），
`TestPort0DeskSwitch` 末尾一组。输入取开发板实测（Pixio 接第一个口冷启动：快照 `dsp_ctrl` `0x0000000f`、PHY0 结论 DARK、
`DeskCluster` 3、固件扫描地址 `0xe74d0000`、快照的 Cluster 与混合器项齐全；对照为 GPU 设备重启后再接管，PHY0 结论
EXACT）：

1. 冷启动：`RkgDispCalcPort0TakeoverStandby` 回 1、`RkgDispCalcPort0NotScanning` 回 1，接管走 `CLOSED`；移记录的判定回
   `OK`、原因为空。记录是 CLUSTER2、第二个口是 CLUSTER1 时 `RkgDispCalcAfbcScanout` 回 1（硬件标志带 `0x8`，即 `0x25f`）；
   第一个口是 ESMART2 时回 0、坏口为 0（`0x257`）。
2. 对照（EXACT）：接管走 `LIVE`，当场换窗的计划回 `OK`。
3. 桌面窗口为分页关掉（VP2 在出帧或不出帧）、`dsp_ctrl` 带待机位（`0x8000000f`）、PHY0 结论 NOCLOCK：都走 `CLOSED`。
   PHY0 结论 UNREAD：`dsp_ctrl` `0x0000000f` 时要等一次提交位（`RkgDispCalcPort0TakeoverProbe` 回 1），DARK、EXACT、NOCLOCK
   与带待机位的 `0x8001000f` 不等；等到提交位自清时判出帧、走 `LIVE`、当场换窗的计划回 `OK`；等不到或没等时判不出帧、走
   `CLOSED`；`RkgDispCalcPort0TakeoverWhy` 对两种结果给不同的原因串，带待机位时为 `dsp_ctrl has the standby bit`。
   分页恒等不了时关桌面窗口等不等提交按 `RkgDispCalcPort0NotScanning`：冷启动（不带待机位、DARK）回 1，不等；EXACT 回 0，等。
4. 点亮按 CLUSTER2：记录是 CLUSTER2 时关窗口的两笔是 CLUSTER2 的 `WIN_CTRL0` 与 `CLUSTER_CTRL`；不出帧、两位都是 0 时关窗口
   的做法回 `SKIP`（一笔不写）；第 6 步的判定回 `STATE`（不再移动）。
5. 缩放规则：记录是 CLUSTER2 时窗口类别是 Cluster；768×432 拉伸到 3840×2160（倍率 5）不在支持位里、路径核对不过；开发板
   实测的 1920×1080 拉伸到 3840×2160（倍率 2）在支持位里、路径核对通过。
6. 整组写回把记录移回 ESMART2 之后第 6 步：回 `OK`。
7. `DeskCluster` 2 与 0：回 `OFF`、原因为空（缺省桌面，不写日志）。
8. 没接管、没快照、快照缺 Cluster 项：分别回 `NOTAKEN`、`NOSNAP`、`NOCLUSTER`。
9. CLUSTER2 电源域关着：回 `POWER`，原因 `the cluster2 power domain is off`。
10. 记录是 ESMART0：回 `STATE`。
11. 第 6 步缩放核对不过（`ClusterScale` 为 `RKG_DISP_SCALE_REJ_LIMIT`）：回 `SCALE`，原因 `the cluster2 window cannot do
    the scaling of this window geometry`；电源域同时关着时先回 `POWER`。

第 6 步搬窗前的缩放核对（`RkgDispCalcScaleGeomFits`，同一组之后）：几何按第 0 步的做法以 ESMART 类算
（`RkgDispCalcPort0Geom`），再按 CLUSTER 类核对；同时核对按 CLUSTER 类报的缩放支持位（`RkgDispCalcScaleSupport`）含这条
路径正好在移窗的格里成立。

| 源 → 目标有效区 | 缩放 | 倍率 | 核对 | 第 6 步 |
|---|---|---|---|---|
| 1920×1080 → 3840×2160（开发板实测：GPU 设备重启后复制模式提交的 `commit:` 行） | STRETCHED | 2 | OK | 移 |
| 1920×1080 → 1920×1080（开发板实测：同一行目标 1） | IDENTITY | 1 | OK | 移 |
| 960×540 → 3840×2160 | STRETCHED | 4（Cluster 上限） | OK | 移 |
| 1024×768 → 3840×2160（矩形 2880×2160） | ASPECTRATIOCENTEREDMAX | 2.8 | OK | 移 |
| 768×432 → 3840×2160 | STRETCHED | 5 | `REJ_LIMIT` | 不移（`SCALE`） |
| 480×270 → 3840×2160 | STRETCHED | 8（Esmart 上限） | `REJ_LIMIT` | 不移（`SCALE`） |
| 3840×2160 → 640×360 | STRETCHED | 缩小 6 | `REJ_LIMIT` | 不移（`SCALE`） |

移窗的几格另核：按 CLUSTER 类计算的计划与按 ESMART 类算的逐字段相同（计划的数值与窗口类别无关）。拒绝格：空几何与计划
不是 OK 的几何回 `REJ_PARAM`；计划与按其矩形重算的不一致（改动横向因子）回 `REJ_MISMATCH`。

写组的执行（层序与关窗位、不出帧时只写影子寄存器、出帧时提交确认才改记录）在 DDI 层，归开发板判据第 6 项。

### 选段（`KMD-MEM-ALLOC allocseg`，`test/hosttest_core.c`）

`RkgDispCalcAllocSegPlan` 对格式 31 的两档：AFBC 占光圈段、`Demoted` = 0；线性降回普通共享段、
`Demoted` = 1。8 位三种格式线性与 AFBC 都可扫描。原有用例一条不删。

## 开发板判据

10 位主表面只在 HDR 打开后出现。判据：

1. 用缺省配置，不用写开关：`HdrCaps`、`SetTimings` 与 `Mpo` 都缺省为 1，`DeskCluster` 没写时跟着 `Mpo` 取 3，AFBC 主表面缺省打开。
   三项中任一项被关掉时本判据不成立：`HdrCaps` 或 `SetTimings` 写了 0；存在 AFBC 的关闭写法（环境变量 `RK_UMD_AFBC_PRIMARY`
   为 `0`，只对设了它的进程生效），或内核经适配器私有信息报告某个口的桌面窗口不是 Cluster 窗口（用户态按线性建主表面，
   见[Cluster 窗口写表的设计](../../mpo/cluster-afbc/design.md)"桌面不在 Cluster 时用户态退回线性"）。
   内核日志里目标 1 那条路径的 `enum:` 行带 `(<m> size(s) also in fmt 31 for hdr, up to <宽>x<高>)`，`m` 等于这一行的模式数的一半；目标 0
   （Linkr）的 `enum:` 行不带这一段；SDR 下的提交行仍是 `fmt 21`、不带 `pinned fmt 31`。
2. `advcolor.ps1 -Set on -Target 1` 之后，内核日志有一行 `commit: source 0 … fmt 21 (pinned fmt 31, the 10-bit hdr
   source mode; …)`，紧接着 `set timings:` 一行目标 1 的色彩空间是 12；目标 1 的桌面窗口是 10 位 AFBC：窗口格式 3、
   AFBC 格式码 `0x12`（`gpudiag rphys` 读 CLUSTER1 `WIN_CTRL0` `0xFDD91200` = `0x00004007`：`[5:1]` = 3、bit14 = 1；
   `AFBCD_CTRL` `0xFDD9126C` = `0xC8`）；降级与拒绝 0 行。`[5:1]` 读到 0 而 `AFBCD_CTRL` 是 `0xC8` 时，是执行写表时使能笔
   盖掉了格式码（见[Cluster 窗口写表的设计](../../mpo/cluster-afbc/design.md)"写表的执行"）。
3. `gpudiag` 的翻页计数里 `downgrade_10bit_linear` 与 `downgrade_10bit_window` 都是 0。
4. 关 HDR（`-Set off`）后回到 8 位 AFBC 桌面，提交行回到不带 `pinned fmt 31` 的 `fmt 21`，两个 10 位降级计数仍为 0；
   `0xFDD91200` 回到 `0x00000001`、`0xFDD9126C` 回到 `0xD4`。
5. 若日志出现 `10-bit linear cannot be scanned` 或 `10-bit afbc needs a cluster window`，按行里的源、
   分类、提交模式与分配的宽高/行距/格式/布局、窗口记录判断是布局还是窗口类别不对。
6. Pixio 接第一个口冷启动（固件不让 PHY0 出像素时钟，快照行 `phy0 is not driving a pixel clock`）：
   - 内核日志接管一段有 `disp: port 0 takeover scan state: vp2 is NOT scanning out (the phy0 snapshot says phy0 drives
     no pixel clock; … cfg_done probe not needed …)`、`port 0 desktop record moved to cluster2 (takeover): port 0 is not
     scanning …` 与 `disp: port 0 desktop window 6 at the takeover (vp2 is not scanning out): the record moved to
     cluster2, esmart2 and cluster2 are both closed …`，没有 `port 0 desktop switch skipped
     (takeover)` 与 `port 0 desktop stays on esmart2`；本次启动第一行 `qai: afbc scanout` 是 `1`，整份日志没有
     `qai: afbc scanout 0: port 0 desktop window 8`（见[设计](design.md)"dwm 何时读到标志"）。
   - 第一次提交点亮第一个口之后，`port 0 layer: CLUSTER2 closed` 一行在，第一笔翻页之后 Pixio 有画面（看一次），
     没有 VOP2 页错误行；没有叠加平面时 `gpudiag rphys` 读 ESMART2 `REGION0_CTRL`（`0xFDD91C10`）的 bit0 为 0。
   - 第二个口第一次改层序的 `layer order on port 1 (vp 1)` 一行是 I：VP2 点亮之前写 `earlier layer order of another vp
     written over (pending cfg_done 0x0, not waited for 0x4 …, waited 0 us)`，没有 `TIMEOUT waiting for it`。
   - 快照判 PHY0 没读全（结论 UNREAD）的那次开机：`takeover scan state` 一行写 `cfg_done probe cleared` 时随后是
     `port 0 desktop switch -> cluster2 (takeover)`（当场换窗，固件画面不黑）；写 `cfg_done probe TIMEOUT` 时随后是只移记录
     的两行。
   - Pixio 那条路径的 `enum:` 行带 `also in fmt 31 for hdr`；dwm 的 D3D 用户态驱动日志 `afbc primary` 一行的
     `kernel hw flags` 是 `0x25f`（带 `0x8`）；`advcolor.ps1 -Set on -Target 0` 之后 `activeColorMode=HDR(2)`。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | 30.0.1109.1019（2026-11-09 10:19，out\20261109-101943，未上板） | 主机单测 `DSP-PRES-IFLIP flipalloc` 53 ok、`DSP-MPO-CHECK check` 101 ok，0 FAIL；板上未验证 |
| 2026-11-08 | 30.0.1109.2126 | HDR 打开后 DWM 建了 10 位 AFBC 主表面（1920×1080、格式 31、行距 7680），没有降级与拒绝行；CLUSTER1 读回 `WIN_CTRL0` = `0x00004001`（`[5:1]` = 0，不通过）、`AFBCD_CTRL` = `0xC8`（通过）。原因在写表的执行，改法与单测见 `DSP-MPO-AFBC cluster afbc`；改后板上未验证 |
| 2026-11-10 | 30.0.1110.405 | 通过：`advcolor.ps1 -Set on -Target 1` 后 `activeColorMode=HDR(2)`；CLUSTER1 读回 `WIN_CTRL0` = `0x00004007`（`[5:1]` = 3）、`AFBCD_CTRL` = `0xC8`，日志 `dither on port 1 (vp1): wire 8 bit, scan 10 bit (cluster1 win_ctrl0 0x00004007)`；`TEST hdr10 PASS`；翻页的拒绝与降级计数都是 0（`rejected=0`、`flip_downgraded=0`）。关回 SDR 后 `WIN_CTRL0` = `0x00000001` |
