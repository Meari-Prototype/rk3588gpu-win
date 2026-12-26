# 中断分派的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-PLAT-IRQ` | 两组 `INT_MASK` 的开关表逐行对照 [design.md](design.md) 的"屏蔽与标志的先后"一节：组 0 在窗口 `0x71c`、组 1 在 `0x75c`，上电链第 9 步写 `3`、下电链第 1 步写 `0`，每笔读回整字；"屏蔽与标志的先后"的状态表逐步核对（上电链：屏蔽写 0 → 置标志 → 开两位；下电链：屏蔽写 0 → 清标志），三种顺序错的组合被拒（先开屏蔽再置标志、先清标志再屏蔽、带着打开的屏蔽重新打开分页）；vdec0 的 `0x380` 状态位的解码（bit2～bit9 共八项，bit0 与 bit1 不算状态位）；故障的计数项（页错误读、页错误写、总线读错误各一项，两位同时置起时按两项计）；上电链第 9 步失败之后要关什么（两组分页与下电序列） | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-PLAT-IRQ av1` | AV1 swreg1 的认领判据（bit8 或 bit12～bit18）与解码表（八项）；各解码项的名称与日志级别逐项对照期望（bit8 `raw irq` 与 bit12 `done` 为 `D`，bit13～bit18 为 `E`），`E` 级的项正好是完成判定的错误掩码 `0x7E000`；VSI `0x384` 的解码与认领；"AV1 在运行"标志、分页与 `0x384` 的先后状态表 | `pwsh -NoProfile -File test\run-core.ps1` |
| `test_kmd_vidpwr`（kshim） | 视频单元的次序表：`TestVidUnitOrderTables` 核 `RkgVidIsrOrder`、`RkgVidDpcOrder`、`RkgVidDownOrder` 逐项等于改动前 `hw.c` 与 `video_hw.c` 的点名序列（下电表含 `RKG_VID_ORDER_RST_STOP` 的位置），各项的槽按名字比对函数指针，不在表里的单元槽为 `NULL`，`ReadCores` 只在 VEPU121 核 0 与 RGA3 核 0 上，`RkgVidUnitDescOf` 下标内非 `NULL` 且 `Ix` 相符、越界为 `NULL`；`TestVidIsrAllDispatch` 在 `HwOn` 为假时于 DIRQL 调 `RkgDxgkInterruptRoutine`：没有单元在运行时返回 `FALSE`、一笔 MMIO 都不读写、`IsrWhileOff` 加 1，IEP2（表的最后一项）上电并摆一次页错误时返回 `TRUE`、IEP2 的认领计数与排 DPC 各加 1，且全部 MMIO 轨迹落在 IEP2 窗口内 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_vidpwr` |

单元测试按原样输入下列开发板读数（开发板实测，见[电源域与时钟的测试](../power-clock/testing.md)的验证记录与 [design.md](design.md) 的寄存器表）：

| 寄存器 | 读数 | 在用例里的作用 |
|---|---|---|
| 组 0、组 1 的 `INT_STATUS`（窗口 `0x720`、`0x760`） | `0` | 没有中断：一个故障计数项都不加 |
| 组 0、组 1 的 `STATUS`（窗口 `0x704`、`0x744`） | `0x00000018` | 没有未处理的页错误（bit1 为 0），bit5（读或写）为 0 |
| AV1 的 swreg1（解码器窗口 `0x004`），正常完成的作业 | `0x00001100` | 解出 bit8 与 bit12 两项，都为 `D`，没有 `E` 级的项 |
| AV1 的 swreg1，总线错误的作业 | `0x00002109` | 解出 bit8（`D`）与 bit13（`E`）；bit0 与 bit3 不在解码表里 |
| AV1 的 swreg1，总线错误且带完成位的作业 | `0x00003101` | 解出 bit8（`D`）、bit12（`D`）与 bit13（`E`） |

vdec0 的 function 段 `0x380`（窗口 `0x480`）没有开发板读数：探测只读 11 个寄存器，不含这个窗口。用例按推导值输入 `0`（硬复位的步骤表写 0），作用是"没有状态位"；另加设想的 `0x00000104`、`0x000003FE` 与 `0x00000003` 三组。

- 设想的页错误与总线错误：`INT_STATUS` = `1`、`PAGE_FAULT_ADDR` = `0x12345000`，`STATUS` 取 `0x00000018`（读）与 `0x00000038`（写）各一组；总线读错误 `INT_STATUS` = `2`、IOVA `0x0000A000`；两位同时置起 `INT_STATUS` = `3`，读与写各一组。
- 单测只覆盖纯代码：位解码、故障的计数项、两张开关表与顺序状态表。ISR 的七步与 DPC 的六步要读真实寄存器，由下一节的开发板测试核对。

## 开发板测试

两路中断只在视频单元上电且"视频在运行"为真时被认领；上电链由开关 `VideoEnable` 触发，执行步骤与整轮判据见[电源域与时钟的测试](../power-clock/testing.md)的第 1、4、5 步。本模块的判据是：

1. 内核日志有两路视频中断的登记行（GSIV 127 与 128，都是 `level`），`gpudiag state` 的 `NotOurs` 与 `WhileOff` 在间隔 60 秒的两次读数之间不增长。
2. `VideoEnable` 为 1 或 2 时，日志的顺序是先有两行 `D`（`irq-mask-on` 第 9 步，窗口 `0x71c` 与 `0x75c` 各写 `3`），随后是"上电链完成"一行；期间没有 `video: power-on chain failed`。
3. 视频在运行时 `gpudiag video probe 0`、`1`、`2` 都返回 `STATUS_DEVICE_BUSY`；下电之后再设 `VideoEnable` = 0 重启 GPU 设备，探测恢复可用，`NotOurs` 不增长。
4. 下电的 `I` 行带各计数：`irq isr`、`irq dpc` 与 vdec0 的八个数、两组的三个数都在。目前不提交作业，视频单元不发起访问，`0x380` 在复位之后是 0，因此这些数应当都是 0。
5. 同一原因只写一行：出现过的 `video: vdec0 status bit` 与 `video: group <n>` 行各只有一条（`first time` 的措辞），之后只加计数，下电行看得到增量。
6. AV1 的作业全部正常完成时（`VideoAv1` 为 1，探针 `-expect-av1 on` 通过），`video: av1 status bit 8 (raw irq)` 与 `video: av1 status bit 12 (done)` 各一行，都是 `D` 级；没有 `E` 级的 `video: av1 status bit` 行。
7. 开机日志的中断登记行：测试表十六路齐全时一行路数（`video: interrupt resources: 16 video interrupt(s) of 20 interrupt resource(s); …`），其后 `vdec0`、`av1`、`venc0`、`venc1`、`vdec1`、`vdpu121`、`jpegd` 各一行（十二路的表是 `12 video interrupt(s) of 16 interrupt resource(s)`，单元行到 `vdec1` 为止）；每行都短于单行上限 512 字节，没有被截断的行，`vdec1` 一行的两路（GSIV 129 与 130）、`vdpu121` 一行的两路（GSIV 151 与 150）与 `jpegd` 一行的两路（GSIV 161 与 162）都在。
8. vdec1 的下电行带中断次数：`VideoDec1` 为 2 上电、`vdecprobe -h264` 之后停止设备，`video: vdec1 power-off chain done (chains up <n>, down <n>; irq isr <n> dpc <n>; vdec1 …; group 0 …; group 1 …)` 一行里 `irq isr` 大于 0。

> 警告：上电链写 vdec0 窗口与 CRU 的 `SOFTRST_CON(40)`，出错时整机停止响应。需要手动断电重启；日志文件的最后一行是出错前的步骤。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.148 | 通过（第 3、4、5 条；第 1、2 条的登记行与上电顺序见[电源域与时钟的测试](../power-clock/testing.md)的验证记录）：视频运行时 `gpudiag video probe 1`、`2` 都返回 `0x80000011 (STATUS_DEVICE_BUSY)`；只跑拒绝与空提交之后的下电行 `irq isr 0 dpc 0; vdec0 0 0 0 0 0 0 0 0; group 0 page 0 write 0 bus 0; group 1 page 0 write 0 bus 0`；跑过故障组之后的下电行 `irq isr 25 dpc 25; vdec0 19 0 0 1 0 0 19 3; group 0 page 0 write 0 bus 0; group 1 page 0 write 2 bus 0`；每次加载内每个 `vdec0 status bit` 与 `group <n>` 原因各一行 `first time` |
| 2026-11-14 | 30.0.1114.1551 | 通过：`VideoEnable` = 1、`VideoAv1` = 1，ARM64 `vdecprobe -d3d11dec -expect-h264 on -expect-hevc on -expect-av1 on` `RESULT pass=25 fail=0`；AV1 正常完成的作业写 `D video: av1 status bit 8 (raw irq) set, swreg1 = 0x00001100` 与 `D … bit 12 (done)` 各一行，内核日志 E 级 0 行；`video_jobs_av1` done +61，fail 与 timeout 不变 |
