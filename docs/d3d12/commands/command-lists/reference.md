# 命令列表的参考

上级：[命令列表](README.md)。校验规则、四态转换、对象生命周期、计算根参数的两份状态、关闭前的全局屏障与错误回报见 [design.md](design.md)；0040 起的 DDI 模型与运行时的调用次序见 [platform.md](platform.md)。

## 设备核心表的三项

实现都在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.c`（生命周期一侧；列表对象定义在私有头 `d3d12_cmd_list_state.h`，状态、解析与访问器在 `d3d12_cmd_list_state.c`，见 [design.md](design.md)"文件划分与钩子表"），声明在同目录 `d3d12_cmd_list.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0109 设备核心表的下标 36～38 [SDK: um/d3d12umddi.h:13518-13520]。参数校验的纯函数在 `d3d12_cmd_rules.h`。

| 表项 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `pfnCalcPrivateCommandListSize`（_0040，下标 36） | 设备、`D3D12DDIARG_CREATE_COMMAND_LIST_0040` | 对象字节数；`pArgs` 为空回 0 并写一行原因 | 参数是否可用由建列表入口判定 |
| `pfnCreateCommandList`（_0040，下标 37） | 设备、描述、`D3D12DDI_HCOMMANDLIST`、`D3D12DDI_HRTCOMMANDLIST` | 成功 `S_OK`；设备或私有内存为空、参数不合格 `E_INVALIDARG`。`Type` 收 `DIRECT`（0）与 `BUNDLE`（1），0/1 以外的取值写原因、回 `E_INVALIDARG`；这一条的原因串照代码原文为 `is not D3D12DDI_COMMAND_LIST_TYPE_DIRECT`，只在 0/1 以外的取值时写出 | 校验 → 对象就地构造（状态"已建"）→ 经适配器的只读查询取 0 号表句柄并调 `pfnSetCommandListDDITableCb` → 写建成行 |
| `pfnDestroyCommandList`（下标 38） | 设备、列表句柄 | 无 | 解除目标池的录制登记（命令缓冲不交还），清对象，写销毁行；句柄为空或没有建出只写原因 |

## 命令列表表中本模块实现的各项

| 表项（下标） | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `pfnCloseCommandList`（0） | 列表句柄 | 无 | 录制态：先录一条全局屏障（[design.md](design.md)"关闭前的全局屏障"），再结束命令缓冲，无错时置 `closed`；后端失败进入出错态并报一次。出错态：不录屏障，命令缓冲未结束时仍结束，`closed` 保持假。两种都进入已关闭态、不再持有池指针。已建与已关闭的关闭写原因拒绝 |
| `pfnResetCommandList`（1，_0040） | 列表句柄、`D3D12DDIARG_RESETCOMMANDLIST_0040` | 无 | 只在已建与已关闭态复位（出错的列表关闭之后同样可以）：复核 `CommandListFlags`、取录制器的目标池、经 `d3d12_cmd_pool_acquire` 取用命令缓冲并开始录制；成功时错误标记清零，根参数的三份状态先重置再作废（两个绑定点各一份与共用的堆状态）。录制中复位报 `E_FAIL`，其余失败报 `E_INVALIDARG` 或后端的 `HRESULT`（经 `pfnSetCommandListErrorCb`），都写原因，状态不变 |
| `pfnSetPipelineState`（29） | 列表句柄、`D3D12DDI_HPIPELINESTATE` | 无 | 录制态存下指针；出错态忽略；其余状态拒绝。句柄为空写原因并清掉已存的指针；存下的不是建成的计算管线状态时由派发核对并跳过（[派发的参考](../dispatch/reference.md)） |
| `pfnSetMarker`（49） | 列表句柄、`UINT64` | 无 | 录制态：本次录制记标记的列表把标记的低 32 位记进标记状态，并在当前命令缓冲上写下标 2 + 已记个数的时间戳（[ETW 标记的参考](../../integration/etw-markers/reference.md)）；已满或高位不同只计数，每张列表第一次写一行原因。本次录制不记标记（判定为关、列表不带 `ENABLE_MARKERS`）时写一行后忽略。出错态忽略；其余状态拒绝 |
| `pfnSetPredication`（23） | 列表句柄、`D3D12DDI_HRESOURCE`、`UINT64` 偏移、`D3D12DDI_PREDICATION_OP` | 无 | 资源句柄为空是清除谓词：清列表的谓词状态，只在详细开关下写一行。资源句柄非空是设谓词：按录制入口的解析核录制态与参数，经内部计算着色器把 64 位值按操作解析成 32 位，之后的命令按它跳过；后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次。运行时每次复位计算列表之后调用一次清除（[platform.md](platform.md)的"复位时的清除谓词"） |

