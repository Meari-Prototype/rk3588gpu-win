# 系统投屏组件测试

本文件列 GPU 驱动一侧投屏判定的开发板读数、上板切片与验证记录。读数工具为 `kmtprobe miracast` 与 `tools/board/mira-state.ps1`，旁路探针为 `castsim`，输出含义见本模块的 `reference.md`。

## 开发板判据

1. Wi-Fi 网卡不在时：`kmtprobe miracast` 列出各适配器的投屏类型；`mira-state.ps1` 写明没有无线网卡，退出码 0。
2. Wi-Fi 网卡在时：`mira-state.ps1` 读出 `netsh wlan show drivers` 的"支持无线显示"一行（显卡与 Wi-Fi 两项）、Wi-Fi Direct 各项能力、视频编码组件、有线网络的类别与 WLAN 网卡状态。
3. 按 Win+K 打开投放界面后各读一次，与第 2 步对照。

## 本机测试

| 测试 | 内容 | 运行 |
|---|---|---|
| `castsim_test` | 计数标记 `castmark.h`：4096 个计数逐一画出再解出；1920×1080 下两块灰阶的读数；640×480 下 6 个计数各按 0.5、0.75、1.5 倍缩放并经 JPEG 质量 50 压缩后解出同一计数；改一格、空白与实心暗块不误认；全范围转换被灰阶检查拦下。探针纯逻辑 `castsim_core.h`：错误行逐字比对；映射判定按开发板实测输入（投屏宿主只出第一帧时 2048 次 `DONOTWAIT` 映射全部忙，判 `never`；每拍 16 ms 连续忙时第 126 次过 2000 ms 截止）；用户态驱动日志的读法按开发板实测的日志原文行（`SharedSync`、`ResourceMap`、线程栈块新建行）与修复后的格式串；尺寸的取法 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only castsim_test`，构建后自动运行，末行 `castsim_test: PASS (pass=<n> fail=0)` |
| `castsim` 在电脑上 | 用本机的适配器跑通整条流程：`castsim.exe -adapter <序号>`。没有本驱动的适配器、又不给 `-adapter` 时写 `ENV` 行，退出码 2 | 见 [reference.md](reference.md#castsim) |
| `kmtprobe miracast -Want` | 电脑上没有本驱动的适配器：写 `ENV` 行，末行 `pass=0 skip=1`；取值写错与配错子命令退出 2 | `kmtprobe.exe miracast -Want NOT_SUPPORTED` |
| 两个切片的判据回放 | `verdict` 按三种读数各判一遍：缺省态（`PostComp` 未设、`type=NOT_SUPPORTED`）通过；`PostComp` 为 1 只出一行 `SKIP`；开关未设却给出 `type=MS` 不通过；没有本驱动的适配器时只出一行 `SKIP`；`bypass` 按开发板实测的新建分配行判 0x4c00000 块的个数（0、4 块通过，5 块不通过）与映射超时的 `ERR` 行 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> -Module DSP-MIRA-STACK` |

## 上板切片 `verdict`：显卡一侧的缺省态

