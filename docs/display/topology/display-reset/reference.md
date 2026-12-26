# 显示引擎复位的参考

本文件写开关、常量、日志行、Escape 出参与计数器的含义。

## 注册表开关

| 开关 | 取值 | 缺省 | 生效时机 | 用法 |
|---|---|---|---|---|
| `Parameters\DisplayEngineReset` | DWORD；1 = 挂 DDI 实体，0 = 退回记录桩 | 1 | `DriverEntry` 读一次，与显示 DDI 的挂表同处 | 不是 0 或 1 时按 1 处理并写一行 `W`（对象、取值）。显示 DDI 没挂时不挂任何一项 |
| `Parameters\PowerCycleTest` | DWORD；1 = 受理 Escape `0xE0D` | 0 | 启动设备时读 | 只给测试入口用；不是 1 时拒绝，写一行原因，之后只计数 |

## 常量

| 名字 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_CRU_SOFTRST_CON52_OFF` | `0x0AD0` | CRU 主块的 `SOFTRST_CON(52)`；`SOFTRST_CON(n)` = `0xA00` + 4n |
| `RKG_DISP_RST_A_VOP_ASSERT` | `0x02000200` | 高 16 位写使能 + bit9（`SRST_A_VOP`）置位 |
| `RKG_DISP_RST_A_VOP_RELEASE` | `0x02000000` | 同一笔写使能，bit9 为 0 = 放开 |
| `RKG_DISP_RST_HOLD_US` | 10 | 置位与放开之间的等待（µs） |
| `RKG_DISP_RST_WAIT_UNKNOWN_MS` | 50 | 帧长未知时等提交位自清的上限 |
| `RKG_DISP_RST_STATUS_OK` / `_FAIL` | `0` / `0xC0000001` | `STATUS_SUCCESS` / `STATUS_UNSUCCESSFUL` 的数值，纯函数不引内核头 |
| `RKG_DISP_RST_STEP_MAX` | 9 | 一张步骤表的最多步数 |
| `RKG_DISP_RST_RB_COUNT` | 5 | 复位前后读回的项数 |
| `RKG_DISP_RST_SAVE_COUNT` | 82 | 复位前读下、重新点亮之前写回的全局寄存器项数（SYS_CTRL 19 项、OVERLAY `0x600`～`0x6F8` 63 项） |
| `RKG_DISP_RST_RESTORE_WRITES` | 84 | 写回的笔数：每项一笔，另加 `DSP_INFACE_POL` 与 `OVL_CTRL` 先置 bit28 的两笔 |

结论码与步骤码的取值见 `driver/dispout_calc.h`：结论码 0～5 依次是 `NO_DISPLAY`、`BUGCHECK`、`TDR_ACTIVE`、`BUSY`、`POWERED_DOWN`、`RUN`；步骤码 1～9 依次是 `HOLD`、`PORTS`、`IOMMU_OFF`、`READ`、`AXI`、`COMPARE`、`IOMMU_ON`、`RELIGHT`、`VERDICT`。读回项的编号 0～4 依次是 `SYS_PD_CTRL`、`SYS_STATUS0`、第二个口的 `VTOTAL_VS_END`、第一个口的 `VTOTAL_VS_END`、`CFG_DONE`。

## 日志

前缀是 `disp.reset:`。`<n>` 是复位尝试的序号（含拒绝），从 1 起。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.reset: display engine reset #<n> (<ddi\|test>, input flags 0x<值>): ports lit 0x<掩码>, iommu <on\|off>; <步数> step(s), waits <ms> / <ms> ms` | I | 判定为执行之后、第一笔硬件动作之前。`ports lit` 的 bit0/bit1 是两个口、bit2 是目标 2；两个等待上限按第一个口、第二个口排。这一行的值取锁外判定那一遍，第 1 步重定时另有一行 `inputs changed while the reset waited for the lock` |
| `disp.reset: #<n> step <k>/<N> <步骤名>: ok (<µs> us)` | I | 每一步完成。步骤名是固定的英文：`hold the lock and mark the reset`、`stop the lit outputs and wait for the commit bits`、`stop the vop2 iommu`、`read the registers before the reset`、`reset the vop2 axi master`、`compare the registers after the reset`、`attach the vop2 iommu again`、`relight the outputs`、`check the outputs after the relight` |
| `disp.reset: #<n> step <k>/<N> <步骤名>: FAILED: <原因> (<µs> us)` | W | 这一步失败，后面的步骤照做。原因是固定串，例如 `cru not mapped`、`cfg_done after closing the desktop window did not self clear`、`the video port did not enter standby`、`vop_mmu paging off failed (see the vopmmu lines)` |
| `disp.reset: #<n> done in <ms> ms: port 0 <lit\|off\|FAILED>, port 1 <…>, target 2 <lit\|off (relit by the next commit)>; registers <kept\|changed> (mask 0x<掩码>), steps <n>/<N>, failed step <码>` | I；有失败步骤时为 W | 结论行。`registers` 是五项读回的比较结果，`mask` 的位 = 读回项编号；`failed step` 是第一个失败的步骤码，0 = 没有失败 |
| `disp.reset: #<n> refused: <结论名> (<字段与取值>; <ddi\|test>, input flags 0x<值>) -> 0x<返回值>; this reason is logged once, later refusals are counted` | W | 判定拒绝。字段与取值按原因不同：`Disp present, GpuDisplay <值>, vop2 <mapped\|not mapped>`、`BsActive <值> (the display is on the bugcheck path)`、`Tdr.Active <值> (a timeout recovery rebuilds the display state)`、`ResetActive 1 (the compare exchange failed), ResetHold <值>, reset #<n>`。同一原因只写第一次，之后只加计数 |
| `disp.reset: refused: <结论名> (Dev <present\|NULL>, Disp NULL, <ddi\|test>, input flags 0x<值>) -> 0x<返回值>; …` | W | 连 `Dev` 或 `Disp` 都没有时的拒绝。没有序号，也没有按原因的计数，只有一个文件级的去重计数 |
| `disp.reset: #<n> skipped: <结论名>; only the pending multi-plane updates are cleared` | I | Cluster 域关着（`PwrPdOff` 为 1）：不访问硬件，清多平面待生效后返回成功 |
| `disp.reset: #<n> inputs changed while the reset waited for the lock: ports lit 0x<前> -> 0x<后>, iommu <on\|off> -> <on\|off>; the step table is rebuilt from the locked read: <步数> step(s), waits <ms> / <ms> ms` | I | 第 1 步持锁之后重读的出图掩码、IOMMU 状态或步数与锁外那一遍不同。之后的停口与恢复按 `->` 之后的值做 |
| `disp.reset: #<n> skipped: <结论名> (seen after taking the lock: the last lit port was powered off while the reset waited for it); only the pending multi-plane updates are cleared` | I | 锁外判定为执行，持锁之后重读时 Cluster 域已关：一笔寄存器都不写，清多平面待生效后返回成功 |
| `disp.reset: #<n> refused: <结论名> (seen after taking the lock: GpuDisplay <值>, vop2 <mapped\|not mapped>, BsActive <值>, Tdr.Active <值>; <ddi\|test>, input flags 0x<值>) -> 0x<返回值>; …` | W | 锁外判定为执行，持锁之后重读得到拒绝的结论（例如超时恢复已开始）。一笔寄存器都不写；与同一原因的其它拒绝共用一个去重计数 |
| `disp.reset: #<n> AXI reset changed register <项>: 0x<前> -> 0x<后>` | W | 复位前后五项里有一项不同。每项一行；结论行写 `changed` 与掩码 |
| `disp.reset: port <口> stopped: desktop window <槽> <closed\|NOT closed>, cfg_done <次数> poll(s) <ms> ms (limit <ms> ms), vp<号> standby <confirmed\|NOT confirmed> (<次数> poll(s) <ms> ms, limit <ms> ms)` | I；任一项不成立时为 W | 一个口停输出的结果。`cfg_done` 是关桌面窗口之后的提交位轮询 |
| `disp.reset: port <口> standby: dsp_hold_valid not seen in <ms> ms (int_raw 0x<值>): the standby may take effect after the reset, the port is not read in the rest of the reset` | W | 待机回执没在预算内出现。后面的步骤不再读这一口 |
| `disp.reset: target 2 stopped: cluster0 window <closed\|NOT closed> (<次数> poll(s) <ms> ms, limit <ms> ms), vp0 standby <confirmed\|NOT confirmed> (…), cfg_done 0x<值>, applied mode cleared: the next commit relights target 2` | I；任一项不成立时为 W | 目标 2 停输出。最后清"有已应用模式"，由下一次提交重新点亮 |
| `disp.reset: iommu off: the ISR could not be synchronized after masking both groups (<原因>); the claim flag is cleared anyway and no register is read from then on` | W | 屏蔽之后中断同步失败。仍然停分页 |
| `disp.reset: iommu off FAILED at grp<组> step <步>: paging may still be on, the aperture is marked not ready until the relight` | E | 关分页失败。光圈标为不可用；第 7 步仍会尝试接上 |
| `disp.reset: iommu on: both groups paging on this driver's directory 0x<物理地址>, int_mask 3, ready` | I | 按接管次序接上 IOMMU，两组都指向本驱动的目录 |
| `disp.reset: iommu on FAILED: <原因>, the aperture stays unavailable` / `… FAILED at grp<组> step <步>: …` | E | 打开分页失败。重新点亮的窗口绑定会因此拒绝写 |
| `disp.reset: axi reset: SOFTRST_CON52 0x<偏移> <= 0x<置位>, held <µs> us, <= 0x<放开>` | I | AXI 复位的两笔写 |
| `disp.reset: #<n> restore before the relight: <k> action(s): <动作名>; … (power domains off 0x<位>)` | I | 第 8 步的恢复计划。动作名：`power on the window power domains`、`write back the vop2 global registers`、`port 0 timing cleared, the relight runs the mode switch`、`port 1 timing cleared, the relight lights it from the applied mode`；没有动作时写 `0 action(s), the registers were kept` |
| `disp.pwr: display reset: window power domains on in <µs> us (F0 steps, the F state record is not changed): SYS_PD_CTRL 0x<前> -> 0x<后>, SYS_STATUS0 0x<值>, <k> poll timeout(s)` | I；有超时时为 W | 恢复的第一项：按 F0 的步骤表打开窗口电源域。某一位超时另有一行 `E disp.pwr: <域>: SYS_STATUS0 bit …` |
| `disp.reset: #<n> vop2 global registers written back: <k> write(s) (…): cfg_done read back 0x<读回> (global enable <on\|OFF>), dsp_if_en 0x<读下> (read back 0x<读回>), dsp_if_ctrl …, dsp_if_pol …, auto_gating …, ovl_ctrl 0x<值>, ovl_layer_sel 0x<值>, ovl_port_sel 0x<读下> (0x<读回>)` | I；全局提交使能没置上或读回与读下不等时为 W | 恢复的第二项。全局提交使能（`CFG_DONE` bit15）读回不是 1 时第 8 步记失败，原因 `the global regdone enable (cfg_done bit15) did not read back 1, no port commit can take effect`；接口或端口归属读回不等时原因 `the interface or port select registers did not read back the values before the reset` |
| `disp.hdmi: port <口> display reset relight: controller clocks off (cmu_status 0x<值>: ipi_clk_off <0\|1> vidqpclk_off <0\|1> linkqpclk_off <0\|1>) after <ms> ms; vop2 now: dsp_if_en 0x<值> dsp_if_ctrl 0x<值> dsp_if_pol 0x<值> auto_gating 0x<值> SYS_PD_CTRL 0x<值> SYS_STATUS0 0x<值> (…); this port is judged failed, the reset is not retried` | E | 复位后的重新点亮里控制器的时钟守卫拒绝配置。紧跟在 `disp.hdmi: port <口> ctrl config: cmu_status …` 那一行之后 |
| `disp.reset: axi reset: <原因> (cru <mapped\|NULL>, length 0x<值>, need offset 0x<值>); no reset bit is written` | E | CRU 没有映射或长度不够。这一步记失败 |
| `disp.reset: #<n> target 2 is lit after the reset (a commit applied the dp mode again while the reset was running); the relight entry covers the two hdmi ports only` | W | 第 9 步看到目标 2 又点亮。重新点亮的入口不覆盖它 |

