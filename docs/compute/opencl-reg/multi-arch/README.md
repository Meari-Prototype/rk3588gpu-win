---
id: CMP-REG-ARCH
title: x64 与 x86
paths:
  - mesa/build-opencl.ps1
  - mesa/cross/opencl-rust-x64.ini
  - mesa/cross/opencl-rust-x86.txt
  - umdfwd/clshim.c
  - umdfwd/shimcore.h
  - umdfwd/build-umdfwd.ps1
  - mesa:src/gallium/targets/rusticl/meson.build
  - mesa/tests/build-tests.ps1
---
# x64 与 x86

让 x64 与 x86 进程也能加载 OpenCL 驱动：x64 进程经 ARM64X 转发 DLL，x86 进程要另编 x86 版 rusticl。

## 职责

- 负责：x64 模拟进程的加载形态。加载器读 `OpenCLDriverName`，ICD 要做成 ARM64X 转发 DLL。
- 负责：x86 进程的加载形态。加载器在 WOW64 下读 `OpenCLDriverNameWow`，要另编 x86 版 rusticl。
- 不负责：转发 DLL 的生成脚本与两个视图的核对，归 [转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`）。
- 不负责：注册值写进哪个 INF，归 [ICD 注册](../icd/README.md)（`CMP-REG-ICD`）。
- 依赖：`CMP-RCL`。x64 与 x86 的实体都由它的产物派生。
- 依赖：`D3D-LOAD-FWD`。ARM64X 转发 DLL 的做法与核对脚本在那一模块，本模块沿用同一种做法。

## x64 实体从哪一档来

驱动包里的 x64 实体出自 mesa 的 x64 板用档，即 `mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost`。产物在 `mesa\out\<yyyyMMdd-HHmmss>-opencl\x64-panfrost\RusticlOpenCL.dll`，同目录的 `source.txt` 记源码提交、架构与 gallium 驱动（`gallium panfrost`）。

| 核对项 | 取值 |
|---|---|
| 机器类型 | 8664 |
| 导出 | 正好 3 个：`clGetExtensionFunctionAddress`、`clGetPlatformInfo`、`clIcdGetPlatformIDsKHR`，与 ARM64 实体同名同序 |
| 依赖 | 只有系统 DLL 与 `api-ms-win-*` |

这一档不带 llvmpipe。原因有两层，都在产物上看得见：

1. 带 llvmpipe 的 x64 档会多出两个导出 `__jit_debug_descriptor`、`__jit_debug_register_code`。它们来自 LLVM 的 `LLVMOrcTargetProcess.lib`，链接脚本（`.def`）压不住，因此带 llvmpipe 的档导出 5 个。
2. 垫片要求垫片与两份实体的导出名逐条相同，多两个就核对不过。因此 x64 实体必须只编 panfrost。

OpenCL 包脚本不靠导出个数判这一点：它读实体旁的 `source.txt`，`gallium` 一行不是 `panfrost` 就停（见 [打包](../package/README.md)）。带 llvmpipe 的档若因 LLVM 版本变化不再多出那两个导出，按导出就拦不住，而它没有 WDDM 后端，在开发板上一台设备也报不出来。

带 llvmpipe 的 x64 档（`-Gallium llvmpipe`，缺省）留着给电脑上自测用，它不进驱动包。电脑上没有本驱动的适配器，x64-panfrost 档的 `clprobe` 只核对到 `load` 与 `platforms` 两步：`devices` 一步会 FAIL，属预期。`clprobe` 有 FAIL 步骤时退出码为 1，因此这一次的进程退出码是 1，进程未崩溃。

两个 x64 档共用同一份机器文件（`cross\win-x64-clangcl.ini` 叠加 `cross\opencl-rust-x64.ini`），只差 meson 的驱动参数。参数取值见 [构建档](../../opencl-build/profile/README.md)（`CMP-BLD-PROF`）。

## x86 实体从哪一档来

驱动包里的 x86 实体出自 mesa 的 x86 档，即 `mesa\build-opencl.ps1 -Arch x86`。这一档交叉编译到 32 位（`vcvarsall x64_x86`，`cross/i686-clangcl.txt` 叠加 `cross/opencl-rust-x86.txt`，再加构建机的 `cross/build-x64-clangcl.txt`），gallium 驱动是 panfrost，与 arm64 档同一组 meson 参数。产物在 `mesa\out\<yyyyMMdd-HHmmss>-opencl\x86\RusticlOpenCL.dll`，同目录的 `source.txt` 里 `arch` 行是 `x86`。

| 核对项 | 取值 |
|---|---|
| 机器类型 | 14C |
| 导出 | 正好 3 个：`clGetExtensionFunctionAddress`、`clGetPlatformInfo`、`clIcdGetPlatformIDsKHR`，与 ARM64、x64 实体同名同序 |
| 依赖 | 只有系统 DLL 与 `api-ms-win-*` |

x86 实体不经 ARM64X 垫片：32 位进程用 SysWOW64 里那份 x86 `OpenCL.dll`，它按 GPU 软件键的 `OpenCLDriverNameWow` 直接装 `RusticlOpenCL_x86.dll`，没有 ARM64EC 视图要转发。

## 32 位的调用约定

32 位 Windows 上 `CL_API_CALL` 与 `CL_CALLBACK` 是 `__stdcall` `[参考: include/CL/cl_platform.h:30-31]`，而 64 位上是空的。因此 x86 实体的入口必须按 stdcall 发布，否则第一次经分派表调用就会破坏栈，进程崩溃或返回乱码。

rusticl 的入口改按 `extern "system"` 写：`src/gallium/frontends/rusticl/proc/lib.rs` 生成入口的三处、`api/types.rs` 的回调类型宏、`api/icd.rs` 里手写的入口与分派表元素。Rust 在 32 位 Windows 上把 `system` 编成 stdcall，在其它目标上与 `extern "C"` 相同，因此 Linux 与 64 位两档的行为不变（设计取舍见 [目标库与导出 › 32 位的调用约定](../../rusticl-win/target/README.md#32%20位的调用约定)）。

导出名不带修饰：`dumpbin /exports` 看到的名字就是 `clGetPlatformInfo` 这类 C 名字，`_clGetPlatformInfo@20` 表示链接器把 stdcall 的修饰名写进了导出表，这样加载器和 `clprobe` 都按名字取不到入口。

调用约定以机器码为准：用 `llvm-objdump -d` 反汇编 x86 实体的 `clGetPlatformInfo`，末尾是 `retl $0x14`，即被调用方弹出 5 个参数共 20 字节。

电脑上核对 x86 这条链要用 32 位的探针：`mesa\tests\build-tests.ps1 -Arch x86` 现在也编 `clprobe`，产物是 `mesa\tests\out\x86\clprobe.exe`。电脑上没有本驱动的适配器，`-icd <x86 实体>` 只核对到 `load` 与 `platforms` 两步。

## 垫片与三份实体的命名、谁装谁

驱动包的 `wddm\` 里放四件：注册名 `RusticlOpenCL.dll` 是 ARM64X 垫片，同一目录另有 `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` 三份实体。

| 文件 | 是什么 | 机器类型 |
|---|---|---|
| `RusticlOpenCL.dll` | 垫片。两个视图各装自己那份实体 | ARM64X：原生视图 ARM64，ARM64EC 视图 x64 |
| `RusticlOpenCL_arm64.dll` | ARM64 实体 | AA64 |
| `RusticlOpenCL_x64.dll` | x64 实体 | 8664 |
| `RusticlOpenCL_x86.dll` | x86 实体 | 14C |

命名规则：注册名不带后缀，三份实体在注册名后加 `_<架构>`。加载器与 INF 只看得见注册名，架构差异由垫片吸收。x86 是例外，加载器按带后缀的实体名装载它。

谁装谁：

| 进程 | 加载器 | 装的第一件 | 再由它装的第二件 |
|---|---|---|---|
| 原生 ARM64 | System32 的 ARM64X `OpenCL.dll` | 垫片的原生视图 | `RusticlOpenCL_arm64.dll` |
| x64 模拟 | 同一个 `OpenCL.dll` 的 ARM64EC 视图 | 垫片的 ARM64EC 视图 | `RusticlOpenCL_x64.dll` |
| 32 位 x86 | SysWOW64 的 x86 `OpenCL.dll` | `RusticlOpenCL_x86.dll`，不经垫片 | 无 |

- 前两类进程读 GPU 软件键的 `OpenCLDriverName`，32 位进程读 `OpenCLDriverNameWow`。加载器只在非 64 位编译里定义后者 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:48-52]`。
- 垫片按自己所在目录取全路径装载实体，因此四件必须在同一个目录，即 INF 装出的 `%13%`，见 `umdfwd/shimcore.h`。
- 两个视图各自固定一个实体名：原生视图 `RusticlOpenCL_arm64.dll`，ARM64EC 视图 `RusticlOpenCL_x64.dll`，见 `umdfwd/shimcore.h`。实体在第一次调用时才装，装载不在 `DllMain` 里做。
- 垫片的导出与实体逐条相同，都是 3 个：`clGetPlatformInfo`、`clGetExtensionFunctionAddress`、`clIcdGetPlatformIDsKHR`，见 `umdfwd/clshim.c`。
- 实体缺失时垫片按 CL 的失败值返回：`clGetExtensionFunctionAddress` 回 NULL，`clGetPlatformInfo` 回 `CL_INVALID_PLATFORM`（-32），`clIcdGetPlatformIDsKHR` 回 `CL_PLATFORM_NOT_FOUND_KHR`（-1001），见 `umdfwd/clshim.c` 与 `[SDK: include/CL/cl.h:204、include/CL/cl_ext.h:890]`。加载器读到这三个值就把本 ICD 当作没有平台而跳过，不会报错 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/icd.c:110-138]`。
- 垫片的跟踪行：实体装载失败时，垫片向调试器（`OutputDebugStringA`）、进程的标准错误与 `C:\rock5t\tmp\vkshim-trace.log`（目录不在时跳过）各写一行 `RKSHIM RusticlOpenCL view <视图>: <步骤> failed for <实体全路径>, GetLastError <错误码>`（标准错误与日志文件里这一行前面另有 `RKSHIM TRACE pid=<进程号> `），每个原因在每个进程里至多写一次。装载成功的一行 `RKSHIM TRACE pid=<进程号> entity-load ok path=<实体全路径>` 只在环境变量 `RKSHIM_TRACE` 存在时写出（取值不论），写到同样的标准错误与日志文件。缺省不写成功行的原因：垫片装进每个使用 OpenCL 的进程，一致性测试每个用例一个进程，无条件写会让每个进程的标准错误多一行、日志文件逐进程增长且不限大小。见 `umdfwd/clshim.c` 与 `umdfwd/shimcore.h` 的 `rk_trace_entity_loaded`。
- 32 位进程不经垫片：ARM64X 映像装不进 32 位进程。装载路径见本文的“x86 实体从哪一档来”一节。
- 电脑上只能核对 x64 那一侧：ARM64X 文件在 x64 主机上报 193 装不进，电脑演练用同一份 `clshim.c` 编出的纯 x64 垫片。垫片的 ARM64 视图留到开发板上核对。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `mesa/build-opencl.ps1` | `-Arch x64 -Gallium panfrost` 编 x64 实体；`-Arch x86` 编 x86 实体 |
| `mesa/cross/opencl-rust-x64.ini`、`mesa/cross/opencl-rust-x86.txt` | 两份叠加的交叉文件：rustc 目标、`lld-link`、`llvm-rc`、`install\x86` 的 pkgconfig |
| `umdfwd/clshim.c` | 垫片的 3 个导出，以及实体缺失时回给加载器的失败值 |
| `umdfwd/shimcore.h` | 两个视图各装哪份实体；按垫片所在目录取实体的全路径 |
| `umdfwd/build-umdfwd.ps1` | `-Kind cl` 现编垫片，并核对两个视图与导出 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/rusticl/` | 入口与回调类型按 `extern "system"`：`proc/lib.rs`、`api/types.rs`、`api/icd.rs` |
| `mesa/src/mesa-26.0.8/src/gallium/targets/rusticl/meson.build` | x86 目标加 `/safeseh:no`，原因见 [构建档](../../opencl-build/profile/design.md#链接器与资源编译器)（`CMP-BLD-PROF`） |
| `mesa/tests/build-tests.ps1` | x86 白名单加 `clprobe`，编出 `mesa\tests\out\x86\clprobe.exe` |

## 测试

- 电脑上核三份实体的机器类型与导出面，由 OpenCL 包脚本核对。
- 垫片的两个视图由 `umdfwd\build-umdfwd.ps1 -Kind cl` 核对。
- x86 的探针由 `mesa\tests\build-tests.ps1 -Arch x86` 编出。
- 板上让三个架构的探针各运行一次 `-loader`，判平台数与模块行。步骤与验证记录见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）、[驱动包](../../../install/package/README.md)（`INS-PKG`）
被依赖：[OpenCL 功能与互操作](../../opencl-features/README.md)（`CMP-FEAT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：为什么用垫片、实体何时装载、命名与 32 位调用约定的取舍。
- [testing.md](testing.md)：三个架构的板上步骤、预期结果与验证记录。
