---
id: CMP-RCL-TGT
title: 目标库与导出
paths:
  - mesa:src/gallium/targets/rusticl/meson.build
  - mesa:src/gallium/targets/rusticl/rusticl.def
  - mesa:src/gallium/targets/rusticl/RusticlOpenCL.rc.in
  - mesa:src/gallium/targets/rusticl/rusticl.sym
  - mesa:src/gallium/targets/rusticl/rusticl.icd.in
---
# 目标库与导出

Windows 上 rusticl 的最终产物是一个 ICD，文件名 `RusticlOpenCL.dll`。本模块决定这个 DLL 的外形。

## 职责

- 负责：DLL 的导出表里有哪几个名字、含什么版本资源、文件名含不含版本后缀、要不要另附 ICD 清单。
- 不负责：函数体。目标的源文件 `rusticl_target.c` 只有两个 include，DLL 的内容来自 `link_whole` 进来的 Rust 静态库。
- 不负责：设备从哪来、屏怎么建，归[设备探测](../device-probe/README.md)（CMP-RCL-PROBE）；每组线程数与共享内存，归[panfrost 计算能力](../panfrost-caps/README.md)（CMP-RCL-PCAPS）。
- 不负责：`dlfcn`、mmap、dmabuf 的取舍，归[POSIX 收口](../posix/README.md)（CMP-RCL-POSIX）。
- 不负责：这个 DLL 怎么注册进系统（`HKLM\SOFTWARE\Khronos\OpenCL\Vendors`），归[ICD 注册](../../opencl-reg/icd/README.md)（CMP-REG-ICD）。
- 不负责：两档的 meson 参数、工具链与产物拷贝，归[构建档](../../opencl-build/profile/README.md)（CMP-BLD-PROF）。
- 不负责：本模块不改 OpenCL 语义，也不改 Linux 那条路径的产物形状：非 Windows 的 target 保持上游写法。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/targets/rusticl/meson.build` | 按平台各一份 `shared_library` target；Windows 分支管导出表、版本资源与文件名 |
| `src/gallium/targets/rusticl/rusticl.def` | Windows 的导出表，三个名字 |
| `src/gallium/targets/rusticl/RusticlOpenCL.rc.in` | 版本资源模板，版本由 meson 填 |
| `src/gallium/targets/rusticl/rusticl.sym` | 其它平台的版本脚本，导出的同样是那三个名字 |
| `src/gallium/targets/rusticl/rusticl.icd.in` | 其它平台的 ICD 清单模板，Windows 不用 |

两档只差 `objects`、`vs_module_defs`、`version` 三项，而 meson 的关键字参数不能按条件拼接，因此 target 写了两份，公共部分先计算为变量。Windows 那份在 `host_machine.system() == 'windows'` 下。

## 32 位的调用约定

驱动包里的 x86 实体是 32 位目标。32 位 Windows 上 `CL_API_CALL` 与 `CL_CALLBACK` 是 `__stdcall`，64 位上为空 `[参考: include/CL/cl_platform.h:30-31]`。rusticl 原来把入口全写成 `extern "C"`，在 32 位目标上编不过：bindgen 生成的 `cl_icd_dispatch` 元素与各个 `cl*_fn` 类型都是 stdcall，入口函数赋给它们时类型对不上。

改法是把入口与回调的 ABI 写成 `extern "system"`。Rust 在 32 位 Windows 上把它编成 stdcall，在 64 位与其它系统上等于 `extern "C"`，因此 Linux 与 64 位两档的产物与行为不变。

| 位置 | 内容 |
|---|---|
| `src/gallium/frontends/rusticl/proc/lib.rs` | `cl_entrypoint` 与 `cl_info_entrypoint` 两个属性宏生成的入口，三处 `extern "system"` |
| `src/gallium/frontends/rusticl/api/types.rs` | `cl_callback!` 生成的回调类型别名 |
| `src/gallium/frontends/rusticl/api/icd.rs` | 手写的 `clGetPlatformInfo`、`clIcdGetPlatformIDsKHR`、`clGetExtensionFunctionAddress`，以及填进分派表的 `clLinkProgram`、`clSVMAlloc`、`clSVMFree`、`clGetExtensionFunctionAddressForPlatform`、`clGetKernelSubGroupInfo`、`clIcdGetFunctionAddressForPlatformKHR` |

回调类型的来源是应用传给 `clCreateContext`、`clSetEventCallback`、`clBuildProgram`、`clEnqueueSVMFree` 等入口的函数指针：它们由 `CL_CALLBACK` 声明，32 位上是 stdcall，因此这两类一起改。

分派表的条目在编译期核对签名。bindgen 按 `--override-abi` 把函数指针类型生成为 `extern "system"`（`src/gallium/frontends/rusticl/meson.build`）；EGL 与 GL 互操作的 `PFN*`、`__egl*` 类型不在其列，保持 bindgen 按头文件生成的调用约定：其中 6 个 `PFNMESAGLINTEROP*` 与 `__eglMustCastToProperFunctionPointerType` 在 32 位 Windows 上是 cdecl，`PFNEGLGETPROCADDRESSPROC` 由 `EGLAPIENTRY` 声明，是 stdcall。头文件以后若新增不以 `PFN`、`__e` 开头的 cdecl 函数指针类型，它在 32 位 Windows 上会被改成 stdcall，需要扩展排除的正则。分派表由宏 `cl_dispatch!` 填入（`src/gallium/frontends/rusticl/api/icd.rs`），表项直接写 `Some(入口)`，不做指针转换。入口的调用约定、参数或返回类型与分派表元素的类型不符时编译失败。

导出表不受影响：三个导出名本来就在 `rusticl.def` 里写死，`extern "system"` 只改调用约定，不改名字。x86 实体的 `dumpbin /exports` 列出的是不带修饰的三个名字；看到 `_clGetPlatformInfo@20` 这类名字表示 stdcall 的修饰名进了导出表，加载器与 `clprobe` 就按名字取不到入口。

调用约定改完还差一处才能链出 32 位的 DLL：x86 的 lld-link 见到工程级链接参数 `/dynamicbase` 就默认打开 `/safeseh`，而 rustc 打进 `librusticl.a` 的 raw-dylib 导入成员没有 SEH 记录，链接报 `lld-link: error: /safeseh: bcryptprimitives.dll is not compatible with SEH`。因此 target 在 `host_machine.cpu_family() == 'x86'` 且链接器是 MSVC 语法时给 `link_args` 加 `/safeseh:no`。这些成员只是导入描述，不含代码；关掉它只是不写安全异常处理表，异常仍按 SEH 展开。理由与取值的细节见[构建档 › 链接器与资源编译器](../../opencl-build/profile/design.md)（`CMP-BLD-PROF`）。

改动只在调用约定与 32 位编译所需：没有为 Windows 删上游功能，也没有改 Linux 那条路径的产物形状。x86 实体的构建档与核对项见 [x64 与 x86](../../opencl-reg/multi-arch/README.md)（`CMP-REG-ARCH`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：导出表、版本资源、文件名、ICD 清单的处理与理由，两档导出表的差异，设计选择与依赖原因。
- [testing.md](testing.md)：怎么核对导出表、版本资源与整链运行。
