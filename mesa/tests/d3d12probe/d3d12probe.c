/*
 * d3d12probe —— D3D12 探针（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST
 *
 * 用途：列出 DXGI 与 DXCore 看到的适配器与它们的 D3D12 属性，在各功能等级上调用
 * D3D12CreateDevice，记录返回值与期间装载、卸载的 DLL，建出设备时打印几项能力，
 * 再列出进程里与 D3D 有关的模块。电脑与开发板上用同一个程序，只读，不改注册表，
 * 不写驱动库目录；除 -present 与 -dflip 外不开窗口、不绘制任何内容。
 *
 * 子命令：
 *   -caps（缺省）  全量（步骤与输出行见 reference.md）；
 *   -device        对每个目标适配器按 1_0_CORE、1_0_GENERIC 建设备（打印每次建设的
 *                  耗时），逐项查询 CheckFeatureSupport，打印设备对象事实，再做建拆循环；
 *   -loop <n>      -device 建拆循环的次数，1～1000，缺省 50；
 *   -devloop <n>   只做建拆循环：在每个目标适配器上建拆设备 n 次（1～1000），打印
 *                  前后两次的进程句柄数与私有字节数；与 -device 互斥；
 *   -mem           内存与缓冲：在每个目标适配器上建一次设备，跑堆、分配信息、
 *                  GPU 地址、映射往返、放置、驻留与显存预算八个子测试（子测试与
 *                  输出行见 d3d12probe_mem.h）；与 -device、-devloop 互斥；
 *   -pso           计算管线状态：在每个目标适配器上建一次设备，跑空着色器、三版根签名、
 *                  根 UAV / 根 CBV / 根常量、描述符表、UAV 计数器、1024 线程与 32 KiB
 *                  共享内存、波操作与 64 位整数，以及 200 次建拆（子测试见 d3d12probe_pso.h）；
 *                  与 -device、-devloop、-mem、-queue 互斥；
 *   -queue         队列与栅栏：在每个目标适配器上建一次设备，跑建队列、CPU 等待栅栏、
 *                  跨队列排序、时间戳、优先级、栅栏驻留与建拆循环七个子测试（子测试与
 *                  输出行见 d3d12probe_queue.h）；与 -device、-devloop、-mem、-pso 互斥；
 *   -bind          描述符堆：在每个目标适配器上建一次设备，跑四类堆的建拆、句柄增量与
 *                  两种起点、大堆建拆循环、缓冲视图、描述符拷贝与堆的驻留六个子测试
 *                  （子测试与输出行见 d3d12probe_bind.h）；与 -device、-devloop、-mem、
 *                  -pso、-queue、-cmd、-tex 互斥；
 *   -cmd           命令列表与缓冲拷贝：在每个目标适配器上建一次设备，跑命令分配器与
 *                  列表的生命周期、1 MiB 缓冲拷贝链、16 个立即写入、屏障（转换、拆分
 *                  一对与资源为空的 UAV）、时间戳（计算与复制队列）、只写一项的时间戳
 *                  查询堆整堆解析、同一张已关闭列表执行两次加分配器复位后再录、分配器
 *                  与列表 200 次建拆八个子测试
 *                  （子测试与输出行见 d3d12probe_cmd.h）；与 -device、-devloop、-mem、
 *                  -pso、-queue、-bind、-tex 互斥；
 *   -compute       计算命令：在每个目标适配器上建一次设备，跑根参数（根 UAV、根 CBV、
 *                  根常量）、描述符表（原始、结构化与类型化 UAV）、带计数器的结构化
 *                  UAV、跨队列（计算派发写 1 MiB、复制队列拷到回读堆）、缓冲 UAV 的
 *                  整视图与矩形清除、四条派发参数的间接派发（带与不带计数缓冲）、
 *                  一张列表上的端到端命令流（时间戳、UAV 屏障、清除与回读），以及
 *                  管线状态、分配器与列表 200 次建拆，共八个子测试（子测试与输出行见
 *                  d3d12probe_compute.h）；与 -device、-devloop、-mem、-pso、-queue、
 *                  -bind、-cmd、-tex 互斥；
 *   -hang [<ms>] [-dry [-remove]]  设备移除与恢复：打开 DRED，在每个目标适配器上构建 4 字节的 UAV
 *                  缓冲、派发一个死循环的计算着色器，按 <ms>（1000～60000，缺省 10000）
 *                  限时等栅栏，打印移除原因、栅栏值与自动面包屑，释放全部对象之后在同一
 *                  适配器上新建设备，跑一次写 1024 个元素的计算并读回；-dry 只派发有界的
 *                  循环（4096 次）并核对回读值，供电脑上的 WARP 自测。与其余任一组都互斥；
 *                  不带 -dry 时会让 GPU 整卡复位，电脑上禁跑；开发板上只在软件调度下、
 *                  单独的时段运行（步骤与输出行见 d3d12probe_hang.h）；-remove 只与 -hang -dry
 *                  同用：读回之后经 ID3D12Device5::RemoveDevice 移除设备，打印移除原因与
 *                  每个面包屑节点，
 *                  面包屑一步只要求取输出成功（S_OK）；
 *   -sm6           着色器模型 6.1～6.9：在每个目标适配器上建一次 1_0_CORE 设备，先打印设备
 *                  回答的最高着色器模型、绑定层级、波操作、波宽、原生 16 位与 64 位原子的各位，
 *                  再跑 6.1～6.9 的各项（WaveMatch、WaveMultiPrefixSum、native 16 位、反规格化、
 *                  dot4add_u8packed、64 位整数原子、[WaveSize(16)]，以及绑定层级 3 的三项
 *                  ——未填充的表项、资源堆里的 SRV 与 UAV、资源堆的纹理与采样器堆的点采样器
 *                  ——与 6.9 的两项：16 位特殊值判断、八分量长向量）。每项建计算管线状态、
 *                  派发一组、把写成的内容读回，与按同一输入算出的期望比对；最高着色器模型
 *                  低于该项的档位时打 SKIP，绑定层级低于 3 时 bt3_* 三项打 SKIP，原因与读到的
 *                  取值写进 SKIP 行（子测试与输出行见 d3d12probe_sm6.h）；与 -device、-devloop、
 *                  -mem、-pso、-queue、-bind、-cmd、-compute、-tex、-gfx、-draw、-gsh、-qry、-gts、
 *                  -ebar、-present、-dflip 互斥；可与 -debuglayer 同给；不建窗口、不绘制；
 *   -adv           高级能力与受保护资源会话：在每个目标适配器上建一次 11_0 设备，查询并
 *                  打印平铺资源、深度边界、仅 SRV 的三维平铺、采样器反馈、网格着色器层级，
 *                  以及受保护会话的支持与类型数，共七项能力；判受保护会话支持为 NONE、
 *                  类型数为 0，旧版建立入口须失败；在直接列表上设空会话并核对 256 字节
 *                  拷贝往返；另只记录三维保留资源的建立结果。
 *                  共五项，与其余任一组互斥；不建窗口、不绘制（见 d3d12probe_adv.h）；
 *   -dbt           深度范围测试：在每个目标适配器上建一次 11_0 设备，在 64×16 的离屏
 *                  R8G8B8A8_UNORM 颜色与 D32_FLOAT 深度上跑十二个子测试：六个界限的
 *                  通过列数、同一列表上的两组界限、Bundle 的起始界限与留存、4 倍多重
 *                  采样的逐样本解析、遮挡查询的样本数、没有深度模板视图、提前深度与
 *                  UAV 计数；每项读回逐像素或逐样本核对（子测试与输出行见
 *                  d3d12probe_dbt.h）；能力为假时整组 SKIP reason=caps；与其余任一组
 *                  互斥；不建窗口、不绘制；
 *   -sfb          采样器反馈：在每个目标适配器上建一次 11_0 设备，按规范核对两种反馈图
 *                  的建立、清除、按级与按像素采样写入、拷贝、丢弃，以及编码与解码转码
 *                  （建立、写入、清除、拷贝、丢弃与转码共十项，子测试与输出行见
 *                  d3d12probe_sfb.h）；层级为 0 时整组 SKIP reason=caps；与其余任一组
 *                  互斥；不建窗口、不绘制，只写离屏纹理；
 *   -tex          纹理与格式：在每个目标适配器上建一次设备，查询最高功能等级，跑格式
 *                  能力、分配信息、提交纹理、放置与多重采样、CPU 读写纹理（两项）、带 mip
 *                  链的建拆循环、纹理视图、采样器与 ResourceMinLODClamp，以及 tex_cast 四项，共十五个子测试
 *                  （子测试与输出行见 d3d12probe_tex.h）；与 -device、-devloop、-mem、-pso、-queue、-bind、
 *                  -cmd、-compute 互斥；
 *   -gfx           图形管线状态：在每个目标适配器上建一次 11_0 设备，照运行时建设备时的
 *                  内部图形管线建点图元管线，再建顶点加像素、带输入布局与三种状态的管线，
 *                  核对三个拒绝项（几何着色器、读 SV_RenderTargetArrayIndex 的像素着色器、
 *                  不受支持的渲染目标格式，每项各在一台新设备上运行），并做建拆循环（缺省
 *                  200 次；子测试与输出行见 d3d12probe_gfx.h）；与 -device、-devloop、-mem、
 *                  -pso、-queue、-bind、-cmd、-compute、-tex、-draw、-gsh、-ebar、-present、-dflip 互斥；
 *   -gfxloop <n>   -gfx 的 gfx_loop 建拆次数，1～1000，缺省 200；不给 -gfx 时按参数错误处理；
 *   -draw          绘制与回读：在每个目标适配器上建一次 11_0 设备，用 64×64 的
 *                  R8G8B8A8_UNORM 提交纹理作渲染目标，在直接队列上清整张与两个矩形、
 *                  画左上四分之一的四边形、用输入槽 30 与 31 画一个四边形、画带条带切断
 *                  的两个 16 位索引四边形、画两个逐实例偏移的四边形，再核对视口与裁剪框
 *                  加混合系数、深度测试与只读 DSV、模板测试、图形根参数与一次计算派发的
 *                  交替、纹理到足迹的拷贝（目的坐标非 0、BC1 与三维）与两个纹理的整资源
 *                  拷贝、Bundle 的建立与录制以及 200 次录制的句柄数，共二十一个子测试；每次
 *                  画完或拷完拷进回读缓冲逐像素（逐元素）比对（子测试与
 *                  输出行见 d3d12probe_draw.h）；与 -device、-devloop、-mem、-pso、
 *                  -queue、-bind、-cmd、-compute、-tex、-gfx、-gsh、-qry、-gts、-ebar、-present、-dflip 互斥；
 *   -qry           遮挡查询：在每个目标适配器上建一次 11_0 设备，用 64×64 的
 *                  R8G8B8A8_UNORM 提交纹理作渲染目标、D32_FLOAT 作深度模板。每一段先清深度，
 *                  再画写深度 0.5 的背景四边形，然后在查询里画深度 0.75、深度函数 LESS、
 *                  不写深度的测试四边形，通过深度测试的像素数就是计数。qry_occ 与
 *                  qry_binary 各两次查询（背景整张时整张被遮挡，背景只覆盖下半时露出上面
 *                  32 行），qry_span 在一次查询里画上面与下面两条 64×16、中间插一次与查询
 *                  无关的 16 字节缓冲拷贝，判两段计数之和，共四个子测试；结果解析进回读
 *                  缓冲按 64 位读回（子测试与输出行见 d3d12probe_qry.h）；与 -device、
 *                  -devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-tex、-gfx、-draw、
 *                  -gsh、-gts、-sm6、-ebar、-present、-dflip 互斥；不建窗口、不出可见画面。
 *   -gts           几何、视口与裁剪：在每个目标适配器上建一次 11_0 设备，用 64×64 的
 *                  R8G8B8A8_UNORM 提交纹理作渲染目标，每段清为黑。gts_gs 用一个点经几何
 *                  着色器扩成 16×16 像素的绿四边形；gts_vp 设两个视口与两个对应的裁剪框，
 *                  两个点各经几何着色器扩成覆盖一个视口的四边形，SV_ViewportArrayIndex 取
 *                  SV_PrimitiveID、顶点色取红与绿；gts_vp_vs 不带几何段，顶点着色器画两个
 *                  覆盖整张的大三角形、分别写 SV_ViewportArrayIndex 0 与 1，像素着色器按
 *                  视口号取红与绿；gts_clip 不带几何段，顶点着色器画全屏四边形并把位置的 x
 *                  写进 SV_ClipDistance0，左半被裁掉。细分十四项带外壳与域段、补丁拓扑：
 *                  gts_tess_quad 画因子全 4 的四边形域补丁、颜色按域点 (u,v) 线性变化；
 *                  gts_tess_points 判整数因子 2 的 9 个域点；gts_tess_lines 判线密度 4 的
 *                  四条等值线；gts_tess_winding 核对输出拓扑的绕向（顺时针的一半画出、
 *                  逆时针的一半被剔除）；gts_tess_primid 与 gts_tess_gs 按补丁号取色
 *                  （像素段与几何段）；gts_tess_vp 由域段输出视口号；gts_tess_spacing 经
 *                  域段把十次等值线绘制（四种划分、两种线密度）的每个域点 (u,v) 写进根
 *                  UAV、判段数与 16 位定点取值；gts_tess_cull 判五个三角补丁按第一条边
 *                  因子 0、-1、NaN 的剔除与内因子 NaN 的不剔除（域段按补丁号原子计数）；
 *                  gts_tess_cp 判 N=1、3、4、16、32 的控制点经补丁常量阶段的求和；
 *                  gts_tess_stats 在管线统计查询里判外壳与域段的调用数；gts_tess_fxc 用
 *                  fxc 编的 hs_5_0 与 ds_5_0 重画 gts_tess_quad 的渐变；gts_tess_indirect
 *                  经 DRAW 命令签名间接画 quad 与 gs 两份形状；gts_tess_queues 在两条直接
 *                  队列上各画渐变与线框细分三角、重复 20 遍判稳定。流输出六项把流输出缓冲
 *                  与填充大小拷进回读缓冲逐字比对：gts_so_vs 的顶点段按顶点号写位置与
 *                  TEXCOORD0，声明按位置的 xy、一个间隔、TEXCOORD0 的 yzw 排成 24 字节；
 *                  gts_so_gs 的几何段按 pid 的奇偶分流，把 TEXCOORD0 与 TEXCOORD1 分别写进
 *                  流 0 与流 1 的两块缓冲（步长 16 与 8）；gts_so_append 先画 2 个三角形、
 *                  再在一条流输出统计查询里画 4 个三角形，判第二次绘制从偏移 144 续写、
 *                  放不下的第 4 个三角形不写、数出来 3 与需要 4；gts_so_stats 的三条查询在
 *                  第一次绘制前开始、两次绘制之间插一次拷贝断开渲染通道，判流 0 与流 1
 *                  各 2 个图元、流 2 的 0；gts_so_norast
 *                  的 RasterizedStream 为 D3D12_SO_NO_RASTERIZED_STREAM、没有像素段，判流
 *                  输出同上且渲染目标 4096 个像素全黑；gts_so_ds 由域段直接带流输出，判三个
 *                  域点。三十项都拷进回读缓冲
 *                  逐像素（或经回读堆逐双字）比对（子测试与输出行见 d3d12probe_gts.h）；
 *                  与 -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-tex、
 *                  -gfx、-draw、-qry、-gsh、-sm6、-ebar、-present、-dflip 互斥；不建窗口、
 *                  不出可见画面。
 *   -gsh          图形着色器资源与图形管线状态：在每个目标适配器上建一次 11_0 设备。
 *                  前六项在 UMA 自定义堆上用计算着色器核对纹理 Load、采样器与静态采样器、
 *                  最小 LOD、空描述符与纹理 UAV 的读写，结果经回读堆读回比对；cs_dxbc 用
 *                  fxc 编的 DXBC 计算着色器派发回读；gsh_ps_static 在离屏渲染目标上绘制一次，
 *                  像素段经根签名的静态采样器采样，结果写进 UAV 缓冲读回比对；其余五项只建
 *                  图形管线状态（资源与可见性、像素系统值十一项、两个阶段的 UAV 写、两个
 *                  拒绝项、DXBC 图形管线状态），不绘制、不提交命令。适配器最高只到核心级或
 *                  架构不是 UMA 时整组打 SKIP（子测试与输出行见 d3d12probe_gsh.h）；与
 *                  -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-tex、
 *                  -gfx、-draw、-qry、-gts、-ebar、-present、-dflip 互斥；不建窗口、不出可见画面。
 *   -ebar          增强屏障：在每个目标适配器上建一次 11_0 设备，先查设备的
 *                  D3D12_FEATURE_D3D12_OPTIONS12 的 EnhancedBarriersSupported，打印
 *                  D12P-EBAR a<n> enhanced_barriers=<0|1>，再跑七项：UAV 到 SRV 的缓冲
 *                  屏障与两个计算着色器、同一个 UAV 上两次派发之间的全局屏障、渲染目标
 *                  到 SRV 的纹理屏障加计算着色器取纹理、4 级 mip 纹理只对 mip 2 的子资源
 *                  区间屏障、别名放置缓冲与渲染目标纹理的丢弃（DISCARD），以及以 DISCARD
 *                  激活同一偏移上的 D32_FLOAT 深度模板纹理、整张读回并统计非零字节的计算
 *                  列表与复制列表两项。每项一行 D12P-EBAR（子测试与输出行见
 *                  d3d12probe_ebar.h）；设备不报
 *                  增强屏障、取不到 ID3D12GraphicsCommandList7 或 ID3D12Device10 时整组
 *                  一行 SKIP；与 -device、-devloop、-mem、-pso、-queue、-bind、-cmd、
 *                  -compute、-tex、-gfx、-draw、-qry、-gts、-gsh、-sm6、-present、-dflip
 *                  互斥；不建窗口、不绘制。
 *   -tile [-t <ms>]  平铺资源：在每个目标适配器上建一次 11_0 设备与直接队列，先运行
 *                  tile_caps 打印平铺资源层级、五种格式的 TILED 位与 R8G8B8A8_UNORM
 *                  4 倍采样的平铺质量档；TiledResourcesTier 为 0 时其余子测试整组 SKIP
 *                  reason=tier。否则依次运行 tile_create_buffer（200000 字节保留缓冲）、
 *                  tile_create_tex_a / c / d / e（四张保留纹理的 GetResourceTiling 核对）、
 *                  tile_map_rw（512×512 保留纹理与 2 MiB 默认堆的 UpdateTileMappings
 *                  写读回比对，核 NULL、SKIP 与 REUSE_SINGLE_TILE）、tile_map_two_heaps
 *                  （两个堆映射到同一资源）与 tile_copy_mappings（CopyTileMappings 映射
 *                  复制）。看门狗缺省 60000 ms（-t 改）；子测试与输出行见
 *                  d3d12probe_tile.h；与其余任一组互斥；不开窗口、不绘制，写入仅限自建的
 *                  资源与堆。
 *   -rtas [-force] [-t <ms>]  加速结构：在每个目标适配器上建一次 11_0 设备，先运行
 *                  rtas_caps 打印 RaytracingTier 与设备回答的最高着色器模型；层级低于 1.1
 *                  时其余六项子测试整组 SKIP reason=raytracing_tier_<值>，给了 -force 时照常
 *                  运行（只供记录层级为 0 时运行时把哪些调用交给驱动）。否则依次运行
 *                  rtas_prebuild（三份结构的预建结果、草稿与更新草稿大小）、rtas_build
 *                  （建两份底层结构与一份顶层结构，底层带 ALLOW_COMPACTION 与
 *                  ALLOW_UPDATE，并带两项内联构建后信息）、rtas_postbuild（四种构建后信息
 *                  各一次）、rtas_copy（克隆、压缩、
 *                  序列化后读回、按读回的头反序列化，另核驱动匹配标识）、rtas_vis（工具
 *                  可视化：四份结构的解码大小与解码拷贝，规范层面与逐字节两层判定）、
 *                  rtas_update（三角形沿 z 平移 +1 之后原地更新）。看门狗缺省 60000 ms（-t 改）；
 *                  子测试与输出行见 d3d12probe_rtas.h；与其余任一组互斥；不开窗口、不画
 *                  任何东西。
 *   -rq [-force] [-t <ms>]  内联光线查询：在每个目标适配器上建一次 11_0 设备，先运行
 *                  rq_caps 打印 RaytracingTier 与设备回答的最高着色器模型；层级低于 1.1 时
 *                  其余子测试整组 SKIP reason=raytracing_tier_<值>，给了 -force 时照常建
 *                  资源与管线状态并把每一步的 hr 写进判定行（只供记录层级为 0 时运行时把
 *                  哪些调用交给驱动）。否则按 -rtas 的场景建出顶层结构与它的克隆、压缩、
 *                  反序列化三份副本，再跑九遍计算着色器的光线查询（A～I：无标志、掩码
 *                  0x01、剔除背面、剔除正面、跳过程序化图元、跳过三角形、剔除不透明、
 *                  tmax 4.5、强制不透明加首命中即停）、一份从根 SRV 取加速结构的计算着
 *                  色器变体、两个像素段与一个顶点段的子测试，以及三份副本各跑一遍 A。
 *                  判据为每遍的分组计数与整数校验和等于期望值、各组首条光线的 t 与重心
 *                  坐标相差不超过 1e-5、其余记录与探针内的参照公式逐条相符。看门狗缺省
 *                  60000 ms（-t 改）；子测试与输出行见 d3d12probe_rq.h；与其余任一组
 *                  互斥；不开窗口，像素一支画进 16x16 的离屏渲染目标、不呈现，屏幕上不
 *                  绘制任何内容。
 *   -rtp [-t <ms>]  光线追踪状态对象与派发：在每个目标适配器上建一次 11_0 设备，先运行
 *                  rtp_caps 打印 RaytracingTier 与设备回答的最高着色器模型；层级低于 1.0
 *                  （值 10）时其余子测试整组 SKIP reason=raytracing_tier_<值>。否则建一份
 *                  全局根签名、两份局部根签名与一份场景（三份加速结构），再建一个光追管线
 *                  状态对象（一个 DXIL 库子对象、三个命中组、着色器配置 36 字节载荷与 8 字节
 *                  命中属性、管线配置递归深度 2、一份全局根签名与一份关联到四个导出的
 *                  局部根签名），运行 rtp_so（七个着色器标识非空、两两不同、都不全为 0，
 *                  命中组里的单个着色器名与不存在的名字回空）与 rtp_stack（九项着色器栈
 *                  大小读数、不带后缀的命中组名与不存在的名字回 0xffffffff、
 *                  GetPipelineStackSize 等于按规范公式由这些读数算出的缺省值、
 *                  SetPipelineStackSize(4096) 之后读回 4096）。
 *                  之后用这个状态对象派发：把着色器表写进上传缓冲，录 SetPipelineState1 与
 *                  DispatchRays，读回光线生成写进 UAV 的记录，判整数校验和、各组的分组
 *                  条数与首条记录（t 相差不超过 1e-5，其余各字逐位相同）。派发共九遍
 *                  （无标志、掩码 0x01、剔除背面、跳过程序化图元、跳过三角形、剔除不透明、
 *                  tmax 4.5、强制不透明加首命中即停、跳过最近命中）与六个变体（单体、
 *                  13×7 的部分派发、命中组步长 128、自定义局部根参数、由集合建立、
 *                  录进 Bundle）。层级 1.1 上另跑十三项：用 lib_6_5 的库（着色器里写
 *                  GeometryIndex()）派发两遍（几何号乘数 1 与 0）、管线配置 1 的 Flags 取
 *                  0、跳过三角形、跳过程序化图元各一遍加两位同设的一遍（须建立失败）、
 *                  追加一个状态对象（AddToStateObject）一遍与销毁父对象后及再追加一个集合
 *                  各一遍，以及经 ExecuteIndirect 的 DISPATCH_RAYS 间接派发五项（16×16 一遍、
 *                  13×7 一遍、0×16 一遍、带计数缓冲的四遍、改根参数的两条命令一遍；参数缓冲
 *                  与计数缓冲建在默认堆、经上传堆拷入、转到 INDIRECT_ARGUMENT）；层级低于
 *                  1.1 时这十三项 SKIP reason=tier_1_0。看门狗缺省 60000 ms
 *                  （-t 改）；子测试与输出行见 d3d12probe_rtp.h；与其余任一组互斥；不开
 *                  窗口，不呈现任何画面，屏幕上不绘制任何内容。
 *   -omm          不透明度微贴图（DXR 层级 1.2）：在每个目标适配器上建一次 11_0 设备，先运行
 *                  omm_caps 打印 RaytracingTier 与设备回答的最高着色器模型；层级低于 1.2
 *                  （值 12）时其余两项子测试整组 SKIP reason=raytracing_tier_<值>。否则依次
 *                  运行 omm_array（OMM 数组的预建大小、构建后的当前大小与压缩拷贝）与
 *                  omm_scene（六份几何的底层结构、三个实例、管线标志 0x400 与四遍光线标志
 *                  各 64 条光线，按 CPU 参照逐条核对），子测试与输出行见 d3d12probe_omm.h。
 *                  d3d12probe-agility.exe 的这一遍经 CreateDeviceFactory 取 exe 旁 D3D12\ 下
 *                  的 620 运行时（系统 d3d12.dll 的 app-local 转发会因系统 core 的 SDK 版本
 *                  更高而不选中 620，OMM 层级会报成系统 core 的读数）。
 *                  主机自测的部署（含 -debuglayer）：从
 *                  ms-agility-sdk\microsoft.direct3d.d3d12.1.620.2.nupkg 的
 *                  build/native/bin/x64/ 取 D3D12Core.dll 放到 exe 旁的 D3D12\ 子目录供
 *                  DeviceFactory 取；只在跑 -debuglayer 时把同一目录的 d3d12SDKLayers.dll
 *                  放到 exe 旁（它只依赖 d3d12.dll）。exe 根目录不放 D3D12Core.dll。
 *                  板级包的部署：只放 exe 旁的 D3D12\D3D12Core.dll（与 tools\build.ps1 的
 *                  打包规则一致），不放 d3d12SDKLayers.dll，也不在 exe 根目录放
 *                  D3D12Core.dll。看门狗缺省 60000 ms；支持 -debuglayer；不开窗口、不绘制。
 *   -x12          渲染通道、动态状态与视图实例化：在每个目标适配器上建一次 11_0 设备，
 *                  先打一行设备回答的六项能力（显式渲染通道的层级与 RenderPassesValid、
 *                  视图实例化的层级、正反面模板参考值、动态条带切断与动态深度偏移），
 *                  再跑二十项：八项显式渲染通道（一个渲染目标 CLEAR 不画、CLEAR 后画左半、
 *                  先清再 PRESERVE 画左半、DISCARD 开始画读目标自身的混合四边形、
 *                  D24_UNORM_S8_UINT 的深度 CLEAR 与模板 NO_ACCESS（深度与模板两个平面
 *                  都读回、都判）、整幅解析、带 SrcRect 的解析、挂起与恢复三张列表的
 *                  一次提交），四项动态状态（正反面
 *                  模板参考值、动态深度偏移的三轮、动态条带切断与静态参照、Bundle 带出
 *                  深度偏移），八项视图实例化（按 SV_ViewID 放左半或右半的两视图、两个
 *                  视口、实例掩码 0、0x2 与 0x3、遮挡查询与两层像素数、ViewInstanceCount
 *                  为 0 时 SV_ViewID 读到 0、几何段与域段按 SV_ViewID 放左半或右半、两个
 *                  视图同在一层经两个视口）。全部离屏 64×64、读回逐像素比对（子测试与
 *                  输出行见 d3d12probe_x12.h）；对应项的能力为 0 或缺少所需接口时那一项打
 *                  SKIP 并写原因，不计入 pass 与 fail。rpass_discard 读正在写的渲染目标，电脑
 *                  上 WARP 与本机的 NVIDIA 适配器上进程崩在它上面，WARP 上打 SKIP，电脑上
 *                  这一组只带 -warp 运行；其余每项都给出结果，建对象失败也判 FAIL；与
 *                  -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-tex、
 *                  -gfx、-draw、-qry、-gts、-gsh、-ebar、-sm6、-present、-dflip 互斥；
 *                  不建窗口、不出可见画面。
 *   -mesh         网格与放大着色器：在每个目标适配器上建一次 11_0 设备，先打一行网格着色
 *                  的能力（MeshShaderTier、MeshShaderPipelineStatsSupported、
 *                  MSPrimitivesPipelineStatisticIncludesCulledPrimitives），再经管线状态流建
 *                  网格管线、用 DispatchMesh 画在 64×64 的离屏目标上、读回逐像素比对：能力
 *                  读数、单组画方块、4×2×3 个组各画一格、每图元颜色与 SV_PrimitiveID、
 *                  SV_CullPrimitive 剔除、放大段经 payload 派生网格组、间接绘制（直接与根常量两条命令）、网格管线统计、视图实例化与谓词各一项，共十二项（子测试与输出行见
 *                  d3d12probe_mesh.h）；MeshShaderTier 为 0 时每项打 SKIP reason=mesh_tier_0；
 *                  与其余任一组互斥；不建窗口、不出可见画面。
 *   -present      交换链与呈现：在每个目标适配器上建一次 11_0 设备，开一个 256×256 的
 *                  置顶无边框窗口（左上角在屏幕 (64,64)，窗口类的背景刷 RGB(64,64,64)），
 *                  打印 DXGI 工厂、撕裂支持与输出的叠加回答，建四种格式、两种翻页模型、
 *                  2 与 3 个缓冲的交换链并打印每个缓冲，做不呈现的 ResizeBuffers；再每帧
 *                  整清底色、在 y=112 清一个移动的 32×32 方块并 Present，核对屏幕上的
 *                  颜色、同步间隔、撕裂、呈现中改尺寸与 50 次建拆的句柄数（子测试与输出行
 *                  见 d3d12probe_present.h）；底色在整组运行期间不变；与 -device、-devloop、
 *                  -mem、-pso、-queue、-bind、-cmd、-compute、-tex、-gfx、-draw、-gsh、-qry、-gts、-ebar、-dflip 互斥；
 *   -etw          分配日志的采集对象：在每个目标适配器上按 11_0 建一次设备，建一个
 *                  262144 字节、对齐 65536 的缓冲堆，偏移 0 与 65536 各放一个 65536 字节
 *                  的缓冲，再建两个 65536 字节的提交缓冲、一张 256×256 的提交纹理、一个
 *                  1024 项的着色器可见描述符堆与一个 16 项的时间戳查询堆，每个对象打印一行
 *                  D12P-ETW obj 行（大小取分配信息，地址取 GPU 地址）；等 2000 ms 之后
 *                  释放一个放置缓冲，再等 -hold 毫秒（缺省 10000，0 不等），最后释放全部
 *                  对象；再在一个直接命令列表与直接队列上各调一遍 BeginEvent、SetMarker
 *                  与 EndEvent，列表的两次标记之间录一次 256 字节的拷贝并执行、等栅栏
 *                  （子测试与输出行见 d3d12probe_etw.h）；适配器最高只到核心级或给了
 *                  -core 时整组打 SKIP 并写 reason=core_level；不开窗口，不画任何东西；
 *                  与其余任一组互斥；
 *   -hold <ms>     -etw 的保持时长：释放第一个放置缓冲之后再把其余对象留这么久
 *                  （0～600000，缺省 10000）；整组的看门狗按目标适配器数 n 取
 *                  max(60000, n × (2000 + hold) + 30000) 毫秒；不给 -etw 时按参数错误处理；
 *   -tools        抓帧与回放的工具接口：在每个目标适配器上按 11_0 建一次设备，只记录
 *                  D3D12_FEATURE_D3D12_OPTIONS20 的 RecreateAtTier、APPLICATION_SPECIFIC_
 *                  DRIVER_STATE 的回答、四个工具接口的 hr、提交缓冲 GetAllocation 的范围
 *                  与应用特定驱动状态的数据块；能力报支持应用特定驱动状态时核对数据块的
 *                  匹配标识与状态，并起三个子进程（内部参数 -toolschild）在建设备之前
 *                  交回数据块，核对新设备上的状态；RecreateAtTier 为 1 时再经
 *                  ID3D12DeviceFactory 与 ID3D12Tools1::ReserveGPUVARangesAtCreate 建第二台
 *                  设备，在同一地址上建同样的缓冲（要开发者模式，为 0 时打 SKIP）。适配器
 *                  最高只到核心级或给了 -core 时整组打 SKIP 并写 reason=core_level；不开
 *                  窗口，不画任何东西（子测试与输出行见 d3d12probe_tools.h）；与其余任
 *                  一组互斥；
 *   -handletypes  句柄类型表：不建设备、不开窗口，按类型统计本进程当前打开的句柄，
 *                  写一行 "D12P-HANDLES <类型>=<个数> …" 与末行 RESULT pass=1 fail=0 exit=0 skip=0
 *                  （统计做法见 d3d12probe_present.h）；
 *   -dflip        直接翻转的候选画面：开一个铺满主显示器的置顶无边框窗口（-size <n> 时
 *                  改为居中的 n×n 窗口，供电脑上自测），在第一个目标适配器上建一次 11_0
 *                  设备，建 FLIP_DISCARD、3 个缓冲、B8G8R8A8_UNORM 的交换链，每帧整清
 *                  深灰底色、在屏幕中线上清一个每帧右移 4 像素的 48×48 绿色方块并
 *                  Present(1, 0)，缺省跑 20 秒（-seconds <n>）；每秒打印
 *                  IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode、
 *                  PresentCount 与 Present 的 hr，不判直接翻转（子测试与输出行见
 *                  d3d12probe_present.h）；与 -device、-devloop、-mem、-pso、-queue、
 *                  -bind、-cmd、-compute、-tex、-gfx、-draw、-gsh、-qry、-gts、-present、-ebar 互斥；
 *   -seconds <n>   -dflip 的运行时长（秒，1-3600，缺省 20）；
 *   -size <n>      -dflip 的窗口边长（像素，64-4096）；不给时窗口铺满主显示器；
 *   -share         跨进程共享：在每个目标适配器上建一次 11_0 设备，先打印三项能力
 *                  （D3D12_FEATURE_D3D12_OPTIONS 的 CrossNodeSharingTier 与
 *                  CrossAdapterRowMajorTextureSupported、D3D12_FEATURE_D3D12_OPTIONS4 的
 *                  SharedResourceCompatibilityTier；只打印、不判取值），再测堆、缓冲与纹理
 *                  经 NT 句柄跨进程打开：父进程建对象、经上传堆写图样、等队列完成、
 *                  CreateSharedHandle（可继承的 NT 句柄）之后起子进程（内部参数
 *                  -sharechild），子进程按同一 LUID 适配器自建 11_0 设备与直接队列、
 *                  OpenSharedHandle、读回逐字节比对（R16G16B16A16_FLOAT 也是逐字节，即按
 *                  位），退出码交回结果；父进程等子进程退出（限时 -t 的毫秒数）之后才关
 *                  句柄、释放对象。十二个子测试：share_caps（能力三项）、share_heap（共享堆上的
 *                  两个放置缓冲）、share_buffer（提交缓冲）、share_tex_rt、share_tex_uav、
 *                  share_tex_mips（三张提交纹理）、share_tex_fmt（三种格式的 64×64，各起
 *                  一次子进程）、share_tex_ds（D32_FLOAT、D16_UNORM、D24_UNORM_S8_UINT 与
 *                  D32_FLOAT_S8X24_UINT 的 64×64 深度模板纹理，隔一张起一次子进程，父进程按
 *                  深度 0.5、模板 3 清；子进程打开后逐平面读回，再在自己的设备上清成深度
 *                  0.25、模板 5，父进程读回核对——两侧读写同一份内容）与
 *                  share_tex_1d、share_tex_3d 与 share_tex_msaa（一维、三维与 4 倍采样的共享纹理，各起一次子进程）与
 *                  share_cross_adapter（跨适配器堆、缓冲与行主序纹理四步
 *                  只打 hr，不判、计入 pass）（子测试与输出行见 d3d12probe_share.h）；
 *                  适配器最高只到核心级或给了 -core 时整组 SKIP reason=core_level；不开
 *                  窗口、不画任何东西；与 -device、-devloop、-mem、-pso、-queue、-bind、
 *                  -cmd、-compute、-hang、-tex、-gfx、-draw、-qry、-gts、-gsh、-ebar、-sm6、
 *                  -present、-dflip、-cache 与视频组互斥；
 *   -sharefence    共享栅栏：在每个目标适配器上建一次 11_0 设备，测共享栅栏的互发互等。
 *                  fence_child 测 D3D12 的共享栅栏跨进程：两轮各建一个共享栅栏（初值 0）
 *                  与共享提交缓冲，取两个可继承的 NT 句柄起子进程（内部参数
 *                  -sharefencechild），子进程打开后在自己的队列上 Wait(1)、录一条把图样
 *                  写进共享缓冲的拷贝、Signal(2)；父进程发 1（cpu 轮经 CPU 侧的
 *                  ID3D12Fence::Signal，queue 轮经 ID3D12CommandQueue::Signal），等栅栏
 *                  到 2 后把共享缓冲拷进回读堆按种子比对，两轮都过才 PASS。
 *                  fence_11_to_12 与 fence_12_to_11 测 D3D11 与 D3D12 互开栅栏：D3D11
 *                  侧经 LoadLibraryA("d3d11.dll") 在同一 LUID 适配器上建设备，QI 到
 *                  ID3D11Device5 与 ID3D11DeviceContext4；11_to_12 是 D3D11 建共享栅栏、
 *                  D3D12 打开，12_to_11 是 D3D12 建共享栅栏（OpenSharedFence 打开）。
 *                  等待方先在自己的队列或上下文里排 Wait(1) 与一条拷贝，发信号的一方发
 *                  1 之前等 300 毫秒：等待之后的拷贝不得已完成（判法照 clinterop 的
 *                  extsema 第四遍），发 1 之后拷贝须在 5 秒内完成且读回与图样一致；
 *                  d3d11.dll 取不到、D3D11 设备建不出或取不到两代接口时这两项打 SKIP
 *                  与 reason=no_d3d11_fence。fence_cross_adapter 建一次带
 *                  SHARED_CROSS_ADAPTER 的栅栏，只记录 hr、恒 PASS（子测试与输出行见
 *                  d3d12probe_sharefence.h）；适配器最高只到核心级或给了 -core 时整组
 *                  SKIP reason=core_level；不开窗口、不画任何东西；与 -device、
 *                  -devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-hang、-tex、
 *                  -gfx、-draw、-qry、-gts、-gsh、-ebar、-sm6、-present、-dflip、-cache、
 *                  -share 与视频组互斥；
 *   -on12          D3D11On12：在每个目标适配器上建一次 11_0 设备与直接队列，经
 *                  D3D11On12CreateDevice（运行时经 LoadLibraryA("d3d11.dll") 取）建 D3D11
 *                  设备，测清屏读回、包装 D3D12 纹理、DXBC 着色器的绘制与计算、事件与
 *                  时间戳查询：on12_device（功能等级 11_0 与线程查询）、on12_clear
 *                  （256×256 清成 (0.2,0.4,0.6,1.0) 后每个像素 51,102,153,255）、
 *                  on12_wrapped（D3D12 建的 64×64 纹理经 CreateWrappedResource 包成 D3D11
 *                  渲染目标，清除后由 D3D12 拷回读）、on12_draw（DXBC 画一个覆盖中心的
 *                  三角形，读中心与角像素）、on12_compute（DXBC 写 256 个 uint 的
 *                  3*i+1，判总和 98176）与 on12_query（事件与时间戳不连续查询 5 秒内完成）；
 *                  前一项失败时后面的项 SKIP reason=<前一项名>；适配器最高只到核心级或给了
 *                  -core 时整组 SKIP reason=core_level；不开窗口、不画到屏幕（子测试与输出
 *                  行见 d3d12probe_on12.h）；与 -device、-devloop、-mem、-pso、-queue、-bind、
 *                  -cmd、-compute、-hang、-tex、-gfx、-draw、-qry、-indir、-pred、-istat、
 *                  -input、-gts、-gsh、-ebar、-sm6、-present、-dflip、-cache、-share、
 *                  -sharefence 与视频组互斥；
 *   -t <ms>        -share 与 -sharefence 子进程的收割限时（1000-600000，缺省 60000）；
 *                  两者都不给时按参数错误处理；
 *   -vcaps         D3D12 视频能力：在每个硬件适配器上建一次设备（先 11_0，建不成再 1_0_CORE），
 *                  QI ID3D12VideoDevice，跑 vcaps_device、vcaps_area、vcaps_decode、
 *                  vcaps_process、vcaps_misc、vcaps_encode_h264、vcaps_encode_hevc、vcaps_repeat
 *                  八项（只调 CheckFeatureSupport 与 QueryInterface，另建一张视频编码命令列表；
 *                  编码两项按 mesa 的编码能力查询次序查，vcaps_repeat 把编码的查询序列各连查
 *                  35 次；子测试与输出行见 d3d12probe_vcaps.h）；
 *   -vres          D3D12 视频的平面格式资源：设备与 -vcaps 相同，跑 vres_create（NV12 与 P010
 *                  各三种尺寸，打印分配信息与全部子资源的足迹）、vres_copy（按足迹填图样，
 *                  在直接队列上传进纹理的每一层再拷回）、vres_cpu（WRITE_BACK、L0 的自定义堆
 *                  上用 WriteToSubresource 与 ReadFromSubresource 读写两个平面）、vres_views
 *                  （平面 SRV 加一份计算着色器，比对八个固定坐标）与 vres_refonly（解码与编码
 *                  参考专用的纹理，打印 hr）五项（子测试与输出行见 d3d12probe_vres.h）；
 *   -vdec          D3D12 视频解码：设备与 -vcaps 相同，按 vdecprobe 的内置码流解 vdec_h264、
 *                  vdec_hevc、vdec_hevc10、vdec_vp9、vdec_vp9p2、vdec_av1、vdec_av1_10bit、
 *                  vdec_offset 八项，每帧解进纹理数组里与 DXVA 表面号相同的那一层，读回与向量的
 *                  CRC32（AV1 为 MD5）比（子测试与输出行见 d3d12probe_vdec.h）；
 *   -vhist         D3D12 的解码直方图与解码时转换：vhist_caps（类 18 对 H.264 NV12
 *                  与 HEVC Main10 P010 的分量、分箱与计数位深，类 3 对 H.264
 *                  NV12 → NV12 的支持、缩放范围与偶数尺寸位，DECODE_SUPPORT 的
 *                  配置位）、vhist_h264 与 vhist_hevc10（第一段 H.264 baseline
 *                  320×240 与 HEVC Main10 每帧 Y、U、V 三个分量的直方图，读回与
 *                  CPU 按同一幅原生输出算的直方图逐箱比）、vhist_conv（第一段
 *                  H.264 每帧开解码转换，输出宽高各一半，与 CPU 对原生输出的
 *                  2×2 平均比；子测试与输出行见
 *                  d3d12probe_vhist.h）；全部离屏；
 *   -vdeclegacy    D3D12 视频的旧格式解码：设备与 -vcaps 相同，解 vdecprobe 内置的 MPEG-2、
 *                  MPEG-1、MPEG-1/2、MPEG-4 Part 2 Simple/Advanced Simple 九次运行与 VP8 十八段
 *                  （每段一项），MPEG 的帧与参照解码器比块样本和的容差、VP8 的显示帧与 libvpx 的
 *                  MD5 比，按节点元数据判六个旧格式 profile 报没报，读一次 0xE08 判 VDPU121 的
 *                  作业计数（子测试与输出行见 d3d12probe_vleg.h）；
 *   -vdecjpeg      D3D12 视频的 JPEG 解码：设备与 -vcaps 相同，解十张内置图、一张经 JPEG_VLD_420、
 *                  一张 4:2:2 以 YUY2 输出（每张一项），读回对 WIC 的平面参照比亮度与色度的 PSNR
 *                  （灰度图另核色度全为 0x80），按节点元数据判六个 JPEG profile 报没报，读一次
 *                  0xE08 判 rkjpegd 的作业计数（子测试与输出行见 d3d12probe_vleg.h）；
 *   -venc          D3D12 视频编码：设备与 -vcaps 相同，编 venc_h264_cqp、venc_h264_cbr、
 *                  venc_hevc_cqp、venc_hevc_cbr、venc_nonref、venc_h264_qpmap、venc_hevc_qpmap、
 *                  venc_h264_absmap、venc_stats_h264、venc_stats_hevc 十项（宿主写参数集，一条编码
 *                  队列录 EncodeFrame、另一条等它解析元数据），码流在同一适配器上按 -vdec 的解码路径
 *                  解码，逐帧读回与源图样比 PSNR（子测试与输出行见 d3d12probe_venc.h）；
 *   -vproc         D3D12 视频处理：设备与 -vcaps 相同，跑 vproc_nv12_bgra_601、vproc_nv12_bgra_709、
 *                  vproc_full_range、vproc_scale、vproc_rotate_mirror、vproc_rect_bg、vproc_p010_in、
 *                  vproc_yuy2_in、vproc_ayuv_in、vproc_rgb_in、vproc_nv12_out、vproc_alpha_blend、
 *                  vproc_bob、vproc_procamp、vproc_deint_custom、vproc_deint_custom_order 十六项（前十四项
 *                  将 8×8 平坦块图样经 ProcessFrames1 处理，读回后逐块中心与 CPU 参照比；后两项离屏测
 *                  CUSTOM 去隔行与参考帧；子测试与输出行见 d3d12probe_vproc.h）；
 *   -vlut          D3D12 视频处理的一维、三维查找表：设备与 -vcaps 相同，跑 vlut_runtime（运行时
 *                  有没有 ID3D12VideoDevice5 与 ID3D12VideoProcessCommandList5，行末写所用运行时的
 *                  core= 与 sdk=；d3d12probe-agility.exe 或给了 -agility 而实际装载的是系统运行时
 *                  时判 agility_core_not_loaded）、vlut_caps（类 53 对
 *                  两组 CUSTOM 输入的 0x7/1024/0x3/0xF）、vlut_rgb（64×64 渐变经单位阵 CSC、
 *                  (i/1023)^2.2 的一维表与 17³ 的三维表，三线性与四面体各一次，与 CPU 参照
 *                  每通道差不超过 2）与 vlut_yuv（NV12 常值经两张单位映射的表，通道按
 *                  R = V、G = U、B = Y，输出 (192, 64, 128)，每通道差不超过 1）四项（子测试与输出行
 *                  见 d3d12probe_vlut.h）；全部离屏；
 *   -vaux          D3D12 视频的队列与辅助命令：设备与 -vcaps 相同，跑 vaux_queue、vaux_wbi、
 *                  vaux_timestamp、vaux_decode_stats、vaux_resolve、vaux_predication 六项（三类视频
 *                  队列的执行与栅栏、WriteBufferImmediate、时间戳与解码统计查询、查询解析、SetPredication；
 *                  子测试与输出行见 d3d12probe_vaux.h）；
 *   -vpure         D3D12 视频组的纯逻辑核对：不建设备，按固定输入核对 d3d12probe_vpure.h 的
 *                  函数（vpure_own_adapter、vpure_expect、vpure_luid、vpure_decode_plan、
 *                  vpure_vcaps_seen、vpure_level、vpure_encode_caps、vpure_subresource、vpure_crc_layout、
 *                  vpure_h264_plan、vpure_psnr_floor、vpure_cbr_window、vpure_headers、
 *                  vpure_metadata、vpure_vp_reference、vpure_vp_alpha、vpure_stats_layout、vpure_h264_bad、
 *                  vpure_ts_window、
 *                  vpure_arch_iocoherent、vpure_vconf_readback、vpure_vconf_guard、vpure_vconf_profile，
 *                  共二十三项）；
 *                  -vcaps、-vres、-vdec、-vhist、-vdeclegacy、-vdecjpeg、-venc、-vproc、-vlut、-vaux 与
 *                  -vpure 可以同时给出，按 -vcaps、-vres、-vdec、-vhist、-vdeclegacy、-vdecjpeg、-venc、
 *                  -vproc、-vlut、-vaux、-vpure 的次序运行，
 *                  每组之前一行 INFO group <开关>；与上面各组开关、-warp、-core 互斥；不建窗口、
 *                  不绘制；
 *   -via d3d12     <格式组> -file <码流> -via d3d12 [-md5 <逐帧清单>] [-md5all <整段摘要>]
 *                  [-obu annexb|section5] [-save <目录>]：一段磁盘上的一致性码流（格式组 -h264、-hevc、
 *                  -vp9、-av1 恰好一个）经 ID3D12VideoDecodeCommandList::DecodeFrame 解码、读回输出，
 *                  与 vdecprobe 的直通方式同一口径算 MD5，写一行 CONF（帧循环是 vdecprobe 的
 *                  vdecprobe_confrun.h，后端见 d3d12probe_vconf.h）；缺省取第一个本驱动的适配器，
 *                  -Luid 选别的显卡；与其余各组、-warp、-core、-expect-* 互斥，-file、格式组、-md5、
 *                  -md5all、-obu、-save 只与 -via 同用；不建窗口、不绘制；
 *   -Luid <高>:<低> 视频组、-fl、-etw 与 -via d3d12 只测这个 LUID 的适配器（十六进制，带不带 0x 都收；
 *                  写法同 -caps 的 D12P-ADAPTER 行）；要与 -fl、-etw、-via d3d12 或一个访问 GPU 的视频组同给；
 *   -expect-h264、-expect-hevc、-expect-av1、-expect-h264e、-expect-hevce <on|off>
 *                  本驱动的视频开关（H.264、HEVC、AV1 解码，H.264、HEVC 编码）应有的状态，
 *                  只在本驱动的适配器上起作用：给了时按它判该格式报没报，不给时只核报出的
 *                  格式；要与一个访问 GPU 的视频组同给；
 *   -debuglayer    -sm6、-omm 与访问 GPU 的视频组建设备之前打开 D3D12 调试层；每个子项结束时
 *                  把设备信息队列里的消息逐条打 D12P-DBG <严重级> <ID> <文字>（严重级是
 *                  D3D12_MESSAGE_SEVERITY 的数值）并清空队列；换设备之前也排空一次。运行时
 *                  在交给驱动之前拒绝的调用，原因只出现在这些行里。没有调试层运行时（缺
 *                  d3d12SDKLayers.dll）打一行说明继续运行；要与 -sm6、-omm 或一个访问 GPU
 *                  的视频组同给，与其余组同给时按参数错误处理；
 *   -warp          与 -caps 相同，只测 WARP 适配器（IDXGIFactory4::EnumWarpAdapter），
 *                  电脑上的自测；DXCore 建设备的调用只落在 LUID 与 WARP 相同的适配器上；
 *                  与 -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-tex、
 *                  -gfx、-draw、-gsh、-qry、-gts、-ebar、-tile、-present、-sm6、-share、-sharefence
 *                  或 -dflip 同用时只测 WARP 适配器；
 *   -core          把每个适配器都按最高只到核心级处理：各组选核心级的写法（原始与
 *                  结构化缓冲视图代替类型化视图、放置缓冲用上传堆）。用于在电脑上运行
 *                  这些写法；运行时不因这个开关拒绝任何调用；-gfx、-draw、-gsh、-qry、-gts、
 *                  -ebar、-tile、-present、-share、-sharefence 与 -dflip 整组打 SKIP；
 *   -only <名字,…> 只运行列出的子测试（TEST 行的名字，逗号分隔），只与 -rtp、-rtas、-rq 或 -venc
 *                  其中之一同用。光追三组的能力项（rtp_caps、rtas_caps、rq_caps）与组的准备总是运行；
 *                  被选项依赖的前一项一并运行（-rtp 的派发各项依赖 rtp_so），同一个函数判的几项一起
 *                  运行（例如 rtp_cfg1_none、_tri、_proc 三项；rtp_ei_* 五项）；-venc 各项彼此独立，
 *                  只运行选中的项。其余各项打 TEST <名字> SKIP a<n> reason=not_selected。名字不是该组的
 *                  子测试时按参数错误处理；
 *   -adapter first|<high>:<low>  只把一个适配器放进适配器表：first 取 DXGI 枚举次序里第一个硬件
 *                  （非软件）适配器，<high>:<low> 取 LUID 相同的那一个（十六进制）。枚举之后打
 *                  D12P-ADAPTER-PICK 一行写出选法与放弃的个数；与 -warp 同给时按参数错误处理；
 *   -coldcache     每个适配器第一次建出设备后调一次 ID3D12Device9::ShaderCacheControl，把运行时替
 *                  驱动保管的着色器缓存（D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER）清空，
 *                  打 D12P-COLDCACHE 一行写出两次调用的返回值；清空失败不算子测试失败，读者按驱动日志的
 *                  shader cache summary 行里 lookups 是否等于 misses 判断这一次是不是冷缓存；
 *   -fresh         -rtp 的每个子测试都自己建状态对象，不取同一次运行里描述相同的那一份（见
 *                  d3d12probe_rtp.h 的"状态对象缓存"）；
 *   -h             用法与画面说明。
 *
 * 末行：RESULT pass=<通过数> fail=<失败数> exit=<退出码> skip=<SKIP 行数>。skip 是本进程打出的
 * TEST <名字> SKIP 行的条数（不论经哪个函数打出），写在 exit 之后：判据与上板工具里大量写法按
 * "fail=0 exit=0" 相接来认这一行，放在 fail 与 exit 之间会让它们全部认不出。
 *
 * 判据：enum_dxgi、enum_dxcore、kmt_umdname、create 四项（-caps）、device_loop（-device）、
 * devloop（-devloop）、-mem 的八个子测试（mem_heap、mem_alloc_info、mem_gva、
 * mem_upload、mem_readback、mem_placed、mem_resident、mem_budget）、-pso 的
 * pso_empty、pso_rsig、pso_root、pso_tables、pso_counter、pso_limits、pso_wave、
 * pso_int64（pso_loop 只打印，不判定；OPTIONS1 的 Int64ShaderOps 为 0 时
 * pso_int64 打 SKIP，不判定；pso_tables 的无界 SRV 范围一份在资源绑定层级 1 上期望
 * CreateRootSignature 拒绝），-queue 的七个子测试（que_create、que_fence_cpu、
 * que_order、que_ts、que_prio、que_resident、que_loop），-bind 的 bind_heaps、
 * bind_handles、bind_views、bind_copy、bind_resident（bind_loop 只打印，不判定；
 * 超限与着色器可见的 RTV、DSV 只打印 hr；适配器最高只到核心级时采样器、RTV 与 DSV
 * 堆只打印 hr），-cmd 的八个子测试（cmd_alloc、
 * cmd_copy、cmd_wbi、cmd_barrier、cmd_ts、cmd_ts_unwritten、cmd_reuse、cmd_loop；cmd_wbi 只在
 * CreateCommandList 取不到 ID3D12GraphicsCommandList2 时打 SKIP；cmd_ts 复制队列的
 * 一轮在 CopyQueueTimestampQueriesSupported 为假时打 SKIP，不判定），-compute
 * 的八个子测试（compute_root、compute_table、compute_counter、compute_queues、
 * compute_clear、compute_indirect、compute_e2e、compute_loop；适配器最高只到核心级时
 * compute_table 的类型化一轮与 compute_clear 的三种类型化格式不做，明细行写 SKIP
 * judged=0 reason=core_level，其余照常判定；compute_loop 的句柄数与
 * 私有字节数只打印），-sm6 的子测试（sm6_wave_match、sm6_wave_multiprefix、
 * sm6_fp16、sm6_denorm、sm6_dot4add、sm6_int64_atomic、sm6_wavesize16，以及 6.6～6.9
 * 的各项：绑定层级 3 的三项 bt3_unpopulated、bt3_heap_srv_uav、bt3_heap_sampler 与
 * 6.9 的两项 sm69_isspecial_f16、sm69_long_vector8；最高着色器模型
 * 低于该项的档位时打 SKIP 并写 reason=shader_model need= have=，不判定，绑定层级低于 3 时
 * bt3_* 三项打 SKIP 并写 reason=binding_tier tier=；
 * sm6_wavesize16 声明的波宽不在设备报出的波宽区间内时打 SKIP 并写
 * reason=wave_size need=16 lanes=min..max，不判定），-tex 的
 * tex_fmt、tex_alloc、tex_create、tex_placed、
 * tex_msaa、tex_cpu 与 tex_cpu_shapes（架构不是 UMA 时打 SKIP）、tex_loop（只打印，
 * 不判定）、tex_views、tex_sampler（整数边框色在着色器模型低于 6.7 时打 SKIP，不判定）
 * 与 tex_minlod（架构不是 UMA 时打 SKIP）
 * （最高功能等级低于 11_0 时打 SKIP，不判定），以及 -gfx 的 gfx_internal、gfx_vs_ps、
 * gfx_input、gfx_states、gfx_reject 与 gfx_loop（适配器最高只到核心级时整组打 SKIP 并写
 * reason=core_level，不判定；gfx_reject 的返回码按适配器比对，见
 * docs\d3d12\testing\probe-graphics\README.md），-draw 的 draw_clear、draw_tri、
 * draw_slots、draw_index、draw_inst、draw_dyn、draw_depth、draw_stencil、draw_root、
 * draw_tcopy、draw_rcopy、draw_bundle_create 与 draw_loop（适配器最高只到核心级时整组打 SKIP 并写
 * reason=core_level，不判定；每个子测试的像素比对每通道容差 1；draw_bundle_create 在
 * 不是 WARP 的适配器上只打印、不计入 pass 与 fail），-qry 的 qry_occ、qry_binary、
 * qry_span 与 qry_stats（适配器最高只到核心级时整组打 SKIP 并写 reason=core_level，不判定；
 * 遮挡查询堆建不成时打 SKIP 并写 reason=query_heap，不判定；露出上半的计数在 WARP 上须
 * 恰为 2048，qry_span 的计数在 WARP 与本驱动上都须恰为 2048），-gts 的 gts_gs、gts_vp、
 * gts_vp_vs 与 gts_clip（适配器最高只到核心级时整组打 SKIP 并写 reason=core_level，不判定；
 * 带几何段的两项在本驱动上建不成时打 SKIP 并写 reason=gs_pso，不判定；gts_vp_vs 在设备的
 * 1006 不报 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation
 * 时打 SKIP 并写 reason=vp_rt_index_cap，不判定；报了这一位而建不成管线状态时在 WARP 与
 * 硬件适配器上都判失败；每个子测试的像素比对每通道容差 1），-gts 的细分七项
 * gts_tess_quad、gts_tess_points、gts_tess_lines、gts_tess_winding、gts_tess_primid、
 * gts_tess_gs 与 gts_tess_vp（核心级与 -core 的整组 SKIP 同上；七个细分项在本驱动上建
 * 外壳、域着色器或带细分的管线状态失败时打 SKIP 并写 reason=tess_pso（gts_tess_gs 写
 * reason=tess_gs_pso），不判定；gts_tess_vp 在设备的 1006 不报视口号一位时打 SKIP 并写
 * reason=vp_rt_index_cap，不判定；gts_tess_lines 在 WARP 上整项打 SKIP 并写
 * reason=warp_isoline（WARP 的等值线细分不产出图元），不判定；WARP 上建对象失败一律判
 * 失败），-gts 的细分另七项 gts_tess_spacing、gts_tess_cull、gts_tess_cp、gts_tess_stats、
 * gts_tess_fxc、gts_tess_indirect 与 gts_tess_queues（核心级与 -core 的整组 SKIP 同上；
 * 建外壳、域着色器或带细分的管线状态失败时打 SKIP 并写 reason=tess_pso，不判定；
 * gts_tess_stats 的统计查询堆建不成时打 SKIP 并写 reason=query_heap，gts_tess_indirect
 * 的命令签名或参数缓冲建不成时打 SKIP 并写 reason=indirect_draw，均不判定；WARP 上建
 * 对象失败一律判失败；gts_tess_spacing、gts_tess_cull 与 gts_tess_cp 经域段可见的根 UAV
 * 读写，判域点的个数与 16 位定点取值、剔除的计数与补丁常量的和，像素不判；gts_tess_stats
 * 判外壳、域与裁剪的统计计数；gts_tess_fxc
 * 的判据与 gts_tess_quad 相同，明细行写容器的程序块版本；gts_tess_indirect 判两次
 * ExecuteIndirect 的读回与直接绘制相同；gts_tess_queues 判 20 遍里线框覆盖的像素数与
 * 第一遍相同；gts_tess_spacing 在 WARP 上判据不符时整项打 SKIP 并写 reason=warp_isoline
 * （WARP 的等值线因子互换缺陷，实测值写进 stage= 行），不判定，其余适配器照判据完整
 * 判定），-gts 的流输出六项 gts_so_vs、gts_so_gs、gts_so_append、gts_so_stats、
 * gts_so_norast 与 gts_so_ds（核心级与 -core 的整组 SKIP 同上；逐字比对流输出缓冲与填充
 * 大小，判 3 × 24、2 × 16 加 2 × 8、360、48 字节的期望值与填充大小 72、32 与 16、360、
 * 72、48；gts_so_append 与 gts_so_stats 另判流输出统计查询的数出来与需要的图元数
 * （2、2 与 0）；
 * gts_so_norast 另判渲染目标的 4096 个像素全黑；gts_so_gs 与 gts_so_stats 在本驱动上建
 * 几何段或带几何段的管线状态失败时打 SKIP 并写 reason=gs_pso，gts_so_ds 建外壳、域或带
 * 细分的管线状态失败时打 SKIP 并写 reason=ds_pso，均不判定；其余各项建对象失败一律判
 * 失败；WARP 上建对象失败也判失败），-gsh 的十三个子测试（适配器最高只到
 * 核心级或架构不是 UMA 时整组打 SKIP，不判定；gsh_reject 与 gsh_dxbc 的观察项按适配器比对
 * 返回码），-ebar 的 buffer_uav_to_srv、global_uav、texture_rt_to_srv、subresource_range、
 * aliased_discard、aliased_discard_compute 与 aliased_discard_copy（设备不报增强屏障、取不到 ID3D12GraphicsCommandList7 或
 * ID3D12Device10 时整组打 SKIP，不判定；适配器最高只到核心级时整组打 SKIP 并写
 * reason=core_level；资源堆层级不是 2 时 aliased_discard、aliased_discard_compute 与
 * aliased_discard_copy 打 SKIP reason=heap_tier1），-tile 的 tile_caps、tile_create_buffer、
 * tile_create_tex_a、tile_create_tex_c、tile_create_tex_d、tile_create_tex_e、tile_map_rw、
 * tile_map_two_heaps 与 tile_copy_mappings（适配器最高只到核心级或给了 -core 时整组打 SKIP
 * 并写 reason=core_level；TiledResourcesTier 为 0 时除 tile_caps 外其余打 SKIP 并写
 * reason=tier），-x12 的二十项（适配器最高只到核心级
 * 或给了 -core 时整组打 SKIP 并写 reason=core_level；显式通道的八项在 RenderPassesValid
 * 为 0 时打 SKIP 并写 reason=render_passes_valid，渲染通道的层级为 0 时照常运行（由
 * 运行时换算），rpass_resolve_rect 另在可编程采样位置层级低于 1 时打 SKIP 并写
 * reason=ProgrammableSamplePositionsTier=<值>；rpass_discard 让像素着色器读正在写的渲染
 * 目标，是 D3D12 不允许的用法，电脑上 WARP 与本机的 NVIDIA 适配器上进程崩在这一项，WARP
 * 上打 SKIP 并写 reason=warp_rt_self_read，电脑上 -x12 只带 -warp 运行，开发板上它的结果
 * 不作为驱动合规与否的依据；
 * opt_stencil_fb、opt_depth_bias、opt_bundle 与 opt_strip_cut 各在自己的能力位为 0 时
 * 打 SKIP；vinst_ 八项在 ViewInstancingTier 为 0 时打 SKIP；所需接口取不到时同样打
 * SKIP 并写原因。二十项里每一项都给出结果：不运行的打一行 SKIP，其余路径恰好打一行
 * TEST，建对象失败也判 FAIL 并写出对象与返回值；子测试返回时一行判定都没有，运行器
 * 打 TEST <测试名> FAIL reason=no_result 并计入 fail），
 * -present 的 present_create、
 * present_resize0、present_frames、present_formats、present_interval、present_tearing、
 * present_resize 与 present_loop（present_factory 只打印，不判定；present_tearing 在没有
 * 撕裂支持时打 SKIP；present_interval 取不到刷新周期时打 SKIP；整组 SKIP 的规则与 -draw
 * 相同），以及 -dflip 的 dflip_run（只判交换链建出与每帧 Present(1, 0) 返回 S_OK，媒体帧
 * 统计只打印；整组 SKIP 的规则与 -draw 相同），-share 的九个子测试（share_caps、share_heap、
 * share_buffer、share_tex_rt、share_tex_uav、share_tex_mips、share_tex_fmt、share_tex_ds 与
 * share_cross_adapter；share_caps 只判两项能力查询成功，share_cross_adapter 只记录四步的
 * hr、恒 PASS 不判，其余七项判父进程的建对象、写图样与取句柄各步和子进程的读回比对
 * （share_tex_ds 另判打开的结果是否符合期望，见 d3d12probe_share.h），
 * 子进程的限时见 -t；整组 SKIP 的规则与 -draw 相同），-sharefence 的四个子测试
 * （fence_child、fence_11_to_12、fence_12_to_11 与 fence_cross_adapter；fence_child 判
 * cpu 与 queue 两轮的建栅栏、取句柄、发 1、栅栏到 2 与读回比对，互开两项判等待之后的
 * 拷贝在发信号前 300 毫秒不完成、发信号之后 5 秒内完成且读回一致，fence_cross_adapter
 * 只记录 hr、恒 PASS；整组 SKIP 的规则与 -draw 相同，互开两项在取不到 D3D11 的栅栏接口
 * 时打 SKIP 与 reason=no_d3d11_fence），-vcaps 的 vcaps_device、vcaps_area、vcaps_decode、
 * vcaps_process、vcaps_misc、vcaps_encode_h264、vcaps_encode_hevc 与 vcaps_repeat（判定分两层：
 * 通用项在所有目标适配器上判，建对象或某一步被拒时
 * 在别家显卡上打 SKIP 并写 reason=<哪一步> hr=；本驱动的取值只在本驱动的适配器上判，别家
 * 显卡上写一行 INFO 并打 SKIP reason=driver_specific_value；适配器取不到 ID3D12VideoDevice 时
 * 整组打 SKIP reason=no_video_device（本驱动的适配器上判 FAIL）；编码区域不支持时编码三项打 SKIP
 * reason=encode_area（本驱动上编码开关给了 off 时判 PASS）；编码查询不收探针的入参时本驱动 FAIL、
 * 别家显卡打 SKIP reason=<查询名>；
 * 见 docs\video\testing\d3d12probe-video\），-vres 的五项（判定的两层同 -vcaps；子资源数与
 * 色度平面的半宽半高、逐字节的拷贝与平面视图的八个坐标在所有适配器上判 FAIL；自定义堆建不成时
 * 打 SKIP reason=custom_heap；参考专用的纹理建不成时打 INFO driver_specific_value 与
 * SKIP reason=driver_specific_value、字段写 hr），-vdec 的八项（判定的两层同 -vcaps；解出的帧与
 * 向量不同在所有适配器上判 FAIL；profile 没有报出时本驱动按 -expect-* 判、别家显卡打 SKIP
 * reason=profile_not_reported；某段的尺寸不受支持时别家显卡只跳过这一段，全部段跳过时打 SKIP
 * reason=decode_support），-vhist 的四项（判定的两层同 -vcaps；能力的读数、直方图的逐箱计数与转换
 * 输出与 CPU 参照的差是本驱动的取值，别家显卡上不符时写一行 INFO 并打 SKIP
 * reason=driver_specific_value；本驱动不报直方图或转换时本驱动 FAIL、别家显卡打 SKIP
 * reason=hist_not_reported 或 reason=conv_not_reported；建对象、录制、执行或读回被拒按"某一步被拒"判），
 * -vdeclegacy 的二十九项与 -vdecjpeg 的十四项（判定的两层同 -vcaps；
 * 解出的帧、图的 PSNR 或色度不符在所有适配器上判 FAIL；profile 报没报按节点元数据判，没有
 * 节点时各项 SKIP、有节点而不报判 FAIL、别家显卡上没有这些 profile 时打 SKIP
 * reason=profile_not_reported；作业计数读不到时打 SKIP reason=video_state_unreadable），
 * -venc 的十项（判定的两层同 -vcaps；编码元数据不符、H.264 的 frame_num
 * 或 POC 与帧计划不同在所有适配器上判 FAIL；codec 没有报出时本驱动按 -expect-h264e、-expect-hevce 判、
 * 别家显卡打 SKIP reason=codec_not_reported；协商不过时本驱动 FAIL、别家显卡打 SKIP
 * reason=encoder_support；解出的帧 PSNR 的下限与 CBR 的码率误差只在本驱动上判；QP 图的五项在
 * ENCODER_SUPPORT1 不报 RATE_CONTROL_DELTA_QP_AVAILABLE 时打 SKIP reason=qpmap_not_reported，其平均
 * QP、第一帧字节数与统计计数只在本驱动上判），-vproc 的十六项（判定的
 * 两层同 -vcaps；前十二项输出与 CPU 参照超差在所有适配器上判 FAIL，vproc_bob、vproc_procamp、
 * vproc_deint_custom 与 vproc_deint_custom_order 四项超差只在本驱动上判 FAIL、别家显卡打 SKIP
 * reason=driver_specific_value；前十四项 PROCESS_SUPPORT 不报所需的格式或能力位时本驱动 FAIL、别家显卡打 SKIP
 * reason=<哪一步>；两项自定义去隔行在 PROCESS_SUPPORT 不报 CUSTOM 时两层都打 SKIP），
 * -vaux 的六项（判定的两层同 -vcaps；时间戳与直接队列
 * 校准的 10 毫秒窗、坏帧的解码统计 Status 不为 0 是本驱动的取值，别家显卡上不符时写一行 INFO 并打 SKIP
 * reason=driver_specific_value；本驱动上 -expect-h264 给了 off 时两项解码统计打 SKIP
 * reason=profile_not_reported），-via d3d12 的一行 CONF（结论与原因同 vdecprobe 的 -via d3d11），以及 -vpure
 * 的二十二项，
 * 见 reference.md、README.md 与 d3d12probe_pso.h、d3d12probe_bind.h、d3d12probe_cmd.h、
 * d3d12probe_compute.h、d3d12probe_tex.h、d3d12probe_gfx.h、d3d12probe_draw.h、
 * d3d12probe_gsh.h、d3d12probe_qry.h、d3d12probe_gts.h、d3d12probe_present.h。
 * -hang 的十六步（dred_settings、device、existing_heaps、wbi_support、open_existing_heap、
 * hang_submit、fence_wait、fence_after_removed、dry_value、removed_reason、breadcrumbs、page_fault、
 * submit_after_removed、release、recover；-remove 时在 dry_value 之后多一步 remove_device）
 * 见 d3d12probe_hang.h：-dry 时 dry_value 判回读值，板上 breadcrumbs 判面包屑停在死循环
 * 派发之前；existing_heaps、wbi_support、open_existing_heap、page_fault 与
 * submit_after_removed 只写 INFO、不计入。
 * 建设备失败是被测结果，不计失败；fail 只计探针自身的错误（枚举接口失败、
 * 内部调用失败）。退出码：0 = fail=0；1 = 有探针自身的错误；2 = 参数错误；
 * 4 = -hang 的看门狗（看门狗写出自己的 RESULT 行之后终止进程）。
 *
 * -mem、-pso、-queue、-bind、-cmd、-compute、-tex 与 -sm6 的子测试都由 d12p_run_group 运行：
 * 每个子测试开始前查 GetDeviceRemovedReason，设备已被移除时写一行
 * D12P-DEV ... device removed by <上一个子测试> reason=0x...，换一台新设备再运行，
 * 一个子测试让设备被移除不影响后面的子测试。换不出设备时这个子测试记失败。
 * -gfx 不能建在 1_0_CORE 上（运行时在核心级设备上拒绝图形对象），因此由
 * d3d12probe_gfx.h 里的 d12p_gfx_run_group 运行：设备建在 11_0 上，换设备的规则相同。
 * -draw、-gsh、-qry、-gts 与 -present 同样由它运行，SKIP 行取本组自己的子测试名；-dflip 只跑第一个目标
 * 适配器（全屏窗口只进入一次、退出一次），自建设备与 SKIP 行的规则与它相同。
 * -cache 也由它运行（设备建在 11_0 上）：离屏建 ID3D12PipelineLibrary，存入计算与图形两份
 * 管线状态，序列化到 %TEMP% 下的固定文件，放完设备再换一台新设备从该文件载入并各跑一轮，
 * 读回与直接建的逐字节比对；每项一行 D12P-CACHE <项> PASS|FAIL。-cache -second 只做载入
 * 那一半，库文件不在时整组 SKIP（reason=no_library）。
 * -share 同样由 d12p_gfx_run_group 运行（设备建在 11_0 上）：跨进程的六个子测试各起一个
 * 子进程（-sharechild），父进程等子进程退出后才释放对象；share_caps 与 share_cross_adapter
 * 不起子进程。
 * -sharefence 同样由它运行：fence_child 的两轮各起一个子进程（-sharefencechild，子进程
 * 打开栅栏与共享缓冲、等 1、写缓冲、信号 2，父进程发 1 与读回之后才收割），两项互开在
 * 本进程内完成，不起子进程。
 * -ebar 由 d3d12probe_ebar.h 里的 d12p_ebar_run_group 运行：设备建在 11_0 上，换设备的
 * 规则同上；整组是否运行先查 OPTIONS12 的增强屏障位与列表 7、设备 10 两个接口，不满足
 * 时整组一行 SKIP。
 * -tile 由 d3d12probe_tile.h 里的 d12p_tile_run_group 运行：设备建在 11_0 上，先运行
 * tile_caps，TiledResourcesTier 为 0 时其余各项打 SKIP；看门狗缺省 60000 ms（-t 改）。
 * -hang 由 d3d12probe_hang.h 里的 d12p_hang_run 运行：每个目标适配器建一次 1_0_CORE 设备，
 * 派发一次死循环之后按超时限时等栅栏；设备移除后不换设备，而是先释放全部对象、再在同一
 * 适配器上新建设备做恢复一步。保护与看门狗也在那份头文件里。
 *
 * 输出写 stdout，按 UTF-8（启动时把控制台代码页切到 65001；输出重定向时
 * 该调用无副作用，字节原样落盘）。
 *
 * 构建：mesa\tests\build-tests.ps1（-Arch arm64 / x64 / x86）。链接
 * dxgi.lib d3d12.lib dxcore.lib gdi32.lib（D3DKMT* 由 gdi32.dll 导出），-present 与
 * -dflip 另链 user32.lib（窗口）与 dwmapi.lib（DwmFlush）。只用
 * Windows SDK 的头，不用 WDK 的头。两处 SDK 头在 C 模式用不了，程序里自带
 * 最小定义，GUID 与虚表顺序逐字取自 SDK 头：
 *   - DXCore：dxcore_interface.h 整段包在 #ifdef __cplusplus 里（C 模式展开为空），
 *     dxcore.h 的 DXCoreCreateAdapterFactory 又带只有 C++ 能过的 template 重载；
 *   - LdrRegisterDllNotification：ntdll 的导出，SDK 头不声明（微软文档
 *     [网页: https://learn.microsoft.com/en-us/windows/win32/devnotes/ldrregisterdllnotification]）。
 */
#include <windows.h>
#include "probe_umd_id.h"
#include <initguid.h> /* 在 SDK 头之前：IID_IDXGIFactory1/4、IID_IDXGIAdapter1、IID_ID3D12Device 的 DEFINE_GUID 在本文件给出定义 */
#include <dxgi.h>
#include <dxgi1_4.h> /* IDXGIFactory4::EnumWarpAdapter（-warp） */
#include <d3d12.h>   /* D3D12CreateDevice 与 CheckFeatureSupport */
#include <d3d12sdklayers.h> /* ID3D12InfoQueue、D3D12_MESSAGE 与 IID_ID3D12InfoQueue（-debuglayer） */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给），与 d3d11probe 相同 */
#endif
#include <d3dkmthk.h> /* D3DKMTOpenAdapterFromLuid / D3DKMTQueryAdapterInfo / D3DKMTCloseAdapter（gdi32 导出） */
#include <psapi.h>    /* K32GetProcessMemoryInfo：-device 建拆循环的私有内存，由 kernel32 导出 */
#include <tlhelp32.h> /* CreateToolhelp32Snapshot：列进程模块（kernel32 导出） */

/* ---- 标准输出按行写出 ------------------------------------------------------
 * 开发板上探针的标准输出与标准错误进同一个管道，驱动的日志行经标准错误即时写出。
 * 标准输出写进管道时 C 运行库整块缓冲，块的边界落在行中间，一行输出被驱动的日志行
 * 拆成两段。C 运行库没有行缓冲（_IOLBF 与整块缓冲相同
 * [网页: https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/setvbuf]）；
 * 设成不缓冲（_IONBF）时，写进管道的标准输出每个字符一次写调用，一行仍可在任意
 * 字符处被拆开（管道不是终端时运行库不给单次调用配临时缓冲
 * [SDK: ucrt 的 _sftbuf.cpp]）。
 * 因此本程序的 printf 都经下面的函数：格式串以换行结尾时刷新一次，一行输出（含分
 * 几次 printf 拼出的行）一次写调用交给系统。main 开头把缓冲区设为
 * D12P_STDOUT_BUF 字节，一行不超过这个长度时中途不会写出。 */
#define D12P_STDOUT_BUF 65536

/* 本进程打出的 SKIP 判定行数，写进末行 RESULT 的 skip=。SKIP 行由几十处直接 printf 打出（d12p_test_skip、
 * d12p_skip_line 与各组自己的写法），在输出的入口按行首数，不逐处改。只在主线程打判定行；看门狗线程只打
 * 进度与 RESULT 行，不改这个数。 */
static int g_skip;

/* 一行判定行是不是 SKIP：格式串以 "TEST " 开头时，把这一行的前一段格式化出来，看名字之后的第一个词。
 * 名字里没有空格（%-12s 只在右侧补空格）；前一段取 96 字节，够放下"TEST "、最长的名字与"SKIP"。 */
static void
d12p_count_skip(const char *fmt, va_list ap)
{
   char head[96];
   const char *p;

   if (strncmp(fmt, "TEST ", 5) != 0)
      return;
   (void)vsnprintf(head, sizeof(head), fmt, ap);
   p = head + 5;
   while (*p == ' ')
      p++;
   while (*p != '\0' && *p != ' ')
      p++;
   while (*p == ' ')
      p++;
   if (strncmp(p, "SKIP", 4) == 0 && (p[4] == ' ' || p[4] == '\n' || p[4] == '\0'))
      g_skip++;
}

#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
static int
d12p_printf(const char *fmt, ...)
{
   va_list ap, ap_skip;
   const size_t len = strlen(fmt);

   va_start(ap, fmt);
   va_copy(ap_skip, ap);
   d12p_count_skip(fmt, ap_skip);
   va_end(ap_skip);
   const int n = vprintf(fmt, ap);
   va_end(ap);
   if (len != 0 && fmt[len - 1] == '\n')
      fflush(stdout);
   return n;
}
#define printf d12p_printf

typedef HRESULT (WINAPI *PfnD3D12CreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

/* ---- 指定的运行时（-agility） ------------------------------------------------
 * -agility <目录> 与 -agilityver <n> 让本程序的每一次建设备都经指定目录里的 D3D12Core.dll：
 * D3D12GetInterface(CLSID_D3D12SDKConfiguration) 取 ID3D12SDKConfiguration1，再用
 * CreateDeviceFactory(<版本>, <目录>) 取 ID3D12DeviceFactory，由工厂的 CreateDevice 建设备
 * [参考: ext-src\DirectX-Specs\d3d\IndependentDevices.md:116-120]。
 * D3D12GetInterface 由已导入的 d3d12.dll 导出，不新增链接库。
 * 失败时不退回系统运行时：退回会让"指定的运行时没装上"看起来像通过。两个选项由 main
 * 解析，成对给出。 */
static const char *g_agility_path; /* -agility：运行时所在的目录；空表示用系统运行时 */
static unsigned g_agility_ver;     /* -agilityver：该运行时的 Agility SDK 版本 */

/* 经指定目录里的运行时建设备。每个适配器写一行（第一次为它建设备时写），a<序号>按首次
 * 建设备的次序数适配器，与 D12P-ADAPTER 的序号相同。没有走到的步骤在行末写 E_FAIL
 * （0x80004005），便于分清是取配置接口、取工厂还是建设备失败。 */
static HRESULT
d12p_agility_create(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void **out)
{
   static const void *seen_adapter;
   static unsigned seen;
   ID3D12SDKConfiguration1 *config = NULL;
   ID3D12DeviceFactory *factory = NULL;
   HRESULT config_hr, factory_hr = E_FAIL, device_hr = E_FAIL;

   config_hr = D3D12GetInterface(&CLSID_D3D12SDKConfiguration, &IID_ID3D12SDKConfiguration1, (void **)&config);
   if (SUCCEEDED(config_hr) && config == NULL)
      config_hr = E_NOINTERFACE;
   if (SUCCEEDED(config_hr))
      factory_hr = config->lpVtbl->CreateDeviceFactory(config, g_agility_ver, g_agility_path,
                                                       &IID_ID3D12DeviceFactory, (void **)&factory);
   if (SUCCEEDED(factory_hr) && factory == NULL)
      factory_hr = E_NOINTERFACE;
   if (SUCCEEDED(factory_hr))
      device_hr = factory->lpVtbl->CreateDevice(factory, adapter, fl, riid, out);
   if (adapter != seen_adapter) {
      seen_adapter = adapter;
      seen++;
      printf("D12P-MEM a%u agility path=%s ver=%u config_hr=0x%08lx factory_hr=0x%08lx device_hr=0x%08lx\n",
             seen, g_agility_path, g_agility_ver, (unsigned long)config_hr, (unsigned long)factory_hr,
             (unsigned long)device_hr);
   }
   if (factory != NULL)
      factory->lpVtbl->Release(factory);
   if (config != NULL)
      config->lpVtbl->Release(config);
   return device_hr;
}

/* ---- Agility SDK 运行时 ------------------------------------------------------
 * 编 d3d12probe-agility.exe 时 build-tests.ps1 定义 D12P_AGILITY=<SDK 版本>，程序导出
 * D3D12SDKVersion 与 D3D12SDKPath 两个常量：系统的 d3d12.dll 读到它们后，从 exe 目录下的
 * D3D12\ 子目录装载应用自带的 D3D12Core.dll（Agility SDK 运行时）
 * [参考: ext-src\DirectX-Specs\d3d\D3D12Redistributable.md:177-215]。
 * 不用运行时选版本的接口（ID3D12SDKConfiguration::SetSDKVersion）：它只在开发者模式下可用
 * [参考: 同文件:228-286]，开发板不开开发者模式。d3d12probe.exe 不定义这个宏、没有导出，
 * 照旧使用系统运行时：带导出的程序在 D3D12\ 下找不到版本相符的 D3D12Core.dll 时建设备失败
 * （同文件:283），会改变其余判据的条件。
 * C 语言里文件作用域的 const 对象本就有外部链接，不写 extern（写了带初值的 extern 会报警告）。 */
#ifdef D12P_AGILITY
__declspec(dllexport) const UINT D3D12SDKVersion = D12P_AGILITY;
__declspec(dllexport) const char *D3D12SDKPath = ".\\D3D12\\";
#define D12P_SDK_EXPORT_TEXT D12P_STR(D12P_AGILITY)
#define D12P_STR(x) D12P_STR2(x)
#define D12P_STR2(x) #x
#else
#define D12P_SDK_EXPORT_TEXT "none"
#endif

/* 建设备入口记下的 D12P loader 一行的读数，供 -vlut 的 vlut_runtime 判定与输出：
 * g_loader_core 是实际装载的 D3D12Core.dll 的全路径，空串表示还没建出设备或没有装载。 */
static wchar_t g_loader_core[MAX_PATH];

/* 程序是否要求应用本地的运行时：编进了 D3D12SDKVersion 导出（d3d12probe-agility.exe），
 * 或给了 -agility。 */
static int
d12p_wants_local_core(void)
{
#ifdef D12P_AGILITY
   return 1;
#else
   return g_agility_path != NULL;
#endif
}

/* 记下的 D3D12Core.dll 是不是系统目录里的那一份（GetSystemDirectoryW 下的 D3D12Core.dll，
 * 不分大小写）。没有记下时回 0。 */
static int
d12p_loader_core_is_system(void)
{
   wchar_t sys[MAX_PATH];
   UINT n;

   if (g_loader_core[0] == L'\0')
      return 0;
   n = GetSystemDirectoryW(sys, MAX_PATH);
   if (n == 0 || n >= MAX_PATH - 16u)
      return 0;
   wcscat(sys, L"\\D3D12Core.dll");
   return _wcsicmp(sys, g_loader_core) == 0;
}

/* 全部建设备都经这个入口：第一次建出设备之后打印一行实际装载的 D3D12 运行时
 * D12P loader core=<D3D12Core.dll 的全路径> sdk=<导出的 D3D12SDKVersion 或 none>，
 * 读者据此判断用的是系统目录还是探针目录 D3D12\ 下的运行时。D3D12Core.dll 由 d3d12.dll
 * 在第一次建设备时装载，所以在建设备之后取。没有装载时写 core=not-loaded，并写出 GetLastError。
 * 读到的全路径同时存进 g_loader_core。
 * 给了 -agility 时改建经指定的运行时（d12p_agility_create），其余一律 D3D12CreateDevice。 */
static HRESULT WINAPI
d12p_create_device(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void **out)
{
   static LONG printed = 0;
   const HRESULT hr = g_agility_path != NULL ? d12p_agility_create(adapter, fl, riid, out)
                                             : D3D12CreateDevice(adapter, fl, riid, out);
   if (SUCCEEDED(hr) && InterlockedCompareExchange(&printed, 1, 0) == 0) {
      wchar_t path[MAX_PATH];
      HMODULE core = GetModuleHandleW(L"D3D12Core.dll");
      DWORD n = core != NULL ? GetModuleFileNameW(core, path, MAX_PATH) : 0;
      if (n != 0 && n < MAX_PATH) {
         printf("D12P loader core=%ls sdk=%s\n", path, D12P_SDK_EXPORT_TEXT);
         wcscpy(g_loader_core, path);
      } else {
         printf("D12P loader core=not-loaded sdk=%s gle=%lu\n", D12P_SDK_EXPORT_TEXT, (unsigned long)GetLastError());
      }
   }
   return hr;
}

/* ---- DXCore：C 模式自带的接口定义 ----------------------------------------
 * 属性 InstanceLuid = 0 与四个属性 GUID、三个接口的 GUID 与虚表顺序取自 SDK 的
 * um\dxcore_interface.h（IDXCoreAdapter、IDXCoreAdapterList、IDXCoreAdapterFactory）。
 * 只定义槽位到被调用的最深一个为止。 */

DEFINE_GUID(D12P_IID_IDXCoreAdapterFactory, 0x78ee5945, 0xc36e, 0x4b13, 0xa6, 0x69, 0x00, 0x5d, 0xd1, 0x1c, 0x0f, 0x06);
DEFINE_GUID(D12P_IID_IDXCoreAdapterList, 0x526c7776, 0x40e9, 0x459b, 0xb7, 0x11, 0xf3, 0x2a, 0xd7, 0x6d, 0xfc, 0x28);
DEFINE_GUID(D12P_IID_IDXCoreAdapter, 0xf0db4c7f, 0xfe5a, 0x42a2, 0xbd, 0x62, 0xf2, 0xa6, 0xcf, 0x6f, 0xc8, 0x3e);
DEFINE_GUID(D12P_ATTR_D3D11_GRAPHICS, 0x8c47866b, 0x7583, 0x450d, 0xf0, 0xf0, 0x6b, 0xad, 0xa8, 0x95, 0xaf, 0x4b);
DEFINE_GUID(D12P_ATTR_D3D12_GRAPHICS, 0x0c9ece4d, 0x2f6e, 0x4f01, 0x8c, 0x96, 0xe8, 0x9e, 0x33, 0x1b, 0x47, 0xb1);
DEFINE_GUID(D12P_ATTR_D3D12_CORE_COMPUTE, 0x248e2800, 0xa793, 0x4724, 0xab, 0xaa, 0x23, 0xa6, 0xde, 0x1b, 0xe0, 0x90);
DEFINE_GUID(D12P_ATTR_D3D12_GENERIC_ML, 0xb71b0d41, 0x1088, 0x422f, 0xa2, 0x7c, 0x02, 0x50, 0xb7, 0xd3, 0xa9, 0x88);

#define D12P_DXC_PROP_INSTANCELUID 0u /* DXCoreAdapterProperty::InstanceLuid */

typedef struct D12P_DXC_ADAPTER_VTBL D12P_DXC_ADAPTER_VTBL;
typedef struct D12P_DXC_ADAPTER { D12P_DXC_ADAPTER_VTBL *lpVtbl; } D12P_DXC_ADAPTER;
struct D12P_DXC_ADAPTER_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_ADAPTER *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_ADAPTER *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_ADAPTER *);
   bool (STDMETHODCALLTYPE *IsValid)(D12P_DXC_ADAPTER *);
   bool (STDMETHODCALLTYPE *IsAttributeSupported)(D12P_DXC_ADAPTER *, REFGUID);
   bool (STDMETHODCALLTYPE *IsPropertySupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *GetProperty)(D12P_DXC_ADAPTER *, UINT32, size_t, void *);
   HRESULT (STDMETHODCALLTYPE *GetPropertySize)(D12P_DXC_ADAPTER *, UINT32, size_t *);
   bool (STDMETHODCALLTYPE *IsQueryStateSupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *QueryState)(D12P_DXC_ADAPTER *, UINT32, size_t, const void *, size_t, void *);
   bool (STDMETHODCALLTYPE *IsSetStateSupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *SetState)(D12P_DXC_ADAPTER *, UINT32, size_t, const void *, size_t, const void *);
   HRESULT (STDMETHODCALLTYPE *GetFactory)(D12P_DXC_ADAPTER *, REFIID, void **);
};

typedef struct D12P_DXC_LIST_VTBL D12P_DXC_LIST_VTBL;
typedef struct D12P_DXC_LIST { D12P_DXC_LIST_VTBL *lpVtbl; } D12P_DXC_LIST;
struct D12P_DXC_LIST_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_LIST *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_LIST *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_LIST *);
   HRESULT (STDMETHODCALLTYPE *GetAdapter)(D12P_DXC_LIST *, UINT32, REFIID, void **);
   UINT32 (STDMETHODCALLTYPE *GetAdapterCount)(D12P_DXC_LIST *);
   bool (STDMETHODCALLTYPE *IsStale)(D12P_DXC_LIST *);
   HRESULT (STDMETHODCALLTYPE *GetFactory)(D12P_DXC_LIST *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *Sort)(D12P_DXC_LIST *, UINT32, const UINT32 *);
   bool (STDMETHODCALLTYPE *IsAdapterPreferenceSupported)(D12P_DXC_LIST *, UINT32);
};

typedef struct D12P_DXC_FACTORY_VTBL D12P_DXC_FACTORY_VTBL;
typedef struct D12P_DXC_FACTORY { D12P_DXC_FACTORY_VTBL *lpVtbl; } D12P_DXC_FACTORY;
struct D12P_DXC_FACTORY_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_FACTORY *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_FACTORY *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_FACTORY *);
   HRESULT (STDMETHODCALLTYPE *CreateAdapterList)(D12P_DXC_FACTORY *, UINT32, const GUID *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *GetAdapterByLuid)(D12P_DXC_FACTORY *, const LUID *, REFIID, void **);
   bool (STDMETHODCALLTYPE *IsNotificationTypeSupported)(D12P_DXC_FACTORY *, UINT32);
   HRESULT (STDMETHODCALLTYPE *RegisterEventNotification)(D12P_DXC_FACTORY *, IUnknown *, UINT32,
                                                          void (*)(void), void *, UINT32 *);
   HRESULT (STDMETHODCALLTYPE *UnregisterEventNotification)(D12P_DXC_FACTORY *, UINT32);
};

/* dxcore.h 的声明带只有 C++ 能过的 template 重载，C 模式自带这一条（链接 dxcore.lib） */
HRESULT WINAPI DXCoreCreateAdapterFactory(REFIID riid, void **ppvFactory);

/* ---- DLL 装载通知：LdrRegisterDllNotification（ntdll）--------------------
 * 通知回调在 loader lock 里串行到达；记录一次 D3D12CreateDevice 前后装载与
 * 卸载的 DLL 文件名，给 D12P-CREATE 行的 loaded= / unloaded= 用。 */

typedef struct D12P_UNICODE_STRING {
   USHORT Length; /* 字节数，不含结尾 0 */
   USHORT MaximumLength;
   PWSTR Buffer;
} D12P_UNICODE_STRING;

typedef struct D12P_LDR_DLL_NOTIFICATION_DATA {
   ULONG Flags;
   const D12P_UNICODE_STRING *FullDllName;
   const D12P_UNICODE_STRING *BaseDllName;
   PVOID DllBase;
   PVOID SectionHandle;
} D12P_LDR_DLL_NOTIFICATION_DATA; /* 装载与卸载两个分支布局相同，按一个结构读 */

typedef void (CALLBACK *D12P_LDR_NOTIFICATION_CB)(ULONG reason, const D12P_LDR_DLL_NOTIFICATION_DATA *, void *);
typedef NTSTATUS (WINAPI *PfnLdrRegisterDllNotification)(ULONG, D12P_LDR_NOTIFICATION_CB, void *, void **);
typedef NTSTATUS (WINAPI *PfnLdrUnregisterDllNotification)(void *);

#define D12P_LDR_LOADED 1u
#define D12P_LDR_UNLOADED 2u
#define D12P_MAX_DLLNOTES 64 /* 一次建设备期间的记录上限，超出只记截断 */
#define D12P_NAME_LEN 260

typedef struct D12P_DLLNOTES {
   char names[D12P_MAX_DLLNOTES][D12P_NAME_LEN]; /* BaseDllName 的 UTF-8 */
   unsigned char kinds[D12P_MAX_DLLNOTES];       /* D12P_LDR_LOADED / D12P_LDR_UNLOADED */
   volatile LONG count;
   int truncated;
} D12P_DLLNOTES;

static PfnLdrRegisterDllNotification g_ldr_register;   /* ntdll 缺导出时为 NULL：无 loaded/unloaded 记录 */
static PfnLdrUnregisterDllNotification g_ldr_unregister;

static void CALLBACK
d12p_ldr_cb(ULONG reason, const D12P_LDR_DLL_NOTIFICATION_DATA *data, void *ctx)
{
   D12P_DLLNOTES *n = (D12P_DLLNOTES *)ctx;
   const LONG i = InterlockedIncrement(&n->count) - 1;
   if (i < 0 || i >= D12P_MAX_DLLNOTES) {
      n->truncated = 1;
      return;
   }
   const D12P_UNICODE_STRING *b = data->BaseDllName;
   n->kinds[i] = (unsigned char)reason;
   if (b != NULL && b->Buffer != NULL && b->Length > 0) {
      /* 复制一份再转换：回调返回后系统可能复用这块缓冲 */
      WCHAR tmp[D12P_NAME_LEN / 2 + 1];
      USHORT chars = (USHORT)(b->Length / sizeof(WCHAR));
      if (chars >= D12P_NAME_LEN / 2)
         chars = (USHORT)(D12P_NAME_LEN / 2 - 1);
      memcpy(tmp, b->Buffer, (size_t)chars * sizeof(WCHAR));
      tmp[chars] = 0;
      WideCharToMultiByte(CP_UTF8, 0, tmp, -1, n->names[i], D12P_NAME_LEN, NULL, NULL);
      n->names[i][D12P_NAME_LEN - 1] = 0;
   } else {
      strcpy(n->names[i], "?");
   }
}

/* 把一种原因的记录拼成逗号分隔的文件名列表；没有记录时是 "-" */
static const char *
d12p_notes_list(const D12P_DLLNOTES *n, unsigned kind, char *out, size_t outsz)
{
   size_t off = 0;
   int any = 0;
   out[0] = '\0';
   for (LONG i = 0; i < n->count && i < D12P_MAX_DLLNOTES; i++) {
      if (n->kinds[i] != kind)
         continue;
      const size_t l = strlen(n->names[i]);
      if (off + l + 2 >= outsz)
         break;
      if (any)
         out[off++] = ',';
      memcpy(out + off, n->names[i], l + 1);
      off += l;
      any = 1;
   }
   if (!any)
      strcpy(out, "-");
   return out;
}

/* ---- 适配器表与输出的小工具 ---------------------------------------------- */

#define D12P_MAX_AD 16

typedef struct D12P_ADAPTER {
   IDXGIAdapter1 *dxgi; /* 引用归本表，收尾统一释放 */
   LUID luid;
   char desc[512]; /* Description 的 UTF-8 */
   unsigned ven, dev;
   int software;
} D12P_ADAPTER;

static D12P_ADAPTER g_ad[D12P_MAX_AD];
static unsigned g_nad;
static int g_warp;
static int g_device;   /* -device：只测硬件适配器（-warp 时测 WARP） */
static int g_devloop;  /* -devloop：只做建拆循环，不查能力 */
static int g_mem;      /* -mem：内存与缓冲的八个子测试（-warp 时测 WARP） */
static int g_pso;      /* -pso：计算管线状态的九个子测试（-warp 时测 WARP） */
static int g_queue;    /* -queue：队列与栅栏的七个子测试（-warp 时测 WARP） */
static int g_bind;     /* -bind：描述符堆的六个子测试（-warp 时测 WARP） */
static int g_cmd;      /* -cmd：命令列表与缓冲拷贝的八个子测试（-warp 时测 WARP） */
static int g_compute;  /* -compute：计算命令的八个子测试（-warp 时测 WARP） */
static int g_hang;     /* -hang：设备移除与恢复的十四步（-warp 时测 WARP；-dry 时只做有界的一轮） */
static int g_hang_dry; /* -hang 的 -dry：派发有界的循环，并按同一条线性同余式核对回读值 */
static int g_hang_remove; /* -hang -dry 的 -remove：读回之后经 RemoveDevice 移除设备，核对面包屑节点 */
/* -hang 超时的缺省值与允许范围：参数解析与 g_hang_ms 的初值都用这里的一份，
 * usage 文本里写同样的数字（1000～60000，缺省 10000） */
#define D12P_HANG_TIMEOUT_DEFAULT 10000u
#define D12P_HANG_TIMEOUT_MIN 1000u
#define D12P_HANG_TIMEOUT_MAX 60000u
static unsigned g_hang_ms = D12P_HANG_TIMEOUT_DEFAULT; /* -hang 的限时（毫秒） */
static int g_tex;      /* -tex：纹理与格式的十五个子测试（-warp 时测 WARP） */
static int g_gfx;      /* -gfx：图形管线状态的六个子测试（11_0 设备；-warp 时测 WARP） */
static int g_draw;     /* -draw：绘制与回读的二十一个子测试（11_0 设备；-warp 时测 WARP） */
static int g_qry;      /* -qry：遮挡查询与管线统计的四个子测试（11_0 设备；-warp 时测 WARP） */
static int g_gts;      /* -gts：几何、视口与裁剪的三十个子测试（11_0 设备；-warp 时测 WARP） */
static int g_gsh;      /* -gsh：图形着色器资源与管线状态的十三个子测试（11_0 设备；-warp 时测 WARP） */
static int g_ebar;     /* -ebar：增强屏障的七个子测试（11_0 设备；-warp 时测 WARP） */
static int g_tile;     /* -tile：平铺资源第一与第二段的子测试（11_0 设备；-warp 时测 WARP） */
static int g_rtas;     /* -rtas：加速结构的七个子测试（11_0 设备；-warp 时测 WARP） */
static int g_rq;       /* -rq：内联光线查询的十五个子测试（11_0 设备；-warp 时测 WARP） */
static int g_rtp;      /* -rtp：光线追踪状态对象与派发的三十一项子测试（11_0 设备；-warp 时测 WARP） */
static int g_omm;      /* -omm：不透明度微贴图的三个子测试（11_0 设备；-warp 时测 WARP） */
static int g_rtas_force; /* -force（只与 -rtas、-rq 同给）：层级低于 1.1 时照常调用，记录运行时行为 */
static int g_tier2;    /* -tier2（与 -tile 同给）：追加层级 2 的六项子测试 */
static int g_x12;      /* -x12：渲染通道、动态状态与视图实例化的二十项（11_0 设备；-warp 时测 WARP） */
static int g_mesh;     /* -mesh：网格与放大着色器的子测试（11_0 设备；-warp 时测 WARP） */
static int g_indir;    /* -indir：间接绘制的七个子测试（11_0 设备；-warp 时测 WARP） */
static int g_pred;     /* -pred：谓词覆盖的各个子测试（11_0 设备；-warp 时测 WARP） */
static int g_istat;    /* -istat：间接执行改状态的十一个子测试（11_0 设备；-warp 时测 WARP） */
static int g_input;    /* -input：输入装配的基值与步进率的十项子测试（11_0 设备；-warp 时测 WARP） */
static int g_sm6;      /* -sm6：着色器模型 6.1～6.9 的三十九个子测试（-warp 时测 WARP） */
static int g_fl;       /* -fl：功能等级、逐项能力与图形管线状态，不绘制 */
static int g_rplayers; /* -rplayers：显式无附件渲染通道的层数复现项，只记录（每项一台新的 11_0 设备；-warp 时测 WARP） */
static int g_vcaps;    /* -vcaps：D3D12 视频能力的八个子测试（硬件适配器；见 d3d12probe_vcaps.h） */
static int g_vres;     /* -vres：平面格式资源的五项（硬件适配器；见 d3d12probe_vres.h） */
static int g_vdec;     /* -vdec：D3D12 视频解码的八个子测试（硬件适配器；见 d3d12probe_vdec.h） */
static int g_vhist;    /* -vhist：解码直方图与解码时转换的四项（硬件适配器；见 d3d12probe_vhist.h） */
static int g_vdeclegacy; /* -vdeclegacy：旧格式的 D3D12 解码（硬件适配器；见 d3d12probe_vleg.h） */
static int g_vdecjpeg;   /* -vdecjpeg：JPEG 的 D3D12 解码（硬件适配器；见 d3d12probe_vleg.h） */
static int g_venc;     /* -venc：D3D12 视频编码的十个子测试（硬件适配器；见 d3d12probe_venc.h） */
static int g_vproc;    /* -vproc：D3D12 视频处理的十六个子测试（硬件适配器；见 d3d12probe_vproc.h） */
static int g_vlut;     /* -vlut：视频处理的一维、三维查找表的四项（硬件适配器；见 d3d12probe_vlut.h） */
static int g_vaux;     /* -vaux：D3D12 视频队列与辅助命令的六个子测试（硬件适配器；见 d3d12probe_vaux.h） */
static int g_vpure;    /* -vpure：视频组的纯逻辑核对，不建设备（见 d3d12probe_vpure.h） */
static int g_bgp;      /* -bgp：后台处理模式与等待的四项子测试（-warp 时测 WARP） */
static int g_core;     /* -core：把适配器按最高只到核心级处理，各组选核心级的写法（电脑自测） */
static unsigned g_loop_n = 50; /* -device 建拆循环的次数 */
static unsigned g_devloop_n = 50; /* -devloop 建拆循环的次数 */
static int g_pass, g_fail;
/* 当前的子测试有没有打过判定行。d12p_test、d12p_test_skip 与 d12p_skip_line 打一行就置 1，
 * 运行器在调用每个子测试之前清 0。两处用它：要求每项都有结果的组在子测试返回后核对，
 * 没有判定行就记一次失败（d12p_gfx_run_group_checked）；这类组的子测试在收尾处据此判定，
 * 中途打过 SKIP 行的不再判。没有测到不能当作通过：建对象失败的分支、提前返回的路径、
 * 以后新增的测试都不让一项无声消失。 */
static int g_test_reported;

/* ---- -only、-adapter、-coldcache、-fresh -------------------------------------
 * 四个开关都只缩小或改变一次运行做的事，不改任何子测试的判据：
 *   -only 只运行列出的子测试（-rtp、-rtas、-rq、-venc 四组），其余各项打 SKIP reason=not_selected，判据按
 *         TEST 行逐项点名时，没选的项一眼可见；
 *   -adapter 在枚举时只留一个适配器，D12P-ADAPTER 行随之只有一行，按适配器个数计数的判据跟着变；
 *   -coldcache 让运行时替驱动保管的着色器缓存在本进程第一次用之前是空的；
 *   -fresh 关掉 -rtp 的状态对象缓存（d3d12probe_rtp.h）。 */
static const char *g_only;      /* -only 的原文，逗号分隔；为空表示全部运行 */
static int g_coldcache;         /* -coldcache */
static int g_rtp_fresh;         /* -fresh */
enum { D12P_PICK_ALL = 0, D12P_PICK_FIRST = 1, D12P_PICK_LUID = 2 };
static int g_adapter_pick = D12P_PICK_ALL; /* -adapter 的选法 */
static uint32_t g_adapter_luid_hi, g_adapter_luid_lo; /* -adapter <high>:<low> 的 LUID */
static unsigned g_adapter_dropped;          /* 枚举时按 -adapter 放弃的适配器个数 */

/* name 是否在 -only 的列表里（逐个逗号分隔的词整词相等）。没给 -only 时恒为真。 */
static int
d12p_only_want(const char *name)
{
   const char *p = g_only;
   const size_t n = strlen(name);

   if (p == NULL)
      return 1;
   while (*p != '\0') {
      const char *e = strchr(p, ',');
      const size_t len = e != NULL ? (size_t)(e - p) : strlen(p);

      if (len == n && strncmp(p, name, n) == 0)
         return 1;
      if (e == NULL)
         break;
      p = e + 1;
   }
   return 0;
}

/* names 里有没有一项在 -only 的列表里：同一个函数判几项时，任一项被选中这个函数就运行 */
static int
d12p_only_any(const char *const *names, unsigned n)
{
   for (unsigned i = 0; i < n; i++)
      if (d12p_only_want(names[i]))
         return 1;
   return 0;
}

/* 核对 -only 的每个词都是这一组的子测试名。name_at(i) 给出第 i 个名字（0 ≤ i < n）。
 * 有不认识的词时向 stderr 写出这个词、组名与可选的名字，返回 0（main 按参数错误处理）。 */
static int
d12p_only_check(const char *group, const char *(*name_at)(unsigned), unsigned n)
{
   const char *p = g_only;
   int ok = 1;

   if (p == NULL)
      return 1;
   while (1) {
      const char *e = strchr(p, ',');
      const size_t len = e != NULL ? (size_t)(e - p) : strlen(p);
      int known = 0;

      for (unsigned i = 0; i < n && !known; i++) {
         const char *nm = name_at(i);
         known = strlen(nm) == len && strncmp(nm, p, len) == 0;
      }
      if (!known) {
         fprintf(stderr, "d3d12probe: -only: '%.*s' is not a subtest of %s; the subtests are:", (int)len, p, group);
         for (unsigned i = 0; i < n; i++)
            fprintf(stderr, "%s%s", i == 0 ? " " : ",", name_at(i));
         fprintf(stderr, "\n");
         ok = 0;
      }
      if (e == NULL)
         break;
      p = e + 1;
   }
   return ok;
}

/* -only 的原文是否只由子测试名的字符（字母、数字、'_'；rtp_A 这类名字带大写字母）与分隔用的逗号组成，且没有空词 */
static int
d12p_only_syntax_ok(const char *s)
{
   size_t word = 0;

   if (s == NULL || *s == '\0')
      return 0;
   for (; *s != '\0'; s++) {
      if (*s == ',') {
         if (word == 0)
            return 0;
         word = 0;
      } else if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_') {
         word++;
      } else {
         return 0;
      }
   }
   return word != 0;
}

/* -caps 与 -device 共用的功能等级请求表：12_0 起往下，含两个核心级 */
static const D3D_FEATURE_LEVEL g_req_levels[4] = { D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_0,
                                                   D3D_FEATURE_LEVEL_1_0_CORE, D3D_FEATURE_LEVEL_1_0_GENERIC };

/* 宽字符 → UTF-8（文件名与描述里的非 ASCII 字符按 UTF-8 输出） */
static void
d12p_w2u(const WCHAR *w, char *out, size_t outsz)
{
   out[0] = '\0';
   if (w != NULL)
      WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)outsz, NULL, NULL);
   out[outsz - 1] = '\0';
}

static void
d12p_lower(char *s)
{
   for (; *s; s++)
      if (*s >= 'A' && *s <= 'Z')
         *s = (char)(*s - 'A' + 'a');
}

static void
d12p_test(const char *name, int pass, const char *why)
{
   if (pass) {
      printf("TEST %-12s PASS\n", name);
      g_pass++;
   } else {
      printf("TEST %-12s FAIL %s\n", name, why);
      g_fail++;
   }
   g_test_reported = 1;
}

/* 一个子测试不运行：打一行 SKIP 与原因，不判定、不计入 pass 与 fail。与 d12p_test 一样
 * 记入"本项已打过判定行"：要求每项都有结果的组据此分得清"跳过"与"没有结果"，这类组的
 * SKIP 行都要经这里打。 */
static void
d12p_test_skip(const char *name, unsigned idx, const char *reason)
{
   printf("TEST %-12s SKIP a%u reason=%s\n", name, idx, reason);
   g_test_reported = 1;
}

/* -only 没有选中的几项各打一行 SKIP reason=not_selected */
static void
d12p_only_skip(const char *const *names, unsigned n, unsigned idx)
{
   for (unsigned i = 0; i < n; i++)
      d12p_test_skip(names[i], idx, "not_selected");
}

/* D12P-PROC：进程与系统 */
static void
d12p_proc_line(void)
{
   SYSTEM_INFO si;
   GetSystemInfo(&si);
   /* arch= 写进程自己的机器类型。32 位进程取 _M_IX86：映像编成 x86 就在任何宿主上按 x86 运行，
    * 而 GetSystemInfo 在 32 位进程里报 PROCESSOR_ARCHITECTURE_INTEL（0），与 x64 进程的取值
    * 分不开，下面的 else 会把它打成 x64。 */
#if defined(_M_IX86)
   const char *arch = "x86";
#else
   const char *arch = (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) ? "arm64" : "x64";
#endif
   char host[8] = "n/a";
   USHORT pm = 0, hm = 0;
   if (IsWow64Process2(GetCurrentProcess(), &pm, &hm) && hm != IMAGE_FILE_MACHINE_UNKNOWN) {
      if (hm == IMAGE_FILE_MACHINE_ARM64)
         strcpy(host, "arm64");
      else if (hm == IMAGE_FILE_MACHINE_AMD64)
         strcpy(host, "amd64");
   }
   unsigned osv[3] = { 0, 0, 0 };
   HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
   if (ntdll != NULL) {
      typedef LONG (WINAPI *PfnRtlGetVersion)(PRTL_OSVERSIONINFOW);
      PfnRtlGetVersion rgv = (PfnRtlGetVersion)(void *)GetProcAddress(ntdll, "RtlGetVersion");
      if (rgv != NULL) {
         RTL_OSVERSIONINFOW vi;
         memset(&vi, 0, sizeof(vi));
         vi.dwOSVersionInfoSize = (ULONG)sizeof(vi);
         if (rgv(&vi) == 0) { /* GetVersionEx 随清单缩水，取系统真实版本 */
            osv[0] = vi.dwMajorVersion;
            osv[1] = vi.dwMinorVersion;
            osv[2] = vi.dwBuildNumber;
         }
      }
   }
   printf("D12P-PROC pid=%lu exe=d3d12probe.exe arch=%s host=%s os=%u.%u.%u\n",
          (unsigned long)GetCurrentProcessId(), arch, host, osv[0], osv[1], osv[2]);
}

/* ---- 决定期望的两项能力 ----------------------------------------------------
 * 适配器支持的最高功能等级与资源绑定层级决定运行时接受哪些调用：只到核心级的适配器
 * 没有采样器与图形管线，层级 1 的描述符表不接受无界范围。运行时在调用驱动之前按这
 * 两项拒绝，驱动收不到调用。各组因此在每台设备上取一次，按取到的值选期望，不把
 * 运行时的拒绝记成驱动的失败。 */

typedef struct D12P_DEVCAPS {
   HRESULT fl_hr;         /* D3D12_FEATURE_FEATURE_LEVELS 的返回值 */
   unsigned max_fl;       /* MaxSupportedFeatureLevel；查询失败时为 0 */
   HRESULT opt_hr;        /* D3D12_FEATURE_D3D12_OPTIONS 的返回值 */
   unsigned binding_tier; /* ResourceBindingTier；查询失败时为 0 */
   HRESULT opt19_hr;      /* D3D12_FEATURE_D3D12_OPTIONS19 的返回值 */
   unsigned custom_heap;  /* ComputeOnlyCustomHeapSupported；查询失败时为 0 */
} D12P_DEVCAPS;

static void
d12p_devcaps(ID3D12Device *dev, D12P_DEVCAPS *caps)
{
   D3D12_FEATURE_DATA_FEATURE_LEVELS fls;
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_FEATURE_DATA_D3D12_OPTIONS19 opts19;

   memset(caps, 0, sizeof(*caps));
   memset(&fls, 0, sizeof(fls));
   fls.NumFeatureLevels = 4;
   fls.pFeatureLevelsRequested = g_req_levels;
   caps->fl_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &fls, (UINT)sizeof(fls));
   if (SUCCEEDED(caps->fl_hr))
      caps->max_fl = (unsigned)fls.MaxSupportedFeatureLevel;
   memset(&opts, 0, sizeof(opts));
   caps->opt_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   if (SUCCEEDED(caps->opt_hr))
      caps->binding_tier = (unsigned)opts.ResourceBindingTier;
   memset(&opts19, 0, sizeof(opts19));
   caps->opt19_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS19, &opts19, (UINT)sizeof(opts19));
   if (SUCCEEDED(caps->opt19_hr))
      caps->custom_heap = opts19.ComputeOnlyCustomHeapSupported ? 1u : 0u;
}

/* 适配器最高只到核心级。判的是适配器的最高等级，不是建设备时请求的等级：能到 11_0
 * 以上的适配器按 1_0_CORE 建出的设备仍然建得出采样器、RTV 与 DSV 堆。查询失败时
 * 返回 0，各项照常判定。给了 -core 时恒为 1：各组在任何适配器上都选核心级的写法，
 * 用于在电脑上运行这些写法；运行时并不因此拒绝调用。 */
static int
d12p_caps_core_only(const D12P_DEVCAPS *caps)
{
   return g_core || (SUCCEEDED(caps->fl_hr) && caps->max_fl == (unsigned)D3D_FEATURE_LEVEL_1_0_CORE);
}

/* 运行时在调用驱动之前拒绝自定义堆：适配器最高只到核心级，且驱动没有报
 * ComputeOnlyCustomHeapSupported（D3D12_FEATURE_D3D12_OPTIONS19）。该项为真时运行时把
 * 自定义堆交给驱动，返回值反映驱动。查询失败时按没有报处理。 */
static int
d12p_caps_core_no_custom_heap(const D12P_DEVCAPS *caps)
{
   return d12p_caps_core_only(caps) && !caps->custom_heap;
}

/* 选期望用的资源绑定层级。查询失败时按层级 1：层级 1 是最低一级，按它选的期望不要求
 * 设备具备查不到的能力。 */
static unsigned
d12p_caps_tier(const D12P_DEVCAPS *caps)
{
   return (SUCCEEDED(caps->opt_hr) && caps->binding_tier >= 1u) ? caps->binding_tier : 1u;
}

/* 最高着色器模型。HighestShaderModel 既是输入也是输出：输入是调用方认识的最高档，
 * 运行时不认识这一档时返回 E_INVALIDARG，因此从 6.8 往下试；认识时返回 S_OK，并把
 * 设备支持的、不高于输入的最高档写回同一字段。结果取写回值，不取输入值。
 * 返回最后一次调用的返回值。*out_max 是写回值，全部失败时为 0；*out_requested 是
 * 最后一次调用的输入值。 */
static HRESULT
d12p_highest_sm(ID3D12Device *dev, unsigned *out_max, unsigned *out_requested)
{
   HRESULT hr = E_FAIL;

   *out_max = 0;
   *out_requested = 0;
   for (unsigned sm = 0x68u; sm >= 0x60u; sm--) {
      D3D12_FEATURE_DATA_SHADER_MODEL s;
      memset(&s, 0, sizeof(s));
      s.HighestShaderModel = (D3D_SHADER_MODEL)sm;
      *out_requested = sm;
      hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &s, (UINT)sizeof(s));
      if (SUCCEEDED(hr)) {
         *out_max = (unsigned)s.HighestShaderModel;
         break;
      }
   }
   return hr;
}

/* D12P-DEVICE：建出设备时的几项能力 */
static void
d12p_device_line(unsigned idx, const char *flname, ID3D12Device *dev)
{
   unsigned max_sm = 0, requested_sm = 0;
   unsigned uma = 0, tbdr = 0;
   D12P_DEVCAPS caps;
   d12p_devcaps(dev, &caps);
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   memset(&arch, 0, sizeof(arch));
   if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch)))) {
      uma = arch.UMA ? 1u : 0u;
      tbdr = arch.TileBasedRenderer ? 1u : 0u;
   }
   (void)d12p_highest_sm(dev, &max_sm, &requested_sm);
   printf("D12P-DEVICE a%u fl=%s max_fl=0x%x binding_tier=%u max_sm=0x%x uma=%u tbdr=%u\n",
          idx, flname, caps.max_fl, caps.binding_tier, max_sm, uma, tbdr);
}

/* ---- 建设备的耗时 ----------------------------------------------------------
 * -device 的 D12P-CREATE 行写每次建设的耗时，单位微秒。QueryPerformanceCounter 的
 * 频率由系统给出，取一次；取不到频率时耗时写 0。 */

static unsigned long long g_qpc_freq;

static void
d12p_time_init(void)
{
   LARGE_INTEGER f;
   if (QueryPerformanceFrequency(&f) && f.QuadPart > 0)
      g_qpc_freq = (unsigned long long)f.QuadPart;
}

static unsigned long long
d12p_ticks(void)
{
   LARGE_INTEGER t;
   return QueryPerformanceCounter(&t) ? (unsigned long long)t.QuadPart : 0ull;
}

/* 自 t0 起的微秒数 */
static unsigned long long
d12p_us_since(unsigned long long t0)
{
   const unsigned long long t1 = d12p_ticks();
   if (t0 == 0ull || t1 <= t0)
      return 0ull;
   return g_qpc_freq != 0 ? (t1 - t0) * 1000000ull / g_qpc_freq : 0ull;
}

/* -coldcache：每个适配器第一次建出设备之后清空一次运行时替驱动保管的着色器缓存。
 * 运行时经 0118 版的着色器缓存回调（pfnShaderCacheGetValueCb、pfnShaderCacheStoreValueCb）把这份缓存
 * 交给驱动用，D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER 指的就是它
 * [SDK: Include\10.0.26100.0\um\d3d12.h]。清空写一行
 * D12P-COLDCACHE adapter=<n> kinds=<种类> control=clear device9_hr=<QI 的返回值> clear_hr=<ShaderCacheControl 的返回值>；
 * 失败不计入 fail：缓存冷不冷由读者按驱动日志的 shader cache summary 行（lookups 等于 misses）判。
 * 记下已清过的适配器指针，同一适配器之后再建的设备不再清（同一次运行里第二次建出的设备应当命中
 * 第一台写下的条目）。 */
#define D12P_COLDCACHE_MAX D12P_MAX_AD
static void
d12p_coldcache_apply(IUnknown *adapter, ID3D12Device *dev)
{
   static IUnknown *done[D12P_COLDCACHE_MAX];
   static unsigned ndone;
   ID3D12Device9 *dev9 = NULL;
   HRESULT qi_hr, clear_hr = E_NOINTERFACE;
   unsigned i;

   if (!g_coldcache || dev == NULL)
      return;
   for (i = 0; i < ndone; i++)
      if (done[i] == adapter)
         return;
   if (ndone < D12P_COLDCACHE_MAX)
      done[ndone++] = adapter;
   qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device9, (void **)&dev9);
   if (SUCCEEDED(qi_hr) && dev9 != NULL) {
      clear_hr = dev9->lpVtbl->ShaderCacheControl(dev9, D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER,
                                                  D3D12_SHADER_CACHE_CONTROL_FLAG_CLEAR);
      dev9->lpVtbl->Release(dev9);
   }
   printf("D12P-COLDCACHE adapter=%u kinds=0x%x control=clear device9_hr=0x%08lx clear_hr=0x%08lx\n", ndone,
          (unsigned)D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER, (unsigned long)qi_hr,
          (unsigned long)clear_hr);
}

/* 一次 D3D12CreateDevice：前后登记 DLL 装载通知，并计时。返回 HRESULT，出参给设备与
 * 该次建设的耗时（微秒；out_us 为 NULL 时不计时）。给了 -coldcache 时建出设备之后按
 * d12p_coldcache_apply 清一次缓存（计时只含 D3D12CreateDevice 本身）。 */
static HRESULT
d12p_create12(PfnD3D12CreateDevice create12, IUnknown *adapter, unsigned fl, D12P_DLLNOTES *notes,
              ID3D12Device **out_dev, unsigned long long *out_us)
{
   void *cookie = NULL;
   int notify_ok = 0;
   memset(notes, 0, sizeof(*notes));
   if (g_ldr_register != NULL && g_ldr_register(0, d12p_ldr_cb, notes, &cookie) == 0)
      notify_ok = 1;
   ID3D12Device *dev = NULL;
   const unsigned long long t0 = d12p_ticks();
   HRESULT hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
   const unsigned long long us = d12p_us_since(t0);
   if (notify_ok && g_ldr_unregister != NULL)
      g_ldr_unregister(cookie);
   if (SUCCEEDED(hr))
      d12p_coldcache_apply(adapter, dev);
   *out_dev = dev;
   if (out_us != NULL)
      *out_us = us;
   return hr;
}

/* ---- -device：能力查询、设备对象事实与建拆循环 ---------------------------- */

/* 能力行的公共前缀；字段由调用方追加后换行 */
static void
d12p_feat_head(unsigned idx, const char *flname, const char *feat, HRESULT hr)
{
   printf("D12P-FEAT a%u fl=%s feat=%s hr=0x%08lx", idx, flname, feat, (unsigned long)hr);
}

/* D12P-FEAT：对建出的设备逐项调用 CheckFeatureSupport，每项一行。
 * 查询失败时只写 hr、不写字段：失败时驱动可能未写入结构，写了会把垃圾当成结果。 */
static void
d12p_feat_lines(unsigned idx, const char *flname, ID3D12Device *dev)
{
   /* 最高功能等级：请求 12_0、11_0 与两个核心级，取能支持的最高一个 */
   {
      D3D12_FEATURE_DATA_FEATURE_LEVELS fl;
      memset(&fl, 0, sizeof(fl));
      fl.NumFeatureLevels = 4;
      fl.pFeatureLevelsRequested = g_req_levels;
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &fl, (UINT)sizeof(fl));
      d12p_feat_head(idx, flname, "feature_levels", hr);
      if (SUCCEEDED(hr))
         printf(" max=0x%x", (unsigned)fl.MaxSupportedFeatureLevel);
      printf("\n");
   }
   /* 资源绑定、平铺资源与资源堆三个层级 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options", hr);
      if (SUCCEEDED(hr))
         printf(" binding=%u tiled=%u heap=%u", (unsigned)o.ResourceBindingTier, (unsigned)o.TiledResourcesTier,
                (unsigned)o.ResourceHeapTier);
      printf("\n");
   }
   /* 波操作、波宽上下限、总线程数与 64 位整数 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS1 o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS1, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options1", hr);
      if (SUCCEEDED(hr))
         printf(" wave_ops=%u wave_min=%u wave_max=%u lanes=%u int64=%u", o.WaveOps ? 1u : 0u, o.WaveLaneCountMin,
                o.WaveLaneCountMax, o.TotalLaneCount, o.Int64ShaderOps ? 1u : 0u);
      printf("\n");
   }
   /* 复制队列时间戳与立即写入的队列标志 */
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS3 o;
      memset(&o, 0, sizeof(o));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o, (UINT)sizeof(o));
      d12p_feat_head(idx, flname, "d3d12_options3", hr);
      if (SUCCEEDED(hr))
         printf(" copy_ts=%u imm_flags=0x%x", o.CopyQueueTimestampQueriesSupported ? 1u : 0u,
                (unsigned)o.WriteBufferImmediateSupportFlags);
      printf("\n");
   }
   /* 架构：UMA、缓存一致 UMA、分块渲染与独立 MMU；只看节点 0 */
   {
      D3D12_FEATURE_DATA_ARCHITECTURE1 a;
      memset(&a, 0, sizeof(a));
      a.NodeIndex = 0;
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE1, &a, (UINT)sizeof(a));
      d12p_feat_head(idx, flname, "architecture1", hr);
      if (SUCCEEDED(hr))
         printf(" uma=%u cc_uma=%u tbdr=%u iso_mmu=%u", a.UMA ? 1u : 0u, a.CacheCoherentUMA ? 1u : 0u,
                a.TileBasedRenderer ? 1u : 0u, a.IsolatedMMU ? 1u : 0u);
      printf("\n");
   }
   /* 最高着色器模型：max 是运行时写回的值，requested 是这次调用的输入值；一行写最后
    * 尝试的返回值 */
   {
      unsigned sm_max = 0, sm_requested = 0;
      const HRESULT hr = d12p_highest_sm(dev, &sm_max, &sm_requested);
      d12p_feat_head(idx, flname, "shader_model", hr);
      printf(" max=0x%x requested=0x%x\n", sm_max, sm_requested);
   }
   /* 每资源与每进程的 GPU 虚拟地址位数 */
   {
      D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT g;
      memset(&g, 0, sizeof(g));
      const HRESULT hr =
          dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT, &g, (UINT)sizeof(g));
      d12p_feat_head(idx, flname, "gpu_va", hr);
      if (SUCCEEDED(hr))
         printf(" per_res=%u per_proc=%u", g.MaxGPUVirtualAddressBitsPerResource,
                g.MaxGPUVirtualAddressBitsPerProcess);
      printf("\n");
   }
   /* 根签名版本：从 1.2 往下试；驱动可以降低请求的版本，写驱动写回的版本 */
   {
      HRESULT hr = E_FAIL;
      unsigned rs_max = 0;
      for (unsigned v = 0x3u; v >= 0x1u; v--) {
         D3D12_FEATURE_DATA_ROOT_SIGNATURE r;
         memset(&r, 0, sizeof(r));
         r.HighestVersion = (D3D_ROOT_SIGNATURE_VERSION)v;
         hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ROOT_SIGNATURE, &r, (UINT)sizeof(r));
         if (SUCCEEDED(hr)) {
            rs_max = (unsigned)r.HighestVersion;
            break;
         }
      }
      d12p_feat_head(idx, flname, "root_signature", hr);
      printf(" version=0x%x\n", rs_max);
   }
   /* 计算队列的高优先级 */
   {
      D3D12_FEATURE_DATA_COMMAND_QUEUE_PRIORITY q;
      memset(&q, 0, sizeof(q));
      q.CommandListType = D3D12_COMMAND_LIST_TYPE_COMPUTE;
      q.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
      const HRESULT hr =
          dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_COMMAND_QUEUE_PRIORITY, &q, (UINT)sizeof(q));
      d12p_feat_head(idx, flname, "cmd_queue_priority", hr);
      if (SUCCEEDED(hr))
         printf(" type=%u prio=%u supported=%u", (unsigned)q.CommandListType, q.Priority,
                q.PriorityForTypeIsSupported ? 1u : 0u);
      printf("\n");
   }
   /* 着色器缓存支持的各项 */
   {
      D3D12_FEATURE_DATA_SHADER_CACHE c;
      memset(&c, 0, sizeof(c));
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_CACHE, &c, (UINT)sizeof(c));
      d12p_feat_head(idx, flname, "shader_cache", hr);
      if (SUCCEEDED(hr))
         printf(" flags=0x%x", (unsigned)c.SupportFlags);
      printf("\n");
   }
}

/* D12P-DEVOBJ：设备对象的节点数、四类描述符增量、移除原因与最后一次 Release
 * 的返回值；返回时设备已释放。 */
static void
d12p_devobj_line(unsigned idx, const char *flname, ID3D12Device *dev)
{
   const unsigned nodes = dev->lpVtbl->GetNodeCount(dev);
   const unsigned inc_cbv =
       dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   const unsigned inc_smp =
       dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   const unsigned inc_rtv = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   const unsigned inc_dsv = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   const ULONG refs = dev->lpVtbl->Release(dev);
   printf("D12P-DEVOBJ a%u fl=%s nodes=%u desc_inc=%u,%u,%u,%u removed=0x%08lx refs=%lu\n", idx, flname, nodes,
          inc_cbv, inc_smp, inc_rtv, inc_dsv, (unsigned long)removed, (unsigned long)refs);
}

/* 自本进程创建起的毫秒数；取不到时写 0。用于把读数与开发板驱动日志里的时刻对照 */
static unsigned long long
d12p_proc_ms(void)
{
   FILETIME created, exited, kernel, user, now;
   ULARGE_INTEGER a, b;

   if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
      return 0;
   GetSystemTimeAsFileTime(&now);
   a.LowPart = created.dwLowDateTime;
   a.HighPart = created.dwHighDateTime;
   b.LowPart = now.dwLowDateTime;
   b.HighPart = now.dwHighDateTime;
   /* FILETIME 的单位是 100 纳秒 */
   return b.QuadPart > a.QuadPart ? (b.QuadPart - a.QuadPart) / 10000ull : 0ull;
}

/* 进程当前的句柄数与私有字节数；取不到时写 0 */
static void
d12p_proc_usage(unsigned *handles, unsigned long long *private_bytes)
{
   DWORD h = 0;
   /* 只有 EX 结构带 PrivateUsage；系统按 cb 决定写入的字段，因此传 EX 的大小 */
   PROCESS_MEMORY_COUNTERS_EX mc;

   *handles = GetProcessHandleCount(GetCurrentProcess(), &h) ? (unsigned)h : 0u;
   memset(&mc, 0, sizeof(mc));
   mc.cb = (DWORD)sizeof(mc);
   *private_bytes = K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&mc, sizeof(mc))
                        ? (unsigned long long)mc.PrivateUsage
                        : 0ull;
}

/* ---- 按类型统计本进程的句柄 ------------------------------------------------
 * 用于句柄数增长时看多出来的是什么对象（线程、事件、信号量……）。只用 SDK 声明的接口：
 * 句柄值是 4 的倍数，从 4 起逐个用 GetHandleInformation 试，成功的就是本进程打开的
 * 句柄，再用 ntdll 的 NtQueryObject（信息类 ObjectTypeInformation = 2）取类型名
 * [SDK: um/winternl.h]；返回的结构开头是一个 UNICODE_STRING 的类型名，后面是 22 个
 * 保留的 ULONG [SDK: um/winternl.h]。这里自带同布局的结构，不包含 winternl.h，
 * 因为它与本文件为 d3dkmthk.h 补的 NTSTATUS 定义冲突。类型名只取类型信息，不取对象名：
 * 取管道等对象的名字可能阻塞，取类型不会。
 * 找到的句柄数到 GetProcessHandleCount 的值即停；其它线程在扫描途中开关句柄时找不齐，
 * 扫到句柄值上限 D12P_HTYPE_SCAN_MAX 为止，typed 与 handles 不相等时就是这种情况。
 * 类型为 Thread 的句柄另记句柄值与线程 ID（GetThreadId），供 d12p_new_threads 找出
 * 新开的线程句柄指向哪个线程。 */
#define D12P_HTYPE_MAX 48           /* 记录的类型数上限；更多的类型并入 "other" */
#define D12P_HTYPE_SCAN_MAX 0x40000 /* 扫描的句柄值上限（6 万多个句柄位置） */
#define D12P_HTHREAD_MAX 64         /* 记录的线程句柄数上限；更多的只计入类型计数 */

typedef struct D12P_HTYPES {
   unsigned n;     /* t[] 中的类型数 */
   unsigned typed; /* 扫到的句柄数 */
   unsigned total; /* 扫描开始时 GetProcessHandleCount 的值 */
   struct {
      char name[32];
      unsigned count;
   } t[D12P_HTYPE_MAX];
   unsigned nthr; /* thr[] 中的线程句柄数 */
   struct {
      HANDLE h;  /* 句柄值 */
      DWORD tid; /* 句柄指向的线程 ID；句柄没有查询权限时为 0 */
   } thr[D12P_HTHREAD_MAX];
} D12P_HTYPES;

typedef struct D12P_OBJ_TYPE_INFO {
   USHORT name_len; /* 字节数，不含结尾的 0 */
   USHORT name_max;
   PWSTR name;
   ULONG reserved[22];
} D12P_OBJ_TYPE_INFO;

typedef NTSTATUS (WINAPI *PfnNtQueryObject)(HANDLE, int, void *, ULONG, ULONG *);

static void
d12p_htypes_add(D12P_HTYPES *s, const char *name)
{
   for (unsigned i = 0; i < s->n; i++) {
      if (strcmp(s->t[i].name, name) == 0) {
         s->t[i].count++;
         return;
      }
   }
   if (s->n == D12P_HTYPE_MAX) {
      /* 表满时并入最后一格 */
      snprintf(s->t[D12P_HTYPE_MAX - 1].name, sizeof(s->t[0].name), "other");
      s->t[D12P_HTYPE_MAX - 1].count++;
      return;
   }
   snprintf(s->t[s->n].name, sizeof(s->t[0].name), "%s", name);
   s->t[s->n].count = 1;
   s->n++;
}

/* 取本进程的句柄按类型的计数；取不到类型名的句柄记作 "?" */
static void
d12p_handle_types(D12P_HTYPES *s)
{
   static PfnNtQueryObject query;
   static int looked_up;
   DWORD want = 0;

   if (!looked_up) {
      HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
      looked_up = 1;
      if (ntdll != NULL)
         query = (PfnNtQueryObject)(void *)GetProcAddress(ntdll, "NtQueryObject");
   }
   memset(s, 0, sizeof(*s));
   if (!GetProcessHandleCount(GetCurrentProcess(), &want))
      want = 0;
   s->total = (unsigned)want;
   for (ULONG_PTR v = 4; v < D12P_HTYPE_SCAN_MAX && s->typed < s->total; v += 4) {
      union {
         D12P_OBJ_TYPE_INFO info;
         unsigned char raw[512];
      } buf;
      char name[32] = "?";
      DWORD flags = 0;
      ULONG len = 0;

      if (!GetHandleInformation((HANDLE)v, &flags))
         continue;
      s->typed++;
      if (query != NULL && query((HANDLE)v, 2, &buf, (ULONG)sizeof(buf), &len) >= 0 && buf.info.name != NULL) {
         /* 类型名都是 ASCII，按字符截断成单字节；空格（"ALPC Port"）写成下划线，
          * 一行读数按空格分字段 */
         const unsigned chars = buf.info.name_len / 2u;
         unsigned i = 0;
         for (; i < chars && i + 1 < sizeof(name); i++)
            name[i] = buf.info.name[i] == L' ' ? '_' : (char)buf.info.name[i];
         name[i] = '\0';
      }
      d12p_htypes_add(s, name);
      if (strcmp(name, "Thread") == 0 && s->nthr < D12P_HTHREAD_MAX) {
         s->thr[s->nthr].h = (HANDLE)v;
         s->thr[s->nthr].tid = GetThreadId((HANDLE)v);
         s->nthr++;
      }
   }
}

/* 两次统计之间按类型的差，写成 "Thread+4,Event+2"；没有差时写 "none" */
static void
d12p_htypes_diff(const D12P_HTYPES *a, const D12P_HTYPES *b, char *out, size_t cap)
{
   size_t used = 0;

   out[0] = '\0';
   for (unsigned i = 0; i < b->n; i++) {
      int before = 0;
      for (unsigned j = 0; j < a->n; j++)
         if (strcmp(a->t[j].name, b->t[i].name) == 0)
            before = (int)a->t[j].count;
      if ((int)b->t[i].count != before && used < cap)
         used += (size_t)snprintf(out + used, cap - used, "%s%s%+d", used ? "," : "", b->t[i].name,
                                  (int)b->t[i].count - before);
   }
   for (unsigned j = 0; j < a->n; j++) {
      int present = 0;
      for (unsigned i = 0; i < b->n; i++)
         if (strcmp(a->t[j].name, b->t[i].name) == 0)
            present = 1;
      if (!present && used < cap)
         used += (size_t)snprintf(out + used, cap - used, "%s%s-%u", used ? "," : "", a->t[j].name, a->t[j].count);
   }
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

/* ---- 本进程的线程与起始地址 ------------------------------------------------
 * 用于句柄数增长时看新起的线程从哪个模块开始运行。线程表取 CreateToolhelp32Snapshot
 * 的 TH32CS_SNAPTHREAD（系统中所有线程），按本进程的 ID 过滤 [SDK: um/tlhelp32.h]。
 * 起始地址取 ntdll 的 NtQueryInformationThread [SDK: um/winternl.h]，信息类
 * ThreadQuerySetWin32StartAddress = 9 [SDK: km/ntddk.h]（用户态 SDK 的枚举不列这一项，
 * 因此按 WDK 的取值写成常量），结果是建线程时交给系统的入口地址；地址所在的模块用
 * GetModuleHandleExW 的 GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 取，加
 * GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 不改模块的引用计数 [SDK: um/libloaderapi.h]。
 * 经 C 运行库建的线程（_beginthreadex）入口落在运行库的模块里，不是调用者的模块。 */
#define D12P_THREAD_MAX 256         /* 记录的线程 ID 数上限 */
#define D12P_THREAD_START_CLASS 9   /* ThreadQuerySetWin32StartAddress */
#define D12P_NEWTHR_MAX 8           /* 一段里写出起始地址的新线程数上限 */

typedef struct D12P_THREADS {
   unsigned n;     /* tid[] 中的线程数 */
   unsigned total; /* 快照中本进程的线程数，超过上限时大于 n；取不到快照时为 0 */
   DWORD tid[D12P_THREAD_MAX];
} D12P_THREADS;

typedef NTSTATUS (WINAPI *PfnNtQueryInformationThread)(HANDLE, int, void *, ULONG, ULONG *);

/* 取本进程的线程 ID 表。快照句柄在返回前关闭，不留下句柄 */
static void
d12p_threads(D12P_THREADS *s)
{
   const DWORD pid = GetCurrentProcessId();
   THREADENTRY32 te;
   HANDLE snap;

   memset(s, 0, sizeof(*s));
   snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
   if (snap == INVALID_HANDLE_VALUE)
      return;
   memset(&te, 0, sizeof(te));
   te.dwSize = (DWORD)sizeof(te);
   for (BOOL more = Thread32First(snap, &te); more; more = Thread32Next(snap, &te)) {
      if (te.th32OwnerProcessID != pid)
         continue;
      if (s->n < D12P_THREAD_MAX)
         s->tid[s->n++] = te.th32ThreadID;
      s->total++;
   }
   CloseHandle(snap);
}

static int
d12p_threads_has(const D12P_THREADS *s, DWORD tid)
{
   for (unsigned i = 0; i < s->n; i++)
      if (s->tid[i] == tid)
         return 1;
   return 0;
}

/* 线程的起始地址写成 "<模块名>+0x<偏移>"；地址不在已装载的模块里时写 "0x<地址>"；
 * 取不到时写 "?0x<NTSTATUS>"（没有可用的句柄时为 "?"）。先用本进程持有的句柄 h 查
 * （可为 NULL），权限不够时按线程 ID 用 OpenThread 开一个只查询的句柄，查完即关。 */
static void
d12p_thread_start(HANDLE h, DWORD tid, char *out, size_t cap)
{
   static PfnNtQueryInformationThread query;
   static int looked_up;
   void *start = NULL;
   NTSTATUS st = (NTSTATUS)0xC0000008L; /* STATUS_INVALID_HANDLE：两种句柄都没有时 */
   int tried = 0;
   HMODULE mod = NULL;

   if (!looked_up) {
      HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
      looked_up = 1;
      if (ntdll != NULL)
         query = (PfnNtQueryInformationThread)(void *)GetProcAddress(ntdll, "NtQueryInformationThread");
   }
   if (query == NULL) {
      snprintf(out, cap, "?");
      return;
   }
   if (h != NULL) {
      st = query(h, D12P_THREAD_START_CLASS, &start, (ULONG)sizeof(start), NULL);
      tried = 1;
   }
   if (st < 0 && tid != 0) {
      HANDLE th = OpenThread(THREAD_QUERY_INFORMATION, FALSE, tid);
      if (th != NULL) {
         st = query(th, D12P_THREAD_START_CLASS, &start, (ULONG)sizeof(start), NULL);
         tried = 1;
         CloseHandle(th);
      }
   }
   if (st < 0) {
      if (tried)
         snprintf(out, cap, "?0x%08lx", (unsigned long)st);
      else
         snprintf(out, cap, "?");
      return;
   }
   if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)start, &mod) &&
       mod != NULL) {
      WCHAR path[MAX_PATH];
      const WCHAR *base = path;
      char name[64];
      const DWORD len = GetModuleFileNameW(mod, path, MAX_PATH);

      if (len == 0 || len >= MAX_PATH)
         path[0] = L'\0';
      for (const WCHAR *p = path; *p != L'\0'; p++)
         if (*p == L'\\' || *p == L'/')
            base = p + 1;
      d12p_w2u(base, name, sizeof(name));
      /* 一行读数按空格分字段，模块名里的空格写成下划线 */
      for (char *p = name; *p != '\0'; p++)
         if (*p == ' ')
            *p = '_';
      snprintf(out, cap, "%s+0x%llx", name[0] ? name : "?",
               (unsigned long long)((ULONG_PTR)start - (ULONG_PTR)mod));
   } else {
      snprintf(out, cap, "0x%llx", (unsigned long long)(ULONG_PTR)start);
   }
}

/* 两份读数 a、b 之间新出现的线程，每个写成 "<线程 ID>:<起始地址>:<状态>"，以逗号分隔。
 * 收两种：b 的线程表里有、a 的线程表里没有的线程；b 新开的线程句柄（a 里没有同值同线程的
 * 句柄）指向的线程。<状态> 以 "+" 连接：new（取 a 时还没有这个线程）或 old（取 a 时已在）；
 * run（取 b 时还在运行）或 gone（已退出，只剩句柄）；h 表示本进程在 b 新开了它的句柄。
 * 没有时写 "none"；多于 D12P_NEWTHR_MAX 个时写前几个，再写 "+<余下个数>more"。
 * 查起始地址时可能开关一个只查询的线程句柄，返回前都已关闭。 */
static void
d12p_new_threads(const D12P_THREADS *ta, const D12P_HTYPES *ha, const D12P_THREADS *tb, const D12P_HTYPES *hb,
                 char *out, size_t cap)
{
   struct {
      DWORD tid;
      HANDLE h; /* b 持有的、指向它的句柄；没有时为 NULL */
      int held_new;
   } c[D12P_NEWTHR_MAX];
   unsigned nc = 0, extra = 0;
   size_t used = 0;

   out[0] = '\0';
   for (unsigned i = 0; i < tb->n; i++) {
      if (d12p_threads_has(ta, tb->tid[i]))
         continue;
      if (nc < D12P_NEWTHR_MAX) {
         c[nc].tid = tb->tid[i];
         c[nc].h = NULL;
         c[nc].held_new = 0;
         nc++;
      } else {
         extra++;
      }
   }
   for (unsigned i = 0; i < hb->nthr; i++) {
      int seen = 0, listed = 0;

      for (unsigned j = 0; j < ha->nthr; j++)
         if (ha->thr[j].h == hb->thr[i].h && ha->thr[j].tid == hb->thr[i].tid)
            seen = 1;
      for (unsigned k = 0; k < nc; k++) {
         if (c[k].tid == hb->thr[i].tid && hb->thr[i].tid != 0) {
            listed = 1;
            c[k].h = hb->thr[i].h;
            if (!seen)
               c[k].held_new = 1;
         }
      }
      if (seen || listed)
         continue;
      if (nc < D12P_NEWTHR_MAX) {
         c[nc].tid = hb->thr[i].tid;
         c[nc].h = hb->thr[i].h;
         c[nc].held_new = 1;
         nc++;
      } else {
         extra++;
      }
   }
   for (unsigned k = 0; k < nc && used < cap; k++) {
      char start[96];

      d12p_thread_start(c[k].h, c[k].tid, start, sizeof(start));
      if (c[k].tid == 0) {
         /* 句柄没有查询权限，取不到线程 ID，也就无从判断新旧与是否在运行 */
         used += (size_t)snprintf(out + used, cap - used, "%s0:%s:noaccess+h", used ? "," : "", start);
         continue;
      }
      used += (size_t)snprintf(out + used, cap - used, "%s%lu:%s:%s+%s%s", used ? "," : "", (unsigned long)c[k].tid,
                               start, d12p_threads_has(ta, c[k].tid) ? "old" : "new",
                               d12p_threads_has(tb, c[k].tid) ? "run" : "gone", c[k].held_new ? "+h" : "");
   }
   if (extra != 0 && used < cap)
      snprintf(out + used, cap - used, ",+%umore", extra);
   if (out[0] == '\0')
      snprintf(out, cap, "none");
}

/* 一组建拆循环的结果。-device 的 -loop 与 -devloop 共用。 */
typedef struct D12P_LOOPSTAT {
   unsigned ok;         /* 建出的次数，不含预热 */
   unsigned first_fail; /* 第一个失败的序号，0 表示预热那一次失败 */
   int have_fail;
   int warm_ok;
   unsigned long fail_hr;
   unsigned handles0, handles1;     /* 循环前后的句柄数 */
   unsigned long long priv0, priv1; /* 循环前后的私有字节数 */
} D12P_LOOPSTAT;

/* 建拆设备 n 次：先建拆一次预热，记下进程用量，再建拆 n 次，再记一次。
 * 预热不计入 ok，用量也取自预热之后：第一次建会装载 DLL 并建立运行时缓存，计入前后
 * 的差值会被读成增长。 */
static void
d12p_create_destroy(D12P_LOOPSTAT *st, unsigned n, unsigned fl, IUnknown *adapter,
                    PfnD3D12CreateDevice create12)
{
   ID3D12Device *dev = NULL;

   memset(st, 0, sizeof(*st));
   HRESULT hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
   st->warm_ok = SUCCEEDED(hr) && dev != NULL;
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   if (!st->warm_ok) {
      st->have_fail = 1;
      st->fail_hr = (unsigned long)hr;
   }
   d12p_proc_usage(&st->handles0, &st->priv0);
   for (unsigned i = 1; i <= n; i++) {
      dev = NULL;
      hr = create12(adapter, (D3D_FEATURE_LEVEL)fl, &IID_ID3D12Device, (void **)&dev);
      if (SUCCEEDED(hr) && dev != NULL) {
         st->ok++;
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (!st->have_fail) {
         st->have_fail = 1;
         st->first_fail = i;
         st->fail_hr = (unsigned long)hr;
      }
   }
   d12p_proc_usage(&st->handles1, &st->priv1);
}

/* first_fail 字段：第一个失败的序号与返回值，全部建出时为 - */
static void
d12p_print_first_fail(const D12P_LOOPSTAT *st)
{
   if (st->have_fail)
      printf("%u:0x%08lx", st->first_fail, st->fail_hr);
   else
      printf("-");
}

/* -device 的建拆循环行。返回 1 = 预热与 g_loop_n 次都建出。 */
static int
d12p_loop(unsigned idx, const char *flname, unsigned fl, IUnknown *adapter, PfnD3D12CreateDevice create12)
{
   D12P_LOOPSTAT st;

   d12p_create_destroy(&st, g_loop_n, fl, adapter, create12);
   printf("D12P-LOOP a%u fl=%s n=%u ok=%u first_fail=", idx, flname, g_loop_n, st.ok);
   d12p_print_first_fail(&st);
   printf(" handles=%u->%u private_kb=%llu->%llu\n", st.handles0, st.handles1, st.priv0 / 1024ull,
          st.priv1 / 1024ull);
   return st.warm_ok && st.ok == g_loop_n;
}

/* -device：每个目标适配器按两个核心级各建一次设备，对建出的设备打能力行与设备对象行，
 * 再对第一个建出的等级做建拆循环。返回 1 = 跑过的循环都建出。 */
static int
d12p_device_mode(PfnD3D12CreateDevice create12)
{
   static const struct { const char *name; unsigned fl; } levels[2] = {
      { "1_0_core", D3D_FEATURE_LEVEL_1_0_CORE },
      { "1_0_generic", D3D_FEATURE_LEVEL_1_0_GENERIC },
   };
   int ran_loop = 0, all_ok = 1;

   for (unsigned i = 0; i < g_nad; i++) {
      const char *first_name = NULL;
      unsigned first_fl = 0;
      for (int f = 0; f < 2; f++) {
         D12P_DLLNOTES notes;
         ID3D12Device *dev = NULL;
         char lb[1024], ub[1024];
         unsigned long long us = 0;
         const HRESULT hr =
             d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, levels[f].fl, &notes, &dev, &us);
         printf("D12P-CREATE a%u via=dxgi fl=%s hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", i + 1u,
                levels[f].name, (unsigned long)hr, d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
                d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
         if (dev == NULL)
            continue;
         d12p_feat_lines(i + 1u, levels[f].name, dev);
         d12p_devobj_line(i + 1u, levels[f].name, dev); /* 内部释放设备 */
         if (first_name == NULL) {
            first_name = levels[f].name;
            first_fl = levels[f].fl;
         }
      }
      /* 第 2 步一次也没建出的适配器不做循环 */
      if (first_name != NULL) {
         ran_loop = 1;
         if (!d12p_loop(i + 1u, first_name, first_fl, (IUnknown *)g_ad[i].dxgi, create12))
            all_ok = 0;
      }
   }
   if (ran_loop)
      d12p_test("device_loop", all_ok, all_ok ? "" : "a create/destroy iteration failed");
   else
      fprintf(stderr, "d3d12probe: no device was created, -device loop skipped\n");
   return all_ok;
}

/* -devloop：对每个目标适配器按 1_0_CORE 建拆设备 g_devloop_n 次，不查能力。返回 1 =
 * 跑过的循环都建出。
 * 调用条件：g_nad 至少为 1。g_nad 为 0 时，main 写出原因并计入 fail，不调用本函数。
 * 只打印前后两次的句柄数与私有字节数，不判定增长：模块装载与堆缓存会让差值抖动，
 * 判定条件只看建出次数；前后两次的数值留给人工与同一进程的其它适配器对照。 */
static int
d12p_devloop_mode(PfnD3D12CreateDevice create12)
{
   int all_ok = 1;

   for (unsigned i = 0; i < g_nad; i++) {
      D12P_LOOPSTAT st;

      d12p_create_destroy(&st, g_devloop_n, D3D_FEATURE_LEVEL_1_0_CORE, (IUnknown *)g_ad[i].dxgi, create12);
      printf("D12P-DEVLOOP a%u fl=1_0_core n=%u ok=%u first_fail=", i + 1u, g_devloop_n, st.ok);
      d12p_print_first_fail(&st);
      printf(" handles=%u->%u private_bytes=%llu->%llu\n", st.handles0, st.handles1, st.priv0, st.priv1);
      if (!st.warm_ok || st.ok != g_devloop_n)
         all_ok = 0;
   }
   d12p_test("devloop", all_ok, all_ok ? "" : "a create/destroy iteration failed");
   return all_ok;
}

/* 适配器入表（取得引用），表满时释放并丢弃 */
static void
d12p_take_adapter(IDXGIAdapter1 *a)
{
   if (g_nad >= D12P_MAX_AD) {
      a->lpVtbl->Release(a);
      return;
   }
   DXGI_ADAPTER_DESC1 d;
   memset(&d, 0, sizeof(d));
   if (SUCCEEDED(a->lpVtbl->GetDesc1(a, &d))) {
      /* -device、-devloop、-mem、-pso、-queue、-bind、-cmd、-compute、-hang、-tex、-sm6、-bgp、-vcaps、-vres、-vdec、-vhist、
       * -vdeclegacy、-vdecjpeg、-venc、-vproc、-vlut 与 -vaux 要测的是本项目装在硬件上的驱动：软件适配器（Basic Render
       * Driver）除 -warp 指定的 WARP 适配器外都不是目标，释放后不入表（WARP 没有视频，视频组不与 -warp 同用）。 */
      if ((g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_hang || g_tex || g_sm6 ||
           g_bgp || g_vcaps || g_vres || g_vdec || g_vhist || g_vdeclegacy || g_vdecjpeg || g_venc || g_vproc || g_vlut || g_vaux) &&
          !g_warp &&
          (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
         a->lpVtbl->Release(a);
         return;
      }
      /* -adapter：first 只留第一个硬件适配器（表里已有一个，或这一个是软件适配器时放弃），
       * <high>:<low> 只留 LUID 相同的那一个 */
      if ((g_adapter_pick == D12P_PICK_FIRST && (g_nad != 0 || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))) ||
          (g_adapter_pick == D12P_PICK_LUID && ((uint32_t)d.AdapterLuid.HighPart != g_adapter_luid_hi ||
                                                (uint32_t)d.AdapterLuid.LowPart != g_adapter_luid_lo))) {
         g_adapter_dropped++;
         a->lpVtbl->Release(a);
         return;
      }
      D12P_ADAPTER *p = &g_ad[g_nad++];
      p->dxgi = a;
      p->luid = d.AdapterLuid;
      d12p_w2u(d.Description, p->desc, sizeof(p->desc));
      p->ven = d.VendorId;
      p->dev = d.DeviceId;
      p->software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? 1 : 0;
   } else {
      a->lpVtbl->Release(a);
   }
}

/* D12P-ADAPTER：枚举 DXGI（-warp 下只取 WARP 适配器）。返回枚举是否可用。 */
static int
d12p_enum_dxgi(void)
{
   IDXGIFactory1 *fac = NULL;
   const int fac_ok = SUCCEEDED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac));
   g_nad = 0;
   if (fac_ok) {
      if (g_warp) {
         IDXGIFactory4 *fac4 = NULL;
         if (SUCCEEDED(fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory4, (void **)&fac4))) {
            IDXGIAdapter1 *a = NULL;
            if (SUCCEEDED(fac4->lpVtbl->EnumWarpAdapter(fac4, &IID_IDXGIAdapter1, (void **)&a)))
               d12p_take_adapter(a); /* 引用交给 g_ad */
            fac4->lpVtbl->Release(fac4);
         }
      } else {
         for (unsigned i = 0; g_nad < D12P_MAX_AD; i++) {
            IDXGIAdapter1 *a = NULL;
            if (fac->lpVtbl->EnumAdapters1(fac, (UINT)i, &a) != S_OK)
               break;
            d12p_take_adapter(a);
         }
      }
   }
   for (unsigned i = 0; i < g_nad; i++) {
      const D12P_ADAPTER *p = &g_ad[i];
      printf("D12P-ADAPTER a%u luid=%x:%x desc=\"%s\" ven=0x%x dev=0x%x software=%u\n",
             i + 1u, (unsigned)p->luid.HighPart, (unsigned)p->luid.LowPart, p->desc, p->ven, p->dev,
             (unsigned)p->software);
   }
   /* -adapter 的选法与放弃的个数：表里只剩一行 D12P-ADAPTER 时，读者据此知道是有意选的 */
   if (g_adapter_pick == D12P_PICK_FIRST)
      printf("D12P-ADAPTER-PICK mode=first kept=%u dropped=%u\n", g_nad, g_adapter_dropped);
   else if (g_adapter_pick == D12P_PICK_LUID)
      printf("D12P-ADAPTER-PICK mode=luid luid=%x:%x kept=%u dropped=%u\n", (unsigned)g_adapter_luid_hi,
             (unsigned)g_adapter_luid_lo, g_nad, g_adapter_dropped);
   return fac_ok && g_nad >= 1;
}

/* D12P-KMT：一个适配器四个接口的用户态驱动文件名。返回适配器是否打开成功。 */
static int
d12p_kmt_line(unsigned idx, const LUID *luid)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = *luid;
   const NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   const int open_ok = (st == 0);
   printf("D12P-KMT a%u", idx);
   for (unsigned v = (unsigned)KMTUMDVERSION_DX9; v <= (unsigned)KMTUMDVERSION_DX12; v++) {
      /* 打开失败时四项都打打开的返回码；查询失败打 status_ 码（被测结果） */
      char buf[D12P_NAME_LEN];
      buf[0] = '\0';
      NTSTATUS q = st;
      if (open_ok) {
         D3DKMT_UMDFILENAMEINFO u;
         D3DKMT_QUERYADAPTERINFO qi;
         memset(&u, 0, sizeof(u));
         memset(&qi, 0, sizeof(qi));
         u.Version = (KMTUMDVERSION)v;
         qi.hAdapter = oa.hAdapter;
         qi.Type = KMTQAITYPE_UMDRIVERNAME;
         qi.pPrivateDriverData = &u;
         qi.PrivateDriverDataSize = (UINT)sizeof(u);
         q = D3DKMTQueryAdapterInfo(&qi);
         if (q == 0) {
            u.UmdFileName[MAX_PATH - 1] = 0;
            d12p_w2u(u.UmdFileName, buf, sizeof(buf));
         }
      }
      if (q == 0)
         printf(" umd%u=%s", v + 9u, buf); /* umd9 ～ umd12 */
      else
         printf(" umd%u=status_0x%08lx", v + 9u, (unsigned long)q);
   }
   printf("\n");
   if (open_ok) {
      D3DKMT_CLOSEADAPTER ca;
      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = oa.hAdapter;
      D3DKMTCloseAdapter(&ca);
   }
   return open_ok;
}

/* ---- DXCore 步骤 ---------------------------------------------------------- */

static const struct { const char *name; const GUID *guid; } D12P_DXC_ATTRS[4] = {
   { "d3d11_graphics",     &D12P_ATTR_D3D11_GRAPHICS },
   { "d3d12_graphics",     &D12P_ATTR_D3D12_GRAPHICS },
   { "d3d12_core_compute", &D12P_ATTR_D3D12_CORE_COMPUTE },
   { "d3d12_generic_ml",   &D12P_ATTR_D3D12_GENERIC_ML },
};

/* 按四个属性各取一次适配器列表，打 D12P-DXCORE 行。返回 1 = 四个列表都取得。 */
static int
d12p_enum_dxcore(D12P_DXC_FACTORY *dcf, D12P_DXC_LIST *lists[4], HRESULT *hrs)
{
   int all = (dcf != NULL);
   for (int k = 0; k < 4; k++) {
      hrs[k] = E_FAIL;
      lists[k] = NULL;
      if (all)
         hrs[k] = dcf->lpVtbl->CreateAdapterList(dcf, 1, D12P_DXC_ATTRS[k].guid,
                                                 &D12P_IID_IDXCoreAdapterList, (void **)&lists[k]);
      unsigned cnt = 0;
      if (lists[k] != NULL)
         cnt = lists[k]->lpVtbl->GetAdapterCount(lists[k]);
      printf("D12P-DXCORE attr=%s hr=0x%08lx count=%u luids=", D12P_DXC_ATTRS[k].name,
             (unsigned long)hrs[k], cnt);
      for (unsigned j = 0; j < cnt; j++) {
         D12P_DXC_ADAPTER *ca = NULL;
         LUID l;
         memset(&l, 0, sizeof(l));
         if (lists[k]->lpVtbl->GetAdapter(lists[k], j, &D12P_IID_IDXCoreAdapter, (void **)&ca) == S_OK &&
             SUCCEEDED(ca->lpVtbl->GetProperty(ca, D12P_DXC_PROP_INSTANCELUID, sizeof(l), &l)))
            printf("%s%x:%x", j ? "," : "", (unsigned)l.HighPart, (unsigned)l.LowPart);
         else
            printf("%snull", j ? "," : "");
         if (ca != NULL)
            ca->lpVtbl->Release(ca);
      }
      printf("\n");
      if (!SUCCEEDED(hrs[k]))
         all = 0;
   }
   return all;
}

/* ---- 各组共用的缓冲与队列 -------------------------------------------------- */

/* 缓冲的资源描述：一维、未知格式、行主序、一个样本；其余字段为缺省值 */
static void
d12p_buffer_desc(D3D12_RESOURCE_DESC *desc, UINT64 bytes, D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc->Width = bytes;
   desc->Height = 1;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = 1;
   desc->Format = DXGI_FORMAT_UNKNOWN;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc->Flags = flags;
}

/* 提交缓冲。初始状态按堆类型取：上传堆 GENERIC_READ，回读堆 COPY_DEST，默认堆 COMMON
 * （D3D12 对前两种堆各只接受这一个初始状态；缓冲在 COMMON 下可直接做拷贝）。
 * flags 放在资源描述上：默认堆的缓冲带 ALLOW_UNORDERED_ACCESS 才能建 UAV。 */
static HRESULT
d12p_buffer_create(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
                   ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_STATES init;

   memset(&props, 0, sizeof(props));
   props.Type = type;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, flags);
   switch (type) {
   case D3D12_HEAP_TYPE_UPLOAD:
      init = D3D12_RESOURCE_STATE_GENERIC_READ;
      break;
   case D3D12_HEAP_TYPE_READBACK:
      init = D3D12_RESOURCE_STATE_COPY_DEST;
      break;
   default:
      init = D3D12_RESOURCE_STATE_COMMON;
      break;
   }
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc, init, NULL,
                                               &IID_ID3D12Resource, (void **)out);
}

/* 建一个队列：普通优先级、无标志、节点掩码 0（单适配器） */
static HRESULT
d12p_queue_create(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandQueue **out)
{
   D3D12_COMMAND_QUEUE_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
   desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
   desc.NodeMask = 0;
   return dev->lpVtbl->CreateCommandQueue(dev, &desc, &IID_ID3D12CommandQueue, (void **)out);
}

/* ---- 子测试的公共运行器 ----------------------------------------------------
 * -mem、-pso、-queue、-bind、-cmd、-compute 与 -tex 各是一张子测试表，都由
 * d12p_run_group 运行：每个目标适配器建一次 1_0_CORE 设备，依次运行表里的子测试。
 *
 * 建视图一类入口没有返回值，运行时拒绝调用或驱动回 E_INVALIDARG 时把设备标成已移除，
 * 此后这台设备上的调用一律返回 DXGI_ERROR_DEVICE_REMOVED。为使每个子测试的结果只
 * 反映它自己，每个子测试开始前查 GetDeviceRemovedReason：不是 S_OK 时写一行原因
 * （含上一个子测试的名字），释放这台设备，重新建一台并重新查能力，再运行。各子测试
 * 只在自己内部建拆对象，设备之外没有跨子测试的对象。换不出可用的设备时这个子测试
 * 记失败（没有测到不能当作通过），原因写换设备的返回值，下一个子测试开始前再试。 */

/* 子测试能用到的、与设备同寿命的事实 */
typedef struct D12P_CTX {
   IDXGIAdapter1 *dxgi; /* 设备所在的适配器；引用归适配器表 */
   D12P_DEVCAPS caps;   /* 每台设备查一次；换新设备后重查 */
} D12P_CTX;

/* 一个子测试。两个入口填一个：不看能力与适配器的填 run，要看的填 run_ctx。 */
typedef struct D12P_SUBTEST {
   const char *name;
   void (*run)(unsigned idx, ID3D12Device *dev);
   void (*run_ctx)(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
} D12P_SUBTEST;

/* 一组子测试。gate 可为空；不为空时在设备建出后调用一次，返回 0 表示这个适配器上
 * 整组不运行（gate 自己写出原因行与各子测试的 SKIP 行）。 */
typedef struct D12P_GROUP {
   const D12P_SUBTEST *tests;
   unsigned n;
   int (*gate)(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
} D12P_GROUP;

/* 一个子测试没有运行：打一行 SKIP 与原因的 hr，不判定、不计数 */
static void
d12p_skip_line(const char *name, unsigned idx, unsigned long hr)
{
   printf("TEST %-12s SKIP a%u hr=0x%08lx\n", name, idx, hr);
   g_test_reported = 1;
}

/* 能力行：各组按这几项选期望与写法。core 是 d12p_caps_core_only 的结果。 */
static void
d12p_caps_line(unsigned idx, const D12P_DEVCAPS *caps)
{
   printf("D12P-DEV a%u caps fl_hr=0x%08lx max_fl=0x%x opt_hr=0x%08lx binding_tier=%u opt19_hr=0x%08lx "
          "custom_heap=%u core=%d forced_core=%d\n",
          idx, (unsigned long)caps->fl_hr, caps->max_fl, (unsigned long)caps->opt_hr, caps->binding_tier,
          (unsigned long)caps->opt19_hr, caps->custom_heap, d12p_caps_core_only(caps), g_core);
}

/* 子测试 next 开始前核对设备。设备可用时返回 1。设备已被移除（或上一次没有换成）时
 * 换一台新设备：写移除原因行（prev 是上一个运行过的子测试，还没有运行过时是
 * "create"）与换设备行，成功时重查能力并返回 1；失败时 *dev 为空，next 记失败
 * （原因写建设备的返回值或新设备的移除原因），返回 0。
 * 换设备行的 refs 是旧设备最后一次 Release 的返回值，这一次没有释放旧设备时写 -。
 * 不为 0 表示还有对象引用着旧设备：运行时对同一适配器只保留一台设备，旧设备没有
 * 销毁时 D3D12CreateDevice 返回 DXGI_ERROR_DEVICE_REMOVED（电脑上实测）。 */
static int
d12p_group_device(PfnD3D12CreateDevice create12, unsigned idx, D12P_CTX *ctx, ID3D12Device **dev,
                  const char *prev, const char *next)
{
   char refs_txt[16] = "-";
   char why[160];

   if (*dev != NULL) {
      const HRESULT removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);

      if (removed == S_OK)
         return 1;
      printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
      snprintf(refs_txt, sizeof(refs_txt), "%lu", (unsigned long)(*dev)->lpVtbl->Release(*dev));
      *dev = NULL;
   }

   const unsigned long long t0 = d12p_ticks();
   HRESULT hr = create12((IUnknown *)ctx->dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &IID_ID3D12Device, (void **)dev);
   const unsigned long long us = d12p_us_since(t0);
   HRESULT removed = S_OK;

   if (SUCCEEDED(hr) && *dev != NULL)
      removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);
   else if (SUCCEEDED(hr))
      hr = E_FAIL;
   printf("D12P-DEV a%u device recreated for %s refs=%s hr=0x%08lx removed=0x%08lx us=%llu\n", idx, next,
          refs_txt, (unsigned long)hr, (unsigned long)removed, us);
   if (FAILED(hr) || removed != S_OK) {
      if (*dev != NULL)
         (*dev)->lpVtbl->Release(*dev);
      *dev = NULL;
      snprintf(why, sizeof(why), "no usable device after %s: recreate hr=0x%08lx removed=0x%08lx", prev,
               (unsigned long)hr, (unsigned long)removed);
      d12p_test(next, 0, why);
      return 0;
   }
   d12p_devcaps(*dev, &ctx->caps);
   d12p_caps_line(idx, &ctx->caps);
   return 1;
}

/* ---- D3D12 调试层（-debuglayer：尽力打开，缺失时打印原因并继续） ------------
 * -sm6 与访问 GPU 的视频组共用。调试层要在建设备之前打开，由 main 在运行这些组之前
 * 调用一次 d12p_debug_layer_enable。消息排空读设备自己的 ID3D12InfoQueue（调试层把
 * 消息存进设备的队列；接口、消息结构、严重级枚举与 IID 都来自 d3d12sdklayers.h，
 * 本程序已含 initguid.h，IID 有定义）。
 * 每个子项结束时逐条打印 D12P-DBG <严重级> <ID> <文字>（严重级取 D3D12_MESSAGE_
 * SEVERITY 的数值：0=CORRUPTION、1=ERROR、2=WARNING、3=INFO、4=MESSAGE），打印后
 * 清空队列；队列空时不打行。运行时在交给驱动之前拒绝的调用（例如着色器要求的特性
 * 位设备没有报）只在这里写出原因，驱动日志里没有对应的行。 */

static int g_debuglayer; /* 给了 -debuglayer：建设备前开调试层，每个子项末打 D12P-DBG */

/* 打开调试层，返回 D3D12GetDebugInterface 的结果；缺 d3d12SDKLayers.dll 时为失败值。
 * 不打印：-gsh 与 -debuglayer 各用自己的行格式。 */
static HRESULT
d12p_debug_layer_open(void)
{
   ID3D12Debug *dbg = NULL;
   HRESULT hr = D3D12GetDebugInterface(&IID_ID3D12Debug, (void **)&dbg);

   if (SUCCEEDED(hr) && dbg == NULL)
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr))
      dbg->lpVtbl->EnableDebugLayer(dbg);
   if (dbg != NULL)
      dbg->lpVtbl->Release(dbg);
   return hr;
}

static void
d12p_debug_layer_enable(void)
{
   const HRESULT hr = d12p_debug_layer_open();

   if (SUCCEEDED(hr))
      printf("D12P-DBG debug_layer=on hr=0x%08lx\n", (unsigned long)hr);
   else
      printf("D12P-DBG debug_layer=unavailable hr=0x%08lx "
             "object=D3D12GetDebugInterface field=SDK_layers value=absent\n", (unsigned long)hr);
}

/* 把设备信息队列里存着的消息逐条打 D12P-DBG 行并清空队列；取不到信息队列（设备
 * 为空、QI 失败或没给 -debuglayer）时什么也不做 */
static void
d12p_debug_drain(ID3D12Device *dev)
{
   ID3D12InfoQueue *iq = NULL;
   UINT64 n;

   if (!g_debuglayer || dev == NULL ||
       FAILED(dev->lpVtbl->QueryInterface(dev, &IID_ID3D12InfoQueue, (void **)&iq)) || iq == NULL)
      return;
   n = iq->lpVtbl->GetNumStoredMessages(iq);
   for (UINT64 i = 0; i < n; i++) {
      SIZE_T len = 0;
      D3D12_MESSAGE *m;

      if (FAILED(iq->lpVtbl->GetMessage(iq, i, NULL, &len)) || len == 0u)
         continue;
      m = (D3D12_MESSAGE *)malloc(len);
      if (m == NULL)
         break;
      if (SUCCEEDED(iq->lpVtbl->GetMessage(iq, i, m, &len)) && m->pDescription != NULL)
         printf("D12P-DBG %u %lu %s\n", (unsigned)m->Severity, (unsigned long)m->ID, m->pDescription);
      free(m);
   }
   iq->lpVtbl->ClearStoredMessages(iq);
   iq->lpVtbl->Release(iq);
}

/* 运行一组子测试。建不成设备时各子测试打 SKIP 与建设备的 hr，不计入 RESULT 的 pass
 * 与 fail。返回 1 = 至少一个适配器上运行了子测试。给了 -debuglayer 时（只有 -sm6
 * 走到这里）建设备之后与每个子项结束时排空一次调试层消息；换设备在下一项开始时
 * 进行，旧设备的消息已在上一项末排空。 */
static int
d12p_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   int ran = 0;

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0;
      const char *prev = "create";
      const HRESULT hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &notes,
                                       &dev, &us);

      printf("D12P-CREATE a%u via=dxgi fl=1_0_core hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx,
             (unsigned long)hr, d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         for (unsigned t = 0; t < group->n; t++)
            d12p_skip_line(group->tests[t].name, idx, (unsigned long)hr);
         continue;
      }
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;
      d12p_devcaps(dev, &ctx.caps);
      d12p_caps_line(idx, &ctx.caps);
      d12p_debug_drain(dev);
      if (group->gate != NULL && !group->gate(idx, dev, &ctx)) {
         dev->lpVtbl->Release(dev);
         continue;
      }
      ran = 1;
      for (unsigned t = 0; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (!d12p_group_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         d12p_debug_drain(dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }
   return ran;
}

static void
d12p_usage(void)
{
   printf("d3d12probe - D3D12 adapter and compute probe\n"
          "\n"
          "Usage: d3d12probe [-caps | -device [-loop <n>] | -devloop <n> | -mem | -pso | -queue | -bind | -cmd | -compute | -hang [<ms>] [-dry [-remove]] | -tex | -sm6 | -gfx [-gfxloop <n>] | -draw | -qry | -indir | -pred | -istat | -input | -gts | -gsh | -ebar | -tile [-t <ms>] | -rtas [-force] [-t <ms>] | -rq [-force] [-t <ms>] | -rtp [-t <ms>] | -omm | -x12 | -mesh | -adv | -dbt | -sfb | -rplayers | -present | -etw [-hold <ms>] | -tools | -handletypes | -dflip [-seconds <n>] [-size <n>] | -cache [-second] | -bgp | -share [-d3d11] | -sharefence [-t <ms>] [-childdelay <ms>] [-childnoise <bytes>] | -on12] [-warp] [-core] [-agility <dir> -agilityver <n>] [-only <names>] [-adapter first|<high>:<low>] [-coldcache] [-fresh] [-h]\n"
          "       d3d12probe [-vcaps] [-vres] [-vdec] [-vhist] [-vdeclegacy] [-vdecjpeg] [-venc] [-vproc] [-vlut] [-vaux] [-vpure] [-Luid <high>:<low>] [-expect-h264|-expect-hevc|-expect-av1|-expect-h264e|-expect-hevce|-expect-h264ltr <on|off>] [-debuglayer]...\n"
          "       d3d12probe -h264|-hevc|-vp9|-av1 -file <stream> -via d3d12 [-md5 <list>] [-md5all <md5>] [-obu annexb|section5] [-save <dir>] [-Luid <high>:<low>] [-debuglayer]\n"
          "  -caps  (default) list DXGI and DXCore adapters, KMT user-mode driver names,\n"
          "         D3D12CreateDevice results at four feature levels with DLL load notes,\n"
          "         device capabilities, and D3D-related modules in this process\n"
          "  -device create a device at 1_0_CORE and 1_0_GENERIC on every hardware\n"
          "         adapter, print CheckFeatureSupport results and device object facts,\n"
          "         then create and destroy one device n times\n"
          "  -loop <n>  create/destroy iterations for -device (1-1000, default 50)\n"
          "  -devloop <n>  only create and destroy a device n times (1-1000), printing the\n"
          "         process handle count and private bytes before and after; exclusive with\n"
          "         -device\n"
          "  -mem   create a device at 1_0_CORE on every hardware adapter and run the memory\n"
          "         and buffer subtests (heaps, allocation info, GPU addresses, mapped\n"
          "         round trips, placement, residency, video memory budget, the GPU upload\n"
          "         and write-watch heap paths, and the related capability answers)\n"
          "  -pso   create a device at 1_0_CORE on every hardware adapter and run the compute\n"
          "         pipeline-state subtests (empty shader, three root-signature versions,\n"
          "         root UAV / CBV / constants, descriptor tables, a UAV counter, a 1024-thread\n"
          "         group with 32 KiB of groupshared memory, wave operations, 64-bit integers,\n"
          "         and 200 create/destroy iterations)\n"
          "  -queue create a device at 1_0_CORE on every hardware adapter and run the queue\n"
          "         and fence subtests (create queues, CPU fence wait, ordering across queues,\n"
          "         timestamps, priority, fence residency, create/destroy loop)\n"
          "  -bind  create a device at 1_0_CORE on every hardware adapter and run the descriptor\n"
          "         heap subtests (four heap types, handle starts, create/destroy loop, buffer\n"
          "         views, descriptor copies, heap residency). Exclusive with -device, -devloop,\n"
          "         -mem, -pso, -queue, -cmd, -tex, -ebar and -sm6\n"
          "  -cmd   create a device at 1_0_CORE on every hardware adapter and run the command\n"
          "         list subtests (command allocator and command list lifetime including\n"
          "         execute then immediate reset and 1000 create/destroy iterations, a 1 MiB\n"
          "         buffer copy chain with an offset round and a CopyResource round, 16\n"
          "         WriteBufferImmediate writes in all three modes, a transition barrier\n"
          "         copy chain plus a split barrier pair and a null-resource UAV barrier,\n"
          "         timestamps around a 16 MiB copy on the compute and copy queues, a\n"
          "         timestamp query heap with only index 0 written and all 8 entries resolved,\n"
          "         the same closed list executed twice then the allocator reset and recorded\n"
          "         again, and 200 allocator/list create-destroy iterations: 8 subtests).\n"
          "         Exclusive with -device, -devloop, -mem, -pso, -queue, -bind, -tex, -ebar and -sm6\n"
          "  -compute create a device at 1_0_CORE on every hardware adapter and run the compute\n"
          "         subtests (root UAV / root CBV / root constants, descriptor tables with raw,\n"
          "         structured and typed UAVs, a structured UAV with a counter, a 1 MiB dispatch on\n"
          "         the compute queue copied to a readback buffer on the copy queue, whole-view and\n"
          "         rectangular clears of raw, R32_UINT, R16G16B16A16_UINT and R32_FLOAT UAVs,\n"
          "         indirect dispatch with 4 commands and an optional count buffer, an end-to-end\n"
          "         list with timestamps around a 1 MiB dispatch, a UAV barrier, a UAV clear and\n"
          "         readbacks, and 200 pipeline-state/list create-destroy iterations). Exclusive\n"
          "         with -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -tex and -ebar\n"
          "  -hang  open DRED, dispatch a dead-loop compute shader on every hardware adapter,\n"
          "         wait for the fence for <ms> (1000-60000, default 10000), print the removal\n"
          "         reason, the fence value and the auto breadcrumbs, then release every object\n"
          "         and create a new device to run a 1024-element compute readback. Before the\n"
          "         dispatch it prints three INFO lines for DRED evidence: the EXISTING_HEAPS\n"
          "         answer, the OPTIONS3 write-buffer-immediate flags and a heap opened from a\n"
          "         64 KiB VirtualAlloc block. -dry\n"
          "         dispatches a bounded loop (4096 iterations) and compares the readback; it is\n"
          "         the PC self-test and needs -warp there. Exclusive with every other group;\n"
          "         opens no window and draws nothing. WARNING: without -dry this resets the\n"
          "         whole GPU. Never run it on a PC; on the board run it only under software\n"
          "         scheduling and in a separate time slot.\n"
          "  -dry   with -hang: dispatch the bounded loop instead of the dead loop; the removal\n"
          "         and breadcrumb steps then expect no removal (S_OK / 0x887A0022)\n"
          "  -remove with -hang -dry: after the readback, call ID3D12Device5::RemoveDevice; the\n"
          "         removal reason and the breadcrumb nodes are printed, the breadcrumb step only\n"
          "         requires S_OK (the list has completed, so there may be no node)\n"
          "  -tex   create a device at 1_0_CORE on every hardware adapter and run the texture\n"
          "         and format subtests (format support and format info for about 40 formats,\n"
          "         multisample quality levels for 8 render-target formats, allocation info for\n"
          "         nine texture descriptions, nine committed textures, placed textures with\n"
          "         heap tiers and aliasing, 2/4/8/16-sample render-target textures, CPU\n"
          "         read/write of textures in several shapes on custom heaps, a create/destroy\n"
          "         loop with mip chains, and SRV/UAV views on CPU-side and shader-visible heaps.\n"
          "         RTV/DSV on CPU-side heaps with mip and layer subranges, component mapping\n"
          "         and plane slices, samplers with 12 filters, five address modes,\n"
          "         comparison, anisotropy 16, float and integer border colors plus a root\n"
          "         signature with two static samplers, and ResourceMinLODClamp read by a\n"
          "         compute shader: 15 subtests; subtests are skipped when the highest\n"
          "         feature level is below 11_0, tex_cpu, tex_cpu_shapes and tex_minlod are\n"
          "         skipped when the architecture is not UMA, and the integer border color sampler is skipped when the shader\n"
          "         model is below 6.7 or ID3D12Device11 is unavailable). Exclusive with\n"
          "         -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -ebar and -sm6\n"
          "  -gfx   create a device at 11_0 on every hardware adapter and run the graphics\n"
          "         pipeline-state subtests (the runtime's internal point pipeline, a vertex\n"
          "         and pixel pair with one R8G8B8A8_UNORM render target, a two-element input\n"
          "         layout, three state groups, three rejection cases including a pixel shader\n"
          "         reading SV_RenderTargetArrayIndex, each on a new device, and a\n"
          "         create/destroy loop, 200 iterations by default). The whole group is skipped\n"
          "         on an adapter whose highest feature level is 1_0_CORE and with -core.\n"
          "         Exclusive with -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute,\n"
          "         -tex, -draw, -gsh, -ebar, -sm6, -present and -dflip\n"
          "  -gfxloop <n>  create/destroy iterations for the gfx_loop subtest of -gfx\n"
          "         (1-1000, default 200)\n"
          "  -draw  create a device at 11_0 on every hardware adapter and run the drawing\n"
          "         subtests (a 64x64 R8G8B8A8_UNORM render target cleared whole and in two\n"
          "         rectangles, a quad in the top-left quarter, a quad fed from input slots 30\n"
          "         and 31, two 16-bit indexed quads split by a 0xFFFF strip cut, two\n"
          "         per-instance quads, a viewport and scissor pair with a 0.5 blend factor,\n"
          "         depth testing with a read-only DSV, a stencil pass and compare, graphics\n"
          "         root constants and a descriptor table around a compute dispatch, texture to\n"
          "         footprint copies (non-zero destination, BC1 and 3D), a whole-resource\n"
          "         texture copy, Bundle creation and recording, 200 recorded draws, a whole\n"
          "         multisample colour resolve, region resolves (colour region average, depth\n"
          "         minimum and maximum; skipped when ProgrammableSamplePositionsTier is below\n"
          "         1), a discarded placed render target after an aliasing barrier, three\n"
          "         UAV clears (integer whole and rectangle, float whole) compared bitwise, two\n"
          "         Bundle executions at two viewports, a wireframe triangle, and index and\n"
          "         instance system values in an R32G32_UINT render target: 21 subtests; each\n"
          "         result is copied to a readback buffer and compared per pixel (per element)\n"
          "         with a tolerance of 1 per channel). The whole group is skipped on an adapter\n"
          "         whose highest feature level is 1_0_CORE and with -core. Exclusive with\n"
          "         -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex, -gfx,\n"
          "         -gsh, -sm6, -qry, -gts, -ebar, -present and -dflip\n"
          "  -qry   create a device at 11_0 on every hardware adapter and run the occlusion\n"
          "         query subtests: a 64x64 R8G8B8A8_UNORM render target with a 64x64 D32_FLOAT\n"
          "         depth buffer, cleared each segment, a background quad writing depth 0.5, and\n"
          "         a quad at depth 0.75 with depth function LESS and no depth writes drawn\n"
          "         inside each query; the count is the number of pixels that pass the depth\n"
          "         test. qry_occ and qry_binary run two queries each (the whole target occluded,\n"
          "         and the top 32 rows exposed), qry_span draws the top and the bottom 64x16\n"
          "         strip in one query with an unrelated 16-byte buffer copy between them and\n"
          "         expects the sum of both. qry_stats draws one triangle and dispatches two\n"
          "         groups of 64 threads (128 invocations) inside a pipeline statistics query\n"
          "         and prints all eleven counters: 4 subtests. Counts are resolved into a\n"
          "         readback buffer and read as 64-bit values (qry_occ prints occ_full= and\n"
          "         occ_half=).\n"
          "         The whole group is skipped on an adapter whose highest feature level is\n"
          "         1_0_CORE and with -core; a query heap that cannot be created is skipped\n"
          "         with reason=query_heap. Exclusive with -device, -devloop, -mem, -pso,\n"
          "         -queue, -bind, -cmd, -compute, -tex, -gfx, -draw, -gsh, -gts, -sm6, -ebar, -present\n"
          "         and -dflip; opens no window and draws nothing on screen\n"
          "  -indir create a device at 11_0 on every hardware adapter and run seven indirect\n"
          "         execution subtests. Each subtest draws the same parameters twice, once with\n"
          "         direct DrawInstanced/DrawIndexedInstanced/Dispatch calls and once through\n"
          "         ExecuteIndirect, into two 64x64 R8G8B8A8_UNORM offscreen targets, then\n"
          "         copies both to readback buffers and compares every pixel (mismatch=0).\n"
          "         indir_draw: a DRAW signature, stride 16, three commands with different\n"
          "         vertex and instance counts and start values. indir_indexed: a DRAW_INDEXED\n"
          "         signature, stride 36, the argument buffer 92 bytes at offset 8 of a 100-byte\n"
          "         buffer, negative and positive BaseVertexLocation, non-zero\n"
          "         StartInstanceLocation. indir_count: a DRAW signature with MaxCommandCount 4\n"
          "         and a count buffer of 0, 2 and 9 (0, 2 and 4 draws; the 0 case is blank).\n"
          "         indir_gpu: the argument is written by a compute shader into a UAV and a\n"
          "         barrier UNORDERED_ACCESS -> INDIRECT_ARGUMENT precedes the execution.\n"
          "         indir_sysval: a shader reading SV_VertexID and SV_InstanceID with\n"
          "         StartVertexLocation 5 and StartInstanceLocation 3. indir_bundle: one\n"
          "         draw-signature execution without a count buffer inside a Bundle.\n"
          "         indir_dispatch_range: a dispatch signature, stride 16, MaxCommandCount 2\n"
          "         and an argument buffer of exactly 28 bytes. The whole group is skipped on an\n"
          "         adapter whose highest feature level is 1_0_CORE and with -core. Exclusive\n"
          "         with every other subcommand; opens no window and draws nothing on screen\n"
          "  -pred  create a device at 11_0 on every hardware adapter and run the predication\n"
          "         subtests (pred_draw, pred_dispatch, pred_indirect, pred_copy, pred_clear,\n"
          "         pred_resolve, pred_snap, pred_occ, pred_uav, pred_so, pred_bundle, pred_query\n"
          "         and pred_lists: SetPredication with the values 0, 1 and 0x0000000100000000\n"
          "         under both operations, the snapshot at SetPredication time, an occlusion\n"
          "         query, a UAV write, stream-output statistics, a Bundle, a query and the\n"
          "         compute and copy list types). Every subtest fills a known pattern first, so\n"
          "         a skipped command reads back as the pattern and an executed command reads\n"
          "         back as the result without predication. The whole group is skipped on an\n"
          "         adapter whose highest feature level is 1_0_CORE and with -core. Exclusive\n"
          "         with every other subcommand; opens no window and draws nothing on screen\n"
          "  -istat create a device at 11_0 on every hardware adapter and run eleven indirect\n"
          "         execution subtests whose command signatures change state. Each graphics\n"
          "         subtest records the same commands twice, once with direct DrawInstanced or\n"
          "         DrawIndexedInstanced calls and once through one ExecuteIndirect, into two\n"
          "         64x64 R8G8B8A8_UNORM offscreen targets, and compares every pixel. istat_const:\n"
          "         [CONSTANT(rp0, dest0, num2), DRAW], stride 24, four commands whose two root\n"
          "         constants are the quad displacement. istat_views: [CBV(rp1), SRV(rp2),\n"
          "         DRAW_INDEXED], the constant buffer address plus 256 bytes per command and the\n"
          "         SRV pointing at a different color. istat_vb: [VB(slot0), VB(slot1), DRAW],\n"
          "         slot 0 stride 12 and 20 (padded), the third command with a null slot 1 view.\n"
          "         istat_ib: [IB, DRAW_INDEXED] alternating R16_UINT and R32_UINT index buffers.\n"
          "         istat_count: [CONSTANT, DRAW] with MaxCommandCount 4 and counts 0, 2 and 9 (0,\n"
          "         2 and 4 draws; the 0 case is blank). istat_gpu: the argument, root constants\n"
          "         included, is written by istat_args_cs into a UAV and a barrier\n"
          "         UNORDERED_ACCESS -> INDIRECT_ARGUMENT precedes the execution. istat_incr:\n"
          "         [INCREMENTING_CONSTANT(rp0, dest2), DRAW] with the shader picking the\n"
          "         displacement from the command index; skipped with reason=tier_1_1 when\n"
          "         D3D12_FEATURE_D3D12_OPTIONS21 reports 1_0. istat_compute: compute signature\n"
          "         [UAV(rp0), CONSTANT(rp1, dest0, num2), DISPATCH], four commands writing their\n"
          "         own two constants into their own root UAV address, compared word by word with\n"
          "         the expected values. istat_reset: one [CONSTANT, DRAW] execution followed by a\n"
          "         draw without setting the constants, which must match a direct draw with the\n"
          "         constants set to 0. istat_gs: a pass-through geometry pipeline and a wireframe\n"
          "         pipeline with [CONSTANT, IB, DRAW_INDEXED]. istat_instance: [VB(slot1), DRAW]\n"
          "         with a non-zero StartInstanceLocation and a different slot 1 stride per\n"
          "         command. The whole group is skipped on an adapter whose highest feature level\n"
          "         is 1_0_CORE and with -core. Exclusive with every other subcommand; opens no\n"
          "         window and draws nothing on screen\n"
          "  -input create a device at 11_0 on every hardware adapter and run ten\n"
          "         input-assembler subtests on 16x16 R32G32B32A32_UINT render targets cleared\n"
          "         to zero (input_step and input_gs add a second 16x16 R32G32_UINT target);\n"
          "         one point primitive covers one pixel with its center at NDC\n"
          "         ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8), the pixel shader writes the vertex\n"
          "         shader's nointerpolation uint4 as-is, the whole target is compared\n"
          "         bit-exact against values computed by the input rules below.\n"
          "         input_ids: a two-element layout (COL slot 0 per vertex, ROW slot 1 per\n"
          "         instance with step rate 1, item k holds k), a point list with\n"
          "         DrawInstanced(4, 3, 5, 7) and DrawIndexedInstanced(3, 2, 2, 3, 1) over a\n"
          "         16-bit index buffer {9, 9, 0, 4, 2, 9, 9, 9}; the pixel value is\n"
          "         (SV_VertexID, SV_InstanceID, 1, 0) over 18 written pixels and 238 zero\n"
          "         pixels. input_ids_dxbc: the same HLSL compiled by fxc as vs_5_0/ps_5_0.\n"
          "         input_step: slot 0 per vertex plus six per-instance R32_UINT slots with\n"
          "         step rates 0, 1, 2, 3, 7 and 0xffffffff, DrawInstanced(1, 7, 0, 5); the\n"
          "         pixel at column SV_InstanceID writes slots 1-4 into target 0 (uint4) and\n"
          "         slots 5-6 into target 1 (uint2), 7 pixels written per target.\n"
          "         input_gs: two pipeline states with a passthrough geometry stage replaying\n"
          "         input_ids' first draw and input_step respectively; expectations are those\n"
          "         subtests'. When this driver cannot create the geometry shader or the\n"
          "         pipeline state with the geometry stage, the subtest is skipped with\n"
          "         reason=gs_pso (the same rule as -gts); on WARP the same situation fails.\n"
          "         input_formats, input_offsets, input_unused, input_missing, input_unbound and\n"
          "         input_oob cover vertex formats, offsets, unused and unbound slots and reads\n"
          "         outside the element.\n"
          "         The whole group is skipped on an adapter whose highest feature level is\n"
          "         1_0_CORE and with -core. Exclusive with every other subcommand; opens no\n"
          "         window and draws nothing on screen\n"
          "  -gts   create a device at 11_0 on every hardware adapter and run thirty\n"
          "         subtests (five geometry, viewport, clip and adjacency, fourteen tessellation,\n"
          "         six stream output and five untessellated patch list) on a\n"
          "         64x64 R8G8B8A8_UNORM render target cleared to black. gts_gs\n"
          "         draws one point (point list) and the geometry shader expands it into a\n"
          "         green triangle strip 16x16 pixels wide (half width 16/64 in NDC); the\n"
          "         middle 16x16 block must be green and the rest black. gts_vp sets two\n"
          "         viewports (left and right half) with two matching scissor rects, draws two\n"
          "         points and the geometry shader expands each into a quad covering its whole\n"
          "         viewport with SV_ViewportArrayIndex = SV_PrimitiveID and a red or green\n"
          "         vertex colour; the left half must be red and the right half green.\n"
          "         gts_vp_vs uses no geometry stage: the vertex shader draws two full-screen\n"
          "         triangles with SV_ViewportArrayIndex 0 and 1 into the same two viewports and\n"
          "         the pixel shader colours them red and green (its input signature matches\n"
          "         the vertex shader output: SV_Position, then SV_ViewportArrayIndex); it is\n"
          "         skipped with reason=vp_rt_index_cap when the device does not report\n"
          "         VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation,\n"
          "         and fails on WARP and hardware adapters alike when the pipeline state\n"
          "         cannot be created.\n"
          "         gts_clip uses no geometry stage: the vertex shader draws a full-screen\n"
          "         quad and writes the position x into SV_ClipDistance0, so the left half\n"
          "         (x < 0) is clipped away and the right half shows the triangle colour; the\n"
          "         two middle columns are not judged. gts_so_vs writes stream output from the\n"
          "         vertex stage without a geometry stage: the declaration takes two components\n"
          "         of SV_Position, skips one component (a gap leaves the buffer contents\n"
          "         unchanged) and takes three components of TEXCOORD0, 24 bytes per vertex;\n"
          "         three vertices must be 72 bytes with a filled size of 72. gts_so_gs emits\n"
          "         from a geometry shader into two streams (one buffer each, strides 16 and 8):\n"
          "         even primitive ids write TEXCOORD0 to stream 0, odd ids write TEXCOORD1 to\n"
          "         stream 1, so two entries of each stream must appear with filled sizes 32 and\n"
          "         16. gts_so_append draws two\n"
          "         triangles, then four triangles inside a stream output statistics query into\n"
          "         a 360-byte buffer: the second draw continues at offset 144, the fourth\n"
          "         triangle does not fit, and the query must report 3 written and 4 needed.\n"
          "         gts_so_stats keeps three stream output queries open across a copy that ends\n"
          "         the render pass and must report 2 primitives on streams 0 and 1 and 0 on\n"
          "         stream 2. gts_so_norast uses D3D12_SO_NO_RASTERIZED_STREAM with no pixel\n"
          "         shader: the stream output matches gts_so_vs and all 4096 pixels stay black.\n"
          "         gts_so_ds writes stream output from the domain stage of a triangle patch and\n"
          "         must fill 48 bytes with the three domain corners. The whole group is skipped\n"
          "         on an adapter whose highest feature level is 1_0_CORE and with -core; when\n"
          "         this driver cannot create the geometry shader or the pipeline state with the\n"
          "         geometry stage, gts_gs and gts_vp are skipped with reason=gs_pso, and so are\n"
          "         gts_so_gs and gts_so_stats; gts_so_ds is skipped with reason=ds_pso when the\n"
          "         pipeline state with the hull and domain stages cannot be created. Exclusive\n"
          "         with -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex, -gfx,\n"
          "         -draw, -qry, -gsh, -sm6, -ebar, -present and -dflip; opens no window and draws\n"
          "         nothing on screen\n"
          "  -gsh   create a device at 11_0 on every hardware adapter and run three kinds of\n"
          "         subtests. Six compute-shader subtests read and write textures (texture\n"
          "         Load, a heap sampler, a static sampler, ResourceMinLODClamp, null\n"
          "         descriptors, and a RWTexture2D UAV), one runs an fxc-built DXBC compute\n"
          "         shader: textures live on a UMA custom heap, results are read back and\n"
          "         compared. One draw subtest (gsh_ps_static) renders to an offscreen 4x4\n"
          "         viewport; its pixel shader samples through a root-signature static\n"
          "         sampler and writes the results to a UAV buffer that is read back and\n"
          "         compared. Five pipeline subtests only create graphics pipeline states (resources\n"
          "         with two visibilities plus a static sampler, eleven pixel system-value\n"
          "         variants, UAV writes from the vertex and pixel stages, two rejection\n"
          "         cases, and fxc-built DXBC pipeline states). The whole group is skipped on an\n"
          "         adapter whose highest feature level is 1_0_CORE, with -core, or when the\n"
          "         architecture is not UMA. Exclusive with -device, -devloop, -mem, -pso,\n"
          "         -queue, -bind, -cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -sm6, -present and -dflip\n"
          "  -ebar  create a device at 11_0 on every hardware adapter, print whether the device\n"
          "         reports enhanced barriers (D3D12_FEATURE_D3D12_OPTIONS12), then run seven\n"
          "         subtests recorded with ID3D12GraphicsCommandList7::Barrier: a buffer UAV to\n"
          "         SRV barrier between two compute shaders, a global barrier between two\n"
          "         dispatches on one UAV, a render-target to SRV texture barrier read by a\n"
          "         compute shader, a subresource-range barrier on mip 2 of a 4-mip texture,\n"
          "         an aliased placed buffer and render target activated with a discard barrier,\n"
          "         and the same activation followed by a partial copy, recorded on a compute\n"
          "         list and on a copy list.\n"
          "         Every result is copied to a readback buffer and compared with expectations\n"
          "         computed in the probe; the whole group is skipped with\n"
          "         reason=enhanced_barriers_not_supported when the device does not report\n"
          "         enhanced barriers or ID3D12GraphicsCommandList7 is unavailable, and with\n"
          "         reason=device10_unavailable when ID3D12Device10 cannot be obtained. Exclusive\n"
          "         with -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex, -gfx,\n"
          "         -draw, -qry, -gts, -gsh, -sm6, -present and -dflip; opens no window and draws\n"
          "         nothing on screen\n"
          "  -tile [-t <ms>]  create a device at 11_0 and a direct queue on every hardware adapter,\n"
          "         print tiled resource capabilities (tier, format TILED bits, 4x MSAA tiled\n"
          "         quality levels), verify GetResourceTiling on a reserved buffer and four reserved\n"
          "         textures, round-trip UpdateTileMappings (NULL, SKIP, REUSE_SINGLE_TILE, two\n"
          "         heaps) and CopyTileMappings, and check that mapping updates and the pending\n"
          "         zero-page binding behind a queue Wait on a not-yet-signaled fence do not block\n"
          "         and take effect in queue order; skips remaining subtests with reason=tier when\n"
          "         TiledResourcesTier is 0. Watchdog defaults to 60000 ms (-t overrides). Exclusive\n"
          "         with other subcommands; opens no window, draws nothing on screen, and writes\n"
          "         only to resources and heaps created by this probe\n"
          "  -tier2 with -tile: run the six Tier 2 subtests (tier < 2 skips with reason=tier)\n"
          "  -rtas [-force] [-t <ms>]  create a device at 11_0 on every hardware adapter and run\n"
          "         seven acceleration structure subtests: rtas_caps (RaytracingTier and the\n"
          "         highest shader model; the other six subtests skip with\n"
          "         reason=raytracing_tier_<n> below tier 1.1, -force runs them anyway and records\n"
          "         what the runtime hands to the driver at tier 0), rtas_prebuild (result, scratch\n"
          "         and update scratch sizes of a two-triangle bottom level structure, a one-AABB\n"
          "         bottom level structure and a four-instance top level structure), rtas_build\n"
          "         (build all three, the two bottom level ones with ALLOW_COMPACTION and\n"
          "         ALLOW_UPDATE and with COMPACTED_SIZE and CURRENT_SIZE inline postbuild info),\n"
          "         rtas_postbuild (all four postbuild info types per structure), rtas_copy\n"
          "         (clone, compact, serialize and deserialize the top level structure, read the\n"
          "         serialized header back and check CheckDriverMatchingIdentifier on it and on a\n"
          "         copy whose driver GUID has byte 0 flipped), rtas_vis (tools visualization: the\n"
          "         decode sizes of all three structures and of the compact copy of the top level\n"
          "         structure, then the decoded copies, checked at the spec level on every adapter\n"
          "         and byte for byte on this driver) and rtas_update (shift the triangles of\n"
          "         the first bottom level structure by +1 in z and update it in place).\n"
          "         Watchdog defaults to 60000 ms (-t overrides). Exclusive with every\n"
          "         other subcommand; opens no window and draws nothing on screen\n"
          "  -rq [-force] [-t <ms>]  create a device at 11_0 on every hardware adapter and run\n"
          "         inline ray queries in a compute, a pixel and a vertex shader over the same\n"
          "         scene as -rtas: rq_caps (RaytracingTier and the highest shader model; the\n"
          "         other subtests skip with reason=raytracing_tier_<n> below tier 1.1, -force\n"
          "         runs them anyway and prints the hr of every setup step), rq_cs_A..rq_cs_I\n"
          "         (nine passes: no flags, mask 0x01, cull back facing, cull front facing,\n"
          "         skip procedural primitives, skip triangles, cull non opaque, tmax 4.5 and\n"
          "         force opaque with accept first hit), rq_cs_root_A (the same compute shader\n"
          "         taking the acceleration structure from a root SRV instead of a descriptor\n"
          "         table), rq_ps_A and rq_ps_C (pixel shader over a 16x16 offscreen target,\n"
          "         records go to a UAV), rq_vs_A (256 points) and rq_copies (the cloned,\n"
          "         compacted and deserialized top level structures each run pass A). Every\n"
          "         record is 8 uints (status, instance id, instance index, primitive index,\n"
          "         geometry index, t and two barycentrics) and is compared with the scene of\n"
          "         reference formula of the probe: group counts and integer checksum per pass, the t and\n"
          "         barycentrics of each group's first ray within 1e-5, and every other ray\n"
          "         against the reference formula inside the probe. Watchdog defaults to\n"
          "         60000 ms per step (-t overrides). Exclusive with every other subcommand; opens no\n"
          "         window, the pixel shader draws into a 16x16 offscreen target that is not\n"
          "         presented, and nothing is drawn on screen\n"
          "  -rtp [-t <ms>]  create a device at 11_0 on every hardware adapter and run the\n"
          "         ray tracing state object and dispatch subtests: rtp_caps (RaytracingTier\n"
          "         and the highest shader model; the other subtests skip with\n"
          "         reason=raytracing_tier_<n> below tier 1.0), rtp_so (a raytracing pipeline\n"
          "         state object built from one DXIL library, three hit groups, a 36 byte\n"
          "         payload and 8 byte attribute shader config, recursion depth 2, a global\n"
          "         root signature of root constants b0, root SRV t2 and a UAV descriptor table\n"
          "         at u0, and a local root signature of one root constant at b1 associated\n"
          "         with the three hit groups and with rtp_hg0_flat_chit, the standalone\n"
          "         closest hit that reads the same b1 because the library exports every\n"
          "         function (NumExports 0); the seven identifiers of ray generation, the two\n"
          "         miss shaders, the three hit groups and the callable are non NULL, pairwise\n"
          "         different and not all zero, while a single shader name inside a hit group\n"
          "         and an unknown name return NULL), rtp_stack (shader stack sizes of nine\n"
          "         names, a hit group name without ::type and an unknown name return\n"
          "         0xffffffff, GetPipelineStackSize equals the default computed from those\n"
          "         readings, SetPipelineStackSize(4096) reads back as 4096) and then dispatch\n"
          "         with that state object: the shader tables are uploaded, SetPipelineState1\n"
          "         and DispatchRays are recorded into a command list, and the records the ray\n"
          "         generation writes into a UAV are read back and compared with the expected\n"
          "         integer checksum, group counts and, for the first record of every group, t\n"
          "         within 1e-5 and the other words bit for bit. The nine passes rtp_A to rtp_J\n"
          "         use no flags, mask 0x01, culled back faces, skipped procedural primitives,\n"
          "         skipped triangles, culled non opaque hits, tmax 4.5, forced opaque with a\n"
          "         stop at the first hit and a skipped closest hit (rtp_E and rtp_F skip with\n"
          "         reason=tier_1_0 below tier 1.1); the six variants are rtp_flat_A (recursion\n"
          "         depth 1, a standalone closest hit and no callable table), rtp_partial (13x7x1\n"
          "         over a buffer prefilled with 0xdeadbeef), rtp_stride (hit group stride 128),\n"
          "         rtp_local (a second state object whose ray generation reads four local root\n"
          "         arguments), rtp_collection (a state object referring to two collections) and\n"
          "         rtp_bundle (SetPipelineState1 and DispatchRays recorded into a bundle). At\n"
          "         raytracing tier 1.1 thirteen more subtests run: rtp_gi_A and rtp_gi_mul0 (a\n"
          "         state object built from the lib_6_5 library, whose closest hit shaders write\n"
          "         GeometryIndex() into the record, with the geometry multiplier 1 and 0),\n"
          "         rtp_cfg1_none, rtp_cfg1_tri and rtp_cfg1_proc (pipeline config 1 with Flags 0,\n"
          "         SKIP_TRIANGLES and SKIP_PROCEDURAL_PRIMITIVES) and rtp_cfg1_both (Flags 0x300,\n"
          "         which must make CreateStateObject fail because the two bits are mutually\n"
          "         exclusive), rtp_add (ID3D12Device7::AddToStateObject grows a parent with two hit\n"
          "         groups: the inherited identifiers come back byte for byte, the new ones are\n"
          "         distinct, the parent has no identifier for a name it does not export and the\n"
          "         child starts from the parent's pipeline stack size), rtp_add_orphan (the\n"
          "         parent is released first, the child still dispatches, and a collection added to\n"
          "         the child keeps the seven identifiers), and five subtests that dispatch rays\n"
          "         through ExecuteIndirect: rtp_ei_A, rtp_ei_partial and rtp_ei_zero (a command\n"
          "         signature with DISPATCH_RAYS only, stride 104, no root signature; one command\n"
          "         of 16x16x1, 13x7x1 and 0x16x1), rtp_ei_count (MaxCommandCount 2 with a count\n"
          "         buffer, counts 0, 1, 2 and 5, each dispatch prefilling the record buffer), and\n"
          "         rtp_ei_state (a signature with one constant argument that sets two 32 bit\n"
          "         values at offset 1 of root parameter 0, followed by DISPATCH_RAYS, stride 112,\n"
          "         root signature set; two commands with the instance mask 0xff and\n"
          "         the ray flags 0 and SKIP_CLOSEST_HIT_SHADER). The argument and count buffers\n"
          "         are default heap resources copied from upload buffers and put in the\n"
          "         INDIRECT_ARGUMENT state. Below tier 1.1 those thirteen skip with\n"
          "         reason=tier_1_0.\n"
          "         Watchdog defaults to 60000 ms per step (-t overrides). Exclusive with every other\n"
          "         subcommand; opens no window, presents nothing and draws nothing on screen\n"
          "  -force with -rtas or -rq: run the subtests even when RaytracingTier is below 1.1\n"
          "  -omm  create a device at 11_0 on every hardware adapter and run three subtests:\n"
          "         omm_caps (RaytracingTier and the highest shader model; below tier 1.2 the\n"
          "         rest skip with reason=raytracing_tier_<n>), omm_array (an opacity micromap\n"
          "         array: prebuild sizes, the current size after the build and a compact\n"
          "         copy's current size) and omm_scene (a bottom level structure with five OMM\n"
          "         linked triangles plus a blocker, three instances with different OMM flags,\n"
          "         a pipeline created with ALLOW_OPACITY_MICROMAPS and four ray flag passes\n"
          "         judged against a CPU reference over 64 rays). With d3d12probe-agility.exe the\n"
          "         group creates devices through ID3D12DeviceFactory (CreateDeviceFactory 620 on\n"
          "         .\\D3D12\\) instead of the app local export. Host self-test layout (also for\n"
          "         -debuglayer): put D3D12Core.dll from microsoft.direct3d.d3d12.1.620.2.nupkg\n"
          "         (build/native/bin/x64/) into D3D12\\ next to the exe for the factory; put\n"
          "         d3d12SDKLayers.dll from the same folder next to the exe only when -debuglayer\n"
          "         is used (it depends on d3d12.dll only). Do not put D3D12Core.dll at the exe\n"
          "         root. Board package layout: only D3D12\\D3D12Core.dll next to the exe,\n"
          "         matching tools\\build.ps1; no d3d12SDKLayers.dll and no D3D12Core.dll at the\n"
          "         exe root. Opens no window and draws nothing.\n"
          "  -x12  create a device at 11_0 on every hardware adapter, print the six capabilities\n"
          "         the device answers (render pass tier and RenderPassesValid, view instancing\n"
          "         tier, independent front and back stencil refs, dynamic index buffer strip\n"
          "         cut, dynamic depth bias) and run twenty subtests on 64x64 offscreen\n"
          "         targets, comparing every readback per pixel: rpass_clear (one render\n"
          "         target CLEAR, nothing drawn), rpass_clear_draw (CLEAR then the left half\n"
          "         quad), rpass_preserve (clear first, PRESERVE pass over the left half),\n"
          "         rpass_discard (DISCARD beginning, a blended quad whose pixel shader reads the\n"
          "         render target it is writing to; not an allowed D3D12 usage, so its result says\n"
          "         nothing about driver conformance; judged only by close, execute and no device\n"
          "         removal; skipped on WARP; on a PC run this group with -warp only, since without\n"
          "         -warp the draw crashed the process on the NVIDIA adapter tested), rpass_ds\n"
          "         (D24_UNORM_S8_UINT with depth CLEAR 0.5 and stencil NO_ACCESS: only the\n"
          "         left half drawn, the untouched depth stays 0.5, the stencil plane stays\n"
          "         7), rpass_resolve and rpass_resolve_rect (4x MSAA CLEAR and draw, ending\n"
          "         RESOLVE whole and with SrcRect (8,8)-(40,40) at destination (4,4),\n"
          "         compared with ResolveSubresource and ResolveSubresourceRegion; the rect\n"
          "         one is skipped when ProgrammableSamplePositionsTier is below 1),\n"
          "         rpass_suspend (list A suspends, list B resumes, submitted together and\n"
          "         compared with one uninterrupted pass), opt_stencil_fb (front and back\n"
          "         quads with OMSetFrontAndBackStencilRef(1,2) and (2,1)), opt_depth_bias\n"
          "         (DYNAMIC_DEPTH_BIAS pipeline state with DepthBias 0 over a depth of 0.5:\n"
          "         not drawn, drawn after RSSetDepthBias(-1000,0,0), not drawn after setting\n"
          "         the same pipeline state again), opt_strip_cut (dynamic strip cut 0xFFFF\n"
          "         compared with the static pipeline state), opt_bundle (RSSetDepthBias in a\n"
          "         Bundle applies to the caller's draw), vinst_two and vinst_vp (two views\n"
          "         placed by SV_ViewID and by two viewports), vinst_mask (mask 0, 0x2, 0x3),\n"
          "         vinst_query (one occlusion query around a two-view draw equals the number\n"
          "         of drawn pixels in both layers), vinst_sysval0 (ViewInstanceCount 0:\n"
          "         SV_ViewID reads 0), vinst_gs and vinst_tess (two views placed by\n"
          "         SV_ViewID in a geometry or a domain shader) and vinst_samelayer (two\n"
          "         views in one layer through two viewports). A subtest whose capability\n"
          "         is 0 or whose interface is\n"
          "         unavailable is skipped with reason=<capability>. Every other path prints\n"
          "         exactly one TEST line, a failed object creation included; a subtest that\n"
          "         prints no line at all is counted as FAIL reason=no_result. The whole group is\n"
          "         skipped on an adapter whose highest feature level is 1_0_CORE and with\n"
          "         -core. Exclusive with every other subcommand; opens no window and draws\n"
          "         nothing on screen\n"
          "  -fl    query feature levels/options/formats, create graphics PSOs and draw off-screen into render targets; no window, nothing appears on screen. -warp or -Luid selects the adapter; D12P_FL_EXPECT checks max level and, at 11_1+, PSO success.\n"
          "  -rplayers  explicit render pass without attachments: two items\n"
          "         (rpl_flat, rpl_layered_256), each on a new 11_0 device per hardware adapter (-warp: WARP);\n"
          "         BeginRenderPass with no targets, DrawInstanced(6, 256) over 16x16, the pixel shader counts\n"
          "         per layer into a UAV; one D12P-RPL INFO line per item; TEST PASS only when all 256 counts\n"
          "         match (rpl_flat: layer 0 = 65536, others 0; rpl_layered_256: 256 per layer); FAIL with the\n"
          "         reason on a failed object creation, device removal, failed or timed-out wait, failed\n"
          "         readback or a count mismatch. Exclusive with every other subcommand and -core; opens no window and\n"
          "         draws nothing on screen\n"
          "  -mesh  create a device at 11_0 on every hardware adapter, print the mesh shader\n"
          "         capabilities (OPTIONS7 MeshShaderTier, OPTIONS9 MeshShaderPipelineStatsSupported,\n"
          "         OPTIONS12 MSPrimitivesPipelineStatisticIncludesCulledPrimitives) and run the twelve mesh\n"
          "         and amplification subtests: build mesh pipelines from a pipeline state stream,\n"
          "         DispatchMesh into a 64x64 offscreen R8G8B8A8_UNORM target cleared to\n"
          "         (20,20,30,255), read it back and compare every pixel (mesh_caps, ms_tri,\n"
          "         ms_grid, ms_perprim, ms_cull, as_ms, as_order, ei_mesh, ei_mesh_root, stats1, vi_mesh, pred_mesh; lines D12P-MESH a<n> test=<name> ...).\n"
          "         Every subtest is skipped with reason=mesh_tier_0 when MeshShaderTier is 0.\n"
          "         Exclusive with every other subcommand; opens no window and draws nothing on\n"
          "         screen\n"
          "  -adv  create a device at 11_0 on every hardware adapter and run five advanced\n"
          "         capability and protected-session subtests: print seven capability answers;\n"
          "         require protected session support NONE with zero types; expect\n"
          "         CreateProtectedResourceSession to fail; set a null protected session on a\n"
          "         direct list and verify a 256-byte copy round trip; and only record creation\n"
          "         of a 64x64x32 R8G8B8A8_UNORM reserved TEXTURE3D. The whole group is\n"
          "         skipped on an adapter whose highest feature level is 1_0_CORE and with\n"
          "         -core. Exclusive with every other subcommand; opens no window and draws\n"
          "         nothing\n"
          "  -dbt  create a device at 11_0 on every hardware adapter and run twelve depth\n"
          "         bounds subtests on a 64x16 offscreen R8G8B8A8_UNORM color and D32_FLOAT\n"
          "         depth target: the passing column counts of six bounds, two bounds on one\n"
          "         list, a bundle's inherited bounds and what it leaves on the direct list,\n"
          "         per-sample resolve with 4x MSAA, the occlusion query sample count, no depth\n"
          "         stencil view, and early depth with a UAV counter. Every subtest reads the\n"
          "         color or query result back and compares it per pixel or per sample; the\n"
          "         whole group is skipped with reason=caps when DepthBoundsTestSupported is\n"
          "         FALSE. Exclusive with every other subcommand; opens no window and draws\n"
          "         nothing on screen\n"
          "  -sfb  create a device at 11_0 on every hardware adapter and run ten sampler feedback\n"
          "         subtests: create both opaque feedback map kinds (256x256 region 8x8 with nine\n"
          "         mips; 100x100 region 8x8 with seven mips and two layers) and only record a\n"
          "         2x4 region; decode a fresh and a cleared MinMip map to R8_UINT and require\n"
          "         0xFF everywhere, and decode each MipRegionUsed mip to zero; encode ten MinMip\n"
          "         values and check 0..14 survive while 15, 200, 0xFE and 0xFF become 0xFF;\n"
          "         round-trip a 64x64 region 4x4 seven-mip MipRegionUsed pattern; write four\n"
          "         (level, uv) groups with a compute shader and require the representative\n"
          "         region of each group to decode to that level with every other level-valued\n"
          "         texel inside the expected region; draw a 64x64 offscreen quad whose pixel\n"
          "         shader writes feedback for a 256x256 texture (mip 2) and require the decode\n"
          "         to read 2 everywhere; copy a written map and require both decodes to match\n"
          "         byte for byte; create a feedback UAV with a NULL paired resource and require\n"
          "         the map to stay cleared; discard a placed map and require it to decode\n"
          "         cleared; decode a map to a buffer and to a texture and require both to match\n"
          "         and to re-encode to the same values. The whole group is skipped with\n"
          "         reason=caps when SamplerFeedbackTier is 0, and the two shader subtests are\n"
          "         skipped with reason=shader_model below shader model 6.5. Exclusive with\n"
          "         every other subcommand; opens no window and draws only to offscreen\n"
          "         textures\n"
          "  -sm6   create a device at 1_0_CORE on every hardware adapter, print the highest\n"
          "         shader model the device answers with the wave, lane, native 16-bit and\n"
          "         64-bit atomic capabilities, then run the compute subtests (WaveMatch,\n"
          "         WaveMultiPrefixSum, native 16-bit multiply/subtract, fp32 flush-to-zero and\n"
          "         preserve with fp16 denormals, dot4add_u8packed, 64-bit integer atomics on a\n"
          "         raw buffer, and [WaveSize(16)]) plus the binding-tier-3 subtests (unpopulated\n"
          "         table entries, SRV and UAV from the resource heap, texture from the resource\n"
          "         heap with a point sampler from the sampler heap) and the 6.9 subtests (16-bit\n"
          "         IsSpecialFloat, eight-component long vectors). Each builds a pipeline state,\n"
          "         dispatches one group, reads the results back and compares them with\n"
          "         expectations computed from the same inputs; a subtest is skipped when the\n"
          "         highest shader model is below its level (reason=shader_model need= have=),\n"
          "         the binding-tier-3 subtests are skipped when ResourceBindingTier is below 3\n"
          "         (reason=binding_tier tier=<value>), and the wave-size subtest\n"
          "         is skipped when 16 is outside the device's reported wave lane range\n"
          "         (reason=wave_size need=16 lanes=min..max): the runtime rejects a shader that\n"
          "         declares a wave size outside that range. Exclusive with -device,\n"
          "         -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex, -gfx, -draw, -qry,\n"
          "         -gts, -gsh, -ebar, -present and -dflip; opens no window and draws nothing\n"
          "  -present create a device at 11_0 on every hardware adapter, open one window and\n"
          "         run the swap-chain setup and present subtests (DXGI factory, tearing support\n"
          "         and output overlay answers; swap chains in four formats, both flip models and\n"
          "         2 or 3 buffers with every buffer printed; ResizeBuffers 256 -> 192 -> 256\n"
          "         without presenting; frames cleared to one background color with a moving\n"
          "         32x32 square and presented, then read back from the screen; four buffer\n"
          "         formats; sync intervals 0, 1 and 2; tearing presents when supported;\n"
          "         ResizeBuffers while presenting; 50 swap-chain create/present/destroy\n"
          "         iterations with the process handle count). The whole group is skipped on an\n"
          "         adapter whose highest feature level is 1_0_CORE and with -core. Exclusive\n"
          "         with -device, -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex,\n"
          "         -gfx, -draw, -qry, -gts, -gsh, -ebar, -sm6 and -dflip\n"
          "  -etw  create a device at 11_0 on every hardware adapter (only the -Luid adapter\n"
          "         runs the subtests when -Luid is given) and build the objects an\n"
          "         allocation log and a PIX marker trace record: a 262144-byte DEFAULT buffer\n"
          "         heap aligned at 65536, two 65536-byte placed buffers at offsets 0 and 65536,\n"
          "         a 65536-byte committed buffer, a 65536-byte upload buffer, a 256x256\n"
          "         R8G8B8A8_UNORM committed texture, a 1024-entry shader-visible CBV/SRV/UAV\n"
          "         descriptor heap and a 16-entry TIMESTAMP query heap. One D12P-ETW line per\n"
          "         object gives its size (allocation info) and GPU address. The objects stay\n"
          "         alive 2000 ms, then one placed buffer is released, then they stay -hold ms\n"
          "         more (default 10000, 0 does not wait) and all are released, so an ETW session\n"
          "         and rundown can record every allocation and one release. A direct command list\n"
          "         and the queue each call BeginEvent, SetMarker and EndEvent (metadata 0, wide\n"
          "         strings); a 256-byte CopyBufferRegion is recorded between the list markers and\n"
          "         the list is executed and waited for. The whole group is skipped on an adapter\n"
          "         whose highest feature level is 1_0_CORE and with -core. Opens no window and\n"
          "         draws nothing; exclusive with every other subcommand except -handletypes\n"
          "  -hold <ms>  how long -etw keeps the objects after the first placed buffer is\n"
          "         released (0-600000, default 10000). The group watchdog is\n"
          "         max(60000, n x (2000 + hold) + 30000) ms for n target adapters; needs -etw\n"
          "  -tools  create a device at 11_0 on every hardware adapter and record what\n"
          "         capture/replay tools see: the D3D12_FEATURE_D3D12_OPTIONS20\n"
          "         RecreateAtTier and the APPLICATION_SPECIFIC_DRIVER_STATE answer,\n"
          "         QueryInterface results for ID3D12DeviceTools, ID3D12DeviceTools1 and\n"
          "         ID3D12PageableTools (the latter on a 65536-byte committed buffer, with\n"
          "         GetAllocation compared against GetGPUVirtualAddress), the result of\n"
          "         D3D12GetInterface(CLSID_D3D12Tools, ID3D12Tools1), and the\n"
          "         application-specific driver state blob (size and first 32 bytes) with\n"
          "         its status. When the adapter supports application-specific driver\n"
          "         state the blob must check as COMPATIBLE_WITH_DEVICE with status\n"
          "         NOT_SPECIFIED, and three child processes hand a blob back before they\n"
          "         create a device: the same blob must give USED, a blob with another GUID\n"
          "         IGNORED and no blob NOT_SPECIFIED (needs developer mode, otherwise\n"
          "         skipped with reason=developer_mode; not supported skips with\n"
          "         reason=asds_not_supported). When RecreateAtTier is 1 the first device is released, a\n"
          "         second one is created through ID3D12DeviceFactory with the buffer's\n"
          "         allocation range reserved by ReserveGPUVARangesAtCreate, and the same\n"
          "         buffer is created after SetNextAllocationAddress; the same address is a\n"
          "         pass. That needs developer mode, otherwise the subtest is skipped with\n"
          "         reason=developer_mode; RecreateAtTier 0 skips with\n"
          "         reason=recreate_at_tier_0. Opens no window and draws nothing; exclusive\n"
          "         with every other subcommand except -handletypes\n"
          "  -handletypes  print the handle types this process has open as one line\n"
          "         \"D12P-HANDLES <type>=<count> ...\", then RESULT pass=1 fail=0 exit=0 skip=0. No\n"
          "         device is created and no window is opened. Handle values are probed from 4\n"
          "         upwards in steps of 4 with GetHandleInformation; the type name of each\n"
          "         valid handle comes from ntdll's NtQueryObject (ObjectTypeInformation,\n"
          "         looked up with GetProcAddress, no import library); the scan stops when the\n"
          "         number found equals GetProcessHandleCount. Type names with spaces are\n"
          "         written with underscores so one line splits into fields by spaces\n"
          "  -dflip create a device at 11_0 on the first target adapter, open one borderless\n"
          "         window that covers the primary display (-size <n> makes it an n x n window\n"
          "         in the middle of the display instead, for the PC self-test) and present a\n"
          "         FLIP_DISCARD, 3-buffer, B8G8R8A8_UNORM swap chain for 20 seconds\n"
          "         (-seconds <n>): every frame clears the whole buffer to RGB(64,64,64), clears\n"
          "         one 48x48 square RGB(0,160,0) on the horizontal center line of the screen,\n"
          "         moves the square 4 pixels right and calls Present(1, 0). Once a second it\n"
          "         prints CompositionMode, PresentCount and the Present hr from\n"
          "         IDXGISwapChainMedia::GetFrameStatisticsMedia; the probe does not judge direct\n"
          "         flip. The whole group is skipped on an adapter whose highest feature level is\n"
          "         1_0_CORE and with -core. Exclusive with -device, -devloop, -mem, -pso,\n"
          "         -queue, -bind, -cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -gsh, -ebar, -sm6 and -present\n"
          "  -vcaps D3D12 video capabilities on every hardware adapter (device at 11_0, else\n"
          "         1_0_CORE; QI ID3D12VideoDevice): vcaps_device, vcaps_area, vcaps_decode,\n"
          "         vcaps_process, vcaps_misc, vcaps_encode_h264, vcaps_encode_hevc (encoder caps\n"
          "         in the order mesa queries them) and vcaps_repeat (each encoder query sequence\n"
          "         35 times, byte-identical). Only CheckFeatureSupport, QueryInterface and one\n"
          "         video encode command list; no decoder, processor or encoder, no GPU work\n"
          "  -vres  planar video texture resources on every hardware adapter: vres_create (NV12 and\n"
          "         P010 at 64x64, 1920x1080 and 320x240 with three array layers; allocation info\n"
          "         and every subresource footprint printed), vres_copy (the runtime footprints\n"
          "         filled with a coordinate pattern, copied into the texture and back on the direct\n"
          "         queue, compared byte for byte), vres_cpu (NV12 320x240 on a WRITE_BACK L0 custom\n"
          "         heap, Map then WriteToSubresource and ReadFromSubresource for both planes),\n"
          "         vres_views (plane SRVs of R8/R8G8 and R16/R16G16, a compute shader loads eight\n"
          "         fixed coordinates and the results are compared with the pattern) and\n"
          "         vres_refonly (decode and encode reference-only NV12 and P010, printed with hr)\n"
          "  -vdec  D3D12 video decode of the built-in vdecprobe streams on every hardware\n"
          "         adapter: vdec_h264, vdec_hevc, vdec_hevc10, vdec_vp9, vdec_vp9p2, vdec_av1,\n"
          "         vdec_av1_10bit and vdec_offset (H.264 main with the stream at offset 256).\n"
          "         Each frame goes to the texture array layer equal to its DXVA surface index;\n"
          "         every output frame is read back and compared with the vector CRC32 (AV1:\n"
          "         MD5). A segment whose size is not supported is skipped on other GPUs\n"
          "  -vhist D3D12 decode histograms and decode-time conversion on every hardware\n"
          "         adapter: vhist_caps (class 18 for H.264 NV12 and HEVC Main10 P010: 0x7/\n"
          "         256/32; class 3 for H.264 NV12 1920x1080 -> NV12 960x540: supported,\n"
          "         2x2..decode size, even dimensions; DECODE_SUPPORT config bit 0x2),\n"
          "         vhist_h264 and vhist_hevc10 (the first H.264 baseline segment at 320x240\n"
          "         and the HEVC Main10 segment: Y, U and V histograms of every frame, read\n"
          "         back and compared bin by bin with the CPU histogram of the same native\n"
          "         output) and vhist_conv (the first H.264 segment with conversion on:\n"
          "         half-size NV12 output against the CPU 2x2 average, and the first frame\n"
          "         once more with an empty reference). Values, bin counts and the 2x2 filter\n"
          "         are judged on RK3588 only; other GPUs print INFO and SKIP\n"
          "         reason=driver_specific_value, or SKIP reason=hist_not_reported /\n"
          "         conv_not_reported when they do not report the feature\n"
          "  -vdeclegacy  D3D12 video decode of the legacy formats on every hardware adapter:\n"
          "         vleg_profiles (four MPEG profiles and VP8 are reported exactly when the\n"
          "         KMT node metadata names a VDPU121 node; MPEG-1 alone is never reported,\n"
          "         D3D12 does not define it), vleg_mpeg2-matrixbench,\n"
          "         vleg_mpeg2-sony-ct3, vleg_mpeg2-field, vleg_mpeg2-matrixbench-both,\n"
          "         vleg_mpeg1-zelda, vleg_mpeg1-japad, vleg_mpeg1-zelda-both, vleg_mpeg4-demo,\n"
          "         vleg_mpeg4-packed (one item per run of -mpeg2, -mpeg1 and -mpeg4; a picture\n"
          "         that completes a frame is compared with the reference decoder by block sums,\n"
          "         a matching CRC32 is reported as bit-exact; not-coded MPEG-4 VOPs are\n"
          "         submitted and must reproduce the forward reference), vleg_vp8-own-001\n"
          "         .. 018 (one item per -vp8 segment; every display frame is compared with the\n"
          "         libvpx MD5) and vleg_counters (Escape 0xE08: LegDone rises by at least the\n"
          "         submitted jobs, LegFail and LegTimeout stay). A profile that is not reported\n"
          "         is skipped; without a VDPU121 node every item is skipped\n"
          "  -vdecjpeg  D3D12 video decode of JPEG on every hardware adapter: vjpg_profiles (the\n"
          "         six MJPEG/JPEG profiles are reported exactly when the KMT node metadata names\n"
          "         a RKJPEGD node), one item per built-in image of -d3d11jpeg\n"
          "         (vjpg_jpeg-testorig, -ticket267, -image-small, -mjpeg-field, -landscape5,\n"
          "         -20242, -ycbcr444, -ycbcr420-dri4, -gray, -crtab0; the MJPEG profile follows\n"
          "         the sampling of the image), vjpg_testorig-jpeg420, vjpg_ticket267-yuy2 (a\n"
          "         4:2:2 image written as YUY2) and vjpg_counters (Escape 0xE08: JpgDone rises\n"
          "         by the number of images). Each image is compared with WIC: luma and chroma\n"
          "         PSNR at least 40 dB, a one-component image also has chroma 0x80 everywhere.\n"
          "         Without a RKJPEGD node every item is skipped\n"
          "  -venc  D3D12 video encode on every hardware adapter: venc_h264_cqp, venc_h264_cbr,\n"
          "         venc_hevc_cqp, venc_hevc_cbr, venc_nonref, venc_h264_qpmap, venc_hevc_qpmap,\n"
          "         venc_h264_absmap, venc_stats_h264 and venc_stats_hevc. The probe writes the\n"
          "         parameter sets, encodes on one encode queue and resolves the metadata on\n"
          "         another, then decodes the stream on the same adapter (the -vdec path) and\n"
          "         compares every frame with the source pattern by PSNR. The QP-map items send\n"
          "         a map (the left half at +10, or every block at 34 in absolute mode) and check\n"
          "         AverageQP; the stats items check the intra and inter coding unit counts. The\n"
          "         QP-map items are skipped with reason=qpmap_not_reported without\n"
          "         RATE_CONTROL_DELTA_QP_AVAILABLE. PSNR floor, CBR bitrate, AverageQP and the\n"
          "         coding unit counts are judged on RK3588 only\n"
          "  -vproc D3D12 video processing on every hardware adapter: vproc_nv12_bgra_601,\n"
          "         vproc_nv12_bgra_709, vproc_full_range, vproc_scale, vproc_rotate_mirror,\n"
          "         vproc_rect_bg, vproc_p010_in, vproc_yuy2_in, vproc_ayuv_in, vproc_rgb_in,\n"
          "         vproc_nv12_out, vproc_alpha_blend, vproc_bob, vproc_procamp,\n"
          "         vproc_deint_custom and vproc_deint_custom_order. The first fourteen send an\n"
          "         8x8 flat block pattern through ProcessFrames1 and compare block centers with a\n"
          "         CPU reference (per channel within 2; vproc_bob and vproc_procamp judged on\n"
          "         RK3588 only); the last two exercise offscreen CUSTOM deinterlacing with\n"
          "         reference frames (SKIP when CUSTOM is not reported; judged on RK3588 only)\n"
          "  -vlut  D3D12 video processing 1D/3D lookup tables on every hardware adapter:\n"
          "         vlut_runtime (QueryInterface for ID3D12VideoDevice5 and\n"
          "         ID3D12VideoProcessCommandList5; without them the whole group is SKIP\n"
          "         reason=runtime_no_lut and the other three items do not run), vlut_caps\n"
          "         (class 53 PROCESS_SUPPORT1 for a CUSTOM R10G10B10A2 and a CUSTOM P010\n"
          "         input: support with LUT flags 0x7/1024/0x3/0xF), vlut_rgb (64x64\n"
          "         R8G8B8A8 gradient (4x, 4y, 128) with an identity CSC, a 1D table\n"
          "         (i/1023)^2.2 and a 17x17x17 cube (r^2, g*b, (r+g+b)/3), once TRILINEAR\n"
          "         and once TETRAHEDRAL; each channel within 2 of the CPU reference) and\n"
          "         vlut_yuv (constant NV12 Y=128 U=64 V=192 with an identity CSC and\n"
          "         identity tables, the 3D LUT output space RGB full BT.709: (192, 64, 128)\n"
          "         per pixel, each channel within 1). Values are judged on RK3588 only;\n"
          "         other GPUs print INFO and SKIP reason=driver_specific_value, or SKIP\n"
          "         reason=lut_not_reported when the driver does not report the LUT\n"
          "         compound. Offscreen, no window\n"
          "  -vaux  D3D12 video queues and auxiliary commands on every hardware adapter:\n"
          "         vaux_queue (decode, process and encode queues: empty list, Signal, Wait on a\n"
          "         CPU-signaled fence, timestamp frequencies), vaux_wbi (WriteBufferImmediate in\n"
          "         the three modes), vaux_timestamp (timestamps around one frame of work, mapped to\n"
          "         the direct queue calibration), vaux_decode_stats (decode statistics of H.264\n"
          "         and of damaged frames), vaux_resolve (queries resolved again at offsets\n"
          "         8 and 72) and vaux_predication (SetPredication with values 0 and 1 around one\n"
          "         frame of work). The 10 ms window and the corrupted-frame status are values of\n"
          "         this driver: judged on RK3588; other GPUs print INFO and SKIP\n"
          "         reason=driver_specific_value when they differ\n"
          "  -vpure pure-logic checks of the video groups; creates no device\n"
          "         Video groups run in the order -vcaps, -vres, -vdec, -vhist, -vdeclegacy,\n"
          "         -vdecjpeg, -venc, -vproc, -vlut, -vaux, -vpure, each after\n"
          "         a line 'INFO group <switch>'. Generic checks are judged on every adapter (a rejected\n"
          "         step is FAIL on this driver and SKIP reason=<step> hr= on other GPUs); values\n"
          "         of this driver are judged only on the RK3588 adapter, other GPUs print INFO and\n"
          "         SKIP reason=driver_specific_value. Exclusive with every group above, -warp and\n"
          "         -core; opens no window and draws nothing\n"
          "  -via d3d12  with -file <stream> and exactly one of -h264, -hevc, -vp9 or -av1: decode\n"
          "         one conformance stream through ID3D12VideoDecodeCommandList::DecodeFrame, read\n"
          "         every output back and write one 'CONF <name> codec= result= frames= first_bad=\n"
          "         md5= reason=' line (same fields and MD5 rule as vdecprobe -file). -md5 <list>\n"
          "         per-frame MD5 list, -md5all <md5> whole-stream MD5, -obu annexb|section5 for\n"
          "         AV1 .obu files, -save <dir> writes the first differing frame as I420. Uses the\n"
          "         first adapter of this driver; -Luid picks another GPU (adapters that are not\n"
          "         this driver's refuse sub-segments below 196x196). Exclusive with every other\n"
          "         group, -warp, -core and -expect-*; -file, the format switches, -md5, -md5all,\n"
          "         -obu and -save need -via d3d12. Opens no window and draws nothing\n"
          "  -Luid <high>:<low>  video groups, -fl, -etw and -via d3d12 test only this adapter\n"
          "         (hex, 0x optional, as in the -caps D12P-ADAPTER line); needs -fl, -etw,\n"
          "         -via d3d12 or a GPU video group\n"
          "  -expect-h264, -expect-hevc, -expect-av1 (decode), -expect-h264e, -expect-hevce,\n"
          "         -expect-h264ltr (encode) <on|off>: the state of this driver's video switch;\n"
          "         judged only on the RK3588 adapter. Without it only reported formats are\n"
          "         checked. Needs a GPU video group\n"
          "  -debuglayer enable the D3D12 debug layer before -sm6, -omm or any GPU video group\n"
          "         creates a device; at the end of every subtest each queued debug-layer message\n"
          "         is printed as 'D12P-DBG <severity> <ID> <text>' (severity is the numeric value\n"
          "         of D3D12_MESSAGE_SEVERITY: 0=CORRUPTION, 1=ERROR, 2=WARNING, 3=INFO, 4=MESSAGE)\n"
          "         and the queue is cleared. Without the debug layer runtime (d3d12SDKLayers.dll\n"
          "         missing) one D12P-DBG line states it and the groups run on. Messages are also\n"
          "         drained before a device is replaced. Needs -sm6, -omm, -via d3d12 or a GPU\n"
          "         video group\n"
          "  -seconds <n>  how long -dflip runs (seconds, 1-3600, default 20)\n"
          "  -size <n>  -dflip window edge in pixels (64-4096); without it the window covers\n"
          "         the primary display\n"
          "  -cache create a device at 11_0 on every hardware adapter and run the pipeline\n"
          "         library subtests (store one compute and one graphics pipeline state in an\n"
          "         ID3D12PipelineLibrary, serialize it to a fixed file under %%TEMP%%, release the\n"
          "         device, create a new device, load both pipelines from that file and run the\n"
          "         same 64-group dispatch and 64x64 offscreen quad; each readback is compared\n"
          "         byte for byte with the one made by the directly built pipelines). Offscreen,\n"
          "         no window.\n"
          "  -second with -cache: only the loading half, reading the library file left by an\n"
          "         earlier run (cross-process check); the whole group is skipped with\n"
          "         reason=no_library when the file is missing\n"
          "  -bgp   create a device at 11_0 (falling back to 1_0_CORE) on every hardware\n"
          "         adapter and run the background-processing subtests (D3D12_OPTIONS6,\n"
          "         ID3D12Device6::SetBackgroundProcessingMode, COMMIT_RESULTS event wait\n"
          "         after creating a compute pipeline, and DISABLE_BACKGROUND_WORK record);\n"
          "         opens no window and draws nothing\n"
          "  -share [-d3d11] create a device at 11_0 on every hardware adapter, print three sharing\n"
          "         capabilities (CrossNodeSharingTier, CrossAdapterRowMajorTextureSupported,\n"
          "         SharedResourceCompatibilityTier; printed, not judged) and run the cross-process\n"
          "         sharing subtests: the parent creates a shared heap, buffer or texture, writes\n"
          "         patterns through an upload heap, waits for the queue, takes an inheritable NT\n"
          "         handle (CreateSharedHandle, GENERIC_ALL) and spawns a child of itself\n"
          "         (internal argument -sharechild); the child creates its own 11_0 device and\n"
          "         direct queue on the same-LUID adapter, opens the handle with OpenSharedHandle,\n"
          "         copies the content into readback buffers and compares byte for byte\n"
          "         (R16G16B16A16_FLOAT compared bitwise, that is byte-wise); the parent releases\n"
          "         its objects only after the child exits. Twelve subtests: share_caps (the three\n"
          "         capabilities), share_heap (two placed buffers on a shared heap), share_buffer\n"
          "         (committed buffer), share_tex_rt, share_tex_uav, share_tex_mips (committed\n"
          "         textures), share_tex_1d, share_tex_3d, share_tex_msaa (one child each), share_tex_fmt (three 64x64 formats, one child each),\n"
          "         share_tex_ds (64x64 D32_FLOAT, D16_UNORM, D24_UNORM_S8_UINT and\n"
          "         D32_FLOAT_S8X24_UINT depth-stencil textures, one child each; the parent\n"
          "         clears them to depth 0.5 and stencil 3, the child opens them and reads\n"
          "         back plane by plane, then clears them to depth 0.25 and stencil 5 on its\n"
          "         own device and the parent reads that back, so both sides read and write\n"
          "         the same content) and\n"
          "         share_cross_adapter (cross-adapter heaps, one ALLOW_CROSS_ADAPTER buffer and\n"
          "         one row-major texture; the four hr values are recorded, not judged, and the\n"
          "         subtest always passes). With -d3d11 the group runs six more in-process\n"
          "         subtests that open textures across D3D11 and D3D12 on the same-LUID adapter\n"
          "         (d3d11.dll loaded with LoadLibraryA, interfaces taken to ID3D11Device1;\n"
          "         D3D11 textures carry MISC_SHARED plus MISC_SHARED_NTHANDLE and hand out\n"
          "         handles through IDXGIResource1::CreateSharedHandle, D3D12 opens them with\n"
          "         OpenSharedHandle; the D3D11 side waits with Flush plus a D3D11_QUERY_EVENT,\n"
          "         the D3D12 side on a fence): share11_to_12_rt (256x256 B8G8R8A8_UNORM built by\n"
          "         D3D11 with a four-quadrant pattern, opened and compared per pixel by D3D12),\n"
          "         share11_to_12_mips (64x64 R8G8B8A8_UNORM with 7 mips; skipped with\n"
          "         reason=no_ext_resource_sharing when the D3D11 device does not report\n"
          "         ExtendedResourceSharing), share11_to_12_nv12 (256x256 NV12, both planes;\n"
          "         skipped with reason=nv12_not_shareable when the D3D11 device does not report\n"
          "         NV12 as shareable), and share12_to_11_rt, share12_to_11_uav,\n"
          "         share12_to_11_mips (the same three committed textures as share_tex_rt,\n"
          "         share_tex_uav and share_tex_mips built by D3D12 with SHARED, opened by D3D11\n"
          "         with OpenSharedResource1, copied to a staging texture and compared level by\n"
          "         level; the last two first probe the open with a small same-shaped texture\n"
          "         and skip with reason=cross_api_open when the runtime rejects it, since the\n"
          "         D3D11 open path reconstructs only the standard combo, ALLOW_RENDER_TARGET\n"
          "         with a single mip). Every cross-API subtest reports the failing one of the\n"
          "         four steps step=create|handle|open|compare (compare with the number of bad\n"
          "         bytes and the first bad pixel). When d3d11.dll, the D3D11 device or\n"
          "         ID3D11Device1 is unavailable, the six skip with reason=no_d3d11. The whole\n"
          "         group is skipped on an adapter whose highest feature level is 1_0_CORE and\n"
          "         with -core. Exclusive with every other subcommand; opens no window and draws\n"
          "         nothing\n"
          "  -sharefence create a device at 11_0 on every hardware adapter and run the shared-fence\n"
          "         subtests. fence_child: two rounds (cpu and queue), each spawning a child of\n"
          "         itself (internal argument -sharefencechild) that opens the shared fence and a\n"
          "         shared committed buffer, waits for 1 on its own queue, copies a pattern into\n"
          "         the buffer and signals 2; the parent signals 1 over the CPU (ID3D12Fence::Signal)\n"
          "         in the first round and over the queue (ID3D12CommandQueue::Signal) in the\n"
          "         second, waits for the fence to reach 2 (SetEventOnCompletion, 5 s cap), copies\n"
          "         the buffer into a readback heap and compares against the child's pattern.\n"
          "         Each round also hands the child an auto-reset \"fence opened\" event over the\n"
          "         same inheritance list; the parent waits for that event (or the child exiting,\n"
          "         then the round fails with step=ready) before it signals 1, so the 5 s fence\n"
          "         wait starts after the child has opened the fence; the line reports it as\n"
          "         ready_ms.\n"
          "         fence_11_to_12 and fence_12_to_11 open a fence across D3D11 and D3D12 on the\n"
          "         same-LUID adapter (d3d11.dll loaded with LoadLibraryA, interfaces taken to\n"
          "         ID3D11Device5 and ID3D11DeviceContext4; 11_to_12: D3D11 creates the shared\n"
          "         fence, D3D12 opens it; 12_to_11: D3D12 creates it, D3D11 opens it with\n"
          "         OpenSharedFence). The waiting side queues Wait(1) followed by one copy; before\n"
          "         the other side signals 1 the probe waits 300 ms and the copy must not have\n"
          "         completed (the job after the wait is judged, the same way as clinterop's\n"
          "         extsema fourth pass); after the signal the copy must complete within 5 s and\n"
          "         the readback must match the pattern. When d3d11.dll, the D3D11 device or the\n"
          "         ID3D11Device5/ID3D11DeviceContext4 interfaces are unavailable, the two\n"
          "         cross-API subtests skip with reason=no_d3d11_fence. fence_cross_adapter creates\n"
          "         one fence with SHARED_CROSS_ADAPTER and only records its hr (always passes).\n"
          "         The whole group is skipped on an adapter whose highest feature level is\n"
          "         1_0_CORE and with -core. Exclusive with every other subcommand; opens no window\n"
          "         and draws nothing\n"
          "  -on12  create a device at 11_0 and a direct queue on every hardware adapter, create a\n"
          "         D3D11 device on them through D3D11On12CreateDevice (loaded at run time from\n"
          "         d3d11.dll, BGRA support, feature level 11_0) and run six subtests: on12_device\n"
          "         (reported D3D11 feature level 11_0 and CheckFeatureSupport threading),\n"
          "         on12_clear (256x256 R8G8B8A8_UNORM cleared to (0.2,0.4,0.6,1.0) and read back\n"
          "         as 51,102,153,255 per pixel), on12_wrapped (a 64x64 B8G8R8A8_UNORM D3D12\n"
          "         texture wrapped into a D3D11 render target with CreateWrappedResource, cleared\n"
          "         to (0.8,0.6,0.4,1.0), then copied back by D3D12 on the same queue; every pixel\n"
          "         reads 102,153,204,255), on12_draw (fxc DXBC vertex and pixel stages draw one\n"
          "         triangle over the center of a 64x64 target; center pixel is the pixel color\n"
          "         51,102,153,255, the corner stays the black clear color), on12_compute (fxc\n"
          "         DXBC compute stage writes out[i] = 3*i + 1 for 256 uints; every element, the\n"
          "         sum 98176 and out[255] = 766 are checked), and on12_query (D3D11_QUERY_EVENT\n"
          "         and D3D11_QUERY_TIMESTAMP_DISJOINT both complete within 5 s, Frequency is\n"
          "         printed). A failing subtest makes the ones after it skip with\n"
          "         reason=<first failing subtest>. The whole group is skipped on an adapter whose\n"
          "         highest feature level is 1_0_CORE and with -core. Exclusive with every other\n"
          "         subcommand; opens no window and draws nothing. Needs RK_D3D12=1 and\n"
          "         RK_D3D12_LEVEL=11_0 on the board (-warp on the PC)\n"
          "         With -share: seven more subtests share textures and one buffer between D3D11On12\n"
          "         and native D3D11 in this process (on12s_rt_nt, on12s_rt_kmt, on12s_keyed,\n"
          "         on12s_uav, on12s_mips, on12s_from11, on12s_buf_kmt; the last one creates a\n"
          "         1024-byte buffer whose 256 uints are 7i+3, opens its legacy shared handle\n"
          "         natively and checks all 256 uints after creating an SRV and a UAV on the\n"
          "         opened buffer; D3D11 takes no NT handle for buffers, so a buffer shares\n"
          "         through the legacy handle only)\n"
          "  -t <ms>  watchdog for -tile and -rtas (entire group), -rq and -rtp (each step: the\n"
          "         time restarts whenever a subtest or step begins) and each -share and\n"
          "         -sharefence child process (1000-600000, default 60000); on timeout terminates\n"
          "         with exit code 4 (-tile, -rtas, -rq, -rtp) or step=child_timeout\n"
          "         (-share/-sharefence). Requires -tile, -rtas, -rq, -rtp, -share or -sharefence\n"
          "  -childdelay <ms>  with -sharefence: the child waits this long after it created its\n"
          "         device and before it opens the shared fence (0-60000, default 0). Probe\n"
          "         self-test only, to check that the parent's 5 s fence wait starts after the\n"
          "         \"fence opened\" event and not at the child's start. Requires -sharefence\n"
          "  -childnoise <bytes>  with -sharefence: the child writes at least this many bytes of\n"
          "         filler lines to stderr after it created its device and before it opens the\n"
          "         shared fence (0-1048576, default 0). Probe self-test only, to check that the\n"
          "         parent keeps reading the child's output while it waits. Requires -sharefence\n"
          "  -warp  same as -caps but only the WARP adapter (PC self-test); with -device,\n"
          "         -devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -hang, -tex, -sm6, -gfx,\n"
          "         -draw, -qry, -indir, -pred, -istat, -input, -gts, -gsh, -ebar, -tile, -rtas,\n"
          "         -rq, -rtp, -x12, -mesh, -sfb, -present, -dflip, -cache, -bgp, -share,\n"
          "         -sharefence or -on12 only the WARP adapter\n"
          "  -core  treat every adapter as one whose highest feature level is 1_0_CORE: the\n"
          "         subtests pick the core-level variants (raw and structured buffer views instead\n"
          "         of typed ones, upload heap for placed buffers). PC self-test of those variants;\n"
          "         the runtime does not reject anything because of this switch; -gfx, -draw,\n"
          "         -qry, -indir, -pred, -istat, -input, -gts, -gsh, -ebar, -tile, -rtas, -rq, -rtp, -x12,\n"
          "         -mesh, -sfb, -present, -dflip, -cache, -share,\n"
          "         -sharefence and -on12 skip their whole groups\n"
          "  -agility <dir>  create every device through the D3D12 runtime in <dir>:\n"
          "         D3D12GetInterface(CLSID_D3D12SDKConfiguration) -> ID3D12SDKConfiguration1::\n"
          "         CreateDeviceFactory(<n> from -agilityver, <dir>) -> ID3D12DeviceFactory::\n"
          "         CreateDevice. Prints one D12P-MEM a<n> agility line per adapter with config_hr,\n"
          "         factory_hr and device_hr; a failure is reported as-is and not retried with the\n"
          "         system runtime. Applies to every subcommand that creates a device\n"
          "  -agilityver <n>  Agility SDK version of the runtime given with -agility (1-1000000);\n"
          "         requires -agility\n"
          "  -only <name,...>  with exactly one of -rtp, -rtas, -rq or -venc: run only the\n"
          "         listed subtests (TEST line names). For RT groups the caps item and setup\n"
          "         always run, dependencies run too (the -rtp launches need rtp_so), and items\n"
          "         judged by one function run together; for -venc only the selected items run.\n"
          "         Every other item prints TEST <name> SKIP a<n> reason=not_selected. A name\n"
          "         that is not a subtest of the group is a bad argument\n"
          "  -adapter first|<high>:<low>  keep one adapter in the table: first = the first\n"
          "         hardware (non-software) adapter in DXGI order, <high>:<low> = the adapter\n"
          "         with this LUID (hex). Prints D12P-ADAPTER-PICK with the mode and the number\n"
          "         of adapters dropped. Not with -warp\n"
          "  -coldcache  after the first device on each adapter is created, clear the\n"
          "         runtime-held shader cache of the driver (ID3D12Device9::ShaderCacheControl,\n"
          "         IMPLICIT_D3D_CACHE_FOR_DRIVER, CLEAR) and print one D12P-COLDCACHE line with\n"
          "         both return values; a failure is reported, not counted\n"
          "  -fresh  with -rtp: every subtest builds its own state object instead of taking\n"
          "         the one with the same description built earlier in this run\n"
          "  -h     this help\n"
          "\n"
          "Exit codes: 0 = fail=0; 1 = probe errors; 2 = bad arguments; 4 = -hang, -tile, -rtas, -rq or -rtp watchdog.\n"
          "Last line: RESULT pass=<n> fail=<n> exit=<code> skip=<number of TEST ... SKIP lines>.\n"
          "Output line formats: docs\\d3d12\\testing\\probe-compute\\reference.md (-pso, -queue, -bind, -cmd, -compute, -bgp: README.md);\n"
          "         -sm6 and -tile: docs\\d3d12\\testing\\probe-12x\\README.md; -tex, -gfx, -draw, -qry, -indir, -pred, -istat, -input,\n"
          "         -gts, -gsh, -x12, -present, -handletypes, -dflip, -cache, -share, -sharefence and -on12: docs\\d3d12\\testing\\probe-graphics\\README.md;\n"
          "         -ebar: d3d12probe_ebar.h (lines D12P-EBAR a<n> test=<name> PASS|FAIL|SKIP);\n"
          "         -rq: d3d12probe_rq.h (lines D12P-RQ a<n> test=<name> ...);\n"
          "         -rtp: d3d12probe_rtp.h (lines D12P-RTP a<n> test=<name> ...);\n"
          "         -mesh: d3d12probe_mesh.h (lines D12P-MESH a<n> test=<name> ...);\n"
          "         -hang: d3d12probe_hang.h (lines D12P-HANG a<n> step=<name> PASS|FAIL|INFO);\n"
          "         -vcaps, -vres, -vdec, -vhist, -vdeclegacy, -vdecjpeg, -venc, -vproc, -vlut, -vaux, -vpure and -via d3d12: docs\\video\\testing\\d3d12probe-video\\reference.md.\n"
          "Screen: only -present and -dflip open a window; every other subcommand opens no\n"
          "         window and draws nothing.\n"
          "  1. -present setup subtests: one 256x256 topmost borderless window, top-left corner\n"
          "     at screen (64,64), window-class background brush RGB(64,64,64). Present is not\n"
          "     called; the window keeps this one color.\n"
          "  2. -present present subtests: the same window. Every frame is cleared to\n"
          "     RGB(64,64,64) (257/1023 for 10-bit, 0.0513 linear for FP16) with one 32x32\n"
          "     square RGB(0,160,0) at y = 112, moved 4 pixels right per frame and wrapped to\n"
          "     x = 16 past width - 48. The background never changes; a 192-wide buffer is\n"
          "     stretched to the window by the compositor. No red, no whole-screen\n"
          "     alternation.\n"
          "  3. -dflip: one borderless window that covers the primary display (-size <n> makes\n"
          "     it an n x n window in the middle of the display). Every frame is cleared to\n"
          "     RGB(64,64,64) with one 48x48 square RGB(0,160,0) on the horizontal center line\n"
          "     of the screen, moved 4 pixels right per frame. Entering and leaving the\n"
          "     full-screen window are the only two large-area changes, 20 seconds apart (or\n"
          "     the -seconds duration). No red, no flicker.\n"
          "Read-only: no registry writes, no driver store writes.\n");
}

/* -mem 与 -pso：放在共用的小工具之后，用上面的适配器表、d12p_create12 与 d12p_test */
#include "d3d12probe_mem.h"
#include "d3d12probe_pso.h"

/* -queue、-bind、-cmd 与 -compute 组：同样放在共用的小工具之后 */
#include "d3d12probe_queue.h"
#include "d3d12probe_bind.h"
#include "d3d12probe_cmd.h"
#include "d3d12probe_compute.h"

/* -hang 组：放在 -pso 与 -compute 之后（用它们的根签名、转换与 UAV 视图、执行等待） */
#include "d3d12probe_hang.h"

/* -tex 组：同样放在共用的小工具之后 */
#include "d3d12probe_tex.h"

/* -sm6 组：放在 -pso 与 -compute 之后（用它们的根签名、管线状态与命令对象） */
#include "d3d12probe_sm6.h"

/* -gfx 组：同样放在共用的小工具与 d3d12probe_pso.h 之后（复用其中的空根签名与序列化） */
#include "d3d12probe_gfx.h"

/* -adv 组：放在 -gfx 之后（用它的 checked 运行器，以及 -compute、-cmd 的命令与图样工具） */
#include "d3d12probe_adv.h"

/* -draw 组：放在 -gfx 之后（用它的图形着色器查表、缺省状态、根签名与运行器） */
#include "d3d12probe_draw.h"

/* -dbt 组：放在 -draw 之后（用它的离屏渲染目标、深度模板、回读与执行等待） */
#include "d3d12probe_dbt.h"

/* -sfb 组：放在 -dbt 之后（用它的离屏渲染目标与回读、-draw 的命令三件套、-compute 的
 * 转换与描述符工具、-pso 的根签名与管线状态建法） */
#include "d3d12probe_sfb.h"

/* -qry 组：放在 -draw 之后（用它的渲染目标、深度模板、命令列表与管线状态的建法） */
#include "d3d12probe_qry.h"

/* -indir 组：放在 -qry 之后（用它的渲染目标、命令列表、着色器查表与执行等待） */
#include "d3d12probe_indir.h"
#include "d3d12probe_pred.h"

/* -istat 组：放在 -pred 之后（用 -indir 的一对渲染目标、录制开头与参数排布，以及 -draw
 * 的上传、渲染目标与管线状态建法） */
#include "d3d12probe_istat.h"

/* -input 组：放在 -pred 之后（用 -draw 的渲染目标与回读结构、顶点与索引缓冲的上传、
 * 图形组的缺省状态与管线状态建立、执行等待） */
#include "d3d12probe_input.h"

/* -gts 组：放在 -qry 之后（用它的渲染目标、命令列表与逐像素比对） */
#include "d3d12probe_gts.h"

/* -gsh 组：放在 -gfx 之后（用它的运行器、拒绝项的换设备与图形管线状态的建立） */
#include "d3d12probe_gsh.h"

/* -present 组：放在 -draw 之后（用图形组的运行器） */
#include "d3d12probe_present.h"
/* -etw 组：放在 -present 之后（用图形组的运行器、缓冲与纹理的建法与执行等待） */
#include "d3d12probe_etw.h"

/* -ebar 组：放在 -draw 之后（用它的图形管线状态、渲染目标与回读的建法） */
#include "d3d12probe_ebar.h"
/* -x12 组：放在 -draw 之后（用它的渲染目标、命令列表、管线状态与逐像素比对） */
#include "d3d12probe_x12.h"
/* -mesh 组：放在 -x12 之后（用它的多层渲染目标与回读、视口设置与管线状态流的子对象类型） */
#include "d3d12probe_mesh.h"
/* -cache 组：放在最后（用 -draw 的目标与读回、-compute 的 UAV 表与缓冲、图形组的运行器） */
#include "d3d12probe_cache.h"
/* -bgp 组：放在 -cache 之后（用公共设备工具与 d3d12probe_pso.h 的计算管线状态建法） */
#include "d3d12probe_bgp.h"
/* -share 组：放在 -cache 之后（用图形组的运行器、缓冲与队列的建法、执行等待、上传堆写
 * 图样与 -draw 的队列三件套） */
#include "d3d12probe_share.h"
/* -sharefence 组：放在 -share 之后（用它的图样、共享缓冲与句柄的建法、子进程的自建设备
 * 与管道收字节、图形组的运行器与 -draw 的队列三件套） */
#include "d3d12probe_sharefence.h"
/* -tools 组：放在 -share 之后（用图形组的运行器、缓冲的建法与 -share 的子进程起法与
 * 收割） */
#include "d3d12probe_tools.h"
/* -on12 组：放在 -sharefence 之后（用图形组的运行器、建队列、执行等待与 -share 的 D3D11
 * 等待） */
#include "d3d12probe_on12.h"
/* -tile 组：放在 -on12 之后（用图形组的换设备、-draw 的队列三件套、共用的建堆建缓冲与
 * -share 的看门狗限时） */
#include "d3d12probe_tile.h"
/* 视频组：纯逻辑在前（不访问 GPU），框架与公共函数其次（用上面的适配器表、d12p_test 与缓冲、
 * 队列的建法），各组的头在最后 */
#include "d3d12probe_vpure.h"
#include "d3d12probe_video.h"
#include "d3d12probe_vcaps.h"
#include "d3d12probe_vres.h"
#include "d3d12probe_vdec.h"
/* -via d3d12：一致性码流经 D3D12 视频解码（用 -vdec 的公共解码路径与 vdecprobe 的共用帧循环） */
#include "d3d12probe_vconf.h"
/* -vhist 组：接在 -vdec 之后（复用它的公共解码路径与码流向量） */
#include "d3d12probe_vhist.h"
/* -vdeclegacy 与 -vdecjpeg：放在 -vdec 之后（用它的公共解码路径与判定的两层），宿主一侧的
 * 解析与参照取解码探针的纯逻辑头 */
#include "d3d12probe_vleg.h"
#include "d3d12probe_venc.h"
#include "d3d12probe_vproc.h"
/* -vlut 组：接在 -vproc 之后（复用视频处理的队列与纹理建法、纯逻辑里的格式短名） */
#include "d3d12probe_vlut.h"
#include "d3d12probe_vaux.h"

/* -fl 组复用图形管线状态工具与适配器 LUID 参数。 */
#include "d3d12probe_fl.h"

/* -rplayers 组复用 -fl 组的 UAV 根签名与 16x16 的视口。 */
#include "d3d12probe_rpl.h"

/* -rtas 组：放在最后（用 -compute 的队列三件套、-cmd 的执行等待、-tile 的换设备与 -share
 * 的看门狗限时；-rq 组接在它之后，用它的场景与构建函数） */
#include "d3d12probe_rtas.h"
/* -rq 组：用 -rtas 的场景、三份顶层副本与命令列表的执行等待 */
#include "d3d12probe_rq.h"
/* -rtp 组：用 -pso 的根签名建法与容器检查，建状态对象之后再派发光线 */
#include "d3d12probe_rtp.h"
#include "d3d12probe_omm.h"

int
main(int argc, char **argv)
{
   /* 一行输出一次写出，不在行中间与标准错误的行交错：见 d12p_printf */
   setvbuf(stdout, NULL, _IOFBF, D12P_STDOUT_BUF);

   int arg_err = 0;
   int loop_given = 0;
   int gfxloop_given = 0;
   int seconds_given = 0;
   int size_given = 0;
   int hold_given = 0;
   int expect_given = 0;
   int t_given = 0;
   int childdelay_given = 0;
   int childnoise_given = 0;
   int agilityver_given = 0;
   int caps_given = 0;
   const char *vconf_first = NULL; /* 第一个只与 -via 同用的开关（-file、格式组、-md5、-md5all、-obu、-save） */
   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-caps") == 0) {
         /* 缺省子命令，可显式给 */
         caps_given = 1;
      } else if (strcmp(argv[i], "-device") == 0) {
         g_device = 1;
      } else if (strcmp(argv[i], "-loop") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -loop needs a count (1-1000)\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 1000) {
            fprintf(stderr, "d3d12probe: -loop '%s' is not a count in 1-1000\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_loop_n = (unsigned)v;
         loop_given = 1;
      } else if (strcmp(argv[i], "-devloop") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -devloop needs a count (1-1000)\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 1000) {
            fprintf(stderr, "d3d12probe: -devloop '%s' is not a count in 1-1000\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_devloop = 1;
         g_devloop_n = (unsigned)v;
      } else if (strcmp(argv[i], "-mem") == 0) {
         g_mem = 1;
      } else if (strcmp(argv[i], "-pso") == 0) {
         g_pso = 1;
      } else if (strcmp(argv[i], "-queue") == 0) {
         g_queue = 1;
      } else if (strcmp(argv[i], "-bind") == 0) {
         g_bind = 1;
      } else if (strcmp(argv[i], "-cmd") == 0) {
         g_cmd = 1;
      } else if (strcmp(argv[i], "-compute") == 0) {
         g_compute = 1;
      } else if (strcmp(argv[i], "-hang") == 0) {
         g_hang = 1;
         /* 超时可省：只在下一项不是开关时取数。越界按用法错误处理 */
         if (i + 1 < argc && argv[i + 1][0] != '-') {
            char *end = NULL;
            const long v = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || v < (long)D12P_HANG_TIMEOUT_MIN ||
                v > (long)D12P_HANG_TIMEOUT_MAX) {
               fprintf(stderr, "d3d12probe: -hang '%s' is not a timeout in 1000-60000\n", argv[i]);
               arg_err = 1;
            } else {
               g_hang_ms = (unsigned)v;
            }
         }
      } else if (strcmp(argv[i], "-dry") == 0) {
         g_hang_dry = 1;
      } else if (strcmp(argv[i], "-remove") == 0) {
         g_hang_remove = 1;
      } else if (strcmp(argv[i], "-tex") == 0) {
         g_tex = 1;
      } else if (strcmp(argv[i], "-gfx") == 0) {
         g_gfx = 1;
      } else if (strcmp(argv[i], "-gfxloop") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -gfxloop needs a count (1-1000)\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 1000) {
            fprintf(stderr, "d3d12probe: -gfxloop '%s' is not a count in 1-1000\n", argv[i]);
            arg_err = 1;
            continue;
         }
         d12p_gfx_loop_n = (unsigned)v;
         gfxloop_given = 1;
      } else if (strcmp(argv[i], "-draw") == 0) {
         g_draw = 1;
      } else if (strcmp(argv[i], "-qry") == 0) {
         g_qry = 1;
      } else if (strcmp(argv[i], "-indir") == 0) {
         g_indir = 1;
      } else if (strcmp(argv[i], "-pred") == 0) {
         g_pred = 1;
      } else if (strcmp(argv[i], "-istat") == 0) {
         g_istat = 1;
      } else if (strcmp(argv[i], "-input") == 0) {
         g_input = 1;
      } else if (strcmp(argv[i], "-gts") == 0) {
         g_gts = 1;
      } else if (strcmp(argv[i], "-gsh") == 0) {
         g_gsh = 1;
      } else if (strcmp(argv[i], "-ebar") == 0) {
         g_ebar = 1;
      } else if (strcmp(argv[i], "-tile") == 0) {
         g_tile = 1;
      } else if (strcmp(argv[i], "-rtas") == 0) {
         g_rtas = 1;
      } else if (strcmp(argv[i], "-rq") == 0) {
         g_rq = 1;
      } else if (strcmp(argv[i], "-rtp") == 0) {
         g_rtp = 1;
      } else if (strcmp(argv[i], "-omm") == 0) {
         g_omm = 1;
      } else if (strcmp(argv[i], "-force") == 0) {
         g_rtas_force = 1;
      } else if (strcmp(argv[i], "-tier2") == 0) {
         g_tier2 = 1;
      } else if (strcmp(argv[i], "-x12") == 0) {
         g_x12 = 1;
      } else if (strcmp(argv[i], "-mesh") == 0) {
         g_mesh = 1;
      } else if (strcmp(argv[i], "-adv") == 0) {
         g_adv = 1;
      } else if (strcmp(argv[i], "-dbt") == 0) {
         g_dbt = 1;
      } else if (strcmp(argv[i], "-sfb") == 0) {
         g_sfb = 1;
      } else if (strcmp(argv[i], "-sm6") == 0) {
         g_sm6 = 1;
      } else if (strcmp(argv[i], "-fl") == 0) {
         g_fl = 1;
      } else if (strcmp(argv[i], "-rplayers") == 0) {
         g_rplayers = 1;
      } else if (strcmp(argv[i], "-present") == 0) {
         g_present = 1;
      } else if (strcmp(argv[i], "-etw") == 0) {
         g_etw = 1;
      } else if (strcmp(argv[i], "-tools") == 0) {
         g_tools = 1;
      } else if (strcmp(argv[i], "-hold") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -hold needs a duration in 0-%u ms\n", D12P_ETW_HOLD_MAX);
            arg_err = 1;
            continue;
         }
         {
            const long v = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || v < 0 || v > (long)D12P_ETW_HOLD_MAX) {
               fprintf(stderr, "d3d12probe: -hold '%s' is not a duration in 0-%u ms\n", argv[i],
                       D12P_ETW_HOLD_MAX);
               arg_err = 1;
               continue;
            }
            g_etw_hold = (unsigned)v;
         }
         hold_given = 1;
      } else if (strcmp(argv[i], "-handletypes") == 0) {
         g_handletypes = 1;
      } else if (strcmp(argv[i], "-dflip") == 0) {
         g_dflip = 1;
      } else if (strcmp(argv[i], "-seconds") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -seconds needs a duration in 1-3600\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 3600) {
            fprintf(stderr, "d3d12probe: -seconds '%s' is not a duration in 1-3600\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_dflip_seconds = (unsigned)v;
         seconds_given = 1;
      } else if (strcmp(argv[i], "-size") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -size needs an edge in 64-4096\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 64 || v > 4096) {
            fprintf(stderr, "d3d12probe: -size '%s' is not an edge in 64-4096\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_dflip_size = (unsigned)v;
         size_given = 1;
      } else if (strcmp(argv[i], "-cache") == 0) {
         g_cache = 1;
      } else if (strcmp(argv[i], "-second") == 0) {
         g_cache_second = 1;
      } else if (strcmp(argv[i], "-bgp") == 0) {
         g_bgp = 1;
      } else if (strcmp(argv[i], "-share") == 0) {
         g_share = 1;
      } else if (strcmp(argv[i], "-d3d11") == 0) {
         g_share_d3d11 = 1;
      } else if (strcmp(argv[i], "-sharefence") == 0) {
         g_sharefence = 1;
      } else if (strcmp(argv[i], "-on12") == 0) {
         g_on12 = 1;
      } else if (strcmp(argv[i], "-t") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -t needs a timeout in %u-%u ms\n", D12P_SHARE_TIMEOUT_MIN,
                    D12P_SHARE_TIMEOUT_MAX);
            arg_err = 1;
            continue;
         }
         {
            const long v = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || v < (long)D12P_SHARE_TIMEOUT_MIN ||
                v > (long)D12P_SHARE_TIMEOUT_MAX) {
               fprintf(stderr, "d3d12probe: -t '%s' is not a timeout in %u-%u ms\n", argv[i],
                       D12P_SHARE_TIMEOUT_MIN, D12P_SHARE_TIMEOUT_MAX);
               arg_err = 1;
               continue;
            }
            d12p_share_ms = (unsigned)v;
         }
         t_given = 1;
      } else if (strcmp(argv[i], "-childdelay") == 0) {
         /* 自测用：-sharefence 的子进程在打开栅栏之前等这么久，用例检验父进程的 5 秒
          * 栅栏等待从收到"已打开"事件之后算；子进程由父进程带上同一个值 */
         char *end = NULL;

         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -childdelay needs a delay in 0-%u ms\n", D12P_SF_CHILDDELAY_MAX);
            arg_err = 1;
            continue;
         }
         {
            const long v = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || v < 0 || v > (long)D12P_SF_CHILDDELAY_MAX) {
               fprintf(stderr, "d3d12probe: -childdelay '%s' is not a delay in 0-%u ms\n", argv[i],
                       D12P_SF_CHILDDELAY_MAX);
               arg_err = 1;
               continue;
            }
            d12p_sf_childdelay_ms = (unsigned)v;
         }
         childdelay_given = 1;
      } else if (strcmp(argv[i], "-childnoise") == 0) {
         /* 自测用：-sharefence 的子进程在打开栅栏之前往标准错误写这么多字节，用例检验父
          * 进程等"已打开"期间照样读走子进程的输出；子进程由父进程带上同一个值 */
         char *end = NULL;

         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -childnoise needs a byte count in 0-%u\n", D12P_SF_CHILDNOISE_MAX);
            arg_err = 1;
            continue;
         }
         {
            const long v = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || v < 0 || v > (long)D12P_SF_CHILDNOISE_MAX) {
               fprintf(stderr, "d3d12probe: -childnoise '%s' is not a byte count in 0-%u\n", argv[i],
                       D12P_SF_CHILDNOISE_MAX);
               arg_err = 1;
               continue;
            }
            d12p_sf_childnoise_bytes = (unsigned)v;
         }
         childnoise_given = 1;
      } else if (strcmp(argv[i], "-sharechild") == 0) {
         /* 内部参数：-share 的父进程起子进程时带上（子测试名、共享句柄值、父进程适配器的
          * LUID 与图样种子，十六进制）。子进程只运行 d12p_share_child_run */
         if (i + 2 >= argc) {
            fprintf(stderr, "d3d12probe: -sharechild needs <name> <handle> [0x<high>:<low> [0x<seed>]]\n");
            arg_err = 1;
            continue;
         }
         d12p_share_child_name = argv[++i];
         d12p_share_child_handle = strtoull(argv[++i], NULL, 16);
         /* LUID 与种子可省（手工调试用）；父进程两个都带 */
         if (i + 1 < argc && strchr(argv[i + 1], ':') != NULL) {
            uint32_t hi = 0, lo = 0;
            if (!d12v_pure_parse_luid(argv[++i], &hi, &lo)) {
               fprintf(stderr, "d3d12probe: -sharechild LUID '%s' is not <high>:<low> in hex\n", argv[i]);
               arg_err = 1;
               continue;
            }
            d12p_share_child_luid_hi = hi;
            d12p_share_child_luid_lo = lo;
         }
         if (i + 1 < argc && argv[i + 1][0] != '-')
            d12p_share_child_seed = (unsigned)strtoul(argv[++i], NULL, 0);
      } else if (strcmp(argv[i], "-toolschild") == 0) {
         /* 内部参数：-tools 的 tools_asds_set 起子进程时带上（交法 same、other 或 none，父进程
          * 适配器的 LUID，交回的数据块的十六进制；none 时没有数据块）。子进程只运行
          * d12p_tools_child_run */
         uint32_t hi = 0, lo = 0;

         if (i + 2 >= argc) {
            fprintf(stderr, "d3d12probe: -toolschild needs <same|other|none> 0x<high>:<low> [<blob hex>]\n");
            arg_err = 1;
            continue;
         }
         d12p_tools_child_mode = argv[++i];
         if (strcmp(d12p_tools_child_mode, "same") != 0 && strcmp(d12p_tools_child_mode, "other") != 0 &&
             strcmp(d12p_tools_child_mode, "none") != 0) {
            fprintf(stderr, "d3d12probe: -toolschild mode '%s' is not same, other or none\n", d12p_tools_child_mode);
            arg_err = 1;
            continue;
         }
         if (!d12v_pure_parse_luid(argv[++i], &hi, &lo)) {
            fprintf(stderr, "d3d12probe: -toolschild LUID '%s' is not <high>:<low> in hex\n", argv[i]);
            arg_err = 1;
            continue;
         }
         d12p_tools_child_luid_hi = hi;
         d12p_tools_child_luid_lo = lo;
         if (i + 1 < argc && argv[i + 1][0] != '-')
            d12p_tools_child_hex = argv[++i];
      } else if (strcmp(argv[i], "-sharefencechild") == 0) {
         /* 内部参数：-sharefence 的父进程起子进程时带上（子测试名、共享栅栏句柄值、共享
          * 缓冲句柄值、"栅栏已打开"事件句柄值、父进程适配器的 LUID 与图样种子，十六进
          * 制）。子进程只运行 d12p_sf_child_run */
         if (i + 4 >= argc) {
            fprintf(stderr, "d3d12probe: -sharefencechild needs <name> <fence handle> <buffer handle> "
                            "<ready event handle> [0x<high>:<low> [0x<seed>]]\n");
            arg_err = 1;
            continue;
         }
         d12p_sf_child_name = argv[++i];
         d12p_sf_child_fence = strtoull(argv[++i], NULL, 16);
         d12p_sf_child_buf = strtoull(argv[++i], NULL, 16);
         d12p_sf_child_ready = strtoull(argv[++i], NULL, 16);
         /* LUID 与种子可省（手工调试用）；父进程两个都带 */
         if (i + 1 < argc && strchr(argv[i + 1], ':') != NULL) {
            uint32_t hi = 0, lo = 0;
            if (!d12v_pure_parse_luid(argv[++i], &hi, &lo)) {
               fprintf(stderr, "d3d12probe: -sharefencechild LUID '%s' is not <high>:<low> in hex\n", argv[i]);
               arg_err = 1;
               continue;
            }
            d12p_sf_child_luid_hi = hi;
            d12p_sf_child_luid_lo = lo;
         }
         if (i + 1 < argc && argv[i + 1][0] != '-')
            d12p_sf_child_seed = (unsigned)strtoul(argv[++i], NULL, 0);
      } else if (strcmp(argv[i], "-vcaps") == 0) {
         g_vcaps = 1;
      } else if (strcmp(argv[i], "-vres") == 0) {
         g_vres = 1;
      } else if (strcmp(argv[i], "-vdec") == 0) {
         g_vdec = 1;
      } else if (strcmp(argv[i], "-vhist") == 0) {
         g_vhist = 1;
      } else if (strcmp(argv[i], "-vdeclegacy") == 0) {
         g_vdeclegacy = 1;
      } else if (strcmp(argv[i], "-vdecjpeg") == 0) {
         g_vdecjpeg = 1;
      } else if (strcmp(argv[i], "-venc") == 0) {
         g_venc = 1;
      } else if (strcmp(argv[i], "-vproc") == 0) {
         g_vproc = 1;
      } else if (strcmp(argv[i], "-vlut") == 0) {
         g_vlut = 1;
      } else if (strcmp(argv[i], "-vaux") == 0) {
         g_vaux = 1;
      } else if (strcmp(argv[i], "-vpure") == 0) {
         g_vpure = 1;
      } else if (strcmp(argv[i], "-via") == 0) {
         /* -via d3d12 与下面几个开关：一段磁盘上的码流经 D3D12 视频解码（d3d12probe_vconf.h） */
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -via has no value; usage: -via d3d12 (with -file and one of -h264, -hevc, "
                            "-vp9 or -av1)\n");
            arg_err = 1;
            continue;
         }
         g_vvia = argv[++i];
      } else if (strcmp(argv[i], "-file") == 0 || strcmp(argv[i], "-md5") == 0 || strcmp(argv[i], "-md5all") == 0 ||
                 strcmp(argv[i], "-save") == 0) {
         const char *sw = argv[i];

         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: %s needs a value (%s)\n", sw,
                    strcmp(sw, "-file") == 0     ? "the stream file"
                    : strcmp(sw, "-md5") == 0    ? "the per-frame MD5 list"
                    : strcmp(sw, "-md5all") == 0 ? "the whole-stream MD5"
                                                 : "the directory for the first differing frame");
            arg_err = 1;
            continue;
         }
         if (vconf_first == NULL)
            vconf_first = sw;
         if (strcmp(sw, "-file") == 0)
            g_vfile = argv[++i];
         else if (strcmp(sw, "-md5") == 0)
            g_vmd5 = argv[++i];
         else if (strcmp(sw, "-md5all") == 0)
            g_vmd5all = argv[++i];
         else
            g_vsave = argv[++i];
      } else if (strcmp(argv[i], "-h264") == 0 || strcmp(argv[i], "-hevc") == 0 || strcmp(argv[i], "-vp9") == 0 ||
                 strcmp(argv[i], "-av1") == 0) {
         if (vconf_first == NULL)
            vconf_first = argv[i];
         g_vfile_groups++;
         g_vfile_codec = strcmp(argv[i], "-h264") == 0  ? VCF_CODEC_H264
                         : strcmp(argv[i], "-hevc") == 0 ? VCF_CODEC_HEVC
                         : strcmp(argv[i], "-vp9") == 0  ? VCF_CODEC_VP9
                                                         : VCF_CODEC_AV1;
      } else if (strcmp(argv[i], "-obu") == 0) {
         if (vconf_first == NULL)
            vconf_first = argv[i];
         if (i + 1 < argc && strcmp(argv[i + 1], "annexb") == 0) {
            g_vobu = VPA_UNIT_ANNEXB;
         } else if (i + 1 < argc && strcmp(argv[i + 1], "section5") == 0) {
            g_vobu = VPA_UNIT_SECTION5;
         } else {
            fprintf(stderr, "d3d12probe: -obu needs annexb or section5 (with -av1 -file -via d3d12)\n");
            if (i + 1 < argc)
               i++;
            arg_err = 1;
            continue;
         }
         i++;
      } else if (strcmp(argv[i], "-debuglayer") == 0) {
         g_debuglayer = 1;
      } else if (strcmp(argv[i], "-Luid") == 0) {
         uint32_t hi = 0, lo = 0;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -Luid needs <high>:<low> in hex\n");
            arg_err = 1;
            continue;
         }
         if (!d12v_pure_parse_luid(argv[++i], &hi, &lo)) {
            fprintf(stderr, "d3d12probe: -Luid '%s' is not <high>:<low> in hex\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_vluid_given = 1;
         g_vluid_hi = hi;
         g_vluid_lo = lo;
      } else if (strncmp(argv[i], "-expect-", 8) == 0) {
         int k = 0;
         while (k < D12V_EXP_N && strcmp(argv[i], g_vexpect_names[k]) != 0)
            k++;
         if (k == D12V_EXP_N) {
            fprintf(stderr, "d3d12probe: unknown argument '%s'\n", argv[i]);
            arg_err = 1;
            continue;
         }
         if (i + 1 >= argc || (strcmp(argv[i + 1], "on") != 0 && strcmp(argv[i + 1], "off") != 0)) {
            fprintf(stderr, "d3d12probe: %s needs on or off\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_vexpect[k] = strcmp(argv[++i], "on") == 0 ? 1 : 0;
         expect_given = 1;
      } else if (strcmp(argv[i], "-only") == 0) {
         if (i + 1 >= argc || !d12p_only_syntax_ok(argv[i + 1])) {
            fprintf(stderr, "d3d12probe: -only needs subtest names separated by commas (letters, digits and '_')\n");
            if (i + 1 < argc)
               i++;
            arg_err = 1;
            continue;
         }
         g_only = argv[++i];
      } else if (strcmp(argv[i], "-adapter") == 0) {
         uint32_t hi = 0, lo = 0;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -adapter needs first or <high>:<low> in hex\n");
            arg_err = 1;
            continue;
         }
         if (strcmp(argv[++i], "first") == 0) {
            g_adapter_pick = D12P_PICK_FIRST;
         } else if (d12v_pure_parse_luid(argv[i], &hi, &lo)) {
            g_adapter_pick = D12P_PICK_LUID;
            g_adapter_luid_hi = hi;
            g_adapter_luid_lo = lo;
         } else {
            fprintf(stderr, "d3d12probe: -adapter '%s' is neither first nor <high>:<low> in hex\n", argv[i]);
            arg_err = 1;
            continue;
         }
      } else if (strcmp(argv[i], "-coldcache") == 0) {
         g_coldcache = 1;
      } else if (strcmp(argv[i], "-fresh") == 0) {
         g_rtp_fresh = 1;
      } else if (strcmp(argv[i], "-warp") == 0) {
         g_warp = 1;
      } else if (strcmp(argv[i], "-core") == 0) {
         g_core = 1;
      } else if (strcmp(argv[i], "-agility") == 0) {
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -agility needs a directory\n");
            arg_err = 1;
            continue;
         }
         g_agility_path = argv[++i];
      } else if (strcmp(argv[i], "-agilityver") == 0) {
         char *end = NULL;
         if (i + 1 >= argc) {
            fprintf(stderr, "d3d12probe: -agilityver needs a version (1-1000000)\n");
            arg_err = 1;
            continue;
         }
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != '\0' || v < 1 || v > 1000000) {
            fprintf(stderr, "d3d12probe: -agilityver '%s' is not a version in 1-1000000\n", argv[i]);
            arg_err = 1;
            continue;
         }
         g_agility_ver = (unsigned)v;
         agilityver_given = 1;
      } else if (strcmp(argv[i], "-h") == 0) {
         d12p_usage();
         return 0;
      } else {
         fprintf(stderr, "d3d12probe: unknown argument '%s'\n", argv[i]);
         arg_err = 1;
      }
   }
   /* -on12 与 -share 同给时，-share 是本组内的开关（映射层的共享资源），不是顶层的 -share 组 */
   if (g_on12 && g_share) { g_on12_share = 1; g_share = 0; }
   /* -loop 只影响 -device 的建拆循环，单独给出时不起作用，因此按参数错误处理 */
   if (loop_given && !g_device) {
      fprintf(stderr, "d3d12probe: -loop requires -device\n");
      arg_err = 1;
   }
   /* -gfxloop 同样只影响 -gfx 的 gfx_loop */
   if (gfxloop_given && !g_gfx) {
      fprintf(stderr, "d3d12probe: -gfxloop requires -gfx\n");
      arg_err = 1;
   }
   /* -childdelay 只影响 -sharefence 起的子进程；子进程自己也带这个参数，由它的内部
    * 参数 -sharefencechild 表明身份 */
   if (childdelay_given && !g_sharefence && d12p_sf_child_name == NULL) {
      fprintf(stderr, "d3d12probe: -childdelay requires -sharefence\n");
      arg_err = 1;
   }
   if (childnoise_given && !g_sharefence && d12p_sf_child_name == NULL) {
      fprintf(stderr, "d3d12probe: -childnoise requires -sharefence\n");
      arg_err = 1;
   }
   /* -agility 与 -agilityver 成对使用：少一个时无法确定用哪份运行时，按参数错误处理 */
   if (g_agility_path != NULL && !agilityver_given) {
      fprintf(stderr, "d3d12probe: -agility requires -agilityver\n");
      arg_err = 1;
   }
   if (agilityver_given && g_agility_path == NULL) {
      fprintf(stderr, "d3d12probe: -agilityver requires -agility\n");
      arg_err = 1;
   }
   /* 两个子命令都建拆设备，但建法与输出行不同，同时给出时无法确定用哪一个 */
   if (g_device && g_devloop) {
      fprintf(stderr, "d3d12probe: -devloop and -device cannot be used together\n");
      arg_err = 1;
   }
   /* -mem 与 -device、-devloop 都建自己的设备并跑自己的子测试，同时给出时无法确定用哪一个 */
   if (g_mem && (g_device || g_devloop)) {
      fprintf(stderr, "d3d12probe: -mem cannot be used with -device or -devloop\n");
      arg_err = 1;
   }
   /* -pso 同样自建设备。与上面三个子命令或 -queue 同时给出时无法确定跑哪一组 */
   if (g_pso && (g_device || g_devloop || g_mem || g_queue)) {
      fprintf(stderr, "d3d12probe: -pso cannot be used with -device, -devloop, -mem or -queue\n");
      arg_err = 1;
   }
   /* -queue 与 -device、-devloop、-mem 都建自己的设备并跑自己的子测试，同时给出时无法确定用哪一个 */
   if (g_queue && (g_device || g_devloop || g_mem)) {
      fprintf(stderr, "d3d12probe: -queue cannot be used with -device, -devloop or -mem\n");
      arg_err = 1;
   }
   /* -bind 自建设备并跑描述符堆子测试，与上面五个子命令、-cmd、-compute 或 -tex 同时给出时
    * 无法确定用哪一个 */
   if (g_bind && (g_device || g_devloop || g_mem || g_pso || g_queue || g_cmd || g_compute || g_tex)) {
      fprintf(stderr, "d3d12probe: -bind cannot be used with -device, -devloop, -mem, -pso, -queue, "
                      "-cmd, -compute or -tex\n");
      arg_err = 1;
   }
   /* -cmd 同样自建设备并跑自己的子测试。与上面任一子命令、-compute 或 -tex 同时给出时无法确定
    * 跑哪一组 */
   if (g_cmd && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_compute || g_tex)) {
      fprintf(stderr, "d3d12probe: -cmd cannot be used with -device, -devloop, -mem, -pso, -queue, "
                      "-bind, -compute or -tex\n");
      arg_err = 1;
   }
   /* -compute 同样自建设备并跑自己的子测试。与上面任一子命令或 -tex 同时给出时无法确定跑哪一组 */
   if (g_compute && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_tex)) {
      fprintf(stderr, "d3d12probe: -compute cannot be used with -device, -devloop, -mem, -pso, "
                      "-queue, -bind, -cmd or -tex\n");
      arg_err = 1;
   }
   /* -tex 自建设备并跑纹理子测试，与上面八个子命令同时给出时无法确定用哪一个 */
   if (g_tex && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute)) {
      fprintf(stderr, "d3d12probe: -tex cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd or -compute\n");
      arg_err = 1;
   }
   /* -gfx 自建设备并跑图形管线状态的子测试，与上面九个同时给出时无法确定用哪一个 */
   if (g_gfx && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_tex)) {
      fprintf(stderr, "d3d12probe: -gfx cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute or -tex\n");
      arg_err = 1;
   }
   /* -draw 自建设备并跑绘制子测试，与上面十个同时给出时无法确定用哪一个 */
   if (g_draw && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_tex ||
                  g_gfx)) {
      fprintf(stderr, "d3d12probe: -draw cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex or -gfx\n");
      arg_err = 1;
   }
   /* -qry 自建 11_0 设备并跑遮挡查询的子测试，与上面十一个同时给出时无法确定用哪一个 */
   if (g_qry && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_tex || g_gfx || g_draw)) {
      fprintf(stderr, "d3d12probe: -qry cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx or -draw\n");
      arg_err = 1;
   }
   /* -gts 自建 11_0 设备并跑几何、视口与裁剪的子测试，与上面十二个同时给出时无法确定用哪一个 */
   if (g_gts && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_tex || g_gfx || g_draw || g_qry)) {
      fprintf(stderr, "d3d12probe: -gts cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw or -qry\n");
      arg_err = 1;
   }
   /* -gsh 自建 11_0 设备并跑计算着色器读写纹理的子测试，与上面十三个同时给出时无法确定用哪一个 */
   if (g_gsh && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_tex || g_gfx || g_draw || g_qry || g_gts)) {
      fprintf(stderr, "d3d12probe: -gsh cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw, -qry or -gts\n");
      arg_err = 1;
   }
   /* -sm6 自建 1_0_CORE 设备并跑着色器模型的子测试，与上面十四个同时给出时无法确定用哪一个 */
   if (g_sm6 && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_tex || g_gfx || g_draw || g_qry || g_gts || g_gsh)) {
      fprintf(stderr, "d3d12probe: -sm6 cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw, -qry, -gts or -gsh\n");
      arg_err = 1;
   }
   /* -ebar 自建 11_0 设备并跑增强屏障的子测试，与其余任一子命令同时给出时无法确定用哪一个 */
   if (g_ebar && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                  g_tex || g_gfx || g_draw || g_qry || g_gts || g_gsh || g_sm6 || g_present || g_dflip || g_x12)) {
      fprintf(stderr, "d3d12probe: -ebar cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -gsh, -sm6, -present, -dflip or -x12\n");
      arg_err = 1;
   }
   /* -present 自建设备并开窗口跑交换链的子测试，与上面十六个同时给出时无法确定用哪一个 */
   if (g_present && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_tex ||
                     g_gfx || g_draw || g_qry || g_gts || g_gsh || g_ebar || g_sm6)) {
      fprintf(stderr, "d3d12probe: -present cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -gsh, -ebar or -sm6\n");
      arg_err = 1;
   }
   /* -seconds 与 -size 只给 -dflip 用，单独给出时不起作用，因此按参数错误处理 */
   if (seconds_given && !g_dflip) {
      fprintf(stderr, "d3d12probe: -seconds requires -dflip\n");
      arg_err = 1;
   }
   if (size_given && !g_dflip) {
      fprintf(stderr, "d3d12probe: -size requires -dflip\n");
      arg_err = 1;
   }
   /* -dflip 自建设备并开全屏窗口跑呈现，与上面十七个同时给出时无法确定用哪一个 */
   if (g_dflip && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_tex ||
                   g_gfx || g_draw || g_qry || g_gts || g_gsh || g_ebar || g_sm6 || g_present)) {
      fprintf(stderr, "d3d12probe: -dflip cannot be used with -device, -devloop, -mem, -pso, -queue, -bind, "
                      "-cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -gsh, -ebar, -sm6 or -present\n");
      arg_err = 1;
   }
   if (arg_err) {
      d12p_usage();
      return 2;
   }
   /* -only 只接在 -rtp、-rtas、-rq、-venc 四组其中之一上（运行器按名字跳过其余子测试），列出的名字必须是
    * 该组的子测试：名字写错或同时给了其他视频组时按参数错误处理，不让一次运行无声地什么都没测或误跳过别的组 */
   if (g_only != NULL) {
      const int vother = g_vcaps || g_vres || g_vdec || g_vhist || g_vdeclegacy || g_vdecjpeg || g_vproc || g_vlut ||
                         g_vaux || g_vpure;
      if ((g_rtp != 0) + (g_rtas != 0) + (g_rq != 0) + (g_venc != 0) != 1 || (g_venc && vother)) {
         fprintf(stderr, "d3d12probe: -only works with exactly one of -rtp, -rtas, -rq or -venc\n");
         arg_err = 1;
      } else if (g_rtp && !d12p_only_check("-rtp", d12p_rtp_name_at, D12P_RTP_SUBTESTS)) {
         arg_err = 1;
      } else if (g_rtas && !d12p_only_check("-rtas", d12p_rtas_name_at, D12P_RTAS_SUBTESTS)) {
         arg_err = 1;
      } else if (g_rq && !d12p_only_check("-rq", d12p_rq_name_at, D12P_RQ_NAMES)) {
         arg_err = 1;
      } else if (g_venc && !d12p_only_check("-venc", d12v_venc_name_at, d12v_venc_group.n)) {
         arg_err = 1;
      }
   }
   /* -fresh 只改 -rtp 的状态对象怎么取，单独给出时不起作用 */
   if (g_rtp_fresh && !g_rtp) {
      fprintf(stderr, "d3d12probe: -fresh requires -rtp\n");
      arg_err = 1;
   }
   /* -warp 的表里只有 WARP 一个适配器，再按 -adapter 选没有意义 */
   if (g_adapter_pick != D12P_PICK_ALL && g_warp) {
      fprintf(stderr, "d3d12probe: -adapter cannot be used with -warp\n");
      arg_err = 1;
   }
   /* -second 只改 -cache 做哪一半，单独给出时不起作用，因此按参数错误处理 */
   if (g_cache_second && !g_cache) {
      fprintf(stderr, "d3d12probe: -second requires -cache\n");
      arg_err = 1;
   }
   /* -cache 自建 11_0 设备并跑管线库的子测试，与上面任一子命令同时给出时无法确定用哪一个 */
   if (g_cache && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                   g_tex || g_gfx || g_draw || g_qry || g_input || g_gts || g_gsh || g_ebar || g_sm6 ||
                   g_present || g_dflip || g_bgp)) {
      fprintf(stderr, "d3d12probe: -cache cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* 视频组各自建设备与输出行，与上面任一组同时给出时无法确定跑哪一组；WARP 没有视频，
    * -core 只影响上面各组选的写法，与视频组同给时不起作用，因此都按参数错误处理 */
   const int vgpu = g_vcaps || g_vres || g_vdec || g_vhist || g_vdeclegacy || g_vdecjpeg || g_venc || g_vproc || g_vlut ||
                    g_vaux;
   if (g_fl && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_adv || g_dbt || g_sfb || g_sm6 || g_present || g_etw ||
                g_tools || g_dflip || g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure || g_core)) {
      fprintf(stderr, "d3d12probe: -fl cannot be used with any other subcommand or -core\n");
      arg_err = 1;
   }
   if ((vgpu || g_vpure) && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                             g_tex || g_gfx || g_draw || g_qry || g_gts || g_gsh || g_ebar || g_sm6 || g_present ||
                             g_dflip || g_cache || g_bgp || g_warp || g_core)) {
      fprintf(stderr, "d3d12probe: -vcaps, -vres, -vdec, -vhist, -vdeclegacy, -vdecjpeg, -venc, -vproc, -vlut, -vaux "
                      "and -vpure cannot be used with -device, "
                      "-devloop, -mem, -pso, -queue, -bind, -cmd, -compute, -tex, -gfx, -draw, -qry, -gts, -gsh, -ebar, "
                      "-sm6, -present, -dflip, -cache, -bgp, -warp or -core\n");
      arg_err = 1;
   }
   /* -via d3d12：一次运行经 D3D12 解一段码流、写一行 CONF，与其余任一组、-warp、-core、-expect-* 都不同用
    * （同给时结果行与退出码混在一起，运行脚本按一段一个进程取那一行）；-Luid 选别的显卡、-debuglayer 可同给。
    * -file、格式组、-md5、-md5all、-obu、-save 只与 -via 同用。原因写在一行里，点名冲突的开关。 */
   if (g_vvia != NULL) {
      const char *clash = caps_given      ? "-caps"
                          : g_device      ? "-device"
                          : g_devloop     ? "-devloop"
                          : g_mem         ? "-mem"
                          : g_pso         ? "-pso"
                          : g_queue       ? "-queue"
                          : g_bind        ? "-bind"
                          : g_cmd         ? "-cmd"
                          : g_compute     ? "-compute"
                          : g_hang        ? "-hang"
                          : g_tex         ? "-tex"
                          : g_gfx         ? "-gfx"
                          : g_draw        ? "-draw"
                          : g_qry         ? "-qry"
                          : g_indir       ? "-indir"
                          : g_pred        ? "-pred"
                          : g_istat       ? "-istat"
                          : g_input       ? "-input"
                          : g_gts         ? "-gts"
                          : g_gsh         ? "-gsh"
                          : g_ebar        ? "-ebar"
                          : g_tile        ? "-tile"
                          : g_rtas        ? "-rtas"
                          : g_rq          ? "-rq"
                          : g_rtp         ? "-rtp"
                          : g_x12         ? "-x12"
                          : g_mesh        ? "-mesh"
                          : g_adv         ? "-adv"
                          : g_dbt         ? "-dbt"
                          : g_sfb         ? "-sfb"
                          : g_sm6         ? "-sm6"
                          : g_fl          ? "-fl"
                          : g_rplayers    ? "-rplayers"
                          : g_present     ? "-present"
                          : g_etw         ? "-etw"
                          : g_tools       ? "-tools"
                          : g_dflip       ? "-dflip"
                          : g_cache       ? "-cache"
                          : g_bgp         ? "-bgp"
                          : g_share       ? "-share"
                          : g_sharefence  ? "-sharefence"
                          : g_on12        ? "-on12"
                          : g_handletypes ? "-handletypes"
                          : g_vcaps       ? "-vcaps"
                          : g_vres        ? "-vres"
                          : g_vdec        ? "-vdec"
                          : g_vhist       ? "-vhist"
                          : g_vdeclegacy  ? "-vdeclegacy"
                          : g_vdecjpeg    ? "-vdecjpeg"
                          : g_venc        ? "-venc"
                          : g_vproc       ? "-vproc"
                          : g_vlut        ? "-vlut"
                          : g_vaux        ? "-vaux"
                          : g_vpure       ? "-vpure"
                          : g_warp        ? "-warp"
                          : g_core        ? "-core"
                          : expect_given  ? "-expect-*"
                                          : NULL;

      if (strcmp(g_vvia, "d3d12") != 0) {
         fprintf(stderr, "d3d12probe: -via has '%s', this program decodes through d3d12 only\n", g_vvia);
         arg_err = 1;
      } else if (g_vfile == NULL || g_vfile_groups != 1) {
         fprintf(stderr, "d3d12probe: -via d3d12 needs -file <stream> and exactly one of -h264, -hevc, -vp9 or -av1 "
                         "(%u given)\n",
                 g_vfile_groups);
         arg_err = 1;
      } else if (clash != NULL) {
         fprintf(stderr, "d3d12probe: -via d3d12 cannot be combined with %s (one run decodes one stream through d3d12 "
                         "and writes one CONF line)\n",
                 clash);
         arg_err = 1;
      } else if (g_vobu != 0u && g_vfile_codec != VCF_CODEC_AV1) {
         fprintf(stderr, "d3d12probe: -obu is only valid together with -av1 -file -via d3d12\n");
         arg_err = 1;
      } else if (!d12v_vconf_obu_container_ok(g_vfile, g_vobu)) {
         arg_err = 1;
      }
   } else if (vconf_first != NULL) {
      fprintf(stderr, "d3d12probe: %s requires -via d3d12 (with -file and one of -h264, -hevc, -vp9 or -av1)\n",
              vconf_first);
      arg_err = 1;
   }
   /* -fl 与 -etw 可用 -Luid 选适配器；-expect-* 仍仅供访问 GPU 的视频组使用；-via d3d12 也可用 -Luid 选显卡
    * （与 -expect-* 的冲突已在上面判过）。 */
   if (g_vvia == NULL && (g_vluid_given || expect_given) && !vgpu && !((g_fl || g_etw) && !expect_given)) {
      fprintf(stderr, "d3d12probe: -Luid requires -fl, -etw, -vcaps, -vres, -vdec, -vhist, -vdeclegacy, "
                      "-vdecjpeg, -venc, -vproc, -vlut, -vaux or -via d3d12; -expect-* require one of the video "
                      "groups\n");
      arg_err = 1;
   }
   /* -debuglayer 对 -sm6、访问 GPU 的视频组、-omm 与 -via d3d12 起作用（这几处排空消息），
    * 与其余组同给时按参数错误处理 */
   if (g_debuglayer && !vgpu && !g_sm6 && !g_omm && g_vvia == NULL) {
      fprintf(stderr, "d3d12probe: -debuglayer requires -sm6, -omm, -vcaps, -vres, -vdec, -vhist, "
                      "-vdeclegacy, -vdecjpeg, -venc, -vproc, -vlut, -vaux or -via d3d12\n");
      arg_err = 1;
   }
   /* -hang 自建设备并派发死循环，与其余任一组同时给出时无法确定跑哪一组 */
   if (g_hang && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                  g_tex || g_gfx || g_draw || g_qry || g_input || g_gts || g_gsh || g_ebar || g_sm6 ||
                  g_present || g_dflip || g_cache || g_bgp || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -hang cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -dry 只改 -hang 派发的循环次数，单独给出时不起作用，因此按参数错误处理 */
   if (g_hang_dry && !g_hang) {
      fprintf(stderr, "d3d12probe: -dry requires -hang\n");
      arg_err = 1;
   }
   /* -remove 在有界循环跑完之后才移除设备；不带 -dry 时设备已由复位移除，因此要求 -hang -dry */
   if (g_hang_remove && !(g_hang && g_hang_dry)) {
      fprintf(stderr, "d3d12probe: -remove requires -hang -dry\n");
      arg_err = 1;
   }
   /* -share 自建 11_0 设备并起子进程跑共享的子测试，与上面任一子命令同时给出时无法确定
    * 跑哪一组 */
   if (g_share && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                   g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_input || g_gts ||
                   g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_sharefence || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -share cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -sharefence 同样自建 11_0 设备并起子进程，与任一子命令（含 -share）同给时无法确定
    * 跑哪一组 */
   if (g_sharefence && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                        g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_input || g_gts ||
                        g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_share || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -sharefence cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -t 只改 -tile、-rtas、-rq、-rtp 整组与 -share/-sharefence 子进程的收割限时，都不给时
    * 不起作用，按参数错误处理 */
   if (t_given && !g_share && !g_sharefence && !g_tile && !g_rtas && !g_rq && !g_rtp) {
      fprintf(stderr, "d3d12probe: -t requires -tile, -rtas, -rq, -rtp, -share or -sharefence\n");
      arg_err = 1;
   }
   /* -force 只改 -rtas、-rq 在层级低于 1.1 时跑不跑其余子测试，单独给出时不起作用，按参数错
    * 误处理 */
   if (g_rtas_force && !g_rtas && !g_rq) {
      fprintf(stderr, "d3d12probe: -force requires -rtas or -rq\n");
      arg_err = 1;
   }
   /* -rtas、-rq 与 -rtp 各自建 11_0 设备并跑加速结构、光线查询或状态对象的子测试，与其余
    * 任一组同时给出时无法确定跑哪一组；三者之间也只能给一个 */
   if ((g_rtas || g_rq || g_rtp) &&
       (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_hang || g_tex ||
        g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input || g_gts || g_gsh || g_ebar || g_tile ||
        g_x12 || g_adv || g_dbt || g_sfb || g_sm6 || g_present || g_etw || g_tools || g_dflip || g_cache || g_bgp ||
        g_share || g_sharefence || g_on12 || g_fl || g_rplayers || g_vpure || vgpu ||
        ((g_rtas ? 1 : 0) + (g_rq ? 1 : 0) + (g_rtp ? 1 : 0)) > 1)) {
      fprintf(stderr, "d3d12probe: -rtas, -rq and -rtp cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -d3d11 只在 -share 组里追加六项互开的子测试，单独给出时不起作用，按参数错误处理 */
   if (g_share_d3d11 && !g_share) {
      fprintf(stderr, "d3d12probe: -d3d11 requires -share\n");
      arg_err = 1;
   }
   /* -tier2 只在 -tile 组里追加层级 2 的六项子测试，单独给出时不起作用，按参数错误处理 */
   if (g_tier2 && !g_tile) {
      fprintf(stderr, "d3d12probe: -tier2 requires -tile\n");
      arg_err = 1;
   }
   /* -indir 与 -pred 各自自建设备并跑自己的子测试，两者不能同用，也不能与其余任一组同用 */
   if ((g_indir || g_pred) && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd ||
                               g_compute || g_hang || g_tex || g_gfx || g_draw || g_qry || g_input ||
                               g_gts || g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache ||
                               g_bgp || g_share || g_sharefence || g_istat || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -indir and -pred cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   if (g_indir && g_pred) {
      fprintf(stderr, "d3d12probe: -indir and -pred cannot be used together\n");
      arg_err = 1;
   }
   /* -istat 同样自建 11_0 设备并跑自己的子测试，与其余任一组（含 -indir 与 -pred）同给时
    * 无法确定跑哪一组 */
   if (g_istat && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                   g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_input || g_gts ||
                   g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_share ||
                   g_sharefence || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -istat cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -input 自建 11_0 设备并跑输入装配的子测试，与其余任一组同给时无法确定跑哪一组 */
   if (g_input && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                   g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_gts || g_gsh ||
                   g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_share || g_sharefence ||
                   vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -input cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -x12 自建 11_0 设备并跑渲染通道、动态状态与视图实例化的子测试，与其余任一组同给时
    * 无法确定跑哪一组 */
   if (g_x12 && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_input || g_gts ||
                 g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_share || g_sharefence ||
                 g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -x12 cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -on12 自建 11_0 设备、直接队列与 D3D11On12 设备，与其余任一组同给时无法确定跑哪一组 */
   if (g_on12 && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                  g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                  g_gts || g_gsh || g_ebar || g_sm6 || g_present || g_dflip || g_cache || g_bgp || g_share ||
                  g_sharefence || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -on12 cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -bgp 自建设备并跑后台处理的子测试，与其余任一组同给时无法确定跑哪一组 */
   if (g_bgp && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_x12 || g_sm6 || g_present || g_dflip || g_cache ||
                 g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -bgp cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -tile 自建 11_0 设备并跑平铺资源的子测试，与其余任一组同给时无法确定跑哪一组 */
   if (g_tile && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                  g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                  g_gts || g_gsh || g_ebar || g_x12 || g_sm6 || g_present || g_handletypes || g_dflip ||
                  g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -tile cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -hold 只改 -etw 的保持时长，单独给出时不起作用，按参数错误处理 */
   if (hold_given && !g_etw) {
      fprintf(stderr, "d3d12probe: -hold requires -etw\n");
      arg_err = 1;
   }
   /* -etw 自建 11_0 设备并跑采集对象的子测试，与其余任一组同给时无法确定跑哪一组；
    * -handletypes 不在此列：它不建设备，与任何子命令同给时只做本项 */
   if (g_etw && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_sm6 || g_present || g_dflip || g_cache ||
                 g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -etw cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -tools 自建 11_0 设备并跑工具接口的子测试，与其余任一组同给时无法确定跑哪一组；
    * -handletypes 不在此列：它不建设备，与任何子命令同给时只做本项 */
   if (g_tools && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                   g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                   g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_sm6 || g_present || g_dflip || g_cache ||
                   g_bgp || g_share || g_sharefence || g_on12 || g_etw || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -tools cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -adv 自建 11_0 设备并跑高级能力与受保护会话子测试，与其余任一组互斥 */
   if (g_adv && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_sm6 || g_fl || g_present || g_etw || g_tools || g_handletypes ||
                 g_dflip || g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -adv cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -dbt 自建 11_0 设备并跑深度范围测试子测试，与其余任一组互斥 */
   if (g_dbt && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_adv || g_sm6 || g_fl || g_present || g_etw || g_tools || g_handletypes ||
                 g_dflip || g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -dbt cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -sfb 自建 11_0 设备并跑采样器反馈子测试，与其余任一组互斥 */
   if (g_sfb && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_adv || g_dbt || g_sm6 || g_fl || g_present || g_etw || g_tools ||
                 g_handletypes || g_dflip || g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu ||
                 g_vpure)) {
      fprintf(stderr, "d3d12probe: -sfb cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   /* -rplayers 每项自建一台 11_0 设备，与其余任一组互斥 */
   if (g_rplayers && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                      g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                      g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_adv || g_dbt || g_sfb || g_sm6 || g_fl ||
                      g_present || g_etw || g_tools || g_handletypes || g_dflip || g_cache || g_bgp || g_share ||
                      g_sharefence || g_on12 || vgpu || g_vpure || g_core)) {
      fprintf(stderr, "d3d12probe: -rplayers cannot be used with any other subcommand or -core\n");
      arg_err = 1;
   }
   /* -mesh 自建 11_0 设备并跑网格与放大着色器的子测试，与其余任一组同给时无法确定跑哪一组 */
   if (g_mesh && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                  g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                  g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_adv || g_dbt || g_sfb || g_sm6 || g_fl ||
                  g_rplayers || g_rtas || g_rq || g_present || g_etw || g_tools || g_handletypes || g_dflip ||
                  g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu || g_vpure)) {
      fprintf(stderr, "d3d12probe: -mesh cannot be used with any other subcommand\n");
      arg_err = 1;
   }
   if (arg_err) {
      d12p_usage();
      return 2;
   }
   /* -handletypes：只统计本进程的句柄类型，不建设备、不开窗口，也不跑其余步骤 */
   if (g_handletypes) {
      d12p_handletypes_run();
      printf("RESULT pass=1 fail=0 exit=0 skip=0\n");
      return 0;
   }
   /* -sharechild（内部参数）：-share 父进程起的子进程角色，只做打开、读回与比对，输出
    * 一行关键行后按结果退出，不跑枚举与其它组 */
   if (d12p_share_child_name != NULL)
      return d12p_share_child_run();
   /* -sharefencechild（内部参数）：-sharefence 父进程起的子进程角色，打开栅栏与缓冲、
    * 等 1、写缓冲、信号 2，输出一行关键行后按结果退出 */
   if (d12p_sf_child_name != NULL)
      return d12p_sf_child_run();
   /* -toolschild（内部参数）：-tools 的 tools_asds_set 起的子进程角色，交回应用特定驱动
    * 状态后建设备、读状态，输出一行关键行后退出 */
   if (d12p_tools_child_mode != NULL)
      return d12p_tools_child_run();
   SetConsoleOutputCP(65001);
   d12p_time_init();

   /* ntdll 的装载通知（缺导出时 loaded=/unloaded= 恒为 "-"） */
   {
      HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
      if (ntdll != NULL) {
         g_ldr_register =
             (PfnLdrRegisterDllNotification)(void *)GetProcAddress(ntdll, "LdrRegisterDllNotification");
         g_ldr_unregister =
             (PfnLdrUnregisterDllNotification)(void *)GetProcAddress(ntdll, "LdrUnregisterDllNotification");
      }
   }

   d12p_proc_line();

   /* 步骤 2/3：DXGI 与 DXCore 枚举。DXCore 与 KMT 两步只属于 -caps，
    * -device、-devloop、-mem、-pso、-queue、-bind、-cmd 与 -tex 只需要 DXGI 的目标适配器与建设备的调用。 */
   const int dxgi_ok = d12p_enum_dxgi();
   D12P_DXC_FACTORY *dcf = NULL;
   int dxcore_ok = 0;
   D12P_DXC_LIST *dxc_lists[4] = { 0 };
   HRESULT dxc_hrs[4] = { 0, 0, 0, 0 };
   if (!g_device && !g_devloop && !g_mem && !g_pso && !g_queue && !g_bind && !g_cmd && !g_compute && !g_hang && !g_tex &&
       !g_gfx && !g_draw && !g_qry && !g_indir && !g_pred && !g_istat && !g_input && !g_gts && !g_gsh && !g_ebar && !g_tile &&
       !g_x12 && !g_mesh && !g_adv && !g_dbt && !g_sfb && !g_sm6 && !g_fl && !g_rplayers && !g_present && !g_etw && !g_tools && !g_dflip && !g_cache && !g_bgp && !g_share && !g_sharefence && !g_on12 && !vgpu && !g_vpure && g_vvia == NULL) {
      d12p_test("enum_dxgi", dxgi_ok, dxgi_ok ? "" : "dxgi factory or adapter enum failed");

      if (SUCCEEDED(DXCoreCreateAdapterFactory(&D12P_IID_IDXCoreAdapterFactory, (void **)&dcf)) && dcf != NULL)
         dxcore_ok = d12p_enum_dxcore(dcf, dxc_lists, dxc_hrs);
      d12p_test("enum_dxcore", dxcore_ok, dxcore_ok ? "" : "dxcore factory or attribute list failed");

      /* 步骤 4：四个接口的用户态驱动文件名 */
      int kmt_ok = (g_nad >= 1);
      for (unsigned i = 0; i < g_nad; i++)
         kmt_ok = d12p_kmt_line(i + 1u, &g_ad[i].luid) && kmt_ok;
      d12p_test("kmt_umdname", kmt_ok, kmt_ok ? "" : "KMTOpenAdapterFromLuid failed for an adapter");
   }

   /* 步骤 5/6：D3D12CreateDevice（建设备失败是被测结果，不计失败）。
    * 入口是 d12p_create_device：它调用静态导入（链接 d3d12.lib）的 D3D12CreateDevice，不经
    * GetProcAddress，也保证 d3d12.dll 留在本程序的导入表里；第一次建出设备后打印运行时装载行。 */
   PfnD3D12CreateDevice create12 = &d12p_create_device;
   int probe_err = 0; /* -caps：DXCore 适配器取不到时计入 create 的失败 */
#ifdef D12P_AGILITY
   /* d3d12probe-agility.exe 的 -omm 一遍：系统的 d3d12.dll 按导出的 D3D12SDKPath 转发时会
    * 比较 SDK 版本，系统 core（10.0.26100.9818）的版本更高，620 的运行时不选中，OMM 的
    * 层级会报成系统 core 的读数。这里改用 CreateDeviceFactory 直接取 exe 旁 D3D12\ 下的
    * 620 运行时（与 -agility 同一个入口），不依赖 app-local 环境变量。给了 -agility 时按
    * 用户给的目录。 */
   if (g_omm && g_agility_path == NULL) {
      g_agility_path = ".\\D3D12\\";
      g_agility_ver = D12P_AGILITY;
   }
#endif
   if (g_vvia != NULL) {
      /* -via d3d12：一段码流经 D3D12 视频解码、写一行 CONF（d3d12probe_vconf.h）；与其余各组互斥，单独运行 */
      if (g_debuglayer)
         d12p_debug_layer_enable(); /* 调试层要在建设备之前打开 */
      d12v_vconf_run(create12);
   } else if (vgpu || g_vpure) {
      if (g_debuglayer)
         d12p_debug_layer_enable(); /* 调试层要在建设备之前打开 */
      /* 视频组按 -vcaps、-vres、-vdec、-vhist、-vdeclegacy、-vdecjpeg、-venc、-vproc、-vlut、-vaux、-vpure
       * 的次序运行 */
      if (g_vcaps)
         d12v_run_group(create12, &d12v_vcaps_group);
      if (g_vres)
         d12v_run_group(create12, &d12v_vres_group);
      if (g_vdec)
         d12v_run_group(create12, &d12v_vdec_group);
      if (g_vhist)
         d12v_run_group(create12, &d12v_vhist_group);
      if (g_vdeclegacy)
         d12v_run_group(create12, &d12v_vleg_group);
      if (g_vdecjpeg)
         d12v_run_group(create12, &d12v_vjpg_group);
      if (g_venc)
         d12v_run_group(create12, &d12v_venc_group);
      if (g_vproc)
         d12v_run_group(create12, &d12v_vproc_group);
      if (g_vlut)
         d12v_run_group(create12, &d12v_vlut_group);
      if (g_vaux)
         d12v_run_group(create12, &d12v_vaux_group);
      if (g_vpure)
         d12v_pure_run();
   } else if (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute || g_hang || g_tex ||
       g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input || g_gts || g_gsh || g_ebar || g_tile || g_x12 ||
       g_mesh || g_adv || g_dbt || g_sfb || g_sm6 || g_rtas || g_rq || g_rtp || g_omm ||
       g_fl || g_rplayers || g_present || g_etw || g_tools || g_dflip || g_cache || g_bgp || g_share ||
       g_sharefence || g_on12) {
      const char *mode = g_fl         ? "-fl"
                         : g_rplayers ? "-rplayers"
                         : g_on12    ? "-on12"
                         : g_sharefence ? "-sharefence"
                         : g_share    ? "-share"
                         : g_bgp      ? "-bgp"
                         : g_cache    ? "-cache"
                         : g_dflip    ? "-dflip"
                         : g_present ? "-present"
                         : g_etw     ? "-etw"
                          : g_tools   ? "-tools"
                         : g_adv     ? "-adv"
                         : g_dbt     ? "-dbt"
                          : g_sfb     ? "-sfb"
                         : g_x12     ? "-x12"
                         : g_mesh    ? "-mesh"
                         : g_rtp    ? "-rtp"
                         : g_omm    ? "-omm"
                         : g_rq      ? "-rq"
                         : g_rtas    ? "-rtas"
                         : g_tile    ? "-tile"
                         : g_ebar    ? "-ebar"
                         : g_hang    ? "-hang"
                         : g_sm6     ? "-sm6"
                         : g_gsh     ? "-gsh"
                         : g_gts     ? "-gts"
                         : g_input   ? "-input"
                         : g_pred    ? "-pred"
                         : g_istat   ? "-istat"
                         : g_indir   ? "-indir"
                         : g_qry     ? "-qry"
                         : g_draw    ? "-draw"
                         : g_gfx     ? "-gfx"
                         : g_compute ? "-compute"
                         : g_bind    ? "-bind"
                         : g_cmd     ? "-cmd"
                         : g_pso     ? "-pso"
                         : g_queue   ? "-queue"
                         : g_mem     ? "-mem"
                         : g_tex     ? "-tex"
                         : g_devloop ? "-devloop"
                                     : "-device";
      if (create12 == NULL) {
         fprintf(stderr, "d3d12probe: D3D12CreateDevice is not available, %s skipped\n", mode);
         g_fail++;
      } else if (g_nad == 0) {
         fprintf(stderr, "d3d12probe: %s found no target adapter (warp=%d)\n", mode, g_warp);
         g_fail++;
      } else if (g_fl) {
         d12p_fl_run(create12);
      } else if (g_rplayers) {
         d12p_rpl_run(create12);
      } else if (g_bgp) {
         d12p_bgp_run(create12);
      } else if (g_cache) {
         d12p_gfx_run_group(create12, &d12p_cache_group);
      } else if (g_sharefence) {
         d12p_sharefence_run(create12);
      } else if (g_share) {
         d12p_share_run(create12);
      } else if (g_on12) {
         d12p_on12_run(create12);
      } else if (g_ebar) {
         d12p_ebar_run_group(create12, &d12p_ebar_group);
      } else if (g_tile) {
         d12p_tile_run_group(create12, &d12p_tile_group);
      } else if (g_rtas) {
         d12p_rtas_run_group(create12, &d12p_rtas_group);
      } else if (g_rq) {
         d12p_rq_run_group(create12);
      } else if (g_rtp) {
         d12p_rtp_run_group(create12);
      } else if (g_omm) {
         if (g_debuglayer)
            d12p_debug_layer_enable(); /* 调试层要在建设备之前打开 */
         d12p_omm_run_group(create12, &d12p_omm_group);
      } else if (g_adv) {
         /* 每项都必须给出判定；即使以后新增提前返回路径，也不能无声漏测 */
         d12p_gfx_run_group_checked(create12, &d12p_adv_group);
      } else if (g_dbt) {
         /* 每项都必须给出判定，提前返回的路径不能无声漏测 */
         d12p_gfx_run_group_checked(create12, &d12p_dbt_group);
      } else if (g_sfb) {
         /* 每项都必须给出判定，提前返回的路径不能无声漏测 */
         d12p_gfx_run_group_checked(create12, &d12p_sfb_group);
      } else if (g_x12) {
         /* 本组要求每项都有结果：建对象失败也判，子测试没有给出判定行时由运行器记失败 */
         d12p_gfx_run_group_checked(create12, &d12p_x12_group);
      } else if (g_mesh) {
         /* 每项都必须给出判定：建对象失败也判，子测试没有给出判定行时由运行器记失败 */
         d12p_gfx_run_group_checked(create12, &d12p_mesh_group);
      } else if (g_hang) {
         d12p_hang_run(create12);
      } else if (g_compute) {
         d12p_run_group(create12, &d12p_compute_group);
      } else if (g_gfx) {
         d12p_gfx_run_group(create12, &d12p_gfx_group);
      } else if (g_draw) {
         d12p_gfx_run_group(create12, &d12p_draw_group);
      } else if (g_qry) {
         d12p_gfx_run_group(create12, &d12p_qry_group);
      } else if (g_indir) {
         d12p_gfx_run_group(create12, &d12p_indir_group);
      } else if (g_pred) {
         d12p_gfx_run_group(create12, &d12p_pred_group);
      } else if (g_istat) {
         d12p_gfx_run_group(create12, &d12p_istat_group);
      } else if (g_input) {
         d12p_gfx_run_group(create12, &d12p_input_group);
      } else if (g_gts) {
         d12p_gfx_run_group(create12, &d12p_gts_group);
      } else if (g_gsh) {
         d12p_gsh_debug_layer(); /* 调试层要在建设备之前打开 */
         d12p_gfx_run_group(create12, &d12p_gsh_group);
      } else if (g_sm6) {
         if (g_debuglayer)
            d12p_debug_layer_enable(); /* 调试层要在建设备之前打开 */
         d12p_run_group(create12, &d12p_sm6_group);
      } else if (g_present) {
         d12p_present_run(create12);
      } else if (g_etw) {
         d12p_etw_run(create12);
      } else if (g_tools) {
         d12p_tools_run(create12);
      } else if (g_dflip) {
         d12p_dflip_run(create12);
      } else if (g_bind) {
         d12p_run_group(create12, &d12p_bind_group);
      } else if (g_tex) {
         d12p_run_group(create12, &d12p_tex_group);
      } else if (g_pso) {
         d12p_run_group(create12, &d12p_pso_group);
      } else if (g_queue) {
         d12p_run_group(create12, &d12p_queue_group);
      } else if (g_cmd) {
         d12p_run_group(create12, &d12p_cmd_group);
      } else if (g_mem) {
         d12p_run_group(create12, &d12p_mem_group);
      } else if (g_devloop) {
         d12p_devloop_mode(create12);
      } else {
         d12p_device_mode(create12);
      }
   } else if (create12 == NULL) {
      probe_err = 1;
   } else {
      static const struct { const char *name; unsigned fl; } fls[4] = {
         { "1_0_core",    D3D_FEATURE_LEVEL_1_0_CORE },
         { "1_0_generic", D3D_FEATURE_LEVEL_1_0_GENERIC },
         { "11_0",        D3D_FEATURE_LEVEL_11_0 },
         { "12_0",        D3D_FEATURE_LEVEL_12_0 },
      };
      /* DXGI 侧：每个适配器四个功能等级各一次 */
      for (unsigned i = 0; i < g_nad; i++) {
         for (int f = 0; f < 4; f++) {
            D12P_DLLNOTES notes;
            ID3D12Device *dev = NULL;
            char lb[1024], ub[1024];
            const HRESULT hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, fls[f].fl, &notes, &dev, NULL);
            printf("D12P-CREATE a%u via=dxgi fl=%s hr=0x%08lx loaded=%s unloaded=%s\n",
                   i + 1u, fls[f].name, (unsigned long)hr,
                   d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
                   d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)));
            if (dev != NULL) {
               d12p_device_line(i + 1u, fls[f].name, dev);
               dev->lpVtbl->Release(dev);
            }
         }
      }
      /* DXCore 侧：每个适配器按 1_0_CORE 调用一次；跨四个属性按 LUID 去重，
       * -warp 只落在 LUID 与 WARP 适配器相同的适配器上。 */
      LUID done[D12P_MAX_AD + 8];
      unsigned ndone = 0;
      unsigned dyn_next = g_nad + 1u; /* 没有 DXGI 对应的适配器，序号排在 DXGI 之后 */
      for (int k = 0; k < 4; k++) {
         if (dxc_lists[k] == NULL)
            continue;
         const unsigned cnt = dxc_lists[k]->lpVtbl->GetAdapterCount(dxc_lists[k]);
         for (unsigned j = 0; j < cnt; j++) {
            D12P_DXC_ADAPTER *ca = NULL;
            if (dxc_lists[k]->lpVtbl->GetAdapter(dxc_lists[k], j, &D12P_IID_IDXCoreAdapter,
                                                 (void **)&ca) != S_OK || ca == NULL) {
               probe_err = 1;
               continue;
            }
            LUID l;
            memset(&l, 0, sizeof(l));
            const int have_luid =
                SUCCEEDED(ca->lpVtbl->GetProperty(ca, D12P_DXC_PROP_INSTANCELUID, sizeof(l), &l));
            if (g_warp && (g_nad == 0 || !have_luid ||
                           l.HighPart != g_ad[0].luid.HighPart || l.LowPart != g_ad[0].luid.LowPart)) {
               ca->lpVtbl->Release(ca);
               continue;
            }
            int seen = 0;
            for (unsigned d = 0; d < ndone && !seen; d++)
               seen = (have_luid && done[d].HighPart == l.HighPart && done[d].LowPart == l.LowPart);
            if (seen) {
               ca->lpVtbl->Release(ca);
               continue;
            }
            unsigned idx = dyn_next;
            if (have_luid)
               for (unsigned i = 0; i < g_nad; i++)
                  if (l.HighPart == g_ad[i].luid.HighPart && l.LowPart == g_ad[i].luid.LowPart) {
                     idx = i + 1u;
                     break;
                  }
            if (idx == dyn_next)
               dyn_next++;
            D12P_DLLNOTES notes;
            ID3D12Device *dev = NULL;
            char lb[1024], ub[1024];
            const HRESULT hr =
                d12p_create12(create12, (IUnknown *)(void *)ca, D3D_FEATURE_LEVEL_1_0_CORE, &notes, &dev, NULL);
            printf("D12P-CREATE a%u via=dxcore fl=1_0_core hr=0x%08lx loaded=%s unloaded=%s\n",
                   idx, (unsigned long)hr,
                   d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
                   d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)));
            if (dev != NULL) {
               d12p_device_line(idx, "1_0_core", dev);
               dev->lpVtbl->Release(dev);
            }
            if (have_luid && ndone < D12P_MAX_AD + 8)
               done[ndone++] = l;
            ca->lpVtbl->Release(ca);
         }
      }
      d12p_test("create", !probe_err,
                probe_err ? "d3d12.dll export missing or a DXCore adapter fetch failed" : "");
   }

   /* 步骤 7：进程里与 D3D 有关的模块 */
   {
      HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
      int found = 0;
      printf("D12P-MODS ");
      if (snap != INVALID_HANDLE_VALUE) {
         MODULEENTRY32W me;
         memset(&me, 0, sizeof(me));
         me.dwSize = (DWORD)sizeof(me);
         BOOL more = Module32FirstW(snap, &me);
         while (more) {
            char nm[MAX_PATH];
            d12p_w2u(me.szModule, nm, sizeof(nm));
            d12p_lower(nm);
            const int hit = strncmp(nm, "rk3588gpu_umd", 13) == 0 ||
                            strcmp(nm, "d3d12core.dll") == 0 || strcmp(nm, "d3d10warp.dll") == 0;
            if (hit) {
               char fp[MAX_PATH * 2];
               d12p_w2u(me.szExePath, fp, sizeof(fp));
               printf("%s%s=%s", found ? "; " : "", nm, fp);
               found = 1;
            }
            more = Module32NextW(snap, &me);
         }
         CloseHandle(snap);
      }
      if (!found)
         printf("-");
      printf("\n");
   }
   probe_umd_report("d3d12");

   /* 收尾：判据汇总与资源释放 */
   printf("RESULT pass=%d fail=%d exit=%d skip=%d\n", g_pass, g_fail, g_fail ? 1 : 0, g_skip);
   for (int k = 0; k < 4; k++)
      if (dxc_lists[k] != NULL)
         dxc_lists[k]->lpVtbl->Release(dxc_lists[k]);
   if (dcf != NULL)
      dcf->lpVtbl->Release(dcf);
   for (unsigned i = 0; i < g_nad; i++)
      if (g_ad[i].dxgi != NULL)
         g_ad[i].dxgi->lpVtbl->Release(g_ad[i].dxgi);
   return g_fail ? 1 : 0;
}
