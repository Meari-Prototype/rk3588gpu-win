# 线框与点填充的测试

本文件写 `vkgeom -raster` 组里多边形模式 LINE 与 POINT 的六个用例，以及模块的离线单测。模块的做法与限制见 [README.md](README.md)，算式见 [design.md](design.md)。

## 离线单测

`panvk_polygon_mode_gs`（`src/panfrost/vulkan/tests/panvk_polygon_mode_gs_test.c`，meson 注册为 `panvk_polygon_mode_gs`）直接在 NIR 上生成多边形模式几何着色器，走驱动同序的降低拆成四段，按 v10 各编一遍：

- LINE 与 POINT 各生成一遍；输出位取"只有位置"与"位置加普通 varying、点大小、视口号、裁剪与剔除距离（5+3）"两组。这几遍里深度偏移的 sysval 留成运行时的读取，偏移的计算随四段一起编译。
- 四种剔除模式与两种正面方向按 SDK 头文件的取值（`vulkan_core.h` 的 `VkCullModeFlagBits`、`VkFrontFace`）作替身值各编一遍：`cullMode` 为 0（`NONE`）时剔除折成常数，没有 count 段；点模式这时 poly 的形状折成静态（主 GS 折空），线模式的形状仍是动态索引（读对调标志的那一段是运行时的分支，poly 只在发出图元的指令都在入口块时折成静态）。其余取值形状保持动态索引。运行时 sysval 不是常数，四种取值都走动态路径。
- 核对：输入图元三角形；输出图元线带（线模式缺省）、线段列表（对照做法，`PANVK_DEBUG` 含 `polygon_mode_line_list`）或点，顶点数 3 进 6、4 或 3 出，线模式两种做法各生成、编译一遍；剔除是运行时的取值时 poly 每个图元的索引槽数线段列表 9、线带 6、点 3；朝向输出占 `VARYING_SLOT_FACE`、每个输出顶点写一次；朝向算式用三个常数三角形钉值：屏幕上逆时针的顶点序是正面（1.0），顺时针的是背面（0.0），只把第 1 个顶点的 w 取负后朝向不变（w0 以平方出现、不进符号）；`cullMode` 与正面方向各读一次 sysval；POINT 模式点大小写 1.0 且不移动应用写的点大小；固定槽掩码在 `fillModeNonSolid` 打开时朝向槽与视口号、四个距离槽、一般 varying 的偏移互不相同，不打开时不加位；键的哈希与比较按字段区分。
- `test_hardware_cull_gate`：内部 GS 已剔除时，DCD 的正面与背面剔除都必须为 0；未绑定内部 GS 时，四种输入组合保持原值。真值表直接覆盖"只画一面"的硬件二次剔除路径。
- `test_hardware_depth_bias_gate`：绑定内部 GS 时 `DEPTH_STENCIL` 描述符的 `depth_bias_enable` 必须为 0，未绑定时保持应用的取值。
- `test_depth_bias_params`：深度偏移参数按深度附件格式的取法。D16 把 2^-16、两种 24 位格式把 2^-24 乘进常量项；D32F 与 D32F_S8 留原值并置"浮点深度"标志；没开偏移、没有深度附件、只有模板的格式四个参数全 0。
- `test_depth_bias`：深度偏移的数值。三角形位置、视口参数与偏移参数当常量代进，常数折叠后读每个输出顶点位置的四个分量，换成窗口深度与期望比，x、y、w 必须与输入位形相同。11 个用例：

  | 用例 | 输入 | 期望 |
  |---|---|---|
  | CTS `depth_bias_triangle_list_point`、`depth_bias_triangle_list_line`、`depth_bias_patch_list_tri_point` 三条的第二次绘制 | 深度 0.18，`BIAS constant -700.0 clamp 0.0 slope 0.0`，`D16_UNORM`，视口 100×100、深度 0～1（开发板实测：点模式两条在这组状态下失败）；细分一条取细分后的一个图元（两个角与重心） | 窗口深度 0.18 - 700 × 2^-16 = 0.169319；按 16 位量化后（11096）小于先画的 0.17（11141），与用例的深度比较 `less` 一致 |
  | 没开偏移 | 同上，`depthBiasEnable` 为假 | 深度的位形与输入相同 |
  | 斜率项 | 窗口 x 从 25 到 75、深度从 0.2 到 0.4 的三角形，斜率因子 2 | 每个顶点加 2 × 0.004 = 0.008 |
  | 视口深度范围 | 视口深度 0.25～0.75 | 窗口深度 0.34 - 700 × 2^-16 |
  | 夹持 | `depthBiasClamp` 为 -0.005 | 偏移是 -0.005 |
  | 24 位定点、浮点深度 | 常量因子 2^20 配 D24S8；2^22 配 D32F（0.18 的指数是 -3，`r` 是 2^-26） | 偏移都是 0.0625 |
  | 近平面内的夹持 | 深度 0.005 | 窗口深度是 0，不为负 |
  | w 不为 1 | 裁剪坐标乘 2 | 窗口深度与 w 为 1 时相同 |

  把生成器换回不加偏移的写法时，这一组有 47 项检查失败，例如 `D16 depth 11796 is not less than 11141`：后画的点仍是 0.18，深度比较通不过，与开发板上"探测点留着先画的颜色"是同一件事。

- `test_line_strip_order`：线带的输出顶点序。输入取开发板上失败的 CTS `dEQP-VK.rasterization.culling.back_triangle_strip_line` 的 6 个顶点：按用例的随机数算式重放出的 float32 裁剪坐标，位置的四个分量都按位形比较（窗口坐标约为 (227.242,133.858)、(108.957,143.908)、(86.555,186.332)、(39.323,223.358)、(51.459,113.239)、(175.161,242.830)）。三个输入顶点按 poly 的输入拓扑映射给，输入拓扑、图元号与 provoking vertex 约定当常量代进，常数折叠后核三样：输出位置的次序；每个输出顶点的属性取自位置所在的同一个输入顶点；朝向输出等于按读到的顶点序计算的值，带的 4 个三角形的朝向与开发板上的剔除结果（画第 0、1、3 个，剔第 2 个）一致。12 个用例：

  | 用例 | 读到的三个顶点 | 期望的线带 |
  |---|---|---|
  | 带，provoking vertex 取第一个，图元号 2（偶数） | v2 v3 v4 | v2 v3 v4 v2 |
  | 带，取第一个，图元号 1、3（奇数；图元号 3 是开发板上出错像素的那个三角形） | v1 v3 v2；v3 v5 v4 | v1 v2 v3 v1；v3 v4 v5 v3 |
  | 带，取最后一个，图元号 0（偶数） | v0 v1 v2 | v0 v1 v2 v0 |
  | 带，取最后一个，图元号 1、3（奇数） | v2 v1 v3；v4 v3 v5 | v1 v2 v3 v1；v3 v4 v5 v3 |
  | 列表，图元号 1，两种约定各一个 | v3 v4 v5 | v3 v4 v5 v3（不变） |
  | 扇，图元号 1，取第一个、取最后一个 | v2 v3 v0；v0 v2 v3 | v2 v3 v0 v2；v0 v2 v3 v0（不变） |
  | 点模式，带，图元号 3 | v3 v5 v4 | 三个点 v3 v5 v4（不变） |
  | 对调标志的开关为 0 的列表，图元号 3 | v3 v5 v4 | v3 v5 v4 v3（不读标志，按读到的顶点序） |

  另核线模式的生成器读输入拓扑、图元号、provoking vertex 约定、对调标志的开关与对调标志各一次，点模式不读；换回表两种约定各 3 项。把生成器换回按读到的顶点序出线的写法时，带的 4 个奇数号用例与"读三个运行时输入"共 33 项检查失败，例如 `strip, provoking first, odd triangle 3 (the board failure): output vertex 1 position[0] is 0.368445, want -0.597977 (vertex v4)`；带的偶数号、列表、扇、点模式与开关为 0 的列表在两种写法下都通过，它们的输出没有变。

  这一项与下一项对线模式各核两遍：缺省做法按表里的线带核，对照的线段列表按同一组边展开成三条线段核（表里的 `a b c a` 换成 `a b`、`b c`、`c a` 共 6 个输出顶点）。

- `test_unrolled_strip_order`：图元重启打开的索引三角形带。先用展开的 CPU 版（`src/poly/prim.h` 的 `poly_unroll_restart_swapped_cpu`）把一组带重启值的索引换成列表，核展开后的索引与每个图元的对调标志；再把每个展开出来的图元连同它的标志交给生成器（拓扑给三角形列表、图元号给展开后的序号），核线带的输出顶点序、属性的来源与朝向。期望的索引、标志与应用的顶点序都手写。顶点仍取上一项的 6 个。

  | 用例 | 索引（`R` 是重启值） | 展开后的索引 | 对调标志 | 期望的线带 |
  |---|---|---|---|---|
  | 带，provoking vertex 取第一个，16 位重启值 `0xFFFF` | `0 1 2 3 4 R 1 2 3 4 R R 0 1 R 1 3 5` | `0 1 2`、`1 3 2`、`2 3 4`、`1 2 3`、`2 4 3`、`1 3 5` | 0 1 0 0 1 0 | 每个三角形按应用的顶点序：`0 1 2 0`、`1 2 3 1`、`2 3 4 2`、`1 2 3 1`、`2 3 4 2`、`1 3 5 1` |
  | 带，取最后一个，32 位重启值 `0xFFFFFFFF` | 同上 | `0 1 2`、`2 1 3`、`2 3 4`、`1 2 3`、`3 2 4`、`1 3 5` | 0 1 0 0 1 0 | 同上 |
  | 带，点模式 | `0 1 2 3 R 2 3 4 5` | `0 1 2`、`1 3 2`、`2 3 4`、`3 5 4` | 0 1 0 1（驱动不存） | 三个点，按读到的顶点序 |
  | 列表 | `0 1 2 R 3 4 5 R 1` | `0 1 2`、`3 4 5` | 0 0（驱动不存） | 按读到的顶点序 |
  | 扇，取第一个 | `0 1 2 3 R 1 3 5` | `1 2 0`、`2 3 0`、`3 5 1` | 0 0 0（驱动不存） | 按读到的顶点序 |

  带的那一组索引分成四段：第一段 3 个三角形；第二段 2 个，展开后的序号是 3 与 4，段内是第 0 与第 1 个，序号 3 没有对调、序号 4 对调过；两个重启值之间的空段与只有 2 个索引的段不出图元；最后一段 1 个。另核三项：不存标志的展开与存标志的展开，索引逐个相同；存标志的四个条件缺一个都不存（没绑多边形模式几何着色器、点模式、没有图元重启、拓扑不是三角形带）；标志字节的地址。把生成器换回不读标志的写法时，两组带里对调过的图元（展开后的第 1、4 个）共 30 项检查失败，例如 `unrolled strip, provoking first, 16-bit restart index: unrolled primitive 4: output vertex 1 position[0] is -0.597977, want -0.692789 (vertex v3)`；没有对调的图元、点模式、列表与扇在两种写法下都通过。同一次运行里另有 6 项失败：线模式读对调标志的开关与标志各一次这 2 项，`cullMode` 为 0 的线模式形状是动态索引、主 GS 不空这 4 项。

  展开内核本体是 OpenCL C，用到子组投票，主机上不能运行；单测运行的是 CPU 版，它与内核共用逐图元的顶点映射（`poly_vertex_id_for_topology`）与对调标志的取值（`poly_tri_strip_prim_swapped`）。内核分配标志区与按地址写标志的那几行、几何着色器按地址读标志的那几行，由开发板判。

