# 节点与上下文的接口

本文件写节点表、建上下文与各查询接口的回答、拒绝原因、计数器与日志行。开关 `VideoEnable` 的取值与生效时机见[电源域与时钟的设计](../../platform/power-clock/design.md)，编码开关 `VideoEnc` 的取值与上电链见[视频编码的内核设计](../../encode/kernel/design.md)，本文件不重复。

## 1. 节点表

节点数出现在两处回答，两处都取 `driver/video_hw.c` 的 `RkgVidNodes`。`DRIVERCAPS` 的 `GpuEngineTopology.NbAsymetricProcessingNodes` 是一处。`PHYSICALADAPTERCAPS` 的 `NumExecutionNodes` 是另一处。系统按物理适配器能力逐节点调用 `GetNodeMetadata`：开发板实测 `NumExecutionNodes` 为 1 时，日志里只有 `GetNodeMetadata node 0`（engine type 1）。

节点表由启动设备在各单元的上电链之后算一次（`driver/qai.c` 的 `RkgVidNodesSet`），写进 `GPU_VIDEO` 的 `NodeTable` 与 `NodeCount`，停止设备清零，其间只读。节点序按主引擎的引擎号次序（vdec0、AV1、编码核 0、VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2），把在运行的主引擎编成连续的节点序，跳过的单元不占号；第二引擎（vdec1、编码核 1 与 RGA3 核 1）不占节点序，只进主引擎节点的引擎集合（判定在 `driver/video_node_calc.h` 的 `RkgVidNodeLayoutEng`）。八种组合的次序见[设计](design.md)的"节点表与节点数"。

| 节点序 | 类型 | 名字 | 引擎号 | 单元号 | 引擎数 | 何时存在 |
|---|---|---|---|---|---|---|
| 0 | `DXGK_ENGINE_TYPE_3D` | `GPU CSF` | — | — | 1 | 始终存在（只计算变体为 `OTHER`） |
| 1 | 解码或编码 | `VDPU381`、`VDPU981`、`VEPU580`、`VDPU121` 或 `RKJPEGD` | 0、1、2、5 或 6 | 1、2、3、4 或 5 | 1～2 | 至少一个视频单元在运行（节点 1 在 vdec1 也在运行时有引擎 0 与 3 两个） |
| 2 | 解码或编码 | 同上，取第二个在运行的单元 | 同上 | 同上 | 1 | 两个以上的视频单元在运行 |
| 3 | 解码或编码 | 同上，取第三个在运行的单元 | 同上 | 同上 | 1 | 三个以上的视频单元在运行 |
| 4 | 解码 | 第四个在运行的主引擎 | 5 或 6 | 4 或 5 | 1 | 四个以上的主引擎在运行 |
| 5 | 解码 | `RKJPEGD` | 6 | 5 | 1 | 五个主引擎都在运行（rkjpegd 接在 VDPU121 节点之后） |
| 6～9 | 编码 | `VEPU121-0`～`VEPU121-3`（按核号次序，没起来的核不占号、后面前移） | 7、8、9 或 10 | 6 | 1 | rkjpegd 之后的 VEPU121 核在运行（`VideoJpege` 为 1 且该核被 `VideoJpegeCores` 选中、链完成） |
| 10 | 视频处理 | `RGA3` | 11（核 1 也在运行时集合里有 12） | 7 | 1～2 | VEPU121 之后的 RGA3 核 0 在运行（`VideoRga` 为 1 且该核被 `VideoRgaCores` 选中、链完成；核 1 在运行时只进引擎集合） |
| 11 | 视频处理 | `IEP2` | 13 | 8 | 1 | RGA3 之后的 IEP2 在运行（`VideoIep` 为 1 且链完成；它的链排在其余各单元之后） |

依据：`driver/video_node_calc.h` 的 `RkgVidNodeLayoutEng`、`RKG_VID_NODE` 与 `driver/qai.c` 的 `RkgVidNodesSet`。

