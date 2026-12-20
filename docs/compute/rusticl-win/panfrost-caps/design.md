# panfrost 计算能力的设计

- 文档号：`CMP-RCL-PCAPS`。

本文件写三个上限为什么这样报告、与硬件和 Vulkan 报告的上限怎样对齐，子组能力的取值与子组数的降级，以及相关设计选择与依赖原因。

## 概述

三个上限只在 `pan_compute_limits_for_arch`（`pan_compute_caps.h`）里计算，屏与单测用同一份判定。单测不用建屏、不访问设备对象。`panfrost_init_compute_caps`（`pan_screen.c`）把计算得出的值填进 `pipe_compute_caps`。取值要与硬件一致，依据是板上 panvk 报告的上限与 panvk 源码。

## 为什么这样报告

- 每组 1024 个线程是 Mali-G610 的硬件上限。panvk 直接把 kmod 的 `props.max_threads_per_wg` 填进 `maxComputeWorkGroupInvocations` 与 `maxComputeWorkGroupSize`（见 `panvk_vX_physical_device.c`），WDDM 后端该值取自 GPU_INFO 的 `thread_max_workgroup_size`（见 `pan_wddm_kmod.c`）。OpenCL 与 Vulkan 报告同一个数，应用在两边的上限一致。
- 每个方向的上限不低于一组的总线程数，Vulkan 与 OpenCL 都要求这样；否则一维工作组按上限声明就过不了校验。1024 与 1024 相等，满足要求。
- Midgard 保持 128。寄存器用满时硬件只支持 64 个线程；管线规范的最小值是 128，因此报告 128，由编译器限制受影响内核的寄存器分配。更大的每组线程数在 Midgard 上行为不可预测。
- 共享内存封在 32 KiB。`MALI_LOCAL_STORAGE` 的 `wls_size` 可以到 (7 << 30) 字节，但这块内存本身落在全局内存上，panvk 认为报告这么大没有意义（见 `panvk_vX_physical_device.c`）。板上同值 32768。

每组线程数变大后，寄存器分配仍由编译器按实际用量限制：`pan_compute_max_thread_count` 取 `max_threads_per_wg`、每核线程数与寄存器数的较小值 [参考: src/panfrost/lib/pan_props.c:57]。因此报告 1024 不会让寄存器用满的内核超配。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| arch >= 6 报告每组 1024 线程 | 硬件支持每组 1024 线程，开发板上的 Vulkan 驱动也报告 1024；gallium panfrost 的缺省值 256 低于硬件上限，用到 1024 的内核无法运行。因此取 1024，与 Vulkan 对齐。 | 报告 256：低于硬件上限，与 Vulkan 不一致。 | 开发板实测 |
| 每个方向上限等于一组总线程数（1024） | 当每个方向上限低于总线程数时，一维工作组按上限声明过不了校验。因此每个方向取 1024，与总线程数相等。 | 每个方向取小于 1024 的值：一维工作组声明失败。 | Vulkan 与 OpenCL 的校验要求 |
| Midgard 报告 128 | 当寄存器用满时 Midgard 硬件只支持 64 个线程，管线规范的最小值是 128。因此报告 128，由编译器限制受影响内核的寄存器分配。 | 报告 64 或更大：64 低于规范最小值，更大在 Midgard 上行为不可预测。 | 见 `pan_compute_caps.h` |
| 共享内存报告 32768 | 当 `MALI_LOCAL_STORAGE` 的 `wls_size` 可到 (7 << 30) 字节、但这块内存落在全局内存上时，报告那么大没有意义。因此封在 32 KiB，与开发板上 panvk 同值。 | 报告 `wls_size` 的上限：与 panvk 不一致，且落在全局内存上没有实际收益。 | 开发板实测 |
| 三个数放在头文件的纯函数里 | 当屏与单测要判同一组上限时，把判定放在 `static inline` 的纯函数里，单测不用建屏、不访问设备对象。 | 直接写在 `pan_screen.c` 的建屏里：单测要建屏才能验。 | 见 `pan_compute_caps.h` |

## 子组能力

