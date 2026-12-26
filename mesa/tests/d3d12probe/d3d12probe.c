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
 *   -gva           应用堆的 GPU 地址（模块文档 docs\d3d12\memory\gpu-va\）：在每个目标
 *                  适配器上建一次 1_0_CORE 设备，跑 gva_high（512 MiB 的默认堆建到 5.5 GiB，
 *                  地址落在首窗之上，地址最高的一块上做拷贝与根 SRV/UAV 的计算读回）与
 *                  gva_frag（小堆建满拆一半，再要一块 126.19 MiB 的上传堆，三轮）；可用
 *                  物理内存低于 2 GiB 时停止建堆、本项 SKIP；32 位进程 SKIP；只用计算与拷贝
 *                  队列，不开窗口、不出画面（子测试与输出行见 d3d12probe_gva.h）；与其余任一
 *                  子命令互斥；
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
 *   -rtpriv        （与 -share 同用，单独给出按参数错误处理）取运行时私有数据的样本：
 *                  第一次建出设备之后打一行 D12P-RTPRIV-RUNTIME（本进程装载的
 *                  D3D12Core.dll 的架构、Agility SDK 版本、路径与版本），父进程每取到一个
 *                  NT 句柄另经 D3DKMT 读回运行时私有数据与资源级私有数据、按双字打一行
 *                  D12P-RTPRIV；十二项之后追加只取样、不起子进程的 share_rtpriv_tex64
 *                  （64×64 R8G8B8A8_UNORM、不带资源标志的提交纹理）。读回失败只写返回码，
 *                  不影响判定；不给 -rtpriv 时 -share 的输出不变（见 d3d12probe_share.h）；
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
 *
 * 源文件：本文件留文件头、包含、Agility 导出、main 解析命令行写入的选项与组开关、片段包含区与 main；
 * 共用的小工具在 d3d12probe_core.c，-caps 与 -device 的步骤在 d3d12probe_device.c，-h 的用法文字在
 * d3d12probe_usage.c，跨源文件的类型、常量、extern 与原型在 d3d12probe_priv.h。build-tests.ps1 按
 * d3d12probe_*.c 把这几份收进 ExtraSources（d3d12probe-agility 同样），片段头仍由本文件在原位置包含。
 */
#include <windows.h>
#include "probe_umd_id.h"
#include <initguid.h> /* 在 SDK 头之前：IID_IDXGIFactory1/4、IID_IDXGIAdapter1、IID_ID3D12Device 的 DEFINE_GUID 在本文件给出定义 */
#include "d3d12probe_priv.h" /* 其余 SDK 头、printf 换名与跨源文件的声明；在 initguid.h 之后，GUID 在本文件给出定义 */

#define D12P_STDOUT_BUF 65536

const char *g_agility_path; /* -agility：运行时所在的目录；空表示用系统运行时 */
unsigned g_agility_ver;     /* -agilityver：该运行时的 Agility SDK 版本 */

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
#endif

int g_warp;
int g_device;   /* -device：只测硬件适配器（-warp 时测 WARP） */
int g_devloop;  /* -devloop：只做建拆循环，不查能力 */
int g_mem;      /* -mem：内存与缓冲的八个子测试（-warp 时测 WARP） */
int g_pso;      /* -pso：计算管线状态的九个子测试（-warp 时测 WARP） */
int g_queue;    /* -queue：队列与栅栏的七个子测试（-warp 时测 WARP） */
int g_bind;     /* -bind：描述符堆的六个子测试（-warp 时测 WARP） */
int g_cmd;      /* -cmd：命令列表与缓冲拷贝的八个子测试（-warp 时测 WARP） */
int g_compute;  /* -compute：计算命令的八个子测试（-warp 时测 WARP） */
int g_hang;     /* -hang：设备移除与恢复的十四步（-warp 时测 WARP；-dry 时只做有界的一轮） */
static int g_hang_dry; /* -hang 的 -dry：派发有界的循环，并按同一条线性同余式核对回读值 */
static int g_hang_remove; /* -hang -dry 的 -remove：读回之后经 RemoveDevice 移除设备，核对面包屑节点 */
/* -hang 超时的缺省值与允许范围：参数解析与 g_hang_ms 的初值都用这里的一份，
 * usage 文本里写同样的数字（1000～60000，缺省 10000） */
