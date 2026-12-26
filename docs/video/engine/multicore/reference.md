# 多核调度的参考

本文件列出两核调度用到的常量、函数入口、诊断出参与日志行。原理、规则与次序见 [design.md](design.md)；外部依据见 [platform.md](platform.md)。

## 1. 常量

### 1.1 引擎号与主引擎

引擎号是 `GPU_VIDEO.Eng[]` 的下标，定义在 `driver/video_calc.h`：

| 常量 | 值 | 单元 | 主引擎 | 所在节点 |
|---|---|---|---|---|
| `RKG_VID_ENGINE_VDEC0` | 0 | vdec0（`VDPU381`） | 自己 | 节点 1（解码节点） |
| `RKG_VID_ENGINE_AV1` | 1 | AV1（`VDPU981`） | 自己 | 自己的节点 |
| `RKG_VID_ENGINE_VENC0` | 2 | 编码核 0（`VEPU580`） | 自己 | 编码节点 |
| `RKG_VID_ENGINE_VDEC1` | 3 | vdec1（`VDPU381` 的第二个解码核） | vdec0 | 节点 1 的第二引擎 |
| `RKG_VID_ENGINE_VENC1` | 4 | 编码核 1（`VEPU580` 的第二个编码核） | 编码核 0 | 编码节点的第二引擎 |

- 主引擎表是 `RkgVidMcoreMaster`，取法 `RkgVidMcoreMasterOf(EngIx)`；越界的引擎号回它自己。
- 预留的 `RKG_VID_ENGINE_VDPU121`（5）与 `RKG_VID_ENGINE_JPEGD`（6）的主引擎是它们自己，还没有引擎描述。
- 节点序按主引擎编号：节点数与节点序由在运行的主引擎决定，第二引擎不占节点序。编码节点的节点序随 AV1 是否在运行而变（2 或 3），见[节点与上下文的参考](../nodes/reference.md)。

### 1.2 上限与容量

| 常量 | 值 | 位置 | 含义 |
|---|---|---|---|
| `RKG_VID_ENGINE_COUNT` | 14 | `driver/vid_ids.h` | 有引擎描述（描述对象在各单元文件，`driver/vdec.c` 的指针表 `vidEngDesc`）的引擎数：`Eng[]` 的长度与按引擎号遍历的上界 |
| `RKG_VID_ENGINE_MASTER_COUNT` | 11 | `driver/vid_ids.h` | 主引擎数。节点上限跟随它，不跟随 `RKG_VID_ENGINE_COUNT` |
| `RKG_VID_ENGINE_SLOTS` | 14 | `driver/vid_ids.h` | 引擎号的上界：主引擎表与建表的"已上电"数组的长度 |
| `RKG_VID_NODE_MAX` | `RKG_VID_ENGINE_MASTER_COUNT` | `driver/vid_ids.h` | 视频节点序的上限 |
| `RKG_REPORT_NODES` | 1 + `RKG_VID_ENGINE_MASTER_COUNT` | `driver/rk3588gpu.h` | 有中断上报器的节点数（含节点 0） |
| `RKG_PREEMPT_VIDEO_NODE_MAX` | 11 | `driver/wddmif.h` | 可抢占的视频节点上限；`driver/ddi.c` 的编译期断言把它与主引擎数绑在一起 |
| `RKG_VID_MC_PICK_NONE` | 2 | `driver/video_mcore_calc.h` | 分派没有可用的引擎；单引擎节点"没有第二引擎"也用这个值 |
| `RKG_VID_MC_CTX_CAP` | 8 | `driver/video_mcore_calc.h` | 每个节点的上下文绑定表槽数。表满时按上报表链表回退，正确性不依赖它 |
| `RKG_VID_MC_ORDER_CAP` | 64 | `driver/video_mcore_calc.h` | 主机单测的上报表模型（定容量环形数组）的项数。内核的上报表是链表，没有容量上限 |

### 1.3 上报表的结果栏

| 常量 | 值 | 含义 |
|---|---|---|
| `RKG_VID_MC_ST_NONE` | 0 | 已受理，还没有完成判定 |
| `RKG_VID_MC_ST_DONE` | 1 | 作业执行成功 |
| `RKG_VID_MC_ST_FAIL` | 2 | 失败（含拒绝与启动失败） |
| `RKG_VID_MC_ST_TIMEOUT` | 3 | 每作业软件预算 1.2 秒（严格早于 TDR 假设 2 s） |
| `RKG_VID_MC_ST_FAULT` | 4 | 页错误等故障，等复位之后按故障上报 |

