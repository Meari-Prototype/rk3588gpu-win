---
id: CMP-REG-ICD
title: ICD 注册
paths:
  - tools/opencl/build-icd-loader.ps1
  - tools/install-gpu.ps1
  - tools/uninstall-gpu.ps1
  - driver/rk3588gpu.inf
---
# ICD 注册

把 OpenCL 的 ICD 注册进系统：普通变体在 INF 里写驱动名，只计算变体由安装脚本写 Khronos 全局键。

## 职责

- 负责：INF 写 OpenCL 的两个驱动名，与 Vulkan、OpenGL 的值同一段。
- 负责：只计算变体的退路。它不在显示类，`D3DKMTEnumAdapters2` 也不列出它，加载器按适配器找不到，由安装脚本写 Khronos 全局键 `HKLM\SOFTWARE\Khronos\OpenCL\Vendors`。
- 负责：说明加载器由 Windows 提供、驱动包不带加载器，以及这份加载器读哪个值名、接受哪种值类型。
- 不负责：加载器按哪些来源找驱动、值名与顺序，写在[计算接口](../../README.md)（`CMP`）的注册规则与[工具链](../../opencl-build/toolchain/README.md)（`CMP-BLD-TOOL`）。
- 不负责：各架构的产物形态，归 [x64 与 x86](../multi-arch/README.md)（`CMP-REG-ARCH`）。
- 依赖：`CMP-RCL`。要有 `RusticlOpenCL.dll` 才有可注册的路径。
- 依赖：`INS-PKG`。注册值所在的那一份 INF 由驱动包生成，驱动包的组法归它。

## 加载器由 Windows 提供

驱动包不带 Khronos ICD 加载器（`OpenCL.dll`）。Windows 自带两份，进程按自己的位宽用其中一份：

| 进程 | 用的加载器 | 读的值名 |
|---|---|---|
| 原生 ARM64 | `C:\Windows\System32\OpenCL.dll` 的原生视图 | `OpenCLDriverName` |
| x64 模拟 | 同一个 `System32\OpenCL.dll` 的 ARM64EC 视图 | `OpenCLDriverName` |
| 32 位 x86 | `C:\Windows\SysWOW64\OpenCL.dll` | `OpenCLDriverNameWow` |

- 开发板实测两份都在，版本都是 3.0.6.0，所有者是 SYSTEM，文件在 WinSxS 里。
- `System32` 那份是 ARM64X 映像，`SysWOW64` 那份是 x86 映像；两份的导出名与个数相同，开发板实测各 123 个。
- 驱动包不放 `OpenCL.dll`，也不带它的任何副本。INF 不往 `System32` 与 `SysWOW64` 复制文件，驱动文件只装进 DriverStore 的 `%13%`。`infverif` 要求驱动文件不落在系统目录里 [推断]。
- 理由：覆盖系统组件会被系统更新或 `sfc` 还原。分开升级也更简单：加载器随系统更新，驱动包只换驱动。
- 没带加载器的 Windows 版本不在本项目范围。以后要支持时再考虑随包，见 [design.md](design.md) 的"设计选择"一节。

## INF 里的注册值

两个值与 `VulkanDriverName`、`OpenGLDriverName` 写在 GPU 适配器软件键的同一段 `Gpu_Software_AddReg`：

| 值 | 类型 | 取值 | 依据 |
|---|---|---|---|
| `OpenCLDriverName` | `REG_MULTI_SZ`（`0x00010000`） | `%13%\RusticlOpenCL.dll` | 见 `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` 段 |
| `OpenCLDriverNameWow` | `REG_MULTI_SZ`（`0x00010000`） | `%13%\RusticlOpenCL_x86.dll` | 同上 |

