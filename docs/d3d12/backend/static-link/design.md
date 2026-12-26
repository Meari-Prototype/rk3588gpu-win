# 静态链接的设计

本文件写 PanVK 的静态库怎样划分、Vulkan 驱动与 D3D12 驱动各自怎样链接它，以及这些做法成立的条件。检查命令与验证记录见 [testing.md](testing.md)。

## 概述

PanVK 的代码分两类：

- 与 GPU 架构无关的代码：缓冲区、图像、内存、实例、物理设备、命令池、NIR 降低等，编一份。
- 与架构有关的代码：每个文件按 `-DPAN_ARCH=<版本>` 编一份，v6、v7、v10、v12、v13 各一套。

第一类编成静态库 `libpanvk`。它被两个 DLL 链接：Vulkan 驱动 `vulkan_panfrost.dll` 与 D3D12 驱动 `rk3588gpu_umd12.dll`。两个驱动因此共用同一份目标文件，D3D12 前端不必另写一套缓冲区、内存与着色器流程。

第二类仍是五个静态库 `panvk_v6`、`panvk_v7`、`panvk_v10`、`panvk_v12`、`panvk_v13`，由链接方按需要的架构取用。本板是 v10，Vulkan 驱动把五个都整库链接，命令流的入口在编译期各按架构生成一份。

## 静态库的划分

| 进 `libpanvk` | 内容 |
|---|---|
| `libpanvk_files` | 22 个架构无关的源文件，例如 `panvk_buffer.c`、`panvk_image.c`、`panvk_device_memory.c`、`panvk_instance.c`、`panvk_physical_device.c`，以及本项目新增的 NIR 降低与视口、采样位置等文件 |
| `panvk_entrypoints` | 生成的 Vulkan 入口源文件 `panvk_entrypoints.c` 与头文件 |
| `panvk_tracepoints` | 生成的 utrace 追踪源文件与头文件 |

| 不进 `libpanvk` | 归谁 |
|---|---|
| `panvk_vX_*.c` 与 `jm/`、`csf/`、`valhall/`、`bifrost/`、`fifthgen/` 下的文件 | 五个按架构的静态库，每个文件带各自的 `-DPAN_ARCH` |
| Vulkan 运行时（`src/vulkan/runtime/`）与 WSI（`src/vulkan/wsi/`）的库 | 由 `idep_vulkan_runtime`、`idep_vulkan_wsi` 提供，见下面的"依赖的分工" |
| panfrost 的公共代码（`libpanfrost_shared`、`libpanfrost_lib`、`libpanfrost_compiler` 等） | 各自已有的静态库，由链接方链接 |
| D3D12 驱动专用的 PanVK 一侧 `panvk_d3d12_*.c`（含内存互通 `panvk_d3d12_memory.c` 与光线追踪 `panvk_d3d12_rt.c`） | `src/panfrost/d3d12/meson.build` 的 `d3d12_panvk_dev` 与 `d3d12_panvk_dev_shader`，只进 D3D12 驱动与它的单测，Vulkan 驱动一个也不编 |

划分依据是编译参数：架构无关的文件不带 `-DPAN_ARCH`，编出来的目标文件对任何架构都相同；带 `-DPAN_ARCH` 的文件每架构一份，无法合成一个静态库。

`libpanvk_files` 的 22 个源文件对应 Windows 档（`host_machine.system()` 为 `windows`）、`with_perfetto` 与 `with_platform_android` 皆关的配置。`vk_wddm_sync.c` 与 `panvk_wddm_sync_glue.c` 在 Windows 档与 `with_panthor_linux_guest` 档进库，其他档不进；打开 `with_perfetto` 时多 `panvk_utrace_perfetto.cc`，打开 `with_platform_android` 时多 `panvk_android.c`。

## Vulkan 驱动的链接方式

共享库 `vulkan_panfrost` 的源文件为空，改由 `link_whole : [libpanvk] + panvk_per_arch_libs` 取用静态库。

当链接方按引用挑选成员时，静态库里没有引用的对象会被丢弃。Vulkan 驱动的导出是 `vulkan_api_def` 里的三个 `vk_icd*` 入口，它们只引用设备与实例的一部分代码；注册、内存后端与按架构的命令流里有一部分对象没有从入口直接引用。丢弃这些对象会改变驱动行为。因此共享库整库链接 `libpanvk`。整库链接取用的目标文件与逐个源文件参与链接时是同一批。

