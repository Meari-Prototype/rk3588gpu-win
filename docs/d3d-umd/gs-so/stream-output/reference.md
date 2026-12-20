# 流输出的参考

本文件写流输出路径的入口、声明被拒的条件、日志行与开关。

## 入口

| 入口 | 做什么 |
|---|---|
| `CreateGeometryShaderWithStreamOutput` | 翻译声明；字节码为空或是顶点着色器字节码时只留声明（`so_only`），来源在绘制前定。代码在 `Shader.cpp` |
| `ShaderResolveStreamOutVs` | 绘制前按绑着的阶段定声明挂到哪一级：没有域着色器时用顶点着色器建"顶点着色器加流输出"变体，绑着域着色器时用域建"域 + 流输出"状态绑进几何槽，两种都由 `CreateStreamOutVariant` 建。代码在 `Shader.cpp` |
| `GsSetShader` | 只写流输出的几何着色器记在设备对象上，并解绑 gallium 的几何着色器阶段。代码在 `Shader.cpp` |
| `SoSetTargets` | 按资源建目标、清目标、把偏移交给驱动。代码在 `Shader.cpp` |
| `DrawAuto` | 只用 0 号槽的目标；把顶点数交给驱动计算。代码在 `Draw.cpp` 与 `InputAssembly.cpp` |
| `CreateVertexShader` | 清空该着色器缓存的"顶点着色器加流输出"变体。代码在 `Shader.cpp` |
| `panfrost_set_stream_output_targets` | 绑定流输出目标，写显式偏移。代码在 `pan_context.c` |
| `pan_draw_gs_route` | 顶点着色器带声明且绑着目标时选内部直通几何着色器，绘制经几何链写缓冲。代码在 `pan_sidefx.h`，调用方是 `pan_cmdstream.c` 的 `panfrost_draw_vbo` |

## 声明被拒的条件

驱动不接受声明时，创建"顶点着色器加流输出"变体失败，D3D 用户态驱动输出一行 `NOT created`，绘制改绑普通顶点着色器、不写流输出。以域为来源建状态失败时几何槽留空，补丁绘制没有写入口，按功能规范 14.6 节照常画、不写流输出。检查在 `pan_gs.h` 的 `panfrost_xfb_from_decl`；前端先由 `CreateStreamOutVariant` 按来源阶段的输出映射表逐条换（原因串见下表末一行）。

| 原因串（原文） | 条件 |
|---|---|
| `register is not an output of the shader` | 声明的寄存器号不是着色器的输出 |
| `the output is not a 32-bit scalar or vector` | 输出不是 32 位的标量或向量 |
| `malformed declaration` | 缓冲槽或流号越界、分量数为 0、起止分量超过 4 |
| `the declared components are outside the output` | 声明的分量不在输出变量占的分量里 |
| `element offset beyond 1 KiB` | 元素偏移加分量数超过 256 dword |
| `element extends past the buffer stride` | 元素超出缓冲步长 |
| `a buffer is fed by two streams` | 同一个缓冲由两条流写 |
| `the same output component is streamed twice in one stream` | 同一条流里同一输出的同一分量写了两次 |
| `buffer stride is 0 or above the limit` | 写到的缓冲步长为 0，或超过 512 dword（2048 字节） |
| `declaration entry N reads D3D output register R, which the domain shader does not write`（顶点来源时末尾是 `the vertex shader does not write`） | 建变体时，声明的第 N 条要读 D3D 输出寄存器 R，而来源着色器没有写它；这一行由 D3D 用户态驱动的 `CreateStreamOutVariant` 写，不在 `panfrost_nir_xfb_from_stream_output`。N 是声明条目号（`0xffffffff` 的条目不占号，从 0 起），R 是那一条目的 D3D 输出寄存器号 |

## 日志行

| 日志（原文） | 输出方 | 含义 |
|---|---|---|
| `stream output #N: GS-less SO decl M (shader code: none, E entries, O outputs, stride S B, rasterized stream 0xR) -> attached at draw time to the bound domain shader, else to the bound VS` | D3D 用户态驱动 | 只写流输出的声明已收下。`shader code` 为 `none`（空字节码）、`vs bytecode` 或 `ds bytecode`；绘制时绑着域着色器以域为来源，否则以顶点着色器为来源 |
| `stream output #N: DS+SO variant for SO decl M: created (O outputs, buffer strides a/b/c/d dwords, rasterized stream 0xR)` | D3D 用户态驱动 | 以域为来源的状态建好了，绑进几何槽。`NOT created` 时后面跟 `reason:`：声明条目号与 D3D 输出寄存器号（上一节的表末一行），或驱动拒了声明 |
| `stream output #N: VS+SO variant for SO decl M: created (O outputs, buffer strides a/b/c/d dwords, rasterized stream 0xR)` | D3D 用户态驱动 | "顶点着色器加流输出"创建成功；`NOT created` 时后面跟原因 |
| `panfrost: stream output declaration rejected (O outputs, stride limit 512 dwords): <原因> (entry E, <字段> V) (#N)` | panfrost | 建状态时拒了声明：E 是出问题的条目号（步长一类是缓冲槽号），字段与取值见上一节 |
| `panfrost: DrawAuto skipped: batch #B has no room for the 16-byte draw command` | panfrost | 批内存池分不出 `DrawAuto` 的间接绘制命令，这一笔不画 |
| `panfrost: indirect draw (mode M, DrawAuto, ...) read on the CPU: the DrawAuto stream output target ends beyond 2^31 bytes (#N of this kind)` | panfrost | 目标末尾越过 2^31 字节，命令流算不了，这一笔读回一次偏移按直接绘制画 |
| `panfrost: indirect draw (mode M, argument buffer ...) read on the CPU: the vertex shader stream output is written by the XFB program, which is launched with a CPU vertex count (RK_GS=0) (#N of this kind)` | panfrost | 几何着色器模拟关着时带流输出的间接绘制回退成直接绘制 |

几何链写流输出时的日志（每笔的槽位图、截断）见[几何着色器加流输出](../gs-with-so/design.md)。限次：声明被拒前 8 次、之后每 64 次一条；回退前 4 次、之后每 1024 次一条。

## 开关

- 没有只影响流输出的开关。`RK_GS=0` 关闭几何链，顶点着色器的流输出改由上游的硬件 XFB 程序写（偏移在 CPU 上）。
