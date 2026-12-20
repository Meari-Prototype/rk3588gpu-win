# 设备丢失的外部规则

本文件写 D3D 运行时、dwm 与监视栅栏一侧的规则。这些规则跨模块共用，最终应归入 `docs/external/`；本项目自己的做法见 [design.md](design.md)。

## D3D 运行时

| 规则 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 上报设备移除的许可 | Flush、查询取结果、资源映射三个入口的说明都明许 `D3DDDIERR_DEVICEREMOVED`；Flush 的说明还写明除它以外的错误都视为致命 | 要报错只上报这一个码，其它错误不上报 | [SDK: um/d3d10umddi.h:1456] |
| 交帧入口没有返回值表 | 交帧回调只列成功、内存不足、参数无效；DXGI 的驱动错误族只有还在画、不支持、非独占三个码 | 交帧后用错误回调上报，返回值另行约定 | [SDK: shared/winerror.h:59733] |
| 上报后不再调解映射 | 资源映射的说明：收到设备移除后运行时不再调资源解映射 | 映射可以按原样提供，残留的映射由资源销毁收掉 | — |
| DDI 串行调用 | 驱动没有声明可并发调用，运行时对同一设备串行调 DDI | 上报的粘滞位用一个普通布尔就够 | — |

## dwm 与程序

| 规则 | 行为 | 依据 |
|---|---|---|
| dwm 靠设备移除重建 | 收到设备移除后关适配器、重建设备，新设备重新建屏与建组 | — |
| 程序看移除原因 | 程序的 `GetDeviceRemovedReason` 返回挂起、复位、移除之一；板上实测 `0x887A0006`（`DXGI_ERROR_DEVICE_HUNG`） | 开发板实测 |
| 程序重建后正常绘制 | 同一次运行里重建设备后清屏读回通过 | 开发板实测 |

## 监视栅栏

| 规则 | 内容 | 依据 |
|---|---|---|
| 复位时饱和 | 系统在设备复位时把被复位上下文的监视栅栏信号到最大值；建对象时置了 `NoSignalMaxValueOnTdr` 才免除 | [SDK: shared/d3dukmdt.h:1788] |
| 读到饱和值即丢失 | 饱和值等于 `UINT64_MAX`，读到它按设备丢失处理 | `pan_fence.c` 的 `panfrost_fence_finish` |

监视栅栏由系统推进、未到点的 GPU 等待由系统保持等规则见 [调度、提交与完成](../../../external/dxgkrnl/scheduling.md)；复位的阶段见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

## 页错误之后的原设备

内核上报页错误不带 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED`、`FATAL_HARDWARE_ERROR`（`docs/kmd/recovery/page-faults/design.md`），`flags 0x1` 只是 `DXGK_PAGE_FAULT_WRITE` [SDK: shared/d3dkmdt.h:2309-2329]。系统没有做 TDR，也没有整卡复位，但把出事的这个 D3DKMT 设备置成了错误态：约定是页错误上报要求系统 "perform a recovery action, such as putting the running packet device in error or resetting the GPU" [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\ne-d3dkmddi-_dxgk_interrupt_type.md:89-91]，图形内核收到后 "puts the faulty context/device in error" [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\access-to-non-resident-allocation.md 第 20 行附近]。开发板实测：故障进程里这台设备的 `D3DKMTSubmitCommand` 随后回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（0xC01E0200，"the device is not able to be scheduled" [SDK: shared/ntstatus.h:17574-17580]），没有调用回 `STATUS_DEVICE_REMOVED`，内核日志没有 TDR 行；重建上下文里的 `D3DKMTCreateContextVirtual(group)` 在内核返回成功，系统层回 `0xC0000017`。

设备是否还在错误态按 `hDevice` 查 [推断]：`D3DKMTGetDeviceState` [SDK: shared/d3dkmthk.h:5949]，`StateType` 取 `D3DKMT_DEVICESTATE_EXECUTION`（出参 `ExecutionState`，页错误之后期望 `D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT` = 7 [SDK: shared/d3dkmthk.h:4353-4364]）或 `D3DKMT_DEVICESTATE_PAGE_FAULT`（出参 `FaultedPrimitiveAPISequenceNumber`、`FaultedPipelineStage`、`FaultedBindTableEntry`、`PageFaultFlags`、`FaultErrorCode`、`FaultedVirtualAddress` [SDK: shared/d3dkmthk.h:4406-4414]）。本驱动在第一次收到 0xC01E0200 时补读这两类各一次并把读数写进用户态日志（`pan_wddm_kmod.c` 的 `pan_wddm_kmod_note_nt`，拼行在 `pan_wddm_devstate_log.h`）；之后不再读，也不改处置。同一进程新建的 D3DKMT 设备可以打开（`kmtsmoke -Fault` 的存活探测）[推断]；新建的设备上能否建上下文并提交，开发板还没有数据，探针 `-groupfault` 的 `newctx` 一步记这个读数。
