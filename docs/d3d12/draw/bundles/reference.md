# Bundle 的参考

上级：[Bundle](README.md)。理由与继承规则见 [design.md](design.md)。

## 表项

Bundle 与直接列表用同一张命令列表函数表，建立、销毁、复位、关闭与重放在设备核心表与命令列表表里。

| 表项 | 所在表与下标 | 入参 | 说明 |
|---|---|---|---|
| `pfnCreateCommandList`（`D3D12DDI_CREATE_COMMAND_LIST_0040`） | 设备核心表，37 | 设备、描述、`D3D12DDI_HCOMMANDLIST`、`D3D12DDI_HRTCOMMANDLIST` | 描述的 `Type` 收 0（直接）与 1（Bundle）[SDK: um/d3d12umddi.h:1425-1429]；Bundle 另建出空的命令包对象 |
| `pfnDestroyCommandList` | 设备核心表，38 | 设备、列表句柄 | Bundle 释放命令包的块并写一行建的块数与释放的块数 |
| `pfnResetCommandList`（`D3D12DDIARG_RESETCOMMANDLIST_0040`） | 命令列表表，1 | 列表句柄、复位描述 | Bundle 不取命令缓冲：命令包回到空、块保留 |
| `pfnCloseCommandList` | 命令列表表，0 | 列表句柄 | Bundle 冻结命令包；不结束命令缓冲、不录全局屏障 |
| `pfnExecuteBundle`（`PFND3D12DDI_EXECUTE_BUNDLE`） | 命令列表表，15 | 调用方的列表句柄、被执行 Bundle 的句柄 | 没有返回值；两个原型都没有返回值 [SDK: um/d3d12umddi.h:1767-1768] |

`Type` 的拒绝原因：0 与 1 以外的取值写 `is not D3D12DDI_COMMAND_LIST_TYPE_DIRECT`、返回 `E_INVALIDARG`。

## 命令包的类型表

类型表是 `enum d3d12_cmd_bundle_packet_type`（`d3d12_cmd_bundle.h`），取值写进包头，重放按它分派。

