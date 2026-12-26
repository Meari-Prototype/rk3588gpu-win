# 节点与上下文的设计

本文件写节点表怎样建、每个节点的元数据取什么值、建上下文时怎样分流到视频上下文、依赖引擎组与按节点的查询怎样回答，以及这些选择的理由。

## 概述

视频单元不是独立的适配器，而是 GPU 适配器上的第二到第十二个节点。节点 0 是 3D（`DXGK_ENGINE_TYPE_3D`，名字 `GPU CSF`）。节点 1 起是在运行的视频单元：vdec0（`VDPU381`）、AV1（`VDPU981`）、编码核 0（`VEPU580`）、VDPU121、rkjpegd、VEPU121 的四个编码核（`VEPU121-0`～`VEPU121-3`）、二维加速 RGA3（`RGA3`）与去隔行单元 IEP2（`IEP2`），按这个固定次序把在运行的单元编成连续的节点序，跳过的单元不占号（节点序的判定在 `driver/video_node_calc.h` 的 `RkgVidNodeLayoutEng`）。因此编码节点可能是节点 1、节点 2 或节点 3，VDPU121 的节点序在编码节点之后、rkjpegd 的节点序在 VDPU121 之后，四个 VEPU121 节点接在 rkjpegd 节点之后，RGA3 节点接在四个 VEPU121 节点之后，IEP2 节点接在 RGA3 节点之后。每个视频节点对系统都只报 `EngineOrdinal` 0 一个引擎。

第二引擎（vdec1、编码核 1，以及 RGA3 的核 1）不产生自己的节点：节点由主引擎产生（只为主引擎编号），一个节点的引擎集合是主引擎与以它为主引擎、建表时在运行的引擎，见[两核调度的设计](../multicore/design.md)的"引擎集合"。第二引擎有自己的引擎描述与作业队列，但节点表里没有它的节点项，对系统的节点元数据、节点序与节点数都不变。RGA3 的核 1 与核 0 对系统合成同一个 `RGA3` 节点：只选核 1（`VideoRgaCores` 为 2）时核 1 仍然上电，但核 0 不在运行就没有这个节点——节点是否存在由主引擎决定，此时核 1 不收作业，写一行 `W` 说明。

视频单元没有命令处理器：系统的 DMA 缓冲内容不进视频单元，作业是一张寄存器写表。因此视频节点的提交都不走 3D 节点的组与硬件队列，由内核直接写寄存器启动，见[作业执行与完成的设计](../jobs/design.md)。

## 节点表与节点数

节点表由纯函数 `RkgVidNodeLayoutEng` 给出，放在 `driver/video_node_calc.h`，主机单测直接包含。输入是按引擎号的"可用"数组（长度 `RKG_VID_ENGINE_SLOTS`，每项是该引擎的单元开关要求上电且未标为失效；调用点照填全部引擎，不区分主引擎与第二引擎）与两项判定：硬件调度是否生效（保留参数位以兼容调用点，混合调度下不再抑制视频节点）、是否只计算变体。输出是一张节点表（节点序 → 主引擎号、单元号、引擎类型、名字与引擎集合）与节点数。节点按主引擎的引擎号次序编号：vdec0、AV1、编码核 0、VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2；在运行的第二引擎不占节点序，只进主引擎那一项的引擎集合。`RkgVidNodeLayout` 是只填 vdec0、AV1 与编码核 0 三项的写法（其余引擎填 0），结果与数组写法相同；`RkgVidNodeCount` 是它的只算数版本。`driver/qai.c` 的 `RkgVidNodesSet` 直接填数组，VDPU121、rkjpegd 与 VEPU121 四核的项各填自己的开关与状态（四核共用开关 `VideoJpege`，核掩码 `VideoJpegeCores` 由 `RkgVidSwitchesRead` 读），vdec1、编码核 1 与 RGA3 两核的项各填自己的开关与状态（两核共用开关 `VideoRga`，核掩码 `VideoRgaCores` 由 `RkgVidSwitchesRead` 读），IEP2 的项填它自己的开关与状态（`VideoIep`），因此报出的节点数是 1～12，第二引擎起没起来都不改变它。

八种"哪个单元在运行"的组合给出下表。编码核 0 的上电链不经过 vdec0 的电源域，因此 vdec0 没有起来时它照样占一个节点；AV1 的上电链挂在 vdec0 之下，vdec0 没有起来时它不上电、也不占号。下表按三个主引擎列；vdec1 在运行时各行不变，只有节点 1 的引擎集合多一位（两个主引擎之间的判定见[两核调度的设计](../multicore/design.md)）。VDPU121 与 rkjpegd 在运行时各另占一个节点，四个 VEPU121 核在运行时各占一个节点，RGA3 核 0 在运行时再占一个（核 1 只进它的引擎集合），IEP2 在运行时再占最后一个，依次接在编码节点之后；前面的单元没有起来时它们前移（vdec0 与 AV1 都不在时 rkjpegd 报节点 1，只有四核时它们报节点 1～4，只有 RGA3 两核加 IEP2 时它们报节点 1、2，只有 IEP2 时它报节点 1），节点数因此最多是 12。

| vdec0 | AV1 | 编码核 0 | 节点数 | 节点 1 | 节点 2 | 节点 3 |
|---|---|---|---|---|---|---|
| 未运行 | 未运行 | 未运行 | 1 | — | — | — |
| 运行 | 未运行 | 未运行 | 2 | `VDPU381` | — | — |
| 未运行 | 运行 | 未运行 | 1 | — | — | — |
| 运行 | 运行 | 未运行 | 3 | `VDPU381` | `VDPU981` | — |
| 未运行 | 未运行 | 运行 | 2 | `VEPU580` | — | — |
| 运行 | 未运行 | 运行 | 3 | `VDPU381` | `VEPU580` | — |
| 未运行 | 运行 | 运行 | 2 | `VEPU580` | — | — |
| 运行 | 运行 | 运行 | 4 | `VDPU381` | `VDPU981` | `VEPU580` |

