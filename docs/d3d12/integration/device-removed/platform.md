# 设备移除的外部规则

本文件写 GPU 复位之后 D3D12 用户态驱动面对的外部规则：何时复位、复位多久与范围、旧设备与栅栏的状态、应用经 API 看到什么、显存类回调与经回调传输的内核调用返回什么码、驱动可以经 `pfnSetErrorCb` 报告什么、运行时与内核各自负责什么、设备移除之后运行时仍调用哪些入口、硬件调度与软件调度的差别，以及与 D3D11 前端的对照。

依据来自 WDK 与 SDK 头文件、微软的 TDR 说明页、本项目的 GPU 内核驱动文档与 D3D11 前端文档。每条按"系统的行为、对驱动的要求、依据"写，并标出判定：

- `原文`：资料直接写明，句中引一两句英文原文。开发板上的取值同样写在这一类，括号内写"开发板实测"与取值。
- `推断`：资料没有直接写明，"依据"一列写推断链。
- `没有依据`：查过的资料里都没有，"依据"一列写查过的文件与搜过的词。

本模块怎么做见 [design.md](design.md)，电脑上的检查见 [testing.md](testing.md)。

## GPU 复位之后用户态驱动看到什么

### 复位条件、时长与范围

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 1 | 触发条件 | 当 GPU 在时限内没有完成当前任务、也没有响应抢占请求时，GPU 调度器判为停止响应并进入超时检测与恢复。 | 无需用户态驱动判断；驱动按复位流程应答。 | "The GPU scheduler ... detects when the GPU takes more than the permitted amount of time to execute a particular task. ... The default timeout period in Windows is two seconds."（微软 TDR 说明页 `timeout-detection-and-recovery.md` 第 43 行，去掉 HTML 标记） | 原文 |
| 1 | 时长 | 缺省判超时为 2 秒；驱动必须在 `TdrDdiDelay` 内离开 DDI，缺省 5 秒，超时蓝屏 0x116。 | 复位路径的等待合计要小于 5 秒。 | 同文件第 43 行；"ValueData : Number of seconds to leave the driver. The default value is 5 seconds."（`tdr-registry-keys.md` 第 72 行） | 原文 |
| 1 | 本板的时长 | 提交到复位约 2.0～2.2 秒；`ResetFromTimeout` 4.6～21.1 ms，`RestartFromTimeout` 22.9～40.5 ms；单引擎复位每次返回失败并升级为整卡复位。 | 用户态在复位期间不提交也能继续；没有需要用户态驱动做的事。 | 开发板实测（[TDR 的外部规则与开发板上时序](../../../kmd/recovery/tdr/platform.md)第 4 节表） | 原文 |
| 1 | 复位范围 | 整卡复位时显卡停止响应：显存管理器清除全部显存分配，内核驱动复位硬件，桌面重画。 | 整卡复位之后显存里的内容不再有效。 | "The video memory manager ... purges all allocations from video memory. The display miniport driver resets the GPU hardware state."（`timeout-detection-and-recovery.md` 第 55 行）；复位返回时 GPU 不得再读写内存："guarantees that the GPU is not writing or reading any memory by the time that *DxgkDdiResetFromTimeout* returns"（`nc-d3dkmddi-dxgkddi_resetfromtimeout.md` 第 48 行） | 原文 |
| 1 | 一直不复位的设置 | `TdrLevel` 取 0 时关闭超时检测，GPU 停止响应也不会复位。 | 测试挂死画面之前先确认 `TdrLevel` 为 3，否则画面一直不恢复。 | "TdrLevelOff (0) | Detection disabled"（`tdr-registry-keys.md` 第 48 行） | 原文 |
| 1 | 一直不复位的另一种情形 | 命令流一直能被抢占、从不前进时不判超时。 | 要触发复位，必须有人持续提交并让系统看到进展。 | "By default, the OS bug-checks the computer on the sixth (or more) GPU hang ... within one (1) minute."（`timeout-detection-and-recovery.md` 第 37 行）；本驱动每次抢占都按 [进展与抢占](../../../external/dxgkrnl/tdr.md)一节应答，抢占完成计入进展 | 原文 |
| 1 | 本板的抢占与超时 | 桌面静止时 2234 ms 判超时；开着任务管理器时 10 秒不判（`preempt` 144 增至 156、`reset_engine=0`）。 | 挂死画面在开着别的 3D 程序时可能一直不复位。 | 开发板实测（[进展与抢占](../../../external/dxgkrnl/tdr.md)一节的开发板上对照） | 原文 |

