---
id: VRT-GST-ICD
title: Vulkan 与 OpenGL 的注册
paths:
  - driver/rk3588gpu.inf
  - tools/virt/new-guest-vm.ps1
  - tools/virt/run-in-guest.ps1
---
# Vulkan 与 OpenGL 的注册

上级：[用户态的来宾适配](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本模块管三套图形接口注册值怎样把程序引到本驱动，以及这些值在来宾里读到的是哪条路径。三套值都由系统组件按 GPU 适配器的软件键读取，驱动包不带任何加载器。值的类型与安装位置见[图形接口注册迁移](../../../install/package/api-registration/README.md)。

## 谁读哪个值

| 值 | 类型 | 取值 | 读它的组件 | 依据 |
|---|---|---|---|---|
| `VulkanDriverName` | `REG_SZ` | `%13%\panfrost_icd.aarch64.json` | Vulkan 加载器 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |
| `VulkanDriverNameWow` | `REG_SZ` | `%13%\panfrost_icd.i686.json` | 32 位 Vulkan 加载器 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |
| `OpenGLDriverName` | `REG_SZ` | `%13%\libgallium_wgl.dll` | 系统 `opengl32.dll` | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |
| `OpenGLDriverNameWow` | `REG_SZ` | `%13%\libgallium_wgl_x86.dll` | `SysWOW64` 的 `opengl32.dll` | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |
| `OpenCLDriverName` | `REG_MULTI_SZ` | `%13%\RusticlOpenCL.dll` | OpenCL 加载器 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |
| `OpenCLDriverNameWow` | `REG_MULTI_SZ` | `%13%\RusticlOpenCL_x86.dll` | 32 位 OpenCL 加载器 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` |

- 两个 Vulkan 值是 `REG_SZ`：来宾里查 `REG_MULTI_SZ` 的值时，系统把调用方输出区里的旧内容计入值，加载器因此不停重试。原因与各加载器接受 `REG_SZ` 的依据见 [design.md](design.md) 的"注册值类型"。

- `OpenGLVersion` 与 `OpenGLFlags`（含 `*Wow` 两份）也在这段注册值里，取值见[图形接口注册迁移](../../../install/package/api-registration/README.md)。
- 原生 ARM64 进程与 x64 模拟进程读 64 位那三个值；32 位进程读 `*Wow` 那三个。哪些进程读哪一套的规则见[不同架构的进程读哪套注册值](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)。
- Vulkan 加载器读 `VulkanDriverName` 走两条路：先按 `D3DKMTEnumAdapters2` 枚举的适配器做注册表查询，再读 Khronos 的清单目录。当前这套注册值只在前一条路上，规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md)。
- OpenCL 加载器读 `OpenCLDriverName` 也有两条路：`D3DKMT` 与设备管理器的软件键。两条路的规则见 [OpenCL 的注册](../../../compute/opencl-reg/icd/README.md)。

## 来宾里读到哪条路径

来宾里没有适配器的宿主软件键。适配器由微软的虚拟渲染设备枚举，注册值由宿主一侧的适配器键回答。系统把这个值的宿主路径换成来宾驱动库的路径：

| 宿主上的值（`%13%` 展开后） | 来宾里读到的值 |
|---|---|
| `<系统盘>:\Windows\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\<文件>` | `<来宾系统盘>:\Windows\System32\HostDriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\<文件>` |

路径只换目录，文件名与目录名不变。注册值不用改。`panfrost_icd.aarch64.json` 的 `library_path` 是相对路径 `.\vulkan_panfrost.dll`，在同一个目录里解析，也不受影响（`driver/rk3588gpu.inf` 的 `[SourceDisksFiles]` 节）。

翻译规则来自[微软的 GPU 半虚拟化说明](https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization)的 "DriverStore in the VM" 一节：宿主内核驱动报的是 `system32\DriverStore\FileRepository\...` 全路径，来宾请求时换成 `system32\HostDriverStore\FileRepository\...`。

开发板实测已在 OpenCL 上确认这条链。来宾里的 `clprobe` 从加载器建出平台后，列出的模块是：

```
C:\Windows\System32\HostDriverStore\filerepository\rk3588gpu.inf_arm64_e2e16ed5386f9515\rusticlopencl.dll
C:\Windows\System32\HostDriverStore\filerepository\rk3588gpu.inf_arm64_e2e16ed5386f9515\RusticlOpenCL_arm64.dll
```

同一份输出末行是 `RESULT pass=6 fail=0 exit=0`，设备名 `Mali-G610 MC4 (Panfrost)`。开发板实测：来宾的驱动库目录是 `HostDriverStore\FileRepository\rk3588gpu.inf_arm64_e2e16ed5386f9515`。

Vulkan 与 OpenGL 两套值经过同一个翻译机制。来宾里 ARM64、x64 与 x86 的 Vulkan 程序都枚举到本 GPU：

| 程序 | 来宾里的结果 | 停在哪 | 结论 |
|---|---|---|---|
| `vkmini` ARM64 | 开发板实测：提权运行 3 次，都通过 | — | 通过。加载器、注册值、路径翻译与 ARM64 实体都正常工作 |
| `vkcompute` ARM64 | 开发板实测：提权运行 3 次，都通过 | — | 通过 |
| `vkmini` x64 | 开发板实测：提权运行 5 次与 `-Limited` 受限令牌运行 5 次，都是 `RESULT devices=1 mali=1 exit=0` | — | 通过。两种令牌下都枚举到设备 |
| `vkcompute` x64 | 开发板实测：提权运行 5 次，都是 `RESULT pass=3 fail=0` | — | 通过 |
| `vkmini` x86 | 开发板实测：提权运行 1 次，通过 | — | 通过 |
| `wgltri` | `GUEST RUN exit=4 timeout=0 seconds=11` | `pixel format + wglCreateContext` | 未确认。WGL 上下文在 PowerShell Direct 的会话 0 里没建出来 |

加载器扫描注册表与多出 `"n"` 的分析见 [design.md](design.md)。

## ARM64X 垫片在来宾里

`vulkan_panfrost.dll`、`libgallium_wgl.dll`、`RusticlOpenCL.dll` 是 ARM64X 垫片 DLL，带代码（`umdfwd/README.md`）。导出由垫片自己实现：第一次调用时取自身全路径，换成同目录的实体名，原生视图用 `*_arm64.dll`，ARM64EC 视图用 `*_x64.dll`，再按全路径装入（`umdfwd/shimcore.h` 的 `rk_load_entity`）。三个注册名与各自的实体都装在 `%13%`（`driver/rk3588gpu.inf` 的 `[Gpu_CopyFiles]` 节）。同目录这条由垫片代码保证，不靠加载器的搜索路径。

开发板实测，来宾里可用：上一节的 `clprobe` 输出里，注册名 `rusticlopencl.dll` 与实体 `RusticlOpenCL_arm64.dll` 都从 HostDriverStore 的同一个目录装入。Vulkan 垫片的两个视图都可用：来宾 ARM64 与 x64 的 `vkmini`、`vkcompute` 都经加载器枚举到设备并通过。构建时也按垫片核，注册名上见到转发项就判失败（`tools/build.ps1` 的 `Test-ShimDll`）。OpenGL 的垫片按同一机制处理，没有来宾里 `wgltri` 运行通过的开发板记录，见 [design.md](design.md) 的"结论与未确认"。

## 来宾里缺加载器时

驱动包不带三个加载器（`vulkan-1.dll`、`opengl32.dll`、`OpenCL.dll`），也不往 `System32` 或 `SysWOW64` 拷文件：`driver/rk3588gpu.inf` 的 `[Gpu_CopyFiles]` 节里没有这三个。三个都是系统组件：`opengl32.dll` 由系统提供给进程，见[系统 opengl32 使用 GPU](../../../opengl/loading/system-icd/README.md)；OpenCL 加载器随 Windows（`driver/rk3588gpu.inf` 中 OpenCL 注册一段的说明）；开发板上的 `vulkan-1.dll` 位于 `C:\Windows\System32`、版本 1.3.300.0，见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md)。开发板实测，来宾里三个都在：

| 加载器 | 来宾版本 | 宿主版本 |
|---|---|---|
| `vulkan-1.dll` | 1.3.277.0 | 1.3.300.0 |
| `opengl32.dll` | 10.0.26100.1150 | 10.0.26100.1150 |
| `OpenCL.dll` | 3.0.6.0 | 3.0.6.0 |

来宾的 Vulkan 加载器比宿主的旧。程序找不到 ICD 时，先确认 `vulkan-1.dll` 在，再按 [design.md](design.md) 的五条原因查。往一个没有加载器的来宾里放加载器要另定来源，驱动包不提供。

## 测试

本模块没有单元测试，判据都在板上：来宾里 `vkmini`、`vkcompute`、`wgltri` 报出本 GPU 的设备名或 renderer，`clprobe -loader` 报通过。开发板实测：x64 的 `vkmini` 在提权与受限令牌下都通过，`vkcompute` 在提权下通过。查不到设备时按 [design.md](design.md) 的查找链分步定原因。步骤与验证记录见 [Vulkan 与 OpenGL 注册的测试](testing.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 适配器软件键里注册值的类型、写入与升级时的覆盖 | [图形接口注册迁移](../../../install/package/api-registration/README.md) |
| 拷进来宾驱动库的目录与步骤、`CopyToVm*` 的判定 | [INF 与驱动库](../inf/README.md) |
| Vulkan 加载器怎样枚举适配器、zink 怎样打开加载器 | [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md) |
| OpenCL 加载器的查找顺序与只计算变体的全局键 | [OpenCL 的注册](../../../compute/opencl-reg/icd/README.md) |
| 来宾里用户态驱动写日志、读开关 | [D3D 用户态驱动](../d3d/README.md) |

## 代码位置

本模块没有用户态代码。相关的三处：

| 位置 | 做什么 |
|---|---|
| `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` 段 | 写六个注册值，`[Gpu_CopyFiles]` 段把 ICD、清单与实体装进 `%13%` |
| `tools/virt/new-guest-vm.ps1` 的 `driverstore-copy` 一步 | 把宿主驱动库目录整目录拷进来宾的 `HostDriverStore\FileRepository` |
| `tools/virt/run-in-guest.ps1` 的 `-Inventory` | 打 `LOADER` 三行，用来确认来宾里加载器在不在 |

## 依赖

- 依赖：系统提供的 `vulkan-1.dll`、`opengl32.dll`、OpenCL 加载器；[来宾虚拟机的搭建与运行](../../platform/guest-vm/README.md) 把驱动库目录拷进来宾。
- 被依赖：来宾里的 Vulkan、OpenGL、OpenCL 程序靠这里的注册值与路径翻译找到本驱动。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [README.md](README.md) | 六个注册值、来宾里读到的路径、板上证据、ARM64X 垫片、缺加载器时怎么办 |
| [design.md](design.md) | 来宾里的查找链、x64 与宿主的路线对照、板上证据、垫片为什么能工作、结论与未确认、设计选择 |
| [testing.md](testing.md) | 上板步骤、判据、枚举不到设备时的判读、未确认项的核对命令与判据、来宾查询探针、验证记录 |
| [troubleshooting.md](troubleshooting.md) | x64 程序停在读驱动清单、加载器判为提权、值里多出 `"n"`、限时后留下进程、`-Limited` 无法启动程序、程序没有启动却有上一次的输出：现象、原因、怎么查与处理；多出 `"n"` 的三步判法、上板结论与修改方法 |
