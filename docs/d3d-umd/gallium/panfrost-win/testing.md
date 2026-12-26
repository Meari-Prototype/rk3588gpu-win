# panfrost Windows 后端的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `panfrost - mesa:pan_bo_cache` | BO 缓存的取出判定、过期淘汰与收回，按板上的大小 `0x1000`、`0x8000`、`0x10000`、`0x22000` 输入；假后端用可控的栅栏值判忙。覆盖命中、忙不取、忙时有界等待后命中、过期只放空闲、让出过的块先收回，以及"每批都新建"的复现（修好前 12 批新建 48 块，修好后只有第一批新建 4 块）。放入判定按开发板实测的大小输入：1073741824 与 536870912 字节的块超过缺省上限、不进缓存，8388608 到 67108864 字节的块照旧进缓存；上限的环境变量取值逐种解析；两块 1073741824 字节的图像 BO 释放后再申请时，不设上限收回 2 次，缺省上限下收回 0 次。 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` |
| `panfrost - mesa:pan_bo_cache`（第 8 节 `test_fetch_core`） | 取出循环本身（`pan_bo.h` 的 `panfrost_bo_cache_fetch_core`，`pan_bo.c` 调同一份），用真的 `panfrost_bo` 与链表、假的栅栏读数（开发板 Math 组实测：写点 68、读数 67，等待后到 68）：非阻塞取忙块未中且块留在桶里；阻塞等到且收回成功时交出、桶与 LRU 清空；超时时块放回桶头与 LRU 头，等待期间另一线程放入同一桶的块排在它后面；等到但收回失败时释放、未中原因不算 `busy`；扫桶时跳过不够大与标志不符的块，空闲但收回失败的在锁内释放并取下一块；空桶。每一步核对超时 0 的判忙在 `bo_cache.lock` 内、阻塞等待在锁外。 | 同上 |
| `panfrost - mesa:pan_bo_cache`（第 10 节 `test_bounded_reuse`） | 有上限的复用。判定 `panfrost_bo_cache_bounded_at_limit` 与 `panfrost_bo_cache_plan_busy` 逐种取值：普通块不受上限影响；带标志的块少于上限时等 50 ms，达到上限时等 2000 ms，完成点没提交或等待关掉时不等并记超过上限；上限 0 不设上限。取出循环：带标志的请求越过忙块取后面的空闲块；与同样大小的普通块互不复用；4 块都忙时忙块数是 4，阻塞时等最早放入的一块，超时放回桶头。投屏的批次序列按开发板实测输入（每块 `0x4c00000` 字节，作业执行 68 ms 与 266 ms，30 批积压），用真的取出循环按 `panfrost_bo_create` 的次序驱动：不设上限时 30 批新建 30 块；上限 4 时只建 4 块、其余 26 批都等到并复用、缓存里不超过 4 块；被等的一批 5000 ms 未完成时每批等满后新建并记超过上限 26 次；完成点一直没提交时一次都不等；不积压时只建 1 块、一次都不等；不带标志的同样大小的块照旧每批新建。 | `meson test -C <x64 构建目录> --suite pan-gallium`，构建目录要以 `-Dbuild-tests=true` 配置 |
| `panfrost - mesa:pan_bo_cache`（第 11 节 `test_cast_board_regress`） | 投屏取块的回归，输入取开发板实测（Miracast 投屏，开发板为源端）：每块 `0x4c00000` 字节；这一组 128 个作业在 GPU 上的执行时间一成位 2.0 ms、中位 67.8 ms、九成位 241.7 ms、最大 266 ms；取块线程的一段活动里连续取块 53 次，新建 27 块、等到并复用 26 次。模型用虚拟时钟：GPU 按提交次序逐批执行，提交线程只在取块时停；取出循环与判定用真的 `panfrost_bo_cache_fetch_core` 与 `panfrost_bo_cache_plan_busy`，建块标志按 `panfrost_batch_get_scratchpad` 的取法（不小于大块下限的块另带 `PAN_BO_BOUNDED_REUSE`）。只带 `PAN_BO_INVISIBLE` 时走的是不设上限的取法：53 批都按中位 67.8 ms 时新建 27 块、等到并复用 26 次，与开发板实测相同。带标志时只建 4 块，其余 49 次都等到并复用，没有一次超过上限，提交线程一次最多停 67.8 ms，GPU 做完 53 批的时刻不变。四个分位值混排的 128 批：不设上限时新建 79 块；带标志时 4 块，最长停 266 ms。按不设上限的写法编译时这一节失败：建块不带标志时 10 项断言失败；带标志而取块照旧遇忙只等 50 ms、等不到就新建时 9 项失败，53 批新建 27 块、128 批新建 79 块。编译时另核三项：投屏块不小于大块下限、块数上限的缺省值不为 0、达到上限时的等待长过 266 ms。 | 同上 |
| `panfrost - mesa:pan_batch_mem`（其中的 `test_large_stack_block`） | 大线程栈块的下限（`pan_batch_mem.h` 的 `pan_batch_stack_block_is_large`），块的大小经 `pan_get_total_stack_size` 按开发板的每核 2048 个线程、核号范围 19 换算：每线程 1025 与 2048 字节的块都是 `0x4c00000` 字节（开发板实测的投屏块），与细分三角形域、四边形域的块都算大块；每线程 64 字节的块 `0x260000` 字节不算，65 字节的块 `0x4c0000` 字节算；下限本身算，少一页不算。 | 同上 |
| `panfrost - mesa:pan_bo_sync` | BO 访问记录的判定（第 1～7 节），与驱动循环一层（第 8～12 节，`pan_bo_sync.h` 的 `pan_bo_sync_wait_records`、`pan_bo_sync_note`、`pan_bo_sync_collect_gpu_waits`、`pan_bo_sync_gpu_wait_batches`，`pan_bo.c` 与 `pan_csf.c` 调同一份）。假栅栏与假持有者按开发板 Math 组的三组读数输入（点 68 读数 67、点 2 读数 2、点 2 读数 1）：超时 0 只读值不加引用；阻塞等到后去掉已完成项、引用归零；等待回 0 而读数晚一轮落地时让出一次再等；超时与读数饱和（设备丢失）按失败、记录与引用不变；8 个上下文在途时第 9 个先等任一项完成再记，等空位失败时不记且引用都放回；GPU 等待集合跳过自己与已到点的项、同一上下文合并取大点、集合内存不足回 false；33 个与 64 个别的上下文（加分页点）分别分成 32+1、32+32 个对象两批，分页点排在 0 号，第二批失败时不排后面的批；平铺资源的设备级记录跨上下文等待（本上下文已到点、另一上下文点 68 读数 67 时只等后者，读数饱和时失败）。每一步核对锁内不等待、不放引用。 | 同上 |
| `panfrost - mesa:pan_viewport_array`（其中的 `test_layer_chunks`） | 清除的层范围分段：段数、每段的起止层、各段相接、每段不超过 256 层、末段到原范围的末层。层数取 1、256（一段，起止层是原值）、257、513、2048，以及开发板实测的三维图像深度 402、268、409（OpenCL 一致性测试 `clFillImage` 的图像尺寸 329×349×402、327×455×268、128×210×409）与 455；起始层不为 0 的范围 [7, 262]、[7, 263]、[100, 401]；`last` 小于 `first` 的占位范围原样返回。不分段时，257 层及以上的各项报 `layers [0, 401]: 1 chunks (want 2)` 一类的行而失败 | 同上 |
| `panfrost - mesa:panfrost_tiling` | 交错布局的软件转换（`src/panfrost/shared/pan_tiling.c`，映射交错纹理时的中转缓冲用同一份），与逐块的参考实现比对：1 到 16 字节的像素、ETC、DXT、ASTC，整幅与部分区域。`MallocAlignedBuffers` 一项把线性与平铺两个缓冲固定放在只有 malloc 最小对齐的地址上（32 位进程 8 字节、64 位进程 16 字节），覆盖 16 字节像素的对齐快路径与逐像素慢路径；64 位构建里 malloc 本来就保证 16 字节对齐，16 字节像素的几例与普通用例等价，只有 8 字节像素按 8 字节对齐放的一例测到更低的对齐，这一项要在 x86 构建上运行才有意义；按 16 字节假定对齐时（`PAN_TILING_MAX_ASSUMED_ALIGN` 之前），x86 构建原有 9 项中 7 项访问违例（`0xc0000005`，`movaps` 写 8 字节对齐的地址），另 2 项因 calloc 碰巧给出 16 字节对齐的地址而通过。x64 与 x86 都运行 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test`，x86 用 `-Arch x86` |
| `panfrost - mesa:pan_resource_ext_mem_win32` | 按 NT 句柄导入外部内存时的判定（`pan_resource_ext_mem_win32.h` 的 `pan_resource_ext_mem_win32_check_handle`，`pan_resource.c` 的 `panfrost_resource_from_handle` 调同一份）：句柄类型只接受 `WINSYS_HANDLE_TYPE_WIN32_HANDLE`；句柄为空报 `HANDLE_NULL` 与 `handle is null`；资源目标只接受 `PIPE_BUFFER` 与 `PIPE_TEXTURE_2D`；格式的通道组合不合法时拒绝；行距不是 64 的整数倍时拒绝；大小按页取整后与行距、页数逐项核对。取值取开发板实测：行距 7680、尺寸 1920×1061 与 1920×1080、页大小 4096 | 同上 |
| `panfrost - mesa:pan_fence_wait`（相对时限与再等一轮两组） | 相对时限换绝对时限的饱和加（`pan_fence_wait.h` 的 `pan_abs_timeout_sat`，`pan_context.c` 的 `panfrost_wddm_context_sync` 调同一份）：时限 0 原样、1 秒加 2 秒、时限为无限、时限大于 `INT64_MAX`、和正好到 `INT64_MAX`、和超出一格共 8 组；其中 4 组改前直接相加会回绕成别的值（例如无限时限得 `t0 - 1`），测试逐组断言并数出总数。另一个组是 `panfrost_fence_finish` 等一轮之后要不要再等（`pan_fence_wait_should_retry`），读数取开发板实测值（点 460161 读数 460160、点 806368 读数 792923）：等待回 0 而读数落后、时限无限与时限未到都再等；读数落后而时限已到不再等；等待超时、栅栏读到 TDR 饱和值、读数到点、点 0、等待回 `-ENODEV` 都不再等。改前只等一次，读数落后的两组回"未完成"。 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` |
| `panfrost - mesa:pan_server_wait`（表满之后的一轮两组） | 表满之后的一轮（`pan_server_wait.h` 的 `pan_server_wait_full_action`，`pan_fence.c` 的 `panfrost_server_wait_record` 调同一份）：移出后有空位就记下；仍满而没等过就等任意一项；等过、等待回 0 且有空位就记下；等过仍满而等待超时放弃本次一项；等前或等后读到 TDR 饱和值、等待回 `-ENODEV` 都按设备丢失放弃本次一项。另一组走表本身：8 项满、其中 3 项的当前值已到点，`pan_server_wait_prune` 之后剩 5 项、3 个引用放掉、没到点的 5 项与引用按原次序留下，再 `pan_server_wait_add` 回 `ADDED` 并占最后一槽。改前表满不限到点一律清表，没到点的 7 项被丢掉。 | `meson test -C <x64 测试档构建目录> --suite pan-gallium`，构建目录要以 `-Dbuild-tests=true` 配置 |
| `panfrost - mesa:pan_resource_access`（其中的 `test_map_discard`） | 带 `PIPE_MAP_DISCARD_RANGE` 的映射能不能按旧内容作废处理（`pan_resource_access.h` 的 `pan_map_can_discard`，`pan_resource.c` 的 `panfrost_can_discard` 调同一份）：整幅写映射、普通 BO 时作废；没有 BO 的资源（只有 GPU 地址的平铺资源）不作废，也不读 BO 的标志；非整幅、非同步、持久映射与共享 BO 各一组不作废。输入未上板 | 同上 |
| `panfrost - mesa:pan_resource_access`（其中的 `test_alias_writer`） | 写者表按整份分配查（`pan_resource_access.h` 的 `pan_writer_is_same_alloc`，`pan_job.c` 的 `panfrost_batch_writing_rsrc` 用同一份）：一份分配按平面拆成几个资源对象、共用一块 BO（视频格式资源的 `alias[0]`/`alias[1]`、`packed422`），写者表里只有色度别名上的一批写、批未交出时，映射亮度别名要命中它并交出，交出之后读到的色度是新值；另一份分配上的写批不算（没有按 BO 误命中）；键相同的快路照旧命中；打包格式的全宽取样别名（与亮度同平面）上有写批时映射色度别名同样命中；两个都没有 BO 的资源对象不算同一份分配。模型是"交出写批把待写的值落进分配、映射读回取分配内容"。改前按资源对象查，三项报错：`idx == 0`、`video.plane[1] == 0x0c0c0c0cu`（读到旧色度 0）、`packed422` 那一项 | `meson test -C <x64 测试档构建目录> mesa:pan_resource_access`，构建目录要开 gallium panfrost 且以 `-Dbuild-tests=true` 配置 |
| `panfrost - mesa:pan_server_wait`（其中的 `test_invalidate_*` 三组） | 组失败收尾之前让排着的等待失效（`pan_server_wait.h` 的 `pan_server_wait_invalidate`，`pan_context.c` 的 `panfrost_context_fail_group` 调同一份）：一项等点 5、读数 4 的永不置位等待要被推到 5，推过的项按 (句柄, 点, 项) 逐个核对，推完之后当前值到点、表清空、上下文那个引用放掉一次；已到点的项不推（3 项里只推中间那 1 项），收尾之后三项都满足；空表什么都不推。改前只清表不推，六项报错：`0 pushes, want 1`、`value 4 after invalidation, want >= 5`、`wait 1 left unsatisfied (value 4, point 5)` | 同上，`mesa:pan_server_wait` |