- `test_rast_strip_order`：拆段之后光栅化段交给硬件的线带。上面两项在拆段之前把输入拓扑与图元号代成常数，核的是生成器；这一项走完拆段，在光栅化段上求值。运行时的输入按一次绘制的实际内容给：顶点号取"图元号 × 4 + 线带里的第几个顶点"（动态索引形状下主段写进索引缓冲的值），顶点参数缓冲与几何参数缓冲由驱动填直接绘制用的 `panvk_gs_fill_direct_params` 填（6 个顶点、1 个实例；形状、每图元 6 个索引槽、数量缓冲 1 个字、不做前缀和取拆段的结果），顶点输出缓冲放上一项的 6 个顶点，provoking vertex 取第一个，对调标志的开关为 0；内存读取的地址折成常数后换成这三块内存里的内容，折到底后读位置输出，x、y、z、w 四个分量按位形比较。绘制取开发板上失败的那一次（开发板实测：6 个顶点的三角形带、非索引的直接绘制、`polygonMode` 为线、剔除背面、正面方向逆时针）。4 个用例，每个核线带的 4 个顶点：

  | 用例 | 期望的线带 |
  |---|---|
  | 带，图元号 0（偶数） | v0 v1 v2 v0 |
  | 带，图元号 1（奇数） | v1 v2 v3 v1 |
  | 带，图元号 3（奇数；开发板上出错像素的那个三角形） | v3 v4 v5 v3 |
  | 列表，图元号 1（同一个三角形，剔除正面时画出） | v3 v4 v5 v3 |

  带的图元号 3 与列表的图元号 1 另作对照：两组 4 个位置（共 16 个位形）逐位相同，边 v3—v4 两端是 `BF315A72 3F3EB77E 00000000 3F800000` 与 `BF1914F6 BDEC2F18 00000000 3F800000`，就是顶点着色器写的值。开发板实测：列表用例里这条边在第 116、125、134 行画在第 51、50、49 列，带用例里画在第 50、49、48 列；这一项说明差别不出在生成器、拆段与参数缓冲的内容上。把生成器的"换过没有"固定成假（按读到的顶点序出线）时，带的两个奇数号用例各有 2 项失败（线带的第 1、2 个顶点），例如 `rast order: strip, odd triangle 3 (the board failure): line strip vertex 1 (rast vertex id 13) is 3EBCA460 3F65A90A 00000000 3F800000, want v4 = BF1914F6 BDEC2F18 00000000 3F800000`（位形在输出里是小写），带与列表的对照也随之失败；偶数号与列表两种写法下都通过。

  这一项对两种线模式各核一遍：对照的线段列表顶点号取"图元号 × 8 + 第几个输出顶点"、6 个输出顶点，期望按同一组边展开；两种做法下带的图元 3 与列表的图元 1 都逐位相同，边 v3—v4 是前两个输出顶点。

- `test_rast_position_trace`：位置记录的诊断变体（见下文"位置记录"）。带的图元号 3 与列表的图元号 1 各按三种情形在光栅化段上求值：缺省的变体、诊断变体且这次绘制有记录缓冲、诊断变体但槽数为 0。核三样：三种情形交给硬件的位置逐位相同；有记录缓冲时光栅化段恰好写两次内存，地址是"记录缓冲 + 顶点号 × 32"与它之后 16 字节，内容是同一个位置与"标记、顶点号、实例号 0、0"；缺省的变体与槽数为 0 的绘制一次都不写。把记录写的槽地址算式改错（每槽按 16 字节算）时这一项有 8 项检查失败。
- `test_rast_line_list`：对照的线段列表在开发板失败的那次绘制上交给硬件的位置。带的图元 3 在光栅化段上的 6 个输出顶点依次是 v3 v4、v4 v5、v5 v3（顶点号 24～29），poly 的输出图元是 `MESA_PRIM_LINES`、每个图元 9 个索引槽；另核键的缺省值是线带、`polygon_mode_line_list` 一位改变键、每个输出顶点取三角形的哪个顶点（线段列表 `0 1 1 2 2 0`、线带 `0 1 2 0`）与每个图元占的顶点号个数（线段列表 8、线带与点 4）。
- `test_positions_format`：位置记录写进日志的一行。带的图元号 3 的 4 个槽核整行原文（见下文"位置记录"的预期原文）；槽里没有标记的顶点写 `not shaded`；点模式写 3 个顶点；缓冲不够长时不越界，返回值是完整的长度。
- `test_polygon_mode_variants`：`keep_last` 与 `shift_last` 两个对照变体按开发板实测的索引（带 4 个图元、第 2 个被剔除；列表 2 个图元、第 0 个被剔除，每个图元 6 个索引槽）改写。`keep_last` 下带只剩图元 3 的 `0c`～`0f`，列表不变；`shift_last` 下列表图元 1 变成 `0c 0d 0e 0f ffffffff ffffffff`，顶点偏移 -8，索引值加顶点偏移仍是 4～7。不适用的条件另含线段列表：`keep_last` 适用（每个图元 9 个槽），`shift_last` 不适用（按线带的索引写）；线段列表超过 10 个图元时超过 96 个字。另核不适用的条件各给出原因（五个变体各一遍，含只有一个图元、`keep` 的保留集合 `{0,3}` 超出两个图元的列表、保留集合为空）、开发板上的两次绘制都适用、不开变体时不改写。把加到索引上的数改成 4 时这一项有 2 项检查失败。
- `test_polygon_mode_order_variants`：判读用的三个对照变体与读回位置 FIFO 的纯函数。保留集合的解析（`0,3`、`1, 3`、`3`、`31` 接受，空串、只有逗号、字母、分号、`32`、`-1`、`999` 与没有设各给出原因）；`keep` 按开发板实测的带的索引保留 `{0,3}`、`{1,3}`、`{3}`，其余图元全是重启值、保留的图元不变，`{3}` 与 `keep_last` 逐字相同；`last_first` 把带改成 `0c 0d 0e 0f` 在前，其后依次是图元 0、1 与被剔除的图元 2，线段列表（每个图元 9 个槽）同样只改次序；`far_edge` 把关剔除之后的列表（图元 0 是 `00`～`03`，按主几何段的写法推出）改成图元 1 在前、图元 0 在后；写定值与重排的两类函数互不越界，只有 `shift_last` 改顶点偏移；说明一行的原文（如 `keep (primitives 0,3 of 4)`、`last_first (primitive order 3 0 1 2)`、`far_edge (culling off, primitive order 1 0)`）与截断时不越界；几位同时打开时的先后；位置 FIFO 的查找按 v4 的裁剪坐标（开发板实测 `BF1914F6 BDEC2F18`）换成的窗口坐标找到偏了 (-0.15, -0.02) 像素的那一处，不把只有 x 相近或含 NaN 的位置计入，按位形找到裁剪坐标的那一处，找到的个数全部计、下标只写前几个。

  把输出图元的缺省改成线段列表、并把 `last_first` 的次序改成不变时，这张单测有 825 项检查失败，其中这一项与 `test_rast_line_list` 的缺省值一项共 9 项，例如 `variant last_first: strip is 00000000 00000001 00000002 00000003 | …`。
- `test_line_list_indices`：主几何段写给光栅化段的索引与绘制模式。分槽与输出图元取自真实的生成与拆段，索引按 poly 动态索引形状的写法在 CPU 上重放（每个图元先全写重启值，没被剔除的图元调 poly 自己的 `_poly_write_strip`，顶点号起点是"(实例号 << 图元号位数 + 图元号) × 步长"）。对照的线段列表：带（4 个图元、第 2 个被剔除）的图元 3 是 `18 19 1a 1b 1c 1d` 与 3 个重启值，被剔除的图元 9 个槽全是重启值，索引数 36；列表（2 个图元、第 0 个被剔除）的图元 1 是 `08`～`0d`，索引数 18；两个实例的列表，实例 1 的图元 1 是 `18`～`1d`；绘制模式 `MALI_DRAW_MODE_LINES`（`panvk_gs_rast_draw_mode`）。缺省的线带：重放的结果与开发板实测的索引（带 24 个、列表 12 个，位置记录的 `rast indices` 行）逐字相同，绘制模式 `MALI_DRAW_MODE_LINE_STRIP`；这一项证明重放与主几何段的写法一致。点模式的绘制模式是 `MALI_DRAW_MODE_POINTS`。

  把线段列表的生成改回线带时，这一项与 `test_rast_line_list` 的线段列表各项失败，例如 `line indices: line list shape 0, mode 3, 6 slot(s), 4 vertices`。