依据：`driver/video_node_calc.h` 的 `RkgVidNodeLayoutEng`（主引擎依次编节点序、AV1 只在 vdec0 之后计、第二引擎只进集合）。

节点表的每一项是 `RKG_VID_NODE`，五项取值如下。

| 字段 | 内容 | vdec0 | AV1 | 编码核 0 | VDPU121 | rkjpegd |
|---|---|---|---|---|---|---|
| `EngIx` | 主引擎的引擎号（`GPU_VIDEO` 的 `Eng[]` 下标） | 0（`RKG_VID_ENGINE_VDEC0`） | 1（`RKG_VID_ENGINE_AV1`） | 2（`RKG_VID_ENGINE_VENC0`） | 5（`RKG_VID_ENGINE_VDPU121`） | 6（`RKG_VID_ENGINE_JPEGD`） |
| `Unit` | 提交私有数据必须写的单元号 | 1（`RKG_VID_SUB_UNIT_VDPU381`） | 2（`RKG_VID_SUB_UNIT_VDPU981`） | 3（`RKG_VID_SUB_UNIT_VEPU580`） | 4（`RKG_VID_SUB_UNIT_VDPU121`） | 5（`RKG_VID_SUB_UNIT_RKJPEGD`） |
| `Type` | 引擎类型 | 解码（1） | 解码（1） | 编码（2） | 解码（1） | 解码（1） |
| `Name` | 名字 | `VDPU381` | `VDPU981` | `VEPU580` | `VDPU121` | `RKJPEGD` |
| `Set` | 引擎集合（位掩码，bit = 引擎号） | vdec0 在运行时 `0x1`；vdec1 也在运行时 `0x9` | 在运行时 `0x2` | 在运行时 `0x4`；编码核 1 也在运行时 `0x14` | 在运行时 `0x20` | 在运行时 `0x40` |

依据：`driver/video_node_calc.h` 的 `RKG_VID_NODE`、`RKG_VID_NODE_EMPTY` 与 `RkgVidNodeLayoutEng`。空项（节点数之后的节点序）的 `EngIx` 是 `RKG_VID_ENGINE_COUNT`、`Unit` 是 0、`Type` 与 `Name` 是"无"、`Set` 是 0，因此"查表得到没有引擎"与"节点序越界"是同一个答案。

- 何时算：三个单元的上电结果在启动设备末尾才知道。启动设备在 GPU bringup 与视频、编码的上电链（`RkgVidLifeUp`，它在末尾调编码的 `RkgVidVencLifeUp`）之后调 `driver/qai.c` 的 `RkgVidNodesSet`，按纯函数建一次表写进 `GPU_VIDEO` 的 `NodeTable`，再用一次交换写 `NodeCount`；停止设备（`GpuReleaseHwLocked`）把 `NodeCount` 清零，下一次启动设备按当时的开关与上电结果重建。系统在启动设备返回之后才来取 `DRIVERCAPS`（开发板实测 `start device: OK` 一行早于 `type 1 (DRIVERCAPS)` 一行），系统在一次启动设备之内只按这一次的节点表建上下文。
- 读的入口：`DRIVERCAPS`、`PHYSICALADAPTERCAPS`、按节点的性能数据 `RkgQaiNodePerfData`，以及 `DDI_QUERYENGINESTATUS`、`DDI_QUERYDEPENDENTENGINEGROUP`、`DDI_GETNODEMETADATA`、`DDI_CALIBRATEGPUCLOCK` 与建上下文，都经 `RkgVidNodes` 只读节点数、经 `RkgVidNodeTableGet` 读表。`NodeCount` 为 0（启动设备之前、停止设备之后）时 `RkgVidNodes` 回 1、`RkgVidNodeTableGet` 回 NULL（按"只有节点 0"处理）；读表之前先读一次 `NodeCount`（完全的屏障），取得的表一定是写者填好的那一份。
- 一次启动设备之内只读：视频随后在 D3 下电、回到 D0 上电都不改变表与节点数，因此按节点序回答的查询不必加锁，也不会在运行中改变节点序；D0 时视频上电失败由视频节点的建上下文与提交入口按"视频不在运行"拒绝。
- 节点数一行日志（`vdec: nodes N (node 1 ..., node 2 ...)`）、每个视频节点一行与没有起来的单元各自的原因行在 `video_hw.c` 的 `RkgVidNodeTablePublish` 里写（`qai.c` 的 `RkgVidNodesSet` 调它），每次启动设备一次，位于 `start device: OK` 之前。
- 视频的上电链失败、`VideoEnable` 为 0 与视频已下电都表现为"vdec0 未运行"。此时如果编码核在运行，节点 1 就是编码节点，节点数为 2；这是如实报告：编码的上电链走自己的电源域，与 vdec0 无关 [参考: driver/video_hw.c:1330]。
- 硬件调度生效（`HwSch` 为 1 且系统允许）时采用 WDDM 混合调度，视频节点与按需上电照常生效：节点 0 在 `GetNodeMetadata` 中声明硬件调度（`ContextSchedulingSupported` = 1、`RingBufferFenceRelease` = 1、`MaxInFlightHwQueueBuffers` = 0），3D / 分页走硬件队列；所有视频节点（节点 1 起）在 `GetNodeMetadata` 中三个调度标志位恒报 0，继续走驱动软件调度（`CreateContext` 不带 `HwQueueSupported`、`SubmitCommandVirtual`、`PreemptCommand`、`ResetEngine`）。运行时电源组件表与按需上电（启动设备时各视频单元均不上电、首个视频上下文或首笔视频作业触发 F1 → F0、空闲回 F1）在 `HwSch` = 1 下与软件调度路径一致。原因：WDK 的 `DXGK_NODEMETADATA_FLAGS.ContextSchedulingSupported` 是按节点声明的 `[SDK: shared/d3dkmdt.h:1969-2000]`，系统按节点判定是否允许硬件队列，并未禁止同一适配器内节点 0 硬件调度与视频节点软件调度并存；此前的互斥仅是本驱动早期的保守选择。
- `RkgCreateVideoContext` 另设入口护栏：若视频节点收到带 `Flags.HwQueueSupported` 的建上下文请求，返回 `STATUS_NOT_SUPPORTED` 并计数（`Dev->Vid->CtxHwQueue`），只记第一次 `W` 行；硬件队列族 DDI（`CreateHwContext`、`CreateHwQueue`、`ResetHwEngine`、`ResumeHwEngine`、`SetSchedulingLogBuffer`）只服务节点 0，其余节点按参数无效或不支持拒绝。
- 只计算变体报告 1，并写一行 `I` 级日志说明原因：该变体不提供呈现与 3D 的 DDI，视频节点同样不报告。

