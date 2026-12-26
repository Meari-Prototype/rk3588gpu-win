# 抓帧与回放的驱动支持的参考

本文件写着色器注释入口的签名与返回值、文本格式、开关、后端表与 PanVK 一侧的一项，应用特定驱动状态的三项入口、数据块与状态，以及按 GPU 地址重建的能力回答与日志行。流程与取舍见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 着色器注释入口

| 项 | 内容 |
|---|---|
| 设备核心表项 | 第 83 项 `pfnRetrieveShaderComment`，0109 版表里就有 [SDK: um/d3d12umddi.h:2726-2727] |
| 原型 | `HRESULT (APIENTRY *)(D3D12DDI_HDEVICE hDevice, D3D12DDI_HPIPELINESTATE hPipelineState, WCHAR *pBuffer, SIZE_T *CharacterCountIncludingNullTerminator)` |
| 实现 | `d3d12_shader_comment_retrieve`，声明与定义都写 `APIENTRY`；装表处直接赋给表项，不做强制转换 |
| 计数单位 | `WCHAR` 的个数，含结尾的 0 |
| 返回 | 见下面"两次调用与返回值" |

### 两次调用与返回值

| 情况 | `*CharacterCountIncludingNullTerminator` | `pBuffer` | 返回 |
|---|---|---|---|
| 第一次调用，取所需字符数 | 写所需数（含结尾的 0） | 不写 | `S_OK` |
| 计数小于所需 | 写回所需数 | 不写 | `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`（`0x8007007A`） |
| 计数不小于所需 | 置为所需数 | 写文本与结尾的 0 | `S_OK` |
| 计数指针为空 | 不写 | 不写 | `E_INVALIDARG`（`0x80070057`） |
| 设备句柄或管线状态句柄为空 | 不写 | 不写 | 同上 |
| 句柄不是建成的计算或图形管线状态 | 不写 | 不写 | 同上 |
| 后端没有 `pipeline_describe` 一项 | 不写 | 不写 | `E_FAIL`（`0x80004005`） |
| 拼文本时内存不足 | 不写 | 不写 | `E_OUTOFMEMORY`（`0x8007000E`） |

- 拒绝的四种情况各写一行原因，同一原因只写第一次。
- 后端失败时返回它的返回码，原因由 PanVK 一侧写出。

### 文本格式

| 行 | 内容 |
|---|---|
| 首行 | `rk3588gpu D3D12 shader comment: <compute\|graphics> pipeline state 0x<16 位地址>` |
| 段头 | `[<vertex\|hull\|domain\|geometry\|fragment\|compute>] hash 0x<16 位散列>` |
| 统计项 | `  <名字>: <值>`，名字与值取 PanVK 可执行文件统计的原文 |
| 反汇编 | 留了时 `  assembly:` 后每行缩进 4 格；没留时一行 `  assembly: not captured (set RK_D3D12_SHADER_ASM=1 before the pipeline state is created)` |
| 行尾 | `\r\n` |

- 计算管线状态只有 `compute` 一段；图形管线状态按顶点、外壳、域、几何、片段的次序，缺席的段不列。
- 段的散列取 `D3D12DDI_SHADERCACHE_HASH` 的前 8 字节，按字节次序拼成 64 位值。
- 文本只含 ASCII，逐字节换成 `WCHAR`。

## 后端表与 PanVK 一侧的接口