- `test_variant_store_runs`：对照变体在命令流里的存法。位掩码拆成连续段（`0xfc0` 一段从第 6 个字起 6 个，`0x02d` 三段）；按开发板上 STORE_MULTIPLE 的表现（掩码选出的寄存器依次写到从偏移量起的连续字上）在 CPU 上重放命令流：整组一次、掩码带空位的旧存法下，`keep` 保留 `{0,3}` 得到的正是开发板实测的错误结果（图元 0 全是 `ffffffff`，图元 1 仍是 `04`～`07`）；分段存下保留 `{0,3}`、`{0}`、`{3}` 都只留集合里的图元（输入是开发板实测的带的索引）；`keep_last`、`shift_last`、`last_first`、`far_edge` 分段存与逐字改写的结果相同。
- `test_indices_override`：索引覆盖。上板判据的五组环境变量原文（见下文"对照变体"的索引覆盖表）逐组解析、核能用于开发板实测的带（4 个图元、每个 6 个槽），按命令流重放，结果是给出的值后接重启值；大小写与空格分隔都认，空串、只有逗号、`0x0c`、`g`、9 位数、`-1`、97 个值与没有设各给出原因；值 `10` 超出线带的顶点号 `00`～`0f`，线段列表下 `1f` 可用，25 个值多于 24 个槽；生效说明的原文；点模式不适用。
- `test_candidate_fixes`：候选修法的开关。分次绘制把开发板实测的带（索引数 24、每个图元 6 个槽、实例数 1）拆成 4 次、列表（索引数 12）拆成 2 次；点模式、不读 32 位索引、数量只在 GPU 上、多个 tiler 描述符、实例数 2、索引数 25、索引数 0、每个图元 0 个槽各给出原因。图元屏障只在线模式的多边形模式绘制上、开关打开时改。
- `test_position_fifo_format`：位置 FIFO 格式。线模式的多边形模式绘制缺省取 `Extended`，`polygon_mode_fifo_basic` 下取 `Basic`，着色器本身要扩展格式时退回位不起作用；没绑线模式多边形模式几何着色器的绘制（三角形、点模式、应用直接画的线与点）两种开关下都按着色器要不要扩展格式取，与上游相同。按开发板转储里那次绘制的其余位（线带、两个深度剔除位、secondary shader、图元重启）打包 `PRIMITIVE_FLAGS`：缺省是 `008f0004`、解出 `position_fifo_format 2`，退回是 `004f0004`，与开发板实测的两份转储相同。把缺省改回 `Basic` 时这一项有 5 项检查失败。
- `test_polygon_mode_draw_format`：绘制转储的格式化。按带的那次绘制可知的取值（24 个索引、1 个实例、线带、32 位索引的覆盖位、图元重启、剪刀框 0～255、线宽 1、帧缓冲 256×256、单采样）拼一份转储，核各行的字段与原始字；顶点偏移 -8 按有符号数写；`draw_mode` 为 0 与越界值分别写 `None` 与 `XXX: INVALID`；缓冲全 0 时只写一行 `registers not captured`。把顶点偏移按无符号数写时这一项有 1 项检查失败。

- `test_route_diag`：选路的诊断行。开发板上失败的那次绘制的状态（开发板实测：三角形带、线模式、provoking vertex 取第一个、输入来自顶点着色器、图元重启关）核整行原文；拓扑的列表、扇与其他取值，点模式，provoking vertex 取最后一个，输入来自域着色器，图元重启打开，各核对应的字样；限次用的 64 种状态组合序号互不相同。

`panvk_cmd_gs_params`（`src/panfrost/vulkan/tests/panvk_cmd_gs_params_test.c`）的 `test_polygon_mode_list_strip` 对照同一次 `vkCmdDraw(6, 1, 0, 0)` 在三角形列表与三角形带下的绘制参数（开发板实测：两条用例都是这次绘制，列表画对、带偏一列）。两种拓扑只差在输入图元数（2 与 4）、图元号的位数（1 与 2）、光栅化段的索引数（12 与 24）及索引缓冲的大小、输入拓扑上；把这几项抹平后两份几何参数缓冲逐字节相同，顶点参数缓冲、顶点输出缓冲的大小、数量缓冲的大小与光栅化段的实例数都相同，光栅化段都要线宽与图元重启。

结果记在 mesa 单测的总表里（x64 主机运行）。线带顶点序的单测只核次序，硬件按这个次序画出的像素由板上 CTS 判。剔除与朝向的行为（画没画、画在哪一侧）不在这张单测里，由下面的 `vkgeom` 用例与板上 CTS 判。能力不打开时二进制与命令流不变仍由编译侧与选路条件保证。深度偏移在多视口下（视口参数从视口数组读）的数值不在单测里：数组是运行时的内存读取，折不成常数，单测只核这条路径能编译。

## 选路的诊断行

用途：在开发板上确认一次线框或点填充的绘制绑上了多边形模式几何着色器，以及这次绘制的拓扑、模式、provoking vertex 约定与线带的顶点序。内容与限次见 [design.md](design.md) 的"选路的诊断行"一节。

1. 给被测进程设环境变量 `PANVK_DEBUG=polygon_mode`。`PANVK_DEBUG` 是逗号分隔的列表，已有别的取值时加在后面。
2. 运行用例。`tools/cts/run-deqp-vk.ps1` 没有传环境变量的参数，`deqp-vk.exe` 继承脚本进程的环境：在启动脚本的同一个进程里设这个变量，或设成开发板的系统环境变量并在测完后删除。
3. 在这一批的标准错误（`.err`）里找以 `panvk: polygon mode route:` 开头的行。每个进程每种状态组合一行；要让每条用例都有自己的一行，逐条单独运行（`-Jobs 1 -BatchSize 1`）。

CTS `dEQP-VK.rasterization.culling.back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 预期的原文：

```
panvk: polygon mode route: internal polygon mode GS bound, input from the vertex shader, topology TRIANGLE_STRIP (class triangles), polygonMode LINE, provoking vertex first, primitive restart off, odd strip triangles emitted in application vertex order: yes (topology and primitive id)
```

没有这一行：这次绘制没有绑多边形模式几何着色器（按填充画时另有一行 `with polygon mode … drawn filled` 的警告），或者驱动不含这个开关。行里最后一项不是 `yes`：驱动的线模式没有把带的奇数号三角形换回应用的顶点序。

## 位置记录

用途：在开发板上取回一次线框或点填充的绘制里 GPU 实际计算出的数据：顶点着色器的输出、主几何段写的索引、光栅化段交给硬件的位置。做法与各行的内容见 [design.md](design.md) 的"位置记录"一节。

1. 给被测进程设环境变量 `PANVK_DEBUG=polygon_mode_positions`；与选路的诊断行同时要时写 `PANVK_DEBUG=polygon_mode,polygon_mode_positions`。设法同上一节的第 2 步。
2. 逐条单独运行用例（`-Jobs 1 -BatchSize 1`），带 `--deqp-log-images=enable`：每个进程只记前 16 次绘制，结果图用来确认打开记录后画出的像素与不开时相同。
3. 在这一批的标准错误（`.err`）里找以 `panvk: polygon mode positions #` 开头的行。行在命令缓冲重置或销毁时写出，在用例结束之前。

CTS `dEQP-VK.rasterization.culling.back_triangle_strip_line`（带，4 个输入图元，第 2 个被剔除）预期的原文，汇总行里的命令缓冲地址每次不同：

```
panvk: polygon mode positions #1: command buffer <地址>, input topology mesa_prim 5, polygonMode LINE, 6 vertex(es), 1 instance(s), 4 input primitive(s), primitives_log2 2, 6 rast index slot(s) per primitive
panvk: polygon mode positions #1: vertex shader output v3 xyzw: bf315a72 3f3eb77e 00000000 3f800000
panvk: polygon mode positions #1: vertex shader output v4 xyzw: bf1914f6 bdec2f18 00000000 3f800000
panvk: polygon mode positions #1: vertex shader output v5 xyzw: 3ebca460 3f65a90a 00000000 3f800000
panvk: polygon mode positions #1: primitive 2, rast indices: ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff
panvk: polygon mode positions #1: topology TRIANGLE_STRIP, primitive 2, rast output xyzw: not shaded | not shaded | not shaded | not shaded
panvk: polygon mode positions #1: primitive 3, rast indices: 0000000c 0000000d 0000000e 0000000f ffffffff ffffffff
panvk: polygon mode positions #1: topology TRIANGLE_STRIP, primitive 3, rast output xyzw: bf315a72 3f3eb77e 00000000 3f800000 | bf1914f6 bdec2f18 00000000 3f800000 | 3ebca460 3f65a90a 00000000 3f800000 | bf315a72 3f3eb77e 00000000 3f800000
```

上面只列了与边 v3—v4 有关的行；实际还有 v0～v2 的顶点着色器输出与图元 0、1 的各两行。`front_triangles_line`（列表，2 个输入图元，第 0 个被剔除）预期 `input topology mesa_prim 4`、`2 input primitive(s), primitives_log2 1`，图元 1 的索引是 `00000004 00000005 00000006 00000007 ffffffff ffffffff`，`topology TRIANGLE_LIST, primitive 1, rast output xyzw:` 之后的 4 个位置与上面带的图元 3 相同。v5 的 x 的末位可以比上面的原文小 2（用例的可执行文件把坐标算式编成一次乘加时），以顶点着色器输出的那一行为准。

上面的原文是缺省做法（线带）的。打开 `polygon_mode_line_list`（线段列表）时，汇总行写 `9 rast index slot(s) per primitive`；带的图元 3 的索引是 `00000018 00000019 0000001a 0000001b 0000001c 0000001d ffffffff ffffffff ffffffff`，`rast output xyzw:` 之后是 6 个位置 v3、v4、v4、v5、v5、v3；被剔除的图元 9 个槽全是 `ffffffff`、6 个位置全是 `not shaded`；列表的图元 1 的索引是 `00000008`～`0000000d` 与 3 个 `ffffffff`。下表的"图元号 × 4"在线段列表下是"图元号 × 8"、连续 6 个。

读法，按次序看：

| 看什么 | 相符 | 不相符说明什么 |
|---|---|---|
| 两条用例的顶点着色器输出 6 行 | 两条用例逐字相同，v3、v4 与上面的原文相同 | 软件顶点着色器写进顶点输出缓冲的值有差别，回到软件顶点着色器查 |
| 带的图元 1、3 与列表的图元 1 的索引 | "图元号 × 4"起连续 4 个，后跟 `ffffffff` | 主几何段写的索引与光栅化段解图元号的算式对不上 |
| 带的图元 3 与列表的图元 1 的 `rast output xyzw` | 4 个位置依次等于 v3、v4、v5、v3 的顶点着色器输出，两条用例逐字相同 | 哪个顶点的哪个分量不同，就是光栅化段在 GPU 上算错的值：差别在光栅化段的编译或执行上 |
| 带的图元 1 的 `rast output xyzw` | 依次等于 v1、v2、v3、v1 | 同上（图上这个三角形的 v1 也偏） |
| 带用例的结果图 | 红点仍是 (50,116)、(49,125)、(48,134) | 打开记录后图像变了：诊断变体的程序与缺省的不同，记录不代表缺省变体的情形，按图像的变化另查 |

三项位置都相符而图像仍错：两次绘制交给硬件的位置相同，硬件画出的线不同，差别在硬件对线带的处理上。没有 `panvk: polygon mode positions` 的行：进程没有读到环境变量，或这次绘制不是绑了多边形模式几何着色器的直接绘制。`rast output xyzw` 全是 `not shaded` 而索引不是 `ffffffff`：光栅化段没有运行到记录写，或命令缓冲没有提交。

## 绘制转储

用途：在开发板上取回光栅化段那次 RUN_IDVS 实际用的寄存器与 tiler 描述符，带与列表各一份，逐字段比较。做法与各行的内容见 [design.md](design.md) 的"绘制转储"一节。

