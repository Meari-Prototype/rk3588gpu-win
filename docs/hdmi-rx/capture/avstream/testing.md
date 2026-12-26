# Windows 采集接口的测试

- 文档号：`HRX-CAP-AVS`。

本文件写本模块的主机单测与开发板测试。主机单测在电脑上运行；开发板测试在驱动包安装后进行。

## 主机单测

`pwsh -NoProfile -File test\run-hrx.ps1`：MSVC x64、`/W4 /WX` 编译骨架 `test\hosttest_hrx.c` 与 `test\hrx\test_*.c` 并运行，0 警告，逐条 `ok`，最后一行 `RESULT: PASS`。本模块的单测组与输入：

| 组 | 内容与输入 |
|---|---|
| `HRX-CAP-AVS-DRV` | 资源解析 `HrxParseResources` 与自映射块表。输入：`HRX0` 的 `_CRS` 的真实顺序（[controller/design.md](../controller/design.md)"HRX-CAP-CTRL-ACPI ACPI 节点"一节：内存 `0xFDEE0000`+`0x6000`、中断 GSIV 211、`GpioInt` 脚 15 带 `CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT` 标志），另加设想组：内存长度不足、起点不符、多一块内存、没有内存、没有中断、第二个中断缺失或不带标志、未知描述符、窗口长于最小值 |
| `HRX-CAP-AVS-PROP` | 诊断结构的布局：`HRX_DIAG_STATE`、`HRX_DIAG_LOG`、`HRX_DIAG_POWER`、`HRX_DIAG_PROBE`、`HRX_DIAG_EDID`、`HRX_DIAG_HPD`、`HRX_DIAG_FIVEV`、`HRX_DIAG_DDC` 的版本、大小与逐字段偏移，属性号（`EDID` 4、`HPD` 5、`FIVEV` 6、`EDID_WRITE` 7、`DDC` 10）、只读探测的 11 个偏移与 `DDC` 的两张偏移表（4 个引脚寄存器与 10 个接收控制器寄存器的顺序，读出表不含 `GLOBAL_TIMER_REF_BASE`、`CORE_CONFIG` 与 `DMA_STATUS14`）（[controller/platform.md](../controller/platform.md) 的"只读探测的 11 个偏移"表），`hrxdiag` 按同一套偏移解码；`STATE` 为版本 6、128 个原因槽、9200 字节，大小等于 `HRX_DIAG_STATE_SIZE`（336 + 槽数 × 68 + 160）；另有五组：拒绝路径的出参（`diag reject`：POWER、EDID 写、HPD、FIVEV、PROBE 的 `Result` 与第二个字段按开发板实测的 `0xC00000A3` `STATUS_DEVICE_NOT_READY`、`0xC000009C` `STATUS_DEVICE_DATA_ERROR` 填写，写成字节后按 `hrxdiag` 读的偏移取回，断言 `Result` 不是 0；成功时同一偏移读到 0），去重键总数（`diag reject keys`：扫描 `hdmirx/` 的 `.c` 与 `.h`，跳过注释与预处理行，按转发表 `gHrxKeyFns` 取 `HrxLogRejectOnce`、`HrxHwLogNotReady`、`HrxDiagSwitchBusy` 与三个守卫的键参数，字面量各算一个键、条件表达式的两个分支各算一个；现有 120 个不同的键，核对不超过 `HRX_DIAG_REJECT_SLOTS`；非字面量的键参数必须出自转发表里的函数；另有一段合成源码核对扫描器本身：注释与宏里的调用不算，跨行与相邻字面量拼接算一个键，不在转发表内的转发函数报为未知），快照比较（`diag reject`：两份 `snapshot regs`，只差 `SYS_GRF 0x384` 与 `GPIO2 0x070`，排除后相同、不排除时不同，排除下标由 `HrxDiagSnapCompareSkip` 指向这两项），专属输入（`diag input`）与标准属性（`std props`：`PROPSETID_VIDCAP_VIDEODECODER` 三个出参（`CAPS` 40、`STATUS` 32、`STATUS2` 36 字节，`KSPROPERTY` 头 24 加字段）与 `KSPROPERTY_DROPPEDFRAMES_CURRENT` 出参（48 字节）的大小，`SignalLocked` 的判定——已锁定且受支持（[design.md](design.md) 的"标准属性"；判定规则在 `hrx_filter.c` 的处理函数里，本节按同一规则复核）——真实输入是开发板实测的 1080p 读数解码出的信号描述：判 1，同一描述未锁定判 0，宽 4098（超过能力上限）判 0） |
| `HRX-CAP-CTRL-HPD` | 5V 去抖 `HrxFiveVDebounce`（`hdmirx/hrx_calc_pwr.h`）：恰 7 次低判"有 5V"、6 次低判无的边界与全低、全高、乱序 7 次低；[controller/platform.md](../controller/platform.md) 的 Windows 实测电平（`GPIO2 0x070` = `0xFF1137CB`）作为真实输入 |

