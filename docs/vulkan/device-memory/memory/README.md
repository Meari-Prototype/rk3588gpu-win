---
id: VK-DEV-MEM
title: 显存与地址映射
paths:
  - mesa:src/panfrost/vulkan/panvk_device_memory.c
  - mesa:src/panfrost/vulkan/panvk_ext_mem_win32.h
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa:src/panfrost/vulkan/panvk_priv_bo.c
  - mesa:src/panfrost/vulkan/panvk_va_budget.h
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/panvk_sparse.c
  - mesa:src/panfrost/vulkan/panvk_sparse_ops.h
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
---
# 显存与地址映射

本模块管 Vulkan 驱动在 Windows 上的显存：`vkAllocateMemory` 背后建 WDDM 分配并映射进 GPU 地址空间，`vkMapMemory` 做 CPU 映射，外部内存只有按 NT 句柄导入 D3D11 共享纹理一条路。

上游 PanVK 的这部分（`panvk_device_memory.c` 里建 BO、取地址、映射、CPU 指针的框架）不变。本项目为 Windows 改的是底下 kmod 后端的实现，以及几个明确不支持的入口。

## 职责

- 负责：`vkAllocateMemory`、`vkFreeMemory`、`vkMapMemory` 的 Windows 实现；GPU 虚拟地址堆与区间；WDDM 分配的建、映射、驻留与释放；按 NT 句柄导入 D3D11 共享纹理；显存分配失败的诊断行。
- 不负责：`CreateAllocation2`、`MapGpuVirtualAddress`、`Lock2` 的调用细节与内核侧应答，归 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）。
- 不负责：提交前在 GPU 侧等分页点，归 [同步对象](../sync/README.md)（`VK-DEV-SYNC`）；显存让出与收回，归 [D3D 用户态驱动 › 显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)（`D3D-RES-OFFER`）；提交与设备丢失，归 [Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）。

## 地址与映射的总体做法

三条规则决定本模块的全部实现，细节见 [design.md](design.md)：

- GPU 虚拟地址由驱动自己管：逻辑设备的 VM 不含 `AUTO_VA` 标志，每块映射的地址由驱动从自己的地址堆取显式值。Windows 后端把可用区间报告为 [1 GiB, 4 GiB)，并把这一段向 VidMm 预留，使同进程其它设备的自动选址不落进来。
- 映射按指定地址做：`pan_kmod_vm_bind` 的 MAP 在 Windows 后端落到 `D3DKMTMapGpuVirtualAddress`，返回的地址必须等于请求的地址。
- 外部内存只支持导入：`VK_KHR_external_memory_win32` 的 `D3D11_TEXTURE_BIT` 一位；fd 方式的导入与导出全部拒绝。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_device_memory.c` | `vkAllocateMemory`、`vkFreeMemory`、`vkMapMemory`、fd 入口的拒绝、NT 句柄导入与 `vkGetMemoryWin32HandlePropertiesKHR`。fd 拒绝、解除映射换口、NT 句柄导入是本项目补丁，其余上游 |
| `src/panfrost/vulkan/panvk_ext_mem_win32.h` | 外部内存导入的判定（句柄类型、线性可用格式表、行距、分配大小按页比）与拒绝原因文字。本项目新增，只依赖标准头，主机单测直接包含 |
| `src/panfrost/vulkan/panvk_image.c` | 外部内存图像的创建检查与按导入行距重建线性布局。本项目补丁 |
| `src/panfrost/vulkan/panvk_priv_bo.c` | 驱动私有 BO 的建与拆；分配失败的诊断行与销毁时的汇总行。解除映射换口与两种日志行是本项目补丁 |
| `src/panfrost/vulkan/panvk_va_budget.h` | 诊断行的拼装、WLS 复用环。本项目新增，只依赖标准头，主机单测直接包含 |
| `src/panfrost/vulkan/panvk_device.h`、`panvk_vX_device.c` | 地址堆 `panvk_as_alloc` 与 VM 创建。上游代码；堆区间与峰值记录是本项目补丁 |
| `src/panfrost/vulkan/panvk_sparse.c` | 稀疏对象的段、设备稀疏上下文、黑洞映射与页表更新入口；Linux 的通用黑洞绑定。详见[稀疏绑定与驻留](../sparse/README.md)。本项目补丁 |
| `src/panfrost/vulkan/panvk_sparse_ops.h` | 稀疏绑定的换算：微块行段、NULL 段的黑洞拆分、段的 4 KiB 核对。本项目新增，仅依赖标准头，主机单测直接包含 |
| `src/panfrost/vulkan/panvk_physical_device.c` | 内存堆与内存类型、系统内存大小、外部内存查询侧的 Win32 句柄类型。本项目补丁，其余上游 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 稀疏特性的 Windows 开关（`panvk_has_sparse_binding` 与不报时的原因行）与外部内存扩展。本项目补丁 |
| `src/panfrost/lib/kmod/pan_wddm_kmod.c` | WDDM 分配的建与毁、按指定地址映射、驻留、`Lock2`/`Unlock2`、用户 VA 区间与预留、NT 句柄导入。本项目新增的后端实现 |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 排障

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 日志 `…reason: allocationSize is larger than the shared allocation`，交换链图像导入被拒 | 共享分配的大小是 KMD 按 4 KiB 向上取整后的大小，而导入侧按请求字节数比较，两者相差不足一页 | 看同一行的 `bytes wanted` 与共享分配的表面描述；差值是页内余量 | 分配大小按页比，见 [design.md](design.md) 的"导入与导出" |
| 应用报告 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，内核侧没有任何拒绝记录 | 驱动自己的 GPU VA 堆耗尽时内核侧不参与判定，堆里的每一块都对应一块已建的分配 | 找 `MESA: error: panvk: out of device memory` 一行，看哪一步失败与当时的 VA 已用量、最大空洞；设备销毁时的汇总行写明峰值 | 按 [reference.md](reference.md) 的"分配失败的诊断行"逐字段判断；VA 用量来源见 [design.md](design.md) 的"GPU VA 的用量" |
| 日志 `MESA: error: panvk: out of host memory: … the host allocator returned NULL for the 248-byte pan_wddm_kmod_bo object …`，应用收到 `VK_ERROR_OUT_OF_HOST_MEMORY` | 建 BO 时 kmod 后端自己的对象从应用给的主机分配器分不出来；没有调用内核，GPU 内存与地址堆都没有不足 | 看这一行的对象名与字节数；应用自带分配回调时查回调为什么返回空指针 | 属应用或系统的主机内存问题；行的格式见 [reference.md](reference.md) 的"分配失败的诊断行" |
| 日志 `D3DKMTLock2 failed` 而分配创建成功 | WDDM 的 CPU 映射只支持整 BO，且要 VidMm 先把分页内容准备好 | 看 `D3DKMTLock2 failed (nt=0x…)` 一行的 NTSTATUS | 由 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)处理 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[计算](../../commands/compute/README.md)（`VK-CMD-COMP`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[硬件呈现](../../wsi/hw-present/README.md)（`VK-WSI-HWP`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：地址堆与区间、一次 `vkAllocateMemory` 的流程、CPU 映射、导入与导出、稀疏绑定、设计选择。
- [reference.md](reference.md)：内存堆与内存类型、诊断行的格式与字段、拒绝日志、支持的句柄与格式。
- [testing.md](testing.md)：主机单测与板上验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| GPU VA 堆 | 驱动自管的 GPU 虚拟地址区间，`panvk_as_alloc` 从它分配显式地址 |
| 分配 | WDDM 的显存分配对象，`D3DKMTCreateAllocation2` 建出，本模块的一块 BO 对应一块分配 |
| 显式映射 | 由驱动指定 GPU 虚拟地址的映射；相对的自动选址由 VidMm 决定 |
| 预留 | 向 VidMm 声明一段 GPU 虚拟地址由驱动使用，系统的自动选址不落进这段 |
| 分页点 | 系统的换页操作在分页栅栏上推进到的取值，映射与首次驻留各产生一个 |
| 行距 | 线性图像一行占的字节数 |
| WLS | 计算派发的工作组共享内存 |
| TLS | 线程栈 |
