/*
 * gpu-win/mesa/tests/vkcompute/vkcompute.c：零依赖的离屏 Vulkan 计算验证。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 流程（每步打印"时刻 步骤 ok 耗时"，失败打印 VkResult 与步骤名）：
 *   loader（LoadLibraryW vulkan-1.dll + vkGetInstanceProcAddr，不链 vulkan-1.lib）→ vkCreateInstance（apiVersion 1.1；
 *     -sparse 且 loader 支持 1.2 时按 1.2 建，1.2 的时间线信号量要）
 *   → 选设备（deviceName 含 "Mali"，没有就第 0 个；-d 指定序号）→ 设备 apiVersion ≥ 1.1（着色器是 SPIR-V 1.3）
 *   → 第一个带 COMPUTE 的队列族 → vkCreateDevice + 1 个队列
 *   → 两个 host-visible buffer（in、out，各 N 个 uint32，N 缺省 4096；内存类型优先 HOST_VISIBLE|HOST_COHERENT，
 *     非 coherent 时显式 flush/invalidate），常驻映射
 *   → shader module（shader_spv.h：shader.spvasm 汇编的 SPIR-V，内嵌 uint32 数组）→ descriptor set layout（2 个
 *     STORAGE_BUFFER）→ pipeline layout → compute pipeline（PanVK 在这里运行 NIR → Valhall 编译器）
 *   → descriptor pool/set → command pool/buffer → fence
 *   测试 1 dispatch ：out[i] = in[i] * 3 + i，dispatch N/64 个工作组，barrier SHADER_WRITE → HOST_READ，
 *                     vkQueueSubmit + vkWaitForFences（超时缺省 10 s → TIMEOUT），读回逐项校验
 *   测试 2 fill+copy：vkCmdFillBuffer(out, 全部, 0x5A5A5A5A) → barrier → vkCmdCopyBuffer(in[N/4 .. N/4+N/2) →
 *                     out[N/8 ..)) → barrier → 读回：拷贝区等于 in，其余等于填充值（PanVK 用 vk_meta 计算着色器实现）
 *   测试 3 resubmit ：主机把 out 刷回哨兵值，同一个 command buffer 再提交一次，再校验（同一队列第二个作业、fence 复用）
 *   → 按相反顺序销毁全部对象。
 *
 * 可选的两项长计算测试（各自另建缓冲、管线与命令缓冲，运行在缺省三项之后，各计一条 RESULT）：
 *   测试 4 split（-split）：vkCmdDispatchBase，基工作组 (5,3,1)、组数 37×11×3、每组 8×4×2 个线程，管线带
 *                     VK_PIPELINE_CREATE_DISPATCH_BASE_BIT。每个调用写 gl_WorkGroupID、gl_NumWorkGroups 与
 *                     gl_GlobalInvocationID，每个工作组对自己的计数器原子加 1。主机逐项核对：工作组号含基工作组、
 *                     组数恒为 (37,11,3)、全局号与工作组号一致、每个计数器恰好等于 64。驱动设
 *                     RK_VK_SPLIT_FORCE_PIECES=4 时这一项覆盖拆片与长方体的各种边界。
 *   测试 5 long（-long）：long.comp 每个调用按推送常量里的次数迭代 32 位线性同余 x = x×1664525 + 1013904223，
 *                     初值取全局号。主机用仿射变换的快速幂一次算出 A、C，逐项核对 A·x0 + C。正式派发前先用
 *                     工作组大小取特化常量 32 的变体在同样的调用数上计时，据此定迭代次数；正式派发（每组 64 线程、
 *                     1024 个工作组）每次尝试运行两次，每次用时间戳查询量 GPU 毫秒，输出 "TEST long
 *                     attempt=<k> run=<1|2> iters=<n> wgs=<n> wg_ms=<t> gpu_ms=<t> PASS|FAIL"。判据：最后一轮的
 *                     两次核对都通过、没有设备丢失、最后一轮的 wg_ms 不小于 -long-ms 的 0.75 倍（说明一个工作组跑得
 *                     够长；长度只看最后一轮）。
 *                     -long-wgs <n> 指定正式派发的工作组数（缺省 1024）：目标时间摊到 n 个工作组上，单个工作组随之变长
 *                     （n=4、-long-ms 1200 时一个工作组约 1～3 s）。挂起请求要等在跑的工作组结束才确认，这是造"确认
 *                     到不了 900 ms 回报期限"的负载（抢占切片 KMD-SCH-PRMT:preempt-load 用）。要和"一个工作组自己的
 *                     执行时间"对得上就取 -long-wgs 1：那时派发里只剩一个工作组，时间戳量到的跨度就是它自己的跨度。
 *                     wg_ms 与 gpu_ms 是同一个数（首尾两个时间戳夹住这一次派发），分开写是要说明它读的是什么量：
 *                     n 个工作组同时开始，这个跨度对一个工作组是上界；别的进程同时压这块 GPU 时它只会被拉长
 *                     （板上实测：3 个进程并发时，1030 次迭代、真实约 0.13 ms 的派发量到 989.670 ms），
 *                     所以"跨度够长"不能单独当成"工作组够长"的证据，无争用的单独一轮才算数。
 *                     校准仍用 32 线程的变体、调用数相同；CAL_RATIO 是 1024/2048 这一档的实测值，工作组数很小
 *                     （全都同时驻留）时落点会偏长。落点偏短（校准被争用拉长、迭代次数算少了）时按实测倍率加
 *                     迭代再跑，最多 3 轮，判据只取最后一轮。迭代次数也可以直接给（-long-iters <n>）：调用方
 *                     先在无争用的单独一轮里证到"n 次迭代 = 一个工作组跑 X ms"，再拿同一个 n 造并发现场。
 *   测试 6 sparse（-sparse）：带 SPARSE_BINDING | SPARSE_RESIDENCY 的缓冲 4 块（块大小取内存需求的 alignment）
 *                     与 R8G8B8A8_UNORM 512×512 的稀疏二维图像，全部离屏。建设备时在计算队列之外加一条稀疏绑定
 *                     队列（同族时用该族的第二个队列）；绑定经 vkQueueBindSparse 发到这条队列，完成时信号一个
 *                     时间线信号量（实例或设备不是 1.2 以上、或设备不支持时间线时用二值信号量加栅栏；二值信号量
 *                     只能有一个未消费的信号，两次绑定之间先发一次只等它的空提交），计算队列的提交等它。
 *                     缓冲：块 0 → 内存块 0、块 2 → 内存块 1，各填一种值并拷回主机核对；块 0 改绑到内存块 2，
 *                     填新值核对；再绑回内存块 0，读回仍是第一次填的值（改绑不动内存内容）。块 1、3 未绑、不读。
 *                     图像：块形状取 vkGetImageSparseMemoryRequirements2，两块绑到内存的第 0、1 块，写入两种按
 *                     纹素坐标算的图案并读回；第一块改绑到 NULL（映到黑洞）再绑到内存第 2 块，写入第三种图案并核对。
 *                     sparse_bind_async：另建 4 块的稀疏缓冲，vkQueueBindSparse 等一个尚未信号的时间线信号量
 *                     （值 1），入口须在 100 ms 内返回，返回时绑定的信号信号量还没有到这次的值；主机再信号该
 *                     信号量，计算队列等绑定的信号，填块 0 读回核对。入口在 CPU 上等时，看门狗线程到 -t 上限后
 *                     在主机上信号它，本项记失败而进程不挂住。没有时间线信号量时记 SKIP。
 *                     sparse_create_during_bind：另建 4 块的稀疏缓冲，vkQueueBindSparse 等 gate 的下一个值并
 *                     返回之后，另一线程建一个稀疏驻留缓冲，vkCreateBuffer 须在 100 ms 内返回，返回时绑定的
 *                     信号信号量还没有到这次的值；主机再信号 gate，计算队列等绑定的信号，填块 0 读回核对。
 *                     建对象的线程到 -t 上限仍未返回时，主线程在主机上信号 gate 让它返回，本项记失败。没有
 *                     时间线信号量时记 SKIP。
 *                     特性或稀疏绑定队列族缺任一项时打印 "TEST sparse SKIP reason=<缺的项>"，计为跳过不计失败。
 *
 * 条件渲染组（-cond，运行在上述测试之后）：每项把 out 刷回哨兵值，单独提交并读回，逐元素核对；
 *   cond.1  谓词 0，直接派发不执行；
 *   cond.2  谓词 1，直接派发执行；
 *   cond.3  谓词 0x100，直接派发执行（整个 32 位值非零即执行）；
 *   cond.4  谓词 0 且反转，直接派发执行；
 *   cond.5  谓词 1 且反转，直接派发不执行；
 *   cond.6  偏移 8 处的谓词为 0、偏移 12 处为 1，间接派发不执行（只读指定偏移的 32 位值）；
 *   cond.7  谓词 0，基工作组 (1,0,0) 的 vkCmdDispatchBase 不执行；
 *   cond.8  谓词 0，区间里的 vkCmdFillBuffer 仍执行（不受条件渲染影响）；
 *   cond.9  同一命令缓冲先由 vkCmdFillBuffer 把谓词写成 0，经传输写到条件渲染读的屏障后直接派发，不执行；
 *   cond.10 谓词 0，带 conditionalRenderingEnable 继承信息的次级命令缓冲中的直接派发不执行；
 *           设备不支持 inheritedConditionalRendering 时本项记 SKIP。缺扩展或 conditionalRendering 时整组记一项 SKIP。
 *   cond.11～cond.26 绘制与清附件：同一张 64×64 的 R8G8B8A8_UNORM 离屏图像（离屏，不出窗口），管线用 vkgfx 的
 *           vert_vbo（属性 0 是 vec3 位置）与 frag_push（推送常量给颜色），渲染通道 loadOp 清成 (0.25,0.5,0.75,1)。
 *           每四项一种命令，次序都是"谓词 1 不反转（执行）、谓词 0 不反转（跳过）、谓词 0 反转（执行）、谓词 1 反转
 *           （跳过）"：cond.11～14 vkCmdDraw 画两个矩形，后画的绿矩形盖住先画的蓝矩形中间一块；cond.15～18 同一个
 *           顶点缓冲配索引缓冲的 vkCmdDrawIndexed；cond.19～22 vkCmdDrawIndirect 取两条 VkDrawIndirectCommand；
 *           cond.23～26 vkCmdClearAttachments 把内框清成品红。执行时读回核对覆盖的像素数（蓝 640、绿 384、背景 3072）
 *           与遮挡的先后（内框是绿不是蓝），跳过时读回全是清屏色。队列族没有 GRAPHICS、或设备不支持
 *           R8G8B8A8_UNORM 的 COLOR_ATTACHMENT|TRANSFER_SRC 时这 16 项各记 SKIP。
 *
 * 长向量组（-longvec，运行在 -cond 之后）：VK_EXT_shader_long_vector 的三项，各自另建缓冲与管线，单独提交并读回，
 *   主机按公式逐分量算出期望并按位比较：
 *   longvec5_u32    64 个调用，每个调用一个五分量 uint 向量，in[t][k] = 0x10 * (k + 1) + t，
 *                   out = (in << 3) ^ 0x55；向量步长 32 字节，每个向量后 12 字节的哨兵值也要保持不变；
 *   longvec8_f32    64 个调用，每个调用一个八分量 float 向量，in[t][k] = k * 0.5 - 1 + t，out = in * 2 + 1；
 *   longvec1024_f32 1 个调用，一个 1024 分量 float 向量，in[k] = k，out[k] = in[k] + 1.0，1024 项全部比较。
 *   该扩展依赖 Vulkan 1.2，选中本组时实例按 1.2 建（loader 支持时）。设备不报告扩展或 longVector 为假、
 *   实例或设备低于 1.2 时三项各记一项 SKIP；分量数大于 maxVectorComponents 的一项记 SKIP。
 *
 * 显式布局组（-wgexp，运行在 -longvec 之后）：VK_KHR_workgroup_memory_explicit_layout 的五项。着色器用
 *   GL_EXT_shared_memory_block 的块（size 一项为了去掉 Aliased 装饰改用手写 SPIR-V），实例与设备都按 1.3 建
 *   （SPIR-V 1.6）。期望值由主机按小端算出，逐项核对：
 *   wgexp_alias32  64 个调用，uint[64] 与 float[64] 两个别名块；a[i] = 3i+1，屏障后按位读 b[i]，
 *                  输出应等于 3i+1；
 *   wgexp_alias8   16 个调用，uint[16] 与 uint8_t[64] 两个别名块；a[i] = 0x03020100 + 0x04040404*i，
 *                  屏障后按字节读出，输出第 j 项应等于 j（要 8 位工作组访问与 shaderInt8）；
 *   wgexp_alias16  32 个调用，uint[32] 与 uint16_t[64] 两个别名块；a[i] = 2i | (2i+1) << 16，
 *                  屏障后按半字读出，输出第 j 项应等于 j（要 16 位工作组访问与 shaderInt16）；
 *   wgexp_scalar   16 个调用，layout(scalar) 的 struct { float x; vec3 v; }[16] 与 uint[64] 两个别名块；
 *                  写 u[k] = k，屏障后读 s[i].v.y 的位，输出应等于 4i+2；
 *   wgexp_size     两个非别名块，数组长度取特化常量 N = maxComputeSharedMemorySize / 8（由主机按设备的实际
 *                  大小算），各写 N 个 32 位字，屏障后拷进输出缓冲；前半被后半覆盖时判失败。mesa 的 SPIR-V
 *                  前端把 VkSpecializationInfo 的值折进常量后才建数组类型，N 随设备的
 *                  maxComputeSharedMemorySize 变，与着色器里的缺省值无关。无类型指针能力
 *                  （shaderUntypedPointers）是两个非别名块的前置，缺它时本项记 SKIP。
 *   扩展、主特性或某个 8/16 位/标量位缺失时对应项记 SKIP；实例或设备低于 1.3 时整组记 SKIP。
 *
 * 无类型指针组（-untyped，运行在 -wgexp 之后）：VK_KHR_shader_untyped_pointers 的四项，SPIR-V 汇编手写：
 *   untyped_pun       一个存储缓冲按 uint 数组寻址、按 float 读、乘 2 后写回；主机写 0.5 的整数倍，读回精确；
 *   untyped_ptr_chain 先用 OpUntypedAccessChainKHR 取首项，再用 OpUntypedPtrAccessChainKHR 按 uint 的元素
 *                     大小走 i 项，加 1 写进输出；要 variablePointersStorageBuffer；
 *   untyped_u8vec4    经无类型指针读 u8vec4 再按位装回 uint，主机按位比较（要 shaderInt8 与 storageBuffer8BitAccess）；
 *   untyped_wgvar     Workgroup 存储上的无类型变量（显式布局块），写 a[i] = 5i+2、屏障后读 a[(i+1)&63]；
 *                     要 VK_KHR_workgroup_memory_explicit_layout。
 *   扩展或主特性缺失时整组记 SKIP，缺 pointer、8 位存储等前置的单项记 SKIP。
 *
 * 协作矩阵组（-cmat，运行在 -untyped 之后）：VK_KHR_cooperative_matrix 的乘加。枚举
 *   vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR 报的属性；对子组范围、类型组合为 f32×f32→f32、
 *   f16×f16→f32、s8×s8→s32、u8×u8→u32 的每一组，用对应的四个着色器之一（M、N、K、局部大小、矩阵布局与
 *   三个缓冲的行距用特化常量，局部大小取设备的 subgroupSize；乘加直接写 OpCooperativeMatrixMulAddKHR）
 *   各运行一次行主序与一次列主序，A、B、C 的行距都比紧排多 4 个元素。每组每次打印一行
 *   "TEST cmat_<类型>_<M>x<N>x<K>_<row|col> PASS|FAIL"。A、B 取小整数（f32 与 f16 在 [-8, 8]，s8 取全范围，
 *   u8 取 [0, 255]），C 在 f32 与 f16 取 [-64, 64]、整数类型取 0，结果在 f32 与 32 位整数里精确，期望值由
 *   主机按朴素三重循环算。其余类型组合打印 "TEST cmat_<类型>_<M>x<N>x<K> SKIP reason=no-shader"；缺该类型
 *   要的 shaderFloat16、storageBuffer16BitAccess、shaderInt8 或 storageBuffer8BitAccess 时按用例记 SKIP。
 *   属性表之外再固定补一组 ncnn 的取法（第五个着色器 cmat_f16acc.spv）：f16 的 A、B 与 f16 的累加矩阵，
 *   A、B 的缓冲是 uvec2 数组、C 是 uint 数组（src/layer/vulkan/shader/gemm_cm.comp 一族这样取数，行距按
 *   指针目标给），按 ncnn 的两组形状 4×8×8 与 16×32×32 各运行行主序与列主序，共四行
 *   "TEST cmat_f16acc_<M>x<N>x<K>_<row|col>"；输入取 [-4, 4]，整条和在 f16 里精确（最大 516 ≤ 2048）。
 *   各档的输入配方与 f16 的期望编码在同目录的 cmat_recipe.h，与 mesa 树里的
 *   src/panfrost/vulkan/tests/cmat_recipe.h 逐字节相同，主机单测 panvk_cmat_lower 用同一份。
 *   扩展不支持时只有一行 "TEST cmat SKIP reason=no-extension"。
 *
 * 间接内存拷贝组（-copyind，运行在 -cmat 之后）：VK_KHR_copy_memory_indirect 的内存到内存拷贝。设备启用
 *   bufferDeviceAddress、扩展与 indirectMemoryCopy；建设备前查 VkPhysicalDeviceCopyMemoryIndirectPropertiesKHR
 *   的 supportedQueues 含计算位，不含时打印一行 FAIL 并写取值。数据按 src[i] = i×2654435761 ⊕ 0xC0FFEE01
 *   在主机生成，目的区前后各 64 字节哨兵 0xA5，逐字节核对两侧：
 *   copyind_sizes  十个大小 4、8、12、16、20、60、1020、4096、65540、1048588 各一条命令，源与目的偏移按
 *                  16 取模轮流为 0、4、8、12；
 *   copyind_multi  一次调用的 3 条命令各运行两遍，步长 24 与 28，命令区起点只 4 字节对齐（模 8 余 4），
 *                  覆盖内核按 32 位字读命令；先发一条命令结构位于 4 字节对齐地址的拷贝，驱动只执行
 *                  8 字节对齐的命令结构时（电脑上的 NVIDIA）该项记 SKIP 并写原因，开发板上 PanVK 的内核
 *                  按 32 位字读，应当执行；
 *   copyind_gpu    计算着色器把命令写进命令区，屏障（计算着色器写 → COPY_INDIRECT 的 INDIRECT_COMMAND_READ）
 *                  后拷贝，再屏障（COPY_INDIRECT 的写 → 主机读）到主机核对；
 *   copyind_zero   大小 0，哨兵不变、没有设备丢失（放在最后）；
 *   copyind_bw     16 MiB 一条命令，用时间戳量 GPU 时间，打印 "TEST copyind_bw size=16777216 gpu_ms=<t>
 *                  gbps=<x>"，只作读数，不计 PASS 或 FAIL。
 *   扩展或特性缺失时每项打印 "TEST <名字> SKIP reason=<缺的项>"，计为跳过；supportedQueues 不含计算位时
 *   打印 "TEST copyind FAIL supportedQueues=0x<值> ..." 并计为失败。实例与设备按 1.3 建（着色器是 SPIR-V 1.6，
 *   屏障用 synchronization2 的 COPY_INDIRECT 阶段）。
 *
 * 用法：vkcompute [-d <设备序号>] [-n <元素数，64 的倍数>] [-t <超时 ms>] [-c] [-v] [-q] [-x] [-r] [--validate]
 *                [-split] [-long [-long-ms <ms>] [-long-wgs <n>] [-long-iters <n>]] [-cond] [-longvec] [-wgexp] [-untyped]
 *                [-cmat] [-copyind] [-sparse]
 *   -c：优先选 HOST_VISIBLE|HOST_CACHED 内存类型（PanVK 的非 coherent 写回映射，主机侧要 flush/invalidate），没有就退回缺省。
 *   -q：不启用 VK_EXT_debug_utils（缺省启用：驱动与 loader 的 WARN/ERROR 打成 "VK_DEBUG ..." 行；-v 再加 INFO）。
 *   -x：测试 1 读回后在主机上故意翻转一个值，用来验证校验与退出码（应 FAIL、退出码 1）。
 *   -r：任一步收到 VK_ERROR_DEVICE_LOST 时销毁设备、在同一物理设备上重新 vkCreateDevice（适配器复位未完成则有界
 *       重试 20×500 ms）再把三项运行一遍；第二遍全过打印 "RECOVERED" 且 exit 0（第二遍再丢/失败按原路径走，退出码表不变）。
 *       板上验收：用 kmtsmoke -Hang 制造整卡 TDR 的同时并行运行 vkcompute -r。
 *   --validate（电脑上自测用，需要 Vulkan SDK）：vkCreateInstance 时启用 VK_LAYER_KHRONOS_validation
 *       （缺层打印一行退出 3，避免"没装层却报 PASS"）；messenger 消息按 severity 逐条打 "VALIDATION <severity> <id>:
 *       <message 前 200 字符>"，结束打 "VALIDATION errors=N warnings=M perf=K"，errors>0 退出 7；隐含 VK_EXT_debug_utils（即使有 -q）。
 *   -split / -long / -long-ms <ms> / -long-wgs <n> / -long-iters <n> / -sparse：见上"可选的两项长计算测试"与"测试 6 sparse"（-long-iters 直接给迭代次数、不做校准）。-cond：见上"条件渲染组"。
 *   -longvec / -wgexp / -untyped / -cmat：见上"长向量组"、"显式布局组"、"无类型指针组"与"协作矩阵组"。
 *   -copyind：见上"间接内存拷贝组"。
 *   程序不画画面（离屏），没有可见输出。
 * 退出码：0 = 全部正确；1 = 校验不符；2 = vulkan-1.dll 加载失败；3 = vkCreateInstance 失败（或 --validate 缺层 / 缺
 *         VK_EXT_debug_utils）；4 = 某步 Vulkan 调用失败（含 VK_ERROR_DEVICE_LOST）；5 = TIMEOUT（fence 超时，直接
 *         TerminateProcess 不做清理，让内核驱动走进程退出清理）；6 = 没有合适的设备（0 个物理设备 / API < 1.1 /
 *         没有计算队列 / 没有 host-visible 内存）；7 = --validate 下层报过 error；10 = abort()；
 *         11 = UCRT 参数校验失败（先打印 INVALID_PARAMETER 段：步骤 + "模块+偏移"栈；--test-invalid-param 自测）；
 *         64 = 用法错误；0xC0000005 等 = 崩溃（先打印 CRASH 段：步骤、地址、调用栈"模块+偏移"；0xC0000409 = fail-fast，
 *         没有 CRASH 段，来源是 /GS、abort 上报或没被接住的参数校验）。
 * 最后一行：RESULT pass=<p> fail=<f> exit=<码> device="<名字>"；选择 -cond、-longvec、-wgexp、-untyped、-cmat 或
 *          -copyind 时在 exit 前增加 skip=<s>。
 *
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL）。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>
#include "probe_umd_id.h"

#include <io.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "shader_spv.h"
#include "split_spv.h"
#include "long_spv.h"
#include "longvec5_u32_spv.h"
#include "longvec8_f32_spv.h"
#include "longvec1024_f32_spv.h"
#include "wgexp_alias32_spv.h"
#include "wgexp_alias8_spv.h"
#include "wgexp_alias16_spv.h"
#include "wgexp_scalar_spv.h"
#include "wgexp_size_spv.h"
#include "untyped_pun_spv.h"
#include "untyped_ptr_chain_spv.h"
#include "untyped_u8vec4_spv.h"
#include "untyped_wgvar_spv.h"
#include "cmat_f32_spv.h"
#include "cmat_f16_spv.h"
#include "cmat_s8_spv.h"
#include "cmat_u8_spv.h"
#include "cmat_f16acc_spv.h"
/* 协作矩阵各档的输入配方与期望编码：与 mesa 树 src/panfrost/vulkan/tests/cmat_recipe.h
 * 逐字节相同，编这个程序时由 tests/build-tests.ps1 比对两份是否一致。 */
#include "cmat_recipe.h"
#include "copyind_cmd_spv.h"
/* -cond 的绘制与清附件项（cond.11～26）复用 vkgfx 的两份着色器：顶点段从属性 0 取 NDC 位置，片元段从推送常量取颜色。
 * 同一份 .spv 与 *_spv.h 按相对路径包含，不另存副本；vkgfx 目录因此列在 build-tests.ps1 的 InputDirs 里。 */
#include "../vkgfx/vert_vbo_spv.h"
#include "../vkgfx/frag_push_spv.h"

/* VK_EXT_shader_long_vector 首见于 Vulkan 头 1.4.337，mesa 26.0.8 源码树的头是 1.4.335，没有它。头里没有时按
 * Vulkan SDK 1.4.363.0 的 vulkan_core.h 补上本程序用到的定义，取值与该头逐项相同；换用较新的头时这一段不生效。 */
#ifndef VK_EXT_shader_long_vector
#define VK_EXT_shader_long_vector 1
#define VK_EXT_SHADER_LONG_VECTOR_EXTENSION_NAME "VK_EXT_shader_long_vector"
#define VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_FEATURES_EXT ((VkStructureType)1000635000)
#define VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_PROPERTIES_EXT ((VkStructureType)1000635001)
typedef struct VkPhysicalDeviceShaderLongVectorFeaturesEXT {
   VkStructureType sType;
   void *pNext;
   VkBool32 longVector;
} VkPhysicalDeviceShaderLongVectorFeaturesEXT;
typedef struct VkPhysicalDeviceShaderLongVectorPropertiesEXT {
   VkStructureType sType;
   void *pNext;
   uint32_t maxVectorComponents;
} VkPhysicalDeviceShaderLongVectorPropertiesEXT;
#endif

#define VKCOMPUTE_VERSION "1.8 (gpu-win)"
#define LOCAL_SIZE 64u           /* 与 shader.spvasm 的 LocalSize 一致 */
#define SENTINEL 0xDEADBEEFu     /* out 的初值：GPU 没写到的位置保持它 */
#define FILL_VALUE 0x5A5A5A5Au   /* 测试 2 的填充值 */
#define MAX_REPORT 8             /* 每个测试最多打印几处不符 */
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
   EXIT_ABORT = 10,
   EXIT_INVALID_PARAM = 11,
   EXIT_USAGE = 64,
};

/* ------------------------------------------------------------------------------------------------------------------
 * 崩溃取证（与 vkmini.c 相同的一段，两个程序各自单文件，故重复）
 * ------------------------------------------------------------------------------------------------------------------ */
static const char *volatile g_step = "startup";

#if defined(_M_ARM64)
#define CTX_PC(c) ((c).Pc)
#elif defined(_M_X64)
#define CTX_PC(c) ((c).Rip)
#else
#error "vkcompute: only x64 and ARM64 are supported"
#endif

static void
print_code_addr(const char *label, DWORD64 addr)
{
   HMODULE mod = NULL;
   char path[MAX_PATH];
   if (addr != 0 &&
       GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)(uintptr_t)addr, &mod) &&
       mod != NULL && GetModuleFileNameA(mod, path, (DWORD)sizeof(path)) != 0) {
      const char *base = strrchr(path, '\\');
      fprintf(stderr, "  %-4s 0x%016llx  %s+0x%llx\n", label, (unsigned long long)addr, base ? base + 1 : path,
              (unsigned long long)(addr - (DWORD64)(uintptr_t)mod));
   } else {
      fprintf(stderr, "  %-4s 0x%016llx\n", label, (unsigned long long)addr);
   }
}

static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   const EXCEPTION_RECORD *er = ep->ExceptionRecord;
   CONTEXT ctx = *ep->ContextRecord;

   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\n", er->ExceptionCode, g_step);
   if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
      const ULONG_PTR kind = er->ExceptionInformation[0];
      fprintf(stderr, "  %s of address 0x%llx\n", kind == 0 ? "read" : kind == 1 ? "write" : "execute",
              (unsigned long long)er->ExceptionInformation[1]);
   }
   print_code_addr("pc", (DWORD64)(uintptr_t)er->ExceptionAddress);
   for (int i = 0; i < 24; i++) {
      const DWORD64 pc = CTX_PC(ctx);
      DWORD64 image_base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image_base, NULL);
      if (fn != NULL) {
         PVOID handler_data = NULL;
         DWORD64 establisher = 0;
         RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, fn, &ctx, &handler_data, &establisher, NULL);
      } else if (i == 0) {
#if defined(_M_ARM64)
         ctx.Pc = ctx.Lr;
#else
         ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp;
         ctx.Rsp += 8;
#endif
      } else {
         break;
      }
      if (CTX_PC(ctx) == 0 || CTX_PC(ctx) == pc)
         break;
      char label[8];
      snprintf(label, sizeof(label), "#%d", i + 1);
      print_code_addr(label, CTX_PC(ctx));
   }
   fprintf(stderr, "RESULT pass=? fail=? exit=crash\n");
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT pass=? fail=? exit=%d\n",
           g_step, EXIT_ABORT);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

/* UCRT 参数校验失败（例如把不是 CRT fd 的值交给 _dup/_close/_read）：缺省处理是 _invoke_watson → __fastfail，
 * 进程直接以 0xC0000409 结束，不进 SEH，上面的 crash_filter 拿不到。
 * exe 与 ICD 共用 ucrtbase.dll（混合 CRT），这里装的全局处理函数对 vulkan_panfrost.dll 里的调用同样生效。
 * 打印步骤 + RtlCaptureStackBackTrace 的"模块+偏移"（#0 是本函数，往下是 ucrtbase 与调用者），然后以退出码 11 结束：
 * 不返回——返回的话 CRT 函数会带 EBADF/EINVAL 继续执行，驱动状态不可预期。release UCRT 传进来的 expr/func/file 都是 NULL。 */
static void __cdecl
on_invalid_parameter(const wchar_t *expr, const wchar_t *func, const wchar_t *file, unsigned int line, uintptr_t reserved)
{
   void *frames[32];
   (void)reserved;
   fflush(stdout);
   fprintf(stderr,
           "\nINVALID_PARAMETER during step '%s' (UCRT parameter validation: e.g. a non-CRT fd passed to _dup/_close/_read;"
           " without this handler the process ends with 0xC0000409 and no CRASH block)\n",
           g_step);
   if (expr != NULL || func != NULL || file != NULL)
      fprintf(stderr, "  expr '%ls' func '%ls' file '%ls' line %u\n", expr ? expr : L"", func ? func : L"",
              file ? file : L"", line);
   const USHORT n = RtlCaptureStackBackTrace(0, 32, frames, NULL);
   for (USHORT i = 0; i < n; i++) {
      char label[8];
      snprintf(label, sizeof(label), "#%u", (unsigned)i);
      print_code_addr(label, (DWORD64)(uintptr_t)frames[i]);
   }
   /* 板上 ARM64 实测：RtlCaptureStackBackTrace 在 ucrtbase 里两帧就停，到不了调用者模块；再用 .pdata 逐帧展开
    * （与 crash_filter 同法）补一份，标 u1、u2…（u1 = 调用本函数的 ucrtbase 帧，往下是 _dup 等与它的调用者）。 */
   CONTEXT ctx;
   RtlCaptureContext(&ctx);
   for (int i = 0; i < 32; i++) {
      const DWORD64 pc = CTX_PC(ctx);
      DWORD64 image_base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(pc, &image_base, NULL);
      if (fn == NULL)
         break;
      PVOID handler_data = NULL;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, fn, &ctx, &handler_data, &establisher, NULL);
      if (CTX_PC(ctx) == 0 || CTX_PC(ctx) == pc)
         break;
      char label[8];
      snprintf(label, sizeof(label), "u%d", i + 1);
      print_code_addr(label, CTX_PC(ctx));
   }
   fprintf(stderr, "RESULT pass=? fail=? exit=%d\n", EXIT_INVALID_PARAM);
   fflush(stderr);
   TerminateProcess(GetCurrentProcess(), EXIT_INVALID_PARAM);
}

/* --test-invalid-param：拿 W1 风格的 fd 编号（0x10000，不在 CRT 句柄表里）调 _dup，验证上面这段 */
static volatile int g_bad_fd = 0x10000;

static __declspec(noinline) void
test_invalid_param(void)
{
   const int r = _dup(g_bad_fd);
   fprintf(stderr, "_dup(0x%x) returned %d: invalid parameter handler did not stop the process\n", g_bad_fd, r);
}

static void
install_crash_handlers(void)
{
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
   signal(SIGABRT, on_abort);
   _set_invalid_parameter_handler(on_invalid_parameter);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 计时、步骤、结果码
 * ------------------------------------------------------------------------------------------------------------------ */
static LARGE_INTEGER g_qpf, g_qpc0;
static double g_step_t0;

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void
step_begin(const char *name)
{
   g_step = name;
   g_step_t0 = now_ms();
   printf("[%10.3f ms] %-34s", g_step_t0, name);
   fflush(stdout);
}

static double
step_ok(void)
{
   const double dt = now_ms() - g_step_t0;
   printf(" ok  %9.3f ms\n", dt);
   fflush(stdout);
   return dt;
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
   R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_EXTERNAL_HANDLE) R(VK_ERROR_FRAGMENTATION)
   R(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS) R(VK_PIPELINE_COMPILE_REQUIRED) R(VK_ERROR_INVALID_SHADER_NV)
#undef R
   default: return "VK_RESULT_?";
   }
}

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针
 * ------------------------------------------------------------------------------------------------------------------ */
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceVersion) X(vkEnumerateInstanceLayerProperties) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)

#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice)            \
   X(vkGetDeviceProcAddr) X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceProperties2)                      \
   X(vkGetPhysicalDeviceFormatProperties)

#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) X(vkDestroyBuffer)                 \
   X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory)       \
   X(vkUnmapMemory) X(vkFlushMappedMemoryRanges) X(vkInvalidateMappedMemoryRanges) X(vkCreateShaderModule)         \
   X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)                         \
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline)           \
   X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
   X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)              \
   X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdDispatch) X(vkCmdDispatchBase)     \
   X(vkCmdPipelineBarrier) X(vkCmdFillBuffer) X(vkCmdCopyBuffer) X(vkCreateFence) X(vkDestroyFence)                \
   X(vkResetFences) X(vkWaitForFences) X(vkGetFenceStatus) X(vkQueueSubmit)                                        \
   X(vkResetCommandBuffer) X(vkCmdPushConstants) X(vkCreateQueryPool) X(vkDestroyQueryPool)                        \
   X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)                                         \
   X(vkQueueBindSparse) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)                        \
   X(vkGetImageSparseMemoryRequirements2) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer)                      \
   X(vkCreateSemaphore) X(vkDestroySemaphore)

#define DECLARE_PFN(name) static PFN_##name name;
/* sparse_bind_async 用的两个 1.2 入口，只在用时间线信号量时按设备加载 */
static PFN_vkSignalSemaphore vkSignalSemaphore;
static PFN_vkGetSemaphoreCounterValue vkGetSemaphoreCounterValue;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT; /* 启用 VK_EXT_debug_utils 时才有 */
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;
/* -cond 的能力查询与命令入口只在选中该组时加载，原有测试不增加设备要求。 */
static PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties;
static PFN_vkGetPhysicalDeviceFeatures2 vkGetPhysicalDeviceFeatures2;
static PFN_vkCmdBeginConditionalRenderingEXT vkCmdBeginConditionalRenderingEXT;
static PFN_vkCmdEndConditionalRenderingEXT vkCmdEndConditionalRenderingEXT;
static PFN_vkCmdDispatchIndirect vkCmdDispatchIndirect;
static PFN_vkCmdExecuteCommands vkCmdExecuteCommands;
/* cond.11～26 的绘制与清附件项用到的入口（都是 Vulkan 1.0 的核心条目），与上一组一样只在选中 -cond 时加载 */
static PFN_vkCmdDraw vkCmdDraw;
static PFN_vkCmdDrawIndexed vkCmdDrawIndexed;
static PFN_vkCmdDrawIndirect vkCmdDrawIndirect;
static PFN_vkCmdClearAttachments vkCmdClearAttachments;
static PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass;
static PFN_vkCmdEndRenderPass vkCmdEndRenderPass;
static PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers;
static PFN_vkCmdBindIndexBuffer vkCmdBindIndexBuffer;
static PFN_vkCreateImageView vkCreateImageView;
static PFN_vkDestroyImageView vkDestroyImageView;
static PFN_vkCreateRenderPass vkCreateRenderPass;
static PFN_vkDestroyRenderPass vkDestroyRenderPass;
static PFN_vkCreateFramebuffer vkCreateFramebuffer;
static PFN_vkDestroyFramebuffer vkDestroyFramebuffer;
static PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines;
static PFN_vkBindImageMemory vkBindImageMemory;

/* VK_EXT_debug_utils 回调：Mesa debugoptimized 构建（MESA_DEBUG=0）里 vk_errorf 的原因说明（设备打不开、着色器编译
 * 失败、BO 分配失败等）只送给应用注册的 messenger；打印成 "VK_DEBUG ..." 行（stdout，与步骤同序）。
 * --validate：改打 "VALIDATION <severity> <messageIdName>: <message 前 200 字符>" 并按 severity 计数，汇总行在 finish()。 */
static int g_validate; /* --validate：启用 VK_LAYER_KHRONOS_validation 并按 severity 计数 */
static unsigned g_val_errors, g_val_warnings, g_val_perf;

