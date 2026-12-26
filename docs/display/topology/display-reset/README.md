---
id: DSP-TOP-RST
title: 显示引擎复位
paths:
  - driver/ddi.c
  - driver/dispout_resume.c
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/host_tdr.h
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - tools/gpudiag.ps1
  - driver/dispout_pwr.c
  - driver/dispout_hdmiqp.c
  - test/hosttest_disp.c
---
# 显示引擎复位

WDDM 3.2 的 `DxgkDdiResetDisplayEngine` 与诊断类 Escape `0xE0D`：停两个口的输出、复位 VOP2 的 AXI 主口、停与重接 VOP2 的 IOMMU，再按软件状态重新点亮；GPU 的 3D 引擎与固件不复位。

- 文档状态：设计、接口与测试。

## 职责

- 负责：3.2 档的 DDI 实体 `RkgDispResetDisplayEngine`（`driver/ddi.c`）。开关 `DisplayEngineReset` 为 1 且显示 DDI 已挂时挂它。
- 负责：复位本体 `RkgDispEngineReset`（`driver/dispout_resume.c`）。DDI 与测试入口共用同一套判定、步骤、日志与计数。
- 负责：判定次序（纯函数 `RkgDispCalcEngineResetPlan`，`driver/dispout_calc.c`）：没有显示上下文、蓝屏之后、超时恢复中、另一次复位中时拒绝；Cluster 域关着（`PwrPdOff` 为 1）时只清多平面待生效并返回成功；其余执行。
- 负责：停每个在出图的口与目标 2 的输出：关叠加窗口、关光标窗口、关桌面窗口、等 `CFG_DONE` 自清、视频端口待机。
- 负责：VOP2 的 IOMMU 在用时按停机交回的次序停、复位之后再按接管的次序接上。页表不拆。
- 负责：向 CRU 的 `SOFTRST_CON52` 写位 9（`SRST_A_VOP`）复位 VOP2 的 AXI 主口，只动这一位。
- 负责：复位前后各读回五项并逐项比较；重新点亮之后按读回判两个口与目标 2 是否出图。
- 负责：AXI 复位把 VOP2 的寄存器恢复为缺省之后，在重新点亮之前恢复全局状态：打开窗口电源域（复用显示组件 F0 的上电执行），写回复位前读下的 SYS_CTRL 与 OVERLAY 全局寄存器。
- 负责：诊断类 Escape `0xE0D` `DISP_RESET` 的入参核对、出参与日志，以及 `gpudiag disp-reset` 的打印。
- 不负责：GPU 的 3D 引擎与固件。本模块不调用它们，也不经 `CtlLock`。
- 不负责：整卡超时恢复（`DxgkDdiResetFromTimeout`）。超时恢复进行中时本模块拒绝，它的重建归[TDR 复位与重启](../../../kmd/recovery/tdr/README.md)（`KMD-RCV-TDR`）。
- 不负责：重新点亮的寄存器序列，归[休眠恢复后的重新接管](../../boot-bugcheck/resume-takeover/README.md)（`DSP-BOOT-RESM`）、[模式设置](../mode-set/README.md)（`DSP-TOP-MODE`）与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）。本模块只调它们的入口。
- 不负责：VOP2 IOMMU 接管与交回的步骤与写序，归[扫描段](../../../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`）。本模块只按它给出的次序调公开入口。
- 不负责：GPU 进 D3 时显示侧的动作，归[休眠恢复后的重新接管](../../boot-bugcheck/resume-takeover/design.md)与[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）。

## 组成

| 微模块 | 文档号 | 职责 | 函数与代码 |
|---|---|---|---|
| 判定与步骤 | `DSP-TOP-RST-PLAN` | 六种结论与 DDI 返回值、九步表与按 IOMMU、出图口数增减的步骤、等提交位的上限、复位字与读回比较、结论名与步骤名 | `RkgDispCalcEngineResetPlan`、`RkgDispCalcEngineResetName`、`RkgDispCalcEngineResetStepName`、`RkgDispCalcEngineResetKept`（`driver/dispout_calc.c`、`dispout_calc.h`） |
| 复位后的恢复 | `DSP-TOP-RST-REST` | 恢复计划（电源域、全局寄存器、两个口的时序）、读下的寄存器表与写回次序、控制器时钟不起时的原因行 | `RkgDispCalcEngineResetRestore`、`RkgDispCalcEngineResetSaveOff`、`RkgDispCalcEngineResetRestoreWrites`、`RkgDispCalcEngineResetActName`（`driver/dispout_calc.c`）；`RkgDispResetSave`、`RkgDispResetRestore`（`driver/dispout_resume.c`）；`RkgDispPwrDomainsOn`（`driver/dispout_pwr.c`）；`RkgDispHdmiQpResetWhy`（`driver/dispout_hdmiqp.c`） |
| 执行与测试入口 | `DSP-TOP-RST-EXEC` | 停口与停目标 2、IOMMU 的停与接、AXI 复位、重新点亮与结论、3.2 档 DDI 实体与挂表、Escape `0xE0D` 与工具 | `RkgDispEngineReset`（`driver/dispout_resume.c`）；`RkgDispResetDisplayEngine`、`RkgNewDdiResetDisplayEngine`（`driver/ddi.c`）；`RkgEscDispReset`（`driver/escape.c`）；`tools/gpudiag.ps1` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi.c` | `RkgDispResetDisplayEngine`：DDI 实体、判空、`OutputFlags` 写 0、调本体；`DisplayEngineReset` 的读取与挂表；记录桩 `RkgNewDdiResetDisplayEngine` 保留给开关为 0 |
| `driver/dispout_resume.c` | `RkgDispEngineReset`：按步骤表执行的复位本体；停口、停目标 2、IOMMU 的停与接、AXI 复位、读回比较、重新点亮、结论 |
| `driver/host_tdr.h` | 宿主窄头：`RkgHostTdrActive`（实现在 `driver/core_state.c`），复位本体经它读超时恢复是否在进行，判 `TDR_ACTIVE` |
| `driver/dispout_calc.c` | `RkgDispCalcEngineResetPlan`、`RkgDispCalcEngineResetName`、`RkgDispCalcEngineResetStepName`、`RkgDispCalcEngineResetKept`、恢复计划与写回的四个纯函数 |
| `driver/dispout_calc.h`、`driver/dispout_calc_decls.h` | 复位字、结论码、步骤码、读回项、输入与计划结构在 `dispout_calc.h`；原型在生成的 `dispout_calc_decls.h` |
| `driver/dispout_mode_k.h` | `RKG_DISP_RST_RESULT`、`RKG_DISP_RST_SRC_*`、原型（"显示引擎复位"一节）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_state.h` | `RKG_DISP` 的 `Reset` 子结构：`ResetActive`/`ResetHold`/`ResetSeq`/`ResetRefused[]`/`ResetSave[]`/`ResetRelight`；只经 `driver/dispout.h` 包含 |
| `driver/escape.c` | `RkgEscDispReset`：`0xE0D` 的开关核对、调本体、填出参 |
| `driver/rk3588gpu_wddm.h` | 码表行、`rkgpu_esc_disp_reset_out` 与静态断言 |
| `tools/gpudiag.ps1` | `disp-reset` 子命令 |
| `driver/dispout_pwr.c` | `RkgDispPwrDomainsOn`：复位后打开窗口电源域（与 F 状态工作项的 F0 共用同一段开电） |
| `driver/dispout_hdmiqp.c` | `RkgDispHdmiQpResetWhy`：复位后的重新点亮里控制器时钟不起时的原因行 |
| `test/hosttest_disp.c` | `DSP-TOP-RST plan`、`DSP-TOP-RST words`、`DSP-TOP-RST restore` 三组 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

- 依赖[扫描段](../../../kmd/memory/scanout-segment/README.md)的 IOMMU 入口：`RkgVopMmuIrqMask`、`RkgVopMmuIrqClaim`、`RkgVopMmuStop`、`RkgVopMmuPagingOn`、`RkgVopMmuSetReady`，以及 `RkgDxgkSynchronize`。
- 依赖 CRU 页的映射（`Disp->Cru`，与 PHY 软复位同一份）与显示控制器电源组件的活跃引用（`RkgDispPwrEnsure`、`RkgDispPwrRelease`，归[显示控制器电源组件](../display-power/README.md)）。
- 被[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG-DESC`）与[诊断工具](../../../testing/helpers/diag-tools/README.md)（`TST-HLP-DIAG`）引用。

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 日志只有 `disp.reset: #<n> refused: …`，没有 `step` 行 | 判定拒绝。`NO_DISPLAY` 是上下文或映射缺失；`BUGCHECK` 是蓝屏路径；`TDR_ACTIVE` 是超时恢复在进行；`BUSY` 是另一次复位占着互锁；`POWERED_DOWN` 是 Cluster 域关着（`PwrPdOff` 为 1；这一支只写 `skipped`，返回成功） | 读拒绝行的结论名与括号里的字段 | 等拒绝的路径结束（超时恢复、另一次复位、蓝屏流程）后重试；`POWERED_DOWN` 不需要复位 |
| 结论行有 `port 0 FAILED` 或 `port 1 FAILED` | 应当出图的口在重新点亮之后没有满足读回判定 | `disp.reset: port <n> stopped …` 的几项、`disp.power:` 的点亮步骤与结论步的括号（wanted、lit、standby、main、scan） | 按点亮失败的那一步查；目标 2 由下一次提交重新点亮，不算失败 |
| `registers changed (mask …)` | AXI 复位改动了五项读回里的一项或几项 | 掩码的位对应五项；每一项有一行 `AXI reset changed register` | 记录下来并补进 platform.md 的开发板读数，不判失败 |
| 结论行 `port 0 FAILED`，前面有 `disp.hdmi: port 0 ctrl config: cmu_status 0x0000025a, clocks off (0x0a)` | AXI 复位把 VOP2 的寄存器恢复为缺省：`DSP_INFACE_POL` 的立即生效位为 0，HDMI 接口的使能与分频不生效，控制器的 IPI 与 VIDQP 时钟不起 | 第 8 步的 `restore before the relight` 与 `vop2 global registers written back` 两行；`display reset relight: controller clocks off` 行里的 `dsp_if_en`、`dsp_if_pol` | 恢复行缺失或读回与读下不等时按该行查写回；两行都正常而时钟仍不起时，对照 [platform.md](platform.md)"AXI 复位清掉的状态"查遗漏的寄存器 |
| 复位后目标 2 黑 | 停口时清了"已应用模式"，目标 2 等系统下一次提交 | 结论行 `target 2 off (relit by the next commit)` | 让系统重新提交含目标 2 的拓扑（换一次显示模式或重新插拔） |
| 复位之后翻页不确认、30 s 内画面不动 | 复位期间翻页只记地址；若复位中途失败，重置中断或 IOMMU 可能没有完成 | `E` 行、`disp.reset: iommu on FAILED`、页错误行 | 查第一个失败的步骤；必要时空闲后重试一次 |

## 本目录的文件

- [design.md](design.md)：判定次序、步骤、IOMMU 的停与接、并发与加锁、设计选择。
- [reference.md](reference.md)：开关、常量、日志行、Escape 出参、计数器。
- [platform.md](platform.md)：WDK 的规则、CRU 与 VOP2 的复位位、Linux 与瑞芯微内核的做法、开发板读数。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
