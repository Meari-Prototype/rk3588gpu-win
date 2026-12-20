# 显示控制器电源组件的平台事实

本文件写 WDDM 对运行时电源组件的规则、VOP2 窗口电源域的位、Linux 与瑞芯微内核的做法、开发板读数。

## WDDM 的规则

原文摘录（页面都在本机的驱动文档副本 `ext-src/windows-driver-docs-ddi/` 与 `ext-src/windows-driver-docs/` 下）：

- 组件类型：`DXGK_POWER_COMPONENT_OTHER` 是"Indicates a component for which the idle state is managed entirely by the display miniport driver." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_power_component_type.md]
- 组件的映射："Each power component must be mapped to an engine, a display, a memory segment, or another similar device component. The DirectX graphics kernel subsystem detects the idle state of engines, displays, and memory segments." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_power_runtime_component]。`OTHER` 组件的空闲由驱动自己判，因此本驱动的组件不填映射（联合体全 0）。
- 规则没有要求每个节点都必须有组件，也没有禁止给一个节点报只有 F0 的组件。
- `Providers`："Defines the number of other power components that need to be active before this power component becomes active." 显示组件不依赖其它组件，填 0。
- `StateCount`："Defines the number of idle states (F-states) for the power component."；上限 `DXGK_MAX_F_STATES` = 8 [SDK: shared/d3dkmddi.h:3420-3427]。
- F 状态的取值：`TransitionLatency` 以 100 ns 计，F0 应为 0；`ResidencyRequirement` 也以 100 ns 计，F0 应为 0；`NominalPower` 以 µW 计，F0 不应为 0；更深的 F 状态更省电、回来越久 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_power_runtime_state.md]。
- 完成回调：`DriverCompletesFStateTransition` 置位时，"the driver must call this function either synchronously or asynchronously"；不调会死锁："If DXGK_POWER_COMPONENT_FLAGS.DriverCompletesFStateTransition has been set but the driver does not call this function, deadlocks might occur." 回调的 IRQL 不高于 DISPATCH [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_completefstatetransition.md]。
- `DxgkCbSetPowerComponentActive`："the active reference count of the component is increased by 1. The Power Management Framework … places the component into a lower F-state only when the reference count becomes zero."；"While calling this function, the display miniport driver might receive a call to the DxgkDdiSetPowerComponentFState function on another execution thread." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_setpowercomponentactive.md]
- `DxgkCbSetPowerComponentIdle`："notify the DirectX graphics kernel subsystem that a power component is no longer needed. After this function returns, the display miniport driver must not change the component's hardware settings."；"Each call to this function must be paired with a call to the DXGKCB_SETPOWERCOMPONENTACTIVE function."；"It can be called at IRQL = DISPATCH_LEVEL only if the component type is DXGK_POWER_COMPONENT_OTHER." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_setpowercomponentidle.md]
- `DxgkDdiSetPowerComponentFState`："When the display miniport driver transitions a power component from the F0 (fully on) state to another F-state, it should save the context needed to later restore the component back to the F0 state."；"The Power Management Framework only transitions a component to or from the F0 state."；死锁提示："To avoid a possible deadlock, do not call the DxgkCbSetPowerComponentActive function until this function has returned." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_setpowercomponentfstate.md]
- `DxgkDdiPowerRuntimeControlRequest`：IRQL 不高于 DISPATCH，可由多个线程同时调用；`STARTED` 之后驱动才能调任何运行时电源函数，`STOPPED` 之后不能再调 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddipowerruntimecontrolrequest.md]。
- 只有两个运行时电源 DDI 能与 `DxgkDdiResetFromTimeout` 同时调用："*DxgkDdiResetFromTimeout* is called synchronously with any other KMD function, except for the runtime power management functions *DxgkDdiSetPowerComponentFState* and *DxgkDdiPowerRuntimeControlRequest*." [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md]。
- `DxgkDdiSetPowerState` 不与其他 DDI 并发调用（`DxgkDdiQueryAdapterInfo` 除外）[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:31-40]；"If the requested state is PowerDeviceD0 (fully on), DxgkDdiSetPowerState restores the device context and places the device in PowerDeviceD0." [参考: ext-src/ms-ddi-pofx-setpowerstate/nc-dispmprt-dxgkddi_set_power_state.md:78]
- 没有 PEP 的平台上系统多久下发一次 F1、是否下发，说明页没有写。

## 组件激活与设备 D 状态