static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)user;
   if (g_validate) {
      const int perf = (types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) != 0;
      const char *s = perf ? "PERF" : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT   ? "ERROR"
                      : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARNING" : "INFO";
      g_val_errors += sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
      g_val_warnings += sev == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT; /* severity 单 bit */
      g_val_perf += perf;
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
 * 全局对象（失败时 cleanup() 按相反顺序销毁非空句柄）
 * ------------------------------------------------------------------------------------------------------------------ */
static struct {
   HMODULE lib;
   VkInstance inst;
   VkDebugUtilsMessengerEXT messenger;
   VkPhysicalDevice pd;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   VkDevice dev;
   VkQueue queue;
   VkBuffer buf[2];          /* 0 = in，1 = out */
   VkDeviceMemory mem[2];
   uint32_t *map[2];
   int coherent;
   VkShaderModule shader;
   VkDescriptorSetLayout dsl;
   VkPipelineLayout layout;
   VkPipeline pipe;
   VkDescriptorPool dpool;
   VkDescriptorSet set;
   VkCommandPool cpool;
   VkCommandBuffer cmd[4];   /* 0 = dispatch，1 = fill+copy，2 = split，3 = long */
   VkFence fence;
   uint32_t n;               /* 元素数 */
   uint64_t timeout_ns;
   double ts_period_ns;      /* 一个时间戳单位多少 ns（timestampPeriod） */
   uint64_t ts_mask;         /* 本队列族时间戳的有效位数掩码 */
   uint32_t ts_bits;         /* 本队列族的 timestampValidBits */
   int verbose;
   int inject;               /* -x */
   int quiet;                /* -q：不启用 VK_EXT_debug_utils */
   int cached;               /* -c：优先 HOST_CACHED 内存类型 */
   int recover;              /* -r：DEVICE_LOST 时销毁设备重建重运行一遍 */
   int recovering;           /* 正处在 -r 的第二遍（再丢不重试） */
   int split_test;           /* -split */
   int long_test;            /* -long */
   int sparse_test;          /* -sparse */
   uint32_t long_ms;         /* -long-ms，0 表示按设备名取缺省 */
   uint32_t long_wgs;        /* -long-wgs，0 表示 1024 个工作组（按整次派发计时） */
   uint32_t long_iters;      /* -long-iters，0 表示按校准定迭代次数；非 0 直接用这个数、不做校准 */
   int cond_test;            /* -cond */
   int cond_ext;             /* 设备报出 VK_EXT_conditional_rendering */
   int cond_feature;         /* conditionalRendering 已查询并启用 */
   int cond_inherited;       /* inheritedConditionalRendering 已查询并启用 */
   int cond_gfx;             /* cond.11～26 的绘制与清附件项可以运行（GRAPHICS 队列族与格式都齐） */
   const char *cond_gfx_skip; /* 非空时那 16 项各记 SKIP，内容是原因 */
   VkQueueFlags qflags;      /* 所选队列族的标志（-cond 的绘制项要 GRAPHICS 位） */
   int longvec_test;         /* -longvec */
   const char *longvec_skip; /* 非空时 -longvec 三项都记 SKIP，内容是原因 */
   uint32_t longvec_max;     /* 设备报告的 maxVectorComponents */
   int wgexp_test;           /* -wgexp */
   int untyped_test;         /* -untyped */
   int cmat_test;            /* -cmat */
   int copyind_test;         /* -copyind */
   const char *wgexp_skip;   /* 非空时 -wgexp 的五项都记 SKIP，内容是原因 */
   const char *untyped_skip; /* 非空时 -untyped 的四项都记 SKIP，内容是原因 */
   const char *cmat_skip;    /* 非空时 -cmat 整组记 SKIP，内容是原因 */
   const char *copyind_skip; /* 非空时 -copyind 的各项都记 SKIP，内容是原因 */
   int wg_ok;                /* VK_KHR_workgroup_memory_explicit_layout 与主特性可用 */
   int up_ok;                /* VK_KHR_shader_untyped_pointers 与 shaderUntypedPointers 可用 */
   int vp_ok;                /* variablePointersStorageBuffer 可用（指针链用例要） */
   int vp_name;              /* 设备扩展名表里有 VK_KHR_variable_pointers */
   int wg_scalar;            /* workgroupMemoryExplicitLayoutScalarBlockLayout */
   int wg_8bit;              /* workgroupMemoryExplicitLayout8BitAccess */
   int wg_16bit;             /* workgroupMemoryExplicitLayout16BitAccess */
   int int8_ok;              /* shaderInt8 */
   int int16_ok;             /* shaderInt16 */
   int sb8_ok;               /* storageBuffer8BitAccess */
   uint32_t wg_max;          /* maxComputeSharedMemorySize（-wgexp 的 size 用例按它取特化常量） */
   int session_fail;         /* 本遍（设备会话）的 FAIL 计数：-r 判 RECOVERED 用 */
   int pass, fail, skip;
} g;

static uint32_t g_instance_api; /* 创建实例时用的 apiVersion（-sparse 与 -longvec 按它判断能否用 1.2 的功能） */
static VkCooperativeMatrixPropertiesKHR *g_cmat_props; /* -cmat 枚举到的属性表（cleanup 释放） */
static uint32_t g_cmat_prop_count;

/* -wgexp 与 -untyped：建设备时链进 VkDeviceCreateInfo 的特性结构，字段由 query_spv_caps 填写。
 * 与可选的其它组共用一个 VkPhysicalDeviceFeatures2 与 VkPhysicalDeviceVulkan12Features 节点。 */
static VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR g_wg_features;
static VkPhysicalDeviceShaderUntypedPointersFeaturesKHR g_up_features;

/* 主机可见的存储缓冲：缺省三项的两个缓冲之外单独分配，尺寸按各项自己算 */
struct host_buf {
   VkBuffer buf;
   VkDeviceMemory mem;
   VkMemoryPropertyFlags flags;
   uint32_t *map;
   VkDeviceSize bytes;
};

/*
 * -split、-long、-cond、-longvec 与 -wgexp/-untyped 各自建的设备对象（g_obj 的下标依次为 0～4）。登记在这里的理由是设备丢失那条路径：
 * fail_vk 走 cleanup_device，那里只认 g 里的对象，而这些可选测试的对象是函数里的局部量。
 * 不登记时设备先被销毁、这些管线与着色器还活着，销毁设备时驱动的管线缓存弱引用表里
 * 仍有着色器对象，调试版在 vk_pipeline_cache.c 的断言（object_cache->entries == 0）
 * 停下；设备丢失后的清理顺序不对时就是这条路径。
 *
 * 各项在收尾时销毁并清空自己的那一份，cleanup_device 再调一次是空操作。
 */
#define TEST_OBJECT_SETS 5
struct test_objects {
   struct host_buf buf[3];
   VkShaderModule mod;
   VkDescriptorSetLayout dsl;
   VkPipelineLayout layout;
   VkPipeline pipe[2];
   VkDescriptorPool dpool;
   VkQueryPool qpool;
};

static struct test_objects g_obj[TEST_OBJECT_SETS];

static void
destroy_test_objects(struct test_objects *o)
{
   if (g.dev == VK_NULL_HANDLE)
      return;
   if (o->qpool != VK_NULL_HANDLE)
      vkDestroyQueryPool(g.dev, o->qpool, NULL);
   if (o->dpool != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(g.dev, o->dpool, NULL);
   for (int i = 0; i < 2; i++) {
      if (o->pipe[i] != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, o->pipe[i], NULL);
   }
   if (o->layout != VK_NULL_HANDLE)
      vkDestroyPipelineLayout(g.dev, o->layout, NULL);
   if (o->dsl != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(g.dev, o->dsl, NULL);
   if (o->mod != VK_NULL_HANDLE)
      vkDestroyShaderModule(g.dev, o->mod, NULL);
   for (int i = 0; i < 3; i++) {
      struct host_buf *b = &o->buf[i];
      if (b->map != NULL)
         vkUnmapMemory(g.dev, b->mem);
      if (b->buf != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, b->buf, NULL);
      if (b->mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, b->mem, NULL);
   }
   memset(o, 0, sizeof(*o));
}

/* -r 的恢复跳板：fail_vk 收到 DEVICE_LOST 且已 armed、未在恢复中时，
 * cleanup_device 后 longjmp 回 main 里 setjmp 的位置，重运行设备会话 */
static jmp_buf g_recover_jmp;
static int g_recover_armed;

/* 稀疏绑定测试的对象。登记在全局的理由与 struct test_objects 相同：fail_vk 走 cleanup_device，
 * 那里只认全局对象；设备先销毁而图像、信号量还活着时，调试版的驱动对象表会断言。 */
struct sparse_state {
   VkQueue queue;          /* 稀疏绑定队列；与计算队列同族时是该族的第二个队列 */
   VkSemaphore sem;        /* 绑定完成的信号：时间线时带值，否则是二值信号量 */
   int timeline;
   uint64_t sem_value;     /* 时间线信号量最近一次信号的值，也是下一次计算提交等待的值 */
   VkFence bind_fence;     /* 二值信号量路径：等绑定本身完成 */
   VkSemaphore gate;       /* sparse_bind_async 与 sparse_create_during_bind：绑定要等的时间线信号量，由主机信号 */
   VkBuffer side_buf;      /* sparse_create_during_bind：另一线程在绑定等 gate 期间建的稀疏驻留缓冲 */
   int sem_pending;        /* 二值信号量路径：上一次绑定的信号还没有被等走 */
   VkCommandBuffer cmd;    /* 由 g.cpool 分配，随命令池一起释放 */
   struct host_buf stage;  /* 主机可见的暂存缓冲 */
   VkBuffer buf;
   VkDeviceMemory buf_mem;
   uint64_t buf_block;     /* 稀疏缓冲的块大小（内存需求的 alignment），字节 */
   VkImage image;
   VkDeviceMemory img_mem;
};
static struct sparse_state g_sparse;

/* 放掉稀疏缓冲、图像与暂存缓冲；信号量、栅栏与命令缓冲留给下一次绑定 */
static void
sparse_free_resources(void)
{
   if (g.dev == VK_NULL_HANDLE)
      return;
   if (g_sparse.stage.map != NULL)
      vkUnmapMemory(g.dev, g_sparse.stage.mem);
   if (g_sparse.stage.buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, g_sparse.stage.buf, NULL);
   if (g_sparse.stage.mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, g_sparse.stage.mem, NULL);
   if (g_sparse.buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, g_sparse.buf, NULL);
   if (g_sparse.buf_mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, g_sparse.buf_mem, NULL);
   if (g_sparse.side_buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, g_sparse.side_buf, NULL);
   if (g_sparse.image != VK_NULL_HANDLE)
      vkDestroyImage(g.dev, g_sparse.image, NULL);
   if (g_sparse.img_mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, g_sparse.img_mem, NULL);
   memset(&g_sparse.stage, 0, sizeof(g_sparse.stage));
   g_sparse.buf = VK_NULL_HANDLE;
   g_sparse.buf_mem = VK_NULL_HANDLE;
   g_sparse.side_buf = VK_NULL_HANDLE;
   g_sparse.image = VK_NULL_HANDLE;
   g_sparse.img_mem = VK_NULL_HANDLE;
}

/* 设备销毁前放掉稀疏测试的全部对象 */
static void
destroy_sparse(void)
{
   sparse_free_resources();
   if (g.dev != VK_NULL_HANDLE) {
      if (g_sparse.sem != VK_NULL_HANDLE)
         vkDestroySemaphore(g.dev, g_sparse.sem, NULL);
      if (g_sparse.bind_fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g_sparse.bind_fence, NULL);
      if (g_sparse.gate != VK_NULL_HANDLE)
         vkDestroySemaphore(g.dev, g_sparse.gate, NULL);
   }
   memset(&g_sparse, 0, sizeof(g_sparse));
}

/* 设备级清理：销毁设备与全部设备对象（-r 恢复时只做这段，instance/messenger 留着） */
static void destroy_copyind(void); /* -copyind 的缓冲在设备之前放掉，定义在拷贝组一节 */
static void destroy_cond_gfx(void); /* -cond 绘制与清附件项的对象，定义在条件渲染组一节 */

static void
cleanup_device(void)
{
   g_step = "cleanup";
   if (g.dev != VK_NULL_HANDLE) {
      if (vkDeviceWaitIdle != NULL)
         (void)vkDeviceWaitIdle(g.dev); /* DEVICE_LOST 时也要能往下销毁（规范允许） */
      destroy_sparse();
      /* 可选测试的对象要在设备之前销毁，理由见 struct test_objects 的注释 */
      for (int i = 0; i < TEST_OBJECT_SETS; i++)
         destroy_test_objects(&g_obj[i]);
      destroy_copyind(); /* 管线与描述符集已先放掉，拷贝组的缓冲随后销毁 */
      destroy_cond_gfx(); /* -cond 的绘制项：图像、渲染通道、管线与四个缓冲 */
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL); /* 连带释放 command buffer */
      if (g.dpool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool, NULL); /* 连带释放 descriptor set */
      if (g.pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, g.pipe, NULL);
      if (g.layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.layout, NULL);
      if (g.dsl != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl, NULL);
      if (g.shader != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, g.shader, NULL);
      for (int i = 1; i >= 0; i--) {
         if (g.map[i] != NULL)
            vkUnmapMemory(g.dev, g.mem[i]);
         if (g.buf[i] != VK_NULL_HANDLE)
            vkDestroyBuffer(g.dev, g.buf[i], NULL);
         if (g.mem[i] != VK_NULL_HANDLE)
            vkFreeMemory(g.dev, g.mem[i], NULL);
         g.map[i] = NULL;
         g.buf[i] = VK_NULL_HANDLE;
         g.mem[i] = VK_NULL_HANDLE;
      }
      vkDestroyDevice(g.dev, NULL);
   }
   g.fence = VK_NULL_HANDLE;
   g.cpool = VK_NULL_HANDLE;
   for (int i = 0; i < 4; i++)
      g.cmd[i] = VK_NULL_HANDLE;
   g.dpool = VK_NULL_HANDLE;
   g.set = VK_NULL_HANDLE;
   g.pipe = VK_NULL_HANDLE;
   g.layout = VK_NULL_HANDLE;
   g.dsl = VK_NULL_HANDLE;
   g.shader = VK_NULL_HANDLE;
   g.queue = VK_NULL_HANDLE;
   g.dev = VK_NULL_HANDLE;
}

static void
cleanup(void)
{
   cleanup_device();
   if (g.messenger != VK_NULL_HANDLE)
      vkDestroyDebugUtilsMessengerEXT(g.inst, g.messenger, NULL);
   g.messenger = VK_NULL_HANDLE;
   if (g.inst != VK_NULL_HANDLE) {
      probe_umd_report("vk");
      vkDestroyInstance(g.inst, NULL);
   }
   g.inst = VK_NULL_HANDLE; /* 再调一次 cleanup 什么也不做 */
   free(g_cmat_props);
   g_cmat_props = NULL;
   g_cmat_prop_count = 0;
}

static int
finish(int code)
{
   if (g_validate) {
      printf("VALIDATION errors=%u warnings=%u perf=%u\n", g_val_errors, g_val_warnings, g_val_perf);
      if (g_val_errors > 0 && code == EXIT_PASS)
         code = EXIT_VALIDATION; /* 测试全过但层报过 error：非 0 */
   }
   if (g.cond_test || g.longvec_test || g.wgexp_test || g.untyped_test || g.cmat_test || g.copyind_test)
      printf("RESULT pass=%d fail=%d skip=%d exit=%d device=\"%s\"\n", g.pass, g.fail, g.skip, code, g.dev_name);
   else
      printf("RESULT pass=%d fail=%d exit=%d device=\"%s\"\n", g.pass, g.fail, code, g.dev_name);
   fflush(stdout);
   return code;
}

/* 某步 Vulkan 调用失败：打印、清理、退出。-r 且 DEVICE_LOST 且已 armed、未在
 * 恢复中：设备级清理后 longjmp 回 main 重建设备重运行一遍（只重试一次） */
static void
fail_vk(const char *call, VkResult r)
{
   printf(" FAILED\n");
   printf("ERROR: %s -> %s (%d) in step '%s'%s\n", call, vk_result_str(r), (int)r, g_step,
          r == VK_ERROR_DEVICE_LOST ? "  [GPU fault / job timeout / engine reset: check the rk3588gpu driver log]"
                                    : "");
   fflush(stdout);
   if (r == VK_ERROR_DEVICE_LOST && g_recover_armed && !g.recovering) {
      printf("DEVICE_LOST with -r: destroying the device and re-creating it on \"%s\" "
             "(same physical device) for one re-run\n",
             g.dev_name);
      fflush(stdout);
      cleanup_device();
      longjmp(g_recover_jmp, 1);
   }
   const int code = strcmp(g_step, "vkCreateInstance") == 0 ? EXIT_INSTANCE : EXIT_VK_ERROR;
   cleanup();
   exit(finish(code));
}

static void
fail_other(int code, const char *msg)
{
   printf(" FAILED\n");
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
 * 数据与校验
 * ------------------------------------------------------------------------------------------------------------------ */
static uint32_t
in_value(uint32_t i)
{
   /* 每项不同、覆盖高位，乘 3 时会按 2^32 回绕 */
   return (0x9E3779B9u * (i + 1u)) ^ (i << 7);
}

/* GPU 写完、主机读之前 invalidate；主机写完、GPU 读之前 flush。HOST_COHERENT 的内存两者都不做。 */
static void
mapped_range_op(VkDeviceMemory mem, VkMemoryPropertyFlags flags, int invalidate)
{
   if (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
      return;
   VkMappedMemoryRange mr;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = mem;
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(invalidate ? vkInvalidateMappedMemoryRanges(g.dev, 1, &mr) : vkFlushMappedMemoryRanges(g.dev, 1, &mr));
}

static void
flush_range(int which)
{
   if (!g.coherent)
      mapped_range_op(g.mem[which], 0, 0);
}

static void
invalidate_range(int which)
{
   if (!g.coherent)
      mapped_range_op(g.mem[which], 0, 1);
}

typedef uint32_t (*expect_fn)(uint32_t i);

static uint32_t
expect_dispatch(uint32_t i)
{
   return in_value(i) * 3u + i;
}

static uint32_t
expect_fill_copy(uint32_t i)
{
   const uint32_t dst = g.n / 8, src = g.n / 4, cnt = g.n / 2;
   if (i >= dst && i < dst + cnt)
      return in_value(src + (i - dst));
   return FILL_VALUE;
}

/* 校验 out，返回不符个数；打印前 MAX_REPORT 处与哨兵/填充统计 */
static uint32_t
verify(const char *test, expect_fn expect)
{
   const uint32_t *out = g.map[1];
   const uint32_t *in = g.map[0];
   uint32_t bad = 0, sentinel = 0;
   for (uint32_t i = 0; i < g.n; i++) {
      const uint32_t want = expect(i);
      const uint32_t got = out[i];
      if (got == SENTINEL)
         sentinel++;
      if (got != want) {
         if (bad < MAX_REPORT)
            printf("    %s: out[%u] = 0x%08x, want 0x%08x (in 0x%08x)\n", test, i, got, want, in[i]);
         bad++;
      }
   }
   /* in 不该被改（着色器对它 NonWritable，拷贝只读它） */
   uint32_t in_bad = 0;
   for (uint32_t i = 0; i < g.n; i++)
      if (in[i] != in_value(i))
         in_bad++;
   if (bad != 0)
      printf("    %s: %u of %u wrong, %u still hold the sentinel 0x%08x%s\n", test, bad, g.n, sentinel, SENTINEL,
             sentinel == g.n ? " (nothing was written: shader/job did not run, or the CPU mapping does not see GPU writes)"
                             : "");
   if (in_bad != 0)
      printf("    %s: input buffer changed in %u places\n", test, in_bad);
   if (g.verbose)
      printf("    %s: out[0] 0x%08x, out[1] 0x%08x, out[%u] 0x%08x\n", test, out[0], out[1], g.n - 1, out[g.n - 1]);
   return bad + in_bad;
}

/* 提交一个 command buffer 并等 fence；超时 → TIMEOUT，直接结束进程。
 * 等待上限逐项给定：-long 的一项按目标 GPU 时间放大，其余用 -t。
 * wait_sem 非空时这次提交还要等它（稀疏绑定的完成信号，见 -sparse）。 */
static double
submit_and_wait_sem(VkCommandBuffer cmd, const char *test, uint64_t timeout_ns, VkSemaphore wait_sem)
{
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cmd;
   /* 绑定改的是页表，等待点放在所有命令之前：任何阶段都不得先于这批更新开运行 */
   VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkTimelineSemaphoreSubmitInfo tsi;
   uint64_t wait_value = g_sparse.sem_value;
   if (wait_sem != VK_NULL_HANDLE) {
      si.waitSemaphoreCount = 1;
      si.pWaitSemaphores = &wait_sem;
      si.pWaitDstStageMask = &wait_stage;
      if (g_sparse.timeline) {
         memset(&tsi, 0, sizeof(tsi));
         tsi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
         tsi.waitSemaphoreValueCount = 1;
         tsi.pWaitSemaphoreValues = &wait_value;
         si.pNext = &tsi;
      }
   }

   step_begin("vkResetFences");
   VK_TRY(vkResetFences(g.dev, 1, &g.fence));
   step_ok();

   step_begin("vkQueueSubmit");
   const double t0 = now_ms();
   VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
   step_ok();

   step_begin("vkWaitForFences");
   const VkResult r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, timeout_ns);
   const double t1 = now_ms();
   if (r == VK_TIMEOUT) {
      const VkResult st = vkGetFenceStatus(g.dev, g.fence);
      printf(" TIMEOUT\n");
      printf("TIMEOUT: test '%s': fence not signaled after %.0f ms (vkGetFenceStatus -> %s); exiting without cleanup "
             "(the kernel driver must clean up on process exit)\n",
             test, (double)timeout_ns / 1e6, vk_result_str(st));
      g.fail++;
      finish(EXIT_TIMEOUT);
      fflush(stderr);
      TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
      return 0.0; /* 到不了 */
   }
   if (r != VK_SUCCESS)
      fail_vk("vkWaitForFences", r);
   step_ok();
   return t1 - t0;
}

static double
submit_and_wait_ms(VkCommandBuffer cmd, const char *test, uint64_t timeout_ns)
{
   return submit_and_wait_sem(cmd, test, timeout_ns, VK_NULL_HANDLE);
}

static double
submit_and_wait(VkCommandBuffer cmd, const char *test)
{
   return submit_and_wait_ms(cmd, test, g.timeout_ns);
}

static void
report(const char *test, uint32_t bad, double ms)
{
   if (bad == 0) {
      g.pass++;
      printf("TEST %-10s PASS  (%u elements, submit+wait %.3f ms)\n", test, g.n, ms);
   } else {
      g.fail++;
      g.session_fail++; /* -r 判 RECOVERED 只看恢复那一遍 */
      printf("TEST %-10s FAIL  (%u mismatches of %u, submit+wait %.3f ms)\n", test, bad, g.n, ms);
   }
   fflush(stdout);
}

static void
memory_barrier(VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkAccessFlags src_access,
               VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = src_access;
   mb.dstAccessMask = dst_access;
   vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* ------------------------------------------------------------------------------------------------------------------
 * -split 与 -long 两项：各自的缓冲、管线与命令缓冲，运行完即销毁
 * ------------------------------------------------------------------------------------------------------------------ */
static void
host_buf_create_usage(struct host_buf *b, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *what)
{
   memset(b, 0, sizeof(*b));
   b->bytes = bytes;

   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &b->buf));

   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, b->buf, &req);
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   uint32_t mt = UINT32_MAX;
   const VkMemoryPropertyFlags want[2] = {
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
   };
   for (int w = 0; w < 2 && mt == UINT32_MAX; w++)
      for (uint32_t t = 0; t < mp.memoryTypeCount && mt == UINT32_MAX; t++)
         if ((req.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & want[w]) == want[w])
            mt = t;
   if (mt == UINT32_MAX) {
      printf(" FAILED\n");
      printf("ERROR: no HOST_VISIBLE memory type for '%s': %llu bytes, memory type bits 0x%x\n", what,
             (unsigned long long)bytes, req.memoryTypeBits);
      fflush(stdout);
      cleanup();
      exit(finish(EXIT_NO_DEVICE));
   }
   b->flags = mp.memoryTypes[mt].propertyFlags;

   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = mt;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &b->mem));
   VK_TRY(vkBindBufferMemory(g.dev, b->buf, b->mem, 0));
   void *p = NULL;
   VK_TRY(vkMapMemory(g.dev, b->mem, 0, VK_WHOLE_SIZE, 0, &p));
   b->map = (uint32_t *)p;
}

static void
host_buf_create(struct host_buf *b, VkDeviceSize bytes, const char *what)
{
   host_buf_create_usage(b, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, what);
}

static VkShaderModule
create_module(const uint32_t *code, size_t bytes)
{
   VkShaderModuleCreateInfo smci;
   memset(&smci, 0, sizeof(smci));
   smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   smci.codeSize = bytes;
   smci.pCode = code;
   VkShaderModule mod = VK_NULL_HANDLE;
   VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &mod));
   return mod;
}

/* nbuf 个（最多 3 个）STORAGE_BUFFER 的布局与描述符集，绑定号 0..nbuf-1 按 bufs 的顺序 */
static VkDescriptorSetLayout
create_storage_dsl(uint32_t nbuf)
{
   VkDescriptorSetLayoutBinding b[3];
   memset(b, 0, sizeof(b));
   for (uint32_t i = 0; i < nbuf; i++) {
      b[i].binding = i;
      b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   VkDescriptorSetLayoutCreateInfo dlci;
   memset(&dlci, 0, sizeof(dlci));
   dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   dlci.bindingCount = nbuf;
   dlci.pBindings = b;
   VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
   VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &dsl));
   return dsl;
}

static VkDescriptorSet
create_storage_set(VkDescriptorSetLayout dsl, const VkBuffer *bufs, uint32_t nbuf, VkDescriptorPool *pool_out)
{
   VkDescriptorPoolSize ps;
   ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   ps.descriptorCount = nbuf;
   VkDescriptorPoolCreateInfo dpci;
   memset(&dpci, 0, sizeof(dpci));
   dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpci.maxSets = 1;
   dpci.poolSizeCount = 1;
   dpci.pPoolSizes = &ps;
   VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, pool_out));

   VkDescriptorSetAllocateInfo dsai;
   memset(&dsai, 0, sizeof(dsai));
   dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   dsai.descriptorPool = *pool_out;
   dsai.descriptorSetCount = 1;
   dsai.pSetLayouts = &dsl;
   VkDescriptorSet set = VK_NULL_HANDLE;
   VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &set));

   VkDescriptorBufferInfo bi[3];
   VkWriteDescriptorSet wr[3];
   memset(wr, 0, sizeof(wr));
   for (uint32_t i = 0; i < nbuf; i++) {
      bi[i].buffer = bufs[i];
      bi[i].offset = 0;
      bi[i].range = VK_WHOLE_SIZE;
      wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wr[i].dstSet = set;
      wr[i].dstBinding = i;
      wr[i].descriptorCount = 1;
      wr[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      wr[i].pBufferInfo = &bi[i];
   }
   vkUpdateDescriptorSets(g.dev, nbuf, wr, 0, NULL);
   return set;
}

static VkPipeline
create_compute_pipe(VkShaderModule mod, VkPipelineLayout layout, VkPipelineCreateFlags flags,
                    const VkSpecializationInfo *spec)
{
   VkComputePipelineCreateInfo cpci;
   memset(&cpci, 0, sizeof(cpci));
   cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   cpci.flags = flags;
   cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   cpci.stage.module = mod;
   cpci.stage.pName = "main";
   cpci.stage.pSpecializationInfo = spec;
   cpci.layout = layout;
   cpci.basePipelineIndex = -1;
   VkPipeline pipe = VK_NULL_HANDLE;
   VK_TRY(vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &cpci, NULL, &pipe));
   return pipe;
}

/* x → a·x + c（模 2^32）迭代 n 次的闭式：(A, C) 使结果等于 A·x + C。
 * 按二进制幂复合，n 次迭代在 log2(n) 步内算完，主机不必逐次迭代。 */
static void
affine_pow(uint32_t a, uint32_t c, uint32_t n, uint32_t *out_a, uint32_t *out_c)
{
   uint32_t ra = 1u, rc = 0u; /* 恒等映射 */
   uint32_t ba = a, bc = c;
   while (n != 0) {
      if (n & 1u) {
         rc = ba * rc + bc;
         ra = ra * ba;
      }
      bc = ba * bc + bc;
      ba = ba * ba;
      n >>= 1;
   }
   *out_a = ra;
   *out_c = rc;
}

/* 驱动把一次直接派发拆成多片时，片与片之间按线性序给出基工作组与尺寸；应用看到的工作组号含基工作组、
 * 组数是应用的组数、全局调用号与工作组号一致，每个工作组仍恰好执行一组线程。这一项逐项核对这四条，
 * 并核对 1221 个工作组各自的计数器。 */
static void
test_split(void)
{
   enum { REL_X = 37, REL_Y = 11, REL_Z = 3, LOC_X = 8, LOC_Y = 4, LOC_Z = 2, LOC = LOC_X * LOC_Y * LOC_Z };
   enum { BASE_X = 5, BASE_Y = 3, BASE_Z = 1 };
   const uint32_t wgs[3] = {REL_X, REL_Y, REL_Z};
   const uint32_t base[3] = {BASE_X, BASE_Y, BASE_Z};
   const uint32_t nwg = REL_X * REL_Y * REL_Z;
   const uint32_t nrec = nwg * LOC;

   printf("-- test split: vkCmdDispatchBase base (%u,%u,%u), %ux%ux%u workgroups of %ux%ux%u threads\n", base[0],
          base[1], base[2], wgs[0], wgs[1], wgs[2], LOC_X, LOC_Y, LOC_Z);

   step_begin("split: buffers");
   struct host_buf *rec = &g_obj[0].buf[0], *cnt = &g_obj[0].buf[1];
   host_buf_create(rec, (VkDeviceSize)nrec * 9u * 4u, "split records");
   host_buf_create(cnt, (VkDeviceSize)(nwg + 1u) * 4u, "split counters");
   for (uint32_t i = 0; i < nrec * 9u; i++)
      rec->map[i] = SENTINEL;
   memset(cnt->map, 0, (size_t)(nwg + 1u) * 4u);
   mapped_range_op(rec->mem, rec->flags, 0);
   mapped_range_op(cnt->mem, cnt->flags, 0);
   step_ok();

   step_begin("split: pipeline");
   VkShaderModule mod = create_module(vkcompute_split_spv, sizeof(vkcompute_split_spv));
   g_obj[0].mod = mod;
   VkDescriptorSetLayout dsl = create_storage_dsl(2);
   g_obj[0].dsl = dsl;
   VkPipelineLayout layout;
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &layout));
   }
   g_obj[0].layout = layout;
   VkPipeline pipe =
      create_compute_pipe(mod, layout, VK_PIPELINE_CREATE_DISPATCH_BASE_BIT, NULL);
   g_obj[0].pipe[0] = pipe;
   const VkBuffer bufs[2] = {rec->buf, cnt->buf};
   VkDescriptorPool dpool = VK_NULL_HANDLE;
   VkDescriptorSet set = create_storage_set(dsl, bufs, 2, &dpool);
   g_obj[0].dpool = dpool;
   step_ok();

   step_begin("split: record + submit");
   VkCommandBuffer cmd = g.cmd[2];
   VkCommandBufferBeginInfo cbbi;
   memset(&cbbi, 0, sizeof(cbbi));
   cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &cbbi));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
   vkCmdDispatchBase(cmd, base[0], base[1], base[2], wgs[0], wgs[1], wgs[2]);
   memory_barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   step_ok();
   const double ms = submit_and_wait(cmd, "split");

   g_step = "split: verify";
   mapped_range_op(rec->mem, rec->flags, 1);
   mapped_range_op(cnt->mem, cnt->flags, 1);
   uint32_t bad = 0;
   for (uint32_t w = 0; w < nwg; w++) {
      const uint32_t rel[3] = {w % REL_X, (w / REL_X) % REL_Y, w / (REL_X * REL_Y)};
      const uint32_t want_wg[3] = {rel[0] + base[0], rel[1] + base[1], rel[2] + base[2]};
      for (uint32_t l = 0; l < LOC; l++) {
         const uint32_t li[3] = {l % LOC_X, (l / LOC_X) % LOC_Y, l / (LOC_X * LOC_Y)};
         const uint32_t want_gid[3] = {want_wg[0] * LOC_X + li[0], want_wg[1] * LOC_Y + li[1],
                                       want_wg[2] * LOC_Z + li[2]};
         const uint32_t want[9] = {want_wg[0], want_wg[1], want_wg[2], wgs[0], wgs[1], wgs[2],
                                   want_gid[0], want_gid[1], want_gid[2]};
         const uint32_t *r = &rec->map[(w * LOC + l) * 9u];
         for (int k = 0; k < 9; k++) {
            if (r[k] == want[k])
               continue;
            if (bad < MAX_REPORT)
               printf("    split: wg_lin %u local %u: got wg (%u,%u,%u) numwg (%u,%u,%u) gid (%u,%u,%u), want "
                      "wg (%u,%u,%u) numwg (%u,%u,%u) gid (%u,%u,%u)\n",
                      w, l, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], want[0], want[1], want[2],
                      want[3], want[4], want[5], want[6], want[7], want[8]);
            bad++;
            break;
         }
      }
   }
   for (uint32_t w = 0; w < nwg; w++) {
      if (cnt->map[w] == LOC)
         continue;
      if (bad < MAX_REPORT)
         printf("    split: workgroup %u counter is %u, want %u\n", w, cnt->map[w], LOC);
      bad++;
   }
   if (cnt->map[nwg] != 0) {
      printf("    split: %u invocations saw a workgroup id without the base workgroup (%u,%u,%u): the driver did "
             "not add the base workgroup to gl_WorkGroupID\n",
             cnt->map[nwg], base[0], base[1], base[2]);
      bad += cnt->map[nwg];
   }
   if (bad == 0) {
      g.pass++;
      printf("TEST %-10s PASS  (%u invocations in %u workgroups, submit+wait %.3f ms)\n", "split", nrec, nwg, ms);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %-10s FAIL  (%u mismatches of %u invocations + %u counters, submit+wait %.3f ms)\n", "split", bad,
             nrec, nwg, ms);
   }
   fflush(stdout);

   step_begin("split: destroy");
   destroy_test_objects(&g_obj[0]);
   step_ok();
}

/* 时间戳查询取回这一个命令缓冲的 GPU 毫秒；返回负值表示查询失败。 */
static double
query_gpu_ms(VkQueryPool qpool)
{
   uint64_t ts[2] = {0, 0};
   if (vkGetQueryPoolResults(g.dev, qpool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                             VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) != VK_SUCCESS)
      return -1.0;
   return (double)((ts[1] - ts[0]) & g.ts_mask) * g.ts_period_ns / 1e6;
}

/* 记录一次 long 派发：首尾两个时间戳夹住派发本身。 */
static void
long_record(VkCommandBuffer cmd, VkPipeline pipe, VkPipelineLayout layout, VkDescriptorSet set, VkQueryPool qpool,
            uint32_t iters, uint32_t wgs)
{
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   vkCmdResetQueryPool(cmd, qpool, 0, 2);
   vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qpool, 0);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
   const uint32_t pc[4] = {iters, 0u, 0u, 0u};
   vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), pc);
   vkCmdDispatch(cmd, wgs, 1, 1);
   vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qpool, 1);
   memory_barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
}

/* 长计算派发：先用工作组大小取特化常量 32 的变体在同样的调用数上计时，据此定迭代次数；再用工作组大小 64
 * 的变体正式运行两次（第二次之前重置命令缓冲重新录制，驱动在重置时学到了速率），每次用时间戳查询量 GPU 毫秒，
 * 结果与仿射变换的闭式逐项核对。最后一轮够长（wg_ms 不小于目标的 0.75 倍）才算通过，否则测试本身没有测到长派发；
 * 落点偏短时按实测倍率加迭代重跑，最多 LONG_ATTEMPTS 轮，判据只取最后一轮。
 * 校准与正式派发的调用数相同：GPU 的吞吐随同时运行的线程数变化，线程数不同时按时间换算会偏出好几倍，
 * 换算时按 1 / CAL_RATIO 补上这一偏差（开发板实测 0.40，落点是目标的 81%）。 */
