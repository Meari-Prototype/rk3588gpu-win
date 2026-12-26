# 视频诊断的设计

本文件写视频单元诊断各入口的分工与归属：按需探测、视频状态的只读 Escape、计数，以及三个 ETW 事件。Escape `VIDEO_PROBE` 的码、入出参与返回值见 [reference.md](reference.md)，探测的流程见 [README.md](README.md#按需探测)，测试判据见 [testing.md](testing.md)。

## 概述

| 入口 | 在哪 | 做什么 | 读者 |
|---|---|---|---|
| 按需探测 | Escape `VIDEO_PROBE`（`0xE07`） | 按需为 vdec0 上电、读寄存器、下电，三份快照随出参返回 | 开发者与测试脚本 |
| 视频状态 Escape | Escape `VIDEO_STATE`（`0xE08`） | 只读节点数、开关生效值、是否在运行、vdec0 的作业计数与 AV1 的作业计数 | `gpudiag` 与测试脚本 |
| 计数 | `driver/video.h` 的 `GPU_VIDEO` | 提交、作业、超时与中断的累计 | 上两处入口与汇总日志行 |
| 三个 ETW 事件 | `driver/etw.c` 的 provider `RK3588Gpu.Kmd` | 作业失败、引擎复位完成、IOMMU 页错误的结构化副本 | WPA、GPUView |

## 按需探测

探测的归属在 [README.md](README.md) 的"职责"与"按需探测"两节：Escape `VIDEO_PROBE` 的入参、出参、权限与返回值归本模块，上电、下电的步骤与两项判定归[电源域与时钟](../power-clock/README.md)（`VID-PLAT-PWR`），IOMMU 寄存器的含义归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)（`VID-MMU-RKMMU`），Escape 信封与权限检查的公共机制归[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG-DESC`）。本文件不再重复。

## 视频状态的只读 Escape（`0xE08 VIDEO_STATE`）

- 归属：码在 GPU 内核驱动的诊断类 Escape 码表里（`driver/rk3588gpu_wddm.h` 的码表行 `0xE08`），分发点是 `driver/escape.c` 的 `RkgEscVideoState`，取数在 `driver/video_hw.c` 的 `RkgVidDiagFill`；出参 `rkgpu_video_state` 版本 4 共 168 字节（版本 1 是 64 字节的 vdec0 段，版本 2 在末尾追加 40 字节的 AV1 段，版本 3 再追加 40 字节的编码段，版本 4 再追加 24 字节的在途作业段，已有字段的偏移不变；出参容量只够版本 3 的调用方收到 144 字节的版本 3），逐字段的偏移与含义见[诊断类 Escape 的接口](../../../kmd/diagnostics/diag-escapes/reference.md#0xE08%20VIDEO_STATE)与本目录的 [reference.md](reference.md#escape-video_state)。
- 只读 `GPU_VIDEO` 的计数字段，不读写任何视频寄存器：视频关闭、上电链没有走过、vdec0 窗口没有映射时都可以调用，出参照样填写。公开级，不带 `hDevice`、不置 `HardwareAccess`。
- 读法：`gpudiag state` 的 `video_jobs` 一行是 vdec0 段，`video_jobs_av1` 一行是 AV1 段，`video_jobs_enc` 一行是编码段，`video_jobs_inflight` 一行是每个视频节点的在途作业数最大值。行文与字段的对应关系见[作业执行与完成的接口](../../engine/jobs/reference.md)第 8 节，例如：

  ```
  video_jobs        nodes 3, submit 40, ok 38, start 38, done 37, fail 1, timeout 1, reject 2, nostart 0, queued 0, preempt 1, last 0x00000016 (bit1 irq-raw, bit2 ready, bit4 error)
  video_jobs_av1    submit 12, ok 12, start 12, done 12, fail 0, timeout 0, reset 0, reject 0, fault 0, last 0x00001000
  video_jobs_enc    submit 30, ok 30, start 30, done 29, fail 1, timeout 0, reset 1, reject 2, fault 0, last 0x00000001
  video_jobs_inflight vdec0 node 1 max 2, av1 no node, enc node 2 max 1
  ```

- 判读：间隔一段时间读两次，各计数字段前后一致说明这段时间没有新增的提交、失败与中断；`fail`、`timeout` 增长说明有作业按失败收尾。开发板判据（[testing.md](testing.md) 第 3 条）用的就是这个读法。
- 在途作业数的最大值用来定出系统一次交给一个视频节点几个作业：它是"已受理而未完成"的作业数（入队加一，完成、失败或清队列减一）出现过的最大值，按每次启动设备统计（启动设备时清零）。驱动上报给系统的 `DXGK_VIDSCHCAPS.HwQueuePacketCap` 现在是 0（`driver/qai.c`），WDK 头对这个 4 位字段的说明是"maximum number of DMA packets allowed to be queued to a node" `[SDK: shared/d3dkmddi.h:2016]`；读数是对照系统实际行为的依据，驱动不按它调度。
- 计数从驱动加载起累计，设备重启之前不清零，本码不清零。旧驱动不认识这个码时，`gpudiag` 输出一行 `not reported`，不把 `state` 判为失败；旧驱动只回版本 1 的 64 字节时，`video_jobs` 仍然打印，`video_jobs_av1` 写 `not reported` 与原因。

## 计数

- 提交与作业的计数逐项表在[作业执行与完成的接口](../../engine/jobs/reference.md)第 6 节（`VidSubmit`、`VidJobStart`、`VidJobDone`、`VidJobFail`、`VidTimeout` 等），超时与复位的计数在[超时与单引擎复位的接口](../../engine/engine-reset/reference.md)第 4 节（`VidRecover`、`VidRecoverSoft`、`VidRecoverHard` 等），中断的计数在[中断分派](../../platform/interrupts/README.md)。本模块写归属与读法，不重复逐项定义。
- 两个读法：Escape `0xE08` 读到的是调用那一刻的值；汇总日志行 `vdec: jobs: …` 在下电链完成与复位完成各写一次（`driver/vdec.c` 的 `RkgVidJobsLog`），字段与 `video_jobs` 显示一致。日志量大时这一行会被覆盖，Escape 读计数本身，不受影响。

## 三个 ETW 事件

三个事件挂在 GPU 内核驱动的 ETW provider（`RK3588Gpu.Kmd`）上，provider 的注册、开销与开会话的方法归[ETW 事件与诊断报告的设计](../../../kmd/diagnostics/etw/design.md)。关键字是视频位 `0x80`，取此前七个关键字位之后的下一个空闲位；三个事件共用这一位；只要视频以外的事件时，关键字写 `0x7f`。

每个事件在视频模块对应日志行的同一位置、同一 IRQL 输出一次：事件是日志行的结构化副本，字段取值与日志行相同，判定与次序一字不改。字段由 `driver/etw.h` 的三个填写函数从日志行取用的同一组输入计算得出（`RkgEtwVidJobFailFill`、`RkgEtwVidEngineResetFill`、`RkgEtwVidMmuFaultFill`），换算只有这一处，主机单测与驱动共用同一份。

| 事件 | 级别 | 字段 | 对应日志行 | 挂点（文件与函数） | IRQL |
|---|---|---|---|---|---|
| `VideoJobFailed` | 2 错误 | `Node`、`Fence`、`Reason`、`Vdec0` | `E vdec: job <N> failed (<原因>): …`（每个失败的作业一行） | `driver/vdec.c` 的 `RkgVidJobDpc`，错误位与硬件超时分支 | DISPATCH（DPC） |
| `VideoEngineReset` | 4 信息 | `Node`、`Soft`、`Hard`、`Status0`、`Status1` | 三个视频引擎的复位完成行（`I vdec: engine reset (<原因>) done: … soft <n> hard <n>, node <n> resumes …`，AV1 与编码核的行首见[超时与单引擎复位](../../engine/engine-reset/design.md)；每次复位成功一行） | `driver/vid_reset.c` 的 `vidRecoverRun`，复位成功出口 | PASSIVE（复位工作项） |
| `VideoMmuFault` | 2 错误 | `Group`、`Iova`、`Write`、`Status`、`Pid`、`Fence` | `E vdec: page fault group <g> addr <a> <rw> (STATUS …): pid … ctx … fence <f>`（每次上报一行） | `driver/vid_reset.c` 的 `vidPfReport`（`RkgVidJobDpc` 判出页错误之后由复位工作项上报） | DISPATCH（DPC） |

### `VideoJobFailed`

- 用途：记录一个按失败收尾的视频作业。错误位或硬件超时的作业跟着一次复位，事件给出节点号、作业号、失败原因与 `0x380` 的读数，与作业失败行的同一组取值对照（该行的行文见[作业执行与完成的接口](../../engine/jobs/reference.md)第 7 节）。
- `Reason` 是失败原因的枚举，取值与日志行的判定名一一对应：0 `none`、1 `done`、2 `fail`、3 `timeout`、4 `page fault`，越界的判定值折叠成 5。挂在这一处的判定只产生 `fail`（错误位）与 `timeout`（硬件超时）两种。
- 视频作业以提交栅栏号标识：日志行 "job <N>" 的 N 与事件字段 `Fence` 是同一个数。
- 页错误造成的失败不上这个事件：那一支走 `VideoMmuFault` 与页错误的上报路径。

### `VideoEngineReset`

- 用途：记录一次成功的视频引擎复位，三个引擎（vdec0、AV1、编码核 0）都输出，`Node` 是被复位引擎的节点序。`Soft` 与 `Hard` 是该引擎软复位与硬复位的累计次数（`RKG_VID_JOB_ENG` 的 `VidRecoverSoft`、`VidRecoverHard`），`Status0` 与 `Status1` 是复位之后两组 IOMMU 的 `STATUS` 读数，与复位完成行的 `after: iommu status` 两个数相同；AV1 没有两组 IOMMU，两项恒为 `0xFFFFFFFF`。该行的行文见[超时与单引擎复位的接口](../../engine/engine-reset/reference.md)第 6 节。
- `STATUS` 为 `0xFFFFFFFF` 表示未读到：单元不在运行或窗口没有映射时，`vidMmuSnap`（`driver/vdec.c`）与 `vidVencMmuSnap`（`driver/video_venc_hw.c`）以这个值填未读到的各项。
- 复位失败的出口只有一行 `E`（节点停止，单元是否标为失效见那一行），没有"完成"可记录，因此不打事件。

### `VideoMmuFault`

- 用途：记录一次上报的视频 IOMMU 页错误：组号（0 是窗口 `0x700` 起的一组，1 是 `0x740` 起的一组）、故障地址、读写、该组 `STATUS`、肇事作业的进程号与提交栅栏号，与页错误行的同一组取值对照（该行的行文见[视频页错误的接口](../../iommu/page-faults/reference.md)第 4 节）。
- `Write` 为 1 表示写访问，与日志行 ` write`／` read` 的选择一致（非 0 的输入归一成 1）。上下文指针不进事件：provider 的规则是事件只带数字字段，不带进程名、路径一类内容。
- 复位期间到达、被忽略的故障只计数，日志与事件都不写；找不到肇事作业的故障只写一行 `W` 并计数，同样不上报、不打事件。

## 与判定和次序的关系

三个挂点都在对应日志行的输出语句之后、下一个动作之前：作业失败行之后、排复位之前；复位完成行之后、作业汇总行之前；页错误行之后、排复位之前。写事件不返回失败，不改变挂点原有的返回值与后续动作；日志行本身、判定条件与复位次序都没有改动。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三个事件各在对应日志行旁边输出一次，字段取值与日志行相同 | 日志与事件是同一件事的两份记录，两处取值一致才能互相对照；回归判据仍以日志为准，事件只用于分析（与 ETW 模块的分工一致） | 只打事件不写日志，或两处各算各的取值 | 代码 |
| 字段由 `driver/etw.h` 的纯函数从日志行的同一组输入填出 | 换算只在一处，事件与日志行不会各自漂移；`test\run-core.ps1` 只链接固定的几份 .c，纯函数一律放头文件，主机单测不需要内核环境 | 在挂点里各自换算 | 代码 |
| 关键字新加一位 `0x80`，三个视频事件共用 | 视频是可选功能，缺省采集（`0x7f`）可以不带视频事件；一个中模块一位，粒度与已有的复位位、故障位一致 | 与复位共用 `0x1`；每个事件单独一位 | 代码 |
| 事件只带数字字段，不带上下文指针 | 与 provider 的既有规则一致：事件里不带进程名、路径等字符串；事件被消费时指针也无法解引用 | 把上下文指针也放进事件 | `docs/kmd/diagnostics/etw/design.md` |
| 作业号与栅栏号合并为一个字段 `Fence` | 视频作业以提交栅栏号标识（作业的标识就是提交栅栏号，见[作业执行与完成](../../engine/jobs/design.md)的"队列与内存"），两者是同一个数 | 两个字段填同一个数 | 代码 |
| 复位失败不打 `VideoEngineReset` | 失败出口没有"完成"的取值可填：失败后的计数与状态由下一行 `E` 与失效状态表达 | 失败也打一条，`Status` 填失败码 | 代码 |
