# 目标库与导出的设计

- 文档号：`CMP-RCL-TGT`。

本文件写 `RusticlOpenCL.dll` 的导出表、版本资源、文件名与 ICD 清单怎样处理，以及各档导出表的差异。

## 概述

DLL 目标的源文件 `rusticl_target.c` 只有两个 include。DLL 的内容来自 `link_whole` 进来的 Rust 静态库 `librusticl`、`link_with` 的 gallium winsys 库，再经 `dependencies` 引入各 gallium 驱动与 `idep_mesaclc`、`idep_nir`、`idep_vtn`、`idep_mesautil`（见 `src/gallium/targets/rusticl/meson.build`）。CLC 的 C 库只在 DLL 目标里补，Rust 静态库不包含它，两处不能同时包含也不能都不包含（约定见 [POSIX 收口](../posix/README.md)（CMP-RCL-POSIX））。

## 导出表

ICD 只导出三个函数，名字不做修饰：三份实体（ARM64、x64、x86）导出的都是 C 名字，Rust 侧标注 `#[unsafe(no_mangle)]`。x86 实体的入口按 stdcall 编，导出表里同样是不带 `@N` 修饰的名字：`dumpbin /exports` 显示 `clGetPlatformInfo = _clGetPlatformInfo`。调用约定见 [x64 与 x86 › 32 位的调用约定](../../opencl-reg/multi-arch/README.md#32%20位的调用约定)。

| 名字 | 谁用 |
|---|---|
| `clGetExtensionFunctionAddress` | 加载器与 `clprobe -icd` 都先按名字取它；核心入口不在导出表里，从平台对象的分派表取（见 `mesa/tests/clprobe/clprobe.c`） |
| `clIcdGetPlatformIDsKHR` | `cl_khr_icd` 的枚举入口，调用方经上一个函数取到它 |
| `clGetPlatformInfo` | 不经加载器、直接载入 DLL 的调用方用它取平台信息；`-icd` 模式下也用它核对 ICD 后缀 |

三个名字与其它平台的版本脚本一致，因此两个平台的导出集合相同 [参考: src/gallium/targets/rusticl/rusticl.sym:2-5]。Windows 分支用 `vs_module_defs : 'rusticl.def'` 给出这份表；其它平台使用 `-Wl,--version-script` 加 `rusticl.sym`，只在 `with_ld_version_script` 时生效。

## 版本资源

版本资源由 `configure_file` 从 `RusticlOpenCL.rc.in` 生成 `RusticlOpenCL.rc`，再用 `import('windows').compile_resources` 编成 `.res`、作为 `objects` 进 DLL 目标。

文件版本取 mesa `VERSION` 的三段加 0，即 `26.0.8.0`，不随构建变，与 D3D 用户态驱动的取值规则一致。`FILETYPE` 是 `0x2L`（DLL），`FILEOS` 是 `0x40004L`（`VOS_NT_WINDOWS32`）。字符串表里 `OriginalFilename` 固定写 `RusticlOpenCL.dll`，`ProductName` 含 mesa 版本（见 `RusticlOpenCL.rc.in`）。

x64 档要在叠加机器文件里指定 `windres`，指向 VS 内置的 `llvm-rc.exe`（见 `mesa/cross/opencl-rust-x64.ini`）。不写这一项时 meson 退到 PATH 里先找到的 SDK `rc.exe`，它的包装把 clang-cl 的 `--target=...` 当成 rc.exe 的参数，报告 `RC1106 invalid option`。这个值与 ARM64 交叉档的 `windres` 是同一个程序，两档采用同一条资源编译路径。

## 文件名不含版本后缀

非 Windows 的 target 含 `version : '1.0.0'`，文件名与 soname 含 soversion（`libRusticlOpenCL.so.1`，清单里写的也是这个名字）[参考: src/gallium/targets/rusticl/rusticl.icd.in:1]。Windows 上 meson 会把 `version` 的第一段加进 DLL 名，产物会变成 `RusticlOpenCL-1.dll`。

Windows 那份 target 不写 `version`，产物正好叫 `RusticlOpenCL.dll`。ICD 的路径由调用方提供（`clprobe -icd` 的参数、注册表里 `OpenCLDriverName` 的值），不需要版本后缀；加上后缀，按无后缀名字写的路径就落空。构建脚本按 `RusticlOpenCL*.dll` 通配收产物，改名也不影响（见 `mesa/build-opencl.ps1`）。

## 不装 ICD 清单

ICD 清单（`rusticl.icd`，内容是一行 `libRusticlOpenCL.so.1`）只在非 Windows 分支生成并装到 `sysconfdir/OpenCL/vendors`，同时为 devenv 加 `OCL_ICD_VENDORS`。清单模板里写的是 `.so` 名，在 Windows 上不成立 [参考: src/gallium/targets/rusticl/rusticl.icd.in:1]。

Windows 上没有 `/etc/OpenCL/vendors` 这条路径，Khronos 加载器也不读清单文件，它按注册表里的厂商键找 ICD。没有注册时也能用：`clprobe -icd` 直接 `LoadLibraryW` 载入 DLL。注册本身归[ICD 注册](../../opencl-reg/icd/README.md)（CMP-REG-ICD）。

Windows 档的 ninja 目标表里没有 `rusticl.icd` 这一项，DLL 那一侧只有 `RusticlOpenCL.dll`、它的 `.res` 与 `.pdb`。这两份构建目录里各留有一个 `rusticl.icd`：meson 不删已移除的输出，重新配置一份干净的构建目录里就没有它。

## 各档的导出表

| 档 | 机器类型 | 导出项 | 名字 |
|---|---|---|---|
| arm64 | `AA64` | 3 | `clGetExtensionFunctionAddress`、`clGetPlatformInfo`、`clIcdGetPlatformIDsKHR` |
| x64（llvmpipe，缺省） | `8664` | 5 | 上面三个，加 `__jit_debug_descriptor`、`__jit_debug_register_code` |
| x64-panfrost（`-Gallium panfrost`） | `8664` | 3 | 与 arm64 档相同 |
| x86 | `14C` | 3 | 与 arm64 档相同，名字不带 stdcall 修饰 |

多出来的两个不是 Rust 标准库的符号，是 LLVM 的 JIT 调试钩子。定义在 LLVM 20 的 `LLVMOrcTargetProcess.lib` 里，落在目标文件 `JITLoaderGDB.cpp.obj` 上。这个目标文件含 `/EXPORT:__jit_debug_register_code` 与 `/EXPORT:__jit_debug_descriptor,DATA` 两条指令（用 `llvm-readobj --coff-directives` 可看到），链接器按指令把它们写进导出表。`LLVMExecutionEngine.lib` 只引用这两个名字，不定义它们。`librusticl.a` 两档里都没有这两个名字，`llvm-nm` 查全表无匹配。

那个目标文件只在带 llvmpipe 的 x64 档进链接。这一档用 llvmpipe 做设备，llvmpipe 的 JIT 代码引用 `__jit_debug_descriptor`（见 `mesa/build-opencl.ps1`）。arm64、x64-panfrost 与 x86 三档只用 panfrost，没有 llvmpipe，JIT 那段代码不参与链接。

因此这三档的导出表只有三项，原因是没有 llvmpipe。这与 `.def` 无关：各档用同一份 `.def`，`EXPORTS` 只列三个名字，取消不了这种自动导出。这也与链接器选项无关：抑制自动导出的选项实测在 arm64 与 x64 两档都是空转，已经去掉。

可复用的结论：panfrost 各档若将来启用 llvmpipe，导出表会同样多出这两项。

带 llvmpipe 的 x64 档只在电脑上自测，不进驱动包，导出表多两项不影响任何判据。驱动包里是三份实体：arm64 档、x64-panfrost 档与 x86 档，导出表都正好三个，与 `rusticl.sym` 一致。x64 的两档叠加同一份 `mesa/cross/opencl-rust-x64.ini`，改它同时影响驱动包里的 x64 实体。三份实体怎样进包、OpenCL 包脚本按什么拦下带 llvmpipe 的档，见 [x64 与 x86](../../opencl-reg/multi-arch/README.md)。

## 依赖的 DLL

各档的导入表都只有系统 DLL 与 `api-ms-win-*`，没有 VC 运行库，也没有 `OpenCL.dll`。Rust 标准库静态链接后引入 `bcryptprimitives.dll`，x64 档另有 `userenv.dll` 与 `oleaut32.dll`；`mesa/tests/build-tests.ps1` 的依赖白名单按此放行。

链接线里两档都不含 `-Wl,-Bsymbolic`，日志里没有 `lld-link: warning: ignoring unknown argument '-Wl,-Bsymbolic'`：Windows 分支不加这个 GNU 风格的链接参数（见 `src/gallium/targets/rusticl/meson.build`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 导出表只放三个函数、名字不做修饰 | 当 Khronos ICD 加载器只按 `clGetExtensionFunctionAddress` 取其余入口时，多导出核心函数没有意义。因此 `.def` 只列三个 C 名字，与 `rusticl.sym` 的导出集合相同。 | 导出全部 OpenCL 入口：加载器用不上，Linux 侧也不这样导。 | 见 `rusticl.def` [参考: src/gallium/targets/rusticl/rusticl.sym:2-5] |
| Windows target 不写 `version` | 当 meson 把 `version` 第一段加进 DLL 名时，产物会变成 `RusticlOpenCL-1.dll`；ICD 路径按无后缀名字写会落空。因此不写 `version`，产物正好叫 `RusticlOpenCL.dll`。 | 写 `version`：文件名含 `-1` 后缀。 | 见 `src/gallium/targets/rusticl/meson.build` |
| 不在 Windows 装 ICD 清单 | 当 Windows 上没有 `/etc/OpenCL/vendors`、加载器按注册表厂商键找 ICD 时，装清单文件没有作用，且模板里写的是 `.so` 名。因此 Windows 分支不生成、不装清单。 | 生成并装清单：清单路径与内容在 Windows 都不成立。 | 见 `src/gallium/targets/rusticl/meson.build` [参考: src/gallium/targets/rusticl/rusticl.icd.in:1] |
| 去掉抑制自动导出的链接器选项 | 当抑制自动导出的选项实测在两档都是空转时，留着它只会误导。因此去掉，改用 `.def` 定核心三个名字，接受 x64 档多出的两个 LLVM JIT 钩子。 | 保留该选项：不起作用。 | 实测：见 `src/gallium/targets/rusticl/meson.build` |

## 依赖的原因

- DLL 要 [POSIX 收口](../posix/README.md)（CMP-RCL-POSIX）先编出 `librusticl.a`：静态库不存在时 `link_whole` 失败，本模块无法单独验证。
- DLL 要 [设备探测](../device-probe/README.md)（CMP-RCL-PROBE）编出的 winsys 与 pipe-loader WDDM 后端、[panfrost 计算能力](../panfrost-caps/README.md)（CMP-RCL-PCAPS）填好的屏：缺任一项时 arm64 档的链接或运行期设备不可用。
- 被依赖：`clprobe -icd` 按路径直接载入这个 DLL；[ICD 注册](../../opencl-reg/icd/README.md)（CMP-REG-ICD）把加载器要载入的路径写成它。
