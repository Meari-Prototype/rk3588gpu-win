# 作业执行与完成的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-ENG-JOB decresult` | 解码作业结果读回与 Escape `0xE0B`（`driver/rk3588gpu_wddm.h`、`driver/video_calc.h`）：四个解码单元（1、2、4、5）的 3088 字节提交接受且不写环、3096 字节提交接受且写环、3092 字节拒绝且原因名写明长度，RGA3（单元 7）仅接受 3088 字节；完成、失败、超时、页错误四种判定及开发板实测状态字（VDPU381 `0x00000107` / `0x00000023`、VDPU121 `0x00001001` 等）写环与按序号读回；16 项写满后第 17 项覆盖最旧项；跨上下文查询未命中；`0xE0B` 定位链与 56 字节出参门槛；出错状态字归成码流错误位（开发板实测的取反帧 `0x107` 与全 0 状态字不置位，缓冲空、整帧出错等各位）与写入结果项的条件（完成、失败、超时带，页错误、软件超时与没有读数的单元不带） | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-JOB preempt` | 抢占请求与队列推进的判定 `RkgVidPreemptPlan`（`driver/video_rst_calc.h`）：九行逐值表（没有请求；有请求而有作业在执行；有请求、在等复位、还有 3 个未开始；有请求、空闲、3 个未开始；有请求、空闲、队列空；在等复位而没有未开始的作业；页错误作业留在队首又在等复位；没有请求时不挡启动；摘下数原样传出）；按开发板次序的场景：作业 2295 在执行时收到抢占栅栏号 7 → 2295 结束 → 应答（最后完成 2295），2296、2297 摘下 → 系统以新栅栏号 2298、2299 重提交 → 依次完成。改前的次序（应答之后仍然启动）在同一模型里报出被撤回的 2296（`0x8F8`），与开发板蓝屏参数相同；改后每个栅栏号只上报一次、单调递增 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-JOB` | 启动序列第二段的逐笔对照（固定的 8 笔、用户条目、屏障、启动位；这一段一笔都不落在 IOMMU 的窗口 `0x700`～`0x77F`）；状态判定的纯函数：完成、错误位、超时、页错误各一例，另加十三种边界（含"`0x380` 一位都没置、只有 IOMMU 报页错误"）；解码核出错状态字 `0x384`～`0x39C` 的拆分（全 0、全 1、第 4 片出错的一例、字段之外的位）；启动前的五道判定各一例；清队列与正在写寄存器的启动的判定（没有启动、启动属于别的进程、启动在本次范围里，另加整队清与计数为 2）；失败作业写表补写的行文（开发板实测作业的 164 条写表、空写表、三条的小表、384 条的最宽写表，缓冲不够与越界的行号） | `pwsh -NoProfile -File test\run-core.ps1` |

六条纯函数在 `driver/video_job_calc.h`：`RkgVidJobSteps` / `RkgVidJobStep`（启动序列第二段逐笔生成）、`RkgVidJobJudge`（状态判定；这三个与补写都以引擎的作业描述为参数，vdec0、AV1、编码核 0 的用例各按自己的描述调用同一份函数）、`RkgVidDecErrDecode`（出错状态字的拆分，见[接口](reference.md)第 9 节）、`RkgVidJobStartCheck`（启动前的五道判定）、`RkgVidPurgeStartPlan`（清队列要不要等正在写寄存器的启动）、`RkgVidJobDumpLines` / `RkgVidJobDumpLine`（失败作业的写表补写，见[接口](reference.md)第 7 节）。启动序列第一段（切换页目录 `RkgVidMmuSwitchRun`）的用例在 `VID-MMU-RKMMU` 组，见[瑞芯微 IOMMU 第 2 版的测试](../../iommu/rk-iommu/testing.md)。

