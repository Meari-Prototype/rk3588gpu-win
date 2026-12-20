# EDID 读取与解析的测试

主机单测在电脑上运行，不访问开发板。测试文件是 `test/edid_test.c`，被测代码是 `driver/dispout_edid.c`，两者用同一份 `driver/dispout_edid.h`。

DDC 传输（`driver/dispout_ddc.c`）没有主机单测：它要显示上下文与内核的 I2CM 窗口。能单独判的两段都是纯函数：块校验在 `RkgDispEdidBlockOk`，由 `edid_test.c` 覆盖；`0xF4` 的三段取值在 `RkgDispCalcDdcIctrl0`，由 `test/hosttest_disp.c` 的 D57 组覆盖。传输本身要到上板时按 `disp.ddc:` 日志判。

## 运行

```
pwsh -NoProfile -File test\run-disp.ps1
```

`run-disp.ps1` 用 MSVC x64 建 `edid_test.exe`（`/W4 /WX /utf-8`），运行完把输出写到 `test\out\disp\edid_test.txt`；编译有一行警告即失败。`test\run.ps1` 会调它，因此整套主机自测也覆盖本模块。

判据：控制台末行 `edid_test: <N> checks, 0 failures`，退出码 0，编译 0 警告。

## 用例组

| 组 | 覆盖什么 |
|---|---|
| 校验正例 | 四份样本的头、块数（1、2、3 块） |
| 校验负例 | 空指针、截断、基础块与扩展块校验和坏、头坏、声明 255 块、声明 2 块只给 1 块 |
| 单块校验 | 空指针；基础块头与校验和都对；扩展块只核校验和；头坏时块 0 不通过但扩展块仍通过；基础块与扩展块校验和坏 |
| VIC 查表 | VIC 16、95、1 命中的时间参数与极性；97 命中且时钟 594 000；按 Linux 补入的 VIC 91、92、108～116 逐档核时钟、八个边界与极性；117（字符率 1188 MHz）与 121（5120 宽）不命中；隔行的九项逐档核整帧值与隔行位，像素重复的 10 不建模式 |
| 厂商串与结果码名 | 三个厂商 ID 的三字母结果、三个结果码的英文名 |
| 参数检查 | `OutCount` 为空、`Modes` 为空而 `MaxModes` 非 0、截断输入 |
| `g_EdidLinkr`（SAMZHE 样本）全解析 | 信息字段逐项、15 个模式逐字段（第 8 条是 VIC 5 的 1080i60：74 250、1920/2008/2052/2200、1080/1084/1094/1125、隔行）、排序与首选、720x480 由 VIC 2/3 合并 |
| Pixio PX27U Wave（旧入口） | 3 块（第 3 块 DisplayID 跳过）、8 个模式、4K60 594 MHz 被滤、首选落到 1080p60、模式不变量 |
| 构造样本 | CTEST-4K 的 CTA 合并与过滤（扩展块第 0 个 DTD 是隔行，按整帧值收下）、DUMMY 无模式、NATIVE 首选回落到 native SVD |
| 两个 CTA 块 | 块 1 是 VDB{4}，块 2 是 Y420VDB{97}、VDB{native 16} 与空的 Y420CMDB：按块收 SVD 的先后、Y420VDB 的项不带 native、首选落到块 2 的 native SVD、空 Y420CMDB 只覆盖 VIC 4 与 16；块 2 改成修订 2 后它的三个数据块都不读 |
| 输出截断与空指针 | `MaxModes` 小于模式数、`Info` 与 `Modes` 都为 NULL |
| 健壮性负例 | 校验失败时 Info 清零、块数边界、CTA d 越界、数据块越界、修订 2 只收 DTD、DTD 与 SVD 重复时的首选、DTD 合理性与 total 撑大、名称 13 字符不结束 |
| VIC 表自检 | 遍历 0～255，命中 100 档（91 档逐行与 9 档隔行），逐档核不变量、时钟在 25 MHz 与 600 MHz 之间、自反查表 |
| 视频能力块 | Pixio 与 SAMZHE 的 VCDB 存在位与 QY、QS，CTA 头的 YCbCr 444、422 位 |
| 深色能力位 | 三份真实 EDID 的 HDMI VSDB 深色位与 DC_Y444、最大 TMDS 时钟、论坛块的最大字符率；没有 VSDB 与载荷 5 字节两种按 0 记；构造变体覆盖 DC_48BIT |
| 能力块与链路上限 | 新入口的参数检查；Pixio、SAMZHE、第一个口的 Linkr 三份真实 EDID 各过新旧两个入口；DUMMY 按 340 000；十四个构造变体（论坛块形式、SCDC、字符率、VSDB 与论坛块谁更高、两条论坛块、DTD 与 SVD 的宽高上限、VSDB 载荷长度） |
| YCbCr 4:2:0 的能力与模式 | Pixio 的 Y420CMDB {16, 31} 与论坛块的 10/12/16 位 4:2:0 深色位；Linkr 没有 4:2:0；SAMZHE 的 Y420VDB {96, 97} 在开关 `SetTimings` 0 与 1 下的模式表与链路上限；Y420CMDB 位图长度为 0 的构造变体 |
| 确定性模糊 | 20 000 次伪随机 EDID（头与校验和正确、CTA 结构偏置），核输出不变量与首选唯一 |
| DDC 的 `0xF4` 取值（D57 组） | 读、扩展读、写三种操作乘从机 `0x50` 与 `0x54` 乘字节地址 `0x00`、`0x20`、`0xFF` 乘两种原值（板上的 `0x0007FA00` 与 bit 19～1 之外全 1），核对只动 bit 19～1 里该动的三段；另核越界入参不串到相邻段、收尾那笔只清操作位 |
| DDC 的 I2CM 两层与等待（`TestDdcI2cmLayers`） | SCL 计数取开发板实测的 `0x085F085F`；事务开头按"已初始化"标记的动作；标记按驱动次序走一串事件（加载、初始化成功、清除、初始化失败、连续两次清除、不认识的事件）后的值与下一次事务开头的动作；字节状态 `0x1`、`0x2`、`0x4`、`0x5`、0 与高位之后的动作；等完成位的两段 `RkgDispCalcDdcWaitStep`：0、开发板实测的单字节 400 µs 与 EDID 最慢一字节 630 µs 都在忙等段，2000 µs 起睡眠，20000 µs 起超时 |