主机 `avs pin` 组核对 DMA 整数凭据：第二个过滤器实例不能抢占、非所有者的 `STOP` 不解除占用、停止失败仍拒绝新采集、设备资源释放后旧凭据不能停止新引脚、序列跳过 0。释放中状态与旧 `STOP` 清 owner 交错时，新凭据仍不能提前领取；释放后仅新 token 能登记，旧 token 与重复 `STOP` 不影响新 owner。时间戳用例使用开发板实测帧导出的 `isr time` 基值 `14,543,978,310` 按 `166,667` 递增（首帧帧龄 `20,000`、锚点流时间 `1,000,000`、中途丢弃 `k = 2`），核对交出序列为 `980,000`、`1,146,667`、`1,480,001`、`1,646,668`、`1,813,335` 且丢帧后的首帧带数据不连续标志；另用黑帧在 `k = 1` 之后 `10,000` 写出再收到 `k = 1` 的场景核对倒退样本与间隔小于半帧（`83,333`）的样本均被时间戳守护丢弃并计入 `ts_guard`；同一守护落在稳定期换黑帧上时只记 `stabilize_black`，落在纯节拍黑帧上时不计丢帧。锚点按"流时间与精确中断时间的同一时刻对"建立：首帧帧龄 `120,000` 大于锚点流时间 `50,000` 时首帧钳为 0、锚点流时间平移 `70,000`，第 2、3 帧为 `166,667`、`333,334`；首帧帧龄 `200,000` 大于"锚点流时间 `10,000` + 半帧 `83,333`"时（不平移则第 2 帧为 `-23,333`，被守护丢弃并计真实丢帧），`k = 0`～`5` 全部交出为 `0`、`166,667`、`333,334`、`500,001`、`666,668`、`833,335`，`ts_guard` 与 `dropped` 为 0。信号已连续锁定 300 秒开流时首帧即交输入画面且 `dropped` 为 0；开流前 0.5 秒锁定时前 30 帧交黑帧并计入 `stabilize_black`、满 1 秒后切入输入画面且 `dropped` 保持 0。100、200、300 µs 的转换耗时样本与 400、600、800 µs 的缓存维护耗时样本分别核对平均值与最大值。纯函数与驱动使用同一实现，不新增测试脚本。

同一组按开发板拔插窗口实测的代号序列核对流的规则 `HrxPinStreamRule`：信号描述由开发板原始读数（1080p 的 `BoardRawDiag`、720p 的 `BoardRaw720a`，帧率改为实测的 59.93 Hz，即帧间隔 166,864）解码后经 `HrxSignalPublish` 逐代发布，得到第 3 代锁定 1920×1080p60 → 第 4 代拔线 → 第 5 代锁定 1920×1080p60 → 第 6 代无信号 → 第 7 代锁定 1280×720p59.93，协商 1920×1080 NV12。核对：3 → 4 停 DMA、不重开、交黑帧；4 → 5 重开、源一侧布局不变、锁定满 1 秒前为稳定期黑帧之后为输入画面（锁定时刻取驱动日志的 5328.783817 秒）、第一张输入画面带不连续标志而其间的黑帧不消费它；5 → 6 停 DMA；引脚错过第 5 代（4 → 6）时输出与 5 → 6 逐字节相同；6 → 7 重建源一侧（1280×720 缩放到 1920×1080）并重开；锁定但宽 4098 不受支持时交黑帧；从未建成计划的引脚把锁定信号当作新布局。节拍判定 `HrxPinTickWantsProcess`：锁定满 1 秒后引脚仍持有第 4 代或 DMA 未开时照样调处理函数（开发板上流停住的那一种情形），代号已处理且 DMA 开着时不调；DMA 未开、节拍到期时 `HrxPinFrameAction` 给出黑帧。黑帧节拍 `HrxPinBlackDue`：协商帧间隔 166,666（开发板实测），定时器每 312,500（两个 15.625 ms 时钟中断）才触发一次，1 秒内 33 次触发交出 61 张黑帧（含第 0 秒那一张），采集时刻恰差 166,666，全部通过时间戳守护；落后 600 ms 时从当前时刻重排、不补交积压；帧 DMA 交出一帧后下一张黑帧推迟到 1.5 个帧间隔（249,999）之后。

