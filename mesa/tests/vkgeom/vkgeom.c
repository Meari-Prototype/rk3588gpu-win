/*
 * gpu-win/mesa/tests/vkgeom/vkgeom.c：零依赖的离屏 Vulkan 几何、流输出与统计验证。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VK-CMD-GFX
 *
 * 用途：先在电脑的 GPU 上把 PanVK 几何着色器、变换反馈与管线统计要满足的判据运行通，判据本身的错误不上板。
 * 画布固定 64×64，离屏渲染到 R8G8B8A8_UNORM，读回后逐像素比对（通道容差 ±1，图元边缘 1 像素不判）。
 * 画面不出现在屏幕上（P0 的不闪烁规则不涉及）。
 *
 * 组（-gs、-xfb、-stats、-raster、-sidefx、-tess、-mesh、-mesh2 各选一组；不给选择开关时运行除 tess-mq、
 * mesh 与 mesh2 以外的全部组。tess-mq 自建设备、运行多轮，只在显式给出 -tess-mq 时运行；mesh 只在打开了
 * 网格着色的驱动上有意义、mesh2 另要任务段，两者都只在显式给出时运行）：
 *   gs-static          静态形状：每个输入三角形输出 1 个三角形（3 个顶点）、1 个矩形（4 个）、1 条线（2 个）
 *   gs-dynamic         动态形状：4 个图元按图元号输出 1、2、3、4 个顶点（1 与 2 个构不成图元）
 *   gs-instanced       2 个实例，输出按实例号沿 x 错开 16 像素
 *   gs-indexed-restart 带索引与图元重启：UINT16 三角形条带带重启、UINT32 三角形列表
 *   gs-adjacency       四种邻接拓扑：线列表、线条带、三角形列表、三角形条带各 1 个图元
 *   gs-indirect        vkCmdDrawIndirect 与 vkCmdDrawIndexedIndirect 各 1 个图元
 *   gs-indirect-inst   间接绘制的起始实例：非索引命令 firstInstance=1、带索引命令 firstInstance=2，
 *                      顶点段把 gl_InstanceIndex 加进位置，两个中位三角形分别右移 16 与 32 像素
 *   gs-indirect-count  vkCmdDrawIndexedIndirectCount（要 VK_KHR_draw_indirect_count），计数值 1，第二个绘制跳过
 *   gs-layer           几何着色器写 gl_Layer，4 层帧缓冲，每层只有本层的图元
 *   gs-points          几何着色器写 gl_PointSize = 8
 *   gs-inst-attr       1 个顶点的点列表、2 个实例，位置与颜色取自逐实例属性（INPUT_RATE_INSTANCE），几何段把点扩成方块
 *   gs-inst-points     同上的点列表与几何段，位置取自逐顶点属性、按 gl_InstanceIndex 右移 16 像素（对照项）
 *   gs-inst-diag       同 gs-inst-attr 的取法，依次画 1、2、4 个实例；几何段把 gl_InstanceIndex 与取到的属性原值写进
 *                      存储缓冲，逐实例打印并给结论（OK、INSTANCE-ID、ATTRIBUTE、MISSING-PRIMITIVE、RASTER、
 *                      UNKNOWN，见 run_inst_diag_pass 前的说明）。要 vertexPipelineStoresAndAtomics，缺时 skip
 *   gs-polymode-line   应用几何段 + 多边形模式 LINE + 背面剔除（正面 CCW）。几何段不读输入，输出左半幅一个正面
 *                      矩形（两个三角形的条带）与右半幅一个背面三角形。两笔：顶点段直接接几何段；三角形域级别 1
 *                      的一个补丁细分后接同一个几何段（缺 tessellationShader 时只跳这一笔）。判矩形四边与对角线上
 *                      有颜色、离边 2 像素以上的内部是清屏色，右半幅（被剔除的背面三角形）整片是清屏色。
 *                      要 fillModeNonSolid，缺时 skip
 *   gs-polymode-point  同上的两笔与几何段，多边形模式 POINT（点大小 1）：矩形 4 个顶点处有颜色，顶点 1 像素邻域
 *                      以外整幅是清屏色（背面三角形的 3 个顶点处也是）。要 fillModeNonSolid，缺时 skip
 *   gs-polymode-cw     同 gs-polymode-line 的几何段与判据（顶点段直接接一笔），剔除改为 FRONT、正面改为 CW：
 *                      矩形在屏幕上逆时针、是背面，不剔除；三角形顺时针、是正面，剔除。要 fillModeNonSolid
 *   gs-polymode-inv    几何段实例化（invocations = 2）：0 号调用输出 gs-polymode-line 的矩形、1 号调用输出
 *                      背面三角形，LINE 与 POINT 各一笔（顶点段直接接），判据同 gs-polymode-line 与 -point。
 *                      要 fillModeNonSolid
 *   gs-polymode-switch 同一个命令缓冲、同一个渲染通道里依次绑多边形模式 LINE、FILL、POINT 三条管线（同一个
 *                      几何段，不剔除），各画一个 14×40 像素的矩形，从左到右排开：第一个只有边、第二个填满、
 *                      第三个只有 4 个顶点。看驱动在同一个命令缓冲里按每笔的多边形模式换绑几何段。
 *                      要 fillModeNonSolid
 *   gs-polymode-flat   没有几何段、多边形模式 LINE、不剔除：一个三角形三个顶点的平直颜色分别是绿、蓝、红，
 *                      provoking 顶点取第一个时三条边整条是绿、取最后一个时整条是红（规范：平直输出取原图元
 *                      provoking 顶点的值），边上不能出现另两种颜色。要 fillModeNonSolid 与
 *                      VK_EXT_provoking_vertex 的 provokingVertexLast
 *   gs-polymode-adj    没有几何段、多边形模式 LINE、不剔除：三角形列表邻接与三角形条带邻接各 1 个图元，只画
 *                      第 1、3、5 个顶点组成的三角形的三条边，邻接顶点连出的边一个像素都不能有。
 *                      要 fillModeNonSolid
 *   gs-polymode-xfb    应用几何段带流输出、多边形模式 LINE、不剔除：几何段输出一条 4 个顶点的三角形带（矩形），
 *                      流输出捕获 2 个三角形、6 个顶点（按三角形带的分解次序），查询报写入 2 个图元；画出的是
 *                      矩形的四条边与对角线，内部是清屏色。要 fillModeNonSolid 与 VK_EXT_transform_feedback
 *   gs-polymode-vsxfb  没有几何段、顶点段带流输出（捕获 gl_Position 与颜色）、多边形模式 LINE、背面剔除：一个正面
 *                      红三角形、一个背面绿三角形。流输出捕获 2 个三角形 6 个顶点（被剔除的也捕获，位置是顶点段
 *                      写的原值），查询报写入 2 个图元；画出的是红三角形的三条边，内部是清屏色，没有绿色像素。
 *                      要 fillModeNonSolid 与 VK_EXT_transform_feedback
 *   gs-polymode-vsxfb-point  同 gs-polymode-vsxfb 的顶点段、两个三角形与背面剔除，多边形模式改为 POINT（点大小
 *                      1）。流输出同样捕获 2 个三角形 6 个顶点（被剔除的也捕获），查询报写入 2、需要 2；画出的是
 *                      红三角形 3 个顶点处的点，这 3 个点 1 像素邻域以外整幅是清屏色（被剔除的绿三角形的 3 个
 *                      顶点处没有点）。要 fillModeNonSolid 与 VK_EXT_transform_feedback
 *   gs-polymode-smoothlines  能力检查，不绘制：VkPhysicalDeviceLineRasterizationFeaturesKHR.smoothLines 应为
 *                      VK_FALSE（Mali 的光栅化没有按覆盖率给线加 alpha 的硬件路径，PanVK 也没有在片元段里模拟，
 *                      见 docs/vulkan/raster/fill-mode/design.md 的"平滑线"一节）；报 VK_TRUE 判失败并写出取值。
 *                      只在 driverID 为 VK_DRIVER_ID_MESA_PANVK 时判定，别的驱动报 VK_TRUE 是合规的，记 SKIP；
 *                      不按设备名认驱动。要 VK_KHR_line_rasterization 或 VK_EXT_line_rasterization，两者都没有时
 *                      SKIP。不要 geometryShader，设备缺几何着色器时正常判定
 *   xfb-fixed          没有几何着色器、不绑计数缓冲：写入的图元数只受缓冲大小限制
 *   xfb-variable       没有几何着色器、绑计数缓冲：计数缓冲给出可写的图元数
 *   xfb-continue       计数缓冲续写：起始计数不为 0，第二次绘制接在已写的数据后面
 *   xfb-overflow       溢出截断：缓冲只放得下 2 个图元、计数缓冲要 3 个，查询报写入 2、需要 3
 *   xfb-multibuf       位置与颜色分别写进两个缓冲，两个计数缓冲各自推进
 *   xfb-streams2       有几何着色器、两条流：0 号流写位置，1 号流写颜色
 *   xfb-streams4       有几何着色器、4 条流：流号 0～3 各写一个缓冲，逐个流查图元数
 *   xfb-bytecount      vkCmdDrawIndirectByteCountEXT：顶点数由计数缓冲的字节数与步长算出
 *   xfb-provoke        平直 varying 在 FIRST_VERTEX 与 LAST_VERTEX 两种取法下的颜色
 *   xfb-vs-nopos       只有顶点着色器、不写 gl_Position、没有片元段：点列表 1 个顶点，只写带 xfb_offset 的输出块；
 *                      缓冲预先填 0xCD，读回分"写了期望值、写了 0、没写"三种
 *   xfb-big            没有几何着色器、一次绘制 102000 个顶点（超过派发网格一维的 65535）：逐顶点核对全部被捕获，
 *                      不符时打印第一个不符的顶点号；管线开 rasterizerDiscardEnable，不光栅化，不画出像素
 *   stats-ia           输入装配顶点与图元（按精确值判）
 *   stats-heavy-first  同一渲染通道：先画 100000 个实例（只有最后一个实例落进画布左上，红色），再在管线统计查询下
 *                      画一个绿色三角形；两个三角形都要完整，查询报顶点 3、图元 1
 *   stats-index        UINT16 带重启与 UINT32 的输入装配计数（按精确值判）
 *   stats-index-u8     UINT8 索引的输入装配计数（要 VK_EXT_index_type_uint8）
 *   stats-gs           有几何着色器的几何调用、几何图元与裁剪计数
 *   stats-fs           顶点调用与片元调用（按规范允许的范围判）
 *   stats-cs           计算调用（按精确值判）
 *   stats-bits         9 个统计位逐位单独打开一次，再全部打开一次
 *   raster-vport-vs<1|2|4|16>  1、2、4、16 个视口各配一个不同的裁剪框，顶点段按实例号写视口号
 *   raster-vport-gs<1|2|4|16>  同上，几何段按图元号写视口号
 *   raster-vport-oor  只设 1 个视口，顶点段写视口号 15 与 16（越界）：PanVK 按 0 号视口画或丢弃；
 *                     别的实现按规范由实现决定，只判像素颜色是本用例的图元色或清屏色，并打印落到的矩形
 *   raster-vport-tes1 细分管线、1 个视口、没有几何段，域段按补丁号写视口号 0：读回 0 号视口 ∩ 0 号裁剪框
 *   raster-vport-depthclamp 两个视口的深度范围不同（[0, 0.5] 与 [0.5, 1]）、顶点段把 z 取 1.5：夹取打开时
 *                     左半按 0 号视口夹到 0.5 画上、右半夹到 1.0 过不了深度测试保持清屏色；关掉夹取时整幅清屏色
 *   raster-layer       顶点段写层号，4 层帧缓冲，直接绘制 4 个实例
 *   raster-layer-indirect 同上，用 vkCmdDrawIndirect 画
 *   raster-layer-viewindex 非多视图渲染、4 层帧缓冲，几何段写层号 2，片元段把 gl_ViewIndex 写进蓝色：第 2 层蓝色为 0
 *   raster-clip8       8 个裁剪距离：0 号取 NDC 的 x，读回左半幅清屏、右半幅着色
 *   raster-cull8       8 个剔除距离：三个顶点都在负侧的图元整块剔除，正侧的正常画
 *   raster-fill-line   多边形模式 LINE：四种剔除模式各画一次，两种正面方向各一份
 *   raster-fill-point  多边形模式 POINT：同上，点大小 1
 *   raster-fill-*-both 多边形模式 LINE 与 POINT，剔除模式 FRONT_AND_BACK：整幅清屏色
 *   raster-sloc-<2|4|8|16> 多重采样加自定义采样位置表，画一条跨像素的斜边，按表算覆盖再比颜色
 *   sidefx-vs-atomic   顶点段原子计数，非索引绘制：计数等于顶点数 × 实例数（按精确值判）
 *   sidefx-vs-indexed  顶点段原子计数，带索引与 3 个实例：计数不少于不同索引的个数、不多于索引数 × 实例数
 *   sidefx-vs-store    顶点段按顶点号写存储缓冲，2 个实例：每个槽只有一个取值，槽外的槽没被动过
 *   sidefx-gs-store    几何段按调用号（gl_PrimitiveIDIn）写存储缓冲，1 个实例：每个图元号只有一个取值。
 *                      几何段的顶点段是 geom_vs，按实例号沿 x 错开 16 像素，多实例会互相盖住四个象限的画面
 *   sidefx-gs-atomic   几何段原子计数：调用数不少于输入图元数（实现可以多运行调用，按"不少于"判）
 *   tess-domain-tri    三角形域：级别 4 的补丁画满补丁三角形
 *   tess-domain-quad   四边形域：级别 4 的补丁画满补丁方块
 *   tess-domain-isoline 等值线域：级别 4 给出 4 条横线，行距相等、都在补丁内
 *   tess-point-equal   等距间隔 + 点模式：级别 5.4 与 6.4 各画一次，每边 6、7 段（7、8 列点）
 *   tess-point-frac-even 分数偶数间隔 + 点模式：每边 6、8 段（7、9 列点）
 *   tess-point-frac-odd  分数奇数间隔 + 点模式：每边 7、7 段（8、8 列点）
 *   tess-level-0       细分级别 0：不出图元，整幅清屏
 *   tess-level-half    细分级别 0.5：钳到 1 段，画满补丁
 *   tess-level-1       细分级别 1：画满补丁
 *   tess-level-64      细分级别 64：画满补丁
 *   tess-level-clamp   级别上限 +1 与上限的 TES 调用数相同（多出的级别被钳掉）
 *   tess-level-nan     NaN 级别：接受"不出图元"或"与级别 1 相同"两种结果，打印实际是哪种
 *   tess-tcs-patch     每补丁输出：三个补丁各自的级别与颜色由外壳着色器从自己的控制点算出
 *   tess-winding-lower-left 域原点 UPPER_LEFT 与 LOWER_LEFT 各画一次，开背面剔除：两次里正好一次可见，
 *                      说明域原点改了细分三角形的绕向
 *   tess-winding-declared 同一补丁、同一帧里域着色器声明 ccw 与 cw 各画一次，开背面剔除：一次画满、
 *                      一次全剔除，说明绕向按声明的次序输出
 *   tess-patch-size-1  补丁 1 个控制点：patchControlPoints、绘制顶点数与外壳着色器都是 1
 *   tess-patch-size-32 补丁 32 个控制点：同上，都是 32（要 maxTessellationPatchSize 不小于 32）
 *   tess-gs            细分接几何着色器：三角形域级别 1 的一个三角形、等值线域级别 4 的 16 条线段，
 *                      几何段各在中点画一个方块（输入图元分别按三角形与线段声明）
 *   tess-xfb           细分加流输出：等值线域级别 4 写 16 个图元、32 个顶点，核对抓到的位置
 *   tess-indirect      vkCmdDrawIndirect 从缓冲取补丁数与首顶点，画第二个补丁
 *   tess-indirect-overflow 间接细分先画一笔 4194304 个实例（顶点输出超过 PanVK 的 64 MiB 临时堆，被丢弃），
 *                      再画一笔正常的补丁：第二笔逐像素正确；第一笔整块画出或整块不画，打印是哪一种
 *   tess-indirect-line 多边形模式 LINE 的三角形域补丁，同一条管线先直接画、再用 vkCmdDrawIndirect 画：
 *                      两次都不能是空画面，读回逐像素相同（间接细分同样接多边形模式几何着色器画线框）
 *   tess-indirect-gs   间接细分接几何着色器：vkCmdDrawIndirect 画三个三角形域级别 1 的补丁（补丁数 3、
 *                      实例 1），几何段在每个补丁的重心画一个 6×6 方块，方块位置与颜色按补丁判
 *   tess-clip-tes-only 顶点着色器不写裁剪距离、只有域着色器写 gl_ClipDistance[0] = NDC x：
 *                      四边形补丁 x < 0 的左半幅被裁掉，右半幅画满
 *   tess-stats         TCS 补丁数与 TES 调用数两项，按精确值判
 *   tess-instances-big 一次绘制 524288 个实例、每实例一个补丁：八分之一的补丁级别 1、其余级别 0，
 *                      画出的 65536 个小方块按实例号排成 256×256 格，铺满整幅
 *   tess-mq            两路并发细分：两条线程各用一条 GPU 队列，每轮同时提交一次三角形域细分绘制（级别取
 *                      min(64, maxTessellationGenerationLevel)，8 个实例），0 号路左半幅红色、1 号路右半幅绿色，
 *                      每路的 8 个实例排成 2 列 4 行、各占一个 16×16 像素的格子，互不重叠，
 *                      每轮读回逐像素比对。图形队列族 queueCount ≥ 2 时用一个设备的两条队列，否则在同一物理设备上
 *                      建两个设备、各一条队列；运行时打印走的是哪条路径。轮数缺省 200，用 -mq-rounds 改
 *   mesh-tri           网格段 1 组输出 4 个顶点、2 个三角，组成 x[8,24) y[8,24) 的方块，每顶点颜色 (40,200,70)
 *   mesh-grid          DispatchMesh(4,2,3)：组 (x,y,z) 画第 x + 4y + 8z 个 8×8 格，颜色 (40+50x, 40+100y, 40+70z)；
 *                      gl_NumWorkGroups 不是 (4,2,3) 时整格画红色
 *   mesh-perprim       1 组，两个三角共用对角线，每图元颜色（图元 0 (200,40,40)、图元 1 (40,40,200)）
 *   mesh-cull          1 组 4 个方块（8 个三角），图元 2、3 与 6、7 的 gl_CullPrimitiveEXT 为 true：
 *                      第 1、3 个方块有颜色，第 2、4 个是清屏色
 *   mesh-count         先画一次 mesh-grid 填满输出槽，清屏后再画 SetMeshOutputsEXT(12, 6) 的三个方块（声明上限
 *                      16 个图元）：只有这三个方块有颜色，槽里余下位置的旧数据不许画出来
 *   mesh-zero          DispatchMesh(8,1,1)，奇数号组 SetMeshOutputsEXT(0, 0) 且不写输出：
 *                      第 0、2、4、6 格有颜色，其余是清屏色
 *   mesh-lines         1 组，OutputLinesEXT，4 条水平线在 y = 10.5、20.5、30.5、40.5，颜色 (200,200,40)
 *   mesh-points        1 组，OutputPoints，8 个点、gl_PointSize = 4，中心在像素边界上，每个点覆盖 4×4 的方块
 *   mesh-layer         1 组，4 层帧缓冲，每图元写 gl_Layer = 图元号 / 2：每层整幅是该层的颜色
 *   mesh-viewport      1 组，4 个视口各占画布一角，每图元写 gl_ViewportIndex = 图元号 / 2：四角各一种颜色
 *   mesh-primid        1 组，8 个方块 16 个图元，每图元写 gl_PrimitiveID = 100 + 图元号；片元段把图元号换成
 *                      红色分量：第 n 个方块的两个三角分别是 (2n) × 12 + 40 与 (2n+1) × 12 + 40
 *   mesh-clip          1 组，全画布方块，0 号裁剪距离取 NDC 的 x：左半幅是清屏色、右半幅有颜色
 *   mesh-wg128         工作组 128 个调用：每个调用把自己的坐标写进共享数组，barrier() 之后读相邻调用
 *                      （i ^ 1）的坐标作为自己的顶点位置，128 个顶点组成 32 个 8×8 的方格
 *   mesh-ssbo          1 组：顶点位置从存储缓冲读（4 个方块的 16 个顶点），颜色取推送常量 (60,180,220)
 *   mesh-batch         4096 组，每组 4 个顶点 2 个三角盖住像素 (g % 64, g / 64)，颜色按组号算；
 *                      -v 下打印这一项从开始录制到读回的毫秒数
 *   mesh-order         3 组都画 x[8,56) y[8,56) 的方块（颜色依次红、绿、蓝），2 号组另画中心方块（黄）：
 *                      关闭混合与深度时按组号与图元号的次序后画的盖住先画的
 *   task-one           任务段 1 个调用把颜色 (40,200,70) 写进 payload 并派生 (1,1,1)：网格段按 payload 的
 *                      颜色画 x[8,24) y[8,24) 的方块
 *   task-grid          DrawMeshTasks(2,2,1)：任务 (tx,ty) 的线性号 t = tx + 2ty 交给网格段，网格组 x 画第
 *                      2t + x 格，颜色 (40+50t, 40+100x, 70)；gl_NumWorkGroups 不是 (2,1,1) 时画红色
 *   task-zero          DrawMeshTasks(8,1,1)：奇数号任务按 (0,1,1) 派生、偶数号任务派生 1 组画第 t 格：
 *                      第 0、2、4、6 格有颜色，其余是清屏色
 *   task-3d            1 个任务派生 (3,2,2)：网格组画第 x + 3y + 6z 格，颜色 (40+60x, 40+80y, 40+120z)；
 *                      gl_NumWorkGroups 不是 (3,2,2) 时画红色
 *   task-payload       任务工作组 128 个调用写满 16384 字节的 payload（第 i 个字是 7i + 1），网格段 128 个
 *                      调用逐字核对：全对画绿色 (40,200,70)、否则红色（要 maxTaskPayloadSize 不小于 16384）
 *   task-atomic        任务工作组 32 个调用都对 payload 的同一个字做原子加，网格段按该字是否等于 32 判定：
 *                      对时画绿色、否则红色
 *   task-order         DrawMeshTasks(3,1,1)：3 个任务派生的组都画 x[8,56) y[8,56)，颜色依次红、绿、蓝：
 *                      关闭混合与深度时低号任务的组先光栅化，方块是蓝色 (40,40,200)
 *   task-many          DrawMeshTasks(4096,1,1)：任务 g 盖住像素 (g % 64, g / 64)，颜色按任务号算
 *   ind-one            vkCmdDrawMeshTasksIndirectEXT 一条记录 (4,2,3)，网格段用 mesh-grid 的：读回与 mesh-grid 相同
 *   ind-multi          vkCmdDrawMeshTasksIndirectEXT 三条记录、步长 32，各 (1,1,1)，网格段按 gl_DrawID 画第
 *                      DrawID 格：第 0、1、2 格有颜色，其余是清屏色
 *   ind-zero           两条记录，第一条 (0,1,1)、第二条 (1,1,1)：只有第 1 格有颜色
 *   ind-count          vkCmdDrawMeshTasksIndirectCountEXT：计数 2 与 maxDrawCount 4 画 2 格、计数 5 与 3 画
 *                      3 格、计数 0 不画，三次之间清屏并各自读回
 *   ind-task           带任务段的间接绘制，参数 (2,2,1)，任务段与网格段用 task-grid 的
 *   ind-many           带任务段的间接绘制，参数 (4096,1,1)，用 task-many 的两段
 *   query              管线统计的任务与网格调用数两位加 VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT：
 *                      task-grid 一次读 128、32、16，mesh-grid 一次读 0、96、48
 *   multiview          视图掩码 0b11、两层图像，带任务段，网格段按 gl_ViewIndex 画方块：第 0 层红、第 1 层蓝
 *   cond               条件渲染下四次间接绘制：条件值为 1 画第 0 格、为 0 画第 1 格，带反转标志时为 1 不画第
 *                      2 格、为 0 画第 3 格
 * mesh 组要 VK_EXT_mesh_shader 与 meshShader 特性，缺时 16 项都 SKIP 并写原因；各项另按输出顶点数、
 * 图元数、工作组调用数上限判，写层号、视口号、裁剪距离与多视口的项另按对应的特性与上限判，不足时单项
 * SKIP 并写字段与取值。
 * mesh2 组另要 taskShader 特性，缺时 17 项都 SKIP 并写原因；各项另按任务工作组调用数与 payload 上限、
 * 任务派发网格的计数上限、网格输出与共享内存的上限判，不足时单项 SKIP 并写字段与取值。只在后 9 项用到
 * 的能力按项判：multiDrawIndirect、drawIndirectCount、pipelineStatisticsQuery 与 meshShaderQueries、
 * multiview 与 multiviewMeshShader、VK_EXT_conditional_rendering 的 conditionalRendering。
 * 设备不支持 geometryShader 时 gs 组除 gs-polymode-smoothlines 以外记 skip；画图的 gs-polymode-* 十项另要 fillModeNonSolid（-flat 另要
 * VK_EXT_provoking_vertex，-xfb、-vsxfb 与 -vsxfb-point 另要 VK_EXT_transform_feedback）；没有 VK_EXT_transform_feedback 时 xfb 组记 skip；
 * 没有 pipelineStatisticsQuery 时 stats 组记 skip；缺个别能力时只跳过相关项。原因写在 SKIP 行里。
 * raster 组的各项按能力单独 skip：multiViewport 与 maxViewports、shaderOutputViewportIndex、
 * shaderOutputLayer 与 maxFramebufferLayers、shaderClipDistance、shaderCullDistance、fillModeNonSolid、
 * VK_EXT_sample_locations 与它的采样数、位数、坐标范围。SKIP 行写出字段名与取值。
 * sidefx 组要 vertexPipelineStoresAndAtomics（顶点段的存储写与原子），两项几何段用例另要 geometryShader：
 * 缺哪项就跳过，SKIP 行写出字段名与取值。
 * tess 组要 tessellationShader；点模式那三项与 tess-indirect-line 另要 fillModeNonSolid，接几何段那两项
 * 另要 geometryShader，加流输出那一项另要 VK_EXT_transform_feedback，级别钳位与统计两项另要
 * pipelineStatisticsQuery，tess-clip-tes-only 另要 shaderClipDistance。
 * 级别 64 那一项另要 maxTessellationGenerationLevel 不小于 64，补丁 32 那一项另要 maxTessellationPatchSize
 * 不小于 32。缺哪项就跳过，SKIP 行写出字段名与取值；缺限制值时着色器模块照建，只不建相关管线。
 * 用法：vkgeom [-d <设备序号>] [-t <超时 ms>] [-gs] [-xfb] [-stats] [-raster] [-sidefx] [-tess]
 *             [-tess-mq] [-mq-rounds <轮数>] [-mesh] [-mesh2] [-v] [-q] [-o <目录>] [--validate]
 *   -d 选设备（缺省取第一个支持 geometryShader 的设备）；-t fence 超时，缺省 10000 ms；
 *   -q 不启用 VK_EXT_debug_utils；-v 再收 INFO 级消息，并在比对不通过时打整幅判定图；
 *   -o 把每次比对过的读回图存成 <目录>\<组名>.bmp（人工查看用）；
 *   --validate 启用 VK_LAYER_KHRONOS_validation，按 severity 计数，末了打 VALIDATION 汇总行。
 *   -mq-rounds tess-mq 每路的轮数（≥ 1），缺省 200。tess-mq 要 tessellationShader，缺时记 skip；它不存 -o 的 BMP。
 * 退出码：0 = 全过（skip 不算失败）；1 = 有组判不通过；2 = vulkan-1.dll 加载失败；3 = vkCreateInstance 失败
 *         或 --validate 缺层；4 = 某步 Vulkan 调用失败；5 = fence 超时；6 = 没有合适的设备或格式；
 *         7 = --validate 下层报过 error；64 = 用法错误；0xC00000xx = 崩溃（先打 CRASH 段，退出码是异常码）。
 * 最后一行：RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"。
 *
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL）。
 * 着色器：同目录的 .vert、.frag、.geom、.comp 文件用 Vulkan SDK 的 glslc 编成 .spv，再用 tests/tools/spv2h.py
 *        生成 *_spv.h（命令见各着色器文件头）。
 *
 * 判据的取法（几何段算出的形状与程序算的期望用同一套算式，顶点按像素坐标给）：
 *   - 位置取像素中心（i+0.5）或像素边界（整数），避免 0.5 像素的取整歧义。
 *   - 矩形与点按"内缩 1 像素的方块"逐像素判；三角形按"到三条边都 ≥1 像素"判。
 *   - 1 像素宽的线只判"该行有颜色、上下两行是清屏色"：线的覆盖规则属光栅化，各实现可能在相邻像素取点。
 *   - 所有形状以外的像素必须是清屏色；靠近形状边界 1 像素内的像素不判。
 *   - 流输出组比对着色器写进缓冲的浮点数：位置与颜色都是顶点属性原样搬过去的，容差 1e-6。
 *   - 统计组按规范判：输入装配两项按精确值，其余按规范允许的范围，范围写在各组的注释里。
 *   - 光栅化组：视口、层号、裁剪与剔除按像素边界取点，边界 1 像素不判；线框与点按"边上有颜色、
 *     内部是清屏色"判；采样位置按表里的采样点算每个像素的覆盖数，再与解析后的颜色比（容差 ±2）。
 *   - 有副作用的顶点着色器组：原子计数按规范允许的范围判（非索引绘制是精确值），存储缓冲按"每个槽只能是
 *     着色器算出的那个值"判，没被写过的槽必须是程序填的哨兵值。
 *   - 细分组：域与覆盖同上面的形状判法；点模式按"有颜色的列数与行数"判每边的段数（段数 = 级别向上取到
 *     最近的整数、偶数或奇数，列数 = 段数 + 1），顶点取在像素中心上；级别钳位与统计两项按查询的精确值判；
 *     NaN 级别按"不出图元"或"与级别 1 相同"两种都接受；等值线的行距取法由实现定，只判行数、行距相等、
 *     都在补丁内，不判具体行号；绕向用例判"两种域原点里正好一次可见"，可见的那次画满补丁；
 *     补丁控制点数用例用不看控制点的域着色器，1 与 32 两个补丁画同一个方块。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>

#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "geom_vs_spv.h"
#include "geom_fs_spv.h"
#include "gs_tri3_spv.h"
#include "gs_quad4_spv.h"
#include "gs_line2_spv.h"
#include "gs_dynamic_spv.h"
#include "gs_points_spv.h"
#include "gs_layer_spv.h"
#include "gs_adj_line_spv.h"
#include "gs_adj_tri_spv.h"
#include "xfb_vs_spv.h"
#include "xfb_vs_stride_spv.h"
#include "xfb_vs2_spv.h"
#include "xfb_vs_nopos_spv.h"
#include "xfb_vs_polymode_spv.h"
#include "xfb_gs_spv.h"
#include "xfb_gs4_spv.h"
#include "stats_cs_spv.h"
#include "provoke_spv.h"
#include "provoke_fs_spv.h"
#include "rast_vp_vs_spv.h"
#include "rast_vp_depth_spv.h"
#include "rast_vp_gs_spv.h"
#include "rast_vp_oor_spv.h"
#include "rast_vp_tes_spv.h"
#include "rast_layer_spv.h"
#include "rast_layer_vi_spv.h"
#include "rast_vi_fs_spv.h"
#include "rast_clip_spv.h"
#include "rast_cull_spv.h"
#include "rast_fill_spv.h"
#include "sidefx_vs_spv.h"
#include "sidefx_gs_spv.h"
#include "inst_vs_spv.h"
#include "gs_inst_pt_spv.h"
#include "inst_diag_vs_spv.h"
#include "inst_diag_gs_spv.h"
#include "tess_vs_spv.h"
#include "tess_mq_vs_spv.h"
#include "tess_tesc_spv.h"
#include "tess_tesc4_spv.h"
#include "tess_tesc1_spv.h"
#include "tess_tesc32_spv.h"
#include "tess_tesc_patch_spv.h"
#include "tess_tri_spv.h"
#include "tess_quad_spv.h"
#include "tess_quad_even_spv.h"
#include "tess_quad_odd_spv.h"
#include "tess_quad_cw_spv.h"
#include "tess_quad_clip_spv.h"
#include "tess_iso_spv.h"
#include "tess_iso_xfb_spv.h"
#include "tess_patch_spv.h"
#include "tess_fixed_spv.h"
#include "tess_big_vs_spv.h"
#include "tess_big_tesc_spv.h"
#include "tess_gs_spv.h"
#include "tess_gs_lines_spv.h"
#include "tess_primid_spv.h"
#include "tess_primid_fs_spv.h"
#include "tess_primid_gs_spv.h"
#include "gs_polymode_spv.h"
#include "gs_polymode_inv_spv.h"
#include "gs_polymode_ofs_spv.h"
#include "gs_polymode_xfb_spv.h"

#define VKGEOM_VERSION "1.17 (gpu-win, 2026-11-29)"
#define CANVAS 64u          /* 画布边长（像素），着色器里按 64 算像素大小 */
#define MAX_VTX 64u         /* 顶点暂存上限 */
#define MAX_SHAPE 8u        /* 每组的期望形状上限 */
#define LAYERS 4u           /* gs-layer 的层数 */
#define RAST_VP_COUNTS 4u   /* 多视口用例的档数：视口个数 1、2、4、16 */
#define RAST_VP_MAX 16u     /* 多视口用例的最大视口个数：视口与裁剪框数组按它开 */
#define MS_COUNTS 4u        /* 采样位置用例的档数：采样数 2、4、8、16 */
#define MS_SAMPLES_MAX 16u  /* 采样位置表的最大点数：16 倍多重采样 */
#define XFB_STREAMS 4u      /* 流输出最多测到 4 条流 */
#define XFB_BYTES (1024u)   /* 每个流输出缓冲的大小 */
#define XFB_STRIDE_BYTES 8192u /* xfb-stride2048：4 行 × 2048 字节的步长 */
#define XFB_SENTINEL (-777.0f) /* 没被流输出写过的位置填这个值，用来判"没写" */
#define MAX_REPORT 8u       /* 每组最多打印几处不符 */
#define SIDEFX_STORE_LEN 4096u /* 存储缓冲的槽数，与 sidefx_vs.vert、sidefx_gs.geom 里的上界一致 */
#define SIDEFX_SENTINEL 0xDEADBEEFu /* 没被着色器写过的槽填这个值，用来判"没写" */
#define SIDEFX_ATOMIC_MAX (1u << 20) /* 原子次数的上界：超过说明着色器运行飞了，不是"多运行调用" */
#define TESS_PC_BYTES 32u   /* 细分的推常量：四个外层级别（vec4）加两个内层级别（vec2，补齐到 32 字节） */
#define TESS_PATCH_VTX 3u   /* 三角形域补丁的控制点数 */
#define TESS_QUAD_VTX 4u    /* 四边形域与等值线域补丁的控制点数 */
#define TESS_BIG_INSTANCES 524288u /* tess-instances-big 的实例数：256 × 256 格，每 8 个实例画一格 */
#define XFB_BIG_VERTS 102000u /* xfb-big 的顶点数：超过派发网格一维的 65535，是 3 的倍数（34000 个三角形） */
#define STATS_HEAVY_INSTANCES 100000u /* stats-heavy-first 第一次绘制的实例数：只有最后一个实例落进画布 */
#define VALIDATION_LAYER "VK_LAYER_KHRONOS_validation"

enum {
   EXIT_PASS = 0,
   EXIT_MISMATCH = 1,
   EXIT_NO_LOADER = 2,
   EXIT_INSTANCE = 3,
   EXIT_VK_ERROR = 4,
   EXIT_TIMEOUT = 5,
   EXIT_NO_DEVICE = 6,
   EXIT_VALIDATION = 7,
   EXIT_USAGE = 64,
};

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针（与 vkgfx 相同：运行时 LoadLibrary，不链 vulkan-1.lib）
 * ------------------------------------------------------------------------------------------------------------------ */
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceVersion) X(vkEnumerateInstanceLayerProperties) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)

#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceFeatures) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) \
   X(vkGetPhysicalDeviceFormatProperties) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice)               \
   X(vkGetDeviceProcAddr) X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceProperties2)

#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueWaitIdle)                                   \
   X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)       \
   X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkFlushMappedMemoryRanges)                              \
   X(vkInvalidateMappedMemoryRanges) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)            \
   X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateShaderModule) X(vkDestroyShaderModule)\
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)          \
   X(vkCreateComputePipelines) X(vkCreateRenderPass) X(vkDestroyRenderPass) X(vkCreateFramebuffer)                 \
   X(vkDestroyFramebuffer) X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers)              \
   X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdBindPipeline)                      \
   X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)           \
   X(vkCmdDrawIndexed) X(vkCmdDrawIndirect) X(vkCmdDrawIndexedIndirect) X(vkCmdDispatch)                           \
   X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer)                 \
   X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdBeginQuery) X(vkCmdEndQuery) X(vkCmdResetQueryPool)           \
   X(vkGetQueryPoolResults) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) X(vkWaitForFences)                 \
   X(vkGetFenceStatus) X(vkQueueSubmit)                                                                            \
   X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreateDescriptorPool)                        \
   X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCmdBindDescriptorSets)      \
   X(vkCmdPushConstants)

#define DECLARE_PFN(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;
static PFN_vkCmdDrawIndexedIndirectCountKHR vkCmdDrawIndexedIndirectCountKHR;
/* VK_EXT_transform_feedback 的入口：设备不报这个扩展时留空，xfb 组记 skip */
static PFN_vkCmdBindTransformFeedbackBuffersEXT vkCmdBindTransformFeedbackBuffersEXT;
static PFN_vkCmdBeginTransformFeedbackEXT vkCmdBeginTransformFeedbackEXT;
static PFN_vkCmdEndTransformFeedbackEXT vkCmdEndTransformFeedbackEXT;
static PFN_vkCmdBeginQueryIndexedEXT vkCmdBeginQueryIndexedEXT;
static PFN_vkCmdEndQueryIndexedEXT vkCmdEndQueryIndexedEXT;
static PFN_vkCmdDrawIndirectByteCountEXT vkCmdDrawIndirectByteCountEXT;
/* VK_EXT_mesh_shader 的入口：设备不报这个扩展时留空，mesh 组记 skip */
static PFN_vkCmdDrawMeshTasksEXT vkCmdDrawMeshTasksEXT;
static PFN_vkCmdDrawMeshTasksIndirectEXT vkCmdDrawMeshTasksIndirectEXT;
static PFN_vkCmdDrawMeshTasksIndirectCountEXT vkCmdDrawMeshTasksIndirectCountEXT;
/* VK_EXT_conditional_rendering 的入口：扩展与 conditionalRendering 特性都在时才取，-mesh2 的 cond 项按它判 */
static PFN_vkCmdBeginConditionalRenderingEXT vkCmdBeginConditionalRenderingEXT;
static PFN_vkCmdEndConditionalRenderingEXT vkCmdEndConditionalRenderingEXT;

static int g_validate;
/* 验证层的回调可以同时在多条线程上进来（tess-mq 两路各在自己的线程上调 Vulkan），
 * 三个计数用 Interlocked 原子加；汇总行在各线程结束之后读 */
static volatile LONG g_val_errors, g_val_warnings, g_val_perf;

static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)user;
   if (g_validate) {
      const int perf = (types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) != 0;
      const char *s = perf ? "PERF" : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT   ? "ERROR"
                      : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARNING" : "INFO";
      if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
         InterlockedIncrement(&g_val_errors);
      if (sev == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
         InterlockedIncrement(&g_val_warnings);
      if (perf)
         InterlockedIncrement(&g_val_perf);
      printf("\nVALIDATION %s %s: %.200s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
             data && data->pMessage ? data->pMessage : "");
      fflush(stdout);
      return VK_FALSE;
   }
   const char *s = sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT     ? "ERROR"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARN"
                                                                            : "INFO";
   printf("\nVK_DEBUG %s [%s] %s\n", s, data && data->pMessageIdName ? data->pMessageIdName : "-",
          data && data->pMessage ? data->pMessage : "");
   fflush(stdout);
   return VK_FALSE;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 全局对象
 * ------------------------------------------------------------------------------------------------------------------ */
enum { /* 缓冲 */
   BUF_READBACK, /* 读回：4 层 × 64×64×4 */
   BUF_VERTEX,   /* 顶点：(x, y, r, g, b)，stride 20 */
   BUF_IDX8,     /* UINT8 索引 */
   BUF_IDX16,    /* UINT16 索引 */
   BUF_IDX32,    /* UINT32 索引 */
   BUF_INDIRECT, /* 间接绘制参数 */
   BUF_COUNT,    /* 带计数的间接绘制、按字节数绘制用的计数 */
   BUF_XFB0,     /* 流输出缓冲 0～3：每个 XfbBuffer 绑定一个 */
   BUF_XFB1,
   BUF_XFB2,
   BUF_XFB3,
   BUF_XFBC,     /* 流输出计数缓冲：每个 XfbBuffer 绑定一个 uint32，间隔 16 字节 */
   BUF_QUERY,    /* 查询结果读回 */
   BUF_SFX_STORE, /* 有副作用的顶点着色器组：着色器写的槽数组，每槽一个 uint32 */
   BUF_SFX_CNT,   /* 同上：原子计数，1 个 uint32 */
   BUF_BIG_VTX,   /* xfb-big：XFB_BIG_VERTS 个顶点，格式同 BUF_VERTEX */
   BUF_BIG_XFB,   /* xfb-big：流输出缓冲，XFB_BIG_VERTS 个 32 字节的记录 */
   BUF_XFB_STRIDE, /* xfb-stride2048：流输出缓冲，4 行 × 2048 字节 */
   NBUF
};
enum { IMG_SINGLE, IMG_LAYERED, IMG_MS, IMG_RESOLVE, IMG_DEPTH, NIMG };
enum { FB_SINGLE, FB_LAYERED, FB_MS, FB_DEPTH, NFB };
enum { /* 着色器模块 */
   SH_VS, SH_FS, SH_TRI3, SH_QUAD, SH_LINE, SH_DYN, SH_POINTS, SH_LAYER, SH_ADJL, SH_ADJT,
   SH_XFBVS, SH_XFBVS2, SH_XFBGS, SH_XFBGS4, SH_STATSCS, SH_PROVOKE_VS, SH_PROVOKE_FS,
   SH_RAST_VP_VS, SH_RAST_VP_GS, SH_RAST_VP_OOR, SH_RAST_LAYER, SH_RAST_CLIP, SH_RAST_CULL, SH_RAST_FILL,
   SH_SIDEFX_VS, SH_SIDEFX_GS, SH_INST_VS, SH_INST_PT, SH_INST_DIAG_VS, SH_INST_DIAG_GS,
   /* 细分组：编号都在 SH_VS（0）之后、连成一段，管线描述用 0 表示"没有控制段与域段" */
   SH_TESS_VS, SH_TESS_TCS, SH_TESS_TCS4, SH_TESS_TCS1, SH_TESS_TCS32, SH_TESS_TCS_PATCH, SH_TESS_TRI,
   SH_TESS_QUAD, SH_TESS_QUAD_EVEN, SH_TESS_QUAD_ODD, SH_TESS_QUAD_CW, SH_TESS_ISO, SH_TESS_ISO_XFB, SH_TESS_PATCH,
   SH_TESS_FIXED, SH_TESS_BIG_VS, SH_TESS_BIG_TCS, SH_TESS_GS, SH_TESS_GS_LINES,
   SH_TESS_PRIMID,     /* 细分之后图元号两项的域段：只插值位置 */
   SH_TESS_PRIMID_FS,  /* tess-primid-fs 的片元段：读 gl_PrimitiveID 定颜色 */
   SH_TESS_PRIMID_GS,  /* tess-primid-gs 的几何段：直通并把 gl_PrimitiveIDIn 写成颜色 */
   SH_RAST_VP_TES, /* 写视口号的域段：光栅化组用，排在细分组那一段之后 */
   SH_RAST_LAYER_VI_GS, /* 写层号 2 的几何段：非多视图渲染里读视图号的那一项用 */
   SH_RAST_VI_FS,       /* 把 gl_ViewIndex 写进蓝色的片元段：同上 */
   SH_XFBVS_NOPOS,      /* 只写流输出块、不写位置的顶点段 */
   SH_TESS_QUAD_CLIP,   /* 写 0 号裁剪距离的四边形域段：细分组 tess-clip-tes-only 用 */
   SH_GS_POLYMODE,      /* 不读输入、输出正面矩形与背面三角形的几何段：gs-polymode-line 与 -point 用 */
   SH_GS_POLYMODE_INV,  /* 同上，实例化为两个调用、各输出一条条带：gs-polymode-inv 用 */
   SH_GS_POLYMODE_OFS,  /* 以输入第一个顶点为左上角输出一个矩形：gs-polymode-switch 用 */
   SH_GS_POLYMODE_XFB,  /* 输出一条矩形三角形带并把位置写进流输出：gs-polymode-xfb 用 */
   SH_XFBVS_POLYMODE,   /* 把 gl_Position 与颜色写进流输出的顶点段：gs-polymode-vsxfb 用 */
   SH_XFBVS_STRIDE, /* xfb-stride2048：0 号 XfbBuffer 的步长是 2048 字节的顶点段 */
   SH_RAST_VP_DEPTH,    /* 深度夹取用例的顶点段：写视口号，z 取 1.5（在 NDC 的 [0,1] 之上） */
   NSH
};
enum { /* 图形管线 */
   P_TRI3, P_QUAD, P_LINE, P_DYN, P_POINTS, P_LAYER,
   P_ADJL, P_ADJLS, P_ADJT, P_ADJTS, P_STRIP,
   P_VSONLY,     /* 只有顶点段与片元段：统计组不用几何着色器时用 */
   P_VS_STRIP,   /* 只有顶点段与片元段，三角形条带带图元重启：统计组的索引用例 */
   P_XFB_VS,     /* 流输出：顶点段写位置与颜色到同一个缓冲 */
   P_XFB_VS2,    /* 流输出：位置与颜色分两个缓冲 */
   P_XFB_VS_NOPOS, /* 流输出：点列表，顶点段只写流输出块、不写位置，没有片元段 */
   P_XFB_GS,     /* 流输出：几何着色器写两条流 */
   P_XFB_GS4,    /* 流输出：几何着色器写 4 条流 */
   P_PROVOKE_FIRST, /* 平直 varying 取第一个顶点 */
   P_PROVOKE_LAST,  /* 平直 varying 取最后一个顶点 */
   P_RAST_VP_VS,    /* 视口个数 1、2、4、16 各一条：P_RAST_VP_VS + rast_vp_counts 的下标，顶点段写视口号 */
   P_RAST_VP_VS2,
   P_RAST_VP_VS4,
   P_RAST_VP_VS16,
   P_RAST_VP_GS,    /* 同上，几何段写视口号 */
   P_RAST_VP_GS2,
   P_RAST_VP_GS4,
   P_RAST_VP_GS16,
   P_RAST_VP_OOR,   /* 视口号越界（15、16）：只设 1 个视口 */
   P_RAST_LAYER,    /* 顶点段写层号：直接绘制与间接绘制共用 */
   P_RAST_CLIP,     /* 8 个裁剪距离 */
   P_RAST_CULL,     /* 8 个剔除距离 */
   /* 填充组 16 条，索引 = P_RAST_FILL + 多边形模式(LINE 0 / POINT 8) + 正面方向(CCW 0 / CW 4) + 剔除(0～3) */
   P_RAST_FILL,
   P_RAST_FILL_LAST = P_RAST_FILL + 15, /* 只用来把 16 个索引占满：P_RAST_MS 从它后面接着排 */
   P_RAST_MS,       /* 采样位置：采样数 2、4、8、16 各一条，P_RAST_MS + ms_counts 的下标，渲染通道现建 */
   P_RAST_MS4,
   P_RAST_MS8,
   P_RAST_MS16,
   P_SIDEFX_VS,     /* 有副作用的顶点着色器组：顶点段写存储与原子，没有几何段 */
   P_SIDEFX_GS,     /* 同上，几何段写存储与原子：顶点段用普通的 geom_vs */
   P_INST_ATTR,     /* 点列表，逐实例属性（顶点缓冲按实例取），几何段把点扩成方块 */
   P_INST_PTS,      /* 点列表，逐顶点属性，同一个几何段：P_INST_ATTR 的对照 */
   P_INST_DIAG,     /* 点列表，逐实例属性，几何段把实例号与属性原值写进存储缓冲：gs-inst-diag */
   /* 细分组：三角形、四边形、等值线三个域的填充管线，每补丁输出、点模式三种间隔、
    * 接几何段、加流输出各一条。索引 = P_TESS_TRI + 常量，按下面的名字用 */
   P_TESS_TRI,      /* 三角形域，等距间隔，填充 */
   P_TESS_QUAD,     /* 四边形域，等距间隔，填充 */
   P_TESS_ISO,      /* 等值线域，等距间隔，填充 */
   P_TESS_PATCH,    /* 三角形域，级别与颜色来自每补丁输出 */
   P_TESS_PT_EQUAL, /* 四边形域，等距间隔，多边形模式 POINT */
   P_TESS_PT_EVEN,  /* 四边形域，分数偶数间隔，点模式 */
   P_TESS_PT_ODD,   /* 四边形域，分数奇数间隔，点模式 */
   P_TESS_GS,       /* 三角形域接几何段 */
   P_TESS_GS_LINES, /* 等值线域接几何段（输入图元是线段） */
   P_TESS_XFB,      /* 等值线域加流输出，关掉光栅化 */
   P_TESS_QUAD_UL,  /* 四边形域级别 1，开背面剔除，域原点 UPPER_LEFT（缺省），域着色器声明 ccw */
   P_TESS_QUAD_LL,  /* 同上，域原点 LOWER_LEFT */
   P_TESS_QUAD_CW,  /* 同上（域原点缺省），域着色器声明 cw：与 P_TESS_QUAD_UL 只差绕向 */
   P_TESS_SIZE1,    /* 补丁 1 个控制点，域着色器不看控制点 */
   P_TESS_SIZE32,   /* 补丁 32 个控制点，同上 */
   P_TESS_BIG,      /* 四边形域，顶点段把实例号交给控制段，控制段按实例号定级别与位置 */
   P_RAST_VP_TES,   /* 细分管线、1 个视口，域段写视口号 */
   P_RAST_LAYER_VI, /* 几何段写层号 2，片元段读 gl_ViewIndex：渲染通道没有打开多视图 */
   P_TESS_LINE,     /* 三角形域，等距间隔，多边形模式 LINE：tess-indirect-line */
   P_TESS_CLIP,     /* 四边形域，只有域段写 0 号裁剪距离：tess-clip-tes-only */
   P_TESS_PRIMID_FS, /* 细分之后图元号，像素段读 gl_PrimitiveID：tess-primid-fs */
   P_TESS_PRIMID_GS, /* 同上接几何段，几何段读 gl_PrimitiveIDIn：tess-primid-gs */
   /* gs-polymode-line 与 -point：几何段 gs_polymode，背面剔除、正面 CCW。
    * 索引 = P_GS_POLY + 多边形模式(LINE 0 / POINT 1) + 来源(顶点段直接接 0 / 细分之后接 2) */
   P_GS_POLY,
   P_GS_POLY_LAST = P_GS_POLY + 3, /* 只用来把 4 个索引占满 */
   P_GS_POLY_CW,        /* gs-polymode-cw：LINE，剔除 FRONT、正面 CW */
   P_GS_POLY_INV_LINE,  /* gs-polymode-inv：实例化的几何段，LINE */
   P_GS_POLY_INV_POINT, /* 同上，POINT */
   P_GS_POLY_SW_LINE,   /* gs-polymode-switch：同一个几何段，LINE、FILL、POINT 三条，不剔除 */
   P_GS_POLY_SW_FILL,
   P_GS_POLY_SW_POINT,
   P_GS_POLY_FLAT_FIRST, /* gs-polymode-flat：没有几何段，平直颜色，LINE，provoking 取第一个 */
   P_GS_POLY_FLAT_LAST,  /* 同上，provoking 取最后一个 */
   P_GS_POLY_ADJ_LIST,   /* gs-polymode-adj：没有几何段，三角形列表邻接，LINE */
   P_GS_POLY_ADJ_STRIP,  /* 同上，三角形条带邻接 */
   P_GS_POLY_XFB,        /* gs-polymode-xfb：几何段带流输出，LINE，不剔除 */
   P_GS_POLY_VSXFB,      /* gs-polymode-vsxfb：没有几何段，顶点段带流输出，LINE，背面剔除 */
   P_GS_POLY_VSXFB_PT,   /* gs-polymode-vsxfb-point：同上，POINT */
   P_XFB_VS_STRIDE, /* xfb-stride2048：流输出步长 2048 字节的顶点段 */
   P_RAST_VP_DEPTH_CLAMP,   /* 多视口深度范围 + 深度夹取打开 */
   P_RAST_VP_DEPTH_NOCLAMP, /* 同上，深度夹取关掉：图元被 z 裁掉 */
   NPIPE
};

static struct {
   HMODULE lib;
   VkInstance inst;
   VkDebugUtilsMessengerEXT messenger;
   VkPhysicalDevice pd;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   VkDevice dev;
   VkQueue queue;
   VkPhysicalDeviceFeatures feat;
   int have_indirect_count;
   int have_xfb;         /* VK_EXT_transform_feedback + 无计数缓冲与计数缓冲两种用法都可用 */
   int have_provoke;     /* VK_EXT_provoking_vertex 与 provokingVertexLast */
   int have_maint5;      /* VK_KHR_maintenance5 及其依赖 VK_KHR_dynamic_rendering，且 maintenance5 特性可用 */
   int have_index_u8;    /* VK_EXT_index_type_uint8 */
   int have_stats;       /* pipelineStatisticsQuery 特性 */
   int have_mesh;        /* VK_EXT_mesh_shader 扩展与 meshShader 特性都可用：-mesh 组按它判 */
   int ext_mesh;         /* VK_EXT_mesh_shader 扩展在设备上：区分整组 SKIP 的两种原因 */
   int task_feat;        /* VkPhysicalDeviceMeshShaderFeaturesEXT.taskShader：-mesh2 组按它判 */
   int multi_draw_indirect; /* VkPhysicalDeviceFeatures.multiDrawIndirect：-mesh2 的多条间接记录按它判 */
   int mesh_queries;     /* VkPhysicalDeviceMeshShaderFeaturesEXT.meshShaderQueries：-mesh2 的三个读数按它判 */
   int multiview_mesh;   /* VkPhysicalDeviceMeshShaderFeaturesEXT.multiviewMeshShader：-mesh2 的多视图项按它判 */
   int have_cond_render; /* VK_EXT_conditional_rendering 与 conditionalRendering 特性都可用：cond 项按它判 */
   int draw_parameters;  /* VkPhysicalDeviceVulkan11Features.shaderDrawParameters：ind 组读 gl_DrawID 要它 */
   VkPhysicalDeviceMeshShaderPropertiesEXT mesh_props; /* 网格输出的各项上限：每一项按它判，跳过时写取值 */
   int ext_sample_locations; /* VK_EXT_sample_locations 扩展在设备上 */
   VkPhysicalDeviceSampleLocationsPropertiesEXT sl_props; /* 采样位置的属性：每一档按它判，跳过时把取值写进原因 */
   VkSampleCountFlags fb_color_samples; /* framebufferColorSampleCounts：多重采样要能建同数的颜色附件 */
   uint32_t max_viewports;  /* maxViewports：多视口用例的 1、2、4、16 四档按它判 */
   uint32_t max_fb_layers;  /* maxFramebufferLayers：层号两项按它判 */
   int vp_index_feat;    /* shaderOutputViewportIndex：写视口号要用 */
   int layer_feat;       /* shaderOutputLayer：写层号要用 */
   int multiview_feat;   /* multiview：片元段读 gl_ViewIndex 要用 */
   int is_panvk;         /* 驱动是 PanVK：只有它对越界的视口号按"0 号视口"处理 */
   char drv_name[VK_MAX_DRIVER_NAME_SIZE]; /* VkPhysicalDeviceDriverProperties.driverName；查不到时为空串 */
   VkDriverId driver_id; /* VkPhysicalDeviceDriverProperties.driverID；查不到时为 VK_DRIVER_ID_MAX_ENUM */
   int ext_line_rast;    /* VK_KHR_line_rasterization 或 VK_EXT_line_rasterization 在设备上 */
   VkPhysicalDeviceLineRasterizationFeaturesKHR line_feat; /* 两个扩展之一在时查到的线光栅化特性，否则全 0 */
   uint32_t max_xfb_streams, max_xfb_buffers;
   uint32_t max_xfb_stream_bytes, max_xfb_buffer_stride;
   VkBuffer buf[NBUF];
   VkDeviceMemory mem[NBUF];
   void *map[NBUF];
   int coherent[NBUF];
   VkImage img[NIMG];
   VkDeviceMemory imem[NIMG];
   VkImageView view[NIMG];
   VkRenderPass rp;
   VkRenderPass rp_ms;   /* 4 倍多重采样 + 解析附件的渲染通道：光栅化组的采样位置项用 */
   VkRenderPass rp_depth; /* 颜色 + 深度附件的渲染通道：光栅化组的深度夹取项用 */
   VkFramebuffer fb[NFB];
   VkShaderModule sh[NSH];
   VkPipelineLayout pl;
   VkDescriptorSetLayout dsl_sfx; /* 有副作用的顶点着色器组：0 号是槽数组、1 号是原子计数，都是存储缓冲 */
   VkDescriptorPool dpool_sfx;
   VkDescriptorSet dset_sfx;
   VkPipelineLayout pl_sfx;       /* 上面那套描述符的管线布局：别的管线用空的 pl */
   VkPipelineLayout pl_tess;      /* 细分组：推常量装四个外层与两个内层级别 */
   VkPipeline pipe[NPIPE];
   VkPipeline cpipe;     /* 计算管线：统计组的计算调用 */
   VkCommandPool cpool;
   VkCommandBuffer cmd;
   VkFence fence;
   uint64_t timeout_ns;
   int verbose, quiet;
   int want_gs, want_xfb, want_stats, want_raster, want_sidefx, want_tess; /* 选择开关；都不给时运行全部已实现的组 */
   int want_tess_mq;     /* -tess-mq：两路并发细分，只在显式给出时运行，不算在"全部"里 */
   int want_mesh;        /* -mesh：网格着色组，只在显式给出时运行，不算在"全部"里 */
   int want_mesh2;       /* -mesh2：任务段与网格段组，只在显式给出时运行，不算在"全部"里 */
   uint32_t mq_rounds;   /* -mq-rounds：-tess-mq 每路的轮数 */
   const char *dump_dir; /* -o：把每次比对过的读回图存成 BMP */
   int pass, fail, skip;
   float vtx[MAX_VTX * 5u];
   uint32_t nvtx;
} g;

static const char *volatile g_step = "startup";

/* 顶点的像素坐标：x 向右、y 向下，与读回图像的行号一致。视口变换把 NDC 的 y = +1 放在帧缓冲的下边，
 * 所以 NDC y = 2·py/64 − 1（py 是从上往下数的行号）。 */
static float
ndc_x(float px)
{
   return 2.0f * px / (float)CANVAS - 1.0f;
}

static float
ndc_y(float py)
{
   return 2.0f * py / (float)CANVAS - 1.0f;
}

static void
cleanup(void)
{
   g_step = "cleanup";
   if (g.dev != VK_NULL_HANDLE) {
      if (vkDeviceWaitIdle != NULL)
         (void)vkDeviceWaitIdle(g.dev);
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL);
      for (int i = NPIPE - 1; i >= 0; i--)
         if (g.pipe[i] != VK_NULL_HANDLE)
            vkDestroyPipeline(g.dev, g.pipe[i], NULL);
      if (g.cpipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, g.cpipe, NULL);
      if (g.pl != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.pl, NULL);
      if (g.pl_sfx != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.pl_sfx, NULL);
      if (g.pl_tess != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.pl_tess, NULL);
      if (g.dpool_sfx != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool_sfx, NULL); /* 一起毁掉描述符集 */
      if (g.dsl_sfx != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl_sfx, NULL);
      for (int i = NSH - 1; i >= 0; i--)
         if (g.sh[i] != VK_NULL_HANDLE)
            vkDestroyShaderModule(g.dev, g.sh[i], NULL);
      for (int i = NFB - 1; i >= 0; i--)
         if (g.fb[i] != VK_NULL_HANDLE)
            vkDestroyFramebuffer(g.dev, g.fb[i], NULL);
      if (g.rp_depth != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, g.rp_depth, NULL);
      if (g.rp_ms != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, g.rp_ms, NULL);
      if (g.rp != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, g.rp, NULL);
      for (int i = NIMG - 1; i >= 0; i--) {
         if (g.view[i] != VK_NULL_HANDLE)
            vkDestroyImageView(g.dev, g.view[i], NULL);
         if (g.img[i] != VK_NULL_HANDLE)
            vkDestroyImage(g.dev, g.img[i], NULL);
         if (g.imem[i] != VK_NULL_HANDLE)
            vkFreeMemory(g.dev, g.imem[i], NULL);
      }
      for (int i = NBUF - 1; i >= 0; i--) {
         if (g.map[i] != NULL)
            vkUnmapMemory(g.dev, g.mem[i]);
         if (g.buf[i] != VK_NULL_HANDLE)
            vkDestroyBuffer(g.dev, g.buf[i], NULL);
         if (g.mem[i] != VK_NULL_HANDLE)
            vkFreeMemory(g.dev, g.mem[i], NULL);
      }
      vkDestroyDevice(g.dev, NULL);
   }
   memset(&g.buf, 0, sizeof(g.buf));
   memset(&g.mem, 0, sizeof(g.mem));
   memset(&g.map, 0, sizeof(g.map));
   memset(&g.img, 0, sizeof(g.img));
   memset(&g.imem, 0, sizeof(g.imem));
   memset(&g.view, 0, sizeof(g.view));
   memset(&g.fb, 0, sizeof(g.fb));
   memset(&g.sh, 0, sizeof(g.sh));
   memset(&g.pipe, 0, sizeof(g.pipe));
   g.cpipe = VK_NULL_HANDLE;
   g.pl_sfx = VK_NULL_HANDLE;
   g.pl_tess = VK_NULL_HANDLE;
   g.dpool_sfx = VK_NULL_HANDLE;
   g.dset_sfx = VK_NULL_HANDLE;
   g.dsl_sfx = VK_NULL_HANDLE;
   g.rp = VK_NULL_HANDLE;
   g.rp_depth = VK_NULL_HANDLE;
   g.rp_ms = VK_NULL_HANDLE;
   g.pl = VK_NULL_HANDLE;
   g.cpool = VK_NULL_HANDLE;
   g.cmd = VK_NULL_HANDLE;
   g.fence = VK_NULL_HANDLE;
   g.queue = VK_NULL_HANDLE;
   g.dev = VK_NULL_HANDLE;
   if (g.messenger != VK_NULL_HANDLE)
      vkDestroyDebugUtilsMessengerEXT(g.inst, g.messenger, NULL);
   g.messenger = VK_NULL_HANDLE;
   if (g.inst != VK_NULL_HANDLE)
      vkDestroyInstance(g.inst, NULL);
   g.inst = VK_NULL_HANDLE;
}

static int
finish(int code)
{
   if (g_validate) {
      printf("VALIDATION errors=%u warnings=%u perf=%u\n", (unsigned)g_val_errors, (unsigned)g_val_warnings,
             (unsigned)g_val_perf);
      if (g_val_errors > 0 && code == EXIT_PASS)
         code = EXIT_VALIDATION;
   }
   printf("RESULT pass=%d fail=%d skip=%d exit=%d device=\"%s\"\n", g.pass, g.fail, g.skip, code, g.dev_name);
   fflush(stdout);
   return code;
}

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
   R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_EVENT_SET) R(VK_EVENT_RESET) R(VK_INCOMPLETE)
   R(VK_ERROR_OUT_OF_HOST_MEMORY) R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED)
   R(VK_ERROR_DEVICE_LOST) R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_LAYER_NOT_PRESENT)
   R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT) R(VK_ERROR_INCOMPATIBLE_DRIVER)
   R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL) R(VK_ERROR_UNKNOWN)
   R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_SHADER_NV)
#undef R
   default: return "VK_RESULT_?";
   }
}

static void
fail_vk(const char *call, VkResult r)
{
   printf("ERROR: %s -> %s (%d) in step '%s'%s\n", call, vk_result_str(r), (int)r, g_step,
          r == VK_ERROR_DEVICE_LOST ? "  [GPU fault / job timeout / engine reset: check the GPU driver log]" : "");
   fflush(stdout);
   cleanup();
   exit(finish(strcmp(g_step, "vkCreateInstance") == 0 ? EXIT_INSTANCE : EXIT_VK_ERROR));
}

static void
fail_other(int code, const char *msg)
{
   printf("ERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
   cleanup();
   exit(finish(code));
}

#define VK_TRY(call)                                                                                               \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS)                                                                                        \
         fail_vk(#call, r_);                                                                                       \
   } while (0)

/* ------------------------------------------------------------------------------------------------------------------
 * 资源辅助
 * ------------------------------------------------------------------------------------------------------------------ */
static uint32_t
find_memtype(const VkMemoryRequirements *req, VkMemoryPropertyFlags must, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (int pass = 0; pass < 2; pass++) {
      const VkMemoryPropertyFlags need = pass == 0 ? (must | want) : must;
      for (uint32_t t = 0; t < mp.memoryTypeCount; t++)
         if ((req->memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & need) == need)
            return t;
   }
   return UINT32_MAX;
}

static void
flush_mem(int idx)
{
   if (g.coherent[idx])
      return;
   VkMappedMemoryRange r;
   memset(&r, 0, sizeof(r));
   r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   r.memory = g.mem[idx];
   r.offset = 0;
   r.size = VK_WHOLE_SIZE;
   vkFlushMappedMemoryRanges(g.dev, 1, &r);
}

static void
invalidate_mem(int idx)
{
   if (g.coherent[idx])
      return;
   VkMappedMemoryRange r;
   memset(&r, 0, sizeof(r));
   r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   r.memory = g.mem[idx];
   r.offset = 0;
   r.size = VK_WHOLE_SIZE;
   vkInvalidateMappedMemoryRanges(g.dev, 1, &r);
}

static void
make_buffer(int idx, VkDeviceSize bytes, VkBufferUsageFlags usage)
{
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &g.buf[idx]));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, g.buf[idx], &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the buffers");
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   g.coherent[idx] = (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.mem[idx]));
   VK_TRY(vkBindBufferMemory(g.dev, g.buf[idx], g.mem[idx], 0));
   VK_TRY(vkMapMemory(g.dev, g.mem[idx], 0, VK_WHOLE_SIZE, 0, &g.map[idx]));
}

/* layers：图像层数；array：1 = 视图用 2D_ARRAY（分层渲染）；samples：采样数（1 或 4）；
 * transfer_src：1 = 还要能当复制源（多重采样的图只作颜色附件，用不到） */
static void
make_image_full(int idx, uint32_t layers, int array, VkSampleCountFlagBits samples, int transfer_src)
{
   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_R8G8B8A8_UNORM;
   ici.extent.width = CANVAS;
   ici.extent.height = CANVAS;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = layers;
   ici.samples = samples;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (transfer_src ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, &g.img[idx]));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(g.dev, g.img[idx], &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no DEVICE_LOCAL memory type for the color images");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.imem[idx]));
   VK_TRY(vkBindImageMemory(g.dev, g.img[idx], g.imem[idx], 0));

   VkImageViewCreateInfo vci;
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = g.img[idx];
   vci.viewType = array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
   vci.format = VK_FORMAT_R8G8B8A8_UNORM;
   vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = layers;
   VK_TRY(vkCreateImageView(g.dev, &vci, NULL, &g.view[idx]));
}

static void
make_image(int idx, uint32_t layers, int array)
{
   make_image_full(idx, layers, array, VK_SAMPLE_COUNT_1_BIT, 1);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 顶点暂存与期望形状
 * ------------------------------------------------------------------------------------------------------------------ */
static const uint8_t CLEAR_RGBA[4] = {20, 20, 30, 255}; /* (0.08, 0.08, 0.12, 1) 附近，±1 容差 */
static const uint8_t RED_RGBA[4] = {230, 40, 40, 255};
static const uint8_t GREEN_RGBA[4] = {40, 200, 70, 255};
static const uint8_t BLUE_RGBA[4] = {50, 90, 230, 255};
static const uint8_t YELLOW_RGBA[4] = {230, 210, 40, 255};
static const uint8_t MAGENTA_RGBA[4] = {210, 60, 200, 255};
static const uint8_t CYAN_RGBA[4] = {40, 200, 210, 255};
static const uint8_t ORANGE_RGBA[4] = {240, 140, 40, 255};
/* 细分之后图元号两项的补丁颜色：R = (补丁号 % 3) * 0.25 + 0.25，G = 0.25，B = 0
 * （R 是 64、128、191，由补丁号算式得出）。三个补丁各一个颜色，读到别的
 * （光栅序号、全局调用号）时颜色错，逐像素比对报错 */
static const uint8_t PRIMID_PID0_RGBA[4] = {64, 64, 0, 255};
static const uint8_t PRIMID_PID1_RGBA[4] = {128, 64, 0, 255};
static const uint8_t PRIMID_PID2_RGBA[4] = {191, 64, 0, 255};

static void
vtx_reset(void)
{
   g.nvtx = 0;
}

static void
vtx_push(float nx, float ny, const uint8_t *col)
{
   if (g.nvtx >= MAX_VTX)
      fail_other(EXIT_VK_ERROR, "vertex buffer overflow in the test scene");
   float *v = &g.vtx[g.nvtx * 5u];
   v[0] = nx;
   v[1] = ny;
   v[2] = (float)col[0] / 255.0f;
   v[3] = (float)col[1] / 255.0f;
   v[4] = (float)col[2] / 255.0f;
   g.nvtx++;
}

static void
vtx_add(float px, float py, const uint8_t *col)
{
   vtx_push(ndc_x(px), ndc_y(py), col);
}

/* 直接给 NDC。光栅化组的整幅三角形顶点在 NDC 之外（正好铺满视口），不能按像素坐标给 */
static void
vtx_add_ndc(float nx, float ny, const uint8_t *col)
{
   vtx_push(nx, ny, col);
}

static void
vtx_tri(float x0, float y0, float x1, float y1, float x2, float y2, const uint8_t *col)
{
   vtx_add(x0, y0, col);
   vtx_add(x1, y1, col);
   vtx_add(x2, y2, col);
}

static void
vtx_upload(void)
{
   memcpy(g.map[BUF_VERTEX], g.vtx, (size_t)g.nvtx * 5u * sizeof(float));
   flush_mem(BUF_VERTEX);
}

enum { SH_RECT, SH_TRI };
typedef struct {
   int kind;
   float x[3], y[3]; /* RECT：v[0] = 左上，v[1] = 右下；TRI：三个顶点 */
   const uint8_t *col;
} shape_t;

static void
sh_rect(shape_t *s, float x0, float y0, float x1, float y1, const uint8_t *col)
{
   s->kind = SH_RECT;
   s->x[0] = x0;
   s->y[0] = y0;
   s->x[1] = x1;
   s->y[1] = y1;
   s->col = col;
}

static void
sh_tri(shape_t *s, float x0, float y0, float x1, float y1, float x2, float y2, const uint8_t *col)
{
   s->kind = SH_TRI;
   s->x[0] = x0;
   s->y[0] = y0;
   s->x[1] = x1;
   s->y[1] = y1;
   s->x[2] = x2;
   s->y[2] = y2;
   s->col = col;
}

/* 与 gs_tri3 相同：三条边的中点 */
static void
sh_medial(shape_t *s, float x0, float y0, float x1, float y1, float x2, float y2, const uint8_t *col)
{
   sh_tri(s, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (x1 + x2) * 0.5f, (y1 + y2) * 0.5f, (x2 + x0) * 0.5f,
          (y2 + y0) * 0.5f, col);
}

/* 与 gs_quad4 相同：输入三角形包围盒内缩 inset，再沿 x 右移 dx 像素（实例号） */
static void
sh_bbox_quad(shape_t *s, float x0, float y0, float x1, float y1, float x2, float y2, float inset, float dx,
             const uint8_t *col)
{
   const float mnx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
   const float mny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
   const float mxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
   const float mxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
   const float dxs = (mxx - mnx) * inset;
   const float dys = (mxy - mny) * inset;
   sh_rect(s, mnx + dxs + dx, mny + dys, mxx - dxs + dx, mxy - dys, col);
}

/* 单个形状的判定：1 = 内部，0 = 边界 1 像素内（不判），-1 = 外部。px、py 是像素中心。 */
static int
shape_classify(const shape_t *s, float px, float py)
{
   if (s->kind == SH_RECT) {
      const float x0 = s->x[0], y0 = s->y[0], x1 = s->x[1], y1 = s->y[1];
      if (px > x0 + 1.0f && px < x1 - 1.0f && py > y0 + 1.0f && py < y1 - 1.0f)
         return 1;
      if (px < x0 - 1.0f || px > x1 + 1.0f || py < y0 - 1.0f || py > y1 + 1.0f)
         return -1;
      return 0;
   }
   /* 三角形：三条边的函数同号是内部；到任一条边的距离小于 1 像素不判（像素坐标下距离就是像素数） */
   int pos = 0, neg = 0;
   for (int k = 0; k < 3; k++) {
      const int n = (k + 1) % 3;
      const float ex = s->x[n] - s->x[k], ey = s->y[n] - s->y[k];
      const float e = ex * (py - s->y[k]) - ey * (px - s->x[k]);
      if (e > 0.0f)
         pos = 1;
      if (e < 0.0f)
         neg = 1;
      const float len2 = ex * ex + ey * ey;
      if (len2 < 1e-6f)
         return 0;
      const float dist = e < 0.0f ? -e : e;
      if (dist / sqrtf(len2) < 1.0f) /* 到这条边的像素距离小于 1 不判 */
         return 0;
   }
   return (pos && neg) ? -1 : 1;
}

/* 像素 (i,j) 与颜色的三个通道都在 tol 以内（越界按不匹配） */
static int
px_near(const uint8_t *img, int i, int j, const uint8_t *col, int tol)
{
   if (i < 0 || j < 0 || i >= (int)CANVAS || j >= (int)CANVAS)
      return 0;
   const uint8_t *got = img + ((size_t)j * CANVAS + (size_t)i) * 4u;
   return abs((int)got[0] - (int)col[0]) <= tol && abs((int)got[1] - (int)col[1]) <= tol &&
          abs((int)got[2] - (int)col[2]) <= tol;
}

/* 以像素坐标 (px,py) 为中心、半径 r 的方框里有该颜色的像素。线框与点 1 像素宽，取整后可能落到相邻像素 */
static int
px_find(const uint8_t *img, float px, float py, int r, const uint8_t *col)
{
   const int ci = (int)px, cj = (int)py;
   for (int dj = -r; dj <= r; dj++)
      for (int di = -r; di <= r; di++)
         if (px_near(img, ci + di, cj + dj, col, 1))
            return 1;
   return 0;
}

/* 方框 [x0,x1)×[y0,y1) 里不是清屏色的像素个数：被剔除的图元应当一个像素都不亮 */
static uint32_t
px_count_nonclear(const uint8_t *img, float x0, float y0, float x1, float y1)
{
   uint32_t n = 0;
   for (int j = (int)y0; j < (int)y1; j++)
      for (int i = (int)x0; i < (int)x1; i++)
         n += (uint32_t)!px_near(img, i, j, CLEAR_RGBA, 1);
   return n;
}

/* 点到线段的距离（像素坐标） */
static float
dist_to_segment(float px, float py, float x0, float y0, float x1, float y1)
{
   const float dx = x1 - x0, dy = y1 - y0;
   const float len2 = dx * dx + dy * dy;
   float t = len2 > 0.0f ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0.0f;
   t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
   const float qx = x0 + dx * t - px, qy = y0 + dy * t - py;
   return sqrtf(qx * qx + qy * qy);
}

/* 线框用的判定：沿三角形三条边每 2 像素取一点，±1 像素内要有图元颜色。
 * 允许一成的取样点找不到：端点与 1 像素宽的线在相邻像素取点，各实现略有出入 */
static uint32_t
check_tri_edges(const char *test, const uint8_t *img, const float *xs, const float *ys, const uint8_t *col)
{
   int miss = 0, total = 0;
   for (int k = 0; k < 3; k++) {
      const int n = (k + 1) % 3;
      const float dx = xs[n] - xs[k], dy = ys[n] - ys[k];
      const float len = sqrtf(dx * dx + dy * dy);
      for (float t = 2.0f; t <= len - 2.0f; t += 2.0f) {
         const float px = xs[k] + dx * t / len, py = ys[k] + dy * t / len;
         total++;
         if (!px_find(img, px, py, 1, col)) {
            if (miss < (int)MAX_REPORT)
               printf("    %s: edge %d at (%.1f,%.1f): no pixel of the shape colour\n", test, k, px, py);
            miss++;
         }
      }
   }
   if (total == 0 || miss * 10 > total) {
      printf("    %s: %d of %d edge samples have no colour\n", test, miss, total);
      return 1;
   }
   return 0;
}

/* 离三条边都 ≥ d 像素的三角形内部点必须是清屏色（线框与点填充没把这些地方画满） */
static uint32_t
check_tri_hollow(const char *test, const uint8_t *img, const float *xs, const float *ys, float d)
{
   uint32_t bad = 0;
   float mnx = xs[0], mxx = xs[0], mny = ys[0], mxy = ys[0];
   for (int k = 1; k < 3; k++) {
      mnx = xs[k] < mnx ? xs[k] : mnx;
      mxx = xs[k] > mxx ? xs[k] : mxx;
      mny = ys[k] < mny ? ys[k] : mny;
      mxy = ys[k] > mxy ? ys[k] : mxy;
   }
   for (int j = (int)mny; j <= (int)mxy; j++) {
      for (int i = (int)mnx; i <= (int)mxx; i++) {
         const float px = (float)i + 0.5f, py = (float)j + 0.5f;
         int pos = 0, neg = 0;
         float dmin = 1e9f;
         for (int k = 0; k < 3; k++) {
            const int n = (k + 1) % 3;
            const float ex = xs[n] - xs[k], ey = ys[n] - ys[k];
            const float e = ex * (py - ys[k]) - ey * (px - xs[k]);
            if (e > 0.0f)
               pos = 1;
            if (e < 0.0f)
               neg = 1;
            const float dk = dist_to_segment(px, py, xs[k], ys[k], xs[n], ys[n]);
            dmin = dk < dmin ? dk : dmin;
         }
         if ((pos && neg) || dmin < d)
            continue; /* 在外侧，或离边太近：不判 */
         if (!px_near(img, i, j, CLEAR_RGBA, 1)) {
            if (bad < MAX_REPORT)
               printf("    %s: px(%d,%d) inside the triangle is not clear\n", test, i, j);
            bad++;
         }
      }
   }
   return bad;
}

/* -o <目录>：把每次比对过的读回图存成 BMP（32 位、自下而上），供人工查看 */
static void
dump_bmp(const char *dir, const char *name, const uint8_t *img)
{
   char path[512];
   snprintf(path, sizeof(path), "%s\\%s.bmp", dir, name);
   for (char *p = path; *p != '\0'; p++)
      if (*p == '[' || *p == ']')
         *p = '_';
   const uint32_t img_bytes = CANVAS * CANVAS * 4u;
   uint8_t hdr[54];
   memset(hdr, 0, sizeof(hdr));
   hdr[0] = 'B';
   hdr[1] = 'M';
   const uint32_t file_bytes = 54u + img_bytes;
   memcpy(&hdr[2], &file_bytes, 4);
   const uint32_t off = 54u;
   memcpy(&hdr[10], &off, 4);
   const uint32_t info = 40u;
   memcpy(&hdr[14], &info, 4);
   const uint32_t dim = CANVAS;
   memcpy(&hdr[18], &dim, 4);
   memcpy(&hdr[22], &dim, 4);
   const uint16_t planes = 1, bpp = 32;
   memcpy(&hdr[26], &planes, 2);
   memcpy(&hdr[28], &bpp, 2);
   memcpy(&hdr[34], &img_bytes, 4);
   FILE *f = fopen(path, "wb");
   if (f == NULL) {
      printf("    %s: cannot open %s for writing (does the -o directory exist?)\n", name, path);
      return;
   }
   fwrite(hdr, 1, sizeof(hdr), f);
   for (uint32_t j = 0; j < CANVAS; j++) {
      const uint8_t *row = img + (size_t)(CANVAS - 1u - j) * CANVAS * 4u;
      for (uint32_t i = 0; i < CANVAS; i++) {
         const uint8_t px[4] = {row[i * 4u + 2u], row[i * 4u + 1u], row[i * 4u], 255u}; /* BMP 是 BGRA */
         fwrite(px, 1, 4, f);
      }
   }
   fclose(f);
}

/* 逐像素比对一张 64×64 的读回图：形状内是形状的颜色，形状外是清屏色，边界 1 像素不判 */
static uint32_t
verify_image(const char *test, const uint8_t *img, const shape_t *sh, int nsh)
{
   uint32_t bad = 0;
   if (g.dump_dir != NULL)
      dump_bmp(g.dump_dir, test, img);
   char *map = g.verbose ? (char *)malloc((size_t)CANVAS * (CANVAS + 1u) + 1u) : NULL;
   for (uint32_t j = 0; j < CANVAS; j++) {
      for (uint32_t i = 0; i < CANVAS; i++) {
         const float px = (float)i + 0.5f, py = (float)j + 0.5f;
         int in = -1, skip = 0;
         char *cell = map ? &map[(size_t)j * (CANVAS + 1u) + i] : NULL;
         if (map)
            map[(size_t)j * (CANVAS + 1u) + CANVAS] = '\n';
         for (int k = 0; k < nsh; k++) {
            const int c = shape_classify(&sh[k], px, py);
            if (c == 0) {
               skip = 1;
               break;
            }
            if (c == 1) {
               if (in >= 0) { /* 两个形状都说在里面：场景设计错了，按不判处理 */
                  skip = 1;
                  break;
               }
               in = k;
            }
         }
         if (skip) {
            if (cell)
               *cell = ' ';
            continue;
         }
         const uint8_t *got = img + ((size_t)j * CANVAS + i) * 4u;
         const uint8_t *want = in >= 0 ? sh[in].col : CLEAR_RGBA;
         if (abs((int)got[0] - (int)want[0]) > 1 || abs((int)got[1] - (int)want[1]) > 1 ||
             abs((int)got[2] - (int)want[2]) > 1 || abs((int)got[3] - (int)want[3]) > 1) {
            if (bad < MAX_REPORT)
               printf("    %s: px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", test, i, j, got[0], got[1], got[2],
                      got[3], want[0], want[1], want[2], want[3]);
            if (cell)
               *cell = '#';
            bad++;
         } else if (cell) {
            *cell = '.';
         }
      }
   }
   if (map) {
      map[(size_t)CANVAS * (CANVAS + 1u)] = '\0';
      printf("    %s: map (' ' not judged, '.' ok, '#' wrong; row 0 is the top of the image):\n%s", test, map);
      free(map);
   }
   if (bad != 0)
      printf("    %s: %u pixel(s) wrong\n", test, bad);
   return bad;
}

/* 1 像素宽的线：线上（中线上下各 1 行内）有 90% 的列着色，中线上下 2～3 行是清屏色 */
static uint32_t
verify_line(const char *test, const uint8_t *img, float x0, float x1, float yc, const uint8_t *col)
{
   const int y = (int)yc; /* yc 在像素中心，取整得到所在行 */
   const int i0 = (int)x0 + 2, i1 = (int)x1 - 2;
   uint32_t bad = 0;
   int hit = 0, total = 0;
   for (int i = i0; i <= i1; i++) {
      int on = 0;
      for (int dj = -1; dj <= 1; dj++) {
         const int j = y + dj;
         if (j < 0 || j >= (int)CANVAS)
            continue;
         const uint8_t *got = img + ((size_t)j * CANVAS + (size_t)i) * 4u;
         if (abs((int)got[0] - (int)col[0]) <= 1 && abs((int)got[1] - (int)col[1]) <= 1 &&
             abs((int)got[2] - (int)col[2]) <= 1)
            on = 1;
      }
      hit += on;
      total++;
   }
   if (hit * 10 < total * 9) {
      printf("    %s: line at y=%d: only %d of %d columns coloured\n", test, y, hit, total);
      bad++;
   }
   for (int dj = -3; dj <= 3; dj++) {
      if (dj >= -1 && dj <= 1)
         continue;
      const int j = y + dj;
      if (j < 0 || j >= (int)CANVAS)
         continue;
      for (int i = i0; i <= i1; i++) {
         const uint8_t *got = img + ((size_t)j * CANVAS + (size_t)i) * 4u;
         if (abs((int)got[0] - (int)CLEAR_RGBA[0]) > 1 || abs((int)got[1] - (int)CLEAR_RGBA[1]) > 1 ||
             abs((int)got[2] - (int)CLEAR_RGBA[2]) > 1) {
            if (bad < MAX_REPORT)
               printf("    %s: line at y=%d: px(%d,%d) is not clear\n", test, y, i, j);
            bad++;
            break;
         }
      }
   }
   return bad;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 管线与录制
 * ------------------------------------------------------------------------------------------------------------------ */
/* 建一条图形管线的全部参数。光栅化组多出来的项（视口个数、多边形模式、剔除、多重采样与自定义采样位置）
 * 只有那几组用到，其余组填空缺值 */
typedef struct {
   int sh_gs;            /* < 0 表示没有几何段 */
   VkPrimitiveTopology topo;
   int restart;          /* 非 0：图元重启 */
   int discard;          /* 非 0：关掉光栅化（流输出组用，绘制可以录在渲染通道外） */
   VkRenderPass rp;
   int provoking;        /* 0 = 不设 provoking vertex 状态，1 = FIRST_VERTEX，2 = LAST_VERTEX */
   uint32_t viewport_count;
   VkSampleCountFlagBits samples;
   VkPolygonMode polygon;
   VkCullModeFlags cull;
   VkFrontFace front_face;
   const VkPipelineSampleLocationsStateCreateInfoEXT *sample_locations; /* 非空：打开自定义采样位置 */
   VkPipelineLayout layout; /* 空：用没有描述符的 g.pl；有副作用的顶点着色器组给带存储缓冲的 g.pl_sfx */
   int per_instance;     /* 非 0：0 号绑定按实例取（VK_VERTEX_INPUT_RATE_INSTANCE），每个实例取一项 */
   int tess_tcs;         /* 细分控制段模块号；0 表示没有（SH_VS 是 0，细分两个阶段的编号都在它后面） */
   int tess_tes;         /* 细分域段模块号，与 tess_tcs 一起给 */
   uint32_t patch_control_points; /* 补丁控制点数：细分管线要，其它管线填 0 */
   int domain_lower_left; /* 非 0：链 VkPipelineTessellationDomainOriginStateCreateInfo，域原点 LOWER_LEFT */
   int depth_stencil;    /* 0 = 不管深度；1 = 深度测试 LESS、写深度、深度夹取打开；2 = 同上但不夹取 */
} pipe_desc;

/* 按 desc 建一条图形管线。sh_vs、sh_fs 是着色器模块号；关掉光栅化时不建片元段 */
static void
make_pipe_desc(int idx, int sh_vs, int sh_fs, const pipe_desc *d)
{
   VkPipelineShaderStageCreateInfo st[5];
   uint32_t nst = 0;
   memset(st, 0, sizeof(st));
   st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[nst].stage = VK_SHADER_STAGE_VERTEX_BIT;
   st[nst].module = g.sh[sh_vs];
   st[nst].pName = "main";
   nst++;
   if (d->tess_tcs > 0) {
      st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[nst].stage = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
      st[nst].module = g.sh[d->tess_tcs];
      st[nst].pName = "main";
      nst++;
      st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[nst].stage = VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
      st[nst].module = g.sh[d->tess_tes];
      st[nst].pName = "main";
      nst++;
   }
   if (d->sh_gs >= 0) {
      st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[nst].stage = VK_SHADER_STAGE_GEOMETRY_BIT;
      st[nst].module = g.sh[d->sh_gs];
      st[nst].pName = "main";
      nst++;
   }
   if (!d->discard) {
      st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[nst].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
      st[nst].module = g.sh[sh_fs];
      st[nst].pName = "main";
      nst++;
   }

   VkVertexInputBindingDescription bd;
   memset(&bd, 0, sizeof(bd));
   bd.binding = 0;
   bd.stride = 5u * sizeof(float);
   bd.inputRate = d->per_instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
   VkVertexInputAttributeDescription ad[2];
   memset(ad, 0, sizeof(ad));
   ad[0].location = 0;
   ad[0].binding = 0;
   ad[0].format = VK_FORMAT_R32G32_SFLOAT;
   ad[0].offset = 0;
   ad[1].location = 1;
   ad[1].binding = 0;
   ad[1].format = VK_FORMAT_R32G32B32_SFLOAT;
   ad[1].offset = 2u * sizeof(float);
   VkPipelineVertexInputStateCreateInfo vi;
   memset(&vi, 0, sizeof(vi));
   vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vi.vertexBindingDescriptionCount = 1;
   vi.pVertexBindingDescriptions = &bd;
   vi.vertexAttributeDescriptionCount = 2;
   vi.pVertexAttributeDescriptions = ad;

   VkPipelineInputAssemblyStateCreateInfo ia;
   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = d->topo;
   ia.primitiveRestartEnable = d->restart ? VK_TRUE : VK_FALSE;

   VkPipelineViewportStateCreateInfo vp;
   memset(&vp, 0, sizeof(vp));
   vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vp.viewportCount = d->viewport_count;
   vp.scissorCount = d->viewport_count;

   VkPipelineRasterizationProvokingVertexStateCreateInfoEXT pv;
   memset(&pv, 0, sizeof(pv));
   pv.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT;
   pv.provokingVertexMode = d->provoking == 2 ? VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT
                                              : VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT;

   VkPipelineRasterizationStateCreateInfo rs;
   memset(&rs, 0, sizeof(rs));
   rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rs.polygonMode = d->polygon;
   rs.cullMode = d->cull;
   rs.frontFace = d->front_face;
   rs.lineWidth = 1.0f;
   rs.rasterizerDiscardEnable = d->discard ? VK_TRUE : VK_FALSE;
   /* 深度夹取打开与否在光栅化状态里：夹取把 NDC 的 z 夹到 [0,1] 再按视口深度范围换算 */
   if (d->depth_stencil != 0)
      rs.depthClampEnable = d->depth_stencil == 1 ? VK_TRUE : VK_FALSE;
   if (d->provoking != 0)
      rs.pNext = &pv;

   VkPipelineMultisampleStateCreateInfo ms;
   memset(&ms, 0, sizeof(ms));
   ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   ms.rasterizationSamples = d->samples;
   if (d->sample_locations != NULL)
      ms.pNext = d->sample_locations;

   /* 深度夹取项用：深度测试 LESS、写深度，夹取打开与否由 desc 给。边界取 0 与 1，与视口的深度范围无关 */
   VkPipelineDepthStencilStateCreateInfo dss;
   memset(&dss, 0, sizeof(dss));
   dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
   if (d->depth_stencil != 0) {
      dss.depthTestEnable = VK_TRUE;
      dss.depthWriteEnable = VK_TRUE;
      dss.depthCompareOp = VK_COMPARE_OP_LESS;
      dss.minDepthBounds = 0.0f;
      dss.maxDepthBounds = 1.0f;
   }

   VkPipelineColorBlendAttachmentState cba;
   memset(&cba, 0, sizeof(cba));
   cba.blendEnable = VK_FALSE;
   cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                        VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo cbs;
   memset(&cbs, 0, sizeof(cbs));
   cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cbs.attachmentCount = 1;
   cbs.pAttachments = &cba;

   const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineDynamicStateCreateInfo ds;
   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   ds.dynamicStateCount = 2;
   ds.pDynamicStates = dyn;

   /* 细分管线要补丁控制点数；没有细分阶段时这一项不挂（拓扑也不是 PATCH_LIST） */
   VkPipelineTessellationStateCreateInfo ts;
   memset(&ts, 0, sizeof(ts));
   ts.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
   ts.patchControlPoints = d->patch_control_points;

   /* 域原点缺省是 UPPER_LEFT。绕向用例链上这个结构改 LOWER_LEFT：域的 v 轴翻过来，
    * 同一个域着色器画出的三角形绕向相反 */
   VkPipelineTessellationDomainOriginStateCreateInfo origin;
   memset(&origin, 0, sizeof(origin));
   origin.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO;
   origin.domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT;
   if (d->domain_lower_left)
      ts.pNext = &origin;

   VkGraphicsPipelineCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pci.stageCount = nst;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pViewportState = &vp;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &ms;
   pci.pColorBlendState = &cbs;
   pci.pDynamicState = &ds;
   pci.pDepthStencilState = d->depth_stencil != 0 ? &dss : NULL;
   pci.pTessellationState = d->tess_tcs > 0 ? &ts : NULL;
   pci.layout = d->layout != VK_NULL_HANDLE ? d->layout : g.pl;
   pci.renderPass = d->rp;
   pci.subpass = 0;
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &pci, NULL, &g.pipe[idx]));
}

/* 建一条图形管线。sh_gs < 0 表示没有几何段；discard 非 0 时关掉光栅化（流输出组用，绘制可以录在渲染通道外）；
 * provoking：0 = 不设 provoking vertex 状态，1 = FIRST_VERTEX，2 = LAST_VERTEX。 */
static void
make_pipeline_full(int idx, int sh_vs, int sh_gs, int sh_fs, VkPrimitiveTopology topo, int restart, int discard,
                   VkRenderPass rp, int provoking)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = topo;
   d.restart = restart;
   d.discard = discard;
   d.rp = rp;
   d.provoking = provoking;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   make_pipe_desc(idx, sh_vs, sh_fs, &d);
}

/* 渲染通道里画图用的管线：顶点段 + 几何段 + 片元段，带图元重启开关 */
static void
make_pipeline(int idx, int sh_gs, VkPrimitiveTopology topo, int restart)
{
   make_pipeline_full(idx, SH_VS, sh_gs, SH_FS, topo, restart, 0, g.rp, 0);
}

/* 实例化的点列表管线：几何段固定是 gs_inst_pt。per_instance 非 0 时顶点缓冲按实例取 */
static void
make_pipeline_points(int idx, int sh_vs, int per_instance)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = SH_INST_PT;
   d.topo = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.per_instance = per_instance;
   make_pipe_desc(idx, sh_vs, SH_FS, &d);
}

/* 光栅化组用的管线：显式给视口个数、多边形模式、剔除模式、正面方向、采样数与采样位置。
 * 剔除哪一侧由 cull 决定，正面方向由 front_face 决定；三角形是正面还是背面按两者的组合算
 * （见 run_fill 的注释） */
static void
make_pipeline_raster(int idx, int sh_vs, int sh_gs, int sh_fs, uint32_t viewport_count, VkPolygonMode polygon,
                     VkCullModeFlags cull, VkFrontFace front_face, VkSampleCountFlagBits samples,
                     const VkPipelineSampleLocationsStateCreateInfoEXT *sample_locations, VkRenderPass rp)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   d.rp = rp;
   d.viewport_count = viewport_count;
   d.samples = samples;
   d.polygon = polygon;
   d.cull = cull;
   d.front_face = front_face;
   d.sample_locations = sample_locations;
   make_pipe_desc(idx, sh_vs, sh_fs, &d);
}

/* 细分管线：顶点段 + 控制段 + 域段（+ 可选的几何段、片元段），拓扑固定 PATCH_LIST。
 * patch_control_points 与补丁的控制点数一致：三角形域 3 个，四边形与等值线域 4 个。
 * polygon 为 POINT 时是点模式用例；discard 非 0 时关掉光栅化（细分加流输出用）。 */
static void
make_pipeline_tess(int idx, int sh_tcs, int sh_tes, int sh_gs, uint32_t patch_control_points, VkPolygonMode polygon,
                   int discard)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = polygon;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.discard = discard;
   d.layout = g.pl_tess;
   d.tess_tcs = sh_tcs;
   d.tess_tes = sh_tes;
   d.patch_control_points = patch_control_points;
   make_pipe_desc(idx, SH_TESS_VS, SH_FS, &d);
}

/* 绕向用例的管线：四边形域级别 1、开背面剔除、正面按逆时针判。sh_tes 是域着色器
 * （tess_quad.tese 声明 ccw，tess_quad_cw.tese 声明 cw）；lower_left 非 0 时域原点用
 * LOWER_LEFT。同一补丁下这两项各自决定三角形在屏幕上的绕向 */
static void
make_pipeline_tess_winding(int idx, int lower_left, int sh_tes)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = -1;
   d.topo = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_BACK_BIT;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_tess;
   d.tess_tcs = SH_TESS_TCS4;
   d.tess_tes = sh_tes;
   d.patch_control_points = TESS_QUAD_VTX;
   d.domain_lower_left = lower_left;
   make_pipe_desc(idx, SH_TESS_VS, SH_FS, &d);
}

/* 补丁控制点数用例的管线：四边形域、不看控制点的域着色器，patchControlPoints 取 nctl */
static void
make_pipeline_tess_size(int idx, int sh_tcs, uint32_t nctl)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = -1;
   d.topo = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_tess;
   d.tess_tcs = sh_tcs;
   d.tess_tes = SH_TESS_FIXED;
   d.patch_control_points = nctl;
   make_pipe_desc(idx, SH_TESS_VS, SH_FS, &d);
}

/* tess-instances-big 的管线：顶点段与控制段是 tess_big_vs 与 tess_big，域段用四边形域的
 * tess_quad.tese。其余状态与 P_TESS_QUAD 相同 */
static void
make_pipeline_tess_big(int idx)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = -1;
   d.topo = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_tess;
   d.tess_tcs = SH_TESS_BIG_TCS;
   d.tess_tes = SH_TESS_QUAD;
   d.patch_control_points = TESS_QUAD_VTX;
   make_pipe_desc(idx, SH_TESS_BIG_VS, SH_FS, &d);
}

/* 细分之后图元号两项的管线：三角形域、补丁 3 个控制点，级别在推常量里。
 * sh_gs < 0 是 tess-primid-fs：像素段自己读 gl_PrimitiveID，片元段用
 * tess_primid_fs；sh_gs >= 0 是 tess-primid-gs：几何段直通并把 gl_PrimitiveIDIn
 * 写成颜色，片元段用公共的 geom_fs 读颜色 varying。 */
static void
make_pipeline_tess_primid(int idx, int sh_gs, int sh_fs)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_tess;
   d.tess_tcs = SH_TESS_TCS;
   d.tess_tes = SH_TESS_PRIMID;
   d.patch_control_points = TESS_PATCH_VTX;
   make_pipe_desc(idx, SH_TESS_VS, sh_fs, &d);
}

/* gs-polymode-line 与 -point 的管线：几何段 gs_polymode，多边形模式 polygon，背面剔除、正面 CCW
 * （几何段的条带 A 在这一组合下是正面、条带 B 是背面）。tess 为 0 时顶点段 geom_vs 直接接几何段，
 * 拓扑是三角形列表；非 0 时是三角形域细分（tess_tesc 与 tess_tri，补丁 3 个控制点，级别在推常量里）
 * 之后接几何段 */
static void
make_pipeline_gs_polymode(int idx, VkPolygonMode polygon, int tess)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = SH_GS_POLYMODE;
   d.topo = tess ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = polygon;
   d.cull = VK_CULL_MODE_BACK_BIT;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   if (tess) {
      d.layout = g.pl_tess;
      d.tess_tcs = SH_TESS_TCS;
      d.tess_tes = SH_TESS_TRI;
      d.patch_control_points = TESS_PATCH_VTX;
   }
   make_pipe_desc(idx, tess ? SH_TESS_VS : SH_VS, SH_FS, &d);
}

/* gs-polymode-cw、-inv 与 -switch 的管线：顶点段 geom_vs 直接接几何段 sh_gs，三角形列表，
 * 多边形模式、剔除与正面方向由调用方给 */
static void
make_pipeline_gs_polymode_ex(int idx, int sh_gs, VkPolygonMode polygon, VkCullModeFlags cull,
                             VkFrontFace front_face)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = polygon;
   d.cull = cull;
   d.front_face = front_face;
   make_pipe_desc(idx, SH_VS, SH_FS, &d);
}

/* gs-polymode-flat、-adj 与 -xfb 的管线：多边形模式 LINE、不剔除、正面 CCW。sh_gs < 0 表示没有
 * 几何段；provoking 同 pipe_desc（0 不设、1 取第一个、2 取最后一个） */
static void
make_pipeline_polymode_line(int idx, int sh_vs, int sh_gs, int sh_fs, VkPrimitiveTopology topo, int provoking)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = topo;
   d.rp = g.rp;
   d.provoking = provoking;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_LINE;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   make_pipe_desc(idx, sh_vs, sh_fs, &d);
}

static void
bind_pipe(int idx)
{
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[idx]);
}

/* 计算管线：统计组的“计算调用”用它。与图形管线共用管线布局（没有描述符与推常量） */
static void
make_compute_pipeline(void)
{
   VkComputePipelineCreateInfo ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   ci.stage.module = g.sh[SH_STATSCS];
   ci.stage.pName = "main";
   ci.layout = g.pl;
   VK_TRY(vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &ci, NULL, &g.cpipe));
}

/* 开始录制：重置命令缓冲并重新开始；渲染通道由 begin_pass 打开（统计组要在渲染通道之前开始查询） */
static void
begin_recording(void)
{
   VK_TRY(vkResetCommandBuffer(g.cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(g.cmd, &bi));
}

/* 整幅画布的状态：视口与裁剪框、绑顶点缓冲。begin_pass 与多重采样的渲染通道共用 */
static void
set_canvas_state(void)
{
   VkViewport vpt;
   memset(&vpt, 0, sizeof(vpt));
   vpt.width = (float)CANVAS;
   vpt.height = (float)CANVAS;
   vpt.minDepth = 0.0f;
   vpt.maxDepth = 1.0f;
   vkCmdSetViewport(g.cmd, 0, 1, &vpt);
   VkRect2D sc;
   memset(&sc, 0, sizeof(sc));
   sc.extent.width = CANVAS;
   sc.extent.height = CANVAS;
   vkCmdSetScissor(g.cmd, 0, 1, &sc);

   const VkDeviceSize off = 0;
   vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.buf[BUF_VERTEX], &off);
}

/* 打开渲染通道：设视口与裁剪框（整幅画布）、清屏、绑顶点缓冲 */
static void
begin_pass(int fb_index)
{
   VkClearValue cv;
   memset(&cv, 0, sizeof(cv));
   cv.color.float32[0] = (float)CLEAR_RGBA[0] / 255.0f;
   cv.color.float32[1] = (float)CLEAR_RGBA[1] / 255.0f;
   cv.color.float32[2] = (float)CLEAR_RGBA[2] / 255.0f;
   cv.color.float32[3] = 1.0f;
   VkRenderPassBeginInfo rbi;
   memset(&rbi, 0, sizeof(rbi));
   rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rbi.renderPass = g.rp;
   rbi.framebuffer = g.fb[fb_index];
   rbi.renderArea.offset.x = 0;
   rbi.renderArea.offset.y = 0;
   rbi.renderArea.extent.width = CANVAS;
   rbi.renderArea.extent.height = CANVAS;
   rbi.clearValueCount = 1;
   rbi.pClearValues = &cv;
   vkCmdBeginRenderPass(g.cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);

   set_canvas_state();
}

/* 开始一次渲染：录制 + 渲染通道。用于不需要在渲染通道外发命令的组 */
static void
begin_render(int fb_index)
{
   begin_recording();
   begin_pass(fb_index);
}

/* 深度夹取项：颜色附件用 IMG_SINGLE（读回仍走既有的那条路），另加一张 D32_SFLOAT 的深度附件，
 * 渲染通道把深度清成 1.0、最终布局停在 DEPTH_STENCIL_ATTACHMENT_OPTIMAL。 */
static void
make_depth_target(void)
{
   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_D32_SFLOAT;
   ici.extent.width = CANVAS;
   ici.extent.height = CANVAS;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, &g.img[IMG_DEPTH]));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(g.dev, g.img[IMG_DEPTH], &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no DEVICE_LOCAL memory type for the depth image");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.imem[IMG_DEPTH]));
   VK_TRY(vkBindImageMemory(g.dev, g.img[IMG_DEPTH], g.imem[IMG_DEPTH], 0));
   VkImageViewCreateInfo vci;
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = g.img[IMG_DEPTH];
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = VK_FORMAT_D32_SFLOAT;
   vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = 1;
   VK_TRY(vkCreateImageView(g.dev, &vci, NULL, &g.view[IMG_DEPTH]));

   VkAttachmentDescription att[2];
   memset(att, 0, sizeof(att));
   att[0].format = VK_FORMAT_R8G8B8A8_UNORM;
   att[0].samples = VK_SAMPLE_COUNT_1_BIT;
   att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   att[1].format = VK_FORMAT_D32_SFLOAT;
   att[1].samples = VK_SAMPLE_COUNT_1_BIT;
   att[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
   VkAttachmentReference cref, dref;
   memset(&cref, 0, sizeof(cref));
   cref.attachment = 0;
   cref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   memset(&dref, 0, sizeof(dref));
   dref.attachment = 1;
   dref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sp;
   memset(&sp, 0, sizeof(sp));
   sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sp.colorAttachmentCount = 1;
   sp.pColorAttachments = &cref;
   sp.pDepthStencilAttachment = &dref;
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = VK_SUBPASS_EXTERNAL;
   dep.dstSubpass = 0;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
   dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
   VkRenderPassCreateInfo rpci;
   memset(&rpci, 0, sizeof(rpci));
   rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   rpci.attachmentCount = 2;
   rpci.pAttachments = att;
   rpci.subpassCount = 1;
   rpci.pSubpasses = &sp;
   rpci.dependencyCount = 1;
   rpci.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &rpci, NULL, &g.rp_depth));

   const VkImageView atts[2] = {g.view[IMG_SINGLE], g.view[IMG_DEPTH]};
   VkFramebufferCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fci.renderPass = g.rp_depth;
   fci.attachmentCount = 2;
   fci.pAttachments = atts;
   fci.width = CANVAS;
   fci.height = CANVAS;
   fci.layers = 1;
   VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &g.fb[FB_DEPTH]));
}

/* 打开带深度附件的渲染通道（颜色清屏色、深度清 1.0），视口与裁剪框先按整幅设，用到的项自己再改 */
static void
begin_pass_depth(void)
{
   VkClearValue cv[2];
   memset(cv, 0, sizeof(cv));
   cv[0].color.float32[0] = (float)CLEAR_RGBA[0] / 255.0f;
   cv[0].color.float32[1] = (float)CLEAR_RGBA[1] / 255.0f;
   cv[0].color.float32[2] = (float)CLEAR_RGBA[2] / 255.0f;
   cv[0].color.float32[3] = 1.0f;
   cv[1].depthStencil.depth = 1.0f;
   cv[1].depthStencil.stencil = 0u;
   VkRenderPassBeginInfo rbi;
   memset(&rbi, 0, sizeof(rbi));
   rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rbi.renderPass = g.rp_depth;
   rbi.framebuffer = g.fb[FB_DEPTH];
   rbi.renderArea.offset.x = 0;
   rbi.renderArea.offset.y = 0;
   rbi.renderArea.extent.width = CANVAS;
   rbi.renderArea.extent.height = CANVAS;
   rbi.clearValueCount = 2;
   rbi.pClearValues = cv;
   vkCmdBeginRenderPass(g.cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);

   set_canvas_state();
}


/* 毫秒计时：QueryPerformanceCounter，不用 GetTickCount64（后者 15.6 ms 一格） */
static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER t;
   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t);
   return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* 结束录制、提交并等 fence。返回提交到 fence 信号的毫秒数。统计组不读回图像，直接用它 */
static double
submit_and_wait(const char *test)
{
   VK_TRY(vkEndCommandBuffer(g.cmd));

   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   VK_TRY(vkResetFences(g.dev, 1, &g.fence));
   const double t0 = now_ms();
   VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
   const VkResult r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   const double ms = now_ms() - t0;
   if (r == VK_TIMEOUT) {
      printf("TIMEOUT: test '%s': fence not signaled after %.0f ms (vkGetFenceStatus -> %s); exiting without cleanup\n",
             test, (double)g.timeout_ns / 1e6, vk_result_str(vkGetFenceStatus(g.dev, g.fence)));
      g.fail++;
      finish(EXIT_TIMEOUT);
      fflush(stdout);
      TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   }
   if (r != VK_SUCCESS)
      fail_vk("vkWaitForFences", r);
   VK_TRY(vkQueueWaitIdle(g.queue));
   invalidate_mem(BUF_READBACK);
   invalidate_mem(BUF_QUERY);
   if (g.have_xfb) {
      for (int i = BUF_XFB0; i <= BUF_XFB3; i++)
         invalidate_mem(i);
      invalidate_mem(BUF_XFBC);
   }
   /* 有副作用组的两个存储缓冲由着色器写，读回前同样要让缓存失效 */
   if (g.buf[BUF_SFX_STORE] != VK_NULL_HANDLE) {
      invalidate_mem(BUF_SFX_STORE);
      invalidate_mem(BUF_SFX_CNT);
   }
   return ms;
}

/* 结束渲染：读回 layers 层（每层 64×64×4 字节，依次排在读回缓冲里），等待提交完成。返回毫秒。 */
static double
end_render_and_wait(int img_index, uint32_t layers, const char *test)
{
   vkCmdEndRenderPass(g.cmd);
   VkImageMemoryBarrier b;
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = g.img[img_index];
   b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   b.subresourceRange.levelCount = 1;
   b.subresourceRange.layerCount = layers;
   vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                        NULL, 0, NULL, 1, &b);

   VkBufferImageCopy region;
   memset(&region, 0, sizeof(region));
   region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   region.imageSubresource.layerCount = 1;
   region.imageExtent.width = CANVAS;
   region.imageExtent.height = CANVAS;
   region.imageExtent.depth = 1;
   for (uint32_t l = 0; l < layers; l++) {
      region.bufferOffset = (VkDeviceSize)l * CANVAS * CANVAS * 4u;
      region.imageSubresource.baseArrayLayer = l;
      vkCmdCopyImageToBuffer(g.cmd, g.img[img_index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.buf[BUF_READBACK], 1,
                             &region);
   }
   return submit_and_wait(test);
}

static void
report(const char *test, uint32_t bad, double ms)
{
   if (bad == 0) {
      g.pass++;
      printf("TEST %-18s PASS  (%ux%u, submit+wait %.3f ms)\n", test, CANVAS, CANVAS, ms);
   } else {
      g.fail++;
      printf("TEST %-18s FAIL  (%u pixel(s) wrong, submit+wait %.3f ms)\n", test, bad, ms);
   }
   /* 标准输出经管道时是全缓冲，abort() 不刷新缓冲：每判完一项即刷新，进程中途结束时已判完的项都在输出里 */
   fflush(stdout);
}

/* skip_testf 经这里打印，同样在 TEST 行之后刷新 */
static void
skip_test(const char *test, const char *why)
{
   g.skip++;
   printf("TEST %-18s SKIP  (%s)\n", test, why);
   fflush(stdout);
}

/* 跳过原因是带取值的格式串时用：拒绝的是哪个字段、取值是多少，直接写在 SKIP 行里。
 * 缓冲按最长的原因留足（raster-vport-depthclamp 列四个字段约 290 字节），截断会让判据认不出整句 */
static void
skip_testf(const char *test, const char *fmt, ...)
{
   char why[512];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(why, sizeof(why), fmt, ap);
   va_end(ap);
   skip_test(test, why);
}

/* VkSampleCountFlagBits 的取值写成头文件里的名字：跳过原因里写 16 而不是 0x10 */
static const char *
sample_count_str(uint32_t n)
{
   switch (n) {
   case 1: return "VK_SAMPLE_COUNT_1_BIT";
   case 2: return "VK_SAMPLE_COUNT_2_BIT";
   case 4: return "VK_SAMPLE_COUNT_4_BIT";
   case 8: return "VK_SAMPLE_COUNT_8_BIT";
   case 16: return "VK_SAMPLE_COUNT_16_BIT";
   case 32: return "VK_SAMPLE_COUNT_32_BIT";
   case 64: return "VK_SAMPLE_COUNT_64_BIT";
   }
   return "an unknown sample count";
}

/* ------------------------------------------------------------------------------------------------------------------
 * 各组
 * ------------------------------------------------------------------------------------------------------------------ */
/* 静态形状：三角形（中位三角形）、矩形（包围盒内缩 25%）、线（水平中线）各画 1 个 */
static void
run_static(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   sh_medial(&sh[n++], 4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 4.0f, 60.0f, 4.0f, 60.0f, 28.0f, GREEN_RGBA);
   sh_bbox_quad(&sh[n++], 36.0f, 4.0f, 60.0f, 4.0f, 60.0f, 28.0f, 0.25f, 0.0f, GREEN_RGBA);
   vtx_tri(4.0f, 36.0f, 60.0f, 36.0f, 60.0f, 61.0f, BLUE_RGBA);
   /* 线的位置只判存在（verify_line），逐像素比对把它附近 3 行排除（高度 2 的方块内没有"内部"像素） */
   sh_rect(&sh[n++], 18.0f, 47.0f, 46.0f, 49.0f, CLEAR_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_TRI3);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   bind_pipe(P_QUAD);
   vkCmdDraw(g.cmd, 3, 1, 3, 0);
   bind_pipe(P_LINE);
   vkCmdDraw(g.cmd, 3, 1, 6, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-static");
   uint32_t bad = verify_image("gs-static", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   bad += verify_line("gs-static", (const uint8_t *)g.map[BUF_READBACK], 18.0f, 46.0f, 48.5f, BLUE_RGBA);
   report("gs-static", bad, ms);
}

/* 动态形状：4 个图元，输出顶点数 1、2、3、4 */
static void
run_dynamic(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   for (int k = 0; k < 4; k++) {
      const float x0 = 2.0f + (float)k * 15.0f;
      const uint8_t *col = k == 2 ? CYAN_RGBA : (k == 3 ? ORANGE_RGBA : YELLOW_RGBA);
      vtx_tri(x0, 8.0f, x0 + 12.0f, 8.0f, x0 + 12.0f, 56.0f, col);
      const float lox = x0 + 12.0f * 0.2f, loy = 8.0f + 48.0f * 0.2f;
      const float hix = x0 + 12.0f - 12.0f * 0.2f, hiy = 56.0f - 48.0f * 0.2f;
      if (k == 2) /* 3 个顶点：三角形 (lo, (hi.x, lo.y), (lo.x, hi.y)) */
         sh_tri(&sh[n++], lox, loy, hix, loy, lox, hiy, col);
      else if (k == 3) /* 4 个顶点：矩形 */
         sh_rect(&sh[n++], lox, loy, hix, hiy, col);
      /* k = 0、1：1 个与 2 个顶点构不成图元，期望是清屏色 */
   }
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_DYN);
   vkCmdDraw(g.cmd, 12, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-dynamic");
   const uint32_t bad = verify_image("gs-dynamic", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-dynamic", bad, ms);
}

/* 实例化：2 个实例，第二个实例的输出右移 16 像素 */
static void
run_instanced(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_tri(6.0f, 20.0f, 30.0f, 20.0f, 30.0f, 44.0f, MAGENTA_RGBA);
   sh_bbox_quad(&sh[n++], 6.0f, 20.0f, 30.0f, 20.0f, 30.0f, 44.0f, 0.25f, 0.0f, MAGENTA_RGBA);
   sh_bbox_quad(&sh[n++], 6.0f, 20.0f, 30.0f, 20.0f, 30.0f, 44.0f, 0.25f, 16.0f, MAGENTA_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_QUAD);
   vkCmdDraw(g.cmd, 3, 2, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-instanced");
   const uint32_t bad = verify_image("gs-instanced", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-instanced", bad, ms);
}

/* 实例化的点列表，逐实例属性：1 个顶点、2 个实例。顶点缓冲按实例取，第 i 个实例取第 i 项的位置与
 * 颜色，几何段把点扩成 12×12 的方块。取错项时两个实例叠在同一处，另一个方块的位置是清屏色 */
static void
run_inst_attr(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_add(16.0f, 20.0f, RED_RGBA);
   sh_rect(&sh[n++], 10.0f, 14.0f, 22.0f, 26.0f, RED_RGBA);
   vtx_add(44.0f, 40.0f, GREEN_RGBA);
   sh_rect(&sh[n++], 38.0f, 34.0f, 50.0f, 46.0f, GREEN_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_INST_ATTR);
   vkCmdDraw(g.cmd, 1, 2, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-inst-attr");
   const uint32_t bad = verify_image("gs-inst-attr", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-inst-attr", bad, ms);
}

/* gs-inst-attr 的对照：同样 1 个顶点的点列表、2 个实例、同一个几何段，位置取自逐顶点属性，顶点段按
 * gl_InstanceIndex 右移 16 像素（geom_vs）。这一项过而 gs-inst-attr 不过，问题在逐实例属性的取数 */
static void
run_inst_points(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_add(16.0f, 44.0f, BLUE_RGBA);
   sh_rect(&sh[n++], 10.0f, 38.0f, 22.0f, 50.0f, BLUE_RGBA);
   sh_rect(&sh[n++], 26.0f, 38.0f, 38.0f, 50.0f, BLUE_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_INST_PTS);
   vkCmdDraw(g.cmd, 1, 2, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-inst-points");
   const uint32_t bad = verify_image("gs-inst-points", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-inst-points", bad, ms);
}

/* 带索引与图元重启：UINT16 三角形条带（中间有重启值）+ UINT32 三角形列表 */
static void
run_indexed_restart(void)
{
   static const uint16_t idx16[9] = {0, 1, 2, 3, 0xFFFF, 4, 5, 6, 7};
   static const uint32_t idx32[6] = {8, 9, 10, 11, 12, 13};
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   /* 条带 A：左上四边形的两个三角形 */
   vtx_add(6.0f, 6.0f, RED_RGBA);
   vtx_add(26.0f, 6.0f, RED_RGBA);
   vtx_add(6.0f, 20.0f, RED_RGBA);
   vtx_add(26.0f, 20.0f, RED_RGBA);
   sh_medial(&sh[n++], 6.0f, 6.0f, 26.0f, 6.0f, 6.0f, 20.0f, RED_RGBA);
   sh_medial(&sh[n++], 26.0f, 6.0f, 26.0f, 20.0f, 6.0f, 20.0f, RED_RGBA);
   /* 条带 B：右下四边形的两个三角形 */
   vtx_add(38.0f, 42.0f, GREEN_RGBA);
   vtx_add(58.0f, 42.0f, GREEN_RGBA);
   vtx_add(38.0f, 56.0f, GREEN_RGBA);
   vtx_add(58.0f, 56.0f, GREEN_RGBA);
   sh_medial(&sh[n++], 38.0f, 42.0f, 58.0f, 42.0f, 38.0f, 56.0f, GREEN_RGBA);
   sh_medial(&sh[n++], 58.0f, 42.0f, 58.0f, 56.0f, 38.0f, 56.0f, GREEN_RGBA);
   /* 列表 C：左下两个三角形拼成矩形 */
   vtx_tri(6.0f, 42.0f, 26.0f, 42.0f, 26.0f, 56.0f, BLUE_RGBA);
   sh_medial(&sh[n++], 6.0f, 42.0f, 26.0f, 42.0f, 26.0f, 56.0f, BLUE_RGBA);
   vtx_tri(6.0f, 42.0f, 26.0f, 56.0f, 6.0f, 56.0f, CYAN_RGBA);
   sh_medial(&sh[n++], 6.0f, 42.0f, 26.0f, 56.0f, 6.0f, 56.0f, CYAN_RGBA);
   vtx_upload();
   memcpy(g.map[BUF_IDX16], idx16, sizeof(idx16));
   flush_mem(BUF_IDX16);
   memcpy(g.map[BUF_IDX32], idx32, sizeof(idx32));
   flush_mem(BUF_IDX32);

   begin_render(FB_SINGLE);
   bind_pipe(P_STRIP);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX16], 0, VK_INDEX_TYPE_UINT16);
   vkCmdDrawIndexed(g.cmd, 9, 1, 0, 0, 0);
   bind_pipe(P_TRI3);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX32], 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexed(g.cmd, 6, 1, 0, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-indexed-restart");
   const uint32_t bad = verify_image("gs-indexed-restart", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-indexed-restart", bad, ms);
}

/* 四种邻接拓扑各 1 个图元 */
static void
run_adjacency(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   /* 线列表带邻接：线段 (10,18)-(24,18)，两端各 1 个邻接顶点 */
   vtx_add(6.0f, 10.0f, RED_RGBA);
   vtx_add(10.0f, 18.0f, RED_RGBA);
   vtx_add(24.0f, 18.0f, RED_RGBA);
   vtx_add(28.0f, 10.0f, RED_RGBA);
   sh_rect(&sh[n++], 10.0f, 15.0f, 24.0f, 21.0f, RED_RGBA);
   /* 三角形列表带邻接：真三角形 (38,10)(58,10)(58,26)，其余是邻接顶点 */
   vtx_add(38.0f, 10.0f, GREEN_RGBA);
   vtx_add(30.0f, 4.0f, GREEN_RGBA);
   vtx_add(58.0f, 10.0f, GREEN_RGBA);
   vtx_add(62.0f, 18.0f, GREEN_RGBA);
   vtx_add(58.0f, 26.0f, GREEN_RGBA);
   vtx_add(34.0f, 32.0f, GREEN_RGBA);
   sh_tri(&sh[n++], 38.0f, 10.0f, 58.0f, 10.0f, 58.0f, 26.0f, GREEN_RGBA);
   /* 线条带带邻接：4 个顶点，线段 (10,40)-(24,40) */
   vtx_add(6.0f, 48.0f, BLUE_RGBA);
   vtx_add(10.0f, 40.0f, BLUE_RGBA);
   vtx_add(24.0f, 40.0f, BLUE_RGBA);
   vtx_add(28.0f, 48.0f, BLUE_RGBA);
   sh_rect(&sh[n++], 10.0f, 37.0f, 24.0f, 43.0f, BLUE_RGBA);
   /* 三角形条带带邻接：6 个顶点，真三角形 (38,48)(58,48)(58,60) */
   vtx_add(38.0f, 48.0f, YELLOW_RGBA);
   vtx_add(30.0f, 44.0f, YELLOW_RGBA);
   vtx_add(58.0f, 48.0f, YELLOW_RGBA);
   vtx_add(62.0f, 54.0f, YELLOW_RGBA);
   vtx_add(58.0f, 60.0f, YELLOW_RGBA);
   vtx_add(34.0f, 62.0f, YELLOW_RGBA);
   sh_tri(&sh[n++], 38.0f, 48.0f, 58.0f, 48.0f, 58.0f, 60.0f, YELLOW_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_ADJL);
   vkCmdDraw(g.cmd, 4, 1, 0, 0);
   bind_pipe(P_ADJT);
   vkCmdDraw(g.cmd, 6, 1, 4, 0);
   bind_pipe(P_ADJLS);
   vkCmdDraw(g.cmd, 4, 1, 10, 0);
   bind_pipe(P_ADJTS);
   vkCmdDraw(g.cmd, 6, 1, 14, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-adjacency");
   const uint32_t bad = verify_image("gs-adjacency", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-adjacency", bad, ms);
}

/* 间接绘制：vkCmdDrawIndirect 与 vkCmdDrawIndexedIndirect 各 1 个图元 */
static void
run_indirect(void)
{
   static const uint32_t idx32[3] = {0, 1, 2};
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   sh_bbox_quad(&sh[n++], 8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, 0.25f, 0.0f, RED_RGBA);
   vtx_tri(36.0f, 8.0f, 56.0f, 8.0f, 56.0f, 28.0f, GREEN_RGBA);
   sh_bbox_quad(&sh[n++], 36.0f, 8.0f, 56.0f, 8.0f, 56.0f, 28.0f, 0.25f, 0.0f, GREEN_RGBA);
   vtx_upload();
   memcpy(g.map[BUF_IDX32], idx32, sizeof(idx32));
   flush_mem(BUF_IDX32);

   VkDrawIndirectCommand *di = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   memset(di, 0, 2u * sizeof(VkDrawIndirectCommand));
   di[0].vertexCount = 3;
   di[0].instanceCount = 1;
   di[0].firstVertex = 0;
   di[0].firstInstance = 0;
   VkDrawIndexedIndirectCommand *dii = (VkDrawIndexedIndirectCommand *)(di + 1);
   dii->indexCount = 3;
   dii->instanceCount = 1;
   dii->firstIndex = 0;
   dii->vertexOffset = 3;
   dii->firstInstance = 0;
   flush_mem(BUF_INDIRECT);

   begin_render(FB_SINGLE);
   bind_pipe(P_QUAD);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX32], 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexedIndirect(g.cmd, g.buf[BUF_INDIRECT], sizeof(VkDrawIndirectCommand), 1,
                            sizeof(VkDrawIndexedIndirectCommand));
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-indirect");
   const uint32_t bad = verify_image("gs-indirect", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-indirect", bad, ms);
}

/* 间接绘制的起始实例：firstInstance 为 1，顶点段把 gl_InstanceIndex 的 0.5 NDC
 * （16 像素）加进位置，几何段取三条边的中点，所以期望的中位三角形整体右移 16 像素。
 * 驱动不读命令的第 4 个字时实例号按 0 取，三角形画在左移 16 像素的位置。 */
static void
run_indirect_first_instance(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   /* 三角形 (8,8)(28,8)(28,28) 先右移 16 像素成 (24,8)(44,8)(44,28)，三条边的中点
    * 是 (34,8)(44,18)(34,18)。 */
   /* 第一笔：非索引命令的第 4 字是 firstInstance = 1，中位三角形在左。 */
   sh_tri(&sh[n++], 34.0f, 8.0f, 44.0f, 18.0f, 34.0f, 18.0f, RED_RGBA);
   /* 第二笔：带索引命令的第 5 字是 firstInstance = 2（实例号右移 32 像素），
    * 中位三角形在右；顶点缓冲同一份，索引 {0,1,2}。 */
   sh_tri(&sh[n++], 50.0f, 8.0f, 60.0f, 18.0f, 50.0f, 18.0f, RED_RGBA);
   vtx_upload();

   static const uint32_t idx32[3] = {0, 1, 2};
   memcpy(g.map[BUF_IDX32], idx32, sizeof(idx32));
   flush_mem(BUF_IDX32);

   VkDrawIndirectCommand *di = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   memset(di, 0, sizeof(VkDrawIndirectCommand) + sizeof(VkDrawIndexedIndirectCommand));
   di->vertexCount = 3;
   di->instanceCount = 1;
   di->firstVertex = 0;
   di->firstInstance = 1;
   VkDrawIndexedIndirectCommand *dii = (VkDrawIndexedIndirectCommand *)(di + 1);
   dii->indexCount = 3;
   dii->instanceCount = 1;
   dii->firstIndex = 0;
   dii->vertexOffset = 0;
   dii->firstInstance = 2;
   flush_mem(BUF_INDIRECT);

   begin_render(FB_SINGLE);
   bind_pipe(P_TRI3);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX32], 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexedIndirect(g.cmd, g.buf[BUF_INDIRECT], sizeof(VkDrawIndirectCommand),
                            1, sizeof(VkDrawIndexedIndirectCommand));
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-indirect-inst");
   const uint32_t bad = verify_image("gs-indirect-inst",
                                     (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-indirect-inst", bad, ms);
}

/* 带计数的间接绘制：计数是 1，第二个 VkDrawIndexedIndirectCommand 必须跳过 */
static void
run_indirect_count(void)
{
   static const uint32_t idx32[6] = {0, 1, 2, 3, 4, 5};
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   vtx_tri(8.0f, 36.0f, 28.0f, 36.0f, 28.0f, 56.0f, BLUE_RGBA);
   sh_bbox_quad(&sh[n++], 8.0f, 36.0f, 28.0f, 36.0f, 28.0f, 56.0f, 0.25f, 0.0f, BLUE_RGBA);
   vtx_tri(36.0f, 36.0f, 56.0f, 36.0f, 56.0f, 56.0f, CYAN_RGBA);
   vtx_upload();
   memcpy(g.map[BUF_IDX32], idx32, sizeof(idx32));
   flush_mem(BUF_IDX32);

   VkDrawIndexedIndirectCommand *dii = (VkDrawIndexedIndirectCommand *)g.map[BUF_INDIRECT];
   memset(dii, 0, 2u * sizeof(VkDrawIndexedIndirectCommand));
   dii[0].indexCount = 3;
   dii[0].instanceCount = 1;
   dii[0].vertexOffset = 0;
   dii[1].indexCount = 3;
   dii[1].instanceCount = 1;
   dii[1].vertexOffset = 3;
   flush_mem(BUF_INDIRECT);
   *(uint32_t *)g.map[BUF_COUNT] = 1; /* 只画第一个 */
   flush_mem(BUF_COUNT);

   begin_render(FB_SINGLE);
   bind_pipe(P_QUAD);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX32], 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexedIndirectCountKHR(g.cmd, g.buf[BUF_INDIRECT], 0, g.buf[BUF_COUNT], 0, 2,
                                    sizeof(VkDrawIndexedIndirectCommand));
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-indirect-count");
   const uint32_t bad = verify_image("gs-indirect-count", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-indirect-count", bad, ms);
}

/* 写层号：4 个图元写 4 层，每层只有本层的图元 */
static void
run_layer(void)
{
   static const uint8_t *const cols[LAYERS] = {RED_RGBA, GREEN_RGBA, BLUE_RGBA, YELLOW_RGBA};
   vtx_reset();
   for (uint32_t l = 0; l < LAYERS; l++)
      vtx_tri(16.0f, 16.0f, 48.0f, 16.0f, 48.0f, 48.0f, cols[l]);
   vtx_upload();

   begin_render(FB_LAYERED);
   bind_pipe(P_LAYER);
   vkCmdDraw(g.cmd, 3u * LAYERS, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_LAYERED, LAYERS, "gs-layer");

   uint32_t bad = 0;
   for (uint32_t l = 0; l < LAYERS; l++) {
      shape_t sh;
      /* 与 gs_layer 相同：包围盒内缩 25% 的右下半个三角形 */
      sh_tri(&sh, 24.0f, 24.0f, 40.0f, 24.0f, 40.0f, 40.0f, cols[l]);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK] + (size_t)l * CANVAS * CANVAS * 4u;
      char name[32];
      snprintf(name, sizeof(name), "gs-layer[%u]", l);
      bad += verify_image(name, img, &sh, 1);
   }
   report("gs-layer", bad, ms);
}

/* 写点大小：每个输入三角形 1 个点，点大小 8 像素 */
static void
run_points(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   vtx_reset();
   /* 重心落在像素中心 (16,12)、(44,12)、(16,40)；点大小 8 → 7×7 像素 */
   vtx_tri(8.0f, 8.0f, 20.0f, 8.0f, 20.0f, 20.0f, RED_RGBA);
   sh_rect(&sh[n++], 13.0f, 9.0f, 20.0f, 16.0f, RED_RGBA);
   vtx_tri(36.0f, 8.0f, 48.0f, 8.0f, 48.0f, 20.0f, GREEN_RGBA);
   sh_rect(&sh[n++], 41.0f, 9.0f, 48.0f, 16.0f, GREEN_RGBA);
   vtx_tri(8.0f, 36.0f, 20.0f, 36.0f, 20.0f, 48.0f, BLUE_RGBA);
   sh_rect(&sh[n++], 13.0f, 37.0f, 20.0f, 44.0f, BLUE_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_POINTS);
   vkCmdDraw(g.cmd, 9, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "gs-points");
   const uint32_t bad = verify_image("gs-points", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   report("gs-points", bad, ms);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 变换反馈（-xfb）
 * ------------------------------------------------------------------------------------------------------------------ */
static int
feq(float a, float b)
{
   return fabsf(a - b) < 1e-6f;
}

/* 四个流输出缓冲填哨兵值、计数缓冲清零：没被写过的顶点位置仍是哨兵，用来判"没写" */
static void
xfb_clear(void)
{
   for (int i = BUF_XFB0; i <= BUF_XFB3; i++) {
      float *p = (float *)g.map[i];
      for (uint32_t k = 0; k < XFB_BYTES / sizeof(float); k++)
         p[k] = XFB_SENTINEL;
      flush_mem(i);
   }
   {
      float *p = (float *)g.map[BUF_XFB_STRIDE];
      for (uint32_t k = 0; k < XFB_STRIDE_BYTES / sizeof(float); k++)
         p[k] = XFB_SENTINEL;
      flush_mem(BUF_XFB_STRIDE);
   }
   memset(g.map[BUF_XFBC], 0, 256);
   flush_mem(BUF_XFBC);
}

/* 四个计数缓冲各是一个 uint32、间隔 16 字节。计数缓冲按 transform feedback buffer（XfbBuffer）绑定，
 * 序号是绑定号，不是流号：同一个流可以绑多个缓冲，各有各的计数 */
static void
xfb_counters(uint32_t b0, uint32_t b1, uint32_t b2, uint32_t b3)
{
   uint32_t *c = (uint32_t *)g.map[BUF_XFBC];
   c[0] = b0;
   c[4] = b1;
   c[8] = b2;
   c[12] = b3;
   flush_mem(BUF_XFBC);
}

static uint32_t
xfb_counter(uint32_t buffer)
{
   invalidate_mem(BUF_XFBC);
   return ((const uint32_t *)g.map[BUF_XFBC])[buffer * 4u];
}

/* 绑 nbuf 个流输出缓冲；size0 非 0 时 0 号缓冲只绑这么多字节（溢出截断组用） */
static void
xfb_bind(uint32_t nbuf, VkDeviceSize size0)
{
   VkBuffer bufs[XFB_STREAMS];
   VkDeviceSize offs[XFB_STREAMS], sizes[XFB_STREAMS];
   for (uint32_t i = 0; i < nbuf; i++) {
      bufs[i] = g.buf[BUF_XFB0 + i];
      offs[i] = 0;
      sizes[i] = i == 0 && size0 != 0 ? size0 : (VkDeviceSize)XFB_BYTES;
   }
   vkCmdBindTransformFeedbackBuffersEXT(g.cmd, 0, nbuf, bufs, offs, sizes);
}

/* 开始流输出：ncounters > 0 时给前 ncounters 个 XfbBuffer 绑计数缓冲（可变数量），
 * 0 时只受缓冲大小限制（固定数量） */
static void
xfb_begin(uint32_t ncounters)
{
   VkBuffer cb[XFB_STREAMS];
   VkDeviceSize co[XFB_STREAMS];
   for (uint32_t i = 0; i < ncounters; i++) {
      cb[i] = g.buf[BUF_XFBC];
      co[i] = (VkDeviceSize)i * 16u;
   }
   if (ncounters == 0)
      vkCmdBeginTransformFeedbackEXT(g.cmd, 0, 0, NULL, NULL);
   else
      vkCmdBeginTransformFeedbackEXT(g.cmd, 0, ncounters, cb, co);
}

static void
xfb_end(uint32_t ncounters)
{
   VkBuffer cb[XFB_STREAMS];
   VkDeviceSize co[XFB_STREAMS];
   for (uint32_t i = 0; i < ncounters; i++) {
      cb[i] = g.buf[BUF_XFBC];
      co[i] = (VkDeviceSize)i * 16u;
   }
   if (ncounters == 0)
      vkCmdEndTransformFeedbackEXT(g.cmd, 0, 0, NULL, NULL);
   else
      vkCmdEndTransformFeedbackEXT(g.cmd, 0, ncounters, cb, co);
}

/* 上一次 End 写的计数、下一次 Begin 要读：两者之间要一次计数缓冲的写→读依赖 */
static void
xfb_counter_barrier(void)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT;
   mb.dstAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT;
   vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT,
                        VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void
xfb_pool(VkQueryPool *pool, uint32_t count)
{
   VkQueryPoolCreateInfo qi;
   memset(&qi, 0, sizeof(qi));
   qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qi.queryType = VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT;
   qi.queryCount = count;
   VK_TRY(vkCreateQueryPool(g.dev, &qi, NULL, pool));
}

/* 每个流输出查询给两个 uint64：写入的图元数、需要的图元数 */
static void
xfb_query(VkQueryPool pool, uint32_t count, uint64_t *written, uint64_t *needed)
{
   memset(g.map[BUF_QUERY], 0, 1024);
   VK_TRY(vkGetQueryPoolResults(g.dev, pool, 0, count, (size_t)count * 16u, g.map[BUF_QUERY], 16u,
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
   const uint64_t *r = (const uint64_t *)g.map[BUF_QUERY];
   for (uint32_t i = 0; i < count; i++) {
      written[i] = r[i * 2u];
      needed[i] = r[i * 2u + 1u];
   }
}

/* 逐顶点核对一个流输出缓冲。full 非 0：同一个缓冲里还有颜色（跨度 32 字节） */
static uint32_t
xfb_check(const char *test, uint32_t stream, int buf, uint32_t stride, uint32_t nvtx, int full)
{
   const float *p = (const float *)g.map[buf];
   uint32_t bad = 0;
   for (uint32_t i = 0; i < nvtx; i++) {
      const float *v = &g.vtx[i * 5u];
      const float *got = p + (size_t)i * (stride / 4u);
      int ok = feq(got[0], v[0]) && feq(got[1], v[1]) && feq(got[2], 0.0f) && feq(got[3], 1.0f);
      if (full)
         ok = ok && feq(got[4], v[2]) && feq(got[5], v[3]) && feq(got[6], v[4]) && feq(got[7], 1.0f);
      if (!ok) {
         if (bad < MAX_REPORT)
            printf("    %s: stream %u vertex %u: got %.3f,%.3f + %.3f,%.3f,%.3f, want %.3f,%.3f + %.3f,%.3f,%.3f\n",
                   test, stream, i, got[0], got[1], got[4], got[5], got[6], v[0], v[1], v[2], v[3], v[4]);
         bad++;
      }
   }
   return bad;
}

/* 第 from～to-1 个顶点槽没写过：缓冲里还是哨兵值 */
static uint32_t
xfb_check_untouched(const char *test, uint32_t stream, int buf, uint32_t stride, uint32_t from, uint32_t to)
{
   const float *p = (const float *)g.map[buf];
   uint32_t bad = 0;
   for (uint32_t i = from; i < to; i++) {
      if (p[(size_t)i * (stride / 4u)] != XFB_SENTINEL) {
         if (bad < MAX_REPORT)
            printf("    %s: stream %u vertex %u was written but should not be\n", test, stream, i);
         bad++;
      }
   }
   return bad;
}

/* 颜色写进 1 号缓冲的组（xfb_gs）用：期望整块颜色 */
static uint32_t
xfb_check_color(const char *test, uint32_t stream, int buf, uint32_t stride, uint32_t nvtx, const float *rgba)
{
   const float *p = (const float *)g.map[buf];
   uint32_t bad = 0;
   for (uint32_t i = 0; i < nvtx; i++) {
      const float *got = p + (size_t)i * (stride / 4u);
      if (!feq(got[0], rgba[0]) || !feq(got[1], rgba[1]) || !feq(got[2], rgba[2]) || !feq(got[3], rgba[3])) {
         if (bad < MAX_REPORT)
            printf("    %s: stream %u vertex %u: got %.3f,%.3f,%.3f,%.3f want %.3f,%.3f,%.3f,%.3f\n", test, stream, i,
                   got[0], got[1], got[2], got[3], rgba[0], rgba[1], rgba[2], rgba[3]);
         bad++;
      }
   }
   return bad;
}

/* 流输出组的公共开头：开渲染通道、重置查询池、绑管线（流输出期间不能绑管线）、绑缓冲、开始流输出。
 * ncounters 是绑计数缓冲的 XfbBuffer 个数。
 * 规范要求 vkCmdBeginTransformFeedbackEXT 在渲染通道里、且已经绑了图形管线，所以不走"渲染通道外"的做法。 */
static void
xfb_start(VkQueryPool pool, uint32_t nq, uint32_t nbuf, VkDeviceSize size0, uint32_t ncounters, int pipe)
{
   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, nq); /* 重置查询池要在渲染通道外 */
   begin_pass(FB_SINGLE);
   bind_pipe(pipe);
   xfb_bind(nbuf, size0);
   xfb_begin(ncounters);
}

/* 流输出组的公共结尾：结束流输出、结束渲染通道、提交。返回毫秒 */
static double
xfb_finish(uint32_t ncounters, const char *test)
{
   xfb_end(ncounters);
   vkCmdEndRenderPass(g.cmd);
   return submit_and_wait(test);
}

/* 固定数量：没有几何着色器，不绑计数缓冲，0 号缓冲（跨度 32）写 2 个三角形的位置与颜色 */
static void
run_xfb_fixed(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 8.0f, 56.0f, 8.0f, 56.0f, 40.0f, GREEN_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 1, 0, 0, P_XFB_VS);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(0, "xfb-fixed");
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-fixed", 0, BUF_XFB0, 32u, 6, 1);
   bad += xfb_check_untouched("xfb-fixed", 0, BUF_XFB0, 32u, 6, 16);
   if (written != 2 || needed != 2) {
      printf("    xfb-fixed: query wrote %llu needed %llu, want 2 and 2\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-fixed", bad, ms);
}

/* 可变数量：绑了计数缓冲，一次绘制写 1 个三角形；End 把字节偏移写回计数缓冲（3 个顶点 × 32 字节 = 96） */
/* A4.1：2048 字节的流输出步长（D3D12 的合法上限，Vulkan 的
 * maxTransformFeedbackStreamDataSize 也是 2048）。驱动保存这一项时用 16 位
 * dword：1024 与 2048 的步长不再截成 0。三个顶点各占一行 2048 字节，位置与颜色
 * 落在行首 32 字节，行内其余字节与没用到的第 4 行仍是哨值。 */
static void
run_xfb_stride2048(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;

   xfb_pool(&pool, 1);
   xfb_clear();
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(P_XFB_VS_STRIDE);

   VkDeviceSize offs = 0;
   VkDeviceSize size = XFB_STRIDE_BYTES;
   vkCmdBindTransformFeedbackBuffersEXT(g.cmd, 0, 1, &g.buf[BUF_XFB_STRIDE], &offs, &size);
   vkCmdBeginTransformFeedbackEXT(g.cmd, 0, 0, NULL, NULL);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   vkCmdEndTransformFeedbackEXT(g.cmd, 0, 0, NULL, NULL);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("xfb-stride2048");
   invalidate_mem(BUF_XFB_STRIDE);
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-stride2048", 0, BUF_XFB_STRIDE, 2048u, 3, 1);
   bad += xfb_check_untouched("xfb-stride2048", 0, BUF_XFB_STRIDE, 2048u, 3, 4);

   /* 行内偏移 32 之后到行末仍是哨值：步长只决定下一行，不是整行都写。 */
   const float *p = (const float *)g.map[BUF_XFB_STRIDE];
   for (uint32_t i = 0; i < 3 && bad < MAX_REPORT; i++) {
      for (uint32_t k = 8; k < 2048u / 4u; k++) {
         if (p[(size_t)i * (2048u / 4u) + k] != XFB_SENTINEL) {
            printf("    xfb-stride2048: vertex %u was written past byte 32 (word %u)\n", i, k);
            bad++;
            break;
         }
      }
   }

   /* 三个顶点是一个三角形：查询按图元计，写入与需要都是 1。 */
   if (written != 1 || needed != 1) {
      printf("    xfb-stride2048: query wrote %llu needed %llu, want 1 and 1\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-stride2048", bad, ms);
}

static void
run_xfb_variable(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   xfb_counters(0, 0, 0, 0);
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 1, 0, 1, P_XFB_VS);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(1, "xfb-variable");
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-variable", 0, BUF_XFB0, 32u, 3, 1);
   bad += xfb_check_untouched("xfb-variable", 0, BUF_XFB0, 32u, 3, 16);
   if (written != 1 || needed != 1) {
      printf("    xfb-variable: query wrote %llu needed %llu, want 1 and 1\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   if (xfb_counter(0) != 96) {
      printf("    xfb-variable: counter buffer is %u bytes after End, want 96\n", xfb_counter(0));
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-variable", bad, ms);
}

/* 只有顶点着色器、只写流输出：点列表 1 个顶点，顶点段只写一个带 xfb_offset 的输出块（64 字节）、不写
 * gl_Position，管线没有片元段。0 号缓冲预先整块填 0xCD，读回分三种：
 *   写了期望值：通过；
 *   64 字节全是 0：捕获执行了，但写进去的是 0（顶点段的输出没有送到捕获的一侧）；
 *   64 字节仍是 0xCD：一个字节都没写（这次绘制没有执行捕获）。
 * 其余情形逐个分量打印。第 64 字节起必须仍是 0xCD（没有多写）。查询应报写入 1、需要 1。 */
#define XFB_NOPOS_FILL 0xCDu
#define XFB_NOPOS_BYTES 64u

static void
run_xfb_vs_nopos(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   memset(g.map[BUF_XFB0], (int)XFB_NOPOS_FILL, XFB_BYTES);
   flush_mem(BUF_XFB0);
   vtx_reset();
   vtx_add(20.0f, 20.0f, RED_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 1, 0, 0, P_XFB_VS_NOPOS);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 1, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(0, "xfb-vs-nopos");
   xfb_query(pool, 1, &written, &needed);

   const float want[16] = {-89.0f, 30.0f, -70.0f, -60.0f, 72.0f,    -102.0f,  -100.0f,  84.0f,
                           -31.0f, 68.0f, 104.0f, 14.0f,  g.vtx[0], g.vtx[1], g.vtx[2], 12.0f};
   const uint8_t *bytes = (const uint8_t *)g.map[BUF_XFB0];
   float got[16];
   memcpy(got, bytes, sizeof(got));

   uint32_t wrong = 0, zero_bytes = 0, fill_bytes = 0;
   for (uint32_t i = 0; i < 16u; i++)
      wrong += !feq(got[i], want[i]);
   for (uint32_t i = 0; i < XFB_NOPOS_BYTES; i++) {
      zero_bytes += bytes[i] == 0u;
      fill_bytes += bytes[i] == XFB_NOPOS_FILL;
   }

   uint32_t bad = 0;
   if (wrong != 0) {
      bad++;
      if (fill_bytes == XFB_NOPOS_BYTES) {
         printf("    xfb-vs-nopos: NOT WRITTEN: all %u bytes still hold the 0x%02X fill, the draw captured nothing\n",
                XFB_NOPOS_BYTES, XFB_NOPOS_FILL);
      } else if (zero_bytes == XFB_NOPOS_BYTES) {
         printf("    xfb-vs-nopos: WRITTEN AS ZERO: all %u bytes are 0, the capture ran but the vertex outputs "
                "did not reach it\n",
                XFB_NOPOS_BYTES);
      } else {
         printf("    xfb-vs-nopos: WRONG VALUES: %u of 16 components differ (%u bytes are 0, %u bytes still hold "
                "the 0x%02X fill)\n",
                wrong, zero_bytes, fill_bytes, XFB_NOPOS_FILL);
         for (uint32_t i = 0, shown = 0; i < 16u && shown < MAX_REPORT; i++) {
            if (feq(got[i], want[i]))
               continue;
            printf("    xfb-vs-nopos: var[%u][%u].%c: got %.3f, want %.3f\n", i / 8u, (i / 4u) % 2u, "xyzw"[i % 4u],
                   got[i], want[i]);
            shown++;
         }
      }
   }

   uint32_t overrun = 0;
   for (uint32_t i = XFB_NOPOS_BYTES; i < XFB_BYTES; i++)
      overrun += bytes[i] != XFB_NOPOS_FILL;
   if (overrun != 0) {
      printf("    xfb-vs-nopos: %u bytes after the first %u were written but should not be\n", overrun,
             XFB_NOPOS_BYTES);
      bad++;
   }
   if (written != 1 || needed != 1) {
      printf("    xfb-vs-nopos: query wrote %llu needed %llu, want 1 and 1\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-vs-nopos", bad, ms);
}

/* 顶点数超过 65535 的流输出：没有几何着色器、不绑计数缓冲，一次 vkCmdDraw 画 XFB_BIG_VERTS 个顶点（三角形列表）。
 * PanVK 的流输出走直通几何着色器链中的软件顶点着色器，它按（顶点数，实例数，1）的网格派发，x 维就是顶点数；
 * 本项核对 x 维超过 65535 时每个顶点都被捕获。第 i 个顶点的位置是 (i 低 10 位, i 高位)，颜色固定。管线开
 * rasterizerDiscardEnable，不光栅化，不画出像素。缓冲预先整块填哨兵值，读回逐顶点比对；第一个不符的顶点号
 * 落在 65535 附近，或在 36464 附近（x 维按 16 位截断，102000 - 65536），都说明 x 维有上限。查询应报写入与需要
 * 各 XFB_BIG_VERTS / 3 个图元。 */
static void
run_xfb_big(void)
{
   const uint32_t prims = XFB_BIG_VERTS / 3u;
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   float *vtx = (float *)g.map[BUF_BIG_VTX];
   float *out = (float *)g.map[BUF_BIG_XFB];

   xfb_pool(&pool, 1);
   for (uint32_t i = 0; i < XFB_BIG_VERTS; i++) {
      vtx[i * 5u + 0u] = (float)(i & 1023u);
      vtx[i * 5u + 1u] = (float)(i >> 10);
      vtx[i * 5u + 2u] = 0.25f;
      vtx[i * 5u + 3u] = 0.5f;
      vtx[i * 5u + 4u] = 0.75f;
   }
   flush_mem(BUF_BIG_VTX);
   for (uint32_t k = 0; k < XFB_BIG_VERTS * 8u; k++)
      out[k] = XFB_SENTINEL;
   flush_mem(BUF_BIG_XFB);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(P_XFB_VS);
   const VkDeviceSize zero = 0, bytes = (VkDeviceSize)XFB_BIG_VERTS * 32u;
   vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.buf[BUF_BIG_VTX], &zero);
   vkCmdBindTransformFeedbackBuffersEXT(g.cmd, 0, 1, &g.buf[BUF_BIG_XFB], &zero, &bytes);
   xfb_begin(0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, XFB_BIG_VERTS, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(0, "xfb-big");
   invalidate_mem(BUF_BIG_XFB);
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = 0, wrong = 0, unwritten = 0, first_wrong = UINT32_MAX;
   for (uint32_t i = 0; i < XFB_BIG_VERTS; i++) {
      const float *got = out + (size_t)i * 8u;
      const int ok = feq(got[0], (float)(i & 1023u)) && feq(got[1], (float)(i >> 10)) && feq(got[2], 0.0f) &&
                     feq(got[3], 1.0f) && feq(got[4], 0.25f) && feq(got[5], 0.5f) && feq(got[6], 0.75f) &&
                     feq(got[7], 1.0f);
      if (ok)
         continue;
      if (first_wrong == UINT32_MAX)
         first_wrong = i;
      if (got[0] == XFB_SENTINEL)
         unwritten++;
      if (wrong < MAX_REPORT)
         printf("    xfb-big: vertex %u: got %.3f,%.3f,%.3f,%.3f + %.3f,%.3f,%.3f, want %.3f,%.3f,0,1 + 0.25,0.5,0.75\n",
                i, got[0], got[1], got[2], got[3], got[4], got[5], got[6], (float)(i & 1023u), (float)(i >> 10));
      wrong++;
   }
   if (wrong != 0) {
      printf("    xfb-big: %u of %u vertices differ (%u never written), the first one is vertex %u\n", wrong,
             XFB_BIG_VERTS, unwritten, first_wrong);
      bad++;
   }
   if (written != prims || needed != prims) {
      printf("    xfb-big: query wrote %llu needed %llu, want %u and %u\n", (unsigned long long)written,
             (unsigned long long)needed, prims, prims);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-big", bad, ms);
}

/* 计数缓冲续写：同一个计数缓冲连两个 Begin/End 对，第二次的写接在第一次后面 */
static void
run_xfb_continue(void)
{
   VkQueryPool pool;
   uint64_t written[2] = {0, 0}, needed[2] = {0, 0};
   xfb_pool(&pool, 2);
   xfb_clear();
   xfb_counters(0, 0, 0, 0);
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 28.0f, 8.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 8.0f, 56.0f, 8.0f, 56.0f, 28.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   bind_pipe(P_XFB_VS);
   xfb_bind(1, 0);
   xfb_begin(1);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   xfb_end(1);
   xfb_counter_barrier();
   xfb_begin(1);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 1, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 3, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 1, 0);
   xfb_end(1);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("xfb-continue");
   xfb_query(pool, 2, written, needed);

   uint32_t bad = xfb_check("xfb-continue", 0, BUF_XFB0, 32u, 6, 1);
   bad += xfb_check_untouched("xfb-continue", 0, BUF_XFB0, 32u, 6, 16);
   if (written[0] != 1 || written[1] != 1) {
      printf("    xfb-continue: queries wrote %llu and %llu, want 1 and 1\n", (unsigned long long)written[0],
             (unsigned long long)written[1]);
      bad++;
   }
   if (xfb_counter(0) != 192) {
      printf("    xfb-continue: counter buffer is %u bytes after two draws, want 192\n", xfb_counter(0));
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-continue", bad, ms);
}

/* 溢出截断：0 号缓冲只绑 192 字节（2 个三角形），画 3 个三角形 */
static void
run_xfb_overflow(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   xfb_counters(0, 0, 0, 0);
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 20.0f, 4.0f, 20.0f, 20.0f, RED_RGBA);
   vtx_tri(24.0f, 4.0f, 40.0f, 4.0f, 40.0f, 20.0f, GREEN_RGBA);
   vtx_tri(44.0f, 4.0f, 60.0f, 4.0f, 60.0f, 20.0f, BLUE_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 1, 192, 1, P_XFB_VS);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 9, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(1, "xfb-overflow");
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-overflow", 0, BUF_XFB0, 32u, 6, 1);
   bad += xfb_check_untouched("xfb-overflow", 0, BUF_XFB0, 32u, 6, 16);
   if (written != 2 || needed != 3) {
      printf("    xfb-overflow: query wrote %llu needed %llu, want 2 and 3\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   if (xfb_counter(0) != 192) {
      printf("    xfb-overflow: counter buffer is %u bytes after truncation, want 192\n", xfb_counter(0));
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-overflow", bad, ms);
}

/* 多缓冲：0 号缓冲放位置（跨度 16），1 号缓冲放颜色（跨度 16），两个缓冲同属 0 号流 */
static void
run_xfb_multibuf(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   xfb_counters(0, 0, 0, 0);
   vtx_reset();
   vtx_tri(8.0f, 20.0f, 56.0f, 20.0f, 56.0f, 52.0f, BLUE_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 2, 0, 2, P_XFB_VS2);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(2, "xfb-multibuf");
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-multibuf", 0, BUF_XFB0, 16u, 3, 0);
   {
      /* 1 号缓冲只放颜色：与顶点的 5 个浮点数里的 rgb 比 */
      const float blue[4] = {50.0f / 255.0f, 90.0f / 255.0f, 230.0f / 255.0f, 1.0f};
      bad += xfb_check_color("xfb-multibuf", 0, BUF_XFB1, 16u, 3, blue);
   }
   if (written != 1 || needed != 1) {
      printf("    xfb-multibuf: query wrote %llu needed %llu, want 1 and 1\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   /* 两个缓冲各绑一个计数缓冲（XfbBuffer 绑定）：跨度都是 16 字节，3 个顶点各推进 48 字节 */
   if (xfb_counter(0) != 48 || xfb_counter(1) != 48) {
      printf("    xfb-multibuf: counter buffers are %u and %u bytes, want 48 and 48\n", xfb_counter(0),
             xfb_counter(1));
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-multibuf", bad, ms);
}

/* 两条流：0 号流写位置到 0 号缓冲，1 号流写固定颜色到 1 号缓冲；每个流一个查询 */
static void
run_xfb_streams2(void)
{
   static const float rgba[4] = {1.0f, 0.5f, 0.25f, 1.0f};
   VkQueryPool pool;
   uint64_t written[2] = {0, 0}, needed[2] = {0, 0};
   xfb_pool(&pool, 2);
   xfb_clear();
   vtx_reset();
   vtx_tri(12.0f, 12.0f, 52.0f, 12.0f, 52.0f, 52.0f, RED_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   bind_pipe(P_XFB_GS);
   xfb_bind(2, 0);
   xfb_begin(0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 1, 0, 1);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 1, 1);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   xfb_end(0);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("xfb-streams2");
   xfb_query(pool, 2, written, needed);

   uint32_t bad = xfb_check("xfb-streams2", 0, BUF_XFB0, 16u, 3, 0);
   bad += xfb_check_color("xfb-streams2", 1, BUF_XFB1, 16u, 3, rgba);
   if (written[0] != 3 || written[1] != 3 || needed[0] != 3 || needed[1] != 3) {
      printf("    xfb-streams2: streams wrote %llu/%llu points, needed %llu/%llu, want 3/3 and 3/3\n",
             (unsigned long long)written[0], (unsigned long long)written[1], (unsigned long long)needed[0],
             (unsigned long long)needed[1]);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-streams2", bad, ms);
}

/* 4 条流：每条流各写一个缓冲，逐个流查写入的点数 */
static void
run_xfb_streams4(void)
{
   VkQueryPool pool;
   uint64_t written[XFB_STREAMS] = {0, 0, 0, 0}, needed[XFB_STREAMS] = {0, 0, 0, 0};
   xfb_pool(&pool, XFB_STREAMS);
   xfb_clear();
   xfb_counters(0, 0, 0, 0);
   vtx_reset();
   vtx_tri(12.0f, 12.0f, 52.0f, 12.0f, 52.0f, 52.0f, RED_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, XFB_STREAMS);
   begin_pass(FB_SINGLE);
   bind_pipe(P_XFB_GS4);
   xfb_bind(XFB_STREAMS, 0);
   xfb_begin(XFB_STREAMS);
   for (uint32_t s = 0; s < XFB_STREAMS; s++)
      vkCmdBeginQueryIndexedEXT(g.cmd, pool, s, 0, s);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   for (uint32_t s = XFB_STREAMS; s-- > 0;)
      vkCmdEndQueryIndexedEXT(g.cmd, pool, s, s);
   xfb_end(XFB_STREAMS);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("xfb-streams4");
   xfb_query(pool, XFB_STREAMS, written, needed);

   uint32_t bad = 0;
   for (uint32_t s = 0; s < XFB_STREAMS; s++) {
      bad += xfb_check("xfb-streams4", s, BUF_XFB0 + s, 16u, 3, 0);
      if (written[s] != 3 || needed[s] != 3) {
         printf("    xfb-streams4: stream %u wrote %llu points, needed %llu, want 3 and 3\n", s,
                (unsigned long long)written[s], (unsigned long long)needed[s]);
         bad++;
      }
      if (xfb_counter(s) != 48) {
         printf("    xfb-streams4: buffer %u counter buffer is %u bytes, want 48\n", s, xfb_counter(s));
         bad++;
      }
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-streams4", bad, ms);
}

/* 按字节数绘制：计数缓冲放字节数 80、偏移 20、步长 20，画 3 个顶点 */
static void
run_xfb_bytecount(void)
{
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   *(uint32_t *)g.map[BUF_COUNT] = 80;
   flush_mem(BUF_COUNT);
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 56.0f, 8.0f, 56.0f, 56.0f, YELLOW_RGBA);
   vtx_upload();

   xfb_start(pool, 1, 1, 0, 0, P_XFB_VS);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDrawIndirectByteCountEXT(g.cmd, 1, 0, g.buf[BUF_COUNT], 0, 20, 20);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   const double ms = xfb_finish(0, "xfb-bytecount");
   xfb_query(pool, 1, &written, &needed);

   uint32_t bad = xfb_check("xfb-bytecount", 0, BUF_XFB0, 32u, 3, 1);
   bad += xfb_check_untouched("xfb-bytecount", 0, BUF_XFB0, 32u, 3, 8);
   if (written != 1 || needed != 1) {
      printf("    xfb-bytecount: query wrote %llu needed %llu, want 1 and 1\n", (unsigned long long)written,
             (unsigned long long)needed);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("xfb-bytecount", bad, ms);
}

/* provoking vertex：平直 varying 分别取第一个与最后一个顶点，整片三角形的颜色跟着变。
 * 两个模式分成两个渲染通道：同一渲染通道里绑两条模式不同的管线，要求 provokingVertexModePerPipeline，
 * PanVK 报 false；分开录不需要这项能力。 */
static void
run_xfb_provoke(void)
{
   shape_t sh[2];
   vtx_reset();
   /* 左三角形：v0 绿、v1 蓝、v2 红；FIRST_VERTEX 时整片是绿 */
   vtx_add(4.0f, 8.0f, GREEN_RGBA);
   vtx_add(28.0f, 8.0f, BLUE_RGBA);
   vtx_add(28.0f, 40.0f, RED_RGBA);
   sh_tri(&sh[0], 4.0f, 8.0f, 28.0f, 8.0f, 28.0f, 40.0f, GREEN_RGBA);
   /* 右三角形：顶点颜色同左；LAST_VERTEX 时整片是红 */
   vtx_add(36.0f, 8.0f, GREEN_RGBA);
   vtx_add(60.0f, 8.0f, BLUE_RGBA);
   vtx_add(60.0f, 40.0f, RED_RGBA);
   sh_tri(&sh[1], 36.0f, 8.0f, 60.0f, 8.0f, 60.0f, 40.0f, RED_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_PROVOKE_FIRST);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   double ms = end_render_and_wait(IMG_SINGLE, 1, "xfb-provoke");
   uint32_t bad = verify_image("xfb-provoke", (const uint8_t *)g.map[BUF_READBACK], &sh[0], 1);

   begin_render(FB_SINGLE);
   bind_pipe(P_PROVOKE_LAST);
   vkCmdDraw(g.cmd, 3, 1, 3, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, "xfb-provoke");
   bad += verify_image("xfb-provoke", (const uint8_t *)g.map[BUF_READBACK], &sh[1], 1);
   report("xfb-provoke", bad, ms);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 管线统计（-stats）
 * ------------------------------------------------------------------------------------------------------------------ */
static void
stats_pool(VkQueryPool *pool, VkQueryPipelineStatisticFlags flags, uint32_t count)
{
   VkQueryPoolCreateInfo qi;
   memset(&qi, 0, sizeof(qi));
   qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qi.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
   qi.queryCount = count;
   qi.pipelineStatistics = flags;
   VK_TRY(vkCreateQueryPool(g.dev, &qi, NULL, pool));
}

/* 读查询池：每条结果有 nvals 个 uint64 */
static void
stats_read(VkQueryPool pool, uint32_t count, uint32_t nvals, uint64_t *out)
{
   memset(g.map[BUF_QUERY], 0, 1024);
   VK_TRY(vkGetQueryPoolResults(g.dev, pool, 0, count, (size_t)count * nvals * sizeof(uint64_t),
                                g.map[BUF_QUERY], (VkDeviceSize)nvals * sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
   memcpy(out, g.map[BUF_QUERY], (size_t)count * nvals * sizeof(uint64_t));
}

/* 9 个统计位的次序（vkGetQueryPoolResults 按这个次序给每条结果） */
static const VkQueryPipelineStatisticFlagBits STAT_BITS[9] = {
   VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT,
   VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT,
   VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT,
   VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_INVOCATIONS_BIT,
   VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT,
   VK_QUERY_PIPELINE_STATISTIC_CLIPPING_INVOCATIONS_BIT,
   VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT,
   VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT,
   VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT,
};

static const char *const STAT_NAMES[9] = {
   "input assembly vertices", "input assembly primitives", "vertex shader invocations",
   "geometry shader invocations", "geometry shader primitives", "clipping invocations",
   "clipping primitives", "fragment shader invocations", "compute shader invocations",
};

/* 一个统计位的判定：前两位按精确值（6 个顶点、2 个三角形），其余按规范允许的范围。
 * 这一份工作负载是“2 个三角形带几何着色器 + 1 个工作组 64 线程”，各组共用。 */
static uint32_t
stats_check(const char *test, uint32_t bit, uint64_t v)
{
   uint64_t lo = 0, hi = UINT64_MAX;
   switch (STAT_BITS[bit]) {
   case VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT: lo = hi = 6; break;
   case VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT: lo = hi = 2; break;
   /* 顶点调用：至少每个输入顶点一次，实现可以多运行（越界挡线程、重复索引） */
   case VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT: lo = 6; hi = 64; break;
   /* 几何调用与几何图元：每个输入三角形一次、每次发 1 个三角形 */
   case VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_INVOCATIONS_BIT: lo = 2; hi = 32; break;
   case VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT: lo = 2; hi = 64; break;
   /* 裁剪：每个发出的图元至少一次；实现可以把一个图元分成多个裁剪调用 */
   case VK_QUERY_PIPELINE_STATISTIC_CLIPPING_INVOCATIONS_BIT: lo = 2; hi = 256; break;
   case VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT: lo = 2; hi = 256; break;
   /* 片元调用：受覆盖像素数与辅助调用影响，给一个上界（整幅 64×64 加余量） */
   case VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT: lo = 1; hi = 4u * CANVAS * CANVAS; break;
   /* 计算调用：1 个工作组 × 64 线程 */
   case VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT: lo = hi = 64; break;
   default: break;
   }
   if (v < lo || v > hi) {
      printf("    %s: %s is %llu, want %llu..%llu\n", test, STAT_NAMES[bit], (unsigned long long)v,
             (unsigned long long)lo, (unsigned long long)hi);
      return 1;
   }
   return 0;
}

/* 统计组共用的一次绘制 + 一次派发：2 个三角形（带几何着色器）与 1 个工作组 */
static void
stats_workload(void)
{
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 36.0f, 60.0f, 36.0f, 60.0f, 60.0f, GREEN_RGBA);
   vtx_upload();
   begin_pass(FB_SINGLE);
   bind_pipe(P_TRI3);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndRenderPass(g.cmd);
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.cpipe);
   vkCmdDispatch(g.cmd, 1, 1, 1);
}

/* 输入装配两项：不带索引的三角形列表，2 个实例时顶点 6、图元 2 */
static void
run_stats_ia(void)
{
   VkQueryPool pool;
   uint64_t r[4] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
   stats_pool(&pool, flags, 2);
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 60.0f, 4.0f, 60.0f, 60.0f, RED_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   bind_pipe(P_VSONLY);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   vkCmdBeginQuery(g.cmd, pool, 1, 0);
   bind_pipe(P_VSONLY);
   vkCmdDraw(g.cmd, 3, 2, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 1);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("stats-ia");
   stats_read(pool, 2, 2, r);

   uint32_t bad = 0;
   if (r[0] != 3 || r[1] != 1) {
      printf("    stats-ia: draw 3x1 gave vertices %llu primitives %llu, want 3 and 1\n", (unsigned long long)r[0],
             (unsigned long long)r[1]);
      bad++;
   }
   if (r[2] != 6 || r[3] != 2) {
      printf("    stats-ia: draw 3x2 gave vertices %llu primitives %llu, want 6 and 2\n", (unsigned long long)r[2],
             (unsigned long long)r[3]);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-ia", bad, ms);
}

/* 同一渲染通道里先画一次重的绘制，再在活动的管线统计查询下画一次轻的绘制。
 * 统计查询打开输入装配两项时，PanVK 在每次绘制之前往顶点/分块命令流上发一个计数内核；本项核对这个内核
 * 之前已经发出的重绘制，在渲染通道结束、片元阶段开始之前全部分块完毕。
 * 第一次绘制：STATS_HEAVY_INSTANCES 个实例，顶点段按实例号把位置右移 0.5 NDC（geom_vs），三角形的起点放在
 * 画布左侧很远处，只有最后一个实例落进画布左上（红色）。可见的图元在这次绘制的最后才写进分块表，分块没做完
 * 片元阶段就开始时，红色三角形缺失或残缺。第二次绘制：右下一个绿色三角形，查询报顶点 3、图元 1。 */
static void
run_stats_heavy_first(void)
{
   shape_t sh[MAX_SHAPE];
   int n = 0;
   VkQueryPool pool;
   uint64_t r[2] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
   const float shift = 0.5f * (float)(STATS_HEAVY_INSTANCES - 1u);
   stats_pool(&pool, flags, 1);
   vtx_reset();
   /* 三角形宽 12 像素，小于相邻实例的间距 16 像素：倒数第二个实例整块落在画布左侧之外 */
   vtx_add_ndc(ndc_x(2.0f) - shift, ndc_y(4.0f), RED_RGBA);
   vtx_add_ndc(ndc_x(14.0f) - shift, ndc_y(4.0f), RED_RGBA);
   vtx_add_ndc(ndc_x(14.0f) - shift, ndc_y(28.0f), RED_RGBA);
   sh_tri(&sh[n++], 2.0f, 4.0f, 14.0f, 4.0f, 14.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 36.0f, 60.0f, 36.0f, 60.0f, 60.0f, GREEN_RGBA);
   sh_tri(&sh[n++], 36.0f, 36.0f, 60.0f, 36.0f, 60.0f, 60.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(P_VSONLY);
   vkCmdDraw(g.cmd, 3, STATS_HEAVY_INSTANCES, 0, 0);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 3, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "stats-heavy-first");
   stats_read(pool, 1, 2, r);

   uint32_t bad = verify_image("stats-heavy-first", (const uint8_t *)g.map[BUF_READBACK], sh, n);
   if (r[0] != 3 || r[1] != 1) {
      printf("    stats-heavy-first: the light draw gave vertices %llu primitives %llu, want 3 and 1\n",
             (unsigned long long)r[0], (unsigned long long)r[1]);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-heavy-first", bad, ms);
}

/* 带索引：UINT16 三角形条带带重启（8 个索引、1 个重启值、3 个图元）与 UINT32 三角形列表（6 个索引、2 个图元） */
static void
run_stats_index(void)
{
   static const uint16_t idx16[8] = {0, 1, 2, 3, 0xFFFF, 4, 5, 6};
   static const uint32_t idx32[6] = {0, 1, 2, 3, 4, 5};
   VkQueryPool pool;
   uint64_t r[4] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
   stats_pool(&pool, flags, 2);
   vtx_reset();
   for (int i = 0; i < 7; i++)
      vtx_add(4.0f + (float)(i % 4) * 14.0f, 4.0f + (float)(i / 4) * 28.0f, RED_RGBA);
   vtx_upload();
   memcpy(g.map[BUF_IDX16], idx16, sizeof(idx16));
   flush_mem(BUF_IDX16);
   memcpy(g.map[BUF_IDX32], idx32, sizeof(idx32));
   flush_mem(BUF_IDX32);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   bind_pipe(P_VS_STRIP);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX16], 0, VK_INDEX_TYPE_UINT16);
   vkCmdDrawIndexed(g.cmd, 8, 1, 0, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   vkCmdBeginQuery(g.cmd, pool, 1, 0);
   bind_pipe(P_VSONLY);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX32], 0, VK_INDEX_TYPE_UINT32);
   vkCmdDrawIndexed(g.cmd, 6, 1, 0, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 1);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("stats-index");
   stats_read(pool, 2, 2, r);

   uint32_t bad = 0;
   /* 重启值不计入输入装配顶点：8 个索引减 1 个重启值 = 7；图元 3 个（条带 2 + 重启后 1） */
   if (r[0] != 7 || r[1] != 3) {
      printf("    stats-index: UINT16 strip+restart gave vertices %llu primitives %llu, want 7 and 3\n",
             (unsigned long long)r[0], (unsigned long long)r[1]);
      bad++;
   }
   if (r[2] != 6 || r[3] != 2) {
      printf("    stats-index: UINT32 list gave vertices %llu primitives %llu, want 6 and 2\n",
             (unsigned long long)r[2], (unsigned long long)r[3]);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-index", bad, ms);
}

/* UINT8 索引：3 个索引组成 1 个三角形 */
static void
run_stats_index_u8(void)
{
   static const uint8_t idx8[3] = {0, 1, 2};
   VkQueryPool pool;
   uint64_t r[2] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
   stats_pool(&pool, flags, 1);
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 60.0f, 4.0f, 60.0f, 60.0f, BLUE_RGBA);
   vtx_upload();
   memcpy(g.map[BUF_IDX8], idx8, sizeof(idx8));
   flush_mem(BUF_IDX8);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   bind_pipe(P_VSONLY);
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX8], 0, VK_INDEX_TYPE_UINT8_EXT);
   vkCmdDrawIndexed(g.cmd, 3, 1, 0, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("stats-index-u8");
   stats_read(pool, 1, 2, r);

   uint32_t bad = 0;
   if (r[0] != 3 || r[1] != 1) {
      printf("    stats-index-u8: gave vertices %llu primitives %llu, want 3 and 1\n", (unsigned long long)r[0],
             (unsigned long long)r[1]);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-index-u8", bad, ms);
}

/* 几何调用与几何图元：2 个输入三角形，每个发 1 个三角形 */
static void
run_stats_gs(void)
{
   VkQueryPool pool;
   uint64_t r[6] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_INVOCATIONS_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_CLIPPING_INVOCATIONS_BIT;
   stats_pool(&pool, flags, 1);
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 36.0f, 60.0f, 36.0f, 60.0f, 60.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   bind_pipe(P_TRI3);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("stats-gs");
   stats_read(pool, 1, 6, r);

   uint32_t bad = 0;
   if (r[0] != 6 || r[1] != 2) {
      printf("    stats-gs: input assembly gave vertices %llu primitives %llu, want 6 and 2\n",
             (unsigned long long)r[0], (unsigned long long)r[1]);
      bad++;
   }
   /* 5 个非输入装配位按规范允许的范围判（次序：IA 顶点、IA 图元、顶点调用、几何调用、几何图元、裁剪调用） */
   for (uint32_t i = 2; i < 6; i++)
      bad += stats_check("stats-gs", i, r[i]);
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-gs", bad, ms);
}

/* 顶点调用与片元调用：2 个 12×12 的三角形，片元调用按覆盖像素估一个范围 */
static void
run_stats_fs(void)
{
   VkQueryPool pool;
   uint64_t r[2] = {0};
   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT |
                                              VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT;
   stats_pool(&pool, flags, 1);
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 20.0f, 8.0f, 20.0f, 20.0f, RED_RGBA);
   vtx_tri(40.0f, 40.0f, 52.0f, 40.0f, 52.0f, 52.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   bind_pipe(P_VSONLY);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait("stats-fs");
   stats_read(pool, 1, 2, r);

   /* 片元调用下界取两个三角形“内缩 1 像素”的像素数：覆盖的每个像素至少调用一次。
    * 上界取两个 12×12 包围盒的 4 倍：辅助调用只在图元边缘多几个，留足余量。 */
   shape_t sh[2];
   uint64_t covered = 0;
   sh_tri(&sh[0], 8.0f, 8.0f, 20.0f, 8.0f, 20.0f, 20.0f, RED_RGBA);
   sh_tri(&sh[1], 40.0f, 40.0f, 52.0f, 40.0f, 52.0f, 52.0f, GREEN_RGBA);
   for (uint32_t j = 0; j < CANVAS; j++)
      for (uint32_t i = 0; i < CANVAS; i++)
         for (int k = 0; k < 2; k++)
            if (shape_classify(&sh[k], (float)i + 0.5f, (float)j + 0.5f) == 1)
               covered++;

   uint32_t bad = 0;
   if (r[0] < 6 || r[0] > 64) {
      printf("    stats-fs: vertex invocations is %llu, want 6..64\n", (unsigned long long)r[0]);
      bad++;
   }
   if (r[1] < covered || r[1] > 2u * 12u * 12u * 4u) {
      printf("    stats-fs: fragment invocations is %llu, want %llu..%u\n", (unsigned long long)r[1],
             (unsigned long long)covered, 2u * 12u * 12u * 4u);
      bad++;
   }
   printf("    stats-fs: vertex invocations %llu, fragment invocations %llu (covered pixels %llu)\n",
          (unsigned long long)r[0], (unsigned long long)r[1], (unsigned long long)covered);
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-fs", bad, ms);
}

/* 计算调用：1 个工作组 × 64 线程，按精确值判 */
static void
run_stats_cs(void)
{
   VkQueryPool pool;
   uint64_t r = 0;
   stats_pool(&pool, VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT, 1);
   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.cpipe);
   vkCmdDispatch(g.cmd, 1, 1, 1);
   vkCmdEndQuery(g.cmd, pool, 0);
   const double ms = submit_and_wait("stats-cs");
   stats_read(pool, 1, 1, &r);

   uint32_t bad = 0;
   if (r != 64) {
      printf("    stats-cs: compute invocations is %llu, want 64\n", (unsigned long long)r);
      bad++;
   }
   vkDestroyQueryPool(g.dev, pool, NULL);
   report("stats-cs", bad, ms);
}

/* 9 个统计位逐位单独打开一次，再全部打开一次：每条结果的值域按 stats_check 判 */
static void
run_stats_bits(void)
{
   double ms_total = 0.0;
   uint32_t bad = 0;
   for (uint32_t bit = 0; bit < 9; bit++) {
      VkQueryPool pool;
      uint64_t v = 0;
      stats_pool(&pool, STAT_BITS[bit], 1);
      begin_recording();
      vkCmdResetQueryPool(g.cmd, pool, 0, 1);
      vkCmdBeginQuery(g.cmd, pool, 0, 0);
      stats_workload();
      vkCmdEndQuery(g.cmd, pool, 0);
      ms_total += submit_and_wait("stats-bits");
      stats_read(pool, 1, 1, &v);
      bad += stats_check("stats-bits", bit, v);
      vkDestroyQueryPool(g.dev, pool, NULL);
   }
   {
      VkQueryPool pool;
      uint64_t v[9] = {0};
      VkQueryPipelineStatisticFlags all = 0;
      for (uint32_t bit = 0; bit < 9; bit++)
         all |= STAT_BITS[bit];
      stats_pool(&pool, all, 1);
      begin_recording();
      vkCmdResetQueryPool(g.cmd, pool, 0, 1);
      vkCmdBeginQuery(g.cmd, pool, 0, 0);
      stats_workload();
      vkCmdEndQuery(g.cmd, pool, 0);
      ms_total += submit_and_wait("stats-bits");
      stats_read(pool, 1, 9, v);
      for (uint32_t bit = 0; bit < 9; bit++)
         bad += stats_check("stats-bits(all)", bit, v[bit]);
      printf("    stats-bits: ia %llu/%llu vs %llu gs %llu/%llu clip %llu/%llu fs %llu cs %llu\n",
             (unsigned long long)v[0], (unsigned long long)v[1], (unsigned long long)v[2], (unsigned long long)v[3],
             (unsigned long long)v[4], (unsigned long long)v[5], (unsigned long long)v[6], (unsigned long long)v[7],
             (unsigned long long)v[8]);
      vkDestroyQueryPool(g.dev, pool, NULL);
   }
   report("stats-bits", bad, ms_total);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 光栅化补齐（-raster）
 * ------------------------------------------------------------------------------------------------------------------ */
/* 多视口用例的四档视口个数。16 档要用 maxViewports 判，不够时只记 skip */
static const uint32_t rast_vp_counts[RAST_VP_COUNTS] = {1, 2, 4, 16};
/* 采样位置用例的四档采样数，取 VkSampleCountFlagBits 的取值 */
static const uint32_t ms_counts[MS_COUNTS] = {2, 4, 8, 16};
/* 填充组的剔除模式：管线下标按这个次序排，编号 0～3 就是管线索引里的最后一项 */
static const VkCullModeFlags RAST_CULL[4] = {VK_CULL_MODE_NONE, VK_CULL_MODE_BACK_BIT, VK_CULL_MODE_FRONT_BIT,
                                             VK_CULL_MODE_FRONT_AND_BACK};

/* 视口个数在 rast_vp_counts 里的下标：管线与用例名按它排 */
static int
vp_slot(uint32_t n)
{
   for (int k = 0; k < (int)RAST_VP_COUNTS; k++)
      if (rast_vp_counts[k] == n)
         return k;
   fail_other(EXIT_VK_ERROR, "viewport count is not one of 1/2/4/16");
   return 0;
}

/* n 个视口的用例能不能运行：写视口号要有 shaderOutputViewportIndex；多于 1 个视口时还要 multiViewport，
 * 并且 maxViewports 不小于 n */
static int
vp_count_ok(uint32_t n)
{
   if (!g.vp_index_feat)
      return 0;
   if (n <= 1u)
      return 1;
   return g.feat.multiViewport && g.max_viewports >= n;
}

/* 深度夹取项能不能运行：写视口号要 shaderOutputViewportIndex；两个视口各有一套深度范围，要 multiViewport
 * 且 maxViewports 不小于 2；夹取本身要 VkPhysicalDeviceFeatures.depthClamp */
static int
depthclamp_ok(void)
{
   return g.vp_index_feat && g.feat.multiViewport && g.max_viewports >= 2u && g.feat.depthClamp;
}

/* 用例名：视口个数写在名字末尾，顶点段与几何段分开 */
static void
vp_test_name(char *buf, size_t len, int with_gs, uint32_t n)
{
   snprintf(buf, len, "raster-vport-%s%u", with_gs ? "gs" : "vs", n);
}

/* 采样数在 ms_counts 里的下标：管线按它排 */
static int
ms_slot(uint32_t n)
{
   for (int k = 0; k < (int)MS_COUNTS; k++)
      if (ms_counts[k] == n)
         return k;
   fail_other(EXIT_VK_ERROR, "sample count is not one of 2/4/8/16");
   return 0;
}

/* 采样位置表：n 个点排成两列（x 取 4/16 与 12/16）× n/2 行（y 取奇数个 1/16，从 1/16 到 15/16）。
 * 每个点的 x − y 都不是整数，斜边 y = x 上不会正好落采样点，判定不必考虑"落在边上"。
 * 16 个点是 16 倍多重采样的上限，表的容量按它开 */
static VkSampleLocationEXT g_ms_loc[MS_SAMPLES_MAX];

static void
ms_locations_fill(uint32_t n)
{
   for (uint32_t k = 0; k < n; k++) {
      g_ms_loc[k].x = ((k % 2u) == 0u ? 4.0f : 12.0f) / 16.0f;
      g_ms_loc[k].y = (float)(2u * (k / 2u) + 1u) / 16.0f;
   }
}

/* 同一份采样位置表要在两处给出：管线状态，以及（设备不报 variableSampleLocations 时的）渲染通道开始。
 * 两处的取值必须一致，否则校验层按 VUID-vkCmdBindPipeline-variableSampleLocations-01525 报错 */
static void
ms_locations_info(VkSampleLocationsInfoEXT *sli, uint32_t n)
{
   memset(sli, 0, sizeof(*sli));
   sli->sType = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT;
   sli->sampleLocationsPerPixel = (VkSampleCountFlagBits)n;
   sli->sampleLocationGridSize.width = 1;
   sli->sampleLocationGridSize.height = 1;
   sli->sampleLocationsCount = n;
   sli->pSampleLocations = g_ms_loc;
}

/* 整幅画面：三个顶点在 NDC 之外，可见部分正好铺满视口（视口矩形由程序按像素给）。
 * 多视口组用它，一个图元就把整个视口涂满，读回只剩下"视口 ∩ 裁剪框" */
static void
vtx_fullscreen(const uint8_t *col)
{
   vtx_add_ndc(-1.0f, -1.0f, col);
   vtx_add_ndc(3.0f, -1.0f, col);
   vtx_add_ndc(-1.0f, 3.0f, col);
}

/* 多视口：n 个视口排成网格（1 个一列一行、2 个两列一行、4 个两列两行、16 个四列四行），
 * 每个视口配一个只覆盖它左半的裁剪框。期望 n 个矩形各出现一次：裁剪框若按并集取、或一律按 0 号框取，
 * 别处会多出颜色。视口号由顶点段或几何段写（with_gs 选），两者结果应当相同 */
static void
run_viewports(int with_gs, uint32_t n)
{
   char test[40];
   vp_test_name(test, sizeof(test), with_gs, n);
   const uint32_t cols = n <= 1u ? 1u : (n <= 4u ? 2u : 4u);
   const uint32_t rows = (n + cols - 1u) / cols;
   const uint32_t vw = CANVAS / cols, vh = CANVAS / rows;
   VkViewport vps[RAST_VP_MAX];
   VkRect2D scs[RAST_VP_MAX];
   shape_t sh[RAST_VP_MAX];
   for (uint32_t i = 0; i < n; i++) {
      const float x = (float)((i % cols) * vw), y = (float)((i / cols) * vh);
      const float w = (float)vw, h = (float)vh;
      const VkViewport vp = {x, y, w, h, 0.0f, 1.0f};
      const VkRect2D sc = {{(int32_t)x, (int32_t)y}, {vw / 2u, vh}};
      vps[i] = vp;
      scs[i] = sc;
      sh_rect(&sh[i], x, y, x + (float)(vw / 2u), y + h, GREEN_RGBA);
   }
   vtx_reset();
   /* 几何段那条路一个图元只能画一个视口：按视口个数各来一份整幅三角形 */
   for (uint32_t v = 0; v < (with_gs ? n : 1u); v++)
      vtx_fullscreen(GREEN_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe((with_gs ? P_RAST_VP_GS : P_RAST_VP_VS) + vp_slot(n));
   /* 视口与裁剪框的个数要跟绑的管线一致：管线声明了 n 个，这里就设 n 个 */
   vkCmdSetViewport(g.cmd, 0, n, vps);
   vkCmdSetScissor(g.cmd, 0, n, scs);
   if (with_gs)
      vkCmdDraw(g.cmd, 3u * n, 1, 0, 0); /* n 个图元，几何段按图元号写视口号 */
   else
      vkCmdDraw(g.cmd, 3, n, 0, 0); /* n 个实例，顶点段按实例号写视口号 */
   /* 下一次 begin_pass 按 1 个视口设状态，先把只有 1 个视口的管线绑回来 */
   bind_pipe(P_VSONLY);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, (int)n);
   report(test, bad, ms);
}

/* 驱动是不是 PanVK：视口号越界在规范里是实现定义的，只有 PanVK 按本项目的"越界按 0 号视口"处理，
 * 其它实现选了别的视口也是合规的。判据：driverID 是 Mesa 的 PanVK，或驱动名、设备名里有 panvk
 * （PanVK 的名字里带 PanVK）。名字按小写比，不区分大小写。driverName 查不到时给空串 */
static int
is_panvk_driver(const char *device_name, const char *driver_name, VkDriverId driver_id)
{
   if (driver_id == VK_DRIVER_ID_MESA_PANVK)
      return 1;
   const char *names[2] = {device_name, driver_name};
   for (int k = 0; k < 2; k++) {
      char buf[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
      size_t n = 0;
      for (; n + 1u < sizeof(buf) && names[k][n] != '\0'; n++) {
         const char c = names[k][n];
         buf[n] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
      }
      buf[n] = '\0';
      if (strstr(buf, "panvk") != NULL)
         return 1;
   }
   return 0;
}

/* 一种颜色在 64×64 读回图上的像素数与包围盒（闭区间）：信息行按它说出图元落到了哪块矩形 */
typedef struct {
   uint32_t n;
   int x0, y0, x1, y1;
} px_box;

static void
px_box_add(px_box *b, int i, int j)
{
   if (b->n == 0) {
      b->x0 = b->x1 = i;
      b->y0 = b->y1 = j;
   } else {
      b->x0 = i < b->x0 ? i : b->x0;
      b->x1 = i > b->x1 ? i : b->x1;
      b->y0 = j < b->y0 ? j : b->y0;
      b->y1 = j > b->y1 ? j : b->y1;
   }
   b->n++;
}

/* 视口号越界：只设 1 个视口，顶点段给两个实例写视口号 15 与 16（都超过活动视口个数）。
 *
 * 规范不管这一种情况（VkPhysicalDeviceLimits 只说视口号要小于 viewportCount），结果是实现定义的。
 * 本项目的 PanVK 按"越界按 0 号视口"实现，别的厂商可能取别的视口、也可能丢弃。所以判据分两条：
 *   - PanVK：越界按 0 号视口画时，读回的是"0 号视口的矩形 ∩ 0 号裁剪框"这块 16×32 的矩形，上半是实例 0
 *     的颜色、下半是实例 1 的颜色（实例 1 后画）；越界被丢弃时整幅是清屏色。两种都判通过，日志写出是哪一种，
 *     别的结果（画到别处、只画出一个实例）判不通过。
 *   - 别的实现：只按规范判"不崩、像素值只有清屏色与本用例的两种图元颜色"，画到哪块矩形都算通过；
 *     图元实际落到的矩形与两种颜色的像素数打印在测试行之后，说明实现选了哪一块。
 *
 * 两个实例分两次绘制发出：顶点缓冲按顶点取，一次绘制的各个实例读到的是同一组顶点、同一种颜色，
 * 只有换一组顶点才能让实例 1 是另一种颜色。第二次绘制的 firstVertex 取 3、firstInstance 取 1，
 * 着色器里的 gl_InstanceIndex 含 firstInstance，所以它写的视口号是 16。 */
static void
run_vport_oor(void)
{
   const char *test = "raster-vport-oor";
   const VkViewport vp = {0.0f, 0.0f, 32.0f, 32.0f, 0.0f, 1.0f}; /* 与 raster-vport-vs4 的 0 号视口相同 */
   const VkRect2D sc = {{0, 0}, {16, 32}};                        /* 与 raster-vport-vs4 的 0 号裁剪框相同 */
   vtx_reset();
   vtx_fullscreen(GREEN_RGBA);  /* 实例 0：视口号 15，铺满视口 */
   vtx_fullscreen(ORANGE_RGBA); /* 实例 1：视口号 16，只铺视口的下半 */
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_RAST_VP_OOR);
   vkCmdSetViewport(g.cmd, 0, 1, &vp);
   vkCmdSetScissor(g.cmd, 0, 1, &sc);
   vkCmdDraw(g.cmd, 3, 1, 0, 0); /* 实例 0：顶点 0～2，绿 */
   vkCmdDraw(g.cmd, 3, 1, 3, 1); /* 实例 1：顶点 3～5，橙 */
   bind_pipe(P_VSONLY);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];

   if (g.is_panvk) {
      const uint32_t drawn = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);
      if (drawn == 0) {
         printf("    %s: viewport index 15/16 is out of range: the primitives are discarded\n", test);
         report(test, 0, ms);
         return;
      }
      shape_t sh[2];
      sh_rect(&sh[0], 0.0f, 0.0f, 16.0f, 16.0f, GREEN_RGBA);
      sh_rect(&sh[1], 0.0f, 16.0f, 16.0f, 32.0f, ORANGE_RGBA);
      const uint32_t bad = verify_image(test, img, sh, 2);
      if (bad == 0)
         printf("    %s: viewport index 15/16 is out of range: drawn with viewport 0 and scissor 0\n", test);
      report(test, bad, ms);
      return;
   }

   /* 别的实现：本用例只有两种图元颜色，出现第三种颜色说明图元画到了别处或插值错了，判不通过 */
   px_box green = {0}, orange = {0}, other = {0};
   for (int j = 0; j < (int)CANVAS; j++) {
      for (int i = 0; i < (int)CANVAS; i++) {
         if (px_near(img, i, j, CLEAR_RGBA, 1))
            continue;
         if (px_near(img, i, j, GREEN_RGBA, 1))
            px_box_add(&green, i, j);
         else if (px_near(img, i, j, ORANGE_RGBA, 1))
            px_box_add(&orange, i, j);
         else
            px_box_add(&other, i, j);
      }
   }
   if (other.n != 0)
      printf("    %s: %u pixel(s) are neither the clear colour nor one of the two primitive colours\n", test,
             other.n);
   report(test, other.n, ms);

   /* 测试行之后的信息行：实现选了哪一块。0 号视口的矩形是 (0,0)-(32,32)（像素 0～31），
    * 0 号裁剪框是 (0,0)-(16,32)（像素 x 0～15、y 0～31） */
   const char *where = "outside the viewport 0 rectangle (0,0)-(32,32), so it used another viewport";
   if (green.n + orange.n == 0) {
      where = "every primitive is discarded";
   } else {
      px_box u = green.n != 0 ? green : orange;
      if (green.n != 0 && orange.n != 0) {
         u.x0 = green.x0 < orange.x0 ? green.x0 : orange.x0;
         u.y0 = green.y0 < orange.y0 ? green.y0 : orange.y0;
         u.x1 = green.x1 > orange.x1 ? green.x1 : orange.x1;
         u.y1 = green.y1 > orange.y1 ? green.y1 : orange.y1;
      }
      if (u.x0 >= 0 && u.y0 >= 0 && u.x1 <= 31 && u.y1 <= 31)
         where = "inside the viewport 0 rectangle (0,0)-(32,32), so it used viewport 0";
   }
   char gbox[48] = "", obox[48] = "";
   if (green.n != 0)
      snprintf(gbox, sizeof(gbox), " in x %d..%d y %d..%d", green.x0, green.x1, green.y0, green.y1);
   if (orange.n != 0)
      snprintf(obox, sizeof(obox), " in x %d..%d y %d..%d", orange.x0, orange.x1, orange.y0, orange.y1);
   printf("    %s: out-of-range viewport index is implementation-defined on %s: green %u px%s, orange %u px%s; "
          "%s\n",
          test, g.dev_name, green.n, gbox, orange.n, obox, where);
}

/* 多视口各自的深度范围 + 深度夹取：两个视口左右各半幅，0 号视口的深度范围 [0.0, 0.5]、1 号 [0.5, 1.0]；
 * 顶点段把 z 取 1.5（NDC 的 [0,1] 之上）。夹取打开时图元不被 z 裁掉，写进去的深度按所属视口的 maxDepth
 * 夹成 0.5 与 1.0；深度测试 LESS 对清成 1.0 的深度：0.5 < 1.0 过、1.0 < 1.0 不过，所以左半是图元颜色、
 * 右半保持清屏色。夹取关掉时两块都被 z 裁掉，整幅清屏色。
 * 判据：第一笔左半 RED、右半清屏色（夹取与按视口夹到这个值都对才成立——不夹取时左半也是清屏色，
 * 视口深度范围被忽略时右半也是图元颜色）；第二笔整幅清屏色（证明图元本身在 [0,1] 之外）。 */
static void
run_depthclamp(void)
{
   const char *test = "raster-vport-depthclamp";
   const float half = (float)(CANVAS / 2u);
   VkViewport vp[2];
   VkRect2D sc[2];
   shape_t sh[1];
   uint32_t bad = 0;
   double ms;

   memset(vp, 0, sizeof(vp));
   vp[0].width = half;
   vp[0].height = (float)CANVAS;
   vp[0].minDepth = 0.0f;
   vp[0].maxDepth = 0.5f;
   vp[1].x = half;
   vp[1].width = half;
   vp[1].height = (float)CANVAS;
   vp[1].minDepth = 0.5f;
   vp[1].maxDepth = 1.0f;
   memset(sc, 0, sizeof(sc));
   sc[0].extent.width = CANVAS / 2u;
   sc[0].extent.height = CANVAS;
   sc[1].offset.x = (int32_t)(CANVAS / 2u);
   sc[1].extent.width = CANVAS / 2u;
   sc[1].extent.height = CANVAS;

   vtx_reset();
   vtx_fullscreen(RED_RGBA);   /* 实例 0：视口号 0，左半 */
   vtx_fullscreen(GREEN_RGBA); /* 实例 1：视口号 1，右半 */
   vtx_upload();

   /* 第一笔：夹取打开。左半 RED，右半清屏色 */
   begin_recording();
   begin_pass_depth();
   bind_pipe(P_RAST_VP_DEPTH_CLAMP);
   vkCmdSetViewport(g.cmd, 0, 2, vp);
   vkCmdSetScissor(g.cmd, 0, 2, sc);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 3, 1);
   ms = end_render_and_wait(IMG_SINGLE, 1, test);
   {
      shape_t half_sh[2];
      sh_rect(&half_sh[0], 0.0f, 0.0f, half, (float)CANVAS, RED_RGBA);
      sh_rect(&half_sh[1], half, 0.0f, (float)CANVAS, (float)CANVAS, CLEAR_RGBA);
      bad += verify_image(test, (const uint8_t *)g.map[BUF_READBACK], half_sh, 2);
   }

   /* 第二笔：夹取关掉。z 在 [0,1] 之外，两块都被裁掉，整幅清屏色 */
   begin_recording();
   begin_pass_depth();
   bind_pipe(P_RAST_VP_DEPTH_NOCLAMP);
   vkCmdSetViewport(g.cmd, 0, 2, vp);
   vkCmdSetScissor(g.cmd, 0, 2, sc);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 3, 1);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);
   sh_rect(&sh[0], 0.0f, 0.0f, (float)CANVAS, (float)CANVAS, CLEAR_RGBA);
   bad += verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 1);

   printf("    %s: viewport 0 depth range [0, 0.5], viewport 1 [0.5, 1], vertex z 1.5: with clamping the left half "
          "is drawn (depth clamped to 0.5, passes LESS against the cleared 1.0) and the right half is not (clamped "
          "to 1.0); without clamping both halves are clipped\n", test);
   report(test, bad, ms);
}


/* 层号：顶点段按实例号写层号，4 层帧缓冲每层只有本实例的图元。
 * 实例号沿 x 右移 8 像素，层号写错时读回的那一层会看到别的实例的图元。
 * indirect 非 0 时用 vkCmdDrawIndirect 画，核对两条绘制路径的层号相同 */
static void
run_layer_vs(int indirect)
{
   const char *test = indirect ? "raster-layer-indirect" : "raster-layer";
   shape_t sh[LAYERS];
   vtx_reset();
   vtx_tri(6.0f, 20.0f, 30.0f, 20.0f, 30.0f, 44.0f, MAGENTA_RGBA);
   vtx_upload();
   for (uint32_t l = 0; l < LAYERS; l++) {
      const float dx = 8.0f * (float)l;
      sh_tri(&sh[l], 6.0f + dx, 20.0f, 30.0f + dx, 20.0f, 30.0f + dx, 44.0f, MAGENTA_RGBA);
   }
   if (indirect) {
      VkDrawIndirectCommand *di = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
      memset(di, 0, sizeof(*di));
      di->vertexCount = 3;
      di->instanceCount = LAYERS;
      di->firstVertex = 0;
      di->firstInstance = 0;
      flush_mem(BUF_INDIRECT);
   }

   begin_render(FB_LAYERED);
   bind_pipe(P_RAST_LAYER);
   if (indirect)
      vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   else
      vkCmdDraw(g.cmd, 3, LAYERS, 0, 0);
   const double ms = end_render_and_wait(IMG_LAYERED, LAYERS, test);

   uint32_t bad = 0;
   for (uint32_t l = 0; l < LAYERS; l++) {
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK] + (size_t)l * CANVAS * CANVAS * 4u;
      char name[40];
      snprintf(name, sizeof(name), "%s[%u]", test, l);
      bad += verify_image(name, img, &sh[l], 1);
   }
   report(test, bad, ms);
}

/* 非多视图渲染里的视图号：渲染通道没有打开多视图，帧缓冲 4 层，几何段把图元写进第 2 层，
 * 片元段输出（图元的红, 图元的绿, 0.25 × gl_ViewIndex）。规范规定这种渲染里 gl_ViewIndex 是 0，
 * 第 2 层的三角形应是（40, 200, 0）；实现把层号当成视图号时蓝色是 128。其余三层是清屏色 */
static void
run_layer_viewindex(void)
{
   const char *test = "raster-layer-viewindex";
   static const uint8_t want[4] = {40, 200, 0, 255}; /* GREEN_RGBA 的红、绿，蓝色为 0 */
   const uint32_t layer = 2;                         /* 与 rast_layer_vi.geom 写的层号一致 */
   shape_t sh;
   vtx_reset();
   vtx_tri(16.0f, 16.0f, 48.0f, 16.0f, 48.0f, 48.0f, GREEN_RGBA);
   vtx_upload();
   sh_tri(&sh, 16.0f, 16.0f, 48.0f, 16.0f, 48.0f, 48.0f, want);

   begin_render(FB_LAYERED);
   bind_pipe(P_RAST_LAYER_VI);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_LAYERED, LAYERS, test);

   uint32_t bad = 0;
   for (uint32_t l = 0; l < LAYERS; l++) {
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK] + (size_t)l * CANVAS * CANVAS * 4u;
      char name[40];
      snprintf(name, sizeof(name), "%s[%u]", test, l);
      bad += verify_image(name, img, &sh, l == layer ? 1 : 0);
   }
   report(test, bad, ms);
}

/* 裁剪距离：0 号取 NDC 的 x，图元在 x < 0 的一半被裁掉。裁剪点落在 x = 0 这条像素边界上，
 * 没有半像素的取整歧义：左半幅是清屏色，右半幅是图元颜色 */
static void
run_clip(void)
{
   shape_t sh;
   vtx_reset();
   vtx_fullscreen(GREEN_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_RAST_CLIP);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "raster-clip8");

   /* 右半幅是图元颜色；左半幅不在任何形状里，按清屏色判 */
   sh_rect(&sh, 32.0f, 0.0f, 64.0f, 64.0f, GREEN_RGBA);
   const uint32_t bad = verify_image("raster-clip8", (const uint8_t *)g.map[BUF_READBACK], &sh, 1);
   report("raster-clip8", bad, ms);
}

/* 剔除距离：0 号取 NDC 的 x。三个顶点都在负侧的图元整块剔除（左上象限），都在正侧的正常画（右上象限） */
static void
run_cull(void)
{
   shape_t sh;
   vtx_reset();
   vtx_tri(36.0f, 4.0f, 60.0f, 4.0f, 60.0f, 28.0f, GREEN_RGBA);  /* x 全在右半：剔除距离都为正 */
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);    /* x 全在左半：剔除距离都为负 */
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_RAST_CULL);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, "raster-cull8");

   /* 只有右上半的三角形在；左上半整个是清屏色 */
   sh_tri(&sh, 36.0f, 4.0f, 60.0f, 4.0f, 60.0f, 28.0f, GREEN_RGBA);
   const uint32_t bad = verify_image("raster-cull8", (const uint8_t *)g.map[BUF_READBACK], &sh, 1);
   report("raster-cull8", bad, ms);
}

/* 线框与点填充：4 个象限各画一个三角形，剔除模式与正面方向的各种组合都走一遍。
 *
 * 正面方向是 COUNTER_CLOCKWISE（cw 为 0）时，屏幕上逆时针的顶点序是正面、顺时针的是背面。
 * 本程序的像素 y 向下，与帧缓冲坐标同向，所以下面两组顶点序按屏幕上看到的方向分：
 *   顶点序 A：(4,4)(28,4)(28,28)   屏幕上顺时针 → 背面
 *   顶点序 B：(36,36)(60,60)(60,36) 反过来 → 正面
 * 五次绘制：
 *   象限 0：A + cullMode NONE     → 两种正面方向都画出来
 *   象限 1：a1 + cullMode BACK、b1 + cullMode FRONT
 *   象限 2：a2 + cullMode FRONT
 *   象限 3：b + cullMode BACK
 * cw 为 0 时象限 1 的两次都被剔除、象限 2 与 3 画出来；cw 为 1（正面方向 CLOCKWISE）时反过来：
 * 象限 1 的两次都活下来（b1 后画，落的是 b1 的颜色），象限 2 与 3 被剔除。同一组顶点序换正面方向，
 * 正面与背面的判定就反了，画出来的象限也跟着反。
 *
 * line_mode 非 0 时用多边形模式 LINE（判三条边上有颜色、内部是清屏色），0 时用 POINT（判三个顶点上有
 * 1 像素的点、内部是清屏色）。点大小由 rast_fill.vert 写成 1.0 */
static void
run_fill(int line_mode, int cw)
{
   char test[40];
   snprintf(test, sizeof(test), "raster-fill-%s%s", line_mode ? "line" : "point", cw ? "-cw" : "");
   /* 三角形的三个顶点（像素坐标）。a1 在右上象限、a2 在左下象限、b1 是 a1 的顶点序反过来、b 在右下象限 */
   static const float tri_a[3][2] = {{4.0f, 4.0f}, {28.0f, 4.0f}, {28.0f, 28.0f}};
   static const float tri_a1[3][2] = {{36.0f, 4.0f}, {60.0f, 4.0f}, {60.0f, 28.0f}};
   static const float tri_a2[3][2] = {{4.0f, 36.0f}, {28.0f, 36.0f}, {28.0f, 60.0f}};
   static const float tri_b1[3][2] = {{36.0f, 4.0f}, {60.0f, 28.0f}, {60.0f, 4.0f}};
   static const float tri_b[3][2] = {{36.0f, 36.0f}, {60.0f, 60.0f}, {60.0f, 36.0f}};
   /* 四个象限的三角形、颜色与"这一象限的图元有没有活下来"。象限 1 的 a1 与 b1 是同一个三角形，
     两个都活下来时落在同一处、看到的是后画的 b1 */
   const float *tris[4] = {&tri_a[0][0], &tri_a1[0][0], &tri_a2[0][0], &tri_b[0][0]};
   const uint8_t *cols[4] = {RED_RGBA, ORANGE_RGBA, BLUE_RGBA, YELLOW_RGBA};
   static const float blocks[4][4] = {{0.0f, 0.0f, 32.0f, 32.0f},
                                      {32.0f, 0.0f, 64.0f, 32.0f},
                                      {0.0f, 32.0f, 32.0f, 64.0f},
                                      {32.0f, 32.0f, 64.0f, 64.0f}};
   const int drawn[4] = {1, cw, !cw, !cw};
   const int base = P_RAST_FILL + (line_mode ? 0 : 8) + (cw ? 4 : 0);

   vtx_reset();
   /* 顶点缓冲里按绘制次序排：a、a1、a2、b1、b */
   vtx_tri(tri_a[0][0], tri_a[0][1], tri_a[1][0], tri_a[1][1], tri_a[2][0], tri_a[2][1], RED_RGBA);
   vtx_tri(tri_a1[0][0], tri_a1[0][1], tri_a1[1][0], tri_a1[1][1], tri_a1[2][0], tri_a1[2][1], GREEN_RGBA);
   vtx_tri(tri_a2[0][0], tri_a2[0][1], tri_a2[1][0], tri_a2[1][1], tri_a2[2][0], tri_a2[2][1], BLUE_RGBA);
   vtx_tri(tri_b1[0][0], tri_b1[0][1], tri_b1[1][0], tri_b1[1][1], tri_b1[2][0], tri_b1[2][1], ORANGE_RGBA);
   vtx_tri(tri_b[0][0], tri_b[0][1], tri_b[1][0], tri_b[1][1], tri_b[2][0], tri_b[2][1], YELLOW_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(base + 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0); /* 象限 0：顶点序 A + cullMode NONE，画出来 */
   bind_pipe(base + 1);
   vkCmdDraw(g.cmd, 3, 1, 3, 0); /* 象限 1：a1 + cullMode BACK */
   bind_pipe(base + 2);
   vkCmdDraw(g.cmd, 3, 1, 9, 0); /* 象限 1：b1 + cullMode FRONT */
   vkCmdDraw(g.cmd, 3, 1, 6, 0); /* 象限 2：a2 + cullMode FRONT */
   bind_pipe(base + 1);
   vkCmdDraw(g.cmd, 3, 1, 12, 0); /* 象限 3：b + cullMode BACK */
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];

   uint32_t bad = 0;
   for (int k = 0; k < 4; k++) {
      const float *t = tris[k];
      const float xs[3] = {t[0], t[2], t[4]};
      const float ys[3] = {t[1], t[3], t[5]};
      if (!drawn[k]) {
         /* 被剔除的象限：整块是清屏色，一个像素都不能亮 */
         const uint32_t n = px_count_nonclear(img, blocks[k][0], blocks[k][1], blocks[k][2], blocks[k][3]);
         if (n != 0) {
            if (bad < MAX_REPORT)
               printf("    %s: quadrant %d: %u pixel(s) of a culled primitive\n", test, k, n);
            bad++;
         }
         continue;
      }
      if (line_mode) {
         bad += check_tri_edges(test, img, xs, ys, cols[k]);
      } else {
         /* 多边形模式 POINT：三个顶点各画一个点，±1 像素里要能找到 */
         for (int v = 0; v < 3; v++) {
            if (!px_find(img, xs[v], ys[v], 1, cols[k])) {
               if (bad < MAX_REPORT)
                  printf("    %s: quadrant %d: no point at vertex (%.0f,%.0f)\n", test, k, xs[v], ys[v]);
               bad++;
            }
         }
      }
      bad += check_tri_hollow(test, img, xs, ys, 3.0f);
   }
   report(test, bad, ms);
}

/* 剔除模式 FRONT_AND_BACK：正面与背面都剔除，两种绕向都画不出来，整幅是清屏色 */
static void
run_fill_both(int line_mode)
{
   char test[40];
   snprintf(test, sizeof(test), "raster-fill-%s-both", line_mode ? "line" : "point");
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);       /* 顶点序 A：屏幕顺时针 */
   vtx_tri(36.0f, 36.0f, 60.0f, 60.0f, 60.0f, 36.0f, YELLOW_RGBA); /* 顶点序 B：反过来 */
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_RAST_FILL + (line_mode ? 0 : 8) + 3); /* 正面方向 CCW，剔除模式 FRONT_AND_BACK */
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   /* 没有期望形状：整幅必须是清屏色 */
   const uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], NULL, 0);
   report(test, bad, ms);
}

/* 一张图像连同它的视图与内存一起毁，句柄清空：cleanup 只看句柄是否为空。
 * 采样位置项每换一个采样数要重建两张图，所以要能在运行中毁 */
static void
ms_image_destroy(int idx)
{
   if (g.view[idx] != VK_NULL_HANDLE) {
      vkDestroyImageView(g.dev, g.view[idx], NULL);
      g.view[idx] = VK_NULL_HANDLE;
   }
   if (g.img[idx] != VK_NULL_HANDLE) {
      vkDestroyImage(g.dev, g.img[idx], NULL);
      g.img[idx] = VK_NULL_HANDLE;
   }
   if (g.imem[idx] != VK_NULL_HANDLE) {
      vkFreeMemory(g.dev, g.imem[idx], NULL);
      g.imem[idx] = VK_NULL_HANDLE;
   }
}

/* 采样位置项的资源按采样数现建：0 号颜色附件是 n 倍多重采样，1 号是 1 采样的解析目标。
 * 采样数换了，图像、渲染通道、帧缓冲都要重建，所以每档做完就毁 */
static void
ms_resources_create(VkSampleCountFlagBits n)
{
   make_image_full(IMG_MS, 1, 0, n, 0);
   make_image_full(IMG_RESOLVE, 1, 0, VK_SAMPLE_COUNT_1_BIT, 1);

   VkAttachmentDescription att[2];
   memset(att, 0, sizeof(att));
   att[0].format = VK_FORMAT_R8G8B8A8_UNORM;
   att[0].samples = n;
   att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   att[1].format = VK_FORMAT_R8G8B8A8_UNORM;
   att[1].samples = VK_SAMPLE_COUNT_1_BIT;
   att[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; /* 解析附件不读旧内容，规范要求 DONT_CARE */
   att[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att[1].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   VkAttachmentReference ref[2];
   memset(ref, 0, sizeof(ref));
   ref[0].attachment = 0;
   ref[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   ref[1].attachment = 1;
   ref[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sp;
   memset(&sp, 0, sizeof(sp));
   sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sp.colorAttachmentCount = 1;
   sp.pColorAttachments = &ref[0];
   sp.pResolveAttachments = &ref[1];
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = VK_SUBPASS_EXTERNAL;
   dep.dstSubpass = 0;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   VkRenderPassCreateInfo rpci;
   memset(&rpci, 0, sizeof(rpci));
   rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   rpci.attachmentCount = 2;
   rpci.pAttachments = att;
   rpci.subpassCount = 1;
   rpci.pSubpasses = &sp;
   rpci.dependencyCount = 1;
   rpci.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &rpci, NULL, &g.rp_ms));

   const VkImageView atts[2] = {g.view[IMG_MS], g.view[IMG_RESOLVE]};
   VkFramebufferCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fci.renderPass = g.rp_ms;
   fci.attachmentCount = 2;
   fci.pAttachments = atts;
   fci.width = CANVAS;
   fci.height = CANVAS;
   fci.layers = 1;
   VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &g.fb[FB_MS]));
}

static void
ms_resources_destroy(void)
{
   if (g.fb[FB_MS] != VK_NULL_HANDLE) {
      vkDestroyFramebuffer(g.dev, g.fb[FB_MS], NULL);
      g.fb[FB_MS] = VK_NULL_HANDLE;
   }
   if (g.rp_ms != VK_NULL_HANDLE) {
      vkDestroyRenderPass(g.dev, g.rp_ms, NULL);
      g.rp_ms = VK_NULL_HANDLE;
   }
   ms_image_destroy(IMG_MS);
   ms_image_destroy(IMG_RESOLVE);
}

/* 采样位置：n 倍多重采样加自定义位置表。画一条跨像素的斜边（顶点 (0,0)(64,0)(64,64)），
 * 每个像素按表里的 n 个采样点算覆盖数，解析后的颜色是清屏色与图元颜色按覆盖数混合。
 * 硬件不按这张表光栅化时，中段那一条的覆盖数对不上，逐像素比对不通过 */
static uint32_t
verify_msaa(const char *test, const uint8_t *img, const VkSampleLocationEXT *loc, uint32_t nloc, const uint8_t *col)
{
   uint32_t bad = 0;
   for (int j = 0; j < (int)CANVAS; j++) {
      for (int i = 0; i < (int)CANVAS; i++) {
         /* 斜边是 y = x：采样点 (i + sx, j + sy) 在三角形里当且仅当 j + sy <= i + sx */
         uint32_t n = 0;
         for (uint32_t k = 0; k < nloc; k++)
            if ((float)(j - i) <= loc[k].x - loc[k].y)
               n++;
         const uint8_t *got = img + ((size_t)j * CANVAS + (size_t)i) * 4u;
         int ok = 1;
         for (int c = 0; c < 3; c++) {
            const double want = ((double)CLEAR_RGBA[c] * (double)(nloc - n) + (double)col[c] * (double)n) / (double)nloc;
            if (fabs((double)got[c] - want) > 2.0)
               ok = 0;
         }
         if (!ok) {
            if (bad < MAX_REPORT)
               printf("    %s: px(%d,%d) %u of %u samples covered: got %u,%u,%u want %.1f,%.1f,%.1f\n", test, i, j, n,
                      nloc, got[0], got[1], got[2],
                      ((double)CLEAR_RGBA[0] * (double)(nloc - n) + (double)col[0] * (double)n) / (double)nloc,
                      ((double)CLEAR_RGBA[1] * (double)(nloc - n) + (double)col[1] * (double)n) / (double)nloc,
                      ((double)CLEAR_RGBA[2] * (double)(nloc - n) + (double)col[2] * (double)n) / (double)nloc);
            bad++;
         }
      }
   }
   return bad;
}

/* 采样位置项：n 倍多重采样、自定义位置表、解析后读回。n 由调用方按设备报的采样数挑，资源与管线按时建 */
static void
run_sample_locations(uint32_t n)
{
   char test[40];
   snprintf(test, sizeof(test), "raster-sloc-%u", n);
   const int slot = ms_slot(n);
   ms_locations_fill(n);
   ms_resources_create((VkSampleCountFlagBits)n);
   VkSampleLocationsInfoEXT sli;
   ms_locations_info(&sli, n);
   VkPipelineSampleLocationsStateCreateInfoEXT sls;
   memset(&sls, 0, sizeof(sls));
   sls.sType = VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT;
   sls.sampleLocationsEnable = VK_TRUE;
   sls.sampleLocationsInfo = sli;
   /* 采样位置按管线状态给，绘制时不必另外设。顶点段用普通的 geom_vs，不用 rast_fill：
     填充那一项缺 fillModeNonSolid 时那份模块不建，而采样位置这一项与填充模式无关，不该跟着一起跳 */
   make_pipeline_raster(P_RAST_MS + slot, SH_VS, -1, SH_FS, 1, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                        VK_FRONT_FACE_COUNTER_CLOCKWISE, (VkSampleCountFlagBits)n, &sls, g.rp_ms);

   vtx_reset();
   vtx_tri(0.0f, 0.0f, 64.0f, 0.0f, 64.0f, 64.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   {
      VkClearValue cv[2];
      memset(cv, 0, sizeof(cv));
      cv[0].color.float32[0] = (float)CLEAR_RGBA[0] / 255.0f;
      cv[0].color.float32[1] = (float)CLEAR_RGBA[1] / 255.0f;
      cv[0].color.float32[2] = (float)CLEAR_RGBA[2] / 255.0f;
      cv[0].color.float32[3] = 1.0f;
      cv[1].color.float32[3] = 1.0f;
      VkRenderPassBeginInfo rbi;
      memset(&rbi, 0, sizeof(rbi));
      rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
      rbi.renderPass = g.rp_ms;
      rbi.framebuffer = g.fb[FB_MS];
      rbi.renderArea.offset.x = 0;
      rbi.renderArea.offset.y = 0;
      rbi.renderArea.extent.width = CANVAS;
      rbi.renderArea.extent.height = CANVAS;
      rbi.clearValueCount = 2;
      rbi.pClearValues = cv;
      /* 设备不报 variableSampleLocations 时，一个子通道内的采样位置不能变：规范要求渲染通道开始时
       * 就把管线要用的那份位置登记进 pPostSubpassSampleLocations。不登记时校验层在
       * vkCmdBindPipeline 处按 VUID-vkCmdBindPipeline-variableSampleLocations-01525 报错（Intel 报） */
      VkSubpassSampleLocationsEXT psl;
      VkRenderPassSampleLocationsBeginInfoEXT rpsl;
      if (!g.sl_props.variableSampleLocations) {
         memset(&psl, 0, sizeof(psl));
         psl.subpassIndex = 0;
         ms_locations_info(&psl.sampleLocationsInfo, n);
         memset(&rpsl, 0, sizeof(rpsl));
         rpsl.sType = VK_STRUCTURE_TYPE_RENDER_PASS_SAMPLE_LOCATIONS_BEGIN_INFO_EXT;
         rpsl.postSubpassSampleLocationsCount = 1;
         rpsl.pPostSubpassSampleLocations = &psl;
         rbi.pNext = &rpsl;
      }
      vkCmdBeginRenderPass(g.cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   }
   set_canvas_state();
   bind_pipe(P_RAST_MS + slot);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   /* 解析目标在渲染通道收尾时写好、布局转成 TRANSFER_SRC_OPTIMAL，与单采样的读回走同一条路 */
   const double ms = end_render_and_wait(IMG_RESOLVE, 1, test);
   const uint32_t bad = verify_msaa(test, (const uint8_t *)g.map[BUF_READBACK], g_ms_loc, n, GREEN_RGBA);
   report(test, bad, ms);
   /* 资源与这条管线只对这一个采样数有效，做完就毁：下一个采样数另建 */
   ms_resources_destroy();
   vkDestroyPipeline(g.dev, g.pipe[P_RAST_MS + slot], NULL);
   g.pipe[P_RAST_MS + slot] = VK_NULL_HANDLE;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 有副作用的顶点着色器（-sidefx）
 *
 * 顶点段与几何段各写一个存储缓冲（按顶点号或调用号放一个算出来的值）并各做一次原子加 1，两项结果都从存储缓冲
 * 读回。判据按规范（VkPhysicalDeviceFeatures.vertexPipelineStoresAndAtomics）：
 *   - 非索引绘制时每个顶点的号唯一，实现没有多运行调用的余地，原子计数按精确值判：顶点数 × 实例数。
 *   - 带索引时实现可以按索引逐个调用、也可以只对每个不同的索引调用一次，还可以多运行（越界挡线程、重复索引），
 *     所以只判范围：不少于不同索引的个数，不多于索引数 × 实例数。
 *   - 几何段可以多运行调用（越界挡线程、空图元），所以原子计数按"不少于调用数"判，存储只核对图元号在
 *     输入图元个数以内的槽；多出来的调用写到的槽不判。
 * ------------------------------------------------------------------------------------------------------------------ */
/* 着色器写进槽的算式。这两个函数必须与 sidefx_vs.vert、sidefx_gs.geom 里的算式一致 */
static uint32_t
sfx_vs_value(uint32_t id)
{
   return id * 3u + 1u;
}

static uint32_t
sfx_gs_value(uint32_t prim)
{
   return prim * 7u + 3u;
}

/* 槽全填哨兵、原子计数清零：每个用例都从"没写过"开始 */
static void
sfx_clear(void)
{
   uint32_t *store = (uint32_t *)g.map[BUF_SFX_STORE];
   for (uint32_t i = 0; i < SIDEFX_STORE_LEN; i++)
      store[i] = SIDEFX_SENTINEL;
   *(uint32_t *)g.map[BUF_SFX_CNT] = 0;
   flush_mem(BUF_SFX_STORE);
   flush_mem(BUF_SFX_CNT);
}

/* 把两个存储缓冲绑到当前图形管线：0 号是槽数组、1 号是原子计数。
 * 必须先绑管线：vkCmdBindDescriptorSets 的布局要与当前管线的布局兼容 */
static void
sfx_bind_store(void)
{
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pl_sfx, 0, 1, &g.dset_sfx, 0, NULL);
}

static uint32_t
sfx_counter(void)
{
   return *(const uint32_t *)g.map[BUF_SFX_CNT];
}

static const uint32_t *
sfx_store(void)
{
   return (const uint32_t *)g.map[BUF_SFX_STORE];
}

/* 顶点段两项用的画面：两个不相交的三角形（6 个顶点）。位置不按实例错开，画几个实例画面都一样 */
static void
sfx_scene_vs(shape_t *sh)
{
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 36.0f, 60.0f, 60.0f, 60.0f, 36.0f, GREEN_RGBA);
   vtx_upload();
   sh_tri(&sh[0], 4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f, RED_RGBA);
   sh_tri(&sh[1], 36.0f, 36.0f, 60.0f, 60.0f, 60.0f, 36.0f, GREEN_RGBA);
}

/* 几何段两项用的画面：四个象限各一个三角形（12 个顶点），图元号 0～3 与象限一一对应。
 * 几何段原样输出输入的三角形，所以带几何段的画面与不带的一样 */
static void
sfx_scene_gs(shape_t *sh)
{
   static const float tri[4][6] = {
      {4.0f, 4.0f, 28.0f, 4.0f, 28.0f, 28.0f},
      {36.0f, 4.0f, 60.0f, 4.0f, 60.0f, 28.0f},
      {4.0f, 36.0f, 28.0f, 36.0f, 28.0f, 60.0f},
      {36.0f, 36.0f, 60.0f, 36.0f, 60.0f, 60.0f},
   };
   const uint8_t *cols[4] = {RED_RGBA, GREEN_RGBA, BLUE_RGBA, YELLOW_RGBA};
   vtx_reset();
   for (int k = 0; k < 4; k++)
      vtx_tri(tri[k][0], tri[k][1], tri[k][2], tri[k][3], tri[k][4], tri[k][5], cols[k]);
   vtx_upload();
   for (int k = 0; k < 4; k++)
      sh_tri(&sh[k], tri[k][0], tri[k][1], tri[k][2], tri[k][3], tri[k][4], tri[k][5], cols[k]);
}

/* 有副作用的顶点着色器组的两条管线：管线布局是带那两个存储缓冲的 g.pl_sfx。sh_gs < 0 表示没有几何段 */
static void
make_pipeline_sidefx(int idx, int sh_vs, int sh_gs)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = sh_gs;
   d.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_sfx;
   make_pipe_desc(idx, sh_vs, SH_FS, &d);
}

/* gs-inst-diag 的管线：点列表、0 号绑定按实例前进（与 gs-inst-attr 相同），几何段写存储缓冲，
 * 所以管线布局是带存储缓冲的 g.pl_sfx */
static void
make_pipeline_inst_diag(int idx)
{
   pipe_desc d;
   memset(&d, 0, sizeof(d));
   d.sh_gs = SH_INST_DIAG_GS;
   d.topo = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
   d.rp = g.rp;
   d.viewport_count = 1;
   d.samples = VK_SAMPLE_COUNT_1_BIT;
   d.polygon = VK_POLYGON_MODE_FILL;
   d.cull = VK_CULL_MODE_NONE;
   d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   d.layout = g.pl_sfx;
   d.per_instance = 1;
   make_pipe_desc(idx, SH_INST_DIAG_VS, SH_FS, &d);
}

/* 顶点段原子计数，非索引绘制：6 个顶点 × 3 个实例，计数必须是 18 */
static void
run_sfx_vs_atomic(void)
{
   const char *test = "sidefx-vs-atomic";
   const uint32_t nvtx = 6, ninst = 3;
   shape_t sh[2];
   sfx_scene_vs(sh);
   sfx_clear();

   begin_render(FB_SINGLE);
   bind_pipe(P_SIDEFX_VS);
   sfx_bind_store();
   vkCmdDraw(g.cmd, nvtx, ninst, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2);
   const uint32_t got = sfx_counter(), want = nvtx * ninst;
   if (got != want) {
      printf("    %s: counter is %u, want %u (vertices %u x instances %u)\n", test, got, want, nvtx, ninst);
      bad++;
   }
   report(test, bad, ms);
}

/* 顶点段原子计数，带索引与 3 个实例：12 个索引、6 个不同的索引。实现按每个索引调用时是 36，
 * 按每个不同的索引调用时是 6，两者都对；超出这个范围的判不通过 */
static void
run_sfx_vs_indexed(void)
{
   const char *test = "sidefx-vs-indexed";
   static const uint16_t idx16[12] = {0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5};
   const uint32_t nidx = 12, ndistinct = 6, ninst = 3;
   shape_t sh[2];
   sfx_scene_vs(sh);
   memcpy(g.map[BUF_IDX16], idx16, sizeof(idx16));
   flush_mem(BUF_IDX16);
   sfx_clear();

   begin_render(FB_SINGLE);
   bind_pipe(P_SIDEFX_VS);
   sfx_bind_store();
   vkCmdBindIndexBuffer(g.cmd, g.buf[BUF_IDX16], 0, VK_INDEX_TYPE_UINT16);
   vkCmdDrawIndexed(g.cmd, nidx, ninst, 0, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2);
   const uint32_t got = sfx_counter(), lo = ndistinct, hi = nidx * ninst;
   if (got < lo || got > hi) {
      printf("    %s: counter is %u, want %u..%u (distinct indices %u, indices %u x instances %u)\n", test, got, lo,
             hi, ndistinct, nidx, ninst);
      bad++;
   }
   printf("    %s: counter %u in %u..%u (distinct indices %u, indices %u x instances %u)\n", test, got, lo, hi,
          ndistinct, nidx, ninst);
   report(test, bad, ms);
}

/* 顶点段写存储：按顶点号核对写入的值。2 个实例写的是同一批槽、同一个值，
 * 所以实现若把"第几次调用"当成值写进去，这里的取值就对不上 */
static void
run_sfx_vs_store(void)
{
   const char *test = "sidefx-vs-store";
   const uint32_t nvtx = 6, ninst = 2;
   shape_t sh[2];
   sfx_scene_vs(sh);
   sfx_clear();

   begin_render(FB_SINGLE);
   bind_pipe(P_SIDEFX_VS);
   sfx_bind_store();
   vkCmdDraw(g.cmd, nvtx, ninst, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint32_t *store = sfx_store();
   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2);
   uint32_t nbad = 0;
   for (uint32_t i = 0; i < nvtx; i++) {
      if (store[i] != sfx_vs_value(i)) {
         if (nbad < MAX_REPORT)
            printf("    %s: store[%u] is 0x%08x, want 0x%08x\n", test, i, store[i], sfx_vs_value(i));
         nbad++;
      }
   }
   /* 顶点号以外的槽一个都不该被写：写了说明实现按别的号取槽（例如按实例号或按线程号） */
   for (uint32_t i = nvtx; i < SIDEFX_STORE_LEN; i++) {
      if (store[i] != SIDEFX_SENTINEL) {
         if (nbad < MAX_REPORT)
            printf("    %s: store[%u] is 0x%08x, want the sentinel 0x%08x (nothing writes past vertex %u)\n", test, i,
                   store[i], SIDEFX_SENTINEL, nvtx - 1u);
         nbad++;
      }
   }
   if (nbad != 0)
      printf("    %s: %u of %u slots wrong\n", test, nbad, SIDEFX_STORE_LEN);
   bad += nbad;
   report(test, bad, ms);
}

/* 几何段的存储：按调用号（gl_PrimitiveIDIn）核对写入的值。4 个输入图元，每个图元号的槽只有一个取值；
 * 图元号超出输入图元个数的槽由多运行的调用写出，不判。
 * 用 1 个实例：几何段的顶点段是 geom_vs，它按实例号把位置沿 x 错开 16 像素，多个实例会互相盖住，
 * 四个象限的画面就对不上了 */
static void
run_sfx_gs_store(void)
{
   const char *test = "sidefx-gs-store";
   const uint32_t nprim = 4;
   shape_t sh[4];
   sfx_scene_gs(sh);
   sfx_clear();

   begin_render(FB_SINGLE);
   bind_pipe(P_SIDEFX_GS);
   sfx_bind_store();
   vkCmdDraw(g.cmd, 3u * nprim, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint32_t *store = sfx_store();
   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4);
   uint32_t nbad = 0;
   for (uint32_t i = 0; i < nprim; i++) {
      if (store[i] != sfx_gs_value(i)) {
         if (nbad < MAX_REPORT)
            printf("    %s: store[%u] is 0x%08x, want 0x%08x\n", test, i, store[i], sfx_gs_value(i));
         nbad++;
      }
   }
   if (nbad != 0)
      printf("    %s: %u of %u primitive slots wrong\n", test, nbad, nprim);
   printf("    %s: store[0..%u] = 0x%08x 0x%08x 0x%08x 0x%08x\n", test, nprim - 1u, store[0], store[1], store[2],
          store[3]);
   bad += nbad;
   report(test, bad, ms);
}

/* 几何段的原子计数：4 个输入三角形、1 个实例，调用数不少于 4。
 * 实现可以多运行调用（越界挡线程、空图元、位置与 varying 两段各运行一遍），所以只判下界 */
static void
run_sfx_gs_atomic(void)
{
   const char *test = "sidefx-gs-atomic";
   const uint32_t nprim = 4;
   shape_t sh[4];
   sfx_scene_gs(sh);
   sfx_clear();

   begin_render(FB_SINGLE);
   bind_pipe(P_SIDEFX_GS);
   sfx_bind_store();
   vkCmdDraw(g.cmd, 3u * nprim, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4);
   const uint32_t got = sfx_counter();
   if (got < nprim || got > SIDEFX_ATOMIC_MAX) {
      printf("    %s: counter is %u, want %u..%u (input primitives %u)\n", test, got, nprim, SIDEFX_ATOMIC_MAX, nprim);
      bad++;
   }
   printf("    %s: counter %u for %u input primitives\n", test, got, nprim);
   report(test, bad, ms);
}

/* ------------------------------------------------------------------------------------------------------------------
 * gs-inst-diag：几何路径上逐实例属性的诊断（-gs 组，要 vertexPipelineStoresAndAtomics）
 *
 * 画面与 gs-inst-attr 同一种：1 个顶点的点列表，位置与颜色取自按实例前进的顶点缓冲，几何段把点扩成方块。
 * 顶点段另把 gl_InstanceIndex 与两个属性原值交给几何段，几何段按"实例号 & 7"分槽写进存储缓冲（布局见
 * inst_diag_gs.geom）。依次画 1、2、4 个实例（行前缀 gs-inst-diag-1、-2、-4）：
 *   - 1 个实例的那一次标定"每个实例被几何段见到几次"k（实现可以多运行几何段，例如按输出顶点重运行）；
 *   - 每一次逐实例打印：几何段见到几次、gl_InstanceIndex、取到的位置与颜色是顶点缓冲第几项、画面上那个
 *     方块在不在；最后一行给结论：
 *       OK                每个实例见到 k 次、实例号对、取到自己那一项、方块都在
 *       INSTANCE-ID       几何段总共见到 n×k 次，分到各实例号的次数不对：实例号错了
 *       ATTRIBUTE         每个实例见到 k 次、实例号对，取到的不是自己那一项：逐实例属性取错
 *       MISSING-PRIMITIVE 几何段总共见到的少于 n×k 次：有实例没运行到几何段
 *       RASTER            几何段收到的数据都对，画面上缺方块：几何段之后的输出丢了
 *       UNKNOWN           以上都不是（例如几何段多运行、没有标定），看逐实例那几行
 * ------------------------------------------------------------------------------------------------------------------ */
#define DIAG_SLOTS 8u           /* 按实例号 & 7 分槽，与 inst_diag_gs.geom 一致 */
#define DIAG_REC_BASE 16u       /* 记录区起点（uint 下标），与 inst_diag_gs.geom 一致 */
#define DIAG_REC_WORDS 8u       /* 每条记录 8 个 uint */
#define DIAG_MARKER 0x1D1A6000u /* 记录的最后一个字：几何段写过这条记录 */
#define DIAG_ELEMENTS 4u        /* 顶点缓冲里的逐实例项数 */

/* 第 e 项的中心（像素）与颜色。方块边长 12 像素，四个互不重叠 */
static const struct {
   float x, y;
   const uint8_t *col;
} diag_elem[DIAG_ELEMENTS] = {
   {16.0f, 20.0f, RED_RGBA},
   {44.0f, 40.0f, GREEN_RGBA},
   {16.0f, 48.0f, BLUE_RGBA},
   {44.0f, 12.0f, YELLOW_RGBA},
};

/* 记录里的位置与颜色是顶点缓冲第几项（5 个 float 按位比）；都不是时返回 -1 */
static int
diag_match_element(const uint32_t *rec)
{
   for (uint32_t e = 0; e < DIAG_ELEMENTS; e++) {
      if (memcmp(&g.vtx[e * 5u], &rec[1], 5u * sizeof(float)) == 0)
         return (int)e;
   }
   return -1;
}

/* 画面上第 e 项的方块在不在：看方块中心那个像素是不是这一项的颜色（±1） */
static int
diag_square_present(const uint8_t *img, uint32_t e)
{
   const uint8_t *got = img + ((size_t)diag_elem[e].y * CANVAS + (size_t)diag_elem[e].x) * 4u;
   const uint8_t *want = diag_elem[e].col;
   for (int c = 0; c < 3; c++) {
      if (abs((int)got[c] - (int)want[c]) > 1)
         return 0;
   }
   return 1;
}

static float
diag_f(uint32_t bits)
{
   float f;
   memcpy(&f, &bits, sizeof(f));
   return f;
}

/* 画 n 个实例（firstInstance 0，第 i 个实例该取第 i 项），逐实例打印并给结论。k 是标定的次数：
 * n = 1 时由这一次标定并写回 *k。返回不符的个数（像素加上结论不是 OK 的 1） */
static uint32_t
run_inst_diag_pass(uint32_t n, uint32_t *k, double *ms)
{
   char test[32];
   snprintf(test, sizeof(test), "gs-inst-diag-%u", n);

   shape_t sh[DIAG_ELEMENTS];
   vtx_reset();
   for (uint32_t e = 0; e < DIAG_ELEMENTS; e++)
      vtx_add(diag_elem[e].x, diag_elem[e].y, diag_elem[e].col);
   for (uint32_t e = 0; e < n; e++)
      sh_rect(&sh[e], diag_elem[e].x - 6.0f, diag_elem[e].y - 6.0f, diag_elem[e].x + 6.0f, diag_elem[e].y + 6.0f,
              diag_elem[e].col);
   vtx_upload();

   /* 记录区填哨兵，次数槽清零 */
   sfx_clear();
   uint32_t *st = (uint32_t *)g.map[BUF_SFX_STORE];
   for (uint32_t s = 0; s < DIAG_SLOTS; s++)
      st[s] = 0;
   flush_mem(BUF_SFX_STORE);

   begin_render(FB_SINGLE);
   bind_pipe(P_INST_DIAG);
   sfx_bind_store();
   vkCmdDraw(g.cmd, 1, n, 0, 0);
   *ms += end_render_and_wait(IMG_SINGLE, 1, test);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   uint32_t bad = verify_image(test, img, sh, (int)n);
   const uint32_t *store = sfx_store();

   if (n == 1)
      *k = store[0];
   const uint32_t kk = *k;

   uint32_t total = 0;
   for (uint32_t s = 0; s < DIAG_SLOTS; s++)
      total += store[s];

   int dist_ok = 1, inst_ok = 1, elem_ok = 1, square_ok = 1;
   int wrong_inst = -1, wrong_elem = -2;
   for (uint32_t i = 0; i < n; i++) {
      const uint32_t *rec = &store[DIAG_REC_BASE + i * DIAG_REC_WORDS];
      const int written = rec[DIAG_REC_WORDS - 1u] == DIAG_MARKER;
      const int e = written ? diag_match_element(rec) : -1;
      const int present = diag_square_present(img, i);

      if (store[i] != kk)
         dist_ok = 0;
      if (!written || rec[0] != i)
         inst_ok = 0;
      if (written && rec[0] == i && e != (int)i && elem_ok) {
         elem_ok = 0;
         wrong_inst = (int)i;
         wrong_elem = e;
      }
      if (!present)
         square_ok = 0;

      if (!written) {
         printf("    %s: instance %u: the geometry stage never saw gl_InstanceIndex %u (%u time(s)), square %s\n", test,
                i, i, store[i], present ? "present" : "missing");
         continue;
      }
      printf("    %s: instance %u: geometry stage saw it %u time(s), gl_InstanceIndex %u, primitive %u, "
             "pos (%.4f,%.4f) col (%.3f,%.3f,%.3f) = element %d (want %u), square %s\n",
             test, i, store[i], rec[0], rec[6], (double)diag_f(rec[1]), (double)diag_f(rec[2]),
             (double)diag_f(rec[3]), (double)diag_f(rec[4]), (double)diag_f(rec[5]), e, i,
             present ? "present" : "missing");
   }
   /* 槽号不小于实例数的记录只能来自错的实例号 */
   for (uint32_t s = n; s < DIAG_SLOTS; s++) {
      if (store[s] == 0)
         continue;
      dist_ok = 0;
      const uint32_t *rec = &store[DIAG_REC_BASE + s * DIAG_REC_WORDS];
      printf("    %s: slot %u: geometry stage saw gl_InstanceIndex 0x%08x %u time(s), element %d\n", test, s, rec[0],
             store[s], rec[DIAG_REC_WORDS - 1u] == DIAG_MARKER ? diag_match_element(rec) : -1);
   }

   const char *verdict;
   char why[160];
   why[0] = '\0';
   if (kk == 0) {
      verdict = "UNKNOWN";
      snprintf(why, sizeof(why), "no calibration: the geometry stage wrote nothing for 1 instance");
   } else if (dist_ok && inst_ok && elem_ok && square_ok && bad == 0) {
      verdict = "OK";
   } else if (total < n * kk) {
      verdict = "MISSING-PRIMITIVE";
      snprintf(why, sizeof(why), "only %u of %u x %u geometry stage records: an instance never reached it", total,
               n, kk);
   } else if (total == n * kk && !dist_ok) {
      verdict = "INSTANCE-ID";
      snprintf(why, sizeof(why), "%u records as expected, spread over the wrong gl_InstanceIndex slots", total);
   } else if (total == n * kk && inst_ok && !elem_ok) {
      verdict = "ATTRIBUTE";
      snprintf(why, sizeof(why), "instance %d has gl_InstanceIndex %d but read element %d", wrong_inst, wrong_inst,
               wrong_elem);
   } else if (total == n * kk && inst_ok && elem_ok) {
      verdict = "RASTER";
      snprintf(why, sizeof(why), "the geometry stage got the right data, a square is missing in the image");
   } else {
      verdict = "UNKNOWN";
      snprintf(why, sizeof(why), "%u records for %u x %u, see the instance lines", total, n, kk);
   }
   printf("    %s: %u instance(s), %u geometry stage record(s) (want %u x %u), verdict %s%s%s\n", test, n, total, n,
          kk, verdict, why[0] ? ": " : "", why);

   return bad + (strcmp(verdict, "OK") != 0 ? 1u : 0u);
}

static void
run_inst_diag(void)
{
   const char *test = "gs-inst-diag";
   uint32_t k = 0, bad = 0;
   double ms = 0.0;

   bad += run_inst_diag_pass(1, &k, &ms);
   bad += run_inst_diag_pass(2, &k, &ms);
   bad += run_inst_diag_pass(4, &k, &ms);
   report(test, bad, ms);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 细分（-tess）
 *
 * 补丁控制点按像素坐标给，域着色器把它们插值成 NDC。细分级别走推常量，所以同一个模块能测 0、0.5、1、64、
 * 超过 64 与 NaN。判据的取法：
 *   - 域与覆盖：三角形域画满补丁三角形，四边形域画满补丁方块；形状以外是清屏色，边界 1 像素不判。
 *     等值线域只判"中列上正好 4 行有颜色、行距相等、都在补丁内、行间是清屏色"：行距按 v = i/(n-1) 还是
 *     v = i/n 取，规范没有规定到这一层，各实现不同，不判具体行号。
 *   - 间隔与点模式：多边形模式 POINT、点大小 1，每个细分顶点一个像素，数"有颜色的列数与行数"。
 *     列数 = 每边段数 + 1，段数是级别向上取到最近的整数（等距）、偶数（分数偶数）或奇数（分数奇数）：
 *     级别 5.4 时三种间隔分别给 6、6、7 段，级别 6.4 时给 7、8、7 段，所以两次合起来能分开三种间隔。
 *     四边形补丁取在像素中心上，等距间隔的顶点正好落在像素中心，一个点一个像素。
 *   - 级别：0 不出图元；0.5 与 1 都钳到 1 段，画满补丁；64 画满补丁。超过上限时查 TES 调用数，与上限
 *     相同且不为 0（多出的级别被钳掉）。NaN 按规范未定义，接受"不出图元"与"与级别 1 相同"两种结果。
 *   - 每补丁输出：三个补丁并排，级别与颜色都由外壳着色器从各自的控制点算出：0 号级别 0 不画，
 *     1、2 号级别 4 各画成自己的颜色。
 *   - 细分接几何着色器：三角形域级别 1 的一个三角形在重心画一个方块；等值线域级别 4 的 16 条线段
 *     各在中点画一个方块（每列 4 个），方块的颜色来自域着色器，位置来自几何段读到的输入图元顶点。
 *   - 细分加流输出：等值线域级别 4，4 条线、每条 4 段。流输出按图元写顶点，线段写 2 个顶点，
 *     所以查询判 16 个图元、缓冲里 32 个顶点：x 落在 5 个等距的列上（计数 4、8、8、8、4）、
 *     y 有 4 个不同取值，第 33 个顶点槽没被写过。
 *   - 间接绘制：vkCmdDrawIndirect 从缓冲取补丁数与首顶点，画第二个补丁（绿色），第一个补丁不画。
 *   - 统计：TCS 补丁数按精确值；TES 调用数按规范允许的范围（每个域点至少一次，上界给 4 倍）。
 * ------------------------------------------------------------------------------------------------------------------ */
typedef struct {
   float outer[4];
   float inner[4]; /* 只用前两个：两个内层级别；后两个补 0，凑满 32 字节 */
} tess_pc;

/* 推常量：四个外层与两个内层细分级别。控制段读它写 gl_TessLevel* */
static void
tess_levels(float outer, float inner)
{
   tess_pc pc;
   memset(&pc, 0, sizeof(pc));
   for (int i = 0; i < 4; i++)
      pc.outer[i] = outer;
   pc.inner[0] = inner;
   pc.inner[1] = inner;
   vkCmdPushConstants(g.cmd, g.pl_tess, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, 0,
                      TESS_PC_BYTES, &pc);
}

/* 三角形补丁：三个控制点 (8,8) (56,8) (32,56)，边界落在像素边界上 */
static void
tess_scene_tri(const uint8_t *col)
{
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, col);
   vtx_upload();
}

/* 四边形补丁：四个控制点按环序 (8.5,8.5) (56.5,8.5) (56.5,56.5) (8.5,56.5)。
 * 取像素中心：等距间隔的细分顶点落在像素中心上，点模式下每个顶点正好一个像素 */
static void
tess_scene_quad(const uint8_t *col)
{
   vtx_reset();
   vtx_add(8.5f, 8.5f, col);
   vtx_add(56.5f, 8.5f, col);
   vtx_add(56.5f, 56.5f, col);
   vtx_add(8.5f, 56.5f, col);
   vtx_upload();
}

/* 等值线补丁：两条线的端点，0、1 是第一条，2、3 是第二条，v 在两条之间插值 */
static void
tess_scene_iso(const uint8_t *col)
{
   vtx_reset();
   vtx_add(8.5f, 8.5f, col);
   vtx_add(56.5f, 8.5f, col);
   vtx_add(8.5f, 56.5f, col);
   vtx_add(56.5f, 56.5f, col);
   vtx_upload();
}

/* 三角形域：级别 4 画满补丁三角形 */
static void
run_tess_domain_tri(void)
{
   const char *test = "tess-domain-tri";
   shape_t sh;
   tess_scene_tri(RED_RGBA);
   sh_tri(&sh, 8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, RED_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(4.0f, 4.0f);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 域段写视口号：细分管线、没有几何段、只设 1 个视口，域段把补丁号（0）写进 gl_ViewportIndex。
 * 这种绘制里做视口变换的是域段，视口号在编译期不是常量，驱动要给域段备好按号取的视口参数。
 * 场景与 raster-vport-vs1 相同：视口是整幅 64×64，裁剪框只盖左半，补丁的三个控制点在 NDC 之外、
 * 可见部分铺满视口；读回应是"0 号视口 ∩ 0 号裁剪框"这块 32×64 的矩形，别处是清屏色 */
static void
run_vport_tes1(void)
{
   const char *test = "raster-vport-tes1";
   const VkViewport vp = {0.0f, 0.0f, (float)CANVAS, (float)CANVAS, 0.0f, 1.0f};
   const VkRect2D sc = {{0, 0}, {CANVAS / 2u, CANVAS}};
   shape_t sh;
   vtx_reset();
   vtx_fullscreen(GREEN_RGBA);
   vtx_upload();
   sh_rect(&sh, 0.0f, 0.0f, (float)(CANVAS / 2u), (float)CANVAS, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_RAST_VP_TES);
   vkCmdSetViewport(g.cmd, 0, 1, &vp);
   vkCmdSetScissor(g.cmd, 0, 1, &sc);
   tess_levels(2.0f, 2.0f);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 四边形域：级别 4 画满补丁方块 */
static void
run_tess_domain_quad(void)
{
   const char *test = "tess-domain-quad";
   shape_t sh;
   tess_scene_quad(GREEN_RGBA);
   sh_rect(&sh, 8.5f, 8.5f, 56.5f, 56.5f, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_QUAD);
   tess_levels(4.0f, 4.0f);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 等值线域：级别 4 给 4 条横线。只判行数、行距与"都在补丁内"，不判具体行号（见本组的注释） */
static void
run_tess_domain_isoline(void)
{
   const char *test = "tess-domain-isoline";
   tess_scene_iso(BLUE_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_ISO);
   tess_levels(4.0f, 4.0f);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   int rows[MAX_SHAPE];
   int nrows = 0;
   for (int j = 0; j < (int)CANVAS; j++) {
      if (!px_near(img, (int)(CANVAS / 2u), j, BLUE_RGBA, 1))
         continue;
      if (nrows < (int)MAX_SHAPE)
         rows[nrows] = j;
      nrows++;
   }
   uint32_t bad = 0;
   if (nrows != 4) {
      printf("    %s: %d coloured row(s) in the middle column, want 4\n", test, nrows);
      bad++;
   } else if (rows[1] - rows[0] != rows[2] - rows[1] || rows[2] - rows[1] != rows[3] - rows[2]) {
      printf("    %s: rows %d %d %d %d are not evenly spaced\n", test, rows[0], rows[1], rows[2], rows[3]);
      bad++;
   } else if (rows[0] > 10 || rows[3] < 40) {
      printf("    %s: rows %d..%d do not lie inside the patch (8..56)\n", test, rows[0], rows[3]);
      bad++;
   } else {
      /* 相邻两条线之间那一行必须是清屏色 */
      for (int k = 0; k + 1 < 4; k++) {
         const int mid = (rows[k] + rows[k + 1]) / 2;
         if (!px_near(img, (int)(CANVAS / 2u), mid, CLEAR_RGBA, 1)) {
            printf("    %s: row %d between the lines %d and %d is not clear\n", test, mid, rows[k], rows[k + 1]);
            bad++;
         }
      }
   }
   printf("    %s: 4 line(s) at rows", test);
   for (int k = 0; k < nrows && k < (int)MAX_SHAPE; k++)
      printf(" %d", rows[k]);
   printf("\n");
   report(test, bad, ms);
}

/* 有颜色的列数与行数：点模式下等于每边的顶点数 */
static uint32_t
tess_count_axis(const uint8_t *img, const uint8_t *col, int columns)
{
   uint32_t n = 0;
   for (uint32_t a = 0; a < CANVAS; a++) {
      for (uint32_t b = 0; b < CANVAS; b++) {
         const uint32_t i = columns ? a : b, j = columns ? b : a;
         if (px_near(img, (int)i, (int)j, col, 1)) {
            n++;
            break;
         }
      }
   }
   return n;
}

/* 点模式与间隔：四边形域、多边形模式 POINT，每个细分顶点一个像素。级别 5.4 与 6.4 各画一次，
 * 按列数与行数判每边的段数（列数 = 段数 + 1）：
 *   等距（向上取整）      6、7 段 → 7、8 列
 *   分数偶数（向上取偶）  6、8 段 → 7、9 列
 *   分数奇数（向上取奇）  7、7 段 → 8、8 列 */
static void
run_tess_point(int pipe, const char *test, uint32_t want_low, uint32_t want_high)
{
   static const float levels[2] = {5.4f, 6.4f};
   const uint32_t want[2] = {want_low, want_high};
   uint32_t bad = 0;
   double ms = 0.0;

   for (int k = 0; k < 2; k++) {
      tess_scene_quad(YELLOW_RGBA);
      begin_render(FB_SINGLE);
      bind_pipe(pipe);
      tess_levels(levels[k], levels[k]);
      vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, test);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
      const uint32_t nc = tess_count_axis(img, YELLOW_RGBA, 1);
      const uint32_t nr = tess_count_axis(img, YELLOW_RGBA, 0);
      if (nc != want[k] || nr != want[k]) {
         printf("    %s: level %.1f: %u column(s) and %u row(s) are coloured, want %u and %u\n", test,
                (double)levels[k], nc, nr, want[k], want[k]);
         bad++;
      }
      if (g.dump_dir != NULL)
         dump_bmp(g.dump_dir, test, img);
   }
   report(test, bad, ms);
}

/* 级别 0、0.5、1、64：want_filled 为 0 时整幅必须是清屏色，否则画满补丁三角形 */
static void
run_tess_level(const char *test, float level, int want_filled)
{
   shape_t sh;
   tess_scene_tri(RED_RGBA);
   sh_tri(&sh, 8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, RED_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(level, level);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];

   uint32_t bad;
   if (want_filled) {
      bad = verify_image(test, img, &sh, 1);
   } else {
      bad = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);
      if (bad != 0)
         printf("    %s: %u pixel(s) are not clear, want none (level 0 draws no primitives)\n", test, bad);
   }
   report(test, bad, ms);
}

/* NaN 级别：规范没有规定，实现可以不出图元、也可以钳到下限。两种都接受，打印实际是哪种 */
static void
run_tess_level_nan(void)
{
   const char *test = "tess-level-nan";
   shape_t sh;
   const float nan_level = nanf("");
   tess_scene_tri(RED_RGBA);
   sh_tri(&sh, 8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, RED_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(nan_level, nan_level);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];

   const uint32_t npix = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);
   uint32_t bad = 0;
   if (npix == 0) {
      printf("    %s: NaN levels draw nothing\n", test);
   } else {
      bad = verify_image(test, img, &sh, 1);
      printf("    %s: NaN levels draw the whole patch (%u pixel(s)), judged as the level 1 picture\n", test, npix);
   }
   report(test, bad, ms);
}

/* 超过上限的级别：查 TES 调用数，与上限级别相同且不为 0 */
static void
run_tess_level_clamp(float max_level)
{
   const char *test = "tess-level-clamp";
   VkQueryPool pool;
   uint64_t r[2] = {0, 0};
   stats_pool(&pool, VK_QUERY_PIPELINE_STATISTIC_TESSELLATION_EVALUATION_SHADER_INVOCATIONS_BIT, 2);
   tess_scene_tri(RED_RGBA);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(max_level, max_level);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   tess_levels(max_level + 1.0f, max_level + 1.0f);
   vkCmdBeginQuery(g.cmd, pool, 1, 0);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 1);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait(test);
   stats_read(pool, 2, 1, r);
   vkDestroyQueryPool(g.dev, pool, NULL);

   uint32_t bad = 0;
   if (r[0] == 0) {
      printf("    %s: level %.0f gave 0 tessellation invocations\n", test, (double)max_level);
      bad++;
   }
   if (r[1] != r[0]) {
      printf("    %s: level %.0f gave %llu invocation(s), level %.0f gave %llu: the level is not clamped\n", test,
             (double)max_level, (unsigned long long)r[0], (double)(max_level + 1.0f), (unsigned long long)r[1]);
      bad++;
   }
   printf("    %s: level %.0f %llu invocation(s), level %.0f %llu invocation(s)\n", test, (double)max_level,
          (unsigned long long)r[0], (double)(max_level + 1.0f), (unsigned long long)r[1]);
   report(test, bad, ms);
}

/* 每补丁输出：三个补丁并排。外壳着色器从每个补丁自己的控制点算级别与颜色：
 * 0 号补丁级别 0（不画），1、2 号级别 4，颜色分别取各自的控制点颜色 */
static void
run_tess_tcs_patch(void)
{
   const char *test = "tess-tcs-patch";
   shape_t sh[3];
   vtx_reset();
   vtx_tri(2.0f, 8.0f, 20.0f, 8.0f, 11.0f, 56.0f, RED_RGBA);    /* 左：级别 0，不画 */
   vtx_tri(22.0f, 8.0f, 40.0f, 8.0f, 31.0f, 56.0f, RED_RGBA);   /* 中：级别 4，红 */
   vtx_tri(42.0f, 8.0f, 60.0f, 8.0f, 51.0f, 56.0f, GREEN_RGBA); /* 右：级别 4，绿 */
   vtx_upload();
   sh_tri(&sh[0], 2.0f, 8.0f, 20.0f, 8.0f, 11.0f, 56.0f, CLEAR_RGBA);
   sh_tri(&sh[1], 22.0f, 8.0f, 40.0f, 8.0f, 31.0f, 56.0f, RED_RGBA);
   sh_tri(&sh[2], 42.0f, 8.0f, 60.0f, 8.0f, 51.0f, 56.0f, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_PATCH);
   vkCmdDraw(g.cmd, 3u * TESS_PATCH_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 3), ms);
}

/* 细分接几何着色器：两种输入图元各画一次，判"几何段的输入图元与域着色器的输出图元一致"。
 * 1) 三角形域级别 1：整个补丁就是一个三角形，几何段在它的重心（补丁重心 (32,24)）画一个 6×6 方块。
 *    方块在重心说明几何段拿到的是细分出来的那个三角形，不是补丁控制点，也不是逐顶点的数据。
 * 2) 等值线域级别 4：4 条线、每条 4 段，共 16 条线段；几何段在每条线段的中点画一个 6×6 方块。
 *    等距间隔下线段中点的 x 是 14.5、26.5、38.5、50.5（每列 4 条），y 的行距由实现定，
 *    只判每列有 4 个方块、四列的行位置相同、都在补丁内。 */
static void
run_tess_gs(void)
{
   const char *test = "tess-gs";
   uint32_t bad = 0;
   double ms = 0.0;

   /* 1) 三角形域：1 个三角形，1 个方块在补丁重心 */
   {
      shape_t sh;
      tess_scene_tri(RED_RGBA);
      sh_rect(&sh, 29.0f, 21.0f, 35.0f, 27.0f, RED_RGBA);
      begin_render(FB_SINGLE);
      bind_pipe(P_TESS_GS);
      tess_levels(1.0f, 1.0f);
      vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, test);
      bad += verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1);
   }

   /* 2) 等值线域：16 条线段，每列 4 个方块 */
   {
      tess_scene_iso(CYAN_RGBA);
      begin_render(FB_SINGLE);
      bind_pipe(P_TESS_GS_LINES);
      tess_levels(4.0f, 4.0f);
      vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, test);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
      int first_row[4] = {-1, -1, -1, -1};
      for (int k = 0; k < 4; k++) {
         const int xc = (int)(14.5f + 12.0f * (float)k);
         int runs = 0;
         for (int j = 0; j < (int)CANVAS; j++) {
            const int on = px_near(img, xc, j, CYAN_RGBA, 1);
            const int prev = j > 0 && px_near(img, xc, j - 1, CYAN_RGBA, 1);
            if (on && !prev) {
               if (runs == 0)
                  first_row[k] = j;
               runs++;
            }
         }
         if (runs != 4) {
            printf("    %s: line markers: column x=%d has %d marker(s), want 4 (16 segments in 4 columns)\n", test,
                   xc, runs);
            bad++;
         }
      }
      for (int k = 1; k < 4; k++)
         if (first_row[k] < 0 || abs(first_row[k] - first_row[0]) > 1) {
            printf("    %s: line markers: the first row is %d in column 0 and %d in column %d\n", test,
                   first_row[0], first_row[k], k);
            bad++;
         }
      /* 四列以外不能再有方块：整个画面的方块颜色像素数应当是 16 个 6×6 */
      uint32_t npix = 0;
      for (int j = 0; j < (int)CANVAS; j++)
         for (int i = 0; i < (int)CANVAS; i++)
            npix += (uint32_t)px_near(img, i, j, CYAN_RGBA, 1);
      if (npix != 16u * 36u) {
         printf("    %s: line markers: %u pixel(s) of the marker colour, want %u (16 markers of 6x6)\n", test, npix,
                16u * 36u);
         bad++;
      }
   }
   report(test, bad, ms);
}

/* 细分之后的图元号：三个三角形补丁并排、两个实例重复画同一场景，级别 1 时每个
 * 补丁就是一个三角形。补丁 p 的颜色 R = (p % 3) * 0.25 + 0.25、G = 0.25、B = 0
 * （R 是 64、128、191，由补丁号算式得出）；两个实例的补丁号取模之后颜色
 * 相同，画面与画一次一样。
 * - tess-primid-fs：像素段读 gl_PrimitiveID（没有几何段），读到的应当是补丁号；
 * - tess-primid-gs：几何段读 gl_PrimitiveIDIn 并直通三角形，读到的应当是补丁号。
 * 读到别的（像素段拿光栅序号、几何段拿全局调用号）时三个补丁同色
 * 或错色，逐像素比对报错。 */
static void
run_tess_primid(int pipe, const char *test)
{
   shape_t sh[3];
   vtx_reset();
   vtx_tri(2.0f, 8.0f, 20.0f, 8.0f, 11.0f, 56.0f, PRIMID_PID0_RGBA);
   vtx_tri(22.0f, 8.0f, 40.0f, 8.0f, 31.0f, 56.0f, PRIMID_PID1_RGBA);
   vtx_tri(42.0f, 8.0f, 60.0f, 8.0f, 51.0f, 56.0f, PRIMID_PID2_RGBA);
   vtx_upload();
   sh_tri(&sh[0], 2.0f, 8.0f, 20.0f, 8.0f, 11.0f, 56.0f, PRIMID_PID0_RGBA);
   sh_tri(&sh[1], 22.0f, 8.0f, 40.0f, 8.0f, 31.0f, 56.0f, PRIMID_PID1_RGBA);
   sh_tri(&sh[2], 42.0f, 8.0f, 60.0f, 8.0f, 51.0f, 56.0f, PRIMID_PID2_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(pipe);
   tess_levels(1.0f, 1.0f);
   vkCmdDraw(g.cmd, 3u * TESS_PATCH_VTX, 2, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 3), ms);
}

/* 细分加流输出：等值线域级别 4，4 条线、每条 4 段。流输出按图元写顶点，线段写 2 个顶点，
 * 所以查询的图元数是 16、写进缓冲的顶点是 32 个（每条线的端点各写一次，中间点写两次）。
 * 核对：16 个图元；32 个顶点的 x 落在 5 个等距的列上、y 有 4 个不同取值（行距取法由实现定，只判在补丁内）；
 * 第 33 个顶点槽没被写过。 */
static void
run_tess_xfb(void)
{
   const char *test = "tess-xfb";
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;
   xfb_pool(&pool, 1);
   xfb_clear();
   tess_scene_iso(CYAN_RGBA);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(P_TESS_XFB);
   tess_levels(4.0f, 4.0f);
   xfb_bind(1, 0);
   xfb_begin(0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   xfb_end(0);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait(test);
   xfb_query(pool, 1, &written, &needed);
   vkDestroyQueryPool(g.dev, pool, NULL);

   uint32_t bad = 0;
   if (written != 16 || needed != 16) {
      printf("    %s: query wrote %llu needed %llu, want 16 and 16 (4 lines x 4 segments)\n", test,
             (unsigned long long)written, (unsigned long long)needed);
      bad++;
   }
   /* 32 个顶点：x 有 5 个取值（每条的 5 个点），y 有 4 个取值（4 条线） */
   const uint32_t nvtx = 32u;
   const uint32_t want_col[5] = {4, 8, 8, 8, 4};
   const float *p = (const float *)g.map[BUF_XFB0];
   float want_x[5];
   for (int k = 0; k < 5; k++)
      want_x[k] = ndc_x(8.5f + 12.0f * (float)k);
   uint32_t ncol[5] = {0, 0, 0, 0, 0};
   float ys[4];
   uint32_t nys = 0;
   for (uint32_t i = 0; i < nvtx; i++) {
      const float *v = p + (size_t)i * 4u;
      int col = -1;
      for (int k = 0; k < 5; k++)
         if (feq(v[0], want_x[k]))
            col = k;
      if (col < 0) {
         if (bad < MAX_REPORT)
            printf("    %s: vertex %u: x is %.6f, not one of the 5 columns\n", test, i, (double)v[0]);
         bad++;
      } else {
         ncol[col]++;
      }
      if (!feq(v[2], 0.0f) || !feq(v[3], 1.0f)) {
         if (bad < MAX_REPORT)
            printf("    %s: vertex %u: z,w is %.3f,%.3f, want 0,1\n", test, i, (double)v[2], (double)v[3]);
         bad++;
      }
      int seen = 0;
      for (uint32_t k = 0; k < nys; k++)
         seen |= feq(ys[k], v[1]);
      if (!seen && nys < 4u)
         ys[nys++] = v[1];
   }
   for (int k = 0; k < 5; k++)
      if (ncol[k] != want_col[k]) {
         printf("    %s: column %d has %u vertex(es), want %u\n", test, k, ncol[k], want_col[k]);
         bad++;
      }
   if (nys != 4) {
      printf("    %s: the captured vertices have %u distinct y value(s), want 4\n", test, nys);
      bad++;
   }
   for (uint32_t k = 0; k < nys; k++)
      if (ys[k] < ndc_y(8.5f) - 1e-6f || ys[k] > ndc_y(56.5f) + 1e-6f) {
         printf("    %s: a line is at y %.6f, outside the patch\n", test, (double)ys[k]);
         bad++;
      }
   if (p[nvtx * 4u] != XFB_SENTINEL) {
      printf("    %s: vertex slot %u was written but should not be\n", test, nvtx);
      bad++;
   }
   report(test, bad, ms);
}

/* 间接绘制：vkCmdDrawIndirect 从缓冲取补丁数与首顶点，画第二个补丁（绿色）。
 * 第一个补丁是另一个位置的红色三角形，画错补丁时画面就对不上 */
static void
run_tess_indirect(void)
{
   const char *test = "tess-indirect";
   shape_t sh;
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 24.0f, 4.0f, 14.0f, 24.0f, RED_RGBA); /* 0 号补丁：不画 */
   vtx_tri(8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, GREEN_RGBA);
   vtx_upload();
   VkDrawIndirectCommand *ic = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   ic->vertexCount = TESS_PATCH_VTX; /* 补丁的控制点数 */
   ic->instanceCount = 1;
   ic->firstVertex = TESS_PATCH_VTX; /* 从第二个补丁开始 */
   ic->firstInstance = 0;
   flush_mem(BUF_INDIRECT);
   sh_tri(&sh, 8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(4.0f, 4.0f);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 间接细分的数量超过临时堆：同一渲染通道里先用 vkCmdDrawIndirect 画 0 号补丁（红色，左上角）
 * TESS_OVERFLOW_INSTANCES 个实例，再画 1 号补丁（绿色，右下角）1 个实例。第一笔顶点输出要
 * 3 × 4194304 × 每个输出 16 字节，至少 192 MiB，超过 PanVK 的 64 MiB 临时堆（poly heap）：
 * PanVK 的 setup 内核在 GPU 上丢弃这一笔（驱动没有 CPU 一侧的日志行）。丢弃时软件顶点着色器与
 * 后面各段一个线程都不运行，不得写出临时堆之外；第二笔在链首把临时堆清零后正常画。
 * 判据：右下角的绿色补丁逐像素正确；左上角要么整块是红色补丁（驱动画了这一笔），要么整块是清屏色
 * （驱动丢弃了这一笔），打印是哪一种；画面上没有别的颜色。开发板上另看内核日志：页错误 0。
 * 实例都画在同一个位置，第一笔在别的驱动上是 400 多万个重叠的小补丁 */
#define TESS_OVERFLOW_INSTANCES 4194304u
static void
run_tess_indirect_overflow(void)
{
   const char *test = "tess-indirect-overflow";
   shape_t sh[2];
   vtx_reset();
   vtx_tri(4.0f, 4.0f, 28.0f, 4.0f, 16.0f, 28.0f, RED_RGBA);
   vtx_tri(36.0f, 36.0f, 60.0f, 36.0f, 48.0f, 60.0f, GREEN_RGBA);
   vtx_upload();
   VkDrawIndirectCommand *ic = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   ic[0].vertexCount = TESS_PATCH_VTX;
   ic[0].instanceCount = TESS_OVERFLOW_INSTANCES;
   ic[0].firstVertex = 0;
   ic[0].firstInstance = 0;
   ic[1].vertexCount = TESS_PATCH_VTX;
   ic[1].instanceCount = 1;
   ic[1].firstVertex = TESS_PATCH_VTX;
   ic[1].firstInstance = 0;
   flush_mem(BUF_INDIRECT);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(4.0f, 4.0f);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], sizeof(VkDrawIndirectCommand), 1, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);

   /* 红色补丁内部的一个像素（重心附近）定下第一笔画了没有 */
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   const int first_drawn = px_near(img, 16, 12, RED_RGBA, 1);
   printf("    %s: the first draw (%u instances, over the 64 MiB poly heap of PanVK) was %s\n", test,
          TESS_OVERFLOW_INSTANCES, first_drawn ? "drawn" : "dropped");
   sh_tri(&sh[0], 36.0f, 36.0f, 60.0f, 36.0f, 48.0f, 60.0f, GREEN_RGBA);
   sh_tri(&sh[1], 4.0f, 4.0f, 28.0f, 4.0f, 16.0f, 28.0f, RED_RGBA);
   report(test, verify_image(test, img, sh, first_drawn ? 2 : 1), ms);
}

/* 间接细分加多边形模式 LINE：三角形域级别 4 的一个补丁 (8,8) (56,8) (32,56)，同一条管线先用
 * vkCmdDraw 画、再用 vkCmdDrawIndirect 画（参数相同），各读回一次。规范要求两次都只画细分
 * 三角形的边。判据：
 *   - 两次都不能是空画面。间接细分不能接多边形模式几何着色器的驱动，若照样绑上它，间接绘制
 *     会被整笔丢弃，画面全是清屏色；
 *   - 间接那次与直接那次逐像素相同：间接细分同样接多边形模式几何着色器画线框
 *     （细分链的输出绘制参数是几何链的输入绘制命令），按填充画的驱动间接那次与线框不同。
 * 打印两次的有色像素数，便于对照。 */
static void
run_tess_indirect_line(void)
{
   const char *test = "tess-indirect-line";
   static uint8_t direct_img[CANVAS * CANVAS * 4u];
   uint32_t bad = 0;
   double ms = 0.0;

   tess_scene_tri(GREEN_RGBA);
   VkDrawIndirectCommand *ic = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   ic->vertexCount = TESS_PATCH_VTX;
   ic->instanceCount = 1;
   ic->firstVertex = 0;
   ic->firstInstance = 0;
   flush_mem(BUF_INDIRECT);

   /* 1) 直接绘制 */
   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_LINE);
   tess_levels(4.0f, 4.0f);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);
   memcpy(direct_img, g.map[BUF_READBACK], sizeof(direct_img));
   const uint32_t direct_px = px_count_nonclear(direct_img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);

   /* 2) 间接绘制 */
   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_LINE);
   tess_levels(4.0f, 4.0f);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   const uint32_t indirect_px = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);

   printf("    %s: direct draw %u coloured pixel(s), indirect draw %u coloured pixel(s)\n", test, direct_px,
          indirect_px);
   if (direct_px == 0) {
      printf("    %s: the direct draw is empty\n", test);
      bad++;
   }
   if (indirect_px == 0) {
      printf("    %s: the indirect draw is empty (the draw was dropped)\n", test);
      bad++;
   } else {
      uint32_t diff = 0;
      for (uint32_t p = 0; p < CANVAS * CANVAS; p++)
         diff += (uint32_t)(memcmp(direct_img + p * 4u, img + p * 4u, 4u) != 0);
      if (diff != 0) {
         printf("    %s: %u pixel(s) differ between the direct and the indirect draw, want 0 (the indirect draw "
                "must draw the same wireframe as the direct draw)\n",
                test, diff);
         bad++;
      }
      if (g.dump_dir != NULL)
         dump_bmp(g.dump_dir, test, img);
   }
   report(test, bad, ms);
}

/* gs-polymode-line 与 gs-polymode-point 一笔读回的判定（-gs 组）。几何段 gs_polymode 不读输入，
 * 每次调用输出条带 A（左半幅的正面矩形，两个三角形）与条带 B（右半幅的背面三角形），坐标见
 * gs_polymode.geom，下面的数组与它相同。管线是背面剔除、正面 CCW，所以只有 A 能画出来：
 *   - LINE：A 的两个三角形的边（矩形四条边与对角线）上有颜色，按 check_tri_edges 取样；离边 2 像素以上的
 *     内部是清屏色；A 的包围盒外扩 1 像素以外的左半幅是清屏色。
 *   - POINT：A 的 4 个顶点 ±1 像素内有颜色；这 4 个顶点 1 像素邻域以外的左半幅是清屏色。
 *   - 两种模式都要右半幅（B 所在区域，含 B 的 3 个顶点）整片是清屏色。
 * 按填充画的驱动把 A 的内部填满，没按 cullMode 剔除的驱动把 B 画出来，都判失败；失败时按
 * "什么都没画""内部有色（按填充画）""B 有色（没剔除）"打印原因与计数。返回不符的项数 */
static uint32_t
gs_polymode_check(const char *name, const uint8_t *img, int line_mode)
{
   /* A 的 4 个顶点按条带顺序：左上、左下、右上、右下；两个三角形是 (0,1,2) 与 (1,3,2) */
   static const float ax[4] = {4.5f, 4.5f, 28.5f, 28.5f};
   static const float ay[4] = {8.5f, 56.5f, 8.5f, 56.5f};
   const float t0x[3] = {ax[0], ax[1], ax[2]}, t0y[3] = {ay[0], ay[1], ay[2]};
   const float t1x[3] = {ax[1], ax[3], ax[2]}, t1y[3] = {ay[1], ay[3], ay[2]};
   const uint8_t *col = YELLOW_RGBA; /* 与 gs_polymode.geom 写的常量色相同 */
   uint32_t bad = 0;

   if (g.dump_dir != NULL)
      dump_bmp(g.dump_dir, name, img);
   const uint32_t total = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS);
   const uint32_t b_px = px_count_nonclear(img, 32.0f, 0.0f, (float)CANVAS, (float)CANVAS);
   /* 内部：两个三角形里离三条边都 ≥ 2 像素的点 */
   const uint32_t interior = check_tri_hollow(name, img, t0x, t0y, 2.0f) + check_tri_hollow(name, img, t1x, t1y, 2.0f);
   uint32_t stray = 0; /* 左半幅里形状以外的有色像素（右半幅算在 b_px 里） */
   if (line_mode) {
      bad += check_tri_edges(name, img, t0x, t0y, col);
      bad += check_tri_edges(name, img, t1x, t1y, col);
      for (int j = 0; j < (int)CANVAS; j++)
         for (int i = 0; i < (int)CANVAS / 2; i++) {
            const int near_a = i >= (int)ax[0] - 1 && i <= (int)ax[3] + 1 && j >= (int)ay[0] - 1 && j <= (int)ay[3] + 1;
            if (!near_a && !px_near(img, i, j, CLEAR_RGBA, 1))
               stray++;
         }
   } else {
      for (int v = 0; v < 4; v++) {
         if (!px_find(img, ax[v], ay[v], 1, col)) {
            printf("    %s: no point at vertex (%.1f,%.1f) of the front-facing rectangle\n", name, (double)ax[v],
                   (double)ay[v]);
            bad++;
         }
      }
      for (int j = 0; j < (int)CANVAS; j++)
         for (int i = 0; i < (int)CANVAS / 2; i++) {
            int near_v = 0;
            for (int v = 0; v < 4; v++)
               near_v |= abs(i - (int)ax[v]) <= 1 && abs(j - (int)ay[v]) <= 1;
            if (!near_v && !px_near(img, i, j, CLEAR_RGBA, 1))
               stray++;
         }
   }
   bad += interior;
   if (b_px != 0)
      bad++;
   if (stray != 0)
      bad++;

   if (total == 0) {
      printf("    %s: nothing was drawn (0 coloured pixels)\n", name);
   } else {
      if (interior != 0)
         printf("    %s: %u coloured pixel(s) inside the rectangle: the triangles were drawn filled\n", name,
                interior);
      if (b_px != 0)
         printf("    %s: %u coloured pixel(s) in the right half: the back-facing triangle was not culled\n", name,
                b_px);
      if (stray != 0)
         printf("    %s: %u coloured pixel(s) in the left half away from the %s\n", name, stray,
                line_mode ? "rectangle" : "rectangle vertices");
   }
   printf("    %s: %s (%u coloured pixel(s), %u inside the rectangle, %u in the back-facing triangle half)\n", name,
          bad == 0 ? "PASS" : "FAIL", total, interior, b_px);
   return bad;
}

/* gs-polymode-line（line_mode 非 0）与 gs-polymode-point：应用绑了几何着色器时，几何段输出的三角形按
 * 管线的多边形模式画并按 cullMode 剔除。两笔，各自读回判定（见 gs_polymode_check）：
 *   1) [direct]：顶点段 geom_vs 直接接几何段，三角形列表画 1 个三角形；
 *   2) [tess]：三角形域级别 1 的一个补丁细分后接同一个几何段。设备不报 tessellationShader 时只跳这一笔，
 *      打印原因，不计失败。
 * 几何段不读输入位置，两笔的输入图元只用来触发一次几何段调用，两笔的图像应相同 */
static void
run_gs_polymode(int line_mode)
{
   char test[40], name[48];
   snprintf(test, sizeof(test), "gs-polymode-%s", line_mode ? "line" : "point");
   const int base = P_GS_POLY + (line_mode ? 0 : 1);
   uint32_t bad = 0;
   double ms = 0.0;

   /* 两笔共用这 3 个顶点：直接绘制当一个三角形，细分当一个补丁 */
   tess_scene_tri(RED_RGBA);

   /* 1) 顶点段直接接几何段 */
   snprintf(name, sizeof(name), "%s[direct]", test);
   begin_render(FB_SINGLE);
   bind_pipe(base);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, name);
   bad += gs_polymode_check(name, (const uint8_t *)g.map[BUF_READBACK], line_mode);

   /* 2) 细分之后接几何段 */
   snprintf(name, sizeof(name), "%s[tess]", test);
   if (g.feat.tessellationShader) {
      begin_render(FB_SINGLE);
      bind_pipe(base + 2);
      tess_levels(1.0f, 1.0f);
      vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, name);
      bad += gs_polymode_check(name, (const uint8_t *)g.map[BUF_READBACK], line_mode);
   } else {
      printf("    %s: SKIP (VkPhysicalDeviceFeatures.tessellationShader=false: no tessellation stage in front of "
             "the geometry stage)\n",
             name);
   }
   report(test, bad, ms);
}

/* gs-polymode-cw：几何段与判据同 gs-polymode-line，剔除 FRONT、正面 CW。矩形 A 在屏幕上逆时针，
 * 在这一正面方向下是背面，FRONT 剔除不剔它；三角形 B 顺时针、是正面，被剔除。画出的图像与
 * gs-polymode-line 相同，判据也相同（gs_polymode_check）。只画顶点段直接接的一笔 */
static void
run_gs_polymode_cw(void)
{
   const char *test = "gs-polymode-cw";
   uint32_t bad = 0;
   double ms = 0.0;

   tess_scene_tri(RED_RGBA);
   begin_render(FB_SINGLE);
   bind_pipe(P_GS_POLY_CW);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);
   bad += gs_polymode_check(test, (const uint8_t *)g.map[BUF_READBACK], 1);
   report(test, bad, ms);
}

/* gs-polymode-inv：几何段 gs_polymode_inv 实例化为两个调用，0 号调用输出矩形 A、1 号调用输出
 * 三角形 B，图像与 gs-polymode-line、-point 相同。LINE 与 POINT 各一笔（顶点段直接接），各自按
 * gs_polymode_check 判 */
static void
run_gs_polymode_inv(void)
{
   const char *test = "gs-polymode-inv";
   char name[48];
   uint32_t bad = 0;
   double ms = 0.0;

   tess_scene_tri(RED_RGBA);
   for (int line_mode = 1; line_mode >= 0; line_mode--) {
      snprintf(name, sizeof(name), "%s[%s]", test, line_mode ? "line" : "point");
      begin_render(FB_SINGLE);
      bind_pipe(line_mode ? P_GS_POLY_INV_LINE : P_GS_POLY_INV_POINT);
      vkCmdDraw(g.cmd, 3, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, name);
      bad += gs_polymode_check(name, (const uint8_t *)g.map[BUF_READBACK], line_mode);
   }
   report(test, bad, ms);
}

/* gs-polymode-flat：没有几何段（驱动走内部多边形模式几何着色器），多边形模式 LINE、不剔除。三角形
 * (8.5,8.5) (56.5,8.5) (56.5,56.5) 三个顶点的平直颜色依次是绿、蓝、红（provoke.vert 与 provoke.frag）。
 * 规范：平直输出取图元 provoking 顶点的值，多边形模式只改最后的光栅化，所以三条边都是 provoking 顶点的
 * 颜色：取第一个时全是绿、取最后一个时全是红。按各条边自己的 provoking 顶点取值的驱动画出三种颜色。
 * 两笔各读回一次：三条边上有期望色（check_tri_edges），另两种颜色的像素个数为 0，内部是清屏色 */
static void
run_gs_polymode_flat(void)
{
   const char *test = "gs-polymode-flat";
   static const float xs[3] = {8.5f, 56.5f, 56.5f};
   static const float ys[3] = {8.5f, 8.5f, 56.5f};
   const uint8_t *cols[3] = {GREEN_RGBA, BLUE_RGBA, RED_RGBA};
   uint32_t bad = 0;
   double ms = 0.0;

   vtx_reset();
   for (int v = 0; v < 3; v++)
      vtx_add(xs[v], ys[v], cols[v]);
   vtx_upload();

   for (int last = 0; last < 2; last++) {
      char name[48];
      snprintf(name, sizeof(name), "%s[%s]", test, last ? "last" : "first");
      begin_render(FB_SINGLE);
      bind_pipe(last ? P_GS_POLY_FLAT_LAST : P_GS_POLY_FLAT_FIRST);
      vkCmdDraw(g.cmd, 3, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, name);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
      if (g.dump_dir != NULL)
         dump_bmp(g.dump_dir, name, img);

      const uint8_t *want = cols[last ? 2 : 0];
      uint32_t other = 0;
      for (int j = 0; j < (int)CANVAS; j++)
         for (int i = 0; i < (int)CANVAS; i++)
            for (int c = 0; c < 3; c++)
               other += cols[c] != want && px_near(img, i, j, cols[c], 1);
      bad += check_tri_edges(name, img, xs, ys, want);
      bad += check_tri_hollow(name, img, xs, ys, 3.0f);
      if (other != 0) {
         printf("    %s: %u pixel(s) carry another vertex's flat colour: each edge took its own provoking "
                "vertex\n",
                name, other);
         bad++;
      }
   }
   report(test, bad, ms);
}

/* gs-polymode-adj：没有几何段，多边形模式 LINE、不剔除。规范：带邻接的三角形由图元的第 1、3、5 个顶点
 * 组成，其余三个只在几何段里可见。左半幅一个三角形列表邻接图元（绿）、右半幅一个三角形条带邻接图元
 * （只有 1 个图元时是 {v0, v1, v2, v5, v4, v3}，三角形仍是 v0、v2、v4，黄）。邻接顶点都放在画布下沿
 * 附近，用错顶点的驱动会画出连到下沿的边。判据：两个三角形的三条边上有颜色，内部是清屏色，离两个
 * 三角形的边都超过 1.5 像素的有色像素个数为 0 */
static void
run_gs_polymode_adj(void)
{
   const char *test = "gs-polymode-adj";
   static const float lx[3] = {4.5f, 28.5f, 28.5f}, ly[3] = {8.5f, 8.5f, 40.5f};
   static const float sx[3] = {36.5f, 60.5f, 60.5f}, sy[3] = {8.5f, 8.5f, 40.5f};

   vtx_reset();
   /* 列表邻接：v0 v2 v4 是三角形，v1 v3 v5 是邻接顶点 */
   vtx_add(lx[0], ly[0], GREEN_RGBA);
   vtx_add(16.5f, 60.5f, GREEN_RGBA);
   vtx_add(lx[1], ly[1], GREEN_RGBA);
   vtx_add(30.5f, 60.5f, GREEN_RGBA);
   vtx_add(lx[2], ly[2], GREEN_RGBA);
   vtx_add(2.5f, 60.5f, GREEN_RGBA);
   /* 条带邻接（1 个图元）：同样 v0 v2 v4 是三角形 */
   vtx_add(sx[0], sy[0], YELLOW_RGBA);
   vtx_add(48.5f, 60.5f, YELLOW_RGBA);
   vtx_add(sx[1], sy[1], YELLOW_RGBA);
   vtx_add(62.5f, 60.5f, YELLOW_RGBA);
   vtx_add(sx[2], sy[2], YELLOW_RGBA);
   vtx_add(34.5f, 60.5f, YELLOW_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   bind_pipe(P_GS_POLY_ADJ_LIST);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   bind_pipe(P_GS_POLY_ADJ_STRIP);
   vkCmdDraw(g.cmd, 6, 1, 6, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   if (g.dump_dir != NULL)
      dump_bmp(g.dump_dir, test, img);

   uint32_t bad = check_tri_edges(test, img, lx, ly, GREEN_RGBA) + check_tri_edges(test, img, sx, sy, YELLOW_RGBA);
   bad += check_tri_hollow(test, img, lx, ly, 3.0f) + check_tri_hollow(test, img, sx, sy, 3.0f);
   uint32_t stray = 0;
   for (int j = 0; j < (int)CANVAS; j++) {
      for (int i = 0; i < (int)CANVAS; i++) {
         if (px_near(img, i, j, CLEAR_RGBA, 1))
            continue;
         const float px = (float)i + 0.5f, py = (float)j + 0.5f;
         float dmin = 1e9f;
         for (int k = 0; k < 3; k++) {
            const int nk = (k + 1) % 3;
            const float dl = dist_to_segment(px, py, lx[k], ly[k], lx[nk], ly[nk]);
            const float ds = dist_to_segment(px, py, sx[k], sy[k], sx[nk], sy[nk]);
            dmin = dl < dmin ? dl : dmin;
            dmin = ds < dmin ? ds : dmin;
         }
         stray += dmin > 1.5f;
      }
   }
   if (stray != 0) {
      printf("    %s: %u coloured pixel(s) away from the two triangles: an adjacent vertex was drawn\n", test, stray);
      bad++;
   }
   report(test, bad, ms);
}

/* gs-polymode-xfb：应用几何段带流输出，多边形模式 LINE、不剔除。几何段 gs_polymode_xfb 输出一条矩形
 * 三角形带（左上、左下、右上、右下，坐标同 gs_polymode.geom 的条带 A），每个顶点把位置写进 0 号流输出
 * 缓冲（步长 16）。规范：流输出在光栅化之前，捕获的是几何段输出的图元，多边形模式只改光栅化。判据：
 *   - 流输出缓冲前 6 个顶点依次是 (左上, 左下, 右上)、(左下, 右下, 右上)（provoking 取第一个时三角形带
 *     分解出的次序），第 7 个顶点没写；流输出查询报写入 2、需要 2；
 *   - 图像同 gs-polymode-line 的左半幅（矩形四条边与对角线、内部清屏色），右半幅整片清屏色
 *     （gs_polymode_check 的 LINE 判据）。 */
static void
run_gs_polymode_xfb(void)
{
   const char *test = "gs-polymode-xfb";
   /* 四个角的 NDC：x 取 4.5 与 28.5，y 取 8.5 与 56.5 像素 */
   const float x0 = 4.5f / 32.0f - 1.0f, x1 = 28.5f / 32.0f - 1.0f;
   const float y0 = 8.5f / 32.0f - 1.0f, y1 = 56.5f / 32.0f - 1.0f;
   const float want[6][2] = {{x0, y0}, {x0, y1}, {x1, y0}, {x0, y1}, {x1, y1}, {x1, y0}};
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;

   xfb_pool(&pool, 1);
   xfb_clear();
   tess_scene_tri(RED_RGBA); /* 只用来触发一次几何段调用，几何段不读输入 */

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(P_GS_POLY_XFB);
   xfb_bind(1, 0);
   xfb_begin(0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 3, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   xfb_end(0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   xfb_query(pool, 1, &written, &needed);
   vkDestroyQueryPool(g.dev, pool, NULL);

   uint32_t bad = gs_polymode_check(test, (const uint8_t *)g.map[BUF_READBACK], 1);
   const float *p = (const float *)g.map[BUF_XFB0];
   for (uint32_t i = 0; i < 6; i++) {
      const float *got = p + (size_t)i * 4u;
      if (!feq(got[0], want[i][0]) || !feq(got[1], want[i][1]) || !feq(got[2], 0.0f) || !feq(got[3], 1.0f)) {
         if (bad < MAX_REPORT)
            printf("    %s: captured vertex %u is %.6f,%.6f,%.3f,%.3f, want %.6f,%.6f,0,1\n", test, i, got[0], got[1],
                   got[2], got[3], want[i][0], want[i][1]);
         bad++;
      }
   }
   bad += xfb_check_untouched(test, 0, BUF_XFB0, 16u, 6, 7);
   if (written != 2 || needed != 2) {
      printf("    %s: the query reports %llu primitive(s) written and %llu needed, want 2 and 2 (the triangles of "
             "the strip, not the lines)\n",
             test, (unsigned long long)written, (unsigned long long)needed);
      bad++;
   }
   report(test, bad, ms);
}

/* gs-polymode-vsxfb（point_mode 为 0）与 gs-polymode-vsxfb-point（point_mode 非 0）：没有几何段，顶点段
 * xfb_vs_polymode 把 gl_Position（偏移 0）与颜色（偏移 16）写进 0 号流输出缓冲（步长 32），多边形模式 LINE
 * 或 POINT、背面剔除、正面 CCW。左边红三角形 (8.5,8.5) (28.5,40.5) (28.5,8.5)
 * 是正面，右边绿三角形 (36.5,8.5) (60.5,8.5) (60.5,40.5) 是背面。规范：流输出在光栅化之前，捕获的是顶点段
 * 输出的三角形；剔除与多边形模式都只影响光栅化。判据：
 *   - 流输出缓冲前 6 个顶点按绘制次序是两个三角形的位置（z 0、w 1）与颜色，第 7 个顶点没写；流输出查询报
 *     写入 2、需要 2（三角形个数，不是线段个数，被剔除的也算）；
 *   - LINE：红三角形三条边上有红色，内部是清屏色；整幅没有绿色像素（背面三角形被剔除）。
 *   - POINT（点大小 1）：红三角形 3 个顶点 ±1 像素内有红色；这 3 个顶点 1 像素邻域以外整幅是清屏色，被剔除的
 *     绿三角形的顶点处没有点。 */
static void
run_gs_polymode_vsxfb(int point_mode)
{
   const char *test = point_mode ? "gs-polymode-vsxfb-point" : "gs-polymode-vsxfb";
   static const float rx[3] = {8.5f, 28.5f, 28.5f}, ry[3] = {8.5f, 40.5f, 8.5f};
   VkQueryPool pool;
   uint64_t written = 0, needed = 0;

   xfb_pool(&pool, 1);
   xfb_clear();
   vtx_reset();
   vtx_tri(rx[0], ry[0], rx[1], ry[1], rx[2], ry[2], RED_RGBA);
   vtx_tri(36.5f, 8.5f, 60.5f, 8.5f, 60.5f, 40.5f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 1);
   begin_pass(FB_SINGLE);
   bind_pipe(point_mode ? P_GS_POLY_VSXFB_PT : P_GS_POLY_VSXFB);
   xfb_bind(1, 0);
   xfb_begin(0);
   vkCmdBeginQueryIndexedEXT(g.cmd, pool, 0, 0, 0);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndQueryIndexedEXT(g.cmd, pool, 0, 0);
   xfb_end(0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   xfb_query(pool, 1, &written, &needed);
   vkDestroyQueryPool(g.dev, pool, NULL);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   if (g.dump_dir != NULL)
      dump_bmp(g.dump_dir, test, img);

   uint32_t bad = xfb_check(test, 0, BUF_XFB0, 32u, 6, 1);
   bad += xfb_check_untouched(test, 0, BUF_XFB0, 32u, 6, 7);
   if (written != 2 || needed != 2) {
      printf("    %s: the query reports %llu primitive(s) written and %llu needed, want 2 and 2 (the triangles, "
             "not the lines)\n",
             test, (unsigned long long)written, (unsigned long long)needed);
      bad++;
   }
   if (point_mode) {
      uint32_t stray = 0;
      for (int v = 0; v < 3; v++) {
         if (!px_find(img, rx[v], ry[v], 1, RED_RGBA)) {
            printf("    %s: no point at vertex (%.1f,%.1f) of the front-facing triangle\n", test, (double)rx[v],
                   (double)ry[v]);
            bad++;
         }
      }
      for (int j = 0; j < (int)CANVAS; j++)
         for (int i = 0; i < (int)CANVAS; i++) {
            int near_v = 0;
            for (int v = 0; v < 3; v++)
               near_v |= abs(i - (int)rx[v]) <= 1 && abs(j - (int)ry[v]) <= 1;
            if (!near_v && !px_near(img, i, j, CLEAR_RGBA, 1))
               stray++;
         }
      if (stray != 0) {
         printf("    %s: %u coloured pixel(s) away from the 3 vertices of the front-facing triangle (drawn filled, "
                "as lines, or the back-facing triangle not culled)\n",
                test, stray);
         bad++;
      }
   } else {
      bad += check_tri_edges(test, img, rx, ry, RED_RGBA);
      bad += check_tri_hollow(test, img, rx, ry, 3.0f);
   }
   uint32_t green = 0;
   for (int j = 0; j < (int)CANVAS; j++)
      for (int i = 0; i < (int)CANVAS; i++)
         green += px_near(img, i, j, GREEN_RGBA, 1);
   if (green != 0) {
      printf("    %s: %u green pixel(s): the back-facing triangle was drawn\n", test, green);
      bad++;
   }
   report(test, bad, ms);
}

/* gs-polymode-smoothlines：能力检查，不绘制。PanVK 不报 smoothLines：规范要求平滑线按矩形与像素方块的相交
 * 面积算覆盖率并乘进 0 号颜色附件的 alpha，Mali 的光栅化没有这条硬件路径，PanVK 也没有在片元段里模拟
 * （docs/vulkan/raster/fill-mode/design.md 的"平滑线"一节）。报 VK_TRUE 而不实现，应用按规范请求平滑线时
 * 画出的是没有覆盖率的线。只判 PanVK：别的驱动有硬件路径或模拟时报 VK_TRUE 是合规的。驱动按 driverID 认，
 * 不按设备名或驱动名的字符串认 */
static void
run_gs_polymode_smoothlines(void)
{
   const char *test = "gs-polymode-smoothlines";
   if (g.driver_id != VK_DRIVER_ID_MESA_PANVK) {
      skip_testf(test, "driverID=%d is not VK_DRIVER_ID_MESA_PANVK (%d): smoothLines=VK_FALSE is only "
                       "required of PanVK",
                 (int)g.driver_id, (int)VK_DRIVER_ID_MESA_PANVK);
      return;
   }
   if (!g.ext_line_rast) {
      skip_test(test, "neither VK_KHR_line_rasterization nor VK_EXT_line_rasterization is exposed: smoothLines "
                      "cannot be queried");
      return;
   }
   const VkPhysicalDeviceLineRasterizationFeaturesKHR *lf = &g.line_feat;
   printf("    %s: rectangularLines=%u bresenhamLines=%u smoothLines=%u stippledSmoothLines=%u\n", test,
          lf->rectangularLines, lf->bresenhamLines, lf->smoothLines, lf->stippledSmoothLines);
   uint32_t bad = 0;
   if (lf->smoothLines != VK_FALSE) {
      printf("    %s: smoothLines=%u, want 0: the Mali rasterizer has no coverage-based line alpha and PanVK does "
             "not emulate it in the fragment shader (docs/vulkan/raster/fill-mode/design.md, smooth lines)\n",
             test, lf->smoothLines);
      bad++;
   }
   report(test, bad, 0.0);
}

/* gs-polymode-switch 的三个矩形：左上角的像素坐标，宽 14、高 40（与 gs_polymode_ofs.geom 相同）。
 * 依次按 LINE、FILL、POINT 画 */
#define GS_POLY_SW_W 14.0f
#define GS_POLY_SW_H 40.0f
static const float gs_poly_sw_x[3] = {4.5f, 24.5f, 44.5f};
static const float gs_poly_sw_y = 12.5f;

/* gs-polymode-switch：同一个命令缓冲、同一个渲染通道里依次绑 LINE、FILL、POINT 三条管线（同一个几何段
 * gs_polymode_ofs，不剔除），每条画一个三角形，几何段以它的第一个顶点为左上角输出一个矩形。判据：
 *   - 第 1 个（LINE）：矩形两个三角形的边上有颜色（check_tri_edges），离边 2 像素以上的内部是清屏色；
 *   - 第 2 个（FILL）：离边 1 像素以上的内部全有颜色；
 *   - 第 3 个（POINT）：4 个顶点 ±1 像素内有颜色，顶点 1 像素邻域以外是清屏色；
 *   - 三个矩形外扩 1 像素以外整幅是清屏色。
 * 驱动换绑出错时，后两笔沿用上一笔的多边形模式：FILL 那一笔内部空心、POINT 那一笔内部填满或有边。
 * 返回不符的项数 */
static void
run_gs_polymode_switch(void)
{
   const char *test = "gs-polymode-switch";
   static const int pipes[3] = {P_GS_POLY_SW_LINE, P_GS_POLY_SW_FILL, P_GS_POLY_SW_POINT};
   static const char *const modes[3] = {"LINE", "FILL", "POINT"};
   const uint8_t *col = YELLOW_RGBA;
   uint32_t bad = 0;
   double ms;

   /* 三个三角形，第一个顶点是各矩形的左上角，其余两个顶点只为凑成三角形 */
   vtx_reset();
   for (int k = 0; k < 3; k++)
      vtx_tri(gs_poly_sw_x[k], gs_poly_sw_y, gs_poly_sw_x[k], gs_poly_sw_y + 4.0f, gs_poly_sw_x[k] + 4.0f,
              gs_poly_sw_y, RED_RGBA);
   vtx_upload();

   begin_render(FB_SINGLE);
   for (int k = 0; k < 3; k++) {
      bind_pipe(pipes[k]);
      vkCmdDraw(g.cmd, 3, 1, (uint32_t)(3 * k), 0);
   }
   ms = end_render_and_wait(IMG_SINGLE, 1, test);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   if (g.dump_dir != NULL)
      dump_bmp(g.dump_dir, test, img);

   for (int k = 0; k < 3; k++) {
      const float x0 = gs_poly_sw_x[k], y0 = gs_poly_sw_y;
      const float x1 = x0 + GS_POLY_SW_W, y1 = y0 + GS_POLY_SW_H;
      /* 两个三角形 (左上, 左下, 右上) 与 (左下, 右下, 右上) */
      const float t0x[3] = {x0, x0, x1}, t0y[3] = {y0, y1, y0};
      const float t1x[3] = {x0, x1, x1}, t1y[3] = {y1, y1, y0};
      const float vx[4] = {x0, x0, x1, x1}, vy[4] = {y0, y1, y0, y1};
      uint32_t inside_col = 0, inside_n = 0, stray = 0, kbad = 0;

      for (int j = (int)y0 + 2; j <= (int)y1 - 2; j++)
         for (int i = (int)x0 + 2; i <= (int)x1 - 2; i++) {
            inside_n++;
            inside_col += !px_near(img, i, j, CLEAR_RGBA, 1);
         }

      if (k == 0) {
         kbad += check_tri_edges(test, img, t0x, t0y, col);
         kbad += check_tri_edges(test, img, t1x, t1y, col);
         kbad += check_tri_hollow(test, img, t0x, t0y, 2.0f) + check_tri_hollow(test, img, t1x, t1y, 2.0f);
      } else if (k == 1) {
         if (inside_col != inside_n)
            kbad++;
      } else {
         for (int v = 0; v < 4; v++) {
            if (!px_find(img, vx[v], vy[v], 1, col)) {
               printf("    %s: %s rectangle: no point at vertex (%.1f,%.1f)\n", test, modes[k], (double)vx[v],
                      (double)vy[v]);
               kbad++;
            }
         }
         for (int j = (int)y0 - 1; j <= (int)y1 + 1; j++)
            for (int i = (int)x0 - 1; i <= (int)x1 + 1; i++) {
               int near_v = 0;
               for (int v = 0; v < 4; v++)
                  near_v |= abs(i - (int)vx[v]) <= 1 && abs(j - (int)vy[v]) <= 1;
               if (!near_v && !px_near(img, i, j, CLEAR_RGBA, 1))
                  stray++;
            }
         if (stray != 0)
            kbad++;
      }
      printf("    %s: %s rectangle at x %.1f: %s (%u of %u interior pixel(s) coloured%s)\n", test, modes[k],
             (double)x0, kbad == 0 ? "PASS" : "FAIL", inside_col, inside_n,
             k == 2 && stray != 0 ? ", coloured pixels away from the vertices" : "");
      bad += kbad;
   }

   /* 三个矩形外扩 1 像素以外整幅是清屏色 */
   uint32_t outside = 0;
   for (int j = 0; j < (int)CANVAS; j++)
      for (int i = 0; i < (int)CANVAS; i++) {
         int near_r = 0;
         for (int k = 0; k < 3; k++)
            near_r |= i >= (int)gs_poly_sw_x[k] - 1 && i <= (int)(gs_poly_sw_x[k] + GS_POLY_SW_W) + 1 &&
                      j >= (int)gs_poly_sw_y - 1 && j <= (int)(gs_poly_sw_y + GS_POLY_SW_H) + 1;
         if (!near_r && !px_near(img, i, j, CLEAR_RGBA, 1))
            outside++;
      }
   if (outside != 0) {
      printf("    %s: %u coloured pixel(s) away from the three rectangles\n", test, outside);
      bad++;
   }
   report(test, bad, ms);
}

/* 间接细分接几何着色器：vkCmdDrawIndirect 画三个三角形域补丁（补丁数 3、实例 1，
 * 位置同 tess-primid 的场景），级别 1 时每个补丁就是一个三角形，几何段 tess_gs 在
 * 每个补丁的重心画一个 6×6 方块，颜色取各补丁自己的（红、绿、蓝）。判方块的位置
 * 与颜色：三个方块之外都是清屏色。间接细分不接几何链的驱动整笔丢弃这次绘制，
 * 画面全是清屏色。与直接绘制的 tess-gs 同形，间接的参数改从缓冲取。 */
static void
run_tess_indirect_gs(void)
{
   const char *test = "tess-indirect-gs";
   shape_t sh[3];
   uint32_t bad = 0;
   double ms = 0.0;

   vtx_reset();
   vtx_tri(2.0f, 8.0f, 20.0f, 8.0f, 11.0f, 56.0f, RED_RGBA);    /* 重心 (11,24) */
   vtx_tri(22.0f, 8.0f, 40.0f, 8.0f, 31.0f, 56.0f, GREEN_RGBA); /* 重心 (31,24) */
   vtx_tri(42.0f, 8.0f, 60.0f, 8.0f, 51.0f, 56.0f, BLUE_RGBA);  /* 重心 (51,24) */
   vtx_upload();
   sh_rect(&sh[0], 8.0f, 21.0f, 14.0f, 27.0f, RED_RGBA);
   sh_rect(&sh[1], 28.0f, 21.0f, 34.0f, 27.0f, GREEN_RGBA);
   sh_rect(&sh[2], 48.0f, 21.0f, 54.0f, 27.0f, BLUE_RGBA);
   VkDrawIndirectCommand *ic = (VkDrawIndirectCommand *)g.map[BUF_INDIRECT];
   ic->vertexCount = 3u * TESS_PATCH_VTX;
   ic->instanceCount = 1;
   ic->firstVertex = 0;
   ic->firstInstance = 0;
   flush_mem(BUF_INDIRECT);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_GS);
   tess_levels(1.0f, 1.0f);
   vkCmdDrawIndirect(g.cmd, g.buf[BUF_INDIRECT], 0, 1, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);
   bad += verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 3);
   report(test, bad, ms);
}

/* 只有域着色器写裁剪距离：四边形补丁 (8.5,8.5)～(56.5,56.5)，级别 4。顶点着色器 tess_vs 不写距离，
 * 域着色器 tess_quad_clip 把 NDC 的 x 写进 0 号裁剪距离，补丁在 x < 32 像素（NDC x < 0）的左半幅
 * 被裁掉。判据：读回只有 (32,8.5)～(56.5,56.5) 这块矩形是补丁颜色，其余是清屏色（边界 1 像素不判）。
 * 片元阶段判裁剪用的个数取错阶段（取顶点着色器的 0 个）时，左半幅不被裁掉，整块补丁都有颜色 */
static void
run_tess_clip_tes_only(void)
{
   const char *test = "tess-clip-tes-only";
   shape_t sh;
   tess_scene_quad(GREEN_RGBA);
   sh_rect(&sh, (float)(CANVAS / 2u), 8.5f, 56.5f, 56.5f, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_CLIP);
   tess_levels(4.0f, 4.0f);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   const uint32_t left = px_count_nonclear(img, 0.0f, 0.0f, (float)(CANVAS / 2u), (float)CANVAS);
   printf("    %s: %u coloured pixel(s) in the left half, want 0 (clipped by the tessellation evaluation "
          "shader)\n",
          test, left);
   report(test, verify_image(test, img, &sh, 1), ms);
}

/* 统计两项：TCS 补丁数与 TES 调用数。第一次 1 个补丁、级别 1（三角形域 3 个顶点）；
 * 第二次 2 个补丁、2 个实例、级别 4（每个补丁 15 个顶点）→ 补丁 4、调用 60 */
static void
run_tess_stats(void)
{
   const char *test = "tess-stats";
   const VkQueryPipelineStatisticFlags flags =
      VK_QUERY_PIPELINE_STATISTIC_TESSELLATION_CONTROL_SHADER_PATCHES_BIT |
      VK_QUERY_PIPELINE_STATISTIC_TESSELLATION_EVALUATION_SHADER_INVOCATIONS_BIT;
   VkQueryPool pool;
   uint64_t r[4] = {0, 0, 0, 0};
   stats_pool(&pool, flags, 2);
   vtx_reset();
   vtx_tri(8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, RED_RGBA);
   vtx_tri(8.0f, 8.0f, 56.0f, 8.0f, 32.0f, 56.0f, GREEN_RGBA);
   vtx_upload();

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool, 0, 2);
   begin_pass(FB_SINGLE);
   bind_pipe(P_TESS_TRI);
   tess_levels(1.0f, 1.0f);
   vkCmdBeginQuery(g.cmd, pool, 0, 0);
   vkCmdDraw(g.cmd, TESS_PATCH_VTX, 1, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 0);
   tess_levels(4.0f, 4.0f);
   vkCmdBeginQuery(g.cmd, pool, 1, 0);
   vkCmdDraw(g.cmd, 2u * TESS_PATCH_VTX, 2, 0, 0);
   vkCmdEndQuery(g.cmd, pool, 1);
   vkCmdEndRenderPass(g.cmd);
   const double ms = submit_and_wait(test);
   stats_read(pool, 2, 2, r);
   vkDestroyQueryPool(g.dev, pool, NULL);

   uint32_t bad = 0;
   /* TCS 补丁数按精确值。TES 调用数按规范允许的范围判：至少每个域点一次（级别 1 是 3 个、级别 4 是 15 个），
    * 实现可以多运行（按图元重运行、越界挡线程），所以上界给下界的 4 倍 */
   if (r[0] != 1 || r[1] < 3 || r[1] > 12) {
      printf("    %s: 1 patch at level 1 gave %llu patch(es) and %llu invocation(s), want 1 and 3..12\n", test,
             (unsigned long long)r[0], (unsigned long long)r[1]);
      bad++;
   }
   if (r[2] != 4 || r[3] < 60 || r[3] > 240) {
      printf("    %s: 2 patches x 2 instances at level 4 gave %llu patch(es) and %llu invocation(s), want 4 and "
             "60..240\n",
             test, (unsigned long long)r[2], (unsigned long long)r[3]);
      bad++;
   }
   printf("    %s: level 1: %llu patch(es) %llu invocation(s); level 4 x 2 instances: %llu patch(es) %llu "
          "invocation(s)\n",
          test, (unsigned long long)r[0], (unsigned long long)r[1], (unsigned long long)r[2],
          (unsigned long long)r[3]);
   report(test, bad, ms);
}

/* 域原点与绕向：同一个四边形补丁（级别 1，两个三角形）、开背面剔除、正面按逆时针判，
 * 域原点 UPPER_LEFT（缺省）与 LOWER_LEFT 各画一次。域原点把域的 v 轴翻过来，几何被镜像，
 * 三角形的绕向随之相反，所以两次里正好一次画满补丁、另一次整幅清屏。哪一次可见由实现的
 * 坐标约定定，判据只要求"两次不同、可见的那次画满补丁"，并打印是哪种 */
static void
run_tess_winding(void)
{
   const char *test = "tess-winding-lower-left";
   shape_t sh;
   uint32_t bad = 0;
   double ms = 0.0;
   int visible[2] = {0, 0};

   tess_scene_quad(YELLOW_RGBA);
   sh_rect(&sh, 8.5f, 8.5f, 56.5f, 56.5f, YELLOW_RGBA);
   for (int k = 0; k < 2; k++) {
      begin_render(FB_SINGLE);
      bind_pipe(k == 0 ? P_TESS_QUAD_UL : P_TESS_QUAD_LL);
      tess_levels(1.0f, 1.0f);
      vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
      ms += end_render_and_wait(IMG_SINGLE, 1, test);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
      visible[k] = px_count_nonclear(img, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS) != 0;
      if (visible[k])
         bad += verify_image(test, img, &sh, 1);
   }
   if (visible[0] == visible[1]) {
      printf("    %s: the patch is %s with both domain origins (UPPER_LEFT %s, LOWER_LEFT %s): the winding "
             "does not follow the domain origin\n",
             test, visible[0] ? "visible" : "culled", visible[0] ? "visible" : "culled",
             visible[1] ? "visible" : "culled");
      bad++;
   } else {
      printf("    %s: the patch is visible with %s and culled with %s (back face culling, counter-clockwise "
             "front face)\n",
             test, visible[0] ? "UPPER_LEFT" : "LOWER_LEFT", visible[0] ? "LOWER_LEFT" : "UPPER_LEFT");
   }
   report(test, bad, ms);
}

/* 声明的绕向：同一个四边形补丁、同一套管线状态（背面剔除、正面按逆时针判、域原点
 * 缺省 UPPER_LEFT），域着色器声明 ccw 与 cw 各画一次。两次在同一帧、同一渲染通道里
 * 画（左补丁声明 ccw、右补丁声明 cw），判一次画满补丁、一次全剔除：绕向不同的两个
 * 补丁在屏幕上的朝向相反，背面剔除只留一个。规范给定 UPPER_LEFT 下声明 ccw 的那次
 * 可见，打印实际结果便于上板对照 */
static void
run_tess_winding_declared(void)
{
   const char *test = "tess-winding-declared";
   shape_t sh;
   uint32_t bad = 0;
   double ms = 0.0;

   /* 两个补丁的四个控制点：左补丁 0～3 号（4.5～28.5），右补丁 4～7 号（35.5～59.5） */
   vtx_reset();
   vtx_add(4.5f, 4.5f, YELLOW_RGBA);
   vtx_add(28.5f, 4.5f, YELLOW_RGBA);
   vtx_add(28.5f, 28.5f, YELLOW_RGBA);
   vtx_add(4.5f, 28.5f, YELLOW_RGBA);
   vtx_add(35.5f, 35.5f, YELLOW_RGBA);
   vtx_add(59.5f, 35.5f, YELLOW_RGBA);
   vtx_add(59.5f, 59.5f, YELLOW_RGBA);
   vtx_add(35.5f, 59.5f, YELLOW_RGBA);
   vtx_upload();
   sh_rect(&sh, 4.5f, 4.5f, 28.5f, 28.5f, YELLOW_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_QUAD_UL); /* 域着色器声明 ccw */
   tess_levels(1.0f, 1.0f);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 0, 0);
   bind_pipe(P_TESS_QUAD_CW); /* 域着色器声明 cw */
   tess_levels(1.0f, 1.0f);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, 1, 4, 0);
   ms += end_render_and_wait(IMG_SINGLE, 1, test);

   const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK];
   const int ccw_visible = px_count_nonclear(img, 4.5f, 4.5f, 28.5f, 28.5f) != 0;
   const int cw_visible = px_count_nonclear(img, 35.5f, 35.5f, 59.5f, 59.5f) != 0;

   if (ccw_visible == cw_visible) {
      printf("    %s: both patches are %s (ccw %s, cw %s): the winding does not follow the declared order\n",
             test, ccw_visible ? "visible" : "culled", ccw_visible ? "visible" : "culled",
             cw_visible ? "visible" : "culled");
      bad++;
   } else {
      printf("    %s: the ccw patch is %s and the cw patch is %s (back face culling, counter-clockwise "
             "front face)\n",
             test, ccw_visible ? "visible" : "culled", cw_visible ? "visible" : "culled");
      /* 规范：UPPER_LEFT 域原点下声明 ccw 的三角形按逆时针排，cw 的相反 */
      if (!ccw_visible || cw_visible)
         bad++;
   }
   if (ccw_visible)
      bad += verify_image(test, img, &sh, 1);
   report(test, bad, ms);
}

/* 补丁控制点数 1 与 32：外壳着色器是 tess_tesc1/tess_tesc32（输出补丁分别 1 与 32 个控制点），
 * 域着色器是 tess_fixed.tese（不看控制点，固定画 (16,16)～(48,48) 的方块），管线的
 * patchControlPoints 与绘制顶点数都等于控制点数。两组判据相同：方块内部是补丁颜色，外面是清屏色 */
static void
run_tess_patch_size(uint32_t nctl, int pipe, const char *test)
{
   shape_t sh;
   vtx_reset();
   for (uint32_t i = 0; i < nctl; i++)
      vtx_add(8.0f + (float)i, 8.0f, RED_RGBA); /* 控制点位置不参与：域着色器不读控制点 */
   vtx_upload();
   sh_rect(&sh, 16.0f, 16.0f, 48.0f, 48.0f, MAGENTA_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(pipe);
   tess_levels(2.0f, 2.0f);
   vkCmdDraw(g.cmd, nctl, 1, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 一次绘制 524288 个实例，每个实例一个 4 控制点的补丁（做法照 CTS 的
 * dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug，差别见 tess_big.tesc 的文件头）。
 * 控制点是单位方格的四个角；控制段按实例号给级别：每 64 个实例里的最后 8 个级别 1，其余级别 0。
 * 画出来的 65536 个补丁按序号排成 256×256 格、每格四分之一像素，铺满 64×64 的画面。
 * 判据：整幅都是补丁颜色。某一段实例没有执行（或实例号取错）时，对应的那些格是清屏色。
 * 实例数超过 65535，驱动里按实例数派发的各段都要处理这个数量 */
static void
run_tess_instances_big(void)
{
   const char *test = "tess-instances-big";
   shape_t sh;
   vtx_reset();
   vtx_add_ndc(0.0f, 0.0f, GREEN_RGBA);
   vtx_add_ndc(1.0f, 0.0f, GREEN_RGBA);
   vtx_add_ndc(1.0f, 1.0f, GREEN_RGBA);
   vtx_add_ndc(0.0f, 1.0f, GREEN_RGBA);
   vtx_upload();
   /* 矩形比画面各边大 2 个像素：整幅的每个像素都算在形状内部，都要判 */
   sh_rect(&sh, -2.0f, -2.0f, (float)CANVAS + 2.0f, (float)CANVAS + 2.0f, GREEN_RGBA);

   begin_render(FB_SINGLE);
   bind_pipe(P_TESS_BIG);
   vkCmdDraw(g.cmd, TESS_QUAD_VTX, TESS_BIG_INSTANCES, 0, 0);
   const double ms = end_render_and_wait(IMG_SINGLE, 1, test);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 两路并发细分（-tess-mq）
 *
 * 用途：查两路 GPU 提交同时做细分绘制时，细分与几何阶段使用的临时堆（poly heap）是否互相覆盖。
 * 两条线程（"路"）各自持有命令池、命令缓冲、离屏图像、帧缓冲、顶点缓冲、读回缓冲与 fence，
 * 每轮先在同步屏障上会合，再各自录制、提交、等 fence、读回并逐像素比对。
 * 两条 GPU 队列的取法：
 *   - 第一个支持图形的队列族 queueCount ≥ 2：建一个设备，取该族的 0、1 两条队列；
 *   - 否则：在同一物理设备上建两个设备，各取一条队列。两个设备的函数指针分别取，不混用。
 * 场景：0 号路在左半幅画红色三角形，1 号路在右半幅画绿色三角形，两块互不重叠、颜色不同。
 * 一路的临时堆被另一路改写时，细分顶点会落到另一路的位置或带上另一路的颜色，在像素上可见。
 * 细分级别取 min(64, maxTessellationGenerationLevel)，同一补丁画 MQ_INSTANCES 个实例，使每次绘制
 * 占用的临时堆不小。顶点着色器 tess_mq_vs 按实例号把实例 i 平移到本路半幅里第 i % MQ_COLS 列、
 * 第 i / MQ_COLS 行的格子（格边长 MQ_CELL_PX），各实例互不重叠：哪个实例画错、缺失，它的格子里就
 * 看得出，不会被别的实例盖住。
 * 判据：每轮的读回图与本路的期望逐像素相符（通道容差 ±1，三角形边界 1 像素不判）；第一个不符的
 * 像素落在某个实例的三角形里时，一并写出实例号。
 * 任一路出错（像素不符、VkResult 失败、fence 超时）即置停止标志，两路在下一轮的屏障之后一起退出。
 * ------------------------------------------------------------------------------------------------------------------ */
#define MQ_LANES 2u           /* 并发的路数 */
#define MQ_INSTANCES 8u       /* 每次绘制的实例数 */
#define MQ_ROUNDS_DEFAULT 200u /* 每路的缺省轮数 */
/* 实例的格子：MQ_COLS 列，格边长 MQ_CELL_PX 像素，即 tess_mq_vs.vert 的 0.5 NDC（画布边长的四分之一）。
 * 本路半幅宽 CANVAS / 2，放得下 MQ_COLS 列；MQ_INSTANCES / MQ_COLS 行放得下画布的高 */
#define MQ_COLS 2u
#define MQ_CELL_PX ((float)CANVAS / 4.0f)
_Static_assert(MQ_COLS * (CANVAS / 4u) <= CANVAS / 2u, "tess-mq cells must fit in a lane's half");
_Static_assert((MQ_INSTANCES / MQ_COLS) * (CANVAS / 4u) <= CANVAS, "tess-mq cells must fit in the canvas height");

/* 本探针用到的设备级函数。两个设备的路径下每个设备各取一份：设备级函数指针只对取它的设备有效 */
#define MQ_FUNCS(X)                                                                                                \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) X(vkDestroyBuffer)                 \
   X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory)       \
   X(vkFlushMappedMemoryRanges) X(vkInvalidateMappedMemoryRanges) X(vkCreateImage) X(vkDestroyImage)               \
   X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView)                 \
   X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout)           \
   X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCreateRenderPass) X(vkDestroyRenderPass)                  \
   X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateCommandPool) X(vkDestroyCommandPool)                   \
   X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)               \
   X(vkCmdBindPipeline) X(vkCmdBindVertexBuffers) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)              \
   X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer)                 \
   X(vkCmdPushConstants) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) X(vkWaitForFences) X(vkGetFenceStatus) \
   X(vkQueueSubmit)

typedef struct {
#define MQ_MEMBER(name) PFN_##name name;
   MQ_FUNCS(MQ_MEMBER)
#undef MQ_MEMBER
} mq_fn;

/* 一个 VkDevice 与建在它上面、两路可以共用的对象（着色器模块、管线布局、渲染通道、管线） */
typedef struct {
   VkDevice dev;
   mq_fn fn;
   VkShaderModule vs, tcs, tes, fs;
   VkPipelineLayout pl;
   VkRenderPass rp;
   VkPipeline pipe;
} mq_dev;

/* 一路：自己的队列、命令缓冲、图像、缓冲与 fence；结果由本路线程写，主线程在线程结束后读 */
typedef struct {
   uint32_t id;
   mq_dev *d;
   VkQueue queue;
   VkCommandPool pool;
   VkCommandBuffer cmd;
   VkFence fence;
   VkImage img;
   VkDeviceMemory imem;
   VkImageView view;
   VkFramebuffer fb;
   VkBuffer vbuf, rbuf;
   VkDeviceMemory vmem, rmem;
   void *vmap, *rmap;
   int vcoh, rcoh;          /* 内存是否 HOST_COHERENT：不是时写后 flush、读前 invalidate */
   shape_t shape;           /* 本路 0 号实例的期望形状与颜色，顶点缓冲按它填 */
   shape_t inst[MQ_INSTANCES]; /* 各实例的期望形状：0 号实例的形状平移到各自的格子 */
   float level;             /* 细分级别 */
   uint32_t rounds;         /* 要运行的轮数 */
   uint32_t passed;         /* 通过的轮数 */
   int status;              /* EXIT_PASS、EXIT_MISMATCH、EXIT_VK_ERROR 或 EXIT_TIMEOUT */
   char msg[256];           /* 出错时的说明，主线程在线程结束后打印 */
} mq_lane;

static SYNCHRONIZATION_BARRIER mq_barrier;
static volatile LONG mq_stop; /* 非 0：有一路出错，两路在下一轮的屏障之后退出 */

/* 本路出错：记下结论并置停止标志。返回 status，便于调用处直接 return */
static int
mq_lane_fail(mq_lane *l, int status, const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(l->msg, sizeof(l->msg), fmt, ap);
   va_end(ap);
   l->status = status;
   InterlockedExchange(&mq_stop, 1);
   return status;
}

#define MQ_LANE_TRY(l, call)                                                                                       \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS)                                                                                        \
         return mq_lane_fail((l), EXIT_VK_ERROR, "%s -> %s (%d)%s", #call, vk_result_str(r_), (int)r_,            \
                             r_ == VK_ERROR_DEVICE_LOST ? "  [GPU fault / job timeout / engine reset: check the "  \
                                                          "GPU driver log]"                                       \
                                                        : "");                                                     \
   } while (0)

/* 一轮：录制"清屏 + 一次细分直接绘制 + 拷到读回缓冲"，提交、等 fence、逐像素比对 */
static int
mq_lane_round(mq_lane *l, uint32_t round)
{
   const mq_fn *f = &l->d->fn;
   /* 读回缓冲先清 0：本轮的拷贝没有执行时，上一轮留下的正确图像不会被当作本轮的结果 */
   memset(l->rmap, 0, (size_t)CANVAS * CANVAS * 4u);
   if (!l->rcoh) {
      VkMappedMemoryRange mr;
      memset(&mr, 0, sizeof(mr));
      mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      mr.memory = l->rmem;
      mr.size = VK_WHOLE_SIZE;
      MQ_LANE_TRY(l, f->vkFlushMappedMemoryRanges(l->d->dev, 1, &mr));
   }

   MQ_LANE_TRY(l, f->vkResetCommandBuffer(l->cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   MQ_LANE_TRY(l, f->vkBeginCommandBuffer(l->cmd, &bi));

   VkClearValue cv;
   memset(&cv, 0, sizeof(cv));
   cv.color.float32[0] = (float)CLEAR_RGBA[0] / 255.0f;
   cv.color.float32[1] = (float)CLEAR_RGBA[1] / 255.0f;
   cv.color.float32[2] = (float)CLEAR_RGBA[2] / 255.0f;
   cv.color.float32[3] = 1.0f;
   VkRenderPassBeginInfo rbi;
   memset(&rbi, 0, sizeof(rbi));
   rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rbi.renderPass = l->d->rp;
   rbi.framebuffer = l->fb;
   rbi.renderArea.extent.width = CANVAS;
   rbi.renderArea.extent.height = CANVAS;
   rbi.clearValueCount = 1;
   rbi.pClearValues = &cv;
   f->vkCmdBeginRenderPass(l->cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   VkViewport vpt;
   memset(&vpt, 0, sizeof(vpt));
   vpt.width = (float)CANVAS;
   vpt.height = (float)CANVAS;
   vpt.maxDepth = 1.0f;
   f->vkCmdSetViewport(l->cmd, 0, 1, &vpt);
   VkRect2D sc;
   memset(&sc, 0, sizeof(sc));
   sc.extent.width = CANVAS;
   sc.extent.height = CANVAS;
   f->vkCmdSetScissor(l->cmd, 0, 1, &sc);
   const VkDeviceSize off = 0;
   f->vkCmdBindVertexBuffers(l->cmd, 0, 1, &l->vbuf, &off);
   f->vkCmdBindPipeline(l->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l->d->pipe);
   tess_pc pc;
   memset(&pc, 0, sizeof(pc));
   for (int i = 0; i < 4; i++)
      pc.outer[i] = l->level;
   pc.inner[0] = l->level;
   pc.inner[1] = l->level;
   f->vkCmdPushConstants(l->cmd, l->d->pl,
                         VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, 0,
                         TESS_PC_BYTES, &pc);
   f->vkCmdDraw(l->cmd, TESS_PATCH_VTX, MQ_INSTANCES, 0, 0);
   f->vkCmdEndRenderPass(l->cmd);

   /* 渲染通道的终了布局已是 TRANSFER_SRC_OPTIMAL，这里只补颜色写到拷贝读的执行与内存依赖 */
   VkImageMemoryBarrier b;
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = l->img;
   b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   b.subresourceRange.levelCount = 1;
   b.subresourceRange.layerCount = 1;
   f->vkCmdPipelineBarrier(l->cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                           0, NULL, 0, NULL, 1, &b);
   VkBufferImageCopy region;
   memset(&region, 0, sizeof(region));
   region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   region.imageSubresource.layerCount = 1;
   region.imageExtent.width = CANVAS;
   region.imageExtent.height = CANVAS;
   region.imageExtent.depth = 1;
   f->vkCmdCopyImageToBuffer(l->cmd, l->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, l->rbuf, 1, &region);
   /* 拷贝写缓冲到主机读之间的依赖：fence 只保证执行完成，主机可见还要这条屏障 */
   VkMemoryBarrier hb;
   memset(&hb, 0, sizeof(hb));
   hb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   hb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   hb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
   f->vkCmdPipelineBarrier(l->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, NULL, 0,
                           NULL);
   MQ_LANE_TRY(l, f->vkEndCommandBuffer(l->cmd));

   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &l->cmd;
   MQ_LANE_TRY(l, f->vkResetFences(l->d->dev, 1, &l->fence));
   MQ_LANE_TRY(l, f->vkQueueSubmit(l->queue, 1, &si, l->fence));
   const VkResult wr = f->vkWaitForFences(l->d->dev, 1, &l->fence, VK_TRUE, g.timeout_ns);
   if (wr == VK_TIMEOUT)
      return mq_lane_fail(l, EXIT_TIMEOUT, "round %u: fence not signaled after %.0f ms (vkGetFenceStatus -> %s)",
                          round, (double)g.timeout_ns / 1e6,
                          vk_result_str(f->vkGetFenceStatus(l->d->dev, l->fence)));
   MQ_LANE_TRY(l, wr);
   if (!l->rcoh) {
      VkMappedMemoryRange mr;
      memset(&mr, 0, sizeof(mr));
      mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      mr.memory = l->rmem;
      mr.size = VK_WHOLE_SIZE;
      MQ_LANE_TRY(l, f->vkInvalidateMappedMemoryRanges(l->d->dev, 1, &mr));
   }

   /* 逐像素比对：任一实例的三角形内是本路的颜色，所有三角形外是清屏色，任一三角形的边界 1 像素不判。
    * 各实例的格子互不重叠，所以每个像素至多属于一个实例。记下第一个不符的像素、它所属的实例与不符总数 */
   const uint8_t *img = (const uint8_t *)l->rmap;
   uint32_t bad = 0, bx = 0, by = 0;
   int binst = -1;
   const uint8_t *bgot = NULL, *bwant = NULL;
   for (uint32_t j = 0; j < CANVAS; j++) {
      for (uint32_t i = 0; i < CANVAS; i++) {
         int c = -1, inst = -1;
         for (uint32_t k = 0; k < MQ_INSTANCES && c != 0; k++) {
            const int ck = shape_classify(&l->inst[k], (float)i + 0.5f, (float)j + 0.5f);
            if (ck != -1) {
               c = ck;
               inst = (int)k;
            }
         }
         if (c == 0)
            continue;
         const uint8_t *got = img + ((size_t)j * CANVAS + i) * 4u;
         const uint8_t *want = c == 1 ? l->shape.col : CLEAR_RGBA;
         if (abs((int)got[0] - (int)want[0]) > 1 || abs((int)got[1] - (int)want[1]) > 1 ||
             abs((int)got[2] - (int)want[2]) > 1 || abs((int)got[3] - (int)want[3]) > 1) {
            if (bad == 0) {
               bx = i;
               by = j;
               binst = inst;
               bgot = got;
               bwant = want;
            }
            bad++;
         }
      }
   }
   if (bad != 0) {
      char where[48] = "outside every instance";
      if (binst >= 0)
         snprintf(where, sizeof(where), "inside instance %d", binst);
      return mq_lane_fail(l, EXIT_MISMATCH,
                          "round %u: first wrong pixel (%u,%u) %s got %u,%u,%u,%u want %u,%u,%u,%u; "
                          "%u pixel(s) wrong",
                          round, bx, by, where, bgot[0], bgot[1], bgot[2], bgot[3], bwant[0], bwant[1], bwant[2],
                          bwant[3], bad);
   }
   l->passed++;
   return EXIT_PASS;
}

/* 线程入口：每轮先在屏障上会合，使两路的提交尽量同时开始；屏障之后看停止标志 */
static DWORD WINAPI
mq_lane_thread(LPVOID param)
{
   mq_lane *l = (mq_lane *)param;
   for (uint32_t r = 0; r < l->rounds; r++) {
      EnterSynchronizationBarrier(&mq_barrier, 0);
      if (InterlockedCompareExchange(&mq_stop, 0, 0) != 0)
         break;
      /* 出错的一路已置停止标志，仍进入下一轮的屏障，另一路因此不会在屏障上一直等 */
      if (l->status == EXIT_PASS)
         (void)mq_lane_round(l, r);
   }
   return 0;
}

/* 取一个 VkDevice 的本探针函数表 */
static void
mq_load_fn(mq_dev *d)
{
#define MQ_LOAD(name)                                                                                              \
   d->fn.name = (PFN_##name)vkGetDeviceProcAddr(d->dev, #name);                                                    \
   if (d->fn.name == NULL)                                                                                         \
      fail_other(EXIT_VK_ERROR, "missing device entry point " #name " (tess-mq)");
   MQ_FUNCS(MQ_LOAD)
#undef MQ_LOAD
}

/* 建设备：一个队列族，queue_count 条队列，只开 tessellationShader */
static void
mq_create_device(mq_dev *d, uint32_t qfam, uint32_t queue_count)
{
   const float prio[2] = {1.0f, 1.0f};
   VkDeviceQueueCreateInfo qci;
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   qci.queueFamilyIndex = qfam;
   qci.queueCount = queue_count;
   qci.pQueuePriorities = prio;
   VkPhysicalDeviceFeatures want;
   memset(&want, 0, sizeof(want));
   want.tessellationShader = VK_TRUE;
   VkDeviceCreateInfo dci;
   memset(&dci, 0, sizeof(dci));
   dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   dci.queueCreateInfoCount = 1;
   dci.pQueueCreateInfos = &qci;
   dci.pEnabledFeatures = &want;
   VK_TRY(vkCreateDevice(g.pd, &dci, NULL, &d->dev));
   mq_load_fn(d);
}

static VkShaderModule
mq_shader(const mq_dev *d, const uint32_t *code, uint32_t words)
{
   VkShaderModuleCreateInfo ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   ci.codeSize = (size_t)words * 4u;
   ci.pCode = code;
   VkShaderModule m = VK_NULL_HANDLE;
   VK_TRY(d->fn.vkCreateShaderModule(d->dev, &ci, NULL, &m));
   return m;
}

/* 设备上两路共用的对象：着色器（tess_tesc、tess_tri、geom_fs 与 tess-domain-tri 相同；顶点段是按实例号
 * 把实例排进格子的 tess_mq_vs）、带 32 字节推常量的管线布局、终了布局为 TRANSFER_SRC_OPTIMAL 的渲染通道、
 * 三角形域细分管线 */
static void
mq_create_shared(mq_dev *d)
{
   const mq_fn *f = &d->fn;
   d->vs = mq_shader(d, tess_mq_vs_spv, TESS_MQ_VS_SPV_WORDS);
   d->tcs = mq_shader(d, tess_tesc_spv, TESS_TESC_SPV_WORDS);
   d->tes = mq_shader(d, tess_tri_spv, TESS_TRI_SPV_WORDS);
   d->fs = mq_shader(d, geom_fs_spv, GEOM_FS_SPV_WORDS);

   VkPushConstantRange pcr;
   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
   pcr.size = TESS_PC_BYTES;
   VkPipelineLayoutCreateInfo plci;
   memset(&plci, 0, sizeof(plci));
   plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   plci.pushConstantRangeCount = 1;
   plci.pPushConstantRanges = &pcr;
   VK_TRY(f->vkCreatePipelineLayout(d->dev, &plci, NULL, &d->pl));

   VkAttachmentDescription att;
   memset(&att, 0, sizeof(att));
   att.format = VK_FORMAT_R8G8B8A8_UNORM;
   att.samples = VK_SAMPLE_COUNT_1_BIT;
   att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   VkAttachmentReference ref;
   memset(&ref, 0, sizeof(ref));
   ref.attachment = 0;
   ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sp;
   memset(&sp, 0, sizeof(sp));
   sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sp.colorAttachmentCount = 1;
   sp.pColorAttachments = &ref;
   /* 上一轮的拷贝读完图像之后，本轮才能清屏写入 */
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = VK_SUBPASS_EXTERNAL;
   dep.dstSubpass = 0;
   dep.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   VkRenderPassCreateInfo rpci;
   memset(&rpci, 0, sizeof(rpci));
   rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   rpci.attachmentCount = 1;
   rpci.pAttachments = &att;
   rpci.subpassCount = 1;
   rpci.pSubpasses = &sp;
   rpci.dependencyCount = 1;
   rpci.pDependencies = &dep;
   VK_TRY(f->vkCreateRenderPass(d->dev, &rpci, NULL, &d->rp));

   VkPipelineShaderStageCreateInfo st[4];
   memset(st, 0, sizeof(st));
   const VkShaderStageFlagBits stages[4] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, VK_SHADER_STAGE_FRAGMENT_BIT};
   const VkShaderModule mods[4] = {d->vs, d->tcs, d->tes, d->fs};
   for (int i = 0; i < 4; i++) {
      st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[i].stage = stages[i];
      st[i].module = mods[i];
      st[i].pName = "main";
   }
   /* 顶点格式与其它组相同：(x, y) 是 NDC，(r, g, b) 是颜色，步长 20 字节 */
   VkVertexInputBindingDescription bd;
   memset(&bd, 0, sizeof(bd));
   bd.stride = 5u * sizeof(float);
   bd.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
   VkVertexInputAttributeDescription ad[2];
   memset(ad, 0, sizeof(ad));
   ad[0].location = 0;
   ad[0].format = VK_FORMAT_R32G32_SFLOAT;
   ad[1].location = 1;
   ad[1].format = VK_FORMAT_R32G32B32_SFLOAT;
   ad[1].offset = 2u * sizeof(float);
   VkPipelineVertexInputStateCreateInfo vi;
   memset(&vi, 0, sizeof(vi));
   vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vi.vertexBindingDescriptionCount = 1;
   vi.pVertexBindingDescriptions = &bd;
   vi.vertexAttributeDescriptionCount = 2;
   vi.pVertexAttributeDescriptions = ad;
   VkPipelineInputAssemblyStateCreateInfo ia;
   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
   VkPipelineTessellationStateCreateInfo ts;
   memset(&ts, 0, sizeof(ts));
   ts.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
   ts.patchControlPoints = TESS_PATCH_VTX;
   VkPipelineViewportStateCreateInfo vp;
   memset(&vp, 0, sizeof(vp));
   vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vp.viewportCount = 1;
   vp.scissorCount = 1;
   VkPipelineRasterizationStateCreateInfo rs;
   memset(&rs, 0, sizeof(rs));
   rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rs.polygonMode = VK_POLYGON_MODE_FILL;
   rs.cullMode = VK_CULL_MODE_NONE;
   rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   rs.lineWidth = 1.0f;
   VkPipelineMultisampleStateCreateInfo ms;
   memset(&ms, 0, sizeof(ms));
   ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
   VkPipelineColorBlendAttachmentState cba;
   memset(&cba, 0, sizeof(cba));
   cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                        VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo cbs;
   memset(&cbs, 0, sizeof(cbs));
   cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cbs.attachmentCount = 1;
   cbs.pAttachments = &cba;
   const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineDynamicStateCreateInfo ds;
   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   ds.dynamicStateCount = 2;
   ds.pDynamicStates = dyn;
   VkGraphicsPipelineCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pci.stageCount = 4;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pTessellationState = &ts;
   pci.pViewportState = &vp;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &ms;
   pci.pColorBlendState = &cbs;
   pci.pDynamicState = &ds;
   pci.layout = d->pl;
   pci.renderPass = d->rp;
   VK_TRY(f->vkCreateGraphicsPipelines(d->dev, VK_NULL_HANDLE, 1, &pci, NULL, &d->pipe));
}

/* 建一个主机可见的缓冲并映射。返回内存是否 HOST_COHERENT */
static int
mq_buffer(const mq_dev *d, VkDeviceSize bytes, VkBufferUsageFlags usage, VkBuffer *buf, VkDeviceMemory *mem,
          void **map)
{
   const mq_fn *f = &d->fn;
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(f->vkCreateBuffer(d->dev, &bci, NULL, buf));
   VkMemoryRequirements req;
   f->vkGetBufferMemoryRequirements(d->dev, *buf, &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the tess-mq buffers");
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(f->vkAllocateMemory(d->dev, &mai, NULL, mem));
   VK_TRY(f->vkBindBufferMemory(d->dev, *buf, *mem, 0));
   VK_TRY(f->vkMapMemory(d->dev, *mem, 0, VK_WHOLE_SIZE, 0, map));
   return (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
}

/* 建一路的私有对象：命令池与命令缓冲、fence、颜色图像与帧缓冲、顶点缓冲（写入本路的补丁）、读回缓冲 */
static void
mq_create_lane(mq_lane *l, uint32_t qfam)
{
   const mq_dev *d = l->d;
   const mq_fn *f = &d->fn;
   VkCommandPoolCreateInfo cpci;
   memset(&cpci, 0, sizeof(cpci));
   cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   cpci.queueFamilyIndex = qfam;
   VK_TRY(f->vkCreateCommandPool(d->dev, &cpci, NULL, &l->pool));
   VkCommandBufferAllocateInfo cbai;
   memset(&cbai, 0, sizeof(cbai));
   cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cbai.commandPool = l->pool;
   cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cbai.commandBufferCount = 1;
   VK_TRY(f->vkAllocateCommandBuffers(d->dev, &cbai, &l->cmd));
   VkFenceCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   VK_TRY(f->vkCreateFence(d->dev, &fci, NULL, &l->fence));

   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_R8G8B8A8_UNORM;
   ici.extent.width = CANVAS;
   ici.extent.height = CANVAS;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(f->vkCreateImage(d->dev, &ici, NULL, &l->img));
   VkMemoryRequirements req;
   f->vkGetImageMemoryRequirements(d->dev, l->img, &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no DEVICE_LOCAL memory type for the tess-mq color images");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(f->vkAllocateMemory(d->dev, &mai, NULL, &l->imem));
   VK_TRY(f->vkBindImageMemory(d->dev, l->img, l->imem, 0));
   VkImageViewCreateInfo vci;
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = l->img;
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = VK_FORMAT_R8G8B8A8_UNORM;
   vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = 1;
   VK_TRY(f->vkCreateImageView(d->dev, &vci, NULL, &l->view));
   VkFramebufferCreateInfo fbci;
   memset(&fbci, 0, sizeof(fbci));
   fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fbci.renderPass = d->rp;
   fbci.attachmentCount = 1;
   fbci.pAttachments = &l->view;
   fbci.width = CANVAS;
   fbci.height = CANVAS;
   fbci.layers = 1;
   VK_TRY(f->vkCreateFramebuffer(d->dev, &fbci, NULL, &l->fb));

   l->vcoh = mq_buffer(d, 3u * 5u * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &l->vbuf, &l->vmem, &l->vmap);
   l->rcoh = mq_buffer(d, (VkDeviceSize)CANVAS * CANVAS * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &l->rbuf, &l->rmem,
                       &l->rmap);
   /* 本路的补丁：三个控制点按像素坐标给，换成 NDC 写进顶点缓冲；颜色与期望形状相同 */
   float *v = (float *)l->vmap;
   for (int k = 0; k < 3; k++) {
      v[k * 5 + 0] = ndc_x(l->shape.x[k]);
      v[k * 5 + 1] = ndc_y(l->shape.y[k]);
      v[k * 5 + 2] = (float)l->shape.col[0] / 255.0f;
      v[k * 5 + 3] = (float)l->shape.col[1] / 255.0f;
      v[k * 5 + 4] = (float)l->shape.col[2] / 255.0f;
   }
   if (!l->vcoh) {
      VkMappedMemoryRange mr;
      memset(&mr, 0, sizeof(mr));
      mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      mr.memory = l->vmem;
      mr.size = VK_WHOLE_SIZE;
      VK_TRY(f->vkFlushMappedMemoryRanges(d->dev, 1, &mr));
   }
}

static void
mq_destroy_lane(mq_lane *l)
{
   const mq_dev *d = l->d;
   const mq_fn *f = &d->fn;
   f->vkDestroyBuffer(d->dev, l->rbuf, NULL);
   f->vkFreeMemory(d->dev, l->rmem, NULL); /* 释放内存时映射一起解除 */
   f->vkDestroyBuffer(d->dev, l->vbuf, NULL);
   f->vkFreeMemory(d->dev, l->vmem, NULL);
   f->vkDestroyFramebuffer(d->dev, l->fb, NULL);
   f->vkDestroyImageView(d->dev, l->view, NULL);
   f->vkDestroyImage(d->dev, l->img, NULL);
   f->vkFreeMemory(d->dev, l->imem, NULL);
   f->vkDestroyFence(d->dev, l->fence, NULL);
   f->vkDestroyCommandPool(d->dev, l->pool, NULL);
}

static void
mq_destroy_dev(mq_dev *d)
{
   const mq_fn *f = &d->fn;
   f->vkDestroyPipeline(d->dev, d->pipe, NULL);
   f->vkDestroyRenderPass(d->dev, d->rp, NULL);
   f->vkDestroyPipelineLayout(d->dev, d->pl, NULL);
   f->vkDestroyShaderModule(d->dev, d->fs, NULL);
   f->vkDestroyShaderModule(d->dev, d->tes, NULL);
   f->vkDestroyShaderModule(d->dev, d->tcs, NULL);
   f->vkDestroyShaderModule(d->dev, d->vs, NULL);
   f->vkDestroyDevice(d->dev, NULL);
}

/* -tess-mq：在主设备建立之前运行，自建设备、自行销毁。返回 EXIT_PASS、EXIT_MISMATCH、EXIT_VK_ERROR 或
 * EXIT_TIMEOUT；超时与 VkResult 失败时不销毁对象（GPU 可能仍在执行），由调用处直接结束进程 */
static int
run_tess_mq(uint32_t qfam, uint32_t queue_count, uint32_t max_level, uint32_t rounds)
{
   const char *test = "tess-mq";
   if (!g.feat.tessellationShader) {
      skip_test(test, "VkPhysicalDeviceFeatures.tessellationShader=false");
      return EXIT_PASS;
   }
   g_step = "tess-mq setup";
   const int one_dev = queue_count >= MQ_LANES;
   mq_dev devs[MQ_LANES];
   mq_lane lanes[MQ_LANES];
   memset(devs, 0, sizeof(devs));
   memset(lanes, 0, sizeof(lanes));
   const uint32_t ndev = one_dev ? 1u : MQ_LANES;
   if (one_dev) {
      printf("TESS-MQ path: one device, queues 0 and 1 of queue family %u (queueCount %u)\n", qfam, queue_count);
      mq_create_device(&devs[0], qfam, MQ_LANES);
   } else {
      printf("TESS-MQ path: two devices on one physical device, queue 0 of queue family %u each (queueCount %u)\n",
             qfam, queue_count);
      for (uint32_t i = 0; i < ndev; i++)
         mq_create_device(&devs[i], qfam, 1);
   }
   for (uint32_t i = 0; i < ndev; i++)
      mq_create_shared(&devs[i]);

   const float level = max_level >= 64u ? 64.0f : (float)max_level;
   printf("TESS-MQ triangle domain, level %g, %u instances per draw, %u rounds per lane\n", (double)level,
          MQ_INSTANCES, rounds);
   for (uint32_t i = 0; i < MQ_LANES; i++) {
      mq_lane *l = &lanes[i];
      l->id = i;
      l->d = one_dev ? &devs[0] : &devs[i];
      l->d->fn.vkGetDeviceQueue(l->d->dev, qfam, one_dev ? i : 0u, &l->queue);
      if (l->queue == VK_NULL_HANDLE)
         fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL (tess-mq)");
      /* 0 号路左半幅红色、1 号路右半幅绿色：两块不重叠，颜色也不同。0 号实例在本路半幅左上角的格子里，
       * 三个顶点离格边 2 像素；实例 k 平移 (k % MQ_COLS, k / MQ_COLS) 格，与 tess_mq_vs 的平移相同 */
      const float x0 = i == 0 ? 0.0f : (float)CANVAS / 2.0f;
      const float c = MQ_CELL_PX;
      sh_tri(&l->shape, x0 + 2.0f, 2.0f, x0 + c - 2.0f, 2.0f, x0 + c / 2.0f, c - 2.0f, i == 0 ? RED_RGBA : GREEN_RGBA);
      for (uint32_t k = 0; k < MQ_INSTANCES; k++) {
         const float dx = (float)(k % MQ_COLS) * c, dy = (float)(k / MQ_COLS) * c;
         l->inst[k] = l->shape;
         for (int v = 0; v < 3; v++) {
            l->inst[k].x[v] += dx;
            l->inst[k].y[v] += dy;
         }
      }
      l->level = level;
      l->rounds = rounds;
      l->status = EXIT_PASS;
      mq_create_lane(l, qfam);
   }

   g_step = "tess-mq run";
   mq_stop = 0;
   if (!InitializeSynchronizationBarrier(&mq_barrier, (LONG)MQ_LANES, -1))
      fail_other(EXIT_VK_ERROR, "InitializeSynchronizationBarrier failed (tess-mq)");
   HANDLE th[MQ_LANES];
   const double t0 = now_ms();
   for (uint32_t i = 0; i < MQ_LANES; i++) {
      th[i] = CreateThread(NULL, 0, mq_lane_thread, &lanes[i], 0, NULL);
      if (th[i] == NULL) {
         printf("ERROR: CreateThread failed (GetLastError %lu) in step '%s'\n", GetLastError(), g_step);
         fflush(stdout);
         return EXIT_VK_ERROR;
      }
   }
   WaitForMultipleObjects(MQ_LANES, th, TRUE, INFINITE);
   const double ms = now_ms() - t0;
   for (uint32_t i = 0; i < MQ_LANES; i++)
      CloseHandle(th[i]);
   DeleteSynchronizationBarrier(&mq_barrier);

   int code = EXIT_PASS;
   for (uint32_t i = 0; i < MQ_LANES; i++) {
      const mq_lane *l = &lanes[i];
      printf("TESS-MQ lane %u: %u/%u rounds passed%s%s\n", l->id, l->passed, rounds,
             l->status != EXIT_PASS ? "; " : "", l->status != EXIT_PASS ? l->msg : "");
      /* 严重程度：VkResult 失败、超时高于像素不符 */
      if (l->status == EXIT_VK_ERROR || l->status == EXIT_TIMEOUT)
         code = l->status;
      else if (l->status == EXIT_MISMATCH && code == EXIT_PASS)
         code = EXIT_MISMATCH;
   }
   if (code == EXIT_PASS) {
      g.pass++;
      printf("TEST %-18s PASS  (%u lanes x %u rounds, %.0f ms)\n", test, MQ_LANES, rounds, ms);
   } else {
      g.fail++;
      printf("TEST %-18s FAIL  (see the TESS-MQ lane lines above, %.0f ms)\n", test, ms);
   }
   fflush(stdout);
   if (code == EXIT_VK_ERROR || code == EXIT_TIMEOUT)
      return code;

   g_step = "tess-mq teardown";
   for (uint32_t i = 0; i < ndev; i++)
      VK_TRY(devs[i].fn.vkDeviceWaitIdle(devs[i].dev));
   for (uint32_t i = 0; i < MQ_LANES; i++)
      mq_destroy_lane(&lanes[i]);
   for (uint32_t i = 0; i < ndev; i++)
      mq_destroy_dev(&devs[i]);
   return code;
}

/* ------------------------------------------------------------------------------------------------------------------
 * main
 * ------------------------------------------------------------------------------------------------------------------ */
/* -mesh 组在单独的头文件里：它要用上面全部录制与判定函数，所以放在 main 之前包含 */
#include "vkgeom_mesh.h"
/* -mesh2 组同样：任务段 + 网格段，排在 -mesh 之后，两者不互相调用 */
#include "vkgeom_mesh2.h"

static void
usage(void)
{
   printf("vkgeom " VKGEOM_VERSION "\n"
          "usage: vkgeom [-d <device index>] [-t <timeout ms>] [-gs] [-xfb] [-stats] [-raster] [-sidefx] [-tess]\n"
          "              [-tess-mq] [-mq-rounds <n>] [-mesh] [-mesh2] [-v] [-q] [-o <dir>] [--validate]\n"
          "  -gs              run the geometry shader groups\n"
          "  -xfb             run the transform feedback groups\n"
          "  -stats           run the pipeline statistics groups\n"
          "  -raster          run the rasterization groups (1, 2, 4 and 16 viewports, an out-of-range viewport\n"
          "                   index, layers, clip and cull distances, line and point fill modes with every cull\n"
          "                   mode and both front faces, sample locations at every sample count); per-viewport\n"
          "                   depth ranges with depth clamping at two viewports\n"
          "  -sidefx          run the vertex/geometry shader side effect groups (storage buffer writes and\n"
          "                   atomic counters: exact for a non-indexed vertex draw, a range for an indexed one\n"
          "                   and for the geometry stage)\n"
          "  -tess            run the tessellation groups (triangle, quad and isoline domains; equal, fractional\n"
          "                   even and fractional odd spacing in point mode; levels 0, 0.5, 1, 64, above the\n"
          "                   limit and NaN; per patch TCS outputs; tessellation feeding a geometry shader;\n"
          "                   tessellation with transform feedback; an indirect tessellation draw; the two\n"
          "                   tessellation pipeline statistics counters)\n"
          "  -tess-mq         run two lanes (threads) of tessellated draws at the same time on two queues of one\n"
          "                   device, or on two devices when the graphics queue family has 1 queue; every round\n"
          "                   is read back and compared per lane. Runs only when given; not part of 'all'\n"
          "  -mq-rounds <n>   rounds per lane for -tess-mq, default 200\n"
          "  -mesh            run the mesh shader groups (a per-vertex colour block; a 4x2x3 dispatch grid; per\n"
          "                   primitive colours; gl_CullPrimitiveEXT; output counts below the declared maximum;\n"
          "                   zero output counts; lines; points with gl_PointSize; 4 layers via gl_Layer; 4\n"
          "                   viewports via gl_ViewportIndex; gl_PrimitiveID; gl_ClipDistance; 128 invocations\n"
          "                   sharing memory behind a barrier; a storage buffer and a push constant; a 4096-group\n"
          "                   draw at the declared maximum; the order of three groups and within one). Runs only\n"
          "                   when given; not part of 'all'\n"
          "  -mesh2           run the task shader groups (one task writing the mesh colour; a 2x2 task grid with\n"
          "                   per task workgroups; tasks that emit no mesh workgroup; a 3x2x2 emitted grid; a\n"
          "                   16384 byte payload checked word by word; payload atomics; three tasks drawing the\n"
          "                   same block in task order; 4096 tasks covering one pixel each), then the indirect,\n"
          "                   query, multiview and conditional rendering items (one indirect record; three\n"
          "                   records drawing a block per gl_DrawID; a record with no workgroup; a count buffer\n"
          "                   cutting the draws; indirect draws with and without a task shader; task and mesh\n"
          "                   invocation counts plus mesh primitives generated; a 0b11 view mask; four draws\n"
          "                   under conditional rendering). Runs only when given; not part of 'all'\n"
          "                   (no selector: all implemented groups except tess-mq, mesh and mesh2)\n"
          "  -d <n>           pick physical device n (default: first device with geometryShader)\n"
          "  -t <ms>          fence timeout, default 10000\n"
          "  -q               do not enable VK_EXT_debug_utils\n"
          "  -v               also print INFO messages and a per-group pixel map\n"
          "  -o <dir>         write every verified readback image to <dir>\\<group>.bmp\n"
          "  --validate       enable " VALIDATION_LAYER ", count messages, print a VALIDATION summary\n"
          "exit codes: 0 pass (skips allowed), 1 mismatch, 2 no loader, 3 instance, 4 Vulkan error,\n"
          "            5 timeout, 6 no suitable device, 7 validation errors, 64 usage\n");
}

static int
parse_u32(const char *s, uint32_t *out)
{
   char *end = NULL;
   const unsigned long v = strtoul(s, &end, 0);
   if (end == s || *end != '\0' || v > 0xFFFFFFFFul)
      return 0;
   *out = (uint32_t)v;
   return 1;
}

/* 崩溃时打印一行，便于板上判读：异常码与当前步骤 */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   const unsigned long code = ep != NULL ? (unsigned long)ep->ExceptionRecord->ExceptionCode : 0ul;
   printf("\nCRASH: exception 0x%08lx in step '%s'\n", code, g_step);
   fflush(stdout);
   TerminateProcess(GetCurrentProcess(), (UINT)code); /* 退出码就是异常码，不弹系统对话框 */
   return EXCEPTION_CONTINUE_SEARCH;
}

/* 断言失败与 abort() 的崩溃行。UCRT 的 abort() 先发 SIGABRT，处理函数返回后以 __fastfail 结束进程
 * （退出码 0xC0000409），不经过 crash_filter，所以另装这个处理函数。驱动 DLL 与本程序链接同一份 ucrtbase.dll，
 * 驱动里的断言同样走到这里。先刷新已缓冲的输出，再写崩溃行；返回后由 CRT 正常结束进程，退出码不变。
 * 只读 g_step、只调 printf 与 fflush，不分配内存。 */
static void
abort_handler(int sig)
{
   (void)sig;
   fflush(stdout);
   printf("\nCRASH: abort in step '%s'\n", g_step);
   fflush(stdout);
}

int
main(int argc, char **argv)
{
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, abort_handler);
   uint32_t want_dev = UINT32_MAX, timeout_ms = 10000, mq_rounds = MQ_ROUNDS_DEFAULT;
   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-gs") == 0) {
         g.want_gs = 1;
      } else if (strcmp(a, "-xfb") == 0) {
         g.want_xfb = 1;
      } else if (strcmp(a, "-stats") == 0) {
         g.want_stats = 1;
      } else if (strcmp(a, "-raster") == 0) {
         g.want_raster = 1;
      } else if (strcmp(a, "-sidefx") == 0) {
         g.want_sidefx = 1;
      } else if (strcmp(a, "-tess") == 0) {
         g.want_tess = 1;
      } else if (strcmp(a, "-mesh") == 0) {
         g.want_mesh = 1;
      } else if (strcmp(a, "-mesh2") == 0) {
         g.want_mesh2 = 1;
      } else if (strcmp(a, "-tess-mq") == 0) {
         g.want_tess_mq = 1;
      } else if (strcmp(a, "-mq-rounds") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &mq_rounds) &&
                 mq_rounds > 0) {
         i++;
      } else if (strcmp(a, "-v") == 0) {
         g.verbose = 1;
      } else if (strcmp(a, "-o") == 0 && i + 1 < argc) {
         g.dump_dir = argv[++i];
      } else if (strcmp(a, "-q") == 0) {
         g.quiet = 1;
      } else if (strcmp(a, "--validate") == 0) {
         g_validate = 1;
      } else if (strcmp(a, "-d") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &want_dev)) {
         i++;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &timeout_ms)) {
         i++;
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   if (timeout_ms == 0) {
      usage();
      return EXIT_USAGE;
   }
   g.timeout_ns = (uint64_t)timeout_ms * 1000000ull;
   g.mq_rounds = mq_rounds;
   /* 只给 -tess-mq 时只运行这一项，不再建主设备运行其余各组 */
   const int mq_only = g.want_tess_mq && !g.want_gs && !g.want_xfb && !g.want_stats && !g.want_raster &&
                       !g.want_sidefx && !g.want_tess && !g.want_mesh && !g.want_mesh2;

   printf("vkgeom %s, %s build; canvas %ux%u, timeout %u ms\n", VKGEOM_VERSION,
#if defined(_M_ARM64)
          "ARM64",
#elif defined(_M_IX86)
          "x86",
#else
          "x64",
#endif
          CANVAS, CANVAS, timeout_ms);
   printf("  groups: gs (24 tests), xfb (12 tests), stats (7 tests), raster (23 tests), sidefx (5 tests), "
          "tess (28 tests), tess-mq (1 test, only with -tess-mq), mesh (16 tests, only with -mesh), "
          "mesh2 (17 tests, only with -mesh2)%s\n",
          !g.want_gs && !g.want_xfb && !g.want_stats && !g.want_raster && !g.want_sidefx && !g.want_tess &&
                !g.want_tess_mq && !g.want_mesh && !g.want_mesh2
             ? "  [all]"
             : "");
   printf("  shaders: geom_vs %.16s geom_fs %.16s gs_tri3 %.16s xfb_vs %.16s xfb_gs %.16s stats_cs %.16s "
          "rast_vp_vs %.16s rast_fill %.16s tess_tesc %.16s tess_tri %.16s\n",
          GEOM_VS_SPV_SHA256, GEOM_FS_SPV_SHA256, GS_TRI3_SPV_SHA256, XFB_VS_SPV_SHA256, XFB_GS_SPV_SHA256,
          STATS_CS_SPV_SHA256, RAST_VP_VS_SPV_SHA256, RAST_FILL_SPV_SHA256, TESS_TESC_SPV_SHA256,
          TESS_TRI_SPV_SHA256);
   fflush(stdout);

   /* ---- loader ---- */
   g_step = "LoadLibraryW(vulkan-1.dll)";
   g.lib = LoadLibraryW(L"vulkan-1.dll");
   if (g.lib == NULL) {
      printf("ERROR: LoadLibraryW(vulkan-1.dll) failed (GetLastError %lu)\n", GetLastError());
      return finish(EXIT_NO_LOADER);
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g.lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf("ERROR: vulkan-1.dll has no vkGetInstanceProcAddr\n");
      return finish(EXIT_NO_LOADER);
   }
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf("ERROR: vulkan-1.dll has no vkCreateInstance\n");
      return finish(EXIT_NO_LOADER);
   }

   /* ---- instance（Vulkan 1.1 起；loader 支持 1.2 就用 1.2，层号与视口号输出在 1.2 里是核心特性） ---- */
   uint32_t loader_ver = VK_API_VERSION_1_1;
   if (vkEnumerateInstanceVersion != NULL && vkEnumerateInstanceVersion(&loader_ver) != VK_SUCCESS)
      loader_ver = VK_API_VERSION_1_1;
   const uint32_t inst_api = loader_ver >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;
   const int api12 = inst_api >= VK_API_VERSION_1_2;
   g_step = "vkCreateInstance";
   {
      VkApplicationInfo app;
      memset(&app, 0, sizeof(app));
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.pApplicationName = "vkgeom";
      app.applicationVersion = 1;
      app.pEngineName = "gpu-win";
      app.engineVersion = 1;
      app.apiVersion = inst_api;
      int use_debug = 0;
      if ((!g.quiet || g_validate) && vkEnumerateInstanceExtensionProperties != NULL) {
         VkExtensionProperties ext[256];
         uint32_t next = 256;
         const VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &next, ext);
         for (uint32_t i = 0; (r == VK_SUCCESS || r == VK_INCOMPLETE) && i < next; i++)
            if (strcmp(ext[i].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
               use_debug = 1;
      }
      if (g_validate) {
         int layer_ok = 0;
         uint32_t nlay = 0;
         if (vkEnumerateInstanceLayerProperties != NULL && vkEnumerateInstanceLayerProperties(&nlay, NULL) == VK_SUCCESS &&
             nlay > 0) {
            VkLayerProperties *lp = (VkLayerProperties *)calloc(nlay, sizeof(*lp));
            if (lp != NULL && vkEnumerateInstanceLayerProperties(&nlay, lp) >= 0)
               for (uint32_t i = 0; i < nlay; i++)
                  layer_ok |= strcmp(lp[i].layerName, VALIDATION_LAYER) == 0;
            free(lp);
         }
         const char *miss = !layer_ok ? "layer " VALIDATION_LAYER " not present (install the Vulkan SDK)"
                                      : !use_debug ? "VK_EXT_debug_utils not exposed by this loader" : NULL;
         if (miss != NULL) {
            printf("VALIDATION: --validate but %s\n", miss);
            return finish(EXIT_INSTANCE);
         }
      }
      static const char *const debug_ext[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
      static const char *const validation_layers[] = {VALIDATION_LAYER};
      VkDebugUtilsMessengerCreateInfoEXT mci;
      memset(&mci, 0, sizeof(mci));
      mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                            (g.verbose ? VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT : 0);
      mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
      mci.pfnUserCallback = debug_cb;
      VkInstanceCreateInfo ici;
      memset(&ici, 0, sizeof(ici));
      ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      ici.pApplicationInfo = &app;
      if (use_debug) {
         ici.pNext = &mci;
         ici.enabledExtensionCount = 1;
         ici.ppEnabledExtensionNames = debug_ext;
      }
      ici.enabledLayerCount = g_validate ? 1u : 0u;
      ici.ppEnabledLayerNames = g_validate ? validation_layers : NULL;
      VK_TRY(vkCreateInstance(&ici, NULL, &g.inst));
      if (use_debug) {
         vkCreateDebugUtilsMessengerEXT =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkCreateDebugUtilsMessengerEXT");
         vkDestroyDebugUtilsMessengerEXT =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkDestroyDebugUtilsMessengerEXT");
         if (vkCreateDebugUtilsMessengerEXT != NULL && vkDestroyDebugUtilsMessengerEXT != NULL &&
             vkCreateDebugUtilsMessengerEXT(g.inst, &mci, NULL, &g.messenger) != VK_SUCCESS)
            g.messenger = VK_NULL_HANDLE;
      }
   }
#define LOAD_INSTANCE(name)                                                                                        \
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                        \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing instance entry point " #name);
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

   /* ---- 选物理设备：缺省取第一个支持 geometryShader 的 ---- */
   g_step = "select device";
   uint32_t ndev = 0;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, NULL);
      if (r == VK_ERROR_INITIALIZATION_FAILED)
         ndev = 0;
      else if (r != VK_SUCCESS)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   if (ndev == 0)
      fail_other(EXIT_NO_DEVICE, "0 physical devices (PanVK: device missing / not brought up)");
   VkPhysicalDevice pds[16];
   if (ndev > 16)
      ndev = 16;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);
      if (r != VK_SUCCESS && r != VK_INCOMPLETE)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < ndev; i++) {
      VkPhysicalDeviceProperties p;
      VkPhysicalDeviceFeatures f;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      vkGetPhysicalDeviceFeatures(pds[i], &f);
      printf("  device[%u] %s (api %u.%u.%u, geometryShader %s, GS point size %s)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
             VK_API_VERSION_PATCH(p.apiVersion), f.geometryShader ? "yes" : "no",
             f.shaderTessellationAndGeometryPointSize ? "yes" : "no");
      if (want_dev == UINT32_MAX && pick == UINT32_MAX && f.geometryShader)
         pick = i;
   }
   if (want_dev != UINT32_MAX) {
      if (want_dev >= ndev)
         fail_other(EXIT_USAGE, "-d is beyond the device count");
      pick = want_dev;
   } else if (pick == UINT32_MAX) {
      printf("  no device reports geometryShader: every group will be skipped\n");
      pick = 0;
   }
   g.pd = pds[pick];
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(g.pd, &props);
   snprintf(g.dev_name, sizeof(g.dev_name), "%s", props.deviceName);
   printf("  using device[%u] %s\n", pick, g.dev_name);
   vkGetPhysicalDeviceFeatures(g.pd, &g.feat);
   /* 缺能力时 gs-points 的着色器模块与管线不建；层数不足时 gs-layer 的帧缓冲按 1 层建。
      两组都不发绘制，跳过时校验层不报错 */
   const int have_points =
      g.feat.shaderTessellationAndGeometryPointSize && props.limits.pointSizeRange[1] >= 8.0f;
   /* 光栅化组按限制逐档判，限制值同时留在 g 里：跳过原因要写出实际取值 */
   g.max_viewports = props.limits.maxViewports;
   g.max_fb_layers = props.limits.maxFramebufferLayers;
   g.fb_color_samples = props.limits.framebufferColorSampleCounts;
   const int have_layers = g.max_fb_layers >= LAYERS;

   /* ---- 扩展与特性：带计数的间接绘制、变换反馈、provoking vertex、UINT8 索引、管线统计、采样位置 ---- */
   VkPhysicalDeviceTransformFeedbackFeaturesEXT xfb_feat;
   VkPhysicalDeviceTransformFeedbackPropertiesEXT xfb_props;
   VkPhysicalDeviceProvokingVertexFeaturesEXT pv_feat;
   VkPhysicalDeviceIndexTypeUint8FeaturesEXT u8_feat;
   VkPhysicalDeviceSampleLocationsPropertiesEXT sl_props;
   VkPhysicalDeviceVulkan12Features v12_feat;
   VkPhysicalDeviceMeshShaderFeaturesEXT mesh_feat;
   VkPhysicalDeviceMeshShaderPropertiesEXT mesh_props;
   memset(&xfb_feat, 0, sizeof(xfb_feat));
   memset(&xfb_props, 0, sizeof(xfb_props));
   memset(&pv_feat, 0, sizeof(pv_feat));
   memset(&u8_feat, 0, sizeof(u8_feat));
   memset(&sl_props, 0, sizeof(sl_props));
   memset(&v12_feat, 0, sizeof(v12_feat));
   memset(&mesh_feat, 0, sizeof(mesh_feat));
   memset(&mesh_props, 0, sizeof(mesh_props));
   xfb_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT;
   xfb_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT;
   pv_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT;
   u8_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT;
   sl_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT;
   v12_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   /* 网格着色的特性与属性：扩展不在时这两个结构照查一次，取值全 0，后面按扩展与特性两项判 */
   mesh_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
   mesh_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT;
   /* multiview 是 Vulkan 1.1 的核心特性，单独一个结构，可以与 VkPhysicalDeviceVulkan12Features 同链。
    * shaderDrawParameters 也在 1.1 的特性结构里：-mesh2 的 ind 组三项读 gl_DrawID */
   VkPhysicalDeviceMultiviewFeatures mv_feat;
   VkPhysicalDeviceVulkan11Features v11_feat;
   memset(&mv_feat, 0, sizeof(mv_feat));
   memset(&v11_feat, 0, sizeof(v11_feat));
   mv_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
   v11_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
   xfb_feat.pNext = &pv_feat;
   pv_feat.pNext = &u8_feat;
   u8_feat.pNext = &v12_feat;
   v12_feat.pNext = &mv_feat;
   mv_feat.pNext = &v11_feat;
   mesh_feat.pNext = &xfb_feat;
   {
      /* 特性与属性分两次查：属性结构不是特性结构，不能放进 vkGetPhysicalDeviceFeatures2 的链 */
      VkPhysicalDeviceFeatures2 f2;
      memset(&f2, 0, sizeof(f2));
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &mesh_feat;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      VkPhysicalDeviceProperties2 p2;
      memset(&p2, 0, sizeof(p2));
      p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      p2.pNext = &mesh_props;
      mesh_props.pNext = &xfb_props;
      xfb_props.pNext = &sl_props;
      vkGetPhysicalDeviceProperties2(g.pd, &p2);
   }
   int ext_xfb = 0, ext_provoke = 0, ext_u8 = 0, ext_sample_locations = 0, ext_svi = 0, ext_drv = 0;
   int ext_maint5 = 0, ext_dynrender = 0, ext_mesh = 0, ext_line_rast = 0, ext_cond = 0;
   {
      uint32_t next = 0;
      if (vkEnumerateDeviceExtensionProperties(g.pd, NULL, &next, NULL) == VK_SUCCESS && next > 0) {
         VkExtensionProperties *ep = (VkExtensionProperties *)calloc(next, sizeof(*ep));
         if (ep != NULL && vkEnumerateDeviceExtensionProperties(g.pd, NULL, &next, ep) >= 0)
            for (uint32_t i = 0; i < next; i++) {
               if (strcmp(ep[i].extensionName, VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME) == 0)
                  g.have_indirect_count = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME) == 0)
                  ext_xfb = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME) == 0)
                  ext_provoke = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME) == 0)
                  ext_u8 = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME) == 0)
                  ext_sample_locations = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME) == 0)
                  ext_svi = 1;
               if (strcmp(ep[i].extensionName, VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME) == 0)
                  ext_drv = 1;
               if (strcmp(ep[i].extensionName, VK_KHR_MAINTENANCE_5_EXTENSION_NAME) == 0)
                  ext_maint5 = 1;
               if (strcmp(ep[i].extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) == 0)
                  ext_dynrender = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_MESH_SHADER_EXTENSION_NAME) == 0)
                  ext_mesh = 1;
               if (strcmp(ep[i].extensionName, VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME) == 0)
                  ext_cond = 1;
               if (strcmp(ep[i].extensionName, VK_KHR_LINE_RASTERIZATION_EXTENSION_NAME) == 0 ||
                   strcmp(ep[i].extensionName, VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME) == 0)
                  ext_line_rast = 1;
            }
         free(ep);
      }
   }
   /* 网格着色：扩展与特性两项都要有才运行 -mesh 组，-mesh2 另要 taskShader；属性照查一次留着，各项按它的
    * 上限判 */
   g.ext_mesh = ext_mesh;
   g.have_mesh = ext_mesh && mesh_feat.meshShader == VK_TRUE;
   g.task_feat = mesh_feat.taskShader == VK_TRUE;
   g.mesh_queries = mesh_feat.meshShaderQueries == VK_TRUE;
   g.multiview_mesh = mesh_feat.multiviewMeshShader == VK_TRUE;
   g.multi_draw_indirect = g.feat.multiDrawIndirect != 0;
   g.mesh_props = mesh_props;
   /* 条件渲染：特性结构属于扩展，确认扩展存在之后单独查一次；缺扩展时保持 0，cond 项据此 SKIP */
   if (ext_cond) {
      VkPhysicalDeviceConditionalRenderingFeaturesEXT cond_feat;
      VkPhysicalDeviceFeatures2 f2;
      memset(&cond_feat, 0, sizeof(cond_feat));
      memset(&f2, 0, sizeof(f2));
      cond_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT;
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &cond_feat;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      g.have_cond_render = cond_feat.conditionalRendering == VK_TRUE;
   }
   /* 点列表的管线里顶点着色器不写 gl_PointSize，只在打开 maintenance5 时合法（点大小取 1.0）：xfb-vs-nopos 的
    * 顶点着色器只写流输出块，写了点大小就不再是要测的形状。本程序按 Vulkan 1.2 建实例，maintenance5 作扩展
    * 打开，它在 1.2 上依赖 VK_KHR_dynamic_rendering（只列扩展名，不打开动态渲染特性）。特性结构属于扩展，
    * 所以在确认扩展存在之后单独查一次 */
   if (ext_maint5 && ext_dynrender) {
      VkPhysicalDeviceMaintenance5FeaturesKHR m5;
      VkPhysicalDeviceFeatures2 f2;
      memset(&m5, 0, sizeof(m5));
      memset(&f2, 0, sizeof(f2));
      m5.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR;
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &m5;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      g.have_maint5 = m5.maintenance5 == VK_TRUE;
   }
   /* 驱动名与 driverID：越界的视口号只有 PanVK 有本项目的约定（见 run_vport_oor），先认出驱动。
    * driverID 在 VkPhysicalDeviceDriverProperties 里，Vulkan 1.2 起是核心，1.0/1.1 上要 VK_KHR_driver_properties；
    * 两者都没有时只按设备名认 */
   {
      VkDriverId driver_id = VK_DRIVER_ID_MAX_ENUM; /* 查不到驱动属性时保持"不是任何一个" */
      VkPhysicalDeviceDriverProperties drv;
      memset(&drv, 0, sizeof(drv));
      drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
      if (api12 || ext_drv) {
         VkPhysicalDeviceProperties2 p2d;
         memset(&p2d, 0, sizeof(p2d));
         p2d.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
         p2d.pNext = &drv;
         vkGetPhysicalDeviceProperties2(g.pd, &p2d);
         driver_id = drv.driverID;
         snprintf(g.drv_name, sizeof(g.drv_name), "%s", drv.driverName);
      }
      g.is_panvk = is_panvk_driver(g.dev_name, g.drv_name, driver_id);
      g.driver_id = driver_id;
   }
   /* 线光栅化特性：KHR 与 EXT 两个扩展的特性结构布局与 sType 取值相同（EXT 是 KHR 的别名），哪个在都按 KHR
    * 的结构查。结构属于扩展，所以在确认扩展存在之后单独查一次 */
   g.ext_line_rast = ext_line_rast;
   memset(&g.line_feat, 0, sizeof(g.line_feat));
   if (ext_line_rast) {
      VkPhysicalDeviceFeatures2 f2;
      memset(&f2, 0, sizeof(f2));
      g.line_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_KHR;
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &g.line_feat;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      g.line_feat.pNext = NULL;
   }
   /* 层号与视口号输出：Vulkan 1.2 里是核心特性；1.1 上用 VK_EXT_shader_viewport_index_layer，
    * 那个扩展没有特性结构，扩展在就表示支持 */
   g.vp_index_feat = api12 ? v12_feat.shaderOutputViewportIndex != 0 : ext_svi;
   g.layer_feat = api12 ? v12_feat.shaderOutputLayer != 0 : ext_svi;
   g.multiview_feat = mv_feat.multiview != 0;
   g.draw_parameters = v11_feat.shaderDrawParameters != 0;
   g.ext_sample_locations = ext_sample_locations;
   g.sl_props = sl_props;
   /* 光栅化组的各项：按能力与限制分别判，缺哪项就只跳过那一项 */
   const int have_layer_out = g.layer_feat && have_layers;
   /* 非多视图渲染里读视图号的那一项：几何段写层号（几何着色器自带的能力），片元段读 gl_ViewIndex */
   const int have_layer_vi = g.feat.geometryShader && g.multiview_feat && have_layers;
   const int have_clip8 = g.feat.shaderClipDistance && props.limits.maxClipDistances >= 8;
   const int have_cull8 = g.feat.shaderCullDistance && props.limits.maxCullDistances >= 8;
   const int have_fill = g.feat.fillModeNonSolid;
   /* 流输出：扩展、特性、查询三项都要有；各缓冲的大小与条数按限制取用 */
   g.have_xfb = ext_xfb && xfb_feat.transformFeedback && xfb_props.transformFeedbackQueries;
   g.max_xfb_streams = xfb_props.maxTransformFeedbackStreams;
   g.max_xfb_buffers = xfb_props.maxTransformFeedbackBuffers;
   g.max_xfb_stream_bytes = xfb_props.maxTransformFeedbackStreamDataSize;
   g.max_xfb_buffer_stride = xfb_props.maxTransformFeedbackBufferDataStride;
   g.have_provoke = ext_provoke && pv_feat.provokingVertexLast;
   g.have_index_u8 = ext_u8 && u8_feat.indexTypeUint8;
   g.have_stats = g.feat.pipelineStatisticsQuery;
   /* 有副作用的顶点着色器组：顶点段与几何段的存储写、原子都要这一项 */
   const int have_sidefx = g.feat.vertexPipelineStoresAndAtomics;
   printf("  capabilities: transformFeedback %s (%s), provokingVertexLast %s, indexTypeUint8 %s, "
          "pipelineStatisticsQuery %s\n",
          g.have_xfb ? "yes" : "no",
          !ext_xfb ? "extension missing" : xfb_feat.geometryStreams ? "geometryStreams yes" : "geometryStreams no",
          g.have_provoke ? "yes" : "no", g.have_index_u8 ? "yes" : "no", g.have_stats ? "yes" : "no");
   if (g.have_xfb)
      printf("  transform feedback limits: streams %u, buffers %u, stream data %u bytes, stride %u bytes, draw %s\n",
             g.max_xfb_streams, g.max_xfb_buffers, g.max_xfb_stream_bytes, g.max_xfb_buffer_stride,
             xfb_props.transformFeedbackDraw ? "yes" : "no");
   /* 限制值逐项打出来：光栅化组的各项按这些值跳过，跳过原因与这一行对得上才查得动 */
   printf("  raster capabilities: multiViewport %s (maxViewports %u), viewportIndex %s, outputLayer %s "
          "(maxFramebufferLayers %u), clipDistance %s (max %u), cullDistance %s (max %u), "
          "fillModeNonSolid %s, framebufferColorSampleCounts 0x%x, out-of-range viewport index %s\n",
          g.feat.multiViewport ? "yes" : "no", g.max_viewports, g.vp_index_feat ? "yes" : "no",
          g.layer_feat ? "yes" : "no", g.max_fb_layers, g.feat.shaderClipDistance ? "yes" : "no",
          props.limits.maxClipDistances, g.feat.shaderCullDistance ? "yes" : "no", props.limits.maxCullDistances,
          g.feat.fillModeNonSolid ? "yes" : "no", g.fb_color_samples,
          g.is_panvk ? "follows viewport 0 (PanVK)" : "implementation-defined");
   if (g.ext_sample_locations)
      printf("  sample locations: sampleLocationSampleCounts 0x%x, sampleLocationSubPixelBits %u, "
             "sampleLocationCoordinateRange [%g, %g], variableSampleLocations %s, "
             "maxSampleLocationGridSize %ux%u\n",
             g.sl_props.sampleLocationSampleCounts, g.sl_props.sampleLocationSubPixelBits,
             g.sl_props.sampleLocationCoordinateRange[0], g.sl_props.sampleLocationCoordinateRange[1],
             g.sl_props.variableSampleLocations ? "yes" : "no", g.sl_props.maxSampleLocationGridSize.width,
             g.sl_props.maxSampleLocationGridSize.height);
   else
      printf("  sample locations: VK_EXT_sample_locations is missing (no "
             "VkPhysicalDeviceSampleLocationsPropertiesEXT to query)\n");
   /* 有副作用组的两个能力逐项打出来：跳过原因与这一行对得上才查得动 */
   printf("  side effects: vertexPipelineStoresAndAtomics %s, geometryShader %s\n",
          g.feat.vertexPipelineStoresAndAtomics ? "yes" : "no", g.feat.geometryShader ? "yes" : "no");
   /* mesh 组的整组 SKIP 原因与这一行对得上才查得动 */
   printf("  mesh capabilities: VK_EXT_mesh_shader %s, meshShader %s, taskShader %s (maxMeshOutputVertices %u, "
          "maxMeshOutputPrimitives %u, maxMeshWorkGroupInvocations %u, maxTaskWorkGroupInvocations %u, "
          "maxTaskPayloadSize %u)\n",
          g.ext_mesh ? "present" : "missing", g.have_mesh ? "yes" : "no", g.task_feat ? "yes" : "no",
          g.mesh_props.maxMeshOutputVertices, g.mesh_props.maxMeshOutputPrimitives,
          g.mesh_props.maxMeshWorkGroupInvocations, g.mesh_props.maxTaskWorkGroupInvocations,
          g.mesh_props.maxTaskPayloadSize);
   /* -mesh2 后 9 项的能力：逐项判，跳过原因与这一行对得上才查得动 */
   printf("  mesh2 capabilities: multiDrawIndirect %s, meshShaderQueries %s, multiviewMeshShader %s, "
          "shaderDrawParameters %s, VK_EXT_conditional_rendering %s (conditionalRendering %s)\n",
          g.multi_draw_indirect ? "yes" : "no", g.mesh_queries ? "yes" : "no", g.multiview_mesh ? "yes" : "no",
          g.draw_parameters ? "yes" : "no", ext_cond ? "present" : "missing", g.have_cond_render ? "yes" : "no");

   /* ---- 队列族 ---- */
   uint32_t qfam = UINT32_MAX, qfam_count = 0;
   {
      uint32_t nq = 0;
      VkQueueFamilyProperties qf[16];
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
      if (nq > 16)
         nq = 16;
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
      for (uint32_t i = 0; i < nq && qfam == UINT32_MAX; i++)
         if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && qf[i].queueCount > 0) {
            qfam = i;
            qfam_count = qf[i].queueCount;
         }
   }
   if (qfam == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no queue family with GRAPHICS");

   /* ---- 两路并发细分：自建设备，在主设备之前运行并销毁 ---- */
   if (g.want_tess_mq) {
      const int mq = run_tess_mq(qfam, qfam_count, props.limits.maxTessellationGenerationLevel, g.mq_rounds);
      if (mq == EXIT_VK_ERROR || mq == EXIT_TIMEOUT) {
         /* GPU 可能仍在执行或设备已丢失：不销毁对象，直接结束 */
         finish(mq);
         fflush(stdout);
         TerminateProcess(GetCurrentProcess(), (UINT)mq);
      }
      if (mq_only) {
         g_step = "destroy all objects";
         cleanup();
         return finish(mq);
      }
   }

   /* ---- 设备：按设备报的能力开特性与扩展 ---- */
   g_step = "vkCreateDevice";
   {
      const float prio = 1.0f;
      VkDeviceQueueCreateInfo qci;
      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = qfam;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      VkPhysicalDeviceFeatures want;
      memset(&want, 0, sizeof(want));
      want.geometryShader = g.feat.geometryShader;
      want.shaderTessellationAndGeometryPointSize = g.feat.shaderTessellationAndGeometryPointSize;
      want.pipelineStatisticsQuery = g.feat.pipelineStatisticsQuery;
      /* 细分组要 tessellationShader：设备不支持时整组 skip，这里不开 */
      want.tessellationShader = g.feat.tessellationShader;
      /* 光栅化组要的特性：设备支持才开，不支持时对应的项 skip。层号与视口号输出不在这里，
       * 它们要么是 Vulkan 1.2 的核心特性、要么随扩展给出，单独挂链 */
      want.multiViewport = g.feat.multiViewport;
      want.shaderClipDistance = g.feat.shaderClipDistance;
      want.shaderCullDistance = g.feat.shaderCullDistance;
      want.fillModeNonSolid = g.feat.fillModeNonSolid;
      want.depthClamp = g.feat.depthClamp;
      /* 有副作用组要顶点段与几何段的存储写与原子：没这项时整组 skip，这里不开 */
      want.vertexPipelineStoresAndAtomics = g.feat.vertexPipelineStoresAndAtomics;
      /* -mesh2 的 ind-multi、ind-zero 与 ind-count 一次发多条间接记录：设备支持才有意义，不支持时那几项
       * SKIP（SKIP 行写这个字段） */
      want.multiDrawIndirect = g.feat.multiDrawIndirect;
      VkPhysicalDeviceTransformFeedbackFeaturesEXT wxfb;
      VkPhysicalDeviceProvokingVertexFeaturesEXT wpv;
      VkPhysicalDeviceIndexTypeUint8FeaturesEXT wu8;
      VkPhysicalDeviceMeshShaderFeaturesEXT wmesh;
      memset(&wxfb, 0, sizeof(wxfb));
      memset(&wpv, 0, sizeof(wpv));
      memset(&wu8, 0, sizeof(wu8));
      memset(&wmesh, 0, sizeof(wmesh));
      void *chain = NULL;
      if (g.have_xfb) {
         wxfb.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT;
         wxfb.transformFeedback = VK_TRUE;
         wxfb.geometryStreams = xfb_feat.geometryStreams;
         wxfb.pNext = chain;
         chain = &wxfb;
      }
      if (g.have_provoke) {
         wpv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT;
         wpv.provokingVertexLast = VK_TRUE;
         wpv.pNext = chain;
         chain = &wpv;
      }
      if (g.have_index_u8) {
         wu8.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT;
         wu8.indexTypeUint8 = VK_TRUE;
         wu8.pNext = chain;
         chain = &wu8;
      }
      /* 网格着色：设备报 meshShader 时才打开；任务段另要设备报 taskShader，否则 -mesh2 组整组 skip。
       * meshShaderQueries 与 multiviewMeshShader 只给 -mesh2 的查询项与多视图项用，缺时那两项 SKIP */
      if (g.have_mesh) {
         wmesh.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
         wmesh.meshShader = VK_TRUE;
         wmesh.taskShader = g.task_feat ? VK_TRUE : VK_FALSE;
         wmesh.meshShaderQueries = g.mesh_queries ? VK_TRUE : VK_FALSE;
         wmesh.multiviewMeshShader = g.multiview_mesh ? VK_TRUE : VK_FALSE;
         wmesh.pNext = chain;
         chain = &wmesh;
      }
      /* -mesh2 的 ind-multi、ind-zero 与 ind-count 在网格段里读 gl_DrawID：要 Vulkan 1.1 的
       * shaderDrawParameters；multiview 也在这个 1.1 结构里（1.1 起两种写法不能同链，见
       * VUID-VkDeviceCreateInfo-pNext-02829），多视图那一项与片元段读 gl_ViewIndex 都用它 */
      VkPhysicalDeviceVulkan11Features wv11;
      memset(&wv11, 0, sizeof(wv11));
      if (g.draw_parameters || g.multiview_feat) {
         wv11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
         wv11.shaderDrawParameters = g.draw_parameters ? VK_TRUE : VK_FALSE;
         wv11.multiview = g.multiview_feat ? VK_TRUE : VK_FALSE;
         wv11.pNext = chain;
         chain = &wv11;
      }
      /* 层号与视口号输出：1.2 上走核心特性，1.1 上走 VK_EXT_shader_viewport_index_layer。
       * 只要用 1.2 就挂这个结构，并把 drawIndirectCount 一起写：程序总是开 VK_KHR_draw_indirect_count，
       * 1.2 上它提升成核心特性，链上有 VkPhysicalDeviceVulkan12Features 而这一位为 0 时校验层报
       * VUID-VkDeviceCreateInfo-ppEnabledExtensionNames-02831 */
      VkPhysicalDeviceVulkan12Features wv12;
      memset(&wv12, 0, sizeof(wv12));
      if (api12) {
         wv12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
         wv12.shaderOutputViewportIndex = v12_feat.shaderOutputViewportIndex;
         wv12.shaderOutputLayer = v12_feat.shaderOutputLayer;
         wv12.drawIndirectCount = v12_feat.drawIndirectCount;
         wv12.pNext = chain;
         chain = &wv12;
      }
      /* 片元段读 gl_ViewIndex 与多视图渲染通道都要 multiview 特性：它随上面的 VkPhysicalDeviceVulkan11Features
       * 一起打开（1.1 起 VkPhysicalDeviceMultiviewFeatures 不能与那个结构同链） */
      VkPhysicalDeviceMaintenance5FeaturesKHR wm5;
      memset(&wm5, 0, sizeof(wm5));
      if (g.have_maint5) {
         wm5.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR;
         wm5.maintenance5 = VK_TRUE;
         wm5.pNext = chain;
         chain = &wm5;
      }
      /* -mesh2 的 cond 项在条件渲染下绘制：扩展在、特性可用时才开，否则该项 SKIP */
      VkPhysicalDeviceConditionalRenderingFeaturesEXT wcond;
      memset(&wcond, 0, sizeof(wcond));
      if (g.have_cond_render) {
         wcond.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT;
         wcond.conditionalRendering = VK_TRUE;
         wcond.pNext = chain;
         chain = &wcond;
      }
      VkPhysicalDeviceFeatures2 wf2;
      memset(&wf2, 0, sizeof(wf2));
      wf2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      wf2.features = want;
      wf2.pNext = chain;
      const char *exts[12];
      uint32_t next = 0;
      if (g.have_indirect_count)
         exts[next++] = VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME;
      if (g.have_xfb)
         exts[next++] = VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME;
      if (g.have_provoke)
         exts[next++] = VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME;
      if (g.have_index_u8)
         exts[next++] = VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME;
      if (g.ext_sample_locations)
         exts[next++] = VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME;
      if (!api12 && ext_svi && (g.vp_index_feat || g.layer_feat))
         exts[next++] = VK_EXT_SHADER_VIEWPORT_INDEX_LAYER_EXTENSION_NAME;
      if (g.have_maint5) {
         exts[next++] = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
         exts[next++] = VK_KHR_MAINTENANCE_5_EXTENSION_NAME;
      }
      if (g.have_mesh)
         exts[next++] = VK_EXT_MESH_SHADER_EXTENSION_NAME;
      if (g.have_cond_render)
         exts[next++] = VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME;
      VkDeviceCreateInfo dci;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.pNext = &wf2;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      dci.enabledExtensionCount = next;
      dci.ppEnabledExtensionNames = next != 0 ? exts : NULL;
      VK_TRY(vkCreateDevice(g.pd, &dci, NULL, &g.dev));
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                            \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing device entry point " #name);
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   vkGetDeviceQueue(g.dev, qfam, 0, &g.queue);
   if (g.queue == VK_NULL_HANDLE)
      fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL");
   if (g.have_indirect_count) {
      vkCmdDrawIndexedIndirectCountKHR =
         (PFN_vkCmdDrawIndexedIndirectCountKHR)vkGetDeviceProcAddr(g.dev, "vkCmdDrawIndexedIndirectCountKHR");
      if (vkCmdDrawIndexedIndirectCountKHR == NULL)
         g.have_indirect_count = 0;
   }
   if (g.have_xfb) {
      vkCmdBindTransformFeedbackBuffersEXT =
         (PFN_vkCmdBindTransformFeedbackBuffersEXT)vkGetDeviceProcAddr(g.dev, "vkCmdBindTransformFeedbackBuffersEXT");
      vkCmdBeginTransformFeedbackEXT =
         (PFN_vkCmdBeginTransformFeedbackEXT)vkGetDeviceProcAddr(g.dev, "vkCmdBeginTransformFeedbackEXT");
      vkCmdEndTransformFeedbackEXT =
         (PFN_vkCmdEndTransformFeedbackEXT)vkGetDeviceProcAddr(g.dev, "vkCmdEndTransformFeedbackEXT");
      vkCmdBeginQueryIndexedEXT =
         (PFN_vkCmdBeginQueryIndexedEXT)vkGetDeviceProcAddr(g.dev, "vkCmdBeginQueryIndexedEXT");
      vkCmdEndQueryIndexedEXT =
         (PFN_vkCmdEndQueryIndexedEXT)vkGetDeviceProcAddr(g.dev, "vkCmdEndQueryIndexedEXT");
      vkCmdDrawIndirectByteCountEXT =
         (PFN_vkCmdDrawIndirectByteCountEXT)vkGetDeviceProcAddr(g.dev, "vkCmdDrawIndirectByteCountEXT");
      if (vkCmdBindTransformFeedbackBuffersEXT == NULL || vkCmdBeginTransformFeedbackEXT == NULL ||
          vkCmdEndTransformFeedbackEXT == NULL || vkCmdBeginQueryIndexedEXT == NULL ||
          vkCmdEndQueryIndexedEXT == NULL || vkCmdDrawIndirectByteCountEXT == NULL) {
         printf("  VK_EXT_transform_feedback entry points are incomplete: the xfb group will be skipped\n");
         g.have_xfb = 0;
      }
   }
   if (g.have_mesh) {
      vkCmdDrawMeshTasksEXT = (PFN_vkCmdDrawMeshTasksEXT)vkGetDeviceProcAddr(g.dev, "vkCmdDrawMeshTasksEXT");
      vkCmdDrawMeshTasksIndirectEXT =
         (PFN_vkCmdDrawMeshTasksIndirectEXT)vkGetDeviceProcAddr(g.dev, "vkCmdDrawMeshTasksIndirectEXT");
      vkCmdDrawMeshTasksIndirectCountEXT =
         (PFN_vkCmdDrawMeshTasksIndirectCountEXT)vkGetDeviceProcAddr(g.dev, "vkCmdDrawMeshTasksIndirectCountEXT");
      if (vkCmdDrawMeshTasksEXT == NULL) {
         printf("  VK_EXT_mesh_shader has no vkCmdDrawMeshTasksEXT entry point: the mesh group will be skipped\n");
         g.have_mesh = 0;
      }
   }

   if (g.have_cond_render) {
      vkCmdBeginConditionalRenderingEXT = (PFN_vkCmdBeginConditionalRenderingEXT)vkGetDeviceProcAddr(
         g.dev, "vkCmdBeginConditionalRenderingEXT");
      vkCmdEndConditionalRenderingEXT =
         (PFN_vkCmdEndConditionalRenderingEXT)vkGetDeviceProcAddr(g.dev, "vkCmdEndConditionalRenderingEXT");
      if (vkCmdBeginConditionalRenderingEXT == NULL || vkCmdEndConditionalRenderingEXT == NULL) {
         printf("  VK_EXT_conditional_rendering entry points are missing: the cond item will be skipped\n");
         g.have_cond_render = 0;
      }
   }

   /* ---- 关键格式 ---- */
   g_step = "check formats";
   {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_R8G8B8A8_UNORM, &fp);
      const VkFormatFeatureFlags need =
         VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
      if ((fp.optimalTilingFeatures & need) != need)
         fail_other(EXIT_NO_DEVICE, "R8G8B8A8_UNORM lacks COLOR_ATTACHMENT|TRANSFER_SRC");
   }

   /* ---- 缓冲、图像、渲染通道、管线 ---- */
   g_step = "create resources";
   make_buffer(BUF_READBACK, (VkDeviceSize)LAYERS * CANVAS * CANVAS * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   make_buffer(BUF_VERTEX, (VkDeviceSize)MAX_VTX * 5u * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
   make_buffer(BUF_IDX8, 64u * sizeof(uint8_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   make_buffer(BUF_IDX16, 64u * sizeof(uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   make_buffer(BUF_IDX32, 64u * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
   make_buffer(BUF_INDIRECT, 256u, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   make_buffer(BUF_COUNT, 16u, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
   make_buffer(BUF_QUERY, 1024u, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   /* 有副作用组的两个存储缓冲：槽数组与原子计数。缺能力时不建，句柄为空，cleanup 会跳过 */
   if (have_sidefx) {
      make_buffer(BUF_SFX_STORE, (VkDeviceSize)SIDEFX_STORE_LEN * sizeof(uint32_t),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
      make_buffer(BUF_SFX_CNT, 16u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   }
   /* 流输出缓冲与计数缓冲只在有变换反馈时建；缺能力时句柄是空的，cleanup 会跳过 */
   if (g.have_xfb) {
      for (int i = BUF_XFB0; i <= BUF_XFB3; i++)
         make_buffer(i, XFB_BYTES, VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT);
      make_buffer(BUF_XFBC, 256u, VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT);
      make_buffer(BUF_BIG_VTX, (VkDeviceSize)XFB_BIG_VERTS * 5u * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
       make_buffer(BUF_BIG_XFB, (VkDeviceSize)XFB_BIG_VERTS * 32u, VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT);
      make_buffer(BUF_XFB_STRIDE, (VkDeviceSize)XFB_STRIDE_BYTES,
                   VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT);
   }
   make_image(IMG_SINGLE, 1, 0);
   make_image(IMG_LAYERED, LAYERS, 1);
   /* 多重采样的两张图、渲染通道与帧缓冲按采样数现建：采样位置项的每一档都不同，见 ms_resources_create */

   {
      VkAttachmentDescription att;
      memset(&att, 0, sizeof(att));
      att.format = VK_FORMAT_R8G8B8A8_UNORM;
      att.samples = VK_SAMPLE_COUNT_1_BIT;
      att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
      att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      VkAttachmentReference ref;
      memset(&ref, 0, sizeof(ref));
      ref.attachment = 0;
      ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      VkSubpassDescription sp;
      memset(&sp, 0, sizeof(sp));
      sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
      sp.colorAttachmentCount = 1;
      sp.pColorAttachments = &ref;
      VkSubpassDependency dep[2];
      memset(&dep, 0, sizeof(dep));
      dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
      dep[0].dstSubpass = 0;
      dep[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      /* 流输出的续写组在渲染通道里加一次计数缓冲的写→读屏障；子通道自依赖让这条屏障合法。
       * 没有变换反馈时不建这条依赖：特性没开时用 TRANSFORM_FEEDBACK 阶段会被校验层拦下 */
      dep[1].srcSubpass = 0;
      dep[1].dstSubpass = 0;
      dep[1].srcStageMask = VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT;
      dep[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT;
      dep[1].srcAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT;
      dep[1].dstAccessMask = VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_READ_BIT_EXT;
      VkRenderPassCreateInfo rpci;
      memset(&rpci, 0, sizeof(rpci));
      rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
      rpci.attachmentCount = 1;
      rpci.pAttachments = &att;
      rpci.subpassCount = 1;
      rpci.pSubpasses = &sp;
      rpci.dependencyCount = g.have_xfb ? 2 : 1;
      rpci.pDependencies = dep;
      VK_TRY(vkCreateRenderPass(g.dev, &rpci, NULL, &g.rp));

      for (int i = 0; i < NFB; i++) {
         /* 多重采样的帧缓冲随采样数现建，见 ms_resources_create */
         if (i == FB_MS)
            continue;
         VkImageView atts[1];
         VkFramebufferCreateInfo fci;
         memset(&fci, 0, sizeof(fci));
         fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
         fci.renderPass = g.rp;
         fci.attachmentCount = 1;
         atts[0] = g.view[i];
         fci.pAttachments = atts;
         fci.width = CANVAS;
         fci.height = CANVAS;
         /* 分层渲染要帧缓冲层数与视图层数相同；层数上限不足时按 1 建，该组 skip */
         fci.layers = i == FB_LAYERED && have_layers ? LAYERS : 1u;
         VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &g.fb[i]));
      }
   }

   {
      static const struct {
         const uint32_t *code;
         uint32_t words;
      } codes[NSH] = {
         {geom_vs_spv, GEOM_VS_SPV_WORDS},         {geom_fs_spv, GEOM_FS_SPV_WORDS},
         {gs_tri3_spv, GS_TRI3_SPV_WORDS},         {gs_quad4_spv, GS_QUAD4_SPV_WORDS},
         {gs_line2_spv, GS_LINE2_SPV_WORDS},       {gs_dynamic_spv, GS_DYNAMIC_SPV_WORDS},
         {gs_points_spv, GS_POINTS_SPV_WORDS},     {gs_layer_spv, GS_LAYER_SPV_WORDS},
         {gs_adj_line_spv, GS_ADJ_LINE_SPV_WORDS}, {gs_adj_tri_spv, GS_ADJ_TRI_SPV_WORDS},
         {xfb_vs_spv, XFB_VS_SPV_WORDS},           {xfb_vs2_spv, XFB_VS2_SPV_WORDS},
         {xfb_gs_spv, XFB_GS_SPV_WORDS},           {xfb_gs4_spv, XFB_GS4_SPV_WORDS},
         {stats_cs_spv, STATS_CS_SPV_WORDS},       {provoke_spv, PROVOKE_SPV_WORDS},
         {provoke_fs_spv, PROVOKE_FS_SPV_WORDS},   {rast_vp_vs_spv, RAST_VP_VS_SPV_WORDS},
         {rast_vp_gs_spv, RAST_VP_GS_SPV_WORDS},   {rast_vp_oor_spv, RAST_VP_OOR_SPV_WORDS},
         {rast_layer_spv, RAST_LAYER_SPV_WORDS},   {rast_clip_spv, RAST_CLIP_SPV_WORDS},
         {rast_cull_spv, RAST_CULL_SPV_WORDS},     {rast_fill_spv, RAST_FILL_SPV_WORDS},
         {sidefx_vs_spv, SIDEFX_VS_SPV_WORDS},     {sidefx_gs_spv, SIDEFX_GS_SPV_WORDS},
         {inst_vs_spv, INST_VS_SPV_WORDS},         {gs_inst_pt_spv, GS_INST_PT_SPV_WORDS},
         {inst_diag_vs_spv, INST_DIAG_VS_SPV_WORDS}, {inst_diag_gs_spv, INST_DIAG_GS_SPV_WORDS},
         {tess_vs_spv, TESS_VS_SPV_WORDS},         {tess_tesc_spv, TESS_TESC_SPV_WORDS},
         {tess_tesc4_spv, TESS_TESC4_SPV_WORDS},   {tess_tesc1_spv, TESS_TESC1_SPV_WORDS},
         {tess_tesc32_spv, TESS_TESC32_SPV_WORDS}, {tess_tesc_patch_spv, TESS_TESC_PATCH_SPV_WORDS},
         {tess_tri_spv, TESS_TRI_SPV_WORDS},
         {tess_quad_spv, TESS_QUAD_SPV_WORDS},     {tess_quad_even_spv, TESS_QUAD_EVEN_SPV_WORDS},
         {tess_quad_odd_spv, TESS_QUAD_ODD_SPV_WORDS}, {tess_quad_cw_spv, TESS_QUAD_CW_SPV_WORDS},
         {tess_iso_spv, TESS_ISO_SPV_WORDS},
         {tess_iso_xfb_spv, TESS_ISO_XFB_SPV_WORDS},
         {tess_patch_spv, TESS_PATCH_SPV_WORDS},   {tess_fixed_spv, TESS_FIXED_SPV_WORDS},
         {tess_big_vs_spv, TESS_BIG_VS_SPV_WORDS}, {tess_big_tesc_spv, TESS_BIG_TESC_SPV_WORDS},
         {tess_gs_spv, TESS_GS_SPV_WORDS},
         {tess_gs_lines_spv, TESS_GS_LINES_SPV_WORDS},
         {tess_primid_spv, TESS_PRIMID_SPV_WORDS},
         {tess_primid_fs_spv, TESS_PRIMID_FS_SPV_WORDS},
         {tess_primid_gs_spv, TESS_PRIMID_GS_SPV_WORDS},
         {rast_vp_tes_spv, RAST_VP_TES_SPV_WORDS},
         {rast_layer_vi_spv, RAST_LAYER_VI_SPV_WORDS},
         {rast_vi_fs_spv, RAST_VI_FS_SPV_WORDS},
         {xfb_vs_nopos_spv, XFB_VS_NOPOS_SPV_WORDS},
         {tess_quad_clip_spv, TESS_QUAD_CLIP_SPV_WORDS},
         {gs_polymode_spv, GS_POLYMODE_SPV_WORDS},
         {gs_polymode_inv_spv, GS_POLYMODE_INV_SPV_WORDS},
         {gs_polymode_ofs_spv, GS_POLYMODE_OFS_SPV_WORDS},
         {gs_polymode_xfb_spv, GS_POLYMODE_XFB_SPV_WORDS},
         {xfb_vs_polymode_spv, XFB_VS_POLYMODE_SPV_WORDS},
         {xfb_vs_stride_spv, XFB_VS_STRIDE_SPV_WORDS},
         {rast_vp_depth_spv, RAST_VP_DEPTH_SPV_WORDS},
      };
      for (int i = 0; i < NSH; i++) {
         /* 缺能力时对应的模块不建：创建用不到的模块也会被校验层按特性拦下 */
         if (i == SH_POINTS && !have_points)
            continue;
         if (((i >= SH_TRI3 && i <= SH_ADJT) || i == SH_INST_PT) && !g.feat.geometryShader)
            continue;
         if ((i == SH_XFBVS || i == SH_XFBVS2 || i == SH_XFBVS_NOPOS || i == SH_XFBVS_POLYMODE ||
              i == SH_XFBVS_STRIDE) && !g.have_xfb)
            continue;
         if ((i == SH_XFBGS || i == SH_XFBGS4 || i == SH_GS_POLYMODE_XFB) &&
             (!g.have_xfb || !g.feat.geometryShader))
            continue;
         if ((i == SH_PROVOKE_VS || i == SH_PROVOKE_FS) && !g.have_provoke)
            continue;
         /* 写视口号的四个模块要 shaderOutputViewportIndex；写视口号的几何段还要 geometryShader */
         if ((i == SH_RAST_VP_VS || i == SH_RAST_VP_OOR || i == SH_RAST_VP_DEPTH) && !g.vp_index_feat)
            continue;
         if (i == SH_RAST_VP_GS && !(g.vp_index_feat && g.feat.geometryShader))
            continue;
         if ((i == SH_RAST_LAYER) && !have_layer_out)
            continue;
         if ((i == SH_RAST_CLIP) && !have_clip8)
            continue;
         if ((i == SH_RAST_CULL) && !have_cull8)
            continue;
         if ((i == SH_RAST_FILL) && !have_fill)
            continue;
         /* 有副作用组：顶点段的模块要 vertexPipelineStoresAndAtomics，几何段的还要 geometryShader */
         if (i == SH_SIDEFX_VS && !have_sidefx)
            continue;
         if (i == SH_SIDEFX_GS && !(have_sidefx && g.feat.geometryShader))
            continue;
         /* 逐实例属性的诊断项：几何段写存储缓冲，同样要这两项 */
         if ((i == SH_INST_DIAG_VS || i == SH_INST_DIAG_GS) && !(have_sidefx && g.feat.geometryShader))
            continue;
         /* 细分组：从 SH_TESS_VS 到 SH_TESS_PRIMID_GS 这 22 个模块都要 tessellationShader，
          * 三个几何段模块还要 geometryShader。这一段在枚举里是连着的，新增模块要放进这一段 */
         if (i >= SH_TESS_VS && i <= SH_TESS_PRIMID_GS && !g.feat.tessellationShader)
            continue;
         if ((i == SH_TESS_GS || i == SH_TESS_GS_LINES || i == SH_TESS_PRIMID_GS) && !g.feat.geometryShader)
            continue;
         /* 写裁剪距离的域段：要 tessellationShader 与 shaderClipDistance */
         if (i == SH_TESS_QUAD_CLIP && !(g.feat.tessellationShader && g.feat.shaderClipDistance))
            continue;
         /* 写视口号的域段：要 tessellationShader 与 shaderOutputViewportIndex */
         if (i == SH_RAST_VP_TES && !(g.feat.tessellationShader && g.vp_index_feat))
            continue;
         /* 读视图号那一项的两个模块：几何段要 geometryShader，片元段要 multiview */
         if ((i == SH_RAST_LAYER_VI_GS || i == SH_RAST_VI_FS) && !have_layer_vi)
            continue;
         /* 多边形模式接几何段的两项：要 geometryShader；没有 fillModeNonSolid 时两项都跳过，模块也不建 */
         if ((i == SH_GS_POLYMODE || i == SH_GS_POLYMODE_INV || i == SH_GS_POLYMODE_OFS) &&
             !(g.feat.geometryShader && have_fill))
            continue;
         VkShaderModuleCreateInfo smci;
         memset(&smci, 0, sizeof(smci));
         smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
         smci.codeSize = (size_t)codes[i].words * 4u;
         smci.pCode = codes[i].code;
         VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &g.sh[i]));
      }
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.pl));

      /* 细分组：推常量装四个外层与两个内层级别。控制段写 gl_TessLevel*，域段也能读，
       * 所以两个阶段的可见性都写上 */
      if (g.feat.tessellationShader) {
         VkPushConstantRange pr;
         memset(&pr, 0, sizeof(pr));
         pr.stageFlags = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
         pr.offset = 0;
         pr.size = TESS_PC_BYTES;
         VkPipelineLayoutCreateInfo plci_tess;
         memset(&plci_tess, 0, sizeof(plci_tess));
         plci_tess.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
         plci_tess.pushConstantRangeCount = 1;
         plci_tess.pPushConstantRanges = &pr;
         VK_TRY(vkCreatePipelineLayout(g.dev, &plci_tess, NULL, &g.pl_tess));
      }

      /* 有副作用的顶点着色器组：两个存储缓冲的描述符集、描述符池与带它的管线布局。
         缺能力时都不建，那几项不发绘制，校验层也不会因特性没开拦下 */
      if (have_sidefx) {
         VkDescriptorSetLayoutBinding b[2];
         memset(b, 0, sizeof(b));
         for (int i = 0; i < 2; i++) {
            b[i].binding = (uint32_t)i;
            b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i].descriptorCount = 1;
            b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT;
         }
         VkDescriptorSetLayoutCreateInfo dlci;
         memset(&dlci, 0, sizeof(dlci));
         dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
         dlci.bindingCount = 2;
         dlci.pBindings = b;
         VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &g.dsl_sfx));

         VkDescriptorPoolSize ps;
         memset(&ps, 0, sizeof(ps));
         ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
         ps.descriptorCount = 2;
         VkDescriptorPoolCreateInfo dpci;
         memset(&dpci, 0, sizeof(dpci));
         dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
         dpci.maxSets = 1;
         dpci.poolSizeCount = 1;
         dpci.pPoolSizes = &ps;
         VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool_sfx));

         VkDescriptorSetAllocateInfo dsai;
         memset(&dsai, 0, sizeof(dsai));
         dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
         dsai.descriptorPool = g.dpool_sfx;
         dsai.descriptorSetCount = 1;
         dsai.pSetLayouts = &g.dsl_sfx;
         VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.dset_sfx));

         /* 两个缓冲在整轮运行里不变，描述符只写一次 */
         VkDescriptorBufferInfo bi[2];
         memset(bi, 0, sizeof(bi));
         bi[0].buffer = g.buf[BUF_SFX_STORE];
         bi[0].range = VK_WHOLE_SIZE;
         bi[1].buffer = g.buf[BUF_SFX_CNT];
         bi[1].range = VK_WHOLE_SIZE;
         VkWriteDescriptorSet w[2];
         memset(w, 0, sizeof(w));
         for (int i = 0; i < 2; i++) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = g.dset_sfx;
            w[i].dstBinding = (uint32_t)i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
         }
         vkUpdateDescriptorSets(g.dev, 2, w, 0, NULL);

         VkPipelineLayoutCreateInfo plci_sfx;
         memset(&plci_sfx, 0, sizeof(plci_sfx));
         plci_sfx.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
         plci_sfx.setLayoutCount = 1;
         plci_sfx.pSetLayouts = &g.dsl_sfx;
         VK_TRY(vkCreatePipelineLayout(g.dev, &plci_sfx, NULL, &g.pl_sfx));
      }
   }
   if (g.feat.geometryShader) {
      make_pipeline(P_TRI3, SH_TRI3, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      make_pipeline(P_QUAD, SH_QUAD, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      make_pipeline(P_LINE, SH_LINE, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      make_pipeline(P_DYN, SH_DYN, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      if (have_points)
         make_pipeline(P_POINTS, SH_POINTS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      make_pipeline(P_LAYER, SH_LAYER, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      make_pipeline(P_ADJL, SH_ADJL, VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY, 0);
      make_pipeline(P_ADJLS, SH_ADJL, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY, 0);
      make_pipeline(P_ADJT, SH_ADJT, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY, 0);
      make_pipeline(P_ADJTS, SH_ADJT, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY, 0);
      make_pipeline(P_STRIP, SH_TRI3, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 1);
      make_pipeline_points(P_INST_ATTR, SH_INST_VS, 1);
      make_pipeline_points(P_INST_PTS, SH_VS, 0);
   }
   /* 统计组：不带几何段的管线 */
   make_pipeline_full(P_VSONLY, SH_VS, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 0, g.rp, 0);
   make_pipeline_full(P_VS_STRIP, SH_VS, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 1, 0, g.rp, 0);
   make_compute_pipeline();
   /* 流输出组：关掉光栅化，只做变换与流输出；绘制仍录在渲染通道里 */
   if (g.have_xfb) {
      make_pipeline_full(P_XFB_VS, SH_XFBVS, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 1, g.rp, 0);
      make_pipeline_full(P_XFB_VS2, SH_XFBVS2, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 1, g.rp, 0);
      make_pipeline_full(P_XFB_VS_STRIDE, SH_XFBVS_STRIDE, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 1,
                         g.rp, 0);
      /* 点列表、顶点段不写 gl_PointSize：没有 maintenance5 时这条管线不合法，不建 */
      if (g.have_maint5)
         make_pipeline_full(P_XFB_VS_NOPOS, SH_XFBVS_NOPOS, -1, SH_FS, VK_PRIMITIVE_TOPOLOGY_POINT_LIST, 0, 1, g.rp, 0);
      /* 有几何段时只有几何段能带 Xfb：顶点段用普通的 geom_vs（不带流输出） */
      if (g.feat.geometryShader && xfb_feat.geometryStreams) {
         make_pipeline_full(P_XFB_GS, SH_VS, SH_XFBGS, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 1, g.rp, 0);
         if (g.max_xfb_streams >= XFB_STREAMS && g.max_xfb_buffers >= XFB_STREAMS)
            make_pipeline_full(P_XFB_GS4, SH_VS, SH_XFBGS4, SH_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 1, g.rp,
                               0);
      }
   }
   if (g.have_provoke) {
      make_pipeline_full(P_PROVOKE_FIRST, SH_PROVOKE_VS, -1, SH_PROVOKE_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 0,
                         g.rp, 1);
      make_pipeline_full(P_PROVOKE_LAST, SH_PROVOKE_VS, -1, SH_PROVOKE_FS, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0, 0,
                         g.rp, 2);
   }

   /* 深度夹取项的深度附件与带深度附件的渲染通道：管线要在它上面建，所以排在管线之前 */
   if (depthclamp_ok())
      make_depth_target();

   /* 光栅化组：管线按能力分别建，缺能力的项不发绘制 */
   for (uint32_t k = 0; k < RAST_VP_COUNTS; k++) {
      const uint32_t n = rast_vp_counts[k];
      if (!vp_count_ok(n))
         continue;
      make_pipeline_raster(P_RAST_VP_VS + k, SH_RAST_VP_VS, -1, SH_FS, n, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                           VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
      if (g.feat.geometryShader)
         make_pipeline_raster(P_RAST_VP_GS + k, SH_VS, SH_RAST_VP_GS, SH_FS, n, VK_POLYGON_MODE_FILL,
                              VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   }
   /* 视口号越界的那一项只设 1 个视口，与 maxViewports 无关，只要写视口号的能力 */
   if (g.vp_index_feat)
      make_pipeline_raster(P_RAST_VP_OOR, SH_RAST_VP_OOR, -1, SH_FS, 1, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                           VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   if (have_layer_out)
      make_pipeline_raster(P_RAST_LAYER, SH_RAST_LAYER, -1, SH_FS, 1, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                           VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   if (have_layer_vi)
      make_pipeline_raster(P_RAST_LAYER_VI, SH_VS, SH_RAST_LAYER_VI_GS, SH_RAST_VI_FS, 1, VK_POLYGON_MODE_FILL,
                           VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   if (have_clip8)
      make_pipeline_raster(P_RAST_CLIP, SH_RAST_CLIP, -1, SH_FS, 1, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                           VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   if (have_cull8)
      make_pipeline_raster(P_RAST_CULL, SH_RAST_CULL, -1, SH_FS, 1, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                           VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   if (have_fill) {
      /* 16 条：多边形模式 LINE 与 POINT × 正面方向 CCW 与 CW × 四种剔除模式，索引式见 pipe 枚举的注释 */
      for (int poly = 0; poly < 2; poly++)
         for (int cw = 0; cw < 2; cw++)
            for (int c = 0; c < 4; c++)
               make_pipeline_raster(P_RAST_FILL + poly * 8 + cw * 4 + c, SH_RAST_FILL, -1, SH_FS, 1,
                                    poly == 0 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_POINT, RAST_CULL[c],
                                    cw != 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE,
                                    VK_SAMPLE_COUNT_1_BIT, NULL, g.rp);
   }
   /* 深度夹取项：一条打夹取、一条关掉；两条都要深度附件与两个视口 */
   if (depthclamp_ok()) {
      pipe_desc d;
      memset(&d, 0, sizeof(d));
      d.sh_gs = -1;
      d.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      d.rp = g.rp_depth;
      d.viewport_count = 2;
      d.samples = VK_SAMPLE_COUNT_1_BIT;
      d.polygon = VK_POLYGON_MODE_FILL;
      d.cull = VK_CULL_MODE_NONE;
      d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
      d.depth_stencil = 1;
      make_pipe_desc(P_RAST_VP_DEPTH_CLAMP, SH_RAST_VP_DEPTH, SH_FS, &d);
      d.depth_stencil = 2;
      make_pipe_desc(P_RAST_VP_DEPTH_NOCLAMP, SH_RAST_VP_DEPTH, SH_FS, &d);
   }

   /* 采样位置项的管线与渲染通道按采样数现建：见 run_sample_locations */

   /* 有副作用组的两条管线：缺 vertexPipelineStoresAndAtomics 时都不建；几何段那条另要 geometryShader */
   if (have_sidefx) {
      make_pipeline_sidefx(P_SIDEFX_VS, SH_SIDEFX_VS, -1);
      if (g.feat.geometryShader) {
         make_pipeline_sidefx(P_SIDEFX_GS, SH_VS, SH_SIDEFX_GS);
         make_pipeline_inst_diag(P_INST_DIAG);
      }
   }

   /* 细分组：三个域的填充管线与每补丁输出；点模式那三条另要 fillModeNonSolid，
    * 接几何段那条另要 geometryShader，加流输出那条另要 VK_EXT_transform_feedback */
   if (g.feat.tessellationShader) {
      make_pipeline_tess(P_TESS_TRI, SH_TESS_TCS, SH_TESS_TRI, -1, TESS_PATCH_VTX, VK_POLYGON_MODE_FILL, 0);
      make_pipeline_tess(P_TESS_QUAD, SH_TESS_TCS4, SH_TESS_QUAD, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_FILL, 0);
      make_pipeline_tess(P_TESS_ISO, SH_TESS_TCS4, SH_TESS_ISO, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_FILL, 0);
      make_pipeline_tess(P_TESS_PATCH, SH_TESS_TCS_PATCH, SH_TESS_PATCH, -1, TESS_PATCH_VTX, VK_POLYGON_MODE_FILL, 0);
      if (have_fill) {
         make_pipeline_tess(P_TESS_PT_EQUAL, SH_TESS_TCS4, SH_TESS_QUAD, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_POINT, 0);
         make_pipeline_tess(P_TESS_PT_EVEN, SH_TESS_TCS4, SH_TESS_QUAD_EVEN, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_POINT,
                            0);
         make_pipeline_tess(P_TESS_PT_ODD, SH_TESS_TCS4, SH_TESS_QUAD_ODD, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_POINT,
                            0);
      }
      if (g.feat.geometryShader) {
         make_pipeline_tess(P_TESS_GS, SH_TESS_TCS, SH_TESS_TRI, SH_TESS_GS, TESS_PATCH_VTX, VK_POLYGON_MODE_FILL, 0);
         make_pipeline_tess(P_TESS_GS_LINES, SH_TESS_TCS4, SH_TESS_ISO, SH_TESS_GS_LINES, TESS_QUAD_VTX,
                            VK_POLYGON_MODE_FILL, 0);
      }
      if (g.have_xfb)
         make_pipeline_tess(P_TESS_XFB, SH_TESS_TCS4, SH_TESS_ISO_XFB, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_FILL,
                            1);
      /* 绕向三项：同一套管线，只有域原点或声明的绕向不同 */
      make_pipeline_tess_winding(P_TESS_QUAD_UL, 0, SH_TESS_QUAD);
      make_pipeline_tess_winding(P_TESS_QUAD_LL, 1, SH_TESS_QUAD);
      make_pipeline_tess_winding(P_TESS_QUAD_CW, 0, SH_TESS_QUAD_CW);
      /* 补丁控制点数：1 个的总是可建；32 个要看 maxTessellationPatchSize */
      make_pipeline_tess_size(P_TESS_SIZE1, SH_TESS_TCS1, 1);
      if (props.limits.maxTessellationPatchSize >= 32)
         make_pipeline_tess_size(P_TESS_SIZE32, SH_TESS_TCS32, 32);
      make_pipeline_tess_big(P_TESS_BIG);
      /* 域段写视口号：与 P_TESS_TRI 只差域段 */
      if (g.vp_index_feat)
         make_pipeline_tess(P_RAST_VP_TES, SH_TESS_TCS, SH_RAST_VP_TES, -1, TESS_PATCH_VTX, VK_POLYGON_MODE_FILL, 0);
      /* 间接细分加线框：与 P_TESS_TRI 只差多边形模式，要 fillModeNonSolid */
      if (have_fill)
         make_pipeline_tess(P_TESS_LINE, SH_TESS_TCS, SH_TESS_TRI, -1, TESS_PATCH_VTX, VK_POLYGON_MODE_LINE, 0);
      /* 只有域段写裁剪距离：与 P_TESS_QUAD 只差域段，要 shaderClipDistance */
      if (g.feat.shaderClipDistance)
         make_pipeline_tess(P_TESS_CLIP, SH_TESS_TCS4, SH_TESS_QUAD_CLIP, -1, TESS_QUAD_VTX, VK_POLYGON_MODE_FILL,
                            0);
      /* 细分之后图元号两项：像素段那一项总是可建；几何段那一项要 geometryShader */
      make_pipeline_tess_primid(P_TESS_PRIMID_FS, -1, SH_TESS_PRIMID_FS);
      if (g.feat.geometryShader)
         make_pipeline_tess_primid(P_TESS_PRIMID_GS, SH_TESS_PRIMID_GS, SH_FS);
   }

   /* 多边形模式接几何段：LINE 与 POINT 各一条直接接的；有 tessellationShader 时再各一条细分之后接的 */
   if (g.feat.geometryShader && have_fill) {
      for (int poly = 0; poly < 2; poly++) {
         const VkPolygonMode mode = poly == 0 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_POINT;
         make_pipeline_gs_polymode(P_GS_POLY + poly, mode, 0);
         if (g.feat.tessellationShader)
            make_pipeline_gs_polymode(P_GS_POLY + 2 + poly, mode, 1);
      }
      make_pipeline_gs_polymode_ex(P_GS_POLY_CW, SH_GS_POLYMODE, VK_POLYGON_MODE_LINE, VK_CULL_MODE_FRONT_BIT,
                                   VK_FRONT_FACE_CLOCKWISE);
      make_pipeline_gs_polymode_ex(P_GS_POLY_INV_LINE, SH_GS_POLYMODE_INV, VK_POLYGON_MODE_LINE,
                                   VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE);
      make_pipeline_gs_polymode_ex(P_GS_POLY_INV_POINT, SH_GS_POLYMODE_INV, VK_POLYGON_MODE_POINT,
                                   VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE);
      make_pipeline_gs_polymode_ex(P_GS_POLY_SW_LINE, SH_GS_POLYMODE_OFS, VK_POLYGON_MODE_LINE, VK_CULL_MODE_NONE,
                                   VK_FRONT_FACE_COUNTER_CLOCKWISE);
      make_pipeline_gs_polymode_ex(P_GS_POLY_SW_FILL, SH_GS_POLYMODE_OFS, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE,
                                   VK_FRONT_FACE_COUNTER_CLOCKWISE);
      make_pipeline_gs_polymode_ex(P_GS_POLY_SW_POINT, SH_GS_POLYMODE_OFS, VK_POLYGON_MODE_POINT,
                                   VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE);
      /* 平直颜色两条要 provoking 顶点扩展（provoke 两个模块只在有它时建）；带流输出那条要流输出扩展 */
      if (g.have_provoke) {
         make_pipeline_polymode_line(P_GS_POLY_FLAT_FIRST, SH_PROVOKE_VS, -1, SH_PROVOKE_FS,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 1);
         make_pipeline_polymode_line(P_GS_POLY_FLAT_LAST, SH_PROVOKE_VS, -1, SH_PROVOKE_FS,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 2);
      }
      make_pipeline_polymode_line(P_GS_POLY_ADJ_LIST, SH_VS, -1, SH_FS,
                                  VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY, 0);
      make_pipeline_polymode_line(P_GS_POLY_ADJ_STRIP, SH_VS, -1, SH_FS,
                                  VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY, 0);
      if (g.have_xfb)
         make_pipeline_polymode_line(P_GS_POLY_XFB, SH_VS, SH_GS_POLYMODE_XFB, SH_FS,
                                     VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
      if (g.have_xfb) {
         /* 与 make_pipeline_polymode_line 相同，只有剔除取背面剔除 */
         pipe_desc d;
         memset(&d, 0, sizeof(d));
         d.sh_gs = -1;
         d.topo = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
         d.rp = g.rp;
         d.viewport_count = 1;
         d.samples = VK_SAMPLE_COUNT_1_BIT;
         d.polygon = VK_POLYGON_MODE_LINE;
         d.cull = VK_CULL_MODE_BACK_BIT;
         d.front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
         make_pipe_desc(P_GS_POLY_VSXFB, SH_XFBVS_POLYMODE, SH_FS, &d);
         d.polygon = VK_POLYGON_MODE_POINT;
         make_pipe_desc(P_GS_POLY_VSXFB_PT, SH_XFBVS_POLYMODE, SH_FS, &d);
      }
   }

   g_step = "command pool + fence";
   {
      VkCommandPoolCreateInfo cpci;
      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      cpci.queueFamilyIndex = qfam;
      VK_TRY(vkCreateCommandPool(g.dev, &cpci, NULL, &g.cpool));
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 1;
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, &g.cmd));
      VkFenceCreateInfo fci;
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g.fence));
   }
   /* 各组自己不一定更新步骤名：离开上面这一步就改掉，崩溃行不再记成建命令池 */
   g_step = "test groups";

   /* ---- 各组（不给选择开关时全运行；缺能力的组整组记 skip 并写原因） ---- */
   const int sel_all = !g.want_gs && !g.want_xfb && !g.want_stats && !g.want_raster && !g.want_sidefx && !g.want_tess &&
                       !g.want_mesh && !g.want_mesh2;

   /* -mesh 与 -mesh2 只在显式给出时运行，不在缺省的全组里：网格着色（-mesh2 另要任务段）只在打开了
    * 相应能力的驱动上有意义 */
   if (g.want_mesh)
      run_mesh_group();
   if (g.want_mesh2)
      run_mesh2_group();

   if (sel_all || g.want_gs) {
      if (!g.feat.geometryShader) {
         skip_test("gs-static", "device reports no geometryShader");
         skip_test("gs-dynamic", "device reports no geometryShader");
         skip_test("gs-instanced", "device reports no geometryShader");
         skip_test("gs-indexed-restart", "device reports no geometryShader");
         skip_test("gs-adjacency", "device reports no geometryShader");
         skip_test("gs-indirect", "device reports no geometryShader");
         skip_test("gs-indirect-inst", "device reports no geometryShader");
         skip_test("gs-indirect-count", "device reports no geometryShader");
         skip_test("gs-layer", "device reports no geometryShader");
         skip_test("gs-points", "device reports no geometryShader");
         skip_test("gs-inst-attr", "device reports no geometryShader");
         skip_test("gs-inst-points", "device reports no geometryShader");
         skip_test("gs-inst-diag", "device reports no geometryShader");
         skip_test("gs-polymode-line", "device reports no geometryShader");
         skip_test("gs-polymode-point", "device reports no geometryShader");
         skip_test("gs-polymode-cw", "device reports no geometryShader");
         skip_test("gs-polymode-inv", "device reports no geometryShader");
         skip_test("gs-polymode-switch", "device reports no geometryShader");
         skip_test("gs-polymode-flat", "device reports no geometryShader");
         skip_test("gs-polymode-adj", "device reports no geometryShader");
         skip_test("gs-polymode-xfb", "device reports no geometryShader");
         skip_test("gs-polymode-vsxfb", "device reports no geometryShader");
         skip_test("gs-polymode-vsxfb-point", "device reports no geometryShader");
      } else {
         run_static();
         run_dynamic();
         run_instanced();
         run_indexed_restart();
         run_adjacency();
         run_indirect();
         run_indirect_first_instance();
         if (g.have_indirect_count)
            run_indirect_count();
         else
            skip_test("gs-indirect-count", "VK_KHR_draw_indirect_count not supported");
         if (have_layers)
            run_layer();
         else
            skip_test("gs-layer", "maxFramebufferLayers < 4");
         if (have_points)
            run_points();
         else
            skip_test("gs-points", "shaderTessellationAndGeometryPointSize or point size range 8 is missing");
         run_inst_attr();
         run_inst_points();
         if (have_sidefx)
            run_inst_diag();
         else
            skip_test("gs-inst-diag", "vertexPipelineStoresAndAtomics is VK_FALSE (the geometry stage writes a "
                                      "storage buffer)");
         /* 多边形模式 LINE 与 POINT 要 fillModeNonSolid；细分那一笔缺 tessellationShader 时在项内跳过 */
         if (have_fill) {
            run_gs_polymode(1);
            run_gs_polymode(0);
            run_gs_polymode_cw();
            run_gs_polymode_inv();
            run_gs_polymode_switch();
            if (g.have_provoke)
               run_gs_polymode_flat();
            else
               skip_test("gs-polymode-flat", "VK_EXT_provoking_vertex or provokingVertexLast is missing");
            run_gs_polymode_adj();
            if (g.have_xfb) {
               run_gs_polymode_xfb();
               run_gs_polymode_vsxfb(0);
               run_gs_polymode_vsxfb(1);
            } else {
               skip_test("gs-polymode-xfb", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
               skip_test("gs-polymode-vsxfb", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
               skip_test("gs-polymode-vsxfb-point",
                         "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
            }
         } else {
            skip_testf("gs-polymode-line", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-point", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode POINT needs "
                                            "it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-cw", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-inv", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-switch", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs "
                                             "it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-flat", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-adj", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-xfb", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-vsxfb", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
            skip_testf("gs-polymode-vsxfb-point",
                       "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode POINT needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
         }
      }
      /* 只读特性，不绘制，不要 geometryShader */
      run_gs_polymode_smoothlines();
   }

   if (sel_all || g.want_xfb) {
      if (!g.have_xfb) {
         skip_test("xfb-fixed", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-variable", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-continue", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-overflow", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-multibuf", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-streams2", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-streams4", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-bytecount", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-provoke", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-vs-nopos", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
         skip_test("xfb-big", "VK_EXT_transform_feedback or transformFeedbackQueries is missing");
      } else {
         run_xfb_fixed();
         run_xfb_stride2048();
         run_xfb_variable();
         run_xfb_continue();
         run_xfb_overflow();
         run_xfb_multibuf();
         if (g.feat.geometryShader && xfb_feat.geometryStreams)
            run_xfb_streams2();
         else if (!g.feat.geometryShader)
            skip_test("xfb-streams2", "device reports no geometryShader");
         else
            skip_test("xfb-streams2", "geometryStreams is missing");
         if (g.feat.geometryShader && xfb_feat.geometryStreams && g.max_xfb_streams >= XFB_STREAMS &&
             g.max_xfb_buffers >= XFB_STREAMS)
            run_xfb_streams4();
         else if (!g.feat.geometryShader)
            skip_test("xfb-streams4", "device reports no geometryShader");
         else if (!xfb_feat.geometryStreams)
            skip_test("xfb-streams4", "geometryStreams is missing");
         else
            skip_test("xfb-streams4", "fewer than 4 transform feedback streams or buffers");
         if (xfb_props.transformFeedbackDraw)
            run_xfb_bytecount();
         else
            skip_test("xfb-bytecount", "transformFeedbackDraw is missing");
         if (g.have_provoke)
            run_xfb_provoke();
         else
            skip_test("xfb-provoke", "VK_EXT_provoking_vertex or provokingVertexLast is missing");
         if (g.have_maint5)
            run_xfb_vs_nopos();
         else
            skip_test("xfb-vs-nopos", "VK_KHR_maintenance5 (with VK_KHR_dynamic_rendering) is missing: a point list "
                                      "pipeline whose vertex shader does not write gl_PointSize needs it");
         run_xfb_big();
      }
   }

   if (sel_all || g.want_stats) {
      if (!g.have_stats) {
         skip_test("stats-ia", "pipelineStatisticsQuery is missing");
         skip_test("stats-index", "pipelineStatisticsQuery is missing");
         skip_test("stats-index-u8", "pipelineStatisticsQuery is missing");
         skip_test("stats-gs", "pipelineStatisticsQuery is missing");
         skip_test("stats-fs", "pipelineStatisticsQuery is missing");
         skip_test("stats-cs", "pipelineStatisticsQuery is missing");
         skip_test("stats-bits", "pipelineStatisticsQuery is missing");
         skip_test("stats-heavy-first", "pipelineStatisticsQuery is missing");
      } else {
         run_stats_ia();
         run_stats_heavy_first();
         run_stats_index();
         if (g.have_index_u8)
            run_stats_index_u8();
         else
            skip_test("stats-index-u8", "VK_EXT_index_type_uint8 or indexTypeUint8 is missing");
         run_stats_fs();
         run_stats_cs();
         if (g.feat.geometryShader) {
            run_stats_gs();
            run_stats_bits();
         } else {
            skip_test("stats-gs", "device reports no geometryShader");
            skip_test("stats-bits", "device reports no geometryShader");
         }
      }
   }

   if (sel_all || g.want_raster) {
      /* 多视口：视口个数 1、2、4、16 各一项，顶点段与几何段各一份。缺能力时只跳过那一项，
       * 跳过原因写出字段与取值 */
      for (uint32_t k = 0; k < RAST_VP_COUNTS; k++) {
         const uint32_t n = rast_vp_counts[k];
         for (int with_gs = 0; with_gs < 2; with_gs++) {
            char name[40];
            vp_test_name(name, sizeof(name), with_gs, n);
            if (!vp_count_ok(n))
               skip_testf(name,
                          "VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=%s, "
                          "VkPhysicalDeviceFeatures.multiViewport=%s, VkPhysicalDeviceLimits.maxViewports=%u "
                          "(this item needs %u viewports)",
                          g.vp_index_feat ? "true" : "false", g.feat.multiViewport ? "true" : "false",
                          g.max_viewports, n);
            else if (with_gs && !g.feat.geometryShader)
               skip_testf(name, "VkPhysicalDeviceFeatures.geometryShader=false: the geometry stage writes the "
                                "viewport index");
            else
               run_viewports(with_gs, n);
         }
      }
      if (g.vp_index_feat)
         run_vport_oor();
      else
         skip_testf("raster-vport-oor",
                    "VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=false: the vertex stage cannot "
                    "write the viewport index");
      if (depthclamp_ok())
         run_depthclamp();
      else
         skip_testf("raster-vport-depthclamp",
                    "VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=%s, "
                    "VkPhysicalDeviceFeatures.multiViewport=%s, VkPhysicalDeviceLimits.maxViewports=%u, "
                    "VkPhysicalDeviceFeatures.depthClamp=%s: this item needs a viewport index written by "
                    "the vertex stage, two viewports with their own depth ranges and depth clamping",
                    g.vp_index_feat ? "true" : "false", g.feat.multiViewport ? "true" : "false",
                    g.max_viewports, g.feat.depthClamp ? "true" : "false");

      if (g.vp_index_feat && g.feat.tessellationShader)
         run_vport_tes1();
      else
         skip_testf("raster-vport-tes1",
                    "VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=%s, "
                    "VkPhysicalDeviceFeatures.tessellationShader=%s: the tessellation evaluation stage writes the "
                    "viewport index",
                    g.vp_index_feat ? "true" : "false", g.feat.tessellationShader ? "true" : "false");
      if (have_layer_out) {
         run_layer_vs(0);
         run_layer_vs(1);
      } else {
         skip_testf("raster-layer", "VkPhysicalDeviceVulkan12Features.shaderOutputLayer=%s, "
                                    "VkPhysicalDeviceLimits.maxFramebufferLayers=%u (this item needs %u layers)",
                    g.layer_feat ? "true" : "false", g.max_fb_layers, LAYERS);
         skip_testf("raster-layer-indirect", "VkPhysicalDeviceVulkan12Features.shaderOutputLayer=%s, "
                                             "VkPhysicalDeviceLimits.maxFramebufferLayers=%u (this item needs %u layers)",
                    g.layer_feat ? "true" : "false", g.max_fb_layers, LAYERS);
      }
      if (have_layer_vi)
         run_layer_viewindex();
      else
         skip_testf("raster-layer-viewindex",
                    "VkPhysicalDeviceFeatures.geometryShader=%s, VkPhysicalDeviceMultiviewFeatures.multiview=%s, "
                    "VkPhysicalDeviceLimits.maxFramebufferLayers=%u (this item needs %u layers)",
                    g.feat.geometryShader ? "true" : "false", g.multiview_feat ? "true" : "false",
                    g.max_fb_layers, LAYERS);
      if (have_clip8)
         run_clip();
      else
         skip_testf("raster-clip8", "VkPhysicalDeviceFeatures.shaderClipDistance=%s, "
                                    "VkPhysicalDeviceLimits.maxClipDistances=%u (this item needs 8)",
                    g.feat.shaderClipDistance ? "true" : "false", props.limits.maxClipDistances);
      if (have_cull8)
         run_cull();
      else
         skip_testf("raster-cull8", "VkPhysicalDeviceFeatures.shaderCullDistance=%s, "
                                    "VkPhysicalDeviceLimits.maxCullDistances=%u (this item needs 8)",
                    g.feat.shaderCullDistance ? "true" : "false", props.limits.maxCullDistances);
      if (have_fill) {
         /* 前四项是两种正面方向下的四种剔除模式，后两项是剔除模式 FRONT_AND_BACK 整幅清屏 */
         run_fill(1, 0);
         run_fill(0, 0);
         run_fill(1, 1);
         run_fill(0, 1);
         run_fill_both(1);
         run_fill_both(0);
      } else {
         static const char *const names[6] = {"raster-fill-line", "raster-fill-point", "raster-fill-line-cw",
                                              "raster-fill-point-cw", "raster-fill-line-both", "raster-fill-point-both"};
         for (int k = 0; k < 6; k++)
            skip_testf(names[k], "VkPhysicalDeviceFeatures.fillModeNonSolid=%s",
                       g.feat.fillModeNonSolid ? "true" : "false");
      }
      /* 采样位置：按设备的采样数逐档运行，哪一项不够就跳过那一档，原因写出字段与取值 */
      for (uint32_t k = 0; k < MS_COUNTS; k++) {
         const uint32_t n = ms_counts[k];
         char name[40];
         snprintf(name, sizeof(name), "raster-sloc-%u", n);
         if (!g.ext_sample_locations)
            skip_testf(name, "VK_EXT_sample_locations is missing: no VkPhysicalDeviceSampleLocationsPropertiesEXT "
                             "to query (sampleLocationSampleCounts, sampleLocationSubPixelBits and "
                             "sampleLocationCoordinateRange are unknown)");
         else if ((g.fb_color_samples & n) == 0)
            skip_testf(name, "VkPhysicalDeviceLimits.framebufferColorSampleCounts=0x%x does not include %s",
                       g.fb_color_samples, sample_count_str(n));
         else if ((g.sl_props.sampleLocationSampleCounts & n) == 0)
            skip_testf(name, "VkPhysicalDeviceSampleLocationsPropertiesEXT.sampleLocationSampleCounts=0x%x does not "
                             "include %s",
                       g.sl_props.sampleLocationSampleCounts, sample_count_str(n));
         else if (g.sl_props.sampleLocationSubPixelBits < 4)
            skip_testf(name, "VkPhysicalDeviceSampleLocationsPropertiesEXT.sampleLocationSubPixelBits=%u < 4 (the "
                             "table is on the 1/16 pixel grid)",
                       g.sl_props.sampleLocationSubPixelBits);
         else if (g.sl_props.sampleLocationCoordinateRange[1] < 0.9375f)
            skip_testf(name, "VkPhysicalDeviceSampleLocationsPropertiesEXT.sampleLocationCoordinateRange=[%g, %g] "
                             "does not reach 0.9375 (the table uses up to 15/16)",
                       g.sl_props.sampleLocationCoordinateRange[0], g.sl_props.sampleLocationCoordinateRange[1]);
         else
            run_sample_locations(n);
      }
   }


   if (sel_all || g.want_sidefx) {
      static const char *const sfx_names[5] = {"sidefx-vs-atomic", "sidefx-vs-indexed", "sidefx-vs-store",
                                               "sidefx-gs-store", "sidefx-gs-atomic"};
      if (!have_sidefx) {
         /* 整组跳过：缺的是哪个字段、取值是多少，写在 SKIP 行里 */
         for (int k = 0; k < 5; k++)
            skip_testf(sfx_names[k],
                       "VkPhysicalDeviceFeatures.vertexPipelineStoresAndAtomics=%s: the vertex and geometry stages "
                       "cannot write the storage buffer or the atomic counter",
                       g.feat.vertexPipelineStoresAndAtomics ? "true" : "false");
      } else {
         run_sfx_vs_atomic();
         run_sfx_vs_indexed();
         run_sfx_vs_store();
         if (g.feat.geometryShader) {
            run_sfx_gs_store();
            run_sfx_gs_atomic();
         } else {
            /* 两项几何段的用例要 geometryShader：顶点段那三项照运行 */
            skip_testf("sidefx-gs-store",
                       "VkPhysicalDeviceFeatures.geometryShader=%s: the geometry stage writes the storage slot and "
                       "the counter",
                       g.feat.geometryShader ? "true" : "false");
            skip_testf("sidefx-gs-atomic",
                       "VkPhysicalDeviceFeatures.geometryShader=%s: the geometry stage writes the storage slot and "
                       "the counter",
                       g.feat.geometryShader ? "true" : "false");
         }
      }
   }

   if (sel_all || g.want_tess) {
      static const char *const tess_names[28] = {
         "tess-domain-tri",      "tess-domain-quad",      "tess-domain-isoline",
         "tess-point-equal",     "tess-point-frac-even",  "tess-point-frac-odd",
         "tess-level-0",         "tess-level-half",       "tess-level-1",
         "tess-level-64",        "tess-level-clamp",      "tess-level-nan",
         "tess-tcs-patch",       "tess-winding-lower-left", "tess-winding-declared",
         "tess-patch-size-1",    "tess-patch-size-32",    "tess-gs",
         "tess-xfb",             "tess-indirect",         "tess-stats",
         "tess-instances-big",   "tess-indirect-line",    "tess-clip-tes-only",
         "tess-indirect-overflow", "tess-primid-fs",      "tess-primid-gs",
         "tess-indirect-gs",
      };
      const int have_tess = g.feat.tessellationShader;
      if (!have_tess) {
         /* 整组跳过：缺的是哪个字段、取值是多少，写在 SKIP 行里 */
         for (int k = 0; k < 28; k++)
            skip_testf(tess_names[k], "VkPhysicalDeviceFeatures.tessellationShader=%s",
                       g.feat.tessellationShader ? "true" : "false");
      } else {
         run_tess_domain_tri();
         run_tess_domain_quad();
         run_tess_domain_isoline();
         /* 点模式那三项另要 fillModeNonSolid（多边形模式 POINT） */
         if (have_fill) {
            run_tess_point(P_TESS_PT_EQUAL, "tess-point-equal", 7, 8);
            run_tess_point(P_TESS_PT_EVEN, "tess-point-frac-even", 7, 9);
            run_tess_point(P_TESS_PT_ODD, "tess-point-frac-odd", 8, 8);
         } else {
            for (int k = 3; k < 6; k++)
               skip_testf(tess_names[k], "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: point mode needs it",
                          g.feat.fillModeNonSolid ? "true" : "false");
         }
         run_tess_level("tess-level-0", 0.0f, 0);
         run_tess_level("tess-level-half", 0.5f, 1);
         run_tess_level("tess-level-1", 1.0f, 1);
         if (props.limits.maxTessellationGenerationLevel >= 64)
            run_tess_level("tess-level-64", 64.0f, 1);
         else
            skip_testf("tess-level-64", "VkPhysicalDeviceLimits.maxTessellationGenerationLevel=%u < 64",
                       props.limits.maxTessellationGenerationLevel);
         if (g.have_stats)
            run_tess_level_clamp((float)props.limits.maxTessellationGenerationLevel);
         else
            skip_testf("tess-level-clamp",
                       "VkPhysicalDeviceFeatures.pipelineStatisticsQuery=%s: the clamp is checked with the "
                       "tessellation shader invocations counter",
                       g.feat.pipelineStatisticsQuery ? "true" : "false");
         run_tess_level_nan();
         run_tess_tcs_patch();
         run_tess_winding();
         run_tess_winding_declared();
         run_tess_patch_size(1, P_TESS_SIZE1, "tess-patch-size-1");
         if (props.limits.maxTessellationPatchSize >= 32)
            run_tess_patch_size(32, P_TESS_SIZE32, "tess-patch-size-32");
         else
            skip_testf("tess-patch-size-32", "VkPhysicalDeviceLimits.maxTessellationPatchSize=%u < 32",
                       props.limits.maxTessellationPatchSize);
         if (g.feat.geometryShader)
            run_tess_gs();
         else
            skip_testf("tess-gs", "VkPhysicalDeviceFeatures.geometryShader=%s: the geometry stage takes the "
                                  "tessellated triangles",
                       g.feat.geometryShader ? "true" : "false");
         if (g.have_xfb)
            run_tess_xfb();
         else
            skip_testf("tess-xfb",
                       "VK_EXT_transform_feedback=%s, transformFeedback=%s, transformFeedbackQueries=%s: the "
                       "tessellated vertices are captured by transform feedback",
                       ext_xfb ? "present" : "missing", xfb_feat.transformFeedback ? "true" : "false",
                       xfb_props.transformFeedbackQueries ? "true" : "false");
         run_tess_indirect();
         run_tess_indirect_overflow();
         if (g.have_stats)
            run_tess_stats();
         else
            skip_testf("tess-stats", "VkPhysicalDeviceFeatures.pipelineStatisticsQuery=%s",
                       g.feat.pipelineStatisticsQuery ? "true" : "false");
         run_tess_instances_big();
         if (have_fill)
            run_tess_indirect_line();
         else
            skip_testf("tess-indirect-line", "VkPhysicalDeviceFeatures.fillModeNonSolid=%s: polygon mode LINE "
                                             "needs it",
                       g.feat.fillModeNonSolid ? "true" : "false");
         if (g.feat.shaderClipDistance)
            run_tess_clip_tes_only();
         else
            skip_testf("tess-clip-tes-only", "VkPhysicalDeviceFeatures.shaderClipDistance=%s: the tessellation "
                                             "evaluation shader writes gl_ClipDistance",
                       g.feat.shaderClipDistance ? "true" : "false");
         run_tess_primid(P_TESS_PRIMID_FS, "tess-primid-fs");
         if (g.feat.geometryShader)
            run_tess_primid(P_TESS_PRIMID_GS, "tess-primid-gs");
         else
            skip_testf("tess-primid-gs", "VkPhysicalDeviceFeatures.geometryShader=%s: the geometry stage forwards "
                                         "the tessellated triangles and reads gl_PrimitiveIDIn",
                       g.feat.geometryShader ? "true" : "false");
         if (g.feat.geometryShader)
            run_tess_indirect_gs();
         else
            skip_testf("tess-indirect-gs", "VkPhysicalDeviceFeatures.geometryShader=%s: the indirect tessellation "
                                           "draw feeds the tessellated triangles into the geometry stage",
                       g.feat.geometryShader ? "true" : "false");
      }
   }

   g_step = "destroy all objects";
   cleanup();
   return finish(g.fail == 0 ? EXIT_PASS : EXIT_MISMATCH);
}
