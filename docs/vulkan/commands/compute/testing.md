# 计算的测试

本文件写计算模块的主机单测、开发板测试与验证记录。

## 主机单测

`panvk_va_budget`（`tests/panvk_va_budget_test.c`）检查计算派发的 WLS、TLS 分配与分配失败的诊断行。它属于 meson 测试套件 `panfrost`，只在 x64 原生构建里注册（`src/panfrost/vulkan/tests/meson.build`）。

| 检查组 | 覆盖什么 | 输入 |
|---|---|---|
| 开发板上的大小 | 用 libpanfrost 的尺寸公式计算 WLS 与 TLS 的大小，与内核驱动日志里的分配大小逐个相等：`0x980000`、`0x260000`、`0x130000`、`0x26000`、`0x9800000` | 开发板 `shader_present` `0x50005`、每核 2048 线程、每核 4 个任务 |
| 复用环 | 第一圈每槽都分配；同样大或更小的请求复用；更大的请求换块 | 5 个槽 |
| 复用环的间隔 | 按 v10 计分板规则模拟 20000 个作业（约三分之一不含 WLS），每个含 WLS 的作业开始时，它的槽的上一个用户都已结束 | 伪随机序列 |
| VA 重放 | 在 [1 GiB, 4 GiB) 的 VA 堆上，按板上出错前约 400 次分配的大小分布重放一张计算图（9 个命令缓冲）。上游做法必须耗尽 VA 堆；改后必须装下，且留出至少 1 GiB | 模型缓冲 1011.16 MiB、计算缓冲 10.07 MiB |
| VA 重放（切段） | 切段之后一段占多少地址。负向性由两条断言承担，两条都随根块大小变：①根块不小于一段的实际用量（1200 字节，固定 1 KiB 时这一段要接块、每段占 64 KiB）；②1058 段（开发板实测）的根块合计不小于 1058 × 1200 字节（固定 1 KiB 时合计只有 1058 KiB，挤在 17 个 64 KiB 块里）。诊断行按开发板取到的量拼一遍与原文逐字核对、66 MiB 与开发板余量的比较，都只报出来，不当作断言。重放只报用量与省下的量，两遍都装得下，不复现失败 | 板上：段数 1058（klog 里 64 KiB 的映射 1242 对 184）、`GPU VA used 0xf83d90c0 of 0xfe000000`、`largest free block 0x200000`、模型 1011.16 MiB。推断值：每段在根块里写下 1200 字节、KV 缓存 896 MiB（`n_ctx 32768 × 28 层 × 2 套 × 2 头 × 128 × 2 字节`）、计算缓冲 1024 MiB、WLS 环按 9 个命令缓冲 |
| 诊断行 | 诊断行的原文与字段 | 设想值与 VA 重放失败时的实际值 |

运行步骤：

1. 在含本测试的源码树上编出 x64 版并运行 `panfrost` 套件：

   ```
   pwsh -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost
   ```

   结果：`Ok: 95`、`Fail: 0`，其中一行是 `panfrost - mesa:panvk_va_budget OK`。

2. 直接运行测试程序，查看重放结果：

   ```
   mesa\build\x64\src\panfrost\vulkan\tests\panvk_va_budget_test.exe
   ```

   结果：

   ```
   replay before (WLS per dispatch, TLS per command buffer) : VA heap exhausted, VA peak 0xbca8d000 of 0xc0000000
   replay WLS ring only                                     : fits, VA peak 0xb3a67000 of 0xc0000000
   replay shared TLS only                                   : fits, VA peak 0xa9b6d000 of 0xc0000000
   replay after (WLS ring + TLS shared per command pool)    : fits, VA peak 0x67a67000 of 0xc0000000
   panvk_va_budget: all checks passed
   ```

   同一程序还打印切段那一次的两种策略（`test_replay_split`）：

   ```
   split segments: 1058 segments, before 0x4330000 bytes, after 0x430000 bytes (one root 4096 bytes)
   replay split before (64 KiB block per segment): fits, VA peak 0xdf9d9000 of 0xfe000000
   replay split after  (root sized by the segment): fits, VA peak 0xdbad9000 of 0xfe000000
   replay split saving: 63.0 MiB
   ```

   段的条数是开发板实测（klog 里 64 KiB 的映射 1242 对 184，差 1058 条）；固定 1 KiB 时一段一整块 64 KiB，合计 66 MiB，占掉开发板出错时余量（92.15 MiB）的七成以上；按用量定之后同样的段数只占 4.19 MiB。重放本身不复现失败：它只覆盖模型、KV 缓存、计算缓冲、共用的 TLS、WLS 环与切段，两遍都装得下（开发板失败的直接原因是碎片——余量 92.15 MiB、最大空洞只有 0x200000，而那一块 WLS 要 0x980000）。负向性由"根块不小于一段的用量"与"固定 1 KiB 的段用量占掉余量七成以上"两条断言承担。