- 清队列的判定用开发板实测的一对进程号：进程 `0x26E0` 销毁时进程 `0x2678` 的作业正在写寄存器，判"不等"；两者相同时判"等它写完"；计数为 0 时不论进程号都判"直接清"；整队清（下电、上电、复位）在计数非 0 时一律判"等"；计数为 2（不应出现）时判"等"。
- 写表补写的输入是开发板实测作业的 164 条写表（取自同一段内核日志的逐笔行 `step 9/174`～`step 172/174`）：第 1、2 行与末行逐字对照板上的逐笔行（第 1 笔 `[0x12c]` 的写值按现行的 `0x01000062`，板上那一次是 `0x00000060`；末行 `[0x548]`～`[0x554]`、`barrier`、`[0x128] <- 0x00000001`）；22 行逐行拆回，与 `RkgVidJobStep` 的 174 笔逐笔相同、步号前后相接；每行都不含探针用来找行的 ` done (`、` failed (`、` start: pid `、` timed out`；最长一行加时间前缀与 `vdec: job <N> ` 放得进 512 字节的日志行。最宽的写表（384 条、窗口偏移 `0x100fc`、写值 `0xffffffff`）50 行都不截断；缓冲不够时给空串，不给截断的行。

- 故障优先于状态位：`0x380` = 0 加组 0 的 `INT_STATUS` = 1 判成页错误（`DoneAlso` 为 0）；`0x380` = `0x00000002`（只有中断原状态位）加 `INT_STATUS` = 2 也判成页错误。这两例是"只判 `0x380`"的写法会遗漏的情形：IOMMU 报页错误而解码核一位都没置。
- 启动前的五道判定各一例：可以启动、视频没在运行、标为失效、等复位、队列为空、进程没有影子目录，另加"顺序固定"（第一条先于其余）。

写寄存器、队列与上报在 `driver/vdec.c`、清队列在 `driver/vid_reset.c`，那一段不上主机（要内核对象与真实寄存器），判据是开发板测试与视频探针的 `-empty` 一组。清队列的三条不变量也只能在板上验：等"启动写完"的引用计数、只补报队首起连续的那一段、正在执行的队首被清掉时扣住影子页表（第 6～8 条与第 11 条的板上用例覆盖）。

状态判定按 `0x380` 的读数判，用例按下列输入：

| 用例 | `0x380` 的读数 | 期望 |
|---|---|---|
| 完成 | `0x00000006`（bit1 中断原始、bit2 就绪） | 完成，上报，启动下一个 |
| 总线错 | `0x0000000E`（bit3 与 bit2） | 失败，复位 |
| 错误位 | `0x00000016`（bit4 与 bit2） | 失败，复位 |
| 超时位 | `0x00000026`（bit5 与 bit2） | 失败，复位 |
| 缓冲空 | `0x00000046`（bit6 与 bit2） | 完成，`IrqVdec0Count[4]` 增加 |
| 页错误 | `0x380` = `0x00000006`，组 0 的 `INT_STATUS` = 1 | 完成与页错误都处理，页错误按[视频页错误](../../iommu/page-faults/testing.md)的用例 |
| 开发板实测的硬件超时 | `0x380` = `0x00000023`（bit0、bit1、bit5），没有 IOMMU 中断 | 超时（`VID-ENG-RST` 组），上报完成并排复位 |

