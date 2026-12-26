# 视频页错误的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-MMU-PF` | 故障解码（页错误读、页错误写、总线读错误、两者同时、没有中断各一例）；动作 `RkgVidPfAction`（有作业、没有作业、复位期间）；归属的引擎与节点序（引擎 1 → 节点 2）；VSI 故障解码（`0x384` 为 0、1、`0xFFFFFFFF`）；单调性（肇事栅栏号低于最后上报值）；范围判断（预留区内、`0xFFE00000` 以上、4 GiB 以上、没有预留区、影子槽号）；VSI 读回诊断的解码与判定（PTA、目录项、页表项、GPU 叶描述符、四个失败层） | 55 条，`pwsh -NoProfile -File test\run-core.ps1` |

用例按下列输入：

| 用例 | 输入 | 期望 |
|---|---|---|
| 页错误，读 | `INT_STATUS` = 1、`STATUS` = `0x0000001A`、地址 `0x004BF000` | `Kind` = 1、`Write` = 0、`Iova` = `0x004BF000` |
| 页错误，写 | 同上，`STATUS` 的 bit5 置起 | `Kind` = 1、`Write` = 1 |
| 总线读错误 | `INT_STATUS` = 2 | `Kind` = 2、`Write` = 0 |
| 两者同时 | `INT_STATUS` = 3 | `Kind` = 3 |
| 没有中断 | `INT_STATUS` = 0 | `Kind` = 0，`RKG_VID_PFA_IGNORE` |
| 有作业、空闲 | `WaitEnd` = 0、`HaveJob` = 1、`Resetting` = 0 | `RKG_VID_PFA_REPORT` |
| 没有作业 | `WaitEnd` = 0、`HaveJob` = 0、`Resetting` = 0 | `RKG_VID_PFA_LOG` |
| 复位期间 | `WaitEnd` = 0、`Resetting` = 1 | `RKG_VID_PFA_COUNT`（只计数） |
| 单调性 | 最后上报值 100，肇事栅栏号 42 | 上报的 `FaultedFenceId` 为 100，写一行 `W` |
| 越界：预留区 | 地址 `0x00800000`、预留区 `[0x200000, 0x10200000)` | 日志写"本应没有映射"，仍上报 |
| 在范围内 | 地址 `0x00100000`、同一预留区 | 本应有映射：日志写"影子页表没有同步"，仍上报 |
| 越界：上限以上 | 地址 `0xFFF00000` | 日志写"本应没有映射"，仍上报 |
| 1 GiB 处 | 地址 `0x3FFF0000`、没有预留区 | 在范围内（最上面 2 MiB 从 `0xFFE00000` 起，不是从 1 GiB 起） |
| 超过 4 GiB | 地址 `0x100000000` | 本应没有映射（一张目录只覆盖 4 GiB） |
| VSI 没有中断 | `0x384` = 0、`0x380` = 0 | `Kind` = 0，`RKG_VID_PFA_IGNORE` |
| VSI 一个状态位 | `0x384` = 1、`0x380` = `0x10200000` | `Kind` = 1、`Iova` = `0x10200000`、`Clear` = 0 |
| VSI 三个状态位 | `0x384` = `0xFFFFFFFF` | `Kind` = 7（低 3 位，其余忽略） |
| AV1 的归属 | 引擎 1、有作业、没有复位 | 节点 2、`RKG_VID_PFA_REPORT` |
| AV1 复位期间 | 引擎 1、有作业、`Resetting` = 1 | 节点 2、`RKG_VID_PFA_COUNT` |
| VSI 读回诊断 | PTA 项 `0x0E8CD000`、目录项 `0x0E8CD001`、页表项 `0x52641015`、GPU 叶 `0x60000152641F47`、地址 `0x10200000` | 目录 64、页表项 512、PA `0x1_5264_1000`、两边相同、判 `agree` |

- 开发板实测的起点作为输入：两组 `STATUS` 空闲时为 `0x00000018`（bit3 与 bit4，分页未打开、没有未处理的页错误），因此 `Kind` 为 0；打开分页之后 `STATUS` 的 bit0 置起，页错误时 bit1 置起，写访问另置 bit5（`0x3A`）。
- 故障地址 `0x004BF000` 落在预留区 `[0x200000, 0x10200000)` 之内，因此它只用于解码与槽号（目录项 1、页表项 `0x0BF`），不用于"本应有映射"那一例；后者用预留区之下的 `0x00100000`。
- 地址 `0x004BF000` 取自[影子页表的测试](../shadow-tables/testing.md)与[瑞芯微 IOMMU 第 2 版的测试](../../iommu/rk-iommu/testing.md)的同一组开发板实测地址。

## 开发板测试