### 计算根参数九项（下标 30、31、33、35、37、39、41、43、50）

实现都在 `d3d12_cmd_list.c`：各项先按转换表核对录制态（出错态忽略、其余拒绝），再把命令列表句柄换成对象内嵌的两份状态（[design.md](design.md)"计算根参数的两份状态"），调用 `d3d12_cmd_root.h` 里设置函数。参数的校验、写原因与忽略都在那一侧（[根参数的参考](../../binding/root-arguments/reference.md)）；九项都没有返回值，不写命令缓冲、不经过设备后端表。

| 表项（下标） | D12-BIND 的设置函数 | 说明 |
|---|---|---|
| `pfnSetDescriptorHeaps`（30，_0003） | `d3d12_cmd_set_descriptor_heaps` | 两绑定点的堆状态共用 |
| `pfnSetComputeRootSignature`（31） | `d3d12_cmd_set_compute_root_signature` | 空句柄表示取消 |
| `pfnSetComputeRootDescriptorTable`（33） | `d3d12_cmd_set_compute_root_descriptor_table` | 只存原始 GPU 句柄 |
| `pfnSetComputeRoot32BitConstant`（35） | `d3d12_cmd_set_compute_root_32bit_constant` | 单个根常量 |
| `pfnSetComputeRoot32BitConstants`（37，_0003） | `d3d12_cmd_set_compute_root_32bit_constants` | 多个根常量 |
| `pfnSetComputeRootConstantBufferView`（39） | `d3d12_cmd_set_compute_root_constant_buffer_view` | 64 位 GPU 地址 |
| `pfnSetComputeRootShaderResourceView`（41） | `d3d12_cmd_set_compute_root_shader_resource_view` | 同上 |
| `pfnSetComputeRootUnorderedAccessView`（43） | `d3d12_cmd_set_compute_root_unordered_access_view` | 同上 |
| `pfnClearRootArguments`（50） | `d3d12_cmd_clear_root_arguments` | 清推常量与表句柄，根签名与两块堆不动 |

命令列表表其余各项在各自的模块文件里实现，经下一节的解析函数核对录制态；图形的 `SetGraphicsRoot*` 七项（32、34、36、38、40、42、44）归图形根参数（[图形根参数的参考](../../gfx-pipelines/gfx-root-args/reference.md)），换成对象内嵌的图形根参数状态后调 `d3d12_cmd_root.h` 的通用设置函数，同样不写命令缓冲、不经过设备后端表。派发（下标 4）在[派发](../dispatch/reference.md)的模块文件里，查询三项在[时间戳查询](../timestamp-queries/reference.md)的模块文件里。

## 录制入口的解析函数

四个函数声明在 `d3d12_cmd_list.h`，共用 `d3d12_cmd_list_state.c` 的同一份状态解析（[design.md](design.md)"录制入口的状态解析"）。`entry` 是入口名，须是字符串常量。

| 函数 | 返回值 | 说明 |
|---|---|---|
| `d3d12_cmd_list_bind_target(hCommandList, entry)` | 录制态回列表对象，其余回 `NULL` | 不结束渲染通道 |
| `d3d12_cmd_list_recording_target(hCommandList, entry, &dev, &cmdbuf)` | 录制态回真并交出设备与当前命令缓冲 | 回真之前结束开着的渲染通道，结束失败回假 |
| `d3d12_cmd_list_dispatch_target(hCommandList, entry, &dev, &cmdbuf)` | 录制态回列表对象并交出设备与当前命令缓冲 | 同上，另交出列表对象 |
| `d3d12_cmd_list_draw_target(hCommandList, entry, &dev, &cmdbuf)` | 同上 | 不结束渲染通道 |

句柄为空或对象没有建出、已建与已关闭态写一行原因；出错态不写行。三者都回空或假，调用方不再往下走。另有 `d3d12_cmd_list_queue_flags(list)` 交出建列表时收下的 `QueueFlags` 原值（屏障按它定队列的着色器阶段）。

