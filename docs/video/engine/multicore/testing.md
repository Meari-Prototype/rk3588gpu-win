# 多核调度的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-ENG-MCORE` | 分派规则（上下文有在途作业时留在原引擎；否则取队列较浅的可用引擎，相等取引擎号小的）、按提交次序的上报表（登记、标结果、可上报的前缀、暂存计数、满表与环绕）、两核的复位计划与 `LastAbortedFenceId` 的取法；期望值与参考脚本的五个场景逐值一致。另有一个按开发板次序的场景：作业页错误复位完成 → 新上下文提交（一个启动、一个排队）→ 执行中的作业判超时报出 → 应答抢占 → 复位工作项清队列；断言被撤回的排队提交不报出（`RkgVidMcPreemptFence`），上报序列只含 104（fail）与 177（timeout） | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-PLAT-PWR vdec1 chain` | vdec1 下电链的写序：屏蔽两笔之后、关闭分页之前的"停单元"一段（清掉的队首已启动或本引擎有扣留时先复位单元，复位失败时不关分页、不下电）；开发板实测的段末下电（作业都已完成）不复位、写序不变 | 同上 |
| `VID-ENC-KERN venc1 chain` | 编码核 1 下电链的写序：屏蔽四笔与关闭分页之间的"停单元"一段（复位时多一笔"单元复位"，成功之后重写四笔屏蔽；复位失败时不关分页、不下电、不还扣留）；关闭分页之后还扣留、再写下电表；开发板实测的段末下电（作业都已完成）不复位、共 18 项 | 同上 |

### 内核状态机测试