同一组核对同一代号内的恢复（协商帧间隔 166,666，开发板实测；ISR 时刻基值 `14,543,978,310`）：`HrxPinStartNeedsRetry` 对闸忙与"成功返回却未打开"且计划已建成时要求重试，已打开、没有计划或硬失败时不重试；`HrxPinStartRetryDue` 在闸忙之后满 200 ms 才重试，代号未处理或 DMA 已开时不重试；锁定满 1 秒而 DMA 未开时节拍调处理函数。`HrxPinDmaLost`：同一代号内引脚没有停 DMA 而 DMA 已关时判为被错误停止，代号变化或引脚自己停过时不判。`HrxPinDmaStall`：距最后一次 DMA 空闲中断恰 3 个帧间隔时不判，多 1 个 100 ns 判为补交黑帧，满 500 ms 判为停止并重新"开始"，起点取空闲中断与打开 DMA 的较晚者，5 帧/秒时 400 ms 的正常间隔不判；不出帧时节拍调处理函数。按开发板拔线时 DMA 开着却没有中断的情形，最后一帧之后每个帧间隔处理一次：第 4 个帧间隔起补交黑帧，到第 30 个帧间隔共 29 张，首张与最后一帧相差 249,999，此后相差 166,666，全部通过时间戳守护，第 31 个帧间隔停 DMA 并重新"开始"。`HrxPinRunEnterFirst`：`ACQUIRE` 之后第一次进 `RUN` 清零环计数，`RUN` → `PAUSE` → `RUN` 不清，下一次 `ACQUIRE` 重新清标志。

同一组的 `dma start fence` 节核对 `FRAME` 导出与采集引脚按同一规则领、放 DMA 占用凭据：起始 `owner` = 0、`serial` = 41，导出让 `HrxPinDmaClaimGated` 领到 42、引脚领不到（出参 `token` 保持 0）、导出停止成功后清 `owner` 且引脚领到 43、引脚持有时导出领不到、引脚停止失败（`HrxPinDmaRelease` 的 `StopDone` 为 0）后 `owner` 仍为 43 且导出仍领不到、适配器释放期间（`DmaResourceRelease` 为 1）owner 清零也领不到、释放结束后导引领到 44。同一节另核对 `HrxDmaStartGate` 的 8 组取值与收尾序列的先后：挡标志 1 与 2 都判 `HRX_DMA_START_FENCED` 且先于开关与控制状态，其后是开关为 0（`HRX_DMA_START_DISABLED`）与控制状态不是 `IDLE`（`HRX_DMA_START_NOT_IDLE`）；收尾置挡、`停止` 关掉 DMA 之后 `HrxPinDmaLost(1, 0, 1)` 判 DMA 丢失、引脚置重试后 `HrxPinStartRetryDue` 到期即重试、下电之前控制状态仍是 `IDLE` 时判 FENCED（对照为没有挡标志时打开）、`HrxPinStartNeedsRetry` 在"开始"成功而未打开时保留重试、下电之后与回到 D0 清挡之后再判。真实输入是开发板实测的 1080p 读数解码出的信号描述（受支持、计划可建成）；置挡、重试与凭据交接的先后在开发板上没有出现过，先后是设想值。

