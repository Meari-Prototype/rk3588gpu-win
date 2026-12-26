# 派发的参考

上级：[派发](README.md)。判定与理由见 [design.md](design.md)。

## 命令列表表的一项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_dispatch.c`，声明在同目录 `d3d12_cmd_dispatch.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 4。入口没有返回值：参数不合法写一行原因、跳过（同一原因只写第一次），录制中后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（[命令列表的参考](../command-lists/reference.md)）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_dispatch_target`。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnDispatch`（下标 4，`PFND3D12DDI_DISPATCH`）[SDK: um/d3d12umddi.h:1776-1778] | 列表句柄、三个 `UINT` 组数 | 按次序核对与录制：管线状态、根签名摘要四项、维数（任一维为 0 什么也不做、上限 65535）、上传根参数、重绑着色器、派发 |

## 与两方的接口

派发处在命令列表与管线状态两方之间：列表一方交出录制态核对、两份根参数状态与重绑的记账，管线状态一方交出编译结果与根签名摘要。

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_cmd_list_dispatch_target` | `d3d12_cmd_list_state.c` | 按转换表核对录制态，交出列表对象与设备、当前命令缓冲 |
| `d3d12_cmd_list_pipeline` | 同上 | 读列表存下的管线状态（[命令列表的参考](../command-lists/reference.md)） |
| `d3d12_cmd_list_root_heaps_rw`、`d3d12_cmd_list_root_state_rw` | 同上 | 两份根参数状态的可写指针（上传要写它们） |
| `d3d12_cmd_list_compute_bound`、`d3d12_cmd_list_compute_bound_set` | 同上 | 读与记重绑的记账：当前命令缓冲里绑着的着色器所属的管线状态 |
| `d3d12_pipeline_get_shader`、`d3d12_pipeline_get_root_signature` | `d3d12_pipeline.c` | 管线状态一方的两个只读查询（[计算管线状态的参考](../../shaders/compute-pso/reference.md)） |
| `d3d12_root_apply_compute` | `d3d12_cmd_root.c` | 上传根参数（[根参数的参考](../../binding/root-arguments/reference.md)） |
| 后端表 `cmd_bind_compute_shader`、`cmd_dispatch` | `d3d12_cmd_backend.h`（"命令"一节，总说明在主表 `d3d12_device_backend.h`） | 绑一份管线状态的编译结果；录一次派发 |

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。成功的录制只在详细开关下写一行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnDispatch: command list <地址> is <状态>, the call is rejected` | 状态门拒绝（已建与已关闭） | 第一次 |
| `pfnDispatch: command list <地址>: no pipeline state is set, the dispatch is skipped` | 没有管线状态 | 第一次 |
| `pfnDispatch: command list <地址>: pipeline state <地址> is not a created compute pipeline state, the dispatch is skipped` | 不是建成的管线状态 | 第一次 |
| `pfnDispatch: command list <地址>: no root signature is set, the dispatch is skipped` | 没有根签名 | 第一次 |
| `pfnDispatch: command list <地址>: the root signature summary (version=<n>, parameters=<n>, static samplers=<n>, push dwords=<n>) does not match the pipeline state <地址> (version=<n>, parameters=<n>, static samplers=<n>, push dwords=<n>), the dispatch is skipped` | 摘要四项不符 | 第一次 |
| `pfnDispatch: command list <地址>: group counts <x>x<y>x<z> exceed the per-dimension limit 65535, the dispatch is skipped` | 维数超上限 | 第一次 |
| `pfnDispatch: command list <地址>: d3d12_root_apply_compute returned HRESULT 0x<码>, the dispatch is not recorded` | 上传失败 | 第一次；进入出错态并报一次 |
| `pfnDispatch: command list <地址>: this build has no shader bind backend, the dispatch is not recorded`（绑定的入口缺失）与 `…no dispatch backend…`（派发的入口缺失） | 后端缺失 | 第一次；进入出错态并报一次 |
| `pfnDispatch: command list <地址>: backend cmd_bind_compute_shader returned HRESULT 0x<码> (pipeline state <地址>, shader <地址>), the dispatch is not recorded` | 绑定的后端失败 | 第一次；进入出错态并报一次 |
| `pfnDispatch: command list <地址>: backend cmd_dispatch returned HRESULT 0x<码> (group counts <x>x<y>x<z>), the dispatch is not recorded` | 派发的后端失败 | 第一次；进入出错态并报一次 |
| 详细开关：`pfnDispatch: command list <地址>: dispatch <x>x<y>x<z> recorded: pipeline state <地址>, shader <地址>` | 录制成功 | 每次详细开关下 |
| 详细开关：`pfnDispatch: command list <地址>: group counts <x>x<y>x<z> contain a zero, nothing recorded` | 空派发 | 每次详细开关下 |

原因键：`dispatch rejected by state`、`dispatch entry to a list not created`、`dispatch without pipeline state`、`dispatch pipeline state not created`、`dispatch without root signature`、`dispatch root signature mismatch`、`dispatch group count over limit`、`dispatch root upload failed`、`no shader bind backend`、`no dispatch backend`、`backend bind compute shader failed`、`backend dispatch failed`。

维数上限与 [SDK: um/d3d12.h:748] 的 `D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION`（65535）相同，实现里的常量是 `d3d12_cmd_dispatch.c` 的 `D3D12_CMD_DISPATCH_MAX_GROUPS`。

## 内部计算着色器

派发、间接执行、UAV 清除、遮挡查询与预测共用的内部计算着色器收在 `d3d12_internal_shader.c`；本微模块的五份 GLSL 在 `src/panfrost/d3d12/internal_shaders/`（同一目录另有显示与虚拟显示用的四份，不属本节）：

| 着色器 | 用途 |
|---|---|
| `clear_buffer.comp` | 把一个重复字图案写进目的缓冲 |
| `indirect_count.comp` | 按计数改写间接派发的参数 |
| `query_gather.comp` | 把遮挡与流输出统计各段的结果按字段求和，写进堆缓冲 |
| `query_binary.comp` | 把遮挡查询的结果归一成 0 或 1 |
| `predicate_resolve.comp` | 把应用的 64 位谓词按操作解析成 32 位 |

五份都按固定次序派发：绑内部着色器、推常量、派发（每组 64 线程）。推常量结构、派发助手与重绑记账的作废见 [design.md](design.md) 的"内部计算着色器"一节；谓词解析的规则见[预测的设计](../../queries-indirect/predication/design.md)。