- 对系统每个视频节点都只报 `EngineOrdinal` 0 一个引擎；节点 1 的第二个引擎（vdec1）在驱动内部分派，系统不经手（见[两核调度的设计](../multicore/design.md)）。
- 节点的引擎集合存在节点表的 `RKG_VID_NODE.Set`（位掩码，bit = 引擎号），取法是 `RkgVidNodeEngines`：节点 1 在 vdec0 与 vdec1 都在运行时是 `0x9`，只有 vdec0 时是 `0x1`；节点 2、3 各只有主引擎一位；VDPU121 的节点只有它自己一位（`0x20`），rkjpegd 的节点只有它自己一位（`0x40`），四个 VEPU121 节点各只有自己的引擎一位（`0x80`、`0x100`、`0x200`、`0x400`），RGA3 的节点在两核都在运行时是 `0x1800`、只有核 0 时是 `0x800`，IEP2 的节点是 `0x2000`；节点 0、越界的节点序与空项回 0。集合随节点表建立，停止设备清零。
- 节点表查不出"没有引擎"的节点：节点 0、节点数及以上的节点序与空项的引擎号都是 `RKG_VID_ENGINE_COUNT`（`RkgVidJobEngineOfNode`），单元号都是 0（`RkgVidNodeUnit`），元数据都回"没有视频节点"（`RkgVidNodeMetaVideo`）。
- 引擎号换算回节点序用 `RkgVidJobNodeOfEngine`，单元号用 `RkgVidJobUnitOfEngine`；两者都查同一张表，第二引擎先换成它的主引擎再查（vdec1 回 vdec0 的节点与该节点的单元号），没有节点的引擎回节点 0 与单元 0。
- 依赖引擎组的掩码与节点表一致：节点 0 为 `0x1`，视频节点为 `1 << 节点序`（`0x2`、`0x4`、`0x8`）；空项与越界的节点序回 `0x1`（`RkgVidDepGroupMask`）。
- 编码节点的引擎号是 2（`RKG_VID_ENGINE_VENC0`），它的作业队列与解码的两条同形；编码节点在运行时它的提交进引擎 2 的队列，编码核 1 在运行时进引擎 4 的队列（两核节点的分派见[两核调度](../multicore/reference.md)）。
- vdec1 的引擎号是 3（`RKG_VID_ENGINE_VDEC1`），主引擎是 vdec0。它有引擎描述与自己的作业队列（`RKG_VID_ENGINE_COUNT` 含它），两核调度的分派接入之后提交可以进它；vdec0 没有运行而 vdec1 在运行（`VideoEnable` 为 0 的公共段独立路径）时，它不属于任何节点、不收作业。
- VDPU121 的引擎号是 5（`RKG_VID_ENGINE_VDPU121`），节点名是 `RKG_VID_NODE_NAME_VDPU121`（4，`VDPU121`）。主引擎是它自己，节点接在编码节点之后；引擎描述在 `vidEngDesc`，作业描述在 `video_v121_calc.h`（两份，按开关 `VideoLegacyClrCache` 选）。rkjpegd 的引擎号是 `RKG_VID_ENGINE_JPEGD`（6），节点名是 `RKG_VID_NODE_NAME_RKJPEGD`（5，`RKJPEGD`）；主引擎是它自己，节点接在 VDPU121 节点之后，引擎描述在 `vidEngDesc`，作业描述在 `video_jpgd_calc.h`（`RkgVidJobJpgd`）。节点表按引擎号的上界 `RKG_VID_ENGINE_SLOTS`（14）定长。
- VEPU121 的四个节点名是 `RKG_VID_NODE_NAME_VEPU121_0`～`3`（6～9），显示串取共享头的 `RKG_VID_NODE_NAME_STR_VEPU121_0`～`3`（`VEPU121-0`～`VEPU121-3`；`RkgVidNodeNameText` 回窄串，名字加 `_W` 的是同一串的宽字符，两者逐字相同）。四个核各一个节点（引擎号 `RKG_VID_ENGINE_JPEGE0`～`3` = 7～10，主引擎是它自己，`vidEngDesc` 第 7～10 项）、名字各带核号，接在 rkjpegd 节点之后；单元 6 在查询与拒绝行里写单元名 `VEPU121`（`RkgVidJobUnitName`，不带核号——共享头没有这一串，函数里写）。某核的链没有完成时它的节点不报，后面的节点前移。
- RGA3 的节点名常量是 `RKG_VID_NODE_NAME_RGA3`（10），显示串取共享头的 `RKG_VID_NODE_NAME_STR_RGA3` 与 `_W`（都是 `RGA3`）；节点类型常量 `RKG_VID_NODE_TYPE_PROC`（3）是节点表在解码、编码之外的第三种类型，目标是 SDK 的 `DXGK_ENGINE_TYPE_VIDEO_PROCESSING`（4）。两核（单元 7）对系统报一个视频处理节点、名字 `RGA3`，节点接在 VEPU121 四个节点之后：核 0 的引擎号是 `RKG_VID_ENGINE_RGA3_0`（11，主引擎，`vidEngDesc` 第 11 项），核 1 是 `RKG_VID_ENGINE_RGA3_1`（12，第二引擎，第 12 项）；核 0 在运行时节点存在，只选核 1（`VideoRgaCores` 为 2）时核 1 仍然上电但没有节点、不收作业（节点是否存在由主引擎决定）。单元 7 在查询与拒绝行里写单元名 `RGA3`（`RkgVidJobUnitName`）。
- IEP2 的节点名常量是 `RKG_VID_NODE_NAME_IEP2`（11），显示串取共享头的 `RKG_VID_NODE_NAME_STR_IEP2` 与 `_W`（都是 `IEP2`）；节点类型同样是 `RKG_VID_NODE_TYPE_PROC`（3，对系统报 `DXGK_ENGINE_TYPE_VIDEO_PROCESSING`）。单元 8 对系统报一个视频处理节点、名字 `IEP2`，节点接在 RGA3 节点之后；引擎号是 `RKG_VID_ENGINE_IEP2`（13，主引擎是它自己，`vidEngDesc` 第 14 项），节点表里只有它一位（集合 `0x2000`）。它经公共段与低速段上电，不看 vdec0。单元 8 在查询与拒绝行里写单元名 `IEP2`（`RkgVidJobUnitName`）。
- 节点序上限 `RKG_VID_NODE_MAX`、有中断上报器的节点数 `RKG_REPORT_NODES` 与可抢占的视频节点上限 `RKG_PREEMPT_VIDEO_NODE_MAX` 都跟随主引擎数（`RKG_VID_ENGINE_MASTER_COUNT`，现在是 11、12、11），扩法与"加一个引擎要改的常量"见[设计](design.md)的"引擎号、节点上限与节点表的扩法"。
- 开关 `VideoEnc` 为 0（缺省）时编码核不上电，节点表里没有编码节点：节点序、引擎号、单元号与元数据与并入编码之前逐值相同（`driver/qai.c` 的 `RkgVidNodesSet`）。