static void
test_long(void)
{
   enum { CAL_LOC = 32, RUN_WGS = 1024, RUN_LOC = 64, LONG_ATTEMPTS = 3 };
   /* 校准折算的倍数取 1 / CAL_RATIO。CAL_RATIO 是开发板实测的 gpu_ms / 目标：四次运行
    * 0.406、0.402、0.403、0.390，取均值 0.40。乘 1.25 的余量会被校准的偏差抵掉，
    * 实际只有目标的一小半。
    *
    * 迭代数取校准值的 1.25 / 0.40 = 2.0 倍，同一条命令的
    * 落点是 3251 ms（目标的 81%），对 0.75 倍的判据留 8.4%。四次运行的比值散布约 ±2%，余量
    * 是散布的四倍，够用。
    *
    * 要让落点正好是目标（余量 33%），该除的是"按校准折算、不加任何余量"时的落点 0.325
    * （= 0.40 / 1.25，即乘 1.25 得 0.406）；本程序不取，仍以板上实测的
    * 0.40 为准。 */
   static const double CAL_RATIO = 0.40;
   /* -long-wgs 把正式派发的工作组数改小（缺省 1024）：目标时间摊到更少的工作组上，单个工作组就跑到秒级。
    * 缺省档测的是“一次派发有多长”，这一档测的是“一个工作组有多长”，两者对抢占不是一回事：挂起请求要等在跑的
    * 工作组结束才确认，工作组只有几十毫秒时确认也就几十毫秒（板上实测 41～255 ms），900 ms 的回报期限永远不到；
    * 单个工作组跑到秒级时确认才会被推到期限上。 */
   const uint32_t run_wgs = g.long_wgs != 0 ? g.long_wgs : (uint32_t)RUN_WGS;
   const uint32_t n = run_wgs * RUN_LOC;
   const uint32_t cal_wgs = n / CAL_LOC; /* 调用数与正式派发相同 */
   const uint32_t long_ms = g.long_ms != 0 ? g.long_ms : (strstr(g.dev_name, "Mali") != NULL ? 4000u : 300u);
   const uint64_t long_ns = (uint64_t)long_ms * 1000000ull;

   printf("-- test long: %u workgroups of %u threads, target %u ms (%s)\n", run_wgs, RUN_LOC, long_ms,
          g.long_ms != 0 ? "-long-ms" : (strstr(g.dev_name, "Mali") != NULL ? "Mali device" : "not a Mali device"));

   if (g.ts_bits == 0 || g.ts_period_ns <= 0.0) {
      g.fail++;
      g.session_fail++;
      printf("TEST %-10s FAIL  (the queue family reports timestampValidBits %u and timestampPeriod %.3f ns: GPU "
             "time cannot be measured, so the length of this test cannot be checked)\n",
             "long", g.ts_bits, g.ts_period_ns);
      fflush(stdout);
      return;
   }

   step_begin("long: buffers + pipelines");
   struct host_buf *out = &g_obj[1].buf[0];
   host_buf_create(out, (VkDeviceSize)n * 4u, "long results");

   VkShaderModule mod = create_module(vkcompute_long_spv, sizeof(vkcompute_long_spv));
   g_obj[1].mod = mod;
   VkDescriptorSetLayout dsl = create_storage_dsl(1);
   g_obj[1].dsl = dsl;
   VkPipelineLayout layout;
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &dsl;
      VkPushConstantRange pcr;
      memset(&pcr, 0, sizeof(pcr));
      pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
      pcr.offset = 0;
      pcr.size = 16u;
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pcr;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &layout));
   }
   g_obj[1].layout = layout;
   /* 两个变体的本地大小不同，编译出的二进制也不同：驱动按二进制记的实测速率不会互串 */
   uint32_t cal_local = CAL_LOC, run_local = RUN_LOC;
   const VkSpecializationMapEntry cal_me = {0, 0, sizeof(uint32_t)};
   const VkSpecializationMapEntry run_me = {0, 0, sizeof(uint32_t)};
   const VkSpecializationInfo cal_spec = {1, &cal_me, sizeof(uint32_t), &cal_local};
   const VkSpecializationInfo run_spec = {1, &run_me, sizeof(uint32_t), &run_local};
   VkPipeline cal_pipe = create_compute_pipe(mod, layout, 0, &cal_spec);
   g_obj[1].pipe[0] = cal_pipe;
   VkPipeline run_pipe = create_compute_pipe(mod, layout, 0, &run_spec);
   g_obj[1].pipe[1] = run_pipe;
   VkDescriptorPool dpool = VK_NULL_HANDLE;
   VkDescriptorSet set = create_storage_set(dsl, &out->buf, 1, &dpool);
   g_obj[1].dpool = dpool;

   VkQueryPool qpool = VK_NULL_HANDLE;
   {
      VkQueryPoolCreateInfo qpci;
      memset(&qpci, 0, sizeof(qpci));
      qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
      qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qpci.queryCount = 2;
      VK_TRY(vkCreateQueryPool(g.dev, &qpci, NULL, &qpool));
   }
   g_obj[1].qpool = qpool;
   step_ok();

   /* 校准：量出来的时间不足 0.5 ms 时，固定的提交与收尾开销占比太大，把迭代次数乘 4 再量一遍 */
   const VkCommandBuffer cmd = g.cmd[3];
   uint32_t cal_iters = 1024;
   double cal_ms = -1.0;
   for (int attempt = 1; attempt <= 6 && g.long_iters == 0; attempt++) {
      step_begin("long: calibration");
      long_record(cmd, cal_pipe, layout, set, qpool, cal_iters, cal_wgs);
      (void)submit_and_wait_ms(cmd, "long calibration", (uint64_t)g.timeout_ns);
      cal_ms = query_gpu_ms(qpool);
      step_ok();
      printf("  calibration attempt %d: %u workgroups of %u threads x %u iterations -> %.3f ms\n", attempt, cal_wgs,
             CAL_LOC, cal_iters, cal_ms);
      fflush(stdout);
      if (cal_ms >= 0.5)
         break;
      cal_iters *= 4;
   }
   if (g.long_iters == 0 && cal_ms <= 0.0) {
      g.fail++;
      g.session_fail++;
      printf("TEST %-10s FAIL  (the timestamps around the calibration dispatch returned %.3f ms)\n", "long", cal_ms);
      fflush(stdout);
      destroy_test_objects(&g_obj[1]);
      return;
   }

   /* 时间与迭代次数成正比，但不与校准量出的时间成正比：校准用 32 线程的变体、2048 个工作组，正式派发
    * 用 64 线程的变体、1024 个工作组，同样的调用数下每调用的耗时不同。开发板实测：乘 1.25 时，目标 4000 ms
    * 两次只有 1625、1606 ms，目标 9000 ms 两次 3629、3514 ms，1.25 的余量被校准的偏差抵掉、只剩目标的 0.40。
    * 除以 0.40 后迭代数是乘 1.25 时的 2.0 倍：目标 4000 ms 落到 3251 ms（目标的 81%，判据 0.75
    * 倍，余量 8.4%），目标 9000 ms 落到 7258 ms。
    *
    * 校准刻意用另一个变体：同一个二进制先测过一遍时，驱动会把它的速率当成已知，长派发第一次运行时
    * 就不再按"没有实测值"拆片（见 docs/vulkan/commands/compute/design.md）。
    *
    * -long-iters <n> 直接给迭代次数、跳过校准与下面这条折算：调用方要的是"n 次迭代就是一个工作组跑 X ms"，
    * X 由它在无争用的单独一轮里量出来（板上实测 3 个进程并发时，校准与正式派发都夹在别人的时间片里，
    * 第 3 个进程算出 1030 次迭代，正式派发两次量到 989.670 与 0.126 ms——同一份工作，两个数量级）。 */
   double iters_d = (g.long_iters != 0) ? (double)g.long_iters
                                        : (double)cal_iters * ((double)long_ms / cal_ms) / CAL_RATIO;
   if (iters_d < 1.0)
      iters_d = 1.0;
   if (iters_d > 2.0e9) {
      printf("  %.0f iterations would be needed for %u ms; capping at 2000000000 (this run will be shorter than "
             "the target)\n",
             iters_d, long_ms);
      iters_d = 2.0e9;
   }
   uint32_t iters = (uint32_t)iters_d;
   uint32_t ca, cc;
   affine_pow(1664525u, 1013904223u, iters, &ca, &cc);

   /* 落点偏短时按实测倍率加迭代再跑，最多 LONG_ATTEMPTS 轮，判据只取最后一轮：校准被争用拉长（量到的时长
    * 里算进了别的进程的时间片）时迭代次数会算少，一轮就能补回来。指定了 -long-iters 时不重试——长度由调用方
    * 在无争用的单独一轮里证过，这里只核对结果。 */
   uint32_t bad = 0;
   int short_run = 0;
   double wg_ms = 0.0;                                /* 最后一轮的 wg_ms：wgs = 1 时它是那个工作组自己的跨度 */
   for (int try_no = 1; try_no <= LONG_ATTEMPTS; try_no++) {
      short_run = 0;
      for (int run = 1; run <= 2; run++) {
         /* 每轮提交前把结果刷回哨兵值：第二次运行若只执行了一部分（拆片时漏掉某一片），未执行的位置会保留第一次写对
          * 的值，不重置就仍能通过核对。 */
         for (uint32_t i = 0; i < n; i++)
            out->map[i] = SENTINEL;
         mapped_range_op(out->mem, out->flags, 0);
         step_begin("long: record + submit");
         long_record(cmd, run_pipe, layout, set, qpool, iters, run_wgs);
         (void)submit_and_wait_ms(cmd, run == 1 ? "long run 1" : "long run 2",
                                  (uint64_t)g.timeout_ns > 4 * long_ns ? (uint64_t)g.timeout_ns : 4 * long_ns);
         wg_ms = query_gpu_ms(qpool);
         step_ok();

         g_step = "long: verify";
         mapped_range_op(out->mem, out->flags, 1);
         uint32_t run_bad = 0;
         for (uint32_t i = 0; i < n; i++) {
            const uint32_t want = ca * i + cc;
            if (out->map[i] == want)
               continue;
            if (run_bad < MAX_REPORT)
               printf("    long run %d: out[%u] = 0x%08x, want 0x%08x (seed 0x%08x, %u iterations)\n", run, i,
                      out->map[i], want, i, iters);
            run_bad++;
         }
         bad += run_bad;
         const int long_enough = wg_ms >= 0.75 * (double)long_ms;
         short_run = long_enough ? 0 : 1;      /* 判据只看最后一轮：本轮之前的短轮由重跑抵掉 */
         printf("TEST long attempt=%d run=%d iters=%u wgs=%u wg_ms=%.3f gpu_ms=%.3f %s\n", try_no, run, iters, run_wgs,
                wg_ms, wg_ms, run_bad == 0 && (long_enough || g.long_iters != 0) ? "PASS" : "FAIL");
         fflush(stdout);
      }
      if (g.long_iters != 0 || short_run == 0 || try_no == LONG_ATTEMPTS || wg_ms <= 0.0)
         break;
      {
         /* 一轮最多乘 8：争用下量到的跨度本来就被放大，乘得更多会过冲；不够长的不动（0.75 那条线不来回摆）。 */
         double scale = (double)long_ms / wg_ms;
         if (scale > 8.0)
            scale = 8.0;
         if (scale < 1.25)
            break;
         double next = (double)iters * scale;
         if (next > 2.0e9)
            next = 2.0e9;
         if ((uint32_t)next == iters)
            break;
         printf("  the last run spanned %.3f ms of %u ms%s: %u iterations instead of %u, run %d of %d\n", wg_ms, long_ms,
                run_wgs == 1 ? " (one workgroup)" : " (the whole dispatch, which only bounds one workgroup)",
                (uint32_t)next, iters, try_no + 1, LONG_ATTEMPTS);
         fflush(stdout);
         iters = (uint32_t)next;
         affine_pow(1664525u, 1013904223u, iters, &ca, &cc);
         bad = 0;                                     /* 判据只取最后一轮 */
      }
   }

   if (bad == 0 && (short_run == 0 || g.long_iters != 0)) {
      g.pass++;
      printf("TEST %-10s PASS  (%u invocations, %u iterations, wgs %u, last run wg_ms %.3f ms, target %u ms%s)\n",
             "long", n, iters, run_wgs, wg_ms, long_ms,
             g.long_iters != 0 ? ", iterations given by -long-iters: the length is not judged here" : "");
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %-10s FAIL  (%u mismatches, %d run(s) shorter than 0.75 x %u ms, iterations %u, wgs %u, wg_ms "
             "%.3f ms)\n",
             "long", bad, short_run, long_ms, iters, run_wgs, wg_ms);
   }
   fflush(stdout);

   step_begin("long: destroy");
   destroy_test_objects(&g_obj[1]);
   step_ok();
}

/* ------------------------------------------------------------------------------------------------------------------
 * -cond：谓词控制的派发、区间内不受影响的填充与次级命令缓冲继承
 * ------------------------------------------------------------------------------------------------------------------ */
/* 跳过的一项：-cond 与 -longvec 共用，计入 RESULT 行的 skip= */
static void
report_skip(const char *test, const char *reason)
{
   g.skip++;
   printf("TEST %s SKIP reason=%s\n", test, reason);
   fflush(stdout);
}

/* 在创建逻辑设备前查询扩展与功能；只有两项都支持时才把功能结构链入 VkDeviceCreateInfo。 */
static void
query_cond_caps(VkPhysicalDeviceConditionalRenderingFeaturesEXT *features)
{
   memset(features, 0, sizeof(*features));
   features->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT;
   if (!g.cond_test)
      return;

   vkEnumerateDeviceExtensionProperties = (PFN_vkEnumerateDeviceExtensionProperties)vkGetInstanceProcAddr(
      g.inst, "vkEnumerateDeviceExtensionProperties");
   if (vkEnumerateDeviceExtensionProperties == NULL)
      fail_other(EXIT_VK_ERROR, "missing vkEnumerateDeviceExtensionProperties for -cond");

   uint32_t count = 0;
   VK_TRY(vkEnumerateDeviceExtensionProperties(g.pd, NULL, &count, NULL));
   VkExtensionProperties *exts = NULL;
   if (count != 0) {
      exts = (VkExtensionProperties *)calloc(count, sizeof(*exts));
      if (exts == NULL)
         fail_other(EXIT_VK_ERROR, "host allocation failed while querying -cond device extensions");
   }
   const VkResult r = vkEnumerateDeviceExtensionProperties(g.pd, NULL, &count, exts);
   if (r != VK_SUCCESS && r != VK_INCOMPLETE)
      fail_vk("vkEnumerateDeviceExtensionProperties", r);
   for (uint32_t i = 0; i < count; i++)
      g.cond_ext |= strcmp(exts[i].extensionName, VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME) == 0;
   free(exts);
   if (!g.cond_ext)
      return;

   vkGetPhysicalDeviceFeatures2 =
      (PFN_vkGetPhysicalDeviceFeatures2)vkGetInstanceProcAddr(g.inst, "vkGetPhysicalDeviceFeatures2");
   if (vkGetPhysicalDeviceFeatures2 == NULL)
      fail_other(EXIT_VK_ERROR, "missing Vulkan 1.1 vkGetPhysicalDeviceFeatures2 for -cond");
   VkPhysicalDeviceFeatures2 f2;
   memset(&f2, 0, sizeof(f2));
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = features;
   vkGetPhysicalDeviceFeatures2(g.pd, &f2);
   g.cond_feature = features->conditionalRendering != 0;
   g.cond_inherited = features->inheritedConditionalRendering != 0;

   /* cond.11～26 的绘制与清附件项另要两件事：所选队列族有 GRAPHICS 位，以及 R8G8B8A8_UNORM 能作颜色附件
    * 兼拷贝源。缺任一项时那 16 项各记 SKIP，前面的十项（派发与填充）照常运行。 */
   g.cond_gfx = 0;
   g.cond_gfx_skip = NULL;
   VkFormatProperties fp;
   memset(&fp, 0, sizeof(fp));
   vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_R8G8B8A8_UNORM, &fp);
   const VkFormatFeatureFlags want = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
   if ((g.qflags & VK_QUEUE_GRAPHICS_BIT) == 0) {
      g.cond_gfx_skip = "graphics queue";
   } else if ((fp.optimalTilingFeatures & want) != want) {
      g.cond_gfx_skip = "R8G8B8A8_UNORM COLOR_ATTACHMENT|TRANSFER_SRC";
   } else {
      g.cond_gfx = 1;
   }
}

static uint32_t
expect_cond_sentinel(uint32_t i)
{
   (void)i;
   return SENTINEL;
}

static uint32_t
expect_cond_fill(uint32_t i)
{
   (void)i;
   return FILL_VALUE;
}

enum cond_command {
   COND_DIRECT,
   COND_INDIRECT,
   COND_BASE,
   COND_FILL,
   COND_FILL_PREDICATE,
   COND_SECONDARY,
};

static void
cond_bind_dispatch(VkCommandBuffer cmd)
{
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_obj[2].pipe[0]);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.layout, 0, 1, &g.set, 0, NULL);
}

static void
cond_run(uint32_t item, enum cond_command kind, uint32_t predicate, VkDeviceSize predicate_offset, int inverted,
         expect_fn expect, const char *expect_name)
{
   struct host_buf *pred = &g_obj[2].buf[0];
   struct host_buf *indirect = &g_obj[2].buf[1];

   /* 非目标位置不取零，避免驱动错误地读取别的偏移时碰巧得到相同结果。 */
   pred->map[0] = 0xFFFFFFFFu;
   pred->map[1] = 0xFFFFFFFFu;
   pred->map[2] = 0u;
   pred->map[3] = 1u;
   pred->map[predicate_offset / 4u] = predicate;
   for (uint32_t i = 0; i < g.n; i++)
      g.map[1][i] = SENTINEL;
   mapped_range_op(pred->mem, pred->flags, 0);
   flush_range(1);
   if (kind == COND_INDIRECT) {
      indirect->map[0] = g.n / LOCAL_SIZE;
      indirect->map[1] = 1u;
      indirect->map[2] = 1u;
      mapped_range_op(indirect->mem, indirect->flags, 0);
   }

   VkCommandBuffer secondary = VK_NULL_HANDLE;
   if (kind == COND_SECONDARY) {
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
      cbai.commandBufferCount = 1;
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, &secondary));

      VkCommandBufferInheritanceConditionalRenderingInfoEXT inherit_cond;
      memset(&inherit_cond, 0, sizeof(inherit_cond));
      inherit_cond.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_CONDITIONAL_RENDERING_INFO_EXT;
      inherit_cond.conditionalRenderingEnable = VK_TRUE;
      VkCommandBufferInheritanceInfo inherit;
      memset(&inherit, 0, sizeof(inherit));
      inherit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
      inherit.pNext = &inherit_cond;
      VkCommandBufferBeginInfo bi;
      memset(&bi, 0, sizeof(bi));
      bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      bi.pInheritanceInfo = &inherit;
      VK_TRY(vkBeginCommandBuffer(secondary, &bi));
      cond_bind_dispatch(secondary);
      vkCmdDispatch(secondary, g.n / LOCAL_SIZE, 1, 1);
      VK_TRY(vkEndCommandBuffer(secondary));
   }

   char name[16];
   snprintf(name, sizeof(name), "cond.%u", item);
   step_begin("cond: reset + record");
   VkCommandBuffer cmd = g.cmd[0];
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));

   if (kind == COND_FILL_PREDICATE) {
      /* 区间开始前由传输命令写入零谓词；屏障覆盖随后条件渲染阶段的 32 位读取。 */
      vkCmdFillBuffer(cmd, pred->buf, 0, 4, 0);
      memory_barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_CONDITIONAL_RENDERING_BIT_EXT, VK_ACCESS_CONDITIONAL_RENDERING_READ_BIT_EXT);
   }
   if (kind != COND_FILL && kind != COND_SECONDARY)
      cond_bind_dispatch(cmd);

   VkConditionalRenderingBeginInfoEXT begin;
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT;
   begin.buffer = pred->buf;
   begin.offset = predicate_offset;
   begin.flags = inverted ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0;
   vkCmdBeginConditionalRenderingEXT(cmd, &begin);
   switch (kind) {
   case COND_DIRECT:
   case COND_FILL_PREDICATE:
      vkCmdDispatch(cmd, g.n / LOCAL_SIZE, 1, 1);
      break;
   case COND_INDIRECT:
      vkCmdDispatchIndirect(cmd, indirect->buf, 0);
      break;
   case COND_BASE:
      vkCmdDispatchBase(cmd, 1, 0, 0, g.n / LOCAL_SIZE, 1, 1);
      break;
   case COND_FILL:
      vkCmdFillBuffer(cmd, g.buf[1], 0, VK_WHOLE_SIZE, FILL_VALUE);
      break;
   case COND_SECONDARY:
      vkCmdExecuteCommands(cmd, 1, &secondary);
      break;
   }
   vkCmdEndConditionalRenderingEXT(cmd);
   memory_barrier(cmd, kind == COND_FILL ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  kind == COND_FILL ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   step_ok();

   (void)submit_and_wait(cmd, name);
   g_step = "cond: verify";
   invalidate_range(1);
   uint32_t bad = 0, bad_index = 0, bad_got = 0, bad_want = 0;
   for (uint32_t i = 0; i < g.n; i++) {
      const uint32_t want = expect(i);
      const uint32_t got = g.map[1][i];
      if (got == want)
         continue;
      if (bad == 0) {
         bad_index = i;
         bad_got = got;
         bad_want = want;
      }
      bad++;
   }
   if (bad == 0) {
      g.pass++;
      printf("TEST %s PASS\n", name);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %s FAIL expected=%s expected_out[0]=0x%08x out[0]=0x%08x mismatches=%u "
             "first_bad=out[%u] got=0x%08x want=0x%08x\n",
             name, expect_name, expect(0), g.map[1][0], bad, bad_index, bad_got, bad_want);
   }
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * -cond 的绘制与清附件项（cond.11～26）：离屏图像 + 图形管线，读回逐像素核对
 * ------------------------------------------------------------------------------------------------------------------ */
/* 图像与视口都是 64×64：NDC 的 ±0.25、±0.5 落在整数像素边界上（24、40、16、48），像素中心不会压在三角形的边上，
 * 覆盖与否不用留容差带。两个矩形：外框 O 是像素 [16,48)×[16,48)，内框 I 是 [24,40)×[16,40)。先画 O 再画 I，
 * 读回里 I 是绿、O 的其余部分是蓝：既核覆盖的像素数，也核后画的盖住先画的。 */
#define COND_GFX_DIM 64u
#define COND_GFX_BYTES (COND_GFX_DIM * COND_GFX_DIM * 4u)
#define COND_GFX_O0 16u
#define COND_GFX_O1 48u
#define COND_GFX_IX0 24u
#define COND_GFX_IX1 40u
#define COND_GFX_IY0 16u
#define COND_GFX_IY1 40u
#define COND_GFX_FIRST_ITEM 11u
#define COND_GFX_LAST_ITEM 26u

/* 读回里允许出现的四种像素：清屏色、先画的蓝、后画的绿、清附件项的品红 */
enum cond_px { COND_PX_BG, COND_PX_BLUE, COND_PX_GREEN, COND_PX_MAGENTA, COND_PX_COUNT };

static const uint8_t g_cgfx_rgba[COND_PX_COUNT][4] = {
   {64, 128, 191, 255}, /* 清屏色 (0.25, 0.5, 0.75, 1) 的 UNORM 取值 */
   {0, 0, 255, 255},    /* O：蓝 */
   {0, 255, 0, 255},    /* I：绿 */
   {255, 0, 255, 255},  /* 清附件项清的 I：品红 */
};
static const char *const g_cgfx_px_name[COND_PX_COUNT] = {"background", "blue", "green", "magenta"};

enum cond_gfx_kind { COND_GFX_DRAW, COND_GFX_DRAW_INDEXED, COND_GFX_DRAW_INDIRECT, COND_GFX_CLEAR_ATTACH };

/* 登记在全局的理由与 sparse_state 相同：fail_vk 走 cleanup_device，那里只认全局对象。 */
struct cond_gfx_state {
   VkImage image;
   VkDeviceMemory mem;
   VkImageView view;
   VkRenderPass rp;
   VkFramebuffer fb;
   VkShaderModule vs;
   VkShaderModule fs;
   VkPipelineLayout layout;
   VkPipeline pipe;
   struct host_buf readback; /* 读回的像素，COND_GFX_BYTES 字节 */
   struct host_buf vbo;      /* 12 个顶点：O 的 6 个、I 的 6 个，每个 (x, y, 0) */
   struct host_buf ibo;      /* 12 个 uint16 索引 0..11 */
   struct host_buf ind;      /* 两条 VkDrawIndirectCommand */
};
static struct cond_gfx_state g_cgfx;

static void
host_buf_destroy(struct host_buf *b)
{
   if (g.dev != VK_NULL_HANDLE) {
      if (b->map != NULL)
         vkUnmapMemory(g.dev, b->mem);
      if (b->buf != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, b->buf, NULL);
      if (b->mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, b->mem, NULL);
   }
   memset(b, 0, sizeof(*b));
}

/* 收尾时调用一次，cleanup_device 再调是空操作 */
static void
destroy_cond_gfx(void)
{
   host_buf_destroy(&g_cgfx.readback);
   host_buf_destroy(&g_cgfx.ind);
   host_buf_destroy(&g_cgfx.ibo);
   host_buf_destroy(&g_cgfx.vbo);
   if (g.dev != VK_NULL_HANDLE) {
      if (g_cgfx.pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, g_cgfx.pipe, NULL);
      if (g_cgfx.layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g_cgfx.layout, NULL);
      if (g_cgfx.fs != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, g_cgfx.fs, NULL);
      if (g_cgfx.vs != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, g_cgfx.vs, NULL);
      if (g_cgfx.fb != VK_NULL_HANDLE)
         vkDestroyFramebuffer(g.dev, g_cgfx.fb, NULL);
      if (g_cgfx.rp != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, g_cgfx.rp, NULL);
      if (g_cgfx.view != VK_NULL_HANDLE)
         vkDestroyImageView(g.dev, g_cgfx.view, NULL);
      if (g_cgfx.image != VK_NULL_HANDLE)
         vkDestroyImage(g.dev, g_cgfx.image, NULL);
      if (g_cgfx.mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g_cgfx.mem, NULL);
   }
   memset(&g_cgfx, 0, sizeof(g_cgfx));
}

static uint32_t
cond_gfx_memory_type(VkMemoryRequirements req, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (uint32_t t = 0; t < mp.memoryTypeCount; t++)
      if ((req.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & want) == want)
         return t;
   return UINT32_MAX;
}

/* 一个矩形的六个顶点（像素坐标，左上闭右下开）；NDC 取 x = px/32 - 1、y = py/32 - 1（Vulkan 的 NDC y 朝下，
 * 视口的 y=0 在图像顶部，所以两个轴的换算式相同） */
static void
cond_gfx_rect_verts(float *v, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
   const float s = 2.0f / (float)COND_GFX_DIM;
   const float ax = (float)x0 * s - 1.0f, bx = (float)x1 * s - 1.0f;
   const float ay = (float)y0 * s - 1.0f, by = (float)y1 * s - 1.0f;
   const float tri[6][2] = {{ax, ay}, {ax, by}, {bx, ay}, {ax, by}, {bx, by}, {bx, ay}};
   for (int i = 0; i < 6; i++) {
      v[i * 3 + 0] = tri[i][0];
      v[i * 3 + 1] = tri[i][1];
      v[i * 3 + 2] = 0.0f;
   }
}

/* 建图像、渲染通道、framebuffer、图形管线与三个顶点侧缓冲，再把图像转到 TRANSFER_SRC_OPTIMAL */
static void
cond_gfx_create(void)
{
   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_R8G8B8A8_UNORM;
   ici.extent.width = COND_GFX_DIM;
   ici.extent.height = COND_GFX_DIM;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, &g_cgfx.image));

   VkMemoryRequirements ireq;
   vkGetImageMemoryRequirements(g.dev, g_cgfx.image, &ireq);
   const uint32_t imt = cond_gfx_memory_type(ireq, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (imt == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no DEVICE_LOCAL memory type for the -cond offscreen image");
   VkMemoryAllocateInfo imai;
   memset(&imai, 0, sizeof(imai));
   imai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   imai.allocationSize = ireq.size;
   imai.memoryTypeIndex = imt;
   VK_TRY(vkAllocateMemory(g.dev, &imai, NULL, &g_cgfx.mem));
   VK_TRY(vkBindImageMemory(g.dev, g_cgfx.image, g_cgfx.mem, 0));

   VkImageViewCreateInfo ivci;
   memset(&ivci, 0, sizeof(ivci));
   ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   ivci.image = g_cgfx.image;
   ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
   ivci.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
   ivci.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
   ivci.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
   ivci.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
   ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   ivci.subresourceRange.levelCount = 1;
   ivci.subresourceRange.layerCount = 1;
   VK_TRY(vkCreateImageView(g.dev, &ivci, NULL, &g_cgfx.view));

   /* 渲染通道：单个颜色附件，loadOp 清成清屏色，图像进出一律是 TRANSFER_SRC_OPTIMAL（随后的拷贝源），
    * 子通道里是 COLOR_ATTACHMENT_OPTIMAL；到外部的依赖让随后的拷贝看得见颜色写入。 */
   VkAttachmentDescription att;
   memset(&att, 0, sizeof(att));
   att.format = VK_FORMAT_R8G8B8A8_UNORM;
   att.samples = VK_SAMPLE_COUNT_1_BIT;
   att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att.initialLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   VkAttachmentReference ref;
   ref.attachment = 0;
   ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sub;
   memset(&sub, 0, sizeof(sub));
   sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sub.colorAttachmentCount = 1;
   sub.pColorAttachments = &ref;
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = 0;
   dep.dstSubpass = VK_SUBPASS_EXTERNAL;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
   dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   VkRenderPassCreateInfo rpci;
   memset(&rpci, 0, sizeof(rpci));
   rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   rpci.attachmentCount = 1;
   rpci.pAttachments = &att;
   rpci.subpassCount = 1;
   rpci.pSubpasses = &sub;
   rpci.dependencyCount = 1;
   rpci.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &rpci, NULL, &g_cgfx.rp));

   VkFramebufferCreateInfo fbci;
   memset(&fbci, 0, sizeof(fbci));
   fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fbci.renderPass = g_cgfx.rp;
   fbci.attachmentCount = 1;
   fbci.pAttachments = &g_cgfx.view;
   fbci.width = COND_GFX_DIM;
   fbci.height = COND_GFX_DIM;
   fbci.layers = 1;
   VK_TRY(vkCreateFramebuffer(g.dev, &fbci, NULL, &g_cgfx.fb));

   /* 管线：vkgfx 的 vert_vbo 从属性 0 取 vec3 位置，frag_push 从推送常量取颜色；视口与裁剪框写死，
    * 不开动态状态。 */
   g_cgfx.vs = create_module(vert_vbo_spv, sizeof(vert_vbo_spv));
   g_cgfx.fs = create_module(frag_push_spv, sizeof(frag_push_spv));
   VkPipelineShaderStageCreateInfo stages[2];
   memset(stages, 0, sizeof(stages));
   stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
   stages[0].module = g_cgfx.vs;
   stages[0].pName = "main";
   stages[1] = stages[0];
   stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   stages[1].module = g_cgfx.fs;
   VkVertexInputBindingDescription vib;
   memset(&vib, 0, sizeof(vib));
   vib.binding = 0;
   vib.stride = 3u * sizeof(float);
   vib.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
   VkVertexInputAttributeDescription via;
   memset(&via, 0, sizeof(via));
   via.location = 0;
   via.binding = 0;
   via.format = VK_FORMAT_R32G32B32_SFLOAT;
   VkPipelineVertexInputStateCreateInfo vis;
   memset(&vis, 0, sizeof(vis));
   vis.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vis.vertexBindingDescriptionCount = 1;
   vis.pVertexBindingDescriptions = &vib;
   vis.vertexAttributeDescriptionCount = 1;
   vis.pVertexAttributeDescriptions = &via;
   VkPipelineInputAssemblyStateCreateInfo ias;
   memset(&ias, 0, sizeof(ias));
   ias.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ias.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkViewport vp;
   memset(&vp, 0, sizeof(vp));
   vp.width = (float)COND_GFX_DIM;
   vp.height = (float)COND_GFX_DIM;
   vp.maxDepth = 1.0f;
   VkRect2D scissor;
   memset(&scissor, 0, sizeof(scissor));
   scissor.extent.width = COND_GFX_DIM;
   scissor.extent.height = COND_GFX_DIM;
   VkPipelineViewportStateCreateInfo vps;
   memset(&vps, 0, sizeof(vps));
   vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vps.viewportCount = 1;
   vps.pViewports = &vp;
   vps.scissorCount = 1;
   vps.pScissors = &scissor;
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
   VkPushConstantRange pcr;
   pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
   pcr.offset = 0;
   pcr.size = 16;
   VkPipelineLayoutCreateInfo plci;
   memset(&plci, 0, sizeof(plci));
   plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   plci.pushConstantRangeCount = 1;
   plci.pPushConstantRanges = &pcr;
   VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g_cgfx.layout));
   VkGraphicsPipelineCreateInfo gpci;
   memset(&gpci, 0, sizeof(gpci));
   gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   gpci.stageCount = 2;
   gpci.pStages = stages;
   gpci.pVertexInputState = &vis;
   gpci.pInputAssemblyState = &ias;
   gpci.pViewportState = &vps;
   gpci.pRasterizationState = &rs;
   gpci.pMultisampleState = &ms;
   gpci.pColorBlendState = &cbs;
   gpci.layout = g_cgfx.layout;
   gpci.renderPass = g_cgfx.rp;
   gpci.subpass = 0;
   gpci.basePipelineIndex = -1;
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &gpci, NULL, &g_cgfx.pipe));

   step_begin("cond.11-26: buffers");
   host_buf_create_usage(&g_cgfx.readback, COND_GFX_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         "cond draw readback");
   host_buf_create_usage(&g_cgfx.vbo, 12u * 3u * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                         "cond draw vertices");
   host_buf_create_usage(&g_cgfx.ibo, 12u * sizeof(uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                         "cond draw indices");
   host_buf_create_usage(&g_cgfx.ind, 2u * sizeof(VkDrawIndirectCommand), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                         "cond draw indirect");
   float *verts = (float *)g_cgfx.vbo.map;
   cond_gfx_rect_verts(verts, COND_GFX_O0, COND_GFX_O0, COND_GFX_O1, COND_GFX_O1);
   cond_gfx_rect_verts(verts + 18, COND_GFX_IX0, COND_GFX_IY0, COND_GFX_IX1, COND_GFX_IY1);
   for (uint16_t i = 0; i < 12; i++)
      ((uint16_t *)g_cgfx.ibo.map)[i] = i;
   VkDrawIndirectCommand *dc = (VkDrawIndirectCommand *)g_cgfx.ind.map;
   dc[0].vertexCount = 6;
   dc[0].instanceCount = 1;
   dc[0].firstVertex = 0;
   dc[0].firstInstance = 0;
   dc[1] = dc[0];
   dc[1].firstVertex = 6;
   mapped_range_op(g_cgfx.vbo.mem, g_cgfx.vbo.flags, 0);
   mapped_range_op(g_cgfx.ibo.mem, g_cgfx.ibo.flags, 0);
   mapped_range_op(g_cgfx.ind.mem, g_cgfx.ind.flags, 0);
   step_ok();

   /* 渲染通道的 initialLayout 是 TRANSFER_SRC_OPTIMAL：先单独把它从 UNDEFINED 转过去 */
   step_begin("cond.11-26: image layout");
   VkCommandBuffer cmd = g.cmd[0];
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   VkImageMemoryBarrier imb;
   memset(&imb, 0, sizeof(imb));
   imb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   imb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   imb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   imb.image = g_cgfx.image;
   imb.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   imb.subresourceRange.levelCount = 1;
   imb.subresourceRange.layerCount = 1;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &imb);
   VK_TRY(vkEndCommandBuffer(cmd));
   (void)submit_and_wait(cmd, "cond.11-26 image layout");
   step_ok();
}

/* 一个像素按命令种类与执行与否应该是哪一种；跳过时整张图都是清屏色 */
static int
cond_gfx_expect(enum cond_gfx_kind kind, int executed, uint32_t x, uint32_t y)
{
   if (!executed)
      return COND_PX_BG;
   const int inner = x >= COND_GFX_IX0 && x < COND_GFX_IX1 && y >= COND_GFX_IY0 && y < COND_GFX_IY1;
   if (kind == COND_GFX_CLEAR_ATTACH)
      return inner ? COND_PX_MAGENTA : COND_PX_BG;
   if (inner)
      return COND_PX_GREEN;
   return (x >= COND_GFX_O0 && x < COND_GFX_O1 && y >= COND_GFX_O0 && y < COND_GFX_O1) ? COND_PX_BLUE : COND_PX_BG;
}

/* 每个通道相差不超过 1（清屏色 0.25/0.5/0.75 的 UNORM 取整可能有 1 的差），四种像素两两相差远大于 1 */
static int
cond_gfx_pixel_near(const uint8_t *a, const uint8_t *b)
{
   for (int i = 0; i < 4; i++) {
      const int d = (int)a[i] - (int)b[i];
      if (d < -1 || d > 1)
         return 0;
   }
   return 1;
}

static uint32_t
cond_gfx_pack(const uint8_t *c)
{
   return (uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24);
}

static void
cond_gfx_verify(const char *name, enum cond_gfx_kind kind, int executed)
{
   mapped_range_op(g_cgfx.readback.mem, g_cgfx.readback.flags, 1);
   const uint8_t *px = (const uint8_t *)g_cgfx.readback.map;
   uint32_t counts[COND_PX_COUNT];
   memset(counts, 0, sizeof(counts));
   uint32_t bad = 0, bad_x = 0, bad_y = 0, bad_got = 0;
   int bad_want = COND_PX_BG;
   for (uint32_t y = 0; y < COND_GFX_DIM; y++) {
      for (uint32_t x = 0; x < COND_GFX_DIM; x++) {
         const int want = cond_gfx_expect(kind, executed, x, y);
         const uint8_t *got = px + ((size_t)y * COND_GFX_DIM + x) * 4u;
         if (cond_gfx_pixel_near(got, g_cgfx_rgba[want])) {
            counts[want]++;
            continue;
         }
         if (bad == 0) {
            bad_x = x;
            bad_y = y;
            bad_want = want;
            bad_got = cond_gfx_pack(got);
         }
         bad++;
      }
   }
   const char *how = executed ? "executed" : "skipped";
   if (bad == 0) {
      g.pass++;
      printf("TEST %s PASS\n", name);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %s FAIL expected=%s mismatches=%u of %u first_bad=(%u,%u) want=%s(0x%08x) got=0x%08x\n", name, how,
             bad, COND_GFX_DIM * COND_GFX_DIM, bad_x, bad_y, g_cgfx_px_name[bad_want],
             cond_gfx_pack(g_cgfx_rgba[bad_want]), bad_got);
   }
   printf("    %s: %s, background=%u blue=%u green=%u magenta=%u\n", name, how, counts[COND_PX_BG], counts[COND_PX_BLUE],
          counts[COND_PX_GREEN], counts[COND_PX_MAGENTA]);
   fflush(stdout);
}