1. 设 `PANVK_DEBUG=polygon_mode,polygon_mode_positions,polygon_mode_draw`（设法同"选路的诊断行"第 2 步）。
2. `back_triangle_strip_line` 与 `front_triangles_line` 各单独运行一遍（`-Jobs 1 -BatchSize 1`），带 `--deqp-log-images=enable`。
3. 在 `.err` 里取以 `panvk: polygon mode draw #` 开头的行。每次记录的绘制约 13 行，排在同一序号的位置记录各行之后。

两条用例预期的原文（只列了要比较的字段；地址每次不同，写作 `<地址>`）：

```
panvk: polygon mode draw #1: variant none, flags override 00000300, driver viewport sysvals scale 43000000 43000000 … offset 43000000 43000000 …
panvk: polygon mode draw #1: draw: index_count 24 instance_count 1 index_offset 0 vertex_offset 0 instance_offset 0 global_attribute_offset 0 index_buffer <地址> index_buffer_size 96
panvk: polygon mode draw #1: primitive flags: register … override 00000300 (index_type UINT32) draw_mode Line strip index_type … primitive_restart 1 …
panvk: polygon mode draw #1: raster: scissor_box min (0,0) max (255,255) … primitive_size 3f800000 (1) …
panvk: polygon mode draw #1: tiler context @<地址>: … first_provoking_vertex 1 fb_width 256 fb_height 256 …
```

列表的用例 `index_count 12`、`index_buffer_size 48`，其余预期相同。视口 sysval 的 z 两项取决于视口的深度范围。

上面的原文是缺省做法（线带）的，开发板实测与之相符。打开 `polygon_mode_line_list`（线段列表）时 `draw:` 一行是 `index_count 36`、`index_buffer_size 144`（列表 `index_count 18`、`index_buffer_size 72`），`primitive flags:` 一行是 `draw_mode Lines`，图元重启仍是 1，其余预期不变。

读法：

| 看什么 | 两条用例相同时 | 不同时说明什么 |
|---|---|---|
| `draw:` 一行 | 只差 `index_count`、`index_buffer` 与 `index_buffer_size` | 其余哪一项不同，硬件读索引或算顶点号的方式就不同 |
| `primitive flags:`、`dcd0:`、`dcd1:`、`raster:` 四行 | 逐字相同 | 不同的字段就是两次绘制的硬件状态之差；画线有关的是 `draw_mode`、`primitive_restart`、`aligned_line_ends`、`multisample_enable`、`sample_mask`、`primitive_size`、`scissor_box` |
| `tiler context` 一行 | 除地址外逐字相同 | `sample_pattern`、`first_provoking_vertex`、`fb_width`、`fb_height` 不同时，两次绘制的光栅化规则或原点不同 |
| `variant` 一行的视口 sysval | 逐字相同，缩放与偏移的 x、y 都是 `43000000`（128） | 硬件收到的窗口坐标由这两组值在着色器里计算，不同时位置记录（变换之前的裁剪坐标）相同也不能说明窗口坐标相同 |
| `idvs sr`、`tiler context words` 原始字 | 除地址与上面列出的差别外相同 | 解码没有覆盖的寄存器有差别，按寄存器号查 |

全部相同而带的图仍错：硬件状态相同，差别在硬件对同一次绘制里其他图元或对索引值的处理上，看下一节的对照变体。只有一行 `registers not captured`：命令缓冲没有提交，或命令流在这次绘制之前出错。

## 对照变体

用途：看边 v3—v4 的偏差随同一次绘制里的哪项内容变化。做法与不适用的条件见 [design.md](design.md) 的"对照变体"一节。每一项都与位置记录、绘制转储同时打开，用日志核对变体确实生效；都单独运行（`-Jobs 1 -BatchSize 1`）并带 `--deqp-log-images=enable`。线模式缺省画线带，下表各项都按线带写，不要再加 `polygon_mode_line_list`（`shift_last` 在线段列表下不适用）。

各项共用的开关是 `polygon_mode_positions,polygon_mode_draw`，下表"另加"一列是在它之后再加的位，例如第一行写 `PANVK_DEBUG=polygon_mode_positions,polygon_mode_draw,polygon_mode_keep`、`PANVK_POLYGON_MODE_KEEP=0,3`。CTS 的参考按宽 0 的线判，少画不报：去掉了图元时，用例的结果只看剩下的边。

| 判读 | 另加 | 另设的环境变量 | 运行的用例 | 预期的生效行 | 预期的索引行（位置记录的 `rast indices`） |
|---|---|---|---|---|---|
| 特定的图元 | `polygon_mode_keep` | `PANVK_POLYGON_MODE_KEEP=0,3` | `back_triangle_strip_line` | `panvk: polygon mode variant applied to draw #1 on command buffer <地址>: keep (primitives 0,3 of 4), output line strip, 6 index slot(s) per primitive` | 图元 0 是 `00000000 00000001 00000002 00000003 ffffffff ffffffff`，图元 1、2 是 `ffffffff` ×6，图元 3 是 `0000000c 0000000d 0000000e 0000000f ffffffff ffffffff` |
| 特定的图元 | `polygon_mode_keep` | `PANVK_POLYGON_MODE_KEEP=1,3` | 同上 | `… keep (primitives 1,3 of 4), output line strip …` | 图元 1 是 `00000004 00000005 00000006 00000007 ffffffff ffffffff`，图元 0、2 是 `ffffffff` ×6，图元 3 同上 |
| 特定的图元 | `polygon_mode_keep` | `PANVK_POLYGON_MODE_KEEP=3` | 同上 | `… keep (primitives 3 of 4), output line strip …` | 图元 0～2 是 `ffffffff` ×6，图元 3 同上（与 `keep_last` 相同） |
| 先后次序 | `polygon_mode_last_first` | 无 | 同上 | `… last_first (primitive order 3 0 1 2), output line strip …` | 图元 0 是 `0000000c 0000000d 0000000e 0000000f ffffffff ffffffff`，图元 1 是 `00000000`～`00000003`，图元 2 是 `00000004`～`00000007`，后跟两个 `ffffffff`；图元 3 是 `ffffffff` ×6 |
| 包围范围 | `polygon_mode_far_edge` | 无 | `front_triangles_line` | `… far_edge (culling off, primitive order 1 0), output line strip …` | 图元 0 是 `00000004 00000005 00000006 00000007 ffffffff ffffffff`，图元 1 是 `00000000 00000001 00000002 00000003 ffffffff ffffffff` |

`keep` 保留 `0,3` 一行的索引行是改正存法之后的预期；此前的驱动在这一遍画的是图元 1 与 3（见 [design.md](design.md) 的"对照变体"一节）。

索引覆盖：另加 `polygon_mode_indices`，另设 `PANVK_POLYGON_MODE_INDICES`，用例 `back_triangle_strip_line`。带的槽 0 是 `00`～`03`（v0 v1 v2 v0），槽 1 是 `04`～`07`（v1 v2 v3 v1），槽 3 是 `0c`～`0f`（v3 v4 v5 v3）；`0d` 是 v4，`00` 是 v0。给出的值依次写进 24 个槽，其余写 `ffffffff`；生效行写出改写后的全部 24 个槽：`panvk: polygon mode variant applied to draw #1 on command buffer <地址>: indices (24 slots: <24 个值>), output line strip, 6 index slot(s) per primitive`。

| 判据 | `PANVK_POLYGON_MODE_INDICES` 的值 | 生效行里前几个槽（其余都是 `ffffffff`） |
|---|---|---|
| 只留槽 0 与槽 3，槽 0 在前 | `00000000,00000001,00000002,00000003,ffffffff,ffffffff,0000000c,0000000d,0000000e,0000000f` | `00000000 00000001 00000002 00000003 ffffffff ffffffff 0000000c 0000000d 0000000e 0000000f` |
| 槽 3 在前，再画槽 1 | `0000000c,0000000d,0000000e,0000000f,ffffffff,ffffffff,00000004,00000005,00000006,00000007` | `0000000c 0000000d 0000000e 0000000f ffffffff ffffffff 00000004 00000005 00000006 00000007` |
| 槽 3 之前只画一条两个端点都是 v4 的退化线 | `0000000d,0000000d,ffffffff,0000000c,0000000d,0000000e,0000000f` | `0000000d 0000000d ffffffff 0000000c 0000000d 0000000e 0000000f` |
| 槽 3 之前只画一条两个端点都是 v0 的远处的退化线 | `00000000,00000000,ffffffff,0000000c,0000000d,0000000e,0000000f` | `00000000 00000000 ffffffff 0000000c 0000000d 0000000e 0000000f` |
| 槽 3 画两遍 | `0000000c,0000000d,0000000e,0000000f,ffffffff,0000000c,0000000d,0000000e,0000000f` | `0000000c 0000000d 0000000e 0000000f ffffffff 0000000c 0000000d 0000000e 0000000f` |

位置记录的 `rast indices` 各行按每 6 个槽一行写同样的值。值的写法、范围与不适用的条件见 [design.md](design.md) 的"对照变体"；原因是 `PANVK_POLYGON_MODE_INDICES is not set` 时，环境变量没有传进被测进程。读法：第 1 行与 `keep` 保留 `0,3` 应相同，区别只在槽的位置；第 2 行与 `keep` 保留 `1,3` 比，区别只在次序；第 3、4 行的退化线几乎不画像素，看的是"之前画过一个图元"本身是否足以引起偏差，以及与前一个图元的位置是否有关；第 5 行看同一个图元在前时是否也偏。各行都看边 v3—v4 区域与列表的图是否相同。

各项的绘制转储 `variant` 一行以同一段说明开头，例如 `panvk: polygon mode draw #1: variant keep (primitives 0,3 of 4), flags override 00000300, …`；`draw:` 一行仍是 `index_count 24`（列表 12）、`vertex_offset 0`，`primitive flags:` 一行仍是 `draw_mode Line strip`。位置记录的 `rast output xyzw` 一行按原来的图元号写：带的图元 3 仍是 v3、v4、v5、v3。`far_edge` 下列表的图元 0 不再是 `not shaded`，是 v0、v1、v2、v0 的顶点着色器输出（与同一遍里 `vertex shader output v0`～`v2` 三行的位形逐字相同）。

两项早先的变体仍可用（开发板上的结果见 [design.md](design.md) 的"线框的像素：三角形带与三角形列表的差别"一节）：