节点数写入 `GPU_VIDEO` 的 `NodeCount` 字段，`driver/qai.c` 的 `RkgQaiDriverCaps` 从该字段取值填 `GpuEngineTopology.NbAsymetricProcessingNodes` [参考: driver/qai.c:278]。`SchedulingCaps.MultiEngineAware` 与 `SupportPerEngineTDR` 恒为 1，与节点数无关。

同一份节点数还要写进 `PHYSICALADAPTERCAPS` 的 `NumExecutionNodes`。`driver/qai.c` 的 `RkgQaiPhysicalAdapterCaps` 也调用 `RkgVidNodes`，不另算一次 [参考: driver/qai.c:929]。系统按物理适配器能力逐节点调用 `GetNodeMetadata`：开发板实测这一处报 1 时，日志里只有 `GetNodeMetadata node 0`（engine type 1），没有节点 1。

### 兼容性：编码开关为 0 时与并入编码之前相同

`VideoEnc` 为 0（缺省）时编码核不上电，编码单元的 `Running` 为 0，节点表里没有编码节点：节点序、引擎号、单元号与元数据与并入编码之前逐值相同——视频与 AV1 可用时报 3 个节点，只有视频时报 2 个，视频不可用时报 1 个。节点数一行与各条原因行的文字也与并入编码之前逐字相同：节点清单按节点表生成，报 2、3 个节点时拼出的就是 `node 1 VDPU381` 与 `node 2 VDPU981` [参考: driver/qai.c:221]。`VideoEnc` 为 0 而编码的上电链没有执行时，不写编码节点的原因行（开关为 0 是正常配置）；要求上电而没有起来时写一行 `W`。

## 引擎号、节点上限与节点表的扩法

引擎号与节点名都按单元的次序连续取值，常量在 `driver/video_node_calc.h`：

| 单元 | 引擎号 | 节点名常量 | 名字（`FriendlyName` 与日志） | 单元号 | 引擎类型 | 主引擎 |
|---|---|---|---|---|---|---|
| vdec0 | `RKG_VID_ENGINE_VDEC0`（0） | `RKG_VID_NODE_NAME_VDPU381`（1） | `VDPU381` | 1 | 解码 | 它自己 |
| AV1 | `RKG_VID_ENGINE_AV1`（1） | `RKG_VID_NODE_NAME_VDPU981`（2） | `VDPU981` | 2 | 解码 | 它自己 |
| 编码核 0 | `RKG_VID_ENGINE_VENC0`（2） | `RKG_VID_NODE_NAME_VEPU580`（3） | `VEPU580` | 3 | 编码 | 它自己 |
| vdec1 | `RKG_VID_ENGINE_VDEC1`（3） | —（不是节点） | `vdec1`（序列日志的单元名） | 1 | 解码 | vdec0 |
| 编码核 1 | `RKG_VID_ENGINE_VENC1`（4） | —（不是节点） | `venc1`（序列日志的单元名） | 3 | 编码 | 编码核 0 |
| VDPU121 | `RKG_VID_ENGINE_VDPU121`（5） | `RKG_VID_NODE_NAME_VDPU121`（4） | `VDPU121` | 4 | 解码 | 它自己 |
| rkjpegd | `RKG_VID_ENGINE_JPEGD`（6） | `RKG_VID_NODE_NAME_RKJPEGD`（5） | `RKJPEGD` | 5 | 解码 | 它自己 |
| VEPU121 核 0 | `RKG_VID_ENGINE_JPEGE0`（7） | `RKG_VID_NODE_NAME_VEPU121_0`（6） | `VEPU121-0` | 6 | 编码 | 它自己 |
| VEPU121 核 1 | `RKG_VID_ENGINE_JPEGE1`（8） | `RKG_VID_NODE_NAME_VEPU121_1`（7） | `VEPU121-1` | 6 | 编码 | 它自己 |
| VEPU121 核 2 | `RKG_VID_ENGINE_JPEGE2`（9） | `RKG_VID_NODE_NAME_VEPU121_2`（8） | `VEPU121-2` | 6 | 编码 | 它自己 |
| VEPU121 核 3 | `RKG_VID_ENGINE_JPEGE3`（10） | `RKG_VID_NODE_NAME_VEPU121_3`（9） | `VEPU121-3` | 6 | 编码 | 它自己 |
| RGA3 核 0 | `RKG_VID_ENGINE_RGA3_0`（11） | `RKG_VID_NODE_NAME_RGA3`（10） | `RGA3` | 7 | 视频处理 | 它自己 |
| RGA3 核 1 | `RKG_VID_ENGINE_RGA3_1`（12） | —（不是节点） | `rga1`（序列日志的核名） | 7 | 视频处理 | RGA3 核 0 |
| IEP2 | `RKG_VID_ENGINE_IEP2`（13） | `RKG_VID_NODE_NAME_IEP2`（11） | `IEP2` | 8 | 视频处理 | 它自己 |

