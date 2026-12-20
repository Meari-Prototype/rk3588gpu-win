/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_gts.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -gts 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_qry.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与回读缓冲的建法（d12p_draw_target_create、d12p_draw_copy）、
 * 命令列表（d12p_draw_pass_create）、整资源转换（d12p_compute_transition）、
 * 清除色与三角颜色（d12p_draw_clear_color、d12p_draw_color_rgba）、视口与裁剪框
 * （d12p_draw_viewport、d12p_draw_scissor）、带输入汇编标志的空根签名
 * （d12p_gfx_fill_ia_rs、d12p_pso_open_rs）与两种缺省状态
 * （d12p_gfx_default_rasterizer、d12p_gfx_default_depth_stencil）、
 * 缓冲的建法（d12p_buffer_create）、执行与等待（d12p_cmd_execute_wait）、图形着色器的
 * 查表（d12p_gfx_find）与 DRAW 命令签名的建法（d12p_indir_signature，-indir 一组）。
 * 子测试由图形组共用的运行器 d12p_gfx_run_group 运行，设备建在 11_0 上，整组 SKIP 的
 * 规则与 -draw 相同。本组自带六十三份着色器（d3d12probe_gts_dxil.h，HLSL 在 hlsl目录）：几何类四项用的七份（gts_clip 的像素着色器复用 -gfx 的 gfx_color_ps）、细分
 * 十四项用的五十份（七个顶点、二十三个外壳、十三个域、六个像素与一个直通几何；其中
 * gts_tess_fxc_vs、gts_tess_fxc_hs、gts_tess_fxc_ds 与 gts_tess_fxc_ps 四份由 fxc 按
 * SM 5.0 编——gts_tess_fxc 一项的四个阶段都编成 DXBC，运行时拒绝 DXBC 与 DXIL 在同一
 * 份管线状态里混用——其余由 dxc 按各自的阶段档编）与流输出六项用的三份（gts_so_vs 的
 * 顶点、gts_so_gs 的几何与 gts_so_ds_ds 的域），以及带邻接拓扑一项用的三份（gts_adj_vs
 * 的顶点、gts_adj_line_gs 与 gts_adj_tri_gs 的几何，像素段复用 gts_color_ps）。带外壳与
 * 域段的管线状态由本文件
 * 自带的 d12p_gts_pso_create 建立
 * （d3d12probe_gfx.h 的描述结构没有外壳与域两个阶段），其余填写与那里的 d12p_gfx_create
 * 相同；带流输出声明的管线状态另经它填 D3D12_STREAM_OUTPUT_DESC。gts_tess_spacing、
 * gts_tess_cull 与 gts_tess_cp 三项经一份根 UAV（u0、space0，
 * 域段可见）读写默认堆上的缓冲：每次绘制前经上传堆的全 0 拷贝清零、绘制后拷进回读堆
 * 的一次区间，判定都在主机侧做。
 *
 * 几何：一张单采样 64×64 的 R8G8B8A8_UNORM 提交纹理作渲染目标，每段先清为黑，整张
 * 一个视口与裁剪框（gts_vp、gts_vp_vs 与 gts_tess_vp 两个）。像素中心在 NDC 的
 * ((x + 0.5) / 32 - 1, 1 - (y + 0.5) / 32)，NDC 的 0.25 是 16 个像素。
 *
 * 几何着色器：D3D11.3 功能规范 13.3 规定几何着色器只能输出点、线段条与三角条，一条
 * 三角带的顶点数是 [maxvertexcount] 声明的上限；15.8.1 规定视口与裁剪框按图元从几何
 * 着色器输出的 SV_ViewportArrayIndex 选，取值表在 24.5（只能是几何着色器输出、必须是
 * 标量）；15.7 规定同一个下标选裁剪框，每个图元只用一个裁剪框。15.4.3 规定裁剪距离
 * 插值之后小于 0 的部分不被光栅化。
 *
 * 细分：D3D11.3 功能规范 11.7 规定外壳与域段同时存在才启用细分，此时输入装配必须是
 * 补丁拓扑；外壳段的声明定输入与输出控制点数、域、划分与输出拓扑；10.10 规定各域的
 * 细分因子排列（等值线的两个因子都在 SV_TessFactor 里：线密度与线细节，没有
 * SV_InsideTessFactor）；11.7.9.1 规定补丁拓扑时 SV_PrimitiveID 从外壳段起是补丁号；
 * 11.7.11 规定剔除与因子的钳制（任一边因子 <= 0 或 NaN 时剔除补丁；内因子为 NaN
 * 按下限钳制、不剔除）；11.7.13 规定域点坐标是 16 位定点，且 (1-U') 须恰等于 U。
 *
 * 子测试：
 *   gts_gs      顶点着色器输出 NDC 原点处的一个点（点列表，Draw(1, 1, 0, 0)），几何着色器
 *               把它扩成以该点为中心、NDC 半宽 16/64 的三角带（4 个顶点），顶点色绿。判
 *               第 24～39 列与行的像素区全绿、其余全黑。四边形的边落在像素中心之间，
 *               所有像素都判。
 *   gts_vp      两个视口（左半、右半）与两个对应的裁剪框，输入两个点（Draw(2, 1, 0, 0)），
 *               几何着色器把每个点扩成覆盖整个视口的三角带，SV_ViewportArrayIndex 取
 *               SV_PrimitiveID，顶点色按视口号取红与绿。判左半全红、右半全绿。
 *   gts_vp_vs   不带几何段。顶点着色器按顶点号画两个覆盖整张 NDC 的大三角形，前三个顶点
 *               的 SV_ViewportArrayIndex 为 0、后三个为 1（Draw(6, 1, 0, 0)），像素着色器
 *               按视口号取红与绿。像素段的输入结构与顶点段的输出结构相同（SV_Position
 *               在前、SV_ViewportArrayIndex 在后），两段签名里视口号都在寄存器 1：运行时
 *               建管线状态时要求同一语义在前后两段落在同一个寄存器，否则以 E_INVALIDARG
 *               拒绝。视口与裁剪框同 gts_vp，判左半全红、右半全绿。设备的
 *               1006 的 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithout
 *               GSEmulation 为假时打 SKIP 并写 reason=vp_rt_index_cap，不计入；为真而建
 *               管线状态失败时判失败，WARP 与硬件适配器同样判。
 *   gts_clip    不带几何段。顶点着色器按顶点号生成覆盖整张的两个三角形，SV_ClipDistance0
 *               取位置的 x（NDC 的 x），因此 NDC 的 x 小于 0 的左半被裁掉。判左半（第
 *               0～30 列）全黑、右半（第 33～63 列）为三角颜色；第 31 与 32 列落在裁剪
 *               平面上，边界像素的取舍由运行时决定，不判。
 *   gts_adj     四种带邻接的拓扑（LINELIST_ADJ、LINESTRIP_ADJ、TRIANGLELIST_ADJ、
 *               TRIANGLESTRIP_ADJ）各画一个图元，顶点来自顶点缓冲（像素坐标与颜色），线
 *               的两种用 LINE 类型的管线状态、三角形的两种用 TRIANGLE 类型的。两种情形
 *               各画进一张目标，画面都是静止的色块：
 *               情形 A 不带几何段：只画真顶点，线段 (10,18.5)-(24,18.5) 红、
 *               (10,40.5)-(24,40.5) 蓝，三角形 (36,6)(58,6)(58,28) 绿、
 *               (36,36)(58,36)(58,58) 黄，邻接顶点（白色）在图元外侧。判线段中段的
 *               第 12～21 列为线色（端点附近与相邻两行不判）、三角形内侧超过 1 个像素
 *               处为三角形色、其余全黑（邻接顶点被当作图元的顶点画出时，多出的线段与
 *               三角形落在判黑的像素上）。
 *               情形 B 带几何段：gts_adj_line_gs（lineadj 输入）把线段扩成上下各 3 个
 *               像素的矩形，gts_adj_tri_gs（triangleadj 输入）画三个真顶点的三角形；
 *               颜色逐通道读邻接顶点（每个邻接顶点只有被读的通道是 0 或 1，其余 0.5），
 *               期望红、黄、绿、青，读错顶点或次序时对应通道是 128。三角形带只有一个
 *               图元时几何段的输入次序是 0、1、2、5、4、3（Vulkan 规范 drawing.adoc 的
 *               Triangle Strips With Adjacency；vkd3d-proton 把 D3D 的带邻接拓扑原样
 *               换成 Vulkan 的，两边次序相同）。矩形的边在像素边界上，全部判；三角形
 *               按内侧与外侧超过 1 个像素判。
 *               两种情形都通过才判 PASS。本驱动上情形 B 建不成带几何段的管线状态时打
 *               SKIP 并写 reason=gs_pso；WARP 上判失败。
 *   gts_tess_quad   4 控制点的补丁（控制点在 NDC 四角），四边形域、整数划分、因子全 4、
 *                    顺时针三角；域段对四个控制点双线性插值出位置、颜色取 (u, v, 0.5, 1)。
 *                    判全部 4096 个像素的各通道与公式 u=(x+0.5)/64、v=(y+0.5)/64 的
 *                    UNORM8 值相差不超过 1（插值的舍入）。
 *   gts_tess_points  四边形域、整数因子 2、点模式；域段把域点 (u,v) 放到像素中心
 *                    (8+24u+0.5, 8+24v+0.5)。判 (8, 20, 32) 两两组合的 9 个像素为绿色、
 *                    其余为清除色，4096 个像素都判。
 *   gts_tess_lines   等值线域、线密度 4、线细节整数 1；线 i 画在第 4 列左缘（x=4）到
 *                    第 60 列左缘（x=60）、连续像素行 8+48v 的中心（v=i/4）。判四行
 *                    （8、20、32、44）的第 6～57 列为红色、这四行以外全为清除色；端点
 *                    附近与行内其余列不判，共判 4048 个像素。WARP 的等值线细分不产出
 *                    图元，这一项在 WARP 上整项打 SKIP 并写 reason=warp_isoline，不计入。
 *   gts_tess_winding 三角域、因子 1，域段位置取 u·A+v·B+w·C（A、B、C 围出一个盖住整张
 *                    的顺时针三角形）；两份外壳（triangle_cw、triangle_ccw）共用其余各段，
 *                    各画进一个 32×64 的半区，剔除背面、FrontCounterClockwise 为假。
 *                    分析期望：顺时针的一半（左半）画出、逆时针的一半（右半）被剔除
 *                    （规范 11.7.15 的输出拓扑与 D3D 的正面判法）；4096 个像素都判。
 *   gts_tess_primid  3 个 16×16 像素的四边形补丁 × 2 个实例（实例经顶点段整体下移 16 行），
 *                    四边形域、整数因子 1；像素段按 SV_PrimitiveID 取 R=(pid%3)*0.25+0.25。
 *                    判三个条带（第 0～47 列 × 第 0～31 行）的 R 为 64、128、191、两个
 *                    实例相同，其余为清除色，4096 个像素都判。
 *   gts_tess_gs      三角域、因子 1、3 个补丁（每个补丁画出的三角形在它自己的 16×16
 *                    条带之内），几何段直通并按几何输入的 SV_PrimitiveID 取色，R 的
 *                    期望值同 gts_tess_primid（64、128、191），判像素中心落在哪个补丁
 *                    的三角形内。本驱动上建不成带几何段与细分的管线状态时打 SKIP 并写
 *                    reason=tess_gs_pso。
 *   gts_tess_vp      两个视口（左半、右半），2 个各自覆盖整张 NDC 的四边形补丁，域段输出
 *                    SV_ViewportArrayIndex = SV_PrimitiveID，像素段按视口号取红与绿。
 *                    判左半全红、右半全绿，4096 个像素都判。设备的 1006 视口号一位为假时
 *                    打 SKIP 并写 reason=vp_rt_index_cap（照 gts_vp_vs）。
 *   gts_tess_spacing 等值线的划分与域点：十次绘制各一个 2 控制点的补丁，域段把每个域点的
 *                    SV_DomainLocation 的 (u,v) 原样写进根 UAV（原子计数器取下标）。前八次
 *                    线密度 1、线细节按四种划分各取一档（整数 3、整数 2.5、2 的幂 3、
 *                    分数奇 3.5、分数偶 4.5、整数 100、分数偶 1、分数奇 64；段数按规范
 *                    11.7.10 依次是 3、3、3、5、6、64、2、63），判段数（去重后的不同 u
 *                    个数，段数 + 1）、整数与 2 的幂的 u 逐位
 *                    等于 i/段数的 16 位定点浮点；后两次整数线密度 4 与 70（细节 1），判
 *                    不同域点数 8 与 128、v 的取值 0、0.25、0.5、0.75 与 64 个不同的 v。
 *                    每一次都判不同 (u,v) 的个数，以及域段调用数落在 [不同域点数,
 *                    2 × 段数 × 线条数] 之内：输出拓扑是线，规范 20.4.7 规定调用数落在
 *                    "infinite cache & no cache" 两个数之间 [参考: 
 *                    ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:18156-18157]（下文
 *                    引规范行号都指这一份），同一
 *                    域点允许重复调用（下限是每点一次，上限是每条线段两个端点各一次）；
 *                    还判规范 11.7.13 的 clean 要求（每个 u 的 1-u 也在集合里）。像素不判。
 *                    判定按规范 10.10.4：SV_TessFactor 的第一个分量是线密度、第二个是线
 *                    细节 [参考: D3D11_3_FunctionalSpec.htm:11637-11638]；Microsoft 的 DXBC 解析把语义下标 0 定为
 *                    线密度、1 定为线细节 [参考: ext-src\D3D12TranslationLayer\DxbcParser\src\DXBCUtils.cpp:443-455]，
 *                    dxbc-spirv 同样（[参考: ext-src\dxbc-spirv\dxbcdxbc_io_map.cpp:1071-1072]）。WARP 按互换的次序读两个因子，Intel
 *                    UHD 770 的结果与 WARP 相同，NVIDIA 与规范相同；风险：WARP 是
 *                    Microsoft 的实现，它与另一家硬件一致而与规范相反，若规范的这一句
 *                    不是运行时的实际约定，本项的期望要按 WARP 改。这一项在 WARP 上整项
 *                    打 SKIP 并写 reason=warp_isoline（实测的十次不同域点数写在
 *                    stage=warp_isoline 行），不计入；其余适配器按规范完整判定。
 *   gts_tess_cull    剔除：三角域、整数划分的 5 个补丁一次绘制，第一条边的因子依次
 *                    0、-1、NaN、4、4，第五个补丁的内因子是 NaN（三条边 4）。域段按
 *                    SV_PrimitiveID 对根 UAV 的第 pid 个双字原子加一。判前三个计数为 0
 *                    （补丁被剔除，规范 11.7.11.2）、第四个落在 [19, 72]（19 个不同域点、
 *                    24 个三角形）、第五个落在 [13, 36]（内因子为 NaN 按下界 1 钳制、不剔除，
 *                    11.7.11.3：内区收成一个中心点，13 个不同域点、12 个三角形）；两个范围
 *                    的下限与上限是规范 20.4.7 的 "infinite cache & no cache"（第
 *                    18156～18157 行）：每个不同域点一次与每个三角形的每个顶点各一次。
 *                    所有适配器同样判定。像素不判。
 *   gts_tess_cp      控制点与补丁常量：N=1、3、4、16、32 各一份外壳（输入与输出控制点
 *                    同为 N），每份画 2 个补丁；顶点缓冲第 e 个元素的值是 e+1，经顶点段
 *                    进外壳段，补丁常量阶段求 N 个输入控制点的和，域段把和按补丁号写进
 *                    根 UAV。判两个补丁的和是 N*(p*N) + N*(N+1)/2（补丁 p 的控制点是
 *                    p*N+1～p*N+N 的等差数列之和）。原计划的输出控制点 0 的一份外壳（输入
 *                    3 个控制点）被 dxc 以 control points 数不在 [1..32] 拒绝，这一份去掉
 *                    （README 有记录）。像素不判。
 *   gts_tess_stats   管线统计：四边形域、整数划分、因子全 4、2 个 16×16 像素的补丁
 *                    （整块在视口内），D3D12_QUERY_TYPE_PIPELINE_STATISTICS 前后包住
 *                    这一次绘制。每补丁 25 个不同域点、32 个三角形。判（规范 20.4.7）
 *                    HSInvocations 为 2、DSInvocations 在 [50, 192]（"infinite cache &
 *                    no cache" 两界，第 18156～18157 行：下限是不同域点数，上限是每个
 *                    三角形的每个顶点各一次）、CInvocations 与
 *                    CPrimitives 都是 64（细分之后的三角形，都不被裁剪），其余七项只
 *                    打印。所有适配器同样判定。统计查询堆建不成时打 SKIP 并写
 *                    reason=query_heap（WARP 上同一情况判失败），不计入。
 *   gts_tess_fxc     fxc 编的管线：与 gts_tess_quad 同形的四边形域补丁，四个阶段都用
 *                    fxc 编的 SM 5.0（外壳带分叉与合并阶段；顶点与像素也编 DXBC，因为
 *                    运行时拒绝 DXBC 与 DXIL 混在同一份管线状态里，WARP 实测以
 *                    E_INVALIDARG 拒绝）。判据与 gts_tess_quad 相同（全部像素的渐变）。
 *                    明细行从容器的程序块（SHEX）读出四个阶段的主次版本（开发板上由
 *                    驱动日志取回运行时交给驱动的程序版本，与此行对照）。
 *   gts_tess_indirect 间接绘制：DRAW 命令签名（步长 16，一个 D3D12_DRAW_ARGUMENTS）分两次
 *                    ExecuteIndirect 画 gts_tess_quad 的补丁（4 顶点）与 gts_tess_gs 的
 *                    形状（9 顶点），各画进一张目标。判两张读回与直接绘制的期望逐像素
 *                    相同（quad 的渐变与 gs 的补丁号三角形）。命令签名建不成时打 SKIP
 *                    并写 reason=indirect_draw（WARP 上判失败），不计入。
 *   gts_tess_queues  双队列：两条直接队列各录一张命令列表，各画一次 gts_tess_quad 的补丁
 *                    与一次线框填充（WIREFRAME）的细分三角（线框绿、画在渐变之上），画进
 *                    各自的目标；两条一起提交、各自等待，重复 20 遍。判每一遍两边读回的
 *                    渐变不符像素数（线框覆盖的像素）都与第一遍相同且小于整张（线框一项
 *                    只判覆盖的像素数稳定）。
 *   gts_so_vs       没有几何段、一块 72 字节的流输出缓冲。顶点着色器按顶点号写位置与
 *                   TEXCOORD0 = (v, 2v, 3v, 7)；声明是位置的 xy、一个间隔（输出内存不变）
 *                   与 TEXCOORD0 的 yzw，步长 24。画一个三角形，判 3 个顶点的 72 字节与
 *                   填充大小 72。
 *   gts_so_gs       几何段两块缓冲、两条流：几何段有两个 PointStream 输出参数（dxc 交出的
 *                   DXIL 里 OutputStreamMask=3），每次调用只往一条流发点（pid 偶数走流 0、
 *                   奇数走流 1）。TEXCOORD0 = (pid, 1, 2, 3) 写进流 0 的缓冲 0（步长 16）、
 *                   TEXCOORD1 = (10·pid, 10·pid + 1) 写进流 1 的缓冲 1（步长 8），画 4 个
 *                   点：判缓冲 0 的两项与缓冲 1 的两项，填充大小 32、16。流 2 与流 3 的端到端
 *                   覆盖缺失；这两个流号按同一段换算代码处理，几何段的行偏移在规则头的
 *                   单测里以流 2 覆盖。
 *   gts_so_append   续写与放不下：360 字节的缓冲先画 2 个三角形，再在一条
 *                   SO_STATISTICS_STREAM0 查询里画 4 个三角形。判填充大小 360、第二次绘制
 *                   从偏移 144 续写、只写入 3 个整三角形、查询的数出来 3 与需要 4。
 *   gts_so_stats    跨渲染通道累加：流 0、1、2 的三条查询在第一次绘制之前开始，画 2 个点，
 *                   插一次与查询无关的 16 字节缓冲拷贝断开渲染通道，再画 2 个点，结束并
 *                   解析。每次绘制各给流 0 与流 1 发一个点（SV_PrimitiveID 按绘制从 0 起，
 *                   pid 0 走流 0、pid 1 走流 1），判流 0 与流 1 的数出来与需要的图元数都是 2、
 *                   流 2 都是 0；两块缓冲各两项，填充大小 32、16。
 *   gts_so_norast   不光栅化：与 gts_so_vs 同一份着色器与声明，RasterizedStream 为
 *                   D3D12_SO_NO_RASTERIZED_STREAM、没有像素段。判流输出与 gts_so_vs 相同，
 *                   且渲染目标的 4096 个像素全黑。
 *   gts_so_ds       域段直接带流输出：三个控制点的三角补丁、整数划分、因子全 1，域段输出
 *                   位置与 TEXCOORD0 = (u, v, w, 1)，步长 16。判填充大小 48、三个域点的
 *                   (u, v, w) 作为集合等于三个角（次序不判）。
 *   gts_patch_gs    未细分的补丁送几何段（D3D11.3 功能规范 11.8.1.1）：拓扑类型 PATCH、
 *                   没有外壳与域段，3_CONTROL_POINT_PATCHLIST 画 7 个顶点（两个整补丁加
 *                   一个不成补丁的控制点）。gts_adj_vs 换坐标，gts_patch_gs（InputPatch<,3>）
 *                   以三个控制点为顶点出一个三角形，颜色 R、G、B 依次取控制点 0、1、2 的
 *                   同名通道（每个控制点只有被读的通道是 0 或 1，其余 0.5）。运行时不收补丁
 *                   拓扑配几何段而光栅化打开的管线状态（E_INVALIDARG），几何段的输出改经
 *                   流输出取回：没有像素段、RasterizedStream 为 D3D12_SO_NO_RASTERIZED_STREAM，
 *                   捕获位置 xy 与颜色（步长 24）。判填充大小 144（两个三角形 6 个顶点，
 *                   第 7 个控制点不成补丁、不出）与 6 个顶点逐字相同。本驱动已实现补丁输入，
 *                   管线状态建不成时在所有适配器上判失败并写 reason=patch_gs_pso（不打
 *                   SKIP）。不符时另打 stage=dump 行，列出读回的全部 42 个双字。
 *   gts_patch_gs_tri gts_patch_gs 的对照：几何段逻辑相同、输入为三角形（gts_patch_tri_gs），
 *                   同一组 7 个顶点按三角形列表画，流输出、判据与期望值都相同，建不成同样判
 *                   失败。两项一过一不过时，错误只在补丁输入一侧。
 *   gts_patch_so    未细分的补丁直送流输出（规范 11.8.1.2）：拓扑类型 PATCH、没有外壳、域与
 *                   几何段，与 gts_so_vs 同一份顶点段与声明（步长 24），RasterizedStream 为
 *                   D3D12_SO_NO_RASTERIZED_STREAM。3_CONTROL_POINT_PATCHLIST 画 7 个顶点，
 *                   缓冲 168 字节（放得下 7 个顶点）：每个控制点作一个顶点写进缓冲，只写
 *                   整补丁，判填充大小 144、前 6 个顶点逐字与 gts_so_vs 的公式相同。没有
 *                   几何段，不属可跳过的项：管线状态建不成时在所有适配器上判失败并写
 *                   reason=pso。
 *   gts_patch_so_full 同一份管线状态、120 字节缓冲（5 个顶点），在一条 SO_STATISTICS_STREAM0
 *                   查询里画 7 个顶点（两个整补丁）。规范 11.8.1.2 只写整补丁：判填充大小 72、
 *                   前 3 个顶点与公式相同、其后 2 个顶点保持填充值、查询数出来 1 与需要 2
 *                   （WARP 实测按补丁计）。建不成时同 gts_patch_so 判失败。
 *   gts_patch_indirect gts_patch_gs 的间接绘制：管线状态、输入、流输出与判据都与
 *                   gts_patch_gs 相同，绘制改为一次 ExecuteIndirect（DRAW 命令签名、步长 16，
 *                   参数 7、1、0、0 与直接绘制相同）。图元数由驱动在 GPU 上按控制点数算，
 *                   判的仍是两个整补丁的 6 个顶点与填充大小 144。命令签名或参数缓冲建不成
 *                   时判失败并写 reason=indirect_draw（不打 SKIP），管线状态建不成同
 *                   gts_patch_gs。
 *
 * 本驱动建几何着色器或带几何段的管线状态失败时，gts_gs、gts_vp、gts_so_gs 与 gts_so_stats
 * 打 SKIP 并写 reason=gs_pso hr=...；gts_so_ds 建外壳、域着色器或带细分的管线状态失败时
 * 打 SKIP 并写 reason=ds_pso；WARP 上同一情况判失败。gts_clip 不依赖几何段，建对象失败在
 * 本驱动上也判失败。细分十四项在本驱动上建外壳、域着色器或带细分的管线状态失败时打 SKIP
 * 并写 reason=tess_pso hr=...（gts_tess_gs 写 reason=tess_gs_pso；gts_tess_indirect 的
 * 命令签名建不成时写 reason=indirect_draw；gts_tess_stats 的统计查询堆建不成时写
 * reason=query_heap）；WARP 上同一情况判失败。gts_tess_lines、gts_tess_spacing 在 WARP
 * 上整项打 SKIP 并写 reason=warp_isoline（WARP 与规范 10.10.4 的因子次序相反，依据与
 * 风险见上面 gts_tess_spacing 一条），实测值写进 stage= 行，不计入；其余适配器按规范完整
 * 判定。
 * 每项结束时核对设备未被移除。
 */
#ifndef D12PROBE_GTS_H
#define D12PROBE_GTS_H

#include "d3d12probe_gts_dxil.h"

/* 明细行的前缀 */
#define D12P_GTS_TAG "D12P-GTS"

/* 本组用到的两个顶点色：gts_gs 的四边形绿，gts_vp 的左半红、右半绿 */
static const unsigned char d12p_gts_red_rgba[4] = { 255, 0, 0, 255 };
static const unsigned char d12p_gts_green_rgba[4] = { 0, 255, 0, 255 };

/* 本组自带的一份着色器的查表（由 -Set gts 生成） */
static const struct d12p_pso_dxil *
d12p_gts_find(const char *name)
{
   for (unsigned i = 0; i < d12p_gts_dxil_count; i++) {
      if (strcmp(d12p_gts_dxil_table[i].name, name) == 0)
         return &d12p_gts_dxil_table[i];
   }
   return NULL;
}

/* 一项的全部对象。why 非空表示建对象失败，内容为失败的一步与 hr。 */
typedef struct D12P_GTS_ITEM {
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   char why[192];
} D12P_GTS_ITEM;

static void
d12p_gts_item_destroy(D12P_GTS_ITEM *it)
{
   if (it->pso != NULL)
      it->pso->lpVtbl->Release(it->pso);
   if (it->rs != NULL)
      it->rs->lpVtbl->Release(it->rs);
   d12p_draw_pass_destroy(&it->pass);
   d12p_draw_target_destroy(&it->t);
   memset(it, 0, sizeof(*it));
}

/* 带外壳与域段的图形管线状态建立：填写与 d3d12probe_gfx.h 的 d12p_gfx_create 同一套
 * 缺省值与次序（混合、光栅器与深度模板由调用方给出），另把 HS 与 DS 填上——那里的
 * 描述结构没有外壳与域两个阶段，句柄只能保持为空。一个 R8G8B8A8_UNORM 渲染目标、
 * 单采样、库引用与标志位为 0；layout 为空时没有输入布局（gts_tess_cp 的 VALUE 一列
 * 由调用方给出）；so 为空时没有流输出声明（流输出的六项由调用方给出）。 */
static HRESULT
d12p_gts_pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                    const struct d12p_pso_dxil *hs, const struct d12p_pso_dxil *ds,
                    const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps,
                    D3D12_PRIMITIVE_TOPOLOGY_TYPE topo, const D3D12_RASTERIZER_DESC *rast,
                    const D3D12_DEPTH_STENCIL_DESC *dst, const D3D12_INPUT_LAYOUT_DESC *layout,
                    const D3D12_STREAM_OUTPUT_DESC *so, ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   if (vs != NULL) {
      desc.VS.pShaderBytecode = vs->bytes;
      desc.VS.BytecodeLength = vs->size;
   }
   if (hs != NULL) {
      desc.HS.pShaderBytecode = hs->bytes;
      desc.HS.BytecodeLength = hs->size;
   }
   if (ds != NULL) {
      desc.DS.pShaderBytecode = ds->bytes;
      desc.DS.BytecodeLength = ds->size;
   }
   if (gs != NULL) {
      desc.GS.pShaderBytecode = gs->bytes;
      desc.GS.BytecodeLength = gs->size;
   }
   if (ps != NULL) {
      desc.PS.pShaderBytecode = ps->bytes;
      desc.PS.BytecodeLength = ps->size;
   }
   d12p_gfx_default_blend(&desc.BlendState);
   desc.RasterizerState = *rast;
   desc.DepthStencilState = *dst;
   desc.SampleMask = 0xFFFFFFFFu;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = topo;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = 0;
   if (layout != NULL)
      desc.InputLayout = *layout;
   if (so != NULL)
      desc.StreamOutput = *so;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 带流输出标志的空根签名：版本与参数个数同 d12p_gfx_fill_ia_rs，另加
 * D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT。运行时对带流输出声明的管线状态要求
 * 根签名有这一位，缺了以 E_INVALIDARG 拒绝（电脑上 WARP 实测，调试层的校验信息为
 * "uses stream-output, but the root signature does not have the
 * D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT flag set"）。 */
static void
d12p_gts_fill_so_rs(D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   d12p_gfx_fill_ia_rs(ver);
   ver->Desc_1_2.Flags |= D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
}

/* 建一项的全部对象并打印明细行。hs 与 ds 成对（都给或都不给，细分的十四项），gs 可空
 * （gts_clip 不带几何段）。cull 是剔除模式（细分的绕向核对用背面剔除），pso_reason 是
 * 建管线状态失败时写进原因串里的 reason=（gs_pso、tess_pso、tess_gs_pso 或
 * indirect_draw）；uav_param 非 NULL 时根签名换成这一个参数（域段可见的根 UAV，
 * gts_tess_spacing、gts_tess_cull 与 gts_tess_cp 三项），NULL 时用带输入汇编标志的
 * 空根签名。深度关；输入布局由调用方经 layout 给（其余项没有输入布局）；流输出声明
 * 由调用方经 so 给（流输出的六项），NULL 时没有声明。
 * 建不齐时打印 SKIP 行（本驱动上，带几何段或带外壳与域段的项）或判失败（WARP 上；
 * 其余项一律判失败），返回 0，调用方直接结束这一项。SKIP 行的原因末尾另加
 * d12p_gts_skip_note（非空时，例如同一项里已经通过的情形）。 */
static const char *d12p_gts_skip_note;

/* 非 0 时带几何段的项建不齐也判失败、不打 SKIP（本驱动已实现、必须建得成的项在调用
 * d12p_gts_item_create 前后置 1 与清 0）。原因仍写调用方给的 pso_reason。 */
static int d12p_gts_required;

static int
d12p_gts_item_create(unsigned idx, const char *test, ID3D12Device *dev, const struct d12p_pso_dxil *vs,
                     const struct d12p_pso_dxil *hs, const struct d12p_pso_dxil *ds,
                     const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps,
                     D3D12_PRIMITIVE_TOPOLOGY_TYPE topo, D3D12_CULL_MODE cull, const char *pso_reason,
                     const D3D12_ROOT_PARAMETER *uav_param, const D3D12_INPUT_LAYOUT_DESC *layout,
                     const D3D12_STREAM_OUTPUT_DESC *so, D12P_GTS_ITEM *it)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   const char *stage = "", *t_stage = "", *r_stage = "";
   HRESULT target_hr, pass_hr, rs_hr = E_FAIL, pso_hr = E_FAIL, removed;
   int shaders_ok, optional, skippable, ok;

   memset(it, 0, sizeof(*it));

   target_hr = d12p_draw_target_create(dev, &it->t, &stage);
   t_stage = stage;
   pass_hr = d12p_draw_pass_create(dev, &it->pass);
   shaders_ok = d12p_pso_container_ok(vs) && (ps == NULL || d12p_pso_container_ok(ps)) &&
                (hs == NULL || d12p_pso_container_ok(hs)) &&
                (ds == NULL || d12p_pso_container_ok(ds)) &&
                (gs == NULL || d12p_pso_container_ok(gs));
   if (SUCCEEDED(target_hr) && SUCCEEDED(pass_hr) && shaders_ok) {
      stage = "rs";
      if (uav_param != NULL) {
         memset(&ver, 0, sizeof(ver));
         ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
         ver.Desc_1_0.NumParameters = 1;
         ver.Desc_1_0.pParameters = uav_param;
         ver.Desc_1_0.NumStaticSamplers = 0;
         ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
      } else if (so != NULL) {
         d12p_gts_fill_so_rs(&ver);
      } else {
         d12p_gfx_fill_ia_rs(&ver);
      }
      rs_hr = d12p_pso_open_rs(dev, &ver, &it->rs, &stage);
      r_stage = stage;
      if (SUCCEEDED(rs_hr) && it->rs == NULL)
         rs_hr = E_FAIL;
   }
   if (SUCCEEDED(rs_hr) && it->rs != NULL) {
      d12p_gfx_default_rasterizer(&rast);
      rast.CullMode = cull;
      d12p_gfx_default_depth_stencil(&dss);
      dss.DepthEnable = FALSE;
      dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      stage = "pso";
      pso_hr = d12p_gts_pso_create(dev, it->rs, vs, hs, ds, gs, ps, topo, &rast, &dss, layout, so,
                                   &it->pso);
      if (SUCCEEDED(pso_hr) && it->pso == NULL)
         pso_hr = E_FAIL;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   printf(D12P_GTS_TAG " a%u test=%s stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx shader=%s", idx, test, (unsigned long)target_hr, (unsigned long)pass_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, vs != NULL ? vs->name : "-");
   if (hs != NULL)
      printf(",%s", hs->name);
   if (ds != NULL)
      printf(",%s", ds->name);
   if (gs != NULL)
      printf(",%s", gs->name);
   if (ps != NULL)
      printf(",%s", ps->name);
   printf(" row_pitch=%u removed=0x%08lx\n", it->t.fp.Footprint.RowPitch, (unsigned long)removed);

   /* 带几何段或带外壳与域段的项在本驱动上可能不支持：建不齐时打 SKIP，不计入 RESULT
    * 的 pass 与 fail；WARP 上、或调用方置了 d12p_gts_required 时同一情况判失败。其余项
    * 不依赖这类支持，一律判失败。 */
   optional = (gs != NULL || hs != NULL);
   skippable = optional && !d12p_gts_required;
   if (FAILED(target_hr))
      snprintf(it->why, sizeof(it->why), "reason=target stage=%s hr=0x%08lx", t_stage, (unsigned long)target_hr);
   else if (FAILED(pass_hr))
      snprintf(it->why, sizeof(it->why), "reason=pass hr=0x%08lx", (unsigned long)pass_hr);
   else if (!shaders_ok)
      snprintf(it->why, sizeof(it->why), "reason=shader shader=container missing");
   else if (FAILED(rs_hr))
      snprintf(it->why, sizeof(it->why), "reason=rs stage=%s hr=0x%08lx", r_stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr) && optional)
      snprintf(it->why, sizeof(it->why), "reason=%s hr=0x%08lx removed=0x%08lx", pso_reason, (unsigned long)pso_hr,
               (unsigned long)removed);
   else if (FAILED(pso_hr))
      snprintf(it->why, sizeof(it->why), "reason=pso hr=0x%08lx removed=0x%08lx", (unsigned long)pso_hr,
               (unsigned long)removed);

   ok = (it->why[0] == '\0');
   if (!ok) {
      if (skippable && !g_warp)
         printf("TEST %-12s SKIP %s%s%s\n", test, it->why, d12p_gts_skip_note != NULL ? " " : "",
                d12p_gts_skip_note != NULL ? d12p_gts_skip_note : "");
      else
         d12p_test(test, 0, it->why);
      d12p_gts_item_destroy(it);
   }
   return ok;
}

