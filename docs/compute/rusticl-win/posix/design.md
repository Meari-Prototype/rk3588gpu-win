# POSIX 收口的设计

- 文档号：`CMP-RCL-POSIX`。

本文件写 Windows 上关掉哪些 POSIX 设施及理由、关掉后设备侧要跟着改的结论、构建期接线、CLC 归属与绑定里的类型差。

## 概述

rusticl 的 Rust 代码假定一批 POSIX 设施存在。Windows 上没有这些设施，本模块按设施逐项处理：能换成语义成立的 Windows 做法就换，不能换的整条路径关掉、返回一个明确的 OpenCL 错误码，并让设备能力与错误码保持一致。

## 关了哪些

| 设施 | Windows 上怎么做 | 为什么 |
|---|---|---|
| `dlopen`/`dlsym` | `XPlatManager::egl_get_proc_addr`（`core/gl.rs`）直接返回 `None` | Windows 上没有 libEGL/libGLX 可以 `dlopen`；头替身只提供声明，没有实现 |
| GL 共享（`cl_khr_gl_sharing`） | 经 mesa WGL 的 GL 互操作接口提供，开关 `gl` | 导出的对象走 `mesa_glinterop_export_out.win32_handle`（NT 句柄），不需要 dmabuf fd；三个 `wglMesaGLInterop*` 入口与两个 GL 同步函数从 `opengl32.dll` 取。入口与判定见 `rusticl_wgl.c`、`rusticl_wgl.h`，做法见 [OpenGL 共享](../../opencl-features/gl-sharing/README.md)（`CMP-FEAT-GLSH`） |
| `close(fd)` | 不调用 | 栅栏在 Windows 上以 HANDLE 传递，rusticl 这条流程不导出 fd（见 `mesa/pipe/fence.rs`） |
| dmabuf 资源导入 | `PipeScreen::resource_import_dmabuf`（`mesa/pipe/screen.rs`）恒返回 `None`，由调用方按"不支持"报告 | 没有 fd；winsys_handle 里放的是 HANDLE |
| 系统级 SVM（`clSVMAlloc` 那条 `mmap` 固定地址路径） | 返回 `CL_INVALID_OPERATION`；设备能力也不报告 SVM。`alloc_svm_ptr`（`core/context.rs`）在 Windows 只留这一句，linux/freebsd 那份按 `cfg` 另编 | Windows 没有"固定地址、失败不覆盖"的映射语义，winshim 的 `mmap` 只有声明 |
| `munmap` | 不引用 | `SVMAlloc::drop` 里的 VMA 在 Windows 上恒为 `None`，留着引用只会在链接期变成未定义符号（见 `core/context.rs`） |

头替身在 `mesa/winshim/include/dlfcn.h`，只声明不实现，供 bindgen 解析 `rusticl_libc_bindings.h` 里的 `<dlfcn.h>`；各名称的取值见 [README.md](README.md) 的 dlfcn 头替身一节。

## 关掉之后的设备侧结论

关掉这些设施之后，设备属性与扩展串要跟着说一致的话，否则应用会先按扩展去用、再获得错误：

- GL 共享：`is_gl_sharing_supported()`（`core/device.rs`）在 Windows 上要求开关 `gl`、设备有 UUID、屏能按句柄导入、不是软件设备；四条都满足时 `cl_khr_gl_sharing` 才进扩展串。
- SVM：`svm_supported()`（`core/device.rs`）在非 Linux/FreeBSD 上直接返回 `false`，SVM 能力位不报告。

## 构建期接线

前四行在 `src/gallium/frontends/rusticl/meson.build`。其中 `include_directories`、`_libmesa_rust_gen_deps`、`_rusticl_test_link_args` 三行按 `host_machine.system()` 分支，Linux 上保持上游写法；`_librusticl_deps` 两平台都是空列表，不设分支。最后一行在根 `meson.build`。

| 改动 | 做什么 | 为什么 |
|---|---|---|
| `_rusticl_c_inc_dir` | Windows 上取 `include_directories('.')`；Linux 上取 `include_directories(fs.relative_to(project_build_root(), current_source_dir()))`，即上游写法 | `rusticl_c` 要 include 源目录：`rusticl_mesa_bindings.c` 在构建目录里 include 源目录的同名头。上游那式在 Windows 上计算的路径指向本目录之外，meson 报告 `include_directories sandbox violation!`；meson 只报告警告，构建继续，改成 `include_directories('.')` 后警告消失 |
| `_libmesa_rust_gen_deps` | Windows 上 `libmesa_rust_gen` 不包含 `idep_mesaclc` | `libgallium` 与 `idep_mesaclc` 都包含 `dep_llvm`，meson 把两边的 external deps 拼接时不查重，rustc 1.95 对重复的 `-lstatic:-bundle=` 直接报告错误 |
| `_librusticl_deps` | Windows 上保持空，`librusticl` 不包含 `idep_mesaclc` | 当 `libgallium` 与 `idep_mesaclc` 都包含 `dep_llvm` 时，rustc 对重复的 `-lstatic:-bundle=` 报告错误。CLC 的外部库已经经 `libmesa_rust` → `libmesa_rust_gen` → `libgallium` 到 rustc，因此再加一条就是重复的 `-l` |
| `_rusticl_test_link_args` | Windows 上为每个 `rust.test` 补 `-Clink-arg=/DEFAULTLIB:advapi32.lib` | LLVM 的 `LLVMSupport` 里 rpmalloc 要 advapi32 的 `OpenProcessToken`/`LookupPrivilegeValueW`/`AdjustTokenPrivileges`；依赖链里的 `-ladvapi32` 被 meson 拼成 `-Clink-arg=-ladvapi32`，lld-link 只接受 MSVC 库名，返回 `ignoring unknown argument` |
| 根 `meson.build` 的 `shim_dir` 与全局 `-I` | `shim_dir` 移出 `with_panthor_win` 单独取值；全局 `-I<shim>/include` 的条件从 `with_panthor_win` 扩到 `host_machine.system() == 'windows' and with_gallium_rusticl` | `rust.bindgen` 只从项目的 C 参数取 clang 参数，不含 `include_directories`；x64 档不开 panthor-win，`rusticl_libc_bindings.h` 就找不到替身 `<dlfcn.h>` |

