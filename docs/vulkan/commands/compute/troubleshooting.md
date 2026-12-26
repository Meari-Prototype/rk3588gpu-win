# 计算的排障

本文件按"现象 → 原因 → 检查方法 → 处理"列出计算模块出过的问题。

## 结束命令缓冲时返回显存不足

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| llama.cpp 读提示词时进程退出 `0xC0000409`，标准错误没有原因。调试器里是未捕获的 C++ 异常 `vk::OutOfDeviceMemoryError`，消息 `vk::CommandBuffer::end: ErrorOutOfDeviceMemory`。只生成（每批 1 个 token）不出错 | 录制命令时某次内部分配失败，错误记在命令缓冲上，`vkEndCommandBuffer` 才返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。上游做法（每次派发一块 WLS、每个命令缓冲一块 TLS）下，驱动自己的 GPU VA 堆会被耗尽：一张计算图的 WLS 与 TLS 合计约 2.9 GiB，加上 1 GiB 模型 `[推断]`，依据见下文"原因的依据" | 看进程标准错误里的 `MESA: error: panvk: out of device memory:` 行，按下一张表判读 | WLS 在命令缓冲里轮转复用、TLS 按命令池共用之后不再耗尽，见 [design.md](design.md) 的"WLS 的复用环"与"TLS 的共用"两节 |
| 进程退出时标准错误有 `MESA: warning: panvk: GPU VA peak ... allocation failures va_heap <n>, ...` | 本次运行出过分配失败，第一次的原因行在前面 | 往前找 `panvk: out of device memory:` 行 | 按下一张表处理 |
| 只有生成阶段（读提示词以外的文本生成）在开始时退出 `0xC0000409`，标准错误是 `TLS pool needs 0x980000 bytes (align 0x200000): GPU VA heap has no free block that large ... GPU VA used 0xf83d90c0 of 0xfe000000 ..., largest free block 0x200000`；同一条命令在不带长派发的驱动上通过 | 长派发切段给每段各分一块根块，根块固定 1 KiB 时装不下一段计算状态，构建器随即接一块 64 KiB，每段因此占掉 65 KiB 的 GPU 地址；这个进程的 VA 堆本来只剩 92.15 MiB，且模型、KV 缓存与计算缓冲已占 3 GiB 以上 | 数 klog 里 64 KiB 的映射：`pg upd#… queued: … prot 2 … alloc FFFF…` 行里 ` n 16 ` 的那些（16 × 4 KiB = 64 KiB）。同一份命令在旧驱动上与长派发驱动上各运行一次，条数之差就是切出的段数——板上 llama-completion 那次是 1242 对 184，差 1058 段，合 66 MiB。不要数 `vm: … kernel object 10000 bytes`：那一类是两个驱动都有的分页结构，新旧都是 6 条 | 根块按上一段的用量定（`panvk_split_root_bytes`），一段只占几 KiB；WLS 的实例数按应用的整个网格算，拆片不再让它换块。见 [design.md](design.md) 的"切段对两处复用的影响" |
| `vkEndCommandBuffer` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，标准错误却没有 `out of device memory` 行 | 同一种失败在这个逻辑设备上已经写过一次，之后只计数（`panvk_priv_bo.c` 的 `panvk_report_alloc_failure`） | 从进程启动处找第一行；或看设备销毁时的汇总行 | 同上 |
| 只有设了 `RK_VK_SPLIT_FORCE_PIECES` 时文本生成退出 `0xC0000409`，标准错误是 `TLS pool needs 0x980000 bytes (align 0x200000): GPU VA heap has no free block that large ... GPU VA used 0xf8c780c0 of 0xfe000000 ..., largest free block 0x600000`；同一份命令不设这个开关时通过 | 强制拆片把每个派发都切成设定的片数、每一张图都切，一张计算图切出上千段；每段的根块与每片的描述符从 64 KiB 的池块里取，第一张图就多占几 MiB 并分散成几十块，堆里最大的连续块落到 6 MiB，2 MiB 对齐的 9.5 MiB TLS 块放不下。缺省路径的段数被速率学习限制住，不会到这一步 | 拆分行的 `reason=forced`；`dispatch split totals` 行的 `cuts` 与不设开关时比较 | 这个开关只给测试用。要运行文本生成时不要设它，见 [design.md](design.md) 的"强制拆片时的地址用量" |