### 能力块与链路上限这一组判什么

- Pixio 的新入口结果：链路上限 600 000 kHz、来源论坛块，第一条是 3840×2160 594 000 且为首选，含 VIC 96 的 4K50 与 2560×1440 的 497 760，没有超过 600 000 kHz 的模式。
- SAMZHE：上限 300 000 kHz（来源记 VSDB），不上报 4K50/60；模式表与旧入口逐项相同。
- 第一个口的 Linkr：上限 340 000 kHz，模式与旧入口逐项相同；VSDB 载荷只有 5 字节，因此没有最大 TMDS 字段。
- 没有能力块的 DUMMY 也按 340 000 kHz、来源 `NO_CAP`。
- 论坛块形式与字符率的五个变体都在真实 EDID 的副本上改字节并重新计算那一份的校验和：改成 HF-SCDB 形式（结果与 HF-VSDB 形式逐项相同）、`SCDC_Present` 清 0（上限 340 000，首选落返回 1080p60 的 DTD）、字符率字节 `0x64`（上限 500 000：4K60 滤掉、2560×1440@120 保留）、`0x44`（上限 340 000）、`0xFF`（夹到 600 000）。
- 论坛块的候选上限只在高于 VSDB 那条的结果时才覆盖：VSDB 300 MHz 加论坛块 200 MHz（字符率字节 `0x28`）、VSDB 300 MHz 加字符率 0（缺值）两条都保留 300 000 kHz 与来源 `VSDB`，模式表 8 条；VSDB 300 MHz 加论坛块 600 MHz 覆盖成 600 000 kHz、来源 `FORUM`。
- 两条论坛块聚合：字符率相同时保留先扫描到的那条，版本号 1 与 HF-VSDB 形式不被后一条改成 2 与 HF-SCDB；后一条字符率更高（`0x8C` = 700 MHz）时改取后一条，上限夹到 600 000 kHz。
- 宽 4096 的模式（SVD 118 改成 VIC 101）在 4096 上限里保留（13 条）、在 3840 上限里丢弃（12 条）。
- DTD 的宽、高两条判据各测一次：把 Pixio 首选 DTD 的有效宽改成 4000，在 {4096, 2304} 里保留（12 条、仍是首选），在 {3840, 2160} 里按宽丢弃（11 条、首选落到 1080p60 的 DTD）；把有效高改成 2300 而宽不动，在 {4096, 2304} 里保留，在 {3840, 2160} 里按高丢弃（11 条）。DTD 的有效宽与有效高各 12 位，最大 4095。
- SAMZHE 的 HDMI VSDB 载荷改成 5 字节：`VsdbMaxTmdsMhz` 变成 0、上限回到 340 000 kHz，Y420VDB 仍在。
- 旧入口的输出与加新入口之前逐字节相同：三份真实 EDID 的旧入口期望原样保留，另加第一个口的 Linkr 的 11 条。

### YCbCr 4:2:0 这一组判什么

