# 实际程序的构建参考

- 文档号：`CMP-CTS-APPS`。

本文件写编 clinfo、clpeak、CLBlast 三个实际程序的脚本参数、产物目录、脚本核对的每一项、已知限制与排障。

三个程序的源码是 Khronos 与开源项目的源码包，解压在 `<工作区>\tools-dl\opencl-apps\` 下各自目录里，不改动。产物也放在这个目录下，不进版本管理。

## 编法

1. 在仓库根目录运行脚本，编 ARM64 档：

   ```
   pwsh -NoProfile -File tools\opencl\build-apps.ps1 -App all -Arch arm64
   ```

   结果：末行是 `OPENCL-APPS: OK <工作区>\tools-dl\opencl-apps\pkg-arm64`，退出码 0。

2. 把 `-Arch arm64` 换成 `-Arch x64` 再运行一次，得到在电脑上运行的那一档。结果：末行是 `OPENCL-APPS: OK …\pkg-x64`，退出码 0。

3. 只编其中一个程序时，把 `-App all` 换成 `-App clinfo`、`-App clpeak` 或 `-App clblast`。结果：产物目录里其余程序不动。

> 注意：脚本要能写 `<工作区>\tools-dl\`，那是仓库外的下载目录。它不下载任何文件，不写注册表，不访问开发板。

## 参数

| 参数 | 缺省 | 用途 |
|---|---|---|
| `-App` | `all` | 要编哪个程序：`clinfo`、`clpeak`、`clblast` 或 `all` |
| `-Arch` | `arm64` | 目标架构：`arm64` 或 `x64` |
| `-AppsDir` | `<工作区>\tools-dl\opencl-apps` | 源码包与产物所在的目录 |
| `-ClHeaders` | `<工作区>\tools-dl\opencl-icd-loader\src\OpenCL-Headers-*` 最新的一份 | Khronos 的 C 头文件目录，其下有 `cl.h`。一项实测：`OpenCL-Headers-2026.05.29` |
| `-LoaderDir` | 在 `<仓库根目录>\out\opencl-loader\*`（及同级工作树）里取含 `<Arch>\OpenCL.lib` 的最新一份 | 加载器产物目录，脚本链接其中的导入库 |
| `-PkgRoot` | `<AppsDir>\pkg-<Arch>` | 产物目录 |
| `-BuildRoot` | `<AppsDir>\build-<Arch>` | 构建目录。日志写到它下面的 `build-apps.txt` |
| `-Jobs` | 逻辑核数的一半 | 并行编译作业数 |
| `-Clean` | 不给 | 删掉构建目录，从头配置和编译 |

脚本每次都打印它选中的加载器目录与头文件目录。加载器产物带时间戳，缺省按最新一份取，要看用的是哪一份就读这一行。

## 产物目录

```
pkg-<arch>\
  clinfo.exe                设备与平台信息，C 程序
  clpeak.exe                算力与带宽，C++ 程序，只含 OpenCL 后端
  clblast.dll               CLBlast 库，客户端运行时用
  clblast_client_xgemm.exe  CLBlast 的性能客户端，做 xgemm 一个例程
  build-info.txt            英文键值行：三个程序的标签、编译器与 CMake 版本、加载器与头文件来源、没编的部分
