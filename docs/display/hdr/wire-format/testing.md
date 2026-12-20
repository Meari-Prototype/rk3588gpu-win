# 线路格式的测试

## 单元测试

`DSP-HDR-WIRE wire format`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：真实输入是 Pixio、Linkr 与 SAMZHE 三份板上 EDID 现场解析；像素时钟取 Pixio 的 1080p60（148 500 kHz）与 4K60（594 000 kHz）、Linkr 的 1080p60、SAMZHE 的 4K60。覆盖：

- Pixio 1080p60：RGB 8 位；开关 `DeepColor` 为 1 时 RGB 多报 10 位；4:4:4 报 8/10 位，4:2:2 报 8/10/12 位。
- Pixio 4K60：RGB 只有 8 位（10 位字符率 742 500 kHz 超过 min(链路上限, 600 MHz)）；4:4:4 只有 8 位，4:2:2 有 8/10/12 位（字符率都是像素时钟 594 000 kHz）。
- Linkr 1080p60：RGB 只有 8 位；CTA 头声明 4:4:4 与 4:2:2、VSDB 没有 `DC_Y444`，链路上限 340 MHz，因此 4:4:4 只报 8 位、4:2:2 报 8/10/12 位；它的模式表里没有 4K60。按 4K60 的像素时钟 594 000 kHz 输入时，所有 YCbCr 编码的字符率都超过链路上限，只剩 RGB 8 位。
- 开关 `WireFormat` 的四个取值：0 与自动相同；1、2、3 凡报告所选编码的模式只留所选的一组（RGB、其余 YCbCr 编码与 4:2:0 置 0），没有所选编码的模式照旧报 RGB。Pixio 与 Linkr 两份 EDID 在 1080p60 与 4K60 两条模式（Linkr 的模式表里没有 4K60，按 4K60 的像素时钟 594 000 kHz 输入）下把四个编码组的位逐位核对；四个开关取值 × 两份 EDID × 两条模式的每个组合另以循环断言 `Preference` 与 `Intensity` 两组为 0（驱动从不报强度编码，`Preference` 由系统置 0）。
- 字符率：4:2:0 的 8/10/12 位在 1080p60 与 4K60 下各一档（4K60 8 位为 297 000 kHz），并与 RGB 8 位、4:2:2 12 位（像素时钟）对照。
- 4:2:0 的能力：Pixio 的 Y420CMDB {16, 31} 与论坛块 10/12/16 位深色位；开关 `SetTimings` = 1 时 1080p60、1080p50 带 4:2:0 8/10 位（12 位不报）、4K60 不带；`SetTimings` = 0 时一律不带。SAMZHE 的 Y420VDB {96, 97}：`SetTimings` = 0 时 4K50/60 不出现，= 1 时进表且只报 4:2:0 8 位。Linkr 没有 4:2:0。Y420CMDB 位图长度为 0 的构造输入：视频数据块里的所有 SVD 都带 4:2:0 的位。
- 构造输入：两种 YCbCr 都声明时开关 0、1、2 各一遍（1080p60 与 4K60；1、2 时 RGB 一组为 0）；4:2:2 的 8/10/12 位按像素时钟一起报或一起不报；Y420CMDB 里的 VIC 在 RGB 8 位超过链路上限而 4:2:0 8 位放得下时只报 4:2:0；没有 EDID 时只有 RGB 8 位。

`DSP-HDR-HDR10 hdr source mode` 的线路格式部分（`test/hosttest_disp.c`，同一脚本）：`WireFormat` 取 4（不是测试档的取值），按自动计算（与 0 相同）。真实输入是 Pixio 板上 EDID 按 `SetTimings` = 1 的上限解析，以及开发板实测的目标 1 模式表的四条（`WireFormat` 0、`DeepColor` 1、`SetTimings` 1）：4K60 `rgb 0x02 yuv444 0x02 yuv422 0x0e yuv420 0x00`、2560×1440@60 `rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x00`、1080p120 `rgb 0x02 yuv444 0x06 yuv422 0x0e yuv420 0x00`、1080p60 `rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x0e`。覆盖：