诊断行的字段含义见 [显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）。按"哪一步失败"判读：

| 诊断行里的原文 | 说明什么 | 后续检查 |
|---|---|---|
| `GPU VA heap has no free block that large`，`used` 接近堆上限 | 驱动的 VA 堆真的用完了。看池名：`TLS pool` 是 WLS，`Command pool shared TLS` 是线程栈，`vkAllocateMemory` 是应用自己的分配 | 计算应用同时存活的分配与命令缓冲；WLS 与 TLS 的大小按 [design.md](design.md) 概述一节的表估算 |
| `GPU VA heap has no free block that large`，`used` 远小于上限，`largest free block` 小于请求 | VA 堆碎片化，空闲总量够、连续块不够 | 记下请求大小与最大空洞，查哪类分配在反复建删 |
| `pan_kmod_bo_alloc returned NULL`，上一行是 `D3DKMTCreateAllocation2 failed (nt=0x..., size=...)` | 内核驱动或 VidMm 拒绝建分配 | 按 NTSTATUS 查 GPU 内核驱动日志里同一时刻的行 |
| `pan_kmod_vm_bind returned <n>`，上一行是 `D3DKMTMapGpuVirtualAddress failed` 或 `D3DKMTMakeResident failed` | VidMm 映射或驻留失败，VA 堆本身还有空间 | 同上 |
| `pan_kmod_bo_mmap failed` | `Lock2` 失败。这种失败返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，不是显存不足 | 同上 |

## 原因的依据

- 调试器捕获的异常消息是 `vk::CommandBuffer::end: ErrorOutOfDeviceMemory`。
- 同期 GPU 内核驱动的分页记录都是 `0 rejected`。出错前约 400 次分配的大小与 WLS/TLS 公式逐个相等（五种大小各出现 146、60、59、30、9 次），核对见 [testing.md](testing.md)。
- 建分配、GPU 映射、驻留失败时 kmod 后端都写 `mesa_loge` 行（`lib/kmod/pan_wddm_kmod.c` 的 `wddm_bo_alloc`、`wddm_vm_bind`），而进程的标准错误里一行都没有。`mesa_loge` 在 Windows 上会写到进程的标准错误。录制路径上不写日志的显存失败只有 `panvk_as_alloc`，即驱动自己的 VA 堆（`panvk_priv_bo.c` 的 `panvk_priv_bo_create_labeled`）。
- 按上游做法在 [1 GiB, 4 GiB) 上重放板上的分配序列，VA 堆在这张图录完之前耗尽，失败的是一块 `0x980000` 的 WLS，主机单测复现了这一点。
- 只在多 token 的批次下出错。读提示词每批 16 个 token，经过矩阵乘法着色器，共享内存 32 KiB，每次派发的 WLS 为 9.5 MiB。只生成时每批 1 个 token，经过矩阵向量乘法着色器，共享内存小得多 `[推断]`。TLS 的 152 MiB 来自哪个着色器的寄存器溢出没有核实。

## 命令缓冲录制中会记显存不足的地方

以下各处最终都落到池的分配，池再调 `panvk_priv_bo_create_labeled` 建 BO。失败时都会写一行诊断。

| 位置 | 分配什么 |
|---|---|
| `panvk_cmd_alloc_from_pool`（`panvk_cmd_alloc.h`）`[参考: src/panfrost/vulkan/panvk_cmd_alloc.h:13-31]` | 描述符池（描述符、推送常量、TSD、驱动描述符集）与 `TLS pool`（WLS）。失败时在命令缓冲上记错误 |
| 命令流块 `alloc_cs_buffer`（`csf/panvk_vX_cmd_buffer.c`） | 命令流池的 64 KiB 块。失败后命令流构建器失效，`vkEndCommandBuffer` 与 `flush_sync_points` 记错误 |
| `emit_tls` 的 `get_shared_tls`（`csf/panvk_vX_cmd_buffer.c`） | 命令池共用的 TLS 块，在 `vkEndCommandBuffer` 里分配 |
| 派发、描述符、推送常量的准备函数 | 这些函数返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 前，错误已由池分配记在命令缓冲上（`panvk_vX_cmd_desc_state.c`、`panvk_vX_cmd_push_constant.c`）`[参考: src/panfrost/vulkan/panvk_vX_cmd_desc_state.c:127-354、panvk_vX_cmd_push_constant.c:49]` |

`panvk_priv_bo_create_labeled` 的四步在 Windows 上的对应与差别：

| 步骤 | Windows 上 | 与 Linux 的差别 |
|---|---|---|
| 建 BO | `D3DKMTCreateAllocation2`，失败时 kmod 后端写 NTSTATUS | kmod 后端不限 BO 个数；大小按 4 KiB 取整 |
| CPU 映射（可映射的池） | `Lock2`，失败返回 `VK_ERROR_OUT_OF_HOST_MEMORY` | 无 |
| 取 VA | 驱动自己的 VA 堆，正常是一个 4 GiB 窗 | Linux 上一般是 [32 MiB, 4 GiB)，多出约 1 GiB `[推断]` |
| GPU 映射 | `MapGpuVirtualAddress` 加首次 `MakeResident`，失败时 kmod 后端写 NTSTATUS | 无 |

这四步在 `lib/kmod/pan_wddm_kmod.c` 的 `wddm_bo_alloc`、`wddm_bo_mmap`、`wddm_vm_bind` 与 `panvk_vX_device.c` 的堆初始化里。

## 设备丢失后销毁设备时停在 `vk_pipeline_cache.c` 的断言

现象：设备丢失后进程退出前打印

```
ERROR: vkWaitForFences -> VK_ERROR_DEVICE_LOST (-4) in step 'vkWaitForFences'
Assertion failed: cache->object_cache->entries == 0, file .../vk_pipeline_cache.c, line 680
```

原因：`vk_pipeline_cache_destroy` 对内建设备缓存（`weak_ref` 为真，`panvk_vX_device.c` 建设备时建的那一个）要求表已空——表里是着色器对象，对象在最后一个引用释放时自己摘掉。设备丢失之后应用仍可以销毁对象（规范允许），但**跳过的对象会留在表里**，销毁设备时断言就停在那里。这不是驱动的缺陷：驱动的销毁顺序是对的，是调用方在设备丢失那条路径上没有销毁自己建的对象。

判断方法：看断言前面的 `step`。是 `vkWaitForFences` 一类提交后的等待时，查那个测试项自己建的管线、着色器模块、描述符池与查询池是否在失败路径上销毁了。

处理：`mesa/tests/vkcompute/vkcompute.c` 的 `-split` 与 `-long` 两项把各自的对象登记在 `g_obj[]` 里，`cleanup_device` 在销毁设备之前统一销毁（`destroy_test_objects`）。写自己的测试程序时同样处理：失败路径上的设备对象要在 `vkDestroyDevice` 之前销毁。

## 设备丢失时日志里没有原因行

`vkWaitForFences`、`vkQueueSubmit` 返回 `VK_ERROR_DEVICE_LOST`（-4）时，原因行由第一次报出设备丢失的那条路径写。逐条核对如下。

| 返回 `VK_ERROR_DEVICE_LOST` 的位置 | 是否写原因 |
|---|---|
| `csf/panvk_vX_gpu_queue.c` 的 `gpu_queue_check_status`（WDDM 状态核查钩子在 `csf/panvk_vX_gpu_queue_wddm.c`） | 写：`group state: hContext=…, err=…, state=…, fatal_queues=…`；子队列命令流出错时写 `CS_FAULT` |
| 同文件的建组与初始化子队列 | 写：`panvk_errorf` 带一句说明 |
| `panvk_vX_device.c` 的 `panvk_device_check_status` | 写：`vm state: not usable`；队列那一路的原因在 `gpu_queue_check_status` 里 |
| `panvk_vX_query_pool.c`、`csf/panvk_vX_bind_queue.c`、`gpu_queue_submit` 的入口 | 不写：队列或设备已经标记丢失，原因在标记时写过（`vk_queue_set_lost`、`vk_device_set_lost`） |
| `lib/kmod/pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu`：进内核等之前读到 TDR 饱和值 | 不写 |
| 同上：等完之后复核读到 TDR 饱和值 | 不写 |
| 同上：`fence_recheck`（分段等待的每次复核）读到 TDR 饱和值 | 不写 |
| 同上：设备已移除（`pan_wddm_kmod_dev_probe_removed`） | 写：`pan_wddm_fence: CPU wait stopped, device removed: …` |
| `vk_wddm_sync.c` 的 `vk_wddm_sync_get_value` 读到 TDR 饱和值 | 不写：调用方也不写，这条路径没有原因行；该路径归 [Win32 外部内存与同步](../../device-memory/win32-external/README.md)（`VK-DEV-W32X`） |

表中判 TDR 饱和值的四行判的是"栅栏读到 `PAN_WDDM_FENCE_TDR_VALUE`"，它表示内核已经因超时复位过设备。开发板上 `benchncnn` 在 `RK_VK_SPLIT=0` 下有一轮 `vkWaitForFences failed -4`、标准错误里没有驱动的行，走的就是这条：单个派发超过 2 秒，内核复位，栅栏置饱和值，等待直接返回设备丢失；同一份命令下一轮通过，说明落点在 2 秒附近。判读时按栅栏值、`dispatch split` 行的 `est_ms` 与内核日志同一时刻的行对照，不要等一行不存在的原因。

## 缓冲到图像的拷贝之后设备丢失

现象：`vkCmdCopyBufferToImage` 所在的提交在 `vkWaitForFences` 或 `vkDeviceWaitIdle` 返回 `VK_ERROR_DEVICE_LOST`，内核驱动日志 `sched counts (persist)` 一行的 `pagefault` 计数增加。目标是最优平铺的图像；同一用例的目标改成线性平铺，或设 `PANVK_DEBUG=noafbc`，就通过。

原因：目标是 AFBC 时拷贝走图形管线，片元着色器按像素坐标读缓冲。这份着色器带了导数就会启动辅助线程，辅助线程按区域之外的坐标读缓冲，读到未映射的地址。算式与两种越界的情形见 [design.md](design.md) 的"缓冲到图像的拷贝"。

开发板实测设备丢失的两组输入，按算式复算：

| 用例 | 区域 | 辅助线程读的偏移 |
|---|---|---|
| `dEQP-VK.api.copy_and_blit.core.buffer_to_image.2d_images.regions`，64×64 的 RGBA8 图像，缓冲 16384 字节 | 第 4 个区域，原点 (29,32)，4×4，行距 16 | 像素 (28,32)：−4，即 `0xFFFFFFFC` |
| `dEQP-VK.glsl.texture_functions.query.texturequerylevels.sampler2darray_fixed_fragment`，100×128、32 层、`Base level: 2`，缓冲 2150400 字节（525 页整） | 最后一个区域，第 2 级第 31 层，25×32，行距 100，起点在缓冲末尾前 3200 字节 | 像素 (25,31)：3200，即缓冲末尾后的第一个字节 |

第二个用例 `Base level` 为 0 与 1 的两轮通过：最后一个区域宽 100 与 50，没有落在区域外的辅助像素。

检查方法：

1. 设 `RK_VK_COPY_DIAG=1` 重新运行，取标准错误里的 `panvk: copy diag:` 行（字段见 [reference.md](reference.md)）与内核驱动日志的 `pagefault:` 行。
2. 按页错误的地址与读写对照下表。

| 页错误 | 判断 |
|---|---|
| 读；地址在 `buffer` 区间的起点加约 4 GiB 处，或紧跟 `buffer` 区间的末尾 | 辅助线程读缓冲。查是什么让这份片元着色器带了导数 |
| 写；地址在某个 `plane` 区间之内或紧跟其后 | 写 AFBC 目标越界。查图像布局与帧缓冲描述符 |
| 读；地址与两个区间都无关 | 查渲染区域没对齐时的预载是否读了没有初始化的 AFBC 头 |

处理：驱动内部的片元着色器不加带导数的代码（`panvk_fs_wants_clip_cull_checks`）。新加的片元着色器降低步骤要带导数时，同样跳过 `info.internal` 为真的着色器。

应用自己的片元着色器加裁剪与剔除距离的判断，但判断不带导数，不因此启动辅助线程（见[裁剪与剔除距离的设计](../../raster/clip-cull/design.md)的"剔除判断不用导数"）。应用的着色器自己用导数或隐式细节层次的纹理采样、又按片元坐标读缓冲时，辅助线程读到区域之外是应用自己要留的余量。设了诊断开关 `RK_VK_CULL_DERIV=1` 时，应用打开 `shaderCullDistance` 后它的每个片元着色器都带导数与辅助线程，只用于对照。

## 间接内存拷贝之后设备丢失

现象：`vkCmdCopyMemoryIndirectKHR` 所在的提交在 `vkWaitForFences` 返回 `VK_ERROR_DEVICE_LOST`，没有页错误。开发板实测（驱动包 30.0.1206.1242，`vkcompute -copyind`，arm64 与 x64 两份探针相同）：`copyind_sizes` 那一次提交之后探针打印 `vkWaitForFences FAILED`，结果行 `RESULT pass=3 fail=0 skip=0 exit=4`；内核驱动日志依次是 `stall kick #64: doorbell 0 (group 4460 queue 2 no progress for 193 ms; firmware re-evaluates SYNC_WAIT)`、`CSG 2 suspend request not acked (group 4460, origin 08, field Ack 30000001 req 30000002, 907061 us, limit 900000 us): escalated to terminate this CSG` 与 `tdr: ResetEngine node 0`。`queue 2` 是计算子队列。

原因：拷贝内核按组数算步长，组数从推常量开头的三个字读；动态组数派发时这三个字没有补写，留着打包时的 0。步长为 0，线程 0 的循环不结束，计算作业也不结束；正在运行的工作组不结束，CSG 的挂起请求就得不到应答。机理与修法见 [design.md](design.md) 的"组数怎样传给内核"。

检查方法：

1. 内核驱动日志里同一调度组先有计算子队列的 `no progress` 行，再有 `suspend request not acked`，其间没有 `pagefault:` 行：作业在跑而不结束，不是访存出错。
2. 主机单测 `panvk_copy_mem_indirect` 的"动态组数"一组核对发作业时推常量里的组数（见 [testing.md](testing.md)）。这一组失败时，看失败行里推常量的组数与 `JOB_SIZE` 是否相同。

处理：`dispatch_precomp` 的动态组数一支调用 `panvk_precomp_emit_dyn_num_workgroups`，三个字一律补写。新加的、组数由命令流算出的预编译派发都经 `dispatch_precomp`，不需要另补。

## 长派发仍超时

拆分打开之后仍然复位，说明某个提交包的实际 GPU 时间仍超过系统的 2 秒超时。按拆分日志的 `src`、`reason` 与学到的速率判读。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 读提示词时进程掉线，系统日志有 `ResetFromTimeout`，或内核驱动日志有作业超时 | 估计偏小：单个包的实际 GPU 时间仍超过 2 s | 标准错误最后几行 `panvk: dispatch split:` 的 `src`、`reason`、`est_ms`；`panvk: dispatch rate learned:` 的 `ps_per_inv` | 按下面三条分流 |
| 拆分行里 `src=default`，实测的 `ps_per_inv` 明显大于 `RK_VK_SPLIT_DEFAULT_US` | 这个着色器还没有实测值，按缺省速率估。速率在命令缓冲重置或销毁时学到，因此同一张图里从头到尾用的是上一张图学到的值，第一张图全按缺省值 | 同一次运行里 `dispatch rate learned` 行的 `ps_per_inv` 与 `default_us` 的比较 | 把 `RK_VK_SPLIT_DEFAULT_US` 调到实测的一档 |
| 拆分行里 `src=shader` | 只有同一二进制别的推送常量的实测值，按它的值乘 `RK_VK_SPLIT_SHADER_FACTOR`（缺省 8）。同一着色器换推送常量可差近一个数量级，倍数不够时就估小 | `dispatch rate learned` 行里同一个 `bin` 有几条不同的 `pc` 与各自的 `ps_per_inv` | 调大 `RK_VK_SPLIT_SHADER_FACTOR` |
| 拆分行里 `reason=first`、`src=default` | 这个着色器二进制还没有实测值、但按缺省速率的估时已经超过目标段长，按整轮等分成至多 16 片。它正常只出现一次：这个二进制学到速率之后按速率估时 | 同一进程里同一个 `bin` 后面几行的 `src` 是否变成 `exact` 或 `shader`。同一个 `bin` 反复出现 `reason=first` 时，说明速率表已满、学到的值查不到，见 [design.md](design.md) 的"速率实测" | 正常现象。片数已经到上限（16 片）而单片仍超过 2 s 时，说明这个着色器比缺省速率估计的还慢得多，只能按下面的 `capped` 处理 |
| 没有拆分行、模型也不大，却仍复位；`totals` 行的 `capped` 为 0 | 估时低于目标段长的第一次运行现在不拆（现行规则）：缺省 1 µs/调用对普通算子偏高，但循环很重的着色器可能每次调用 10 µs 以上，缺省估时偏低 | `dispatch rate learned` 行里这个 `bin` 的 `ps_per_inv` 是否远大于 `default_us`；拆分行里有没有 `src=default` | 先用 `RK_VK_SPLIT_FORCE_PIECES` 让它拆开运行一次、学到速率；或按实测值调大 `RK_VK_SPLIT_DEFAULT_US` |
| 拆分行里 `reason=below_wave` 或 `capped` | 一轮并发本身超过目标段长（`below_wave` 是整个派发不够一轮），或片数被 `RK_VK_SPLIT_MAX_PIECES` 所限（`capped`）。这两种情形再拆也不会让单个包更短 | 拆分行的 `est_ms`、`wave_wgs`、`pieces`、`piece_wgs` | 属于拆不小的情形：`RK_VK_SPLIT_MAX_PIECES` 偏小时调大；一轮本身超过 2 s 时驱动侧没有再拆的办法，见 [perf-fixes/design.md](../../../compute/ai-inference/perf-fixes/design.md) 的"设计选择"里 `DisableGpuTimeout` 一条 |

判读的次序：

1. 先看有没有拆分行。一行都没有时拆分没有生效：查建设备那行的 `arch`、`PAN_WDDM` 与 `split=`，以及 `RK_VK_SPLIT` 是不是 `0`。
2. 再看 `src`。`default` 与 `shader` 都会估小，按上表调开关；`exact` 仍超时时看 `reason`。
3. 最后看 `reason`。`split` 与 `cut` 表示已按估计拆开，仍超时说明实测值本身偏小：用 `dispatch rate learned` 行的 `gpu_us` 除以 `inv`，与拆分行的 `ps_per_inv` 对照。

日志行的字段见 [reference.md](reference.md)。

## 计算慢

先分清是 GPU 本身慢，还是着色器的代码慢。工具是 `mesa/tests/vkperf/`，用法与各测量项见 [vkperf 的测试](../../../compute/ai-inference/bench/testing.md)与 [reference](../../../compute/ai-inference/bench/reference.md)。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| vkperf 的 FP32 从 1 个工作组涨到 4 个以上就不再增长 | 只有一个着色核在执行 | 内核驱动日志的建组行 `masks c <掩码> f <掩码> t 1`、`max <n>/<n>/1`；全局初始化行 `glb: init core_en_mask <掩码>`。本板三个掩码都应是 `50005`，计算核数 4 | 查 Vulkan 驱动的 `pan_compute_core_mask`（缺省全部）与内核驱动建组的核掩码。开发板实测 16 个工作组到 255.7 GFLOPS，占理论值 84%，没有这个问题 |
| vkperf 的读、写带宽远低于 20 GB/s，或某种内存类型明显慢 | GPU 页表属性不对（例如不经 GPU L2）或内存类型映射错 | 比较三种内存类型的 `RESULT bandwidth` 行 | 开发板实测三种类型都是读约 22、写约 23、拷贝约 15.5 GB/s，没有这个问题 |
| GPU 能力正常，llama.cpp 的速度与 GPU 频率成正比，单个算子只有几 GFLOPS | 着色器的代码慢：子组归约编成逐车道循环、寄存器溢出、线程数减半、读指令发出后立刻等结果 | `GGML_VK_PERF_LOGGER=1` 找最耗时的算子；`GGML_VK_PIPELINE_STATS=_` 看对应管线的指令数、循环数、溢出与线程数；`BIFROST_MESA_DEBUG=shaders` 看反汇编 | 子组归约的改进见下一行；溢出与指令调度在 Mali 编译器的寄存器分配与调度里，见 [着色器编译](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC`），Vulkan 驱动没有改 |
| 管线统计的循环数很多（几十个），反汇编里每次 `subgroupAdd` 或 `subgroupShuffleXor` 都是含 `WMASK`、`CLZ`、`CLPER` 的二十多条指令的循环；vkperf 的 `RESULT subgroup reduce` 约 300 ns | Mali 编译器把 `shuffle_xor` 降成逐车道循环，16 车道转 16 轮 | 看 vkperf 的 `RESULT subgroup reduce ... ns_per_warp_reduction=` | 现在的编译器在 Valhall 上把 32 位、掩码为常量的 `shuffle_xor` 发一条 `CLPER`，一次归约约 3 ns |
| 管线统计 `Threads: 1`、`Spills` 几百 | 寄存器超过 32 个时每核线程数减半；超过 64 个时溢出到线程栈，每次溢出与填充都是一次访存 | 同上 | 编译器的寄存器分配问题。应用侧可选寄存器更少的变体，例如 llama.cpp 设 `GGML_VK_DISABLE_MMVQ=1` 改用反量化版矩阵向量乘 |

判读：

- vkperf 的 `RESULT compute` 不到理论值的一半，先查核掩码与 GPU 频率；带宽不到 15 GB/s，先查页表属性。理论值与算法见上面链接的测试文档。
- 速度与 GPU 频率成正比，只说明瓶颈在 GPU 时钟域内，包含着色器执行与 GPU L2 的访存，不能区分两者。用 vkperf 的 `probe` 看读的宽度与工作组大小的影响：开发板实测每线程读 2 字节时只有 12.5 GB/s，4 字节以上与工作组大小无关。
