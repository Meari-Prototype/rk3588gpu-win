---
id: VK-WSI-HWP
title: 硬件呈现
paths:
  - mesa:src/vulkan/wsi/wsi_common.h
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/panfrost/vulkan/panvk_wsi.c
  - mesa:src/vulkan/wsi/wsi_common.c
---
# 硬件呈现

本模块让交换链的图像不经 CPU 交给 dwm：交换链图像是 D3D11 共享纹理，每帧用 `CopyResource` 拷进 D3D11 合成交换链的后备缓冲，再由 `Present1` 交给 dwm。

WSI（mesa 的公共窗口呈现层）在第一次建交换链时于适配器的 LUID 上建 D3D11 设备。WSI 把合成交换链经 DirectComposition 绑到窗口。能不能采用这条路线由纯函数判定。判定不过时退回[桌面会话中的显示](../session-display/README.md)（`VK-WSI-SESS`）的软件路线，行为与加入硬件路线之前相同。

## 职责

- 负责：按会话号、适配器 LUID、驱动的导入回调与每一步的返回码判定呈现路线，并写出原因。
- 负责：设备级建立（DXGI 工厂、适配器、DirectComposition 设备、D3D11 设备）与它的时机。
- 负责：合成交换链、窗口的 DirectComposition 绑定与解除。
- 负责：每张交换链图像的 D3D11 共享纹理与 NT 句柄导入。
- 负责：每帧的等栅栏、`CopyResource`、`Present1` 与拷贝完成保护。
- 负责：呈现模式到同步间隔的映射、窗口改尺寸时的返回码。
- 负责：选路与退回、每帧路径上的问题各写一行日志，并按原因计数。
- 不负责：交换链的公共逻辑（表面能力、图像数、取图像状态机），归[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）。
- 不负责：退回之后画面怎样到窗口，归[桌面会话中的显示](../session-display/README.md)（`VK-WSI-SESS`）。
- 不负责：格式表的五行、色彩空间与 HDR 元数据的转交，归 [HDR 与 10 位交换链](../hdr/README.md)（`VK-WSI-HDR`）；本模块只按链上记下的行取 DXGI 格式。
- 不负责：呈现标识的登记、限速与等待入口，归[呈现标识与等待](../present-wait/README.md)（`VK-WSI-PWAIT`）。
- 不负责：窗口交换链、取得与放掉独占、丢失的报告，归[全屏独占](../fullscreen-exclusive/README.md)（`VK-WSI-FSE`）；本模块的每帧路径在呈现之前调它们给出的判定。
- 不负责：按 NT 句柄导入内存的实现，归 Vulkan 驱动的[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）与 kmod 的[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 选路判定 | `VK-WSI-HWP-ROUTE` | 预判、建立计划、完整判定与原因枚举 | `wsi_common.h` 的 `wsi_win32_precheck_present_route`、`wsi_win32_present_plan_for`、`wsi_win32_decide_present_route` |
| 设备级建立 | `VK-WSI-HWP-SETUP` | DXGI 工厂、按 LUID 找适配器、DirectComposition 设备、D3D11 设备 | `wsi_common_win32.cpp` 的 `wsi_win32_init_present`、`wsi_win32_ensure_present`、`wsi_win32_create_d3d11_device`、`wsi_win32_find_adapter`、`dxgi_get_factory`、`dcomp_get_device` |
| 合成交换链与绑定 | `VK-WSI-HWP-COMP` | 建合成交换链、绑到窗口、解除绑定 | `wsi_common_win32.cpp` 的 `wsi_win32_create_composition_swapchain`、`wsi_win32_surface_bind_dcomp`、`wsi_win32_surface_unbind_dcomp` |
| 交换链图像与句柄导入 | `VK-WSI-HWP-IMP` | 每张图像的 D3D11 共享纹理、NT 句柄、Vulkan 侧导入 | `wsi_common_win32.cpp` 的 `wsi_win32_create_d3d11_image_mem`、`wsi_win32_image_release_texture`；`panvk_wsi.c` 的 `panvk_wsi_import_image_memory_d3d11` |
| 每帧呈现 | `VK-WSI-HWP-FRAME` | 等栅栏、`CopyResource`、`Signal` 与事件查询、`Present1`、拷贝完成等待（栅栏事件，退回轮询）、即时上下文的锁 | `wsi_common_win32.cpp` 的 `wsi_win32_queue_present_d3d11`、`wsi_win32_wait_copy_done_fence`、`wsi_win32_wait_copy_done_poll`、`wsi_win32_wait_copy_done`；`wsi_common.h` 的 `wsi_win32_copy_wait_fence_judge`、`wsi_win32_copy_wait_fence_slice_ms`、`wsi_win32_copy_wait_judge`、`wsi_win32_copy_wait_sleep_us` |
| 呈现模式与尺寸返回码 | `VK-WSI-HWP-SYNC` | 呈现模式到同步间隔、`Present1` 返回码到 `VkResult`、客户区尺寸到返回码 | `wsi_common.h` 的 `wsi_win32_present_sync_for_mode`、`wsi_win32_present_result_for_hr`、`wsi_win32_present_extent_result`；`wsi_common_win32.cpp` 的 `wsi_win32_present_extent` |
| 日志与原因计数 | `VK-WSI-HWP-LOG` | 选路与退回的一行、每帧路径的问题行、按原因计数 | `wsi_common_win32.cpp` 的 `wsi_win32_log_route`、`wsi_win32_log_present_fail`、`wsi_win32_log_present_resize`、`wsi_win32_log_copy_wait`、`wsi_win32_present_reason_name`、`wsi_win32_present_fail_name` |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common.h` | 选路与每帧路径的纯函数、原因枚举、步骤表与结果结构体 |
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | 设备级建立、环境变量、合成交换链、DirectComposition、共享纹理、每帧呈现、建链与退回 |
| mesa 源码 `src/panfrost/vulkan/panvk_wsi.c` | 驱动的接线：`sw_device` 传假、挂接导入回调 `panvk_wsi_import_image_memory_d3d11` |
| mesa 源码 `src/vulkan/wsi/wsi_common.c` | 公共的交换链初始化与呈现提交。公共文件，其它 WSI 微模块也改它，不写进本模块的 `源码` 行 |
| mesa 源码 `src/gallium/frontends/d3d10umd` | D3D 用户态驱动的合成交换链交帧、共享资源与 GPU 拷贝。见[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）与[资源与上传](../../../d3d-umd/resources/resources-upload/README.md)（`D3D-RES-UPLD`）。本项目没有改 |

## 边界

- 共享纹理的所有权：Vulkan 侧的内存不拥有底层分配，句柄导入后立即关闭，只在释放内存时放掉自己打开的引用。
- 合成交换链与 D3D11 设备的交帧归 [flip 与合成交换链](../../../d3d-umd/present/flip-swapchain/README.md)（`D3D-PRES-FLIP`）；GPU 上的拷贝归[资源与上传](../../../d3d-umd/resources/resources-upload/README.md)（`D3D-RES-UPLD`）。
- 允许 WSI 建的 D3D 设备使用本项目的驱动，归[允许列表](../../../d3d-umd/loading/allowlist/README.md)（`D3D-LOAD-ALLOW`）。
- 不依赖显示路线：dwm 之后采用哪条路径都相同。

## 排障

板上出现过的现象、原因、检查方法与处理。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `wsi: device: present path software, reason: the Vulkan driver does not import D3D11 shared textures, step result 0x00000000, session 1 (this reason 1 times)`，同时 `vkEnumeratePhysicalDevices` 用了 2216 ms | 设备级建立与选路原在 `wsi_win32_init_wsi` 里执行，它由 `wsi_device_init` 调用；驱动在 `wsi_device_init` 返回之后才挂接导入回调，判定时回调恒为空。此外四项不依赖 D3D 设备的条件也在建好设备之后才判 | 看设备级那一行出现在哪个 API 的位置：出现在 `vkEnumeratePhysicalDevices` 中即此问题。再看该 API 的耗时是否达到秒级 | 设备级建立推迟到第一次建交换链，并先做预判；预判不过时不建 DXGI 工厂与 D3D11 设备。改后这一行出现在 `vkCreateSwapchainKHR`，枚举物理设备回到毫秒级 （开发板实测） |
| 内核日志 `D3DKMTOpenResourceFromNtHandle failed (...)`，`vkinterop` 导入共享纹理时返回 `0xC000000D`，GPU 内核驱动没有收到打开分配的调用 | D3D 运行时私有数据缓冲按 Query 报告的长度传之前，kmod 分配的缓冲比系统要求的短 | 查内核日志里这一行前后的入参与出参长度 | kmod 按 Query 报告的长度分配缓冲，失败与成功各写一行全部入参出参。开发板实测：`vkinterop` 导入 256×256 的纹理 5 项全过，D3D 运行时私有数据是 104 字节。细节见 kmod 的[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`） |
| `MESA: error: panvk: vkAllocateMemory import rejected: handleType 0x8 (D3D11_TEXTURE_BIT), ... reason: allocationSize is larger than the shared allocation`，随后 `wsi: swapchain: present path software, reason: importing the NT handle into Vulkan failed` | 两边的大小取法不同：WSI 传入的 `allocationSize` 是图像的内存需求（按宽度、64 字节行距对齐、整块按 4 KiB 取整），共享分配记录的是请求字节数（未按页取整）。1920×1061 时前者 8151040、后者 8148480，差 2560 字节 | 比较日志里两个尺寸：`OpenResourceFromNtHandle` 行的 `size` 与内核日志里该分配的字节数 | 导入时 BO 的大小按 4 KiB 取整，`vkAllocateMemory` 改用纯函数 `panvk_ext_mem_win32_check_size` 按页比较，多出一页仍拒绝。细节见[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）（开发板实测） |
| `MESA: error: D3DKMTMapGpuVirtualAddress failed (nt=0xC0000001, ...)`，`MESA: error: panvk: out of device memory: Command buffer CS pool needs 0x10000 bytes ...`，`RESULT step=run.frame0.record result=VK_ERROR_OUT_OF_DEVICE_MEMORY` | 同一进程里有两个互不知情的地址管理者：Vulkan 自管 [1 GiB, 4 GiB) 的地址堆，VidMm 为同进程的 D3D11 设备自动选址，落进 Vulkan 堆里的空洞。退回软件路线后，Vulkan 的堆往下分配到该页时冲突 | 在内核日志里查失败地址所属的分配与内核设备：属于 WSI 建的 D3D11 设备而不是 Vulkan 逻辑设备，即此问题 | Vulkan 逻辑设备建 VM 时把 [1 GiB, 4 GiB) 整段向 VidMm 预留（NO_ACCESS），显式映射落在预留区里。开发板实测：预留成功，没有冲突。细节见 kmod 的[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）（开发板实测） |
| `MESA: error: D3DKMTFreeGpuVirtualAddress failed (nt=0xC000000D, va=0xfffd0000)`，`Assertion failed: !ret`，`RESULT step=teardown(Destroy*) result=abort exit=10` | VidMm 的释放按块进行，`BaseAddress` 必须是预留或独立映射的起点。落在预留里的映射不成块，按自己的地址释放会被拒 | 看失败地址是否落在预留区内部 | 预留区里的卸载改为按 NoAccess、`hAllocation` 0 重新映射这一段；销毁 VM 时按预留起点释放一次。开发板实测：会话 0 的 `vkinterop` 退出码 0。细节见 kmod 的[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）（开发板实测） |
| `wsi: present: D3D11 copy of swapchain … image … after … ms: still pending, waiting until it completes or the device is removed; …`，画面停顿 | 拷贝排在同一块 GPU 上其它上下文的长时间作业之后，例如计算派发 | 看同一时段是否有计算程序在运行，内核日志有没有引擎复位；行里 `GetDeviceRemovedReason` 为 `0x00000000` 表示设备正常 | 正常排队，不处理。卡顿过长时缩短计算派发，见长派发拆分的设计 |
| `wsi: present: D3D11 copy of swapchain … image … after … ms: the D3D11 device is removed, returning VK_ERROR_DEVICE_LOST; …`，应用以 `VK_ERROR_DEVICE_LOST` 退出 | D3D11 设备已被移除，通常是 GPU 超时恢复之后 | 看行里 `GetDeviceRemovedReason` 的值（例如 `0x887a0006` 是 `DXGI_ERROR_DEVICE_HUNG`），再查同一时刻内核日志的引擎复位与页错误 | 按超时恢复查原因；应用需要重建设备 |
| 进程拆除时内核日志有 `pg … unlink` 与 `pg … evict hook … idle group(s) suspended` 两行 | 最后一个用户映射消失、上下文尚未销毁的那一刻，预留区脱链，空闲的组挂起离槽，与释放被拒无关 | 看这两行出现的位置是否在拆除阶段，且同一日志里有没有别的故障行；判法见[页表 › 排障](../../../kmd/memory/page-tables/troubleshooting.md)的"进程退出时的预留区脱链" | 不改。没有预留的驱动包上也会出现 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）、[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）、[flip 与合成交换链](../../../d3d-umd/present/flip-swapchain/README.md)（`D3D-PRES-FLIP`）
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：[OpenGL 转换与窗口](../../../opengl/zink/README.md)（`GL-ZINK`）、[实际应用](../apps/README.md)（`VK-WSI-APPS`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_route`、`wsi_win32_present`、`wsi_win32_copy_wait` | 选路、呈现与拷贝等待的单测 | `meson test -C <构建目录> wsi_win32_route wsi_win32_present wsi_win32_copy_wait -v` |
| L3 | `VK-WSI-HWP:path` | 开发板切片（硬件与软件路线） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-HWP:path` |

## 本目录的文件

- [design.md](design.md)：七个微模块的工作原理、并发规则与设计选择。
- [reference.md](reference.md)：两个环境变量、日志行的格式与取值。
- [testing.md](testing.md)：主机单测、板上检查清单与验证记录。