| 接口 | 签名 | 说明 |
|---|---|---|
| 设备后端表的 `pipeline_describe` | `HRESULT (*)(struct d3d12_device *dev, void *pipeline, struct d3d12_shader_comment_sink *sink)` | 逐段取可执行文件统计与反汇编，经 sink 交回；成功 `S_OK`，参数或某一类取不到 `E_FAIL`，内存不足 `E_OUTOFMEMORY` |
| `struct d3d12_shader_comment_pipeline` | `stage_count` 与 `stages` | 段表由前端在栈上建好，只在本次调用期间有效；`stage_count` 不小于 1 |
| `struct d3d12_shader_comment_stage` | `name`、`hash`、`shader` | `shader` 是 PanVK 着色器对象的不透明指针，前端只存与传 |
| `struct d3d12_shader_comment_sink` | `context` 与 `stage`、`stat`、`assembly` 三个回调 | 缓冲归前端；后端不分配前端的内存；每个段之后调一次 `assembly` |
| `D3D12_SHADER_COMMENT_STAGES` | 5 | 段表的长度上限（顶点、外壳、域、几何、片段），定义在 `d3d12_shader_comment.h`；桥换算段表的栈上数组也按它定长 |
| `struct panvk_d3d12_comment_stage`、`_pipeline`、`_sink` | 与上面三个前端结构逐项同名同型 | PanVK 一侧自有的同形结构（`panvk_d3d12.h` 的子头 `panvk_d3d12_api_shader.h`），只用标准 C 类型；PanVK 一侧不包含前端的头 |
| 桥 `d3d12_panvk_pipeline_describe` | 装在设备后端表的 `pipeline_describe` | 先过设备检查；把前端的段表逐字段换算成 PanVK 的同形结构，sink 的 `context` 与三个回调直接赋值（签名不一致时编译失败）；段表、sink 为空或段数为 0 时原样转给 PanVK；段数超过 `D3D12_SHADER_COMMENT_STAGES` 时写一行原因、回 `E_FAIL` |
| `panvk_d3d12_internal_pipeline_describe` | `VkResult (struct panvk_device *device, const struct panvk_d3d12_comment_pipeline *pipeline, struct panvk_d3d12_comment_sink *sink)` | 参数或着色器对象为空、取统计或内部表示失败 `VK_ERROR_INITIALIZATION_FAILED` 并写一行原因；数组分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY` |

- PanVK 一侧取第 0 个可执行文件的统计；统计值按 `VkPipelineExecutableStatisticKHR` 的格式换成文本（布尔 0/1、整数原值、浮点 `%g`）。
- 反汇编取内部表示里名为 `Assembly` 的一项；没留反汇编时给 sink 传空指针，前端写未捕获的那一行。
- 没有取 `vkGetPipelineExecutablePropertiesKHR`：段名由前端的段表给出。

## 反汇编开关

| 项 | 内容 |
|---|---|
| 名称 | `RK_D3D12_SHADER_ASM` |
| 取值 | 恰好 `1` 为开；其余取值（含未设）为关 |
| 生效时机 | `OpenAdapter12` 成功之后读一次，存进本进程的快照；建管线状态时由桥（`d3d12_shader_panvk.c` 的两个编译项）读快照，经 PanVK 两个编译入口的 `capture_ir` 参数交给 PanVK |
| 打开时的行为 | `capture_ir` 为真，各段编译带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA`；PanVK 生成 `asm_str`，从缓存取回时读回 |
| 关键行 | 适配器打开行的末尾写 `shader_asm=<0\|1>` |

- 开关改变的是建管线状态的标志；未打开时标志与没有这一项时相同。
- PanVK 一侧不读前端的快照：取值只经 `capture_ir` 参数传下去（单测直接调编译入口时传 `false` 或按用例给）。
- 限制：管线状态建好之后再改环境变量，不改变它的注释。

## 按 GPU 地址重建的回答

| 项 | 回答 | 说明 |
|---|---|---|
| 能力 1087 `D3D12DDICAPS_TYPE_OPTIONS_0109` | `RecreateAtTier=1`（`TIER_1`） | 输出按 `DataSize` 清零后写 1，摘要写 `RecreateAtTier=1 (TIER_1)`。运行时的门槛是 DDI 0111；本驱动报 0110～0118，系统运行时选 0110 时运行时自己按 0 回答 |
| 资源描述的 `CreateAtVirtualAddress` | 非 0 时：堆与缓冲按地址建，纹理拒绝 | 非缓冲资源写 `is not 0 (only heaps and buffers can be created at a given GPU virtual address)`，回 `E_INVALIDARG`，不建堆；放置缓冲的地址不等于堆地址加偏移时另写原因。纹理的拒绝行见[纹理资源的参考](../../textures/texture-resources/reference.md) |
| 建设备的 `pReserveRanges` | 取整、裁剪、合并后逐条预留 | `d3d12_resource_merge_reserved_ranges` 按 64 KiB 取整、与地址堆求交集、排序并合并，再对每条调后端的 `address_reserve`；预留不成的范围写原因，不使建设备失败 |
| 后端表的 `memory_import_at` | `HRESULT (*)(struct d3d12_device *dev, uint32_t h_allocation, void *h_rt_resource, uint64_t size, uint64_t address, uint64_t va_alignment, uint32_t vk_memory_properties, bool runtime_residency, void **out_memory, uint64_t *out_address, bool *out_allocation_owned)` | 与 `memory_import` 相同，多一个非 0 的 `address`；地址取不到时 PanVK 回 `VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS`，这一项折成 `E_INVALIDARG` |
| `panvk_d3d12_internal_memory_import_at` | `VkResult (struct panvk_device *, uint32_t h_allocation, void *h_rt_resource, uint64_t size, uint64_t address, uint64_t va_alignment, uint32_t vk_memory_properties, bool runtime_residency, VkDeviceMemory *, uint64_t *out_address, bool *out_allocation_owned)` | 地址非 0；整段落在一条预留范围里从预留池取，整段不与预留范围相交从主地址堆取，跨过边界时取不到 |

