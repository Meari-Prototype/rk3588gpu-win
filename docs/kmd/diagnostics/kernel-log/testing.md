# 内核日志的测试

本文件写主机自测、开发板判据和验证记录。原理见 [design.md](design.md)。

## 单元测试

| 组 | 覆盖什么 | 命令 |
|---|---|---|
| `hosttest_core` 的 KMD-DIAG-KLOG | 落盘阈值判断：两个条件都要（没落盘的够 128 KB、距前一次叫醒又新写 128 KB）、落完盘不再叫、文件打不开时不每行都叫；常量：环 2 MB、阈值固定 128 KB、一块 64 KiB；最老内容的位置；环的模拟：开发板上那次 746 KB 的突发在 2 MB 环上不丢、换回 256 KB 环加 4 KiB 一块就丢、整段停顿也兜得住；`overwritten` 记号行的拼法：十进制、行首补换行、缓冲不够回 0、记号行不以 `[` 开头；轮转判断（到阈值、块尾半行时等不等）、改名失败后的下一次阈值、`rotated` 记号行的拼法；轮转上限与份数的上下限与缺省（越界回缺省并置位）、改名计划（份数 2～8 的步数与每一步的来源代与目标代、越界与缓冲放不下回 0 步） | `pwsh -NoProfile -File testun-core.ps1` |
| `compile-kernel-one` | `driver/log.c` 过内核态 `/kernel /W4 /WX`（主机单测编不了的文件靠它） | `pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\log.c` |
| `test\run-sched.ps1` 的 `KMD-SCH-SLOT sched thread stall timing` | 调度线程一轮超过 500 ms 时的那一行（判定 `RkgSchedStallPlan`）：落盘这一步的用时算在内，同量级慢轮限速、更长的一轮不受限速，醒来迟到的差值与「哪一步慢」分开 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `test\run-kshim.ps1 -Only test_kmd_mem` 的 `klog-sys-run-sampled` | 限频（`rk3588gpu.h` 的 `GpuLogSampled`，规则见 [reference.md](reference.md) 的“限频的行”）：系统上下文分页命令表的执行结果行（`hwq_exec.c` 的 `RkgHwqRunPagingTable`）正常执行 2048 次只写 2 行（任意连续 2048 个累计数里恰有 2 个 1024 的倍数；本进程从没执行过时另多 `#1` 一行）、行尾带 `; run #n)`；1 条记录放不下的反常执行照常写 `0/1 paging record(s) executed`。用例必须登记在 `main` 的最后：计数器是文件级 `static`，它一口气执行 2049 次，排在前面会改掉后面各用例那次执行的累计数。同一程序的 `pg-queued-update-pt-live`、`pg-vapa-fallback-close` 原来找 `1/1 paging record(s) executed` 那一行，改读分页诊断计数 `executed`（`RKG_PGC_EXECUTED`）的增量 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_mem` |

KMD-DIAG-KLOG 取用的开发板真实取值：五条 `overwritten` 记号 532920、13037、6307、340、113724 字节，一段截在半行上的原文 `D pg update: process FFFF8A88436CB6`，以及 0.3 s 写进 746533 字节、丢 75453 字节、16 ms 里 12 轮这组数。

环的模拟（`SimRingLost`）按 1 ms 一格输入生产速率、落盘线程每轮取一块并把当次占用的时间计入去，覆盖判断与 `log.c` 同一份 `GpuLogRingOldest`。四条用例：2 MB 环不丢；换回 256 KB 环加 4 KiB 一块就丢（模型对得上开发板的现象）；整段 0.3 s 一次都没落盘时 2 MB 兜得住；同样的停顿 256 KB 丢。

轮转那一组取用的开发板真实取值：第一次轮转的长度 68971574 与阈值 67108864；轮转之后文件又长到 3675250119 字节；新文件第一行 `--- rk3588gpu: log rotated, previous 68971574 bytes are in rk3588gpu-kernel.log.1`；半行那一段 `D pg update: process FFFF8A88436CB6` 用来验“块尾不是换行时，还有数据就等、没有更多数据就不再等”；只留一份时轮转后的 `.log.1` 是 67109316 字节（约 24 分钟写满一份，调试级约 2.7 MiB/分钟），用来核对上限与份数：67109316 在缺省的 64 MiB 上限下该转，把上限调到 128 MiB 就不该转；`rotated` 记号的 67109316 逐字对上。

编不了的：落盘线程的建与停、`KeSetEvent` 唤醒、`ZwWriteFile` 与轮转、`SavedLog` 写入。这些要内核与文件系统，只能在开发板上看。

## 开发板测试

| 判据 | 怎么看 |
|---|---|
| 回归通过 | 回归输出 `RESULT: PASS (0 failed step(s))`，日志判定照旧通过 |
| 不丢行 | 回归输出里没有 `INCOMPLETE`；日志窗口里没有 `overwritten` 记号 |
| 日志判定生效 | 日志判定是 `PASS` 或 `FAIL`，不是 `window incomplete — not judged` |
| 文件跟得上环 | 运行一轮回归后 `gpudiag log -Kernel` 末尾的时间戳与 `gpudiag log` 末尾的相差不到 1 s |
| 开机时文件已超过 64 MiB 会先轮转 | 开机后新文件第一行是 `--- rk3588gpu: log rotated, previous N bytes …`；`.log.1` 的大小是 N。`I log: rotated at N bytes …` 在环尾，排在开机时未落盘的那几行之后（环为空时它就是第二行） |
| 开机取值的日志行与实际一致 | 开机日志有一行 `I log: live log file limit 67108864 bytes, keeping 4 file(s) (Parameters\LogFileMaxMB = 64, Parameters\LogFilesKeep = 4)`；改过注册表时两个数字跟着变 |
| 保留多代 | 轮转几次之后同一目录有 `.log.1`、`.log.2`、`.log.3`，没有 `.log.4`；`.log.1` 的修改时间最新，`.log.3` 最老；每次轮转都有一行 `I log: rotated at …` |
| 越界取值按缺省 | 把 `LogFileMaxMB` 写成 1、`LogFilesKeep` 写成 20 之后重载驱动，开机日志有两行 `W log: Parameters… is out of range …; using …`，随后那一行 `live log file limit` 是 64 MiB 与 4 份 |
| 运行压力测试时文件不会无限长 | 10 分钟压力后文件不超过单份上限加一轮落盘的量（压力下约几百 KB，上限一个环）；按缺省 4 份时同一目录有 `.log.1`～`.log.3`；文件里 `log: rotated at` 至少一条 |
| 轮转失败也留一行 | 删除或改名失败时有一行 `W log: rotation at N bytes failed at generation A to B …`，带失败码、下一次阈值与份数；同一个失败码只出现一次 |
| 读日志不蓝屏 | `gpudiag log -All` 与 `gpudiag log -Follow` 运行期间不出现 `0xD1`，环里有内容时按 `Next` 读完 |
| 日志量（`KMD-DIAG-KLOG:volume`） | arm64 上跑一次 `d3d12probe -sm6`：15 类限频行（[reference.md](reference.md) 的“限频的行”）每类不超过 256 行；`alloc … created` 与 `pg upd#… queued` 照写；判据里读全部 `D` 行的一条 info 让板上不筛 `D` 行，证据里是整份内核日志（`load-arm64-klog-filter.txt` 是 `KLOGR-FILTER dropped=0`），拿它量限频后的 MiB/分钟。判据见同目录 `board-checks.psd1` |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1943 | 主机：`SELFTEST: PASS`（KMD-DIAG-KLOG 加 20 条）；三个变体 `0 errors, 0 warnings` |
| 2026-10-22 | 0.0.1022.2020 | 开发板：旧路径窗口里没有记号，日志判定 PASS。新路径窗口 45908 行，14 个 `overwritten` 记号都在行首，共丢 97857 字节；丢失集中在两段突发，其中 0.3 s 写进 671080 字节、丢 75453 字节，16 ms 里 12 个记号。空闲时直接读文件尾，与环尾相差不到 1 s。没有 `PsCreateSystemThread failed`。结论：落盘线程在跟，256 KB 的环兜不住这段突发；环改为 2 MB |
| 2026-10-22 | 未生成驱动包 | 主机：`SELFTEST: PASS`（KMD-DIAG-KLOG 加 5 条）；三个变体 `0 errors, 0 warnings`；`driver/log.c` 过内核态 `/kernel /W4 /WX`。环 2 MB、阈值固定 128 KB、一块 64 KiB。没上板 |
| 2026-10-22 | 0.0.1022.2215 | 开发板：旧路径回归 0 失败（68 步），日志判定 PASS。新路径窗口 48359 行，没有 `INCOMPLETE`，日志判定都是 `PASS`。这次开机的两个日志文件里 0 个 `overwritten` 记号，没有 `PsCreateSystemThread failed`。空闲时连取三次，环尾与文件尾相差不到 1 ms。切回旧路径不蓝屏，三个设备正常。结论：2 MB 的环兜住了新路径回归的突发 |
| 2026-10-23 | 未生成驱动包 | 主机：`SELFTEST: PASS`（KMD-DIAG-KLOG 加 18 条）；`driver/log.c` 过内核态 `/kernel /W4 /WX`。文件长到 3675250119 字节不轮转的现象只在主机上用纯函数与记号行核对，没上板 |
| 2026-10-23 | 0.0.1023.120 | 通过：开机后 1208 秒 `I log: rotated at 68812688 bytes (limit 67108864)`；10 分钟压力 `stress done … runs 95 fails 0`，期间 `log: rotated at 67226285 bytes`（第 490 秒）与 `67227274 bytes`（第 589 秒），文件 43457649 字节，`.log.1` 的修改时间在压力期间；压力期间每次轮转仅超过阈值约 118 KB |
| 2026-11-07 | 未生成驱动包 | 主机：`compile-kernel-one` 编 `driver/log.c` 0 警告；`doc-lint` 0 error。读环改为锁下只写 64 KiB 非分页暂存区、放锁后再写调用者的缓冲（诊断 Escape 的 `GET_LOG` 缓冲可分页，旧代码在 IRQL 2 上写它蓝屏 `0xD1`）。未上板 |
| 2026-11-07 | 30.0.1107.1908 | 通过：`gpudiag log -All` 读完整个日志环三遍（每遍约 17,600 行、2.17 MB），`gpudiag engine info` 五遍，退出码都是 0，不蓝屏；打开硬件调度后 `gpudiag engine fault 1` 不蓝屏。HDMI 输入回接后给接收控制器上电的一项没有做，随 HDMI 输入复测 |
| 2026-11-08 | 30.0.1108.1958 | 通过：第二个输出口的线接到本板 `HDMI IN` 后，接收控制器 `power on`、`5v`、写 EDID、`hpd on`，再 `hpd off`、`hpd on` 一轮，两轮相同，不蓝屏；接回 Pixio 后 `kmtsmoke -LongMs 3000` `RESULT PASS` |
| 2026-12-04 | 未生成驱动包 | 主机：`hosttest_core` 的 KMD-DIAG-KLOG 加 34 条（logring 用例由 48 条增至 82 条；上限与份数的上下限、改名计划的步数与来源代与目标代），`SELFTEST-CORE: PASS`；`driver/log.c` 过内核态 `/kernel /W4 /WX` 与正式构建 0 警告。轮转改为按注册表给的上限与份数保留多代，未上板 |
| 2026-12-26 | 未生成驱动包 | 主机：按提交、围栏、中断频率出现的 15 处 `D` 行限频（`GpuLogSampled`）。`compile-kernel-one` 编改动的 7 个 `.c` 四档（缺省、`RKG_DDI_LEVEL=30`、`=32`、`=30` 加 `RKG_MCDM=1`）与 `driver/*.c` 全部 112 个都是 `RESULT: OK`；`/analyze` 各文件的告警条数与改前相同；`test\run-kshim.ps1 -Only test_kmd_mem,test_kmd_sched,test_kmd_diag,test_kmd_video` `SELFTEST-KSHIM: PASS (1825 ok, 0 warnings)`。新切片 `KMD-DIAG-KLOG:volume` 用文明 6 第二局的日志模拟回放：旧驱动的行判 7 项 FAIL、按限频口径模拟的新驱动行全部 PASS。未上板 |
