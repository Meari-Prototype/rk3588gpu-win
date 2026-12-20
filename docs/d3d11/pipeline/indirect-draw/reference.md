# 间接绘制的参考

本文件写两个间接绘制入口的接口、判定次序与日志行。设计见 [design.md](design.md)。

## DDI 入口

| 入口 | 函数表槽 | 实现 |
|---|---|---|
| `pfnDrawInstancedIndirect` | FL 11_0 设备函数表，两个入口占表序 106～107（`[SDK: um/d3d10umddi.h:2938-2939]`） | `Draw.cpp` 的 `DrawInstancedIndirect`，调公共主体 `DrawIndirectArgs`（`indexed` 为假） |
| `pfnDrawIndexedInstancedIndirect` | 同上 | `Draw.cpp` 的 `DrawIndexedInstancedIndirect`，调公共主体 `DrawIndirectArgs`（`indexed` 为真） |

两个入口都是 void，返回不了错误：全部拒绝只写日志，运行时收不到返回码。公共主体第二参 `hResource` 是放参数的缓冲句柄，第三参 `AlignedByteOffsetForArgs` 是参数结构在缓冲里的字节偏移（运行时要求 4 的倍数）。

## 参数结构

| 入口 | 参数缓冲里的结构 | 字段次序 | 大小 |
|---|---|---|---|
| 非索引 | `D3D11_DRAW_INSTANCED_INDIRECT_ARGS` | `VertexCountPerInstance`、`InstanceCount`、`StartVertexLocation`、`StartInstanceLocation` | 16 字节 |
| 索引 | `D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS` | `IndexCountPerInstance`、`InstanceCount`、`StartIndexLocation`、`BaseVertexLocation`（有符号）、`StartInstanceLocation` | 20 字节 |

`[SDK: um/d3d11.h:1149-1164]`。运行时写的排布与 gallium `pipe_draw_indirect_info` 的约定逐字段相同，参数由驱动读（见 [design.md](design.md) 的 D11-PIPE-INDIR-EMIT）。

## 判定次序与拒绝

`DrawIndirectArgs` 按下面的次序判定；命中一条即整次不画并写一行日志，不再判后面的条目。

| 次序 | 条件 | 处理 |
|---|---|---|
| 1 | 参数句柄不是缓冲资源（句柄无效、资源为空、`target` 不是 `PIPE_BUFFER`） | 不画，日志 `not a buffer resource` |
| 2 | 偏移不是 4 的倍数 | 不画，日志 `args buffer unusable` 带原因 `the byte offset is not a multiple of 4` |
| 3 | 从偏移起到缓冲尾放不下整个参数结构（非索引 16 字节、索引 20 字节） | 不画，同一日志行带原因 `the args structure does not fit between the offset and the end of the buffer` |
| 4 | 补丁状态不对（`TessDrawAllowed`，与直接绘制同一判定） | 不画，日志 `tess draw skipped`，见[细分的 DDI](../../tessellation/ddi/design.md) |
| 5 | 带索引，要建的全零索引缓冲创建失败或映射失败 | 不画，日志 `creating the zero index buffer failed` 或 `mapping the zero index buffer failed` |
| 6 | 带索引，IA 字节偏移之后那一段的拷贝缓冲创建失败 | 不画，日志 `creating the copy of the index buffer after the IA byte offset failed` |

对齐（次序 2）先于范围（次序 3）判：既不对齐又越界的偏移按对齐拒绝，日志给出最容易改的那条原因。判定逻辑在 `IndirectDrawPolicy.h` 的 `CheckArgsRange`（次序 2、3）；带索引时交哪一块索引缓冲由同一头文件的 `ChooseIndirectIndexSource` 判（见 [design.md](design.md) 的 D11-PIPE-INDIR-INDEX）。参数里的数值前端不读，顶点数或实例数为 0 的绘制同样交给驱动，由驱动按 0 处理。

直接绘制 `DrawIndexed`、`DrawIndexedInstanced` 没绑索引缓冲时的拒绝：`IndexCount` 为 0 不画、不写日志；全零索引缓冲超过 128 MiB 时不画，日志 `no index buffer bound - the zero index buffer would exceed ...`；建缓冲或映射失败时与上表次序 5 同一日志行。

## 日志行

行首是入口名（`DrawInstancedIndirect`、`DrawIndexedInstancedIndirect`，全零索引缓冲的几行也可能是 `DrawIndexed`、`DrawIndexedInstanced`）。每行都有 `#<n>` 计数，限频：前 3 次全写，之后每 1024 次一条（`d3d10umd_log_slot`）；计数器按拒绝原因各设一个，同一原因的各入口共用。

| 日志行（`<entry>` 为入口名） | 含义 |
|---|---|
| `<entry> #n: hArgs=%p is not a buffer resource - offset=%u skipped` | 判定次序 1：参数句柄不是缓冲资源 |
| `<entry> #n: args buffer unusable - offset=%u buffer=%u B, <原因>, hArgs=%p skipped` | 次序 2 或 3：偏移不对齐或放不下参数结构；`<原因>` 的两种原文见上面的判定表 |
| `<entry> #n: creating the zero index buffer failed - index count=%u, size=%u B, skipped` | 次序 5：建全零索引缓冲失败；间接绘制的 `index count` 写 0（个数在参数缓冲里） |
| `<entry> #n: mapping the zero index buffer failed - index count=%u, size=%u B, skipped` | 次序 5：映射全零索引缓冲失败 |
| `<entry> #n: creating the copy of the index buffer after the IA byte offset failed - ib=%p size=%u B offset=%u, copy size=%u B, skipped` | 次序 6：写绑着的索引缓冲、它的字节数、IA 字节偏移与要拷贝的字节数 |
| `<entry> #n: no index buffer bound - the zero index buffer would exceed the 128 MiB resource size every device supports: index count=%u start index=%u size=%llu B limit=%llu B, skipped` | 直接绘制：全零索引缓冲超过上限 |

## 开关与注册表

本模块没有注册表开关。功能等级 11_0 及以上缺省上报（见[功能等级上报](../../feature-level/reporting/README.md)）；关闭开关把等级压到 10_1 时，运行时不调这两个入口。
