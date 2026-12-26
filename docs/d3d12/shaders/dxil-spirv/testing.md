# dxil-spirv 接入的测试

上级：[dxil-spirv 接入](README.md)。来源与命令见 [reference.md](reference.md)。

## 电脑上的检查

单测在 x64 档运行，测试名 `D12-DXIL-DXSPV`，套件 `d3d12`。它随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

结果在构建目录的 `meson-logs\testlog.txt`。通过时该用例的输出含：

```
dxil_spv_get_version: 2.77.0
d3d12_dxil_spirv_smoke_test: PASS (0 checks failed)
```

ARM64 档编译驱动，不运行单测。交叉构建的产物不能在这台 x64 电脑上执行。

复制结果另用 `-Check` 核对，末行须为 `subprojects ok`。命令见 [reference.md](reference.md)。

## 单测的用例

| 用例 | 输入 | 核对 |
|---|---|---|
| 版本 | 调用 `dxil_spv_get_version`，不另造版本号 | 主版本 2，次版本 77，与头文件的 `DXIL_SPV_API_VERSION_MAJOR`、`DXIL_SPV_API_VERSION_MINOR` 相同 |
| 七个选项 | 头文件枚举的七个取值，逐个传给 `dxil_spv_converter_supports_option` | 每个返回 `DXIL_SPV_TRUE` |

- 本测试不接收系统或硬件传入的结构，没有开发板实测的字段。选项取值是头文件里的枚举，不是另行设想的整数。
- 任一选项返回假时，标准错误写出选项名、枚举值与返回值，进程退出码为 1。

## SM 5 着色器经运行时转出的 DXIL 的离线翻译与中止拦截

