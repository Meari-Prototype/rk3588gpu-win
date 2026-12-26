# 几何着色器模拟的排障

本文件写几何路径的日志行怎么读、丢弃发生在哪一步、以及每种原因的查法。设计与派发次序见[设计](design.md)，字段与开关见[参考](reference.md)。

- 文档号：`VK-GTS-GEOM`。

## 1. 日志在哪儿、写几次

几何路径的日志都走 `mesa_logw` 或 `mesa_loge`，写到驱动进程的标准错误输出。丢弃类日志按原因限次：每种原因前 4 次每次写一行，之后每 1024 次写一行。行末的 `#N of this kind` 是这种原因从进程启动起的第几次，因此看到 `#5` 之后下一条是 `#1024`。计数器是进程级静态变量，销毁设备不清零。

丢弃只丢这一次绘制：命令缓冲继续录制，后面的绘制正常执行，不 `abort`、不 `assert`。看到丢弃时先确认现象：这次绘制没有输出，没有页错误，也没有超时恢复。

## 2. 绘制被丢弃的日志

直接绘制的 32 位溢出用同一个前缀，原因与字段不同：

```
panvk: geometry draw on command buffer <地址> skipped: <原因> (vertices <顶点数>, instances <实例数>, value <超限的 64 位值>; #N of this kind)
```

`<地址>` 是命令缓冲对象的地址。`vertices` 是这次绘制的顶点数或索引数，`instances` 是实例数，`value` 是按 64 位计算出的那个超限值。原因字符串、含义与查法：

| 原因字符串 | 含义 | 查法 |
|---|---|---|
| `vertex count does not fit the 32-bit primitive formula` | 顶点数超过 `u_decomposed_prims_for_vertices` 的 32 位参数范围（`> INT32_MAX`） | 看 `value` 与应用的顶点数是否异常 |
| `input primitive count exceeds 32 bits` | 每实例输入图元数 × 实例数超过 32 位 | 看 `value`，再按拓扑算每实例图元数 |
| `count buffer size exceeds 32 bits` | count 缓冲的字节数（`input_primitives × count_words × 4`）超过 32 位 | 看几何着色器的 `count_words` 与图元数 |
| `rasterization index count exceeds 32 bits` | rast 的索引数（`max_indices × 图元数 × 实例数`，按形状）超过 32 位 | 看输出图元数与最大输出顶点数 |
| `rasterization instance count exceeds 32 bits` | rast 的实例数超过 32 位 | 同上，实例化绘制时先看实例数 |
| `output index buffer size exceeds 32 bits` | 动态形状的输出索引缓冲（索引数 × 4）超过 32 位 | 看动态形状的最大索引数 |
| `static index buffer size exceeds 32 bits` | 静态索引形状的静态索引缓冲（最大索引数 × 4）超过 32 位 | 看静态形状的最大索引数 |
| `vertex output buffer size exceeds 32 bits` | 顶点输出缓冲（顶点数 × 实例数 × 输出个数 × 16）超过 32 位 | 看顶点数、实例数与 VS 输出个数 |

这 8 种都在 `panvk_gs_fill_direct_params` 里判定，由 `direct_params_skip` 写日志。它们只出现在数量在 CPU 上的绘制：直接绘制与带图元重启的直接绘制。间接绘制的数量在 GPU 上，不经过这里。

另外 4 种用 `gs_skip`，字段随原因不同：

| 原因字符串 | 字段 | 含义 | 查法 |
|---|---|---|---|
| `no command buffer memory for the poly heap descriptor` | `poly heap <字节数>`、`init result <负错误码>` | 这条命令缓冲自己的堆描述符单元从命令缓冲内存分不出来；堆本体每条 GPU 队列一块、建队列时已分配，不在此刻创建 | `init result` 是 Vulkan 错误码（这里是命令缓冲内存分不出来）；看同一个命令缓冲里前面的分配与显存占用 |
| `the worst-case poly heap usage exceeds the heap` | `poly heap 67108864 bytes`、`worst case <字节数>`、`vertex count`、`instances` | CPU 按展开后的索引数计算出的用量上界超过 64 MiB | 看顶点数与实例数；减少实例数或每实例图元数 |
| `main geometry shader has no binary for a dynamic shape` | `geometry shader <地址>`、`shape <0～3>`、`vertex count`、`instances` | 动态形状的主 GS 编出空二进制 | 不是应用的问题，是内部程序缺失；记下 GPU 型号、拓扑与应用 GS 的最大输出顶点数 |

