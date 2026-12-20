---
id: INS-PKG-APIR
title: 图形接口注册迁移
paths:
  - driver/rk3588gpu.inf
  - umdfwd/shimcore.h
  - tools/build.ps1
  - driver/rk3588gpu-mcdm.inf
  - tools/install-vulkan.ps1
---
# 图形接口注册迁移

本模块把 Vulkan 与 OpenGL 的注册值挂在 GPU 内核驱动适配器的软件键上，整套多架构 ICD 件随 GPU 的 INF 装进驱动库。OpenCL 的两个值也写在同一段 `Gpu_Software_AddReg`。

## 现状

| 值 | 类型 | 取值 |
|---|---|---|
| `VulkanDriverName` | `REG_SZ`（`0x00000000`） | `%13%\panfrost_icd.aarch64.json` |
| `OpenGLDriverName` | `REG_SZ`（`0x00000000`） | `%13%\libgallium_wgl.dll` |
| `OpenGLVersion` | `REG_DWORD`（`0x00010001`） | `2` |
| `OpenGLFlags` | `REG_DWORD` | `1`（交换前调 `glFinish`） |
| `VulkanDriverNameWow` | `REG_SZ` | `%13%\panfrost_icd.i686.json` |
| `OpenGLDriverNameWow` | `REG_SZ` | `%13%\libgallium_wgl_x86.dll` |
| `OpenGLVersionWow` | `REG_DWORD` | `2` |
| `OpenGLFlagsWow` | `REG_DWORD` | `1` |
| `OpenCLDriverName` | `REG_MULTI_SZ`（`0x00010000`） | `%13%\RusticlOpenCL.dll` |
| `OpenCLDriverNameWow` | `REG_MULTI_SZ`（`0x00010000`） | `%13%\RusticlOpenCL_x86.dll` |