/* 一段录制的开始：渲染目标转到写状态、绑 RTV、清为黑、设整张的视口与裁剪框、根签名与
 * 管线状态。调用方在这之后设拓扑并绘制。 */
static void
d12p_gts_begin(D12P_GTS_ITEM *it)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;

   d12p_compute_transition(cl, it->t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &it->t.rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, it->t.rtv, d12p_draw_clear_color, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->SetGraphicsRootSignature(cl, it->rs);
   cl->lpVtbl->SetPipelineState(cl, it->pso);
}

/* 映射回读缓冲，按 want 逐像素比对，每通道容差 1。judged 是判过的像素数，mismatch 是
 * 不符的像素数；bad_x、bad_y 与 got、expect 写出第一个不符像素的坐标、读回值与期望值
 * （全部符合时保持 0）。 */
static HRESULT
d12p_gts_read(const D12P_DRAW_TARGET *t, D12P_DRAW_WANT want, unsigned *judged, unsigned *mismatch,
              unsigned *bad_x, unsigned *bad_y, unsigned char got[4], unsigned char expect[4])
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *judged = 0;
   *mismatch = 0;
   *bad_x = 0;
   *bad_y = 0;
   memset(got, 0, 4);
   memset(expect, 0, 4);
   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         unsigned char exp[4];
         const unsigned char *g = (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                                  (SIZE_T)y * t->fp.Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

         if (!want(x, y, exp))
            continue;
         (*judged)++;
         for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
            const int d = (int)g[c] - (int)exp[c];

            if (d > 1 || d < -1) {
               if (*mismatch == 0) {
                  *bad_x = x;
                  *bad_y = y;
                  memcpy(got, g, 4);
                  memcpy(expect, exp, 4);
               }
               (*mismatch)++;
               break;
            }
         }
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 录完之后的收尾：拷到回读缓冲、关闭、执行加等待、读回比对、查设备状态，打印明细行
 * （不符时写出第一个不符像素的坐标、读回值与期望值）。返回 1 = 关闭、执行、等待、读回
 * 都成功且没有不符的像素。失败原因写进 why。 */
static int
d12p_gts_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_GTS_ITEM *it, D12P_DRAW_WANT want,
                char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D12P_CMD_RUN run;
   HRESULT close_hr, read_hr = E_FAIL, removed;
   unsigned judged = 0, mismatch = 0, bad_x = 0, bad_y = 0;
   unsigned char got[4], expect[4];
   int ok = 1;

   d12p_draw_copy(cl, &it->t);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
      read_hr = d12p_gts_read(&it->t, want, &judged, &mismatch, &bad_x, &bad_y, got, expect);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_GTS_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu read_hr=0x%08lx "
          "judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, judged, mismatch, bad_x, bad_y, got[0], got[1], got[2], got[3], expect[0],
          expect[1], expect[2], expect[3], (unsigned long)removed);

   if (FAILED(close_hr)) {
      ok = 0;
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (run.wait != WAIT_OBJECT_0) {
      ok = 0;
      d12p_cmd_stage_why(why, whysz, "run", &run);
   } else if (FAILED(read_hr)) {
      ok = 0;
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
   } else if (mismatch != 0) {
      ok = 0;
      snprintf(why, whysz, "judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", judged, mismatch,
               bad_x, bad_y, got[0], got[1], got[2], got[3], expect[0], expect[1], expect[2], expect[3]);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
   }
   return ok;
}

/* ---- 流输出 ------------------------------------------------------------------
 * 流输出缓冲是默认堆上的提交缓冲；填充大小是 32 位字节数，放在另一块默认堆缓冲的偏移
 * 0（4 字节），由 GPU 递增、主机读回。每项开始前经上传缓冲把数据缓冲填成
 * 0xCDCDCDCD、填充大小写 0，两块缓冲转到 STREAM_OUT；画完转到 COPY_SOURCE，把数据
 * 缓冲的全部字节与填充大小拷进回读缓冲，逐字比对。计数与数据共用 STREAM_OUT 状态
 * （DirectX 规范的 CountersAndQueries.md 在流输出查询一节写明这一点）。
 *
 * 一块缓冲的字节数都是 4 的倍数，比对按 32 位双字做：judged 是判过的双字数，
 * mismatch 是不符的双字数。没有声明的字节（间隔条目占的 4 字节、缓冲尾部）应保持
 * 填充图样 0xCDCDCDCD。 */

/* 数据缓冲里没有被流输出写到的字节的图样 */
#define D12P_GTS_SO_FILL 0xCDCDCDCDu

/* 一项的流输出缓冲组：数据缓冲与填充大小缓冲在默认堆上，上传源的前 bytes 字节是
 * 0xCDCDCDCD、其后 4 字节是 0，回读缓冲的前 bytes 字节接数据、其后 4 字节接填充大小。 */
typedef struct D12P_GTS_SO {
   ID3D12Resource *buf;
   ID3D12Resource *filled;
   ID3D12Resource *up;
   ID3D12Resource *rb;
   unsigned bytes;
} D12P_GTS_SO;

/* 一个单精度浮点的位型：期望值按着色器写出的浮点算，逐位比对 */
static UINT32
d12p_gts_f32(float x)
{
   UINT32 u;

   memcpy(&u, &x, sizeof(u));
   return u;
}

static void
d12p_gts_so_destroy(D12P_GTS_SO *s)
{
   if (s->rb != NULL)
      s->rb->lpVtbl->Release(s->rb);
   if (s->up != NULL)
      s->up->lpVtbl->Release(s->up);
   if (s->filled != NULL)
      s->filled->lpVtbl->Release(s->filled);
   if (s->buf != NULL)
      s->buf->lpVtbl->Release(s->buf);
   memset(s, 0, sizeof(*s));
}

/* 建一组流输出缓冲。bytes 是数据缓冲的字节数（4 的倍数）。返回第一个失败的调用。 */
static HRESULT
d12p_gts_so_create(ID3D12Device *dev, unsigned bytes, D12P_GTS_SO *s)
{
   D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不读这份上传源 */
   void *p = NULL;
   HRESULT hr;

   memset(s, 0, sizeof(*s));
   s->bytes = bytes;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, D3D12_RESOURCE_FLAG_NONE, &s->buf);
   if (FAILED(hr) || s->buf == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 4, D3D12_RESOURCE_FLAG_NONE, &s->filled);
   if (FAILED(hr) || s->filled == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, (UINT64)bytes + 4ull, D3D12_RESOURCE_FLAG_NONE,
                           &s->up);
   if (FAILED(hr) || s->up == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)bytes + 4ull, D3D12_RESOURCE_FLAG_NONE,
                           &s->rb);
   if (FAILED(hr) || s->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = s->up->lpVtbl->Map(s->up, 0, &none, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned i = 0; i < bytes / 4u; i++)
      ((UINT32 *)p)[i] = D12P_GTS_SO_FILL;
   ((UINT32 *)p)[bytes / 4u] = 0;
   s->up->lpVtbl->Unmap(s->up, 0, NULL);
   return S_OK;
}

/* 一项开始的录制：数据缓冲与填充大小缓冲转到 COPY_DEST 并填好，再转到 STREAM_OUT；
 * 前 n 个流输出缓冲视图写进 views 的对应槽，其余槽清零（大小 0 即不捕获）。 */
static void
d12p_gts_so_prepare(ID3D12GraphicsCommandList *cl, D12P_GTS_SO *const *so, unsigned n,
                    D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4])
{
   for (unsigned i = 0; i < 4; i++)
      memset(&views[i], 0, sizeof(views[i]));
   for (unsigned i = 0; i < n; i++) {
      d12p_compute_transition(cl, so[i]->buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      d12p_compute_transition(cl, so[i]->filled, D3D12_RESOURCE_STATE_COMMON,
                              D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, so[i]->buf, 0, so[i]->up, 0, so[i]->bytes);
      cl->lpVtbl->CopyBufferRegion(cl, so[i]->filled, 0, so[i]->up, so[i]->bytes, 4);
      d12p_compute_transition(cl, so[i]->buf, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_STREAM_OUT);
      d12p_compute_transition(cl, so[i]->filled, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_STREAM_OUT);
      views[i].BufferLocation = so[i]->buf->lpVtbl->GetGPUVirtualAddress(so[i]->buf);
      views[i].SizeInBytes = so[i]->bytes;
      views[i].BufferFilledSizeLocation = so[i]->filled->lpVtbl->GetGPUVirtualAddress(so[i]->filled);
   }
}

/* 一项结束的录制：两块缓冲转到 COPY_SOURCE，把数据与填充大小拷进回读缓冲 */
static void
d12p_gts_so_copy_out(ID3D12GraphicsCommandList *cl, D12P_GTS_SO *const *so, unsigned n)
{
   for (unsigned i = 0; i < n; i++) {
      d12p_compute_transition(cl, so[i]->buf, D3D12_RESOURCE_STATE_STREAM_OUT,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, so[i]->filled, D3D12_RESOURCE_STATE_STREAM_OUT,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, so[i]->rb, 0, so[i]->buf, 0, so[i]->bytes);
      cl->lpVtbl->CopyBufferRegion(cl, so[i]->rb, (UINT64)so[i]->bytes, so[i]->filled, 0, 4);
   }
}

/* 读回一块流输出缓冲：数据缓冲的全部双字拷进 out_words（调用方按 bytes 给足），填充
 * 大小写进 *filled。返回映射调用的结果。 */
static HRESULT
d12p_gts_so_read(const D12P_GTS_SO *s, UINT32 *out_words, unsigned *filled)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *filled = 0;
   all.Begin = 0;
   all.End = (SIZE_T)s->bytes + 4u;
   hr = s->rb->lpVtbl->Map(s->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(out_words, p, s->bytes);
   *filled = *(const UINT32 *)((const unsigned char *)p + s->bytes);
   s->rb->lpVtbl->Unmap(s->rb, 0, NULL);
   return S_OK;
}

/* 关闭、执行加等待，把 n 块缓冲的双字与填充大小按顺序读进 words[i] 与 filled[i]。
 * 返回 1 = 关闭、执行、等待与全部读回都成功；不成功时把原因写进 why，调用方不再比对，
 * 直接交给 d12p_gts_so_report。 */
static int
d12p_gts_so_exec(ID3D12Device *dev, D12P_GTS_ITEM *it, D12P_GTS_SO *const *so, unsigned n,
                 UINT32 *const words[2], unsigned filled[2], HRESULT *close_hr, D12P_CMD_RUN *run,
                 HRESULT *read_hr, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;

   *read_hr = E_FAIL;
   memset(run, 0, sizeof(*run));
   run->wait = WAIT_FAILED;
   *close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, run);
   if (FAILED(*close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)*close_hr);
      return 0;
   }
   if (run->wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", run);
      return 0;
   }
   *read_hr = S_OK;
   for (unsigned i = 0; i < n; i++) {
      *read_hr = d12p_gts_so_read(so[i], words[i], &filled[i]);
      if (FAILED(*read_hr))
         break;
   }
   if (FAILED(*read_hr)) {
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)*read_hr);
      return 0;
   }
   return 1;
}

/* 流输出六项共用的运行行：close_hr、fence_hr、wait、read_hr、判过的双字数、不符的
 * 双字数、各块缓冲的填充大小、判过的像素数与不符的像素数（不判像素的项写 0）与设备
 * 状态。reason 非空时判失败，内容写进 why。返回 1 = 通过。 */
