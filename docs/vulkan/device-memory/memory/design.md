# 显存与地址映射的设计

本文件写 GPU 地址堆与区间、一次 `vkAllocateMemory` 的流程、CPU 映射、外部内存的导入与拒绝、稀疏绑定，以及各处的设计选择。

术语见 [显存与地址映射](README.md)（`VK-DEV-MEM`）的术语表。以下 `panvk_device_memory.c`、`panvk_priv_bo.c`、`panvk_va_budget.h`、`panvk_vX_device.c`、`panvk_image.c`、`panvk_physical_device.c`、`panvk_ext_mem_win32.h` 指 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/` 下的文件，`csf/panvk_vX_cmd_buffer.c` 指该目录 `csf/` 下，`pan_wddm_kmod.c` 指 `src/panfrost/lib/kmod/` 下。

## 概述

数据结构有三层：

- 一块 Vulkan 内存是 `struct panvk_device_memory`：一个 `pan_kmod_bo` 加 CPU 地址与 GPU 地址。`vkAllocateMemory` 建出它，`vkBindImageMemory`、`vkBindBufferMemory` 从它取得 GPU 地址。
- 每个逻辑设备的地址堆是 `struct panvk_device` 的 `as` 成员：`simple_mtx_t lock`（`as.lock`）保护 `struct util_vma_heap heap`，另有区间的 `as.start`、`as.size` 与已用量峰值 `as.peak`；五类分配失败的计数在同结构体的另一成员 `alloc_diag.count[...]`。
- kmod 侧的对象是 `pan_kmod_vm` 与 `pan_kmod_bo`。WDDM 的 GPU 地址空间每进程一张，`pan_kmod_vm` 退化为分页队列加栅栏簿记，没有独立的 VM 句柄。

依赖 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）：建分配、按地址映射、驻留、CPU 映射、VA 区间与预留都在该模块。原因是这些调用决定错误分类、分页点与日志措辞，本模块只按 Vulkan 语义调用它们。

被缓冲、图像、命令缓冲与计算派发依赖：所有要 GPU 访问的内存都从本模块的地址堆取显式地址，地址取不到时这些模块也无法创建资源。

## GPU 地址由驱动自己管

上游 v10（CSF 架构）本来就让驱动自己管 GPU 虚拟地址：逻辑设备的 VM 不含 `AUTO_VA` 标志，所有 GPU 映射的地址由驱动从自己的地址堆取显式值，取地址在锁内经 `util_vma_heap`。

Windows 上这条约定落到 WDDM 的落实方式：

| 项 | 做法 |
|---|---|
| 用户 VA 区间 | kmod 后端把可用 GPU 虚拟地址报告为一个 4 GiB 窗：正常是 [4 GiB, 8 GiB)，退路生效后是 [1 GiB, 4 GiB)，由 `wddm_dev_query_user_va_range` 返回 |
| 为什么是这个区间 | KMD 的预留区 [2 MiB, 258 MiB) 不允许用户模式映射；VidMm 在没有 Vulkan 设备的进程里多在 [0x10000, 1 GiB) 选址。4 GiB 以上的整窗两边都避开，KMD 报告 48 位 VA 也够用。每个逻辑设备的堆整段落在一个 4 GiB 窗口里，因此报的是窗而不是全部可用地址。4 GiB 以上的预留或第一次映射失败时退回 [1 GiB, 4 GiB)，这一段同样避开上述两区。系统的选址规则见 [dxgkrnl 的用户态 GPU 地址与 CPU 映射](../../../external/dxgkrnl/paging-segments.md#用户态的%20GPU%20地址与%20CPU%20映射) |
| 向 VidMm 预留 | 逻辑设备建 VM 时把这段向 VidMm 预留，用的调用是 `D3DKMTReserveGpuVirtualAddress`，类型为 NoAccess。同进程别的设备按地址 0 映射时，系统的自动选址因此不会落进这段 |
| 预留按进程共用 | 同一进程同一适配器的多个逻辑设备共用一份地址池。每个设备取一个 4 GiB 对齐、位于 4 GiB 以上的整窗：第一个 [4 GiB, 8 GiB)，之后依次取下一个空窗，销毁后放回的窗优先复用；每个设备的堆是 [窗起点 + 32 MiB, 窗起点 + 4 GiB)。窗口按需预留（建 VM 时才开窗），引用计数记在共用结构上，最后一个设备销毁时逐个整窗放掉；同一进程同一适配器最多 64 个窗，占 [4 GiB, 260 GiB)，全部落在 GPU 地址的前 512 GiB 里（原因见[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)的"窗口个数与分尽"一行）。4 GiB 以上的预留失败时，本进程本适配器退回 [1 GiB, 4 GiB) 的整段预留与切分 |
| 预留的验证与退路 | 预留处于"未验证"状态时，第一次映射在锁内做：成功即置为生效；失败且没有别的 VM 引用时放掉整池、按原参数重试一次，并把本进程本适配器记为已退回 [1 GiB, 4 GiB)，之后建的设备走整段预留与切分（每个进程每个适配器只走一次退路）；别的 VM 在用时保住整池，失败仍然上报 |
| 驱动堆的区间 | PanVK 用 `pan_clamp_to_usable_va_range` 把下界 32 MiB、上界 4 GiB 收进后端报告的区间。Windows 上 kmod 报的是一个 4 GiB 窗，正常情况下 clamp 后的堆是 [4 GiB, 8 GiB)，实际分到哪一窗由 kmod 在建 VM 时定，建完用 `pan_wddm_kmod_vm_explicit_va_range` 取回，即上表分到的整窗。退路生效后区间回到 [1 GiB, 4 GiB)，堆按 [1 GiB, 4 GiB) 的子区间切分（第一个设备 2.5 GiB，之后取余量的一半）。用 4 GiB 以上的地址时：v10 描述符的地址字段除一处外都放得下 48 位地址——Local Storage 里 TLS 基址 48 位（存 ptr>>8）、WLS 基址 64 位，其余最窄 48 位；着色器侧未发现按 32 位截断地址的代码；KMD 报 48 位 VA。例外是混合描述符里混合着色器的入口地址：只存低 32 位，高 32 位由硬件取片元着色器的地址，两者必须在同一个 4 GiB 区间里（`emit_blend_desc` 的断言）。WLS 区间不得跨 4 GiB 边界（`pan_emit_tls` 的断言，发布构建里断言不在、越界即硬件按错地址访问）。每个设备的堆整段落在一个 4 GiB 对齐窗口里，WLS 与混合着色器这两条都自然满足，`pan_desc.c` 不用改（`lib/pan_desc.c`、`genxml/v10.xml` 的 Local Storage 与 Blend Shader、`panvk_vX_blend.c`）。这两条只约束首窗 `as.heap` 里的着色器 BO 与 WLS，它们都由 `panvk_priv_bo` 与着色器从首窗分配；应用数据不受这两条约束：应用的 `vkAllocateMemory` 与 D3D12 应用堆的地址可以落在首窗之外的数据窗里（下一行）。命令流里的地址寄存器：地址放在 64 位的寄存器对里，要按 64 位写（`cs_move64_to`）、按 64 位加（`cs_add64`）。32 位的写法只能用于计数、标志与长度。上游有两处不满足：片元子队列调用"翻转 FBD 里 provoking vertex 位"的函数时，把函数地址存进 `uint32_t`；描述符环形缓冲的指针只加低 32 位，靠环的地址按两倍环大小对齐来保证不进位。第一处在堆移到 4 GiB 以上后，让 CALL 落到低 4 GiB 的未映射地址，命令流取指页错误、设备丢失。两处都改为 64 位，函数地址由纯函数 `panvk_cs_fn_addr` 计算，单测 `panvk_cmd_gs_params` 用板上的函数表地址 0x1ffff4000 核对（`csf/panvk_vX_cmd_draw.c`、`csf/panvk_vX_gpu_queue.c`）。开发板实测：4 GiB 以上的预留与映射正常，Godot 首次运行与 Ollama 通过，vkgeom 没有页错误；Blender 在片元子队列函数地址未按 64 位写时于第 11 秒设备丢失，片元命令流读 0xffff4040。 |
| 应用数据的数据窗 | 应用的 `vkAllocateMemory` 与 D3D12 应用堆（[GPU 地址](../../../d3d12/memory/gpu-va/design.md)的"两个地址堆与分界判据"）经 `panvk_as_alloc_data` 取地址：先从数据堆 `as.data_heap` 取，取不到时向 kmod 扩一个 4 GiB 数据窗（`pan_kmod_vm_add_va_window`，单设备最多 `PANVK_AS_DATA_WINDOW_MAX` 即 4 个，扩窗失败按 1、3、7 … 255 次退避），数据堆不可用或用尽时退回首窗。每窗底部 64 KiB（`PANVK_AS_DATA_WINDOW_GUARD`）不灌进数据堆，相邻两窗的空洞因此不会被 `util_vma_heap` 并成一段、分配不会跨窗。取址次序与释放分账是 `panvk_va_budget.h` 的纯函数 `panvk_va_alloc_app`、`panvk_va_free_app`（释放先判 D3D12 回放的预留范围，再判数据窗，其余还首窗）。驱动内部对象始终只从首窗分配 |
| 按指定地址映射 | `pan_kmod_vm_bind` 的 MAP 操作在 wddm 后端落到 `D3DKMTMapGpuVirtualAddress`，`BaseAddress` 填请求的地址。返回值必须等于请求值；不等说明后端语义被破坏，按失败处理 |
| 自动选址的退路 | 请求 `AUTO_VA` 时 `BaseAddress` 填 0，由 VidMm 选址并回填。这是后端保留的退路，PanVK v10 不采用 |
| 一块分配多个映射 | 同一块分配可以映射到多个 GPU 虚拟地址；驱动内部的双映射（环形缓冲）靠这一条 |
| 解除预留区里的映射 | 区间已向 VidMm 预留时不能按段调 Free：预留里的映射不是分配的块起点，Free 会返回 `0xC000000D`。改用 `hAllocation = 0` 把同一段重新映射成 NoAccess，这一段仍属预留，自动选址不会选进来 |

`sparseAddressSpaceSize` 取后端报告的这段区间的大小，Windows 上为 4 GiB（一个整窗）。

范围：一台机器上同一适配器的 VA 空间由同一份地址池分出。每个逻辑设备占一个 4 GiB 窗，同一进程同一适配器最多 64 个；第 65 个设备的 VM 无法创建，`vkCreateDevice` 返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，日志写 `all 64 GPU VA windows of this process are in use`。退路生效后改为 [1 GiB, 4 GiB) 的子区间切分，分尽时日志写 `has no free range left for another logical device`。

## GPU VA 的用量

Windows 上每个逻辑设备的 VA 堆约 4288 MiB（一个 4 GiB 窗减去 32 MiB 下界），退路生效时是 2.5 GiB 的第一个子区间。堆里的每一块都对应一块已建的 WDDM 分配，因此 VA 耗尽时内核侧没有任何拒绝记录，只有本模块的诊断行。

| 用户 | 每块大小（本板） | 存活多久 |
|---|---|---|
| 应用的 `vkAllocateMemory` | 应用定，例如模型缓冲 1011 MiB | 到 `vkFreeMemory` |
| 命令缓冲的描述符池、命令流池 | 64 KiB 一块 | 到命令缓冲重置 |
| 计算派发的 WLS（工作组共享内存） | 按 2 的幂取整的共享内存 × 每核实例数 × 19；32 KiB 的矩阵乘法为 9.5 MiB | 到命令缓冲重置 |
| TLS（线程栈） | 每线程栈 × 2048 × 19；4 KiB 栈为 152 MiB | 到命令池销毁或重置时放资源 |

- 19 是核号范围：本板 `shader_present` 为 `0x50005`，实际核号 0、2、16、18，硬件按核号为每核保留一份，中间缺的核号也占地址。核号范围按 `util_last_bit` 计算，见 `pan_query_core_count`（`src/panfrost/lib/pan_props.c`）[参考: src/panfrost/lib/pan_props.c:34-48]。
- WLS 的总大小是共享内存取整后乘每核实例数乘核号范围，见 `pan_calc_total_wls_size`（`src/panfrost/lib/pan_desc.h`）[参考: src/panfrost/lib/pan_desc.h:217-224]。TLS 的总大小见 `pan_get_total_stack_size`（`src/panfrost/lib/pan_scratch.c`）[参考: src/panfrost/lib/pan_scratch.c:57-65]。
- 仅计算子队列的 WLS 按迭代器计分板的格数轮转复用，最多 5 块（`PANVK_WLS_RING_MAX_SLOTS`）；顶点/分块子队列的 WLS 每次派发单独分配一块。复用的安全条件：v10 上计算子队列的每个作业运行前把计分板推进一格，并先等这一格上的旧作业结束，因此同一槽的上一个用户与本次之间至少隔"格数"个作业，必然已经结束。环不跨命令缓冲。分配方式见 [计算 › WLS 的复用环](../../commands/compute/design.md#WLS%20的复用环)。
- TLS 在一个命令池里共用一块，按池见过的最大需求分配；换大块时旧块由仍引用它的命令缓冲保活。
- 上游的做法是 WLS 每次派发一块、TLS 每个命令缓冲一块。按这种做法，一张计算图约 10 个命令缓冲同时存活时，两者合计约 2.9 GiB，加上模型就超出 3 GiB。

## 一次 vkAllocateMemory 的流程

1. 建分配：`pan_kmod_bo_alloc`，wddm 后端调 `D3DKMTCreateAllocation2`，私有数据是 `RKG_ALLOC_PRIV2`，对齐 0 表示按 KMD 的 4 KiB 取整。`NO_MMAP`、`GPU_UNCACHED` 两个 BO 标志映射进分配标志；`ALLOC_ON_FAULT` 不支持，直接拒绝。失败时的错误码与原因行见下文"建 BO 失败的原因与错误码"。
2. 取地址：VM 不含 `AUTO_VA`，从 `panvk_as_alloc_data` 取显式地址（先数据窗，取不到退回首窗，见上表"应用数据的数据窗"）；两处都取不到时写一行诊断并返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。
3. 映射：`pan_kmod_vm_bind` 按立即模式落到 `MapGpuVirtualAddress`。写保护置位；可执行的 BO 才有 Execute 位（GPU 取指需要）；`DriverProtection` 按 BO 标志折算（可执行即只读，未缓存位独立）。
4. 驻留：WDDM 分配缺省不驻留，首次映射时 `MakeResident`，一次即可。
5. 分页点：映射与驻留返回的分页点取最大值记在 VM 上，CPU 不等。提交前由 [同步对象](../sync/README.md)在 GPU 侧等待。
6. 释放：`vkFreeMemory` 反解映射再 `DestroyAllocation2`。`Flags` 为 0 时 VidMm 推迟销毁、VA 随分配一起回收；区间已向 VidMm 预留时按上一节的 NoAccess 重映射处理。

驱动内部的私有 BO（描述符池、着色器、printf 缓冲等）经过同一条路：`panvk_priv_bo` 同样从 `panvk_as_alloc` 取显式地址并按立即模式映射。PanVK 在 Windows 上不导入外部分配，它的 BO 全部自建、导出已禁。后端为 D3D 用户态驱动提供的导入与三态销毁归 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)。

## 建 BO 失败的原因与错误码

Vulkan 驱动里建 BO 的调用点共 5 处：应用的 `vkAllocateMemory`、私有 BO、描述符环形缓冲、命令流跟踪缓冲、稀疏绑定的空洞 BO。它们都调 `panvk_priv_bo.c` 的 `panvk_kmod_bo_alloc`，失败时的计数、原因行与错误码只在这一处决定。

`panvk_kmod_bo_alloc` 调 `pan_kmod_bo_alloc_why`，kmod 后端把失败的原因作为数据交回（`struct pan_kmod_alloc_failure`，见 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/reference.md)的"建分配失败的原因"）。本模块按原因处理，不解析后端的日志：

| 后端给的原因 | 计数种类 | 原因行 | 交给调用方的错误码 |
|---|---|---|---|
| 主机内存不足：后端自己的对象从主机分配器分不出，没有调用内核 | `bo_alloc_host` | `panvk: out of host memory: …`，写分不出的对象与字节数 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| 内核调用返回失败或没有给句柄 | `bo_alloc` | `panvk: out of device memory: …`，写内核调用名与 OS 状态 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 后端不支持请求的参数 | `bo_alloc` | `panvk: out of device memory: …`，写不支持的参数 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 后端没有给原因（Linux 的两个后端） | `bo_alloc` | `panvk: out of device memory: …`，写后端没有给原因 | `VK_ERROR_OUT_OF_DEVICE_MEMORY`，再由 `panvk_error` 按 `errno` 判断 |

- 调用方把错误码交给 `panvk_kmod_error` 或 `panvk_kmod_errorf`：内核设备已移除时返回 `VK_ERROR_DEVICE_LOST`，否则返回这个错误码。
- 主机内存不足与内核拒绝分开计数。原因：每种失败只写第一次，合在一起计数时，先出现的一种会使另一种的原因行不再写出。
- 后端给了原因时，`panvk_kmod_bo_alloc` 把 `errno` 清零。PanVK 交给 kmod 的分配器在主机分配失败时把 `errno` 置成 `-ENOMEM`，`panvk_error` 见到这个值就把任何错误码改成 `VK_ERROR_OUT_OF_HOST_MEMORY`。不清零时，不经 `panvk_error` 返回的调用方（稀疏绑定队列里取空洞 BO 的两处）会把这个值留给线程里下一次不相干的 `panvk_error`；更早留下的值也会把一次内核拒绝改成主机内存不足。
- 空洞 BO 只在第一次用到时建一次，失败后不重试。建它失败时的错误码存在 `struct panvk_device` 的 `sparse_mem.blackhole_error`，此后每次 `panvk_map_to_blackhole` 都返回同一个错误码。
- 池分配没有 `VkResult` 返回值，`panvk_mempool.c` 仍把私有 BO 的 `VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_DEVICE_LOST` 经 `errno` 带给调用方的 `panvk_error`。

开发板实测：一致性测试让应用的主机分配器逐次失败，轮到 0xa00000 字节私有 BO 的 `pan_wddm_kmod_bo` 对象（248 字节）时，`vkCreateDevice` 返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，用例通过。

## CPU 映射

- `vkMapMemory` 经 `pan_kmod_bo_mmap` 落到 `D3DKMTLock2`：只支持整 BO 映射，映射恒为写合并（WC）。同一 BO 的重复映射返回同一指针（后端缓存），解锁在释放 BO 与让出时做。
- 解除映射：上游用 `os_munmap`，Windows 上换成 `pan_kmod_bo_munmap`，由 wddm 后端落到 `Unlock2` 并清掉自己缓存的映射。`vkFreeMemory` 与调试映射两处都换。
- `bo_get_mmap_offset` 入口不支持，调用到会写一行错误：CPU 映射一律经 `Lock2`。

## 导入与导出

本模块的导入导出分两部分：交换链图像的导入在本节；六种 Win32 句柄的完整导入与导出归 [Win32 外部内存与同步](../win32-external/README.md)，来源判定、布局重建与导出的私有数据见[它的设计](../win32-external/design.md)。fd 方式的两条仍在本模块拒绝。

### 按 NT 句柄导入 D3D11 共享纹理

窗口系统把每张交换链图像做成 D3D11 共享纹理（`MISC_SHARED_NTHANDLE`），本模块按 NT 句柄把它导入成一块不拥有底层分配的 BO。导入后仍然从地址堆取 GPU 地址并映射，渲染直接落在 D3D11 纹理里。

交换链这一路只用一种句柄与一类格式，是完整判定表的子集：

| 项 | 交换链这一路 | 拒绝时返回 |
|---|---|---|
| 句柄类型 | `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT` 一位。NT 句柄由 kmod 的 `pan_wddm_kmod_bo_import_shared` 以 NT 导入档打开 | `VK_ERROR_INVALID_EXTERNAL_HANDLE` |
| 句柄与名字 | 非空 NT 句柄，交换链不按名字给出 | 同上 |
| 格式 | 线性可用表的 8 种，按导入侧的 DXGI 格式对照 | 同上 |
| 行距 | 导入纹理的 `Pitch` 为 64 的整数倍，且不小于按宽度计算出的最小行距 | 同上 |
| 分配大小 | 不看 `allocationSize`：内存对象的大小取共享分配按 4 KiB 取整后的大小 | — |

- 线性可用表在 `panvk_ext_mem_win32.h` 的 `panvk_ext_mem_win32_formats`，每行是 VkFormat、DXGI_FORMAT、每像素字节数三件套。
- 图像侧的检查在 `vkCreateImage`：交换链的外部内存图像必须是 `VK_IMAGE_TILING_LINEAR`，格式在表里；传入显式平面布局时行距要合规。带 D3D 纹理句柄的其它图像另收 `OPTIMAL`，见[Win32 外部内存与同步的设计](../win32-external/design.md#导入纹理的格式与布局)。
- 规范要求 `D3D11_TEXTURE` 一类句柄导入时忽略 `allocationSize`、向系统查询大小 [参考: ext-src/vulkan-docs/chapters/memory.adoc:1416-1423]。纯函数 `panvk_ext_mem_win32_import_size` 对这一类取共享分配按页取整后的大小，与 kmod 打开得到的 BO 同一口径；共享分配的大小是建分配时的请求字节数，KMD 按 4 KiB 向上取整建成分配。
- 被拒时既没有取地址，也没有映射，只释放 BO；最后一次释放 BO 时关掉这次打开的资源句柄。
- 扩展只在 Windows 挂上，且要求设备报告 Vulkan 1.1。

线性图像的行距取自导入的纹理，不按宽度重算。

- 导入时把私有数据里的宽度、高度、行距、DXGI 格式与分配大小记在这次分配的内存对象上（`panvk_device_memory` 的成员 `win32_import`，结构与读写函数在 `panvk_ext_mem_win32.h`）。
- 带 D3D 纹理句柄的 `LINEAR` 图像在 `vkCreateImage` 时按建侧的共享线性行距落位；`vkBindImageMemory` 从所绑定的内存对象读出导入描述，按它用 `pan_wddm_shared_layout` 重算布局，与建图时的布局不同、或布局总长装不下导入的分配时写原因拒绝，返回 `VK_ERROR_UNKNOWN`（规则见[Win32 外部内存与同步的设计](../win32-external/design.md#绑定时核对与按描述重算布局)）。
- 记录随内存对象分配与释放，同时持有的导入个数没有上限，也不需要按 BO 查表或加锁。非导入的内存对象清零分配，记录无效，`vkBindImageMemory` 按图像自己的布局绑定。
- 不在 `vkBindImageMemory` 中重新打开句柄取行距，因为那样要多打开一次资源、多关闭一次句柄，日志也会重复一份。

`vkGetMemoryWin32HandlePropertiesKHR` 先真正打开一次共享资源、核对两级私有数据与来源，据此上报 `memoryTypeBits`，再释放这次打开。句柄类型不对或打不开时返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`。`vkFreeMemory` 只关本进程打开得到的句柄，不销毁 D3D 侧的分配。

