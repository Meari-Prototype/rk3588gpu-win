# 渲染通道推断的参考

上级：[渲染通道推断](README.md)。判定与理由见 [design.md](design.md)。

## 通道状态与入口

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_pass.c`，声明与通道状态在同目录 `d3d12_cmd_pass.h`。通道状态内嵌在命令列表对象里（[命令列表的参考](../../commands/command-lists/reference.md)），本模块不建对象、不分配对象本身；各时机的推进在命令列表一方与绘制一侧（`d3d12_cmd_draw.c` 在绘制前调开通道请求）。入口都不经设备核心表与命令列表表：它们是命令列表一方与绘制一侧调用的内部接口，参数不合法在调用方拦下。

| 入口 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_cmd_pass_reset` | 通道状态指针 | 无 | 复位的收尾：通道视为已关，快照清内容不释放（下一次开通道复用这份内存），待清只清个数不释放 |
| `d3d12_cmd_pass_cleanup` | 通道状态指针 | 无 | 销毁的收尾：释放快照与待清表并把状态清零 |
| `d3d12_cmd_pass_end` | 通道状态、列表句柄、设备、当前命令缓冲 | 成功回真 | 结束开着的通道：没开回真、不调后端；开着经后端表的 `cmd_end_rendering` 结束，成功记为已关。失败按后端失败处理（列表进入出错态并报一次）并回假，通道保持开着 |
| `d3d12_cmd_pass_open_for_binding` | 通道状态、列表句柄、设备、当前命令缓冲、当前的绑定快照（可空） | 成功回真 | 开通道请求：绑定与快照相同回真不动；不同先结束（结束失败回假）再开；没开直接开。开通道前并入待清（见 [design.md](design.md) 的"待清"）。开失败按后端失败处理并回假，通道保持已关；快照的分配失败写原因、回假，不进出错态 |
| `d3d12_cmd_pass_record_same` | 两条视图记录的指针 | 真/假 | 是否同一视图：view、resource、format、mip、base_layer、layer_count、plane 七项相等（flags 不比）；空指针或空记录回假 |
| `d3d12_cmd_pass_record_overlap` | 两条视图记录的指针 | 真/假 | 子资源是否重叠：resource 相等且非 0、mip 相等、层区间相交（按 64 位算，覆盖回绕）；空指针或空记录回假 |
| `d3d12_cmd_pass_defer_clear` | 通道状态、列表句柄、设备、当前命令缓冲、一项待清 | 已处理回真 | 把一项整视图清除记为待清（推迟的五步见 [design.md](design.md) 的"待清"）；回假只在待清表分配失败时，调用方照旧立即清除 |
| `d3d12_cmd_pass_flush_pending` | 通道状态、列表句柄、设备、当前命令缓冲 | 成功回真 | 兑现全部待清：先结束开着的通道，再按记下的次序逐项开 `LOAD_OP_CLEAR` 的小通道并结束。成功回真、表清空；任一步后端失败回假、表清空（列表已进出错态）；没有待清时回真、不调后端、不结束通道 |
| `d3d12_cmd_pass_drop_pending` | 通道状态指针 | 无 | 丢掉全部待清、不调后端（出错态的关闭用）；通道状态为空时什么也不做 |

通道状态是 `struct d3d12_cmd_pass`：`open`（通道开着）、`binding`（开通道时的附件快照，与渲染目标绑定快照同一结构；空指针表示还没有开过通道；通道开着时非空）与 `pending`（待清表，`struct d3d12_cmd_pass_pending`，首次推迟清除时按需分配，复位清个数不释放，销毁释放；空指针表示没有待清）。绘制一侧与单测经 `d3d12_cmd_list_pass_rw`（实现在 `d3d12_cmd_list_state.c`，声明在 `d3d12_cmd_pass.h`）取读写指针；没有建出的列表回空。开通道请求的另一个入参 `targets` 是命令列表当前的渲染目标绑定快照（`d3d12_cmd_rt.h` 的只读指针），没有绑定过时传空、按无附件开。

## 渲染参数的取值

开通道的渲染参数按 [design.md](design.md) 的"渲染参数的计算"从绑定快照计算，填进后端表"绘制"一节的前端结构（`d3d12_draw_types.h` 的 `struct d3d12_draw_render_params`）；并入待清的附件由并入一步改写加载方式与清除值：