static int
d12p_gts_so_report(unsigned idx, const char *test, ID3D12Device *dev, HRESULT close_hr,
                   const D12P_CMD_RUN *run, HRESULT read_hr, unsigned judged, unsigned mismatch,
                   const unsigned *filled, unsigned n, int px, unsigned px_judged,
                   unsigned px_mismatch, const char *reason, char *why, size_t whysz)
{
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   int ok = 1;

   printf(D12P_GTS_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx judged=%u mismatch=%u filled=",
          idx, test, (unsigned long)close_hr, (unsigned long)run->fence_hr, (unsigned long)run->wait,
          (unsigned long)read_hr, judged, mismatch);
   for (unsigned i = 0; i < n; i++)
      printf("%s%u", i == 0 ? "" : ",", filled[i]);
   if (px)
      printf(" px_judged=%u px_mismatch=%u", px_judged, px_mismatch);
   printf(" removed=0x%08lx\n", (unsigned long)removed);

   if (FAILED(close_hr)) {
      ok = 0;
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (run->wait != WAIT_OBJECT_0) {
      ok = 0;
      d12p_cmd_stage_why(why, whysz, "run", run);
   } else if (FAILED(read_hr)) {
      ok = 0;
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
   } else if (reason != NULL && reason[0] != '\0') {
      ok = 0;
      snprintf(why, whysz, "%s", reason);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
   }
   return ok;
}

/* 按顶点号算一份 24 字节的期望值：位置 x、位置 y、间隔占的一个双字、TEXCOORD0 的
 * 第 y、z、w 分量。位置的两个分量在顶点号 1、2 上取 1，其余取 -1。 */
static void
d12p_gts_so_vertex_words(unsigned v, UINT32 w[6])
{
   w[0] = d12p_gts_f32(v == 1u ? 1.0f : -1.0f);
   w[1] = d12p_gts_f32(v == 2u ? 1.0f : -1.0f);
   w[2] = D12P_GTS_SO_FILL;
   w[3] = d12p_gts_f32(2.0f * (float)v);
   w[4] = d12p_gts_f32(3.0f * (float)v);
   w[5] = d12p_gts_f32(7.0f);
}

/* 缓冲 0 的第 i 项：TEXCOORD0 的 (pid, 1, 2, 3)。entries 是缓冲 0 的项数，pid 给出
 * 每一项的点号（几何段按 pid 的奇偶分流，偶数走流 0）。 */
static void
d12p_gts_so_gs_words0(const unsigned *pid, unsigned entries, UINT32 *w)
{
   for (unsigned i = 0; i < entries; i++) {
      w[4u * i] = d12p_gts_f32((float)pid[i]);
      w[4u * i + 1] = d12p_gts_f32(1.0f);
      w[4u * i + 2] = d12p_gts_f32(2.0f);
      w[4u * i + 3] = d12p_gts_f32(3.0f);
   }
}

/* 缓冲 1 的第 i 项：TEXCOORD1 的 (10·pid, 10·pid + 1)。pid 给出每一项的点号（奇数走
 * 流 1）。 */
static void
d12p_gts_so_gs_words1(const unsigned *pid, unsigned entries, UINT32 *w)
{
   for (unsigned i = 0; i < entries; i++) {
      w[2u * i] = d12p_gts_f32(10.0f * (float)pid[i]);
      w[2u * i + 1] = d12p_gts_f32(10.0f * (float)pid[i] + 1.0f);
   }
}

/* 逐字比对 got 与 want（n 个双字），返回不符的双字数；第一个不符的双字（缓冲号、下标、
 * 读回值、期望值）写进 why。 */
static unsigned
d12p_gts_so_count(const UINT32 *got, const UINT32 *want, unsigned n, unsigned buf, char *why,
                  size_t whysz)
{
   unsigned mismatch = 0;

   for (unsigned i = 0; i < n; i++) {
      if (got[i] != want[i]) {
         if (mismatch == 0)
            snprintf(why, whysz, "buffer=%u word=%u got=0x%08lx want=0x%08lx", buf, i,
                     (unsigned long)got[i], (unsigned long)want[i]);
         mismatch++;
      }
   }
   return mismatch;
}

/* 比对不符时把读回的 n 个双字全部打出来（每行 6 个，行首是起始下标），便于判断错在
 * 哪个顶点、哪个分量。 */
static void
d12p_gts_so_dump(unsigned idx, const char *test, const UINT32 *got, unsigned n)
{
   for (unsigned i = 0; i < n; i += 6u) {
      printf(D12P_GTS_TAG " a%u test=%s stage=dump word=%u", idx, test, i);
      for (unsigned j = i; j < n && j < i + 6u; j++)
         printf(" 0x%08lx", (unsigned long)got[j]);
      printf("\n");
   }
}

/* 建一个指定类型、slots 个槽的查询堆 */
static HRESULT
d12p_gts_qheap_create(ID3D12Device *dev, D3D12_QUERY_HEAP_TYPE type, UINT slots, ID3D12QueryHeap **out)
{
   D3D12_QUERY_HEAP_DESC qd;

   memset(&qd, 0, sizeof(qd));
   qd.Type = type;
   qd.Count = slots;
   qd.NodeMask = 0;
   *out = NULL;
   return dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)out);
}

/* 读回解析进回读缓冲的流输出统计：每槽 16 字节，先写数出来的图元数再写需要的图元数。
 * 返回映射调用的结果。 */
static HRESULT
d12p_gts_so_stats_read(ID3D12Resource *rb, UINT slots, D3D12_QUERY_DATA_SO_STATISTICS *out)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   memset(out, 0, (size_t)slots * sizeof(*out));
   all.Begin = 0;
   all.End = (SIZE_T)slots * (SIZE_T)sizeof(*out);
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(out, p, (size_t)slots * sizeof(*out));
   rb->lpVtbl->Unmap(rb, 0, NULL);
   return S_OK;
}


/* gts_gs：几何着色器扩出的 16×16 像素是绿的（NDC 半宽 16/64），其余是清除色。
 * 四边形的边落在第 24 与 40 个像素中心之间，所有像素都判。 */
static int
d12p_gts_want_quad(unsigned x, unsigned y, unsigned char rgba[4])
{
   const int inside = (x >= 24 && x < 40 && y >= 24 && y < 40);

   memcpy(rgba, inside ? d12p_gts_green_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* gts_vp：左半（第 0～31 列）是视口 0 的红色，右半（第 32～63 列）是视口 1 的绿色。
 * 两个视口的边界在整像素上，所有像素都判。 */
static int
d12p_gts_want_viewport(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)y;
   memcpy(rgba, x < D12P_DRAW_SIZE / 2u ? d12p_gts_red_rgba : d12p_gts_green_rgba, 4);
   return 1;
}

/* gts_clip：裁剪距离是位置的 x，插值之后小于 0 的部分不画，因此左半是清除色、右半是
 * 三角颜色。第 31 与 32 列夹着裁剪平面，这两个像素的取舍由运行时决定，不判。 */
static int
d12p_gts_want_clip(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)y;
   if (x == 31 || x == 32)
      return 0;
   memcpy(rgba, x < D12P_DRAW_SIZE / 2u ? d12p_draw_clear_rgba : d12p_draw_color_rgba, 4);
   return 1;
}

/* gts_so_norast：不光栅化时渲染目标应保持清除色，4096 个像素全判 */
static int
d12p_gts_want_black(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)x;
   (void)y;
   memcpy(rgba, d12p_draw_clear_rgba, 4);
   return 1;
}

/* gts_tess_quad：控制点在 NDC 四角、双线性插值时像素中心的 (u,v) 恰为
 * ((x+0.5)/64, (y+0.5)/64)，颜色 (u, v, 0.5, 1)。全部像素都判，插值的舍入由读回的
 * 每通道容差 1 吸收。 */
static int
d12p_gts_tess_want_quad(unsigned x, unsigned y, unsigned char rgba[4])
{
   const float u = ((float)x + 0.5f) / 64.0f;
   const float v = ((float)y + 0.5f) / 64.0f;

   rgba[0] = (unsigned char)(u * 255.0f + 0.5f);
   rgba[1] = (unsigned char)(v * 255.0f + 0.5f);
   rgba[2] = 128;
   rgba[3] = 255;
   return 1;
}

/* gts_tess_points：整数因子 2 的域点只有 (u,v) ∈ {0, 0.5, 1}²，落到第 8、20、32 三行
 * 三列的 9 个像素中心；点图元各盖住所在的那一个像素，其余像素保持清除色。 */
static int
d12p_gts_tess_want_points(unsigned x, unsigned y, unsigned char rgba[4])
{
   const int lit = (x == 8 || x == 20 || x == 32) && (y == 8 || y == 20 || y == 32);

   memcpy(rgba, lit ? d12p_gts_green_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* gts_tess_lines：四条线在四行（8、20、32、44）上；判第 6～57 列为线色、四行以外全为
 * 清除色。端点附近（第 4、5、58、59 列）与行内其余列不判。 */
static int
d12p_gts_tess_want_lines(unsigned x, unsigned y, unsigned char rgba[4])
{
   if (y != 8 && y != 20 && y != 32 && y != 44) {
      memcpy(rgba, d12p_draw_clear_rgba, 4);
      return 1;
   }
   if (x < 6 || x > 57)
      return 0;
   memcpy(rgba, d12p_gts_red_rgba, 4);
   return 1;
}

/* gts_tess_winding：顺时针的一半（左半视口）画出为绿色，逆时针的一半（右半视口）被
 * 背面剔除、保持清除色。 */
static int
d12p_gts_tess_want_winding(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)y;
   memcpy(rgba, x < D12P_DRAW_SIZE / 2u ? d12p_gts_green_rgba : d12p_draw_clear_rgba, 4);
   return 1;
}

/* 细分的补丁号取色：三个 16×16 的条带（第 0～47 列）按补丁号取 64、128、191，
 * 其余像素是清除色。rows 是判定的行数（primid 两行实例、gs 一行）。 */
static void
d12p_gts_tess_pid_rgba(unsigned x, unsigned y, unsigned rows, unsigned char rgba[4])
{
   static const unsigned char tab[3] = { 64, 128, 191 };

   if (x < 48 && y < rows) {
      rgba[0] = tab[x / 16];
      rgba[1] = 0;
      rgba[2] = 0;
   } else {
      memcpy(rgba, d12p_draw_clear_rgba, 4);
   }
   rgba[3] = 255;
}

/* gts_tess_primid：三个条带 × 两行实例（实例 1 整体下移 16 行）。 */
static int
d12p_gts_tess_want_primid(unsigned x, unsigned y, unsigned char rgba[4])
{
   d12p_gts_tess_pid_rgba(x, y, 32u, rgba);
   return 1;
}

/* gts_tess_gs：期望与 primid 相同的三个补丁号取值，但每个补丁是一个三角域补丁，画出
 * 的三角形在它自己的 16×16 条带之内（底边贴条带下缘、顶点在上方远处）。判像素中心
 * 落在哪个补丁的三角形内：三角形的边都不穿过像素中心，判定是确定的。 */
static int
d12p_gts_tess_want_gsid(unsigned x, unsigned y, unsigned char rgba[4])
{
   static const unsigned char tab[3] = { 64, 128, 191 };
   const float px = (float)x + 0.5f;
   const float py = (float)y + 0.5f;
   unsigned p;

   for (p = 0; p < 3; p++) {
      const float ax = 16.0f * p, ay = 16.0f;
      const float bx = 16.0f * p + 16.0f, by = 16.0f;
      const float cx = 16.0f * p + 8.0f, cy = -16.0f;
      /* 三角形按顺时针给出（屏幕坐标 y 向下），内部在各叉积的负侧 */
      const float e1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
      const float e2 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
      const float e3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);

      if (e1 < 0.0f && e2 < 0.0f && e3 < 0.0f) {
         rgba[0] = tab[p];
         rgba[1] = 0;
         rgba[2] = 0;
         rgba[3] = 255;
         return 1;
      }
   }
   memcpy(rgba, d12p_draw_clear_rgba, 4);
   return 1;
}

/* ---- 细分 UAV 项共用的缓冲与根参数 -----------------------------------------
 * gts_tess_spacing、gts_tess_cull 与 gts_tess_cp 三项经一份根 UAV 读写默认堆上的缓冲。
 * 根 UAV 在图形管线状态里只能落在 u0、space0（DirectX 规范 RootSignatures.md 的
 * "root UAV in graphics" 一节），根签名只给域段可见这一项参数。缓冲的字节 0 起是
 * 域段写的数据区（spacing 的原子计数器、cull 与 cp 的按补丁号的双字），每次绘制前
 * 经上传堆的全 0 拷贝清零、绘制后整段拷进回读堆的一次区间，判定都在主机侧做。 */

/* 一项的 UAV 缓冲组：默认堆的 UAV、上传堆的全 0 与回读堆（每次绘制一个区间） */
typedef struct D12P_GTS_UAV {
   ID3D12Resource *buf;
   ID3D12Resource *up;
   ID3D12Resource *rb;
   UINT64 region;            /* 每次绘制的字节数（清零与回读的区间） */
   unsigned draws;
   D3D12_RESOURCE_STATES st; /* buf 的当前状态，clear/copy 按它排屏障 */
} D12P_GTS_UAV;

static void
d12p_gts_uav_destroy(D12P_GTS_UAV *u)
{
   if (u->rb != NULL)
      u->rb->lpVtbl->Release(u->rb);
   if (u->up != NULL)
      u->up->lpVtbl->Release(u->up);
   if (u->buf != NULL)
      u->buf->lpVtbl->Release(u->buf);
   memset(u, 0, sizeof(*u));
}

static HRESULT
d12p_gts_uav_create(ID3D12Device *dev, UINT64 region, unsigned draws, D12P_GTS_UAV *u)
{
   static const unsigned char zeros[2048];
   HRESULT buf_hr, up_hr, rb_hr;

   memset(u, 0, sizeof(*u));
   u->region = region;
   u->draws = draws;
   u->st = D3D12_RESOURCE_STATE_COMMON;
   buf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, region * (UINT64)draws,
                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &u->buf);
   up_hr = SUCCEEDED(buf_hr) ? d12p_draw_upload(dev, zeros, region, &u->up) : E_FAIL;
   rb_hr = SUCCEEDED(up_hr) ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, region * (UINT64)draws,
                                                 D3D12_RESOURCE_FLAG_NONE, &u->rb)
                            : E_FAIL;
   if (FAILED(buf_hr) || FAILED(up_hr) || FAILED(rb_hr) || u->buf == NULL || u->up == NULL || u->rb == NULL) {
      d12p_gts_uav_destroy(u);
      return FAILED(buf_hr) ? buf_hr : (FAILED(up_hr) ? up_hr : (FAILED(rb_hr) ? rb_hr : E_FAIL));
   }
   return S_OK;
}

/* 第 draw 次绘制前：buf 转到 COPY_DEST、经上传堆把数据区（自字节 0 起 region 字节：
 * 计数与条目都在这一段里，域段按固定偏移写）清零、再转到 UNORDERED_ACCESS。每次绘制
 * 之后 d12p_gts_uav_copy 把这 region 字节快照进回读的第 draw 个区间。 */
static void
d12p_gts_uav_clear(ID3D12GraphicsCommandList *cl, D12P_GTS_UAV *u, unsigned draw)
{
   (void)draw;

   d12p_compute_transition(cl, u->buf, u->st, D3D12_RESOURCE_STATE_COPY_DEST);
   u->st = D3D12_RESOURCE_STATE_COPY_DEST;
   cl->lpVtbl->CopyBufferRegion(cl, u->buf, 0, u->up, 0, (UINT)u->region);
   d12p_compute_transition(cl, u->buf, u->st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   u->st = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
}

/* 第 draw 次绘制后：buf 转到 COPY_SOURCE、整段拷进回读的第 draw 个区间 */
static void
d12p_gts_uav_copy(ID3D12GraphicsCommandList *cl, D12P_GTS_UAV *u, unsigned draw)
{
   const UINT64 off = (UINT64)draw * u->region;

   d12p_compute_transition(cl, u->buf, u->st, D3D12_RESOURCE_STATE_COPY_SOURCE);
   u->st = D3D12_RESOURCE_STATE_COPY_SOURCE;
   cl->lpVtbl->CopyBufferRegion(cl, u->rb, off, u->buf, 0, (UINT)u->region);
}

/* 域段可见的根 UAV 参数：u0、space0（图形的根 UAV 只能落在这一个寄存器） */
static void
d12p_gts_uav_param(D3D12_ROOT_PARAMETER *param)
{
   memset(param, 0, sizeof(*param));
   param->ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
   param->Descriptor.ShaderRegister = 0;
   param->Descriptor.RegisterSpace = 0;
   param->ShaderVisibility = D3D12_SHADER_VISIBILITY_DOMAIN;
}

/* UAV 项的收尾：关闭列表、执行加等待、映射回读、查设备状态，打印运行行。返回 1 =
 * 关闭、执行、等待与映射都成功，*mapped 是回读全文（draws 个区间）；失败原因写进
 * why。调用方判完之后 d12p_gts_uav_unmap。 */
static int
d12p_gts_uav_run(unsigned idx, const char *test, ID3D12Device *dev, D12P_GTS_ITEM *it, D12P_GTS_UAV *u,
                 const UINT32 **mapped, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D3D12_RANGE all;
   D12P_CMD_RUN run;
   HRESULT close_hr, map_hr = E_FAIL, removed;
   void *p = NULL;

   *mapped = NULL;
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
      all.Begin = 0;
      all.End = (SIZE_T)(u->region * (UINT64)u->draws);
      map_hr = u->rb->lpVtbl->Map(u->rb, 0, &all, &p);
      if (FAILED(map_hr) || p == NULL)
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_GTS_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu map_hr=0x%08lx "
          "removed=0x%08lx\n",
          idx, test, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)map_hr, (unsigned long)removed);

   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &run);
      return 0;
   }
   if (FAILED(map_hr)) {
      snprintf(why, whysz, "map_hr=0x%08lx", (unsigned long)map_hr);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   *mapped = (const UINT32 *)p;
   return 1;
}

/* 映射结束（判定做完之后调用一次） */
static void
d12p_gts_uav_unmap(D12P_GTS_UAV *u)
{
   u->rb->lpVtbl->Unmap(u->rb, 0, NULL);
}

/* ---- 容器的程序版本 --------------------------------------------------------
 * gts_tess_fxc 的明细行从容器的程序块读出主次版本：DXBC 容器按"四字码、长度、偏移"
 * 的表列块，SHEX（或 SHDR）块的数据以版本双字起，位 4～7 是主版本、位 8～11 是次版本、
 * 位 16～31 是阶段号（外壳 3、域 4）。读不出时返回 0。 */