### 复位之后的旧设备、上下文与栅栏

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 2 | 旧设备句柄 | 复位之后复位前打开的上下文全部判为丢失，旧设备句柄失效：再调用返回 `0xC00002B6`（`STATUS_DEVICE_REMOVED`）。 | 用户态按设备丢失处理并重开设备；不继续使用旧句柄。 | 开发板实测：复位前打开的 `hDevice` 全部返回 `0xC00002B6`（[TDR 的阶段](../../../external/dxgkrnl/tdr.md)一节、[TDR 的外部规则与开发板上时序](../../../kmd/recovery/tdr/platform.md)第 4 节） | 原文 |
| 2 | 上下文 | 内核驱动把复位前打开的每个组置为终止，复位后全部为 `DEAD`，等系统调用 `DestroyContext`；期间仍会调 `DestroyContext` 一类入口。 | 用户态入口要能处理"设备正在复位、上下文已作废"的状态。 | 本驱动的处理见 [TDR 的上下文与 fence](../../../kmd/recovery/tdr/design.md)一节；"`ResetEngine` 与 `ResetFromTimeout` 之间仍放行 `DestroyContext` 等 DDI"（[期间仍会来的调用](../../../external/dxgkrnl/tdr.md)一节，开发板实测两次 TDR 的窗口里都调过） | 原文 |
| 2 | 监视栅栏 | 系统把被复位上下文的监视栅栏信号到最大值 `UINT64_MAX`；建对象时置了 `NoSignalMaxValueOnTdr` 的除外。 | 读到 `UINT64_MAX` 就按设备丢失处理，不当作"栅栏已到点、结果可用"。 | "When set, instructs the GPU scheduler to bypass signaling of the monitored fence to the maximum value when the device is affected by the GPU reset."（`shared/d3dukmdt.h` 第 1786～1788 行，`[SDK: shared/d3dukmdt.h:1788]`） | 原文 |
| 2 | 应用侧看到的栅栏 | 设备移除之后，应用读到的栅栏值同样是 `UINT64_MAX`。 | 驱动不做额外处理：栅栏由运行时建与推进。 | "If the device has been removed, the return value will be **UINT64_MAX**."（`nf-d3d12-id3d12fence-getcompletedvalue.md` 第 61 行）；"device removal causes all fences to be signaled to that value"（`nf-d3d12-id3d12device-getdeviceremovedreason.md` 第 50 行） | 原文 |
| 2 | CPU 等待的结果 | 整卡复位要求各节点的最后完成栅栏推进到最后提交的栅栏，因此复位前交出的提交在等待方看来全部完成；实际是否执行过不确定。 | 等待返回不等于结果有效：复位后按设备丢失处理，不采信等待期间读到的结果。 | "For adapter-wide reset, the last completed fence ID on all nodes should be advanced to the last submitted fence ID at the time of the reset."（`tdr-changes-in-windows-8.md` 第 79 行）；开发板实测：复位后各上下文的监视栅栏读到饱和值 | 原文 |
| 2 | 分页包 | 带 `Flags.Resubmission` 的分页包在复位后按原栅栏重放；本驱动不补报也不重放本模块的分页包，系统把被丢弃的分页包升级成整卡复位。 | 用户态驱动的驻留、让出与收回没有分页包，不受这条影响。 | [fence 契约](../../../external/dxgkrnl/tdr.md)一节；[TDR 的上下文与 fence](../../../kmd/recovery/tdr/design.md)一节的最后一条 | 原文 |

