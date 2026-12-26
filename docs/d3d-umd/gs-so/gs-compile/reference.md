# 几何着色器编译与直接绘制的参考

本文件写几何着色器路径的入口、能力位、日志行、建失败的原因与开关。

## 入口

| 入口 | 做什么 |
|---|---|
| `CreateGeometryShader` | 翻译字节码；驱动没有提供创建几何着色器的钩子时返回 `E_OUTOFMEMORY`。代码在 `Shader.cpp` |
| `CreateGeometryShaderWithStreamOutput` | 同上，另外收下流输出声明。代码在 `Shader.cpp` |
| `GsSetShader` | 绑定时只记 CSO；驱动没有几何着色器阶段时忽略。代码在 `Shader.cpp` |
| `panfrost_create_gs_state` | 拆分、编译四段程序，判定失败。 |
| `panfrost_gs_draw_vbo` | 有几何着色器的绘制的入口。代码在 `pan_cmdstream_gs.c` |
| `pan_sidefx_route` | 纯函数：顶点阶段走硬件还是绑内部直通几何着色器。代码在 `pan_sidefx.h`，`panfrost_draw_vbo` 每次绘制调用 |
| `panfrost_gs_passthrough_state` | 取（第一次用到时建）按（顶点着色器、分解后的图元）缓存的那份直通几何着色器。代码在 `pan_gs.c` |
| `panfrost_gs_passthrough_draw` | 绑直通几何着色器、走 `panfrost_gs_draw_vbo`（`pan_cmdstream_gs.c`）、解绑并恢复几何阶段的脏位。代码在 `pan_cmdstream.c` |

## 能力位

`RK_GS` 打开时，`panfrost_init_shader_caps`（`pan_screen.c`）为几何着色器阶段填与顶点着色器相同的能力位，并追加下面三项：

| 能力 | 值 |
|---|---|
| 单次调用最多输出顶点 | 1024 |
| 单次调用最多输出标量分量 | 1024 |
| 顶点流数 | 1，只有流 0 |

`RK_GS` 为 `0` 时该阶段被跳过，几何着色器的着色器能力位全部保持 0。

## 日志行

| 日志（原文） | 输出方 | 含义 |
|---|---|---|
| `geometry shader created #N: stage=geometry hash=H dwords=D stream_outputs=S` | D3D 用户态驱动 | 几何着色器创建成功；`stage=geometry-so` 是写流输出的那一次 |
| `shader create failed #N: hShader=P stage=geometry hash=H dwords=D reason=… -> SetError(E_OUTOFMEMORY)` | D3D 用户态驱动 | 创建失败，返回 `E_OUTOFMEMORY` |
| `panfrost: geometry shader #N compiled: in -> out, max V vertices, poly shape S, I indices/prim, W count words[, prefix sum][, stream output]; main …; count …; pre-GS …; rast VS …` | panfrost | 四段程序都编译完成，给出各段的寄存器与指令数 |
| `panfrost: stream output object #N built from domain shader bytecode: U outputs, buffer 0 stride D dwords; the internal passthrough geometry shader is compiled by the first patch draw (object #K)` | panfrost | 域着色器字节码建的流输出对象已建，四段程序留给第一次补丁绘制 |
| `panfrost: internal passthrough geometry shader #N compiled: in -> out, V vertices, poly shape S, I indices/prim, W count words[, prefix sum][, stream output]` | panfrost | 按细分输出的图元编出的内部直通几何着色器 |
| `panfrost: stream output #N: SO decl on ds_5_0 bytecode (E entries, U outputs, stride B B) -> internal passthrough geometry shader over the domain shader output` | D3D 用户态驱动 | 同一个对象的 D3D 一侧记录 |
| `panfrost: geometry shader #N NOT created (failure K): <原因>` | panfrost | 创建失败，原因见下一节 |
| `panfrost: vertex shader #N: software variant for a following <hull shader|geometry shader> compiled: R regs I instrs, O outputs to the vertex output buffer` | panfrost | 顶点着色器的软件变体编译完成；下一阶段的两种取值分别是外壳（键 `sw_before_tcs`）与几何着色器（`sw_before_gs`）。另有 `empty (VS has no outputs)` 与 `NOT compiled` 两种写法 |
| `panfrost: vertex shader: no software variant for a following <MESA_SHADER_* 名> (stage N); only hull and geometry shaders use one (not compiled)` | panfrost | 下一阶段不是外壳也不是几何着色器，不编这一份；阶段名与取值原样写出 |
| `panfrost: draw with a geometry shader skipped (<原因>; mode M, V vertices x I instances; #K of this kind)` | panfrost | 这次绘制整次跳过，原因见 [README.md](README.md) 的形态表 |
| `panfrost: GS draw #N (geometry shader #G, shape): mode, V vertices from S -> P primitives x I instances …; K compute dispatches + 1 draw: …` | panfrost | 派发了哪几级、各级网格、各缓冲地址 |
| `panfrost: geometry shader with stream output: the rast VS writes K global stores; the pre-GS advances the stream output offsets on the GPU (#N)` | panfrost | 写流输出的 rast 里有多少处全局写 |
| `panfrost: geometry shader #N has a count shader but no stream output; the count shader and the prefix sum are not dispatched (nothing reads the counts; logged once)` | panfrost | 输出数量可变但不写流输出，count 与前缀和不派发 |
| `panfrost: DrawAuto with a geometry shader: V vertices (stream output target filled to byte B, vertex buffer 0 offset O, stride S)` | panfrost | 有几何着色器的 `DrawAuto` 得出的顶点数 |
| `panfrost: draw with a vertex shader that writes external memory routed through the internal passthrough geometry shader (geometry shader #G, mode M decomposed to D, V vertices x I instances; #K of this kind)` | panfrost | 选路命中：这次绘制绑了内部直通几何着色器，顶点阶段由几何链第一步的软件变体执行 |