- "Component-level power management can be performed only when a device is in the D0 (fully on) power state. When a device is in the D1 (almost on), D2 (almost off), or D3 power state, the device is inaccessible." [参考: ext-src/ms-ddi-pofx-setpowerstate/component-level-power-management.md:32]
- `PO_FX_FLAG_BLOCKING`："the routine that requests the condition change does not return control to the calling driver until the component hardware completes the transition to the new condition."；阻塞的激活"waits to return until the component completes the transition to the active condition" [参考: ext-src/ms-ddi-pofx-setpowerstate/nf-wdm-pofxactivatecomponent.md:81、:106]。`PO_FX_FLAG_ASYNC_ONLY` 只在 `PoFxActivateComponent` 上有，`DxgkCbSetPowerComponentActive` 没有标志参数。
- 开发板实测：dxgkrnl 的 `DxgkCbSetPowerComponentActive` 经 `PopFxActivateComponent` 进入 `KeWaitForSingleObject`，即以阻塞方式激活。在适配器回 D0 的电源 IRP（`PopIrpWorker` → `DpiFdoSetAdapterPowerState` → `DxgkDdiSetPowerState`）里调它时，组件等设备 D0，D0 等本 IRP 返回，结果是 `DRIVER_POWER_STATE_FAILURE (9f)`，参数 1 为 3（`0x9F_3_DXG_POWER_IRP_TIMEOUT_dxgkrnl!DXGADAPTER::SetPowerComponentActiveCBWorker`）。
- 结论：适配器的电源 IRP 里不调 `DxgkCbSetPowerComponentActive`；需要组件在 F0 的点亮推到 IRP 返回之后（`design.md` 的 DSP-TOP-PWR-D0）。适配器回 D0 之后，系统不会自己把组件带回 F0，组件停在进 D3 之前的 F 状态，直到驱动再取一次引用 [推断]。推断的依据：说明页只写了驱动取引用时组件回 F0，没有写设备回 D0 时组件怎样变化；开发板上 `F0 -> F1 done` 之后经 D3 回 D0，直到蓝屏都没有 F0 请求，但蓝屏发生在回 D0 的电源 IRP 之内，系统在 IRP 返回之后会不会发 F0 没有观察到。驱动的做法不依赖这一条：推迟的点亮总是自己取引用并等"在 F0"。驱动自管的空闲（`VideoRtpm` 为 2）不依赖 F1；显示组件的 F1 只在系统下发时执行。

## VOP2 的窗口电源域

`SYS_CTRL_POWER_CTRL`（代码里记作 `SYS_PD_CTRL`）：偏移 `0x0034`，bit0～3 是 CLUSTER0～3、bit7 是 `PD_ESMART`，写 1 关电 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5352-5580]。

- 关电要 regdone、在下一个帧起点生效：ESMART 与 CLUSTER0～3 写 1 都是断电，并置对应的 regdone 位、在下一个帧开始生效 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5516-5580]。
- 开电立即生效：写 0 都是开电、立即生效，不要 regdone [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5516-5580]。
- CLUSTER0 一位管整个 Cluster 电源域（cluster0/1/2/3 都在内）[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5572-5580]。
- bit5、bit6 是 DSC_8K、DSC_4K 的电源域，关开都立即生效；bit31:24 是 reserved [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5356-5536]。瑞芯微内核寄存器表里的 `pd_off_imd`（bit31）在驱动里没有用到，本驱动不用 [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:6934]。
- 读回是生效值：开发板实测在全部端口待机时写 `0x72`～`0xFF`，`SYS_PD_CTRL` 读回一直是 `0x00000070`。

瑞芯微内核的关开时机 [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c]：

- 关窗时放电源域引用（`vop2_win_disable`，第 2592～2597 行），引用归零且 `vop2_power_domain_can_off_by_vsync` 成立（域所挂的 VP 在 `active_vp_mask` 里，第 2303～2316 行）才写关电位（第 2415～2446 行）。注释："the turn off operation(which is take effect by vsync) will never take effect"（模块没挂在活动的 VP 上时）。
- 开电先等上一次关电完成，再写 0，再等状态位为开（`vop2_power_domain_on`，第 2372～2385 行）；父域先取（`vop2_power_domain_get`，第 2400～2413 行）。两种等待的上限都是 50 ms（`readx_poll_timeout_atomic`，第 2347～2370 行）。
- rk3588 的 `PD_ESMART` 不动态开关（`vop2_ignore_dynamic_control_sub_pd`，第 2470～2494 行），启用时打开并常开（第 5444～5462 行）。
- 窗口的归属：`OVL_PORT_SEL`（`0x0608`）的 bit17:16、bit19:18、bit21:20、bit23:22 是 Cluster0～3 所挂的 VP 号（字段序号与 `driver/dispout_regs.h` 窗口表的 `PortOffset` 相同）。开发板实测 `0xa5a47738`：Cluster0 挂 VP0、Cluster1 挂 VP1、Cluster2 与 Cluster3 挂 VP2。
- 子域与父域的层级（结论：子域可以在父域开着时单独关；父域只能在子域都关了之后关）：
  - TRM：CLUSTER1～3 各有自己的关电位，CLUSTER0 一位管整个 Cluster 电源域（cluster0/1/2/3 都在内）[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5542-5580]。TRM 没有写父域开着时能不能单独关子域，也没有写子域开着时关父域的结果。
  - 参考：CLUSTER1～3 的 `parent_id` 是 CLUSTER0 [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:5864-5890]；开子域之前先取父域（`vop2_power_domain_get`，第 2400～2413 行），放子域之后再放父域；父域的引用数含子域，父域因此只在子域与 Cluster0 自己的窗口都放掉之后才关；子域引用归零就单独关（`vop2_power_domain_put`，第 2415～2446 行）。注释："the parent power domain must be enabled before child power domain is on."（第 2419～2422 行）。
  - 开发板实测 `SYS_STATUS0` `0x0000fe02`：Cluster1～3 已关、Cluster0 开着，子域单独关有效。