### 应用经 API 看到什么

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 3 | 栅栏值 | 设备移除之后，应用的 `ID3D12Fence::GetCompletedValue` 返回 `UINT64_MAX`，所有等待中的事件也因此被完成。 | 驱动不需要自己把栅栏推到最大值。 | "device removal causes all fences to be signaled to that value (which also implies completing all events waited on, because they'll all be less than **UINT64_MAX**)"（`nf-d3d12-id3d12device-getdeviceremovedreason.md` 第 50 行） | 原文 |
| 3 | 移除原因 | `ID3D12Device::GetDeviceRemovedReason` 在设备已移除时返回原因，未移除时返回 `S_OK`。 | 驱动不写这个原因；它由运行时的设备丢失路径决定。 | "Gets the reason that the device was removed, or **S_OK** if the device isn't removed."（同文件第 50 行） | 原文 |
| 3 | 移除原因的取值范围 | 应用可能读到的值是 `DXGI_ERROR_DEVICE_REMOVED`（0x887A0005）、`_HUNG`（0x887A0006）、`_RESET`（0x887A0007）与 `_DRIVER_INTERNAL_ERROR`（0x887A0020）四个 DXGI 码；本板 D3D10 用户态驱动读到的移除原因是 `0x887A0006`。 | 驱动侧只认识属移除的五个码（四个 DXGI 码与 `D3DDDIERR_DEVICEREMOVED`）；其余码按普通失败处理，不置移除标志。 | `DXGI_ERROR_DEVICE_REMOVED`（0x887A0005）、`_HUNG`（0x887A0006）、`_RESET`（0x887A0007）、`_DRIVER_INTERNAL_ERROR`（0x887A0020）见 `[SDK: shared/winerror.h:59387、59396、59406、59444]`；开发板实测的 `0x887A0006` 见 [D3D 运行时的规则](../../../d3d-umd/gallium/device-lost/platform.md)"dwm 与程序"表 | 原文 |
| 3 | DRED 设置何时生效 | DRED 的设置在建设备之前完成；建设备之后再改设置不保证生效。 | 驱动不读写 DRED 的开关。 | "You should configure all DRED settings before you create a Direct3D 12 device."（`nn-d3d12-id3d12deviceremovedextendeddatasettings.md` 第 51 行） | 原文 |
| 3 | DRED 何时可取 | 设备未处于移除状态时取不到自动面包屑；未开启自动面包屑时同样取不到。 | 承载面包屑的资源要在设备移除之后仍能读，驱动须支持 `D3D12_FEATURE_EXISTING_HEAPS`；本驱动的现状见[DRED 的外部规则](../dred/platform.md)。 | "Returns **DXGI_ERROR_NOT_CURRENTLY_AVAILABLE** if the device is *not* in a removed state. Returns **DXGI_ERROR_UNSUPPORTED** if auto-breadcrumbs have not been enabled"（`nf-d3d12-id3d12deviceremovedextendeddata-getautobreadcrumbsoutput.md` 第 62 行） | 原文 |
| 3 | 面包屑的计数规则 | `pLastBreadcrumbValue` 是已完成的面包屑条数，最后一个完成的操作在 `pLastBreadcrumbValue - 1`。 | 驱动侧只能保证"每个绘制或复制操作的前后都有一条立即写入的标记"，其余由运行时记录。 | "*pLastBreadcrumbValue* ... the number of *pCommandHistory* breadcrumbs ops completed. As such, the last successfully completed breadcrumb op is at index `(*pLastBreadcrumbValue - 1)`"（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 84 行） | 原文 |

### 显存类回调返回什么码

七个回调是前端直调的显存类入口：`pfnAllocateCb`、`pfnDeallocateCb`、`pfnMakeResidentCb`、`pfnEvictCb`、`pfnOfferAllocationsCb`、`pfnReclaimAllocations2Cb`，以及设备回调表里同步收回的 `pfnReclaimAllocationsCb`（没有运行时分页队列时使用）。

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 4 | 原型与 SAL | 七个回调都返回 `HRESULT`，都带 `_Check_return_`：返回值必须被检查。 | 每个调用点都要读返回值，不能忽略。 | `typedef _Check_return_ HRESULT (APIENTRY CALLBACK *PFND3DDDI_ALLOCATECB)( _In_ HANDLE hDevice, _Inout_ D3DDDICB_ALLOCATE*)` 等七处，见 `[SDK: um/d3dumddi.h:4303-4306、4356-4359、4371-4374、4421-4425]` | 原文 |
| 4 | 各回调的返回值一节 | 资料没有写明设备移除之后这七个回调各返回什么码。 | 驱动按返回值是否属移除处理；不属移除的码按各自入口的失败处理。 | 本地的 WDK DDI 参考副本 `ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dumddi/` 只有 `ne-d3dumddi-d3dddi_multiplane_overlay_ycbcr_flags.md` 一个文件，七个回调的说明页都不在；按原型名搜过 `pfnd3dddi_allocatecb`、`pfnd3dddi_deallocatecb`、`pfnd3dddi_makeresidentcb`、`pfnd3dddi_evictcb`、`pfnd3dddi_offerallocationscb`、`pfnd3dddi_reclaimallocations`、`pfnd3dddi_reclaimallocations2`，`display/` 目录搜过 `device removed`、`DEVICEREMOVED`，都没有返回值一节。 | 没有依据 |
| 4 | 本驱动已观测到的原始码 | 内存不足回 `0x8007000E`（`E_OUTOFMEMORY`），设备移除回 `0x887A0005`（`DXGI_ERROR_DEVICE_REMOVED`）；这两个码在开发板日志里出现过。 | 兑换算表把这两个码分开处理：前者不算移除，后者算。 | 开发板实测的两个原始码见 [驻留与逐出的单测](../../memory/residency/testing.md)"回调的返回值"一行与 `pan_wddm_xport_d3d12_test.c` 第 6 组注释 | 原文 |
| 4 | 同步收回的特殊之处 | `pfnReclaimAllocationsCb`（设备回调表，没有分页队列与分页栅栏）返回时内容已经换入，只有成功码算受理；`E_PENDING` 按失败处理。 | 这一路失败时不清已让出位、不改栅栏值，调用方按"仍已让出"处理。 | `d3d12_residency.c` 的 `d3d12_residency_reclaim_impl`；[驻留与逐出](../../memory/residency/README.md) | 原文 |

