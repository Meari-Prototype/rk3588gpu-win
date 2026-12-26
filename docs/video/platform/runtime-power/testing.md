# 视频单元运行时电源的测试

## 开发板验证

`Parameters\VideoRtpm` 现已缺省为 2（驱动自管空闲下电、首次使用或作业到达按需上电），缺省态验证由本目录的 `VID-PLAT-RTPM:default-on` 切片覆盖：不设开关、不重启，核对 `gpudiag state` 为 `mode 2`、`idle_ms 100`，空闲 2 s 后解码节点（节点 1 `VDPU381`）为 `F1`，运行 `vdecprobe.exe -h264` 唤醒回 `F0` 并通过，再空闲 2 s 回到 `F1`（`to_f0`、`to_f1` 增加、`fail` 不变，内核日志有 `F1 -> F0: ok` 与 `F0 -> F1: ok` 且无 E 行、页错误与超时）。手动步骤（兼容旧流程）：

1. 缺省状态（`VideoRtpm` 未设或 2）运行 `gpudiag state`。结果：`video_rtpm mode 2 comps <N> pm 0 idle_ms 100`，每个视频节点一个组件，组件 0 只有 F0。
2. 停用某个单元开关（例如 `VideoIep` = 0）重启 GPU 设备，组件数比缺省少 1。
3. 空闲 2 s 以上运行 `gpudiag state`。结果：视频组件为 `F1`。
4. 运行被测单元的探针（例如 `vdecprobe.exe -h264` 或 `-iep2`），再空闲 2 s 以上。结果：探针全部 `PASS`；内核日志依次有 `F1 -> F0: ok`、`F0 -> F1: ok`；`gpudiag state` 的 `to_f0`、`to_f1` 增加。

开关 `VideoRtpm` = 1 时只向系统登记组件，F 状态由系统请求；本板没有电源引擎插件，系统不请求 F1，组件一直是 F0，不作缺省。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-24 | 30.0.1124.1226 | IEP2 组件通过：`VideoRtpm` = 2 时不开 `VideoIep` 为 `comps 2`、开了为 `comps 3`；空闲之后 `comp 2 node 2 F1 to_f1 1`（`down_us 35490`）；运行 `vdecprobe.exe -iep2`：`rtpm: component 2 (node 2 IEP2) F1 -> F0: ok in 9305 us`，`RESULT pass=3 fail=0`，随后 `iep2 power-off chain done`、`vdpu-low put done: unit 13, refs 0x2000 -> 0x00, table down ran`、`vdpu power-off done`、`F0 -> F1: ok in 4897 us`。`VideoRtpm` = 1 时三个组件一直是 `F0 to_f1 0`。 |
| 2026-12-03 | 30.0.1203.1332 | 空闲下电链与运行时电源满足（`VideoRtpm` = 2、`VideoIep` = 1）：空闲 60 s 后 IEP2 为 F1；`vdecprobe.exe -iep2` `RESULT pass=3 fail=0`，提交时先写 `component 2 (node 2) received a submission while the node is powered off: the job is queued and the node is brought back to F0 by the driver`，随后 `F1 -> F0: ok in 12621 us`；再空闲后 `vdpu-low put done: unit 13, refs 0x2000 -> 0x00, table down ran`、`vdpu power-off done`、`iep2 power-off chain done (chains up 2, down 2; irq isr 6)`、`F0 -> F1: ok in 4385 us`，第二次读数 `comp 2 node 2 F1 to_f1 2 to_f0 1 refused 0 arrived 1 fail 0`。没有 `could not be powered off`、`iep2 power-off chain step`、`stays broken`、`is marked broken`。 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-PLAT-RTPM:<切片名>` 与 `VID-ENG-MCORE:rtpm-pair`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/video_rtpm_calc.h`、`gpu-win:driver/video_rtpm.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_video` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `default-on` | 切片 | `VID-PLAT-RTPM:default-on` | — |
| `jpege-idle` | 切片 | `VID-PLAT-RTPM:jpege-idle` | — |
| `rga3-idle` | 切片 | `VID-PLAT-RTPM:rga3-idle` | — |
| `rtpm-pair` | 切片 | `VID-ENG-MCORE:rtpm-pair` | — |

