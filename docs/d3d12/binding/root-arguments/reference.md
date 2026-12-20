# 计算根参数的参考

上级：[根参数（计算）](README.md)。语义见 [design.md](design.md)。

## 函数

前两个参数都是 `struct d3d12_root_heaps *` 与 `struct d3d12_root_state *`。命令列表用它们替换 DDI 原型里的命令列表句柄。从第三个参数起与原型一致。这些函数都没有返回值。

带入口名的通用版是设置函数的实现：`entry` 参数是 DDI 入口名，写进日志行首并作"只写第一次"的计数调用点。计算一侧的函数名保留，是通用版的薄包装；图形一侧的七个入口直接调通用版，见[图形根参数的参考](../../gfx-pipelines/gfx-root-args/reference.md)。

| 函数 | DDI 原型 | 第三个参数起 |
|---|---|---|
| `d3d12_cmd_set_descriptor_heaps` | `PFND3D12DDI_SET_DESCRIPTOR_HEAPS_0003` | `NumDescriptorHeaps`，`pDescriptorHeaps` |
| `d3d12_cmd_set_root_signature`（通用版） | `PFND3D12DDI_SET_ROOT_SIGNATURE` | `entry`，`hRootSignature` |
| `d3d12_cmd_set_root_descriptor_table`（通用版） | `PFND3D12DDI_SET_ROOT_DESCRIPTOR_TABLE` | `entry`，`RootParameterIndex`，`BaseDescriptor` |
| `d3d12_cmd_set_root_32bit_constant`（通用版） | `PFND3D12DDI_SET_ROOT_32BIT_CONSTANT` | `entry`，`RootParameterIndex`，`SrcData`，`DestOffsetIn32BitValues` |
| `d3d12_cmd_set_root_32bit_constants`（通用版） | `PFND3D12DDI_SET_ROOT_32BIT_CONSTANTS_0003` | `entry`，`RootParameterIndex`，`Num32BitValuesToSet`，`pSrcData`，`DestOffsetIn32BitValues` |
| `d3d12_cmd_set_root_constant_buffer_view`（通用版） | `PFND3D12DDI_SET_ROOT_BUFFER_VIEW` | `entry`，`RootParameterIndex`，`BufferLocation` |
| `d3d12_cmd_set_root_shader_resource_view`（通用版） | `PFND3D12DDI_SET_ROOT_BUFFER_VIEW` | 同上，要求的类型是 SRV |
| `d3d12_cmd_set_root_unordered_access_view`（通用版） | `PFND3D12DDI_SET_ROOT_BUFFER_VIEW` | 同上，要求的类型是 UAV |
| `d3d12_cmd_set_compute_root_signature` 等七个 | 与对应行相同 | 与对应行相同，少 `entry`（薄包装交计算入口名） |
| `d3d12_cmd_clear_root_arguments` | `PFND3D12DDI_CLEAR_ROOT_ARGUMENTS` | 无 |

原型见 [SDK: um/d3d12umddi.h:1929-1959] 与 [SDK: um/d3d12umddi.h:2984]。命令列表表里，计算根参数是 `pfnSetDescriptorHeaps`、`pfnSetComputeRootSignature`、`pfnSetComputeRootDescriptorTable`、`pfnSetComputeRoot32BitConstant`、`pfnSetComputeRoot32BitConstants`、`pfnSetComputeRootConstantBufferView`、`pfnSetComputeRootShaderResourceView`、`pfnSetComputeRootUnorderedAccessView`、`pfnClearRootArguments`。

`d3d12_cmd_root_reset` 与 `d3d12_cmd_root_invalidate` 不是 DDI 入口。前者在命令列表 `Reset` 时调用，后者在换 PanVK 命令缓冲与内部计算着色器派发之后调用。

`d3d12_root_apply_compute` 与 `d3d12_root_apply_graphics` 也不是 DDI 入口。前者派发计算前调用，后者绘制前调用。参数是 `struct d3d12_device *`、两份状态，以及不透明的命令缓冲指针。返回 `HRESULT`。没有根签名、或设备与两份状态有空指针时返回 `E_INVALIDARG`（`0x80070057`）。后端失败时返回后端的 `HRESULT`，不另行改写。

推常量字数超过 64 时返回 `E_INVALIDARG`（`0x80070057`）；需要绑定或推常量而设备后端为空，或所需的 `cmd_bind_heap_sets`、`cmd_push_root` 入口为空时返回 `E_FAIL`（`0x80004005`）。

绑定调用 `cmd_bind_heap_sets`。推常量调用 `cmd_push_root`。计算的 `stages` 是 `0x20`（`VkShaderStageFlags` 的计算阶段），图形的 `stages` 是 `0x1F`（全部图形阶段）。四套按套号 0、1、2、3 排列，第 3 套是当前根签名的静态采样器集合，根签名没有静态采样器时为空。推常量从双字 0 开始，个数是根签名的 `push_constant_dwords`。个数为 0 时不调用 `cmd_push_root`。