- 板上四条是改动前的报法，期望按现行规则改写：4:2:2 的 8/10/12 位按像素时钟判，4:2:0 不报 12 位；取值 4 与取值 0 逐组相同，`Preference` 与 `Intensity` 为 0。
- 4K60 能选的 10 位以上只有 4:2:2 的 10/12 位；1080p60 能选 RGB、4:4:4、4:2:0 的 10 位与 4:2:2 的 10/12 位。
- Linkr 1080p60（第一个口）取值 4 与取值 0 相同。
- 测试档 2 不受影响：Pixio 4K60 仍只报 4:2:2 的 8/10/12 位。
- 类型 19 的 `FormatBitDepths` 在取值 4 时与目标模式集同一组位（Pixio 1080p60，`RkgDispEdidColorimetryQuery` 走开发板次序：写缓存时已解析一次，模式表在其后才建）。

`DSP-HDR-WIRE yuv output`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：写清单逐笔核对。真实输入是两个口的 VO GRF 颜色寄存器偏移（端口 0 `CON3` = `0x0C`、端口 1 `CON6` = `0x18`，板上已核）。覆盖：

- 编码：第二个口记 4:4:4、4:2:2、4:2:0、RGB、记录不生效；第一个口分 `FirstPortModeset` 0 与 1；未定义值与端口越界回 RGB。
- VP 级四笔：`RkgDispCalcYuvVpWrites` 给 `OVL_CTRL` 的 bit1（第二个口）与 bit2（第一个口）、`DSP_BG` = `0x20010200`、`DSP_CLK_CTRL` 的 core 分频（4:2:0 为 1，其余 2）；`RkgDispCalcVpDspCtrl` 给 `DSP_CTRL` 整字。4:2:2 是 `0x00008009`，4:4:4 是 `0x0000860f`（两位交换为 1），4:2:0 是 `0x0000800e`，RGB 8 位是 `0x0001000f`（预降位抖动 1）、10 与 12 位是 `0x0000000f`。现值取开发板实测的残留 `0x8000800e`、`0x80008009`、`0x0000860f` 时 RGB 8 位的整字都是 `0x0001000f`（R2Y、两位交换、standby 都清）；本层以外的位（开表、表更新、抖动算法与模式）按现值保留，逐行时 P2I、场极性与隔行三位清、bit17 清（隔行时三位由隔行模式置 1，见[隔行输出的设计](../../topology/interlace/design.md)）。彩色像素那一条专门钉住 4:4:4 的两位交换（红像素的顺序靠它）。
- 窗口转换位：Esmart 的 `0x6`（BT709L）与 `0xE`（BT2020）、Cluster 的 `0x600` 与 `0xE00`（`RkgDispCalcYuvWinWrite`）。
- 转换位并进整张写表（`RkgDispCalcWinTableYuv`，`D47`）：ESMART3 的 YCbCr 4:4:4 BT.709 与 RGB，CLUSTER2 两笔 `WIN_CTRL0` 时并进最后一笔（YCbCr 4:2:2 BT.2020 与 RGB）。切回 RGB 时整张表按 RGB 写，转换位随表清掉。
- 线路格式记录：两条路径一次写成 pending（目标 0 的 4:2:2 与目标 1 的 4:4:4，掩码 `0x3`），用记录里的值调 `RkgDispCalcYuvEncoding` 能读到本次编码（含第一个口 `FirstPortModeset` = 1）；把记录改回 RGB 等价于提交失败后的回退；同一目标两条、目标越界、空输入各回 0。第一个口的快照项表含 VO1_GRF `CON3 [7:0]`（`D30`）：开发板实测的 yuv422 读回 `0x00002e01` 与 10 位 yuv422 的 `0x2e61` 按快照值写回成 `0x2e00`，`[13:9]` 的复用位在掩码之外。写回之后的链路计划（`RkgDispCalcPort0WbLinkPlan`）：写回快照那一档按快照时钟与 8 位 RGB，保持当前模式那一档按生效时钟与实际编码（4K60 4:2:0 是 297 000、不扰码）。
- AVI：VIC 16、缺省量化范围下 RGB 的 Y = `0x02`、校验和 `0x5D`（板上值），4:2:2 的 `0x22` / `0x3D`，4:4:4 的 `0x42` / `0x1D`，4:2:0 的 `0x62` / `0xFD`；带有限范围时 Q 字段与 Y 字段同时正确；切回 RGB 还原。
- VO GRF：编码 `[3:0]` 的四个值与位深 `[7:4]` 不动；位深那一笔与改动前相同。

