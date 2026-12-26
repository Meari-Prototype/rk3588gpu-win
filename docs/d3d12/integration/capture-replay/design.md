# 抓帧与回放的驱动支持的设计

本文件写着色器注释的两次调用约定、文本内容、开关与数据来源，应用特定驱动状态的数据块与状态判定，以及按 GPU 地址重建的回答。外部规则见 [platform.md](platform.md)，接口与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 概述

抓帧工具在抓帧时要向驱动要三类东西：一条管线状态各段的说明文字（着色器注释）、资源当时的 GPU 地址（回放时按同一地址重建）、驱动按应用改变的状态（应用特定驱动状态）。驱动报 DDI 0110～0118 九档（[版本协商](../../loading/versions/README.md)），运行时选 0113 及以上的档时核心表带应用特定驱动状态的三项入口。

- 着色器注释：设备核心表第 83 项 `pfnRetrieveShaderComment` 装上真函数，交出管线状态各段的散列、PanVK 可执行文件的统计与打开开关时的反汇编。
- 应用特定驱动状态：能力 1094 报 `Supported=TRUE`。三项入口交出 48 字节的固定数据块与建设备时定下的状态；建设备时取回放工具交回的数据块，判定采用、忽略或没有交来；驱动匹配标识的核对对数据类型 1 按本驱动数据块的标识回答。
- 按 GPU 地址重建：能力 1087 的 `RecreateAtTier` 报 1（`TIER_1`）。建设备时把运行时交下的预留范围取整、裁剪并合并，移进 PanVK 的预留池；资源描述的 `CreateAtVirtualAddress` 非 0 时，堆与缓冲建在这个地址上，放置缓冲核对堆地址加偏移，纹理写原因并回 `E_INVALIDARG`。

## 着色器注释

### 两次调用约定

说明页只写参数名，没有写两次调用怎样约定。本驱动按参数的 SAL 标注 `_Out_writes_z_(*CharacterCountIncludingNullTerminator)` 与 `_Inout_` 定下：

| 调用 | 输入 | 输出 | 返回值 |
|---|---|---|---|
| 第一次，`pBuffer` 为空 | `*CharacterCountIncludingNullTerminator` 任意 | 所需字符数（含结尾的 0） | `S_OK` |
| 第二次，`*Count` 小于所需 | 缓冲指针与偏小的计数 | 写回所需数，缓冲不写 | `HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)`（`0x8007007A`） |
| 第二次，`*Count` 不小于所需 | 缓冲指针与足够的计数 | 写入文本，`*Count` 置为所需数 | `S_OK` |

- 计数单位是 `WCHAR` 的个数。文本只含 ASCII（段名、统计名与反汇编都是 ASCII），逐字节换成 `WCHAR`；非 ASCII 的字节原样放进 16 位字符，不丢字符。
- 与 `pfnGetSupportedVersions` 的两次调用约定相同：缓冲不够时写回所需数、回 `ERROR_INSUFFICIENT_BUFFER`，调用方按写回的数再要一次。
- 拒绝四种情况，各写一行原因并回 `E_INVALIDARG`：计数指针为空、设备句柄为空、管线状态句柄为空、句柄不是建成的管线状态对象。同一原因只写第一次。

### 文本内容

文本用英文、行尾统一 `\r\n`，每次调用现拼，不缓存。格式：

```
rk3588gpu D3D12 shader comment: <compute|graphics> pipeline state 0x<16 位地址>
[<段名>] hash 0x<16 位散列>
  <统计名>: <统计值>
  ...
  assembly: <反汇编，或一行未捕获的说明>
```