本模块的页错误现场由 `vdecprobe -fault` 的 `fault_badaddr` 制造：把输出地址指向映射范围内一段 `0xE02 PT_WALK` 核实没有映射的地址，期望它被**安全地拒掉**——单元读到那一页出页错误，或者驱动在提交入口就拒收（原因码 12，`RKG_VID_REJ_IOVA_MAP`，单元根本没有读那一页），两者之一即可（当前驱动走后者，真实页错误在 VDPU381 上已不再从用户态可达）。`-fault` 不在缺省组里，只在显式给出时执行；它另有 `fault_badaddr_again`（同一原因再来一次）与
`fault_hwtimeout`（reg32 写 1：驱动把低于软件预算的 reg032 抬到 1.0 s 下限，期望作业判 `done`、不复位，不是"接受拒收"）。缺省组里 `-reject` 与 `-empty` 的写表要么被校验拒绝、要么不访问任何缓冲，不会产生页错误；`-pcm` 与 `-h264` 的作业会访问码流、表面、私有表与行缓冲，不用于"没有页错误"的核对。因此第 1～3 条只核对 `-reject` 与 `-empty`：

1. 前提是节点 1 已存在、`VideoEnable` = 1。`vdecprobe -reject` 与 `vdecprobe -empty` 两组都运行完之后核对：内核日志没有 `page fault` 行，`VidPfReported` 为 0。
2. `IrqMmuCount` 两组三项全为 0：`-reject` 与 `-empty` 这两组用例的作业不访问缓冲，IOMMU 没有故障中断。
3. 进程正常退出，没有蓝屏。

第 4～8 条按 `vdecprobe -fault` 的两个坏地址用例执行（每一笔期望页错误或提交侧拒收）：

4. `vdecprobe-arm64.exe -fault` 的 `fault_badaddr` PASS：输出地址取 `INFO` 写出的、`0xE02` 核实没有映射的地址，其余各块都已驻留并由 `0xE02` 核实有映射（`every block is resident …` 一行）；这一笔被安全地拒掉（单元页错误，或提交入口拒收），进程正常；随后探针解一帧 176×144 I_PCM 并判通过（有页错误的那一路先等驱动写完复位完成行，再重建设备与上下文）。
5. 内核日志有下面两种之一：一行页错误——组号、故障地址、读或写、进程号、上下文指针、提交栅栏号，故障地址与 `INFO` 的 `bad address` 相同、访问是写（输出表面）；或者一行提交侧拒绝——`W vdec: submit <n> refused: … entry <n> reg 0x… iova 0x… has no mapping in the process's … page table`，`iova` 是同一个地址（原因码 12）。
6. 页错误那一路：日志有一行上报完成，`NodeOrdinal` 为 1，没有蓝屏码；随后 `W vdec: engine reset (page fault): 7 step(s), …; before: iommu status …` 的 `STATUS` 有 bit1（页错误），`I vdec: engine reset (page fault) done: … hard N …; after: iommu status …` 的两组 `STATUS` 没有 bit1 与 bit2：硬复位把 IOMMU 从页错误状态带了回来。提交侧拒收那一路：没有页错误行、没有上报、没有复位，单元与 IOMMU 状态不变，只有拒绝计数加 1。
7. 之后 `vdecprobe-arm64.exe -pcm` 仍通过：视频引擎已被复位并恢复可用；`kmtsmoke-arm64.exe` 与 `d3d11probe` 通过，3D 不受影响。
8. `fault_badaddr_again` PASS：第二次仍用 `0xE02` 核实没有映射的地址（`vdec: page fault group … pid …` 行已由该用例找到）。去重标志 `IrqMmuShown` 是设备（适配器）级的，设备重建不清除；第二个用例不再写 `first time` 行、只加计数。整轮日志里同一 (组号, 读或写) 只有一行——`video: group … page fault read … first time, later ones are only counted` 在同一组号下只出现一次，两组各写一行不算重复，`IrqMmuCount` 增加。两次都在提交入口被拒收时整轮没有任何页错误中断行，这一项改为写一行 `INFO`（"both frames were refused at the submit check"）后判通过；拒绝行本身被日志环冲掉时记 `SKIP`，不判失败。

`fault_hwtimeout`（reg32 写 1）不在上面 4～8 条里：它的期望是作业判 `done`、单元不复位。驱动在提交入口把低于每作业预算（软件预算 1.2 s）的 reg032 抬到下限 1.0 s（`RKG_VID_JOB_TMO_FLOOR_US`，编译期断言 Floor < 预算 < TDR 假设 2 s；`I vdec: … job N reg032 (the core's own hardware timeout threshold) caller 0x00000001 / used 0x…, floor 0x…: raised to the floor …`），所以这一格在用户态已经不能把作业掐断；探针判 `done` 之后重建设备与上下文，再解一帧 176×144 I_PCM 判通过，驱动日志里没有 `engine reset` 行。若作业反而判 `fail`/`timeout`，说明下限没有生效，这一项判 FAIL。

第 9～11 条按 `vdecprobe -av1fault` 执行（节点 2，AV1）：