CLC 归属（与目标库的约定）：`idep_mesaclc` 属于最终 DLL 目标，在 `src/gallium/targets/rusticl/meson.build` 的 `RusticlOpenCL` 里加；Rust 静态库 `librusticl` 不包含它，只记录 Rust 侧的链接。上游是靠 `libmesa_rust_gen` 的 `idep_mesaclc` 把 `libmesaclc` 的目标文件经 `link_whole : librusticl` 引入 DLL 的；Windows 上那条依赖必须去掉（否则重复 `-l`），因此 `clc_*`、`writeSpirv` 的 C 实现要在 DLL 目标里补。两处不能同时包含，也不能两处都不包含。

## 绑定里的类型差

bindgen 在 MSVC 目标上把 C 枚举的底层类型取成 `i32`（MSVC 枚举恒为 `int`），Itanium ABI 的 Linux 上取 `u32`。rusticl 的代码按 `u32` 用这些常量，于是在 Windows 上冒出一批类型不匹配的编译错误。做法是在常量和 `u32` 之间显式 `as`，Linux 上是空转换，`clippy::unnecessary_cast` 在 `rusticl/lib.rs` 与 `mesa/lib.rs` 里放行。

同一类差异还有两处：`cl_sampler_addressing_mode`/`cl_sampler_filter_mode` 的常量按自己的 `Type` 落一次型再匹配（`match addr as Type`），`pipe_swizzle`/`pipe_tex_wrap`/`pipe_tex_filter` 在 `set_*` 调用点转 `u32`。`clRetainSemaphoreKHR` 的类型名照生成结果写 `_fn`：bindgen 只为函数指针 typedef 生成 `_fn`，`cl_ext.h` 里的 `_t` 函数类型不生成别名（见 `api/icd.rs`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 关掉 dmabuf 导入与系统级 SVM，不造桩 | 当这些路径要 POSIX 设施（dmabuf fd、固定地址 `mmap`）而 Windows 没有对应物时，造一个空的桩会让链接期留下未定义符号、运行期行为不可预期。因此整条路径关掉、返回标准错误码，并让设备能力不报告对应扩展。 | 提供空实现：能力位与实际行为不一致，应用按扩展去用会获得错误结果。 | 见 `core/context.rs`、`mesa/pipe/screen.rs` |
| GL 共享经 WGL 的互操作接口提供，缺省关闭、`RUSTICL_FEATURES=gl` 打开 | Windows 上没有 EGL 与 GLX，但 mesa 的 `opengl32.dll` 经 `wglGetProcAddress` 给出三个 `wglMesaGLInterop*` 入口与两个 GL 同步函数；导出的是 NT 句柄（`mesa_glinterop_export_out.win32_handle`），不需要 dmabuf fd。取入口要求调用线程有当前 WGL 上下文；缺省关闭让不用 GL 的程序与电脑上的 llvmpipe 档不受影响。 | 临时建一个 WGL 上下文取入口：要像素格式与窗口，代价大于收益 `[推断]`；整块不提供：Windows 上的 GL 驱动就是本项目要共享的一方，关掉等于缺一个功能 | 见 `rusticl_wgl.c`、`core/gl.rs`、[OpenGL 共享](../../opencl-features/gl-sharing/README.md) |
| `_libmesa_rust_gen_deps` 与 `_librusticl_deps` 在 Windows 都不包含 `idep_mesaclc` | 当 `libgallium` 与 `idep_mesaclc` 都包含 `dep_llvm` 时，meson 拼接 external deps 不查重，rustc 1.95 对重复的 `-lstatic:-bundle=` 直接报告错误。因此两条链路只保留 `libgallium` 一条。 | 两处都包含：rustc 报告 `overriding linking modifiers from command line is not supported`。 | 见 `src/gallium/frontends/rusticl/meson.build` |
| bindgen 生成的枚举常量按 `i32` 使用时加 `as u32` | 当 MSVC 目标上 C 枚举底层类型是 `i32` 而代码按 `u32` 用时，会冒出一批类型不匹配的编译错误。因此在常量与 `u32` 之间显式转换，Linux 上是空转换，`clippy::unnecessary_cast` 放行。 | 改 bindgen 输出类型：生成结果由目标 ABI 决定，不好固定。 | [推断]（MSVC 枚举恒为 `int`） |

## 依赖的原因

- 本模块是其他三个已实现小模块的前提：`librusticl.a` 编不出来时，[目标库与导出](../target/README.md)（CMP-RCL-TGT）没有可链接的静态库，[设备探测](../device-probe/README.md)（CMP-RCL-PROBE）的 Rust 侧也编不过。因此目标库与设备探测在本模块完成之前无法单独验证。
- 构建两档要[构建档](../../opencl-build/profile/README.md)（CMP-BLD-PROF）准备的环境与[工具链](../../opencl-build/toolchain/README.md)（CMP-BLD-TOOL）提供的 bindgen、LLVM；bindgen 与 libclang 版本对不上时本模块的绑定生成就失败。