| 字段 | 取值 |
|---|---|
| `color[i].view` | 该槽绑定记录里的视图句柄（空槽为空） |
| `color[i].load_op` | `D3D12_DRAW_LOAD_OP_LOAD`；并入待清的槽为 `D3D12_DRAW_LOAD_OP_CLEAR` |
| `color[i].clear_value` | 全 0（`LOAD` 不用清除值；并入待清的槽带该待清项的清除值） |
| `depth_stencil_view` | 深度模板槽的视图句柄（未绑为空） |
| `depth.attach`、`stencil.attach` | 深度模板视图非空时：深度一面恒挂，模板一面按 DSV 格式的平面数（两平面的格式才挂） |
| `depth.read_only`、`stencil.read_only` | DSV 记录的只读标志原值（0x1 只读深度、0x2 只读模板） |
| `depth.load_op`、`stencil.load_op` | `D3D12_DRAW_LOAD_OP_LOAD`；并入待清的面为 `D3D12_DRAW_LOAD_OP_CLEAR` |
| `area_x`、`area_y` | 0 |
| `area_width`、`area_height` | 非空附件该 mip 尺寸的最小值；没有非空附件时 16384（`D3D12_CMD_PASS_FB_MAX_EXTENT`） |
| `layer_count` | 非空附件层数的最小值。没有附件时：绘制一侧（`d3d12_cmd_pass_open_for_draw`，按 `d3d12_cmd_pass_draw_layer_count`）管线写层号或带视图实例化取 256（`D3D12_CMD_PASS_FB_MAX_LAYERS`），否则取 1；显式通道开通道时（`d3d12_cmd_pass_open_explicit`）按不写层号取 1，之后同绘制一侧；不带管线的开通道请求取 256 |

两个上限常量按 PanVK 物理设备上限的编译期取值定义（`maxFramebufferWidth` 与 `maxFramebufferHeight` 为 `1 << 14`、`maxFramebufferLayers` 为 256）；两侧之一改动时同步改这两个常量。

## 与两方的接口

渲染通道推断处在命令列表与后端表两方之间：列表一方交出通道状态的存放与各时机中的兑现与结束，后端表一方交出开与结束两个入口。

| 接口 | 所在 | 用途 |
|---|---|---|
| `d3d12_cmd_list_recording_target`、`d3d12_cmd_list_dispatch_target` | `d3d12_cmd_list_state.c` | 两个公共解析：按转换表核对录制态，回真之前结束开着的通道并兑现全部待清（[命令列表的参考](../../commands/command-lists/reference.md)） |
| `d3d12_cmd_list_close` | 同上 | 关闭在录全屏障之前结束开着的通道并兑现待清；出错态的关闭丢掉待清。复位调 `d3d12_cmd_pass_reset`，销毁调 `d3d12_cmd_pass_cleanup` |
| `d3d12_cmd_list_rt_targets` | 同上 | 当前的渲染目标绑定快照（[渲染目标绑定的参考](../rt-binding/reference.md)），开通道请求的比较与取附件都从它来 |
| `d3d12_cmd_list_backend_failed` | 同上 | 开与结束失败时进入出错态并报一次 |
| 后端表 `cmd_begin_rendering`、`cmd_end_rendering` | `d3d12_cmd_backend.h` | 开与结束一次通道（换算见 [design.md](design.md) 的"后端表与转接"） |

## 日志行