9. `av1_fault_badaddr` PASS（VSI 报故障时）：内核日志有 `E vdec: job N AV1 page fault: vsi status 0x… addr 0x…, pid … ctx … fence N, reported after the completion`、`E vdec: job N AV1 page fault walk: …`（PTA、目录项、页表项、GPU 叶描述符与层判定）、`W vdec: engine 1 (node 2): engine reset (page fault): 4 step(s) …` 与 `I vdec: engine 1 (node 2): engine reset (page fault) done: … node 2 resumes`；上报的 `NodeOrdinal` 为 2，`FaultedProcessHandle` 是肇事进程；之后重建设备再解一帧 AV1 通过。开发板实测，没有映射的地址经 VSI 的 AHB 异常应答回到解码器，单元报 swreg1 = `0x00002109`（bit13 总线错误），VSI 的 `0x384` 为 0，没有页错误行；驱动按失败判、复位 AV1，不向系统上报页错误，探针按总线错误判这一项通过。
10. `av1_fault_hwtimeout` PASS：日志有 `E vdec: job N failed (timeout): … swreg1 = 0x…` 与 `engine reset (decoder error)`，复位之后一帧通过。
11. 同一轮里节点 1 与节点 2 的故障互不影响：AV1 的页错误与复位期间 `vdecprobe -h264` 或 `-pcm` 的作业仍然正常完成，日志没有节点 1 的 `engine reset` 行。

第 11 条由切片 `VID-MMU-PF:node-isolation`（同目录 `board-checks.psd1`）判：从缺省状态运行，不写开关、不重启 GPU 设备，离屏、不需要有人在场。

- 前提：GPU 设备正常，`VideoEnable` 与 `VideoAv1` 为缺省（没写或 1）。两个节点序取自 `gpudiag state` 的 `video_jobs_inflight`（`vdec0` 与 `av1` 两项），取不到时判 INVALID。
- 两个节点同时有作业：后台一步一轮接一轮运行 `vdecprobe -h264 -frame-gap 200`（内置四段 H.264 向量共 13 帧、逐帧比 CRC32，一轮约 3 秒）；前台一步等后台开始、再等 2 秒，运行 `vdecprobe -av1fault`，结束时写一个标记文件，后台看到标记后跑完当前一轮停下。
- 节点 2 一侧：`-av1fault` 通过；前台这段内核日志有落在 AV1 节点的复位完成行（`…, node <AV1 的节点序> resumes`）；`video_jobs_av1` 的 `reset` 增加，`fail` 与 `timeout` 之和增加。
- 节点 1 一侧：每一轮 `-h264` 都 `RESULT … fail=0`、退出码 0；后台整段的内核日志里没有落在解码节点的复位完成行与 `vdec: page fault group` 行；`video_jobs` 的 `fail` 与 `timeout` 不变，`done` 增加。
- 并发成立：后台窗口的开始早于 `-av1fault` 的开始、结束晚于它的结束，并且是因为看到标记而停下（不是 150 秒的上限）。

没有可见画面：`vdecprobe` 不开窗口。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.148 | 通过（补第 2 条与第 6 条）：`-reject -empty` 之后的下电行两组 `page 0 write 0 bus 0`、`irq isr 0`；上报的 `NodeOrdinal` 固定为 1（视频节点），按设计判读通过。第 1、3～5、7、8 条在 30.0.1109.1258 的 `-fault` 一组（`fault_badaddr`、`fault_badaddr_again`）上已通过 |
| 2026-12-11 | 30.26.1211.100 | 第 9、10 条通过（视频回归切片 `VID-TEST-APPS:regress` 的故障一步，缺省开关）：`vdecprobe -av1fault` `RESULT pass=8 fail=0 exit=0`，`av1_fault_badaddr`、`av1_fault_hwtimeout` 都 `PASS`；同一步 `vdecprobe -fault` `RESULT pass=9 fail=0 exit=0`（含 `fault_badaddr_again`）。第 11 条要两个节点同时有作业，这一步按顺序运行，没有判 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-MMU-PF:node-isolation`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vid_reset.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `node-isolation` | 切片 | `VID-MMU-PF:node-isolation` | — |

- `code` 写[README.md](README.md)"代码位置"表里现场、上报与复位所在的 `driver/vid_reset.c`：页错误现场行、读回诊断行与上报都在这里（DPC 里的故障判定在 `driver/vdec.c`）。这个文件同时是[超时与单引擎复位](../../engine/engine-reset/README.md)（`VID-ENG-RST`）的主体，那边的改动同样让本模块的读数变旧。故障解码与归属的纯函数在 `driver/video_rst_calc.h`、`driver/video_life_calc.h`（经各视频模块共用的 `driver/video_calc.h` 包含），待处理位的传递在 `driver/video_hw.c`，影子页表在 `driver/vmmu.c`（归[影子页表](../shadow-tables/README.md)），都不写进来。
- `unit` 运行整份核心主机自测，"单元测试"一节的 `VID-MMU-PF` 是其中一节；别的节失败时这一项同样不通过。
- `node-isolation` 判"开发板测试"一节的第 11 条，读法见该节。第 1～10 条在判据文件里没有切片，本表不判（第 9、10 条由视频回归切片 `VID-TEST-APPS:regress` 的故障一步运行）。