- 首行写种类（`compute` 或 `graphics`）与管线状态对象的地址。
- 每段一节。计算管线状态只有 `compute` 一段；图形管线状态按顶点、外壳、域、几何、片段的次序列出存在的段，缺席的段不列。外壳与域两段在着色器状态里成对出现，几何段与片元段各自可以缺席。
- 段的散列取管线状态对象里运行时给的 `ShaderCodeHash` 的前 8 字节，按字节次序拼成 64 位值；图形管线状态的建成行写同一份哈希。
- 统计每项一行，名字与值取 PanVK 可执行文件统计的原文。第 0 个可执行文件（顶点段的硬件变体，与绘制用的是同一个）的统计按 `VkPipelineExecutableStatisticKHR` 的格式换成文本：布尔写 0 或 1，整数写原值，浮点写 `%g`。
- 反汇编留了时写 `  assembly:`，其后每行缩进 4 格；没留时写一行 `  assembly: not captured (set RK_D3D12_SHADER_ASM=1 before the pipeline state is created)`。反汇编取内部表示里名为 `Assembly` 的一项，是文本、长度非 0 才写出。
- 从着色器缓存或管线库取回的管线状态，统计照取；反汇编随缓存里的二进制（PanVK 序列化了 `asm_str`，反序列化时读回）。

### 数据来源与后端表

前端拼文本、持有缓冲；后端只逐段取 PanVK 着色器对象的统计与内部表示，经 sink 的三个回调交回段名、散列、统计项与反汇编文本。后端不分配前端的内存，前端也不读 PanVK 的结构。

段表由前端按管线状态对象的摘要与各段查询填好（段名、散列、PanVK 着色器对象的不透明指针），经设备后端表的 `pipeline_describe` 交给后端；段表与 sink 只在本次调用期间有效。后端没有这一项、或它失败时回它的返回码，原因由那一侧写出。

### 反汇编开关

`RK_D3D12_SHADER_ASM` 恰好为 `1` 时，建管线状态带 `VK_SHADER_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_MESA`，PanVK 生成 `asm_str` 并在反序列化时读回。开关在 `OpenAdapter12` 成功之后读一次，存进本进程的一份快照；同一个进程的适配器来自同一台机器，按最后一次打开记一份。

- 桥读快照、经 `capture_ir` 交给 PanVK：后端表的计算与图形两个编译项（`d3d12_shader_panvk.c`）各读一次快照，作为 PanVK 两个编译入口的 `capture_ir` 参数交下去，PanVK 按参数加标志；没打开时建管线的标志与之前逐字节相同。
- PanVK 适配层不包含前端的头、不回调前端：快照只在桥里读，段表与 sink 在 PanVK 一侧另有同形结构，由桥换算（[reference.md](reference.md)的"后端表与 PanVK 一侧的接口"）。
- 生效值写进适配器打开的关键行（`shader_asm=<0|1>`）。
- 限制：开关只在建管线状态之前设置才有效；管线状态建好之后再改环境变量不改变它的注释。

## 应用特定驱动状态

### 数据块

规范把数据块定为"驱动匹配标识头加驱动自定的不透明部分"，两部分都由驱动生成，不透明部分的大小与格式由驱动定 [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:175-180]。本驱动不按应用改变行为，没有要保存的工作区，数据块是固定的 48 字节（`d3d12_app_state.h`）：

| 偏移 | 长度 | 内容 |
|---|---|---|
| 0 | 16 | 驱动匹配标识的 GUID `{41b41991-ee7b-57e1-8277-a3836beba7be}`：按名字 `urn:rk3588gpu:d3d12:application-specific-driver-state` 派生的第 5 版 UUID（名字空间 `NAMESPACE_URL`），不随驱动版本变 |
| 16 | 16 | 驱动匹配标识的版本数据：u32 格式版本 1，其余为 0 |
| 32 | 16 | 不透明部分：u32 标记 `'RKAS'`、u32 格式版本 1、u64 工作区位图 0 |