| 取值 | 类型 | 参数结构 |
|---|---|---|
| 1 | `DRAW_INSTANCED` | `d3d12_cmd_bundle_draw`：顶点数、实例数、首顶点、顶点偏移（0）、首实例 |
| 2 | `DRAW_INDEXED_INSTANCED` | 同上：索引数、实例数、首索引、带符号的顶点偏移、首实例 |
| 3 | `DISPATCH` | `d3d12_cmd_bundle_dispatch`：三维组数 |
| 4 | `EXECUTE_INDIRECT` | `d3d12_cmd_bundle_execute_indirect`：签名句柄、最大命令数、参数缓冲与计数缓冲两个放置 |
| 5 | `IA_SET_PRIMITIVE_TOPOLOGY` | `d3d12_cmd_bundle_ia_set_primitive_topology`：拓扑原值 |
| 6 | `IA_SET_VERTEX_BUFFERS` | `d3d12_cmd_bundle_ia_set_vertex_buffers`：起始槽、视图个数，随后是视图数组 |
| 7 | `IA_SET_INDEX_BUFFER` | `d3d12_cmd_bundle_ia_set_index_buffer`：`is_null` 与视图；`is_null` 非 0 表示解除 |
| 8 | `OM_SET_BLEND_FACTOR` | `d3d12_cmd_bundle_om_set_blend_factor`：四个浮点 |
| 9 | `OM_SET_STENCIL_REF` | `d3d12_cmd_bundle_om_set_stencil_ref`：参考值 |
| 10 | `SET_PIPELINE_STATE` | `d3d12_cmd_bundle_set_pipeline_state`：管线状态句柄 |
| 11 | `SET_DESCRIPTOR_HEAPS` | `d3d12_cmd_bundle_set_descriptor_heaps`：堆个数，随后是堆句柄数组 |
| 12、19 | `SET_GRAPHICS_ROOT_SIGNATURE`、`SET_COMPUTE_ROOT_SIGNATURE` | `d3d12_cmd_bundle_set_root_signature`：根签名句柄 |
| 13、20 | `SET_*_ROOT_DESCRIPTOR_TABLE` | `d3d12_cmd_bundle_set_root_descriptor_table`：根参数下标、基描述符 |
| 14、21 | `SET_*_ROOT_32BIT_CONSTANT` | `d3d12_cmd_bundle_set_root_32bit_constant`：根参数下标、值、目的偏移 |
| 15、22 | `SET_*_ROOT_32BIT_CONSTANTS` | `d3d12_cmd_bundle_set_root_32bit_constants`：根参数下标、个数、目的偏移，随后是常量数组 |
| 16、17、18 | `SET_GRAPHICS_ROOT_CONSTANT_BUFFER_VIEW`、`…SHADER_RESOURCE_VIEW`、`…UNORDERED_ACCESS_VIEW` | `d3d12_cmd_bundle_set_root_buffer_view`：根参数下标、64 位地址 |
| 23、24、25 | 计算一侧的同样三项 | 同上 |
| 26 | `WRITE_BUFFER_IMMEDIATE` | `d3d12_cmd_bundle_write_buffer_immediate`：写入个数，随后是 `d3d12_cmd_bundle_write` 数组（目的地址、取值、模式） |
| 27 | `OM_SET_FRONT_AND_BACK_STENCIL_REF` | `d3d12_cmd_bundle_om_set_front_and_back_stencil_ref`：`front`、`back` 两个参考值 |
| 28 | `RS_SET_DEPTH_BIAS` | `d3d12_cmd_bundle_rs_set_depth_bias`：`constant_factor`、`clamp`、`slope_factor` 三个浮点 |
| 29 | `IA_SET_INDEX_BUFFER_STRIP_CUT_VALUE` | `d3d12_cmd_bundle_ia_set_index_buffer_strip_cut_value`：`strip_cut_value`，DDI 的原值 |
| 30 | `SET_VIEW_INSTANCE_MASK` | `d3d12_cmd_bundle_set_view_instance_mask`：`mask`，32 位掩码 |

包头是 `struct d3d12_cmd_bundle_packet` 的两个 32 位字段：类型与总长度（含头，按 8 字节向上取整）。带数组的类型把个数放在头里，数组紧随结构之后；结构长度取 8 的整数倍。包的参数都是副本。

### 命令包里运行时录的包

命令包里不只有应用录的包。开发板实测（探针 `-x12` 的 `opt_bundle`）：应用的 Bundle 只录了一次 `RSSetDepthBias(-1000, 0, 0)`，关闭时是 `bundle close: list 0000026E2D7290E0: 3 packets, 1 blocks, closed=1`，重放到调用方的三条依次是设管线状态、设拓扑、设深度偏移：

| 包 | 类型 | 取值 | 谁录的 |
|---|---|---|---|
| 1 | 10 `SET_PIPELINE_STATE` | `pfnSetPipelineState: command list 0000026E2D80D930: pipeline state 0000026E2D6741F0`；这一份是运行时建设备之后自己建的缺省初始管线状态（只有顶点段、没有像素着色器、`rasterized=none`） | 运行时 |
| 2 | 5 `IA_SET_PRIMITIVE_TOPOLOGY` | `pfnIaSetTopology: command list 0000026E2D80D930: topology 0, set=0` | 运行时 |
| 3 | 28 `RS_SET_DEPTH_BIAS` | `pfnRSSetDepthBias: command list 0000026E2D80D930: depth bias stored: constant -1000, clamp 0, slope 0` | 应用 |