`DSP-HDR-WIRE yuv420 output`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：4:2:0 的字符率、PHY 码率与链路计划。真实输入取 Pixio 的 1080p60（VIC 16，148 500 kHz）与 4K60（594 000 kHz），Pixio 的 Y420CMDB 列了 VIC 16。覆盖：

- 字符率：1080p60 的 8/10/12 位是 74 250 / 92 812 / 111 375 kHz，4K60 的 8 位是 297 000 kHz。
- PHY 码率：`RkgDispCalcWireY420PhyRateKhz` 给 1080p60 的 742 500 kHz（8 位）与 928 125 kHz（10 位）、4K60 8 位的 2 970 000 kHz；像素时钟为 0 时回 0。前两个数用 `RkgDispHdptxRopllFromBitRate` 查表，核对取到的是表项（`mdiv` 124/155、`sdiv` 7），不是算式；两个半速码率都走 1/10 的 lane 时钟比。`RkgDispCalcWirePhyRateKhz` 是 `RkgDispModeUsable` 与点亮序列共用的那一个入口：4:2:0 走半速档，RGB 按位深策略（1080p60 的 8/10 位 = 1 485 000 / 1 856 250 kHz，4K60 的 8 位 = 5 940 000 kHz）。
- 锁相环表项：4K60 4:2:0 的 2 970 000（`mdiv` 124、`sdiv` 1）与 10 位的 3 712 500（`mdiv` 155、`sdiv` 1）都用 `RkgDispHdptxRopllFromBitRate` 核对取到的是表项，不是算式的最后处理。
- 模式可用与链路计划：同一台显示器（Linkr 的链路上限 340 000 kHz）上，4K60 4:2:0 8 位的字符率 297 000 kHz 放行；4K60 RGB 的 594 000 kHz 超过链路上限、回 `RKG_DISP_LINK_PLAN_SINK`——这是 `RkgDispModeUsable` 的"编码 + 链路计划"组合。
- 两个方向的链路计划：Pixio 的 4K60 在 RGB 下字符率 594 000 kHz、要扰码走 1/40；切到 4:2:0 后 297 000 kHz、不扰码回 1/10；切回 RGB 又回到前一组——编码变化按换模式重做，链路计划按新编码重算。
- PHY 与 GRF 的位深：`RkgDispCalcWirePhyBpc` 对 4:2:2 的 8/10/12 位都回 8，RGB、4:4:4、4:2:0 与不认识的编码 `0xFFFFFFFF` 原样回位深；按它配的 4:2:2 1080p60 在 10、12 位都建得出 PHY 写入计划，直接给 12 时计划拒绝。
- 查询口径：10 位 4:2:0 的 `RkgDispLinkQuery` 读数 928 120 kHz（字符率先截成 92 812 再乘 10），PHY 重锁定用表项 928 125 kHz（先乘后除），两者差 5 kHz。
- 链路计划：`RkgDispCalcLinkPlanWire` 对 1080p60 8 位给 74 250 kHz、4K60 8 位给 297 000 kHz，都不扰码；4K60 10 位给 371 250 kHz，没有 SCDC 时拒绝，有 SCDC 时扰码并走 1/40 档。RGB 的结果与 `RkgDispCalcLinkPlan` 逐项相同；4:2:2 的字符率是像素时钟（1080p60 的 8/10/12 位都是 148 500 kHz，PHY 码率 1 485 000 kHz），4K60 4:2:2 的 594 000 kHz 在 340 MHz 的显示器上回 `RKG_DISP_LINK_PLAN_SINK`。