每一类失败有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。通道的开与关与待清的推迟、并入、兑现只在详细开关下写；没有开着的通道时结束与关闭都不写行。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `d3d12_cmd_pass_open_for_binding: this build has no command backend, the rendering pass on command list <地址> is not opened, report E_FAIL (0x80004005)` | 这份构建没有命令后端，开通道按后端失败处理 | 第一次 |
| `d3d12_cmd_pass_open_for_binding: command list <地址>: cannot allocate the <字节数>-byte attachment snapshot, the rendering pass is not opened` | 快照分配失败，这一次开通道请求不成立 | 第一次 |
| `d3d12_cmd_pass_open_for_binding: command list <地址>: backend cmd_begin_rendering returned HRESULT 0x<值>` | 后端开通道失败，列表进入出错态 | 第一次 |
| `d3d12_cmd_pass_end: this build has no command backend, the rendering pass open on command list <地址> cannot be ended, report E_FAIL (0x80004005)` | 这份构建没有命令后端，结束按后端失败处理 | 第一次 |
| `d3d12_cmd_pass_end: command list <地址>: backend cmd_end_rendering returned HRESULT 0x<值>` | 后端结束失败，列表进入出错态（通道保持开着） | 第一次 |
| `d3d12_cmd_pass_end: this build has no command backend barrier, command list <地址>: the attachment writes of the ended rendering pass cannot be ordered before the next pass, report E_FAIL (0x80004005)` | 这份构建的后端表没有屏障项，通道结束后的附件写入屏障按后端失败处理（通道已结束） | 第一次 |
| `d3d12_cmd_pass_end: command list <地址>: backend cmd_barrier returned HRESULT 0x<值> for the attachment writes of the ended rendering pass (stages 0x<源>->0x<目的>, access 0x<源>->0x<目的>)` | 通道结束后的附件写入屏障失败，列表进入出错态（通道已结束） | 第一次 |
| `cmd_pass_pending_execute: this build has no command backend, the deferred clear on command list <地址> is not executed, report E_FAIL (0x80004005)` | 这份构建没有命令后端，兑现一项待清按后端失败处理 | 第一次 |
| `cmd_pass_pending_execute: command list <地址>: cannot allocate the <字节数>-byte attachment snapshot, report E_OUTOFMEMORY (0x8007000e)` | 兑现时的快照分配失败，进入出错态 | 第一次 |
| `cmd_pass_pending_execute: command list <地址>: backend cmd_begin_rendering returned HRESULT 0x<值>, the deferred clear is not executed` | 兑现开通道失败，列表进入出错态 | 第一次 |
| `d3d12_cmd_pass_defer_clear: command list <地址>: cannot allocate the <字节数>-byte pending clear table, the clear is recorded immediately` | 待清表分配失败，清除入口照旧立即清除 | 第一次 |
| `d3d12_cmd_pass_open_for_draw: command list <地址>: explicit render pass without attachments reopened on layers <旧层数> -> <新层数>` | 没有附件的显式通道因绘制要的层数不同而结束再开（[设计](design.md)的"无附件通道的层数"） | 同一对层数第一次写；之后在详细开关下写 |
| 详细开关：`d3d12_cmd_pass_open_for_binding: command list <地址>: rendering pass opened: color slots <个数>, depth stencil <0 或 1>, area <宽>x<高>, layers <层数>` | 通道开成，参数是交下去的取值 | 每次详细开关下 |
| 详细开关：`d3d12_cmd_pass_end: command list <地址>: rendering pass ended` | 通道结束 | 每次详细开关下 |
| 详细开关：`d3d12_cmd_pass_end: command list <地址>: attachment writes ordered before the next pass: stages 0x<源>->0x<目的>, access 0x<源>->0x<目的>` | 通道结束后录了附件写入屏障，掩码按[设计](design.md)的"通道结束后的附件写入屏障"；无附件的通道没有这一行 | 每次详细开关下 |
| 详细开关：`d3d12_cmd_pass_defer_clear: command list <地址>: clear of view <句柄> (resource <地址>, mip <值>, layers <起始层>+<层数>, aspects 0x<值>) deferred to the next rendering pass, <个数> pending` | 清除记为待清 | 每次详细开关下 |
| 详细开关：`d3d12_cmd_pass_defer_clear: command list <地址>: clear of view <句柄> merged into a pending clear, aspects 0x<值>` | 同一视图的清除并进表里已有的一项（面与清除值按面并） | 每次详细开关下 |
| 详细开关：`cmd_pass_pending_execute: command list <地址>: deferred clear of view <句柄> executed with a single-attachment pass: aspects 0x<值>, area <宽>x<高>, layers <层数>` | 兑现一项待清 | 每次详细开关下 |
| 详细开关：`d3d12_cmd_pass_open_for_binding: command list <地址>: deferred clear of view <句柄> merged into the pass as LOAD_OP_CLEAR (<depth stencil 或 color slot> <下标>)` | 待清并入本次开通道 | 每次详细开关下 |

进入出错态的行（`pfnSetCommandListErrorCb: command list <地址> entered the error state: HRESULT 0x<值>, closed stays false`）与每张列表只报一次的规则见[命令列表的参考](../../commands/command-lists/reference.md)的"日志行"。原因键：`no begin rendering backend`、`pass snapshot alloc failed`、`pass begin backend failed`、`no end rendering backend`、`pass end backend failed`、`no pass end barrier backend`、`pass end barrier backend failed`、`no begin rendering backend for a deferred clear`、`deferred clear snapshot alloc failed`、`deferred clear begin rendering failed`、`pending clear table alloc failed`。

## 与其它入口的关系

- 绘制一侧的开通道请求在 `d3d12_cmd_draw.c`（[绘制](../../draw/draws/design.md)）：绘制前按当前绑定开通道，开失败回假时这一次绘制跳过。
- 渲染目标绑定（[渲染目标绑定](../rt-binding/design.md)）只改绑定快照：设渲染目标不影响开着的通道，下一次开通道请求按新绑定比较。
- 整视图的清除与整子资源的丢弃记进待清表（[清除与丢弃的参考](../clears/reference.md)）：并入本次开通道或在兑现点开小通道一次清掉。
- 多重采样解析（[多重采样解析](../resolve/README.md)）不并入渲染通道：解析经公共解析录在通道之外，公共解析在解析之前结束通道并兑现待清。