只改 WLS 时峰值约 2.8 GiB，只改 TLS 时约 2.65 GiB，仍会超出 3 GiB。上面重放输出的 `replay WLS ring only` 与 `replay shared TLS only` 两行是两个峰值的出处，理由见 [design.md](design.md) 的"为什么两处都要改"一节。

长派发的拆分有两个单测，同样属于 meson 测试套件 `panfrost`，只在 x64 原生构建里注册：

| 单测 | 覆盖什么 | 输入 |
|---|---|---|
| `panvk_dispatch_split`（`tests/panvk_dispatch_split_test.c`） | 六个开关的解析与说明行、一轮并发、三种速率来源（`exact`、`shader`、`default`）、速率更新的衰减序列、时钟换算、计划（拆与不拆、先切段、片数上限、强制拆分、间接派发、估计饱和）、第一次运行（没有实测值时至多 16 片、按轮数取片、32768 次调用的下限，以及 -long 的 8 轮拆成 8 片）、用共享内存又没有实测值的派发（`test_plan_wls_first_run`：批次 512 矩阵乘的 6144 次调用、缺省估 6.1 ms 也按整轮拆成 3 片；调用数不到 32768 也拆；不用共享内存的同一网格仍单独成段；不进累计；本段已有累计时第一片之前切段；`exact` 档不受影响；整个派发不到一轮时仍是 `unmeasured`；估时超过目标的不用共享内存的派发仍按 `first` 拆）、切段根块的大小、片与长方体的覆盖 | 开发板实测：4 个计算核、每核 2048 线程、每核 65536 个寄存器；生成阶段的矩阵向量乘 `8960×1×1`、16 线程每次 2.40 ms；批次 512 的 down 约 2.4 s。分块尺寸是推断值，用例名里写明 |
| `panvk_submit_batch`（`tests/panvk_submit_batch_test.c`） | 每条流的"此后分包"标记与每包 8 条的上限怎样给出这一包的条数；没有段时与不按目标段长分包时逐包相同；相邻命令缓冲结束时的累计之和超过目标段长时在它们之间分包（4 个各约 461 ms 的命令缓冲分成 4 包，不再合成约 1.84 s 的一包），图形命令缓冲与累计之和不超过目标的命令缓冲照旧同包，记满的累计与带段的命令缓冲之前分包 | 一个主命令缓冲的三个子队列各一条流、带事件时每条再一条 utrace 克隆流、请求资源的一条流；有段的命令缓冲每段一至三条流。累计由驱动的拆分计划计算，派发耗时取开发板实测：`vision_transformer` 注意力投影 7680 次调用每次 92.218 ms，生成阶段矩阵向量乘每次 2.40 ms，LayerNorm 1.3 ms |

两个程序都以 `panvk_dispatch_split: all checks passed`、`panvk_submit_batch: all checks passed` 这样的末行结束，中途失败时逐项打印 `FAIL <文件>:<行>`。电脑上没有 Mali，切段与时间戳的实测要上开发板才执行，单测只核对纯函数与分包位置。

间接内存拷贝由 `panvk_copy_mem_indirect`（`tests/panvk_copy_mem_indirect_test.c`）核对，同样属于 meson 测试套件 `panfrost`，末行 `panvk_copy_mem_indirect: all checks passed`：