限频：建成日志前 16 个、之后每 64 个一行；失败日志前 16 次、之后每 64 次；跳过日志每个原因前 4 次、之后每 1024 次；`GS draw` 前 16 次、之后每 256 次；选路命中的行前 4 次、之后每 1024 次。写流输出的绘制按自己的计数限次，前 16 次、之后每 64 次。代码在 `pan_gs.c` 的 `panfrost_gs_log_draw`、`panfrost_gs_passthrough_state` 与 `pan_gs_skip`。

## 创建失败的原因

| 原因串（原文） | 条件 |
|---|---|
| `intrinsic <名字> left after lowering` | 拆分后还剩驱动无法识别的内部指令，包括 `*_poly`、`emit_vertex`、`load_per_vertex_input` 等 |
| `a program compiled to an empty binary` | 某一段编译结果是空二进制，或动态拓扑缺主 GS |
| `the stream output declaration has no entry` | 域着色器字节码建的流输出对象一条声明也没有。防御分支：前端先把 `RegisterIndex` 为 `0xffffffff` 的空洞条目摘掉，而带流输出的程序必须 `output_count > 0`（`nir_validate.c` 的断言），正常来路到不了这里 |
| `the domain shader writes an output the internal passthrough geometry shader cannot carry` | 旧实现回这一行；现行生成器把来源写过的输出（含 `SV_PrimitiveID`、`SV_RenderTargetArrayIndex`、`SV_ViewportArrayIndex`）逐顶点全搬，这一行不会出现 |
| `the domain shader writes SV_RenderTargetArrayIndex or SV_ViewportArrayIndex and has no free generic varying slot to carry it` | 域写满 32 个通用槽且要补搬两个整层选择：直通程序无法创建，整笔不画（带这两个系统值的输出签名最多 32 条，实际到不了这里） |
| `the tessellation output primitive <名字> is not points, lines or triangles, the internal passthrough geometry shader cannot take it` | 补丁绘制时细分输出的图元不是点、线、三角形（细分器不产出别的，这一条是防御） |

## 开关

三个开关都按环境变量读取（`os_get_option`）。

| 开关 | 取值 | 缺省 | 生效时机 | 说明 |
|---|---|---|---|---|
| `RK_GS` | `0` 关闭，其余打开 | 打开，限 Mali v10 及以上 | `panfrost_create_screen` 读取一次，在填能力位之前 | 决定是否注册几何着色器的三个钩子与能力位 |
| `RK_GS_DEBUG` | 数值位掩码：位 1 不派发 pre-GS；位 2 rast 用 CPU 计算出的数量直接绘制；位 4 每次绘制输出一行 `GS draw` | 0 | `panfrost_create_screen` 读取一次，只在几何着色器打开时读取 | 排障用 |

- 当 `RK_GS` 为 `0` 时，D3D 用户态驱动获得的创建几何着色器钩子是空的，真实几何着色器返回 `E_OUTOFMEMORY`；只写流输出的声明仍然正常生效。代码在 `Shader.cpp` 的 `CreateGeometryShader` 与 `CreateGeometryShaderWithStreamOutput`。