#define D12P_HANG_TIMEOUT_DEFAULT 10000u
#define D12P_HANG_TIMEOUT_MIN 1000u
#define D12P_HANG_TIMEOUT_MAX 60000u
static unsigned g_hang_ms = D12P_HANG_TIMEOUT_DEFAULT; /* -hang 的限时（毫秒） */
int g_tex;      /* -tex：纹理与格式的十五个子测试（-warp 时测 WARP） */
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
int g_sm6;      /* -sm6：着色器模型 6.1～6.9 的三十九个子测试（-warp 时测 WARP） */
static int g_fl;       /* -fl：功能等级、逐项能力与图形管线状态，不绘制 */
static int g_rplayers; /* -rplayers：显式无附件渲染通道的层数复现项，只记录（每项一台新的 11_0 设备；-warp 时测 WARP） */
int g_vcaps;    /* -vcaps：D3D12 视频能力的八个子测试（硬件适配器；见 d3d12probe_vcaps.h） */
int g_vres;     /* -vres：平面格式资源的五项（硬件适配器；见 d3d12probe_vres.h） */
int g_vdec;     /* -vdec：D3D12 视频解码的八个子测试（硬件适配器；见 d3d12probe_vdec.h） */
int g_vhist;    /* -vhist：解码直方图与解码时转换的四项（硬件适配器；见 d3d12probe_vhist.h） */
int g_vdeclegacy; /* -vdeclegacy：旧格式的 D3D12 解码（硬件适配器；见 d3d12probe_vleg.h） */
int g_vdecjpeg;   /* -vdecjpeg：JPEG 的 D3D12 解码（硬件适配器；见 d3d12probe_vleg.h） */
int g_venc;     /* -venc：D3D12 视频编码的十个子测试（硬件适配器；见 d3d12probe_venc.h） */
int g_vproc;    /* -vproc：D3D12 视频处理的十六个子测试（硬件适配器；见 d3d12probe_vproc.h） */
int g_vlut;     /* -vlut：视频处理的一维、三维查找表的四项（硬件适配器；见 d3d12probe_vlut.h） */
int g_vaux;     /* -vaux：D3D12 视频队列与辅助命令的六个子测试（硬件适配器；见 d3d12probe_vaux.h） */
static int g_vpure;    /* -vpure：视频组的纯逻辑核对，不建设备（见 d3d12probe_vpure.h） */
int g_bgp;      /* -bgp：后台处理模式与等待的四项子测试（-warp 时测 WARP） */
static int g_gva; /* -gva：应用堆的 GPU 地址两项（-warp 时测 WARP，地址只记录不判） */
int g_core;     /* -core：把适配器按最高只到核心级处理，各组选核心级的写法（电脑自测） */
unsigned g_loop_n = 50; /* -device 建拆循环的次数 */
unsigned g_devloop_n = 50; /* -devloop 建拆循环的次数 */

/* ---- -only、-adapter、-coldcache、-fresh -------------------------------------
 * 四个开关都只缩小或改变一次运行做的事，不改任何子测试的判据：
 *   -only 只运行列出的子测试（-rtp、-rtas、-rq、-venc 四组），其余各项打 SKIP reason=not_selected，判据按
 *         TEST 行逐项点名时，没选的项一眼可见；
 *   -adapter 在枚举时只留一个适配器，D12P-ADAPTER 行随之只有一行，按适配器个数计数的判据跟着变；
 *   -coldcache 让运行时替驱动保管的着色器缓存在本进程第一次用之前是空的；
 *   -fresh 关掉 -rtp 的状态对象缓存（d3d12probe_rtp.h）。 */
const char *g_only;      /* -only 的原文，逗号分隔；为空表示全部运行 */
int g_coldcache;         /* -coldcache */
static int g_rtp_fresh;         /* -fresh */
int g_adapter_pick = D12P_PICK_ALL; /* -adapter 的选法 */
uint32_t g_adapter_luid_hi, g_adapter_luid_lo; /* -adapter <high>:<low> 的 LUID */

int g_debuglayer; /* 给了 -debuglayer：建设备前开调试层，每个子项末打 D12P-DBG */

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

/* -gva 组：放在 -pso、-cmd 与 -compute 之后（用它们的根签名、执行等待与转换屏障） */
#include "d3d12probe_gva.h"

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
      } else if (strcmp(argv[i], "-gva") == 0) {
         g_gva = 1;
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
      } else if (strcmp(argv[i], "-rtpriv") == 0) {
         g_share_rtpriv = 1;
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
   /* -rtpriv 只在 -share 组里取运行时私有数据的样本，单独给出时不起作用，按参数错误处理 */
   if (g_share_rtpriv && !g_share) {
      fprintf(stderr, "d3d12probe: -rtpriv requires -share\n");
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
   /* -gva 自建 1_0_CORE 设备并建满几 GiB 的堆，与其余任一组同给时无法确定跑哪一组 */
   if (g_gva && (g_device || g_devloop || g_mem || g_pso || g_queue || g_bind || g_cmd || g_compute ||
                 g_hang || g_tex || g_gfx || g_draw || g_qry || g_indir || g_pred || g_istat || g_input ||
                 g_gts || g_gsh || g_ebar || g_tile || g_x12 || g_mesh || g_adv || g_dbt || g_sfb || g_sm6 ||
                 g_fl || g_rplayers || g_rtas || g_rq || g_rtp || g_omm || g_present || g_etw || g_tools ||
                 g_handletypes || g_dflip || g_cache || g_bgp || g_share || g_sharefence || g_on12 || vgpu ||
                 g_vpure || g_vvia != NULL)) {
      fprintf(stderr, "d3d12probe: -gva cannot be used with any other subcommand\n");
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
       !g_x12 && !g_mesh && !g_adv && !g_dbt && !g_sfb && !g_sm6 && !g_fl && !g_rplayers && !g_present && !g_etw && !g_tools && !g_dflip && !g_cache && !g_bgp && !g_share && !g_sharefence && !g_on12 && !g_gva && !vgpu && !g_vpure && g_vvia == NULL) {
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
       g_sharefence || g_on12 || g_gva) {
      const char *mode = g_gva        ? "-gva"
                         : g_fl         ? "-fl"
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
      } else if (g_gva) {
         d12p_run_group(create12, &d12p_gva_group);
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