前两个包落实"Bundle 不继承调用方的管线状态与图元拓扑"（[design.md](design.md) 的"继承规则"）。运行时在每张 Bundle 开头都录这两个包，与应用自己录了什么无关：`bundle close` 的包数 = 应用录的次数 + 2（开发板上四处实测：4→6、5→7、5→7、1→3，见 design.md 的"继承规则"）。重放之后调用方的绘制被跳过时有一行 `pfnDrawInstanced: command list 0000026E2D80D930: no topology is set (pfnIaSetTopology), the draw is skipped`。

两个变长上限是常量：顶点缓冲的槽位数 `D3D12_CMD_BUNDLE_MAX_VERTEX_BUFFERS`（32）与一组根常量的最大双字数 `D3D12_CMD_BUNDLE_MAX_ROOT_CONSTANTS`（64），与直接列表一侧的 `D3D12_CMD_DRAW_MAX_VERTEX_BUFFERS` 和 `D3D12_RSIG_MAX_DWORDS` 相同，由编译期断言核对。

## 录制入口到命令包

| 入口（命令列表表下标） | 命令包 | 录制时不接受的情形 |
|---|---|---|
| `pfnDrawInstanced`（2）、`pfnDrawIndexedInstanced`（3） | 1、2 | 无 |
| `pfnDispatch`（4） | 3 | 无 |
| `pfnExecuteIndirect`（16） | 4 | 无（签名与缓冲在重放时核对） |
| `pfnIaSetTopology`（24） | 5 | 无 |
| `pfnIASetVertexBuffers`（46） | 6 | 个数为 0（入口先返回，不录）；起始槽不小于 32、数组为空由入口先拒；越界的个数在入口里截到 32 个槽 |
| `pfnIASetIndexBuffer`（45） | 7 | 无（空视图照样录成一个解除） |
| `pfnOmSetBlendFactor`（27） | 8 | 无 |
| `pfnOmSetStencilRef`（28） | 9 | 无 |
| `pfnSetPipelineState`（29） | 10 | 无 |
| `pfnSetDescriptorHeaps`（30） | 11 | 个数为 0（空操作，不录）、个数非 0 而数组为空、包长溢出、主机内存不足 |
| `pfnSetGraphicsRootSignature`（32）、`pfnSetComputeRootSignature`（31） | 12、19 | 无 |
| 两组根描述符表（34、33） | 13、20 | 无 |
| 两组单根常量（36、35） | 14、21 | 无 |
| 两组多根常量（38、37） | 15、22 | 个数大于 64、个数非 0 而没有数据 |
| 两组根 CBV、SRV、UAV（40、42、44、39、41、43） | 16～18、23～25 | 无 |
| `pfnWriteBufferImmediate`（56） | 26 | 个数为 0（不录）、个数非 0 而参数为空、包长溢出、主机内存不足 |
| `pfnOmSetFrontAndBackStencilRef`（70） | 27 | 无 |
| `pfnRSSetDepthBias`（71） | 28 | 无 |
| `pfnIASetIndexBufferStripCutValue`（72） | 29 | 无（表外的取值照样录） |
| `pfnSetViewInstanceMask`（57） | 30 | 无 |

不属于上表的入口在 Bundle 上写一行原因、不录；允许表与拒绝行见 [design.md](design.md) 的"允许与不允许的入口"。

包长溢出（头加参数按 8 字节取整越过 32 位）与块分配失败由追加函数写原因，调用方按后端失败处理：列表与 Bundle 进入出错态，这一次调用不录。参数不合法的三类（个数超上限、数组为空）只写原因、不录，不进入出错态——与直接列表上"写原因、忽略这一次调用"同一口径。

## 状态

Bundle 对象有三个状态，由命令列表的四态驱动：

| 状态 | 入口 | 接受追加 |
|---|---|---|
| 录制中（1） | 复位之后 | 是 |
| 已关闭（2） | 建立之后、关闭之后、出错之后关闭 | 否，写一行原因 |
| 出错（3） | 录制中后端失败 | 否，写一行原因 |

追加只写在录制态的包里；关闭与出错之后已录的包保留到下一次复位，复位清空。

