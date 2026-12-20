# DRED 的外部规则

本文件写自动面包屑的外部规则：运行时用什么在 GPU 命令流里记进度、面包屑缓冲要满足什么条件才能跨设备移除保留、驱动一侧的两处接口，以及本驱动的现状。本模块怎么做见 [design.md](design.md)，电脑上的检查与开发板上取证见 [testing.md](testing.md)；设备移除本身的规则见[设备移除的外部规则](../device-removed/platform.md)。

每条按"系统的行为、对驱动的要求、依据、判定"写，判定的写法与[设备移除的外部规则](../device-removed/platform.md)相同：

- `原文`：资料直接写明，句中引一两句英文原文。开发板上的取值同样写在这一类，括号内写"开发板实测"与取值。
- `推断`：资料没有直接写明，"依据"一列写推断链。
- `没有依据`：查过的资料里都没有，"依据"一列写查过的文件与搜过的词。

## 自动面包屑的运行时要求

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 1 | 面包屑怎样插入 | 运行时用立即写入在 GPU 命令流里放进度计数，在每个产生 GPU 工作的操作之后插一条；设备在任务中途移除时，面包屑的值就是错误之前完成的写操作数。 | 驱动的 `pfnWriteBufferImmediate` 逐条按录制次序执行，不合并、不延迟，见 [design.md](design.md) 的"驱动只靠立即写入"。 | "DRED Auto-Breadcrumbs also uses WriteBufferImmediate to place progress counters in the GPU command stream. ... DRED inserts a breadcrumb after each render op ... If the device is removed in the middle of a GPU workload, the DRED breadcrumb value is essentially a count of render ops completed **before** the error."（`[参考: ext-src\DirectX-Specs\d3d\DeviceRemovedExtendedData.md:32]`） | 原文 |
| 2 | 面包屑缓冲的后备内存 | 面包屑的计数要在设备移除之后仍可读，装它的资源必须位于系统内存，并且要在设备移除之后保留；因此驱动须支持 `D3D12_FEATURE_EXISTING_HEAPS`。 | 用户态驱动这一项要能报真，内核驱动要能从已有的系统内存建这类堆（见下两行）。 | "Because the breadcrumb counter values must be preserved after device removal, the resource containing breadcrumbs must exist in system memory and must persist in the event of device removal. This means the driver must support D3D12_FEATURE_EXISTING_HEAPS."（同文件第 39～40 行） | 原文 |
| 3 | `EXISTING_HEAPS` 的含义 | 这一项回答适配器能否从已有的系统内存建堆。这类堆不为一般用途提供，只用于诊断，因为适配器故障或设备移除之后它们仍保证保留；`CreateHeap` 与 `CreateCommittedResource` 建的堆即使位于系统内存也不保证保留。这类堆只支持带跨适配器属性的系统内存堆。 | 只为诊断用途提供；本驱动目前的堆都走一般路径（见第 6 行）。 | "Provides detail about whether the adapter supports creating heaps from existing system memory. Such heaps are not intended for general use, but are exceptionally useful for diagnostic purposes, because they are guaranteed to persist even after the adapter faults or experiences a device-removal event."；"heaps created using this feature only support system-memory heaps with cross-adapter properties"（`[参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ns-d3d12-d3d12_feature_data_existing_heaps.md:53、63]`） | 原文 |
| 4 | 用户态一侧的入口 | 用户态把预分配的系统内存放在 `D3D12DDI_ALLOCATION_INFO_0022` 的 `pSystemMem` 里交出；用视频内存的分配这一项为空。 | 驱动在分配回调里读 `pSystemMem`，非空时按已有系统内存处理。 | `pSystemMem` 的说明 "Pointer to a system memory location that is preallocated. If the allocation uses video memory, specify null."（`[SDK: um/d3d12umddi.h:4831]`；同一字段的说明页 `[参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\ns-d3d12umddi-d3d12ddi_allocation_info_0022.md:56]`） | 原文 |
| 5 | 内核驱动一侧的入口 | 内核驱动在 `DxgkDdiCreateAllocation` 的出参里置 `ExistingSysMem`，显存管理器才把这段已有的系统内存用作该分配的后备；这一位是 `Flags` 的第五位（`0x10`），不能与 `PermanentSysMem`、`Protected`、`ExistingKernelSysMem` 同时置。 | 内核驱动按 `pSystemMem` 非空置这一位。 | "specifies whether the video memory manager should use the existing system memory range as a backing store for the allocation"（`[参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:84-94]`；`[SDK: shared/d3dkmddi.h:3808]`） | 原文 |

