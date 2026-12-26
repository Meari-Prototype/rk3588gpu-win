---
id: VK-DEV-ENUM
title: 设备枚举
paths:
  - mesa:src/panfrost/vulkan/panvk_instance.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.h
  - mesa:src/panfrost/vulkan/panvk_device_init.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_gpu_queue_wddm.c
  - mesa:src/panfrost/vulkan/csf/panvk_gpu_queue_wddm.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
---
# 设备枚举

本模块管 Vulkan 驱动在 Windows 上找到 GPU 的过程。实例枚举物理设备时不采用 DRM 设备枚举。改为经 WDDM 的 D3DKMT 接口逐个查适配器。识别出本驱动的适配器后，对每个这样的适配器建一个物理设备。

## 职责

- 负责：注册枚举物理设备的钩子；枚举适配器并按适配器类型与私有数据应答头识别本驱动的适配器；把适配器 LUID 记进物理设备并填写 `deviceLUID`；为 Windows 改写驱动版本标识与扩展开关。
- 不负责：D3DKMT 枚举、打开适配器与 DEV_QUERY 的调用细节和内核侧应答，归 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）。
- 不负责：表面与交换链，归 [窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）；同步类型，归 [同步对象](../sync/README.md)（`VK-DEV-SYNC`）；队列与提交，归 [Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_instance.c` | 枚举钩子 `panvk_enumerate_physical_devices_win`、适配器回调 `panvk_wddm_adapter_cb`、驱动版本标识的替代、实例扩展表。本项目改 |
| `src/panfrost/vulkan/panvk_physical_device.c` | 物理设备初始化（按 LUID 建 kmod 设备、四类 DEV_QUERY）、`deviceLUID` 填充、DRM 设备号置零、系统内存大小。本项目改 |
| `src/panfrost/vulkan/panvk_physical_device.h` | 适配器 LUID 的存放字段。本项目改 |
| `src/panfrost/vulkan/panvk_device_init.h` | 枚举回调对物理设备初始化结果的处理 `panvk_enum_adapter_action`、kmod 返回值到 `VkResult` 的表 `panvk_kmod_ret_to_result` 与 `panvk_create_step_result`、tiler 堆的块大小与块数。本项目新增 |
| `src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c` | 建队列时建 tiler 堆、建组、提交初始化命令流，失败时的返回值。本项目改 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 扩展与特性的 Windows 开关（`PANVK_WIN32`）、`deviceID` 与 `sparseAddressSpaceSize` 的取值。本项目改 |
| `src/panfrost/vulkan/panvk_vX_device.c` | 逻辑设备按 LUID 另开 D3DKMT 设备。本项目改 |
| `src/panfrost/lib/kmod/pan_wddm_kmod.c` | 适配器枚举 `pan_wddm_kmod_enumerate_adapters`、识别判定 `pan_wddm_kmod_adapter_verdict` 与 `wddm_adapter_is_ours`、按 LUID 建设备 `pan_wddm_kmod_dev_create`。本项目新增 |
| `src/panfrost/lib/kmod/pan_wddm_xport_kmt.c` | `D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 两段式调用。本项目新增 |
| `src/panfrost/lib/kmod/pan_wddm_kmod.h` | 枚举回调类型 `pan_wddm_kmod_enum_cb` 与 `pan_wddm_kmod_enumerate_adapters` 的声明。本项目改 |
| `src/panfrost/lib/kmod/pan_wddm_kmod_priv.h` | 适配器判定的结论类型 `enum pan_wddm_kmod_adapter_kind`（四个 `PAN_WDDM_ADAPTER_*` 取值：`OURS`、`OURS_DISPLAY`、`INDIRECT`、`NOT_OURS`；其中 `OURS_DISPLAY` 表示显示适配器归本驱动）与 `pan_wddm_kmod_adapter_verdict` 的声明，实现在 `pan_wddm_kmod.c`。本项目新增 |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 排障

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 探针输出 `devices=2 mali=2`，两个设备的属性完全相同 | 内置虚拟显示器设备启用时，系统多一个间接显示适配器；它对 `KMTQAITYPE_UMDRIVERPRIVATE` 也返回本驱动的应答头 `QKGR`，只按应答头识别会把它当成第二块 GPU | 看 `KMTQAITYPE_ADAPTERTYPE` 的 `IndirectDisplayDevice` 位与适配器类型值（开发板实测 `type=0x342`、`IndirectDisplayDevice=1`）；停用虚拟显示器设备后枚举到 `mali 1`，回归 0 失败 | 识别时先按适配器类型排除间接显示适配器，再按应答头判定，见 [design.md](design.md) 的"适配器识别" |
| `vkEnumeratePhysicalDevices` 返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，日志 `panvk: physical device enumeration stopped at adapter …: host allocation failed in …` | 应用的分配回调返回了空指针。物理设备初始化里的主机分配失败时枚举整次失败，不按适配器用不了跳过 | 看这一行的 `<步骤>`，以及它前面的 `failed to allocate a pan_wddm_kmod_dev object` 一行 | 应用释放内存后重新枚举；返回值的规则见 [design.md](design.md) 的"失败时的返回值" |
| `vkCreateDevice` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，日志 `Escape(TILER_HEAP_CREATE) inner status failed: the kernel driver is out of memory or of kernel object address space (nt=0xC000009A)` | 同一进程的逻辑设备占满了内核驱动给每个进程的内核对象地址预留区（256 MiB）；每台逻辑设备的 tiler 堆初始块占其中 4 MiB | 看 `panvk: tiler heap not created …` 一行的建参，数进程里已有的逻辑设备与 OpenGL、D3D 上下文个数；内核日志里有 `vm: <编号> map kernel object (<字节> bytes) into the … reservation of process … failed` 一行 | 应用减少同时保有的设备数；初始块数的取值见 [design.md](design.md) 的"tiler 堆的初始块数" |
| 日志 `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)` | 四类 DEV_QUERY 之一失败，常见原因是 GPU 引擎没有运行（驱动未起或复位后未就绪） | 用 `gpudiag bringup` 启动一次引擎，再枚举物理设备 | 该适配器按不可用处理，物理设备无法创建；同机其它适配器与其它 ICD 不受影响 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../../d3d12/backend/README.md)（`D12-PVK`）、[Linux 来宾](../../../virtualization/linux-guest/README.md)（`VRT-LNX`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：枚举钩子、适配器识别与物理设备建立的流程，多设备与设计选择。
- [reference.md](reference.md)：返回码、报告的属性、扩展与特性开关、日志行。
- [testing.md](testing.md)：开发板上的枚举检查与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 适配器 | dxgkrnl 的显示适配器对象，Windows 上枚举 GPU 的单位 |
| LUID | 适配器的本地唯一标识，在同一台机器上唯一 |
| 私有数据应答头 | `KMTQAITYPE_UMDRIVERPRIVATE` 查询返回的数据头，魔数 `QKGR` 标识本驱动 |
| 间接显示适配器 | 由间接显示驱动注册的适配器，没有自己的 GPU |
