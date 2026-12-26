# 设备与显存的设计

- 文档号：`UMC-KMOD-DEV`。

本文件写这个模块怎样组织设备、分配、共享资源与 GPU 地址，以及为什么这样做。接口与日志见 [reference.md](reference.md)。代码路径相对 `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/`。

## 概述

| 结构 | 关键字段 | 归属与寿命 |
|---|---|---|
| `pan_wddm_kmod_dev` | 传输表与传输上下文、适配器与设备句柄、LUID、四条 DEV_QUERY 的缓存 | 一个 `pan_kmod_dev` 对应一个 D3DKMT 设备（回调传输下是运行时的一个设备），见 `pan_wddm_kmod_priv.h` 的结构定义。销毁时按逆序拆：设备、适配器、kmod 通用字段，见 `wddm_dev_destroy` |
| `pan_wddm_kmod_bo` | 是否驻留、`Lock2` 映射、是否已让出、最后一次映射进哪个 VM、分配归属、运行时资源句柄、共享方式（NT 或全局句柄）、键控互斥与同步对象句柄、分配日志记录与属主 | 一块 BO 对应一块 WDDM 分配，见 `pan_wddm_kmod.c` 的 `struct pan_wddm_kmod_bo`。分配句柄由 `D3DKMTCreateAllocation2` 或导入给出，句柄值放在 `pan_kmod_bo.handle` |
| `pan_wddm_kmod_vm` | 分页队列、分页 fence 的三件套、待同步的分页点、VM 时间线与锁、预留子区间 | 每进程的 GPU 地址空间由 dxgkrnl 隐式建，本结构只承载一条分页队列，见 `pan_wddm_kmod.c` 的 `struct pan_wddm_kmod_vm` 与 `wddm_vm_create`；`pan_kmod_vm.handle` 恒 0 |

## UMC-KMOD-DEV-DEV 设备建立与属性

### 触发条件

驱动进程枚举适配器，或打开一个设备时。

### 流程

Vulkan 驱动采用 KMT 传输：

1. `pan_wddm_kmod_dev_create(luid, ...)`。`luid` 非 0 时按它打开适配器。
2. `luid` 为 0 时自枚举：枚举所有适配器，逐个查适配器私有信息识别魔数，不是本驱动的立刻关掉；第一个识别出的建上去，成功后适配器句柄归设备所有。
3. 在适配器上 `D3DKMTCreateDevice`；失败只关设备，适配器留给调用方。
4. 执行四条 `0xC00` DEV_QUERY。任一条失败按"适配器不可用"处理，建设备失败。失败的一条先写一行原因（查询类型、nt、信封 status、适配器与设备句柄），再写汇总行 `PANTHOR_DEV_QUERY failed on the WDDM adapter ...`，见 `wddm_dev_query`。
5. 用空 fd 初始化 `pan_kmod_dev`（`base.fd` 恒 −1），再把缓存换算成 `pan_kmod_dev_props`。