- `code` 写本模块的两个文件：纯逻辑 `driver/video_rtpm_calc.h`（[README.md](README.md)"代码位置"表的第一行）与节点切换的执行体 `driver/video_rtpm.c`（开关为 2 时的空闲计时器、F1 期间到达的提交与系统的 F 状态请求共用的工作项）。前者另含[显示控制器电源组件](../../../display/topology/display-power/README.md)（`DSP-TOP-PWR`）的合表函数，后者另含交给[运行时电源组件](../../../kmd/power/runtime-pm/README.md)（`KMD-PWR-RTPM`）的组件 0 与交给显示一侧的显示组件的分派；这两个模块改动这两个文件时，本模块的读数同样变旧。代码位置表里的 `driver/video.h`、`driver/video_hw.c` 与 `driver/qai.c` 是各视频模块与[适配器能力](../../../kmd/lifecycle/adapter-caps/README.md)（`KMD-LC-CAPS`）共用的文件，不写进来。
- `unit` 运行整份核心主机自测，`test/core/test_vid_sched.c` 的 `VID-PLAT-RTPM comp`、`VID-PLAT-RTPM node`、`VID-PLAT-RTPM fstate` 三节是其中三节（组件表与开关换算、节点切换期间的受理与清队列、系统 F 状态请求的入参判定）；别的节失败时这一项同样不通过。
- `unit-kshim` 只运行 `test/kshim/test_kmd_video.c`：在 kshim 上按 `VideoRtpm` = 2 搭出两个解码核都在运行的适配器，运行 `video_rtpm.c`、`vid_mcore.c` 的分派与 `vdec.c` 的队列的生产代码，缺省开 AddressSanitizer，用例与期望见[多核调度的测试](../../engine/multicore/testing.md)的"内核状态机测试"一节。
- `rtpm-pair` 写在[多核调度](../../engine/multicore/testing.md)的判据文件里：开关为 2 时解码节点空闲 100 ms 即关闭，三轮各从关闭的节点唤醒（节点 1 组件的 `to_f0` 增加），核对节点上电先保留全部引擎、回到 F0 后一起放开之后第二个解码核照常接到作业。"开发板验证"一节的四步还没有各自的切片。
- `jpege-idle` 在缺省状态（`VideoRtpm`、`VideoJpege` 都不设或为缺省值）下核对 VEPU121 的四个 JPEG 编码核：每个核是一个节点、一个组件，空闲 2 s 后与运行 `vencprobe.exe -jpege` 之后再空闲 2 s，选中的各核的组件都在 `F1`、`fail` 不增加；`vencprobe` 用的那个核（按 `INFO  jpege: … the cases run on node <n>` 的节点序找组件）`to_f0` 与 `to_f1` 都增加，即作业到达时从 `F1` 唤醒、结束后空闲回到 `F1`；VDPU121 报出节点时它的组件两次也都在 `F1`。节点序取自 `gpudiag state` 第二次读数的 `video_jobs_inflight` 一行，核数按 `VideoJpegeCores` 选中的核，不写死。`-jpege` 有一项按设计让作业因输出容量不够而失败，内核日志只判没有 `E` 级的 `video` 行，不判整份日志干净。
- `rga3-idle` 用同一做法核对 RGA3：两个核同在一个节点、一个组件里（`video_jobs_inflight` 的 `rga3-0`、`rga3-1` 两项节点序相同），前提另核 `VideoEnable`、`VideoRga` 与 `VideoRgaCores` 为缺省（两个核都选）。空闲 2 s 后与运行 `vdecprobe.exe -rga3` 之后再空闲 2 s，这个组件都在 `F1`、`fail` 不增加；`vdecprobe` 用的节点（`INFO  rga3: node <n>, unit …` 一行）的组件 `to_f0` 与 `to_f1` 都增加；节点下电从第二个引擎起依次关，内核日志里 `video: rga1 power-off chain done` 在 `video: rga0 power-off chain done` 之前。