- 另加的边界各判一次：`0x380` = 0 在没有故障位时不产生判定；`0x00000003`（两个中断位）、`0x00000043`（缓冲空而没有就绪）、`0x00000200`（软复位就绪）、`0x00000100`（CABAC 结束）都没有就绪位，判失败（主线与厂商都在中断里结束作业，不再等下一次中断）；开发板实测的正常完成 `0x00000107` 判完成；`0x000000F0`（厂商的错误掩码 `f0`）判成超时、报出的位是 `0xB0`；`0x0000003E`（总线错、错误、超时同时置起）判成超时、报出的位是 `0x38`。
- 开发板实测的读数各用一次：产品号 `0x53813F05` 的 `[31:16]` 是 `0x5381`；两组 IOMMU 空闲时 `STATUS` = `0x00000018`（bit3 空闲、bit4 重放缓冲为空；分页没打开、没有未处理的页错误，解码成"没有故障"）；`AUTO_GATING` = `0x80000003`（bit31 已置）；影子目录 `0x44BF1D000` 编码成 `0x4BF1D401`、按读回掩码是 `0x4BF1D400`。
- 两家厂商驱动在同一状态的读数也进用例：厂商 6.1 的 MPP 的八位位表（bit2 就绪～bit9 软复位就绪）与它的错误掩码 bit4～bit7；主线 vdpu381 读同一个 `0x380`、只认 bit2、bit4、bit5、bit9；主线老的 rk3399 变体把同一批状态放在 `0x004` 的 bit12～bit18，那种读法没有 bit2，判失败、不被判成完成。
- AV1 的边界：只有 bit8（原始中断），或 abort（bit11）、外部超时（bit21）、tile（bit23）随 bit8 置起而没有 bit12，判失败；65 个地址高半由地址表生成，逐项按手写的字面表核对。编码核 0 的边界：只有 bit1～bit3 一类不结束作业的位（例如 `0x0000000E`）时不判定。
- 启动序列第二段的用例逐笔核对写值与窗口偏移（`0x12C`、`0x480`、六个 cache 寄存器、三笔用户条目、屏障、`0x128`），再整条走一遍核对启动位只出现一次、是最后一笔、它前一笔是屏障；空写表（10 笔）、384 条上限（394 笔）与开发板第一个作业的 164 条（174 笔）各核对一次。

## 开发板测试

前提是节点 1 已存在、`VideoEnable` = 1。