- 驱动版本变化而数据块格式不变时，旧驱动取出的数据块仍兼容：工作区位图的含义只由格式版本决定。格式改动时格式版本加 1，旧数据块的匹配标识按"版本不兼容"回答。
- 不透明部分的格式没有可照的参考实现：微软的样例驱动不实现这三项，vkd3d-proton 与 D3D12TranslationLayer 在 API 一侧。本驱动按规范的布局自行定下 [推断]。

### 三项入口

| 入口 | 回答 |
|---|---|
| `pfnGetApplicationSpecificDriverStateBlobSize` | 48 |
| `pfnGetApplicationSpecificDriverState` | 缓冲不小于 48 字节时写出 48 字节、回 `S_OK`，多出的部分不写；缓冲为空或小于 48 字节时写原因、回 `E_INVALIDARG`，缓冲不写 |
| `pfnGetApplicationSpecificDriverBlobStatus` | 建设备时定下的状态（见下一节）；设备句柄为空时写原因、回 `NOT_SPECIFIED`（4） |

取状态的原型没有输出大小的参数 [SDK: um/d3d12umddi.h:14364-14370]，运行时先取大小、再按大小取状态，因此缓冲不足是调用方的错误，回 `E_INVALIDARG`。

### 建设备时取回交回的数据块

回放工具在进程里建任何设备之前经 `SetApplicationSpecificDriverState` 交回数据块，运行时按适配器 LUID 记下，建设备时交给驱动 [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:80-84]。驱动经适配器回调 `pfnQueryAdapterInfoCb2`、查询类型 `D3DDDI_QUERYADAPTERTYPE_APPLICATIONSPECIFICDRIVERBLOB`（2）取它 [SDK: um/d3dumddi.h:3407-3419]。建设备的 PanVK 一侧在建 kmod 设备那一步调用 `d3d12_device_fetch_app_state`：那里持有运行时的适配器句柄与适配器回调表。缓冲 64 字节，判定次序：

1. 回调回 `S_OK`，数据块与本驱动的 48 字节逐字节相同：`USED`（2）。
2. 回调回 `S_OK`，数据块不同（GUID 不同、格式版本不同、工作区位图非 0 或大小不是 48）：`IGNORED`（3）。本驱动没有可以打开的工作区，标识兼容而内容不同的数据块同样忽略。
3. 回调回 `E_NOT_SUFFICIENT_BUFFER`：数据块大于 64 字节，不是本驱动生成的，`IGNORED`。
4. 回调回 `D3DDDIERR_NOTAVAILABLE`（没有交来数据块）、`E_INVALIDARG`（运行时不认这一查询类型）或其余失败值：`NOT_SPECIFIED`（4）。
5. 适配器回调表没有 `pfnQueryAdapterInfoCb2`：`NOT_SPECIFIED`，写一行原因。

规范的三种回调结果见 [platform.md](platform.md)。`UNKNOWN`（1）是运行时一侧"不知道状态"的取值，驱动从不回答它。取不到数据块不使建设备失败。每次建设备写一行回调的返回值、数据块大小、匹配标识的判定与状态。

### 驱动匹配标识

应用经 `ID3D12Device5::CheckDriverMatchingIdentifier` 以数据类型 `D3D12_SERIALIZED_DATA_APPLICATION_SPECIFIC_DRIVER_STATE`（1）核对一段数据块能否交回本驱动 [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:182-192]。`pfnCheckDriverMatchingIdentifier` 对类型 1 先于光线追踪开关判定：标识为空或 GUID 不同回 `UNRECOGNIZED`（2），GUID 相同而版本数据不同回 `INCOMPATIBLE_VERSION`（3），都相同回 `COMPATIBLE_WITH_DEVICE`（0）。类型 0（序列化的加速结构）的回答不变，见[光线追踪](../../advanced/raytracing/README.md)。

### 元命令形式

