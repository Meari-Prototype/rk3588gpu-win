---
id: VID-PLAT-PWR
title: 电源域与时钟
paths:
  - driver/video_calc.h
  - driver/video_life_calc.h
  - driver/video_seq_calc.h
  - driver/video_hw.c
  - driver/video.h
  - driver/device.c
---
# 电源域与时钟

本模块经 PMU 与 CRU 为视频单元上电、打开时钟，用完后按相反顺序断电，并在访问视频单元的寄存器之前判定它能否访问。

- 文档状态：设计。

## 职责

- 负责：视频电源域的上电、下电、总线空闲握手与内存复位；视频单元时钟的选源、分频与门控；与视频有关的 PMU、CRU 寄存器的只读快照；"能否上电"与"能否访问"两项判定；开关 `VideoEnable`。
- 不负责：解码核的软复位与经复位线的硬复位，归[复位](../reset/README.md)（`VID-PLAT-RST`）。本模块仅检查复位线已撤销。
- 不负责：空闲时自动断电、按需上电与向系统报告电源组件，归[运行时电源](../runtime-power/README.md)（`VID-PLAT-RTPM`）。
- 不负责：探测请求的入口、出参与 `gpudiag` 命令，归[诊断](../diagnostics/README.md)（`VID-PLAT-DIAG`）。
- 不负责：PMU 与 CRU 的映射、GPU 自己的电源域与时钟，归 GPU 内核驱动的[上电与时钟](../../../kmd/hw-access/power-clock/README.md)（`KMD-HW-PWR`）。
- 不负责：外部电源 `vdd_vdenc_s0`。Windows 下没有 PMIC 驱动，本模块仅检查依赖它的 `PD_VCODEC` 已上电。

## 组成

| 微模块 | 文档号 | 职责 | 函数 | 代码 |
|---|---|---|---|---|
| 寄存器定义与只读快照 | `VID-PLAT-PWR-REG` | 23 个寄存器的快照、解码、"能否上电"与"能否访问"判定 | `RkgVidSnapRdTab`（按单元的寄存器表读快照，三个单元同一份）、`RkgVidUnitSnapRead`、`RkgVidSnapLog`、`RkgVidSnapshot`（读快照与两行日志）；`RkgVidPdState`、`RkgVidPdIdleReq`、`RkgVidPdIdleAck`、`RkgVidPdMemOn`、`RkgVidGateOn`、`RkgVidRstHeld`（解码）；`RkgVidGpll`、`RkgVidClks`（GPLL 与时钟）；`RkgVidCanPowerOn`、`RkgVidCanAccess`（两项判定） | `driver/video_calc.h`、`driver/video_hw.c` |
| 选源与分频 | `VID-PLAT-PWR-CLK` | 各时钟的目标值与 GPLL 核对 | `RkgVidGpll`（GPLL 核对）；各时钟的目标选源与分频写进上电步骤表第 2 步（`RkgVidSeqUp`） | `driver/video_calc.h` |
| 上电与下电序列 | `VID-PLAT-PWR-SEQ` | 步骤表、执行器、轮询与超时、回退 | `RkgVidSeqRun`（执行器）、`RkgVidSeqPowerOn`、`RkgVidSeqPowerOff`（含回退，纯函数）；单元描述 `RKG_VID_UNIT_DESC` 与三个单元同一份的实现：`RkgVidSeqCb`（MMIO 回调与写前落盘）、`RkgVidSeqStepName`（写前通知的序列名，纯函数）、`RkgVidUnitPowerOn`、`RkgVidUnitPowerOff`（判定、序列与"失效"状态）、`RkgVidUnitChkLog`（判定拒绝的原因行）、`RkgVidUnitBroken`（标失效） | `driver/video_seq_calc.h`、`driver/video_calc.h`、`driver/video_hw.c` |
| 调用者与开关 | `VID-PLAT-PWR-EN` | 诊断探测、启动设备、D0、D3 与停止设备的调用点；`VideoEnable` | `RkgVidSwitchesRead`（启动设备与 D0 只读开关与核掩码，一个单元都不上电）、`RkgVidLifeDown`（整设备下电：按 `RkgVidDownOrder` 经单元描述调各单元的下电链，最后关 vdec0）；`RkgVidUnitSetRunning`、`RkgVidIsRunning`（"在运行"标志）；调用点在 `device.c` 的启动设备、D0、`GpuShutdownTeardown`、D3 与启动设备失败时的撤销 | `driver/video_hw.c`、`driver/device.c` |