/* 一项：把谓词写进共用缓冲，在一个渲染通道里画进离屏图像（或清附件），再拷回主机逐像素核对 */
static void
cond_gfx_run(uint32_t item, enum cond_gfx_kind kind, uint32_t predicate, int inverted)
{
   const int executed = inverted ? (predicate == 0) : (predicate != 0);
   struct host_buf *pred = &g_obj[2].buf[0];
   char name[16];
   snprintf(name, sizeof(name), "cond.%u", item);

   /* 偏移 0 是本次的谓词，其余位置不取零（读错偏移时不会碰巧得到同一个结果） */
   pred->map[0] = predicate;
   pred->map[1] = 0xFFFFFFFFu;
   pred->map[2] = 0u;
   pred->map[3] = 1u;
   mapped_range_op(pred->mem, pred->flags, 0);

   step_begin("cond: reset + record");
   VkCommandBuffer cmd = g.cmd[0];
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));

   VkClearValue clear;
   memset(&clear, 0, sizeof(clear));
   clear.color.float32[0] = 0.25f;
   clear.color.float32[1] = 0.5f;
   clear.color.float32[2] = 0.75f;
   clear.color.float32[3] = 1.0f;
   VkRenderPassBeginInfo rbi;
   memset(&rbi, 0, sizeof(rbi));
   rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rbi.renderPass = g_cgfx.rp;
   rbi.framebuffer = g_cgfx.fb;
   rbi.renderArea.extent.width = COND_GFX_DIM;
   rbi.renderArea.extent.height = COND_GFX_DIM;
   rbi.clearValueCount = 1;
   rbi.pClearValues = &clear;
   vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_cgfx.pipe);
   const VkDeviceSize vb_offset = 0;
   vkCmdBindVertexBuffers(cmd, 0, 1, &g_cgfx.vbo.buf, &vb_offset);
   if (kind == COND_GFX_DRAW_INDEXED)
      vkCmdBindIndexBuffer(cmd, g_cgfx.ibo.buf, 0, VK_INDEX_TYPE_UINT16);

   /* 条件渲染在渲染通道之内开始、之内结束（规范要求两者在同一段里） */
   VkConditionalRenderingBeginInfoEXT begin;
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT;
   begin.buffer = pred->buf;
   begin.offset = 0;
   begin.flags = inverted ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0;
   vkCmdBeginConditionalRenderingEXT(cmd, &begin);
   const float blue[4] = {0.0f, 0.0f, 1.0f, 1.0f};
   const float green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
   switch (kind) {
   case COND_GFX_DRAW:
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(blue), blue);
      vkCmdDraw(cmd, 6, 1, 0, 0);
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(green), green);
      vkCmdDraw(cmd, 6, 1, 6, 0);
      break;
   case COND_GFX_DRAW_INDEXED:
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(blue), blue);
      vkCmdDrawIndexed(cmd, 6, 1, 0, 0, 0);
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(green), green);
      /* 索引缓冲里已是 0..11：第二段从第 6 个索引开始，顶点偏移为 0（偏移会加到索引值上，写 6 会越界） */
      vkCmdDrawIndexed(cmd, 6, 1, 6, 0, 0);
      break;
   case COND_GFX_DRAW_INDIRECT:
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(blue), blue);
      vkCmdDrawIndirect(cmd, g_cgfx.ind.buf, 0, 1, (uint32_t)sizeof(VkDrawIndirectCommand));
      vkCmdPushConstants(cmd, g_cgfx.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(green), green);
      vkCmdDrawIndirect(cmd, g_cgfx.ind.buf, (VkDeviceSize)sizeof(VkDrawIndirectCommand), 1,
                        (uint32_t)sizeof(VkDrawIndirectCommand));
      break;
   case COND_GFX_CLEAR_ATTACH: {
      VkClearAttachment ca;
      memset(&ca, 0, sizeof(ca));
      ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      ca.colorAttachment = 0;
      ca.clearValue.color.float32[0] = 1.0f;
      ca.clearValue.color.float32[1] = 0.0f;
      ca.clearValue.color.float32[2] = 1.0f;
      ca.clearValue.color.float32[3] = 1.0f;
      VkClearRect cr;
      memset(&cr, 0, sizeof(cr));
      cr.rect.offset.x = (int32_t)COND_GFX_IX0;
      cr.rect.offset.y = (int32_t)COND_GFX_IY0;
      cr.rect.extent.width = COND_GFX_IX1 - COND_GFX_IX0;
      cr.rect.extent.height = COND_GFX_IY1 - COND_GFX_IY0;
      cr.layerCount = 1;
      vkCmdClearAttachments(cmd, 1, &ca, 1, &cr);
      break;
   }
   }
   vkCmdEndConditionalRenderingEXT(cmd);
   vkCmdEndRenderPass(cmd);

   VkBufferImageCopy copy;
   memset(&copy, 0, sizeof(copy));
   copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   copy.imageSubresource.layerCount = 1;
   copy.imageExtent.width = COND_GFX_DIM;
   copy.imageExtent.height = COND_GFX_DIM;
   copy.imageExtent.depth = 1;
   memory_barrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
   vkCmdCopyImageToBuffer(cmd, g_cgfx.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_cgfx.readback.buf, 1, &copy);
   memory_barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   step_ok();

   (void)submit_and_wait(cmd, name);
   g_step = "cond: verify";
   cond_gfx_verify(name, kind, executed);
}

static void
test_cond(void)
{
   printf("-- test cond: 32-bit predicates, inversion, indirect/base/secondary dispatch, unaffected fill, and offscreen "
          "draws and clear attachments\n");
   if (!g.cond_ext) {
      report_skip("cond", "VK_EXT_conditional_rendering");
      return;
   }
   if (!g.cond_feature) {
      report_skip("cond", "conditionalRendering");
      return;
   }

   step_begin("cond: buffers + pipeline");
   host_buf_create_usage(&g_obj[2].buf[0], 16,
                         VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         "conditional rendering predicates");
   host_buf_create_usage(&g_obj[2].buf[1], 3u * sizeof(uint32_t), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                         "conditional rendering indirect dispatch");
   /* 非零基工作组要求这个管线标志；同一条着色器与描述符布局也用于其余直接和间接派发。 */
   g_obj[2].pipe[0] = create_compute_pipe(g.shader, g.layout, VK_PIPELINE_CREATE_DISPATCH_BASE_BIT, NULL);
   step_ok();

   cond_run(1, COND_DIRECT, 0, 0, 0, expect_cond_sentinel, "skip");
   cond_run(2, COND_DIRECT, 1, 0, 0, expect_dispatch, "execute");
   cond_run(3, COND_DIRECT, 0x100, 0, 0, expect_dispatch, "execute");
   cond_run(4, COND_DIRECT, 0, 0, 1, expect_dispatch, "execute (inverted)");
   cond_run(5, COND_DIRECT, 1, 0, 1, expect_cond_sentinel, "skip (inverted)");
   cond_run(6, COND_INDIRECT, 0, 8, 0, expect_cond_sentinel, "skip (indirect, offset 8)");
   cond_run(7, COND_BASE, 0, 0, 0, expect_cond_sentinel, "skip (base 1,0,0)");
   cond_run(8, COND_FILL, 0, 0, 0, expect_cond_fill, "execute (unaffected fill)");
   cond_run(9, COND_FILL_PREDICATE, 1, 0, 0, expect_cond_sentinel, "skip (GPU-written predicate)");
   if (g.cond_inherited)
      cond_run(10, COND_SECONDARY, 0, 0, 0, expect_cond_sentinel, "skip (secondary)");
   else
      report_skip("cond.10", "inheritedConditionalRendering");

   /* cond.11～26：离屏绘制与清附件。每四项一种命令，次序是"谓词 1 不反转（执行）、谓词 0 不反转（跳过）、
    * 谓词 0 反转（执行）、谓词 1 反转（跳过）"。 */
   if (!g.cond_gfx) {
      char skip_name[16];
      for (uint32_t i = COND_GFX_FIRST_ITEM; i <= COND_GFX_LAST_ITEM; i++) {
         snprintf(skip_name, sizeof(skip_name), "cond.%u", i);
         report_skip(skip_name, g.cond_gfx_skip);
      }
   } else {
      step_begin("cond.11-26: offscreen image + graphics pipeline");
      cond_gfx_create();
      step_ok();

      static const struct {
         uint32_t predicate;
         int inverted;
      } cases[4] = {{1u, 0}, {0u, 0}, {0u, 1}, {1u, 1}};
      uint32_t item = COND_GFX_FIRST_ITEM;
      for (int kind = COND_GFX_DRAW; kind <= COND_GFX_CLEAR_ATTACH; kind++)
         for (int c = 0; c < 4; c++)
            cond_gfx_run(item++, (enum cond_gfx_kind)kind, cases[c].predicate, cases[c].inverted);

      step_begin("cond.11-26: destroy");
      destroy_cond_gfx();
      step_ok();
   }

   step_begin("cond: destroy");
   destroy_test_objects(&g_obj[2]);
   step_ok();
}

/* ------------------------------------------------------------------------------------------------------------------
 * -longvec：VK_EXT_shader_long_vector 的五、八与 1024 分量长向量
 * ------------------------------------------------------------------------------------------------------------------ */
/* 物理设备是否报告某个设备扩展；入口在第一次调用时加载，原有测试不增加设备要求。 */
static int
device_has_extension(const char *name)
{
   if (vkEnumerateDeviceExtensionProperties == NULL)
      vkEnumerateDeviceExtensionProperties = (PFN_vkEnumerateDeviceExtensionProperties)vkGetInstanceProcAddr(
         g.inst, "vkEnumerateDeviceExtensionProperties");
   if (vkEnumerateDeviceExtensionProperties == NULL)
      fail_other(EXIT_VK_ERROR, "missing vkEnumerateDeviceExtensionProperties");
   uint32_t count = 0;
   VK_TRY(vkEnumerateDeviceExtensionProperties(g.pd, NULL, &count, NULL));
   VkExtensionProperties *exts = NULL;
   if (count != 0) {
      exts = (VkExtensionProperties *)calloc(count, sizeof(*exts));
      if (exts == NULL)
         fail_other(EXIT_VK_ERROR, "host allocation failed while querying device extensions");
   }
   const VkResult r = vkEnumerateDeviceExtensionProperties(g.pd, NULL, &count, exts);
   if (r != VK_SUCCESS && r != VK_INCOMPLETE)
      fail_vk("vkEnumerateDeviceExtensionProperties", r);
   int found = 0;
   for (uint32_t i = 0; i < count; i++)
      found |= strcmp(exts[i].extensionName, name) == 0;
   free(exts);
   return found;
}

/* 建设备之前查明扩展、longVector 与 maxVectorComponents。g.longvec_skip 为空时 features 的 longVector 为真，
 * 由调用者链进 VkDeviceCreateInfo。扩展依赖 Vulkan 1.2（vk.xml 的 depends="VK_VERSION_1_2"），
 * 实例或设备低于 1.2 时不能启用。 */
static void
query_longvec_caps(const VkPhysicalDeviceProperties *props, VkPhysicalDeviceShaderLongVectorFeaturesEXT *features)
{
   static char reason[96];

   memset(features, 0, sizeof(*features));
   features->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_FEATURES_EXT;
   g.longvec_skip = NULL;
   g.longvec_max = 0;
   if (!g.longvec_test)
      return;

   const int has_ext = device_has_extension(VK_EXT_SHADER_LONG_VECTOR_EXTENSION_NAME);
   if (has_ext) {
      VkPhysicalDeviceFeatures2 f2;
      memset(&f2, 0, sizeof(f2));
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = features;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);

      VkPhysicalDeviceShaderLongVectorPropertiesEXT lp;
      memset(&lp, 0, sizeof(lp));
      lp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_PROPERTIES_EXT;
      VkPhysicalDeviceProperties2 p2;
      memset(&p2, 0, sizeof(p2));
      p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      p2.pNext = &lp;
      vkGetPhysicalDeviceProperties2(g.pd, &p2);
      g.longvec_max = lp.maxVectorComponents;
   }

   if (!has_ext) {
      g.longvec_skip = "no VK_EXT_shader_long_vector";
   } else if (features->longVector != VK_TRUE) {
      g.longvec_skip = "no VK_EXT_shader_long_vector (longVector=VK_FALSE)";
   } else if (g_instance_api < VK_API_VERSION_1_2 || props->apiVersion < VK_API_VERSION_1_2) {
      snprintf(reason, sizeof(reason), "VK_EXT_shader_long_vector needs Vulkan 1.2 (instance %u.%u, device %u.%u)",
               VK_API_VERSION_MAJOR(g_instance_api), VK_API_VERSION_MINOR(g_instance_api),
               VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
      g.longvec_skip = reason;
   }
   printf("  longvec: VK_EXT_shader_long_vector=%d longVector=%u maxVectorComponents=%u%s\n", has_ext,
          (unsigned)features->longVector, g.longvec_max, g.longvec_skip != NULL ? " (the tests will be skipped)" : "");
   fflush(stdout);
   if (g.longvec_skip != NULL)
      features->longVector = VK_FALSE;
}

static uint32_t
f32_bits(float f)
{
   uint32_t u;
   memcpy(&u, &f, sizeof(u));
   return u;
}

/* 一项长向量测试：每个调用读写一个 comps 分量的向量，缓冲里相邻两个向量相隔 stride 个 32 位字
 * （与各 .spvasm 的 ArrayStride 一致）。分量 comps..stride-1 是向量之间的空隙，着色器不读不写。 */
struct longvec_case {
   const char *name;
   const uint32_t *spv;
   size_t spv_bytes;
   uint32_t comps;
   uint32_t stride;  /* 32 位字 */
   uint32_t threads; /* 调用总数，也是向量个数 */
   uint32_t local;   /* 工作组大小，与 .spvasm 的 LocalSize 一致 */
   uint32_t (*in)(uint32_t t, uint32_t k);
   uint32_t (*out)(uint32_t t, uint32_t k);
};

static uint32_t
lv5_in(uint32_t t, uint32_t k)
{
   return 0x10u * (k + 1u) + t;
}

static uint32_t
lv5_out(uint32_t t, uint32_t k)
{
   return (lv5_in(t, k) << 3) ^ 0x55u;
}

/* 0.5 的整数倍，绝对值不超过 66：乘 2 加 1 的结果在 float 中精确表示，与是否融合乘加无关 */
static float
lv8_value(uint32_t t, uint32_t k)
{
   return (float)k * 0.5f - 1.0f + (float)t;
}

static uint32_t
lv8_in(uint32_t t, uint32_t k)
{
   return f32_bits(lv8_value(t, k));
}

static uint32_t
lv8_out(uint32_t t, uint32_t k)
{
   return f32_bits(lv8_value(t, k) * 2.0f + 1.0f);
}

static uint32_t
lv1024_in(uint32_t t, uint32_t k)
{
   (void)t;
   return f32_bits((float)k);
}

static uint32_t
lv1024_out(uint32_t t, uint32_t k)
{
   (void)t;
   return f32_bits((float)k + 1.0f);
}

static void
longvec_run(const struct longvec_case *c)
{
   char step[64];
   const uint32_t words = c->threads * c->stride;
   struct host_buf *in = &g_obj[3].buf[0], *out = &g_obj[3].buf[1];

   if (c->comps > g.longvec_max) {
      char reason[48];
      snprintf(reason, sizeof(reason), "maxVectorComponents=%u", g.longvec_max);
      report_skip(c->name, reason);
      return;
   }

   snprintf(step, sizeof(step), "%s: buffers + pipeline", c->name);
   step_begin(step);
   host_buf_create(in, (VkDeviceSize)words * 4u, "longvec input");
   host_buf_create(out, (VkDeviceSize)words * 4u, "longvec output");
   for (uint32_t t = 0; t < c->threads; t++)
      for (uint32_t k = 0; k < c->stride; k++) {
         in->map[t * c->stride + k] = k < c->comps ? c->in(t, k) : SENTINEL;
         out->map[t * c->stride + k] = SENTINEL;
      }
   mapped_range_op(in->mem, in->flags, 0);
   mapped_range_op(out->mem, out->flags, 0);
   g_obj[3].mod = create_module(c->spv, c->spv_bytes);
   g_obj[3].dsl = create_storage_dsl(2);
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &g_obj[3].dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g_obj[3].layout));
   }
   g_obj[3].pipe[0] = create_compute_pipe(g_obj[3].mod, g_obj[3].layout, 0, NULL);
   const VkBuffer bufs[2] = {in->buf, out->buf};
   VkDescriptorSet set = create_storage_set(g_obj[3].dsl, bufs, 2, &g_obj[3].dpool);
   step_ok();

   snprintf(step, sizeof(step), "%s: record", c->name);
   step_begin(step);
   VkCommandBuffer cmd = g.cmd[0];
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_obj[3].pipe[0]);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_obj[3].layout, 0, 1, &set, 0, NULL);
   vkCmdDispatch(cmd, c->threads / c->local, 1, 1);
   memory_barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   step_ok();
   const double ms = submit_and_wait(cmd, c->name);

   snprintf(step, sizeof(step), "%s: verify", c->name);
   g_step = step;
   mapped_range_op(out->mem, out->flags, 1);
   uint32_t bad = 0, bad_t = 0, bad_k = 0, bad_want = 0, bad_got = 0;
   for (uint32_t t = 0; t < c->threads; t++)
      for (uint32_t k = 0; k < c->stride; k++) {
         /* 空隙里应保持哨兵值：存储多写分量时在这里查出 */
         const uint32_t want = k < c->comps ? c->out(t, k) : SENTINEL;
         const uint32_t got = out->map[t * c->stride + k];
         if (got == want)
            continue;
         if (bad == 0) {
            bad_t = t;
            bad_k = k;
            bad_want = want;
            bad_got = got;
         }
         bad++;
      }
   if (bad == 0) {
      g.pass++;
      printf("TEST %s PASS  (%u invocation(s) x %u components, submit+wait %.3f ms)\n", c->name, c->threads,
             c->comps, ms);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %s FAIL  mismatches=%u of %u words; first: thread=%u component=%u%s want=0x%08x got=0x%08x\n",
             c->name, bad, words, bad_t, bad_k, bad_k >= c->comps ? " (padding after the vector)" : "", bad_want,
             bad_got);
   }
   fflush(stdout);

   snprintf(step, sizeof(step), "%s: destroy", c->name);
   step_begin(step);
   destroy_test_objects(&g_obj[3]);
   step_ok();
}

static void
test_longvec(void)
{
   static const struct longvec_case cases[] = {
      {"longvec5_u32", vkcompute_longvec5_u32_spv, sizeof(vkcompute_longvec5_u32_spv), 5, 8, 64, 64, lv5_in,
       lv5_out},
      {"longvec8_f32", vkcompute_longvec8_f32_spv, sizeof(vkcompute_longvec8_f32_spv), 8, 8, 64, 64, lv8_in,
       lv8_out},
      {"longvec1024_f32", vkcompute_longvec1024_f32_spv, sizeof(vkcompute_longvec1024_f32_spv), 1024, 1024, 1, 1,
       lv1024_in, lv1024_out},
   };

   printf("-- test longvec: VK_EXT_shader_long_vector, 5 x uint, 8 x float and 1024 x float vectors\n");
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      if (g.longvec_skip != NULL)
         report_skip(cases[i].name, g.longvec_skip);
      else
         longvec_run(&cases[i]);
   }
}

/* ------------------------------------------------------------------------------------------------------------------
 * -wgexp 与 -untyped：工作组内存的显式布局与无类型指针
 * ------------------------------------------------------------------------------------------------------------------ */
/* 建设备之前查询两个扩展与各自要的特性。缺扩展或主特性时整组跳过（原因记在 skip 字符串），
 * 组内某个用例还缺 8/16 位、标量布局或指针算术时由两个 test_ 函数按用例记 SKIP。
 * 这两组的着色器是 SPIR-V 1.6，实例与设备都要 1.3 以上。 */
static void
query_spv_caps(const VkPhysicalDeviceProperties *props)
{
   static char wg_api_reason[96], up_api_reason[96];
   static char wg_feature_reason[64], up_feature_reason[64];
   VkPhysicalDeviceFeatures2 f2;
   VkPhysicalDeviceWorkgroupMemoryExplicitLayoutFeaturesKHR wg;
   VkPhysicalDeviceShaderUntypedPointersFeaturesKHR up;
   VkPhysicalDeviceVulkan11Features v11;
   VkPhysicalDeviceVulkan12Features v12;

   g.wgexp_skip = NULL;
   g.untyped_skip = NULL;
   if (!g.wgexp_test && !g.untyped_test)
      return;

   g.wg_max = props->limits.maxComputeSharedMemorySize;
   g.vp_name = device_has_extension(VK_KHR_VARIABLE_POINTERS_EXTENSION_NAME);

   if (g_instance_api < VK_API_VERSION_1_3 || props->apiVersion < VK_API_VERSION_1_3) {
      /* 1.2 以下不查 Vulkan11/12Features 的结构（它们要 1.2 以上的实例），直接整组跳过 */
      snprintf(wg_api_reason, sizeof(wg_api_reason), "needs Vulkan 1.3 (instance %u.%u, device %u.%u)",
               VK_API_VERSION_MAJOR(g_instance_api), VK_API_VERSION_MINOR(g_instance_api),
               VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
      g.wgexp_skip = wg_api_reason;
      snprintf(up_api_reason, sizeof(up_api_reason), "needs Vulkan 1.3 (instance %u.%u, device %u.%u)",
               VK_API_VERSION_MAJOR(g_instance_api), VK_API_VERSION_MINOR(g_instance_api),
               VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
      g.untyped_skip = up_api_reason;
   } else {
      memset(&wg, 0, sizeof(wg));
      wg.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR;
      memset(&up, 0, sizeof(up));
      up.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR;
      memset(&v11, 0, sizeof(v11));
      v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
      memset(&v12, 0, sizeof(v12));
      v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
      memset(&f2, 0, sizeof(f2));
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &wg;
      wg.pNext = &up;
      up.pNext = &v11;
      v11.pNext = &v12;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);

      g.wg_scalar = wg.workgroupMemoryExplicitLayoutScalarBlockLayout == VK_TRUE;
      g.wg_8bit = wg.workgroupMemoryExplicitLayout8BitAccess == VK_TRUE;
      g.wg_16bit = wg.workgroupMemoryExplicitLayout16BitAccess == VK_TRUE;
      g.int8_ok = v12.shaderInt8 == VK_TRUE;
      g.int16_ok = f2.features.shaderInt16 == VK_TRUE;
      g.sb8_ok = v12.storageBuffer8BitAccess == VK_TRUE;
      g.vp_ok = v11.variablePointersStorageBuffer == VK_TRUE;

      if (!device_has_extension(VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME)) {
         g.wgexp_skip = "no VK_KHR_workgroup_memory_explicit_layout";
      } else if (!wg.workgroupMemoryExplicitLayout) {
         snprintf(wg_feature_reason, sizeof(wg_feature_reason), "workgroupMemoryExplicitLayout=VK_FALSE");
         g.wgexp_skip = wg_feature_reason;
      } else {
         g.wg_ok = 1;
      }
      if (!device_has_extension(VK_KHR_SHADER_UNTYPED_POINTERS_EXTENSION_NAME)) {
         g.untyped_skip = "no VK_KHR_shader_untyped_pointers";
      } else if (!up.shaderUntypedPointers) {
         snprintf(up_feature_reason, sizeof(up_feature_reason), "shaderUntypedPointers=VK_FALSE");
         g.untyped_skip = up_feature_reason;
      } else {
         g.up_ok = 1;
      }
   }

   /* 建设备时要链入的特性结构按查询结果填写；主扩展可用才启用对应的一组。 */
   memset(&g_wg_features, 0, sizeof(g_wg_features));
   g_wg_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_FEATURES_KHR;
   g_wg_features.workgroupMemoryExplicitLayout = g.wg_ok;
   g_wg_features.workgroupMemoryExplicitLayoutScalarBlockLayout = g.wg_scalar;
   g_wg_features.workgroupMemoryExplicitLayout8BitAccess = g.wg_8bit;
   g_wg_features.workgroupMemoryExplicitLayout16BitAccess = g.wg_16bit;
   memset(&g_up_features, 0, sizeof(g_up_features));
   g_up_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR;
   g_up_features.shaderUntypedPointers = g.up_ok;

   printf("  spv: workgroup_memory_explicit_layout=%d (scalar=%u 8bit=%u 16bit=%u)%s, "
          "shader_untyped_pointers=%d%s, variablePointersStorageBuffer=%d, shaderInt8=%d shaderInt16=%d "
          "storageBuffer8BitAccess=%d, maxComputeSharedMemorySize=%u\n",
          g.wg_ok, g.wg_scalar, g.wg_8bit, g.wg_16bit, g.wgexp_skip != NULL ? " (skipped)" : "", g.up_ok,
          g.untyped_skip != NULL ? " (skipped)" : "", g.vp_ok, g.int8_ok, g.int16_ok, g.sb8_ok, g.wg_max);
   fflush(stdout);
}

/* 一项显式布局或无类型指针测试：建 nbuf 个主机可见存储缓冲（bytes 给各缓冲的字节数）、
 * 模块、管线与描述符集，fill 填初值，派发 groups 个工作组（工作组大小由 shader 的 LocalSize 定），等完成后由 verify 判定。
 * spec 为空时不带特化常量。回调里读写 o->buf 的顺序与 shader 的绑定号一致。 */
static void
spv_run(const char *name, const char *desc, const uint32_t *spv, size_t spv_bytes, const VkDeviceSize *bytes,
        uint32_t nbuf, uint32_t groups, const VkSpecializationInfo *spec,
        void (*fill)(struct host_buf *bufs), uint32_t (*verify)(struct host_buf *bufs, char *detail, size_t len))
{
   struct test_objects *o = &g_obj[4];
   char step[80];
   char detail[192];

   snprintf(step, sizeof(step), "%s: buffers + pipeline", name);
   step_begin(step);
   for (uint32_t i = 0; i < nbuf; i++)
      host_buf_create(&o->buf[i], bytes[i], name);
   if (fill != NULL)
      fill(o->buf);
   for (uint32_t i = 0; i < nbuf; i++)
      mapped_range_op(o->buf[i].mem, o->buf[i].flags, 0);
   o->mod = create_module(spv, spv_bytes);
   o->dsl = create_storage_dsl(nbuf);
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &o->dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &o->layout));
   }
   o->pipe[0] = create_compute_pipe(o->mod, o->layout, 0, spec);
   VkBuffer vbufs[3] = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
   for (uint32_t i = 0; i < nbuf; i++)
      vbufs[i] = o->buf[i].buf;
   VkDescriptorSet set = create_storage_set(o->dsl, vbufs, nbuf, &o->dpool);
   step_ok();

   snprintf(step, sizeof(step), "%s: record", name);
   step_begin(step);
   VkCommandBuffer cmd = g.cmd[0];
   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, o->pipe[0]);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, o->layout, 0, 1, &set, 0, NULL);
   vkCmdDispatch(cmd, groups, 1, 1);
   memory_barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   step_ok();
   const double ms = submit_and_wait(cmd, name);

   snprintf(step, sizeof(step), "%s: verify", name);
   g_step = step;
   for (uint32_t i = 0; i < nbuf; i++)
      mapped_range_op(o->buf[i].mem, o->buf[i].flags, 1);
   const uint32_t bad = verify(o->buf, detail, sizeof(detail));
   if (bad == 0) {
      g.pass++;
      printf("TEST %s PASS  (%s, submit+wait %.3f ms)\n", name, desc, ms);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %s FAIL  (%u mismatches; first: %s, submit+wait %.3f ms)\n", name, bad, detail, ms);
   }
   fflush(stdout);

   snprintf(step, sizeof(step), "%s: destroy", name);
   step_begin(step);
   destroy_test_objects(o);
   step_ok();
}

/* ---- 各用例的主机侧初值与核对：期望值按小端由主机算，与 shader 内的常量无关 ---- */
static uint32_t
check_wgexp_alias32(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 64; i++) {
      const uint32_t want = 3u * i + 1u;
      if (b[0].map[i] == want)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x", i, b[0].map[i], want);
      bad++;
   }
   return bad;
}

static uint32_t
check_wgexp_alias8(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t j = 0; j < 64; j++) {
      if (b[0].map[j] == j)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x", j, b[0].map[j], j);
      bad++;
   }
   return bad;
}

static uint32_t
check_wgexp_alias16(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t j = 0; j < 64; j++) {
      if (b[0].map[j] == j)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x", j, b[0].map[j], j);
      bad++;
   }
   return bad;
}

static uint32_t
check_wgexp_scalar(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 16; i++) {
      const uint32_t want = 4u * i + 2u; /* 标量布局：struct { float x; vec3 v; } 的 v.y 在 16i + 8 字节 */
      if (b[0].map[i] == want)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x", i, b[0].map[i], want);
      bad++;
   }
   return bad;
}

/* size 用例的 N（每块的 32 位字数），fill 与 check 共用 */
static uint32_t g_spv_size_n;

static uint32_t
check_wgexp_size(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < g_spv_size_n; i++) {
      const uint32_t want_a = i ^ 0x11111111u;
      const uint32_t want_b = i ^ 0x22222222u;
      if (b[0].map[i] != want_a) {
         if (bad == 0)
            snprintf(detail, len, "block A out[%u]=0x%08x want 0x%08x (the two blocks overlap)", i, b[0].map[i],
                     want_a);
         bad++;
      }
      if (b[0].map[g_spv_size_n + i] != want_b) {
         if (bad == 0)
            snprintf(detail, len, "block B out[%u]=0x%08x want 0x%08x", i,
                     b[0].map[g_spv_size_n + i], want_b);
         bad++;
      }
   }
   return bad;
}

static void
fill_untyped_pun(struct host_buf *b)
{
   for (uint32_t i = 0; i < 64; i++)
      b[0].map[i] = f32_bits((float)i * 0.5f);
}

static uint32_t
check_untyped_pun(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 64; i++) {
      const uint32_t want = f32_bits((float)i); /* 0.5 的整数倍加倍后是整数，float 中精确 */
      if (b[0].map[i] == want)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x (read as float, doubled, stored back)", i, b[0].map[i],
                 want);
      bad++;
   }
   return bad;
}

static void
fill_untyped_ptr_chain(struct host_buf *b)
{
   for (uint32_t i = 0; i < 64; i++)
      b[0].map[i] = (i * 2654435761u) ^ 0x5A5A5A5Au;
}

static uint32_t
check_untyped_ptr_chain(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 64; i++) {
      const uint32_t want = b[0].map[i] + 1u; /* 回绕按 32 位 */
      if (b[1].map[i] == want)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want in[%u]+1=0x%08x", i, b[1].map[i], i, want);
      bad++;
   }
   return bad;
}

static void
fill_untyped_u8vec4(struct host_buf *b)
{
   /* 每个字的四个字节互不相同（0x01+i、0x02、0x03、0x04），分量的次序错时位型随之不同 */
   for (uint32_t i = 0; i < 64; i++)
      b[0].map[i] = 0x04030201u + i;
}

static uint32_t
check_untyped_u8vec4(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 64; i++) {
      if (b[1].map[i] == b[0].map[i])
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want 0x%08x (u8vec4 read through the untyped pointer)", i,
                 b[1].map[i], b[0].map[i]);
      bad++;
   }
   return bad;
}

static uint32_t
check_untyped_wgvar(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;
   for (uint32_t i = 0; i < 64; i++) {
      const uint32_t j = (i + 1u) & 63u;
      const uint32_t want = 5u * j + 2u;
      if (b[0].map[i] == want)
         continue;
      if (bad == 0)
         snprintf(detail, len, "out[%u]=0x%08x want shared[%u]=0x%08x", i, b[0].map[i], j, want);
      bad++;
   }
   return bad;
}

static void
test_wgexp(void)
{
   const VkDeviceSize words64 = 64u * 4u;
   static char size_skip[64];

   printf("-- test wgexp: VK_KHR_workgroup_memory_explicit_layout, aliased 32/8/16-bit and scalar blocks, "
          "two non-aliased blocks up to maxComputeSharedMemorySize\n");
   if (g.wgexp_skip != NULL) {
      static const char *const names[] = {"wgexp_alias32", "wgexp_alias8", "wgexp_alias16", "wgexp_scalar",
                                          "wgexp_size"};
      for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
         report_skip(names[i], g.wgexp_skip);
      return;
   }

   spv_run("wgexp_alias32", "64 invocations, aliased uint[64] and float[64] blocks", vkcompute_wgexp_alias32_spv,
           sizeof(vkcompute_wgexp_alias32_spv), &words64, 1, 1, NULL, NULL, check_wgexp_alias32);

   if (!g.wg_8bit) {
      report_skip("wgexp_alias8", "workgroupMemoryExplicitLayout8BitAccess");
   } else if (!g.int8_ok) {
      report_skip("wgexp_alias8", "shaderInt8");
   } else {
      spv_run("wgexp_alias8", "16 invocations, aliased uint[16] and uint8_t[64] blocks", vkcompute_wgexp_alias8_spv,
              sizeof(vkcompute_wgexp_alias8_spv), &words64, 1, 1, NULL, NULL, check_wgexp_alias8);
   }

   if (!g.wg_16bit) {
      report_skip("wgexp_alias16", "workgroupMemoryExplicitLayout16BitAccess");
   } else if (!g.int16_ok) {
      report_skip("wgexp_alias16", "shaderInt16");
   } else {
      spv_run("wgexp_alias16", "32 invocations, aliased uint[32] and uint16_t[64] blocks",
              vkcompute_wgexp_alias16_spv, sizeof(vkcompute_wgexp_alias16_spv), &words64, 1, 1, NULL, NULL,
              check_wgexp_alias16);
   }

   if (!g.wg_scalar) {
      report_skip("wgexp_scalar", "workgroupMemoryExplicitLayoutScalarBlockLayout");
   } else {
      spv_run("wgexp_scalar", "16 invocations, scalar layout struct { float; vec3; }[16] aliased with uint[64]",
              vkcompute_wgexp_scalar_spv, sizeof(vkcompute_wgexp_scalar_spv), &words64, 1, 1, NULL, NULL,
              check_wgexp_scalar);
   }

   g_spv_size_n = g.wg_max / 8u;
   if (!g.up_ok) {
      /* 两个块都不带 Aliased，需要 UntypedPointersKHR 能力才合法 */
      report_skip("wgexp_size", "VK_KHR_shader_untyped_pointers");
   } else if (g_spv_size_n == 0) {
      /* maxComputeSharedMemorySize 小于 8 字节时 N 为 0，数组为空，无法核对 */
      snprintf(size_skip, sizeof(size_skip), "maxComputeSharedMemorySize=%u below 8", g.wg_max);
      report_skip("wgexp_size", size_skip);
   } else {
      VkSpecializationMapEntry entry;
      memset(&entry, 0, sizeof(entry));
      entry.constantID = 0;
      entry.offset = 0;
      entry.size = sizeof(uint32_t);
      VkSpecializationInfo spec;
      memset(&spec, 0, sizeof(spec));
      spec.mapEntryCount = 1;
      spec.pMapEntries = &entry;
      spec.dataSize = sizeof(uint32_t);
      spec.pData = &g_spv_size_n;
      const VkDeviceSize size_bytes = (VkDeviceSize)g_spv_size_n * 8u;
      char desc[96];
      snprintf(desc, sizeof(desc), "two blocks of %u words each, %u bytes total, maxComputeSharedMemorySize=%u",
               g_spv_size_n, (uint32_t)size_bytes, g.wg_max);
      spv_run("wgexp_size", desc, vkcompute_wgexp_size_spv, sizeof(vkcompute_wgexp_size_spv), &size_bytes, 1,
              1, &spec, NULL, check_wgexp_size);
   }
   fflush(stdout);
}