- 前四个值是 64 位进程（原生 ARM64 与 x64 模拟）读的；带 `Wow` 的四个值是 32 位（WoW64）进程读的，指向 x86 实体，类型与取值与前四个一一相同。各类进程读哪套值见[程序与 dwm](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)。
- 十个值写在 GPU 适配器的软件键上，随包的驱动件一起装进 `%13%`：注册名 `vulkan_panfrost.dll`、`libgallium_wgl.dll` 是 ARM64X 垫片 DLL，带代码，每个导出在第一次调用时按视图装载同目录实体——原生视图装 `*_arm64.dll`、ARM64EC 视图装 `*_x64.dll`；另有三架构实体与两份 ICD 清单（`driver/rk3588gpu.inf` 的 `Gpu_CopyFiles`、`umdfwd/shimcore.h`）。系统 Vulkan 加载器与系统 `opengl32` 都用标志 0 装载 DLL，纯转发的目标解析不到（错误 127），垫片自己用全路径 `LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH)` 装实体。
- 两个 OpenCL 值同理：注册名 `RusticlOpenCL.dll` 是 ARM64X 垫片，`RusticlOpenCL_arm64.dll` 与 `RusticlOpenCL_x64.dll` 是它两个视图的装载目标，`RusticlOpenCL_x86.dll` 由 32 位进程直接装。四件都由这份 INF 装进 `%13%`。
- 两个 Vulkan 值的类型是 `REG_SZ`。原因：在 Hyper-V 来宾中查询 `REG_MULTI_SZ` 的值时，系统把调用方输出区中已有的内容计入值的长度，Vulkan 加载器因此反复重试；`REG_SZ` 的值不受影响。宿主与来宾的 Vulkan 加载器都接受 `REG_SZ`，依据见[来宾里 ICD 查找的设计](../../../virtualization/umd-guest/icd/design.md)的"注册值类型"一节。
- ICD 件只进包的 `wddm\`（`mcdm\` 不带）。两份 JSON 的 `library_path` 是驱动库版：aarch64 清单指 `.\vulkan_panfrost.dll`，i686 清单指 `.\vulkan_panfrost_x86.dll`，都由编包脚本改写（`tools/build.ps1` 第 3 段）。
- 旧显示路径已退役，这些值与 ICD 件只由 GPU 内核驱动的 INF 写与装。
- `driver/rk3588gpu-mcdm.inf`（只计算变体）的软件键段不写任何值：只计算适配器不承接窗口，也不在 opengl32 选 ICD 的路上 `[推断]`。
- Vulkan 加载器另有一份 Khronos 注册（`HKLM\SOFTWARE\Khronos\Vulkan\Drivers`，由 `tools/install-vulkan.ps1` 写）。加载器按 JSON 文件名去重。因此 Khronos 那份的文件名必须是 `panfrost_icd.aarch64.json`；x86 清单另起名 `panfrost_icd.i686.json`，不会被判成重复。

## 用系统自带的 OpenCL 加载器

OpenCL 与 Vulkan、OpenGL 不同：驱动包不带 Khronos ICD 加载器 `OpenCL.dll`，进程装 Windows 自带的那份，驱动只负责注册。

| 进程 | 用的加载器 | 读的值名 |
|---|---|---|
| 原生 ARM64 | `C:\Windows\System32\OpenCL.dll` 的原生视图 | `OpenCLDriverName` |
| x64 模拟 | 同一个 `System32\OpenCL.dll` 的 ARM64EC 视图 | `OpenCLDriverName` |
| 32 位 x86 | `C:\Windows\SysWOW64\OpenCL.dll` | `OpenCLDriverNameWow` |

- 开发板上两份都在，版本都是 3.0.6.0，所有者是 SYSTEM，文件在 WinSxS 里，各导出 123 个函数（开发板实测）。
- 驱动包只把四件放进 `wddm\`，由 GPU 的 INF 装进 `%13%`；INF 不往 `System32`、`SysWOW64` 复制任何文件，`[DestinationDirs]` 只写 `13`。
- 理由：覆盖系统组件会被系统更新或 `sfc` 还原；加载器随系统更新、驱动包只换驱动，两者分开升级更简单。
- 注册值、类型与依据见 [ICD 注册](../../../compute/opencl-reg/icd/README.md)（`CMP-REG-ICD`）。
- 没带加载器的 Windows 版本不在本项目范围。

## 为什么挂在 GPU 适配器上

| 理由 | 说明 |
|---|---|
| 只显示 KMDOD 的值不被读 | 它的 OpenGL 查询被转给 WARP，软件键整段跳过；只渲染与完整显示适配器读自己的软件键 |
| 两条显示路径共用 | 新路径的完整显示适配器与旧路径的只渲染适配器都读 GPU 软件键，一次注册两边生效 |
| 系统 opengl32 的前提 | 要让系统 opengl32 用本项目 ICD，值必须挂在 GPU 适配器上 |
| HDMI 显示驱动的退役条件 | 退役条件之一是 Vulkan 与 OpenGL 的注册已在 GPU 内核驱动的 INF |
| 避免注册两次 | 两个适配器各注册一份没有意义，显示驱动的四行已删 |

## 生效条件与核对

- dxgkrnl 只在适配器初始化时读一次软件键。改了值要重启 GPU 设备 `pnputil /restart-device ACPI\RKCP3005\0` 才生效，见[系统 opengl32 使用 GPU › 要满足的条件](../../../opengl/loading/system-icd/README.md#要满足的条件)。
- 主机核对：组包自检行 `icd check: wddm\ carries ...` 列出两个注册名垫片、六个实体与两份 ICD 清单及其 `library_path`；缺件、机器类型不对或 `library_path` 不对时组包失败。垫片核对（两个视图的机器类型、导出名与同目录实体相同、导出不转发、导入仅系统 DLL）由同一步的 `icd entity:` 行给出（`tools/build.ps1` 的 `Test-IcdShim`、`Test-IcdEntity`）。
- 主机核对（OpenCL）：组包自检行 `opencl check: wddm\ carries RusticlOpenCL.dll (ARM64X shim) + 3 entities, no loader (the system one is used); opencl\ carries 3 clprobe`。`wddm\` 里出现 `OpenCL.dll` 时组包失败。
- 板上核对：GPU 适配器的软件键有十个值。删掉 Khronos 位置的注册后 `vkcompute` 仍找到 Mali-G610。见 [testing.md](testing.md) 的验证记录。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [testing.md](testing.md) | 注册值的主机核对、板上核对与验证记录。 |