static int
d12p_gts_prog_version(const struct d12p_pso_dxil *sh, unsigned *major, unsigned *minor)
{
   const unsigned char *b = sh->bytes;
   unsigned n, i;

   *major = 0;
   *minor = 0;
   if (sh->size < 32u || memcmp(b, "DXBC", 4) != 0)
      return 0;
   n = (unsigned)b[28] | ((unsigned)b[29] << 8) | ((unsigned)b[30] << 16) | ((unsigned)b[31] << 24);
   if (n > 16u)
      return 0;
   for (i = 0; i < n; i++) {
      const unsigned off = (unsigned)b[32 + i * 4u] | ((unsigned)b[33 + i * 4u] << 8) |
                           ((unsigned)b[34 + i * 4u] << 16) | ((unsigned)b[35 + i * 4u] << 24);
      unsigned v;

      if (off + 12u > sh->size)
         return 0;
      if (memcmp(b + off, "SHEX", 4) != 0 && memcmp(b + off, "SHDR", 4) != 0)
         continue;
      v = (unsigned)b[off + 8u] | ((unsigned)b[off + 9u] << 8) | ((unsigned)b[off + 10u] << 16) |
          ((unsigned)b[off + 11u] << 24);
      *major = (v >> 4) & 0xfu;
      *minor = (v >> 8) & 0xfu;
      return 1;
   }
   return 0;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 一个点由几何着色器扩成 NDC 半宽 16/64 的四边形：绿色一块在整张的中间，
 * 四边各留 24 个像素的黑。 */
static void
d12p_gts_gs(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_gs", dev, d12p_gts_find("gts_point_vs"), NULL, NULL,
                             d12p_gts_find("gts_quad_gs"), d12p_gts_find("gts_color_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, D3D12_CULL_MODE_NONE, "gs_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->DrawInstanced(cl, 1, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_gs", dev, &it, d12p_gts_want_quad, why, sizeof(why));
   d12p_test("gts_gs", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 两个点各扩成覆盖一个视口的四边形：下标 0 落在左半的视口与裁剪框上、红色，下标 1 落在
 * 右半、绿色。视口或裁剪框没生效、下标没传到光栅化时两半的颜色或位置会对不上。 */
static void
d12p_gts_vp(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   D3D12_VIEWPORT vps[2];
   D3D12_RECT scs[2];
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_vp", dev, d12p_gts_find("gts_point_vs"), NULL, NULL,
                             d12p_gts_find("gts_viewport_gs"), d12p_gts_find("gts_color_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, D3D12_CULL_MODE_NONE, "gs_pso", NULL, NULL, NULL, &it))
      return;

   /* 两个视口各占一半宽度、整张高度，裁剪框与视口一一对应 */
   for (unsigned i = 0; i < 2; i++) {
      const LONG left = (LONG)((D12P_DRAW_SIZE / 2u) * i);
      const LONG width = (LONG)(D12P_DRAW_SIZE / 2u);

      memset(&vps[i], 0, sizeof(vps[i]));
      vps[i].TopLeftX = (float)left;
      vps[i].TopLeftY = 0.0f;
      vps[i].Width = (float)width;
      vps[i].Height = (float)D12P_DRAW_SIZE;
      vps[i].MinDepth = 0.0f;
      vps[i].MaxDepth = 1.0f;
      scs[i].left = left;
      scs[i].top = 0;
      scs[i].right = left + width;
      scs[i].bottom = (LONG)D12P_DRAW_SIZE;
   }
   printf(D12P_GTS_TAG " a%u test=gts_vp stage=viewports count=2 vp0=%g,%g,%g,%g vp1=%g,%g,%g,%g\n", idx,
          (double)vps[0].TopLeftX, (double)vps[0].TopLeftY, (double)vps[0].Width, (double)vps[0].Height,
          (double)vps[1].TopLeftX, (double)vps[1].TopLeftY, (double)vps[1].Width, (double)vps[1].Height);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->RSSetViewports(cl, 2, vps);
   cl->lpVtbl->RSSetScissorRects(cl, 2, scs);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_vp", dev, &it, d12p_gts_want_viewport, why, sizeof(why));
   d12p_test("gts_vp", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 顶点段直接写视口号、没有几何段：两个视口与两个对应的裁剪框，三角形列表
 * Draw(6, 1, 0, 0)，前一个三角形落在视口 0、后一个落在视口 1，像素段按视口号取红与绿。
 * 设备的 1006 的 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation
 * 为真时才判；为假时打 SKIP 并写原因，不计入（这一路要在没有几何段模拟时由顶点段输出
 * 视口号，运行时与驱动都得报这一项）。报真而建管线状态失败时判失败，WARP 与硬件适配器
 * 相同：能力已报真，两段签名又已对齐（视口号在两段都是寄存器 1），建不成是驱动的问题，
 * 不同于 gts_vp 的“几何段建不成”。 */
static void
d12p_gts_vp_vs(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   D3D12_VIEWPORT vps[2];
   D3D12_RECT scs[2];
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   HRESULT opt_hr;
   int vp_rt_index;
   char why[192] = "";
   int ok;

   memset(&opts, 0, sizeof(opts));
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   vp_rt_index = SUCCEEDED(opt_hr) && opts.VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation;
   printf(D12P_GTS_TAG " a%u test=gts_vp_vs stage=cap opt_hr=0x%08lx vp_rt_index=%d\n", idx,
          (unsigned long)opt_hr, vp_rt_index ? 1 : 0);
   if (!vp_rt_index) {
      printf("TEST %-12s SKIP reason=vp_rt_index_cap opt_hr=0x%08lx "
             "field=VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation value=0\n",
             "gts_vp_vs", (unsigned long)opt_hr);
      return;
   }

   if (!d12p_gts_item_create(idx, "gts_vp_vs", dev, d12p_gts_find("gts_vpidx_vs"), NULL, NULL, NULL,
                             d12p_gts_find("gts_vpidx_ps"), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                             D3D12_CULL_MODE_NONE, "pso", NULL, NULL, NULL, &it))
      return;

   /* 两个视口各占一半宽度、整张高度，裁剪框与视口一一对应（与 gts_vp 相同） */
   for (unsigned i = 0; i < 2; i++) {
      const LONG left = (LONG)((D12P_DRAW_SIZE / 2u) * i);
      const LONG width = (LONG)(D12P_DRAW_SIZE / 2u);

      memset(&vps[i], 0, sizeof(vps[i]));
      vps[i].TopLeftX = (float)left;
      vps[i].TopLeftY = 0.0f;
      vps[i].Width = (float)width;
      vps[i].Height = (float)D12P_DRAW_SIZE;
      vps[i].MinDepth = 0.0f;
      vps[i].MaxDepth = 1.0f;
      scs[i].left = left;
      scs[i].top = 0;
      scs[i].right = left + width;
      scs[i].bottom = (LONG)D12P_DRAW_SIZE;
   }
   printf(D12P_GTS_TAG " a%u test=gts_vp_vs stage=viewports count=2 vp0=%g,%g,%g,%g vp1=%g,%g,%g,%g\n", idx,
          (double)vps[0].TopLeftX, (double)vps[0].TopLeftY, (double)vps[0].Width, (double)vps[0].Height,
          (double)vps[1].TopLeftX, (double)vps[1].TopLeftY, (double)vps[1].Width, (double)vps[1].Height);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->RSSetViewports(cl, 2, vps);
   cl->lpVtbl->RSSetScissorRects(cl, 2, scs);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_vp_vs", dev, &it, d12p_gts_want_viewport, why, sizeof(why));
   d12p_test("gts_vp_vs", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 不用几何段：全屏的两个三角形带裁剪距离，左半被裁掉，右半是三角颜色。 */
static void
d12p_gts_clip(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_clip", dev, d12p_gts_find("gts_clip_vs"), NULL, NULL, NULL,
                             d12p_gfx_find("gfx_color_ps"), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                             D3D12_CULL_MODE_NONE, "pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_clip", dev, &it, d12p_gts_want_clip, why, sizeof(why));
   d12p_test("gts_clip", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 细分的第一项：四边形域、因子全 4 的一个补丁盖满整张，像素颜色按域点的 (u,v) 线性
 * 变化。域点数、划分方式或双线性插值任一不对时，渐变与期望公式对不上。 */
static void
d12p_gts_tess_quad(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_quad", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_quad4_hs"), d12p_gts_find("gts_tess_quad_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_quad", dev, &it, d12p_gts_tess_want_quad, why, sizeof(why));
   d12p_test("gts_tess_quad", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 点模式：整数因子 2 的 9 个域点各成一个点，落在第 8、20、32 三行三列的像素中心。 */
static void
d12p_gts_tess_points(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_points", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_quadp_hs"), d12p_gts_find("gts_tess_points_ds"),
                             NULL, d12p_gts_find("gts_tess_point_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_points", dev, &it, d12p_gts_tess_want_points, why, sizeof(why));
   d12p_test("gts_tess_points", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 等值线：线密度 4、线细节 1 的一个补丁画出四条横线，线 i 在第 8+48v 行（v=i/4）上。
 * WARP 的 D3D12 等值线细分不产出图元（同一份着色器在 NVIDIA 上逐像素全对，WARP 上
 * 逐次运行 0～1 条线、行号与覆盖随机，最简的密度 1/细节 1 也不画），WARP 上整项
 * 跳过并写 reason=warp_isoline，不计入；其余适配器完整判定。 */
static void
d12p_gts_tess_lines(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   printf(D12P_GTS_TAG " a%u test=gts_tess_lines stage=warp_isoline warp=%d\n", idx, g_warp ? 1 : 0);
   if (g_warp) {
      printf("TEST %-12s SKIP reason=warp_isoline\n", "gts_tess_lines");
      return;
   }
   if (!d12p_gts_item_create(idx, "gts_tess_lines", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_line_hs"), d12p_gts_find("gts_tess_line_ds"),
                             NULL, d12p_gts_find("gts_tess_line_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_lines", dev, &it, d12p_gts_tess_want_lines, why, sizeof(why));
   d12p_test("gts_tess_lines", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 输出拓扑的绕向：两份外壳只差输出拓扑（顺时针与逆时针三角形），各画进一个 32×64 的
 * 半区，剔除背面。顺时针的一半画出、逆时针的一半被剔除；两半的取舍与这里的分析期望
 * 不同时细分在这台设备上不可用。 */
static void
d12p_gts_tess_winding(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   ID3D12PipelineState *pso2 = NULL;
   ID3D12GraphicsCommandList *cl;
   HRESULT pso2_hr, removed;
   char why[192] = "";
   int ok;

   /* 剔除背面、正面为顺时针（缺省的 FrontCounterClockwise 为假）：顺时针的一半画出、
    * 逆时针的一半被剔除。 */
   d12p_gfx_default_rasterizer(&rast);
   rast.CullMode = D3D12_CULL_MODE_BACK;
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

   if (!d12p_gts_item_create(idx, "gts_tess_winding", dev, d12p_gts_find("gts_tess_wind_vs"),
                             d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                             NULL, d12p_gts_find("gts_tess_point_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_BACK, "tess_pso", NULL, NULL, NULL, &it))
      return;

   /* 第二份管线状态：同一根签名与其余各段，只把外壳换成逆时针。 */
   pso2_hr = d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_wind_vs"),
                                 d12p_gts_find("gts_tess_triccw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                                 NULL, d12p_gts_find("gts_tess_point_ps"),
                                 D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast, &dss, NULL, NULL, &pso2);
   if (pso2_hr == S_OK && pso2 == NULL)
      pso2_hr = E_FAIL;
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_GTS_TAG " a%u test=gts_tess_winding stage=pso2 hr=0x%08lx removed=0x%08lx\n", idx,
          (unsigned long)pso2_hr, (unsigned long)removed);
   if (FAILED(pso2_hr)) {
      snprintf(why, sizeof(why), "reason=tess_pso hr=0x%08lx removed=0x%08lx", (unsigned long)pso2_hr,
               (unsigned long)removed);
      if (!g_warp)
         printf("TEST %-12s SKIP %s\n", "gts_tess_winding", why);
      else
         d12p_test("gts_tess_winding", 0, why);
      if (pso2 != NULL)
         pso2->lpVtbl->Release(pso2);
      d12p_gts_item_destroy(&it);
      return;
   }

   d12p_gts_begin(&it);
   cl = it.pass.list;
   /* 左半：顺时针外壳的一份；右半：逆时针外壳的一份。 */
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)(D12P_DRAW_SIZE / 2u), (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)(D12P_DRAW_SIZE / 2u), (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
   cl->lpVtbl->SetPipelineState(cl, pso2);
   d12p_draw_viewport(cl, (float)(D12P_DRAW_SIZE / 2u), 0.0f, (float)(D12P_DRAW_SIZE / 2u), (float)D12P_DRAW_SIZE);
   d12p_draw_scissor(cl, (LONG)(D12P_DRAW_SIZE / 2u), 0, (LONG)(D12P_DRAW_SIZE / 2u), (LONG)D12P_DRAW_SIZE);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_winding", dev, &it, d12p_gts_tess_want_winding, why, sizeof(why));
   d12p_test("gts_tess_winding", ok, ok ? "" : why);
   pso2->lpVtbl->Release(pso2);
   d12p_gts_item_destroy(&it);
}

/* 补丁号（像素段）：3 个补丁 × 2 个实例，像素段按 SV_PrimitiveID 取红色分量。 */
static void
d12p_gts_tess_primid(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_primid", dev, d12p_gts_find("gts_tess_tile_vs"),
                             d12p_gts_find("gts_tess_quad1_hs"), d12p_gts_find("gts_tess_quad_ds"),
                             NULL, d12p_gts_find("gts_tess_pid_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 12, 2, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_primid", dev, &it, d12p_gts_tess_want_primid, why, sizeof(why));
   d12p_test("gts_tess_primid", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 补丁号（几何段）：3 个补丁经直通几何段按几何输入的 SV_PrimitiveID 取色。 */
static void
d12p_gts_tess_gs(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_gs", dev, d12p_gts_find("gts_tess_strips_vs"),
                             d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                             d12p_gts_find("gts_tess_pass_gs"), d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_gs_pso", NULL, NULL, NULL, &it))
      return;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 9, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_gs", dev, &it, d12p_gts_tess_want_gsid, why, sizeof(why));
   d12p_test("gts_tess_gs", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 补丁号选视口：域段输出 SV_ViewportArrayIndex = SV_PrimitiveID，两个各自覆盖整张 NDC
 * 的补丁画进左右两个视口。设备的 1006 视口号一位为假时打 SKIP（照 gts_vp_vs）。 */
static void
d12p_gts_tess_vp(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   D3D12_VIEWPORT vps[2];
   D3D12_RECT scs[2];
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   HRESULT opt_hr;
   int vp_rt_index;
   char why[192] = "";
   int ok;

   memset(&opts, 0, sizeof(opts));
   opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   vp_rt_index = SUCCEEDED(opt_hr) && opts.VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation;
   printf(D12P_GTS_TAG " a%u test=gts_tess_vp stage=cap opt_hr=0x%08lx vp_rt_index=%d\n", idx,
          (unsigned long)opt_hr, vp_rt_index ? 1 : 0);
   if (!vp_rt_index) {
      printf("TEST %-12s SKIP reason=vp_rt_index_cap opt_hr=0x%08lx "
             "field=VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation value=0\n",
             "gts_tess_vp", (unsigned long)opt_hr);
      return;
   }

   if (!d12p_gts_item_create(idx, "gts_tess_vp", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_quad1_hs"), d12p_gts_find("gts_tess_vp_ds"),
                             NULL, d12p_gts_find("gts_tess_vp_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso", NULL, NULL, NULL, &it))
      return;

   /* 两个视口各占一半宽度、整张高度，裁剪框与视口一一对应（与 gts_vp 相同） */
   for (unsigned i = 0; i < 2; i++) {
      const LONG left = (LONG)((D12P_DRAW_SIZE / 2u) * i);
      const LONG width = (LONG)(D12P_DRAW_SIZE / 2u);

      memset(&vps[i], 0, sizeof(vps[i]));
      vps[i].TopLeftX = (float)left;
      vps[i].TopLeftY = 0.0f;
      vps[i].Width = (float)width;
      vps[i].Height = (float)D12P_DRAW_SIZE;
      vps[i].MinDepth = 0.0f;
      vps[i].MaxDepth = 1.0f;
      scs[i].left = left;
      scs[i].top = 0;
      scs[i].right = left + width;
      scs[i].bottom = (LONG)D12P_DRAW_SIZE;
   }
   printf(D12P_GTS_TAG " a%u test=gts_tess_vp stage=viewports count=2 vp0=%g,%g,%g,%g vp1=%g,%g,%g,%g\n", idx,
          (double)vps[0].TopLeftX, (double)vps[0].TopLeftY, (double)vps[0].Width, (double)vps[0].Height,
          (double)vps[1].TopLeftX, (double)vps[1].TopLeftY, (double)vps[1].Width, (double)vps[1].Height);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->RSSetViewports(cl, 2, vps);
   cl->lpVtbl->RSSetScissorRects(cl, 2, scs);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 8, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_vp", dev, &it, d12p_gts_want_viewport, why, sizeof(why));
   d12p_test("gts_tess_vp", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* ---- 细分的另七项 ---------------------------------------------------------- */

/* gts_tess_spacing 的十次等值线绘制（期望值按规范 11.6、11.7.10、11.7.11.2 推出：
 * 线条数 = 线密度向上取整并钳到 [1, 64]，段数按划分取整）。segs 是线细节取段后的段数、
 * lines 是线条数，want_pts 是不同域点 (u,v) 的个数（每条线段数 + 1 个），want_u 是不同
 * u 的个数，max_inv 是域段调用数的上限 2 × 段数 × 线条数（输出拓扑是线：每条线段的两个
 * 端点各调用一次，规范 20.4.7 的 "infinite cache & no cache" 两界，第 18156～18157 行）；exact_u 为 1 时 u
 * 须逐位等于 i/段数 的 16 位定点浮点（整数与 2 的幂；线密度 4 与 70 的两次细节是整数
 * 1，u 同样判）。 */
static const struct {
   const char *hs;
   const char *part;
   float density;
   float detail;
   unsigned segs;
   unsigned lines;
   unsigned want_pts;
   unsigned want_u;
   unsigned max_inv;
   int exact_u;
} d12p_gts_sp_cases[10] = {
   { "gts_tess_sp_i3_hs", "integer", 1.0f, 3.0f, 3, 1, 4, 4, 6, 1 },
   { "gts_tess_sp_i25_hs", "integer", 1.0f, 2.5f, 3, 1, 4, 4, 6, 1 },
   { "gts_tess_sp_p2_hs", "pow2", 1.0f, 3.0f, 3, 1, 4, 4, 6, 1 },
   { "gts_tess_sp_fo35_hs", "fractional_odd", 1.0f, 3.5f, 5, 1, 6, 6, 10, 0 },
   { "gts_tess_sp_fe45_hs", "fractional_even", 1.0f, 4.5f, 6, 1, 7, 7, 12, 0 },
   { "gts_tess_sp_i100_hs", "integer", 1.0f, 100.0f, 64, 1, 65, 65, 128, 1 },
   { "gts_tess_sp_fe1_hs", "fractional_even", 1.0f, 1.0f, 2, 1, 3, 3, 4, 0 },
   { "gts_tess_sp_fo64_hs", "fractional_odd", 1.0f, 64.0f, 63, 1, 64, 64, 126, 0 },
   { "gts_tess_sp_d4_hs", "integer", 4.0f, 1.0f, 1, 4, 8, 2, 8, 1 },
   { "gts_tess_sp_d70_hs", "integer", 70.0f, 1.0f, 1, 64, 128, 2, 128, 1 },
};

/* 等值线域点 i/段数 的 16 位定点取整后的浮点位型：k = round(i * 65536 / 段数)，值是
 * k / 65536（16 位定点的分母是 2^16，浮点恰能逐位表示）。 */
static unsigned
d12p_gts_sp_fixed(unsigned i, unsigned segs)
{
   const double k = (double)((double)i * 65536.0 / (double)segs + 0.5);
   const float f = (float)((double)(unsigned)k / 65536.0);
   unsigned bits;

   memcpy(&bits, &f, sizeof(bits));
   return bits;
}

/* 判一次等值线绘制的域点集合（reg 是这一次回读区间的 UINT32 数组）。msg 写出第一个
 * 不符处；返回 1 = 通过。判：域段调用数落在 [不同域点数, max_inv] 之内（规范 20.4.7 的
 * "infinite cache & no cache" 两界：下限是每个域点一次，上限是每条线段的两个端点各一次）、
 * 去重后不同的 (u,v) 个数、不同的 u 与 v 的个数、整数与 2 的幂的 u 逐位期望、线密度 4
 * 的 v 逐位期望、以及规范 11.7.13 的 clean 要求（每个 u 的 1-u 也在集合里）。调用数、
 * u、v 的去重个数与首个不符处的前几个位型无论判过与否都写出，供判据之外的诊断。 */
static int
d12p_gts_sp_judge(unsigned draw, const UINT32 *reg, char *msg, size_t msgsz, unsigned *du_out,
                  unsigned *dv_out, unsigned *dp_out)
{
   /* 一次区间 2048 字节：计数器 16 字节之后最多 254 条 8 字节的条目 */
   enum { D12P_GTS_SP_MAX_ENTRIES = (2048 - 16) / 8 };
   unsigned u_bits[D12P_GTS_SP_MAX_ENTRIES], v_bits[D12P_GTS_SP_MAX_ENTRIES];
   unsigned pu_bits[D12P_GTS_SP_MAX_ENTRIES], pv_bits[D12P_GTS_SP_MAX_ENTRIES];
   unsigned n_u = 0, n_v = 0, n_p = 0, n_raw, n_read, i, j;
   const unsigned c = d12p_gts_sp_cases[draw].segs;
   int ok = 1;

   msg[0] = '\0';
   n_raw = reg[0];
   n_read = n_raw < D12P_GTS_SP_MAX_ENTRIES ? n_raw : D12P_GTS_SP_MAX_ENTRIES;
   for (i = 0; i < n_read; i++) {
      const unsigned ub = reg[4 + 2u * i];
      const unsigned vb = reg[5 + 2u * i];
      int have_u = 0, have_v = 0, have_p = 0;

      for (j = 0; j < n_u && !have_u; j++)
         have_u = (u_bits[j] == ub);
      if (!have_u)
         u_bits[n_u++] = ub;
      for (j = 0; j < n_v && !have_v; j++)
         have_v = (v_bits[j] == vb);
      if (!have_v)
         v_bits[n_v++] = vb;
      for (j = 0; j < n_p && !have_p; j++)
         have_p = (pu_bits[j] == ub && pv_bits[j] == vb);
      if (!have_p) {
         pu_bits[n_p] = ub;
         pv_bits[n_p++] = vb;
      }
   }
   *du_out = n_u;
   *dv_out = n_v;
   *dp_out = n_p;
   if (n_raw < d12p_gts_sp_cases[draw].want_pts || n_raw > d12p_gts_sp_cases[draw].max_inv) {
      char vals[80];
      size_t off = 0;

      vals[0] = '\0';
      for (i = 0; i < n_read && i < 4u && off + 1u < sizeof(vals); i++)
         off += (size_t)snprintf(vals + off, sizeof(vals) - off, "%s%u,(%08x %08x)", i ? " " : "", i,
                                 reg[4 + 2u * i], reg[5 + 2u * i]);
      snprintf(msg, msgsz, "draw=%u invocations=%u want %u..%u raw[%u]=%s", draw, n_raw,
               d12p_gts_sp_cases[draw].want_pts, d12p_gts_sp_cases[draw].max_inv, n_raw, vals);
      return 0;
   }
   if (n_p != d12p_gts_sp_cases[draw].want_pts) {
      snprintf(msg, msgsz, "draw=%u distinct_points=%u want %u", draw, n_p, d12p_gts_sp_cases[draw].want_pts);
      return 0;
   }
   if (n_u != d12p_gts_sp_cases[draw].want_u) {
      snprintf(msg, msgsz, "draw=%u distinct_u=%u want %u", draw, n_u, d12p_gts_sp_cases[draw].want_u);
      return 0;
   }
   if (d12p_gts_sp_cases[draw].exact_u) {
      /* 整数与 2 的幂：每个 u 逐位等于 i/段数 的 16 位定点浮点 */
      for (i = 0; i < n_u && ok; i++) {
         int in = 0;

         for (j = 0; j <= c && !in; j++)
            in = (u_bits[i] == d12p_gts_sp_fixed(j, c));
         if (!in) {
            snprintf(msg, msgsz, "draw=%u u[%u]=0x%08x not i/%u fixed16", draw, i, u_bits[i], c);
            ok = 0;
         }
      }
      if (!ok)
         return 0;
   }
   /* clean 要求：每个 u 的 1-u 也在集合里（11.7.13：(1-U') == U exactly） */
   for (i = 0; i < n_u && ok; i++) {
      float u, w;
      unsigned wb;
      int in = 0;

      /* u_bits 存的是浮点的位型，按位型取回数值 */
      memcpy(&u, &u_bits[i], sizeof(u));
      w = 1.0f - u;
      memcpy(&wb, &w, sizeof(wb));
      for (j = 0; j < n_u && !in; j++)
         in = (u_bits[j] == wb);
      if (!in) {
         snprintf(msg, msgsz, "draw=%u u[%u]=0x%08x has no 1-u", draw, i, u_bits[i]);
         ok = 0;
      }
   }
   if (!ok)
      return 0;
   if (d12p_gts_sp_cases[draw].lines == 4) {
      /* 线密度 4：v 逐位取 0、0.25、0.5、0.75 */
      static const unsigned v4[4] = { 0, 0x3e800000u, 0x3f000000u, 0x3f400000u };

      if (n_v != 4) {
         snprintf(msg, msgsz, "draw=%u distinct_v=%u want 4", draw, n_v);
         return 0;
      }
      for (i = 0; i < n_v && ok; i++) {
         int in = 0;

         for (j = 0; j < 4 && !in; j++)
            in = (v_bits[i] == v4[j]);
         if (!in) {
            snprintf(msg, msgsz, "draw=%u v[%u]=0x%08x not 0,0.25,0.5,0.75", draw, i, v_bits[i]);
            ok = 0;
         }
      }
      if (!ok)
         return 0;
   }
   if (d12p_gts_sp_cases[draw].lines == 64 && n_v != 64) {
      snprintf(msg, msgsz, "draw=%u distinct_v=%u want 64", draw, n_v);
      return 0;
   }
   return 1;
}

/* 等值线的划分与域点：十次绘制各一个 2 控制点的补丁，域段把每个域点的 (u,v) 写进
 * 根 UAV。判据见 d12p_gts_sp_judge；像素不判。WARP 的
 * 等值线光栅缺陷不影响这一项（判的是域段的 UAV 写入，不判光栅线）。 */
static void
d12p_gts_tess_spacing(unsigned idx, ID3D12Device *dev)
{
   D3D12_ROOT_PARAMETER uav_param;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   D12P_GTS_ITEM it;
   D12P_GTS_UAV uav;
   ID3D12PipelineState *extra[9];
   ID3D12GraphicsCommandList *cl;
   const UINT32 *mapped = NULL;
   unsigned pts[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
   HRESULT extra_hr[9], uav_hr;
   char why[192] = "";
   int ok;

   memset(extra, 0, sizeof(extra));
   d12p_gts_uav_param(&uav_param);
   /* 基础管线状态带第一次绘制的外壳（整数、细节 3）；其余九次各另建一份（只差外壳） */
   if (!d12p_gts_item_create(idx, "gts_tess_spacing", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find(d12p_gts_sp_cases[0].hs), d12p_gts_find("gts_tess_sp_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             &uav_param, NULL, NULL, &it))
      return;
   d12p_gfx_default_rasterizer(&rast);
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   for (unsigned k = 1; k < 10; k++) {
      extra_hr[k - 1] = d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_corner_vs"),
                                            d12p_gts_find(d12p_gts_sp_cases[k].hs),
                                            d12p_gts_find("gts_tess_sp_ds"), NULL,
                                            d12p_gts_find("gts_tess_quad_ps"),
                                            D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast, &dss, NULL, NULL,
                                            &extra[k - 1]);
      if (SUCCEEDED(extra_hr[k - 1]) && extra[k - 1] == NULL)
         extra_hr[k - 1] = E_FAIL;
   }
   {
      char hrs[128];
      size_t off = 0;

      hrs[0] = '\0';
      for (unsigned k = 0; k < 9; k++)
         off += (size_t)snprintf(hrs + off, sizeof(hrs) - off, "%s0x%08lx", k ? "," : "",
                                 (unsigned long)extra_hr[k]);
      printf(D12P_GTS_TAG " a%u test=gts_tess_spacing stage=pso_extra %s removed=0x%08lx\n", idx, hrs,
             (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   }
   for (unsigned k = 0; k < 9; k++) {
      if (FAILED(extra_hr[k])) {
         snprintf(why, sizeof(why), "reason=tess_pso extra=%u hr=0x%08lx removed=0x%08lx", k + 1,
                  (unsigned long)extra_hr[k], (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         if (!g_warp)
            printf("TEST %-16s SKIP %s\n", "gts_tess_spacing", why);
         else
            d12p_test("gts_tess_spacing", 0, why);
         for (unsigned j = 0; j < 9; j++) {
            if (extra[j] != NULL)
               extra[j]->lpVtbl->Release(extra[j]);
         }
         d12p_gts_item_destroy(&it);
         return;
      }
   }
   uav_hr = d12p_gts_uav_create(dev, 2048, 10, &uav);
   printf(D12P_GTS_TAG " a%u test=gts_tess_spacing stage=uav hr=0x%08lx bytes=2048 draws=10\n", idx,
          (unsigned long)uav_hr);
   if (FAILED(uav_hr)) {
      snprintf(why, sizeof(why), "reason=uav hr=0x%08lx", (unsigned long)uav_hr);
      if (!g_warp)
         printf("TEST %-16s SKIP %s\n", "gts_tess_spacing", why);
      else
         d12p_test("gts_tess_spacing", 0, why);
      for (unsigned j = 0; j < 9; j++)
         extra[j]->lpVtbl->Release(extra[j]);
      d12p_gts_item_destroy(&it);
      return;
   }

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 0, uav.buf->lpVtbl->GetGPUVirtualAddress(uav.buf));
   for (unsigned k = 0; k < 10; k++) {
      d12p_gts_uav_clear(cl, &uav, k);
      cl->lpVtbl->SetPipelineState(cl, k == 0 ? it.pso : extra[k - 1]);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST);
      cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);
      d12p_gts_uav_copy(cl, &uav, k);
   }

   ok = d12p_gts_uav_run(idx, "gts_tess_spacing", dev, &it, &uav, &mapped, why, sizeof(why));
   for (unsigned k = 0; mapped != NULL && k < 10; k++) {
      const UINT32 *reg = mapped + (size_t)k * 512u;
      unsigned du = 0, dv = 0, dp = 0;
      char msg[128];
      int pass;

      pass = d12p_gts_sp_judge(k, reg, msg, sizeof(msg), &du, &dv, &dp);
      pts[k] = dp;
      printf(D12P_GTS_TAG " a%u test=gts_tess_spacing draw=%u part=%s invocations=%u distinct_points=%u "
             "distinct_u=%u distinct_v=%u\n",
             idx, k, d12p_gts_sp_cases[k].part, reg[0], dp, du, dv);
      if (!pass && ok) {
         /* 不符处记第一次（其余各次的明细行照打印） */
         snprintf(why, sizeof(why), "%s", msg);
         ok = 0;
      }
   }
   if (ok) {
      d12p_test("gts_tess_spacing", 1, "");
   } else if (g_warp) {
      /* WARP 按与规范 10.10.4 相反的次序读等值线两个因子（依据与风险见文件头
       * gts_tess_spacing 一条）：整项 SKIP，不计入；实测的十次不同域点数与期望的对照
       * 写进 stage 行，其余适配器按规范完整判定 */
      char pts_txt[64];
      size_t off = 0;

      pts_txt[0] = '\0';
      for (unsigned k = 0; k < 10; k++)
         off += (size_t)snprintf(pts_txt + off, sizeof(pts_txt) - off, "%s%u", k ? "," : "", pts[k]);
      printf(D12P_GTS_TAG " a%u test=gts_tess_spacing stage=warp_isoline warp=1 distinct_points=%s "
             "want=4,4,4,6,7,65,3,64,8,128\n", idx, pts_txt);
      printf("TEST %-16s SKIP reason=warp_isoline\n", "gts_tess_spacing");
   } else {
      d12p_test("gts_tess_spacing", 0, why);
   }
   if (mapped != NULL)
      d12p_gts_uav_unmap(&uav);
   d12p_gts_uav_destroy(&uav);
   for (unsigned j = 0; j < 9; j++)
      extra[j]->lpVtbl->Release(extra[j]);
   d12p_gts_item_destroy(&it);
}

/* 剔除：三角域、整数划分的 5 个补丁一次绘制，第一条边的因子依次 0、-1、NaN、4、4，
 * 第五个补丁的内因子是 NaN。域段按补丁号 pid 对根 UAV 的第 pid 个双字原子加一（字节
 * 偏移 4 × pid，回读的 mapped[pid]）：被剔除的补丁不执行域段、计数保持 0（规范
 * 11.7.11.2）；第四个补丁各因子 4，计数落在 [19, 72]；第五个补丁的内因子按下界 1 钳制、
 * 不剔除（11.7.11.3），内区收成一个中心点，计数落在 [13, 36]。两个范围是规范 20.4.7 的
 * "infinite cache & no cache" 两界：下限是不同域点数（19、13），上限是三角形数 × 3
 * （24 × 3、12 × 3）。像素不判。 */
static void
d12p_gts_tess_cull(unsigned idx, ID3D12Device *dev)
{
   D3D12_ROOT_PARAMETER uav_param;
   D12P_GTS_ITEM it;
   D12P_GTS_UAV uav;
   ID3D12GraphicsCommandList *cl;
   const UINT32 *mapped = NULL;
   HRESULT uav_hr;
   char why[192] = "";
   int ok;

   d12p_gts_uav_param(&uav_param);
   if (!d12p_gts_item_create(idx, "gts_tess_cull", dev, d12p_gts_find("gts_tess_cull_vs"),
                             d12p_gts_find("gts_tess_cull_hs"), d12p_gts_find("gts_tess_cull_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             &uav_param, NULL, NULL, &it))
      return;
   uav_hr = d12p_gts_uav_create(dev, 32, 1, &uav);
   printf(D12P_GTS_TAG " a%u test=gts_tess_cull stage=uav hr=0x%08lx bytes=32 draws=1\n", idx,
          (unsigned long)uav_hr);
   if (FAILED(uav_hr)) {
      snprintf(why, sizeof(why), "reason=uav hr=0x%08lx", (unsigned long)uav_hr);
      if (!g_warp)
         printf("TEST %-16s SKIP %s\n", "gts_tess_cull", why);
      else
         d12p_test("gts_tess_cull", 0, why);
      d12p_gts_item_destroy(&it);
      return;
   }

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 0, uav.buf->lpVtbl->GetGPUVirtualAddress(uav.buf));
   d12p_gts_uav_clear(cl, &uav, 0);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 15, 1, 0, 0);
   d12p_gts_uav_copy(cl, &uav, 0);

   ok = d12p_gts_uav_run(idx, "gts_tess_cull", dev, &it, &uav, &mapped, why, sizeof(why));
   if (ok) {
      /* 域段写第 pid 个双字，补丁 p 的计数就在 mapped[p] */
      const unsigned c[5] = { mapped[0], mapped[1], mapped[2], mapped[3], mapped[4] };

      printf(D12P_GTS_TAG " a%u test=gts_tess_cull patch0=%u patch1=%u patch2=%u patch3=%u patch4=%u\n",
             idx, c[0], c[1], c[2], c[3], c[4]);
      if (c[0] != 0 || c[1] != 0 || c[2] != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "patch0=%u patch1=%u patch2=%u want 0 (edge<=0 or NaN culled)", c[0], c[1],
                  c[2]);
      } else if (c[3] < 19 || c[3] > 72) {
         ok = 0;
         snprintf(why, sizeof(why), "patch3=%u want 19..72 (tri factor 4: 19 points, 24 triangles)", c[3]);
      } else if (c[4] < 13 || c[4] > 36) {
         ok = 0;
         snprintf(why, sizeof(why), "patch4=%u want 13..36 (inside NaN clamped to 1: 13 points, 12 triangles)",
                  c[4]);
      }
   }
   d12p_test("gts_tess_cull", ok, ok ? "" : why);
   if (mapped != NULL)
      d12p_gts_uav_unmap(&uav);
   d12p_gts_uav_destroy(&uav);
   d12p_gts_item_destroy(&it);
}

/* 控制点与补丁常量：N=1、3、4、16、32 各一份外壳（输入与输出控制点同为 N），每份画
 * 2 个补丁；顶点缓冲第 e 个元素的值是 e+1，补丁常量阶段求 N 个输入控制点的和，域段
 * 把和按补丁号写进根 UAV。判两个补丁的和是 N*(p*N) + N*(N+1)/2（补丁 p 的控制点值
 * 是 p*N+1～p*N+N；输出控制点 0 的一份被 dxc 拒绝，见 README）。像素不判。 */
static void
d12p_gts_tess_cp(unsigned idx, ID3D12Device *dev)
{
   static const unsigned ns[5] = { 1, 3, 4, 16, 32 };
   static const D3D12_INPUT_ELEMENT_DESC elem = {
      "VALUE", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0,
   };
   static const float vals[64] = {
      1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f,
      16.0f, 17.0f, 18.0f, 19.0f, 20.0f, 21.0f, 22.0f, 23.0f, 24.0f, 25.0f, 26.0f, 27.0f, 28.0f, 29.0f,
      30.0f, 31.0f, 32.0f, 33.0f, 34.0f, 35.0f, 36.0f, 37.0f, 38.0f, 39.0f, 40.0f, 41.0f, 42.0f, 43.0f,
      44.0f, 45.0f, 46.0f, 47.0f, 48.0f, 49.0f, 50.0f, 51.0f, 52.0f, 53.0f, 54.0f, 55.0f, 56.0f, 57.0f,
      58.0f, 59.0f, 60.0f, 61.0f, 62.0f, 63.0f, 64.0f,
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { &elem, 1 };
   D3D12_ROOT_PARAMETER uav_param;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   D12P_GTS_ITEM it;
   D12P_GTS_UAV uav;
   ID3D12Resource *vb = NULL;
   ID3D12PipelineState *extra[4];
   ID3D12GraphicsCommandList *cl;
   const UINT32 *mapped = NULL;
   HRESULT vb_hr, extra_hr[4], uav_hr;
   char why[192] = "";
   int ok;

   memset(extra, 0, sizeof(extra));
   d12p_gts_uav_param(&uav_param);
   /* 基础管线状态带 N=3 的外壳与域；N=1、4、16、32 各另建一份（输入布局同一列 VALUE） */
   if (!d12p_gts_item_create(idx, "gts_tess_cp", dev, d12p_gts_find("gts_tess_cp_vs"),
                             d12p_gts_find("gts_tess_cp3_hs"), d12p_gts_find("gts_tess_cp3_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             &uav_param, &layout, NULL, &it))
      return;
   vb_hr = d12p_draw_upload(dev, vals, sizeof(vals), &vb);
   printf(D12P_GTS_TAG " a%u test=gts_tess_cp stage=vb hr=0x%08lx bytes=%u\n", idx, (unsigned long)vb_hr,
          (unsigned)sizeof(vals));
   if (FAILED(vb_hr)) {
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      if (!g_warp)
         printf("TEST %-12s SKIP %s\n", "gts_tess_cp", why);
      else
         d12p_test("gts_tess_cp", 0, why);
      d12p_gts_item_destroy(&it);
      return;
   }
   d12p_gfx_default_rasterizer(&rast);
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   {
      static const char *const hs_names[4] = { "gts_tess_cp1_hs", "gts_tess_cp4_hs", "gts_tess_cp16_hs",
                                               "gts_tess_cp32_hs" };
      static const char *const ds_names[4] = { "gts_tess_cp1_ds", "gts_tess_cp4_ds", "gts_tess_cp16_ds",
                                               "gts_tess_cp32_ds" };

      for (unsigned k = 0; k < 4; k++) {
         extra_hr[k] = d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_cp_vs"),
                                           d12p_gts_find(hs_names[k]), d12p_gts_find(ds_names[k]), NULL,
                                           d12p_gts_find("gts_tess_quad_ps"),
                                           D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast, &dss, &layout, NULL,
                                           &extra[k]);
         if (SUCCEEDED(extra_hr[k]) && extra[k] == NULL)
            extra_hr[k] = E_FAIL;
      }
   }
   {
      char hrs[96];
      size_t off = 0;

      hrs[0] = '\0';
      for (unsigned k = 0; k < 4; k++)
         off += (size_t)snprintf(hrs + off, sizeof(hrs) - off, "%s0x%08lx", k ? "," : "",
                                 (unsigned long)extra_hr[k]);
      printf(D12P_GTS_TAG " a%u test=gts_tess_cp stage=pso_extra %s removed=0x%08lx\n", idx, hrs,
             (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   }
   for (unsigned k = 0; k < 4; k++) {
      if (FAILED(extra_hr[k])) {
         snprintf(why, sizeof(why), "reason=tess_pso extra=%u hr=0x%08lx removed=0x%08lx", k + 1,
                  (unsigned long)extra_hr[k], (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         if (!g_warp)
            printf("TEST %-12s SKIP %s\n", "gts_tess_cp", why);
         else
            d12p_test("gts_tess_cp", 0, why);
         for (unsigned j = 0; j < 4; j++) {
            if (extra[j] != NULL)
               extra[j]->lpVtbl->Release(extra[j]);
         }
         vb->lpVtbl->Release(vb);
         d12p_gts_item_destroy(&it);
         return;
      }
   }
   uav_hr = d12p_gts_uav_create(dev, 32, 5, &uav);
   printf(D12P_GTS_TAG " a%u test=gts_tess_cp stage=uav hr=0x%08lx bytes=32 draws=5\n", idx,
          (unsigned long)uav_hr);
   if (FAILED(uav_hr)) {
      snprintf(why, sizeof(why), "reason=uav hr=0x%08lx", (unsigned long)uav_hr);
      if (!g_warp)
         printf("TEST %-12s SKIP %s\n", "gts_tess_cp", why);
      else
         d12p_test("gts_tess_cp", 0, why);
      for (unsigned j = 0; j < 4; j++)
         extra[j]->lpVtbl->Release(extra[j]);
      vb->lpVtbl->Release(vb);
      d12p_gts_item_destroy(&it);
      return;
   }

   vbv = d12p_draw_vbv(vb, (UINT)sizeof(vals), 4);
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 0, uav.buf->lpVtbl->GetGPUVirtualAddress(uav.buf));
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   for (unsigned k = 0; k < 5; k++) {
      d12p_gts_uav_clear(cl, &uav, k);
      /* 基础管线状态是 N=3（k=1）；extra[0..3] 按 N=1、4、16、32 的次序（k=0、2、3、4） */
      cl->lpVtbl->SetPipelineState(cl, k == 1 ? it.pso : extra[k == 0 ? 0 : k - 1]);
      cl->lpVtbl->IASetPrimitiveTopology(cl, (D3D_PRIMITIVE_TOPOLOGY)(32u + ns[k]));
      cl->lpVtbl->DrawInstanced(cl, ns[k] * 2u, 1, 0, 0);
      d12p_gts_uav_copy(cl, &uav, k);
   }

   ok = d12p_gts_uav_run(idx, "gts_tess_cp", dev, &it, &uav, &mapped, why, sizeof(why));
   for (unsigned k = 0; ok && k < 5; k++) {
      const UINT32 *reg = mapped + (size_t)k * 8u;
      const unsigned n = ns[k];
      float f0, f1;
      unsigned b0, b1;

      /* 补丁 p 的和是 N*(p*N) + N*(N+1)/2：全是小整数，浮点运算逐位确定（第 6e 节） */
      f0 = (float)(n * (n + 1) / 2);
      f1 = (float)(n * n + n * (n + 1) / 2);
      memcpy(&b0, &f0, sizeof(b0));
      memcpy(&b1, &f1, sizeof(b1));
      printf(D12P_GTS_TAG " a%u test=gts_tess_cp n=%u patch0=%u patch1=%u patch2=%u\n", idx, n, reg[0],
             reg[1], reg[2]);
      if (reg[0] != b0) {
         ok = 0;
         snprintf(why, sizeof(why), "n=%u patch0=%u want %g", n, reg[0], (double)f0);
      } else if (reg[1] != b1) {
         ok = 0;
         snprintf(why, sizeof(why), "n=%u patch1=%u want %g", n, reg[1], (double)f1);
      } else if (reg[2] != 0) {
         ok = 0;
         snprintf(why, sizeof(why), "n=%u patch2=%u want 0 (2 patches)", n, reg[2]);
      }
   }
   d12p_test("gts_tess_cp", ok, ok ? "" : why);
   if (mapped != NULL)
      d12p_gts_uav_unmap(&uav);
   d12p_gts_uav_destroy(&uav);
   for (unsigned j = 0; j < 4; j++)
      extra[j]->lpVtbl->Release(extra[j]);
   vb->lpVtbl->Release(vb);
   d12p_gts_item_destroy(&it);
}

/* 管线统计：四边形域、整数划分、各因子 4、2 个 4 控制点补丁（gts_tess_primid 的前两个
 * 16×16 补丁，整块在视口内），统计查询前后包住这一次绘制。每个补丁 25 个不同域点、
 * 32 个三角形（规范 11.7.2、11.7.6 的同心环三角化）。判（规范 20.4.7）：
 * HSInvocations 为 2（每补丁一次）；DSInvocations 落在 [50, 192]（下限是不同域点数，
 * 上限是每个三角形的每个顶点各一次，线与三角输出允许重复调用）；CInvocations 为 64
 * （细分之后送进裁剪的三角形）；CPrimitives 为 64（三角形都在视口内，裁剪不切分也
 * 不丢弃）。其余七项只打印。统计查询堆建不成时打 SKIP reason=query_heap。 */
static void
d12p_gts_tess_stats(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_RANGE all;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   D3D12_QUERY_DATA_PIPELINE_STATISTICS st;
   HRESULT close_hr, qheap_hr, qbuf_hr, read_hr = E_FAIL, removed;
   void *p = NULL;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_stats", dev, d12p_gts_find("gts_tess_tile_vs"),
                             d12p_gts_find("gts_tess_quad4_hs"), d12p_gts_find("gts_tess_quad_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             NULL, NULL, NULL, &it))
      return;
   /* 统计查询堆放在其余对象之后建：它建不成时原因才写得上 query_heap（照 -qry 的
    * qry_stats） */
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
   qd.Count = 1;
   qd.NodeMask = 0;
   qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qheap);
   if (SUCCEEDED(qheap_hr) && qheap == NULL)
      qheap_hr = E_FAIL;
   qbuf_hr = SUCCEEDED(qheap_hr)
                 ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS),
                                      D3D12_RESOURCE_FLAG_NONE, &qrb)
                 : E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_tess_stats stage=qheap hr=0x%08lx qbuf_hr=0x%08lx\n", idx,
          (unsigned long)qheap_hr, (unsigned long)qbuf_hr);
   if (FAILED(qheap_hr) || FAILED(qbuf_hr)) {
      snprintf(why, sizeof(why), "reason=query_heap hr=0x%08lx qbuf_hr=0x%08lx", (unsigned long)qheap_hr,
               (unsigned long)qbuf_hr);
      if (!g_warp)
         printf("TEST %-14s SKIP %s\n", "gts_tess_stats", why);
      else
         d12p_test("gts_tess_stats", 0, why);
      if (qrb != NULL)
         qrb->lpVtbl->Release(qrb);
      if (qheap != NULL)
         qheap->lpVtbl->Release(qheap);
      d12p_gts_item_destroy(&it);
      return;
   }

   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
   cl->lpVtbl->DrawInstanced(cl, 8, 1, 0, 0);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
   cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0, 1, qrb, 0);

   memset(&st, 0, sizeof(st));
   all.Begin = 0;
   all.End = (SIZE_T)sizeof(st);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, it.pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
      read_hr = qrb->lpVtbl->Map(qrb, 0, &all, &p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         memcpy(&st, p, sizeof(st));
         qrb->lpVtbl->Unmap(qrb, 0, NULL);
      } else {
         read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_GTS_TAG " a%u test=gts_tess_stats stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx removed=0x%08lx\n",
          idx, (unsigned long)close_hr, (unsigned long)run.fence_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)removed);
   printf(D12P_GTS_TAG " a%u test=gts_tess_stats IAVertices=%llu IAPrimitives=%llu VSInvocations=%llu "
          "GSInvocations=%llu GSPrimitives=%llu CInvocations=%llu CPrimitives=%llu PSInvocations=%llu "
          "HSInvocations=%llu DSInvocations=%llu CSInvocations=%llu\n",
          idx, (unsigned long long)st.IAVertices, (unsigned long long)st.IAPrimitives,
          (unsigned long long)st.VSInvocations, (unsigned long long)st.GSInvocations,
          (unsigned long long)st.GSPrimitives, (unsigned long long)st.CInvocations,
          (unsigned long long)st.CPrimitives, (unsigned long long)st.PSInvocations,
          (unsigned long long)st.HSInvocations, (unsigned long long)st.DSInvocations,
          (unsigned long long)st.CSInvocations);

   if (FAILED(close_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (run.wait != WAIT_OBJECT_0) {
      ok = 0;
      d12p_cmd_stage_why(why, sizeof(why), "run", &run);
   } else if (FAILED(read_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
   } else if (st.HSInvocations != 2) {
      ok = 0;
      snprintf(why, sizeof(why), "HSInvocations=%llu want 2 (2 patches)",
               (unsigned long long)st.HSInvocations);
   } else if (st.DSInvocations < 50 || st.DSInvocations > 192) {
      ok = 0;
      snprintf(why, sizeof(why), "DSInvocations=%llu want 50..192 (25 domain points, 32 triangles per patch)",
               (unsigned long long)st.DSInvocations);
   } else if (st.CInvocations != 64) {
      ok = 0;
      snprintf(why, sizeof(why), "CInvocations=%llu want 64 (32 triangles per patch after tessellation)",
               (unsigned long long)st.CInvocations);
   } else if (st.CPrimitives != 64) {
      ok = 0;
      snprintf(why, sizeof(why), "CPrimitives=%llu want 64 (no triangle crosses the viewport)",
               (unsigned long long)st.CPrimitives);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "device removed=0x%08lx", (unsigned long)removed);
   } else {
      ok = 1;
   }
   d12p_test("gts_tess_stats", ok, ok ? "" : why);
   if (qrb != NULL)
      qrb->lpVtbl->Release(qrb);
   if (qheap != NULL)
      qheap->lpVtbl->Release(qheap);
   d12p_gts_item_destroy(&it);
}

/* fxc 编的管线：与 gts_tess_quad 同形的四边形域补丁，四个阶段都用 fxc 编的 SM 5.0
 * （外壳带分叉与合并阶段）。运行时拒绝 DXBC 与 DXIL 在同一份管线状态里混用（只把
 * 外壳与域两段换成 fxc 时 CreateGraphicsPipelineState 以 E_INVALIDARG 拒绝，WARP 实测），
 * 因此顶点与像素也各编一份 vs_5_0 与 ps_5_0。判据与 gts_tess_quad 相同。明细行从
 * 容器的程序块（SHEX）读出主次版本（开发板上由驱动日志取回运行时交给驱动的程序
 * 版本，与此行对照）。 */
static void
d12p_gts_tess_fxc(unsigned idx, ID3D12Device *dev)
{
   D12P_GTS_ITEM it;
   ID3D12GraphicsCommandList *cl;
   unsigned vs_major = 0, vs_minor = 0, hs_major = 0, hs_minor = 0, ds_major = 0, ds_minor = 0;
   unsigned ps_major = 0, ps_minor = 0;
   char why[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_tess_fxc", dev, d12p_gts_find("gts_tess_fxc_vs"),
                             d12p_gts_find("gts_tess_fxc_hs"), d12p_gts_find("gts_tess_fxc_ds"),
                             NULL, d12p_gts_find("gts_tess_fxc_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             NULL, NULL, NULL, &it))
      return;
   (void)d12p_gts_prog_version(d12p_gts_find("gts_tess_fxc_vs"), &vs_major, &vs_minor);
   (void)d12p_gts_prog_version(d12p_gts_find("gts_tess_fxc_hs"), &hs_major, &hs_minor);
   (void)d12p_gts_prog_version(d12p_gts_find("gts_tess_fxc_ds"), &ds_major, &ds_minor);
   (void)d12p_gts_prog_version(d12p_gts_find("gts_tess_fxc_ps"), &ps_major, &ps_minor);
   printf(D12P_GTS_TAG " a%u test=gts_tess_fxc stage=prog vs=%u.%u hs=%u.%u ds=%u.%u ps=%u.%u\n", idx,
          vs_major, vs_minor, hs_major, hs_minor, ds_major, ds_minor, ps_major, ps_minor);
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

   ok = d12p_gts_finish(idx, "gts_tess_fxc", dev, &it, d12p_gts_tess_want_quad, why, sizeof(why));
   d12p_test("gts_tess_fxc", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it);
}

/* 间接绘制：DRAW 命令签名（步长 16，一个 D3D12_DRAW_ARGUMENTS；签名不带根签名）
 * 分两次 ExecuteIndirect 画 gts_tess_quad 的补丁（4 顶点）与 gts_tess_gs 的形状
 * （9 顶点），各画进一张目标。判两张读回与直接绘制的期望逐像素相同。命令签名建
 * 不成时打 SKIP reason=indirect_draw（间接绘制由 D12-QRY 提供）。 */
static void
d12p_gts_tess_indirect(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_DRAW_ARGUMENTS draw_q = { 4, 1, 0, 0 };
   static const D3D12_DRAW_ARGUMENTS draw_g = { 9, 1, 0, 0 };
   D12P_GTS_ITEM it_q, it_g;
   ID3D12CommandSignature *sig = NULL;
   ID3D12Resource *args_q = NULL, *args_g = NULL;
   ID3D12GraphicsCommandList *cl;
   HRESULT sig_hr, args_hr;
   char why[192] = "", why_q[128] = "", why_g[128] = "";
   int ok_q, ok_g, ok;

   sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
   printf(D12P_GTS_TAG " a%u test=gts_tess_indirect stage=sig hr=0x%08lx stride=16 type=DRAW\n", idx,
          (unsigned long)sig_hr);
   if (FAILED(sig_hr)) {
      snprintf(why, sizeof(why), "reason=indirect_draw stage=sig hr=0x%08lx", (unsigned long)sig_hr);
      if (!g_warp)
         printf("TEST %-15s SKIP %s\n", "gts_tess_indirect", why);
      else
         d12p_test("gts_tess_indirect", 0, why);
      return;
   }
   args_hr = d12p_draw_upload(dev, &draw_q, sizeof(draw_q), &args_q);
   if (SUCCEEDED(args_hr))
      args_hr = d12p_draw_upload(dev, &draw_g, sizeof(draw_g), &args_g);
   printf(D12P_GTS_TAG " a%u test=gts_tess_indirect stage=args hr=0x%08lx bytes=16+16\n", idx,
          (unsigned long)args_hr);
   if (FAILED(args_hr)) {
      snprintf(why, sizeof(why), "reason=indirect_draw stage=args hr=0x%08lx", (unsigned long)args_hr);
      if (!g_warp)
         printf("TEST %-15s SKIP %s\n", "gts_tess_indirect", why);
      else
         d12p_test("gts_tess_indirect", 0, why);
      sig->lpVtbl->Release(sig);
      return;
   }

   /* 两份管线状态与目标：四边形域的补丁（判渐变）与带几何段的三角补丁（判补丁号） */
   if (!d12p_gts_item_create(idx, "gts_tess_indirect", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_quad4_hs"), d12p_gts_find("gts_tess_quad_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             NULL, NULL, NULL, &it_q)) {
      sig->lpVtbl->Release(sig);
      args_q->lpVtbl->Release(args_q);
      args_g->lpVtbl->Release(args_g);
      return;
   }
   if (!d12p_gts_item_create(idx, "gts_tess_indirect", dev, d12p_gts_find("gts_tess_strips_vs"),
                             d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                             d12p_gts_find("gts_tess_pass_gs"), d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_gs_pso",
                             NULL, NULL, NULL, &it_g)) {
      d12p_gts_item_destroy(&it_q);
      sig->lpVtbl->Release(sig);
      args_q->lpVtbl->Release(args_q);
      args_g->lpVtbl->Release(args_g);
      return;
   }

   d12p_gts_begin(&it_q);
   cl = it_q.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_q, 0, NULL, 0);
   ok_q = d12p_gts_finish(idx, "gts_tess_indirect", dev, &it_q, d12p_gts_tess_want_quad, why_q,
                          sizeof(why_q));

   d12p_gts_begin(&it_g);
   cl = it_g.pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args_g, 0, NULL, 0);
   ok_g = d12p_gts_finish(idx, "gts_tess_indirect", dev, &it_g, d12p_gts_tess_want_gsid, why_g,
                          sizeof(why_g));

   ok = ok_q && ok_g;
   if (!ok_q)
      snprintf(why, sizeof(why), "quad %s", why_q);
   else if (!ok_g)
      snprintf(why, sizeof(why), "gs %s", why_g);
   d12p_test("gts_tess_indirect", ok, ok ? "" : why);
   d12p_gts_item_destroy(&it_q);
   d12p_gts_item_destroy(&it_g);
   args_q->lpVtbl->Release(args_q);
   args_g->lpVtbl->Release(args_g);
   sig->lpVtbl->Release(sig);
}

/* 双队列：两条直接队列各录一张命令列表，各画一次 gts_tess_quad 的补丁（渐变）与
 * 一次线框填充（WIREFRAME）的细分三角（绿、画在渐变之上），画进各自的目标；两条
 * 一起提交、各自等待，重复 20 遍。判每一遍两边读回的渐变不符像素数（线框覆盖的
 * 像素）都与第一遍相同且小于整张。 */
static void
d12p_gts_tess_queues(unsigned idx, ID3D12Device *dev)
{
   D3D12_RASTERIZER_DESC rast_solid, rast_wire;
   D3D12_DEPTH_STENCIL_DESC dss;
   D12P_GTS_ITEM it;
   D12P_DRAW_TARGET t2;
   D12P_DRAW_PASS pass2;
   D12P_CMD_RUN run[2];
   ID3D12PipelineState *pso_quad2 = NULL, *pso_wire1 = NULL, *pso_wire2 = NULL;
   const char *t2_stage = "";
   HRESULT target2_hr, pass2_hr, quad2_hr, wire1_hr, wire2_hr, close_hr;
   unsigned first[2] = { 0, 0 };
   char why[192] = "";
   int ok = 1;

   /* 光栅器：实心的四边形渐变与线框的细分三角各一份；深度关（照细分的各项） */
   d12p_gfx_default_rasterizer(&rast_solid);
   rast_wire = rast_solid;
   rast_wire.FillMode = D3D12_FILL_MODE_WIREFRAME;
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

   /* 第一条队列与它的实心管线状态由 item_create 建（带外壳与域，失败按 tess_pso 跳）；
    * 第二条队列、目标与另三份管线状态在下面补齐 */
   if (!d12p_gts_item_create(idx, "gts_tess_queues", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_quad4_hs"), d12p_gts_find("gts_tess_quad_ds"),
                             NULL, d12p_gts_find("gts_tess_quad_ps"),
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "tess_pso",
                             NULL, NULL, NULL, &it))
      return;
   target2_hr = d12p_draw_target_create(dev, &t2, &t2_stage);
   pass2_hr = SUCCEEDED(target2_hr) ? d12p_draw_pass_create(dev, &pass2) : E_FAIL;
   quad2_hr = SUCCEEDED(pass2_hr)
                  ? d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_corner_vs"),
                                        d12p_gts_find("gts_tess_quad4_hs"), d12p_gts_find("gts_tess_quad_ds"),
                                        NULL, d12p_gts_find("gts_tess_quad_ps"),
                                        D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast_solid, &dss, NULL, NULL,
                                        &pso_quad2)
                  : E_FAIL;
   wire1_hr = SUCCEEDED(quad2_hr) && pso_quad2 != NULL
                  ? d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_wind_vs"),
                                        d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                                        NULL, d12p_gts_find("gts_tess_point_ps"),
                                        D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast_wire, &dss, NULL, NULL,
                                        &pso_wire1)
                  : E_FAIL;
   wire2_hr = SUCCEEDED(wire1_hr) && pso_wire1 != NULL
                  ? d12p_gts_pso_create(dev, it.rs, d12p_gts_find("gts_tess_wind_vs"),
                                        d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_tess_tri_ds"),
                                        NULL, d12p_gts_find("gts_tess_point_ps"),
                                        D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &rast_wire, &dss, NULL, NULL,
                                        &pso_wire2)
                  : E_FAIL;
   if (SUCCEEDED(quad2_hr) && pso_quad2 == NULL)
      quad2_hr = E_FAIL;
   if (SUCCEEDED(wire1_hr) && pso_wire1 == NULL)
      wire1_hr = E_FAIL;
   if (SUCCEEDED(wire2_hr) && pso_wire2 == NULL)
      wire2_hr = E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_tess_queues stage=setup target2_hr=0x%08lx pass2_hr=0x%08lx "
          "pso_quad2_hr=0x%08lx pso_wire1_hr=0x%08lx pso_wire2_hr=0x%08lx removed=0x%08lx\n",
          idx, (unsigned long)target2_hr, (unsigned long)pass2_hr, (unsigned long)quad2_hr,
          (unsigned long)wire1_hr, (unsigned long)wire2_hr,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   if (FAILED(target2_hr) || FAILED(pass2_hr) || FAILED(quad2_hr) || FAILED(wire1_hr) || FAILED(wire2_hr)) {
      snprintf(why, sizeof(why), "reason=tess_pso target2_hr=0x%08lx pass2_hr=0x%08lx pso2_hr=0x%08lx "
               "wire1_hr=0x%08lx wire2_hr=0x%08lx",
               (unsigned long)target2_hr, (unsigned long)pass2_hr, (unsigned long)quad2_hr,
               (unsigned long)wire1_hr, (unsigned long)wire2_hr);
      if (!g_warp)
         printf("TEST %-15s SKIP %s\n", "gts_tess_queues", why);
      else
         d12p_test("gts_tess_queues", 0, why);
      if (pso_wire2 != NULL)
         pso_wire2->lpVtbl->Release(pso_wire2);
      if (pso_wire1 != NULL)
         pso_wire1->lpVtbl->Release(pso_wire1);
      if (pso_quad2 != NULL)
         pso_quad2->lpVtbl->Release(pso_quad2);
      if (pass2.list != NULL)
         d12p_draw_pass_destroy(&pass2);
      d12p_draw_target_destroy(&t2);
      d12p_gts_item_destroy(&it);
      return;
   }

   for (unsigned r = 0; r < 20 && ok; r++) {
      unsigned mismatch[2] = { 0, 0 }, judged[2] = { 0, 0 };

      /* 两条队列各录一张列表：清一次、画实心的四边形补丁、再画线框的细分三角 */
      for (unsigned s = 0; s < 2; s++) {
         ID3D12GraphicsCommandList *l = s == 0 ? it.pass.list : pass2.list;
         D12P_DRAW_TARGET *t = s == 0 ? &it.t : &t2;

         if (r > 0) {
            if (s == 0)
               l->lpVtbl->Reset(l, it.pass.alloc, NULL);
            else
               l->lpVtbl->Reset(l, pass2.alloc, NULL);
         }
         d12p_compute_transition(l, t->tex, r == 0 ? D3D12_RESOURCE_STATE_COMMON
                                                   : D3D12_RESOURCE_STATE_COPY_SOURCE,
                                 D3D12_RESOURCE_STATE_RENDER_TARGET);
         l->lpVtbl->OMSetRenderTargets(l, 1, &t->rtv, FALSE, NULL);
         l->lpVtbl->ClearRenderTargetView(l, t->rtv, d12p_draw_clear_color, 0, NULL);
         d12p_draw_viewport(l, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
         d12p_draw_scissor(l, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
         l->lpVtbl->SetGraphicsRootSignature(l, it.rs);
         l->lpVtbl->SetPipelineState(l, s == 0 ? it.pso : pso_quad2);
         l->lpVtbl->IASetPrimitiveTopology(l, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
         l->lpVtbl->DrawInstanced(l, 4, 1, 0, 0);
         l->lpVtbl->SetPipelineState(l, s == 0 ? pso_wire1 : pso_wire2);
         l->lpVtbl->IASetPrimitiveTopology(l, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
         l->lpVtbl->DrawInstanced(l, 3, 1, 0, 0);
         d12p_draw_copy(l, t);
      }
      close_hr = it.pass.list->lpVtbl->Close(it.pass.list);
      {
         HRESULT close2_hr = pass2.list->lpVtbl->Close(pass2.list);
         char run_why[96];

         /* 两条一起提交（各自队列的 ExecuteCommandLists 都返回之后再等待） */
         memset(run, 0, sizeof(run));
         run[0].wait = WAIT_FAILED;
         run[1].wait = WAIT_FAILED;
         d12p_cmd_execute(dev, it.pass.queue, it.pass.list, &run[0]);
         d12p_cmd_execute(dev, pass2.queue, pass2.list, &run[1]);
         d12p_cmd_run_wait(&run[0]);
         d12p_cmd_run_wait(&run[1]);
         if (FAILED(close_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "round=%u close_a_hr=0x%08lx", r, (unsigned long)close_hr);
         } else if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "round=%u close_b_hr=0x%08lx", r, (unsigned long)close2_hr);
         } else if (run[0].wait != WAIT_OBJECT_0) {
            d12p_cmd_run_why(&run[0], run_why, sizeof(run_why));
            ok = 0;
            snprintf(why, sizeof(why), "round=%u a %s", r, run_why);
         } else if (run[1].wait != WAIT_OBJECT_0) {
            d12p_cmd_run_why(&run[1], run_why, sizeof(run_why));
            ok = 0;
            snprintf(why, sizeof(why), "round=%u b %s", r, run_why);
         }
      }
      if (ok) {
         /* 读回比对：与渐变期望不符的像素就是线框覆盖的像素，判它每遍稳定 */
         for (unsigned s = 0; s < 2; s++) {
            unsigned bad_x = 0, bad_y = 0;
            unsigned char got[4], expect[4];
            D12P_DRAW_TARGET *t = s == 0 ? &it.t : &t2;
            HRESULT read_hr = d12p_gts_read(t, d12p_gts_tess_want_quad, &judged[s], &mismatch[s], &bad_x,
                                            &bad_y, got, expect);

            if (FAILED(read_hr)) {
               ok = 0;
               snprintf(why, sizeof(why), "round=%u %c read_hr=0x%08lx", r, s == 0 ? 'a' : 'b',
                        (unsigned long)read_hr);
               break;
            }
         }
      }
      if (ok) {
         if (r == 0) {
            first[0] = mismatch[0];
            first[1] = mismatch[1];
            if (first[0] >= judged[0] || first[1] >= judged[1]) {
               ok = 0;
               snprintf(why, sizeof(why), "round=0 a_mismatch=%u b_mismatch=%u judged=%u (wire covers all)",
                        first[0], first[1], judged[0]);
            }
         } else if (mismatch[0] != first[0] || mismatch[1] != first[1]) {
            ok = 0;
            snprintf(why, sizeof(why), "round=%u a_mismatch=%u b_mismatch=%u want %u,%u (unstable)", r,
                     mismatch[0], mismatch[1], first[0], first[1]);
         }
      }
      printf(D12P_GTS_TAG " a%u test=gts_tess_queues round=%u a_mismatch=%u b_mismatch=%u judged=%u\n", idx, r,
             mismatch[0], mismatch[1], judged[0]);
   }
   d12p_test("gts_tess_queues", ok, ok ? "" : why);
   if (pso_wire2 != NULL)
      pso_wire2->lpVtbl->Release(pso_wire2);
   if (pso_wire1 != NULL)
      pso_wire1->lpVtbl->Release(pso_wire1);
   if (pso_quad2 != NULL)
      pso_quad2->lpVtbl->Release(pso_quad2);
   d12p_draw_pass_destroy(&pass2);
   d12p_draw_target_destroy(&t2);
   d12p_gts_item_destroy(&it);
}

/* ---- 流输出的六项 -------------------------------------------------------- */

/* 没有几何段、一块缓冲：声明按 {SV_Position 的 xy}、{一个间隔}、{TEXCOORD0 的 yzw}
 * 排成 24 字节，间隔占的 4 字节保持 0xCDCDCDCD。画一个三角形，判 3 × 24 字节与填充
 * 大小 72。 */
static void
d12p_gts_so_vs(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      /* Stream、SemanticName、SemanticIndex、StartComponent、ComponentCount、OutputSlot */
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, 0 };
   static const unsigned want_filled[1] = { 72 };
   UINT32 want[18], got[18];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   HRESULT so_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_so_vs", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL, NULL,
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D12_CULL_MODE_NONE, "pso", NULL, NULL,
                             &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 72, &so);
   printf(D12P_GTS_TAG " a%u test=gts_so_vs stage=so hr=0x%08lx bytes=72\n", idx, (unsigned long)so_hr);
   if (FAILED(so_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)so_hr);
      d12p_test("gts_so_vs", 0, why);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }
   for (unsigned v = 0; v < 3; v++)
      d12p_gts_so_vertex_words(v, &want[6u * v]);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      judged = 18;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
   }
   ok = d12p_gts_so_report(idx, "gts_so_vs", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 0, 0,
                           0, reason, why, sizeof(why));
   d12p_test("gts_so_vs", ok, ok ? "" : why);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* 带几何段、两条流各一块缓冲：几何段每次调用只往一条流发点（pid 偶数走流 0、奇数走
 * 流 1），TEXCOORD0 写进流 0 的缓冲 0（步长 16）、TEXCOORD1 写进流 1 的缓冲 1（步长 8），
 * RasterizedStream 为 0。画 4 个点：pid 0、2 走流 0，pid 1、3 走流 1，判缓冲 0 的两项
 * （2 × 16 = 32 字节）与缓冲 1 的两项（2 × 8 = 16 字节），两个填充大小 32、16。
 *
 * 每次调用只发一条流是刻意的保守写法：同一次调用里向两条流各发一个点的形状在电脑上实测
 * 也写出两条流（WARP、NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 上都是
 * filled=64,32，四个点；复现用的最小形状是两个 inout PointStream 参数、两处 Append 各
 * 一次、每条流各一个只带自己语义的输出结构）。分流之后每个点的归属只由 pid 决定，判定
 * 不依赖适配器对一次调用发多条流的处理。流 2 与流 3 的端到端覆盖缺失；这两个流号按同一段
 * 换算代码处理，几何段的行偏移在规则头的单测里以流 2 覆盖。 */
static void
d12p_gts_so_gs(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[2] = {
      { 0, "TEXCOORD", 0, 0, 4, 0 },
      { 1, "TEXCOORD", 1, 0, 2, 1 },
   };
   static const UINT strides[2] = { 16, 8 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 2, strides, 2, 0 };
   static const unsigned want_filled[2] = { 32, 16 };
   static const unsigned pid0[2] = { 0, 2 }, pid1[2] = { 1, 3 };
   UINT32 want0[8], want1[4], got0[8], got1[4];
   unsigned filled[2] = { 0, 0 };
   D12P_GTS_SO so0, so1;
   D12P_GTS_SO *const sop[2] = { &so0, &so1 };
   UINT32 *const words[2] = { got0, got1 };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   HRESULT so_hr, so1_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_so_gs", dev, d12p_gts_find("gts_point_vs"), NULL, NULL,
                             d12p_gts_find("gts_so_gs"), NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT,
                             D3D12_CULL_MODE_NONE, "gs_pso", NULL, NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 32, &so0);
   so1_hr = SUCCEEDED(so_hr) ? d12p_gts_so_create(dev, 16, &so1) : E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_so_gs stage=so hr0=0x%08lx hr1=0x%08lx bytes=32,16\n", idx,
          (unsigned long)so_hr, (unsigned long)so1_hr);
   if (FAILED(so_hr) || FAILED(so1_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr0=0x%08lx hr1=0x%08lx", (unsigned long)so_hr,
               (unsigned long)so1_hr);
      d12p_test("gts_so_gs", 0, why);
      d12p_gts_so_destroy(&so1);
      d12p_gts_so_destroy(&so0);
      d12p_gts_item_destroy(&it);
      return;
   }
   /* 4 个点里 pid 0、2 走流 0（缓冲 0，步长 16），pid 1、3 走流 1（缓冲 1，步长 8）：
    * 填充大小是 2 × 16 与 2 × 8 */
   d12p_gts_so_gs_words0(pid0, 2, want0);
   d12p_gts_so_gs_words1(pid1, 2, want1);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 2, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);

   d12p_gts_so_copy_out(cl, sop, 2);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 2, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      judged = 12;
      mismatch = d12p_gts_so_count(got0, want0, 8, 0, reason, sizeof(reason));
      if (mismatch == 0)
         mismatch = d12p_gts_so_count(got1, want1, 4, 1, reason, sizeof(reason));
      for (unsigned i = 0; i < 2; i++)
         if (filled[i] != want_filled[i] && reason[0] == '\0')
            snprintf(reason, sizeof(reason), "buffer=%u filled=%u want=%u", i, filled[i], want_filled[i]);
   }
   ok = d12p_gts_so_report(idx, "gts_so_gs", dev, close_hr, &run, read_hr, judged, mismatch, filled, 2, 0, 0,
                           0, reason, why, sizeof(why));
   d12p_test("gts_so_gs", ok, ok ? "" : why);
   d12p_gts_so_destroy(&so1);
   d12p_gts_so_destroy(&so0);
   d12p_gts_item_destroy(&it);
}

/* 续写与统计：一块 360 字节的缓冲（5 个三角形的 15 个顶点），先画 2 个三角形（6 个
 * 顶点），再在一条流输出统计查询里画 4 个三角形（12 个顶点）。判填充大小 360、第二次
 * 绘制的数据从偏移 144 起续写、只写入 3 个整三角形（第 4 个放不下，整条流停止）、查询
 * 的数出来的图元数为 3、需要的图元数为 4。 */
static void
d12p_gts_so_append(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, 0 };
   static const unsigned want_filled[1] = { 360 };
   UINT32 want[90], got[90];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   D3D12_QUERY_DATA_SO_STATISTICS stats[1];
   HRESULT so_hr, qheap_hr, qrb_hr, close_hr = E_FAIL, read_hr = E_FAIL, stats_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_so_append", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL,
                             NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D12_CULL_MODE_NONE, "pso",
                             NULL, NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 360, &so);
   qheap_hr = SUCCEEDED(so_hr) ? d12p_gts_qheap_create(dev, D3D12_QUERY_HEAP_TYPE_SO_STATISTICS, 1, &qheap)
                               : E_FAIL;
   qrb_hr = SUCCEEDED(qheap_hr)
               ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 16, D3D12_RESOURCE_FLAG_NONE, &qrb)
               : E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_so_append stage=so hr=0x%08lx bytes=360 qheap_hr=0x%08lx "
          "qbuf_hr=0x%08lx\n",
          idx, (unsigned long)so_hr, (unsigned long)qheap_hr, (unsigned long)qrb_hr);
   if (FAILED(so_hr) || FAILED(qheap_hr) || FAILED(qrb_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx qheap_hr=0x%08lx qbuf_hr=0x%08lx",
               (unsigned long)so_hr, (unsigned long)qheap_hr, (unsigned long)qrb_hr);
      d12p_test("gts_so_append", 0, why);
      if (qrb != NULL)
         qrb->lpVtbl->Release(qrb);
      if (qheap != NULL)
         qheap->lpVtbl->Release(qheap);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }
   /* 前 2 个三角形的顶点号 0～5，第二次绘制的 9 个顶点（3 个三角形）的顶点号 0～8 */
   for (unsigned v = 0; v < 15; v++)
      d12p_gts_so_vertex_words(v < 6u ? v : v - 6u, &want[6u * v]);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->DrawInstanced(cl, 12, 1, 0, 0);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0, 1, qrb, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      stats_hr = d12p_gts_so_stats_read(qrb, 1, stats);
      judged = 90;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
      else if (FAILED(stats_hr) && reason[0] == '\0')
         snprintf(reason, sizeof(reason), "stats_read_hr=0x%08lx", (unsigned long)stats_hr);
      else if (reason[0] == '\0' && stats[0].NumPrimitivesWritten != 3ull)
         snprintf(reason, sizeof(reason), "written=%llu want=3",
                  (unsigned long long)stats[0].NumPrimitivesWritten);
      else if (reason[0] == '\0' && stats[0].PrimitivesStorageNeeded != 4ull)
         snprintf(reason, sizeof(reason), "needed=%llu want=4",
                  (unsigned long long)stats[0].PrimitivesStorageNeeded);
      printf(D12P_GTS_TAG " a%u test=gts_so_append stage=query type=so_statistics_stream0 read_hr=0x%08lx "
             "written=%llu needed=%llu want_written=3 want_needed=4\n",
             idx, (unsigned long)stats_hr, (unsigned long long)stats[0].NumPrimitivesWritten,
             (unsigned long long)stats[0].PrimitivesStorageNeeded);
   }
   ok = d12p_gts_so_report(idx, "gts_so_append", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 0,
                           0, 0, reason, why, sizeof(why));
   d12p_test("gts_so_append", ok, ok ? "" : why);
   qrb->lpVtbl->Release(qrb);
   qheap->lpVtbl->Release(qheap);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* 跨渲染通道累加：流 0、1、2 的三条流输出查询在第一次绘制之前开始，画 2 个点，插一次
 * 与查询无关的 16 字节缓冲拷贝使驱动在这里结束渲染通道、另起一段，再画 2 个点，最后
 * 结束三条查询并解析。两次绘制各 2 个点、SV_PrimitiveID 按绘制从 0 起，因此每次绘制
 * 分别给流 0 与流 1 各发一个点：判流 0 与流 1 的数出来与需要的图元数都是 2、流 2 都是 0，
 * 两块缓冲各两项（内容与填充大小按 gts_so_gs 的分流算，填充大小 32、16）。 */
static void
d12p_gts_so_stats(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[2] = {
      { 0, "TEXCOORD", 0, 0, 4, 0 },
      { 1, "TEXCOORD", 1, 0, 2, 1 },
   };
   static const UINT strides[2] = { 16, 8 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 2, strides, 2, 0 };
   static const unsigned want_filled[2] = { 32, 16 };
   static const unsigned pid0[2] = { 0, 0 }, pid1[2] = { 1, 1 };
   static const unsigned char zeros[16] = { 0 };
   UINT32 want0[8], want1[4], got0[8], got1[4];
   unsigned filled[2] = { 0, 0 };
   D12P_GTS_SO so0, so1;
   D12P_GTS_SO *const sop[2] = { &so0, &so1 };
   UINT32 *const words[2] = { got0, got1 };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL, *up = NULL, *cp = NULL;
   D3D12_QUERY_DATA_SO_STATISTICS stats[3];
   HRESULT so_hr, so1_hr, qheap_hr, qrb_hr, up_hr, cp_hr;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, stats_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   memset(stats, 0, sizeof(stats));
   if (!d12p_gts_item_create(idx, "gts_so_stats", dev, d12p_gts_find("gts_point_vs"), NULL, NULL,
                             d12p_gts_find("gts_so_gs"), NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT,
                             D3D12_CULL_MODE_NONE, "gs_pso", NULL, NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 32, &so0);
   so1_hr = SUCCEEDED(so_hr) ? d12p_gts_so_create(dev, 16, &so1) : E_FAIL;
   qheap_hr = SUCCEEDED(so1_hr)
                  ? d12p_gts_qheap_create(dev, D3D12_QUERY_HEAP_TYPE_SO_STATISTICS, 3, &qheap)
                  : E_FAIL;
   qrb_hr = SUCCEEDED(qheap_hr)
               ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 48, D3D12_RESOURCE_FLAG_NONE, &qrb)
               : E_FAIL;
   /* 拷贝的两块缓冲：上传堆一块（只作源）、回读堆一块（只作目的），都不动它们的屏障 */
   up_hr = SUCCEEDED(qrb_hr) ? d12p_draw_upload(dev, zeros, sizeof(zeros), &up) : E_FAIL;
   cp_hr = SUCCEEDED(up_hr) ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, sizeof(zeros),
                                                 D3D12_RESOURCE_FLAG_NONE, &cp)
                            : E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_so_stats stage=so hr0=0x%08lx hr1=0x%08lx bytes=32,16 "
          "qheap_hr=0x%08lx qbuf_hr=0x%08lx copy_hr=0x%08lx,0x%08lx\n",
          idx, (unsigned long)so_hr, (unsigned long)so1_hr, (unsigned long)qheap_hr,
          (unsigned long)qrb_hr, (unsigned long)up_hr, (unsigned long)cp_hr);
   if (FAILED(so_hr) || FAILED(so1_hr) || FAILED(qheap_hr) || FAILED(qrb_hr) || FAILED(up_hr) ||
       FAILED(cp_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr0=0x%08lx hr1=0x%08lx qheap_hr=0x%08lx "
               "qbuf_hr=0x%08lx copy_hr=0x%08lx,0x%08lx",
               (unsigned long)so_hr, (unsigned long)so1_hr, (unsigned long)qheap_hr,
               (unsigned long)qrb_hr, (unsigned long)up_hr, (unsigned long)cp_hr);
      d12p_test("gts_so_stats", 0, why);
      if (cp != NULL)
         cp->lpVtbl->Release(cp);
      if (up != NULL)
         up->lpVtbl->Release(up);
      if (qrb != NULL)
         qrb->lpVtbl->Release(qrb);
      if (qheap != NULL)
         qheap->lpVtbl->Release(qheap);
      d12p_gts_so_destroy(&so1);
      d12p_gts_so_destroy(&so0);
      d12p_gts_item_destroy(&it);
      return;
   }
   /* 两次绘制各 2 个点：几何段的 SV_PrimitiveID 按绘制从 0 起（同一进程里 WARP 实测：
    * 第二次绘制交来的又是 pid 0、1），因此每次绘制各给流 0 与流 1 发一个点。缓冲 0 的两
    * 项都是 pid 0 的 TEXCOORD0 (0, 1, 2, 3)，缓冲 1 的两项都是 pid 1 的 TEXCOORD1
    * (10, 11)；填充大小是 2 × 16 与 2 × 8。 */
   d12p_gts_so_gs_words0(pid0, 2, want0);
   d12p_gts_so_gs_words1(pid1, 2, want1);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 2, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM1, 1);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM2, 2);
   cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);
   cl->lpVtbl->CopyBufferRegion(cl, cp, 0, up, 0, (UINT64)sizeof(zeros));
   cl->lpVtbl->DrawInstanced(cl, 2, 1, 0, 0);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM1, 1);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM2, 2);
   cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0, 3, qrb, 0);

   d12p_gts_so_copy_out(cl, sop, 2);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 2, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      stats_hr = d12p_gts_so_stats_read(qrb, 3, stats);
      judged = 12;
      mismatch = d12p_gts_so_count(got0, want0, 8, 0, reason, sizeof(reason));
      if (mismatch == 0)
         mismatch = d12p_gts_so_count(got1, want1, 4, 1, reason, sizeof(reason));
      for (unsigned i = 0; i < 2; i++)
         if (filled[i] != want_filled[i] && reason[0] == '\0')
            snprintf(reason, sizeof(reason), "buffer=%u filled=%u want=%u", i, filled[i], want_filled[i]);
      if (FAILED(stats_hr) && reason[0] == '\0')
         snprintf(reason, sizeof(reason), "stats_read_hr=0x%08lx", (unsigned long)stats_hr);
      for (unsigned s = 0; s < 3 && reason[0] == '\0'; s++) {
         const unsigned want = s < 2 ? 2u : 0u;

         if (stats[s].NumPrimitivesWritten != want || stats[s].PrimitivesStorageNeeded != want)
            snprintf(reason, sizeof(reason), "stream=%u written=%llu needed=%llu want=%u", s,
                     (unsigned long long)stats[s].NumPrimitivesWritten,
                     (unsigned long long)stats[s].PrimitivesStorageNeeded, want);
      }
      printf(D12P_GTS_TAG " a%u test=gts_so_stats stage=query read_hr=0x%08lx "
             "written0=%llu needed0=%llu written1=%llu needed1=%llu written2=%llu needed2=%llu "
             "want_written0=2 want_written1=2 want_written2=0\n",
             idx, (unsigned long)stats_hr, (unsigned long long)stats[0].NumPrimitivesWritten,
             (unsigned long long)stats[0].PrimitivesStorageNeeded,
             (unsigned long long)stats[1].NumPrimitivesWritten,
             (unsigned long long)stats[1].PrimitivesStorageNeeded,
             (unsigned long long)stats[2].NumPrimitivesWritten,
             (unsigned long long)stats[2].PrimitivesStorageNeeded);
   }
   ok = d12p_gts_so_report(idx, "gts_so_stats", dev, close_hr, &run, read_hr, judged, mismatch, filled, 2, 0,
                           0, 0, reason, why, sizeof(why));
   d12p_test("gts_so_stats", ok, ok ? "" : why);
   cp->lpVtbl->Release(cp);
   up->lpVtbl->Release(up);
   qrb->lpVtbl->Release(qrb);
   qheap->lpVtbl->Release(qheap);
   d12p_gts_so_destroy(&so1);
   d12p_gts_so_destroy(&so0);
   d12p_gts_item_destroy(&it);
}

/* 不光栅化：与 gts_so_vs 同一份顶点着色器与声明，RasterizedStream 为
 * D3D12_SO_NO_RASTERIZED_STREAM、没有像素着色器。判流输出与 gts_so_vs 相同，另判渲染
 * 目标的 4096 个像素全是清除色（黑）。 */
static void
d12p_gts_so_norast(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, D3D12_SO_NO_RASTERIZED_STREAM };
   static const unsigned want_filled[1] = { 72 };
   UINT32 want[18], got[18];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   HRESULT so_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0, px_judged = 0, px_mismatch = 0;
   unsigned px_bad_x = 0, px_bad_y = 0;
   unsigned char px_got[4], px_want[4];
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_so_norast", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL,
                             NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, D3D12_CULL_MODE_NONE, "pso",
                             NULL, NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 72, &so);
   printf(D12P_GTS_TAG " a%u test=gts_so_norast stage=so hr=0x%08lx bytes=72 rasterized_stream=0x%08lx\n",
          idx, (unsigned long)so_hr, (unsigned long)D3D12_SO_NO_RASTERIZED_STREAM);
   if (FAILED(so_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)so_hr);
      d12p_test("gts_so_norast", 0, why);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }
   for (unsigned v = 0; v < 3; v++)
      d12p_gts_so_vertex_words(v, &want[6u * v]);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   d12p_draw_copy(cl, &it.t);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      HRESULT px_hr;

      judged = 18;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
      px_hr = d12p_gts_read(&it.t, d12p_gts_want_black, &px_judged, &px_mismatch, &px_bad_x, &px_bad_y,
                            px_got, px_want);
      if (FAILED(px_hr) && reason[0] == '\0')
         snprintf(reason, sizeof(reason), "pixel_read_hr=0x%08lx", (unsigned long)px_hr);
      else if (px_mismatch != 0 && reason[0] == '\0')
         snprintf(reason, sizeof(reason), "px_first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", px_bad_x,
                  px_bad_y, px_got[0], px_got[1], px_got[2], px_got[3], px_want[0], px_want[1], px_want[2],
                  px_want[3]);
   }
   ok = d12p_gts_so_report(idx, "gts_so_norast", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 1,
                           px_judged, px_mismatch, reason, why, sizeof(why));
   d12p_test("gts_so_norast", ok, ok ? "" : why);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* 域着色器直接带流输出：三个控制点的三角补丁、整数划分、因子全 1，域段输出位置与
 * TEXCOORD0 = (u, v, w, 1)。判填充大小 48、三个顶点的 (u, v, w) 作为集合等于
 * {(1,0,0)、(0,1,0)、(0,0,1)}（次序不判）。本驱动建不成外壳与域的管线状态时打
 * SKIP reason=ds_pso，不计入；WARP 上同一情况判失败。 */
static void
d12p_gts_so_ds(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[1] = {
      { 0, "TEXCOORD", 0, 0, 4, 0 },
   };
   static const UINT strides[1] = { 16 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 1, strides, 1, 0 };
   static const unsigned want_filled[1] = { 48 };
   static const float corners[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
   UINT32 got[12];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   HRESULT so_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_so_ds", dev, d12p_gts_find("gts_tess_corner_vs"),
                             d12p_gts_find("gts_tess_tricw_hs"), d12p_gts_find("gts_so_ds_ds"), NULL, NULL,
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "ds_pso", NULL, NULL,
                             &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 48, &so);
   printf(D12P_GTS_TAG " a%u test=gts_so_ds stage=so hr=0x%08lx bytes=48\n", idx, (unsigned long)so_hr);
   if (FAILED(so_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)so_hr);
      d12p_test("gts_so_ds", 0, why);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      int used[3] = { 0, 0, 0 };

      /* 三个域点按集合判：每个顶点的 (u, v, w, 1) 落在三个角之一、三个角各用一次 */
      judged = 12;
      for (unsigned v = 0; v < 3; v++) {
         int hit = -1;

         for (unsigned c = 0; c < 3 && hit < 0; c++)
            if (!used[c] && got[4u * v] == d12p_gts_f32(corners[c][0]) &&
                got[4u * v + 1] == d12p_gts_f32(corners[c][1]) &&
                got[4u * v + 2] == d12p_gts_f32(corners[c][2]) &&
                got[4u * v + 3] == d12p_gts_f32(1.0f)) {
               used[c] = 1;
               hit = (int)c;
            }
         if (hit < 0) {
            if (mismatch == 0)
               snprintf(reason, sizeof(reason), "vertex=%u u=0x%08lx v=0x%08lx w=0x%08lx want_permutation=1",
                        v, (unsigned long)got[4u * v], (unsigned long)got[4u * v + 1],
                        (unsigned long)got[4u * v + 2]);
            mismatch++;
         }
      }
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
   }
   ok = d12p_gts_so_report(idx, "gts_so_ds", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 0, 0,
                           0, reason, why, sizeof(why));
   d12p_test("gts_so_ds", ok, ok ? "" : why);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* ---- 带邻接的拓扑 -----------------------------------------------------------
 * gts_adj：四种带邻接的拓扑各画一个图元，两种情形各画进一张目标。顶点缓冲每个顶点
 * 24 字节：像素坐标（x、y，原点在左上角）与 RGBA 颜色；gts_adj_vs 把像素坐标换成
 * NDC。前 20 个顶点是情形 A（没有几何段），后 20 个是情形 B（带几何段），每种情形
 * 依次是线列表 4 个、线带 4 个、三角形列表 6 个、三角形带 6 个。 */

/* 一个顶点：像素坐标与颜色，与 gts_adj_vs 的 POSITION、COLOR 对应 */
typedef struct D12P_GTS_ADJ_VTX {
   float x, y;
   float r, g, b, a;
} D12P_GTS_ADJ_VTX;

/* 白色与 0.5 灰：情形 A 的邻接顶点用白色（没有几何段时它们不应出现在画面上），
 * 情形 B 的真顶点与邻接顶点里"不该被读到"的通道用 0.5 */
#define D12P_GTS_ADJ_W 1.0f, 1.0f, 1.0f, 1.0f
#define D12P_GTS_ADJ_G 0.5f, 0.5f, 0.5f, 1.0f

static const D12P_GTS_ADJ_VTX d12p_gts_adj_vtx[40] = {
   /* 情形 A：没有几何段，真顶点带颜色，邻接顶点是白色 */
   /* 线列表：线段 (10,18.5)-(24,18.5)，两端的邻接顶点在上方 */
   { 6.0f, 10.0f, D12P_GTS_ADJ_W }, { 10.0f, 18.5f, 1.0f, 0.0f, 0.0f, 1.0f },
   { 24.0f, 18.5f, 1.0f, 0.0f, 0.0f, 1.0f }, { 28.0f, 10.0f, D12P_GTS_ADJ_W },
   /* 线带：线段 (10,40.5)-(24,40.5)，两端的邻接顶点在下方 */
   { 6.0f, 48.0f, D12P_GTS_ADJ_W }, { 10.0f, 40.5f, 0.0f, 0.0f, 1.0f, 1.0f },
   { 24.0f, 40.5f, 0.0f, 0.0f, 1.0f, 1.0f }, { 28.0f, 48.0f, D12P_GTS_ADJ_W },
   /* 三角形列表：真顶点 0、2、4 是 (36,6)、(58,6)、(58,28)，邻接顶点在三条边外侧 */
   { 36.0f, 6.0f, 0.0f, 1.0f, 0.0f, 1.0f }, { 47.0f, 1.0f, D12P_GTS_ADJ_W },
   { 58.0f, 6.0f, 0.0f, 1.0f, 0.0f, 1.0f }, { 62.0f, 17.0f, D12P_GTS_ADJ_W },
   { 58.0f, 28.0f, 0.0f, 1.0f, 0.0f, 1.0f }, { 40.0f, 26.0f, D12P_GTS_ADJ_W },
   /* 三角形带：真顶点 0、2、4 是 (36,36)、(58,36)、(58,58) */
   { 36.0f, 36.0f, 1.0f, 1.0f, 0.0f, 1.0f }, { 47.0f, 31.0f, D12P_GTS_ADJ_W },
   { 58.0f, 36.0f, 1.0f, 1.0f, 0.0f, 1.0f }, { 40.0f, 56.0f, D12P_GTS_ADJ_W },
   { 58.0f, 58.0f, 1.0f, 1.0f, 0.0f, 1.0f }, { 62.0f, 47.0f, D12P_GTS_ADJ_W },

   /* 情形 B：带几何段。真顶点是 0.5 灰；几何段的颜色按通道读邻接顶点（见 hlsl 的
    * gts_adj_line_gs 与 gts_adj_tri_gs），每个邻接顶点只有被读的那一个通道是 0 或 1 */
   /* 线列表：R 取顶点 0 的 1、G 取顶点 3 的 0，期望红色；矩形 x 10～24、y 15～21 */
   { 6.0f, 10.0f, 1.0f, 0.5f, 0.5f, 1.0f }, { 10.0f, 18.0f, D12P_GTS_ADJ_G },
   { 24.0f, 18.0f, D12P_GTS_ADJ_G }, { 28.0f, 10.0f, 0.5f, 0.0f, 0.5f, 1.0f },
   /* 线带：R 取顶点 0 的 1、G 取顶点 3 的 1，期望黄色；矩形 x 10～24、y 37～43 */
   { 6.0f, 48.0f, 1.0f, 0.5f, 0.5f, 1.0f }, { 10.0f, 40.0f, D12P_GTS_ADJ_G },
   { 24.0f, 40.0f, D12P_GTS_ADJ_G }, { 28.0f, 48.0f, 0.5f, 1.0f, 0.5f, 1.0f },
   /* 三角形列表：几何段输入次序是顶点 0～5；R 取顶点 1 的 0、G 取顶点 3 的 1、B 取
    * 顶点 5 的 0，期望绿色 */
   { 36.0f, 6.0f, D12P_GTS_ADJ_G }, { 47.0f, 1.0f, 0.0f, 0.5f, 0.5f, 1.0f },
   { 58.0f, 6.0f, D12P_GTS_ADJ_G }, { 62.0f, 17.0f, 0.5f, 1.0f, 0.5f, 1.0f },
   { 58.0f, 28.0f, D12P_GTS_ADJ_G }, { 40.0f, 26.0f, 0.5f, 0.5f, 0.0f, 1.0f },
   /* 三角形带（一个图元）：几何段输入次序是顶点 0、1、2、5、4、3，R 取顶点 1 的 0、
    * G 取顶点 5 的 1、B 取顶点 3 的 1，期望青色。按列表次序交给几何段时 G 读到顶点 3
    * 的 0.5、B 读到顶点 5 的 0.5 */
   { 36.0f, 36.0f, D12P_GTS_ADJ_G }, { 47.0f, 31.0f, 0.0f, 0.5f, 0.5f, 1.0f },
   { 58.0f, 36.0f, D12P_GTS_ADJ_G }, { 40.0f, 56.0f, 0.5f, 0.5f, 1.0f, 1.0f },
   { 58.0f, 58.0f, D12P_GTS_ADJ_G }, { 62.0f, 47.0f, 0.5f, 1.0f, 0.5f, 1.0f },
};

static const unsigned char d12p_gts_blue_rgba[4] = { 0, 0, 255, 255 };
static const unsigned char d12p_gts_yellow_rgba[4] = { 255, 255, 0, 255 };
static const unsigned char d12p_gts_cyan_rgba[4] = { 0, 255, 255, 255 };

/* 像素中心 (x+0.5, y+0.5) 与三角形 (ax,ay)、(bx,by)、(cx,cy) 的关系：1 = 每条边内侧都
 * 超过 1 个像素，-1 = 某条边外侧超过 1 个像素，0 = 落在边附近（光栅化的取舍不判）。
 * 距离按边函数比较平方，避免开方：e > 0 且 e² > |边|² 即内侧超过 1 个像素。 */
static int
d12p_gts_adj_tri_side(unsigned x, unsigned y, float ax, float ay, float bx, float by, float cx, float cy)
{
   const float px = (float)x + 0.5f, py = (float)y + 0.5f;
   const float vx[3] = { ax, bx, cx }, vy[3] = { ay, by, cy };
   /* 三角形的有向面积：符号决定内侧是边函数的正还是负 */
   const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
   int inside = 1;

   for (unsigned i = 0; i < 3; i++) {
      const float ux = vx[i], uy = vy[i];
      const float wx = vx[(i + 1) % 3], wy = vy[(i + 1) % 3];
      const float ex = wx - ux, ey = wy - uy;
      float e = ex * (py - uy) - ey * (px - ux);

      if (area < 0.0f)
         e = -e;
      if (e < 0.0f && e * e > ex * ex + ey * ey)
         return -1;
      if (!(e > 0.0f && e * e > ex * ex + ey * ey))
         inside = 0;
   }
   return inside;
}

/* 两个三角形区域的判法（两种情形相同）：绿色的三角形列表与情形各自颜色的三角形带。
 * 返回 1 = 已定（rgba 写好），0 = 边附近不判，-1 = 不在两个三角形附近。 */
static int
d12p_gts_adj_want_tris(unsigned x, unsigned y, const unsigned char list_rgba[4],
                       const unsigned char strip_rgba[4], unsigned char rgba[4])
{
   int s = d12p_gts_adj_tri_side(x, y, 36.0f, 6.0f, 58.0f, 6.0f, 58.0f, 28.0f);

   if (s == 1) {
      memcpy(rgba, list_rgba, 4);
      return 1;
   }
   if (s == 0)
      return 0;
   s = d12p_gts_adj_tri_side(x, y, 36.0f, 36.0f, 58.0f, 36.0f, 58.0f, 58.0f);
   if (s == 1) {
      memcpy(rgba, strip_rgba, 4);
      return 1;
   }
   if (s == 0)
      return 0;
   return -1;
}

/* 情形 A（没有几何段）：线是 1 个像素宽、穿过第 18 与第 40 行的像素中心。判线段中段
 * （第 12～21 列）为线的颜色；端点附近与上下相邻两行（x 8～25、行 17～19 与 39～41）
 * 的取舍随线的光栅化规则而定，不判。三角形按三个真顶点判；其余像素都是清除色——
 * 邻接顶点被当作图元的顶点画出时，多出的线段与三角形落在这些像素上。 */
static int
d12p_gts_want_adj_plain(unsigned x, unsigned y, unsigned char rgba[4])
{
   int t;

   if ((y == 18 || y == 40) && x >= 12 && x <= 21) {
      memcpy(rgba, y == 18 ? d12p_gts_red_rgba : d12p_gts_blue_rgba, 4);
      return 1;
   }
   if (x >= 8 && x <= 25 && ((y >= 17 && y <= 19) || (y >= 39 && y <= 41)))
      return 0;
   t = d12p_gts_adj_want_tris(x, y, d12p_gts_green_rgba, d12p_gts_yellow_rgba, rgba);
   if (t >= 0)
      return t;
   memcpy(rgba, d12p_draw_clear_rgba, 4);
   return 1;
}

/* 情形 B（带几何段）：线段扩成的矩形 x 10～24、y 15～21（红）与 y 37～43（黄），边
 * 都在像素边界上，全部判；三角形按三个真顶点判（绿与青），颜色由几何段读邻接顶点得出；
 * 其余是清除色。 */
static int
d12p_gts_want_adj_gs(unsigned x, unsigned y, unsigned char rgba[4])
{
   int t;

   if (x >= 10 && x < 24 && y >= 15 && y < 21) {
      memcpy(rgba, d12p_gts_red_rgba, 4);
      return 1;
   }
   if (x >= 10 && x < 24 && y >= 37 && y < 43) {
      memcpy(rgba, d12p_gts_yellow_rgba, 4);
      return 1;
   }
   t = d12p_gts_adj_want_tris(x, y, d12p_gts_green_rgba, d12p_gts_cyan_rgba, rgba);
   if (t >= 0)
      return t;
   memcpy(rgba, d12p_draw_clear_rgba, 4);
   return 1;
}

/* gts_adj 的一种情形：建线类型的管线状态（经 d12p_gts_item_create）与三角形类型的
 * 管线状态，各画两种带邻接的拓扑，读回比对。line_gs、tri_gs 为空表示没有几何段。
 * 返回 1 = 通过，0 = 失败（why 写原因），-1 = 本驱动上建不成带几何段的管线状态
 * （已打印 SKIP 行）。 */
static int
d12p_gts_adj_case(unsigned idx, ID3D12Device *dev, const char *label, ID3D12Resource *vb, UINT first,
                  const struct d12p_pso_dxil *line_gs, const struct d12p_pso_dxil *tri_gs, D12P_DRAW_WANT want,
                  char *why, size_t whysz)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gts_find("gts_adj_vs");
   const struct d12p_pso_dxil *ps = d12p_gts_find("gts_color_ps");
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12PipelineState *tri_pso = NULL;
   ID3D12GraphicsCommandList *cl;
   D12P_GTS_ITEM it;
   HRESULT tri_hr;
   int ok;

   if (!d12p_gts_item_create(idx, "gts_adj", dev, vs, NULL, NULL, line_gs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE,
                             D3D12_CULL_MODE_NONE, "gs_pso", NULL, &layout, NULL, &it))
      return -2;
   d12p_gfx_default_rasterizer(&rast);
   rast.CullMode = D3D12_CULL_MODE_NONE;
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   tri_hr = d12p_gts_pso_create(dev, it.rs, vs, NULL, NULL, tri_gs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                &rast, &dss, &layout, NULL, &tri_pso);
   if (SUCCEEDED(tri_hr) && tri_pso == NULL)
      tri_hr = E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_adj stage=%s_pso tri_hr=0x%08lx gs=%s,%s removed=0x%08lx\n", idx, label,
          (unsigned long)tri_hr, line_gs != NULL ? line_gs->name : "-", tri_gs != NULL ? tri_gs->name : "-",
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   if (FAILED(tri_hr)) {
      snprintf(why, whysz, "reason=%s case=%s tri_hr=0x%08lx", tri_gs != NULL ? "gs_pso" : "pso", label,
               (unsigned long)tri_hr);
      d12p_gts_item_destroy(&it);
      if (tri_gs != NULL && !g_warp) {
         printf("TEST %-12s SKIP %s%s%s\n", "gts_adj", why, d12p_gts_skip_note != NULL ? " " : "",
                d12p_gts_skip_note != NULL ? d12p_gts_skip_note : "");
         return -1;
      }
      return 0;
   }

   vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_gts_adj_vtx), (UINT)sizeof(D12P_GTS_ADJ_VTX));
   d12p_gts_begin(&it);
   cl = it.pass.list;
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_LINELIST_ADJ);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, first + 0u, 0);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, first + 4u, 0);
   cl->lpVtbl->SetPipelineState(cl, tri_pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, first + 8u, 0);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, first + 14u, 0);

   ok = d12p_gts_finish(idx, "gts_adj", dev, &it, want, why, whysz);
   if (!ok) {
      char tmp[192];

      snprintf(tmp, sizeof(tmp), "case=%s %s", label, why);
      snprintf(why, whysz, "%s", tmp);
   }
   tri_pso->lpVtbl->Release(tri_pso);
   d12p_gts_item_destroy(&it);
   return ok;
}

/* 四种带邻接的拓扑：情形 A 没有几何段（只画真顶点），情形 B 带 lineadj 与 triangleadj
 * 输入的几何段（读邻接顶点取色）。两种情形都通过才判通过；情形 B 在本驱动上建不成
 * 带几何段的管线状态时整项打 SKIP，原因末尾写 case=plain:PASS（情形 A 已经通过，
 * 不被 SKIP 盖掉）。 */
static void
d12p_gts_adj(unsigned idx, ID3D12Device *dev)
{
   ID3D12Resource *vb = NULL;
   HRESULT vb_hr;
   char why[192] = "";
   int a, b;

   vb_hr = d12p_draw_upload(dev, d12p_gts_adj_vtx, sizeof(d12p_gts_adj_vtx), &vb);
   printf(D12P_GTS_TAG " a%u test=gts_adj stage=vb hr=0x%08lx bytes=%u\n", idx, (unsigned long)vb_hr,
          (unsigned)sizeof(d12p_gts_adj_vtx));
   if (FAILED(vb_hr) || vb == NULL) {
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      d12p_test("gts_adj", 0, why);
      return;
   }

   a = d12p_gts_adj_case(idx, dev, "plain", vb, 0u, NULL, NULL, d12p_gts_want_adj_plain, why, sizeof(why));
   if (a == -2) {
      /* d12p_gts_item_create 已判失败并打印 */
      vb->lpVtbl->Release(vb);
      return;
   }
   if (a != 1) {
      d12p_test("gts_adj", 0, why);
      vb->lpVtbl->Release(vb);
      return;
   }
   d12p_gts_skip_note = "case=plain:PASS";
   b = d12p_gts_adj_case(idx, dev, "gs", vb, 20u, d12p_gts_find("gts_adj_line_gs"), d12p_gts_find("gts_adj_tri_gs"),
                         d12p_gts_want_adj_gs, why, sizeof(why));
   d12p_gts_skip_note = NULL;
   vb->lpVtbl->Release(vb);
   if (b == -2 || b == -1)
      return;
   d12p_test("gts_adj", b == 1, b == 1 ? "" : why);
}

/* ---- 未细分的补丁 ----------------------------------------------------------
 * gts_patch_gs 的顶点缓冲：gts_adj 的顶点形（像素坐标与颜色，24 字节）。前两个补丁各
 * 3 个控制点，第 7 个顶点不成补丁。每个控制点只有几何段要读的那一个通道是 0 或 1，
 * 其余通道是 0.5。 */
static const D12P_GTS_ADJ_VTX d12p_gts_patch_vtx[7] = {
   /* 补丁 0：R 取控制点 0 的 0、G 取控制点 1 的 1、B 取控制点 2 的 0 */
   { 36.0f, 6.0f, 0.0f, 0.5f, 0.5f, 1.0f },
   { 58.0f, 6.0f, 0.5f, 1.0f, 0.5f, 1.0f },
   { 58.0f, 28.0f, 0.5f, 0.5f, 0.0f, 1.0f },
   /* 补丁 1：R 取 0、G 取 1、B 取 1 */
   { 36.0f, 36.0f, 0.0f, 0.5f, 0.5f, 1.0f },
   { 58.0f, 36.0f, 0.5f, 1.0f, 0.5f, 1.0f },
   { 58.0f, 58.0f, 0.5f, 0.5f, 1.0f, 1.0f },
   /* 不成补丁的第 7 个控制点 */
   { 20.0f, 20.0f, 1.0f, 1.0f, 1.0f, 1.0f },
};

/* 未细分的 3 控制点补丁送几何段：拓扑类型 PATCH、没有外壳与域段、没有像素段，几何段的
 * 输出经流输出取回（RasterizedStream 为 D3D12_SO_NO_RASTERIZED_STREAM）。运行时对补丁
 * 拓扑配几何段而光栅化打开的管线状态以 E_INVALIDARG 拒绝（WARP 上调试层实测："Rasterization
 * Unit is enabled ... but the input topology type is patch. You need either a Hull Shader and
 * Domain Shader, or a Geometry Shader."，带着几何段也报），因此不画像素。画 7 个顶点：两个
 * 整补丁各出一个三角形（3 个顶点），第 7 个控制点不成补丁。判填充大小 144 与 6 个顶点的
 * 位置 xy 与颜色逐字相同：位置是控制点的位置（像素坐标换 NDC：x / 32 - 1、1 - y / 32），
 * 颜色是 (控制点 0 的 R, 控制点 1 的 G, 控制点 2 的 B, 1)。
 * indirect 为真时同一次绘制改经 DRAW 命令签名的一次 ExecuteIndirect 执行（参数与直接
 * 绘制相同），其余不变。 */
static void
d12p_gts_patch_gs_run(unsigned idx, ID3D12Device *dev, const char *test, const char *gs_name,
                      D3D12_PRIMITIVE_TOPOLOGY_TYPE topo_type, D3D_PRIMITIVE_TOPOLOGY ia_topo, int indirect)
{
   static const D3D12_DRAW_ARGUMENTS draw_args = { 7, 1, 0, 0 };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   static const D3D12_SO_DECLARATION_ENTRY decl[2] = {
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, "COLOR", 0, 0, 4, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 2, strides, 1, D3D12_SO_NO_RASTERIZED_STREAM };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   static const unsigned want_filled[1] = { 144 };
   UINT32 want[36], got[42];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12Resource *vb = NULL, *args = NULL;
   ID3D12CommandSignature *sig = NULL;
   ID3D12GraphicsCommandList *cl;
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   HRESULT vb_hr, so_hr, sig_hr, args_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   /* 期望：补丁 p 的三个输出顶点依次是它的控制点 0、1、2 的位置，颜色同一个 */
   for (unsigned p = 0; p < 2; p++) {
      const D12P_GTS_ADJ_VTX *c = &d12p_gts_patch_vtx[3u * p];
      const float color[4] = { c[0].r, c[1].g, c[2].b, 1.0f };

      for (unsigned v = 0; v < 3; v++) {
         const float pos[2] = { c[v].x / 32.0f - 1.0f, 1.0f - c[v].y / 32.0f };
         UINT32 *w = &want[6u * (3u * p + v)];

         memcpy(&w[0], pos, sizeof(pos));
         memcpy(&w[2], color, sizeof(color));
      }
   }

   vb_hr = d12p_draw_upload(dev, d12p_gts_patch_vtx, sizeof(d12p_gts_patch_vtx), &vb);
   printf(D12P_GTS_TAG " a%u test=%s stage=vb hr=0x%08lx bytes=%u\n", idx, test, (unsigned long)vb_hr,
          (unsigned)sizeof(d12p_gts_patch_vtx));
   if (FAILED(vb_hr) || vb == NULL) {
      snprintf(why, sizeof(why), "reason=vb hr=0x%08lx", (unsigned long)vb_hr);
      d12p_test(test, 0, why);
      return;
   }
   /* 间接绘制的命令签名与参数缓冲。本驱动支持这种绘制：建不成时判失败，不打 SKIP */
   if (indirect) {
      sig_hr = d12p_indir_signature(dev, D3D12_INDIRECT_ARGUMENT_TYPE_DRAW, 16, &sig);
      args_hr = SUCCEEDED(sig_hr) ? d12p_draw_upload(dev, &draw_args, sizeof(draw_args), &args) : E_FAIL;
      printf(D12P_GTS_TAG " a%u test=%s stage=sig hr=0x%08lx args_hr=0x%08lx stride=16 type=DRAW\n", idx, test,
             (unsigned long)sig_hr, (unsigned long)args_hr);
      if (FAILED(sig_hr) || FAILED(args_hr)) {
         snprintf(why, sizeof(why), "reason=indirect_draw sig_hr=0x%08lx args_hr=0x%08lx", (unsigned long)sig_hr,
                  (unsigned long)args_hr);
         d12p_test(test, 0, why);
         goto out_vb;
      }
   }
   /* 本驱动已实现这两种输入：管线状态建不成时判失败，不打 SKIP */
   d12p_gts_required = 1;
   ok = d12p_gts_item_create(idx, test, dev, d12p_gts_find("gts_adj_vs"), NULL, NULL, d12p_gts_find(gs_name),
                             NULL, topo_type, D3D12_CULL_MODE_NONE, "patch_gs_pso", NULL, &layout, &sod, &it);
   d12p_gts_required = 0;
   if (!ok)
      goto out_vb;
   so_hr = d12p_gts_so_create(dev, 168, &so);
   printf(D12P_GTS_TAG " a%u test=%s stage=so hr=0x%08lx bytes=168\n", idx, test, (unsigned long)so_hr);
   if (FAILED(so_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)so_hr);
      d12p_test(test, 0, why);
      goto out_so;
   }

   vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_gts_patch_vtx), (UINT)sizeof(D12P_GTS_ADJ_VTX));
   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->IASetPrimitiveTopology(cl, ia_topo);
   if (indirect)
      cl->lpVtbl->ExecuteIndirect(cl, sig, 1, args, 0, NULL, 0);
   else
      cl->lpVtbl->DrawInstanced(cl, draw_args.VertexCountPerInstance, draw_args.InstanceCount,
                                draw_args.StartVertexLocation, draw_args.StartInstanceLocation);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      judged = 36;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
   }
   /* 不符时把读回的 42 个双字全部打出来（含第 7 个顶点的位置：不该写，应是填充值） */
   if (mismatch != 0)
      d12p_gts_so_dump(idx, test, got, 42);
   ok = d12p_gts_so_report(idx, test, dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 0, 0, 0,
                           reason, why, sizeof(why));
   d12p_test(test, ok, ok ? "" : why);
