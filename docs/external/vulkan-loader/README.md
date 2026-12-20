# Vulkan 加载器与 ICD

本文件记录 Vulkan 加载器（`vulkan-1.dll`）如何查找 ICD、按适配器枚举物理设备的规则，以及 zink 对加载器的用法。本项目的 Vulkan ICD 与 OpenGL 库（zink）都依赖这些规则。加载器行为来自 ICD 接口头文件、Mesa 运行时源码与板上实测。

- 文档号：`EXT-VKL`。

## 加载器如何查找 ICD

| 规则 | 条件 | 加载器的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 主路 | 任何进程 | `D3DKMTEnumAdapters2` 枚举适配器，对每个适配器用 `D3DKMTQueryAdapterInfo` 的注册表查询读 `VulkanDriverName` | 值是 JSON 清单的绝对路径，REG_SZ 或 REG_MULTI_SZ | Vulkan-Loader 1.3.301 的 `loader_windows.c`（`windows_read_manifest_from_d3d_adapters`） |
| 只计算适配器 | 适配器只报告计算 | 缺省枚举不含它（规则见 [dxgkrnl 的适配器枚举](../dxgkrnl/other.md#适配器枚举与适配器私有信息)），INF 里的值不生效 | 只对 Display 类适配器生效 | `[SDK: shared/d3dkmthk.h:2547-2550]` |
| 去重 | 两处注册指向同一 JSON 路径 | 只加载一次 | 路径不同时会各加载一次 | Vulkan-Loader 1.3.301 的 `loader_windows.c`（`windows_add_json_entry`） |
| 开发板的加载器 | — | 64 位进程（ARM64 与 x64）用 `C:\Windows\System32\vulkan-1.dll` 1.4.363.0，3,187,128 字节，ARM64X；32 位 x86 进程用 `C:\Windows\SysWOW64\vulkan-1.dll` 1.3.300.0。System32 一份由 LunarG 的 `VulkanRT-ARM64-1.4.363.0-Installer.exe`（22,596,024 字节，签名有效）静默安装；该安装程序不带 x86 一份，SysWOW64 保留原版本。此前 System32 一份是 1.3.300.0，2,499,544 字节 | — | 开发板实测：安装程序退出码 0，装后两份的 `FileVersion` 分别为 1.4.363.0 与 1.3.300.0；ARM64X 按组件包 `VulkanRT-ARM64-1.4.363.0-Components.zip` 里同一文件的 PE 头核对 |
| 系统自带的映射层驱动 | 装有 `Microsoft.D3DMappingLayers`（开发板 1.2608.3.0）的系统 | 加载器在本项目 ICD 之外还枚举映射层里的 Dozen（Vulkan 映射到 D3D12）；Dozen 枚举物理设备时在本项目的适配器上建 D3D12 设备 | 本项目的 D3D12 用户态驱动不能把建设备的开销放大到每个 Vulkan 进程：开发板实测每个 Vulkan 进程打印 16 行 `panvk_d3d12: internal logical device ready`，`vkEnumeratePhysicalDevices` 多花 6～8 s。排查时可设 `VK_LOADER_DRIVERS_DISABLE=*dzn*` 让加载器跳过 Dozen | 开发板实测 |

- 注册值也分进程架构（`VulkanDriverName` 与 `VulkanDriverNameWow`），见[程序与 dwm 的"不同架构的进程读哪套注册值"](../apps-dwm/README.md#不同架构的进程读哪套注册值)。

## 接口 v7 与按适配器枚举

| 规则 | 条件 | 加载器的行为 | 对 ICD 的要求 | 依据 |
|---|---|---|---|---|
| 接口 v7 按适配器枚举 | ICD 与加载器协商到接口 v7 | 逐适配器调 `vk_icdEnumerateAdapterPhysicalDevices(instance, LUID, …)`，要该适配器的物理设备；v7 起该入口不再要求直接导出，经 `vk_icdGetInstanceProcAddr` 可取即可 | 实现这个入口 | `[SDK: include/vulkan/vk_icd.h:28-37、:55-58]` |
| 物理设备要报告 LUID | ICD 返回的物理设备 | Mesa 运行时的 `vk_icdEnumerateAdapterPhysicalDevices`（`src/vulkan/runtime/vk_instance.c`）按 `deviceLUIDValid` 且 LUID 相等匹配；不报告 `deviceLUID` 的设备枚举不到 | 属性要填 `deviceLUID`、`deviceNodeMask`、`deviceLUIDValid` | `[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_instance.c:519-542]` |
| 枚举所有 ICD | 加载器枚举物理设备 | 调所有已装 ICD 的 `vkEnumeratePhysicalDevices`，任一失败就把整次枚举判失败；没有兼容设备的 ICD 必须返回 `VK_SUCCESS` 加 0 个设备 | 无兼容设备时返回成功加 0 个 | `[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_instance.h:144-147]` |

## 列给应用的实例扩展

| 规则 | 条件 | 加载器的行为 | 对驱动与应用的要求 | 依据 |
|---|---|---|---|---|
| 新于加载器的实例扩展不列出 | ICD 报了加载器版本之后才加入的实例扩展 | `vkEnumerateInstanceExtensionProperties` 不把它列给应用；另加加载器自己实现的 `VK_KHR_portability_enumeration` 与 `VK_LUNARG_direct_driver_loading` | 驱动照常报；有旧名字的扩展（例如 KHR 一代由 EXT 一代提升而来）应用按加载器列出的名字启用 | 驱动的实例扩展表在 Windows 上有 13 项，其中有 `VK_KHR_surface_maintenance1`（Vulkan 1.4.321 加入）；开发板实测，加载器 1.3.300.0 列给应用 14 个，其中没有它（开发板 64 位一侧换为 1.4.363.0 之后尚未复测）。加载器自己实现的两个实例扩展 `[参考: ext-src\khr-vulkan-loader-win\docs\LoaderDriverInterface.md:553-570、:1496-1499]`；加载器源码里去掉未知扩展的位置未查到（本地只有 `loader_windows.c`），机理是推断 `[推断]` |

- 受影响的实例：交换链维护扩展，见[窗口表面与交换链](../../vulkan/wsi/swapchain/README.md)"交换链维护扩展的行为"一段。

## zink 如何使用加载器

| 规则 | 条件 | zink 的行为 | 依据 |
|---|---|---|---|
| 打开加载器 | 第一次创建屏 | `util_dl_open("vulkan-1.dll")` 打开系统的加载器，从中取 `vkGetInstanceProcAddr` 与 `vkGetDeviceProcAddr`；无法取得即屏创建失败 | `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/zink/zink_screen.c:70、:3368-3380]` |
| 不直接链接 ICD | 整个会话 | OpenGL 库不直接链接 Vulkan 驱动，查找驱动全靠加载器按上面的注册值与 ICD 接口 | 同上 |

## 不写在这里

- 本项目 ICD 一侧的枚举与识别：见[设备枚举](../../vulkan/device-memory/enumeration/README.md)。
- zink 的转换与构建：见 [zink 转换](../../opengl/zink/translation/README.md)。
- D3DKMT 枚举适配器的系统规则：见 [dxgkrnl 的适配器枚举](../dxgkrnl/other.md#适配器枚举与适配器私有信息)。