导出表、`link_args` 与 `link_with` 的列表与逐个源文件链接时相同。导出表由同一份 `vulkan_api_def` 生成，`vk_icdGetInstanceProcAddr`、`vk_icdGetPhysicalDeviceProcAddr`、`vk_icdNegotiateLoaderICDInterfaceVersion` 三项的名称、序号、序号基与条数不随链接方式改变。

## D3D12 驱动的链接方式

`rk3588gpu_umd12` 用 `link_with : [libd3d12umd_fe] + d3d12_panvk_link` 链接，`d3d12_panvk_link` 在 `libpanvk` 存在时含有它，不存在时为空列表。

不整库链接。代价：D3D12 前端引用 PanVK 的函数后，取用到的成员会引用 Vulkan 运行时的符号，链接行必须加上 `libpanvk_link_deps`（含 `idep_vulkan_runtime` 的整库链接），否则这些符号无法解析。前端已经引用 PanVK（内部设备、命令缓冲与呈现经它），DLL 的导出仍只有 `OpenAdapter12`。

`libpanvk` 由 `src/panfrost/vulkan/meson.build` 定义，本目录定义在 `src/panfrost/d3d12/meson.build` 里。mesa 的 meson 变量在整个工程内可见，`src/panfrost/meson.build` 先进入 `vulkan` 再进入 `d3d12`，因此后者写 `is_variable('libpanvk')` 判断即可：Vulkan 驱动没有编出来时（`-Dvulkan-drivers` 不含 panfrost），该变量不存在，DLL 不链接 `libpanvk`，链接行只有 `libd3d12umd_fe`。

## 两个 DLL 的 DllMain 与 CRT 错误输出

两个 DLL 各有一个 DllMain，只编进各自的 DLL，不进 `libpanvk` 与 `libd3d12umd_fe`：`vulkan_panfrost` 用 `src/panfrost/vulkan/panvk_dllmain.c`，`rk3588gpu_umd12` 用 `src/panfrost/d3d12/d3d12_dllmain.c`。D3D12 驱动也链接 `libpanvk`，DllMain 放进静态库会让两个 DLL 取到同一个定义，单测程序也会带上它。两个 DllMain 在 `DLL_PROCESS_ATTACH` 里调用同一个函数 `util_win32_crt_report_to_stderr`（mesa 的 `src/util/u_win32_crt.c`，小库 `mesa_win32_crt`），其余事件不做事。

用途：驱动按 `debugoptimized` 构建，`assert` 生效。UCRT 的 `assert` 在错误模式为 `_OUT_TO_DEFAULT` 时按 CRT 实例的程序类型选输出：控制台程序写标准错误，其余弹"Abort/Retry/Ignore"消息框 [SDK: `C:\Program Files (x86)\Windows Kits\10\Source\10.0.26100.0\ucrt\startup\assert.cpp` 的 `common_assert`]。程序类型只由 EXE 的启动代码经 `_set_app_type` 设置 [参考: `VC\Tools\MSVC\14.44.35207\crt\src\vcruntime\exe_common.inl:44-49`]；静态链接进 DLL 的 CRT 实例没有人设置，停在 `_crt_unknown_app`，因此即使应用是控制台程序，驱动里的 `assert` 也弹消息框。经 ssh 运行时无人应答，进程挂住约 11 秒后才结束（开发板实测：x64 FFmpeg 转储的栈为 `abort` ← `common_assert_to_message_box`）。

函数做两件事：`_set_error_mode(_OUT_TO_STDERR)`，`assert` 失败时写一行到标准错误再 `abort`；`_set_abort_behavior(0, _WRITE_ABORT_MSG)`，只清写 abort 消息一位（调试版 CRT 用它弹框）。`_CALL_REPORTFAULT` 保留：`abort` 仍以 `__fastfail(FAST_FAIL_FATAL_APP_EXIT)` 结束进程，WER 仍然生成转储 [SDK: `ucrt\startup\abort.cpp`]。转储是开发板上定位驱动内 `assert` 的依据。两个调用只写 CRT 的全局量，不加载库、不取锁，在加载器锁下调用是安全的。

只在本模块的 UCRT 为 DLL 私有时设置。UCRT 来自系统共享的 `ucrtbase.dll` 时，错误模式、abort 行为与程序类型都是整个进程共用的，驱动修改这些设置会改变应用自己的 CRT 行为，因此不改。判定在构建时做，结果是小库的编译宏 `MESA_WIN32_PRIVATE_UCRT`（`src/util/meson.build`）：