| 变体 | 另加 | 运行的用例 | 预期的索引行 |
|---|---|---|---|
| 带只留第 3 个三角形 | `polygon_mode_keep_last` | `back_triangle_strip_line` | 图元 0、1、2 都是 `ffffffff` ×6，图元 3 是 `0000000c 0000000d 0000000e 0000000f ffffffff ffffffff`；`variant keep_last`，`draw:` 一行仍是 `index_count 24` |
| 列表的第 1 个三角形用带的索引值 | `polygon_mode_shift_last` | `front_triangles_line` | 图元 0 是 `ffffffff` ×6，图元 1 是 `0000000c 0000000d 0000000e 0000000f ffffffff ffffffff`；`variant shift_last`，`draw:` 一行 `vertex_offset -8` |

读法。每一遍记结果（`Pass` 或 `Fail`）、`ErrorMask` 的红点，并与列表用例的结果图逐像素比较；边 v3—v4 附近用 `qpa_cmp.py <qpa1> <qpa2> 44 56 112 138` 只比 x 44～56、y 112～138：

- `keep 0,3`、`keep 1,3`、`keep 3`：`keep 3` 应与此前的 `keep_last` 相同（`Pass`，与列表的图整幅相同），不同说明变体本身有问题。`0,3` 与 `1,3` 中哪一遍出现红点 (50,116)、(49,125)、(48,134)，起作用的就是那个图元（判读第 3 条）；两遍都出现，说明任意一个别的图元都能引起偏差，不是特定的图元；两遍都不出现，说明要图元 0、1 同时画才偏，接着看包围范围一项。
- `last_first`：红点消失，说明先后次序起作用（判读第 2 条）：v3—v4 之前画过别的图元才偏。仍在，说明与次序无关，偏差来自整次绘制共有的东西（包围范围或批次）。
- `far_edge`：用例必然 `Fail`（第 0 个三角形的边是参考里没有的像素），判读只看 x 44～56、y 112～138：出现与带相同的三个红点、该区与带的图相同，说明包围范围起作用（判读第 1 条）；该区与列表的图相同，说明范围不起作用。第 0 个三角形的三条边都不经过这一区（v0、v1、v2 的窗口坐标约 (227,134)、(109,144)、(87,186)）。
- 生效行没有出现、而出现 `panvk: polygon mode variant … not applied` 的警告：变体不适用于这次绘制，行里写了原因，图像与不开变体时相同（`far_edge` 的关剔除仍生效）。`keep` 的原因是 `PANVK_POLYGON_MODE_KEEP is not set` 时，环境变量没有传进被测进程。

## 候选修法

做法、来源与代价见 [design.md](design.md) 的"候选修法"一节。两位都缺省关，各单独打开一遍（可加 `polygon_mode_positions,polygon_mode_draw` 核对生效），例如 `PANVK_DEBUG=polygon_mode_positions,polygon_mode_draw,polygon_mode_split`。

| 位 | 生效的标志 | 预期 |
|---|---|---|
| `polygon_mode_split` | 日志 `panvk: polygon mode split applied on command buffer <地址> (#1): rast segment drawn as 4 RUN_IDVS of 6 index slot(s), index_offset 0 to 18 step 6`（带；列表是 `2 RUN_IDVS`、`0 to 6`）。绘制转储的 `draw:` 一行是 `index_count 6`、`index_offset 24`（列表 `12`）：转储存的是循环结束之后的寄存器 | 不能拆时写 `panvk: polygon mode split not applied on command buffer <地址> (#<n>): <原因> (index count …, instance count …, … index slot(s) per primitive)`，这次绘制仍然一次画完 |
| `polygon_mode_barrier` | 绘制转储的 `dcd0:` 一行是 `0011042a`、`primitive_barrier 1`（缺省 `0011002a`、`primitive_barrier 0`），其余字段不变 | 没有另外的日志行 |

读法：`back_triangle_strip_line` 单独一遍并带结果图，与列表的图比 x 44～56、y 112～138。`Pass` 且区域相同，这一位就是修法的依据；仍有红点 (50,116)、(49,125)、(48,134)，这一位不起作用。`polygon_mode_split` 另运行两条失败用例与 `rasterization.culling.*` 43 条（`-Jobs 4`），看有没有新的 `Fail`。

## 位置 FIFO 格式的退回开关

线模式的多边形模式绘制缺省把位置 FIFO 格式写成 `Extended`，做法与依据见 [design.md](design.md) 的"位置 FIFO 格式"一节。`PANVK_DEBUG=polygon_mode_fifo_basic` 退回 `Basic`，可与 `polygon_mode_positions,polygon_mode_draw` 同开。

| 开关 | 绘制转储的 `primitive flags:` 一行 | 预期 |
|---|---|---|
| 缺省 | `register 008f0004`、`position_fifo_format 2` | `back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 通过 |
| `polygon_mode_fifo_basic` | `register 004f0004`、`position_fifo_format 1`，其余字段与缺省相同 | `back_triangle_strip_line` 失败，红点 (50,116)、(49,125)、(48,134) |

没有另外的日志行。

## 读回位置 FIFO

用途：核判读第 4 条，看硬件存下、交给分块器的位置在带与列表两次绘制里是否相同。做法见 [design.md](design.md) 的"读回位置 FIFO"一节。

1. 设 `PANVK_DEBUG=polygon_mode_positions,polygon_mode_draw,polygon_mode_readback`（设法同"选路的诊断行"第 2 步）。
2. `back_triangle_strip_line` 与 `front_triangles_line` 各单独运行一遍（`-Jobs 1 -BatchSize 1`），带 `--deqp-log-images=enable`。
3. 在 `.err` 里取以 `panvk: polygon mode readback #` 开头的行，排在同一序号的位置记录与绘制转储之后。

预期的原文（地址取自开发板上的绘制转储，每台设备可以不同；`<n>`、`<a>`、`<b>` 取决于硬件写了多少）：

```
panvk: polygon mode readback #1: geometry buffer field 00000001fffe4010, heap descriptor @0x00000001fffe3000: <8 个字>; <n> of 16384 word(s) non-zero
panvk: polygon mode readback #1: non-zero words <a>..<b>, viewport scale 128.0000 128.0000 offset 128.0000 128.0000
panvk: polygon mode readback #1: v3 window xy 421d4b1c 435f5bbf (39.3233 223.3584): <k> hit(s); word <i>: <4 个字> (dx +0.0000 dy +0.0000)…
panvk: polygon mode readback #1: v3 clip xy bits bf315a72 3f3eb77e (-0.6928 0.7450): <k> hit(s)…
panvk: polygon mode readback #1: v4 window xy 424dd614 42e27a1d (51.4591 113.2385): <k> hit(s); …
panvk: polygon mode readback #1: v4 clip xy bits bf1914f6 bdec2f18 (-0.5980 -0.1153): <k> hit(s)…
panvk: polygon mode readback #1: word <i>: <8 个字>
```

v0～v5 每个顶点两行，上面只列了 v3、v4。窗口坐标由 CPU 计算，末位可以与 GPU 的乘加差 1。`geometry buffer field` 的低 12 位应是 `010`（64 KB 右移 12 位）；不是时拷贝的起点算错了，这一遍作废。

读法：

| 看什么 | 说明 |
|---|---|
| `<n> of 16384 word(s) non-zero` 为 0，并有 `the copy is all zero` 一行 | 命令流没有执行到拷贝，或硬件没有写这块缓冲。这一项读不到，判读第 4 条无法由它核 |
| v3、v4 的 `window xy` 有找到的位置 | 硬件按 float32 存窗口坐标。比较两条用例里 v4 那一处的 4 个字与 `dx`、`dy`：带里偏了约 (-0.15, -0.02) 像素而列表里没有偏，说明硬件存下的位置就已不同（判读第 4 条）；两边逐位相同，说明偏差出在位置存下之后（分块或画线） |
| 只有 `clip xy bits` 有找到的位置 | 硬件存的是裁剪坐标；同样比较两条用例里 v4 那一处其后的字 |
| 两种查找都是 `0 hit(s)`，非零字不为 0 | 格式不是 float32 坐标（例如定点或半精度）。按 `word <i>:` 各行离线找与窗口坐标对应的值，两条用例逐行比较 |
| 同一个顶点有多处 | 硬件为同一个顶点存了几份（例如每个引用它的图元一份），逐处比较 |

几何缓冲由同一队列的所有绘制共用，拷贝取的是这次绘制刚完成时的内容；每个进程只记前 16 次绘制。

## 线段列表的开关

线模式缺省画线带加图元重启。环境变量 `PANVK_DEBUG` 含 `polygon_mode_line_list` 时改画线段列表（做法见 [design.md](design.md) 的"输出"与"线框的像素：三角形带与三角形列表的差别"两节）。用途是在开发板上对照两种做法：同一个用例只改这一位，结果的差别就来自画法。

- 设法同"选路的诊断行"第 2 步，可以与该节、位置记录、绘制转储的各位同时写，例如 `PANVK_DEBUG=polygon_mode_draw,polygon_mode_line_list`。
- 生效的标志：绘制转储的 `primitive flags:` 一行写 `draw_mode Lines`（缺省是 `draw_mode Line strip`），`draw:` 一行带的用例是 `index_count 36`（缺省 24）；位置记录的汇总行写 `9 rast index slot(s) per primitive`（缺省是 6）。
- 只影响线模式；点模式的键与着色器与不开时相同。这一位进键，同一进程里两种做法的着色器分开编。

## 离线单测：注入之后的 noperspective 读取

片元着色器开头的注入带分支，后端只在入口块里找 noperspective 读取，做法见[光栅化补齐](../README.md)的"注入之后的 noperspective 读取"。`panvk_godot_spv` 的 `test_cts_linear_interpolation` 用 CTS `dEQP-VK.draw.renderpass.linear_interpolation.offset_min_1_sample` 的片元着色器（按 `vktDrawMultisampleLinearInterpolationTests.cpp` 的 `initPrograms` 写出，`glslc --target-env=vulkan1.1 -O` 编，`godot_spv/cts_linterp_frag_spv.h`）走到 `panvk_compile_nir` 入口，注入与不注入各一遍：

| 步骤 | 不注入 | 注入（板上能力全开的四段） |
|---|---|---|
| 只运行后端的 `pan_nir_lower_noperspective_fs` | 三处 noperspective 读取都乘一次 w | 一处都不乘（复现板上的错） |
| 驱动次序：`panvk_nir_lower_fs_noperspective` 再后端 | 前者不动、后者处理 | 前者处理、后者不动；三处各乘一次 |
| 整条 `panvk_nir_postprocess` | 三条取 w 的 `load_frag_coord_zw_pan` | 同左 |

"乘一次"按读取的值只被一条 `fmul` 用、另一个乘数是 `load_frag_coord_zw_pan` 判。把 `panvk_nir_lower_fs_noperspective` 改成直接返回时，注入一列的后两行三项检查失败（0 of 3）。

命令：`meson test -C <构建目录> panvk_godot_spv`。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（电脑上运行） | `panvk_godot_spv` 为 `OK`，单测自身打印 `RESULT pass (0 failure(s))` |

