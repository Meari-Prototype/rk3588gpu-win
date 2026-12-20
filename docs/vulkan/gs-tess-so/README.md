---
id: VK-GTS
title: 几何、细分与流输出
paths: []
---
# 几何、细分与流输出

Mali GPU 没有几何、细分与网格着色硬件，本项目用计算模拟这三项。本模块还包含建立在同一套机制上的变换反馈与管线统计查询。

六个小模块：[几何着色器模拟](geometry/README.md)（`VK-GTS-GEOM`）把几何着色器拆成计算段；[细分模拟](tessellation/README.md)（`VK-GTS-TESS`）在计算上运行外壳着色器、细分器与域着色器；[变换反馈](transform-feedback/README.md)（`VK-GTS-XFB`）把输出写进应用缓冲；[管线统计查询](pipeline-stats/README.md)（`VK-GTS-STATS`）数各阶段的量；[有副作用的顶点着色器](vs-side-effects/README.md)（`VK-GTS-VSSE`）让写内存的顶点着色器走计算；[网格着色模拟](mesh/README.md)（`VK-GTS-MESH`）把网格着色器编成计算与硬件顶点两段。

本文件只写六个小模块之间的配合、共用数据与边界，各模块的做法见各自的 `design.md`。

## 派发链的六步

`src/poly` 把应用的几何着色器改写成几段程序，驱动按固定次序派发：

| 序 | 段 | 阶段与派发 | 网格 | 做什么 | 归哪个小模块 |
|---|---|---|---|---|---|
| 1 | 软件顶点着色器 | 计算，工作组 1×1×1 | （顶点数，实例数，1） | 执行一遍应用的顶点着色器，输出写进顶点输出缓冲 | 几何着色器模拟 |
| 2 | count | 计算，工作组 64×1×1 | （每实例输入图元数，实例数，1） | 数每个输入图元输出几个图元 | 几何着色器模拟 |
| 3 | 前缀和 | libpan 预编译程序，每个 count 字一个工作组 | 同 count | 把 count 缓冲就地改成包含式前缀和 | 几何着色器模拟 |
| 4 | pre-GS | 计算，1 个线程 | 1×1×1 | 截断流输出到整图元、推进偏移，累加几何与裁剪统计 | 几何着色器模拟，写的是变换反馈与管线统计的数据 |
| 5 | 主 GS | 计算，工作组 64×1×1 | 同 count | 写输出索引缓冲，或只数数量 | 几何着色器模拟 |
| 6 | rast | 硬件顶点着色器（IDVS） | 按 poly 给的索引绘制 | 逐个输出顶点重新执行几何着色器，写位置、varying 与流输出 | 几何着色器模拟 |

派发次序在 `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_launch_chain` 里；第 6 步由应用的绘制入口在计算之后发 `RUN_IDVS`。

第 2～4 步由两个小模块的需要共同触发：流输出要 pre-GS 截断并推进偏移，几何与裁剪统计要 pre-GS 累加。判据是 `gsi->xfb || gs_stats || clip_stats`。进入这三步不等于每一段都派发：二进制为空的段不派发，数量已知、没有前缀和时前缀和段也不派发。

第 6 步画的是 GS 的输出图元，不按应用绑定的输入拓扑画。索引类型、图元重启位、线宽与 `TILER_FLAGS` 的绘制模式都按 rast 段的输出取。有索引与无索引、实例化、起始实例都在第 1 步与第 6 步生效。详见[几何着色器模拟的设计](geometry/design.md)。

片元着色器读重心坐标或按顶点取值的输入时，第 6 步改成按图元展开：绘制是无索引的三角形、线或点列表，每个图元画固定个顶点，每个角写单位向量与按顶点值的副本，片元段的降低遍再把这两类读换成 varying 读。硬件没有重心坐标的特殊 varying，这条路径是模拟。`triStripVertexOrderIndependentOfProvokingVertex` 报 `VK_TRUE`。详见[几何着色器模拟的设计](geometry/design.md#重心坐标与按顶点取值的展开)。

## 细分的派发链

有细分、没有几何着色器时，一次绘制在几何链同样的位置改发六段：前五段是计算，第六段由绘制入口发 rast。

| 序 | 段 | 阶段与派发 | 网格 | 做什么 |
|---|---|---|---|---|
| 1 | 软件顶点着色器 | 计算，工作组 1×1×1 | （顶点数，实例数，1） | 执行应用的顶点着色器，把控制点写进顶点输出缓冲 |
| 2 | 外壳着色器 | 计算，工作组宽度等于输出补丁顶点数 | （每实例补丁数，实例数，1） | 每个输出控制点一次调用，写控制点、补丁常量与细分级别 |
| 3 | 细分器（计数） | libpan 预编译程序，工作组 64 | 每个补丁一个线程 | 数每个补丁生成几个索引 |
| 4 | 前缀和 | libpan 预编译程序，1 个工作组 | 1×1×1 | 把每个补丁的计数就地改成包含式前缀和，从 heap 分 u32 索引缓冲，写输出绘制参数 |
| 5 | 细分器（带计数） | 同第 3 段 | 同第 3 段 | 按前缀和写下的位置生成域点与索引 |
| 6 | rast | 硬件顶点着色器（IDVS） | 按细分器写的 u32 索引间接绘制 | 逐个域点执行域着色器的硬件变体 |

每实例补丁数是顶点数 ÷ 补丁控制点数，补丁总数再乘实例数 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:184-185]。补丁控制点数是动态图形状态，驱动每次绘制都从其中取当前值 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:834]。