`pDescriptorHeaps` 在个数大于 0 时不得为空。`pSrcData` 在 `Num32BitValuesToSet` 大于 0 时不得为空。根签名句柄按值传入，空的 `pDrvPrivate` 表示取消。

本模块不填写命令列表表，也不调用 `pfnSetErrorCb`。

## 日志行

拒绝是关键行。同一原因只写第一次，之后计数。当一次调用里同一类型出现多次时，驱动留下最后一项，并写出一行。当同一种类型在之后的调用里再次出现多次时，不再写整行，只计数。CBV/SRV/UAV 与采样器各自记下第一次。

| 触发 | 日志行 |
|---|---|
| 状态指针为空 | `<入口>: root heaps <地址> root state <地址>, a state pointer is NULL, this call is ignored` |
| 堆列表为空且个数大于 0 | `pfnSetDescriptorHeaps: ... NumDescriptorHeaps <n> but pDescriptorHeaps is NULL, this call is ignored` |
| 堆还没有建成 | `pfnSetDescriptorHeaps: ... index <i>: descriptor heap <地址> has not been created, this call is ignored` |
| 类型不是视图堆或采样器堆 | `pfnSetDescriptorHeaps: ... type <名> (<值>) is not CBV_SRV_UAV or SAMPLER, this call is ignored` |
| 堆不是着色器可见 | `pfnSetDescriptorHeaps: ... descriptor heap <地址> is not shader visible, this call is ignored` |
| 同一类型在一次调用里出现多次（该类型第一次写出） | `pfnSetDescriptorHeaps: root heaps <地址> type <名> count <n>, index <i> heap <地址> is kept, earlier heap <地址> is not used` |
| 没有根签名 | `<入口>: root state <地址> parameter <序号>: root signature is NULL, this call is ignored` |
| 根参数序号越界 | `<入口>: ... RootParameterIndex <序号> is outside num_parameters <个数>, this call is ignored` |
| 根参数类型不符 | `<入口>: ... type <名> (<值>), this entry requires <名>, this call is ignored` |
| 根常量偏移越界 | `<入口>: ... DestOffsetIn32BitValues <偏移> plus count <个数> exceeds Num32BitValues <上限>, this call is ignored` |
| 多个根常量的源指针为空 | `pfnSetComputeRoot32BitConstants: ... Num32BitValuesToSet <个数> but pSrcData is NULL, this call is ignored` |
| 上传时状态指针为空 | `d3d12_root_apply_compute: device <地址> root heaps <地址> root state <地址>, a required pointer is NULL, return E_INVALIDARG (0x80070057)` |
| 上传时没有根签名 | `d3d12_root_apply_compute: root state <地址>: root signature is NULL, return E_INVALIDARG (0x80070057)` |
| 表句柄不能换算（该原因第一次） | `d3d12_root_apply_compute: root state <地址> parameter <序号>: <SAMPLER 或 CBV_SRV_UAV> table handle 0x<句柄> heap <地址> gpu start 0x<起点> descriptors <个数>, offset written as 0, upload continues` |
| 带视图标志而 CBV/SRV/UAV 堆为空 | `root upload: root state <地址> root signature <地址> Flags=0x<8 位> has CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED but no CBV/SRV/UAV heap is set; the shader reads of ResourceDescriptorHeap are undefined` |
| 带采样器标志而采样器堆为空 | `root upload: root state <地址> root signature <地址> Flags=0x<8 位> has SAMPLER_HEAP_DIRECTLY_INDEXED but no sampler heap is set; the shader reads of SamplerDescriptorHeap are undefined` |

图形上传的原因行首是 `d3d12_root_apply_graphics`，行文相同，计数点也是它自己的名字，与计算的互不占用。`<入口>` 对计数的作用：设置入口的"只写第一次"按 DDI 入口名各记，`pfnSetComputeRoot32BitConstant` 与 `pfnSetGraphicsRoot32BitConstant` 是两个调用点。

表句柄不能换算覆盖三种情况：没有这类堆、句柄不在堆内、句柄与 GPU 起点的差不是 64 的整数倍。没有堆时，堆指针为空，GPU 起点与描述符个数都是 0。同一原因第二次起不再写整行，只计数。汇总里的调用点是 `d3d12_root_apply_compute:bad table handle`。

`<入口>` 是上表里的 DDI 名。重置与作废的空指针行用 `d3d12_cmd_root_reset` 与 `d3d12_cmd_root_invalidate`。`<名>` 是 `DESCRIPTOR_TABLE`、`32BIT_CONSTANTS`、`CBV`、`SRV`、`UAV`，堆类型是 `CBV_SRV_UAV`、`SAMPLER`、`RTV`、`DSV`。不在这几项里时，名字是 `UNKNOWN`。

个数为 0 的设堆、个数为 0 的根常量、以及与当前相同的根签名，都不写日志。