| 检查组 | 覆盖什么 | 输入与期望 |
|---|---|---|
| 组数 | 主机上的命令流求值器逐条执行算组数的指令，读 `JOB_SIZE_X`、`Y`、`Z` | 七种 64 位大小 0、4、16、1024、`0xFFFFFFFC`、`0x1_0000_0000`、`0x1_0000_0004`，期望 0、4、16、16、16、16、16；Y、Z 恒为 1。后两个的高 32 位不为 0，只取低 32 位会错成 0 与 4 |
| 块覆盖 | 按内核的循环模拟全部线程（64 线程一组、16 字节一块、不足 16 字节按 4 字节），核对每个字节都被写到、写入总次数与脚本相符 | 大小 4、8、12、16、20、60、1020、4096、65540、1048588 字节，组数取 1、按大小算出的组数、上限 16。大小不是 16 的整数倍时尾部的字节会被写两次（块夹到 `size − 块` 处），脚本按同一取法算 |
| 阶段映射 | `COPY_INDIRECT` 只出现在计算子队列的阶段掩码里 | 三条子队列的阶段掩码 |
| 动态组数 | 推常量按驱动打包时的样子放好（组数三个字是 `panlib_dynamic_csf()` 的 0，参数区是命令地址），命令流先算组数、再补写推常量、再发作业。发作业的那一刻推常量里的组数等于 `JOB_SIZE_X`、`Y`、`Z`，参数区与 printf 地址不变；按读回的组数模拟内核线程 0 的循环，次数与脚本相符；组数为 0 时模拟循环到上限 65536 次仍不结束 | 探针 `vkcompute -copyind` 的十二个大小：`copyind_sizes` 的 4～1048588 十个、`copyind_zero` 的 0、`copyind_bw` 的 16777216。期望组数 4、8、12、16…16、0、16，线程 0 的循环次数 1（前八个）、5、65、0、1024。开发板实测：不补写时 `copyind_sizes` 那一次提交的计算作业不结束，CSG 挂起请求 907061 us 未应答（上限 900000 us）后复位 |

期望值由脚本按同一算式算出，不手写。

缓冲到图像的图形拷贝由 `panvk_clip_cull`（`tests/panvk_clip_cull_test.c`）的用例 7 `test_fs_internal_shader_untouched` 核对，同样在 meson 测试套件 `panfrost`：

| 检查 | 输入 | 判据 |
|---|---|---|
| 辅助线程读的缓冲偏移 | 开发板实测设备丢失的两组区域：64×64 图像上原点 (29,32) 的 4×4 区域；100×128、32 层、三级逐层上传时最后一个 25×32 区域 | 按 meta 层的算式复算得 `0xFFFFFFFC` 与"缓冲末尾"（2150400 字节，整页） |
| 驱动内部的片元着色器不加裁剪与剔除距离的判断 | 与 meta 层缓冲到图像片元着色器同形状的 NIR，`info.internal` 为真，两个能力都打开 | 按驱动的次序降低后没有导数、没有丢弃，`needs_coarse_quad_helper_invocations` 为假，读缓冲的指令仍在 |
| 应用的片元着色器加判断但不要辅助线程 | 同一份 NIR，`info.internal` 为假 | 有丢弃，没有导数，`needs_coarse_quad_helper_invocations` 为假 |

电脑上没有 Mali，辅助线程是否在未映射地址上报页错误要上开发板确认。

## 开发板测试