`DSP-HDR-WIRE wire rate`（`test/hosttest_disp.c`，`test/run-disp.ps1`）：字符率、PHY 码率与位深来源。像素时钟取 148 500、241 700 与 594 000 kHz 三档，四种编码 × 8/10/12 位共 36 组，`RkgDispCalcWireCharKhz` 与 `RkgDispCalcWirePhyRateKhz` 逐组与参考公式（4:2:2 为像素时钟，其余为像素时钟 × 位深 ÷ 8，4:2:0 再除以 2；PHY 码率为字符率 × 10）比较；板上核对值 4:2:2 10 位 1080p60 = 148 500 / 1 485 000 kHz、RGB 10 位 = 185 625 / 1 856 250 kHz；PHY 码率超出 32 位时回 0。`RkgDispCalcWireBits`：线路格式记录有效时取系统选定的位深（8、10、12，其它值按 8）；旧入口取策略位深，锁相环表没有 10 位参数时回 8。`SetTimingsFromVidPn` 收到 RGB 12 位时按线路格式参数错拒绝。

## 开发板测试

扩展拓扑下看两个口的模式表日志：每条模式带 `wire rgb 0x.. yuv444 0x.. yuv422 0x.. yuv420 0x..`。按 `display-route.ps1` 的读数识别哪台显示器接哪个口。再记系统经 `DxgkDdiSetTimingsFromVidPn` 选中的 `SelectedWireFormat`。

缺省配置的判据（`HdrCaps`、`SetTimings`、`DeepColor` 都不写；`WireFormat` 为 0，`HdrCaps` 不改它）：

1. 启动日志没有 `WireFormat 4 (implied by HdrCaps 1)` 一行。
2. 模式表与主机单测的期望相同：Pixio 的 4K60 一条是 `wire rgb 0x02 yuv444 0x02 yuv422 0x0e yuv420 0x00`，1080p60 一条是 `wire rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x06`；Linkr 的 1080p60 一条是 `wire rgb 0x02 yuv444 0x02 yuv422 0x0e`。SDR 下系统两个口都选 `rgb 8-bit`。
3. 打开 HDR 后记下 `set timings:` 一行目标 1 选中的编码与位深（4K60 不报 RGB 10 位，10 位以上能选的只有 4:2:2 的 10/12 位；1080p60 能选 RGB 10 位），各档都出画面；`gpudiag link` 的 `port1` 在 4K60 仍是 `tmds_khz 5940000`、扰码开。

`HdrCaps` 写 0 时的判据：

1. 模式表与缺省配置相同。`DeepColor` 也写 0 时 Pixio 1080p60 的 RGB 一组是 `0x02`；`SetTimings` 也写 0 时没有 `yuv420` 的位。
2. Pixio 的 1080p60（VIC 16）与 1080p50（VIC 31）的 `yuv420` 是 `0x06`（论坛块声明了 10 位的 4:2:0，12 位不报），4K60（VIC 97）是 `0x00`（不在 Y420CMDB 里）。设 `WireFormat` = 3 时这两条只剩 `yuv420 0x06`，其余编码为 0。

YCbCr 输出的判据：

