# 光线追踪的参考

上级：[光线追踪](README.md)。设计、分层与理由见 [design.md](design.md)，规范条文与实测行为见 [platform.md](platform.md)。

本文件写：命令列表表与设备核心表的入口、后端表的十四个入口、PanVK 一侧的入口、光追管线的入口、结构与字段、换算表、开关、日志行、Vulkan 一侧的扩展、特性与属性，以及已知限制。

## 接口

### 命令列表表的五个入口

五个入口的原型是 `_0054` 版，装表时不做强制转换：

| 入口 | 下标 | 原型 | 处理 |
|---|---|---|---|
| `pfnBuildRaytracingAccelerationStructure` | 60 | `void APIENTRY (HCOMMANDLIST, const D3D12DDIARG_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_0054 *)` | 保留入参行，核对构建输入与地址对齐，经地址查找表换出堆缓冲与偏移，调后端 `cmd_rt_build` |
| `pfnEmitRaytracingAccelerationStructurePostbuildInfo` | 61 | `void APIENTRY (HCOMMANDLIST, const D3D12DDIARG_EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_0054 *)` | 保留入参行，按类型取目标字节数，全部源与目标核对通过后逐源调后端 `cmd_rt_postbuild_info` |
| `pfnCopyRaytracingAccelerationStructure` | 62 | `void APIENTRY (HCOMMANDLIST, const D3D12DDIARG_COPY_RAYTRACING_ACCELERATION_STRUCTURE_0054 *)` | 保留入参行，换算拷贝模式，核对本侧地址，调后端 `cmd_rt_copy` |
| `pfnSetPipelineState1` | 63 | `void APIENTRY (HCOMMANDLIST, D3D12DDI_HSTATEOBJECT_0054)` | 把状态对象存为当前管线状态。与 `pfnSetPipelineState` 共用同一个槽位，后设者替换前者。句柄为空或对象不是建成的光追管线状态时写一行原因、不改状态 |
| `pfnDispatchRays` | 64 | `void APIENTRY (HCOMMANDLIST, const D3D12DDIARG_DISPATCH_RAYS_0054 *)` | 核对参数、上传计算根参数、绑管线、设栈大小、录一次 `TraceRays`。次序见 [design.md](design.md) 的"`DispatchRays` 的录制" |

- 三个入口返回类型都是 `void`。拒绝时写一行原因（命令列表句柄、字段、原值、原因短语），不录命令，不经 `pfnSetErrorCb` 报错。经 `pfnSetErrorCb` 报错会移除设备。
- 后端失败经 `pfnSetCommandListErrorCb` 报一次并进入出错态。
- 后两个入口的核对不合格与后端缺失都写一行原因、不录该次调用，不进入出错态；后端失败按录制中的失败处理。Bundle 上这两项同样允许，各录成一个命令包。

### 设备核心表的两个查询

| 入口 | 原型 | 处理 |
|---|---|---|
| `pfnGetRaytracingAccelerationStructurePrebuildInfo` | `void APIENTRY (HDEVICE, const D3D12DDI_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS_0054 *, D3D12DDI_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO_0054 *)` | 先读适配器回答的光线追踪层级。层级为 0 时三个大小写 0 并写原因；层级不低于 1.0 时核对输入，经后端 `rt_build_sizes` 取三个大小写回 |
| `pfnCheckDriverMatchingIdentifier` | `D3D12DDI_DRIVER_MATCHING_IDENTIFIER_STATUS APIENTRY (HDEVICE, D3D12DDI_SERIALIZED_DATA_TYPE, const D3D12DDI_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER_0054 *)` | 先读同一个层级。层级为 0 时返回 `UNSUPPORTED_TYPE`（1）并写原因；层级不低于 1.0 时取后端 `rt_driver_identifier` 的 32 字节比较 |

- 两项属于层级 1.0，判据是层级不低于 1.0，不是必须 1.1。两项在层级为 0 时也由运行时交给驱动（开发板实测），因此入口第一步读层级，不核对入参、不调后端。层级是适配器打开时按 1006 的同一判定算出的值，不是开关。
- 预建信息的结果大小另按 256 字节向上取整写进关键行，应用按它在缓冲里连续摆放。

### 设备核心表的七个状态对象入口

七个入口的原型是 `_0054` 版，表内下标 105～107 与 110～113（108、109 是上一节的两个查询）：

| 入口 | 下标 | 原型 | 处理 |
|---|---|---|---|
| `pfnCalcPrivateStateObjectSize` | 105 | `SIZE_T APIENTRY (HDEVICE, const D3D12DDIARG_CREATE_STATE_OBJECT_0054 *)` | 与建立同一个判断：接受时返回私有内存的字节数（只有固定头部），拒绝时写一行原因并返回 0 |
| `pfnCreateStateObject` | 106 | `HRESULT APIENTRY (HDEVICE, const D3D12DDIARG_CREATE_STATE_OBJECT_0054 *, D3D12DDI_HSTATEOBJECT_0054, D3D12DDI_HRTSTATEOBJECT_0054)` | 整理子对象、取关联、逐导出译成 SPIR-V、建组、经后端建管线或管线库、取标识与栈大小；建成时写一行建立行 |
| `pfnDestroyStateObject` | 107 | `void APIENTRY (HDEVICE, D3D12DDI_HSTATEOBJECT_0054)` | 先把后端管线交回，再释放集合保留的子对象表与导出表。没有建成标记时写一行原因，不释放任何东西 |
| `pfnGetShaderIdentifier` | 110 | `void * APIENTRY (D3D12DDI_HSTATEOBJECT_0054, LPCWSTR)` | 32 字节标识的地址。没有组、名字不在导出表、名字写成 `组名::着色器种类`、对象没有建成时返回空 |
| `pfnGetShaderStackSize` | 111 | `UINT APIENTRY (D3D12DDI_HSTATEOBJECT_0054, LPCWSTR)` | 一个着色器的栈字节数；取不到时返回 `0xffffffff` |
| `pfnGetPipelineStackSize` | 112 | `UINT APIENTRY (D3D12DDI_HSTATEOBJECT_0054)` | 当前的管线栈大小；集合与没有建成的对象返回 0 |
| `pfnSetPipelineStackSize` | 113 | `void APIENTRY (D3D12DDI_HSTATEOBJECT_0054, UINT)` | 改当前值，下一次派发用它；集合写一行原因后忽略 |

- 返回码：可执行状态对象（类型 4）、全局根签名不止一个而静态采样器表按位置对不上、追加部分的全局根签名按位置对不上父对象的表回 `E_NOTIMPL`；类型不是状态对象类型、子对象不合规、管线配置的 `Flags` 是 `0x300` 或含表外位、物理层级低于 1.1 时收到 `ALLOW_STATE_OBJECT_ADDITIONS`、一个导出关联两个不同的根签名对象、配置取值不一致（含集合与管线之间、追加部分与父对象之间）、根签名句柄为空、库导出的名字在函数摘要里没有结点、光追管线的命中组带 `SummaryFlags`、集合句柄无效、集合带外部依赖且确实缺定义、没有任何组、追加部分的类型不是光追管线、父对象没有建成或不是光追管线、父子任一侧没带 `ALLOW_STATE_OBJECT_ADDITIONS`、追加部分与父对象的着色器配置或管线配置取值不同、追加部分与父对象带标识的导出重名回 `E_INVALIDARG`；分配失败回 `E_OUTOFMEMORY`；翻译失败与其余后端失败回 `E_FAIL`。
- 静态采样器（第 3 套）：全局根签名的采样器在前，各局部根签名子对象的块按子对象次序接在后面（块内按声明次序），着色器取的绑定号是采样器在自己根签名里的序号加块起点。链接进来的已编译集合自带局部静态采样器时按它建库时的块起点定：起点相同就按库链接、导出不重译；起点被挪动就把它并入本次翻译、按最终管线的那套第 3 套重译。见[设计](design.md)的"局部根签名怎样落到着色器记录"。
- 函数摘要不列命中组。导出表里命中组的一项由命中组子对象追加：名字是 `HitGroupExport`，修饰名为空。被引用集合交出的导出（含集合的命中组）同样追加进管线的导出表，见[设计](design.md)的"关联从哪里取"与"建管线与集合"。
- 对象的导出表里存每个导出的名字、种类、32 字节标识与组栈大小。查询函数 `d3d12_rt_state_object_get_info`、`_pipeline`、`_static_sampler_set`、`_is_compiled`、`_export` 与 `_find_export` 供命令列表与属性入口取用，都不改对象。
- DXIL 库子对象的码流收 DXBC 容器与 DXIL 程序两种形态，长度分别取容器头的总大小与程序头以双字计的长度；运行时实际交来的是 DXIL 程序（开发板实测首个双字 `0x00060063`）。识别、长度与导出名的来源见[设计](design.md)的"DXIL 库的两种形态"。

### 设备核心表的两个追加入口

两个入口的原型是 `_0072` 版，收的父对象是驱动句柄 `D3D12DDI_HSTATEOBJECT_0054`：

| 入口 | 下标 | 原型 | 处理 |
|---|---|---|---|
| `pfnCalcPrivateAddToStateObjectSize` | 115 | `SIZE_T APIENTRY (HDEVICE, const D3D12DDIARG_ADD_TO_STATE_OBJECT_0072 *)` | 与建立同一个判断（参数、父对象、追加部分的类型、按一次独立建立的整理与核对）。接受时返回私有内存的字节数（只有固定头部），拒绝时写一行原因并返回 0 |
| `pfnAddToStateObject` | 116 | `HRESULT APIENTRY (HDEVICE, const D3D12DDIARG_ADD_TO_STATE_OBJECT_0072 *, D3D12DDI_HSTATEOBJECT_0054, D3D12DDI_HRTSTATEOBJECT_0054)` | 同上之外再核带标识的导出不与父对象重名，随后建库与只链接这条库的最终管线、继承父对象的导出并重排组号、合并静态采样器、按父对象此刻的值定栈大小；建成时写一行建立行 |

