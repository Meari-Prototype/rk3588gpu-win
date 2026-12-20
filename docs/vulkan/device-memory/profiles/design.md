# 版本与档案核对的设计

本文件写档案核对为什么用 Khronos 的库、三份档案的来源与版本、头文件的版本差，以及探针的判定与输出格式。

术语见 [版本与档案核对](README.md)（`VK-DEV-PROF`）的术语表。

## 为什么用 Khronos 的库

档案的定义与判定规则都在 Khronos 的 Vulkan Profiles 库里，库头由档案的 JSON 生成，逐条条件直接写成 C++ 判断。探针只调用它，不自写检查表：

- 判定口径与 Khronos 一致。自写生成器要从 `VP_KHR_roadmap.json` 生成检查表，约多 400 行代码，且可能与官方判定在候选块、限值比较、扩展依赖上出现分歧。
- 档案更新时换 SDK 即可，探针不用改。

库的接口在使用时的三条要求：

| 要求 | 做法 |
|---|---|
| 不链 `vulkan-1.lib` | 包含库头之前定义 `VK_NO_PROTOTYPES` 与 `VP_USE_OBJECT`，用 `vpCreateFunctions`、`vpInitializeGlobalFunctions`、`vpInitializeInstanceFunctions` 传入运行时取得的入口，程序自己用 `LoadLibraryW` 加载 `vulkan-1.dll` |
| 逐条取不满足的条件 | 包含库头之前把 `VP_DEBUG_MESSAGE_CALLBACK` 定义成本程序的函数。库对每个不满足的条件调用一次，前一条不满足不影响后面的条件逐条报出 |
| 取结论与块 | `vpGetPhysicalDeviceProfileVariantsSupport` 一次判定一份档案，交回结论与块表；`vpGetPhysicalDeviceProfileSupport` 是同一判定的简化入口，只交回结论、不交回块表 |

## 三份档案的来源与版本

| 档案 | 库里的名字 | 档案版本 | 要求的 API 版本 |
|---|---|---|---|
| Vulkan Roadmap 2022 | `VP_KHR_roadmap_2022` | 2 | 1.3.204 |
| Vulkan Roadmap 2024 | `VP_KHR_roadmap_2024` | 2 | 1.3.276 |
| Vulkan Roadmap 2026 | `VP_KHR_roadmap_2026` | 2 | 1.4.328 |

来源是 Vulkan SDK 1.4.363.0 的 `Include\vulkan\vulkan_profiles.hpp`。档案名、档案版本与最低 API 版本是该文件里的 `VP_KHR_roadmap_2022`、`VP_KHR_roadmap_2024`、`VP_KHR_roadmap_2026` 三组常量 [SDK: vulkan_profiles.hpp]。

同一 SDK 的 `Config\VK_LAYER_KHRONOS_profiles\VP_KHR_roadmap.json` 是这些常量的原始数据；探针不读它。

## 头文件的版本差

源码树内的 Vulkan 头与 SDK 的版本不同：源码树是 335，SDK 是 363。库头与同一 SDK 的 `vulkan.h` 同版本生成，两者混用时结构体与枚举可能对不上，因此 `build-tests.ps1` 只对 `vkprofile` 把 SDK 的 `Include` 放在源码树的 `include` 之前。

库头以 C++ 聚合初始化只写前几个成员，`/W4` 的 `-Wmissing-field-initializers` 会把每一处都报成警告。探针只在这一个包含处按文件关闭该警告，不改 `build-tests.ps1` 的全局编译参数。

代价：编译 `vkprofile` 要装 Vulkan SDK。SDK 目录不存在时 `build-tests.ps1` 只跳过这一个程序并打印一行原因，其它程序仍然编译；驱动包里的探针 exe 静态依赖只有系统 DLL，`vulkan-1.dll` 在运行时加载，开发板上不需要 SDK。

## 判定与输出格式

每份档案一组行：

| 行 | 内容 |
|---|---|
| `PROFILE <档案名> api=<档案要求的版本> device_api=<设备版本> supported=<0\|1> missing=<条数>` | 一份档案的结论 |
| `MISSING <档案名> <库交出的原文>` | 每一条不满足的条件一行 |
| `BLOCK <块所属档案名> <块名> supported=<0\|1>` | 库交回的块，每块一行 |
| `RESULT profiles=3 supported=<支持的档案数> exit=<0\|1>` | 末行 |

- `missing` 是库报出的条件条数，不表示档案不受支持。一个能力组可以有多个候选块（Roadmap 2024 的 `line0`～`line5` 是六个候选），库先试的候选不满足时仍然报出条件，后试的候选满足即算这个能力组满足。结论看 `supported`。
- `BLOCK` 行写块所属的档案名，而不只是本次判定的档案：判定 2024 时，档案引用的 2022 块也会列出，因此 2024 段内会出现 `VP_KHR_roadmap_2022` 的行。
- 库只在一次调用里交回一类块：档案受支持时交回受支持的块，不受支持时交回不通过的块。因此每个 `BLOCK` 行的 `supported` 与本档案的结论一致。探针查两遍：第一遍只取块数，第二遍取块的内容；第二遍产生的消息丢弃，避免重复。

设备选择：`-d <序号>` 指定 `vkEnumeratePhysicalDevices` 的序号；不指定时取第一个名字含 `Mali` 的设备，没有则取第 0 个。

退出码：`0` 表示三份档案都判定完（档案不受支持也是 0，结论见 `supported` 与 `MISSING` 行）；`1` 表示 Vulkan 调用失败、没有可用的设备，或库初始化失败，失败处打印步骤名与 `VkResult`。