## 2. 建上下文的受理与拒绝

### 2.1 视频上下文私有数据

视频上下文的私有数据是 `RKG_VID_CTX_PRIV`（16 字节），与用户态共用的定义在 `driver/rk3588gpu_wddm.h`，字段与布局见[视频提交格式](../submit-format/reference.md)。受理条件按下列顺序判，第一项不合格就停 [参考: driver/video_calc.h:4051]：

| 顺序 | 条件 | 不合格时 |
|---|---|---|
| 1 | `PrivateDriverDataSize` 不小于 16 | `STATUS_INVALID_PARAMETER` |
| 2 | 指针非空 | `STATUS_INVALID_PARAMETER` |
| 3 | `Magic` 为 `'VKGR'` | `STATUS_INVALID_PARAMETER` |
| 4 | `Version` 为 1 | `STATUS_INVALID_PARAMETER` |
| 5 | `Unit` 等于节点表给这个节点序的单元号（vdec0 为 1，AV1 为 2，编码核 0 为 3） | `STATUS_INVALID_PARAMETER` |

长度排在最前面：长度不足时驱动不读调用者的缓冲，也不看后面的字段——那种数据块里后面的字段不在调用者给的内存里。

`Flags` 目前没有定义位，非 0 时接受并写一行 `D` 级日志记下取值，不拒绝：以后在这里加位时，拒绝会使旧用户态驱动无法建上下文。

