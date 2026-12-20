---
id: VRT-GST-INF
title: INF 与驱动库
paths:
  - driver/rk3588gpu.inf
  - tools/virt/new-guest-vm.ps1
  - tools/build.ps1
---
# INF 与驱动库

上级：[用户态的来宾适配](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本模块管驱动包里的文件装到哪里，以及来宾里的用户态驱动从哪里加载。结论是：INF 不写 `CopyToVm*` 子键，来宾需要的文件全部由建盘脚本整目录拷进 `HostDriverStore`，再经 `%13%` 注册值加载。

## 驱动包里的文件装到哪里

INF 的 `[DestinationDirs]` 把 `DefaultDestDir` 设为 `13`，即驱动库（`%13%`）。`[Gpu_CopyFiles]` 收件 23 个文件：

| 类 | 文件 | 谁装入 |
|---|---|---|
| 内核驱动与固件 | `rk3588gpu.sys`、`mali_csffw.bin` | 宿主的内核驱动；来宾不用 |
| D3D 用户态驱动 | `rk3588gpu_umd.dll`、`rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll`、`rk3588gpu_umd_x86.dll` | D3D 运行时按 `UserModeDriverName` 与 `UserModeDriverNameWow` 装入 |
| 允许列表 | `rk_umd_deny.txt` | D3D 用户态驱动按自己所在目录读 |
| Vulkan ICD | `vulkan_panfrost.dll`、两个清单、三份实体 | Vulkan 加载器按 `VulkanDriverName` 与 `VulkanDriverNameWow` 装入 |
| OpenGL ICD | `libgallium_wgl.dll` 与三份实体 | 系统 `opengl32.dll` 按 `OpenGLDriverName` 装入 |
| OpenCL ICD | `RusticlOpenCL.dll` 与三份实体 | OpenCL 加载器按 `OpenCLDriverName` 装入 |
| Linux 来宾的 Vulkan ICD | `libvulkan_panfrost.so`、`panfrost_icd.linux.aarch64.json` | Windows 不装入，没有注册值指向它们；Linux 来宾的 Vulkan 加载器从 `/usr/share/vulkan/icd.d` 读清单 |

驱动包不带三个加载器（`vulkan-1.dll`、`opengl32.dll`、`OpenCL.dll`）：`[Gpu_CopyFiles]` 的收件里没有这三个。三个都是系统组件：`opengl32.dll` 由系统提供给进程，见[系统 opengl32 使用 GPU](../../../opengl/loading/system-icd/README.md#怎样生效)；OpenCL 加载器随 Windows 提供（`driver/rk3588gpu.inf` 中 `[Gpu_Software_AddReg]` 的 OpenCL 注册注释）；开发板上的 `vulkan-1.dll` 位于 `C:\Windows\System32`，见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md#加载器如何查找%20ICD)。注册值与它们在来宾里的查找链见 [Vulkan 与 OpenGL 的注册](../icd/README.md)。

## 来宾里的驱动库

正式版系统不自动把宿主驱动库拷进来宾：复制特性由 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DriverStoreCopyMode` 控制，这个键缺省不存在，复制关闭 `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization，Host DriverStore for full VMs 节]`。建盘脚本手工拷来补这一步：

1. 在来宾系统盘建 `Windows\System32\HostDriverStore\FileRepository`。
2. 把宿主 `C:\Windows\System32\DriverStore\FileRepository\<驱动库目录>` 整目录拷进去（`tools/virt/new-guest-vm.ps1` 的 `New-DiskApplyPlan` 中 `driverstore-dir` 与 `driverstore-copy` 两步）。

来宾里的目录名与宿主相同。系统把注册值里的宿主全路径换到来宾的 `HostDriverStore`，文件名与目录名不变，见 [Vulkan 与 OpenGL 的注册](../icd/README.md)的"来宾里读到哪条路径"。

## 为什么不加 CopyToVm*

`CopyToVmOverwrite`、`CopyToVmWhenNewer` 与两个 `*Wow64` 子键，是给必须出现在来宾 `%windir%\system32` 或 `%windir%\syswow64` 的文件用的。系统按这些子键里的清单，从宿主驱动库把文件拷进这两个目录 `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization，Copying files to %windir%\system32 节]`。

本驱动没有这种文件。按"来宾缺的、而驱动包里有的文件才加"逐个核：

| 文件 | 来宾里有 | 驱动包里有 | 需要进 `System32` 或 `SysWOW64` | 结论 |
|---|---|---|---|---|
| `vulkan-1.dll`、`opengl32.dll`、`OpenCL.dll` | 有，系统组件 | 没有 | 不需要。驱动包不该覆盖系统加载器 | 不加 |
| D3D 用户态驱动四份 | 有，在 HostDriverStore | 有 | 不需要。D3D 运行时按 `UserModeDriverName` 的 `%13%` 路径装入 | 不加 |
| Vulkan、OpenGL、OpenCL 的 ICD 与实体 | 有，在 HostDriverStore | 有 | 不需要。三套注册值都是 `%13%` 全路径 | 不加 |
| 两个 ICD 清单 | 有，在 HostDriverStore | 有 | 不需要。Vulkan 加载器按清单路径解析 `library_path` | 不加 |
| `rk_umd_deny.txt` | 有，在 HostDriverStore | 有 | 不需要。驱动按自己所在目录读 | 不加 |
| `rk3588gpu.sys`、`mali_csffw.bin` | 来宾不用 | 有 | 不需要。来宾的内核侧是微软的虚拟渲染设备 | 不加 |

四个子键一个也不写。INF 头部有注释说明这一条（`driver/rk3588gpu.inf` 文件头中 `No CopyToVmOverwrite / CopyToVmWhenNewer` 一段）。

理由有三条：

1. 这些文件都经注册值加载，注册值的路径已经被系统翻译到 HostDriverStore。再拷一份到 `System32`，两个位置各有一份，升级时容易不一致。
2. 加载器是系统组件，放在 WinSxS 里，驱动包覆盖后会被系统更新或 `sfc` 还原。
3. 这条链在 OpenCL 上可用：来宾的 `clprobe` 从 HostDriverStore 装入注册名与实体，`RESULT pass=6 fail=0 exit=0`（开发板实测）。

## 建盘脚本与 INF 的一致

INF 不加 `CopyToVm*`，`new-guest-vm.ps1 -Stage Disk` 也就不读适配器键里的这四种子键，只做整目录拷贝。两处一致：来宾里出现的驱动文件只有 HostDriverStore 那一份。`-DryRun` 输出的 `CMD` 行里有 `Copy-Item ... HostDriverStore\FileRepository` 的一条（`New-DiskApplyPlan` 的 `driverstore-copy` 一步）。

将来要加 `CopyToVm*` 时，脚本要另加一步：按宿主适配器键的四个子键，把每个值里的文件对拷进来宾的 `System32` 或 `SysWOW64`。`-DryRun` 要先输出这一步。

## 驱动库测试

`Verify run from driver store support and file versioning (Graphics Drivers)` 是 HLK 的驱动库测试项。它要求搭好的 HLK 环境，验证记录中没有这一项的运行结果。搭好 HLK 环境后运行，结果写进 [INF 与驱动库的测试](testing.md)的验证记录。

## 测试

电脑上可用 `new-guest-vm.ps1 -Stage Disk -DryRun` 核对建来宾目录与整目录拷贝计划，确认没有往 `System32`、`SysWOW64` 拷文件的步骤。步骤与验证记录见 [INF 与驱动库的测试](testing.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 注册值的类型、取值与在来宾里的查找链 | [Vulkan 与 OpenGL 的注册](../icd/README.md) |
| 建来宾硬盘的完整步骤、盘符与分区核对 | [来宾虚拟机的搭建与运行](../../platform/guest-vm/reference.md) |
| 驱动包的生成 | [安装与发布](../../../install/package/README.md) |
| D3D 用户态驱动在来宾里的开关与日志 | [D3D 用户态驱动](../d3d/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/rk3588gpu.inf` 的 `[DestinationDirs]` 与 `[Gpu_CopyFiles]` | 把驱动、UMD、ICD、清单与允许列表装进 `%13%` |
| `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` | 写 D3D、Vulkan、OpenGL、OpenCL 的注册值 |
| `tools/virt/new-guest-vm.ps1` 的 `driverstore-dir` 与 `driverstore-copy` 两步 | 在来宾建 HostDriverStore，整目录拷宿主驱动库 |
| `tools/build.ps1` | 生成驱动包、改写清单里的 `library_path` 与 `DriverVer` |

## 依赖

- 依赖：宿主已安装本驱动，服务键 `rk3588gpu` 的 `ImagePath` 给出驱动库目录名；来宾系统提供三个加载器。
- 被依赖：来宾里的 D3D、Vulkan、OpenGL、OpenCL 程序靠这里的文件与注册值找到本驱动。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [README.md](README.md) | 文件装到哪里、来宾里的驱动库、`CopyToVm*` 的判定、驱动库测试、代码位置 |
| [testing.md](testing.md) | 主机自测、上板步骤、判据、驱动库测试与验证记录 |