同一组用开发板 1080p 原始读数构造同引脚 720p→1080p 工作区：实际容量 8,000 与需要量 12,000 分开，分配失败保留旧指针和容量并以 `HRX_CONV_MAP_SPACE` 拒绝大计划，成功替换后写 3,000 项且首尾哨兵不变。NV12、YUY2、RGB32 分别输入正、负 1 与正、负“紧密值减 1”的 pitch，另含 `INT32_MIN`，全部得到各格式紧密 stride；0、相等与更长 pitch 的既有用例保留。

布局检查使用开发板原始读数解码的 1080p 与 720p 描述：相同布局通过、实际块短于计划时拒绝、1080p 计划遇到新 720p DMA 布局时拒绝。布局不符分支另经跟踪取帧/归还原样交错，确认活动数归零且块回空闲。短块不读取，换尺寸等待下一次信号代号重建后再取帧。

主机 `buffer ring` 组按状态机输入事件序列产生两个 `COPYING`：关闭新取帧后活动数为 2，重复关闭幂等，新取帧返回 -1 且输出清零；第一次归还不满足释放完成，最后一次归还才满足，重复归还不下溢。另覆盖正常 `Abort` 保留活动块、释放等待由原归还完成，以及复位并重新打开后的正常取还和无活动重复关闭。`pin kick drain` 组另核对专用高优先级唤醒线程与引脚生命周期的排空状态机（`HRX_PIN_KICK_STATE`）：引脚单调序号从 1 递增且跨 64 位回绕跳过 0；`STOP` 在持 `Processing Mutex` 期间立即清除 `RunningSerial` 而不阻塞正在运行的唤醒线程；`Close` 在外层 `Filter Control Mutex` 下按该引脚序号经 `HrxPollStep` 有界排空（即使另一引脚同时登记也不混淆，一直等待时 2000 ms 有界超时）。这些用例核对状态交错，不是开发板 STOP/REMOVE 压力实测。

## 开发板测试