- Pixio（真实输入）：Y420CMDB 的位图 `0x30` 对应视频数据块的第 5、6 个 SVD（VIC 16、31），`Y420CmdbVic` 只有这两位；没有 Y420VDB。论坛块字节 7 为 `0x67`，`HfDc30Bit420`、`HfDc36Bit420`、`HfDc48Bit420` 都为 1。
- 第一个口的 Linkr（真实输入）：两张位图全 0，三个 4:2:0 深色位为 0。
- SAMZHE（真实输入）：`Y420VdbVic` 只有 VIC 96、97。开关 `SetTimings` 为 0 时模式表 14 条、没有 594 MHz 的模式，上限 300 000 kHz、来源 `VSDB`。开关为 1 时模式表 16 条，VIC 96、97 进表，上限仍是 300 000 kHz。
- Pixio 的构造变体：论坛块字节 5 改成 `0x3C`（300 MHz），链路上限回到 VSDB 的 330 000 kHz；Y420CMDB 位图第 2 字节置 bit0（VIC 97）。`Y420` = 1 时 4K60（594 MHz，RGB 超出 330 MHz、4:2:0 在 660 MHz 内）进表，VIC 96 不在位图里不进表；`Y420` = 0 时 VIC 97 不进表。
- Y420VDB {96, 97} 的 Pixio 变体：两种开关下链路上限都是论坛块的 600 000 kHz；`Y420` = 0 时 VIC 96、97 不进表。
- 上限构造 `RkgDispEdidLimitsFor`：回退开关 700 000 时夹到 600 000，宽高 4096×2304，`UseLinkMax` = 1，`SetTimings` 定 `Y420`；空指针不写。
- 旧入口的用例经测试里的 `ParseRgb297`（显式写出 297 MHz、只按 RGB 的上限）调新入口。
- Y420CMDB 位图长度为 0 的构造变体：把 Pixio 的 `0xE3 0x0F 0x30 0x00` 改成 `0xE1 0x0F` 并重算块 1 的校验和；视频数据块里的 VIC 1、4、16、63、97、118 都记进 `Y420CmdbVic`。

### 深色能力位这一组判什么

位定义：HDMI VSDB 字节 6 的 bit4、bit5、bit6 为 DC_30BIT、DC_36BIT、DC_48BIT，bit3 为 DC_Y444 [网页: HDMI 1.4a 的 HDMI VSDB 字节 D]。

- Pixio（真实输入）：字节 6 为 `0x18`，DC_30BIT 与 DC_Y444 为 1、DC_36BIT 与 DC_48BIT 为 0；最大 TMDS 330 MHz，HF-VSDB 字符率 600 MHz。
- SAMZHE（真实输入）：字节 6 为 `0x38`，DC_30BIT、DC_36BIT 与 DC_Y444 为 1；最大 TMDS 300 MHz，没有论坛块。
- 第一个口的 Linkr（真实输入）：VSDB 载荷只有 5 字节，四个深色位与最大 TMDS 都按未声明记。
- 没有 VSDB 的两种：NATIVE（有 CTA 但没有厂商块）与 DUMMY（没有 CTA），深色位为 0。
- 构造变体（Pixio 副本）：VSDB 字节 6 改成 `0x70`，DC_48BIT 置起、DC_Y444 清掉，最大 TMDS 仍是 330。

## 测试数据

| 数组 | 来源 |
|---|---|
| `g_EdidLinkr` | 名字是旧称，内容是 SAMZHE 显示器（最高像素时钟 600 MHz），不是第一个口上的 Linkr。EDK2 从 HDMI1 读到，串口日志逐字节按原样写，2 块。它有 HDMI VSDB（300 MHz，深色位 DC_30BIT、DC_36BIT、DC_Y444）与 Y420VDB{96, 97}，没有论坛块 |
| `g_EdidPixio` | 开发板丝印 HDMI 2 所接 Pixio PX27U Wave，Armbian 下读到的 3 块 384 字节。它有 HDMI VSDB（330 MHz，深色位 DC_30BIT 与 DC_Y444）与 HF-VSDB（字符率 600 MHz、`SCDC_Present` 为 1） |
| `g_EdidBoardLinkr` | 第一个口所接 Linkr 采集端 `Linkr 1080P60`，Armbian 下读到的 2 块 256 字节，与 `test/hosttest_disp.c` 的 `kEdidLinkr` 同一份 |
| `g_EdidCtest4k`、`g_EdidDummy`、`g_EdidNative` | 手工构造，用来覆盖 CTA 过滤、无模式、native 首选三条路径 |

## 判据的边界

- 模糊循环只核输出不变量，查不出越界读；越界读要用 `/fsanitize=address` 另编一次运行。
- 用例数按检查条数计（`CHECK` 与 `CHECK_EQ` 各计一条），增删用例时末行会变，判据按“0 failures”和用例数不比迁入前少。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1016 | 旧路径回归、新路径开机两次的驱动日志里都没有 `disp.edid`、`disp.ddc` 行，两条路径的行为与前一包相同 |