### 2.2 拒绝原因

每条拒绝写一行 `W` 级日志，第一次写对象（设备指针）、字段与取值，之后只加计数。运行时句柄只在建视频上下文成功那一行的日志里出现，拒绝行不带它。

节点序在节点表里没有视频节点（单元号为 0）时拒绝，写出的行按节点序分三种：

```
W ddi: create context on device <设备>: node 1 refused: adapter reports 1 node (video not available), VideoEnable=0, HwSch=0; the same reason is only counted after this (n=1)
W ddi: create context on device <设备>: node 2 refused: the adapter reports 2 node(s), so node 2 does not exist; node 1 needs the video power-on chain, node 2 needs the AV1 chain or the encoder chain (Parameters\VideoEnable, VideoAv1, VideoEnc; Av1Enable=0, Av1State=0, EncEnable=0, EncState=0); the same reason is only counted after this (n=1)
W ddi: create context on device <设备>: node 3 refused: the adapter reports 3 node(s), so this node does not exist; the units are numbered in the order vdec0, AV1, encoder as they come up (Parameters\VideoEnable=0, VideoAv1=0, VideoEnc=0); the same reason is only counted after this (n=1)
```

依据：`driver/ddi_ctx.c` 的 `RkgCreateVideoContext`。

私有数据不合格的四种各有一行，第五行是单元号不符——期望值取节点表，同一个节点序在不同配置下可能是另一个单元：

```
W ddi: create context on device <设备>: node 1 refused: private data size 12 < 16 (RKG_VID_CTX_PRIV) (n=1)
W ddi: create context on device <设备>: node 1 refused: no private data (RKG_VID_CTX_PRIV, 16 bytes) (n=1)
W ddi: create context on device <设备>: node 1 refused: magic 0x584b4752 != 'VKGR' (n=1)
W ddi: create context on device <设备>: node 1 refused: version 2 != 1 (n=1)
W ddi: create context on device <设备>: node 3 refused: unit 1 != 3 (VEPU580) (n=1)
W ddi: create context on device <设备>: node 2 refused: unit 2 != 3 (VEPU580) (n=1)
```

依据：`driver/ddi_ctx.c` 的 `RkgCreateVideoContext`。单元号换算成名字用 `RkgVidJobUnitName`（1 = `VDPU381`、2 = `VDPU981`、3 = `VEPU580`、4 = `VDPU121`、5 = `RKJPEGD`、6 = `VEPU121`、7 = `RGA3`、8 = `IEP2`，其余回 `?`；文字取共享头的节点名串，单元 6 的这一串不带核号后缀）[参考: driver/video_calc.h:4764]。

节点序为 0、或超出节点序上限（`RKG_VID_NODE_MAX`）时走四个查询接口共用的那一行（只换接口名）：

```
W ddi: create context on device <设备>: node 0 refused: the adapter reports 3 node(s), so only the nodes below that exist; node 1 also needs the video power-on chain to finish (Parameters\VideoEnable). Same reason is only counted after this (n=1)
```

另外三条拒绝各有自己的一行，都只写第一次、之后只计数：