| 条件 | 判定 |
|---|---|
| `b_vscrt` 为 `mt`、`mtd` 或 `static_from_buildtype`，且 `c_link_args`、`cpp_link_args` 里都没有 `/NODEFAULTLIB:libucrt*.lib`，也没有不带冒号的 `/NODEFAULTLIB` | 私有（1） |
| 其余情况，含混合 CRT（`/MT` 编译，链接时 `/NODEFAULTLIB:libucrt.lib` 加 `ucrt.lib`）与 `/MD` | 共享（0），函数不做事 |

- 不能只凭 `_DLL` 判定：混合 CRT 同样按 `/MT` 编译、没有 `_DLL`，UCRT 却来自 `ucrtbase.dll`。`u_win32_crt.c` 只用 `_DLL` 做一致性检查（宏为 1 而 `_DLL` 已定义时编译报错）。
- 本项目各档的结果：x64（`mesa/cross/win-x64-clangcl.ini` 只设 `b_vscrt='mt'`）为私有，导入表没有 `api-ms-win-crt-*`；ARM64（`aarch64-clangcl.txt`）与 x86（`i686-clangcl.txt`）是混合 CRT，为共享，导入表有 `api-ms-win-crt-*`。meson 配置时打印一行 `u_win32_crt: MESA_WIN32_PRIVATE_UCRT=<0 或 1>`。
- ARM64 与 x86 的现状：驱动里的 `assert` 走进程共享的 `ucrtbase.dll`，输出由应用决定。应用的 EXE 动态链接 UCRT 且为控制台程序时，启动代码已把共享实例的程序类型设为控制台，`assert` 写标准错误、不弹框；GUI 程序，或 EXE 自带静态 CRT、用 mingw 的 `msvcrt.dll` 时，共享实例的程序类型不是控制台，`assert` 仍弹消息框 `[推断]`（依据同上两处源码）。驱动不改这一行为。

## 按架构的模板

与 GPU 架构有关的代码放 `d3d12_vX_*.c`，做法照 PanVK：

| 项目 | 写法 |
|---|---|
| 源文件 | `d3d12_vX_arch.c` 填函数表，`d3d12_vX_views.c` 编缓冲描述符，`d3d12_vX_sampler.c` 编采样器描述符。三份都不是每个架构一个文件 |
| 编译 | `src/panfrost/d3d12/meson.build` 的 `d3d12_umd_arch_libs` 把这三份按 `-DPAN_ARCH=10`、`12`、`13` 各编一份静态库：`d3d12umd_arch_v10`、`d3d12umd_arch_v12`、`d3d12umd_arch_v13` |
| 符号 | 文件里的 `d3d12_per_arch(arch_funcs)` 展开成 `d3d12_v10_arch_funcs`、`d3d12_v12_arch_funcs`、`d3d12_v13_arch_funcs`，三份互不冲突 |
| 支持的架构 | 只有 CSF 的 v10、v12、v13。JM 的 v6、v7、v9 与 Midgard 没有表；`PAN_ARCH` 取别的值在预编译期报错 |
| 链接 | `d3d12_arch_get()` 里那个 switch 引用三张表，因此 DLL 与每个链接前端的单测都要 `link_with` 这三份库。GPU 号取自内核设备，是运行期的值，三份表都进 DLL |

- 宏与取表在 `d3d12_arch.h`：`d3d12_arch_name()` 拼架构后缀，`d3d12_per_arch()` 按 `PAN_ARCH` 选后缀，`d3d12_arch_get()` 按架构号返回表，没有编表的架构返回 NULL。
- 表里有 `name` 与五项描述符编码：四项缓冲描述符与一项采样器。`name` 返回 `v10`、`v12`、`v13` 之一。缓冲的四项定义在 `d3d12_vX_views.c`，采样器一项在 `d3d12_vX_sampler.c`，`d3d12_vX_arch.c` 只把函数指针填进表。架构无关的调用方经表调用，不引用带后缀的名字。

五项编码（`out` 指向 32 字节）：

| 项 | 作用 |
|---|---|
| `pack_buffer(address, size, out)` | Buffer。写入地址与 32 位字节数。v12、v13 的 Size hi 保持 0。CBV、原始缓冲、结构化缓冲与辅助数组的 SSBO 描述符用它 |
| `pack_null(out)` | Null。32 字节全为 0 |
| `pack_texel_buffer(pipe_format, address, elements, out)` | 类型化缓冲。调用该架构的 `pan_buffer_texture_emit`，写入种类 Structure、步长、硬件格式与字节数。v12、v13 的字节数含 Size hi |
| `texel_buffer_format_supported(pipe_format)` | 本架构的格式表是否带 `PAN_BIND_TEXEL_BUFFER`。`PIPE_FORMAT_NONE`、表外的值与硬件格式号 0 回假 |
| `pack_sampler(params, out)` | Sampler。把采样器参数（过滤、寻址、比较、归约、各向异性、LOD 与边框色）写成 32 字节的描述符。三个架构的 Sampler 结构逐字段相同，三份编码对同一组参数逐字节相同 |