实例按设备支持的 API 版本建（不超过 1.4）。先按 loader 支持的版本建实例枚举设备、读设备版本，设备版本更低时按它重建实例并重新选同一个设备：设备版本决定链式特性结构（Vulkan 1.1～1.4）是否合法。

探针只读设备能力，不改驱动状态，也不作为功能判据。它交出的是现状清单：哪些档案达标、每份档案缺哪些条件。已达标与缺项都要如实报出，不为了凑结论修改探针。

开发板上的结果见 [testing.md](testing.md) 的验证记录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 档案核对用 Khronos 的 Vulkan Profiles 库 | 判定口径与 Khronos 一致；档案更新时换 SDK 即可 | 自写生成器从 `VP_KHR_roadmap.json` 生成检查表：约多 400 行，且可能在候选块、限值比较、扩展依赖上出现分歧 | `vulkan_profiles.hpp` |
| 探针不链 `vulkan-1.lib`，运行时取入口 | 驱动包里的探针只依赖系统 DLL，开发板上不需要 SDK 或导入库 | 链 `vulkan-1.lib`：探针要与 SDK 的库版本绑定 | `vkprofile` 的 `vpCreateFunctions` 与 `LoadLibraryW` |
| `vkprofile` 把 SDK 的 `Include` 放在源码树的 `include` 之前 | 库头与同一 SDK 的 `vulkan.h` 同版本生成，混用时结构体与枚举可能对不上 | 用源码树的 Vulkan 头：版本差 335 与 363 | `build-tests.ps1` |
| 每个 `BLOCK` 行写块所属的档案名，探针分两遍取块 | 库只在一次调用里交回一类块，判定 2024 时会列出 2022 的块，只写本次档案名会漏掉来源 | 只写本次判定的档案名；一遍同时取块数与内容 | `vkprofile` |
| Roadmap 2026 的 `fragmentShadingRate` 不报 | v10 指令表没有可变速率着色寄存器；粗粒度着色要改导数、辅助调用与样本掩码，没有参考实现与性能收益 | 按全速率着色冒充 | `src/panfrost/genxml/v10.xml`；上游 PanVK 注释 |

## Roadmap 2026

Roadmap 2026 要求七个特性位：`pipelineFragmentShadingRate`、`workgroupMemoryExplicitLayout`、`indirectMemoryCopy`、`shaderUntypedPointers`、`presentModeFifoLatestReady`、`swapchainMaintenance1`、`cooperativeMatrix`。扩展清单另列实例扩展 `VK_KHR_surface_maintenance1`；探针用的库不核实例扩展。七项里六项由本驱动的下列模块实现：

| 扩展 | 实现的模块 | 做法 |
|---|---|---|
| `VK_KHR_workgroup_memory_explicit_layout` | [SPIR-V 能力](../../commands/spirv/README.md)（`VK-CMD-SPV`） | SPIR-V 前端与 NIR 已有显式布局的降低；驱动报四个特性位，并保证共享变量只排一次位置（光线查询共享栈之后不重排） |
| `VK_KHR_shader_untyped_pointers` | [SPIR-V 能力](../../commands/spirv/README.md)（`VK-CMD-SPV`） | 前端实现 `SPV_KHR_untyped_pointers`；v9 起报，Bifrost 的 8 位向量经无类型指针读取有问题 |
| `VK_KHR_copy_memory_indirect` | [计算](../../commands/compute/README.md)（`VK-CMD-COMP`） | libpan 的间接拷贝内核读命令；命令流按 64 位大小算组数，逐条派发。只报内存到内存，到图像不报 |
| `VK_KHR_cooperative_matrix` | [协作矩阵](../../commands/cooperative-matrix/README.md)（`VK-CMD-CMAT`） | 移植上游 PanVK 的 4×4 块降低；v10 没有 MMUL，用子组洗牌加乘加模拟，比应用自己的内核慢，缺省不报（`RK_VK_CMAT=1` 才报）；v11 及以后用 MMUL，缺省报出 |
| `VK_KHR_swapchain_maintenance1` | [窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`） | 公共 WSI 实现释放图像、呈现栅栏与逐帧换模式；Win32 后端补兼容组与 `set_present_mode`。`VK_EXT_swapchain_maintenance1` 同时报 |
| `VK_KHR_present_mode_fifo_latest_ready` | [窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`） | 只在 Win32 报。硬件路线映射成 DXGI 间隔 0、不撕裂，交帧前等本帧的拷贝完成 |

`VK_KHR_fragment_shading_rate` 不实施，记录在[片元着色速率](../../raster/fragment-shading-rate/README.md)（`VK-RAST-FSR`）：

- 硬件原因：本驱动的 v10 指令表（`src/panfrost/genxml/v10.xml`）没有可变速率着色的寄存器；v11 起的指令表有 `VRS Draw Rate`、`VRS Combiner` 与 `VRS Image Rate`。型号表里 v10 是 G610、G710、G310，v11 是 G715、G615。
- 规范要求实现至少支持 {2,2}、{2,1} 与 {1,1} 三档（`ext-src/vulkan-docs/chapters/primsrast.adoc` 第 1064～1072 行）。粗粒度着色让一次调用覆盖 2×2 或 2×1 像素，导数、辅助调用、样本掩码、有副作用的写与绘制时选变体都要随之改变，没有参考实现，也没有性能收益。
- 上游 PanVK 同样不实现（`src/panfrost/vulkan/panvk_vX_physical_device.c` 的注释"We don't implement VK_KHR_fragment_shading_rate"）。按全速率着色冒充不符合规范，因此扩展与 `pipelineFragmentShadingRate` 都不报。
- 探针照实报出这一项缺项，不为凑结论修改探针。
