# 显存与地址映射的测试

本文件列主机单测与板上验证记录。主机单测在 x86_64 主机档运行，arm64 交叉档无法运行 `meson test`。

## 单元测试

| 组名 | 模块 | 覆盖内容 | 命令 |
|---|---|---|---|
| `panvk_ext_mem_win32` | `VK-DEV-MEM` | 句柄类型只接受 `D3D11_TEXTURE_BIT` 一位，6 个 Win32 句柄类型值与 SDK 常量逐个比对；线性可用表按 DXGI 格式双向查找；行距的 64 字节对齐与最小行距；分配大小按 4 KiB 页比较；设备查询侧的句柄类型：Windows 上 `OPAQUE_FD_BIT`、`DMA_BUF_BIT_EXT`（一致性测试传的 `0x200`）、`OPAQUE_WIN32_BIT`、0 与多位都不可导入也不可导出，只有 `D3D11_TEXTURE_BIT` 可导入，且查询侧可支持的每一位创建侧都接受；导入记录：同时持有 64 个导入（第 0 个是开发板实测的 1920×1061、行距 7680、`DXGI_FORMAT_B8G8R8A8_UNORM` 交换链图像），每个内存对象的记录各自取回自己的行距，清零的记录读作非导入；导入内存的内存类型：本平台的类型表（设备不 IO 一致；只报写合并映射时是 `0x1` 与 `0x7`，内核把 `RKGPU_CAP_BO_WB_MMAP` 与 `RKGPU_CAP_BO_CPU_SYNC` 两位都报出后另有可缓存的两项 `0x3` 与 `0xf`）上，D3D12 上传堆与本驱动在类型 1 上的导出按类型 1 导入成功，另以 IO 一致设备的类型表（`0x1`、`0xf`、`0x7`）覆盖上游语义 | `meson test panvk_ext_mem_win32` |
| `panvk_va_budget` | `VK-DEV-MEM` | WLS 复用环的槽选取与轮转、WLS 与 TLS 在板上尺寸下的地址用量（按 3 GiB 堆重放）、分配失败诊断行的拼装；建 BO 失败而后端没有给原因时的计数种类、错误码与原因行，主机内存不足这一种的名称 | `meson test panvk_va_budget` |
| `pan_wddm_kmod_create_fail` | `VK-DEV-MEM` | 建 BO 失败的原因（第 5 组用例）。用真的 wddm 后端，传输层与分配器是假的。主机分配失败：分配器在 `pan_wddm_kmod_bo` 对象这一次返回空指针，BO 是 0xa00000 字节，对象是 248 字节（开发板实测）；核对后端交回的原因、对象名与字节数，没有调用内核，错误码是 `VK_ERROR_OUT_OF_HOST_MEMORY`，原因行全文是 `out of host memory` 一行且不含 `out of device memory` 与 `OS status`。内核拒绝：建分配返回 `STATUS_NO_MEMORY`（`0xC0000017`）；核对原因、内核调用名与状态，已分到的对象还给分配器，错误码是 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，原因行全文带 `D3DKMTCreateAllocation2 returned OS status 0xC0000017`。另有内核返回成功但没有给句柄、按缺页分配标志、0 字节三种，以及成功时原因全 0 | `meson test pan_wddm_kmod_create_fail` |
| `panvk_memory_type` | `VK-DEV-MEM` | 内存类型表（`panvk_memory_type_rules.h` 的 `panvk_memory_type_table_fill`，`get_device_heaps` 用同一份）：本平台（设备不 IO 一致、内核两位能力位都报、kmod 报 `WB_MMAP` 与 `WB_MMAP_COHERENT`）是四项，第一项只有 `DEVICE_LOCAL`、第三项是 `HOST_VISIBLE | HOST_COHERENT | HOST_CACHED`（Vulkan 视频的码流缓冲正好落在这一项上，表里恰好一项同时带这三个位）、第四项是写合并的主机可见类型；旧内核（没有可缓存的能力位，或只有 `RKGPU_CAP_BO_WB_MMAP` 一项）两项，与改动前逐项相同；只有 `WB_MMAP` 时三项、带 `HOST_CACHED` 的那一项不承诺一致；IO 一致的设备三项；两种 WB 都报且不 IO 一致时四项；`NO_WB_MMAP` 调试开关去掉两种可缓存的类型；`COHERENT_BEFORE_CACHED` 只换第 2、3 项，第四项仍在末尾；每项的属性位唯一、堆号都是 0 | `meson test panvk_memory_type` |

前两个测试注册在 `src/panfrost/vulkan/tests/meson.build`，源文件在 `src/panfrost/vulkan/tests/` 下；第三个注册在 `src/panfrost/lib/kmod/meson.build`，源文件是同目录的 `pan_wddm_kmod_create_fail_test.c`，它的其余用例见 [设备枚举的测试](../enumeration/testing.md)。

`panvk_kmod_bo_alloc` 本身没有主机单测：它要一个建好的逻辑设备。它里面的三步判定（计数种类、错误码、原因行）是 `panvk_va_budget.h` 的纯函数，由上面两个测试覆盖；`errno` 的清零与空洞 BO 的错误码保存在开发板上看。

## 开发板测试

没有专门的板上步骤。显存与地址映射的验证经应用进行：运行一个用到大量显存的负载（例如 llama.cpp 的模型推理），并按下面两条确认。

1. 用探针或应用日志确认 `vkAllocateMemory` 与 `vkMapMemory` 都返回成功。

   结果：应用正常启动，进程的标准错误里没有 `MESA: error: panvk: out of device memory` 一行。