## 用例

| 项 | 多边形模式 | 正面方向 | 覆盖什么 | 判据 |
|---|---|---|---|---|
| `raster-fill-line` | `VK_POLYGON_MODE_LINE` | `VK_FRONT_FACE_COUNTER_CLOCKWISE` | 三角形的三条边，配 `NONE`、`BACK`、`FRONT` 三种剔除 | 边上每 2 像素取点，±1 像素内要有颜色；三角形内部是清屏色 |
| `raster-fill-point` | `VK_POLYGON_MODE_POINT` | `VK_FRONT_FACE_COUNTER_CLOCKWISE` | 三角形的三个顶点，配同样三种剔除 | 三个顶点各在 ±1 像素内要有颜色；三角形内部是清屏色 |
| `raster-fill-line-cw` | `VK_POLYGON_MODE_LINE` | `VK_FRONT_FACE_CLOCKWISE` | 三角形的三条边，配 `NONE`、`BACK`、`FRONT` 三种剔除，正面方向反过来：同两组顶点序的正面与背面判定跟着反 | 与 `raster-fill-line` 方向相反的一组象限画出来 |
| `raster-fill-point-cw` | `VK_POLYGON_MODE_POINT` | `VK_FRONT_FACE_CLOCKWISE` | 三角形的三个顶点，配同样三种剔除，正面方向反过来 | 与 `raster-fill-point` 方向相反的一组象限画出来 |
| `raster-fill-line-both` | `VK_POLYGON_MODE_LINE` | `VK_FRONT_FACE_COUNTER_CLOCKWISE` | `VK_CULL_MODE_FRONT_AND_BACK`：正面与背面都剔除 | 整幅是清屏色，一个像素都不能亮 |
| `raster-fill-point-both` | `VK_POLYGON_MODE_POINT` | `VK_FRONT_FACE_COUNTER_CLOCKWISE` | `VK_CULL_MODE_FRONT_AND_BACK`：正面与背面都剔除 | 整幅是清屏色，一个像素都不能亮 |

前四项的形状与绘制次序完全一样，只换多边形模式与正面方向；后两项各画一个图元、按 `FRONT_AND_BACK` 剔除，整幅清屏。剔除模式的管线状态取 `NONE`、`BACK`、`FRONT`、`FRONT_AND_BACK` 四条。

## 绕向与剔除的 5 次绘制

正面方向取 `VK_FRONT_FACE_COUNTER_CLOCKWISE`，屏幕 y 向下（与帧缓冲坐标同向）：屏幕上逆时针的顶点序是正面，顺时针的是背面。下面五组顶点序按屏幕上看到的方向分：

- 顶点序 A `(4,4)(28,4)(28,28)`：屏幕上顺时针，背面。`A1` 是它在右上象限的同一绕向，`A2` 在左下象限。
- 顶点序 B `(36,36)(60,60)(60,36)`：反过来，正面。`B1` 是 `A1` 的顶点序反过来（同一个三角形，绕向相反），在右上象限。

| 象限 | 绘制 | 期望（正面方向逆时针） | 期望（正面方向顺时针） |
|---|---|---|---|
| 0（红，左上） | A + `VK_CULL_MODE_NONE` | 画出来 | 画出来 |
| 1（右上） | A1 + `VK_CULL_MODE_BACK` | 剔除 | 画出来（与下一行同处，后画的 B1 的颜色留下） |
| 1（右上） | B1 + `VK_CULL_MODE_FRONT` | 剔除 | 画出来 |
| 2（蓝，左下） | A2 + `VK_CULL_MODE_FRONT` | 画出来 | 剔除 |
| 3（黄，右下） | B + `VK_CULL_MODE_BACK` | 画出来 | 剔除 |

一次绘制 5 个图元，五次的管线各不相同：16 条管线的索引按"多边形模式 + 正面方向 + 剔除模式"排（`P_RAST_FILL` 加 0/8、0/4、0～3），这里每次换绑其中一条再画。哪个象限该画出来由一张表定：`drawn[4] = {1, cw, !cw, !cw}`，`cw` 为 0 是逆时针、1 是顺时针。换正面方向之后画出来的象限正好互补，正面与背面的判定确实跟着 `frontFace` 走。

`VK_CULL_MODE_NONE` 只在逆时针那一份里画了这个象限，顺时针那一份也有它（象限 0 不随正面方向变）。`FRONT_AND_BACK` 由 `-both` 两项覆盖：它把正反两面都剔除，两种绕向都画不出来，整幅必须是清屏色。

## 判据怎么算

- 线框：沿三角形的三条边每 2 像素取一点（端点处留 2 像素），±1 像素内要有该象限的颜色；取不到的点不超过一成。允许一成是给 1 像素宽的线在端点与相邻像素取点的出入留余地。
- 点：三个顶点各在 ±1 像素的方框里找该象限的颜色。点大小由顶点段写成 1.0，判一像素的点。
- 内部：离三条边都不少于 3 像素的内部点必须是清屏色。线框与点填充没把内部涂满，涂满了说明多边形模式没生效。
- 被剔除的象限：整块必须与清屏色逐像素相同，一个像素都不能亮。两次绘制只要有一次没被剔除，这里就会报出像素数。

组合写反（把 A 当正面、B 当背面）时的现象：逆时针那一份的象限 1 出现被剔除图元的像素，象限 2 与象限 3 是空的，而象限 0 仍然画出来；顺时针那一份反过来。

## 怎么运行

命令是 `mesa\tests\out\x64\vkgeom.exe -raster -d <n> --validate -t 10000`；驱动包一列填"电脑上的显卡驱动"，不是本项目的驱动包。

