# 清除与丢弃的参考

上级：[清除与丢弃](README.md)。判定与理由见 [design.md](design.md)。

## 命令列表表的三个表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_rt.c`，声明在同目录 `d3d12_cmd_rt.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 7、8 与 9。三项都没有返回值：参数不合法写一行原因、忽略（同一原因仅写第一次）；录制中后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报告一次。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_draw_target`。两个清除 DDI 有说明页；`pfnDiscardResource` 在 DDI 说明页里没有页面，参数与语义按 API `ID3D12GraphicsCommandList::DiscardResource` 书写。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnClearRenderTargetView`（下标 7，`PFND3D12DDI_CLEAR_RENDER_TARGET_VIEW_0003`）[SDK: um/d3d12umddi.h:2023-2028] | 列表句柄、视图的 CPU 句柄、四个 `FLOAT`、矩形个数与矩形数组 | 按次序核对与录制：句柄、记录、格式、矩形；待清、通道内清或开小通道 |
| `pfnClearDepthStencilView`（下标 8，`PFND3D12DDI_CLEAR_DEPTH_STENCIL_VIEW_0003`）[SDK: um/d3d12umddi.h:2030-2035] | 列表句柄、视图的 CPU 句柄、`UINT` 清除标志、`FLOAT` 深度、`UINT8` 模板、矩形个数与矩形数组 | 同上，另按标志与 DSV 的只读标志拆分要清的面 |
| `pfnDiscardResource`（下标 9，`PFND3D12DDI_DISCARD_RESOURCE_0003`）[SDK: um/d3d12umddi.h:2037-2048] | 列表句柄、资源句柄、可空的 `D3D12DDIARG_DISCARD_RESOURCE_0003`（矩形个数 `NumRects`、矩形数组 `pRects`、首子资源 `FirstSubresource`、子资源个数 `NumSubresources`） | 整子资源的丢弃（`pArgs` 为空表示整个资源）逐个子资源造出附件视图、按清零交给与两种清除共用的录制流程；带矩形与不可清的资源只写详细行 |

## 与两方的接口