```

- 产物直接写在 `pkg-<arch>\` 里，不带时间戳：板上脚本按这个目录找程序，重编就覆盖。
- `build-info.txt` 由脚本每次重写。内容是英文键值行：这份文件随产物拷到板上，经 ssh 读中文会乱码。它记的警告数是本次构建打印的：增量构建时是 0，不能当成"这个程序零警告"的判据。
- 加载器 `OpenCL.dll` 不在产物目录里。板上用 `System32` 那份（ARM64X，x64 模拟进程与原生 ARM64 进程都走它），产物里再放一份会让程序装到另一份加载器。
- CRT 编成静态的（`/MT`），产物目录里不带 VC 运行库。

两档产物的体积：

| 文件 | arm64 | x64 |
|---|---|---|
| `clinfo.exe` | 314,880 字节 | 320,000 字节 |
| `clpeak.exe` | 815,616 字节 | 856,064 字节 |
| `clblast.dll` | 4,939,776 字节 | 6,020,096 字节 |
| `clblast_client_xgemm.exe` | 579,072 字节 | 614,912 字节 |

## 脚本核对的项

| 项 | 判据 | 不合格时的输出 |
|---|---|---|
| 工具链 | `vcvarsall.bat`、`cl.exe`、`cmake.exe`、`ninja.exe`、`dumpbin.exe` 都找得到 | `OPENCL-APPS: FAIL (tool not found: …)` |
| 头文件 | `-ClHeaders` 下有 `cl.h` | `OpenCL C headers not found (give -ClHeaders …)` |
| 加载器导入库 | `<LoaderDir>\<Arch>\OpenCL.lib` 存在，且 `dumpbin /headers` 报的机器类型与目标一致 | `OpenCL import library not found: …`、`OpenCL.lib is not x64: 0x014C, want 0x8664, <库路径>` |
| 源码 | 要编的程序在 `-AppsDir` 下解开了；编 clpeak 还要 OpenCL-CLHPP | `<程序> source not found under …` |
| 机器类型 | 每个产物是 AA64 或 8664 | `<文件> machine 0x14C, want 0x8664 (x64)` |
| 依赖 | 每个产物只导入系统 DLL、`OpenCL.dll`，客户端另可导入 `clblast.dll` | `<文件> imports non-system DLL(s): …` |
| 末行 | 全部成功时 `OPENCL-APPS: OK <产物目录>` | `OPENCL-APPS: FAIL (<原因>)`，退出码 1 |

依赖白名单里的系统 DLL 有 `kernel32`、`user32`、`gdi32`、`advapi32`、`shell32`、`shlwapi`、`ole32`、`oleaut32`、`setupapi`、`version`、`winmm`、`bcrypt`、`crypt32`、`rpcrt4`、`powrprof`、`dbghelp`、`cfgmgr32`、`runtimeobject`、`combase`、`dxgi`、`msvcrt`、`ucrtbase` 与 `api-ms-win-*`。出现别的名字说明把编译机上的东西链了进来，拷到板上会无法启动。

## 每个程序怎么编的

| 程序 | 编法 | 关键取值 |
|---|---|---|
| clinfo | 直接用 `cl` 编一个 C 文件 | 上游只有 nmake 用的 `Makefile.win`。这里直接给 `cl`，不走 CMake。`CL_TARGET_OPENCL_VERSION` 由 `src\ext.h` 定成 220 |
| clpeak | CMake + Ninja | 只开 `CLPEAK_ENABLE_OPENCL`；`Vulkan`、`CUDA`、`ROCm`、`Metal`、`oneAPI`、`CPU`、`ONNX`、`CoreML`、`LiteRT` 与 `GUI` 一律 OFF |
| CLBlast | CMake + Ninja | `BUILD_SHARED_LIBS=ON`、`CLIENTS=ON`、`TESTS=OFF`、`TUNERS=OFF`、`SAMPLES=OFF`、`OPENCL=ON`、`CUDA=OFF` |

- clpeak 的 CMake 缺省会挑 VS 里的 `clang-cl`（理由是 CPU 后端的 dtype 覆盖）。这里把 CPU 后端关掉，并把编译器钉成 `cl`：三个程序用同一套编译器，警告的来源才一致。
- CLBlast 的 `SAMPLES` 会在配置期从网上下载 `opencl.hpp`，这里用 `-DSAMPLES=OFF` 关掉。它的 `TESTS` 要与参考 BLAS 库比对，本项目没有，同样用 `-DTESTS=OFF` 关掉。正确性由一致性测试集与 `clinterop` 判。
- 两个 Khronos 源码包各给一半头文件，脚本把它们拼到 `<BuildRoot>\cl-include\CL\`：`cl.h` 等 C 头来自 OpenCL-Headers，`opencl.hpp` 来自 OpenCL-CLHPP。原因是 clpeak 的 `<CL/opencl.hpp>` 与被它包含的 `<CL/cl.h>` 要在同一个 include 根下，CMake 的 `FindOpenCL` 只接受一个目录。

## 电脑上运行一次的读数

x64 档在电脑（NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770）上运行过。输出原文不进版本管理。关键行：

```
Number of platforms                               2
  Platform Name                                   NVIDIA CUDA
  Platform Name                                   Intel(R) OpenCL Graphics
```

```
Backend: OpenCL
  Platform 0: NVIDIA CUDA
    Device 0: NVIDIA GeForce RTX 4070 SUPER
      Single-precision compute
        float    : 34.8 TFLOPS
      Global memory bandwidth
        float    : 405 GB/s
```

```
      256;      256;      256;      101;      111;      111;      256;      256;      256;        0;        0;        0;     2.00;     2.00;     0.05;    656.6;     20.6