`shape` 的取值：0 动态索引、1 静态索引、2 静态按图元、3 静态按实例（`src/poly/geometry.h` 的 `poly_gs_shape`）。这 4 种由 `gs_skip` 写日志；补丁一种在 `gs_prepare_gpu_params` 的开头判；命令缓冲的堆描述符单元在派发链开头分出并清零（堆本体建队列时已分配），动态形状的主 GS 检查在派发主 GS 之前。

软件顶点着色器按实例分次派发（实例数超过 65535，见[设计](design.md)“VK-GTS-GEOM-SWVS 软件顶点着色器”一节）时，后面某一次的推常量打包失败也丢弃这次绘制，由 `sw_vs_chunk_skip` 写日志。细分链与几何链共用这一行：

```
panvk: draw on command buffer <地址> skipped: push uniforms for software vertex shader dispatch <第几次> of <次数> could not be packed (instances [<起>, <止>) of <实例数>, vertices <顶点数>, result <负错误码>; #N of this kind)
```

`result` 是 Vulkan 错误码，通常是命令缓冲内存分不出来：先看同一个命令缓冲里前面的分配与显存占用。前面几次已经派发的软件顶点着色器仍然执行，这次绘制不发后续各段与 rast。

## 3. 内部直通几何着色器编不出来

没有应用几何着色器、但要做流输出或输入是邻接时，驱动生成内部直通几何着色器。生成失败时这次绘制丢弃，日志是：

```
panvk: draw on command buffer <地址> skipped: the internal passthrough geometry shader could not be created (input primitive <数>, patch control points <数> (1 to 32 for a patch list), input stage outputs <数>, transform feedback outputs <数>, clip distances <数>, cull distances <数>; #N of this kind)
```

- `input primitive` 是分解后的 `mesa_prim` 编号，不是 `VkPrimitiveTopology`；看驱动里 `mesa_prim` 的枚举次序。补丁（D3D12 的补丁直送流输出）是 `MESA_PRIM_PATCHES`。
- `patch control points` 是补丁列表的每补丁控制点数（动态状态），其余图元为 0；补丁列表的这一项不在 1～32 之内时编不出。
- `input stage outputs` 是源阶段（顶点或域着色器）输出位图里置位的个数。
- `transform feedback outputs` 是流输出项数，0 表示这次是邻接而不是流输出。
- 两种距离个数来自应用的 VS 声明。

查法：确认是内部程序的问题而不是应用着色器的问题。同一台设备上所有同键的绘制都会失败；键由输入图元（补丁另加控制点数）、VS 输出位、裁剪与剔除距离个数、流输出信息决定，改其中任何一项会重新编译。

另一条 `mesa_loge` 是应用几何着色器本身拆段失败：

```
panvk: geometry shader '<名字>': panvk_nir_lower_gs (poly_nir_lower_gs) failed
```

它发生在建着色器时，着色器创建返回 `VK_ERROR_UNKNOWN`，不属于"丢弃这次绘制"。没有名字时写 `unnamed`。

## 4. GPU 侧的 heap 溢出

heap 用完时绘制不是由驱动丢弃的，而是由 GPU 内核丢弃。`panlib_gs_setup_indirect` 与 `panlib_gs_unroll_restart` 把这次绘制的网格、数量与地址全部清零。它们在 `struct poly_heap` 的 `bottom` 置最高位（`0x80000000`），不中止 GPU 作业。这条路径不写日志。CPU 在录制时读不到 GPU 写的 `bottom`。

现象与查法：