判据切片 `HRX-CAP-AVS:edge`（`board-checks.psd1`，`hrx-check` 两步约 16 秒；控制台一步经计划任务运行，切片实测 51.6 秒与 62.1 秒，预算 90 秒；屏幕上是 Edge 页面显示的信号源静止画面与每秒更新一次的文字）：先跑接收控制器的 `smoke`，再在控制台会话里用 Edge 打开包根的 `hrx-capture.html`（URL 带锁定到的宽、高、扫描方式与交帧率），从第 4 秒起读页面写进窗口标题的 `Settings`、`Track delivered` 与 `Track total` 三行，然后关窗并读到驱动的 perf 行变为 `none`。判据：`Settings` 的宽高与帧率等于锁定值（帧率按驱动的 FrameNum/FrameDen，±1%）；`Track delivered` 与 `Track total` 的平均不低于锁定交帧率的 95%（`$HrxEdgeMinPct`）；关窗之后 5 秒内引脚停止（门槛都是 [推断]，写在 `tools/board/hrx-check.ps1` 的注释里）。切片与上一段只要一台能锁定的 HDMI 信号源接在 `HDMI IN`，不要求 1920×1080 逐行；隔行时交帧率 = 场率 ÷ 2，页面与 ffmpeg 都用这个值。没有信号源时切片判 `INVALID`（skipped）；信号超出能力、浏览器协商出的时序与锁定值不同或浏览器没有 `track.stats` 时 `hrx-check` 的末行是 `SKIP`（切片同样判 `INVALID`、skipped），都带出读数；末行与错误行的写法见[接收控制器的测试](../controller/testing.md#末行与错误行)。开发板实测：Edge 一轮的停止汇总按整段平均是 24.97 帧每秒，但 Edge 在打开约 60 秒时已关窗、引脚 250 秒之后才停，整段平均不代表打开期间的帧率；本切片读打开期间的每秒标题读数，并单独判关窗之后引脚是否及时停止。


- 安装驱动包与测试 ACPI 表后：`Get-PnpDevice -InstanceId 'ACPI\RKCP3008\0'` 为 `OK`、类为 `Camera`；采集驱动的日志 `C:\rock5t\hdmirx\logs\hdmirx-kernel.log` 有设备启动各行。
- `hrxdiag state` 与 `hrxdiag log [-Follow]` 可用；`hrxdiag state` 的版本行为 `(structure v6, 9200 bytes)`，rejections 一行写出 128 个槽（`none (128 slots)` 或 `N of 128 slots used, …`）；找不到设备时 `hrxdiag` 打印 `hrxdiag: device not found (ACPI\RKCP3008)` 并以 3 退出。
- `hrxdiag power on` 与 `power off`（管理员）：结果为 0 时退出码 0；"能否上电"不通过时退出码 1 并打出结果的状态码，失败步在出参里（块名与原因在驱动日志）。已上电时再 `power on` 直接成功（幂等）。
- `hrxdiag probe <0|1> [次数]`（管理员）：逐次打印三份快照与（模式 1 的）11 个读数，最后汇总。模式 0 的判据：结束快照与上电前相同，比较排除 `SYS_GRF 0x384` 与 `GPIO2 0x070` 两项实时输入（输出的那一行只写排除项的名字）；模式 1 的判据：11 个读数没有 `0xFFFFFFFF` 且各次相同。探针命令不写接收控制器的任何寄存器。
- `hrxdiag edid write [档位]` 与 `edid read`（管理员，需先 `power on`）：write 的退出码 0 表示回读 256 字节一致，不一致时打出 `STATUS_DEVICE_DATA_ERROR` 与第一个不符的偏移并以 1 退出；read 打印结果、最近一次写入的档位、256 字节（行首是十六进制字节偏移）与解码，结果为 0 时退出码 0。改变状态的请求之间互斥（并发请求的结果为 `STATUS_DEVICE_BUSY`）；EDID、EDID_WRITE、HPD 与 `5v` 在未上电时结果 `STATUS_DEVICE_NOT_READY`，`edid read` 只打印结果与档位、不打印字节，四条命令都以 1 退出。
- `hrxdiag hpd on|off`（管理员，需已上电）：置位要求 EDID 已写入；没有写入时驱动拒绝，工具打印 `result 0xC00000A3 (STATUS_DEVICE_NOT_READY)`、电平仍是撤销、退出码 1。所有属性的操作结果都在出参的 `Result` 里（属性一律 GET；`SET` 请求的出参缓冲不交给驱动）。
- `hrxdiag 5v`：打印结果、10 个采样、去抖结果、GPIO 中断计数与是否轮询；不需要管理员；未上电时结果 `STATUS_DEVICE_NOT_READY`、退出码 1。
- Edge 打开 `tools/board/hrx-capture.html`（Media Foundation 与 Frame Server 的判据）：页面列出视频输入设备、自动选中友好名 `ROCK 5T HDMI Input` 的那台，并按 URL 参数（锁定到的宽、高、扫描方式与交帧率；隔行时是折半后的交帧率）作为 `getUserMedia` 的理想值打开（首次要一次相机权限），`<video>` 显示信号源的画面。页面每秒还把 `Settings`、`Track delivered`、`Track total` 三行写进 `document.title`（固定前缀 `HRXCAP`，标题不是画面），脚本在会话 1 按本次 `--user-data-dir` 找浏览器进程、读这个标题。页面的文字行与含义：
  - `Settings: <width>x<height> @ <frameRate>`：`videoTrack.getSettings()` 的取值，即浏览器协商到的宽、高与帧率，每次打开后写一次。
  - `Presented: <n> fps (requestVideoFrameCallback)`：浏览器送去合成的帧率，取回调元数据 `presentedFrames` 的差值。`requestVideoFrameCallback` 只在"a new video frame is sent to the compositor"时回调，"if there is a heavy load on the main thread, we might not get a callback for every frame (as measured by a discontinuity in the presentedFrames)" [参考: ext-src\w3c-video-capture-rate\wicg.github.io-video-rvfc.txt:685-695]，`presentedFrames` 是"A count of the number of frames submitted for composition" [参考: ext-src\w3c-video-capture-rate\wicg.github.io-video-rvfc.txt:734-737]。这个数受浏览器合成与显示刷新影响，不归本驱动，只记录读数。
  - `Track delivered: <n> fps (track.stats)`：`videoTrack.stats.deliveredFrames` 的差值，即轨道交给接收端的帧率。规范的定义是帧"was delivered to a sink or would have been delivered to a sink, if one was connected" [参考: ext-src\w3c-video-capture-rate\w3c.github.io-mediacapture-extensions.txt:444-448]。
  - `Track total: <n> fps, discarded <d>`：`totalFrames` 的差值（"the total number of frames that have been processed by this source"），以及同一间隔内 `discardedFrames` 的差值（为凑目标 `frameRate` 而丢弃的帧）；`totalFrames` 减去另两项是其它原因丢的帧 [参考: ext-src\w3c-video-capture-rate\w3c.github.io-mediacapture-extensions.txt:450-461]。
  - 浏览器没有 `videoTrack.stats` 时，后两行都写 `track stats: not supported by this browser`。帧率按两次刷新之间实际经过的时间折算成每秒帧数并取整；每次打开后的第一秒只取基准，显示 `measuring`。

  判据（Edge 打开页面后读第 4 秒以后的窗口标题读数，关闭 Edge 后取采集驱动日志里这一次的 `pin: created`、`pin: acquired`、`pin: stop summary`、`pin: stop conv cpu` 四行）：
  - `Settings` 的宽高等于锁定的宽高、帧率等于锁定的交帧率（按驱动的 FrameNum/FrameDen，隔行时场率 ÷ 2；±1%）。浏览器协商出别的时序时 `hrx-check` 写 `SKIP` 并带读数，不判 FAIL。
  - `Track delivered` 与 `Track total` 的平均不低于锁定交帧率的 95%（`$HrxEdgeMinPct`；浏览器不支持 `track.stats` 时本项写 `SKIP`，不由驱动交帧率代判）。
  - `pin: stop summary` 的交帧率 `delivered ÷ 采集秒数` 不低于锁定交帧率的 95%（采集秒数取 `pin: acquired` 到 `pin: stop summary` 两行的时间差）；这是驱动一侧，与标题读数分开判。
  - 只记录：`Presented` 一行（没有出处，不设门槛）；`pin: created` / `pin: acquired` 行的 `subtype code`（Edge 选的格式：0 为 NV12、1 为 YUY2、2 为 RGB32）。驱动交帧率达标而 `Track delivered` 偏低时，丢帧在浏览器的采集一侧；两者都达标而 `Presented` 偏低时，少的是浏览器合成，不归本驱动。

  页面不画任何闪烁内容：背景固定、文字每 1 秒更新一次、没有颜色交替；页面绘制的内容在该文件头注释里逐项写明（安全规则：任意 1 秒内大面积的亮暗或颜色变化不超过 3 次，依据 WCAG 2.3.1 与 ITU-R BT.1702）。首次打开未经授权时页面先用缺省设备打开，授权后自动改选目标设备。
- 接收控制器的上电、下电、探测、EDID、HPD 与 5V 的硬件判据见[接收控制器的测试](../controller/testing.md)。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module HRX-CAP-AVS:edge` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- `acpi/gpu0-ssdt.asl` 里的 `Device (HRX0)` 归 [ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`），这个文件还含其它设备的节点，不写进源码行。
- 接收控制器的 `hdmirx/hrx_regs.h`、`hdmirx/hrx_calc.h`（伞头）及 `hrx_calc_pwr.h`/`_phy.h`/`_sig.h`/`_sigfsm.h`、`hdmirx/hrx_hw.c` 写在[接收控制器的表](../controller/testing.md#判据汇总)里，本表不重复，免得那边一提交本模块的读数就变旧。
- 主机单测（骨架 `test/hosttest_hrx.c`、共用头 `test/hrx/hosttest_hrx.h`、`test/hrx/` 下各组的 `test_*.c`）与 `test/run-hrx.ps1` 由四个采集模块共用；`tools/build.ps1`、`tools/install-resident.ps1` 是全仓的构建与安装脚本。这些文件不写进源码行，`L2` 一项运行主机单测。
- `hdmirx/hrx_diag.c`、`hdmirx/hrx_diag.h` 的私有诊断属性集入口与 `hrxdiag` 按设计归本模块（[README.md](README.md) 的"代码位置"表），写进源码行；接收控制器不重复这两份。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:hdmirx/hrx.h`、`gpu-win:hdmirx/hrx_diag.h`、`gpu-win:hdmirx/hrx_diag.c`、`gpu-win:hdmirx/hrx_driver.c`、`gpu-win:hdmirx/hrx_log.c`、`gpu-win:hdmirx/hrx_filter.c`、`gpu-win:hdmirx/hrx_pin.c`、`gpu-win:hdmirx/rk3588hdmirx.vcxproj`、`gpu-win:hdmirx/rk3588hdmirx.inf`、`gpu-win:hdmirx/rk3588hdmirx.rc`、`gpu-win:tools/hrxdiag.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-hrx.ps1` | `^SELFTEST-HRX: PASS$` |
| `edge` | 切片 | `HRX-CAP-AVS:edge` | — |

- `edge` 无人值守；画面是 Edge 页面上信号源的静止画面与每秒更新一次的文字，不闪烁（页面内容在 `tools/board/hrx-capture.html` 的文件头写明）。
- `edge` 要求外接信号源接在 `HDMI IN`（任意能锁定的时序）；页面按 URL 参数（锁定的宽、高、扫描方式与交帧率）请求理想值，浏览器协商出别的时序或没有 `track.stats` 时 `hrx-check` 写一行 `SKIP`，切片判 `INVALID`（skipped）。

## 验证记录

| 驱动包 | 结论 |
|---|---|
| 0.0.1105.158（2026-11-05） | 带专属输入的诊断属性通过：`probe`、`power`、`edid`、`hpd` 的请求都到达驱动，不再报 Win32 错误 87。不通过：驱动拒绝 `edid write` 与 `hpd on` 时，`hrxdiag` 仍显示 `result 0x00000000`，与驱动日志不符。 |
| 30.0.1122.511（2026-11-22） | 信号源 1920×1080 60 Hz RGB，三种格式各 `ffmpeg -f dshow … -t 10`，帧数 594～606：不满足。帧数 `nv12` 348、`yuyv422` 344、`bgr0` 427 |
| 30.0.1122.511（2026-11-22） | 同上三种格式，ffmpeg 没有 `non monotonically increasing dts` 行：不满足。重复时间戳行 `nv12` 8 行、`yuyv422` 8 行、`bgr0` 22 行 |
| 30.0.1122.511（2026-11-22） | Edge 打开 `hrx-capture.html`，`Frames` 约 60 fps：不满足。Linkr 截图为 `Frames: 29 fps (last second)` |
| 30.0.1122.511（2026-11-22） | 采集中拔线约 9 秒再插回，同一分辨率重新锁定后采集流恢复：不满足。`signal: locked 1920x1080p 60.00 Hz … generation 5` 之后没有 `pin: generation` 行，ffmpeg 帧数停在 `frame= 2879`，到结束没有增加 |
| 30.0.1122.511（2026-11-22） | 信号源改为 1280×720 后的可选模式：满足。`signal: locked 1280x720p 59.93 Hz … generation 7`，结束后的可选模式为 `s=1280x720` |
| 30.0.1122.511（2026-11-22） | 全程内核日志：满足。E 行 0，页错误与超时行 0 |
| 30.26.1217.1818（2026-12-18） | 外接信号源（Steam Deck，1920×1080p 60.00 Hz RGB，开发板实测）：驱动与浏览器均已实测达标——`Settings: 1920x1080 @ 60.00`，`Track delivered` / `Track total` 均值 `57 fps`（95.0%，`discarded 0`），驱动 `pin: stop summary` 交出 `314` 帧（`60.00 fps`，`conv avg 1581 us max 4427 us`），关窗后 `1355 ms` 释放引脚，0 E 行。切片因 `tools/board/hrx-check.ps1:2574-2576` 拼 `$titleText` 漏写 ` fps` 导致 `Get-HrxEdgeChecks` 误判 `got=absent` 报 `SKIP`，补回 ` fps` 后重跑即绿 |