规范另定了两个元命令：在 DDI 0113 以下的运行时上取状态的 `GUID_MetaCommand_GetApplicationSpecificDriverState`，与 HLK 用的假数据块开关 `GUID_MetaCommand_EnableDummyApplicationSpecificDriverStateBlob` [参考: ext-src/DirectX-Specs/d3d/Application_Specific_Driver_State_v0_07.md:194-201、222-226]。两个 GUID 的取值在本机的 SDK、WDK 头与 DirectX-Specs 里都没有查到；本驱动的元命令枚举报 0 个。本驱动的数据块本来就非空，HLK 要的"非空的假数据块"与之相同。

## 按 GPU 地址重建

能力 1087 回答 `RecreateAtTier=1`（`TIER_1`）：驱动可以按资源描述的 `CreateAtVirtualAddress` 建堆与缓冲。功能在 DDI 0111 起开放 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:42]；本驱动报 0110～0118，Agility 运行时选 0118，按层级 1 经过这条路径；系统运行时选 0110，低于门槛，运行时自己按 0 回答。驱动看不到 `SetNextAllocationAddress`，只见到运行时放进资源描述的地址。

### 两本账与预留范围

逻辑设备有两个自选地址的堆：首窗（驱动自建的堆，`panvk_as_alloc`）与数据窗（运行时交下的应用堆，`panvk_as_alloc_data`，[GPU 地址](../../memory/gpu-va/design.md)的"两个地址堆与分界判据"）。抓帧进程里应用堆的地址因此落在某个数据窗里（从 `0x200000000` 起的第一个空窗）。按地址重建要求这些预留的地址只给回放的对象，因此另有一本账，预留池：

| 这一步 | 做法 |
|---|---|
| 取整、裁剪与合并 | 运行时交下的范围可能不对齐、重叠或落在地址堆之外 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:185]。D3D12 前端按 64 KiB 向外取整、排序并合并重叠与相邻的范围。后端能扩数据窗时（`address_stats` 的 `data_window_size` 非 0）按整个 64 位地址空间合并、不在前端裁剪；否则与首窗地址堆求交集（[GPU 地址](../../memory/gpu-va/design.md)的"取整、裁剪与合并"） |
| 移进预留池 | PanVK 把每条范围按 4 GiB 窗切段：首窗那段裁到首窗地址堆、在首窗里占住；别的窗先按地址开数据窗（`pan_kmod_vm_add_va_window_at`），再在数据堆里占住。占住的段移进预留池（第二个 `util_vma_heap`），并按起点登记进预留范围表（[内部设备](../../backend/device-mode/design.md)的"运行时要求预留的 GPU 地址"） |
| 取址 | 整段落在一条预留范围里从预留池取，整段不与任何预留范围相交且在首窗里从首窗取，跨过预留范围的边界、或在数据窗里却不在预留范围里时取不到 |
| 释放 | 按地址分账（`panvk_va_free_app`）：落在预留范围里的还预留池，落在数据窗里的还数据堆，其余还首窗；预留范围表为空时与没有预留池的路径逐条相同 |

- 取址与释放都按地址判定，取址方不必记地址取自哪本账。全部 GPU 地址的释放都经 `panvk_as_free` 一处，分账只在这一处。预留池里会有数据窗内的地址，所以先判预留范围、再判数据窗。
- 裁掉与开不了窗的部分不使建设备失败：这一段没有预留上，错误落在之后按这个地址建的对象上，回放工具能定位到哪一个对象。占住失败（这一段已被分出去）或预留范围表扩不出内存时建设备失败、回 `E_INVALIDARG`：运行时要求留空的地址没有真的留空，照旧建成会让重放的对象静默读到别人的内容。依据：规范写"must immediately reserve" [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:183]，但没有写预留不成时建设备怎样回答；对建堆与建缓冲写明"must return an error code" [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:48]。

### 建立路径的判定次序

`pfnCreateHeapAndResource` 在入口按资源描述的 `CreateAtVirtualAddress` 判定，都在建堆与建分配之前：

