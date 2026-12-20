---
id: CMP-RCL-POSIX
title: POSIX 收口
paths:
  - mesa/winshim/include/dlfcn.h
  - mesa:src/gallium/frontends/rusticl/meson.build
  - mesa:meson.build
  - mesa:src/gallium/frontends/rusticl/core/context.rs
  - mesa:src/gallium/frontends/rusticl/core/gl.rs
  - mesa:src/gallium/frontends/rusticl/rusticl_wgl.c
  - mesa:src/gallium/frontends/rusticl/mesa/pipe/fence.rs
  - mesa:src/gallium/frontends/rusticl/mesa/pipe/screen.rs
---
# POSIX 收口

rusticl 从 Linux 引入一批 POSIX 设施：`dlfcn` 取函数入口、`sys/mman` 的固定地址映射、fd 的 `close`、dmabuf 导入。本模块决定每一项在 Windows 上怎么落地。

## 职责

- 负责：把每一项 POSIX 设施换成语义成立的 Windows 做法，或整条路径关掉、返回一个明确的 OpenCL 错误码。不留"声明有、实现空"的桩，也不让关掉的代码在链接期留下未定义符号。
- 负责：关掉的设施要设备能力、错误码与绑定类型一起保持一致，否则应用按扩展去用会先获得错误结果；逐项做法见 [design.md](design.md)。
- 不负责：设备从哪来（WDDM 设备、LUID、pipe-loader 加载），归[设备探测](../device-probe/README.md)（CMP-RCL-PROBE）。
- 不负责：导出表、版本资源、DLL 链接，归[目标库与导出](../target/README.md)（CMP-RCL-TGT）。
- 不负责：本模块不改 OpenCL 语义，也不改 Linux 那条路径的行为。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/winshim/include/dlfcn.h` | `dlfcn` 头替身，只提供声明，供 bindgen 解析 |
| `src/gallium/frontends/rusticl/meson.build` | `_rusticl_c_inc_dir`、`_libmesa_rust_gen_deps`、`_librusticl_deps`、`_rusticl_test_link_args` 按平台分支 |
| `meson.build`（mesa 根） | `shim_dir` 与全局 `-I` 的条件 |
| `src/gallium/frontends/rusticl/core/context.rs` | `alloc_svm_ptr` 的 Windows 分支 |
| `src/gallium/frontends/rusticl/core/gl.rs` | `XPlatManager::egl_get_proc_addr` 在 Windows 返回 `None`；GL 共享改经 `rusticl_wgl.c` 取 `opengl32.dll` 的 WGL 互操作入口 |
| `src/gallium/frontends/rusticl/mesa/pipe/fence.rs` | 栅栏以 HANDLE 传递，不调 `close(fd)` |
| `src/gallium/frontends/rusticl/mesa/pipe/screen.rs` | `PipeScreen::resource_import_dmabuf` 恒返回 `None` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->

## 参考

### 错误码

| 错误码 | 什么时候出现 |
|---|---|
| `CL_INVALID_OPERATION` | `clSVMAlloc`/`clSVMAllocARM` 经过 `alloc_svm_ptr`（`core/context.rs`） |
| `CL_INVALID_GL_SHAREGROUP_REFERENCE_KHR` | 取 EGL 或 GLX 入口的路径、开关 `gl` 没开时带 `CL_GL_CONTEXT_KHR`、调用线程没有当前 WGL 上下文（`core/gl.rs`、`rusticl_wgl.c`） |

两个错误码都在"设备能力没报告这项"之后作为最后的处理：应用按扩展串判断就不会经过这条路径，经过也不会崩溃，只是获得标准错误码。

### dlfcn 头替身

`mesa/winshim/include/dlfcn.h` 声明：

| 名称 | 取值 |
|---|---|
| `dlopen`、`dlsym`、`dlclose`、`dlerror` | 只声明，无实现 |
| `RTLD_DEFAULT` | 空指针 |
| `RTLD_NEXT` | `(void *)-1` |

它存在的理由是 rusticl 的 libc 绑定头 `rusticl_libc_bindings.h` 要 include `<dlfcn.h>`，不 include 就过不了 bindgen。Windows 上调用这些函数的路径都在 [design.md](design.md) 里关掉。

## 测试

### 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `CMP-RCL-POSIX` | 关掉这些设施后本模块的判据是 rusticl 的 Rust 部分编出静态库 | 见下方主机自测的两档构建命令 |

`rusticl_test` 在 Windows 上不建（它要整条 C 链），Linux 上按上游写法建（见 `src/gallium/frontends/rusticl/meson.build`）。`rust.test` 的测试 exe 不在缺省构建目标里，`ninja` 只编到它们的静态库。

### 主机自测

两档都编一遍，看四件事：

```
pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src <mesa 源码树> -BuildDir <OpenCL arm64 构建目录>
pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64  -Src <mesa 源码树> -BuildDir <OpenCL x64 构建目录>
```

- `<OpenCL 构建目录>/src/gallium/frontends/rusticl/librusticl.a` 存在（两档都约 121 MB），`librusticl_c.a`、`librusticl_test.a` 跟着出来；
- 日志里没有 `error[E`，也没有 `overriding linking modifiers`；
- 日志里没有 `warning:`（rusticl 的 Rust 目标 0 警告，`include_directories sandbox violation!` 也不出现）；
- 日志里唯一的 `FAILED:` 是 `RusticlOpenCL.dll` 的链接，属于[目标库与导出](../target/README.md)（CMP-RCL-TGT），不在本模块判据之内。

`alloc_svm_ptr`（`core/context.rs`）在 Windows 上只留一句 `return Err(CL_INVALID_OPERATION)`，linux/freebsd 那段 `mmap` 路径在另一份同名的函数里按 `cfg` 编译，Windows 档里没有 `layout`、`ptr` 这两个局部量。两档构建里 rusticl 的 Rust 目标 0 警告。

### 开发板测试

本模块是编译与链接期的收口，不单独上板。整链结果随 [rusticl Windows 移植](../../rusticl-win/README.md)（CMP-RCL）的上板验证一起核对。

### 自测

```
pwsh -NoProfile -File tools\opencl\check-toolchain.ps1
```

结果：末行 `OPENCL-TOOLCHAIN: OK`。

## 排障

逐行明细在 `<OpenCL 构建目录>\opencl-build.log`。只看错误行时用下面的命令：

```
Select-String -Path <OpenCL x64 构建目录>\opencl-build.log -Pattern "^FAILED: |error:|error\[E" | Select-Object -First 15
```

| 现象（原文） | 原因 | 处理 |
|---|---|---|
| `error: overriding linking modifiers from command line is not supported` | rustc 命令行上同一个 `-lstatic:-bundle=<名字>` 出现两次。CLC 一侧共 199 个 `-l`、去重后 116 个，重复的是 LLVM、clang、SPIRV-Tools、diaguids 四类。meson 把 `link_with` 目标的 external deps 与 `dependencies` 的 external deps 直接拼接、不查重，`libgallium` 与 `idep_mesaclc` 都包含 `dep_llvm`，两条链路一起就重了 | 只留 `libgallium` 一条：`_libmesa_rust_gen_deps`、`_librusticl_deps` 都不再包含 `idep_mesaclc`（见 `src/gallium/frontends/rusticl/meson.build`） |
| `lld-link: error: librusticl.a(bcryptprimitives.dll): .idata$4 should not refer to special section 0` | rustc 把导入库当普通成员写入 `staticlib`（成员名就叫 `bcryptprimitives.dll`），lld-link 按目标文件解它，触发 `.idata$4` | 不归本模块：是 DLL 目标的事，见[目标库与导出](../target/README.md)（CMP-RCL-TGT） |
| `lld-link: warning: ignoring unknown argument '-Wl,-Bsymbolic'` | Windows 分支不包含 `ld_args_bsymbolic`，不把 GNU 风格的 `-Wl,-Bsymbolic` 传给 lld-link | Windows 分支不含该参数，两档链接都不传它（见 `src/gallium/targets/rusticl/meson.build`） |
| `lld-link: error: undefined symbol: OpenProcessToken`（测试 exe） | LLVM 的 `LLVMSupport` 里 rpmalloc 要 advapi32；依赖链里的 `-ladvapi32` 到 lld-link 上不被接受 | `_rusticl_test_link_args` 补 `/DEFAULTLIB:advapi32.lib`（见 `src/gallium/frontends/rusticl/meson.build`） |
| `include_directories sandbox violation!` | `rusticl_c` 的 `fs.relative_to(project_build_root(), ...)` 计算的路径在本目录之外。meson 只报告警告，构建继续 | Windows 上改 `include_directories('.')` 后这条警告不出现（见 `src/gallium/frontends/rusticl/meson.build`） |

## 本目录的文件

- [design.md](design.md)：关了哪些、错误码之后的设备侧结论、构建期接线、CLC 归属、绑定里的类型差、设计选择与依赖原因。