## 重放的分派

重放按包的次序逐条调直接列表的内部函数，与录制时同名：

| 命令包 | 调用的函数（`d3d12_cmd_*.c`） |
|---|---|
| 1、2 | `d3d12_cmd_list_draw_instanced`、`d3d12_cmd_list_draw_indexed_instanced` |
| 3 | `d3d12_cmd_list_dispatch` |
| 4 | `d3d12_cmd_list_execute_indirect` |
| 5 | `d3d12_cmd_list_ia_set_topology` |
| 6 | `d3d12_cmd_list_ia_set_vertex_buffers`（数组取自命令包） |
| 7 | `d3d12_cmd_list_ia_set_index_buffer`（`is_null` 时传空） |
| 8、9 | `d3d12_cmd_list_om_set_blend_factor`、`d3d12_cmd_list_om_set_stencil_ref` |
| 10 | `d3d12_cmd_list_set_pipeline_state` |
| 11 | `d3d12_cmd_list_set_descriptor_heaps`（先与调用方的堆比较） |
| 12～18 | 图形一侧的根签名、根描述符表、单根常量、多根常量、三种视图 |
| 19～25 | 计算一侧的同样七项 |
| 26 | `d3d12_cmd_list_write_buffer_immediate`，每次一条 |
| 27 | `d3d12_cmd_list_om_set_front_and_back_stencil_ref` |
| 28 | `d3d12_cmd_list_rs_set_depth_bias` |
| 29 | `d3d12_cmd_list_ia_set_index_buffer_strip_cut_value` |
| 30 | `d3d12_cmd_list_set_view_instance_mask` |

重放开始前把调用方的视图实例掩码置 0，不存执行之前的值：Bundle 不继承调用方的掩码。重放遇到命令包 30 时，Bundle 的掩码写在调用方的状态上，重放结束后保留；重放中没有命令包 30 时，调用方的掩码留在 0，不恢复执行之前的值（依据与电脑上的实测见 [design.md](design.md) 的"继承规则"）。调用方的绘制状态尚未分配时掩码本来就是 0，无事可做。调用方的图元拓扑同样在重放开始前置为未定义，重放结束后是 Bundle 里最后设的值，没有设时是未定义。

重放的拒绝：

| 情形 | 行为 |
|---|---|
| 调用方是 Bundle | 写原因、不重放 |
| 被执行的对象不是建出的 Bundle | 写原因、不重放 |
| 被执行的对象不是已关闭 | 写原因、不重放 |
| 调用方已建、已关闭或没有建出 | 由公共解析写原因、不重放；调用方出错态时静默返回 |
| 命令包里的堆与调用方的堆不同 | 写原因、跳过这一条 |
| 命令包的类型本版本没有 | 写原因、停止重放 |

## 查询

| 函数 | 返回 |
|---|---|
| `d3d12_cmd_bundle_state` | 当前状态；没有建立时返回 0 |
| `d3d12_cmd_bundle_block_count` | 块链的块数 |
| `d3d12_cmd_bundle_packet_count` | 本次录制以来追加的包数 |
| `d3d12_cmd_bundle_blocks_created`、`d3d12_cmd_bundle_blocks_released` | 累计建的块数与释放的块数，销毁时核对相等 |

## 日志行