## 电脑上的结果

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | —（电脑上的 NVIDIA 显卡驱动，api 1.4.325） | `-d 0`（`NVIDIA GeForce RTX 4070 SUPER`）：六项全 `PASS`（`raster-fill-line`、`raster-fill-point`、`raster-fill-line-cw`、`raster-fill-point-cw`、`raster-fill-line-both`、`raster-fill-point-both`）；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-29 | —（电脑上的 Intel 显卡驱动，api 1.4.323） | `-d 1`（`Intel(R) UHD Graphics 770`）：同样六项 `PASS`；`RESULT pass=22 fail=0 skip=1 exit=0`，`VALIDATION errors=0` |
| 2026-10-31 | —（电脑上的 NVIDIA 与 Intel 显卡驱动） | 重新运行 `-d 0` 与 `-d 1`，六项均 `PASS`；两次都是 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1`。warning 是同一个 OBS layer 重复加载提示 |
| 2026-11-01 | —（电脑上的 NVIDIA 显卡驱动 api 1.4.341、Intel 显卡驱动 api 1.4.323） | 重新运行 `-d 0` 与 `-d 1`，两次都是 `RESULT pass=22 fail=0 skip=1 exit=0`、`VALIDATION errors=0 warnings=1` |

两台设备都报 `fillModeNonSolid yes`，因此六项都没有跳过。两台设备对"哪一侧是正面"的判定一致，换成 `VK_FRONT_FACE_CLOCKWISE` 之后画出来的象限也一致地翻了过来，因此"屏幕上逆时针是正面"这条判据在两边都成立。两次的 `skip=1` 都是 `raster-sloc-16`，与填充模式无关。

## 开发板上要看的项

| 看什么 | 判据 |
|---|---|
| 能力行 `fillModeNonSolid yes` | 没报 `fillModeNonSolid` 时六项都记 `SKIP`，原因 `VkPhysicalDeviceFeatures.fillModeNonSolid=false` |
| `TEST raster-fill-line` | `PASS`：三个象限的边有线、内部空，右上象限整块清屏色 |
| `TEST raster-fill-point` | `PASS`：三个象限的每个顶点有 1 像素的点、内部空，右上象限整块清屏色 |
| `TEST raster-fill-line-cw`、`TEST raster-fill-point-cw` | `PASS`：画出来的象限与不带 `-cw` 的两项互补——右上象限画出来（看到的是后画的那个三角形的颜色），左下与右下整块清屏色。这一对判的是 `frontFace` 确实被驱动用上 |
| `TEST raster-fill-line-both`、`TEST raster-fill-point-both` | `PASS`：整幅清屏色。这一对判的是 `VK_CULL_MODE_FRONT_AND_BACK` 不是只剔除一面 |
| 与选路的限制同用时 | 本程序没有这类用例。驱动在应用几何着色器没有多边形模式变体、多视图渲染通道两种情形按填充画并限次写一行日志（原因、模式、拓扑），板上按这行日志看 |
| `vkgeom -gs` 的 `TEST gs-polymode-flat`、`gs-polymode-adj`、`gs-polymode-xfb` | 三项 `PASS`，判据见上面的"vkgeom -gs 里的三项"；`-gs` 组原有各项不变 |
| CTS `dEQP-VK.draw.renderpass.depth_bias.*`（6 条：三角形列表与细分补丁 × 填充、线、点） | 全部 `Pass`。线与点的 4 条判的是几何着色器加的深度偏移：后画的深度 0.18、偏移 -700 的图元要盖住先画的 0.17，整幅探测为绿 |
| 线框画图元重启打开的索引三角形带 | 本程序与 CTS 都没有这种组合的用例（CTS 里线框的三角形带用例不带索引，带图元重启的三角形带用例是填充模式）。不存对调标志的展开结果不变，由绑了几何着色器（应用的或内部直通的）且带图元重启的用例判，它们要经过展开内核：`vkgeom` 的 `gs-indexed-restart`；CTS `dEQP-VK.transform_feedback.primitive_restart.*`（三角形带、流输出）、`dEQP-VK.pipeline.monolithic.input_assembly.primitive_restart.*_with_adjacency`（邻接拓扑）与 `dEQP-VK.geometry.builtin_variable.in_block.primitive_id_in_restarted`：全部 `Pass`。没有几何着色器的图元重启绘制由硬件切带，不经过展开内核 |
| CTS `dEQP-VK.rasterization.culling.*` 里带 `_line`、`_point` 的用例 | 线框的参考是宽 0 的线，线段不经过的像素一个都不许画，少画不报；失败时带 `--deqp-log-images=enable` 重新运行一条，按 `ErrorMask` 上红点的坐标判断是在顶点旁、在某条边上，还是在别处。位置 FIFO 格式 `Basic` 下（线带与线段列表都是）`back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 两条失败（3 个错像素 (50,116)、(49,125)、(48,134)，见 [design.md](design.md) 的"线框的像素：三角形带与三角形列表的差别"一节），其余 41 条 `Pass`；缺省的 `Extended` 下 43 条都应 `Pass` |
| 对照变体与读回位置 FIFO 的判据 | 1. 缺省做法：`back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 各单独一遍，结果与线带此前相同（带的 `Fail`、红点 3 个），绘制转储为 `draw_mode Line strip`、`index_count 24`。2. "对照变体"一节表里的五项与"读回位置 FIFO"一节的两条用例各单独一遍，带结果图与绘制转储，记结果、红点，并与列表用例的图逐像素比较。3. 每遍前后各读一次内核日志 `sched counts (persist)` 一行的 `pagefault`，差值为 0 |
| 索引覆盖与候选修法的判据 | 都用 `back_triangle_strip_line`，单独运行、带结果图，与列表的图比边 v3—v4 区域。1. 缺省做法一遍：`Fail`、红点 3 个。2. `keep` 保留 `0,3`：生效行与 `rast indices` 显示槽 0、槽 3 留下。3. "对照变体"一节索引覆盖表的五组各一遍。4. `polygon_mode_split` 与 `polygon_mode_barrier` 各一遍；`polygon_mode_split` 另运行两条失败用例与 `rasterization.culling.*` 43 条（`-Jobs 4`），看有没有新的 `Fail`。5. 每遍前后 `pagefault` 差值为 0 |
| 位置 FIFO 格式的判据 | 1. 缺省：`back_triangle_strip_line` 与 `front_triangle_strip_reverse_line`，`-Jobs 4` 与单独各一遍，都 `Pass`；`back_triangle_strip_line` 另带结果图一遍，红点 0。2. `PANVK_DEBUG=polygon_mode_fifo_basic`：`back_triangle_strip_line` 单独一遍，`Fail`，红点 (50,116)、(49,125)、(48,134)。3. `dEQP-VK.rasterization.culling.*`（43 条）与 `dEQP-VK.draw.renderpass.depth_bias.*`（6 条）各一遍（`-Jobs 4`），没有新的 `Fail`。4. 应用直接画的线、点与三角形，本模块没有改它们的取值，结果应与此前相同：`dEQP-VK.rasterization.primitives.no_stipple.lines`、`line_strip`、`lines_wide`、`line_strip_wide`、`points`、`triangles`、`triangle_strip` 各一遍。5. 每份清单运行前后 `pagefault` 差值为 0 |
| 应用直接画的线（切片 `app-lines`） | 见下面"应用直接画的线"一节：按板上 CTS 包的 `vk-default.txt` 生成逐行字面清单（`dEQP-VK.rasterization.*` 里名字带 `line` 的用例，`culling.*` 与 `depth_bias.*` 除外），整批运行，清单里每条都 `Pass` |

## 应用直接画的线

README 的末段说：位置 FIFO 格式 `Extended` 只用在线模式的多边形模式绘制上，应用直接画的线、点与三角形仍按上游取，大多是 `Basic`，"是否有同样的偏差未查明"。这一节就是查它的做法，切片是 `VK-RAST-FILL:app-lines`。

CTS 的 caselist 按行原样写进批次、通配不展开（`tools\cts\run-deqp-vk.ps1` 始终传 `--deqp-case-list-file`），所以先按板上 CTS 包的清单生成逐行字面的用例表再跑：

1. 用例表取板上 `C:\cts` 下含 `deqp-vk.exe` 的最新目录里的 `vk-default.txt`，按用例名过滤：`^dEQP-VK\.rasterization\.` 开头、名字里带 `line`（`primitives.no_stipple.lines`、`line_strip`、`lines_wide`、`line_stipple.*`、`bresenham_lines.*` 一类）。**排除** `culling.*` 与 `depth_bias.*`：那两组名字里带 `line` 的用例画的是多边形模式的线，分别由切片 `strip-cull` 与 `depth_bias` 一组判。
2. 编码 ASCII、换行 CRLF、次序保持 `vk-default.txt` 的次序、同名只留第一条。同一条规则从文件再生成一遍并比 SHA256，两次逐字节相同才继续。
3. 整批交给 `run-deqp-vk.ps1`：`-Jobs 4 -BatchSize 50 -TestTimeoutSec 180`。deqp 离屏运行，屏上不画任何内容。

电脑上按同一个包生成同一份清单的脚本是同目录的 `make-line-caselist.ps1`：

```
pwsh -NoProfile -File make-line-caselist.ps1 -PkgDir <CTS 包目录> -Out <清单文件>
pwsh -NoProfile -File make-line-caselist.ps1 -PkgDir <CTS 包目录> -Out <清单文件> -Check
```

判据（切片里逐条判，`From` 都是那一步的程序输出）：

| 看什么 | 判据 |
|---|---|
| `CTS-MISSING …` | 不许出现：`C:\cts` 下没有 `deqp-vk.exe`，或包里没有 `vk-default.txt` 时切片判 `INVALID` 的前提落空 |
| `CTS-CASES <n>` | `n` 是正整数。为 0 说明过滤规则与这个 CTS 包对不上（组名改了），先核对 `vk-default.txt` 的组名 |
| `CASELIST check identical cases=<n> sha256=<64 位十六进制>` | 出现这一行：同一份清单从文件生成两遍逐字节相同（脚本的 `-Check` 做同一件事） |
| `RUNNER-EXIT 0` | 运行脚本以 0 退出 |
| `CTS-COMPLETE yes` | `results.csv` 的行数与清单条数相同（`no (<行数> of <条数>)` 说明有用例没跑完） |
| `dEQP-VK.rasterization.…,Pass` | 清单里每条都是 `Pass` |
| `dEQP-VK.rasterization.…,(Fail/Crash/Timeout/DeviceLost/InternalError/ResourceError),` | 一行都不许有（`run-deqp-vk.ps1` 的 `HardFailure` 就是这六种） |
| `dEQP-VK.rasterization.…,(NotSupported/QualityWarning/CompatibilityWarning),` | 只记录，不判：这几个状态在证据里逐条留下，人看一眼是哪几条 |
| `CTS-SUMMARY rows=<n> Pass=<n> …` | 只记录：各状态的条数 |
| `CTS-ELAPSED <秒>` | 只记录：实测用时，下次按它重写切片的 `Seconds` |

有 `Fail` 时的判读分三类形状——① 近竖直线少画或多画一列，且失败项在应用直接画的线（`lines`、`line_strip`）上：与多边形模式线在 `Basic` 下的偏差同形，按 [design.md](design.md) 的"位置 FIFO 格式"一节定要不要把应用直接画的线也改成 `Extended`（代价是每条线绘制的位置记录变大）；② 只在线宽、点画（`lines_wide`）上失败：与线宽、点画的取值有关，先核对 `wideLines` 与线宽上报；③ 位置与参考差一个像素以上或整条线不见：先看内核日志有没有 `polygon mode route:` 与页错误，再按 [README.md](README.md) 的限制一节定是记录还是修。要图像时按 `run-deqp-vk.ps1 -LogImages` 重跑失败的那几条，图像在 `<WorkDir>\logs\` 下。

判据成立的含义是"CTS 的线用例没有撞到这个偏差"，不等于所有应用画的线都正确；读数成立时把它按这句写进 README 的末段与"已知限制"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-31 | 0.0.1031.1042 | CTS `rasterization.line_continuity.polygon-mode-lines` 由 `Pass` 变 `Fail`；`primitive_size.default_size.polygon_as_points.vert_static_polygon_mode` 由 `Pass` 变设备丢失。`vkgeom -raster` 被前面的设备丢失挡住，`raster-fill-*` 没有测到 |
| 2026-11-01 | 0.0.1101.815 | CTS `draw.*.linear_interpolation` 5 条 `Fail`（`no_offset_1_sample`、`offset_min_1_sample`、`offset_max_4_samples`，主命令缓冲与二级命令缓冲），例如 `max difference = (0.470588, 0.466667, 0, 0), threshold = (0.005, …)`；这几条在 10-29 整轮通过。原因是片元着色器开头的注入挡住了后端的 noperspective 乘 w，见上面的离线单测一节 |
| 2026-11-12 | 30.0.1112.1216 | 点模式深度偏移改由几何着色器加之后：CTS `draw.renderpass.depth_bias.depth_bias_triangle_list_point`、`depth_bias_patch_list_tri_point` 4 个进程并行与逐条单独两遍都 `Pass`（此前 `Probe failed at: 24, 24`），`depth_bias` 组 6 条全 `Pass`。`rasterization.culling.*` 43 条 `Pass` 41、`Fail` 2：`back_triangle_strip_line`、`front_triangle_strip_reverse_line`，与此前相同；带点的 12 条全 `Pass`。带图像运行 `back_triangle_strip_line` 一次：`ErrorMask` 3 个红点 (50,116)、(49,125)、(48,134)，都在带的第 4 个三角形的边 v4 (51.459,113.239)→v3 (39.323,223.358) 上；驱动画的线每次换列比参考提前一行。同一条边在三角形列表用例里按 v3→v4 画，没有错像素 |
| 2026-11-12 | 30.0.1112.1941 | 线带改按应用的顶点序输出之后：`rasterization.culling.*` 43 条仍是 `Pass` 41、`Fail` 2，失败的还是 `back_triangle_strip_line` 与 `front_triangle_strip_reverse_line`，4 个进程并行与逐条单独两遍相同。带图像运行 `back_triangle_strip_line` 一次：`Result` 与 `ErrorMask` 两幅图与上一行那个驱动包的逐字节相同，红点仍是 (50,116)、(49,125)、(48,134)。线带的顶点序对图像没有影响；上一行"同一条边在三角形列表用例里没有错像素"是按用例通过推出的，列表用例没有取过图像 |
| 2026-11-12 | 30.0.1112.2321 | 打开选路的诊断行，`back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 各写出预期的原文（三角形带、线模式、provoking vertex 取第一个、按应用的顶点序出线）；两条仍 `Fail`，`rasterization.culling.*` 43 条 `Pass` 41，`depth_bias` 组 6 条全 `Pass`。加取三幅图：`front_triangles_line`（列表，`Pass`）的边 v3—v4 在第 116、125、134 行画在第 51、50、49 列，与线段相符；`back_triangle_strip_line` 画在第 50、49、48 列，红点仍是 (50,116)、(49,125)、(48,134)；`back_triangle_strip_point`（`Pass`）的 6 个点在 (51,113)、(227,133)、(108,143)、(86,186)、(39,223)、(175,242)。同一个三角形在带里与在列表里画出的像素不同；逐边拟合的结果见 [design.md](design.md) 的"线框的像素：三角形带与三角形列表的差别"一节 |
| 2026-11-13 | 30.0.1113.924 | 打开选路的诊断行与位置记录，`back_triangle_strip_line` 与 `front_triangles_line` 各单独运行一遍并带图像：带的图元 3 与列表的图元 1 交给硬件的 4 个位置逐位相同（v3、v4、v5、v3），等于各自的顶点着色器输出；带仍 `Fail`、红点仍是 (50,116)、(49,125)、(48,134)，列表仍 `Pass`。两张结果图在 x 44～56、y 112～138 内有 9 个像素不同，都在边 v3—v4 的台阶处。页错误 0 |
| 2026-11-13 | 30.0.1113.1158 | 线带加图元重启下的绘制转储与对照变体，四遍都单独运行、带图像，页错误 0：`back_triangle_strip_line` `Fail`，红点 (50,116)、(49,125)、(48,134)；`front_triangles_line` `Pass`。两份转储去掉地址后只差 `index_count 24/12`、`index_buffer_size 96/48` 与 IDVS 第 33、39 号寄存器（`00000018/0000000c`、`00000060/00000030`），其余逐字相同（`draw_mode Line strip`、`primitive_restart 1`、`aligned_line_ends 0`、`multisample_enable 0`、`primitive_size 3f800000`、单采样、`first_provoking_vertex 1`、帧缓冲 256×256、视口缩放与偏移都是 128）。`keep_last` 下带只剩图元 3 的线带（索引数仍 24），`Pass`，结果图与列表用例的整幅逐像素相同；`shift_last` 下列表的图元 1 用 `0c`～`0f`，`Pass`，结果图与列表用例的整幅相同；打开转储时带用例的结果图与不开时整幅相同。偏差只随同一次绘制里先画的线带出现，缺省做法因此改画线段列表 |
| 2026-11-13 | 30.0.1113.1241 | 线段列表（当时的缺省）：绘制转储写 `draw_mode Lines`、`index_count 36`，生效；`back_triangle_strip_line` 仍 `Fail`，红点仍是 (50,116)、(49,125)、(48,134)，结果图与上一行线带的图整幅只差 1 个像素；打开 `polygon_mode_line_strip`（当时的退回位）同样 `Fail`、红点相同。`front_triangle_strip_reverse_line` 仍 `Fail`；`rasterization.culling.*` 43 条 `Pass` 41，`depth_bias` 组 6 条全 `Pass`；页错误 0、超时恢复 0。线段列表没有改善，缺省改回线带，线段列表改为 `polygon_mode_line_list` 一位 |
| 2026-11-13 | 30.0.1113.1334 | 缺省改回线带加图元重启：两条失败用例照旧，`back_triangle_strip_line` 红点 (50,116)、(49,125)、(48,134)，结果图与线带此前整幅相同。各变体单独运行、带结果图，与列表的图比 x 44～56、y 112～138（区域不同的像素 / 整幅不同的像素）：缺省 `Fail` 9/513；`keep 1,3` `Fail` 9/248；`keep 3` `Pass` 0/0；`last_first` `Pass` 0/470；`far_edge` `Fail`（必然）0/312。`keep 0,3` 的生效行写 `keep (primitives 0,3 of 4)`，但槽 0 全是 `ffffffff`、槽 1 是 `00000004 00000005 00000006 00000007`，结果图与 `keep 1,3` 整幅相同：变体的存法有误，已改。读回位置 FIFO：两条用例 6 个顶点都是 `0 hit(s)`，16384 个字里 11 个非零。页错误 0、超时恢复 0。结论：边 v3—v4 的像素取决于同一次绘制里它前面画过的图元，包围范围不起作用 |
| 2026-11-13 | 30.0.1113.1426 | `back_triangle_strip_line` 单独运行、带图像，与列表的图比 x 44～56、y 112～138：缺省 `Fail`，区域差 9；只画槽 0、槽 3（`keep` 已改为按连续段存，与索引覆盖各一遍）`Fail` 9；索引覆盖槽 3、槽 1 `Pass` 0；槽 3 之前一条 v4 v4 的退化线 `Pass` 0，一条 v0 v0 的退化线 `Fail` 9；槽 3 画两遍 `Pass` 0；`polygon_mode_split`（4 次 `RUN_IDVS`）`Fail`，整幅与缺省相同；`polygon_mode_barrier`（`dcd0: 0011042a`）`Fail` 9；位置 FIFO 格式 `Extended`（`primitive flags: register 008f0004`、`position_fifo_format 2`）`Pass` 0，与缺省整幅差 70 个像素。`polygon_mode_split` 下两条失败用例仍 `Fail`，`rasterization.culling.*` 43 条 `Pass` 41。页错误 0。结论：偏差取决于前面画过的顶点的位置，跨绘制保留；线模式的位置 FIFO 格式因此缺省改为 `Extended`，`polygon_mode_fifo_basic` 退回 |