- 只有 `pfnAddToStateObject` 拒绝导出重名一类：运行时的次序是先要大小、再调建立，而重名要等逐导出翻译之后才看得见，求大小那一步为它返回 0 不现实。
- 追加部分必须自洽：它是另一份可以单独交给 `pfnCreateStateObject` 的描述，不引用父对象的内容。次序、继承与栈大小的做法见[设计](design.md)的"追加"。

### 加速结构 SRV

| 入口 | 维度 | 处理 |
|---|---|---|
| `pfnCreateShaderResourceView` | `D3D12DDI_RD_RAYTRACING_ACCELERATION_STRUCTURE_0042`（6） | 只读 `RaytracingAccelerationStructure.Location`；地址写辅助 16～23 字节，硬件描述符写空描述符 |
| `pfnCreateUnorderedAccessView` | 同上 | 拒绝，写 `ResourceDimension` 与 “is an acceleration structure”，写空描述符 |

- 地址为 0 时写 0，不写原因。地址非 0 但不是 256 字节的倍数时写空描述符并写原因。
- 加速结构 SRV 不读资源句柄，视图参数写成空。

### 后端表的五个加速结构入口

声明在 `d3d12_rt_backend.h`（后端表的 rt 子表），PanVK 一侧的实现见 `panvk_d3d12.h`（子头 `panvk_d3d12_api_rt.h`）与 `panvk_d3d12_rt.c`：

| 入口 | 原型（前端结构） | 返回 |
|---|---|---|
| `rt_build_sizes` | `HRESULT (*)(struct d3d12_device *, const struct d3d12_rt_build_desc *, struct d3d12_rt_build_sizes *)` | 三项大小；失败时 `HRESULT` 为失败码，三个大小写 0 |
| `cmd_rt_build` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, uint32_t info_count, const struct d3d12_rt_build_args *)` | 录完 `S_OK`；参数不合法 `E_FAIL` |
| `cmd_rt_copy` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, const struct d3d12_rt_copy_args *)` | 同上 |
| `cmd_rt_postbuild_info` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, const struct d3d12_rt_postbuild_args *)` | 同上 |
| `rt_driver_identifier` | `bool (*)(struct d3d12_device *, unsigned char out[D3D12_RT_IDENTIFIER_BYTES])` | 取到 32 字节标识时为真 |

- 五个入口只在内部逻辑设备启用 `VK_KHR_acceleration_structure` 时工作。没有启用时写原因并失败。
- 目标、源、草稿与构建后信息的目的地按不透明指针交 `VkBuffer`，随调用交缓冲总大小与缓冲内偏移。顶点、索引、AABB、实例与变换数组的地址是 GPU 地址原值。工具可视化（拷贝模式 4）的目的地两种都给：地址原值与"缓冲 + 偏移 + 余下字节数"，那一侧的 `size` 是余下字节数，不是缓冲总大小。
- 入口不建对象、不改所有权、不加锁；同一命令缓冲的调用由调用方串行化。

### 后端表的光追管线与命令入口

声明在 `d3d12_rt_backend.h`（后端表的 rt 子表），PanVK 一侧的实现见 `panvk_d3d12.h`（子头 `panvk_d3d12_api_rt.h`）的"光追管线"一节与 `panvk_d3d12_rt_pipeline.c`：

| 入口 | 原型（前端结构） | 返回 |
|---|---|---|
| `rt_pipeline_create` | `HRESULT (*)(struct d3d12_device *, const struct d3d12_rt_pipeline_desc *, void **out_pipeline)` | 建成 `S_OK`；参数不合法、扩展没有启用或取值不合 `E_FAIL`；分配失败 `E_OUTOFMEMORY` |
| `rt_pipeline_group_handles` | `HRESULT (*)(struct d3d12_device *, void *pipeline, uint32_t first_group, uint32_t group_count, void *data, uint32_t data_size)` | 同上；`data_size` 不小于组数乘 32 |
| `rt_pipeline_group_stack_size` | `uint64_t (*)(struct d3d12_device *, void *pipeline, uint32_t group, unsigned group_shader)` | 该组的字节数；取不到时为 0 |
| `rt_pipeline_destroy` | `void (*)(struct d3d12_device *, void *pipeline)` | 无返回值 |
| `cmd_bind_rt_pipeline` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, void *pipeline)` | 录完 `S_OK`；参数不合法或扩展没有启用 `E_FAIL` |
| `cmd_set_rt_stack_size` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, uint32_t stack_size)` | 同上 |
| `cmd_trace_rays` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, const struct d3d12_rt_trace_rays *desc)` | 同上 |
| `cmd_trace_rays_indirect2` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, void *buffer, uint64_t offset)` | 录一次 `vkCmdTraceRaysIndirect2KHR` 后 `S_OK`；参数不合法或扩展、特性没有启用 `E_FAIL` |
| `cmd_trace_rays_indirect_state` | `HRESULT (*)(struct d3d12_device *, void *cmdbuf, void *args_buffer, uint64_t args_offset, uint32_t args_stride, void *buffer, uint64_t offset, uint32_t stride, uint32_t max_count, const struct d3d12_istat_desc *desc)` | 逐条补推常量并录派发之后 `S_OK`；参数不合法、扩展或特性没有启用、地址取不到 `E_FAIL` |

- 前提：内部逻辑设备启用了 `VK_KHR_ray_tracing_pipeline` 与 `VK_KHR_pipeline_library`；间接光追的两项另要 `VK_KHR_ray_tracing_maintenance1` 的 `rayTracingPipelineTraceRaysIndirect2` 特性。没有启用时各项写原因回 `E_FAIL`，前端不调用。物理设备报告 `VK_EXT_pipeline_library_group_handles` 时，内部逻辑设备随管线库一起启用它与 `pipelineLibraryGroupHandles`：取集合与可追加状态对象的着色器标识要对管线库查组句柄，Vulkan 只在启用这一特性时允许（`VUID-vkGetRayTracingShaderGroupHandlesKHR-pipeline-07828`）；管线库启用而它没有启用时写一行日志说明。
- 建与取两项在建设备之后、拆逻辑设备之前调用；销毁一项在引用这条管线的最终管线之后。
- 命令三项只在已开始记录的命令缓冲上调用，且都在绑管线与设栈大小之后、结束命令缓冲之前。间接的两项之前可以另有一次计数改写，改写之后要重做绑管线与设栈大小。
- 三项都不做 D3D12 的规范核对：表起点的对齐、步长是 32 的倍数且不超过 4096、三维之积的上限、没有设光追管线时不录，这四项由前端在调本表之前判断。间接光追的参数地址只要求 4 字节对齐，前端核过。
- `cmd_trace_rays_indirect_state` 的补丁表与计算签名的同一份：阶段位是六个光追阶段之或，补丁落在光追绑定点在用的推常量块上；PanVK 一侧按条先补本条命令的状态值、再录一次派发。
- `rt_pipeline_group_stack_size` 的 `group_shader` 取值与 `VkShaderGroupShaderKHR` 相同：通用 0、最近命中 1、任意命中 2、相交 3。
### PanVK 一侧的入口

`panvk_d3d12_rt.c` 提供五个入口（名字以 `panvk_d3d12_internal_` 开头）：`rt_build_sizes`、`cmd_rt_build`、`cmd_rt_copy`、`cmd_rt_postbuild_info`、`rt_driver_identifier`。

`panvk_vX_acceleration_structure.c` 提供 Vulkan 入口：

| 入口 | 做什么 |
|---|---|
| `CreateAccelerationStructureKHR`、`GetAccelerationStructureDeviceAddressKHR`、`DestroyAccelerationStructureKHR` | 走公共运行时的同名入口，对象是 `vk_acceleration_structure` |
| `CmdBuildAccelerationStructuresKHR` | 保存计算状态，调公共运行时的构建入口，恢复 |
| `CmdCopyAccelerationStructureKHR` | 克隆与压缩，间接派发 |
| `CmdCopyAccelerationStructureToMemoryKHR` | 序列化，写 56 字节头与底层地址数组，间接派发 |
| `CmdCopyMemoryToAccelerationStructureKHR` | 反序列化，固定 256 组派发 |
| `GetAccelerationStructureBuildSizesKHR` | 转公共运行时的同名入口 |
| `GetDeviceAccelerationStructureCompatibilityKHR` | 比较序列化头前 32 字节与本设备的 UUID |

`panvk_nir_rt.c` 与 `panvk_nir_lower_ray_queries.c` 提供 NIR 一侧的构件：结点类型与地址、包围盒求交、水密三角形求交、实例进入与剔除、遍历循环、光线查询降低。

### 光追管线的入口

入口名由 `vk.xml` 生成，按架构影射，例如 `panvk_v10_CreateRayTracingPipelinesKHR`。实现都在 `panvk_vX_rt_pipeline.c` 与 `csf/panvk_vX_cmd_trace_rays.c`。

| 入口 | 做什么 |
|---|---|
| `CreateRayTracingPipelinesKHR` | 逐条建管线：阶段转 NIR、建组表并分配组句柄、链接库、选路径并编译；库管线到此为止 |
| `GetRayTracingShaderGroupHandlesKHR` | 每组写 32 字节句柄；`dataSize` 不足时写原因并返回 `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `GetRayTracingShaderGroupStackSizeKHR` | 按 `VkShaderGroupShaderKHR` 取组里那一类着色器的栈大小；组号越界时回答 0 并写原因 |
| `CmdTraceRaysKHR` | 直接派发，四份表与三个维度都由应用给出 |
| `CmdTraceRaysIndirectKHR` | 间接派发，三个维度在应用的 `VkTraceRaysIndirectCommandKHR` 里；驱动把维度回写进驱动表 |
| `CmdTraceRaysIndirect2KHR` | 间接派发，整份 `VkTraceRaysIndirectCommand2KHR` 由应用给出 |
| `CmdSetRayTracingPipelineStackSizeKHR` | 把动态栈大小记在命令缓冲上；它不决定分配，派发时超过栈容量只写一次警告 |
| `CreatePipelineBinariesKHR` | 光追管线返回 `VK_PIPELINE_BINARY_MISSING_KHR`；其余转公共实现 |
| `GetPipelineKeyKHR` | 光追管线返回 `VK_ERROR_FEATURE_NOT_PRESENT`；其余转公共实现 |