单测 `d3d12_dxil_board_test`（测试名 `D12-DXIL-DXSPV (board)`，名称沿用开发板原件的那一版；套件 `d3d12`、`d3d12-dxil`，x64 档）的输入在运行时现做，仓库里不存着色器二进制（mesa 树 `src/panfrost/d3d12/tests/d3d12_test_gemm.c`）：自写的分块矩阵乘 HLSL 经本机 fxc（`d3dcompiler_47.dll`）编成 `cs_5_0` 的 DXBC 容器，再经本机 `dxilconv.dll` 转成 `cs_6_0` 的 DXIL 程序，即 D3D12 运行时处理应用交来的 SM 5 DXBC 的路径。命令行第一个参数给出一个已存在的目录时，两份 SPIR-V 另写进该目录（`gemm-dxil.spv`、`gemm-dxbc.spv`）。只编这一个目标再直接运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -DriverDir driver -Target "d3d12_dxil_board_test"
& "<x64 构建目录>\src\panfrost\d3d12\tests\d3d12_dxil_board_test.exe"
```

末行 `d3d12_dxil_board_test: PASS (0 checks failed)`，退出码 0。标准错误里有一行 `Assertion failed: d3d12_dxil_board_test: expected assertion (guard check)`，是用例 3 有意触发的断言。本机缺这两个 DLL 或编译、转换失败时只跑拦截本身一项，标准输出写 `SKIP gemm cases: <原因>`，末行 `d3d12_dxil_board_test: SKIP (<原因>)`，退出码 77（meson 记为跳过，不算失败）。

现编的着色器照开发板上 DirectML 的 GEMM 着色器的形状写（那份原件是 DirectML 运行时生成的微软二进制，不入库）：`numthreads` 16×8×1，u0～u3 四个原始 UAV，b0 的常量缓冲，两段 2048 字节的 TGSM，含 `udiv`，经 `dxilconv` 转成 DXIL 后是 `dx.op.binaryWithTwoOuts`（UDiv）。开发板原件的读数（DXBC 8840 字节、6 条 `udiv`；DXIL 7696 字节）见本文件的 git 历史。

根签名与开发板上 DirectML 的 GEMM 同形：1.2 版，参数 0 是 u0 起 4 个 UAV 的描述符表（范围 Flags 3），参数 1 是 b0 的 60 个根常量。

| 用例 | 输入 | 核对 |
|---|---|---|
| DXIL 程序 | 现编的 DXIL 程序经计算入口 | 入口 `main`，工作组 16×8×1，UAV 4 个、CBV 1 个，SPIR-V 有名为 `UDiv`、`UMod` 的辅助函数，两者 `OpFunction` 的返回类型是 `OpTypeInt 32 0`（没打补丁 0002 而翻译库关掉断言时，同名函数的返回类型是结构体，只核名字查不出来） |
| DXBC 容器 | 现编容器的 `SHEX` 令牌流经 DXBC 入口，两组签名 0 项 | 工作组 16×8×1 |
| 拦截本身 | 保护区内调用 `abort()`、C 运行库的 `_wassert`、嵌套、两个线程同时在保护区内、应用先装了 SIGABRT 处理函数 | 每次回 1、进程继续；嵌套只回内层；另一线程先中止离开后本线程的中止仍拦得住；保护区外处理函数是原来的那个（`SIG_DFL` 或应用的），应用的处理函数在本线程被拦下时不被调用 |
| 翻译中止 | 测试钩子在解析、建转换器、转换三步里各调用一次 `abort()`，DXIL 与 DXBC 两个入口 | 翻译返回失败，原因含 `aborted in parse` 或 `aborted in convert` 与哈希；连续两次在转换一步中止时日志只有一行 `aborted in convert`，原因写明 `the parsed blob and converter objects are leaked`；之后同一线程仍然正常译出 |
| 跨过 C++ 栈帧 | `d3d12_dxil_board_test_cpp.cpp`：保护区内的函数带一个有析构函数的局部对象，往下调两层（每层各一个）后 `assert(false)` | 拦截返回 1、进程继续、之后同一线程仍然正常译出 GEMM；三个局部对象执行了析构的个数只记录（x64 实测 0 个：`longjmp` 越过的帧没有执行析构） |
| 落盘次序 | `RK_D3D12_DUMP_SHADERS=1`、`RK_D3D12_DUMP_DIR` 指向 `%TEMP%\d3d12_dxil_board_test-<进程号>\` 下的临时目录、转换一步中止 | `.dxil`（DXBC 入口是 `.dxbc`）已写进该目录且与输入相同，`written to` 行在 `convert failed` 行之前，`.spv` 不创建；翻译成功时 `.spv` 写进同一目录；用例结束时临时目录删掉 |

`RK_D3D12_DUMP_DIR` 的目录须已存在（驱动不建目录，目录不存在时 `CreateFileA` 失败，日志写出路径与 `GetLastError`），且只支持 ANSI 路径（驱动以 `GetEnvironmentVariableA` 读取、以 `CreateFileA` 打开）。

翻译库没打补丁 0002 时，DXIL 程序那一项失败为 `convert failed: ... the translation library aborted in convert`，标准错误先有翻译库的断言行 `Assertion failed: getTypeClass(scalarTypeId) == OpTypeInt || getTypeClass(scalarTypeId) == OpTypeFloat, file ...SpvBuilder.h, line 198`，进程不结束，之后的用例仍然正常运行。

两份 SPIR-V 用 Vulkan SDK 的验证器核对（文件取自上面第一个参数给出的目录）：

```
"C:\VulkanSDK\1.4.363.0\Bin\spirv-val.exe" --target-env vulkan1.3 --scalar-block-layout <.spv>
```

两份都没有输出、退出码 0。`vulkan1.2` 不适用：翻译库产出 SPIR-V 1.6。

编译到 Mali 二进制在 `d3d12_shader_compile_test`（`D12-DXIL-HOOK`）的 3f 项：同样现编的两份着色器在同一根签名下经 PanVK 编成非空的二进制，工作组 16×8×1，共享内存不少于 4096 字节；本机缺 DLL 时这一项写一行 `SKIP 3f GEMM built at run time: <原因>`，不计失败。

## 开发板上的检查

本模块不增加运行时入口，也不改变 `OpenAdapter12` 以外的导出。驱动体积与导出见 [reference.md](reference.md)。

翻译 SM 5 着色器转出的 DXIL 的判据：两个架构 `RK_D3D12_LEVEL=11_0` 下运行 `dmlprobe`（[DirectML 的测试](../../system-layers/directml/testing.md)），末行 `fail=0`，标准错误没有 `Assertion failed` 行。

ARM64 的拦截路径（共享 `ucrtbase.dll`，`setjmp` 走 `_setjmpex`，`longjmp` 按 ARM64 的展开信息退帧）没有在电脑上验证：电脑是 x64，单测只在 x64 档编译运行，x64 Windows 不能执行 ARM64 程序。它在开发板上随 `dmlprobe` 与驱动的翻译路径一起核对。