## 2. 函数

### 2.1 节点的引擎集合

| 函数 | 位置 | 说明 |
|---|---|---|
| `RkgVidNodeLayoutEng` | `driver/video_node_calc.h` | 启动设备时按"已上电"数组建节点表：主引擎依次编节点序，在运行的第二引擎把自己的引擎号位置进主引擎那一项的 `RKG_VID_NODE.Set` |
| `RkgVidNodeEngines(T, NodeOrdinal)` | `driver/video_node_calc.h` | 节点序 → 引擎集合（bit = 引擎号）；节点 0、越界与空项回 0 |
| `RkgVidMcSetPair(Set, Master, &Second)` | `driver/video_mcore_calc.h` | 集合 → 引擎数（1 或 2）与第二引擎的引擎号 |
| `RkgVidJobNodeOfEngine`、`RkgVidJobUnitOfEngine` | `driver/video_node_calc.h` | 引擎号 → 节点序、提交私有数据的单元号；第二引擎先换成主引擎再查节点表 |

### 2.2 分派与按序上报

| 函数 | 位置 | 说明 |
|---|---|---|
| `RkgVidMcPick` | `driver/video_mcore_calc.h` | 分派的纯判定：输入上下文的在途数与绑定、两个引擎的队列深度与可用性，回节点内引擎序或 `RKG_VID_MC_PICK_NONE` |
| `RkgVidMcUsable(Running, RtpmOff, RtpmHold, Broken, ResetAsk)` | `driver/video_mcore_calc.h` | 分派的"可用"口径：能接作业（在运行，或由运行时电源关着、扣着）、没有失效、没有复位待处理 |
| `vidMcSubmit`、`vidMcSubmitAbort` | `driver/vid_mcore.c` | 提交入口 `RkgVidSubmit` 的接入点：在节点的上报表锁内查绑定、分派、登记；受理失败时撤回登记 |
| `vidJobFinishMc` | `driver/vid_mcore.c` | 完成路径：标结果、取可上报的前缀、逐项上报并移出，更新暂存计数 |
| `vidMcOrderDrop` | `driver/vid_mcore.c` | 清队列清掉而不补报的作业在释放前摘出上报表 |
| `RkgVidMcOrderTake`、`RkgVidMcOrderPop`、`RkgVidMcStFinal` | `driver/video_mcore_calc.h` | 取前缀与"有没有结果"的判定，内核与主机单测同一份 |
| `RkgVidMcCtxBound`、`RkgVidMcCtxBind`、`RkgVidMcCtxRelease`、`RkgVidMcOrderBound` | `driver/video_mcore_calc.h` | 上下文绑定表的查、绑、放与表满时的链表回退 |
| `RkgVidMcPfReady` | `driver/video_mcore_calc.h` | 页错误上报是否可以发出（肇事栅栏号不高于节点最后上报值） |
| `RkgVidPfTakeVerdict(Pending, TwoEng, Fence, Last)` | `driver/video_mcore_calc.h` | 在上报表锁内判推迟的页错误现场取不取：`RKG_VID_PFT_NONE`（没有现场）、`_DEFER`（还不到上报次序，留着）、`_TAKE`（拷出现场并清待上报位） |
| `vidJobAnswerPreempt` | `driver/vid_mcore.c` | 按节点应答抢占：节点的全部引擎都空闲时由最后一个空闲的引擎应答 |

### 2.3 复位与查询