缓冲四项的字段与 PanVK 现有的缓冲描述符相同，说明见[缓冲视图](../../binding/buffer-views/design.md)的"编码"；采样器一项的字段见[采样器](../../textures/samplers/design.md)的"编码"。三份静态库编译时带 `idep_pan_packers` 与 `inc_panfrost`，以便包含 genxml 的打包头和 `pan_buffer_texture_emit` 的声明。该函数的实现在 `libpanfrost_lib` 里，不在这三份库里。只链接这三份库的单测要再链接 `libpanfrost_lib`。

### 建设备时选表

`pfnCreateDevice` 在建出 kmod 设备与内部 PanVK 设备的五步之后，按三步选出表，存进设备对象的 `arch_funcs`：

1. GPU 号：设备后端表的 `gpu_info` 项交出的 `gpu_id`，即内核设备 `DEV_QUERY` 的 `GPU_INFO` 报的 32 位原值，PanVK 判架构用的是同一个值（`props.gpu_id`）。
2. 架构号：`d3d12_arch_from_gpu_id()`。规则与 panfrost 的 `pan_arch()` 相同：Bifrost 与 Valhall 起，GPU 号的高 4 位就是架构号；Midgard 的几个老式号另查表。
3. 函数表：`d3d12_arch_get()`。

- 开发板实测 `gpu_id` 为 `0xa8670005`，得到架构 10（Mali-G610）。
- 选到表时写一行关键行，例如 `pfnCreateDevice: gpu_id=0xa8670005 is arch 10 (v10), per-arch function table selected`。上板时从这一行看出选的是哪一份。
- 后端交不出 GPU 参数、或架构不是 10、12、13 时，写一行原因（GPU 号与架构号），按相反次序拆掉五步，建设备返回 `E_FAIL`：缓冲描述符与采样器描述符的编码、2 倍采样的判定都经这张表，没有表时设备无法使用。
- 适配器级的能力回答（`d3d12_caps.c` 的空描述符判定）在 `OpenAdapter12` 之后、不一定有设备时回答，GPU 号取打开适配器时从适配器私有信息读到的硬件事实，同样经 `d3d12_arch_from_gpu_id()` 换算。设备一侧按内核设备报的 GPU 号选表，不用这份硬件事实。

### 与 PanVK 的差别

| 项目 | PanVK | D3D12 前端 | 原因 |
|---|---|---|---|
| 架构数 | 五个：v6、v7、v10、v12、v13 | 三个：v10、v12、v13 | D3D12 前端只面向有 CSF 指令流的 GPU |
| 分发方式 | `panvk_arch_dispatch(arch, name, …)` 逐个 switch，不支持时 `UNREACHABLE` | 建设备时取一次函数表存进设备对象，之后经表调用；不支持的架构返回 NULL，由调用方写原因 | Vulkan 的入口是按架构各生成一份的 API 函数，收不进一张表；本前端的对象按设备分层，表只选一次 |
| 宏的位置 | `panvk_macros.h` 里同时给 `panvk_arch_name` 与三个 dispatch 宏 | `d3d12_arch.h` 只给 `d3d12_arch_name`、`d3d12_per_arch` 与 `d3d12_arch_get()` | 本前端只需要一处取表 |
| 按架构的文件 | 二十多个 `panvk_vX_*.c`，另有 `csf/`、`jm/`、`valhall/` 等按架构的子目录 | `d3d12_vX_arch.c`、`d3d12_vX_views.c` 与 `d3d12_vX_sampler.c`，与其它文件同目录 | 按架构的内容是选表、缓冲描述符与采样器描述符；多了以后再分子目录 |
| 架构的来源 | 内核设备的 `props.gpu_id` | 同上；本步先按本板 GPU 回答 | 建设备时还没有内核设备 |

## 依赖的分工

依赖分两处：