- 绑定光追管线经公共运行时的 `vkCmdBindPipeline`，`vk_pipeline_ops::cmd_bind` 把管线的计算着色器、缺省栈大小、栈容量与"是否要求动态栈"记进命令缓冲。
- 延迟主机操作与管线缓存不参与：`CreateRayTracingPipelinesKHR` 不用延迟操作的句柄，也不读 `VkPipelineCache`。
- `CreateRayTracingPipelinesKHR` 一次可以建多条管线，逐条处理；带 `VK_PIPELINE_CREATE_2_EARLY_RETURN_ON_FAILURE_BIT_KHR` 时在建失败处停止，其余句柄写 `VK_NULL_HANDLE`。

### 光追管线的对象与结构

| 结构 | 字段 |
|---|---|
| `panvk_rt_pipeline` | `base`（`vk_pipeline`）、`layout`、`is_library`、`max_ray_recursion_depth`、`groups`、`group_count`、`stages`、`stage_count`、`shader`、`segments`、`segment_ctx`、`stack_capacity` |
| `panvk_rt_stage` | `nir`、`nir_refs`、`stage`、`scratch_size`、`hit_attrib_size` |
| `panvk_rt_group` | `handle`、`general`、`closest_hit`、`any_hit`、`intersection` |
| `panvk_rt_segments` | `stage_count`、`stages`、`entry_count`、`entries`、`next_segment` |
| `panvk_rt_stage_segments` | `stage_index`、`kind`、`segment_count`、`first_segment`、`segments`、`stack_size` |
| `panvk_rt_segment` | `number`、`nir`、`state`、`calls` |
| `panvk_rt_segment_entry` | `handle`、`stage`、`enter_segment` |
| `panvk_rt_group_stack_sizes` | `general`、`closest_hit`、`any_hit`、`intersection`、`has_intersection` |
| `panvk_rt_kind_stack_sizes` | `raygen`、`closest_hit`、`miss`、`intersection`、`any_hit`、`callable`（各类阶段栈大小的最大值，即规范公式的六项） |

字段的取值与用途见 [design.md](design.md) 的"管线对象与着色器组""段号与栈的约定"与"栈大小与栈容量"。

### 计算 sysval 的一项

| 字段 | 类型 | 内容 |
|---|---|---|
| `rt_table_addr` | 64 位 | `VkTraceRaysIndirectCommand2KHR` 的地址，着色器经推常量区读整份结构 |

- 这一项在 `struct panvk_compute_sysvals` 的末尾，前面字段的偏移不变；已有的计算着色器按旧偏移读系统值，不受影响。
- 派发之前由 `vkCmdTraceRays*` 写进 `state.compute.sysvals`。派发准备无条件标脏这一项，再按着色器实际读的 sysval 过滤：普通计算着色器不读它，派发行为不变。
- 循环调度路径的栈不用 sysval：栈在着色器声明的暂存区开头，栈指针从 0 起算。

## 结构与字段

### 前端的中立结构

| 结构 | 字段 |
|---|---|
| `d3d12_rt_build_loc` | `buffer`（堆缓冲句柄）、`offset`、`size` |
| `d3d12_rt_build_sizes` | `result_size`、`build_scratch_size`、`update_scratch_size` |
| `d3d12_rt_postbuild_info` | `info_type`、`dest_buffer`、`dest_offset` |
| `d3d12_rt_build_args` | `desc`、`dest`、`scratch`、`src`、`postbuild_count`、`postbuilds` |
| `d3d12_rt_copy_args` | `mode`、`src_as`、`dst_as`、`src_address`、`dst_address` |
| `d3d12_rt_postbuild_args` | `info_type`、`dest_buffer`、`dest_offset`、`source_count`、`sources` |
| `d3d12_rt_stage` | `stage`（六个光追阶段之一的阶段位：光线生成 `0x100`、任意命中 `0x200`、最近命中 `0x400`、未命中 `0x800`、相交 `0x1000`、可调用 `0x2000`）、`spirv`、`spirv_size`、`entry_point` |
| `d3d12_rt_group` | `type`（通用 0、三角形命中组 1、程序化命中组 2）、`general`、`closest_hit`、`any_hit`、`intersection`：都是阶段数组的下标，组里没有该阶段时是 `0xffffffff` |
| `d3d12_rt_pipeline_desc` | `stage_count`、`stages`、`group_count`、`groups`、`max_recursion_depth`、`is_library`、`library_count`、`libraries`、`set_layouts[4]`、`push_constant_size`、`max_payload_size`、`max_hit_attribute_size`、`create_flags` |
| `d3d12_rt_region` | `address`（首条记录的 GPU 地址）、`size`（表的字节数）、`stride`（记录之间的步长，0 表示只有一条记录） |
| `d3d12_rt_trace_rays` | 四个 `d3d12_rt_region`（`raygen`、`miss`、`hit`、`callable`）与 `width`、`height`、`depth` |

`d3d12_rt_pipeline_desc` 的 `is_library` 为真时建成管线库；`libraries` 是链接进来的库，个数按 `library_count`；`set_layouts` 的四项依次是三套堆与状态对象自己的第 3 套；`push_constant_size` 为推常量范围的字节数，0 表示没有推常量；`max_payload_size` 与 `max_hit_attribute_size` 都为 0 时不带库接口；`create_flags` 是建管线时带的两位置，取值 `D3D12_RT_CREATE_SKIP_TRIANGLES`（`0x1000`）与 `D3D12_RT_CREATE_SKIP_AABBS`（`0x2000`），与 Vulkan 的同名位同值，同值由编译期断言核对。数组与四套布局只在调用期间读取。

- 四套布局是 PanVK 登记的四个 `VkDescriptorSetLayout`。它们是非分派句柄：64 位目标上是指针，32 位目标上是 `uint64_t`，两种目标上都是 8 字节。状态对象按四个 `uint64_t` 取这份登记，交给 `set_layouts` 时逐项经 `uintptr_t` 换成指针，与后端的句柄换算相同；32 位目标上 PanVK 的句柄由对象指针转成，高 32 位为 0。x86 与 x64、ARM64 的用户态驱动因此走同一条状态对象路径。

`d3d12_rt_build_desc` 与 `d3d12_rt_geometry` 见下表。PanVK 一侧的 `panvk_d3d12_rt_*` 与它们同形，字段逐个换算。

| `d3d12_rt_build_desc` 的字段 | 内容 |
|---|---|
| `type` | 顶层 0、底层 1 |
| `flags` | 五位构建标志的原值，不含 `PERFORM_UPDATE` |
| `update` | `PERFORM_UPDATE` 位 |
| `geometry_count`、`geometries` | 底层的几何个数与数组；顶层为 0 与空 |
| `instance_count`、`instance_address`、`instance_array_of_pointers` | 顶层的实例个数、数组地址与是否为指针数组 |

| `d3d12_rt_geometry` 的字段 | 内容 |
|---|---|
| `type`、`flags` | 几何类型（三角形 0、AABB 1）与两个几何标志 |
| `vertex_format`、`vertex_stride`、`vertex_count`、`vertex_address` | 三角形的顶点 |
| `index_type`、`index_address` | 三角形的索引 |
| `transform_address` | 3×4 变换的地址，0 表示不变换 |
| `aabb_stride`、`aabb_address` | 程序化图元的 AABB |
| `primitive_count`、`max_vertex` | 三角形个数或 AABB 个数；`max(1, VertexCount) − 1` |

### 加速结构的头部

字段偏移与大小见 [design.md](design.md) 的"加速结构的头部"。两项与工具可视化有关：`internal_node_end`（偏移 60，32 位）是编码一遍分配内部儿子结点的计数器的终值，相对 `bvh_offset`；`tools_decoded_size`（偏移 104，64 位）是解码结果字节数，按几何描述在录构建时算好。

底层结构的头部之后是几何表，每份几何 16 字节：

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `primitive_count` | 这份几何的图元数，即构建范围里的 `primitiveCount`，含未启用的 |
| 4 | `flags` | `VkGeometryFlagBitsKHR` 的取值 |
| 8 | `type` | `VkGeometryTypeKHR` 的取值 |
| 12 | `primitive_base` | 前面各份几何的图元数之和，本驱动比 RADV 多的一项 |