三项处在命令列表、渲染通道与纹理视图多方之间：列表一方交出录制态核对、通道状态与绑定快照，渲染通道一方交出结束与待清表，纹理视图一方交出记录、按句柄的读回与视图缓存。

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_cmd_list_draw_target` | `d3d12_cmd_list_state.c` | 按转换表核对录制态，交出列表对象与设备、当前命令缓冲（不结束开着的通道） |
| `d3d12_cmd_list_pass_rw` | 同上 | 通道状态：开着与否、开通道时的附件快照（判断视图是不是当前绘制的附件） |
| `d3d12_cmd_pass_end` | `d3d12_cmd_pass.c` | 结束开着的通道（[渲染通道推断的参考](../pass-inference/reference.md)） |
| `d3d12_cmd_pass_defer_clear` | 同上 | 把整视图的清除记进待清表；回假只在待清表分配失败时，入口仍然立即清除 |
| `d3d12_cmd_pass_record_same` | 同上 | 丢弃找槽位时比较两条记录是否同一视图（比整条记录，不只比视图句柄） |
| `d3d12_texture_target_record_read` | `d3d12_texture_view.c` | 由 CPU 句柄按 RTV 或 DSV 类型核对并整份读回记录（[纹理视图的参考](../../textures/texture-views/reference.md)） |
| `d3d12_texture_view_rtv_params`、`d3d12_texture_view_dsv_params` | `d3d12_texture_view_rules.h` | 丢弃按子资源算视图参数（[纹理视图的参考](../../textures/texture-views/reference.md)） |
| `d3d12_texture_view_image_params`、`d3d12_texture_view_get` | `d3d12_texture_view.c` | 建视图参数与从视图缓存取视图（同一组参数只建一次） |
| `d3d12_format_typeless`、`d3d12_format_family`、`d3d12_format_rtv_pipe`、`d3d12_format_dsv`、`d3d12_format_plane_count` | `d3d12_format.c` | 无类型资源选丢弃用的视图格式；深度模板按平面数拆子资源 |
| `d3d12_layout_rules_subresource_split` | `d3d12_layout_rules.h` | 子资源下标拆成 mip、层与平面 |
| `d3d12_texture_rules_mip_levels`、`d3d12_texture_rules_layer_count` | `d3d12_texture_rules.h` | 资源的 mip 级数与层数 |
| `d3d12_draw_clear_color` | `d3d12_draw_rules.h` | 颜色按格式的数值类别换算 |
| `d3d12_draw_clear_rect_clip` | 同上 | 矩形与该 mip 尺寸求交 |
| `d3d12_draw_clear_ds_plan` | 同上 | 深度模板清除的面与拒绝标记 |
| 后端表 `cmd_begin_rendering`、`cmd_end_rendering`、`cmd_clear_attachments` | `d3d12_cmd_backend.h` 的"绘制"一节 | 开与结束小通道、通道内按矩形清附件（[内部接口的参考](../../backend/internal-api/reference.md)） |

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后仅计数；计数由 `CloseAdapter` 的汇总行写出。成功的录制只在详细开关下写一行。下面以颜色清除的入口名为例，深度模板清除的行把入口名换成 `pfnClearDepthStencilView`。丢弃经共用录制流程写的行（状态门、待清、通道内清、小通道与后端失败）把入口名换成 `pfnDiscardResource`：渲染目标一路取颜色清除的写法，深度模板一路取深度模板清除的写法。`pfnDiscardResource` 进程内第一次调用写一行关键行（入口名与全部参数），之后同一行只在详细开关下写；两个清除入口没有关键行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnClearRenderTargetView: command list <地址> is <状态>, the call is rejected` | 状态门拒绝（已建与已关闭） | 第一次 |
| `pfnClearRenderTargetView: command list <地址> was not created (magic 0x<值>), the call is rejected` | 列表没有建出 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: invalid argument: ColorRGBA is NULL, the call is ignored` | 颜色数组为空 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: invalid argument: the render target handle is 0, the call is ignored` | 视图句柄为 0 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: render target handle <句柄> is not in a RTV heap, the call is ignored` | 句柄不在 RTV 堆里 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: render target handle <句柄>: the view record is empty, the call is ignored` | 记录全零（空视图） | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: render target format <值> is not an uncompressed color format, the call is ignored` | 格式换不出数值类别 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: invalid argument: pRects is NULL but NumRects=<个数>, the call is ignored` | 有矩形而数组为空 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: NumRects=<个数> is too large for a clear rect array, the call is ignored` | 矩形个数的字节数溢出 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: cannot allocate <个数> clear rect(s), the call is ignored` | 矩形数组分配失败 | 第一次 |
| `pfnClearRenderTargetView: command list <地址>: cannot allocate the <字节数>-byte attachment snapshot, the clear is not recorded` | 小通道的快照分配失败 | 第一次 |
| `pfnClearRenderTargetView: this build has no command backend, the clear rendering pass on command list <地址> is not opened, report E_FAIL (0x80004005)` | 开通道的后端缺失 | 第一次；进入出错态并报告一次 |
| `pfnClearRenderTargetView: this build has no command backend, the clear on command list <地址> is not recorded, report E_FAIL (0x80004005)` | 清附件的后端缺失 | 第一次；进入出错态并报告一次 |
| `pfnClearRenderTargetView: command list <地址>: backend cmd_begin_rendering returned HRESULT 0x<码>, the clear is not recorded` | 开通道的后端失败 | 第一次；进入出错态并报告一次 |
| `pfnClearRenderTargetView: command list <地址>: backend cmd_clear_attachments returned HRESULT 0x<码>, the clear is not recorded` | 清附件的后端失败 | 第一次；进入出错态并报告一次 |
| `pfnClearDepthStencilView: command list <地址>: invalid argument: the depth stencil handle is 0, the call is ignored` | 视图句柄为 0 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: depth stencil handle <句柄> is not in a DSV heap, the call is ignored` | 句柄不在 DSV 堆里 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: depth stencil handle <句柄>: the view record is empty, the call is ignored` | 记录全零（空视图） | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: invalid argument: ClearFlags=0x<值> has bits outside the depth (0x1) and stencil (0x2) flags, the call is ignored` | 标志有两位之外的位 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: invalid argument: ClearFlags=0x<值> asks for no face, the call is ignored` | 标志为 0 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: ClearFlags=0x<值> asks for the stencil face but the depth stencil format <值> has no stencil plane, the stencil face is skipped` | 单平面格式的模板面 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: ClearFlags=0x<值> asks for the depth face but the depth stencil view is read-only on depth (flags 0x<值>), the depth face is skipped` | 只读深度面 | 第一次 |
| `pfnClearDepthStencilView: command list <地址>: ClearFlags=0x<值> asks for the stencil face but the depth stencil view is read-only on stencil (flags 0x<值>), the stencil face is skipped` | 只读模板面 | 第一次 |
| `pfnDiscardResource: command list <地址>: hDrvResource=<句柄> pArgs=<参数> NumRects=<个数> pRects=<数组> FirstSubresource=<首子资源> NumSubresources=<个数>` | 丢弃入口第一次调用的原始字段 | 进程内第一次；之后只在详细开关下写同一行 |
| `pfnDiscardResource: command list <地址>: invalid argument: hDrvResource is NULL, the discard is ignored` | 资源句柄为空 | 第一次 |
| `pfnDiscardResource: command list <地址>: resource <地址> is not a created resource, the discard is ignored` | 资源对象没有建出 | 第一次 |
| `pfnDiscardResource: command list <地址>: resource <地址>: FirstSubresource=<首子资源> NumSubresources=<个数> exceeds the <子资源数> subresources, the discard is ignored` | 子资源范围越界（含回绕） | 第一次 |
| `pfnDiscardResource: command list <地址>: invalid argument: pRects is NULL but NumRects=<个数>, the discard is ignored` | 有矩形而矩形数组为空 | 第一次 |
| `pfnDiscardResource: command list <地址>: resource <地址> format <值> has no <render target 或 depth stencil> view format, the discard has no effect` | 无类型资源的格式族里选不出可作该类附件的有类型成员 | 第一次 |
| `pfnDiscardResource: command list <地址>: resource <地址> mip <值> layer <值> plane <值>: the discard view is rejected: <字段>=<取值> <原因短语>, the discard of this subresource is skipped` | 该子资源的视图参数被纹理视图一侧拒绝 | 第一次 |
| 详细开关：`pfnClearRenderTargetView: command list <地址>: all <个数> clear rect(s) are empty after clipping to the <宽>x<高> mip, nothing recorded` | 全部矩形求交后为空 | 每次详细开关下 |
| 详细开关：`pfnClearRenderTargetView: command list <地址>: whole-view clear of view <句柄> (<宽>x<高>, layers <层数>, aspects 0x<值>) deferred` | 整视图清除记为待清，没有录命令 | 每次详细开关下 |
| 详细开关：`pfnClearRenderTargetView: command list <地址>: clear rendering pass opened: color slots <个数>, depth <0 或 1>, stencil <0 或 1>, area <宽>x<高>, layers <个数>` | 小通道开成 | 每次详细开关下 |
| 详细开关：`pfnClearRenderTargetView: command list <地址>: render target slot <槽> cleared in the open rendering pass: <个数> rect(s)` | 通道内清 | 每次详细开关下 |
| 详细开关：`pfnClearRenderTargetView: command list <地址>: render target <宽>x<高> cleared with a single-attachment pass: <个数> rect(s), load <clear 或 load>` | 小通道清 | 每次详细开关下 |
| 详细开关：`pfnClearDepthStencilView: command list <地址>: depth stencil view cleared in the open rendering pass: aspects 0x<值>, <个数> rect(s)` | 通道内清 | 每次详细开关下 |
| 详细开关：`pfnClearDepthStencilView: command list <地址>: depth stencil view <宽>x<高> cleared with a single-attachment pass: aspects 0x<值>, <个数> rect(s), load <clear 或 load>` | 小通道清 | 每次详细开关下 |
| 详细开关：`pfnDiscardResource: command list <地址>: resource <地址> (ResourceType=<类型>, Flags=0x<值>) is not a render target or depth stencil texture, the discard has no effect` | 资源不是可清附件（缓冲或不带两个标志的纹理） | 每次详细开关下 |
| 详细开关：`pfnDiscardResource: command list <地址>: resource <地址>: NumSubresources=0, the discard has no effect` | 子资源个数为 0 | 每次详细开关下 |
| 详细开关：`pfnDiscardResource: command list <地址>: discard of <个数> rect(s) on resource <地址> has no effect, the contents become undefined` | 带矩形的丢弃（矩形数组非空时才到；数组为空是上面的原因行） | 每次详细开关下 |
| 详细开关：`pfnDiscardResource: command list <地址>: discarded <个数> subresource(s) of resource <地址> from <首子资源> as zero clears` | 整子资源丢弃完成 | 每次详细开关下 |