### 经回调传输的内核调用返回什么

建拆分配、映射、提交与 Escape 由 kmod 经回调传输发出（`pan_wddm_xport_d3d12.c`），用户态驱动看到的是折算后的 `NTSTATUS`。

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 5 | 设备移除之后内核调用回什么 | 共享 kmod 路径：设备移除之后，建拆分配、映射、提交与 Escape 都返回 `STATUS_DEVICE_REMOVED`（`0xC00002B6`），开发板上证据来自 D3D11 一侧；同一进程里新建的设备不受影响：每台 D3D12 设备各建一份 kmod 设备，新设备从干净的 kmod 设备起。 | kmod 把第一次 `STATUS_DEVICE_REMOVED` 记成"设备已移除"，此后该设备上的各入口按移除处理，不再提交。 | 内核侧事实：旧 `hDevice` 再调用返回 `0xC00002B6`（[TDR 的阶段](../../../external/dxgkrnl/tdr.md)一节、[TDR 的上下文与 fence](../../../kmd/recovery/tdr/design.md)一节）；kmod 经 `pan_wddm_kmod_note_nt` 置标志（`pan_wddm_kmod_priv.h`）；新建设备从干净的 kmod 设备起见 [建拆次序与所有权](../../backend/device-mode/design.md)一节第 1 步。经 D3D12 回调传输的同一返回码见下一条。 | 原文 |
| 5 | kmod 怎样置标志 | 设备级的内核调用一律经 `PAN_WDDM_CALL` 发出，结果在 `pan_wddm_kmod_note_nt` 里过一遍：`STATUS_DEVICE_REMOVED` 置移除标志，`STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（`0xC01E0200`）置错误态标志。 | 已置位的设备上任何失败都按移除处理（`pan_wddm_kmod_nt_on_removed`）；释放类调用按已完成处理（`pan_wddm_kmod_removed_release`）。 | 同上两处注释与 `pan_wddm_kmod_priv.h` 的三个函数 | 原文 |
| 5 | D3D12 的折算 | 经核心层回调的入口按本传输的折算表（`d12_hr_to_nt`），经设备回调表的入口按回调传输的折算表（`rt_hr_to_nt`），两张表对下列码的折算相同：`D3DDDIERR_DEVICEREMOVED` 与 `DXGI_ERROR_DEVICE_REMOVED`、`DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET`、`DXGI_ERROR_DRIVER_INTERNAL_ERROR` 五个移除码折成 `STATUS_DEVICE_REMOVED`；`E_OUTOFMEMORY` 折成 `STATUS_NO_MEMORY`（`0xC0000017`），`D3DDDIERR_OUTOFVIDEOMEMORY` 折成 `STATUS_GRAPHICS_NO_VIDEO_MEMORY`（`0xC01E0100`）；表外的失败折成 `STATUS_UNSUCCESSFUL` 并写一行原始码。两张表仍有两处不同：核心层一侧对四个 DXGI 移除码写一行原始码，设备回调一侧不写；预留 GPU 地址的入口在设备回调一侧把表外的码按原始 `HRESULT` 交回。 | 内存不足折成内存不足的码，kmod 的提交与分配路径按 `-ENOMEM` 处理，不当成设备移除上报。表外的失败仍合成 `STATUS_UNSUCCESSFUL`，执行过与没执行过的失败合在一起，用户态驱动不能只凭 `NTSTATUS` 判断是否移除；本驱动另用 `device_lost` 查询与回调返回值补上。 | `d12_hr_to_nt` 与 `rt_hr_to_nt` 两张表见 [返回码折算](../../backend/transport/design.md)一节；原始码的观测见 `pan_wddm_xport_d3d12_test.c` 第 6 组 | 原文 |
| 5 | D3D12 的同一返回码 | 经 D3D12 回调传输获得的"设备已移除"没有在开发板上观测到：`d3d12probe -hang` 让两台设备先后移除（一次单引擎复位、一次整卡复位），驱动日志没有回调传输写出的原始返回码行；两台设备分别由拆队列前的等待（`VkResult -4`）与后端的 `device_lost` 查询判为移除。 | 本模块按五个移除码与 `device_lost` 查询判移除，不依赖这一条。 | [已确认与未确认](../../backend/transport/platform.md)最后一行写"D3D12 的同一返回码未观测"。在 D3D12 回调传输的代码与 WDK 头里搜过 `device removed`、`DEVICEREMOVED`、`STATUS_DEVICE_REMOVED`、`D3DDDIERR_DEVICEREMOVED`，都没有写到这条。 | 没有依据 |

### 驱动可以报告的码与次数

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 6 | 报告次数 | 一次 DDI 调用里可以报告多次。 | 同一原因只报一次；重复报告不改变结果。 | "A user-mode display driver can call **pfnSetErrorCb** many times for each driver invocation."（`nc-d3d10umddi-pfnd3d10ddi_seterror_cb.md` 第 62 行附近的 Remarks） | 原文 |
| 6 | 报告了不允许的码 | 运行时把这次报告判为驱动关键错误：先写 Dr. Watson 记录，再有意移除设备，模拟收到 `D3DDDIERR_DEVICEREMOVED` 的情形。 | 仅报告该入口那一类允许的码；报告不允许的码等于让运行时移除设备。 | "If the Direct3D runtime determines that an error condition is critical, it will first take action by logging the error with Dr. Watson ... The runtime will then lose the device on purpose, thereby emulating the scenario of receiving the D3DDDIERR\_DEVICEREMOVED error code."（`handling-errors.md` 第 17 行） | 原文 |
| 6 | 没有错误的一类 | 属于 `NoErrors` 一类的入口，任何报告都算关键错误，连 `D3DDDIERR_DEVICEREMOVED` 也不例外。 | 销毁类入口不调用 `pfnSetErrorCb`。 | "The driver should not encounter any errors, including D3DDDIERR_DEVICEREMOVED. The runtime will determine that any call to **pfnSetErrorCb** is critical."（`handling-errors.md` 第 37 行） | 原文 |
| 6 | 只允许移除码的一类 | 属于 `AllowDeviceRemoved` 一类的入口，除 `D3DDDIERR_DEVICEREMOVED` 以外的报告都算关键错误；设备已移除时驱动不必报告移除。 | 这类入口只在真移除时报告移除码。 | "The driver should not encounter any errors, except for D3DDDIERR_DEVICEREMOVED. The runtime will determine that any call to **pfnSetErrorCb** that does not pass D3DDDIERR_DEVICEREMOVED is critical. The driver is not required to return DEVICEREMOVED if the device has been removed."（`handling-errors.md` 第 41 行） | 原文 |
| 6 | 允许内存不足的一类 | 属于 `AllowOutOfMemory` 一类的入口可以报告 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`，其余码算关键错误。 | 提交入口只报这两个码。 | "Therefore, the driver can pass E_OUTOFMEMORY and D3DDDIERR_DEVICEREMOVED through **pfnSetErrorCb**. The runtime will determine that any other error codes are critical."（`handling-errors.md` 第 45 行） | 原文 |
| 6 | 提交入口属于哪一类 | `PFND3D12DDI_EXECUTECOMMANDLISTS` 的说明页没有返回值或错误码一节；按它返回 `VOID`、且可能因内存不足失败，归入 `AllowOutOfMemory` 一类。 | 前端提交只报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` 两种，与现有实现一致。 | 说明页 `nc-d3d12umddi-pfnd3d12ddi_executecommandlists.md` 只有参数与 `-remarks` 空节；归类的推断链：报告经 `pfnSetErrorCb` → 类别按入口在说明页里写 → 该页没有写 → 按 `VOID` 返回与内存不足的可能取 `AllowOutOfMemory`；本驱动与微软示例的取舍见 `d3d12_queue.c` 的 `report_error` | 推断 |
| 6 | 其余入口属于哪一类 | 每个入口属于哪一类由说明页写明；D3D12 一侧的多数说明页没有这一节。 | 其它模块经 `pfnSetErrorCb` 报告的码不置移除标志，本模块不改这些入口。 | 本地的 `ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/` 按 `pfnd3d12ddi_seterror` 搜没有说明页，按 `SetErrorCb` 搜只在 `d3d10umddi` 与 `display/` 的 `handling-errors.md` 里有。 | 没有依据 |

- 本驱动现在的做法：设备移除之后，每台设备至多经 `pfnSetErrorCb` 报告一次 `D3DDDIERR_DEVICEREMOVED`；之后的提交整批丢弃并计数，不再报告。这符合"一次 DDI 调用可以报告多次"的许可，也符合 `AllowDeviceRemoved` 一类"设备已移除时驱动不必报"的写法。依据：`d3d12_queue.c` 的 `report_removed`、`d3d12_device.c` 的 `d3d12_device_claim_removed_report`。

### 运行时与内核各自负责什么

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 7 | 栅栏 | 栅栏由运行时创建与使用：GPU 侧的信号与等待由运行时在队列的上下文上发出，CPU 等待与时钟校准由运行时经内核完成。 | 驱动仅保存运行时给的两个 GPU 地址与标志，并在队列上校验句柄；不建内核对象。 | `d3d12_fence.h` 文件头；[栅栏](../../queues/fences/README.md) | 原文 |
| 7 | 分页栅栏的等待 | 驻留与收回的分页栅栏属于运行时的分页队列：驱动把栅栏值与等待位交还运行时，由运行时等待。 | 驱动不另等分页栅栏；`E_PENDING` 时把等待位置 1。 | `d3d12_residency.c` 文件头与 `WaitMask` 的写法（`d3d12_residency_reclaim_impl`、`pfnReclaimResources`） | 原文 |
| 7 | 移除原因 | 应用读到的移除原因由运行时决定；驱动没有把它写进 API 的入口。 | 驱动仅按移除状态改变自己的行为，不改移除原因。 | 应用一侧见[应用经 API 看到什么](#应用经%20API%20看到什么)一节；驱动一侧没有写入原因的入口：`struct d3d12_device` 的字段与各入口的参数里都没有这个值（`d3d12_device.h`） | 推断 |
| 7 | DRED 面包屑 | 运行时为每个图形命令列表建一个 `D3D12_AUTO_BREADCRUMB_NODE`，设备移除被检出后把这些节点串成链表交给应用。承载面包屑的资源须位于系统内存并在设备移除之后保留。 | 驱动只保证立即写入的标记按时序发出；面包屑的条数与取值由运行时记录，缓冲的后备内存要求驱动支持 `D3D12_FEATURE_EXISTING_HEAPS`（[DRED 的外部规则](../dred/platform.md)）。 | "The Direct3D 12 runtime creates one of these for each graphics command list, and tracks them in the command allocator associated with the list."（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行）；驱动的标记见 `d3d12_cmd_copy.c` 的 `d3d12_cmd_list_write_buffer_immediate` | 原文 |

### 设备移除之后仍会来的调用

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 8 | 运行时是否仍调提交与建对象入口 | 资料没有规定设备移除之后运行时的调用清单。开发板实测：运行时报出移除之后，应用在旧队列上再提交两次，两次都返回到应用、进程仍在运行，但运行时没有把这两批交给驱动的提交入口（驱动拆设备时的汇总行写"0 batch(es) dropped"，没有丢弃行）。 | 提交入口仍要能处理"设备已移除"：运行时在移除被报出之前交来的批次、以及别的调用方式下交来的批次，同样丢弃并按约定报告；建对象不额外失败。 | `display/` 目录按 `device removed`、`DEVICEREMOVED` 搜过，命中的只有 `handling-errors.md`（报告码的类别）与 `access-to-non-resident-allocation.md`（页错误置错设备），都不写调用清单。开发板上 `d3d12probe -hang`：`submit_after_removed` 一步 `alive=1 submissions=2 reason=0x887a0006`；同一进程两台旧设备的拆除行都是 `0 batch(es) dropped, 0 error report(s) suppressed` | 原文（提交入口一项为开发板实测）；建对象一项没有依据 |
| 8 | 可推断的一侧 | `AllowDeviceRemoved` 一类写明"设备已移除时驱动不必返回 DEVICEREMOVED"，说明运行时在移除之后仍会调用驱动入口。 | 移除之后的入口按"状态已知、不再动作"处理。 | 推断链：说明写"驱动不必在设备已移除时报告移除码"（`handling-errors.md` 第 41 行）→ 若移除之后不再调入口，这句没有意义 → 运行时仍会调，只是不强制报码；结论与取舍见 [失败时的行为](../../queues/submission/design.md)一节。提交入口一项与开发板实测不符（上一行），这条推断只对其余入口成立 | 推断 |

- 本驱动现在的做法：提交入口在设备已移除时整批丢弃、每台设备至多报告一次；建对象的入口仍然走现有规则，不额外失败；销毁类入口不调 `pfnSetErrorCb`；着色器缓存与管线库在移除之后仍然工作（查缓存、存缓存、从管线库换用），缓存回调的失败按未命中处理，不参与置位。依据：`d3d12_queue.c` 的 `d3d12_queue_execute_command_lists` 与 `d3d12_queue_destroy`；`d3d12_shader_cache.c`。

## 硬件调度与软件调度

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 9 | 先走哪条路 | 置了 `SupportPerEngineTDR` 的驱动先收单引擎复位；复位返回失败时系统改用整卡复位，TDR 类型记 9。 | 本驱动的单引擎复位可以成功，此时不整卡复位，只有出故障的设备收到移除；两次单引擎复位之间不设最小间隔，相隔几秒的两次挂死都按单引擎复位处理。复位核心的固件检查（PING、受害组的 `TERMINATE` 应答）不通过时内核驱动返回失败，系统升级为整卡复位。用户态不能假设每次超时都整卡复位。 | "If the GPU scheduler receives a failure status code, it performs an adapter-wide reset and restart operation"（`tdr-changes-in-windows-8.md` 第 107 行）；"TdrEngineTimeoutPromotedToAdapterReset = 9"（同文件第 109 行）；开发板实测（单引擎复位返回失败之后）：`W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (engine faulted (reason 1)): escalate to adapter reset`，随后 `I ddi: ResetFromTimeout -> 0x00000000`（[上下文挂起恢复与引擎复位 › 设计](../../../kmd/hw-scheduling/suspend-reset/design.md)） | 原文 |
| 9 | 单引擎复位成功时的范围 | 只有最后完成到最后中止的栅栏之间有包的设备被置成错误态；没有包在里面的设备不受影响。涉及分页包时升级整卡复位，被那个分页包引用分配的设备一并置错，系统设备本身不置错。 | 硬件调度下同一次超时可能只有故障的那个设备丢失；用户态不能假设整卡都丢了。 | "All devices that own allocations referenced by that paging packet are put in the error state as well. The system device itself isn't put into the error state, and it resumes execution after the reset is complete."（`tdr-changes-in-windows-8.md` 第 96 行）；单节点驱动只上报自己的节点（[单引擎复位](../../../external/dxgkrnl/tdr.md)一节） | 原文 |
| 9 | 硬件调度下多做的两件事 | 单引擎复位之前逐个硬件队列读栅栏现场；对本次终止的每个组，有硬件上下文时调 `DxgkCbInvalidateHwContext`。 | 用户态驱动看不到这两步；它看到的结果与软件调度相同：上下文作废、栅栏不再到点。 | [上下文挂起恢复与引擎复位](../../../kmd/hw-scheduling/suspend-reset/README.md)的职责一节；`DxgkCbInvalidateHwContext` 见 `[SDK: shared/d3dkmddi.h:8315-8319]` | 原文 |
| 9 | 清理期的提交 | 整卡复位的清理期（`ResetFromTimeout` 返回到 `RestartFromTimeout`）提交只入队、不推入；无组队列的提交仍然执行。 | 用户态看到的差别：提交被受理，结果到得比平时晚；此时按设备丢失处理，不等待。 | 本驱动的处理见 [上下文挂起恢复与引擎复位](../../../kmd/hw-scheduling/suspend-reset/README.md)职责一节最后几条 | 原文 |
| 9 | 硬件调度下的整卡复位曾无法恢复 | 系统在复位之后没有调用 `RestartFromTimeout`，之后整机重启停止响应；这一情形已修正。 | 无。 | [现象、原因与处理](../../../kmd/hw-scheduling/suspend-reset/troubleshooting.md)一节的最后一行 | 原文 |
| 9 | D3D12 的挂死着色器在硬件调度下 | 没有开发板数据。 | 不能在硬件调度下假设与软件调度相同的时序。 | 软件调度下的挂死与复位都有开发板数据（[TDR 的外部规则与开发板上时序](../../../kmd/recovery/tdr/platform.md)第 4 节）；硬件调度下 `HwSch` = 2 只验过引擎故障注入后的引擎恢复。在 `docs/kmd/hw-scheduling/`、`docs/kmd/recovery/` 与 WDK 的 `display/` 里搜过 `HwSch`、`ResetHwEngine`、`ResumeHwEngine`、`RestartFromTimeout`、`D3D12`，没有 D3D12 挂死着色器在硬件调度下的数据。 | 没有依据 |

硬件调度的开关与查法见 [开关 HwSch](../../../kmd/hw-scheduling/suspend-reset/README.md)一节：`Parameters` 下的 `REG_DWORD`，缺省没有这个值，`HwSch` = 2 时这一次加载按 1 打开并写回 0。

## 与 D3D11 前端的对照

D3D11 前端的检测链、粘滞位与补查栅栏写在 [设备丢失的设计](../../../d3d-umd/gallium/device-lost/design.md)，下面只写 D3D12 前端能否按原样使用。

判定一列写"能否照搬"一列的结论：D3D12 一侧与 D3D11 做法相同、两侧都能在文档或代码里直接读到的写 `原文`；部分照搬、不能照搬与改换上限或判据的取舍写 `推断`。

| 做法 | D3D11 前端 | D3D12 前端 | 能否照搬 | 依据 | 判定 |
|---|---|---|---|---|---|
| 置位来源 | 两条：提交或 GPU 等、GPU 信号失败后查询组状态；等栅栏得到 `-ENODEV`。 | 四条：提交入口报告移除码；七个显存类回调返回移除码；后端 `device_lost` 查询为真；拆队列返回移除或等待超时。 | 部分照搬：置位来源的写法照搬，"查询组状态"换成"查回调返回值与后端状态"。 | [检测链](../../../d3d-umd/gallium/device-lost/design.md)一节 | 推断 |
| 粘滞位 | 置位一次，上报一次；此后各入口按丢失后的路径处理。 | 相同：设备的移除标志只置不清，每台设备报一次移除码。 | 照搬。 | 同上"为什么用粘滞位"一节 | 原文 |
| 报告时机 | 检查点（每个允许提交的入口）读到复位状态就经 `pfnSetErrorCb` 上报。 | 只在提交入口与回调返回移除码时报告；建对象不报告。 | 不能照搬：D3D12 的多数入口返回 `VOID` 且各有允许的错误类别，随地报告会被判为关键错误。 | [驱动可以报告的码与次数](#驱动可以报告的码与次数)一节 | 推断 |
| 补查栅栏 | 检查点用超时 0 查一次栅栏，把 `-ENODEV` 补成复位状态。 | 不需要：D3D12 的栅栏由运行时推进，驱动没有可查的栅栏读数。 | 不能照搬：本驱动不持有栅栏对象。 | `d3d12_fence.h` 文件头；[检查点为什么补查栅栏](../../../d3d-umd/gallium/device-lost/design.md)一节 | 推断 |
| 读完即清零 | `get_device_reset_status` 读后清回无复位，一个状态只上报一次。 | 不能清除：移除是终态，标志只置不清，清掉会把"丢弃与再报告"的判定翻回去。 | 不能照搬。 | [失败时的行为](../../queues/submission/design.md)一节 | 推断 |
| 等不到就继续拆 | 拆上下文时等最后一次成功提交的点，记过提交失败时只等 5 秒。 | 拆队列时等最后一个提交点，上限 10 秒；设备已移除时不等待，直接返回成功。 | 照搬"限时后继续"，等待上限按队列的取值。 | `PANVK_D3D12_QUEUE_DESTROY_TIMEOUT_NS`（`panvk_d3d12_queue.c`） | 推断 |
| 丢失之后 | 不再提交；查询按已完成返回；Present 返回设备移除；映射返回 `NULL`，由前端报告移除。 | 提交丢弃并报告一次；建对象仍然正常；销毁类入口不报告；解绑与销毁类入口按已完成处理。 | 部分照搬：查询与呈现的行为由 D3D12 运行时决定，驱动不做；解绑与销毁按已完成处理照搬。 | [丢失之后](../../../d3d-umd/gallium/device-lost/design.md)一节；`pan_wddm_kmod_removed_release` | 推断 |
| 组故障置错设备 | 页错误之后系统把设备置成错误态，`0xC01E0200` 同样算丢失（kmod 的同一个粘滞位）。 | 相同：`pan_wddm_kmod_note_nt` 把 `STATUS_DEVICE_REMOVED` 与 `0xC01E0200` 都记成丢失。 | 照搬。 | `pan_wddm_kmod_priv.h` 的 `pan_wddm_kmod_note_nt` 注释；[组故障与设备置错](../../../d3d-umd/gallium/device-lost/design.md)一节 | 原文 |
| 探针的步骤 | `run_hang` 注入挂死、限时轮询、释放、重建；`watchdog` 用 `TerminateProcess` 且不执行 DLL 卸载。 | 探针按 `submit_after_removed` 一步取"移除之后仍会来的调用"。 | 步骤形状照搬，判据换成 D3D12 的返回值。 | `mesa/tests/d3d11probe/d3d11probe.c` 的 `run_hang` 与 `watchdog` | 推断 |