第 4 段写的输出绘制参数是五个字，按 `VkDrawIndexedIndirectCommand` 排：索引数、实例数、首个索引、顶点偏移、首个实例。细分路径前三个字有效，后两个字写 0 [参考: src/panfrost/libpan/tessellation.cl:385-389]。第 6 段把前三个字装进 IDVS 的索引计数、实例计数与索引偏移 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3572-3582]。索引缓冲的基址装 heap 的起点，大小装整块 heap，偏移是首个索引、按 u32 元素计：前缀和内核 `panlib_tess_prefix_sum` 写 `desc[2] = offs_B / 4`，`offs_B` 是 heap 内字节偏移 [参考: src/panfrost/libpan/tessellation.cl:387；src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3586-3590]。限制：基址不能装成已含偏移的索引缓冲，否则偏移加两次。索引宽度固定 32 位，图元重启关：细分器写的索引里没有分隔值 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3553-3565]。`TILER_FLAGS` 的绘制模式按细分输出图元取：点模式画点，等值线域画线，其余画三角形 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2809-2813]。

每笔细分绘制前要把 poly heap 的已用量清零：第 4 段与第 5 段都从 heap 的起点分块（索引缓冲、每个补丁的域点），而命令缓冲只在第一次用到时清一次；不清会在同一命令缓冲的多笔绘制之间累积到溢出 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1886-1902]。清零之前先等这条命令流上的上一次绘制结束，因为上一次的 rast 可能还在读 heap 上的索引缓冲 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1892-1895]。没有几何着色器时，裁剪调用与裁剪图元两项由第 4 段按生成的索引数累加：点不除、线除以 2、三角形除以 3 [参考: src/panfrost/libpan/tessellation.cl:394-399]。

间接绘制与带计数的间接绘制在最前面多一段 setup 内核，其余五段相同：

| 序 | 段 | 网格 | 做什么 |
|---|---|---|---|
| 0 | setup 内核 `panlib_tess_setup_indirect` | 1×1×1 | 从绘制命令取数量与首个索引，计算各块尺寸，从 poly heap 分外壳输出缓冲、坐标分配表、计数与软件顶点输出缓冲；写软件顶点着色器、外壳着色器与细分器三段的工作组数；外壳补丁数统计也在这里累加 |
| 1～5 | 同直接绘制的第 1～5 段 | 软件顶点着色器的网格由命令流写，外壳与细分器取 setup 内核写的工作组数 | 同直接绘制的第 1～5 段 |
| 6 | rast | 按输出绘制参数间接绘制 | 同直接绘制 |

setup 内核按 64 宽工作组计算软件顶点着色器的工作组数，但软件顶点着色器按 1×1×1 派发；命令流因此另外把绘制命令里的数量与实例数写进 `poly_vertex_params::grid` 与一份专用网格，再按后者派发 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2166-2194]。setup 内核写的软件顶点着色器工作组数只写不读。带计数的间接绘制按 `maxDrawCount` 逐个发链，超过计数缓冲里数量的那些由命令流的条件跳过 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4115-4149]。

间接绘制的三个工作组数与输出绘制参数放在命令缓冲内存里，每次循环复用。复用之前要等上一次的 rast 读完，因此循环开始前把这条命令流标成"计算写未同步"，链首的屏障会等全部 iter 槽 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4134；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2059-2062]。

派发次序在 `csf/panvk_vX_cmd_gs.c` 的 `cmd_tess_launch_chain` 与 `cmd_tess_launch_chain_indirect` 里 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1865、:2031]；第 6 段由绘制入口在计算之后发 `RUN_IDVS` [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3731-3739]。

