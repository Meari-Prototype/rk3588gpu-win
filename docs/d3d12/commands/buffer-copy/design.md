# 缓冲拷贝的设计

本文件写缓冲拷贝与立即写入四个命令列表表项的判定与录制规则：`pfnCopyBufferRegion`（下标 13）与 `pfnAtomicCopyBufferRegion`（51）的区间核对、`pfnResourceCopy`（11）的整段拷贝、立即写入 `pfnWriteBufferImmediate`（56）的地址换算与模式、拒绝与回报，以及经后端表的录制。判定收在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_copy.c`；参数结构 `D3D12DDIARG_BUFFER_PLACEMENT`（内嵌资源的运行时句柄与 64 位偏移）与 `_0003` 版拷贝原型见 [SDK: um/d3d12umddi.h:441-447]、[SDK: um/d3d12umddi.h:2482-2486]，`pfnAtomicCopyBufferRegion` 与 `pfnCopyBufferRegion` 在命令列表表里同用这一个原型 [SDK: um/d3d12umddi.h:13319]、[SDK: um/d3d12umddi.h:13361]；立即写入的参数与模式见 [SDK: um/d3d12umddi.h:6164-6182]。地址到缓冲的换算由 [GPU 地址](../../memory/gpu-va/design.md)的"查找表"一节完成。

录制态的核对、命令缓冲的归属与错误回报的口径见[命令列表的设计](../command-lists/design.md)；两端缓冲的只读查询见[缓冲资源](../../memory/buffers/reference.md)。

## 入口与公共次序

拷贝三个表项都只收缓冲，公共次序固定：

1. 经 `d3d12_cmd_list_recording_target` 按转换表核对录制态并取设备与当前命令缓冲（[命令列表的设计](../command-lists/design.md)的"状态转换"）。已建与已关闭写一行原因、跳过；出错态按"忽略"接受：不写行、状态与已存的指针都不动。
2. 目的与源各按缓冲对象的只读查询核对：句柄为空或对象没有建出写一行原因、跳过这一次调用，不进入出错态。
3. 区间核对（见下节）。
4. 经设备后端表的 `cmd_copy_buffer` 录一次拷贝（两端的后端缓冲句柄由 `d3d12_resource_backend_buffer` 取，`d3d12_cmd_backend.h` 的 cmd 子表，"命令"一节的总说明在主表 `d3d12_device_backend.h`）。后端缺失或失败按录制中的失败处理：进入出错态，并经 `pfnSetCommandListErrorCb` 每张列表每次录制报一次。

## 区间核对

`CopyBufferRegion` 与 `AtomicCopyBufferRegion` 的越界判定：

- 界取缓冲的分配大小（后端缓冲按它建出）：目的与源各自核对，一处的拒绝不再看另一处。
- 判定用两个比较："偏移不超过大小"与"长度不超过剩余空间"。三个量都是 64 位，两个比较都不可能溢出；偏移加长度回绕（例如偏移 `UINT64_MAX-1`、长度 2，naive 的和回绕成 1）时照样拒绝（验收要求覆盖溢出）。
- 长度为 0 什么也不录：这不是错误，不写拒绝行。
- 同一缓冲里区间重叠不在这里拒绝：单一区域的拷贝在硬件上按整体完成 [推断]。

两端都先核资源类型：`CopyBufferRegion` 与 `AtomicCopyBufferRegion` 的两端必须是缓冲（`ResourceType` 为 `D3D12DDI_RT_BUFFER`）且有所在堆的后端缓冲，不满足时写原因跳过。纹理没有后端缓冲；把空缓冲交给 `cmd_copy_buffer` 时 PanVK 一侧返回失败，整张列表进入出错态。

## 整资源拷贝

`ResourceCopy` 没有偏移与长度参数，按资源类型分派，与 vkd3d-proton 的 `d3d12_command_list_CopyResource` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:11204-11376]：

- 两个缓冲：按两个描述里较小的 `Width` 经 `cmd_copy_buffer` 整段拷贝，目的与源偏移都是缓冲在堆的 `VkBuffer` 里的起点。`Width` 在建缓冲时校验过至少为 1，不用再判 0。
- 两个纹理：经后端表的 `cmd_copy_image` 录一次，每个平面、每个 mip 一个区域，区域覆盖全部数组层，偏移 0，大小取两端这一级尺寸的较小者。后端表的区域只收一个 aspect 位，带模板的深度格式（`D24_UNORM_S8_UINT`、`D32_FLOAT_S8X24_UINT`）平面 0 是深度、平面 1 是模板，各一个区域；单平面时带深度模板标志的取深度，其余取颜色。mip 级数、各级尺寸与平面的 aspect 取纹理拷贝的同一组函数（[纹理拷贝](../../draw/texture-copy/reference.md)的"足迹的换算"）。
- 一端是缓冲、另一端是纹理：写原因跳过。
- 两个纹理的资源类型、mip 级数、层数、平面数或采样数不同：写原因跳过。这几项运行时要求相同，驱动不越界地按区域拷贝需要它们一致。
- 每对平面能否拷贝，与 `CopyTextureRegion` 用同一个判定 `d3d12_tcopy_rules.h` 的 `d3d12_tcopy_formats_copyable`（规则与深度模板对颜色的名单见[纹理拷贝](../../draw/texture-copy/reference.md)的"纹理到纹理"），同 vkd3d-proton 两个入口共用一个判定 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9781-9836]。两端 aspect 相同而块字节数不同时写原因跳过（vkd3d-proton 同样跳过）；一端是深度或模板平面、另一端是颜色时，要内部设备启用 `maintenance8`（经后端表的 `gfx_caps` 取，与 `CopyTextureRegion` 共用 `d3d12_cmd_tcopy_maintenance8`），且两端格式在 Vulkan 的相容名单里，否则写原因跳过。

这些跳过都不进入出错态；`cmd_copy_image` 缺失或失败按录制中的失败处理。

## 拒绝与回报

| 判定 | 行为 | 写行 |
|---|---|---|
| 状态不是录制态（已建、已关闭） | 跳过 | 一行原因（入口名、列表地址、状态名） |
| 资源句柄为空或对象没有建出 | 跳过 | 一行原因（入口名、列表地址、哪一端） |
| 拷贝区间的一端不是缓冲或没有后端缓冲 | 跳过 | 一行原因（哪一端、资源地址、资源类型） |
| `ResourceCopy` 两端类型不配、两个纹理形状或块字节数不同 | 跳过 | 一行原因（两端的资源、类型、mip、层、平面、采样数或格式与块字节数） |
| `ResourceCopy` 深度或模板平面与颜色之间不相容（`maintenance8` 没有启用或格式对不在名单里） | 跳过 | 一行原因（平面、两端的资源、格式、aspect 与 `maintenance8`） |
| 偏移加长度越过分配大小或回绕 | 跳过 | 一行原因（哪一端、偏移、长度、分配大小） |
| 长度为 0 | 什么也不录 | 仅详细行 |
| 后端缺失或 `cmd_copy_buffer` 失败 | 进入出错态并报一次 | 一行原因（入口名、返回码与各参数） |
| 立即写入的模式不是 0～2 | 跳过该参数 | 一行原因（入口名、参数下标、模式取值） |
| 立即写入的目的地址不按 4 字节对齐 | 跳过该参数 | 一行原因（入口名、参数下标、地址） |
| 立即写入的目的地址不在任何缓冲内 | 跳过该参数 | 一行原因（入口名、参数下标、地址） |
| 立即写入的 `pParams` 为空而 `Count` 非 0 | 跳过整次调用 | 一行原因（入口名、`Count`） |
| 立即写入的后端缺失或 `cmd_update_buffer` 失败 | 进入出错态并报一次，其后不再处理余下参数 | 一行原因（入口名、返回码、缓冲、偏移与数值） |

参数不合法只跳过这一次调用，不进入出错态；后端的失败进入出错态（[命令列表的设计](../command-lists/design.md)的"错误回报"）。每个拒绝写出对象、字段与取值，同一原因只在第一次出现时写出、之后计数。

## 原子拷贝

`AtomicCopyBufferRegion` 与 `CopyBufferRegion` 共用一条实现路径与同一个后端项：对齐的 4、8 字节单次拷贝在 Mali 上按单个访问完成 [推断]，原子拷贝不另做。其它长度与不对齐的偏移照原样录进后端，不在这里拒绝。

## 立即写入

`pfnWriteBufferImmediate`（下标 56，`_0032` 版原型 [SDK: um/d3d12umddi.h:6177-6182]）一次收 `Count` 个 `{Dst, Value}` 与可选的模式数组，每个参数经后端表的 `cmd_update_buffer` 写 4 字节（`Value` 是 `UINT32`）：

1. 公共次序与拷贝三项相同（录制态核对、取设备与当前命令缓冲）。`Count` 为 0 什么也不录；`pParams` 为空而 `Count` 非 0 写一行原因、整次跳过；`pModes` 为空按 `DEFAULT`。
2. 逐个参数处理，一个参数被拒不影响其余参数：
   - 模式取 `DEFAULT`（0）或 `MARKER_IN`（1）时按次序写；`MARKER_OUT`（2）先录一条全局屏障再写（源 `ALL_COMMANDS` 与 `MEMORY_WRITE`，目的 `ALL_COMMANDS | HOST` 与 `MEMORY_READ | MEMORY_WRITE | HOST_READ`，常量与[命令列表](../command-lists/design.md)关闭前的那条相同）：这一项之前的命令全部完成之后，写入对后续命令与 CPU 可见。模式在此之外的参数写一行原因、跳过。
   - 目的地址不按 4 字节对齐时写一行原因、跳过。
   - 经设备查找表找所在缓冲与偏移（[GPU 地址](../../memory/gpu-va/design.md)的"查找表"）；地址不在任何建出的缓冲里时写一行原因、跳过。查找表登记放缓冲的堆与保留缓冲，目的可以是两者之一。
   - 目的落在保留缓冲里时，在录进命令缓冲之前经 `d3d12_cmd_list_track_reserved_write`（入口名 `pfnWriteBufferImmediate`）记下这份资源，层级 2 交出之后清它的零页（[层级 2](../../tiled/tier2/design.md)）；记录失败（主机内存不足）时列表已进入出错态，不再处理余下的参数。立即写入的目的不要求可写标志："The receiving buffer (resource) must be in the D3D12_RESOURCE_STATE_COPY_DEST state" [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12graphicscommandlist2-writebufferimmediate.md:73]。
3. 后端缺失或 `cmd_update_buffer` 失败按录制中的失败处理（进入出错态并报一次），出错之后不再处理余下的参数。

拒绝的判定只看查找表与对齐，不再核区间：偏移加 4 字节是否越过缓冲末尾由查找表命中时一并交出的分配大小核对（堆的大小与保留缓冲的资源大小都按 64 KiB 取整、目的地址按 4 字节对齐，两个条件合起来这条不会被触发，属于守性的核对）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 越界判定用两个比较，不用加法 | 64 位加法回绕后越界会漏判；两个比较在任何取值下都成立 | `offset + length > size` 一式判定 | [推断] |
| 界取分配大小，不取描述的 `Width` | 后端缓冲按分配大小建出，这是后端真正守着的界；`Width` 只能比它小 | 按 `Width` 判界（放行越过 `Width` 但在分配内的区间没有意义） | 本项目 `d3d12_resource.c` 的 `d3d12_resource_size` |
| 两个拷贝入口共用一条实现 | `AtomicCopyBufferRegion` 在命令列表表里与 `CopyBufferRegion` 同用 `_0003` 原型，语义只有原子性差异 | 各写一份判定，两处取值会漂移 | [SDK: um/d3d12umddi.h:13319]、[SDK: um/d3d12umddi.h:13361] |
| 原子拷贝不另做 | 4、8 字节对齐的单次拷贝在 Mali 上按单个访问完成 | 用计算着色器的原子操作循环实现 | [推断] |
| `ResourceCopy` 按较小的 `Width` 拷贝 | 运行时对两个缓冲要求同尺寸，取较小的一端是守性的选择；拷到 64 KiB 取整的分配大小会写过应用可见的字节 | 按分配大小整段拷贝 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:11250-11256] |
| 重叠区间不拒绝 | 单一区域按整体完成；运行时也不对重叠做校验 | 拒绝重叠（应用没有可依据的出错语义） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:9435-9480] |
| 立即写入逐参数处理，一个被拒不影响其余 | 参数数组由应用一次给出，参数之间没有依赖；整批丢弃会把合法的写入一起丢掉 | 第一个坏参数让其余不录 | `_In_reads_(Count)` 的逐参数语义 [SDK: um/d3d12umddi.h:6180-6181] |
| `MARKER_OUT` 的屏障录在列表里 | 屏障与写入同一条命令缓冲，先后由录制次序保证；提交路径不用知道每个写的模式 | 提交时按模式补屏障（提交路径要重读参数与模式） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19984-20030] |
| 写 4 字节经 `cmd_update_buffer` | 缓冲已经按地址建出，传输路径的更新在三类队列上都可用 | PanVK 一侧直接写 CS 的存储指令（要引 `csf/` 的内部头）；每个写派发一次内部计算着色器（开销大） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19984-20030] |
| 模式与对齐不合法只跳过该参数、不进出错态 | 运行时在能力回答 `WriteBufferImmediateQueueFlags` 报出这一类队列（3D、COMPUTE、COPY 三位，DDI 值 0x7）之后仍可能传下越界的地址；跳过保住其余参数 | 按出错态处理（整张列表的提交被拒，其余命令也交不出去） | [推断] |