以上见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_dev_create`、`wddm_dev_create_on_adapter`、`wddm_dev_query`、`wddm_dev_query_props`。

D3D 用户态驱动采用回调传输：

1. `pan_wddm_kmod_dev_create_from_rt()` 收运行时给的适配器句柄、设备句柄与两张回调表，见 `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_kmod_dev_create_from_rt`。
2. 先核 19 个必备回调都在、调用方要了传输上下文；缺一个就失败，不建半个设备。
3. 建传输上下文，再执行上面第 4、5 步；Escape 首参用适配器句柄，设备字段填运行时设备句柄。
4. 传输上下文由调用方收尾：kmod 设备销毁之后再调 `pan_wddm_xport_d3dddi_ctx_free`，见 `d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen`。

一个后端设备对应一个 D3DKMT 设备；物理设备与逻辑设备各建一个：逻辑设备建设备时把物理设备的 LUID 传进来，在同一适配器上另开一个设备，见 `pan_kmod.c` 的 `pan_kmod_dev_create` 与 `panvk_vX_device.c` 的 `panvk_per_arch(create_device)`。

### 属性的来源

属性全部来自四条 `0xC00` DEV_QUERY，不从 `QueryAdapterInfo` 取：适配器私有信息是纯输出、请求头到不了 GPU 内核驱动，规则见 [dxgkrnl 的适配器枚举与适配器私有信息](../../../external/dxgkrnl/other.md#适配器枚举与适配器私有信息)。

| 属性 | 来源 | 取值与理由 |
|---|---|---|
| `gpu_id`、`shader_present`、`tiler_features`、`mem_features`、`mmu_features`、`texture_features` | GPU_INFO 原样 | `wddm_dev_query_props` |
| `afbc_features` | 恒 0 | Mali v10 及以后没有 AFBC 寄存器，与上游 panthor 后端同处理，见 `panthor_kmod.c` 的 `panthor_dev_query_props` |
| `gpu_can_query_timestamp` | 时间戳频率非 0 | 频率为 0 就是没有时间基，报告不支持；`pan_screen` 要这一位与频率同时成立才打开查询 |
| `timestamp_frequency` | TIMESTAMP_INFO | `wddm_dev_query_props` |
| `allowed_group_priorities_mask` | GROUP_PRIORITIES 的位图 | 位值与本项目的值相同，逐位转成 kmod 的位，见 `wddm_group_prio_to_kmod` |
| `supported_bo_flags` | 固定三位 | 只报 `EXECUTABLE`、`NO_MMAP`、`GPU_UNCACHED`，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_supported_bo_flags`。不报 `WB_MMAP`：本后端 `Lock2` 的 CPU 映射恒为 WC，报出去会开出需要缓存维护的内存类型 |
| `is_io_coherent` | GPU_INFO 的 `selected_coherency` | 不是 NONE（31）即为真，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_io_coherent`。本平台为假，见下文"CPU 与 GPU 的一致性" |
| 线程相关四项 | GPU_INFO | `max_tasks_per_core` 取 `thread_features` 的高 8 位，`num_registers_per_core` 取低 22 位；v10 及以后没有线程级 TLS 分配，TLS 实例数因此等于每核线程数 |
| 用户 VA 区间 | 固定值 | 报 `[1 GiB, 4 GiB)`：避开 GPU 内核驱动的预留区与 VidMm 的缺省用户映射区，见 `wddm_dev_query_user_va_range` |

### CPU 与 GPU 的一致性

- 取法：`is_io_coherent` 照上游 panthor 后端，按内核报的一致性协议取，`selected_coherency != NONE` 为真 `[参考: ext-src\mesa-main\src\panfrost\lib\kmod\panthor_kmod.c:208-210]`。本后端经 GPU_INFO 收到与 panthor 同布局的 `selected_coherency`，不按驱动版本判。
- 依据：RK3588 的设备树 `gpu` 节点没有 `dma-coherent`，Linux panthor 据此选 `GPU_COHERENCY_NONE`；开发板实测 `GPU_COHERENCY_PROTOCOL` 为 31（NONE）；GPU 内核驱动把 `selected_coherency` 报为 NONE，`CacheCoherentMemorySupported` 报 0。事实与出处见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 2 节与第 6.1 节。本平台因此取假。
- 与上游的差别：上游在驱动版本 1.7 起同时报 `WB_MMAP`，本后端不报。CPU 映射经 `D3DKMTLock2` 取得，恒为写合并；`D3DKMT_CREATEALLOCATIONFLAGS` 的 `CreateCached` 是保留位，用户态不能要写回映射。
- 取假的后果：
  - 每个 BO 不带 `PAN_KMOD_BO_FLAG_IO_COHERENT`（`pan_kmod_backend.h` 的 `pan_kmod_bo_init`）。后端建 BO、导入与 `wddm_map_driver_protection` 都不读这一位。共享分配的私有数据不记录 kmod 的 BO 标志，导入方与导出方的判定不受这一位影响。
  - PanVK 的内存类型表为下标 0 `DEVICE_LOCAL`（0x1）、下标 1 `DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT`（0x7），没有带 `HOST_CACHED` 的类型，见 [显存与地址映射的参考](../../../vulkan/device-memory/memory/reference.md)。
  - `pan_kmod_flush_bo_map_syncs` 不再在入口短路，但本后端没有 `WB_MMAP` 的 BO，`pan_kmod_queue_bo_map_sync` 不为写合并的 BO 排队；队列为空时它在加锁之前返回，不调到 `wddm_flush_bo_map_syncs`，不引入新的等待。上游在同样配置下行为相同。
- 写合并的 BO 不做 CPU 缓存维护，用户态在提交前也不加屏障，与 Linux 上的 PanVK 相同；可见性依靠 GPU 内核驱动写门铃寄存器之前的屏障，见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 4 节与第 5.1 节。

### 一致性诊断开关

GPU 读 CPU 经写合并映射写下的数据时读到旧内容，有三种可能的机制，见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md)（下称"一致性整理"）第 7 节。环境变量 `PAN_WDDM_COHERENCY_DIAG` 提供三项判别实验，每项改变一种机制的前提，按复现率是否降为 0 判读。另有两项定位实验（`pool_poison`、`heap_chunks8`），用于查 GPU 页错误的出错地址来自哪里，判读看页错误的地址与内核日志。标志名与标志位的对照集中在一张表里（`pan_wddm_coherency_diag_names`），解析与日志都用它。

- 取值：逗号分隔的标志名（分隔符与 mesa `parse_debug_string` 相同：逗号、空格、换行），名字区分大小写。不认 `all`：同时打开几项就分不清是哪一项起的作用。每次测量只开一项。
- 生效：进程里第一次建成 kmod 设备时读一次，之后改环境变量不生效。状态是进程级的，PanVK 的物理设备、逻辑设备与 D3D12 前端的内部设备共用一份（与让出计数相同）。
- 关闭时（未设或为空）：不写日志、不加锁；提交、建分配与建命令缓冲各多读一次进程级的标志字，其余代码路径不变。
- 另有两类诊断用开关（查增量渲染的 GPU 页错误时加的；保留，缺省关）：数值项 `heap_max<N>`（N 为 8～127）把分块堆的块上限从缺省 64（`PANVK_CSF_TILER_MAX_CHUNKS`）改为 N，改变堆增长与增量渲染行为，仅诊断用，不占标志位；越界或不是数字的项写警告并忽略，同一串里合法的项仍生效。交接次序 `oom_order_old`、`oom_order_a` 改变 PanVK tiler OOM 异常处理程序交接时的指令次序（缺省是修复后的次序 b；`oom_order_old` 是修复前的次序，`oom_order_a` 是上游 eaf68f744b 的次序），供开发板对照，见下表与下文。
- 性能测量时不打开：`submit_dsb` 每次提交多一道屏障，`desc_uncached` 让描述符池绕开 GPU 缓存。

| 标志 | 作用 | 判读 |
|---|---|---|
| `desc_uncached` | PanVK CSF 命令缓冲的描述符池（`panvk_vX_cmd_buffer.c` 建池处）加 `PAN_KMOD_BO_FLAG_GPU_UNCACHED`，分配带 `RKG_ALLOC_PRIV_F_UNCACHED`、GPU 映射带 `RKG_PROT_UNCACHED`。CS 池不改：读错的时间戳节点在描述符池里，只改一处才能归因。JM 命令缓冲不接这个开关（本 GPU 走 CSF） | 复现率降为 0：GPU L2 里该页的旧脏行写回覆盖了 CPU 的写入（一致性整理第 7.2 节来源 B） |
| `submit_dsb` | `D3DKMTSubmitCommand` 与 `D3DKMTSubmitCommandToHwQueue` 调用之前执行一道全系统屏障（`pan_wddm_kmod_submit.c`）：ARM64 为 `DSB SY`；x86 与 x64 为 `MFENCE`。x64 实体在 ARM64 上经仿真运行，`MFENCE` 由仿真器翻译，不等价于 `DSB SY`，判别以 arm64 实体的读数为准。视频提交不加 | 复现率降为 0：写合并写入在提交时尚未到达内存（一致性整理第 7.1 节）。屏障只约束执行它的 CPU；写数据的线程与提交线程不同时，跨 CPU 的效果见一致性整理第 4 节末条（未核实） |
| `zeroed` | 每次 `D3DKMTCreateAllocation2` 成功后读 `D3DKMT_CREATEALLOCATIONFLAGS.Zeroed`（输出位，"out: set when allocation fulfilled by zero pages" `[SDK: shared/d3dkmthk.h:1570]`）并计数。本后端建分配时不置 `AllowNotZeroed`（`[SDK: shared/d3dkmthk.h:1576]`），系统应给零页。只有直接调用 D3DKMT 的传输拿得到这一位；运行时回调传输（D3D11、D3D9、D3D12 前端）经 `pfnAllocateCb` 建分配，回调的参数没有这一位，这类分配不计数，只写一行说明 | `not zeroed` 为 0："新页未清零"不成立，排除一致性整理第 7.3 节；大于 0 时看逐条的 `not zeroed` 行 |

日志行（`mesa_logi` 与 `mesa_logw`，前缀 `MESA: info:` 与 `MESA: warning:`）写到进程的标准错误与调试输出（`OutputDebugStringA`）：mesa 在 Windows 上缺省同时开这两个日志出口（`src/util/log.c` 的 `mesa_log_init_once`）。行格式见 [reference.md › 一致性诊断开关的日志](reference.md#一致性诊断开关的日志)。

- 环境变量设了且不为空时（只写 `heap_max<N>` 也算），进程里写一行标志列表，行尾写 tiler OOM 处理程序的交接次序（`b`、`a` 或 `old`），没有标志时列表写 `none`；有不能识别的名字时写一行警告，不能识别的名字不生效。
- `zeroed`：`Zeroed = 0` 的分配只写前 8 条；计数按全进程累计，每个 kmod 设备销毁时写一行汇总。进程退出时（`atexit`）再写一行带 `(at process exit)` 的汇总：有的程序退出时不销毁设备（例如 Zink 下的基准程序），只靠设备销毁时的那一行会取不到汇总。进程里最后一行汇总是全进程的总数。
- `pool_poison`（无参考：上游 PanVK 没有这类诊断）：PanVK 的内存池取得一个后备块、交给调用者之前，把整块按 64 位字填成 `0x00007E00_00000000 + (池号 << 28) + 块内偏移`（`panvk_mempool.c` 的 `panvk_pool_poison_backing`，公式在 `panvk_pool_poison.h`）。新建的块与池复位后再用的块都经过这里。只填归所有者管理的池（命令缓冲的命令流、描述符、TLS、varying 各池）且有 CPU 映射的块。这些值是 Windows 后端从不映射的 GPU 地址：GPU 把池里没有写过的字当作指针解引用时，页错误的地址给出池号与块内偏移。池号是池标签的 8 位散列，每个池号第一次出现时写一行日志给出标签。GPU 内核驱动的页错误现场扫描按同一公式解码。
- `heap_chunks8`：PanVK 建分块堆时初始块数取 8，不取缺省的 2（`panvk_physical_device.c`），使普通负载运行期间不发生堆增长。用于判断页错误是否以堆增长为前提；判据是内核日志里没有堆增长的行。标志名带固定的块数，不接受 `名字=值` 的写法：解析器只认标志名。
- `heap_chunks3`、`heap_chunks4`、`heap_chunks5`：同上，初始块数取 3、4、5。普通负载增长一次之后是 3 块：初始 3 块时块数与"增长过一次"相同而没有增长这件事，初始 4 块时比用到的多一块，两项合起来区分"需要发生过增长"与"需要最后一块接近用完"。几项同开时取最大的块数（`pan_wddm_coherency_diag_heap_chunks`）。
- `tiling_wait_all`：只写日志，不改变行为。PanVK v10 结束分块时（`panvk_vX_cmd_draw.c` 的 `flush_tiling`），延迟的 `vt_end` 与同步对象自增缺省就等全部迭代记分板槽（`dev->csf.sb.all_iters_mask`），不只等当前槽；同类的 `panvk_vX_cmd_dispatch.c`（`cmd_dispatch_job`）与 `panvk_vX_cmd_precomp.c`（`dispatch_precomp` 的 `PANLIB_BARRIER_CSF_SYNC`）也按同样口径等全部迭代槽。只等当前槽会在两种场景出错：① 同命令缓冲内紧跟的第二个快速渲染通道（如 GL `ReadPixels` 触发的格式转换 blit 或小绘制）切到下一个迭代槽并行运行并先于前一个慢通道完成时，延迟 `SYNC_ADD64` 乱序抢先把 VT 同步对象序号加一，片元子队列提前启动第一遍 `RUN_FRAGMENT` 读到未写完的 varying/位置；② 预编译内核发到顶点与分块命令流上换槽后，换槽前发出的分块作业留在旧槽上，只等当前槽会漏等。名字与解析保留，打开时每次建物理设备写一行说明它已是缺省做法，旧驱动包的进程日志仍能归因到同一项。任何标志打开时，进程里第一次把预编译内核发到顶点与分块命令流上仍会写一行日志。
- `frag_end_wait_all`：只写日志，不改变行为。片元流发片元作业时（`panvk_vX_cmd_draw.c` 的 `issue_fragment_jobs`），结束片元作业、释放描述符环与遮挡查询这三处延迟操作缺省就等下一个槽以外的全部迭代记分板槽，不只等当前槽（下一个槽由分支前导先同步等过，结束片元作业的信号又置在它上面，不能再等）；这三处分别是 `FINISH_FRAGMENT`、描述符环上的同步对象自增、遮挡查询的刷缓存与置位。统计查询那一次刷缓存不在其中：它本来就等全部迭代槽。名字与解析保留，打开时每次建物理设备写一行说明它已是缺省做法，旧驱动包的进程日志仍能归因到同一项。理由与代价见[页错误处理 › design.md › 片元作业结束的等待](../../../kmd/recovery/page-faults/design.md#13.%20片元作业结束的等待)。只作用于 PAN_ARCH 小于 11 的直接等待（本板的 Mali-G610）；11 起的延迟操作经间接掩码表达，不吃这个掩码。
- `frag_sync_log`：PanVK 在队列同步对象数组之后的一行（数组地址加 `0x40`，`csf/panvk_frag_diag.h`）记下片元流第几遍与其中有分块的遍数、顶点与分块流进入结束分块的遍数、片元流这次等分块完成的门限（顶点与分块流的进度号加上这一遍的相对号）与等完之后读到的顶点与分块同步对象序号（`panvk_vX_cmd_draw.c` 的 `wait_finish_tiling` 与 `flush_tiling`），由内核驱动的命令流转储经子队列上下文的第一个字读出来。三条子队列的上下文第一个字相同，不论转储的是哪一条子队列都读得到；这一行在同步对象数组已有的分配之内，建队列时清零（[页错误处理 › reference.md › 命令流转储](../../../kmd/recovery/page-faults/reference.md#2.2%20命令流转储pfdump)）。只写诊断记录，不改任何等待与信号。用于判断片元作业是否在本遍分块完成之前就开始了。
- `frag_plist_snap`：PanVK 片元流等完分块之后、发出片元作业之前，把这一遍的平铺器上下文（128 字节）与它的分块指针表开头 128 字节抄进同步对象数组之后的快照环（数组地址加 `0x80` 是头，`0xc0` 起 8 个槽、每槽 `0x140` 字节，`csf/panvk_frag_diag.h`；`panvk_vX_cmd_draw.c` 的 `wait_finish_tiling`），由内核驱动的命令流转储按出错的片元平铺器上下文挑槽，与出错时的内存逐字对照（[页错误处理 › reference.md › 命令流转储](../../../kmd/recovery/page-faults/reference.md#2.2%20命令流转储pfdump)）。片元流不等上一遍的片元作业做完就往下走，出错时前面最多约 5 遍还在跑，所以用 8 个槽轮换。标志打开时建队列把同步对象数组那块分配从 192 字节加长到 `0xac0` 字节，并把头与各槽清零、写 magic；关时分配与内容都与没有这个标志时相同。只读平铺器上下文与分块指针表、只写诊断记录，不改任何等待与信号。分块指针表的地址取 Polygon List 的低 32 位，只在高 32 位正好是 `0x00080000` 时读（命令流没有与运算），否则只记原因。命令缓冲带 `SIMULTANEOUS_USE`（平铺器上下文从描述符环取）或继承渲染上下文的次级命令缓冲不抄。用于区分"片元作业开始时分块指针表就已是别的遍的内容"与"开始之后才被改写或分块器之后才写到"。
- `frag_start_delay`：与 `frag_plist_snap` 对照的空转。位置同快照（`wait_finish_tiling` 等完分块之后、发出片元作业之前），做两倍于快照一遍的读写往返（`csf/panvk_frag_diag.h` 的 `panvk_frag_diag_start_delay`，`PANVK_FRAG_START_DELAY_ROUNDS` 轮）：源与目的都在同步对象数组那块分配里（第 0 槽读、第 1 槽写，建队列时清零），不读平铺器上下文与分块指针表。分配的大小与头同快照，头的 magic 为 `0x4c444c50`，`count` 记空转次数。快照压住了页错误时，用它分开"靠的是片元作业晚开始"与"靠的是经命令流读这两段"（判读见[页错误处理 › testing.md](../../../kmd/recovery/page-faults/testing.md) §2.4 第 11 条）。与 `frag_plist_snap` 同开时不空转，只做快照，建物理设备时写一行警告。不改任何等待与信号。
- `vt_sync_system`：PanVK 顶点与分块流结束分块之后、给片元流的同步对象加一的那次同步（`csf/panvk_vX_cmd_draw.c` 的 `flush_tiling`），作用域由 CSG 改为 SYSTEM：加一之前先把这一遍分块的结果写到系统一级可见。等待与次序不变。用于判"片元流等到信号时片元作业看不到这一遍的分块结果"（[页错误处理 › testing.md](../../../kmd/recovery/page-faults/testing.md) §2.4 第 12 条）。
- `oom_order_old`、`oom_order_a`（诊断用开关，缺省关）：PanVK 的 tiler OOM 异常处理程序（`csf/panvk_vX_exception_handler.c` 的 `cs_emit_tiler_oom_handler`，建逻辑设备时生成）交接时的次序；打开时改变处理程序交接循环的指令次序与等待（改变清 0、等存储、失效与 `FINISH_FRAGMENT` 的先后），供开发板对照增量渲染页错误的修复，处理程序其余部分不变。缺省（两项都不写）是修复后的次序 b：每个平铺器描述符先等两个完成块指针装进寄存器，再把多边形列表与两个完成块指针写 0、等存储写完、失效其它缓存并等它做完，最后才 `FINISH_FRAGMENT` 交还块，循环之后的失效之前同样等存储。`oom_order_old` 取修复之前的次序，逐条不变（先 `FINISH_FRAGMENT` 再写 0，写 0 与循环之后的失效之间不等存储）；`oom_order_a` 在 old 的基础上只在循环之后那次失效之前等存储，同上游 panvk eaf68f744b。两项都写时按 old（`pan_wddm_coherency_diag_oom_order`）。三种次序各自防什么写在那段代码上方的注释里。

VM 状态与时间戳：

- VM 状态经 `0xC04` Escape，参数结构在信封偏移 32 处，不在偏移 0；读错位置会恒判不可用，见 `wddm_vm_query_state`。
- VM 状态报"故障"有两种原因，各写一行：Escape 失败（写 nt 与信封 status），或 GPU 内核驱动回的 `state` 不是可用（写 `state` 的值）。每种原因第一次写全文，之后每 1024 次写一行。
- 时间戳取自 `0xC00` TIMESTAMP_INFO 的当前值，每次查询都重新读取，见 `wddm_query_timestamp`。查询失败时返回 0，原因由 `wddm_dev_query` 写出。
- DEV_QUERY 失败的原因行按查询类型分别限次：每类第一次写全文，之后每 1024 次写一行累计次数。时间戳查询会被反复调用，失败持续时不能每次写一行。
- 枚举适配器时，开始行与每个适配器的结论行用信息级（`info`）；汇总行在至少一个适配器交给 Vulkan、OpenGL 或 OpenCL 时用信息级，一个也没有时用错误级（`error`），见 `pan_wddm_kmod_enumerate_adapters`。release 构建的缺省日志级别是 `info`，这几行仍然输出。

### 并发与加锁

- 设备建立与销毁在调用方线程进行；传输上下文归调用方。
- 适配器枚举在 `va_shares_lock` 之外，只读系统状态。

## UMC-KMOD-DEV-BO 分配与 CPU 映射

### 触发条件

上层建 BO、导入 BO、取 CPU 指针或释放 BO 时。

### 流程

建设备的分配（`bo_alloc`），见 `wddm_bo_alloc`：

1. 拒绝 `PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT` 与 0 字节：前者只有 arch≤9 的任务级 tiler 堆用。
2. 填 48 字节私有数据：魔数、版本 2、大小、对齐 0（= 4 KiB）。标志按表换算。
3. `D3DKMTCreateAllocation2`，拿回分配句柄。
4. 登记一条分配日志记录：属主 0，用途按当时的标签（没有标签时报"其它内部"），见 `wddm_bo_report`。

建分配失败时返回空指针，并把原因写进调用方给的 `struct pan_kmod_alloc_failure`（`pan_kmod_alloc_failure.h`）。上层用 `pan_kmod_bo_alloc_why` 取得它，据此选错误码与日志文字，不必解析本模块的日志，也不必靠 `errno`：

| 失败的出口 | 原因 | 附带的数据 | 是否调用了内核 |
|---|---|---|---|
| 带 `PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT`，或 0 字节 | `PAN_KMOD_ALLOC_FAIL_UNSUPPORTED` | 不支持的参数的名称 | 否 |
| 设备分配器分不出 `pan_wddm_kmod_bo` 对象 | `PAN_KMOD_ALLOC_FAIL_HOST_MEMORY` | 对象名 `pan_wddm_kmod_bo` 与要的字节数（248，开发板实测） | 否 |
| `D3DKMTCreateAllocation2` 返回失败，或返回成功但没有给句柄 | `PAN_KMOD_ALLOC_FAIL_OS_STATUS` | 调用名与 NTSTATUS；没有给句柄时 NTSTATUS 是 0 | 是 |
| 通用层取不到分配句柄表的槽（`pan_kmod.c` 的 `pan_kmod_bo_alloc_why`） | `PAN_KMOD_ALLOC_FAIL_HOST_MEMORY` | 对象名 `handle_to_bo array slot` | 是，分配已建成又销毁 |

- 通用层在调后端之前把原因清零，后端只在失败的出口写；成功时原因保持全 0（`PAN_KMOD_ALLOC_FAIL_UNKNOWN`）。
- `pan_kmod_bo_alloc` 仍在，等于不要原因的 `pan_kmod_bo_alloc_why`；gallium 与本模块内部的调用点照旧用它。
- Linux 的 panfrost 与 panthor 后端的 `bo_alloc` 只多了这个出参，不填写，上层看到的是 `PAN_KMOD_ALLOC_FAIL_UNKNOWN`。
- 设备已移除不是这里的一种原因：建分配在设备移除后返回的 NTSTATUS 照实写进原因，上层另用 `pan_kmod_dev_query_removed` 查询，见下文"设备移除之后的非释放调用"。

| BO 标志 | 分配私有数据的位 | 说明 |
|---|---|---|
| `NO_MMAP` | `F_NO_CPU_VISIBLE` | 用户态不会 `Lock2` |
| `GPU_UNCACHED` | `F_UNCACHED` | GPU 侧不缓存；映射时另配保护位 |
| `WB_MMAP` | 忽略 | 缺省 CPU 映射就是 WC |
| 独占 VM | 不置 `F_EXCLUSIVE`，代号填 0 | WDDM 没有 VM 代号，独占没有对应物 |

导入已有分配（`pan_wddm_kmod_bo_import`）：

- 只构造 BO，不再建分配；CPU 映射照样在需要时经 `Lock2`。
- 归属分三态，决定释放时怎么收尾：

| 归属 | 谁建的分配 | 释放时 |
|---|---|---|
| 自建 | 本模块 | 解映射，然后按句柄表销毁分配 |
| 自有导入 | 前端用运行时回调建的分配，再按句柄导进来 | 解映射，然后按运行时资源句柄销毁；没有资源句柄时退回按句柄表 `[SDK: um/d3dumddi.h:4045-4051]` |
| 借来导入 | 运行时替打开方开的分配 | 只解映射，不销毁分配，也不单独释放 GPU 地址 |

借来导入的 BO 为什么立即释放 GPU 地址不行：gallium 的拆除顺序是延迟解绑之后紧跟最后一次放引用，此时 GPU 可能还在访问；地址立即释放后，正在执行的访问会落到未映射的页或别的 BO 上。

- 同一句柄重复导入回同一块 BO，去重与引用计数在 `pan_wddm_bo.c` 里，全程持同一把锁，见 `pan_kmod_bo_import_wddm`。重复导入以第一次的归属为准，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_bo_import`。
- 自有导入可以交还归属：导入成功、随后的 GPU 地址映射失败时，`pan_kmod_bo_disown_wddm` 把只有一次引用的自有导入改为借来，分配由调用方收回，见“设备移除之后的非释放调用”一节里 gallium 导入 BO 映射失败的一段。

释放（`bo_free`）：先解除分配日志的登记，再解 `Lock2` 映射，最后按归属销毁，见 `wddm_bo_free`。销毁分配时不带"假定未使用"标志，VidMm 会等已排队的命令执行完再毁。

CPU 映射，见 `wddm_bo_mmap`、`wddm_bo_drop_cpu_map_locked`：