## 细分接几何着色器

管线里有域着色器、又绑了几何着色器（应用自己的，或域着色器带流输出、写内存时内部直通的那一个）时，细分链的前五段仍然发，之后接几何链，两条链首尾相接：细分器写出的 u32 索引与域点坐标由几何链的 setup 内核读。间接与带计数的间接绘制同时有细分与几何着色器（应用的、内部直通的那一个或多边形模式的）时接法相同：细分派发链执行完第 5 段之后不画，绘制循环在同一循环体里接着发几何链，两条链首尾相接 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4707-4747；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2860-2888]。

1. 细分链的软件顶点着色器、外壳着色器、细分器与前缀和仍然发。第 5 段把域点与索引写进 heap，前缀和写输出绘制参数（索引数、实例数、首个索引）[参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1961-1973]。
2. 几何链的第一段是域着色器的软件变体，不是应用的顶点着色器：网格取细分器写的索引数，一个索引一次调用；它按索引读补丁坐标与控制点，把每个域点的输出写进 GS 的输入缓冲 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1498-1506、:1716-1721]。域着色器的软件变体在管线下一阶段是几何着色器、自己带流输出信息或写内存时已经编好 [参考: src/panfrost/vulkan/panvk_tess.h:149-155]。
3. 几何链的 setup 内核读细分前缀和写的输出绘制参数，索引缓冲取 heap 里的 u32 索引（索引大小 4 字节、图元重启关），由它写两个工作组数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1561-1644]。顶点参数缓冲与细分链共用一份：细分链里面装的是控制点输出，setup 内核就地改成 GS 的网格与输入缓冲，外壳着色器早已读完控制点 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1257-1262；src/panfrost/libpan/tessellation.cl:240-243]。
4. GS 的输入图元取细分输出图元：点模式是点，等值线域是线，其余是三角形；不取应用绑的补丁列表 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:472-478]。之后 count、pre-GS、主 GS 与 rast 都按几何链的做法发，rast 画 GS 的输出图元 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1752-1783]。

有几何着色器时细分前缀和不再累加裁剪两项统计，它们由几何链的 pre-GS 按 GS 的输出图元数写，两处都写会重复计数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1965-1971]。

heap 只在细分链开头清一次。几何链的 setup 内核接着往下分；它分配失败时把这次绘制的网格与数量清零（`heap->bottom` 置溢出位），几何链不重清，否则会抹掉细分器刚写的索引与输出绘制参数 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1523-1545；src/panfrost/libpan/tessellation.cl:224-227]。

