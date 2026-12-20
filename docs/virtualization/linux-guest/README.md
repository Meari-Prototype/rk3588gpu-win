---
id: VRT-LNX
title: Linux 来宾
paths: []
---
# Linux 来宾

上级：[虚拟化](../README.md)。各模块总索引见[文档总入口](../../README.md)。

本中模块让 WSL 2 的 Linux 来宾用上这块 GPU。来宾里不放厂商内核驱动，用户态程序经微软的 `/dev/dxg` 接口把显存与提交送到宿主。本文件写四个小模块怎样配合、一次 Vulkan 调用经过哪些组件；在板上安装 WSL 与发行版的步骤见 [reference.md](reference.md)。

## 四个小模块怎样配合

| 小模块 | 做什么 | 产出 |
|---|---|---|
| [WSL 与 /dev/dxg 探针](wsl-probe/README.md) | 在来宾里确认 `/dev/dxg`、`libdxcore.so` 可用，枚举适配器并读适配器信息 | 固定格式的文本，宿主侧脚本解析成一行 `RESULT` |
| [kmod dxg 后端](kmod-dxg/README.md) | 把现有 WDDM 后端的内核调用改到 `libdxcore` 的 `D3DKMT*` 入口 | Linux 上可编的 `pan_kmod` 后端，PanVK 的提交照旧走它 |
| [PanVK 的 Linux 构建与打包](panvk-linux/README.md) | 在电脑的 WSL 里交叉编 aarch64 版，生成 ICD 清单，放进驱动包 | `libvulkan_panfrost.so`、`panfrost_icd.aarch64.json`、板上安装脚本 |
| [OpenGL（zink）](zink/README.md) | 让 zink 运行在同一份 PanVK 上，只做配置与验证 | 构建选项与验证命令 |

探针先回答"来宾能不能看到本 GPU"。看到之后，kmod dxg 后端负责内核调用，PanVK 负责认出适配器。PanVK 的产物与 ICD 清单由构建与打包放进来宾。OpenGL 不写代码，只配置 zink。

## 一次 Vulkan 调用从 WSL 到宿主内核驱动