- 这次绘制没有输出，没有页错误，没有超时恢复，后面的绘制正常。
- 带计数的间接绘制里，只有用量超出的那一次绘制消失，其余正常。
- 怀疑它时看 `bottom` 的最高位。`bottom` 在这条命令缓冲自己的堆描述符单元里（命令缓冲内存里的一个 `struct poly_heap`），值是 `0x80000000 | 已用字节数`；单元的 `base` 由命令流在执行期从子队列上下文补写成执行队列堆的起点。整块 heap 是 64 MiB，每条 GPU 队列一块。
- 清零时机决定读的时机。间接绘制与图元重启每次绘制前清零，带计数的间接绘制循环里每次都清。其它绘制每个命令缓冲第一次用到时清零。要在一次绘制之后立刻读。
- 减少用量：带流输出与动态形状的绘制输出索引最多；先看实例数、每实例图元数与几何着色器的最大输出顶点数。

CPU 能预先计算出的只有带图元重启的直接绘制：`gs_heap_bound_ok` 按展开后的索引数算上界（线框画三角形带时另加每个图元一个字节的对调标志区），超过 64 MiB 就丢弃并写第 2 节的 `worst-case` 日志。间接绘制的上界算不出，只能在 GPU 上失败。

## 5. 形态不支持

几何路径没有"输入拓扑不支持"的丢弃日志。四种邻接拓扑由内部直通几何着色器接；应用自己绑了几何着色器时按 GS 的输入类型进几何路径。`translate_prim_topology` 里的邻接分支只防落到 `UNREACHABLE`，正常绘制走不到。

真正会以"形态"为由丢弃的只有第 2 节的 `main geometry shader has no binary for a dynamic shape`：动态形状需要主 GS 写输出索引，内部二进制为空就无法画。静态形状的主 GS 允许为空，驱动不派发这一段，不算丢弃。

## 6. 间接绘制与图元重启

间接绘制与图元重启看不到画面，按下面的次序查：