1. `vdecprobe -empty`：提交一张只写内核自管寄存器的写表。作业结束（`TEST empty PASS`），内核日志有作业完成一行。
2. 连续提交若干次：日志里每次的提交栅栏号递增，完成顺序与提交顺序相同。
3. 启动前写 `0x380` ← 0 之后作业完成（`vdecprobe -empty` 判 PASS、日志有作业完成一行）；没有中断到来时查 `0x02C` 的 bit4（中断屏蔽）与 [reference.md](reference.md) 第 5 节。
4. `kmtsmoke-arm64.exe -LongMs 6000` 与 `d3d11probe` 在视频作业执行期间通过，3D 没有超时恢复。
5. 抢占：节点 1 有作业正在执行时发出抢占请求，日志有请求一行，作业完成之后有应答一行 `D vdec: preempt fence <n> on node 1 answered: DMA_PREEMPTED, last completed <n>; <n> job(s) not yet started dropped …`。一边硬件解码播放一边反复调整播放窗口的大小（视频节点会被要求抢占数次）：不蓝屏，至少一次应答行的摘下数大于 0，没有 `E` 级的上报错误行。
6. 停用再启用 20 次（开发板判据第 6 条）：每次停用之前提交若干作业，日志里每次都有清队列一行（`vdec: video power off: N job(s) dropped...`），重新启用之后的第一次提交仍然启动、仍然完成。作业不留在队列里，非分页池不随次数增长。
7. 进程退出：一个视频作业正在执行时结束进程，日志有清队列一行（原因"process destroyed"）；之后下一个进程的作业从队首重新开始，不报前一个进程的完成。
8. 页错误的后果：造一次页错误（`vdecprobe -fault` 的 `fault_badaddr`），日志有 `E` 一行并写明节点 1 停住直到复位；迟到的就绪位不再产生完成行；随后有 `engine reset (page fault) done` 一行。当前驱动在提交入口就把没有映射的地址拒了（原因码 12）：这一形态没有 `E` 行、没有复位，只有 `W vdec: submit … refused: …` 与拒绝计数加 1，作业按失败上报（第 10 条那种"下一帧照常"同样成立）。
9. 真实解码（`vdecprobe -pcm` 4 帧、`-h264` 13 帧全部通过）：每帧的 `D vdec: job N start: … iommu status S0/S1 raw R0/R1 mask M0/M1 dte D0/D1` 一行里两组 `STATUS` 的 bit1（页错误）与 bit2（停顿）为 0、`mask` 为 `0x00000003`；随后一行 `D vdec: job N page directory switched: dte 0x<写值> read back 0x<读回>/0x<读回>` 的两个读回等于写值去掉低 4 位；内核日志没有 `vdec: page fault` 行与 `failed (page directory switch)` 行；完成行 `I vdec: job N done (done): …, <微秒> us` 不带 `(fail)`，微秒数从启动位起算（176×144 在 1 ms 量级）。`job N start` 一行到 `job N done` 一行相隔毫秒量级，两行之间没有 `job N step` 与 `job N switch step` 行；探针打出的 `fence <n> in <毫秒> ms` 不再在 600 ms 上下。仍有页错误时按[影子页表的测试](../../iommu/shadow-tables/testing.md)第 6 条读 `page fault walk` 一行。
10. 错误位或超时之后：`vdecprobe -fault` 的 `fault_hwtimeout` 把 reg32（`0x080`）写 1，驱动在提交入口把低于软件预算（1.2 s）的阈值抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，编译期断言 Floor < 预算 < TDR 假设 2 s）：作业判 `done`，没有 `E vdec: job N failed (timeout)` 与 `W vdec: engine reset (decoder error)` 行，也没有 `job N … not started: waiting for the engine reset` 与系统的 `CollectDbgInfo reason 0x141`。真正的超时（阈值不低于下限、或单元没有这一格钳制）仍按原来的读法：`E vdec: job N failed (timeout): …; iommu status …; the video engine is reset before the next job`，紧接着 `W vdec: engine reset (decoder error): 7 step(s), …`，复位完成之后下一帧仍然执行，复位期间提交的帧在复位完成之后执行（完成行带写表条数与解码核状态字 `; decoder 0x384-0x39C = …`，不带 `, not executed`）。
11. 另一个 GPU 进程在解码期间反复启动与退出（`vdecprobe -h264` 运行期间，另一个窗口里循环 20 次启动并退出 `kmtsmoke-arm64.exe`）：两个探针各 `fail=0`；内核日志没有 `marked for the reset path`、没有 `job N … not started: waiting for the engine reset`、没有 `W tdr: ResetEngine node 1` 与 `CollectDbgInfo reason 0x141`；每次退出都有 `I pg destroy_process … pid <退出的进程>` 一行。退出恰好遇到作业启动时另有一行 `D vdec: process destroyed (vm seq <退出进程的 VM 序号>): a job start of pid <解码进程> (vm seq <解码进程的 VM 序号>) is writing registers; it belongs to another process, so it is not waited for …`：启动只要数十微秒，20 次里通常一次都遇不到，没有这一行不算失败。这一条的判据是视频引擎复位一侧的切片 `VID-ENG-RST:proc-exit`，步骤与读数行见[超时与单引擎复位的测试](../engine-reset/testing.md)第 7 条。
12. 失败作业的写表补写：`vdecprobe -fault` 的失败作业（`fault_badaddr` / `fault_badaddr_again` 的单元页错误那一路判 `page fault`）各有一行 `I vdec: job N write table replay (<原因>): pid …, <条数> entry(ies), <总笔数> step(s) in <行数> line(s), …`，其后 `<行数>` 行 `D vdec: job N steps <首>-<末>/<总笔数>: [0x…] <- 0x…, …`，步号从 1 接到总笔数，末行以 `barrier, [0x128] <- 0x00000001` 结尾。`fault_hwtimeout` 现在判 `done`（reg032 的 1 被抬到 1.0 s 下限），没有失败行也没有补写行；提交入口拒收的那一笔同样没有执行、没有补写行。正常完成的帧没有这两种行。
13. 解码结果环与兼容：运行 `d3d12probe -vdec -debuglayer` 与 D3D11 解码 `-d3d11legacy`，结果与既有基线一致，内核 `E` 行为 0 且无私有数据长度拒绝日志；D3D12 视频解码统计接入后运行 `d3d12probe -vaux` 的 `vaux_decode_stats`，正常帧报告 `Status` 为 0，第一片截去后一半的帧报告 `Status` 不为 0。
14. 失败作业之后的完成行（判据文件的 `next-done` 切片）：不写开关、不重启，按缺省状态运行——H.264 解码按缺省开（包的 INF 把适配器键 `VideoDecodeH264` 写成 1，设 0 才关），切片的 `Preflight` 在整批开始时读这一项，不是没写或 1 时判 `INVALID`。之后运行 `d3d12probe -vaux`。`RESULT` 行是 `RESULT pass=<N> fail=0 exit=0`；内核日志里作业序号大于 64（完成行的限次）的每一行 `E vdec: job <n> failed (`，其后都有一行 `I vdec: job <n+1> done (`，且这样的失败作业至少有一个（否则这一条没有判别力，判不通过）。配对要算 `n+1`，判据文件的正则写不出，由开发板上的一步 PowerShell 判：读内核日志文件 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`（当前文件里没有设备启动行时先接上轮转出的 `.log.1`），从最后一行 `I start device: OK (` 起（作业序号与完成行的限次都从这一次设备启动起算），每个越过限次的失败作业写一行 `PAIRED job <n> failed, job <n+1> done after it` 或 `UNPAIRED job <n> failed: no done line of job <n+1> after it`，末行 `PAIRS <检查的个数> failed job(s) above 64, <没有配上的个数> unpaired, read from <起点>`；有 `UNPAIRED` 行即不通过。按作业序号配对、不分节点：`-vaux` 只解 H.264，作业都在节点 1。开发板实测：错误帧一段的作业 74、75 判超时，其后分别有作业 75、76 的完成行；作业 74 的前一个作业正常完成，它自己的完成行在限次之外，不写。

没有可见画面：本模块不绘制任何内容，`vdecprobe` 不开窗口。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1107.353 | 没有测到：解码探针的提交到不了驱动，日志没有 `vdec: submit`，`video_jobs` 的 `submit` 为 0。节点 1 的上下文能建成 |
| 2026-11-09 | 30.0.1109.350 | 不通过：`-reject -empty` `pass=24 fail=0`；`-pcm` `pass=6 fail=4`、`-h264` `pass=6 fail=13`，41 个作业全部 `done (fail)`，都在已映射的第一页 `0x10200000`（流数据块，`0x300` 寄存器的写值）上报读页错误。作业开始时两组 `STATUS` `0x19`，在分页打开、不停顿的状态下写 `DTE_ADDR` `0x4E8CC101` 与命令 4。复位每次成功，同段 `kmtsmoke` 与 `fl11probe` 通过。启动序列改为停顿中切换页目录并读回核对，待下一包上板 |
| 2026-11-09 | 30.0.1109.1144 | 不通过：ARM64 `vdecprobe -h264` `pass=19 fail=0`；x64 `vdecprobe-x64.exe -pcm -h264` `pass=21 fail=2`（`h264-main-b-2` 栅栏 3297 ms、`job done (fail) in 0 us`、输出面全是 `0xCD`；`h264-main-b-3` 提交回 `0xC01E0200`）。一帧提交到栅栏约 600 ms，解码本身 93 µs，其余是 174 笔逐笔写行并落盘（相邻两行约 3 ms）；这段时间里另一个进程销毁，清队列等满 50 ms 后把队列标为"等复位"，经过见[超时与单引擎复位的测试](../engine-reset/testing.md)的验证记录。改为启动不逐笔写日志（失败时补写写表）、进程销毁不等别的进程的启动，待下一包上板 |
| 2026-11-19 | 30.0.1119.2157 | 通过（应答抢占时摘下未开始的作业）：一边播放一边调整 VLC 窗口大小两次，节点 1 应答抢占 8 次，其中 2 次摘下未开始的作业（`1 job(s) not yet started dropped without a completion`），系统用新栅栏重新提交；内核日志没有 E 行与上报错误；探针与 VLC 同时解码 8 个码流都与 FFmpeg 逐帧相同 |
| 2026-11-22 | 30.0.1122.648 | 解码作业挂结果环之后 `d3d12probe -vdec -debuglayer` 不退步：满足。`RESULT pass=15 fail=0 exit=0`，与 30.0.1122.44 相同 |
| 2026-11-22 | 30.0.1122.648 | 同一包的 D3D11 解码 `vdecprobe -d3d11legacy`：满足。`RESULT pass=34 fail=0 exit=0` |
| 2026-11-22 | 30.0.1122.648 | 解码时内核日志没有私有数据长度的拒绝行：满足。判据脚本在 `-vdec` 一段命中的是 I 级的 `shared surface not described … no RKG_SURF_PRIV in the resource private data (resource priv 0 bytes, size 30000, …)`，不是长度拒绝，旧包同一段同样有这一行；`-d3d11legacy` 一段 E 行 0 |
| 2026-11-22 | 30.0.1122.648 | 按用户序号读回每帧的判定（`d3d12probe -vaux` 的 `vaux_decode_stats`）：未运行，等 D3D12 视频解码统计接上 |
| 2026-12-03 | 30.0.1203.413 | 通过（第 13 条的统计读回与第 14 条，`next-done` 切片）：`VideoDecodeH264` = 1、重启 GPU 设备之后 `d3d12probe -vaux` 两个适配器各 6 项 `PASS`，含 `vaux_decode_stats`，`RESULT pass=12 fail=0 exit=0`；配对一步 `PAIRED job 74 failed, job 75 done after it`、`PAIRED job 75 failed, job 76 done after it`，末行 `PAIRS 2 failed job(s) above 64, 0 unpaired, read from the last start device line` |

上一节第 1～5 条的部分读数尚未上板，待执行对应步骤。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENG-JOB:next-done`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vdec.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_video` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `next-done` | 切片 | `VID-ENG-JOB:next-done` | — |

- `code` 只写 [README.md](README.md)"代码位置"表里本模块新建的 `driver/vdec.c`：提交分流、校验后的入队、启动作业、完成判定、抢占应答与清队列都在这里。同一个文件里还有[超时与单引擎复位](../engine-reset/README.md)（`VID-ENG-RST`）的复位执行与[多核调度](../multicore/README.md)（`VID-ENG-MCORE`）的分派，它们改动这个文件时本模块的读数同样变旧。启动序列与状态判定的纯函数在 `driver/video_job_calc.h`（经各视频模块共用的 `driver/video_calc.h` 包含）；分流点与上报器在 `driver/ddi.c`、DPC 的调用点（`RkgVidDpcAll`）、ISR 与下电链在 `driver/video_hw.c`、队列与计数的结构在 `driver/video.h`，这些文件都由多个模块共用，不写进来。
- `unit` 运行整份核心主机自测，"单元测试"一节的 `VID-ENG-JOB`、`VID-ENG-JOB decresult`、`VID-ENG-JOB preempt` 三组是其中三节；别的节失败时这一项同样不通过。本机实跑一次约 42 秒，末行 `SELFTEST-CORE: PASS`。
- `unit-kshim` 只运行 `test/kshim/test_kmd_video.c`：在 kshim 上经真实的 `SubmitCommandVirtual` 运行 `vdec.c` 的入队、`vid_mcore.c` 的两核分派与 `vid_reset.c` 的清队列，缺省开 AddressSanitizer。本机实跑一次约 43 秒，末行 `SELFTEST-KSHIM: PASS (47 ok, 0 warnings)`。
- `next-done` 判"开发板测试"第 14 条（失败作业之后的完成行）：不写开关、不重启，按缺省状态验证；`VideoDecodeH264` 为开（测试板装包时补写 1），前提由切片的 `Preflight` 读这一项判；离屏、没有可见画面、不需要有人在场。第 1～13 条在判据文件里没有切片，本表不判。