| 序 | 发生什么 | 组件 | 依据 |
|---|---|---|---|
| 1 | 应用建实例、建设备。Linux 的 Vulkan 加载器按 ICD 清单加载本驱动的 `.so` | 应用的 Vulkan 调用 → `libvulkan.so.1` → `libvulkan_panfrost.so`（PanVK） | 电脑 WSL 实测：`libvulkan.so.1.3.275` 里有 `VK_DRIVER_FILES`、`VK_ICD_FILENAMES` 与 `vulkan/icd.d` 路径串 |
| 2 | PanVK 枚举适配器，按 LUID 打开适配器并建设备 | `D3DKMTEnumAdapters2`/`3`、`D3DKMTOpenAdapterFromLuid`、`D3DKMTCreateDevice` | Linux 传输 `pan_wddm_xport_dxcore.c` 的 `dxcore_enum_adapters` 与 `open_adapter_from_luid`、`create_device` 两项转发；Windows 传输 `pan_wddm_xport_kmt.c` 的对应项相同 |
| 3 | 建分配、映射 GPU 地址、驻留 | `D3DKMTCreateAllocation2`、`D3DKMTMapGpuVirtualAddress`、`D3DKMTMakeResident` | [kmod Windows 后端](../../umd-common/kmod-win/README.md#一次%20Vulkan%20提交从%20PanVK%20到内核驱动的全过程)的准备阶段 |
| 4 | 建组、提交命令流、GPU 侧等待与信号 | `D3DKMTCreateContextVirtual`、`D3DKMTSubmitCommand`、`D3DKMTWaitForSynchronizationObjectFromGpu`、`D3DKMTSignalSynchronizationObjectFromGpu2` | [kmod Windows 后端](../../umd-common/kmod-win/README.md#一次%20Vulkan%20提交从%20PanVK%20到内核驱动的全过程)的一次提交（`vkQueueSubmit`）的顺序 |
| 5 | `libdxcore.so` 把上面每个调用写进 `/dev/dxg` | `libdxcore.so` | 电脑 WSL 实测：`/dev/dxg` 是 10:258 字符设备，内核模块 dxgkrnl 存在。由此 `libdxcore` 把 D3DKMT 调用转成 `/dev/dxg` 的 ioctl [推断] |
| 6 | WSL 内核的 dxgkrnl 模块经 VMBus 交给宿主 | 来宾内核 → VMBus → 宿主 | `/dev/dxg` 是 WSL 暴露的 GPU 通道 [推断] |
| 7 | 宿主在虚拟机工作进程上下文里调 GPU 内核驱动 | `vmmem` → `rk3588gpu.sys` | 与 Windows 来宾的路径相同 [推断]。开发板实测的收下日志来自 Windows 来宾，为 `linux 0`；WSL 来宾的 `linux` 位未确认。日志格式见[虚拟机数据：接口与日志](../kmd-pv/vm-data/reference.md#收下的日志) |
| 8 | 驱动按普通提交把作业放进 CSF 组，完成值原路回到来宾 | `rk3588gpu.sys` → Mali-G610 | 提交路径不因调用来源而变，仅多出虚拟机标志，与[虚拟化](../README.md#一次调用从应用到%20GPU)的第 6 步相同 [推断] |

显示与呈现不在本中模块。WSL 里没有 DRM 节点（`/dev/dri` 不存在），来宾不提供 X 或 Wayland 表面；验证用不带窗口的计算或呈现路径。

## 起点与限制

| 项 | 现状 | 依据 |
|---|---|---|
| 来宾的图形接口 | 只有 `/dev/dxg`，没有 `/dev/dri` | 电脑 WSL 实测：`ls /dev/dri` 报 `No such file or directory`；`/dev/dxg` 存在 |
| `libdxcore.so` 的入口 | 导出 106 个 `D3DKMT*` 函数，传输用到的 32 个导出全部在内（31 个入口，其中 `enum_adapters` 对应 `D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 两个名字；`D3DKMTEnumAdapters3` 与 `D3DKMTSignalSynchronizationObjectFromGpu2` 两个可缺） | 电脑 WSL 实测：`nm -D --defined-only /usr/lib/wsl/lib/libdxcore.so`；后端用到的导出名见 `pan_wddm_xport_dxcore.c` 的 `dxcore_load_once` |
| 参数结构布局 | 按 Windows 的 64 位布局；`WCHAR` 是 4 字节（`wchar_t`），与 Windows 的 16 位不同 | [探针的接口与输出](wsl-probe/reference.md#结构布局) |
| 驱动库路径查询 | `DRIVERSTOREPATH` 在电脑与开发板上都回 `0xC000000D`。驱动库目录按 `DRIVERSTOREPATH`、`VulkanDriverName` 的上一层、`OpenGLDriverName` 的上层的顺序取，探针输出行里标 `from=registry`、`from=vulkan` 或 `from=opengl`。电脑与开发板上都取到 `from=vulkan` | [探针的测试](wsl-probe/testing.md#驱动名值的类型)；开发板实测 |
| Vulkan ICD 注册 | 电脑 WSL 的两块适配器都有 `VulkanDriverName`，类型是 `REG_SZ`，值是 Windows 驱动的清单路径（例如 Intel 的 `igvk64.json`）；按 `REG_MULTI_SZ` 查时回 `0xC000000D`，与值不存在时相同。Linux 的 Vulkan ICD 在 Linux 一侧注册。开发板上本 GPU 的 `VulkanDriverName` 有值，指向 `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_ebad4787606d0ac1/panfrost_icd.aarch64.json` | [探针的测试](wsl-probe/testing.md#驱动名值的类型)；开发板实测 |
| 宿主要求 | 驱动开关 `GpuPv` = 1 时适配器才带 `Paravirtualized`；驱动报的接口版本要满足 Linux 来宾的要求（包缺省报 3.0） | `RkgQaiDriverCaps`（`driver/qai.c`）；`tools/build.ps1` 的 `-DdiLevel` 缺省 `30`；[虚拟化](../README.md#能做与做不到) |
| 驱动库目录只读 | `/usr/lib/wsl/drivers` 是只读挂载，Linux 文件要装到来宾自己的目录 | 电脑 WSL 实测：`ls -ld /usr/lib/wsl/drivers` 的权限是 `dr-xr-xr-x` |

## 下级模块

<!-- docs-tree:begin -->
- [WSL 与 /dev/dxg 探针](wsl-probe/README.md)（`VRT-LNX-PROBE`）：在 WSL 里枚举适配器、读适配器信息、列驱动库挂载。
- [kmod dxg 后端](kmod-dxg/README.md)（`VRT-LNX-DXG`）：把 kmod Windows 后端的设备、显存、提交与同步移植到 /dev/dxg 接口。
- [PanVK 的 Linux 构建与打包](panvk-linux/README.md)（`VRT-LNX-PANVK`）：在电脑的 WSL 里交叉编 aarch64 版；.so 与 ICD 清单进驱动包。
- [OpenGL（zink）](zink/README.md)（`VRT-LNX-ZINK`）：zink 运行在 Linux 版 PanVK 上。
<!-- docs-tree:end -->

## 术语

| 术语 | 指代 |
|---|---|
| WSL | Windows Subsystem for Linux，Windows 上的 Linux 子系统。 |
| 来宾 | 虚拟机里的 Linux 发行版。 |
| `/dev/dxg` | WSL 暴露给来宾的 GPU 通道，字符设备。 |
| `libdxcore.so` | WSL 提供的库，按 Windows 的 `D3DKMT*` 接口收调用。 |
| ICD | Installable Client Driver，Vulkan 驱动的实现，由清单文件描述。 |
| `GpuPv` | 驱动开关。置 1 时适配器声明可半虚拟化。 |
