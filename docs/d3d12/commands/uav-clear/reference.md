# 缓冲 UAV 清除的参考

上级：[缓冲 UAV 清除](README.md)。判定与命令一侧的处理规则见 [design.md](design.md)；视图参数与两种句柄的换算见[描述符堆的参考](../../binding/descriptor-heaps/reference.md)；内部计算着色器的入口见[派发的参考](../dispatch/reference.md)。

## 命令列表表的两个表项

实现都在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_clear.c`，声明在同目录 `d3d12_cmd_clear.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 5 与 6（`d3d12_ddi_members.h`）。两个入口同用 _0003 版原型，都没有返回值。

| 表项 | 原型 | 入参 |
|---|---|---|
| `pfnClearUnorderedAccessViewUint`（下标 5） | `PFND3D12DDI_CLEAR_UNORDERED_ACCESS_VIEW_UINT_0003` | 列表、GPU 句柄、CPU 句柄、资源、四个 `UINT`、矩形个数、矩形数组 |
| `pfnClearUnorderedAccessViewFloat`（下标 6） | `PFND3D12DDI_CLEAR_UNORDERED_ACCESS_VIEW_FLOAT_0003` | 同上，四个值换成 `FLOAT` |

原型的参数次序与 D3D12 API 相同，`D3D12DDI_RECT` 就是 Win32 的 `RECT`（四个 `LONG`）[SDK: um/d3d12umddi.h:2005-2021、:806]。

- GPU 句柄不用：它指当前着色器可见堆里的描述符，本驱动按 CPU 句柄取回 16 字节视图参数（`d3d12_descriptor_view_from_cpu_handle`，见[描述符堆的参考](../../binding/descriptor-heaps/reference.md)）。声明里以 `(void)` 显式忽略，日志行不写它。
- 参数不合法写一行原因、忽略这一次调用，不进入出错态；后端缺失与后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（公共入口在 `d3d12_cmd_list_state.c`，见[命令列表的参考](../command-lists/reference.md)）。
- 矩形个数为 0 表示清整个视图；个数非 0 而数组为空时写原因、不清。
- 浮点清除只收类型化视图，四个值经 `util_format_pack_rgba` 按 pipe 格式换算；原始与结构化视图、纯整数格式写原因拒绝。

## 命令一侧用到的接口

| 接口 | 位置 | 说明 |
|---|---|---|
| `d3d12_uav_clear_rects_check`、`d3d12_uav_clear_element_uint`、`d3d12_uav_clear_element_float`、`d3d12_uav_clear_view_plan`、`d3d12_uav_clear_rect_plan` | `d3d12_uav_clear_rules.h` | 判定规则（纯函数）：矩形数组、元素图案、整个视图与一个矩形的录制计划（两个计划函数收视图起点在资源里的字节偏移） |
| `d3d12_descriptor_view_from_cpu_handle` | `d3d12_descriptor_heap.c` | 由 CPU 句柄取堆、下标与视图参数；任一步不成立返回空 |
| `d3d12_resource_is_created`、`d3d12_resource_desc`、`d3d12_resource_address`、`d3d12_resource_backend_buffer` | `d3d12_resource.c` | 资源的建成标记、描述（`ResourceType`、`Width`）、GPU 地址与后端缓冲 |
| `cmd_fill_buffer` | 设备后端表的 cmd 子表（`d3d12_cmd_backend.h`） | 用 32 位图案填一段缓冲；PanVK 一侧经 `vk_meta` |
| `d3d12_internal_shader_groups`、`d3d12_internal_shader_dispatch_clear` | `d3d12_internal_shader.h` | 按字数算工作组数、派发 `clear_buffer` |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| CPU 句柄不可用 | `<入口名>: command list <地址>: ViewCPUHandle.ptr=<句柄> is not a descriptor in a CBV_SRV_UAV heap, the clear is skipped` |
| 视图参数全零（类别 `NONE`） | `<入口名>: ... descriptor index <下标>: the view parameters are empty (an unwritten or empty descriptor), the clear is skipped` |
| 规则头的拒绝 | `<入口名>: ... descriptor index <下标>: <原因串> (HRESULT 0x<值>), the clear is skipped`；原因串由规则头给出，写出类别、格式、元素字节数、矩形分量等 |
| 资源 | `<入口名>: ... the resource handle is NULL / resource <地址> is not a created buffer / ResourceType=<值> is not BUFFER / resource <地址> has no backend buffer, the clear is skipped` |
| 资源与视图不符 | `<入口名>: ... the view element window (first element=<值>, element count=<值>, element bytes=<值>) needs <字节数> bytes but resource <地址> has Width=<值>, the resource is not the one the view was created from, the clear is skipped` |
| 填充成功（详细开关） | `<入口名>: command list <地址>: descriptor index <下标>: buffer <缓冲> filled from offset=<偏移> size=<长度> value=0x<图案>` |
| 内部着色器成功（详细开关） | `<入口名>: ... buffer <缓冲> internal shader clear from offset=<偏移> size=<长度> words=<字数>` |
| 后端缺失或失败 | `<入口名>: ... this build has no fill backend / backend cmd_fill_buffer returned HRESULT 0x<值> (buffer <地址>, offset=<值>, size=<值>, value=0x<值>), the clear is not recorded`；内部着色器一侧的原因行见[派发的参考](../dispatch/reference.md) |
| 字数超出一次派发、地址加偏移溢出 | `<入口名>: ... <字数> words cannot be covered by one internal shader dispatch / buffer address 0x<地址> plus offset <值> overflows, the clear is skipped` |

同一原因只写第一次，之后只计数。规则头的每一类拒绝有一个类别（`enum d3d12_uav_clear_reason`），`d3d12_cmd_clear.c` 的 `d3d12_cmd_clear_keys` 按类别给一个键，键在汇总行里写作 `d3d12_cmd_clear_reject:<键>`，例如 `uav clear float integer format`、`uav clear rect negative`、`uav clear plan overflow`。

## 电脑上的检查

单测两个：`D12-CMD-UCLR (rules)`（`src/panfrost/d3d12/tests/d3d12_uav_clear_rules_test.c`，只测纯函数）与 `D12-CMD-UCLR (command)`（`tests/d3d12_cmd_clear_test.c`，经填表入口调两个表项，设备、缓冲、描述符堆与命令池用假后端与假运行时建出）。覆盖的用例见 [testing.md](testing.md)。