| 函数 | 位置 | 说明 |
|---|---|---|
| `RkgVidMcNodeResetEngines(Set, Master, Out)` | `driver/video_rst_calc.h` | 节点复位要复位的引擎，引擎号小的在前；单引擎节点只有主引擎 |
| `RkgVidRecoverEngine` | `driver/vid_reset.c` | 系统的节点复位（`DxgkDdiResetEngine` 经 `driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`（`RkgErResetVideoNode`））的视频入口：对节点的每个引擎依次复位 |
| `RkgVidMcAbortFence` | `driver/video_rst_calc.h` | 节点复位回给系统的 `LastAbortedFenceId`：两个引擎各自最后中止的栅栏号与节点最后上报值三者取最大 |
| `RkgVidMcNodeQuery` | `driver/video_rst_calc.h` | `QueryEngineStatus` 按节点的回答：任一引擎复位进行中报不响应，`StallMs` 取两个引擎的较大者 |
| `RkgVidRstInit`、`RkgVidRstDone` | `driver/vid_reset.c`（声明在 `driver/video.h`） | 每个引擎一套超时定时器、DPC 与复位工作项的建立与停止。vdec1 与编码核 1 的上电链在置"在运行"之后、打开屏蔽之前调前者，下电链开头调后者 |
| `RkgVidEngPowerDownStop` | `driver/vid_reset.c` | 下电链的"停单元"一段：清本引擎的整队，清掉了已启动的队首或本引擎还有扣留时先复位单元。vdec0、AV1、编码核 0 与 vdec1 的下电链共用 |

## 3. 诊断出参

Escape `0xE08 VIDEO_STATE` 第 6 版有 vdec1 段、编码核 1 段与节点 1、编码节点的两核调度段（`NodeInflightMax`、`PairStart`、`OrderHeld`、`OrderHeldMax`）。偏移、字段与 `gpudiag state` 的 `video_jobs_inflight`、`video_mcore` 两行见[视频诊断的参考](../../platform/diagnostics/reference.md)的"Escape `VIDEO_STATE`"一节；四项计数的口径见 [design.md](design.md) 的"状态表"。

## 4. 日志行

| 日志行（原文） | 级别 | 含义 | 出现条件 |
|---|---|---|---|
| `vdec: node <序> engine set 0x<集合>: engine <主引擎号> (primary, unit <单元号>), engine <第二引擎号> (second, unit <单元号>)` | `I` | 两引擎节点的引擎集合，紧接该节点的 `vdec: node <序> = …` 一行。例：`vdec: node 1 engine set 0x9: engine 0 (primary, unit 1), engine 3 (second, unit 1)`。第二引擎的单元号与主引擎相同 | 每次启动设备建节点表时；只有集合有两个引擎的节点写，`VideoDec1`、`VideoEnc1` 都为 0 时不出现（`driver/qai.c` 的 `RkgVidNodesSet`） |
| `vdec: vdec1 is running but node 1 does not exist …`、`vdec: vdec1 not joined to node 1 …`，以及编码核 1 的同两行 | `W` | 第二引擎在运行而主引擎的节点不存在；开关要求上电而第二引擎的上电链没有完成。原文见[节点与上下文的参考](../nodes/reference.md)的"日志行" | 每次启动设备，各至多一行 |
| `vdec: engine <n> (node <n>) has no timeout timer yet (its power-on chain does not establish one): establishing it now` | `I` | 提交或节点复位之前发现该引擎的超时定时器与复位工作项还没有建立，在这里补建。第二引擎的那一套由上电链建立，正常运行时不出现 | 出现时说明上电链没有建立，按缺陷处理 |
| `vdec: ResetEngine node <n>: engine <a> and engine <b> are reset in turn (system request)` | `W` | 系统要求复位一个两引擎节点：两个引擎依次复位，引擎号小的先 | 每次两引擎节点的 `DxgkDdiResetEngine` |
| `vdec: engine 3 (node 1): engine reset (<原因>) …` | `W`、`I` 或 `E` | vdec1 的单引擎复位行，行文同 vdec0 的 `vdec: engine reset (<原因>) …`。见[超时与单引擎复位的设计](../engine-reset/design.md) | vdec1 超时、出错、页错误或系统请求复位时 |
| `video: venc1 engine reset (<原因>) …`、`video: venc1 job …`、`video: venc1 page fault …` | `W`、`I` 或 `E` | 编码核 1 的复位、作业失败与页错误行，行文同编码核 0 的 `video: venc …` 各行。见[视频诊断的参考](../../platform/diagnostics/reference.md) | 编码核 1 作业出错或页错误时 |
| `video: vdec1 power-off chain done (…)`、`video: venc1 power-off chain done (…)` | `I` | 两个第二引擎的下电链完成行，带中断计数。各字段见[视频诊断的参考](../../platform/diagnostics/reference.md) | 下电链成功时 |