1. 地址为 0：与没有这一项时逐字节相同。
2. 资源类型不是缓冲：拒绝，原因写 `CreateAtVirtualAddress=0x… is set on a resource of type <类型号>; only heaps and buffers can be created at a given GPU virtual address`，回 `E_INVALIDARG`，不建堆。依据：非 0 地址只对堆与缓冲有效 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:44]。
3. 缓冲且堆描述非空（提交缓冲，或应用建 `ID3D12Heap` 时连带建的覆盖整个堆的缓冲）：堆按这个地址建，缓冲在偏移 0、地址等于它。
4. 缓冲且堆描述为空（放置缓冲）：解析出堆与偏移之后核对"堆的地址加偏移等于给定地址"，不等时写原因回 `E_INVALIDARG`。依据：放置资源的 GPU 地址必须等于给定地址 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:46]。
5. 建堆入口再判地址本身：对齐（64 KiB 或 4 MiB）与地址堆范围（后端能扩数据窗时只判回绕，地址在不在首窗、预留池里由 PanVK 判），两条都回 `E_INVALIDARG`。判过之后由后端按这个地址导入；地址已被占用或跨过预留范围时取址失败，写原因回 `E_INVALIDARG`，分配按导入失败的收尾拆掉，不出页错误（[堆](../../memory/heaps/design.md)的"按给定地址建堆"）。

只建堆、资源描述为空时驱动收不到地址：调用里只有堆描述，堆描述没有地址字段。本驱动按下面的推断处理：能放缓冲的堆总有一份同宽的缓冲描述，地址可以经它的 `CreateAtVirtualAddress` 交下；只放纹理的堆照普通堆建、地址自选。参考与依据见[堆](../../memory/heaps/design.md)的"按给定地址建堆" [推断]。

### 回放工具的接口

- 应用经 `ID3D12PageableTools::GetAllocation` 取得堆或资源的 GPU 地址范围；经 `ID3D12DeviceTools::SetNextAllocationAddress` 指定下一次建堆或建资源的地址，这一项按线程生效、对象建出之后清除。
- 回放进程经 `ID3D12DeviceFactory` 上的 `ID3D12Tools1::ReserveGPUVARangesAtCreate` 把抓帧时的地址范围加进启动配置；这些范围在 `pfnCreateDevice` 时交给驱动，驱动要立即预留。
- 资源描述的非 0 `CreateAtVirtualAddress` 只在堆与缓冲上有效。以上接口与预留要求见 [platform.md](platform.md)。

### 已知限制

- 应用堆的地址在数据窗里，回放进程按地址重新开这个数据窗，不要求两个进程选中同一个首窗。仍有两种情形重建不了，建堆或建缓冲写原因回 `E_INVALIDARG`：
  - 这个 4 GiB 窗在回放进程里已被占用：本进程别的设备的首窗或数据窗（`BUSY`）、别的驱动（`BUSY`）、窗口表或本设备的 4 个数据窗已满（`EXHAUSTED`）。建设备时那一段写 `dropped: opening the 4 GiB data window at 0x… at its address failed` 后丢弃，之后按这个地址建的对象写"neither inside the first-window GPU address heap … nor inside any reserved range"。
  - 抓帧时数据窗不可用、应用堆退回了首窗，或对象本身是首窗里的：地址在首窗里，抓帧与回放仍要选中同一个首窗。首窗按进程里第一个 GPU 设备选定：两个进程里先于目标设备建立的其他 GPU 设备个数相同时才相同；同一进程里先释放第一台设备再建第二台时复用同一个窗（探针的做法）。窗不同时回放交下的地址不在本设备的地址堆里（[内部设备](../../backend/device-mode/design.md)的"限制"）。
