# 色彩变换矩阵的测试

本文件写色彩变换矩阵的主机单测与验证记录。矩阵的合成方法见 [design.md](design.md)，系统与硬件的事实见 [platform.md](platform.md)。

## 主机单测

纯函数在 `driver/dispout_ctm_calc.c`，原型与类型在 `driver/dispout_ctm.h`；测试在 `test/hosttest_ctm.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

| 组 | 覆盖什么 |
|---|---|
| `DSP-HDR-CTM ctm check` | 类型 0（`UNINITIALIZED`）与 1（`DEFAULT`）各输入一遍；类型 2、3、5 与 `0xFFFFFFFF`；`DataSize` 0、49 203、49 204、49 205；空指针；检查顺序为类型 → 数据指针 → `DataSize` |
| `DSP-HDR-CTM ctm matrix` | 单位矩阵、通道轮换（R←G、G←B、B←R）、全通道 × 0.5、偏移列非 0、`ScalarMultiplier`；NaN、正负无穷拒绝并回出坏元素的字号（矩阵第 4 个字、`ScalarMultiplier` 第 12 个字）；负数（-0.5）、大于 1（1.5、`ScalarMultiplier` 2.0）解成有符号 S15.16；32 767.5 是范围内最大的半步，±32 768 拒绝；-0.0；空指针；拒绝时输出一个字段都不写 |
| `DSP-HDR-CTM ctm table3d` | 9×9×9 与 17×17×17 两种网格的八个角点与中心点逐值核对；单位矩阵、通道轮换、全通道 × 0.5、偏移列非 0；BT.2020 到 BT.709 的线性 RGB 矩阵（含负系数与大于 1 的系数，ITU-R BT.2087）在纯红、纯绿与 (0.5, 1, 0) 三点按有符号求值后夹到 [0, 1]；ScalarMultiplier 2.0 与 -1.0；项索引与打包（含奇数项的最后一项）；缓冲字数；越界网格 |
| `DSP-HDR-CTM ctm table1d` | 恒等 1D 表降为恒等 1024 项表；采样点 0、1、255、256、511、1023；全 0.5；被取到的分量是 NaN、-Inf、1.25 时拒绝且输出不变；未被取到的项不影响结果；空指针 |
| `DSP-HDR-CTM ctm identity` | 矩阵、`ScalarMultiplier` 与 1D 表三项分别改坏，恒等判定都返回 0 |
| `DSP-HDR-CTM ctm snapshot` | 3D 表控制寄存器的偏移 +0x10 与 +0x20、位 0 与位 2；写回值清两位、保留其它位，表开着时取的快照写回后表关闭；开发板实测的关表读回 `0x00000210` 原样保存、`0x00000215` 写回 `0x00000210`；板上实测 VP2 `DSP_CTRL` 读回 `0x0000000F`，这一项不由本模块改写 |
| `DSP-HDR-CTM ctm port action` | 口不在出帧（待机或没有像素时钟）时装表只记待装，结果码 `STANDBY` 归为成功；关表请求在表开着时记待装、表关着时不动；出帧的口装表都写寄存器。厂商写序：装表一笔把 `0x210` 写成 `0x215`、表开着时的 `0x215` 不先关；提交之后只清更新位（`0x215` → `0x211`）；读回 `0x215` 合格、`0x211`（更新位没了）不合格——更新位不自清，缺它就是没落进影子寄存器；位 0 或位 2 缺一个都不合格。开发板实测的读回 `0x315`（写 `0x215`，写前第一个口 `0x210`、第二个口 `0x211`）合格：位 8 不参与比较；读回 `0x214`（使能位没有读回）不合格；位 8 置起而位 9 丢失（`0x105`）或多出位 7（`0x295`）仍不合格；清更新位按写入值 `0x215` 算得 `0x211`，不含位 8。结果码归类：装上、同一内容、已关、待装为成功，缓冲、窗口不可用与开关为 0 为不支持，其余为失败 |
| `DSP-HDMI-P0SW snap`（`hosttest_disp`） | 开关 `ColorTransform` 为 0 时项表仍为 84 项、下标与内容与起点相同；为 1 时 85 项，正向 30 是 VP2 槽 16 的 3D 表控制寄存器（`0xE10`，整字），HDMI 与窗口块各后移一位，提交点从倒序 71 移到 72；保存值清两位使能（`0x00000005` → 0、`0x0000000F` → `0x0000000A`），当前值两位都开着时写回值为 0；板上 `DSP_CTRL` `0x0000000F` 不受这一项影响 |
| `DSP-HDR-CTM default`（`hosttest_disp`） | 开关的缺省值取 `driver/dispout_regs.h` 的 `RKG_DISP_DEF_COLOR_TRANSFORM`：没写为 1，写 0 为 0，写 1、2 与 `0xFFFFFFFF` 为 1。没写时项表 85 项、VP2 块 17 项、`0xE10` 恰好出现一次、提交点在倒序 72，类型 4 可用；写 0 时项表 84 项、没有 `0xE10`、提交点在倒序 71，类型 4 返回不支持 |
| `DSP-CLR-RAMP gamma ramp`（`hosttest_disp`） | 类型 4 在开关为 1 时 `DataSize` 49 204 与数据指针可用；开关为 0、`DataSize` 49 203 与 49 205、空指针各拒绝一次 |
| `DSP-TOP-ROT path fields`（`hosttest_disp`） | VidPn 路径的类型 4 在开关为 1 时接受，为 0 时按 Gamma 拒绝；类型 5 始终拒绝 |
| `DSP-CLR-RAMP target gamma`（`hosttest_disp`） | 类型 4 的处置计划：3D 表不可用的口返回 `NO_CTM` 并清输出；有 3D 表时装到目标口；目标未连接时只存 1D 表；恒等矩阵时两张表都关 |
| `DSP-HDR-CTM ctm preset`（`hosttest_disp`） | `kmtprobe ctm` 的三个预设：单位矩阵、通道轮换、全通道 × 0.5；`ScalarMultiplier` 为 1.0；1D 表从 0.0 到 1.0 且递增；非法预设与空缓冲不写 |

结果（`test
un-disp.ps1` 的末行 `SELFTEST-DISP: PASS`）：`hosttest_ctm` 119 条、`hosttest_disp` 6 364 条、`edid_test` 2 108 条、`hosttest_mpo` 1 413 条、`hosttest_ddcci` 70 条全过，其中 `DSP-HDR-CTM default` 13 条。

## 开发板测试

接线：第一个口接 Pixio 显示器，判据读屏幕主色（手机拍照或用 `paint-screen.ps1` 的静止纯色 `0x203040` 后目视/取样）；第一个口的 Linkr 采集链路目前坏着，因此本节判据都不要求采集器，有采集器时按截图判读。可见画面：静止纯色 `0x203040`，每条 `kmtprobe ctm` 各使整屏色调变化一次，相隔 3 秒；画面不闪烁。

缺省（注册表没有 `ColorTransform`）的判据：

1. 启动日志有一行 `disp: ColorTransform 1 (default): …`，另有一行 `qai: color transform caps 0x7: ColorTransform 1, …`。
2. 第一个口快照的计数行读到 85 项，`vp2` 数为 17。
3. 屏幕放纯色 `0x203040`，依次运行 `kmtprobe ctm 0 1`、`kmtprobe ctm 0 2`、`kmtprobe ctm 0 0`，每条之后等 3 秒读一次屏幕主色。三次的主色与开发板实测值 `[51, 68, 34]`、`[18, 25, 31]`、`[33, 49, 62]` 每通道差不超过 8；三行 `CTM` 输出的 `status` 为 0，`readback` 与预设相符。
4. 最后一条之后，第一个口的 3D 表控制寄存器（`0xFDD90E10`：VOP2 基址 `0xFDD90000`，VP2 块 `0xE00`，块内偏移 `+0x10`）位 0 与位 2 为 0；开发板实测读回 `0x00000210`。

关闭的判据。先写 0 并重启 GPU 设备：

```
reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v ColorTransform /t REG_DWORD /d 0 /f
pnputil /restart-device "ACPI\RKCP3005\0"
```

1. 启动日志有一行 `disp: ColorTransform 0 (registry): no 3D LUT buffer, the 3x4 matrix capability is not reported`，没有 `qai: color transform caps` 一行。
2. 第一个口快照的计数行读到 84 项，`vp2` 数为 16。
3. `kmtprobe ctm 0 1` 返回不支持，内核日志有一行 `escape disp_ctm refused: ColorTransform is 0, not 1; target 0 preset 1, nothing written`；画面不变。

做完后删除这个注册表值，再重启一次 GPU 设备。

## 三项待核实的判据

第一条要在板上定性，第二、三条已经按参考定下、板上只做复核；三条都不需要采集器。

### 3D 表与 1D 表的先后

要一组"通道轮换矩阵 + 每通道不同的 1D 表"，预设 0～2 都是恒等 1D 表、判不出来（恒等表与线性矩阵可交换）。预设 3 就是这个输入（`driver/escape.c` 的 `RkgEscCtmPresetOrder`）：`ColorMatrix3x4` 取 R←G、G←B、B←R，`ScalarMultiplier` = 1，`LookupTable1D` 的 R、G 两项取 x、B 项恒为 0（4096 项）。

判据读法一句话：同一份矩阵配每通道不同的 1D 表，两种次序的颜色完全不同——青色底变成大红是 1D 表在 3D 表之前（现实现的建表次序），变成明黄是 3D 表在 1D 表之前（那时要把去 Gamma 折进 3D 表的网格点）。两种结果都是饱和纯色，在场的人不用对色号。工具侧另读 `CTM` 一行的三个出参：`status` 为 0、`table_on` 为 1、`readback` 为 `ok`，说明两张表都当真了；自动化部分见切片 `DSP-HDR-CTM:order-1d-before-3d`（同目录 `board-checks.psd1`），屏幕主色由人读。

1. 第一个口放青色 `0x00FFFF`（R 0、G 255、B 255），`kmtprobe ctm 0 3`，等 3 秒读屏幕主色；工具另打一行 `CTM ORDER preset=3 …`，写着两种次序的期望值。
2. 读回大红 `FF 00 00`：1D 表在 3D 表之前，与现实现一致，按 [design.md](design.md) 的"3D 表与 1D 表的先后"定稿。
3. 读回明黄 `FF FF 00`：3D 表在 1D 表之前，改成把去 Gamma 折进 3D 表的网格点、1D 表填恒等表。
4. 两个都不是时先看 `CTM ...` 输出行的 `readback` 与 `table_on`，再看 `disp.ctm:` 的装表行，确认两张表都当真了。

这两行的判据读的是这一步的内核日志窗口（`board-checks.psd1` 里 `From` 写 `ctm:klog`、`restore:klog`）。驱动按块落盘：环里没落盘的内容到 128 KB 才唤醒落盘线程，另加每秒一次的定时落盘（`driver/log.c` 文件头），所以步骤进程刚退出时这一步最后写的几行可能还在环里。开发板两轮的证据都是这个情形——`20261213-0234` 的 `restore-klog.txt` 只有一行头（`KLOGR from 41766210 of 41766210`，零字节），`20261213-0259` 的窗口只有 3 行前一步留下的 `alloc: describe`（末行时间戳 2367.705，比 `kmtprobe` 的 `create device` 还早）；同一轮里 `ctm` 一步的窗口抓到了装表行，只是落盘线程恰好赶上了。关表本身会打日志：`RkgDispCtmDisable` 在出帧的口上走 `ACT_WRITE`（`RkgDispCtmPortAction`），`RkgDispCtmClearCtrl` 之后写 `disp.ctm: 3D LUT off on port %lu (vp%lu): ctrl 0x%08x -> 0x%08x`，`ctrl` 由 `0x211` 写成 `0x210`，与出参 `table_on=0`、`ctrl=0x210` 一致（不打日志的只有“表本来就没开”的 `ACT_NOTHING` 与开关关掉的 `RKG_DISP_CTM_SWITCH_OFF`）。同一动作在别的轮次里连装表行也整条漏：`20261213` 更早一轮的记录是“日志窗只读到 1 行”，而 `20261213-0259` 那一轮装表行抓到了，可见漏的是窗口而不是某一条路径。

修法在运行器一侧、对所有带内核日志的步骤生效：`tools\board\board-agent.ps1` 的 `run-step` 在步骤进程退出后到收尾排水之间留一个收敛窗（`-KlogSettleMs`，缺省 1300 毫秒，0 关闭），窗口内每 200 毫秒排一次水——见到过新内容之后再连续一个窗口没有新内容就收尾（末尾的行在窗口内落盘时只等约两个窗口），一次新内容都没见到时等满窗口（文件里没有新字节说明不了环里没有没落盘的行，要等定时落盘才写出来）。窗口内写进文件的行走原来那一套增量采集（含 `-KeepHex` 筛 D 级行与开机边界判定）。判据文件不改。

两条期望值的推导（输入 (0, 1, 1)，1D 表 (x, x, 0)，矩阵把 (r, g, b) 变成 (g, b, r)）：1D 在前时先得 (0, 1, 0)、轮换后 (1, 0, 0)，即大红；3D 在前时先轮换成 (1, 1, 0)、再过 1D 表仍是 (1, 1, 0)，即明黄。表里只用到 0 与 1 两个值：1D 表的 x 在 0 与 1 两端是精确的，矩阵是线性的、三线性插值在网格点之间对线性函数没有误差，所以第一个口（17×17×17）与第二个口（9×9×9）读数相同，没有量化口径要讨论。

### 表开着时改缓冲（半张表）

1. 第一个口放纯色 `0x203040`，然后交替运行 `kmtprobe ctm 0 1`（期望 `30 40 20`）与 `kmtprobe ctm 0 2`（期望 `10 18 20`），各 15 次、每次隔 2 秒。
2. 每一帧的主色只能是这两种之一，不出现第三种颜色：半张表的典型表现是同一帧上下半屏两种颜色、或整屏偏色。
3. 换成横向平滑渐变的画面再做一遍：不出现横向接缝（一条台阶边）。接缝意味着扫到那一行时表装载了一半。
4. 每次装表的 `disp.ctm: install on port 0 (vp2): …` 行里 `readback` 为 `0x315`（位 0 与位 2 都在、位 8 由硬件置起）、`update bit cleared` 后为 `0x211`，`InstallCount` 每次加 1。
5. 30 秒内画面不闪烁、不撕裂（P0：1 秒内颜色变化不超过 3 次，这里每次装表一次变化、间隔 2 秒）。

出现第三种颜色或接缝时：按 [design.md](design.md) 的"装表"末段把缓冲分成两块交替，但第一个口一张表已占自管 IOVA 的 10 页、每口只有 13 页，要先放宽这段地址（`driver/dispout_calc.h` 与 VOP 页表，属另一路改动）。

### 更新位不自清（已定，板上复核）

1. 装一次表之后读 `0xFDD90E10`（VOP2 基址 `0xFDD90000`，VP2 块 `0xE00`，块内 `+0x10`）：写前 `0x00000210`、写后读回 `0x00000315`（位 2 仍在，位 8 由硬件置起），驱动清更新位之后寄存器里是 `0x00000211`。
2. 读回没有位 2 时内核日志会有一行 `disp.ctm: … readback …: update bit 2 is not set (it does not self clear)`，随后关表、矩阵留作待装——这是本行改的行为（原来 `0x211` 也算合格）。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | 主机自测 | `hosttest_ctm` 91 条、`hosttest_disp` 3 272 条全过；`DSP-HDMI-P0SW snap` 128 条、`DSP-HDR-CTM ctm preset` 7 条 |
| 2026-12-13 | 30.26.1213.151 | 3D 表与 1D 表的先后（旧预设 3：1D 表 x、x²、x³，纯色 `0x203040`）：第二个口（VP1）`kmtprobe ctm 1 3` 后 Linkr 截帧主色 `8 4 31`（底色 `33 49 62`，关表后回到 `33 49 62`），即 1D 表在前；第一个口（VP2）切片 `order-1d-before-3d` 目读为 `09 04 20`，两色太暗、没有把握。驱动侧 `table_on=1 readback=ok`，内核日志两条装表判据没抓到行（日志窗只读到 1 行）。之后预设 3 改为青底一红一黄，第一个口待新预设复读 |
| 2026-12-13 | 30.26.1213.251 | 新预设 3（青底，1D 在前大红、3D 在前明黄）：第一个口（VP2）目读为大红，1D 表在 3D 表之前，与第二个口一致，次序定稿。切片 `order-1d-before-3d` 驱动侧判据与两条装表日志都过；`restore.off` 判据两轮都没找到 `disp.ctm: 3D LUT off` 一行（出参 `table_on=0`、`ctrl=0x210`，表确已关），待核关表走的是哪条路径；查明是内核日志落盘滞后、不是关表走了不打这行的分支，修在运行器一侧（`board-agent.ps1` 的 `-KlogSettleMs`：步骤进程退出后等一个落盘周期再收尾排水） |
| 2026-12-14 | 30.26.1214.2106、30.26.1214.2137 | 复读：切片 `order-1d-before-3d` 两轮驱动侧判据全过（含 `restore.off`：`-KlogSettleMs` 之后关表那一行读得到了）；第二轮第一个口（VP2）目读为大红，1D 表在 3D 表之前，与定稿一致 |
