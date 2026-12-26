# 预测的参考

上级：[预测](README.md)。判定与理由见 [design.md](design.md)。

## 命令列表表的一项与区间函数

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_predicate.c`，声明在同目录 `d3d12_cmd_predicate.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 23。

| 表项与函数 | 原型 | 说明 |
|---|---|---|
| `pfnSetPredication`（下标 23） | `void APIENTRY d3d12_cmd_list_set_predication(D3D12DDI_HCOMMANDLIST hCommandList, D3D12DDI_HRESOURCE hResource, UINT64 AlignedBufferOffset, D3D12DDI_PREDICATION_OP Operation)` | 资源句柄为空：经 `d3d12_cmd_list_bind_target` 核录制态，清掉列表的谓词，不结束开着的通道、不录命令；非空：经 `d3d12_cmd_list_dispatch_target` 取目标（结束开着的通道并兑现待清，与 `d3d12_cmd_list_recording_target` 同一份规则，另交出列表对象），核对参数，经内部计算着色器解析成 32 位并录一条屏障，把这 4 字节记为列表的谓词 |
| 区间的开始 | `bool d3d12_cmd_predicate_begin(struct d3d12_cmd_list *list, D3D12DDI_HCOMMANDLIST hCommandList, struct d3d12_device *dev, void *cmdbuf, bool cover_meta)` | 列表不是 Bundle 且有谓词时设上，回真；否则回假、不调后端 |
| 区间的结束 | `void d3d12_cmd_predicate_end(D3D12DDI_HCOMMANDLIST hCommandList, struct d3d12_device *dev, void *cmdbuf, bool begun)` | `begun` 为真时传空缓冲清掉谓词 |
| 有谓词与否 | `bool d3d12_cmd_predicate_active(const struct d3d12_cmd_list *list)` | 只读，不调后端；给整视图清除判断是否改走带矩形的分支 |
| 列表的谓词状态 | `struct d3d12_cmd_predicate *d3d12_cmd_list_predicate_rw(struct d3d12_cmd_list *)`、`const struct d3d12_cmd_predicate *d3d12_cmd_list_predicate(const struct d3d12_cmd_list *)`、`void d3d12_cmd_list_predicate_clear(struct d3d12_cmd_list *)` | 状态在命令列表对象里（对象定义在 `d3d12_cmd_list_state.h`，三个函数实现在 `d3d12_cmd_list_state.c`），复位与销毁时清空 |
| 解析的读回（只供单测） | `bool d3d12_cmd_predicate_resolve_for_test(struct d3d12_cmd_predicate_resolve *out)` | 交出最近一次解析的 `src`、`dst`、`invert` 与结果所在的后端缓冲、偏移 |

`struct d3d12_cmd_predicate` 三个字段：`active` 表示列表有谓词；`buffer` 与 `offset` 是命令池临时缓冲里那份 32 位解析结果（后端缓冲与其中的偏移）。`struct d3d12_cmd_predicate_resolve` 另含 `src`（谓词值的 GPU 地址）、`dst`（解析结果的 GPU 地址）与 `invert`（0 或 1）。

## 参数的规则

- 资源：建出的缓冲，有后端缓冲；`AlignedBufferOffset` 是 8 的倍数；`AlignedBufferOffset` 不大于资源的 `Width`，且 `Width` 减它不小于 8 字节（偏移大于宽度与偏移加 8 回绕由这一个判定覆盖）；资源起点的 GPU 地址加偏移不回绕。
- `Operation`：只收 `D3D12DDI_PREDICATION_OP_EQUAL_ZERO`（0）与 `D3D12DDI_PREDICATION_OP_NOT_EQUAL_ZERO`（1）。
- 逐条拒绝都写一行原因、忽略这一次调用、列表原来的谓词不变，不进入出错态。后端缺失与后端失败（命令池缺临时缓冲、解析着色器的派发、屏障、区间的设与清）按录制中的失败处理：进入出错态并经 `pfnSetCommandListErrorCb` 报一次。
- 缓存的解析结果是 4 字节、按 4 字节对齐；推常量结构 `struct d3d12_internal_predicate_push` 是 `src`、`dst`、`invert` 与一个补位双字。
- 解析之后记下的是临时缓冲与偏移，区间用同一份；连设两次谓词时两次解析写到不同的临时位置，区间用第二个。

## 后端表与 PanVK 一侧

设备后端表"命令"一节的 `cmd_set_predicate`：

```
HRESULT (*cmd_set_predicate)(struct d3d12_device *dev, void *cmdbuf,
                             void *buffer, uint64_t offset, bool cover_meta);
```