## 已知限制

- 只测 1 像素宽的线与 1 像素的点。宽线（`wideLines`）与点大小大于 1 没有用例。
- 只测 `polygonModePointSize` 两种取值下都成立的 1 像素点：该属性为 `VK_FALSE` 时点大小固定 1.0，为 `VK_TRUE` 时取顶点段写的 `PointSize`，本项两处都是 1.0，因此分不出设备取的是哪一条。
- 没有"应用同时带着几何着色器或细分"的用例。应用几何着色器加多边形模式的用例在 `vkgeom -gs` 的 `gs-polymode-line`、`gs-polymode-point` 与 `gs-polymode-xfb`（带流输出），平直输出、带邻接的三角形与顶点段带流输出在 `gs-polymode-flat`、`gs-polymode-adj`、`gs-polymode-vsxfb` 与 `gs-polymode-vsxfb-point`（见下面的"vkgeom -gs 里的五项"），细分加多边形模式的在 `vkgeom -tess`。
- `vkgeom` 不测线框与点填充的深度偏移（由离线单测 `test_depth_bias` 与板上 CTS `draw.renderpass.depth_bias` 判），也不测线与点在图元边界上的取舍规则（±1 像素的容差把这类出入吸收掉了）。
- 四个剔除模式与两个正面方向都覆盖了，但 `VK_CULL_MODE_NONE` 只用了一个象限的图元；"同一个图元在 `NONE` 下正面与背面都画出来"这一点没有专门的用例。
- 应用几何着色器没有多边形模式变体、多视图渲染通道两种情形按填充画，日志与限制见 [README.md](README.md) 的"限制"一节；本程序不覆盖这两种情形。域着色器带流输出加多边形模式没有板上用例，由离线单测 `test_vs_xfb` 的域着色器一例判（与顶点着色器同一个生成器与拆段，只是键取域着色器的流输出信息）。

## vkgeom -gs 里的五项

平直输出、带邻接的三角形、应用几何着色器带流输出与顶点段带流输出（线与点各一项）四种情形的五项用例在 `vkgeom -gs`（离屏 64×64，画面不出现在屏幕上），都要 `fillModeNonSolid`，前四项多边形模式 LINE、最后一项 POINT，前三项不剔除、后两项背面剔除：

| 用例 | 画什么 | 判据 | 另要的能力 |
|---|---|---|---|
| `gs-polymode-flat` | 没有几何段，一个三角形 (8.5,8.5) (56.5,8.5) (56.5,56.5)，三个顶点的平直颜色依次是绿、蓝、红；provoking 顶点取第一个与取最后一个各一笔 | 取第一个时三条边整条是绿，取最后一个时整条是红；另两种颜色的像素 0 个；内部清屏色 | `VK_EXT_provoking_vertex` 与 `provokingVertexLast`，缺时记 `SKIP` |
| `gs-polymode-adj` | 没有几何段，三角形列表邻接与三角形条带邻接各 1 个图元，邻接顶点放在画布下沿附近 | 第 1、3、5 个顶点组成的两个三角形的边上有颜色、内部清屏色；离这两个三角形的边超过 1.5 像素的有色像素 0 个 | 无 |
| `gs-polymode-xfb` | 应用几何段 `gs_polymode_xfb.geom` 输出一条 4 个顶点的矩形三角形带，位置写进流输出 | 流输出缓冲前 6 个顶点依次是 (左上, 左下, 右上)、(左下, 右下, 右上)，第 7 个没写；查询报写入 2、需要 2；图像同 `gs-polymode-line` 的左半幅（矩形四条边与对角线、内部清屏色），右半幅整片清屏色 | `VK_EXT_transform_feedback`，缺时记 `SKIP` |
| `gs-polymode-vsxfb` | 没有几何段，顶点段 `xfb_vs_polymode.vert` 把 `gl_Position`（偏移 0）与颜色（偏移 16）写进 0 号流输出缓冲（步长 32）；背面剔除、正面逆时针，左边正面红三角形 (8.5,8.5) (28.5,40.5) (28.5,8.5)，右边背面绿三角形 (36.5,8.5) (60.5,8.5) (60.5,40.5) | 流输出缓冲前 6 个顶点按绘制次序是两个三角形的位置（z 0、w 1）与颜色，第 7 个没写；查询报写入 2、需要 2（被剔除的也捕获）；红三角形三条边上有红色、内部清屏色；绿色像素 0 个 | `VK_EXT_transform_feedback`，缺时记 `SKIP` |
| `gs-polymode-vsxfb-point` | 同 `gs-polymode-vsxfb` 的顶点段、两个三角形、背面剔除与正面逆时针，多边形模式改为 `POINT`（点大小 1） | 流输出缓冲前 6 个顶点同上、第 7 个没写；查询报写入 2、需要 2（按三角形计，被剔除的也算）；红三角形 3 个顶点 ±1 像素内有红色，这 3 个顶点 1 像素邻域以外整幅是清屏色；绿色像素 0 个（被剔除的三角形不出点） | `VK_EXT_transform_feedback`，缺时记 `SKIP` |

离线单测 `panvk_polygon_mode_gs_test` 的对应用例：`test_flat_provoking`（内部几何着色器三个顶点的平直值 1、2、3，provoking 取第一个时三条边都是 1、取最后一个时都是 3，三种输出各核一遍）、`test_adjacency_corners`（带邻接三角形列表的 6 个顶点，换出的三条边只用第 0、2、4 个）、`test_app_gs_flat`、`test_app_gs_xfb`（流输出捕获三角形、每图元 3 个顶点，光栅化的是线带）、`test_vs_xfb`（没有应用几何着色器、顶点或域着色器带流输出：键带流输出信息；线带 4 个顶点、点 3 个，被剔除的三角形照样发出、位置 w 为 NaN，原值槽写原位置与原点大小；被捕获的平直槽取各顶点自己的值、没被捕获的取 provoking 顶点的值；三角形带奇数号三角形按流输出次序发出；拆段后每次调用记 1 个三角形，顶点与域着色器两种来源各按 v10 编一遍）与 `test_fs_flat_input_slots`。尚未上板运行，输入取 SDK 与规范的每种取值（provoking 顶点两种约定、三种输出图元、四种剔除模式）。
