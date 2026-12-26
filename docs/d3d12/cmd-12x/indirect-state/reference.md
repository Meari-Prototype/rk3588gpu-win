# 间接执行的状态参数的参考

上级：[间接执行的状态参数](README.md)。判定与理由见 [design.md](design.md)。

## 建签名的校验次序与原因短语

校验是纯函数 `d3d12_indirect_signature_desc_valid`，收建立参数与一份只读的根签名视图；视图为空表示签名没有带根签名。返回 0 时把字段名、原值、原因短语与 `HRESULT` 交给调用方，调用方写一行日志。次序固定，一处的拒绝不再看后面的字段。

| 步 | 条件 | 返回 | 字段与原因短语 |
|---|---|---|---|
| 1 | 参数指针为空 | `E_INVALIDARG` | `args is NULL` |
| 1 | 描述数组指针为空而个数非 0 | `E_INVALIDARG` | `pArgumentDescs is NULL` |
| 2 | 类型不在 `D3D12DDI_INDIRECT_ARGUMENT_TYPE` 里 | `E_INVALIDARG` | `ArgumentDescs.Type is not a D3D12DDI_INDIRECT_ARGUMENT_TYPE value` |
| 3 | 参数个数为 0、超过 128 | `E_INVALIDARG` | `NumArgumentDescs has no argument desc`、`has more than 128 argument descs` |
| 4 | 动作参数多于一个、一个也没有、不在最后 | `E_INVALIDARG` | `has more than one draw or dispatch argument desc`、`has no draw or dispatch argument desc, the command signature desc must have exactly one`、`is a draw or dispatch argument that is not last` |
| 5 | 有索引缓冲而动作不是带索引绘制 | `E_INVALIDARG` | `ArgumentDescs.Type is an index buffer argument but the action is not DRAW_INDEXED` |
| 5 | 派发类动作带顶点或索引缓冲 | `E_INVALIDARG` | `is a vertex or index buffer argument in a dispatch signature` |
| 6 | 光线追踪派发 | 收下（光追派发签名，一条命令 104 字节、用计算根签名） | — |
| 6 | 网格派发 | 收下（图形签名，动作参数 12 字节） | — |
| 7 | 改根参数而没有根签名 | `E_INVALIDARG` | `hRootSignature=0 (changes a root argument but hRootSignature is NULL)` |
| 7 | 根参数下标越过根签名 | `E_INVALIDARG` | `Constant.RootParameterIndex=… (is beyond the root signature)`，字段名按参数类型取 |
| 7 | 根参数类型不符 | `E_INVALIDARG` | `… (does not match the root parameter type)` |
| 7 | 根常量的 `Num32BitValuesToSet` 为 0 | `E_INVALIDARG` | `Constant.Num32BitValuesToSet=0 (is 0)` |
| 7 | 根常量或递增常量越过该根参数的个数 | `E_INVALIDARG` | `Constant.DestOffsetIn32BitValues=… (is beyond the root constants)`，递增常量取 `IncrementingConstant.DestOffsetIn32BitValues` |
| 7 | 第二个递增常量 | `E_INVALIDARG` | `ArgumentDescs.Type=11 (has more than one incrementing constant)` |
| 7 | 第二个索引缓冲 | `E_INVALIDARG` | `ArgumentDescs.Type=4 (has more than one index buffer argument)` |
| 7 | 顶点槽不小于 32 | `E_INVALIDARG` | `VertexBuffer.Slot=… (is not below 32)` |
| 7 | 同一顶点槽出现两次 | `E_INVALIDARG` | `VertexBuffer.Slot=… (binds a vertex buffer slot twice)` |
| 8 | 步长小于一条命令的字节数 | `E_INVALIDARG` | 带状态参数时 `ByteStride=… (is smaller than the command bytes)`；只有动作参数时 `is smaller than 16`、`is smaller than 20`、`is smaller than 12` |
| 8 | 步长不是 4 的倍数 | `E_INVALIDARG` | `ByteStride=… (is not a multiple of 4)` |
| 9 | 节点掩码不是 0 与 1 | `E_INVALIDARG` | `NodeMask=… (is not 0 or 1)` |

根参数下标的升序、根常量范围的重叠与同一个根参数出现两次不核，由运行时保证。

## 只读查询

