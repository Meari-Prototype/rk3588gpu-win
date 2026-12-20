# x64 与 x86 的设计

- 文档号：`CMP-REG-ARCH`。

本文件写三类进程各装哪一份实体、为什么用 ARM64X 垫片、x64 实体为什么只编 panfrost，以及 32 位入口的调用约定。装载判据与验证记录见 [testing.md](testing.md)。

## 概述

驱动包放四件：注册名 `RusticlOpenCL.dll` 是 ARM64X 垫片，同一目录另有 `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` 三份实体。

加载器按进程位宽读注册值：64 位进程读 `OpenCLDriverName`，装入的就是垫片；32 位进程读 `OpenCLDriverNameWow`，装入的是 x86 实体。加载器只看得见注册名，架构差异由垫片吸收。垫片在第一次调用时才装载实体，按自己所在目录取全路径。

## 为什么用垫片，不用纯转发导出

纯转发导出（PE forwarder）的目标 DLL 由 Windows 加载器按进程缺省搜索路径解析，驱动库目录（INF 装出的 `%13%`）不在其中。开发板实测：系统加载器与 opengl32 以装载标志 0 取转发导出时报 127；换 0x8 或 0x1100 能取到。两个调用方都用 0，转发这条路走不通。

因此垫片自己装载实体：按垫片所在目录拼出实体全路径，用 `LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH)` 装入，再按完整原型转调。实现见 `umdfwd/shimcore.h` 与 `umdfwd/clshim.c`。

同一份源码编两次（ARM64 与 ARM64EC）后链接成 ARM64X，两个视图各自烧死自己的实体名，由编译期的 `_M_ARM64`、`_M_ARM64EC` 区分。ARM64EC 视图调 x64 实体是经函数指针的间接调用，编译器按原型生成出口转换（`__os_arm64x_dispatch_*`）。因此每个导出的原型必须写全，不能用无原型的汇编跳转。

## 实体在第一次调用时装载

垫片按 `/NOENTRY` 装载，没有 `DllMain`：`DllMain` 里持有加载器锁，不能在那里调 `LoadLibrary`。三个导出的入口先经 `InitOnceExecuteOnce` 装载一次实体、取三个入口的地址，只试一次；之后再调都直接用缓存下来的函数指针。

实体装载失败或某个入口取不到时，三个导出回 CL 的失败值：`clGetExtensionFunctionAddress` 回 NULL，`clGetPlatformInfo` 回 `CL_INVALID_PLATFORM`（-32），`clIcdGetPlatformIDsKHR` 回 `CL_PLATFORM_NOT_FOUND_KHR`（-1001）。加载器读到这三个值就把本 ICD 当作没有平台而跳过，不报错。

## 三份实体为什么这样命名

注册名不带架构后缀，三份实体在注册名后加 `_<架构>`。这样加载器与 INF 只写一个名字，加一档架构不改注册值；实体的名字由垫片自己按视图选，不经过注册表。

x86 是例外：32 位进程装不进 ARM64X 映像，用 `SysWOW64` 那份 x86 加载器，它按带后缀的 `RusticlOpenCL_x86.dll` 直接装载，没有 ECM 视图要转发，因此也不经垫片。

四件必须同目录：垫片按自己所在目录找实体，装到不同目录就找不到。

## 32 位的调用约定

32 位 Windows 上 `CL_API_CALL` 是 `__stdcall` `[SDK: include/CL/cl_platform.h:30-31]`，64 位上是空的。x86 实体的入口必须按 stdcall 发布；按 cdecl 发布时第一次经分派表调用就会破坏栈，进程崩溃或返回乱码。

rusticl 的入口改按 `extern "system"` 写：`src/gallium/frontends/rusticl/proc/lib.rs` 生成入口的三处、`api/types.rs` 的回调类型宏、`api/icd.rs` 里手写的入口与分派表元素。Rust 在 32 位 Windows 上把 `system` 编成 stdcall，在其它目标上与 `extern "C"` 相同，因此 Linux 与 64 位两档的行为不变，做法见 [目标库与导出 › 32 位的调用约定](../../rusticl-win/target/README.md#32%20位的调用约定)。

导出名不带修饰：`dumpbin /exports` 里就是 `clGetPlatformInfo` 这类 C 名字。`dumpbin` 在等号后附的内部符号名不带 `@N`，不能据此判调用约定；调用约定以机器码为准，反汇编 x86 实体的 `clGetPlatformInfo`，末尾是 `retl $0x14`，即被调用方弹出 5 个参数共 20 字节。

## x64 实体为什么只编 panfrost

x64 实体出自 `mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost`。带 llvmpipe 的 x64 档（`-Gallium llvmpipe`，缺省）留着给电脑上自测用，不进驱动包，原因有两层：

1. 带 llvmpipe 的档多出 `__jit_debug_descriptor`、`__jit_debug_register_code` 两个导出。它们来自 LLVM 的 `LLVMOrcTargetProcess.lib`，链接脚本压不住，那一档导出 5 个。
2. 垫片要求自己与实体的导出名逐条相同，多两个就核对不过。

电脑上没有本驱动的适配器，x64-panfrost 档的探针只核到 `load` 与 `platforms` 两步：`devices` 一步 FAIL，属预期，进程不崩溃。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 注册名用 ARM64X 垫片，不用纯转发导出 | 加载器以装载标志 0 取转发导出时报 127，`%13%` 不在缺省搜索路径里 | 纯转发导出 | 开发板实测；见 `umdfwd/shimcore.h` |
| 实体在第一次调用时装载 | `DllMain` 里持有加载器锁，不能调 `LoadLibrary` | 在 `DllMain` 里装载 | 见 `umdfwd/shimcore.h` |
| 注册值只写注册名，架构由垫片吸收 | 加载器与 INF 只写一个名字，加一档架构不改注册值 | 每档各写一个注册值 | 见 [ICD 注册](../icd/README.md) |
| x86 单独一份实体，不经垫片 | 32 位进程装不进 ARM64X 映像 | 让 x86 进程也用垫片 | 见 `umdfwd/shimcore.h` |
| 入口按 `extern "system"` 写 | 32 位 Windows 上 `CL_API_CALL` 是 `__stdcall`，按 cdecl 发布会破坏栈 | 只按 `extern "C"` 写 | `[SDK: include/CL/cl_platform.h:30-31]`；反汇编实测 `retl $0x14` |
| x64 实体只编 panfrost | 带 llvmpipe 的档多两个 LLVM 的 JIT 导出，垫片核对不过 | 收带 llvmpipe 的 x64 档 | 见 `mesa/package-opencl.ps1` 的导出核对 |
