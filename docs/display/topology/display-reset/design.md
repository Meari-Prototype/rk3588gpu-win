# 显示引擎复位的设计

本文件写复位的判定次序、步骤与顺序、IOMMU 的停与接、并发规则和设计选择。

## 调用方与语义

复位只有一个本体 `RkgDispEngineReset`（`driver/dispout_resume.c`），PASSIVE，调用方不持 `Disp->Lock`。两个调用方的工作完全相同：

| 调用方 | 入口 | 触发 | 入参 |
|---|---|---|---|
| 3.2 档 DDI | `RkgDispResetDisplayEngine`（`driver/ddi.c`） | 系统调用 `DxgkDdiResetDisplayEngine` | `pArgs->InputFlags` 只写进日志；`OutputFlags` 恒写 0 |
| 测试入口 | `RkgEscDispReset`（`driver/escape.c`），Escape `0xE0D` | 用户态发 `DISP_RESET`，开关 `PowerCycleTest` 为 1 | 无 |

WDK 对本 DDI 只给出原型与 IRQL：`PASSIVE_LEVEL`，两个 `UINT64` 都是"Reserved for future use"，没有写复位做什么、何时被调、失败之后系统怎么处理。因此本模块的语义按参考做法自行确定：

- 只复位 VOP2 与输出链：停两个口的输出、复位 VOP2 的 AXI 主口、停与重接 VOP2 的 IOMMU，再按软件状态重新点亮。GPU 的 3D 引擎、固件与显存分配不动，因此不需要整卡复位那一套上下文失效处理。
- 返回 `STATUS_UNSUCCESSFUL` 表示这次没有完成。系统收到失败之后是否改做整卡超时恢复，本机没有资料，未确认。

## DSP-TOP-RST-PLAN 判定与步骤

判定是纯函数 `RkgDispCalcEngineResetPlan`（`driver/dispout_calc.c`），输入是调用方读到的软件状态，不访问硬件。一处拒绝成立之后不再看后面：

| 次序 | 结论码 | 条件 | DDI 的返回值 |
|---|---|---|---|
| 0 | `NO_DISPLAY` | `Dev` 或 `Disp` 为空、`GpuDisplay` 为 0、VOP2 没有映射 | `STATUS_UNSUCCESSFUL` |
| 1 | `BUGCHECK` | 蓝屏路径已接管显示（`BsActive` 非 0） | `STATUS_UNSUCCESSFUL` |
| 2 | `TDR_ACTIVE` | 超时恢复正在进行（`Tdr.Active` 非 0，经 `driver/host_tdr.h` 的 `RkgHostTdrActive` 互锁读） | `STATUS_UNSUCCESSFUL` |
| 3 | `BUSY` | 另一次复位占着互锁 | `STATUS_UNSUCCESSFUL` |
| 4 | `POWERED_DOWN` | Cluster 域关着（`PwrPdOff` 为 1） | 成功，一笔寄存器都不写 |
| 5 | `RUN` | 其余 | 按步骤表的结果 |

- 蓝屏路径自己会重写显示状态；超时恢复自己会重建显示状态。两者进行中再复位会让两段代码同时写 VOP2，因此拒绝。
- Cluster 域关着（`PwrPdOff` 为 1，关停最后一个出帧的口时随帧关掉）时窗口块不可读写。此时两个口都关着，没有可复位的输出；点亮路径先开域，再重写窗口与光标。因此只清多平面待生效并返回成功。
- 互锁在判定之前用比较交换占住：`ResetActive` 为 0 时置 1，占不到就是 `BUSY`。判定输入里的"复位中"因此恒为 0，这一格只为纯函数的完整而存在。
- 判定输入读两遍（`RkgDispResetReadIn`，`driver/dispout_resume.c`），两遍都交给同一个纯函数判定：
  1. 锁外一遍，在取显示组件的活跃引用之前。它只决定拒绝与否、要不要取引用：取引用与等 F0 要睡，必须在取 `Disp->Lock` 之前，而拒绝的那几支不该取引用。
  2. 第 1 步持 `Disp->Lock`、置 `ResetHold` 之后再读一遍，按它重定步骤表。之后的停口、恢复与出参的 `LitBefore` 都只按这一遍。
