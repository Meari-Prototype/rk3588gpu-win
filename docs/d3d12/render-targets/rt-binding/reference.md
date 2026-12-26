# 渲染目标绑定的参考

上级：[渲染目标绑定](README.md)。判定与理由见 [design.md](design.md)。

## 命令列表表的一项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_rt.c`，声明在同目录 `d3d12_cmd_rt.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 48。入口没有返回值：参数不合法写一行原因、忽略（同一原因只写第一次）；不调用 `pfnSetErrorCb`，不进入出错态（本入口不经后端表）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_bind_target`。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnOMSetRenderTargets`（下标 48，`PFND3D12DDI_OM_SET_RENDER_TARGETS_0003`）[SDK: um/d3d12umddi.h:1998-2003] | 列表句柄、`NumRenderTargetDescriptors`、`pRenderTargetDescriptors`、`RTsSingleHandleToDescriptorRange`、可空的 `pDepthStencilDescriptor` | 按次序核对与换算：数组与个数的组合、单句柄范围或逐槽的句柄、深度模板句柄；把 RTV、DSV 的记录复制进列表内嵌的绑定快照 |

## 绑定快照与访问器

快照是 `struct d3d12_cmd_rt_targets`（`d3d12_cmd_rt.h`），约 520 字节，由命令列表持有：首次设渲染目标时按需堆分配，复位清内容不释放，销毁时释放；列表对象只持指针。访问器在 `d3d12_cmd_list_state.c` 实现、`d3d12_cmd_rt.h` 声明：

| 字段/访问器 | 内容 |
|---|---|
| `rt_count` | 颜色槽个数，0～8；复位后为 0 |
| `rt[8]` | 各槽复制来的 56 字节记录（`d3d12_texture_view.h` 的 `struct d3d12_texture_target_record`）；空槽与核对失败的槽是全零记录 |
| `has_dsv` | 深度模板槽是否绑着 |
| `dsv` | 深度模板槽的记录；未绑时全零 |
| `d3d12_cmd_list_rt_targets` | 只读指针，供单测与渲染通道的推断、绘制核对；没有建出或还没有设过渲染目标时回空（同样表示没有绑定） |
| `d3d12_cmd_list_rt_targets_rw` | 可写指针，本入口写它；空指针的情形与只读相同 |
| `d3d12_cmd_list_rt_targets_set` | 登记分配出的快照，`d3d12_cmd_rt.c` 的分配助手调用 |

记录的字段与字节位置见[纹理视图的参考](../../textures/texture-views/reference.md)的"渲染目标视图与深度模板视图的入口"：视图句柄、DXGI 格式、`MipSlice`、层范围、平面、DSV 只读标志、所属资源对象的地址与该 mip 的宽高。

## 与两方的接口

渲染目标绑定处在命令列表与纹理视图两方之间：列表一方交出录制态核对与快照的存放，纹理视图一方交出记录与按句柄的读回。

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_cmd_list_bind_target` | `d3d12_cmd_list_state.c` | 按转换表核对录制态，交出列表对象（与根参数十六项共用） |
| `d3d12_cmd_list_rt_targets_rw`、`d3d12_cmd_list_rt_targets_set` | 同上 | 快照的可写指针与分配后的登记 |
| `d3d12_texture_target_record_read` | `d3d12_texture_view.c` | 由 CPU 句柄按 RTV 或 DSV 类型核对并整份读回记录 |

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。成功的换算只在详细开关下写一行；空槽与解除绑定不写行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnOMSetRenderTargets: command list <地址> is <状态>, the call is rejected` | 状态门拒绝（已建与已关闭） | 第一次 |
| `pfnOMSetRenderTargets: command list <地址> was not created (magic 0x<值>), the call is rejected` | 列表没有建出 | 第一次 |
| `pfnOMSetRenderTargets: command list <地址>: the <字节数>-byte binding snapshot could not be allocated, the call is ignored` | 快照分配失败，这一次调用不改绑定 | 第一次 |
| `pfnOMSetRenderTargets: command list <地址>: invalid argument: pRenderTargetDescriptors is NULL but NumRenderTargetDescriptors=<个数>, the call is ignored` | 个数大于 0 配空数组 | 第一次 |
| `pfnOMSetRenderTargets: command list <地址>: NumRenderTargetDescriptors=<个数> exceeds the limit 8, the slots above 8 are ignored` | 个数超过 8，只存前 8 个 | 第一次 |
| `pfnOMSetRenderTargets: command list <地址>: render target <槽>: handle <句柄> is not in a RTV heap, the slot is written empty` | 颜色槽的句柄不在 RTV 堆里，该槽写成空 | 第一次 |
| `pfnOMSetRenderTargets: command list <地址>: pDepthStencil: handle <句柄> is not in a DSV heap, the depth stencil view is written empty` | 深度模板的句柄不在 DSV 堆里，写成空 | 第一次 |
| 详细开关：`pfnOMSetRenderTargets: command list <地址>: render targets bound: count=<个数>, single handle range=<0 或 1>, depth stencil=<0 或 1>` | 换算成功 | 每次详细开关下 |

原因键：`root entry to a list not created`、`root entry rejected by state`（与根参数十六项共用的先导，[命令列表的参考](../../commands/command-lists/reference.md)）、`render targets snapshot alloc`、`render targets null array`、`render targets over limit`、`render target handle heap`、`depth stencil handle heap`。

## 与其它入口的关系

- 复位把快照清零（[命令列表的参考](../../commands/command-lists/reference.md)的复位）：新一次录制里没有绑定渲染目标。
- 快照的消费方是渲染通道的推断（按附件的视图句柄与该 mip 的尺寸开合通道）与绘制（按附件个数与格式核对管线状态、只读 DSV 下不写深度与模板），它们的规则见各自的模块文档。
