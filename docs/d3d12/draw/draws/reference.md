# 绘制与输入装配的参考

上级：[绘制与输入装配](README.md)。判定与理由见 [design.md](design.md)。本文件写命令列表一侧的输入装配状态、两类绘制、刷新次序与规则头；PanVK 一侧的入口与核对见 [design.md](design.md) 的"PanVK 一侧"与[内部接口的参考](../../backend/internal-api/reference.md)。

## 输入装配的三个入口

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`，声明与状态在同目录 `d3d12_cmd_draw.h`。三个入口都是命令列表表的项，只存状态不写命令缓冲；先导 `d3d12_cmd_list_bind_target` 与设备取用 `d3d12_cmd_list_bind_device` 在 `d3d12_cmd_list_state.c`（[命令列表的参考](../../commands/command-lists/reference.md)）。已建与已关闭的列表被拒并写一行原因；出错态按转换表"忽略"接受、不写行。

| 入口（下标） | 入参 | 存进状态的内容 |
|---|---|---|
| `pfnIaSetTopology`（24） | `D3D12DDI_PRIMITIVE_TOPOLOGY` | 原值与"已设"标记（0 记未设，其余照存）；脏位拓扑 |
| `pfnIASetIndexBuffer`（45） | `const D3D12DDI_INDEX_BUFFER_VIEW *` | 后端缓冲、缓冲里的偏移、截到登记区间之内的大小、索引类型（16 位或 32 位）；空视图与地址 0 解除；脏位索引缓冲与拓扑（索引格式决定条带切断的相符判定，见"刷新的次序"第 4 步） |
| `pfnIASetVertexBuffers`（46） | `UINT StartSlot`、`UINT NumViews`、`const D3D12DDI_VERTEX_BUFFER_VIEW *` | 逐槽的后端缓冲、偏移、截到区间之内的大小、步长；地址 0 与查不到的地址解除该槽；脏位顶点缓冲 |

## 两类绘制的两个入口

同在两个文件里，命令列表表的 `pfnDrawInstanced`（下标 2）与 `pfnDrawIndexedInstanced`（下标 3）。两个入口把参数交给共用的 `draw_record`（`static`），按"做法"第 4 条的次序先核拒绝、再刷新状态、最后录绘制。绘制一侧的解析是 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_draw_target`（不结束开着的渲染通道）。

| 入口（下标） | 入参 | 录制的命令 |
|---|---|---|
| `pfnDrawInstanced`（2） | `VertexCountPerInstance`、`InstanceCountPerInstance`、`StartVertexLocation`、`StartInstanceLocation` | `cmd_draw`：顶点数、实例数、首顶点、首实例 |
| `pfnDrawIndexedInstanced`（3） | `IndexCountPerInstance`、`InstanceCountPerInstance`、`StartIndexLocation`、`BaseVertexLocation`、`StartInstanceLocation` | `cmd_draw_indexed`：索引数、实例数、首索引、带符号的顶点偏移、首实例 |

两个入口的拒绝（写原因、跳过、不进出错态）见 [design.md](design.md) 的"公共次序与拒绝"表；个数为 0 的绘制什么也不做。

## 状态与访问器

状态是 `struct d3d12_cmd_draw_state`（命令列表内嵌，按需堆分配，首次存参数时分配；复位清内容不释放，销毁释放；空指针表示没有存过参数，绘制一侧按全脏对待）：

| 字段 | 取值 |
|---|---|
| `dirty` | 七个脏位：输入装配的三位 `D3D12_CMD_DRAW_DIRTY_TOPOLOGY`（0x1）、`D3D12_CMD_DRAW_DIRTY_INDEX_BUFFER`（0x2）、`D3D12_CMD_DRAW_DIRTY_VERTEX_BUFFERS`（0x4）；视口、裁剪框、混合系数与模板参考值四位的取值见[动态状态的参考](../dynamic-state/reference.md) |
| `topology_set`、`topology` | 拓扑是否已设（0 是未设）与 DDI 原值 |
| `index_set` | 索引缓冲绑着（没设过、空视图、地址 0 与查不到的地址都是假） |
| `index_buffer`、`index_offset`、`index_size`、`index_type` | 查找表换出的后端缓冲、地址减登记区间的起点、截到区间之内的大小、`D3D12_DRAW_INDEX_TYPE_UINT16` 或 `UINT32`（解除时全 0） |
| `vb[32]` | 每槽 `buffer`、`offset`、`size`、`stride`；`buffer` 为空是该槽解除 |
| `ds_write_set`、`ds_depth_write`、`ds_stencil_mask` | 只读 DSV 下的深度模板写入的记账：是否已设过、上一次设的深度写开关与模板写掩码；不在七个脏位之内，复位清掉 |
| `vaf_set`、`vaf_location_mask` | 属性格式与偏移替换的记账：是否已交过与已交给命令缓冲的替换位置号掩码；不在七个脏位之内，复位清掉；设图形状态成功后按"有效、掩码 0"记（命令缓冲里此时是管线状态的原格式与原偏移） |