- 重读的原因：出图掩码、Cluster 域是否关着（`PwrPdOff`）、IOMMU 是否在用与两个口的已应用模式，都由持 `Disp->Lock` 的提交、热插拔、子设备 D0 与关停路径改写，这些路径不看 `ResetActive` 与 `ResetHold`。两遍之间（其间还等了 F0）新点亮的口不在锁外那一遍的掩码里：按旧掩码停口会遗漏它，第 3 步仍然关分页、第 5 步仍然复位 AXI 主口，它的窗口仍在按光圈 IOVA 取数。持锁之后这些路径都等这把锁，读回不再变。
- 重定的结论仍是 `RUN` 时换成新表接着做：每张执行的表第一步都是 `HOLD`，循环从新表的第 2 项继续。表与锁外那一遍不同时写一行 `I`。
- 重定的结论不再是 `RUN` 时一步都不做、一笔寄存器都不写，放锁、清 `ResetHold`，按新结论收尾：`POWERED_DOWN`（取锁之前关停了最后一个出帧的口并关掉 Cluster 域）清多平面待生效并返回成功；拒绝的结论（例如取锁之前超时恢复已开始）按拒绝写一行并返回失败。两种都配对已取的活跃引用。
- 没有改用"判定输入整段在锁里读"：那样取引用就得移到判定之前，拒绝的那几支也会取放一次引用；也没有让提交与热插拔路径在复位进行中拒绝点亮：那会改动三条点亮路径的行为，且点亮被拒之后要另有重试。

步骤表由同一个纯函数给出。九步的次序与缺省：

| 步 | 码 | 内容 |
|---|---|---|
| 1 | `HOLD` | 持 `Disp->Lock`、置"复位中"，重读判定输入并重定步骤表 |
| 2 | `PORTS` | 关停每个在出图的口与目标 2，等提交位自清 |
| 3 | `IOMMU_OFF` | VOP2 的 IOMMU 在用时按交回的次序停 |
| 4 | `READ` | 复位前读回五项，并读下重新点亮之前要写回的全局寄存器 |
| 5 | `AXI` | 写 `SOFTRST_CON52`：置位、等 10 µs、放开 |
| 6 | `COMPARE` | 复位后再读五项，逐项比较 |
| 7 | `IOMMU_ON` | IOMMU 原来在用时按接管的次序接上 |
| 8 | `RELIGHT` | 恢复复位清掉的全局状态（窗口电源域、全局寄存器），清"复位中"、放锁、清多平面待生效、按软件状态重新点亮 |
| 9 | `VERDICT` | 按读回判两个口与目标 2 |

- IOMMU 不在用时去掉第 3、7 步，步骤表共七步；没有目标在出图时去掉第 2 步，共八步（两者同时成立时六步）。
- 等提交位的上限按各口的帧长算：2 帧向上取整到毫秒；帧长未知时 50 ms。60 Hz 得 34 ms，50 Hz 得 40 ms，24 Hz 得 84 ms。
- 步骤码等于执行次序的序号。执行方按返回的表逐项做，不自己判"要不要做某一步"。

复位字的常量在 `driver/dispout_calc.h`：`SOFTRST_CON52` 的偏移 `0x0AD0`、置位值 `0x02000200`、放开值 `0x02000000`、等待 10 µs。

读回的五项固定为：`SYS_PD_CTRL`（窗口电源域控制）、`SYS_STATUS0`（它的状态）、第二个口的 `VTOTAL_VS_END`、第一个口的 `VTOTAL_VS_END`、`CFG_DONE`。五项都在 VP 块或 SYS_CTRL 块里，不在窗口电源域里，关电时也可读。比较函数 `RkgDispCalcEngineResetKept` 返回是否全同，并给出每一位对应哪一项变化。