static void
test_untyped(void)
{
   const VkDeviceSize words64 = 64u * 4u;
   const VkDeviceSize two[2] = {64u * 4u, 64u * 4u};

   printf("-- test untyped: VK_KHR_shader_untyped_pointers, type punning, element-stride pointer chain,\n"
          "   u8vec4 read through an untyped pointer and an untyped variable in Workgroup storage\n");
   if (g.untyped_skip != NULL) {
      static const char *const names[] = {"untyped_pun", "untyped_ptr_chain", "untyped_u8vec4", "untyped_wgvar"};
      for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
         report_skip(names[i], g.untyped_skip);
      return;
   }

   spv_run("untyped_pun", "64 invocations, uint-addressed buffer read and written as float", vkcompute_untyped_pun_spv,
           sizeof(vkcompute_untyped_pun_spv), &words64, 1, 1, NULL, fill_untyped_pun, check_untyped_pun);

   if (!g.vp_ok) {
      report_skip("untyped_ptr_chain", "variablePointersStorageBuffer");
   } else {
      spv_run("untyped_ptr_chain", "64 invocations, OpUntypedPtrAccessChainKHR with a 4-byte element stride",
              vkcompute_untyped_ptr_chain_spv, sizeof(vkcompute_untyped_ptr_chain_spv), two, 2, 1, NULL,
              fill_untyped_ptr_chain, check_untyped_ptr_chain);
   }

   if (!g.int8_ok) {
      report_skip("untyped_u8vec4", "shaderInt8");
   } else if (!g.sb8_ok) {
      report_skip("untyped_u8vec4", "storageBuffer8BitAccess");
   } else {
      spv_run("untyped_u8vec4", "64 invocations, u8vec4 read through an untyped pointer and packed back to uint",
              vkcompute_untyped_u8vec4_spv, sizeof(vkcompute_untyped_u8vec4_spv), two, 2, 1, NULL,
              fill_untyped_u8vec4, check_untyped_u8vec4);
   }

   if (g.wgexp_skip != NULL) {
      /* Workgroup 存储上的无类型变量用显式布局块，要工作组内存显式布局的扩展与主特性 */
      report_skip("untyped_wgvar", g.wgexp_skip);
   } else {
      spv_run("untyped_wgvar", "64 invocations, untyped variable over a Workgroup block with a barrier",
              vkcompute_untyped_wgvar_spv, sizeof(vkcompute_untyped_wgvar_spv), &words64, 1, 1, NULL, NULL,
              check_untyped_wgvar);
   }
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * -cmat：协作矩阵的乘加，按设备报的属性逐组核对
 * ------------------------------------------------------------------------------------------------------------------ */
/* 五份着色器的类型组合与可用性。available 为 0 时 missing 写明缺的特性，相关属性各记一行 SKIP。
 * a_bytes/c_bytes 是 A、B 与 C 的元素字节数，ab_pack/c_pack 是 A、B 与 C 的行距单位里的元素数：
 * 四份标量指针的着色器都是 1，第五份把 A、B 的缓冲声明成 uvec2（4 个半精度一个字）、C 声明成 uint
 * （2 个半精度），行距按指针目标给。 */
/* 取值与 cmat_recipe.h 的 enum cmat_recipe_kind 同序同值（静态断言在配方包装处）。 */
enum cmat_kind { CMAT_F32, CMAT_F16, CMAT_S8, CMAT_U8, CMAT_F16ACC, CMAT_KIND_COUNT };

struct cmat_shader {
   const char *name; /* TEST 行里的类型名 */
   VkComponentTypeKHR a, b, c, result;
   const uint32_t *spv;
   size_t spv_bytes;
   uint32_t a_bytes, c_bytes; /* A、B 与 C 的元素字节数 */
   uint32_t ab_pack, c_pack;  /* A、B 与 C 的行距单位里的元素数 */
   int available;
   const char *missing;
};

static struct cmat_shader g_cmat_shaders[CMAT_KIND_COUNT] = {
   {"f32", VK_COMPONENT_TYPE_FLOAT32_KHR, VK_COMPONENT_TYPE_FLOAT32_KHR, VK_COMPONENT_TYPE_FLOAT32_KHR,
    VK_COMPONENT_TYPE_FLOAT32_KHR, vkcompute_cmat_f32_spv, sizeof(vkcompute_cmat_f32_spv), 4, 4, 1, 1, 0, NULL},
   {"f16", VK_COMPONENT_TYPE_FLOAT16_KHR, VK_COMPONENT_TYPE_FLOAT16_KHR, VK_COMPONENT_TYPE_FLOAT32_KHR,
    VK_COMPONENT_TYPE_FLOAT32_KHR, vkcompute_cmat_f16_spv, sizeof(vkcompute_cmat_f16_spv), 2, 4, 1, 1, 0, NULL},
   {"s8", VK_COMPONENT_TYPE_SINT8_KHR, VK_COMPONENT_TYPE_SINT8_KHR, VK_COMPONENT_TYPE_SINT32_KHR,
    VK_COMPONENT_TYPE_SINT32_KHR, vkcompute_cmat_s8_spv, sizeof(vkcompute_cmat_s8_spv), 1, 4, 1, 1, 0, NULL},
   {"u8", VK_COMPONENT_TYPE_UINT8_KHR, VK_COMPONENT_TYPE_UINT8_KHR, VK_COMPONENT_TYPE_UINT32_KHR,
    VK_COMPONENT_TYPE_UINT32_KHR, vkcompute_cmat_u8_spv, sizeof(vkcompute_cmat_u8_spv), 1, 4, 1, 1, 0, NULL},
   /* f16 的 A、B 与 f16 的累加矩阵，A、B 走 uvec2、C 走 uint（ncnn 的 *_cm.comp 一族的取法）。 */
   {"f16acc", VK_COMPONENT_TYPE_FLOAT16_KHR, VK_COMPONENT_TYPE_FLOAT16_KHR, VK_COMPONENT_TYPE_FLOAT16_KHR,
    VK_COMPONENT_TYPE_FLOAT16_KHR, vkcompute_cmat_f16acc_spv, sizeof(vkcompute_cmat_f16acc_spv), 2, 2, 4, 2, 0, NULL},
};

/* 建设备之前记下的属性表与要启用的特性。g_cmat_features 链进 VkDeviceCreateInfo。 */
static VkPhysicalDeviceCooperativeMatrixFeaturesKHR g_cmat_features;
static uint32_t g_cmat_subgroup;
static int g_cmat_have_float16; /* 设备报出 shaderFloat16 */
static int g_cmat_have_sb16;    /* 设备报出 storageBuffer16BitAccess */
static int g_cmat_have_int8;    /* 设备报出 shaderInt8 */
static int g_cmat_have_sb8;     /* 设备报出 storageBuffer8BitAccess */
static int g_cmat_have_vmm;     /* 设备报出 vulkanMemoryModel（着色器的 OpMemoryModel Logical Vulkan 要） */
static int g_cmat_have_m4;      /* 设备报出 maintenance4（LocalSizeId 要，Vulkan 1.3 起是核心特性位） */
static PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR;

/* 当前一次运行用的属性与布局：fill_cmat 与 check_cmat 由 spv_run 回调，只能经全局量取值 */
static uint32_t g_cmat_m, g_cmat_n, g_cmat_k;
static int g_cmat_kind_cur;
static int g_cmat_layout; /* 0 = 行主序，1 = 列主序 */
static VkDeviceSize g_cmat_stride[3];

static const char *
cmat_type_name(VkComponentTypeKHR t)
{
   switch (t) {
   case VK_COMPONENT_TYPE_FLOAT16_KHR: return "f16";
   case VK_COMPONENT_TYPE_FLOAT32_KHR: return "f32";
   case VK_COMPONENT_TYPE_FLOAT64_KHR: return "f64";
   case VK_COMPONENT_TYPE_SINT8_KHR: return "s8";
   case VK_COMPONENT_TYPE_SINT16_KHR: return "s16";
   case VK_COMPONENT_TYPE_SINT32_KHR: return "s32";
   case VK_COMPONENT_TYPE_SINT64_KHR: return "s64";
   case VK_COMPONENT_TYPE_UINT8_KHR: return "u8";
   case VK_COMPONENT_TYPE_UINT16_KHR: return "u16";
   case VK_COMPONENT_TYPE_UINT32_KHR: return "u32";
   case VK_COMPONENT_TYPE_UINT64_KHR: return "u64";
   case VK_COMPONENT_TYPE_BFLOAT16_KHR: return "bf16";
   default: return "other";
   }
}

/* 建设备之前查明扩展、主特性、四个着色器要的特性、subgroupSize 与属性表。
 * 缺扩展或主特性时整组跳过（原因记在 g.cmat_skip），设备照建，缺省三项照运行。 */
static void
query_cmat_caps(const VkPhysicalDeviceProperties *props)
{
   static char reason[128];
   static char f16_missing[64], int8_missing[64];
   VkPhysicalDeviceFeatures2 f2;
   VkPhysicalDeviceVulkan11Features v11;
   VkPhysicalDeviceVulkan12Features v12;
   VkPhysicalDeviceVulkan13Features v13;
   VkPhysicalDeviceSubgroupProperties sg;
   VkPhysicalDeviceProperties2 p2;
   uint32_t n = 0;

   memset(&g_cmat_features, 0, sizeof(g_cmat_features));
   g_cmat_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR;
   g.cmat_skip = NULL;
   g_cmat_prop_count = 0;
   g_cmat_subgroup = 0;
   g_cmat_have_float16 = 0;
   g_cmat_have_sb16 = 0;
   g_cmat_have_int8 = 0;
   g_cmat_have_sb8 = 0;
   g_cmat_have_vmm = 0;
   g_cmat_have_m4 = 0;
   for (int i = 0; i < CMAT_KIND_COUNT; i++) {
      g_cmat_shaders[i].available = 0;
      g_cmat_shaders[i].missing = NULL;
   }
   if (!g.cmat_test)
      return;

   if (g_instance_api < VK_API_VERSION_1_3 || props->apiVersion < VK_API_VERSION_1_3) {
      snprintf(reason, sizeof(reason), "needs Vulkan 1.3 (instance %u.%u, device %u.%u)",
               VK_API_VERSION_MAJOR(g_instance_api), VK_API_VERSION_MINOR(g_instance_api),
               VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
      g.cmat_skip = reason;
      goto summary;
   }
   if (!device_has_extension(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME)) {
      g.cmat_skip = "no-extension";
      goto summary;
   }

   memset(&sg, 0, sizeof(sg));
   sg.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
   memset(&p2, 0, sizeof(p2));
   p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
   p2.pNext = &sg;
   vkGetPhysicalDeviceProperties2(g.pd, &p2);
   g_cmat_subgroup = sg.subgroupSize;

   memset(&v11, 0, sizeof(v11));
   v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
   memset(&v12, 0, sizeof(v12));
   v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   memset(&v13, 0, sizeof(v13));
   v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
   memset(&f2, 0, sizeof(f2));
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = &g_cmat_features;
   g_cmat_features.pNext = &v12;
   v12.pNext = &v11;
   v11.pNext = &v13;
   vkGetPhysicalDeviceFeatures2(g.pd, &f2);

   g_cmat_have_float16 = v12.shaderFloat16 == VK_TRUE;
   g_cmat_have_sb16 = v11.storageBuffer16BitAccess == VK_TRUE;
   g_cmat_have_int8 = v12.shaderInt8 == VK_TRUE;
   g_cmat_have_sb8 = v12.storageBuffer8BitAccess == VK_TRUE;
   g_cmat_have_vmm = v12.vulkanMemoryModel == VK_TRUE;
   g_cmat_have_m4 = v13.maintenance4 == VK_TRUE;

   if (!g_cmat_features.cooperativeMatrix) {
      g.cmat_skip = "cooperativeMatrix=VK_FALSE";
      goto summary;
   }
   if (!g_cmat_have_vmm) {
      g.cmat_skip = "vulkanMemoryModel";
      goto summary;
   }
   if (!g_cmat_have_m4) {
      g.cmat_skip = "maintenance4 (LocalSizeId)";
      goto summary;
   }

   g_cmat_shaders[CMAT_F32].available = 1;
   if (g_cmat_have_float16 && g_cmat_have_sb16) {
      g_cmat_shaders[CMAT_F16].available = 1;
      /* f16 的累加矩阵也是 f16（ncnn 的路径）：要的仍是 shaderFloat16 与
       * storageBuffer16BitAccess，A、B 的 uvec2 与 C 的 uint 缓冲不多要特性。 */
      g_cmat_shaders[CMAT_F16ACC].available = 1;
   } else {
      snprintf(f16_missing, sizeof(f16_missing), "%s",
               !g_cmat_have_float16 ? "shaderFloat16" : "storageBuffer16BitAccess");
      g_cmat_shaders[CMAT_F16].missing = f16_missing;
      g_cmat_shaders[CMAT_F16ACC].missing = f16_missing;
   }
   if (g_cmat_have_int8 && g_cmat_have_sb8) {
      g_cmat_shaders[CMAT_S8].available = 1;
      g_cmat_shaders[CMAT_U8].available = 1;
   } else {
      snprintf(int8_missing, sizeof(int8_missing), "%s",
               !g_cmat_have_int8 ? "shaderInt8" : "storageBuffer8BitAccess");
      g_cmat_shaders[CMAT_S8].missing = int8_missing;
      g_cmat_shaders[CMAT_U8].missing = int8_missing;
   }

   vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR =
      (PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR)vkGetInstanceProcAddr(
         g.inst, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR");
   if (vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR == NULL) {
      g.cmat_skip = "no vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR entry point";
      goto summary;
   }
   VkResult r = vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR(g.pd, &n, NULL);
   if (r != VK_SUCCESS) {
      snprintf(reason, sizeof(reason), "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR -> %s",
               vk_result_str(r));
      g.cmat_skip = reason;
      goto summary;
   }
   if (n != 0) {
      g_cmat_props = (VkCooperativeMatrixPropertiesKHR *)calloc(n, sizeof(*g_cmat_props));
      if (g_cmat_props == NULL) {
         g.cmat_skip = "host allocation failed for the property list";
         goto summary;
      }
      for (uint32_t i = 0; i < n; i++)
         g_cmat_props[i].sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR;
      r = vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR(g.pd, &n, g_cmat_props);
      if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
         snprintf(reason, sizeof(reason), "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR -> %s",
                  vk_result_str(r));
         g.cmat_skip = reason;
         goto summary;
      }
      g_cmat_prop_count = n;
   }
   if (g_cmat_prop_count == 0) {
      g.cmat_skip = "0 cooperative matrix property sets";
      goto summary;
   }
   /* 主特性可用才在建设备时打开它；扩展名与特性结构由 main 链进 VkDeviceCreateInfo。 */
   g_cmat_features.cooperativeMatrix = VK_TRUE;
   g_cmat_features.cooperativeMatrixRobustBufferAccess = VK_FALSE;

summary:
   {
      uint32_t per[CMAT_KIND_COUNT] = {0}, other = 0;
      for (uint32_t i = 0; i < g_cmat_prop_count; i++) {
         const VkCooperativeMatrixPropertiesKHR *p = &g_cmat_props[i];
         int kind = -1;
         for (int k = 0; k < CMAT_KIND_COUNT; k++) {
            const struct cmat_shader *sh = &g_cmat_shaders[k];
            if (p->scope == VK_SCOPE_SUBGROUP_KHR && p->AType == sh->a && p->BType == sh->b &&
                p->CType == sh->c && p->ResultType == sh->result) {
               kind = k;
               break;
            }
         }
         if (kind < 0)
            other++;
         else
            per[kind]++;
      }
      printf("  cmat: cooperativeMatrix=%u, subgroupSize=%u, %u property set(s): f32=%u f16=%u s8=%u u8=%u "
             "f16acc=%u other=%u%s\n",
             (unsigned)g_cmat_features.cooperativeMatrix, g_cmat_subgroup, g_cmat_prop_count, per[CMAT_F32],
             per[CMAT_F16], per[CMAT_S8], per[CMAT_U8], per[CMAT_F16ACC], other,
             g.cmat_skip != NULL ? " (the tests will be skipped)" : "");
      if (g.cmat_skip != NULL)
         printf("  cmat: skipped because %s\n", g.cmat_skip);
      fflush(stdout);
   }
}

/* 配方与期望的 fp16 编码都在 cmat_recipe.h 里，与 panvk 的主机单测 panvk_cmat_lower
 * （第 6 项 test_packed_pointer_cases）用同一份：两边的填充与期望出自同一处，不再各写一套。
 * 两边各写一套时这里只有 9 个表项（|v| ≤ 8），f16 累加矩阵的和最大到 516，按和取表
 * 越界后的 0x0000 成了期望值。 */
_Static_assert((int)CMAT_KIND_COUNT == (int)CMAT_RECIPE_KIND_COUNT, "配方与着色器表的类型组数不一致");
_Static_assert((int)CMAT_F16ACC == (int)CMAT_RECIPE_F16ACC, "配方与着色器表的类型组顺序不一致");
/* s8 与 u8 的配方若换了顺序，既有的 TEST cmat_s8_* / cmat_u8_* 十项会跟着错，故一并锁住。 */
_Static_assert((int)CMAT_S8 == (int)CMAT_RECIPE_S8 && (int)CMAT_U8 == (int)CMAT_RECIPE_U8 &&
                  (int)CMAT_F32 == (int)CMAT_RECIPE_F32 && (int)CMAT_F16 == (int)CMAT_RECIPE_F16,
               "配方与着色器表的 s8/u8/f32/f16 顺序不一致");

static int
cmat_a_value(uint32_t r, uint32_t c)
{
   return cmat_recipe_a(g_cmat_kind_cur, r, c);
}

static int
cmat_b_value(uint32_t k, uint32_t c)
{
   return cmat_recipe_b(g_cmat_kind_cur, k, c);
}

static int
cmat_c_value(uint32_t r, uint32_t c)
{
   return cmat_recipe_c(g_cmat_kind_cur, r, c);
}

/* 行主序按行取、列主序按列取：逻辑元素 (row, col) 在缓冲里的下标 */
static uint32_t
cmat_index(uint32_t row, uint32_t col, VkDeviceSize stride)
{
   return g_cmat_layout == 0 ? row * (uint32_t)stride + col : col * (uint32_t)stride + row;
}

/* 缓冲里放的位模式：A、B、C 的值都是整数，编码在 cmat_recipe.h（|v| ≤ 2048 精确）。 */
static uint16_t
cmat_f16_bits(int v)
{
   return cmat_recipe_f16_bits(v);
}

/* 三个缓冲按当前类型与布局填初值：A（M×K）、B（K×N）、C（M×N）之外的填充字节留 0 */
static void
fill_cmat(struct host_buf *b)
{
   for (uint32_t i = 0; i < 3; i++)
      memset(b[i].map, 0, (size_t)b[i].bytes);

   switch (g_cmat_kind_cur) {
   case CMAT_F32: {
      float *a = (float *)b[0].map, *bb = (float *)b[1].map, *c = (float *)b[2].map;
      for (uint32_t r = 0; r < g_cmat_m; r++) {
         for (uint32_t col = 0; col < g_cmat_k; col++)
            a[cmat_index(r, col, g_cmat_stride[0])] = (float)cmat_a_value(r, col);
         for (uint32_t col = 0; col < g_cmat_n; col++)
            c[cmat_index(r, col, g_cmat_stride[2])] = (float)cmat_c_value(r, col);
      }
      for (uint32_t col = 0; col < g_cmat_k; col++)
         for (uint32_t r = 0; r < g_cmat_n; r++)
            bb[cmat_index(col, r, g_cmat_stride[1])] = (float)cmat_b_value(col, r);
      break;
   }
   case CMAT_F16: {
      uint16_t *a = (uint16_t *)b[0].map, *bb = (uint16_t *)b[1].map;
      float *c = (float *)b[2].map;
      for (uint32_t r = 0; r < g_cmat_m; r++) {
         for (uint32_t col = 0; col < g_cmat_k; col++)
            a[cmat_index(r, col, g_cmat_stride[0])] = cmat_f16_bits(cmat_a_value(r, col));
         for (uint32_t col = 0; col < g_cmat_n; col++)
            c[cmat_index(r, col, g_cmat_stride[2])] = (float)cmat_c_value(r, col);
      }
      for (uint32_t col = 0; col < g_cmat_k; col++)
         for (uint32_t r = 0; r < g_cmat_n; r++)
            bb[cmat_index(col, r, g_cmat_stride[1])] = cmat_f16_bits(cmat_b_value(col, r));
      break;
   }
   case CMAT_F16ACC: {
      uint16_t *a = (uint16_t *)b[0].map, *bb = (uint16_t *)b[1].map;
      uint16_t *c = (uint16_t *)b[2].map;
      for (uint32_t r = 0; r < g_cmat_m; r++) {
         for (uint32_t col = 0; col < g_cmat_k; col++)
            a[cmat_index(r, col, g_cmat_stride[0])] = cmat_f16_bits(cmat_a_value(r, col));
         for (uint32_t col = 0; col < g_cmat_n; col++)
            c[cmat_index(r, col, g_cmat_stride[2])] = cmat_f16_bits(cmat_c_value(r, col));
      }
      for (uint32_t col = 0; col < g_cmat_k; col++)
         for (uint32_t r = 0; r < g_cmat_n; r++)
            bb[cmat_index(col, r, g_cmat_stride[1])] = cmat_f16_bits(cmat_b_value(col, r));
      break;
   }
   case CMAT_S8: {
      int8_t *a = (int8_t *)b[0].map, *bb = (int8_t *)b[1].map;
      int32_t *c = (int32_t *)b[2].map;
      for (uint32_t r = 0; r < g_cmat_m; r++) {
         for (uint32_t col = 0; col < g_cmat_k; col++)
            a[cmat_index(r, col, g_cmat_stride[0])] = (int8_t)cmat_a_value(r, col);
         for (uint32_t col = 0; col < g_cmat_n; col++)
            c[cmat_index(r, col, g_cmat_stride[2])] = (int32_t)cmat_c_value(r, col);
      }
      for (uint32_t col = 0; col < g_cmat_k; col++)
         for (uint32_t r = 0; r < g_cmat_n; r++)
            bb[cmat_index(col, r, g_cmat_stride[1])] = (int8_t)cmat_b_value(col, r);
      break;
   }
   default: {
      uint8_t *a = (uint8_t *)b[0].map, *bb = (uint8_t *)b[1].map;
      uint32_t *c = (uint32_t *)b[2].map;
      for (uint32_t r = 0; r < g_cmat_m; r++) {
         for (uint32_t col = 0; col < g_cmat_k; col++)
            a[cmat_index(r, col, g_cmat_stride[0])] = (uint8_t)cmat_a_value(r, col);
         for (uint32_t col = 0; col < g_cmat_n; col++)
            c[cmat_index(r, col, g_cmat_stride[2])] = (uint32_t)cmat_c_value(r, col);
      }
      for (uint32_t col = 0; col < g_cmat_k; col++)
         for (uint32_t r = 0; r < g_cmat_n; r++)
            bb[cmat_index(col, r, g_cmat_stride[1])] = (uint8_t)cmat_b_value(col, r);
      break;
   }
   }
}

/* 主机按朴素三重循环算期望，逐元素与读回的 C 比较。f32 与 f16 的输出是 32 位浮点，输入与和都精确；
 * s8 与 u8 的输出是 32 位整数。 */
static uint32_t
check_cmat(struct host_buf *b, char *detail, size_t len)
{
   uint32_t bad = 0;

   for (uint32_t r = 0; r < g_cmat_m; r++) {
      for (uint32_t col = 0; col < g_cmat_n; col++) {
         double acc = (double)cmat_c_value(r, col);
         for (uint32_t k = 0; k < g_cmat_k; k++)
            acc += (double)cmat_a_value(r, k) * (double)cmat_b_value(k, col);
         const uint32_t at = cmat_index(r, col, g_cmat_stride[2]);
         int ok = 0;
         uint32_t want32 = 0, got32 = 0;
         switch (g_cmat_kind_cur) {
         case CMAT_F16ACC: {
            /* 累加矩阵也是 f16：输入取小整数时整条和是 f16 里精确的整数，期望值按精确和
             * 取位模式，与"每片 K 收敛一次"的次序无关。配方改了、和超出 fp16 的精确整数
             * 范围时当场报错：越界时 cmat_recipe_f16_bits 只给 ±inf，不会给出看着像数的位
             * 模式（此前按越界的表项取期望，板上 C[0][0] 报 18.0 而期望 0x0000）。 */
            const uint16_t *c = (const uint16_t *)b[2].map;
            if (!cmat_recipe_f16_exact((int)acc)) {
               if (bad == 0)
                  snprintf(detail, len,
                           "C[%u][%u] (%s-major stride %u): the recipe sum %d is not exact in "
                           "fp16, the recipe is wrong",
                           r, col, g_cmat_layout == 0 ? "row" : "column",
                           (uint32_t)g_cmat_stride[2], (int)acc);
               bad++;
               continue;
            }
            got32 = c[at];
            want32 = cmat_f16_bits((int)acc);
            ok = got32 == want32;
            break;
         }
         case CMAT_F32:
         case CMAT_F16: {
            const float *c = (const float *)b[2].map;
            want32 = f32_bits((float)acc);
            got32 = f32_bits(c[at]);
            ok = want32 == got32;
            break;
         }
         case CMAT_S8: {
            const int32_t *c = (const int32_t *)b[2].map;
            ok = c[at] == (int32_t)acc;
            got32 = (uint32_t)c[at];
            want32 = (uint32_t)(int32_t)acc;
            break;
         }
         default: {
            const uint32_t *c = (const uint32_t *)b[2].map;
            ok = c[at] == (uint32_t)acc;
            got32 = c[at];
            want32 = (uint32_t)acc;
            break;
         }
         }
         if (ok)
            continue;
         if (bad == 0) {
            char head[96];
            snprintf(head, sizeof(head), "C[%u][%u] (%s-major stride %u): ", r, col,
                     g_cmat_layout == 0 ? "row" : "column", (uint32_t)g_cmat_stride[2]);
            if (g_cmat_kind_cur == CMAT_F32 || g_cmat_kind_cur == CMAT_F16)
               snprintf(detail, len, "%s0x%08x want 0x%08x (float)", head, got32, want32);
            else if (g_cmat_kind_cur == CMAT_F16ACC)
               snprintf(detail, len, "%s0x%04x want 0x%04x (float16)", head, got32, want32);
            else if (g_cmat_kind_cur == CMAT_S8)
               snprintf(detail, len, "%s%d want %d (int32)", head, (int)got32, (int)want32);
            else
               snprintf(detail, len, "%s%u want %u (uint32)", head, got32, want32);
         }
         bad++;
      }
   }
   return bad;
}

/* 一组属性的一种布局：按 M、N、K 与布局算三个行距与缓冲字节数，填 8 个特化常量（0 局部大小、1 M、
 * 2 N、3 K、4 布局、5～7 三个行距），派发一个工作组。 */
static void
cmat_run(const struct cmat_shader *sh, const char *name, uint32_t m, uint32_t n, uint32_t k, int layout)
{
   VkSpecializationMapEntry entries[8];
   uint32_t spec[8];
   VkSpecializationInfo si;
   VkDeviceSize bytes[3];
   char desc[128];
   uint32_t elems[3];

   g_cmat_m = m;
   g_cmat_n = n;
   g_cmat_k = k;
   g_cmat_kind_cur = (int)(sh - g_cmat_shaders);
   g_cmat_layout = layout;

   if (layout == 0) {
      g_cmat_stride[0] = k + 4u;
      g_cmat_stride[1] = n + 4u;
      g_cmat_stride[2] = n + 4u;
      elems[0] = m;
      elems[1] = k;
      elems[2] = m;
   } else {
      g_cmat_stride[0] = m + 4u;
      g_cmat_stride[1] = k + 4u;
      g_cmat_stride[2] = m + 4u;
      elems[0] = k;
      elems[1] = n;
      elems[2] = n;
   }
   /* 行距以指针目标为单位（uvec2 是 4 个半精度、uint 是 2 个、标量是 1 个）：填进特化常量
    * 之前先把行距补到目标元素数的整数倍，再除以它。缓冲大小按元素算，落进 uvec2/uint 数组
    * 时两种排布相同；起点对齐取 16 字节。 */
   const uint32_t packs[3] = {sh->ab_pack, sh->ab_pack, sh->c_pack};
   for (unsigned i = 0; i < 3; i++)
      g_cmat_stride[i] = (g_cmat_stride[i] + packs[i] - 1) / packs[i] * packs[i];
   elems[0] *= (uint32_t)g_cmat_stride[0];
   elems[1] *= (uint32_t)g_cmat_stride[1];
   elems[2] *= (uint32_t)g_cmat_stride[2];

   const uint32_t elem_bytes = sh->a_bytes;
   const uint32_t out_bytes = sh->c_bytes;
   bytes[0] = (((VkDeviceSize)elems[0] * elem_bytes) + 15u) & ~(VkDeviceSize)15u;
   bytes[1] = (((VkDeviceSize)elems[1] * elem_bytes) + 15u) & ~(VkDeviceSize)15u;
   bytes[2] = (((VkDeviceSize)elems[2] * out_bytes) + 15u) & ~(VkDeviceSize)15u;

   spec[0] = g_cmat_subgroup;
   spec[1] = m;
   spec[2] = n;
   spec[3] = k;
   spec[4] = (uint32_t)layout;
   spec[5] = (uint32_t)(g_cmat_stride[0] / sh->ab_pack);
   spec[6] = (uint32_t)(g_cmat_stride[1] / sh->ab_pack);
   spec[7] = (uint32_t)(g_cmat_stride[2] / sh->c_pack);
   for (uint32_t i = 0; i < 8; i++) {
      entries[i].constantID = i;
      entries[i].offset = i * sizeof(uint32_t);
      entries[i].size = sizeof(uint32_t);
   }
   memset(&si, 0, sizeof(si));
   si.mapEntryCount = 8;
   si.pMapEntries = entries;
   si.dataSize = 8 * sizeof(uint32_t);
   si.pData = spec;

   snprintf(desc, sizeof(desc), "%s %ux%ux%u, %s-major, strides %u/%u/%u", sh->name, m, n, k,
            layout == 0 ? "row" : "column", spec[5], spec[6], spec[7]);
   spv_run(name, desc, sh->spv, sh->spv_bytes, bytes, 3, 1, &si, fill_cmat, check_cmat);
}

static void
test_cmat(void)
{
   printf("-- test cmat: VK_KHR_cooperative_matrix, one matmul per device property set, row-major and "
          "column-major\n");
   if (g.cmat_skip != NULL) {
      report_skip("cmat", g.cmat_skip);
      return;
   }

   for (uint32_t i = 0; i < g_cmat_prop_count; i++) {
      const VkCooperativeMatrixPropertiesKHR *p = &g_cmat_props[i];
      int kind = -1;
      if (p->scope == VK_SCOPE_SUBGROUP_KHR) {
         for (int k = 0; k < CMAT_KIND_COUNT && kind < 0; k++) {
            const struct cmat_shader *sh = &g_cmat_shaders[k];
            if (p->AType == sh->a && p->BType == sh->b && p->CType == sh->c && p->ResultType == sh->result)
               kind = k;
         }
      }
      if (kind < 0) {
         char name[64];
         snprintf(name, sizeof(name), "cmat_%s_%ux%ux%u", cmat_type_name(p->AType), p->MSize, p->NSize,
                  p->KSize);
         report_skip(name, "no-shader");
         continue;
      }
      const struct cmat_shader *sh = &g_cmat_shaders[kind];
      if (!sh->available) {
         char name[64];
         snprintf(name, sizeof(name), "cmat_%s_%ux%ux%u", sh->name, p->MSize, p->NSize, p->KSize);
         report_skip(name, sh->missing);
         continue;
      }
      for (int layout = 0; layout < 2; layout++) {
         char name[64];
         snprintf(name, sizeof(name), "cmat_%s_%ux%ux%u_%s", sh->name, p->MSize, p->NSize, p->KSize,
                  layout == 0 ? "row" : "col");
         cmat_run(sh, name, p->MSize, p->NSize, p->KSize, layout);
      }
   }

   /* ncnn 的取法：f16 的 A、B 与 f16 的累加矩阵，A、B 的缓冲是 uvec2 数组、C 是 uint 数组
    * （src/layer/vulkan/shader/gemm_cm.comp 一族），行距按指针目标给。属性表只报 f16 的乘加
    * 配 f32 的累加，这一组属性里没有，按 ncnn 的两组形状固定补上；16×32×32 同时是非方阵、
    * 沿 M 与 N 各多片 tile 的一例。设备缺 f16 或 16 位存储时记一行 SKIP。 */
   {
      static const struct {
         uint32_t m, n, k;
      } cmat_f16acc_shapes[] = { {4, 8, 8}, {16, 32, 32} };
      const struct cmat_shader *acc = &g_cmat_shaders[CMAT_F16ACC];

      if (!acc->available) {
         report_skip("cmat_f16acc", acc->missing);
      } else {
         for (unsigned i = 0; i < sizeof(cmat_f16acc_shapes) / sizeof(cmat_f16acc_shapes[0]); i++) {
            for (int layout = 0; layout < 2; layout++) {
               char name[64];
               snprintf(name, sizeof(name), "cmat_%s_%ux%ux%u_%s", acc->name, cmat_f16acc_shapes[i].m,
                        cmat_f16acc_shapes[i].n, cmat_f16acc_shapes[i].k, layout == 0 ? "row" : "col");
               cmat_run(acc, name, cmat_f16acc_shapes[i].m, cmat_f16acc_shapes[i].n,
                        cmat_f16acc_shapes[i].k, layout);
            }
         }
      }
   }
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * -copyind：VK_KHR_copy_memory_indirect 的内存到内存间接拷贝
 * ------------------------------------------------------------------------------------------------------------------ */
/* 判据与数据：源数据按 src[i] = i × 2654435761 ⊕ 0xC0FFEE01 在主机生成，目的区前后各 64 字节哨兵 0xA5。
 * 命令结构是 VkCopyMemoryIndirectCommandKHR（两个 64 位地址与一个 64 位大小），地址与大小只保证 4 字节对齐，
 * 驱动按 32 位字读，因此命令区起点可以只 4 字节对齐（模 8 余 4）。 */
#define COPYIND_SEED 0xC0FFEE01u
#define COPYIND_SENTINEL 0xA5u
#define COPYIND_GUARD 64u
#define COPYIND_BW_BYTES (16u * 1024u * 1024u)

static VkPhysicalDeviceCopyMemoryIndirectFeaturesKHR g_copyind_features;
static int g_copyind_ext;         /* 设备扩展表里有 VK_KHR_copy_memory_indirect */
static int g_copyind_ok;          /* 扩展、indirectMemoryCopy、bufferDeviceAddress 与 synchronization2 齐全 */
static int g_copyind_queue_bad;   /* supportedQueues 不含计算位：记 FAIL 而不是 SKIP */
static VkQueueFlags g_copyind_queues;
static PFN_vkCmdCopyMemoryIndirectKHR vkCmdCopyMemoryIndirectKHR;
static PFN_vkGetBufferDeviceAddress vkGetBufferDeviceAddress;
static PFN_vkCmdPipelineBarrier2 vkCmdPipelineBarrier2;

struct copyind_res {
   struct host_buf src, dst, cmd;
   VkDeviceAddress src_addr, dst_addr, cmd_addr;
   VkQueryPool qpool;
};
static struct copyind_res g_copyind;

/* 建设备之前查明扩展、特性与 supportedQueues。缺扩展或特性时整组记 SKIP（原因在 g.copyind_skip）；
 * supportedQueues 不含计算位时不记 SKIP：扩展报出却不能在计算队列上用，是驱动的不符，测试按 FAIL 记。 */
static void
query_copyind_caps(const VkPhysicalDeviceProperties *props)
{
   static char reason[160];
   VkPhysicalDeviceFeatures2 f2;
   VkPhysicalDeviceVulkan12Features v12;
   VkPhysicalDeviceVulkan13Features v13;
   VkPhysicalDeviceCopyMemoryIndirectPropertiesKHR cp;
   VkPhysicalDeviceProperties2 p2;

   memset(&g_copyind_features, 0, sizeof(g_copyind_features));
   g_copyind_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COPY_MEMORY_INDIRECT_FEATURES_KHR;
   g.copyind_skip = NULL;
   g_copyind_ext = 0;
   g_copyind_ok = 0;
   g_copyind_queue_bad = 0;
   g_copyind_queues = 0;
   if (!g.copyind_test)
      return;

   if (g_instance_api < VK_API_VERSION_1_3 || props->apiVersion < VK_API_VERSION_1_3) {
      snprintf(reason, sizeof(reason), "needs Vulkan 1.3 (instance %u.%u, device %u.%u)",
               VK_API_VERSION_MAJOR(g_instance_api), VK_API_VERSION_MINOR(g_instance_api),
               VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
      g.copyind_skip = reason;
      goto summary;
   }
   g_copyind_ext = device_has_extension(VK_KHR_COPY_MEMORY_INDIRECT_EXTENSION_NAME);
   if (!g_copyind_ext) {
      g.copyind_skip = "no VK_KHR_copy_memory_indirect";
      goto summary;
   }

   memset(&v12, 0, sizeof(v12));
   v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   memset(&v13, 0, sizeof(v13));
   v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
   memset(&f2, 0, sizeof(f2));
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = &g_copyind_features;
   g_copyind_features.pNext = &v12;
   v12.pNext = &v13;
   vkGetPhysicalDeviceFeatures2(g.pd, &f2);

   memset(&cp, 0, sizeof(cp));
   cp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COPY_MEMORY_INDIRECT_PROPERTIES_KHR;
   memset(&p2, 0, sizeof(p2));
   p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
   p2.pNext = &cp;
   vkGetPhysicalDeviceProperties2(g.pd, &p2);
   g_copyind_queues = cp.supportedQueues;

   if (!g_copyind_features.indirectMemoryCopy) {
      g.copyind_skip = "indirectMemoryCopy=VK_FALSE";
   } else if (!v12.bufferDeviceAddress) {
      g.copyind_skip = "bufferDeviceAddress=VK_FALSE";
   } else if (!v13.synchronization2) {
      g.copyind_skip = "synchronization2=VK_FALSE (COPY_INDIRECT barriers need it)";
   } else {
      g_copyind_ok = 1;
      g_copyind_features.indirectMemoryToImageCopy = VK_FALSE; /* 不报这一项 */
      if ((cp.supportedQueues & VK_QUEUE_COMPUTE_BIT) == 0) {
         g_copyind_queue_bad = 1;
         snprintf(reason, sizeof(reason), "supportedQueues=0x%x does not include VK_QUEUE_COMPUTE_BIT",
                  (unsigned)cp.supportedQueues);
         printf("  copyind: %s\n", reason);
      }
   }

summary:
   printf("  copyind: VK_KHR_copy_memory_indirect=%d indirectMemoryCopy=%u supportedQueues=0x%x%s%s\n",
          g_copyind_ext, (unsigned)g_copyind_features.indirectMemoryCopy, (unsigned)g_copyind_queues,
          g.copyind_skip != NULL ? " (the tests will be skipped)" : "",
          g_copyind_queue_bad ? " (the tests will fail)" : "");
   if (g.copyind_skip != NULL)
      printf("  copyind: skipped because %s\n", g.copyind_skip);
   fflush(stdout);
}

/* 设备地址缓冲：建带 SHADER_DEVICE_ADDRESS 的缓冲，内存分配带 DEVICE_ADDRESS 位，常驻映射。
 * 拷贝组只建三项（源、目的、命令区），销毁由 destroy_copyind 一并做。 */
static VkDeviceAddress
copyind_buf_create(struct host_buf *b, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *what)
{
   memset(b, 0, sizeof(*b));
   b->bytes = bytes;

   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &b->buf));

   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, b->buf, &req);
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   uint32_t mt = UINT32_MAX;
   const VkMemoryPropertyFlags want[2] = {
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
   };
   for (int w = 0; w < 2 && mt == UINT32_MAX; w++)
      for (uint32_t t = 0; t < mp.memoryTypeCount && mt == UINT32_MAX; t++)
         if ((req.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & want[w]) == want[w])
            mt = t;
   if (mt == UINT32_MAX) {
      printf(" FAILED\n");
      printf("ERROR: no HOST_VISIBLE memory type for '%s': %llu bytes, memory type bits 0x%x\n", what,
             (unsigned long long)bytes, req.memoryTypeBits);
      fflush(stdout);
      cleanup();
      exit(finish(EXIT_NO_DEVICE));
   }
   b->flags = mp.memoryTypes[mt].propertyFlags;

   VkMemoryAllocateFlagsInfo afi;
   memset(&afi, 0, sizeof(afi));
   afi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
   afi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.pNext = &afi;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = mt;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &b->mem));
   VK_TRY(vkBindBufferMemory(g.dev, b->buf, b->mem, 0));
   void *p = NULL;
   VK_TRY(vkMapMemory(g.dev, b->mem, 0, VK_WHOLE_SIZE, 0, &p));
   b->map = (uint32_t *)p;

   VkBufferDeviceAddressInfo bdi;
   memset(&bdi, 0, sizeof(bdi));
   bdi.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
   bdi.buffer = b->buf;
   const VkDeviceAddress addr = vkGetBufferDeviceAddress(g.dev, &bdi);
   if (addr == 0) {
      printf(" FAILED\n");
      printf("ERROR: vkGetBufferDeviceAddress returned 0 for '%s' (device addresses unavailable)\n", what);
      fflush(stdout);
      cleanup();
      exit(finish(EXIT_VK_ERROR));
   }
   return addr;
}

static void
destroy_host_buf(struct host_buf *b)
{
   if (g.dev != VK_NULL_HANDLE) {
      if (b->map != NULL)
         vkUnmapMemory(g.dev, b->mem);
      if (b->buf != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, b->buf, NULL);
      if (b->mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, b->mem, NULL);
   }
   memset(b, 0, sizeof(*b));
}

/* 放掉拷贝组的三个缓冲与时间戳查询；cleanup_device 在设备之前调一次，测试收尾也调一次（空操作）。 */
static void
destroy_copyind(void)
{
   if (g.dev != VK_NULL_HANDLE && g_copyind.qpool != VK_NULL_HANDLE)
      vkDestroyQueryPool(g.dev, g_copyind.qpool, NULL);
   g_copyind.qpool = VK_NULL_HANDLE;
   destroy_host_buf(&g_copyind.src);
   destroy_host_buf(&g_copyind.dst);
   destroy_host_buf(&g_copyind.cmd);
   g_copyind.src_addr = 0;
   g_copyind.dst_addr = 0;
   g_copyind.cmd_addr = 0;
}

/* 源缓冲第 byte_off 字节起的 32 位字（byte_off 是 4 的倍数） */
static uint32_t
copyind_word(VkDeviceSize byte_off)
{
   return ((uint32_t)(byte_off / 4u) * 2654435761u) ^ COPYIND_SEED;
}