主引擎的归属在主引擎表 `RkgVidMcoreMaster`（下标是引擎号，取法 `RkgVidMcoreMasterOf`）；第二引擎的引擎号取加描述时的 `RKG_VID_ENGINE_COUNT`，预留常量顺延到新的计数之后。

- 节点名字映射仅有一处：`driver/video_node_calc.h` 的 `RkgVidNodeNameText` 将名字编号映射为共享头 `driver/rk3588gpu_wddm.h` 的窄字符串 `RKG_VID_NODE_NAME_STR_*`，节点 0 使用 `RKG_VID_NODE_3D_NAME_STR`（`GPU CSF`）。启动日志、运行时电源组件名（`driver/video_rtpm_calc.h` 的 `RkgVidRtpmCompText`）与 `GetNodeMetadata` 日志共用该窄字符串；`driver/ddi_misc.c` 的 `RkgDxgkGetNodeMetadata` 经 `RkgVidNodeFriendlyNameWrite` 由同一窄字符串逐字节生成宽字符写入 `FriendlyName`。用户态驱动按同一份名字串在节点元数据中匹配节点，因此节点序随开关变化时用户态不受影响。
- `RKG_VID_ENGINE_COUNT` 是有引擎描述（描述对象在各单元文件，`driver/vdec.c` 的指针表 `vidEngDesc` 按引擎号排）的引擎数，现在是 14（vdec0、AV1、编码核 0、vdec1、编码核 1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核与 IEP2）：`GPU_VIDEO` 的 `Eng[]` 按它定长，按引擎号遍历的代码只走到它。引擎数之内的每个引擎号都要有描述。
- 主引擎数 `RKG_VID_ENGINE_MASTER_COUNT` 是有引擎描述、且自己是自己主引擎的引擎数，现在是 11（vdec0、AV1、编码核 0、VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2）。第二引擎不产生自己的节点，因此它不跟随 `RKG_VID_ENGINE_COUNT`：加 vdec1、编码核 1 与 RGA3 核 1 的描述时引擎数加 1、主引擎数不变；加 VDPU121、rkjpegd、VEPU121 四核、RGA3 核 0 与 IEP2 的描述时各加 1。
- `RKG_VID_ENGINE_SLOTS`（14）是引擎号的上界。"已上电"数组与节点表（`RKG_VID_NODE_TABLE` 的 `Node[]`，长 `RKG_VID_ENGINE_SLOTS + 1`）按它定长；主引擎表与 `RkgVidNodeLayoutEng` 的按引擎号节点项也按它定长。已定下的引擎号已占满它，再加引擎时它与 `RKG_VID_ENGINE_COUNT` 一起加 1。
- 三个上限跟随主引擎数：节点序上限 `RKG_VID_NODE_MAX` 等于 `RKG_VID_ENGINE_MASTER_COUNT`（11）；有中断上报器的节点数 `RKG_REPORT_NODES`（`driver/rk3588gpu.h`）是 `1 + RKG_VID_ENGINE_MASTER_COUNT`（12）；可抢占的视频节点上限 `RKG_PREEMPT_VIDEO_NODE_MAX`（`driver/wddmif.h`）也等于主引擎数（11）。`wddmif.h` 不包含 `video_calc.h`，因此后者写字面量，`driver/ddi.c` 的编译期断言要求它与主引擎数相等。三者都是上限与数组长度，不是报出的节点数：报出的节点数是节点表的 `Count`，按哪些单元在运行计算得出。主引擎数加 1 时上限随之加 1，单元没有起来时报出的节点数不变；加第二引擎的描述不改这些上限。硬件队列的窗口表 `RKG_HWQ_WIN_NODES`（`driver/hwq_calc.h`）与 `RKG_REPORT_NODES` 同值，随主引擎数同改。
- 系统的节点上限是 `DXGK_MAX_ASYMETRICAL_PROCESSING_NODES`（64）[SDK: shared/d3dkmddi.h:2318]。`driver/ddi.c` 的编译期断言要求 `1 + RKG_VID_ENGINE_SLOTS` 不超过它。
- 复位动作清单 `RkgVidRstActionsEng` 按 `RKG_VID_ENGINE_COUNT` 判越界：引擎数之内的引擎（现在含 vdec1、编码核 1、VDPU121、rkjpegd、VEPU121 四核与 RGA3 两核）走整张清单。
- 按子单元号的纯函数已经认识单元 4、5、6、7：提交私有数据长度 `RkgVidSubPrivSize` 对单元 4、5 与 7 是 3088 字节（`RKG_VID_SUB_PRIV_SIZE`，单元 7 的一张写表恰 48 条）、对单元 6 是 16408，条目上限 `RkgVidSubMaxEntries` 是 384，日志单元名 `RkgVidJobUnitName` 为 `VDPU121`、`RKJPEGD`、`VEPU121`、`RGA3`；建上下文时 `RkgVidNodeShadowSet` 给它们第 2 版的影子页表（与 vdec0、编码核 0 共用每进程一份）。

### 加一个引擎要改的常量

按引擎号的次序加描述：引擎数之内的每个引擎号都要有描述。第二引擎与主引擎改的常量不同：

加一个主引擎的引擎描述（VDPU121、rkjpegd、VEPU121 四核与 RGA3 核 0 已加）：