- 顶层结构不放表（`geometry_count` 为 0）：实例描述就是可视化的全部内容。
- 表一律写，不看构建标志：应用随时可能对任一结构要可视化。
- 格式版本是 3：版本 2 加了 `internal_node_end` 与 `tools_decoded_size`、底层结构在头部之后加几何表，版本 3 又在几何表之后加 OMM 链接表。`bvh_offset` 与结构大小的算式因此与旧版本不同，旧的序列化数据判为不兼容。

序列化头与 D3D12 的序列化头逐项对应：

| Vulkan 的字段（偏移） | D3D12 的字段（偏移） |
|---|---|
| `driver_uuid`（0） | `DriverOpaqueGUID`（0） |
| `accel_struct_compat`（16） | `DriverOpaqueVersioningData`（16） |
| `serialization_size`（32） | `SerializedSizeInBytesIncludingHeader`（32） |
| `compacted_size`（40） | `DeserializedSizeInBytes`（40） |
| `instance_count`（48） | `NumBottomLevelAccelerationStructurePointersAfterHeader`（48） |

两边的头都是 56 字节。

## 换算表

### 构建标志、几何标志与实例标志

| D3D12 | 值 | Vulkan |
|---|---|---|
| `ALLOW_UPDATE` | 0x01 | 同名 |
| `ALLOW_COMPACTION` | 0x02 | 同名 |
| `PREFER_FAST_TRACE` | 0x04 | 同名 |
| `PREFER_FAST_BUILD` | 0x08 | 同名 |
| `MINIMIZE_MEMORY` | 0x10 | 同名 |
| `PERFORM_UPDATE` | 0x20 | 不是标志，换成更新模式 |
| 几何 `OPAQUE` | 0x01 | 同名 |
| 几何 `NO_DUPLICATE_ANYHIT_INVOCATION` | 0x02 | 同名（没有光追管线时不影响结果） |
| 实例 `TRIANGLE_CULL_DISABLE` | 0x01 | 同名 |
| 实例 `TRIANGLE_FRONT_COUNTERCLOCKWISE` | 0x02 | 同名 |
| 实例 `FORCE_OPAQUE` | 0x04 | 同名 |
| 实例 `FORCE_NON_OPAQUE` | 0x08 | 同名 |

已知位的掩码：构建 0x3f、几何 0x03、实例 0x0f。表外的位拒绝。

### 顶点与索引格式

| DXGI 格式 | 中立编号（`VkFormat`） | 层级 |
|---|---|---|
| `R32G32_FLOAT` | 103 | 1.0 |
| `R32G32B32_FLOAT` | 106 | 1.0 |
| `R16G16_FLOAT` | 83 | 1.0 |
| `R16G16B16A16_FLOAT` | 97 | 1.0 |
| `R16G16_SNORM` | 78 | 1.0 |
| `R16G16B16A16_SNORM` | 92 | 1.0 |
| `R16G16B16A16_UNORM` | 91 | 1.1 |
| `R16G16_UNORM` | 77 | 1.1 |
| `R10G10B10A2_UNORM` | 64（`A2B10G10R10_UNORM_PACK32`） | 1.1 |
| `R8G8B8A8_UNORM` | 37 | 1.1 |
| `R8G8_UNORM` | 16 | 1.1 |
| `R8G8B8A8_SNORM` | 38 | 1.1 |
| `R8G8_SNORM` | 17 | 1.1 |

| DXGI 索引格式 | 中立编号（`VkIndexType`） |
|---|---|
| `UNKNOWN` | 1000165000（无索引） |
| `R16_UINT` | 0 |
| `R32_UINT` | 1 |

表外的格式拒绝，拒绝行写格式的原值。

### 拷贝模式与构建后信息

| D3D12 拷贝模式 | 值 | 中立编号 |
|---|---|---|
| `CLONE` | 0 | 0 |
| `COMPACT` | 1 | 1 |
| `SERIALIZE` | 3 | 2 |
| `DESERIALIZE` | 4 | 3 |
| `VISUALIZATION_DECODE_FOR_TOOLS` | 2 | 4（`VISUALIZE`，不是 Vulkan 的取值） |

| D3D12 构建后信息类型 | 值 | 目标字节数 |
|---|---|---|
| `COMPACTED_SIZE` | 0 | 8 |
| `TOOLS_VISUALIZATION` | 1 | 8 |
| `SERIALIZATION` | 2 | 16 |
| `CURRENT_SIZE` | 3 | 8 |

- 工具可视化沿用拷贝入口与它的参数结构：源取加速结构一侧的位置，目的取内存一侧的地址并另填目的缓冲的位置与"缓冲从偏移起的余下字节数"，后端不加表入口。格式与两遍解码见[设计](design.md)的"可视化解码"。
- `TOOLS_VISUALIZATION` 拷的是头部偏移 104 的 `tools_decoded_size`，8 字节；工具按它为解码结果分配缓冲。

### 对齐

| 对象 | 对齐 | 拒绝行写什么 |
|---|---|---|
| 加速结构的目标、源与草稿地址 | 256 | `DestAccelerationStructureData`／`ScratchAccelerationStructureData` 与原值 |
| 实例描述数组或指针数组 | 16 | `InstanceDescs` 与原值 |
| AABB 数组的地址 | 8 | `AABBs.StartAddress` 与原值 |
| 3×4 变换的地址（0 表示不变换） | 16 | 在构建输入核对之内 |
| 构建后信息的目标地址 | 8 | 第几个源、目标地址与 `DestBuffer` |

### 着色器表的下标与地址

| 量 | 算式 |
|---|---|
| 命中记录下标 | `(实例结点的 24 位实例记录偏移) + (sbtRecordOffset 的低 4 位) + 几何号 × (sbtRecordStride 的低 4 位)` |
| 未命中记录下标 | `missIndex` 的低 16 位 |
| 可调用记录下标 | `sbtRecordIndex` |
| 记录地址 | 表基址 + 步长 × 下标 |
| 记录指针（应用数据的起点） | 记录地址 + 32 |

- 光线生成表只有一条记录，不按下标取，记录指针是表基址加 32。
- 组句柄 32 字节，前 4 字节是组号（小端），其余 28 字节为 0。记录里的句柄全 0 是零组，不调用任何着色器。
- 规范原文见 [platform.md](platform.md) 的"着色器表的寻址"。

### 光线到工作组的折算

| 量 | 算式 |
|---|---|
| 线性调用下标 | `(工作组号.y × 组数.x + 工作组号.x) × 16 + 本组调用号.x` |
| 越界判定 | 线性下标不小于 `w × h × d` 时返回 |
| 启动下标 | `x = 下标 % w`、`y = (下标 / w) % h`、`z = 下标 / (w × h)` |
| 组数 | `n = ceil(w × h × d / 16)`、`组数.x = min(n, 65535)`、`组数.y = ceil(n / 65535)`、`组数.z = 1` |
| 三维之积为 0 | 三个组数都是 0，不派发 |
| 三维之积超过 `maxRayDispatchInvocationCount` | 直接派发拒绝并写原因；间接派发写 0 |

### 间接派发的三个维度

| 入口 | `rt_table_addr` 指向 | 换算着色器读三个维度的地址 | 换算着色器回写三个维度 |
|---|---|---|---|
| `vkCmdTraceRaysKHR` | 命令缓冲内存里的整份结构 | 不读，录制时已知 | 不需要 |
| `vkCmdTraceRaysIndirectKHR` | 驱动写的结构 | 应用的 `VkTraceRaysIndirectCommandKHR` | 写进驱动表的 `width`，即表基址加 88 |
| `vkCmdTraceRaysIndirect2KHR` | 应用给的整份结构 | 同一结构的 `width` | 不回写 |