| 查询 | 回答 |
|---|---|
| `d3d12_cmd_signature_changes_state` | 参数表里除动作参数以外是否还有项 |
| `d3d12_cmd_signature_vb_slot_mask` | 改写的顶点槽，第 n 位为 1 表示槽 n |
| `d3d12_cmd_signature_has_index_buffer` | 是否带索引缓冲参数 |
| `d3d12_cmd_signature_has_incrementing_constant` | 是否带递增常量参数 |

四个查询按参数表扫描得出，对象不加字段。没有建出的对象依次返回假、0、假、假。

## 补丁表的四种项

补丁表由前端按签名与列表的根签名计算，交后端在逐条展开时读取。每项是 `struct d3d12_istat_op`：种类、源偏移、目的、保留字段（写 0）。表最多 128 项，由调用方在栈上提供，只在这一次调用期间存在。光追派发的签名用同一张表，只有 `PUSH32` 与 `INCR` 两种项：这种签名不带顶点与索引缓冲项，PanVK 的光追入口也拒收这两项。

| 种类 | 取值 | 项数 | 源偏移 | 目的 |
|---|---|---|---|---|
| `D3D12_ISTAT_PUSH32` | 1 | 根常量每个 32 位值一项；根视图两项 | 这一项的参数在一条命令里的字节偏移 | 推常量的双字号（0～63） |
| `D3D12_ISTAT_INCR` | 2 | 最多一项 | 不用 | 推常量的双字号 |
| `D3D12_ISTAT_VB` | 3 | 每个被改写的槽一项 | 顶点缓冲视图的偏移 | 槽号 |
| `D3D12_ISTAT_IB` | 4 | 最多一项 | 索引缓冲视图的偏移 | 不用 |

同一张描述 `struct d3d12_istat_desc` 除项数与项数组外还带这些字段：

| 字段 | 含义 |
|---|---|
| `restart16`、`restart32` | 签名改索引缓冲时 16 位与 32 位两遍的图元重启开关，按管线状态的条带切断值与拓扑计算 |
| `zero_vb`、`zero_vb_size` | 设备级全零顶点缓冲与它的字节数（空视图） |
| `zero_formats` | 按属性位置号的取零格式（`VkFormat` 的原值），签名改写的槽上地址为 0 时使用 |

两份结构在 D3D12 前端与 PanVK 各写一份：前端的一份在 `d3d12_device.h`（不引 Vulkan 头，缓冲按不透明指针传），PanVK 的一份在 `panvk_d3d12_core.h`（由 `panvk_d3d12.h` 包含）。两个结构交给 PanVK 的方式不同：

- 补丁项 `struct d3d12_istat_op` 按指针整体交给 PanVK。两份逐字节相同，`ops` 指针直接转型。
- 补丁描述 `struct d3d12_istat_desc` 逐字段换算成 `struct panvk_d3d12_istat_desc`。两份不要求布局相同。

逐字段换算的原因：32 位目标上 `VkBuffer` 是 8 字节 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:29-58]，而 `void *` 是 4 字节。当两份描述要求同布局时，32 位目标上 `zero_vb` 之后的字段会错位，整体大小也不同。因此，转接处调用 `d3d12_panvk_istat_desc`（`d3d12_panvk_backend.h`）按字段名赋值，两份布局是否相同不影响结果。绘制与派发两项共用这一个函数。

编译期断言：

| 断言 | 位置 |
|---|---|
| 补丁项的四个字段在两份结构里偏移与宽度相同，两份结构大小相同 | `d3d12_panvk_backend.h` 的 `D3D12_ISTAT_ASSERT_OP_FIELD` 及其后的整体大小断言 |
| 取零格式的项数相同：`D3D12_ISTAT_ZERO_FORMAT_COUNT` 等于 `PANVK_D3D12_ISTAT_ZERO_FORMAT_COUNT` | `d3d12_panvk_backend.h` 的函数 `d3d12_panvk_istat_desc` 内 |
| 两份描述都以 `zero_formats` 结尾：`offsetof(type, zero_formats)` 加这个字段的大小等于 `sizeof(type)`。断言只接得住追加在末尾的字段 | `d3d12_panvk_backend.h` 的 `D3D12_ISTAT_ASSERT_DESC_ENDS_WITH_ZERO_FORMATS`，两份描述各一条 |
| 四种项的取值相等：`D3D12_ISTAT_PUSH32` 等于 `PANVK_D3D12_ISTAT_PUSH32`，`INCR`、`VB`、`IB` 三项的常量按同一规则相等 | `d3d12_cmd_panvk.c` |
| 项数上限相同：`D3D12_ISTAT_MAX_OPS` 等于 `PANVK_D3D12_ISTAT_MAX_OPS` | `d3d12_cmd_panvk.c` |

