# 帧写入与缓冲的测试

- 文档号：`HRX-CAP-FDMA`。

本文件写本模块的主机单测与开发板测试。主机单测在电脑上运行；开发板测试在驱动包安装、信号源接上 `HDMI IN` 后进行。

## 主机单测

`pwsh -NoProfile -File test\run-hrx.ps1`：MSVC x64、`/W4 /WX` 编译骨架 `test\hosttest_hrx.c` 与 `test\hrx\test_*.c` 并运行，0 警告，逐条 `ok`，最后一行 `RESULT: PASS`。本模块的单测组与输入：

| 组 | 内容与输入 |
|---|---|
| `HRX-CAP-FDMA-BUF` | 帧布局 `HrxFrameLayoutCompute`（`hdmirx/hrx_calc_frame.h`）：存储格式码、`DMA_CONFIG6` 的交换位、Y 与 UV 的行距与偏移、缓冲字节数（按 64 KB 向上取整）与行标志行号，期望值按 [design.md](design.md#大小)的"大小"表计算。覆盖 RGB、4:4:4、4:2:2、4:2:0 四种存储格式与隔行的行标志行号，六条不支持（宽 4098、高 2162、宽 721、高 481、未锁定、位深 30），原因码依次是 `HRX_UNSUPPORTED_WIDTH`、`HEIGHT`、`SIZE_PARITY`、`SIZE_PARITY`、`NOT_LOCKED`、`BIT_DEPTH`（与"不支持"的判定同一套）。按原样输入的开发板实测值：14 个原始读数（`DMA_STATUS11` = `0x01111020`、`DMA_STATUS2` = `0x07800438` 等）经 `HrxSignalDecode` 得到的 1920×1080 RGB 信号描述——期望值由 `HrxFrameLayoutCompute` 从宽高与位深算出：Y 行距 = 宽 × 位深 ÷ 8、缓冲字节数 = 行距 × 高（再按 64 KB 向上取整）、行标志 = 高 ÷ 2；开发板实测的 1920×1080 为 Y 行距 5760、缓冲 6 225 920 字节、行标志 540 |
| `HRX-CAP-FDMA-DMA` | 缓冲状态机（`HRX_RING` 与 `HrxRingReset`、`HrxRingOnEvents`、`HrxRingTake`、`HrxRingReturn`、`HrxRingAbort`）按 [design.md](design.md#缓冲状态机)的两张表逐条核对：前 6 次事件不处理、行标志写下一块、DMA 空闲完成当前块、不取帧时计环内部丢帧（`DropRing`）、仅来 DMA 空闲计覆盖、隔行仅在偶数次处理、FIFO 上溢后的完成块带"可能不完整"、总线错误要求停止、锁定丢失要求唤醒、2 与 3 块各运行一遍、中止与复位。释放协调另用 `HrxRingTakeTracked` / `HrxRingReturnTracked` 与 `HrxCopyGateClose/Open` 交错。缓存维护组用开发板实测 4 块、每块 6 225 920 字节（97 280 条 64 字节缓存行）运行"池准备 → 再次池准备 → 块 0 完成 → 取帧 → 完成后失效维护 → 转换读取 → 归还 → 再交给 DMA"全序列，核对：分配后第一次交给 DMA 前 4 块各有一次覆盖整块的维护，再次池准备不重复维护；完成后 CPU 读前有一次覆盖整块的失效；转换仅在失效后读取且 CPU 不写帧缓冲；归还与再交给 DMA 之间没有维护，也没有 CPU 写入（理由见 [design.md](design.md#HRX-CAP-FDMA-CACHE%20缓存维护)）。预热丢弃组输入 11 对行标志与 DMA 空闲事件、不取帧，核对 `HrxRingDiscardDone` 丢弃 3 块完成块、本次 `ACQUIRE` 之后第一次进入 `RUN` 时（`HrxPinRunEnterFirst`）清零完成帧、丢帧、环内部丢帧与覆盖计数而保留事件次数，随后到达的第一帧是新帧、流统计的丢帧与不连续标志为 0；暂停后恢复同样丢弃 3 块，但不改 `PictureNumber` 与 `DropCount`。真实输入：开发板实测的 `DMA_STATUS10` = `0x0000001C`（核对位定义，不输入状态机）。同一组另有寄存器写值的核对：`HrxDmaConfig1Word`、`HrxDmaConfig6Update`、`HrxDmaConfig7Word` 与 `HRX_CTRL_DMA_INT_OPEN_MASK`——`DMA_CONFIG1` 整字 `0x12000001`、`DMA_CONFIG7` 整字 `0x021C0002`、中断打开位 `0x1E7`（输入同上的 1080p 信号描述） |
| `HRX-CAP-FDMA-DMA`（`dma start fence` 节） | "开始"的挡标志判定 `HrxDmaStartGate`（`hdmirx/hrx_calc_pin.h`）按判定次序逐项核对：`(0, 1, IDLE)` 为 `HRX_DMA_START_OPEN`；`(1, 1, IDLE)` 与 `(2, 1, IDLE)` 为 `HRX_DMA_START_FENCED`（标志值 1 与 2 分别表示原因行未写出与已写出）；`(1, 0, OFF)` 为 `HRX_DMA_START_FENCED`（挡标志先于开关与控制状态）；`(0, 0, IDLE)` 为 `HRX_DMA_START_DISABLED`；`(0, 1, OFF)`、`(0, 1, WAIT)`、`(0, 1, FAILED)` 为 `HRX_DMA_START_NOT_IDLE`。收尾序列的先后逐条核对：收尾置挡、"停止"关掉 DMA 之后 `HrxPinDmaLost(1, 0, 1)` 判 DMA 丢失；引脚置"开始"重试后 `HrxPinStartRetryDue(1, 1, 1, 0, now, now)` 判到期即重试；下电之前控制状态仍是 `IDLE` 时 `HrxDmaStartGate(1, 1, IDLE)` 为 FENCED（对照是起点的判定 `(0, 1, IDLE)` 为 OPEN）；"开始"成功而没有打开时 `HrxPinStartNeedsRetry(1, 0, 1, 0)` 保留重试；下电之后 `(1, 1, OFF)` 仍为 FENCED，回到 D0 清挡之后 `(0, 1, IDLE)` 为 OPEN。真实输入是开发板实测的 1080p 读数（`BoardRawDiag`）经 `HrxSignalDecode` 得到的信号描述——受支持、`HrxFrameLayoutCompute` 成功（计划已建成）；置挡、重试与凭据交接的先后在开发板上没有出现过（触发难，以代码审查为主），先后是设想值。同一节的 `FRAME` 导出与引脚的占用凭据交接见 [Windows 采集接口的测试](../avstream/testing.md) |
| `HRX-CAP-FDMA-CONV`（`conv bands` 节） | 分带并行转换。条带切分 `HrxConvBandRange`：8 组期望值（由脚本按规则计算）逐条核对——1080 行 2、3、4 条，720 行 2、4 条，1082 行 4 条（`[810,1082)`），2 行 4 条（前三条为空、`[0,2)`），4 行 4 条（`[0,0)`、`[0,2)`、`[2,2)`、`[2,4)`）；`Bands` 为 0、`Index >= Bands` 返回失败且出参为 0；2～2160 的每个偶数高与 1～4 条，核对首尾相接、覆盖 `[0, H)`、非末条的起止都是偶数；1～2161 的每个奇数高与 1～4 条，另核各条起点为偶数、末条终点为 `H`（1081 行 3 条为 `[0,360)`、`[360,720)`、`[720,1081)`）。条带数 `HrxConvBandCount`：开关 0、1、2、3、4、5、`0xFFFFFFFF` 与大核个数 0、1、2、4 的全部组合，期望 min(开关有效值, 大核个数)、至少 1，开关 0、5、`0xFFFFFFFF` 置"无效"并按 2 计；`HrxCpuFastCount` 输入本板 MADT 的等级（开发板实测亲和性 `0xF0`）得 4。逐字节一致：开发板实测 1080p 读数解码的信号描述（与 `conv` 组同一份）生成 NV12、YUY2、RGB32（自下而上）三个计划，另加 720p 源缩放到 1080p 的 NV12 计划，源帧伪随机填充，输出行距比最小值多 64 字节；整帧转换一次，再按 2、3、4 条逐条带转换到另一块缓冲，两块逐字节相同（含行距填充区），`HrxConvRows` 与 `HrxConvRowsNeon` 各一遍。条带不等长与奇数高：1080p 源纵向缩放到 1082、726 行（NV12、RGB32 自下而上，3、4 条）与 1081、725 行（NV12、YUY2、RGB32 自下而上，2、3、4 条），条带转换逐字节等于整帧转换；奇数高的计划由单测直接构造（`HrxConvPlanInit` 拒绝奇数输出高），只核对切分与行范围转换的约定。NV12 奇数高的最后一个色度行取末行样本自身：等于高 `H + 1`、第 `H` 行与第 `H − 1` 行映射到同一源行的计划的前 `H` 行亮度与全部色度行。`conv pool stop` 节：派发判定 `HrxConvDispatchBands`（无工作线程、未取得派发权、池不可派发、1 条带时单线程；条带数不超过工作线程数 + 1）与停止判定 `HrxConvStopRequestSince`、`HrxConvStopAfterDrain`：第一次停止在 1000 ms，派发权一直未回收，到 3000 ms 超时，不置退出事件；派发权 4000 ms 回收后第二次停止在 10000 ms，置退出事件，等线程退出从 10000 ms 起算，工作线程 5 ms 后退出判为完成（若从 1000 ms 起算则在 10000 ms 立即超时）；退出事件已置时不再置、沿用置位时刻 |
| `HRX-CAP-AVS-PROP`（`diag layout` 与 `diag reject` 节） | `FRAME` 诊断的出参布局：`HRX_DIAG_FRAME` 的属性号 9、结构版本 3、616 字节与逐字段偏移（头、模式、缓冲池布局、导出帧的序号与时刻、文件路径的 128 个 16 位单元、两个事件计数、七个环计数、转换耗时、六个寄存器读回，尾部追加的缓存失效、等待、调度耗时、采样帧数和三组五档直方图 `@432..500`，以及画面判读的毒值六项、覆盖率、行差与行偏移、越界、网格哈希、两块比较、第二块序号与时刻与转换字节 `@520..612`），`hrxdiag`（`tools/hrxdiag.ps1` 的 `$frOff`）按同一套偏移解码。拒绝路径（`diag reject` 节）：`Result` 按开发板实测的 `STATUS_DEVICE_NOT_READY`（`0xC00000A3`）与 `STATUS_DEVICE_BUSY`（`0x80000011`）各填一次，写成字节后按 `hrxdiag` 读的偏移取回，断言不为 0、模式原样带回、文件路径为空 |

导出路径的解码与 `.bin` 到 `.bmp` 的转换另有离线主机校验（合成 `HRX_DIAG_FRAME` 出参，在电脑上运行）：驱动把局部的 `WinPath[128]` 整块拷进出参，字符串结尾之后的单元是栈上未清零的残留；工具的 `FilePath` 按 16 位单元解到第一个 NUL 为止，路径后跟显式的 NUL 与非零字节时解出精确路径，`exported` 行到 `.bin` 结束、其后没有字符；首个单元是 NUL 时解出空串，工具不进行转换；NUL 在第 127 单元（字段最后一个单元）与 128 个单元全无 NUL 时都只解字段内的单元，其后 `LineFlagCount` 的字节不进路径；回包字节数 607 拒绝、616 接受，短回包不进入解码与转换。模式 0 用例另输入开发板实测耗时验证 `convert`、`cache`、`wait` 三行五档直方图与 `sched` 延迟的格式化输出。转换用例在电脑上真实写出 `.bmp`：BGR24 写 24 位自下而上、NV12 写 Y 平面的 8 位灰度，逐字段核对文件头与首末行的像素次序；行距放不下像素时转换拒绝并打印原因（`hrxdiag frame` 因此以 1 退出）。

## 开发板测试

判据切片 `HRX-CAP-FDMA:perf`（`board-checks.psd1`，切片实测约 22 秒，预算 60 秒）：先跑接收控制器的 `smoke`，再按 `hrxdiag signal` 锁到的宽高与交帧率（隔行时场率 ÷ 2），用 ffmpeg 经 DirectShow 依次以 NV12、YUY2、RGB32 各采集 2 秒，在开流约 1.5 秒时读驱动的"最近一秒"读数（`hrxdiag ready` 的 `perf` 行）。开始前先跑一次 `ffmpeg -list_options true -f dshow -i "video=ROCK 5T HDMI Input"` 读驱动报的子类型，`-Fmt` 里驱动没报的格式判 `SKIP`（不判 FAIL）。判据：交帧率在锁定交帧率的 ±2% 之内（1 秒窗口按样本间隔计，相对 60 帧的取整误差约 1.7% [推断]）、丢帧 0、转换最长用时小于一个交帧间隔。期望值由锁到的时序推出，不写死分辨率。没有信号源、有 5V 而 TMDS 时钟为 0、另有应用在采集或开发板上没有 ffmpeg 时 `hrx-check` 的末行是 `INVALID`，信号超出能力或驱动没报请求的格式时是 `SKIP`，切片都判 `INVALID`（skipped）并带出读数；末行与错误行的写法见[接收控制器的测试](../controller/testing.md#末行与错误行)。下面各条是逐项诊断的写法。


`conv` 与 `conv neon` 组覆盖全尺寸 1920×1080 BGR24 八条静态彩条（每条 240 像素宽），三种输出（图像大小分别为开发板实测的 3 110 400、4 147 200、8 294 400 字节）逐像素核对既有色值表与帧尾哨兵，同时核对直接读帧缓冲整帧转换、64 位分期副本转换与四段 `HrxConvRows` 行范围转换三者的输出逐字节一致；`conv neon` 组在 x64 主机上经 `hrx_neon_host.h` 同语义内联兼容头原样编译 `hrx_conv_neon.c`，对覆盖全部 256 个字节值的有限范围展开、1920×1080 八条彩条（BT.709/BT.601 × 全范围/有限范围）、1920×1080 伪随机内容一帧，以及奇数宽高、非 16 倍数尾部、非紧致源/目标行距与缩放边界（`1919×1079`、`33×17`、`18×19`、`1×1`、`1918×1078`、`34×18`、`1280×720→1920×1080`）逐字节核对 NEON 与标量 C 完全相同（0 字节差异）且源帧缓冲只读未改写。`stage timing` 组输入开发板实测转换耗时（8185～48098 µs）与缓存维护耗时（99～345 µs），核对五档直方图（`[0, 8000)`、`[8000, 12000)`、`[12000, 16000)`、`[16000, 24000)`、`>= 24000` µs）分档边界、同一循环多帧连续交出时按 `KsStreamPointerAdvance` 返回时刻更新下一帧等待起点，以及 `ACQUIRE` 清零复位。彩条与随机帧均为主机内存中的合成输入，不绘制到屏幕，不存在画面闪烁。

采集结束后读取 `hrxdiag frame stats` 与驱动日志的 `pin: stop summary` 行：转换平均与最大值应小于一个交帧间隔（1e6 × 交帧率分母 ÷ 分子 微秒），丢帧增量不超过 2，时间戳守护触发数为 0；汇总行的格式为 `pin: stop summary: bands N, completed C, delivered D, dropped N (ring R, incomplete I, layout L, ts_guard T), stabilize_black S, conv avg A us max M us [B0/B1/B2/B3/B4], cache avg A us max M us [B0/B1/B2/B3/B4], wait avg A us max M us [B0/B1/B2/B3/B4], sched avg A us max M us, stall_restart X, error_restart Y`，`bands` 是本次采集用过的最大条带数，`ts_guard` 只出现一次；`stall_restart` 与 `error_restart` 是同一代号内 DMA 不出帧或被 DPC 错误停止后由引脚重新"开始"的次数，正常采集时为 0。汇总行之后紧接 `pin: stop conv cpu: bands N, fast/slow/migrated band0 F/S/M, band1 F/S/M, band2 F/S/M, band3 F/S/M, wait_over_1s W (thread affinity 0xA, efficiency classes L..H)` 一行：第 0 条带是处理线程，第 i 条带是工作线程 i，没有用到的条带为 `0/0/0`；本板 `affinity 0xF0`、`classes 0..1` 时各条带的 `slow` 应为 0（处理线程与工作线程只在 Cortex-A76 上转换）；`affinity 0x0` 表示没有读到大小核之分，这时 `fast` 与 `slow` 的比例就是转换落在两类核上的比例；`wait_over_1s` 是处理线程等工作线程超过 1 秒的帧数，正常为 0。设备上下文在正常停止后保留分段耗时与直方图计数，下一次成功 `ACQUIRE` 才清零。主机转换耗时仅作参考，开发板需实测三种格式的分段耗时、五档直方图与帧数。

分带并行转换的开发板判据（信号源接 `HDMI IN`、锁定到任一受支持的时序）：

1. 缺省条带数：`ConvBands` 不设（缺省 2），NV12、YUY2、RGB32 各 `ffmpeg -f dshow … -rtbufsize 512M -t 10` 一次，每次结束取 `pin: stop summary` 与 `pin: stop conv cpu` 两行和 `hrxdiag frame stats`。期望：`stop summary` 有 `bands 2`；三种格式 `conv max` 都小于一个交帧间隔（1e6 × 交帧率分母 ÷ 分子 微秒；例如开发板实测的 60 Hz 为 16,667 µs）；帧数 = 交帧率 × 采集秒数（±1%，同 [Windows 采集接口的测试](../avstream/testing.md)；开发板实测的 60 Hz、10 秒为 594～606）；`dropped` 不超过 2；`ts_guard` 0。只记录：`conv avg`、五档直方图、`sched` 最大值、FIFO 上溢与 `incomplete`（与单线程转换时 YUY2 47 次、RGB32 25 次的上溢对照，没有出处，不设门槛）。
2. 条带数对照（只记录）：`ConvBands` 在设备启动时读。HDMI 输入运行过的那次开机里禁用或重启采集设备可能不返回（见[采集驱动 › 禁用设备](../README.md#禁用设备)）。因此不停用、不重启采集设备：在一次开机的最后只写注册表 `ConvBands`（1 或 4），下一次开机的最后只运行 NV12 一次 10 秒，记 `bands`、`conv avg/max`、直方图、FIFO 上溢与 `dropped`；结束时删掉 `ConvBands`，再下一次开机恢复缺省。驱动启动时的 `pin: conversion bands N (…)` 一行写出实际条带数与工作线程数。

活动复制与释放的主机用例只证明纯状态转换。尚需在开发板采集中停止、移除、正常信号 Abort 与停止失败后重复停止，核对释放等待日志及后续重开；不能把主机 PASS 写成这些硬件生命周期路径已经实测通过。

外设与前提：一台外接 HDMI 信号源接 `HDMI IN`，信号源显示静止的桌面或静止图片；开关 `HdmiRxEnable` 为 1，开机后 `hrxdiag signal` 为 `LOCKED`。不开任何采集应用。

1. `hrxdiag frame stats`：退出码 0，打印缓冲池布局与计数；导出之前完成帧数为 0。
2. `hrxdiag frame`（管理员）：退出码 0，打印锁定的宽高与 `HrxFrameLayoutCompute` 给出的存储格式码、Y 行距与缓冲字节数（Y 行距 = 宽 × 位深 ÷ 8，缓冲按 64 KB 向上取整；开发板实测的 1920×1080 RGB 为存储格式 0、Y 行距 5760、缓冲 6 225 920 字节），`DMA_CONFIG4` 读回 `0x1E7`，文件路径为 `C:\rock5t\hdmirx\frames\frame-<序号>.bin`，路径行到 `.bin` 结束、其后没有乱码；工具随即写出同名 `.bmp`（写出失败时工具打印原因并以 1 退出）。取回 `.bmp` 仅排障用，不作判据；判据以 `frame` 片的程序读数为准。在信号源上打开一个菜单后再导出一次：新 `.bmp` 有菜单（只作排障记录）。
3. 再运行一次 `hrxdiag frame stats`：计数里总线错误、FIFO 上溢与 FIFO 下溢为 0；完成帧数与行标志、DMA 空闲的事件次数按锁定交帧率增长。
4. 开关为 0（或信号未锁定）时 `hrxdiag frame`：退出码 1，结果为 `STATUS_DEVICE_NOT_READY`，驱动日志有一行"没有打开 DMA"的原因（frame-dma/design.md 的"配置与开始"）。
5. 信号源能输出 YCbCr（4:4:4 或 4:2:2）时重复第 2 步：`.bmp` 是 Y 平面的灰度图，亮度内容与信号源一致。

第 2 步的路径与 `.bmp` 以开发板实测为准：主机的工具用例合成出参，`.bmp` 也写在电脑上，用例通过只证明工具侧的解码与转换，不据此把第 2 步记为通过。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module HRX-CAP-FDMA[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- 主机单测（骨架 `test/hosttest_hrx.c`、共用头 `test/hrx/hosttest_hrx.h` 与 `test/hrx/` 下各组的 `test_*.c`）与另外三个采集模块共用，不写进源码行；`L2` 一项运行它。
- `hdmirx/hrx_calc.h`（伞头）及 `hrx_calc_frame.h`、`hrx_calc_pin.h` 的纯函数按设计归接收控制器（[接收控制器的代码位置](../controller/README.md#代码位置)），不写进本表的源码行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:hdmirx/hrx_dma.c`、`gpu-win:hdmirx/hrx_conv.h`、`gpu-win:hdmirx/hrx_conv.c`、`gpu-win:hdmirx/hrx_conv_neon.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-hrx.ps1` | `^SELFTEST-HRX: PASS$` |
| `perf` | 切片 | `HRX-CAP-FDMA:perf` | — |
| `frame` | 切片 | `HRX-CAP-FDMA:frame` | — |

- `frame` 无人值守：先跑 `smoke`，再由 `hrx-check -Mode frame` 调 `hrxdiag frame compare`（`FRAME` 模式 2）。驱动在池准备后、DMA 打开前把 Y 与 UV 平面首、中、末行写毒值；导出取到第一块后先失效缓存再数残留（残留不为 0 写 `ERR … obj=block0.plane<P>.row<R> field=poison_left`）；另取第二块完成帧，两块序号与 ISR 时刻必须严格增加；16×9 网格哈希、覆盖率、相邻行差的最小值（0 或 64 偏移）、量化越界比例只记 `STAT`；两次导出间隔 1 秒再比网格哈希，变化次数只记。第一块是 BGR24 时驱动用同一份 `hrx_conv.c` 生成 NV12、YUY2、RGB32 三份（`frame-<seq>-nv12/yuy2/rgb32.bin`），工具用同一组定点系数重算并逐字节比，差异不为 0 写 `ERR`；两块原始帧不同（画面在动）判 `SKIP` 并写不同像素比例，源不是 BGR24 时也判 `SKIP`。切片约 20 秒，没有信号源时判 `INVALID`（skipped）。开发板导出帧（1920×1080 BGR24）实测：16×9 网格 144 个点都有内容（覆盖 100%），相邻行平均绝对亮度差在 0 偏移最小（1.558，64 偏移为 5.275），行距与打包正确。
- `perf` 无人值守，但要事先把外接信号源接在 `HDMI IN`（任一能锁定的时序）；切片按锁定到的宽高与交帧率推算期望值，没有信号源时切片判 `INVALID`（skipped）。
- `frame` 的画面读数与判据（开发板 `frame-a.bmp` 实测）：覆盖率与行差只写 `STAT`（黑边、压缩噪声会影响，不作门槛）；`coverage=0` 且 `row_diff=0`（全黑/无内容）写一行 `SKIP … obj=frame field=picture want=content got=black basis=frame-a`（不判 FAIL），行没写由毒值残留的 `ERR … poison_left` 证明；行偏移非 0 才判 `ERR … obj=frame field=row_offset want=0`（basis `frame-a:row_diff 1558 at 0, 6564 at 64`）。这两组数按 16×9 网格非零点算覆盖、行步 4 列步 8 算相邻行差（64 是行字节偏移、与 `HrxFrameRowDiff` 同一算法；驱动出参的 `CoveragePermille` 是非空行比例，正常帧两者都是 1000），实测导出帧 `frame-a.bmp` 读数为 `coverage=1000 row_diff_0=1558 row_diff_64=6564`。hosttest 的 frame judge 用同一组读数作硬编码期望。
- 毒值只写在池准备后、DMA 打开前；正常完整帧由 DMA 覆盖。交付路径（`hrx_pin.c` 的 `HrxPinProcess`）不另检查毒值，异常帧的毒值会随画面交给应用；后续若要更严格应在交付前检查，本次不改驱动行为。
- 转换耗时的门槛（小于一个交帧间隔，1e6 × 交帧率分母 ÷ 分子 微秒；开发板实测的 60 Hz 为 16,667 µs）与交帧率的 ±2% 见上文"开发板测试"一节。

## 验证记录

| 驱动包 | 结论 |
|---|---|
| 30.0.1122.511（2026-11-22） | 信号源 1920×1080 60 Hz RGB，`hrxdiag frame` 导出一帧：满足。路径行 `C:\rock5t\hdmirx\frames\frame-1.bin` 之后没有乱码，同时写出 `frame-1.bmp`（6,220,854 字节），图像与信号源的桌面一致 |
| 30.0.1122.511（2026-11-22） | 三种格式各采集 10 秒，驱动的丢帧仅在 ffmpeg 启动前后一两帧：不满足。`nv12` `completed 609, dropped 315`，`yuyv422` `completed 609, dropped 321`，`bgr0` `completed 611, dropped 242, fifo overflow 46` |
| 30.0.1122.511（2026-11-22） | `hrxdiag frame stats` 的转换耗时为有效读数：满足。平均 / 最大 `nv12` 31,557 / 36,724 µs，`yuyv422` 32,338 / 33,345 µs，`bgr0` 25,254 / 26,612 µs，均长于 60 Hz 的帧周期 16.7 ms |
| 30.0.1203.1332（2026-12-03） | 采集设备停用、启用各一次，收尾序列先挡住"开始"：满足。`Disable-PnpDevice` 用时 1,410 ms、随后状态 `Error`，`Enable-PnpDevice` 用时 797 ms、3 s 后 `OK`；日志依次为 `I hdmirx: stop device`、`I hdmirx: dma: start fenced (stop device): the frame DMA is not opened again until the device starts or returns to D0`、`I hdmirx: remove device`，启用后 `I hdmirx: start device done`；没有 `dma: adapter release skipped`。没有接信号源（`the signal is not locked, the frame DMA stays off`），帧 DMA 打开着时的收尾本次没有走到 |
| 30.26.1217.1818（2026-12-18） | 外接信号源（Steam Deck，1920×1080p 60.00 Hz RGB 24-bit，开发板实测）：`HRX-CAP-FDMA:frame` PASS（毒值 `17280 B` 零残留 `Y 0/0/0 U 0/0/0`、`coverage=1000`、`row_diff=1100 at offset 0`、`range_out=0`、`fresh=yes sequence=1->2`，`nv12`/`yuy2`/`rgb32` 与参考逐字节 `diff=0`；整片用时 `59.4 s` 超过当前预算 `40 s` 需顺手调高预算）；`HRX-CAP-FDMA:perf` PASS（11/11，`nv12` `60.00 fps / max 2734 us`、`yuyv422` `60.00 fps / max 2757 us`、`bgr0` `60.00 fps / max 1825 us`，全部 `dropped 0, fifo overflow 0`） |