/* 目的区整片刷成哨兵并提交给设备（非 coherent 内存要 flush） */
static void
copyind_fill_dst(void)
{
   memset(g_copyind.dst.map, COPYIND_SENTINEL, (size_t)g_copyind.dst.bytes);
   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 0);
}

/* 在命令区的 byte_off 处写一条命令；命令区起点只保证 4 字节对齐，这里用 memcpy 写 */
static void
copyind_put_cmd(VkDeviceSize cmd_off, VkDeviceAddress src, VkDeviceAddress dst, VkDeviceSize size)
{
   VkCopyMemoryIndirectCommandKHR c;
   c.srcAddress = src;
   c.dstAddress = dst;
   c.size = size;
   memcpy((uint8_t *)g_copyind.cmd.map + (size_t)cmd_off, &c, sizeof(c));
}

static void
copyind_flush_cmd(void)
{
   mapped_range_op(g_copyind.cmd.mem, g_copyind.cmd.flags, 0);
}

/* synchronization2 的内存屏障：COPY_INDIRECT 的阶段位在 64 位掩码里，vkCmdPipelineBarrier 放不下 */
static void
copyind_barrier2(VkCommandBuffer cmd, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                 VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access)
{
   VkMemoryBarrier2 mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
   mb.srcStageMask = src_stage;
   mb.srcAccessMask = src_access;
   mb.dstStageMask = dst_stage;
   mb.dstAccessMask = dst_access;
   VkDependencyInfo di;
   memset(&di, 0, sizeof(di));
   di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   di.memoryBarrierCount = 1;
   di.pMemoryBarriers = &mb;
   vkCmdPipelineBarrier2(cmd, &di);
}

/* 一条 vkCmdCopyMemoryIndirectKHR：count 条命令从命令区的 start 起、按 stride 排开 */
static void
copyind_record(VkCommandBuffer cmd, VkDeviceSize start, VkDeviceSize stride, uint32_t count)
{
   VkCopyMemoryIndirectInfoKHR info;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_COPY_MEMORY_INDIRECT_INFO_KHR;
   info.srcCopyFlags = 0;
   info.dstCopyFlags = 0;
   info.copyCount = count;
   info.copyAddressRange.address = g_copyind.cmd_addr + start;
   info.copyAddressRange.size = stride * count;
   info.copyAddressRange.stride = stride;
   vkCmdCopyMemoryIndirectKHR(cmd, &info);
}

struct copyind_region {
   VkDeviceSize src_off;
   VkDeviceSize dst_off;
   VkDeviceSize size;
};

/* 目的区的排布：每区前后各 64 字节哨兵，起点按 16 取模轮流为 0、4、8、12；区与区之间至少留 64 字节 */
static void
copyind_layout_dst(struct copyind_region *r, uint32_t n)
{
   VkDeviceSize next = COPYIND_GUARD;
   for (uint32_t i = 0; i < n; i++) {
      const VkDeviceSize want = (i % 4u) * 4u;
      const VkDeviceSize pad = (want + 16u - (next % 16u)) % 16u;
      r[i].dst_off = next + pad;
      next = r[i].dst_off + r[i].size + COPYIND_GUARD;
   }
}

struct copyind_report {
   uint32_t bad; /* 不符的项数：拷贝区按 32 位字计，哨兵按字节计 */
   char detail[192];
};

/* 一段 64 字节哨兵是否原样；返回不符的字节数并记下第一处 */
static void
copyind_check_guard(struct copyind_report *r, const char *tag, VkDeviceSize off, VkDeviceSize len)
{
   const uint8_t *d = (const uint8_t *)g_copyind.dst.map;
   for (VkDeviceSize j = 0; j < len; j++) {
      if (d[off + j] == COPYIND_SENTINEL)
         continue;
      if (r->bad == 0)
         snprintf(r->detail, sizeof(r->detail), "%s: guard byte at +%llu = 0x%02x, want 0x%02x", tag,
                  (unsigned long long)(off + j), d[off + j], COPYIND_SENTINEL);
      r->bad++;
   }
}

/* 拷贝区逐 32 位字与主机公式比较；返回不符的字数并记下第一处 */
static void
copyind_check_data(struct copyind_report *r, const char *tag, VkDeviceSize src_off, VkDeviceSize dst_off,
                   VkDeviceSize size)
{
   const uint8_t *d = (const uint8_t *)g_copyind.dst.map;
   for (VkDeviceSize j = 0; j < size; j += 4u) {
      const uint32_t want = copyind_word(src_off + j);
      uint32_t got = 0;
      memcpy(&got, d + dst_off + j, sizeof(got));
      if (got == want)
         continue;
      if (r->bad == 0)
         snprintf(r->detail, sizeof(r->detail),
                  "%s: word %llu (from src+%llu) = 0x%08x, want 0x%08x", tag,
                  (unsigned long long)((dst_off + j) / 4u), (unsigned long long)(src_off + j), got, want);
      r->bad++;
   }
}

/* 一个拷贝区与它前后两侧的哨兵 */
static void
copyind_check_region(struct copyind_report *r, const char *tag, const struct copyind_region *reg)
{
   copyind_check_guard(r, tag, reg->dst_off - COPYIND_GUARD, COPYIND_GUARD);
   copyind_check_data(r, tag, reg->src_off, reg->dst_off, reg->size);
   copyind_check_guard(r, tag, reg->dst_off + reg->size, COPYIND_GUARD);
}

static void
copyind_emit(const char *name, const char *desc, const struct copyind_report *r, double ms)
{
   if (r->bad == 0) {
      g.pass++;
      printf("TEST %s PASS  (%s, submit+wait %.3f ms)\n", name, desc, ms);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %s FAIL  (%u mismatch(es); first: %s, submit+wait %.3f ms)\n", name, r->bad, r->detail, ms);
   }
   fflush(stdout);
}

/* 1. 十个大小各一条命令，在一个 vkCmdCopyMemoryIndirectKHR 里发出 */
static void
copyind_run_sizes(void)
{
   enum { NCASE = 10 };
   static const VkDeviceSize sizes[NCASE] = {4,      8,      12,     16,       20,
                                            60,     1020,   4096,   65540,    1048588};
   struct copyind_region reg[NCASE];
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];
   char desc[160];

   memset(&rep, 0, sizeof(rep));
   for (uint32_t i = 0; i < NCASE; i++) {
      reg[i].size = sizes[i];
      reg[i].src_off = (i % 4u) * 4u;
   }
   copyind_layout_dst(reg, NCASE);

   copyind_fill_dst();
   for (uint32_t i = 0; i < NCASE; i++)
      copyind_put_cmd((VkDeviceSize)i * sizeof(VkCopyMemoryIndirectCommandKHR),
                      g_copyind.src_addr + reg[i].src_off, g_copyind.dst_addr + reg[i].dst_off,
                      reg[i].size);
   copyind_flush_cmd();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, 0, sizeof(VkCopyMemoryIndirectCommandKHR), NCASE);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   const double ms = submit_and_wait(cmd, "copyind_sizes");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   for (uint32_t i = 0; i < NCASE; i++) {
      char tag[48];
      snprintf(tag, sizeof(tag), "copyind_sizes[%u] size=%llu", i, (unsigned long long)reg[i].size);
      copyind_check_region(&rep, tag, &reg[i]);
   }
   snprintf(desc, sizeof(desc),
            "10 commands, sizes 4..1048588 bytes, source and destination offsets mod 16 = 0/4/8/12, "
            "64-byte 0x%02x guards on both sides", COPYIND_SENTINEL);
   copyind_emit("copyind_sizes", desc, &rep, ms);
}

/* 2. 3 条命令的步长 24 与 28 各一遍，命令区起点只 4 字节对齐（模 8 余 4）。
 * 先单独发一条命令结构位于 4 字节对齐地址的拷贝：规范只要求 4 字节对齐
 *（VUID-VkCopyMemoryIndirectInfoKHR-copyAddressRange-10942），但有的驱动（电脑上的 NVIDIA）
 * 只执行 8 字节对齐的命令结构，4 字节对齐的会被静默跳过。那种驱动上本项记 SKIP 并写原因，
 * 开发板上的 PanVK 内核按 32 位字读命令，应当执行；跳过时判据的 skip=0 随之不成立。 */
static int
copyind_probe_4byte_cmd(void)
{
   struct copyind_region reg;
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];

   memset(&rep, 0, sizeof(rep));
   reg.size = 4;
   reg.src_off = 0;
   reg.dst_off = COPYIND_GUARD; /* 目的偏移 0 mod 16 */
   copyind_fill_dst();
   copyind_put_cmd(4, g_copyind.src_addr, g_copyind.dst_addr + reg.dst_off, reg.size);
   copyind_flush_cmd();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, 4, sizeof(VkCopyMemoryIndirectCommandKHR), 1);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   (void)submit_and_wait(cmd, "copyind_multi probe");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   copyind_check_region(&rep, "copyind_multi probe", &reg);
   printf("  copyind: a command structure at a 4-byte-aligned address %s\n",
          rep.bad == 0 ? "was executed" : "was ignored (this driver requires 8-byte-aligned command structures)");
   fflush(stdout);
   return rep.bad == 0;
}

static void
copyind_run_multi(void)
{
   struct {
      VkDeviceSize stride, start;
      VkDeviceSize sizes[3];
      VkDeviceSize src_off[3];
      struct copyind_region reg[3];
   } run[2] = {
      {24, 4, {20, 60, 1020}, {0, 8, 4}, {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}},
      {28, 92, {4, 16, 60}, {12, 8, 0}, {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}},
   };
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];
   char desc[192];

   if (!copyind_probe_4byte_cmd()) {
      report_skip("copyind_multi",
                  "VK_KHR_copy_memory_indirect: the driver did not execute a command structure at a 4-byte"
                  "-aligned address (VUID-VkCopyMemoryIndirectInfoKHR-copyAddressRange-10942 requires only 4-byte"
                  " alignment; 8-byte-aligned commands did run)");
      return;
   }

   memset(&rep, 0, sizeof(rep));
   for (uint32_t k = 0; k < 2; k++)
      for (uint32_t i = 0; i < 3; i++) {
         run[k].reg[i].size = run[k].sizes[i];
         run[k].reg[i].src_off = run[k].src_off[i];
      }
   /* 两遍的六块目的区按同一排布错开，区与区之间都有哨兵 */
   {
      struct copyind_region regs[6];
      for (uint32_t i = 0; i < 6; i++) {
         const uint32_t k = i / 3u, j = i % 3u;
         regs[i].size = run[k].sizes[j];
         regs[i].src_off = run[k].src_off[j];
      }
      copyind_layout_dst(regs, 6);
      for (uint32_t i = 0; i < 6; i++) {
         const uint32_t k = i / 3u, j = i % 3u;
         run[k].reg[j].src_off = regs[i].src_off;
         run[k].reg[j].dst_off = regs[i].dst_off;
      }
   }

   copyind_fill_dst();
   for (uint32_t k = 0; k < 2; k++)
      for (uint32_t i = 0; i < 3; i++) {
         const VkDeviceSize off = run[k].start + (VkDeviceSize)i * run[k].stride;
         copyind_put_cmd(off, g_copyind.src_addr + run[k].reg[i].src_off,
                         g_copyind.dst_addr + run[k].reg[i].dst_off, run[k].reg[i].size);
      }
   copyind_flush_cmd();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, run[0].start, run[0].stride, 3);
   copyind_record(cmd, run[1].start, run[1].stride, 3);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   const double ms = submit_and_wait(cmd, "copyind_multi");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   for (uint32_t k = 0; k < 2; k++)
      for (uint32_t i = 0; i < 3; i++) {
         char tag[48];
         snprintf(tag, sizeof(tag), "copyind_multi stride=%llu cmd[%u]", (unsigned long long)run[k].stride, i);
         copyind_check_region(&rep, tag, &run[k].reg[i]);
      }
   snprintf(desc, sizeof(desc),
            "two calls of 3 commands, strides 24 and 28, command regions at +4 and +92 (4-byte aligned, "
            "mod 8 = 4), 64-byte 0x%02x guards on both sides", COPYIND_SENTINEL);
   copyind_emit("copyind_multi", desc, &rep, ms);
}

/* 3. 计算着色器把命令写进命令区，屏障到 COPY_INDIRECT 再拷贝，屏障到主机 */
static void
copyind_run_gpu(void)
{
   struct test_objects *o = &g_obj[4];
   struct copyind_region reg;
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];
   char desc[160];

   memset(&rep, 0, sizeof(rep));
   reg.size = 60;
   reg.src_off = 8;
   reg.dst_off = COPYIND_GUARD + 8; /* 目的偏移模 16 为 8 */

   /* 命令区先放一条合法但内容不同的旧命令（源偏移 0、大小 4）：着色器与屏障没起作用时，
    * 目的区不会得到期望的 60 字节，核对查得出；不会给出越界的大小把设备打坏 */
   copyind_fill_dst();
   memset(g_copyind.cmd.map, 0, 24);
   copyind_put_cmd(0, g_copyind.src_addr, g_copyind.dst_addr + reg.dst_off, 4);
   copyind_flush_cmd();

   step_begin("copyind_gpu: pipeline");
   o->mod = create_module(vkcompute_copyind_cmd_spv, sizeof(vkcompute_copyind_cmd_spv));
   o->dsl = create_storage_dsl(1);
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &o->dsl;
      VkPushConstantRange pcr;
      memset(&pcr, 0, sizeof(pcr));
      pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
      pcr.offset = 0;
      pcr.size = 6u * sizeof(uint32_t);
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pcr;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &o->layout));
   }
   o->pipe[0] = create_compute_pipe(o->mod, o->layout, 0, NULL);
   const VkDescriptorSet set = create_storage_set(o->dsl, &g_copyind.cmd.buf, 1, &o->dpool);
   step_ok();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, o->pipe[0]);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, o->layout, 0, 1, &set, 0, NULL);
   {
      /* 命令的六个 32 位字：源、目的与大小的低、高半 */
      const VkDeviceAddress src = g_copyind.src_addr + reg.src_off;
      const VkDeviceAddress dst = g_copyind.dst_addr + reg.dst_off;
      const uint32_t pc[6] = {(uint32_t)src,          (uint32_t)(src >> 32), (uint32_t)dst,
                              (uint32_t)(dst >> 32),  (uint32_t)reg.size,    (uint32_t)(reg.size >> 32)};
      vkCmdPushConstants(cmd, o->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), pc);
   }
   vkCmdDispatch(cmd, 1, 1, 1);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, 0, sizeof(VkCopyMemoryIndirectCommandKHR), 1);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   const double ms = submit_and_wait(cmd, "copyind_gpu");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   copyind_check_region(&rep, "copyind_gpu", &reg);
   snprintf(desc, sizeof(desc),
            "command written by a compute shader, compute -> COPY_INDIRECT -> host barriers, 64-byte 0x%02x "
            "guards", COPYIND_SENTINEL);
   copyind_emit("copyind_gpu", desc, &rep, ms);

   step_begin("copyind_gpu: destroy");
   destroy_test_objects(o);
   step_ok();
}

/* 4. 16 MiB 一条命令的带宽读数（不计 PASS 或 FAIL） */
static void
copyind_run_bw(void)
{
   struct copyind_region reg;
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];
   double gpu_ms = 0.0;

   memset(&rep, 0, sizeof(rep));
   reg.size = COPYIND_BW_BYTES;
   reg.src_off = 0;
   reg.dst_off = COPYIND_GUARD;

   if (g_copyind.qpool == VK_NULL_HANDLE) {
      VkQueryPoolCreateInfo qpci;
      memset(&qpci, 0, sizeof(qpci));
      qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
      qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qpci.queryCount = 2;
      VK_TRY(vkCreateQueryPool(g.dev, &qpci, NULL, &g_copyind.qpool));
   }

   copyind_fill_dst();
   copyind_put_cmd(0, g_copyind.src_addr + reg.src_off, g_copyind.dst_addr + reg.dst_off, reg.size);
   copyind_flush_cmd();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   vkCmdResetQueryPool(cmd, g_copyind.qpool, 0, 2);
   vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_copyind.qpool, 0);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, 0, sizeof(VkCopyMemoryIndirectCommandKHR), 1);
   vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_copyind.qpool, 1);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   (void)submit_and_wait(cmd, "copyind_bw");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   copyind_check_region(&rep, "copyind_bw", &reg);
   if (rep.bad != 0)
      printf("INFO copyind_bw: %u mismatch(es); first: %s\n", rep.bad, rep.detail);
   if (g.ts_bits != 0 && g.ts_period_ns > 0.0)
      gpu_ms = query_gpu_ms(g_copyind.qpool);
   if (gpu_ms > 0.0) {
      const double gbps = (double)COPYIND_BW_BYTES / (gpu_ms * 1e6);
      printf("TEST copyind_bw size=%u gpu_ms=%.3f gbps=%.2f\n", (unsigned)COPYIND_BW_BYTES, gpu_ms, gbps);
   } else {
      /* 时间戳不可用时仍写一行读数，gpu_ms 写 0，原因单独一行 */
      printf("INFO copyind_bw: timestamps unavailable (timestampValidBits=%u, timestampPeriod=%.3f ns)\n",
             g.ts_bits, g.ts_period_ns);
      printf("TEST copyind_bw size=%u gpu_ms=0.000 gbps=0.00\n", (unsigned)COPYIND_BW_BYTES);
   }
   fflush(stdout);
}

/* 5. 大小 0：目的区与哨兵不变，没有设备丢失。放在最后：即使 0 组的派发把设备打坏，
 * 前面的四项与带宽读数已经打印 */
static void
copyind_run_zero(void)
{
   struct copyind_region reg;
   struct copyind_report rep;
   VkCommandBuffer cmd = g.cmd[0];
   char desc[128];

   memset(&rep, 0, sizeof(rep));
   reg.size = 0;
   reg.src_off = 0;
   reg.dst_off = COPYIND_GUARD;

   copyind_fill_dst();
   copyind_put_cmd(0, g_copyind.src_addr, g_copyind.dst_addr + reg.dst_off, 0);
   copyind_flush_cmd();

   VK_TRY(vkResetCommandBuffer(cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(cmd, &bi));
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR);
   copyind_record(cmd, 0, sizeof(VkCopyMemoryIndirectCommandKHR), 1);
   copyind_barrier2(cmd, VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, VK_ACCESS_2_MEMORY_WRITE_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(cmd));
   const double ms = submit_and_wait(cmd, "copyind_zero");

   mapped_range_op(g_copyind.dst.mem, g_copyind.dst.flags, 1);
   copyind_check_region(&rep, "copyind_zero", &reg);
   snprintf(desc, sizeof(desc), "size 0: the 64-byte 0x%02x guards on both sides are unchanged, no device loss",
            COPYIND_SENTINEL);
   copyind_emit("copyind_zero", desc, &rep, ms);
}

static void
test_copyind(void)
{
   static const char *const names[5] = {"copyind_sizes", "copyind_multi", "copyind_gpu", "copyind_zero",
                                        "copyind_bw"};
   static char reason[160];

   if (g.copyind_skip != NULL) {
      for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
         report_skip(names[i], g.copyind_skip);
      return;
   }
   if (g_copyind_queue_bad) {
      g.fail++;
      g.session_fail++;
      printf("TEST copyind FAIL  (supportedQueues=0x%x does not include VK_QUEUE_COMPUTE_BIT; the copies were not "
             "recorded)\n",
             (unsigned)g_copyind_queues);
      fflush(stdout);
      return;
   }
   if (vkCmdCopyMemoryIndirectKHR == NULL) {
      snprintf(reason, sizeof(reason), "no vkCmdCopyMemoryIndirectKHR entry point");
      for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
         report_skip(names[i], reason);
      return;
   }
   if (vkCmdPipelineBarrier2 == NULL) {
      snprintf(reason, sizeof(reason), "no vkCmdPipelineBarrier2 entry point");
      for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
         report_skip(names[i], reason);
      return;
   }

   printf("-- test copyind: VK_KHR_copy_memory_indirect, sizes and misalignment, command strides, GPU-written "
          "commands, size 0 and 16 MiB bandwidth\n");
   step_begin("copyind: buffers");
   g_copyind.src_addr = copyind_buf_create(&g_copyind.src, (VkDeviceSize)COPYIND_BW_BYTES + 16,
                                          VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "copyind source");
   g_copyind.dst_addr = copyind_buf_create(&g_copyind.dst, (VkDeviceSize)COPYIND_BW_BYTES + 2u * COPYIND_GUARD,
                                          VK_BUFFER_USAGE_TRANSFER_DST_BIT, "copyind destination");
   g_copyind.cmd_addr = copyind_buf_create(&g_copyind.cmd, 1024,
                                          VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                          "copyind command region");
   for (VkDeviceSize i = 0; i < g_copyind.src.bytes / 4u; i++)
      g_copyind.src.map[i] = copyind_word(i * 4u);
   mapped_range_op(g_copyind.src.mem, g_copyind.src.flags, 0);
   copyind_fill_dst();
   step_ok();

   copyind_run_sizes();
   copyind_run_multi();
   copyind_run_gpu();
   copyind_run_bw();
   copyind_run_zero();

   step_begin("copyind: destroy");
   destroy_copyind();
   step_ok();
   fflush(stdout);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 测试 6（-sparse）：稀疏缓冲与稀疏二维图像的绑定、改绑与数据往返，全部离屏
 * ------------------------------------------------------------------------------------------------------------------ */
static int g_sparse_feat_ok;       /* 三项特性与稀疏绑定队列族齐全 */
static const char *g_sparse_skip;  /* 非空时 -sparse 打印 SKIP 的原因 */
static uint32_t g_sparse_fam;      /* 稀疏绑定队列族 */
static uint32_t g_sparse_fam_queues; /* 该队列族的队列数 */
static int g_sparse_timeline_api;  /* 实例与设备都是 1.2 以上、设备支持时间线信号量 */

static uint64_t
sparse_align_up(uint64_t value, uint64_t align)
{
   return (value + align - 1) / align * align;
}

/* 建立设备之前查明三项特性、稀疏绑定队列族与时间线信号量。缺项时记下原因：
 * 设备照样建（不带稀疏队列），缺省三项照运行，最后打印 SKIP 而不计失败。 */
static void
sparse_detect(const VkPhysicalDeviceProperties *props)
{
   VkPhysicalDeviceVulkan12Features v12;
   VkPhysicalDeviceVulkan12Properties v12p;
   VkPhysicalDeviceTimelineSemaphoreProperties tsp;
   VkPhysicalDeviceProperties2 p2;
   VkPhysicalDeviceFeatures2 f2;
   VkQueueFamilyProperties qf[16];
   const int has_api12 = g_instance_api >= VK_API_VERSION_1_2 && props->apiVersion >= VK_API_VERSION_1_2;
   uint32_t nq = 0;
   char fam[16];

   memset(&v12, 0, sizeof(v12));
   v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   memset(&f2, 0, sizeof(f2));
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = has_api12 ? &v12 : NULL;
   vkGetPhysicalDeviceFeatures2(g.pd, &f2);

   memset(&v12p, 0, sizeof(v12p));
   v12p.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
   memset(&tsp, 0, sizeof(tsp));
   tsp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_PROPERTIES;
   v12p.pNext = &tsp;
   memset(&p2, 0, sizeof(p2));
   p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
   p2.pNext = has_api12 ? &v12p : NULL;
   vkGetPhysicalDeviceProperties2(g.pd, &p2);

   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
   if (nq > 16)
      nq = 16;
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
   g_sparse_fam = UINT32_MAX;
   g_sparse_fam_queues = 0;
   for (uint32_t i = 0; i < nq; i++)
      if ((qf[i].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) && qf[i].queueCount > 0) {
         g_sparse_fam = i;
         g_sparse_fam_queues = qf[i].queueCount;
         break;
      }

   /* 时间线信号量是 1.2 的功能，实例与设备都要 1.2 以上才能用（见实例创建处的注释）。
    * 每次绑定把信号值加 1，差值不能超过 maxTimelineSemaphoreValueDifference，
    * 该限值为 0 的设备同样改用二值信号量加栅栏。两个属性结构里取较小值：
    * 校验层用哪一个由它的版本决定，按小的取才不会触发 VUID-VkSubmitInfo-pWaitSemaphores-03243 */
   uint64_t max_diff = v12p.maxTimelineSemaphoreValueDifference;
   if (tsp.maxTimelineSemaphoreValueDifference < max_diff)
      max_diff = tsp.maxTimelineSemaphoreValueDifference;
   g_sparse_timeline_api = has_api12 && v12.timelineSemaphore == VK_TRUE && max_diff >= 1;

   if (!f2.features.sparseBinding)
      g_sparse_skip = "sparseBinding";
   else if (!f2.features.sparseResidencyBuffer)
      g_sparse_skip = "sparseResidencyBuffer";
   else if (!f2.features.sparseResidencyImage2D)
      g_sparse_skip = "sparseResidencyImage2D";
   else if (g_sparse_fam == UINT32_MAX)
      g_sparse_skip = "no queue family with VK_QUEUE_SPARSE_BINDING_BIT";
   else
      g_sparse_skip = NULL;
   g_sparse_feat_ok = g_sparse_skip == NULL;

   if (g_sparse_fam == UINT32_MAX)
      snprintf(fam, sizeof(fam), "none");
   else
      snprintf(fam, sizeof(fam), "%u", g_sparse_fam);
   if (has_api12 && v12.timelineSemaphore == VK_TRUE && !g_sparse_timeline_api)
      printf("  sparse: the timeline semaphore is not used because maxTimelineSemaphoreValueDifference is %llu\n",
             (unsigned long long)max_diff);
   printf("  sparse: binding=%u residencyBuffer=%u residencyImage2D=%u, sparse queue family %s, %s waits "
          "(maxTimelineSemaphoreValueDifference %llu)%s\n",
          (unsigned)f2.features.sparseBinding, (unsigned)f2.features.sparseResidencyBuffer,
          (unsigned)f2.features.sparseResidencyImage2D, fam,
          g_sparse_timeline_api ? "timeline semaphore" : "binary semaphore + fence", (unsigned long long)max_diff,
          g_sparse_skip != NULL ? " (the test will be skipped)" : "");
   fflush(stdout);
}

/* 稀疏对象的设备内存：优先 DEVICE_LOCAL（落在主机内存上的块没有意义），没有再退回第一个可用类型 */
static VkDeviceMemory
sparse_alloc(VkMemoryRequirements req, VkDeviceSize bytes, const char *what)
{
   VkPhysicalDeviceMemoryProperties mp;
   VkMemoryAllocateInfo mai;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   uint32_t mt = UINT32_MAX;

   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (uint32_t t = 0; t < mp.memoryTypeCount && mt == UINT32_MAX; t++)
      if ((req.memoryTypeBits & (1u << t)) &&
          (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
         mt = t;
   for (uint32_t t = 0; t < mp.memoryTypeCount && mt == UINT32_MAX; t++)
      if (req.memoryTypeBits & (1u << t))
         mt = t;
   if (mt == UINT32_MAX) {
      printf(" FAILED\n");
      printf("ERROR: no memory type for %s: %llu bytes, memory type bits 0x%x\n", what, (unsigned long long)bytes,
             req.memoryTypeBits);
      fflush(stdout);
      cleanup();
      exit(finish(EXIT_NO_DEVICE));
   }
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = bytes;
   mai.memoryTypeIndex = mt;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &mem));
   return mem;
}

/* 二值信号量路径：等走上一次绑定留下的信号。二值信号量在已 signal 状态执行 signal 违反
 * VUID-vkQueueBindSparse-pSignalSemaphores-01115，两次绑定之间没有计算提交时（图像测试里
 * 先改绑到 NULL 再改绑到内存第 2 块）必须先把它等走。空提交只带这次等待，完成由同一个栅栏交回。 */
static void
sparse_consume_binary_signal(const char *what)
{
   VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkSubmitInfo si;

   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.waitSemaphoreCount = 1;
   si.pWaitSemaphores = &g_sparse.sem;
   si.pWaitDstStageMask = &stage;

   step_begin("sparse: wait for the previous bind's binary semaphore before the next bind");
   VK_TRY(vkResetFences(g.dev, 1, &g.fence));
   VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
   const VkResult r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   if (r == VK_TIMEOUT) {
      printf(" TIMEOUT\n");
      printf("TIMEOUT: sparse bind '%s': the empty submit that waits the previous bind's binary semaphore did not "
             "finish after %.0f ms; exiting without cleanup\n",
             what, (double)g.timeout_ns / 1e6);
      fflush(stdout);
      g.fail++;
      finish(EXIT_TIMEOUT);
      TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   }
   if (r != VK_SUCCESS)
      fail_vk("vkWaitForFences", r);
   g_sparse.sem_pending = 0;
   step_ok();
}

/* 一批绑定发到稀疏绑定队列，完成时信号信号量（时间线带值）。二值信号量路径同时等绑定自己的栅栏，
 * 绑定失败在这一次调用里就能查明；时间线路径由下一个计算提交的等待兜住。
 * 二值信号量路径在下一次 signal 之前先等走上一次的信号（见 sparse_consume_binary_signal）。 */
static void
sparse_bind(const VkSparseBufferMemoryBindInfo *bb, uint32_t nbb, const VkSparseImageMemoryBindInfo *ib,
            uint32_t nib, const char *what)
{
   const uint64_t value = ++g_sparse.sem_value;
   VkTimelineSemaphoreSubmitInfo tsi;
   VkBindSparseInfo bsi;
   const VkFence fence = g_sparse.timeline ? VK_NULL_HANDLE : g_sparse.bind_fence;

   if (!g_sparse.timeline && g_sparse.sem_pending)
      sparse_consume_binary_signal(what);

   memset(&bsi, 0, sizeof(bsi));
   bsi.sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO;
   bsi.bufferBindCount = nbb;
   bsi.pBufferBinds = bb;
   bsi.imageBindCount = nib;
   bsi.pImageBinds = ib;
   bsi.signalSemaphoreCount = 1;
   bsi.pSignalSemaphores = &g_sparse.sem;
   if (g_sparse.timeline) {
      memset(&tsi, 0, sizeof(tsi));
      tsi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
      tsi.signalSemaphoreValueCount = 1;
      tsi.pSignalSemaphoreValues = &value;
      bsi.pNext = &tsi;
   }

   step_begin(what);
   if (fence != VK_NULL_HANDLE)
      VK_TRY(vkResetFences(g.dev, 1, &fence));
   VK_TRY(vkQueueBindSparse(g_sparse.queue, 1, &bsi, fence));
   if (fence != VK_NULL_HANDLE) {
      const VkResult r = vkWaitForFences(g.dev, 1, &fence, VK_TRUE, g.timeout_ns);
      if (r == VK_TIMEOUT) {
         printf(" TIMEOUT\n");
         printf("TIMEOUT: sparse bind '%s': fence not signaled after %.0f ms; exiting without cleanup\n", what,
                (double)g.timeout_ns / 1e6);
         fflush(stdout);
         g.fail++;
         finish(EXIT_TIMEOUT);
         TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
      }
      if (r != VK_SUCCESS)
         fail_vk("vkWaitForFences", r);
   }
   if (!g_sparse.timeline)
      g_sparse.sem_pending = 1;
   step_ok();
}

/* 计算队列提交；wait_bind 为真时等最近一次绑定信号出的点 */
static double
sparse_submit(VkCommandBuffer cmd, const char *test, int wait_bind)
{
   const double ms = submit_and_wait_sem(cmd, test, g.timeout_ns, wait_bind ? g_sparse.sem : VK_NULL_HANDLE);
   if (wait_bind && !g_sparse.timeline)
      g_sparse.sem_pending = 0; /* 这次提交已把二值信号量等走 */
   return ms;
}

/* 图案按纹素坐标算：读写两侧调同一个函数即可逐纹素核对，块与块用不同的基值区分 */
static uint8_t
sparse_texel(uint32_t x, uint32_t y, uint32_t base)
{
   return (uint8_t)(base + ((x * 3u + y * 5u) & 0x3fu));
}

static void
sparse_fill_pattern(uint8_t *dst, uint32_t w, uint32_t h, uint32_t base)
{
   for (uint32_t y = 0; y < h; y++)
      for (uint32_t x = 0; x < w; x++) {
         uint8_t *p = &dst[((size_t)y * w + x) * 4u];
         p[0] = sparse_texel(x, y, base);
         p[1] = p[0];
         p[2] = p[0];
         p[3] = p[0];
      }
}

static uint32_t
sparse_check_pattern(const uint8_t *src, uint32_t w, uint32_t h, uint32_t base, const char *what)
{
   uint32_t bad = 0;
   for (uint32_t y = 0; y < h; y++)
      for (uint32_t x = 0; x < w; x++) {
         const uint8_t want = sparse_texel(x, y, base);
         const uint8_t *p = &src[((size_t)y * w + x) * 4u];
         if (p[0] == want && p[1] == want && p[2] == want && p[3] == want)
            continue;
         if (bad < MAX_REPORT)
            printf("    %s: texel (%u,%u) = %02x %02x %02x %02x, want %02x repeated\n", what, x, y, (unsigned)p[0],
                   (unsigned)p[1], (unsigned)p[2], (unsigned)p[3], (unsigned)want);
         bad++;
      }
   return bad;
}

static void
sparse_result(const char *test, uint32_t bad, const char *detail)
{
   if (bad == 0) {
      g.pass++;
      printf("TEST %-13s PASS  (%s)\n", test, detail);
   } else {
      g.fail++;
      g.session_fail++;
      printf("TEST %-13s FAIL  (%u mismatches; %s)\n", test, bad, detail);
   }
   fflush(stdout);
}

/* 记录一次“可选地填满一个缓冲块，再把它拷到暂存缓冲” */
static void
sparse_record_buffer_copy(uint64_t offset, int has_fill, uint32_t fill)
{
   VkCommandBufferBeginInfo bi;
   VkBufferCopy region;

   VK_TRY(vkResetCommandBuffer(g_sparse.cmd, 0));
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   VK_TRY(vkBeginCommandBuffer(g_sparse.cmd, &bi));
   if (has_fill)
      vkCmdFillBuffer(g_sparse.cmd, g_sparse.buf, offset, g_sparse.buf_block, fill);
   memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
   region.srcOffset = offset;
   region.dstOffset = 0;
   region.size = g_sparse.buf_block;
   vkCmdCopyBuffer(g_sparse.cmd, g_sparse.buf, g_sparse.stage.buf, 1, &region);
   memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(g_sparse.cmd));
}

/* 暂存缓冲里的一个块的每个 32 位字都等于 want 时返回 0 */
static uint32_t
sparse_check_words(uint32_t want, const char *what)
{
   const uint32_t n = (uint32_t)(g_sparse.buf_block / 4u);
   uint32_t bad = 0;

   mapped_range_op(g_sparse.stage.mem, g_sparse.stage.flags, 1);
   for (uint32_t i = 0; i < n; i++) {
      if (g_sparse.stage.map[i] == want)
         continue;
      if (bad < MAX_REPORT)
         printf("    %s: word %u = 0x%08x, want 0x%08x\n", what, i, g_sparse.stage.map[i], want);
      bad++;
   }
   return bad;
}

/* 稀疏缓冲：4 块（块大小取内存需求的 alignment），一块 3 块的设备内存。块 0、2 填值并读回；
 * 块 0 改绑到内存块 2 再绑回内存块 0，读回仍是改绑前的值。块 1、3 保持未绑、不读：
 * residencyNonResidentStrict 为假时未绑块的内容未定义。 */
/* 建 4 块的稀疏缓冲、mem_blocks 块的设备内存与一块的暂存缓冲，登记在 g_sparse。
 * 驱动报出的块大小不可用时记一项失败并返回 0。 */
static int
sparse_buffer_setup(const char *test, uint32_t mem_blocks)
{
   const uint32_t want_blocks = 4;
   VkDeviceSize size = (VkDeviceSize)want_blocks * 65536u;
   VkMemoryRequirements req;
   uint64_t block;
   uint32_t blocks;
   char what[64];

   snprintf(what, sizeof(what), "%s: vkCreateBuffer", test);
   step_begin(what);
   for (uint32_t attempt = 0;; attempt++) {
      VkBufferCreateInfo bci;
      memset(&bci, 0, sizeof(bci));
      bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      bci.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;
      bci.size = size;
      bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &g_sparse.buf));
      vkGetBufferMemoryRequirements(g.dev, g_sparse.buf, &req);
      if (req.alignment == 65536u || attempt != 0)
         break;
      vkDestroyBuffer(g.dev, g_sparse.buf, NULL);
      g_sparse.buf = VK_NULL_HANDLE;
      size = (VkDeviceSize)want_blocks * req.alignment;
   }
   block = req.alignment;
   blocks = block != 0 ? (uint32_t)(req.size / block) : 0;
   if (block == 0 || (VkDeviceSize)blocks * block != req.size || blocks != want_blocks) {
      printf(" FAILED\n");
      printf("ERROR: the sparse buffer reports alignment %llu and size %llu: not %u whole blocks, so the "
             "reported block size cannot be used\n",
             (unsigned long long)block, (unsigned long long)req.size, want_blocks);
      fflush(stdout);
      sparse_result(test, 1, "the sparse block size reported by the driver is unusable");
      return 0;
   }
   g_sparse.buf_block = block;
   g_sparse.buf_mem = sparse_alloc(req, (VkDeviceSize)mem_blocks * block, "sparse buffer memory");
   step_ok();

   snprintf(what, sizeof(what), "%s: staging buffer", test);
   step_begin(what);
   host_buf_create_usage(&g_sparse.stage, (VkDeviceSize)block,
                         VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "sparse staging");
   step_ok();
   return 1;
}

/* sparse_bind_async 与 sparse_create_during_bind 的看门狗：vkQueueBindSparse 在 CPU 上等它的等待
 * 信号量时（入口阻塞），到 -t 的上限后由这条线程在主机上把 gate 信号到 value，让入口返回，本项按
 * 失败记，不让进程挂住。 */
struct sparse_watchdog {
   HANDLE done;       /* 入口返回后由主线程置位 */
   DWORD timeout_ms;
   uint64_t value;    /* 绑定等的 gate 值 */
   volatile LONG fired;
};

static DWORD WINAPI
sparse_watchdog_main(void *arg)
{
   struct sparse_watchdog *w = arg;

   if (WaitForSingleObject(w->done, w->timeout_ms) == WAIT_TIMEOUT) {
      VkSemaphoreSignalInfo ssi;

      InterlockedExchange(&w->fired, 1);
      memset(&ssi, 0, sizeof(ssi));
      ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
      ssi.semaphore = g_sparse.gate;
      ssi.value = w->value;
      vkSignalSemaphore(g.dev, &ssi);
   }
   return 0;
}