访问器与生命周期（访问器实现在 `d3d12_cmd_list_state.c`，生命周期在 `d3d12_cmd_list.c` 与 `d3d12_cmd_draw.c`）：

| 入口 | 说明 |
|---|---|
| `d3d12_cmd_list_draw_state` / `d3d12_cmd_list_draw_state_rw` | 状态的只读指针与读写指针；没有建出或还没有存过参数回空 |
| `d3d12_cmd_list_draw_state_set` | 登记分配出的状态（首次存参数时） |
| `d3d12_cmd_list_draw_target` | 绘制的解析：按转换表核对录制态、取设备与当前命令缓冲、交出列表对象；不结束开着的渲染通道 |
| `d3d12_cmd_list_gfx_bound` / `d3d12_cmd_list_gfx_bound_set` | 已交给当前命令缓冲的图形管线状态的读写：绘制交成功之后记下，复位取用新命令缓冲时清空 |
| `d3d12_cmd_draw_dirty_graphics` | 设管线状态的置脏：状态已分配时全部脏位一起置上；未分配时不动作（按全脏对待） |
| `d3d12_cmd_draw_reset` | 复位的收尾：内容清零写缺省（动态状态的缺省见[动态状态的参考](../dynamic-state/reference.md)）、全部脏位置上、只读 DSV 的写入记账清掉 |
| `d3d12_cmd_draw_flush_dynamic` | 按脏位把四类动态状态经后端表设进当前命令缓冲（绘制一侧在录绘制之前调） |

## 刷新的次序

绘制一侧在核完拒绝之后按固定次序刷新，每一步成功清它的脏位（或记账）：

| 次序 | 这一步 | 交给后端的入口 | 失败 |
|---|---|---|---|
| 1 | 视图实例化的有效掩码（管线状态带视图实例化时按命令列表的掩码算有效层掩码与变体下标；有效掩码为 0 时这次绘制跳过，只写详细行） | — | 不进错态；附件层数不够时写一次原因并跳过 |
| 2 | 渲染通道（绑定与掩码相同不动、不同先结束再开、没开直接开） | `cmd_begin_rendering` / `cmd_end_rendering` | 进错态、报一次 |
| 3 | 管线状态与各段着色器（与已交的不同时；成功后属性格式替换的记账按"有效、空集"立起） | `cmd_bind_gfx_shaders`、`cmd_set_gfx_state` | 进错态、报一次 |
| 4 | 属性格式与偏移替换（管线状态的属性引用到零绑定以外且没有绑缓冲的槽、替换集合与已交的不同时） | `cmd_set_vertex_attribute_formats` | 进错态、报一次 |
| 5 | 拓扑与条带切断（拓扑或索引缓冲脏时；补片拓扑在拓扑或管线状态脏时另设补丁控制点数） | `cmd_set_topology`、`cmd_set_patch_control_points` | 进错态、报一次 |
| 6 | 管线状态引用到的顶点绑定（脏时逐槽一次；未绑定槽与零绑定一律绑设备级全零顶点缓冲） | `cmd_bind_vertex_buffers` | 进错态、报一次 |
| 7 | 索引缓冲（脏且绑着时） | `cmd_bind_index_buffer` | 进错态、报一次 |
| 8 | 动态状态五项（视口、裁剪框、混合系数、模板参考值、深度偏移） | `cmd_set_viewports`、`cmd_set_scissors`、`cmd_set_blend_constants`、`cmd_set_stencil_reference`、`cmd_set_depth_bias` | 进错态、报一次 |
| 9 | 只读 DSV 下的深度模板写入（派生值变化时） | `cmd_set_depth_stencil_write` | 进错态、报一次 |
| 10 | 图形根参数上传 | `cmd_bind_heap_sets`、`cmd_push_root` | 进错态、报一次 |
| 11 | 录绘制 | `cmd_draw` / `cmd_draw_indexed` | 进错态、报一次 |