限制：两份描述中的一侧新增字段时，要在 `d3d12_panvk_istat_desc` 里补上该字段的赋值，否则 PanVK 一侧收到的该字段是 0。字段追加在末尾时，上表中要求 `zero_formats` 是最后一个字段的那条断言使编译失败。字段插在 `zero_formats` 之前时，这条断言仍然成立，编译器不提醒。一侧删去或改名一个字段时，换算函数无法编译。

换算函数由单测 `d3d12_panvk_device_test`（`D12-PVK-DEV`）逐字段核对，换算两次。用例是 `d3d12_draw_panvk_cases.c` 的 `istat_desc_convert_cases`。

## 后端表两项与 PanVK 的两个入口

后端表"绘制"一节：

```
HRESULT (*cmd_draw_indirect_state)(
   struct d3d12_device *dev, void *cmdbuf, bool indexed, void *buffer,
   uint64_t offset, uint32_t stride, uint32_t action_offset,
   uint32_t max_count, void *count_buffer, uint64_t count_offset,
   const struct d3d12_istat_desc *desc);
```

- `buffer` 与 `offset` 是参数缓冲的后端缓冲与命令起点的偏移（已含 `ArgumentBuffer` 的偏移）。
- `stride` 是签名的字节步长，`action_offset` 是动作参数在一条命令里的偏移。
- `count_buffer` 为空表示没有计数缓冲。
- 转接在 `d3d12_draw_panvk.c`，转给 PanVK 的 `panvk_d3d12_internal_cmd_draw_indirect_state`。

后端表"命令"一节：

```
HRESULT (*cmd_dispatch_indirect_state)(
   struct d3d12_device *dev, void *cmdbuf, void *args_buffer,
   uint64_t args_offset, uint32_t args_stride, void *buffer, uint64_t offset,
   uint32_t stride, uint32_t max_count,
   const struct d3d12_istat_desc *desc);
```

- `args_buffer`、`args_offset`、`args_stride` 是派发参数的来源与步长：没有计数缓冲时是参数缓冲、命令起点加动作偏移、签名步长；带计数缓冲时是命令池的临时缓冲、它的起点、12。
- `buffer`、`offset`、`stride` 是带状态值的那一条命令的参数：参数缓冲、命令起点、签名步长。
- 转接在 `d3d12_cmd_panvk.c`，转给 PanVK 的 `panvk_d3d12_internal_cmd_dispatch_indirect_state`。

后端表"命令"一节的同一段另有一项，转接同样在 `d3d12_cmd_panvk.c`：

```
HRESULT (*cmd_trace_rays_indirect_state)(
   struct d3d12_device *dev, void *cmdbuf, void *args_buffer,
   uint64_t args_offset, uint32_t args_stride, void *buffer, uint64_t offset,
   uint32_t stride, uint32_t max_count,
   const struct d3d12_istat_desc *desc);
```

- `args_buffer`、`args_offset`、`args_stride` 是每条命令的动作参数（一份 `D3D12DDIARG_DISPATCH_RAYS_0054`，104 字节）的来源与步长：没有计数缓冲时是参数缓冲、命令起点加动作偏移、签名步长；带计数缓冲时是命令池的临时缓冲、它的起点、104。
- `buffer`、`offset`、`stride` 是带状态值的那一条命令的参数：参数缓冲、命令起点、签名步长。带计数缓冲时状态值仍从这里按签名步长读。
- 补丁表按列表当前的计算根签名换算，落到光追绑定点在用的同一份推常量块上。
- 转给 PanVK 的 `panvk_d3d12_internal_cmd_trace_rays_indirect_state`。

PanVK 一侧的原型：