/* 入口不等 GPU 的上限：100 ms。入口只把等待、页表更新与信号排进内核，这一量级远小于
 * 本组等 GPU 完成时用的 -t 上限（缺省 10 s）。 */
#define SPARSE_BIND_ASYNC_LIMIT_MS 100.0

/* sparse_bind_async：vkQueueBindSparse 等一个尚未信号的时间线信号量（值 1）时立即返回；返回
 * 时绑定自己的信号信号量还没有到这次的值；主机信号它之后，计算队列等绑定的信号，再按
 * sparse-buffer 的方式填块 0 并读回核对。只用时间线信号量（二值信号量的等待必须引用已提交
 * 的信号，主机无法信号二值信号量），没有时间线时记 SKIP。 */
static void
test_sparse_bind_async(void)
{
   const char *test = "sparse_bind_async";
   VkSemaphoreTypeCreateInfo tci;
   VkSemaphoreCreateInfo sci;
   VkTimelineSemaphoreSubmitInfo tsi;
   VkSemaphoreSignalInfo ssi;
   VkSparseMemoryBind bind;
   VkSparseBufferMemoryBindInfo bb;
   VkBindSparseInfo bsi;
   struct sparse_watchdog wd;
   const uint64_t gate_value = 1;
   uint64_t value, counter = 0;
   HANDLE thread;
   double t0, ms;
   char detail[128];
   uint32_t bad = 0;

   if (!g_sparse.timeline) {
      g.skip++;
      printf("TEST %s SKIP reason=no timeline semaphore\n", test);
      fflush(stdout);
      return;
   }

   step_begin("sparse_bind_async: load vkSignalSemaphore and vkGetSemaphoreCounterValue");
   vkSignalSemaphore = (PFN_vkSignalSemaphore)vkGetDeviceProcAddr(g.dev, "vkSignalSemaphore");
   vkGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)vkGetDeviceProcAddr(g.dev, "vkGetSemaphoreCounterValue");
   if (vkSignalSemaphore == NULL || vkGetSemaphoreCounterValue == NULL)
      fail_other(EXIT_VK_ERROR, "missing Vulkan 1.2 entry point vkSignalSemaphore or vkGetSemaphoreCounterValue");
   step_ok();

   /* 缓冲与内存在绑定之前建好：之后的步骤只有这次绑定、主机信号与计算提交 */
   if (!sparse_buffer_setup(test, 1))
      return;

   step_begin("sparse_bind_async: gate timeline semaphore (initial value 0)");
   memset(&tci, 0, sizeof(tci));
   tci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
   tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
   tci.initialValue = 0;
   memset(&sci, 0, sizeof(sci));
   sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   sci.pNext = &tci;
   VK_TRY(vkCreateSemaphore(g.dev, &sci, NULL, &g_sparse.gate));
   step_ok();

   /* 块 0 → 内存块 0；等 gate 到 1，完成时把 g_sparse.sem 信号到下一个值 */
   memset(&bind, 0, sizeof(bind));
   bind.resourceOffset = 0;
   bind.size = g_sparse.buf_block;
   bind.memory = g_sparse.buf_mem;
   bind.memoryOffset = 0;
   memset(&bb, 0, sizeof(bb));
   bb.buffer = g_sparse.buf;
   bb.bindCount = 1;
   bb.pBinds = &bind;
   value = ++g_sparse.sem_value;
   memset(&tsi, 0, sizeof(tsi));
   tsi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
   tsi.waitSemaphoreValueCount = 1;
   tsi.pWaitSemaphoreValues = &gate_value;
   tsi.signalSemaphoreValueCount = 1;
   tsi.pSignalSemaphoreValues = &value;
   memset(&bsi, 0, sizeof(bsi));
   bsi.sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO;
   bsi.pNext = &tsi;
   bsi.waitSemaphoreCount = 1;
   bsi.pWaitSemaphores = &g_sparse.gate;
   bsi.bufferBindCount = 1;
   bsi.pBufferBinds = &bb;
   bsi.signalSemaphoreCount = 1;
   bsi.pSignalSemaphores = &g_sparse.sem;

   memset(&wd, 0, sizeof(wd));
   wd.timeout_ms = (DWORD)(g.timeout_ns / 1000000u);
   wd.value = gate_value;
   wd.done = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd.done == NULL)
      fail_other(EXIT_VK_ERROR, "CreateEventW failed for the sparse_bind_async watchdog");
   thread = CreateThread(NULL, 0, sparse_watchdog_main, &wd, 0, NULL);
   if (thread == NULL)
      fail_other(EXIT_VK_ERROR, "CreateThread failed for the sparse_bind_async watchdog");

   step_begin("sparse_bind_async: vkQueueBindSparse waiting for the unsignaled gate (value 1)");
   t0 = now_ms();
   VK_TRY(vkQueueBindSparse(g_sparse.queue, 1, &bsi, VK_NULL_HANDLE));
   ms = now_ms() - t0;
   SetEvent(wd.done);
   WaitForSingleObject(thread, INFINITE);
   CloseHandle(thread);
   CloseHandle(wd.done);
   step_ok();

   if (wd.fired) {
      printf("    %s: vkQueueBindSparse returned only after the watchdog signaled the gate on the host (%.1f ms, "
             "limit %.0f ms): the entry waited on the CPU\n",
             test, ms, (double)wd.timeout_ms);
      bad++;
   } else {
      /* 入口返回时 gate 还没有信号，绑定的信号排在它之后，不应已经到这次的值 */
      VK_TRY(vkGetSemaphoreCounterValue(g.dev, g_sparse.sem, &counter));
      if (counter >= value) {
         printf("    %s: the bind's signal semaphore is already %llu before the gate was signaled, want below %llu\n",
                test, (unsigned long long)counter, (unsigned long long)value);
         bad++;
      }
      if (ms >= SPARSE_BIND_ASYNC_LIMIT_MS) {
         printf("    %s: vkQueueBindSparse took %.1f ms, want below %.0f ms\n", test, ms, SPARSE_BIND_ASYNC_LIMIT_MS);
         bad++;
      }

      step_begin("sparse_bind_async: signal the gate to 1 on the host");
      memset(&ssi, 0, sizeof(ssi));
      ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
      ssi.semaphore = g_sparse.gate;
      ssi.value = gate_value;
      VK_TRY(vkSignalSemaphore(g.dev, &ssi));
      step_ok();
   }

   step_begin("sparse_bind_async: fill block 0 = 0x44444444 and read it back");
   sparse_record_buffer_copy(0, 1, 0x44444444u);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse_bind_async block 0", 1);
   g_step = "sparse_bind_async: verify block 0";
   bad += sparse_check_words(0x44444444u, "sparse_bind_async block 0");

   snprintf(detail, sizeof(detail), "vkQueueBindSparse returned in %.1f ms, signal value before the gate %llu", ms,
            (unsigned long long)counter);
   sparse_result(test, bad, detail);
}

/* sparse_create_during_bind 的建对象线程：在绑定队列等 gate 期间建一个稀疏驻留缓冲，记下入口
 * 用时与返回码。失败不在这条线程上处理（fail_vk 会做设备级清理），由主线程按返回码记。 */
struct sparse_creator {
   VkDeviceSize size;
   VkBuffer buf;
   VkResult result;
   double ms;
};

static DWORD WINAPI
sparse_creator_main(void *arg)
{
   struct sparse_creator *c = arg;
   VkBufferCreateInfo bci;
   double t0;

   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;
   bci.size = c->size;
   bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   t0 = now_ms();
   c->result = vkCreateBuffer(g.dev, &bci, NULL, &c->buf);
   c->ms = now_ms() - t0;
   return 0;
}

/* sparse_create_during_bind：vkQueueBindSparse 等一个尚未信号的时间线信号量（gate）返回之后，另一
 * 线程建一个稀疏驻留缓冲（建立时整段映到黑洞），vkCreateBuffer 须在 100 ms 内返回（上限与
 * sparse_bind_async 同一出处：入口不等 GPU 的量级），返回时绑定的信号信号量仍未到这次的值（说明
 * 绑定确实还在等 gate）。随后主机信号 gate，计算队列等绑定的信号，按 sparse-buffer 的方式填块 0
 * 并读回核对。建对象的线程到 -t 上限仍未返回时，主线程在主机上信号 gate 让它返回，本项记失败。
 * 没有时间线信号量时记 SKIP。 */
static void
test_sparse_create_during_bind(void)
{
   const char *test = "sparse_create_during_bind";
   VkSemaphoreTypeCreateInfo tci;
   VkSemaphoreCreateInfo sci;
   VkTimelineSemaphoreSubmitInfo tsi;
   VkSemaphoreSignalInfo ssi;
   VkSparseMemoryBind bind;
   VkSparseBufferMemoryBindInfo bb;
   VkBindSparseInfo bsi;
   struct sparse_watchdog wd;
   struct sparse_creator creator;
   uint64_t gate_value = 0, value, counter = 0;
   HANDLE thread;
   DWORD timeout_ms;
   int gate_signaled = 0;
   char detail[160];
   uint32_t bad = 0;

   if (!g_sparse.timeline) {
      g.skip++;
      printf("TEST %s SKIP reason=no timeline semaphore\n", test);
      fflush(stdout);
      return;
   }

   step_begin("sparse_create_during_bind: load vkSignalSemaphore and vkGetSemaphoreCounterValue");
   vkSignalSemaphore = (PFN_vkSignalSemaphore)vkGetDeviceProcAddr(g.dev, "vkSignalSemaphore");
   vkGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)vkGetDeviceProcAddr(g.dev, "vkGetSemaphoreCounterValue");
   if (vkSignalSemaphore == NULL || vkGetSemaphoreCounterValue == NULL)
      fail_other(EXIT_VK_ERROR, "missing Vulkan 1.2 entry point vkSignalSemaphore or vkGetSemaphoreCounterValue");
   step_ok();

   if (!sparse_buffer_setup(test, 1))
      return;

   /* gate 沿用 sparse_bind_async 建的那个（没有时新建）；这次等它的当前值加一 */
   step_begin("sparse_create_during_bind: gate timeline semaphore");
   if (g_sparse.gate == VK_NULL_HANDLE) {
      memset(&tci, 0, sizeof(tci));
      tci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
      tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
      tci.initialValue = 0;
      memset(&sci, 0, sizeof(sci));
      sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      sci.pNext = &tci;
      VK_TRY(vkCreateSemaphore(g.dev, &sci, NULL, &g_sparse.gate));
   }
   VK_TRY(vkGetSemaphoreCounterValue(g.dev, g_sparse.gate, &gate_value));
   gate_value++;
   step_ok();

   /* 块 0 → 内存块 0；等 gate 到 gate_value，完成时把 g_sparse.sem 信号到下一个值 */
   memset(&bind, 0, sizeof(bind));
   bind.resourceOffset = 0;
   bind.size = g_sparse.buf_block;
   bind.memory = g_sparse.buf_mem;
   bind.memoryOffset = 0;
   memset(&bb, 0, sizeof(bb));
   bb.buffer = g_sparse.buf;
   bb.bindCount = 1;
   bb.pBinds = &bind;
   value = ++g_sparse.sem_value;
   memset(&tsi, 0, sizeof(tsi));
   tsi.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
   tsi.waitSemaphoreValueCount = 1;
   tsi.pWaitSemaphoreValues = &gate_value;
   tsi.signalSemaphoreValueCount = 1;
   tsi.pSignalSemaphoreValues = &value;
   memset(&bsi, 0, sizeof(bsi));
   bsi.sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO;
   bsi.pNext = &tsi;
   bsi.waitSemaphoreCount = 1;
   bsi.pWaitSemaphores = &g_sparse.gate;
   bsi.bufferBindCount = 1;
   bsi.pBufferBinds = &bb;
   bsi.signalSemaphoreCount = 1;
   bsi.pSignalSemaphores = &g_sparse.sem;

   timeout_ms = (DWORD)(g.timeout_ns / 1000000u);
   memset(&wd, 0, sizeof(wd));
   wd.timeout_ms = timeout_ms;
   wd.value = gate_value;
   wd.done = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd.done == NULL)
      fail_other(EXIT_VK_ERROR, "CreateEventW failed for the sparse_create_during_bind watchdog");
   thread = CreateThread(NULL, 0, sparse_watchdog_main, &wd, 0, NULL);
   if (thread == NULL)
      fail_other(EXIT_VK_ERROR, "CreateThread failed for the sparse_create_during_bind watchdog");

   step_begin("sparse_create_during_bind: vkQueueBindSparse waiting for the unsignaled gate");
   VK_TRY(vkQueueBindSparse(g_sparse.queue, 1, &bsi, VK_NULL_HANDLE));
   SetEvent(wd.done);
   WaitForSingleObject(thread, INFINITE);
   CloseHandle(thread);
   CloseHandle(wd.done);
   step_ok();

   memset(&creator, 0, sizeof(creator));
   creator.size = (VkDeviceSize)4u * g_sparse.buf_block;
   creator.result = VK_SUCCESS;
   if (wd.fired) {
      /* gate 已由看门狗信号，再建对象测不到要测的情形 */
      printf("    %s: vkQueueBindSparse returned only after the watchdog signaled the gate on the host (limit %.0f ms): "
             "the entry waited on the CPU, the creation check is not run\n",
             test, (double)timeout_ms);
      bad++;
      gate_signaled = 1;
   } else {
      step_begin("sparse_create_during_bind: another thread creates a sparse residency buffer while the bind waits");
      thread = CreateThread(NULL, 0, sparse_creator_main, &creator, 0, NULL);
      if (thread == NULL)
         fail_other(EXIT_VK_ERROR, "CreateThread failed for the sparse_create_during_bind creator");
      if (WaitForSingleObject(thread, timeout_ms) == WAIT_TIMEOUT) {
         /* 建对象被绑定队列的等待挡住：主机信号 gate 让它返回，本项记失败 */
         memset(&ssi, 0, sizeof(ssi));
         ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
         ssi.semaphore = g_sparse.gate;
         ssi.value = gate_value;
         VK_TRY(vkSignalSemaphore(g.dev, &ssi));
         gate_signaled = 1;
         WaitForSingleObject(thread, INFINITE);
         printf("    %s: vkCreateBuffer returned only after the host signaled the gate (%.1f ms, limit %.0f ms): "
                "creating the object waited for the bind queue\n",
                test, creator.ms, (double)timeout_ms);
         bad++;
      }
      CloseHandle(thread);
      g_sparse.side_buf = creator.buf;
      if (creator.result != VK_SUCCESS)
         fail_vk("vkCreateBuffer (sparse residency, on the creator thread)", creator.result);
      step_ok();

      if (!gate_signaled) {
         /* 建对象返回时 gate 还没有信号，绑定的信号排在它之后，不应已经到这次的值 */
         VK_TRY(vkGetSemaphoreCounterValue(g.dev, g_sparse.sem, &counter));
         if (counter >= value) {
            printf("    %s: the bind's signal semaphore is already %llu before the gate was signaled, want below "
                   "%llu: the bind did not wait, the check proves nothing\n",
                   test, (unsigned long long)counter, (unsigned long long)value);
            bad++;
         }
         if (creator.ms >= SPARSE_BIND_ASYNC_LIMIT_MS) {
            printf("    %s: vkCreateBuffer took %.1f ms, want below %.0f ms\n", test, creator.ms,
                   SPARSE_BIND_ASYNC_LIMIT_MS);
            bad++;
         }

         step_begin("sparse_create_during_bind: signal the gate on the host");
         memset(&ssi, 0, sizeof(ssi));
         ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
         ssi.semaphore = g_sparse.gate;
         ssi.value = gate_value;
         VK_TRY(vkSignalSemaphore(g.dev, &ssi));
         step_ok();
      }
   }

   step_begin("sparse_create_during_bind: fill block 0 = 0x55555555 and read it back");
   sparse_record_buffer_copy(0, 1, 0x55555555u);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse_create_during_bind block 0", 1);
   g_step = "sparse_create_during_bind: verify block 0";
   bad += sparse_check_words(0x55555555u, "sparse_create_during_bind block 0");

   snprintf(detail, sizeof(detail),
            "vkCreateBuffer on another thread returned in %.1f ms, bind signal value before the gate %llu", creator.ms,
            (unsigned long long)counter);
   sparse_result(test, bad, detail);
}

static void
test_sparse_buffer(void)
{
   const char *test = "sparse-buffer";
   VkSparseMemoryBind binds[2];
   VkSparseBufferMemoryBindInfo bb;
   char detail[96];
   uint64_t block;
   uint32_t blocks, bad = 0;

   if (!sparse_buffer_setup(test, 3))
      return;
   block = g_sparse.buf_block;
   blocks = 4;
   printf("  buffer: %u blocks of %llu bytes, 3 blocks of device memory\n", blocks, (unsigned long long)block);

   /* 块 0 → 内存块 0，块 2 → 内存块 1 */
   memset(binds, 0, sizeof(binds));
   binds[0].resourceOffset = 0;
   binds[0].size = block;
   binds[0].memory = g_sparse.buf_mem;
   binds[0].memoryOffset = 0;
   binds[1].resourceOffset = 2 * block;
   binds[1].size = block;
   binds[1].memory = g_sparse.buf_mem;
   binds[1].memoryOffset = block;
   memset(&bb, 0, sizeof(bb));
   bb.buffer = g_sparse.buf;
   bb.bindCount = 2;
   bb.pBinds = binds;
   sparse_bind(&bb, 1, NULL, 0, "sparse-buffer: bind blocks 0 and 2");

   step_begin("sparse-buffer: fill block 0 = 0x11111111 and read it back");
   sparse_record_buffer_copy(0, 1, 0x11111111u);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-buffer block 0", 1);
   g_step = "sparse-buffer: verify block 0";
   bad += sparse_check_words(0x11111111u, "sparse-buffer block 0");

   step_begin("sparse-buffer: fill block 2 = 0x22222222 and read it back");
   sparse_record_buffer_copy(2 * block, 1, 0x22222222u);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-buffer block 2", 0);
   g_step = "sparse-buffer: verify block 2";
   bad += sparse_check_words(0x22222222u, "sparse-buffer block 2");

   binds[0].memoryOffset = 2 * block;
   bb.bindCount = 1;
   sparse_bind(&bb, 1, NULL, 0, "sparse-buffer: rebind block 0 to memory block 2");
   step_begin("sparse-buffer: fill block 0 = 0x33333333 and read it back");
   sparse_record_buffer_copy(0, 1, 0x33333333u);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-buffer rebind", 1);
   g_step = "sparse-buffer: verify the rebound block 0";
   bad += sparse_check_words(0x33333333u, "sparse-buffer rebound block 0");

   /* 绑回内存块 0：上一次写入落在内存块 2，内存块 0 的内容不应被动过 */
   binds[0].memoryOffset = 0;
   sparse_bind(&bb, 1, NULL, 0, "sparse-buffer: rebind block 0 back to memory block 0");
   step_begin("sparse-buffer: read block 0 after rebinding it back");
   sparse_record_buffer_copy(0, 0, 0);
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-buffer rebind back", 1);
   g_step = "sparse-buffer: verify block 0 after rebinding it back";
   bad += sparse_check_words(0x11111111u, "sparse-buffer block 0 after rebinding");

   snprintf(detail, sizeof(detail), "%u blocks of %llu bytes", blocks, (unsigned long long)block);
   sparse_result(test, bad, detail);
}

/* 稀疏二维图像：R8G8B8A8_UNORM 512x512、1 级。块形状取 vkGetImageSparseMemoryRequirements2；
 * 两块分别绑到内存的第 0、1 块，写入两种按纹素坐标算的图案并读回；再把第一块改绑到 NULL
 * 与内存第 2 块，写入第三种图案并读回。mip 尾与未绑的块不读写。 */
static void
test_sparse_image(void)
{
   const char *test = "sparse-image";
   const uint32_t width = 512u, height = 512u;
   VkExtent3D gran;
   VkMemoryRequirements mreq;
   VkDeviceSize block, region_bytes;
   VkOffset3D off2;
   VkSparseImageMemoryBind ibs[2];
   VkSparseImageMemoryBindInfo ibi;
   VkBufferImageCopy copies[2];
   char detail[96];
   uint32_t bad = 0;

   step_begin("sparse-image: vkCreateImage");
   {
      VkImageCreateInfo ici;
      memset(&ici, 0, sizeof(ici));
      ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
      ici.flags = VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
      ici.imageType = VK_IMAGE_TYPE_2D;
      ici.format = VK_FORMAT_R8G8B8A8_UNORM;
      ici.extent.width = width;
      ici.extent.height = height;
      ici.extent.depth = 1;
      ici.mipLevels = 1;
      ici.arrayLayers = 1;
      ici.samples = VK_SAMPLE_COUNT_1_BIT;
      ici.tiling = VK_IMAGE_TILING_OPTIMAL;
      ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      VK_TRY(vkCreateImage(g.dev, &ici, NULL, &g_sparse.image));
   }
   step_ok();

   step_begin("sparse-image: sparse memory requirements");
   {
      VkImageSparseMemoryRequirementsInfo2 smri;
      VkSparseImageMemoryRequirements2 reqs[4];
      uint32_t nreq = 0;

      memset(&smri, 0, sizeof(smri));
      smri.sType = VK_STRUCTURE_TYPE_IMAGE_SPARSE_MEMORY_REQUIREMENTS_INFO_2;
      smri.image = g_sparse.image;
      vkGetImageSparseMemoryRequirements2(g.dev, &smri, &nreq, NULL);
      if (nreq > 4)
         nreq = 4;
      memset(reqs, 0, sizeof(reqs));
      for (uint32_t i = 0; i < nreq; i++)
         reqs[i].sType = VK_STRUCTURE_TYPE_SPARSE_IMAGE_MEMORY_REQUIREMENTS_2;
      vkGetImageSparseMemoryRequirements2(g.dev, &smri, &nreq, reqs);
      memset(&gran, 0, sizeof(gran));
      if (nreq != 0)
         gran = reqs[0].memoryRequirements.formatProperties.imageGranularity;
      if (nreq == 0 || reqs[0].memoryRequirements.imageMipTailFirstLod == 0 || gran.width == 0 || gran.height == 0 ||
          gran.depth != 1) {
         printf(" FAILED\n");
         printf("ERROR: the sparse image reports %u requirement entries, mip tail first lod %u, block %ux%ux%u: "
                "region binds are not possible\n",
                nreq, nreq != 0 ? reqs[0].memoryRequirements.imageMipTailFirstLod : 0, gran.width, gran.height,
                gran.depth);
         fflush(stdout);
         sparse_result(test, 1, "the whole image is a mip tail or the driver reports no usable sparse block");
         return;
      }
      vkGetImageMemoryRequirements(g.dev, g_sparse.image, &mreq);
      region_bytes = (VkDeviceSize)gran.width * gran.height * 4u;
      if (mreq.alignment == 0) {
         printf(" FAILED\n");
         printf("ERROR: the sparse image reports memory alignment 0\n");
         fflush(stdout);
         sparse_result(test, 1, "the sparse image reports memory alignment 0");
         return;
      }
      block = sparse_align_up(region_bytes, mreq.alignment);
      g_sparse.img_mem = sparse_alloc(mreq, 3 * block, "sparse image memory");
   }
   step_ok();

   /* 第二块放在 (2 个块宽, 1 个块高)：块宽 128、块高 128 时是 (256,128)。块比图大时退到邻块 */
   off2.x = 3u * gran.width <= width ? 2u * gran.width : gran.width;
   off2.y = 2u * gran.height <= height ? gran.height : 0u;
   off2.z = 0;
   if (off2.x + gran.width > width || off2.y + gran.height > height || (off2.x == 0u && off2.y == 0u)) {
      printf(" FAILED\n");
      printf("ERROR: the sparse block %ux%u does not fit twice inside the %ux%u image\n", gran.width, gran.height,
             width, height);
      fflush(stdout);
      sparse_result(test, 1, "the sparse block shape leaves no second block inside the image");
      return;
   }
   printf("  image: %ux%u R8G8B8A8_UNORM, sparse block %ux%ux%u texels (%llu bytes), memory alignment %llu, "
          "second block at (%u,%u)\n",
          width, height, gran.width, gran.height, gran.depth, (unsigned long long)region_bytes,
          (unsigned long long)mreq.alignment, off2.x, off2.y);

   step_begin("sparse-image: staging buffer");
   host_buf_create_usage(&g_sparse.stage, 2 * region_bytes,
                         VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "sparse image staging");
   step_ok();

   memset(ibs, 0, sizeof(ibs));
   for (uint32_t i = 0; i < 2; i++) {
      ibs[i].subresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      ibs[i].subresource.mipLevel = 0;
      ibs[i].subresource.arrayLayer = 0;
      ibs[i].offset.x = i == 0 ? 0u : off2.x;
      ibs[i].offset.y = i == 0 ? 0u : off2.y;
      ibs[i].offset.z = 0;
      ibs[i].extent = gran;
      ibs[i].memory = g_sparse.img_mem;
      ibs[i].memoryOffset = (VkDeviceSize)i * block;
   }
   memset(&ibi, 0, sizeof(ibi));
   ibi.image = g_sparse.image;
   ibi.bindCount = 2;
   ibi.pBinds = ibs;
   sparse_bind(NULL, 0, &ibi, 1, "sparse-image: bind blocks (0,0) and the second block");

   for (uint32_t i = 0; i < 2; i++) {
      memset(&copies[i], 0, sizeof(copies[i]));
      copies[i].bufferOffset = (VkDeviceSize)i * region_bytes;
      copies[i].bufferRowLength = gran.width;
      copies[i].bufferImageHeight = gran.height;
      copies[i].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      copies[i].imageSubresource.layerCount = 1;
      copies[i].imageOffset.x = i == 0 ? 0u : off2.x;
      copies[i].imageOffset.y = i == 0 ? 0u : off2.y;
      copies[i].imageExtent = gran;
   }

   step_begin("sparse-image: copy two patterns in and read them back");
   sparse_fill_pattern((uint8_t *)g_sparse.stage.map, gran.width, gran.height, 0x40u);
   sparse_fill_pattern((uint8_t *)g_sparse.stage.map + region_bytes, gran.width, gran.height, 0x80u);
   mapped_range_op(g_sparse.stage.mem, g_sparse.stage.flags, 0); /* 主机写入，GPU 读之前 flush */
   {
      VkImageMemoryBarrier imb;
      VkCommandBufferBeginInfo bi;

      VK_TRY(vkResetCommandBuffer(g_sparse.cmd, 0));
      memset(&bi, 0, sizeof(bi));
      bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      VK_TRY(vkBeginCommandBuffer(g_sparse.cmd, &bi));
      memset(&imb, 0, sizeof(imb));
      imb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      imb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      imb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      imb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
      imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      imb.image = g_sparse.image;
      imb.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      imb.subresourceRange.levelCount = 1;
      imb.subresourceRange.layerCount = 1;
      vkCmdPipelineBarrier(g_sparse.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                           NULL, 0, NULL, 1, &imb);
      vkCmdCopyBufferToImage(g_sparse.cmd, g_sparse.stage.buf, g_sparse.image, VK_IMAGE_LAYOUT_GENERAL, 2, copies);
      memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
      vkCmdCopyImageToBuffer(g_sparse.cmd, g_sparse.image, VK_IMAGE_LAYOUT_GENERAL, g_sparse.stage.buf, 2, copies);
      memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
      VK_TRY(vkEndCommandBuffer(g_sparse.cmd));
   }
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-image patterns", 1);
   g_step = "sparse-image: verify";
   mapped_range_op(g_sparse.stage.mem, g_sparse.stage.flags, 1);
   bad += sparse_check_pattern((const uint8_t *)g_sparse.stage.map, gran.width, gran.height, 0x40u,
                               "sparse-image block (0,0)");
   bad += sparse_check_pattern((const uint8_t *)g_sparse.stage.map + region_bytes, gran.width, gran.height, 0x80u,
                               "sparse-image second block");

   /* 第一块先改绑到 NULL（映到黑洞），再绑到内存第 2 块 */
   ibs[0].memory = VK_NULL_HANDLE;
   ibs[0].memoryOffset = 0;
   ibi.bindCount = 1;
   sparse_bind(NULL, 0, &ibi, 1, "sparse-image: unbind block (0,0) (it is mapped to the black hole)");
   ibs[0].memory = g_sparse.img_mem;
   ibs[0].memoryOffset = 2 * block;
   sparse_bind(NULL, 0, &ibi, 1, "sparse-image: bind block (0,0) to memory block 2");

   step_begin("sparse-image: write a third pattern into block (0,0) and read it back");
   sparse_fill_pattern((uint8_t *)g_sparse.stage.map, gran.width, gran.height, 0xc0u);
   mapped_range_op(g_sparse.stage.mem, g_sparse.stage.flags, 0);
   {
      VkCommandBufferBeginInfo bi;
      VK_TRY(vkResetCommandBuffer(g_sparse.cmd, 0));
      memset(&bi, 0, sizeof(bi));
      bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      VK_TRY(vkBeginCommandBuffer(g_sparse.cmd, &bi));
      vkCmdCopyBufferToImage(g_sparse.cmd, g_sparse.stage.buf, g_sparse.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copies[0]);
      memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
      vkCmdCopyImageToBuffer(g_sparse.cmd, g_sparse.image, VK_IMAGE_LAYOUT_GENERAL, g_sparse.stage.buf, 1, &copies[0]);
      memory_barrier(g_sparse.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                     VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
      VK_TRY(vkEndCommandBuffer(g_sparse.cmd));
   }
   step_ok();
   sparse_submit(g_sparse.cmd, "sparse-image rebind", 1);
   g_step = "sparse-image: verify the rebound block";
   mapped_range_op(g_sparse.stage.mem, g_sparse.stage.flags, 1);
   bad += sparse_check_pattern((const uint8_t *)g_sparse.stage.map, gran.width, gran.height, 0xc0u,
                               "sparse-image block (0,0) after rebinding");

   snprintf(detail, sizeof(detail), "%ux%u sparse block %ux%u, two binds and one rebind", width, height, gran.width,
            gran.height);
   sparse_result(test, bad, detail);
}

/* -sparse 的入口：特性缺项时只打印 SKIP（不计失败，退出码不变），否则运行缓冲与图像两项 */
static void
test_sparse(void)
{
   if (g_sparse_skip != NULL) {
      printf("TEST sparse SKIP reason=%s\n", g_sparse_skip);
      fflush(stdout);
      return;
   }
   if (g_sparse.queue == VK_NULL_HANDLE) {
      printf("TEST sparse SKIP reason=no queue of the sparse binding family was created\n");
      fflush(stdout);
      return;
   }

   printf("-- test 6 sparse: sparse buffer and sparse 512x512 R8G8B8A8 image, all offscreen\n");

   step_begin("sparse: semaphore + command buffer");
   {
      VkSemaphoreTypeCreateInfo tci;
      VkSemaphoreCreateInfo sci;

      memset(&tci, 0, sizeof(tci));
      tci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
      tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
      tci.initialValue = 0;
      memset(&sci, 0, sizeof(sci));
      sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      sci.pNext = g_sparse_timeline_api ? &tci : NULL;
      VK_TRY(vkCreateSemaphore(g.dev, &sci, NULL, &g_sparse.sem));
      g_sparse.timeline = g_sparse_timeline_api;
      g_sparse.sem_value = 0;
      if (!g_sparse.timeline) {
         VkFenceCreateInfo fci;
         memset(&fci, 0, sizeof(fci));
         fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
         VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g_sparse.bind_fence));
      }
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 1;
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, &g_sparse.cmd));
   }
   step_ok();
   printf("  sparse queue family %u, %s semaphore, %s\n", g_sparse_fam,
          g_sparse.timeline ? "timeline" : "binary + fence",
          g_sparse.queue == g.queue ? "shared with the compute queue" : "its own queue");

   test_sparse_buffer();
   sparse_free_resources();
   test_sparse_image();
   sparse_free_resources();
   test_sparse_bind_async();
   sparse_free_resources();
   test_sparse_create_during_bind();
   sparse_free_resources();
}