设备查询侧把六种 Win32 句柄按属性表回答：`vkGetPhysicalDeviceImageFormatProperties2` 与 `vkGetPhysicalDeviceExternalBufferProperties` 各有一处，特性、可导出来源与兼容类型取自同一份属性表。

- `OPAQUE_WIN32` 与 `OPAQUE_WIN32_KMT`：缓冲与图像都可导入、可导出，`exportFromImportedHandleTypes` 为 0。
- `D3D11_TEXTURE`、`D3D11_TEXTURE_KMT` 与 `D3D12_RESOURCE`：可导入、仅专用分配；前两种在缓冲一侧三项为 0。图像查询对这三种另要求 `OPTIMAL` 或 `LINEAR`、有 DXGI 对应的格式。
- `D3D12_HEAP`：可导入，不要求专用分配。
- 图像查询的六种句柄都只收二维，答复的采样数都只有 1。
- 句柄类型为 0、多位与表外类型时回落现有的 fd 规则：Windows 上没有 fd 类型，`externalMemoryFeatures` 为 0，`compatibleHandleTypes` 含请求的类型。

完整的句柄表与逐项判定见 [Win32 外部内存与同步](../win32-external/README.md#内存句柄)。

查询侧只报创建侧接受的句柄类型。应用查到可导出位或可导入位之后，就按这个句柄类型调用 `vkCreateImage` 或 `vkAllocateMemory`；查询侧多报一种，应用就会在创建时被拒（`vkCreateImage` 返回 `VK_ERROR_UNKNOWN`，`vkAllocateMemory` 返回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`）。因此 Windows 上两个查询都不把 `OPAQUE_FD_BIT`、`DMA_BUF_BIT_EXT` 计入可支持的类型，`VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` 平铺也不例外。句柄类型的取法是 `panvk_ext_mem_win32.h` 的纯函数 `panvk_ext_mem_win32_props`、`panvk_ext_mem_query_fd_handle_types` 与 `panvk_ext_mem_query_buffer`，两个查询都调用它们；其它平台的结果与上游相同。两侧的句柄类型用一条 `static_assert` 绑住，不一致就编不过。

图像查询的原因行经 `panvk_errorf` 发给应用注册的调试回调，例如 `VkExternalMemoryTypeFlagBits(0x200) unsupported: Windows has no fd handle types, and the Win32 handle types are answered one at a time`。

外部信号量与外部栅栏的查询（`vkGetPhysicalDeviceExternalSemaphoreProperties`、`vkGetPhysicalDeviceExternalFenceProperties`）由 Vulkan 公共运行时按同步类型的导入与导出回调计算。Windows 上时间线类型有 Win32 回调，栅栏有共享栅栏类型；两个查询对 `OPAQUE_FD_BIT` 与 `SYNC_FD_BIT` 返回的特性为 0，与关闭的 fd 扩展一致，对 `OPAQUE_WIN32` 报告可导入、可导出，见[同步对象](../sync/README.md)。

### fd 方式的拒绝

Windows 不做 fd 方式的外部内存，相关入口全部防御性拒绝：

| 入口 | 行为 |
|---|---|
| `vkAllocateMemory` 以 fd 导入（opaque fd 或 dma_buf） | `VK_ERROR_INVALID_EXTERNAL_HANDLE` |
| `vkGetMemoryFdKHR` | `VK_ERROR_FEATURE_NOT_PRESENT` |
| `vkGetMemoryFdPropertiesKHR` | `VK_ERROR_INVALID_EXTERNAL_HANDLE` |
| `vkCreateImage` 带 fd 句柄类型的 `VkExternalMemoryImageCreateInfo` | `VK_ERROR_UNKNOWN`（`vkCreateImage` 的错误码不含 `VK_ERROR_INVALID_EXTERNAL_HANDLE`） |
| `vkGetPhysicalDeviceImageFormatProperties2` 以 fd 句柄类型查询 | `VK_ERROR_FORMAT_NOT_SUPPORTED` |
| `vkGetPhysicalDeviceExternalBufferProperties` 以 fd 句柄类型查询 | 成功返回，`externalMemoryFeatures` 为 0（不可导入、不可导出） |

对应的扩展在 Windows 关闭：`VK_KHR_external_memory_fd`、`VK_EXT_external_memory_dma_buf`、`VK_KHR_external_fence_fd`、`VK_KHR_external_semaphore_fd`；本体 `VK_KHR_external_memory`、`VK_KHR_external_fence`、`VK_KHR_external_semaphore` 仍打开。除了导入的共享纹理，PanVK 的 BO 全部自建。

## 32 位视频映射

视频单元只认 4 GiB 以下的地址。设备报出视频扩展时，逻辑设备上有一份设备级视频对象（`panvk_video_device.c` 的 `struct panvk_video_device`，存在 `panvk_device` 的 `video` 成员）：kmod 设备、物理设备读到的事实、按需建的映射命令缓冲，以及 kmod 视频一层的日志与设备丢失回调（丢失接 `vk_device_set_lost`）。没有报出视频格式的设备不建这个对象，`video` 为 NULL，普通程序的路径与改动前相同。

- 映射按 `VkDeviceMemory` 一份，记在内存对象的 `video` 三项（`va`、`bytes`、`mapped`）里，第一次被要时在内存对象的 `video.lock` 里建立整个 BO 的映射（`panvk_video_memory_map32`）。几个线程同时要同一块内存的地址时在锁内串行化，只映射一次；映射不持设备锁。锁的零值就是未加锁的状态，经 D3D12 内部接口建出的内存对象不必另做初始化。
- 映射要一条分页队列与它的同步对象：设备上按需建一块视频命令缓冲（`pan_wddm_kmod_video_cmdbuf_create`，存在视频对象里），只为映射的这一步，不用于提交。命令缓冲无法创建或映射失败都不缓存，下一次要地址时重试；每类失败原因在该设备上第一次出现时写一行，写出分配句柄、字节数与设备。
- 交回的地址 = 映射起点加调用方给的偏移。偏移来自缓冲或图像在分配里的位置；地址加偏移到 4 GiB 及以上时返回失败，日志写出映射起点、偏移与和。映射结果为 0 同样按失败处理，不缓存。
- 导入的内存（`VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT` 的共享纹理）照同一规则：映射的是导入的 BO，偏移同样由应用在分配里的位置给出。
- 解映射只在 `vkFreeMemory` 里、释放 BO 之前（`panvk_video_memory_unmap32`）：视频作业按这段地址访问分配，BO 放掉之后地址不再归它。调用前提由 Vulkan 规范保证——应用不得释放仍被提交使用的内存，因此调用时视频单元已不再访问这一段、CPU 也已等到用过它的最后一个作业。设备已丢失时仍然解映射（视频单元已停）；"有等不到的在途作业"由 `pan_wddm_kmod_video_unmap` 自己判定，这时它只摘登记、保留地址。没映射过的内存释放时不调内核。
- 拆逻辑设备：全部内存对象已由应用释放；视频命令缓冲在队列拆完之后、关 kmod 设备之前释放（`panvk_video_device_destroy`），因为它要用 kmod 设备。
- 设备内部的块（公共层的作业槽、colmv 与 AV1 内部面）经同一个函数映射，由公共层的块生命周期管理。

分配的驻留由 3D 一侧在建内存对象时完成（`vkAllocateMemory` 第一次 GPU 映射时 `MakeResident`），映射是 VidMm 在 32 位范围内自选起点的独立块，解映射整块放掉。映射流程的核对在 `panvk_video_memory_test.c`：内核入口换掉，覆盖同一块内存只映射一次、失败两次第三次成功、映射结果为 0、偏移越过 4 GiB、没映射过的内存释放不调内核、映射过的释放恰好一次且在放 BO 之前、两个线程同时要地址，以及设备对象的建与拆。

## 稀疏绑定

稀疏缓冲与稀疏二维图像在 Windows 上各占一段自己的 GPU 地址预留，绑定经页表更新回调落进页表，能力由 `RK_VK_SPARSE` 控制。做法、日志与验证见[稀疏绑定与驻留](../sparse/README.md)（`VK-DEV-SPARS`）。

- 稀疏对象的地址不取自本模块的地址堆：系统要求一次页表更新的目的地址同属一段预留，而地址堆所在的整窗预留里已有普通分配的显式映射。每个对象请 VidMm 选一段 64 KiB 对齐的预留，身份 BO 记在对象上，销毁时随身份 BO 整段放掉。
- 建立时的黑洞映射、`vkQueueBindSparse` 的绑定与供 D3D12 调用的入口都经 `pan_kmod_vm_update_va` 提交，不按立即模式映射。空洞 BO 仍由本模块的私有 BO 路径建，大小取 VM 页大小位图里不超过 2 MiB 的最大页，Windows 后端是 2 MiB。
- `panvk_map_to_blackhole` 是 Linux 路径上的通用黑洞绑定，按通用的 `pan_kmod_vm_op` 批加立即绑定实现，panthor 与 wddm 两条后端经过同一条路；直发 ioctl 的旧路与 `drm_fd`、`vm_id` 字段不存在。Windows 的稀疏对象不经过它。

## 并发与加锁

- 地址堆的分配与释放在 `as.lock` 内进行，读已用量、最大空洞与峰值也在同一把锁内。
- BO 的建、映射、释放由调用方的 Vulkan 外部同步保证串行；后端对同一 BO 的 CPU 映射做缓存，不加锁。
- 分配失败的计数用原子自增，只有第一次失败的那次写诊断行。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 视频解码的 10 位平面格式按硬件 R16_UNORM、RG16_UNORM 采样，只报采样、线性过滤与传输特性，两平面格式不报 `DISJOINT` | 三个格式是 `VK_FORMAT_R10X6_UNORM_PACK16`、`VK_FORMAT_R10X6G10X6_UNORM_2PACK16` 与两平面的 `VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16`；前两个是后者的平面 0 与平面 1，格式特性查询对三者各报一次。解码的转换着色器按缓冲地址读写平面，写入时低 6 位由着色器清零，不用存储视图与颜色附件；规范对 `R10X6` 没有必需特性（`chapters/formats.adoc` 第 3566、3567 行各列为空）[参考: ext-src/vulkan-docs/chapters/formats.adoc:3566]。两平面格式的两个平面排在同一分配里、按固定偏移，因此不报 `DISJOINT`；带 `VK_IMAGE_CREATE_DISJOINT_BIT` 的图像格式查询被拒并写一行原因 | 照上游把这三个 pipe 格式绑成 `VTR_IB`：会报出用不到的存储图像与颜色附件特性，应用据这些特性建存储视图或附件后，低 6 位不会被清零 | `src/panfrost/lib/pan_format.c` 的 `X6R10_UNORM`、`X6R10X6G10_UNORM`、`X6G10_X6B10X6R10_420_UNORM` 三项与同目录 `pan_format.h` 的 `pan_format_get_plane_blocksize`；`panvk_physical_device.c` 的 `get_image_format_features` 与 `panvk_GetPhysicalDeviceImageFormatProperties2` |
| 用户 VA 区间报告为一个 4 GiB 窗（正常 [4 GiB, 8 GiB)，退路 [1 GiB, 4 GiB)） | 每个逻辑设备的堆整段落在一个 4 GiB 对齐窗口里，单个设备的堆从 2.5 GiB 变成 4288 MiB，同时满足 WLS 区间不跨 4 GiB 边界；4 GiB 以上与 GPU 内核驱动的预留区、VidMm 的自动选址区都不重叠 | 固定报告 [1 GiB, 4 GiB)：2.5 GiB 的堆装不下板上 llama-completion 的用量 | `pan_wddm_kmod.c` 的 `wddm_dev_query_user_va_range`；`panvk_vX_device.c` 的堆初始化 |
| 把这段向 VidMm 预留 | 同进程别的设备按地址 0 映射时，系统的自动选址会落进这段里驱动空闲的空洞，两块映射占用同一段地址 | 只传显式地址、不预留 | `pan_wddm_kmod.c` 的 `wddm_vm_share_join` 与 `D3DKMTReserveGpuVirtualAddress` 调用 |
| 预留按进程与适配器共用 | 同一进程的多个逻辑设备各预留一次时，后一个无法获得同一段，地址互相覆盖 | 每个逻辑设备各预留一段 | `pan_wddm_kmod.c` 的 `wddm_vm_share_join` |
| 解除预留区里的映射用 NoAccess 重映射 | Free 只接受分配的块起点，预留里的映射不是块起点，会返回 `0xC000000D` | 按段调 `FreeGpuVirtualAddress` | `pan_wddm_kmod.c` 的预留区重映射 |
| WLS 按计分板格数轮转复用 | 每次派发各分一块时，一张计算图的 WLS 与 TLS 合计约 2.9 GiB，加上模型超出 3 GiB 的地址堆 | 每次派发各分一块 | `panvk_va_budget.h` 的 `panvk_wls_ring_pick` |
| TLS 按命令池共用一块 | 每命令缓冲一块时，10 个命令缓冲就是 1.5 GiB；同一命令池的作业本来就共用一块 TLS，跨命令缓冲共用是同一种用法 | 每个命令缓冲一块 | `csf/panvk_vX_cmd_buffer.c` 的 `get_shared_tls` |
| 分配失败写一行诊断，每种失败只写第一次 | VA 耗尽时内核侧没有拒绝记录；诊断行写明哪一步失败与当时的 VA 用量、最大空洞，排查不必重新运行 | 只返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | `panvk_priv_bo.c` 的 `panvk_report_alloc_failure` |
| 建 BO 失败的原因由 kmod 后端作为数据交回，5 个调用点共用 `panvk_kmod_bo_alloc` | 原因行写的原因与实际原因一致；主机分配失败不写成设备内存不足；错误码不依赖 `errno` 是否被别处清掉或留下 | 各调用点各自写原因行并只按 `errno` 取错误码：主机分配失败时原因行写设备内存不足并指向一行不存在的 OS 状态，两个调用点没有原因行，空洞 BO 第二次用到时错误码变成设备内存不足 | `panvk_priv_bo.c` 的 `panvk_kmod_bo_alloc`；`panvk_va_budget.h` 的 `panvk_format_bo_alloc_failure` |
| 外部内存的分配大小按 4 KiB 页比较 | 导入侧按请求字节数、共享分配按 GPU 内核驱动取整后的大小，两者相差不足一页时直接比较会拒掉合法导入 | 按请求字节数直接比较 | `panvk_ext_mem_win32.h` 的 `panvk_ext_mem_win32_check_size` |
| `is_io_coherent` 按内核报的 `selected_coherency` 取，本平台为假；可缓存的类型要内核报出 `RKGPU_CAP_BO_WB_MMAP` 与 `RKGPU_CAP_BO_CPU_SYNC` 两位才加 | 照上游 panthor 后端的取法；RK3588 不是 IO 一致，开发板实测一致性协议为 NONE。内核此前不报这项能力，表里只有 `0x1` 与 `0x7`，Vulkan 视频的码流缓冲（`HOST_VISIBLE | HOST_COHERENT | HOST_CACHED`）找不到类型，一致性测试 186 条报 `No compatible memory type found`。内核在光圈段分配上按私有标志 `RKG_ALLOC_PRIV_F_CPU_CACHED` 报 `DXGK_ALLOCATIONINFOFLAGS.Cached` 之后，kmod 报 `WB_MMAP` 与 `WB_MMAP_COHERENT`，表里多出 `0x3`（可缓存、不一致，上游语义）与 `0xf`（可缓存且一致）两种。现状：两件事都已落地，`wddm_dev_query_props` 改回传 `wdev->kmd_caps`。第一件是用户态一条缓存指令都不执行：Windows 的用户态不能读 `CTR_EL0`、不能执行 `dc cvac`/`dc civac`，执行了进程就以 `0xC000001D` 退出；粒度取固定 64 字节（RK3588 的 A76/A55 复位值 `CTR_EL0.CWG` 与 `DminLine` 都是 `0b0100`），meson 在 Windows 上选 `cache_ops_windows.c`，`pan_wddm_kmod` 建设备时置 `PAN_KMOD_DEV_FLAG_MMAP_SYNC_THROUGH_KERNEL`，`pan_kmod_queue_bo_map_sync` 因此只排队、不碰用户态缓存指令。第二件是一致性由内核按地址做：WDK 的 `DXGK_ALLOCATIONINFOFLAGS.Cached` 只写非一致段上由 VidMm"在适当的时候"清处理器缓存，常驻的光圈段映射没有那个时机，`DXGK_SEGMENTFLAGS.CacheCoherent` 为 0 又让 VidMm 在光圈段映射时从不要求驱动维护，所以用户态在映射边界经 Escape 0xE12（`RKG_BO_CPU_SYNC`）请内核对它映射里的一段做 clean + invalidate（位置与 Linux 上 panthor 把 `DRM_IOCTL_PANTHOR_BO_SYNC` 交给内核同一处）。两位能力缺一项都不报可缓存映射 | 恒报告 true（依据与硬件事实相反，`HOST_CACHED` 与写合并映射不符）；只放宽 `memoryTypeBits`（视频的码流缓冲要的是一致性测试挑得出的类型，放宽位不能让类型存在）；往 `0x7` 上直接加 `HOST_CACHED`（非一致映射上会读到脏数据） | `pan_wddm_kmod.h` 的 `pan_wddm_kmod_io_coherent` 与 `pan_wddm_kmod_supported_bo_flags`；`pan_wddm_kmod.c` 的 `wddm_dev_query_version` 与 `wddm_dev_query_props`；`panvk_memory_type_rules.h` 的 `panvk_memory_type_table_fill`；`src/util/cache_ops_windows.h` 的固定粒度与 `cache_ops_windows.c`；`pan_wddm_kmod.c` 的 `wddm_flush_bo_map_syncs` 与 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_supported_bo_flags`（两位能力位）；主仓库 `driver/escape.c` 的 `RkgEscBoCpuSync` 与 `driver/escape_calc.h` 的 `RkgEscBoSyncPlan` |
| CPU 映射只经 `Lock2`，不提供 mmap offset | WDDM 的 CPU 映射入口是 `Lock2`，只支持整 BO；`os_mmap` 按 offset 映射在本后端没有对应物 | 造一个假的 offset 入口 | `pan_wddm_kmod.c` 的 `wddm_bo_get_mmap_offset` |
| fd 方式的外部内存一律拒绝 | Windows 没有 fd 与 dma_buf 的对应物；保留防御性拒绝比让入口半实现好 | 只关扩展、入口照上游实现 | `panvk_device_memory.c` 的 fd 入口 |
| 稀疏绑定在 Windows 上打开，每个稀疏对象一段自己的预留 | 页表更新回调要求一次调用的目的地址同属一段 `pfnReserveGpuVirtualAddressCb` 预留；地址堆的整窗预留里已有普通分配的映射，在其中做页表更新没有依据。每对象一段的做法 D3D11 的平铺资源已在开发板上用过 | 仍从地址堆取地址、在整窗预留里做页表更新 | `panvk_sparse.c` 的 `panvk_sparse_reserve`；`pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_alloc_gpu_va` |
