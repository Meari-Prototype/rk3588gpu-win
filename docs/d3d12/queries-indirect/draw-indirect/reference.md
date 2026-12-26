# 间接绘制的参考

上级：[间接绘制](README.md)。判定与理由见 [design.md](design.md)。

## 表项与只读查询

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_signature.c`，声明在同目录 `d3d12_cmd_signature.h`；`indirect` 区在 `d3d12_indirect_area.c` 的 `d3d12_ddi_area_indirect` 写入设备核心表 0109 的下标 71～73 与命令列表表 0108 的下标 16。

| 表项 | 原型 | 说明 |
|---|---|---|
| `pfnCalcPrivateCommandSignatureSize`（下标 71） | `SIZE_T d3d12_cmd_signature_calc_private_size(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001 *)` | `pArgs` 为空写一行原因、回 0；否则回 `sizeof(头) + NumArgumentDescs × sizeof(表项)` |
| `pfnCreateCommandSignature`（下标 72） | `HRESULT d3d12_cmd_signature_create(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001 *, D3D12DDI_HCOMMANDSIGNATURE)` | 校验通过后把对象就地构造在 `hSignature.pDrvPrivate`，记种类、动作参数、步长、根签名与整张参数表，回 `S_OK`；拒绝按下面的表 |
| `pfnDestroyCommandSignature`（下标 73） | `void d3d12_cmd_signature_destroy(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDSIGNATURE)` | 清掉对象并写销毁行；空句柄或未经本入口建出的对象只写一行原因 |
| `pfnExecuteIndirect`（命令列表表下标 16） | `void APIENTRY d3d12_cmd_list_execute_indirect(D3D12DDI_HCOMMANDLIST, D3D12DDI_HCOMMANDSIGNATURE, UINT MaxCommandCount, D3D12DDIARG_BUFFER_PLACEMENT ArgumentBuffer, D3D12DDIARG_BUFFER_PLACEMENT CountBuffer)` | 按签名的种类分派；参数不合法写原因、跳过，后端缺失与失败进入出错态 |

只读查询（对象只经这些入口取用，不解引用字段）：

| 查询 | 回答 |
|---|---|
| `d3d12_cmd_signature_is_created` | 是否建出 |
| `d3d12_cmd_signature_byte_stride` | 建立时收下的 `ByteStride` |
| `d3d12_cmd_signature_command_bytes` | 一条命令的参数字节数（参数表最后一项的偏移加它的大小） |
| `d3d12_cmd_signature_kind` | `GRAPHICS`、`COMPUTE` 或 `NONE`（没有建出） |
| `d3d12_cmd_signature_action_type`、`d3d12_cmd_signature_action_offset` | 动作参数的类型与它在一条命令里的偏移 |
| `d3d12_cmd_signature_arg_count`、`d3d12_cmd_signature_arg` | 参数表项数与第 i 项（越界回假） |
| `d3d12_cmd_signature_root_signature` | 根签名句柄的 `pDrvPrivate`（可以为空） |
| `d3d12_cmd_signature_changes_state` | 参数表里除动作参数以外是否还有项 |
| `d3d12_cmd_signature_vb_slot_mask` | 改写的顶点槽，第 n 位为 1 表示槽 n |
| `d3d12_cmd_signature_has_index_buffer`、`d3d12_cmd_signature_has_incrementing_constant` | 是否带索引缓冲参数、是否带递增常量参数 |

## 两个缓冲的放置与区间

两个缓冲都用 `D3D12DDIARG_BUFFER_PLACEMENT` 给出：`BaseAddress.UMD.hResource` 是资源句柄、`BaseAddress.UMD.Offset` 是子资源偏移。计数缓冲的资源句柄为空表示没有计数缓冲。

| 缓冲 | 所需字节数 | 取回的条件 |
|---|---|---|
| 参数缓冲 `ArgumentBuffer` | `(MaxCommandCount - 1) × 步长 + 一条命令的字节数` | 句柄非空、资源建出、`ResourceType` 是 `D3D12DDI_RT_BUFFER`、后端缓冲非空 |
| 计数缓冲 `CountBuffer` | 4 | 同上（句柄为空表示没有） |

两个偏移按 4 字节对齐；偏移加所需字节数按 64 位核对不回绕且不超过资源的 `Width`；资源的 GPU 地址加偏移不回绕。图形一支把后端缓冲的偏移与偏移之和交给后端（缓冲基址加 `ArgumentBuffer` 偏移，计数同理）。

## 后端表与 PanVK 一侧

设备后端表"绘制"一节的 `cmd_draw_indirect`：

```
HRESULT (*cmd_draw_indirect)(struct d3d12_device *dev, void *cmdbuf,
                             bool indexed, void *buffer, uint64_t offset,
                             void *count_buffer, uint64_t count_offset,
                             uint32_t max_count, uint32_t stride);