第 4 步替换的是引用到未绑定槽的属性的格式与字节偏移：want 是本次要替换的位置号集合（绑定号不是零绑定、槽的 `buffer` 为空），与已交的掩码相同时不再交；否则交两者的并集，want 里的属性取取零格式与偏移 0、仅在已交集合里的属性恢复管线状态的原格式与原偏移；掩码为 0 时不调。第 6 步对未绑定槽与零绑定按偏移 0、大小 64、步长 0 绑定设备级全零顶点缓冲（`dev->zero_vertex_buffer`）。理由：D3D12 的未绑定槽与缺元素输入读出的每个分量都是 0、缺失的分量不按属性格式补缺省值（功能规范 8.20），而 Mali v10 对空缓冲描述符固定返回 `(0, 0, 0, 1)`，将偏移置 0 并改绑全零缓冲后任意 `AlignedByteOffset` 的元素都从前 16 字节读出 `(0, 0, 0, 0)`。没有未绑定槽的绘制没有第 4 步的后端调用，也没有零绑定时第 6 步的调用序列与参数不变。

第 9 步的派生值：深度写取管线状态的深度写开关，DSV 的 `READ_ONLY_DEPTH` 把它压成关；模板写掩码取管线状态正面模板的写掩码，`READ_ONLY_STENCIL` 把它压成 0。与记账相同就不设。

第 5 步在拓扑脏与索引缓冲脏时都重算：条带切断的相符判定取当前索引格式（16 位索引配 0xFFFF、32 位配 0xFFFFFFFF），同一份管线状态先做非索引绘制、随后绑上 16 位索引做带索引绘制是 D3D12 的合法用法，只按拓扑脏刷新时重启会停在关。没有索引缓冲时重启按关处理，不写原因；只有带索引绘制且值或格式不符才写。

## 规则头

取值换算与判定在 `src/panfrost/d3d12/d3d12_draw_rules.h`（static inline，不写日志）。规则见 [design.md](design.md) 的"规则头"一节；各函数与结果：

| 函数 | 结果 |
|---|---|
| `d3d12_draw_topology_class_of(topology)` | 十三类：`UNDEFINED`（0）、六个基本类（1～6）、`LINE_LIST_ADJ`（10）、`LINE_STRIP_ADJ`（11）、`TRIANGLE_LIST_ADJ`（12）、`TRIANGLE_STRIP_ADJ`（13）、`PATCH`（33～64）、`UNKNOWN`（7～9、14～32、65 及以上） |
| `d3d12_draw_topology_has_adjacency(cls)` | 四个带邻接的类回真 |
| `d3d12_draw_topology_to_vk(cls)` | 基本类换 Vulkan 拓扑枚举的原值 0～5，带邻接的四类换 6～9（`*_WITH_ADJACENCY`），补片换 10（与 `VK_PRIMITIVE_TOPOLOGY_*` 相等由 `d3d12_draw_panvk.c` 的编译期断言核对）；未定义与表外回 `D3D12_DRAW_TOPOLOGY_VK_INVALID`，绘制一侧据此跳过 |
| `d3d12_draw_topology_type_of(cls)` | 类配的管线状态拓扑类型：点配 `POINT`，线的四类配 `LINE`，三角形的五类配 `TRIANGLE`，补片配 `PATCH`，未定义与表外配 `UNDEFINED` |
| `d3d12_draw_topology_type_name(type)` | 拓扑类型在原因行里的名字：`point`、`line`、`triangle`、`patch`，其余 `undefined` |
| `d3d12_draw_index_bits(format)` | `R16_UINT` 回 16、`R32_UINT` 回 32，其余回 0（`pfnIASetIndexBuffer` 把 0 按 16 位处理） |
| `d3d12_draw_strip_cut_restart(strip_cut, cls, index_bits, …)` | `*restart`：值非 0 且线带或三角带（含带邻接的两种带）且 1 配 16 位、2 配 32 位；`*mismatch`：值非 0 但重启不开（含表外取值） |
| `d3d12_draw_viewport_convert(in, out)` | y 取 TopLeftY 加 Height、高度取负；宽度 ≤ 0 写 1×0；深度范围钳到 [0, 1] |
| `d3d12_draw_scissor_convert(in, out)` | RECT 折成非负的偏移与宽高（照 vkd3d-proton：偏移取 `max(left, 0)`、`max(top, 0)`，宽高取 `max(偏移, 右下) - 偏移`）；倒置折 0 |
| `d3d12_draw_scissor_clamp(viewport, scissor, area_width, area_height, out)` | 刷新时把存下的裁剪框钳到视口（负高度取上下两边）与渲染区域之内，结果是两个矩形与渲染区域的交，偏移加宽高不超过渲染区域 |
| `d3d12_draw_clear_color(format, in, out)` | 类别 `FLOAT`（浮点、UNORM、SNORM、sRGB 交浮点）、`UINT` 与 `SINT`（按每通道位宽钳位）；换不出、深度模板与压缩格式回假 |