- 单测 `pan_bo_cache_test.c`、`pan_bo_sync_test.c`、`pan_resource_ext_mem_win32_test.c` 与驱动调用同一份判定与循环（`pan_bo.h`、`pan_bo_sync.h`、`pan_resource_ext_mem_win32.h`），规则不重复。
- 提交与栅栏的入口要真屏或要内核，没有单测；同一批栅栏原语的 PC 单测在 kmod 侧，见 [同步的测试](../../../umd-common/kmod-win/sync/testing.md)。

## 开发板测试

工具：`mesa/tests/d3d11probe/d3d11probe.exe`，缺省套 8 项（适配器选择、建设备、清屏读回、三种绘制、两种上传）。缺省套完成一次建组、提交、栅栏与读回，能证明本模块的提交路径通 [参考: mesa/tests/d3d11probe/d3d11probe.c:12-33]。

这一段写成切片 `D3D-GAL-PANF:default`（同目录 `board-checks.psd1`）：包根的 ARM64 `d3d11probe` 不带参数运行一次，判末行 `fail=0`、没有 `FAIL` 行与内核日志干净。

### 多层目标的清除

OpenCL 一致性测试的 `images/clFillImage/test_cl_fill_images <int|uint|float>` 三组各填充一批随机尺寸的三维图像，深度超过 256 的图像用来验证分段。判据：三组的 `3D` 子测试通过；标准错误里没有 `only the first 256 layers are bound` 一行，有 `is split into 2 draws` 一行。