- 全部 VP 停用、整个 VOP2 断电（`PD_VOP`）之前，`vop2_power_off_all_pd` 把仍开着的域关掉：暂时让一个 VP 退出待机出缺省时序产生帧起点，写关电位与该 VP 的 `cfg_done`，等关，再进待机（第 5638～5779 行）。注释："We must power down all internal PD of VOP before we power down the global PD_VOP."。本驱动不断 `PD_VOP`，不做这一步。

状态在 `SYS_CTRL_STATUS0`：偏移 `0x0060`，bit8～11 是 CLUSTER0～3、bit15 是 Esmart1～3 的状态，1 = 断电 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6063-6135]。

- CLUSTER0 是父域：开 CLUSTER1～3 之前先开它，因此关时最后关、开时最先开 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:5855-5863]；同一结论见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)的"窗口电源域"一节。
- ESMART0 没有电源域；ESMART1～3 共用 `PD_ESMART`。
- `PD_ESMART` 上电"maybe have 4 us delay, this will lead to POST_BUF_EMPTY" [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2478]。本驱动在开电的最后一位之后等 5 µs。
- 四个 Cluster 域全关时 `SYS_STATUS0 & 0x0F00` = `0x0F00`；五位全关时 `SYS_PD_CTRL` = `0x8F`、`SYS_STATUS0 & 0x8F00` = `0x8F00`。本驱动的关电一笔是读回值 | 要关的位（逐域判定，见 [design.md](design.md) 的"窗口电源域的关与开"；`ESMART` 位清 0）；开电五笔从五位全关起是 `0x8E` → `0x8C` → `0x88` → `0x80` → `0x00`。
- Linux 在 VOP2 启用时把这五位全清（全开）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:863-872]（`rk3588_vop2_power_domain_enable_all`）；瑞芯微内核在最后一个口停用时把五位全关 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:6241]。

## 硬件块与电源域的归属

| 块 | 是否在窗口电源域里 | 依据 |
|---|---|---|
| Cluster 与 Esmart 窗口块（`0xFDD91000` 起的窗口寄存器） | 是。Cluster 域关着或正在关开时不读也不写 | 开发板实测：读 Cluster1～3 块会使整机停止响应（开发板手册） |
| VP 块（时序、`DSP_CTRL`、`LINE_FLAG`） | 否 | `SYS_STATUS0` 的电源位只覆盖窗口域；关域之前的核对读 `DSP_CTRL` 正常 |
| `SYS_CTRL` 块（`SYS_PD_CTRL`、`SYS_STATUS0`、`CFG_DONE`） | 否 | 同上；关电与开电的轮询靠它 |
| 中断寄存器 | 否 | 同上；F1 期间中断仍然到来 |
| HDMI 控制器与 PHY | 不在 VOP2 里，由显示器电源模块在关停时置复位 | [显示器电源](../../monitors/monitor-power/README.md) |

## 开发板读数

| 读数 | 值 | 说明 |
|---|---|---|
| `SYS_PD_CTRL`（`0x034`） | `0x00000000` | 五位全开 |
| `SYS_STATUS0`（`0x060`） | `0x00001002` | bit8～11 与 bit15 都是 0，与上一行一致 |
| 全部端口待机后在 F1 里逐位写关电位（第一次） | `SYS_PD_CTRL` 读回一直 `0x00000070`，`SYS_STATUS0` `0x00007002` | 写入 `0x72`～`0xFF`，五位各轮询 1 ms 超时：没有帧起点，关电不生效 |
| 同上（第二次） | `SYS_PD_CTRL` `0x000000FE`，`SYS_STATUS0` `0x0000FE02` | 只有 CLUSTER0 超时；Cluster1～3 与 Esmart 已关、父域 CLUSTER0 开着 |

只有第一个口出图时取的读数。

## F1 的两个时间

F1 的 `TransitionLatency` 与 `ResidencyRequirement` 取"一次完整唤醒的上限的 2 倍"与"1 s"：1.2 s 与 1 s。限制：关闭与唤醒的时长没有开发板实测。一次完整唤醒指第一个口换模式六步加第二个口点亮。