| 现象 | 查法 |
|---|---|
| 间接绘制没有输出 | 看第 2 节的丢弃日志；没有日志时看间接缓冲的 `indexCount`、`instanceCount` 是否为 0 |
| 带计数的间接绘制只有前几次有输出 | 看计数缓冲里的数量；数量超过 `maxDrawCount` 时以 `maxDrawCount` 为准 |
| 图元重启的绘制出现错误连接的三角形 | 核对绑定的索引类型（U8、U16、U32）与索引缓冲大小；重启值按索引大小取全 1 |
| 图元重启后顶点位置错 | 展开按应用原来的拓扑（条带、扇、带邻接）做，展开后按列表图元画；看应用的拓扑是否与几何着色器声明的输入类型一致 |
| 间接绘制的顶点位置整体偏移 | 起始顶点与起始实例都由命令流从命令副本补进推常量（带索引时第 4 字 `vertexOffset`、第 5 字 `firstInstance`，不带索引时第 3 字 `firstVertex`、第 4 字 `firstInstance`），见[设计](design.md#起始顶点)；逐实例属性的偏移与间接细分的起始实例仍按 0 |

非索引绘制不读索引地址：参数缓冲里的索引地址是只读汇点，不是 0。看到读地址 0 的页错误时，先确认参数缓冲是当前绘制写的，不是前一次留下的。

## 7. 第一次提交就作业超时

| 现象 | 原因 | 处理 |
|---|---|---|
| 报 `geometryShader` 的设备上，第一次用到几何着色器、流输出或管线统计的提交等不到围栏：`vkWaitForFences` 回 `VK_ERROR_DEVICE_LOST`，内核日志约 5 秒后有一行 `W sched: job timeout: group … seqno 3..3 … blocked reason 5`。不用这几项能力的程序正常，设 `RK_VK_GS=0` 后正常 | 顶点/分块子队列的 `REQ_RESOURCE` 流只申请 IDVS 与分块资源，这条流上的第一个 `RUN_COMPUTE`（软件顶点着色器或统计内核）一直等不到计算资源。片元流等这条流的分块完成，计算流等片元流，整组没有能前进的队列 | 报 `geometryShader` 的设备为这条子队列预先录两条 `REQ_RESOURCE` 流，命令流发过计算时提交前运行带计算资源的那条流（`panvk_req_resource_mask`、`panvk_req_resource_stream_index`） |

读这类超时的内核日志时注意三点：

- 杀组行里的 `queue` 与 `blocked reason` 不一定指向阻塞的源头。开发板实测三轮运行的杀组行分别是 1、0、1 号队列，原因都是 5（`RESOURCE`）。
- 杀组行在一次挂起恢复之后 37 µs 写出。恢复后截止时间按前一次进展重算，已经过期，读到的是队列刚恢复时的状态 [推断]。
- 先看杀组行的 `idle` 与 `blocked` 两个队列位（固件最后一次刷新时记下）。阻塞位里的队列在等同步对象，不在两个位里、又有作业正在执行的队列才是源头。开发板实测 1、2 号队列在等同步对象，源头是 0 号顶点/分块队列。

多个进程同时运行时，用几何着色器、细分或流输出的同步用例也会以同一行 `job timeout … blocked reason 5` 丢失设备，单进程运行不出现。这不是上表的原因（带计算资源的 `REQ_RESOURCE` 流已经运行）。开发板实测：被杀的组在 5 s 的在槽时间里被别的进程的分页包引起的抢占挂起 65～108 次，回槽到下一次挂起发出不到 1 ms，挂起确认要几十毫秒。查法：内核日志看杀组行之前的 `sched: job timeout diag` 行（[故障检测的排障](../../../kmd/recovery/fault-detection/troubleshooting.md)），用户态设 `RK_VK_QUEUE_DIAG=1` 取资源申请行（[计算的测试 › 资源申请的诊断行](../../commands/compute/testing.md)）。原因没有查明。

`vkgeom` 的报错行写 `in step 'command pool + fence'`，但阻塞的是第一组第一项的提交：各项测试不改步骤名，`submit_and_wait` 报错时沿用上一个步骤名。

## 8. 画不出图元，或动态形状页错误

| 现象 | 原因 | 处理 |
|---|---|---|
| 带几何着色器的绘制执行完、没有页错误，但输出的图元一个像素都没画上，读回全是清屏色：`gs-static: px(17,7) got 20,20,30,255 want 230,40,40,255`、`gs-static: line at y=48: only 0 of 25 columns coloured`（开发板实测） | 软件顶点着色器先做 `pan_postprocess_nir`，再把输出改写进顶点输出缓冲。后处理对 VERTEX 阶段做视口变换，缓冲里的 `gl_Position` 成了窗口坐标（像素）。几何段把它当裁剪坐标读，rast 再变换一次，图元全落在画布外。同一原因让带几何着色器的流输出写进像素坐标，见[变换反馈的排障](../transform-feedback/troubleshooting.md) | 软件变体先改输出、再后处理，写法见[设计](design.md#输出与后处理) 的编译次序 |
| 输出顶点数随输入变化的几何着色器（动态形状）一画就页错误，`vkWaitForFences -> VK_ERROR_DEVICE_LOST`。内核日志：`E vm: unhandled page fault in AS6 (vm 9) at va 00000008fff69180: status 010002c1 (exception 0xc1, access 2, slave, source 0x0100)`，随后 `W sched: CS_FAULT group 4104 CSG 6 CS 0: exception 0x48 data 0x14 info 0x0`（开发板实测） | rast 的绘制没开图元重启。主 GS 在输出索引缓冲里用 -1 分隔条带，IDVS 把它当成顶点号 0xFFFFFFFF。rast 按动态形状解码得到实例 0x0FFFFFFF，读顶点输出缓冲的偏移成了 0x7_FFFFFFA0：地址的低 32 位仍在驱动保留段里，多出第 35 位 | 带索引的两种形状开图元重启，判定是 `panvk_idvs_primitive_restart`，见[设计](design.md#rast%20的绘制) |

读这类页错误时注意两点：

- `CS_FAULT` 的 `exception 0x48`（命令流总线错误）不说明是命令流自己读的。着色器读到未映射的地址时，同一个命令流也报这一条：gallium 的软件顶点着色器读地址 0 时是 `source 0x2100`，同样跟着 `CS_FAULT … exception 0x48`（开发板实测）。
- 先按"顶点输出缓冲基址 + 顶点号 × 输出个数 × 16"倒推。偏移超过 4 GiB、而减出来的基址 16 字节对齐并落在 `[0x40000000, 0x100000000)` 里时，查 rast 取得的顶点号是不是重启值。单测 `panvk_cmd_gs_params` 用开发板上的这个地址核对了这一步。

## 9. 几何着色器输出的线整条画不出来

| 现象 | 原因 | 处理 |
|---|---|---|
| 带几何着色器的绘制执行完、没有页错误，同一组里几何着色器输出的三角形与矩形都画上了，只有它输出的线一个像素都没有：`gs-static: line at y=48: only 0 of 25 columns coloured`，这项其余的判定像素全部正确（开发板实测） | 这次绘制没写图元大小寄存器（v10 的 60 号 IDVS 寄存器 PRIMITIVE_SIZE）。它的低 32 位是图元大小，硬件画线时把它当线宽读；寄存器保持 0，线宽 0 画不出像素。要不要写它只按应用的输入拓扑判时，`vkgeom` 的 gs-static 输入是三角形列表、几何着色器输出线带，两个条件都不满足，寄存器没人写。硬件每次画线都要线宽：gallium 每次绘制都写这个寄存器，非点图元写线宽 [参考: src/gallium/drivers/panfrost/pan_cmdstream.h:141-156] [参考: src/gallium/drivers/panfrost/pan_csf.c:1709-1715]。其余环节本来就是对的：poly 拆段把静态的线带拆成线列表，输出模式分解成 LINES，rast 的索引数 2、实例数 1，`TILER_FLAGS` 的 draw_mode 是 LINES | 线的判定与点图元同一写法，有几何着色器时按 GS 的输出拓扑判，判定是纯函数 `panvk_idvs_needs_line_width`，见[设计](design.md#线宽) |

查这类"线没画"先排除数量与拓扑：rast 的索引数按形状换算（本例是 2），draw_mode 按 GS 的输出拓扑取（本例是 LINES）。三角形不读这个寄存器，因此同一原因不影响三角形与矩形。

## 10. 间接绘制画错顶点

| 现象 | 原因 | 处理 |
|---|---|---|
| 同一渲染通道里带几何着色器的间接绘制，`vkCmdDrawIndirect` 的各笔正常，`vkCmdDrawIndexedIndirect` 的某一笔画的是别的顶点：开发板上 gs-indirect 的第二笔（`VkDrawIndexedIndirectCommand` {3,1,0,3,0}，索引缓冲 {0,1,2}）的 64 个判定像素读回全是清屏色 20,20,30，期望绿 40,200,70，位置正是这一笔的绿三角；第一笔的红三角不受影响。没有页错误，没有作业超时。`vertexOffset` 为 0 的索引间接绘制正常，例如带计数的间接绘制只放行 {3,1,0,0,0} 那一笔的 gs-indirect-count | 软件顶点着色器的顶点号 = 索引缓冲第 x 项 + 起始顶点（poly 的软件输入装配），起始顶点读推常量 `vs.first_vertex`。间接绘制的数量在 GPU 上，CPU 把推常量按 0 打包；setup 内核只读命令的头三个字，起始顶点那一字不读（poly 的约定是间接命令的第 4、5 字按 0）。`vertexOffset` 因此丢失：第二笔取到索引值本身的顶点 0,1,2（红三角），该取索引 + 3 的 3,4,5（绿三角）。红块位置被重复画一遍红，判定区看不出差异；绿块位置什么都没有 [推断，与开发板读回一致]。非几何路径没有这个问题：它从间接缓冲把 IDVS 的 VERTEX_OFFSET 装进寄存器，再补进推常量 | 派发链在发软件顶点着色器之前，从命令缓冲内存里的命令副本把第 4 个字装出来、写进推常量，写法见[设计](design.md#起始顶点)（`panvk_gs_sw_vs_vertex_base_word`）。不带索引的间接绘制同样从命令副本的第 3 个字补 `firstVertex`；起始实例从第 4 个字补进 `vs.base_instance`。逐实例属性的偏移在几何链里仍按 0、间接细分的起始实例仍按 0，见[设计](design.md#起始顶点)的限制 |
| 不带索引的间接多次绘制（`vkCmdDrawIndirect` 的 `drawCount` 大于 1，或连续几条）里，`firstVertex` 不为 0 的那几条画成与第一条相同的图元。CTS `dEQP-VK.draw.*.basic_draw.draw_indirect` 带邻接图元的 `_multi_command` 与 `_multi_command_multi_draw` 画错，`_single_command` 与 `draw_indexed_indirect` 的同名用例通过（开发板实测）。邻接图元没有应用几何着色器时走内部直通几何着色器，同样经软件顶点着色器 | 软件顶点着色器不带索引时的顶点号是 x + 推常量 `vs.first_vertex`，间接绘制时推常量按 0 打包；setup 内核只在带索引时读命令的第 3 个字 | 派发链从命令副本的第 3 个字补 `firstVertex`，与带索引时补第 4 个字同一段命令流 |

查这类"画错顶点"先分清三种情形：整笔没画看第 2 节与第 6 节；画的是别的顶点而数量对，看起始顶点（本节）；数量本身错，看间接缓冲里命令的五个字。带图元重启的间接绘制读的也是同一份命令副本，展开内核把第 4 个字原样带进展开结果，因此本节的补法对它同样成立。

## 11. 实例数大于 1 时逐实例属性取错

| 现象 | 原因 | 处理 |
|---|---|---|
| 带几何着色器、顶点属性按实例取（`VK_VERTEX_INPUT_RATE_INSTANCE`）的绘制，实例数 1 时正确，实例数大于 1 时第 2 个实例起画不出或叠在第 1 个实例的位置：CTS `dEQP-VK.geometry.instanced` 实例数 2、4、8 的 12 条全错（`difference = 7.72532` 起，随实例数增大），实例数 1 的全过；`vkgeom` `gs-inst-attr` 的绿块位置全是清屏色（`px(39,35) got 20,20,30,255 want 40,200,70,255`，100 个像素），红块对（开发板实测）。同样形状、属性按顶点取并靠 `gl_InstanceIndex` 错开位置的 `gs-inst-points` 通过 | 软件顶点着色器经 `RUN_COMPUTE` 执行，与硬件顶点阶段共用按实例号取（`Frequency` 为 `Instance`）的属性描述符时，第 2 个实例起取不到自己那一项。除数 1 写 `1D` 或 `1D POT Divisor`、移位 0，开发板上结果相同。`LD_ATTR` 的实例号操作数是线程 y（离线编出的指令是 `LD_ATTR_IMM … r0, r61`）；硬件为什么取错没有查清 [推断] | 软件顶点着色器另用一份驱动集，逐实例属性按顶点号取，着色器按 `vs.instance_attribs` 掩码把这类属性的顶点号操作数换成实例号，见[设计](design.md#逐实例属性)。上板看 `vkgeom -gs` 的 `gs-inst-diag` 结论行：`OK` 为正确；`ATTRIBUTE` 表示几何段收到的实例号对、取到的项不对，仍在属性取数；`INSTANCE-ID` 表示实例号错；`MISSING-PRIMITIVE` 表示有实例没有执行到几何段；`RASTER` 表示几何段数据对、画面缺方块。判法见[测试](testing.md) |

## 12. 几何着色器写的图像，随后拷贝读回的内容不对

| 现象 | 原因 | 处理 |
|---|---|---|
| 几何着色器把一张图像逐个纹素拷进另一张图像，随后屏障（源阶段几何着色器、目的阶段传输）加 `vkCmdCopyImageToBuffer` 读回，内容不对：CTS `dEQP-VK.synchronization.timeline_semaphore.device_host` 与 `synchronization2` 同名组各 8 条 `write_*_read_image_geometry.image_64x64x8_r32_sfloat`、栅栏组 `synchronization.op.single_queue.fence.write_image_compute_read_image_geometry.image_64x64x8_r32_sfloat` 都是 `Fail (Memory contents don't match)`。读阶段换成顶点、片段、计算的同名用例通过；几何着色器写这张三维图像、别的阶段读的用例通过（开发板实测） | 顶点/分块子队列的阶段掩码没有几何着色器，这条屏障换算出 0 条子队列，什么都不等。计算子队列上的拷贝与顶点/分块子队列上的 rast 同时执行。读写两种模式执行的是同一个几何着色器（逐纹素 `imageStore(dstImg, …, imageLoad(srcImg, …))`）[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/synchronization/vktSynchronizationOperation.cpp:2582-2604]，只有读模式在同一命令缓冲里接这条屏障与拷贝 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/synchronization/vktSynchronizationOperation.cpp:2171-2191]，只有几何着色器读的用例因此失败。只有三维图像失败：三维用例的循环 64×64×8 = 32768 次，是同组图像里最长的（二维 128×128 为 16384 次），rast 写完之前拷贝已经读了 [推断] | 几何着色器与细分两段的阶段位算顶点/分块子队列（`panvk_vertex_tiler_stages`），见[设计](design.md#应用屏障与子队列) |

查这类"写完读回不对"先比读写两个方向：只有读阶段是几何着色器的方向失败、而写阶段是几何着色器的方向通过时，着色器本身与图像描述符没有问题，看屏障有没有生成等待。同一原因也让目的阶段为几何着色器的屏障不等：写模式先用拷贝填源图像，再以几何着色器为目的阶段记屏障。这个方向的拷贝很快完成，没有表现出失败 [推断]。

## 13. 写点大小的着色器走内部几何着色器时进程中止（NIR 位宽断言）

| 现象 | 原因 | 处理 |
|---|---|---|
| 顶点着色器写 `gl_PointSize`、绘制又绑了内部几何着色器时，进程在建设管线或第一次绘制时退出，退出码 `-1073740791`（`0xC0000409`，`abort`），标准错误最后一行是 `Assertion failed: src_bit_size == bit_size, file ../../src/mesa-b/src/compiler/nir/nir_builder.c, line 98`，没有页错误。三条路都中：没有几何着色器的邻接拓扑（`dEQP-VK.draw.renderpass.*with_adjacency*`、`statistics_query` 的 `vertex_shader_invocations`/`input_assembly_primitives`/`fragment_shader_invocations` 带 `with_adjacency` 的组），以及写可读写资源的顶点着色器（`descriptorset_random` 名字带 `.vert.` 的、`buffer_device_address` 与 `image_robustness` 以 `.vert` 结尾的）；没有几何着色器的流输出同理（`transform_feedback.simple` 70 条）。开发板单独复现的六条中，顶点着色器都写 `gl_PointSize = 1.0`（开发板实测） | 三条路都把顶点着色器改为软件变体在计算上执行，再绑内部直通几何着色器搬它的输出。软件变体把 `gl_PointSize` 按 32 位浮点写进顶点输出缓冲，而硬件变体的 varying 输出表把这一槽记成 `R16F`（后端 `nir_lower_point_size` 把点大小收窄成 f16）。内部几何着色器按硬件变体的表算 16 位槽掩码，键里因此含点大小，生成器与 rast 段把点大小按 16 位搬、按 16 位写；后端随后对 VERTEX 阶段运行 `nir_lower_point_size`，用 32 位常量做 `fmax(psiz, 1.0)`，源已是 16 位，`nir_fmax` 两个源位宽不同，触发 `nir_builder.c` 第 98 行的断言。按 16 位搬还会读错值：缓冲里是 32 位浮点，只取得低半字 | 内部几何着色器的键里去掉点大小这一位（`panvk_poly_buffer_io16_slots`，`panvk_tess.h`），四处调用点在 `csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough` 与 `cmd_gs_bind_polygon_mode` 的顶点着色器与域着色器分支。两种内部几何着色器把点大小按 32 位搬，rast 段按 32 位写，后端仍然夹取并收窄成 f16。见[设计](design.md#内部几何着色器的%2016%20位槽) |

细分点模式那一份域着色器是同一个断言，见[细分的排障](../tessellation/troubleshooting.md#点模式的域着色器写点大小又写存储缓冲时进程中止（NIR%20位宽断言）)。

怎么查：

1. 标准错误只有这一行断言、没有页错误与 `CS_FAULT` 时，先看着色器写不写 `gl_PointSize`，再看这次绘制有没有绑内部几何着色器（邻接拓扑、顶点着色器写内存、流输出、多边形模式）。两条都成立就是本节。
2. 断言出在 `nir_lower_point_size` 的 `nir_fmax`：源是 16 位、常量是 32 位。点大小在硬件变体里由后端收窄，任何在它之前把点大小收窄成 16 位的路径都会触发。这两条路上这一处是内部几何着色器的 16 位槽掩码。
3. 离线复现与核对在单测 `panvk_nir_lower_poly_test` 的 `test_point_size_mask`：按开发板 `vkf2-rep/c5`（写点大小、带邻接、没有几何着色器）与 `c1`（写点大小、写内存）的顶点着色器编出硬件变体，取编译后的 varying 表，掩码里去掉点大小后直通与多边形模式两种内部几何着色器的 rast 段都按 32 位写点大小、编得出来；不去掉时 `nir_lower_point_size` 触发同一条断言。同一用例还核对回退之前的取法（按 `[0, output_count)` 扫表）在这两张表上掩码为空，说明回退之前这三类用例不中止。

## 14. 相关的板外检查

- 单测 `panvk_cmd_gs_params`：参数缓冲的尺寸、setup 内核的入参结构与索引大小的四档；子队列
  提交前申请哪些资源、执行哪一条 `REQ_RESOURCE` 流；rast 的图元重启位与开发板上页错误地址的推算；
  要不要写线宽寄存器（`test_idvs_line_width`），含开发板上 gs-static 线段的取值；间接绘制补进
  推常量的起始顶点取命令的哪个字（`test_sw_vs_vertex_base`），含开发板上 gs-indirect 两条绘制
  命令的原样字节与 CTS `line_list_with_adjacency.45_multi_command` 的两条命令；逐实例属性的
  编码与实例号到元素号的换算（`test_instance_attrib`），除数 0、1、2 的幂与非 2 的幂各配三个
  起始实例号，硬件顶点阶段（按实例号取）与软件顶点着色器（按顶点号取、操作数按掩码换成实例号）
  各算一遍，与规范的式子逐个比；另按 `vkgeom` `gs-inst-attr` 与 CTS `geometry.instanced` 的形状
  （除数 1，实例数 2、4、8，掩码 0x3）核对软件顶点着色器里第 i 个实例取第 i 项；顶点/分块子队列的
  阶段掩码（`test_vertex_tiler_stages`）含几何着色器、细分两段与顶点着色器，不含片段、计算与传输，
  含 CTS 图像读操作那条源阶段为几何着色器的屏障。
- 单测 `panvk_nir_lower_poly`：各段编译与残留内部指令；软件顶点着色器写进顶点输出缓冲的
  `gl_Position` 没做视口变换，反过来的次序得到开发板上读到的像素坐标；各用例断言拆段后的输出图元
  （`gs static lines` 断言 LINES，rast 的 draw_mode 与线宽判定都按它取）；软件顶点着色器的
  逐实例属性（`test_sw_vs_instance_attribs`，用 `vkgeom` 的 `inst_vs.vert`）：掩码代 0x3、0x0、0x1
  折叠后，置位的属性的顶点号操作数就是实例号操作数。设 `PANVK_TEST_DUMP_ASM=1` 时打印编出的指令。
- 没有画面变化的丢弃（例如 heap 溢出）只能在开发板上复现；`vkgeom` 的几何组会把整组记为失败，不是 `skip`。
- 流输出绑定没有设备地址时的日志属于变换反馈，见[变换反馈的设计](../transform-feedback/design.md)。
