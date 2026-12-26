# 硬件翻转队列的测试

本文件写主机单测、开发板判据与验证记录。模块的做法见 [design.md](design.md)。

## 主机单测

| 项 | 内容 |
|---|---|
| 组名 | `hosttest_hwfq` |
| 源文件 | `test/hosttest_hwfq.c` 与 `driver/dispout_hwfq_calc.c`；`tdr display order` 一节运行时读 `driver/ddi_tdr.c` 与 `driver/dispout_core.c` 的源文本 |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 通过时的末行 | `SELFTEST-DISP: PASS` |
| 本组的小计行 | `hosttest_hwfq: 190 ok, 0 FAIL, exit 0` |

单测把驱动同一份纯函数编进 x64 用户态程序，逐条打印 `ok` 或 `FAIL`。覆盖范围按微模块分节：

| 节 | 项数 | 覆盖什么 |
|---|---|---|
| `DSP-SCAN-HWFQ-CAP` | 15 | 开关的四种取值；七种声明结果与原因串；挂表判定 |
| `DSP-SCAN-HWFQ-SUB` | 48 | 下一次帧起点与回绕；到时；简单与复杂的逐项比较；提交判定的六步；快照的收进、重建与配置；池满 |
| `DSP-SCAN-HWFQ-EXEC` | 19 | 冻结与未生效时的保留；队首复杂项的三条分支；每层取最后一项；取消与回放的组合；节拍口的选择 |
| `DSP-SCAN-HWFQ-LOG` | 41 | 环形下标；日志缓冲的接受、释放与拒绝；编号为 0 不写；已显示与已取消；没有缓冲时按"从没给过"与"已释放"两种丢弃，含开发板实测的两次停显示（源 0 编号 25、168，源 1 编号 53、160）与清空丢弃一支之后 |
| `DSP-SCAN-HWFQ-LATE` | 17 | 驱动侧晚与系统交来晚：开发板实测的五笔都是系统交来晚、驱动侧不晚；按时与半帧的边界；晚一帧确认时两项都记；目标正好在写入之后第一次帧开始的前一次帧开始；帧长为 0、超出名义帧长的 ±1% 或名义帧长未知时两项都不记，±1% 的两端可用；没有目标时刻、目标为 `UINT64_MAX`、没有写入之后的帧开始或已取消时都不记；相加回绕；节拍口取它自己的帧开始戳（没有节拍口或它还没计数时取全局戳，口号越界时回退），开发板实测第 4 笔用节拍口自己的帧开始只算系统交来晚、用另一个口的才算驱动侧晚 |
| `DSP-SCAN-HWFQ-RPT` | 10 | 类型 18 的上报判定：`FS_FIELD` 开着且有一层的中断目标不是 `UINT64_MAX` 时每次帧开始都报（中断目标 0、开发板实测的编号 53、只有层 1 有目标）；各层都是 `UINT64_MAX`、`FS_FIELD` 关着、没有目标数组时不报；只读前三层；开发板实测段 2 的 95 笔（间隔 2）经过的 190 次帧开始全部上报 |
| `DSP-SCAN-HWFQ-CAN` | 24 | 每层的取消范围；成组复杂项的整组与屏障；两个 DDI 的参数核对；限频 8 与 256 |
| `tdr display order` | 16 | 整卡复位显示一段的调用次序：两个门面里，复位门面清队列先于关叠加窗口、关叠加窗口先于关扫描光圈的窗口、再放显示组件的引用，重启门面清队列先于关叠加窗口；`ddi_tdr.c` 的两个 DDI 各只调一次门面，复位门面在 `HwGate` 独占之前；关扫描光圈的窗口时等未锁存的提交先于读窗口。次序只体现在调用顺序里，没有可抽出的纯函数；这一节去掉注释后在函数体里比各调用第一次出现的位置 |

单测使用的真实输入：

- 开发板实测的 `QueryPerformanceFrequency` 24000000；1080p60 一帧 400000 个计数；另一组用 898 帧 14.94 秒折成 399287。
- 开发板实测的编号 1、2、3 与 53；"已声明、队列空"的入参取开发板原文的 `target flip time 0` 与 `duration 0`。
- 晚显示一节按原样输入开发板实测的五笔翻页（源 0 层 1 的第 1～4 笔与第 16 笔）：目标时刻、写入之后的第一次帧开始、确认显示的帧开始与当时的帧长，例如第 1 笔 135889245154、135889702144、135889702186、399924，名义帧长 400000；边界用例以第 4 笔的帧开始 135892102199 与帧长 399980 为基准。上报一节用开发板实测的编号 53 与第 2 段的 95 笔（间隔 2）。
- 日志一节按原样输入开发板实测的两次停显示：给 64 项，源 1 写过 52 条、源 0 写过 24 条之后释放，再生效编号 53、25；第二次源 0 写过 167 条、源 1 写过 159 条之后释放，再生效编号 168、160（各条数取停设备时合计行的 `shown` 与 `logged cancelled`）。
- SDK 的特殊取值：`UINT64_MAX`、0、`DXGK_HWFLIPQUEUE_TIMESTAMP_CANCELLED`。

## 内核状态机测试

