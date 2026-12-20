# 命令列表的平台模型

上级：[命令列表](README.md)。写 0040 起分配器与命令列表的 DDI 模型、本驱动的对应做法，以及运行时建设备与录制时对这几项的调用次序。校验规则与对象生命周期见 [design.md](design.md)。

## 0040 起的 DDI 模型

D3D12 Release 4（0040）把"命令分配器"拆成两个对象：命令池（`D3D12DDI_HCOMMANDPOOL_0040`）与命令录制器（`D3D12DDI_HCOMMANDRECORDER_0040`）[SDK: um/d3d12umddi.h:6627-6652]。建命令列表（`D3D12DDIARG_CREATE_COMMAND_LIST_0040`）不带分配器，只有 `Type`、`QueueFlags`、`ID`、`CommandListFlags` 与 `NodeMask` [SDK: um/d3d12umddi.h:6615-6621]；`pfnResetCommandList` 的参数带一个录制器句柄（`D3D12DDIARG_RESETCOMMANDLIST_0040`）[SDK: um/d3d12umddi.h:6538-6542]。运行时因此约定：

1. 建命令池，建命令录制器，`pfnCommandRecorderSetCommandPoolAsTarget` 指向录制目标池；
2. 建命令列表，列表在建立时经 `pfnSetCommandListDDITableCb(hRTCommandList, hRTTable)` 选一张命令列表表（`PFND3D12DDI_SETCOMMANDLISTDDITABLE_CB`，核心层回调表里 [SDK: um/d3d12umddi.h:2554]）；
3. 每次 `pfnResetCommandList` 时列表从录制器当时的目标池取命令缓冲并开始录制；
4. `pfnCloseCommandList` 结束录制；录制中的错误经 `pfnSetCommandListErrorCb(hRTCommandList, hr)`（[SDK: um/d3d12umddi.h:2585]）或 `pfnSetErrorCb(hRTDevice, hr)`（[SDK: um/d3d12umddi.h:2602]）交给运行时。

开发板上还没有这几项的实收参数（桩不写参数），上面的约定依 DDI 与微软 compute-only 示例驱动（[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/，提交 de4a216，MIT]）：示例的 `CosUmd12CommandList.cpp` 在 `StandUp()` 里调 `pfnSetCommandListDDITableCb` 选表，第一次 `Reset()` 才从录制器取池并取命令缓冲，取不到时经 `pfnSetErrorCb` 报 `E_OUTOFMEMORY` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:19-35、:51-86]。本驱动照这一模型，差异按 [design.md](design.md) 的"设计选择"：错误回报用 `pfnSetCommandListErrorCb`（核定），复位失败也经它回报。

## 运行时给的 `QueueFlags`

`QueueFlags` 是能力集，不是恰好一位的类型值：运行时按"这类队列要支持的操作"置位 [SDK: um/d3d12umddi.h:1435-1448]。

| 对象 | `QueueFlags` | 来源 |
|---|---|---|
| 计算队列 | 0x6（COMPUTE 加 COPY） | 开发板实测 |
| 直接队列 | 0x7 | [推断] |
| 复制队列 | 0x4 | 开发板实测 |
| 计算列表 | 0x6 | 开发板实测 |
| 计算列表的录制器 | 0x7 | 开发板实测 |
| 复制列表 | 0x4 | 开发板实测 |
| 复制列表的录制器 | 0x7 | 开发板实测 |

- 计算列表与复制列表的录制器都是 `QueueFlags=0x7`，列表 0x6、0x4。
- 录制器的 `QueueFlags` 不等于它所服务的列表的 `QueueFlags`：计算列表的录制器实收 0x7，列表是 0x6；复制列表的录制器实收 0x7，列表是 0x4。运行时建计算列表时依次建录制器、设目标池、建列表，再隐式复位一次（开发板实测的次序）。
- 驱动对三类位的任意组合都收下，队列与列表按最高的一位定类型；复位不比对录制器与列表的 `QueueFlags`（[design.md](design.md)的"复位参数的校验规则"）。
- 复位被拒时驱动经 `pfnSetCommandListErrorCb` 报错，运行时移除设备，之后的调用一律返回 `0x887A0005`（开发板实测）。
- 开发板上的读法：队列、录制器与列表各自的取值读建成行 `created: … queue flags 0x<x>`（录制器与列表的建成行按队列类型各写第一次）；哪一类列表配哪个取值的录制器，读复位成功行末尾的 `recorder QueueFlags=0x<x>, command list QueueFlags=0x<x>`（按列表的队列类型各写第一次）。