```
VkResult panvk_d3d12_internal_cmd_draw_indirect_state(
   struct panvk_device *device, void *cmdbuf, bool indexed, VkBuffer buffer,
   uint64_t offset, uint32_t stride, uint32_t action_offset, uint32_t max_count,
   VkBuffer count_buffer, uint64_t count_offset,
   const struct panvk_d3d12_istat_desc *desc);

VkResult panvk_d3d12_internal_cmd_dispatch_indirect_state(
   struct panvk_device *device, void *cmdbuf, VkBuffer args_buffer,
   uint64_t args_offset, uint32_t args_stride, VkBuffer buffer, uint64_t offset,
   uint32_t stride, uint32_t max_count,
   const struct panvk_d3d12_istat_desc *desc);

VkResult panvk_d3d12_internal_cmd_trace_rays_indirect_state(
   struct panvk_device *device, void *cmdbuf, VkBuffer args_buffer,
   uint64_t args_offset, uint32_t args_stride, VkBuffer buffer, uint64_t offset,
   uint32_t stride, uint32_t max_count,
   const struct panvk_d3d12_istat_desc *desc);
```

三个入口核对之后逐条录命令，条数为 0 时返回 `VK_SUCCESS` 且不录。绘制入口按 `indexed` 取一条动作参数的字节数（16 或 20），要求 `action_offset` 加它在步长之内。光追派发入口另要 `VK_KHR_ray_tracing_maintenance1` 与它的 `rayTracingPipelineTraceRaysIndirect2` 特性、分发表里的 `CmdTraceRaysIndirect2KHR`，并要两个缓冲都能取到设备地址，缺一项就写一行原因并返回失败。补丁只补进光追管线自己的着色器：每条命令里 `CmdTraceRaysIndirect2KHR` 内部的换算着色器也读推常量，它那块不补。

## 执行一侧的拒绝

前端按两类写原因、跳过整次执行，都不进入出错态：

| 条件 | 结果 |
|---|---|
| 列表没有图形根签名而签名改图形根参数 | 跳过；原因为列表没有图形根签名 |
| 根参数下标越过列表的根签名 | 跳过；原因写出签名的参数下标与列表的根签名参数个数 |
| 根参数类型不符 | 跳过；原因写出签名要求的类型与列表的类型 |
| 根常量或递增常量的范围越过该根参数 | 跳过；原因写出个数与列表的个数 |
| 补丁表达到 128 项、推常量字的目的双字号达到 64 | 跳过（防御） |
| 计算签名带顶点或索引缓冲项 | 跳过 |
| 后端缺失 | 进入出错态；原因写 `cmd_draw_indirect_state`、`cmd_dispatch_indirect_state` 或 `cmd_trace_rays_indirect_state` 缺失 |
| 后端失败 | 进入出错态；原因写出返回码、条数、步长与项数；图形一支另写有无索引缓冲与计数缓冲，计算一支与光追派发一支另写动作参数的起点与状态值的起点 |