- 只支持整 BO：带偏移或长度不等于 BO 大小时拒绝，写日志。
- 同一 BO 反复映射返回同一指针：第一次 `Lock2` 得到的指针缓存在 BO 上。
- 映射整段在 BO 的映射锁里：读缓存、让出中先收回、`Lock2`、写缓存。两个线程同时首次映射同一 BO 时只有一个做 `Lock2`，另一个在锁上等，进锁后取缓存里的指针。释放 BO 时的一次 `Unlock2` 与这次 `Lock2` 配平。
- `Unlock2` 失败时写一行原因（BO、分配句柄、大小与 nt），映射照旧当作已解除：第一次写全文，之后每 1024 次写一行累计次数。设备已移除时不写，见下文"设备移除之后的释放"。
- 已让出、未收回的 BO 先收回再映射：收回把 VidMm 的换入分页 fence 并进 VM，`Lock2` 再由 VidMm 换页；这块内容是否已被丢弃，只有 BO 缓存那条路径能分辨。
- 偏移接口不实现，只留一行日志：调用方都采用整 BO 映射，见 `wddm_bo_get_mmap_offset`。
- 没有排队的缓存维护：映射是 WC，后端不报 `WB_MMAP`，`pan_kmod` 不为这些 BO 排队，见上文"CPU 与 GPU 的一致性"与 `wddm_flush_bo_map_syncs`。

### 并发与加锁