1. `driver/vid_ids.h`：`RKG_VID_ENGINE_COUNT` 与 `RKG_VID_ENGINE_MASTER_COUNT` 各加 1。`RKG_VID_NODE_MAX`、`RKG_VID_NODE_COUNT_MAX` 与 `driver/rk3588gpu.h` 的 `RKG_REPORT_NODES` 是表达式，随之变化。
2. `driver/wddmif.h`：`RKG_PREEMPT_VIDEO_NODE_MAX` 的字面量加 1（`driver/ddi.c` 的编译期断言在漏改时报错）。`driver/hwq_calc.h`：`RKG_HWQ_WIN_NODES` 的字面量也加 1（`driver/hwq.c` 的 `C_ASSERT` 要求它与 `RKG_REPORT_NODES` 相等）。
3. 该单元的文件加该引擎的描述对象 `RkgVidEngDesc<名>`（`driver/video_eng.h` 声明）；`driver/vdec.c` 的指针表 `vidEngDesc` 加一项（数组按 `RKG_VID_ENGINE_COUNT` 定长）。
4. `driver/video_hw.c` 的 `RkgVidNodeTableBuild`（填"已上电"数组）与 `RkgVidNodeTablePublish`（原因行）：给"已上电"数组的这个引擎号填该单元的 `Running`，并为它加一条没有报告时的原因行。
5. 新的引擎号（非预留号）还须在共享头 `driver/rk3588gpu_wddm.h` 增加节点名串，在 `driver/vid_ids.h` 增加 `RKG_VID_ENGINE_*`、将 `RKG_VID_ENGINE_SLOTS` 加 1，在 `driver/video_node_calc.h` 增加 `RKG_VID_NODE_NAME_*`、补引擎号一节的静态断言，并在 `RkgVidNodeLayoutEng` 的按引擎号节点项、`RkgVidNodeNameText` 与 `RkgVidJobUnitName` 各增加一项；`FriendlyName` 自动由 `RkgVidNodeNameText` 派生，无需修改 `driver/ddi.c`。

加一个第二引擎的引擎描述（如 vdec1、编码核 1 与 RGA3 核 1）：

1. `driver/vid_ids.h`：`RKG_VID_ENGINE_COUNT` 加 1；预留的引擎号常量顺延到新的计数之后。`driver/video_rst_calc.h`：主引擎表 `RkgVidMcoreMaster` 加一项（指向它的主引擎）；`RkgVidNodeLayoutEng` 的按引擎号节点项加占位的一项（节点表不会引用它）。主引擎数与三个上限都不变。
2. 该单元的文件加该引擎的描述对象（作业描述与切换表复用主引擎的，窗口、组表与电源单元用第二引擎自己的），`driver/vdec.c` 的指针表 `vidEngDesc` 加一项。
3. `driver/video_hw.c` 的 `RkgVidNodeTableBuild`（填"已上电"数组）与 `RkgVidNodeTablePublish`（原因行）：给"已上电"数组的这个引擎号填该单元的 `Running`（它起没起来只进主引擎节点的引擎集合），并为"节点不存在"与"上电链没有完成"两种情况各加一行原因。

## 视频节点的元数据

`driver/ddi_misc.c` 的 `RkgDxgkGetNodeMetadata` 对节点表里的视频节点填下表：类型与名字取该节点的 `Type` 与 `Name`，其余字段对视频节点相同。节点序为 0 时保持现有的取值逐字不变。节点序与适配器序都取自第二个入参的两个 16 位字，与现有写法相同。

| 字段 | 节点 0 | 解码节点（`VDPU381`、`VDPU981`、`VDPU121`、`RKJPEGD`） | 编码节点（`VEPU580`、`VEPU121-0`～`VEPU121-3`） | 视频处理节点（`RGA3`） |
|---|---|---|---|---|
| `EngineType` | `DXGK_ENGINE_TYPE_3D`（只计算变体为 `OTHER`） | `DXGK_ENGINE_TYPE_VIDEO_DECODE` | `DXGK_ENGINE_TYPE_VIDEO_ENCODE` | `DXGK_ENGINE_TYPE_VIDEO_PROCESSING` |
| `FriendlyName` | `GPU CSF` | `VDPU381`、`VDPU981`、`VDPU121` 或 `RKJPEGD` | `VEPU580` 或 `VEPU121-<n>` | `RGA3` |
| `GpuMmuSupported` | `TRUE` | `TRUE` | `TRUE` | `TRUE` |
| `IoMmuSupported` | `FALSE` | `FALSE` | `FALSE` | `FALSE` |
| `Flags.ContextSchedulingSupported` | 按硬件调度的纯函数 | 0 | 0 | 0 |
| `Flags.RingBufferFenceRelease` | 同上 | 0 | 0 | 0 |
| `Flags.MaxInFlightHwQueueBuffers` | 同上 | 0 | 0 | 0 |

依据：`driver/ddi_misc.c` 的 `RkgDxgkGetNodeMetadata`、[参考: driver/video_calc.h:4000]。

- 编码节点报 `DXGK_ENGINE_TYPE_VIDEO_ENCODE`：系统按类型把节点归到视频编码接口，编码的提交与结果只在这个节点上发生 [参考: driver/video_calc.h:3763]。
- `GpuMmuSupported` 报告 `TRUE`：视频单元访问的就是进程的 GPU 虚拟地址，地址翻译由瑞芯微 IOMMU（vdec0 与编码核）与 VSI IOMMU（AV1）按本驱动写的影子页表完成，见[影子页表的设计](../../iommu/shadow-tables/design.md)。这一位表示该节点的作业提交里的地址是 GPU 虚拟地址，视频节点都符合。
- `IoMmuSupported` 报告 `FALSE`：这一位表示该节点使用系统提供的 IOMMU 域（`IoMmuSecureMode` 一类的系统翻译），本驱动的翻译由自己写页表完成，与节点 0 相同。
- 三个调度标志位报告 0：视频节点没有硬件队列，没有环形缓冲的栅栏释放，也没有未完成的缓冲。若报告非 0，系统会尝试为该节点建硬件队列。
- 节点序不少于节点数或适配器序非 0 时返回 `STATUS_INVALID_PARAMETER`，与现有写法相同。

