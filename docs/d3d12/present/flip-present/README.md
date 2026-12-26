---
id: D12-PRES-FLIP
title: flip 呈现
paths:
  - mesa:src/panfrost/d3d12/d3d12_present.c
  - mesa:src/panfrost/d3d12/d3d12_present.h
  - mesa:src/panfrost/d3d12/d3d12_present_area.c
  - mesa:src/panfrost/d3d12/d3d12_present_rules.h
  - mesa:src/panfrost/d3d12/d3d12_present_staging.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_present_kit.c
  - mesa:src/panfrost/present_kit/pan_present_kit.c
  - mesa:src/panfrost/present_kit/pan_present_kit.h
  - mesa:src/panfrost/d3d12/tests/d3d12_present_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_present_rules_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_queue.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_cmd.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_present.h
  - mesa:src/panfrost/d3d12/d3d12_present_backend.h
---
# flip 呈现

D3D12 的翻页呈现：命令列表表的 `pfnPresent` 把源与目的资源所在堆的分配句柄、命令队列的运行时上下文与硬件队列交给运行时，设备核心表的 `pfnGetPresentPrivateDriverDataSize` 回答呈现用的私有数据大小。翻页呈现不录 GPU 命令，内核的 flip 帧也不读私有数据。映射层（D3D9On12、D3D11On12）交来的窗口 Blt 呈现先把拷贝模板登记给队列的上下文，源不是可显示资源时拷进按队列复用的线性中转资源再交出。同步间隔与撕裂标志只核取值、不改写：间隔表外的值与撕裂标志的不一致各写一行原因。

## 本目录的文件

- [design.md](design.md)：两个入口在表上的位置、呈现的判定次序与拒绝、Blt 呈现（拷贝模板的登记、中转资源的缓存与生命周期、拷贝与内核 Blt 跨子队列的执行次序）、三个出参的取值、分配与上下文句柄的取法、同步间隔与撕裂的核对、私有数据大小为 0 的原因、日志节奏与设计选择。
- [testing.md](testing.md)：主机单测的覆盖与取值、开发板判据。
- [reference.md](reference.md)：两个入口的原型与参数、三个出参结构的字段、纯函数、拒绝原因表、日志行与排查用的日志字段、单测。
- [platform.md](platform.md)：运行时交下来的同步间隔与撕裂标志、dwm 的直接翻转询问、内核的翻页与段选择，以及内核侧五个注册值不存在时的含义。

## 职责

- 负责：命令列表表 `pfnPresent` 的面与出参判定。源面（以及 `hDstResource` 非空时的目的面）须是建出的可显示资源、子资源为 0；收下时填三个出参，拒绝时出参保持零值并经命令列表的错误回调报告给运行时。
- 负责：Blt 呈现（`Flags` 带 `Blt` 位）：把与 D3D 用户态驱动共用的拷贝模板登记给队列的上下文；源不是可显示资源时在运行时交来的命令列表里先录一道全屏障、再把源拷进按队列缓存（按格式与宽高，至多 4 份）的线性中转资源，交出它的分配，换下的中转资源在队列的提交点完成之后释放。
- 负责：同步间隔与撕裂标志的取值核对。`FlipInterval` 取 0～5 时原样收下；表外值原样留给运行时与内核（本驱动不覆盖同步间隔）并写一行原因；`Flags.AllowTearing` 与 `DXGI_DDI_FLIP_INTERVAL_IMMEDIATE_ALLOW_TEARING` 两侧不一致时写一行。两侧都不改写，同步间隔的覆盖字段恒为假。
- 负责：立体呈现（`SurfacesToPresent` 为 2）的拒绝，原因行写出面数、两个面句柄与命令队列。
- 负责：设备核心表 `pfnGetPresentPrivateDriverDataSize` 的回答，恒为 0。
- 负责：呈现的日志节奏：前 8 次呈现与参数变化时写全参数行，之后每 600 次写一行计数，详细开关下每次都写；脏矩形与 `OptimizeForComposition` 只进详细行。
- 不负责：可显示资源的判定与建法，归[可显示资源](../displayable/README.md)（`D12-PRES-DISP`）；本模块只经 `d3d12_texture_displayable_plan` 查标记，经 `d3d12_resource_allocation` 取分配句柄。
- 不负责：DXGI 表的各项，归[DXGI 函数表](../dxgi-ddi/README.md)（`D12-PRES-DXGI`）。
- 不负责：队列的呈现句柄查询，归[命令队列](../../queues/command-queues/README.md)（`D12-QUE-QUEUE`）；本模块只调用 `d3d12_queue_present_handles`。
- 不负责：运行时与内核怎样决定这一帧能不能撕裂、dwm 怎样判直接翻转，归[呈现的平台规则](platform.md)；内核接受 flip 帧、翻页与扫描地址的写入，归[flip 类 Present](../../../display/present/flip-present/README.md)（`DSP-PRES-FLIP`）与[翻页](../../../display/scanout/flip/README.md)（`DSP-SCAN-FLIP`）；带目的资源的呈现由内核的 [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)（`DSP-PRES-BLT`）执行拷贝。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_present.c` | 两个入口的实现：判定、三个出参、同步间隔与撕裂标志的原因行、私有数据大小与日志节奏 |
| mesa 的 `src/panfrost/d3d12/d3d12_present.h` | 上述入口的声明，以及单测用的日志节奏复位 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_area.c` | 呈现区把这两项装进设备核心表与命令列表表 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_rules.h` | 面与出参的判定、同步间隔与撕裂标志的取值、脏矩形的摘要（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/d3d12_present_staging.c` | Blt 呈现的拷贝模板登记（按队列一次）与线性中转资源（建、按格式与宽高缓存、按提交点释放） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_present_kit.c` | 拷贝程序在 PanVK 一侧的内部 BO 与经 kmod 组 Escape 的登记 |
| mesa 的 `src/panfrost/present_kit/pan_present_kit.c`、`pan_present_kit.h` | 与 D3D 用户态驱动共用的拷贝程序：编译三个变体、排版、登记载荷 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_present_test.c` | 本模块的单测（`D12-PRES-FLIP`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 呈现参数的纯函数单测（`D12-PRES-FLIP (rules)`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_queue.h` | 内部接口的"队列"一节（子头，只经伞头 `panvk_d3d12.h` 包含） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_cmd.h` | 内部接口的"命令"一节（子头，只经伞头 `panvk_d3d12.h` 包含）：`panvk_d3d12_internal_cmd_present_order` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_present.h` | 内部接口的"呈现"与"Blt 类呈现的拷贝程序"两节（子头，只经伞头 `panvk_d3d12.h` 包含） |
| mesa 的 `src/panfrost/d3d12/d3d12_present_backend.h` | 设备后端表的 present 子表 `struct d3d12_present_backend`：本模块的 `cmd_present_order`、`queue_present_handles` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->