- `RecreateAtTier` 是外部规范里的 `D3D12_RECREATE_AT_TIER`：0 不支持，1 支持。按 GPU 地址重建的外部接口与 DDI 0111 的门槛见 [platform.md](platform.md)。
- 后端表项的签名与前端读的 `d3d12_device_backend.h`（主表）一致；装表在 `d3d12_device_panvk.c`，转接在 `d3d12_memory_panvk.c`。
- 预留结果只对 PanVK 自己的地址分配器有效：整窗由 GPU 内核驱动向 VidMm 预留，运行时不在整窗里另放分配。

## 应用特定驱动状态

| 项 | 回答 | 说明 |
|---|---|---|
| 能力 1094 `D3D12DDI_APPLICATION_SPECIFIC_DRIVER_STATE_113` | `Supported=TRUE` | 输出按 `DataSize` 清零后写真；`DataSize` 不是可收的大小（4 字节）时回 `E_INVALIDARG` |
| 第 125 项 `pfnGetApplicationSpecificDriverState` | 写出 48 字节，`S_OK` | 原型 `HRESULT (APIENTRY *)(D3D12DDI_HDEVICE, void *pApplicationSpecificDriverBlob, UINT ApplicationSpecificDriverBlobSizeInBytes)` [SDK: um/d3d12umddi.h:14367-14370]；缓冲为空或小于 48 字节回 `E_INVALIDARG`（`0x80070057`），缓冲不写 |
| 第 126 项 `pfnGetApplicationSpecificDriverBlobStatus` | 建设备时定下的状态 | 原型 `D3D12DDI_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS (APIENTRY *)(D3D12DDI_HDEVICE)`；设备句柄为空回 `NOT_SPECIFIED`（4） |
| 第 127 项 `pfnGetApplicationSpecificDriverStateBlobSize` | 48 | 原型 `UINT (APIENTRY *)(D3D12DDI_HDEVICE)` |
| `pfnCheckDriverMatchingIdentifier`，类型 1 | `COMPATIBLE_WITH_DEVICE`（0）、`UNRECOGNIZED`（2）或 `INCOMPATIBLE_VERSION`（3） | 按本驱动数据块前 32 字节的标识比较，先于光线追踪开关 |
| `D3D12_FEATURE_APPLICATION_SPECIFIC_DRIVER_STATE` | 由运行时按 1094 换算 | 运行时选的档低于 0113 时运行时不查 1094，应用读到的取值由运行时定 |

数据块的 48 字节（十六进制，按内存次序）：

```
9119b4417beee1578277a3836beba7be 01000000000000000000000000000000 524b4153010000000000000000000000
```

三段依次是 GUID `{41b41991-ee7b-57e1-8277-a3836beba7be}`、版本数据（u32 格式版本 1）、不透明部分（`'RKAS'`、u32 格式版本 1、u64 工作区位图 0）。

建设备时 `pfnQueryAdapterInfoCb2`（查询类型 2）的结果与状态：

| 回调结果 | 状态 |
|---|---|
| `S_OK`，数据块与上面的 48 字节相同 | `USED`（2） |
| `S_OK`，数据块不同（含大小不是 48） | `IGNORED`（3） |
| `E_NOT_SUFFICIENT_BUFFER`（数据块大于 64 字节） | `IGNORED` |
| `D3DDDIERR_NOTAVAILABLE`、`E_INVALIDARG` 或其余失败值 | `NOT_SPECIFIED`（4） |
| 适配器回调表没有 `pfnQueryAdapterInfoCb2` | `NOT_SPECIFIED` |

