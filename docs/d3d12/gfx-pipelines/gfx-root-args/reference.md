# 图形根参数的参考

上级：[图形根参数](README.md)。语义见 [design.md](design.md)。

## 函数

命令列表对象把命令列表句柄替换成堆状态与图形绑定点的根参数状态，再调通用设置函数。这些函数都没有返回值；`entry` 参数是 DDI 入口名，写进日志行首。

| 函数 | DDI 入口（下标） | 入口名 | 第三个参数起 |
|---|---|---|---|
| `d3d12_cmd_set_root_signature` | `pfnSetGraphicsRootSignature`（32） | `pfnSetGraphicsRootSignature` | `entry`，`hRootSignature` |
| `d3d12_cmd_set_root_descriptor_table` | `pfnSetGraphicsRootDescriptorTable`（34） | `pfnSetGraphicsRootDescriptorTable` | `entry`，`RootParameterIndex`，`BaseDescriptor` |
| `d3d12_cmd_set_root_32bit_constant` | `pfnSetGraphicsRoot32BitConstant`（36） | `pfnSetGraphicsRoot32BitConstant` | `entry`，`RootParameterIndex`，`SrcData`，`DestOffsetIn32BitValues` |
| `d3d12_cmd_set_root_32bit_constants` | `pfnSetGraphicsRoot32BitConstants`（38） | `pfnSetGraphicsRoot32BitConstants` | `entry`，`RootParameterIndex`，`Num32BitValuesToSet`，`pSrcData`，`DestOffsetIn32BitValues` |
| `d3d12_cmd_set_root_constant_buffer_view` | `pfnSetGraphicsRootConstantBufferView`（40） | `pfnSetGraphicsRootConstantBufferView` | `entry`，`RootParameterIndex`，`BufferLocation` |
| `d3d12_cmd_set_root_shader_resource_view` | `pfnSetGraphicsRootShaderResourceView`（42） | `pfnSetGraphicsRootShaderResourceView` | `entry`，`RootParameterIndex`，`BufferLocation` |
| `d3d12_cmd_set_root_unordered_access_view` | `pfnSetGraphicsRootUnorderedAccessView`（44） | `pfnSetGraphicsRootUnorderedAccessView` | `entry`，`RootParameterIndex`，`BufferLocation` |

七个入口的原型与对应的计算入口相同：`PFND3D12DDI_SET_ROOT_SIGNATURE`、`PFND3D12DDI_SET_ROOT_DESCRIPTOR_TABLE`、`PFND3D12DDI_SET_ROOT_32BIT_CONSTANT`、`PFND3D12DDI_SET_ROOT_32BIT_CONSTANTS_0003` 与 `PFND3D12DDI_SET_ROOT_BUFFER_VIEW` [SDK: um/d3d12umddi.h:3035-3048]。命令列表表里的安装点在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`。

命令列表一侧的入口函数名带列表前缀：`d3d12_cmd_list_set_graphics_root_signature` 等，与上表的七个函数一一对应。

`d3d12_root_apply_graphics` 不是 DDI 入口。绘制前调用。参数是 `struct d3d12_device *`、堆状态、图形绑定点的根参数状态，以及不透明的命令缓冲指针。返回 `HRESULT`。没有根签名、或设备与两份状态有空指针时返回 `E_INVALIDARG`（`0x80070057`）。后端失败时返回后端的 `HRESULT`，不另行改写。

推常量字数超过 64 时返回 `E_INVALIDARG`（`0x80070057`）；需要绑定或推常量而设备后端为空，或所需的 `cmd_bind_heap_sets`、`cmd_push_root` 入口为空时返回 `E_FAIL`（`0x80004005`）。

绑定调用 `cmd_bind_heap_sets`，推常量调用 `cmd_push_root`，两者的 `stages` 都是 `0x1F`（`VkShaderStageFlags` 的全部图形阶段）。四套按套号 0、1、2、3 排列：第 0、2 套取当前的 CBV/SRV/UAV 堆，第 1 套取当前的采样器堆，第 3 套取当前根签名的静态采样器集合，没有静态采样器时为空。推常量从双字 0 开始，个数是根签名的 `push_constant_dwords`。个数为 0 时不调用 `cmd_push_root`，归属也不写。

推常量归属在堆状态的 `push_owner` 字段：取值 `D3D12_ROOT_PUSH_OWNER_NONE`（0）、`D3D12_ROOT_PUSH_OWNER_COMPUTE`（1）、`D3D12_ROOT_PUSH_OWNER_GRAPHICS`（2）。归属不是图形时上传按推常量有脏处理；推送成功后写成图形。

## 日志行

拒绝是关键行。同一原因只写第一次，之后计数；计数按 DDI 入口名各记，计算入口与图形入口互不占用。行首的 `<入口>` 是上表里的入口名，其余行文与[计算的日志行](../../binding/root-arguments/reference.md#日志行)相同：没有根签名、根参数序号越界、类型不符、根常量偏移越界、多个根常量的源指针为空、状态指针为空这些原因都照计算的行写。

上传的原因行首是 `d3d12_root_apply_graphics`：

| 触发 | 日志行 |
|---|---|
| 上传时状态指针为空 | `d3d12_root_apply_graphics: device <地址> root heaps <地址> root state <地址>, a required pointer is NULL, return E_INVALIDARG (0x80070057)` |
| 上传时没有根签名 | `d3d12_root_apply_graphics: root state <地址>: root signature is NULL, return E_INVALIDARG (0x80070057)` |
| 表句柄不能换算（该原因第一次） | `d3d12_root_apply_graphics: root state <地址> parameter <序号>: <SAMPLER 或 CBV_SRV_UAV> table handle 0x<句柄> heap <地址> gpu start 0x<起点> descriptors <个数>, offset written as 0, upload continues` |

表句柄不能换算覆盖三种情况：没有这类堆、句柄不在堆内、句柄与 GPU 起点的差不是 64 的整数倍。同一原因第二次起不再写整行，只计数；计数的调用点是 `d3d12_root_apply_graphics:bad table handle`，与计算上传的计数点互不占用。

个数为 0 的设堆、个数为 0 的根常量、与当前相同的根签名、归属是自己且推常量不脏的上传，都不写日志。
