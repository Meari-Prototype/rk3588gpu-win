---
id: VK-DEV-SPARS
title: 稀疏绑定与驻留
paths:
  - mesa:src/panfrost/vulkan/panvk_sparse_ops.h
  - mesa:src/panfrost/vulkan/panvk_sparse.c
  - mesa:src/panfrost/vulkan/panvk_sparse.h
  - mesa:src/panfrost/vulkan/panvk_buffer.c
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_bind_queue.c
  - mesa:src/panfrost/vulkan/panvk_image_mod_rules.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/lib/pan_layout.h
  - mesa:src/panfrost/lib/pan_mod.c
  - mesa:src/panfrost/lib/pan_image.h
  - mesa:src/panfrost/lib/pan_format.h
  - mesa:src/panfrost/lib/pan_texture.c
  - mesa:src/panfrost/lib/pan_desc.c
  - mesa:src/panfrost/genxml/v12.xml
  - mesa:src/panfrost/genxml/v13.xml
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
---
# 稀疏绑定与驻留

本模块在 Windows 上打开 Vulkan 的稀疏绑定与稀疏驻留：稀疏缓冲与稀疏二维图像各占一段自己的 GPU 地址预留，`vkQueueBindSparse` 的绑定经页表更新回调落进页表，内存为空的绑定映到黑洞 BO。

上游 PanVK 的稀疏实现（标准块形状、黑洞 BO、`vkQueueBindSparse` 的接口与参数核对）不变。稀疏驻留图像照上游用 64 KiB 交错布局（`DRM_FORMAT_MOD_ARM_INTERLEAVED_64K`），一个标准块是一段连续的 64 KiB，块压缩格式与非压缩格式同一种寻址。本项目为 Windows 改的是稀疏对象的地址来源、绑定的提交路径与能力的报出。与上游不同的两点各平台相同：64 KiB 交错布局只给稀疏驻留图像，其余图像的修饰符选择不变；mip 尾按 Vulkan 规范的定义算（带 `ALIGNED_MIP_SIZE`），不照上游的尾算法。

## 职责

