# 动态状态的参考

上级：[动态状态](README.md)。判定与理由见 [design.md](design.md)。本文件写命令列表一侧的动态状态；PanVK 一侧的入口与核对见 [design.md](design.md) 的"PanVK 一侧"与[内部接口的参考](../../backend/internal-api/reference.md)。

## 命令列表一侧的四个入口

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`，声明与状态在同目录 `d3d12_cmd_draw.h`。四个入口都是命令列表表的项，只存状态不写命令缓冲；先导 `d3d12_cmd_list_bind_target` 在 `d3d12_cmd_list_state.c`（[命令列表的参考](../../commands/command-lists/reference.md)）。已建与已关闭的列表被拒并写一行原因；出错态按转换表"忽略"接受、不写行。

| 入口（下标） | 入参 | 存进状态的内容 |
|---|---|---|
| `pfnRsSetViewports`（25） | `UINT Count`、`const D3D12DDI_VIEWPORT *` | 换算后的视口（Y 翻转、宽度不大于 0 写 1×0、深度范围钳到 [0, 1]）与个数；个数大于上限写原因、只存第一个；个数 0 记未设；脏位视口 |
| `pfnRsSetScissorRects`（26） | `UINT Count`、`const D3D12DDI_RECT *` | 折算后的裁剪框（非负的偏移与宽高：负的左上角钳到 0 并缩短宽高，倒置折 0）与个数；个数与空数组的规则与视口同一；脏位裁剪框 |
| `pfnOmSetBlendFactor`（27） | `const FLOAT[4]` | 四个浮点照存；指针为空写原因、已存的值不动；脏位混合系数 |
| `pfnOmSetStencilRef`（28） | `UINT` | 参考值照存（无值核对），写进正反两面同值；脏位模板参考值 |

## 状态与个数上限

状态是 `struct d3d12_cmd_draw_state`（与输入装配同一份，命令列表内嵌，按需堆分配；复位清内容写缺省不释放，销毁释放）。动态状态的部分：

| 字段 | 取值 |
|---|---|
| 视口与裁剪框的脏位等七位 | `dirty` 里的 `D3D12_CMD_DRAW_DIRTY_VIEWPORTS`（0x8）、`D3D12_CMD_DRAW_DIRTY_SCISSORS`（0x10）、`D3D12_CMD_DRAW_DIRTY_BLEND_CONSTANTS`（0x20）、`D3D12_CMD_DRAW_DIRTY_STENCIL_REFERENCE`（0x40）；输入装配的三位（0x1～0x4）见[绘制与输入装配的参考](../draws/reference.md) |
| `viewport[]`、`viewport_count` | 换算后的视口（`struct d3d12_draw_viewport`：x、y、宽、高、深度下限与上限）与个数；数组按 `D3D12_CMD_DRAW_MAX_VIEWPORTS`（16）定长，个数为 0 是未设 |
| `scissor[]`、`scissor_count` | 折算后的裁剪框（`struct d3d12_draw_scissor`：x、y、宽、高）与个数，规则与视口同一 |
| `scissor_area_width`、`scissor_area_height` | 最近一次交给后端的裁剪框所钳的渲染区域；与本次绘制的渲染区域不同时按裁剪框有脏处理 |
| `blend_constants[4]` | 混合系数照存；复位写 1、1、1、1（SDK 头 `d3d12.h` 的 `D3D12_DEFAULT_BLEND_FACTOR_*`） |
| `stencil_ref_front`、`stencil_ref_back` | 正反两面的模板参考值；复位都写 0 |

视口与裁剪框的个数上限是常量 `D3D12_CMD_DRAW_MAX_VIEWPORTS`（16）。有效上限由图形能力计算：多视口未启用时为 1，启用时为设备回答的 `maxViewports` 与 16 中较小者；状态第一次用到上限时向后端取一次图形能力并缓存，取不到按 1 并写一次原因。个数大于有效上限写一行原因（入口、个数、上限、实际存数），仅存前上限个；多视口未启用而个数大于 1 时另写一行含 `multiViewport` 的原因。上限的计算与原因行的原文见[多视口与裁剪距离的参考](../../gs-tess-so/viewports-clip/reference.md)。

## 刷新入口

`d3d12_cmd_draw_flush_dynamic`（实现在 `d3d12_cmd_draw.c`）：按脏位把动态状态经后端表"绘制"一节设进当前命令缓冲，绘制一侧在录制绘制之前调。

| 参数 | 说明 |
|---|---|
| `state` | 状态的读写指针（`d3d12_cmd_list_draw_state_rw` 交出的）；空指针按全脏与缺省对待（混合系数交 1、1、1、1、模板参考值两面各交 0、深度偏移取调用方交的管线状态三值或全 0，视口与裁剪框没有可设的） |
| `hCommandList` | 后端失败回报用的列表句柄 |
| `dev`、`cmdbuf` | 设备对象与当前命令缓冲（绘制一侧经录制态的解析取得） |

行为：视口、裁剪框、混合系数、模板参考值与深度偏移各至多一次后端调用（次序固定，见 [design.md](design.md) 的"缺省与刷新"），发送成功清该类脏位；视口个数为 0 时交一个 1×1 的占位视口与一个空裁剪框。裁剪框交视口个数个，每个钳到对应视口与渲染区域（`area_width` × `area_height`，后两个参数）之内。全部成功回真；后端失败写一行原因、命令列表进入出错态并报一次（`d3d12_cmd_list_backend_failed`）、保持该类脏位并回假，调用方不再往下走。

## 日志行

每一类失败有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。存参数成功与刷新只在详细开关下写一行。

| 日志行（片段） | 含义 |
|---|---|
| `pfnRsSetViewports: … pViewports is NULL but Count=<值>, the call is ignored` | 视口数组为空（裁剪框同形，`pRects is NULL`） |
| `pfnRsSetViewports: … Count=<值> exceeds the limit <上限>, only the first <上限> are stored` | 视口个数大于有效上限，仅存前上限个（裁剪框同形） |
| `pfnRsSetViewports: … multiViewport is not enabled in the internal device's gfx caps (maxViewports=<值>), the viewport and scissor limit is 1` | 多视口未启用，有效上限为 1（裁剪框同形） |
| `pfnOmSetBlendFactor: … pBlendFactor is NULL, the call is ignored` | 混合系数指针为空 |
| `…: the <字节数>-byte draw state could not be allocated, the call is ignored` | 状态分配失败，这一次调用不改状态（与输入装配的入口共用同一份状态与同一行，计数按入口各记） |
| `d3d12_cmd_draw_flush_dynamic: … backend cmd_set_viewports returned HRESULT 0x<码>` | 刷新的后端失败（`cmd_set_scissors`、`cmd_set_blend_constants`、`cmd_set_stencil_reference` 与 `cmd_set_depth_bias` 同形） |
| `d3d12_cmd_draw_flush_dynamic: … the dynamic state of command list <列表> cannot be set, report E_FAIL (0x80004005)` | 命令后端缺席（构建或设备状态没有后端表），按 E_FAIL 进出错态 |

