# 间接派发的参考

上级：[间接派发](README.md)。判定与理由见 [design.md](design.md)。

## 入口

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_signature.c` 与 `d3d12_cmd_indirect.c`，声明在同目录 `d3d12_cmd_signature.h`；`indirect` 区在 `d3d12_indirect_area.c` 的 `d3d12_ddi_area_indirect` 写入设备核心表 0109 的下标 71～73 与命令列表表 0108 的下标 16。

| 表项 | 原型 | 说明 |
|---|---|---|
| `pfnCalcPrivateCommandSignatureSize`（下标 71） | `SIZE_T d3d12_cmd_signature_calc_private_size(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001 *)` | 参数为空写一行原因、回 0；否则回 `sizeof(头) + NumArgumentDescs × sizeof(表项)` |
| `pfnCreateCommandSignature`（下标 72） | `HRESULT d3d12_cmd_signature_create(D3D12DDI_HDEVICE, const D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001 *, D3D12DDI_HCOMMANDSIGNATURE)` | 校验通过后把对象就地构造在 `hSignature.pDrvPrivate`，记步长、根签名、种类、动作参数与整张参数表，回 `S_OK`；拒绝按下面的表 |
| `pfnDestroyCommandSignature`（下标 73） | `void d3d12_cmd_signature_destroy(D3D12DDI_HDEVICE, D3D12DDI_HCOMMANDSIGNATURE)` | 清掉对象并写销毁行；空句柄或未经本入口建出的对象只写一行原因 |
| `pfnExecuteIndirect`（命令列表表下标 16） | `void APIENTRY d3d12_cmd_list_execute_indirect(D3D12DDI_HCOMMANDLIST, D3D12DDI_HCOMMANDSIGNATURE, UINT MaxCommandCount, D3D12DDIARG_BUFFER_PLACEMENT ArgumentBuffer, D3D12DDIARG_BUFFER_PLACEMENT CountBuffer)` | 按签名的种类分派：派发签名与光线追踪派发签名逐条展开（改列表状态的交补丁表一支），图形签名经后端表的 `cmd_draw_indirect`；参数不合法写原因、跳过，后端缺失与失败进入出错态 |

- 签名对象收五种动作参数与七种改列表状态的参数：恰好一个 `DRAW`、`DRAW_INDEXED`、`DISPATCH`、`DISPATCH_RAYS` 或 `DISPATCH_MESH` 参数且排在最后，一条命令的动作参数分别是 16、20、12、104、12 字节；根常量、三种根视图、顶点与索引缓冲视图、递增常量按签名带的根签名核对之后收下。步长不小于一条命令、是 4 的倍数，`NodeMask` 只收 0 与 1，参数个数不超过 128。种类记图形、计算或光追派发三值：绘制类与网格派发记图形签名，派发记计算签名，光线追踪派发记光追派发。
- 签名对象只有 CPU 一侧的数据，没有后端对象与后端调用，不记五类未释放计数。执行一侧经 `d3d12_cmd_signature_is_created`、`_byte_stride`、`_command_bytes`、`_kind`、`_action_type`、`_action_offset`、`_arg_count`、`_arg`、`_root_signature`、`_changes_state`、`_vb_slot_mask`、`_has_index_buffer` 与 `_has_incrementing_constant` 取用，不解引用对象字段。
- `pfnExecuteIndirect` 的公共录制态核对在 `d3d12_cmd_list_state.c`：图形签名用 `d3d12_cmd_list_draw_target`，其余用 `d3d12_cmd_list_dispatch_target`。Bundle 上不读签名句柄，按派发一侧取目标。
- 图形签名的绘制前准备与后端表 `cmd_draw_indirect` 见[间接绘制的参考](../../queries-indirect/draw-indirect/reference.md)。
- 改列表状态的签名：图形一支的补丁表、覆盖参数与后端 `cmd_draw_indirect_state` 见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)；计算一支的补丁表与后端 `cmd_dispatch_indirect_state`、光线追踪派发一支的补丁表与后端 `cmd_trace_rays_indirect_state` 见同一处。派发参数与状态值的两个起点也由该处规定。

## 两个缓冲的放置

两个缓冲都用 `D3D12DDIARG_BUFFER_PLACEMENT` 给出：`BaseAddress.UMD.hResource` 是资源句柄、`BaseAddress.UMD.Offset` 是子资源偏移。计数缓冲的资源句柄为空表示没有计数缓冲。

| 缓冲 | 所需字节数 | 偏移与范围 | 取回的条件 |
|---|---|---|---|
| 参数缓冲 `ArgumentBuffer` | `(MaxCommandCount - 1) × 步长 + 一条命令的字节数`（派发与网格派发 12、光线追踪派发 104、绘制 16、带索引绘制 20；带状态参数时由参数表计算，例如 28、36、44、68、112）；第 i 条命令在偏移 `Offset + i × 步长` | `Offset` 按 4 字节对齐；按 64 位核对所需字节数不回绕且不超过 `Width`；资源的 GPU 地址加 `Offset` 不回绕 | 资源句柄非空、资源已建出、`ResourceType` 是 `D3D12DDI_RT_BUFFER`、后端缓冲非空 |
| 计数缓冲 `CountBuffer` | 4 字节的一个 32 位计数 | `Offset` 按 4 字节对齐；按 64 位核对不越界；地址加偏移不回绕 | 同上 |

- 派发签名没有计数缓冲时逐条从参数缓冲读。有计数缓冲时先经命令池的临时缓冲分配 `MaxCommandCount × 12` 字节（按 4 字节对齐），内部计算着色器 `indirect_count` 按计数把参数改写进去（计数之外的条写 0,0,0），录一条从着色器写到间接读的屏障，再从临时缓冲展开。签名改列表状态时改写与展开都从命令起点加动作偏移读派发参数，状态值仍从参数缓冲按签名步长读；两个起点见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)。
- 光线追踪派发签名同样没有计数缓冲时逐条从参数缓冲读，一条命令 104 字节。有计数缓冲时临时缓冲按 `MaxCommandCount × 104` 字节分配（按 4 字节对齐），内部计算着色器 `indirect_rays_count` 按计数把每条命令整份复制成连续的 104 字节（计数之外的条整条写 0），录一条从着色器写到间接读与着色器读的屏障，再做一次光追准备，然后从临时缓冲展开（第 i 条的偏移为临时缓冲偏移加 i × 104）。签名改列表状态时展开交后端表的 `cmd_trace_rays_indirect_state`，动作参数从改写过的临时缓冲按 104 字节读，状态值仍从参数缓冲按签名步长读。
- 交给后端的参数地址只要求 4 字节对齐 [参考: ext-src/vulkan-docs/chapters/commonvalidity/trace_rays_indirect_common.adoc:12-13]，不另拷一份 8 字节对齐的副本。
- 图形签名把条数与计数交给后端表的 `cmd_draw_indirect`，条数在 GPU 上循环，不经临时缓冲。
- `MaxCommandCount` 为 0 什么也不做：不核对缓冲、不绑定、不录命令。

## 拒绝表

建签名的拒绝按固定次序判定，一处的拒绝不再看后面的字段：

| 条件 | 返回 | 原因 |
|---|---|---|
| 参数指针为空 | `E_INVALIDARG` | `args` 为空 |
| 描述数组指针为空而个数非 0 | `E_INVALIDARG` | `pArgumentDescs` 为空 |
| 类型不是头文件里的取值 | `E_INVALIDARG` | 不是 `D3D12DDI_INDIRECT_ARGUMENT_TYPE` 的取值 |
| 参数个数为 0 | `E_INVALIDARG` | 没有可执行的命令 |
| 参数个数超过 128 | `E_INVALIDARG` | 参数表放不下 |
| 动作参数多于一个 | `E_INVALIDARG` | 一个签名只描述一次绘制或派发 |
| 一个动作参数也没有 | `E_INVALIDARG` | 签名必须恰好描述一次绘制或派发 |
| 动作参数不在最后 | `E_INVALIDARG` | 动作参数必须排在最后 |
| 有索引缓冲参数而动作不是带索引绘制 | `E_INVALIDARG` | 动作与索引缓冲的配合 |
| 派发类动作带顶点或索引缓冲参数 | `E_INVALIDARG` | 派发签名不改顶点与索引缓冲 |
| `DISPATCH_RAYS` | 收下 | 一条命令 104 字节、排在最后、用计算根签名；执行见[光线追踪](../../advanced/raytracing/design.md)（`D12-ADV-RT`） |
| `DISPATCH_MESH` | 收下 | 网格派发归图形签名，动作参数 12 字节；执行见[网格与放大着色器](../../advanced/mesh-shaders/design.md)（`D12-ADV-MESH`） |
| 改根参数的项而没有带根签名、根参数下标越过根签名、根参数类型不符、根常量的个数为 0、根常量或递增常量的范围越过、第二个递增常量 | `E_INVALIDARG` | 见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)的校验表 |
| 顶点槽不小于 32、同一槽出现两次、第二个索引缓冲 | `E_INVALIDARG` | 同上 |
| 步长小于一条命令 | `E_INVALIDARG` | 装不下动作参数；带状态参数时写 `is smaller than the command bytes` |
| 步长不是 4 的倍数 | `E_INVALIDARG` | 未按双字对齐 |
| `NodeMask` 不是 0 与 1 | `E_INVALIDARG` | 本驱动只有一张适配器的一个节点 |

执行一侧的拒绝都写一行原因、忽略这一次调用，不进入出错态：

| 条件 | 结果 |
|---|---|
| 命令列表没有建出、状态不是录制 | 拒绝，不录命令 |
| 签名不是建出的对象 | 跳过 |
| 参数缓冲或计数缓冲的句柄为空、资源没有建出、不是缓冲、没有后端缓冲 | 跳过 |
| 缓冲偏移不是 4 字节对齐 | 跳过 |
| 偏移加所需字节数按 64 位回绕 | 跳过；原因串 `range overflow` |
| 偏移加所需字节数越过资源的 `Width` | 跳过；原因串 `range beyond width` |
| 资源的 GPU 地址加偏移回绕 | 跳过 |
| 派发签名：没有管线状态、不是建成的计算管线状态、列表没有根签名、根签名摘要四项不符、列表根参数状态与着色器可见堆状态不可用 | 跳过 |
| 派发签名：有计数缓冲而列表没有命令池、临时缓冲分配失败、条数不能由一次内部派发覆盖、没有屏障后端或屏障失败 | 临时缓冲、改写与屏障的失败进入出错态；没有命令池与条数不能覆盖只跳过 |
| 派发签名：上传根参数失败、没有绑定或间接派发的后端、后端绑定或间接派发失败 | 进入出错态并经 `pfnSetCommandListErrorCb` 报一次 |
| 改列表状态的计算签名：列表的根签名与签名不符、后端缺失或失败 | 见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)的拒绝表 |
| 光线追踪派发签名：列表的当前管线状态不是 `pfnSetPipelineState1` 设的光追管线状态对象（没有设、设的是计算或图形管线状态、状态对象已拆） | 跳过 |
| 光线追踪派发签名：有计数缓冲而列表没有命令池、临时缓冲分配失败、条数不能由一次内部派发覆盖、没有屏障后端或屏障失败 | 临时缓冲、改写与屏障的失败进入出错态；没有命令池与条数不能覆盖只跳过 |
| 光线追踪派发签名：列表没有计算根签名，或根参数状态与着色器可见堆状态不可用 | 跳过 |
| 光线追踪派发签名：光追准备的后端调用失败（上传根参数、绑管线、设栈大小）、没有间接光追派发的后端、后端 `cmd_trace_rays_indirect2` 失败 | 进入出错态并经 `pfnSetCommandListErrorCb` 报一次 |
| 光线追踪派发签名改列表状态：列表的计算根签名与签名不符、后端 `cmd_trace_rays_indirect_state` 缺失或失败 | 见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)的拒绝表 |
| 图形签名：绘制前的准备拒绝、`cmd_draw_indirect` 的失败 | 见[间接绘制的参考](../../queries-indirect/draw-indirect/reference.md)的拒绝表 |

## 日志行

每一类拒绝按原因键写一次全文（对象、字段与取值），之后只计数。建成的签名行与销毁行第一次写关键行，之后只在 `RK_D3D12_VERBOSE` 打开时写。

| 日志行（原文） | 含义 |
|---|---|
| `pfnCreateCommandSignature: command signature <地址> created: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics\|compute\|raytracing>, root signature <地址>, state arguments <个数>` | 签名建出；末尾是动作参数以外的参数个数 |
| `pfnDestroyCommandSignature: command signature <地址> destroyed: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics\|compute\|raytracing>` | 签名拆掉 |
| `pfnCreateCommandSignature: command signature desc rejected: <字段>=<取值> (<原因>), return HRESULT 0x<码>` | 建签名被拒，`<原因>` 是 `is NULL`、`is not a D3D12DDI_INDIRECT_ARGUMENT_TYPE value`、`has no argument desc`、`has more than 128 argument descs`、`has more than one draw or dispatch argument desc`、`has no draw or dispatch argument desc, the command signature desc must have exactly one`、`is a draw or dispatch argument that is not last`、`is an index buffer argument but the action is not DRAW_INDEXED`、`is a vertex or index buffer argument in a dispatch signature`、状态参数的六类原因（见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md)）、`is smaller than 16`、`is smaller than 20`、`is smaller than 12`、`is smaller than 104`、`is smaller than the command bytes`、`is not a multiple of 4`、`is not 0 or 1` 之一 |
| `pfnExecuteIndirect: command list <地址>: command signature <地址> is not a created command signature, the indirect execution is skipped` | 签名不是建出的对象 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> resource handle is NULL, the indirect execution is skipped`（另有 `is not a created resource`、`ResourceType=<取值> is not BUFFER`、`has no backend buffer`） | 缓冲取不回 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> is not 4-byte aligned, the indirect execution is skipped` | 偏移不对齐 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> plus <字节数> bytes overflows, the indirect execution is skipped` | 64 位溢出 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> offset=<取值> plus <字节数> bytes ends at <末尾>, beyond the resource Width=<宽度>, the indirect execution is skipped` | 越过资源宽度 |
| `pfnExecuteIndirect: command list <地址>: <ArgumentBuffer\|CountBuffer> address=0x<16 位> plus offset=<取值> overflows, the indirect execution is skipped` | GPU 地址回绕 |
| `pfnExecuteIndirect: command list <地址>: no pipeline state is set, the indirect execution is skipped`（另有 `pipeline state <地址> is not a created compute pipeline state`、`no root signature is set`、`the root signature summary (...) does not match the pipeline state <地址> (...)`、`the compute root parameter state is not available`、`the shader visible heap state is not available`） | 派发一支的状态门与根签名核对 |
| `pfnExecuteIndirect: command list <地址>: the list has no command pool, the indirect execution is skipped` / `command pool <地址> could not provide <字节数> bytes of scratch (HRESULT 0x<码>), the indirect execution is not recorded` / `<条数> commands cannot be covered by one internal shader dispatch, the indirect execution is skipped` | 计数缓冲的临时缓冲 |
| `pfnExecuteIndirect: command list <地址>: this build has no barrier backend` / `backend cmd_barrier returned HRESULT 0x<码>, the indirect execution is not recorded` | 屏障 |
| `pfnExecuteIndirect: command list <地址>: d3d12_root_apply_compute returned HRESULT 0x<码>, the indirect execution is not recorded`（另有无绑定后端、绑定失败两条） | 上传与绑定 |
| `pfnExecuteIndirect: command list <地址>: this build has no indirect dispatch backend` / `backend cmd_dispatch_indirect returned HRESULT 0x<码> at command <序号> of <条数>, the rest is not recorded` | 间接派发 |
| `pfnExecuteIndirect: command list <地址>: the current pipeline state <地址> is not a ray tracing pipeline state object (the command signature has a DISPATCH_RAYS argument), the ray dispatch is skipped`（另有 `state object <地址> is not a created ray tracing pipeline state object (type <取值>)` 一条） | 光追派发一支的状态门 |
| `pfnExecuteIndirect: command list <地址>: this build has no indirect ray dispatch backend, the indirect execution is not recorded` / `backend cmd_trace_rays_indirect2 returned HRESULT 0x<码> at command <序号> of <条数>, the rest is not recorded` | 间接光追派发 |
| 详细开关：`pfnExecuteIndirect: command list <地址>: <条数> ray dispatch command(s) recorded: byte stride <步长>, <argument buffer read directly\|count buffer rewritten into the command pool scratch>, pipeline <地址>` | 光追派发一支展开成功 |
| 详细开关：`pfnExecuteIndirect: command list <地址>: the count rewrite reads the ray dispatch arguments of <条数> command(s) at 0x<16 位> (byte stride <步长>) into <条数> set(s) at 0x<16 位>` | 计数改写读与写两端的地址 |
| 详细开关：`…: <条数> commands executed: byte stride <步长>, <argument buffer read directly\|count buffer rewritten into the command pool scratch>, pipeline state <地址>, shader <地址>` | 派发一支展开成功 |
| 详细开关：`…: <条数> commands executed with state arguments: <推常量字数> push words, incrementing constant <set\|none>` | 改列表状态的计算签名录成功，见[间接执行的状态参数的参考](../../cmd-12x/indirect-state/reference.md) |
| 详细开关：`…: <条数> ray dispatch command(s) executed with state arguments: <推常量字数> push words, incrementing constant <set\|none>` | 改列表状态的光追派发签名录成功，见同一处 |
| 详细开关：`pfnExecuteIndirect: command list <地址>: MaxCommandCount 0 with command signature <地址>, nothing recorded` | 0 条命令 |

- 原因键成组：参数缓冲与计数缓冲各四类（`indirect argument buffer handle` 等）与各三类范围（`indirect argument offset unaligned`、`indirect argument range overflow`、`indirect argument range beyond width` 等），GPU 地址回绕两条，状态门与执行失败各按上面的行名。同一原因只写第一次，计数由 `CloseAdapter` 的汇总行写出。
- 内部计算着色器的日志（绑定、推常量、派发与失败）见[派发的参考](../dispatch/reference.md)。
- 图形一支的日志见[间接绘制的参考](../../queries-indirect/draw-indirect/reference.md)。