## 选表用的适配器查询

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_adapter_command_list_table(adapter, num)`（`d3d12_adapter.h`） | `pfnCreateCommandList` | 入：适配器对象指针与表号（0 或 1）。返回填表时记下的 `D3D12DDI_HRTTABLE` | 适配器在 `pfnFillDDITable` 里按表号记下运行时表句柄（填表逻辑归 `d3d12_ddi_tables.c`）；这里只读出。适配器为空、表号越界或这一号表没有填过时回空句柄。设备存活期间持有适配器对象的一个引用，`CloseAdapter` 之后这次只读查询仍然有效（[设备创建与销毁](../../loading/device/design.md)的"设备对象"、[适配器入口](../../loading/adapter/design.md)的"适配器对象的生存期"） |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 建列表 | `pfnCreateCommandList: command list <地址> created: type <类型>, queue flags 0x<值>, flags 0x<值>, node mask 0x<值>, id <值>`；`queue flags` 是 `QueueFlags` 的原值；每类队列（3D、COMPUTE、COPY）各写第一次关键行，之后只在详细开关下写 |
| 拆列表 | `pfnDestroyCommandList: command list <地址> destroyed`；同上 |
| 选表（详细开关） | `pfnCreateCommandList: command list <地址>: DDI table <地址> set via pfnSetCommandListDDITableCb` |
| 适配器没有表句柄 | `pfnCreateCommandList: the adapter <地址> has no command list table handle for table 0, pfnSetCommandListDDITableCb is not called for command list <地址>`；只写第一次 |
| 复位成功 | `pfnResetCommandList: command list <地址>: command buffer <地址> acquired from command pool <地址>, recording, recorder QueueFlags=0x<x>, command list QueueFlags=0x<x>`；两个取值是录制器与列表的 `QueueFlags` 原值；按列表的队列类型（3D、COMPUTE、COPY）各写第一次关键行，之后只在详细开关下写 |
| 关闭成功（详细开关） | `pfnCloseCommandList: command list <地址> closed: command buffer <地址>` |
| 关闭的屏障或结束失败 | `pfnCloseCommandList: ... backend cmd_barrier / cmdbuf_end returned HRESULT 0x<值>`；只写第一次；进入出错态的行：`pfnSetCommandListErrorCb: command list <地址> entered the error state: HRESULT 0x<值>, closed stays false` |
| 关闭出错的列表（详细开关） | `pfnCloseCommandList: command list <地址> closed after an error: command buffer <地址>, closed stays false` |
| 关闭被转换表拒绝 | `pfnCloseCommandList: command list <地址> is <状态名>, the close is rejected`；只写第一次 |
| 复位被转换表拒绝（录制中） | `pfnResetCommandList: command list <地址> is <recording / error>, the reset is rejected, report HRESULT 0x80004005`；只写第一次，每次都经 `pfnSetCommandListErrorCb` 报 `E_FAIL` |
| 复位的参数失败 | `<录制器没有建出 / has no target command pool / 不合格字段>` 各写第一次并经 `pfnSetCommandListErrorCb` 报 `E_INVALIDARG`；不合格字段的一行是 `pfnResetCommandList: command list <地址>: reset desc rejected: CommandListFlags=<原值> (has unknown bits), the reset is rejected` |
| 录制入口被转换表拒绝 | `<入口名>: command list <地址> is <状态名>, the call is rejected`；入口名是调用方交给解析函数的名字（`pfnSetPipelineState`、`pfnSetMarker`、计算与图形根参数各项、`pfnResourceBarrier`、`pfnDispatch` 等）。按入口各写第一次：不同入口以同一原因被拒时各写一行 |
| 录制入口收到没有建出的列表 | `<入口名>: command list <地址> was not created (magic 0x<x>), the call is rejected`；按入口各写第一次 |
| 池先于正在录制的列表销毁 | `pfnDestroyCommandPool: command pool <地址> was destroyed while command list <地址> was recording: the command list drops its command buffer and is error`；只写第一次，不经回调上报 |
| 设标记 | 本次录制不记标记时 `<pfnSetMarker: command list <地址>: marker 0x<值> ignored>`；第一次写关键行，之后只在详细开关下写 |
| 历史缓冲建成 | `markers: command list <地址>: history buffer created: allocation 0x<句柄>, <个数> timestamp slots`；第一次写关键行，之后只在详细开关下写 |
| 历史缓冲不可用 | `markers: device <地址>: history buffer unavailable: <步名> failed 0x<返回码>, retry after <毫秒> ms`；只写第一次，之后计数 |
| 标记被丢弃 | 已满 `<markers: command list <地址>: marker 0x<值> dropped: <个数> markers already recorded, capacity <容量>>`；高位不同 `<markers: command list <地址>: marker 0x<值> dropped: its high 0x<高位> differs from 0x<高位> recorded first>`；每张列表第一次 |
| 清除谓词 | `pfnSetPredication: command list <地址>: predicate cleared (hResource=NULL AlignedBufferOffset=<偏移> Operation=<取值>)`；只在详细开关下写 |
| 设谓词 | `pfnSetPredication: command list <地址>: predicate set: hResource=<地址> AlignedBufferOffset=<偏移> Operation=<取值>, 32-bit result at buffer <地址> offset=<偏移>, resource Width=<宽度>`；只写第一次，之后只在详细开关下写 |

每个拒绝写出对象、字段与取值，同一原因只在第一次出现时写出、之后仅计数。池一方的取用、结束与池复位的详细行见[命令分配器的参考](../allocators/reference.md)。

## 电脑上的检查

单测 `D12-CMD-LIST (object)`（`mesa` 的 `src/panfrost/d3d12/tests/d3d12_cmd_list_test.c`，假后端、假运行时与真适配器）：按区填表（核心表三项与命令列表表二十一项非空，未实现的项保持空）与私有内存；建列表的建成行、经真适配器查询调 `pfnSetCommandListDDITableCb`（句柄是填表时记下的那个）、适配器指针为空时不调回调；`Type`、`QueueFlags`、`CommandListFlags` 与 `NodeMask` 的"未定/未指定"取值逐个输入；生命周期（建、复位、录、关、再复位、销毁，旧命令缓冲留在池的"已用"链表）；第一次复位之前的录制入口与关闭按转换表拒绝；复位的参数失败各报一次 `E_INVALIDARG`、录制中复位报 `E_FAIL`；取用注入失败后状态与池链表不变、后端建与拆次数相等；池先于列表销毁的两种次序（已关闭的列表销毁时不读池对象，录制中的列表丢掉命令缓冲、进入出错态且不上报）；状态层的钩子表（`case_state_hooks`：Bundle 列表的后端失败让命令包跟着进入出错态，录制中池先销毁让开着的渲染通道与显式通道回到关）；七个入口在已关闭的列表上以同一原因被拒时各写一行；录制中后端失败只报一次、出错态的录制入口不再报、出错态复位被拒，出错态关闭进入已关闭态（`closed` 为假）之后复位重新录制；后端缺失时关闭失败只报一次；复制录制器（0x4）给计算列表（0x6）复位成功；经 `d3d12_queue_execute_command_lists` 交出的命令缓冲指针与取用时后端交回的相同；未关闭与 `QueueFlags` 不符的列表整批拒绝；两个线程各用自己的池与列表录 200 次；计算根参数九项各调一次，参数照原样到达对象内嵌的两份状态（推常量的三段布局按根签名查询核对，不写死），九项不产生后端命令调用，`pfnClearRootArguments` 清值不清根签名与堆，成功复位后两份状态归零并已作废，复位失败与已建、已关闭、没有建出的列表被拒时状态保持原样；图形根参数七项与 `ClearRootArguments` 清两份、复位处理两个绑定点的核对见[图形根参数的测试](../../gfx-pipelines/gfx-root-args/testing.md)。`CommandListFlags` 的 0x0 与 0x2 核对不建资源、`pfnSetMarker` 写原来那一行；0x1 与 0x3 核对建查询池（1024 个下标）、内嵌堆（私有标志含 0x40）与 8208 字节缓冲、驻留一次、复位写开始时间戳、三次 `pfnSetMarker` 写下标 2、3、4、关闭写下标 1 与一次复制、销毁按相反次序拆除；建分配失败（`0xC0000001` 与 `E_OUTOFMEMORY`）核对查询池被拆、设备写一行不可用行、1000 ms 内不再尝试；判定为关时核对不建资源；标记数据经 `d3d12_cmd_list_marker_view` 交出。上板时要核对的项见 [platform.md](platform.md)。