`test/kshim/test_kmd_disp.c` 把驱动源文件整份链接进主机程序（`test\kshim\`，开 ASan），本模块有两个用例。命令 `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp`，通过时的末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。

| 用例 | 核对什么 |
|---|---|
| `hwfq-flush-once` | 调 `RkgDispHwfqFlush`：队列有 3 项（层 1 两项、层 0 一项）时清空，`Count` 归 0，`flushed` 按层逐项累加，写一行 `disp.hwfq: source all queue flushed (tdr reset): 3 entries dropped, 0 logged cancelled`，0xE0E 合计的 `flushed` 为 3；同一处再清掉两项（一项同时翻层 0 与层 1）只计数、不写行，`flushed` 多 3；空队列两处都不写；另一处（`tdr restart`）第一次清掉项写它自己的一行 |
| `tdr-reset-display-order` | 真调 `ResetFromTimeout`（引擎 READY、硬件不在）：队列的 2 项清空，日志里清空行先于 `disp.mpo: planes reset (tdr reset)`、后者先于 `disp.tdr: scanout stop (tdr reset)`；随后的 `RestartFromTimeout` 面对空队列不写清空行 |

计数的起点按原样取开发板实测的两行统计行（整卡复位前 1.7 s 的源 0：层 0 `immediate 397, queued 3, replayed 3, … shown 400, … late 1, os late 154, dropped 0, flushed 0`，层 1 `immediate 601, queued 239, replayed 239, … shown 840, … late 0, os late 399, dropped 0, flushed 0`）；队列里的项是设想值，开发板上复位时队列为空，造不出有条目的清空。

## 开发板判据

判据写成同目录 [board-checks.psd1](board-checks.psd1) 的切片，可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-SCAN-HWFQ[:<切片名>]` 在开发板上直接运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）；下面每条后面的括号是切片名。

- 前提：除第 1、7 条（切片 `off`，`Package = 'any'`）以外的切片声明要 3.2 档的变体包（`Package = 'wddm32'`）：级别 30 的驱动包上系统不允许 `HWFLIPQUEUE`（见下一节）。运行前须先用 `-DdiLevel 32` 生成并安装 3.2 档驱动包，测完装回基线包；装上的包档位不符时该切片在运行步骤之前判 `INVALID`，不出 `SKIP` 行。`queue-late` 以外的切片第一步重启 GPU 设备，`level` 一条核对载入行是 `WDDM 3.2`，作为装对了包的正面读数；`queue-late` 不重启，第一步之前等同一行（结果行 `before.after`），这一行在组首改开关的那次重启时已写出。第 1、7 条在两种驱动包上都可运行。
- 合计不为读取而重启：`gpudiag ports`（Escape 0xE0E）随时读回全部源、全部层的七项合计。`queue-late` 在探针前后各读一次，判增量；`cancel`、`mpo-layer1` 先重启 GPU 设备一次使计数从 0 起，探针运行完之后直接读它。整卡复位共四次（第 6、8 条各两次：两个适配器各挂起一次），不到 `TdrLimitTime`（60 s）内第 6 次蓝屏 `0x117` 的上限，两条之间不另等；每次接着的每台显示器整屏黑约 1～2 秒，同一条的两次相隔数秒；每次只有一次变黑与一次恢复，不闪烁。画面只有 dwm 桌面与探针的深灰底加 48×48 方块（不闪烁）。全部判据不需要人在场，插拔 0 次；重启开发板一律用 `tools/board/reboot-wait.sh`。
- 统计行每 10 秒至多写一次，写出时刻取决于帧开始中断开着没有。判计数的条目读 `gpudiag ports` 的 `hwfq` 行（与停设备时的 `disp hwfq counts:` 同源），不依赖统计行的时刻，也不重启设备去等停设备的那一行。
- `queue-late` 的 `before`、`after` 两步直接以 `pwsh -File gpudiag.ps1 ports` 为步骤程序，输出由运行器收取，增量由判据的算式求出。`cancel`、`mpo-layer1` 的 `counts` 步骤起子进程读 `gpudiag ports` 再收标准输出：`gpudiag.ps1` 的 `Out-Line` 走 `[Console]::Out.WriteLine`，进程内 `& … | Out-String` 收不到管道输出，合计只会写成 `HWFQ-TOTALS none`。子进程用步骤自身 PowerShell 的 `$PSHOME\pwsh.exe` 起，不写裸 `pwsh`：这些步骤由 SSH 服务会话运行，那里的 `PATH` 可能没有 `C:\Program Files\PowerShell\7`。