```

第三段是 `clblast_client_xgemm.exe -m 256 -n 256 -k 256 -runs 2` 的结果表：三列依次是毫秒、GFLOPS、GB/s。表中数字是那台电脑的 GPU 的，板上不会相同。

## 已知限制

- 三个程序都没有可见画面：clinfo 只打印，clpeak 与 CLBlast 客户端也只打印，不开窗口。
- clpeak 只编 OpenCL 后端，另外九个后端与图形界面都没有编。板上要看的是 OpenCL 实现的算力。
- CLBlast 只编库与 xgemm 一个客户端。其余四十多个客户端是同一套代码换一个例程，要用时在构建目录里加目标：`cmake --build <BuildRoot>\clblast --target clblast_client_<例程>`。
- 板上运行时用 `System32\OpenCL.dll`。电脑上运行时那份加载器要在 `System32` 或程序旁边：电脑的 `System32` 里通常有显卡驱动装的加载器，没有时才把 `-LoaderDir` 里同架构的那份拷到程序旁边。
- 板上的 x64 档是模拟执行：它经 ARM64X 垫片装 `System32` 的加载器，与原生 ARM64 进程走同一份。哪份实体被装上，看 `clprobe` 的模块行。

## 排障

| 现象（原文） | 原因 | 处理 |
|---|---|---|
| `error C2065: "platform": 未声明的标识符`，位置在一个明明写了这个成员的头文件里 | 源码是 UTF-8 无 BOM，注释里有 `…` 这类字符。MSVC 按本机代码页（936）解析时，这几个字节连同换行一起被丢弃，下一行的声明就丢了 | 脚本用 `CL` 环境变量给每个编译单元加 `/utf-8` |
| `warning C4530: 使用了 C++ 异常处理程序，但未启用展开语义` | 把 `/utf-8` 写进了 `CMAKE_CXX_FLAGS`，把 CMake 给 MSVC 的缺省项（`/EHsc` 等）顶掉了 | 用 `CL` 环境变量，不覆盖 `CMAKE_CXX_FLAGS` |
| `Could NOT find OpenCL` 或找不到 `CL/opencl.hpp` | 头文件目录或导入库没给对，或者 OpenCL-CLHPP 没解出来 | 看脚本打印的 `headers` 与 `include` 两行；手工编时同时给 `-I<cl-include>` 与 `OpenCL.lib` |
| `OPENCL-APPS: FAIL (OpenCL.lib is not x64: 0x014C, want 0x8664, <库路径>)` | 取到了别的架构的加载器产物，或者 `-Arch` 与 `-LoaderDir` 不配 | 换 `-LoaderDir` 或按对应的架构重编加载器（`tools\opencl\build-icd-loader.ps1`） |
| `clpeak: preferring clang-cl …` 出现在配置输出里 | 有人手工配置时没钉编译器 | 本脚本已给 `-DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl` |
| CLBlast 配置输出 `Could NOT find clBLAS nor a CPU BLAS` | 本项目没有参考 BLAS 库 | 只影响客户端与参考结果的比对，编得出来、能运行，判性能不受影响 |

## 源码与许可

| 程序 | 标签 | 源码目录 | 许可 |
|---|---|---|---|
| clinfo | `3.1.26.09.26` | `tools-dl\opencl-apps\clinfo\src\clinfo-3.1.26.09.26` | CC0-1.0，见该目录的 `legalcode.txt` |
| clpeak | `3.0.4` | `tools-dl\opencl-apps\clpeak\src\clpeak-3.0.4` | Apache-2.0，见该目录的 `LICENSE` |
| CLBlast | `1.7.0` | `tools-dl\opencl-apps\CLBlast\src\CLBlast-1.7.0` | Apache-2.0，见该目录的 `LICENSE` |
| OpenCL-CLHPP | `v2026.05.29` | `tools-dl\opencl-apps\OpenCL-CLHPP\src\OpenCL-CLHPP-2026.05.29` | Apache-2.0，见该目录的 `LICENSE.txt` |
| OpenCL-Headers | `v2026.05.29` | `tools-dl\opencl-icd-loader\src\OpenCL-Headers-2026.05.29` | Apache-2.0，见该目录的 `LICENSE` |

OpenCL 的导入库来自本项目的 Khronos 加载器（`tools\opencl\build-icd-loader.ps1` 编出），用法与来源见 [ICD 注册的参考](../../opencl-reg/icd/reference.md)（`CMP-REG-ICD`）。