- `VkTraceRaysIndirectCommand2KHR` 的 `width` 在偏移 88：十一个 8 字节的表字段之后是三个 32 位维度。
- 换算着色器只写三个 32 位组数到命令缓冲内存，紧接其后是现有间接计算派发读的三个字。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_VK_RT` | 进程的环境变量（PanVK 读） | `0` 关闭整组光追能力：`VK_KHR_acceleration_structure`、`VK_KHR_ray_query`、`VK_KHR_deferred_host_operations`、`VK_KHR_ray_tracing_maintenance1`、`VK_KHR_ray_tracing_pipeline`、`VK_EXT_pipeline_library_group_handles`、`VK_EXT_opacity_micromap`、`VK_EXT_ray_tracing_invocation_reorder` 八个扩展与它们的特性都不报告；未设、空串与其它取值都打开 | 打开 | 枚举物理设备时读一次，进程内复用 |
| `RK_VK_RT_STACK` | 进程的环境变量（PanVK 读，编译着色器时） | `<光追管线>,<光线查询>`：前者 `private` 或 4～64（共享栈项数），后者 `auto` 或 4～64；一侧非法时整项取缺省 | `16,auto` | 进程里第一次取值时读一次；进编译环境 |
| `RK_VK_RT_SWIZZLE` | 进程的环境变量（PanVK 读，编译光追管线与派发时） | `0` 按行排布、`1` 按 4×4 小块排布 | `0` | 同上；进编译环境，管线建立时记进管线 |
| `RK_VK_RT_BOX16` | 进程的环境变量（PanVK 读，构建与编译着色器时） | `0`、`1`（1 时编码产生 `box16`） | `0` | 同上；进编译环境 |
| `RK_VK_RT_BUILD` | 进程的环境变量（PanVK 读，构建与查预建大小时） | `<顶层>,<底层>`，各取 `auto`、`lbvh`、`ploc`；`hploc` 按非法值处理 | `auto,auto` | 同上；不进编译环境 |
| `RK_D3D12_RT_BATCH` | 进程的环境变量（D3D12 前端读） | `0` 每份构建立即录、`1` 连续的构建合成一批 | `1` | 建命令列表时读一次，存进列表对象 |

- 五个调优旋钮的作用、缺省值的依据与开发板读数见 [design.md](design.md) 的"性能的取法"。未设与空串取缺省值，非法值取缺省值并写一行说明（"日志行"）。

- 光线追踪层级没有开关：后端报光追管线时 1006 回答 11，否则回答 0 并按三条依据写原因。判定见 [design.md](design.md) 的"能力与开关"。
- `RK_VK_RT` 不是 `0` 让 PanVK 报告扩展，D3D12 一侧的层级随之为 11。设成 `0` 时 D3D12 一侧同样回答 0：前端按 PanVK 的同一判据判一次。
- 架构低于 10 时 PanVK 不报这组能力，`RK_VK_RT` 不起作用；D3D12 一侧同样回答 0，原因写架构号。
- 光追管线没有单独的开关。`RK_VK_RT=0` 时设备连 `VK_KHR_acceleration_structure` 也不报告，探针 `vkray` 在选设备这一步跳过，原因写 `no_acceleration_structure`。

## 日志行

### D3D12 前端

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnGetCaps: Type=1006 RaytracingTier=0 (NOT_SUPPORTED): <依据> (arch <架构号>, RK_VK_RT=<"0" 或 not "0">)` | 层级 0 的原因。依据有三条：`the adapter private info carries no GPU id (hw.valid=0), ...`、`PanVK reports the VK_KHR_ray_tracing_pipeline extension on arch 10 and above only`、`RK_VK_RT=0 turns off VK_KHR_ray_tracing_pipeline in PanVK` | 只写第一次 |
| `pfnGetRaytracingAccelerationStructurePrebuildInfo: device <设备> Type=<类型> Flags=0x<标志> NumDescs=<个数> pInfo=<NULL 或 non-NULL>: raytracing is not supported, wrote zero sizes (raytracing tier is 0: the adapter answers RaytracingTier 0, see the pfnGetCaps Type=1006 line for the reason)` | 层级为 0 时预建信息写 0 | 只写第一次 |
| `pfnGetRaytracingAccelerationStructurePrebuildInfo: device <设备> Type=<类型> (<顶层或底层>) Flags=0x<标志> NumDescs=<个数> pInfo=non-NULL: sizes result=<字节> (rounded up to <字节> for the 256-byte alignment) build_scratch=<字节> update_scratch=<字节>` | 层级不低于 1.0 时的预建信息 | 只写第一次 |
| `pfnGetRaytracingAccelerationStructurePrebuildInfo: device <设备> <字段>=<原值>: <原因短语>, wrote zero sizes` | 输入核对不通过 | 按字段只写第一次 |
| `pfnGetRaytracingAccelerationStructurePrebuildInfo: device <设备> Type=2 (OPACITY_MICROMAP_ARRAY) Flags=0x<标志> NumDescs=<个数> pInfo=non-NULL: sizes result=<字节> (rounded up to <字节> for the 128-byte alignment) build_scratch=<字节> update_scratch=<字节> triangles=<个数>` | OMM 数组（结构类型 2）的预建信息，`triangles` 是直方图各项之和 | 只写第一次 |
| `pfnBuildRaytracingAccelerationStructure: command list <列表> Dest=0x<地址> Scratch=0x<地址> Inputs.Type=2 (OPACITY_MICROMAP_ARRAY) Flags=0x<标志> NumDescs=<个数> DescsLayout=<布局> (<ARRAY 或 ARRAY_OF_POINTERS>) NumOmmHistogramEntries=<个数> InputBuffer=0x<地址> PerOmmDescs=0x<地址> StrideInBytes=<步长> NumPostbuildInfoDescs=<个数>` | OMM 数组构建的入参行；逐项描述为空时以 `OmmDesc=NULL NumPostbuildInfoDescs=<个数>` 结尾 | 详细开关打开时每次一行，否则第一次一行 |
| `pfnCheckDriverMatchingIdentifier: device <设备> SerializedDataType=<类型> pIdentifier=<NULL 或 non-NULL> DriverOpaqueGUID=<GUID> DriverOpaqueVersioningData=<十六进制>: return D3D12DDI_DRIVER_MATCHING_IDENTIFIER_<状态> (<值>)` | 驱动匹配标识的回答 | 按类型只写第一次 |
| `pfnBuildRaytracingAccelerationStructure: command list <列表> Dest=0x<地址> Source=0x<地址> Scratch=0x<地址> Inputs.Type=<类型> (<顶层或底层>) Flags=0x<标志> NumDescs=<个数> DescsLayout=<布局> (<ARRAY 或 ARRAY_OF_POINTERS>) ...` | 构建的入参行，顶层与底层各一种 | 详细开关打开时每次一行，否则第一次一行 |
| `pfnBuildRaytracingAccelerationStructure: command list <列表>: <字段>=<原值>, the call is not recorded` | 构建的拒绝原因 | 按字段只写第一次 |
| `pfnEmitRaytracingAccelerationStructurePostbuildInfo: command list <列表> Desc.InfoType=<类型> (<类型名>) Desc.DestBuffer=0x<地址> NumSourceAccelerationStructures=<个数>` | 构建后信息的入参行 | 同上 |
| `pfnCopyRaytracingAccelerationStructure: command list <列表> ...` | 拷贝的入参行 | 同上 |
| `pfnCreateShaderResourceView: descriptor heap <堆> index <下标> RaytracingAccelerationStructure.Location=0x<地址> is not 256-byte aligned, the descriptor is null` | 加速结构 SRV 的地址不对齐 | 只写第一次 |
| `pfnCreateCommandList: command list <列表>: RK_D3D12_RT_BATCH=<0\|1>` | 建列表时读到的批量合并取值 | 第一次建列表写，之后详细开关打开时写 |
| `pfnCreateCommandList: command list <列表>: RK_D3D12_RT_BATCH="<原文>" invalid (want 0 or 1), using 1` | 取值非法，改用缺省值 | 同上 |
| `<入口>: command list <列表>: <份数> raytracing build(s) recorded in one call (<原因>)` | 待建批一次交给后端；原因是触发冲刷的入口名，或 `type change`、`range overlap`、`batch full` | 批量合并打开、待建批不为空时每次冲刷写 |

### 状态对象、属性与派发