原因键：`command list not created`、`rejected by state`（与绘制共用的先导，[命令列表的参考](../../commands/command-lists/reference.md)）、`clear color null value`、`clear color null handle`、`clear color handle heap`、`clear color empty record`、`clear color format`、`clear rects null array`、`clear rects over limit`、`clear rects alloc failed`、`clear pass snapshot alloc failed`、`clear no begin rendering backend`、`clear begin rendering backend failed`、`clear no clear attachments backend`、`clear attachments backend failed`、`clear depth stencil null handle`、`clear depth stencil handle heap`、`clear depth stencil empty record`、`clear depth stencil flags`、`clear depth stencil no face`、`clear depth stencil no stencil plane`、`clear depth read only`、`clear stencil read only`、`discard null resource`、`discard resource not created`、`discard subresource range`、`discard null rects`、`discard view format`、`discard view`。

## 与其它入口的关系

- 待清：整视图清除经 `d3d12_cmd_pass_defer_clear` 记进命令列表的待清表，并入与兑现的规则见[渲染通道推断的参考](../pass-inference/reference.md)。
- 通道状态：清除在通道没开或视图不是附件且没有记成待清时结束通道、开小通道并随即结束；结束失败时通道保持开着，关闭时的收尾再结束一次（[渲染通道推断的参考](../pass-inference/reference.md)）。
- 绘制：下一次绘制按当前绑定快照与开通道时的快照比较，不同时先结束再按当前绑定开（[绘制的参考](../../draw/draws/reference.md)）。
- 渲染目标绑定：两项从绑定快照判断视图是不是当前绘制的附件，快照的取值见[渲染目标绑定的参考](../rt-binding/reference.md)。
- 丢弃：整子资源的丢弃与两种清除共用一条录制流程，视图经纹理一方的视图缓存造出；通道开着时按整条记录（`d3d12_cmd_pass_record_same`）判断该子资源是不是附件。
