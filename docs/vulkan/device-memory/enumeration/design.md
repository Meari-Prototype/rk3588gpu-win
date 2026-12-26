# 设备枚举的设计

本文件写 Vulkan 驱动在 Windows 上枚举物理设备的流程：枚举钩子怎样接上、适配器怎样识别、物理设备怎样建立，多设备下的 LUID 约定，以及枚举与建逻辑设备各步失败时的返回值。

术语见 [设备枚举](README.md)（`VK-DEV-ENUM`）的术语表。以下 `panvk_instance.c`、`panvk_physical_device.c`、`panvk_device_init.h`、`panvk_vX_physical_device.c`、`panvk_vX_device.c`、`csf/panvk_vX_gpu_queue.c` 指 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/` 下的文件，`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_xport_kmt.c` 指 `src/panfrost/lib/kmod/` 下。

## 概述

上游 PanVK 按 DRM 设备节点枚举物理设备：`try_create_for_drm` 钩子靠 `drmGetDevices2` 列出节点。Windows 上没有 DRM 设备节点，该钩子取不到任何东西，本项目改用 `physical_devices.enumerate` 钩子，做法与 dzn 相同。

四条依赖：

- 枚举与识别要用 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD`）的适配器枚举：适配器列表、私有数据查询与 LUID 都在那里。原因是本模块只做 Vulkan 侧的适配与属性填写，D3DKMT 调用与内核侧应答由该模块负责。
- 物理设备初始化按 LUID 建 kmod 设备并从 DEV_QUERY 取属性，同属该依赖。取不到属性时物理设备无法创建，Vulkan 侧无法继续。
- `vkCreateDevice` 按物理设备记下的 LUID 另开 D3DKMT 设备，因此 [Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）依赖本模块先枚举出物理设备。
- 本模块填写的 `deviceLUID` 供加载器使用：加载器按适配器枚举物理设备时用它匹配，规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md#接口%20v7%20与按适配器枚举)。

## 枚举钩子

### 触发条件

当 `vkCreateInstance` 建出实例时，本模块把 `instance->vk.physical_devices.enumerate` 挂到 `panvk_enumerate_physical_devices_win`，不再挂上游的 `try_create_for_drm`。

### 流程

1. `vkCreateInstance` 安装钩子，同时注册实例扩展（其中 `VK_KHR_win32_surface` 在 Windows 上打开）。
2. `vkEnumeratePhysicalDevices` 调到钩子，钩子调 `pan_wddm_kmod_enumerate_adapters`，传入回调 `panvk_wddm_adapter_cb`。
3. 回调对识别出的每个适配器分配一个 `panvk_physical_device`，把适配器 LUID 组合成 `uint64_t` 记进 `wddm_adapter_luid`，初始化物理设备，并把设备挂进实例的物理设备链表。
4. 一个适配器都没识别出时，钩子写一行 `no RK3588 WDDM adapter`，返回 `VK_SUCCESS` 与 0 个设备。
5. 某个适配器的物理设备初始化失败时，回调按 `panvk_device_init.h` 的 `panvk_enum_adapter_action` 处理：
   - 结果是 `VK_ERROR_OUT_OF_HOST_MEMORY`：停止枚举，钩子返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。
   - 其余结果：这个适配器用不了，不挂进链表，继续枚举其余适配器。
6. 钩子返回失败之前，销毁这一次枚举里已经挂进链表的物理设备。原因：运行时不把失败的枚举记为完成，下一次 `vkEnumeratePhysicalDevices` 会重新枚举；不销毁时同一个适配器会被挂两次。

第 4 步必须返回成功：加载器会枚举所有 ICD，任一 ICD 上报失败就把整次枚举判失败，同机其它 ICD 的物理设备也看不到。规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md#接口%20v7%20与按适配器枚举)。

第 5 步的主机内存不足不能按"适配器用不了"跳过。跳过之后本驱动返回 `VK_SUCCESS` 与 0 个设备；所有驱动都没有设备时，应用从加载器收到 `VK_ERROR_INITIALIZATION_FAILED`（开发板实测），得不到"内存不足、可以重试"的结论。本驱动返回 `VK_ERROR_OUT_OF_HOST_MEMORY` 时，加载器把它原样交给应用（开发板实测）。

## 适配器识别

### 触发条件

枚举返回的每个适配器都过一遍判定，判定在 kmod 的 `pan_wddm_kmod_adapter_verdict`。

### 流程

1. 先调 `D3DKMTQueryAdapterInfo` 取 `KMTQAITYPE_ADAPTERTYPE`。查询成功且 `IndirectDisplayDevice` 置位时，该适配器判为间接显示适配器，不采用。
2. 其余适配器再取 `KMTQAITYPE_UMDRIVERPRIVATE`，应答头的魔数为 `QKGR` 时判为本驱动的适配器。
3. 类型查询失败时（例如返回 `0xC0000001`），`D3DKMT_ADAPTERTYPE` 的内容不可信，退回只按应答头的 `QKGR` 判定，并写一行原因：适配器句柄、LUID、类型查询的返回码。
4. 排除间接显示适配器时也写一行原因：句柄、LUID、`KMTQAITYPE_ADAPTERTYPE` 的原值与 `IndirectDisplayDevice` 的取值。
5. 每种原因只写第一次，之后只计数。识别完成后立即关闭枚举返回的适配器句柄。

先查适配器类型的原因：内置虚拟显示器设备启用时，系统多一个间接显示适配器，它对私有数据查询也返回本驱动的应答头。只按应答头识别会把它当成第二块 GPU，两个设备的属性完全相同。排除规则与板上证据见 [README 的排障](README.md#排障)。

同一条判定也用在 kmod 的自枚举路径上：`pan_wddm_kmod_dev_create` 收到 LUID 0 时取第一个本驱动适配器。这条路径是 `pan_kmod_dev_create` 的 Windows 兼容入口，PanVK 建物理设备与逻辑设备都显式传 LUID，不靠它。

### 适配器的枚举入口

`pan_wddm_xport_kmt.c` 用 `D3DKMTEnumAdapters3`，过滤条件包含 `IncludeComputeOnly` 与 `IncludeDisplayOnly`。必须包含 `IncludeComputeOnly`：本板的适配器是 MCDM 的只计算适配器，`D3DKMTEnumAdapters2` 的缺省枚举不含它。`gdi32.dll` 缺 `D3DKMTEnumAdapters3` 入口时退回 `D3DKMTEnumAdapters2`。

## 物理设备建立

### 流程

1. 物理设备初始化时按 LUID 建 kmod 设备：`OpenAdapterFromLuid` 打开适配器，`CreateDevice` 建 D3DKMT 设备，再用四条 `0xC00` Escape 的 DEV_QUERY 取 GPU_INFO、CSIF、TIMESTAMP、GROUP_PRIORITIES 四类属性。
2. 任一类 DEV_QUERY 失败时按适配器不可用处理：写一行 `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)`，物理设备无法创建。
3. 建 kmod 设备失败时，原因是主机分配失败的返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，枚举整次失败；其余原因返回 `VK_ERROR_INCOMPATIBLE_DRIVER`，枚举跳过该适配器，同机其它 ICD 不受影响。两种原因的区分见下文"失败时的返回值"。
4. 属性填完再填 LUID：`pan_wddm_kmod_dev_get_luid64` 取得 LUID，8 字节按内存序原样拷进 `deviceLUID`，`deviceNodeMask` 恒 1，`deviceLUIDValid` 为真。

### 驱动版本标识

`driver_build_sha` 是 32 字节的摘要。`panvk_instance.c` 的 `panvk_CreateInstance` 在创建实例时调用 `panvk_cache_uuid.h` 的 `panvk_driver_build_sha` 计算它。计算经过 Mesa 的 `_mesa_sha1_*` 接口，该接口在本版本 Mesa 中以 BLAKE3 实现，摘要长 32 字节 [参考: mesa/src/mesa-26.0.8/src/util/sha1/sha1.h:17]。本模块上报的三个 UUID 都由它派生：

- `driverUUID` 取 `driver_build_sha` 的前 16 字节。
- `pipelineCacheUUID` 与 `shaderBinaryUUID` 取值相同：对 `driver_build_sha`、GPU ID 与编译环境里由物理设备和进程决定的四个字节（最大着色核号、`RK_GS_XFB_TRACE`、`PANVK_DEBUG=polygon_mode_positions`、子组阶段位 `subgroupSupportedStages`，见下文"着色器缓存键中的编译环境"）再求一次摘要，取前 16 字节。计算位于 `panvk_physical_device.c` 的 `init_shader_caches`，四个字节由 `panvk_shader_compile_env.h` 的 `panvk_shader_compile_env_uuid_hash` 写入。在 Windows 上这次摘要还计入 `init_shader_caches` 所在模块文件的最后写入时间，见下文"改变生成代码时的限制"。

#### 摘要的输入

`panvk_driver_build_sha` 先计入种子，再依次计入五个架构（v6、v7、v10、v12、v13）的布局快照。种子按平台区分：

| 平台 | 种子 |
|---|---|
| Windows | 种子字符串 `PANVK_WIN_BUILD_ID_SEED`，连同结尾的空字符 |
| 非 Windows | 驱动文件的 ELF build-id，补 0 至 32 字节 |

- 种子字符串的组成：`panvk-win <Mesa 版本号> shader-format-<格式版本号>`，例如 Mesa 版本号为 26.0.8、格式版本号为 11 时是 `panvk-win 26.0.8 shader-format-11`。
- Mesa 版本号取 `PACKAGE_VERSION`。格式版本号取 `panvk_cache_uuid.h` 的 `PANVK_SHADER_BINARY_FORMAT_VERSION`。
- 字符串形式 `PANVK_SHADER_BINARY_FORMAT_VERSION_STRING` 由宏从同一个数字生成。数字仅写在一处。
- 种子字符串不含编译日期、编译时刻与源码提交号。Windows 的 PE 文件没有 ELF build-id，因此用种子字符串代替。

#### 布局快照

`panvk_vX_shader.c` 序列化着色器时，把下表中的数据按原始字节写入，读回时按原始字节复制。当这些结构的 C 布局改变而 UUID 不变时，新驱动按新布局解释旧数据，成员的取值错位。因此，布局快照逐项记录这些结构的布局，布局改变时 UUID 随之改变。

| 序列化的数据 | 所在对象 | 类型 |
|---|---|---|
| `info` | 每个变体 | `pan_shader_info` |
| `fau` | 每个变体 | `panvk_shader_fau_info` |
| `cs.local_size` | 计算阶段的变体 | `pan_compute_dim` |
| `fs.input_attachment_read` | 片元阶段的变体 | `uint32_t` |
| 动态缓冲映射表：v10、v12、v13 为 `dyn_bufs.map`，v6、v7 为 `dyn_ubos.map` 与 `dyn_ssbos.map` | 每个变体的描述符信息 | `uint32_t` 数组，按条数复制 |
| `gs_info` | 几何着色器 | `poly_gs_info` |
| `xfb_stride` | 顶点与域着色器 | `uint8_t` 数组 |
| `xfb_info` | 顶点与域着色器 | `nir_xfb_info`，后接按输出个数变长的 `nir_xfb_output_info` 数组 |

快照另列上表中各结构嵌套的结构与数组元素的结构：

- `pan_shader_info` 内：`pan_stats` 及其中的 `midgard_stats`、`bifrost_stats`、`valhall_stats`；`pan_shader_varying`；`pan_ubo_push` 与 `pan_ubo_word`；`bifrost_shader_info` 及其中的 `bifrost_shader_blend_info`、`bifrost_message_preload`；`midgard_shader_info`。
- `nir_xfb_info` 内：`nir_xfb_buffer_info`。

快照的写法：

- 快照由 `panvk_cache_uuid.h` 的 `panvk_shader_layout_compiled` 按各架构编译得出。各架构的 `panvk_vX_cache_uuid.c` 把它提供给 `panvk_CreateInstance`。
- 每个结构一组，组内一个成员一项，展开到标量。`pan_shader_info` 的匿名联合体中，`fs`、`vs`、`cs` 三个结构各列一项，其中每个成员再各列一项。
- 每项记录名字、偏移、尺寸与个数。数组成员记录元素尺寸与元素个数，变长数组的个数记 0。
- 上表第一列的每个数据另记一项，仅记尺寸与个数，偏移记 0。原因：序列化仅写入该数据本身，它在所在对象里的位置不进入序列化的数据。
- 名字同样计入摘要。当成员改名或换成另一个成员时，摘要改变。
- 动态缓冲映射表的容量（数组元素个数）计入快照。当容量变小而旧数据的条数超过新容量时，读回会写到数组之外。

#### 三个 UUID 何时改变

- 当快照的任何一项改变时，三个 UUID 随之改变，无需手工处理。改变包括结构尺寸、成员的偏移或尺寸、数组元素个数与成员名。例如交换 `bifrost_shader_info` 的 `wait_6` 与 `wait_7` 时，两项的偏移改变。
- 当 Mesa 版本号或格式版本号改变时，Windows 上的三个 UUID 改变。
- 当驱动文件的内容改变时，ELF build-id 改变，非 Windows 上的三个 UUID 改变。
- 在 Windows 上增量构建或重新编译同一版本的源码时，三个 UUID 不变。
- UUID 改变后，应用用 `vkGetPipelineCacheData` 或 `vkGetShaderBinaryDataEXT` 保存的数据会被新驱动拒绝。应用首次使用这些管线或着色器时，驱动重新编译。
- 序列化的格式或数据的含义改变时，格式版本号随之递增（哪些改动须递增见下一节），三个 UUID 随之改变，新驱动拒绝旧格式的数据。不拒绝时，新驱动按新格式读旧数据会读错。例如：着色器数据缺少裁剪距离与剔除距离的个数时，两个个数读成 0，片元着色器的距离判断被整段跳过，图元不再被裁剪或剔除；数据缺少编译环境一段时（见下文"着色器二进制的编译环境"），后面的数据被当成编译环境读。
- 现行格式版本号与版本 7 起各版本引入的改动见 `panvk_cache_uuid.h` 中 `PANVK_SHADER_BINARY_FORMAT_VERSION` 定义上方的注释；该注释不列版本 7 之前的改动。

#### 必须手工递增格式版本号的改动

快照仅反映 C 布局。以下改动不改变快照，三个 UUID 也不变，新驱动会按新的格式或含义读取旧的序列化数据。因此，做这类改动时必须递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`：

- 序列化的次序或格式改变：`panvk_vX_shader.c` 的序列化与反序列化函数增删写入的数据、调换次序或改变字段宽度。`panvk_tess.h` 的 `panvk_tess_serialize` 同样适用。
- 上述函数逐字段写入的数据不在快照里，例如细分信息、描述符信息里的条数、裁剪与剔除距离的个数、写内存标志、二进制的字节数、编译环境的各个字节（`panvk_shader_compile_env.h` 的 `panvk_shader_compile_env_to_bytes`，编译环境增删一项时字节数改变）。
- v6、v7 上描述符信息的 `others.map` 按 `uint32_t` 写入，不在快照里。改变它的元素类型时同样须递增。
- 成员的含义或取值的编码改变，而类型与位置不变，例如某个位掩码重新分配各位。
- 改变生成代码或 fau 位含义的驱动侧改动：系统值结构的成员次序或偏移、PanVK 的 NIR 降低。系统值结构 `panvk_graphics_sysvals` 与 `panvk_compute_sysvals`（`panvk_shader.h`）不在快照里，但 `fau.used_sysvals` 按 FAU 字号记位并按原始字节序列化，生成的二进制按成员在结构里的偏移读取系统值。成员的偏移改变后，旧二进制会读到别的系统值。详见下文"改变生成代码时的限制"。
- 编译器改变生成代码的改动，详见下文"改变生成代码时的限制"。

改变 `pan_shader_info` 成员的含义时，还要重新生成预编译内核产物，即构建选项 `-Dpan-precomp-dir` 指向的 `mesa/pregen/` 中的文件。产物按生成时的 `pan_shader_info` 写入着色器信息，生成步骤见 [预编译着色器](../../../umd-common/shader-compiler/precompiled/README.md#怎样重新生成)。

序列化新增一处按原始字节复制的结构时，把它加进 `panvk_shader_layout_compiled` 的快照，并更新单测 `panvk_cache_uuid` 中手写的当前布局。单测无法查出快照未收录的新数据。

#### 布局改变时的单测

当序列化结构的布局改变时，主机单测 `panvk_cache_uuid` 失败。据此更新快照与单测中手写的当前布局，并按上一节判断是否还要递增格式版本号。与布局有关的核对有两项：

- 按 v10 编出的快照与单测中手写的当前布局逐项相同。当成员的偏移、尺寸或数组元素个数改变时，这一项失败。
- 快照的每组结构列出了该结构的全部成员，成员清单取自 clang 的 `__builtin_dump_struct`。当新成员放在填充字节里时，已列成员的偏移与尺寸都不变，仅这一项失败。例如在 `fs.untyped_color_outputs` 之后加一个 `bool`。

单测的全部核对项与运行方法见 [testing.md 的单元测试](testing.md#单元测试)。

#### 改变生成代码时的限制

限制：在 Windows 上，种子（`driver_build_sha` 的来源）仅含 Mesa 版本号与格式版本号，不含驱动文件的内容。以下三类改动会改变生成的二进制或其读取系统值的位置，但不改变快照：

- 编译器：`src/panfrost/compiler/` 与 `src/compiler/` 中改变生成代码的改动。
- PanVK 的 NIR 降低：`panvk_vX_shader.c`、`panvk_vX_nir_lower_descriptors.c` 等处改变生成代码的改动。
- 系统值布局：`panvk_shader.h` 中 `panvk_graphics_sysvals` 与 `panvk_compute_sysvals` 的成员次序或偏移。

`pipelineCacheUUID` 与 `shaderBinaryUUID` 在 Windows 上另计入 `init_shader_caches` 所在模块文件的最后写入时间。DLL 重新链接后模块文件的写入时间改变，这两个 UUID 随之改变，应用保存的管线缓存与着色器二进制不再被接受。因此这三类改动不必靠手工递增 `PANVK_SHADER_BINARY_FORMAT_VERSION` 使 UUID 变化：

- 这三类改动都在 `vulkan_panfrost.dll` 里，重新链接即改变模块标识。
- `driverUUID` 不随模块标识变化：它取自 `driver_build_sha`，用于跨 API、跨进程的外部内存核对，与生成代码无关。
- 格式版本号仍进种子字符串。序列化格式本身改变而布局快照没有查出时，由它区分；布局快照逐成员覆盖按原始字节序列化的结构，格式改变时通常先由快照失败暴露。
- Windows 构建已启用 Mesa 的着色器磁盘缓存（`-Dshader-cache=enabled`），驱动的隐式缓存键同样含模块标识，换驱动包后旧条目一律不命中，见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/design.md)。

### 着色器缓存键中的编译环境

Vulkan 运行时用驱动的 `hash_state` 回调（`panvk_vX_shader.c` 的 `panvk_hash_state`）的结果组成管线缓存中每个着色器的键：图形管线按各阶段分组调用，计算管线以空的图形状态调用 [参考: src/vulkan/runtime/vk_pipeline.c 的 vk_get_graphics_pipeline_compile_info 与 vk_get_compute_pipeline_compile_info]。UUID 相同的两个设备可以共用一份管线缓存，因此键必须包含所有使编译结果不同的输入。

这些输入合称编译环境，定义在 `panvk_shader_compile_env.h`，由 `panvk_vX_shader.c` 的 `panvk_shader_get_compile_env` 按设备与进程取值。缓存键、编译时记下的编译环境与读回着色器二进制时的比对都用这一个函数。编译环境共 12 个字节，`panvk_hash_state` 按 `panvk_shader_compile_env_to_bytes` 的次序写入键，对所有阶段都写入：

| 字节 | 内容 | 取值 |
|---|---|---|
| 0～7 | 已启用的 8 项特性，次序见下表 | 每项 0 或 1 |
| 8 | 预处理内联进着色器的最大着色核号 | `shader_present` 的最高位号；开发板 `0x50005` 是 18 |
| 9 | 环境变量 `RK_GS_XFB_TRACE` 是否打开 | 0 或 1 |
| 10 | `PANVK_DEBUG` 是否含 `polygon_mode_positions` | 0 或 1 |
| 11 | 物理设备报告的子组阶段位 `subgroupSupportedStages` | 第 10 代几何链可用时 `0x3f`，`RK_VK_GS=0` 时 `0x30`，另报网格着色器时加 `0x80` |

编译结果依赖逻辑设备已启用的以下 8 项特性，次序见 `panvk_shader_compile_env.h` 的 `panvk_compile_feature_at`：

| 特性 | 影响编译的位置 |
|---|---|
| `multiViewport` | varying 的固定槽布局（`fixed_varying_mask`）；片元着色器插入按视口号的裁剪 |
| `shaderClipDistance`、`shaderCullDistance` | varying 的固定槽布局；片元着色器插入裁剪与剔除距离的判断 |
| `fillModeNonSolid` | varying 的固定槽布局；顶点与域着色器多编软件变体；片元着色器插入朝向开关 |
| `vertexPipelineStoresAndAtomics` | 顶点与域着色器收集写内存标志，写内存时多编软件变体 |
| `geometryShader` | 顶点着色器多编软件变体（邻接拓扑使用内部直通几何着色器） |
| `pipelineStatisticsQuery` | 片元着色器插入片元调用计数 |
| `nullDescriptor` | 编译输入的 `robust_descriptors`；描述符降低的空描述符支持（`panvk_vX_nir_lower_descriptors.c`） |

- 只列影响编译的特性，其余特性不同的设备仍可命中同一份缓存。编译路径读取新的特性时，必须把它加进上表与 `panvk_compile_feature_at`；否则特性组合不同的设备会命中按另一种 varying 布局或另一组变体编出的二进制，例如顶点着色器命中旧二进制而片元着色器重新编译，两侧的 varying 槽位不一致。
- `nullDescriptor` 也包含在运行时并入键的健壮性状态里。这里仍单独列出，因为驱动直接读设备的特性，不读健壮性状态。

另四项：

- 最大着色核号：预处理把 `load_core_max_id_arm` 内联成 `shader_present` 的最高位号（`panvk_shader_core_max_id`）。核心配置不同、最高位号相同的两块 GPU 编出的二进制相同，键也相同；最高位号不同时键不同。预处理与编译环境调同一个函数取这个值。
- `RK_GS_XFB_TRACE`：打开时带流输出的几何着色器多编写记录（`panvk_nir_lower_gs.c` 的 `panvk_gs_xfb_trace_enabled`，进程内读一次）。
- `PANVK_DEBUG=polygon_mode_positions`：打开时多边形模式几何着色器的光栅化段多编位置记录（`compile_shader_variants` 的几何着色器一支）。其余 `PANVK_DEBUG` 位（例如 `trace`、`nir`）只影响日志与转储，不进键。
- 子组阶段位 `subgroupSupportedStages`：取自 `panvk_vX_physical_device.c` 的 `panvk_per_arch(subgroup_supported_stages)`，随架构与环境变量 `RK_VK_GS` 变化；属性表与 `init_shader_caches` 调同一个函数，因为 `init_shader_caches` 算 UUID 时属性表还没有填。它决定顶点与域着色器是否为结果取决于通道组成的子组运算多编软件变体，绘制时的选路也读同一个值。PanVK 报出的位都不高于 `VK_SHADER_STAGE_MESH_BIT_EXT`（`0x80`），该函数在编译期核对，编译环境用一个字节存它。

编译环境全部进键；其中由物理设备与进程决定的四项（最大着色核号、两个调试开关与子组阶段位）另进 `pipelineCacheUUID` 与 `shaderBinaryUUID`：

- 规范要求同一 `shaderBinaryUUID` 的二进制在其他设备上建出功能等价的着色器："Binary shaders retrieved from a physical device with a certain shaderBinaryUUID are guaranteed to be compatible with all other physical devices reporting the same shaderBinaryUUID and the same or higher shaderBinaryVersion." [参考: ext-src/vulkan-docs/chapters/shaders.adoc:923-926]；兼容的含义是 "…will result in the successful creation of a shader object functionally equivalent to the shader object that the code was originally queried from." [参考: ext-src/vulkan-docs/chapters/shaders.adoc:906-911]。只有 UUID 不同或未知时，实现才可以自行判断并返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT` [参考: ext-src/vulkan-docs/chapters/shaders.adoc:949-959]。
- 最大着色核号、两个调试开关与子组阶段位在上报 UUID 之前就已确定，因此进 UUID：这四项不同的设备或进程报不同的 UUID，运行时按 UUID 拒绝对方的二进制与管线缓存。调试进程与普通进程的管线缓存因此互不通用。
- 已启用特性属于逻辑设备，物理设备上报 UUID 时还不知道，只进键。同一份管线缓存里可以并存不同已启用特性的条目，各自命中。
- 着色器二进制没有键，编译环境由二进制自带，见下一节。

键的内容改变本身不需要递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`：键不进序列化的数据。旧驱动保存的缓存条目的键不含这些输入，新驱动计算的键与之不同，旧条目不会被命中，只会被重新编译取代。

单测 `panvk_shader_cache_key` 经离线设备调用驱动注册的 `hash_state` 核对，见 [testing.md 的单元测试](testing.md#单元测试)。

### 着色器二进制的编译环境

`vkGetShaderBinaryDataEXT` 取出的二进制由运行时按 `shaderBinaryUUID` 与 `shaderBinaryVersion` 判兼容 [参考: src/vulkan/runtime/vk_shader.c 的 vk_shader_deserialize]。UUID 不含已启用特性，同一 UUID 的二进制可能交给已启用特性不同的另一个逻辑设备。

- 编译时：`compile_shader_variants` 把这次编译的编译环境记在 `panvk_shader` 的 `compile_env` 上。
- 序列化：`panvk_shader_serialize` 在阶段号之后写入编译环境的 12 个字节，次序同上节的表。
- 读回：`panvk_deserialize_shader` 读出阶段号与编译环境，与当前逻辑设备的编译环境（已启用特性取 `vk_device` 的 `enabled_features`）逐字节比对。任一字节不同即返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`，不往下读、不建着色器。应用按规范改用 SPIR-V 重新创建着色器。
- 拒绝时写一行原因：`panvk: shader binary rejected with VK_INCOMPATIBLE_SHADER_BINARY_EXT on device <设备>: stage <阶段号>, compile input <名字> is <二进制里的值> in the binary and <设备的值> on this device (the binary was compiled with other enabled features, another shader core configuration, another debug switch or other subgroupSupportedStages)`。`<名字>` 是第一个不同的字节：特性名、`core_max_id`、`RK_GS_XFB_TRACE`、`PANVK_DEBUG=polygon_mode_positions` 或 `subgroupSupportedStages`。每一项只在第一次写全文，之后在第 2、4、8……次各写一行 `panvk: shader binary rejected again for compile input <名字>, <次数> times so far`。
- UUID 相同时，比对只会在已启用特性一项上不同：已启用特性不同的逻辑设备之间，同一 UUID 的二进制被拒绝。这一点与上节所引规范的兼容保证不一致。
- 管线缓存的条目同样经这段读回。键已含编译环境，命中的条目的编译环境与设备相同，比对总是通过。
- 这一段属于序列化的格式：引入这一段时格式版本号随之递增；编译环境的字节数、次序或各字节的含义改变时同样须递增，见上文"三个 UUID 何时改变"。现行版本号见 `panvk_cache_uuid.h` 的 `PANVK_SHADER_BINARY_FORMAT_VERSION`。

单测 `panvk_shader_binary_env` 见 [testing.md 的单元测试](testing.md#单元测试)。

### 系统内存与设备号

- 堆大小按系统物理内存折算，不用 `sysinfo()`，改用 Mesa 的 `os_get_total_physical_memory`（Windows 上取 `GlobalMemoryStatusEx`）。折算规则同上游，见 [显存与地址映射的参考](../memory/reference.md#内存堆与内存类型)。
- 设备接口路径不能 `stat`，也没有 DRM 设备号，`render_rdev` 与 `primary_rdev` 恒 0；`VK_EXT_physical_device_drm` 关闭，其属性不填。

### 能力表：顶点输入的上限

| 属性 | v9 起（本板 v10） | v9 以前 | 取自 |
|---|---|---|---|
| `maxVertexInputAttributes` | 32 | 16 | `panvk_shader.h` 的 `MAX_VS_ATTRIBS` |
| `maxVertexInputBindings` | 32 | 16 | `panvk_cmd_draw.h` 与 `csf/panvk_cmd_buffer.h` 的 `MAX_VBS` |

依据：

- D3D12 要求 32 个输入槽与 32 个输入元素 [SDK: um/d3d12.h:1086、:1090 的 `D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT`、`D3D12_IA_VERTEX_INPUT_STRUCTURE_ELEMENT_COUNT`]。D3D12 前端的顶点输入能力取自同一个物理设备的属性，两边共用一个上限，上限因此保持 32。
- 同一编译器的 gallium panfrost 对 arch >= 9 报 32 个顶点输入 [参考: src/gallium/drivers/panfrost/pan_screen.c:617]。radv 报 32 [参考: src/amd/vulkan/radv_constants.h:20]，anv 报 29 [参考: src/intel/vulkan/anv_private.h:190]。

顶点着色器输入的位置换成属性号：

- `spirv_to_nir` 把 Vulkan 的 `Location n` 记成 `VERT_ATTRIB_GENERIC0 + n`（`VERT_ATTRIB_GENERIC0` 为 15）[参考: src/compiler/spirv/vtn_variables.c:1694]。
- Mesa 的 `gl_vert_attrib` 按 OpenGL 只列 16 个通用属性：`VERT_ATTRIB_GENERIC15`（30）之后只有 `VERT_ATTRIB_EDGEFLAG`（31）与 `VERT_ATTRIB_MAX`（32）[参考: src/compiler/shader_enums.h:218-238]。位置 16～31 换算后是 31～46，落在这两项及其之后，但含义仍是第 16～31 个通用属性。
- 驱动只按差值取属性号：`panvk_shader.h` 的 `panvk_vs_input_attrib` 返回 `location - VERT_ATTRIB_GENERIC0`。编译时 `panvk_vX_shader_variants.c` 的 `compile_shader_variants` 把它写进输入变量的 `driver_location`，并断言 `panvk_vs_input_location_valid`（位置不小于 `VERT_ATTRIB_GENERIC0`，属性号小于 `MAX_VS_ATTRIBS`）。上限由 API 的有效用法保证，越界只出现在驱动自身的错误里，因此用断言，不返回错误。
- 读到的属性掩码由 `panvk_vs_attribs_mask` 取：`inputs_read` 右移 `VERT_ATTRIB_GENERIC0` 后取低 `MAX_VS_ATTRIBS` 位。不用 `VERT_BIT_GENERIC_ALL`，它只含 16 个通用属性。`nir_shader_info` 的 `inputs_read` 是 64 位，位置 31 对应第 46 位，装得下。
- radv 的做法相同：按 `location - VERT_ATTRIB_GENERIC0` 取属性号 [参考: src/amd/vulkan/radv_shader_info.c:49-50、src/amd/vulkan/nir/radv_nir_lower_vs_inputs.c:32]，位置表的长度取 `MAX2(VERT_ATTRIB_MAX, VERT_ATTRIB_GENERIC0 + MAX_VERTEX_ATTRIBS)` [参考: src/amd/vulkan/radv_constants.h:142]。anv 把 64 位的 `inputs_read` 右移 `VERT_ATTRIB_GENERIC0` 得到元素掩码 [参考: src/intel/vulkan/genX_shader.c:231-232]。

属性号到硬件：

- v9 起驱动描述符表的前 `MAX_VS_ATTRIBS` 项是属性描述符，下标就是属性号（`csf/panvk_vX_cmd_draw.c` 的 `prepare_vs_driver_set`）。
- 编译器发 `LD_ATTR_IMM` 时属性号须小于 16；属性号 16～31 改发下标在寄存器里的 `LD_ATTR`（`bifrost_compile.c` 的 `bi_emit_load_attr`）。

`pan_shader_info` 的 `attributes_read` 是 32 位，`pan_compiler.c` 把 64 位的 `inputs_read` 赋给它时丢掉第 32 位以上（位置 17～31），`attributes_read_count` 按截断后的值计数。v9 起 PanVK 不读这两项；v9 以前上限是 16，最高位置 15 对应第 30 位，不受影响。

单测 `panvk_vs_attrib`（`mesa:panfrost` 套件）核对位置 0、15、16、31 换出的属性号与掩码位，并经离线设备把读位置 0～31 的着色器（形状同一致性测试 `vertex_input.max_attributes.32_attributes`）与只读位置 0、15、16、31 的着色器转成 NIR、交给驱动编译。

### 能力表：压缩格式不报存储图像特性

ASTC、BC1～BC7、ETC2 与 EAC 等压缩格式只报采样一类的格式特性（`SAMPLED_IMAGE`、`BLIT_SRC`、`SAMPLED_IMAGE_FILTER_LINEAR`、传输），不报 `VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT`、`STORAGE_READ_WITHOUT_FORMAT_BIT` 与 `STORAGE_WRITE_WITHOUT_FORMAT_BIT`。

取法：

- `panvk_physical_device.c` 的 `get_image_plane_format_features` 只在格式表项带 `PAN_BIND_STORAGE_IMAGE` 时报存储图像特性。格式表是 `pan_format.c` 的 `pan_pipe_format_v*`，压缩格式由 `FMTC` 宏生成，绑定位只有 `PAN_BIND_SAMPLER_VIEW`。
- 压缩格式是否受支持另看 GPU 的纹理特性寄存器（`pan_query_compressed_formats`）。本板读数 `0xc1ffff9e`（开发板实测），ETC2、BC1～BC7、ASTC 2D 与 3D 的 LDR、HDR 各位都为 1，这些格式都报采样特性。
- 同一张格式表也供 gallium panfrost（OpenCL）与 D3D11 前端的可读写资源判定使用，D3D11 一侧的规则见[格式能力位](../../../d3d11/uav/format-caps/README.md)的"Mali 的图像格式规则"。三处对压缩格式的结论一致。

依据：

- 上游 Mesa 26.1.0 的修复 `pan/format: Disable storage image support for compressed formats` 去掉了 `FMTC` 的 `PAN_BIND_STORAGE_IMAGE` [参考: mesa 26.2.5/docs/relnotes/26.1.0.rst:658]；26.2.5 的两处 `FMTC` 只有 `PAN_BIND_SAMPLER_VIEW` [参考: mesa 26.2.5/src/panfrost/lib/pan_format.c:165、:175]。本项目的格式表与之相同，回移记录见 [rusticl 的上游修复回移](../../../compute/rusticl-win/backports/design.md)。上游提交的说明正文本机查不到，只有发布说明里的标题。
- 规范的必备格式表对 BC、ETC2 与 EAC、ASTC 三组只要求 `SAMPLED_IMAGE`、`BLIT_SRC`、`SAMPLED_IMAGE_FILTER_LINEAR`，存储图像一列为空 [参考: ext-src/vulkan-docs/chapters/formats.adoc:3798、:3843、:3882]。不报存储图像特性符合规范。
- 存储图像特性表示可以用该格式本身建存储视图、在着色器里按该格式读写。存储写入不会把数据编码成压缩块，压缩格式本身的存储视图在 Mali 上不可用 [推断]。
- radv 只对列出的非压缩数据格式报存储图像特性，压缩数据格式不在其中 [参考: mesa 26.2.5/src/amd/vulkan/radv_formats.c:139-163、:374-379]。

经非压缩视图写压缩图像：

- 规范允许带 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT` 的图像使用其格式不支持、但某个可建视图的格式支持的用途 [参考: ext-src/vulkan-docs/chapters/resources.adoc:4910-4913]。带 `VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT` 的压缩图像可以建大小相同的非压缩视图（例如 128 位块对 `R32G32B32A32_UINT`）。
- `get_image_format_properties` 在带 `EXTENDED_USAGE` 时不按格式特性过滤用途，与上游相同 [参考: mesa 26.2.5/src/panfrost/vulkan/panvk_physical_device.c:1277]。压缩图像因此仍能带 `VK_IMAGE_USAGE_STORAGE_BIT` 建立，经非压缩视图写入。不带 `EXTENDED_USAGE` 时，存储用途按格式特性判为不支持，返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`。

对一致性测试的影响：

- `dEQP-VK.image.texel_view_compatible.graphic.basic.*.texture_write.*` 建压缩目标图像时，用途含 `STORAGE`，标志含 `BLOCK_TEXEL_VIEW_COMPATIBLE` 与 `EXTENDED_USAGE` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/image/vktImageCompressionTranscodingSupport.cpp:3701-3702、:2386-2392]。用例的支持检查经图像格式查询通过 [参考: 同文件:3532-3538]；随后建图像前另查格式特性，`optimalTilingFeatures` 没有 `STORAGE_IMAGE_BIT` 就按不支持结束 [参考: 同文件:2394-2399]。
- 这一检查是用例自己加的，规范不要求。这组用例在本驱动上的结果因此是 `NotSupported`，原因行为 `Format storage feature not supported`（开发板实测）。

单测 `panvk_format_storage`（`mesa:panfrost` 套件）经离线设备（开发板的 GPU 参数，纹理特性寄存器取开发板实测的 `0xc1ffff9e`）核对 `ASTC_10x10_SRGB`、`BC1_RGB_UNORM`、`ETC2_R8G8B8_UNORM` 三个格式：

1. 格式表项只有 `PAN_BIND_SAMPLER_VIEW`。
2. `vkGetPhysicalDeviceFormatProperties2` 报 `SAMPLED_IMAGE_BIT`、不报三个存储位；非压缩视图格式 `R32G32B32A32_UINT` 与 `R32G32_UINT` 报 `STORAGE_IMAGE_BIT`。
3. 按 `texture_write` 的参数查图像格式：一维与二维都返回 `VK_SUCCESS`；去掉 `EXTENDED_USAGE` 后返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`。

### 能力表：纹素偏移的范围

| 属性 | 报告值 | 规范要求 |
|---|---|---|
| `minTexelOffset` | -8 | 不大于 -8 |
| `maxTexelOffset` | 7 | 不小于 7 |
| `minTexelGatherOffset` | -8 | 报 `shaderImageGatherExtended` 时不大于 -8；本驱动报该特性 |
| `maxTexelGatherOffset` | 7 | 报 `shaderImageGatherExtended` 时不小于 7 |

- 四个值写在 `panvk_vX_physical_device.c` 的 `get_physical_device_properties`，与上游相同 [参考: mesa 26.2.5/src/panfrost/vulkan/panvk_vX_physical_device.c:963]。
- 四个值恰好是规范要求的最小范围 [参考: ext-src/vulkan-docs/chapters/limits.adoc:7025-7028]，不能再缩小。

偏移从着色器到硬件原样传递：

- 规范把偏移加在未归一化的纹素坐标上，然后才按环绕模式换算 [参考: ext-src/vulkan-docs/chapters/textures.adoc:1848、:2121-2130]。
- 编译器把偏移的每个分量取低 8 位，作为有符号字节放进纹理指令的暂存寄存器（`bifrost_compile.c` 的 `bi_emit_valhall_offsets`）。-8～7 都放得下，不截断。
- 环绕模式写在采样器描述符里，不进着色器（`panvk_vX_sampler.c` 的 `panvk_translate_sampler_address_mode`：`VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT` 对应 `MALI_WRAP_MODE_MIRRORED_REPEAT`）。同一个着色器配不同环绕模式的采样器，编出的指令相同。

#### 镜像重复与大偏移的硬件限制

采样器的环绕模式是 `VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT`、偏移的绝对值不小于所取图像层级在该维的尺寸时，Mali-G610 的采样结果与规范公式不同。

- 规范的说明原文："Some implementations will return undefined values in the case where a sampler uses a VkSamplerAddressMode of VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, the sampler is used with operands Offset, ConstOffset, or ConstOffsets, and the value of the offset is greater than or equal to the corresponding width, height, or depth of any accessed image level." 同一段说受影响的实现有一致性测试的豁免（waiver）[参考: ext-src/vulkan-docs/chapters/textures.adoc:525-537]。
- Arm 的豁免编号是 4936，说明原文："The affected devices don't properly perform the texture lookup when the magnitude of the offset is greater than or equal to the extent of the image and the sampler address mode is VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT." 列出 504 条用例，都在 `dEQP-VK.glsl.texture_functions` 的六组带偏移的采样函数及其 `_pcoffset` 组的 `mirrored_repeat` 子组里 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/mustpass/main/waivers.xml:443-469]。
- 上游 Mesa 把这 504 条原样写进 `panvk-skips.txt`，首行注明 `# Arm waiver 4936 (see waivers.xml)`，PanVK 的所有 CI 作业都跳过这些用例 [参考: mesa/src/mesa-26.0.8/src/panfrost/ci/panvk-skips.txt:1]、[参考: mesa/src/mesa-26.0.8/.gitlab-ci/deqp-runner.sh:75-80]。较新的 26.2.5 仍是同样的 504 条，没有绕过的做法 [参考: mesa 26.2.5/src/panfrost/ci/panvk-skips.txt:1]。

本驱动不绕过这一限制，原因：

- 环绕模式在采样器描述符里，编译着色器时不知道。在着色器里改写偏移，要对所有带偏移的采样都改，其余四种环绕模式本来正确，也一起承担代价。
- 把偏移折进归一化坐标（坐标加上偏移除以尺寸）只在层级已知时成立。隐式层级与线性 mip 混合时，两个层级的偏移折算不同，单个坐标表示不了。
- 缩小 `minTexelOffset` 与 `maxTexelOffset` 不合规范，见上表。

对一致性测试的影响：

- 这些用例的图像在偏移所在的维上是 4 个纹素，偏移取 -8、7 或 3 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/shaderrender/vktShaderRenderTextureFunctionTests.cpp:4689、:4750、:4764]。同一张用例表按五种环绕模式各生成一组，着色器相同，只换采样器的环绕模式 [参考: 同文件:4517-4523、:5385-5396]。
- 按用例表推算：用到采样器的函数里，有一维的偏移绝对值不小于尺寸、且偏移不是镜像周期（2 倍尺寸，即 8）的整数倍的用例，正好是豁免表里在 `vk-default` 清单中的 500 条。偏移为 -8 的一维用例按规范公式与不偏移的结果相同，豁免表不列，开发板上通过。`texelFetchOffset` 不经过采样器的环绕模式，不受影响。
- 开发板实测：`vk-default` 三分之一抽样的第 2、3 份里，推算受影响的 329 条全部 `Fail`，同一子组里其余 147 条全部 `Pass`；另外四种环绕模式的各组里，除稀疏纹理与 `*offsetclamp` 两组报 `NotSupported` 外，1904 条全部 `Pass`。
- [API 一致性测试](../../../testing/conformance/cts/README.md) 的比对脚本读 `panvk-skips.txt`，这些失败记为 `skipped_by_mesa`，不计入本项目独有的失败。
- `deqp-vk` 给出 `--deqp-waiver-file` 时才读豁免表，按 `vendorID` 与 `deviceID` 精确相等匹配 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuWaiverUtil.cpp:460-467]。本驱动报的 `deviceID` 是内核报的 GPU ID 原值 `0xa8670005`（开发板实测）。豁免表的设备号列表里没有这个值，只有高 16 位相同的 `0xa8670000`，因此给出该文件，这些用例仍记 `Fail`。

## 多设备

- 每个识别出的适配器建一个 `VkPhysicalDevice`，各自记下 LUID。
- `vkCreateDevice` 用物理设备记下的 LUID 在同一适配器上另开一个 D3DKMT 设备，一个 `pan_kmod_dev` 对应一个 D3DKMT 设备。这里不经过 fd：WDDM 后端没有 fd 的对应物，`pan_kmod_dev` 的 `base.fd` 恒 -1。
- 内置虚拟显示器设备启用时，系统多一个间接显示适配器。它必须按适配器类型排除，判定见上文"适配器识别"。

## 失败时的返回值

本节写 `vkEnumeratePhysicalDevices` 与 `vkCreateDevice` 各步失败时返回给应用的 `VkResult`，以及这些值怎样得出。

### 主机分配失败

主机分配指经应用的 `VkAllocationCallbacks`（没有给时是缺省分配器）的分配。任何一次这样的分配失败，对应的入口都返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，并释放这一次调用里已经分配的对象。

kmod 层的对象（kmod 设备、VM、BO）由 kmod 自己分配，建对象的函数只返回空指针，不带原因。原因经 `errno` 传回：

1. PanVK 给 kmod 的分配器 `panvk_kmod_zalloc` 在分配失败时把 `errno` 置成 `-ENOMEM`。
2. 建对象的调用方用 `panvk_error`、`panvk_errorf`、`panvk_kmod_error`、`panvk_kmod_errorf` 取错误码。这四个宏先看 `errno`：是 `-ENOMEM` 就返回 `VK_ERROR_OUT_OF_HOST_MEMORY` 并把 `errno` 清零，否则返回调用方给的错误码。见 `panvk_macros.h` 的 `panvk_catch_indirect_alloc_failure`。
3. 失败点与取错误码之间的日志不得改 `errno`。写日志要调 C 运行库的输出函数，标准错误不可写时它们会改 `errno`。因此 kmod 的三处分配失败日志（`pan_wddm_kmod_util.c` 的 `pan_wddm_log_host_alloc_failure`）与显存分配失败的诊断行（`panvk_priv_bo.c` 的 `panvk_report_alloc_failure`）在写完后恢复 `errno`；`panvk_physical_device.c` 的 `create_kmod_dev` 先取错误码再写日志，并在建 kmod 设备之前把 `errno` 清零。

### 内核驱动返回失败

建组、建 tiler 堆、提交初始化命令流经 kmod 提交层进内核驱动。提交层把 `NTSTATUS` 折算成约定返回值，表见 [任务提交的设计](../../../umd-common/kmod-win/submission/design.md)。PanVK 再按 `panvk_device_init.h` 的 `panvk_kmod_ret_to_result` 换成 `VkResult`：

| kmod 返回值 | 含义 | `VkResult` |
|---|---|---|
| `-ENODEV` | 内核设备已移除 | `VK_ERROR_DEVICE_LOST` |
| `-ENOMEM` | 内核驱动分不出内存或内核对象的地址预留区 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 其余非 0 | 其它失败 | `VK_ERROR_INITIALIZATION_FAILED` |

发信号与等待初始化命令流这两步返回的是 `VkResult`，按 `panvk_create_step_result` 处理：`VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_DEVICE_LOST` 原样返回，其余换成 `VK_ERROR_INITIALIZATION_FAILED`。

建队列的各步都用这两张表，不各自改写错误码，见 `csf/panvk_vX_gpu_queue.c` 的 `init_tiler`、`init_subqueue` 与 `csf/panvk_vX_gpu_queue_wddm.c` 的 `create_group`（含 WDDM 钩子）。

### 各步的返回值

| 入口 | 步骤 | 失败原因 | 返回值 |
|---|---|---|---|
| `vkEnumeratePhysicalDevices` | 分配物理设备、物理设备初始化里的任一次主机分配 | 主机分配失败 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vkEnumeratePhysicalDevices` | 建 kmod 设备、DEV_QUERY、型号判定 | 适配器用不了 | 跳过该适配器，`VK_SUCCESS` |
| `vkEnumeratePhysicalDevices` | 取适配器列表 | 系统调用失败 | `VK_ERROR_INITIALIZATION_FAILED` |
| `vkCreateDevice` | 逻辑设备、队列、kmod 设备、VM、驱动内部 BO 的记录等任一次主机分配 | 主机分配失败 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| `vkCreateDevice` | 驱动内部 BO 的建分配或 GPU 映射 | 内核驱动拒绝 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| `vkCreateDevice` | 建 tiler 堆、建组 | 内核驱动内存不足或内核对象的地址预留区用尽 | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| `vkCreateDevice` | 建 tiler 堆、建组、提交初始化命令流 | 其它失败 | `VK_ERROR_INITIALIZATION_FAILED` |
| `vkCreateDevice` | 以上任一步 | 内核设备已移除 | `VK_ERROR_DEVICE_LOST` |

## tiler 堆的初始块数

CSF 上每个 GPU 队列建一个 tiler 堆。块大小、初始块数与块数上限在物理设备初始化时定，取 `panvk_device_init.h` 的三个常量：块 2 MiB，初始 2 块，上限 64 块。

- 初始块在建堆时由内核驱动分好并常驻。几何数据超出时，内核驱动在固件报告内存不足时逐块增长到上限，用过的块留在堆里复用。初始块数因此只决定第一批块在建堆时分还是在第一次渲染时分，不限制场景的几何量。增长的流程见 [内核缓冲的设计](../../../kmd/memory/kernel-buffers/design.md)。
- Windows 上这些块的 GPU 地址取自内核驱动给每个进程的内核对象地址预留区。预留区 256 MiB，同一进程的所有逻辑设备共用；大于等于 2 MiB 的对象按 2 MiB 对齐。
- 一台逻辑设备在预留区里还有组的同步对象一页与三条命令环各 64 KiB，合计 196 KiB。
- 初始 5 块（上游的取值，每台 10 MiB）时，一个进程保有 25 台逻辑设备之后预留区用尽，第 26 台建堆时内核驱动返回 `STATUS_INSUFFICIENT_RESOURCES`（0xC000009A）（开发板实测）。初始 2 块（每台 4 MiB）时，按同一分配规则计算可以保有 61 台。
- 不渲染的设备（只做计算、只查询能力）不再各占 10 MiB 常驻内存。

预留区用尽时 `vkCreateDevice` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，日志写出建堆参数与 kmod 返回值，原文见 [reference.md](reference.md#日志行)。

## 并发与加锁

枚举在 `vkEnumeratePhysicalDevices` 内进行，由调用方串行。适配器的日志限频计数是两个静态计数器，只在枚举路径上写。枚举因主机内存不足而停止的次数是一个原子计数器。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用 `physical_devices.enumerate` 钩子代替 DRM 设备枚举 | Windows 没有 DRM 设备节点，`try_create_for_drm` 靠 `drmGetDevices2`，在那里取不到任何设备 | 保留上游的 DRM 枚举钩子 | `panvk_instance.c` 的 `panvk_enumerate_physical_devices_win` |
| 识别时先按适配器类型排除间接显示适配器 | 虚拟显示器设备的宿主适配器也返回本驱动的应答头，只按应答头识别会多出一个 Mali 物理设备 | 只按 `QKGR` 应答头识别 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_adapter_verdict` |
| 类型查询失败时退回只按应答头判定 | 类型查询失败时类型位域不可读，按它排除会误排除真正的 GPU；退回后仍能识别本驱动的适配器，并写一行原因供排查 | 类型查询失败即不采用该适配器 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_adapter_verdict` |
| 一个适配器都没识别出也返回 `VK_SUCCESS` | 加载器会把任一 ICD 的失败当成整次枚举失败，同机其它 ICD 的物理设备也随之不可见 | 返回 `VK_ERROR_INCOMPATIBLE_DRIVER` | `panvk_instance.c` 的 `panvk_enumerate_physical_devices_win` |
| 物理设备初始化遇到主机内存不足时枚举整次失败 | 跳过适配器时应用从加载器收到 `VK_ERROR_INITIALIZATION_FAILED`，得不到内存不足的结论；一致性测试让分配回调逐次失败时只接受 `VK_ERROR_OUT_OF_HOST_MEMORY` | 物理设备初始化的任何失败都按适配器用不了跳过 | `panvk_device_init.h` 的 `panvk_enum_adapter_action` |
| kmod 返回值到 `VkResult` 用一张表，内核驱动内存不足返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` | 建组、建堆、提交初始化命令流各写各的改写时，内存不足被报成初始化失败，应用无法据此减少用量或重试 | 每个调用点各自把非设备移除的失败改写成 `VK_ERROR_INITIALIZATION_FAILED` | `panvk_device_init.h` 的 `panvk_kmod_ret_to_result` |
| tiler 堆初始 2 块 | 初始块占每进程 256 MiB 的内核对象地址预留区，5 块时一个进程最多 25 台逻辑设备；块可以按需增长，初始块数不限制几何量 | 沿用上游的 5 块；扩大内核驱动的预留区 | `panvk_device_init.h` 的 `PANVK_CSF_TILER_INITIAL_CHUNKS` |
| Windows 上的驱动版本标识由 Mesa 版本号、格式版本号与序列化布局快照派生；快照逐成员覆盖所有按原始字节序列化的结构 | Windows 的 PE 文件没有 ELF build-id；种子不含编译时刻与提交号，同一版本重新编译后 `driverUUID` 不变；成员的偏移、尺寸或数组个数改变时快照查出；序列化格式或成员含义改变而布局不变时须手工递增格式版本号。`pipelineCacheUUID` 与 `shaderBinaryUUID` 另计入模块标识，换驱动包后应用保存的管线缓存与着色器二进制失效一次 | 把编译日期与编译时刻计入 `driver_build_sha`：`driverUUID` 随每次重新编译改变，跨 API、跨进程的设备对应关系随之断开；源码提交号：随每次提交改变，并使增量构建失效；仅记录结构尺寸与顶层成员偏移的快照：在填充字节里新增成员或交换两个同类型成员时快照不变；留空 `driverUUID` | `panvk_instance.c` 的 `panvk_CreateInstance`；`panvk_cache_uuid.h`；`panvk_vX_cache_uuid.c` |
| 编译环境（已启用特性、最大着色核号、两个调试开关）进缓存键，并写进着色器二进制、读回时比对；最大着色核号与两个调试开关另进 `pipelineCacheUUID` 与 `shaderBinaryUUID` | 规范保证同一 `shaderBinaryUUID` 的二进制能建出着色器，物理设备与进程决定的输入因此进 UUID；已启用特性在上报 UUID 时未知，只进键，放进键后不同特性的条目可以在同一份缓存里并存；着色器二进制没有键，由二进制自带编译环境，已启用特性不同时返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`，与规范的兼容保证不一致 | 编译环境全部只进键、不进 UUID：同一 UUID 下按核号或调试开关拒绝二进制，落在规范保证的范围内；只靠 UUID 判二进制兼容：已启用特性不同的设备接受按另一种 varying 布局编出的二进制 | `panvk_shader_compile_env.h`；`panvk_vX_shader.c` 的 `panvk_hash_state`、`panvk_shader_serialize`、`panvk_deserialize_shader` |
| `deviceLUID` 按内存序原样拷贝适配器 LUID | 加载器在接口 v7 起按适配器枚举物理设备，用 `deviceLUID` 匹配；dzn 用同一种拷法 | 不上报 `deviceLUID` | `panvk_physical_device.c` 的属性填充 |