下表写本阶段的入口写出的行。前两行的 `where` 是入口名（`pfnCreateStateObject`、`pfnCalcPrivateStateObjectSize`、`pfnGetShaderIdentifier` 等），同一原因只写第一次。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `<入口>: state object <对象> created: raytracing pipeline 或 collection library, exports <个数>, stages <个数>, groups <个数>, linked libraries <个数>, merged collections <个数>, static samplers <个数>, max recursion depth <深度>, payload <字节数> bytes, attribute <字节数> bytes, push <字节数> bytes, default stack <字节数> bytes, library groups <个数>, pipeline <管线>, library <库>, state object flags 0x<标志>, additions <accepted 或 not given>, two step pipeline <built as a library plus a final pipeline 或 built as one>` | 对象建成。链接进来的库个数与并入本次翻译的延迟集合个数各一项；末尾三项写出 `ALLOW_STATE_OBJECT_ADDITIONS` 的取值与是否走"库加自链接"两步 | 每次建成一行 |
| `<入口>: state object <对象> created: parent <对象>, inherited exports <个数>, new exports <个数>, stages <个数>, groups <个数>, linked libraries <个数>, merged collections <个数>, static samplers <个数>, max recursion depth <深度>, pipeline flags 0x<标志>, payload <字节数> bytes, attribute <字节数> bytes, push <字节数> bytes, default stack <字节数> bytes, current stack <字节数> bytes, library groups <个数>, pipeline <管线>, library <库>` | 追加出来的对象建成。`inherited exports` 是父对象公开的那几项，`new exports` 是追加部分新加的；`current stack` 是建成时取父对象的值，`default stack` 是按公式算出的那个数 | 每次建成一行 |
| `<入口>: state object <对象> created: collection deferred, exports <个数>, kept for the state object that references it` | 集合带延迟编译标志，只留下整理好的子对象 | 每次建成一行 |
| `<入口>: state object <对象> rejected: <原因>, type <类型>, subobject <序号> (type 0x<类型>) 或 subobject (none), return 0x<返回码>` | 建立或求大小被拒，原因串里写字段与取值 | 同一原因只写第一次 |
| `<入口>: state object <对象> <rejected 或 created> input: type <类型>, <个数> subobject(s), DDI build <构建号>, raytracing tier <层级>` | 运行时交来的建立输入的总述。层级是适配器回答的 1006 `RaytracingTier`（0、10 或 11），与构建号一起定管线配置读哪一版结构。求大小被拒时对象写 `0000000000000000` | 同一入口、同一结局、同一状态对象类型在进程里第一次写出；之后详细开关打开时每次写出，关闭时只计数 |
| `<入口>: state object <对象> <rejected 或 created> input subobject <序号>: type 0x<类型> (<类型名>)<要点字段>` | 子对象数组的一项，每项一行。要点字段按类型写：配置的 `Flags`；根签名的句柄；DXIL 库码流的首个双字、`NumExports` 与导出名（改名时 `from` 后写原名）；已有集合的句柄、`NumExports` 与导出名；着色器配置的两个上限；管线配置的 `MaxTraceRecursionDepth`，按 `_0054` 读取时后接 ` (read as _0054)`，按 `_0075` 读取时（层级 1.1）另写 `dword at byte 4 (0075 Flags) 0x<值>`；命中组的 `HitGroupExport`、`Type`、三个导入名（没有写 `(none)`）与 `SummaryFlags`；函数摘要的 `NumExportedFunctions` 与 `OverallFlags`；`pDesc` 为空时写 `pDesc NULL` | 同上一行，最多写 64 项，多出的写 `<个数> more subobject(s) not written` |
| `<入口>: state object <对象> <rejected 或 created> input summary export <序号> "<名>" (mangled "<修饰名>"): Flags 0x<标志>, <个数> association(s): <序号> (0x<类型>) …` | 函数摘要的一个结点。关联子对象在子对象数组里时写序号与类型，指向数组之外（被引用集合的子对象）时写 `outside <地址> (0x<类型>)`，空指针写 `NULL` | 同上一行，每份摘要最多写 64 个结点，多出的写 `<个数> more summary export(s) not written` |
| `<入口>: state object <对象> rejected: export "<名>" (mangled "<修饰名>", stage <阶段>) of DXIL library subobject <序号> 或 existing collection subobject <序号> could not be translated: <原因>, return E_FAIL (0x80004005)` | 一段 SPIR-V 翻译失败，写出导出名、来源子对象与翻译库的原因 | 同一原因只写第一次 |
| `<入口>: state object <对象> static sampler set created: set <套号>, <个数> sampler(s)` | 状态对象的第 3 套建成 | 每次建成一行 |
| `<入口>: state object <对象>: existing collection subobject <序号> is merged and retranslated: its local root signature subobject <序号> (space <空间>, register <寄存器>) carries static samplers and sits at set 3 index <起点> here, not at <起点> as it did when the collection was built` | 链接进来的已编译集合自带局部静态采样器，而它的块起点被挪动：这份集合改为并入本次翻译、按本对象的第 3 套重译。前面那个起点是本次合并表里的，后面那个是集合建库时的 | 每个被挪动块起点的集合一行 |
| `pfnGetShaderIdentifier: state object <对象> ... no identifier is returned` | 标识查询返回空：`pExportName is NULL`、名字是组里的单个着色器、名字不在导出表、导出没有组、对象没有建成 | 按名字只写第一次 |
| `pfnGetShaderStackSize: state object <对象> ... return 0xffffffff` | 栈大小查询取不到：名字没有后缀、后缀不是组里有的位置、名字不在导出表、对象没有建成 | 按名字只写第一次 |
| `pfnSetPipelineStackSize: state object <对象>: pipeline stack size <字节数> byte(s) set (previous <字节数> byte(s))` | 管线栈大小改写成功 | 详细开关打开时 |
| `pfnSetPipelineStackSize: state object <对象> of type <类型> (not a raytracing pipeline): the pipeline stack size <字节数> byte(s) is ignored, the current value stays <字节数> byte(s)` | 对集合设定栈大小，忽略 | 只写第一次 |
| `pfnSetPipelineState1: command list <列表> ... the ray tracing pipeline state is not set` | 设光追管线被拒：句柄为空或对象不是建成的光追管线 | 只写第一次 |
| `pfnDispatchRays: command list <列表>: <字段>=<取值>, the ray dispatch is skipped` | 派发被拒：没有光追管线、表起点不对齐、步长越界、三维之积超过 2^30、没有计算根签名。后端缺失或失败另有以 `the ray dispatch is not recorded` 结尾的行，并按录制中的失败处理 | 按原因只写第一次 |
| `pfnDispatchRays: command list <列表>: grid <w>x<h>x<d> recorded: state object <对象>, pipeline <管线>, stack size <字节数>, raygen 0x<地址> size <字节数>, miss stride <字节数>, hit stride <字节数>, callable stride <字节数>` | 一次派发已录 | 详细开关打开时 |
| `pfnDispatchRays: command list <列表>: the thread grid <w>x<h>x<d> contains a zero, nothing recorded` | 任一维为 0，不录（规范规定此时不发线程） | 详细开关打开时 |
| `pfnExecuteIndirect: command list <列表>: the count rewrite reads the ray dispatch arguments of <个数> command(s) at 0x<地址> (byte stride <字节数>) into <个数> set(s) at 0x<地址>` | 间接光追的计数改写已录：读每条命令的动作参数，写进命令池的临时缓冲 | 详细开关打开时 |
| `pfnExecuteIndirect: command list <列表>: <个数> ray dispatch command(s) recorded: byte stride <字节数>, count buffer rewritten into the command pool scratch 或 argument buffer read directly, pipeline <管线>` | 间接光追逐条录完 | 详细开关打开时 |
| `pfnExecuteIndirect: command list <列表>: command pool <池> could not provide <字节数> bytes of scratch (HRESULT 0x<码>), the indirect execution is not recorded` | 计数改写的临时缓冲不足 | 只写第一次 |
| `pfnExecuteIndirect: command list <列表>: <个数> commands cannot be covered by one internal shader dispatch, the indirect execution is skipped` | 条数超过一次内部着色器派发的覆盖范围 | 只写第一次 |
| `pfnExecuteIndirect: command list <列表>: backend cmd_trace_rays_indirect2 returned HRESULT 0x<码> at command <序号> of <个数>, the rest is not recorded` | 后端逐条派发失败，余下的条不录 | 只写第一次 |

DXIL 库子对象的码流被拒时，拒绝行（上表第三行）里的原因串是下面三种之一（原文）。子对象号之后是形态、首个双字与长度，形态写 `DXBC container` 或 `DXIL program`，头的大小分别是 32 与 24 字节：

- `DXIL library subobject <序号> is neither a DXBC container nor a DXIL program (first dword 0x<值>, dword at byte 8 0x<值>), length unknown`
- `DXIL library subobject <序号> is a <形态> (first dword 0x<值>) of <字节数> bytes, smaller than its <头的大小>-byte header`
- `DXIL library subobject <序号> is a <形态> (first dword 0x<值>) of <字节数> bytes, above the 67108864-byte limit`

关联、配置与集合被拒时，原因串是下面几种之一（原文）：

- `export "<名>" is associated with two <global 或 local> root signatures (subobject <序号> and <序号>) that reference different root signature objects (<句柄> and <句柄>)`：同一导出关联两个指向不同根签名对象的根签名子对象。同一子对象重复出现、或两个子对象指向同一个根签名对象时不拒绝。
- `export "<名>" uses a shader config subobject (max payload <字节数>, max attribute <字节数>) but the state object's shader config is subobject <序号> (max payload <字节数>, max attribute <字节数>); the shader configs of a state object have to match`，管线配置的同类行把两个上限换成 `(MaxTraceRecursionDepth <深度>)`：同一状态对象里的配置取值不一致。
- `hit group "<名>" (subobject <序号>) has SummaryFlags 0x<标志>; a raytracing pipeline state object has to be fully resolved, so unresolved hit groups are only allowed in a collection`：光追管线的命中组带未解析标志。
- `export "<名>" of subobject <序号> would be export <序号> of the state object; at most <个数> are accepted`：追加命中组或集合导出时导出表已满。
- `existing collection subobject <序号> has a shader config (max payload <字节数>, max attribute <字节数>) that differs from the state object's (max payload <字节数>, max attribute <字节数>); the shader configs of a raytracing pipeline have to match`，管线配置的同类行把两个上限换成 `(MaxTraceRecursionDepth <深度>)`：被引用集合的配置与管线的不一致。
- `existing collection subobject <序号> exports "<名>" (export <序号> of its export table), which is not an export of that collection`、`export <序号> of existing collection subobject <序号> has a NULL Name`：`EXISTING_COLLECTION` 的导出表写了集合没有的名字或空名字。

### PanVK 一侧

| 日志行（原文） | 含义 |
|---|---|
| `panvk: ray tracing tuning build=<顶层>,<底层> stack=<光追管线>,<光线查询> swizzle=<0\|1> box16=<0\|1>` | 四个 PanVK 调优旋钮的实际取值，进程里写一次；某个旋钮非法时后面依次接它的原文、合法取值与改用的值 |
| `panvk_d3d12: the raytracing entry is not available: the internal logical device <设备> does not have VK_KHR_acceleration_structure enabled (the physical device does not report it, or the test switch RK_VK_RT is off)` | 五个后端入口的前提不成立 |
| `panvk_d3d12: the raytracing build is not recorded: ...` | 构建的拒绝原因，按字段只写第一次 |
| `panvk_d3d12: the raytracing copy (mode <模式>) is not recorded: ...` | 拷贝的拒绝原因 |
| `panvk_d3d12: the raytracing copy (tools visualization) is not recorded: the src buffer is <NULL 或 given> at offset 0x<偏移> of a <字节数>-byte buffer, the dst buffer is ..., the dst address is 0x<地址>; the source is an acceleration structure and the destination is a non-zero address in a buffer with room left` | 工具可视化的参数不成立：源、目的缓冲、余下字节数或目的地址有一项不合格 |
| `panvk_d3d12: the raytracing copy (tools visualization) is not recorded: the internal logical device <设备> has no decode entry, the acceleration structure support is off` | 内部逻辑设备没有装备可视化的解码入口 |
| `panvk_d3d12: the raytracing copy is not recorded: mode <模式> is not one of clone (0), compact (1), serialize (2), deserialize (3) and the tools visualization mode (4)` | 拷贝模式的中立编号表外 |
| `panvk_d3d12: the raytracing postbuild info is not recorded: ...` | 构建后信息的拒绝原因 |
| `panvk: the acceleration structure command is not recorded (object=command buffer <命令缓冲>, field=<字段>, value=<VkResult>)` | 公共构建或拷贝的管线、布局失败 |
| `panvk: ray tracing support <enabled 或 disabled 或 not supported> (v<架构>, RK_VK_RT=<原文或 unset>); VK_KHR_acceleration_structure, VK_KHR_ray_query, VK_KHR_deferred_host_operations, VK_KHR_ray_tracing_maintenance1, VK_KHR_ray_tracing_pipeline, VK_EXT_pipeline_library_group_handles, VK_EXT_opacity_micromap and VK_EXT_ray_tracing_invocation_reorder follow this switch; ...` | 物理设备的开关行，枚举物理设备时一行；八个扩展与十一项特性都随这个开关，层级 1.2 的两项也在其中 |
| `panvk: the micromap command is not recorded (object=command buffer <命令缓冲>, field=<字段>, value=<VkResult>)` | 微贴图的构建、拷贝或查询录不进去：管线、布局或派发失败，`field` 是失败的那一步 | 只写第一次 |