```
W ddi: create context on device <设备>: node 1 refused: private data <指针> (16 bytes) not readable (0xc0000005); the same reason is only counted after this (n=1)
W ddi: create context on device <设备>: node 3 with SystemContext refused: a system context exists only on node 0 (flags 0x30) -> STATUS_INVALID_PARAMETER; the same reason is only counted after this (n=1)
W ddi: create context on device <设备>: node 1 flags 0x10 ask for HW queues -> STATUS_NOT_SUPPORTED: video node reports ContextSchedulingSupported = 0 (software-scheduled only); the same reason is only counted after this (n=1)
E ddi: create context on device <设备>: node 1 refused: process <进程> (hKmdProcess <句柄>) has no VM (vm 0000000000000000) -> STATUS_INSUFFICIENT_RESOURCES; the same reason is only counted after this (n=1)
```

影子页表建不起来时另有一行 `E`，按建上下文失败回报。AV1 的节点建 VSI 的那份，vdec0 与编码节点的建第 2 版的那份（两者共用每进程一份），按单元号选 [参考: driver/video_calc.h:3978]。分配失败时返回 `STATUS_INSUFFICIENT_RESOURCES`；设备或进程对象为空时返回 `STATUS_INVALID_PARAMETER`（调用点已判过进程，这一支是防御）。VSI 的那一行按状态码区分括号里的措辞：分配失败时写明影子表记录、PTA 页或目录页都可能没分配到，对象为空时写明对象为空。

```
E ddi: create context on device <设备>: node 1 refused: the shadow page table of process <进程> (pid <进程号>) could not be created, status 0xc000009a -> STATUS_INSUFFICIENT_RESOURCES (directory page allocation failed); the same reason is only counted after this (n=1)
E ddi: create context on device <设备>: node 2 refused: the VSI shadow page table of process <进程> (pid <进程号>) could not be created, status 0xc000009a -> STATUS_INSUFFICIENT_RESOURCES (allocation of the shadow table record, the PTA page or the directory page failed); the same reason is only counted after this (n=1)
E ddi: create context on device <设备>: node 2 refused: the VSI shadow page table of process <进程> (pid <进程号>) could not be created, status 0xc000000d -> STATUS_INVALID_PARAMETER (the device or process object is null); the same reason is only counted after this (n=1)
```

## 3. 各查询接口的回答

| 接口 | 节点 0 | 视频节点（节点 1 起） |
|---|---|---|
| `GetNodeMetadata` | 现有取值，逐字不变 | 见[设计](design.md)的"视频节点的元数据"：解码节点上报 `VIDEO_DECODE`（名字 `VDPU381`、`VDPU981`、`VDPU121` 或 `RKJPEGD`），编码节点上报 `VIDEO_ENCODE`（名字 `VEPU580` 或 `VEPU121-0`～`VEPU121-3`），`FriendlyName` 经 `driver/video_node_calc.h` 的 `RkgVidNodeFriendlyNameWrite` 由 `RkgVidNodeNameText` 生成；`GpuMmuSupported` 为 `TRUE`、`IoMmuSupported` 为 `FALSE`、三个调度标志位为 0（`driver/ddi_misc.c` 的 `RkgDxgkGetNodeMetadata`） |
| `QueryDependentEngineGroup` | `0x1` | `1 << 节点序`：`0x2`、`0x4`、`0x8`（`driver/ddi_tdr.c` 的 `RkgDxgkQueryDependentEngineGroup`） |
| `QueryEngineStatus` | 现有回答，走 GPU 固件 | 纯函数 `RkgVidEngineStatus`：该单元在运行时 `Responsive` 为 1；`StallMs` 由该节点的作业队列给出，"复位进行中"取同一个引擎的复位标志（`driver/ddi_tdr.c` 的 `RkgDxgkQueryEngineStatus`） |
| `CalibrateGpuClock` | 现有回答 | 返回节点 0 的同一组标定读数（借用节点 0 的 `GPU_TIMESTAMP` 计数器，频率同为 `Dev->GpuCntFrq`；`driver/ddi_misc.c` 的 `RkgDxgkCalibrateGpuClock`） |
| `NODEPERFDATA`（查询类型 24） | 回答：`Frequency` 当前档、`MaxFrequency` 上限档 | 回答同一组值（视频与 GPU 共用 GPLL）[参考: driver/qai.c:1048] |