细分加多边形模式（`VK_POLYGON_MODE_LINE`、`VK_POLYGON_MODE_POINT`）、细分输出是三角形时，直接与间接绘制（含带计数与按流输出字节数的间接绘制）同样走细分接几何链：内部多边形模式几何着色器的键取域着色器，输入图元是细分器生成的三角形，画出的是线框或点。选路（`csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_bind_polygon_mode`，选路纯函数是 `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_route`）不区分直接与间接。应用绑了输出三角形带的几何着色器时（有无细分相同），绑定换成它的多边形模式变体（见[几何着色器模拟的设计](geometry/design.md#应用几何着色器的多边形模式变体)）；应用几何着色器没有变体（写多条顶点流）、最后一个前置阶段带流输出与多视图渲染通道三种情形按填充画并限次写日志，日志写法相同。细分输出是点或线时填充模式本来不影响，与 `FILL` 同一路、不写日志。按填充画的情形是[光栅化补齐](../raster/README.md)（`VK-RAST`）的限制。

## 共用一条顶点/分块命令流

几何与细分的各段、软件顶点着色器、统计内核与 rast 的 IDVS 都发在 0 号子队列（顶点/分块）的同一条命令流里，先计算、后 IDVS。应用的屏障与渲染通道次序因此直接生效，不用在两个子队列之间互相等待。代价是等待与缓存维护都占这条流自己的 iter 槽，计算之前已在执行的 IDVS 要等完。

这条子队列平时只申请 IDVS 与分块资源。发过计算后，提交时按 `req_resource_mask` 补申请计算资源；只看这条流自己用到的资源，因此不用几何与细分的程序申请的资源与起点相同。v10 的计算暂存寄存器 0～39 号与 IDVS 的同一批重叠，因此每发一次计算都要把对应的图形状态置脏。见[几何着色器模拟的硬件事实](geometry/platform.md)。

## 共用的数据

| 数据 | 谁写 | 谁读 | 生命周期 |
|---|---|---|---|
| poly heap（64 MiB，每条 GPU 队列一块，建队列时分配） | 几何与细分各段在 GPU 上分块；几何的间接绘制与每笔细分绘制前清零已用量 | 几何、细分各段与 rast；rast 读索引缓冲 | 队列存在期间；命令流在执行期从子队列上下文取堆地址 |
| 两种汇点 | 只读汇点取常数 `PAN_SHADER_OOB_ADDRESS`；可写汇点是设备级一页，建设备时清零 | 没启用的流输出、统计与索引缓冲 | 设备存在期间 |
| `poly_vertex_params` / `poly_geometry_params` | 直接绘制由 CPU 填；间接绘制与图元重启由 setup 内核填 | 四段程序、统计与流输出的计数器 | 每次绘制 |
| `poly_tess_params` | 直接绘制由 CPU 在命令缓冲内存里填各缓冲地址；间接绘制由 setup 内核填各缓冲地址。两条路径的输出绘制参数都由前缀和写 | 软件顶点着色器、外壳着色器、细分器与域着色器 | 每次绘制 |
| 图形 sysval 的 `poly.*`、`stat_query.*`、`vs.instance_attribs` | 绘制准备 | 四段程序与软件顶点着色器 | 每次绘制 |
| 内部几何着色器绑定槽 | 多边形模式几何着色器先选，直通几何着色器随后 | 绘制入口 | 每次绘制 |

heap 用完时 GPU 内核把这次绘制的网格与数量清零，不中止 GPU 作业；丢弃日志与查法见[排障](geometry/troubleshooting.md)。字段布局、汇点与直接绘制的参数见[几何着色器模拟的设计](geometry/design.md)。

## 直通几何着色器

应用没有几何着色器、但要做流输出（顶点或域着色器带流输出信息）、输入是邻接拓扑、顶点或域着色器写可读写资源，或多边形模式是线框与点时，驱动生成一个内部几何着色器，把每个输入图元原样输出。域着色器带流输出或写内存时，键里的输入图元取细分输出图元（三角形、线或点），输出位取域着色器软件变体的输出位 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2532-2581]。直通几何着色器由 `panvk_passthrough_gs.c` 生成，多边形模式那一份另做一份文件、键与缓存方式相同。四种情形都走同一套机制：驱动按着色器键缓存，整个设备一份；录制绘制时第一次遇到某个键才编译。

绑定规则与键见[几何着色器模拟的直通几何着色器](geometry/design.md#VK-GTS-GEOM-PASS%20直通几何着色器)，有副作用的顶点着色器怎样选到它见[有副作用的顶点着色器](vs-side-effects/design.md)。

## 能力与开关

一个环境变量控制几何、细分与流输出的全部新能力：`RK_VK_GS` 为 `0` 时全部不报，未设置或其他取值时在架构 10 上报，其他架构一律不报 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:70-78]。开关在建物理设备时读一次，进程内复用。

| 能力 | 报出的条件 | 取值 |
|---|---|---|
| `geometryShader`、`shaderTessellationAndGeometryPointSize`、`VK_EXT_transform_feedback`、`pipelineStatisticsQuery` | 架构 10 且 `RK_VK_GS` 非 0 | true |
| `tessellationShader`、`extendedDynamicState2PatchControlPoints` | 同上 | true |
| `fillModeNonSolid`、`multiViewport`、`shaderClipDistance`、`shaderCullDistance` | 同上 | true |
| `vertexPipelineStoresAndAtomics` | 同上；调试开关 `pan_force_enable_shader_atomics` 在任何架构上强制报 | true |
| `multiviewGeometryShader`、`multiviewTessellationShader` | 任何情况 | false |
| `primitiveTopologyPatchListRestart` | 任何情况 | false |