- 64 位进程（原生 ARM64 与 x64 模拟）读 `OpenCLDriverName`，32 位进程读 `OpenCLDriverNameWow`，见本文"加载器由 Windows 提供"一表。
- `OpenCLDriverName` 指 ARM64X 垫片 `RusticlOpenCL.dll`：原生视图装同目录的 `RusticlOpenCL_arm64.dll`，ARM64EC 视图装 `RusticlOpenCL_x64.dll`，两件都由垫片按自己所在目录的全路径装载，做法见 `umdfwd/README.md`。
- `OpenCLDriverNameWow` 指 x86 实体 `RusticlOpenCL_x86.dll`，不经垫片：32 位进程装不进 ARM64X 映像。
- 类型用 `REG_MULTI_SZ`：设备管理器与 D3DKMT 两条路都读这个类型，别的类型会让加载器跳过该设备 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:132-143；OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:97-133]`，结论与依据见 [design.md](design.md) 的"加载器接受哪种值类型"。只放一个字符串时，数据是字符串后跟两个 0 `[推断]`。
- 四件由同一份 INF 的 `Gpu_CopyFiles` 装进 `%13%`：`RusticlOpenCL.dll`、`RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll`，见 `driver/rk3588gpu.inf` 的 `Gpu_CopyFiles` 段。四件必须同目录，垫片按自己的目录找实体。
- `[DestinationDirs]` 只写 `13`，INF 里没有往 `System32`、`SysWOW64` 复制的段，见 `driver/rk3588gpu.inf`。
- INF 只有 ASCII 字符，新加的注释用英文，检查在 `tools/build.ps1` 里。
- 值在装包时写进设备软件键。装包之后启动的进程读到新值；装包之前就在运行的进程要重起才读到 `[推断]`。

## 只计算变体的注册

只计算变体（`install-gpu.ps1 -Variant mcdm`）的设备类是 `ComputeAccelerator`，不是显示类。加载器按适配器找不到它，因此这个变体不用 INF 的值，改由安装脚本写 Khronos 全局键。

| 进程读的键 | 键 | 值名 | 类型与数据 |
|---|---|---|---|
| 64 位视图 | `HKLM\SOFTWARE\Khronos\OpenCL\Vendors` | `C:\rock5t\gpu\opencl\RusticlOpenCL.dll` | `REG_DWORD`，0 |
| 32 位视图 | `HKLM\SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors` | `C:\rock5t\gpu\opencl\RusticlOpenCL_x86.dll` | `REG_DWORD`，0 |

- 64 位进程读 `Vendors`，32 位进程读 `WOW6432Node` 下的那一把。加载器打开全局键时不带 `KEY_WOW64_32KEY`，32 位进程被 WOW64 重定向到那里，依据与源码行见 [design.md](design.md) 的"只计算变体的全局键"。
- 值名是 DLL 的绝对路径，不是文件名。加载器按库句柄去重，路径不同的同名 DLL 各算一个平台 [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/icd.c]。
- 类型必须是 `REG_DWORD`、数据必须是 0。别的类型或非 0 的数据，加载器跳过这一项 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:264-273]。
- 四件从包的 `wddm\` 拷到 `C:\rock5t\gpu\opencl\`：垫片 `RusticlOpenCL.dll` 与三份实体 `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll`。只计算变体的 `mcdm\` 不带这四件，见 `tools/install-gpu.ps1`。
- 目录随 `-GpuRoot` 走，缺省 `C:\rock5t\gpu`。值名是目录里的全路径，因此换 `-GpuRoot` 时两把值名跟着变，见 `tools/install-gpu.ps1`。
- 装完打一行 `opencl khronos: …`，写文件数与两把键的核对结果，输出日志的代码在 `tools/install-gpu.ps1`。
- 拷不全、写不进或读回的值类型不对，只记 `WARN`，不让整次安装失败。日志写出对象（键或文件路径）、字段（值名、源路径、SHA256）与取值；同一个原因只写第一次，第 5 步结尾汇总成一行 `WARN: opencl khronos: …`，见 `tools/install-gpu.ps1`。
- 卸载时删除失败也按原因聚合：同一原因只写第一次、之后只计数，总结行写各原因的条数，见 `tools/uninstall-gpu.ps1`。
- 装 wddm 变体与卸载都删这两把值与 `C:\rock5t\gpu\opencl\`。wddm 的 OpenCL 由 INF 在 `%13%` 注册，同一个 DLL 出现在两个路径上会被加载器算成两个平台，见 `tools/install-gpu.ps1` 与 `tools/uninstall-gpu.ps1`。
- 卸载不清整把键：两个视图的 `Khronos\OpenCL\Vendors` 逐值判，值名的文件名匹配 `^RusticlOpenCL(_x86)?\.dll$`、路径在 `<GpuRoot>` 下、`C:\rock5t\` 下或驱动库的 `rk3588` 包目录下才删；删完值为空的 `Vendors`、`Khronos\OpenCL`、`Khronos` 一并删，别的厂商的值与子键留着并在汇总行写原因。清单外的同类条目在残留报告里写 `FOREIGN` 一行。

键名、值名与四件的文件名单由纯函数 `Get-OpenClKhronosPlan` 计算，值的判定由 `Get-OpenClKhronosProblem` 做，两个函数都不读注册表。离线脚本单测用 AST 取出这两个函数，把"值不在、`REG_SZ`、`REG_MULTI_SZ`、`Unknown` 与 `None` 两个未定成员、`REG_DWORD` 0、`REG_DWORD` 1"七种输入直接传给它们。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/opencl/build-icd-loader.ps1` | 从加载器源码编三个架构的 `OpenCL.dll` 与 `OpenCL.lib`，只给测试程序链接与电脑自测用；用法、产物目录与核对项见 [reference.md](reference.md) |
| `tools/install-gpu.ps1` | 第 4c 段：只计算变体拷四件、写两把 Khronos 全局键；wddm 与 KMDF 变体删这两把键与目录 |
| `tools/uninstall-gpu.ps1` | 卸载时按"文件名 + 路径"逐值删两个视图的 Khronos 值、为空的 `Khronos\OpenCL` 与 `C:\rock5t\gpu\opencl\`，清单外的条目只写进残留报告 |

脚本编的加载器源码是 Khronos 的 `OpenCL-ICD-Loader`，标签 `v2026.05.29`，许可 Apache-2.0。许可原文、源码包的大小与 SHA256 见 [reference.md](reference.md) 的"源码与许可"一节。

驱动包与 INF 里没有加载器相关文件。注册值写进 `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`，与 `VulkanDriverName` 同一段。

## 测试

### 主机自测

编三份加载器、核对产物，再让自编的 x64 加载器带一份 ICD 运行 `clprobe -loader`：

```
pwsh -NoProfile -File tools\opencl\build-icd-loader.ps1 -LoaderSrc <加载器源码> -HeadersSrc <头文件源码> -IcdDll <x64 的 rusticl DLL> -Clprobe mesa\tests\out\x64\clprobe.exe
```

结果：末行是 `OPENCL-LOADER: OK <产物目录>`，退出码 0；中间有 `RESULT pass=6 fail=0 exit=0`，平台列表的第一项是 `rusticl`。核对项、产物目录与输出原文见 [reference.md](reference.md)。

`clprobe` 除 `-icd <DLL 路径>` 与 `-loader` 外还有两个筛选项：`-platform <子串>` 只用名称含该子串的平台，`-device <子串>` 在选中的平台里只用名称含该子串的设备，子串按 ASCII 大小写不敏感比较。没有匹配时程序列出全部平台名或设备名，写 `reason=no_match` 与筛选的值：`-platform` 没有匹配判失败，退出码非 0；`-device` 没有匹配时这一项与其后各项记 `SKIP`，没有别的失败时退出码 0。这两个选项用来在多个平台或同名设备之间按名称选一个，例如选中兼容包的 OpenCLOn12 平台或本项目的适配器。

两个选项都不给时，输出与没有它们时逐字相同，`luid` 一行也不打。给了任一个时另有两处读数：报 `cl_khr_device_uuid` 的设备多打一行 `luid`（`CL_DEVICE_LUID_KHR` 的高 32 位与低 32 位、`CL_DEVICE_LUID_VALID_KHR`），`context` 一行在 `platform[<平台下标>]` 之后写 `device[<设备下标>]`，即 `-device` 实际选中的那个设备。名称子串区分不了同名的设备（本项目的虚拟显示器与本 GPU 同名），这两处读数用来核对选中的是哪一个。

### 开发板测试

板上判三件事：

- 装包不改动系统自带的两份加载器。
- GPU 软件键的两个值都指向 `%13%` 里存在的文件。
- 加载器只列出一个 rusticl 平台。

只计算变体另判两把 Khronos 键与 `C:\rock5t\gpu\opencl\` 的四件。步骤、预期结果与验证记录见 [testing.md](testing.md)。回归的 OpenCL 轮也判这几项，步骤归[回归套件](../../../testing/board/regression/README.md)（`TST-BRD-REG`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）、[驱动包](../../../install/package/README.md)（`INS-PKG`）
被依赖：[OpenCL 功能与互操作](../../opencl-features/README.md)（`CMP-FEAT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：用哪份加载器、加载器读哪个值名与接受哪种值类型、只计算变体的全局键在哪、设计选择。
- [reference.md](reference.md)：编加载器的脚本用法、产物目录、脚本核对的项，以及自编产物与板上系统加载器的差别。
- [testing.md](testing.md)：单测与主机自测的覆盖范围、板上的编号步骤、预期结果与验证记录。