### 光追管线

下表写消息正文；前缀由公共日志按调用方式加上。同一原因只写第一次。

| 日志行（正文） | 含义 |
|---|---|
| `ray tracing pipeline create failed: stage <阶段号> (stage bit 0x<阶段位>, <阶段名>) did not convert to NIR` | 阶段转 NIR 失败 |
| `ray tracing pipeline create rejected: stage <阶段号> (<阶段名>) declares <字节数> bytes of hit attributes, more than maxRayHitAttributeSize <上限>` | 命中属性块超限 |
| `ray tracing pipeline create rejected: layout is VK_NULL_HANDLE (<阶段数> stage(s), <组数> group(s), flags 0x<标志>)` | 非库管线没有布局 |
| `ray tracing pipeline create rejected: group <组号> has type <类型>; expected GENERAL(0), TRIANGLES_HIT_GROUP(1) or PROCEDURAL_HIT_GROUP(2)` | 组类型表外 |
| `ray tracing pipeline create rejected: pLibraries[<下标>] ...` | 库的某一项不是带 LIBRARY 位的光追管线 |
| `ray tracing pipeline create rejected: pLibraries[<下标>] <库> has maxPipelineRayRecursionDepth <值>, not the pipeline's <值> (...)` | 库的递归深度与最终管线不等 |
| `ray tracing pipeline create rejected: stage <阶段号> (<阶段名>) declares <字节数> byte(s) of payload, more than maxPipelineRayPayloadSize <上限> from pLibraryInterface (...)` | 载荷超过库接口的上限 |
| `ray tracing pipeline create rejected: stage <阶段号> (<阶段名>) declares <字节数> byte(s) of hit attributes, more than maxPipelineRayHitAttributeSize <上限> from pLibraryInterface (...)` | 命中属性超过库接口的上限 |
| `ray tracing pipeline create rejected: pipeline <管线> stage <阶段号> (<阶段名>) has <条数> trace_ray instruction(s); ...` | 任意命中或相交阶段里有 `trace_ray`，两条路径都不支持 |
| `ray tracing pipeline create rejected: pipeline <管线> (<阶段数> stage(s), <组数> group(s)) has no stage that can be split for the dispatch loop path; ...` | 循环调度路径一段都切不出来 |
| `ray tracing pipeline create rejected: pipeline <管线> (...) produced no dispatch segment` | 切分成功但生成函数返回空 |
| `ray tracing pipeline create rejected: pipeline <管线> (<阶段数> stage(s), <组数> group(s), maxPipelineRayRecursionDepth <深度>, dynamic stack size <yes 或 no>) needs a <字节数>-byte ray tracing stack, more than the <上限> bytes one thread can hold` | 循环调度路径的栈容量超过 2^28 字节 |
| `ray tracing pipeline create failed: pipeline <管线> (...) did not compile; the <路径名> compute shader needs <字节数> bytes of scratch` | 整管线编译失败，路径名是 `monolithic` 或 `dispatch loop` |
| `ray tracing pipeline <管线> (<阶段数> stage(s), <组数> group(s)) uses the dispatch loop path because of <原因>` | 选上循环调度路径，原因有 `50 or more stages`、`a callable shader`、`trace_ray in a closest-hit or miss shader` |
| `ray tracing shader group handles rejected: dataSize <字节数> is smaller than groupCount <组数> x 32 bytes = <字节数> (firstGroup <下标>, pipeline <管线>)` | 组句柄查询的缓冲不足 |
| `ray tracing shader group stack size rejected: group <组号> is not smaller than the pipeline's group count <组数> (pipeline <管线>)` | 组栈大小查询的组号越界 |
| `pipeline binary create rejected: <pipeline 或 create info> <对象> is a ray tracing pipeline (...); this driver does not produce pipeline binaries for ray tracing pipelines, so the internal cache has no entry` | 光追管线的管线二进制请求 |
| `pipeline key query rejected: create info <结构> lists a ray tracing pipeline (sType 0x<类型>, pLibraryInfo <set 或 NULL>); ...` | 光追管线的键查询 |

派发一侧的日志行：

| 日志行（原文） | 含义 |
|---|---|
| `panvk: trace rays rejected: launch size <w>x<h>x<d> = <积> invocations exceeds maxRayDispatchInvocationCount <上限> (command buffer <命令缓冲>)` | 直接派发的三维之积超限 |
| `panvk: trace rays skipped: no ray tracing pipeline with a compiled shader is bound (command buffer <命令缓冲>, launch <w>x<h>x<d>, groups <x>x<y>x<z>)` | 直接派发时没有可用的着色器 |
| `panvk: indirect trace rays skipped: no ray tracing pipeline with a compiled shader is bound (command buffer <命令缓冲>, launch size at device address 0x<地址>)` | 两种间接派发的同一前提 |
| `panvk: trace rays skipped: <字节数> bytes for the trace rays command structure could not be allocated (...)` | 派发表的内存不足 |
| `panvk: indirect trace rays skipped: <字节数> bytes for the workgroup counts could not be allocated (...)` | 组数的内存不足 |
| `panvk: indirect trace rays skipped: the launch size conversion pipeline could not be created (object=command buffer <命令缓冲>, field=pipeline, value=<VkResult>)` | 换算着色器的管线创建失败 |
| `panvk: trace rays: stack size <字节数> bytes set on command buffer <命令缓冲> exceeds the <字节数>-byte ray tracing stack compiled into pipeline <管线>; dispatching anyway, shader calls nested deeper than the compiled stack are not supported` | 警告：本次的栈大小超过编进着色器的栈容量，仍然派发 |
| `panvk: trace rays: ray tracing pipeline <管线> was created with VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR but vkCmdSetRayTracingPipelineStackSizeKHR was not called on command buffer <命令缓冲> before the trace command; using the default stack size <字节数> bytes` | 要求动态栈但没有设置，按缺省值派发 |
| `panvk_d3d12: the indirect ray tracing dispatch is refused: device is <NULL 或 valid>, command buffer is <...>, buffer is <...> (all three are required), offset 0x<偏移>` | 后端 `cmd_trace_rays_indirect2` 的参数不成立 |
| `panvk_d3d12: the indirect ray tracing dispatch is refused: rayTracingPipelineTraceRaysIndirect2 is not enabled on device <设备> (VK_KHR_ray_tracing_maintenance1 is <enabled 或 not enabled>), buffer <缓冲>, offset 0x<偏移>` | 间接派发的特性没有启用：物理设备没有报告 |
| `panvk_d3d12: indirect state ray dispatch rejected: ...` | 改根参数的间接光追派发被拒：参数、架构、补丁项、步长、设备地址或扩展、特性、分发表入口各一条 |

## Vulkan 一侧的取值

### 扩展

| 扩展 | 报告条件 |
|---|---|
| `VK_KHR_acceleration_structure` | 架构 10 及以上且 `RK_VK_RT` 打开 |
| `VK_KHR_ray_query` | 同上 |
| `VK_KHR_deferred_host_operations` | 同上（加速结构的依赖） |
| `VK_KHR_ray_tracing_maintenance1` | 同上（光线查询的依赖） |
| `VK_KHR_ray_tracing_pipeline` | 同上（两个依赖 `VK_KHR_spirv_1_4` 与 `VK_KHR_shader_float_controls` 在架构 10 及以上常报） |
| `VK_EXT_pipeline_library_group_handles` | 同上；没有单独的开关（依赖光追管线与管线库，`VK_KHR_pipeline_library` 常报） |
| `VK_EXT_opacity_micromap` | 同上；没有单独的开关（"不透明度微图"） |
| `VK_EXT_ray_tracing_invocation_reorder` | 同上；没有单独的开关（"命中对象"） |

### 特性

| 特性 | 取值 |
|---|---|
| `accelerationStructure` | 真 |
| `rayQuery` | 真 |
| `descriptorBindingAccelerationStructureUpdateAfterBind` | 真 |
| `rayTracingMaintenance1` | 真 |
| `accelerationStructureCaptureReplay` | 假 |
| `accelerationStructureIndirectBuild` | 假 |
| `accelerationStructureHostCommands` | 假 |
| `rayTracingPipeline` | 真 |
| `rayTracingPipelineShaderGroupHandleCaptureReplay` | 假 |
| `rayTracingPipelineShaderGroupHandleCaptureReplayMixed` | 假 |
| `rayTracingPipelineTraceRaysIndirect` | 真 |
| `rayTraversalPrimitiveCulling` | 真 |
| `rayTracingPipelineTraceRaysIndirect2` | 真 |
| `pipelineLibraryGroupHandles` | 真 |
| `micromap` | 真 |
| `micromapCaptureReplay` | 假 |
| `micromapHostCommands` | 假 |
| `rayTracingInvocationReorder` | 真 |

