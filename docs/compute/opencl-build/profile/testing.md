# 构建档的测试

- 文档号：`CMP-BLD-PROF`。

本文件写四档构建的现状，以及三项核对结论：Rust 的 msvc 目标缺省不跟 mesa 的 `/MT` 一致，加 `-C target-feature=+crt-static` 后一致；`diaguids.lib` 用动态 CRT，但 mesa 链接时不报 LNK2038；`LLVMWindowsManifest` 要的 LibXml2 不随 mesa 选的 LLVM 组件一起包含。工具链一侧的对应条目见[工具链 › 排障](../toolchain/README.md#排障)（DIA SDK 的运行库与 LibXml2 两条）与[工具链 › 版本约束](../toolchain/reference.md#版本约束)（`/MT` 的取值）；工具链的检查项见[工具链 › 测试](../toolchain/README.md#测试)。

## 四档构建现状

| 档 | `meson setup` | 结果 |
|---|---|---|
| arm64 | 通过 | 依赖全部找到，摘要行见下 |
| x64 | 通过 | 依赖全部找到，四项依赖与 arm64 档相同；`spirv-tools` 靠补装的 x64 版 SPIRV-Tools 找到，见 [reference.md](reference.md) 的 x64 版 SPIRV-Tools 的补装 |
| x64-panfrost | 通过 | 依赖全部找到，四项与上面两档相同（`libclc` 0.2.0、`LLVM` 20.1.8、`LLVMSPIRVLib` 20.1.0.0、`SPIRV-Tools` 2026.4.1）；机器类型 8664，导出正好 3 个，依赖只有系统 DLL 与 `api-ms-win-*` |
| x86 | 通过 | 依赖全部找到，四项与上面三档相同；`LLVM` 来自工具链自编的 `install\x86` cmake 包；机器类型 14C，导出正好 3 个且名字不带修饰，依赖只有系统 DLL 与 `api-ms-win-*`，97,912,832 字节 |

四档的完整编译都退出码 0、编译警告 0 条，产物路径与大小见 [reference.md](reference.md) 的构建与自测。

x86 档的依赖行原文（`mesa\build\cmp-reg-x86\meson-logs\meson-log.txt`）：

```
Dependency libclc for host machine found: YES 0.2.0 (cached)
Run-time dependency LLVM (modules: all-targets, bitwriter, core, coroutines, coverage, executionengine, frontenddriver, frontendhlsl, instcombine, irreader, libdriver, linker, lto, mcdisassembler, mcjit, option, scalaropts, target, transformutils, windowsdriver) found: YES 20.1.8
Dependency LLVMSPIRVLib for host machine found: YES 20.1.0.0 (cached)
Dependency SPIRV-Tools for host machine found: YES 2026.4.1 (cached)
```

四档摘要里对应的行内容相同，行内空白随本档最长的选项名变化。下面按 arm64 档的输出原文照录：

```
    Frontends           : mesa rusticl
    gallium-rusticl     : true
    static-libclc       : all
```

```
Run-time dependency libclc found: YES 0.2.0
Run-time dependency LLVM (modules: all-targets, bitwriter, core, coroutines, coverage, executionengine, frontenddriver, frontendhlsl, instcombine, irreader, libdriver, linker, lto, mcdisassembler, mcjit, option, scalaropts, target, transformutils, windowsdriver) found: YES 20.1.8
Run-time dependency llvmspirvlib found: YES 20.1.0.0
Run-time dependency spirv-tools found: YES 2026.4.1
```

- arm64 档的构建目录已经配置过，重新运行 setup 输出 `Directory already configured.` 并返回 0，配置内容与上表一致。
- x64 档补齐 x64 版 SPIRV-Tools 之前，配置停在 `Dependency "SPIRV-Tools" not found`；补齐后重新运行 setup 通过。

### 构建机的 Rust

arm64 与 x86 两个交叉档的配置输出里有构建机一侧的 Rust 两行（缘由见 [design.md](design.md) 的构建机的 Rust）。arm64 档原文，x86 档相同：

```
Rust compiler for the build machine: rustc -C linker=C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/Llvm/x64/bin\lld-link.exe (rustc 1.95.0 "1.95.0")
Rust linker for the build machine:  lld-link 19.1.5
```

- 三档（arm64、x86、x64）新配置的构建目录上只编过程宏一个目标：`meson compile -C <构建目录> rusticl_proc_macros`，都输出 `[1/1] Compiling Rust source ../../src/<名字>/src/gallium/frontends/rusticl/proc/lib.rs`，退出码 0。两个交叉档编出的 `rusticl_proc_macros.dll` 机器类型都是 8664，即构建机的 x64。
- 在控制台代码页 936、`PYTHONUTF8=1` 的终端里新配置 x64 档：脚本不设 `PYTHONUTF8=0` 时，meson 在主机侧 Rust 探测的 `cl /?` 之后抛 `UnicodeDecodeError`，配置停在 `meson.build` 的 `add_languages('rust')` 一行，报 `ERROR: Unhandled python exception`；脚本设了之后同一终端配置通过，主机侧与构建机侧的 Rust 都找到。

## 三项核对结果

下表三项的结论是：Rust 的 msvc 目标缺省不跟 mesa 的 `/MT` 一致，加 `-C target-feature=+crt-static` 后一致；`diaguids.lib` 用动态 CRT，但 mesa 链接时不报 LNK2038；`LLVMWindowsManifest` 要的 LibXml2 不进链接线。工具链一侧的对应条目见[工具链 › 排障](../toolchain/README.md#排障)与[工具链 › 版本约束](../toolchain/reference.md#版本约束)。

| 事项 | 结论 |
|---|---|
| Rust 的 msvc 目标与 mesa 的 `/MT` 是否一致 | 缺省不一致，加开关后一致：不加开关时 rustc 链出的 ARM64 DLL 依赖 `VCRUNTIME140.dll` 与 `api-ms-win-crt-*`；加 `-C target-feature=+crt-static` 之后 DLL 不依赖任何 CRT 的 DLL。因此三个叠加文件里都包含这个开关。与 mesa 的关系：mesa 的 C 代码编译用 `/MT`，链接时把静态 UCRT 换成 UCRT 导入库（"混合 CRT"，只依赖 `api-ms-win-crt-*`，见 `mesa/cross/aarch64-clangcl.txt`）；Rust 加开关后自身包含静态 UCRT，最终由 mesa 的链接参数 `/NODEFAULTLIB:libucrt.lib` 加 `ucrt.lib` 统一成动态 UCRT。arm64、x64 与 x86 三档的成品依赖表已核对：arm64 与 x86 两档依赖 `api-ms-win-crt-*` 一组，x64 档只按 `/MT` 编译，不依赖任何 CRT 的 DLL；三档都不依赖 `VCRUNTIME140.dll`。 |
| 本机 `diaguids.lib` 用动态 CRT，mesa 链接时会不会报 LNK2038 | 不会报 LNK2038。用一个 clang-cl `/MT` 编的 x64 目标文件加 `/WHOLEARCHIVE` 把 `DIA SDK\lib\amd64\diaguids.lib` 整库链进去，链接成功、退出码 0。原因：`diaguids.lib` 自己含 `/FAILIFMISMATCH:RuntimeLibrary=MD_DynamicRelease`，但 clang-cl 编出的对象不含这条指令（`dumpbin /directives` 只有 `/DEFAULTLIB:libcmt.lib` 与 `oldnames.lib`），`FAILIFMISMATCH` 值两边不一致才报 LNK2038，只有一边有就不报。另有两件与 ARM64 有关：一是 `diaguids.lib` 会进 rusticl 的链接参数（Rust 链接参数里有 `-lstatic:-bundle=diaguids` 与 `-L…\DIA SDK/lib/arm64`，因为 meson 的 LLVM cmake 依赖取的是包的 LLVM 库全表，含 `LLVMDebugInfoPDB`）；二是本机 `DIA SDK\lib\arm64\diaguids.lib` 的 6 个成员中有 3 个是 arm64ec 目标文件，其余 3 个是 ARM64；arm64ec 成员被拉进来时 lld-link 报 `machine type arm64ec conflicts with arm64`，与 ARM64（AA64）链接不兼容。最终 DLL 没有拉进这些成员：arm64 档与 x64 档的成品里搜不到 `diaguids`、`msdia140` 与 `CLSID_DiaSource` 的 GUID 字节，依赖表里也没有 `msdia140.dll`，ARM64 档的 machine 是 AA64、x64 档是 8664，这两个档的链接退出码都是 0。 |
| `LLVMWindowsManifest` 要的 LibXml2，mesa 选的组件会不会包含 | 不会。`LLVMWindowsManifest` 的 `INTERFACE_LINK_LIBRARIES` 是 `LibXml2::LibXml2;LLVMSupport`，而这个包既没有定义 `LibXml2::LibXml2`，也没有 libxml2 库；`LLVMWindowsDriver` 的 `INTERFACE_LINK_LIBRARIES` 只有 `LLVMOption;LLVMSupport;LLVMTargetParser`，`LLVMWindowsDriver.lib` 里也没有引用 manifest 或 xml 的未定义符号。实测的 rustc 链接参数印证：参数里有 `-lstatic:-bundle=LLVMWindowsDriver`，没有 `LLVMWindowsManifest`。`LLVMWindowsManifest.lib` 自己含 `xmlFree`、`xmlFreeDoc` 未定义符号（打包的 LLVM 开了 libxml2），但它不进链接线。 |

Rust 静态 CRT 这一条可以按下面的命令重新运行，运行前先导入 VS 的 ARM64 环境（`vcvarsall.bat x64_arm64`）：

```
rustc --target aarch64-pc-windows-msvc --crate-type=cdylib -C linker=<VS 内置 LLVM 的 lld-link.exe> -o crt-dynamic.dll t.rs
rustc --target aarch64-pc-windows-msvc --crate-type=cdylib -C target-feature=+crt-static -C linker=<VS 内置 LLVM 的 lld-link.exe> -o crt-static.dll t.rs
dumpbin /nologo /dependents crt-dynamic.dll crt-static.dll
```

`t.rs` 只有一行 `pub fn f() -> u32 { 42 }`。结果：`crt-dynamic.dll` 依赖 `VCRUNTIME140.dll` 与 `api-ms-win-crt-*`，`crt-static.dll` 只依赖 `KERNEL32.dll`、`ntdll.dll` 与 `api-ms-win-core-synch-l1-2-0.dll`。
