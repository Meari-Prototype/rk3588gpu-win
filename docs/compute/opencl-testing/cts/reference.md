# 一致性测试的参考

- 文档号：`CMP-CTS-CTS`。

本文件写 OpenCL 一致性测试集（OpenCL CTS）的构建与运行。构建在电脑上用脚本 `tools/cts/build-opencl-cts.ps1`，本文写它的用法、参数、产物目录、主机工具、补丁与 D3D 的两个程序。运行在开发板上用脚本 `tools/cts/run-opencl-cts.ps1` 按快速清单逐项运行，本文写它得到哪些文件、结果怎么取值。外部源码从哪来、快速清单的内容也在本文。

## 构建脚本做的事

1. 检查主机工具 `spirv-as.exe` 与 `spirv-val.exe`，缺了就用工具链里的 SPIRV-Tools 源码补编一份（见[主机工具](#主机工具)）。
2. 应用 `tools/cts/opencl-patches/` 下的补丁，见[补丁](#补丁)。
3. 导入 MSVC 环境，编 Khronos 的 ICD 加载器，得到 `OpenCL.dll` 与 `OpenCL.lib`。
4. 用 CMake + Ninja 配置并编译 OpenCL CTS 的全部测试程序。配置时按 `-Arch` 给出 CTS 的目标架构；给 `-D3D` 时另把 D3D11 与 D3D12 的互操作组打开，给 `-Vulkan` 时另把 Vulkan 的互操作组打开。
5. 核对每个测试程序的 PE 机器类型，核对导入的 DLL 只有系统 DLL、`OpenCL.dll` 与 VC 运行库。
6. 把测试程序、运行时要读的数据目录、加载器、VC 运行库与快速清单收进产物目录。

## 构建的用法

编 ARM64 档，产物给开发板：

```
pwsh -NoProfile -File tools\cts\build-opencl-cts.ps1 -Arch arm64
```

编 x64 档，产物在电脑上运行：

```
pwsh -NoProfile -File tools\cts\build-opencl-cts.ps1 -Arch x64
```

编带 D3D 互操作组的档，多出 `d3d11` 与 `cl_khr_external_semaphore_dx_fence` 两个程序，见[D3D 的两个程序](#d3d-的两个程序)：

```
pwsh -NoProfile -File tools\cts\build-opencl-cts.ps1 -Arch arm64 -D3D
```

结果：倒数第二行是 `pkg: <产物目录>`，末行是 `BUILD-OPENCL-CTS: OK`，退出码 0。失败时末行是 `BUILD-OPENCL-CTS: FAIL (<原因>)`，退出码 1。

## 构建的参数

| 参数 | 缺省 | 作用 |
|---|---|---|
| `-Arch` | `arm64` | 目标架构。`arm64` 交叉编译，`x64` 本机编译 |
| `-Jobs` | 逻辑核数的一半 | 并行编译作业数 |
| `-Clean` | 关 | 先删构建目录与加载器构建目录，从头编 |
| `-Reconfigure` | 关 | 强制重新运行 CMake 配置，保留已编的目标文件 |
| `-NoPackage` | 关 | 只编不打包 |
| `-D3D` | 关 | 编 D3D 的互操作组：`D3D11_IS_SUPPORTED` 与 `D3D12_IS_SUPPORTED` 设为 `ON`，多编出两个程序，见[D3D 的两个程序](#d3d-的两个程序)。关时与不给这个开关完全相同 |
| `-Vulkan` | 关 | 编 Vulkan 的互操作组：`VULKAN_IS_SUPPORTED` 设为 `ON`，多编出两个程序，见[Vulkan 的两个程序](#Vulkan%20的两个程序)。关时与不给这个开关完全相同 |
| `-VulkanSdk` | 环境变量 `VULKAN_SDK`；没有时取 `C:\VulkanSDK` 下版本号最大的一份 | 只在给 `-Vulkan` 时用：取它的 `Include\`（Vulkan 头文件）与 `Bin\glslang.exe` |
| `-CtsRoot` | `tools-dl\opencl-cts\src\OpenCL-CTS-<脚本里钉住的提交>` | CTS 源码根 |
| `-BuildDir` | `tools-dl\opencl-cts\build-<arch>` | CTS 构建目录 |
| `-PkgRoot`、`-PkgName` | `tools-dl\opencl-cts\pkg-<arch>`、当前时间 | 产物根目录与本次产物目录名 |
| `-ClHeaders` | 见[外部源码](#外部源码) | OpenCL 头文件目录，其下有 `CL\cl.h` |
| `-SpirvHeaders` | 工具链的 `spirv-headers\SPIRV-Headers-*` | SPIR-V 头文件根，其下有 `include\spirv\unified1\spirv.hpp` |
| `-LoaderSrc` | `tools-dl\opencl-icd-loader\src\OpenCL-ICD-Loader-*` | ICD 加载器源码 |
| `-LoaderBuildDir` | `tools-dl\opencl-cts\build-loader-<arch>` | 加载器构建目录，`OpenCL.dll` 与 `OpenCL.lib` 出现在这里 |
| `-HostToolsDir` | `tools-dl\opencl-cts\host-tools` | 主机工具目录，两个 exe 放它的 `bin\` 下 |
| `-SpirvToolsSrc` | 工具链的 `spirv-tools\SPIRV-Tools-*` | SPIRV-Tools 源码，只在要补编主机工具时用 |
| `-ProfileCsv` | 见[快速清单](#快速清单) | 收一份进产物目录的快速清单 |

构建目录不建在源码树里，给了这样的路径脚本直接报错退出。

## 产物目录

`tools-dl\opencl-cts\pkg-<arch>\<时间>\`。x64 档 731 个文件、61.5 MB，ARM64 档 680 个文件、100.9 MB。目录结构与 CTS 源码树的 `test_conformance\` 一致，因为快速清单的第二列就是这条相对路径：

| 路径 | 内容 |
|---|---|
| `<模块>\test_<模块>.exe` | 各测试程序，共 50 个。例如 `basic\test_basic.exe`、`spirv_new\test_spirv_new.exe`。给 `-D3D` 时 52 个，多出 `d3d11\test_d3d11.exe` 与 `extensions\cl_khr_external_semaphore_dx_fence\test_cl_khr_external_semaphore_dx_fence.exe`；给 `-Vulkan` 时另多 `vulkan\test_vulkan.exe` 与 `extensions\cl_khr_external_semaphore\test_cl_khr_external_semaphore.exe` |
| `vulkan\shaders\*.spv` | 只在给 `-Vulkan` 时有：构建期由 glslang 编出的计算着色器，`test_vulkan.exe` 在 exe 所在目录的 `shaders\` 里找 |
| `compiler\includeTestDirectory\`、`compiler\secondIncludeTestDirectory\` | `Compiler` 组要读的 include 目录 |
| `compiler\spirv_bin\`、`spirv_new\spirv_bin\` | 构建期汇编出的 `.spv`，测试按 exe 所在目录找 |
| `OpenCL.dll` | Khronos 的 ICD 加载器，与测试程序同架构 |
| `MSVCP140.dll`、`VCRUNTIME140.dll`、`VCRUNTIME140_1.dll` | VC 运行库。x64 档三个都有；ARM64 档只有前两个，见[限制](#限制) |
| `opencl_conformance_tests_mesa.csv` | mesa CI 的快速清单，118 行 |
| `build-info.txt` | CTS 提交、加载器、头文件、编译器版本、CMake 参数、导入的 DLL |
| `SHA256SUMS` | 包根各文件的 SHA256 |

`OpenCL.dll` 与 VC 运行库在包根放一份，在每个测试程序所在目录也各放一份。原因：测试程序在链接期导入 `OpenCL.dll`，Windows 只在 exe 所在目录、系统目录、当前目录与 PATH 里找它。各放一份之后，运行脚本不必改 PATH，也不必先切到包根再启动。

运行时的数据目录（两个 include 目录与两个 `spirv_bin`）由 CMake 在构建目录里生成，源码树里没有 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/compiler/CMakeLists.txt:47-59]。

测试程序的名字是 `test_<模块名小写>` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/CMakeCommon.txt:1-3]。测试按 exe 所在目录找 `spirv_bin` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/spirv_new/main.cpp:39-49]。

## 编译时间

在本机（20 个逻辑核）上各从空的构建目录编一次，都用 `-Jobs 8`：

| 档 | 编译用时 | 编译目标 | 构建目录 | 产物 |
|---|---|---|---|---|
| ARM64 | 320 秒 | 600 | 0.18 GB | 680 个文件、100.9 MB |
| x64 | 284 秒 | 599 | 0.16 GB | 731 个文件、61.5 MB |

用时取自 `build-info.txt` 的"编译用时"。编译期间机器上还有别的构建在运行，数字只作量级参考。

- 再运行一次什么都不编，只有 `ninja: no work to do.`，这一步 1 秒（`build: ok in 1 s`）；打包与拷贝仍要做一遍。
- 全核并行会让 `cl.exe` 因内存不足被系统终止，ninja 只报 `FAILED`、没有诊断。`math_brute_force` 与 `spirv_new` 的单个翻译单元峰值内存最高。
- 加载器与主机工具各编一次就复用。换架构时加载器要按新架构再编一次，主机工具不用：两个 exe 都是 x64 的，在主机上运行。
- 给 `-D3D` 时多 15 个编译目标：两个程序、`directx_wrapper` 静态库与它们的公共代码。在已有构建目录上增量编约 10 秒（x64 档 9 秒、ARM64 档 7 秒）。

## 主机工具

CTS 在构建期要用 `spirv-as` 把 `.spvasm` 汇编成 `.spv`，给 `compiler` 与 `spirv_new` 两组用 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/spirv_new/spirv_asm/CMakeLists.txt:8-14]。工具链的 `install\x64\bin\` 里只有 `SPIRV-Tools-shared.dll` 与 `llvm-spirv.exe`，没有 `spirv-as.exe`。

脚本在 `host-tools\bin\` 找不到这两个 exe 时，用工具链里的 SPIRV-Tools 源码 `SPIRV-Tools-2026.4` 编一份 x64 的：

- 只编两个命令行工具，不编测试：测试要 googletest、effcee、re2 三份外部源码，本项目都没有。
- 在源码树外配置与编译，工具链目录里不落文件。
- 传给 CMake 的路径一律换成正斜杠。SPIRV-Tools 把 SPIRV-Headers 的路径原样写进生成的 C++ 字符串，反斜杠会让 CMake 报 `Invalid character escape '\F'`。

CMake 配置时找不到 `spirv-as` 不会报错，只是不编 SPIR-V 二进制，`spirv_new` 组启动会缺文件。脚本在配置输出里查 `Using spirv-as`，查不到就退出。

## 补丁

下载的 CTS 源码是构建输入，脚本不手改源码，改动一律以补丁形式应用。在 Windows 上编不过的地方与测试程序自身的错误，改动写成补丁放 `tools/cts/opencl-patches/`，文件名以 `.patch` 结尾。现在有两个补丁：

| 补丁 | 总行数 | 解决什么 |
|---|---|---|
| `0001-cmake-target-arch-from-command-line.patch` | 26 | 交叉编译 ARM64 时 CTS 把目标架构推断成 x86_64，给全部目标加 `/D__SSE__`，编不过 |
| `0002-bufferreadwriterect-overlap-with-actual-pitches.patch` | 86 | `Basic` 组的 `bufferreadwriterect` 在同一缓冲内拷贝时，重叠预检不按实际行距计算，把实现正确返回的 `CL_MEM_COPY_OVERLAP` 记成失败，见[同一缓冲拷贝的重叠预检](#同一缓冲拷贝的重叠预检) |

- 脚本用 `git apply -p1` 在 CTS 源码根应用，按文件名顺序。已应用过的按 `git apply -R --check` 认出来，跳过，打一行 `patch: already applied: <名字>`。
- 仓库的 `core.autocrlf` 是 `true`，补丁检出到工作树时行尾是 CRLF，而 CTS 源码是 LF。`git apply` 按行比对，CRLF 的补丁对不上 LF 的源码，正反两个方向都失败。脚本把补丁读出来统一成 LF，写到构建目录下的临时文件再交给 `git apply`，用完删掉。
- 应用了哪些补丁写进 `build-info.txt` 的"CTS 补丁"一行。
- 补丁改了头文件时，增量编译看不出依赖变化，用 `-Clean` 重编。
- 补丁给 CTS 的 C 与 C++ 源码加的注释只用 ASCII 英文。CTS 编译时不带 `/utf-8`，MSVC 按本机代码页读源码，UTF-8 的中文注释会把行尾的换行一起吞掉，后面的代码编不过。补丁开头的说明与 CMake 文件里的注释不受此限。

### ARM64 档为什么要打补丁

现象：ARM64 档一开编就停，报错的目标都在 `test_common\harness` 下。错误原文：

```
xmmintrin.h(27): fatal error C1189: #error:  This header is specific to X86, X64, ARM64, and ARM64EC targets
```

原因分四步，前三步让第 4 步触发：

1. CTS 的 `CMakeLists.txt:159-166`（未打补丁时的行号）在 MSVC 分支里按 `CLConform_TARGET_ARCH` 判断要不要给全部目标加 `/D__SSE__`，取值是 `x86_64` 或 `x86` 时加。
2. `CLConform_TARGET_ARCH` 由 `CMakeLists.txt:99-110` 从 `CMAKE_SYSTEM_PROCESSOR` 与 `CMAKE_VS_PLATFORM_NAME` 推断。
3. 用 Ninja 生成器时这两个变量的值都是宿主架构。x64 主机上编 ARM64 得到 `amd64`，推断成 `x86_64`（实测：编译命令行里有 `/D__SSE__`）。
4. `/D__SSE__` 让 CTS harness 的 `conversions.cpp` 与 `fpcontrol.h` 包含 `xmmintrin.h`。MSVC 的 `xmmintrin.h` 只允许 x86、x64 与定义了 `USE_SOFT_INTRINSICS` 的 ARM64，其他目标直接 `#error`。

补丁的做法：推断之前先看命令行有没有给 `CLConform_TARGET_ARCH`，给了就不再推断。脚本配置时按 `-Arch` 给值，ARM64 档给 `ARM64`，x64 档给 `x86_64`。

取值写进 `build-info.txt` 的"构建选项"，配置日志里另有一行 `-- Target architecture given on the command line: <取值>`。

x64 档给的 `x86_64` 与原来的推断结果相同，编译选项一个字都没变，x64 档的行为不受影响。

> 注意：不加补丁时直接传 `-DCLConform_TARGET_ARCH=ARM64` 不管用，推断会覆盖它。

### 同一缓冲拷贝的重叠预检

现象：`Basic` 组的 `bufferreadwriterect` 失败，输出停在一步源与目的相同的拷贝上：

```
27 Copy 2 offset (105,10,32) -> 2 offset (421,44,25) region (111x20x7 = 15540)
CL ERROR: ...test_bufferreadwriterect.cpp 222: clEnqueueCopyBufferRect failed between 2 and 2
```

原因在测试程序，不在实现：

1. `copy_region` 给 `clEnqueueCopyBufferRect` 的行距与层距各有一半的机会取 0。按规范，行距取 0 表示取区域宽度，层距取 0 表示取"区域高度 × 行距"。
2. 两个距都取 0 时，区域是一段连续字节。上面这一步里源是字节 72255～87795，目的是 60805～76345，两段真实重叠。
3. 调用之前的重叠预检 `check_overlap_rect` 固定按缓冲的宽与高计算，把这一步判为不重叠，仍然调用。
4. 实现按规范附录"Checking for Memory Copy Overlap"返回 `CL_MEM_COPY_OVERLAP`（-8），测试把它记成失败。

同一步用四种行距与层距的组合直接调用，只有两个距都取 0 的那一种返回 -8，其余三种返回 0（电脑上 llvmpipe 实测）。

缓冲的宽、高、深由 `CL_DEVICE_MAX_MEM_ALLOC_SIZE` 与随机数决定，因此会不会遇到这种组合随设备而变。mesa 在 Linux 上的基线清单里没有这一条。

补丁的做法：源与目的相同时，再按实际的行距与层距用规范附录的算法判一次，重叠就与原有的重叠分支一样跳过这一步。随机数的消耗顺序不变，其余步骤不变。

## 外部源码

路径都在 `<工作区>\tools-dl\` 下，不进版本管理。

| 用途 | 路径 | 说明 |
|---|---|---|
| CTS 源码 | `opencl-cts\src\OpenCL-CTS-<提交号>\` | 由 mesa CI 固定的那个提交，GitHub 源码包，不含 git 历史 |
| ICD 加载器 | `opencl-icd-loader\src\OpenCL-ICD-Loader-2026.05.29\` | 编出 `OpenCL.dll` 与 `OpenCL.lib` |
| OpenCL 头文件 | 先看 `mesa\src\mesa-26.0.8\include\`，没有再取 `opencl-icd-loader\src\OpenCL-Headers-2026.05.29\` | 两种取值的内容相同，都是 Khronos 的 OpenCL 头文件 |
| SPIR-V 头文件 | `opencl-toolchain\spirv-headers\SPIRV-Headers-496543121...\` | CTS 收到 `SPIRV_INCLUDE_DIR` 后自己拼上 `include\` [参考: OpenCL-CTS 43111c0c7c7f/CMakeLists.txt:233] |
| 主机工具源码 | `opencl-toolchain\spirv-tools\SPIRV-Tools-2026.4\` | 只在补编 `spirv-as` 时用 |

- 另开的工作树里没有 `mesa\src\`，因此在工作树里运行脚本会用 Khronos 的 OpenCL 头文件，`build-info.txt` 里记的是实际用的那一份。
- 加载器要按被测程序的架构编：ARM64 的测试程序导入 ARM64 的 `OpenCL.dll`。加载器按 `OCL_ICD_FILENAMES` 找被测实现，不需要在系统里注册。
- CTS 提交按 mesa 的 CI 钉住 [参考: mesa 26.3.0-rc2/.gitlab-ci/container/build-opencl-cts.sh:14]。源码包不带 git 历史，因此提交号写在脚本里，也写进 `build-info.txt`。

## 快速清单

`opencl_conformance_tests_mesa.csv` 是 mesa CI 的快速清单，118 行。每行 `<名字>,<相对路径> <参数>`，相对路径从产物目录算起，例如 `Basic,basic/test_basic`。

脚本按下面的顺序找，取第一个存在的，把它拷进产物目录并在控制台打一行 `profile: <来源> -> opencl_conformance_tests_mesa.csv`：

1. 仓库里 mesa 源码树的 `.gitlab-ci\opencl_conformance_tests_mesa.csv`。26.0.8 的 CI 目录里没有 OpenCL CTS 的作业，因此这一条找不到。
2. `tools-dl\mesa-*\src\mesa-*\.gitlab-ci\opencl_conformance_tests_mesa.csv`，取名字排序最后的一份，取到的是 `mesa-26.3.0-rc2` 的那份。

两份都找不到时打 `warn: mesa quick profile csv not found`，产物里没有清单，其余文件照出。要用别的清单就用 `-ProfileCsv`。

只给某种设备的行在最前面多一个字段。有 3 行，都以 `CL_DEVICE_TYPE_CPU, ` 开头，只在 CPU 设备上运行（线性过滤那三个图像组）：

```
CL_DEVICE_TYPE_CPU, Images (Kernel CL_FILTER_LINEAR),images/kernel_read_write/test_image_streams CL_FILTER_LINEAR
```

以 `#` 开头的行是注释，`OpenCL-GL Sharing` 那一行就是注释掉的。第二列是不带扩展名的路径，产物里对应 `<路径>.exe`。

## 运行脚本

脚本 `tools/cts/run-opencl-cts.ps1` 在开发板上按快速清单逐项运行产出的测试程序，把结果写进 `results.csv`。一个进程只运行一组，全程串行。

### 运行脚本做的事

1. 读清单，挑出要运行的组。CPU 专用行、`OpenCL-GL Sharing` 组、包里没有对应 exe 的行、被 `-Filter` 排除的行都跳过，每行写一条原因。
2. 设 `OCL_ICD_FILENAMES` 指向被测的 ICD，运行一次 `clprobe -loader`，按各平台的 driver version 选出被测平台，设 `CL_PLATFORM_INDEX`。
3. 每组启动一个进程，参数取自清单第二列，工作目录取 exe 所在目录。超过 `-TimeoutSec` 时杀掉整个进程树。
4. 每组的 stdout、stderr 与 CTS 自己写的 JSON 各存一份，再把结果折成结果行追加到 `results.csv`。
5. 逐组打印一行结论，最后打印末行 `RESULT`。

给 `-Resume` 时，第 1 步选出的组里去掉 `results.csv` 里已经运行完的组，只运行剩下的，见[继续运行](#继续运行)。

### 运行脚本的用法

在开发板上运行。产物目录与 clprobe.exe 放在一起时不必给 `-ClProbe`：

```
pwsh -NoProfile -File C:\cts\run-opencl-cts.ps1 -CtsDir C:\cts\20261029-041929 -Icd C:\cts\bin\RusticlOpenCL.dll -ExpectDriver <被测 DLL 的提交号>
```

结果：每运行完一组打一行，例如 `003 Basic: Fail, 118 sub-tests, 3 failed, 12.410 s`；末行是 `RESULT groups=... platform="..." driver="..."`，退出码 0。测试失败不算脚本失败。`RESULT` 之后还有一行 `RUN-OPENCL-CTS: DONE`，有崩溃或超时时写成 `RUN-OPENCL-CTS: DONE (1 crash, 1 timeout; see logs)`。

脚本或输入出错时末行是 `RUN-OPENCL-CTS: FAIL (<原因>)`，退出码 1。选不出平台时这一行写出看到的每个平台的序号、名称与 driver version，这一次不运行任何测试。clprobe 自己失败、一个平台都没列出来时，这一行另写 clprobe 的退出码与 `TEST load`、`platforms`、`devices` 三项的结论，例如 `clprobe exits 1, TEST load FAIL`。

### 运行脚本的参数

| 参数 | 缺省 | 作用 |
|---|---|---|
| `-CtsDir` | 无，必给 | CTS 产物目录，含 `basic\`、`images\` 等模块目录与 `OpenCL.dll` |
| `-Icd` | 无，必给 | 被测实现的 DLL 全路径，写进 `OCL_ICD_FILENAMES` |
| `-ExpectDriver` | 无，必给 | 期望在被测设备的 driver version 里出现的提交号，写 10 位十六进制串 |
| `-Profile` | `<CtsDir>\opencl_conformance_tests_mesa.csv` | 快速清单 CSV |
| `-Filter` | 全部运行 | 只运行组名匹配这条正则的行，例如 `'Compute Info\|Basic\|API'` |
| `-TimeoutSec` | `5000` | 单组超时秒数，`0` 表示不限制。5000 与 mesa 的 G610 作业同值 |
| `-OutDir` | `<CtsDir>\run-<时间>` | 输出目录 |
| `-Append` | 关 | 结果接在已有 `results.csv` 后面。关时每次运行重写结果表 |
| `-Resume` | 关 | 继续运行 `-OutDir` 里中途停下的那一轮：`results.csv` 里已有组名一行的组跳过，其余组仍然运行。隐含 `-Append`，必须给 `-OutDir`。见[继续运行](#继续运行) |
| `-ClProbe` | 先找 `<CtsDir>\clprobe.exe`，再找它的上级目录 | `clprobe.exe` 的路径，用来列平台与 driver version |

`clprobe.exe` 由 `mesa\tests\build-tests.ps1 -Arch arm64` 编到 `mesa\tests\out\arm64\clprobe.exe`，用法见 [clprobe](../clprobe/README.md)。

### 继续运行

快速清单整遍要运行 8～12 小时。一轮中途停下时（手动停掉、开发板重启），用 `-Resume` 继续运行同一个输出目录，已运行完的组不重新运行。

在开发板上运行。`-OutDir` 指向要续的那一轮的输出目录，其余参数与原来那一轮相同：

```
pwsh -NoProfile -File C:\cts\run-opencl-cts.ps1 -CtsDir C:\cts\20261029-041929 -Icd C:\cts\bin\RusticlOpenCL.dll -ExpectDriver <被测 DLL 的提交号> -OutDir C:\cts\ocl\run-start -Resume
```

原来那一轮的 `-CtsDir`、`-Icd`、`-Profile`、`-Filter` 记在该目录 `run-info.txt` 的 `cts dir`、`icd`、`profile`、`filter` 几行。

继续运行按以下规则做：

- 已完成的组：`results.csv` 里有组名一行（`case` 等于组名、不带 `@`）的组。以 `#` 开头的行不算。一组运行完才把它的行写进 `results.csv`，被打断的那组一行都没有，因此它从头重新运行。
- 先按 `-Filter` 选组，再去掉已完成的组。
- 这次运行的结果接在已有结果后面，前面写一行 `# run <时间>`，与 `-Append` 相同。所有组都已完成时一组都不运行，`results.csv` 不动。
- 日志与 JSON 的序号按该组在选出的组里的位置编，已完成的组也占号。`-Profile` 与 `-Filter` 与原来那一轮相同时，每组的序号与原来相同，不会写到已完成组的日志上。被打断的那组用原来的序号重新运行，覆盖它残缺的日志。
- `run-info.txt` 不重写：空一行，追加这次运行的一段，这一段末行是 `resume     : <n> finished groups found in results.csv skipped, <m> to run`。
- `results.csv` 不存在或没有结果行时，等同全新运行，控制台打一行 `resume: results.csv has no result rows, running as a new run`。

结果：开头每个已完成的组打一行，例如 `done: 001 Compute Info: Pass (already in results.csv)`，接着打 `resume: <已完成组数> of <选出的组数> groups already in results.csv, <要运行的组数> to run`。`RESULT` 前一行写跳过了几组，例如运行完 24 组后停下的那一轮继续运行时是：

```
resume: skipped 24 finished groups already in results.csv, ran 36; RESULT counts every group in results.csv
```

继续运行时 `RESULT` 统计整份 `results.csv` 里的组，包括以前运行完的与这次运行的。`groups=` 等于开头 `profile:` 一行的组数时，这一遍就齐了。

这次运行的 ICD 的 sha256 与 `run-info.txt` 里记的不同时，脚本停下：不运行测试，不改输出目录里的任何文件，退出码 1。末行写出两边的值：

```
RUN-OPENCL-CTS: FAIL (ICD differs from the run being resumed: run-info.txt records sha256 <原来的值>, now <ICD 路径> has sha256 <这次的值>; results of two DLLs must not share one results.csv, use a new -OutDir)
```

原因：两个 DLL 的结果拼进同一张表，就分不清哪行是哪个实现运行的。换了 DLL 就用新的 `-OutDir` 从头运行。

### 平台怎么选

加载器会列出所有注册过的实现，驱动包安装后系统里可能同时注册两个 rusticl，因此不能假定平台序号。脚本的做法：

1. 用同样的环境运行 `clprobe -loader`，取每个平台的 `platform[<序号>] name=...` 与它第一个设备的 `driver version`。
2. 取 driver version 里含 `-ExpectDriver` 的那个平台，设 `CL_PLATFORM_INDEX`。rusticl 报的 driver version 形如 `26.0.8 (git-<提交号>)`，提交号就在括号里。
3. 没有匹配、或有两个以上匹配时停下：不运行测试，退出码 1，把看到的每个平台与 driver version 写进那一行 `FAIL`。

`clprobe -loader` 的原始输出另存一份 `clprobe-loader.txt`，平台对不上时先看它。

### 输出文件

| 文件 | 内容 |
|---|---|
| `results.csv` | 结果表，列是 `case,result,seconds`，与 Vulkan CTS 的相同。一组写完就追加一行以上的结果，中途停下也留得下已有结果。每次运行重写这个文件；给 `-Append` 或 `-Resume` 时接在已有结果后面，并在本次结果前写一行 `# run <时间>` |
| `skipped.txt` | 没有运行的组与原因，一行一条。已完成而被 `-Resume` 跳过的组不写在这里，写在控制台的 `done:` 行 |
| `run-info.txt` | 运行时间、主机、清单、ICD 的路径与 SHA256、选中的平台与 driver version、超时值、组数。`-Resume` 时追加一段，不重写 |
| `clprobe-loader.txt` | `clprobe -loader` 的原始输出 |
| `logs\<序号>-<组名>.out`、`.err` | 每组的 stdout 与 stderr。序号是该组在选出的组里的位置，从 001 起；组名里的空格与括号换成下划线 |
| `json\<序号>-<组名>.json` | CTS 自己写的结果（`CL_CONFORMANCE_RESULTS_FILENAME`）。崩溃与超时的组没有这个文件，这正是判据 |

> 注意：同一 `-OutDir` 重新运行会覆盖 `skipped.txt` 与 `run-info.txt`，`RESULT` 只统计本次运行。给 `-Append` 时 results.csv 里的同名 case 有多行，按 `# run` 行分段，一段是一轮。比对脚本 `tools/cts/compare-baseline.ps1` 要求每行三列（`case,result,seconds`），`# run` 行不是结果行，因此交比对用一轮一个文件，也就是不开 `-Append`。`-Resume` 例外：它不重写 `run-info.txt`，`RESULT` 统计整份结果表。

继续运行过的 `results.csv` 里有 `# run` 行，同一组只有一行组名行，可以整份交比对。比对之前去掉以 `#` 开头的行，另存一份：

```
Get-Content C:\cts\ocl\run-start\results.csv | Where-Object { -not $_.StartsWith('#') } | Set-Content C:\cts\ocl\run-start\results-compare.csv
```

### 结果取值与名字

`result` 一列取五个值之一：

| 取值 | 什么情况 |
|---|---|
| `Pass` | 这一组运行完，没有失败的子测试 |
| `Fail` | 至少一个子测试失败 |
| `NotSupported` | 最差的子测试是不支持：驱动报设备版本不够、扩展没有或功能不支持。按不失败算。整组一条结果都没运行出来时也取这个值 |
| `Crash` | 进程没有运行到总结行。死在某一条里时这一条记 `Crash`；死在初始化阶段时整组记 `Crash`。例外见本表下的说明 |
| `Timeout` | 超过 `-TimeoutSec` 被杀。被杀时正在运行的那一条也记 `Timeout` |

有的测试程序不经 harness，自己判扩展不支持后直接从 `main` 返回，只打一行 `<名字> is not supported on this device. Skipping test.`，没有总结行（例如 `test_spir` 判 `cl_khr_spir`）。这一行出现、没有总结行、没有正在运行的子测试且退出码是 0 时，整组记 `NotSupported`，这一组的进度行末尾写 `; test program skipped itself (exit 0): <原行>`。退出码不是 0 时仍记 `Crash`。

`case` 一列有两种行：

- `<组名>`：整组一行，取整组里最差的结果。名字取清单第一列，例如 `Images (clCopyImage 1D)`。这一行写这一组的秒数。
- `<组名>@<子测试>`：每个子测试一行，名字取 CTS 打的 harness 结果行，例如 `Basic@global_linear_id`。CTS 不打印单个测试的耗时，这些行的 `seconds` 留空。

结果名与 mesa 的基线清单一致，比对脚本能直接读 `panfrost-g610-fails.txt` 这类文件的原文。基线里两种子测试名都有，脚本两种都收：

- `Images (clCopyImage 1D)@1D` 这种是 harness 的结果行，名字就是测试名。
- `Basic@get_global_linear_id` 这种是测试自己打的一行，JSON 里没有它，只从 stdout 收。

整组在初始化阶段就失败或跳过时（stdout 只有 `SKIPPED 55 of 55 tests.` 这一类总结行，没有任何子测试的结果行），只写组名一行，不替 55 个测试各写一行。

### 跳过与超时

- 串行运行，因此 mesa 的 `panfrost-g610-single-thread.txt` 里占内存多的 6 个组本来就是一个一个运行，不需要另安排。
- 超时杀掉进程树，`logs\` 里留下被杀之前的 stdout，能看出停在哪一条。
- 程序输出英文，脚本的注释中文。

## 关掉的部分

CTS 缺省编所有互操作组。脚本关掉 GL、GLES 两组，Vulkan 一组只在给 `-Vulkan` 时打开，D3D 的三项只在给 `-D3D` 时打开其中两项：

| 组 | CMake 开关 | 缺省 |
|---|---|---|
| OpenGL 互操作 | `-DGL_IS_SUPPORTED=OFF` | 不编 |
| OpenGL ES 互操作 | `-DGLES_IS_SUPPORTED=OFF` | 不编 |
| Vulkan 互操作 | `-DVULKAN_IS_SUPPORTED=OFF` | 给 `-Vulkan` 时改为 `ON` |
| D3D10 互操作 | `-DD3D10_IS_SUPPORTED=OFF` | 不编，给 `-D3D` 也不编 |
| D3D11 互操作 | `-DD3D11_IS_SUPPORTED=OFF` | 给 `-D3D` 时改为 `ON` |
| D3D12 互操作 | `-DD3D12_IS_SUPPORTED=OFF` | 给 `-D3D` 时改为 `ON` |

开关的缺省值都是 `OFF` [参考: OpenCL-CTS 43111c0c7c7f/CMakeLists.txt:52-57]，脚本显式写一遍，把取值留在命令行里。D3D10 不用：本项目只做 D3D11 与 D3D12 的共享。

OpenGL 互操作组（`gl\test_gl.exe`）在 Windows 上链接 `opengl32`、`freeglut` 与 `glew32` 三个库 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/gl/CMakeLists.txt:3-10]，用 freeglut 建一个 512×512 的窗口取 GL 上下文 [参考: OpenCL-CTS 43111c0c7c7f/test_common/gl/setup_win32.cpp:59-67]。CTS 源码带 GLEW 的源码（`test_conformance\gl\GLEW\`，只在 MinGW 下编），不带 freeglut，本项目的工具链里也没有 ARM64 的 freeglut。打开这一组有两条路：取 ARM64 的 freeglut 库（要下载）；或者另写 CTS 补丁，把 `setup_win32.cpp` 的四处 glut 调用换成隐藏窗口加 WGL 建上下文，`gl_headers.h` 在 Windows 上改用 `GL\glew.h`，CMake 在 MSVC 下也编 `glew.c`（`GLEW_STATIC`）、只链 `opengl32`，约六七十行。快速清单里 `OpenCL-GL Sharing` 一行本身是注释掉的，运行脚本也按组名跳过它；打开之后还要另给一份含这一行的清单。

`extensions\cl_khr_dx9_media_sharing` 那组不是互操作开关控制的，照样编。它导入 `d3d9.dll` 与 `dxva2.dll`，两者都是系统 DLL。

## D3D 的两个程序

`-D3D` 把 `D3D11_IS_SUPPORTED` 与 `D3D12_IS_SUPPORTED` 设为 `ON`，多编出两个程序。两个程序用上游源码直接编，不需要补丁。

| 程序 | 源码目录 | 测什么 | 要开的 CMake 开关 |
|---|---|---|---|
| `test_d3d11.exe` | `test_conformance\d3d11\` | `cl_khr_d3d11_sharing`：D3D11 缓冲与 2D、3D 纹理的共享，设备、上下文与上下文属性表的查询项 | `D3D11_IS_SUPPORTED` |
| `test_cl_khr_external_semaphore_dx_fence.exe` | `test_conformance\extensions\cl_khr_external_semaphore_dx_fence\` | `cl_khr_external_semaphore_dx_fence`：D3D12 栅栏的导入、等待与信号，以及导出两项 | `D3D12_IS_SUPPORTED` |

- `test_cl_khr_external_semaphore_dx_fence.exe` 用 D3D12 建设备与栅栏 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/directx_wrapper/directx_wrapper.cpp:25]。设备不报 `cl_khr_external_semaphore` 或 `cl_khr_external_semaphore_dx_fence` 时是跳过：每个子测试打一行 `<扩展名> is not supported on this device. Skipping test.` 与 `<子测试名> test not supported`，总结行不计它们为通过或失败 [参考: OpenCL-CTS 43111c0c7c7f/test_common/harness/testHarness.h:156-165]。
- 设备报告了扩展串、但导入句柄类型里没有 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 时不是跳过，是失败：每个子测试打一行 `ERROR: Could not find CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR between the supported import types!` 与 `<子测试名> FAILED`，总结行按失败计，退出码 1 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/extensions/cl_khr_external_semaphore_dx_fence/semaphore_dx_fence_base.h:64-67]。
- 这个程序在默认适配器上按功能等级 12_0 建 D3D12 设备 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/directx_wrapper/directx_wrapper.cpp:25]：设备建不出来时抛出 `Failed to create DirectX 12 device` 一类的异常，子测试一个也不运行，总结行也不打印。本驱动在开发板上报的最高等级是 11_1，低于 12_0，这个程序因此在开发板上不能用；它没有在开发板上运行过 [推断]；D3D12 栅栏的导入与导出改由 `clinterop` 的 `extsema12` 判，见 [外部内存与同步的测试 › 开发板上核对信号量](../../opencl-features/external/testing.md#开发板上核对信号量)。
- `test_d3d11.exe` 建一个 256×256 的普通窗口与交换链 [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/d3d11/harness.cpp:194-205]，测试不 `Present`，窗口内容不绘制、静止。它自己枚举 DXGI 适配器，对每个能建出 D3D11 设备的适配器运行一遍。
- 两个程序都不在快速清单里，运行脚本不运行它们，要在开发板上直接运行。

### 运行参数

`test_cl_khr_external_semaphore_dx_fence.exe` 按 CTS 的 harness 解析参数 [参考: OpenCL-CTS 43111c0c7c7f/test_common/harness/testHarness.cpp:343-388]：

| 参数 | 作用 |
|---|---|
| 不给 | 运行全部子测试 |
| `<子测试名>`（可给多个，可用 `*`） | 只运行名字匹配的子测试，例如 `test_external_semaphores_signal_wait` |
| `--list` | 列出子测试名，不运行 |
| `-h`、`--help` | 列出参数与子测试名，不运行 |
| `-w`、`--wimpy` | 缩短的规模 |

子测试共 10 个：`test_external_semaphores_signal_wait`、`test_external_semaphores_signal_dx_cpu`、`test_external_semaphores_signal_dx_gpu`、`test_external_semaphores_cl_dx_interlock`、`test_external_semaphores_multiple_wait_signal`、`test_external_semaphores_export_dx_signal`、`test_external_semaphores_export_dx_wait`、`test_external_semaphores_dx_fence_negative_wait`、`test_external_semaphores_dx_fence_negative_signal`、`test_external_semaphores_dx_fence_query_properties`。

`test_d3d11.exe` 自己走一遍枚举与各项测试，子测试名不起筛选作用；`-h` 打印参数说明之后仍然运行全部。

### 开发板上的命令

在开发板上运行，工作目录取 exe 所在目录，`RUSTICL_FEATURES=d3d11` 打开 rusticl 的 D3D11 共享，两个程序都要：

```
$env:OCL_ICD_FILENAMES = 'C:\cts\bin\RusticlOpenCL.dll'
$env:RUSTICL_FEATURES = 'd3d11'
cd C:\cts\<产物目录>\d3d11
.\test_d3d11.exe
```

```
$env:OCL_ICD_FILENAMES = 'C:\cts\bin\RusticlOpenCL.dll'
$env:RUSTICL_FEATURES = 'd3d11'
cd C:\cts\<产物目录>\extensions\cl_khr_external_semaphore_dx_fence
.\test_cl_khr_external_semaphore_dx_fence.exe
```

只看某几项时把子测试名放在后面，例如 `.\test_cl_khr_external_semaphore_dx_fence.exe test_external_semaphores_export_dx_signal`。

判据：

- `test_d3d11.exe` 的总结行是 `PASSED <n> of <n> tests.`，末行是 `&&&& cl_khr_d3d11_sharing test PASSED`，退出码 0；有失败时打印 `***FAILED***` 并以退出码 1 结束，各条的结果行在它前面。
- `test_cl_khr_external_semaphore_dx_fence.exe` 的总结行是 `PASSED <运行数> of <运行数> tests.`；有失败时是 `FAILED <失败数> of <运行数> tests.`，各条的结果行在它前面，形如 `<子测试名> passed` 与 `<子测试名> FAILED`。分母是运行数，不是子测试总数：子测试共 10 个，跳过的（见上）不计入，全部运行时是 `10 of 10`，有跳过时小于 10 [参考: OpenCL-CTS 43111c0c7c7f/test_common/harness/testHarness.cpp:869]。
- 导出两项（`test_external_semaphores_export_dx_signal`、`test_external_semaphores_export_dx_wait`）失败时，先看 D3D12 一侧 `OpenSharedHandle` 的 `HRESULT`：本项目的 D3D12 用户态驱动无法建出共享栅栏时，这两项记在 D3D12 一侧。
- `test_d3d11.exe` 开一个 256×256 的静止窗口，不闪烁；其余程序不开窗口。
- 给 `-D3D` 时产物多两个 exe，每个 exe 所在目录里另有 `OpenCL.dll` 与 VC 运行库各一份，与其余程序相同。

## Vulkan 的两个程序

`-Vulkan` 把 `VULKAN_IS_SUPPORTED` 设为 `ON`，多编出两个程序，用上游源码直接编，不需要补丁。

| 程序 | 源码目录 | 测什么 | 构建期要的东西 |
|---|---|---|---|
| `test_vulkan.exe` | `test_conformance\vulkan\` | Vulkan 导出的内存与信号量在 OpenCL 一侧导入：缓冲、二维图像、API 一致性 | Vulkan 头文件（`VULKAN_INCLUDE_DIR`）；glslang 把 `vulkan\shaders\` 下的计算着色器编成 `.spv` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/vulkan/shaders/CMakeLists.txt:1-8] |
| `test_cl_khr_external_semaphore.exe` | `test_conformance\extensions\cl_khr_external_semaphore\` | Vulkan 导出的信号量在 OpenCL 一侧等待与信号 | Vulkan 头文件 |

- 两个程序都在运行时按名字装载 `vulkan-1.dll` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/vulkan_wrapper.cpp:96-104]，导入表里没有它，构建不要 Vulkan 的导入库。
- `test_vulkan.exe` 在 exe 所在目录的 `shaders\` 里找 `.spv` [参考: OpenCL-CTS 43111c0c7c7f/test_conformance/common/vulkan_wrapper/vulkan_utility.cpp:788-811、OpenCL-CTS 43111c0c7c7f/test_conformance/vulkan/test_vulkan_interop_buffer.cpp:124]，脚本把构建目录 `vulkan\shaders\` 下的 `.spv` 拷进产物的同名目录。
- 两个程序都不在快速清单里：CTS 另有一份 `opencl_conformance_tests_vulkan.csv`，只列 `cl_khr_external_semaphore` 一行，运行时要另给清单或直接运行。
- 本驱动的 OpenCL 信号量只收 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR` 一种句柄，不报 `cl_khr_external_semaphore_win32`（见[外部内存与信号量](../../opencl-features/external/README.md)）；两个程序里按不透明 Win32 句柄交接信号量的子测试按设备的报告跳过 [推断]。两个程序没有在开发板上运行过。

## 限制

| 限制 | 说明 |
|---|---|
| ARM64 档的 VC 运行库只有两个 | ARM64 的测试程序导入 `MSVCP140.dll` 与 `VCRUNTIME140.dll`，没有一个导入 `VCRUNTIME140_1.dll`（x64 档的测试程序导入它）。生成目录 `arm64\Microsoft.VC143.CRT\` 里那份 `vcruntime140_1.dll` 实际是 x64 映像（PE 0x8664），脚本按 PE 机器类型逐个核对，不会把它打进 ARM64 包 |
| 头文件取的是 Khronos 的 | 另开的工作树里没有 `mesa\src\`，因此 `CL_INCLUDE_DIR` 落到 `tools-dl` 的 OpenCL-Headers。两者都是 Khronos 的同一套头文件；要按 mesa CI 的做法就用 `-ClHeaders` 指到 mesa 源码树的 `include\` |
| 增量编译不跟踪头文件 | 本机 MSVC 没有英文语言包，`cl` 的 `/showIncludes` 行首前缀与 CMake 检测到的对不上，ninja 记不下头文件依赖。改了 CTS 源码的头文件要 `-Clean` 重编。脚本把这些噪声行从日志里去掉 |
| 构建期要 Python 3 | `.spvasm` 由 `assemble_spirv.py` 汇编。脚本用 PATH 上的 `python.exe`，版本写进 `build-info.txt` |
| CTS 写的 JSON 不是合法 JSON | `"cmd"` 一行是 exe 的完整路径，盘符后的反斜杠不转义（harness 打印 `cmd` 时直接 `%s`），严格解析会报 `Bad JSON escape sequence`。运行脚本按行取 `"results"` 块里的 `"<名字>": "<取值>"`，不用 JSON 解析器 |
| 一组被杀掉后要整组重新运行 | 一个进程只运行一组，结果表按组记录。超时或崩溃的组没有子测试级别的继续运行，重新运行就是整组再运行一遍 |
| 不开窗口 | 缺省构建的测试程序只在控制台输出，没有可见画面。`-D3D` 编出的 `test_d3d11.exe` 例外：开一个 256×256 的静止窗口，内容不绘制、不闪烁，见[D3D 的两个程序](#d3d-的两个程序) |

## 术语

- ICD 加载器：Windows 上的 `OpenCL.dll`，按注册表与 `OCL_ICD_FILENAMES` 找到各家的实现。
- 快速清单：mesa 在 RK3588 上运行的一组用例，比完整的必测清单短。
- 模块目录：CTS 源码 `test_conformance\` 下的一组用例，编成一个 `test_<模块>.exe`。
- 组：快速清单的一行，对应一个测试程序与一组参数，例如 `Images (clCopyImage 1D)`。
- 子测试：组里的一个测试名，例如 `1D`、`global_linear_id`。CTS 运行完一个测试打一行结果。
- 总结行：一组运行完时 CTS 打的最后几行，例如 `PASSED 4 of 4 tests.` 或 `SKIPPED 55 of 55 tests.`。没有这一行说明进程没走完。