| 测试 | 命令 | 判据 |
|---|---|---|
| 计算三项 | `vkcompute`（驱动包 `vulkan\` 目录） | `RESULT pass=3`。三项是计算调度（`out[i] = in[i] * 3 + i`）、填充加区间拷贝、同一命令缓冲不重录再提交一次，逐项读回校验（`mesa/tests/vkcompute/vkcompute.c`） |
| 派发拆片 | `vkcompute -split`；再设 `RK_VK_SPLIT_FORCE_PIECES=4` 运行一次 | `RESULT pass=4`。这一项用 `vkCmdDispatchBase`，基工作组 `(5,3,1)`、组数 `37×11×3`、每组 `8×4×2` 个线程。主机逐个调用核对工作组号含基工作组、组数是应用的组数、全局调用号与工作组号一致，另核对每个工作组恰好执行 64 个调用。强制拆片之后每片的基工作组由驱动给出，四条判据不变；不符时打印前 8 处与工作组号、组数、全局号的实际值 |
| 长派发 | `vkcompute -long`；目标 GPU 时间缺省在设备名含 `Mali` 时 4000 ms、否则 300 ms，用 `-long-ms` 改 | `RESULT pass=4`。迭代次数按 32 线程的校准变体折算（`cal_iters × long_ms / cal_ms`），再除以 0.40。0.40 是乘 1.25 的倍率在开发板上实测的 `gpu_ms / 目标`：目标 4000 ms 时两次只有 1625、1606 ms，9000 ms 时 3629、3514 ms，也就是 1.25 的余量被校准的偏差抵掉、只剩目标的 0.390～0.406，取均值 0.40。除以 0.40 之后迭代数是原来的 2.0 倍，落点是目标的 81%——目标 4000 ms 落到 3251 ms，对 0.75 倍的判据留 8.4%（四次运行的比值散布约 ±2%，余量是散布的四倍）；`-long-ms 9000` 落到 7258 ms。要正好落在目标上（余量 33%）应除的是"按校准折算、不加任何余量"时的落点 0.325（= 0.40 / 1.25），本模块按开发板实测的 0.40 为准。每次运行输出 `TEST long attempt=<k> run=<1\|2> iters=<n> wgs=<n> wg_ms=<t> gpu_ms=<t> PASS\|FAIL`（`wg_ms` 与 `gpu_ms` 是同一个数，写成两个名字是为了说明它读的是整次派发的跨度），主机用线性同余的闭式逐项核对结果，最后一轮的 `wg_ms` 不短于目标的 0.75 倍才算通过；落点偏短时按实测倍率加迭代再跑，最多 3 轮、判据只取最后一轮（校准被别的进程拉长时迭代次数会算少，一轮就补回来）。第二次运行的命令缓冲先重置再重录，驱动在重置时学到速率。`-long-iters <n>` 直接给迭代次数、跳过校准与 0.40 折算，长度也不由它判：调用方先在无争用的单独一轮里量到"n 次迭代 = 一个工作组 X ms"，再拿同一个 n 造并发现场（抢占切片 `KMD-SCH-PRMT:preempt-load` 用）——`-long-wgs 1` 时派发里只剩一个工作组，量到的跨度就是它自己的，`-long-wgs 4` 却不一定是（别的进程同时压 GPU 时跨度只会被拉长） |
| 条件渲染 | `vkcompute -cond` | `RESULT pass=13 fail=0 skip=0 exit=0`。十项逐项核对谓词的取值（0、非零、`0x100`）、反转、间接派发只读指定的 32 位、`vkCmdDispatchBase`、区间里不受影响的填充、GPU 写谓词经屏障、次级命令缓冲的继承。设备不报 `inheritedConditionalRendering` 时为 `pass=12 fail=0 skip=1`；不报扩展或特性时整组一项 `SKIP`，此时 `pass=3`。各项与判据见[条件渲染的测试](../../commands/conditional/testing.md)的"探针 `vkcompute -cond`" |
| 稀疏绑定 | `vkcompute -sparse` | `RESULT pass=5`：缺省三项加稀疏两项。稀疏缓冲 4 块各按内存需求的 alignment 取块大小，稀疏图像为 512×512 `R8G8B8A8_UNORM`；绑定经 `vkQueueBindSparse` 发到含 `VK_QUEUE_SPARSE_BINDING_BIT` 的队列族中的队列（同族且有多条时用该族的第二条，同族只有一条时与计算队列共用，不同族时用该族的第一条），逐项读回校验。缺 `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D` 或稀疏绑定队列族时打印 `TEST sparse SKIP reason=<缺的项>`，计为跳过、退出码不变；取该族的队列失败时按 `EXIT_VK_ERROR` 退出，不打印 SKIP |
| 长向量 | `vkcompute -longvec` | `RESULT pass=6 fail=0 skip=0 exit=0`：缺省三项加长向量三项，每项打印 `TEST <名字> PASS\|FAIL\|SKIP`。`longvec5_u32`：64 个调用，每个调用一个五分量 `uint` 向量，`in[t][k] = 0x10 × (k + 1) + t`，`out = (in << 3) ^ 0x55`；缓冲里向量的步长是 32 字节，每个向量后 12 字节的哨兵值 `0xDEADBEEF` 也要保持不变（存储多写分量时查出）。`longvec8_f32`：64 个调用，每个调用一个八分量 `float` 向量，`in[t][k] = k × 0.5 − 1 + t`，`out = in × 2 + 1`。`longvec1024_f32`：1 个调用，一个 1024 分量 `float` 向量，`in[k] = k`，`out[k] = in[k] + 1.0`，1024 项全部比较。期望由主机按公式计算，按位比较（输入取值使结果在 `float` 中精确表示）；`FAIL` 行写不符的个数与第一处的调用号、分量号、期望与实际。扩展依赖 Vulkan 1.2，选中本组时实例按 1.2 建；设备启用 `VK_EXT_shader_long_vector` 与 `longVector`。设备不报告扩展时三项各打印 `SKIP <名字> reason=no VK_EXT_shader_long_vector`，`longVector` 为假时原因后加 `(longVector=VK_FALSE)`，实例或设备低于 1.2 时原因写两者的版本，此时 `pass=3 skip=3`；分量数大于 `maxVectorComponents` 的一项打印 `reason=maxVectorComponents=<值>`。建设备前打印一行 `longvec: VK_EXT_shader_long_vector=<0\|1> longVector=<0\|1> maxVectorComponents=<值>`。三份着色器是手写的 SPIR-V 汇编（`mesa/tests/vkcompute/longvec*.spvasm`，文件头写了汇编与校验命令） |
| 间接内存拷贝 | `vkcompute -copyind`；设备需报出 `VK_KHR_copy_memory_indirect`、`indirectMemoryCopy`、`bufferDeviceAddress` 与 `synchronization2` | `RESULT pass=7 fail=0 skip=0 exit=0`：缺省三项加四项拷贝检查，`TEST copyind_bw size=16777216 gpu_ms=<t> gbps=<x>` 只作读数、不计通过或失败。`copyind_sizes`：十个大小 `4、8、12、16、20、60、1020、4096、65540、1048588` 字节各一条命令，源与目的偏移按 16 取模轮流为 `0、4、8、12`；`copyind_multi`：一次调用 3 条命令，步长 `24` 与 `28` 各一遍，命令区起点只 4 字节对齐（模 8 余 4）；先单独发一条命令结构位于 4 字节对齐地址的拷贝，驱动只执行 8 字节对齐的命令结构时本项记 `SKIP` 并写原因（电脑上的 NVIDIA 驱动如此，规范只要求 4 字节对齐），PanVK 的内核按 32 位字读命令，判据要求 `skip=0`；`copyind_gpu`：计算着色器写命令，经计算着色器写 → `COPY_INDIRECT` 的 `INDIRECT_COMMAND_READ` 屏障后拷贝，再经 `COPY_INDIRECT` 的写 → 主机读的屏障核对；`copyind_zero`：大小 0，哨兵不变、没有设备丢失，放在最后。数据按 `src[i] = i × 2654435761 ⊕ 0xC0FFEE01` 在主机生成，目的区前后各 64 字节哨兵 `0xA5`，逐字与两侧逐字节核对。建设备前打印 `supportedQueues`，不含计算位时打印 `TEST copyind FAIL supportedQueues=0x<值> ...` 计为失败；扩展、特性或入口缺失时各项打印 `TEST <名字> SKIP reason=<缺的项>`，计为跳过。探针在服务会话里离屏运行，不上屏 |
| 缓冲到 AFBC 图像的拷贝 | `deqp-vk` 运行 `dEQP-VK.api.copy_and_blit.core.buffer_to_image.*`、`dEQP-VK.image.concurrent_copy.*` 中最优平铺加 `device` 的用例、`dEQP-VK.glsl.texture_functions.query.texturequerylevels.*`、`dEQP-VK.ycbcr.copy.*_buffer_optimal` | 全部通过，没有 `DeviceLost`；运行前后内核驱动日志 `sched counts (persist)` 的 `pagefault` 计数不变。仍有设备丢失时按 [troubleshooting.md](troubleshooting.md) 的"缓冲到图像的拷贝之后设备丢失"取诊断行 |
| llama.cpp 读提示词 | `llama-bench.exe -m qwen2.5-1.5b-instruct-q4_0.gguf -ngl 99 -p 64 -n 0 -ub 16 -r 1` | 见下文 |

`-split`、`-long`、`-cond`、`-longvec` 与 `-sparse` 五项不开窗口，屏幕上没有输出。电脑上运行时用的是电脑 GPU 的驱动，不经过 panvk。

llama.cpp 读提示词的判据：

- 退出码为 0，标准输出有 `pp64` 一行。
- 标准错误里没有 `panvk: out of device memory:` 行。
- 标准错误里有 `panvk: GPU VA peak <峰值> of <上限>` 行时，峰值小于上限。设备销毁时 VA 峰值超过堆上限的一半才写这一行，没有这一行说明峰值不到一半。

在 TDR 窗口内重建设备之后再运行 `vkcompute` 三项也全过，见 [设备丢失](../device-lost/README.md)的"丢失之后"一节。

### 资源申请的诊断行（`RK_VK_QUEUE_DIAG`）

每条子队列在第一次用到一类执行资源之前，提交里先运行一条预先录好的 `REQ_RESOURCE` 流（`csf/panvk_vX_gpu_queue.c` 的 `panvk_queue_submit_init_storage` 决定申请哪些，`panvk_queue_submit_init_req_resource` 放进提交）。设环境变量 `RK_VK_QUEUE_DIAG=1` 后，每次有子队列要申请资源的提交写一行；缺省不写。

- 设了之后进程先写一行 `panvk: RK_VK_QUEUE_DIAG=1: each submit that requests resources for a subqueue logs the mask and the REQ_RESOURCE stream it runs (first 256 lines)`。取值不是 `0` 或 `1` 时写一行 `ignored`，不生效。
- 申请行：`panvk: queue diag #<序号>: queue <队列指针> subqueue <子队列> requests resources 0x<申请的掩码> (stream uses 0x<命令流用到的>, held before 0x<提交前已申请的>, base 0x<这条子队列总要申请的>, optional 0x<按需追加的>): REQ_RESOURCE stream <流的编号> at 0x<流的 GPU 地址>`。
- 子队列编号：0 顶点/分块，1 片元，2 计算。掩码的位：1 计算，2 片元，4 分块，8 IDVS，与内核日志 `job timeout diag … CS n: req_resource` 的位相同。流的编号 0 只申请 `base`，1 再加 `optional`。
- 每个进程最多写 256 行，到上限时写一行 `panvk: queue diag: 256 lines written, no more REQ_RESOURCE lines from this process`。
- 行经 mesa 日志写到标准错误。一致性测试的每批标准错误在 `tools/cts/run-deqp-vk.ps1` 结果目录的 `.err` 文件里。
- 与内核日志对照：申请行的流地址就是内核 `sched: fence … -> group … CS n: … stream <地址>+8` 推入行里的地址；内核作业超时的命令流行里 `req_resource` 应等于这条子队列最后一次申请的掩码。两者不等说明固件记的申请与用户态认为已申请的不一致。