Bundle 的四处各写一行关键行；重放只在详细档写一行；录制、追加与重放的拒绝写原因行。同一原因只写第一次，之后只计数。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `bundle create: list <地址>, queue flags 0x<值>, flags 0x<值>, node mask 0x<值>, id <值>, created, no command buffer` | 建出 Bundle 列表 | 第一次；`pfnCreateCommandList` |
| `bundle set pool: list <地址>, recorder <地址>, pool <地址>` | 复位时运行时给的录制器与目标池 | 第一次；`pfnResetCommandList` |
| `bundle reset: list <地址>: packets 0, blocks <值> kept, recording, command list QueueFlags=0x<值>` | 复位之后的包数与保留的块数 | 第一次；`pfnResetCommandList` |
| `bundle close: list <地址>: <值> packets, <值> blocks, closed=<0/1>` | 关闭时的包数与块数；`closed=0` 表示关闭前已出错。包数含运行时录进 Bundle 的包（见下面"命令包里运行时录的包"） | 第一次；`pfnCloseCommandList` |
| `bundle destroy: list <地址>, <值> blocks created, <值> blocks released` | 销毁时建的块数与释放的块数 | 第一次；`pfnDestroyCommandList` |
| `pfnExecuteBundle: command list <地址>: bundle <地址>: <值> packets replayed; the primitive topology is <set|undefined> and the view instance mask is 0x<值>` | 一次重放的调用方列表、Bundle 与重放的包数，以及重放之后调用方的图元拓扑与视图实例掩码（拓扑写 `set` 或 `undefined`，掩码写八位十六进制）。重放的各条入口另有自己的详细行 | 每次执行；只在详细档（缺省档不写，命令包每帧可以执行成千上万次） |
| `d3d12_cmd_bundle_append: bundle <地址>: cannot append a packet of type <值>: the bundle is <状态>` | 非录制态追加 | 每种状态第一次 |
| `d3d12_cmd_bundle_append: bundle <地址>: invalid argument: a packet of type <值> has length <值> but no data, the packet is not appended` | 长度非 0 而没有参数 | 第一次 |
| `d3d12_cmd_bundle_append: bundle <地址>: a packet of type <值> of <值> bytes does not fit a 32-bit length, the packet is not appended` | 包长溢出 | 第一次 |
| `d3d12_cmd_bundle_append: bundle <地址>: cannot append a packet of type <值> of <值> bytes: no host memory for a <值>-byte block, the packet is not appended` | 块分配失败 | 第一次；随后进入出错态 |
| `<入口名>: bundle command list <地址>: StartSlot=<值> NumViews=<值> views=<地址> cannot be packed (the limit is 32 slots), the call is not recorded` | 顶点缓冲个数超上限 | 第一次 |
| `<入口名>: bundle command list <地址>: RootParameterIndex=<值> Num32BitValuesToSet=<值> pSrcData=<地址> cannot be packed (the limit is 64 values), the call is not recorded` | 根常量个数超上限 | 第一次 |
| `<入口名>: bundle command list <地址>: NumDescriptorHeaps=<值> but pDescriptorHeaps is NULL, the call is not recorded` | 堆个数非 0 而数组为空 | 第一次 |
| `<入口名>: bundle command list <地址>: Count=<值> but pParams is NULL, the call is not recorded` | 立即写入的参数为空 | 第一次 |
| `<入口名>: bundle command list <地址>: this call is not allowed on a bundle (the runtime drops it), nothing is recorded` | 不在允许表的入口 | 每个入口第一次 |
| `pfnExecuteBundle: bundle command list <地址>: cannot execute bundle <地址>: a bundle cannot execute another bundle, nothing is replayed` | 在 Bundle 上执行 | 第一次 |
| `pfnExecuteBundle: command list <地址>: <地址> is not a created bundle command list, nothing is replayed` | 被执行的对象不是 Bundle | 第一次 |
| `pfnExecuteBundle: command list <地址>: bundle <地址> is <状态>, only a closed bundle can be executed, nothing is replayed` | 被执行的对象没有关闭 | 每种状态第一次 |
| `pfnExecuteBundle: command list <地址>: the bundle sets descriptor heap <地址> at index <值> but the command list has <地址> (CBV_SRV_UAV) and <地址> (sampler), a bundle must use the heaps of its parent list, the call is not replayed` | 堆与调用方不同 | 第一次 |
| `pfnExecuteBundle: command list <地址>: bundle <地址>: packet type <值> (<值> bytes) is not known to this build, the rest of the bundle is not replayed` | 未知的命令包类型 | 第一次 |