启动与 DDI 的行：

| 日志行 | 级别 | 含义 |
|---|---|---|
| `ddi: ResetDisplayEngine hooked (DisplayEngineReset=1: resets the VOP2 AXI master and relights the outputs)` | I | 开关为 1 且显示 DDI 已挂，挂的是实体 |
| `ddi: ResetDisplayEngine not hooked (DisplayEngineReset=<值>, <the display ddi is hooked\|render-only, no display ddi>): <the recording stub answers STATUS_NOT_SUPPORTED\|the slot stays NULL>` | I | 开关为 0：按 `NewDdiStubs` 的决定挂记录桩或保持空槽 |
| `ddi: switch <值> from Parameters\DisplayEngineReset is not 0 or 1 -> treated as 1 (…)` | W | 开关取值非法，按 1 处理 |
| `ddi: ResetDisplayEngine refused: pArgs NULL -> STATUS_INVALID_PARAMETER` | W | DDI 入参为空 |
| `ddi: ResetDisplayEngine input flags 0x<值> -> STATUS_NOT_SUPPORTED (display engine reset is not implemented by this driver; no output flags are returned)` | W | 开关为 0 时的记录桩，第一次写 |
| `escape DISP_RESET refused: PowerCycleTest <值> (service key Parameters\PowerCycleTest; 1 = accept escape 0xE0D, 0 = refuse it); this reason is logged once, later refusals are counted` | W | 测试入口的开关拒绝 |