- 内部逻辑设备的 VM 带 `PAN_KMOD_VM_FLAG_AUTO_VA` 时，GPU 地址由 GPU 内核驱动自选，驱动无法在给定地址上建出对象。这一支写一行原因 `the device's VM picks GPU addresses itself, so the given address cannot be reserved`，回 `E_INVALIDARG`。本驱动建的 VM 不带这一位，这一支是防御。
- 纹理不能按给定地址建：规范只允许堆与缓冲，驱动按第 2 条拒绝（[纹理资源](../../textures/texture-resources/design.md)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两次调用约定按 SAL 标注定，不按说明页猜 | 说明页只有参数名；SAL 的 `_Out_writes_z_(*Count)` 与 `_Inout_` 写明计数是输入兼输出、缓冲按计数写出。与 `pfnGetSupportedVersions` 用同一套约定 | 第一次调用直接返回 `S_OK` 与固定长度；缓冲不够时截断写出 | 参数声明与 `pfnGetSupportedVersions` 的现有约定 |
| 文本逐字节换成 `WCHAR`，不按代码页转换 | 段名、统计名与反汇编都是 ASCII；按代码页转换会丢掉非 ASCII 的字节，注释内容不完整 | 用 `MultiByteToWideChar` 转换（非 ASCII 字节会被替换或截断） | `d3d12_shader_comment.c` 的拼接函数 |
| 散列取 `ShaderCodeHash` 前 8 字节 | 运行时给的哈希是 16 字节，驱动日志与建成行写前 8 字节拼成的 64 位值；两处用同一份才便于对照 | 自算一份散列 | `d3d12_shader_comment.h` 的说明 |
| 反汇编在 PanVK 一侧捕获，前端只拼文本 | 内部表示是 PanVK 着色器对象的内容，前端不读 PanVK 的结构；捕获标志在建管线时决定 | 前端自己反汇编 Mali 二进制 | [内部 API](../../backend/internal-api/reference.md) 的"管线一节的接口" |
| 按 GPU 地址重建报 1，并在每一层写出拒绝的原因 | 报 1 之后运行时才会把非 0 地址交给驱动；堆与缓冲能在给定地址创建，放置缓冲能核对，纹理按规范拒绝，无法创建时返回错误码、不触发 TDR | 继续报 0，仍拒绝非 0 地址（运行时与驱动的回答矛盾，抓帧回放读不到原地址） | [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:42]、[参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:44-48] |
| 预留范围从主地址堆移进预留池（两本账） | 主地址堆只放自选的地址，预留范围里的地址只给按给定地址取址的调用方；取址与释放按地址判定，取址方不必记地址取自哪本账 | 预留范围留在主堆里另记一份已占用的表（两处状态要同步，遗漏一处会把同一段地址分给两个对象） | [推断] |
| 只建堆时按连带的缓冲描述取得地址 | 应用建 `ID3D12Heap` 时运行时把堆描述与同宽的缓冲描述一起交下，能放缓冲的堆总有一份缓冲描述；只放纹理的堆上没有对象有 GPU 地址，重建与否不可观察 | 让只建堆的调用也按地址建（驱动收不到地址，只能自选，与运行时的意图不符） | [推断] |
| 应用特定驱动状态报告支持，数据块固定 48 字节 | 规范只要求数据块是匹配标识头加不透明部分；本驱动没有按应用改变的行为，固定内容让抓帧与回放两侧的判定只取决于标识与格式版本 | 报告不支持（抓帧工具取不到数据块，回放时无法核对驱动是否兼容）；数据块只有 32 字节的头（没有地方表示以后的工作区） | 规范第 175～180 行 |
| 交回的数据块与本驱动的不同即忽略 | 没有可以打开的工作区；标识兼容而内容不同的数据块也不能部分采用 | 标识兼容即采用（工作区位图非 0 时回答与事实不符） | 规范第 216～220 行的测试计划 |
| 在建 kmod 设备那一步取数据块 | 那一步持有运行时的适配器句柄与适配器回调表；单测的假后端不经过那里，判定由纯函数单测 | 在建设备的公共入口取（单测里的适配器对象是假指针，读回调表会越界） | `d3d12_device_panvk.c` |