## DSP-TOP-RST-EXEC 执行与测试入口

本体按步骤表执行，每步写一行日志并计时。某一步失败时记下第一个失败的步骤，后面的步骤照做：停在半途会留下部分关闭的输出，重新点亮比停住好。结论的返回值取"有没有失败的步骤"。

第一步与第二步的细节：

1. 持 `Disp->Lock`，置 `ResetHold`。翻页入口在 DIRQL 运行、不拿这把锁，它按 `ResetHold` 把这一笔当成"口关着"：只记地址、代报完成，不写寄存器（`driver/dispout_flip.c`）。源 2（目标 2）的翻页同一规则。随后重读判定输入并重定步骤表（见上一节）。
2. 每个在出图的口（按持锁那一遍的出图掩码）：关叠加窗口、关光标窗口、关桌面窗口，等本口的 `CFG_DONE` 自清，再让视频端口待机并等 `DSP_HOLD_VALID` 回执。等提交位排在待机之前：待机之后本口不再取影子寄存器，提交位不会自清。
3. 目标 2 在出图时：关 CLUSTER0 的桌面窗口，提交 VP0 的 `CFG_DONE` 并等它自清，让 VP0 待机，再清"目标 2 有已应用模式"。写表与提交位经中断同步一笔发出，避免源 2 的翻页或 VP0 中断插在中间。清这一位是重新点亮的条件：第 8 步按"没有已应用模式"重新换模式、训练链路并点亮；系统不保证复位后再给一次提交，不能等下一次提交。
4. 已在待机且软件缓存也带待机位的口不再写、不再等：没有帧结束就没有回执，等只会等满预算。

IOMMU 的停与接（第 3、7 步）：