## Escape 0xE0D

| 项 | 内容 |
|---|---|
| 名字与权限 | `DISP_RESET`，管理级 + Level 2（`RKGPU_ESCF_DIAG2`），要 `hDevice`、设备由 elevated 管理员进程创建、置 `Flags.HardwareAccess` |
| 入参 | 无（`args_size` = 0） |
| 出参 | 160 字节 `rkgpu_esc_disp_reset_out`；码表的最小值是 160 |
| 信封 `status` | 恒为成功；参数越界、权限与信封版本按通用规则 |
| 工具 | `tools/gpudiag.ps1 disp-reset` |

出参字段：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Result.Status` | 本体的返回值（`NTSTATUS`） |
| 4 | `Result.Step` | 0 完成、1 拒绝、2 某步失败 |
| 8 | `Result.ElapsedUs` | 整个 Escape 的用时（µs） |
| 16 | `Version` | 1 |
| 20 | `Code` | 判定结论码；开关拒绝时为 `0xFFFFFFFF` |
| 24 | `Seq` | 第几次复位尝试（日志的 `#<n>`） |
| 28 | `StepsRun` | 执行的步数；拒绝时为 0 |
| 32 | `FailedStep` | 第一个失败的步骤码；0 = 没有失败 |
| 36 | `LitBefore` | 复位前的出图掩码，取第 1 步持锁之后重读的值；没有执行到第 1 步时取锁外判定读到的值 |
| 40 | `LitAfter` | 重新点亮之后的出图掩码 |
| 44 | `RegChangedMask` | 五项读回里变化的项 |
| 48 | `RegBefore[5]` | 复位前的五项读回 |
| 68 | `RegAfter[5]` | 复位后的五项读回 |
| 88 | `StepUs[9]` | 各步用时（µs，下标 = 步骤码 − 1） |

## 计数器

| 计数器 | 含义 |
|---|---|
| `Disp->Reset.ResetSeq` | 复位尝试的次数，含拒绝 |
| `Disp->Reset.ResetRefused[4]` | 前四支拒绝原因各一个去重计数；第一行写全原因，之后只加 |
| 文件级去重计数 | 连 `Dev` 或 `Disp` 都没有时的拒绝次数（没有 `Disp` 可记） |
| `RkgEscDispResetRefusals` | `0xE0D` 因开关拒绝的次数 |

停设备的汇总行 `stop device: disp leaks: … reset <n> (refused <n>)` 的前一个数是 `ResetSeq`，后一个数是四个按原因计数之和。