## 日志行

每一类失败有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。存参数与成功的绘制只在详细开关下写一行。

两个绘制入口共用 `draw_record`，行首写调用它的入口名（`pfnDrawInstanced` 或 `pfnDrawIndexedInstanced`），原因键也以入口名为调用点：同一原因在两个入口各写第一次，之后各记各的计数。表里的"入口"一列写明哪几个入口写这一行。

| 日志行（片段） | 含义 | 入口 |
|---|---|---|
| `<入口>: the …-byte draw state could not be allocated, the call is ignored` | 状态分配失败，这一次调用不改状态（输入装配三项与动态状态四项共用同一份状态与同一行，计数按入口各记） | 输入装配三项与动态状态四项 |
| `pfnIASetIndexBuffer: … pDesc->Format=<值> is not DXGI_FORMAT_R16_UINT (57) or DXGI_FORMAT_R32_UINT (42), the indices are read as 16-bit` | 索引格式不是两种之一，按 16 位绑定 | `pfnIASetIndexBuffer` |
| `pfnIASetVertexBuffers: … pViews is NULL but NumViews=<值>, the call is ignored` | 顶点缓冲数组为空 | `pfnIASetVertexBuffers` |
| `pfnIASetVertexBuffers: … StartSlot=<值> is at or above the limit 32, the call is ignored` | 起始槽不小于 32 | `pfnIASetVertexBuffers` |
| `pfnIASetVertexBuffers: … StartSlot=<值> plus NumViews=<值> exceeds the limit 32, the slots above <槽号> are ignored` | 个数越过 32 个槽，只存放进来的部分 | `pfnIASetVertexBuffers` |
| `<入口>: <字段> address 0x<值> is not inside any created buffer, the slot is written empty` | 地址查不到缓冲（顶点缓冲该槽、索引缓冲整条解除） | `pfnIASetIndexBuffer`、`pfnIASetVertexBuffers` |
| `<入口>: … no pipeline state is set, the draw is skipped` | 没有管线状态 | 两个绘制入口 |
| `<入口>: … pipeline state <指针> is not a created graphics pipeline state, the draw is skipped` | 不是建成的图形管线状态 | 两个绘制入口 |
| `<入口>: … no graphics root signature is set, the draw is skipped` | 没有图形根签名 | 两个绘制入口 |
| `<入口>: … the root signature summary (version=…, parameters=…, static samplers=…, push dwords=…) does not match the pipeline state <指针> (…), the draw is skipped` | 根签名摘要四项不符 | 两个绘制入口 |
| `<入口>: … no topology is set (pfnIaSetTopology), the draw is skipped` | 拓扑未设 | 两个绘制入口 |
| `<入口>: … topology <值> is outside the primitive topology table, this driver does not draw it, the draw is skipped` | 拓扑不绘制（表外取值；带邻接与补片类照画） | 两个绘制入口 |
| `<入口>: … topology <值> has adjacency but the internal device reports geometryShader=FALSE in gfx_caps, Vulkan forbids adjacency topologies then, the draw is skipped` | 带邻接的拓扑而内部设备没有启用 `geometryShader`。图形能力在每个命令列表的绘制状态上取一次，与视口上限共用；取不到时写下一行，之后带邻接的拓扑一律跳过 | 两个绘制入口 |
| `<入口>: command list <列表>: <the device or the backend table has no gfx caps entry|the backend gfx caps entry returned false>, so the viewport and scissor limit stays 1 and draws with an adjacency topology are skipped (geometryShader cannot be read)` | 取不到内部设备的图形能力（设备或后端表没有这一项，或它回假） | 设视口、裁剪框与绘制入口，每个入口第一次 |
| `<入口>: … topology <值> is a patch topology but pipeline state <地址> declares topology type <值>, the draw is skipped` | 拓扑类型不符（补片类也是拓扑类型 4，与非细分管线状态不符时跳过；带细分段的管线状态配非补片拓扑同此行） | 两个绘制入口 |
| `<入口>: … topology <值> has <数> control points, the hull shader declares <数>; the draw uses the topology` | 补丁控制点数与外壳段声明的输入控制点数不同（绘制仍然执行；同一原因只写第一次） | 两个绘制入口 |
| `<入口>: … topology <值> is a … topology but pipeline state <指针> declares topology type <值>, the draw is skipped` | 拓扑类型不符 | 两个绘制入口 |
| `<入口>: … the draw is indexed but no index buffer is set (pfnIASetIndexBuffer), the draw is skipped` | 带索引绘制没有索引缓冲 | `pfnDrawIndexedInstanced` |
| `<入口>: … <渲染目标或深度模板> slot <槽号> has sample count <值> but pipeline state <指针> has sample count <值>, the draw is skipped` | 附件采样数不符 | 两个绘制入口 |
| `<入口>: … pipeline state <指针> references input slot <槽号>, a command list records 32 vertex buffer slots, the draw is skipped` | 顶点输入引用槽越界 | 两个绘制入口 |
| `<入口>: … render target slot <槽号> has format <值> but pipeline state <指针> declares format <值>, the contents are undefined (…)` | 渲染目标格式不符：只写一行、仍然绘制 | 两个绘制入口 |
| `<入口>: … pipeline state <指针> has IBStripCutValue=<值> but topology <值> with <16 或 32>-bit indices cannot use it, primitive restart stays off` | 条带切断的值不符：仍然绘制；只在带索引绘制时写，非索引绘制的重启按关处理、不写 | `pfnDrawIndexedInstanced` |
| `<入口>: … backend <后端入口> returned HRESULT 0x<值> (…), the draw is not recorded` | 刷新或录绘制的后端失败：进错态、报一次 | 两个绘制入口 |
| `<入口>: … device <指针> has no zero vertex buffer for <zero-binding 或 unbound> slot <槽号>, the draw is not recorded` | 设备对象缺失全零顶点缓冲：进错态、报一次 | 两个绘制入口 |
| `<入口>: … this build has no <…> backend, the draw is not recorded` | 后端表缺项：进错态、报一次 | 两个绘制入口 |
| `d3d12_panvk_draw_dsv_formats: DSV format <值> has no Vulkan counterpart (depth stencil pipe format <值>, VkFormat <值>, a depth stencil attachment needs a VkFormat with a depth aspect), return E_INVALIDARG (0x80070057)` | 管线状态的深度模板格式换不出带深度面的 Vulkan 格式；随后绘制入口写"backend cmd_set_gfx_state returned HRESULT 0x80070057"一行。按 DXGI 取值各写第一次 | 设图形状态（后端表 `cmd_set_gfx_state`） |
| `d3d12_panvk_cmd_set_gfx_state: render target <槽号>: DXGI format <值> has no Vulkan counterpart, return E_INVALIDARG (0x80070057)` | 管线状态的渲染目标格式换不出 Vulkan 格式；随后同上。按 DXGI 取值各写第一次 | 设图形状态（后端表 `cmd_set_gfx_state`） |

状态门与出错态的行（`… is closed, the call is rejected`、`… was not created (magic 0x<值>)`）见[命令列表的参考](../../commands/command-lists/reference.md)的"日志行"。

## 与其它入口的关系

- 设管线状态（下标 29）在存句柄之外把图形状态置脏（[design.md](design.md) 的"置脏与生命周期"）；置脏的调用只有这一处。
- 绘制一侧的开通道请求与刷新由两类绘制在录制之前调（"刷新的次序"表）：刷新按脏位与本状态交后端表"绘制"一节，条带切断的判定取管线状态的 `IBStripCutValue` 与本状态的拓扑分类、索引大小，拓扑或索引缓冲脏时都重算。
- 动态状态的四个入口在绘制之前只存状态，绘制一侧经 `d3d12_cmd_draw_flush_dynamic` 刷新（[动态状态的参考](../dynamic-state/reference.md)）。
- 设渲染目标（[渲染目标绑定](../../render-targets/rt-binding/reference.md)）只改绑定快照，与本状态互不引用；两项共用同一个先导。绘制按快照开通道，并在采样数不符时拒绝。
