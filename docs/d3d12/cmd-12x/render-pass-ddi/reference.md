# 渲染通道接口的参考

上级：[渲染通道接口](README.md)。判定次序与理由见 [design.md](design.md)；运行时与外部规则见 [platform.md](platform.md)；测试见 [testing.md](testing.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_rpass.c`（两个入口）与同目录 `d3d12_cmd_rpass.h`（声明与状态）；纯函数在同目录 `d3d12_rpass_rules.h`（header-only，`static inline`）。命令列表表的填表在 `d3d12_ddi_tables.c` 的 `d3d12_ddi_fill_render_pass`，写进表类型 20（`D3D12DDI_TABLE_TYPE_0043_RENDER_PASS`）的 `D3D12DDI_RENDER_PASS_FUNCS_0053` 的两个函数指针 [SDK: um/d3d12umddi.h:18244-18259]。

| 项 | 原型 | 参数 |
|---|---|---|
| `pfnBeginRenderPass` | `PFND3D12DDI_BEGIN_RENDER_PASS_0053`，返回 `VOID` | `hCommandList`、`NumRenderTargets`、`pRenderTargets`（个数非 0 时非空）、`pDepthStencil`（可空）、`Flags` |
| `pfnEndRenderPass` | `PFND3D12DDI_END_RENDER_PASS_0053`，返回 `VOID` | `hCommandList` |

[SDK: um/d3d12umddi.h:18244-18259]

两个入口都没有返回值：参数不合法写一行原因、忽略这一次调用，不进入出错态；后端失败按 `d3d12_cmd_list_backend_failed` 处理（列表进入出错态并经 `pfnSetCommandListErrorCb` 报一次）。

### 输入结构

一个渲染目标描述是 `D3D12DDIARG_RENDER_PASS_RENDER_TARGET_DESC_0053`：描述符句柄与开始、结束访问各一项 [SDK: um/d3d12umddi.h:18211-18218]。深度模板描述是 `D3D12DDIARG_RENDER_PASS_DEPTH_STENCIL_DESC_0053`：一个描述符句柄与深度、模板各自的开始与结束访问 [SDK: um/d3d12umddi.h:18221-18231]。

开始访问是 `D3D12DDI_RENDER_PASS_BEGINNING_ACCESS_0053`：`Type` 加联合体，联合体是 `Clear`（`D3D12DDI_CLEAR_VALUES`）或 `PreserveLocal`（`AdditionalWidth`、`AdditionalHeight`）。

| `Type` | 取值 | 名称 |
|---|---|---|
| 0 | `D3D12DDI_RENDER_PASS_BEGINNING_ACCESS_TYPE_0053_DISCARD` | 内容可丢弃 |
| 1 | `..._0053_PRESERVE` | 保留内容 |
| 2 | `..._0053_CLEAR` | 按清除值加载 |
| 3 | `..._0053_NO_ACCESS` | 本通道不访问 |
| 4 | `D3D12DDI_RENDER_PASS_BEGINNING_ACCESS_TYPE_0101_PRESERVE_LOCAL_RENDER` | 局部访问，作渲染目标 |
| 5 | `..._0101_PRESERVE_LOCAL_SRV` | 局部访问，作只读资源 |
| 6 | `..._0101_PRESERVE_LOCAL_UAV` | 局部访问，作 UAV |

结束访问是 `D3D12DDI_RENDER_PASS_ENDING_ACCESS_0053`：`Type` 加联合体，联合体是 `Resolve`（`D3D12DDI_RENDER_PASS_ENDING_ACCESS_RESOLVE_PARAMETERS_0053`）或 `PreserveLocal`。结束访问的 0～6 与开始访问同名同序，`RESOLVE` 在 2 的位置。

解析参数有 `hSrcResource`、`hDstResource`、`SubresourceCount` 与 `pSubresourceParameters`、`Format`、`ResolveMode` 与 `PreserveResolveSource` [SDK: um/d3d12umddi.h:18167-18192]。一个子资源参数是 `D3D12DDI_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS_0053`：`SrcSubresource`、`DstSubresource`、`DstX`、`DstY` 与 `SrcRect`（四个字段全 0 表示整个资源）[SDK: um/d3d12umddi.h:18167-18176]。`PreserveResolveSource` 不读：本驱动的解析在源内容上不写，源总是保留，这一位为假时也不省这一步。

标志是 `D3D12DDIARG_RENDER_PASS_FLAGS_0053` 的五个已知位 [SDK: um/d3d12umddi.h:18233-18241]：

| 位 | 名称 | 本驱动的处理 |
|---|---|---|
| 0x1 | `D3D12DDI_RENDER_PASS_FLAG_0053_ALLOW_UAV_WRITES` | 只记进计划，不另做动作（通道里的 UAV 写本来就不受限） |
| 0x2 | `D3D12DDI_RENDER_PASS_FLAG_0053_SUSPENDING_PASS` | 结束时不解析 |
| 0x4 | `D3D12DDI_RENDER_PASS_FLAG_0053_RESUMING_PASS` | 全部按 `LOAD` 加载 |
| 0x8 | `D3D12DDI_RENDER_PASS_FLAG_0101_BIND_READ_ONLY_DEPTH` | 深度一面的 `PRESERVE_LOCAL_SRV` 可以上光栅；要求 DSV 带只读深度标志 |
| 0x10 | `D3D12DDI_RENDER_PASS_FLAG_0101_BIND_READ_ONLY_STENCIL` | 模板一面同上 |

已知五位之外的位写一行原因、仍然开通道（更高版本可能加位）。

### 计划的结构

`struct d3d12_rpass_plan`（`d3d12_rpass_rules.h`）是规则头的输出：

| 字段 | 含义 |
|---|---|
| `color_count`、`color[8]` | 上光栅的颜色槽，槽位 i 是 `color[i]`；每项是描述下标 `desc_index`、加载方式 `load_op` 与清除值 `clear_value[4]` |
| `dsv_bound` | 深度或模板有一面上光栅；为假时不绑 DSV |
| `depth_attach`、`stencil_attach` | 两面的挂载标志 |
| `depth_read_only`、`stencil_read_only` | 标志里 0x8 与 0x10 的原值 |
| `depth_load_op`、`depth_clear`、`stencil_load_op`、`stencil_clear` | 挂载的一面的加载方式与清除值；不挂时为 `LOAD` 与 0 |
| `resolve_count`、`resolve[10]` | 解析清单：面的类别、颜色描述下标（深度与模板为 `D3D12_RPASS_NO_INDEX`）与参数指针（不复制） |
| `allow_uav_writes`、`suspending`、`resuming` | 三个标志位 |
| `unknown_flags` | 已知五位之外的位，不算错 |
| `error`、`error_field`、`error_index`、`error_value` | 第一条错误 |

输入是 `struct d3d12_rpass_request`：个数、渲染目标数组、深度模板描述（可空）、标志原值，以及 DSV 格式有没有模板面（调用方按格式给，规则头不引格式表）。

## 日志行

入口名固定为 `pfnBeginRenderPass` 与 `pfnEndRenderPass`，写进每行的开头。原因只写第一次、之后计数。

### 原因行

| 触发 | 原文 |
|---|---|
| 列表对象里没有显式通道状态 | `%s: command list %p: the list object has no render pass state, the call is ignored` |
| 不是图形队列的直接列表 | `%s: command list %p: QueueFlags=0x%x is not a graphics command list, the render pass is ignored` |
| 已有一个显式通道未结束 | `%s: command list %p: a render pass (flags 0x%x) is still open when flags=0x%x begins another one, the open pass is ended first` |
| 深度模板句柄不在 DSV 堆里 | `%s: command list %p: pDepthStencil: handle %p is not in a DSV heap, view, format and flags are unavailable (the record is not read), the depth stencil face is treated as not bound and its CLEAR and RESOLVE accesses are dropped` |
| 深度模板视图记录为空 | `%s: command list %p: pDepthStencil: handle %p: the view record is empty (view %llu, format %u, flags 0x%x), the depth stencil face is treated as not bound and its CLEAR and RESOLVE accesses are dropped` |
| 要求只读深度而 DSV 没有该标志 | `%s: command list %p: flags=0x%x asks for a read-only depth binding but depth stencil view %p (format %u, flags 0x%x) has no read-only depth flag, the depth face is not bound for raster` |
| 要求只读模板而 DSV 没有该标志 | 同上，`read-only stencil binding`、`has no read-only stencil flag`、`the stencil face is not bound for raster` |
| 计划拒绝（五种） | `%s: command list %p: %s: %s (index %u, value %u), NumRenderTargets=%u flags=0x%x, the render pass is ignored`；第一个 `%s` 是入口名，第二个是原因短语 |
| 未知标志位 | `%s: command list %p: flags=0x%x has bits 0x%x outside the five known ones, the render pass is opened and those bits are ignored` |
| 解析清单分配失败 | `%s: command list %p: cannot allocate %u resolve item(s) of %llu bytes, the render pass is opened without resolves` |
| 解析子资源数组分配失败 | `%s: command list %p: cannot allocate %u subresource parameter(s) of %llu bytes for resolve item %u (aspect %u, index %u), the render pass is opened without resolves` |
| `EndRenderPass` 没有开着的显式通道 | `%s: command list %p: there is no render pass to end, the call is ignored` |

五种计划拒绝的原因短语（`d3d12_rpass_error_name`）：

| 短语 | 触发 | 字段名 |
|---|---|---|
| `render target count exceeds 8` | `NumRenderTargets` 大于 8 | `NumRenderTargets` |
| `render target array is NULL` | 个数非 0 而数组为空 | `pRenderTargets` |
| `beginning access type out of range` | 开始访问的类型越出 0～6 | `BeginningAccess.Type`、`DepthBeginningAccess.Type`、`StencilBeginningAccess.Type` |
| `ending access type out of range` | 结束访问的类型越出 0～6 | `EndingAccess.Type`、`DepthEndingAccess.Type`、`StencilEndingAccess.Type` |
| `resolve subresources missing` | `RESOLVE` 而 `SubresourceCount` 为 0 或子数组为空 | `*.Resolve.SubresourceCount`、`*.Resolve.pSubresourceParameters` |

列表不是录制态时由 `d3d12_cmd_list_dispatch_target` 写一行原因，见[命令列表的参考](../../commands/command-lists/reference.md)。

### 详细行

| 触发 | 原文 |
|---|---|
| `BeginRenderPass` 第一次调用 | `%s: command list %p: %u render target(s), flags 0x%x, begin/end types %s, depth/stencil begin/end types %s` |
| 通道开成 | `%s: command list %p: render pass recorded: %u color slot(s), depth %d, stencil %d, %u resolve item(s), flags 0x%x` |
| `EndRenderPass` 第一次调用 | `%s: command list %p: %u resolve item(s), flags 0x%x` |
| 挂起的结束 | `%s: command list %p: suspended render pass ended without resolves, %u item(s) left to the resuming pass, flags 0x%x` |
| 结束并解析 | `%s: command list %p: render pass ended: %u resolve item(s), flags 0x%x` |

关键行（第一次调用）的 `begin/end types` 是各渲染目标的 `开始/结束` 类型，空格分隔；没有渲染目标时写 `none`。`depth/stencil begin/end types` 是 `深度开始/深度结束 模板开始/模板结束`，没有深度模板描述时写 `none`。

## 扩展特性 10 与表类型 20

| 项 | 取值 | 位置 |
|---|---|---|
| 特性号 | 10（`D3D12DDI_FEATURE_0043_RENDER_PASS`） | `d3d12_ext_features.c` 的登记表第三行 |
| 版本 | 2（`D3D12DDI_FEATURE_VERSION_RENDER_PASS_0053_0`） | 同上的版本表 |
| 表类型 | 20（`D3D12DDI_TABLE_TYPE_0043_RENDER_PASS`） | `d3d12_ddi_tables.c` |
| 表结构 | `D3D12DDI_RENDER_PASS_FUNCS_0053`，x64 与 arm64 上 16 字节、x86 上 8 字节 | 填表时按精确相等核对 |
| 回调表 | 没有 | 登记行的回调表类型为 0 |

- "报不报"与 1006 的 `RenderPassTier` 取同一个判定（`d3d12_caps_switches.c` 的 `d3d12_caps_render_pass_supported`）：缺省报，`RK_D3D12_RPASS` 为 `"0"` 时不报、层级报 0。
- 表类型 20 不论扩展特性 10 是否报出都填满两项：运行时的两种调用次序（先填表还是先启用特性）都成立。
- 缺省两个查询报 `[4, 10]`；视频特性报出时报 `[2, 4, 10]`。启用特性 10 时写一行 `pfnEnableExtendedFeature: render pass feature (10) version %u enabled on device %p, pfnBeginRenderPass and pfnEndRenderPass answer from now on`。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_D3D12_RPASS` | `"0"` 关闭渲染通道接口；未设、空串与其它取值都打开 | 打开 | 每次回答 1006 与扩展特性查询时读一次；`OpenAdapter12` 放行之后读一次并存进适配器对象，关闭时写一行 `caps switch: RK_D3D12_RPASS="0" turns render passes off: extended feature 10 is not reported and 1006 answers RenderPassTier=0, the runtime converts render passes` |

关闭后 1006 回答 `RenderPassTier=0` 并写一行 `pfnGetCaps: Type=1006 RenderPassTier=0: RK_D3D12_RPASS="0" turns the render pass DDI off, the runtime converts render passes into OMSetRenderTargets and ordinary clears`。表类型 20 仍然填满（运行时在层级 0 时不调用这两个入口）。开关的说明与摘要串见[能力回答的参考](../../loading/caps/reference.md)的"开关"。