### 投屏时线程栈块的复用

做法：开发板作 Miracast 源端投屏到接收端电脑，投屏稳定后取 20 s 的内核日志（`LiveLog` = 1）与投屏进程 `WUDFHost` 的用户态驱动日志。上板切片是 `DSP-MIRA-STACK:recast`（[系统投屏组件 › 测试](../../../display/miracast/inbox-stack/testing.md#上板切片-recast重新投屏时的线程栈块)），判内核日志干净，下表前两项只记录。本项尚未在开发板上运行。

| 读数 | 取法 | 改动前（开发板实测） | 期望 |
|---|---|---|---|
| 76 MiB 块的新建次数 | 内核日志里 `size 4c00000` 的创建行数 | 20 s 内 27 次 | 只记录：块数上限限的是同时忙着的块，空闲超过 2 s 的块被释放后会重新新建，推不出 20 s 内的新建次数（原因见上述切片一节） |
| 投屏帧率 | 接收端的帧统计 | 约 3 帧/秒 | 只记录：接收端的帧统计切片读不到；开发板一侧 `CopyEntry` 序号的分辨率是 256 次拷贝，20 s 内分不出 3 帧/秒 |
| 分页包 | 内核日志 `D ddi: paging` 的行数 | 20 s 内 3137 行 | 只记录 |
| 抢占 | 内核日志抢占应答的次数 | 20 s 内 333 次 | 只记录 |
| 投屏进程的作业执行时间 | 内核日志该任务组各作业的执行时间中位数 | 约 68 ms | 只记录 |
| 等待与超限 | 用户态驱动累计计数行的 `bounded_at_limit`、`bounded_over_limit`、`wait_timeout` | 无此两项 | `bounded_over_limit` 为 0；不为 0 时看 `bounded reuse goes over its limit` 一行写的原因 |

- 帧率低于改动前时，先把 `PAN_BO_CACHE_BOUNDED_MAX` 改大（例如 8）或设为 0（回到改动前的行为）各投屏一次作对照，再判断是不是提交线程的等待所致。
- 用户态驱动日志里 `thread local storage block created` 一行给出每线程请求的字节数与整块字节数，用来核对 76 MiB 块确实是线程栈块。

### 回归用的两个探针的判读

本模块的提交路径、映射与资源改动之后，开发板上常用下面两条回归。判据的写法（正则为 POSIX ERE）：

| 命令 | 判什么 | 写法 |
|---|---|---|
| `d3d11probe -agedevict`（导入的共享分配换出之后重读，做法见[设备与显存的测试 › 老化逐出的核对](../../../umd-common/kmod-win/device-memory/testing.md#老化逐出的核对)） | `TEST aged_import PASS` 与 `aged reread … match=1` 两行 | 这两行由子进程写，父进程逐行加四个空格与 `child: ` 前缀转出，开发板原文是 `    child: TEST aged_import PASS`。正则允许行首空白与这个前缀：`^[[:space:]]*(child: )?TEST aged_import PASS`、`^[[:space:]]*(child: )?aged reread .*match=1`。末行 `RESULT … fail=0` 由父进程写在行首 |
| `fl11probe -cs -uav -sm5 -pipe -tess`（计算着色器、UAV、SM5、管线统计与曲面细分的组合） | 末行 `RESULT` | 只判 `fail=0`，不判 `pass=` 的个数：组合里的用例随探针增加（开发板实测一次是 `RESULT pass=48 fail=0 skip=0`）。正则 `^RESULT pass=[0-9]+ fail=0 skip=[0-9]+` |

### 视频格式资源的平面别名交出写批

做法：开发板上跑一遍录屏或视频处理（两者都会按平面拷贝视频格式资源）：

1. 打开本模块的日志（`LiveLog` 或驱动的日志重定向），跑一次 `tools/board` 的录屏切片或 MF 视频处理应用，取驱动日志。
2. 判据一：出现一行 `panfrost: flushing the writer of another resource object on the same allocation (mapped rsc=…, writer rsc=…, alloc=0x…, reason=…)`。两个 `rsc` 不同、`alloc` 是同一份分配，就说明映射一个平面别名时确实交出了另一个别名上的写批；改前这一行不存在（写者表按资源对象查，查不到）。
3. 判据二：同一段日志里没有 `panfrost: resource read-back refused`，也没有"读到旧色度"一类的结果差异（录屏切片按 `D3D-PRES-CAPT` 的首末帧判据，视频处理按处理后的画面判据）。
4. 判据三：这一行之后紧跟的提交成功（没有 `panfrost_batch_submit failed`），上下文栅栏的读数继续前进。

只有判据一出现才算这条缺陷的修复在板上生效；判据二、三用来确认交出写批没有把别的问题带出来。

### 组失败收尾时不留下永不满足的等待

构造"永不置位的共享栅栏等待 + 组失败"：需要两个进程，一个用本驱动建上下文并排一个跨进程等待（`clEnqueueWaitSemaphoresKHR` 等一个对方不会信号的信号量，OpenCL 一致性测试的 `extsema` 会做这件事），另一个进程持有那个信号量但不信号。

1. 让等待方排上等待之后再提交一小段工作（CPU 填充或一次映射），使等待方在 `fence_server_signal` 的 CPU 等待时限（`PAN_SYNC_FALLBACK_WAIT_NS`，5 秒）之后按组级失败收尾。
2. 判据一：日志里出现 `panfrost: group … stopped (fence_server_signal wait timed out): invalidated N of N queued waits (0 could not be pushed) and destroyed the group, then pushed context fence …`。`invalidated` 的数等于收尾时等待表里的项数，`could not be pushed` 为 0。
3. 判据二：这一行之后进程继续（销毁上下文返回、上下文重建），日志里没有一直停在销毁组这一步的情形；改前这一行只报 `destroyed the group`，之后没有下文就是本行的缺陷成立。
4. 判据三：内核日志干净（`kmd_e=0`、`kmd_fault=0`、`kmd_tdr=0`）。
5. 卡点：等待集合里"等别的上下文的栅栏"（`csf_submit_gpu_wait`）与分页点没有可推的对象，这一半要另外看：同一段日志里如果没有 `invalidated` 行，而进程停在销毁上下文，说明扣住作业的是那一类等待，需要另一条修复。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-13 | `20261013-011441-x4umd` 的 ARM64 DLL | 缺省 8 项全 PASS，`pass=8 fail=0` |
| 2026-10-27 | 0.0.1027.2113（用户态驱动出自 `rk3588gpu-mesa`） | BO 缓存复用生效：表情面板首开从 25.2 秒降到 2.2 秒，首开 35 秒内新建分配从 13,591 块降到 132 块 |
| 2026-12-05 | 30.0.1205.146 | 外部审查报告的修复上板：切片 `D3D-GAL-PANF:default`，`d3d11probe` 缺省 8 项 `RESULT pass=8 fail=0 exit=0 fl=11_1`，内核日志没有错误行 |
| 2026-12-17 | 30.26.1217.1818 | 复测（VLC 拖动、旧版 `wmplayer` 播 H.264、关播放器后打开浏览器）：肉眼确认拖动流畅无绿影、开浏览器无 1.5 s 黑屏；`dwm.exe`（`d3d10umd-1692.log` 新增 465,469 行）`BO cache wait timed out` 0 行且无 `DestroyDevice`/`CreateDevice`；`vlc.exe`（`d3d10umd-6720.log`）`put=13172 fetch_hit=13035 wait=228 wait_hit=222 wait_timeout=6 wait_skipped_unsubmitted=0`；`wmplayer.exe`（`d3d10umd-8604.log`）`CreateVideoProcessDevice REJECT` 0 行；内核日志新增 125,034 行 `E=0`、`pagefault=0`、`tdr_flushed=0`、`disp.vidpn: visibility: source 0 -> visible 0` 0 行 |

- 同一次上板的 `-hang` 运行里，提交与等待在 TDR 之后的收尾见 [设备丢失的测试](../device-lost/testing.md)。

### BO 缓存的复用

驱动包与证据目录见上面的验证记录表。做法：开机约 90 秒后依次首开、再开资源管理器与表情面板，各留 35 秒；用 Linkr 截图的变化计算打开时间，从内核日志数这段时间新建与销毁的分配（`LiveLog` = 1）。

| 项 | 改动前 | 改动后 |
|---|---|---|
| 表情面板首开 / 再开，内容画完 | 25.2 / 19.5 秒 | 2.2 / 1.8 秒 |
| 表情面板首开 35 秒内新建分配 | 13,591 块 | 132 块 |
| 同一窗口 `System` 的 CPU | 30.3 秒 | 2.3 秒 |
| 资源管理器首开 | 4.6 秒 | 4.7 秒 |

- 资源管理器设备销毁时的总数行：`put=1196 fetch_hit=1077 miss_bucket_empty=152 miss_busy=91 miss_flags=70 ... new_bo=231 ... batch_submits=511 wait=91 wait_hit=91 wait_timeout=0`（开发板实测）。忙的块都在等待上限内等到了，没有一次超时。
- 壳层进程的日志里收回失败、拒交都是 0。表情面板进程有 1 行 `offer ignored ... is already offered`，改动前的日志里同样有。
- 探针的参数与期望结果见 [mesa/README.md 第 6 节](../../../../mesa/README.md)。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-GAL-PANF:default` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/drivers/panfrost/pan_device.c`、`mesa:src/gallium/drivers/panfrost/pan_device.h`、`mesa:src/gallium/drivers/panfrost/pan_bo.c`、`mesa:src/gallium/drivers/panfrost/pan_bo_wddm.c`、`mesa:src/gallium/drivers/panfrost/pan_bo.h`、`mesa:src/gallium/drivers/panfrost/pan_bo_sync.h`、`mesa:src/gallium/drivers/panfrost/pan_batch_mem.h`、`mesa:src/gallium/drivers/panfrost/pan_csf.c`、`mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c`、`mesa:src/gallium/drivers/panfrost/pan_fence.c`、`mesa:src/gallium/drivers/panfrost/pan_fence.h`、`mesa:src/gallium/drivers/panfrost/pan_fence_wait.h`、`mesa:src/gallium/drivers/panfrost/pan_server_wait.h`、`mesa:src/gallium/drivers/panfrost/pan_resource_access.h`、`mesa:src/gallium/targets/d3d10umd/d3d10_panfrost.c`、`mesa:src/gallium/winsys/panfrost/drm/panfrost_drm_winsys.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites pan-gallium` | `^meson test 退出码 0` |
| `default` | 切片 | `D3D-GAL-PANF:default` | — |

- `code` 取 [README.md](README.md)"代码位置"表里 Windows 后端自己的文件：设备与 BO 槽表、BO 缓存、组与提交路径、栅栏对象、建屏与拆屏的前端桥，加上 [design.md](design.md) 写明归本模块的几个纯判定头（BO 访问记录、大线程栈块、`fence_finish` 的再等与时限、服务器等待表、映射的作废判定），不含单测。不写进这一行的有：`pan_screen.c`（能力位，二十多个模块各改其中的回答）；`pan_resource.c`、`pan_context.c` 与 `pan_context.h`（[Flush 与等待](../flush-wait/README.md)、[设备丢失](../device-lost/README.md)与多个管线、资源模块共用，本模块只在其中做清除分段与映射）；`pan_viewport_array.h`（[管线状态](../../pipeline/state/README.md)的视口个数也在其中）；`pan_resource_ext_mem_win32.h`（OpenCL 外部内存导入的判定）。`pan_csf.c`、`pan_bo.c`、`pan_fence.c` 与 `pan_bo_sync.h` 也写在设备丢失、Flush 与等待、同步等模块的代码位置表里，那些模块改动这几个文件时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行 `pan-gallium` 套件。这一档的 `gallium-drivers` 为空，套件里只有 `src/panfrost/lib/kmod/meson.build` 代为登记的那一批，本模块的 `pan_bo_cache`（含第 8、10、11 节）与 `pan_fence_wait` 在内；`pan_bo_sync`、`pan_server_wait`、`pan_batch_mem`、`pan_resource_access` 与 `pan_resource_ext_mem_win32` 只登记在打开 gallium panfrost 的构建目录里（`src/gallium/drivers/panfrost/meson.build`），占位符推不出那种目录，本表不写。套件里别的单测失败时这一项同样不通过。写表时未实跑，末行按 `mesa/build.ps1 -Test` 的收尾行写。
- `default` 即"开发板测试"一节的切片：包根的 ARM64 `d3d11probe` 缺省套运行一次，离屏，不需要人在场。"多层目标的清除"（OpenCL 一致性测试）与"投屏时线程栈块的复用"（切片 `DSP-MIRA-STACK:recast`，属系统投屏组件）不在本模块的判据文件里，不写进本表。