arch >= 6 的设备报告子组，rusticl 据此报告 `__opencl_c_subgroups`、`cl_khr_subgroup_shuffle`、`cl_khr_subgroup_shuffle_relative`，`CL_DEVICE_MAX_NUM_SUB_GROUPS` 为 64（Mali-G610）。四个字段只在 `pan_subgroup_caps_for_arch`（`pan_subgroup_caps.h`）里计算：

| 字段 | Mali-G610 的取值 | 来源 |
|---|---|---|
| `pipe_compute_caps::subgroup_sizes`（子组宽的位掩码） | 16 | `pan_subgroup_size`：硬件一个线程束的线程数 [参考: src/panfrost/compiler/pan_compiler.h:366-380] |
| `pipe_compute_caps::max_subgroups` | 64 | 每组线程上限 1024 除以子组宽 16 |
| `pipe_caps::shader_subgroup_supported_stages` | 只有计算阶段 | OpenCL 只在计算阶段用子组 |
| `pipe_caps::shader_subgroup_supported_features` | 10 种运算 | 与 Vulkan 驱动报告的一组逐位相同 [参考: src/panfrost/vulkan/panvk_vX_physical_device.c:901-908] |

rusticl 在三项同时成立时认为设备支持子组：`max_subgroups` 大于 0、子组宽只有一种、运算里有 BASIC [参考: src/gallium/frontends/rusticl/core/device.rs:1206-1216]。Midgard（arch < 6）的 `max_subgroups` 为 0，不报告子组。

这项能力是硬件与编译器实际支持的，不是多报：

- 子组运算由 Mali 编译器实现。OpenCL 与 Vulkan 用同一个编译器编内核，Vulkan 驱动在同一块硬件上报告同一组运算。
- 子组的划分不依赖编译时的工作组大小。硬件把一个工作组的线程按线性序号每 16 个分成一个线程束；编译器把子组号降成"线性序号除以子组宽"，线性序号用运行时读到的工作组大小算 [参考: src/panfrost/compiler/bifrost/bifrost_compile.c:6346-6366]。工作组大小固定或可变，这段降级都成立。
- 编译器的降级里只有子组数一项按编译时的工作组大小算，见下一节。

## 子组数的降级

OpenCL 内核调用 `get_num_sub_groups()` 时，NIR 里是 `load_num_subgroups`。它的值是"工作组的线程数向上取整除以子组宽"。

编译器自己的降级只会算常数：它断言工作组大小在编译时已知，再用 `info.workgroup_size` 算 [参考: src/panfrost/compiler/bifrost/bifrost_compile.c:6372-6382]。OpenCL 内核不带 `reqd_work_group_size` 时，工作组大小到 `clEnqueueNDRangeKernel` 才确定，rusticl 交给驱动的 NIR 里 `info.workgroup_size_variable` 为真，这类内核进编译器就断言中止。一致性测试的 `sub_group_dispatch` 用例就是这种内核 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/api/test_sub_group_dispatch.cpp:20-28]。Vulkan 的计算着色器总是带固定的工作组大小，Vulkan 驱动因此不会遇到这个断言。

驱动在进编译器之前换掉这条指令。`panfrost_shader_compile`（`pan_shader.c`）对计算程序先调 `pan_nir_lower_num_subgroups`（`pan_nir_lower_num_subgroups.h`），再调编译器的前处理：

| 工作组大小 | 换成 |
|---|---|
| 可变 | `(size.x * size.y * size.z + 子组宽 - 1) >> log2(子组宽)`，`size` 是 `load_workgroup_size` |
| 固定 | 常数，值与编译器按固定大小算的相同 |

`load_workgroup_size` 由 `panfrost_nir_lower_sysvals` 换成系统值 `PAN_SYSVAL_LOCAL_GROUP_SIZE`，每次派发时 `panfrost_upload_local_group_size_sysval`（`pan_cmdstream.c`）写入当次的工作组大小。因此同一个编译产物在不同的工作组大小下都返回正确的子组数。

两种情况都在驱动一侧换掉，编译器不再见到这条指令，子组数只有一处算法。其他读子组信息的指令不需要同样处理：子组宽是常数；子组号按上一节所述读运行时的工作组大小；子组内序号由硬件给出。

