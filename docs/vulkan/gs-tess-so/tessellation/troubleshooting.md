# 细分模拟的排障

本文件写细分模拟在开发板上出过的问题：现象、原因、怎么查与处理。原理见[设计](design.md)，测试项与参照数据见[测试](testing.md)。

- 文档号：`VK-GTS-TESS`。

## 三角形域少画，四边形域画不出

| 现象 | 原因 | 处理 |
|---|---|---|
| `vkgeom -tess` 的 `tess-domain-tri` 不通过：`FAIL (440 pixel(s) wrong)`，前 8 个错像素是 `px(15,9) got 20,20,30,255 want 230,40,40,255` 到 `px(22,9)`，即补丁顶边下一行读回清屏色，同一行 `px(10,9)`～`px(14,9)` 是对的。`tess-domain-quad` 不通过：`FAIL (2025 pixel(s) wrong)`，判定区里一个像素都没画上。两项都没有页错误；ARM64 与 x64 相同；每核线程栈实例数取 2048、4096、8192 时相同（同一核上只换实例数，不固定核号）；同一组的 `tess-domain-isoline` 通过（开发板实测） | 细分器内核按边取上下文的地址算错。预编译内核里取 `outsideTessFactorCtx[edge].<字段>` 的线程栈地址是运行时算的：NIR 中这段偏移是 64 位（`pack_64_2x32_split` 加 64 位 `ushr`），Bifrost 后端把这条 64 位右移编成按字节移位的 `RSHIFT_OR.v4i8`。`476 + edge × 4` 右移 2 位本该得 119、120、121，按字节移位得 55、56、57，乘 16 后读到线程栈里从未写过的槽，上下文的五个字段全是 0；写端是常量偏移，写进去的值因此看不到。详见[设计](design.md#VK-GTS-TESS-EDGECTX%20细分器内核按边取上下文) | 修法：三（四）条边的上下文各用一个具名变量，取用时按值赋给局部变量，读的偏移因此都是编译期常量，算法与取值不变 |

已排除与已知的事实：

| 项 | 结论 | 依据 |
|---|---|---|
| 线程栈的每核实例数 | 与画错无关：2048、4096、8192 三种下错像素个数与位置相同（同一核上只换实例数，不固定核号）；"硬件按每核 4096 个实例分区"的推断已撤回 | 三种设置的运行结果（开发板实测） |
| 错读的字段 | 外环上下文的五个字段全 0；内环上下文与 `numPointsForOutsideEdge[]` 这类 `int` 数组正常 | 汇编里上下文的写端是常量偏移（`STORE … offset:1904/1920/1936`，三条边各一处），读端是运行时计算的偏移；`int` 数组的动态读编成 32 位移位，地址对 |
| packed 线程栈的跨 16 字节限制 | 不是原因：两个内核编出的线程栈读写全是 32 位，没有跨 16 字节的访问 | 核对方法见[设计](design.md#VK-GTS-TESS-TLS%20细分器的线程栈) |
| 场景与判据 | 没有问题 | 在 CPU 上编译 `src/poly` 的细分器，按 `vkgeom` 的控制点与级别生成网格，按同一判据光栅化，错像素为 0；网格见[测试](testing.md#细分器输出快照的参照) |
| 出错的内核 | 三角形域与四边形域的两个细分器内核都错，等值线域内核对 | 前两个要按边取 `TESS_FACTOR_CONTEXT`，等值线域没有这份上下文 |

怎么查：

1. 设 `RK_VK_TESS_DIAG=2` 运行 `vkgeom.exe -tess -v`，取 `tess-domain-tri` 那一笔的 `panvk: tess dump #1`，写法见[设计](design.md#细分器输出快照)。
2. 命中本原因的快照有三个特征（开发板实测）：
   - 索引 0 起的 12 个以 `12 0 13` 开头，且第 6～17 个都是 0（参照以 `0 1 12 12 1 13` 开头）；
   - 外环 12 个域点塌成端点：只有 `(0,1)`、`(0.5,0)`、`(1,0)` 三种取值（参照里每条边 5 等分）；
   - 输出绘制参数、计数、坐标分配表与 heap `bottom` 与参照相同。
3. 与参照逐值比到内环：内环与中心的域点 12～18 相同而外环 0～11 不同，说明只有按边下标的上下文读错，不是场景、分配或索引取值的问题。
4. 核对汇编：按[设计](design.md#VK-GTS-TESS-EDGECTX%20细分器内核按边取上下文)的方法重编 `mesa/pregen/libpan_v10.spv`，数 `RSHIFT_OR.v4i8` 的条数：为 0 时上下文的地址都是编译期常量，按数组下标取用时这两个内核分别是 24 条与 68 条。

## 读域点坐标的页错误

| 现象 | 原因 | 处理 |
|---|---|---|
| `vkgeom -tess` 在第 4 项 `tess-point-equal`（四边形域，级别 5.4 按等距间隔取 6 段，多边形模式 `POINT` 按填充画）设备丢失：`ERROR: vkWaitForFences -> VK_ERROR_DEVICE_LOST (-4) in step 'command pool + fence'`（`vkgeom` 的步骤名沿用上一个）。内核日志：`E vm: unhandled page fault in AS6 (vm 280) at va 00000009fb311100: status 050002c1 (exception 0xc1, access 2, slave, source 0x0500)`，随后 `W sched: CS_FAULT group 4104 CSG 7 CS 0: exception 0x48 data 0x10 info 0x0`、`CS_FATAL … CS 1: exception 0x48 data 0x0 info 0xbfdf000`、`CS_FATAL … CS 2: exception 0x48 … info 0xbfdf010`、`CS 1` 与 `CS 2` 各一条 `CS_FAULT … exception 0xf`。ARM64 与 x64、每核线程栈实例数 2048/4096/8192 下地址都是 `0x9FB311100`（开发板实测） | 这一笔的索引缓冲里前半段是前几笔留下的旧数据，域着色器把旧域点当成索引。四边形域的外环（ring 1）因「三角形域少画，四边形域画不出」的原因一个三角形都没写，索引 0～119 保持 heap 上的旧值：逐值等于同一块 heap 上 `#3`（等值线）的 32 个索引与 20 个域点、`#2`（四边形域级别 4）的索引 72～95 与前 12 个域点。其中 `0x10000` 是 `#3` 第 5 个域点的 u = 1.0（16.16）。补丁号 8（`0x10000 ÷ 8192`）越过只有一项的坐标分配表，读到紧跟其后的 `poly_tess_params` 第一个字 `0xFFFE2220`（heap 描述符地址 `0x1FFFE2220` 的低 32 位），读坐标的地址因此是 heap 起点 `0x1FB400000` + `0xFFFE2220` × 8 = `0x9FB311100` [推断，下标与分配表偏移按开发板上的快照逐值核对] | 「三角形域少画，四边形域画不出」的修法同时解决本项：外环写出它该写的 120 个索引，这一笔的 216 个索引全部由本笔写出 |

读这类页错误时注意：

- 索引缓冲在 heap 上不逐笔清零：每笔绘制只把 heap 的已用量清零，同一命令缓冲里前几笔的索引与域点还留在 heap 上。本笔写得比前一笔少时，前段留着旧值、后段是本笔写的。解读快照时先看索引值是否超过本笔的域点数：点数 = 分配表相邻两项之差，末项到计数是最后一段。
- `exception 0x48` 是 `CS_BUS_FAULT`（命令流总线错误），`0x0f` 是 `CS_RES_TERM`（资源终止），`0xc1` 是 `TRANSLATION_FAULT_1` [参考: linux/panthor/panthor_device.h:434、:439、:458]。`src/panfrost/` 里没有异常码表。顶点/分块命令流（CS 0）上的着色器读到未映射的地址时，这条流报 `CS_BUS_FAULT`，另两条流随整组被杀，报 `CS_FATAL` 与 `CS_RES_TERM`；`CS_BUS_FAULT` 本身不说明是命令流自己读的，见[几何着色器模拟的排障](../geometry/troubleshooting.md)。
- 出错地址高 32 位大于 2、低 32 位落在 heap 附近时，先按"heap 起点 + 下标 × 8"倒推下标，再与 `tess diag` 行的地址比。单测 `panvk_tess_dump` 用开发板上的这组地址核对了两条可能来路：坐标分配表被写成描述符地址的低 32 位，或索引是 `0x10000`、补丁号越过分配表读到 `poly_tess_params` 首字。开发板上的实际情形是后者。
- 高 32 位是 2、地址比线程栈块的末尾高时，是读线程栈越界，按[设计](design.md#读线程栈的页错误)换算。
- 只有一个补丁时细分器只有一个工作组，它落在哪个着色核上不固定。比较线程栈相关的设置时用 `pan_compute_core_mask` 固定核号，见[设计](design.md#核实每核实例数（已撤回）)。

## 点模式按填充画

| 现象 | 原因 | 处理 |
|---|---|---|
| `vkgeom -tess` 的三笔点模式不通过：`tess-point-equal` 报 `level 5.4: 48 column(s) and 48 row(s) are coloured, want 7 and 7`（48 列 48 行是补丁方块 8.5～56.5 的整幅填充色，want 是每边的段数加 1），`frac-even`、`frac-odd` 同形。日志里每次绘制有一行 `panvk: draw on command buffer … with polygon mode 2, topology 10 and primitive 4 drawn filled: the pipeline has a tessellation evaluation shader`（polygon mode 2 是 `POINT`，topology 10 是 `PATCH_LIST`，primitive 4 是细分输出的三角形）。没有页错误（开发板实测，ARM64 与 x64 相同） | 多边形模式的选路把"管线里有域着色器"当成选不了路，按填充画（撤回前的那一类原因）。多边形模式几何着色器能沿细分接几何链运行：几何链的输入图元本来就是细分器生成的三角形（不是应用的补丁列表），逐顶点输入是域着色器软件变体写出的输出；屏幕朝向在几何段里按域着色器写出的位置现算，细分器已经运行完——原来"细分生成图元的屏幕朝向要等细分器算完才知道"在计算路径上天然满足 | 选路抽成纯函数 `panvk_polygon_mode_route`（`panvk_polygon_mode_gs.h`），细分输出是三角形时键取域着色器（输出位与裁剪、剔除距离个数都取域着色器）。域着色器因此在应用打开 `fillModeNonSolid` 时也要编一份软件变体（多边形模式是绘制时的动态状态，管线编译时不知道；判据 `panvk_tes_sw_variant_needed` 加了这个标志）。等值线域与点模式细分的输出是线与点，多边形模式对它们不起作用，仍按原来的方式画，不进选路 |

怎么查：

1. 画面是整幅补丁色、不是按点分布时，看驱动日志的 `drawn filled:` 一行，它写出了这次按填充画的原因。按填充画的原因只剩两类（以 `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_route` 为准）：绑了应用几何着色器、它输出三角形带却没有多边形模式变体；多视图渲染通道。流输出与带邻接的拓扑不再按填充画。绑了应用几何着色器且有变体的绘制不按填充画：绑定换成它的多边形模式变体；原因是 `the bound application geometry shader has no polygon mode variant` 时，查编译时的 `gets no polygon mode … variant` 一行（几何着色器写多条顶点流、没写位置或输出槽偏移不是常量）。
2. 细分输出图元看 `tess_gs_input_prim` 的取法：点模式细分（域着色器声明 `point_mode`）是点、等值线域是线、其余是三角形；只有三角形那类才进多边形模式选路。
3. 选路结论的离线核对在 `panvk_polygon_mode_gs` 单测的 `test_route`，输入是板上这几笔的管线状态（见[测试](testing.md#离线单测)）。

## 域原点两个方向都剔除

| 现象 | 原因 | 处理 |
|---|---|---|
| `vkgeom -tess` 的 `tess-winding-lower-left` 报 `the patch is culled with both domain origins (UPPER_LEFT culled, LOWER_LEFT culled): the winding does not follow the domain origin`。同一管线只把域原点从 `UPPER_LEFT` 换成 `LOWER_LEFT`，画面都是整幅清屏；没有页错误（开发板实测） | 光栅路径没有按声明的绕向输出三角形：细分器生成的三角形在域空间里朝向固定，域原点只改绕向的解释、不改域坐标，而 rast 路径既没有换索引也没有翻正面判法，两次绘制的屏幕朝向相同，开背面剔除后两次同样被剔 | 绕向取"声明的绕向与域原点异或"（`panvk_tess_winding_swap`，也就是 `poly_tess_params::ccw`）：细分接几何链由 `poly_load_tes_index` 换三角形的第 2、3 个索引，光栅路径由 `prepare_dcd` 翻 DCD 的 `front_face_ccw`。两条路用同一个值，只翻一次。见[设计](design.md)的"域原点与绕向"一节。同一原因也让 `dEQP-VK.tessellation.winding.*` 的 `ccw` 变体全部失败：声明 `ccw` 画出的朝向与声明 `cw` 相同 |

怎么查：两笔绘制只差域原点或声明的绕向而剔除结论相同（或都可见）时，先看 `panvk_tess_fill_direct_params` 填的 `ccw` 是不是"声明的绕向异或域原点"，再看光栅路径的 DCD `front_face_ccw` 有没有按它翻（`csf/panvk_vX_cmd_draw.c` 的 `prepare_dcd`）。绑了几何阶段（应用的或内部的）时索引次序已经由 `poly_load_tes_index` 换过，DCD 不再翻；两处都翻会让绕向翻回去。取值在单测 `panvk_cmd_gs_params` 的 `test_tess_winding_swap` 与 `test_tess_winding_board` 里按板上输入核对。

## 细分加流输出什么都不捕获

| 现象 | 原因 | 处理 |
|---|---|---|
| `vkgeom -tess` 的 `tess-xfb` 报 `query wrote 0 needed 0, want 16 and 16`，之后 32 个顶点逐个报 `x is -777.000000`（哨兵值，缓冲没被写过），合计 72 项不对；画面本身因为管线关掉光栅化不判。没有页错误，没有丢弃绘制的日志（开发板实测） | 编译域着色器时没有把 NIR 的 `xfb_info` 存进 `panvk_shader`：顶点着色器存了流输出信息与步长，域着色器只存了裁剪与剔除距离个数。`cmd_gs_bind_passthrough` 见 `tes->xfb_info` 为 NULL，把它当成没有流输出，直通几何着色器绑不上，绘制走纯细分的硬件路径——流输出缓冲与流输出查询什么都不写。域着色器的软件变体倒是编了（判据用的是 NIR 的 `xfb_info`），只是绑定选路读不到 | 域着色器编译时把 `nir->xfb_info` 与各缓冲步长存进 `panvk_shader`（与顶点着色器同一做法，`panvk_vX_shader_variants.c` 的 `compile_variants_tes`）。绑上直通几何着色器后，捕获沿细分接几何链的 pre-GS 与流输出段运行，查询计数器在 `cmd_gs_prepare_gpu_params` 里接上 |

怎么查：

1. 流输出缓冲全是哨兵、查询两个计数都是 0 时，先看这次绘制绑没绑直通几何着色器：几何链的派发（pre-GS、主 GS）都在顶点/分块命令流上，绑上了才有捕获。
2. 没绑的原因在 `cmd_gs_bind_passthrough` 的三个条件：`tes->xfb_info`（编译时存的那份）、副作用选路、应用的几何着色器。`tes->xfb_info` 为 NULL 而域着色器的 SPIR-V 里带 `xfb_buffer`/`xfb_offset` 装饰时，就是编译时少存了这份信息。

## 打开转储诊断后点模式那一笔在地址 0 缺页

| 现象 | 原因 | 处理 |
|---|---|---|
| 设 `RK_VK_TESS_DIAG=2` 运行 `vkgeom -tess -v`，前三项通过，第 4 项 `tess-point-equal` 设备丢失：`ERROR: vkWaitForFences -> VK_ERROR_DEVICE_LOST (-4)`，`RESULT pass=3 fail=0 skip=0 exit=4`。内核日志：`E mmu: AS6 fault … addr=0000000000000000`、`E vm: unhandled page fault in AS6 (vm 23) at va 0000000000000000`，随后三条流各一行 `W sched: CS_FATAL … exception 0x48 …`。不设诊断时同一驱动 20 项全过，内核日志没有错误（开发板实测） | 这一笔是多边形模式 `POINT` 的细分，走细分接几何着色器：细分链的六段地址由细分链的参数上传备好，但派发链只把 `poly_tess_params` 与两个补丁数转交给了 `cmd_tess_launch_chain`，其余五段（poly heap 描述符、输出绘制参数、计数、坐标分配表、heap 起点）在本地重建的结构里是 0。转储于是从地址 0 读第一段（poly heap 描述符），顶点/分块命令流读到未映射的地址，整组被杀。前三项的绘制走纯细分路径，六段地址是整份传下来的，所以只有这一笔出事 | 整份传：`panvk_gs_draw_addrs` 里存细分链的 `panvk_tess_draw_addrs`，`cmd_gs_prepare_gpu_params` 填、`cmd_gs_launch_chain` 原样交给 `cmd_tess_launch_chain`。另外转储先按六段来源判一次，缺一段就一段拷贝都不发，只写一行 `panvk: tess dump #<序号> … skipped: the <段> address is 0`：诊断开关的副作用不能把画面一起丢掉 |

怎么查：

1. 转储在地址 0 缺页、而不设 `RK_VK_TESS_DIAG` 时同一项通过，说明问题在转储的拷贝来源，不在细分器或域着色器。看那一笔绑没绑几何阶段：绑了（细分接几何链）就是地址没有整份传，没绑才是参数上传本身出了问题。
2. 日志里有 `skipped: the <段> address is 0` 一行时，写出的段就是没传过来的那一段；按[设计](design.md#细分器输出快照)的次序，第一个缺的就是它。
3. 快照拷出来但内容不对（不是地址 0 缺页）时按「读域点坐标的页错误」与[设计](design.md#细分器输出快照)逐值读，那种情形与本条不是一回事。

## 点模式的域着色器写点大小又写存储缓冲时进程中止（NIR 位宽断言）

| 现象 | 原因 | 处理 |
|---|---|---|
| `dEQP-VK.tessellation.*` 的 105 条用例在建设管线或第一次绘制时进程退出，退出码 `-1073740791`（`0xC0000409`，`abort`），标准错误最后一行都是 `Assertion failed: src_bit_size == bit_size, file ../../src/mesa-b/src/compiler/nir/nir_builder.c, line 98`。触发的是声明 `point_mode`、自己写 `gl_PointSize = 1.0f`、又写存储缓冲的域着色器（`tesscoord.*` 用例里那份 `tese_point_size`；`invariance.tess_coord_component_range.*`、`primitive_discard.*_point_mode*` 等同形，清单见开发板证据的 `caselists/vk-gts-t17-crash.txt`）。没有页错误（开发板实测）。写 `gl_PointSize` 的顶点着色器走内部几何着色器时是同一个断言，见[几何着色器模拟的排障](../geometry/troubleshooting.md#13-写点大小的着色器走内部几何着色器时进程中止nir-位宽断言) | 域着色器写内存，驱动为它多编一份软件变体，并在细分链之后绑内部直通几何着色器。软件变体把应用写的 `gl_PointSize` 按 32 位浮点写进顶点输出缓冲，而硬件变体的 varying 输出表把这一槽记成 `R16F`（后端把点大小收窄成 f16）。直通几何着色器按硬件变体的这张表算 16 位槽掩码，键里因此含点大小，生成器与 rast 段都把点大小按 16 位搬、按 16 位写。随后后端对 VERTEX 阶段运行 `nir_lower_point_size`：它先用 32 位常量做 `fmax(psiz, 1.0)` 夹取、再转 f16，源已经是 16 位，`nir_fmax` 的两个源位宽不同，触发 `nir_builder.c` 第 98 行的断言。按 16 位搬还会读错值：缓冲里是 32 位浮点，只取得低半字 | 内部几何着色器的键里去掉点大小这一位（`panvk_poly_buffer_io16_slots`，`panvk_tess.h`），调用点在 `csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough` 与 `cmd_gs_bind_polygon_mode` 的域着色器分支。两种内部几何着色器把点大小按 32 位搬，rast 段按 32 位写，后端仍然夹取并收窄成 f16。另外 `pan_nir_move_point_size_after_outputs`（`src/panfrost/compiler/pan_nir_poly.h`） 在一个其它输出都没有时把点大小写的槽号取 0（原来取 1，varying 表的 0 号下标留空项）。见[设计](design.md#域着色器硬件变体) |

出问题的那份域着色器（点模式、不写位置、只写存储缓冲、**不写** `gl_PointSize`）本身不触发这条断言：

- 软件变体走 `poly_nir_lower_tes(seg, false)`，poly 只在硬件变体里补 `gl_PointSize` 那条写，所以软件变体一个顶点输出都没有；直通几何着色器的键按软件变体的 `outputs_written` 取输出位，键里不含点大小，掩码那一位不起作用。
- 硬件变体由 poly 补一条点大小写，`pan_nir_move_point_size_after_outputs`（`src/panfrost/compiler/pan_nir_poly.h`） 把它放到 0 号槽（没有其它输出时），后端按 32 位夹取再收窄，编得出来。

怎么查：

1. 标准错误只有这一行断言、没有页错误与 `CS_FAULT` 时，先看崩溃用例的域着色器：开发板证据的 `tess-nir/c*.qpa` 里同一个用例有两份域着色器，崩溃的是 `layout(..., point_mode) in;` 且 `main` 里写了 `gl_PointSize` 的那份（`tese_point_size`）；不写点大小的那份只写存储缓冲。
2. 断言出在 `nir_lower_point_size` 的 `nir_fmax`：源是 16 位、常量是 32 位。点大小在硬件变体里由后端收窄，任何在它之前把点大小收窄成 16 位的路径都会触发。细分链上这一处是内部几何着色器的 16 位槽掩码。
3. 离线复现与核对在单测 `panvk_passthrough_gs_test` 的 `test_point_size`：按域着色器硬件变体的 varying 表（点大小 `PIPE_FORMAT_R16_FLOAT`）算掩码，键里去掉点大小这一位后，直通几何着色器与 rast 段都按 32 位读写点大小，rast 段编得出来；不去掉时 `nir_lower_point_size` 触发同一条断言。两种键都运行：只含点大小（开发板上的实际键）与点大小加一般 varying（16 位槽照旧按 16 位）。`panvk_nir_lower_poly_test` 的 `test_tes_point_mode_no_outputs` 覆盖出问题的那份域着色器：点模式、一个顶点输出都没有、按开发板的形态（原子加取下标再写 `gl_TessCoord`）写存储缓冲，硬件与软件两个变体都编得出来，点大小写在 0 号槽、分量类型是 32 位浮点。`test_point_size_mask` 覆盖顶点着色器一侧：按开发板 `vkf2-rep/c5`（写点大小、带邻接、没有几何着色器）与 `c1`（写点大小、写内存）的着色器编出硬件变体，取编译后的 varying 表，掩码里去掉点大小后两种内部几何着色器的 rast 段都按 32 位写点大小、编得出来；不去掉时中止。

## 一次绘制多个补丁时域坐标不同

一致性测试 `dEQP-VK.tessellation.invariance.*` 里与补丁数有关的几组失败，原文有两种：

```
Failure: tessellation coordinates differ between two primitives drawn in one draw call
Failure: the set of mirrored edges isn't equal to the set of non-mirrored edges (ignoring endpoints and possible middle)
```

第二种的 `Note` 里能直接看出多出来的顶点：

```
Note: non-mirrored vertices:
{ (0, 0, 0) }
mirrored vertices:
{  }
```

`(0, 0, 0)` 不是合法的三角形域坐标（`gl_TessCoord.z` 是 `1 - y - x`），因此它是几何着色器读到的一行没写过的顶点输出。四边形域的坐标集合看不出差别（(0,0,0) 与 (0,0) 角点重合），但按图元比较的用例（`primitive_set` 一类）仍会多一个图元，因此仍然失败：`primitive_set.quads_equal_spacing_ccw/_cw`、`triangle_set`、`inner_triangle_set`、`outer_triangle_set` 的 `quads_equal_spacing` 在开发板上都失败，失败原文与三角形域相同（`Invalid set of primitives`、`tessellation coordinates differ between two primitives drawn in one draw call`）。点模式也不是一律通过：开发板上 `primitive_set.triangles_*_point_mode` 失败，`primitive_set.quads_equal_spacing_*_point_mode` 通过；等值线域的用例通过。

**原因**。多出来的空记录来自 rast 段重复执行应用的写：修正前 poly 把应用的存储缓冲写与图像写从几何着色器的主段挪到 rast 段执行，rast 为每个输出顶点重新运行一次几何着色器，还会为索引缓冲里的填充槽（动态形状，填充槽的值是 `-1`）或 IDVS 的 fence 顶点（静态形状）运行；越界调用仍然白占一个原子号，应用把这个号当作存储缓冲的下标，那条写却被网格条件挡掉，于是缓冲里留下一条永远不写的空记录（全 0）。

**修法**。现在应用的写只在主 GS 执行一遍：主 GS 是计算作业，每次调用执行一遍，越界线程由 `panvk_nir_guard_poly_threads` 按几何参数里的网格挡掉；rast 段与 count 段里应用的写由 poly 去掉（`src/poly/nir/poly_nir_lower_gs.c` 的 `strip_rast_app_writes` 与 `strip_app_side_effects`），rast 段里结果被用到的原子把结果换成 0（越界调用不发出图元，这个 0 不会被任何有效输出读取），不再为写内存的着色器补占位图元（dummy）。单测 `panvk_nir_lower_poly` 的 `test_gs_writes_in_main_only` 覆盖动态与三种静态形状：核对应用的存储与原子都留在主 GS 里、且都包在越界线程条件里，rast 段一条内存写都不剩，主 GS 二进制不为空。

**查法**。先排除细分器一侧：单测 `panvk_tess_dump` 的 `test_two_patches` 用 CPU 参照核对两个补丁的域坐标逐个相同。剩下就只看几何链：`RK_VK_TESS_DIAG=2` 的 `tess dump` 行核对索引缓冲里只有本笔写出的值，再把几何着色器改成同时写 `gl_PrimitiveID` 与 `gl_TessCoord`，看多出来那条图元的 `gl_PrimitiveID` 与 `numPrimitives` 是否比参考值大。

## 整卡超时（TDR 复位）

`dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug` 单独运行时记 `Fail`。内核日志里没有 `CS_FAULT`，而是整卡超时与引擎复位（开发板实测，`vk-one/t18b-klog.txt`）：

```
[28333.708867] W sched: engine-reset group 9130 off slot (was suspended): culprit (in-flight 3, held 1, terminate 0)
[28333.708890] I tdr: engine reset: retire table flushed (0 entries), last completed 24372859 -> 24372860 (submitted 24372860), preempt request, waits and the deferred cut withdrawn, PreemptGen 8
[28333.708900] I tdr: ResetEngine node 0: fences last completed 24372859, last submitted 24372860, last aborted 24372860, engine reset count 2
[28333.708907] W tdr: ResetEngine node 0: done in 81 us: 1 group(s) terminated, last aborted fence 24372860 (completed 24372859), firmware kept running
[28334.003428] I sched: group 9130 killed (destroyed 1 timedout 1 fatal_queues 00000000)
```

复位之后进程在销毁管线缓存时断言退出，标准错误末尾是这一行（不是内核日志）：

```
Assertion failed: cache->object_cache->entries == 0, file ../../src/mesa-b/src/vulkan/runtime/vk_pipeline_cache.c, line 680
```

复位之前同一组有 `sched: stall kick ... queue 0 no progress for 375 ms` 与 `1383 ms` 两行；队列 0 是顶点/分块子队列，细分链的各段都发在这条子队列上。管线缓存的断言是复位之后的连带结果，不是原因。

**原因**。这个用例的实例数是 524288（开发板实测），超过 `maxComputeWorkGroupCount` 的 65535。细分链的软件顶点着色器与外壳着色器都把实例数放在派发网格的 y 维（（顶点数，实例数，1）与（每实例补丁数，实例数，1）），网格越界后超过 65535 的那一部分实例不运行：外壳着色器没有为其余补丁写细分级别，细分器读到未初始化的级别，`(uint)ceil(级别)` 取到异常值，循环几乎不结束，整卡超时。

**修法**。实例数超过 65535 时，外壳着色器把网格折成 y、z 两维、按同一算式还原实例号并挡掉最后一层多出来的工作组；软件顶点着色器按实例分成几次派发。见[派发网格的实例数上限](design.md#VK-GTS-TESS-GRID%20派发网格的实例数上限)。

**查法**。内核日志没有 `CS_FAULT`、只有 `tdr: ResetEngine` 时，先算这一笔的实例数：`RK_VK_TESS_DIAG=1` 的 `tess diag` 行给出顶点数、实例数与补丁数，实例数超过 65535 就看派发网格。把实例数降到 65535 以下重新运行，通过即说明是网格越界。

## 实例数不超过 65535 的普通绘制也画错（派发网格的还原式）

**现象**。开发板上 `vkgeom -tess` 两个架构都是 `RESULT pass=6 fail=15`；`vkgfx` 8 项过 6 项，`io16poly` 判的 32 个像素全错、`io16store` 3783 个里错 1830 个。带像素判据的细分用例整片清屏（`tess-domain-tri` 1012 个像素错、`tess-domain-quad` 2025 个，取到的都是清屏色），点模式的行与列一个都没有；只判计数的 `tess-level-clamp`、`tess-stats` 通过。普通顶点加片元的绘制（`vkgfx` 的 clear、triangle、vbo+ibo+push、depth、texture、resubmit 六项）不受影响。

**二分方法**。同一个探针在会话 1 里设 `VK_DRIVER_FILES`，把 `mesa\build\vk-fix-arm64` 在各次改动之后编出的 ARM64 驱动依次载入运行（开发板实测，`p56/p56-vkbis.log` 与 `p56/vkbis-*.txt`）：前面几次改动的驱动 `vkgeom -tess` 21/21、`vkgfx` 8/8，到一次改动之后掉到 6/21 与 6/8，其后编出的驱动都停在这个数。那一次改动只有派发网格的折法与三个还原点。

**原因**。派发网格折法的改动让软件顶点着色器、几何链各段与外壳着色器都按 `实例号 = 工作组号的 y + 工作组号的 z × 65535` 还原，并按"实例号不小于实例数"整段返回；实例数不超过 65535 时驱动写的网格与不折时逐值相同（y 维是实例数、z 维是 1），差别只在还原式与挡法上。开发板上能证的是：带像素判据的细分用例整片清屏（取到的都是清屏色），而只判计数的 `tess-level-clamp`、`tess-stats` 通过。这两项读数不能区分空值来自"调用被整段挡掉"还是"按越界的实例号写到别处"，需要开发板补取读数；说明里"z 维是 1 时工作组号的 z 是 0、还原式就是原来的 y"的推断与现场不符。现场与[实例数超过 65535 的细分绘制整幅清屏](#实例数超过%2065535%20的细分绘制整幅清屏)的原因相符：软件顶点着色器按 VERTEX 阶段编，工作组号的寄存器在这个阶段不是工作组号，它读到的 z 不是 0。

**修法**。两条还原式按逻辑实例数分：`poly_wg_unfold_y` 收第三个参数（逻辑实例数），外壳着色器用 `nr_patches` 与 `patches_per_instance` 的 64 位比较判断有没有折（32 位乘在每实例补丁数 ≥ 65538 时回绕）。没有折时选中的是只有工作组号的 y 的那一式，z 项被选择丢弃、不参与结果，结果与不折时相同；折过时仍按 y、z 两维还原并挡掉最后一层，见[派发网格的实例数上限](design.md#VK-GTS-TESS-GRID%20派发网格的实例数上限)。“折过”的判断量：软件顶点着色器与几何链是 `grid[1] > 65535`，外壳着色器是 `nr_patches > 65535 × patches_per_instance`。单测 `panvk_cmd_gs_params` 的 `test_wg_grid_restore` 把驱动写的派发网格与着色器的还原式放在一起核对（直接绘制与间接绘制各一组，实例数 1、3、65535、65536，按段分开填派发 x 维与每实例数量，另加开发板上 `vkgeom`、`vkgfx` 实际收到的几笔）；`panvk_nir_lower_poly_test` 的 `test_wg_z_ignored_sw_vs`、`test_wg_z_ignored_tcs`、`test_wg_z_ignored_gs` 按三处还原点各降一遍程序，把工作组号的 z 代成 1，核对全局访问的地址与 z=0 时逐项相同；`test_wg_fold_restores_instances` 核对实例数 65536 时折过的还原式。

软件顶点着色器现在不读工作组号、按实例分次派发（见「实例数超过 65535 的细分绘制整幅清屏」），上面的还原式与判断量只用于外壳着色器与几何链的计数段、主段。

**查法**。看到"细分与几何链的普通绘制整片清屏、普通顶点加片元的绘制正常"时，先看派发网格的 z 维与着色器的还原式：实例数不超过 65535 时网格的 z 维是 1，还原式里的 z 项应被选择丢弃、不参与结果（生成的程序里仍有这条乘加与选择），结果与不折时相同。`RK_VK_TESS_DIAG=1` 的 `tess diag` 行给出这一笔的实例数与补丁数，与派发网格的三个维对照。

## 同一进程连续运行很多用例之后偶发画错或进程退出

**现象**。两条细分用例单独运行都通过，只在一个进程里排在很多用例之后运行时各出过一次问题（开发板实测）：

| 用例 | 运行方式 | 结果 |
|---|---|---|
| `dEQP-VK.tessellation.shader_input_output.barrier` | 细分全组 1,103 条在一个进程里运行 | `Image comparison failed: difference = 7227.23, threshold = 0.002` |
| `dEQP-VK.tessellation.invariance.outer_edge_division.triangles_fractional_even_spacing` | 342 条的清单在一个进程里运行，这条排第 186 | 进程中途退出，没有结果行；日志停在 `Testing with outer tessellation level 1.9 for the u=0 edge` 一轮，标准错误没有断言或异常行 |

**复现方法**。`tools/cts/run-deqp-vk.ps1` 按 `-BatchSize` 切批，清单条数不超过一批时只有一个进程，`-Jobs` 再大也一样。要复现“长序列之后”，就让整份清单落在一批里；要对照“单独运行”，用 `-Jobs 1 -BatchSize 1`。

**第一条的原因：外壳着色器的 `barrier()` 被去掉**。这条用例的外壳着色器输出补丁 32 个控制点，六条 `barrier()` 把各调用对补丁输出与逐顶点输出的读写分成七段，每一段读到的必须是所有调用在上一段写完的值；域着色器用这些输出算位置，读早了整条曲线都变。外壳着色器编成计算程序后调用是同一个工作组里的线程，屏障去掉时线程之间没有任何同步：同一个程序大多数时候各线程推进得差不多、画对，GPU 上有别的负载打乱调度时画错 [推断]。屏障降成工作组范围的屏障、编成 `BARRIER` 指令，见[设计](design.md#外壳着色器)。

查法：设 `PANVK_TEST_DUMP_ASM=1` 运行离线单测 `panvk_nir_lower_poly_test`，`=== asm tesc barrier ===` 一段里应有 6 条 `BARRIER.slot7.wait`。外壳着色器写了 `barrier()`、输出补丁多于 1 个控制点，而编出的程序里没有 `BARRIER` 时，就是这个问题。

**已排除的原因**。这两条都查过设备级共享的状态，下面三项与它们无关：

| 项 | 结论 | 依据 |
|---|---|---|
| poly heap 上的块被之后的分配覆盖 | 不会 | 分块之前都先等顶点/分块子队列的全部 iter 槽，见[设计](design.md#heap%20上数据的生命周期) |
| 线程栈块太小或被提前释放 | 不会 | 命令池的共用块小于这次要的大小时换一块更大的，旧块由仍引用它的命令缓冲保活（`get_shared_tls`） |
| 内部几何着色器缓存取错着色器 | 不会 | 两张表的比较函数都比较整个键，不只比较散列 |

**第二条：原因没有查明**。进程没有留下原因，电脑上不能复现。用例每次绘制都新建一条管线、重录同一个命令缓冲、提交并等待、读回几何着色器写的存储缓冲，一条用例几百次。读回时它按几何着色器用原子加写的计数读缓冲，不设上限：计数被写得过大时，越界读的是测试程序自己。

**崩溃诊断**。设 `RK_VK_CRASH_DIAG=1` 时，驱动在建第一个实例时登记一个向量化异常处理器与 `abort()` 的处理器，标准错误先写一行 `panvk: crash diag: enabled by RK_VK_CRASH_DIAG=1`。之后进程里的致命异常（访问违例、页内错误、栈溢出、非法指令、除零、数组越界、对齐错误、堆损坏）与 `abort()` 各写一行，只写前 4 次：

```
MESA: error: panvk: crash diag: exception 0xC0000005 (write of address 0x0000000000000010) in thread 44556 at <模块名>+0x25e0; stack: <模块名>+0x25e0 <- <模块名>+0x1caa <- ...
MESA: error: panvk: crash diag: abort() in thread 44556; stack: <模块名>+0x... <- ...
```

读法：

| 行里的内容 | 含义 |
|---|---|
| `exception 0x…` | 异常码。`0xC0000005` 是访问违例，括号里是读、写或执行与目标地址 |
| `at <模块名>+0x<偏移>` | 出错指令所在的模块与模块内偏移。是 `vulkan_panfrost.dll` 时用同一次构建的 `.pdb` 把偏移对到函数；是测试程序自己时看读写的地址与它刚读回的缓冲 |
| `stack:` | 调用栈，由内向外，每帧是模块名与偏移，最多 16 帧。栈溢出时不写调用栈 |

处理器只写这一行，不处理异常：异常仍然交给后面的处理器，进程仍然按原来的方式退出。应用自己接住的访问违例也会写出来，因此这个开关不作缺省。以 `0xC0000409` 退出（快速失败）的进程不经过异常处理器，只有先调了 `abort()` 的才有 `abort()` 那一行。C++ 异常不写。

## 实例数超过 65535 的细分绘制整幅清屏

**现象**。`dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug` 单独运行记 `Fail`（开发板实测）：

```
Line 132: Probe failed at: 0, 0
  Expected: 128.000000, 255.000000, 128.000000, 255.000000
  Actual: 0.000000, 0.000000, 0.000000, 255.000000
Probe failed in 16384 pixels
```

128×128 的画面整幅是清屏色。内核日志没有 `tdr:`、`CS_FAULT` 与页错误，这次提交约 0.27 秒就完成。用例一次绘制 524288 个实例，每实例一个 4 控制点的补丁；顶点着色器把 `gl_InstanceIndex` 交给外壳着色器，外壳着色器按它给八分之一的补丁级别 1、其余级别 0。

**不是 heap 放不下**。这一笔在 heap 上只用 3,670,016 字节，算法见[设计](design.md#一笔直接绘制的用量)。内核日志里这次运行的分配与按公式计算的各块逐项相同：64 MiB 的 heap、50,335,744 字节（按页取整）的外壳输出缓冲等四块、100,663,296 字节的顶点输出缓冲，都建出并映射了。

**原因**。软件顶点着色器在实例数超过 65535 时按“线程 y + 工作组号的 z × 65535”还原实例号。它按 VERTEX 阶段编、由 `RUN_COMPUTE` 执行，工作组号的寄存器在这个阶段不是工作组号，还原出的实例号不小于实例数，整段被挡掉：顶点输出缓冲没有人写，外壳着色器读到的实例号全是 0，全部补丁的级别都是 0，细分器一个索引都不出 [推断]。依据见[几何着色器模拟的设计](../geometry/design.md)“VK-GTS-GEOM-SWVS 软件顶点着色器”一节的“实例数超过 65535”。

**修法**。软件顶点着色器不读工作组号：实例数超过 65535 的直接绘制按实例分成几次派发，每次不超过 65535 个实例，实例基数写在各自的推常量里。

**查法**。

| 步骤 | 看什么 |
|---|---|
| 设 `RK_VK_TESS_DIAG=1` 运行 | `panvk: sw vs diag:` 一行写派发次数，524288 个实例是 9 次；`panvk: tess diag:` 一行给各块的地址与大小，与内核日志的分配对照 |
| 设 `RK_VK_TESS_DIAG=2` 运行 | `panvk: tess dump` 里输出绘制参数的第 1 个数是索引总数，这条用例应是 393216。是 0 说明外壳着色器读到的实例号不对，查软件顶点着色器；数对而画面不对，查外壳着色器折过的网格与 rast |
| 运行 `vkgeom -tess` 的 `tess-instances-big` | 同样的 524288 个实例，外壳着色器没有 `barrier()`。它通过而用例不过时，查 `barrier()` 的降低（「同一进程连续运行很多用例之后偶发画错或进程退出」） |
| 画面只缺一部分 | 用例里每 64 个实例画 8 格，一次派发 65535 个实例约对应 8192 格（128×128 画面上 16 行像素）；缺的是这样的整段时，换算是第几次派发 |

## 分次派发生效之后单独运行仍然超时

**现象**。「整卡超时（TDR 复位）」与「实例数超过 65535 的细分绘制整幅清屏」的修法都在之后，`dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug` 单独运行仍记 `Fail`：用例日志是 `Vulkan::Calling vkWaitForFences Fail (DEVICE_LOST)`，内核日志在提交之后约 2 s 有 `ddi: CollectDbgInfo reason 0x141` 与一次单引擎复位，没有页错误与 `CS_FAULT`（开发板实测）。4 个进程并行运行时同一条用例通过。

**原因**。用例的顶点着色器约有 6.04 亿次同址原子加，这一次提交在 GPU 的缺省频率下超过 Windows 的超时时间 `TdrDelay`（2 s）。这是已知限制，不改代码。算法、原文与判据见[测试](testing.md#单独运行超时的用例)。

**查法**。先确认是这一限制而不是「整卡超时（TDR 复位）」或「实例数超过 65535 的细分绘制整幅清屏」的问题：设 `RK_VK_TESS_DIAG=1` 运行，`panvk: sw vs diag:` 一行写 9 次派发；探针 `vkgeom -tess` 的 `tess-instances-big` 通过；并行一遍里这条用例通过。三项都符合时不再查。