- 分配句柄表：导入去重与引用计数在同一把锁里；登记表的锁总在它之内拿，登记表这一侧不回调本模块，不会反向加锁，见 `pan_wddm_bo.c` 的 `pan_kmod_bo_import_wddm` 与 `pan_wddm_kmod_priv.h` 的 `pan_wddm_log_now`。
- BO 的映射锁（`struct pan_wddm_kmod_bo` 的 `map_lock`，非递归）：CPU 映射、丢映射、让出、收回与只改状态的两个标记入口（`pan_wddm_kmod_bo_mark_offered`、`pan_wddm_kmod_bo_mark_reclaimed`）各自整段在锁内执行；缓存的映射指针与让出标志只在锁内改。没有这把锁时有两种错误：让出线程 `Unlock2` 之后、清空缓存之前，映射线程取走已经解除的指针，访问时崩溃；映射线程在丢映射与让出之间重新 `Lock2`，让出时分配仍带着映射，VidMm 回 `0xC000000D`。
- 锁内调用的内核接口都不等 GPU：`Lock2` 只取 CPU 虚拟地址，CPU 访问与 GPU 的同步归用户态驱动自己做 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/allocation-usage-tracking.md:16-23、28]`；让出由内核非阻塞地延后到引用它的工作提交之后 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/offer-and-reclaim-changes.md:15]`；带分页队列的收回是异步的，返回分页栅栏，返回后即可 `Lock2`、不必等这个栅栏 `[参考: 同文件:17、19]`。没有分页队列的旧收回回调（`pfnReclaimAllocationsCb`，回调传输在运行时不给新版回调时才用）返回时内容已经换入，资料没有写它是否等 GPU `[推断]`：换入是 VidMm 的分页工作，不是等应用提交的工作。
- 锁序：VM 同步锁 → 映射锁 → 驻留管理的状态锁。让出与收回在映射锁内把对象标成不驻留，要取状态锁（`wddm_resid_note_not_resident`）；映射锁内不取 VM 同步锁与 `ops_lock`，驻留管理持状态锁或 `ops_lock` 时不调映射、让出与收回。释放 BO 时取映射锁只为满足丢映射函数的前提：引用已经归零，没有别的线程持有这块 BO，不会等待。
- 提交路径（`pan_wddm_kmod_note_offered_ref`）与 BO 缓存取出（`wddm_bo_make_unevictable`）读让出标志不加锁，只作预判；真正的收回进锁后重读。
- 映射锁只保证 kmod 自身的状态一致。调用方在让出之前取得的 CPU 指针在让出之后失效，调用方必须在让出之后清掉自己保存的指针（gallium 的 `bo->ptr.cpu`）；同一块资源上的让出与 CPU 访问由调用方排定先后。运行时对 `OfferResources`、`ReclaimResources` 与 `Map` 之间的串行化有什么规定：无参考。在 `offer-and-reclaim-changes.md`、`allocation-usage-tracking.md` 与 D3D12 头文件中按 `OfferResources`、`ReclaimResources`、`Map`、`thread` 搜过，没有这一条；推断依据：D3D11 的设备函数除建、打开、销毁、计算私有大小与检查几类外都属于即时上下文，同一时刻只有一个线程操作即时上下文 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/changes-from-direct3d-10.md:42]`，让出与映射在 D3D11 一侧因此不会并发；D3D12 一侧没有查到同类约定，同一资源上并发让出与映射按应用自身的竞争处理 `[推断]`。
- BO 的驻留标志由调用方串行访问；让出与收回改驻留标志时持映射锁。

## UMC-KMOD-DEV-SHARE 打开与导出共享资源

### 触发条件

D3D11、D3D12 或交换链建了共享资源，Vulkan 驱动按句柄导入时；或 Vulkan 驱动要建可共享分配、导出 NT 句柄、取得与释放键控互斥时。

### 流程

打开有三个来源，共用同一段"核对 → 导入 → 归属改为打开档"：

| 来源 | 入口 | 说明 |
|---|---|---|
| NT 句柄 | `D3DKMTQueryResourceInfoFromNtHandle` + `D3DKMTOpenResourceFromNtHandle` | 拿回资源句柄、分配句柄、键控互斥句柄与同步对象句柄 |
| 全局共享句柄（KMT） | `D3DKMTQueryResourceInfo` + `D3DKMTOpenResource2` | 打开没有键控互斥与同步对象的出参，这两个句柄恒 0；D3D10 与 D3D9Ex 的共享资源由 `pan_wddm_kmod_bo_import_shared_global_handle` 采用这条 |
| 名字 | `D3DKMTOpenNtHandleFromName`，再按 NT 路径 | 临时取得的 NT 句柄在返回前关闭，成功与失败都关。名字是 Win32 名字，KMT 传输先按本进程的会话号换成对象管理器的完整路径（会话 0 为 `\BaseNamedObjects\<名字>`，会话 n 为 `\Sessions\<n>\BaseNamedObjects\<名字>`，见 `pan_wddm_nt_name.h`）；导出时 `D3DKMTShareObjects` 的名字按同一换法 |

1. 查询运行时的三段私有数据长度与分配个数；`NumAllocations` 必须为 1。
2. 按查询报的长度给三块缓冲，打开资源，核对分配级 `RKG_ALLOC_PRIV2` 与资源级私有数据。
3. 导入成不拥有底层分配的 BO，大小按 4 KiB 取整。键控互斥与同步对象两个句柄交给调用方，归属与 BO 相同：最后一次放 BO 时各关一次；调用方显式要求时另有 `pan_wddm_kmod_bo_close_keyed_mutex`。
4. 最后一次释放关本进程这次的打开句柄；不销毁 D3D 侧的分配。

资源级私有数据的核对有三种口径，由调用方按用途选：

| 口径 | 受理什么 | 使用者 |
|---|---|---|
| `WDDM_SHARED_PRIV_NT_IMPORT` | 有效头部；只收线性、单 mip、单层、单采样 | 交换链、OpenCL 的 NT 导入与 D3D10/D3D9Ex 的全局句柄导入 |
| `WDDM_SHARED_PRIV_D3D_OPEN` | 有效头部；多 mip、多层放行 | D3D 用户态驱动打开 |
| `WDDM_SHARED_PRIV_VK_IMPORT` | 有合格描述块时头部字段一个都不核，只核分配级；头部 56 字节全 0 时同样只核分配级；有有效头部而没有描述块时核行距 256 字节对齐、单采样、线性，多 mip 与多层放行；头部非 0 又无效时拒绝 | Vulkan 按任意句柄导入 |

Vulkan 的导入档把来源判定交给调用方：kmod 不包含 Vulkan 头，也不判句柄类型；它只交回头部是否有效、资源级私有数据全文、分配级私有数据与两个句柄。

### 按全局共享句柄打开

D3D10 的 `D3D10_RESOURCE_MISC_SHARED`（0x2）与 D3D9Ex 的 `pSharedHandle` 给出的是旧式全局共享句柄；D3D10 没有 NT 句柄标志，D3D9Ex 只有这一种句柄。这条路由 `pan_wddm_kmod_bo_import_shared_global_handle` 打开，入口参数是 32 位的 `uint32_t`。判决次序（先便宜的先判）：

1. 句柄为 0：拒绝，写句柄值。
2. 传输表缺 `query_resource_info` 或 `open_resource2`：拒绝并写"传输不支持"的原因。回调传输不实现这两项：D3D 用户态驱动由运行时打开共享资源，不经这条路。
3. `D3DKMTQueryResourceInfo` 用 `hDevice` 与 `hGlobalShare` 取三段长度与分配个数；调用失败写调用名、句柄与 `NTSTATUS`。
4. 分配个数不是 1，或三段长度越界（资源级 56..4096、总缓冲 48..4096、运行时私有数据 0..65536）：拒绝，写字段与取值。
5. 按 Query 报的长度分配三块缓冲，`D3DKMTOpenResource2` 打开（结构 `D3DKMT_OPENRESOURCE`）；失败写调用名、句柄、`NTSTATUS` 与全部入参出参。
6. 核对两级私有数据（`wddm_shared_priv_check`，NT 导入档：线性、单 mip、单层、单采样、行距 256 字节对齐）；任何一项不过就关掉这次打开，不销毁 D3D 侧的分配。
7. 导入成不拥有底层分配的 BO，大小按 4 KiB 取整。最后一次释放关本进程这次打开的资源句柄。交回的表面描述与 NT 句柄一路同形，`bind_flags` 取 `RKG_SURF_PRIV.BindFlags`。

与 NT 句柄一路的差别：

| 项 | NT 句柄一路 | 全局共享句柄一路 |
|---|---|---|
| 查询与打开 | `D3DKMTQueryResourceInfoFromNtHandle`、`D3DKMTOpenResourceFromNtHandle` | `D3DKMTQueryResourceInfo`、`D3DKMTOpenResource2` |
| 句柄 | 进程句柄（`HANDLE`），按名字临时取得的那只在返回前 `CloseHandle` | 32 位的 `D3DKMT_HANDLE`，不是进程句柄，任何路径都不 `CloseHandle` |
| 调用方的前置核对 | 无 | 把 D3D10、D3D9Ex 接口给出的 `HANDLE` 截成 32 位；截断前高 32 位不为 0 时由调用方拒绝 |
| 键控互斥与同步对象 | 打开另外回两个句柄，记在 BO 上、最后一次放时关 | 打开没有这两个出参（`D3DKMT_OPENRESOURCE` 里没有这两个字段），BO 上两项恒 0、释放时跳过 |

选 `D3DKMTOpenResource2` 而不是 `D3DKMTOpenResource`：两个入口都填 `D3DKMT_OPENRESOURCE`，分配信息数组的两种版本放在同一个联合体里 [SDK: shared/d3dkmthk.h:1642-1652]。NT 句柄一路填的是 `pOpenAllocationInfo2`（`D3DDDI_OPENALLOCATIONINFO2`），本路取同一个版本；SDK 头把 `pOpenAllocationInfo2` 与 `D3DKMTOpenResource2` 都标为 `_ADVSCH_`，两者配对。`D3DKMTOpenResource2` 的文档页写它保留、`pOpenAllocationInfo2` 保留，`D3DKMT_OPENRESOURCE` 的文档页也只描述 `pOpenAllocationInfo`；本路以 SDK 头的联合体与 `_ADVSCH_` 标注为准，取与 NT 句柄一路相同的分配信息版本。

日志：拒绝行写句柄、调用名、`NTSTATUS` 或字段与取值；打开失败行与成功行按时序各写一行（首个、第 10 个与之后每 100 个），成功行形如 `OpenResource2: imported <宽>x<高> pitch <行距> size <字节> format <DXGI 格式> (global=0x<h>, hResource=0x<h> hAllocation=0x<h>, runtime=<n> resource=<n> total=<n> of <n> bytes) (<次数> times)`。

两路共用的部分：三块缓冲的分配与释放（`wddm_shared_priv_bufs_alloc`、`wddm_shared_priv_bufs_free`）、失败收尾（`wddm_shared_open_err`：关键控互斥与同步对象、关这次打开、放缓冲）、两级私有数据的核对（`wddm_shared_priv_check`）与导入（`wddm_shared_import_tail`）。NT 句柄一路的行为与日志文字不因这次抽函数而变。

### 导出

建可共享分配用 `pan_wddm_kmod_bo_alloc_shared`：在现有建分配上加 `CreateResource` 与 `CreateShared`，要出 NT 句柄时另加 `NtSecuritySharing`（标志 0x43／0x3）。资源级私有数据由调用方给出，长度必须在 56..4096 之间。分配级私有数据、BO 标志与大小与不共享的建法逐字节相同。归属为按资源销毁：最后一次放 BO 时按 `hResource` 销毁分配。KMT 建法的全局共享句柄由内核回填。

导出 NT 句柄用 `pan_wddm_kmod_bo_share_nt`：`D3DKMTShareObjects` 一个对象，名字与安全描述符填进必填的 `OBJECT_ATTRIBUTES`，访问位为 0 时取 `GENERIC_ALL`。不是按 `CreateResource | CreateShared | NtSecuritySharing` 建的 BO 拒收。

### 键控互斥

取得用 `pan_wddm_kmod_keyed_mutex_acquire`，释放用 `pan_wddm_kmod_keyed_mutex_release`。超时按毫秒换算成 NT 的相对时间（以 100 ns 为单位并取负值），`UINT32_MAX` 传空指针表示无限。返回值：0、`-ETIMEDOUT`（`STATUS_TIMEOUT`）、`-ENODEV`（设备移除）、-1（其余，写原因：句柄、键、返回码）。

取得另有一个返回值 `-EOWNERDEAD`：`D3DKMTAcquireKeyedMutex2` 回遗弃一段的状态 0x80～0xBF（前一个持有方没有释放就退出）时，按没有取得处理，不写 `*out_fence`，第一次写一行原因（句柄、键、状态、内核交回的 `FenceValue`）。原因：遗弃之后内核交回的 `FenceValue` 恒为 0，不是同步对象的当前值，之后每次取得都回遗弃状态，任一句柄都能同时取得，互斥已不成立。调用方不为这一把排等待、不发信号、不调释放；Vulkan 驱动把它按取得失败处理，提交返回 `VK_ERROR_UNKNOWN`，并写一行原因要求应用重建共享资源与键控互斥（见 `panvk_keyed_mutex.c` 文件头"失败的收尾"）。释放遇到遗弃一段的状态时互斥已经释放，返回该状态的原值（正数），由调用方写警告。状态的归类见 `pan_wddm_keyed_mutex_status.h`。

两个原语只走 KMT 传输：回调传输没有键控互斥的入口，调用时写原因拒绝。

见 `pan_wddm_bo.c` 的 `pan_wddm_kmod_bo_import_shared`、`pan_wddm_kmod_bo_import_shared_nt_handle`、`pan_wddm_kmod_bo_import_shared_global_handle`、`pan_wddm_kmod_bo_alloc_shared`、`pan_wddm_kmod_bo_share_nt`、`pan_wddm_kmod_keyed_mutex_acquire`、`pan_wddm_kmod_keyed_mutex_release`、`wddm_shared_priv_check`、`wddm_shared_alloc_priv`、`wddm_shared_import_tail`、`wddm_shared_priv_bufs_alloc`、`wddm_shared_open_err`、`wddm_close_opened_resource`、`wddm_close_shared_sync`。字段核对表、日志与开发板实测见 [README › 按 NT 句柄打开 D3D11 共享纹理被系统拒绝](README.md#按%20NT%20句柄打开%20D3D11%20共享纹理被系统拒绝)。

本微模块不按约 500 行的上限再拆：它是一条 Query → Open → 核对 → 释放的完整状态机，打开与导出共用同一组句柄与缓冲，拆开就要把句柄和缓冲跨节传递，核对失败与最后一次释放的清理顺序也会分成两处。

### 并发与加锁

- 打开与关闭在调用方线程进行；拒绝日志的计数不加锁，多线程下偶有偏差，不影响判读。
- 按分配句柄查找 BO 与登记新 BO 在同一次 `handle_to_bo` 锁内完成（`pan_kmod_bo_import_wddm_opened`）。同一进程的两个线程同时打开同一共享资源时，两次打开得到同一个分配句柄：先登记的一方建 BO，并在锁内写上打开档的归属与资源、键控互斥、同步对象三个句柄；另一方取得同一个 BO（引用加一），只关掉自己多出的那次打开。没有这条规则时，后一方会把归属与句柄写到已登记的 BO 上，最后一次释放关掉的是两次打开中的一次，另一次泄漏或被提前关闭。
- 自建的可共享分配建成后同样在锁内登记，之后按句柄导入同一分配取得同一个 BO。登记表扩不开，或这个句柄已被别的 BO 占用时，放掉刚建的分配并返回失败，写一行原因。

## UMC-KMOD-DEV-VM VM 与 GPU 地址

### 触发条件

上层建 VM、映射或解除映射、查询 VM 状态时。

### 流程

VM 对象只装一条分页队列，地址空间本身归系统，见 `wddm_vm_create`、`wddm_vm_destroy`。映射分两个 VM 操作，见 `wddm_vm_bind`、`wddm_vm_map`、`wddm_vm_resv_unmap`：

| 操作 | 做什么 | 说明 |
|---|---|---|
| MAP | 记下这块 BO 映在哪个 VM；按请求地址或让 VidMm 选址；首次映射时驻留 | 选址与指定地址的规则见 [dxgkrnl 的用户态 GPU 地址与 CPU 映射](../../../external/dxgkrnl/paging-segments.md#用户态的%20GPU%20地址与%20CPU%20映射)。显式地址要求返回地址等于请求地址，不等按失败处理 |
| UNMAP | 立即模式调 `FreeGpuVirtualAddress`；延迟模式不调内核 | 延迟解绑把地址交给随后的分配销毁一起回收，依据是系统的 VA 归属规则，见同一节。设备已移除时失败按已解除处理，见下文"设备移除之后的释放" |
| 其它模式 | 拒绝 | 只支持立即与延迟两种 |

- 映射的保护位：写恒开；可执行的 BO 才给取指，其余给不可执行；不缓存与只读按 BO 标志另配驱动保护位，见 `wddm_map_driver_protection`。
- 让 VidMm 选址只在请求地址是自动值时发生，返回地址回填给调用方；显式地址优先，因为 Vulkan 计算路径的映射地址全部来自驱动自己的地址池，环形缓冲还要同一块分配映两段连续地址。选址的两种形态见 [dxgkrnl 的用户态 GPU 地址与 CPU 映射](../../../external/dxgkrnl/paging-segments.md#用户态的%20GPU%20地址与%20CPU%20映射)。
- 驻留每块 BO 只做一次，让出与收回之后重新置为未驻留，下次映射再驻留一次，见 `wddm_bo_map`。导入的共享分配被驻留管理逐出之后，下一次提交引用或视频映射钉住时重新驻留，见 [导入共享分配的驻留管理](#umc-kmod-dev-resid-导入共享分配的驻留管理)。
- 稀疏页表更新（`D3DKMTUpdateGpuVirtualAddress`）只建映射，不驻留分配：WDK 写明提交更新与映射时分配都不必驻留（`D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION_TYPE` 的 MAP 一项），GPU 访问之前分配仍须驻留。页表更新在排入第一个分块之前，对每个 MAP 与 MAP_PROTECT 项引用的 BO 做与 `wddm_bo_map` 相同的首次驻留（已驻留与驻留归运行时的 BO 不再驻留），分页 fence 取最大值记到 VM 上，见下一节。驻留失败时一个分块都不排，返回失败并写一行原因（操作序号、分配句柄、大小、`NTSTATUS`）。
- 映射项的 BO 内偏移（`pan_kmod_vm_op.map.bo_offset`）是 64 位无符号数。Windows 的 `off_t` 只有 32 位，用它时 2 GiB 及以上的偏移会变成负数。

### 分页 fence

- MAP 与驻留各回一个分页 fence 值，本模块取这批操作的最大值，单调记到 VM 上（比较交换，无锁），见 `wddm_vm_record_paging_fence`。
- 映射时 CPU 不等：GPU 忙或挂死时，分页包排在未完成的批后面，CPU 会拖到批结束或复位。
- 提交路径查这个点，把它并进 GPU 侧等待；查询接口同时给出分页 fence 的三件套与点值，点在 CPU 这边已判过就不再等，见 `pan_wddm_kmod_vm_paging_point`。等待语义归[同步](../sync/README.md)，接线在提交路径。
- 收回的分页 fence 并进同一个值：收回后 VidMm 要在分页队列上换入，换入完成前不能用这块 BO。

### 并发与加锁

| 对象 | 规则 | 依据 |
|---|---|---|
| 待同步的分页点 | 不加锁，比较交换取最大值；映射可从多线程进 | `wddm_vm_record_paging_fence` |
| VM 时间线 | 非递归锁，只在有活动跟踪标志的 VM 上建。取 fence 快照要拿锁，锁区间里不要调快照 | `pan_wddm_kmod.c` 的 `wddm_vm_sync_fence_ensure`、`pan_wddm_kmod_vm_sync_snapshot` |
| 预留验证状态 | 未验证时在预留锁里映射；已验证与未预留不加锁 | `wddm_vm_map` |

### 设备移除之后的释放

整卡复位或停掉设备之后，这个设备句柄上的内核调用返回 `0xC00002B6`（`STATUS_DEVICE_REMOVED`）。第一次返回这个码时设备被标成已移除，此后不清除，见 `pan_wddm_kmod_note_nt`。应用此时仍会释放资源、销毁设备，这些调用同样失败。

规则：设备已移除时，释放类调用的失败按"已完成"处理，不向上层报告失败。

- 原因：设备的地址空间、分配与上下文已随设备作废，没有可释放的东西。上层对解除映射的返回值断言（`panvk_priv_bo.c`、`panvk_device_memory.c`、`panvk_buffer.c`、`panvk_image.c`、`panvk_sparse.c`、`panvk_vX_gpu_queue.c`、gallium 的 `pan_bo.c`），返回失败时进程断言退出，应用收不到 `VK_ERROR_DEVICE_LOST`。上游的断言保留，语义由本后端保证。
- "设备已移除"的判定：这次调用返回 `0xC00002B6`，或设备此前已被标成移除。系统不保证移除后每个入口都返回 `0xC00002B6`；已移除的设备上任何失败码都按移除处理，见 `pan_wddm_kmod_priv.h` 的 `pan_wddm_kmod_nt_on_removed`。
- 设备没有移除时规则不变：失败照旧上报，例如解除映射返回 `0xC000000D` 时 `wddm_vm_bind` 返回 −1。
- 判定与日志只有一份，见 `pan_wddm_kmod_removed_release`。

| 调用 | 设备已移除时 | 函数 |
|---|---|---|
| UNMAP，落在预留区里（`NoAccess` 重新映射） | 返回 0 | `wddm_vm_resv_unmap`、`wddm_vm_bind` |
| UNMAP，不在预留区里（`FreeGpuVirtualAddress`） | 返回 0 | `wddm_vm_bind` |
| 销毁分配，关闭按 NT 句柄打开的资源 | 不写失败行；这两个函数本来就没有返回值 | `wddm_bo_free`、`wddm_close_opened_resource` |
| 放掉只有 GPU 地址的分配的地址段 | 不写失败行 | `wddm_bo_free` |
| 销毁分页队列 | 不写失败行 | `wddm_vm_destroy`、`wddm_vm_create` 的失败路径 |
| 销毁组的上下文 | 不写失败行 | `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_destroy` |

不属于这条规则的调用：

- 解除 CPU 映射（`Unlock2`）没有返回值可报：失败时映射照旧当作已解除，设备没有移除时写一行原因，已移除时不写，见 `wddm_bo_drop_cpu_map_locked`；`pan_kmod_bo_munmap` 在本后端恒返回 0。
- 最后一个 VM 销毁时放掉整窗或整段预留：失败照旧写一行并带返回码。预留按进程与适配器记，不属于某一个设备；开发板上还没有测过设备移除后这次释放返回什么，日志保留原样用于判读。
- 销毁同步对象、拆硬件队列、销毁 tiler 堆、视频 32 位映射的解映射：这些入口的失败只写限次的日志或由调用方忽略，上层不断言。
- 映射、建分配、驻留、`Lock2` 不是释放：设备移除后照旧返回失败，由上层按设备丢失处理，见下文"设备移除之后的非释放调用"。

### 设备移除之后的非释放调用

建分配、导入、映射、CPU 映射在设备移除后返回失败，返回值与其它失败相同（空指针、−1、`MAP_FAILED`）。上层在一次失败之后用通用层的查询入口分辨两种情形：

| 入口 | 位置 | 行为 |
|---|---|---|
| `pan_kmod_dev_query_removed(dev)` | `pan_kmod.h` | 调后端的 `dev_query_removed`；后端没有这个入口或 `dev` 为空时返回假 |
| `pan_kmod_ops.dev_query_removed` | `pan_kmod.h` | 可选。本后端填 `pan_wddm_kmod_dev_probe_removed` |
| `pan_wddm_kmod_dev_probe_removed(dev)` | `pan_wddm_kmod_util.c` | 设备已标成移除时只读标志；没有标成移除时发一次只读的 `0xC04` Escape（VM 状态查询），它返回 `0xC00002B6` 就把设备标成移除。返回查询之后的标志 |
| `pan_wddm_kmod_dev_is_removed(dev)` | `pan_wddm_kmod_util.c` | 只读标志，不进内核 |

- 查询入口主动查询一次内核而不只读标志的原因：系统不保证移除后每个入口都返回 `0xC00002B6`；失败的那次调用返回别的码时，标志还没有置位。
- 查询入口只在一次调用失败之后使用，不放在每次调用都经过的路径上：设备没有移除时它多发一次 Escape。
- 一旦返回真，此后恒为真。
- Linux 的 panfrost 与 panthor 后端不提供这个入口，查询恒为假：DRM 设备没有"已移除"这个不可恢复的状态可查，GPU 复位后的失效由组状态与 VM 状态（`pan_kmod_vm_query_state`）报告。

上层的用法：

| 上层 | 设备已移除时 | 位置 |
|---|---|---|
| Vulkan 驱动 | 把逻辑设备标成丢失，返回 `VK_ERROR_DEVICE_LOST`；没有移除时返回原错误码 | `src/panfrost/vulkan/panvk_device.h` 的 `panvk_kmod_error`、`panvk_kmod_errorf`，见 [Vulkan 设备丢失](../../../vulkan/commands/device-lost/README.md) |
| gallium 导入 BO（fd 与 WDDM 分配句柄两条路共用） | 映射失败时导入返回空指针，不断言；原因行带 `device_removed=<0 或 1>` | `src/gallium/drivers/panfrost/pan_bo.c` 的 `panfrost_bo_attach_imported` |
| gallium 建 CSF 上下文 | 初始化批的完成点等待失败时建上下文失败，不断言 | `src/gallium/drivers/panfrost/pan_csf.c` 的 `csf_init_context` |
| gallium 组故障后的检查 | VM 状态不可用且设备已移除时，上报复位状态 `kernel-device-removed`，不重建上下文，不断言 | `pan_csf.c` 的 `csf_check_ctx_state_and_reinit` |

gallium 导入 BO 的映射失败时，导入整体按失败处理，分配交还调用方：`panfrost_bo_attach_imported` 先调 `pan_kmod_bo_disown_wddm`，再放掉这次导入取得的 kmod 引用。`pan_kmod_bo_disown_wddm` 在 `handle_to_bo.lock` 下核引用数，只在这次导入是唯一引用、且是自有导入时把归属改为借来，最后一次放就不再销毁分配；D3D 前端的建资源失败路径随后显式销毁自己建的分配，同一分配只销毁一次。同一句柄的重复导入命中时（分配在别处仍在用）归属不改，放引用只减计数。按 NT 句柄打开的导入不改，仍关本次打开。

gallium 导入 BO 的原因行，第 1、10 次与 100 的倍数次写出：

```
MESA: error: panfrost: BO import failed, the imported BO cannot be mapped into the GPU VM (object=imported BO handle=0x<分配句柄> size=<字节> vm_bind ret=<返回值> device_removed=<0 或 1>) (<次数> times)
MESA: error: csf_init_context: init batch fence wait failed (ret=<返回值> device_removed=<0 或 1>), context not created
```

设备移除不改变本进程的预留方式：

- 整窗里第一次映射失败时，设备已移除就不放掉窗口，也不把本适配器记成退回 `[1 GiB, 4 GiB)`，见 `wddm_vm_map`。这次失败不说明预留里不能映射。失败码是 `STATUS_NO_MEMORY` 或 `STATUS_GRAPHICS_NO_VIDEO_MEMORY` 时按同一规则处理。
- 建 VM 时 4 GiB 以上的预留失败，设备已移除就让建 VM 失败，不进退路，见 `wddm_va_share_take_window`。
- 两处记成退回之后，本进程在这个适配器上此后新建的逻辑设备都只有 `[1 GiB, 4 GiB)` 里的堆。

日志。每个设备每种调用第一次写一行，之后只计数；设备销毁时写总数：

```
MESA: info: pan_wddm_kmod: device removed, <种类> treated as done (<对象>=0x<地址或句柄>, size=0x<字节>, nt=0x<NTSTATUS>): nothing is left to release on a removed device; later ones on this device are only counted
MESA: info: pan_wddm_kmod: removed device destroyed: first STATUS_DEVICE_REMOVED from <调用名>, <次数> call(s) returned it; releases treated as done: unmap=<次数> va=<次数> allocation=<次数> paging_queue=<次数> context=<次数>
MESA: error: pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress [0x<起点>, 0x<终点>) failed on a removed device (nt=0x<NTSTATUS>); the VM is not created and the reservation scheme of this process stays unchanged
```

`<种类>` 是 `unmap`、`GPU VA release`、`allocation destroy`、`paging queue destroy`、`context destroy` 之一；`<对象>` 在前两种是 `GPU VA`，其余是 `handle`。

开发板实测：整卡复位后仍在运行的一致性测试进程里，`Unlock2` 返回 `0xC00002B6`，随后解除预留区 `[0x102000000, 0x200000000)` 里的 `[0x1FFF0D000, +0x10000)` 时 `NoAccess` 重新映射返回 `0xC00002B6`。

### 设备进入错误态

系统把一个设备置成错误态之后，这个设备上的提交返回 `0xC01E0200`（`STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`），它的上下文不再被调度 `[SDK: shared/ntstatus.h:17574-17580]`，各上下文的监视栅栏读到饱和值。设备句柄仍然有效，别的调用不一定返回失败。只有重建设备才能继续。

规则：本设备的任一内核调用返回 `0xC01E0200` 时，把设备标成错误态，此后不清除，见 `pan_wddm_kmod_note_nt`。

| 项目 | 设备已移除（`0xC00002B6`） | 设备在错误态（`0xC01E0200`） |
|---|---|---|
| `pan_wddm_kmod_dev_is_removed`、`pan_wddm_kmod_dev_probe_removed` | 真 | 真。探测不再发 Escape |
| 要阻塞的 CPU 等待 | 不进内核，返回 `-ENODEV` | 相同 |
| 提交的返回值 | `-ENODEV` | `-ENODEV`，见 `pan_wddm_kmod_submit.c` 的 `submit_nt_code` |
| 释放类调用的失败 | 按已完成处理 | 不变，照旧上报：没有证据表明错误态下释放会失败，见 `pan_wddm_kmod_nt_on_removed` |
| 预留方式 | 不因失败改变 | 不变，按没有移除处理 |

- 标成错误态的原因：不标时上层分辨不出设备已经不可用。BO 缓存对每个忙的块等满 1 秒才新建，要阻塞的栅栏等待逐次进内核，上下文尝试重建。开发板实测：设备进入错误态之后，同一进程的 BO 缓存等待每次都在 1000 ms 后超时。
- 只凭栅栏读到饱和值不标：饱和值写在被复位的上下文的栅栏上，单个上下文被复位时设备仍然可用。
- 上层的处理与设备移除相同：gallium 不等缓存、不重建上下文，前端按设备丢失上报这一次失败。

日志，每个设备只写第一次；设备销毁时再写一行：

```
MESA: error: pan_wddm_kmod: <调用名> returned STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE (0xC01E0200): the system put this device in the error state, none of its contexts runs again; device treated as lost (live allocations made by this device: <块数>, <字节> bytes); CPU waits on it stop with -ENODEV and later calls with this code are not logged again
MESA: info: pan_wddm_kmod: device in the error state destroyed: first STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE from <调用名>; live allocations made by this device: <块数>, <字节> bytes
```

### 用量计数与分配失败的日志

每个设备记两个数：用 `bo_alloc` 建出、还没有销毁的分配的块数与字节数，见 `wddm_bo_alloc`、`wddm_bo_free`。导入的分配不计。`pan_wddm_kmod_dev_mem_usage` 取这两个数。

建分配、映射、驻留失败的三行都写申请的对象、大小与这两个数；驻留失败另写系统给出的 `NumBytesToTrim`（预算不足时要让出的字节数 `[SDK: shared/d3dukmdt.h:1487]`）。行的原文见 [reference.md](reference.md#日志行)。gallium 一侧在缓存取不出、新建也失败时另写一行，见 [panfrost Windows 后端](../../../d3d-umd/gallium/panfrost-win/README.md)。

## UMC-KMOD-DEV-RESV GPU 地址预留

### 触发条件

不带 `AUTO_VA` 的 VM（Vulkan 逻辑设备）建立时。

### 流程

1. 找同进程、同适配器（LUID）的地址池，没有就建一份。
2. 池正常时先复用本池放回的整窗；没有就开一个新窗：从 4 GiB 起按 4 GiB 的步长逐个给出 `BaseAddress` 向 VidMm 预留，取第一个成功的窗，本池已持有的窗不试。本 VM 的堆是 [窗起点 + 32 MiB, 窗起点 + 4 GiB)。窗口表记实际预留到的起点，释放与解除映射都按它。
   - 选址次序的依据：给了 `BaseAddress` 时 VidMm 只用这一段，与已有区间相交即失败；`BaseAddress` 为 0 时 VidMm 在 `MinimumAddress`～`MaximumAddress` 里自选，只保证整段落在范围内，不承诺对齐（[参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_reservegpuvirtualaddresscb.md 的 Remarks]）。整窗必须 4 GiB 对齐，VidMm 自选的起点不保证满足这一条，因此不交给 VidMm 选址。
   - 同一进程的地址空间里还有本池看不见的预留：另一个用户态驱动（D3D12 用户态驱动的内部逻辑设备与 Vulkan 驱动各在自己的 DLL 里，各有一张池表），或同一驱动里记账键不同的另一份池（回调传输按运行时适配器句柄分池，同一进程的两个 D3D12 设备是两份池）。它们都从 4 GiB 起开窗。某一窗回 `0xC0000001`（区间不空闲）就试下一窗，直到 512 GiB 为止（127 窗）。开发板实测：按 `BaseAddress` 预留一段已被预留的区间，KMT 传输回 `0xC0000001`，回调传输回 `E_FAIL`，传输层折成 `0xC0000001`。
   - 其余失败码不说明换一窗就能成功，按第 3 步退回；设备已移除时建 VM 失败，不试下一窗，也不退回。
3. 4 GiB 以上的预留失败（127 窗都不空闲，或回了别的失败码）时退回 [1 GiB, 4 GiB) 整段预留，按定值 2.5 GiB 与余量的一半切子区间。整段分完之后（余量为 0，也没有 VM 销毁时放回的子区间），此后每一次建 VM 都失败，不重新预留这一段，也不建没有子区间的 VM：没有子区间的 VM 的堆是整段 [1 GiB, 4 GiB)，会与已分给其他逻辑设备的子区间重叠，显式地址映射会互相覆盖。有 VM 销毁、放回子区间后，下一个逻辑设备复用这一段。
4. 第一次显式映射失败且没有别的 VM 在用，放掉预留并按原参数重试一次，本进程本适配器此后采用退路。失败码是设备移除、`STATUS_NO_MEMORY` 或 `STATUS_GRAPHICS_NO_VIDEO_MEMORY` 时不放掉，预留仍待验证，失败仍然上报。
5. 最后一个 VM 销毁时按预留起点整段放掉。

见 `wddm_vm_share_join`、`wddm_va_share_take_window`、`wddm_va_share_grant_alloc`、`wddm_va_share_grant_return`、`wddm_va_share_drop_windows`、`wddm_va_fallback_*`、`pan_wddm_kmod_vm_explicit_va_range`。窗口大小、退路、NoAccess 解除与放回的逐条规则见 [README › 同进程的 D3D11 设备映射进 Vulkan 的地址堆](README.md#同进程的%20D3D11%20设备映射进%20Vulkan%20的地址堆)与 [README › 退出时释放显存被拒](README.md#退出时释放显存被拒：预留区里的映射不能%20Free)。

### 并发与加锁

- 地址池链表由 `va_shares_lock` 保护；每个池的分窗与切分由池自己的锁保护。两把锁都要时先拿链表锁、再拿池的锁。
- 最后一个 VM 销毁时两把锁都拿着：引用归零、放掉预留与从链表摘除在同一段里做完，再释放这份池。建 VM 的一侧在链表锁里查找并加入池，因此查不到一份正在释放的池。归零与摘除之间放开过锁时，另一个线程建的 VM 会加入随即被释放的池，之后它的映射与销毁读写已释放的内存。
- 预留验证状态用原子变量读写，未验证时才进锁。

## UMC-KMOD-DEV-EVICT 显存让出与收回

### 触发条件

BO 缓存放入 BO 时按阈值让出，取出时收回；提交路径引用已让出的 BO 时拒绝。

### 流程

- 让出：BO 不小于 `PAN_WDDM_OFFER_MIN_BYTES` 时交给 VidMm，记一次让出；阈值以下跳过并计数，见 `pan_wddm_kmod_bo_offer`、`pan_wddm_kmod_offer_min_bytes`。
- 收回：从 VidMm 取回，内容被丢弃时区分 `DISCARDED` 与 `NOT_COMMITTED`，见 `pan_wddm_kmod_bo_reclaim`。
- 映射已让出的 BO 先收回再映射；提交引用已让出的 BO 直接拒绝，见 `pan_wddm_kmod_bo_offer` 与 `pan_wddm_kmod_group_submit`。
- 阈值与计数器的对外口径见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)。

### 收回与等待的规则

| 情形 | 规则 | 依据 |
|---|---|---|
| 收回返回 `STATUS_PENDING` | 收回已受理，逐分配结果与分页栅栏值有效。分页栅栏值并进这块 BO 所在 VM 的待同步分页点，BO 不再算已让出 | `pan_wddm_kmod_bo_reclaim` |
| 收回返回 0 | 出参里的分页栅栏值不是内核写的，不记成分页点 | `pan_wddm_kmod_bo_reclaim` |
| 提交引用收回过的 BO | 提交之前在 GPU 上等 VM 的待同步分页点；点已过时不等 | `pan_wddm_kmod_vm_paging_point`，调用点在 `pan_csf.c` 的 `csf_submit_batch` |
| CPU 映射收回过的 BO | 不等分页栅栏：系统只要求在向 GPU 提交引用这些分配的工作之前同步 `[SDK: shared/d3dkmthk.h:4799-4800]` | `wddm_bo_mmap` |
| 结果是 `DISCARDED` 或 `NOT_COMMITTED` | 内容无效，BO 仍然可用。BO 缓存取出的块按新分配使用，不读旧内容 | `wddm_bo_make_unevictable` |
| 收回失败 | BO 保持已让出，BO 缓存释放这块 BO | `wddm_bo_make_unevictable` |

收回之后的重新驻留由 VidMm 在分页队列上延迟执行，本模块只取得分页栅栏值，没有返回码可查。驻留不成时系统有两种报告方式：带返回码失败，或把设备置成错误态 `[SDK: shared/d3dukmdt.h:1466-1468]`。本模块的 `D3DKMTMakeResident` 不带 `MustSucceed`，失败时取得返回码；收回之后的重新驻留没有调用方，失败时只能是后一种 `[推断]`。

开发板实测，OpenCL 一致性测试对两幅 16383×16384 的 RGBA8 图像运行一个拷贝内核再读回：

| 步骤 | 取值 |
|---|---|
| 图像申请 | 两块 1073741824 字节的分配收回返回 `STATUS_PENDING`，结果都是 `DISCARDED`。把 BO 缓存的大小上限设成 0 再运行，这两行同样出现 |
| 分页 | 两幅图像映射进 GPU 地址空间的分页操作全部执行完，没有被拒绝的记录 |
| 内核派发 | 本上下文点 393 的提交成功并开始执行。这个提交在 GPU 上 2.2 s 没有完成，系统的超时检测复位节点，终止这个组 |
| 读回输出图像 | 上下文栅栏读到 `UINT64_MAX`，CPU 等待返回 `-ENODEV`，映射返回空指针。这时没有调用返回过 `STATUS_DEVICE_REMOVED` |
| 之后的提交 | `D3DKMTSubmitCommand` 返回 `0xC01E0200`，同一设备上别的上下文的栅栏也不再到点，进程里此后的工作全部失败 |

- 设备进入错误态的原因是系统的超时检测，不是收回之后的重新驻留：把 BO 缓存的大小上限设成 0 再运行时现象相同，分页操作没有失败，节点复位发生在提交之后 2.2 s。
- 等待返回 `-ENODEV` 的原因是栅栏的读数为饱和值，不是分页栅栏没有到点：`pan_wddm_fence_wait_from_cpu` 只在读到饱和值、设备已标成丢失或内核返回设备丢失的状态码时返回 `-ENODEV`。
- 节点被复位的条件与提交方的处理见 [panfrost 计算能力的设计](../../../compute/rusticl-win/panfrost-caps/design.md) 的"超大派发的分段提交"一节：rusticl 把线程数超过上限的派发切成多个提交。

与这次现象无关、仍然保留的一条规则：

- 超过上限的块不进 BO 缓存，引用归零时直接销毁，下一次申请走新建。新建的每一步（建分配、映射、驻留）都有返回码，失败只是这一次分配失败；留在缓存里的大块占着显存，被让出并丢弃后内容也不能复用。上限缺省 256 MiB，等于 GPU 内核驱动报告的光圈段提交额度；判定是 `pan_bo.h` 的 `panfrost_bo_cache_put_action`，开关与日志见 [panfrost Windows 后端](../../../d3d-umd/gallium/panfrost-win/README.md)。
- 上限以内的块照旧让出与收回。

### 并发与加锁

- 计数器与拒绝日志计数不加锁，多线程下偶有偏差，不影响判读，见 `wddm_log_now`。
- 让出、收回与 CPU 映射在 BO 的映射锁里串行，规则与锁序见上文"分配与 CPU 映射"的"并发与加锁"。
- 已让出又被引用的 BO：线程本地只记一个，后写的覆盖先写的；只影响本线程的下一次提交，见 `pan_wddm_kmod_note_offered_ref`。

## UMC-KMOD-DEV-RESID 导入共享分配的驻留管理

### 触发条件

导入的共享分配（另一进程建、本进程打开的分配，例如桌面合成器打开的应用交换链缓冲）被本进程的提交引用、视频映射钉住，或运行时要求修剪驻留集时。

### 流程

受管对象只有导入的共享分配。注册点有两处：非自有导入（`pan_wddm_kmod_bo_import` 的 `owned=false`，即另一进程建、本进程打开的那一类）与自有导入改为借来（`pan_wddm_kmod_bo_disown`）。本进程自建的分配不进驻留管理：panfrost 一批的 BO 集合（`batch->bos`、命令池与命令流块池）不覆盖 GPU 触及的全部分配，而本进程自建的分配已经有 BO 缓存的让出与收回管理。

每个受管对象记最近一次被提交引用时的 VM 时间线点（本批的实际信号点）、时刻、周期修剪序号与大小，并记是否被视频映射钉住、是否在驻留名单上、是否有驻留动作在锁外进行、是否只能放在光圈段（认法见下文）；设备级记周期修剪序号、最近一次周期修剪时的已完成点与缓存的预算样本。记账与 LRU 在 `pan_wddm_kmod_resid.c`（`struct pan_wddm_resid`、`pan_wddm_resid_entry`）；判定写成静态内联纯函数，由电脑单测逐值核对。

| 入口 | 位置 | 做什么 |
|---|---|---|
| 提交路径 | `pan_csf.c` 的 `csf_submit_batch`：取到本批实际信号点之后在 VM 同步锁内记引用并落实重新驻留，老化在 `csf_wddm_submit_finish` 解锁之后 | VM 锁内对本批每块 BO 调 `pan_wddm_kmod_note_resid_ref`，只更新记录点（本批的信号点）并标 `resident_pending`，不调内核；随后仍在 VM 锁内调 `pan_wddm_kmod_resid_resolve_ref` 对标记的对象做 `MakeResident`，分页栅栏值并进该 BO 所在 VM 的分页点（提交路径的 GPU 等待覆盖）。VM 锁一直持到本批的两次 GPU 信号排进，由 `csf_wddm_submit_finish` 解锁：提前解锁时同一 VM 上的另一个上下文会取到同一个信号点，两批的引用记在同一个点上，先完成的一批就让另一批仍在用的对象可被老化逐出。提交收尾（VM 同步锁已释放）调 `pan_wddm_kmod_resid_age_batch` 执行一次老化逐出。重新驻留失败时本批不提交（回 `-ENOMEM`） |
| `pfnTrimResidencySet` | `DxgiFns.cpp` 的 `_TrimResidencySet`（D3D11） | 按 `D3DDDI_TRIMRESIDENCYSET_FLAGS` 的三种请求逐出，见下表 |
| D3D9 的修剪 | `D3D9Resource.cpp` 的 `D3D9Flush1` 的 `D3DDDI_TRIM_MEMORY` | 按周期修剪的语义逐出未引用且已完成的对象（D3D9 不接 DXGI 的 `pfnTrimResidencySet`） |
| 视频映射 | `pan_wddm_kmod_video.c` 的 `pan_wddm_kmod_video_map` / `_unmap` | 钉住 / 解除钉住；不在驻留名单上的对象先 `MakeResident`，它的分页栅栏值并进本 VM 的分页点，映射返回前 CPU 等这个点（视频提交不经过 VM 分页点的等待） |

逐出：按分配句柄调传输表的 `evict`（KMT 传输是 `D3DKMTEvict`，回调传输是 `pfnEvictCb`），成功后标"已逐出"；失败写一行原因（对象、分配句柄、大小、返回码），状态不变。原因是回调传输没有给 `pfnEvictCb`（回 `0xC00000BB`）或系统拒绝。

| 请求 | 判定 | 依据 |
|---|---|---|
| `PeriodicTrim` | 序号加一；逐出最近引用早于上一个周期（`ref_trim < 序号 - 1`）且 GPU 已完成的对象 | `[SDK: shared/d3dukmdt.h:1505-1522]` |
| `RestartPeriodicTrim` | 只把序号加一并刷新最近一次周期修剪时的已完成点，不逐出 | 同上 |
| `TrimToBudget` | 从 LRU 最旧一端逐出已完成的对象，直到累计字节数不小于 `NumBytesToTrim`；被钉住、已逐出与未完成的跳过 | 同上 |
| `PeriodicTrim` 与 `TrimToBudget` 同时置 | 先周期修剪，再按预算修剪剩下的字节数 | 参考实现的次序 |
| 老化逐出 | 距最近引用超过该对象自己的宽限期、且最近引用的时间线点不大于该 VM 时间线的已完成值；被钉住、不在驻留名单上、未完成的不逐出；LRU 从最旧一端走，最旧一端距最近引用不超过固定宽限期时即停（后面的都在各自宽限期内），遇到未完成的对象也停（后面的引用点可能更小）；普通对象还在自己的宽限期内时不停——后面的光圈段对象宽限期更短，可能已超过 | 参考实现的 `TrimAgedAllocations`；宽限期按对象取值与停止条件是本项目的改动 |

周期修剪与老化逐出的先后：`PeriodicTrim` 要求驱动逐出自上一次周期修剪以来没有被引用的分配，"trim all allocations that were not referenced since the previous periodic trim request by comparing the allocation last referenced fence with the last periodic trim context fence" `[SDK: shared/d3dukmdt.h:1511-1514]`；系统按固定节奏发出周期修剪，用于主动清理不再使用的分配 `[参考: ext-src/DirectX-Specs/d3d/D3D12_PeriodicTrimNotifications.md:13]`。系统发出周期修剪时，对象在最近一次引用之后经过一到两次周期修剪即被逐出（次数按上表的序号规则）；这段时间短于压力规则给出的宽限期，轮不到老化逐出（开发板实测：导入分配在引用后约 2.5 s 被周期修剪逐出，同时的宽限期为 30102 ms）。老化逐出只在系统不发周期修剪时起作用。汇总行里一次逐出只计入一个来源：`evicted` 等于 `aged_evicted`、周期修剪逐出数与按预算修剪逐出数之和；`aged_fixed_evicted` 是 `aged_evicted` 的一部分，不另加。

宽限期按对象取值。只能放在光圈段的受管对象固定取 1 s（`PAN_WDDM_RESID_GRACE_SCANOUT_MS`，参考实现宽限期的下限），不看本地段组的压力：这类对象只放得进本地段组里的一个段，整组的预算与用量是整组的，那一段满了而整组压力仍可能不超过 0.7，压力规则对它不起作用（开发板 30.0.1121.58 上老化逐出一次也没有发生的原因）。其余受管对象按显存压力取值：`p = min(CurrentUsage / Budget, 1.0)`，`p ≤ 0.7` 不逐出，否则在 1 s 与 60 s 之间线性取值（两类的取值见 `pan_wddm_resid_entry_grace_ms`，压力规则见 `pan_wddm_resid_grace_ms`）。

预算查询固定使用本地段组。调用方只提供每次按 LUID 打开的适配器句柄，Windows KMT 传输把 `MemorySegmentGroup` 填为 `D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL`；`hProcess` 为空，表示查询当前进程，`PhysicalAdapterIndex` 为 0，`Budget` 与 `CurrentUsage` 按 64 位输出保存。本地段组的枚举值是 0，非本地段组是 1 `[SDK: shared/d3dkmthk.h:2901-2905、5271-5282]`。统一内存系统上的非本地段组可以查询成功并返回两个 0，因此成功的双零不能作为本地预算样本。公共参数不带段组号，来宾一侧也无须引入 Windows 枚举。

采样每秒最多一次，每轮按已识别的 LUID 打开适配器，查询后关闭。无法取得预算时，本次设备缓存与管理器缓存均清零，不沿用上一轮输出；普通对象的宽限期按无限处理（仅按周期修剪与按预算修剪逐出），光圈段对象仍按固定宽限期逐出。`D3DKMTQueryVideoMemoryInfo` 在本地段组（`D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL`）下返回的 `CurrentUsage`，仅聚合 GPU 内核驱动在 `DXGK_SEGMENTFLAGS` 中置了 `LocalBudgetGroup`（`0x00080000`）的段上的进程驻留用量（`ApplicationTarget` 已标明弃用，由 `LocalBudgetGroup` 与 `NonLocalBudgetGroup` 取代）`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/process-residency-budgets.md:15]` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:160-164,178-184]` `[参考: ext-src/ms-learn-vidmm-budget/nf-d3dkmthk-d3dkmtqueryvideomemoryinfo.md]` `[参考: ext-src/ms-learn-vidmm-budget/ns-d3dkmthk-_d3dkmt_queryvideomemoryinfo.md]` `[SDK: shared/d3dkmddi.h:2577-2587]`。GPU 内核驱动仅在光圈段（第 1 段，系统内存光圈）置 `LocalBudgetGroup`，见[系统内存段的设计](../../../kmd/memory/system-segment/design.md#描述符取值)。因此，`CurrentUsage` 反映本进程在光圈段的预算用量；段 2 退役后没有第二段可预留余量。

"只能放在光圈段"的认法：分配私有数据里可显示（`RKG_ALLOC_PRIV_F_DISPLAYABLE`）与不可 CPU 访问（`RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE`）两位都带的那一类（私有标志 `0x21`），以及带主扫描（`RKG_ALLOC_PRIV_F_SCANOUT`）的分配，内核按段规则只把这两类放进光圈段，见[段的选择](../../../kmd/memory/allocations/design.md#段的选择)。打开方拿得到分配私有标志的三条路径（D3D11 经 `OpenResource`、D3D9 的打开、自有导入改为借来）把它交给 `UmdPolicy.h` 的 `AllocPrivScanoutOnly` 判定，结果经 `winsys_handle.wddm_scanout_only` 与导入参数 `PAN_KMOD_BO_FLAG_SCANOUT_ONLY` 两段带到 kmod 的两处注册点（非自有导入与改为借来），受管对象的 `scanout_only` 取它，不再按 `NO_MMAP` 位推断。`NO_MMAP` 只表示这块分配 CPU 映射不了：单独带 `RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE` 的分配（d3d12 堆 `CPUPageProperty` 为 NOT_AVAILABLE 的一类，见 `src/panfrost/d3d12/d3d12_heap_rules.h` 的 `d3d12_heap_alloc_priv2`）按段规则可放段 1，按普通对象取显存压力的宽限期。没有这一信息的调用方（PanVK 的 NT 句柄导入、D3D12 的 `memory_open`）传假，也按普通对象处理。

"GPU 已完成使用"取该对象最近引用所在 VM 的时间线已完成值（monitored fence 的 CPU 只读映射，`pan_wddm_fence_read`，不进内核）。记录点是本批的实际信号点，不另行推算：提交路径在 VM 同步锁内取到本批的信号点之后、提交之前记引用；已完成值不小于记录点，即这批的信号执行到了。

距最近引用的时长按 `pan_wddm_resid_age_ms` 计算：最近引用的时刻晚于当前时刻时按 0 计。两个线程各自先取时刻、再进状态锁，记引用的线程取的时刻可能晚于扫描线程取的当前时刻；无符号相减会得到接近 2^64 的时长，刚被引用的对象会被当作超过宽限期而逐出。

视频映射钉住对象时，对象已在驻留名单上、但它的 `MakeResident` 还在分页队列上没有完成（快速路径交回的点为 0），钉住交回该对象所在 VM 当前尚未完成的分页点（`wddm_resid_pin_pending_point`）。映射返回前 CPU 等这个点；否则视频提交可能在分页完成之前访问这块分配。

### 完成语义的假设与依据

判定保留"记录点不大于该 VM 时间线的已完成值"，不改成按每个提交上下文的栅栏点判。后一种做法要同时改每批的记账点与 BO 缓存判空闲的口径，代价过大；现行判定与 BO 缓存判空闲用的是同一条规则。

假设 VM 时间线由同一设备的各提交组推进、单调不回退。在这个假设下，"已完成值不小于记录点"与"这批已经执行完"等价。残余情形是另一组稍后的点先到，使已完成值越过本批的记录点，而本批仍在队列里。老化逐出有宽限期（只能放在光圈段的对象固定 1 s，其余按显存压力取 1 s 到 60 s），这类情形由宽限期与开发板判据的 0 行页错误兜住；`PeriodicTrim` 与 `TrimToBudget` 没有宽限期，因此这一项由开发板判据确认。

### 并发与加锁

- 管理器的状态锁只保护对象状态、LRU、周期修剪序号与统计；锁内只做选择与状态迁移，不调 `MakeResident`、`Evict` 或任何 `D3DKMT*`。读已完成值的回调也在状态锁内，它是 CPU 直读栅栏页，不进内核。
- 逐出与重新驻留用第二把锁（`ops_lock`）串行化：选中对象先置 `evicting` 或 `resident_pending`，出状态锁、拿 `ops_lock` 做内核调用，回来再持状态锁落实结果。两个内核动作因此不会并发；正在逐出的对象不会再被选中，等待重新驻留的对象在 `ops_lock` 之后重读状态，必要时自己做一次 `MakeResident`。
- 钉住与重新驻留的结果在同一个状态锁临界区落实：`resident=true`、`resident_pending=false` 与 `pins++` 一起做；对象正在逐出时置 `pin_pending`，逐出在调内核前重读锁内条件，看到它（或 `pins` 非 0、`resident_pending`）就取消这次逐出。不存在"已钉住却可被选中逐出"的状态。
- 锁次序固定为 VM 同步锁（提交路径从取点持到本批的两次 GPU 信号排进）→ `ops_lock`（驻留内核动作串行）→ 状态锁；驻留管理的回调不取 VM 同步锁，没有反向的次序。记录引用只标 `resident_pending`，重新驻留在提交路径的 VM 同步锁内执行（`pan_wddm_kmod_resid_resolve_ref`），`MakeResident` 只在 `ops_lock` 内、状态锁外。只有已被逐出的对象才在这时调 `MakeResident`，同 VM 的其他提交在取点处等这一次内核调用。
- 老化逐出在 `csf_wddm_submit_finish` 之后执行（VM 同步锁已经释放）：它只读时间线已完成值（CPU 直读栅栏页）并在 `ops_lock` 内调 `Evict`，不需要 VM 同步锁；占住那把锁做 VidMm 调用会挡住其他提交。
- 对象的生命周期：选中对象在出状态锁之前经 `retain` 加一次 BO 引用（原子计数，不加锁、不进内核），内核调用与结果落实之后才 `release`。于是锁外回调期间对象与分配句柄不会被释放、不会被别的分配复用；`retain` 失败（对象正在销毁）时不选中它。
- 提交路径与 `TrimResidencySet` 可能并发：逐出前重读状态，刚被记录的引用不会被逐出（宽限期与完成值都按记录点判）；重新驻留失败时提交方放弃本批。

### 受管范围与设备的启用

只有回调传输建出的设备启用（`pan_wddm_kmod_dev_create_from_rt`，即 D3D11 与 D3D9 前端）。PanVK 的 KMT 设备没有提交路径的记录引用，D3D12 的驻留由应用经 `MakeResident`/`Evict` 自己管理；两者启用后会逐出仍在用的分配，因此不启用（设备级开关 `resid_enabled`）。

### 日志

逐出与重新驻留只计数。`TrimResidencySet` 前 16 次写整行（标志、`NumBytesToTrim`、逐出的个数与字节数），之后只计数。预算样本写一行判定：设备第一次查询、以后每次查询失败、以及压力跨过 0.7 门限（升或降）时各写一行（进程号、适配器 LUID、段组、查询状态、`Budget`、`CurrentUsage`、压力、按压力规则得出的宽限期），逐次查询不写。设备销毁时写一行汇总：受管对象数峰值大于 0 的设备一律写（不再要求有逐出或修剪）；`managed` 取注销前的受管对象数峰值（注销随 BO 销毁逐个发生，快照时的计数已经是 0）；周期修剪与按预算修剪的逐出数按逐次修剪的结果累加，与 `TrimResidencySet` 逐次行的 `evicted` 之和相等；`aged_fixed_evicted` 是按固定宽限期老化逐出的计数与字节数（只能放在光圈段的对象）。

```
MESA: info: pan_wddm_kmod: residency budget sample: pid=<进程号> luid=<高 32 位>:<低 32 位> segment_group=0 status=<ok|no_adapter|open_failed|query_failed> budget=<字节> current_usage=<字节> pressure=<三位小数> grace_ms=<毫秒|infinite>
MESA: info: pan_wddm_kmod: residency of imported shared allocations on this device: managed=<个数> evicted=<次数> (<字节> bytes) re-resident=<次数> (<字节> bytes) aged_evicted=<次数> (<字节> bytes) aged_fixed_evicted=<次数> (<字节> bytes) periodic_trims=<次数> (evicted <次数>) budget_trims=<次数> (evicted <次数>) evict_failed=<次数> pins=<次数> unpins=<次数>
```

## UMC-KMOD-DEV-XPORT 传输层

### 触发条件

后端每次要调内核时。

### 流程

- 本后端的全部内核调用收进 `struct pan_wddm_xport`，见 `pan_wddm_xport.h`。KMT 传输直调 `D3DKMT*`，见 `pan_wddm_xport_kmt.c`；回调传输经 D3D 运行时回调表，见 `pan_wddm_xport_d3dddi.c`。
- 参数结构按 KMT 侧定义，调用方填好、实现透传或逐字段复制；KMT 侧的适配器与设备句柄字段在回调传输下一律忽略，回调首参用传输上下文里的运行时句柄。本地显存预算查询是段组填法的例外：中立参数只带适配器句柄与两个 64 位输出，KMT 传输固定填本地段组，避免调用方选择错误的段组。
- 携带上下文句柄的六个入口（Escape、建组、拆组、提交、GPU 等、GPU 信号）把句柄提成 `uint64_t`：KMT 侧截断到 32 位无损失，回调侧原样传指针宽 `HANDLE`。
- 返回码：KMT 侧直接是 `NTSTATUS`；回调侧把 `HRESULT` 集中折成 `NTSTATUS`，见 `rt_hr_listed`。表外的值同一个码只写第一次日志；预留入口按原始 `HRESULT` 交回（不与"区间不空闲"的 `0xC0000001` 混同），其余入口按"其它失败"回 `0xC0000001`。折算表与理由见 [参考](reference.md)。
- 建传输上下文要求十九个回调非空（含建组与提交），让出与收回的五个回调可选，缺了按"不支持"处理、不挡建设备，见 `pan_wddm_kmod_dev_create_from_rt`。

本微模块不按约 500 行的上限再拆：它是一张函数表加两种实现，表是唯一的契约，两种实现各自只对这一张表负责，拆开就要在两处重复描述表的布局与返回码约定。

### 并发与加锁

- 传输上下文由设备持有，建立后只读；组句柄映射另有一把锁，见 `pan_wddm_xport_d3dddi.c` 的 `rt_ctx_insert`、`rt_ctx_lookup`、`rt_ctx_remove`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用户 VA 区间报 `[1 GiB, 4 GiB)` | 既避开 GPU 内核驱动的预留区，也避开 VidMm 的缺省用户映射区（实测值见 [dxgkrnl 的用户态 GPU 地址与 CPU 映射](../../../external/dxgkrnl/paging-segments.md#用户态的%20GPU%20地址与%20CPU%20映射)）；驱动侧地址池与系统选址互不侵入 | 报 `[64 KiB, 1 GiB)`，会压在预留区上 | `wddm_dev_query_user_va_range` |
| 显式地址优先，自动选址只作退路 | 计算路径的映射地址全部来自驱动自己的地址池，环形缓冲要同一分配映两段连续地址 | 一律让 VidMm 选址再回填 | `wddm_vm_map` |
| 一个后端设备开一个 D3DKMT 设备 | 设备句柄就是身份，物理设备与逻辑设备各自独立 | 多个后端设备共用一个设备句柄 | `pan_kmod.c` 的 `pan_kmod_dev_create` |
| 属性从 Escape 取，不用适配器私有信息 | WDDM 2.6 下适配器私有信息是纯输出，入参头到不了 GPU 内核驱动，见 [dxgkrnl 的适配器枚举与适配器私有信息](../../../external/dxgkrnl/other.md#适配器枚举与适配器私有信息) | 用 `QueryAdapterInfo` 送查询类型 | `wddm_dev_query` |
| `is_io_coherent` 按内核报的 `selected_coherency` 取，不报可写回 CPU 映射 | 照上游 panthor 后端的取法；RK3588 不是 IO 一致，取假后内存类型不再报与写合并映射不符的 `HOST_CACHED`；`Lock2` 映射恒为 WC，没有可报的写回映射 | 恒报 IO 一致（`HOST_CACHED` 与实际映射不符，依据与硬件事实相反）；报可写回映射（用户态要不到写回映射） | `wddm_dev_query_props`、`pan_wddm_kmod_io_coherent` |
| 延迟解绑不释放地址 | 地址随分配销毁回收（系统规则见 [dxgkrnl 的用户态 GPU 地址与 CPU 映射](../../../external/dxgkrnl/paging-segments.md#用户态的%20GPU%20地址与%20CPU%20映射)），单独释放会让正在执行的 GPU 访问落到未映射页 | 解绑时立即 `FreeGpuVirtualAddress` | `wddm_vm_bind` |
| 借来导入只解映射 | 分配的生命周期归运行时与创建方 | 按句柄销毁，或立即释放地址 | `wddm_bo_free` |
| 分页点记在 VM 上，提交前在 GPU 侧等 | 跨 VM 无意义，也不需要设备级锁；CPU 不必等分页包 | 映射完成时 CPU 等分页 fence | `wddm_vm_record_paging_fence`、`wddm_vm_bind` |
| D3DKMT 调用收进传输层函数表 | D3D 用户态驱动不能直调 D3DKMT，两种调用方式只有这一层不同 | 写两套后端 | `pan_wddm_xport.h` |
| 共享资源按 NT 句柄打开时按 Query 报的长度给三块缓冲 | Open 要把运行时私有数据拷进调用方的缓冲，给 0 字节会被系统以参数无效拒绝 | 运行时私有数据恒给 0 字节 | `[SDK: d3dkmthk.h:1660-1680]`、`pan_wddm_kmod_bo_import_shared_nt_handle` |
| 键控互斥与同步对象各关各的 | 两个句柄各有销毁入口；SDK 没写关资源句柄会一并关掉它们 | 只关资源句柄 | `[推断]`、`wddm_close_shared_sync` |
| 整窗 4 GiB 以上、按需开窗 | 单设备堆约 4288 MiB，避开 WLS 不跨 4 GiB 与混合着色器入口只存低 32 位两条硬件限制；用多少占多少 | 进程首次一次性预留若干窗 | `wddm_va_share_take_window` |
| 预留区里的 UNMAP 用 NoAccess | VidMm 的 `Free` 只接受整块，预留里的映射不成块，按映射地址 `Free` 回 `0xC000000D`。这条只适用于落在预留区里的映射；不在预留区里的独立映射用 `Free` | 先 `Free` 再按原地址重新预留 | `wddm_vm_resv_unmap` |
| 视频 32 位映射的解映射用 `Free`，并且只释放登记过的映射 | 视频映射是 VidMm 自选起点的独立块，`NoAccess` 重新映射对它失败；视频缓冲回 BO 缓存后分配不销毁，地址不释放就一直占着 32 位窗口。`Free` 只认起点，重复释放会放掉别人的映射，因此按登记表核对 | `NoAccess` 重新映射；视频缓冲不进 BO 缓存、每次销毁分配 | `pan_wddm_kmod_video_unmap` |
| 视频映射不调 `MakeResident` | 驻留按引用计数，3D 一侧的第一次映射已使分配留在驻留名单里直到销毁；再调一次只让计数多一，解映射又没有对应的 `Evict` | 解映射时配对一次 `Evict`：传输表没有这个入口，而且计数与预期不符时会把 3D 仍在用的分配移出驻留名单 | `pan_wddm_kmod_video_map` |
| 提交之后信号失败的设备，视频映射不再释放地址 | 那个作业没有栅栏值可等，释放地址后它可能访问到别的映射 | 仍然释放；信号失败后重试信号（失败原因不变时仍失败）；等之后某个作业的栅栏值再释放（要解映射入口知道上下文与栅栏） | `pan_wddm_kmod_video_submit`、`pan_wddm_kmod_video_unmap` |
| 设备已移除时释放类调用的失败按已完成处理 | 设备的地址空间与分配已作废，没有可释放的东西；上层对解除映射的返回值断言，返回失败会使进程断言退出 | 在上层逐处去掉断言（改上游代码，且每个调用点都要改）；设备移除后不再调内核（系统实际返回什么就无从得知） | `pan_wddm_kmod_removed_release` |
| 设备是否已移除由上层在一次失败之后查询，建分配与映射的返回值不变 | 通用层的建分配、映射接口返回空指针或 −1，上游的调用点都按这个约定写；查询入口只加一个可选的后端回调，Linux 后端不用改 | 给每个接口加错误码出参（要改通用层的全部接口与两个 Linux 后端）；上层直接调本后端的函数（Vulkan 驱动的通用文件要加平台分支） | `pan_kmod_dev_query_removed` |
| 建分配失败的原因经出参交给上层（`pan_kmod_bo_alloc_why`），只有 `bo_alloc` 一个后端接口多一个出参 | 失败有四个出口，只有一个有 OS 状态；上层要按原因区分主机内存不足与设备内存不足，日志文字与错误码都取自同一份数据 | 上层按 `errno` 是否为 `-ENOMEM` 猜（约定只有 PanVK 的分配器遵守，且 `errno` 会被别处清掉或留下）；上层读本模块的日志行；用线程局部变量存"上一次失败的原因"（与 `errno` 同样是隐含的通道） | `pan_kmod_alloc_failure.h`、`wddm_bo_alloc` |
| 第一次映射失败才放掉预留 | 留给不接受大预留里映射的 VidMm 版本；别的 VM 在用时保住预留 | 建 VM 时一律不预留 | `wddm_vm_map` |
| 超过上限的块不进 BO 缓存 | 进缓存就会被让出，被丢弃后内容不能复用，留在缓存里只是占着显存；收回之后的重新驻留没有返回码可查，新建的每一步都有返回码 | 收回结果是丢弃时释放再新建（收回调用已经排了重新驻留）；大块进缓存但不让出（缓存里的大块占着显存，系统无法回收） | `pan_bo.h` 的 `panfrost_bo_cache_put_action` |
| 提交返回 `0xC01E0200` 时把设备标成错误态，与移除分开记 | 上层要分辨出设备已不可用；错误态下释放类调用是否失败没有证据，不套用移除的处理 | 并进移除标志（释放的失败会被当成已完成）；只看栅栏的饱和值（单个上下文被复位时设备仍可用） | `pan_wddm_kmod_note_nt` |
| 打开共享资源分三个来源，共用"核对 → 导入 → 归属改为打开档"一段 | 三种来源的后半段完全相同，各自写一份会让私有数据核对与关闭次序分成三处 | 每个来源各写一条完整的打开函数 | `pan_wddm_kmod_bo_import_shared` |
| Vulkan 档在有合格描述块时不核头部字段 | D3D12 一侧对线性任意 mip 与层的资源也写有效头部，头部字段与描述块可能不一致；判来源与布局交给调用方，kmod 不包含 Vulkan 头 | 三种来源都按 NT 导入档核头部（会拒掉 AFBC 0x51 与多 mip 的 D3D12 资源） | `wddm_shared_priv_check` 的 `WDDM_SHARED_PRIV_VK_IMPORT` 一支 |
| 全局句柄的打开交回的键控互斥与同步对象句柄恒 0 | `D3DKMT_OPENRESOURCE` 没有这两个出参，系统不给 | 在全局句柄路径另开两个对象（没有入口） | [SDK: shared/d3dkmthk.h:1642-1660] |
| 键控互斥的取得与释放只走 KMT 传输 | 两个原语要真正的键控互斥句柄，回调传输没有对应入口 | 扩回调传输 | `pan_wddm_kmod_keyed_mutex_acquire` |
| 可共享分配按资源销毁 | 分配由 `CreateResource` 建出，内核回的 `hResource` 是它的身份；按句柄表销毁会遗漏资源句柄 | 按句柄表销毁 | `pan_wddm_kmod_bo_alloc_shared` |
| CPU 映射、丢映射、让出与收回在每块 BO 一把映射锁里串行 | 缓存的映射指针与让出标志要和 `Lock2`、`Unlock2`、让出、收回四个内核调用一起变，比较交换只能保护指针本身；锁内的四个调用都不等 GPU，持锁时间短 | 只用比较交换写缓存（让出线程 `Unlock2` 与清缓存之间，映射线程会取走已解除的指针）；设备级一把锁（不同 BO 的映射互相等） | `wddm_bo_mmap`、`pan_wddm_kmod_bo_offer` |

## UMC-KMOD-DEV-VIDEO 视频 32 位地址映射与驻留

### 触发条件

解码用到的每一块分配（码流、私有表、行缓冲、colmv、输出与参考表面的整份分配）在视频单元一侧需要 32 位 GPU 虚拟地址时。

### 流程

VDPU381 的地址寄存器是 32 位，panfrost 的 3D 地址不保证在 4 GiB 以下。WDDM 允许一份分配有多个映射（GPUMMU 模型），因此在已有的 3D 地址之外为视频单元另映射一个 4 GiB 以下的地址。

`pan_wddm_kmod_video.c` 的 `pan_wddm_kmod_video_map` 给分配句柄与大小经分页队列调 `MapGpuVirtualAddress`：`MinimumAddress = 0x100000`、`MaximumAddress = 0xFFE00000`、`BaseAddress = 0`（由 VidMm 在范围内选址），映射成功后 CPU 等分页栅栏到完成。字节数按 4 KiB 向上取整成页数。这样得到的映射是一块独立的映射，不在 3D 一侧向 VidMm 预留的区间里。

驻留：受管的导入共享分配（另一进程建、本进程打开）由驻留管理钉住，见 [导入共享分配的驻留管理](#umc-kmod-dev-resid-导入共享分配的驻留管理)。其余分配（本进程自建、由 3D 一侧驻留）视频映射不调 `MakeResident`：

- 驻留按引用计数：每次 `MakeResident` 把分配加进设备的驻留名单并把计数加一，每次 `Evict` 减一，减到 0 才移出名单 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-d3dddi_makeresident] [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_evict]。SDK 头里两个结构的字段注释没有写计数 `[SDK: shared/d3dukmdt.h:1475-1489]` `[SDK: shared/d3dkmthk.h:5121-5128]`。
- 交给视频映射的分配都取自 panfrost 的 BO。panfrost 建 BO 与导入时都立即做一次 3D 映射，`wddm_vm_bind` 的 MAP 在第一次映射时调 `MakeResident`（`wbo->resident`）。自建的 BO 不进驻留管理，这一次驻留使分配留在驻留名单里，直到分配销毁。
- 受管分配的钉住：映射时钉住计数加一、解映射时减一，钉住期间驻留管理的三种修剪都不逐出它。已逐出的分配在钉住时先 `MakeResident`，返回的分页栅栏值并进本次映射的等待（`pan_wddm_kmod_resid_pin`、`pan_wddm_kmod_video_map`）。
- BO 回缓存时可能被让出，取出时收回。收回时系统对驻留名单里的分配自动换入，不需要再驻留 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/offer-and-reclaim-changes]。让出与收回同时把受管对象标成"不在驻留名单上"，下一次引用先重新驻留。
- 入口不带驻留的参数：视频用户态的唯一调用点（`VideoCore.cpp` 的 `VideoCoreMap32`，D3D11 与 D3D9 共用）只交 panfrost 的 BO 的分配，是否受管由分配句柄在驻留管理里查。

映射之后的任一步失败（等分页栅栏、登记）时，`pan_wddm_kmod_video_map` 先释放刚得到的地址再返回失败，交给调用方的地址为 0。调用方无法取得这个地址，不释放它就一直占着 32 位窗口。

传入库的 `ResvStart`、`ResvSize` 为 0（用户态读不到预留区，内核仍核）。

### 解映射

`pan_wddm_kmod_video_unmap` 经传输表的 `free_gpu_virtual_address` 把映射的地址整块释放：

| `D3DKMT_FREEGPUVIRTUALADDRESS` 的字段 | 取值 |
|---|---|
| `hAdapter` | kmod 设备的适配器句柄。KMT 传输按它定位适配器；回调传输的设备上它是 0，那一路只把另两项抄进运行时回调的结构，按运行时设备句柄调用 `[SDK: um/d3dumddi.h:3950-3954]` |
| `BaseAddress` | 映射时 VidMm 回的地址 |
| `Size` | 映射的字节数（页数 × 4 KiB） |

结构见 `[SDK: shared/d3dkmthk.h:5152-5157]`。

用 `Free` 而不用 `NoAccess` 重新映射的原因：VidMm 的地址空间由块组成，`Free` 接受块的起点并整块释放；视频映射是独立的块。`NoAccess` 重新映射只在预留区里被接受，对独立的块失败。规则与开发板实验见 [README › VidMm 怎么释放 GPU 地址](README.md#VidMm%20怎么释放%20GPU%20地址)。

视频用的缓冲是 panfrost 的 BO，解码器销毁后它回到 BO 缓存，分配不销毁。地址因此不能留给"分配销毁时由系统收回"，必须在解映射时释放，否则 32 位窗口随解码器的建立与销毁逐次减少。

前提：调用时视频单元不再访问这段地址。地址释放后 VidMm 可以立即把它分给别的映射，在途的作业访问它会读写到别的内存或触发页错误。调用方的做法：

| 调用方 | 解映射之前 |
|---|---|
| `VideoDecoder.cpp` 的 `VideoDecDestroy`（行缓冲、各作业槽的码流块与私有表、各表面号的 colmv 块） | CPU 等本解码器作业槽环里最大的栅栏值 |
| `VideoDecoder.cpp` 的 `VideoDecoderSurfaceUnmap`（解码表面） | CPU 等视频上下文上已提交作业的最高栅栏值。表面可能是后面某个作业的参考帧，那个作业只记在它自己的输出表面上，只等最后一次写本表面的作业不够 |

等待用无限超时。等待返回设备丢失时视频单元不再运行，仍然释放；等待以其它原因失败时不释放地址，只写一行原因，地址留到分配销毁时由系统收回。每个在途作业有自己的栅栏值，见 [帧提交的设计](../../../video/d3d11-video/submit/design.md)。

### 等不到的在途作业

`pan_wddm_kmod_video_submit` 先提交作业，再在视频上下文上排一次 GPU 信号，把视频栅栏推到这个作业的值。提交成功而信号失败时，作业已在视频单元上排队，却没有栅栏值可等；上表两个调用方等的都是此前成功提交的值，等不到这个作业。此后仍然释放地址，这个作业就可能在运行中访问到已经分给别的映射的地址。

处理：信号失败时把 kmod 设备记进一个进程级的集合（`pan_wddm_kmod_video_stranded_set`）。设备在集合里时，`pan_wddm_kmod_video_unmap` 对它的映射摘掉登记、不调 `Free`，写一行原因；地址留到分配销毁时由系统收回 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_freegpuvirtualaddresscb]。

- 信号的返回值是设备移除（`-ENODEV`）时不记：视频单元不再运行（`pan_wddm_kmod_video_signal_fail_strands_job`）。
- 设备活着时集合只增不减：没有哪个栅栏值能证明那个作业已经完成。集合按 kmod 设备记，不按视频上下文：解映射入口不带上下文。
- kmod 设备销毁时把它从集合里摘掉（`pan_wddm_kmod_video_stranded_drop`，与登记表的摘除同一次加锁，见下文"登记表"）：它的分配随设备销毁，集合再也保护不到什么；留着的话，分到同一个设备指针的下一个设备会被当成有在途作业，解映射一律不释放地址。溢出位不随摘除清除。
- 集合放 8 个设备。放不下时置溢出位，此后任何设备的视频映射都不释放地址。
- 代价：这个设备此后每销毁一个解码器或解码表面，32 位窗口就少一段，直到进程结束；窗口用完后视频映射失败。信号失败属于异常，正常运行时集合是空的。
- 这条规则不改变调用方的等待：没有信号失败时，释放之前仍须等到用过这段地址的最后一个作业。

### 登记表

`pan_wddm_kmod_video.c` 有一张进程级的登记表，记每条活着的视频映射：kmod 设备、起点、字节数、分配句柄。规则写成 `pan_wddm_kmod_video.h` 的静态内联函数（`pan_wddm_kmod_video_va_add`、`pan_wddm_kmod_video_va_take`），由电脑单测逐条核对。

- 映射成功时登记，登记是映射的最后一步（在钉住与分页点之后）。同一个键（设备与起点）已在表里时整条覆盖：VidMm 又给出这个起点，说明原来那条映射已随分配销毁被收回。
- 解映射只释放表里有的映射，释放前把这一条摘掉，并带出登记的分配句柄，按它解除钉住，之后才释放地址。地址为 0 表示没有映射，不做任何事。
- 分配句柄记在登记表里，不另设一张钉住记录：钉住与解除钉住按分配句柄，解映射只有地址；两张表以同一个键记同一条映射，分开记时同一键覆盖之后两张表的内容会不一致，解映射可能按过期的句柄解除钉住。
- 表按需增长，没有项数上限：容量从 32 起按倍增长，表摘空时释放内存。同时活着的映射数由应用决定（Vulkan 应用每帧一份输入图像、FFmpeg 的帧池、D3D12 的视频堆），真正的上限是 32 位地址窗口与驻留，见下文"同时能映射多少块"。
- 扩容失败（内存不足）时映射失败：解除钉住、释放刚得到的地址，写一行原因（地址、分配句柄、字节数、表里已有的条数；按次数限频，行尾是累计次数）。
- 下列情况不调内核，各写一行原因（对象、字段、地址、大小）：地址不是 4 KiB 的倍数；大小为 0 或不是 4 KiB 的倍数；区间不在 `[0x100000, 0xFFE00000]` 里（`pan_wddm_kmod_video_unmap_params_check`）；表里没有这个设备的这个起点（没有映射过，或已经解映射）；大小与映射时不同。
- 大小不同时不摘表项也不释放：调用方手里的地址可能已经过期，而同一个起点现在属于另一条视频映射。

需要登记表的原因：`Free` 不核对 `Size`，只认起点。同一个起点释放两次时，第二次释放的是 VidMm 在两次之间分给别人的映射；D3D 用户态驱动的 3D 映射同样由 VidMm 自动选址，可能落在同一地址。

表用一把进程级的锁保护，登记与摘除（连同带出分配句柄）各在一次加锁里完成。进程结束时表随进程释放。

映射没有解除就销毁了 kmod 设备时（应用没有释放视频用的内存就销毁设备），`wddm_dev_destroy` 在设备内存释放之前调 `pan_wddm_kmod_video_dev_destroyed`，在这把锁下摘掉本设备的全部登记（`pan_wddm_kmod_video_va_drop_dev`）与"等不到的在途作业"记号，还有登记时写一行（条数、首条的起点与分配句柄）。只删簿记，不解除钉住、不调 `Free`：

- 钉住计数记在设备的驻留管理里（每个受管 BO 的驻留项），驻留管理随设备一起释放（`wddm_dev_destroy` 的 `pan_wddm_resid_fini`），此时再按旧句柄解除钉住访问的是已经释放的对象。
- 映射的分配随设备销毁：KMT 传输由 `D3DKMTDestroyDevice` 销毁，回调传输由运行时在设备销毁时销毁；地址随分配由系统收回 [推断]：视频映射是分配上的独立块，分配销毁时块一并收回（见上文"用 `Free` 而不用 `NoAccess` 重新映射的原因"）。设备销毁之后再对旧起点调 `Free`，可能放掉 VidMm 已分给别人的映射。即使这一推断不成立，只删簿记的后果也只是这段地址留到进程结束，与摘除之前相同。
- 不摘的后果：键是设备指针与起点，分到同一指针的下一个设备会在同一起点上误摘旧条目、按旧句柄解除钉住（解掉的可能是新设备里同一句柄值的另一个分配），表里的残留项也让表摘不空、内存不释放。

### 同时能映射多少块

上限来自两处，登记表本身不设上限：

- 32 位地址窗口。映射的范围是 `[0x100000, 0xFFE00000]`，其中 `[0x200000, 0x10200000)` 是内核驱动给每个进程的内核对象预留区（256 MiB），视频映射从 0x10200000 起落位（开发板实测）。可用的一段是 `0xFFE00000 - 0x10200000 = 0xEFC00000` 字节（3836 MiB）。VidMm 给的起点只按 4 KiB 对齐（开发板实测的起点 0x12887000），每块占页数 × 4 KiB。1920×1080 NV12 一份 3342336 字节（816 页），最多约 `0xEFC00000 / 3342336 = 1203` 份；640×480 NV12 一份 589824 字节，最多约 6819 份。同一窗口里还有命令缓冲、内部块与同进程其它设备自动选址的小映射，实际略少。3D 一侧退回 `[1 GiB, 4 GiB)` 预留的进程（4 GiB 以上的整窗预留失败时），视频映射只剩 `[0x10200000, 0x40000000)`，即 `0x2FE00000` 字节，1080p NV12 最多约 240 份。100 份 1080p 输入共 318.75 MiB，两种情况都放得下。窗口用尽时 `MapGpuVirtualAddress` 失败，写 `video: map GPU VA 32-bit failed` 一行（地址、页数、返回码）。
- 驻留。本进程自建的分配由 3D 一侧第一次映射时驻留，视频映射不再驻留，不受驻留预算的额外限制。受管的导入共享分配在钉住时若已被逐出，先 `MakeResident`；失败时写 `re-resident for a video mapping failed` 一行（分配句柄、大小、返回码、`NumBytesToTrim`）与 `map 32-bit refused after a failed re-resident` 一行。驱动侧的驻留管理在预算压力下只逐出未钉住的对象，不拒绝钉住。开发板实测的本地预算约 5.5 GB，100 份 1080p 输入约占 6%。

### 日志

每种原因在第 1、10 次与 100 的倍数次写，行尾是累计次数：

```
MESA: error: video: unmap 32-bit refused, GPU VA not released (object=video map field=<字段与原因> BaseAddress=0x<地址> size=<字节> min=0x100000 max=0xFFE00000) (<次数> times)
MESA: error: video: unmap 32-bit refused, GPU VA not released (object=video map field=BaseAddress value=0x<地址> size=<字节> reason=not a live video mapping of this device, never mapped or already unmapped) (<次数> times)
MESA: error: video: unmap 32-bit refused, GPU VA not released (object=video map field=Size value=<字节> expected=<映射时的字节> BaseAddress=0x<地址> reason=size differs from the mapped size) (<次数> times)
MESA: error: video: unmap 32-bit failed, FreeGpuVirtualAddress returned an error (object=video map field=BaseAddress value=0x<地址> size=<字节> nt=0x<NTSTATUS>) (<次数> times)
MESA: error: video: release GPU VA of a failed 32-bit map failed (object=video map field=BaseAddress value=0x<地址> size=<字节> step=<失败的步骤> nt=0x<NTSTATUS>)
MESA: error: video: map 32-bit cannot record the mapping, out of memory (object=video map field=VirtualAddress value=0x<地址> allocation=0x<分配句柄> size=<字节> records=<表里已有的条数>) (<次数> times)
MESA: warning: video: device destroyed with <条数> live 32-bit video mapping(s) still recorded (object=kmod device <设备> field=records value=<条数> first BaseAddress=0x<地址> first allocation=0x<分配句柄> unwaitable-job=<0 或 1>); the records are dropped without unpinning or freeing, the allocations and their addresses go with the device
MESA: error: video: GPU signal video fence failed (object=video fence field=value value=<栅栏值> ret=<返回值> hcontext=0x<上下文> unwaitable-job=<0 或 1>: <后果>) (<次数> times)
MESA: error: video: unmap 32-bit skipped, GPU VA kept until the allocation is destroyed (object=video map field=BaseAddress value=0x<地址> size=<字节> reason=a submitted video job on this device has no fence value to wait for, its GPU signal failed) (<次数> times)
```

第一行的 `<字段与原因>` 是 `BaseAddress not page aligned`、`Size zero`、`Size not page aligned`、`range outside video window` 之一。第五行不限次数；设备销毁一行每个设备至多一行，只在本设备还有登记或在集合里时写。信号失败一行在设备第一次进集合时必写；`unwaitable-job=1` 表示设备进了集合，`<后果>` 是 `the job was submitted without a fence value, 32-bit video addresses of this device are no longer released on unmap`，`unwaitable-job=0` 时是 `device removed, the video unit no longer runs`。解映射成功不写日志。

### 地址范围的来源

开发板实测：用户进程的内核对象预留区是 `[0x200000, 0x10200000)`、命令缓冲自动取得的 GPU 地址是 `0x10000`、首个解码块落在 `0x10200000`（页错误的地址）。`MaximumAddress = 0xFFE00000` 是 VDPU381 地址寄存器上限 0xFFFFFFFF 减去最上面 2 MiB SRAM 行缓冲预留；`MinimumAddress = 0x100000` 避开 1 MiB 以下的低端保留区。