上板判据写 `DSP-MIRA-STACK:verdict`。本模块暂停开发、开关 `PostComp` 缺省保持 0（[design.md](design.md#设计选择)），本片判的是这个缺省态：显卡一侧不报无线显示支持。不写开关，在开发板原有的设置下运行，约 10 s；不需要人在场，不出画面，不上传文件。

| 判据 | 来源 | 期望 | 出处 |
|---|---|---|---|
| `want` | `kmtprobe miracast -Want NOT_SUPPORTED` 的末行 | `RESULT` 的 `fail` 为 0、`pass` 不少于 1：本驱动的适配器 `type=NOT_SUPPORTED` | 驱动不报 `VirtualModeSupport` 时系统判不支持（[platform.md](platform.md#显卡一侧的判定)） |
| `err` | 同上 | 没有 `ERR` 行 | 同上 |

- 只记录：本驱动的 `MIRACAST` 一行（`row`），`netsh wlan show drivers` 的"支持无线显示"一行（`wlan`，写成 `MIRA-WLAN <原文>`；没有无线网卡时 `netsh` 不写这一行，读数写 `MIRA-WLAN none: …`）。
- 判读：
  - 开关 `PostComp` 缺省（未设或 0）时 `type=NOT_SUPPORTED`，本片判 PASS。
  - 开关未设或为 0、却给出 `type=MS` 时本片判 FAIL，`ERR` 行为 `field=VirtualModeSupport want=0 got=1 ctx="PostComp=absent,type=MS,…"`：驱动在缺省设置下报了 `VirtualModeSupport`，复制、缩放、模式列表与光标的全系统行为随之改变。
  - 开关不是缺省（`ctx` 里 `PostComp` 既不是 `absent` 也不是 `0`，例如测投屏时手动置 1）时，探针写 `field=VirtualModeSupport want=0 got=1 ctx="PostComp=1,…"`，本片只出一行 `SKIP`（`postcomp`），结果为 INVALID：开发板不在缺省设置下，读不出缺省态。
  - 没有本驱动的适配器时探针写 `ENV kmtprobe case=miracast …`，本片只出一行 `SKIP`，结果为 INVALID。

## 上板切片 `bypass`：投屏管线的离屏重放

上板判据写 `DSP-MIRA-STACK:bypass`。`castsim` 按开发板实测的投屏宿主调用次序，在开发板上重放取帧、转换、映射与编码，不经 Wi-Fi 与接收端，不需要人在场，不写开关；时长预算 45 s（探针主循环 10 s，加设备、子进程与编码的准备）。运行器把 `mesa\tests\out\arm64\castsim.exe` 传到板上运行，取这一步期间的内核日志。

| 判据 | 来源 | 期望 | 出处 |
|---|---|---|---|
| `result` | `castsim -seconds 10` 的末行 | `RESULT` 的 `fail` 为 0、`pass` 不少于 1 | 各项的判法见 [reference.md](reference.md#项) |
| `err` | 同上 | 没有 `ERR` 行 | 同上；映射的截止 2000 ms 按开发板实测（宿主上下文提交到完成九成位 264 ms，单个作业最长 266 ms） |
| `klog` | 这一步期间的内核日志 | 没有 E 级的行与页错误、超时恢复事件 | — |
| `blocks` | 同上：新建分配行 `created <i>/<n>: size 4c00000 ` 的行数 | 不超过 4 | 用户态驱动的块数上限 `PANFROST_BO_CACHE_BOUNDED_MAX_DEFAULT`（panfrost 的 `pan_bo.h`，缺省 4）；开发板实测没有上限时投屏 20 s 新建 27 块 |

- 只记录：`STAT castsim-umd` 一行（`umd`，用户态驱动日志里的屏障行与线程栈块读数），没有取到大线程栈块时的 `INFO castsim did not take a 0x4c00000 …` 一行（`tls`），各项的 `TEST` 行（`tests`）。
- 判读：

  | 现象 | 指向 |
  |---|---|
  | `map` 判 FAIL，`ERR castsim case=map obj=staging-nv12 field=DONOTWAIT … got=busy(…)` | 自建暂存资源的映射在共享同步屏障上等待，投屏宿主只出第一帧的那一类问题回来了；`STAT castsim-umd` 的 `map_barrier` 大于 0 时可确认 |
  | `umd` 判 FAIL，`ERR castsim case=umd obj=staging-nv12 field=SharedSync.barrier` | 用户态驱动对自建、不跨进程的资源做了屏障 |
  | `barrier` 判 FAIL，`ERR castsim case=barrier obj=shared-bgra(opened) …` | 打开来的共享资源在 CPU 写之前没有屏障：屏障的判据收得过窄 |
  | `marks` 或 `child` 判 FAIL | 转换、拷贝或跨进程共享的内容不对，`ERR` 行写出期望与读到的计数或灰阶 |
  | `blocks` 判 FAIL | 线程栈块没有上限地新建 |
  | 有 `tls` 一行 | 本次运行没有取到 0x4c00000 一档的线程栈块，`blocks` 通过不能说明有上限的复用 |
  | `encode` 与 `decode` 为 `SKIP` | 系统里没有本适配器的硬件 H.264 编码器，不算失败 |

- 画面：`castsim` 不开窗口，屏幕上不绘制任何内容；源帧与转换结果都在离屏表面上。按[测试画面的防闪烁规则](../../../testing/display-safety.md)核对离屏画面本身：底色静止；每帧变化的只有 64×64 像素的计数块（每 500 ms 变一次）与 32×32 像素的方块（每帧平移 2 像素）；两块灰阶与标记外框静止；不做红色交替与条纹。
- 不绑定拓扑：尺寸取适配器第一个输出的当前模式，读不到时 1920×1080；不要求接哪台显示器。没有本驱动的适配器时探针写 `ENV castsim case=adapter …`，本片只出一行 `SKIP`。

## 上板切片 `frames`：投屏的帧在走

切片写在同目录 `board-checks.psd1`，上板判据写 `DSP-MIRA-STACK:frames`。

- 前提：开关 `PostComp` = 1（显卡一侧才报支持投屏）。运行器在切片开始前写入开关并重启 GPU 设备，切片结束后写回原值（原来没有该值时删除）并再重启一次。
- 需要人在场：GPU 设备重启之后在开发板上按 Win+K，以"复制"模式投到 Windows 电脑的"无线显示器"应用，投屏保持到切片结束。切片本身不画画面，屏幕上是投屏中的桌面。
- 读的是投屏宿主进程的用户态驱动日志：已加载 `miradisp.dll` 的 `WUDFHost.exe`（先查已加载的模块，查不到再查命令行），日志 `C:\rock5t\tmp\d3d10umd-<pid>.log`。切片最多等 180 s，直到该进程的日志里出现 `CopyEntry` 行；读一次，等 60 s 再读一次。只运行 `pwsh.exe`，不上传文件。

| 判据 | 结果行 | 期望 | 门槛的出处 |
|---|---|---|---|
| `timeouts` | `MIRA-UMD-SHAREDSYNC timeouts=<n> lines=<k>` | `timeouts=0`：日志里 `SharedSync` 行的 `timeouts` 取最大值，没有该行时记 0 | 开发板实测只出第一帧时，暂存资源的每次 `DONOTWAIT` 映射都在屏障上超时，2048 次里 `timeouts=2048` |
| `frames` | `MIRA-UMD-FRAMES grew=<0\|1> copy_before=<n> copy_after=<m>` | `grew=1`：60 s 前后日志里最大的 `CopyEntry` 序号变大 | 开发板实测只出第一帧时 `CopyEntry` 停在 #3，90 s 不再增加 |
| `klog` | 该步期间的内核日志 | 没有 E 级的行与页错误、超时恢复事件 | — |

- 只记录的读数：宿主进程号与找到它的方式（`MIRA-UMD pid=… found-by=…`），两次读数各自的 `CopyEntry` 最大序号、`SharedSync` 行数与 `timeouts`、`SharedSync skip` 行数、`DONOTWAIT` 报"还在画"的行数（`MIRA-UMD-BEFORE`、`MIRA-UMD-AFTER`），以及日志是否到达大小上限（`MIRA-UMD-LOG capped=…`）。
- `CopyEntry` 行限频：前 8 次各一行，之后每 256 次一行。每秒拷不到约 4.3 帧（256 / 60）时，60 s 内可能没有新行，`frames` 判 FAIL；这时看 `busy` 与 `skip` 两项的读数判读。序号的增幅只记录，不设门槛。
- 日志到达大小上限（缺省 1 MiB）后不再写新行，`frames` 也会判 FAIL；`capped=1` 时按此判读。

## 上板切片 `recast`：重新投屏时的线程栈块

切片写在同目录 `board-checks.psd1`，上板判据写 `DSP-MIRA-STACK:recast`。需要人在场：切片运行时重新投屏一次，投屏保持到切片结束。不写开关，只运行 `pwsh.exe`，不上传文件，约 2 分钟。

- 前提：投屏在进行。`host` 一步最多等 60 s，找已加载 `miradisp.dll` 的 `WUDFHost.exe`（找法同 `frames`）。找不到时写 `MIRA-HOST none: …` 与读到的 `WUDFHost.exe` 进程号，判 `INVALID`（`premise.host`），不判 `FAIL`，后面的步骤不运行。
- `cast` 一步取 20 s 的内核日志，前后各读一次投屏宿主进程的用户态驱动日志里最大的 `CopyEntry` 序号。

| 判据 | 来源 | 期望 | 出处 |
|---|---|---|---|
| `klog` | `cast` 一步期间的内核日志 | 没有 E 级的行与页错误、超时恢复事件 | — |

- 只记录的读数：
  - `create`：新建 `0x4c00000` 字节分配的行数（`created <i>/<n>: size 4c00000 `）。改动前的开发板实测是投屏卡顿时 20 s 内新建 27 次，只作对照。这一项写不成门槛：用户态驱动的上限 `PANFROST_BO_CACHE_BOUNDED_MAX_DEFAULT`（panfrost 的 `pan_bo.h`，缺省 4）限的是一个进程的 BO 缓存里同时忙着的同类块数（`panfrost_bo_cache_bounded_at_limit` 比的是 `panfrost_bo_cache_fetch_core` 数出的忙块数），不限一段时间里的新建次数。空闲超过 2 s（`PANFROST_BO_CACHE_STALE_AGE_SECS`）的块在下一次放回缓存时被释放（`pan_bo.c` 的 `panfrost_bo_cache_evict_stale_bos`，不分标志），投屏停顿之后的下一段活动重新新建；达到上限而最早的忙块 2000 ms 内没有空闲、或它的完成点没提交时照样新建一块（`panfrost_bo_cache_plan_busy` 之后，计数 `bounded_over_limit`）；内核日志的新建行不带进程，销毁行不带大小，读不出每个进程的块数与被释放的块数。线程栈块带不带上限的标志由 `pan_job.c` 的 `panfrost_batch_get_scratchpad` 按块的大小定。离屏重放 `bypass` 一片是一个进程持续 10 s 的取块，没有停顿，那里的不超过 4 块可以作门槛。
  - `paging`：同一段内核日志里 `D ddi: paging` 的行数。投屏卡顿时开发板实测 20 s 内 3137 次，投屏前 58 次。
  - `frames`：`MIRA-FRAMES pid=<n> copy_before=<a> copy_after=<b> grew=<b-a>`，20 s 前后最大的 `CopyEntry` 序号。改动前的帧率读数（约 3 帧/秒）取自接收端电脑的帧统计，切片读不到；开发板一侧的 `CopyEntry` 行限频（前 8 次各一行，之后每 256 次一行），序号的分辨率是 256 次拷贝，20 s 内分不出 3 帧/秒，“帧率不低于改动前”因此写不成门槛，只记录。日志不在时 `grew=unknown`。
  - `host`：投屏宿主进程号、找到它的方式与日志路径。
- 判读逻辑在电脑上回放过两种情形：投屏在进行、内核日志干净时判 `PASS`，三项读数各一行 `INFO`；找不到投屏宿主进程时只出一行 `INVALID`（`premise.host`）。
- 投屏宿主进程映射的暂存资源是它自己建的，不做跨进程同步的屏障；为什么不做见[跨进程共享资源 › 跨进程同步](../../../d3d-umd/resources/shared-resources/design.md#d3d-res-shr-sync-跨进程同步)。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MIRA-STACK[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行列本模块自己的板上读数脚本与旁路探针目录，排除目录里的单测文件。`miracast` 子命令所在的 `tools/kmtprobe.c` 是各模块共用的探针，GPU 驱动里与本模块有关的只有 `driver/ddi_misc.c` 的 `RkgDxgkQueryInterface` 一处应答，都不写进来。

`unit` 编出并运行 `castsim_test`（"本机测试"一节的第一行）：`build-tests.ps1` 要 `-Src` 指到带 Vulkan 头的 mesa 源码树，单测失败时构建失败，末行不是 `BUILD-TESTS PASS`。

`verdict` 与 `bypass` 不需要人在场，可无人值守运行。`recast` 与 `frames` 带 `Attended`，须人工在场运行：`recast` 要人在切片运行中从发送端电脑重新投屏，`frames` 要在 GPU 设备重启后在开发板上按 Win+K 以复制模式投屏到电脑并保持到切片结束。

模块暂停开发期间（等系统开放，见 [design.md](design.md#设计选择)）不运行 `recast` 与 `frames`，两项没有读数是预期；`verdict` 与 `bypass` 照常随自动批次运行，前者看住开关缺省关闭，后者看住投屏管线里本驱动负责的取帧、转换、映射与编码。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/board/mira-state.ps1`、`gpu-win:mesa/tests/castsim/`、`!gpu-win:mesa/tests/castsim/*_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only castsim_test -Src {mesa-src}` | `^BUILD-TESTS PASS arch=x64 programs=1 warnings=0 ` |
| `verdict` | 切片 | `DSP-MIRA-STACK:verdict` | — |
| `bypass` | 切片 | `DSP-MIRA-STACK:bypass` | — |
| `recast` | 切片 | `DSP-MIRA-STACK:recast` | — |
| `frames` | 切片 | `DSP-MIRA-STACK:frames` | — |

## 验证记录

| 日期 | 驱动包或范围 | 结论 |
|---|---|---|
| 2026-11-03 | GPU 驱动 0.0.1103.707，Wi-Fi 驱动 0.0.11.2 与 0.0.12.0 | Wi-Fi 网卡不在时 `kmtprobe miracast` 三个适配器（本驱动、虚拟显示器、基本显示）都是 `type=NOT_SUPPORTED`，`mira-state.ps1` 写明没有无线网卡、退出码 0。网卡恢复后："支持无线显示"为 `No (Graphics Driver: No, Wi-Fi Driver: Yes)`；`Miracast Sink` 为 `Supported`；视频编码组件类别没有注册；有线网络为公用网络 |
| 2026-11-20 | GPU 驱动 30.0.1120.4，Wi-Fi 驱动 0.0.12.22（未连接），`PostComp` 缺省与置 1 各一轮 | 缺省：`kmtprobe miracast` 三个适配器 `type=NOT_SUPPORTED`，`netsh` 为 `No (Graphics Driver: No, Wi-Fi Driver: Yes)`。置 `PostComp` 1 并重启 GPU 设备：驱动日志 `VirtualModeSupport 1`，三个适配器改为 `type=MS`，`netsh` 为 `Yes (Graphics Driver: Yes, Wi-Fi Driver: Yes)`，Win+K 的"投放"面板列出接收端；删去开关后回到 `No`。同一轮里视频编码组件没有变化。`mira-state.ps1` 改读全局与按适配器两处注册后，全局类别列出 5 个软件编码组件，本驱动适配器的设备键下的类别没有组件 |
| 2026-12-01 | GPU 驱动 30.0.1130.2029（`PostComp` = 1），Wi-Fi 驱动 0.0.12.22（未连接） | 第一次真正投屏，开发板为源端，接收端是 Windows 电脑的"无线显示器"应用：`Wireless Display Supported: Yes (Graphics Driver: Yes, Wi-Fi Driver: Yes)`，`kmtprobe miracast` 本驱动的适配器 `type=MS`；Win+K 列出接收端并连上，扩展与复制两种模式各一次，接收端窗口显示开发板的桌面，鼠标输入回传可用；开发板多出一台显示器 `HKM2450`（接收端所接显示器的标识）。未通过：画面卡顿。投屏期间系统的投屏进程 `WUDFHost` 每秒新建约 2.8 块 `0x4c00000` 字节的 CPU 可见分配、各活 7～8.5 s；内核日志 20 s 内换页操作 3137 次（投屏前 58 次）、`DMA_PREEMPTED` 666 次（投屏前 2 次）、正常完成 375 个（投屏前 753 个）；该进程的作业反复 40～263 ms 没有进展（`sched: stall kick … no progress for 150 ms`）；系统计数器把 3D 引擎的 95.8% 记在该进程名下。内核日志没有 `E` 行。原因在查证 |
| 2026-12-05 | GPU 驱动 30.0.1205.1712（`PostComp` = 1） | 未通过：以"复制"模式投屏，接收端只出第一帧，鼠标照常回传；开发板 3D 引擎约 100%，视频编码 0%。投屏宿主进程（加载 `miradisp.dll` 的 `WUDFHost.exe`）把帧拷进自建的 NV12 暂存资源后，每次 `DONOTWAIT` 映射都在跨进程同步的屏障上超时（2048 次全部超时），`CopyEntry` 停在 #3。原因与改法见[跨进程共享资源 › 测试](../../../d3d-umd/resources/shared-resources/testing.md)，改后由 `frames` 切片复测 |
| 2026-12-09 | GPU 驱动 30.0.1209.543 与 30.0.1209.1239（`PostComp` = 1） | 30.0.1209.543 未通过：接收端全黑。dwm 为投屏显示器建的三块间接呈现缓冲（`pPrimaryDesc` 的 `Flags` 0x8、0x9）被 D3D11 用户态驱动填进 `WrittenPrimaries`，dwm 写它们的提交全部回 `0xC000000D`（2 分钟 2016 次），开发板抓到的码流解出来每帧全黑。30.0.1209.1239 通过（显示）：改为只填建分配时置了 `Primary` 的表面，dwm 日志提交失败 0 次，接收端显示开发板桌面。光标：开发板经 [MS-WDHCE] 发的光标位置（UDP，`microsoft_cursor: none 0100 0100 4abe`）与会话 1 里 `SetCursorPos` 停的 7 个点逐一相同；码流 1920×1080（编码 1920×1088，参数集裁底部 8 行）。已知限制：在接收端用鼠标反向操作时光标错位。接收端协商 `input_category_list=HIDC`，鼠标描述符为 8 位相对量（报告号 40，`Logical Min -127 / Max 127`，`Input 0x6`），344 条报告的 X 位移全是约 34 的整数倍、Y 全是约 61 的整数倍（65535÷1920、65535÷1080），超出截在 ±127；开发板侧是 VHF 虚拟 HID 鼠标原样接收，单条 X 位移 34 的报告使光标前移 161 像素。归属见 [README](README.md#结论) |