2. 让应用正常退出，观察进程标准错误的收尾。

   结果：出现一行 `MESA: warning: panvk: GPU VA peak …` 或 `MESA: info: panvk: GPU VA peak …`，峰值低于 3 GiB 的一半时不写。

交换链图像导入的验证经硬件呈现的回归进行：启动一个 Vulkan 呈现应用，确认窗口有画面且标准错误里没有 `rejected:` 一行。

查询侧不报 fd 句柄类型的验证用 Vulkan 一致性测试的一组用例，离屏运行，不进屏幕：

1. 用 `tools/cts/run-deqp-vk.ps1` 运行 `dEQP-VK.drm_format_modifiers.bound_to_dma_buf.*`。

   结果：每条用例是 `NotSupported` 或 `Pass`，没有 `Fail` 与 `Crash`。用例按 `DMA_BUF_BIT_EXT` 查询图像格式，查询返回 `VK_ERROR_FORMAT_NOT_SUPPORTED` 时记 `NotSupported`。出现 `vk.createImage(...): VK_ERROR_UNKNOWN` 且驱动日志有 `vkCreateImage external memory` 一行拒绝，说明查询侧上报了创建侧拒绝的句柄类型。

建 BO 时主机内存不足的原因行用 Vulkan 一致性测试的一条用例验证，离屏运行，不进屏幕：

1. 用 `tools/cts/run-deqp-vk.ps1` 单独运行 `dEQP-VK.api.device_init.create_instance_device_intentional_alloc_fail.basic`（用例让应用的主机分配器逐次失败）。

   结果：用例 `Pass`。标准错误里 `failed to allocate a pan_wddm_kmod_bo object (248 bytes from the device allocator)` 的下一行是 `MESA: error: panvk: out of host memory: driver-internal BO needs 0xa00000 bytes of GPU memory, but the host allocator returned NULL for the 248-byte pan_wddm_kmod_bo object …`，不是 `panvk: out of device memory: … the kmod backend line above has the OS status`。每个逻辑设备只写第一次。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)。上一节"查询侧不报 fd 句柄类型"一项写成切片 `cts-dmabuf`，离屏运行，无人值守。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `cts-dmabuf` | `dEQP-VK.drm_format_modifiers.bound_to_dma_buf.*` 整组 127 条，清单前加 `dEQP-VK.info.device` 一条 | 127 条每条都是 `NotSupported` 或 `Pass`；没有 `Fail`、`Crash`、`Timeout`、`DeviceLost`、`InternalError`、`ResourceError`；每条都有结果，运行脚本退出码 0；各批的标准错误与标准输出里没有 `vkCreateImage external memory` 拒绝行；`dEQP-VK.info.device` 记下的设备名是 Mali；内核日志干净 |

- 按驱动名选设备：步骤设 `VK_LOADER_DRIVERS_SELECT=*panfrost*`，加载器只装本驱动的清单，开发板上另装的 Dozen 不进来。开发板的 `C:\cts` 下没有 CTS 产物时整片记 `SKIP`。
- 上一节其余几项（大显存负载的两条、交换链图像导入、主机内存不足的原因行）不在判据文件里：前两项靠应用的负载，交换链导入由[硬件呈现](../../wsi/hw-present/testing.md)的切片判，原因行一项要单独运行一条故意让主机分配失败的用例再读标准错误。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-DEV-MEM[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_device_memory.c`、`mesa:src/panfrost/vulkan/panvk_priv_bo.c`、`mesa:src/panfrost/vulkan/panvk_ext_mem_win32.h`、`mesa:src/panfrost/vulkan/panvk_physical_device.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `cts-dmabuf` | 切片 | `VK-DEV-MEM:cts-dmabuf` | — |

- `code` 取 [README.md](README.md)"代码位置"表里以本模块为主的源文件：内存的分配、映射与导入入口，驱动私有 BO，外部内存的判定，以及报内存堆、内存类型与查询侧句柄类型的物理设备文件。表里其余各行（`panvk_image.c`、`panvk_va_budget.h`、`panvk_device.h` 与 `panvk_vX_device.c`、两个稀疏文件、`panvk_vX_physical_device.c`、`pan_wddm_kmod.c`）主要装着图像、计算、设备、稀疏绑定与 kmod 后端的代码，不写进来；`panvk_device_memory.c` 与 `panvk_ext_mem_win32.h` 里也有 [Win32 外部内存与同步](../win32-external/README.md)的代码，那个模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，上面"单元测试"一表的 `panvk_ext_mem_win32` 与 `panvk_va_budget` 都在其中；`pan_wddm_kmod_create_fail` 注册在 kmod 的目录下，不在这一套件里。套件里别的单测失败时这一项同样不通过。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 未记录 | 按上游做法（WLS 每次派发一块、TLS 每个命令缓冲一块）时，一张计算图的 WLS 与 TLS 合计约 2.9 GiB，超出 3 GiB 的地址堆；改为 WLS 按计分板格数复用、TLS 按命令池共享后，llama.cpp 读提示词不再耗尽地址堆 |
| 2026-10-25 | pkg1357 | 预留区内的映射不能按段 Free：`FreeGpuVirtualAddress` 对预留里的映射返回 `0xC000000D`；改用 `hAllocation = 0` 重映射成 NoAccess 后同一段仍属预留，系统自动选址不落进来 |
| 2026-10-25 | pkg1357 | 1920×1061 的交换链图像要 8151040 字节，共享分配的请求字节数是 8148480；按请求字节数直接比较会拒掉合法导入，改为按 4 KiB 页比较后导入通过 |