1. `SetTimings` = 1、`WireFormat` = 1（只报 4:4:4）时，系统选中 4:4:4 之后换模式的日志里出现 `disp.hdmi: ... step 1/6: color format yuv444` 与 `disp.vop2: ... yuv output yuv444`（只换编码不换模式时是 `disp.mode: port 1 wire format -> yuv444`），三处读回与写入一致；屏幕上 Pixio 的画面颜色正常。
2. 切回 RGB 后对应的行印 `rgb`，`dsp_ctrl` 的 bit15/两位交换、`ovl_ctrl` 的 bit1、`dsp_bg` 都是 0（`dsp_ctrl [3:0]` 回到 `0xF`），AVI 的 Y 回到 `0x02`，画面正常。
3. 第一个口在 `FirstPortModeset` = 0 时 `set timings` 选 YCbCr 不出现切换行，HDMI 1 的写入序列与起点相同。
4. 4:2:2 一项：系统选中 4:2:2 时 `disp.hdmi` 的 `step 1/6: color format yuv422`、GRF 编码读回 1、AVI 的 Y = `0x22`，`disp.vop2` 的 `dsp_ctrl [3:0]` = 9。这一档按主线要写 `OUT_MODE` = 9，不需要改视频端口的时钟分频或 PHY；不出图是缺陷，不是停止条件。
5. 4:2:0 一项：`SetTimings` = 1、第二个口是 Pixio 的 1080p60、`WireFormat` = 3 时，`disp.hdmi` 的 `step 1/6: color format yuv420`、GRF 的 `[3:0]` = 3、AVI 的 Y = `0x62`；`disp.vop2` 的 `dsp_ctrl [3:0]` = 0xE、`dsp_clk_ctrl [1:0]` = 1；PHY 的日志出现 `tmds 742500 khz`（半速表项）与 1/10 的 lane 档；`gpudiag disp` 的字符率是 74 250 kHz。画面正常后删掉 `WireFormat` 重启 GPU 设备，判 `dsp_ctrl` 回 `0xF`、core 分频回 2、PHY 回 `tmds 1485000 khz`、AVI 的 Y 回 `0x02`。
6. 切回 RGB 与重启后的核对（第一个口保持固件时序，不做完整模式设置）：`WireFormat` = 1/2/3 各切一遍（每步之间重启 GPU 设备）后删开关再重启，最后一个口的写回在停止设备的日志里出现 `disp.hdmi: port 0 grf encoding rgb: vo_con 0x0c [3:0] = 0`，此后第一个口的 `gpudiag disp` 报 `wire port0: rgb`，Linkr 的截图与切换前每通道相差不超过 6。若某次停止写回的 GRF 那一笔被拒（`FirstPortModeset` = 0 或入口核对不过），下一次绑桌面时 `disp.mode` 出现 `port 0 wire format: grf encoding read back ... while the recorded encoding is ...`，随后一条 `port 0 wire format -> rgb ... at ...` 把 VP、GRF 与 AVI 一次写齐。一直 RGB 的口（没有切过 YCbCr）不出现这两行，写入序列与起点相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-03 | 0.0.1103.1343 | 开发板：两口 1080p60 报 `rgb 0x02 yuv444 0x06 yuv422 0x0e`，Pixio 另报 `yuv420 0x0e`，Pixio 4K60 报 `rgb 0x02 yuv444 0x02 yuv422 0x0e`；`DeepColor` = 1 时 Pixio 1080p60 的 RGB 为 `0x06`。系统两口都选 RGB 8 位；`WireFormat` = 1 时系统仍选 RGB 8 位（RGB 一组照报），YCbCr 输出未验到；`WireFormat` = 1 时 Pixio 1080p60 的 4:2:0 一组仍为 `0x0e` |
| 2026-11-04 | 0.0.1104.1829 | 开发板：RGB、4:4:4、4:2:2、4:2:0 都能输出，寄存器读回与所选编码相符；第一个口回到 RGB 后 Linkr 与切换前每通道相差不超过 6。不通过两项：第二个口离开 4:2:0 后，显示器约每 18 秒拉低一次 HPD，重启 GPU 设备不恢复，重启开发板恢复；开发板运行约 19 小时后依次切到 4:2:0，翻转被拒绝一次后不再翻转，两个口都黑屏，再重启 GPU 设备时 `pnputil` 不退出，同样的切换在开发板重启后正常 |
| 2026-11-05 | 0.0.1105.158 | 开发板：第二个口依次 RGB → 4:2:0 → 4:2:2 → 4:2:0 → RGB，再 RGB → 4:2:2 → RGB，每步重启 GPU 设备后等 2 分钟：`hdmi1 status change` 0 行，`seq` 不变，翻转拒绝 0 行；`DSP_CTRL` 读回 `0x0000800E`（4:2:0）、`0x00008009`（4:2:2）、`0x0000000F`（RGB，与开发板刚重启时相同）；Linkr 最大差 5；Pixio 四步正常。翻转被拒之后设备停不下来的问题没有改，这几轮没有复现 |
| 2026-11-07 | 30.0.1106.2320 | 开发板：`SetTimings` = 1，第二个口 1080p60 依次切 `WireFormat` = 1、2、3 再删开关，连续 3 轮共 14 次重启 GPU 设备：`gpudiag disp` 的线路依次是 `yuv444`、`yuv422`、`yuv420`、`rgb`，`pnputil` 每次退出，内核日志没有 `E` 行。切换期间 Pixio 的画面没有人逐步看，结束后看 RGB 1080p60 的桌面与颜色正常。`SetTimings` 不设时 `WireFormat` 不起作用：模式表 `yuv444`、`yuv422`、`yuv420` 都报 `0x00`，线路一直是 `rgb` |