out_so:
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
out_vb:
   if (args != NULL)
      args->lpVtbl->Release(args);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   vb->lpVtbl->Release(vb);
}

static void
d12p_gts_patch_gs(unsigned idx, ID3D12Device *dev)
{
   d12p_gts_patch_gs_run(idx, dev, "gts_patch_gs", "gts_patch_gs", D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH,
                         D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, 0);
}

/* gts_patch_gs 的间接绘制：同一份管线状态与输入，绘制经一次 ExecuteIndirect 执行，
 * 图元数由驱动在 GPU 上按补丁的控制点数算。 */
static void
d12p_gts_patch_indirect(unsigned idx, ID3D12Device *dev)
{
   d12p_gts_patch_gs_run(idx, dev, "gts_patch_indirect", "gts_patch_gs", D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH,
                         D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, 1);
}

/* 对照：几何段逻辑与 gts_patch_gs 相同、输入为三角形（gts_patch_tri_gs），同一组 7 个
 * 顶点按三角形列表画（两个整三角形，第 7 个顶点不成图元），流输出、判据与期望值都相同。
 * 这一项通过而 gts_patch_gs 不通过时，错误只在补丁输入一侧。 */
static void
d12p_gts_patch_gs_tri(unsigned idx, ID3D12Device *dev)
{
   d12p_gts_patch_gs_run(idx, dev, "gts_patch_gs_tri", "gts_patch_tri_gs", D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                         D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 0);
}