编码节点的队列是引擎 2 的那一条：有作业在执行时 `StallMs` 是队首作业已执行的毫秒数，队列空闲时为 0 [参考: driver/video_calc.h:4130]。

编码节点上与解码节点同一套受理：写表副本按单元 3 的长度与条目上限取（16408 字节、2048 条），校验通过后进引擎 2 的队列；没有引擎的节点序（节点 0 与节点数及以上）才返回 `STATUS_INVALID_PARAMETER`，不登记完成 [参考: driver/vdec.c:2406]：

```
W vdec: submit <栅栏号> on video context <上下文>: node <节点序> has no video engine (engine 3, queues 3) -> STATUS_INVALID_PARAMETER
```

这一行只作防御：建上下文已经拒绝没有引擎的节点，提交到不了这里。

节点表里有单元的节点（vdec0、AV1 与编码核 0）都进视频的抢占路径（`driver/ddi_submit.c` 的 `RkgDxgkPreemptCommand` 转 `driver/vid_mcore.c` 的 `RkgVidPreempt`），按节点表取引擎；只有节点 0 走 3D 的抢占路径。

节点序不在报出的节点里时这四个接口与建上下文都返回 `STATUS_INVALID_PARAMETER` 并计数：节点 0 恒存在；视频节点在节点数为 2 及以上时存在，具体有哪几个由节点表给出（判定是纯函数 `RkgVidNodeExists`，视频不可用或某个单元不可用时对应的节点也在拒绝之列，一笔视频寄存器都不读）[参考: driver/video_calc.h:4112]。第一次写对象（设备）、字段（接口名）与取值（节点序）：

```
W ddi: QueryEngineStatus on device <设备>: node 1 refused: the adapter reports 1 node(s), so only the nodes below that exist; node 1 also needs the video power-on chain to finish (Parameters\VideoEnable). Same reason is only counted after this (n=1)
W ddi: QueryEngineStatus on device <设备>: node 2 refused: the adapter reports 2 node(s), so node 2 does not exist; node 1 needs the video power-on chain, node 2 needs the AV1 chain or the encoder chain (Parameters\VideoEnable, VideoAv1, VideoEnc; Av1Enable=0, Av1State=0, EncEnable=0, EncState=0). Same reason is only counted after this (n=1)
```

`CalibrateGpuClock` 在已报告的视频节点（`EngineOrdinal` 为 0）上与节点 0 共用同一读取路径；仅当传入非 0 `EngineOrdinal` 时返回 `STATUS_INVALID_PARAMETER`，首次出现时输出一行原因日志，此后仅计数：

```
W ddi: CalibrateGpuClock on device <设备>: node 1 engine 1 refused: each node reports only engine 0 (non-LDA adapter, 3 node(s)) -> 0xc000000d (STATUS_INVALID_PARAMETER); the same reason is only counted after this (n=1)
```

编码节点的单引擎复位走引擎 2 的复位体：清编码队列、按失败上报被中止的作业、`RkgVidVencReset`、清"等复位"、推队列，与超时、错误位、页错误三条路径同一个复位体；返回成功并写一行 `W`（`driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`（`RkgErResetVideoNode`））。

```
W tdr: ResetEngine node 3 (video encode, VEPU580): last aborted fence <栅栏号>, <已中止数> job(s) aborted so far, <复位次数> video engine reset(s)
```

## 4. 计数器

都在 `GPU_VIDEO` 里，用 `Interlocked` 累加。每个计数器只在第一次写原因行，之后只加计数。