```

`count_buffer` 为空表示没有计数缓冲。转接在 `d3d12_draw_panvk.c`，PanVK 一侧的入口在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的"绘制"一节：

```
VkResult panvk_d3d12_internal_cmd_draw_indirect(
   struct panvk_device *device, void *cmdbuf, bool indexed, VkBuffer buffer,
   uint64_t offset, VkBuffer count_buffer, uint64_t count_offset,
   uint32_t max_count, uint32_t stride);
```

入口按 Vulkan 的合法使用核对再经设备分发表调四个 Vulkan 入口之一。参数缓冲与计数缓冲的用途位、绑定与区间由前端与内存一侧保证；带索引绘制要绑定的索引缓冲由绘制前的准备绑好。

签名改列表状态时这一支不调用：此时图形签名经后端表"绘制"一节的 `cmd_draw_indirect_state` 交给 PanVK 的 `panvk_d3d12_internal_cmd_draw_indirect_state`，由它在 CPU 上逐条录一次只含一条命令的间接绘制。原型、补丁表与拒绝见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)，绘制前的覆盖参数见[绘制与输入装配的设计](../../draw/draws/design.md)的"绘制前的公共准备"。

## 拒绝表

建签名的拒绝按固定次序判定，一处的拒绝不再看后面的字段：

| 条件 | 返回 | 原因短语 |
|---|---|---|
| 参数指针为空 | `E_INVALIDARG` | `args is NULL` |
| 描述数组指针为空而个数非 0 | `E_INVALIDARG` | `pArgumentDescs is NULL` |
| 类型不是头文件里的取值 | `E_INVALIDARG` | `is not a D3D12DDI_INDIRECT_ARGUMENT_TYPE value` |
| 参数个数为 0 | `E_INVALIDARG` | `has no argument desc` |
| 参数个数超过 128 | `E_INVALIDARG` | `has more than 128 argument descs` |
| 动作参数多于一个 | `E_INVALIDARG` | `has more than one draw or dispatch argument desc` |
| 一个动作参数也没有 | `E_INVALIDARG` | `has no draw or dispatch argument desc, the command signature desc must have exactly one` |
| 动作参数不在最后 | `E_INVALIDARG` | `is a draw or dispatch argument that is not last` |
| 有索引缓冲参数而动作不是带索引绘制 | `E_INVALIDARG` | `is an index buffer argument but the action is not DRAW_INDEXED` |
| 派发类动作带顶点或索引缓冲参数 | `E_INVALIDARG` | `is a vertex or index buffer argument in a dispatch signature` |
| 光线追踪派发 | `E_NOTIMPL` | `is a raytracing dispatch argument (D12-ADV)` |
| 网格派发 | 收下 | 图形签名，动作参数 12 字节 |
| 改根参数而没有根签名 | `E_INVALIDARG` | `changes a root argument but hRootSignature is NULL` |
| 根参数下标越过根签名 | `E_INVALIDARG` | `is beyond the root signature` |
| 根参数类型不符 | `E_INVALIDARG` | `does not match the root parameter type` |
| 根常量的个数为 0、根常量或递增常量的范围越过该根参数 | `E_INVALIDARG` | `is 0`、`is beyond the root constants` |
| 第二个递增常量、第二个索引缓冲 | `E_INVALIDARG` | `has more than one incrementing constant`、`has more than one index buffer argument` |
| 顶点槽不小于 32、同一槽出现两次 | `E_INVALIDARG` | `is not below 32`、`binds a vertex buffer slot twice` |
| 步长小于一条命令 | `E_INVALIDARG` | 带状态参数时 `is smaller than the command bytes`；只有动作参数时 `is smaller than 16`、`is smaller than 20`、`is smaller than 12` |
| 步长不是 4 的倍数 | `E_INVALIDARG` | `is not a multiple of 4` |
| 节点掩码不是 0 与 1 | `E_INVALIDARG` | `is not 0 or 1` |

执行一侧的拒绝都写一行原因、忽略这一次调用，不进入出错态：

| 条件 | 结果 |
|---|---|
| 命令列表没建出、状态不是录制 | 拒绝，不录命令 |
| 签名不是建出的对象 | 跳过 |
| 参数缓冲或计数缓冲的句柄为空、资源没建出、不是缓冲、没有后端缓冲 | 跳过 |
| 缓冲偏移不是 4 字节对齐 | 跳过 |
| 偏移加所需字节数按 64 位回绕 | 跳过；原因串 `range overflow` |
| 偏移加所需字节数越过 `Width` | 跳过；原因串 `range beyond width` |
| 资源的 GPU 地址加偏移回绕 | 跳过 |
| 图形一支：`d3d12_cmd_draw_prepare` 拒绝（例如带索引绘制没有索引缓冲） | 跳过，绘制前的准备已写原因 |
| 图形一支：后端缺失、`cmd_draw_indirect` 失败 | 进入出错态并经 `pfnSetCommandListErrorCb` 报一次 |
| 图形一支且签名改列表状态：列表的根签名与签名不符、后端缺失或失败 | 见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)的拒绝表 |
| 派发一支：管线状态与根签名摘要四项不符、临时缓冲或屏障失败、展开失败 | 见[间接派发](../../commands/dispatch-indirect/reference.md)的拒绝表 |

PanVK 一侧的间接绘制入口另拒：设备或命令缓冲为空、参数缓冲为空、条数大于 1 而没有启用 `multiDrawIndirect`、带计数而没有启用 `drawIndirectCount`、参数偏移不是 4 的倍数、计数偏移不是 4 的倍数、步长不是 4 的倍数、步长小于一条命令的结构。每类写一次全文，之后只计数。

## 日志行

| 日志行（原文） | 含义 |
|---|---|
| `pfnCreateCommandSignature: command signature <地址> created: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics\|compute>, root signature <地址>, state arguments <个数>` | 签名建出；末尾是动作参数以外的参数个数 |
| `pfnDestroyCommandSignature: command signature <地址> destroyed: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics\|compute>` | 签名拆掉 |
| `pfnCreateCommandSignature: command signature desc rejected: <字段>=<取值> (<原因>), return HRESULT 0x<码>` | 建签名被拒，原因短语见上表 |
| `pfnExecuteIndirect: command list <地址>: command signature <地址> is not a created command signature, the indirect execution is skipped` | 签名不是建出的对象 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> resource handle is NULL, the indirect execution is skipped`（另有 `is not a created resource`、`ResourceType=<取值> is not BUFFER`、`has no backend buffer`） | 缓冲取不回 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> is not 4-byte aligned, the indirect execution is skipped` | 偏移不对齐 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> plus <字节数> bytes overflows, the indirect execution is skipped` | 64 位溢出 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> plus <字节数> bytes ends at <末尾>, beyond the resource Width=<宽度>, the indirect execution is skipped` | 越过资源宽度 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> address=0x<16 位> plus offset=<取值> overflows, the indirect execution is skipped` | GPU 地址回绕 |
| `pfnExecuteIndirect: command list <地址>: this build has no indirect draw backend, the indirect execution is not recorded` | 后端缺失 |
| `pfnExecuteIndirect: command list <地址>: backend cmd_draw_indirect returned HRESULT 0x<码> (indexed <0\|1>, <条数> commands, byte stride <步长>, count buffer <set\|none>), the indirect execution is not recorded` | 后端失败 |
| 详细开关：`pfnExecuteIndirect: command list <地址>: <条数> commands executed: byte stride <步长>, <count buffer read directly\|argument buffer read directly>, pipeline state <地址>` | 图形一支（签名不改状态）录成功 |
| 详细开关：`… <条数> commands executed with state arguments: <推常量字数> push words, vertex buffer slots 0x<掩码>, index buffer <set\|none>, incrementing constant <set\|none>` | 图形一支（签名改状态）录成功，见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md) |
| `panvk_d3d12: indirect draw rejected: <项> …` 八类 | PanVK 一侧的拒绝，各项写对象与取值 |

原因键成组：参数缓冲与计数缓冲各四类取回、各三类范围，GPU 地址回绕两条；图形一支的后端缺失与失败各一条。同一原因只写第一次，计数由 `CloseAdapter` 的汇总行写出。