/* 未细分的 3 控制点补丁直送流输出：gts_so_vs 的顶点段与声明，拓扑类型 PATCH，不光栅化。
 * 画 7 个顶点，只写两个整补丁的 6 个顶点。 */
static void
d12p_gts_patch_so(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, D3D12_SO_NO_RASTERIZED_STREAM };
   static const unsigned want_filled[1] = { 144 };
   UINT32 want[36], got[42];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   HRESULT so_hr, close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   if (!d12p_gts_item_create(idx, "gts_patch_so", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL, NULL,
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "patch_so_pso", NULL,
                             NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 168, &so);
   printf(D12P_GTS_TAG " a%u test=gts_patch_so stage=so hr=0x%08lx bytes=168\n", idx, (unsigned long)so_hr);
   if (FAILED(so_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)so_hr);
      d12p_test("gts_patch_so", 0, why);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }
   for (unsigned v = 0; v < 6; v++)
      d12p_gts_so_vertex_words(v, &want[6u * v]);

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 7, 1, 0, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      judged = 36;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
   }
   ok = d12p_gts_so_report(idx, "gts_patch_so", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1, 0, 0,
                           0, reason, why, sizeof(why));
   d12p_test("gts_patch_so", ok, ok ? "" : why);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* 补丁直送流输出、缓冲放不下第二个补丁：与 gts_patch_so 同一份管线状态，缓冲 120 字节
 * （5 个顶点），在一条 SO_STATISTICS_STREAM0 查询里画 7 个顶点（两个整补丁）。规范
 * 11.8.1.2："only complete patches get written out; if there is not enough room to store a
 * complete patch, it is discarded"：判填充大小 72、前 3 个顶点逐字与 gts_so_vs 的公式相同、
 * 其后 2 个顶点的位置仍是填充值（第二个补丁一个控制点都不写），以及查询的数出来与需要的
 * 图元数（WARP 实测按补丁计：数出来 1、需要 2）。 */