| 计数器 | 含义 |
|---|---|
| `NodeCount` | 报告给系统的节点数（1～4）；0 表示尚未计算。只写一次 [参考: driver/video.h:348] |
| `NodeTable` | 节点序 → 引擎号、单元号、引擎类型与名字。`NodeCount` 写好之后只读 [参考: driver/video.h:347] |
| `VidCtxCount` | 当前打开的视频上下文数（建加 1，销毁减 1，各节点合计） |
| `NodeRefused` | 节点序不在报出的节点里的调用次数（建上下文、四个查询接口与 `NODEPERFDATA` 共用） |
| `CtxRefused[]` | 视频上下文私有数据按原因的拒绝次数，下标是 `RKG_VID_CTX_R_*`：长度、指针、magic、版本、单元号 |
| `CtxUnreadable` | 视频上下文私有数据读不出来的次数（访问异常） |
| `CtxNoVm` | 进程没有 VM、建不了视频上下文的次数 |
| `CtxSysNode` | 系统上下文带非 0 节点序的次数 |
| `CtxHwQueue` | 视频上下文带 `HwQueueSupported` 的拒绝次数（视频节点只走软件调度） |
| `ClockRefused` | `CalibrateGpuClock` 传入非 0 引擎序的拒绝次数 |
| `ShadFail` | 建视频上下文时影子页表建立失败的次数（第 2 版与 VSI 两份共用一个计数） |