PanVK 一侧的拒绝写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`：

| 条件 | 原因的字段 |
|---|---|
| 设备、命令缓冲、缓冲或描述为空 | 四项或五项逐个写 `NULL` 与 `valid` |
| 偏移、步长或动作偏移不是 4 的倍数，或带计数缓冲时计数偏移不是 4 的倍数 | `offset`、`stride`、`action_offset`，以及 `count_offset` |
| 动作参数超出步长 | `action_offset`、一条动作的字节数、步长 |
| 项数超过 128，或项数非 0 而表为空 | 项数与表 |
| 项的种类在四种之外 | 项序号与种类取值 |
| 源偏移不是 4 的倍数，或加该项的字节数超过步长 | 项序号、源偏移、字节数、步长 |
| 推常量或递增常量的目的双字号不小于 64 | 项序号与目的 |
| 顶点槽不小于 `MAX_VBS` | 项序号与目的 |
| 派发入口带顶点或索引缓冲项 | 项序号与种类 |
| 第二个索引缓冲项 | 项序号 |
| 有索引缓冲项而这次绘制不带索引 | 项序号 |
| 光追派发入口带顶点或索引缓冲项 | 项序号与种类 |
| 光追派发入口的扩展、特性、分发表入口或缓冲的设备地址 | 扩展与特性的启用状态、`CmdTraceRaysIndirect2KHR` 是否为 `NULL`、两个地址的取值 |
| 运行中的 GPU 不是 v10 | `gpu_id` 与识别出的架构 |

## 日志行

| 日志行（原文） | 含义 |
|---|---|
| `pfnCreateCommandSignature: command signature <地址> created: byte stride <步长>, command bytes <字节数>, kind <graphics\|compute\|raytracing>, root signature <地址>, state arguments <个数>` | 签名建出，末尾的状态参数个数是参数表里动作参数以外的项数 |
| `pfnCreateCommandSignature: command signature desc rejected: <字段>=<取值> (<原因>), return HRESULT 0x<码>` | 建签名被拒，原因短语见上面的校验表 |
| `Type=1088 DataSize=4 answer=ExecuteIndirectTier=11 (1_1)` | 能力回答行 |
| `…: command list <地址>: <条数> commands executed with state arguments: <推常量字数> push words, vertex buffer slots 0x<掩码>, index buffer <set\|none>, incrementing constant <set\|none>` | 详细开关：图形一支录成功 |
| `…: command list <地址>: <条数> commands executed with state arguments: <推常量字数> push words, incrementing constant <set\|none>` | 详细开关：计算一支录成功 |
| `…: command list <地址>: <条数> ray dispatch command(s) executed with state arguments: <推常量字数> push words, incrementing constant <set\|none>` | 详细开关：光追派发一支录成功 |
| `…: command list <地址>: the state patch table holds 128 items and cannot take the item for kind <种类>, the indirect execution is skipped` | 补丁表满 |
| `…: command list <地址>: the state patch table would write push constant word <字>, the block holds 64 words, the indirect execution is skipped` | 推常量字越出块 |
| `…: command list <地址>: command signature <地址> changes <graphics\|compute> root parameter <下标>, the list's <graphics\|compute> root signature <地址> has <个数> parameter(s), the indirect execution is skipped` | 根参数下标越过列表的根签名 |
| `…: command list <地址>: command signature <地址> changes <graphics\|compute> root parameter <下标> as <类型>, the list's <graphics\|compute> root signature <地址> has <类型>, the indirect execution is skipped` | 根参数类型不符 |
| `…: command list <地址>: command signature <地址> changes <个数> value(s) of <graphics\|compute> root parameter <下标> at DestOffset <偏移>, the list's <graphics\|compute> root signature <地址> has <个数> value(s), the indirect execution is skipped` | 根常量范围越过 |
| `…: command list <地址>: command signature <地址> increments <graphics\|compute> root parameter <下标> at DestOffset <偏移>, the list's <graphics\|compute> root signature <地址> has <个数> value(s), the indirect execution is skipped` | 递增常量范围越过 |
| `…: command list <地址>: command signature <地址> changes graphics root parameter <下标> but the list has no graphics root signature, the indirect execution is skipped` | 列表没有图形根签名 |
| `…: command list <地址>: command signature <地址> carries a vertex or index buffer view item (slot <槽>), the compute side of the state patch table takes root parameters only, the indirect execution is skipped` | 计算签名带缓冲视图 |
| `…: command list <地址>: this build has no indirect draw backend for command signatures that change list state, the indirect execution is not recorded`（计算一侧写 `indirect dispatch`，光追派发一侧写 `indirect ray dispatch`） | 后端缺失 |
| `…: command list <地址>: backend cmd_draw_indirect_state returned HRESULT 0x<码> (indexed <0\|1>, <条数> commands, byte stride <步长>, <项数> patch item(s), count buffer <set\|none>), the indirect execution is not recorded` | 图形后端失败 |
| `…: command list <地址>: backend cmd_dispatch_indirect_state returned HRESULT 0x<码> (<条数> commands, byte stride <步长>, <项数> patch item(s), argument source offset 0x<偏移>, state offset 0x<偏移>), the indirect execution is not recorded` | 计算后端失败 |
| `…: command list <地址>: backend cmd_trace_rays_indirect_state returned HRESULT 0x<码> (<条数> commands, byte stride <步长>, <项数> patch item(s), argument source offset 0x<偏移>, state offset 0x<偏移>), the indirect execution is not recorded` | 光追派发后端失败 |
| `panvk_d3d12: indirect state <draw\|dispatch\|ray dispatch> rejected: <字段>=<取值> (<原因>)` | PanVK 一侧的拒绝，各项见上面的表 |

原因键成组：建签名的拒绝以原因短语作键；执行一侧的根参数不符按"列表的根签名、下标、类型、范围"各一组；PanVK 一侧按项分组，同一原因只写第一次、之后计数。