`test/kshim/test_kmd_video.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行视频的运行时电源、两核分派与队列的生产代码，缺省开 AddressSanitizer。主机上没有视频单元：测试按 `StartDevice` 的视频一段搭出 `VideoRtpm` = 2、两个解码核都在运行的适配器，单元的上电链换成直接置"在运行"；上下文与提交走真实的 DDI。kshim 在运行中核对 IRQL 与锁序；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_video
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `vdec-f1-dispatch-both-cores` | 节点 1 处于进入 F1 之后的状态：两个解码单元不在运行，两个引擎 `RtpmOff` = 1，组件为 F1；此时建 4 个解码上下文，各提交一帧 H.264。提交取设想值：命令长度 4 KiB、格式号 1、0 条目、栅栏号 1～4 | 4 笔提交都成功；作业只排队、不启动，节点上电的工作项已排队，F1 期间到达的计数为 4；vdec0 与 vdec1 的队列深度各为 2：运行时电源关掉的引擎仍然接作业；写表按分派之后的引擎校验，两个核各通过 2 笔、拒绝 0 笔 |
| `vdec-f1-dispatch-board-frame` | 同上，提交取开发板实测的一帧：`vdecprobe-x64.exe -pcm -h264` 解 `h264-main-b-1` 时内核日志逐笔写出的 164 条写表（作业 32），格式号 1（按 `-h264` 推得，不是日志读数），第一笔栅栏号 32；命令长度按 `vdecprobe` 的写法取 64 KiB | 同上；两个核各通过 2 笔、拒绝 0 笔，通过校验的写表条目数为 164 |

- `vdec-f1-dispatch-both-cores` 防止的缺陷：分派只把"在运行"的引擎视为可接作业时，F1 期间与上电期间到达的上下文全部分到 vdec0，并按在途数绑定在那里，一整轮作业 vdec1 都收不到。开发板上节点从 F1 上电时 vdec0 的上电链先完成，vdec1 的还要 12～30 ms。
- 两个用例的分派结果相同：选引擎只看上下文的绑定、两个引擎的队列深度与可用性，在读写表之前完成，命令长度、格式号、条目与栅栏号都不参与。设想值一组之外，另以开发板实测的一帧运行一次，核对真实写表在 vdec1 上也按单元 1 通过校验（vdec0 与 vdec1 同为 VDPU381）。164 条写表与 [作业执行的测试](../jobs/testing.md)里失败作业补写一项用的是同一张表；日志不带条目的标志位，两处都填 0。命令长度与 DMA 缓冲地址不在内核日志里，不是实测值。格式号也不是日志读数：按 `-h264` 推得为 1（H.264），与写表里 `0x024`（reg009 的 `dec_mode`）的值 1 一致。
- 测试进程没有建视频的影子页目录，作业入队时另记一次"没有影子目录"的拒绝启动；F1 期间作业本来也不启动，分派与校验都在这一步之前。

## 开发板判据

在开发板上运行，无可见画面（会话 0，探针不开窗口）。开关的位置见[注册表开关](../../../kmd/diagnostics/registry/reference.md)。

1. 第二个解码核关闭（显式设 `Parameters\VideoDec1` = 0，因该开关现已随驱动缺省为 1）：`vdec: nodes` 一行与每个节点的 `vdec: node <序> = …` 一行与没有多核调度的驱动逐字相同，没有 `engine set` 一行；`vdecprobe -reject -empty -h264 -hevc -vp9 -av1` 与 `vencprobe -reject -h264e` 的各项结论与没有多核调度的驱动相同；`gpudiag state` 没有 `vdec1`、`enc1` 两项与 `video_mcore` 一行。
2. 缺省状态（`Parameters\VideoDec1` 缺省 1，按需上电，不必再改开关重启）：节点数与第 1 条相同；`I vdec: node 1 = VDPU381 (engine 0, unit 1)` 之后紧接 `I vdec: node 1 engine set 0x9: engine 0 (primary, unit 1), engine 3 (second, unit 1)`，其余节点没有这一行；单进程 `vdecprobe -h264` 全部通过且第二个解码核没有作业；多个进程同时解码时全部通过，内核日志没有作业超时、页错误与引擎复位。
3. 持续负载对照：一个 `vdecprobe -vp9 -load <秒>` 进程与 `-h264`、`-hevc` 两个核对进程同时运行，`video_jobs_inflight` 一行出现 `vdec1 node 1 max <n>`，`video_mcore` 一行的 `pair_start` 大于 0。两个逐帧回读的探针进程很少同时占用解码核，只靠它们时第二个解码核可能分不到作业。
4. 编码核 1 上电（`VideoEnable`、`VideoAv1`、`VideoEnc` = 1，`VideoEnc1` = 2，重启 GPU 设备）：内核日志有 `video: venc1 power-on chain done: ...` 一行，在编码核 0 的 `video: venc power-on chain done` 之后；没有 `venc1 power-on chain (failed|unwind|skipped)`；重启后 `VideoEnc1` 读回 0。之后设 `VideoEnc1` = 1 再重启：停止设备时 `venc1 power-off chain done` 在 `venc power-off chain done` 之前，没有下电失败行。
5. 两核编码（`VideoEnc1` = 1）：两个进程同时运行 `vencprobe -h264e`，都 `fail=0`，`TEST` 行的结论与单进程相同；`video_jobs_inflight` 一行出现 `enc1 node 3 max <n>`（n 大于 0），`video_mcore enc node 3` 一行的 `pair_start` 大于 0；内核日志没有作业超时、页错误与引擎复位。
6. 故障隔离（`VideoEnc1` = 1）：一个进程运行 `vencprobe -fault`、另一个进程运行 `vencprobe -h264e`：前者故障项通过，后者 `fail=0`；内核日志里的页错误与复位只出现在一个编码核上，E 行都属于 `-fault` 进程。
7. 第 3 条之后再重启 GPU 设备一次（vdec1 经过一次下电与上电），重复第 3 条：结果相同；内核日志没有 `vdec: engine 3 (node 1) has no timeout timer yet` 一行（vdec1 的超时定时器与复位工作项由上电链建立、下电链停止），没有 `reset request was left pending` 一行。两次停止设备的 `I video: vdec1 power-off chain done (…; irq isr <a> dpc <b>; …)` 中 `dpc` 不大于 `isr`（vdec1 的待处理位只由作业 DPC 取走一次）；没有 `power off: engine 3 (node 1)` 的 `E` 行。
8. 解码 `-mcorefault`（`VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoDec1` = 1；探针坏帧确定落在 vdec1 的那一组）连续运行 3 次：没有蓝屏；坏帧页错误复位的完成行之后各帧 `PASS`；一次失败或超时之后、复位工作项清掉排队作业的 `W` 行里，被应答的抢占撤回的提交写 `is dropped without a completion`、不写它的 `done` 行；撤回的提交由系统重提交（新的、更大的栅栏号），重提交的作业正常执行与报出。之后不重启再运行一次 `vdecprobe-arm64.exe -mcore`：逐帧都 `PASS`，内核日志没有 `timed out`、新的页错误与复位行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1642 | 第 1～3 条通过。第 1 条：`I vdec: nodes 4 (node 1 VDPU381, node 2 VDPU981, node 3 VEPU580)` 与旧包相同；解码探针 155 项、编码探针 41 项的结论与旧包逐项相同。第 2 条：单进程 `-h264` 19/0，之后 `gpudiag state` 没有 `vdec1` 一项；`-h264` 与 `-hevc` 两进程 19/0、28/0，`pair_start 0`（第二个解码核没有作业）；`-h264`、`-hevc`、`-vp9` 三进程 19/0、28/0、60/0。第 3 条：负载进程 25 秒 56928 帧（2277 fps）39/0，两个核对进程 19/0、28/0；`video_jobs_inflight … vdec1 node 1 max 1`，`video_mcore dec node 1: node_inflight_max 2, pair_start 6, order_held 1 (max 1)`；下电行 `vdec1 power-off chain done (… irq isr 6 dpc 6; vdec1 6 0 0 0 0 0 6 0; …)`，vdec0 一侧 `irq isr 57126`。全程内核日志 E 级 0 行，没有作业超时、页错误与引擎复位。第二个解码核执行的 6 个作业是否属于核对进程，从计数分不出来；内核日志没有写出节点 1 的引擎集合（只有 `I vdec: node 1 = VDPU381 (engine 0, unit 1)`） |
| 2026-11-18 | 30.0.1118.1901 | 第 4～6 条通过。第 4 条：`I video: venc1 power-on chain done: hwid 0x50603312, group 0 status 0x00000019 dte 0x049ac100, group 1 status 0x00000019 dte 0x049ac100`，在编码核 0 的链之后；重启后 `VideoEnc1` 读回 `0x0`；停止设备两次都是编码核 1 先下电，没有失败行。第 5 条：单进程 `-h264e` 20/0；两进程都 20/0，27 行 `TEST` 的结论与单进程相同；`video_jobs_inflight … enc node 3 max 1, enc1 node 3 max 1`，`video_mcore enc node 3: node_inflight_max 2, pair_start 59, order_held 0 (max 0)`；E 行 0。第 6 条：`-fault` 2/0、`-h264e` 20/0；页错误 `venc group 0 page fault write at iova 0xffc00000` 与两次 `venc engine reset (…) done: 0 job(s) aborted` 都在编码核 0，编码核 1 的故障与复位行 0；5 行 E 都属于 `-fault` 进程；`video_jobs_enc … fail 3, timeout 0, reset 2, reject 0, fault 1`。下电行 `venc1 power-off chain done (chains up 1, down 1; irq isr 60 dpc 60; …)`：编码核 1 执行了 60 个作业。故障一步两个核只同时启动过 1 次（`pair_start` 59 → 60），一个编码核复位时另一个核上有未完成作业的情形没有测到 |

第 7、8 条尚未上板，待执行上一节对应步骤。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENG-MCORE:rtpm-pair`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/video_mcore_calc.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_video` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `rtpm-pair` | 切片 | `VID-ENG-MCORE:rtpm-pair` | — |

- `code` 只写 [README.md](README.md)"代码位置"表里只属于本模块的 `driver/video_mcore_calc.h`：分派、上报表、上下文绑定、抢占应答与节点计数的纯判定都在这里。`driver/vdec.c` 里的分派、按序上报与节点复位，与作业执行、引擎复位、写表校验等模块的代码在同一个文件里；`driver/video_node_calc.h`、`driver/video_rst_calc.h`（经伞头 `driver/video_calc.h` 包含）是各视频模块共用的纯计算头；`driver/qai.c` 归[适配器能力](../../../kmd/lifecycle/adapter-caps/README.md)（`KMD-LC-CAPS`）。这三个文件都不写进来：写进去之后，别的模块改动它们也会让本模块的读数变旧。
- `unit` 运行整份核心主机自测，"单元测试"一表的 `VID-ENG-MCORE` 一节与两条下电链的写序是其中三节；别的节失败时这一项同样不通过。
- `unit-kshim` 只运行"内核状态机测试"一节的 `test_kmd_video`：在 kshim 上运行 `vid_mcore.c` 的分派与 `vdec.c` 的队列，缺省开 AddressSanitizer。
- `rtpm-pair` 是"开发板判据"第 3 条在驱动自管的运行时电源（`VideoRtpm` 缺省 2）下的一组：三轮各先空闲 3 s 让解码节点关闭，再同时运行 `-vp9 -load 20`、`-h264`、`-hevc` 三个进程，每轮都要 `pair_start` 增加、节点 1 组件的 `to_f0` 增加、三个进程 `fail=0`。`VideoDec1`、`VideoEnable`（缺省 1）与 `VideoRtpm`（缺省 2）均已随驱动缺省生效，切片不再写 `Switches` 或重启 GPU 设备，改由 `Preflight` 核对三项处于缺省值。其余七条还没有切片。
