# 解码探针的设计

本文件写 vdecprobe 的判据从哪里来、提交怎样走到节点 1、真实码流一帧的分配、驻留与等待、失败之后怎样等复位与重建设备、命令缓冲为什么是一块 64 KiB 的分配、`-dump` 为什么用固定假地址，以及这些选择的理由。每个 `TEST` 名的含义与期望见 [testing.md](testing.md)。

## 概述

vdecprobe 做两件事：把一张寄存器写表交到节点 1，然后判断这一次提交发生了什么。前半段与 3D 探针相同（`D3DKMT` 的选适配器、建设备、建上下文、提交），后半段不同：视频上下文的提交无论被接受还是被拒都返回 `STATUS_SUCCESS`，可观察的结果只剩驱动日志、作业计数与读回的内容。因此拒绝与空包两组的判据是"返回码 + 驱动日志 + 作业计数"三条一起看，真实码流两组的判据另加读回的输出与护栏页。

| 组 | 写表与码流 | 提交入口走哪一档 | 判据 |
|---|---|---|---|
| `-reject` | 每条拒绝规则一张，只违反一条规则 | 校验不通过 → 入队为"只报完成"的作业（`NOEXEC` + `REJECT`） | 提交返回 `STATUS_SUCCESS`，日志写出该条原因 |
| `-empty` | 一张 `Count` = 0 的空表、一张只写 `0x028` 的表、又一张同样的表 | 空表：命令缓冲 0 字节 → 到不了驱动；只写内核自管寄存器的表：校验拒绝 → `NOEXEC` + `REJECT` | 0 字节的提交返回 `STATUS_SUCCESS` 且不下发；被拒的表写出原因、`Reject` 计数加一；三张表之后单元仍在（没有停在"等复位"） |
| `-pcm` | 内置生成的 I_PCM 关键帧与全跳过 P 帧，两种尺寸 | 合法写表 → 作业真的启动 | 每帧五条（见"真实码流的五条判据"） |
| `-h264` | 内置的 Media Foundation 四段向量 | 合法写表 → 作业真的启动 | 每帧五条，输出按 CRC32 比 |
| `-h264conf` | 一致性集里 `HPCAMOLQ_BRCM_B`、`HPCVMOLQ_BRCM_B`（单色 CIF 100 帧）与 `FREH10-1`、`FREH10-2`（10 位 4:2:0 1920×1088）；码流不内置，由 `-h264conf <目录>` 给出，目录下按段名分子目录（也认平铺的那一份）。单色的表面仍是 4:2:0 的布局，单元按 YUV400 只写亮度；10 位的表面按 RK 紧凑 10 位核行距（4 个样本占 5 字节，与 MPP 的 `MPP_FMT_YUV420SP_10BIT` 同一口径） | 合法写表 → 作业真的启动 | 每段一行，见下 |
| `-vp9` | 内置的 libvpx 一致性码流三段（profile 0 两段、profile 2 一段），按超帧拆成单帧，一帧一交 | 合法写表 → 作业真的启动 | 每帧五条；显示帧比 CRC32（10 位先拆成 P010 再算），隐藏帧不比输出，`show_existing_frame` 的帧不提交、按所指表面的 CRC 判 |
| `-hevc` | 本机两家硬件 HEVC 编码器出的三段向量（Main 320×240、Main 1280×720、Main10 320×240），一帧一交 | 合法写表 → 作业真的启动 | 每帧五条，输出按 CRC32 比（10 位先拆成 P010 再算） |
| `-fault` | 176×144 I_PCM 关键帧，输出地址改成 `0xE02` 核实没有映射的地址；或 reg32 写 1 | 页错误或硬件超时 | 页错误行、同一原因只有一行、判定名，之后重建设备与上下文再解一帧 |
| `-etwfault` | 176×144 I_PCM 的亮度基底指到一页驻留、下一页没有映射的地址（ColmvGpu 不变）；或 main 段第 0 帧（320×240 单片 IDR）的 slice header 首字节改成 `slice_type` 10 | 合法写表 → 作业真的启动，越页写穿 → 真实 IOMMU 写页错；或单元看门狗 1.0 s | 页错误行（写、地址在越页区间）、`failed (timeout)` 行与 `0x380` 的 bit5、`0xE08` 的 fail 增量、复位原因（page fault / decoder error），之后重建设备与上下文再解一帧；见"`-etwfault`"一节 |
| `-enginetdr` | 1920×1080 I_PCM 关键帧，同一份写表不等完成连续提交 32 次，再请系统模拟一次节点 1 的引擎超时 | 合法写表 → 作业真的启动；系统经 `DxgkDdiResetEngine` 复位节点 1 | 驱动的 `ResetEngine` 结论行出现、中止栅栏号不小于复位之前的最后完成值，之后重建设备与上下文再解一帧；见"`-enginetdr`"一节 |
| `-rga3` | "RGA3" 节点单元 7 的最小拷贝写表：copy 一张 128×64 RGBA8888，dual 两个上下文各 8 张 1280×720 | 合法写表 → 作业真的启动（单元 7 的上下文，从模式） | 读回目的块逐字节比对（失败按四类分类）；dual 另判 `0xE08` 第 9 版 `Rg1Start` 与 `RgMcPairStart` 的增量；见"`-rga3`"一节 |
| `-rga3reject` | 单元 7 校验的五张坏表（以 `-rga3` 的好表为底，每张只改一处），每张之后同一上下文一张好表 | 校验不通过 → 作业不启动（返回码 `STATUS_SUCCESS`、完成栅栏仍然推进） | 每张坏表判目的块没有写出且 `0xE08` 第 9 版两核 `Reject` 的合计增量加一，随后的好表仍逐字节相同；见"`-rga3`"一节 |
| `-rga3fault` | 一张肇事表：写出地址 `0x1B0` 指到 `0xE02` 核实没有映射的一段 GPU 虚拟地址；两核都在时第二轮再加一次 | 合法写表 → 作业启动，写端页错误 → 按引擎立即复位 | 肇事核 `Fault` 与 `Reset` 各加 1、另一核 `Fail`、`Fault`、`Reset` 不变，重建后的拷贝仍 `PASS`；第二轮判两核各故障一次；见"`-rga3`"一节 |
| `-iep2` | "IEP2" 节点单元 8 的最小去隔行作业：i1o1t 均匀灰一张、bypass 图样一张、result 连发三个、edge 一块无余量的输入 | 合法写表 → 作业真的启动（单元 8 的上下文） | 顶场与输入逐字节相同；每个作业经 Escape `0xE0C` 取回结果项（判定完成、`ReadOk` 1、`INT_STS` 的 bit0 为 1）；edge 只记结果；见"`-iep2`"一节 |
| `-iep2reject` | 单元 8 校验的四张坏表（以 `-iep2` 的好表为底，每张只改一处），每张之后同一上下文一张好表 | 校验不通过 → 作业不启动（返回码 `STATUS_SUCCESS`、完成栅栏仍然推进） | 每张坏表判顶场没有写出且 `0xE08` 第 10 版的 `IepReject` 加一，随后的好表仍逐字节相同；见"`-iep2`"一节 |
| `-iep2fault` | 一张肇事表：顶场输出地址 `0x0B0` 指到 `0xE02` 核实没有映射的一段 GPU 虚拟地址 | 合法写表 → 作业启动，写端页错误 → 等硬件超时收尾之后复位 | `IepFault` 与 `IepReset` 各加 1，重建后的 I1O1T 作业仍 `PASS`；见"`-iep2`"一节 |

不带开关时执行 `-reject`、`-empty`、`-pcm`、`-h264`、`-vp9` 与 `-hevc` 六组；`-fault` 只在显式给出时执行。`-etwfault` 只在显式给出时执行，单独运行（与 `-fault` 互斥，同时给出别的组或只对别的组有效的选项时以用法错误退出，退出码 64）。`-enginetdr` 只在显式给出时执行，并且单独运行（同时给出别的组时以用法错误退出）。`-pcm` 与 `-h264` 可加 `-frame-gap <毫秒>`，在每两帧之间等待，见"逐帧间隔"一节。`-rga3`、`-rga3reject` 与 `-rga3fault` 三个组单独给出时运行（各自自带适配器、设备与单元 7 的上下文，不走节点 1 的前提），不进缺省组，三个开关彼此也互斥。`-iep2`、`-iep2reject` 与 `-iep2fault` 同样自带适配器、设备与单元 8 的上下文，与其它组互斥，但这三个开关可以同时给出（每个组各开一份适配器）。

## 判据为什么看驱动日志与作业计数

节点 1 的拒绝回 `STATUS_SUCCESS`：系统按提交栅栏号等完成通知，提交入口返回错误又跳过这个栅栏号会让该进程的等待永不结束。返回码因此分不开拒绝与接受，区别只有三处，都在驱动侧：

- 日志：`vdec: submit %u refused: ...`（每类原因一行）。
- 作业计数：Escape 0xE08 读出 `Submit`（进入提交的次数）、`Reject`（校验拒绝的合计）、`Fail`、`Timeout` 与最近一次的 `Last`（`0x380` 的读数），公开级、只读。
- 作业队列：用户态看不到。

本程序取前两条。日志给出原因，计数给出"这次提交到了驱动"的证据：原因行每个进程每类只写第一次（同一进程内重复命中只加计数，另一个进程第一次命中时按原样再写一行）。`VidReject` 在驱动提交入口内同步加一，但系统调用这个入口可能晚于 `D3DKMTSubmitCommand` 返回，因此先等本次提交的监视栅栏，再读计数，见"计数在提交返回之后才动"。

## 四条接口事实

判据按下列四条事实写（与驱动代码一致；改判据前先核对这一节）：

1. 命令缓冲决定提交走哪一档。为 0 字节时提交到不了驱动：`D3DKMTSubmitCommand` 返回 0，驱动日志没有 `vdec: submit`，`video_jobs` 的 `submit` 保持 0，`dxgkrnl` 受理但不下发 `[推断]`；驱动里"`DmaBufferSize` 为 0 且 `Count` 为 0 走 `NOEXEC`"那一档因此从用户态测不到，它只在系统自己送来的空包（上下文切换）上出现。命令缓冲非 0 且写表 `Count` 为 0 时，空提交分支不成立，写表校验的第 2 步按原因码 4 拒绝，原因行为 `count 0: the write table is empty but the command buffer is not`（[写表校验](../../engine/validation/reference.md)的原因码表）。本程序不提交这种表。
2. 只写内核自管寄存器的写表被校验拒绝（原因码 7），走 `NOEXEC`（带 `REJECT` 标记），也回 `STATUS_SUCCESS`。
3. "之后还能再走一次"看日志：复位成功是 `vdec: engine reset (...) done: ... node 1 resumes`；出现 `the queue is not clear`、`engine reset (...) failed` 或 `job %u ... not started: waiting for the engine reset` 说明单元没恢复，该用例判失败，不重试。
4. 写表校验之前另有三条分支：私有数据读不出来且命令缓冲为 0 字节时走空提交（按序当场完成、不写原因）；私有数据读不出来而命令缓冲非 0 时按原因码 0 拒绝；私有数据可读、命令缓冲为 0 字节且 `Count` 为 0 时也走空提交。拒绝的写表每张 `Count` 不为 0（`reject_kernel` 用 `0x028`，其余按各自规则选寄存器）：`Count` 为 0 的表在第 2 步就按原因码 4 拒绝，走不到每张表要验证的那一步。

## 提交怎样走到节点 1

`D3DKMTSubmitCommand` 进 `DxgkDdiSubmitCommandVirtual`，也就是 `driver/ddi_submit.c` 的 `RkgDxgkSubmitCommandVirtual`。视频上下文由上下文对象的 `Video` 字段识别，提交在分页分支与"普通上下文"分支之前分流到 `driver/vdec.c` 的 `RkgVidSubmit`。

`D3DKMT_SUBMITCOMMAND.CommandLength` 就是内核看到的 `DXGKARG_SUBMITCOMMANDVIRTUAL.DmaBufferSize`。系统的提交入口要求一块命令缓冲，本程序因此建一块 64 KiB 的分配（与建上下文时驱动报告的 `DmaBufferSize` 相同）：

1. `D3DKMTCreatePagingQueue` 建一个分页队列，映射与驻留都排在它上面。
2. `D3DKMTCreateAllocation2` 建一块 64 KiB 的分配，私有数据是 `RKG_ALLOC_PRIV2`（`Size` = 64 KiB）。
3. `D3DKMTMapGpuVirtualAddress` 把它映射到一个自动分配的 GPU 虚拟地址。它回 `STATUS_PENDING`（`0x103`）时映射并没有失败：与 `pfnMapGpuVirtualAddressCb` 的 `E_PENDING` 同一档，调用成功但操作尚未完成，调用方要等返回的 `PagingFenceValue` 在设备的分页栅栏上到点，之后才能访问这块分配 `[参考: ext-src/ms-learn-pfnmapgpuvirtualaddress/nc-d3dumddi-pfnd3dddi_mapgpuvirtualaddresscb.md:65]`。`PagingFenceValue` 是视频内存管理器在映射于 GPU 上完成时送出的栅栏值；到点之前访问这段地址会出不可恢复的错误 `[参考: ext-src/ms-learn-d3dddi-mapgpuvirtualaddress/ns-d3dukmdt-d3dddi_mapgpuvirtualaddress.md:107]`。本程序因此在提交任何写表之前用 `D3DKMTWaitForSynchronizationObjectFromCpu` 等设备分页栅栏到点：等待对象是建分页队列时返回的 monitored fence（`hSyncObject`），栅栏值是这次映射返回的 `PagingFenceValue` `[SDK: shared/d3dkmthk.h:5116]`、`[SDK: shared/d3dkmthk.h:5017]`。
4. `D3DKMTLock2` 锁住它，把 64 KiB 清零。这块分配不驻留：视频单元不读它，系统的提交入口只要它的 GPU 虚拟地址。`Lock2` 给出的 CPU 映射不代表驻留，单元要读写的分配必须另外驻留，见"驻留与页表核对"。

每次提交把地址填进 `Commands`、长度填进 `CommandLength`。视频单元不读这块缓冲，内容不要紧；写表仍放在 `pPrivateDriverData`，长度是建上下文时由驱动报告的 `DmaBufferPrivateDataSize`（`sizeof(RKG_VID_SUB_PRIV)` = 3088 字节）。

0 字节命令缓冲在开发板上提交不到驱动：`CommandLength` 填 0 时 `D3DKMTSubmitCommand` 返回 0，驱动日志却没有 `vdec: submit`，`gpudiag state` 的 `video_jobs` 里 `submit` 保持 0。`dxgkrnl` 受理后没有下发 `[推断]`。这条推断的范围只有：这块板、这个 `dxgkrnl` 版本、视频上下文上，`CommandLength` 为 0 的提交没有调用驱动；没有证明 `dxgkrnl` 在哪一层丢掉它，也没有证明别的上下文类型或别的系统版本同样如此。因此返回 0 不能当作驱动收到了提交；`-empty` 的第一项用 `Submit` 计数核对这条结论，计数一动就说明结论变了。`dxgkrnl` 拒绝时 `D3DKMTSubmitCommand` 返回非 0，该步的 `TEST` 按提交返回码判 FAIL，说明行写返回码（`submit returned 0x...`），`INFO` 行写私有数据长度与请求的命令长度。判据不把这类失败解释成"驱动拒绝了写表"：驱动这一层根本没有收到这次提交。

`D3DKMT_SUBMITCOMMAND` 没有 `SubmissionFenceId` 字段：栅栏号由 `dxgkrnl` 分配，只出现在日志里。本程序不猜这个号，按日志原文匹配（原因行与空提交行都不需要栅栏号就能核对）。判据另用探针自己创建、信号与等待的监视栅栏值；这个值属于同步对象，不是驱动日志里的 `SubmissionFenceId`。

## 映射返回 `STATUS_PENDING` 时

开发板实测 `D3DKMTMapGpuVirtualAddress(16 pages)` 回 `nt=0x00000103`、`va=0x10000`。`0x103` 是 `STATUS_PENDING`，不是失败：映射已经排进分页队列，地址也已经给出，但要等 `PagingFenceValue` 在设备的分页栅栏上到点才能用这段地址。真实码流的每一块分配都在建视频上下文之后映射，等待方法相同，`INFO` 行写 `is queued`、nt、va、页数与 `paging_fence`。

| 映射返回 | 判据 |
|---|---|
| `STATUS_SUCCESS`，`VirtualAddress` 非 0 | 按成功处理，不单独打印映射行；`PagingFenceValue` 为 0 时映射已完成，不等待；非 0 时等栅栏 |
| `STATUS_PENDING`（`0x103`），`VirtualAddress` 非 0 | 按成功处理，记一行 `INFO`；等栅栏 |
| 其他 nt，或 `VirtualAddress` 为 0 | 该块建失败，`INFO` 写出该 nt、va、请求的下界与上界 |

等待用 `D3DKMTWaitForSynchronizationObjectFromCpu`：`hDevice` 是本进程的设备，`ObjectCount` 为 1，对象是分页队列的 `hSyncObject`，值是映射返回的 `PagingFenceValue`，`hAsyncEvent` 给一个事件，`Flags.WaitAny` 为 0（只有一个对象）`[SDK: shared/d3dukmdt.h:2002]`、`[SDK: shared/d3dkmthk.h:5017-5032]`。等待上限 `VP_PAGING_MS`（5 秒）。调用回非 0 时写返回的 nt；事件超时也判失败，`INFO` 写栅栏值与 CPU 读到的当前值。超时那次内核的异步等待还挂着事件，不关闭它（与 `tools/kmtsmoke.c` 的 `WaitFence` 相同）。`PagingFenceValue` 为 0 表示映射已经完成，此时不调用等待 `[参考: ext-src/ms-learn-d3dddi-mapgpuvirtualaddress/ns-d3dukmdt-d3dddi_mapgpuvirtualaddress.md:108]`。

## 为什么建分配、分页队列与监视栅栏

3D 探针提交之后要建 monitored fence 再 `SignalSynchronizationObjectFromGpu`，用栅栏值判"作业完成的顺序"。本程序的拒绝、空包与真实码流都使用同一类同步对象，但建立时机不同：

- `-reject` 与 `-empty` 先建设备、上下文、一块 64 KiB 的命令缓冲分配与一个分页队列；分页队列的栅栏只用于等映射完成。每个命令缓冲非空且返回成功的提交都临时创建一个初值为 0 的监视栅栏，在同一视频上下文排入值 1 的 GPU 信号，等 CPU 读到 1 后再读日志与 `0xE08`，随后销毁同步对象。每个非空提交都等，包括不靠计数判定的提交：下一笔提交读基线之前，前一笔必须已经完成，否则一次差值可能混入两笔拒绝。0 字节提交是"系统不应下发"的负例，没有驱动作业可等，不建这个栅栏，仍轮询计数到 `-Timeout`。
- `-pcm` 与 `-h264` 的作业真的执行。除命令缓冲外，每一组在建视频上下文之后另建码流、私有表、行缓冲各一块，每个输出表面一块（亮度数据之后是 colmv）；每块数据区之后多一页填 `0xA5` 作护栏，作业读越界时这一页会变。每块映射之后驻留并核对页表，见"驻留与页表核对"。每组另建一条监视栅栏，每帧提交之后信号到下一个值，再用 `D3DKMTWaitForSynchronizationObjectFromCpu` 等 CPU 读到该值（5 秒）：这就是"作业完成"的唯一依据，随后才读 `0xE08` 与读回输出。不能用固定睡眠读回：完成时刻与硬件行缓冲的写入没有可用的上界。

写表仍在私有数据里，不占 GPU 虚拟地址；命令缓冲只为系统的提交入口。

## 驻留与页表核对

视频单元要读写的每一块（码流、私有表、行缓冲、每个表面）按下列顺序建立：

1. `D3DKMTCreateAllocation2` 建分配（数据区加一页护栏）。
2. `D3DKMTMapGpuVirtualAddress` 在 `[MinAddress, 0xFFE00000)` 里映射，等映射返回的 `PagingFenceValue`。
3. `D3DKMTMakeResident` 让这块驻留，等它返回的 `PagingFenceValue`。返回 0 与 `STATUS_PENDING` 都是成功；失败时 `INFO` 写 nt、已驻留的个数与 `NumBytesToTrim` `[SDK: shared/d3dukmdt.h:1475-1489]`。
4. 用 `0xE02 PT_WALK` 读这一块第一页与护栏页的页表项，两页的叶描述符都有效（`flags` 的 bit6，`RKGPU_PT_WALK_F_MAPPED`）才继续；任一页无效时 `INFO` 写两页的地址、`flags` 与级数，这一块建失败。
5. `D3DKMTLock2` 锁住，护栏页填 `0xA5`。

- 第 3 步不能省。映射只让视频内存管理器记下这段地址，分配驻留之前它不写页表项；GPU 访问一段没有驻留的分配是非法访问，系统把肇事的设备置为出错 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/access-to-non-resident-allocation.md:10、:18-22]`。驻留由用户态显式请求，系统保证设备驻留清单上的分配在该设备的上下文执行之前驻留 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/residency-overview.md:19-21]`。
- 开发板实测：只映射、锁住而不驻留时，第一个作业在码流块的第一页 `0x10200000` 上读页错误（`STATUS` = `0x0000004B`），内核日志里没有一条为这段地址写叶级页表项的 `UPDATE_PAGE_TABLE`，进程退出时影子页表一行写 `synced 0 pages`。
- 第 4 步核对的是 GPU 页表，不是视频单元用的影子页表：影子页表从 GPU 页表的叶级更新同步。第 4 步通过而作业仍在这一块的地址上出页错误时，问题在影子页表的同步，判读看内核日志的 `pg upd … lvl 0 … va <块地址>` 行与进程退出时影子页表一行的 `synced N pages`。
- 全部块建成之后 `INFO` 写一行 `every block is resident (D3DKMTMakeResident) and its first and guard page are mapped in the GPU page table (0xE02 PT_WALK)`。

## 真实码流的五条判据

每帧一行 `TEST`，五条都满足才判 PASS：

1. 提交返回 `STATUS_SUCCESS`。
2. 5 秒内等到该帧的监视栅栏值。
3. `0xE08` 的 `Fail`、`Timeout` 不增，`Last` 有 bit2（完成）、没有 bit3、bit4、bit5、bit7（错误位）。
4. 输出与期望相同：`-pcm` 逐字节比打包的 NV12，`-h264` 与 `-vp9` 比逐帧 CRC32（`-vp9` 的显示帧才比；10 位先把紧凑 10 位拆成 P010 的排法再算：紧凑 10 位的样本按低位在前连续排，每个样本 10 位，拆出的 10 位值左移 6 位，排法见 [reference.md](reference.md) 第 5 节）。
5. 护栏页不变。

`FAIL` 行写哪一条不符与读数（对象、字段、取值）：库的拒绝写字段名与取值，提交失败写 nt 与条数，栅栏失败写栅栏值与等待毫秒数，状态失败写 fail、timeout 与 `Last`，输出失败写第一个不同的字节或两个 CRC，护栏失败写块名、序号、字节与 GPU 地址。

每帧的 `INFO` 行写：写表条数与地址条数；码流、私有表、行缓冲、每块表面的 GPU 地址与大小；`fence` 值、等待毫秒数、`fail`/`timeout` 的变化与 `Last` 的读数；计算的 CRC32。日志里有 `vdec: job %u done (...)` 时另写一行 `INFO`，给出括号里的判定名与微秒数（从启动位起算）；完成行末尾带 `, not executed` 时同样写出，状态失败的说明另加一句"驱动没有执行这一帧"。完成行只在前 64 个作业写，因此它不作判据。

`-file` 与 `-md5` 路径不逐帧读内核日志：完成行只为设备启动之后的前 64 个作业写，也不参与判据，而每帧读一次 `0x801 GET_LOG` 是判据不需要的内核往返。这一路径只在栅栏没到、或提交之后的 `0xE08` 与 `0x380` 不符合完成时回读一次日志，驱动写下的失败行、页错误行与复位行照旧由 `VpdAfterDeviceFailure` 打出；读数行因此不带 `(no job done line)`——那一句只在读过本帧的日志、而日志里没有本进程的完成行时写。内置向量组与持续负载组仍逐帧读日志，`log: job done` 一行照旧。

## 每帧的码流

每帧提交的码流只有这一帧的片：解析时按帧界收齐一帧的片之后，`VphPackPicture`（`vdecprobe_h264.h`）把各片从整段码流里取出，每片换成三字节起始码 `00 00 01` 开头、首尾相接，排进这一帧自己的缓冲，片表的位置与长度改为在新缓冲里的值。参数集、AUD 与 SEI 不进这一帧的码流。这与 DXVA 的约定、MPP 送给 VDPU381 的码流相同，见[寄存器库的码流缓冲一节](../../decode-regs/h264/reference.md)。

原因：解码单元从码流起点按起始码自己逐片解析，不读片表的位置。整段码流（含同一段后面各帧的片）提交时，单元总是解出码流开头的关键帧：开发板上 P 帧与 B 帧的输出 CRC32 都与同一段的关键帧相同。寄存器库对这种输入返回 `STREAM_EXTRA`。

码流块的大小仍按整段码流的长度建，不小于任何一帧排好的码流；`-dump` 的假地址因此不随排法改变。

## AV1 码流的主机侧解析

`vdecprobe_av1.h` 把下载的 AV1 向量从 IVF 容器取出、拆成 OBU、读出序列头、帧头的前后半与 tile 组，并备好逐帧核对参照要用的 MD5。这一段不访问设备、不解码，只在 CPU 上读字节；DXVA 结构的填写与参考状态的写回在同一个文件的后半，由 `VpaFrameBuild` 一次完成。OBU 的语法按 AV1 规范 [参考: ext-src/av1-spec/av1-spec.pdf:第 27 页]；IVF 是 libaom 测试码流的容器，AV1 规范不定义它（第 5.2 节只定义低开销格式，`obu_has_size_field` 恒为 1），32 字节文件头与 12 字节帧头按下载件的字段核出 [参考: ext-src/aom-test-data/av1-1-b8-01-size-66x66.ivf:第 1～44 字节]。MD5 按 RFC 1321 自写，参照文件的来源与两种行形见 [参考: ext-src/aom-test-data/SOURCE.txt] 与同目录的 `.md5`、`.ivf.json.md5`。

IVF 文件头 32 字节：标记 `DKIF`、版本、头长、fourcc `AV01`、宽高、帧率两个数、帧数与未用四字节。每帧帧头 12 字节：4 字节小端的载荷长度与 8 字节小端的时间戳，载荷紧随其后。`VpaIvfParseFrames` 先核标记、fourcc 与头长，再按帧头依次给出每帧的字节区间。版本、帧率与未用四字节在容器约定里没有定义取值范围，只作记录、不据此拒绝；头长小于 32 或越出缓冲、帧头或载荷被截断、出参数组容量不足时各写具体原因码。文件头里的帧数与逐帧读出的帧头个数一致，缓冲末尾是否多出字节由调用方决定。

OBU 头一个字节给出禁止位、类型、是否带扩展、是否带长度与保留位；带扩展时再一字节给出 temporal_id 与 spatial_id。长度字段是 leb128，最多 8 字节、值不超过 32 位；不带长度字段时载荷取到缓冲末尾，不按时间分隔符截断（规范第 5.2 节要求低开销格式的 `obu_has_size_field` 恒为 1，下载的十份向量都带长度字段，这条路只在拼出的用例里走）。`VpaObuNext` 逐个拆出类型、扩展、长度与载荷，禁止位为 1 时按规范报错，头里与扩展头里的保留位按规范忽略。时间分隔符、填充、保留类型，以及 temporal_id 或 spatial_id 不为 0 的增强层 OBU 都置跳过标记：本探针只解基础层，这些 OBU 不进帧数据，但仍能继续往后拆。

附录 B 的长度前缀套在时间单元、帧单元与 OBU 三层上，OBU 头里可以不带 `obu_size`：这种写法由 `VpaObuNextLen`（外部 `obu_length`；`Length` 给 0 表示外面不给长度、这时读头里的长度字段）接手，`VpaObuNext` 原样留着给不带外层长度的调用方。给了外部长度时它只核两处写法是否一致（不一致时报 `obu.obu_size` 与流里的两个取值），层（`temporal_id`、`spatial_id`）的取舍留给调用方，不置 `Skip`。leb128 的读法在 `VpaLeb128Read`：最多 8 字节、值不超过 32 位，Argon 的错误套件里有多余续位的写法，值仍按规范算。时间单元的封装由 `VPA_UNIT_KIND` 记（IVF、附录 B、第 5.2 节、Matroska），单元本身由 `VPA_TIME_UNIT` 给出起止字节；`vdecprobe_av1dec.h` 的 `Vpda1UnitNext` 按这几种封装逐个拆单元里的 OBU，`Vpda1WalkUnits` 再按时间单元表走完整段（每个单元只输出最后一个显示帧，一帧的多个 tile 组合成一次提交，取舍见[一致性码流的设计](../conformance/design.md)「AV1 的封装、操作点与输出」）。

`VpaObuSplitFrames` 以时间分隔符为界把一串 OBU 收成时间单元，逐单元把其中有效 OBU 的载荷首尾相接算 MD5，给出每帧的字节区间、有效 OBU 数与摘要。摘要按载荷算，与长度字段的 leb128 写法、是否带扩展头无关：同一帧数据换一种 OBU 表示时摘要相同，便于按帧辨认码流。开发板上逐帧比的是解出画面的 Y、U、V 三个平面，与这里的码流摘要不是同一个值；这里的摘要用于主机侧按帧整理与核对。

MD5 按 RFC 1321 自写，支持分次送入字节，单测用附录 A.5 的七个测试串与一百万个 `a` 核对。`.md5` 文本每行取开头 32 位十六进制当摘要：`libaom` 的清单是「摘要、空格、文件名」或「摘要、空格、星号、文件名」的 md5sum 行，ChromeOS 两项转出的 `.ivf.json.md5` 是每行只有摘要的文本。大小写十六进制都收，空行跳过，摘要不足 32 位、含非十六进制字符或紧跟别的十六进制字符时报错。解析出的条数用于与 IVF 帧数、OBU 组帧的帧数核对，三者相同才继续往后解析。

IVF、OBU、序列头、帧头与 tile 组的解析入口都在出参结构里带一组 `Err`：原因码与返回值相同，`Field` 是规范里的语法元素名或容器与 OBU 的字段名（如 `ivf.magic`、`obu.obu_size`），`Value` 是不合法的取值，`Pos` 是出错处的偏移（按位读时为载荷里的位偏移，按字节解析时为缓冲里的字节偏移）。`VpaIvfParseFrames`、`VpaObuNext`、序列头、帧头的前后半与 tile 组的解析都这样；`VpaObuSplitFrames` 只回原因码，要字段名与位置时按同一入口逐个调 `VpaObuNext`。

## AV1 的序列头

`VpaSeqHeaderParse` 按规范 5.5 读序列头的载荷，`VpaSeqHeaderFromObu` 先核 OBU 类型再交给它。读出的字段是后续解帧头要用的部分：操作点（最多 32 个，逐个存 `operating_point_idc`、`seq_level_idx`、`seq_tier`、解码器模型的延迟与初显延迟）、帧尺寸的位数与上限、帧号标志与两个长度、超块与工具开关、order hint 位数（`enable_order_hint` 为 0 时记 0）、superres、CDEF 与 LR 的开关、颜色配置（位深、取值范围、4:2:0 子采样、色度采样位置、`separate_uv_delta_q`）与颗粒标志。这类字段一律存「规范里的值减一再加一」，调用方不再自己加；可选段没有出现时存 0。`num_ticks_per_picture_minus_1` 用 uvlc 读，其余都是定长位。载荷末尾的补位（5.3.4 的 trailing_bits）不核：语法元素用不到的位一律不看。

范围外只拒三处：`seq_profile` 不是 0（1、2 是 4:4:4、4:2:2 与 12 位）、位深不是 8 与 10、`mono_chrome` 为 1（单色没有色度平面，库只出 NV12 与 P010）。原因码依次是 `VPA_ERR_PROFILE`、`VPA_ERR_BITDEPTH`、`VPA_ERR_MONO`，`Err` 里同时给出字段名、取值与位偏移，例如 `seq_profile` 取 2 时 `Pos` 为 3（读完这三位之后）。位深一项在 profile 0 下不会触发（只有 8 与 10 两种算得的结果），保留它是把处理范围写在一处。

单测用位写入器拼四段序列头：8 位 352×288（带颜色描述、order hint 7 位）、10 位 640×360（不带颜色描述，三个颜色字段取「未指定」）、带 timing 与 decoder model 的两个操作点、只帧内帧的简化头；另有 profile 1、profile 2、单色、截断与类型不是序列头 OBU 的五条拒绝。真实向量另在 `av1-vector-*` 里核序列头：十份都是 profile 0、4:2:0、非单色，尺寸与 IVF 头相同，位深与颗粒标志与文件名相符。

## AV1 的帧头与 tile 组

`VpaFrameHeaderParse` 按规范 5.9.1～5.9.10 与 7.8 读非压缩头的前半，`VpaFrameHeaderParseRest` 从 `HeaderBits` 接着按 5.9.11～5.9.30 读完，`VpaTileGroupParse` 按 5.11.1 拆 tile 组 [参考: ext-src/av1-spec/av1-spec.pdf:第 36～44 页]、[参考: ext-src/av1-spec/av1-spec.pdf:第 207 页]、[参考: ext-src/av1-spec/av1-spec.pdf:第 58 页]。`VpaFrameHeaderFromObu` 先核 OBU 类型（帧头、整帧与冗余帧头三种都带同一段非压缩头）再交给前半（`VpaFrameHeaderParseLayer`），层号取 OBU 扩展头的 `temporal_id` 与 `spatial_id`：规范 5.9.2 按它们判断各操作点的 `buffer_removal_time` 是否出现，增强层的帧头取错层号会错读位数。`VpaFrameHeaderParse` 是层号取 0 的入口，供只有一层的码流与手拼的帧头使用。前半读到哪一处由帧类型定：帧内帧读到 `allow_intrabc` 为止，帧间帧读到 `interpolation_filter` 为止，`show_existing_frame` 读到 `frame_to_show_map_idx` 为止；`Stop` 记下停在哪一处，`HeaderBits` 是那时的位偏移，后半读完时 `Stop` 置 `VPA_FRAME_STOP_END`、`HeaderEndBits` 记整段非压缩头的末尾。`show_existing_frame` 没有后半：它的 `temporal_point_info` 与 `display_frame_id` 由参考状态部分读。简化头（`reduced_still_picture_header`）不读帧类型与显示标志，按关键帧、显示、错误恢复处理。

输入是序列头与参考状态 `VPA_REF_STATE`。序列头提供各可选段是否出现、order hint 位数、超分与参考帧运动矢量开关、帧尺寸位数与上限、帧号长度；参考状态提供各槽的 order hint 与尺寸（`set_frame_refs` 用前者，`frame_size_with_refs` 用后者），以及后半要用的上一帧保存的环路滤波、分段、全局运动与颗粒参数。解析只读参考状态，不改调用方的状态；刷新槽与保存这几份参数由同一文件的 `VpaRefStateUpdate` 在填完 DXVA 之后做。

前半读出的字段按规范次序存进 `VPA_FRAME_HEADER`：帧类型与帧内标志、显示与可显示标志、错误恢复、`disable_cdf_update`、屏幕内容工具与整数运动矢量、当前帧号、尺寸覆盖标志、order hint、primary ref、`buffer_removal_time`、刷新位图、逐帧的 `ref_order_hint`、短参考标志与 `last_frame_idx`、`gold_frame_idx`、7 个 `ref_frame_idx`、`delta_frame_id` 与推得的 `expected_frame_id`、高精度运动矢量、`allow_intrabc`、四种宽高（超分后的 `FrameWidth`、超分前的 `UpscaledWidth`、`FrameHeight`、渲染尺寸）、`MiCols` 与 `MiRows`、插值滤波。`frame_refs_short_signaling` 为 1 时 `VpaSetFrameRefs` 按 7.8 由 `last_frame_idx`、`gold_frame_idx` 与 8 个槽的 order hint 推出 7 个下标：先定 LAST 与 GOLDEN，再依次找最晚与最早的后向参考、次早的后向参考，其余前向参考按 `Ref_Frame_List` 的次序补最近的一个，仍未定的取输出次序最小的一帧。

后半读的语法段：`is_motion_mode_switchable` 与 `use_ref_frame_mvs`（帧间帧）、`disable_frame_end_update_cdf`、tile 信息、量化、分段、`delta_q_present` 与 `delta_q_res`、`delta_lf_present`、`delta_lf_res` 与 `delta_lf_multi`、`CodedLossless` 与 `AllLossless`、环路滤波、CDEF、LR、`tx_mode`、`reference_select`、skip mode、`allow_warped_motion`、`reduced_tx_set`、全局运动与胶片颗粒。各段的字段分别存在 `VPA_TILE_INFO`、`VPA_QUANT`、`VPA_SEGMENTATION`、`VPA_LOOP_FILTER`、`VPA_CDEF`、`VPA_LR`、`VPA_GLOBAL_MOTION` 与 `VPA_FILM_GRAIN` 里：tile 信息给出均匀与非均匀间距、列与行的 log2、各 tile 边界的 `MiColStarts` 与 `MiRowStarts`、`context_update_tile_id` 与 `tile_size_bytes`（只有一个 tile 时不读这一项，记 4 [推断]）；量化给出 `base_q_idx`、五个 delta q、`diff_uv_delta` 与量化矩阵；分段给出 8 段 × 8 个特征的开关与 Clip3 之后的值、`last_active_seg_id` 与 `preskip_segid`；环路滤波给出四个级别、锐度、参考与模式差值；CDEF 给出 damping、bits 与两组强度（两个 sec strength 存读到的两位原值，规范在语法里把 3 加 1 是解码过程的值）；LR 给出三个平面的类型、单元大小与色度位移；全局运动给出 7 个参考的模型与 6 个参数；颗粒给出种子、三组 scaling 点、AR 系数与色度参数。`CodedLossless` 按 `get_qindex(1, segId)` 逐段判，`AllLossless` 再要求没有超分。`update_data` 为 0 的分段、未更新的环路滤波差值、`update_grain` 为 0 的颗粒参数与全局运动的参照值都取 primary ref 那一槽保存的值（规范 7.21 的 load_previous 与 load_grain_params），primary ref 为 7 时取规范的初值。

tile 组：`VpaTileGroupParse` 读 `tile_start_and_end_present_flag`（tile 数大于 1 时才有）、`tg_start` 与 `tg_end`（各 `TileColsLog2 + TileRowsLog2` 位）、按字节对齐的补位与每个 tile 的长度字段（`le(TileSizeBytes)`；组里最后一个 tile 取剩余字节，含 OBU 的 trailing bits），给出每个 tile 的整帧下标、行、列与在载荷里的字节区间。整帧 OBU 的 tile 组从帧头按字节对齐之后开始（`VpaTileGroupFromFrameObu`），独立的 tile 组 OBU 从载荷开头开始（`VpaTileGroupFromObu`）。

拒绝分四类。截断写 `VPA_ERR_TRUNC`，`Field` 与 `Pos` 是读失败的那一项与它的起始位偏移。`VPA_ERR_CONFORM` 用于不符合规范的取值：`idLen` 超过 16 位、`lastOrderHint` 或 `goldOrderHint` 不小于当前帧、`context_update_tile_id` 越界、tile 总数超过 128、颗粒点数超过 DXVA 的数组、`film_grain_params_ref_idx` 不是本帧的参考、`tg_start` 大于 `tg_end`、`tg_end` 越界、tile 长度超过剩余字节、字节对齐的补位不是 0，以及整帧 OBU 里出现 `tile_start_and_end_present_flag`。OBU 类型不对写 `VPA_ERR_OBU`。序列头的 uvlc 读到 32 个前导 0 时写 `VPA_ERR_RANGE`，因为值加 1 溢出 32 位。

单测用位写入器拼 15 段前半帧头：关键帧（不覆盖尺寸、`allow_intrabc` 为 1）、关键帧（覆盖尺寸、超分 352×288 缩到 235、渲染尺寸 360×300）、帧间帧（不显示、显式 7 个参考）、帧间帧（短参考，`set_frame_refs` 推出 `{1,3,2,4,5,6,7}`，`found_ref` 命中）、帧间帧（`found_ref` 全 0，退回 `frame_size`）、SWITCH、INTRA_ONLY（逐帧读 `ref_order_hint`）、`show_existing_frame`、简化头、带 decoder model 的 `buffer_removal_time`、帧号与 `expected_frame_id`、截断、`frame_width_minus_1` 中途截断、`idLen` 超限、order hint 不符合。后半另拼无损与完整的关键帧、帧间帧（运动模式、参考方式、skip mode 的前向与后向参考、三种全局运动）、参考槽载入、颗粒的写入、载入与两条拒绝、`show_existing_frame` 的后半直接返回、均匀 2×2 与非均匀 tile、截断；tile 组另拼单 tile、均匀 2×2、部分组、独立的 tile 组 OBU、整帧 OBU、4096 宽的 64 列与 4096×128 的 128 个 tile，以及起止、长度、对齐、整帧标志、`context_update_tile_id`、tile 总数与长度字段截断七条拒绝。序列头的单测另补 `max_frame_height_minus_1` 截断与 uvlc 32 个前导 0 两例。

## AV1 的参考状态与 DXVA 结构

`VpaFrameBuild` 一帧调用一次，按次序做三件事：分配表面、填 `DXVA_PicParams_AV1` 与 `DXVA_Tile_AV1`、按规范 7.20 写回参考状态。解析函数只读 `VPA_REF_STATE`，不改调用方的状态。

参考状态是八个槽到表面号的映射（`SlotSurface`，槽空时为 255）与规范 7.20 要求保存的参数：`RefValid`、`RefFrameId`、`RefUpscaledWidth`、`RefFrameWidth`、`RefFrameHeight`、`RefRenderWidth`、`RefRenderHeight`、`RefMiCols`、`RefMiRows`、`RefFrameType`、`RefSubsamplingX`、`RefSubsamplingY`、`RefBitDepth`、`RefOrderHint`、`SavedOrderHints[8][7]`、`SavedLoopFilter`、`SavedSegmentation`、`SavedGmParams[8][7][6]` 与 `SavedFilmGrain`（`film_grain_params_present` 为 1 时保存）。`VpaRefStateInit` 把槽清空。`VpaRefStateUpdate` 把本帧的元数据写进 `refresh_frame_flags` 指到的槽；`SavedOrderHints` 是规范 5.9.2 的 `OrderHints`，帧内帧全 0，其余帧取 `RefOrderHint[ref_frame_idx[j]]` [参考: ext-src/av1-spec/av1-spec.pdf:第 348～350 页]。

新帧的表面取没有被任何有效槽占用的最小号，池上限 10（`VPA_SURFACE_POOL`）。八个槽占不满十个表面，分配不会失败；仍然保留原因码，避免以后改槽数时静默越界。

`show_existing_frame` 的帧不提交：`VpaFrameBuild` 返回所指槽的表面号，`Submit` 为 0，判据是那个表面的输出 MD5 与参照相同。所指的帧是 `KEY_FRAME` 时，规范 5.9.2 把 `refresh_frame_flags` 取成全 1，7.21 载入之后 7.20 把这一帧的状态写回全部槽；`VpaRefStateRefreshAll` 把该槽的每一项复制到其余槽。`VpaShowExistingParse` 读 `temporal_point_info` 与 `display_frame_id`，后者必须等于所指槽保存的 `RefFrameId`，不符按符合性拒绝 [参考: ext-src/av1-spec/av1-spec.pdf:第 350 页]。

`DXVA_PicParams_AV1` 的取值：`width` 取 `UpscaledWidth`、`height` 取 `FrameHeight`（超分时 `width` 是放大后的宽）；`max_width` 与 `max_height` 取序列头的上限；tile 的宽高以超块为单位、不减 1，最后一列与最后一行取整帧的超块数减前面各列、各行之和；`frame_refs[i].Index` 是 `ref_frame_idx[i]`，无效槽的 `Index` 与 `RefFrameMapTextureIndex` 都填 `0xFF`；`cdef.damping` 是 damping 减 3；不用量化矩阵时三个 `qm` 填 `0xFF`；没有环路恢复时 `log2_restoration_unit_size` 填 8；颗粒的 AR 系数、两个乘数与两个 offset 都填规范读到的原值（AR 系数与乘数是加 128 之后的值，offset 是加 256 之后的值），与 MPP 的 DXVA 填法与读法、寄存器库的读法相同（mesa 的 d3d12 解码器把 VA 的有符号系数原样填入，与此不同，不作依据）[参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1123-1135][参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:1722-1762]；`tx_mode` 两位按 0 = ONLY_4X4、1 = LARGEST、2 = SELECT；`reference_frame_update` 是 `refresh_frame_flags` 非 0；`StatusReportFeedbackNumber` 是帧序号加 1。帧内帧的头里没有插值滤波，`interp_filter` 填 0，硬件对帧内帧不用这一项 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:400-426]、[参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:467-550]。

`DXVA_Tile_AV1` 的 `DataOffset` 是 tile 数据在提交缓冲里的偏移，不含长度字段；`DataSize` 是 tile 的字节数；`row` 与 `column` 是 tile 在整帧里的位置；`anchor_frame` 写 255（不属于 tile list OBU 的 tile 的标准取值）。一帧有多个 tile 组 OBU 时，调用方按各 OBU 的载荷偏移依次调用 `VpaFillTiles`，条数累加 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_dec_av1.cpp:471-494]。

单测用位写入器拼一个关键帧与两个帧间帧：关键帧核表面 0、八个槽都刷新到 0、2×2 tile 的宽高与偏移、环路滤波、量化、CDEF、LR 的 log2 单元大小、分段、颗粒（AR 系数填加 128 之后的原值与两个 offset）；第一个帧间帧核表面 1、七个参考都指槽 0、无效槽的 `Index` 与 `RefFrameMapTextureIndex`；第二个帧间帧核表面 2、LAST 与 GOLDEN 指不同的槽、三种全局运动、skip mode 与参考方式。另拼 `show_existing_frame`：非关键帧不刷新槽、不提交，关键帧刷新全部槽，所指槽为空按符合性拒绝，`display_frame_id` 相符与不符各一例。真实向量逐帧核 DXVA 的 AR 系数、Cb 乘数与 offset 等于帧头读到的原值，`av1-1-b8-23-film_grain-50` 第 0 帧另核开发板上实际输入的四个系数（DXVA 填 126、80、223、208）与种子 7391。tile 组的单测另补 4096 宽的 64 列、4096×128 的 128 个 tile、`context_update_tile_id` 越界、tile 总数超过 128 与长度字段截断五例。

## AV1 的节点 2 提交路径

`vdecprobe_av1dec.h` 在节点 2 另建一份视频上下文（`Unit` = `RKG_VID_SUB_UNIT_VDPU981`，节点序 2），不改 `vdecprobe_kmt.h`（由 `vdecprobe.c` 原位包含）建节点 1 上下文的函数：组开始时把节点 1 的句柄留在 `VPDA1_CTX.Node1`，`A->hContext` 换成节点 2 的句柄，提交与监视栅栏的信号都落在节点 2 上；组结束时拆节点 2 的上下文、换回节点 1。`Vpda1CtxCreate` 的 `EngineAffinity` 先 1、回 `INVALID_PARAMETER` 再换 0，与节点 1 的做法相同 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:169]。设备重建时 `VpDeviceRebuild` 只建节点 1 的上下文与命令缓冲，`Vpda1Rebuild` 先拆节点 2 的上下文、换回节点 1，重建之后再建节点 2 的上下文 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:242]。

解码缓冲按段建：码流块、解码器级块（五类行缓冲、全局运动、tile 信息、颗粒、MC 同步）、每作业块（CDF 输入表与输出表）、十块内部参考表面与十块后处理器输出，全部经 `VpdBlockCreate` 在建视频上下文之后映射、驻留、等分页栅栏，并用 `0xE02 PT_WALK` 核对第一页与护栏页，每块数据区之后一页 `0xA5` 护栏。布局按这一段所有提交帧的最大宽、高、tile 列数与最长一帧的 tile 组载荷算：`vcodec_av1_layout` 的宽取 `DXVA_PicParams_AV1.width`（超分时是放大后的宽），高取 `height`，输出格式 8 位为 NV12、10 位为 P010，行距按 16 字节向上对齐，对齐高度按 8 行向上对齐 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:592]。尺寸变化的段里较小的帧在较大的块里解码，参考表面的宽高由库按帧记在表面表里。

每帧的次序：`vcodec_av1_cdf_prepare` 组装本作业的 CDF 输入表（`primary_ref_frame` 为 7 或 primary ref 的表面无效时用默认表，否则用那个表面的副本）→ 把这一帧 tile 组载荷拷进码流块 → `vcodec_av1_build_ex` 出写表与辅助缓冲、把码流补零到 16 字节对齐 → `VidSubmit`（节点 2 的视频上下文）→ 监视栅栏信号到下一个值 → CPU 等到它（5 秒）→ 读 `0xE08` → 作业成功时 `vcodec_av1_cdf_finish` 把输出表取回本帧表面的副本、`vcodec_av1_surface_commit` 写本帧表面的元数据 → 读回后处理器输出算 MD5 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:814]。失败或超时的帧不调 finish 与 commit，表面保持无效，下一帧不会把它当参考。只有驱动把这一帧判成失败（栅栏没有等到、`0xE08` 读不到，或 `Av1Fail`、`Av1Timeout` 增加）时才等复位完成一行；计数没有增加而第三条不满足时，`FAIL` 行注明驱动没有计失败、没有等复位。

五条判据与 H.264 相同，第三条换成 AV1 的读数：`0xE08` 两次都读到，`Av1Fail` 与 `Av1Timeout` 不增，最近一次判过的作业所依据的 `swreg1`（`Av1Last`）有 bit12（完成）、没有 bit13～18（总线、缓冲空、ASO、码流、slice、超时）[参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:740]。`vdecprobe_dec.h` 的 `VpdStateOk` 判的是 vdec0 的 `0x380` 完成字（bit2 完成、bit3～5、7 错误），不能原样用到 AV1，因此本文件另写 `Vpda1StateOk`；`VpdBlockCreate`、`VpdFenceWait`、`VpdJobLine` 原样复用。复位完成行也不同：vdec0 是 `vdec: engine reset (...)`，AV1 是 `vdec: engine 1 (node 2): engine reset (...)`，`Vpda1WaitResetDone` 按后者的行首匹配 [参考: driver/vdec.c:1839]、[参考: driver/vdec.c:1914]。

显示帧的 MD5 按 Y、U、V 三个平面的可见区算：8 位 NV12 每样本 1 字节，色度平面的 U、V 交错，按偶数、奇数字节拆开；10 位 P010 每样本 16 位小端，右移 6 位取 10 位样值后按 16 位小端再算，与 libaom 的 `.md5` 同口径 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:790]。`show_existing_frame` 的帧不提交，判据是所指表面已经写出的后处理器输出的 MD5；隐藏帧提交但不比输出，其余四条照判。`TEST` 名是 `<段名>-<解码序号>`，每帧一行。

`-av1fault` 两项：`av1_fault_badaddr` 把后处理器输出的亮度地址换成一个映射范围内、`0xE02` 核实没有映射的地址，期望该帧判页错误（日志有 `AV1 page fault` 行或判定名 `page fault`）或总线错误（判定 `fail` 且 `Av1Last` 的 bit13 置起）、AV1 复位、进程正常；`av1_fault_hwtimeout` 把超时阈值写 1，期望该帧判失败或超时。总线错误也算预期结果，是因为开发板上没有映射的地址经 VSI 的 AHB 异常应答回到解码器，单元报 swreg1 = `0x00003101`（bit13 总线错误与 bit12 完成同时置起），VSI 不报故障（开发板实测）。判定名与期望是 `vdecprobe_av1.h` 的纯函数 `VpaFaultVerdict` 与 `VpaFaultExpectOk`：没有完成行时按 `Av1Fail`/`Av1Timeout` 的增量取 `fail` 或 `timeout`，两者都没变时取 `skipped`（这一帧没有在单元上执行，例如提交落在引擎 1 复位期间），`skipped` 不符合任一项的期望。每项之后等 AV1 的复位完成一行、重建设备与节点 2 的上下文，再解这一段的第一帧判通过；这一帧失败时也先等复位完成，下一项的提交不落在复位期间。

`-file <ivf> -md5 <md5>` 从磁盘读一份 IVF 与逐显示帧的 MD5 文本，代替内置向量；段名取文件名去掉扩展名，位深取序列头，帧数与 MD5 条数由解析结果核对 [参考: mesa/tests/vdecprobe/vdecprobe_av1dec.h:1523]。内置向量为空且没有 `-file` 时，`-av1` 组写一行 `SKIP` 与原因。

## 比对失败时的诊断

每帧提交之前，当前输出面整块填 `0xCD`（参考面不动）。作业完成（栅栏到点）而输出比对失败时，`TEST` 与 `INFO` 行之后另写几行 `INFO <名>: diag: …`，只用于判读，不参与判据：

| 行 | 内容 | 用途 |
|---|---|---|
| `diag: stream N byte(s) in K slice(s), slice[0] at P; output surface[i] crc y=… uv=…; rows still at the fill byte 0xCD: y a/H, uv b/H2` | 这一帧提交的码流长度、片数与第一片的位置；输出面两个平面各自的 CRC32（每个平面从初值单独算）；整行仍是填充值的行数 | 行数等于平面行数：单元没有写这一平面；部分行：只写了一部分区域 |
| `diag: against the expected NV12: y …; uv …` | 只在 `-pcm`：两个平面各自与期望不同的字节数与首末行 | 区分只差亮度、只差色度或某几行 |
| `diag: against the source pattern (frame k): n of M macroblock(s) differ by more than 8 on average; first macroblock f (x X, y Y), last l (x X, y Y), worst w at macroblock m` | 只在 `-h264`：输出亮度与这一帧的源图样（`vdecprobe_gen.h` 的 `VpgVecLuma`，k 是显示序号）逐宏块比，平均绝对差超过 8 的宏块数、第一个与最后一个这样的宏块、最大的平均差。全部不超过时写 `every macroblock is within 8 on average` | 正常解码每个宏块不超过 2。第一个超限的宏块是单元开始解错的位置，与完成行里解码核报的出错宏块（`error mb x … y …`）对照；P、B 帧的参考面已经出错时，误差也会从参考带进来 |
| `diag: ref[s] surface[j] crc y=… uv=…; against the output: y …; uv …` | 参考表里每个有效参考面（最多 4 个）两个平面的 CRC32 与对输出的差异；完全相同时末尾写 `the output equals this reference` | 输出等于参考面：单元没有解当前帧，或解的是参考帧那一帧 |
| `diag: output surface[i] y row r: XX XX …`、`diag: ref[s] surface[j] y row r: …` | 输出面与第一个参考面每个平面前 4 行的前 32 字节 | 对照两者同一位置的字节 |

关键帧没有参考面，写一行 `RefFrameList has no reference surface` 后只打印输出面的行。

每帧的 `INFO <名>: log: job done (<判定>) in N us` 一行另接驱动完成行末尾的解码核出错状态字（`; decoder 0x384-0x39C = …`：整帧出错、码流解析出错、解析出错状态、出错宏块的列与行、解过的片数、出错宏块数，字段见[作业执行与完成的接口](../../engine/jobs/reference.md)第 9 节）。驱动没有写这一段时（旧驱动、软件超时、拒绝）不接。

`-vp9` 组的失败诊断是同一张表的 VP9 部分：第一行写码流长度、两个平面各自的 CRC32 与仍是填充值的行数（10 位按拆成 P010 的字节算）；参考表一栏换成参考槽（最多 4 个）两个平面的 CRC32，与输出相同时写明（输出等于某个参考面：单元没有解当前帧，或参考地址指向了输出面）；最后一栏是输出面两个平面第一行数据区的前 32 字节。逐格式的行形见 [reference.md](reference.md)。

`-hevc` 组的失败诊断是同一条 HEVC 版本：第一行写码流长度、片数与第一片的位置，输出面两个平面各自的 CRC32 与仍是填充值的行数（10 位按紧凑 10 位的字节判，CRC 按拆成 P010 的字节算）；参考一栏换成 `DXVA_PicParams_HEVC` 的 `RefPicList` 里每个有效项（最多 4 个）两个平面的 CRC32，与输出相同时写明；最后一栏是输出面两个平面第一行数据区的前 32 字节（10 位为紧凑 10 位的字节）。

`-vp9` 与 `-hevc` 组每段第一帧不论成败都另写一行 `<名>: diag: rows written below the 16-row aligned height: y a/b, uv c/d`：`b`、`d` 是亮度、色度平面上 16 行对齐的高度之上、64 行对齐的高度之下的行数（`align64(高) − align16(高)` 与 `align64(高)/2 − align16(高/2)`），`a`、`c` 是其中被单元写过的行数（表面提交前填 `0xCD`，有非 `0xCD` 字节的行算被写过；10 位按紧凑 10 位的字节判）。解码纹理按 64 行对齐建，而 16 行对齐的纹理装不装得下单元的写入，只能由这块板上的读数回答：单元一次都没写这些行时，对齐高度以后有据此放宽的依据；写了就得保持 64。`-dump` 不解码，电脑上也按同一格式为每段写出这一行（写数为 0），让行形在板上使用之前先可见。这一行只作记录，不参与判据。

提交回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（`0xC01E0200`）时，`FAIL` 行在返回码之后写一句说明：系统在单引擎复位或页错误上报之后把肇事的设备置为出错，这个设备之后的提交都到不了驱动 `[SDK: shared/ntstatus.h:17516-17520]`。

## 一帧失败之后

驱动对错误位、硬件超时与页错误都自己复位视频引擎；复位期间到达的提交留在队列里，复位成功之后执行，完成行与正常作业相同。只有整卡复位期间到达的提交才只登记一次延迟完成、不执行（完成行带 `, not executed`）。探针仍按下面两条把每一帧隔开，让每一帧的读数只属于它自己：

| 情况 | 探针的动作 |
|---|---|
| 提交成功，但栅栏没到或状态不符合完成 | 打出驱动为本进程写的失败行（`vdec: job … failed (…)`，带 `0x380` 与两组 IOMMU 的读数）与页错误行（`vdec: page fault group …`），再等本步日志里出现 `vdec: engine reset (…) done:`（上限 3 秒），等到时打出复位开始与完成两行（各带复位前后的 IOMMU 读数）。之后才解下一帧 |
| 提交回 `0xC01E0200` | 记下"设备已出错"。`-pcm` 的下一种尺寸、`-h264` 的下一段开始之前重建设备、上下文与命令缓冲，并重建这一段的解码缓冲；同一段里剩下的帧仍按原设备提交、同样失败（它们引用的参考帧已经没有了） |

重建设备不复位视频单元：单元的复位只由驱动在故障之后做，重建换掉的是被系统置为出错的那个设备。

## I_PCM 与 MF 向量的期望值

- I_PCM（`vdecprobe_gen.h`）：Baseline、CAVLC、`frame_mbs_only_flag` = 1、`disable_deblocking_filter_idc` = 1。关键帧每个宏块是 I_PCM（I 片 `mb_type` 25），样本取图样；P 帧 `mb_skip_run` = 宏块数，解码器按零运动矢量复制参考帧，期望输出与关键帧逐字节相同。两种尺寸：176x144 与 1920x1080（编码高度 1088，SPS 裁掉底部 8 行）。关键帧写表面 0，P 帧写表面 1：硬件读参考表面、写当前表面，不让两者是同一块。期望值由生成图样直接计算，不经编码器。
- MF 向量（`vdecvecgen.c`）：编码器 `CLSID_CMSH264EncoderMFT`，320x240，每段 3 帧（关键帧、P、P），B 帧数 0。输入是源图样（`vdecprobe_gen.h` 的 `VpgVecLuma`：平滑渐变加一个 32x32、亮度 235 的方块，方块每帧右移 8 像素；色度整帧一个值）。三段：Baseline（CAVLC）、Main（CABAC）、High（CAVLC、8x8 变换）。High 段用基于质量的 VBR、质量 90、质量与速度 100、QP 20，`transform_8x8_mode_flag` 才为 1。High 段每帧四片，其余每帧一片。第四段在 Main 上加 `CODECAPI_AVEncMPVDefaultBPictureCount` = 1，输入四帧，解码顺序为 I、P、B、P。参照由解码器 `CLSID_CMSH264DecoderMFT` 解成 NV12，逐帧对裁剪后的 Y 平面与 UV 平面依次算 CRC32，多项式 `0xEDB88320`。显示顺序的第 k 帧按 POC 对应到解码顺序的帧，CRC 表的 `DecodeIndex` 写明这个对应。
- 参照的核对：每一帧的亮度与源图样逐宏块比（`VpgVecLumaDiff`），有宏块的平均绝对差超过 8 时 `vdecvecgen` 不写头文件、退出码 1，并写出是哪一段、哪一帧。系统解码器解不出的码流照样输出帧，只比 CRC 看不出来：这一版编码器（`mfh264enc.dll` 10.0.26100.9549）打开 8x8 变换时出的 CABAC 码流，系统解码器把关键帧整帧输出成亮度 16、色度 128（CRC32 `0xD73B6B29`），开发板的解码单元从第二个宏块起解错并报错误位。High 段因此用 CAVLC；同一设置下 CAVLC 的三帧都能解出源图样（每个宏块的平均差不超过 1）。

## VP9 向量的来源、参照与核对

`vdecvecgen -vp9` 生成并提交 `vdecprobe_vp9_vectors.h`（`vdecvecgen_vp9.h`）。向量来源是 libvpx v1.17.0 的一致性码流（`ext-src\libvpx-vectors\`，清单文件是 libvpx 仓库的 `test/test_vectors.cc`，逐项来源 URL 与字节数见同目录 `SOURCE.txt`）。向量不用本机的编码器生成：首版向量是系统 VPX 编码器 `CLSID_CMSVPXEncoderMFT`（`MSVPXENC.dll`）生成的，其中的帧被寄存器库拒绝；被拒根因是探针的非压缩头解析把 tile 列数增量位的个数少算一档（已修正，见 `vdecprobe_vp9.h` 的 `Vpp9ReadTileInfo`），按修正后的读法旧 MSVPXENC 向量的帧可解析（逐位模拟验证），系统编码器的码流是否另有缺陷未再单独求证。向量来源改为 libvpx 一致性码流，MD5 锚、隐藏帧与 10 位段是这次改用的净收益，`vdecvecgen_vp9.h` 里因此没有编码路径。MSVPXENC 的类型协商有两条本机实测：输出类型要先设，输入类型在输出未设时被拒（`SetInputType` 回 `0xC00D6D60`，`MF_E_TRANSFORM_TYPE_NOT_SET`）；`VP90` 输出类型要带 `MF_MT_AVG_BITRATE`，`MFVideoFormat_VP90`、帧大小与帧率都齐时 `SetOutputType` 仍回 `0xC00D36E6`，补上码率属性后才接受。

三段都按同一管线生成：

1. 读 `.webm` 并做最小 WebM/Matroska 拆包：EBML 头、Segment、Tracks（轨道号、类型、`CodecID`）、Cluster 的 `SimpleBlock`（轨道号、时间戳、标志、无 lacing 的单帧）。只够拆这几个测试流的结构，不写通用容器库。轨道选 `CodecID` 为 `V_VP9` 的；块按时间序排列（时间戳相同的保持文件序，即解码序）。
2. 每块按 VP9 附录 B 拆超帧（`vdecprobe_vp9.h` 的 `Vpp9SplitSuperframe`；这三段里有个别块是两帧一组的超帧），每帧解析非压缩头（`Vpp9ParseHeader`，参考槽尺寸按刷新掩码跨帧维护），记下 profile、帧类型、show 标志、显示序号与 `log2_tile_cols`。
3. 参照由解码器 `CLSID_MSVPxDecoder`（`MSVP9DEC.dll`）解出：profile 0 设 `NV12` 输出、profile 2 设 `P010` 输出，每帧（解码顺序）一个样例交给解码器，按显示顺序取输出。解码器输出样例是平铺缓冲（样例由生成器自建，不带 `IMF2DBuffer`），行距按紧排读：8 位一行宽字节、P010 一行宽 × 2 字节；色度平面在按缓冲大小推出的对齐高度之后。
4. 两个参照锚：
   - **libvpx 逐帧 MD5**：`.webm.md5` 清单与码流同放下载目录，每个显示帧一行、按显示顺序排，名字里带尺寸（`<码流名>-<宽>x<高>-<序号>.i420`）。8 位把 NV12 的 UV 拆开成 I420 后按 Y、U、V 三个平面算 MD5，与清单同值；10 位把 P010 的样本右移 6 位截成 10 位值、按 16 位小端排成 I420 再算（libvpx 高位深清单是 16 位样本的 I420，值不带 `<<6`；`<<6` 原样与右移 8 位成 8 位两种换算都对不上，只有右移 6 位成立）。全帧用同一换算、逐帧全对锚才成立；不成立时写出试过的换算与两边首帧的对照字节，退回只按 CRC32 锚出向量（不作为停下条件，生成的头文件里写明）。三段的 MD5 锚全部成立。
   - **逐显示帧 CRC32**：对裁剪后的 Y 平面与 UV 平面依次算（多项式 `0xEDB88320`；10 位按 P010 的 16 位小端字节），写进向量头，是开发板上的判据。
   逐宏块比源图样（`VpgVecLumaDiff`）对一致性码流不适用——码流内容不是源图样，这一步从管线里去掉；参照锚改为「libvpx 逐帧 MD5 + 系统解码器 CRC32」。

三段（段名按码流名起，`vp9-conf-` 前缀）：

| 段 | 码流 | 尺寸 | profile | 帧数 | 显示帧 | 隐藏帧 | `log2_tile_cols` | MD5 锚 |
|---|---|---|---|---|---|---|---|---|
| `vp9-conf-lf-deltas` | libvpx `vp90-2-09-lf_deltas` | 352x240 | 0 | 32 | 30 | 2 | 全 0 | 成立（30/30） |
| `vp9-conf-size-66x66` | libvpx `vp90-2-02-size-66x66` | 66x66 | 0 | 11 | 10 | 1 | 全 0 | 成立（10/10） |
| `vp9-conf-10bit-yuv420` | libvpx `vp92-2-20-10bit-yuv420` | 160x90 | 2（10 位） | 11 | 10 | 1 | 全 0 | 成立（10/10） |

`vp90-2-09-lf_deltas` 是环路滤波增量的段，帧间帧真的更新两组环路滤波 delta（关键帧复位为 1、0、−1、−1 与 0、0，其后按码流覆盖）；`vp90-2-02-size-66x66` 的高、宽都不是 64 的倍数，读填充行；`vp92-2-20-10bit-yuv420` 覆盖 profile 2 的 10 位 4:2:0（首版没有 10 位向量：软件编码器没有 P010 输入）。三段都含隐藏帧（alt-ref）与刷新参考槽的帧间帧。

头文件的文件头用中文写生成命令、来源 URL、清单文件、MSVP9DEC 的版本号与 MD5 锚的换算；生成内容不含时间，连续两次运行生成的内容相同。开发板判据是显示帧的 CRC32 与电脑上的参照相同（隐藏帧判其余各条），见"真实码流的五条判据"。

只在电脑上用的 `vdecvecgen -vp9 <头文件> -save-ref <目录>` 另把全部参照显示帧写成与 `vdecprobe -save` 相同的 NV12/P010 文件：文件名按解码序号取 `<段名>-<帧号>`，不是显示序号；生成器按显示序号找回对应的解码帧。目录在启动时创建，参照文件在对应样例仍锁定时写出；这个参数不改变向量头的内容。它用于把板上 `-save` 取回的错误输出与同一参照逐块比较。

隐藏帧没有显示参照，不能拿 `slicedec_num` 证明它已经解码：这是共享状态字段，MPP 的 VP9 等待路径只检查 `dec_rdy_sta`，不读切片数；板上输出错误的显示帧与按旧判据通过的隐藏帧都为 `slices 0` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:968-1007][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:899-904]。因此隐藏帧仍只判提交、栅栏、状态与护栏四项，不把 `0x384`～`0x39C` 中某个零或非零值当作"确实解过"的证据。

## VP9 持续负载

`vdecprobe -vp9 -load <秒>` 用于给节点 1 持续提交解码作业。两个或四个进程同时运行时，可通过 dxgkrnl ETW 测量系统是否同时受理不同上下文的作业。秒数取 1～600；`-load` 只能与 `-vp9` 同用，不能再指定其他测试组。程序不开窗口，屏幕上不绘制任何内容。

负载选择像素数最多的内置段 `vp9-conf-lf-deltas`，尺寸为 352x240，共 32 帧。程序先按普通 `-vp9` 的路径解完一遍，逐帧检查提交、栅栏、状态、输出 CRC32 与护栏。初始校验失败时不进入负载循环。

初始校验通过后，程序从第一帧开始按完整段反复提交。每遍从关键帧开始，遍间不重建设备、解码缓冲或参考状态。达到指定秒数时结束当前遍，因此实际负载时长可以比指定秒数多一遍以内的时间。每一帧仍执行非压缩头解析、DXVA 填写、写表与差分表生成、计数区处理、参考槽轮换、提交、栅栏信号与等待。同一上下文只有一帧在途。

负载循环不读回输出表面，不计算 CRC32，不读取逐帧作业计数、驱动日志或护栏，也不输出逐帧日志。这些诊断会增加两次提交之间的 CPU 时间，使节点 1 出现空闲。初始校验已经检查解码器与向量；负载结束后仅读回最后一遍最后一帧的输出表面，计算一次 CRC32 并与该帧的参照比较。

结束读数中的帧数、耗时与遍数仅统计负载循环，不含初始校验与最后一次 CRC32。耗时使用 `GetTickCount64`；`fence wait` 是各帧 `VpdFenceWait` 耗时的合计与最大值，用于估算节点占空。程序输出 `TEST load_vp9 PASS` 表示初始校验、全部提交与等待以及最后一帧 CRC32 均通过；失败时输出第一处原因。

## 逐帧间隔

`-frame-gap <毫秒>` 让 `-pcm` 与 `-h264` 两组在每两帧之间等待给定的毫秒数，用于驱动自管的运行时电源（`VideoRtpm = 2`）的判据：间隔略大于空闲时长（100 ms，见[运行时电源的设计](../../platform/runtime-power/design.md)）时，每一帧都在节点下电之后到达，每一帧之前都有一次节点上电。

- 作用范围：`-pcm`（两种尺寸各一个关键帧与一个 P 帧，共 4 帧）与 `-h264` 的内置向量（四段共 13 帧）。判据要多次上电、下电时用 `-h264`，帧数多。`-h264 -file` 的逐帧路径不读这个参数；与 `-file` 同给，或没有 `-pcm`、`-h264` 时，以用法错误退出（退出码 2）。
- 等待的位置：这两组本来就逐帧等完成（监视栅栏到点、读回比对之后才提交下一帧），等待放在上一帧判完与下一帧提交之间；一组的第一帧之前不等，段与段、尺寸与尺寸之间照样等。等待用 `Sleep`，不占节点。
- 取值：十进制整数 0～10000；缺省 0，两帧之间不等，输出与不带这个参数时逐字节相同。取上界时 `-h264` 的 13 帧约 2 分钟运行完。空串、符号、空白与其他字符都是用法错误。解析是纯函数 `VpParseFrameGapMs`，主机单测直接调它。
- 给了非 0 的间隔时，组开头写一行 `INFO <组>: each frame after the first is submitted <n> ms after the previous one completed (-frame-gap)`；逐帧的 `TEST` 行与判据不变。

## HEVC 向量的来源、参照与核对

`vdecvecgen -hevc` 生成并提交 `vdecprobe_hevc_vectors.h`（`vdecvecgen_hevc.h`）。向量来源是本机的两家硬件 HEVC 编码器 MFT：NVIDIA `{966F107C-8EA2-425D-B822-E4A71BEF01D7}` 与 Intel `{BC10864D-2B34-408F-912A-102B1B867B6C}`。两者都是异步 MFT：先置 `MF_TRANSFORM_ASYNC_UNLOCK`，再交它所属适配器上的 `IMFDXGIDeviceManager`；适配器按 `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` 的 `VEN_10DE`、`VEN_8086` 找。输入是 `vdecprobe_gen.h` 的源图样（`VpgVecLuma`、`VpgVecCb`、`VpgVecCr`）：8 位段用 NV12，10 位段用 P010（8 位样值左移 8 位，即 10 位样值左移 6 位）。程序先让两家各试编 2 帧 Main 与 Main10，并在两块显卡上各建一次 HEVC 解码器；两家编码器都建不起来、都编不出 Main10，或任一参照不对时退出码 1、不写头文件。

参照是两块显卡（NVIDIA 与 Intel）的 D3D11 HEVC 解码器各解一遍。每帧的 `DXVA_PicParams_HEVC`、可选的 `DXVA_Qmatrix_HEVC` 与 `DXVA_Slice_HEVC_Short` 由 `vdecprobe_hevc.h` 的 NAL/SPS/PPS、片头、POC、参考集与 DPB 接口推出。每帧解码前按本帧的参考集把不再引用的图移出 DPB，`RefPicList` 只收用于本帧的三组（`StCurrBefore`、`StCurrAfter`、`LtCurr`），按定位置 DPB 的项序排（新图填最前面的空项）；这一步与一致性码流路径共用 `vdecprobe_hevcdpb.h` 的 `VcfHevcDpbForFrame`，与 MPP 的解析器逐槽相同。每帧只把这一帧的片段 NAL 排成三字节起始码的码流，经 `ID3D11VideoContext::GetDecoderBuffer` 填进解码器自己的缓冲，再 `SubmitDecoderBuffers` 提交，8 位段输出 NV12、10 位段输出 P010。逐个显示帧对裁剪后的 Y 平面与 UV 平面依次算 CRC32（多项式 `0xEDB88320`；10 位按 P010 的 16 位小端字节），两家的 CRC32 必须相同；亮度另与源图样逐宏块比（`VpgVecLumaDiff`，10 位取 P010 样值的高 8 位），有宏块的平均绝对差超过 `VPG_VEC_MB_LIMIT` 时写出段与帧、退出码 1。P010 的输入换算遵守同一条：8 位源样值写进 16 位样值的高 8 位。

三段（段名即头文件里的 `Name`）：

| 段 | 编码器 | 尺寸（编码/裁剪） | profile/位深 | 帧数 | 帧类型 | 每帧片数 | CTB | SPS 短期集合 | 片头写法 |
|---|---|---|---|---|---|---|---|---|---|
| `hevc-main-320x240` | NVIDIA | 320×256 / 320×240 | Main / 8 | 8 | I + 7 P | 1 | 32 | 1 | P 帧用 SPS 下标 |
| `hevc-main-1280x720` | Intel | 1280×720 / 1280×720 | Main / 8 | 8 | I + 7 B | 2 | 64 | 7 | P/B 帧用 SPS 下标 |
| `hevc-main10-320x240` | NVIDIA | 320×256 / 320×240 | Main10 / 10 | 6 | I + 5 P | 1 | 32 | 1 | P 帧用 SPS 下标 |

三段都没有片头帧间预测、长期参考、缩放表、tile 与 WPP；`hevc-main-1280x720` 的高不是 64 的倍数，片控制模式 2 的每片 6 个 CTB 行得到每帧 2 片。NVIDIA 的第一、三段 SPS 把编码高 256 用 conformance window 的下偏移 8（16 行）裁到 240，参照按裁剪后的尺寸算 CRC 与逐宏块比。

头文件每帧给这一帧要提交的码流（`Data`）、`DXVA_PicParams_HEVC` 与可选的 `DXVA_Qmatrix_HEVC`（含位域，生成成 `sizeof` 的字节数组，使用方 `memcpy` 重组成结构）、`DXVA_Slice_HEVC_Short`、尺寸、profile 与位深、POC、解码序号、显示次序与参照 CRC32，以及 CTB、短期集合个数、片头写法、帧间预测、长期参考、缩放表、tile 与 WPP 的元数据；`Params` 是 VPS+SPS+PPS 的 Annex B。`vdecprobe_test` 的 `hevc-vectors-*` 用例用探针的 NAL/SPS/PPS 接口与片头/DXVA 接口把每一段重读一遍，核对帧数与参照条数一致、片表与这一帧自己的码流逐字节相同。生成内容不含时间，同一台机器连续两次运行得到相同文件；硬件编码器两次出码不同时头文件会不同，写进回复，不阻塞。

## HEVC 的 DPB 与参考图像标记

一致性码流路径（`-scan` 与 `-file` 共用的 `vdecprobe_conffile.h` 的 `VcfHevcPrepare`）与内置向量的生成器（`vdecvecgen_hevc.h`）每帧解码前调同一个函数 `vdecprobe_hevcdpb.h` 的 `VcfHevcDpbForFrame`，按 H.265 第 8.3.2 节的有序几步在探针模拟的 DPB 里找图、改标记，再按第 8.3.3 节移出不用的图。结构照 FFmpeg `hevc/refs.c` 的 `ff_hevc_frame_rps`：一处函数按本帧的五个 POC 列表找图并改标记 [参考: ext-src/ffmpeg-libavcodec/libavcodec/hevc/refs.c:537-589]。

| 步骤 | 做法 | 依据 |
|---|---|---|
| 长期两组（`LtCurr`、`LtFoll`） | 每一项由 `vdecprobe_hevc.h` 的 `HpheSliceLtPoc` 给出 `pocLt` 与口径，在 DPB 的全部有效图里找（短期图也可以被找到）：`delta_poc_msb_present_flag` 为 0 时比 `PicOrderCntVal & (MaxPicOrderCntLsb − 1)` 与 `PocLsbLt`，为 1 时比完整 POC | 8.3.2 第 1 步：长期参考按 `slice_pic_order_cnt_lsb` 或 `PicOrderCntVal` 识别 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 120～122 页] |
| 标长期 | 长期两组找到的图 `LongTerm` 置 1 | 8.3.2 第 2 步 |
| 短期三组（`StCurrBefore`、`StCurrAfter`、`StFoll`） | 只在长期两组没有找到、且没有标成长期的图里按完整 POC 找 | 8.3.2 第 3 步只找"short-term reference picture" |
| 移除 | 五组都没有找到的图移出 DPB；去留按图判断，不按 POC 值 | 8.3.2 第 4 步与 8.3.3。按低位找到的长期参考，它的完整 POC 不一定出现在本帧的 POC 列表里 |
| 本帧参考表 | "用于本帧"三组（`StCurrBefore`、`StCurrAfter`、`LtCurr`）找到的图按 DPB 的项序抄出，作为 `HpheRpsDerive` 与 DXVA `RefPicList` 的来源；两组 Foll 留在 DPB 里等后续帧取用 | MPP 的解析器同样只放这三组、按 DPB 数组下标排 |
| 当前图 | 解完一律以短期参考加入 DPB，子层非参考图也一样 | 第 8.1.3 节第 4 步：当前解码图像一律标成 "used for short-term reference"，不分 `nal_unit_type` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 118 页] |

`pocLt` 带 MSB 时是 `PocLsbLt + PicOrderCntVal − DeltaPocMsbCycleLt × MaxPicOrderCntLsb − (PicOrderCntVal & (MaxPicOrderCntLsb − 1))`。`HPHE_SLICE.DeltaPocMsbCycleLt` 存语法原值（`d3d12probe`、`vencprobe`、`vkvdec` 也包含这个头，字段语义不变），`HpheSliceLtPoc` 按式 (7-52) 累加：第 0 项与第 `num_long_term_sps` 项取本项原值，其余加上前一项的累加值 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 97 页]。FFmpeg 的 `decode_lt_rps` 用 `prev_delta_msb` 做同一累加 [参考: ext-src/ffmpeg-libavcodec/libavcodec/hevc/hevcdec.c:300-330]。

DXVA 的 `RefPicList[i].AssociatedFlag` 取 DPB 的长期标记（`HpheFillPicParams`），与 FFmpeg 的 DXVA 主机相同 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_hevc.c:173-179]。`HpheRpsDerive` 找长期参考用同一口径，只在 `LongTerm` 为 1 的图里找；直接调用它而不经过 `VcfHevcDpbForFrame` 的程序（`vkvdec`、`vencprobe`、`d3d12probe`）DPB 里没有长期图，用到长期参考的帧在这里拒绝。

拒绝与它们在扫描里的结论：

| 情形 | 原因 | 扫描的结论 |
|---|---|---|
| "用于本帧"三组有一项在 DPB 里找不到 | `reference set failed at RefPicSetStCurrBefore=<POC>`（`RefPicSetStCurrAfter`、`RefPicSetLtCurr` 同写法；长期项按口径写低位或完整 POC）；三组按这个次序报第一处 | `parser`：一致性码流本身合规，找不到说明探针模拟的 DPB 与码流不一致 |
| 不带 MSB 的长期项按低位找到多于一张 | `reference set failed at PocLsbLt=<低位>`：第 7.4.7.1 节要求同一低位的参考多于一个时 `delta_poc_msb_present_flag` 为 1 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 97 页] | `error`：码流违反规范，探针不在其中挑一张 |
| 两组 Foll 里的项找不到 | 不报错 | 8.3.2 允许"no reference picture"，这些图不进 `RefPicList` |

DPB 是 16 项的定位置表（`HPHE_DPB`，项数 `HPHE_MAX_DPB`）。附录 A.4.2 的式 (A-2) 给 `MaxDpbSize` 的上限 16，`sps_max_dec_pic_buffering_minus1` 至多 `MaxDpbSize − 1` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 264 页]；第 7.4.7.1 与 7.4.8 节要求一帧 RPS 的短期与长期项合计不超过 `sps_max_dec_pic_buffering_minus1` [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 97、103 页]。前一帧的 RPS 有 15 项时，这 15 张加上前一帧本身，下一帧解码前 DPB 里有 16 张参考图（`RPS_E_qualcomm_5` 的第 17、18 幅就是这样）。DXVA 的 `RefPicList` 只放"用于本帧"的图，仍是 15 项（`HPHE_MAX_REF_LIST`）：`HpheRpsDerive` 收到的有效图多于 15 张时拒绝，原因写 `RefPicList=<有效项数>`。当前图加入时 16 项都有图，`vdecprobe_conffile.h` 的 `VcfHevcDpbAddCounted` 撞出 POC 最小的一张、释放它的表面，并写一行 `INFO <段名>: hevc: decode index <n>: DPB full, evicted POC <p>`（同一段只写第一次撞出的原因，段末写合计）；合规码流不会走到这一步，147 份 HEVC 一致性码流的扫描里没有触发。

### 子层非参考图与表面的释放

子层非参考图（SLNR）是同一子层的后续图不能拿它的样本做帧间预测的图，更高子层可以引用它 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 12 页]。`nal_unit_type` 不大于 14 且为偶数的都是 SLNR：`TRAIL_N`、`TSA_N`、`STSA_N`、`RADL_N`、`RASL_N` 与保留的 10、12、14。它们与别的图解完一样以短期参考进 DPB（第 8.1.3 节第 4 步），离开 DPB 只由下一帧的参考集决定：五组都没有找到它时移出（第 8.3.2 节第 4 步 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 122 页]）。扫描（`VcfScanHevc`）与文件解码（`-hevc -file`）两处都这样处理。

表面的释放要等两件事：

| 一侧 | 条件 | 做法 |
|---|---|---|
| 扫描 | 离开 DPB | `VcfHevcDpbForFrame` 的移出（扫描一侧的 `Release` 为 1）一并释放表面；扫描不输出图像，没有第二件 |
| 文件解码 | 离开 DPB，且已输出或不输出 | `vdecprobe_filedec.h` 的 `VpHevcFileRelease`：不在参考 DPB、也不在 C.5.2 的待输出表里时才释放 |

与 `NoRaslOutputFlag` 为 1 的 IRAP 关联的 RASL 不解码、不输出（第 8.3.3.1 节的 NOTE）。"关联"按解码次序判：解码次序在 IRAP 之后、输出次序在它之前的 RASL 都算，中间可以夹着 RADL 等别的图，因此输出过程（`VcsHevcOutputStep`）的"跳过 RASL"标志留到下一个 IRAP 再改，不按非 RASL 图清掉。`NUT_A_ericsson_5` 的第 23 张 `BLA_W_LP` 之后先有两张 RADL、再是两张 RASL，这 36 张图像因此输出 34 张。

### POC（第 8.3.1 节）

POC 按第 8.3.1 节推 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 118 页]，两条规则与片头字段无关：

1. "高位取 0"的条件是 IRAP 且 `NoRaslOutputFlag` 为 1（IDR、BLA、码流第一张、紧跟 EOS 的 CRA）；此时高位直接取 0，不再与上一张图的高位、低位做回绕比较。
2. `prevTid0Pic` 是解码次序上"`TemporalId` 为 0、且不是 RASL、RADL 或 SLNR 图"的上一张，它给下一张提供高位的基准；RASL（8、9）、RADL（6、7）与 SLNR 图都不更新它。

`NoRaslOutputFlag` 由建段一侧算一次：`vdecprobe_confseq.h` 的 `VcsHevcNoRaslOutputFlag` 按 NAL 类型与本段的图像计数、`CurAfterEos` 给出，结果存进 `VCS_PICTURE.NoRaslOutputFlag`，输出过程（`VcsHevcOutputStep`）读图上这一个（`VCS_OUT_PIC.NoRaslOutputFlag`），不按解码次序另算一份，两处因此不会给出不同的结论。本探针不接 `HandleCraAsBlaFlag` 一类外部手段，其余 CRA 的这个标志取 0。

`vdecprobe_hevc.h` 里有两套函数：`HphePocDerive`、`HphePocUpdate` 是原来的推法（高位取 0 看片头的 `no_output_of_prior_pics_flag`，`prevTid0Pic` 只排除 `TemporalId` 不为 0 的图），向量生成器（`vdecvecgen_hevc.h`）、`d3d12probe` 与 `vencprobe` 的调用照旧；`HphePocDeriveEx`、`HphePocUpdateEx` 是上面两条规则，一致性码流的建段（`VcsHevcClosePicture`）改调它们。两份推法在本机 147 份 HEVC 一致性码流里只有两份不同：`NUT_A_ericsson_5`（第 23 张 `BLA_W_LP`，本节 54、原推法 310，其后 24～31 号跟着错）与 `POC_A_Bossen_3`（第 2 张 `RADL_R` 不该作 `prevTid0Pic`，两套推法依次给 0、-7、8、16、1 与 0、-7、-8、0、1）。

## AV1 向量的来源、参照与核对

`vdecvecgen -av1 <下载目录> <输出头>` 生成并提交 `vdecprobe_av1_vectors.h`（`vdecvecgen_av1.h`）。向量来源是 libaom 的 8 份测试码流，网址是 `https://storage.googleapis.com/aom-test-data/<文件名>`，逐帧参照是同目录的 `<文件名>.md5`；下载目录与每个文件的 SHA-256 见 [参考: ext-src/aom-test-data/SOURCE.txt:第 7～22 行]。程序只读这 16 个文件，不下载、不改写。IVF 容器的 32 字节文件头与 12 字节帧头按下载件的字段核出 [参考: ext-src/aom-test-data/av1-1-b8-01-size-66x66.ivf:第 1～44 字节]；OBU 头、leb128 与时间单元按 AV1 规范 5.3、7.5 [参考: ext-src/av1-spec/av1-spec.pdf:第 26～27 页、第 203 页]。

完整性按 libaom `test/test-data.sha1` 记录的 SHA-1 核对：每份 `.ivf` 与 `.md5` 各计算一次 SHA-1，与写进 `vdecvecgen_av1.h` 的值比较；任一不符时写出文件名、计算出的值与 libaom 记录的值，不写头文件、退出码 1。SHA-1 值的来源是 [网页: https://aomedia.googlesource.com/aom/+/refs/heads/main/test/test-data.sha1]；本地 16 个文件逐项核对通过后才生成头文件。头文件的文件头写出每份文件的来源网址与 SHA-1、BSD-2 全文与 AOMedia 的 AV1 专利许可 1.0 说明。

头文件给每段：段名（文件名去掉 `.ivf`）、尺寸、位深、时间单元（IVF 帧）数、每个时间单元的载荷字节数、显示帧数、整份 `.ivf` 的字节，以及每个显示帧的 MD5。一个时间单元里可以有多个 AV1 帧（隐藏帧，例如 film_grain 段的 alt-ref）；时间单元数与显示帧数因此可以不同。`UnitBytes` 的项数等于时间单元数，`Md5` 的项数等于显示帧数。使用方用 `VpaIvfParseFrames` 取每帧载荷，再用 `vdecprobe_av1.h` 的 OBU、序列头、帧头与 tile 组接口解析；`vdecprobe_test` 的 `av1-vector-header-*` 用例就是这样把每段重读一遍，核对 IVF 帧数、每帧的 OBU 与头、tile 组、参考状态、显示帧数与 MD5 条数。

8 段（段名即头文件里的 `Name`）：

| 段 | 尺寸 | 位深 | 时间单元 | 显示帧 | 帧类型 | tile 数 | 胶片颗粒 |
|---|---|---|---|---|---|---|---|
| `av1-1-b8-01-size-66x66` | 66×66 | 8 | 2 | 2 | 1 关键 + 1 帧间 | 1 | 无 |
| `av1-1-b8-01-size-196x196` | 196×196 | 8 | 2 | 2 | 1 关键 + 1 帧间 | 1 | 无 |
| `av1-1-b8-04-cdfupdate` | 352×288 | 8 | 2 | 2 | 1 关键 + 1 帧间 | 1 | 无 |
| `av1-1-b8-06-mfmv` | 352×288 | 8 | 4 | 4 | 1 关键 + 3 帧间 | 1 | 无 |
| `av1-1-b8-23-film_grain-50` | 352×288 | 8 | 10 | 10 | 1 关键 + 13 帧间（含 3 个 show_existing） | 1 | 有 |
| `av1-1-b10-00-quantizer-40` | 640×360 | 10 | 2 | 2 | 1 关键 + 1 帧间 | 1 | 无 |
| `av1-1-b10-23-film_grain-50` | 352×288 | 10 | 10 | 10 | 1 关键 + 13 帧间（含 3 个 show_existing） | 1 | 有 |
| `av1-1-b8-16-intra_only-intrabc-extreme-dv` | 1920×1080 | 8 | 2 | 2 | 2 关键 | 1 | 无 |

MD5 的口径与 libaom 相同：每个显示帧一行，按 Y、U、V 三个平面的可见区算；8 位每样本 1 字节，10 位每样本 2 字节小端，含胶片颗粒。`.md5` 文本按 `VpaMd5TextParse` 读，既认 libaom 的「摘要 + 空格 + 文件名」与「摘要 + 空格 + 星号 + 文件名」，也认 ChromeOS 转出的每行一个摘要；本程序只收 libaom 的 8 份。生成内容不含时间，同一目录连续运行两次得到相同文件。

## MPEG-1/2 与 MPEG-4 Part 2：宿主一侧与 VDPU121 的各组

### 宿主一侧

DXVA 的 VLD 配置把图像层以上的语法交给宿主：宿主解序列、GOP 与图像头，填图像参数、量化矩阵与片控制，硬件从片（MPEG-4 是宏块数据）起自己解。探针不经系统解码器，自己做这一份宿主（`vdecprobe_mpeg2.h`、`vdecprobe_mpeg4.h`，纯逻辑），与 VP9、HEVC、AV1 的做法相同。

- MPEG-2 的三个结构照 ffmpeg 的 DXVA2 宿主填 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_mpeg2.c 的 `ff_dxva2_mpeg2_fill_picture_parameters`、`ff_dxva2_mpeg2_fill_quantization_matrices`、`ff_dxva2_mpeg2_fill_slice`]：量化矩阵按码流的 Z 字形次序交（DXVA 的次序 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_qmatrixdata.md]），四张都交、都标新；片的位置相对第一片，`wMBbitOffset` = 32 + 5 + 9 × 附加字节数 + 1；`wHorizontalPosition` 与 `wNumberMBsInSlice` 由片里第一个宏块的 `macroblock_address_increment` 推出。语法照 ISO/IEC 13818-2 第 6.2 节 [参考: ext-src/itu-h262/T-REC-H.262-200002-S!!PDF-E.pdf]。
- MPEG-1：ffmpeg 没有 MPEG-1 的 DXVA 路径，按 DXVA 的字段说明填：`wBitstreamPCEelements` 写 0（"It is not used and must be zero … for non-MPEG-2 video"），f_code 的前向两格写 `forward_f_code`、后向两格写 `backward_f_code`，用不到的写 0xF；`full_pel_forward_vector` 为 1 时 `bMVprecisionAndChromaRelation` 写 2（整像素）[参考: ext-src/ms-learn-dxva-legacy/ns-dxva-_dxva_pictureparameters.md 的 `wBitstreamFcodes`、`wBitstreamPCEelements`、`bMVprecisionAndChromaRelation` 三节]。寄存器库按 `MPEG2and1_VLD` 时 `wBitstreamPCEelements` 的 `picture_structure` 为 0 认出 MPEG-1，两边口径一致。
- MPEG-4 Part 2：VOL、GOV、VOP 头照 ISO/IEC 14496-2 第 6.2 节，时间与 B-VOP 的两个距离照 ffmpeg 的 mpeg4 解码器（`TRB[0]` = `pb_time`、`TRD[0]` = `pp_time`）[参考: ext-src/ffmpeg-libavcodec/libavcodec/mpeg4videodec.c 的 `decode_vop_header`]。每个 VOP 交一项片控制（整个 VOP 一片，`wMBbitOffset` 是宏块数据自 VOP 起始码起的位数），视频包头与 resync marker 由硬件处理。量化矩阵每个 VOP 都交，`bNewQmatrix` 为 1、1、0、0，`quant_type` 为 0 时两张全 16 [参考: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 第 4.2 节]。
- VOP 头里时间增量的位数与 VOL 的 `vop_time_increment_resolution` 不符时（例如 `mpeg4-demo` 段：VOL 写 5，即 3 位，VOP 头实占 15 位；这 15 位由生成脚本把自己编出的 VOP 头加宽而来，视频包随之重新对齐到字节边界），按 ffmpeg 的做法从码流推出位数并沿用 [参考: ext-src/ffmpeg-libavcodec/libavcodec/mpeg4videodec.c:3109-3127]。加速器只能从 `vop_time_increment_resolution` 推这个位数，用它越过 VOP 头与带 `header_extension_code` 的视频包头（同一文件第 758 行的视频包头一段用同一个 `time_increment_bits`）。交给加速器的因此是位数恰为推出位数的最小分辨率 2^(位数−1) + 1（`Vlm4DxvaResolution`）；TRB、TRD 仍按 VOL 的分辨率算。电脑上实测：NVIDIA GeForce RTX 4070 SUPER 按 VOL 原值 5 交时整段不出图，交 16385 时四帧都在容差之内。本驱动的寄存器库把这一项写进寄存器 122 的 `vop_time_incr`，写法照 MPP [参考: ext-src/rockchip-mpp/mpp/hal/vpu/mpg4d/hal_m4vd_vdpu2.c:128]。
- 参考关系与表面号照 ffmpeg mpeg12dec 的做法：I、P 是锚帧；P 的前向参考是较新的锚帧，B 的前向、后向是较旧与较新的锚帧；场对的两场写同一表面，P 第二场的前向仍是本帧之前的锚帧；不封闭 GOP 开头没有前向参考的 B 不解（与 ffmpeg 跳过的帧相同）。表面号取池里（4 个）第一个不是两个锚帧的号。MPEG-4 不编码的 VOP 不起作业，分到一个表面号，内容等于前向参考那一帧。

### 内置码流与参照

MPEG-1/2 五段与 MPEG-4 两段都是自制的，不含第三方的字节：图样由生成脚本按固定算式与固定种子的 LCG 逐样本算出，交本机 ffmpeg 的 `mpeg2video`、`mpeg1video`、`mpeg4` 编码器编出基本流。MPEG-2 的两段场图（`mpeg2-sony-ct3`、`mpeg2-field`）本机 ffmpeg 的编码器编不出——`libavcodec` 的 `mpeg12enc.c` 断言 `picture_structure` 恒为帧——由 `vdecprobe_mpeg2_gen.py` 按 ISO/IEC 13818-2 的语法逐位写出序列头、序列扩展、GOP 头、图像头、图像编码扩展、量化矩阵扩展与片：I 图的片数据取自编码器把同样的图样（帧图取整幅、场图取半高）编出的帧内图，P/B 图的宏块由脚本按语法写。MPEG-4 两段编码器也给不了属性（`mpeg4-demo` 的 15 位时间增量与视频包对齐、`mpeg4-packed` 的 `low_delay` 与 N-VOP），这两项由脚本改自己的码流。做法写在 `vdecprobe_mpeg2es.h`、`vdecprobe_mpeg2_vectors.h`、`vdecprobe_mpeg4_vectors.h` 的文件头里；两段生成脚本 `vdecprobe_mpeg2_gen.py` 与 `vdecprobe_mpeg4_gen.py` 入库，末行 `SELFCHECK OK` 表示自检通过。七段的参照解码器都是 ffmpeg（libavcodec 的 `mpeg1video`、`mpeg2video` 与 `mpeg4`），每段原样输入、逐帧不丢不重输出 yuv420p（MPEG-4 两段按单线程解：这份构建的 `mpeg4` 解码器多线程时同一份输入两次输出不同），逐帧的 CRC32 与块样本和按"这幅图像自己完成的那一帧"排：输出帧号取解码完成次序，像素取该图像在显示次序（`temporal_reference` 的次序）里的位置——两个次序不同，帧图与场对的第二场各完成一帧。

MPEG-1/2 与 MPEG-4 Part 2 的反变换不逐位规定（ISO/IEC 13818-2 附录 A 只规定精度），硬件与参照的输出可以在个别样本的最低位上不同。判据因此是"每个 16×16 亮度块与 8×8 色度块的样本和与参照之差不超过块内样本数的 2 倍"：它是一致性测试工具 fluster 对这两种格式所用的逐样本容差 2 的必要条件 [参考: ext-src/fluster/fluster/utils.py:570 的 `compare_yuv_files`；ext-src/fluster/test_suites/mpeg2v/MPEG2_VIDEO-MAIN.json 与 test_suites/mpeg4v/MPEG4_VIDEO-SimpleProfile.json 的 `"test_method": "pixel"`]，参照帧本身不必随探针带上。CRC32 与参照相同时另记"逐位相同"。

各段期望值的参照，以及参照与本硬件逐位对照的结论：

- 七段的期望值都取 ffmpeg 的输出，没有一段取自硬件。上一轮 `mpeg2-matrixbench` 取的是厂商 MPP 在 VDPU121 上解同一基本流的输出，当时本驱动在同一硬件上的输出与它逐位相同（开发板实测：经 D3D12 的 `vleg_mpeg2-matrixbench` 与 `vleg_mpeg2-matrixbench-both` 每帧 `(bit-exact)`）；五段 MPEG-1/2 的码流换过之后这个结论要按新码流重测，不能沿用。
- 各段的期望值取自 ffmpeg `N-129046-g3a78197c4c-20261118`（Windows x64 构建）在缺省 `-idct auto` 下的输出。`auto` 在这一构建上的实现：MPEG-1/2 与 MPEG-4 两段都走 simple 反变换的 SSE2 或 AVX 版本 [参考: ext-src/ffmpeg-libavcodec/libavcodec/idctdsp.c:283；ext-src/ffmpeg-libavcodec/libavcodec/x86/idctdsp_init.c:94、110]——MPEG-4 两段是自制码流，解码器认不出 XviD、DivX 一类编码器指纹，`auto` 因此不换 XviD 反变换 [参考: ext-src/ffmpeg-libavcodec/libavcodec/mpeg4videodec.c:3752～3754]。按向量头文件头写的做法在电脑上重新解码，七段逐帧的 CRC32 与块样本和都与头文件里的期望值相同（换自制 MPEG-1/2 码流之前测的是六段，五段换过之后要重测）。
- 用 ffmpeg 的每个 `-idct` 取值重新解码七段（含 `mpeg2-matrixbench`），与开发板硬件逐位相同的帧数如下（开发板实测的 CRC32 取自经 D3D12 的本驱动适配器；下表与随后两条差异记录都是在换自制 MPEG-1/2 码流之前的码流上测的，换过之后要重测）。`arm`、`altivec`、`simplearm`、`simplearmv5te`、`simplearmv6`、`simpleneon` 在 x64 构建上落到 C 版的 simple 反变换 [参考: ext-src/ffmpeg-libavcodec/libavcodec/idctdsp.c:283]，输出与 `simple` 逐位相同，表中并为一列。

  | 段 | 帧数 | `auto` | `int` | `simple` 等 | `simplemmx` | `simpleauto` | `xvid` | `faani` |
  |---|---|---|---|---|---|---|---|---|
  | `mpeg2-matrixbench` | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg2-sony-ct3` | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg2-field` | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg1-zelda` | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg1-japad` | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg4-demo` | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
  | `mpeg4-packed` | 12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

  即 ffmpeg 没有与本硬件逐位相同的反变换。七段的期望值因此都取 ffmpeg `auto` 的输出，CRC32 不作判据，判据仍是块样本和的容差；CRC32 不同而块样本和都在容差之内时不处理。
- 差异的平面分布：上一轮 `mpeg2-matrixbench` 的期望值就是硬件输出，可以逐块对照。ffmpeg `auto` 的 10 帧里，与硬件样本和不同的块是亮度 5846 块、Cb 712 块、Cr 553 块（每个平面共 6750 块），最大块和差亮度 19（256 个样本）、色度 8（64 个样本）。亮度与色度都不逐位相同，不同的块以亮度居多；按块内样本平均，色度块的差更大，探针报出的"最差块"因此落在色度。离硬件最近的取值是 `faani`（浮点的 AAN 反变换），不同的块降到亮度 3048 块、Cb 33 块、Cr 3 块，仍不逐位相同。其余六段（当时还没有自制的 MPEG-1/2 码流）只能对照开发板日志里每帧的最差块：在这些块上 `faani` 的样本和与硬件相同的帧最多（`mpeg1-zelda` 10/10、`mpeg1-japad` 10/10、`mpeg2-field` 4/4、`mpeg4-demo` 3/4、`mpeg2-sony-ct3` 6/7、`mpeg4-packed` 4/12），`auto` 都是 0。
- 差的方向（开发板实测的最差块）：参照用 simple 反变换的各段，硬件的块样本和比参照大 4～16。本节列出的逐段帧数与差异都是在换自制码流之前测的（当时 `mpeg4-packed` 的参照是 XviD 编码的码流、解码器换用 XviD 反变换，硬件的块样本和比参照小 8～24），MPEG-1/2 与 MPEG-4 各段换过之后都要按新码流重测。

### VDPU121 的节点与一个作业

VDPU121 有自己的视频节点。组开始时按 `KMTQAITYPE_NODEMETADATA` 在节点 1～7 里找名字 `VDPU121`、引擎类型 `DXGK_ENGINE_TYPE_VIDEO_DECODE` 的节点，在它上面另建一个视频上下文（`RKG_VID_CTX_PRIV.Unit` = 4），把提交用的上下文换过去，组结束时换回节点 1 的上下文；做法与 `-av1` 换到节点 2 相同（"AV1 的节点 2 提交路径"）。

每段的解码缓冲：码流块（这一段最长的一幅图像）、一块 4 KiB 的辅助块（量化表放偏移 0）、4 块原生缓冲（寄存器库 `vcodec_vdpu121_layout` 的布局：行距 = 宏块宽 × 16、色度紧接亮度），MPEG-4 另有一块直接模式运动矢量缓冲。每块的建立、驻留与护栏页同真实码流的其余各组。每幅图像一个作业：拷码流到码流块偏移 0，第一场与帧图先把当前原生缓冲填 `0xCD`，寄存器库出写表，提交、在 VDPU121 的上下文上信号监视栅栏并等到，读 `0xE08` 的 VDPU121 一段（`LegFail`、`LegTimeout`、`LegDone`、`LegLast`）。MPEG-4 的作业成功之后把库出参的 `VopType` 记到当前表面号，供后面的 B-VOP 写 `prev_pic_type`。

MPEG-1/2 的每幅图像在提交之前另写一行 `INFO`（`VlkSubmittedLine`）：写表里交给内核的寄存器 57（隔行、场结构、顶场、B、inter 五位）、63（输出亮度地址，底场加一行）、120（宏块数与场图的场序位 bit5、交替扫描 bit6）与四个参考地址 131、148、134、135，行形 `<名>: submitted r57=0x… (interlace … fieldmode … topfield … b … inter …) r63=0x… r120=0x… (topfieldfirst … alt_scan … mb …x…) r131=0x… r148=0x… r134=0x… r135=0x…`。取的是写表的条目，不是按入参重算：库没写、被核对层改掉或偏移写错时这一行会露出来。D3D11／D3D9 一侧由 `vcore_decode_legacy.cpp` 的 `video: … legacy mpeg field regs …` 行写同样七个值（按帧抽样），两条路读到的硬件应当逐位相同。一帧超差时再写一行底色审计（`VlmFillAudit`）：整行还是 `0xCD` 的行数，按亮度／色度与行奇偶分开——场图的第二场只写自己那些行，场序或色度起始行写错时留下的正是这些行，这一行把它与"写对了位置但值错"分开。两条的算式各有一条电脑单测（`legacy-m2-field-lines`）。

### 经 D3D11 与 DXVA2 的两组

`-d3d11legacy` 的 MPEG 一半与 `-d3d9mpeg2` 用同一份宿主与同一张运行表，经系统的视频接口交本驱动的用户态驱动：前端出写表、在 VDPU121 的节点上提交、把原生布局拷进应用的 NV12 表面。判据与直接提交组相同（参照的块样本和容差），另加 `LegDone` 的增量证明作业确实落在 VDPU121 上。每帧的 `INFO` 写 CRC：同一硬件、同一输入的两条路径应当逐字节相同，与直接提交组的 CRC 对照即可看出前端的拷贝或表面号映射有没有改坏数据。MPEG-4 的码流缓冲按 128 字节的整数倍交、尾部补 0（[参考: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf 第 5 节："The total quantity of data in the bitstream buffer … shall be an integer multiple of 128 bytes"]），片控制里的位数仍是 VOP 本身的；不编码的 VOP 也交，由前端把前向参考拷过去。

电脑上实测（NVIDIA GeForce RTX 4070 SUPER，`-anyadapter` 与 `-adapter 0`；读数取自上一轮的第三方码流，自制码流上要重测）：MPEG-2 的 `matrixbench`（716×236 逐行帧图）、`sony-ct3`（场图与帧图）、`mpeg2-field` 与 MPEG-4 两段均在容差之内；MPEG-1 按本节的填法整帧解错，将 `wBitstreamPCEelements` 改为 MPEG-2 的取值时 I 帧解至第一个系数转义码为止才错开，ffmpeg 无 MPEG-1 的 DXVA 路径可对照，MPEG-1 的填法以 DXVA 的字段说明与本驱动寄存器库的口径为准。

## VDPU121 与 rkjpegd：节点与提交

- 两个单元各有自己的视频节点，节点序随开关与启动时的引擎集合变化，不写死。探针读 `0xE08` 的 `LegNode`（VDPU121）或 `JpgNode`（rkjpegd），再按 `KMTQAITYPE_NODEMETADATA` 核对该节点的名字是 `VDPU121` 或 `RKJPEGD`；节点序为 0 时整组判失败并写开关名（`Parameters\VideoLegacy`、`Parameters\VideoJpeg`）。
- 组开始时在该节点上建视频上下文（私有数据的单元号 4 或 5）与一条监视栅栏，把 `A->hContext` 换过去；提交与栅栏信号都落在这个上下文上，组结束时换回节点 1 的上下文。做法与 `-av1` 的节点 2 相同。
- 一个作业的五条判据与节点 1 相同；作业计数取 `0xE08` 里本单元那一段（版本 5 起追加）：`Done` 正好加 1，`Fail`、`Timeout` 不变，`Last` 有完成位、没有错误位。VDPU121 的状态是寄存器 55（`0x0DC`），完成 bit4、错误掩码 `0x3160`；rkjpegd 的状态是 `0x004`，完成 bit9、错误掩码 `0x3C00`。两组位与驱动的判定（`driver/video_v121_calc.h`、`video_jpgd_calc.h`）同值。
- 设备被系统置为出错（提交回 `0xC01E0200`）时，下一段或下一张之前重建设备、节点 1 与本单元的上下文；一帧在设备上失败之后等驱动写出复位完成一行，上限 3 秒。

## VP8 的 Host 解析

- DXVA 规定 VP8 的帧头与跨帧状态由宿主维护（DXVA_VPx 规范第 4.2 节："The forward probability updates are accumulative"；运动矢量概率是"the corresponding MV decoding probability estimates for the current frame"）。探针用布尔解码器把第一分区的帧头走完，按 RFC 6386 第 20 节参考解码器（`dixie.c` 的 `decode_frame`）维护：关键帧把系数、运动矢量、亮度与色度模式四组概率复位成缺省值，分段与环路滤波的跨帧值清 0；`refresh_entropy_probs` 为 0 时先存一份概率（关键帧复位之后、读本帧更新之前），本帧解完换回去；运动矢量概率的 7 位更新值 `x` 记作 `x ? x << 1 : 1`。
- 参考更新的次序照参考解码器：先 `copy_buffer_to_alternate`，再 `copy_buffer_to_golden`（取已更新的 altref），再三个 refresh。
- 与参考解码器不同的一处：`mode_ref_lf_delta_update` 时标志为 0 的那一项保留旧值，照 libvpx 的 `vp8_decode_frame` 与 ffmpeg 的 `update_lf_deltas`（参考解码器写 0）。向量的 MD5 由 libvpx 解出，以 libvpx 为准。
- 关键帧的 `intra_16x16_prob`、`intra_chroma_prob` 交帧间帧的缺省值（112、86、140、37 与 162、101、204）：关键帧的模式概率是加速器自带的固定表，帧间帧的缺省值在关键帧复位，与 ffmpeg `vaapi_vp8.c` 和 GStreamer 的 VP8 解析同一做法。关键帧的三个参考号写 `0x7F`（DXVA 的"无效"）。
- 布尔解码器照 MPP 的 `vp8hwdBoolStart` 与 `vp8hwdDecodeBool`（32 位窗口、先读 4 字节），帧头结束时的已移出位数、窗口高 8 位与区间就是硬件续读控制分区要的三项。寄存器库用同一算法另走一遍：`-vp8` 与 `-dump` 逐帧核对两边相同，并要求库报的不符字段为空（`vcodec_vp8_build` 的 `Mismatch`），不同说明 Host 走读与库不一致。
- 每段 4 块原生缓冲，当前帧取三个参考都没用的最小号。
- MD5 的口径与 libvpx 的 `.md5` 相同：I420 的 Y、U、V 三个平面逐行输入可见宽度的字节（色度宽高为 `(宽 + 1) / 2`、`(高 + 1) / 2`）。原生布局的亮度行距是 `宽度按 16 对齐`，色度交织的 CbCr 紧接其后（`vcodec_vdpu121_layout`），探针把 CbCr 拆成两个平面再算；D3D11 一侧按 NV12 暂存的行距与色度偏移同样拆。
- 内置向量是自制的 `vp8-own-001`～`018`（`vdecprobe_vp8_gen.py` 把脚本算出的图样交本机 ffmpeg 的 libvpx 编出，每段 10 帧、008 两帧，共 172 帧），覆盖 176×144、320×240、奇数尺寸 175×143、1432×888、CRF 12～52 的量化跨度、`-sharpness`、`-error-resilient partitions`、`-noise-sensitivity`、三种 GOP 长度，以及一帧隐藏帧（018 第 5 帧把非压缩帧头的 `show_frame` 位清 0，只交不比）。帧标记版本 1～3、多 DCT 分区与简单滤波这几种本机 libvpx 编不出来（编码器只出版本 0、单分区、常规滤波），内置向量不含，要用时走 `-file` 读磁盘上的 `vp80-00-comprehensive-*`。期望由同一脚本把码流交本机 ffmpeg 的 libvpx 解码器解出显示帧后按 `.md5` 的口径算出，不是外部清单。

## JPEG 的 Host 解析与判据

- DXVA 的三个 MJPEG 结构只放帧级的值。探针从 SOI 起按段长逐段走：DQT 按表号原样（Z 字形次序）写 `quantvals`；DHT 按类别与表号写 `bits_dc`/`table_dc` 或 `bits_ac`/`table_ac`，码流里没有 DHT 时不交霍夫曼表（加速器按 T.81 附录 K 的缺省表解）；SOF 给尺寸、精度、分量号与量化表号；DRI 给 `restartInterval`；`scanOffset[k]` 是第 k 个扫描的 SOS 标记在码流里的偏移，`scanSize[k]` 到这一扫描的熵编码段之后的下一个标记为止，最后一个扫描到码流末尾（含 EOI）。码流交整份文件。
- profile 按采样因子选：单分量为灰度，取 4:2:0（硬件只写亮度，色度由探针填 `0x80`）；三分量且 Cb、Cr 都是 1×1 时按 Y 的 2×2、2×1、1×1 取 4:2:0、4:2:2、4:4:4。
- 判据是与 WIC 在 CPU 上解出的结果比 PSNR，亮度与色度都不低于 40 dB。参照用 WIC JPEG 解码器的平面输出（`IWICPlanarBitmapSourceTransform`，8bppY、8bppCb、8bppCr），不经颜色转换，比的是同一组 YCbCr 样值。WIC 给的色度是原采样；硬件把 4:2:2、4:4:4 转成 NV12 时用哪种降采样没有资料，探针按两种取法（相邻两行或 2×2 平均、取左上那一个）各算一次，取较高的一个判，两个读数都写进 `INFO`。
- 4096×4096 的图不内置（整张 1,191,525 字节）：内置一张 256×256、每个 MCU 行一个重启间隔的图，运行时按原样写出帧头（SOF 换成 4096×4096），大图第 r 个 MCU 行由 16 份小图第 `r % 16` 个重启间隔组成，间隔之间按序插 RST0～RST7。每个重启间隔从 DC 预测 0 起、字节对齐收尾，按原样写进大图仍是合法码流；生成脚本按同一算法拼出，ffmpeg 解出的亮度与 16×16 份小图逐行相同，长度与 CRC32 写在数据头里由单测核对。代价是这张图带 4,096 个重启间隔，与只带少量重启的整张图相比多了重启的处理。
- 十四张内置图与拼图块全部由 `vdecprobe_jpeg_gen.py` 自己编出来，没有第三方的码流、像素或表：图样按固定算式逐样本算出（亮度渐变 + 8×8 块台阶 + 定种线性同余的噪点，色度两组平滑渐变），基准编码器也在脚本里（浮点 DCT、T.81 附录 K.1、K.2 的量化表按质量缩放、附录 K.3～K.6 的霍夫曼表）。覆盖 4:2:0、4:2:2、4:4:4、单分量、227×149 与 1280×720、奇数尺寸 807×538、带重启间隔的两张（DRI 10 与 4）、不带 DHT 的一张（解码器按缺省表）、只有一张量化表的一张、EOI 之后另补 6 字节的一张（`Bytes` 因此比 EOI 长）、SOS 前带大段头的一张，以及"Cr 与 Cb 表号不同"的一张：SOS 里 Y 用表 0、Cb 用表 1、Cr 用 DC 表 1 与 AC 表 0，Cr 的量化表取 0，DC 表 0 另定成 `bits[1]` 为 0 的表。它验证寄存器库在 Cr 与 Cb 表号不同时按分量写三组霍夫曼表的推断，也让 `HuffBitsDc01` 这个判据不是永远为 1。
- 数据头里每张图的字段由脚本自带的标记解析器从自己写出的字节里读回来（与探针里的 C 解析是两份实现），拒绝图的原因短名也按寄存器库的判定次序同一份字节推出；像素一侧用本机 ffmpeg 的 mjpeg 解码器当参照，逐平面与脚本自己的重建比并核 PSNR，只在生成时调用。四张拒绝图分别是算术编码（SOF9 + DAC，熵编码段是占位字节）、12 位（SOF1，量化表 Pq 为 1，ffmpeg 解成 16 位灰度）、渐进（SOF2，四个扫描）与截断（SOS 段被截掉一个字节，熵编码段与 EOI 都没有）。
- `-jpegreject` 只过寄存器库，不建设备：拒绝发生在写表之前，判的是 Host 走读交出的结构能让库按期望的原因拒绝。

## `-d3d11mfjpeg`：系统组件是否用 rkjpegd

- 这一组回答一个问题：系统的 MJPEG 解码器与 WIC 的 JPEG 解码器会不会经本驱动的 MJPEG/JPEG profile 用 rkjpegd。用不用由系统组件决定，没有规定它必须用，因此"不用"记 PASS 并写一行 `INFO`；判 `FAIL` 的只有两种：系统组件经本驱动提交的 rkjpegd 作业出错（`JpgFail`、`JpgTimeout`、`JpgFault` 增加），或用了 rkjpegd 而输出与 WIC 在 CPU 上解出的结果不符。
- 用没用 rkjpegd 只看 `0xE08` 里 rkjpegd 段的 `JpgDone` 增量，探针不读用户态驱动的日志：日志文件属驱动，系统组件建解码器时的 GUID 行由开发板上读日志的人对照。
- 系统里的 MJPEG 解码器没有公开类号（SDK 只有 DirectShow 的 `CLSID_MjpegDec`），按输入类型 `MFVideoFormat_MJPG` 用 `MFTEnumEx` 枚举。第二项只驱动同步 MFT：异步与硬件 MFT 要先用 `MF_TRANSFORM_ASYNC_UNLOCK` 解锁、按 `METransformNeedInput` 事件传入数据，与本组的同步 `ProcessInput`/`ProcessOutput` 不是一套写法；系统自带的 `MJPEG Decoder MFT` 是同步 MFT（电脑上 `MF_TRANSFORM_FLAGS_Attribute` = 1），硬件 MFT 是显卡厂商装的，开发板上没有。
- 第二项传入 `Landscape_5.jpg`（200×300，4:2:0）而不是 `testorig.jpg`：系统的 `MJPEG Decoder MFT` 拒收奇数宽的 `MFVideoFormat_MJPG` 输入类型，电脑上实测 227×149、227×150 回 `MF_E_INVALIDMEDIATYPE`（`0xC00D36B4`），228×149、228×150、1280×720 收下；`testorig.jpg` 宽 227。换成同为 4:2:0 的图，系统解码器若用 rkjpegd，开的是 `MJPEG_VLD_420`。
- MFT 拒收设备管理器时仍不带管理器解完这一帧：拒收本身就是"不在本设备上解码"的答案，解完再读一次计数可以确认 `JpgDone` 没动，也让电脑上能走通系统内存读回与 PSNR 比较这一段（电脑上两块显卡都不报 MJPEG profile，`MJPEG Decoder MFT` 对两者都回 `E_NOTIMPL`）。
- 输出取 MFT 给出的 NV12，没有时取 YUY2（相机管线的源端解码只出这两种）。YUY2 与 WIC 比之前把色度取相邻两行的平均换成 4:2:0，再用 `-jpeg` 组的同一个判定（`VpjJudgeNv12`）。
- `wic_jpeg` 用 `CLSID_WICJpegDecoder` 直接建解码器，解 4096×4096 拼图并按帧的原生像素格式取整帧（`CopyPixels`），只看 `JpgDone` 增量与错误计数。像素不作比对：WIC 本身就是 `-jpeg` 组的参照。
- 计数等待：系统组件交回输出不表示内核已经把作业记成完成，读后值之前等 rkjpegd 段的计数动一下或到 `-Timeout` 的上限（缺省 2 秒）；系统组件没有用 rkjpegd 时每项等满上限。

## 片头的参考标记命令与 DPB 大小

`vdecprobe_h264.h` 有两处片头入口。`VphParseSliceHeader` 与 `VphParseSliceHeaderNal` 读到参考标记时只认滑动窗口：`adaptive_ref_pic_marking_mode_flag` 为 1 且第一条命令不为 0 时，把命令号写进 `VPH_SLICE.Mmco` 并返回 `VPH_ERR_MMCO`，片头停在该处。编码探针、D3D12 探针与向量生成器按值保存 `VPH_SLICE`，这一处的返回码、字段与读指针位置都不能变。`VphParseSliceHeaderEx` 与 `VphParseSliceHeaderNalEx` 是另一处：`dec_ref_pic_marking()` 的整份命令表读进 `VPH_MARKING`，片头照读到底（`cabac_init_idc`、`slice_qp_delta`、`sp_for_switch_flag`、去块滤波的参数与首宏块的范围检查都在），返回 `VPH_OK`。两处共用一段片头解析，只有读命令的那一步不同：不含命令的片头走两处得到同一个 `VPH_SLICE`。

`VPH_MARKING` 每张图像一份：`AdaptiveFlag` 是 `adaptive_ref_pic_marking_mode_flag`（IDR 与非参考图像没有这个标志，记 0），`Count` 是命令条数，`Cmd` 按码流次序存放，不含结束用的命令 0。每条命令的 `Op` 是命令号，两个操作数按命令号取名：命令 1 的 `First` 是 `difference_of_pic_nums_minus1`；命令 2 的 `First` 是 `long_term_pic_num`；命令 3 的 `First` 是 `difference_of_pic_nums_minus1`、`Second` 是 `long_term_frame_idx`；命令 4 的 `First` 是 `max_long_term_frame_idx_plus1`；命令 6 的 `Second` 是 `long_term_frame_idx`；命令 5 没有操作数。没有的操作数记 0。条数上限 66 取自原来那个循环的上限。命令表不放进 `VPH_SLICE`：后者每片一份，一张图像最多 64 片，放进去会把每张图像的结构撑大 64 倍，还会改掉 `VPH_SLICE` 的大小。同一图像各片的标记相同（第 7.4.3.3 节），调用方只取第一片的那一份。

读命令时只检查带语法元素就能判的语法（第 7.4.3.3 节）：命令号在 1～6 之内；命令 4、5、6 各至多一条；有命令 5 时同一份标记里不得有命令 1～3；命令 5 不得跟在命令 6 之后。违反任一条返回 `VPH_ERR_SYNTAX`。命令 5 排在命令 6 之前的写法不违反这三条，而第 7.4.3.3 节另有一条：`MaxLongTermFrameIdx` 为「没有长期下标」时不得有命令 3 或 6；命令 5 把这个变量置成「没有长期下标」，其后的命令 6 因此属于这一条约束管的情形。这一条要看 DPB 状态，与「命令指向的图像在不在 DPB 里」「长期下标是否超过 `MaxLongTermFrameIdx`」一起由解码那一步检查（`VphDecodePictureEx` 里的 `VphMarkCurrentPicture` 与各条命令），这里不看。

参考表修改（`ref_pic_list_modification()`）与加权预测表（`pred_weight_table()`）照旧只读掉、不保存：片头里的这两项由硬件自己解析，探针交给库的是 `DXVA_Slice_H264_Short`。

DPB 的大小由 SPS 推出（`VphDpbSizeFrames`），按第 A.3.1 节第 h 项与表 A-1：`Min( MaxDpbMbs / ( PicWidthInMbs * FrameHeightInMbs ), 16 )`，`MaxDpbMbs` 按 `level_idc` 取表，取法照 JM 的 `getDpbSize`（`level_idc` 为 9 与 10 都按 396，为 11 时分两种）[参考: ext-src/jm-19.0/JM/ldecod/src/mbuffer.c:98-204]。`level_idc` 为 11 且 `constraint_set3_flag` 为 1、profile 又不是 High 一族时是 level 1b（396），其余为 level 1.1（900）。SPS 带 `bitstream_restriction` 时改取 `Max( 1, max_dec_frame_buffering )`（第 E.2.1 节）。表里没有的 `level_idc` 取 16，并由出参报出，调用方据此写一行 `INFO`。结果不小于 1（DPB 至少要存一张图像），不大于 16（表面池是 16 块，见 `VPH_MAX_DPB`）；`max_dec_frame_buffering` 超过 16 的码流违反第 A.3.1 节第 h 项，同样按 16 计。

`VPH_SPS` 为这两件事另存四个值：`ConstraintSet3Flag`（SPS 第二个字节从最高位数第 4 个标志）、`BitstreamRestrictionFlag`、`MaxNumReorderFrames` 与 `MaxDecFrameBuffering`。后三项在原来那一遍 VUI 跳读里取出，VUI 的读位次序不变；VUI 读到中途出错时四项按"没有"记 0，返回码与改动前相同。

## H.264 的 DXVA 填法、表面号与 `FieldCoded`

`-dump`、`-h264 -file`、`-scan` 与向量生成器 `vdecvecgen` 都经 `vdecprobe_h264.h` 的 `VphDecodePicture` 与 `VphFillPicParams` 填 `DXVA_PicParams_H264`，填法照真实的 DXVA 主机：FFmpeg 的 DXVA2 前端、本项目 Vulkan 前端（`panvk_video_h264.c`）与 MPP 的解析器三处做法相同。

- `CurrFieldOrderCnt`：帧图两项都填；场图只填当前场那一项，另一项为 0（顶场填 `[0]`、底场填 `[1]`）[参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:133-140][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:160-167]。DPB 里存的两场 POC 与 `VphDecodePicture` 的出参仍是推出的两个值。要取"这一张的 POC"（排输出次序、打印）的调用方用 `VphCurrPicPoc`：场图的底场取 `[1]`，其余取 `[0]`。
- `num_ref_idx_l0_active_minus1`、`num_ref_idx_l1_active_minus1`：取 PPS 的 `num_ref_idx_l0/l1_default_active_minus1`，不取片头覆盖后的值 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:146-147][参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:176-177]。硬件自己解片头，片头的覆盖与场图的有效个数由硬件从这一缺省值推；片头的覆盖值留在 `VPH_SLICE` 里，只用于跳过权重表。
- POC 类型 1 的底场图：`BottomFieldOrderCnt = expectedPicOrderCnt + offset_for_top_to_bottom_field + delta_pic_order_cnt[0]`（H.264 第 8.2.1.2 节）[参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c:148-150][参考: ext-src/ffmpeg-libavcodec/libavcodec/h264_parse.c:339-340]。
- 长期参考与不存在帧：长期参考的 `AssociatedFlag` 置位、`FrameNumList` 填 `LongTermFrameIdx`；短期参考与 frame_num 跳号生成的不存在帧填 `frame_num` [SDK: um\dxva.h:768-769][参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:71-83]。不存在帧（H.264 第 8.2.5.2 节）在 `RefFrameList` 里占一项、置 `NonExistingFrameFlags` 的对应位、`FieldOrderCntList` 两项填 0，`FrameNumList` 填它自己的 `frame_num`：库把短期参考的这一项换成 `FrameNumWrap`，写 0 会与 frame_num 为 0 的参考同号 [参考: docs/video/decode-regs/h264/reference.md:151-156]。
- 一帧的两场长期位不同（MMCO 作用于单个场的中间态）：DXVA 每帧只有一个 `AssociatedFlag`，取法照 FFmpeg 的按帧取值——任一场是长期参考就置位、`FrameNumList` 填 `LongTermFrameIdx` [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:71-83]。解码方另写一行 `INFO <段名>: h264: decode index <n>: frame_num <f> has one long-term and one short-term field`：这一行是开发板上该帧 MD5 不符时的线索。
- 参考表取这一张图像的标记之前的参考 DPB：第 8.2.4 节的参考表初始化在 8.2.5 节的标记之前，因此本张标记时（滑动窗口或 MMCO）移走的帧仍在这一张的表里，下一张才不再出现。

表面号（`CurrPic.Index7Bits`）：

| 路径 | 取法 |
|---|---|
| `-h264 -file` | 场对的第二场取第一场的号；其余由 `VcfH264PickSurface`（`vdecprobe_confbuild.h`，经伞头 `vdecprobe_conffile.h` 包含）取最小的、不在这一子段参考 DPB 里、也不被尚未输出的帧占着的号 |
| `-scan` | 与 `-h264 -file` 相同：先按 `VcfH264FieldInfo`、`VcfH264Units` 把各图并成输出帧（`VcfH264PairsBuild`），再由 `VcfH264ScanSurface` 取号；扫描不输出，没有"尚未输出"一项。找不到空号时扫描记 `error`，原因写解码序号、DPB 项数与表面数 |
| `-dump` | 段里的各帧依次编号；内置 H.264 段都是帧编码，帧数不超过表面数，号不会与 DPB 里的参考相同 |

原因：真实驱动不把仍被参考的表面当作输出；表面号与 DPB 里的某个参考相同时，库把那个参考当成当前帧，写 POC 高位（reg200～203）的 3。场对的两场写同一块表面，DPB 才能把 IDR 帧的 IDR 顶场与非 IDR 底场并成一项（`VcfH264MergeFieldPair` 要求两场的表面号相同）；拆成两项时此后所有参考的下标都多 1。

表面表的 `FieldCoded`：`-h264 -file` 与 `-scan` 在每张图送库之前把表面表里本张图那一项写成本张的 `field_pic_flag`，`ColmvValid` 不变；库把参考的 field 位（reg099～102 的 bit0）取自这一项。`-dump` 的表面表全写 0：内置 H.264 段没有场图。

## VP9 的段树与段预测概率

`-dump`、`-vp9 -file`、`-scan`、各 `-d3d11dec` 与 `-d3d9dec` 的 VP9 项都经 `vdecprobe_vp9.h` 的 `Vpp9FrameBuild` 填 `DXVA_PicParams_VP9.stVP9Segments` 的 `tree_probs`（7 个）与 `pred_probs`（3 个），两组是跨帧状态 `VPP9_STATE` 的一部分，填法照 libvpx、FFmpeg 与 MPP：

- 段功能打开且 `update_map` 为 1 的帧取本帧非压缩头解出的值，没写的项取 255；`temporal_update` 为 0 时三个预测概率都取 255。取到的值存回跨帧状态 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:1343-1358][参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:750-773]。
- 其余帧（段功能关闭，或 `update_map` 为 0）沿用跨帧状态里最近一次的值，不填 0。FFmpeg 把两组留在跨帧的头结构里、填 DXVA 时原样取 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:723-732][参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_vp9.c:128-134]；MPP 同样原样填 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:1281-1288]。
- 关键帧、只帧内帧与容错帧不复位这两组：libvpx 的 `vp9_setup_past_independence` 只清段特性，不动两组概率 [参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:424-450]。段特性、`abs_delta` 与两组环路滤波 delta 照旧在这些帧复位。
- 初值 0：三者的解码上下文都按清零分配（MPP 的 `VP9Context` 用 `mpp_calloc` 分配 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:278]），码流第一次带值之前的帧两组都是 0。这些帧段功能关闭或 `update_map` 为 0，硬件不按这两组解段号，取值不影响解码 [推断]。

库把两组原样写进差分表（帧内布局第 320、323 字节，帧间布局第 368、371 字节，见 `docs/video/decode-regs/vp9/reference.md` 第 5 节）。

## `-dump`：固定假地址与 C 数组

`-dump` 不建设备、不建上下文、不提交任何作业，也不调用 Escape：它只在 CPU 上生成码流、解析、调寄存器库出写表。地址一律从 `0x20000000` 起，按 4 KiB 页排：码流、私有表、行缓冲各一段，每个表面一段（亮度数据之后按 128 字节对齐放 colmv）。`0x20000000` 在开发板的进程预留区 `[0x200000, 0x10200000)` 之外、`0xFFE00000` 之下，库的本地核对能通过；传进库的预留区是开发板实测的 `0x200000` 起 `0x10000000` 字节。假地址只用于让写表里的值与电脑上的库单测一致，不代表任何真实分配。

每帧打印 `DUMP` 行：尺寸、`frame_num`、POC、IDR 与片类型、片数、几个编码标志、当前表面与参考表、缩放表、每片的偏移与长度，最后是写表条数、地址条数与每一条的 `reg`、`flags`、`value`。每帧另有一行 `TEST dump-<段>-<帧>`，库拒绝或布局不成立时判 FAIL。

VP8 与 JPEG 照同一套写法：一行摘要写帧头读数或图像读数、写表条数与整张写表的 CRC32（VP8 的摘要另有地址条数），库接受之后另写一行 `entries=`/`addresses=` 与逐条 `entry`，行形与 MPEG 部分逐字相同。JPEG 一张图一个作业，逐条行的帧号恒为 0。摘要行保留：它带着 CRC32 与帧头读数，探针文档与别的读者按它核对整张写表；逐条行只供对照台逐寄存器比较。

`-dump -c <文件>` 把同样的内容写成 C 数组，供电脑上的寄存器库单测重建这一帧的输入：每段的假地址（`stream_gpu`、`priv_gpu`、`rcb_gpu`、每块表面的亮度与 colmv 地址）、每帧排好的码流长度、写表条数、`DXVA_PicParams_H264`、`DXVA_Qmatrix_H264`、`DXVA_Slice_H264_Short`（位置按这一帧自己的码流计）、整张 `RKG_VID_SUB_PRIV` 与 SPS/PPS 的第一格。数组以字节形式写出，测试按 `sizeof` 重组成结构，因此不依赖编译器的字段次序。生成的文件就是寄存器库的 `src/rockchip/vcodec/vcodec_h264_vectors_data.h`，文件头与头文件保护宏与之相同，可以原样覆盖。

VP9 各段照同一套假地址出写表：码流、上下文块、段图块、行缓冲块、每帧块各一段，十块表面各一段（数据区之后按 128 字节对齐放 colmv），行距与对齐高度按段的尺寸与位深取探针对 VP9 输出的选法。每帧的 `DUMP` 行写 DXVA 的关键字段、片控制的长度、写表条数、地址条数与每一条；`-dump -c` 另把 VP9 的三段写进与 `-c` 文件同目录的 `vcodec_vp9_vectors_data.h`：每段一处地址与各块大小的常量、每帧的码流长度与 `show_existing` 标志（全部帧各占一位），以及每个提交帧的 `DXVA_PicParams_VP9`、`DXVA_Slice_VPx_Short`、每帧块里库写出的差分表（8192 字节）、整张写表与库的出参（上下文号、读上下文还是缺省表、段图轮换、缺失参考位图）。这个文件就是寄存器库的 `src/rockchip/vcodec/vcodec_vp9_vectors_data.h`，文件头与头文件保护宏与之相同，可以原样覆盖；数组的内容与意义逐项列在 [reference.md](reference.md) 第 4 节。

HEVC 各段照同一套假地址出写表：码流、私有表、行缓冲各一段，十七块表面（每块数据区之后按 128 字节对齐放它自己的 colmv）各一段；行距 = `align(字节宽, 256) | 256`（8 位为宽，10 位为 `ceil(宽 × 10 / 8)`），对齐高度 = `align(高, 64)`。每帧的 `DUMP` 行写可见与编码尺寸、CTB、位深、`DXVA_PicParams_HEVC` 的关键字段与参考表、`DXVA_Qmatrix_HEVC` 的各表、每片的偏移与长度、写表条数、地址条数与每一条，最后一行是私有表三段（SPS/PPS、参考集、缩放表）的 CRC32。`-dump -c` 另把三段写进与 `-c` 文件同目录的 `vcodec_hevc_vectors_data.h`：每段的地址、各块大小与尺寸常量，每帧的码流长度与字节（`stream_off` 与 `stream_data`）、`DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC` 与有没有量化矩阵、片表、私有表三段、整张写表与库的出参。这个文件就是寄存器库的 `src/rockchip/vcodec/vcodec_hevc_vectors_data.h`，可以原样覆盖；数组逐项列在 [reference.md](reference.md) 第 7 节。三段共 22 帧（8 + 8 + 6）。

AV1 各段照同一套假地址出写表：码流、解码器级块、每作业块各一段，十块内部参考表面与十块后处理器输出各一段；行距 = `align(宽 × 位深 / 8, 16)`（8 位为宽，10 位为宽 × 2），对齐高度 = `align(高, 8)`。每帧的 `DUMP` 行写 `DXVA_PicParams_AV1` 的关键字段与参考表、`DXVA_Tile_AV1` 表、写表条数、地址条数、库的出参，再是每一条的 `reg`、`flags`、`value`。`-dump -c` 另把八段写进与 `-c` 文件同目录的 `vcodec_av1_vectors_data.h`：每段的地址、各块大小与尺寸常量，每一项是否提交与所指表面，每个提交帧的 tile 数据、`DXVA_PicParams_AV1`、tile 表、CDF 输入表、整张写表与库的出参。这个文件就是寄存器库的 `src/rockchip/vcodec/vcodec_av1_vectors_data.h`，可以原样覆盖；数组逐项列在 [reference.md](reference.md) 第 9 节。八段共 36 个提交帧（42 项，其中 6 个 `show_existing_frame`）。这里不解码，CDF 输出表按输入表原样填，相当于硬件没有更新 CDF：帧间帧的 CDF 输入表因此是 primary ref 那一帧的副本，走的是板上同一条 prepare/finish 路径。

`-dump` 另给 `-mem` 时，同一次运行多写两类行：每段先写块图（`DUMPMAP`），每个提交帧再写它的私有表（`DUMPMEM`）。`-mem` 只与 `-dump` 同给（可另加 `-c`）；单给、与 `-dump` 之外的组同给、或与 `-vp9-regs` 同给都按用法错误写一行原因，退出码 64。`-vp9-regs` 用文本替换 VP9 关键帧的写表并重定位地址，这时打印的块图与表描述的不是探针自己用的缓冲；`-mem` 与 `-vp9-regs` 互斥。表的内容不进缺省输出，`-dump` 的读者不受影响：不带 `-mem` 时输出逐字节不变，带 `-c` 时生成的四个数据文件与不带 `-mem` 时逐字节相同。数据文件头里的生成命令因此写固定形式（不抄调用给的路径），换机器、换工作树或加 `-mem` 时头文件内容不变。块名、表名、寄存器、长度与行形见 [reference.md](reference.md) 的"`-dump -mem` 的块图与表"一节。

## `-save`

`-save <目录>` 只在输出比对失败时写文件：把该帧当前表面按打包的 NV12（行距等于宽度，亮度在前、色度在后）写成 `<目录>\<TEST 名>.nv12`，并在 `INFO` 里写出路径。文件是硬件写出的原样数据，供拉回电脑与期望值逐字节对照；I_PCM 不同多为行距或色度起点，MF 向量只有个别块不同多为参考表或 POC。没有被单元写过的区域是提交前填的 `0xCD`。目录在启动时建一次。`-vp9` 与 `-hevc` 组的文件名是段名与帧号（`<段名>-<帧号>.nv12`）；10 位段先把 RK 紧凑 10 位拆成 16 位样值（与算 CRC 的拼法相同）、按 16 位小端写成 P010 的排法，扩展名 `.p010`，与参照解码器解出的 P010 同口径。`-av1` 组同样按段名与帧号命名，10 位的后处理器输出本身就是 P010（16 位样值、10 位在高端），原样写成 `.p010`，不做紧凑 10 位的拆包；`show_existing_frame` 所指表面比对失败时也按同一名字写出。

## `-fault`：页错误与硬件超时

三个用例都用 176×144 的 I_PCM 关键帧，它们要判的是故障路径，不是解码结果：

- `fault_badaddr`：当前表面的亮度与 colmv 地址改成一个映射范围内、`0xE02 PT_WALK` 核实没有映射的地址。地址按下面"找没有映射的地址"一节取；库的本地核对仍通过（不在本进程预留区、低于 `0xFFE00000`）。其余各块都已驻留并核对过页表（"驻留与页表核对"）。这一笔要被安全地拒掉，两种受理方式都算通过：单元在这个地址上出页错误（写访问），驱动复位视频引擎并上报（页面与复位路径见 `docs/video/iommu/page-faults/testing.md` 第 4～6 条）；或者驱动在提交入口就拒收（原因码 12，`RKG_VID_REJ_IOVA_MAP`，`W vdec: submit … refused: … iova … has no mapping in the process's … page table`），单元没有读到那一页、没有页错误行也没有复位，只有拒绝计数加 1——当前驱动走后者，真实页错误改由 `-etwfault` 的越页短输出制造（见下一节），不再靠一个没有映射的地址从用户态达到。页错误那一路要等监视栅栏到点，再等 `vdec: engine reset (…) done:`（上限 3 秒）；系统收到页错误上报之后把这个设备置为出错，因此随后拆掉命令缓冲、上下文、设备与全部解码缓冲，按原适配器重建设备与上下文，再解一帧并逐字节比对。
- `fault_badaddr_again`：同一序列再一次。中断侧对"同一组、同一原因"只写第一行；去重标志 `IrqMmuShown` 在 `GPU_VIDEO`（`GPU_DEVICE.Vid` 指向，与适配器同生命周期）里、是设备（适配器）级的，设备重建（`D3DKMTDestroyDevice`/`CreateDevice`）不清除，因此一次 GPU 设备启动之内只有第一处页错误写 `first time` 行，第二个用例只加计数。判定看整轮日志（`Run`），把 `video: group … first time, later ones are only counted` 行按 (组号, 读或写) 各数一遍：整轮里同一 (组号, 读或写) 只有一行，超过一行判失败。整轮里一行也没有时（同一次设备启动之内先前运行或别的进程已经写过这一行），往前查本次运行开始之前的日志：组号与读写取自本次运行里驱动写的那一行 `E vdec: page fault group …`，在本次运行的第一条日志（`A->LogStart`）之前找最后一个 `I start device: rk3588gpu` 行，再在它之后找同一 (组号, 读或写) 的 `first time` 行。找到判通过，另写一行 `INFO` 引出那一行；有设备启动行而其后没有判失败，原因里写那一行；没有设备启动行时记 `SKIP`——日志不够早或读不到，查不到时不能断定驱动没有写。两次都在提交入口被拒收时整轮没有任何页错误中断行，这一项改由 `g_faultRefused >= 2` 一支写一行 `INFO`（both frames were refused at the submit check）后判通过；拒绝行本身被日志环冲掉（`g_faultRefused` 不到 2）时按上面"往前查"的规则取不到页错误行，记 `SKIP`。日志经 0x801 GET_LOG 从环里最老的内容读到本次运行的第一条，覆盖范围与落盘文件相同（最近的 2 MiB）；环已把这一段整段覆盖时读到 0 字节，按没有设备启动行记 `SKIP`。
- `fault_hwtimeout`：写表把 reg32（`0x080`）写 1。驱动在提交入口把低于每作业预算的 reg032 抬到下限（`RKG_VID_JOB_TMO_FLOOR_US` = 1.0 s，软件预算 1.2 s，编译期断言 Floor < 预算 < TDR 假设 2 s；`driver/video_rst_calc.h` 的 `RkgVidJobTmoClamp`/`RkgVidJobTmoFloor`），因此 1 个计数已经不能把作业掐断：作业应判 `done`、单元不复位，`INFO` 写完成行或失败行里的判定名（两者都没有时按 `0xE08` 的 `fail`/`timeout` 增量取名）。判定为 `done` 时另找驱动启动作业时写的 `reg032 (the core's own hardware timeout threshold) caller 0x00000001 / used 0x…, floor 0x…: raised to the floor` 一行，把它引出来（这一行只对引擎前几个作业写，日志环可能已经冲掉，读不到时以 `done` 为准）。判定为 `fail`/`timeout` 说明下限没有生效，这一项 FAIL；那种情形下仍等 `vdec: engine reset (...) done`（上限 10 秒）。之后重建设备与上下文，再解一帧。

每次重建设备与上下文都重新建命令缓冲；解码缓冲属于旧设备，重建之前先拆掉。`-fault` 的三项合起来不到一分钟，也不在缺省组里。

## `-etwfault`：真实 IOMMU 写页错与硬件看门狗超时

`-fault` 走过的两条路径在当前驱动下都不产生硬件中断：没有映射的地址在提交入口按原因码 12 被拒收，reg32 写 1 被抬到 1.0 s 下限之后作业正常完成。三条视频 ETW 事件（`VideoMmuFault`、`VideoJobFailed`、`VideoEngineReset`）因此需要另一组能过全部入口检查、直达 VDPU381 的故障源。`-etwfault` 单独运行、与 `-fault` 互斥（同给时按用法错误退出，退出码 64），不进缺省组；两项各写一行 `TEST`。

- `etwfault_pageshort`（用例 A）：`VpdDecInit` 建好 176×144 的缓冲之后，在 `D->MinAddress` 起建一块**只有一页、没有护栏**的驻留分配（`VpOnePageBlockCreate`：`RKG_ALLOC_PRIV2` 的 `Size` = 4096、`MapGpuVirtualAddress` 只映射 1 页；它排在已有块之后，紧邻的下一页因此在空闲区里没有映射）。用 `0xE02` 走 `ShortLuma` 与 `ShortLuma + 0x1000` 两页，`VpEtwFaultShortPlan` 要求前者判"有映射"、后者判"没有映射"（判读用 `VpPtJudge`）；首地址按 4 KiB 对齐，天然满足单元对亮度地址的 256 字节要求。随后只把当前表面的 `LumaGpu` 改成 `ShortLuma`，`ColmvGpu` 保持原有效地址，其余块都不动：驱动的提交核对 `RkgVidShadUnmapped → RkgVidShadMapped` 只查写表里地址的首地址那一页，这一笔因此过全部入口检查。一帧 41,472 字节（约 11 页）写到第一页之外时 IOMMU 报写页错；判定要求页错误行带本进程号、是写访问、地址落在 `[ShortLuma + 0x1000, ShortLuma + 表面的数据长度)`，`0xE08` 的 `fail` 增量 +1，复位行是 `vdec: engine reset (page fault) done`（上限 15 秒）。之后拆掉旧设备上的全部块、重建设备与上下文、再解一帧同一 I_PCM 关键帧逐字节比对。
- `etwfault_slicetype`（用例 B）：在向量的 `main` 段（320×240）第 0 帧的排好码流里找 `00 00 01 65`，把后面那个片头首字节 `0x88`（`first_mb_in_slice` 0 加 `slice_type` 7）改成 `0x8B`（`slice_type` 10，没有定义）；`VpEtwFaultBadSlice` 只改这一个字节，片表与其余字节不动。reg32 传 1，驱动在启动时按 `RkgVidJobTmoClamp` 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`；软件预算 1.2 s、TDR 假设 2 s，Floor < 预算 < TDR）。单元看门狗在 1.0 s 置 `0x380` 的 bit5 结束作业；判定要求失败行判定名为 `timeout`、`0x380` 有 bit5、`0xE08` 的 `fail` 增量 +1 而 `timeout` 计数不变（后者区分的是 1.2 s 软件预算那一条路：它写 `timed out after … us`，不发 `VideoJobFailed`）、硬件超时归属行里的实测时间在 0.9～1.2 s 之间、复位行是 `vdec: engine reset (decoder error) done`。之后同样重建设备并解一帧 176×144 I_PCM 逐字节比对。

### 找没有映射的地址

`-fault`、`-av1fault`、`-mcorefault`、`-rga3fault` 与 `-iep2fault` 的肇事地址都由同一个函数取：`vdecprobe_fault.h` 的 `VpFindUnmapped`，判读与查找是它调用的纯函数 `VpPtJudge` 与 `VpUnmappedScan`（在 `vdecprobe_judge.h`），主机单测直接调这两个函数。

- 范围：`[MinAddress, 0xFFE00000)`，`MinAddress` 是本进程预留区的末端。从 `0xFFE00000` 下方第一个 2 MiB（`0xFFC00000`）起向下按 2 MiB 逐个试，最多 64 个。这一段在映射范围内，作业访问它时库的本地核对仍通过（不在预留区、低于 `0xFFE00000`）。
- 每个地址发一次 `0xE02 PT_WALK`，按出参判读（标志位与各字段的含义见 [诊断 Escape 的参考](../../../kmd/diagnostics/diag-escapes/reference.md) 的 `0xE02 PT_WALK` 一节；驱动从根表起逐级读描述符，遇到无效项或块描述符就停，`levels` 是实际读了几级，只有第 4 级的页描述符有效时置 `MAPPED`）：

| 出参 | 判读 | 原因 |
|---|---|---|
| `flags` 没有 `0x001`（有根表），或 `levels` 为 0 | 判不了 | 驱动还不知道本进程的根表，没有走表；根表在本进程第一次有映射执行之后才记下 |
| `flags` 有 `0x020`（读失败）或 `0x002`（在预留区） | 判不了 | 读失败之后的项无效；预留区由内核自己映射，不是作业能用的地址 |
| `flags` 有 `0x040`（`MAPPED`） | 有映射 | 叶描述符有效 |
| `levels` 为 1～3，最后读到的描述符 bit0 为 1 | 有映射 | 那是上级的块描述符，整段已映射 |
| 其余 | 没有映射 | 最后读到的描述符无效，作业访问它会出页错误 |

- 判"没有映射"的第一个地址就是肇事地址；"有映射"与"判不了"的都不选，接着试下一个。`0xE02` 发不出去（管理级码，没有提升权限）时停下，后面的地址同样发不出去。
- 结论写一行 `INFO`：找到时写地址、它的 `root`、`flags`、`levels` 与四级描述符、上方有映射与判不了的个数；找不到时写试了几个、有映射与判不了各几个、最后一次的 `root`、`flags` 与 `levels`，`levels` 为 0 时另写"根表还不知道"。
- 调用的次序：各组在本进程的全部块都映射、驻留并核对过页表之后才调它（"驻留与页表核对"一节的第 4 步）。在这之前调，根表还不知道，每个地址都判不了。开发板实测：映射任何块之前走 `0xFFC00000` 读到 `root 0`、`levels 0`、`flags 0`；块映射之后走块内地址读到 `levels 4`、`flags 0xc9`（`0x080` 根表是观察值、`0x040`、`0x008`、`0x001`）。

## `-enginetdr`：系统的引擎复位路径

`-fault` 与 `-av1fault` 造出的错误都由驱动当场复位，系统的单引擎复位 `DxgkDdiResetEngine` 不会被调用。`-enginetdr` 一项 `enginetdr` 请系统模拟一次节点 1 的引擎超时，系统走与真实超时相同的复位次序，经 `DxgkDdiResetEngine` 进驱动；这一项核对驱动在这条路上回给系统的中止栅栏号（`LastAbortedFenceId`），以及复位之后节点 1 还能解码。驱动侧的做法见[超时与单引擎复位的设计](../../engine/engine-reset/design.md)。

### 转义与调用条件

转义是 `D3DKMTEscape`，`Type = D3DKMT_ESCAPE_TDRDBGCTRL`（2），数据是 `D3DKMT_TDRDBGCTRL_ESCAPE`（8 字节），`TdrControl = D3DKMT_TDRDBGCTRLTYPE_ENGINETDR`（8，头文件的注释是 "Simulate an engine TDR"），`NodeOrdinal = 1`。定义在 WDK 的 `shared/d3dkmthk.h`。

| 条件 | 本组的取法 | 依据 |
|---|---|---|
| `hAdapter` | 本驱动适配器的 KMT 句柄 | `D3DKMT_ESCAPE.hAdapter` 的注释是 "in: adapter handle" |
| `hDevice`、`hContext` | 都传 0 | 头文件把两者标为 `[Optional]`。这个转义要不要设备，无参考；转义按适配器与节点序作用，推断不需要 |
| `Flags` | 全 0 | 无参考 |
| 权限 | 本程序以管理员运行（读日志本来就要求，见"以管理员运行"） | 无参考。系统是否另要求调试设置（例如 `TdrDebugMode`），同样无参考 |
| 节点空闲时 | 先在节点上排满作业再发 | 系统的复位次序第 4 步：取最后提交与最后完成的快照之后，硬件队列里没有包就直接退出，不调 `DxgkDdiResetEngine`（`ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md` 的 "Calling sequence to reset an engine"） |
| 次数 | 每次运行只发一次 | `TdrLimitCount`（缺省 5）是 `TdrLimitTime`（缺省 60 秒）之内系统允许的超时恢复次数，超过时系统不再恢复（`tdr-registry-keys.md`） |

转义被拒（返回码不是 `STATUS_SUCCESS`）时这一项记 `SKIP` 并写出返回码，不记 `FAIL`：被拒说明系统没有受理模拟的超时，与驱动无关。

### 流程

1. 1920×1080 的 I_PCM 关键帧准备一次（`VpdDecFramePrep`），同一份写表不等完成、连续提交 32 次（`VpdDecFrameSend`，每次把监视栅栏信号到下一个值）。一帧要读约 3 MiB 码流，比 176×144 一帧长得多；连续的整段让转义到达时节点上仍有正在执行与排队的作业。帧数与尺寸是按这个目的选的推断值，没有实测的下限。
2. 发一次转义，写一行 `INFO` 带返回码。被拒时等最后一帧的栅栏，记 `SKIP`，到此为止。
3. 读日志，等驱动的结论行 `tdr: ResetEngine node 1 (video …): last aborted fence <n>, …`（上限 10 秒，大于 `TdrDelay` 缺省 2 秒与 `TdrDdiDelay` 缺省 5 秒之和）。读出中止栅栏号，再取复位的第一行之前、本进程的作业完成行 `vdec: job <n> done (…)` 里最大的栅栏号，按 32 位回绕比较：中止栅栏号小于它时判失败（系统对这种返回判 0x119，见上表那份文档的第 8 步）。完成行只在 GPU 设备启动之后的前 64 个作业写（"完成行按前 64 次限次"），没有完成行时只写一行 `INFO`、不比较；GPU 设备重启之后第一次运行时，这 32 帧都在前 64 个作业里。日志的判读是纯函数 `VpEtdrScan`，主机单测直接调它。
4. 等最后一帧的栅栏（上限 5 秒，只记录：被复位中止的帧不会完成），然后拆掉解码缓冲，重建设备、节点 1 的上下文与命令缓冲（系统把被中止作业所属的设备置为出错），再解一帧同一关键帧，五条判据与输出逐字节比对照 `-pcm`。

判 `PASS` 要四件都成立：转义被受理、结论行出现并读得出中止栅栏号、中止栅栏号不小于复位之前的最后完成值（有完成行时）、重建之后那一帧通过。结论行没有出现时判失败，原因里写排了几帧、之后出现了几行完成行：完成行与排的帧数相同说明转义到达时作业已经做完，系统没有可复位的包。

## 两核组：两台设备与重复提交先手段

`-mcore` 与 `-mcorefault` 两组判的是节点 1 的两个解码引擎（vdec0 与 vdec1）的分派、隔离与故障复位。两组都开两台设备（A 与 B），各建一个节点 1 的视频上下文与一份解码缓冲；只经 A 读日志。两台设备在同一适配器上：B 按 A 的适配器 LUID 再打开一次，各自建设备、上下文、命令缓冲与解码缓冲，组末按现有的次序拆掉。用两台设备的原因是页错误上报之后系统把肇事的整台设备置为出错（`vdecprobe_dec.h` 的 `VPD_NT_GPU_EXCEPTION` 说明），另一个上下文只有在另一台设备上才能证明隔离。

### 计划与分派

一次运行有两个上下文，各解一段码流。先手（`Order` 的第一个上下文）的整段先准备好，再按帧次序重复提交若干遍；后手的整段只提交一遍。先手提交的遍数是"提交数不少于 `-mcorelead` 个作业"的最少遍数（缺省 64，见 `reference.md` 第 13 节），至少一遍。

驱动按[两核调度的分派规则](../../engine/multicore/design.md)选引擎：上下文在驱动里的在途数不为 0 时进它绑定的引擎；为 0 时进队列较浅的引擎，相等取主引擎。系统交给一个视频节点的在途作业最多 2 个（`VIDEO_STATE` 的 `node_inflight_max`，开发板实测），探针一次交出的作业其余在系统里排队；作业很短（开发板实测一帧约 83～157 µs），而一帧的准备一半约 12 ms（按开发板内核日志里两次提交的时刻推出）：一帧一提交时后手第一次提交之前先手的作业早已做完，因此先手按作业数重复提交，使后手提交时引擎 0 的队列仍占着。两个上下文用哪个核在运行中会互换（开发板实测同一命令两次运行的分派不同），探针看不到每个作业落在哪个核，因此 `dispatch` 一项不判两个引擎各自的精确值，改判分派规则在两个上下文同时提交时必然成立、又能由 `VIDEO_STATE` 读出的三条（见"按次运行的判定"）；计划给出的两列期望启动数只写进 `INFO` 行。

六次运行的段与次序：

| 运行 | A 的段（帧数） | B 的段（帧数） | 次序 | 先手遍数 | 引擎 0 启动 | 引擎 1 启动 |
|---|---|---|---|---|---|---|
| 1 | `main`（3） | `high`（3） | `AB` | 22 | 66 | 3 |
| 2 | `main`（3） | `high`（3） | `BA` | 22 | 66 | 3 |
| 3 | `baseline`（3） | `main-b`（4） | `AB` | 22 | 66 | 4 |
| 4 | `hevc-main-320x240`（8） | `hevc-main-1280x720`（8） | `AB` | 8 | 64 | 8 |
| 5 | `hevc-main-320x240`（8） | `hevc-main-1280x720`（8） | `BA` | 8 | 64 | 8 |
| 6 | `hevc-main10-320x240`（6） | `hevc-main-320x240`（8） | `AB` | 11 | 66 | 8 |

运行 2 与 5 把次序反过来，使每一段都在两个核上各解过一次；运行 3 与 6 的两段帧数不同，覆盖后手的段更长与先手的段更长两种情形。计划、前置判定、按次运行的判定、dispatch 与落核的判定与故障运行的判定都由 `vdecprobe_mcore.h` 的纯函数（`VpmSchedule`、`VpmLeadPasses`、`VpmSurfacesUnique`、`VpmPrecheck`、`VpmRunVerdict`、`VpmDispatchVerdict`、`VpmLandingFromState`、`VpmFaultVerdict`、`VpmPollExpired`、`VpmLeadQueuesMain`）计算，电脑上的单测用参考脚本与开发板实测给出的数字核对；纯函数按共享头的字段名取读数，不按偏移取。

### 帧函数的准备与提交

一帧的提交拆成两半：准备一半是 `VpdDecFramePrep`、`VpdhFramePrep`，提交一半是 `VpdDecFrameSend`、`VpdhFrameSend`。准备一半拷码流、填当前输出面与护栏、让库出写表，不提交、不读 `0xE08`；提交一半提交写表、把监视栅栏信号到下一个值。`VpdDecFrameBegin`、`VpdhFrameBegin` 依次调用这两半，中间按按帧标志读一次 `0xE08` 并把本步的日志段清零，读数的次序、日志行与返回值与拆开之前相同。单次解码的调用点（`VpdDecFrame`、`VpdhFrame`、`VpdhFrameTest` 等）仍调 `…FrameBegin`。

两核组为每个上下文的每一帧各建一块码流与一块私有表，大小与标签照主解码缓冲的那一块；建好时把主缓冲的私有表整块复制过去，初始化时写下的表因此不丢。每帧用一份解码缓冲的副本，只换这两块，表面池、表面表、行缓冲与栅栏仍用主缓冲的。每次提交之前把副本的栅栏值与主缓冲对齐，提交之后写回主缓冲，先手的各遍因此各拿一个新值。写好的一份写表、码流与私有表在先手的各遍里重复提交：每一遍从 IDR 开始、内容相同、在同一个核上依次执行，最后一遍写出的输出就是这一段的输出。

两半各带一个按帧判计数的标志。为 1 时照原有各组在提交之前读一次 `0xE08`、提交之后读日志找作业完成行、判 "失败与超时没有增加且 `0x380` 有完成位"。为 0 时（两核组）这三件都不做，只判提交返回、栅栏到点、输出与护栏：两个上下文的作业交错时，计数增量、`Last`（只有 vdec0 的 `0x380` 读数）与完成行（同一进程号）都不能归到某一帧。

### 按次运行的判定

每次运行前后各读一次 `VIDEO_STATE` 第 6 版的 392 字节读数，按三项判：

- `errors`：`Fail`、`Timeout`、`Vd1Fail`、`Vd1Timeout`、`Vd1Fault`、`Vd1Reset` 六项的增量都为 0。增量按 32 位无符号相减，计数从驱动加载起累计、可能回绕。
- `dispatch`：三条同时成立（`VpmDispatchVerdict`，按次序判，第一条不成立即停）：`Start`（vdec0 自己的启动数）与 `Vd1Start`（vdec1 的启动数）的增量之和等于本次运行提交的作业数；两个引擎的启动增量都不小于 1；`DecMcPairStart` 的增量不小于 1。第一条是这次提交的作业都启动了，第二条是两个引擎都分到了作业，第三条是分派规则下两个引擎曾同时执行。不成立时 `FAIL` 行写出不成立的那一条与两个引擎各自的增量；两个引擎各自增量的精确分派不由驱动决定，不再判。
- `pair`：`DecMcPairStart`（一个引擎开始执行时另一个引擎正在执行）的增量不小于 1。

`DecMcNodeInflightMax`、`DecMcOrderHeld` 的增量与 `DecMcOrderHeldMax` 只写一行 `INFO`，不判。本次运行的日志段里本进程不应有 `timed out`、`page fault`、`engine reset (` 三种行，出现时 `errors` 判失败并写出该行。

前置判定先于六次运行：读数版本不到 6 或长度不到 392 字节时整组 `SKIP`（旧驱动没有 vdec1 与两核调度的字段）；`Vd1Node` 为 0 时整组 `SKIP`（`VideoDec1` 为 0，或 vdec1 没有起来）；`Vd1Node` 与 `VdecNode` 不同时整组 `FAIL`（两个引擎不在同一节点，分派规则不成立）。

### 运行的流程

组入口先读一次 `VIDEO_STATE` 做前置判定；判定为 `SKIP` 时整组只写一行 `TEST mcore SKIP` 与原因，不打开 B。通过之后按 A 的适配器 LUID 再打开一份适配器与设备（B，堆上分配：`APP` 里含 2 MiB 的日志缓冲），建设备、节点 1 的视频上下文与命令缓冲。每台设备各建本次运行那一份解码缓冲；日志与 `VIDEO_STATE` 只经 A 读。

一次运行：H.264 的两段先经 `VpVectorPrepare` 解成计划（DXVA 结构与每帧码流从这里取），两台设备按这一段的尺寸与帧数各建一份解码缓冲；HEVC 用 `VpdhDecInit` 按段建。随后准备两个上下文的全部帧（每帧的两块缓冲、写表），读一次 `VIDEO_STATE`，连续提交先手整段 `Plan.Passes` 遍，再连续提交后手一遍；等后手最后一帧与先手最后一次提交的栅栏之后逐帧读输出、算 CRC32 与查护栏（先手只判最后一遍），结束时读本次运行的日志段与第二次 `VIDEO_STATE` 判三项，然后拆掉每帧的缓冲与两份解码缓冲。运行中另写一行 `INFO` 给出先手提交的总时长、后手第一次提交距先手最后一次提交的时长与 `DecMcNodeInflightMax`，`dispatch` 失败时据此调 `-mcorelead`。

某一帧提交回 `0xC01E0200`（系统已把设备置为出错）时，这一段的余下帧不再提交、各写一行 `FAIL` 写明原因；准备阶段放弃的上下文整段不提交，每帧写一行 `FAIL` 指向准备阶段的 `INFO` 行。下一次运行开始之前把出错的那台设备按 `VpDeviceRebuild` 重建，重建之前先拆掉它在旧设备上的解码缓冲。

日志段只含本次运行的行：运行开始时先把此前的文本读掉并清零 `Run`，运行结束时 `StepRead` 读入的就是这一次的提交行与失败行；本次运行里出现 `timed out`、`page fault`、`engine reset (` 三种行时 `errors` 判失败并写出那一行。`DecMcNodeInflightMax`、`DecMcOrderHeld` 的增量与 `DecMcOrderHeldMax` 只在一行 `INFO` 里给出读数。

六次运行全部完成之后拆 B（命令缓冲、上下文、设备、适配器，次序与 `main` 的收尾相同），并写一行 `INFO` 汇总两个引擎的启动数与 `DecMcPairStart` 的合计。

### 故障运行

`-mcorefault` 做两次故障运行（A = `main`、B = `high`，各 3 帧；坏帧是 A 的第 2 帧，帧号 1）：次序 `AB` 时坏帧进引擎 0（vdec0），次序 `BA` 时进引擎 1（vdec1）。坏帧的当前表面（`CurrPic.Index7Bits`）的亮度与 colmv 地址换成一个映射范围内、`0xE02 PT_WALK` 核实没有映射的地址，与 `-fault` 组的 `VpFindUnmapped`、`VpBadAddrFrame` 同一取法。这个地址在准备写表之前换掉（写表里带着输出地址），提交之后不再需要恢复表面项：表面表在每帧的副本里。

两次故障运行的提交次序按坏帧落在哪一侧分：

- 次序 `BA`（坏帧要落 vdec1）：先手 B 先提交第 0 帧，等它在主引擎上启动（`VIDEO_STATE` 的主引擎启动计数比交帧前多 1；紧循环读这一项，两次读之间只调 `SwitchToThread` 让出时间片，不让出固定时长，间隔由读取 `VIDEO_STATE` 的耗时决定，整体以 `QueryPerformanceCounter` 计，上限 200 ms），再把整段的其余各帧交完（第一遍从第 1 帧起，其后各遍全段，共 66 个作业）；后手 A（在途数 0）最后提交第 0 帧（好帧）与第 1 帧（坏帧），之后不再提交——A 的第 0 帧提交时主引擎的队列里排着 B 的作业、vdec1 空，按规则进 vdec1；坏帧提交时 A 的第 0 帧仍在途，留在 vdec1。轮询到 200 ms 还没有启动时照旧交完余下各帧并写一行 `INFO`：落核由页错误计数判出，落错时这一次运行重做。
- 次序 `AB`（坏帧要落 vdec0）：先手 A 只提交第 0 帧与第 1 帧（坏帧之后不再提交、不重复），后手 B 整段一遍。坏帧在两个核都空闲时提交，按规则取主引擎。B 落在哪个核不进判据。

次序 `BA` 先等到引导帧在轮询里出现启动增量、再把它整段的其余各帧交完，两个步骤都必要。分派规则按队列深度选引擎，作业完成后才出队：正在执行的作业仍在队首、仍计入队列深度。轮询读到 `Start` 增量时，引导帧已交给主引擎启动，它仍在队首、仍计入队列深度；坏帧分派之前那一帧完成并出队（轮询返回到分派之间还有提交路径的耗时）。引导帧只交 1 个时，交坏帧时主引擎的队列深度已回到 0，两个引擎的深度相等，按规则取主引擎，坏帧落回 vdec0（开发板实测：只交 1 个引导作业、等到轮询读到增量再交坏帧时，3 次运行共 9 次尝试全部落在 vdec0）。整段交完再交坏帧时，主引擎的队列里仍排着先手的作业：66 个 320×240 的作业每个约 83～157 µs，合计 5 ms 以上，而 66 个作业的提交在 1 ms 以内（开发板实测），A 的第 0 帧因此按规则进 vdec1。队列是否仍非空由纯函数 `VpmLeadQueuesMain` 按引导作业数、启动时长、一帧时长、提交间隔与坏帧提交的间隔计算：判据是坏帧提交时已提交的引导作业里还有没有未完成的，一个作业完成后才出队；三个时长取开发板上偏保守的一档（一帧 83 µs、启动 114 µs、提交间隔 11 µs），模型从启动计数出现增量起算每帧的完成（`Start` 在 `vidJobStart` 入口加一，此时还没有切页目录、没有写启动位，这个增量不是硬件开始执行的时刻），不含轮询返回之后到坏帧分派之间的耗时。

这是分派规则下能确定坏帧落核的唯一次序：主引擎一侧靠"两个核都空闲时先交坏帧"，第二引擎一侧靠"另一个上下文的帧先占住主引擎、坏帧所在上下文的在途数为 0"。

不用 `Sleep (1)` 等引导帧：这台电脑上它实测平均 15.37 ms（`timeBeginPeriod (1)` 之后 1.95 ms），而开发板上解一帧只要 83～157 µs，睡一次就跨过了引导帧的执行，醒来时主引擎的队列已由 1 变 0，坏帧按"队列一样深取主引擎"落回 vdec0，正是这条次序要避免的落错。引导帧只能取 H.264 段表里的段：本组两个上下文都按 H.264 计划准备（坏帧的输出地址也从 H.264 计划取），这张表只有 320×240 的四段，没有画面更大的 H.264 段（HEVC 段的 1280×720 只供两核组）。因此占住主引擎的办法是连续交多个 320×240 的作业，而不是换更大的帧；作业很短，单个引导帧的窗口不到一帧的时长，落错的那一次由落核判定与重试处理。

坏帧之后 A 不再提交，A 的余下帧不写 `TEST` 行（由 `bad` 一项说明）。次序 `AB` 时 B 的帧排在坏帧之后提交、完成也要等坏帧上报之后才上报，等它们时在帧上限之外再加复位上限（`VPD_FRAME_MS` + `VPD_RESET_WAIT_MS`）：先按帧上限等一次，再按复位上限轮询监视栅栏的 CPU 值，到点之后完成那一半的等待立即返回，总等待时间写回结果。次序 `BA` 时 B 的帧排在坏帧之前，按帧上限等。

提交之后先等后手最后一帧与先手最后一次提交的栅栏，再判坏帧、再判其余提交过的帧。坏帧只判两件：栅栏到点、驱动写出带本进程号的页错误行（`vdec: page fault group … pid …`，上限 3 秒）。判 `bad` 之前先判坏帧实际落在哪个核：`VIDEO_STATE` 第 6 版里只有 vdec1 一侧有页错误计数（`Vd1Fault`），vdec0 的页错误在驱动里只计数、不导出，因此按 vdec1 的增量推——坏帧的页错误行已出现时，`Vd1Fault` 增量为 0 落在 vdec0、为 1 落在 vdec1（`VpmLandingFromState`）。落错时这一次运行不写逐帧行，四项（`bad`、`other`、`isolation`、`recovery`）都记 `SKIP`、原因写实际的核与预期的核，等落错的那个引擎复位完成之后重做这一次运行，最多 3 次；3 次都落错时四项记 `FAIL`，原因同上加尝试次数。落对或判不了（页错误行没有出现）时按下面的四项判。运行前的读数读不到时 `Before` 全是 0，`Vd1Fault` 的绝对计数就被当成增量，坏帧恰在 vdec1 上、计数恰为 0 时会被判成 vdec0 并误判"落错"，因此这种情况一律按判不出处理——写一行 `INFO` 说明，不 `SKIP`、不重试，按四项各自的判据判（`isolation` 因增量取不到而失败，原因在读数读不到的 `INFO` 行里）。之后等执行坏帧那个引擎的复位完成一行（上限 10 秒，与 `-fault` 组的硬件超时同一上限；行首按引擎取，vdec0 与 vdec1 的行首见 `isolation` 一项），再拆掉每帧的缓冲与两份解码缓冲、按 `VpDeviceRebuild` 重建 A 的设备。B 的设备不重建：它的提交没有回 `0xC01E0200` 正是隔离的证据；只有它被置为出错时才重建。

每次故障运行四项，各写一行 `TEST` 和自己的原因：

- `bad`：坏帧的栅栏到点，且判成故障（页错误行出现）。
- `other`：B 的每帧通过、B 的提交没有回 `0xC01E0200`（它的设备没有被置为出错）。
- `isolation`：`Vd1Fault` 与 `Vd1Reset` 的增量在坏帧于 vdec1 时为 1、在 vdec0 时为 0；本次运行的日志段里复位行只出现在执行坏帧的那个引擎上。vdec0 的复位行行首是 `vdec: engine reset (`，vdec1 的是 `vdec: engine 3 (node 1): engine reset (`；vdec1 的行里 `engine reset (` 之前隔着 `engine 3 (node 1): `，不会命中 vdec0 的行首，两者按行首分得开。
- `recovery`：复位之后按 `-mcore` 的运行 1（`main`+`high`、次序 `AB`）再解一次，`errors`、`dispatch`、`pair` 三项都通过。

vdec0 段没有 `Fault` 与 `Reset` 计数，坏帧在 vdec0 时靠日志里的页错误行与复位行判，`Vd1Fault`、`Vd1Reset` 不变证明 vdec1 没有被牵连。四项各自按条件判、各写自己的原因；`VpmFaultVerdict` 按同一条件与次序给出整体的第一处失败，写进一行 `INFO`（整体判定与单项判据分开写，读一项失败时不必从整体结论反推是哪一项）。坏帧与 `other` 的帧按 `-mcore` 的逐帧名写出，名是 `mcorefault-<vdec0|vdec1>-<A|B><帧号>`；恢复运行的逐帧名是 `mcorefault-<vdec0|vdec1>-recovery-<A|B><帧号>`。

两项设计选择：

1. 坏帧放在 A 的第二帧而不是第一帧。第一帧是 IDR：坏帧之前两个核各已正常解完一帧，证明两核都在运行；故障发生在已经启动的上下文上，与 `-fault` 组相同。
2. 每次故障运行之后各做一次恢复运行（不是两次故障运行之后只做一次）。`recovery` 是每次故障运行的一项，用该次故障的复位现场判：坏帧在 vdec0 与在 vdec1 时，复位的是不同的引擎，复位之后两核正常分派的证据也各是一次。

## 以管理员运行

`0x801 GET_LOG` 与 `0xE02 PT_WALK` 的码表属性是管理级：调用要带 `hDevice`，且创建该设备的进程必须是 elevated 管理员进程。不带时驱动回 `RKGPU_ST_EACCES`，日志读不到、预留区也读不到：拒绝与空包两组失去判据，真实码流两组无法创建分配。因此 `log` 这一项前提不通过时四组都不执行，末行 `RESULT` 只有前提那几项的计数。`-dump` 不读日志也不读预留区，不需要管理员。

## 拒绝原因行每个进程只写第一次

驱动对拒绝原因按进程去重（`driver/vdec.c`：每个进程第一次出现某个原因码写一行，同进程再出现只计数；去重标记的位置与依据见 [作业校验](../../engine/validation/design.md) 的"拒绝原因"）。对本程序这意味着与运行顺序无关：每个进程都能看到自己的那一行；只有同一进程之内的重复（不带开关时 `-reject` 与 `-empty` 两组连着运行，`empty_kernel_owned` 的原因行由 `reject_kernel` 写下、码 9 的第二项由 `reject_flags_entry` 写下）才不会重写。判据因此分两层，两层都只认带本进程 `pid` 的行（驱动写 `pid %p`，本程序用 `GetCurrentProcessId()` 拼出这一片段）：

- 先在本步（本次提交）新读到的日志里找；
- 找不到时退到本次运行读到的全部新增文本。同一进程早先的提交写下的行在这里；别的进程写下的行即使在同一时段写进同一个环，也不带本进程的 `pid`，不会命中。命中时 `INFO` 行写明这一行是早先写下的。

启动时不再预读日志尾部：那一层读下的是本程序开始读日志之前别人写下的行，把它当作本进程的证据会让别的进程的拒绝原因救成本进程的 PASS。

原因码 9 有两个来源（头的 `Flags` 与条目的保留位），两者共用一个原因码，每个进程只写一行：`reject_flags_entry` 先执行，那一行由它写下，`reject_flags_header` 等不到自己的行。这一项因此不靠之前留下的共享行，改判"本步没有作业开始行"加"本步写出了原因行或 `Reject` 计数加一"：没有作业开始行说明写表没有执行，原因行或计数说明这次提交到了驱动并被拒。两者都没有时判 FAIL——不能把"没有收到提交"读成"拒绝正确"。

### 日志环与证据范围

日志环是 2 MiB。本程序在开始读日志时把读取位置对齐到末尾（`LogSeekEnd`），此后每次 `GET_LOG` 的新增文本都追加进 `Run`；`Run` 也留 2 MiB（静态区），与日志环同样大，一次运行能落在环里的文本都在里面。开发板实测一次运行 18 次提交里单步新增 20～45 KiB，合计不到 1 MiB。`Step` 只留本步新增的文本（上限 64 KiB），用于"本步有没有写出原因行"与真实码流一帧的作业完成行。每帧的内核往返不便宜：开发板上 `-vp9 -load` 一个进程 20 秒解 46336 帧（2317 fps，逐帧只做填表面、出写表、提交、信号与等栅栏），而真实码流的一组在同样的提交与栅栏之外每帧另有三次内核读取（`0x801 GET_LOG` 一次、`0xE08` 两次）与一次表面读回，开发板实测 1280×720 的两份 30 帧码流各要 47.1 与 48.2 秒。因此判据不需要的那一次读日志只保留在判据要用它的组，`-file` 与 `-md5` 路径改为失败时读一次。环被覆盖时驱动回的 `Dropped` 非 0，本程序打一行 `log: N byte(s) of the log were overwritten`：此时缺的是被覆盖的那一部分，判读按这一行处理，不把它读成"没有这一行"。真实码流一组每帧之后也读一次日志，17 帧的新增文本远小于 2 MiB。

## 计数在提交返回之后才动

`VidReject` 本身没有延迟加一的工作项。`RkgVidSubmit`（`driver/vdec.c`）调用 `RkgVidValidSubmit`，不通过时立即由 `vidJobReject` 对对应原因计数；随后给作业标记 `NOEXEC | REJECT` 并入队。`vidJobPump` 轮到不执行的作业时立即调用 `vidJobFinish`，后者经每节点上报器 `RkgReportCompleted`（`driver/report.c`）报告这个 `SubmissionFenceId`。计数与完成通知都发生在驱动的提交入口及其同步收尾里，不在之后的 DPC 才补做。完成不能越过前序作业，否则节点 1 的完成号会倒退。

晚的是系统对驱动入口的调用。开发板实测，`VideoEnable` = 1、`HwSch` = 0 时，一个缺省组进程的 15、16 号被拒作业分别在 3869.946793、3871.942452 才写出完成行，间隔约 2 秒；探针在第二段等待结束时读到 `Reject` 仍是 15。随后带监视栅栏的 17 号真实解码作业在 3871.961171 下发。另一个 `-reject -empty` 进程也在 15、16 号之间出现约 2 秒间隔，但最终提交与完成计数相等。这些读数说明固定时长轮询结束时系统可能尚未调用 `RkgVidSubmit`，不能据此说驱动丢了计数，也不能说驱动内部把加一推迟了。

公开接口没有给出"`D3DKMTSubmitCommand` 返回就已经调用 `DxgkDdiSubmitCommandVirtual`"的同步约定，上述实测也没有证明 dxgkrnl 以固定 2 秒为周期下发。命令缓冲的分页栅栏在提交前已经等到，不是这里缺的条件。可依赖的完成边界是同一上下文上的监视栅栏：`D3DKMTSignalSynchronizationObjectFromGpu.hContext` 指定信号提交到哪个上下文 `[SDK: shared/d3dkmthk.h:5067-5082]`；不支持直接写栅栏的引擎使用这个接口排队一个软件信号包 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/context-monitoring.md:33-43]`；`D3DKMTWaitForSynchronizationObjectFromCpu` 用事件等待指定值到点 `[SDK: shared/d3dkmthk.h:5017-5032]`。

因此本程序不再以"计数在固定时长内变化"作为非空提交的完成判据。每个非空且返回成功的提交都创建初值 0 的监视栅栏，在本视频上下文信号值 1，等到 1 后再读日志与 `0xE08`。所有非空提交都等，上一笔的计数不会落进下一笔的前后差值。`empty_again` 与 `reject_then_again` 要求 `Reject` 严格 `n -> n+1`；不动、跳变或 32 位回绕都不能证明本次提交恰好被拒绝一次。`reject_flags_header` 仍接受本步新写出的原因行作为另一条证据。

等待上限仍是 `-Timeout`（缺省 2000 ms），但等到的是事件所代表的完成条件，不是睡眠后猜计数应该落点。创建、信号、注册等待或事件等待失败时写出阶段与返回值；超时时内核异步等待还引用事件，程序不关闭这个事件，同步对象则销毁。0 字节提交没有驱动作业可等，`empty_nonexec` 仍用固定时长轮询证明 `Submit` 不动。真实码流一组沿用每组自己的监视栅栏，等到后一次读取 `0xE08` 与输出。

## 完成行按前 64 次限次

`vdec: job %u done (...)` 只在前 64 个作业写。同一台机器上第四次运行本程序时这些行会开始缺失，因此它不作为判据，只在出现时写进 `INFO`（真实码流一帧的判定名与微秒数）。`-file` 与 `-md5` 路径不逐帧找它，因此读数行不带 `(no job done line)`；这一句用 `VpJobNote` 按"读过日志"与"找到完成行"两个标志给出，读日志的组与改过的 `-file` 路径各有自己的写法。判据只依赖不限次的行与计数：原因行（每类原因第一行）、0xE08 的计数与监视栅栏。`empty submission` 每次空提交都写，但这一档到不了驱动，当前没有用例使用它，不参与判据。

## 判据逐条

`-reject` 的每张表（`Count` 不为 0：`reject_kernel` 用 `0x028`，其余按各自规则选寄存器，否则没有可拒绝的内容）：

1. 提交返回 `STATUS_SUCCESS`。
2. 日志里有该规则的那一段原文（`docs/video/engine/validation/reference.md` 第 2 节）；`reject_flags_header` 除外，它由第 3 条替代。
3. `reject_flags_header` 另加一条：本步没有作业开始行，且本步写出的原因行与"监视栅栏到点后 `Reject` 恰好多 1"至少有一个。

`-empty` 的四项：

| `TEST` 名 | 输入 | 判据 |
|---|---|---|
| `empty_nonexec` | `Count` = 0，命令缓冲 0 字节 | 提交返回 `STATUS_SUCCESS`；`Submit` 计数不动；本步日志没有 `vdec: submit` 行 |
| `empty_kernel_owned` | 一条 `0x028`，命令缓冲 64 KiB | 提交返回 `STATUS_SUCCESS`；日志有 `is kernel-owned (start)` |
| `empty_again` | 一条 `0x028`，命令缓冲 64 KiB | 提交返回 `STATUS_SUCCESS`；本次监视栅栏到点；`Reject` 严格 `n -> n+1`；本步没有作业开始行。它证明前两次提交之后提交入口仍然可用 |
| `empty_no_reset` | — | 本次运行新增的日志里没有 `not started: waiting for the engine reset`、`the queue is not clear`、`) failed:`（复位失败）、`timed out` 四种迹象；出现 `engine reset (` 只记一行，不算失败 |

第 3 条事实里的三种坏迹象都在 `empty_no_reset` 的判定里；`engine reset (...) done: ... node 1 resumes` 是恢复正常，只记 `INFO`。

## 前提的六项

每个 `TEST` 名的计数都一样，前提不通过时不执行测试组：

| `TEST` 名 | 判据 |
|---|---|
| `adapter` | 找到一个回答 `QKGR` 标识块、且不是软件适配器的适配器（`-Luid` 给了就用它） |
| `device` | `D3DKMTCreateDevice` 成功 |
| `node1` | 先读节点 0，再读节点 1。节点 0 能读而节点 1 读不到：`FAIL`，说明是 `the system reported only one node`。两个都读不到：写一行 `INFO`，节点 1 是否存在由 `context` 判，这一项不另记通过。读到节点 1：`INFO` 写出引擎类型与名字；类型不是 `DXGK_ENGINE_TYPE_VIDEO_DECODE` 则 `FAIL` |
| `context` | 在节点 1 建视频上下文成功（`RKG_VID_CTX_PRIV`） |
| `log` | `0x801 GET_LOG` 可读 |
| `cmdbuf` | 命令缓冲建成：分页队列、64 KiB 分配、映射（`STATUS_PENDING` 按成功）、等分页栅栏、`Lock2` 五步都成功。任一步失败时四组都不执行 |

真实码流两组另有一步在建组时执行：`0xE02 PT_WALK` 读本进程的预留区，失败时该组的每一帧判 FAIL 并写出 nt 与信封状态。`node1` 判失败时四组都不执行；两个都读不到时不记通过，节点 1 是否存在由 `context` 判。`PASS` 行不带失败说明；失败说明只出现在 `FAIL` 行上。

## 没有可见画面

本程序不开窗口、不建设备上下文、不画任何内容，屏幕上没有亮暗或颜色变化。这一条不因为参数而改变：没有可选的绘制路径，`-dump` 与 `-save` 也只读写内存与文件。原因是闪烁画面可能诱发光敏性癫痫（WCAG 2.3.1 与 ITU-R BT.1702），见[测试画面的防闪烁规则](../../../testing/display-safety.md)。

## 并发与加锁

单线程、单进程，测试串行执行：一次提交、读日志、判定，再下一次。同一台机器上同时执行两个本程序不会互相破坏（各自的上下文、命令缓冲、分配与提交栅栏号独立）。拒绝原因的行按进程去重，判定只认带本进程 `pid` 的行：并行的另一个进程写它自己的第一行，不抢本进程的行，本步的日志判定不受它影响。0xE08 的计数仍是整块适配器的合计：另一个进程的提交也会让它加一，因此 `empty_nonexec` 的"`Submit` 不动"只在没有别的进程提交视频作业时成立；`reject_flags_header`、`empty_again` 与 `reject_then_again` 用的 `Reject` 计数同样如此。真实码流一组的 `Fail`/`Timeout` 不增也会被别的进程的失败影响，判读时先看其它进程有没有同时运行本程序。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判据看返回码、驱动日志与作业计数 | 视频节点的拒绝回 `STATUS_SUCCESS`，返回码分不开接受与拒绝；原因行每个进程每类只写第一次，计数每次都动 | 以 `D3DKMTSubmitCommand` 的返回码判拒绝 | [作业执行与完成](../../engine/jobs/design.md)的"提交被拒时为什么返回成功" |
| 命令缓冲是一块 64 KiB 的分配 | 系统的提交入口要求命令缓冲；0 字节的提交到不了驱动 | 继续用 0 字节，或假定 0 字节一定受理 | 本文件"提交怎样走到节点 1" |
| `CommandLength` 填 64 KiB | 与上下文报告的 `DmaBufferSize` 相同；单元不读这块缓冲 | 填一个更小的值，或把写表放进 DMA 缓冲 | [视频提交格式](../../engine/submit-format/design.md)的"为什么不用 DMA 缓冲" |
| 0 字节的提交只用来核对"不下发" | 开发板实测受理但不下发 `[推断]`，驱动里那一档从用户态测不到 | 假定它一定受理，或失败时改送一块带内容的命令缓冲 | 本文件"提交怎样走到节点 1" |
| 拒绝与空包两组只建分配与分页队列 | 这两组没有要等的作业完成，分页队列的栅栏只用于等映射 | 照 3D 探针再建监视栅栏等 `NOEXEC` 作业完成 | 本文件"为什么建分配、分页队列与监视栅栏" |
| 真实码流两组建监视栅栏等完成 | 作业真的执行，完成时刻没有上界，读回必须在完成之后 | 按固定睡眠读回，或只读 `0xE08` 的完成位 | 本文件"为什么建分配、分页队列与监视栅栏"与"真实码流的五条判据" |
| 每帧五条一起判 | 提交、完成、状态、输出、越界各覆盖一段失败；只判一条时其余失败会被读成通过 | 只比 CRC，或只看 `0xE08` | 本文件"真实码流的五条判据" |
| 每块映射之后驻留，并用 `0xE02` 核对第一页与护栏页 | 只映射不驻留时 VidMm 不写页表项，作业一访问就是页错误（开发板实测）；核对把"页表里没有"与"影子页表没同步"分开 | 以 `Lock2` 代替驻留；不核对页表 | 本文件"驻留与页表核对" |
| 一帧在设备上失败之后等复位完成一行 | 驱动复位期间到达的提交不执行，不等的话下一帧被连带判失败 | 失败之后立即解下一帧 | 本文件"一帧失败之后" |
| 先手按作业数重复提交，遍数可调（`-mcorelead`） | 一帧的作业约 0.1 ms（开发板实测），准备一半约 12 ms（按内核日志里两次提交的时刻推出）：一帧一提交时后手提交之前先手的作业已经做完。同一份准备好的写表、码流与私有表重复提交，不另占缓冲 | 用更大的内置段（本机没有 1080p 与 4K 的 HEVC 向量）；每帧提交一次 | 本文件"计划与分派" |
| 提交回 `0xC01E0200` 之后在下一段开始之前重建设备 | 系统已把设备置为出错，之后的提交都到不了驱动；不重建时一次失败让后面所有段都以同一个码失败 | 整组用同一个设备 | 本文件"一帧失败之后" |
| `-pcm` 的期望值由生成图样直接算 | I_PCM 与全跳过 P 帧的输出逐字节已知，不依赖编码器与软件解码 | 用编码器生成期望 | `vdecprobe_gen.h` 的文件头 |
| `-h264` 的期望值取软件解码的 CRC32 | 编码器输出没有参照，系统解码器是同一硬件的独立参照 | 只判作业完成、不判输出 | 本文件"I_PCM 与 MF 向量的期望值" |
| 每帧的码流只放这一帧的片，每片 `00 00 01` 开头 | 单元从码流起点自己找片，不读片表的位置；整段提交时单元总是解出码流开头的关键帧 | 整段码流提交，只靠片表指向这一帧 | 本文件"每帧的码流" |
| 输出比对失败时写各平面 CRC、未写行数、与参考面的差异和前 4 行字节；提交前当前输出面填 `0xCD` | 只有一个 CRC 时分不开"没写""只差一个平面""只差一块区域""等于参考帧" | 只写 CRC，失败时靠 `-save` 拉回整帧 | 本文件"比对失败时的诊断" |
| `-dump` 用固定假地址、不访问 GPU | 电脑上没有本驱动与设备，库的输出仍要在同一组输入下可核对 | 在电脑上建设备，或用随机地址 | 本文件"`-dump`：固定假地址与 C 数组" |
| `-dump -c` 以字节写数组 | 单测按 `sizeof` 重组结构，不依赖字段次序与编译器填充 | 以 C 结构字面量写字段 | 本文件"`-dump`：固定假地址与 C 数组" |
| 拒绝的写表每张 `Count` 不为 0（`reject_kernel` 用 `0x028`） | `Count` 为 0 的表在校验第 2 步就按原因码 4 拒绝，走不到每张表要验证的那一步 | 只改头的字段、条目留空 | 本文件"四条接口事实"第 4 条 |
| `-empty` 不断言复位 | 两组都不启动作业：0 字节的提交不下发，被拒的作业是 `NOEXEC` | 照原判据"期望作业结束或超时后被复位"写 | 本文件"四条接口事实"第 1、2 条 |
| 只写内核自管寄存器的表单独一例 | 它是"看起来像作业但被拒"的那一档，与不下发的空表不同 | 与空表合并成一例 | 本文件"四条接口事实"第 2 条 |
| 原因行找不到时退到本次运行新增的文本（2 MiB，只认本进程 `pid` 的行） | 同一原因每个进程只写一次：同一进程内早先的提交（两组连着运行）写掉的行不在本步的日志里；启动时的日志尾部会把别的进程的行当成本进程的证据 | 每次都判失败；或预读启动时的日志尾部 | 本文件"拒绝原因行每个进程只写第一次" |
| 原因码 9 的第二项用 `Reject` 计数 | 两个来源共用一行，前例已写掉；没有证据时不能判通过 | 只判"没有作业开始行"（没有收到提交时也会通过） | 本文件"拒绝原因行每个进程只写第一次" |
| 计数读不到变化时等一等 | 有的步紧跟着读就得到本步的加一，有的步要等到上限 | 提交后立即读一次就判；或只等 250 ms | 本文件"计数在提交返回之后才动" |
| 完成行不作判据 | 只在前 64 个作业写，多执行几遍就缺 | 以 `job %u done` 判完成 | 本文件"完成行按前 64 次限次" |
| 节点 0 能读、节点 1 不能读时判失败；两个都读不到才改由建上下文判 | 只报告一个节点时，节点 0 的元数据能读到，这与"元数据查询整个不可用"不同 | 元数据读不到一律通过，或两个都读不到也判失败 | 本文件"前提的六项" |
| 以管理员运行 | `0x801` 与 `0xE02` 是管理级码，否则读不到判据要用的日志与预留区 | 把判据降成只看返回码 | [内核日志](../../../kmd/diagnostics/kernel-log/README.md) |
| 系统的引擎复位用标准转义 `D3DKMT_TDRDBGCTRLTYPE_ENGINETDR` 造出 | 系统模拟的超时走与真实超时相同的 `DxgkDdiResetEngine` 路径；不需要构造一个硬件与驱动都不报超时的作业 | 在驱动里加故障注入开关；临时调小 `TdrDelay` 等系统自己判超时（驱动对错误与硬件超时当场复位，系统的检测不会触发） | 本文件"`-enginetdr`：系统的引擎复位路径" |
| 逐帧间隔加在 `-pcm` 与 `-h264` 上，等待放在上一帧判完之后 | 两组不依赖外部码流，本来就逐帧等完成；等待落在节点空闲的那一段，间隔大于空闲时长时每帧之前都有一次上电 | 另写一个只为电源判据的组；在提交之后、完成之前等待 | 本文件"逐帧间隔" |

## `-d3d11caps`：经运行时查询视频能力

这一组不建视频上下文、不提交寄存器写表、不开窗口、不绘制，只经 D3D11 运行时向设备查询能力，把返回值读回来逐项判定。它不进缺省组：只在显式给出 `-d3d11caps` 时运行，缺省的 `D3DKMT` 四组行为不变。

选适配器复用探针的公共选法（`mesa/tests/common/adapterpick.h`，与 `fl11probe` 同源）：先按适配器类型排除间接显示设备与不支持渲染的，再挑说明含 RK3588 且厂商号 `0x50434b52` 的、序号最小的。`-anyadapter` 不采用这套挑选，改用系统缺省的硬件适配器（`D3D_DRIVER_TYPE_HARDWARE`），另给 `-Luid <高>:<低>` 时改用这个 LUID 的适配器（电脑上有两块显卡时换另一块），用途是在电脑上核对探针本身能读通这些接口；不带它时只认本驱动的适配器，没有就 `adapter` 判 FAIL 并写枚举到的适配器数。带 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 建设备，再从设备与上下文取 `ID3D11VideoDevice` 与 `ID3D11VideoContext`。

各项的判据见 [testing.md](testing.md) 的"`-d3d11caps`（14 项）"，逐条对齐 [解码能力参考](../../d3d11-video/caps/reference.md)。几个取舍：

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| H.264 profile 用两个已知 GUID 值比对（Full 与 `DXVA2_ModeH264_E` 档）判有无 | C 模式没有 `__uuidof`，也不额外链 `dxva2guid.lib`；两个值覆盖运行时实际回的两个 GUID | 从 `dxva2api.h` 引 `DXVA2_ModeH264_*` 符号 | [推断] |
| VP9 profile 0、profile 2 与 HEVC Main、Main10 的 GUID 也本地固化，`caps_profiles` 把五者分开计数 | 本驱动的 VP9 没有专利开关、应报 profile 0 与 profile 2；HEVC 两个 profile 随专利开关 `VideoDecodeHevc` 一起报或一起不报，按 `-expect-hevc` 判。只按"H.264 以外的都算多"判会把应当报出的 profile 判错 | 只判有没有 H.264 | [推断] |
| HEVC 与 VP9 profile 2 的格式另成两项（`caps_format_hevc`、`caps_format_vp9p2`），配置另成一项（`caps_config_hevc`） | 能力表对它们的期望与 H.264 不同：HEVC Main 只收 NV12、Main10 只收 P010、VP9 profile 2 只收 P010，HEVC 每项配置 `ConfigBitstreamRaw` = 1、三个加密 GUID 为 `DXVA_NoEncrypt`。分项后 H.264 各项的判据与读数不变 | 把 HEVC 的读数并进 `caps_format`、`caps_config` | [推断] |
| `caps_config_vp9` 单独一项，只要求 VP9 profile 0 的配置里有一项 `ConfigBitstreamRaw` = 1 | 探针给 VP9 交的是整帧的 `DXVA_Slice_VPx_Short`（一项），只有这种配置读得懂；别的显卡把另一种配置排在前面不影响本项 | 与 H.264 的 `caps_config` 合成一项、或要求所有配置都是 1 | [推断] |
| `-expect-h264 off` 时 `caps_config`、`caps_limits`、`caps_decoder_caps` 打 SKIP，其余照判 | 没有可用 profile 时这三项没有能填的解码描述，判通过或失败都是假的 | 用回退的 GUID 硬判 | [推断] |
| `-expect-h264 off` 时 `caps_format` 期望 NV12、P010、YUY2 三次 `CheckVideoDecoderFormat` 都返回失败的 `hr`，都失败判 PASS，有一次回 `S_OK` 判 FAIL | 开关关着时驱动不报 H.264。运行时对驱动没有报的 profile 不调用驱动，直接回 `E_INVALIDARG`（开发板实测三次都是 `0x80070057`，用户态驱动日志里没有这个入口的拒绝行；电脑上的 NVIDIA 显卡对一个没有报的 GUID 同样回 `0x80070057`）。三次都失败说明运行时不识别这个 profile，这正是开关关着时应有的读数 | 照 `on` 的期望判（NV12 真、P010 与 YUY2 假）：开关关着时必然 FAIL；或打 SKIP：核不到"运行时不识别这个 profile" | [推断] |
| `-expect-video off` 时 `caps_format_vp9p2` 期望三次 `CheckVideoDecoderFormat` 都返回失败的 `hr` | 视频关掉时一个解码 profile 都不报，运行时对没报的 profile 不调用驱动、直接回 `E_INVALIDARG`（开发板实测三次都是 `0x80070057`），与 `caps_format`、`caps_format_hevc` 在开关关时的判法相同 | 照"只收 P010"判：视频关掉时必然 FAIL | [推断] |
| `-expect-video off` 时 `caps_formats` 只判 P010、YUY2、AYUV 没有 `DECODER_OUTPUT`，NV12 只打印 | D3D11 运行时的格式要求表把 NV12 在功能等级 10_0～11_1 上的 `DECODER_OUTPUT` 定为必需位，硬件适配器上直接置位、不看驱动的回答（开发板实测驱动返回 `0xC0`，应用读到 `0x3a82c320`），这一格的读数反映不了驱动；P010、YUY2、AYUV 的这一位是可选位，取驱动的回答。依据见 [D3D11 视频能力](../../d3d11-video/caps/reference.md) 第 1 节的"CheckFormatSupport 的视频位"。期望与判定是 `vdecprobe.c` 的纯函数 `VpCapsFormatsWant`、`VpCapsFormatsOk`（`caps_format_vp9p2` 是 `VpCapsVp9p2Ok`），`vdecprobe_test` 按开发板读数核对 | 照"四种都没有"判：与驱动无关地必然 FAIL；改判 NV12 应有：判的是运行时的表，不是驱动 | [推断] |
| `caps_decoder_caps` 用 1920×1080 能否建解码器作为"1080p30 回答 0"的等价读数 | SDK 10.0.26100 的 `ID3D11VideoDevice` 上没有公开的按帧率能力查询接口（无 `QueryVideoCapabilities`）；能建即"未报告不支持或非实时"，与能力参考第 6 节的答复一致 | 调一个运行时并不存在的 `QueryVideoCapabilities` | [推断] |
| 各项判的是本驱动应给的读数 | 与 `D3DKMT` 那几组一样，判据来自本驱动的能力表 | 判据迁就电脑上别的显卡 | [推断] |
| 只对本驱动成立的取值，带 `-anyadapter` 时不符记 `SKIP` 并写原因 | `caps_config`（每项 `ConfigBitstreamRaw` = 2）、`caps_limits`（尺寸界）、`caps_crypto`（零内容保护）、`caps_formats`（`DECODER_OUTPUT` 恰是 NV12 与 P010），以及 `caps_format_hevc`、`caps_format_vp9p2`、`caps_config_hevc` 的"只收""每一项"是本驱动的取值；别家显卡报得不同，既不是探针的错也不是驱动的错，判 `FAIL` 会让 `-anyadapter` 的结果混进与探针无关的失败，看不出探针自己对不对。`SKIP` 行写出"这是本驱动的取值"，读数仍写在 `INFO` 里 | 带 `-anyadapter` 时照判 `FAIL` | [推断] |

因此 `-anyadapter` 在能力不同的电脑显卡上运行时，上一行所列各项不符记 `SKIP`；`caps_profiles` 与 `caps_format` 仍按 `-expect-h264`、`-expect-hevc` 照判（`off` 时显卡报告了该 profile 就判 FAIL）。`caps_profiles` 在不带 `-anyadapter` 时才判 VP9 两个 profile 的有无与"不报别的 profile"；带 `-anyadapter` 时只打印显卡报的 profile。真正的判据在装有本驱动的板上（不带 `-anyadapter`）核对。

## `-d3d11dec`：经运行时解 H.264

这一组同样不建 `D3DKMT` 视频上下文、不开窗口、不绘制，只在显式给出 `-d3d11dec` 时运行、不进缺省组；它经 D3D11 运行时向设备建 H.264/NV12 解码器、逐帧交 DXVA 解码、读回单层输出比对。选适配器、带视频标志建设备、取 `ID3D11VideoDevice`/`ID3D11VideoContext` 与 `-d3d11caps` 同源复用，取 H.264 profile GUID 也用同一套两值比对（`VpIsH264Profile`）。

不另写一套 DXVA：每帧的 `DXVA_PicParams_H264`、`DXVA_Qmatrix_H264`、`DXVA_Slice_H264_Short[]` 与该帧排好的码流（每片以 `00 00 01` 起）都在 `-pcm`/`-h264` 用的 `VP_PICTURE` 里（`vdecprobe.c` 的 `VpPcmPrepare`、`VpVectorPrepare` 填，`VphDecodePicture` 出 DXVA），逐帧 CRC32 期望取 `vdecprobe_vectors.h` 的 `k_vdv_segments[]`（`VpVectorCrc`），I_PCM 期望取 `VpPcmExpected`，CRC32 算法复用 `vdecprobe_dec.h` 的 `VpdCrcUpdate`（多项式 `0xEDB88320`，先裁剪后的 Y 再 UV，与 `-h264` 同一条）。也就是说本组不重新解析码流、不重算期望，只把这些既有结构经运行时交解码器。

### 一帧的提交

提交走 `ID3D11VideoContext` 的标准流程，四步缺一不可：

1. `DecoderBeginFrame(dec, view, 0, NULL)`。
2. 按 `D3D11_VIDEO_DECODER_BUFFER_TYPE`（`PICTURE_PARAMETERS`、`INVERSE_QUANTIZATION_MATRIX`、`SLICE_CONTROL`、`BITSTREAM`）逐类 `GetDecoderBuffer`，把 DXVA 结构或码流拷进去，再 `ReleaseDecoderBuffer`。
3. `SubmitDecoderBuffers`，四份 `D3D11_VIDEO_DECODER_BUFFER_DESC` 各写类型、`DataOffset` = 0 与 `DataSize`（图像参数与量化矩阵是结构的字节数，片控制是片数 × `sizeof(DXVA_Slice_H264_Short)`，码流是这一帧排好的码流长度）；片控制与码流两份另写这一帧的宏块数。
4. `DecoderEndFrame`。

第 3 步不能省：`ReleaseDecoderBuffer` 只是解锁缓冲，四块缓冲的内容与长度只有经 `SubmitDecoderBuffers` 才交到驱动。少了它，结束帧时驱动手里一块缓冲也没有，按"缺图像参数"拒绝这一帧。

解码配置取第一个 `ConfigBitstreamRaw` = 2 的：探针交的是短片格式的片控制，只有这种配置能够解析。本驱动只报这一种；电脑显卡把长片格式排在前面时也要跳过它。没有这种配置时退回第 0 个并写一行 `INFO`。

### 每帧解进它的表面号那一层

输出纹理是 `DXGI_FORMAT_NV12`、`D3D11_BIND_DECODER` 的二维数组，每层建一个输出视图。每帧解进与它的表面号（`CurrPic.Index7Bits`）相同的一层，读回也读这一层。层数取"每帧的表面号加一"与 `Sps.MaxNumRefFrames + 1` 中较大的一个，不少于 2。

原因：参考帧表（`RefFrameList`）里写的是表面号，驱动按"这个号上一次解进了哪块表面"找参考面。探针给同一段里的各帧依次编号 0、1、2……；全部帧都解进第 0 层时，每个号记下的都是第 0 层，P 帧的参考面与输出面是同一块，解码单元读参考的同时在写它，输出与向量不符。在电脑显卡上这样做还会引用纹理数组里不存在的层。

三项有意不按"号 = 层"排，用来核对驱动没有把两者当成一回事：

- `dec_array_last`：17 层数组，表面号 0 的关键帧解进最后一层（第 16 层）。
- `dec_separate`：每帧一个 `ArraySize` = 1 的单层纹理与它自己的视图，层号恒为 0，表面号各不相同。
- `dec_shared_open`：单层的共享纹理，只解第一帧。

读回是 `CopySubresourceRegion` 那一层到 `USAGE_STAGING`/`CPU_ACCESS_READ` 的 NV12、`Map` 后按 `RowPitch` 算 CRC32 或逐字节比对。每帧的读数写一行 `INFO`（帧号、层号、计算值与期望的 CRC32）。

### SKIP 与 FAIL 的界线

| 情况 | 不带 `-anyadapter`（对本驱动） | 带 `-anyadapter`（在别的显卡上核对探针本身） |
|---|---|---|
| 解码器、纹理、输出视图、暂存无法创建 | `FAIL`，说明写对象与 `hr` | `SKIP`，写同样的说明 |
| `DecoderBeginFrame`、取放缓冲、`SubmitDecoderBuffers`、`DecoderEndFrame` 失败，或缓冲容纳不了这一帧 | `FAIL`，说明写哪一步与 `hr`；缓冲的大小与要放的字节数另有一行 `INFO` | `SKIP` |
| 解出的一层无法拷回或无法映射 | `FAIL` 写 `hr` | `SKIP` |
| 解出但与期望不符 | `FAIL`，读数在 `INFO` | `SKIP`（别的显卡的输出不是探针的结论） |
| `0xE08` 无法读取 | `FAIL`，写失败的一步、NT 码与信封状态 | `SKIP` |
| 没有 H.264 profile | H.264 七项：`-expect-h264 on`（缺省）时各判 `FAIL`；`off` 时各记 `SKIP`；VP9 三项仍然运行 | H.264 七项各记 `SKIP`；VP9 三项仍然运行 |
| 没有 VP9 profile 0 | VP9 三项各记 `SKIP`（写原因） | 同左 |
| 没有 HEVC Main 或 Main10 | 用到它的 HEVC 项：`-expect-hevc on`（缺省）时各判 `FAIL`，`off` 时各记 `SKIP` | 各记 `SKIP` |
| 没有 VP9 profile 2 | `dec_vp9p2_build` 判 `FAIL`（本驱动不设开关就报） | `SKIP` |
| 适配器或设备取不到 | `adapter` 或 `caps_device` 判 `FAIL`，十五项各记 `SKIP` | 同左 |

不带 `-anyadapter` 时把"无法创建"判成 `FAIL` 的原因：探针要核对的正是这些对象。记 `SKIP` 时，一帧没解的一次运行也以 `fail=0`、退出码 0 结束，按退出码汇总的人会把它读成通过。

带 `-anyadapter` 时探针照样把 DXVA 提交给电脑显卡并比对：电脑显卡的硬件解码器解同一份码流，输出与向量逐帧相同（实测见 [testing.md](testing.md) 的验证记录），这一步核对的是探针自己的提交流程、层的排法与读回。显卡不收某种布局（例如整帧 I_PCM 的 1920×1080 码流大于它的码流缓冲）时该项记 `SKIP`。

`dec_loop` 建一套对象、解一帧、拆掉，循环 50 次。每一轮都能够创建时只打印读数，不计 `PASS` 也不计 `FAIL`：每轮一行纹理与视图的引用数（`AddRef` 的返回值，随即 `Release` 抵消）、本进程的私有提交字节数与句柄数，最后一行写首尾两次读数的差。某一轮无法创建或这一帧无法交入时按上表判。

### D3D11 组的 KMT 设备

`dec_counters`、`dec_vp9_counters` 与 `-d3d11mf` 的 `mf_counters` 要读 Escape `0xE08` 的作业计数（D3D9 各组按所选 D3D9 适配器的 LUID 用同一套做法，见 `KmtOpenByLuid`）。`0xE08` 经 `D3DKMTEscape` 发，要 `D3DKMT` 的适配器句柄；D3D11 运行时自己持有的句柄不交给应用。这两组因此在建好 D3D11 设备之后另做三步：

1. 取设备所在 DXGI 适配器的 LUID（`IDXGIAdapter1::GetDesc1` 的 `AdapterLuid`）。
2. `D3DKMTOpenAdapterFromLuid` 按这个 LUID 打开适配器 `[SDK: shared/d3dkmthk.h:2531]`。
3. `D3DKMTCreateDevice` 在它上面建一个设备 `[SDK: shared/d3dkmthk.h:49]`。

Escape 带这一对句柄发出（`D3DKMT_ESCAPE` 的 `hAdapter`、`hDevice` `[SDK: shared/d3dkmthk.h:3409]`）。这个设备不建上下文、不提交，只用来发 Escape；组结束时 `D3DKMTDestroyDevice`、`D3DKMTCloseAdapter`。`0xE08` 是公开级、只读的码，不要求管理员。

必须用所选适配器的 LUID，不能枚举后取第一个本驱动的适配器：系统里可以同时有两个同名的本驱动适配器（开发板实测 `luid=0x00000000:0x001fe561` 与 `luid=0x00000000:0x000151dd`），两个适配器的作业计数是不是同一份没有核实；按设备所在的适配器读，读数才与解码的设备对应。打开成功时写一行 `INFO`（LUID、两个句柄、这个适配器是否回答 `QKGR`）。

读计数的时机：`DecoderEndFrame` 返回、或系统解码器交出输出样本，都不表示内核已经把这一个作业记成完成。提交之后先轮询 `0xE08`，等 `Done` 的增加量达到提交的帧数、或 `Fail`、`Timeout` 变化、或到 `-Timeout` 的上限（缺省 2000 ms），再读最终值判定。

带 `-anyadapter` 时不开 KMT 设备（系统缺省或 `-Luid` 选的硬件适配器不是本驱动的，不向别家驱动发本驱动的 Escape），各计数项记 `SKIP`。

### 其余取舍

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 引用数用 `AddRef` 的返回值（`GetRefCount` 不在 C 的 vtbl 里） | `ID3D11Texture2D`/输出视图没有公开的 C 侧引用数入口；`AddRef` 返回增后的计数，临时 `Release` 抵消 | 假设存在 `GetRefCount`（编译不过） | [推断] |
| H.264 七项各借同一份 `g_plans` 槽位（`VP_MAX_PLANS - 1`），用后即 `VpPlanReset` | 七项串行、彼此不并发，一份计划足够；`VP_MAX_PLANS` 只有 6，按子测试各占一槽会下标下溢 | 给七个子测试各留一槽 | [推断] |
| `dec_reject` 先建一套合法的 1920×1080 对象，再试三种应被拒的配置 | 合法的对象都无法创建时，后面的"被拒"说明不了什么；这时该项按"无法创建"判 | 无法创建解码器也算"被拒" | [推断] |
| `dec_reject` 的三条：YUY2 输出（H.264 只收 NV12 与 P010）与奇数高度（1920×1081）判解码器无法创建，非空 `pContentKey` 判 `DecoderBeginFrame` 失败 | 本驱动在 `CreateVideoDecoder` 拒前两种、在 `DecoderBeginFrame` 拒第三种；每条的 `INFO` 写被拒在哪一步与 `hr`。带 `-anyadapter` 时电脑显卡接受一条按 `SKIP` | 用返回值不校验、或把接受也算过 | [推断] |
| 带 `-anyadapter` 时 `dec_reject` 不发带假密钥的 `DecoderBeginFrame` | 电脑上的 Intel UHD Graphics 770 驱动收到这把假密钥时在本进程里访问违例，探针随之退出，其后各项都没有输出；带 `-anyadapter` 时这一项本来只记 `SKIP` | 照发，让别家驱动的缺陷打断整组 | [推断] |
| 标准输出不缓冲 | 输出重定向到文件或经 ssh 传回时，进程在某一项里异常退出，已经判完的 `TEST` 行仍在输出里；缓冲着的时候它们随进程一起丢失 | 保持缺省的全缓冲 | [推断] |

共享一侧（`dec_shared_open`）：解码纹理是单层的、带 `D3D11_RESOURCE_MISC_SHARED`，用 `IDXGIResource::GetSharedHandle` 取句柄，同一适配器上的第二个设备 `OpenSharedResource` 打开后拷到该设备的暂存映射核对 CRC32。第二个设备建在同一个适配器上：共享句柄只在创建它的适配器上能够打开，系统里有两个本驱动适配器时不能交给"系统缺省"去选。纹理、视图、句柄、第二个设备、打开各是一步，哪一步不成就写哪一步的原因与 `hr`，不带着空句柄往下走。第二个设备读之前，先在解码的设备上读回一次：本设备的读回等这一帧解完，第二个设备对这块表面没有可等的对象；`INFO` 行写两个设备各自读到的 CRC32 与期望值。

## `-d3d11dec` 的 VP9 三项

VP9 三项（`dec_vp9_array`、`dec_vp9_separate`、`dec_vp9_counters`）与 `-vp9` 组用同一份向量与同一套判据，不另解析码流：`vdecprobe_vp9.h` 的 `Vpp9ParseHeader` 解非压缩头，`Vpp9FrameBuild` 按标准 DXVA 语义填 `DXVA_PicParams_VP9` 与 `DXVA_Slice_VPx_Short`，跨帧状态是每段初始化一次的 `VPP9_STATE`，期望是 `vdecprobe_vp9_vectors.h` 里每个显示帧的 CRC32（隐藏帧不比输出）。`Vpp9FrameBuild` 给每帧取没有被参考槽占用的最小表面号，三项按这个号把帧交出去。

- 一帧交三类解码缓冲：`PICTURE_PARAMETERS`（`sizeof(DXVA_PicParams_VP9)`）、`SLICE_CONTROL`（`sizeof(DXVA_Slice_VPx_Short)`，一项）与 `BITSTREAM`（这一帧的字节数）。VP9 没有量化矩阵。解码配置取第一个 `ConfigBitstreamRaw` = 1 的（整帧片控制）；本驱动只报这一种，别的显卡把另一种排在前面时跳过。`DXVA_Slice_VPx_Short` 由 `Vpp9FrameBuild` 填成 `BSNALunitDataLocation` = 0、`SliceBytesInBuffer` = 帧长、`wBadSliceChopping` = 0，码流就是这一帧原样的字节。
- `dec_vp9_array`：一块 10 层的 NV12 数组，层数 = 表面池上限（`VPP9_MAX_SURFACES`），每层一个输出视图；每帧解进它的表面号那一层，读回也读这一层。
- `dec_vp9_separate`：每帧一块单层纹理与它自己的视图，层号恒为 0、与表面号不同；表面号到纹理的对应记在本地表里，`show_existing_frame` 按参考槽的表面号找回头部帧的那块纹理读回。
- `dec_vp9_counters`：解 profile 0 的第一段（`vp9-conf-lf-deltas`，32 帧），提交前读一次 `0xE08`、提交后 `Flush` 并等 `Done` 增加、再读一次；判 `Done` 的增加量等于提交的帧数、`Fail` 与 `Timeout` 不变。`show_existing_frame` 不提交，不计入提交的帧数。
- 只解 profile 0 的两段。第三段 `vp9-conf-10bit-yuv420` 是 profile 2：三项各写一行 `INFO` 说明这一段不在这里逐帧解，不判 PASS 也不判 SKIP；profile 2 经 D3D11 只由 `dec_vp9p2_build` 建解码器与 P010 输出视图（下一节），P010 输出的逐帧正确性由 `dec_hevc_main10` 核对。
- 判据与 SKIP/FAIL 的界线照 H.264 七项：对象无法创建、某一步被拒或读不回，不带 `-anyadapter` 判 `FAIL` 并写 `hr`，带 `-anyadapter` 记 `SKIP`；解出但与向量不符，不带 `-anyadapter` 判 `FAIL`、带 `-anyadapter` 记 `SKIP`。没有报 VP9 profile 0 时三项各记 `SKIP`（VP9 没有专利开关，这不是开关的问题）。`-save` 在比对失败且不带 `-anyadapter` 时按段名与帧号存 NV12。
- 三项与 H.264 七项无关：没有 H.264 profile 时 H.264 七项按 `-expect-h264` 判 `FAIL` 或 `SKIP`，VP9 三项仍然运行。

## `-d3d11dec` 的 HEVC 四项与 `dec_vp9p2_build`

四个 HEVC 项（`dec_hevc_array`、`dec_hevc_separate`、`dec_hevc_main10`、`dec_hevc_counters`）与 `-hevc` 组用同一份向量与同一份期望，不另填 DXVA：`vdecprobe_hevc_vectors.h` 里每帧的 `DXVA_PicParams_HEVC`、可选的 `DXVA_Qmatrix_HEVC` 与 `DXVA_Slice_HEVC_Short` 片表就是 `vdecprobe_hevc.h` 的主机侧（参数集、片头、POC、参考集与 DPB）推出的，`-hevc` 交给寄存器库的也是这一份；每帧的 CRC32 是两块电脑显卡解出的参照。因此 D3D11 一侧与直接提交一侧的差别只在接口层：缓冲集合、片的重排与码流起点、表面号表、P010 转换。

- 一帧交三类或四类解码缓冲：`PICTURE_PARAMETERS`（`sizeof(DXVA_PicParams_HEVC)`）、这一帧有缩放表时的 `INVERSE_QUANTIZATION_MATRIX`（`sizeof(DXVA_Qmatrix_HEVC)`）、`SLICE_CONTROL`（片数 × `sizeof(DXVA_Slice_HEVC_Short)`）与 `BITSTREAM`。码流缓冲只放这一帧的片段 NAL（三字节起始码、首尾相接，不带 VPS、SPS、PPS、SEI 与 AUD），片表的 `BSNALunitDataLocation` 与 `SliceBytesInBuffer` 指这些片段；片控制与码流两份另写这一帧的 CTB 数。解码配置取第一个 `ConfigBitstreamRaw` = 1 的（短片格式）。`DecoderBeginFrame` 回 `E_PENDING` 时重试，最多 2 秒。
- 解码器与纹理按编码尺寸建（SPS 的 `pic_width/height_in_luma_samples`，例如 320×240 的两段编码高是 256），CRC32 只取裁剪后的可见尺寸：先亮度 `Height` 行、再色度 `Height/2` 行，每行 `Width` 个样本；暂存纹理与解码纹理同尺寸，映射后色度平面从"纹理高度 × `RowPitch`"起。10 位按 P010 的 16 位小端字节算，与生成向量时对两块显卡解出的 P010 算的、`-hevc` 组把紧凑 10 位拆成 P010 再算的是同一口径。
- `dec_hevc_array`：两段 8 位（`hevc-main-320x240`、`hevc-main-1280x720`）各建一个 HEVC Main/NV12 解码器，输出是一块 17 层的 NV12 数组（层数 = 表面池上限 `HPHE_SURFACE_POOL`），每帧解进它的表面号（`CurrPic.Index7Bits`）那一层。
- `dec_hevc_separate`：同两段，每帧一块单层纹理与它自己的视图，层号恒为 0、与表面号不同。
- `dec_hevc_main10`：10 位一段（`hevc-main10-320x240`），HEVC Main10/P010 解码器，17 层 P010 数组。本驱动的硬件只写紧凑 10 位，P010 由解码之后的一次 GPU 转换写出，这一项核的是解码与转换两步合起来的结果。
- `dec_hevc_counters`：第一段 8 位按数组方式解完，提交前后各读一次 `0xE08`，判 `Done` 的增加量等于提交的帧数（8）、`Fail` 与 `Timeout` 不变；输出照样比对，不符只写 `INFO`。P010 转换是 3D 作业，不计入视频作业计数。
- `dec_vp9p2_build`：建 1280×720、P010 输出的 VP9 profile 2 解码器（`ConfigBitstreamRaw` = 1）、一块 10 层 P010 解码纹理与每层一个输出视图，全部建成即通过，随即拆毁；不提交帧。尺寸不取 profile 2 向量的 160×90：电脑上的 NVIDIA 显卡对 VP9 有最小尺寸（160×90 与 66×66 都无法创建解码器），取常见尺寸这一项才能在别家显卡上核对；本驱动的尺寸界包含它。
- 判据与 SKIP/FAIL 的界线照 H.264 七项（上表）。`-save` 在比对失败且不带 `-anyadapter` 时按段名与帧号存 `.nv12` 或 `.p010`（裁剪尺寸，排法同 CRC32）。
- `-d3d11dec` 共十九项：H.264 七项、VP9 三项、HEVC 四项、`dec_vp9p2_build` 与下一节的 AV1 四项。

## `-d3d11dec` 的 AV1 三项

AV1 四项（`dec_av1_array`、`dec_av1_separate`、`dec_av1_10bit`、`dec_av1_counters`）与 `-av1` 组用同一份向量（`vdecprobe_av1_vectors.h` 的八段 libaom 码流）与同一套解析，不另写一份：`vdecprobe_av1dec.h` 的 `Vpda1Walk` 逐帧交出 `DXVA_PicParams_AV1`、`DXVA_Tile_AV1` 表、这一帧全部 tile 组的数据与显示序号，`Vpda1MaxPass` 给出一段的最大宽高。期望是向量头里每个显示帧的 MD5，算法同 `-av1`（`Vpda1Md5Plane`：Y 的可见区，再色度的 U、V 两个分量；8 位每样本 1 字节，10 位取 P010 的 16 位小端样本右移 6 位后按 2 字节小端算）。

- 一帧交三类解码缓冲：`PICTURE_PARAMETERS`（912 字节）、`SLICE_CONTROL`（这一帧的 tile 数 × 16 字节）与 `BITSTREAM`（`Vpda1Walk` 交出的那一段，tile 表的 `DataOffset` 相对它的起点）。解码配置取第一个 `ConfigBitstreamRaw` = 1 的。
- 解码器与输出纹理按一段所有帧的最大宽高建，输出格式按这一段的位深取（8 位 NV12、10 位 P010）；建解码器、解码纹理、暂存与输出视图都走 `vdecprobe_d3d11.h` 按 profile 与格式的公共函数（`VpD3d11BuildDecoderFor`、`VpD3d11DecTextureOf`、`VpD3d11StagingOf`、`VpD3d11OutViewFor`）。读回经同尺寸、同格式的暂存纹理，色度在 `pData + RowPitch × 暂存高度`（两平面格式映射的约定），MD5 按这一帧的显示宽高算。
- `dec_av1_array`：一块 10 层数组（表面池上限 `VPDA1_SURFACE_POOL`），每帧解进它的 `CurrPicTextureIndex` 那一层。`dec_av1_separate`：每个纹理号第一次用时建一块单层纹理与视图，层号恒为 0；`show_existing_frame` 读所指纹理号的那块。两种组织对驱动是同一条路径（纹理号与层号的对应只在折算地址时用一次）。
- `dec_av1_counters`：解第一段 8 位向量，判 `0xE08` 版本 2 的 AV1 段：`Av1Done` 的增加量等于提交的帧数，`Av1Fail`、`Av1Timeout` 不变，输出 MD5 也要相同。等计数落定的写法同 `VpCountersWait`，读的是 `Av1Done`。
- `dec_av1_10bit`：只解 10 位的两段（`av1-1-b10-00-quantizer-40`、`av1-1-b10-23-film_grain-50`，12 个显示帧，后一段带胶片颗粒），P010 输出的 10 层数组。其余三项只解 8 位的六段（NV12 输出）；每项对不归它的段各写一行 `INFO` 指明由哪一项解，不判 PASS 也不判 SKIP。
- AV1 Main 是否报出由内核的节点 2 决定（开关 `VideoAv1`）：没有报出时四项各记 `SKIP`，`-expect-av1 on`（给出，或不给时按节点名推出，见"不给 `-expect-av1` 时按节点名推 AV1 期望"一节）时判 `FAIL`。判据与 SKIP/FAIL 的界线照 H.264 七项；带 `-anyadapter` 时某一段无法创建解码器（电脑显卡不收 66×66）只跳过那一段，其余段仍然比对，探针自己的 DXVA 填写与 MD5 在电脑显卡上就能核对。

## D3D11 各组一次运行

命令行给了几个 D3D11 组，就按 `-d3d11caps`、`-d3d11dec`、`-d3d11mf`、`-d3d11vp`、`-d3d11e2e`、`-d3d11legacy`、`-d3d11jpeg`、`-d3d11mfjpeg` 的固定次序都运行，与命令行里的先后无关；同时给了 D3D9 各组时，它们排在 D3D11 各组之后，次序是 `-d3d9caps`、`-d3d9dec`、`-d3d9mf`、`-d3d9vp`、`-dxvahd`、`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8`。每组之前写一行 `INFO  group <开关>`，全部结束后打一行 `RESULT`，计数是各组的合计。每组各自建 DXGI 工厂、选适配器、建设备并在结束时释放，因此 `adapter` 与 `caps_device` 两行在每组开头各出现一次（`-d3d11legacy` 的 MPEG 与 VP8 两半各一次），按前面最近的 `INFO  group` 行归到所在的组。

D3D11 各组不用 `D3DKMT` 各组的那套前提（节点 1 的视频上下文、日志、命令缓冲）。两类同时给出时只运行 D3D11 各组，并写一行 `INFO` 说明 `D3DKMT` 各组没有运行；`-dump` 给出时只做 `-dump`。

## `-d3d11mf`：经系统 MF 解码器用本设备解 H.264

这一组不建 `D3DKMT` 视频上下文、不开窗口、不绘制，只在显式给出 `-d3d11mf` 时运行、不进缺省组。它和 `-d3d11dec` 的区别在解码器：`-d3d11dec` 走 D3D11 视频接口的 `ID3D11VideoDecoder`（DXVA 交解码器），本组走系统 Media Foundation 的 H.264 解码器 MFT（`CLSID_CMSH264DecoderMFT`），经 `IMFDXGIDeviceManager` 用同一个 D3D11 设备把解出来的帧给到纹理上。选适配器、带视频标志建设备与取视频接口同样复用 `-d3d11caps`/`-d3d11dec` 的 `VpD3d11Open`。设备交给设备管理器之前，探针对它调用 `ID3D10Multithread::SetMultithreadProtected(TRUE)` 打开多线程保护：系统解码器在它自己的线程里用这个设备的上下文，探针在主线程里用立即上下文读回输出，而立即上下文本身不是线程安全的（建设备时不带 `D3D11_CREATE_DEVICE_SINGLETHREADED` 只保证设备的方法可以多线程调用，不保护立即上下文）。电脑上实测：不打开时，`-d3d11dec` 与 `-d3d11mf` 在同一次运行里连续 30 次有 2 次停在读回输出的 `Flush` 里不再返回（主线程的调用栈在显卡用户态驱动的等待中），打开之后 30 次都正常结束。MF 的启停与 COM 初始化、解码器 CLSID 与 NV12 输出类型的回退都照 `vdecvecgen.c`（同目录，向量就是它生成的）。

流程：`CoInitializeEx(COINIT_MULTITHREADED)` 与 `MFStartup(MF_VERSION, MFSTARTUP_FULL)` → `CreateDXGIFactory1`/选适配器/`VpCreateDevice` → `SetMultithreadProtected(TRUE)` → `MFCreateDXGIDeviceManager` 取得 `token`，`ResetDevice(本设备, token)` → `CoCreateInstance(CLSID_CMSH264DecoderMFT)` 取 `IMFTransform` → 发 `MFT_MESSAGE_SET_D3D_MANAGER`（参数交设备管理器）。打开多线程保护与这四步的 `hr` 全 `S_OK` 才 `mf_build` 判过。哪一步不成，按下表判 `mf_build`，`mf_main`/`mf_high`/`mf_counters` 随之 `SKIP`（不传帧）：

| 情况 | 不带 `-anyadapter` 且 `-expect-h264 on`（缺省） | 带 `-anyadapter`，或 `-expect-h264 off` |
|---|---|---|
| `CoCreateInstance` 失败：系统里没有 MF 的 H.264 解码器 | `SKIP` 写 `hr`（与本驱动无关） | `SKIP` 写 `hr` |
| 设备管理器无法创建、`ResetDevice` 失败、解码器不接受设备管理器 | `FAIL` 写 `hr` | `SKIP` 写 `hr` |
| 输入或输出类型无法设置、样本无法交入（`ProcessInput` 失败） | 该段 `FAIL` 写 `hr` | 该段 `SKIP` |
| 输出样本不带 `IMFDXGIBuffer`，或输出帧数少于向量的帧数 | 该段 `FAIL` 写读数 | 该段 `SKIP` |
| 解出但 CRC32 与向量不符 | 该段 `FAIL` | 带 `-anyadapter` 时 `SKIP`；`-expect-h264 off` 且不带 `-anyadapter` 时 `FAIL` |

`-expect-h264 off` 归在右列的原因：开关关着时本设备不报 H.264，系统解码器不在本设备上解，这一组没有要核对的对象；`mf_counters` 此时直接记 `SKIP`。界线的道理同 `-d3d11dec` 的"SKIP 与 FAIL 的界线"。

`mf_main` 与 `mf_high` 各建一个解码器实例。`mf_counters` 再建一个实例把 Main 解一遍，只取读数，不另打 `mf_main` 一行。

传入与比对：设输入类型 `MFVideoFormat_H264`、输出类型 `MFVideoFormat_NV12`（`320×240`），发 `BEGIN_STREAMING`/`START_OF_STREAM`，把 `k_vdv_segments` 的 Main 与 High 两段按解码顺序切成每个图像一个访问单元的起始码整帧样本传入。每个 AU 的边界靠读片头第一个 `ue(v)`（`first_mb_in_slice`）为 0 判定，与 `vdecvecgen.c` 的 `FeedDecoder` 同一判据；High 每帧四片，四片的 `first_mb_in_slice` 依次 0、40、80、120，只有第一片定界，于是四片归进同一个 AU。取输出：`ProcessOutput` 报 `MF_E_TRANSFORM_STREAM_CHANGE` 时用解码器自己给的第一个 NV12 可用类型 `SetOutputType` 重设再继续（手工拼的 NV12 类型会被解码器改写成带真实对齐的版本，本机输出对齐到 `320×256`），报 `MF_E_TRANSFORM_NEED_MORE_INPUT` 才停。每帧输出先 `QueryInterface(IMFDXGIBuffer)` 判样本带它（不带即 `FAIL`），再 `GetResource(IID_ID3D11Texture2D)` 取纹理、`GetSubresourceIndex` 取子资源，用 `GetDevice` 回来的设备指针与交进管理器的本设备比（不等即 `FAIL`；`GetId` 不在这一版 SDK 的 `ID3D11DeviceVtbl` 里，设备管理器把注册进去的设备原样交回，指针比对即"属本设备"的口径）；把该子资源拷到同尺寸的暂存 NV12，映射后按 `RowPitch` 裁 `320×240` 的 Y 与从对齐高度 `256` 行起的 UV 依次算 CRC32（`VpdCrcUpdate`，与 `vdecvecgen` 的 `CrcSample` 同一对齐口径、与 `-h264` 同一条算法），逐帧与 `k_vdv_segments[].Frames` 的显示顺序 CRC 比。Main/High 无 B 帧，输出按显示顺序到达即解码顺序，无需按 POC 重排。

几个取舍与判读边界：

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 整段码流切成每个图像一个 AU 传入 | 系统 MFT 按访问单元推进、有解码延迟：整段一次传入时它只当收到一帧、之后停在 `NEED_MORE_INPUT`，一帧都不出（本机实测）。逐 AU 传入 + `DRAIN` 才把全部帧取出 | 把整段当一个样本传入（输出为 0，误判 FAIL） | [推断] |
| 输出类型报 `STREAM_CHANGE` 时用解码器自己的 NV12 可用类型重设 | 与 `vdecvecgen.c` 的 `SetDecoderTypes` 回退同法：MFT 会用带真实对齐/绑定位的类型改写手工类型；不重设就永远停在改类型这一拍 | 死认手工拼的 NV12 类型、遇 `STREAM_CHANGE` 即停 | [推断] |
| 纹理"属本设备"用 `GetDevice` 指针比对 | 设备管理器把 `ResetDevice` 交进去的设备原样交回，指针即同一 `ID3D11Device`；这一版 SDK 的 `ID3D11DeviceVtbl` 没有 `GetId`/`GetAdapter` | 用 `GetId` 比 LUID（编译不过：无该 vtbl 成员） | [推断] |
| 暂存按对齐高度取 UV 起点 | 本机 MFT 输出是 `320×256`，UV 从第 256 行起；生成向量时 `vdecvecgen` 也是按 `Bytes`/`Pitch` 反推的对齐高度，两边同口径 CRC 才对得上 | 按逻辑 `240` 行取 UV（读进底部填充行，CRC 不符） | [推断] |
| `mf_counters` 经按所选适配器 LUID 打开的 KMT 设备读 `0xE08`，判 `Done` 增加、`Fail` 与 `Timeout` 不变 | 同 `dec_counters`，见"D3D11 组的 KMT 设备"。系统解码器一帧提交几个作业由它决定，因此只判增加，不判增加量等于帧数 | 判 `Done` 的增加量等于帧数 | [推断] |
| `-anyadapter` 下解出但与向量不符记 `SKIP`，不带时记 `FAIL` | 与 `dec_*` 相同：电脑显卡上的输出不是探针的结论；交本驱动才判解码内容 | 在电脑上按向量硬判 MF 内容 | [推断] |

一个反直觉的坑记在这里：`BEGIN_STREAMING`/`START_OF_STREAM` 只能在输入输出类型设好之后发，不能在建解码器时发——在没设类型前发这两条消息，本机会让 `ProcessOutput` 之外的路径走进访问违例（`0xC0000005`）。本实现把这两条放在 `MfOneSeg` 里、设完类型之后。

## `-d3d11vp`：经运行时用视频处理器转换

这一组同样不建 `D3DKMT` 视频上下文、不开窗口、不绘制，只在显式给出 `-d3d11vp` 时运行、不进缺省组。它经 D3D11 运行时向设备取 `ID3D11VideoProcessorEnumerator`、`ID3D11VideoProcessor`、输入视图与输出视图，在 `ID3D11VideoContext` 上设颜色空间、源矩形、目标矩形、旋转、镜像与背景色，用 `VideoProcessorBlt` 画到一张 RGB（8 位、10 位或半浮点）输出纹理，拷到暂存读回，与在 CPU 上按同一颜色矩阵计算的参照逐通道比对。选适配器、带视频标志建设备与取视频接口用 `VpD3d11Open`，与其余 D3D11 组相同。`CreateVideoProcessorEnumerator`、`CreateVideoProcessor` 是 `ID3D11VideoDevice` 的方法，`CheckVideoProcessorFormat` 是枚举器的方法。

`-d3d11vp` 与 `-d3d11e2e` 两组共用一套写法：

- 一套处理器对象（枚举器、处理器、每路的输入纹理与输入视图、输出纹理与输出视图、读回用的暂存）由 `VPP_RIG` 与 `VppRig*` 建立和释放。每一步失败时记下对象、尺寸、格式与 `hr`。
- 一个配置（`VPPCFG`）写明输入输出的格式与尺寸、矩阵与范围、每一路的源矩形、目标矩形与图样错位、旋转、镜像、背景色、平面 alpha、alpha 填充与两个滤镜，以及 NV12 输入纹理的建法（`InPath`：初始数据、或 `DYNAMIC` 加 `BIND_DECODER` 经 Map 写入、或写入后再复制进 `DEFAULT` 加 `BIND_DECODER` 的纹理）。`VppRun` 按配置建对象、设状态、画一次、读回并比对。`-d3d11vp` 的三十三项与 `-d3d11e2e` 的 `vp_nv12_out`、`vp_alpha`、`vp_multi_stream`、`vp_procamp` 都是配置，不各写一遍流程；自适应去隔行的两项要传参考帧、连续处理多帧，各写一遍流程（见下）。
- `VppJudge` 把一个或几个配置合成一行 `TEST`：`vp_rotate` 三个角、`vp_mirror` 两个方向、`vp_alpha` 八种、`vp_procamp` 两个滤镜各合成一项。

### 每一路显式设目标矩形

每次 `VideoProcessorBlt` 之前，探针对每一路输入都调一次 `VideoProcessorSetStreamDestRect(…, TRUE, 矩形)`：专门给了目标矩形的项（`vp_src_dst_rect`、`vp_background`、`vp_multi_stream` 的第二路）用给定的矩形，其余各路用整幅输出 `{0, 0, 输出宽, 输出高}`。

原因：运行时的文档规定，一路的目标矩形没有设置或没有启用时，这一路不向输出写数据 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamdestrect]。本驱动照此处理（[视频处理器参考](../../d3d11-video/video-processor/reference.md) 的"矩形规则"）。电脑上的 NVIDIA 显卡在没有设置时画满整幅输出，漏设目标矩形的程序在那里看不出问题，到本驱动上只得到背景色。探针核对的是处理器的换算，不是这条缺省值，因此一律显式设置。

### 颜色空间与背景色的写法

- 除半浮点输出的两项外，颜色空间用 11.1 版结构 `D3D11_VIDEO_PROCESSOR_COLOR_SPACE`。`Usage` 是"播放或视频处理"的用途位，不区分 YCbCr 与 RGB，探针一律取 0。YCbCr 一侧写 `YCbCr_Matrix`（0 为 BT.601，1 为 BT.709）与 `Nominal_Range`（1 为 16～235，2 为 0～255）；RGB 一侧各位全 0，即全范围。
- 半浮点输出的两项（`vp_fp16_out`、`vp_fp16_out_g10`）两侧都用 2.0 版颜色空间：`ID3D11VideoContext1` 的 `VideoProcessorSetStreamColorSpace1` 与 `VideoProcessorSetOutputColorSpace1`。原因是浮点输出是否为线性光由输出的传输特性决定，本驱动只在两侧都是 2.0 版颜色空间时才做传输特性的换算（[视频处理器设计](../../d3d11-video/video-processor/design.md) 的颜色管线）；只设 11.1 版时驱动实际收到的颜色空间由运行时决定，探针无法确定读数应否线性化。取不到 `ID3D11VideoContext1` 时两项各记 `TEST <名称> SKIP  reason=no_video_context1 …`（写 `QueryInterface` 的 `hr`），不判 `FAIL`。
- 两项的输入都取 `DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601`，输出分别取 `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709` 与 `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`，两项只差输出的传输特性。输入保持 BT.601 而不改 P709 的理由：本驱动把 `P601` 的原色记作 `SMPTE170M`，判断要不要换算原色时按有效原色把 `SMPTE170M` 当 `BT.709`，与输出的 `P709` 算同一组，因此两项都不做原色换算，输入矩阵仍是 BT.601 有限范围，参照与其余各项相同。
- 浮点输出的线性化：输出为 2.0 版 `G22`、或任一侧用 11.1 版颜色空间时不线性化，读数带 2.2 次幂的编码；输出为 2.0 版 `G10` 时驱动按纯 2.2 次幂（不是 sRGB 分段曲线）解码到线性光。`vp_fp16_out` 核对前一种，参照不线性化；`vp_fp16_out_g10` 核对后一种，参照在颜色矩阵之后按 `VprGamma22ToLinear8` 换成线性光，再按 0～1 对应 0～255 换 8 位。
- 背景色用 RGBA 形式：`VideoProcessorSetOutputBackgroundColor` 的第三个参数 `YCbCr` 取 `FALSE`。取 `TRUE` 时同样的四个数被当成 Y、Cb、Cr、A：背景 (128, 0, 128) 会画成 (128, 152, 0)。

### 判据

参照在 CPU 上按同一颜色矩阵算，逐通道误差不超过 2。参照用纯函数写在 `vdecprobe_vp.h` 的上半（`vdecprobe_test_vpp.c` 定义 `VDECPROBE_VP_PURE` 后只编这部分逐值单测）：

| 入口 | 算法 | 定点写法 |
|---|---|---|
| `VprRgbToYuv`（8 位 RGB→YCbCr，601/709、有限/全幅） | 亮度系数取标准浮点值的 ×10000 整数化（601 的 0.299/0.587/0.114、709 的 0.2126/0.7152/0.0722），每一项一次舍入 | 有限：`Y = 16 + round(luma×219/255×10⁴)`；色度：`Cb = 128 + round((B×10⁴−luma)×224 / (510×(10⁴−kb)))`，`Cr` 用 `kr` |
| `VprYuvToRgb`（YCbCr→8 位 RGB） | 色度增益按 [矩阵][范围] 查 ×1024 定点表 | 有限亮度先转回 ×1024 域 `round((Y−16)×255×1024/219)`，加色差项后一次舍入 |
| `VprRgbToYuv10` / `VprYuv10ToRgb`（P010） | 同上在 10 位刻度（有限 Y 64..940、色度差 ±448）与 ×4096 域 | — |
| `VprF16To8` / `VprR10To8`（半浮点 / 10 位输出解码） | IEEE754 half `(1+m/1024)×2^(e−15)`×255 四舍五入并夹 0..255；10 位线性 ×255/1023 | — |
| `VprIsBlockCenter`（输出里的块中心） | 8 像素的块缩放后在输出里长 `8×目标长/源长`，中心在它的一半处 | 一比一取每块第 4 个像素，放大 2 倍取第 8 个，缩小到 1/2 取第 2 个 |
| `VprGamma22ToLinear8`（线性光输出的参照） | `255×(V/255)^2.2` 四舍五入，与本驱动着色器对 `G22` 的解码相同：开发板实测 128 读到 56、191 读到 135 | 浮点 `pow`，255 直接回 255 |
| `VprFilterRgb`（亮度与对比度） | 滤镜作用在 RGB 上，分量按 0..1：先 `out = c×in + 0.5×(1−c)`，再 `out = in + b`，最后夹到 0..1 | 系数是整型 `Level` 乘运行时报的 `Multiplier` |

十种块色在四种矩阵与范围的组合下，经整数模型往返的逐通道差最大为 1，不超过容差 2。

输入图样与比对范围：

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 输入按 8×8 平坦块排（块色行主序循环黑、白、灰 128、红/绿/蓝/青/洋红/黄的 75% 值 191、暗灰 64），每种格式各自排成 NV12、P010、YUY2、AYUV 或 BGRA 的初始数据 | 平坦块使缩放、旋转、镜像后的插值只影响块边界 | 逐像素渐变，缩放后每个像素都带插值差 | [推断] |
| 只比每个块在输出里的中心像素（`VprIsBlockCenter`），逐通道误差超过 2 计数 | 块中心离边界最远。按输入的块长在输出里取"第 4 个像素"是错的：放大 2 倍后取到的是输出块的 1/4 与 3/4 处，后者离块边界只有 2 个输入像素，取样核比双线性宽的缩放器会把邻块的颜色带进来（电脑上的 NVIDIA 显卡实测最大偏差 17） | 全帧逐像素比；按输入的块长取点 | [推断] |
| 一个配置里比对的块中心为 0 个时判 FAIL | 没有比对的一次运行不能算通过 | 计为通过 | [推断] |
| 旋转、镜像对图样做坐标逆变换（`VprMapBack`）后核对块色 | D3D11 旋转顺时针 90° 输出 (x,y)←输入 (y,S−1−x)、270°←(S−1−y,x)、180°←(S−1−x,S−1−y)，镜像按轴翻转；这几项输入输出同尺寸、不带矩形 | 正变换（一个输出像素对应的输入位置才是唯一的） | [推断] |
| 色度样本取 2×2 组左上像素的颜色 | 块是平坦的，组内四个像素同色，色度的取样位置不影响块中心 | 按色度位置插值 | [推断] |
| `vp_full_range` 的矩阵取 BT.709 | 全幅的一项只要求输入标称范围为 0～255，矩阵任取一种；601 已由其余各项覆盖 | — | [推断] |

### SKIP 与 FAIL 的界线

| 情况 | 不带 `-anyadapter`（对本驱动） | 带 `-anyadapter`（在别的显卡上核对探针本身） |
|---|---|---|
| 适配器或设备取不到 | `adapter` 或 `caps_device` 判 `FAIL`，其余各项 `SKIP` | 同左 |
| 枚举器、处理器、输入或输出纹理、视图、暂存无法创建 | `FAIL`，说明写对象、尺寸、格式与 `hr` | `SKIP`，写同样的说明 |
| `CheckVideoProcessorFormat` 没有报所需的输入位或输出位，能力没有报所需的滤镜或输入路数，取不到 `ID3D11VideoContext1`（镜像） | `FAIL`，说明写读数 | `SKIP` |
| `VideoProcessorBlt` 返回失败，或输出无法映射读回 | `FAIL` 写 `hr` | `SKIP` |
| 画出来但块中心超差 | `FAIL`，前 5 处读数在 `INFO` | `FAIL`，读数是该显卡的 |
| 取不到 `ID3D11VideoContext1`（半浮点输出两项的 2.0 版颜色空间） | 两项各记 `SKIP  reason=no_video_context1` | 同左 |

前四行由 `VpUnbuilt` 判，道理与 `-d3d11dec` 的"SKIP 与 FAIL 的界线"相同：探针要核对的正是这些对象，记 `SKIP` 时一项也没画的一次运行会以 `fail=0` 结束。几个配置合成一项时，有一个超差判 `FAIL`；否则有一个没有画成，按第一个没有画成的原因判。最后一行在两项运行之前单独判：2.0 版颜色空间接口是运行时提供的接口，取不到时两项无从核对，记 `SKIP` 并写原因。

### 电脑显卡上的判读

带 `-anyadapter` 时这一组在电脑上核对的是探针本身：对象建得成、`VideoProcessorBlt` 画得出、读回能比对、参照与一块成熟显卡的输出相符。电脑上的 NVIDIA GeForce RTX 4070 SUPER 实测原有十六项里 15 项 PASS，1 项 FAIL（后四项全部 PASS，见 [testing.md](testing.md) 的 `-d3d11vp` 一节）：

| FAIL 项 | 读数 | 判读 |
|---|---|---|
| `vp_fp16_out` | 期望 128 得 56、期望 191 得 135 | 输出设为 2.0 版 `G22` 时，该显卡仍把 `R16G16B16A16_FLOAT` 输出当作线性光：56/255 ≈ (128/255)^2.2，135/255 ≈ (191/255)^2.2。同一显卡在 `vp_fp16_out_g10`（输出 `G10`）上与线性化的参照相符、判 PASS。本驱动按输出的传输特性决定：`G22` 不线性化（[视频处理器参考](../../d3d11-video/video-processor/reference.md) 的"FP16 输出的线性化"）。参照按本驱动 |

### 新增十三项与路径核对

新增的十三项对应视频处理前端分流到 RGA3 的各条路径：NV12 缩小与放大、BT.601 全幅、NV12 转 NV12、B8G8R8A8 转 NV12、R8G8B8A8 输出、90 度旋转加水平镜像、YUY2 的 180 度旋转、YUY2 的 90 度旋转（交 GPU）、带偏移的输出目标矩形、上下留边的信箱（交 GPU）、两层（第 0 路 NV12 整幅，第 1 路 B8G8R8A8 放大到目标矩形 (36,36)-(164,164)、平面 alpha 0.5 与像素 alpha 128）与 96×96 的下限尺寸。图样与判据沿用其余各项：8×8 平坦块、仅比块中心、逐通道容差 2。多路叠层时，当上层混合系数（`As×Ap`）小于 1.0，下层按 `1 − As×Ap` 透出并参与输出颜色计算 `[参考: ext-src/ms-learn-dxva-api/nf-d3d11-id3d11videocontext-videoprocessorsetstreamalpha.md:83]`，因此 `VprMultiLayerCenter` 从顶层往下检查全部可见层（遇到混合系数不小于 1.0 的不透明层停止），要求每一可见层在该像素均处于各自的块中心；`vp_rga_two_layer` 的第 1 路目标起点取 `(36,36)`，使放大 2 倍后的 64 个块中心 `(44+16m, 44+16n)` 与第 0 路的块中心 `(8k+4)` 重合，避开第 0 路 NV12 4:2:0 色度在块边界 `(8k)` 处的跨块上采样插值 `[参考: ext-src/ms-win32-medfound/desktop-src/medfound/recommended-8-bit-yuv-formats-for-video-rendering.md:50-52、323-371]`。

期望路径登记在 `vdecprobe_vp.h` 上半的 `k_vprRoute`（纯函数段）：`-d3d11vp` 十三项、`-d3d9vp` 与 `-dxvahd` 各两项。名字不在表里的项（原有各项与 `-d3d11e2e` 的各项）不核路径。组入口在所选适配器上另开一个 KMT 设备读 Escape 0xE08，每一项在画之前与之后各读一次 RGA3 提交计数：期望 RGA3 的项要求至少加 1，期望 GPU 的项要求不变。0xE08 的 VIDEO_STATE 版本不带 RGA3 段时，组入口写一行 `INFO  route not checked (VIDEO_STATE version <v> has no RGA3 section)`，此后只比像素；带 `-anyadapter` 时同样不核路径，写一行说明。`-expect-vphw off` 把每一项的期望路径都换成 GPU，配合适配器键 `VideoVpHw` = 0 时驱动把全部视频处理交 GPU 绘制。RGA3 提交计数读自版本 7 出参（1048 字节）之后的首个 32 位；该段的位置为推断 [推断]，契约头并入 RGA3 段之后按其核对。

输出为 NV12 的有三项：`vp_rga_nv12_nv12_scale`、`vp_rga_bgra_nv12_709` 与 `vp_rga_target_offset`。设 709 输出的两项（前两项）把输出矩阵设为 BT.709（`VPPCFG` 的 `OutMatrix`）；`vp_rga_target_offset` 不设 `OutMatrix`，与其余各项按 BT.601 有限范围。`vp_rga_rgba_out` 的输出按 R8G8B8A8 的字节序（R、G、B、A）解码。

电脑显卡的判读：`vp_rga_two_layer` 在 NVIDIA GeForce RTX 4070 SUPER 上 PASS（832 处块中心全部在容差 2 以内）；另三项新用例在该显卡上 FAIL，均为该显卡自身的偏差（见 [testing.md](testing.md)）。`vp_rga_nv12_bgra_709_down` 在视频缩放路径上按亮度坐标取输入 NV12 的色度；`vp_rga_nv12_nv12_scale` 的色度 Cb、Cr 逐点相同，亮度越出有限范围 16～235，输出成了全幅范围的 2、246 等。`vp_rga_rot90_hflip` 把水平镜像做在旋转之前（`VideoProcessorSetStreamMirror` 的原文写三者的次序是旋转、镜像、源裁剪），参照按原文的次序算。本驱动的参照按 4:2:0 的色度位置与原文的次序算，这三项在开发板上核对。

### 自适应去隔行两项

`vp_deint_adaptive` 与 `vp_deint_adaptive_order` 走速率转换第 0 项（自适应去隔行）：每帧把过去、当前、将来三张 NV12 纹理按流结构的 `ppPastSurfaces`、`pInputSurface`、`ppFutureSurfaces` 交给 `VideoProcessorBlt`，每帧的 `OutputIndex` 取 0、1 各画一次，连续 5 帧。两项都在画之前查第 0 项的 `ProcessorCaps`：没有 `D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_ADAPTIVE`、或 `PastFrames`、`FutureFrames` 有一个小于 1 时记 `SKIP`（原因行写 `rate conversion item 0 does not report adaptive deinterlacing …: adaptive deinterlacing not reported`），不判失败；本驱动在没有 IEP2 节点时只报 bob，这两项因此是 `SKIP`。`vp_deint_adaptive` 另要第 1 项（bob）的处理器作对照：`RateConversionCapsCount` 小于 2 时也记 `SKIP`（原因行写 `rate conversion item 1 (bob) is not reported …: adaptive deinterlacing not judged`）；只有一项的适配器分不出"用了时间方向信息"与"只在场内插值"。两项都打印 IEP2 预期的作业数（每帧一次作业、一帧的第二场输出复用第一次的输出，5 帧共 5 次）。

图样与判据：

| 子测试 | 图样 | 判据 |
|---|---|---|
| `vp_deint_adaptive` | NV12 128×64，亮度 4 行一个周期：第 4k、4k+1 行 64，第 4k+2、4k+3 行 192；色度 128。三张内容相同的纹理作上一、当前、下一帧 | 取第 5 帧两次输出（第 0 项）与同一帧在第 1 项（bob）上的两次输出。只判各输出要补出的行：输出 0（顶场帧）补第 4k+1、4k+3 行，输出 1（底场帧）补第 4k、4k+2 行；每行取 8 个点（x = 8 + 16j）。自适应读数与原值之差的两倍不大于 bob 读数与原值之差。本驱动的 bob 在这些行把同场相邻两行平均（64 与 192 之间读 128，与原值差 64），门限因此是 32 |
| `vp_deint_adaptive_order` | NV12 128×64，灰底（亮度 64、色度 128）上一个 16×16 的亮块（亮度 192）：第 k 帧顶场的块在 x = 8 + 16k、在偶数行，底场的块在 x = 16 + 16k、在奇数行；连续 5 帧，每帧以上一帧作过去、下一帧作将来（首尾帧取自己） | 第 3 帧输出 0（顶场帧）亮块的横向质心在 8 + 16×3 + 8 = 64 ± 2，输出 1（底场帧）在 16 + 16×3 + 8 = 72 ± 2。打印两个输出的质心与亮点数 |

写法的理由：

- `vp_deint_adaptive` 的 4 行周期图样在同一场内逐行交替（64、192），在整帧里又是两行一组交替，不会被当成梳状；bob 只在场内插值，读到的都是相邻两场的平均值，与"用了时间方向信息"的输出可分。判"比 bob 更近原值"而不判绝对值：IEP2 的梳状检测与边缘插值策略对具体图样的输出没有原文，绝对期望只能上板测。
- `vp_deint_adaptive_order` 用移动的小块判场序：静止内容两个输出相同，分不出顶场帧与底场帧是否取反；亮块每帧只移动 16 像素，不闪烁。
- 两项都只用离屏纹理：输入是 `D3D11_USAGE_DEFAULT` 的 NV12 纹理，输出是 NV12 渲染目标，读回经同格式的暂存纹理；屏上不画任何东西。输出设成 BT.601 有限范围、输入也是同一矩阵与范围，NV12 进 NV12 出的亮度因此原样可比。

## `-d3d11e2e`：解码端到端与其余视频处理项

这一组不建 `D3DKMT` 视频上下文、不开窗口、不绘制，只在显式给出 `-d3d11e2e` 时运行、不进缺省组。它把解码出来的 NV12 送进视频处理器转成 BGRA，再核对 NV12 输出、alpha、两路叠层、去隔行、亮度与对比度滤镜，以及处理器对象反复建立与释放。选适配器、建设备与取 H.264 profile 用 `VpD3d11Open` 与 `VpD3d11GrabH264`，解码对象用 `-d3d11dec` 的 `VpDecSetBuild` 与 `VpD3d11DecodeFrame`，处理器对象、配置与判定用上一节的 `VPP_RIG`、`VppRun` 与 `VppJudge`。每次 `VideoProcessorBlt` 之前同样对每一路显式设目标矩形。SKIP 与 FAIL 的界线同上一节。

七个子测试：

| 子测试 | 做法 | 期望值与判据 |
|---|---|---|
| `e2e_h264_bgra` | 一段 MF 向量的前几帧用 D3D11 解码器解进 NV12 纹理数组，每帧解进它的表面号那一层；逐帧把那一层拷回一份，再用处理器（输入视图建在同一层上）转 BGRA 读回 | 每 8 像素取一点：读回的 NV12 在这一点的 Y 与所在 2×2 组的 Cb、Cr 按 BT.601 有限范围算 RGB，与处理器的 BGRA 逐通道比 ≤2。没有 H.264 profile 时，`-expect-h264 on`（缺省）且不带 `-anyadapter` 判 `FAIL`，否则 `SKIP`；解码对象无法创建、这一帧没有交进去或无法读回，按上一节的界线判 |
| `vp_nv12_out` | BGRA 输入的图样转 NV12 输出 | 块色按 BT.601 有限范围算 Y、Cb、Cr，与读回的亮度和所在 2×2 组的色度逐分量比 ≤2 |
| `vp_alpha` | 八个配置：第 0 路平面 alpha 0.5 一次；alpha 填充 `OPAQUE`、`BACKGROUND`、`DESTINATION`、`SOURCE_STREAM` 各一次；B8G8R8A8 输入、每个像素 alpha 128 的三次：平面 alpha 1.0（`pixel-0.5`）、平面 alpha 0.5（`pixel-plane`）、不启用流 alpha（`pixel-disabled`） | 平面 alpha：与黑色背景混合，R、G、B 是源色的一半。四种填充：R、G、B 不变；`OPAQUE` 另判输出的 A 通道为 255。像素 alpha：混合系数是像素 alpha 乘平面 alpha（`Cd = Cs·(As·Ap) + Cd·(1 − As·Ap)` [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamalpha]），`pixel-0.5` 是源色的一半，`pixel-plane` 是源色的四分之一（取两者中较小的一个会得一半）；不启用流 alpha 时不做混合，R、G、B 不变 |
| `vp_multi_stream` | 两路 NV12。第 0 路铺满整幅输出；第 1 路的块色错一位，源矩形与目标矩形都是右半幅 (32,0)-(64,64) | 左半幅是第 0 路的块色，右半幅是第 1 路的块色。只画出其中一路时有一半对不上 |
| `vp_deint_bob` | 一帧隔行的 NV12，内容描述与流的帧格式都是顶场优先；`OutputIndex` 取 0、1 各画一次 | `OutputIndex` 0 的每个带中心是顶场的颜色，1 的是底场的颜色，各 64 点全部相符。见下面"去隔行的图样" |
| `vp_procamp` | 两个配置：亮度 `Level` 32 一次，对比度 `Level` 160 一次 | 块色先按矩阵往返，再按 `VprFilterRgb` 作用滤镜，逐通道比 ≤2。见下面"滤镜的模型" |
| `vp_loop` | 建一套处理器对象、画一帧、释放，50 次 | 每轮都画得成时只打印读数：每轮一行输入纹理与输入视图的引用数、本进程的私有提交字节数与句柄数（`VpProcReading`），末行写首尾读数的差；没有 `TEST` 行。某一轮无法创建或画不成时按上一节的界线判 |

### 去隔行的图样

64×64 的帧按 8 行一条带。带 b 里顶场的行（偶数行）是第 2b 号块色，底场的行（奇数行）是第 2b+1 号块色。色度按隔行 4:2:0 排：色度第 c 行属于第 `c & 1` 场，对应亮度的带是 `c / 4`。同一条带里同一场的各行因此同色：bob 在一场之内补出缺的行时，用到的行都在带内，带中心那一行的期望值与补行的算法无关。把两场混在一起的实现，两次的输出都是两种颜色的平均。

几处写法的理由：

- bob 去隔行的能力位报在 `GetVideoProcessorRateConversionCaps` 的 `ProcessorCaps`（`D3D11_VIDEO_PROCESSOR_PROCESSOR_CAPS_DEINTERLACE_BOB`，值 `0x2`），不在 `GetVideoProcessorCaps` 的 `FeatureCaps` 里；`FeatureCaps` 的 `0x2` 是另一项能力。探针读前者，没有报时按"能力没有报"判。
- 相邻两行各一种颜色的图样不能用：bob 补出的行是同一场上下两行的插值，两行颜色不同时补出的是混合色，与任何一场的颜色都不相符。
- 色度按帧（逐行）排也不能用：隔行内容的色度行是分场的，按帧排时每一场获得的色度有一半是另一场的。

电脑上的 NVIDIA 显卡实测两次各 64 点全部相符（`OutputIndex` 0 的 (4,4) 读到 (0,0,0)，1 读到 (255,255,255)）。

### 滤镜的模型

亮度与对比度的期望值取本驱动的定义（[视频处理器参考](../../d3d11-video/video-processor/reference.md) 的"四项滤镜进颜色矩阵"与"滤镜范围"）：滤镜作用在颜色矩阵输出的 RGB 上，分量按 0..1；对比度以 0.5 为中心缩放，亮度直接相加；实际系数是 `Level × Multiplier`。本驱动报亮度 −100～100、乘数 0.01，对比度 0～200、缺省 100、乘数 0.01，因此 `Level` 32 是亮度 +0.32，`Level` 160 是对比度 1.6。探针从 `GetVideoProcessorFilterRange` 读范围与乘数，写一行 `INFO`；`Level` 不在报出的范围内、或能力没有报这个滤镜时按"能力没有报"判。

滤镜的幅度与作用的位置由各家驱动自定，运行时的文档只规定"实际值 = `Level` × `Multiplier`"。电脑上的 NVIDIA 显卡因此 FAIL，属显卡与本驱动的定义不同：

| 配置 | 该显卡的范围 | 读数 | 判读 |
|---|---|---|---|
| 亮度 `Level` 32 | −101～101，乘数 1.0 | 黑 (0,0,0) 得 (32,32,32)，红 (191,0,1) 得 (223,32,32) | 每个分量加 32 个 8 位码值。该显卡的"实际值"以 8 位码值为单位；按本驱动的定义乘数 1.0 是加满 |
| 对比度 `Level` 160 | 40～160，缺省 100，乘数 1.0 | 灰 128 得 205，红 (191,0,1) 得 (225,34,35) | 增益是 `Level / 100` = 1.6，支点在黑，不在 0.5 |

对电脑显卡的判读同上一节：带 `-anyadapter` 时核对的是探针本身，这块显卡上七项里 `e2e_h264_bgra`、`vp_nv12_out`、`vp_alpha`、`vp_multi_stream`、`vp_deint_bob` PASS，`vp_procamp` 因上表的差别 FAIL，`vp_loop` 只打印读数。

## `-d3d9caps` 与 `-d3d9dec`：经 D3D9 运行时查能力与解码

这两组走 D3D9 的 DXVA2 路径：`Direct3DCreate9Ex` 建一个窗口化设备（窗口不显示、后备缓冲 1×1），`DXVA2CreateVideoService` 取 `IDirectXVideoDecoderService`，能力经它的 `GetDecoderDeviceGuids`、`GetDecoderRenderTargets`、`GetDecoderConfigurations` 查，解码经 `CreateSurface`、`CreateVideoDecoder` 与 `IDirectXVideoDecoder` 的四步交进去。它们与 D3D11 各组互不依赖，也不建 `D3DKMT` 视频上下文、不提交寄存器写表、不读驱动日志。

### 期望的解码 GUID 表由视频状态与开关推出

`d9_caps_guids` 的期望不是写死的一张表，而是按 `0xE08 VIDEO_STATE` 的节点状态与三个 `-expect-*` 开关计算出来的（纯函数 `Vpd9CapsWant`），条件与 D3D11 一侧的 `BuildProfilePlan` 逐项相同：

| 条件 | 报出的 profile |
|---|---|
| 节点 1 可用（读数被认、`VideoEnable` = 1、`Running` = 1、`Nodes` 不少于 2） | VP9 profile 0 与 profile 2（没有专利开关） |
| 节点 1 可用且 H.264 的专利开关打开（`-expect-h264 on`） | H.264 |
| 节点 1 可用且 HEVC 的专利开关打开（`-expect-hevc on`） | HEVC Main 与 Main10 |
| 节点 2 可用（版本 2 及以上、`Nodes` 不少于 3）且 `-expect-av1 on`（给出，或按节点名推出） | AV1 Main |

`-expect-av1` 未给出时，探针按节点元数据推出 on 或 off（见下一节），只有节点元数据查不到时 AV1 才记作"允许报出、不要求也不禁止"：报告了不判错，没有报告也不判错。视频不可用（`VideoEnable` = 0、`Running` = 0、读数不被认）时一个 profile 都不应报，`-expect-video off` 因此不必另设一条判据。

### 不给 `-expect-av1` 时按节点名推 AV1 期望

D3D11 与 D3D9 各组运行之前，不给 `-expect-av1`、也不带 `-anyadapter` 时，探针推一次 AV1 期望，两侧共用（`VpAv1ExpectQuery` 查询，纯函数 `VpAv1ExpectFromNodes` 判定）：

1. 打开本驱动的适配器（给了 `-Luid` 用它，否则取枚举里第一个回答 `QKGR` 的）。
2. 对节点序 0 发 `D3DKMTQueryAdapterInfo(KMTQAITYPE_NODEMETADATA)`，确认这条查询可用。
3. 按节点序 1、2、3…… 逐个查，查到第一个查不到的为止；写一行 `INFO` 列出各节点序的名字与引擎类型。
4. 有名字为 `VDPU981`、引擎类型为 `DXGK_ENGINE_TYPE_VIDEO_DECODE`（2）的节点时期望 AV1 报出，否则期望不报。推出的结果与给了 `-expect-av1 on` 或 `off` 时的判法相同。

这条规则与驱动按节点名找视频单元相同。`VIDEO_STATE` 的节点个数不能区分 AV1：开发板实测 AV1 关、编码开时内核报 `vdec: nodes 3 (node 1 VDPU381, node 2 VEPU580)`，AV1 开、编码关时报 `vdec: nodes 3 (node 1 VDPU381, node 2 VDPU981)`，两种情况的节点个数都是 3。

第 1 或第 2 步失败时写一行原因，`-expect-av1` 仍按未给出处理（D3D9 一侧按 `VIDEO_STATE` 的 `Nodes` 不少于 3 判节点 2 可用、AV1 记"允许"，D3D11 一侧不判有无）。命令行给出的 `-expect-av1 on|off` 优先，不查节点元数据。

### 预期全不报时 `GetDecoderDeviceGuids` 的失败

预期一个解码 profile 都不报时（给了 `-expect-video off`，或读到了 `VIDEO_STATE` 且推出的期望表为空），D3D9 组调 `GetDecoderDeviceGuids` 的各处同样接受"成功且 0 个"与"失败"两种结果（纯函数 `Vpd9GuidsJudge`）：

- `d9_caps_guids` 判通过，`INFO` 行写出 `hr` 与个数；
- 依赖 GUID 列表的项（`d9_caps_formats`、`d9_caps_config`，以及 `-d3d9dec` 解码前核对 profile 是否报出的一步）记 `SKIP`，原因 `no decoder GUID is reported`，并写 `hr` 与个数。

预期有 profile 报出时，`GetDecoderDeviceGuids` 失败仍判失败。

依据：

- D3D9 运行时在驱动对 `GETDECODEGUIDCOUNT` 回 0 个时，不再调驱动，自己向应用返回 `E_FAIL`（`0x80004005`）`[开发板]`：开发板实测 `VideoEnable` = 0 时用户态驱动日志写 `GetCaps video decode type=14 (GETDECODEGUIDCOUNT) … -> hr=0x0 reason=ok (count=0 written=4)`，探针随后读到 `GetDecoderDeviceGuids failed (hr=0x80004005)`。这一行为没有文档原文。同一设置下 D3D11 运行时对 0 个 profile 回答成功。
- Media Foundation 的 DXVA2 解码先调 `GetDecoderDeviceGuids`，再在返回的数组里找自己的 GUID [参考: ext-src/ms-win32-medfound/desktop-src/medfound/supporting-dxva-2-0-in-media-foundation.md:48]；ffmpeg 在它失败时写 "Failed to retrieve decoder device GUIDs" 并放弃硬件解码 [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2.c:396-400]。应用对"失败"与"0 个"的处理相同，因此视频关闭时两种结果都是正确的回答。

`VIDEO_STATE` 经 `D3DKMTEscape` 发，要 `D3DKMT` 的适配器句柄，而 D3D9 运行时不把它的句柄交给应用。探针因此按所选适配器的 LUID 另开一个 `D3DKMT` 适配器、建一个 `D3DKMT` 设备，只用来发 Escape，组结束时销毁并关闭。读的是同一个码，不读写视频寄存器，不要求管理员。版本 1 的出参是 64 字节、版本 2 是 104 字节，探针按 104 字节要、回填不少于 64 就认，版本与大小对不上时写读数并按"读数不被认"判。

选适配器与 D3D11 各组同一套公共选法（`mesa/tests/common/adapterpick.h` 的 `adpick_select`）：探针对 D3D9 枚举到的每个适配器取说明、厂商号与 `GetAdapterLUID`，按 LUID 查 `D3DKMT_ADAPTERTYPE` 的类型位（`VpAdapterTypeBits`），交给选法；选法排除间接显示设备与不能渲染的适配器，说明含 RK3588 且厂商号为 `0x50434b52` 的是候选，取序号最小的。开发板上间接显示驱动（虚拟显示器）的适配器与本驱动的说明、厂商号相同，只按厂商号会选到它。`-adapter <序号>` 给出时用那一个；它的 LUID 与选法选中的那个相同时算本驱动，不同（或选法没有选中任何一个）时算别家。D3D9 给同一块 GPU 的每个显示输出各一个序号，各序号的 LUID 相同，开发板接两个显示口时用 `-adapter` 选本驱动的第二个输出仍算本驱动。

用的适配器不是本驱动时（LUID 与选法选中的那个不同），`d9_caps_guids` 记 `SKIP` 并写"没有为这块适配器开 KMT 设备"：别家显卡没有这个码，按本驱动的开关推出的期望对它没有意义。`d9_caps_formats` 与 `d9_caps_config` 仍然运行：它们只核"每个 profile 的解码目标格式"与"有一项可读懂的配置"，别家显卡上不符时同样记 `SKIP`。

### 解码目标、表面号与一帧的提交

`CreateSurface` 一次建一串表面（`BackBuffers` 传"表面数 − 1"），这串表面原样交给 `CreateVideoDecoder`，位流的表面号就是数组下标：H.264 的 `CurrPic.Index7Bits`、VP9 的 `CurrPic.Index7Bits`、HEVC 的 `CurrPic.Index7Bits`、AV1 的纹理号都按这个下标取表面。表面数与 D3D11 一侧同一份：H.264 取"每帧表面号加一"与"参考帧数加一"中较大的一个（不少于 2），VP9 与 AV1 取表面池上限（10），HEVC 取 17。

一帧的提交是 `BeginFrame`（交这一帧的表面）→ 逐类 `GetBuffer` 填好 `ReleaseBuffer` → `Execute` → `EndFrame`。`Execute` 的缓冲描述用应用层的类型（`DXVA2_PictureParametersBufferType`、`DXVA2_InverseQuantizationMatrixBufferType`、`DXVA2_SliceControlBufferType`、`DXVA2_BitStreamDateBufferType`），`DataOffset` 为 0、`DataSize` 是这一块的字节数；片控制与码流两块另写这一帧的宏块数（H.264 是宏块数、HEVC 是 CTB 数，VP9 与 AV1 不写）。DXVA 结构本身不在这里再填一遍：H.264 用 `-h264` 组的 `VP_PICTURE`，HEVC 用向量头里每帧的 `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC` 与片表，VP9 用 `Vpp9FrameBuild`，AV1 用 `Vpda1Walk` 逐帧交出的结构与 tile 表。

解码配置取该 profile 与描述的第一项 `ConfigBitstreamRaw` 等于期望值的配置（H.264 是 2，其余是 1）：探针交的片控制只有这一种读得懂。没有这种配置时退回第 0 项并写一行 `INFO`，与 D3D11 一侧同一做法。

### 读回：只读 Lock 解码目标

读回是只读 Lock 解码目标，按裁剪后的尺寸算 CRC32（AV1 算 MD5）：先亮度 `Height` 行、再色度 `Height/2` 行，每行 `Width` 个样本（10 位每样本 2 字节），色度平面从"表面高度 × 行距"起。本驱动的解码目标在 Lock 时把该表面按逻辑高度复制到暂存（[Lock 与上传](../../../d3d9/resources/lock/README.md) 的"视频格式表面与压缩缓冲"一节），色度就在 `Height × 行距`。

本驱动的适配器上只直接 Lock：解码目标的暂存复制正是被测的路径，Lock 失败时该项判 `FAIL`，说明写对象、尺寸、格式与 `hr`。别家显卡的 D3D9 驱动不保证能 Lock 解码目标，Lock 失败时探针经 `GetRenderTargetData` 把它拷到同尺寸的系统内存表面再 Lock，写一行 `INFO`；拷出来的排法同样是色度在 `Height × 行距`。三处读回（`-d3d9dec` 的 CRC32 与 MD5、`-d3d9mf` 的输出表面、`-d3d9vp`/`-dxvahd` 读解出的第一帧）共用 `Vpd9ReadLock` 与 `Vpd9ReadUnlock`。

### SKIP 与 FAIL 的界线

| 情况 | 本驱动的适配器 | 别家显卡（`-adapter` 选到的） |
|---|---|---|
| 适配器或设备取不到 | `d9_adapter` 或 `d9_device` 判 `FAIL`，其余各项 `SKIP` 写原因 | 同左 |
| `VIDEO_STATE` 读不到 | `d9_caps_guids` 判 `FAIL` 并写 NT 码与信封状态 | `SKIP` 写"没有开 KMT 设备" |
| `GetDecoderDeviceGuids` 失败或回 0 个，且预期一个 profile 都不报 | `d9_caps_guids` 通过并在 `INFO` 写 `hr` 与个数；依赖 GUID 列表的项记 `SKIP`，写 `no decoder GUID is reported` 与 `hr` | 同左 |
| `GetDecoderDeviceGuids` 失败，且预期有 profile 报出 | 判 `FAIL` 并写 `hr` | `SKIP` 写同样的说明 |
| 表面、解码器无法创建，或某一步被拒 | 该项判 `FAIL` 并写对象与 `hr` | `SKIP` 写同样的说明 |
| 解出但与向量不符 | 判 `FAIL`，说明写第一处不符的帧号、表面号与两个 CRC32（AV1 是 MD5），每帧的读数在 `INFO` | `SKIP`，说明同左（别的显卡的输出不是探针的结论） |
| 没有某个 profile | `-expect-h264`、`-expect-hevc` 缺省为 on，on（含缺省）时判 `FAIL`，`off` 时记 `SKIP`；`-expect-av1` 未给且节点元数据查不到时记 `SKIP`。VP9 没有开关：读到 `VIDEO_STATE` 且按它推出的期望表要求 profile 0（节点 1 可用）时，没报出判 `FAIL` 并写读数；读不到状态时记 `SKIP` | 各记 `SKIP` |

不带 `-adapter` 时只认本驱动的适配器，没有就 `d9_adapter` 判 `FAIL` 并写"枚举到的适配器里没有本驱动的"。带 `-adapter <序号>` 时序号落在枚举之外也判 `FAIL`，说明里写"D3D9 运行时只枚举接了显示输出的适配器"。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 期望 GUID 表由 `VIDEO_STATE` 与开关推出，不写死 | 开发板上两个专利开关与 AV1 节点会变；写死一张表时开关关着的一次运行必然失败 | 按"应当报的六个"硬判 | [推断] |
| `VIDEO_STATE` 经按 LUID 另开的 KMT 设备读 | D3D9 运行时不把它的 `D3DKMT` 句柄交给应用；`0xE08` 是公开级、只读的码 | 要求管理员或改内核加一条查询 | [推断] |
| 表面号即 `CreateSurface` 数组下标 | DXVA2 的位流按表面号引用参考面与输出面；另建一张映射表时驱动与探针各有一套号 | 每帧一块单层表面、自己记映射 | [推断] |
| 读回直接 Lock；只在别家显卡上失败时再经 `GetRenderTargetData` | 本驱动的解码目标支持 Lock（暂存复制），这条路径本身要核；别家显卡只保证 `GetRenderTargetData` | 一律经 `GetRenderTargetData`（本驱动的 Lock 路径不被核到）；本驱动上 Lock 失败也退回（盖住被测路径的失败） | [推断] |
| 窗口不显示、后备缓冲 1×1 | `CreateDeviceEx` 要一个焦点窗口；探针不看画面，屏幕上不绘制任何内容 | 建交换链或可见窗口 | [推断] |
| 别家显卡上不符记 `SKIP` | 那是在核对探针本身；按向量硬判会让 `-adapter` 的结果混进与探针无关的失败 | 照判 `FAIL` | [推断] |
| 适配器按序号选，不按 LUID | D3D9 的 `CreateDeviceEx` 只收序号；`GetAdapterLUID` 只用于读 `0xE08` 时对同一块适配器 | 只按 LUID 选（D3D9 没有这个入口） | [推断] |

## `-d3d9mf`：经系统 MF 解码器用 D3D9 设备解 H.264

这一组只在显式给出 `-d3d9mf` 时运行、不进缺省组，不开窗口、不绘制。它与 `-d3d9dec` 的区别在解码器：`-d3d9dec` 走 D3D9 的 DXVA2 解码服务（`IDirectXVideoDecoderService` 与 `IDirectXVideoDecoder`，DXVA 由探针交），本组走系统 Media Foundation 的 H.264 解码器 MFT（`CLSID_CMSH264DecoderMFT`），经 D3D9 的设备管理器（`IDirect3DDeviceManager9`）用同一个 D3D9 设备把解出来的帧给到 `IDirect3DSurface9` 上。选适配器、建不显示的窗口化设备、取解码服务复用 `-d3d9caps`/`-d3d9dec` 的 `Vpd9Open`。

流程：`CoInitializeEx(COINIT_MULTITHREADED)` 与 `MFStartup(MF_VERSION, MFSTARTUP_FULL)` → `Vpd9Open`（选适配器、`CreateDeviceEx`、`DXVA2CreateVideoService`）→ `DXVA2CreateDirect3DDeviceManager9` 取得 `token` 与设备管理器，`ResetDevice(本设备, token)` → `CoCreateInstance(CLSID_CMSH264DecoderMFT)` 取 `IMFTransform` → 发 `MFT_MESSAGE_SET_D3D_MANAGER`（参数交设备管理器）。这四步的 `hr` 全 `S_OK` 才 `d9_mf_build` 判过。哪一步不成，按下表判 `d9_mf_build`，`d9_mf_main`/`d9_mf_high`/`d9_mf_counters` 随之 `SKIP`（不传帧）：

| 情况 | 本驱动的适配器，`-expect-h264 on`（缺省） | 别家显卡（`-adapter` 选到的），或 `-expect-h264 off` |
|---|---|---|
| `CoCreateInstance` 失败：系统里没有 MF 的 H.264 解码器 | `SKIP` 写 `hr`（与本驱动无关） | `SKIP` 写 `hr` |
| 设备管理器无法创建、`ResetDevice` 失败、解码器不接受设备管理器 | `FAIL` 写 `hr` | `SKIP` 写 `hr` |
| 输入或输出类型无法设置、样本无法交入（`ProcessInput` 失败） | 该段 `FAIL` 写 `hr` | 该段 `SKIP` |
| 输出样本不带 `IDirect3DSurface9`、输出表面读不回来（写第一个这样的帧号与原因），或输出帧数少于向量的帧数 | 该段 `FAIL` 写读数 | 该段 `SKIP` |
| 解出但 CRC32 与向量不符 | 该段 `FAIL` | 该段 `SKIP` |

`-expect-h264 off` 归在右列的原因：开关关着时本设备不报 H.264，系统解码器不在本设备上解，这一组没有要核对的对象；`d9_mf_counters` 此时直接记 `SKIP`。界线的道理同 `-d3d9dec` 的"SKIP 与 FAIL 的界线"。

`d9_mf_main` 与 `d9_mf_high` 各建一个解码器实例（各带自己的设备管理器与 token）。`d9_mf_counters` 再建一个实例把 Main 解一遍，只取读数，不另打 `d9_mf_main` 一行。

传入与比对：设输入类型 `MFVideoFormat_H264`、输出类型 `MFVideoFormat_NV12`（`320×240`），发 `BEGIN_STREAMING`/`START_OF_STREAM`，把 `k_vdv_segments` 的 Main 与 High 两段按解码顺序切成每个图像一个访问单元的起始码整帧样本传入（与 `-d3d11mf` 同一判据：片头第一个 `ue(v)` 即 `first_mb_in_slice` 为 0 时定界，High 每帧四片归进同一个 AU）。取输出：`ProcessOutput` 报 `MF_E_TRANSFORM_STREAM_CHANGE` 时用解码器自己给的第一个 NV12 可用类型 `SetOutputType` 重设再继续（`MfReNegotiate`，与 `-d3d11mf` 同一函数），报 `MF_E_TRANSFORM_NEED_MORE_INPUT` 才停。每帧输出先取样本的缓冲：`QueryInterface` 出 `IDirect3DSurface9`，不成再经 `IMFGetService::GetService(MR_BUFFER_SERVICE, IID_IDirect3DSurface9)` 取（两种写法都是 D3D9 的 DX 表面缓冲对外暴露表面的方式 [推断]）；不带即 `FAIL`。取到后 `GetDevice` 回来的设备指针与交进管理器的本设备比（不等即 `FAIL`；设备管理器把 `ResetDevice` 交进去的设备原样交回，指针比对即"属本设备"的口径）。读回是只读 Lock 该表面，按 `GetDesc` 的宽高与 `Vpd9MfReadGeom` 定的色度起始行算 CRC32（`Vpd9CrcSurface`，与 `-d3d9dec` 同一条算法与同一个锁定函数）；本驱动上 Lock 不成即判 `FAIL`，别家显卡上经 `GetRenderTargetData` 拷到同尺寸的系统内存表面再 Lock。逐帧与 `k_vdv_segments[].Frames` 的显示顺序 CRC32 比。Main/High 无 B 帧，输出按显示顺序到达即解码顺序，无需按 POC 重排。

色度起始行取表面的描述高度，不取帧的逻辑高度：解码器按自己的对齐建表面，电脑实测 320×240 的码流给出 320×240 的表面（色度在第 240 行），而 `-d3d11mf` 的纹理是 320×256；两种都按 `GetDesc` 读，探针不假定对齐量。表面比逻辑尺寸小时（`DescW < W` 或 `DescH < H`）读不回来，按"读不回来"判并写两个尺寸。

几个取舍与判读边界：

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 整段码流切成每个图像一个 AU 传入 | 系统 MFT 按访问单元推进、有解码延迟：整段一次传入时它只当收到一帧、之后停在 `NEED_MORE_INPUT`，一帧都不出（`-d3d11mf` 的本机实测）。逐 AU 传入 + `DRAIN` 才把全部帧取出 | 把整段当一个样本传入（输出为 0，误判 FAIL） | [推断] |
| 输出类型报 `STREAM_CHANGE` 时用解码器自己的 NV12 可用类型重设 | 与 `vdecvecgen.c` 的 `SetDecoderTypes` 回退同法：MFT 会用带真实对齐/绑定位的类型改写手工类型；不重设就永远停在改类型这一拍 | 死认手工拼的 NV12 类型、遇 `STREAM_CHANGE` 即停 | [推断] |
| 表面"属本设备"用 `GetDevice` 指针比对 | 设备管理器把 `ResetDevice` 交进去的设备原样交回，指针即同一 `IDirect3DDevice9` | 另存一份设备管理器里的句柄再比（设备管理器不交出设备的标识） | [推断] |
| 色度起始行取表面描述的高度 | 解码器按自己的对齐建表面；探针不假定对齐量，`GetDesc` 给什么就用什么（电脑实测 320×240） | 按 `align(Height, 64)` 或 `align(Height, 16)` 硬算（本机两种都不对） | [推断] |
| `d9_mf_counters` 经按所选适配器 LUID 打开的 KMT 设备读 `0xE08`，判 `Done` 增加、`Fail` 与 `Timeout` 不变 | 同 `d9_caps_guids` 的读法；系统解码器一帧提交几个作业由它决定，因此只判增加，不判增加量等于帧数 | 判 `Done` 的增加量等于帧数 | [推断] |
| 别家显卡上解出但与向量不符记 `SKIP` | 与 `-d3d9dec` 相同：电脑显卡上的输出不是探针的结论；交本驱动才判解码内容 | 在电脑上按向量硬判 MF 内容 | [推断] |
| 不打开 D3D11 那样的多线程保护 | D3D9 没有 `ID3D10Multithread`：设备建的时候带了 `D3DCREATE_MULTITHREADED`，设备管理器另在自己的锁里用这个设备 [推断] | 每次取输出前自己 `LockDevice`（设备管理器已经做了） | [推断] |

一个反直觉的坑与 `-d3d11mf` 相同：`BEGIN_STREAMING`/`START_OF_STREAM` 只能在输入输出类型设好之后发，不能在建解码器时发——在没设类型前发这两条消息，本机会让 `ProcessOutput` 之外的路径走进访问违例（`0xC0000005`）。本实现把这两条放在 `Vpd9MfRunSeg` 里、设完类型之后。

## `-d3d9vp` 与 `-dxvahd`：经 D3D9 运行时的视频处理

两组只在显式给出开关时运行、不进缺省组，不开窗口、不绘制（自适应去隔行的两项也只在离屏表面上画）。`-d3d9vp` 走 DXVA2 的视频处理（`IDirectXVideoProcessorService` 与 `IDirectXVideoProcessor`），`-dxvahd` 走 DXVA-HD（`DXVAHD_CreateDevice` 与 `IDXVAHD_VideoProcessor`）。两组的输入、输出、比对与容差相同，只有取处理器与画一次的那几步不同。

选适配器、建不显示的窗口化设备用 `Vpd9Open`（与 `-d3d9caps` 同一套），另经 `DXVA2CreateVideoService` 取 `IDirectXVideoProcessorService`。

### 输入、输出与内容

| 项 | 取值 |
|---|---|
| 输入 | 320×240 的 NV12 或 YUY2，CPU 填写：`CreateSurface`（`DXVA2_VideoProcessorRenderTarget`）或 `CreateVideoSurface`（`VIDEO_INPUT`）建成后 `LockRect` 逐行写。本驱动的视频格式表面按逻辑高度直接映射，这条路径要核，锁不上即判 `FAIL`；别家显卡上锁不上时经 `D3DPOOL_SYSTEMMEM` 的离屏表面 `UpdateSurface` 上传，写一行 `INFO` |
| 内容 | 两种：`-d3d9dec` 解出的第一帧（H.264 的 baseline 段，用与 `-d3d9dec` 同一条解码路径解出第一帧、读回成紧凑排法）与一个慢变的渐变（亮度每 4 个像素加一级、100～179；Cb 随行每 8 行加一级、96～125；Cr 随列每 16 列加一级、88～107） |
| 输出 | 离屏的 X8R8G8B8：DXVA2 一侧 `CreateSurface`（`DXVA2_VideoProcessorRenderTarget`），DXVA-HD 一侧 `CreateVideoSurface`（`VIDEO_OUTPUT`）；`d9_hd_rt_output` 用 `CreateRenderTarget` 建的普通渲染目标（DDI 文档列的三种视频处理目标里带 `RenderTarget` 位的 RGB 表面） |
| 读回 | 先 `StretchRect` 到一张普通的渲染目标，再 `GetRenderTargetData` 拷到系统内存表面，`LockRect` 逐像素取 R、G、B |
| 子流 | 160×240 的 A8R8G8B8，画在输出的右半幅（一比一）；表面 alpha 与平面 alpha 按项给（见"子流的 alpha"） |
| ProcAmp（只有 `-d3d9vp`） | 建处理器后对亮度、对比度、色调、饱和度四项各调 `IDirectXVideoProcessor::GetProcAmpRange`，把 `DefaultValue` 交给 `VideoProcessBlt`（EVR 的做法），写一行 `INFO` 列出四个值；取不到时按"某一步被拒"判。ProcAmp 的单位与范围由驱动定：本驱动的亮度范围是 -1.0～1.0、缺省 0，自写的 1.0 在本驱动上是最大亮度，输出整幅饱和成白 |

五项各一例（两组相同，名字前缀 `d9_vp_` 与 `d9_hd_`）：

| 项 | 输入 | 矩阵 | 尺寸 | 内容 |
|---|---|---|---|---|
| `*_nv12_601` | NV12 | BT.601 | 原尺寸 | 解出的第一帧 |
| `*_nv12_709` | NV12 | BT.709 | 放大 2 倍 | 渐变 |
| `*_yuy2_601` | YUY2 | BT.601 | 放大 2 倍 | 渐变 |
| `*_yuy2_709` | YUY2 | BT.709 | 原尺寸 | 渐变 |
| `*_alpha` | NV12 | BT.601 | 原尺寸 | 渐变 + A8R8G8B8 子流（表面 alpha 128、平面 alpha 1.0） |

两组各另有两例：`*_alpha_planar` 同 `*_alpha`，子流的表面 alpha 255、平面 alpha 0.5；`*_alpha_product` 同 `*_alpha`，表面 alpha 128、平面 alpha 0.5，期望两者之积 25%。DXVA-HD 一组正常判定；DXVA2 一组只写一行 `INFO`（读数、混合系数与是否相符），不判 `PASS` 或 `FAIL`，理由见"子流的 alpha"。`-dxvahd` 再有一例 `d9_hd_alpha_off`：表面 alpha 128，子流的流 alpha `Enable` 为假，期望子流不透明。

`-dxvahd` 另有一项 `d9_hd_rt_output`：NV12、BT.601、原尺寸、渐变，输出是普通渲染目标，核对 `VideoProcessBltHD` 收下带 `RenderTarget` 位的输出表面并画对。

`*_alpha` 不用解出的第一帧：子流覆盖输出的右半幅，需要在多处取样的平滑背景上核对 0.5 的混合；解出的第一帧只用于核对真实解码输出的换算（`*_nv12_601`）。

`-d3d9vp` 另有第六项 `d9_vp_decoded`：NV12、BT.601、原尺寸，输入是解出第一帧的那张解码目标本身，不经 CPU 写进另一张表面，直接交给 `VideoProcessBlt`。这是 DXVA2 播放的主路径（解码器的输出表面交给视频处理器）：`*_nv12_601` 核对换算，这一项核对视频处理器收下 `DXVA2_VideoDecoderRenderTarget` 建的表面、读到的是解码器写的内容。解码器与表面一直保留到这一项画完；参照用同一张表面读回的内容在 CPU 上算。

### 判据与容差

参照在 CPU 上按同一颜色矩阵算：`VprYuvToRgb`（BT.601 或 BT.709、限范围 16～235）把源像素换成 8 位 RGB；子流覆盖的像素再按表面 alpha 乘平面 alpha（`Vpd9vpLayerAlpha`）与主流混合（`Vpd9vpBlend`）；`d9_hd_alpha_off` 的子流按不透明算。取样点每 16 像素一个、离边缘 8 像素；放大 2 倍时取输出的偶数像素，对应源的同一个像素。

逐通道容差 3（`VPD9VP_TOL`）。电脑上的 NVIDIA GeForce RTX 4070 SUPER 实测：`*_nv12_709`（NV12 放大 2 倍）两组的最大偏差都是 2，其余九项都是 1（含 `d9_hd_rt_output`）。放大 2 倍的两项按输出像素中心取样，与源像素中心差半个像素；渐变的亮度每 4 个像素只差一级、色度每 4 个色度样本以上才差一级，这半个像素带来的差不到一级，NV12 放大时色度还要在两个方向上插值，偏差比 YUY2 多一级。Intel UHD Graphics 770 没有接显示输出，D3D9 运行时不枚举它，未测。

渐变的两个色度都低于 128：BT.601 与 BT.709 的颜色矩阵只在色度系数上不同，色度恒 128 时两者给出同一个 RGB，`*_709` 各项就核不到矩阵。G 一项两套矩阵的色度系数之差是 Cb 0.178、Cr 0.280，Cr 离 128 至少 21 级，按这里的取值，每个取样点上两套矩阵的期望至少在 G 上相差超过容差，右下最后一个取样点 (296,216)（Y=174、Cb=123、Cr=106）的差最小。单测 `d3d9-vp-gradient-matrix` 遍历 `Vpd9vpCompare` 的全部取样点（NV12 与 YUY2 两种排法各 266 点），核对每一点 R 或 G 至少一个通道超差；Cb 随行、Cr 随列，两者在大部分位置不相等，YUY2 的 Cb 与 Cr 位置互换时 `*_yuy2_*` 两项超差。Intel UHD Graphics 770 没有接显示输出，D3D9 运行时不枚举它，未测。

### 电脑显卡上的两处实测

| 现象 | 原因 | 处置 |
|---|---|---|
| 视频处理的输出表面对 `GetRenderTargetData` 回 `0x8876086c`（`D3DERR_INVALIDCALL`） | 视频处理的表面（`DXVA2_VideoProcessorRenderTarget` 与 `VIDEO_OUTPUT`）虽然带 `D3DUSAGE_RENDERTARGET`，运行时不把它当 `GetRenderTargetData` 的源 | 先 `StretchRect` 到 `CreateRenderTarget` 建的一张普通渲染目标，再从那张读回 |
| `VideoProcessBltHD` 回 `0x80070057`（`E_INVALIDARG`），各项状态都已设过 | DXVA-HD 的每一路要先设 `DXVAHD_STREAM_STATE_D3DFORMAT`。这个状态在 DDI 里没有对应值（运行时不转给驱动，见 [DXVA-HD DDI 的注意事项](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/dxva-hd-ddi-programming-considerations)），本驱动的入口因此收不到它 | 每一路先设这个状态，再设帧格式、颜色空间、两个矩形与 alpha |

### 子流的 alpha

子流的两个 alpha 都给出：表面的 alpha 通道与平面 alpha（DXVA2 的 `PlanarAlpha`，DXVA-HD 的 `DXVAHD_STREAM_STATE_ALPHA`，两组都启用）。D3D11 与 DXVA-HD 的原文定义混合系数是两者之积：`Cd = Cs·(As·Ap) + Cd·(1 − As·Ap)` [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_alpha_data]；DXVA2 的原文只写子流的像素 alpha 参与混合，没有写它与 `PlanarAlpha` 怎样组合 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/dxva-video-processing]。各实现的用法：

| 实现 | 用的 alpha | 表面 128、平面 1.0 | 表面 255、平面 0.5 | 表面 128、平面 0.5 | 表面 128、`Enable` 为假（只有 DXVA-HD） |
|---|---|---|---|---|---|
| 本驱动（三处同一绘制层） | 表面 alpha × 平面 alpha；`Enable` 为假时不混合 | 0.5 | 0.5 | 0.25 | 不透明 |
| NVIDIA 的 DXVA2（实测） | 表面 alpha | 0.5 | 不透明 | 0.5 | — |
| NVIDIA 的 DXVA-HD（实测） | 表面 alpha × 平面 alpha；`Enable` 为假时仍按表面 alpha 混合 | 0.5 | 0.5 | 0.25 | 0.5 |

因此 `*_alpha`（表面 128、平面 1.0）两组都判；`*_alpha_planar`（表面 255、平面 0.5）与 `*_alpha_product`（表面 128、平面 0.5）DXVA-HD 一组判，DXVA2 一组只写 `INFO`：组合方式原文没有写，NVIDIA 在这一例不透明，本驱动按 DXVA-HD 的公式得 0.5，哪一种对要靠原文或别的参照才能定。`d9_hd_alpha_off` 按原文判（`DXVAHD_STREAM_STATE_ALPHA_DATA` 的 `Enable`："If TRUE, alpha blending is enabled. Otherwise, alpha blending is disabled." [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxvahd/ns-dxvahd-dxvahd_stream_state_alpha_data]）；NVIDIA 在这一例仍按表面 alpha 混合，读数与原文不符，探针在别家显卡上记 `SKIP`。

### SKIP 与 FAIL 的界线

| 情况 | 本驱动的适配器 | 别家显卡（`-adapter` 选到的） |
|---|---|---|
| 适配器或设备取不到 | `d9_adapter` 或 `d9_device` 判 `FAIL`，其余各项 `SKIP` 写原因 | 同左 |
| 视频处理服务、处理器、表面无法创建，某一步被拒，输出读不回来 | 该项判 `FAIL` 并写对象与 `hr` | `SKIP` 写同样的说明 |
| 画出来但与参照不符 | 判 `FAIL`，说明写第一处不符的坐标与读数，前五处在 `INFO` | `SKIP`（别的显卡的输出不是探针的结论） |
| `-expect-h264 off`（解出的第一帧不解） | 用到它的项（`*_nv12_601` 与 `d9_vp_decoded`）`SKIP` 写原因，其余四项仍然运行 | 同左 |
| `-expect-h264` 为 on 而解出的第一帧取不到（解码器无法创建、提交被拒、读不回来） | `*_nv12_601` 与 `d9_vp_decoded` 判 `FAIL`，说明写取不到的原因（与 `d9_vp_frame`/`d9_hd_frame` 一行相同） | `SKIP` 写同样的说明 |

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 输入由 CPU 填写，内容取解出的第一帧与一个渐变 | 解出的第一帧核对真实解码输出的颜色换算；渐变平滑，放大 2 倍时取样位置的半个像素差不到一级 | 只用平坦块（`-d3d11vp` 的做法）：D3D9 一侧没有 `-d3d11vp` 的图样生成，且要核对解码输出的换算 | [推断] |
| 取样点每 16 像素一个、只比块中心以外的固定网格 | 避开缩放与色度的边界；固定网格使同一份读数在不同显卡上可比 | 全帧逐像素比（缩放与色度插值使边界像素不可比） | [推断] |
| 读回先 `StretchRect` 再 `GetRenderTargetData` | 视频处理的表面不能直接 `GetRenderTargetData`（见上表） | 直接 `GetRenderTargetData`（电脑上回 `0x8876086c`） | [推断] |
| 每一路先设 `DXVAHD_STREAM_STATE_D3DFORMAT` | 电脑上不设时 `VideoProcessBltHD` 回 `E_INVALIDARG`；DDI 没有这个状态，本驱动收不到 | 不设，靠表面格式（电脑上画不出来） | [推断] |
| 子流取三例：表面 128 与平面 1.0、表面 255 与平面 0.5、表面 128 与平面 0.5 | 前两例各核一个 alpha 单独生效，第三例两个因子都不是 1.0，分得出两者之积与取较小的一个；后两例只在原文定义了组合方式的 DXVA-HD 一组判 | 只取前两例（两例都有一个因子是 1.0，积与较小值相同，判不出驱动用的是哪一种）；DXVA2 的后两例照判（原文没有写，判不出谁对） | [推断] |
| 窗口不显示、后备缓冲 1×1 | 与其余 D3D9 组相同：屏幕上不绘制任何内容 | 建交换链或可见窗口 | [推断] |
| 别家显卡上不符记 `SKIP` | 那是在核对探针本身 | 照判 `FAIL` | [推断] |

### 两项路径用例

`-d3d9vp` 的 `d9_vp_rga_nv12_x8r8g8b8` 与 `-dxvahd` 的 `d9_hd_rga_nv12_x8r8g8b8` 是 256×256 的 NV12 输入缩到 128×128 的 X8R8G8B8 输出，期望路径登记为 RGA3；`*_rga_letterbox_gpu` 是 256×256 的输入与输出、目标矩形 (0,32)-(256,224)，期望路径为 GPU。四项的输入内容取渐变。每一项画之前与之后各读一次 Escape 0xE08 的 RGA3 提交计数（组入口另开 KMT 设备；别家显卡上不开、只比像素），期望 RGA3 的项要求至少加 1、期望 GPU 的项要求不变；0xE08 没有 RGA3 段时组入口写一行 `INFO  route not checked (…)` 并只比像素。目标矩形小于输出时只比矩形之内的取样点，矩形之外是背景色，不判。

这两项的输入与输出尺寸、目标矩形由 `VPD9VP_CASE` 的 `W`、`H`、`OW`、`OH` 与 `Dst*` 给出；不给时按原有各项的写法（输入 320×240、输出按 `Scale` 放大、目标矩形是整幅输出）。

### 自适应去隔行的两项

`-d3d9vp` 的 `d9vp_deint_adaptive` 与 `-dxvahd` 的 `hd_deint_adaptive` 只有 IEP2 可用（第三个设备或第三个处理器报出来）时才判，否则 `SKIP` 写原因。图样与判据同 `-d3d11vp` 的 `vp_deint_adaptive`：128×64 的 NV12 静止图样，亮度按 4 行一个周期（第 4k、4k+1 行 64，第 4k+2、4k+3 行 192），色度 128，三张内容相同的输入分别作过去、当前与将来帧。

- `d9vp_deint_adaptive`：先按隔行的视频描述查询设备 GUID 列表，GUID 不是逐行与 bob 的那个就是自适应设备，并按 `GetVideoProcessorCaps` 核它报过去 1、将来 1 与 `0xC0`；对照取列表里的 bob 设备。三样本的时刻是 T−1、T、T+1（`Start` 0、333667、667334），`TargetFrame` 取 100000 与 250000（都落在当前样本的区间里，分别选第一场与第二场，相当于输出帧号 0、1），连续画 5 帧。
- `hd_deint_adaptive`：在 `GetVideoProcessorCaps` 的结果里找报自适应（`ProcessorCaps` 带 `ADAPTIVE`、过去 1、将来 1）的处理器，对照取报 bob 的处理器；流数据的 `PastFrames`、`FutureFrames` 各 1，过去与将来各一帧，`OutputIndex` 取 0、1，同样连续画 5 帧。
- 判据只看各输出要补出的行：输出帧号 0（顶场帧）看 4k+1、4k+3 行，输出帧号 1（底场帧）看 4k、4k+2 行；每行 8 个点（x = 8 + 16j）。自适应与原值（按 BT.601 限范围换算的 RGB）的三通道差之和必须不大于 bob 的一半；bob 离原值不到 24 的点不计（别家显卡的 bob 读数与算式不同）。只判"用了时间方向的信息"，IEP2 在具体图样上的绝对输出没有原文，判据只比相对关系。
- 两项各写一行 `INFO` 预期的 IEP2 作业数（5：每帧一次，第二场的输出复用第一次的作业），供 `gpudiag state` 的提交与完成计数对照。绘制只在离屏表面，屏幕上不画。

## `-rga3`：RGA3 节点上的最小拷贝与两核

`-rga3` 不走节点 1 的前提：它按节点元数据的名字找节点（节点序 1 起逐个查 `KMTQAITYPE_NODEMETADATA`，名字是 `RGA3` 的第一个），再自带适配器、设备、单元 7 的视频上下文（私有数据 `RKG_VID_CTX_PRIV` 的 `Unit` = 7）与一块 64 KiB 的命令缓冲。没有本驱动的适配器、或节点的名字表里没有 `RGA3` 时整组记一行 `SKIP`（跳过不是失败，开发板判据第 1 步与电脑上的运行都落在这里）；名字对而引擎类型不是 4（`DXGK_ENGINE_TYPE_VIDEO_PROCESSING`）时记一项 `FAIL` 并写出读到的类型。组体与纯函数在 `vdecprobe_rga3.h`，`-rga3` 单独给出时运行。

写表不由探针写死：纯函数 `VpRga3CopyTable(宽, 高, 行距, 源地址, 目的地址, out[48])` 按厂商内核对 librga `imcopy` 请求的处理流程（`drivers/video/rockchip/rga3/rga3_reg_info.c` 的 `rga3_set_reg` 从模式分支与 `rga3_req`）逐字段推出，把尺寸、行距与地址参数化（`pic_format` 0x8/`wr` 0x6 加写出口交换位、YUV 派生的 U/V 缓冲内地址、`ALIGN16` 的源尺寸、行距按字、`OVLP_BOT_ALPHA` 0x14、`outstanding_max` 0xF，系统段三笔与启动笔不在这 48 条里，由内核的作业描述写）。128×64、行距 512、`0x10000000→0x10400000` 时 48 个值与厂商流程推出的参考写值逐个相等——这是唯一能在上板前核对的内容，在主机单测里逐值核对（`rga3-table-copy-128`）；dual 项的 1280×720 一张按同一字段来源参数化后另核（`rga3-table-dual-1280`，期望值按同一字段来源计算）。地址条目的标志照单元 7 的地址表：表内九个偏移中取值非 0 的六条（win0 与写出的 Y、U、V）带 `RKG_VID_REG_F_IOVA`，取值为 0 的 win1 三条不带。

分配、映射、驻留、提交、等栅栏与读回照 `-h264` 组的调用链：`VpdBlockCreate`（数据区之后一页 `0xA5` 护栏、`D3DKMTMakeResident`、`0xE02` 核对页表）、`VidSubmit`（私有数据 3088 字节，头写单元 7、格式 `RKG_VID_SUB_FMT_RGA3`、48 条）、栅栏在视频上下文上信号到下一个值后等 CPU 读到（上限 5 秒），读回用 `Lock2` 的 CPU 映射。源块按 librga 拷贝示例同款的 RGBA_8888 图样填（内存字节序 R、G、B、A：R=`(2x)&0xFF`、G=`(4y)&0xFF`、B=`(x^y)&0xFF`、A=`0xFF`），目的块填 `0xCD`。

两项的判据都只按读回的数据判，不改写表重试：

- copy：一个上下文提交一张 128×64 的表，栅栏到点、护栏不变之后逐字节比对。结果行 `ITEM rga3 copy 128x64: PASS`；失败行加分类——`UNCHANGED`（整块仍是 `0xCD`：写出地址或写出通道没有使能）、`RB_SWAPPED`（每个像素 R、B 互换：读或写一端的格式与交换位不成对）、`ALPHA_ZERO`（只有 A 不同且读到 0：`OVLP_BOT_ALPHA` 的透传没有生效）、`OTHER`（写出第一个不同的偏移与期望、读到的各四个字节）。分类是纯函数 `VpRga3Classify`，在主机单测里按五类输入各核一次。
- dual：两个上下文（各自一份适配器、设备、单元 7 的上下文与命令缓冲，照 `-mcore` 的 B 设备）各一对 1280×720 的源与目的，交替提交（每个 8 次、不等完成——第一个上下文的作业在途时第二个上下文的第一笔进另一核，这正是分派规则要证明的行为），全部提交之后再等两个栅栏，16 个目的块逐字节比对。`0xE08` 在提交前后各读一次，判 `Rg1Start` 的增量大于 0（增量为 0 时按 `Rg1Submit` 分档写原因：`Rg1Submit +0` 是分派没选核 1，可用性与排队深度看驱动的 `dispatch` 行；`Rg1Submit` 增而 `Rg1Start +0` 是作业进了核 1 却没启动）；`RgMcPairStart` 只在 `RgMcNodeInflightMax` ≥ 2 时判，轻载（`RgMcNodeInflightMax` 小于 2，两笔作业从没同时在途）时这一句降为一行 `INFO`（第 9 版之前的出参记为"读不到"，只判比对并写一行 `INFO`）；组开始时读到的 `Rg1Node` 为 0（核 1 不在节点的引擎集合里）时写一行 `SKIP rga3 dual: one engine` 并跳过这一项。

`-rga3reject` 与 `-rga3fault` 用与 `-rga3` 同一套开头（按名字找节点、核对引擎类型、按完整次序重开）与同一份好表；五张坏表与肇事表都以好表为底只改一处，由纯函数生成（`VpRga3BadBuild`、`VpRga3FaultBuild`），主机单测逐项核"其余条目与头的其它字段都和好表相同"。两个组也各自单独运行、不进缺省组；没有本驱动的适配器或没有 `RGA3` 节点时整组记一行 `SKIP`。

- `-rga3reject`（五项）：删去 `0x1BC` 一条（`FORMAT`，字段 `entry.cmd_regs`）、`0x1BC` 改 1（`FORMAT`，字段 `entry.reserved_1bc`）、头的格式改 `0x501`（`FORMAT`）、头的单元改 6（`UNIT`）、写出地址 `0x1B0` 改成预留区里的地址（`IOVA_RESV`；`0xE02` 读到本进程预留区为 0 时这一项记 `SKIP`——没有预留区就没有这条规则可核的输入）。每项提交一张坏表，判提交被拒：被拒的提交返回 `STATUS_SUCCESS`、完成栅栏仍然推进，可观察的结果只有两处——目的块没有写出（仍是 `0xCD`）与 `0xE08` 第 9 版两核 `Reject` 的合计增量加一（拒绝计在分派到的那一核上，落哪一核不由探针定，两条合计）；随后同一上下文再提交一张好表，目的块逐字节比对仍相同。内核日志的条目级拒绝行（字段名 `entry.cmd_regs`、`entry.reserved_1bc`）在板上另核，本组不读日志。`0xE08` 的两核段读不到时每项的判据都不成立（返回码与栅栏对拒绝与接受不分），不发坏表、整组结束并写出原因。
- `-rga3fault`（第一轮两项，两核时再加两项）：一张肇事表把写出地址 `0x1B0` 指向 `-fault` 组同一办法取来的一段没有映射的 GPU 虚拟地址（`VpFindUnmapped`，取法见"找没有映射的地址"一节）。每次提交肇事表之前都先建好所用上下文的全部块、核对过页表，再找地址，最后提交肇事表；第二轮的肇事设备是重建过的新设备，地址在第二轮的块建好之后重新找。判作业以故障或失败结束（栅栏推进、不挂死）与按核的隔离：`0xE08` 里执行它的那个核 `Fault` 与 `Reset` 各加 1、另一核的 `Fail`、`Fault`、`Reset` 不变；栅栏到点（作业按故障上报）之后 `Reset` 才由复位工作项计上（它在复位开始时计数），两秒内轮询两核段等 `Fault` 与 `Reset` 两次计数都到位再判。之后重建设备（页错误上报之后系统把这台设备置为出错，照 `-fault` 与 `-mcorefault` 的同一结论）再执行一张好表判 `PASS`。`Rg1Node` 非 0（两核都在节点的引擎集合里）时再执行一轮：另一上下文先提交一个 1280×720 的好作业占住先选中的核（不等完成），肇事作业随即提交——分派规则把在途数为 0 的上下文送进队列较短的引擎，肇事作业落在另一核，判两核各故障一次。

`-rga3`、`-rga3reject` 与 `-rga3fault` 三个组的 `RESULT` 行比其它组多一个 `skip=<n>` 字段（组级与项级跳过的合计）；三组不进缺省组，也与其它组互斥（同时给出按用法错误处理，退出码 64），三个开关彼此也互斥。
## `-iep2`：IEP2 节点上的最小去隔行作业与检测结果读回

`-iep2` 不走节点 1 的前提：它按节点元数据的名字找节点（节点序 1 起逐个查 `KMTQAITYPE_NODEMETADATA`，名字是 `IEP2` 的第一个），再自带适配器、设备、单元 8 的视频上下文（私有数据 `RKG_VID_CTX_PRIV` 的 `Unit` = 8）与一块 64 KiB 的命令缓冲。没有本驱动的适配器、或节点的名字表里没有 `IEP2` 时整组记一行 `SKIP`（跳过不是失败）；名字对而引擎类型不是 4（`DXGK_ENGINE_TYPE_VIDEO_PROCESSING`）时记一项 `FAIL` 并写出读到的类型。组体与纯函数在 `vdecprobe_iep2.h`。

写表不由探针写死：纯函数 `VpIep2Table(模式, 宽, 高, 地址[18], out[60])` 按 MPP 用户态 `iep2.c` 的缺省参数与每帧设参、厂商内核 `mpp_iep2.c` 的写入次序与手册 IEP 章的位域逐字段推出，把模式、尺寸与 18 个地址参数化（源的三组 Y/UV/V 地址按 MPP 的派生公式、行距按字、`SRC_IMG_SIZE` 的 16×4 对齐、`DIL_CONFIG0` 的九个固定位置位、`0x0FC` 的 `osd_pec_thr` 按宽度算、运动程度表 16 个字；系统段与启动笔不在这些 60 条里，由内核的作业描述写）。64×64、行距 64、参考脚本给的那组地址时 60 个值与脚本逐个相等，在主机单测里逐值核对（`iep2-table-i1o1t`）；BYPASS 一张只改 `DIL_CONFIG0` 的模式位（`0x0002FF08`，`iep2-table-bypass`）。60 个偏移与单测自写的一份清单逐个相等，顺序错时这一条先报。地址条目的标志照单元 8 的地址表：18 个偏移（`0x060`～`0x08C`、`0x0B0`～`0x0C4`）中取值非 0 的带 `RKG_VID_REG_F_IOVA`；`roi_en` 为 0 时 ROI 仍给一块全零的 32640 字节缓冲（厂商同一做法），因此探针的 18 条都带标志。

分配、映射、驻留、提交、等栅栏与读回照 `-h264` 组的调用链。六块分配：输入请求 12288 字节（帧 6144 按页取整 8192，另留一页 4096 的越界余量，数据区就是 12288；Y 平面填 `0x5A`、UV 与余量填 `0x80`）、两块输出各 8192 字节（填 `0xCC` 哨兵）、运动检测 2088960 字节与运动向量 57600 字节与 ROI 32640 字节（都清零）。提交私有数据是编码的那一份 `RKG_VID_SUB_ENC_PRIV`（16408 字节：写表之后接 8 字节的用户序号），用户序号每个作业加一；内核把结果按这个序号写进该上下文的 16 项结果环，探针经 Escape `0xE0C`（`RKGPU_ESC_VIDEO_IEP_RESULT`，入参 `rkgpu_esc_video_enc_result_in` 16 字节、出参 `rkgpu_video_iep_result` 264 字节）取回。这一条 Escape 的处理函数按 `hContext` 找上下文的单元号，因此探针用带上下文的 `EscSendCtx`（`0x801`、`0xE02`、`0xE08` 仍用不带上下文的 `EscSend`）。

四项的判据：

- i1o1t：均匀灰的输入、`DIL_CONFIG0` 的模式 5，判输出顶场（前 6144 字节）与输入逐字节相同。均匀输入是唯一能逐字节预期的输入：I1O1T 只读一场、缺失的行由场内插值得到，cur/nxt/pre 三组地址指向同一块常数缓冲，插值的权重和为 1 时结果仍是常数。结果项另判判定为 1（完成）、`ReadOk` 为 1、`INT_STS` 原值的 bit0（帧完成）为 1、用户序号对得上。
- bypass：输入按住标生成（Y 的 (x, y) 为 `(x*4+y)&0xFF`、UV 为 `(x*2)^y`），模式 8 不做任何去隔行运算，判顶场与输入逐字节相同。不同时写分类 `UNCHANGED`（整块仍是 `0xCC`）或 `OTHER`（第一个不同的偏移与两个值）；这一项失败不影响 i1o1t 的结论。
- result：连续提交 3 个 i1o1t 作业不等完成，等最后一个栅栏之后再按 3 个用户序号各取一项结果，判三项都判定完成、`ReadOk` 1、用户序号对得上。这一项证明结果环按上下文与用户序号取项，而不是只保留最近一项。
- edge（记录项，不判通过与否）：输入只请求帧长 6144 字节、不另留余量，`VpdBlockCreate` 把请求长度按页取整成 8192 的数据区，6144～8191 也填成已映射的 `0x80`，数据区之后才是护栏页；提交之后记下栅栏是否到点、提交返回码、结果项的判定与 `ReadOk`、`0xE08` 第 10 版 `IepFault` 与 `IepReset` 的增量。I1O1T 下硬件会读到源缓冲末尾之后，厂商在故障地址恰为源缓冲末尾时补映射一页只读辅助页；本驱动的探针不补页，而每块分配在数据区之后都有一页已映射的 `0xA5` 护栏页，越界读要越过 8192 才落到它上面，因此"源缓冲末尾紧贴未映射页"这一情形在探针里构造不出来：读数只说明这一块缓冲上发生了什么，越界的实际字节数由前端决定分配多少余量。

`-iep2reject` 与 `-iep2fault` 用与 `-iep2` 同一套开头与同一份好表；四张坏表与肇事表都以好表为底只改一处，由纯函数生成（`VpIep2BadBuild`、`VpIep2FaultBuild`），主机单测逐项核"其余条目与头的其它字段都和好表相同"。两个组也各自不进缺省组；没有本驱动的适配器或没有 `IEP2` 节点时整组记一行 `SKIP`。

- `-iep2reject`（四项）：删去 `0x17C` 一条（`FORMAT`，字段 `entry.cfg_regs`——单元 8 的整表核对要求 60 个配置寄存器每个都出现）、`0x004` 置 bit21（`FORMAT`，字段 `entry.config0_reset`——bit19～22 是复位与保护位，用户值须为 0）、头的格式改 `0x601`（`FORMAT`）、`0x060` 改成预留区里的地址（`IOVA_RESV`；`0xE02` 读到本进程预留区为 0 时这一项记 `SKIP`）。每项提交一张坏表，判提交被拒：被拒的提交返回 `STATUS_SUCCESS`、完成栅栏仍然推进，可观察的结果只有两处——顶场没有写出（仍是 `0xCC`）与 `0xE08` 第 10 版 `IepReject` 的增量加一；随后同一上下文再提交一张好表，顶场逐字节比对仍相同。内核日志的条目级拒绝行（字段名 `entry.cfg_regs`、`entry.config0_reset`）在板上另核，本组不读日志。`0xE08` 的 IEP2 段读不到（版本不到 10）时每项的判据都不成立，不发坏表、整组结束并写出原因。
- `-iep2fault`（两项）：先按 `-iep2` 的做法建好六块（每块映射、驻留、等分页栅栏，`0xE02` 核对第一页与护栏页已映射），再按"找没有映射的地址"一节取一个地址，最后一张肇事表把顶场输出地址 `0x0B0` 指向它；找不到时这一项判 `FAIL`、不提交肇事表。`0xE08` 的 IEP2 段读不到时同样不提交（计数判不了）。作业按故障上报但**不立即复位**（引擎描述的 `PfMasked` 与 `PfWaitEnd` 为真，照厂商：ISR 屏蔽 IOMMU 中断、作业由硬件超时 `0x3FFFFFF` 个周期收尾，之后由复位工作项复位），因此判据是栅栏到点、`IepFault` 与 `IepReset` 各加 1（栅栏之后两秒内轮询 IEP2 段等复位计上），随后重建设备（页错误上报之后系统把这台设备置为出错）、重读预留区，再执行一个 i1o1t 作业判 `PASS`。

三个组的 `RESULT` 行比其它组多一个 `skip=<n>` 字段（组级与项级跳过的合计）；三组不进缺省组，与其它组互斥（同时给出按用法错误处理，退出码 64），但三个开关之间可以同时给出：每个组各开一份适配器，电脑上没有本驱动的适配器时三组各写一行 `SKIP`，`skip` 是三个组的总数。