判据：带 `RK_VK_QUEUE_DIAG=1` 运行几何着色器用例时，顶点/分块子队列第一次发计算的提交有一行 `subqueue 0 requests resources 0xd … REQ_RESOURCE stream 1`；不设时标准错误没有 `queue diag` 行。判据写成切片 `queue-diag`：带开关运行一次 `vkgeom -gs`，不带开关运行一次 `vkcompute` 的缺省三项，都只在 ARM64 上运行。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-CMD-COMP[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c`、`mesa:src/panfrost/vulkan/panvk_dispatch_split.h`、`mesa:src/panfrost/vulkan/panvk_submit_batch.h`、`mesa:src/panfrost/vulkan/panvk_cmd_pool.c`、`mesa:src/panfrost/vulkan/panvk_cmd_pool.h`、`mesa:src/panfrost/vulkan/panvk_va_budget.h`、`mesa:src/panfrost/vulkan/csf/panvk_copy_mem_indirect.h`、`mesa:src/panfrost/vulkan/csf/panvk_precomp_num_wg.h`、`mesa:src/panfrost/libpan/libpan_copy.cl` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `copy-indirect` | 切片 | `VK-CMD-COMP:copy-indirect` | — |
| `longvec` | 切片 | `VK-CMD-COMP:longvec` | — |
| `queue-diag` | 切片 | `VK-CMD-COMP:queue-diag` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本模块的源文件：派发的录制与拆片、队列与提交（资源申请的诊断行也在这里）、本项目新增的几个头文件与间接拷贝内核。表里的 `csf/panvk_vX_cmd_buffer.c`、`panvk_vX_cmd_meta.c`、`csf/panvk_vX_cmd_precomp.c`、`vk_wddm_sync.c` 主要装着别的模块的代码，`vk_meta.c` 是上游原样，`pan_wddm_kmod_submit.c` 归[任务提交](../../../umd-common/kmod-win/submission/README.md)，探针 `vkcompute.c` 几个模块共用，都不写进来。`csf/panvk_vX_cmd_dispatch.c` 与 `csf/panvk_vX_gpu_queue.c` 里也有条件渲染、键控互斥等别的模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，上面"主机单测"一节的 `panvk_va_budget` 在其中；套件里别的单测失败时这一项同样不通过。
- 三个切片都离屏运行，无人值守：`copy-indirect` 判"开发板测试"表的"间接内存拷贝"一行，`longvec` 判"计算三项"与"长向量"两行，`queue-diag` 判上一节的诊断行。表里其余各行（派发拆片、长派发、稀疏绑定、一致性测试、llama.cpp）不在判据文件里，不进本表；"条件渲染"一行由[条件渲染](../conditional/testing.md)的切片 `VK-CMD-COND:cond` 判。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 未记录 | `vkcompute` `RESULT pass=3` |
| 2026-10-24 | `0.0.1024.805` | 上游做法（WLS 每次派发一块、TLS 每个命令缓冲一块）下只生成（`-p 0 -n 32`）通过，1.91 token/s；读提示词时 `vkEndCommandBuffer` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，进程退出 `0xC0000409` |
| 2026-11-07 | 30.0.1107.353 | `dEQP-VK.compute.*` 缺省与 `RK_VK_SPLIT_FORCE_PIECES=4` 两轮都是 60773 条、`Pass` 736、失败 0。`llama-completion` 文本与旧驱动逐字节相同；强制 4 片时仍耗尽地址空间。`benchncnn` 缺省 15676.97 ms，`RK_VK_SPLIT=0` 14651.07 ms，慢 7.0%，不达 5% 的判据。`llama-bench` `pp512` 6.23、`tg128` 3.35，没有超时 |
| 2026-12-06 | 30.0.1206.1541 | 间接内存拷贝，切片 `VK-CMD-COMP:copy-indirect`：ARM64 与 x64 都是 `RESULT pass=7 fail=0 skip=0 exit=0`，`copyind_zero`、`copyind_sizes`、`copyind_multi`、`copyind_gpu` 都 `PASS`，两侧 64 字节护栏不变、没有设备丢失；16 MiB 一条命令约 6.0 GB/s。此前大小为 0 时计算作业不结束、CSG 挂起得不到应答的问题没有再出现 |

WLS 复用环与 TLS 按命令池共用之后的读提示词验证：退出码 0、`pp64` 一行存在、标准错误没有 `panvk: out of device memory:`，VA 峰值低于堆上限的一半。