`buffer` 为空即清；非空时谓词是 `buffer` 加 `offset` 处的 32 位值，`cover_meta` 为真时拷贝、填充、清除与解析经的 meta 作业同样按谓词跳过。转接在 `d3d12_cmd_panvk.c`，PanVK 一侧的两个入口在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_cmd.h`）的"命令"一节：

| 入口 | 原型 | 说明 |
|---|---|---|
| 设与清 | `VkResult panvk_d3d12_internal_cmd_set_predicate(struct panvk_device *device, void *cmdbuf, VkBuffer buffer, uint64_t offset, bool cover_meta)` | 空缓冲清掉条件渲染状态；非空要求内部逻辑设备启用了 `conditionalRendering`、偏移按 4 字节对齐、缓冲有 GPU 地址，设执行条件为 `NEQUAL`。不调 Vulkan 的条件渲染入口 |
| 读回（只供单测） | `bool panvk_d3d12_internal_cmd_predicate_for_test(VkCommandBuffer cmdbuf, bool *out_enabled, uint64_t *out_addr, bool *out_cover_meta)` | 交出是否开着（含继承）、地址与 `cover_meta`；命令缓冲为空或架构不是 v10 时回假并写原因 |

PanVK 一侧只读 v10 架构的命令缓冲状态（`struct panvk_cmd_buffer` 的布局随架构变化），运行中的设备不是 v10 时写原因并拒绝。

## 日志行

每一类拒绝按原因键写一次全文（对象、字段与取值），之后只计数。设谓词的关键行第一次写，之后只在 `RK_D3D12_VERBOSE` 打开时写；清谓词只在详细开关下写（运行时每次复位计算列表都调一次）。

| 日志行（原文） | 含义 |
|---|---|
| `pfnSetPredication: command list <地址>: predicate set: hResource=<地址> AlignedBufferOffset=<偏移> Operation=<取值>, 32-bit result at buffer <地址> offset=<偏移>, resource Width=<宽度>` | 设谓词成功 |
| 详细开关：`pfnSetPredication: command list <地址>: predicate cleared (hResource=NULL AlignedBufferOffset=<偏移> Operation=<取值>)` | 清谓词 |
| `pfnSetPredication: command list <地址>: hResource=<地址> is not a created resource, AlignedBufferOffset=<偏移> Operation=<取值>, the predicate is unchanged` | 资源不是建出的对象 |
| `pfnSetPredication: command list <地址>: hResource=<地址> ResourceType=<取值> is not BUFFER, AlignedBufferOffset=<偏移> Operation=<取值>, the predicate is unchanged` | 资源不是缓冲 |
| `pfnSetPredication: command list <地址>: hResource=<地址> has no backend buffer, AlignedBufferOffset=<偏移> Operation=<取值>, the predicate is unchanged` | 资源没有后端缓冲 |
| `pfnSetPredication: command list <地址>: hResource=<地址> AlignedBufferOffset=<偏移> is not 8-byte aligned, Operation=<取值>, the predicate is unchanged` | 偏移不对齐 |
| `pfnSetPredication: command list <地址>: hResource=<地址> AlignedBufferOffset=<偏移> does not fit the 8 bytes of the predicate in the resource Width=<宽度>, Operation=<取值>, the predicate is unchanged` | 偏移越过宽度或加 8 回绕 |
| `pfnSetPredication: command list <地址>: hResource=<地址> Operation=<取值> is neither EQUAL_ZERO (0) nor NOT_EQUAL_ZERO (1), AlignedBufferOffset=<偏移>, the predicate is unchanged` | 操作不是两个取值之一 |
| `pfnSetPredication: command list <地址>: predicate resource <地址>: address 0x<16 位> plus AlignedBufferOffset=<偏移> overflows, Operation=<取值>, the predicate is unchanged` | GPU 地址加偏移回绕 |
| `pfnSetPredication: command list <地址>: the list has no command pool, the predicate cannot be resolved, the predicate is unchanged` | 列表没有命令池 |
| `pfnSetPredication: command list <地址>: command pool <地址> could not provide the 4 bytes of predicate result scratch (HRESULT 0x<码>), the predicate is unchanged` | 临时缓冲分配失败 |
| `pfnSetPredication: command list <地址>: this build has no barrier backend, the predicate cannot be resolved, the predicate is unchanged` / `backend cmd_barrier returned HRESULT 0x<码>, the predicate is unchanged` | 屏障缺失或失败 |
| `d3d12_cmd_predicate_begin: command list <地址>: this build has no command backend for setting a predicate, the commands of this call are not predicated, report E_FAIL (0x80004005)` | 区间的后端缺失 |
| `d3d12_cmd_predicate_begin: command list <地址>: backend cmd_set_predicate returned HRESULT 0x<码>, the commands of this call are not predicated` | 区间的设失败 |
| `d3d12_cmd_predicate_end: this build has no command backend for clearing a predicate, report E_FAIL (0x80004005)` / `backend cmd_set_predicate returned HRESULT 0x<码>, the predicate stays set` | 区间的清失败 |

原因键成组：资源取回四类（`predicate resource not created`、`predicate resource not a buffer`、`predicate resource no backend buffer`、`predicate without a command pool`）、偏移与操作各一类、地址回绕一类、临时缓冲与屏障各一类。同一原因只写第一次，计数由 `CloseAdapter` 的汇总行写出。
