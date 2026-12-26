# 截屏与录屏的测试

本文件写开发板上截屏判据的判读规则、本模块的开发板切片与判据汇总。截屏程序 `capprobe` 的用法与输出见[图形测试程序 › capprobe](../../../testing/board/graphics-probes/README.md#capprobe)；场景与截法的组合由 `tools\board\capture-check.ps1` 运行，参数见[开发板测试](../../../testing/board/README.md)。切片写在同目录的 `board-checks.psd1`。

## capture-check.ps1 的判读

每个场景 × 截法一行 `CAPCHECK`，`verdict` 由两部分合成：截到的帧与这段时间的内核日志增量。

### 帧

- 按 `capprobe` 的汇总行 `TEST cap_<method>` 判。`desktop` 场景用 `dda` 或 `wgc`、帧数不足时判 `SKIP reason=no desktop update`：这两种截法只在桌面更新时出帧。
- `capprobe` 的标准输出不缓冲，每行立即写出；输出文件为空或停在某一行，说明进程在那一行之后结束。`wgc` 收尾时先对捕获会话与帧池调 `IClosable::Close` 再释放，写出 `capprobe wgc session Close hr=...` 与 `capprobe wgc frame pool Close hr=...` 两行（取不到接口时写 `IClosable not available`）。
- `fsfront` 场景的画面是整屏底色（26,26,31）、没有方块，`capprobe` 用 `-expect none` 只判帧数与黑帧，截到别的画面也判通过。`capture-check.ps1` 另读每帧 `CAPFRAME` 行的 `bg`（底色像素占判读区域的百分比），每一帧都不低于 90 才判通过；否则判 `FAIL reason=scene colour below 90% in <m> of <n> frame(s) (lowest bg=<最低值>)`，没有 `CAPFRAME` 行时 `reason=no CAPFRAME line to judge the scene colour`。每一行 `CAPFRAME` 都算一帧：没有 `bg=` 或取值读不出（行被截断）的帧按未达门槛计，`reason` 末尾另写 `(<k> CAPFRAME line(s) without a bg= value)`，没有一帧读出 `bg` 时 `lowest bg=none`。90 取 `capprobe` 判 `app` 帧的门槛：底色占区域减去方块外接框的 90% 以上，整屏无方块时就是整个区域。

### 画面回读（wb）

- 截法 `wb` 调 `capprobe -method wb -display <选中显示器的序号> -expect <场景的期望>`：VOP2 的写回通道取一帧，判画面内容。不传 `-seconds` 与 `-minframes`：写回方式按 `-count` 连拍。判读区域与三种截屏相同：场景表的 `Region` 是 `center`（`mpoyuv`）时加 `-region` 给正中 960×540（`capprobe` 先减显示器原点再换到写回坐标），其余场景是整个显示器。画面回读的原理与判读规则见[画面回读 › testing](../../../display/scanout/writeback/testing.md)。
- `mpoyuv` 场景加 `-expect motion -count 12 -every 1000 -center`（连拍 12 帧、每 1000 毫秒一帧；要求存在相邻两帧方块沿同一方向移动，最后两帧位置相同且在判读区域正中 2 像素内）。`hdr10` 场景加 `-expect hdr10 -count 3 -every 1000`（判五级 PQ 灰阶）。其它场景是 `-expect scene`。
- 汇总行是 `TEST cap_wb PASS frames=<取帧数> judged=<判过的帧数> reason=none`，或 `SKIP`、`FAIL`。`CAPCHECK` 行的 `frames` 取 `frames`、`app` 取 `judged`；这一方式没有黑帧、陈旧帧与其它帧的计数，`black`、`stale`、`other` 是 0。
- `capprobe` 的 `capprobe wb display|calibrate|capture|map|frame|motion|hdr10|read|escape …` 行原样转出并加前缀 `CAPOUT`。切片按 `CAPOUT capprobe wb display … target=<t> port=<t>` 核对取的是哪一台显示器、哪个端口，按 `CAPOUT capprobe wb capture … vp_raw=<前>/<后>` 核对取帧期间该口没有新置 `POST_BUF_EMPTY`。
- 驱动回来的原因原样写进 `reason`：开关 `DiagPhysAccess` 不是 1、端口未点亮、`vop_mmu` 分页未就绪、显示上下文不在时 `capprobe` 判 `SKIP`；等帧开始超时、写回 FIFO 满、尾部被写、两种极性都不是时判 `FAIL`。脚本不改这两类结论。

### 录屏（rec-*）

- 四种组合各是一种截法名，`capprobe` 的参数固定：`rec-sw-cpu` 是 `-encoder sw -manager none -input cpu`，`rec-sw-gpu` 是 `-encoder sw -manager d3d11 -input gpu`，`rec-hw` 是 `-encoder hw -manager d3d12 -input cpu`，`rec-hw-gpu` 是 `-encoder hw -manager d3d11 -input gpu`；都加 `-seconds 10 -enum -apprec`，录 10 秒并列出系统枚举到的 H.264 编码器、读一次系统录制状态。`-enum` 与 `-apprec` 只记录，失败不改变汇总结论。录屏只录主屏：`rec-*` 不传 `-display`。
- `rec-hw-gpu` 是普通应用走 Sink Writer 硬件编码的接法：硬件变换开关加 D3D11 设备管理器，输入是 RGB32 的 DXGI 表面，Sink Writer 插入视频处理器换成 NV12，再交本项目 HMFT（开发板实测选中）；HMFT 走它的 D3D11 输入路径（视频处理器的输出不可共享，HMFT 另建一张可共享的 NV12 拷进去，在 D3D12 一侧打开，经共享栅栏同步）。选中的编码器不是本项目 HMFT 时判 `FAIL reason=the selected encoder is not "Microsoft AVC DX12 Encoder HMFT"`。
- 汇总行是 `TEST cap_rec_<组合> PASS|FAIL|SKIP written=<写入帧数> readback=<读回帧数> reason=<…>`。判读跑过之后这一行还带 `judged=<判过的读回帧数> app=<其中探针画面帧数> black=<n> stale=<n> other=<n>`，与 `REC frames` 行**同源同值**（同一个 `cap_rec_frames` 计数）；`CAPCHECK` 行据此报 `frames=judged`、`app=app`、`black`/`stale`/`other` 照原样。包 `30.26.1214.2325` 以前录屏的 `app` 取的是 `readback`（读回样本数）、`other` 恒为 0，于是 `REC frames app=116 … other=15` 与 `CAPCHECK app=131 … other=0` 是同一件事的两个数，判读只看得见帧数、看不见画面——两片都因此把"录屏画面是不是探针画面"这一问藏了起来。探针在判读之前退出（看门狗超时等）时这一行没有那几个字段，那时退回 `frames=written`、`app=readback`（到点时已读回的样本数）：读回阶段超时而 `app` 远大于 `frames` 时，MP4 里的帧数多于写入数。`capture-check.ps1` 的 `rec-counts-same-source` 一例核这一处映射。
- 判读除首末两帧对照外，读回的每一帧都按截屏的同一判法（`cap_judge_frame`）判一次，起步段的边界取**第一帧读回的探针画面**（`cap_rec.h` 的 `CAP_REC_WARMUP_FRAMES` 只用来限定边界最多看前 16 帧：起点是这 16 帧里最后一帧不是探针画面的帧之后那一帧，前 16 帧全是探针画面时起点是第 0 帧、一帧也不跳。这 16 帧只是**上限而不是边界本身**：窗口里最后一帧仍是糊时，起点顺着读回画面从第 16 帧往后继续挪，挪到第一帧探针画面为止、最多到第 32 帧（`CAP_REC_START_MAX` = 16 + 16），挪的途中连着的糊一并跳过；前 32 帧里一帧探针画面都没有时判 `FAIL`，`reason=no probe scene frame within the first 32 frames of the read back video`。包 `30.26.1214.2325` 上两片的读数就是这一条的依据：`record-hwenc` 的最后一帧坏帧是第 19 帧、`record-hwenc-h264ltr` 是第 16 帧，旧代码把起点硬截在窗口末尾（第 16 帧），那一帧自己还在糊里，首帧对照于是必然 `FAIL`）：起点之前的帧是硬件编码器起步几帧的量化糊，不计入比例；起点之后场景画面不到 95%、起步段里有 1 帧 `stale`（抓错窗口）、整个视频有 1 帧黑帧、或起步段里一帧探针画面都没有时判 `FAIL`（`reason=read back frames below 95% probe scene after the encoder start-up`、`stale frames in the encoder start-up window`（窗口里）、`stale frame before the read back judging start`（窗口外到起点之前那一段）、`black frames in the read back video`、`no probe scene frame after the encoder start-up`，起步糊不收敛时另有 `no probe scene frame within the first 32 frames of the read back video`；黑帧是全程计数，判读起点之前的一帧同样判 `FAIL`）。跳过的只有起点之前那几帧，起点之后一帧 `other` 就计入 95%，因此中段丢帧或画面糊照旧报 `FAIL`（`-selftest` 的 `rec-frames` 用合成序列逐例核过：同样 7 帧坏落在第 40～46 帧、或落在起点之后的第 16～22 帧，都判 `FAIL`；全在起点之前时通过）。依据是开发板三次读数：包 `30.26.1213.1544` 开关 `VideoEncodeH264Ltr=1` 的坏帧到第 15 帧（122/129，7 帧全为 `other`）、同开关上一次到第 14 帧（140/143）、开关关时到第 5 帧（125/129），三次的坏帧都在头一个 GOP 里且都不是黑帧或 `stale`，而起点之后一帧不坏；`record-hwenc` 与 `record-hwenc-h264ltr` 用同一个函数，口径相同。首帧对照（方块位置与底色）也按同一个起点：读回一侧取起点那一帧，与写出时同一帧号的那一帧比（录制时给第 0～32 帧各留一份采样，`CAP_REC_START_MAX`），起点帧号写在 `REC written=… first_index=<帧号>`；写出一侧的第 0 帧仍要是探针画面（抓屏本身从第一帧起就该对）。读回的起点帧不是探针画面时 `reason=the read back first frame after the encoder start-up is not the probe scene`。读数两行原样转出：`CAPOUT REC frames judged=… app=… black=… stale=… other=… first_bad=<序号>:<结论> last_bad=… warm=<起步段里判过的帧数> warm_app=… tail=<起点之后判过的帧数> tail_app=… tail_stale=<其中 stale 的帧数> skip=<起点之前跳过的帧数>` 是逐帧计数；`CAPOUT REC color=first|last written=<R,G,B> readback=<R,G,B> readback_verdict=… readback_bg=… readback_black=…` 是首末两帧底色处 8x8 中位数的写出值与读回值。读回底色约为 (0,135,0) 的绿色是编码器读到全 0 的 NV12；与写出值差一个固定的色彩换算偏差、方块位置对时是色彩范围或矩阵不符；`stale` 而底色对时是旧帧。
- **首帧对照取判读起点那一帧**（包 `30.26.1214.2325` 两片同一条口径，改的就是这一处）：读回一侧取第 `cap_rec_frames_start` 帧的采样，与写出时**同一帧号**的采样比方块位置与底色，帧号写在 `REC written=… first_index=<帧号>`，与 `REC frames` 行的 `skip=` 永远同一个值（两侧的采样在录制与读回时各留第 0～32 帧一份，不留整帧）。起点帧由读回的画面自己定，所以首帧对照不会再拿起步糊里的帧去比：包 `30.26.1214.2325` 的 `record-hwenc` 是 `judged=131 app=116 other=15 first_bad=2 last_bad=19 warm=16 warm_app=5 tail=115 tail_app=111 skip=16`（起点被截在第 16 帧、那一帧仍是糊 → 旧代码判 `FAIL reason=the read back first frame after the encoder start-up is not the probe scene`），`record-hwenc-h264ltr` 是 `judged=135 app=120 other=15 first_bad=0 last_bad=16 warm=16 warm_app=2 tail=119 tail_app=118 skip=16`（同样截在第 16 帧、第 16 帧是最后一帧坏帧）。按改后的口径同一批读数重判：前者起点挪到第 20 帧、`tail=111 tail_app=111 skip=20`，后者挪到第 17 帧、`tail=118 tail_app=118 skip=17`，两片都过 95%（111/111 与 118/118，起点之后一帧不坏）。窗口之外的坏帧仍会被逮住的性质没有破：起点之后的坏帧照旧计入 95%，只有**与起步糊连着**的那一段跟着起点一起跳过，而跳过有 32 帧的硬上限（糊不收敛直接判 `FAIL`）；`-selftest` 的 `rec-frames` 里逐例核的就是这条性质，失败时 detail 行按用例名打出 `full=`、`2325=`、`ltr=`、`start16=`、`mid=`、`after=`、`lost=`：`full` 全帧探针画面（`other=0`，起点 0）通过、`2325` 与 `ltr` 是包 `30.26.1214.2325` 两片的读数形状（起点 20 与 17）通过、`start16` 起点在第 16 帧且之后全好通过、`mid` 同一形状中段再坏 7 帧（第 40～46 帧）仍 `FAIL`、`after` 起点之后近处坏 7 帧（第 23～29 帧）仍 `FAIL`、`lost` 糊一直不断仍 `FAIL`（`no probe scene frame within the first 32 frames of the read back video`）、`stale-out` 起点之前第 18 帧是 `stale` 判 `FAIL`（`stale frame before the read back judging start`）、`stale-pre` 起点正好在第 18 帧而第 17 帧是 `stale` 同样判 `FAIL`、`stale-mid` 起点之后中段的 `stale` 仍按 95% 判（第 40～46 帧 `stale` → 104/111，原因仍那条 95%）、`black-pre` 起点之前的一帧黑帧仍判 `FAIL`（黑帧全程计数）。两片的切片（`record-hwenc` 与 `record-hwenc-h264ltr`）走同一个函数、同一组参数，口径一致。
- 样本时刻按写入序号排（第 n 帧是 n/60 秒），不用取帧时的系统时刻；变换链里的视频处理器另设 `MF_XVP_DISABLE_FRC`，每个一行 `CAPOUT REC transform[<i>] disable_frc hr=…`。原因：开发板上取一帧加写一帧要 0.3～0.8 秒，按系统时刻打的样本之间有大段空档，`rec-sw-gpu` 的 Sink Writer 插入的视频处理器缺省做帧率转换、把空档补成重复帧，`Finalize` 与软件解码的读回都按补出来的帧数算时间（开发板 `30.0.1207.1212` 的读数：写入 14 帧，`Finalize` 16.7 秒，读回 30 秒仍没读完，期间用户态驱动没有一次调用；同一驱动包 `rec-sw-cpu` 没有视频处理器，26 帧读回只用 3.3 秒）[推断]。判读只对照首末两帧与帧数，不看样本时刻。
- 在视频编码开关被关掉、编码单元不在位、驱动不报 D3D12 视频编码能力时，`rec-hw` 判 `SKIP reason=no hardware H.264 encoder …`，脚本原样记为 `SKIP`。缺省状态下 `VideoEnable`、`VideoEnc` 与 `VideoEncodeH264` 均已启用，硬件编码 MFT 目前仍需带 `-WithHmft` 的驱动包注册（基础 INF 暂不注册）。
- `REC stage=… ok|FAIL`、`REC encoder=…`、`REC transform[…]`、`REC written=…`、`REC-ENUM …`、`REC-APPREC …`、`REC-HWTRY …` 行原样转出并加前缀 `CAPOUT`。`REC-ENUM` 另有一组 `approved`：按"批准的插件"策略（`MFT_ENUM_FLAG_SORTANDFILTER_APPROVED_ONLY`）列出的硬件编码器，没有优先级的本项目 HMFT 在这一策略下不列出（[hmft/platform.md](../../../video/encode/hmft/platform.md)"排序与策略过滤"）。`rec-hw`、`rec-hw-gpu` 的 Sink Writer 没选中本项目 HMFT 时，先打出它接上的变换链，再由 `capprobe` 照 Sink Writer 的接法把同一组设置（同一个设备管理器：`rec-hw` 是 D3D12、`rec-hw-gpu` 是 D3D11；H.264 输出类型、NV12 输入类型）交给本项目 HMFT 逐步试：每步一行 `REC-HWTRY step=<调用> hr=<值>`，末行 `REC-HWTRY result=accepted`（HMFT 全部接受，没选中的原因在系统的选择一侧）或 `result=rejected step=<调用> hr=<值>`（HMFT 或驱动报的编码能力拒收，细节看现场段的 `umd12`）。只记录，不改结论。录屏的画面由场景程序产生，`capprobe` 不建窗口、不画东西；`-Dump` 不给录屏加（`capprobe` 的 `rec` 方式不收 `-dump`）。
- "截屏期间场景退出"对录屏按取帧循环结束的时刻判：脚本边等 `capprobe` 边读它的输出，`REC stage=capture …` 或 `REC stage=write …` 一出现就记下场景程序是否还在运行；之后的 `Finalize`、读回 MP4 与判首末帧不看屏幕，场景程序在这期间按自己的时长退出不算。`capprobe` 没打出这两行就退出时按它退出时的状态判。按退出时判的写法曾在开发板上把 `rec-sw-gpu` 的原因写成 `scene exited during the capture`：那一次取帧约 16 秒时结束，`finalize` 卡到看门狗的 30 秒。三种截屏同理，见下文"判读与通过标准"。
- 录屏的 `capprobe` 带环境变量 `RK_UMD_VERBOSE=1` 运行（用户态驱动的详细档，每个 DDI 入口写一行函数名），它自己的用户态日志 `d3d10umd-<进程号>.log` 整份存进 `-Out` 目录的 `umd-<截法>-cap-d3d10umd-<进程号>.txt`（最多 20000 行，超出时留最后的行），不按种子行过滤。其余截法不带这个变量。`rec-hw` 与 `rec-hw-gpu` 另把 `capprobe` 的 D3D12 用户态日志 `d3d12umd-<进程号>.log` 存成 `umd-<截法>-cap-d3d12umd-<进程号>.txt`。
- 录屏这一行判 `FAIL` 且 `capprobe` 跑过时，在全部 `CAPCHECK` 行之后、`RESULT` 行之前转出现场段（板上 `-Out` 目录里的文件不随切片取回）：每段先一行 `CAPDIAG <截法> <段> == <文件> <行数> line(s); shown: <挑法>`，其后每行 `CAPDIAG <截法> <段> | <原文>`。各段是 `cap`（`capprobe` 的输出，最多 200 行）、`umd`（上面那份用户态日志：不超过 600 行时整份，否则末 400 行之前匹配 `video:`、`rga3`、`cpu wait`、`fail`、`reject`、`invalid argument` 的前 200 行与末 400 行）、只有 `rec-hw` 与 `rec-hw-gpu` 才有的 `umd12`（D3D12 用户态日志，挑法同 `umd`；驱动的拒绝行写成 `<入口>: invalid argument: <字段>=<值> …`）、`kmd<序号>`（每份内核增量里匹配 `video: ` 的最后 200 行与整份的最后 40 行）。停止响应时运行时的设备锁不放，`umd` 段末尾那几个入口就是停住的那次调用。非 ASCII 字符写成 `?`。

### 场景与显示器选择

- 场景表加 `hdr10`：`d3d11probe -hdr10 -hold 20`，就绪行取 `hdr10: static picture`（探针在这一步开始时写出这一行，20 秒静止段从这里起算）。`hdr10` 与 `wb` 同用；换其它截法时按 `-expect none` 只判帧数与黑帧。
- `mpoyuv` 配 `wb` 时场景程序的参数改为 `-fmt nv12 -cs 8 -seconds 4 -hold 40`（方块平移 4 秒、静止 40 秒：第一次取帧落在平移段里，其余 11 次落在静止段里、场景退出之前；时长由 `Test-WbMotionPlan` 按开发板实测的取帧间隔核对）；`dflip` 配 `rec-*` 时 `-seconds` 改为 20，保证 10 秒的录制落在第 1 段（移动段）之内。
- `-NonPrimary` 选"不是主屏的那一台"显示器：恰好一台时才运行，否则以 4 退出并写出 `CAPMON` 显示器表。`hdr10`、`mpoyuv` 配 `wb` 时它与 `-Display N` 二选一，两种一起给以 4 退出；场景程序与画面回读的 `-display` 用同一个序号。
- 新场景沿用等就绪行与"场景在截屏之前退出"的判读：`hdr10` 20 秒内没有等到 `hdr10: static picture` 而场景还在运行时判 `FAIL reason=scene did not reach …`；截屏结束时场景已经退出时 `PASS` 与 `FAIL` 都改判 `FAIL reason=scene exited during the capture (exit <码>)`（`FAIL` 另接 `capprobe` 的原因），`SKIP` 不改。

### 内核日志增量

- 内核日志每行的格式是 `[<秒>] <级别> <消息>`，级别 D、I、W、E。三类问题任一类不为 0，这一行判失败，`reason` 写出类别：
  - E 级行：级别为 E 的行，统计行 `sched counts` 除外。
  - 页错误（`kernel page fault`）与超时恢复（`kernel timeout recovery`）：W 或 E 级、消息以下表的前缀开头的行，逐行由 `tools\lib\kernel-faults.ps1` 的 `Get-KernelEventKind` 判。
- 判法只有一份：`tools\lib\kernel-faults.ps1`，`capture-check.ps1`、`d9-apps.ps1`、`d11-apps.ps1`、`d12-apps.ps1`、`x8-run.ps1` 与基准运行器 `perf-bench.ps1` 都 dot-source 它；`d9-apps.ps1`、`d11-apps.ps1`、`d12-apps.ps1` 另用同一文件的 `Select-KernelFaultLines` 按调度器的累计计数补记遗漏的事件，`capture-check.ps1` 只按行判。板上把它放在脚本所在目录的 `lib\` 下，驱动包里是 `<包根>\lib\kernel-faults.ps1`；找不到时 `capture-check.ps1` 以 4 退出并报 `kernel-faults.ps1 not found`；`d9-apps.ps1`、`d11-apps.ps1`、`d12-apps.ps1` 只在 `run` 子命令运行程序之前找它，找不到时报同一句，`list`、`prepare` 不需要它。
- 前缀逐条取自 `driver/` 下 `GpuLog` 的格式串：

| 类别 | 前缀（消息开头） | 驱动源文件 |
|---|---|---|
| 页错误 | `pagefault: `（`DMA_PAGE_FAULTED`、`HWQUEUE_PAGE_FAULTED` 的上报行，挂起、接管与没有上报的说明行）、`coldlost: DMA_PAGE_FAULTED` | `submit.c` |
| 页错误 | `hwq: HWQUEUE_PAGE_FAULTED ` | `hwq.c` |
| 页错误 | `ddi: node <n> page fault fence ` | `ddi.c` |
| 页错误 | `vm: unhandled page fault ` | `vm.c` |
| 页错误 | `mmu: AS<n> fault `，只认 E 级：`FAULTSTATUS` 为 0 时同一句以 W 级写出，`hw.c` 的注释说这种读数的原因未查明（`IRQ_TEST` 触发的是命令完成位，不产生这一行） | `hw.c` |
| 页错误 | `fw: AS0 page fault ` | `fw.c` |
| 页错误 | `fw: GPU bus fault on the MCU address space after a failed FW_START`：固件启动失败时 MCU 地址空间上的 GPU 总线错误 | `fw.c` |
| 页错误 | `fw: fault state after a failed FW_START: <结论>;`：固件启动失败时的故障判读行，按冒号后的结论判。算的结论：`AS0 page fault`、`GPU bus fault on the MCU address space`、`GPU bus fault on a user address space`、`page fault on a user address space only`；不算的结论：`no page fault and no bus fault`（MCU 启动超时而没有任何故障位） | `fw.c` |
| 页错误 | `gpu: GPU_FAULT status=`、`gpu: PROTM_FAULT`，只认 E 级：`GPU_FAULTSTATUS` 报告的 GPU 级故障与保护模式故障。CSF GPU 的总线错误由 `GPU_FAULTSTATUS` 报告，不在 MMU 中断里 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/device/backend/mali_kbase_device_hw_csf.c:62-86] | `hw.c` |
| 页错误 | `vopmmu: grp<n> fault: `、`vopmmu: grp<n> active fault `、`vopmmu: page fault storm: `（显示的 vop_mmu，均为 W 级，不进 E 级计数） | `vopmmu.c` |
| 页错误 | `vdec: page fault `、`vdec: job <n> hit an IOMMU fault`、`vdec: job <n> hit an AV1 fault`、`vdec: job <n> AV1 page fault`、`vdec: job <n> page fault walk`、`vdec: job <n>: page fault addr `、`vdec: engine <n> (node <n>): vsi fault `、`vdec: engine <n> (node <n>): AV1 page fault ` | `vdec.c` |
| 页错误 | `video: <单元> page fault `、`video: <单元> iommu group <n> addr `、`video: <单元> job <n> hit an IOMMU fault`、`video: <单元> job <n> ended by the hardware watchdog after a page fault`、`... ended by the hardware timeout after a page fault`、`video: <单元> job <n> page fault walk`；单元为 `venc`、`venc1`、`v121`、`jpgd`、`iep2`、`jpe0`～`jpe3`、`rga0`～`rga1`（`jpe<n>`、`rga<n>` 两类的行首由格式串的 `%s` 带入）。W 级的"没有在途作业"与"地址在影子页表范围之外"两类同样算 | `vdec.c` |
| 页错误 | `video: <单元> iommu <故障名> at iova `（`jpgd`、`jpe<n>`、`v121`）、`video: <单元> group <n> <故障名> at iova `（`venc`、`venc1`）、`video: group <n> <故障名> at iova `（解码器，行首不带单元名）；故障名为 `page fault read`、`page fault write`、`bus error`。这是各视频单元的中断 DPC 每类第一次写的 E 级行；引擎正在复位时 `vdec.c` 只写 D 级行，这一行是这次故障唯一的 E 级记录 | `video_jpgd_hw.c`、`video_jpege_hw.c`、`video_v121_hw.c`、`video_venc_hw.c`、`video_hw.c` |
| 超时恢复 | `tdr: `（`ResetFromTimeout`、`RestartFromTimeout`、`ResetEngine` 与恢复期间的状态行） | `ddi.c`、`submit.c` |
| 超时恢复 | `sched: pre-reset` | `group.c` |
| 超时恢复 | `vdec: ResetEngine ` | `vid_reset.c` |
| 超时恢复 | `hwq: reset hw engine node <n>: engine faulted `（自行复位成功的结论行，W 级）、`hwq: reset hw engine node <n>: <k> group(s) terminated`（这次复位的汇总行，W 级，有作废失败时 E 级）：硬件调度一路系统调 `DxgkDdiResetHwEngine` 时，驱动在这个 DDI 里自行复位判死的引擎 | `hwq.c` |
| 超时恢复 | `vdec: job <n> timed out`：视频作业超时，复位视频引擎 | `vid_reset.c` |

- 单引擎复位 `tdr: ResetEngine` 计为超时恢复：系统的超时检测与恢复（TDR）在驱动上报 `SupportPerEngineTDR` 时先调 `DxgkDdiResetEngine`，返回失败再升级为整卡 `DxgkDdiResetFromTimeout`，两者是同一次恢复的两个阶段（[TDR 与引擎复位 › 阶段](../../../external/dxgkrnl/tdr.md#阶段)）。同一次复位的 I 级快照行 `I tdr: ResetEngine node <n>: fences last completed ...` 与 D 级的重复行不算，结论由同一次复位的 W 级行给出。
- 不算的行：I、D 级一律不算，例如换出钩子的说明行 `I pg ... evict hook: ... (not a fault; ...) ... (an MMU fault on the reservation goes to the page-fault path) ...`、已上报行 `I vdec: page fault reported ...`、DDI 返回行 `I ddi: ResetFromTimeout -> ...`、`I vopmmu: page fault storm cleared ...`。W 级里不以上表前缀开头的说明行也不算：有在途作业时换出钩子的同一句、`W sched: group ... raises an MMU fault ...`、`W hwq: resume hw engine ...` 的计数行（写到 `DMA_PAGE_FAULTED`）、`W mmu: AS<n> fault status=00000000 ...`、`W reset: begin (<原因>)`。`reset: begin` 不算的原因：WDDM 下 ping、CSG ack、清缓存与 AS 超时只把引擎置为 `Faulted`、等系统的 TDR（`reset.c` 的 `RkgResetRequest`），慢复位只剩转义触发的手动复位一种原因（`reset: begin (manual)`），不是超时恢复。
- GPU 的总线错误、保护模式故障与固件启动失败的故障判读行不是页错误，但同样是 GPU 访存一侧的故障，计入页错误一类（`Get-KernelEventKind` 返回 `fault`），不另设类别：各调用方只认 `fault`、`tdr` 与空串。故障判读行按结论判，不按 `fault` 一词匹配，因为不算的结论 `no page fault and no bus fault` 里也有这个词。现场读数行 `W dump (<场合>): GPU_FAULT status=...` 的行首不同，不算。
- 本机参考查不到的：命令流异常 `W sched: CS_FAULT ...` 与 `W sched: group <n> on faulting VM <n>: FATAL_FAULT ...` 不在表里——前者不一定是页错误，后者跟在同一次页错误的 `E vm: unhandled page fault` 之后。
- `CAPLOG` 行写出这一段的内核行数与三类的计数（`kmd_e`、`kmd_fault`、`kmd_tdr`）。

### 场景进程的用户态日志与对照选项

- `CAPLOG` 行的 `scene_umd_lines` 是截屏期间场景进程写的用户态日志行数：从 `capprobe` 启动前到它退出，按场景进程号取 `C:\rock5t\tmp\d3d10umd-<进程号>.log` 的增量，不过滤，最多 2000 行，存进 `-Out` 目录的 `umd-<截法>-scene-d3d10umd-<进程号>.txt`。`desktop` 场景没有场景进程，记 0。
- `-SceneEnv NAME=VALUE[,NAME=VALUE...]` 只给场景程序设环境变量，`capprobe` 不带。用途是对照，例如 `RK_UMD_AFBC_PRIMARY=0` 让场景的交换链缓冲按线性建。用了这个选项时 `CAPINFO scene_env=...` 写出取值；`desktop` 场景用它以 4 退出。
- `-Dump` 给 `capprobe` 加 `-dump <Out>\cap-<截法>`，每种判读结果的第一帧存成 PNG。
- 两个选项不改判读：判据照上文各节。

### 前台窗口

- 每个场景 × 截法启动场景程序之前，脚本取一次前台窗口（`GetForegroundWindow`），写一行 `CAPFG scene=<场景> method=<截法> kind=<类别> hwnd=0x<句柄> pid=<进程号> process=<进程名> class=<窗口类名> title="<标题>"`。标题与类名里的非 ASCII 字符写成 `?`，标题最多 60 个字符。没有前台窗口时只写 `kind=none`，取不到时写 `kind=unknown (hr=0x<HRESULT>)`。
- 类别按以下次序判：

| `kind` | 含义 | 整屏场景是否运行 |
|---|---|---|
| `unknown` | 取前台窗口的调用失败 | 运行 |
| `none` | 没有前台窗口 | 运行 |
| `shell` | 系统外壳的桌面窗口（`GetShellWindow`），或 `explorer` 进程的 `Progman`、`WorkerW`、`Shell_TrayWnd`、`Shell_SecondaryTrayWnd` 窗口：桌面是空的 | 运行 |
| `self` | 窗口属于本脚本进程或它的祖先进程，即运行本脚本的终端。祖先进程向上数到 `explorer` 为止，`explorer` 不计入 | 运行 |
| `other` | 其余的顶层窗口，例如系统的设置窗口、任务栏的快捷面板、文件资源管理器 | 不运行 |

- 整屏场景是 `dflip` 与 `fsfront`。这两个场景遇到 `other` 时，脚本不启动场景程序、不截屏，这一行判 `SKIP reason=foreground window blocks the scene (<CAPFG 行里 kind= 起的全部字段>)`，`CAPRUN` 行两个退出码都是 `none`。内核日志增量仍然判读，有页错误、超时恢复或 E 级行时仍判 `FAIL`。
- 判 `SKIP` 而不判 `FAIL` 的理由：这是运行环境不符，不是驱动或截屏的问题，与 `desktop` 场景帧数不足判 `SKIP reason=no desktop update` 是同一类。开发板实测：桌面上开着系统的设置窗口与任务栏快捷面板时，`fsfront` 的 `SetFullscreenState(TRUE)` 返回 `0x887a0022`（`DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`），内核日志里没有模式核对与提交的行，请求没有到驱动；`dflip` 的 `dda` 一次 16 帧全是 `other`、判 `app frames below 95%`。清空桌面后同一条命令 `fsfront` 21 帧、`dflip` 31 帧，都判 `PASS`。经 ssh 运行时场景程序由计划任务启动，自己无法取得前台，不能把别的窗口挤开。
- `self` 不拦的依据：前台进程启动的进程可以把自己的窗口设为前台 [网页: https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setforegroundwindow]。终端窗口的进程不在本脚本的祖先进程里时（例如终端由系统代为托管），窗口归 `other` [推断]；这时把终端最小化，或经 ssh 运行。
- `mpo`、`mpoyuv`、`dswap` 三个场景的窗口是置顶的 960×540 小窗，没有实测到被前台窗口妨碍，只写 `CAPFG` 行，不拦。`desktop` 场景同样只写。
- `SKIP` 不计入失败，脚本的退出码仍是 0。要求这两个场景必须运行的判据，另核对 `CAPCHECK` 行的 `verdict` 是 `PASS`，不能只看退出码。

### 整屏翻转场景的判读

- 截屏只在场景程序运行期间有效。`dflip`、`fsfront` 两个场景等场景输出里的一行出现后才启动 `capprobe`：这一行出现、并且场景程序还在运行，才算就绪。场景程序已经退出时判 `FAIL reason=scene exited before the capture (exit <场景的退出码>; scene error: <场景输出里最后一条 ERROR 行>; foreground before the scene: <启动之前的前台窗口>)`，不截屏；场景输出里没有 `ERROR:` 行时不写 `scene error` 一段。按固定秒数等待的 `mpo`、`mpoyuv`、`dswap` 在等待期间退出时原因相同。20 秒内没有等到这一行而场景程序还在运行时判 `FAIL reason=scene did not reach '<这一行>' in 20 s`，同样不截屏。
- 取帧循环结束时场景程序已经退出的，`capprobe` 给出的 `PASS` 与 `FAIL` 都改判 `FAIL reason=scene exited during the capture (exit <场景的退出码>)`，`FAIL` 另接 `; capture: <capprobe 的原因>`；`capprobe` 自判 `SKIP`（接口不可用）时不改。四个带场景程序的场景都判这一条。"取帧循环结束"是脚本边等 `capprobe` 边读它的输出看到的一行：三种截屏是 `capprobe capture ends after <毫秒> ms`（在拆会话、释放设备与汇总之前打），录屏是 `REC stage=capture|write …`（见上文"录屏（rec-*）"一节）；看到时记下场景程序是否还在运行。`wb` 与没打出这一行的 `capprobe`（旧版，或取帧之前已失败）按它退出时的状态判。按退出时判的写法曾在开发板上把 `mpo` 场景的 `wgc` 判成 `FAIL`（驱动包 `30.0.1207.1243`）：36 帧全是 `app`，12 秒的场景在 `capprobe` 拆会话期间按时长正常退出（`exit 0`）。
- 场景程序要在每一步开始时把分步行写出，上一条的"等一行"才成立：`d3d11probe` 从版本行 `d3d11probe 1.51` 的版本起这样做（`-dflip` 的版本行在 `NOTE: -t ... too tight ...` 一行之后，是输出的第二行）。更早的版本把输出留在缓冲里、退出时才落盘，配上不核对场景是否还在运行的脚本，`dflip` 与 `fsfront` 的截屏全部落在场景退出之后，截到的是桌面，见 [troubleshooting.md](troubleshooting.md) 第一行。
- `dflip` 三种截法都按场景画面判：系统在截屏期间把整屏翻转的应用退回合成，三种截法的帧都由 dwm 重画，见 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md)。电脑实测（NVIDIA 显卡，同一组程序）三种截法各 11～13 帧全是 `app`。
- `dflip` 场景的时间安排：场景程序带 `-seconds 12`，第 1 段长 12 秒；`capprobe` 截 6 秒、每 100 毫秒取一帧、至少 10 帧，与 `mpo` 场景相同（开发板实测 `mpo` 的 `dda` 这样截到 23 帧）。`capprobe` 的 6 秒从取第一帧之前起算，不含建设备与建截屏会话的时间；第 1 段余下的 6 秒留给这段准备时间。要 `d3d11probe 1.52` 或更高与打印 `capprobe capture starts` 一行的 `capprobe`：更早的两个程序配这份脚本时，`d3d11probe` 报 `-seconds` 的用法错，这一行判 `scene exited before the capture`。
- 经 ssh（会话 0）运行时脚本把自身映射到会话 1，再把会话 1 的输出原样打印在 `-- session 1 output --` 一行之后：`CAPCHECK`、`CAPLOG`、`RESULT` 各行都从行首开始，两种运行方式下相同。会话 1 的计划任务以 `RunLevel Highest` 运行，会话 0 的 `console user ... runs the script once in session 1, run level Highest (...)` 一行写出这一项；理由见 [design.md](design.md)"会话 1 的运行身份"。
- 脚本因未处理的终止错误停下时，先写一行 `ERROR: capture-check stopped on an unhandled error (<异常类型>): <错误文本>`，再写出错位置（`ERROR:   At <脚本>:<行> char:<列>`、出错的那一行代码、标出范围的一行）与调用链（`ERROR:   stack: at <函数>, <脚本>: line <行> | ...`，最多 8 层），末行 `RESULT pass=0 fail=0 skip=0 exit=2`；会话 1 那次另补 `CAPCHECK_EXIT_2`，会话 0 打 `session 1 exit 2`。会话 0 仍拿不到退出码时（`session 1 exit ?`），在会话 1 的输出之后、末行 `RESULT pass=0 fail=0 skip=0 exit=2` 之前写两行原因：`ERROR: the session 1 run wrote no CAPCHECK_EXIT_ line, ...` 与 `ERROR:   output file <文件> (<行数> line(s) 或 nothing written); task state <状态> after <秒> s; last task result 0x<码>`。判读见 [troubleshooting.md](troubleshooting.md) 第一行。
- 在开发板上以非管理员运行时（会话 0 与在会话 1 的终端里直接运行都算），脚本写 `ERROR: run capture-check.ps1 from an elevated pwsh 7 on the board: ...` 并以 2 退出，不运行场景。
- `fsfront` 场景的时间安排：场景程序带 `-hold 12`，交第一帧之后在独占全屏里保持 12 秒、每 100 ms 交一帧同色画面；脚本等分步行 `fsfront: hold in fullscreen` 出现后截 6 秒、每 100 ms 取一帧、至少 10 帧，与 `dflip` 相同。截屏只落在保持段里：保持段之后程序退出全屏、换交换链再进全屏，这些过渡期间 `dda` 按文档失效、`gdi` 可能取到过渡中的画面，见 [design.md](design.md)"独占全屏场景里的过渡帧"。保持段里截到黑帧仍判失败。要 `d3d11probe 1.54` 或更高；更早的程序不认 `-fsfront -hold`，报用法错，这一行判 `scene exited before the capture`。
- `dflip` 场景的 `dflip seg<N> mode` 行只记录，不判：截屏期间系统把整屏翻转的应用退回合成，两台显示器复制时 dwm 也不把应用缓冲放上叠加层；应用缓冲在不截屏时能否进入叠加层由切片 `dflip-overlay` 判，见下文"开发板判据"与 [design.md](design.md)"AFBC 交换链缓冲在整屏翻转场景里进直接扫描"。

## 开发板判据

下表的切片写在 `board-checks.psd1`，都不改拓扑、不插拔、不需要人在场，逐条核对过[显示安全](../../../testing/display-safety.md)的四条规则；画面除 `dda-recreate` 按 `static` 记（只有桌面本身，主屏换模式时黑两次、每次约 1 秒），其余都按 `slow` 记。拓扑照开发板实测：两个口扩展，主屏（源 0，1920×1080）在第二个口，Pixio 在第一个口；`DeskCluster` 缺省，第二个口的图层池是桌面 CLUSTER1、层 1 CLUSTER0、层 2 ESMART0，第一个口是桌面 CLUSTER2、第一层叠加 CLUSTER3。第二个口的那个 Cluster 叠加窗口由图层池提供，见 [图层池](../../../display/mpo/layer-pool/testing.md)（`DSP-MPO-POOL`）。

| 切片 | 运行什么 | 判据 | 画面 |
|---|---|---|---|
| `dflip-overlay` | 重启 GPU 设备，随后在控制台会话里各运行一次 `d3d11probe -dflip` 与 `d3d11probe -mpo -seconds 10`，最后 `gpudiag disp`。AFBC 缺省，不设 `RK_UMD_AFBC_PRIMARY` | 两步的探针 `RESULT` 通过；探针进程的用户态日志有 `OpenAdapter: afbc scanout read: … hw flags 0x3f`，没有 `afbc displayable: off`，有 `CreateSharedResource #n: AFBC primary` 建资源行（应用缓冲按 AFBC 建）；两步期间的内核日志有层 1 布局 1（AFBC）的核对放行或拒绝记录，没有 `an afbc plane needs a cluster window`，没有层 1、2 上布局 1 的 `kind displayable allocation` 拒绝取证行，没有 E 级行、页错误与超时恢复；`dflip seg2`、`dflip seg3` 与 `mpo mode` 的 `overlay` 大于 0 | `-dflip`：盖住主屏的无边框窗口，固定深灰底（约 26,26,31），一个 48×48 青绿方块按时间水平平移，中段盖一个 320×200 深灰小窗 2 秒后撤掉。`-mpo`：主屏正中 960×540 的无边框窗口，出现时就是深灰，同样一个 48×48 青绿方块平移。都不做整屏换色；重启 GPU 设备时整屏黑一下再亮 |
| `window-capture` | `capture-check.ps1 -Scene mpo -Method dda,wgc,gdi`（合成窗口场景的三种截法），之前先运行 `capprobe -selftest` | `capprobe` 自测通过；三行 `CAPCHECK scene=mpo` 的 `verdict` 都是 `PASS`；`RESULT` 的 `fail` 为 0；这一步的内核日志干净 | 主屏正中 960×540 的深灰窗口（约 26,26,31）里一个 48×48 青绿方块平移，每个截法开关一次窗口 |
| `dflip-capture` | `capture-check.ps1 -Scene dflip -Method dda,wgc,gdi`（整屏翻转场景的三种截法），之前先运行 `capprobe -selftest` | 同上，三行 `CAPCHECK scene=dflip` 都是 `PASS`：前台被别的顶层窗口占着时这一行判 `SKIP`，按本切片的写法记为不通过 | 盖住主屏的深灰无边框窗口里一个 48×48 青绿方块平移，每个截法开关一次窗口 |
| `fsfront-hold` | `capture-check.ps1 -Scene fsfront -Method dda,gdi`（独占全屏保持段的两种截法：场景带 `-hold 12`，截屏只落在保持段里），之前先运行 `capprobe -selftest` | 两行 `CAPCHECK scene=fsfront` 都是 `PASS`（每一帧底色占比不低于 90，见上文"帧"一节）；`RESULT` 的 `fail` 为 0；内核日志干净 | 进出独占全屏：缓冲与主屏桌面同尺寸，整屏静止纯色深灰（26,26,31），窗口类背景刷与清屏色同色；在全屏里保持 12 秒（每 100 ms 清成同一底色再交一帧），随后退出全屏、换一条 `FLIP_DISCARD` 交换链再进全屏一次并退出；从窗口出现到退出全屏一直是同一种颜色、不移动。每个截法运行一次 |
| `record` | 缺省开关下 `capture-check.ps1 -Scene dflip -Method rec-sw-cpu,rec-sw-gpu,rec-hw`（三种录屏组合各录 10 秒） | `rec-sw-cpu`、`rec-sw-gpu` 的 `CAPCHECK scene=dflip` 都是 `PASS`；`CAPUMD` 各行只记录（`rec-sw-gpu` 配软件编码器时 `vpblt=0`）；`rec-hw` 只记录（驱动不报编码能力时为 `SKIP`，默认编码开关已开而未装 `-WithHmft` 或受 D3D12 选型限制时记实际读数）；`REC-ENUM`、`REC-APPREC`、`REC transform` 各只记录；这一步的内核日志干净 | 主屏整屏深灰窗口（约 26,26,31）与一个 48×48 青绿方块平移约 20 秒；不做整屏换色。三种组合各录一段 |
| `record-hwenc` | 缺省状态下（不写开关、不重启 GPU 设备：`Parameters\VideoEnable`、`VideoEnc` 与适配器类键 `VideoEncodeH264` 均已按驱动缺省与测试板装包时补写的值启用；需带 `-WithHmft` 的驱动包以注册硬件编码 MFT，由切片 `Preflight` 读 `gpudiag video units`、三项开关与 H.264 编码 MFT 变换键核对，不满足时判 `INVALID`），直接运行 `capture-check.ps1 -Scene dflip -Method rec-hw-gpu`（硬件变换开关加 D3D11 设备管理器，只录 10 秒；预计用时 `Seconds = 100`） | `CAPOUT REC-ENUM hardware count` 不为 0；`CAPOUT REC encoder="Microsoft AVC DX12 Encoder HMFT" … manager=d3d11` 正好一行（Sink Writer 选中本项目 HMFT，不是时 `FAIL`）；`CAPCHECK scene=dflip method=rec-hw-gpu` 为 `PASS`（首末两帧对照与读回视频逐帧判读都通过）；`CAPOUT REC color=`、`CAPOUT REC frames`、`CAPOUT REC transform`、`CAPOUT REC-ENUM approved` 与 `CAPOUT REC-HWTRY` 行只记录 | 同上 |
| `dda-recreate` | 控制台会话里一步：`display-mode.ps1 -Query` 读主屏的当前模式，`-ListModes` 选一个宽高不同的逐行模式（同刷新率、面积小于当前者里最大的一个优先）；后台起 `capprobe -method dda -expect none -seconds 30 -every 100 -maxlost 2`（主屏），4 秒后换到那个模式（不加 `-Save`），再过 5 秒换回原模式。还原步无论前面成败都运行，当前模式与原模式不同就换回去 | 两次换模式的 `RESULT action=size` 都是 `changed=yes`、`failed=no`；`TEST cap_dda` 一行的 `lost` 不为 0；至少一行 `capprobe dda recreate after ACCESS_LOST try <i>/<n> hr=0x00000000`；没有 `desktop duplication lost, recreate failed`；内核日志干净。换模式期间截到黑帧与超时是预期的，`TEST cap_dda` 的结论只记录。主屏没有第二个宽高不同的逐行模式时前提不满足，整片判 INVALID | `static`：桌面本身，主屏黑两次、每次约 1 秒 |

- Sink Writer 选不选本项目 HMFT（开发板实测）：只有打开硬件变换开关（`MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS`）才考虑硬件编码器；交 D3D11 设备管理器时选中它（开发板上只有它一个硬件 H.264 编码器），交 D3D12 设备管理器时不选、改用系统的软件编码器 `H264 Encoder MFT`（`REC encoder="-" hardware_url=- manager=d3d12`），这时 HMFT 接受 Sink Writer 的同一组设置（`REC-HWTRY result=accepted`）。D3D12 一种不选的成因是平台行为：Sink Writer 向 D3D12 设备管理器取 `IDXGIDevice` 得到 `E_NOINTERFACE`，不按适配器枚举硬件 MFT，激活 `MFTEnumEx` 排序后的第一项（[编码器 MFT › 平台](../../../video/encode/hmft/platform.md)"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"一节）。批准的插件策略下不列出它（`REC-ENUM approved count=0`）：HMFT 写不了微软签发的优先级（[编码器 MFT › 平台](../../../video/encode/hmft/platform.md)"排序与策略过滤"一节）。所以 `record-hwenc` 跑选得中它的 `rec-hw-gpu`，判它录出的画面；`rec-hw` 留在 `record` 里只记录。`rec-sw-gpu` 不开硬件变换开关，才是软件编码器加 DXGI 表面输入。
- `record`、`record-hwenc` 两个录屏切片的读数按 [troubleshooting.md](troubleshooting.md)"系统录屏失败"一节的判读表给出结论。系统录屏程序选编码器的规则不开源，失败要按所用程序再查，见[编码器 MFT › 平台](../../../video/encode/hmft/platform.md)。

- 用户态驱动的日志写在 `C:\rock5t\tmp\d3d10umd-<进程号>.log`，不进探针的标准输出（见[诊断与开发板辅助 › 证据放哪](../../../testing/helpers/README.md#证据放哪)）。`dflip-overlay` 的两步因此由控制台会话里的 `pwsh` 以 `Start-Process` 启动探针、拿到进程号；探针退出后先原样打印它的输出，再从它的日志里取本进程这一段（进程号复用时文件是追加的，取最后一个写有本进程号的文件头之后的行），把 AFBC 判定的几类行加前缀 `CAPT-UMD ` 打印出来，最后以探针的退出码退出。这几类行是关键行，缺省就写，不需要打开详细日志。
- `dflip-overlay` 先重启 GPU 设备：叠加核对的拒绝行每个源每个字段只写第一次，取证行每源前 8 次，重启后从头计数，本切片两步里的拒绝一定写得出来；内核的回答行 `qai: afbc overlay scanout …` 也在重启后 dwm 重开适配器时写出（只记录）。
- 判据里的 `hw flags 0x3f` 与 `port 1 first overlay CLUSTER0` 来自内核的回答：内核按每个有叠加池的口算这一位，池按窗口布局算、不看拓扑（[AFBC 主表面 › 按资源种类分两位](../afbc-primary/README.md#按资源种类分两位)），`DeskCluster` 缺省时不管接不接 DP 都是这一句。这一格窗口由图层池给出，见 [图层池](../../../display/mpo/layer-pool/testing.md)（`DSP-MPO-POOL`）：目标 2 不在已提交拓扑时 CLUSTER0 归第二个口。
- 截屏三个切片调用驱动包根的 `capture-check.ps1`：脚本、`d3d11probe.exe`、`capprobe.exe`、`probe-x64\capprobe.exe` 与 `lib\kernel-faults.ps1` 都随驱动包进包根（`tools/build.ps1`），按 `-ProbeDir` 缺省即可找到。脚本在会话 0 被调用时自己经计划任务映射到会话 1；计划任务以 `RunLevel Highest` 运行，会话 1 的子进程才读得到只许管理员读的内核日志。三个切片的 `cap` 一步打出 `session 1 exit ?` 或 `ERROR` 行时，按 [troubleshooting.md](troubleshooting.md) 第一行判读。`record`、`record-hwenc` 两个录屏切片同样以这一步调用它，调用方式与 `cap` 一步相同。

`dflip-overlay` 的判读：

| 读数 | 结论 |
|---|---|
| `dflip.read`、`mpo.read`、`dflip.afbc`、`mpo.afbc`、`nooff`、`noafbcplane`、`nocluster` 都通过，`seg2`、`seg3`、`mpo.mode` 的 `overlay` 大于 0 | 内核回答可以扫描 AFBC，应用的翻页模型交换链缓冲按 AFBC 建，叠加核对放行，dwm 把它放上叠加层（层 1 的 CLUSTER0） |
| `notread` 不通过（`OpenAdapter: afbc scanout not read: … hr=… payload=… magic=…`） | 用户态没有读到内核的回答，按缺省不许可 AFBC：按行里的 `hr`、`PayloadSize` 与魔数查适配器私有信息的查询（[适配器私有信息](../../../kmd/uapi/adapter-private-info/reference.md)） |
| `read` 一行写出的 hw flags 有 `OVL_KNOWN`（0x10）而 `afbc` 不通过、`off` 不通过 | 回答读到了，可显示资源仍按线性建：看 `buffers` 一行的 `Misc`、`Bind` 与 `pPrimaryDesc`，按 `UmdPolicy.h` 的 `AfbcResourceKindFor` 对照这块缓冲被分到哪一类 |
| `nooff` 与 `afbc` 通过，内核日志仍有布局 1 的 `kind displayable allocation` 拒绝取证行 | 被拒的可显示分配不是探针进程建的：看取证行的 `pid`（例如 dwm 的交换链缓冲） |
| 用户态与内核的各项都通过，`overlay` 为 0（全是 `composed`），`check` 行是放行或没有核对调用 | 驱动两侧都放行，dwm 没有把应用缓冲放上叠加层，属系统的取舍：看 `calls` 一行的核对次数，按[能力与配置核对 › 平台事实](../../../display/mpo/caps-check/platform.md)判 |
| `dflip.result` 或 `mpo.result` 不通过 | 探针本身失败，先看探针输出里的 `FAIL` 行 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-PRES-CAPT[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

本模块自己的代码是截屏程序与截屏判据脚本；`dflip-overlay` 判的 AFBC 建法是 [AFBC 主表面](../afbc-primary/README.md)的代码，`DxgkDdiPresent` 的分路在内核驱动的公共入口里，都不写进本表。`unit` 一行先编 x64 的 `capprobe` 再跑它的自测，`{mesa-src}` 只用来给编译脚本取 Vulkan 头（`build-tests.ps1` 对所有程序都核对这份头）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/capprobe/`、`gpu-win:tools/board/capture-check.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only capprobe -Src {mesa-src} && mesa\tests\out\x64\capprobe.exe -selftest` | `^RESULT pass=[1-9][0-9]* fail=0 skip=0 exit=0$` |
| `unit-check` | L2 | `pwsh -NoProfile -File tools/board/capture-check.ps1 -SelfTest` | `^RESULT pass=[1-9][0-9]* fail=0 skip=0$` |
| `dflip-overlay` | 切片 | `D3D-PRES-CAPT:dflip-overlay` | — |
| `window-capture` | 切片 | `D3D-PRES-CAPT:window-capture` | — |
| `dflip-capture` | 切片 | `D3D-PRES-CAPT:dflip-capture` | — |
| `fsfront-hold` | 切片 | `D3D-PRES-CAPT:fsfront-hold` | — |
| `record` | 切片 | `D3D-PRES-CAPT:record` | — |
| `record-hwenc` | 切片 | `D3D-PRES-CAPT:record-hwenc` | — |
| `record-hwenc-h264ltr` | 切片 | `D3D-PRES-CAPT:record-hwenc-h264ltr` | — |
| `dda-recreate` | 切片 | `D3D-PRES-CAPT:dda-recreate` | — |

## 自测

`pwsh -NoProfile -File tools\board\capture-check.ps1 -SelfTest` 不截屏、不启动场景程序与 `capprobe`，在电脑上运行，末行 `RESULT pass=42 fail=0 skip=0`；其中 `session1-error` 一例另起一个 `pwsh` 以 `-Session1` 运行本脚本。`mesa\tests\out\x64\capprobe.exe -selftest` 同样不截屏，末行 `RESULT pass=146 fail=0 skip=0 exit=0`（其中 `rec-hwtry-line` 核 `REC-HWTRY` 结论行的两种写法，`rec-sample-time` 核样本时刻按写入序号排，`rec-hw-transforms` 核硬件变换开关只给 `rec-hw`，`rec-sw-encoder` 核软件编码的组合选中硬件 MFT 时判错；`rec-frames` 逐例核首末两帧之外那道逐帧判读）。
与判读有关的用例：

- `kernel-notes-not-faults`：换出钩子的 I 级说明行（开发板实测的一句）、同一句的 W 级写法、`hwq` 的计数行与 `I ddi: ResetFromTimeout -> ...` 都不算。
- `kernel-fault-lines`：开发板实测的 `E vm: unhandled page fault in AS6 (vm 25) at va 0000010464000000`、`E mmu: AS6 fault status=206002c0 ...`，上报行 `W pagefault: DMA_PAGE_FAULTED fence ...`，显示的 `W vopmmu: grp0 fault: ...` 与 `W vopmmu: page fault storm: ...`，视频的 `W video: venc page fault group ... with no job in flight ...` 各判中一次。
- `kernel-reset-engine`：开发板实测的同一次单引擎复位，W 级结论行判超时恢复，I 级快照行不算。
- `fsfront-fill`：各帧 `bg=0.0`（开发板实测）判失败，`bg=99.0` 判通过，没有帧行判失败。
- `fsfront-fill-no-bg`：三行 `CAPFRAME` 里一行 `bg=99.0`、一行没有 `bg=`、一行截断在 `bg=` 处，判 3 帧中 2 帧未达门槛。
- `scene-umd-capture`：场景进程日志在记号之后新增的两行（开发板实测的 `_Present1`、`Rotate identities ...`）原样存进文件，记号之前的 `CreateSharedResource ...` 不算；记号时日志还不存在的进程，之后建的整份都取（`afbc primary: on ...` 一行）；没有场景进程时记 0。
- `scene-env`：`-SceneEnv` 设进的变量在场景程序启动期间生效，之后恢复：设之前不存在的变量恢复后仍不存在，值里的 `=` 原样保留。
- `scene-line`：场景输出里有 `dflip: seg1 app window only` 一行（开发板实测的原文）而场景程序已经退出时不算就绪；场景程序还在运行时算就绪；文件里没有这一行时等到超时，不算就绪。
- `scene-alive`：截屏结束时场景程序已经退出，`PASS` 与 `FAIL` 都改判 `FAIL reason=scene exited during the capture (exit 0)`，`FAIL` 另接 `; capture: too few frames`，`SKIP` 不改；场景程序还在运行时原样带出。
- `rec-scene-at-capture-end`：开发板实测的 `rec-sw-gpu` 输出（`finalize` 看门狗超时）写到 `REC stage=capture ok` 为止，两个进程都在运行时判场景还在、场景已退出时判已退出，`capprobe` 已退出而没有这一行时交回空值；`capprobe` 退出时场景已退出的情形下，整行仍是 `verdict=FAIL reason=stage timeout`；`dda` 没有看到取帧结束行（旧版 `capprobe`）时与 `wb` 一样按 `capprobe` 退出时判。
- `shot-scene-at-capture-end`：`mpo` 场景 `wgc` 的输出（帧数取开发板 `30.0.1207.1243` 的读数：36 帧全是 `app`）写到 `capprobe capture ends` 为止、两个进程都在运行时判场景还在，之后两个进程都退出，整行仍是 `verdict=PASS reason=none`；去掉这一行（旧版 `capprobe`）时按退出时判，仍是 `FAIL reason=scene exited during the capture (exit 0)`；`dda`、`gdi` 用同一行，开始行不算结束。把 `Resolve-SceneGone` 换回只认录屏的写法时本例判 `FAIL`。
- `rec-hw-diag`：`rec-hw` 没选中本项目 HMFT 的输出里，`REC-ENUM approved`、选中的变换链与 7 行 `REC-HWTRY` 都转出成 `CAPOUT`；`d3d12umd-<进程号>.log` 存进 `-Out` 并在现场段多一段 `umd12`，驱动的 `invalid argument` 拒绝行原样转出，没有这份日志时写一行 `none`，其余截法没有 `umd12`；看门狗的汇总行 `written=14 readback=212` 记成 `frames=14`、`app=212`。
- `rec-diag`：录屏的 `capprobe` 带 `RK_UMD_VERBOSE=1`，`dda` 与 `wb` 不带；只在录屏、`capprobe` 跑过且判 `FAIL` 时转出现场；`capprobe` 的用户态日志按进程号取、超出上限留最后的行，没有日志时不建文件；1000 行的用户态日志转出前面的 `video: rga3 route …` 一行与末 400 行，500 行的内核增量转出 100 条 `video: rga0` 行与末 40 行；非 ASCII 字符写成 `?`；每行都以 `CAPDIAG rec-sw-gpu ` 开头。
- `rec-umd-count`：录屏每个截法的 `CAPUMD` 行只数整行是 `VideoVpBlt` 的入口行（行尾空白不算差别），带参数的关键行与别的入口不算；没有日志时 `umd_lines=0 vpblt=0`。
- `foreground-kind`：七个前台窗口依次归为 `unknown`、`none`、`shell`（外壳的桌面窗口）、`shell`（`explorer` 的 `Shell_TrayWnd`）、`other`（类名 `WorkerW` 而进程不是 `explorer`）、`self`（进程号在祖先进程里）、`other`（按系统设置窗口的写法构造，中文标题写成 `??`）；场景表里只有 `dflip`、`fsfront` 按 `other` 拦。
- `early-exit-reason`：场景在截屏之前退出的原因行带退出码、开发板实测的 `ERROR: SetFullscreenState(TRUE, primary output) failed, hr=0x887a0022 (exclusive fullscreen unavailable)` 一句与启动之前的前台窗口；场景输出里没有 `ERROR:` 行时只带退出码与前台窗口。
- `foreground-read`：在本机取一次前台窗口，调用不抛出、类别是五类之一，祖先进程里有本进程；只打印类别。
- `session1-error`：另起一个 `pwsh`，以 `-Session1 -Scene desktop -Method gdi` 运行本脚本，`-Out` 给一个名字里有 `|`、建不出来的目录，探针目录里只放一个空的 `capprobe.exe` 占位；`Invoke-CapCheck` 建输出目录时以终止错误退出。`-OutFile` 里有异常类型与错误文本一行、`At <脚本>:<行> char:<列>` 一行与从 `Invoke-CapCheck` 起的调用链一行，倒数第二行 `RESULT pass=0 fail=0 skip=0 exit=2`，末行 `CAPCHECK_EXIT_2`，进程以 2 退出。
- `session1-task`：会话 1 计划任务的启动方式，输入取开发板实测：脚本 `C:\rock5t\drivers\rk3588gpu\30.0.1205.1303\capture-check.ps1`、`-Out C:\rock5t\tmp\capcheck\132748-dflip`、`-Scene dflip -Method dda,wgc,gdi -Arch arm64 -Display 0`（板上两台 1920×1080，选主显示器）、`-ProbeDir` 为包根、`-OutFile C:\rock5t\tmp\capcheck-132748.txt`。参数串与开发板打出的 `command` 一行逐字相同，`RunLevel` 是 `Highest`、`LogonType` 是 `Interactive`；`RunLevel` 换回缺省的 `Limited` 时本例判失败。另以末尾带反斜杠的包根路径核对：末尾的反斜杠加倍（`"...\30.0.1205.1303\\"`），其后的 `-OutFile`、`-SceneEnv`、`-Dump` 仍是单独的参数。
- `hresult-text`：`InvalidOperationException` 的 HRESULT 写成 `hr=0x80131509`；以不存在的程序走一遍 `Start-Checked`，返回 `start failed, hr=0x<8 位>`，不抛出。失败码是负数，先转 `[uint32]` 会在 `catch` 块里再抛一次，把接住的错误变成未处理的终止错误。
- `no-exit-reason`：会话 0 拿不到退出码时的两行原因，输出文件与行数取开发板实测（`C:\rock5t\tmp\capcheck-132748.txt`，5 行）；结果码 `1`、`0x00041301`、按 `uint32` 与 `int` 两种取值给的 `0xC0000005` 与取不到（`n/a`）各一次，输出文件没有内容时写 `nothing written`。
- `wb-pass`：画面回读通过的一段 capprobe 输出（按 `cap_wb.c` 的输出格式构造，开发板尚未运行），`TEST cap_wb` 的 `frames` 记成 `frames`、`judged` 记成 `app`；`capprobe wb …` 的 6 行都转出并加 `CAPOUT` 前缀，其中 `capprobe wb display 2 … target=1 port=1` 一行逐字比对。
- `wb-skip`：开关 `DiagPhysAccess` 为 0 时校准被拒、`TEST cap_wb SKIP`，判 `SKIP reason=DiagPhysAccess is not 1`。
- `wb-fail`：取帧缓冲尾部被写（`tail_dirty=1024`）时 `TEST cap_wb FAIL`，判 `FAIL reason=the buffer tail was written past the expected size`。
- `wb-motion-plan`：`mpoyuv` 配 `wb` 的场景时长与连拍（`Test-WbMotionPlan`，取帧间隔取开发板 30.0.1207.1657 的实测）：现在的 4 秒加 40 秒五条都成立；那次上板的 3 秒加 15 秒有两条不成立（第一次取帧离平移段末尾只有 0.05 秒，场景 18 秒就退出）；平移 6 秒越过折返点。
- `rec-pass`：录屏通过的一段（`written=311 readback=311`），TEST 行没有 `judged=` 时 `frames` 取 `written`、`app` 取 `readback`；`REC …`、`REC-ENUM …`、`REC-APPREC …` 共 9 行都转出。
- `rec-counts-same-source`：录屏的 TEST 行带逐帧判读计数（`written=131 readback=131 judged=131 app=116 black=0 stale=0 other=15`，按 `cap_rec.c` 改后的输出格式构造）时 `CAPCHECK` 行报 `frames=131 app=116 black=0 stale=0 other=15 verdict=PASS`，即 `frames` 取判过的帧数、`app` 取其中探针画面帧数，与 `REC frames` 行同源同值；探针在判读之前退出的那条路径仍按 `written`/`readback` 报数（`rec-pass` 与 `rec-scene-at-capture-end` 两例核着）。
- `rec-skip`：缺省开关下 `TEST cap_rec_hw SKIP reason=no hardware H.264 encoder …` 原样记为 `SKIP`。
- `method-args`：新截法给两个程序的参数，逐串比对：`wb` 用选中的显示器序号与场景表的期望（`mpoyuv` 的 `-expect motion -count 12 -every 1000 -center`、`hdr10` 的 `-expect hdr10 -count 3 -every 1000`），录屏是 `-method rec -seconds 10` 加三项开关与 `-enum -apprec`（`rec-hw` 与 `rec-hw-gpu` 各比一次）；`wb` 与 `dda` 的判读区域相同（`mpoyuv` 是 `-region 2400,270,960,540`，`hdr10` 不加）；场景程序配 `wb` 与 `rec-*` 时换参数（`mpoyuv` 的 4 秒加 40 秒、`dflip` 的 20 秒），`wb` 与 `rec-*` 预留的取帧秒数是 60 与 10。

计划任务的令牌另有仓库级的静态核对：`tools/test/cases/tools/11-session1-t490.ps1`（由 `tools/test/test-tools.ps1` 按次序点源运行）查 `tools/board/` 下（含子目录）每个 `New-ScheduledTaskPrincipal` 都写了 `-RunLevel`，嵌入板上脚本的会话 1 令牌段与 `tools/lib/session1.ps1` 的那一段逐字相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 电脑 | 首帧对照改取判读起点那一帧、起点跟着读回画面走（窗口只给上限 32 帧）、录屏的 `CAPCHECK` 行与 `REC frames` 行同源之后：`mesa\tests\build-tests.ps1 -Arch x64 -Only capprobe` 与 `-Arch arm64` 末行都是 `BUILD-TESTS PASS … warnings=0`，`mesa\tests\out\x64\capprobe.exe -selftest` 末行 `RESULT pass=146 fail=0 skip=0 exit=0`（`rec-frames` 的 detail 行带 `full=` `2325=` `ltr=` `start16=` `mid=` `after=` `lost=` 七个用例名），`tools\board\capture-check.ps1 -SelfTest` 末行 `RESULT pass=42 fail=0 skip=0`（含 `rec-counts-same-source`）。包 `30.26.1214.2325` 的两份 `rec.txt` 按新口径离线重判：`record-hwenc` 起点 16 → 20、`tail=111 tail_app=111 skip=20` 判 `PASS`，`record-hwenc-h264ltr` 起点 16 → 17、`tail=118 tail_app=118 skip=17` 判 `PASS`；两片在开发板上未运行 |
| 2026-12-05 | 电脑 | 会话 1 的计划任务改为 `RunLevel Highest`、未处理的终止错误写 `ERROR` 行与 `CAPCHECK_EXIT_2`、会话 0 拿不到退出码时写原因之后：`-SelfTest` 末行 `RESULT pass=27 fail=0 skip=0`。受限令牌下把内核日志路径换成只给 SYSTEM 与 Administrators 的文件，以 `-Session1 -Scene desktop -Method gdi` 运行：改动之前的脚本输出停在 `CAPMON selected monitor[1] 1920x1080 at (0,0)`、进程以 1 退出（与开发板上三片相同）；改动之后写出 `System.UnauthorizedAccessException`、`Get-FileMark` 的 `Test-Path` 一行与调用链，末两行 `RESULT pass=0 fail=0 skip=0 exit=2`、`CAPCHECK_EXIT_2`。`-Scene desktop -Method gdi -Arch x64` 在电脑上照常运行，`gdi` 22 帧 `PASS` |
| 未验证 | — | 开发板：三个截屏切片的 `console user` 一行写 `run level Highest`，会话 1 的输出走过 `CAPFG` 到各截法的 `CAPCHECK` 行；桌面清空时 `dflip`、`fsfront` 的 `CAPFG` 行的 `kind` |
| 2026-12-05 | 电脑 | 补四个开发板切片与判据汇总表、`capture-check.ps1` 与 `capprobe` 进包根之后：`unit` 一行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`、末行 `RESULT pass=47 fail=0 skip=0 exit=0`，`unit-check` 一行末行 `RESULT pass=23 fail=0 skip=0`；`board-run.ps1 -List -Module D3D-PRES-CAPT` 列出四个切片（`dflip-overlay` 30 条判据）。`dflip-overlay` 的两步脚本在电脑上以不出画面的程序代替探针核对过：取到进程号、按退出码退出，对同一进程号两段的日志只取最后一段 |
| 未验证 | — | 开发板：`dflip-overlay` 在开发板实测的拓扑（两个口扩展、主屏在第二个口）下的判读表各项；三个截屏切片在新包上的 `CAPCHECK` 行 |
| 2026-12-05 | 电脑 | 桌面复制失效之后改为隔 250 ms 重试、每次重新找输出（`design.md`"独占全屏场景里的过渡帧"一节）：`capprobe` 两个架构 `BUILD-TESTS PASS … warnings=0`，`capprobe -selftest` 末行 `RESULT pass=46 fail=0 skip=0 exit=0`；重建一路要真实的模式切换，本机没有运行 |
| 未验证 | — | 开发板：Pixio 换 4K、打开 HDR 之后 `capprobe -track` 的 `recreate … try <n>/20` 行与取到的帧数（`VK-WSI-HDR:stutter`） |
| 2026-12-01 | 电脑 | 加前台窗口的 `CAPFG` 行、整屏场景遇到别的顶层窗口判 `SKIP`、场景提前退出的原因行带场景的 `ERROR` 行与前台窗口之后：`-SelfTest` 末行 `RESULT pass=23 fail=0 skip=0`。电脑上前台是别的程序的窗口时，`-Scene fsfront -Method dda`（探针目录里放两个空文件占位，不显示任何画面）不启动场景，`CAPRUN ... scene_exit=none cap_exit=none`，`CAPCHECK ... verdict=SKIP reason=foreground window blocks the scene (kind=other ...)`，末行 `RESULT pass=0 fail=0 skip=1` |
| 未验证 | — | 开发板：桌面清空时 `fsfront`、`dflip` 的 `CAPFG` 行的 `kind`（预期 `shell` 或 `none`）与两个场景仍然运行；桌面上开着设置窗口时两个场景判 `SKIP reason=foreground window blocks the scene`，`CAPFG` 行写出那个窗口的进程名与类名；在板上的终端窗口里直接运行时 `kind` 是否为 `self` |
| 2026-11-30 | 电脑 | `fsfront` 改为带 `-hold 12`、等 `fsfront: hold in fullscreen` 后截 6 秒之后：`-SelfTest` 末行 `RESULT pass=20 fail=0 skip=0`；`d3d11probe 1.54` 两个架构 `BUILD-TESTS PASS ... warnings=0`。核对结果保存分派原因串之后，`hosttest_mpo` 的开发板实测输入（第二个口 CLUSTER1 桌面、单平面层 1、AFBC 1920×1080）判 `window for the layer` = ESMART0、原因 `an afbc plane needs a cluster window`，经分组核对拷贝后原因串不变 |
| 未验证 | — | 开发板：`capture-check.ps1 -Scene fsfront -Method dda,gdi` 两行的帧数、黑帧与 `bg`；`d3d11probe -fsfront -hold 12` 的 `fsfront hold 12 s: presents=... failed=0` 一行；`-dflip` 用 AFBC 缓冲时 `disp.mpo: check source ... rejected` 一行的行尾是 `an afbc plane needs a cluster window` |
| 2026-11-30 | 30.0.1130.324 | 开发板，只接第二个口一台显示器（桌面 CLUSTER1）：AFBC 交换链三段全是 `composed` 的原因由 ETW 与内核日志判明：dwm 把应用缓冲作为层 1 单平面请求核对，内核驱动按"AFBC 只进 Cluster 窗口"拒绝（池里只有 ESMART0），线性缓冲的同一请求放行、进独立翻转。`fsfront`（本包与 30.0.1130.1044 两包，共三次）：`gdi` 每次 8 帧，全黑 1～2 帧、其余 `bg=100.0`；`dda` 一次 0 帧、一次 2 帧后 `AcquireNextFrame hr=0x887a0001`、一次 1 帧后场景退出。截屏的 1 秒里程序在做读回与进出全屏，不是稳定的全屏画面 |
| 2026-11-30 | 电脑 | 场景程序每一步写出分步行、脚本核对场景是否还在运行之后：`-SelfTest` 末行 `RESULT pass=20 fail=0 skip=0`。`d3d11probe 1.51` 的 `-dflip`（NVIDIA GeForce RTX 4070 SUPER）输出重定向到文件，`dflip: seg1 app window only` 一行在启动后 0.86 秒可读，当时场景还在运行；改动前的程序运行的 6.9 秒里文件长度一直是 0。同一场景运行期间用 `capprobe` 各截 1 秒：`dda` 12 帧、`wgc` 11 帧、`gdi` 13 帧全是 `app`，截屏那一段 `dflip seg1 mode composed=25～28 overlay=38～42`，不截屏时 `composed=0 overlay=66～68` |
| 2026-11-30 | 电脑 | `-dflip` 第 1 段加长、`capprobe` 的秒数改从取第一帧之前起算之后：`-SelfTest` 末行 `RESULT pass=20 fail=0 skip=0`。`d3d11probe 1.52 -dflip -seconds 12`（NVIDIA GeForce RTX 4070 SUPER）运行期间 `capprobe -seconds 6 -every 100`：`dda` 55 帧、`wgc` 55 帧、`gdi` 49 帧全是 `app`，`setup took` 211、342、0 毫秒，三次 `TEST dflip PASS` |
| 2026-11-30 | 30.0.1130.324 | 开发板，`d3d11probe 1.51`、第 1 段 2 秒、截 1 秒的旧安排，场景在截屏期间一直运行（`scene_exit=0`，原因不是 `scene exited`）：`dda` 一次 0 帧、两次 1 帧（`CAPFRAME method=dda n=1 t_ms=1162 verdict=app bg=99.9 block=238,516,48,48`），`wgc` 一次 0 帧，`gdi` 一次 9 帧全是 `app`，都判 `FAIL reason=too few frames`。0 帧的两次 `timeouts=0`：1 秒的时限在取第一帧之前已经用完。截到的帧都是场景，没有 `stale`、`black`、`other`。合成方式：AFBC 交换链三段全是 `composed`（`dflip seg1 mode composed=58 overlay=0`）；`RK_UMD_AFBC_PRIMARY=0` 时 `seg1 composed=39 overlay=17`、`seg2`、`seg3` 全是 `overlay`。`CAPLOG` 各行 `kmd_e=0 kmd_fault=0 kmd_tdr=0`。`mpo` 的 `dda` 23 帧全是 `app`，`PASS` |
| 2026-11-30 | 30.0.1130.832 | 开发板，`d3d11probe 1.52`、第 1 段 12 秒、截 6 秒：两台显示器复制（第一个口 3840×2160）时 `dflip` 的 `dda` 8 帧、`wgc` 7 帧，都判 `FAIL reason=too few frames`，`gdi` 37 帧 `PASS`；截到的帧全是 `app`，`timeouts` 0 与 1，场景第 1 段 379 帧。同一包只接一台显示器时 `dda` 12 帧。`setup took`：一台显示器的四次 765～1421 毫秒，复制的四次 2688～4094 毫秒，分项没有记录，原因未查清 |
| 2026-11-30 | 电脑 | `capprobe` 改成先把映射整幅拷到普通内存再判读、加 `capprobe timing` 行之后：`capprobe -selftest` 末行 `RESULT pass=23 fail=0 skip=0 exit=0`；`capprobe -method dda -seconds 2 -expect none -minframes 0`（NVIDIA GeForce RTX 4070 SUPER）6 帧，`capprobe timing frames=6 copy_to_staging_and_map_ms=4 copy_out_ms=6 judge_ms=11` |
| 未验证 | — | 开发板：`capprobe` 标准输出改为不缓冲、`wgc` 收尾加 `Close` 之后，`capprobe -method wgc` 的输出重定向文件是否有内容、两行 `Close hr=` 的取值。改动前开发板实测：`wgc` 退出码 0、截图已写出，输出文件 0 字节。电脑上（NVIDIA GeForce RTX 4070 SUPER）输出重定向到文件：`capprobe -selftest` 末行 `RESULT pass=23 fail=0 skip=0 exit=0`；`capprobe -method wgc -seconds 1 -expect none -minframes 0` 两行 `Close hr=0x00000000`，末行 `RESULT pass=1 fail=0 skip=0 exit=0` |
| 未验证 | — | 开发板：`capprobe` 改过读回之后 `capture-check.ps1 -Scene dflip -Method dda,wgc,gdi` 三行是否 `PASS`、`capprobe timing` 行各步的读数（每帧时间落在哪一步）；`mpo`、`mpoyuv`、`dswap` 三个场景在 `capprobe` 的秒数改变起算点之后的帧数 |
| 2026-11-29 | 电脑 | 加场景进程用户态日志的收集与 `-SceneEnv`、`-Dump` 之后：`-SelfTest` 末行 `RESULT pass=18 fail=0 skip=0`；`d3d11probe -dflip`（NVIDIA GeForce RTX 4070 SUPER）三段 `dflip seg<N> mode composed=0 overlay=66/67/67 ...`，`TEST dflip PASS` |
| 2026-11-29 | 电脑 | 补固件启动失败的故障判读行（四种故障结论算、`no page fault and no bus fault` 不算）、MCU 总线错误行与 E 级的 `GPU_FAULT`、`PROTM_FAULT` 行之后：`-SelfTest` 末行 `RESULT pass=16 fail=0 skip=0`，`test-kernel-faults.ps1` 末行 `all 94 checks passed` |
| 2026-11-28 | 电脑 | `-SelfTest` 末行 `RESULT pass=14 fail=0 skip=0` |
| 2026-11-28 | 电脑 | 去掉走不到的 `reset: begin (<超时原因>)`、补 `ResetHwEngine` 里自行复位的两行与视频中断 DPC 的 IOMMU 故障行、`mmu: AS<n> fault ` 只认 E 级之后：`-SelfTest` 末行 `RESULT pass=16 fail=0 skip=0`，`test-kernel-faults.ps1` 末行 `all 83 checks passed` |
| 2026-11-28 | 电脑 | 判法抽成 `tools\lib\kernel-faults.ps1`、补齐显示与视频的页错误前缀、单引擎复位计为超时恢复、缺 `bg=` 的帧行计为未达门槛之后：`-SelfTest` 末行 `RESULT pass=16 fail=0 skip=0`，`test-kernel-faults.ps1` 末行 `all 71 checks passed` |
| 未验证 | — | 开发板：用本脚本对已取回的 `pres`、`visible-pres` 两段证据离线重判，换出钩子的说明行不再判成页错误，`fsfront` 三种截法按 `bg` 判失败 |