- 停：`RkgVopMmuIrqMask(0)` 屏蔽两组中断，`RkgDxgkSynchronize` 等 ISR 退出，`RkgVopMmuIrqClaim(0)` 清认领标志，`RkgVopMmuStop(1, …)` 关两组分页并把光圈标为不可用。次序与停机交回相同：先挡住中断，再停分页。
- 接：`RkgVopMmuPagingOn(0, …)` 打开两组分页，`RkgVopMmuIrqClaim(1)`，`RkgVopMmuIrqMask(1)`，`RkgVopMmuSetReady(1)`。次序与开机接管相同。
- 不拆页表。交回路径拆表是为了把扫描交回固件；复位之后仍由本驱动接管，拆表会连带丢掉光标、蓝屏与 3D 表这几块自管映射，而重新点亮路径不重建它们。页表留在非分页内存里，两组只关分页、不释放目录。
- 交回路径的窗口核对（没有窗口在读光圈内的 IOVA）在这里跳过：第 2 步已经关掉两个口与目标 2 的窗口并使三个视频端口待机，没有窗口能再取数，核对的前提已经满足；表不拆，"把扫描交回固件的恒等窗口"那条判据也不适用。
- 停分页期间光圈不可用于扫描，就绪标志清 0，重新接上之后再置 1。这段时间里翻页只记地址（`ResetHold`），不会去写光圈内的 IOVA。
- 页表在这段时间里保持最新：VidMm 仍然发 `MAP_APERTURE_SEGMENT` / `UNMAP_APERTURE_SEGMENT`，驱动只看页表在不在，仍然写表项、记"待清"，不写 VOP2 的寄存器；重新接上时打开分页的步骤表清 TLB（见[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/design.md#KMD-MEM-SCAN-MAP%20映射与撤下)）。

AXI 复位：向 CRU 页的 `SOFTRST_CON52` 写置位值，`KeStallExecutionProcessor` 等 10 µs，写放开值。CRU 没有映射时这一步记失败、一笔不写。放锁之前不再动其它复位位。

寄存器是否保留没有文档。复位前后各读一次五项，不同的项各写一行 `W`（"AXI reset changed register …"），结论行写 `kept` 或 `changed`。这是"以读回为准"的记录，不是失败。开发板实测 AXI 复位把寄存器恢复为缺省（[platform.md](platform.md)"AXI 复位清掉的状态"），由第 8 步的恢复处理。

第 8 步恢复之后清 `ResetHold`、放 `Disp->Lock`，再调 `RkgDispMpoPlanesReset`（清多平面待生效）与 `RkgDispAdapterPowerUpBody(Dev, "display reset", FALSE)`；复位前目标 2 在出图时，随后在同一段 `DpOpLock` 排空里调锁内的 `RkgDispDpPowerRequestLocked(Dev, 1, "display reset")`，按显示器 D0 唤醒同一条路径重放目标 2 的模式、扫描地址与链路。`DpOpLock` 到目标 2 重放结束才放：热插拔、换模式、D0/D3 与系统 AUX 都不能插进这段重放中间；已在等待的 D3 或 Active 0 由恢复入口里的电源语义判掉，或排在恢复之后正常关停。两个调用前后置清 `ResetRelight`。放 `Disp->Lock` 的原因：这些入口自己取它，并会重设中断与热插拔。`Hide` 传 `FALSE` 与模拟入口 `0x814` 相同：系统不知道发生过复位，不会再调可见性，置隐藏会让桌面一直黑屏。

第 9 步按接管的同一组读回判定：第一个口要求 VP2 不在待机、有记下的主表面且扫描地址就是它；第二个口要求 VP1 已使能；目标 2 要求 VP0 不在待机。只比两个口的使能位会遗漏"窗口没有绑到主表面"这类状态，因此两个口都按读回判。

- 两个 HDMI 口按当前应当出图的软件状态判；目标 2 只要在复位前出图，第 8 步已经重放，也必须重新点亮，否则本次复位判失败。复位前没出图的目标 2 若在重放后被并发热插拔或提交点亮，不判失败，只写一行说明。

第 4 步与第 6 步的读回不需要额外的同步：五项都在 VOP2 主窗，其它写者已被 `Disp->Lock` 挡住；ISR 不写这五项。

判定为执行之后先取显示组件的活跃引用（`RkgDispPwrEnsure(Dev, "display reset")`），全部步骤与结论之后配对（`RkgDispPwrRelease`）。取引用与等 F0 在取 `Disp->Lock` 之前完成，因为等事件要睡。组件没有报告、没有收到 `STARTED` 或已 `STOPPED` 时这两个函数直接返回。

## DSP-TOP-RST-REST 复位后的恢复

AXI 复位把 VOP2 的寄存器恢复为缺省，而重新点亮入口 `RkgDispAdapterPowerUpBody`（与唤醒、恢复模拟共用）假定全局状态是固件初始化过的：窗口电源域开着、接口寄存器立即生效、层序与端口归属是接管时的值。只调它时，第一个口的 VP2 出了时序，但 `DSP_INFACE_EN` 与 `DSP_INFACE_CTRL` 在 VP0 的帧同步才生效（VP0 待机），HDMI 控制器的 IPI 与 VIDQP 时钟一直关着，控制器配置被时钟守卫拒绝；第二个口的预检因 ESMART 电源域关着失败。瑞芯微内核在 AXI 复位之后的下一次启用里从 `vop2_initial` 起整套初始化，本模块按同一次序在重新点亮之前恢复全局状态。

计划是纯函数 `RkgDispCalcEngineResetRestore`（输入：复位前后的五项读回与复位前的出图掩码），动作的次序固定：

| 次序 | 动作 | 条件 | 执行 |
|---|---|---|---|
| 1 | `PD_ON` | 复位之后 `SYS_PD_CTRL` 里有关着的窗口电源域（bit0～3、bit7） | `RkgDispPwrDomainsOn`：与显示组件 F0 同一段开电（五笔逐位写 0、不看读回），轮询 `SYS_STATUS0`、等 ESMART 的上电延迟；不改 F 状态的记录 |
| 2 | `REGS` | 五项里有任一项变化 | 按 `RkgDispCalcEngineResetRestoreWrites` 的次序写回第 4 步读下的全局寄存器（19 项 SYS_CTRL 加 OVERLAY 块 63 项），写回之后核对 `DSP_INFACE_EN`、`DSP_INFACE_CTRL`、`OVL_PORT_SEL` 的读回 |
| 3 | `PORT0` | 第一个口复位前在出图，且它的 `VTOTAL_VS_END` 变了 | 记进计划行；重新点亮入口按"时序不同"走换模式六步 |
| 4 | `PORT1` | 第二个口复位前在出图，且它的 `VTOTAL_VS_END` 变了 | 记进计划行；重新点亮入口按已应用的模式重新点亮 |

- 全部动作在第 8 步、放锁与重新点亮之前，早于第 9 步的判定。持 `Disp->Lock`、`ResetHold` 仍为 1：翻页只记地址，不会插在写回中间。
- 执行第 8 步时 `PwrPdOff` 为 0，五个域都应开着：Cluster 域关着时复位不执行（判定 `POWERED_DOWN`）。上一次复位留下的关着的域同样打开。
- 写回的次序：第一笔写 `CFG_DONE` = `0x80008000`：全局提交使能 bit15 与它的写掩码位 bit31，不带任何提交位。AXI 复位把 bit15 清成 0，不置回时之后各口的提交都不生效；参考在复位之后的下一次启用里同样先置它（`vop2_initial`）。带上写掩码位，按 TRM 的写掩码规则与按参考不带掩码的写法都能置上。写回之后读回 `CFG_DONE`，bit15 不是 1 时第 8 步记失败。再把 `DSP_INFACE_POL` 与 `OVL_CTRL` 各写一笔"读下的值 | bit28"，接口与层序寄存器立即生效；再按表写各项（`DSP_INFACE_CTRL` 在 `DSP_INFACE_EN` 之前：分频先到位）；最后两项写回读下的值，此后两个立即生效位与复位前相同。
- 写回经访问层 `RkgDispVop2WriteReg`：软件缓存与层序记录（`OvlLayerSel`、`OvlPortSel`）同时更新，与硬件一致。
- 视频端口块与窗口块不在这里写：重新点亮入口按软件状态整份重写（换模式六步、按已应用模式点亮、桌面窗口整张表、光标与叠加池、Gamma 与 3D 表）。中断使能由重新点亮入口按镜像重设。
- 读下的寄存器不含 `CFG_DONE`（它的 bit15 由上面的第一笔单独置 1，读下的值里还有未自清的提交位）、版本、窗口提交位、窗口电源域、状态与中断，也不含回写（本驱动不用）。
- 第 4 步或第 6 步没有执行时没有可比的前后值，不恢复。
- 恢复失败（电源域轮询超时、写回之后的读回不等于读下的值）时第 8 步记失败，重新点亮照做。

控制器时钟的核对：HDMI 控制器配置之前的时钟守卫（`RkgDispHdmiQpCtrlConfig`）读 `CMU_STATUS`，三路时钟全开（`RkgDispCalcHdmiQpCmuClocksOn`）才写控制器，否则等最多 100 ms，仍关着时拒绝配置、该口点亮失败。`ResetRelight` 为 1 时它多写一行 `E`：口号、`cmu_status` 与三路关闭位、等待时长、此刻的 `DSP_INFACE_EN`／`CTRL`／`POL`、`AUTO_GATING`、`SYS_PD_CTRL` 与 `SYS_STATUS0`。复位不重做：该口在第 9 步判 `FAILED`，原因从这一行与恢复行读出。重新点亮入口自身的回落（第一个口请求的模式失败后按 1080p60 再试一次）属于共用的点亮路径，仍然执行。

唤醒路径不做这一段恢复：适配器 D3 时 VOP2 的电源域不掉电，系统休眠时固件在恢复之前重新初始化 VOP2，两种情况下全局寄存器都在。两条路径共用的只有重新点亮入口与窗口电源域的上电执行（F0 与复位用同一段）。

## 测试入口

诊断类 Escape `0xE0D` `DISP_RESET` 的权限是管理级 + Level 2（`RKGPU_ESCF_DIAG2`），入参无，出参 160 字节 `rkgpu_esc_disp_reset_out`。开关 `PowerCycleTest` 不是 1 时拒绝，写一行原因（对象、开关取值、受理条件），之后只计数。

- 出参：`Result`（`Status`、`Step`、`ElapsedUs`）、`Version`、`Code`、`Seq`、`StepsRun`、`FailedStep`、`LitBefore`、`LitAfter`、`RegChangedMask`、`RegBefore[5]`、`RegAfter[5]`、`StepUs[9]`。`Result.Step` 取 0 完成、1 拒绝、2 某步失败。信封 `status` 恒为成功，复位的成败在 `Result` 与 `Code` 里。
- 画面：两个口黑约 1～3 s 再回桌面，一次性，不循环、没有参数、不做颜色交替。
- 工具：`tools/gpudiag.ps1 disp-reset`，按字段打印结论码名、各步用时、前后读回与出图掩码。

DDI 的挂法：3.2 档，`DisplayEngineReset` 为 1 且显示 DDI 已挂时挂 `RkgDispResetDisplayEngine`；为 0 时退回 `RkgDdiNewSlotHooked` 的判定与记录桩（返回 `STATUS_NOT_SUPPORTED`）。编译级别低于 3.2 时实体与挂表都不编入；测试入口与本体不分级别。

## 并发、IRQL 与加锁

- 本体在 PASSIVE 运行，不取 `CtlLock`：显示侧不在 `CtlLock` 之下取 `Disp->Lock`，锁序写在 `driver/dispout.h` 的文件头。复位不访问 GPU 与固件，也就不需要 `CtlLock` 或 `HwGate`。
- `ResetActive` 是互锁，在判定之前占、在出口清。两个调用方可能同时到达（DDI 与测试入口），后到的一方得到 `BUSY`，不会两段代码同时停口。
- 第 1 至 7 步持 `DpOpLock` 与 `Disp->Lock`（按这个次序取）。翻页、光标、颜色表与诊断读窗口都在 `Disp->Lock` 下或经中断同步；复位期间它们要么等锁，要么按 `ResetHold` 只记。
- 目标 2 慢操作的无环证明：复位等 `DpOpLock` 时还没有持 `Disp->Lock`，正在执行的连接、训练、换模式或 D0 恢复可以按既定次序取得 `Disp->Lock` 并整次完成；复位取得 `DpOpLock` 之后没有新的慢操作进入。随后等 `Disp->Lock` 时已经持 `DpOpLock`，这是全树唯一允许的方向；持 `Disp->Lock` 的路径不反取 `DpOpLock`，因此偏序 `DpOpLock → Disp->Lock` 没有回边。
- 目标 2 短写排的关闭证明：第 1 步先置 `ResetHold`，再关 `DpFlipGate` 的开放位并等低 31 位归零。门内写段只做固定长度的 CLUSTER0/VP0 寄存器写，不取 `DpOpLock` 或 `Disp->Lock`、不睡眠；后进门的翻页与可见性写会先看到 `ResetHold` 并直接离开，先进门的一段必定有限时间离开。排干后开放位仍关着，停 VP0、停/开 IOMMU 与 AXI 复位期间没有任何目标 2 短写者。第 1 步重定为不执行时还没有关门，门的状态不因这次取消改变。
- 点亮与关停（提交、热插拔、子设备 D0、回 D0 的工作项）持 `Disp->Lock`，不看 `ResetActive`。锁外的判定到第 1 步取锁之间它们仍可能点亮或关停口，因此停口按第 1 步持锁之后重读的出图掩码做，不按锁外那一遍。
- 第 8 步的恢复（窗口电源域上电、全局寄存器写回）在放锁之前做；放锁之后调的两个入口自己取锁。第 9 步重新取锁读回，读完放锁。
- `ResetHold` 只在 `Disp->Lock` 里写（第 1 步置、第 8 步清），DIRQL 的翻页只读它，用原子读。
- 目标 2 的关窗写表与提交位经 `RkgDxgkSynchronize` 笔发出；中断没连上时没有并发的写者，直接写。
- ISR 与 DPC 不写窗口块；本模块也不在 ISR 里做任何事。中断仍然到来，`ResetHold` 期间翻页只记地址。
- 取活跃引用与等 F0 要睡，因此在持 `Disp->Lock` 之前做；放引用在全部步骤与结论之后做，这时锁已放。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Reset.ResetActive` | 互锁：一次复位在判定之前占、出口清 | 本体用比较交换；其它路径只读 |
| `Disp->Reset.ResetHold` | "复位中"：第 1 步置、第 8 步清 | 只在 `Disp->Lock` 里写；翻页在 DIRQL 只读 |
| `Disp->Reset.ResetSeq` | 复位尝试的序号（含拒绝），日志的 `#<n>` 与停设备汇总行用它 | 入口原子加 |
| `Disp->Reset.ResetRefused[4]` | 前四支拒绝原因各一个去重计数 | 入口原子加；第一行写全原因，之后只计数 |
| `RKG_DISP_RST_RESULT` | 结论码、步骤数、失败步、各步用时、前后读回、前后出图掩码 | 本体填写；Escape 拷进出参 |
| `In.Period100ns[2]` | 各口实测帧长（100 ns，0 = 未知） | 本体从显示侧取；纯函数只读 |
| `Disp->Reset.ResetSave[82]` | 第 4 步读下的全局寄存器，第 8 步写回 | 只在持 `Disp->Lock` 的复位本体里读写 |
| `Disp->Reset.ResetRelight` | "复位后的重新点亮进行中"：第 8 步调重新点亮入口的前后置 1、清 0 | 本体原子写；HDMI 控制器配置的时钟守卫原子读 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只复位 AXI 主口（`SRST_A_VOP`） | 瑞芯微内核在最后一个口停用时只做 AXI 复位，注释写明用于从异常（如 IOMMU 页错误）恢复，不复位寄存器总线；像素时钟复位会让正在用 PHY 锁相环出时钟的口断时钟 | 同时复位 `SRST_H_VOP`；复位 `SRST_D_VOP0`～`3` | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:6241-6249]；[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12835-12844] |
| 置位后等 10 µs 再放开 | 与参考的复位脉冲相同 | 不等待；等更久 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1798-1814] |
| 重新点亮复用 `RkgDispAdapterPowerUpBody(…, FALSE)` | 它已按软件状态判两个口、第一个口按换模式六步重做、第二个口按生效模式点亮、重写光标与中断，是开发板上验证过的恢复路径 | 另写一条只重写寄存器的轻量路径（第一个口的换模式要另写一套） | 代码：`RkgDispAdapterPowerUpBody`（`driver/dispout_resume.c`） |
| `Hide` 传 `FALSE` | 系统不知道发生过复位，不会再调可见性；置隐藏会让桌面一直黑屏 | 与系统唤醒一样先置隐藏 | 代码：`RkgDispEngineReset`（`driver/dispout_resume.c`）、`RkgDispResumeSim` |
| IOMMU 走公开入口，不拆页表 | 交回路径拆表是为了把扫描交回固件；复位之后仍由本驱动接管，拆表会丢掉光标、蓝屏与 3D 表的自管映射，重新点亮不重建 | 复用 static 的交回函数（含拆表）；先关再开分页 | 代码：`RkgDispResetIommuOff`、`RkgDispResetIommuOn`（`driver/dispout_resume.c`） |
| 停 IOMMU 前先屏蔽中断、同步 ISR、再清认领 | 分页关掉时若 ISR 还在读页表或光圈，会读到不可用的地址 | 直接关分页 | 代码：`RkgVopMmuIrqMask`、`RkgDxgkSynchronize`、`RkgVopMmuIrqClaim`、`RkgVopMmuStop` |
| 复位期间翻页按"口关着"只记地址；目标 2 先排空慢操作再关门排干短写 | 翻页在 DIRQL 不拿 `Disp->Lock`，置 `ResetHold` 后它不再写 MST；目标 2 的连接、训练、换模式与 D0 恢复会写 VP0/CRU/IOMMU，复位按 `DpOpLock → Disp->Lock` 的既定次序先取 `DpOpLock` 排空它们，再关翻页门排干 DIRQL/可见性短写 | 让翻页等锁；停源；持 `Disp->Lock` 反取 `DpOpLock` | 代码：`RkgDispEngineReset`、`RkgDispFlip`（`driver/dispout_flip.c`）、`RkgDispCalcPowerEvent` |
| 目标 2 停口后清"已应用模式"，第 8 步按显示器 D0 唤醒同一条路径重放 | 待机过的 VP0 不会再被写时序；系统也不保证复位后再给一次提交，等提交会把 DP-only 留在黑屏 | 只靠下一次提交点亮；复位后只重新训练、不重写 VP0 与 CLUSTER0 | 代码：`RkgDispResetTarget2Stop`、`RkgDispDpPowerRequestLocked` |
| 复位前出图的目标 2 计入本次复位的成败 | 第 8 步已经按同一条恢复路径重放它；没重新点亮就是复位没有把显示恢复到复位前状态 | 在结论里仍只看两个 HDMI 口 | 代码：`RkgDispEngineReset` 的结论段 |
| 失败返回 `STATUS_UNSUCCESSFUL` | 系统需要知道这次没有恢复；返回成功会让它继续用可能仍不对的画面 | 一律返回成功 | 无参考：DDI 说明页不存在；系统的后续处理未确认 |
| DDI 挂在 `DisplayEngineReset`（缺省 1）下 | 这是正式功能，不是记录桩；开关只留作回退 | 仍由 `NewDdiStubs` 控制（缺省不挂） | 代码：`driver/ddi.c` 的挂表段 |
| 寄存器是否保留以读回为准 | AXI 复位后寄存器是否保留没有文档；开发板实测恢复为缺省 | 假定全部保留 | 无参考；开发板读数见 [platform.md](platform.md) |
| 判定与步骤表为纯函数 | 六种结论、步骤缺口与等待上限都能在主机单测逐格核对，不需要硬件 | 在执行代码里边判边做 | 代码：`RkgDispCalcEngineResetPlan` |
| 重新点亮之前恢复全局状态：先开窗口电源域，再写回全局寄存器 | AXI 复位把寄存器恢复为缺省；瑞芯微内核与 EDK2 的初始化都按"电源域 → 两个立即生效位 → 层序与端口归属 → 接口"的次序 | 只重做模式提交（开发板上 HDMI 控制器的 IPI 与 VIDQP 时钟不起，两个口都没点亮） | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5416-5605]；开发板读数见 [platform.md](platform.md) |
| 全局寄存器写回复位前的读回，不写参考实现的初值 | 复位前的值就是固件与本驱动共同建立、开发板上验证过的状态；本驱动的层序记录、接口读改写与 3D 表取数都以它为底 | 按参考实现重算接口与层序（要另写一套与固件一致的层序分配） | 代码：`RkgDispCalcEngineResetSaveOff`、`RkgDispCalcEngineResetRestoreWrites` |
| 窗口电源域复用 F0 的上电执行 | 同一段逐位写与轮询，复位不另写一份；F 状态的记录不动，组件仍在 F0 | 在复位里另写一份逐位上电；按 F0 走一遍并改记录 | 代码：`RkgDispPwrDomainsOn`（`driver/dispout_pwr.c`） |
| 控制器时钟不起时该口判失败、复位不重做 | 复位只有一次机会；原因行写出时钟状态与 VOP2 接口寄存器的读回，一轮日志即可定位 | 自动再复位一次 | 设计判断；代码：`RkgDispHdmiQpCtrlConfig` 的时钟守卫 |