## 设计选择（子组）

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 子组数在 gallium panfrost 一侧降级 | 工作组大小的系统值由 gallium panfrost 上传，降级放在同一侧，不改 Mali 编译器，Vulkan 驱动的行为不变。 | 改编译器里的降级：Vulkan 驱动与编译器的其他使用者都受影响，而它们没有可变的工作组大小。 | `pan_nir_lower_num_subgroups.h`、`pan_shader.c` |
| 降级放在驱动而不是 rusticl | 子组宽是驱动的硬件参数；rusticl 对所有驱动共用，其他驱动各有自己的子组数实现。 | 在 rusticl 里换算：要让 rusticl 知道每个驱动的子组宽取法，并改变其他驱动收到的 NIR。 | `pan_subgroup_caps.h` |
| 固定的工作组大小也在这里换成常数 | 一个函数给出两种情况的结果，单测能在不运行编译器的条件下核对两种情况。 | 固定时留给编译器：同一个量有两处算法。 | `pan_nir_lower_num_subgroups.h` |
| 继续报告子组，不因断言而关掉能力 | 硬件与编译器支持子组，缺的只是一条指令在可变工作组大小下的算法。 | 不报告子组：用子组的 OpenCL 程序全部不能运行。 | `pan_subgroup_caps.h`、`core/device.rs` |

## 图像填充与分层清除

- `clEnqueueFillImage` 经 rusticl 的 `PipeContext::clear_texture` 调 `pipe_context::clear_texture`；gallium panfrost 用通用实现 `u_default_clear_texture`。
- 屏同时报 `vs_instanceid` 与 `vs_layer_viewport` 时，通用实现把图像的全部层交给一次分层清除；屏不报 `vs_layer_viewport` 时逐层清。gallium panfrost 的屏报告 `vs_layer_viewport`（D3D11 的顶点着色器写层号与视口号需要它），三维图像与图像数组的填充因此走分层清除。
- 一个批最多绑 256 层。深度超过 256 的三维图像由 gallium panfrost 的清除入口分段，每段不超过 256 层，每层都被填到；规则与日志行见 [panfrost Windows 后端的设计](../../../d3d-umd/gallium/panfrost-win/design.md) 的"多层目标的清除"一节。
- 一维、二维图像与不超过 256 层的图像只有一段，路径与不分段时相同。

## 超大派发的分段提交

一次 `clEnqueueNDRangeKernel` 的线程数（工作组数 × 每组线程数）超过上限时，rusticl 把它切成多次 `launch_grid`，每次是一个提交。

原因是 Windows 的超时检测：

- 一个提交在 GPU 上连续执行超过 `TdrDelay`（缺省 2 s），这段时间里节点上没有别的完成、也没有调度抢占时，系统复位节点，见 [抢占的设计](../../../kmd/scheduling/preemption/design.md) 的"系统侧的复位条件"一节。GPU 内核驱动无法避免这次复位，那一节给出的做法是提交方拆小派发。
- 复位之后这个设备处于错误态：上下文栅栏读到饱和值，读回的等待返回 `-ENODEV`，`clEnqueueReadImage` 返回 `CL_OUT_OF_RESOURCES`；此后的提交返回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（`0xC01E0200`），同一进程里后面的工作全部失败。
- 切开之后每段完成时都有一次完成上报，系统的超时从这次上报起重新计时。段与段在同一个队列上依次执行，不需要在 CPU 上等。

规则：

| 项 | 规则 | 位置 |
|---|---|---|
| 上限 | 一个提交 16,777,216 个线程。环境变量 `RUSTICL_MAX_LAUNCH_THREADS` 改这个值，0 表示不切 | `core/platform.rs` 的 `PlatformDebug::max_launch_threads` |
| 步长 | 从最高维起收缩，低维尽量保持整行；每段线程数不超过上限；一个工作组的线程数已经超过上限时每段一个工作组 | `util/math.rs` 的 `launch_grid_steps` |
| 不超过上限的派发 | 步长等于硬件每维的工作组数上限，循环、内核变体与提交数都与不切时相同 | `core/kernel.rs` 的 `Kernel::launch` |
| 被切开的派发 | 用带工作组号偏移的内核变体，每段把自己的偏移写进内核输入；这与工作组数超过硬件每维上限时的切分是同一个循环 | `core/kernel.rs` 的 `Kernel::launch` |
| 日志 | 每个进程第一次切分时写一行，写出内核名、线程数、工作组数与工作组大小、上限、段数与每段的工作组数 | `core/kernel.rs` 的 `Kernel::launch` |