## 代码位置

本模块的代码在 `driver/`。寄存器定义与只读快照、上电与下电序列、诊断探测的入口与生命周期接线都已在代码中。下表是每个文件的内容。

| 文件 | 内容 |
|---|---|
| `driver/video_calc.h`（伞头）、`driver/video_life_calc.h` | 伞头保留寄存器偏移与位、快照结构 `RKG_VID_SNAP`、解码与两项判定、目标分频、上电与下电的步骤表（`RkgVidSeqUp`、`RkgVidSeqDown`，纯函数，主机单测与驱动共用）；开关 `VideoEnable` 的换算（`RkgVidSwitchPlan`）与上电链失败之后要关什么（`RkgVidUpFailPlan`）在 `driver/video_life_calc.h`（经伞头包含） |
| `driver/video_seq_calc.h` | 执行器 `RkgVidSeqRun`（纯函数，主机单测与驱动共用）：寄存器组 `RKG_VID_SP_PMU` / `CRU` / `VDEC0`、子步结构 `RKG_VID_SEQ_STEP` 与操作码 `RKG_VID_SEQ_*`、回调 `RKG_VID_SEQ_CB`、失败步 `RKG_VID_SEQ_FAIL`、序列名表 `RkgVidSeqStepName` |
| `driver/video_hw.c` | 三个视频单元共用的一份实现：执行器的 MMIO 回调与写前落盘 `RkgVidSeqCb`、失败行 `RkgVidSeqLogFail`、读快照 `RkgVidUnitSnapRead`、判定拒绝的原因行 `RkgVidUnitChkLog`、上电与下电入口 `RkgVidUnitPowerOn` / `RkgVidUnitPowerOff`、标失效 `RkgVidUnitBroken`、"在运行"标志 `RkgVidUnitSetRunning`、三个开关的读取；vdec0 的单元描述 `RkgVidUnitDescVdec0`、两行快照日志 `RkgVidSnapLog`；开关读取 `RkgVidSwitchesRead` 与整设备下电 `RkgVidLifeDown`（三张单元次序表 `RkgVidIsrOrder`、`RkgVidDpcOrder`、`RkgVidDownOrder` 也在这里） |
| `driver/video.h` | 视频状态结构 `GPU_VIDEO`（每个单元一份 `RKG_VID_UNIT_ST`：开关换算结果、电源链状态、"在运行"标志、原因段与链的计数），挂在 GPU 设备对象上；单元描述 `RKG_VID_UNIT_DESC`、序列上下文 `RKG_VID_SEQ_CTX` 与 `video_hw.c` 的函数声明 |
| `driver/device.c` | 五个调用点：启动设备与 D0 的 `RkgVidSwitchesRead`，`GpuShutdownTeardown`、D3 与启动设备失败时的撤销（`GpuStartUnwindHwLocked`）的 `RkgVidLifeDown`；另有启动设备成功后读一次快照的调用点（`RkgVidSnapshot`） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `VID-PLAT-PWR`、`VID-PLAT-DIAG`、`VID-PLAT-PWR venc chain`、`VID-PLAT-PWR switch`、`test_kmd_vidpwr` | 快照与两项判定、探测布局、编码核上电链、开关换算与失败回退、PMU/CRU 寄存器模型 | `pwsh -NoProfile -File test\run-core.ps1`、`pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_vidpwr` |
| L3 | `VID-PLAT-PWR:on-demand` | 按需上电、下电与探测的读数 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-PLAT-PWR:on-demand` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

- 依赖 GPU 内核驱动已映射 PMU（`0xFD8D8000`）与 CRU（`0xFD7C0000`），并依赖它的 `CtlLock` 与 `GpuLogPersist`。

## 本目录的文件

- [design.md](design.md)：快照与两项判定、目标分频、上电与下电的步骤表、失败与回退、并发、开关与设计选择。
- [platform.md](platform.md)：PMU 的视频域位、Linux 切换电源域的步骤、CRU 的选源分频门控与复位位、开机与 Linux 空闲时的读数、外部电源。
- [testing.md](testing.md)：单元测试的输入与开发板测试步骤。