- `UNKNOWN`（1）不作为驱动的回答出现。
- 元命令形式的两项（`GUID_MetaCommand_GetApplicationSpecificDriverState`、`GUID_MetaCommand_EnableDummyApplicationSpecificDriverStateBlob`）不在元命令枚举里，见 [design.md](design.md) 的"元命令形式"。

## 日志行

程序输出的字符串用英文。

| 日志行（原文） | 含义 | 频次 |
|---|---|---|
| `pfnRetrieveShaderComment: invalid argument: <原因>, device <地址>, pipeline state <地址>, return E_INVALIDARG (0x80070057)` | 参数为空或句柄不是建成的管线状态；原因写具体字段 | 同一原因一次 |
| `pfnRetrieveShaderComment: pipeline state <地址>, device <地址>: the backend has no pipeline describe entry (backend <地址>), return E_FAIL (0x80004005)` | 后端表没有这一项 | 一次 |
| `pfnRetrieveShaderComment: pipeline state <地址>: out of memory for the comment text, return E_OUTOFMEMORY (0x8007000E)` | 拼文本时内存不足 | 一次 |
| `panvk_d3d12: shader comment: stage "<段名>" shader <地址> has no executable statistics or internal representations entry` | PanVK 着色器对象没有取统计或内部表示的入口 | 同一原因一次 |
| `panvk_d3d12: shader comment: stage "<段名>" shader <地址>, executable 0 statistics count failed: <码>` | 取统计个数失败 | 同一原因一次 |
| `panvk_d3d12: shader comment: stage "<段名>" shader <地址>, statistics of executable 0 failed: <码>` | 取统计失败 | 同一原因一次 |
| `panvk_d3d12: shader comment: stage "<段名>" shader <地址>, internal representation count failed: <码>` | 取内部表示个数失败 | 同一原因一次 |
| `panvk_d3d12: shader comment: stage "<段名>" shader <地址>, internal representations of executable 0 failed: <码>` | 取内部表示失败 | 同一原因一次 |
| `panvk_d3d12: shader comment: stage "<段名>" hash 0x<16 位> has a NULL PanVK shader object` | 段表里的着色器对象为空 | 同一原因一次 |
| `panvk_d3d12: shader comment: invalid argument: device <地址>, pipeline <地址>, sink <地址>, stage count <数>, stage table <地址>, callbacks <地址>/<地址>/<地址>` | PanVK 一侧的参数不合法 | 一次 |
| `OpenAdapter12: adapter <地址> opened, ..., caps level=<等级> compute_only=<0\|1> shader_asm=<0\|1>` | 适配器打开行的末尾多一项反汇编开关的生效值 | 每次打开 |
| `pfnGetCaps: Type=1087 DataSize=<字节数> answer=RecreateAtTier=1 (TIER_1)` | 按 GPU 地址重建的能力回答 | 第一次，之后只在详细开关下写 |
| `pfnCreateDevice: reserve ranges: <输入条数> requested, <合并后条数> after merging, <预留成功条数> reserved` | 建设备时预留范围的条数；只在运行时交下范围时写 | 每次建设备一行 |
| `pfnCreateDevice: reserve range[<序号>] StartAddress=0x<16 位> SizeInBytes=0x<16 位>` | 运行时交下的每条范围的原值 | 每个范围一行 |
| `pfnCreateDevice: <丢弃条数> of <输入条数> reserve range(s) dropped after rounding and clipping to the GPU address heap 0x<16 位> + 0x<16 位>` | 取整与裁剪时丢弃的条数 | 有丢弃时每次建设备一行 |
| `pfnCreateDevice: reserve range[<序号>] StartAddress=0x<16 位> SizeInBytes=0x<16 位> dropped: <原因>` | 第一条被丢弃的范围与原因（`size 0`、`end wraps past 2^64`、`end wraps past 2^64 after alignment` 或 `no part inside the GPU address heap`） | 同一原因一次 |
| `pfnCreateDevice: the backend did not report the GPU address heap before reserving <条数> range(s); they are only rounded, sorted and merged, ...` | 后端读不到地址堆，合并时不裁剪，交给 PanVK 一侧按它的地址堆裁 | 一次 |
| `pfnCreateHeapAndResource: create at GPU VA 0x<16 位> size 0x<16 位> (<heap\|placed buffer>), hRTHeap=<句柄>, hResource=<句柄>` | 资源描述带非 0 地址，且资源类型是缓冲 | 每个带地址的调用一行 |
| `pfnCreateHeapAndResource: invalid argument: CreateAtVirtualAddress=0x<16 位> is set on a resource of type <类型号>; only heaps and buffers can be created at a given GPU virtual address, heap desc <描述>, hResource=<句柄>, return E_INVALIDARG (0x80070057)` | 非缓冲资源带非 0 地址 | 一次 |
| `pfnCreateHeapAndResource: create at GPU VA rejected: CreateAtVirtualAddress=0x<16 位> does not match the heap address 0x<16 位> + HeapOffset <偏移> (ResourceType=<类型号> Width=<宽度>, heap=<地址>, hHeap=<句柄>), the resource is not created, return E_INVALIDARG (0x80070057)` | 放置缓冲的堆地址加偏移不等于给定地址 | 一次 |
| `pfnCreateHeapAndResource: heap desc rejected: CreateAtVirtualAddress=0x<16 位> is not <对齐>-byte aligned; heap ByteSize=<字节数> rounds to <字节数>, Alignment=<对齐> gives the GPU address alignment <GPU 地址对齐>, the device's GPU address heap is 0x<16 位> + 0x<16 位>, hResource=<句柄> is not allocated, return E_INVALIDARG (0x80070057)` | 给定地址不是 GPU 地址对齐的整数倍 | 一次 |
| `pfnCreateHeapAndResource: heap desc rejected: CreateAtVirtualAddress=0x<16 位> size 0x<16 位> is outside the device's GPU address heap 0x<16 位> + 0x<16 位>; ...` | 地址加大小回绕、在地址堆之前或末尾越过地址堆 | 一次 |
| `pfnCreateHeapAndResource: importing hAllocation=0x<8 位> hResource=<句柄> size=<字节数> at CreateAtVirtualAddress=0x<16 位> alignment=<对齐> failed (HRESULT 0x<8 位>, memory is <NULL\|valid>); the address is taken, straddles a reserved range or is outside the device's GPU address heap` | 后端按给定地址取址失败，分配已拆 | 一次 |
| `pfnCreateHeapAndResource: heap <地址> created at a given GPU address: create_at=1, address=0x<16 位>, hResource=<句柄>` | 按给定地址建成的堆；建成行本身不变 | 每个这样的堆一行，详细开关下 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: the range is not free in the reserve pool` | 地址在预留范围里，但预留池里这一段已被分配 | 同一原因一次 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: the range crosses the edge of a reserved range` | 这一段跨过预留范围的边界 | 同一原因一次 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: the range is not free in the first-window GPU address heap 0x<16 位> + 0x<16 位>` | 地址在首窗里取不到 | 同一原因一次 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: the device's VM picks GPU addresses itself, so the given address cannot be reserved` | 内部逻辑设备的 VM 带 `PAN_KMOD_VM_FLAG_AUTO_VA`，地址由 GPU 内核驱动自选 | 同一原因一次 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: the range is neither inside the first-window GPU address heap 0x<16 位> + 0x<16 位> nor inside any reserved range (<n> reserved range(s)); an address in a data window can only be taken at a given address after the runtime reserved it when the device was created` | 数据窗口径下给定地址既不在首窗里、也不在任何预留范围里（例如建设备时那个数据窗开不了） | 同一原因一次 |
| `panvk_d3d12: GPU address range StartAddress=0x<16 位> SizeInBytes=0x<16 位> clipped to 0x<16 位> + 0x<16 位>: ...` | 预留范围裁掉了地址堆之外的部分 | 同一原因一次 |
| `panvk_d3d12: GPU address range [0x<16 位>, 0x<16 位>) of StartAddress=0x<16 位> SizeInBytes=0x<16 位> <clipped to …\|dropped: …>` | 数据窗口径下按 4 GiB 窗切出的一段被裁剪或丢弃：首窗那段裁到首窗地址堆、首窗底部 32 MiB 丢弃、按地址开不了数据窗时丢弃（原因与四种失败码见 [GPU 地址的参考](../../memory/gpu-va/reference.md)的"预留与取用的日志"） | 同一原因一次 |
| `panvk_d3d12: GPU address range StartAddress=0x<16 位> SizeInBytes=0x<16 位> dropped: the start must be non-zero, the size non-zero and the end must not wrap` | 数据窗口径下整条范围无效，丢弃、不让建设备失败 | 同一原因一次 |
| `pan_wddm_kmod: reserved GPU VA data window #<k> [0x<十六进制>, 0x<十六进制>) at the requested address for VM (replay at a given GPU address); its first-window heap stays [0x<十六进制>, 0x<十六进制>)` | 按地址开成一个数据窗 | 每开一个窗一行 |
| `pfnCreateDevice: reserve ranges: <n> range(s) are rounded, sorted and merged over the whole GPU address space (data-window mode: ...)` | 数据窗口径下合并预留范围的说明，代替"the backend did not report the GPU address heap"那一行 | 每次建设备一行 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x<16 位> SizeInBytes=0x<16 位>: <原因>, the range stays unreserved` | 预留不成：地址堆里没有可用的部分、这一段已被分配（数据窗口径下写 `the range is not free in the <first-window GPU address heap\|data heap>`）、或表的容量扩不出内存 | 每种原因一次 |
| `panvk: freed GPU address 0x<16 位> size 0x<16 位> crosses the edge of a reserved range; the range went back to the main GPU address heap` | 释放的段跨过预留范围边界，按主地址堆退回 | 一次 |
| `pfnGetCaps: Type=1094 DataSize=4 answer=Supported=TRUE` | 应用特定驱动状态的能力回答 | 第一次，之后只在详细开关下写 |
| `pfnGetApplicationSpecificDriverStateBlobSize: device <地址>, return 48` | 取大小 | 一次 |
| `pfnGetApplicationSpecificDriverState: device <地址>, wrote 48 of <缓冲字节> bytes, return S_OK` | 取状态 | 一次 |
| `pfnGetApplicationSpecificDriverState: invalid argument: device <地址> pApplicationSpecificDriverBlob=<NULL\|non-NULL> ApplicationSpecificDriverBlobSizeInBytes=<字节>, the blob needs 48 bytes, return E_INVALIDARG (0x80070057)` | 缓冲为空或不足 | 一次 |
| `pfnGetApplicationSpecificDriverBlobStatus: device <地址>, return D3D12DDI_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS <n> (<USED\|IGNORED\|NOT_SPECIFIED>)` | 查状态 | 一次 |
| `pfnGetApplicationSpecificDriverBlobStatus: invalid argument: hDevice is NULL, return D3D12DDI_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS 4 (NOT_SPECIFIED)` | 设备句柄为空 | 一次 |
| `pfnCreateDevice: device <地址>: QueryAdapterInfoCb2 (APPLICATIONSPECIFICDRIVERBLOB) hr=0x<8 位> size=<字节> identifier=<0\|2\|3>, application specific driver blob status <n> (<名>)` | 建设备时取交回的数据块；`identifier` 是数据块头的匹配标识判定（不足 32 字节或回调失败时为 2） | 每次建设备 |
| `pfnCreateDevice: device <地址>: the adapter callbacks have no pfnQueryAdapterInfoCb2, application specific driver blob status 4 (NOT_SPECIFIED)` | 适配器回调表缺这一项 | 一次 |
| `pfnCheckDriverMatchingIdentifier: device <地址> SerializedDataType=1 pIdentifier=<NULL\|non-NULL> DriverOpaqueGUID=<GUID> DriverOpaqueVersioningData=<十六进制>: application specific driver state, return D3D12DDI_DRIVER_MATCHING_IDENTIFIER_<名> (<n>)` | 类型 1 的匹配标识核对 | 一次 |

- 缓冲不再因非 0 的 `CreateAtVirtualAddress` 被规则拒绝：地址的合法性在建堆入口与资源入口判。纹理的拒绝行在[纹理资源的参考](../../textures/texture-resources/reference.md)。