static void
usage(void)
{
   printf("vkcompute %s\n"
          "usage: vkcompute [-d <device index>] [-n <elements, multiple of 64>] [-t <timeout ms>] [-c] [-v] [-q] [-x] [-r]\n"
          "                 [--validate] [-split] [-long [-long-ms <ms>] [-long-wgs <n>] [-long-iters <n>]] [-cond] [-longvec]\n"
          "                 [-wgexp] [-untyped] [-cmat] [-copyind] [-sparse]\n"
          "  default: first device whose name contains \"Mali\" (else device 0), n 4096, timeout 10000 ms\n"
          "  three default tests: dispatch, fill+copy, resubmit (RESULT pass=3)\n"
          "  -v verbose; -q no VK_EXT_debug_utils (VK_DEBUG lines); -x flip one readback value of test 1 on the host\n"
          "  (checks the checker: expect FAIL, exit 1); -c prefer a HOST_CACHED memory type (flush/invalidate path)\n"
          "  -r on VK_ERROR_DEVICE_LOST: destroy the device, re-create it on the same physical device and re-run\n"
          "     the three tests once (second run all pass -> print RECOVERED, exit 0; board validation: run this\n"
          "     while kmtsmoke -Hang TDRs the adapter)\n"
          "  --validate enable VK_LAYER_KHRONOS_validation (PC self-test, S4b-12, needs the Vulkan SDK): print\n"
          "     'VALIDATION <severity> <id>: <msg>' per message + a 'VALIDATION errors=N warnings=M perf=K'\n"
          "     summary; errors>0 -> exit 7; missing layer/debug-utils -> exit 3; implies debug utils even with -q\n"
          "  -split   vkCmdDispatchBase with base workgroup (5,3,1), 37x11x3 workgroups of 8x4x2 threads; every\n"
          "     invocation writes its workgroup id, num workgroups and global id, every workgroup counts its 64\n"
          "     invocations with an atomic add. The host checks the ids and the counts; with the driver splitting\n"
          "     this dispatch (RK_VK_SPLIT_FORCE_PIECES=4) the same checks must still pass\n"
          "  -long    long compute dispatch (1024 workgroups of 64 threads). A calibration dispatch with the\n"
          "     workgroup size specialized to 32 picks the iteration count (divided by the measured 0.40, the\n"
          "     fraction of the target the 64-thread run reaches without any margin), then the dispatch runs twice per attempt; each run\n"
          "     prints 'TEST long attempt=<k> run=<1|2> iters=<n> wgs=<n> wg_ms=<t> gpu_ms=<t> PASS|FAIL' and is\n"
          "     checked against the closed form of the linear congruential step; the last run of the last attempt\n"
          "     must span at least 0.75 x -long-ms of one workgroup. wg_ms is the same number as gpu_ms (the\n"
          "     span between the two timestamps); it is that workgroup's own span only when wgs = 1 and no\n"
          "     other process presses the GPU, otherwise the span only grows by the time sliced to the others.\n"
          "     A run that comes out short is repeated with the iteration count scaled by the measured ratio,\n"
          "     at most 3 attempts, and only the last attempt is judged\n"
          "  -long-ms <ms> target GPU time of -long: 4000 if the device name contains \"Mali\", else 300 (keeps a\n"
          "     PC GPU from hitting its own timeout reset); the fence wait is max(-t, 4 x this value)\n"
          "  -long-wgs <n> workgroups of the timed -long dispatch instead of 1024 (1..65536): the target time is\n"
          "     spread over n workgroups, so each of them runs longer (n=4 with -long-ms 1200 puts one\n"
          "     workgroup at 1..3 s). A suspend request is acknowledged only after the running workgroups\n"
          "     finish, so this is the load that can miss the driver's 900 ms preemption answer deadline;\n"
          "     with the default 1024 workgroups a dispatch lasts seconds but each workgroup is tens of\n"
          "     milliseconds and the acknowledgement arrives in tens of milliseconds\n"
          "  -long-iters <n> iteration count of the timed -long dispatch instead of the calibrated one\n"
          "     (1..2000000000): calibration and the 0.40 ratio are skipped and the length is not judged, so a\n"
          "     caller can first measure unconditioned 'n iterations = one workgroup takes X ms' (wgs = 1, alone\n"
          "     on the GPU) and then use the same n for the concurrent load\n"
          "  -cond    ten conditional-rendering checks: zero/non-zero 32-bit predicates, inverted predicates,\n"
          "     direct/indirect/base/secondary dispatch, a vkCmdFillBuffer predicate write with a barrier, and\n"
          "     an unaffected fill inside the conditional block. Each prints TEST cond.<n> PASS|FAIL|SKIP;\n"
          "     unsupported extension/feature or inheritedConditionalRendering is counted as SKIP in RESULT\n"
          "  -longvec three VK_EXT_shader_long_vector checks: longvec5_u32 (64 invocations, 5 x uint,\n"
          "     out = (in << 3) ^ 0x55, the padding after each vector must stay untouched), longvec8_f32\n"
          "     (64 invocations, 8 x float, out = in * 2 + 1) and longvec1024_f32 (1 invocation, 1024 x float,\n"
          "     out = in + 1). Each prints TEST <name> PASS|FAIL|SKIP; no extension, longVector false or Vulkan\n"
          "     below 1.2 skips all three, more components than maxVectorComponents skips that one\n"
          "  -wgexp   five VK_KHR_workgroup_memory_explicit_layout checks, instance and device at Vulkan 1.3:\n"
          "     wgexp_alias32 (aliased uint[64] and float[64] blocks), wgexp_alias8 (aliased uint[16] and\n"
          "     uint8_t[64]), wgexp_alias16 (aliased uint[32] and uint16_t[64]), wgexp_scalar (scalar-layout\n"
          "     struct { float; vec3; }[16] aliased with uint[64]) and wgexp_size (two non-aliased blocks\n"
          "     whose sizes add up to maxComputeSharedMemorySize, array length a specialization constant).\n"
          "     Each prints TEST <name> PASS|FAIL|SKIP; a missing extension, feature or 8/16-bit/scalar bit\n"
          "     skips the affected checks and is counted as SKIP in RESULT\n"
          "  -untyped four VK_KHR_shader_untyped_pointers checks: untyped_pun (uint-addressed buffer read and\n"
          "     written as float), untyped_ptr_chain (OpUntypedPtrAccessChainKHR with a 4-byte element stride,\n"
          "     needs variablePointersStorageBuffer), untyped_u8vec4 (u8vec4 read through an untyped pointer\n"
          "     and packed back to uint, needs shaderInt8 and storageBuffer8BitAccess) and untyped_wgvar (an\n"
          "     untyped variable over a Workgroup block, needs VK_KHR_workgroup_memory_explicit_layout). Each\n"
          "     prints TEST <name> PASS|FAIL|SKIP; a missing extension or feature skips the affected checks\n"
          "  -cmat    VK_KHR_cooperative_matrix: enumerate vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR and\n"
          "     run one multiply-accumulate per subgroup property set whose types are f32/f32->f32,\n"
          "     f16/f16->f32, s8/s8->s32 or u8/u8->u32, once row-major and once column-major (the row stride\n"
          "     is 4 elements wider than packed). M, N, K, the local size (the device subgroupSize), the layout\n"
          "     and the three strides are specialization constants; the host computes the expected matrix by a\n"
          "     plain triple loop. Prints TEST cmat_<type>_<M>x<N>x<K>_<row|col> PASS|FAIL per run; other type\n"
          "     combinations print SKIP reason=no-shader; no extension prints 'TEST cmat SKIP reason=no-extension'\n"
          "  -copyind VK_KHR_copy_memory_indirect: four checked cases and one bandwidth readout. copyind_sizes\n"
          "     records ten commands (4, 8, 12, 16, 20, 60, 1020, 4096, 65540 and 1048588 bytes) whose source\n"
          "     and destination offsets cycle through 0/4/8/12 modulo 16; copyind_multi sends three commands\n"
          "     with strides 24 and 28 from command regions that are only 4-byte aligned (mod 8 = 4); copyind_gpu\n"
          "     has a compute shader write the command, then a compute -> COPY_INDIRECT -> host barrier pair;\n"
          "     copyind_zero copies 0 bytes (guards unchanged, last so earlier results are printed first);\n"
          "     copyind_bw copies 16 MiB and prints 'TEST copyind_bw size=16777216 gpu_ms=<t> gbps=<x>' as a\n"
          "     readout only. Data is src[i] = i * 2654435761 xor 0xC0FFEE01, with 64-byte 0xA5 guards on both\n"
          "     sides of every destination region; the host checks each word and both guards. The device enables\n"
          "     bufferDeviceAddress, VK_KHR_copy_memory_indirect and indirectMemoryCopy, and the probe first\n"
          "     checks that VkPhysicalDeviceCopyMemoryIndirectPropertiesKHR::supportedQueues includes the compute\n"
          "     bit (otherwise one FAIL line writes the value). Instance and device are at Vulkan 1.3; a missing\n"
          "     extension, feature or entry point skips the affected checks with the reason\n"
          "  -sparse  sparse buffer (4 blocks) and sparse 2D image (R8G8B8A8 512x512): bind blocks to device\n"
          "     memory through vkQueueBindSparse, fill and copy back, rebind one block and check that the\n"
          "     memory contents did not move; sparse_bind_async: a bind that waits for an unsignaled timeline\n"
          "     semaphore must return within 100 ms, then the host signals it and block 0 is filled and checked;\n"
          "     sparse_create_during_bind: while such a bind waits, vkCreateBuffer of a sparse residency buffer\n"
          "     on another thread must return within 100 ms, then the host signals the semaphore and block 0 is\n"
          "     checked (both skipped without timeline semaphores); all offscreen, nothing is drawn. Missing sparseBinding,\n"
          "     sparseResidencyBuffer, sparseResidencyImage2D or a sparse binding queue family prints\n"
          "     'TEST sparse SKIP reason=<what is missing>' and is not counted as a failure\n"
          "  no window is opened: nothing is drawn, there is no visible output\n"
          "exit: 0 pass, 1 mismatch, 2 vulkan-1.dll not loaded, 3 vkCreateInstance failed (or --validate\n"
          "      prerequisites missing), 4 Vulkan error, 5 TIMEOUT, 6 no suitable device, 7 validation layer\n"
          "      reported errors (--validate), 10 abort(), 11 UCRT invalid parameter (INVALID_PARAMETER block),\n"
          "      64 usage, 0xC00000xx crash (0xC0000409 = fail-fast without CRASH block)\n"
          "  --test-invalid-param: call _dup(0x10000) to check the INVALID_PARAMETER block (expect exit 11)\n",
          VKCOMPUTE_VERSION);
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

int
main(int argc, char **argv)
{
   install_crash_handlers();
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   uint32_t want_dev = UINT32_MAX, timeout_ms = 10000;
   g.n = 4096;
   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-v") == 0) {
         g.verbose = 1;
      } else if (strcmp(a, "-x") == 0) {
         g.inject = 1;
      } else if (strcmp(a, "-q") == 0) {
         g.quiet = 1;
      } else if (strcmp(a, "-c") == 0) {
         g.cached = 1;
      } else if (strcmp(a, "-r") == 0) {
         g.recover = 1;
      } else if (strcmp(a, "-split") == 0) {
         g.split_test = 1;
      } else if (strcmp(a, "-long") == 0) {
         g.long_test = 1;
      } else if (strcmp(a, "-cond") == 0) {
         g.cond_test = 1;
      } else if (strcmp(a, "-longvec") == 0) {
         g.longvec_test = 1;
      } else if (strcmp(a, "-wgexp") == 0) {
         g.wgexp_test = 1;
      } else if (strcmp(a, "-untyped") == 0) {
         g.untyped_test = 1;
      } else if (strcmp(a, "-cmat") == 0) {
         g.cmat_test = 1;
      } else if (strcmp(a, "-copyind") == 0) {
         g.copyind_test = 1;
      } else if (strcmp(a, "-sparse") == 0) {
         g.sparse_test = 1;
      } else if (strcmp(a, "-long-ms") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.long_ms)) {
         i++;
      } else if (strcmp(a, "-long-wgs") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.long_wgs)) {
         i++;
      } else if (strcmp(a, "-long-iters") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.long_iters) &&
                 g.long_iters != 0) {
         i++;                                      /* 0 和"没给"分不开，按用法错误处理 */
      } else if (strcmp(a, "--validate") == 0) {
         g_validate = 1;
      } else if (strcmp(a, "-d") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &want_dev)) {
         i++;
      } else if (strcmp(a, "-n") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.n)) {
         i++;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &timeout_ms)) {
         i++;
      } else if (strcmp(a, "--test-invalid-param") == 0) {
         g_step = "--test-invalid-param";
         test_invalid_param();
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   if (g.n < LOCAL_SIZE || g.n % LOCAL_SIZE != 0 || g.n > (1u << 24) || timeout_ms == 0 || g.long_ms > 600000u ||
       g.long_wgs > 65536u || g.long_iters > 2000000000u) {
      usage();
      return EXIT_USAGE;
   }
   g.timeout_ns = (uint64_t)timeout_ms * 1000000ull;

   printf("vkcompute %s, %s build; n %u, timeout %u ms, shader %u words sha256 %.16s\n", VKCOMPUTE_VERSION,
#if defined(_M_ARM64)
          "ARM64",
#else
          "x64",
#endif
          g.n, timeout_ms, VKCOMPUTE_SPV_WORDS, VKCOMPUTE_SPV_SHA256);
   fflush(stdout);

   /* ---- loader ---- */
   step_begin("LoadLibraryW(vulkan-1.dll)");
   g.lib = LoadLibraryW(L"vulkan-1.dll");
   if (g.lib == NULL) {
      printf(" FAILED (GetLastError %lu)\n", GetLastError());
      return finish(EXIT_NO_LOADER);
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g.lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf(" FAILED (no vkGetInstanceProcAddr)\n");
      return finish(EXIT_NO_LOADER);
   }
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf(" FAILED (no vkCreateInstance)\n");
      return finish(EXIT_NO_LOADER);
   }
   step_ok();

   uint32_t api_loader = VK_API_VERSION_1_0;
   if (vkEnumerateInstanceVersion != NULL)
      (void)vkEnumerateInstanceVersion(&api_loader);
   printf("instance version %u.%u.%u\n", VK_API_VERSION_MAJOR(api_loader), VK_API_VERSION_MINOR(api_loader),
          VK_API_VERSION_PATCH(api_loader));
   if (api_loader < VK_API_VERSION_1_1) {
      g_step = "vkEnumerateInstanceVersion";
      printf("ERROR: the Vulkan loader is 1.0; SPIR-V 1.3 needs a Vulkan 1.1 instance\n");
      return finish(EXIT_INSTANCE);
   }

   /* ---- instance ---- */
   step_begin("vkCreateInstance");
   {
      VkApplicationInfo app;
      memset(&app, 0, sizeof(app));
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.pApplicationName = "vkcompute";
      app.applicationVersion = 1;
      app.pEngineName = "gpu-win";
      app.engineVersion = 1;
      /* -sparse 的时间线信号量是 1.2 的功能：loader 支持时按 1.2 建实例。
       * 1.1 实例下 VkPhysicalDeviceVulkan12Properties 不属于该版本，校验层读不到
       * maxTimelineSemaphoreValueDifference，会把每一次信号与等待都判为超出上限。
       * -longvec 的 VK_EXT_shader_long_vector 依赖 Vulkan 1.2，同样按 1.2 建。
       * -wgexp 与 -untyped 的着色器是 SPIR-V 1.6（--target-env vulkan1.3），loader 支持时按 1.3 建；
       * -cmat 的四个着色器同样是 SPIR-V 1.6。其余情况用 1.1（SPIR-V 1.3 只需要 1.1）。 */
      const int wants_13 = g.wgexp_test || g.untyped_test || g.cmat_test || g.copyind_test;
      if (wants_13 && api_loader >= VK_API_VERSION_1_3)
         g_instance_api = VK_API_VERSION_1_3;
      else if ((g.sparse_test || g.longvec_test) && api_loader >= VK_API_VERSION_1_2)
         g_instance_api = VK_API_VERSION_1_2;
      else
         g_instance_api = VK_API_VERSION_1_1;
      app.apiVersion = g_instance_api;
      /* VK_EXT_debug_utils：有就启用（--validate 即使有 -q 也要），messenger 同时链在 pNext 上（收 vkCreateInstance 期间的消息） */
      int use_debug = 0;
      if ((!g.quiet || g_validate) && vkEnumerateInstanceExtensionProperties != NULL) {
         VkExtensionProperties ext[256];
         uint32_t next = 256;
         const VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &next, ext);
         for (uint32_t i = 0; (r == VK_SUCCESS || r == VK_INCOMPLETE) && i < next; i++)
            if (strcmp(ext[i].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
               use_debug = 1;
      }
      /* --validate：核 VK_LAYER_KHRONOS_validation 与 VK_EXT_debug_utils 都在，缺了打印一行退出 3（避免假 PASS） */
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
            printf(" FAILED\nVALIDATION: --validate but %s\n", miss);
            return finish(EXIT_INSTANCE);
         }
      }
      static const char *const debug_ext[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
      static const char *const validation_layers[] = {VALIDATION_LAYER};
      VkDebugUtilsMessengerCreateInfoEXT mci;
      memset(&mci, 0, sizeof(mci));
      mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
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
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                         \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing instance entry point " #name);
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE
   step_ok();

   /* ---- 选物理设备 ---- */
   step_begin("vkEnumeratePhysicalDevices");
   uint32_t ndev = 0;
   {
      /* loader 1.3/1.4：所有驱动合计 0 个设备时返回 VK_ERROR_INITIALIZATION_FAILED（"Failed to detect any valid GPUs"） */
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, NULL);
      if (r == VK_ERROR_INITIALIZATION_FAILED)
         ndev = 0;
      else if (r != VK_SUCCESS)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   if (ndev == 0)
      fail_other(EXIT_NO_DEVICE, "0 physical devices (PanVK: device missing / not brought up; run vkmini with "
                                 "PANVK_DEBUG=startup)");
   VkPhysicalDevice pds[16];
   if (ndev > 16)
      ndev = 16;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);
      if (r != VK_SUCCESS && r != VK_INCOMPLETE)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   step_ok();
   VkPhysicalDeviceProperties props;
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < ndev; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      printf("  device[%u] %s (api %u.%u.%u, vendor 0x%04x, device 0x%08x)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
             VK_API_VERSION_PATCH(p.apiVersion), p.vendorID, p.deviceID);
      if (want_dev == UINT32_MAX && pick == UINT32_MAX && strstr(p.deviceName, "Mali") != NULL)
         pick = i;
   }
   if (want_dev != UINT32_MAX) {
      if (want_dev >= ndev) {
         g_step = "select device";
         printf("ERROR: -d %u but only %u device(s)\n", want_dev, ndev);
         cleanup();
         return finish(EXIT_USAGE);
      }
      pick = want_dev;
   } else if (pick == UINT32_MAX) {
      printf("  no device name contains \"Mali\": using device 0\n");
      pick = 0;
   }
   g.pd = pds[pick];
   vkGetPhysicalDeviceProperties(g.pd, &props);
   snprintf(g.dev_name, sizeof(g.dev_name), "%s", props.deviceName);
   printf("  using device[%u] %s\n", pick, g.dev_name);
   g_step = "select device";
   if (props.apiVersion < VK_API_VERSION_1_1) {
      printf("ERROR: device apiVersion < 1.1 (SPIR-V 1.3 shader needs 1.1)\n");
      cleanup();
      return finish(EXIT_NO_DEVICE);
   }

   /* 队列族：第一个带 COMPUTE 的 */
   uint32_t qfam = UINT32_MAX;
   uint32_t ts_bits = 0;
   {
      uint32_t nq = 0;
      VkQueueFamilyProperties qf[16];
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
      if (nq > 16)
         nq = 16;
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
      for (uint32_t i = 0; i < nq && qfam == UINT32_MAX; i++)
         if ((qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && qf[i].queueCount > 0) {
            qfam = i;
            ts_bits = qf[i].timestampValidBits; /* -long 用时间戳查询量 GPU 时间，这里一并记下 */
            g.qflags = qf[i].queueFlags;        /* -cond 的绘制项要这一族有 GRAPHICS 位 */
         }
   }
   if (qfam == UINT32_MAX) {
      printf("ERROR: no queue family with COMPUTE\n");
      cleanup();
      return finish(EXIT_NO_DEVICE);
   }
   printf("  queue family %u\n", qfam);
   g.ts_bits = ts_bits;
   g.ts_period_ns = (double)props.limits.timestampPeriod;
   g.ts_mask = ts_bits >= 64 ? UINT64_MAX : ((1ull << ts_bits) - 1ull);

   VkPhysicalDeviceConditionalRenderingFeaturesEXT cond_features;
   query_cond_caps(&cond_features);
   VkPhysicalDeviceShaderLongVectorFeaturesEXT longvec_features;
   query_longvec_caps(&props, &longvec_features);
   /* -wgexp 与 -untyped：建设备之前查两个扩展与各自要的特性；缺项时按组或按用例记 SKIP */
   query_spv_caps(&props);
   /* -cmat：建设备之前查扩展、主特性、四个着色器要的特性、subgroupSize 与属性表；缺项时按组或用例记 SKIP */
   query_cmat_caps(&props);
   /* -copyind：建设备之前查扩展、indirectMemoryCopy、bufferDeviceAddress、synchronization2 与 supportedQueues */
   query_copyind_caps(&props);
   /* -sparse：建设备之前查明特性与稀疏绑定队列族；缺项时正常建不带稀疏队列的设备 */
   if (g.sparse_test)
      sparse_detect(&props);

   /* -r：设 setjmp 跳板。DEVICE_LOST 在设备会话任何一步冒出来
    *（fail_vk）→ 设备级清理后 longjmp 回这里 → 顺序执行落到下面的
    * "---- 设备 ----"段，恢复遍重运行整个设备会话。这里只用 g.* 与 setjmp
    * 之前就定值、之后不改的局部量（qfam/props 等），longjmp 返回后读它们
    * 是安全的 */
   if (g.recover) {
      if (setjmp(g_recover_jmp) != 0) {
         g.recovering = 1;
         printf("\n-- recovery (-r): re-creating the device on \"%s\" (same physical device) "
                "and re-running the three tests once\n",
                g.dev_name);
         fflush(stdout);
      }
      g_recover_armed = 1;
   }

   /* ---- 设备 ---- */
   /* 恢复遍：longjmp 回上面 setjmp 后顺序执行落到这里，整个设备会话重运行一遍 */
   g.session_fail = 0;
   step_begin("vkCreateDevice");
   {
      const float prio = 1.0f;
      const int sparse_device = g.sparse_test && g_sparse_feat_ok;
      /* 与计算同族且有第二个队列时用第二个队列；只有一个队列时与计算队列共用同一个 */
      const int sparse_own_queue = sparse_device && (g_sparse_fam != qfam || g_sparse_fam_queues >= 2);
      VkDeviceQueueCreateInfo qcis[2];
      VkDeviceQueueCreateInfo *qci = &qcis[0];
      uint32_t nqci = 1;
      VkPhysicalDeviceVulkan11Features v11;
      VkPhysicalDeviceVulkan12Features v12;
      VkPhysicalDeviceVulkan13Features v13;
      VkPhysicalDeviceFeatures2 f2;
      VkDeviceCreateInfo dci;
      VkResult cdr;

      memset(qcis, 0, sizeof(qcis));
      qcis[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qcis[0].queueFamilyIndex = qfam;
      qcis[0].queueCount = 1;
      qcis[0].pQueuePriorities = &prio;
      /* -sparse：计算队列之外再加一条稀疏绑定队列；同族时用该族的第二个队列 */
      if (sparse_device) {
         if (g_sparse_fam == qfam && sparse_own_queue)
            qcis[0].queueCount = 2;
         else if (g_sparse_fam != qfam) {
            qcis[1] = qcis[0];
            qcis[1].queueFamilyIndex = g_sparse_fam;
            nqci = 2;
         }
      }
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.queueCreateInfoCount = nqci;
      dci.pQueueCreateInfos = qci;
      /* 各可选组的扩展名与特性结构依次接到链头：长向量 → 条件渲染 → 无类型指针 → 变量指针 →
       * 工作组显式布局 → 间接内存拷贝 → 协作矩阵；Features2（带 shaderInt16）、Vulkan11Features 与
       * Vulkan12Features 在最后，它们承载本组用到的提升特性。同一特性不在多个结构里重复
       *（Vulkan11/12Features 与小结构不能同链）。 */
      const int spv_groups = g.wgexp_test || g.untyped_test;
      const int cmat_group = g.cmat_test && g.cmat_skip == NULL;
      const int copyind_group = g.copyind_test && g_copyind_ok && !g_copyind_queue_bad;
      const char *extensions[8];
      uint32_t next = 0;
      void *dci_chain = NULL;
      if (g.cond_test && g.cond_feature) {
         cond_features.pNext = dci_chain;
         dci_chain = &cond_features;
         extensions[next++] = VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME;
      }
      if (g.longvec_test && g.longvec_skip == NULL) {
         longvec_features.pNext = dci_chain;
         dci_chain = &longvec_features;
         extensions[next++] = VK_EXT_SHADER_LONG_VECTOR_EXTENSION_NAME;
      }
      if (spv_groups && g.up_ok) {
         g_up_features.pNext = dci_chain;
         dci_chain = &g_up_features;
         extensions[next++] = VK_KHR_SHADER_UNTYPED_POINTERS_EXTENSION_NAME;
      }
      /* Vulkan11Features：变量指针（-untyped 的指针链）与 16 位存储访问（-cmat 的 f16）都在这个结构里；
       * 两者同时要用时只链一个结构 */
      if ((spv_groups && g.vp_ok) || (cmat_group && g_cmat_have_sb16)) {
         memset(&v11, 0, sizeof(v11));
         v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
         if (spv_groups && g.vp_ok) {
            v11.variablePointersStorageBuffer = VK_TRUE;
            /* Vulkan 1.1 起 variablePointersStorageBuffer 是核心特性；扩展名表里有它时一并启用 */
            if (g.vp_name)
               extensions[next++] = VK_KHR_VARIABLE_POINTERS_EXTENSION_NAME;
         }
         if (cmat_group && g_cmat_have_sb16)
            v11.storageBuffer16BitAccess = VK_TRUE;
         v11.pNext = dci_chain;
         dci_chain = &v11;
      }
      if (spv_groups && g.wg_ok) {
         g_wg_features.pNext = dci_chain;
         dci_chain = &g_wg_features;
         extensions[next++] = VK_KHR_WORKGROUP_MEMORY_EXPLICIT_LAYOUT_EXTENSION_NAME;
      }
      if (copyind_group) {
         g_copyind_features.pNext = dci_chain;
         dci_chain = &g_copyind_features;
         extensions[next++] = VK_KHR_COPY_MEMORY_INDIRECT_EXTENSION_NAME;
      }
      if (cmat_group) {
         g_cmat_features.pNext = dci_chain;
         dci_chain = &g_cmat_features;
         extensions[next++] = VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME;
      }
      /* Vulkan13Features：协作矩阵的 LocalSizeId 要 maintenance4；间接拷贝的 COPY_INDIRECT 屏障要
       * synchronization2。两者同时要用时只链一个结构 */
      if (cmat_group || copyind_group) {
         memset(&v13, 0, sizeof(v13));
         v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
         if (cmat_group)
            v13.maintenance4 = VK_TRUE;
         if (copyind_group)
            v13.synchronization2 = VK_TRUE;
         v13.pNext = dci_chain;
         dci_chain = &v13;
      }
      dci.enabledExtensionCount = next;
      dci.ppEnabledExtensionNames = next != 0 ? extensions : NULL;
      /* Vulkan12Features：稀疏绑定的时间线信号量、8 位存储与 shaderInt8 都在这个结构里；
       * 协作矩阵的 f16、8 位存储与算术特性也在这个结构里 */
      const int cmat_v12 = cmat_group && (g_cmat_have_float16 || g_cmat_have_int8 || g_cmat_have_sb8 ||
                                         g_cmat_have_vmm);
      const int need_v12 = (sparse_device && g_sparse_timeline_api) || (spv_groups && (g.sb8_ok || g.int8_ok)) ||
                           cmat_v12 || copyind_group;
      if (need_v12) {
         memset(&v12, 0, sizeof(v12));
         v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
         if (sparse_device && g_sparse_timeline_api)
            v12.timelineSemaphore = VK_TRUE;
         if (spv_groups && g.sb8_ok)
            v12.storageBuffer8BitAccess = VK_TRUE;
         if (spv_groups && g.int8_ok)
            v12.shaderInt8 = VK_TRUE;
         if (cmat_group && g_cmat_have_float16)
            v12.shaderFloat16 = VK_TRUE;
         if (cmat_group && g_cmat_have_vmm)
            v12.vulkanMemoryModel = VK_TRUE;
         if (cmat_group && g_cmat_have_int8)
            v12.shaderInt8 = VK_TRUE;
         if (cmat_group && g_cmat_have_sb8)
            v12.storageBuffer8BitAccess = VK_TRUE;
         if (copyind_group)
            v12.bufferDeviceAddress = VK_TRUE;
         v12.pNext = dci_chain;
         dci_chain = &v12;
      }
      if (sparse_device || spv_groups) {
         memset(&f2, 0, sizeof(f2));
         f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
         if (sparse_device) {
            f2.features.sparseBinding = VK_TRUE;
            f2.features.sparseResidencyBuffer = VK_TRUE;
            f2.features.sparseResidencyImage2D = VK_TRUE;
         }
         if (spv_groups && g.int16_ok)
            f2.features.shaderInt16 = VK_TRUE;
         f2.pNext = dci_chain;
         dci_chain = &f2;
      }
      dci.pNext = dci_chain;
      cdr = vkCreateDevice(g.pd, &dci, NULL, &g.dev);
      /* 恢复遍：整卡 TDR 后适配器复位完成前再建设备会被拒，有界
       * 重试 20 × 500 ms = 10 s（与 kmtsmoke 分页 fence 等待上限同口径）；
       * 仍失败走常规失败路径，退出码表不变 */
      for (int tries = 0; cdr != VK_SUCCESS && g.recovering && tries < 20; tries++) {
         printf(" FAILED (retry %d/20 in 500 ms: %s)\n", tries + 1, vk_result_str(cdr));
         fflush(stdout);
         Sleep(500);
         g_step = "vkCreateDevice";
         cdr = vkCreateDevice(g.pd, &dci, NULL, &g.dev);
      }
      if (cdr != VK_SUCCESS)
         fail_vk("vkCreateDevice", cdr);
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                            \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing device entry point " #name);
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   /* -copyind：扩展与特性都齐全时才建了带扩展开关的设备；入口按设备加载，缺条目时按项记 SKIP。
    * 设备是 1.3，vkGetBufferDeviceAddress 与 vkCmdPipelineBarrier2 是核心条目，仍兼容 KHR 别名。 */
   if (g.copyind_test && g_copyind_ok && !g_copyind_queue_bad) {
      vkCmdCopyMemoryIndirectKHR =
         (PFN_vkCmdCopyMemoryIndirectKHR)vkGetDeviceProcAddr(g.dev, "vkCmdCopyMemoryIndirectKHR");
      vkGetBufferDeviceAddress =
         (PFN_vkGetBufferDeviceAddress)vkGetDeviceProcAddr(g.dev, "vkGetBufferDeviceAddress");
      if (vkGetBufferDeviceAddress == NULL)
         vkGetBufferDeviceAddress =
            (PFN_vkGetBufferDeviceAddress)vkGetDeviceProcAddr(g.dev, "vkGetBufferDeviceAddressKHR");
      vkCmdPipelineBarrier2 = (PFN_vkCmdPipelineBarrier2)vkGetDeviceProcAddr(g.dev, "vkCmdPipelineBarrier2");
      if (vkCmdPipelineBarrier2 == NULL)
         vkCmdPipelineBarrier2 =
            (PFN_vkCmdPipelineBarrier2)vkGetDeviceProcAddr(g.dev, "vkCmdPipelineBarrier2KHR");
   }
   if (g.cond_test && g.cond_feature) {
#define LOAD_COND(name)                                                                                            \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                           \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing conditional-rendering entry point " #name);
      LOAD_COND(vkCmdBeginConditionalRenderingEXT)
      LOAD_COND(vkCmdEndConditionalRenderingEXT)
      LOAD_COND(vkCmdDispatchIndirect)
      LOAD_COND(vkCmdExecuteCommands)
      /* cond.11～26 的绘制与清附件项：Vulkan 1.0 的核心条目，一台报得出图形能力的设备都有 */
      LOAD_COND(vkCmdDraw)
      LOAD_COND(vkCmdDrawIndexed)
      LOAD_COND(vkCmdDrawIndirect)
      LOAD_COND(vkCmdClearAttachments)
      LOAD_COND(vkCmdBeginRenderPass)
      LOAD_COND(vkCmdEndRenderPass)
      LOAD_COND(vkCmdBindVertexBuffers)
      LOAD_COND(vkCmdBindIndexBuffer)
      LOAD_COND(vkCreateImageView)
      LOAD_COND(vkDestroyImageView)
      LOAD_COND(vkCreateRenderPass)
      LOAD_COND(vkDestroyRenderPass)
      LOAD_COND(vkCreateFramebuffer)
      LOAD_COND(vkDestroyFramebuffer)
      LOAD_COND(vkCreateGraphicsPipelines)
      LOAD_COND(vkBindImageMemory)
#undef LOAD_COND
   }
   vkGetDeviceQueue(g.dev, qfam, 0, &g.queue);
   if (g.queue == VK_NULL_HANDLE)
      fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL");
   if (g.sparse_test && g_sparse_feat_ok) {
      /* 该族只有一个队列时与计算队列共用（同族、同族内的 0 号队列） */
      const uint32_t sparse_queue_index = g_sparse_fam == qfam && g_sparse_fam_queues >= 2 ? 1u : 0u;
      vkGetDeviceQueue(g.dev, g_sparse_fam, sparse_queue_index, &g_sparse.queue);
      if (g_sparse.queue == VK_NULL_HANDLE)
         fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL for the sparse binding queue");
   }
   step_ok();

   /* ---- buffer 与内存 ---- */
   step_begin("create buffers + memory");
   const VkDeviceSize bytes = (VkDeviceSize)g.n * sizeof(uint32_t);
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   uint32_t mtype[2] = {UINT32_MAX, UINT32_MAX};
   for (int b = 0; b < 2; b++) {
      VkBufferCreateInfo bci;
      memset(&bci, 0, sizeof(bci));
      bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      bci.size = bytes;
      bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                  VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &g.buf[b]));
      VkMemoryRequirements req;
      vkGetBufferMemoryRequirements(g.dev, g.buf[b], &req);
      /* 缺省先找 HOST_VISIBLE|HOST_COHERENT（PanVK：不带 CACHED 的那个 = 写合并映射，不用 CPU 缓存维护），没有再退到
       * 只有 HOST_VISIBLE；-c 先找 HOST_VISIBLE|HOST_CACHED（PanVK 在 WB_MMAP 时给的非 coherent 类型：flush/invalidate
       * 走用户态的 DC CVAC/CIVAC），没有就退回缺省顺序 */
      const VkMemoryPropertyFlags want[3] = {
         g.cached ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT
                  : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
      };
      for (int w = 0; w < 3 && mtype[b] == UINT32_MAX; w++)
         for (uint32_t t = 0; t < mp.memoryTypeCount && mtype[b] == UINT32_MAX; t++)
            if ((req.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & want[w]) == want[w])
               mtype[b] = t;
      if (mtype[b] == UINT32_MAX)
         fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the buffers");
      VkMemoryAllocateInfo mai;
      memset(&mai, 0, sizeof(mai));
      mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = mtype[b];
      VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &g.mem[b]));
      VK_TRY(vkBindBufferMemory(g.dev, g.buf[b], g.mem[b], 0));
      void *p = NULL;
      VK_TRY(vkMapMemory(g.dev, g.mem[b], 0, VK_WHOLE_SIZE, 0, &p));
      g.map[b] = (uint32_t *)p;
   }
   const VkMemoryPropertyFlags mflags = mp.memoryTypes[mtype[1]].propertyFlags;
   g.coherent = (mp.memoryTypes[mtype[0]].propertyFlags & mflags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   step_ok();
   printf("  memory type %u/%u%s, flags 0x%x (%s%s%s%s), %llu bytes each\n", mtype[0], mtype[1],
          g.cached ? " (-c: HOST_CACHED preferred)" : "", mflags,
          (mflags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? "DEVICE_LOCAL " : "",
          (mflags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? "HOST_VISIBLE " : "",
          (mflags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? "HOST_COHERENT " : "(flush/invalidate) ",
          (mflags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? "HOST_CACHED" : "", (unsigned long long)bytes);

   step_begin("fill input on host");
   for (uint32_t i = 0; i < g.n; i++) {
      g.map[0][i] = in_value(i);
      g.map[1][i] = SENTINEL;
   }
   flush_range(0);
   flush_range(1);
   step_ok();

   /* ---- 着色器与管线 ---- */
   step_begin("vkCreateShaderModule");
   {
      VkShaderModuleCreateInfo smci;
      memset(&smci, 0, sizeof(smci));
      smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      smci.codeSize = sizeof(vkcompute_spv);
      smci.pCode = vkcompute_spv;
      VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &g.shader));
   }
   step_ok();

   step_begin("vkCreateDescriptorSetLayout");
   {
      VkDescriptorSetLayoutBinding b[2];
      memset(b, 0, sizeof(b));
      for (uint32_t i = 0; i < 2; i++) {
         b[i].binding = i;
         b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
         b[i].descriptorCount = 1;
         b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
      }
      VkDescriptorSetLayoutCreateInfo dlci;
      memset(&dlci, 0, sizeof(dlci));
      dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
      dlci.bindingCount = 2;
      dlci.pBindings = b;
      VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &g.dsl));
   }
   step_ok();

   step_begin("vkCreatePipelineLayout");
   {
      VkPipelineLayoutCreateInfo plci;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &g.dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout));
   }
   step_ok();

   step_begin("vkCreateComputePipelines");
   {
      VkComputePipelineCreateInfo cpci;
      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
      cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
      cpci.stage.module = g.shader;
      cpci.stage.pName = "main";
      cpci.layout = g.layout;
      cpci.basePipelineIndex = -1;
      VK_TRY(vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &cpci, NULL, &g.pipe));
   }
   step_ok();

   step_begin("descriptor pool + set");
   {
      VkDescriptorPoolSize ps;
      ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      ps.descriptorCount = 2;
      VkDescriptorPoolCreateInfo dpci;
      memset(&dpci, 0, sizeof(dpci));
      dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      dpci.maxSets = 1;
      dpci.poolSizeCount = 1;
      dpci.pPoolSizes = &ps;
      VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool));
      VkDescriptorSetAllocateInfo dsai;
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = g.dpool;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &g.dsl;
      VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.set));
      VkDescriptorBufferInfo bi[2];
      VkWriteDescriptorSet wr[2];
      memset(wr, 0, sizeof(wr));
      for (uint32_t i = 0; i < 2; i++) {
         bi[i].buffer = g.buf[i];
         bi[i].offset = 0;
         bi[i].range = VK_WHOLE_SIZE;
         wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
         wr[i].dstSet = g.set;
         wr[i].dstBinding = i;
         wr[i].descriptorCount = 1;
         wr[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
         wr[i].pBufferInfo = &bi[i];
      }
      vkUpdateDescriptorSets(g.dev, 2, wr, 0, NULL);
   }
   step_ok();

   step_begin("command pool + buffers + fence");
   {
      VkCommandPoolCreateInfo cpci;
      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      /* -long 的第二次运行要重置并重录同一个命令缓冲 */
      cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      cpci.queueFamilyIndex = qfam;
      VK_TRY(vkCreateCommandPool(g.dev, &cpci, NULL, &g.cpool));
      VkCommandBufferAllocateInfo cbai;
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 4;
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, g.cmd));
      VkFenceCreateInfo fci;
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g.fence));
   }
   step_ok();

   VkCommandBufferBeginInfo cbbi;
   memset(&cbbi, 0, sizeof(cbbi));
   cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   cbbi.flags = 0; /* 不是 ONE_TIME_SUBMIT：测试 3 要再提交一次 */

   /* ---- 测试 1：dispatch ---- */
   printf("-- test 1 dispatch: out[i] = in[i] * 3 + i, %u workgroups of %u\n", g.n / LOCAL_SIZE, LOCAL_SIZE);
   step_begin("record dispatch");
   VK_TRY(vkBeginCommandBuffer(g.cmd[0], &cbbi));
   vkCmdBindPipeline(g.cmd[0], VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe);
   vkCmdBindDescriptorSets(g.cmd[0], VK_PIPELINE_BIND_POINT_COMPUTE, g.layout, 0, 1, &g.set, 0, NULL);
   vkCmdDispatch(g.cmd[0], g.n / LOCAL_SIZE, 1, 1);
   memory_barrier(g.cmd[0], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(g.cmd[0]));
   step_ok();
   double ms = submit_and_wait(g.cmd[0], "dispatch");
   g_step = "verify dispatch";
   invalidate_range(1);
   if (g.inject) {
      g.map[1][g.n / 2] ^= 1u; /* -x：故意改坏一个读回值，验证判定与退出码 1 */
      printf("  -x: flipped bit 0 of out[%u] on the host before verifying\n", g.n / 2);
   }
   uint32_t bad = verify("dispatch", expect_dispatch);
   report("dispatch", bad, ms);

   /* ---- 测试 2：fill + copy ---- */
   const uint32_t c_src = g.n / 4, c_dst = g.n / 8, c_cnt = g.n / 2;
   printf("-- test 2 fill+copy: fill out with 0x%08x, copy in[%u..%u) -> out[%u..%u)\n", FILL_VALUE, c_src,
          c_src + c_cnt, c_dst, c_dst + c_cnt);
   step_begin("record fill+copy");
   VK_TRY(vkBeginCommandBuffer(g.cmd[1], &cbbi));
   vkCmdFillBuffer(g.cmd[1], g.buf[1], 0, VK_WHOLE_SIZE, FILL_VALUE);
   memory_barrier(g.cmd[1], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT);
   {
      VkBufferCopy region;
      region.srcOffset = (VkDeviceSize)c_src * 4u;
      region.dstOffset = (VkDeviceSize)c_dst * 4u;
      region.size = (VkDeviceSize)c_cnt * 4u;
      vkCmdCopyBuffer(g.cmd[1], g.buf[0], g.buf[1], 1, &region);
   }
   memory_barrier(g.cmd[1], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   VK_TRY(vkEndCommandBuffer(g.cmd[1]));
   step_ok();
   ms = submit_and_wait(g.cmd[1], "fill+copy");
   g_step = "verify fill+copy";
   invalidate_range(1);
   bad = verify("fill+copy", expect_fill_copy);
   report("fill+copy", bad, ms);

   /* ---- 测试 3：再提交一次 dispatch ---- */
   printf("-- test 3 resubmit: reset out to the sentinel on the host, submit the dispatch command buffer again\n");
   step_begin("reset output on host");
   for (uint32_t i = 0; i < g.n; i++)
      g.map[1][i] = SENTINEL;
   flush_range(1);
   step_ok();
   ms = submit_and_wait(g.cmd[0], "resubmit");
   g_step = "verify resubmit";
   invalidate_range(1);
   bad = verify("resubmit", expect_dispatch);
   report("resubmit", bad, ms);

   /* ---- 可选的两项长计算测试 ---- */
   if (g.split_test)
      test_split();
   if (g.long_test)
      test_long();
   if (g.cond_test)
      test_cond();
   if (g.longvec_test)
      test_longvec();
   if (g.wgexp_test)
      test_wgexp();
   if (g.untyped_test)
      test_untyped();
   if (g.cmat_test)
      test_cmat();
   if (g.copyind_test)
      test_copyind();
   if (g.sparse_test)
      test_sparse();

   /* ---- 清理 ---- */
   step_begin("destroy all objects");
   cleanup();
   step_ok();
   /* -r 的判定只看恢复遍：第二遍三项全过 → RECOVERED + exit 0（退出码表不变）。
    * RESULT 行的 pass/fail 仍是两遍的累计 */
   if (g.recovering && g.session_fail == 0) {
      printf("RECOVERED: DEVICE_LOST recovered by re-creating the device; "
             "the second run passed all three tests\n");
      fflush(stdout);
   }
   return finish((g.recovering ? g.session_fail : g.fail) == 0 ? EXIT_PASS : EXIT_MISMATCH);
}
