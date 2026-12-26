---
id: VK-GTS-TESS
title: 细分模拟
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_tess.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/panvk_cmd_tess_params.h
  - mesa:src/panfrost/vulkan/panvk_cmd_tess_indirect.h
  - mesa:src/panfrost/vulkan/panvk_tess.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/libpan/tessellation.cl
  - mesa/tests/vkgeom/vkgeom.c
---
# 细分模拟

Mali GPU 没有细分硬件。本项目把外壳着色器、细分器与域着色器拆开，放在计算程序与硬件顶点着色器上运行；细分器内核取自 `src/poly`。

三段各自的编法与数据布局见 [design.md](design.md)，参数缓冲、资源表与能力耦合见 [reference.md](reference.md)，测试项与判据见 [testing.md](testing.md)，已知故障的查法见 [troubleshooting.md](troubleshooting.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 职责

- 负责：外壳着色器、细分器与域着色器三段在 Mali 上的模拟，直接与间接绘制、细分接几何链、poly heap 分配与溢出、能力与限值。
- 不负责：几何着色器本身的模拟（[几何着色器模拟](../geometry/README.md)，`VK-GTS-GEOM`）、管线统计的通用机制（[管线统计查询](../pipeline-stats/README.md)，`VK-GTS-STATS`）、`src/poly` 的分配实现。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c`、`csf/panvk_vX_cmd_draw.c` | 三段派发链、间接与带计数绘制、细分接几何链 |
| `src/panfrost/vulkan/panvk_cmd_tess_params.h`、`panvk_cmd_tess_indirect.h` | 参数缓冲与间接绘制的布局 |
| `src/panfrost/vulkan/panvk_tess.h`、`panvk_vX_shader.c` | 外壳与域着色器的降低与编译接线 |
| `src/panfrost/libpan/tessellation.cl` | 细分器内核、setup 与前缀和 |
| `src/poly/` | 上游细分器 |
| `mesa/tests/vkgeom/vkgeom.c` | 测试程序的 `-tess` 组 |

## 三段

| 段 | 编成什么 | 运行在 | 做什么 |
|---|---|---|---|
| 外壳着色器 | 计算程序，工作组宽度等于输出补丁顶点数 | 顶点/分块子队列的命令流 | 每个输出控制点一次调用；写控制点、补丁常量与细分级别 |
| 细分器 | libpan 预编译内核，包装 `src/poly` | 同上 | 先数每个补丁的索引数，再按前缀和写下的位置生成域点与索引 |
| 域着色器 | 硬件顶点着色器，或软件顶点着色器形态的计算程序 | 硬件顶点阶段或命令流 | 对每个域点算位置与 varying |

外壳与域着色器之间、域着色器与细分器之间不直接传递数据。三段都读 `poly_tess_params` 里的地址，写各自该写的缓冲 [参考: src/poly/tessellator.h:31-105]。poly heap 每条 GPU 队列一块（64 MiB），细分三段与几何链共用所在队列的那一块 [参考: src/panfrost/vulkan/panvk_device.h:46]。

## 直接绘制的细分链

有细分、没有几何着色器时，一次直接绘制按下列次序发六段 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1865-1993]：

| 序 | 段 | 网格 | 做什么 |
|---|---|---|---|
| 1 | 软件顶点着色器 | （顶点数，实例数，1）× 工作组 1×1×1；实例数超过 65535 时按实例分成几次派发 | 执行应用的顶点着色器，把控制点写进顶点输出缓冲 |
| 2 | 外壳着色器 | （每实例补丁数，实例数，1）× 工作组宽度 = 输出补丁顶点数；实例数超过 65535 时网格折成 y、z 两维 | 每个补丁一个工作组，写控制点、补丁常量与细分级别 |
| 3 | 细分器（计数） | 每个补丁一个线程，工作组 64 | 数每个补丁生成几个索引 |
| 4 | 前缀和 | 1×1×1 | 把计数就地改成包含式前缀和，从 heap 分 u32 索引缓冲，写输出绘制参数 |
| 5 | 细分器（带计数） | 同第 3 段 | 按前缀和写下的位置生成域点与索引 |
| 6 | rast | 按输出绘制参数间接绘制 | 逐个域点执行域着色器的硬件变体 |

每实例补丁数 = 顶点数 ÷ 补丁控制点数，补丁总数再乘实例数 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:184-185]。补丁控制点数是动态图形状态；打开 `extendedDynamicState2PatchControlPoints` 以后，应用可以用 `vkCmdSetPatchControlPointsEXT` 改它，驱动每次绘制都从动态状态取当前值 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:834]。

第 4 段写的输出绘制参数是五个字，按 `VkDrawIndexedIndirectCommand` 排：索引数、实例数、首个索引、顶点偏移、首个实例。细分路径前三个字有效，后两个字写 0 [参考: src/panfrost/libpan/tessellation.cl:385-389]。第 6 段把前三个字装进 IDVS 的索引计数、实例计数与索引偏移 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3572-3582]。索引宽度固定 32 位，图元重启关：细分器写的索引里没有分隔值。索引缓冲的基址装 poly heap 的起点，大小装整块 heap，偏移是首个索引、按 u32 元素计 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3586-3590]。

每笔细分绘制前要把 poly heap 的已用量清零。第 4 段与第 5 段都从 heap 的起点分块（索引缓冲、每个补丁的域点），而命令缓冲只在第一次用到时清一次；不清会在同一命令缓冲的多笔绘制之间累积到溢出。清零之前先等这条命令流上的上一次绘制结束，因为上一次的 rast 可能还在读 heap 上的索引缓冲 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1886-1902]。

没有几何着色器时，裁剪调用与裁剪图元两项由第 4 段按生成的索引数累加（点不除、线除以 2、三角形除以 3）[参考: src/panfrost/libpan/tessellation.cl:393-399]。有几何着色器时这两项由几何链的 pre-GS 写，第 4 段不再累加，否则会重复计数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1965-1971]。

## 间接与带计数的间接绘制

间接绘制与带计数的间接绘制（`vkCmdDrawIndirect`、`vkCmdDrawIndexedIndirect`、两个 `*Count` 形式）按同一次序发链，只在最前面多一段 setup。按流输出字节数的绘制 `vkCmdDrawIndirectByteCountEXT` 先由 libpan 计算内核 `panlib_xfb_draw_byte_count` 在 GPU 上把字节数换算成一份 `VkDrawIndirectCommand`，再按间接绘制发链：

| 序 | 段 | 网格 | 做什么 |
|---|---|---|---|
| 0 | setup 内核 `panlib_tess_setup_indirect` | 1×1×1 | 从绘制命令里取数量与起始索引，计算各块尺寸，从 poly heap 分外壳输出缓冲、坐标分配表、计数与软件顶点输出缓冲；写软件顶点着色器、外壳着色器与细分器三段的工作组数 |
| 1～5 | 同直接绘制的第 1～5 段 | 外壳与细分器取 setup 内核写的工作组数；软件顶点着色器另算，见下 | 软件顶点着色器、外壳、细分器 COUNT、前缀和、细分器 WITH_COUNTS |
| 6 | rast，或绑了几何着色器时的几何链 | 按输出绘制参数间接绘制 | 没有几何着色器时同直接绘制；绑了几何着色器时第 5 段之后不画，改发几何链，见下节 |

setup 内核还接受一个外壳补丁统计地址，由驱动按启用位算好传进来；有地址时它在分配完各块之后累加"每实例补丁数 × 实例数"，没有地址（这一位没启用）时不写 [参考: src/panfrost/libpan/tessellation.cl:259-260]。输出绘制参数仍由前缀和写。三段的工作组数（每段三个字）与输出绘制参数（五个字）放在命令缓冲内存里，每次循环复用，下一次绘制覆盖。复用之前要等上一次的 rast 读完，循环开始前因此把这条命令流标成"计算写未同步"，链首的屏障会等全部 iter 槽 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4131-4134；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2059-2062]。

统计口径：直接绘制的 TES 调用数由细分器按域点原子累加；间接绘制的 `poly_tess_params::statistic` 同样填统计地址，两项因此在直接与间接绘制上都统计 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:847-849、:1064-1069]。外壳补丁数直接绘制由命令流加（补丁数 × 实例数），间接绘制由 setup 内核加。口径与地址见[管线统计查询](../pipeline-stats/design.md)的"细分的两个计数器"。

软件顶点着色器有越界保护，保护读取 `poly_vertex_params::grid`；间接路径由命令流把数量与实例数写进这两个字，软件顶点着色器按 1×1×1 派发 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2166-2194]。setup 内核按 64 宽工作组算的软件顶点着色器工作组数（`vs_wg_count`）只适合 64 宽派发，本模块不读这一份，这一份工作组数只被写、不被读。外壳与细分器用另外两份，工作组宽度分别是输出补丁顶点数与 64 [参考: src/panfrost/vulkan/panvk_cmd_tess_indirect.h:27-36]。

带计数的间接绘制按 `maxDrawCount` 逐个发链；超过计数缓冲里数量的那些用命令流条件跳过 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4067-4148]。每一笔的五个字先由命令流复制进命令缓冲内存里的一份命令副本，setup 内核读副本：间接缓冲可以是设备内存，命令流读比 CPU 读安全，而且参数缓冲只有一份 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4013-4032]。软件顶点着色器的起始顶点（带索引时是 `vertexOffset`，不带索引时是 `firstVertex`）也从副本里装出来补进推常量 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2149-2165]。

### 间接细分接几何着色器

管线里同时有域着色器与几何着色器（应用的、域着色器带流输出或写内存时内部直通的、多边形模式的）时，间接细分链执行完第 5 段之后不画：细分前缀和写的输出绘制参数（五个字）当作几何链的输入绘制命令，几何链的 setup 内核按间接路径从它取数量，索引缓冲取 heap 里的 u32 索引，第一段是域着色器的软件变体，与直接绘制的接法相同（做法照 Asahi 的 `hk_draw`：细分链的输出是一笔间接带索引绘制，几何链的 setup 从它取数量）[参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4664-4747；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2860-2888]。带计数的间接绘制按 `maxDrawCount` 逐笔发链，每笔的两条链首尾相接。三种几何着色器来源都用这一条路径；多边形模式的选路不区分直接与间接绘制，细分输出三角形、填充模式是线框或点的间接绘制同样绑多边形模式几何着色器。

## 细分接几何着色器

管线里有域着色器、又绑了几何着色器时，细分链的第 1～5 段仍然发，之后接几何链，两条链首尾相接：细分器写出的 u32 索引与域点坐标由几何链的 setup 内核读。

1. 几何链的第一段是域着色器的软件变体，不是应用的顶点着色器：网格取细分器写的索引数，一个索引一次调用 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1498-1506]。它读 `poly_tess_params` 里的补丁坐标与控制点，把每个域点的输出写进 GS 的输入缓冲。
2. 几何链的 setup 内核读细分前缀和写的输出绘制参数，索引缓冲取 heap 里的 u32 索引，由它写两个工作组数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1593-1644]。顶点参数缓冲与细分链共用一份，setup 内核就地改成几何链的取法 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1257-1262；src/panfrost/libpan/tessellation.cl:240-243]。
3. GS 的输入图元取细分输出图元：点模式是点，等值线域是线，其余是三角形；不取应用绑的补丁列表 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:472-478]。

直接绘制由 `cmd_gs_launch_chain` 在一条派发链里发完两段；间接绘制由绘制循环先发细分派发链，再发几何链的 `cmd_tess_gs_launch_chain_indirect`，两段在同一循环体里首尾相接 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4707-4747]。

## heap 与溢出

细分三段与几何链共用所在队列的那一块 poly heap（64 MiB，每条 GPU 队列一块，只给 GPU 用）[参考: src/panfrost/vulkan/panvk_device.h:46]。几何链在命令缓冲第一次用到时清零已用量，细分链每笔绘制都清一次。setup 内核、前缀和与细分器都从这块 heap 分块。分配失败不中止 GPU 作业：这次绘制的网格与数量清零，在 `heap->bottom` 置溢出位，绘制被丢弃 [参考: src/panfrost/libpan/tessellation.cl:120-160、:205-227]；查法见[排障](../geometry/troubleshooting.md)。

每个补丁的域点仍由 `src/poly` 的分配函数从堆里分；这一条在堆用尽时会打印并 `abort`，本模块不改 `src/poly` [参考: src/poly/cl/tessellator.h:195-196；src/poly/geometry.h:133-136]。用量随补丁数与细分级别的平方增长，64 MiB 不一定装得下大补丁，设计文档写了估算。

## 能力与限制

细分能力只在 v10 报，并且受 `RK_VK_GS` 管：环境变量为 `0` 时不报，其余（含不设）报；非 v10 的架构一律不报 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:70-78、:384]。与细分一起报的还有 `extendedDynamicState2PatchControlPoints` [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:610]。

### 限值

| 限值 | 报出的值 | Vulkan 最低要求 |
|---|---|---|
| `maxTessellationGenerationLevel` | 64 | 64 |
| `maxTessellationPatchSize` | 32 | 32 |
| `maxTessellationControlPerVertexInputComponents` | 128 | 64 |
| `maxTessellationControlPerVertexOutputComponents` | 128 | 64 |
| `maxTessellationControlPerPatchOutputComponents` | 120 | 120 |
| `maxTessellationControlTotalOutputComponents` | 4216 | 2048 |
| `maxTessellationEvaluationInputComponents` | 128 | 64 |
| `maxTessellationEvaluationOutputComponents` | 128 | 64 |

生成级别与补丁大小取 Asahi 的取值（`hk_physical_device_get_properties`）[参考: src/asahi/vulkan/hk_physical_device.c:715-722]。输出分量用本驱动的 `maxVertexOutputComponents`（128），没有按原样取 hk 的 116 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:876]。控制点分量的 128、120 与 4216 同样取 hk 的取值；4216 = 32 × 128 + 120，与补丁大小和输出分量一致 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:55-60、:879-893]。

### 报 false 的三项

| 项 | 取值 | 原因 |
|---|---|---|
| `multiviewTessellationShader` | false | 多视图靠顶点着色器降低写每视图位置；细分走域着色器的硬件变体，由 IDVS 直接画，没有对应的多视图降低。带细分的多视图渲染通道不在支持范围内 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:459-464] |
| `primitiveTopologyPatchListRestart` | false | 补丁列表按补丁控制点数整块取顶点，重启索引没有可展开的位置；细分器也不需要分隔值。与 hk 相同 [参考: src/asahi/vulkan/hk_physical_device.c:582][参考: src/panfrost/vulkan/panvk_vX_physical_device.c:629-632] |
| `multiviewGeometryShader` | false | 与细分无关，见[几何着色器模拟](../geometry/README.md) |

### 补丁控制点数的动态状态

`extendedDynamicState2PatchControlPoints` 报 true。驱动这一侧本来就不依赖管线里的静态值：每次绘制从动态图形状态取补丁控制点数，填进 `poly_tess_params::input_patch_size` 与每实例补丁数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:834；src/panfrost/vulkan/panvk_cmd_tess_params.h:243-247]。打开这一位以后，应用可以在绘制时用 `vkCmdSetPatchControlPointsEXT` 改它，取值路径与参数填法都不用改。没有报细分的设备上这一位仍为 false [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:610]。

### 其它限制

- 管线里只有域着色器、没有外壳着色器时，输出补丁顶点数为 0，这次绘制被丢弃并写原因 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:179-182]。Vulkan 允许这种管线，本次实现不支持。
- 细分加多边形模式（`VK_POLYGON_MODE_LINE`、`VK_POLYGON_MODE_POINT`）：细分输出是三角形的绘制沿细分接几何链运行多边形模式几何着色器，直接与间接绘制相同；应用绑了输出三角形带的几何着色器时绑它的多边形模式变体，按几何着色器输出的三角形画线框或点（[几何着色器模拟的设计](../geometry/design.md#应用几何着色器的多边形模式变体)）；应用几何着色器带流输出时同样绑变体，流输出捕获换法之前的三角形；没有应用几何着色器而域着色器带流输出时，多边形模式几何着色器带上域着色器的流输出信息，按细分出的三角形捕获、光栅化换出的线或点；应用几何着色器没有变体（写多条顶点流）、多视图渲染通道，按填充画并限次写日志，见[排障](troubleshooting.md)。
- 细分输出是点或线时，填充模式本来不影响，与 `FILL` 同一路、不写日志。

## 日志

绘制被丢弃时的日志以 `panvk: tessellation draw on command buffer <地址> skipped:` 开头，写原因与字段取值；同一原因前 4 次、之后每 1024 次写一行 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:642-662]。原因字符串见 [reference.md](reference.md) 的"日志行"一节。

设 `RK_VK_TESS_DIAG=1` 时另写三种诊断行：线程栈的地址、大小与各核分区（`panvk: TLS diag:`），每笔细分直接绘制的各缓冲地址与大小（`panvk: tess diag:`），软件顶点着色器分成多次派发的绘制的顶点数、实例数与派发次数（`panvk: sw vs diag:`，只派发一次的绘制不写）。缺省不写；前两种的内容与读法见 [design.md](design.md) 的"VK-GTS-TESS-TLS 细分器的线程栈"一节，第三种见[几何着色器模拟的设计](../geometry/design.md)“VK-GTS-GEOM-SWVS 软件顶点着色器”一节的“实例数超过 65535”。

设 `RK_VK_TESS_DIAG=2` 时另取细分器输出的快照：命令流在细分器写完、rast 之前拷一份 heap 描述符、输出绘制参数、计数、坐标分配表与 `poly_tess_params`，命令缓冲重置或销毁时写成 `panvk: tess dump` 行。快照的内容与读法见 [design.md](design.md) 的"细分器输出快照"一节，参照值见 [testing.md](testing.md)。六段来源缺任何一段时只写一行跳过的原因，一段拷贝都不发。

设 `RK_VK_CRASH_DIAG=1` 时，进程里的致命异常与 `abort()` 各往标准错误写一行（`panvk: crash diag:`）：异常码、访问违例的读写与目标地址、出错指令所在的模块名与偏移、调用栈。进程中途退出而日志里没有原因时用它；缺省不登记。行的内容与读法见[排障](troubleshooting.md#同一进程连续运行很多用例之后偶发画错或进程退出)。

能力日志在建物理设备时写两行：一行是几何着色器总开关，另一行列出 `tessellationShader`、`extendedDynamicState2PatchControlPoints` 与八项细分限值 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:77-114]。核对报出的取值时按这一行。

## 相关文档

- [设计](design.md)：三段编成什么、细分信息与输出布局、heap 分配。
- [参考](reference.md)：图形 sysval 字段、`poly_tess_params` 的填法、资源表与推常量、日志行。
- [测试](testing.md)：`vkgeom -tess` 的测试项与判据。
- [排障](troubleshooting.md)：三角形域少画、四边形域画不出与读域点坐标的页错误。
- [几何、细分与流输出](../README.md)：五个小模块的配合与共用的派发链。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panfrost` 套件 | 本模块的主机单测 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |
| L3 | `VK-GTS-TESS:tess` | 开发板切片（细分六个用例与能力） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-GTS-TESS:tess` |