- 负责：稀疏缓冲与稀疏二维图像的段预留、建立时的黑洞映射与销毁；`vkQueueBindSparse` 的 Windows 提交路径；供 D3D12 平铺资源调用的两个绑定入口；设备稀疏上下文与建对象上下文；`RK_VK_SPARSE` 开关、稀疏三项与绑定队列族的报出；稀疏驻留图像的 64 KiB 交错布局（pan lib 的布局、修饰符处理表项与描述符，PanVK 的修饰符规则与格式查询）与按块绑定的换算；稀疏驻留图像的 mip 尾（`vkGetImageSparseMemoryRequirements2` 的四项）与 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT`。
- 不负责：标准块形状的查表，归 [显存与地址映射](../memory/README.md)（`VK-DEV-MEM`）；每段预留与页表更新的内核调用细节，归 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）；绑定队列的建立、提交与设备丢失，归 [Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）；D3D12 的保留资源与块映射本身，归 [平铺与保留资源](../../../d3d12/tiled/README.md)（`D12-TILE`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_sparse_ops.h` | 稀疏绑定的换算：图像块换成一段 64 KiB、图像区域切块、NULL 段的黑洞拆分、段的 4 KiB 对齐与越界核对、稀疏驻留图像的 mip 尾、绑定队列一次提交的排程（经回调表调用）。本项目新增，仅依赖标准头，主机单测直接包含 |
| `src/panfrost/vulkan/panvk_sparse.c` | 每对象一段预留、设备稀疏上下文与建对象上下文、原始页表更新入口、建立时的黑洞映射、两个绑定入口、销毁次序。Windows 部分为本项目补丁；其余是上游的通用黑洞绑定 |
| `src/panfrost/vulkan/panvk_sparse.h` | 上述入口与 `struct panvk_sparse_sync_point`、`struct panvk_sparse_bind_batch` 的声明 |
| `src/panfrost/vulkan/panvk_buffer.c`、`panvk_image.c` | 稀疏对象的建立与销毁：取段、记身份 BO、建立时映到黑洞。Windows 分支为本项目补丁。`panvk_image.c` 的 `panvk_GetImageSparseMemoryRequirements2` 取布局交 `panvk_sparse_ops_mip_tail` 算 mip 尾，`panvk_get_sparse_image_fmt_props` 报 `ALIGNED_MIP_SIZE`；`get_iusage` 对稀疏驻留图像置 `standard_sparse_mapping_granularity`，`panvk_image_init` 拒绝没有选到 64 KiB 交错布局的稀疏驻留图像 |
| `src/panfrost/vulkan/panvk_device.h`、`panvk_vX_device.c` | 设备上的两个稀疏上下文（`sparse_mem.ctx`、`sparse_mem.create_ctx`）与逻辑设备销毁时的拆除次序 |
| `src/panfrost/vulkan/csf/panvk_vX_bind_queue.c` | `vkQueueBindSparse` 的提交：Windows 上等待、页表更新与信号全部排在设备稀疏上下文上。Windows 分支为本项目补丁 |
| `src/panfrost/vulkan/panvk_image_mod_rules.h` | 选修饰符的规则：稀疏驻留图像只用 64 KiB 交错布局，其余图像不用它；稀疏图像不用 AFBC |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 稀疏三项的报出与不报时的原因行；`sparseResidencyAlignedMipSize` |
| `src/panfrost/vulkan/panvk_physical_device.c` | 绑定队列族的报出；图像格式查询里稀疏驻留的条件（与建图选 64 KiB 交错布局同一组条件）；DRM 修饰符枚举跳过 64 KiB 交错布局 |
| `src/panfrost/lib/pan_layout.h`、`pan_mod.c`、`pan_image.h`、`pan_format.h`，`pan_texture.c`、`pan_desc.c`，`genxml/v10.xml`、`v12.xml`、`v13.xml` | 64 KiB 交错布局：块宽高表、每级布局、修饰符处理表项与拒绝条件、修饰符列表中的位置，纹理与渲染目标描述符（照上游，见 [design.md](design.md) 的"64 KiB 交错布局"） |
| `src/panfrost/lib/kmod/pan_wddm_kmod.c`、`pan_wddm_kmod.h` | 每段预留（`pan_wddm_kmod_bo_alloc_gpu_va`）、页表更新（`wddm_vm_update_va`）、传输层预留入口的查询 |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：每对象一段预留、页表更新的路径、黑洞与重复映射、64 KiB 交错布局、稀疏驻留图像的修饰符规则、块与 mip 尾、设备稀疏上下文与建对象上下文、绑定队列的排程、供 D3D12 调用的入口、失败、开关。
- [reference.md](reference.md)：两个入口的签名与语义、日志行的格式与字段、`RK_VK_SPARSE`、特性与限值。
- [testing.md](testing.md)：主机单测、探针与开发板判据、验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 稀疏绑定 | 先建资源、后按块把内存映射到资源地址的 Vulkan 用法 |
| 稀疏驻留 | 稀疏图像按块独立绑定内存，内存为空的块不驻留 |
| 段 | 一个稀疏对象向 VidMm 预留的一段 GPU 地址，页表更新只在这一段里做 |
| 身份 BO | 与段一一对应的 WDDM 分配，只承载段的身份，不承载数据 |
| 黑洞 BO | 一块固定大小的分配，内存为空的绑定重复映射到它 |
| 页表更新回调 | `pfnUpdateGpuVirtualAddressCb`，用户态驱动成批修改页表的系统入口 |
| 设备稀疏上下文 | 本驱动为绑定队列建的内核上下文与它的监视栅栏，不提交命令；只给 `vkQueueBindSparse` 用 |
| 建对象上下文 | 本驱动为没有调用方同步点的页表更新（建稀疏驻留对象时的黑洞映射）建的另一个内核上下文与监视栅栏，不提交命令，与设备稀疏上下文分开 |
| 完成点 | 一批页表更新做完时监视栅栏到达的值，每 128 项加一 |
| 绑定队列族 | 仅置 `VK_QUEUE_SPARSE_BINDING_BIT` 的队列族，稀疏绑定在它上面提交 |
| mip 尾 | 稀疏驻留图像每层里不能按块单独绑定的那些级，作为一段不透明区间整体绑定 |