static void
d12p_gts_patch_so_full(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, D3D12_SO_NO_RASTERIZED_STREAM };
   static const unsigned want_filled[1] = { 72 };
   static const unsigned long long want_written = 1, want_needed = 2;
   UINT32 want[30], got[30];
   unsigned filled[1] = { 0 };
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList *cl;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   D3D12_QUERY_DATA_SO_STATISTICS stats[1];
   HRESULT so_hr, qheap_hr, qrb_hr, close_hr = E_FAIL, read_hr = E_FAIL, stats_hr = E_FAIL;
   unsigned judged = 0, mismatch = 0;
   char why[192] = "", reason[192] = "";
   int ok;

   memset(stats, 0, sizeof(stats));
   if (!d12p_gts_item_create(idx, "gts_patch_so_full", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL,
                             NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, D3D12_CULL_MODE_NONE, "patch_so_pso",
                             NULL, NULL, &sod, &it))
      return;
   so_hr = d12p_gts_so_create(dev, 120, &so);
   qheap_hr = SUCCEEDED(so_hr) ? d12p_gts_qheap_create(dev, D3D12_QUERY_HEAP_TYPE_SO_STATISTICS, 1, &qheap)
                               : E_FAIL;
   qrb_hr = SUCCEEDED(qheap_hr)
               ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 16, D3D12_RESOURCE_FLAG_NONE, &qrb)
               : E_FAIL;
   printf(D12P_GTS_TAG " a%u test=gts_patch_so_full stage=so hr=0x%08lx bytes=120 qheap_hr=0x%08lx "
          "qbuf_hr=0x%08lx\n",
          idx, (unsigned long)so_hr, (unsigned long)qheap_hr, (unsigned long)qrb_hr);
   if (FAILED(so_hr) || FAILED(qheap_hr) || FAILED(qrb_hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx qheap_hr=0x%08lx qbuf_hr=0x%08lx",
               (unsigned long)so_hr, (unsigned long)qheap_hr, (unsigned long)qrb_hr);
      d12p_test("gts_patch_so_full", 0, why);
      if (qrb != NULL)
         qrb->lpVtbl->Release(qrb);
      if (qheap != NULL)
         qheap->lpVtbl->Release(qheap);
      d12p_gts_so_destroy(&so);
      d12p_gts_item_destroy(&it);
      return;
   }
   /* 前 3 个顶点是第一个补丁的控制点；其后 2 个顶点的 12 个双字保持填充值 */
   for (unsigned v = 0; v < 3; v++)
      d12p_gts_so_vertex_words(v, &want[6u * v]);
   for (unsigned i = 18; i < 30; i++)
      want[i] = D12P_GTS_SO_FILL;

   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->DrawInstanced(cl, 7, 1, 0, 0);
   cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0);
   cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0, 0, 1, qrb, 0);

   d12p_gts_so_copy_out(cl, sop, 1);
   memset(&run, 0, sizeof(run));
   if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
      stats_hr = d12p_gts_so_stats_read(qrb, 1, stats);
      judged = 30;
      mismatch = d12p_gts_so_count(got, want, judged, 0, reason, sizeof(reason));
      if (mismatch == 0 && filled[0] != want_filled[0])
         snprintf(reason, sizeof(reason), "filled=%u want=%u", filled[0], want_filled[0]);
      else if (FAILED(stats_hr) && reason[0] == '\0')
         snprintf(reason, sizeof(reason), "stats_read_hr=0x%08lx", (unsigned long)stats_hr);
      else if (reason[0] == '\0' && (stats[0].NumPrimitivesWritten != want_written ||
                                     stats[0].PrimitivesStorageNeeded != want_needed))
         snprintf(reason, sizeof(reason), "written=%llu needed=%llu want=%llu,%llu",
                  (unsigned long long)stats[0].NumPrimitivesWritten,
                  (unsigned long long)stats[0].PrimitivesStorageNeeded, want_written, want_needed);
      printf(D12P_GTS_TAG " a%u test=gts_patch_so_full stage=query type=so_statistics_stream0 "
             "read_hr=0x%08lx written=%llu needed=%llu want_written=%llu want_needed=%llu\n",
             idx, (unsigned long)stats_hr, (unsigned long long)stats[0].NumPrimitivesWritten,
             (unsigned long long)stats[0].PrimitivesStorageNeeded, want_written, want_needed);
   }
   if (mismatch != 0)
      d12p_gts_so_dump(idx, "gts_patch_so_full", got, judged);
   ok = d12p_gts_so_report(idx, "gts_patch_so_full", dev, close_hr, &run, read_hr, judged, mismatch, filled, 1,
                           0, 0, 0, reason, why, sizeof(why));
   d12p_test("gts_patch_so_full", ok, ok ? "" : why);
   qrb->lpVtbl->Release(qrb);
   qheap->lpVtbl->Release(qheap);
   d12p_gts_so_destroy(&so);
   d12p_gts_item_destroy(&it);
}

