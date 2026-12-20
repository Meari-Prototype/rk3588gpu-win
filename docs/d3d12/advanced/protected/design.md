# 受保护内容的设计

本文件写受保护资源会话的三项能力回答、建资源的拒绝、三维命令列表的设会话入口，以及为什么这一组回答不依赖内核与显示。

## 三项能力的回答

| 查询 | 载荷 | 回答 |
|---|---|---|
| 1057 `PROTECTED_RESOURCE_SESSION_SUPPORT` | `D3D12DDI_PROTECTED_RESOURCE_SESSION_SUPPORT_DATA_0030`（节点号） | `Support = D3D12DDI_PROTECTED_RESOURCE_SESSION_SUPPORT_NONE`（0） |
| 1072 `PROTECTED_RESOURCE_SESSION_TYPE_COUNT` | `D3D12DDI_PROTECTED_RESOURCE_SESSION_TYPE_COUNT_DATA_0074`（节点号） | `Count = 0` |
| 1073 `PROTECTED_RESOURCE_SESSION_TYPES` | `D3D12DDI_PROTECTED_RESOURCE_SESSION_TYPES_DATA_0074`（节点号、容量、数组） | 容量内一个也不写，`Count` 与指针归 0 |

回答 0 的效果：运行时不为受保护内容建会话，应用调用 `CreateProtectedResourceSession` 在运行时一侧就失败，驱动收不到会话对象；会话类型查询没有类型可用。运行时把 1057 的 0 读成"这个适配器不做受保护资源"，与传统路径相同。

节点号不是 0 时按能力查询的公共规则写原因并返回错误：本驱动只有一个节点。

## 建资源的拒绝

`pfnCreateHeapAndResource` 在入口处先看会话句柄。非空时写一行原因（对象是资源入口、字段是 `hProtectedResourceSession`、值是句柄）并回 `E_INVALIDARG`，一个分配也不建。

次序：资源对象先清零，随后判会话。原因：运行时在失败之后仍会调 `pfnDestroyHeapAndResource`，零值的对象不会被拿未初始化的字段拆掉。

空会话（`NULL`）正常建资源。D3D12 的普通路径不带会话，绝大多数资源采用这一支。

## 命令列表的入口

三维命令列表的 `pfnSetProtectedResourceSession` 按规范随时可以调用：`NULL` 表示后续不访问受保护资源 [参考: ext-src/DirectX-Specs/d3d/ProtectedResources.md:24]、[参考: ext-src/DirectX-Specs/d3d/ProtectedResources.md:435]。

- 空句柄：不写日志、不改列表状态、不录命令。
- 非空句柄：写一行原因（列表与句柄值，"this driver reports no content protection"），并把列表置入出错态，错误回调报一次 `E_NOTIMPL`。同一张列表的本次录制只报第一次；出错态之后的调用由录制入口静默忽略。
- 不在录制态时按录制入口的公共规则处理：已建与已关闭写原因、不接受，不出错态。

入口照视频命令列表的同名入口写，两者的行为一致。

## 不依赖内核与显示

受保护内容在完整的实现里要求内核驱动提供受保护内存、显示链路提供受保护输出。本模块的回答是"没有"，两侧都不需要参与：

- 1057 的 0、1072 的 0 与 1073 的空数组是常量回答，不查内核、不查显示。
- 建资源的拒绝只看句柄是否为空，不请求受保护分配。
- 设会话入口对非空句柄直接置列表错误，不下发任何命令。

因此本模块与显示子系统的受保护内容能力（另一套模块）没有依赖：显示一侧报什么，都不改变 D3D12 的回答。运行时按 D3D12 的回答决定是否使用受保护资源；回答"没有"时，应用的受保护内容路径不会被启用。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三项能力都报 0 | GPU 与显示链路都没有受保护通道 | 报会话支持但不实现保护（应用会以为资源受保护） | GPU 与显示链路的能力 |
| 建资源对非空会话回 `E_INVALIDARG` 并写原因 | 运行时通常在建会话处失败，走到驱动的会话只有空句柄；非空句柄说明上游给了不该给的对象 | 收下会话并当普通资源建（应用以为受保护，实际没有） | [参考: ext-src/DirectX-Specs/d3d/ProtectedResources.md:24] |
| 设会话入口对空句柄静默接受 | 规范允许任何时候设空会话；运行时在普通路径上会调用 | 空句柄也写日志（每次录制多一行无意义日志） | [参考: ext-src/DirectX-Specs/d3d/ProtectedResources.md:435] |
| 非空句柄置列表错误并只报一次 | 本次录制的后续命令不能安全执行；同一原因只写第一次 | 只写日志并继续录制 | [推断] |
| 不依赖内核与显示的保护能力 | 回答是常量"没有"，两侧都不参与 | 等显示模块的受保护能力再回答（本项与显示无关） | 本模块的职责 |