## 复位时的清除谓词

运行时每次复位计算列表之后调用一次 `pfnSetPredication`（命令列表表下标 23）：开发板实测这一项的调用次数与计算列表的复位次数相同（一次运行各 1,212 次），复制列表的复位（4 次）不调用，探针本身不设谓词。

- 调用的参数没有实测。按微软 compute-only 示例驱动的断言，这是清除谓词：资源句柄为空、偏移 0、`Operation` 是 `D3D12DDI_PREDICATION_OP_EQUAL_ZERO` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ComputeCommandListDdi.cpp:247-259] [推断]。
- 本驱动按资源句柄判断：句柄为空时清掉列表的谓词，只在详细开关下写一行 `pfnSetPredication: command list <地址>: predicate cleared (hResource=NULL AlignedBufferOffset=<偏移> Operation=<取值>)`，不结束开着的渲染通道、不录命令；开详细开关上板可以从这一行核对参数。
- 句柄非空是设谓词，已实现：核对资源、偏移与操作之后经内部计算着色器把 64 位值解析成 32 位，录一条屏障并记为列表的谓词。规则、拒绝与日志行见[预测的参考](../../queries-indirect/predication/reference.md)。

## 本驱动的对应

| 运行时的调用 | 本驱动的实现 |
|---|---|
| `pfnFillDDITable`（命令列表表，表号 0） | 填 75 项桩；表句柄 `hRTTable` 按表号记进适配器对象（[函数表](../../loading/ddi-tables/design.md)） |
| `pfnCalcPrivateCommandPoolSize` / `pfnCreateCommandPool` / 设目标 / 建录制器 | 见[命令分配器](../allocators/README.md) |
| `pfnCalcPrivateCommandListSize` / `pfnCreateCommandList` | 就地构造列表对象；经 `d3d12_adapter_command_list_table(adapter, 0)` 取回记下的句柄，调 `pfnSetCommandListDDITableCb`（[参考](reference.md)的"选表用的适配器查询"） |
| `pfnResetCommandList` | 从录制器当时的目标池取用命令缓冲（池记"已用"与"空闲"两条链表，同一池同一时间只供一张录制中的列表） |
| 录制入口（派发、拷贝、屏障、设管线状态等） | 设管线状态（存指针）、设标记（写一行后忽略）、拷贝与立即写入、屏障、查询与派发已实现（各归各自的模块目录）；其余随各模块补齐 |
| `pfnSetPredication`（复位之后的清除谓词） | 句柄为空时清掉列表的谓词，只在详细开关下写一行；非空时解析 64 位值并记为列表的谓词（[预测](../../queries-indirect/predication/README.md)） |
| `pfnCloseCommandList` | 末尾录一条全局屏障后结束命令缓冲，`closed` 置真 |
| `pfnExecuteCommandLists` | 提交入口逐张校验可提交对象，一次 `QueueSubmit2`（[提交](../../queues/submission/design.md)） |

## 运行时的调用次序

开发板已实测的次序只到建命令池为止：运行时在管线状态建成之后依次调取描述符大小与建命令池两项，建命令池失败后拆掉设备。

- 已实测的次序：能力查询 → 建设备 → 填四张表（命令列表表 `TableNum=0`、`TableSize=600`）→ 取描述符大小 → 建命令池。
- 建池之后的次序未核实：建录制器、设目标池、建命令列表、复位、录制、关闭、提交与描述符堆的调用次序 [推断]。建列表时的选表回调是否被调到本驱动、复位时给的录制器与池的配对、第一个桩行落在哪一项，未核实。