## 建上下文的分流

`RkgDxgkCreateContext`（`driver/ddi_ctx.c`）现有的顺序是：拒绝内核态测试标志、系统上下文分支、普通上下文与空上下文。节点序不为 0 时一律进视频上下文的分支，由 `RkgCreateVideoContext` 按节点表判定。

| 顺序 | 判定 | 结果 |
|---|---|---|
| 1 | `Flags.SystemContext` 非 0 且节点序非 0 | `STATUS_INVALID_PARAMETER`，保持现有写法（系统上下文只认节点 0） |
| 2 | 节点序为 0 | 现有分支，逐字不变 |
| 3 | 节点表里这个节点序的单元号为 0（没有视频节点） | `STATUS_INVALID_PARAMETER`，写一行拒绝原因：节点 1 是 vdec0 没有起来，节点 2 是 AV1（或编码核）没有起来，节点 3 及以上是节点数不够 |
| 4 | 视频节点收到 `Flags.HwQueueSupported` 非 0 | `STATUS_NOT_SUPPORTED`，计数 `CtxHwQueue` 并首次写 `W` 行（视频节点只走软件调度） |
| 5 | 单元号不为 0 且 `HwQueueSupported` 为 0 | 视频上下文：`RkgCreateVideoContext` |

视频上下文的私有数据按[视频提交格式](../submit-format/design.md)校验：长度、指针、magic、版本、单元号，按这个顺序判，第一项不合格就停 [参考: driver/video_calc.h:4051]。单元号必须等于节点表给这个节点序的单元号：编码节点收 3，vdec0 收 1，AV1 收 2；同一个节点序在不同配置下可能是另一个单元（AV1 没有起来时节点 2 就是编码核），因此照着节点序写错单元号的用户态无法创建别的节点的上下文。任一项不合格时返回 `STATUS_INVALID_PARAMETER` 并写原因，方式照现有的"拒绝要写原因"做法：第一次写对象、字段与取值，之后只计数。长度排在最前面，因此长度不足时驱动不读调用者给的缓冲。

视频上下文的对象沿用 `RKG_CONTEXT`，新增三个字段：

| 字段 | 内容 |
|---|---|
| `Video` | 1 表示视频上下文。现有分支据此跳过组的建立与提交的 3D 路径 |
| `VidShadow` | 建上下文时该进程影子页表的副本：AV1 记 VSI 的那份，vdec0 与编码节点记第 2 版的那份；只在进程销毁时由 `RkgDxgkDestroyProcess` 释放，视频上下文的销毁不释放也不清它 |
| `VidFence` | 最近一次已上报完成的提交栅栏号（只在视频队列的锁内读写） |

- 视频上下文不建组：视频单元没有命令处理器，也没有硬件队列，组只用于 3D 的调度。
- 视频上下文仍挂 `Dev->CtxList`，销毁时照现有的顺序摘链（四种上下文共用的 `RkgContextDestroy`，组为空时不拆组；编码上下文的结果环在这里随上下文释放）。
- `DmaBufferPrivateDataSize` 填该单元的视频提交私有数据大小（解码节点 `sizeof(RKG_VID_SUB_PRIV)` 3088 字节，编码节点 `sizeof(RKG_VID_SUB_ENC_PRIV)` 16408 字节），不是 `sizeof(RKG_SUB_PRIV)`。系统按这个值切分每次提交的私有数据，填错这个值会使写表被截断。
- `DmaBufferSize` 填 64 KiB，与普通上下文相同：视频提交不读 DMA 缓冲的内容，这个值只影响系统对命令长度的上限。

### 影子页表的建立

进程的第一个视频上下文建立时建该进程的影子页表。选哪一份由单元号决定：AV1 调 `RkgVidShadCreateVsi`（VSI 格式），vdec0 与编码节点调 `RkgVidShadCreate`（第 2 版格式）——编码核也是第 2 版的 IOMMU，与 vdec0 共用每进程那一份 [参考: driver/video_calc.h:3978]；按单元号选这两次调用的是 `driver/ddi_ctx.c` 的 `RkgCreateVideoContext`。`PASSIVE`、持 `CtlLock`，判重由这两个函数自己做（已建过的那一份直接返回成功），调用点不自己判重。分配失败（影子表记录、PTA 页或目录页都可能没分配到）时它们直接回 `STATUS_INSUFFICIENT_RESOURCES`，设备或进程对象为空时回 `STATUS_INVALID_PARAMETER`，两种情况都不写日志，原因行由调用点写——进程指针、进程号与返回码，同一原因只写第一次、之后只计数，并按建上下文失败回报给系统。

视频上下文的销毁路径一律不释放影子页表、不改 `RKG_PROCESS` 的影子字段：同一进程的其它视频上下文（同一节点或另一个节点）可能还在用同一张目录，两份影子只在进程销毁时释放（`ddi_misc.c` 的 `RkgDxgkDestroyProcess`，前半在 `paging.c` 的 `RkgPgDestroyBegin`；持 `PagingLock`），与[影子页表的设计](../../iommu/shadow-tables/design.md)一致。

## 依赖引擎组

`RkgDxgkQueryDependentEngineGroup`（`driver/ddi_tdr.c`）按节点表回答：节点 0 为 `0x1`，视频节点为 `1 << 节点序` [参考: driver/video_calc.h:4099]。空项与越界的节点序回 `0x1`，与节点 0 同组。