| 变量 | 内容 | 谁用 |
|---|---|---|
| `libpanvk` 的 `dependencies` | 编译用的依赖：`idep_nir`、`idep_pan_packers`、`idep_vulkan_util`、`idep_vulkan_runtime_headers`、`idep_vulkan_wsi_headers`、`idep_mesautil`、`panvk_deps`、`dep_libdrm` | 编静态库时的头文件路径与预定义宏 |
| `libpanvk_link_deps` | 链接用的全套依赖，比上一行多 `idep_vulkan_runtime`、`idep_vulkan_wsi` 两个整库链接的依赖，另含 `dep_dl`、`dep_elf`、`dep_m`、`dep_thread`、`dep_valgrind` | 链接 `libpanvk` 的 DLL |

两个整库链接的依赖不能放在静态库上。Windows 的 meson 后端建静态库时把依赖里整库链接的档案并进本库（电脑实测：`libvulkan_lite_runtime.a.p/`、`libvulkan_runtime.a.p/`、`libvulkan_instance.a.p/`、`libvulkan_wsi.a.p/` 下共 66 个成员出现在 `libpanvk.a` 里）。链接方再整库链接同一批档案时，同一个函数有两份定义，`lld-link` 报 `duplicate symbol` 并停止。因此整库链接的依赖移到链接方，编译用的头文件依赖留在静态库里；两处的编译参数相同，目标文件不变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 架构无关的文件单独编成静态库 | 两个 DLL 共用同一份目标文件，改动一处两边同时生效 | 两个 DLL 各自编译同一批源文件 | `[推断]` |
| 共享库整库链接静态库 | 只按引用取用成员会丢弃没有引用的对象，改变驱动行为 | `link_with` 静态库 | `[推断]` |
| D3D12 驱动按引用链接静态库 | 前端只取用它引用到的 PanVK 成员，不必整库链接 | 整库链接；整库链接会把 Vulkan 运行时的对象一并拉进 DLL | `[推断]` |
| 整库链接的依赖放在 `libpanvk_link_deps` | 放在静态库上会被并进本库，链接方整库链接时报 `duplicate symbol` | 静态库带全套依赖 | 电脑实测（见上一节） |
| 静态库变量由 Vulkan 目录定义、D3D12 目录按 `is_variable` 判断 | meson 变量在整个工程内可见，两个子目录不需要共享父目录的变量 | 在 `src/panfrost/meson.build` 里定义静态库 | `[推断]` |
| 按架构的代码用一份源文件编三份 | 选表与缓冲编码各是一份源文件，符号由宏加后缀区分，改一处三份同时生效 | 三个内容不同的源文件 | `[推断]` |
| 建设备时选一次表，存进设备对象 | 架构在一个设备的寿命内不变，之后每次调用不必再 switch | 每次调用按架构 dispatch | `[推断]` |
| 选不到表时返回 `E_FAIL` 并拒绝建设备 | 缓冲描述符与采样器描述符的编码、2 倍采样判定都经这张表，没有表时设备无法使用 | 不拒绝建设备 | `[推断]` |
| 两个 DLL 装载时把私有 CRT 的错误输出改为标准错误，保留 `_CALL_REPORTFAULT` | 私有 CRT 的程序类型无人设置，`assert` 弹消息框挂住进程；保留快速失败与 WER 转储供定位 | 关闭 `assert`（改构建类型或 `b_ndebug`）；连同 `_CALL_REPORTFAULT` 一起清掉（失去转储） | `ucrt\startup\assert.cpp`、`ucrt\startup\abort.cpp` |
| 私有 CRT 的判定按 `b_vscrt` 与链接参数在构建时给出 | 混合 CRT 与纯静态 CRT 都没有 `_DLL`，只有链接参数能区分；共享 CRT 下这两个设置是进程级的 | 只看 `_DLL`；按架构写死 | `mesa/cross/*.txt` 与 `win-x64-clangcl.ini` 的 CRT 一段 |
| 架构号由 GPU 号换算，规则与 panfrost 的 `pan_arch()` 相同 | 与 PanVK 判架构的依据一致，不另立一张 GPU 号到架构的表 | 自己写一张换算表 | `[推断]` |

## 术语

| 术语 | 定义 |
|---|---|
| 静态库 | 目标文件的档案，链接时才取用其中的成员。 |
| 整库链接 | 取用静态库的全部成员，不按引用挑选。meson 里写 `link_whole`，Windows 上展开成 `/WHOLEARCHIVE`。 |
| 成员 | 静态库里的一个目标文件。 |
| 头文件依赖 | 只提供头文件路径与预定义宏的依赖，不链接任何库，例如 `idep_vulkan_runtime_headers`。 |
