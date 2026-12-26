# 节点与上下文的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-ENG-NODE` | 节点数纯函数 `RkgVidNodeCount` 的四项输入共 16 种组合（视频上电链、AV1 上电链、硬件调度、只计算变体）；节点 1 与节点 2 的元数据；视频上下文私有数据的六个受理结果与 10 行单元号分流表；节点序在不在报出的节点里（节点 1 在 2 与 3 个节点时存在，节点 2 只在 3 个时存在；`NODEPERFDATA` 按同一判定逐节点受理）；依赖引擎组的掩码按节点序；引擎状态的四种判定与节点 2 接入作业队列之前的判定；`CalibrateGpuClock` 在已报告节点（节点 0 与各视频节点）且 `EngineOrdinal` 为 0 时返回支持，在未报告节点、非 0 引擎序与空指针时按原因拒绝 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-NODE venc` | 节点表 `RkgVidNodeLayout`：三个单元（vdec0、AV1、编码核 0）开与关的八种组合下的节点数、节点序、引擎号、单元号、类型与名字；`VideoEnc` 为 0 时节点表与手写的 `g_vidNodes` 逐字段相同；按节点序回答的查询（引擎换算、单元号、元数据、依赖引擎组、引擎状态、影子表的选择、时钟标定）一律查表或按已报告节点数判定；`VideoEnc` 为 0 时的兼容性（下表最后四行） | 同左 |
| `VID-ENG-NODE jpege` | VEPU121 四核各自作为主引擎与节点的七组节点序组合、单元 6 反查与上下文受理、`VideoJpegeClrCache` 四档换算；按开发板实测开关（`VideoEnable` 为 1、`VideoJpege` 为 1、`VideoJpegeCores` 为 `0xF`、`VideoJpegeClrCache` 为 1、`HwSch` 为 0）生成 6 个节点，核对 `RkgVidNodeFriendlyNameWrite`、`RkgVidNodeFriendlyNameRead` 与 `RkgVidNodeOrdinalNameText` 在节点 0（`GPU CSF`）、节点 1（`VDPU381`）及节点 2～5（`VEPU121-0`～`VEPU121-3`）上的宽窄名字一致；另核对含单元 3（`VEPU580`）及全部 11 个引擎槽上电时的名字与电源组件名一致，以及空表、越界节点序、截断容量与非 ASCII 宽字符边界；复位原因名：错误位一档为 `encoder error`（`RkgVidJpeRstWhyName`，与编码核同名），其余原因与越界值和解码单元同名 | 同左 |
| `VID-ENG-NODE rga3` / 混合调度 | RGA3 节点组合与元数据；混合调度下 `HwSch` = 0 与 `HwSch` = 1 的节点数、节点表、按节点调度标志位（节点 0 由 `RkgHwSchNodeFlags` 分别报 `0/0/0` 与 `1/1/0`，所有视频节点 `RkgVidNodeMetaVideo` 恒报 `SchedFlags = 0`）与运行时电源组件表一致 | 同左 |
| `test_kmd_video` / `test_kmd_vidpwr` | 内核桩验证 `HwSch` = 1 下的节点建表、QAI（`DRIVERCAPS` / `PHYSICALADAPTERCAPS`）、`GetNodeMetadata`（节点 0 在软件调度下 `0/0/0`、硬件调度下 `1/1/0`，视频节点恒 `0/0/0`）、`CreateContext`（视频节点带 `HwQueueSupported` = 1 拒返回 `STATUS_NOT_SUPPORTED`，带 0 通过）、`SubmitCommandVirtual`、`PreemptCommand`、节点查询/单引擎复位、硬件调度专属 DDI（`CreateHwContext`/`CreateHwQueue`/`ResetHwEngine`/`SetSchedulingLogBuffer`）对视频节点/上下文拒绝，以及按需上电（`vidVdec0LifeUp`、`RkgVidVencLifeUp`、`RkgVidRga3LifeUp`、`RkgVidIep2ChainUp` 不再因 `HwSch` 跳过，IEP2 在寄存器模型上完整完成 F1 → F0 → F1 周期） | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_video,test_kmd_vidpwr` |

用例共 76 条（`VID-ENG-NODE`）、86 条（`VID-ENG-NODE venc`）与 14 条（`VID-ENG-NODE rga3`，含 3 条混合调度节点表/按节点调度标志/运行时电源组件表核对），另加 `VID-ENG-NODE eng`/`mcore`/`jpgd`/`jpege` 共 79 条。`VideoEnc` 为 0 时 `VID-ENG-NODE venc` 的输入退化成"编码核没有起来"的那四种组合，节点序、节点数与元数据与并入编码节点之前逐值相同，前一组按手写的节点表原样通过。

`VID-ENG-NODE` 的用例按下列输入（76 条）：

| 项 | 输入 | 期望 |
|---|---|---|
| 节点数 | 视频与 AV1 的上电链都完成、`HwSch` = 0、非只计算变体 | 3 |
| 节点数 | 视频上电链完成、AV1 上电链未完成（`VideoAv1` 为 0，或 AV1 的上电链失败）、`HwSch` = 0、非只计算变体 | 2 |
| 节点数 | 视频上电链失败（`VideoEnable` 设 0，或上电链没走完） | 1 |
| 节点数 | 视频与 AV1 均可用、`HwSch` = 1、非只计算变体 | 3（混合调度不再抑制视频节点） |
| 节点数 | 视频与 AV1 均可用、只计算变体 | 1 |
| 节点数 | 四项输入的 16 种组合 | 视频未启用或只计算变体为 1；否则不论 `HwSch` 为 0 或 1，AV1 启用报 3、未启用报 2 |
| 元数据 | 节点 1 与节点 2 | 名字 `VDPU381` 与 `VDPU981`，类型同为视频解码（由 `ddi.c` 映射），`GpuMmuSupported` = 1、`IoMmuSupported` = 0、三个调度标志位为 0 |
| 私有数据 | 16 字节，magic `'VKGR'`、版本 1、单元号 1、标志 0 | 接受 |
| 私有数据 | 同上，标志 `0xFFFFFFFF` | 接受，取值回给调用点写日志 |
| 私有数据 | 尺寸 0、12、15 字节 | 拒绝，原因是长度 |
| 私有数据 | 尺寸 16 字节、指针为空 | 拒绝，原因是没有指针 |
| 私有数据 | magic `'XKGR'`（3D 上下文的魔数）、`'WKGR'`（视频提交的魔数）、0 | 拒绝，原因是 magic |
| 私有数据 | 版本 0、2 | 拒绝，原因是版本 |
| 私有数据 | 单元号 0（未指定）、2 | 拒绝，原因是单元号 |
| 私有数据 | 尺寸 12 字节、版本 2 | 拒绝，原因是长度：长度排在字段之前 |
| 分流表 | 10 行：节点 1 收单元 1、节点 2 收单元 2，以及两个方向、0（未指定）、3 与 `0xFFFF`（超出已定义的单元） | 一致的两行受理，其余按单元号拒绝 |
| 节点在不在 | 节点序 0，节点数 1、2 与 3 | 存在 |
| 节点在不在 | 节点序 1、节点数 1（视频不可用） | 不存在：建上下文与四个查询都按参数无效拒绝 |
| 节点在不在 | 节点序 1、节点数 2 与 3 | 存在 |
| 节点在不在 | 节点序 2、节点数 1 与 2（AV1 未上电） | 不存在 |
| 节点在不在 | 节点序 2、节点数 3 | 存在 |
| 节点在不在 | 节点序 3、5，节点数 3 | 不存在 |
| NODEPERFDATA | 报出 3 个节点时的节点序 0、1 与 2 | 都受理（`Frequency` 与 `MaxFrequency` 取 GPU 的当前档与上限档） |
| NODEPERFDATA | 报出 2 个节点（AV1 未上电）时的节点序 2 | 拒绝，与四个查询接口同一判定 |
| NODEPERFDATA | `HwSch` = 1 且报出 3 个节点时的节点序 1 与 2 | 受理，与软件调度一致；只计算变体只报 1 个节点时拒绝 |
| 依赖引擎组 | 节点序 0、1 与 2 | `0x1`、`0x2`、`0x4` |
| 引擎状态 | 视频在运行、队列空闲 | `Responsive` = 1，`StallMs` = 0 |
| 引擎状态 | 视频在运行、有作业已执行 900 ms | `Responsive` = 1，`StallMs` = 900 |
| 引擎状态 | 上电链失败或视频已关闭 | `Responsive` = 1，`StallMs` = 0 |
| 引擎状态 | 节点 1 复位进行中（纯函数的判定；调用点按 `RkgVidResettingOf` 读到的引擎复位状态传入，见 [超时与单引擎复位](../engine-reset/design.md)） | `Responsive` = 0，`StallMs` = 0 |
| 引擎状态 | 有作业而视频没有运行 | `Responsive` = 1，`StallMs` = 0 |
| 引擎状态 | 节点 2 接入作业队列之前（AV1 没有运行、没有作业） | `Responsive` = 1，`StallMs` = 0 |
| 时钟标定 | 开发板实测节点数 1、2、3 下的节点序 0～3，`EngineOrdinal` 取 0、1、2、`0xFFFFFFFF`，以及空句柄、空输出指针与 `NodeCount` = 0 | 已报告节点且 `EngineOrdinal` = 0 时支持；越界节点序、非 0 引擎序与空指针按原因拒绝 |

- 节点数是纯函数，输入是四个布尔量（视频上电链、AV1 上电链、硬件调度、只计算变体），不依赖硬件；单测不需要模拟寄存器。
- 私有数据的用例把整份结构按字节填入，覆盖"字段正确但尺寸不足"这一种组合。用户态驱动解视频还没有上板，取值按头文件语义取：magic `'XKGR'` 是 3D 上下文那一份（真实的误用），单元号 0 与版本 0 是"未指定""未定"一类的取值，标志位取全置，长度取短一字节。
- 依赖引擎组、引擎状态与时钟标定同样写成纯函数放 `driver/video_node_calc.h`（经伞头 `driver/video_calc.h` 包含），`driver/ddi_tdr.c` 与 `driver/ddi_misc.c` 只调用。作业队列接入之后，引擎状态的"有作业在执行"两个入参改由队列给出；"复位进行中"归超时与单引擎复位接入。判定不变，只是换入参。
- `NODEPERFDATA` 的受理判定复用 `RkgVidNodeExists` 与 `RkgVidNodeCount`：`driver/qai.c` 报出 3 个节点后逐节点回答，主机单测核的是同一对纯函数。

`VID-ENG-NODE venc` 的用例按下列输入（86 条）：

| 项 | 输入 | 期望 |
|---|---|---|
| 常量 | 节点类型、名字与编码核的单元号 | 类型 0 无、1 解码、2 编码；名字 3 与单元 3 是 `VEPU580`；最大节点序 3、节点数上限 4 |
| 节点表 | `VideoEnc` = 0 时的表与手写的 `g_vidNodes` 逐字段 | 相同：3 个节点，节点 3 是空项 |
| 节点数 | 三个单元开与关的八种组合 | 1 加在运行的单元数；AV1 要有 vdec0 才算，编码核与两者无关 |
| 节点序 | 同上八种组合 | vdec0、AV1、编码核 0 按固定次序编成连续的节点序，跳过的单元不占号；编码核在只有它运行时是节点 1 |
| 元数据 | 编码节点 | 名字 `VEPU580`、类型视频编码、`GpuMmuSupported` = 1、三个调度标志位为 0 |
| 建上下文分流 | 每个节点序的单元号，以及单元号 0（未指定）、1、2、`0xFFFF`（超出已定义的单元） | 与节点表相同的受理，其余按单元号拒绝 |
| 影子页表 | 编码节点与节点 1 | 编码节点与 vdec0 都选第 2 版的那一份，AV1 选 VSI |
| 依赖引擎组 | 报出 4 个节点时的节点序 3 | 只含自己：`0x8` |
| 引擎状态 | 编码节点接入作业队列之前 | `Responsive` = 1，`StallMs` = 0 |
| 时钟标定 | 4 节点下的编码节点 3、全部 9 个主引擎（含双核节点）上电时的节点 0～9、稀疏节点表，以及节点序 10、63、`0xFFFFFFFF` 与 `EngineOrdinal` = 1 | 已报告节点且 `EngineOrdinal` = 0 时支持；双核节点的 `EngineOrdinal` = 1 与超出上限的节点序拒绝 |
| `VideoEnc` 为 0 时的兼容性 | `VideoEnc` = 0 的各种组合 | 节点表、节点序、节点数、日志行与 `GetNodeMetadata` 的结果与并入编码节点之前逐字相同；`VID-ENG-NODE` 的 76 条原样通过 |

## 开发板测试

前提是上电链已通过，`VideoEnable` 的取值按[电源域与时钟的测试](../../platform/power-clock/testing.md)的步骤设置。本模块的判据：

1. `VideoEnable` 为 0：任务管理器只有 3D 引擎；`gpudiag state` 的 `video_jobs` 写 `nodes 1`。这一行的节点数是 Escape `0xE08 VIDEO_STATE` 的 `Nodes`，不读日志环，设备重启之后任何时刻都能读到。内核日志的节点数一行仍写 `vdec: nodes 1 (video not available): unit not running (VideoEnable=0, ...)`，那一行只用于事后查日志。日志里没有 `GetNodeMetadata node 1`。
2. `VideoEnable` = 2、`VideoAv1` 为 0（缺省），重启 GPU 设备：`gpudiag state` 的 `video_jobs` 写 `nodes 2`（同样来自 `0xE08`，任何时刻都读得到）；任务管理器出现"Video Decode"引擎，名字为 `VDPU381`；日志有 `ddi: GetNodeMetadata node 1`，引擎类型是视频解码；节点数一行写 `vdec: nodes 2 (node 1 VDPU381)`，并写一行 `I` 级的节点 2 未报告原因，写明 `Av1Enable=0`、`Av1State` 与 `Av1Running=0`。
3. `VideoEnable` = 2、`VideoAv1` = 2，重启 GPU 设备：`gpudiag state` 的 `video_jobs` 写 `nodes 3`；任务管理器出现两个"Video Decode"引擎，名字分别为 `VDPU381` 与 `VDPU981`；日志有 `ddi: GetNodeMetadata node 1` 与 `ddi: GetNodeMetadata node 2`，引擎类型都是视频解码；节点数一行写 `vdec: nodes 3 (node 1 VDPU381, node 2 VDPU981)`。
4. `VideoEnable` = 2、`VideoAv1` = 2 而 AV1 的上电链失败：节点数为 2，写一行 `W` 级的节点 2 未报告原因，写明 `Av1Enable=2`、`Av1State` 与 `Av1Running=0`；vdec0 照旧可用，节点 1 的视频上下文不受影响。
5. 混合调度（切片 `VID-ENG-NODE:hwsch-nodes`，定义在 `board-checks.psd1`，`Package = 'any'`）：`HwSch` 缺省为 1（INF 写 1），切片的开关段把 `Parameters\HwSch` 设为 0 作软件调度基线，运行器在组首重启一次 GPU 设备、组末还原原值并再重启一次。先在软件调度基线下经 `gpudiag state`、`gpudiag video units` 与 `kmtprobe -wddm27caps` 核对 `HwSchEnabled=0` 并读出基线节点数与运行时电源组件数，再写 `Parameters\HwSch` = 0 并重启一次 GPU 设备（一次性开关写回的 0 存在持久状态键，只在参数键仍是 2 时作数，参数键不是 2 时驱动加载时删掉它；用户态删不掉这个值），然后写 `Parameters\HwSch` = 2 并重启 GPU 设备，内核日志要有 `hwsch: switch 2 from Parameters\HwSch: one-shot`、不能有 `held at 0 by the persistent state`（若进入前残留已消耗的一次性 `Parameters\HwSch = 2` 配持久状态 `0`，还原文件记录 `DWORD|0` 防止退出时复活 `HwSch=1`）；内核日志报 `hwsch: hardware scheduling declared on node 0 (...)`、相同的 `vdec: nodes <N>`、`GetNodeMetadata node 0 ... sched 1/1/0` 与视频节点 `sched 0/0/0`；`kmtprobe -wddm27caps` 对本适配器报 `HwSchEnabled=1`；`gpudiag state` 与 `gpudiag video units` 报出的节点数与组件数与基线一致、启动未用到视频前 `0 powered`（`VideoRtpm` 未设 1）；`vdecprobe -h264` 在 `HwSch` = 1 下解码通过并触发按需上电，空闲 2 s 后 `gpudiag video units` 回到 `0 powered`（`up >= 1, down >= 1`）；测完把 `HwSch` 还原成开关段写的 0（还原值不为 2）并重启 GPU 设备，重启后不再声明硬件调度，之后由运行器还原成原值。注意 `HwSch` = 2 是一次性开关：手工复测时同样先写 0 并重启一次 GPU 设备，再写 2 并重启。
6. 只计算变体：节点数为 1；`GetNodeMetadata` 的节点 0 类型为 `OTHER`，没有节点 1 与节点 2。
7. 节点 1 上建视频上下文的私有数据故意写错 magic：进程收到失败，内核日志有拒绝原因一行；同一原因第二次出现时只加计数，不再写行。
8. 节点 2 上建视频上下文：私有数据的单元号写成 1（节点 2 应为 2）时进程收到失败，内核日志有拒绝原因一行（`unit 1 != 2 (VDPU981)`）；改成 2 时建立成功，日志出现该进程的 `vdec: av1 shadow table ...` 一行。
9. 同一进程在节点 1 上建两个视频上下文：内核日志有建上下文两行、影子页表只建一次（影子页表一行的 `dir` 只出现一次）；销毁两个上下文各一行，进程退出后影子页表释放一行。
10. `VideoEnable` = 1 且打开 H.264、HEVC 解码开关与编码开关，运行 `d3d12probe -vaux -expect-h264 on`：解码与编码两类视频队列的输出行均为 `timestamp_frequency=24000000 freq_hr=0x00000000`，`vaux_queue` 不因 `step=get_timestamp_frequency` 失败，内核日志无 `CalibrateGpuClock` 的拒绝行。
11. `VideoEnable` 为 1、`VideoJpege` 为 1、`VideoJpegeCores` 为 `0xF`、`VideoJpegeClrCache` 为 1（`HwSch` 取缺省即可，节点表不随它变），重启 GPU 设备：内核日志 `vdec: nodes 6` 一行与 `ddi: GetNodeMetadata node 1`～`node 5` 各行的 `name` 字段逐个相同（节点 1 为 `VDPU381`，节点 2～5 依次为 `VEPU121-0`～`VEPU121-3`）；`vencprobe -jpege` 经 `D3DKMTQueryAdapterInfo` 读到的节点 2～5 名字同样依次为 `VEPU121-0`～`VEPU121-3`。

没有可见画面：本模块不绘制任何内容。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1107.353 | 通过：`VideoEnable` = 1 重启设备后 `GetNodeMetadata node 1 adapter 0 -> 0x00000000 (engine type 2)`，计数器出现 `VideoDecode`，`gpudiag state` 一直是 `nodes 2`。`HwSch` = 2 时 `vdec: nodes 1`，日志写明硬件调度打开。视频打开时停用再启用 20 轮全部成功，上电与下电链各 20 次，`E` 行 0。关闭后回到 `nodes 1`。拒绝原因与影子页表的判据没有测到：探针的提交没有到达驱动，见解码探针的验证记录 |
| 2026-11-22 | 30.0.1122.648 | `VideoEnable` = 1，`d3d12probe -vaux -expect-h264 on` 解码与编码两类视频队列的时间戳频率：满足。两类队列都是 `timestamp_frequency=24000000 freq_hr=0x00000000`，`TEST vaux_queue PASS` |
| 2026-11-22 | 30.0.1122.648 | 视频节点的 `CalibrateGpuClock`：满足。`CalibrateGpuClock node 1 engine 0 -> 0x00000000 (frequency 24000000)`，节点 0、3 同样；没有 `CalibrateGpuClock … 0xc0000` 的拒绝行 |
| 2026-11-24 | 30.0.1124.1226 | IEP2 节点通过：`VideoIep` 设定时 `vdec: nodes N+1`，`IEP2` 排在最后（只开解码时 `nodes 3 (node 1 VDPU381, node 2 IEP2)`，视频单元全开时 `nodes 5 (… node 4 IEP2)`，只开 `VideoIep` 时 `nodes 2 (node 1 IEP2)`）；`GetNodeMetadata node 2 adapter 0 -> 0x00000000 (engine type 4, name "IEP2")`。开 `VideoIep` 之后解码探针 155 项、编码探针 41 项与不开时相同、`fail=0`，没有中断风暴告警。 |