| 节点序 | `DependentNodeOrdinalMask` | 理由 |
|---|---|---|
| 0 | `0x1` | 3D 节点自成一组，与视频互不影响 |
| 1 | `0x2` | 节点 1 的复位不牵动 3D 与后面的视频节点 |
| 2 | `0x4` | 节点 2 的复位不牵动 3D 与别的视频节点 |
| 3 | `0x8` | 编码节点（三个单元都在运行时）同样自成一组 |

这一组掩码与超时的处理一致：作业超时只复位出事的那个视频引擎，3D 与别的视频节点的作业和状态不变，见[超时与单引擎复位的设计](../engine-reset/design.md)。单引擎复位入口也按节点表里的单元号分流：单元 1 走 vdec0 的复位入口，单元 2 走 AV1 的，单元 3 走编码核的（引擎 2 的复位体，与超时、错误位、页错误三条路径同一个），三者都返回成功（`driver/ddi.c` 的 `RkgDxgkResetEngine`（`RkgErResetVideoNode`））。

## 引擎状态

`RkgDxgkQueryEngineStatus`（`driver/ddi_tdr.c`）对节点表里的视频节点用同一个判定 `RkgVidEngineStatus`，不查询 GPU 固件 [参考: driver/video_calc.h:4130]。"在运行"取该单元自己的标志（`GPU_VIDEO` 的 `Unit[]` 里该单元的 `Running`），"有作业在执行"与执行时长取该节点的引擎队列（编码节点的队列是引擎 2 的，与解码的两条同形），"复位进行中"取同一个引擎的复位标志。

| 条件 | `Responsive` | `StallMs` |
|---|---|---|
| 该单元在运行、队列空闲 | `TRUE` | 0 |
| 该单元在运行、有作业正在执行 | `TRUE` | 该作业已执行的毫秒数 |
| 上电链失败或单元已关闭 | `TRUE` | 0 |
| 该节点复位正在进行 | `FALSE` | 0 |

- 节点 0 的回答逐字不变，仍走 GPU 固件的 ping 与状态。
- 视频在运行时 `Responsive` 报告 `TRUE`：视频单元没有运行固件，无法 ping；把它报告为不响应会使系统启动整卡恢复，而视频是可选功能。
- `StallMs` 只在有作业时非 0，超过每作业超时的一半时系统会提前安排检查。
- 队列随[作业执行与完成](../jobs/design.md)接入，"有作业在执行"与执行时长两个入参由各自的队列给出；"复位进行中"归[超时与单引擎复位](../engine-reset/design.md)，由该引擎的复位状态给出。

## 性能数据

按节点的性能数据走 `NODEPERFDATA`（查询类型 24），输入是节点序，`dxgkrnl` 逐节点轮询（板上约每秒一次）。报出的每个节点都回答，频率取同一组值：`Frequency` 是 GPU 的当前档、`MaxFrequency` 是上限档 [参考: driver/qai.c:1048]。视频单元与 GPU 共用 GPLL，没有自己的时钟计数器与分频：它们的频率就是 GPU 的频率。按节点报同一组值是如实报告，不是省事。

报出的节点的节点序都要受理：报出 4 个节点之后拒绝节点 4 及以上的询问，每次被拒会写三行日志，每秒一轮、永不停止。报出 2 个节点时节点 2 同样被拒。

`ADAPTERPERFDATA`（25）与 `ADAPTERPERFDATACAPS`（26）的输入是物理适配器序号，单适配器，非 0 仍拒绝。

本驱动只挂 `DxgkDdiCalibrateGpuClock`，没有挂 `DxgkDdiCalcGpuClock`（`driver/ddi.c` 的挂表里没有这一项），因此没有别的按节点频率查询要改。