/* -gts 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_gts_tests[] = {
   { "gts_gs", d12p_gts_gs, NULL },
   { "gts_vp", d12p_gts_vp, NULL },
   { "gts_vp_vs", d12p_gts_vp_vs, NULL },
   { "gts_clip", d12p_gts_clip, NULL },
   { "gts_adj", d12p_gts_adj, NULL },
   { "gts_tess_quad", d12p_gts_tess_quad, NULL },
   { "gts_tess_points", d12p_gts_tess_points, NULL },
   { "gts_tess_lines", d12p_gts_tess_lines, NULL },
   { "gts_tess_winding", d12p_gts_tess_winding, NULL },
   { "gts_tess_primid", d12p_gts_tess_primid, NULL },
   { "gts_tess_gs", d12p_gts_tess_gs, NULL },
   { "gts_tess_vp", d12p_gts_tess_vp, NULL },
   { "gts_tess_spacing", d12p_gts_tess_spacing, NULL },
   { "gts_tess_cull", d12p_gts_tess_cull, NULL },
   { "gts_tess_cp", d12p_gts_tess_cp, NULL },
   { "gts_tess_stats", d12p_gts_tess_stats, NULL },
   { "gts_tess_fxc", d12p_gts_tess_fxc, NULL },
   { "gts_tess_indirect", d12p_gts_tess_indirect, NULL },
   { "gts_tess_queues", d12p_gts_tess_queues, NULL },
   { "gts_so_vs", d12p_gts_so_vs, NULL },
   { "gts_so_gs", d12p_gts_so_gs, NULL },
   { "gts_so_append", d12p_gts_so_append, NULL },
   { "gts_so_stats", d12p_gts_so_stats, NULL },
   { "gts_so_norast", d12p_gts_so_norast, NULL },
   { "gts_so_ds", d12p_gts_so_ds, NULL },
   { "gts_patch_gs", d12p_gts_patch_gs, NULL },
   { "gts_patch_gs_tri", d12p_gts_patch_gs_tri, NULL },
   { "gts_patch_so", d12p_gts_patch_so, NULL },
   { "gts_patch_so_full", d12p_gts_patch_so_full, NULL },
   { "gts_patch_indirect", d12p_gts_patch_indirect, NULL },
};
static const D12P_GROUP d12p_gts_group = {
   d12p_gts_tests, (unsigned)(sizeof(d12p_gts_tests) / sizeof(d12p_gts_tests[0])), NULL,
};

#endif