1. 缺省（`HwFlipQueue` 为 0、`HwSch` 为 1，即 registry 的缺省值；`HwFlipQueue` 不设等价于 0）：内核日志 `DRIVERCAPS` 行 `MaxHwQueuedFlips 0`，没有任何 `disp.hwfq:` 行、合计行与挂表行；`d3d11probe -dflip` 末行 `RESULT pass=3 fail=0`（切片 `off`）。
2. 设 `HwFlipQueue` = 1（`HwSch` 用缺省 1），重启 GPU 设备：挂表行（`DriverEntry` 写，早于另外三行），随后依次有 `hwsch: hardware scheduling declared …`、`feature: HWFLIPQUEUE os enabled 1 … via iface`（或系统不允许的原因行）、`disp.hwfq: hardware flip queue declared: MaxHwQueuedFlips 8 …`；`DRIVERCAPS` 行 `MaxHwQueuedFlips 8`；Linkr 截图桌面完整；新设备实例前几行 `disp.mpo: flip3 … raw` 的 `target flip time` 非 0。系统不允许时记下原因行，按下一节取证；第 3～6、8 条只在系统允许之后运行（切片 `declare`）。
3. 同一配置，`d3d11probe -hwfq`：末行 `RESULT pass=<n> fail=0`（段 1、段 2 各自要求间隔相符的帧不少于 90%）。探针前后各读一次 `gpudiag ports` 的 `hwfq` 一行（全部源、全部层的合计，不认哪个源、哪个口、哪一层）：`shown` 的增量不少于 1（这一段确有翻页显示，否则下一项为 0 不说明什么）；`late`（驱动侧晚）的增量为 0；`os late`（系统交来晚）与 `queued` 的增量只记录，并核对两者没有变小（同一设备实例里计数只增不减，变小说明探针期间设备重启过）；探针之后的合计里 `queued` 与 `shown` 都大于 0。`late` 为 0 的出处：微软硬件翻转队列的文档规定驱动要像系统恰在目标时刻交来那样执行，目标时刻落在一帧中间的翻页在下一次垂直同步显示 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:285-289]，驱动侧晚按定义是比最早可以显示的那一帧再晚半帧以上才显示（见[参考](reference.md#计数器)），每一笔都是驱动没做到规定，没有可容许的笔数。系统交来晚不设门槛：系统何时交来不由驱动决定，开发板实测交来晚的占多数（[平台](platform.md#开发板实测值)）。段 1、段 2 的 `spacing ok` 比例与探针的 `hwfq mode` 行（三段每一帧的呈现方式计数）写进记录：`overlay` 大于 0 说明这些帧直接上了叠加平面，`overlay` 为 0 而 `composed` 接近帧数时应用帧都由 dwm 合成，队列里没有可排的应用帧，`queued` 只有个位数由此解释（切片把它记成 `info`）；内核日志 E 行 0、页错误与超时行 0。本条不为读数重启 GPU 设备，组首改开关时的那次重启之外不再重启（切片 `queue-late`）。
4. 同一配置再运行一次 `d3d11probe -hwfq -cancel`（1.57 起；`-cancel` 一段见本条末尾），段 3 以 `Present(2,0)` 交 6 帧、在仍有未显示的帧时释放交换链并撤窗：之后 10 秒内有取消的结果行（`disp.hwfq: CancelFlips source <S> cancel #<n>: …`）；没有超时恢复，Linkr 截图桌面完整。段 3 用间隔 2：系统按"上一笔开始显示的那次垂直同步 + 间隔 × 帧长 − 半帧"给目标时刻 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:305-311]，间隔 1 的目标落在下一次帧开始之前，驱动按规定立即写入（`immediate`）、不入队。开发板实测（`32.0.1207.803`）：段 1（间隔 1）入队 0 笔，段 2（间隔 2）96 帧入队 95 笔；探针 1.55 的段 3 是间隔 1，释放时队列为空，两个取消 DDI 一次也没被调（取消行与统计行同由显示 DPC 写出，撤窗之后 8 s 统计行照常写出）。前提三条，不成立时判跳过：撤窗时队列里有项，`gpudiag ports` 的合计里 `queued` 少于 60 时队列没有在稳定使用（`idle`）；探针的段 3 是间隔 1（`interval1`，1.55 及以前）；探针释放之前打的 `hwfq seg 3 before release: … <k> frame(s) presented and not yet shown` 里 `k` 为 0（`shown`，已交的帧都已显示；`k` 为 1 照常判，那一帧可能还在驱动队列里）。撤窗时关层 1 的那一笔遇到队列不空时驱动回 `STATUS_RETRY` 并写一行 `… arrived while the plane queue holds …`（`drain`，只记录）：按文档系统等队列里的项完成再重交，有这一行而没有取消行时，读法是系统选了等待而不是取消。60 的出处是开发板实测的同步频率约 60.1 次/秒（[platform.md](platform.md) 的"开发板实测"：1080p60 一帧 400000 个计数 = 24 MHz ÷ 60），即该口 1 秒的帧数：队列稳定使用时这一秒的帧都要经过它（这是由读数推出的采样前提，不是判定门槛）。`logged cancelled` 的增量只记录：同步取消的项按设计不写翻页日志（切片 `cancel`）。开发板实测（`32.0.1207.1321`，探针 1.56）：段 3 释放前 6 帧没显示，层 1 只收到 284 笔内容翻页（探针交了 289 帧），没显示的帧在系统自己的队列里、由系统丢掉，取消 DDI 一次也没被调。原因是按间隔交的帧要等上一笔开始显示才算得出下一笔的目标时刻，驱动队列里同一时刻至多一笔 [推断]，撤窗造不出取消。所以探针 1.57 起加 `-cancel`：段 3 的窗口撤下至少 1 秒后，另开一个盖住主显示器的窗口，用 Presentation API（`IPresentationManager`，呈现面经 DirectComposition 挂到窗口上）先按"尽快"交约 1 秒，再用 `SetTargetTime` 把 6 笔排到 400～650 ms 之后，150 ms 后 `CancelPresentsFrom` 从第一笔起全部取消。系统已把这几笔交进驱动队列时，取消经 `CancelFlips` 到达驱动，`cancel` 照旧判取消行。呈现缓冲是 10 块 `SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE` 纹理（1.58 起）：dwm 只对可显示的缓冲做独立翻转与叠加层，不带可显示位时整段合成，`CancelPresentsFrom` 在合成器里做完，取消到不了驱动。开发板实测（`30.0.1207.1901`，3.0 档、没有硬件翻页队列，探针 1.57 加实验开关）：只带 `SHARED | SHARED_NTHANDLE` 时独立翻转统计 0，这些缓冲从没进 MPO 检查；带上 `SHARED_DISPLAYABLE` 后独立翻转统计 19，缓冲以 `kind displayable allocation` 通过 MPO 检查，第 3 版翻页把它放上层 1。建缓冲之前探针查 `B8G8R8A8_UNORM` 的 `D3D11_FORMAT_SUPPORT2_DISPLAYABLE`，不报或查询失败时这一段跳过。探针打 `hwfq seg3 cancel presentation: supported <0|1>, independent flip <0|1>, buffers MiscFlags=0x00100802 (SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE), displayable format support <0|1>`（查询失败时最后一项写 `n/a` 与 HRESULT）与一行结果（几笔的编号、`CancelPresentsFrom` 的返回值、这几笔最后报的呈现状态、独立翻转统计），切片记成 `cancelseg`；接口不支持、格式不报可显示或某一步失败时探针打 `TEST hwfq_seg3_cancel SKIP reason=<步骤> hr=<HRESULT>`，`cancel` 照常判（没有取消行即失败）。探针跑成了这一段时 `shown` 一条前提不适用。画面：这一段每块缓冲都是同一深灰底加正中同一个 48×48 方块，显示的帧与被取消的帧相同，静止。
5. 同一配置，`d3d11probe -mpo -seconds 20`（画面是深灰底加 48×48 青绿方块，见[图形测试程序](../../../testing/board/graphics-probes/README.md)）：`TEST mpo PASS`；本次设备实例里层 1 的逐层统计行（`disp.hwfq: source <S> layer 1: immediate …, queued …, … shown <n>, …`，每 10 秒至多一行，20 秒的运行里至少一行）`shown` 大于 0，即层 1 的翻页进了本模块、显示并记进翻页日志；没有超时恢复。不判 `queued`：`-mpo` 每帧 `Present(1,0)`，按第 4 条的目标时刻公式，间隔 1 的翻页到时、立即写入，不入队；开发板实测（`32.0.1207.803`）层 1 `immediate 634, queued 0, … shown 634, … late 0`，`gpudiag ports` 的合计 `queued 0, shown 868`。入队与晚显示由第 3 条（`-hwfq` 的间隔 2 一段）判，合计一行只记录。`TEST mpo PASS` 不说明用了叠加平面，探针的 `mpo mode` 行与 `gpudiag disp` 的核对次数只记录，判读见下面的判读表。不用浏览器播放视频作判据：视频内容无法事先查明是否闪烁（P0 安全规则）。核对拒绝时另按平面写取证行 `disp.mpo: check source <源> rejected plane <序号>: layer … window …, format … layout …, allocation <句柄> <宽>x<高>, pid <进程号>, kind <种类>`（[能力与配置核对](../../mpo/caps-check/design.md#拒绝的取证行)）：切片把它记成 `info`，读 `kind`（`dwm primary surface`、`displayable allocation`、`other`）与 `pid` 可知被拒的层 1 平面是应用的可显示缓冲还是 dwm 自己的表面，同一次调用里的其它行给出还有谁的哪个平面（切片 `mpo-layer1`）。
6. 同一配置另设 `EngineReset` = 0，重启 GPU 设备：启动行 `start device: engine reset 0 (EngineReset; …)`。开关的写法、生效与恢复见 TDR 测试的[造整卡复位](../../../kmd/recovery/tdr/testing.md#造整卡复位)；手工运行时跑完把 `EngineReset` 改回 1 并重启 GPU 设备，切片由运行器在组末恢复。`d3d11probe -hwfq` 接连运行中引出整卡复位：本次设备实例的统计行里，某个源各层最新的 `queued` 之和比开始时多出 60 以上（队列在稳定使用；取多出最多的源；按源把各层相加，因为探针的翻页落在哪一层由系统定，开发板实测第 2 段入队的 95 笔都在层 1；60 的出处同第 4 条：开发板实测同步频率约 60.1 次/秒，即 1 秒的帧数）之后运行 `d3d12probe -hang`（`RK_D3D12` = 1）。这个探针在每个渲染适配器上各提交一次死循环作业（开发板上两个，各输出一行 `D12P-HANG a<n> step=hang_submit PASS …`）；开关为 0 时 `ResetHwEngine` 每次都返回失败（`W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (escalate to adapter reset)`），系统升级整卡复位。判：`E tdr: ResetFromTimeout:`、`tdr: ResetFromTimeout done`、`tdr: RestartFromTimeout done` 的行数都等于拿到 `device_reset` 的适配器数（`-hang` 写的 `D12P-HANG a<n> step=removed_reason PASS … name=device_reset` 的行数；每次挂起恰好一次整卡复位，没有连续超时恢复）；每个提交了死循环作业的适配器都拿到 `device_reset`（`removed`）：开发板实测有一个适配器的挂死没有引出复位，应用拿到 `S_OK`（`removed_reason FAIL hr=0x00000000 name=ok`），这时三条计数照拿到 `device_reset` 的那一个判，`removed` 判 FAIL，从结果行就能看出少了哪一次；桌面恢复、GPU 设备问题码 0。复位那一刻队列按规范为空：系统只在队列没有未完成的请求时释放翻页日志缓冲 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:217]，开发板实测两次复位之前都先有 `disp.hwfq: source 0 layer <L> log buffer released (64 entries were in use)`（第一次两层各一行、第二次一行，都在 escalate 行与 `E tdr: ResetFromTimeout:` 之间，距复位不到 1.3 ms），复位时的清空只是防御路径，用标准接口造不出复位时还有条目的情形。所以清空一项按规范判两条：(1) 每次复位之前都有本设备实例的释放行：`-hang` 之后每遇一行 `E tdr: ResetFromTimeout:`，数它与最近的边界（`-hang` 开始、上一行 escalate、上一次复位）之间的释放行，写一行 `HWFQ-RELEASE reset <k> at <时刻>: <m> log buffer released line(s) after <边界>`，`m` 不小于 1 的行数等于拿到 `device_reset` 的适配器数；(2) 挂起之前与复位之后各读一次 `gpudiag ports` 的 `hwfq` 合计，`flushed` 的增量等于本次设备实例里各清空行（`disp.hwfq: source <S> queue flushed (<处>): <n> entries dropped, …`）的 `n` 之和（控制台一步末尾写 `HWFQ-FLUSH <n> entries dropped by the flush lines of this device instance: …`），没有清空行时增量为 0。两者相等的前提是同一处只写一行清空行（每处第一次真正清掉项时写，此后只计数，空队列不写；显示上下文在启动设备时重建，整卡复位不重建），且清掉的项各只翻一层（`flushed` 按层逐项计，清空行按项计）；按规范两者都是 0。清空行只记录。有条目时清空、一处只写一行、此后只计数与 0xE0E 合计里的 `flushed`，由 kshim 用例 `hwfq-flush-once` 证（见"内核状态机测试"一节）。`-hang` 之后不固定等：`-hang` 之前记下内核日志文件的长度，之后每秒从那里往后读新写的整行（只取到最后一个换行，半行留到下一次；文件比记下的长度短即日志轮转时，先读 `.log.1` 自记下的长度起的余下各行，再从头读新文件。开发板实测（`32.0.1207.803`，`tdr-order`）日志在第二次复位之后 0.4 s 轮转，两次复位都在 `.log.1` 里，只从头读新文件时一行也数不到；从日志末尾取载入行、统计行与清空行时，当前文件不够长同样接上 `.log.1` 的末尾），数其中的 `tdr: RestartFromTimeout done`，达到拿到 `device_reset` 的适配器数就往下走，至多 65 秒，写一行 `HWFQ-TDR <r> RestartFromTimeout done line(s) after the -hang for <n> adapter(s) with device_reset, waited <s> s`；释放行核对只看这一段日志。不按日志末尾的固定字节数去数：开发板实测第一行 `RestartFromTimeout done` 之后日志又写了约 4.7 MB，按末尾 4 MB 数时它已不在里面，永远差一行、等满 65 秒。时长预算按开发板实测的各步用时写（切片的 `Why`）：`tdr-flush` 135 秒，`tdr-order` 250 秒，都已减去那 65 秒的白等。切片不另重启 GPU 设备：运行器在组首写开关之后已重启一次，本片在组内排在 `tdr-order` 之前，用的就是那一次的设备实例；载入行与启动行由控制台一步开头从内核日志末尾 16 MB 里原样写出（`HWFQ-TDR instance: …` 两行），`level` 与 `engine-reset` 读它们。45 秒（每 3 秒轮询一次共 15 次）内没有哪个源多出 60 时不注入、判跳过：队列只偶尔入队时复位那一刻多半是空的；45 秒只是采样窗的上限，不是判定门槛（切片 `tdr-flush`）。不用 `gpudiag engine fault 1` 加一次提交：硬件调度下判死原因 1 的引擎由 `ResetHwEngine` 在 DDI 内自行复位，不升级整卡复位。
7. `HwFlipQueue` 改回 0（或删掉），重启 GPU 设备：与第 1 条相同（切片 `off`，运行器在组末把 `HwFlipQueue` 恢复为运行前的取值）。
8. 整卡复位的显示一段先清队列：`HwSch` = 1，`FirstPortModeset` 缺省，至少一个口接着显示器、在出桌面，不要求哪个口、几台（运行前读到的活动显示路径数不少于 1；为 0 或读不出时判 `INVALID`，写出读到的值）。复位前 Linkr 截图一张，`gpudiag disp` 记接着显示器的口（`connected` 一行）与两个源的扫描地址（`scan` 一行）；`d3d12probe -compute` 一次；整卡复位的造法、前提、计数与等待同第 6 条（`EngineReset` = 0，两个适配器各整卡复位一次，等到每个拿到 `device_reset` 的适配器各一行 `tdr: RestartFromTimeout done`）。每次复位之前都有释放行，判法同第 6 条第 (1) 项。复位时队列按规范为空，清空行与它和第一行 `disp.tdr: scanout stop (tdr reset)` 的先后只记录（`HWFQ-ORDER` 一行：在本次设备实例里找清空行，往回找它所属复位的 `E tdr: ResetFromTimeout:` 行，再到下一次复位之前找第一行关窗；开发板上没有清空行时写 `flush line missing`）；先清队列、再关叠加窗口与扫描光圈窗口的次序由 kshim 用例 `tdr-reset-display-order` 证（主机上真调 `ResetFromTimeout`，按日志行号比先后），源码里的调用次序另由 `hosttest_hwfq` 的 `tdr display order` 一节核对；有 `disp.tdr: scanout stop (tdr reset): cfg_done pending … before the window read` 一行时原文记下，结论应为 `latched, the read sees the state at return`；驱动写出的两种未锁存结论判 FAIL（`not-latched`）：这一行的 `NOT latched, the read may miss a window that commit opens` 与汇总行行末的 `NOT latched`，按原样大小写匹配，这一行括号里小写的 `(a commit not latched yet)` 是说明，不是结论；`scanout stop` 的汇总行末为 `latched`；复位之后没有 `vopmmu: grp[01] fault:`，也没有 `overlaps active scanout`。这几项都不按口计数：每次复位只写一行汇总行，列出全部口上开着的窗口与各自的 VP，`waited on vp mask` 是这次关了窗口、正在出帧的全部 VP，行末 `latched` 要求其中每一个都已锁存；接一台时判这一台，接两台时两台由同一行一起判。开发板实测（只接一台，源 0 在端口 1）：第一次复位 `1 window(s) closed`，`CLUSTER1 vp1 … closed`，`waited on vp mask 0x2`，行末 `latched`；第二次复位 `0 window(s) closed`、`no wait needed`（窗口自第一次复位起关着，等复位之后的第一笔翻页）。复位之后截图与 `gpudiag disp`：复位前接着显示器的口都回到桌面（只记录）。重启 GPU 设备（仍在 `EngineReset` = 0 下）：`fw: MCU booted after`，问题码 0。`HwFlipQueue` 与 `EngineReset` 由运行器在组末恢复为上板前的取值；手工运行时按第 6 条把 `EngineReset` 改回 1（切片 `tdr-order`）。

## 系统不允许 `HWFLIPQUEUE` 时的取证

系统按什么回答见[系统允许 `HWFLIPQUEUE` 的条件](platform.md#系统允许%20`HWFLIPQUEUE`%20的条件)。三步依次进行，前一步已得出允许时不做后面的步骤。每步前提相同：`HwSch` 用缺省 1、`HwFlipQueue` = 1，改动后重启 GPU 设备（`pnputil /restart-device ACPI\RKCP3005\0`）。画面只有桌面，插拔 0 次。

1. 读系统的记录（不改任何设置）：`kmtprobe-arm64.exe features` 的 `FEATURE id=1` 一行（`version`、`enabled`、`known`、`drv`、`cfg`；系统返回失败时记下该行的 `nt=`），`kmtprobe-arm64.exe wddmcaps` 的 `WDDMCAPS 3.0` 一行（`HwFlipQueueSupportState` 应为 2，即驱动报的 `STABLE`；`HwFlipQueueEnabled`）。
2. 开发用注册表覆盖：
   - 取适配器软件键：`(Get-PnpDeviceProperty -InstanceId 'ACPI\RKCP3005\0' -KeyName DEVPKEY_Device_Driver).Data`，输出形如 `{4d36e968-e325-11ce-bfc1-08002be10318}\000N`。
   - 写两个值：`HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\000N\Features\1` 下的 `Enabled`（DWORD）= 1、`AllowExperimental`（DWORD）= 1，重启 GPU 设备。
   - 读：内核日志的 `feature: HWFLIPQUEUE os enabled …` 行与 `disp.hwfq:` 声明行，再按第 1 步读一次。同一段日志里另找 `ddi: QueryInterface {94bb3993-c6c3-4da7-8949-a1138232e759} (WDDM feature) … -> 0xc00000bb: not provided` 行：有这一行说明系统对 3.0 档驱动也来要特性接口（[可能的原因](platform.md#结论)第 3 行）。
   - 回 1 时，删掉 `AllowExperimental` 再测一次，确定是哪一个值起作用；此后第 3～6 条在覆盖下运行，记录写明"开发用注册表覆盖"。这些键只用于开发与测试，不写进 INF。
   - 恢复：`reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\000N\Features\1" /f`，重启 GPU 设备；日志回到 `os enabled 0`。
3. 级别 32 的驱动包只用于取特性行：这一步检验"3.0 档一路另有条件"一条。级别 32 同时改了三样：交出特性接口（[本驱动交出特性接口的级别](platform.md#查询的两条路)）、驱动的查询从 `qfs` 改走 `iface`、WDDM 版本从 3.0 升到 3.2，这一步分不开三者。级别 32 的桌面在开发板上已经正常（[接口版本升级的验证记录](../../../kmd/lifecycle/ddi-upgrade/testing.md#验证记录)），开发板判据第 3～6 条可以在级别 32 上运行。装上级别 32 的包、重启 GPU 设备后读两次：先不设注册表覆盖读一次，再按第 2 步设两个值、重启 GPU 设备再读一次。每次读 `feature: QueryFeatureSupport HWFLIPQUEUE (id 1) allow experimental <0|1> -> …` 行与 `feature: HWFLIPQUEUE os enabled <e> ver <v> known <k> drv <d> cfg <c> via iface` 行；这一路的 `ver`、`known`、`drv`、`cfg` 是系统的回答。读完删掉覆盖，装回级别 30 的包。只读不设覆盖的一次时，缺省启用位为 0 与 3.0 档一路的条件同时成立的情形也读到 0，会误判为"系统侧支持对 1 号回 0"。

判读：

| 读数 | 结论 |
|---|---|
| 第 1 步 `FEATURE id=1` 一行带 `nt=`（`D3DKMTIsFeatureEnabled` 失败） | 读不到系统的记录，第 1 步不得出结论；记下 `nt=` 的值，接着做第 2、3 步 |
| 第 1 步 `drv` 为 0 | 系统的记录里驱动不支持 1 号，而驱动在 3.0 档一路报的是 `DriverSupportState` = 2：先核对 `WDDMCAPS 3.0` 的 `HwFlipQueueSupportState` 为 2；为 2 时，与"系统装了回退桩、回退桩不按驱动经回调报的状态回答"相符 [推断]。依据有限：回退桩只认 0～5 号旧标志，1 号在其范围内，但旧标志从哪里来查不到，回退桩是否读驱动经回调报的状态未知；系统是否对 3.0 档驱动装回退桩也未判定（看第 2 步的 `ddi: QueryInterface … (WDDM feature)` 行）。接着做第 3 步 |
| 第 2 步回 1，删掉 `AllowExperimental` 后仍为 1 | 起作用的是 `Enabled`。两种解释待区分（[两种说法不一致](platform.md#系统的判定)）：按反汇编，是系统描述表的缺省启用位为 0；按 WDK 文档，是系统侧支持为 0、被覆盖改为 1。两种解释下本模块都只能在开发用覆盖下验证 |
| 第 2 步回 1，删掉 `AllowExperimental` 后变回 0 | 起作用的是 `AllowExperimental`：系统在 3.0 档一路按实验状态核对本驱动，"报 `STABLE` 不是被拒的原因"一条推断不成立。开发板判据第 3～6 条在两个值都设的覆盖下运行 |
| 第 2 步仍为 0，第 3 步不设覆盖时回 1 | 3.0 档一路另有条件（交出接口、查询路径与 WDDM 版本三者未分开）：级别 32 同时改了三样，回 1 不能单归因到"不交出特性接口"。开发板判据第 3～6 条在这一结论下仍无法验证：它们要桌面截图与翻页，而级别 32 仍黑屏。要分开三者，可在级别 30 也交出特性接口、只改这一样，做法与依据见[在级别 30 交出特性接口的做法](platform.md#在级别%2030%20交出特性接口的做法)；这是推断的做法，系统是否接受 3.0 档驱动交出该接口待查；否则等级别 32 的显示路径可用 |
| 第 2 步仍为 0，第 3 步不设覆盖时为 0、覆盖下回 1 | 3.0 档一路另有的条件（三者未分开，同上一行）与缺省启用位（或系统侧支持，两种解释同上）同时成立；开发板判据第 3～6 条同上一行，仍无法验证 |
| 第 2 步仍为 0，第 3 步两次都为 0，且 `known` 1、`drv` 1、`cfg` 1 | 系统侧支持对 1 号回 0；开发板判据第 3～6 条在本系统版本上不可验证 |
| 第 3 步 `drv` 或 `cfg` 为 0 | 驱动的特性表没有报支持，查 `QueryFeatureSupport` 一行的原因 |

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-SCAN-HWFQ[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块自己的四个文件：纯函数、纯函数的头、内核侧实体与跨文件原型。`README.md` 代码位置表里的其余文件（`dispout_flip.c`、`dispout_irq.c`、`dispout_mpo.c`、`dispout_calc.c`、`dispout_core.c`、`dispout_post.c`、`dispout_vidpn.c`、`qai.c`、`device.c`、`ddi.c`、`feature.c`、`feature_calc.c`）只有本模块的挂载点与调用点，主体归别的模块；`dispout.h` 与它包含的 `dispout_state.h`、`dispout_scan_k.h` 是显示各模块共用的头，`test/` 下的单测，都不写进来。

`unit` 跑"主机单测"一节的 `hosttest_hwfq`，`unit-kshim` 跑"内核状态机测试"一节的两个 kshim 用例（`hwfq-flush-once`、`tdr-reset-display-order`；同一程序还含别的显示用例）。切片对应"开发板判据"一节的 8 条：`off` 是第 1、7 条，`declare` 是第 2 条，`queue-late` 是第 3 条，`cancel` 是第 4 条，`mpo-layer1` 是第 5 条，`tdr-flush` 是第 6 条，`tdr-order` 是第 8 条；除 `off` 以外都要 3.2 档的变体包（`Package = 'wddm32'`）。切片都不带 `Attended`，自动批次收它们。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_hwfq_calc.c`、`gpu-win:driver/dispout_hwfq.h`、`gpu-win:driver/dispout_hwfq.c`、`gpu-win:driver/dispout_hwfq_k.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_disp` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `off` | 切片 | `DSP-SCAN-HWFQ:off` | — |
| `declare` | 切片 | `DSP-SCAN-HWFQ:declare` | — |
| `queue-late` | 切片 | `DSP-SCAN-HWFQ:queue-late` | — |
| `cancel` | 切片 | `DSP-SCAN-HWFQ:cancel` | — |
| `mpo-layer1` | 切片 | `DSP-SCAN-HWFQ:mpo-layer1` | — |
| `tdr-flush` | 切片 | `DSP-SCAN-HWFQ:tdr-flush` | — |
| `tdr-order` | 切片 | `DSP-SCAN-HWFQ:tdr-order` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-04 | 32.0.1204.210，级别 32 | 取证第 3 步。不设覆盖：`feature: QueryFeatureSupport HWFLIPQUEUE (id 1) allow experimental 0 -> supported, versions 1..1, current config 1`，`feature: HWFLIPQUEUE os enabled 1 ver 1 known 1 drv 1 cfg 1 via iface`；`kmtprobe features` 为 `FEATURE id=1 name=HWFLIPQUEUE version=1 enabled=1 known=1 drv=1 cfg=1 raw=0x001F`，`wddmcaps` 为 `HwFlipQueueSupportState=2 HwFlipQueueEnabled=1`。驱动 `disp.hwfq: hardware flip queue declared: MaxHwQueuedFlips 8`，两个源都挂上翻页日志缓冲，中断按 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3` 上报；桌面空闲时 `queued 0`（没有带目标时刻的翻页）。设覆盖（`Enabled` 1、`AllowExperimental` 1）读数相同，删掉覆盖后读回不存在。Linkr 桌面完整；内核日志没有页错误与超时恢复。系统另向驱动要第 2 版特性接口（56 字节），驱动按第 1 版回答，记一行 `W`。按判读表"第 3 步不设覆盖时回 1"一行：级别 32 上系统允许硬件翻转队列，3.0 档一路另有条件，三者未分开。开发板判据第 3～6 条还没有运行 |
| 2026-12-04 | 32.0.1204.210，级别 32 | 开发板判据第 2～7 条第一次运行，只接第二个口（源 0 在端口 1，1080p60）。第 2 条满足：挂表行、`hwsch: hardware scheduling declared`、`feature: HWFLIPQUEUE os enabled 1 ver 1 known 1 drv 1 cfg 1 via iface`、`MaxHwQueuedFlips 8 (…, level 3.2)`，`DRIVERCAPS` 报 8，原始参数行 `target flip time` 非 0。第 3 条不满足：`RESULT pass=5 fail=0`，`spacing ok` 段 1 170/173、段 2 87/94，E 行与超时 0；`late` 占 `shown` 在 `-hwfq` 期间 81.8%、`-mpo` 期间 100%，整个设备实例 993/1183，同次开机前一个实例（只有桌面）3/28；`queued` 只有 2。第 4 条没验证到：撤窗时队列为空，没有取消行，`logged cancelled` 一直是 1。第 5 条不满足：`TEST mpo PASS` 而 `mpo mode composed=19 overlay=0`，统计行与合计行都没有层 1；`-hwfq` 时叠加核对以 `an afbc plane needs a cluster window` 拒绝层 1 的 AFBC 平面（第二个口的层 1 是 ESMART0）。第 6 条没验证到：`d3d12probe -hang` 第二次距第一次 3977 ms，升级成整卡复位，`ResetFromTimeout` 与 `RestartFromTimeout` 都完成、桌面恢复，复位时队列为空，没有清空行。第 7 条的声明与能力两项满足（没有 `disp.hwfq:` 行，`MaxHwQueuedFlips 0`），`-dflip` 未运行。第 8 条未运行 |
| 2026-12-07 | 32.0.1207.803、32.0.1207.1321、32.0.1207.2049（级别 32），30.0.1207.15（级别 30） | 七个切片都通过，各取最后一次读数：`declare`、`queue-late` 在 32.0.1207.803，`mpo-layer1`、`tdr-flush`、`tdr-order` 在 32.0.1207.1321，`cancel` 在 32.0.1207.2049，`off` 在 30.0.1207.15。上一行第 3～6 条的不满足与没验证到，在这几包之前各有失败的运行，修复后都通过 |