`RkgDxgkCalibrateGpuClock`（`driver/ddi_misc.c`）经纯函数 `RkgVidCalibrateSupported`（`driver/video_node_calc.h`）统一判定设备句柄、输出缓冲指针、节点序与引擎序。当节点序在当前已报告的节点范围内且 `EngineOrdinal` 为 0 时，节点 0 与所有已报告的视频节点返回同一组标定读数：`GpuFrequency` 取 `Dev->GpuCntFrq`（开发板实测 24 MHz），`GpuClockCounter` 经 `RkgEngineReadTimestamp` 读取节点 0 的 `GPU_TIMESTAMP`（`0xFB000000` 控制块偏移 `0x098`，由 `HwRundown` 与 `HwOn` 防护；D0 期间着色器核空闲关电不会关闭 `PD_GPU` 与 `GPU_CONTROL`），`CpuClockCounter` 读取 QPC。原因：D3D12 规范要求解码、处理与编码三类视频队列均支持时间戳查询 [参考: ext-src\DirectX-Specs\d3d\D3D12_Video_Motion_Estimation.md:109-148]；视频单元自身均无按节点的时钟计数器，视频队列的时间戳由伴随的 Mali 队列写入，计数器即为节点 0 的 `GPU_TIMESTAMP`；开发板实测处理队列返回 24 MHz、解码与编码队列在内核返回 `STATUS_NOT_SUPPORTED` 时收到 `0x80004001`（`E_NOTIMPL`），表明运行时按队列所在节点调用 `D3DKMTQueryClockCalibration` 查询内核 [推断]。当句柄为空、输出指针为空、节点序超出已报告的节点数或 `EngineOrdinal` 非 0 时，返回 `STATUS_INVALID_PARAMETER`，首次出现时写出对象、字段与取值，此后仅计数。

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| 节点表与节点数 | 任意 | `GPU_VIDEO` 的 `NodeTable` 每次启动设备写一次（`RkgVidNodesSet` 填表后用一次交换发布 `NodeCount`），停止设备清零，其间只读；读表之前先读一次 `NodeCount`（完全的屏障），不加锁 |
| 节点元数据、依赖引擎组、引擎状态、时钟标定 | `DISPATCH` 及以下 | 只读 `GPU_VIDEO` 的字段与引擎的开关，不加锁；拒绝计数用 `Interlocked` 累加 |
| 建上下文与销毁上下文 | `PASSIVE` | 视频上下文挂在 `Dev->DevListLock` 的链表上，与现有写法相同 |
| 影子页表的建立（`RkgVidShadCreate`、`RkgVidShadCreateVsi`） | `PASSIVE` | 持 `CtlLock`：表页缓存与走表都要在 `PASSIVE` 做，且不能与视频的上电、下电与分页开关并行 |
| 影子页表的释放 | `PASSIVE` | 持 `PagingLock`，只在进程销毁时做，见[影子页表的设计](../../iommu/shadow-tables/design.md) |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 视频单元按 vdec0、AV1、编码核 0 的固定次序连续编号 | 节点序必须连续，跳过的单元不占号；驱动按实际存在的单元报节点，编码核的上电与否不牵动前两个节点 | 编码固定为节点 3、只在 AV1 上电时报告（AV1 缺省不上电时就没有编码节点） | `driver/video_node_calc.h` 的 `RkgVidNodeLayoutEng` |
| 节点 1 用 `DXGK_ENGINE_TYPE_VIDEO_DECODE` | 系统按这个类型给节点起名并决定可用的视频接口 | 报告 `OTHER` 或 `3D` | [SDK: shared/d3dkmdt.h 的 `DXGK_ENGINE_TYPE` 枚举] |
| AV1 也用 `DXGK_ENGINE_TYPE_VIDEO_DECODE`，名字 `VDPU981` | AV1 是第二个解码单元，与 vdec0 支持同一套视频接口；同一适配器内的解码节点用同一类型，系统按类型与名字区分两个单元 | 报告 `OTHER`、把 AV1 设成 vdec0 的第二个引擎 | [SDK: shared/d3dkmdt.h 的 `DXGK_ENGINE_TYPE` 枚举] |
| 编码节点用 `DXGK_ENGINE_TYPE_VIDEO_ENCODE`，名字 `VEPU580` | 编码与解码是两套接口，系统按类型把节点归到视频编码接口 | 报解码类型、或不报编码节点 | [SDK: shared/d3dkmdt.h 的 `DXGK_ENGINE_TYPE` 枚举] |
| AV1 未上电时报告少一个节点 | AV1 是可选功能；它的上电链没有完成时它什么也做不了，但 vdec0 仍可用。节点序连续：不能跳过一个不存在的节点报告后面的节点 | 报告 1（AV1 失败时把自己的节点藏起来连 vdec0 也藏）、固定报告满 | 开发板判据（`VideoAv1` = 2、`vdec: nodes 3`） |
| 节点表在第一次查询（通常是 `DRIVERCAPS`）时算一次 | 三条上电链的成败只有启动设备末尾才知道，系统又在启动设备返回之后才来取 `DRIVERCAPS`；写进字段之后不再改变，随后的 D3、D0 都不影响它 | 按开关取值提前报告满，失败后再报告不响应；每次取 `DRIVERCAPS` 重算 | 开发板实测 `start device: OK` 早于 `type 1 (DRIVERCAPS)` |
| 硬件调度生效时采用混合调度：节点 0 报硬件调度标志，视频节点仍报 0 并按需上电 | `DXGK_NODEMETADATA_FLAGS.ContextSchedulingSupported` 是按节点声明的，系统按节点判 `HwQueueSupported` 并允许软件调度与硬件调度节点并存；视频节点的 `GetNodeMetadata` 恒报三个调度标志位 0，建上下文、提交、单引擎复位与按需上电均可不改用户态直接沿用软件调度路径 | 继续在 `HwSch` = 1 时隐藏全部视频节点并跳过所有视频单元上电 | [SDK: shared/d3dkmdt.h:1969-2000]、[接口版本与特性握手](../../../kmd/hw-scheduling/version-feature/README.md) |
| 只计算变体报告 1 个节点 | 该变体没有 3D 节点，也没有呈现 DDI，视频节点同样不报告 | 只计算变体报告视频节点 | [构建变体](../../../kmd/lifecycle/build-variants/README.md) |
| 视频上下文不建组 | 视频单元没有命令处理器，组只服务 3D 的调度与抢占 | 为视频上下文建一个组 | — |
| 编码节点与 vdec0 共用每进程第 2 版的影子页表 | 编码核的 IOMMU 也是第 2 版，两处的地址翻译规则相同；每进程一份省去第二套表页 | 编码节点另建一份第 2 版影子表 | [参考: driver/video_calc.h:3978] |
| 依赖引擎组按节点分开 | 超时只复位出事的视频引擎，3D 与别的视频节点的作业和状态不变 | 所有节点一个组，超时一起复位 | [超时与单引擎复位的设计](../engine-reset/design.md) |
| `Responsive` 在视频运行时恒为 `TRUE` | 视频单元没有固件，无法 ping；报告不响应会使系统做整卡恢复 | 视频没有作业时报告不响应 | — |
| 视频节点的 `CalibrateGpuClock` 返回与节点 0 相同的标定读数 | D3D12 规范要求解码、处理与编码三类视频队列均支持时间戳查询；视频单元均无按节点的时钟计数器，因此借用节点 0 的计数器（视频队列的时间戳由伴随的 Mali 写入，即节点 0 的 `GPU_TIMESTAMP`）；开发板实测处理队列返回 24 MHz，表明运行时按队列所在节点查询内核 [推断] | 视频节点返回 `STATUS_NOT_SUPPORTED`（使解码与编码队列的 `GetTimestampFrequency` 返回 `E_NOTIMPL`） | [参考: ext-src\DirectX-Specs\d3d\D3D12_Video_Motion_Estimation.md:109-148]、[参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\nc-d3dkmddi-dxgkddi_calibrategpuclock.md:58-81] |