日志行的原文：

```
rusticl: launch of kernel test_image_dim with 268419072 threads (16383x16x1 work groups of 1x1024x1) exceeds 16777216 threads per submit (RUSTICL_MAX_LAUNCH_THREADS), split into 16 submits of at most 16383x1x1 work groups (logged once per process)
```

上限的依据是开发板实测。内核是图像拷贝（每个线程 `read_imagef` 一次、`write_imagef` 一次），图像是线性布局的 `r8g8b8a8_unorm`，表中每一行是一次提交，GPU 时钟 594 MHz：

| 图像 | 工作组大小 | 线程数 | 提交到完成 |
|---|---|---|---|
| 2047×16384 | 1×1024 | 33,538,048 | 0.147 s |
| 4095×16384 | 1×1024 | 67,092,480 | 0.549 s |
| 8191×8192 | 1×1024 | 67,100,672 | 0.919 s |
| 8191×16384 | 1×1024 | 134,201,344 | 1.798 s |
| 16383×8192 | 1×1024 | 134,209,536 | 1.839 s |
| 16383×16384 | 1×1024 | 268,419,072 | 没有完成，提交后 2.2 s 被系统复位 |
| 16384×16383 | 1024×1 | 268,419,072 | 0.109 s |

- 耗时取决于工作组的形状，不只取决于线程数：同样 268,419,072 个线程，工作组沿行排列（1024×1）时 0.109 s，沿列排列（1×1024）时超过 2 s。沿列排列时一个工作组的 1024 个线程落在 1024 行上，线性布局的图像每行相隔 65,532 字节，每个线程访问不同的页 `[推断]`。
- 沿列排列时每个线程的耗时随图像宽度增加：宽 2047 时约 4.4 ns，宽 8191 时约 13.4 ns。按这个趋势，宽 16383 时一段 16,777,216 个线程约 0.4 s `[推断]`，是 `TdrDelay` 的五分之一。
- 4096×4096 的图像（16,777,216 个线程）恰好不切。

限制：上限按线程数判定，不知道内核每个线程要执行多久。每个线程的耗时比上表的拷贝内核长 5 倍以上的内核，一段仍可能超过 2 s；这时用 `RUSTICL_MAX_LAUNCH_THREADS` 调小上限。单个工作组自身执行超过 2 s 的内核无法靠切分解决。

## 设计选择（分段提交）

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 在 rusticl 的派发循环里切 | 工作组数超过硬件每维上限时 rusticl 已经按偏移切分，带偏移的内核变体在开发板上通过了一致性测试；切分只多一个步长的计算 | 在 gallium panfrost 的 `launch_grid` 里用 `JOB_OFFSET` 寄存器切：对所有前端生效，但 gallium 一侧的内核编号是否随这组寄存器偏移没有在开发板上验证过 | `core/kernel.rs` 的 `Kernel::launch` |
| 按线程数判定 | 提交之前能知道的只有工作组数与工作组大小 | 按上一段的实际耗时调整下一段：要在段与段之间等完成，派发变成同步的 | `core/kernel.rs` 的 `Kernel::launch` |
| 上限 16,777,216 | 实测最慢的形状下一段约 0.4 s；4096×4096 以内的图像处理不受影响 | 更大（134,209,536 个线程实测 1.84 s，离超时不到 0.2 s）；更小（常见尺寸的派发也被切开，改用带偏移的内核变体） | 开发板实测（本文件"超大派发的分段提交"的表） |
| 建上下文时不置 `DisableGpuTimeout` | 置位后系统改为向内核驱动查询引擎状态，这条路径没有在开发板上验证过 | 置位：长内核不需要切分 | `core/platform.rs` 的 `PlatformDebug` |

## 依赖的原因

- 本模块填的值要经 [设备探测](../device-probe/README.md)（CMP-RCL-PROBE）创建的 panfrost 屏报告给 rusticl；屏无法创建时这三个上限无法报告。
- 取值要与硬件一致，依据是板上 panvk 报告的上限；没有板上 Vulkan 对照前，取值只能标为未验证。