## 5. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 启动设备建节点表时（`start device: OK` 之前，每次启动设备一次） | `I` | `vdec: nodes 3 (node 1 VDPU381, node 2 VDPU981, node 3 VEPU580)`：节点清单按节点表生成，报 2、3 个节点时的文字与并入编码之前逐字相同 [参考: driver/qai.c:221] |
| 同上，节点数一行之后 | `I` | 每个视频节点一行：`vdec: node 3 = VEPU580 (engine 2, unit 3)`，给出节点序、名字、引擎号与单元号 [参考: driver/qai.c:223] |
| 同上，紧接两引擎节点的那一行之后 | `I` | 节点的引擎集合：`vdec: node 1 engine set 0x9: engine 0 (primary, unit 1), engine 3 (second, unit 1)`。`0x` 之后是节点表 `RKG_VID_NODE.Set` 的十六进制（bit = 引擎号）；主引擎写节点表项的引擎号与单元号，第二引擎（vdec1 是引擎 3，编码核 1 是引擎 4）的单元号取 `RkgVidJobUnitOfEngine`，与主引擎相同（两核是同一 IP，提交私有数据写同一个单元号）。只在集合有两个引擎时写；单引擎节点不写这一行，上一行的文字不变（`driver/qai.c` 的 `RkgVidNodesSet`） |
| 报 1 个节点 | `I` | `vdec: nodes 1 (video not available): unit not running (VideoEnable=.., HwSch=.., compute-only=..)` |
| vdec0 没有起来而编码节点报出 | `W` | `vdec: VDPU381 not reported: the video power-on chain did not finish (Parameters\VideoEnable -> VideoEnable=.., State=..); the encoder node is reported without it` [参考: driver/qai.c:176] |
| AV1 未上电 | `I` 或 `W` | 开关为 0 时 `vdec: node 2 not reported: Parameters\VideoAv1 is off (Av1Enable=0, Av1State=.., Av1Running=0), the AV1 power-on chain did not run`；要求上电而没起来时 `W` 并写明上电链没有完成。编码节点也在表里时点名单元（`vdec: VDPU981 not reported: ...`），不写节点序——那时节点 2 可能是编码核 [参考: driver/qai.c:186] |
| 编码节点要求上电而没有起来 | `W` | `vdec: VEPU580 not reported: the encoder power-on chain did not finish (Parameters\VideoEnc -> EncEnable=.., EncState=.., EncRunning=0)`；`VideoEnc` 为 0 时不写 [参考: driver/qai.c:205] |
| 第二引擎在运行而主引擎的节点不存在 | `W` | `vdec: vdec1 is enabled but node 1 does not exist (VideoEnable=.., State=..): the second decode core takes no jobs and is not reported`；编码核 1 是 `vdec: venc1 is enabled but the encoder node does not exist (VideoEnc=.., EncState=..): the second encode core takes no jobs and is not reported`。第二引擎不进任何引擎集合、不收作业；只计算变体时不写 |
| 第二引擎的开关要求上电而单元标为失效 | `W` | `vdec: vdec1 not joined to node 1: the unit is marked broken since its last power-on failure (Parameters\VideoDec1 -> Dec1Enable=.., Dec1State=..)`；编码核 1 是 `vdec: venc1 not joined to the encoder node: the unit is marked broken since its last power-on failure (Parameters\VideoEnc1 -> Enc1Enable=.., Enc1State=..)`。节点只有主引擎一个引擎，没有引擎集合一行 |
| 只计算变体，没有视频节点 | `I` | `vdec: node 1 not reported: compute-only variant (RKG_MCDM), it has no 3D or present DDI either` |
| 系统查询 `GetNodeMetadata` | `I` | `ddi: GetNodeMetadata node <节点序> adapter <适配器序> -> 0x00000000 (engine type <类型>, name "<名字>", sched <CtxSch>/<RingRel>/<MaxInFl>)`：输出节点序、物理适配器序、返回码、引擎类型、由 `FriendlyName` 读回的节点名字与三个调度标志位；节点 0 输出 `GPU CSF`（软件调度为 `sched 0/0/0`，硬件调度生效时为 `sched 1/1/0`），视频节点输出与 `vdec: nodes` 一行相同的名字且恒为 `sched 0/0/0`（`driver/ddi.c` 的 `RkgLogGetNodeMetadata`） |
| 建视频上下文 | `I` | 上下文指针、设备、节点序、运行时句柄、标志、亲和、进程指针与进程号、影子页表、`ContextInfo` 的三项与当前打开数 |
| 销毁视频上下文 | `I` | 上下文指针、设备、节点序、进程指针、影子页表，以及是否还剩视频上下文（影子页表只随进程释放） |
| 视频节点的 `QueryEngineStatus` | `I` | 节点序、引擎序、`Responsive`、`StallMs`，以及"视频没有固件、不 ping"一句；解码节点写"video decode"并标出名字（`VDPU981`），编码节点写"video encode, node <n> VEPU580"（`driver/ddi_tdr.c` 的 `RkgDxgkQueryEngineStatus`） |
| 进程没有 VM、建不了视频上下文 | `E` | 设备、节点序、进程指针、进程句柄、VM、返回码，只写第一次 |
| `NODEPERFDATA` 被拒 | `W` | 设备、节点号、节点数、输入指针与长度，只写第一次 |
| `CalibrateGpuClock` 传入非 0 引擎序或越界入参被拒 | `W` | 设备、节点序、引擎序、返回码，仅首次输出 |

## 6. 适配器能力

`DRIVERCAPS` 里与本模块相关的两项：

| 字段 | 取值 | 说明 |
|---|---|---|
| `GpuEngineTopology.NbAsymetricProcessingNodes` | 1、2、3 或 4 | 启动设备末尾定，之后不变 [参考: driver/qai.c:278] |
| `PHYSICALADAPTERCAPS.NumExecutionNodes` | 与上一行相同 | 与上一行同一个来源。系统按这一处逐节点调用 `GetNodeMetadata` [参考: driver/qai.c:929] |
| `PagingNodeIndex`、`VPRPagingNode`、`VirtualCopyNodeIndex` | 0 | 仍指节点 0 |
| `SchedulingCaps.MultiEngineAware` | 1 | 恒 1：系统按节点分别调度，与节点数无关 |
| `SupportPerEngineTDR` | `TRUE` | 恒 `TRUE`：视频节点的单引擎复位依赖这一位 |

`WDDMDEVICECAPS` 与节点数无关，在启动设备之前就回答，取值不变。开关 `VideoEnc` 为 0（缺省）时节点数是 1、2 或 3，与并入编码之前相同。