## 查不到的四项

| # | 要点 | 查过的文件与搜过的词 | 判定 |
|---|---|---|---|
| 1 | 运行时怎样判定 `D3D12_FEATURE_EXISTING_HEAPS` | `D3D12DDICAPS_TYPE` 的说明页 `ne-d3d12umddi-d3d12ddicaps_type.md` 全文 234 行，按 `EXISTING` 搜 0 命中：能力类型里没有与这一项对应的项，用户态驱动没有专门回答它的入口。`D3D12_FEATURE_DATA_EXISTING_HEAPS` 的说明页（`ns-d3d12-d3d12_feature_data_existing_heaps.md`）按 `Supported`、`adapter` 读过全文，只写字段含义与用途。`D3D12_FEATURE` 的说明页（`ne-d3d12-d3d12_feature.md` 第 123 行）只写这一项是查询适配器能否从已有系统内存建堆。DirectX-Specs 的 `d3d` 目录按 `EXISTING_HEAPS` 搜，只有 `DeviceRemovedExtendedData.md` 第 40 行一处。开发板上取数见 [testing.md](testing.md) 的三项诊断。 | 没有依据 |
| 2 | 判为不支持时运行时是否仍开启自动面包屑、只是不登记节点 | 开发板的整卡复位段是 `GetAutoBreadcrumbsOutput` 返回 `S_OK` 而链表为空（`nodes=0 found=0`），与这种情况相符，但没有资料证实。查过 `nf-d3d12-id3d12deviceremovedextendeddata-getautobreadcrumbsoutput.md`（按 `DXGI_ERROR_UNSUPPORTED`、`removed state` 读过全文）；`ns-d3d12-d3d12_dred_auto_breadcrumbs_output.md` 与 `…_output1.md` 只写"链表为空时头指针为 null"，不写原因；DirectX-Specs 的 `DeviceRemovedExtendedData.md` 全文按 `breadcrumb`、`unsupported`、`EXISTING_HEAPS` 读过。 | 没有依据 |
| 3 | 运行时有没有在探针的列表 `d12p_hang_list` 上插入立即写入 | 非详细档的日志不写成功的立即写入，判不出来。详细档的一次 `-hang -dry` 运行录到了这张列表的派发与关闭（`pfnDispatch … recorded`、`pfnCloseCommandList … closed`），整份日志没有一行 `pfnWriteBufferImmediate`；同一详细档在别的程序里对每次成功的立即写入写一行 `pfnWriteBufferImmediate: command list …: pParams[i] mode=<n> written`。因此这一次录制期间运行时没有插入面包屑；为什么没有插入仍没有资料。查过的文件：非详细档的 `h-hang-umd.log`、详细档的 `v-hangdry-umd.log`。 | 原文（这一次的读数）；原因没有依据 |
| 4 | `pfnGetDebugAllocationInfo` 是否与自动面包屑有关 | 只知道它在 DRED 打开时被调用：开发板上探针设了自动面包屑 FORCED_ON 之后，日志有 `ddi stub: device core pfnGetDebugAllocationInfo, not implemented`，第一台设备关闭时的摘要里 `ddi_stub_log:pfnGetDebugAllocationInfo` 计 10 次。查过 WDK DDI 的两个说明页 `nc-d3d12umddi-pfnd3d12ddi_get_debug_allocation_info_0012.md`、`…_0014.md`（只写返回内核态分配句柄与 GPU 虚拟地址范围，`-remarks` 为空，按 `DRED`、`breadcrumb` 搜 0 命中）；`ID3D12DeviceRemovedExtendedData` 与 `…Settings` 的说明页（按 `DebugAllocation` 搜 0 命中）；DirectX-Specs 的 `DeviceRemovedExtendedData.md` 全文（同上）。 | 没有依据 |