状态门与出错态的行（`… is closed, the call is rejected`、`… was not created (magic 0x<值>)`）见[命令列表的参考](../../commands/command-lists/reference.md)的"日志行"。

## 与其它入口的关系

- 设管线状态（下标 29）把全部脏位一起置上（[绘制与输入装配的设计](../draws/design.md)的"置脏与生命周期"）；视口、裁剪框、混合系数与模板参考值的取值不随管线状态变，置脏保证复位与换命令缓冲之后的重刷。深度偏移的取值随管线状态变（列表没设过时取管线状态的三值），换管线状态时另清掉"设过"，见[其它 12_x 选项的参考](../../cmd-12x/options-12x/reference.md)。
- 刷新由绘制一侧在录制绘制之前调（接线随绘制模块）：输入装配与拓扑的刷新、两类绘制的拒绝见[绘制与输入装配的参考](../draws/reference.md)的"与其它入口的关系"。
- 视口与裁剪框的换算规则在[绘制与输入装配的规则头](../draws/reference.md)，逐值核对随 `D12-DRAW-DRAW (rules)` 用例运行。
- 只读 DSV 下的深度与模板写入（`cmd_set_depth_stencil_write`）由绘制路径按管线状态与 DSV 只读标志另设，不在本模块的刷新之内（见 [design.md](design.md) 的"PanVK 一侧"）。