- 四个光追管线特性为真：管线、间接派发、原语剔除、间接二。两个捕获重放特性为假：组句柄由设备级计数器分配，不能由应用给定。
- `pipelineLibraryGroupHandles` 为真：同样因为组句柄由设备级计数器分配，链接管线库时 `panvk_rt_group_rebase` 原样复制句柄，库里查到的句柄与链接后管线中同一组的句柄逐位相同，这正是规范对这一特性的要求；D3D12 取集合的着色器标识要用它。
- 不透明度微图的 `micromap` 为真，捕获重放与主机端命令为假：本驱动不做这两项，与加速结构一侧相同。
- `rayTracingInvocationReorder` 为真而重排为空操作：命中对象的遍历、记录与执行是完整实现（"命中对象"）。
- 取值照 lavapipe 与 RADV [参考: mesa/src/gallium/frontends/lavapipe/lvp_device.c:639-643]。

### 属性

| 属性 | 取值 |
|---|---|
| `maxGeometryCount` | 2^24（16777216） |
| `maxInstanceCount` | 2^24（16777216） |
| `maxPrimitiveCount` | 2^29（536870912） |
| `maxPerStageDescriptorAccelerationStructures` | 存储缓冲同一组上限，架构 10 上是 2^20 |
| `maxPerStageDescriptorUpdateAfterBindAccelerationStructures` | 同上 |
| `maxDescriptorSetAccelerationStructures` | 同上 |
| `maxDescriptorSetUpdateAfterBindAccelerationStructures` | 同上 |
| `minAccelerationStructureScratchOffsetAlignment` | 128 |

光线追踪管线的八项属性：

| 属性 | 取值 | 规范要求 |
|---|---|---|
| `shaderGroupHandleSize` | 32 | 恰为 32 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7259-7261] |
| `maxRayRecursionDepth` | 31 | 不小于 1 |
| `maxShaderGroupStride` | 16384 | 不小于 4096 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7262-7263] |
| `shaderGroupBaseAlignment` | 32 | 不大于 64，2 的幂 |
| `shaderGroupHandleCaptureReplaySize` | 0 | 不大于 64 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7291] |
| `maxRayDispatchInvocationCount` | 2^30 | 不小于 2^30 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7292-7294] |
| `shaderGroupHandleAlignment` | 16 | 不大于 32，2 的幂 |
| `maxRayHitAttributeSize` | 32 | 不小于 32 |

- 不报光追能力时八项全 0。
- `shaderGroupHandleSize` 取 32，也是 `vkGetRayTracingShaderGroupHandlesKHR` 每组的步长。
- `maxRayRecursionDepth` 取 31，D3D12 的上限也是 31。
- `maxShaderGroupStride` 与 `shaderGroupHandleAlignment` 照 lavapipe 与 RADV 取值。
- `shaderGroupBaseAlignment` 取 32，lavapipe 的注释写明更小的对齐下 Doom Eternal 出错。
- `maxRayDispatchInvocationCount` 取规范下限，派发的拒绝判据用同一个数。
- `shaderGroupHandleCaptureReplaySize` 取 0，与不报捕获重放特性一致。
- 取值照 lavapipe 与 RADV [参考: mesa/src/gallium/frontends/lavapipe/lvp_device.c:1306-1315]、[参考: mesa/src/amd/vulkan/radv_physical_device.c:2016-2025]。

不透明度微图与命中对象的四项属性：

| 属性 | 取值 | 说明 |
|---|---|---|
| `maxOpacity2StateSubdivisionLevel` | 12 | DXR 的上限，本驱动能构建到这个细分级 |
| `maxOpacity4StateSubdivisionLevel` | 12 | 同上 |
| `rayTracingInvocationReorderReorderingHint` | `VK_RAY_TRACING_INVOCATION_REORDER_MODE_NONE_EXT` | 重排是空操作 |
| `maxShaderBindingTableRecordIndex` | 2^28 − 1 | 着色器表下标是 32 位操作数，取规范下限 |

- 不报对应的扩展时四项全 0。

`minAccelerationStructureScratchOffsetAlignment` 取 128 与 Turnip 相同；RADV 取 256，为了 DOOM: The Dark Ages 的兼容。D3D12 要求加速结构的地址按 256 字节对齐，256 是 128 的倍数，两边换算不受影响。

### 内部的设备入口

`panvk_d3d12_internal_rt_build_sizes`、`_cmd_rt_build`、`_cmd_rt_copy`、`_cmd_rt_postbuild_info`、`_rt_driver_identifier` 的调用规则写在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_rt.h`）的"光线追踪"一节。前四个在失败时返回 `VkResult`，最后一个返回 `bool`。参数不合法时写原因并返回 `VK_ERROR_INITIALIZATION_FAILED`，公共构建的录制失败返回它的 `VkResult`。

不透明度微图另有三项：`panvk_d3d12_internal_rt_omm_build_sizes`（返回 `bool`，失败时三个大小写 0）、`_cmd_rt_omm_build`（返回 `VkResult`）、`_rt_omm_driver_identifier`（返回 `bool`，写满 32 字节）。三项的前提与上一段相同；构建的中立描述按"细分级 × 格式"的 26 组项数交，三角形几何的 OMM 链接随构建描述一起交（"不透明度微图"）。

## 已知限制

| 限制 | 返回值与现象 | 依据与说明 |
|---|---|---|
| 任意命中或相交阶段里有 `trace_ray` | `vkCreateRayTracingPipelinesKHR` 返回 `VK_ERROR_FEATURE_NOT_PRESENT`；日志写阶段号、阶段种类与该阶段的 `trace_ray` 条数 | 单体路径会随嵌套层数重复内联同一个阶段；循环调度路径的遍历段不可挂起与恢复。见 [design.md](design.md) 的"已知限制" |
| 光追管线不出管线二进制 | `vkCreatePipelineBinariesKHR` 返回 `VK_PIPELINE_BINARY_MISSING_KHR`；`vkGetPipelineKeyKHR` 返回 `VK_ERROR_FEATURE_NOT_PRESENT` | 光追管线不进管线缓存；公共实现按 `struct vk_rt_pipeline` 取阶段表会访问无效地址 |
| 光追管线不进 `VkPipelineCache` | 创建时的 `VkPipelineCache` 与延迟操作句柄都不使用 | 缓存键要为整管线另设，光追管线的缓存属于性能工作 |
| 命中属性块不超过 32 字节 | 超过时建管线返回 `VK_ERROR_INITIALIZATION_FAILED` | 物理设备报告的 `maxRayHitAttributeSize` 是 32 |
| 单体路径没有栈 | 栈大小恒为 0，动态栈大小对该路径不生效 | 单体路径把全部阶段展开成一个直线程序，没有压栈 |
| 循环调度路径的栈容量在建管线时定下 | 可调用着色器嵌套超过 2 层（带动态栈大小的管线超过 31 层）时栈越过声明的暂存区，驱动查不出来；应用给的栈大小超过栈容量时写一次警告 | 预处理只给声明的暂存区分配存储，栈不能在派发时加大；做法与层数照 lavapipe，见 [design.md](design.md) 的"栈大小与栈容量" |
| 局部根签名与全局根签名寄存器重叠的核对不看 `ShaderVisibility` | 可见性不同的两组参数同样回 `E_INVALIDARG` | 保守拒绝。规范要求两者的寄存器不重叠，正常的着色器不会遇到 |
| 命中组名的拆分按第一个 `::` 切 | 名字里带单个 `:` 的形式与参考实现（按第一个 `:` 切）结果不同 | 规范的名字形式（`组名::着色器种类`）下两者结果相同 |
| 单测内嵌的库字节与探针生成头可能不同步 | 只影响单测是否仍代表探针生成头的语料，不影响驱动行为 | 两处由不同路径产生，改动一处时另一处要同步 |
| 集合带外部依赖且确实缺定义 | 建立时回 `E_INVALIDARG` 并写原因 | 集合必须自洽，追加部分同样必须自洽，`AddToStateObject` 补不上这类定义 |
| 有局部静态采样器时全局根签名之间仍要按位置对齐 | 全局根签名不止一个而采样器表按位置对不上时回 `E_NOTIMPL` | 只有全局采样器时这类组合允许（派发按当前计算根签名选那一套）；要合并建第 3 套时一套表表达不了两种全局序号。链接进来的已编译集合自带局部静态采样器时，它自己的全局根签名与管线的对不上同样落进这一类 |
| 非延迟编译的集合同样建自己的一套第 3 套 | 派发不使用它 | 光追派发用最终管线的那一套；多出的一次分配只在集合对象上 |
| `record_from_query` 记三角形命中时不取 AABB 才用的命中种类操作数 | 三角形命中的命中种类按命中记录取，与规范规定的值相同 | 这一项只在已提交的是 AABB 相交时有意义，三角形几何忽略它（"命中对象"） |
| 一个着色器里的命中对象变量超过 8 个 | 多出的变量保留内建，由后端报未处理的指令 | 上限是驱动侧的实现限制，实际着色器远达不到 |
| D3D12 一侧的 SER 没有开发板切片 | 只在主机侧的端到端单测里验证 | 两种运行时都把着色器模型 6.9 截到 6.8，应用无法创建 6.9 的着色器（[platform.md](platform.md) 的"层级 1.2 的现状"） |
