# 视频队列与执行的测试

本文件写视频队列与执行模块的单测程序与覆盖、`-vaux` 的 `vaux_queue` 与诊断开关的上板步骤，以及验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，套件为 `d3d12`，只在 x64 档编与运行。设备、适配器与后端用假运行时、假后端与假的 gdi32 视频事实建出；执行器与延后段的用例经 `pfnFillDDITable` 装表，与运行时的调用路径相同。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_queue_rules_test` | 上下文组计划的三组输入：开发板缺省节点表（VDPU381=1、VDPU981=2、VEPU580=3）下解码四项、编码两项、处理零项；AV1 关且编码开（1、0、2）时解码没有 `AUX` 与 `SHADOW_AUX`、编码的 `MAIN` 落在节点 2；三个单元都没有节点、编码没有能力时各拒绝一次并核对原因短语。另核对三个单元号、计划容量与三个视频位的取值 |
| `d3d12_video_list_test` | 三类视频列表各建一张直接列表与选表回调；解码列表的 Bundle 拒绝；记录在 CPU 内存区的 16 字节对齐、64 KiB 块与单独的大块；列表复位与池复位对记录的影响；分配失败置列表错误并只报一次；伴随段命令缓冲的取用、换段与关闭时结束；复位不比对录制器与列表的 `QueueFlags`；受保护会话的空句柄与非空句柄；编码表的运动估计与扩展命令；解码与编码表的资源屏障只核状态位；处理列表的屏障走 3D 实现；三张表的受保护会话与扩展命令按对象魔数分派；池销毁时列表正在录制；三张表的公共项不是桩、处理表六项与 3D 表同名项是同一个函数指针 |
| `d3d12_video_exec_test` | 空列表执行不推进段号；一段伴随段的 P、提交、Q 与主上下文等 Q 的操作串；两批之间段号跨批递增；一条测试记录在 `AUX` 上提交再接力；未实现的 `DECODE_FRAME` 停止后面的记录并置设备移除、只报一次；设备已移除时整批丢弃；未关闭、3D 列表、编码列表交给解码队列三处整批不交；处理队列走 3D 提交入口；三张视频队列表的装表结果 |
| `d3d12_video_deferred_test` | 一条延后段的 P、影子上下文、提交、CPU 等与 X；连续三段的 X 次序；第 2 段失败仍信号 X 并写一行；拆队列（不移除）时排空；设备移除后排队段不执行、X 直接信号到最后的段号；载荷副本；20 段时第 17 段等 Q ≥ 1 与按格递增的 CPU 指针和 GPU 地址；诊断开关为 1 时十批的前 8 批各一行、各有一个量时段（`MAIN signal P=3n` 与 `cpu wait P>=3n`），第 9 批起只计数、不追加量时段；诊断开关为 1 时解码队列只执行一批（与 `-vaux` 相同），工作线程等同一批的量时段，没有等待失败行，读数小于 100 ms；开关取值 `yes` 时按关并写原值，不多发任何信号；伴随段 → 延后段的次序（录制时的 `COMPANION` 记录在前：主上下文的"等 Q"早于延后段的 P 与工作线程的 P；直接由执行器先开伴随段再开延后段的编码一帧三段，段号 1～3）；第一次伴随段交 0 条命令缓冲时不再开延后段、设备置移除。W 专用队列另有一组：一段命令缓冲的建池、取用、关闭屏障、结束与提交等待的次序；同一段连交两次与下一批复用同一张命令缓冲；测试主线程调用被拒；同一任务两次取用；提交回设备移除与内存不足两条路径；等待超时后命令池留着、正常拆队列时命令池先拆；任务不交就返回时由工作线程结束录制；段起点不到时置移除后不再等、不提交；诊断开关打开时前 8 批各一行 `video worker queue probe`、关闭时既不建池也不提交；前 8 对的空延后段另各写一行 `video segment order probe`，读回 `p_wait=ok order=ok`，第 9 对起不读回 |
| `d3d12_queue_test` | 三类视频队列的建拆：解码队列的四个视频上下文与两条 PanVK 队列、编码队列的两个、处理队列走 `queue_create`；上下文与同步对象计数；节点全 0 与两个视频位各拒绝一次；建组失败时回后端的码且建拆配对；拆队列按相反次序、设备已移除时 `skip_wait` 为真 |
| `d3d12_panvk_device_test` | 视频子表的实例把延后段的四项与 W 专用队列的两项都装上：`group_cpu_signal`、`group_cpu_wait`、`scratch_create`、`scratch_destroy`、`worker_queue_submit`、`worker_queue_wait` 都非空；视频上下文组用真后端与假 kmod 核对四个视频上下文与两条 PanVK 队列的角色次序、拆除次序、W 专用队列的提交与等待、三项按 `WORKER_QUEUE` 角色的拒绝，以及建 W 专用队列失败时的回退；写表提交之前的分页同步：进程 VM 有未完成的分页点时先在同一视频上下文上 GPU 等它的分页栅栏再提交，点已完成时不等，拆除行的 `vm_paging_noted` 为交过点的提交次数（1） |

真实输入：两份节点表取开发板实测的 VDPU381=1、VDPU981=2、VEPU580=3 与 AV1 关时的 1、0、2，不自行设想；队列位取头文件的 0x10、0x20、0x40，并置的情况取 0x16（解码位加计算与复制位）与 0x30（两个视频位，拒绝）；0x21（处理位加 3D 位）与 0x41（编码位加 3D 位）不在本模块的单测里，由命令列表模块的 `d3d12_cmd_rules_test` 覆盖；录制器取 0x10、列表取 0x40 的不同类型组合，核对复位不比对两者的 `QueueFlags`；列表表号取开发板实测的三个 0。假运行时的设备 `Interface` 与 `Version` 取开发板实测值，与[加载与设备](../../../d3d12/loading/device/testing.md)的单测相同。

提交之前分页点没有确认完成时不提交，判定在 kmod 的视频提交入口，单测在 kmod：
`pan_wddm_kmod_paging_test` 第 20 组与 `pan_wddm_kmod_video_test`（用例见
[提交包与失败处理](../../../umd-common/kmod-win/submission/design.md)的"验证"一段）。覆盖：
就绪时正常提交（GPU 等待排上，或 GPU 等待失败而 CPU 等到了点）；提交失败的两种情况（CPU
等待失败、CPU 等待超时）；回 `-ENODEV` 的情况（等待中发现设备丢失、记录的栅栏不可读，后者
由纯判定覆盖）；待等表记不下的点：表满时先删已完成的记录，仍记不下时记为分页队列项上的
溢出点、不做 CPU 等待，提交之前与表里的记录一起 GPU 等；栅栏无效或溢出槽都被占着时本设备
按设备丢失处理，此后提交都回 `-ENODEV`，直到本设备最后一个视频命令缓冲拆除；拆进程 VM
之前删掉它的分页栅栏的点；32 位视频映射（建堆与编码工作线程取地址经它）的点同样在表满时
记为溢出点、不做 CPU 等待，溢出槽都被占着时映射失败并按设备丢失处理，经未登记的同步对象
映射时 CPU 等待有 250 ms 上限；建视频命令缓冲（D3D12 设备级的映射命令缓冲经它）时自身映射的
分页点记进待等表、不当场等，分页队列表满时 CPU 等待有同样的上限，超时或失败时建命令缓冲失败
并回滚已建的对象。D3D12 视频一侧的
`d3d12_video_exec_test` 与编码执行的 `d3d12_video_enc_exec_test` 随这项改动重新运行，全部通过。

### 命令

构建并运行（在仓库根目录，`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target "d3d12_video_queue_rules_test d3d12_video_list_test d3d12_video_exec_test d3d12_video_deferred_test d3d12_queue_test d3d12_panvk_device_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_queue_rules_test.exe
```

其余五个程序逐一运行，路径与上面相同。末行都是 `: PASS (0 checks failed)`；`d3d12_panvk_device_test` 的末行是 `RESULT PASS`。

驱动产物的 ARM64 只核链接：`-Target rk3588gpu_umd12`，结果为 0 警告。本模块的改动同时进 x64 与 ARM64 两份前端库。

## 探针 `-vaux`

用法与判据见[D3D12 视频探针](../../testing/d3d12probe-video/README.md)。本模块只判 `vaux_queue` 一项；其余五项依赖解码、编码、处理与辅助命令的模块。

```powershell
d3d12probe.exe -vaux -expect-h264 on
```

`-vaux` 离屏运行，不建可见窗口，不绘制画面。

`vaux_queue` 的三类视频队列各一行。判据：

- 三行都是 `empty_list=ok wait_cpu_fence=ok`、`step=none`，`TEST vaux_queue   PASS`。
- `completed_before_cpu_signal` 小于 `Wait` 之后 `Signal` 的值：CPU 给栅栏信号之前，队列的 `Wait` 没有完成。
- 明细行里的 `timestamp_frequency` 与 `freq_hr` 记下，用于与建成行的时间戳频率对照（B5）。
- 队列建不成、列表关闭或执行失败时按 `FAIL a<n> step=<create_queue/close_list/signal/wait/queue_wait/...> hr=0x...` 判失败；`Wait` 没有挡住队列时按 `FAIL a<n> type=<类> step=queue_wait the value after Wait completed before the CPU signal ...` 判失败。

## 诊断开关

`RK_D3D12_VIDEO_SEGMENT_PROBE` 打开时，每次在解码、编码队列上执行之后追加一段空伴随段与一段空延后段，前 8 对写一行：

```
video segment probe queue=<类> k=<段号> companion_us=<…> deferred_signal_to_gpu_us=<…>
```

`queue=` 取 `video_decode` 或 `video_encode`；两个耗时都是微秒，字段含义见 [reference.md](reference.md) 的"诊断行"。`deferred_signal_to_gpu_us` 量的是工作线程 CPU 信号 X 到主上下文在"等 X"之后的下一包（同一批里的量时段）完成，与应用何时提交下一批无关。第 9 对起只计数，不写行。开关取 `0` 或不设时关闭；其它取值按关闭并写一行原因，原值在行内。

`-vaux` 一次运行在解码、编码队列上各执行一批空列表。执行器每批追加一对探针段，解码、编码队列各写一行读数 [推断]。开发板实测：开关打开时一次 `-vaux` 运行，解码、编码队列各写一行读数。

前 8 对的空延后段另写一行次序读数：

```
video segment order probe queue=<类> companion_k=<k> deferred_k=<k+1> p_wait=<ok|timeout|0x…> order=<ok|violated|unknown>
```

`order=ok` 表示工作线程等到本段的 P 之后，伴随段的 Q 已到点，即"主上下文等 Q ≥ k"挡住了其后的"信号 P"；`order=violated` 表示 Q 没有到点，契约在开发板上不成立，另有一行 `video segment order probe: …` 写出两个段号与返回码。`p_wait` 不是 `ok` 时 `order` 写 `unknown`。字段含义见 [reference.md](reference.md) 的"诊断行"。

## 开发板步骤

驱动包带本模块；探针用同一份源码编出的 `d3d12probe.exe`。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。内核开关 `VideoEnable` = 1、`VideoAv1` = 1、`VideoEnc` = 1 写在服务键 `Parameters`（`HwSch` 取 INF 缺省的 1 即可：硬件调度下视频节点照报、走驱动的软件调度）；专利开关 `VideoDecodeH264` = 1、`VideoEncodeH264` = 1 写在适配器键（见[注册表与诊断](../../../kmd/diagnostics/registry/reference.md)）。

1. 设进程环境 `RK_D3D12_VIDEO_CAPS=1` 与 `RK_D3D12_LEVEL=11_0`。
2. 运行 `d3d12probe.exe -vaux -expect-h264 on`。结果：`vaux_queue` 的三类各一行都 `PASS`，末行 `TEST vaux_queue   PASS`；明细行记下三类与直接队列的时间戳频率。
3. 读驱动日志的三类队列建成行与组建成行。结果：解码队列有四个视频上下文与两条 PanVK 队列（伴随队列、`WORKER_QUEUE`），编码队列有两个视频上下文与两条队列，处理队列的组只有伴随队列与 RGA3、IEP2 的上下文（`companion_main`，没有 `WORKER_QUEUE`，见 [design.md](design.md) 的"处理队列的上下文组"；两个硬件单元都不可用时它不建组）；每个角色的节点序、单元号、句柄与建成耗时都在行内；三条栅栏都是 0。这一段同时读回 B2、B8。
4. 在第 2 步运行期间取一次 dxgkrnl 的 ETW（参数照 `tools/board/dflip-trace.ps1`）。结果：解码队列的 `Signal` 与 `Wait` 落在的上下文句柄与组建成行的 `MAIN` 相同；不同时记下实际句柄，按 [platform.md](platform.md) 的两种做法之一修改。这一段读回 B3。
5. 设 `$env:RK_D3D12_VIDEO_SEGMENT_PROBE='1'`，重新运行第 2 步。结果：解码与编码队列的每个延后段各有一行 `video segment probe queue=…`（`-vaux` 一次运行各一行），`deferred_signal_to_gpu_us` 都小于 10,000，没有 `CPU waiting the seg_start fence … failed` 行，`vaux_queue` 仍然 `PASS`；另有至少一行 `video worker queue probe queue=<类> k=<段号> submit_wait_us=<有限值> hr=0x00000000`，`submit_wait_us` 小于 10,000，没有 `video worker queue … failed` 与 `command pool … is left` 行；还有解码、编码队列各至少一行 `video segment order probe queue=video_decode|video_encode companion_k=1 deferred_k=2 p_wait=ok order=ok`，没有 `order=violated`、`order=unknown`、`p_wait=timeout` 与 `video group CPU wait failed` 行。把读数写进 [platform.md](platform.md)。等待超时或设备移除时按设计的选择另议。这一段读回 B4。
6. 对照第 2 步的 `timestamp_frequency` 与建成行的时间戳频率，并与节点 0 或直接队列的频率比较。结果：两者相同或差异有原因；不同时把取值写进 [platform.md](platform.md)。这一段读回 B5。
7. 拆设备后读未释放行。结果：视频上下文与同步对象的计数回到 0；解码与编码队列的拆除行为 `video group destroyed: … companion=1 worker_queue=1 skip_wait=0 vm_paging_noted=<n>`，处理队列的拆行为同一行、`contexts=2`（RGA3 与 IEP2 的上下文）且 `worker_queue=0`（没有 W 专用队列）。`vm_paging_noted` 的含义与读法见第 8 步。
8. 分页同步的两类行与两支拒绝行都在第 2 步那一次运行里读：
   - 探针的标准错误（`s0` 用 `2>&1` 取，与 stdout 一起）：至少 1 行 `video: paging waits before video submits on this context: gpu=<n> cpu-fallback=<n> cpu-timeout=<n> unusable-record=<n> (object=video context field=hcontext value=0x<句柄>)`。结果：各行 `cpu-timeout` 之和为 0、`unusable-record` 之和为 0；`video: paging point refused` 与 `video: paging point table full` 都是 0 行。`gpu` 之和只记读数：视频映射的分页栅栏在本次改动之前也会让它大于 0，不能据此区分本模块交的点。kmod 视频层的行只在这里，不在 `d3d12umd-<进程号>.log` 里。
   - 驱动日志（`C:\rock5t\tmp\d3d12umd-<进程号>.log`）：每条解码队列一行 `video group destroyed: … vm_paging_noted=<n>`。结果：字段存在即满足；`<n>` 记读数，为 0 不判失败——探针建资源与第一次解码之间分页通常已完成，这时没有点可交。"有点时一定交、并在 GPU 上等"由单测的第 17 例判。编码包已并入时，`-venc` 的运行按同一读法检查编码队列的拆除行。
   - 驱动日志里两支拒绝行：`video group %p: the process VM is not available (vk device %p, VM %p), the paging point is not noted and the submit continues` 是取不到进程 VM（`vk_dev` 或它的 `kmod.vm` 为空），`video group %p: the kmod device %p is not the one of the logical device %p (kmod device %p), the paging point is not noted and the submit continues` 是组的 kmod 设备不是逻辑设备的那个。结果：两行都是 0 行；出现任一行即判失败，因为它的含义是这次写表提交没有交分页点。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-D12V-QUE:<切片名>`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_video_queue_rules.h`、`mesa:src/panfrost/d3d12/d3d12_video_queue_panvk.c`、`mesa:src/panfrost/d3d12/d3d12_video_cmd.h`、`mesa:src/panfrost/d3d12/d3d12_video_list.c`、`mesa:src/panfrost/d3d12/d3d12_video_list.h`、`mesa:src/panfrost/d3d12/d3d12_video_list_cmds.c`、`mesa:src/panfrost/d3d12/d3d12_video_area.c`、`mesa:src/panfrost/d3d12/d3d12_video_exec.c`、`mesa:src/panfrost/d3d12/d3d12_video_exec.h`、`mesa:src/panfrost/d3d12/d3d12_video_exec_table.c`、`mesa:src/panfrost/d3d12/d3d12_video_deferred.c`、`mesa:src/panfrost/d3d12/d3d12_video_deferred.h` | — |
| `worker-probe` | 切片 | `VID-D12V-QUE:worker-probe` | — |
| `worker-default` | 切片 | `VID-D12V-QUE:worker-default` | — |

- `code` 只写 [README.md](README.md)"代码位置"表里本模块独有的文件：上下文组的计划与建拆、执行器与执行器表、三种视频列表、视频表的填表与延后段。表里另外几个文件由多个模块共用，不写进来：`d3d12_queue_rules.h`、`d3d12_queue.c`、`d3d12_cmd_pool.c` 与 `d3d12_cmd_list.c` 是队列与命令列表的公共代码，`d3d12_video_backend.h` 与 `d3d12_video_res_panvk.c` 是后端视频子表与视频资源的代码。
- 本表没有 `L2` 行：单测在 mesa 套件 `d3d12` 里，运行方法见上文"命令"一节；这个套件另含别的模块的单测，不作本模块的一项。
- `worker-probe` 打开诊断开关 `RK_D3D12_VIDEO_SEGMENT_PROBE` 运行一次 `d3d12probe.exe -vaux -expect-h264 on`，判上文"开发板步骤"第 5、7、8 步里与 W 专用队列、延后段探针和拆除有关的各条：`vaux_queue` 为 `PASS`；解码、编码队列各至少一行 `video worker queue probe … hr=0x00000000`，`submit_wait_us` 都小于 10,000；两类队列各有 `video segment probe` 行（`deferred_signal_to_gpu_us` 都小于 10,000）与 `p_wait=ok order=ok` 的 `video segment order probe` 行；每条解码、编码队列的建成行里有一行 `role WORKER_QUEUE`（节点 0、单元 0、上下文非空）；拆除行的条数等于解码、编码、视频处理三类队列的条数（`{#vgroup} = {#decq}+{#encq}+{#wq0}`），带 W 专用队列的行与解码、编码的条数相同（`{#wq1} = {#decq}+{#encq}`），不带的行不多于视频处理队列的条数（`{#wq0} ≤ {#procq}`），没有 `companion=0` 或 `skip_wait=1`；拆设备之后上下文与同步对象的未释放计数为 0；没有 W 专用队列的拒绝与失败行、`the command pool … is left`、`video group backend is missing` 与分页点的两支拒绝行。`vm_paging_noted` 只记读数。
- `worker-default` 不设诊断开关运行同一条命令：`vaux_queue` 仍为 `PASS`，没有 `video worker queue probe` 与延后段的两种探针行，W 专用队列的建成行与拆除行的判法同上。
- 两个切片都不判内核日志：`-vaux` 的错误帧一段按设计造出失败作业，内核日志里有 `E` 级的 `job failed` 行（[作业执行与完成](../../engine/jobs/testing.md)的切片用这一点判失败作业之后的完成行）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 30.0.1119.2102 | 第 5 步通过：`video segment probe queue=video_decode k=2 companion_us=107 deferred_signal_to_gpu_us=242`、`queue=video_encode k=2 companion_us=71 deferred_signal_to_gpu_us=207`，没有等待失败行。`vaux_queue` 为 `FAIL a1 step=get_timestamp_frequency hr=0x80004001`：时间戳频率由视频辅助命令一模块实现，尚未做 |
| 2026-12-12 | 30.26.1212.557 | `vaux_queue` 两个适配器都 `PASS`（时间戳频率已由视频辅助命令一模块实现，见[辅助命令的测试](../aux-commands/testing.md)）。新加的两个切片 `worker-default`、`worker-probe` 不通过：拆除计数 `#vgroup=46`，判据要 36，原因未查 |
| 2026-12-12 | 电脑（回放两轮证据，不连开发板） | 原因查明：判据写错，不是驱动缺陷。多出的 10 个组是视频处理队列的组——`-vaux` 建 20 条解码、16 条编码、10 条视频处理队列，三类各建一个组（`design.md` 的"处理队列的上下文组"，`0a4a1224d` 起文档如此；判据文件写在它之前的 `3a43b9b55`，按"处理队列不建上下文组"只算了两类）。证据：两个切片的日志都是 10 条 `type video_process` 建成行、10 条 `worker_queue=0` 拆除行（`contexts=2`，只有 `COMPANION` 与 `HW_RGA3`、`HW_IEP2` 三个角色），36 条 `worker_queue=1` 与 36 条解码、编码建成行一一对应。判据改为三类计数并分开 worker_queue：`board-run.ps1 -Replay <那一轮的证据目录> -Module VID-D12V-QUE` 两片 `BOARD-RUN: PASS (pass=140 fail=0 skip=0 invalid=0)`；同一天早一轮的 `worker-default` 拆除三条也通过（`#vgroup=28 = 22+6`），那一轮另有 `vaux` 因环境变量泄漏 FAIL，与本项无关 |