细分的八项 `maxTessellation*` 限值、报 false 的原因见[细分模拟的能力与限制](tessellation/README.md#能力与限制)，能力日志见[同一文件的日志](tessellation/README.md#日志)；几何与流输出一侧的限值与开关见[几何着色器模拟的参考](geometry/reference.md)。建物理设备时写两行能力日志：一行列出几何与流输出能力，一行列出 `tessellationShader`、`extendedDynamicState2PatchControlPoints` 与八项细分限值 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:77-114]。

## 统计与流输出的关系

- 流输出需要 pre-GS 截断到整图元并推进偏移，rast 才有上限可判。因此带流输出时进入第 2～4 步。
- 管线统计的几何调用、几何图元，以及有几何着色器时的裁剪两项，也由 pre-GS 写。只打开几何两项、绑的又是内部直通几何着色器时没有可计的数，三段都不发。
- 细分的两项统计在细分链里写：外壳补丁数按"每实例补丁数 × 实例数"由命令流读改写（直接绘制）或 setup 内核（间接绘制）累加；域着色器调用数由细分器分配域点时原子加 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1936-1942、:2083-2088；src/panfrost/libpan/tessellation.cl:259-260]。管线里没有外壳着色器时外壳补丁数为 0。
- 输入装配顶点、输入装配图元、顶点调用由 libpan 内核在 `prepare_draw` 之前累加；它和 IDVS 共用 0～39 号寄存器，因此必须先发、再让 `prepare_draw` 重写图形状态。裁剪两项在没有几何着色器也没有细分时由同一个内核累加，有细分时改由细分前缀和写 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3140-3148]。
- 片元调用是片元作业里的原子加，收尾（刷缓存、置可用位）排在片元作业之后；含片元调用位的查询在渲染通道内结束时推迟到 EndRendering。其余计数器都在顶点/分块流上收尾。
- 计数与流输出都写 32 位报告：结果的高 32 位由 Begin 清零后保持 0；单条查询的计数超过 2³² 会回绕。

各计数器的口径见[管线统计查询](pipeline-stats/README.md)，流输出的绑定与 Begin/End 见[变换反馈](transform-feedback/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 顶点/分块、片元、计算三条命令流的录制与提交 | 上游 PanVK，见 [Vulkan 命令执行](../commands/README.md)（`VK-CMD`） |
| 描述符降低、资源表与推常量的通用打包 | 上游 PanVK 与本项目的着色器编译部分，见 [着色器编译](../../umd-common/shader-compiler/compiler/README.md) |
| GPU 内存分配与地址映射 | [Vulkan 设备与内存 › 显存与地址映射](../device-memory/memory/README.md)（`VK-DEV-MEM`） |
| 多视口、裁剪与剔除距离、线框与点填充 | [光栅化补齐](../raster/README.md)（`VK-RAST`） |

## 下级模块

<!-- docs-tree:begin -->
- [几何着色器模拟](geometry/README.md)（`VK-GTS-GEOM`）：照 Asahi 用 src/poly 在计算上运行几何着色器；计算与绘制在同一条顶点/分块命令流里。
- [细分模拟](tessellation/README.md)（`VK-GTS-TESS`）：外壳、域着色器与细分器在计算上运行；细分器内核取自 src/poly。
- [变换反馈](transform-feedback/README.md)（`VK-GTS-XFB`）：VK_EXT_transform_feedback；没有几何着色器时绑内部直通几何着色器。
- [管线统计查询](pipeline-stats/README.md)（`VK-GTS-STATS`）：着色器计数加绘制参数；片元调用数由片元着色器原子计。
- [有副作用的顶点着色器](vs-side-effects/README.md)（`VK-GTS-VSSE`）：写可读写资源的顶点着色器走计算路径：v10 的顶点着色会为无效索引投机执行。
- [网格着色模拟](mesh/README.md)（`VK-GTS-MESH`）：VK_EXT_mesh_shader：网格段在计算段里运行，驱动生成的光栅段画出输出的图元，思路同几何着色器模拟；D3D12 网格着色器也用它。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| poly | mesa 的 `src/poly`，从 Asahi 抽出的几何着色器与细分的计算模拟库 |
| hk | Asahi 的 Vulkan 驱动（Honeykrisp），代码在 `src/asahi/vulkan/` |
| GS | 几何着色器 |
| TCS、TES | 外壳着色器、域着色器 |
| 主 GS、count、pre-GS、rast | poly 把几何着色器拆成的四段 |
| 外壳着色器、域着色器、细分器 | 细分的三个阶段：外壳着色器按控制点算补丁输出与细分级别，细分器按级别生成域点与索引，域着色器对每个域点算位置与 varying |
| 补丁 | 细分的一次输入单元：固定个数的控制点，加应用给的细分级别，生成一组域点 |
| 控制点 | 应用顶点着色器写进补丁的输入顶点 |
| 域点 | 细分器为一个补丁生成的输出点，8 字节一个（两个 16.16 定点） |
| 软件顶点着色器 | 顶点着色器的计算变体，把输出写进缓冲，给后面的几何或外壳阶段读 |
| 直通几何着色器 | 驱动内部生成的几何着色器，把每个输入图元原样输出 |
| IDVS | Mali 的按索引顶点着色：位置段先运行，图元可见时再运行 varying 段 |
| heap | 几何各段在 GPU 上切缓冲用的一块显存 |
| 汇点 | 写进去谁也不读的地址；只读汇点读得 0，可写汇点是设备级一页 |
