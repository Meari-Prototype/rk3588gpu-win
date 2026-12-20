# ICD 注册的参考

- 文档号：`CMP-REG-ICD`。

本文件写编 Khronos 加载器的脚本用法、产物目录、脚本核对的每一项，以及板上系统加载器的现状读数。

加载器与头文件都取自 Khronos 的源码包，标签 `v2026.05.29`，解压在 `<工作区>\tools-dl\opencl-icd-loader\src\` 下。

## 板上系统加载器的现状

| 项 | `System32\OpenCL.dll` | `SysWOW64\OpenCL.dll` |
|---|---|---|
| 版本 | 3.0.6.0（Khronos OpenCL ICD Loader） | 3.0.6.0 |
| 机器类型 | AA64（ARM64X） | 14C（x86） |
| 大小 | 169,472 字节 | 66,560 字节 |
| 导出个数 | 123 | 123，名字与 `System32` 那份相同 |
| 所有者 | NT AUTHORITY\SYSTEM | NT AUTHORITY\SYSTEM |

- 开发板实测两份都在 WinSxS 里，属 Windows 组件。
- 两份的导出名单各 123 个名字，从开发板拷回后逐行比对。
- 开发板上没装微软的 OpenCL 与 OpenGL 兼容包（`D3DMappingLayers`），加载器的应用包这条路没有驱动。

## 编加载器的脚本

1. 在仓库根目录运行脚本：

   ```
   pwsh -NoProfile -File tools\opencl\build-icd-loader.ps1 -LoaderSrc <工作区>\tools-dl\opencl-icd-loader\src\OpenCL-ICD-Loader-2026.05.29 -HeadersSrc <工作区>\tools-dl\opencl-icd-loader\src\OpenCL-Headers-2026.05.29
   ```

   结果：末行是 `OPENCL-LOADER: OK <产物目录>`，退出码 0。三个架构各编一次，全程约 40～60 秒。

2. 要让自编的 x64 加载器带一份 ICD 运行一次电脑自测，加上两个参数：

   ```
   pwsh -NoProfile -File tools\opencl\build-icd-loader.ps1 -LoaderSrc <加载器源码> -HeadersSrc <头文件源码> -IcdDll mesa\out\20261028-054256-opencl\x64\RusticlOpenCL.dll -Clprobe mesa\tests\out\x64\clprobe.exe
   ```

   结果：多一段 `TEST … PASS`，末行仍是 `OPENCL-LOADER: OK`。

参数：

| 参数 | 缺省 | 用途 |
|---|---|---|
| `-LoaderSrc` | 必给 | 加载器源码目录，要有 `CMakeLists.txt`、`loader\` 与 `include\cl_khr_icd2.h` |
| `-HeadersSrc` | 必给 | OpenCL-Headers 的源码目录，要有 `CL\cl.h` 与 `CL\cl_icd.h` |
| `-Arch` | `arm64`、`x64`、`x86` | 要编哪几个架构 |
| `-OutDir` | `out\opencl-loader\<时间>` | 产物目录。`out\` 不进版本管理 |
| `-BoardExportList` | `<开发板证据目录>\6-opencl-sys32-exports.txt` | 开发板上系统加载器的导出名单。文件不在时跳过这一项，打印 `INFO` 说明找的是哪个路径 |
| `-IcdDll`、`-Clprobe` | 不给 | 两个都给时运行电脑自测。`-IcdDll` 要给 x64 的 ICD |

脚本不改加载器源码。它从源码的 `CMakeLists.txt` 读加载器版本与 `CL_TARGET_OPENCL_VERSION`，读不到就停并写出读不到的宏名。

## 产物目录

```
out\opencl-loader\<时间>\
  build-icd-loader.txt        完整日志
  build-<架构>.cmd            各架构实际执行的命令，引查用
  icd_cmake_config.h          生成的头文件：Windows 上没有 secure_getenv，两个宏留空
  source.txt                  源码标签、两个源码包的大小与 SHA256、加载器版本
  arm64\  x64\  x86\
    OpenCL.dll                自编加载器，版本 3.1.0.0
    OpenCL.lib                导入库，测试程序链接它
    OpenCL.res                版本资源
    build.txt                 该架构的编译与链接输出
    dumpbin-headers.txt       `dumpbin /headers` 原文
    dumpbin-exports.txt       `dumpbin /exports` 原文
    dumpbin-dependents.txt    `dumpbin /dependents` 原文
    exports-vs-board.txt      与板上名单的差别：多出的名字、缺少的名字
  pctest\                     电脑自测的临时目录，`-IcdDll` 与 `-Clprobe` 给了时才有
```

## 脚本核对的项

| 项 | 判据 | 不合格时的输出 |
|---|---|---|
| 输入 | 源文件、`OpenCL.def`、`OpenCL.rc`、`include\cl_khr_icd2.h`、`CL\cl.h`、`CL\cl_icd.h` 都在 | `OPENCL-LOADER: FAILED: missing input path: <路径> (kind <项> …)` |
| 版本 | `CMakeLists.txt` 里读得到三个版本号与 `CL_TARGET_OPENCL_VERSION` | `cannot read <宏名> from <路径>`，退出码 1 |
| 机器类型 | `dumpbin /headers` 分别报 AA64、8664、14C | `<架构> machine type is <实测>, want <期望>` |
| 导出名 | 不带修饰：不以 `?`、`_`、`@` 开头，不带 `@数字` | `<架构> exports decorated names …` |
| 导出表一致 | 三个架构的导出名逐条相同、顺序相同 | `export list of <架构> differs from <第一个架构>` |
| 依赖 | 只有系统 DLL 与 `api-ms-win-*` | `<架构> imports non-system DLL(s): …` |
| 版本资源 | `FileVersion` 是 3.1.0.0，`ProductName` 是 `Khronos OpenCL ICD Loader` | 写出实测值 |
| 电脑自测 | 末行 `RESULT … fail=0`，平台列表里有 `rusticl` | 写出实测的 `RESULT` 行或缺少 rusticl 平台 |

与板上名单的比较只用来报差别，不判失败：多出来的函数是加载器版本较新的部分，测试程序在板上不能调用它们。

## 与板上系统加载器的差别

- 自编的版本是 3.1.0.0，三个架构各有 124 个导出；开发板上那份是 3.0.6.0，有 123 个。
- 多出来的一个是 `clGetKernelSuggestedLocalWorkSize`，三份自编产物都有它，开发板上两份都没有。测试程序不能调用它。
- 三个架构的导出名与板上那份一致，没有缺少。

## 电脑自测

1. 脚本把自己编的 `x64\OpenCL.dll` 与 x64 的 `clprobe.exe` 拷进 `pctest\`。
2. 脚本设 `OCL_ICD_FILENAMES` 指一份 x64 的 ICD，设 `RUSTICL_ENABLE=llvmpipe`，运行 `clprobe.exe -loader`。
3. 判读：末行是 `RESULT pass=6 fail=0 exit=0`，平台列表里有 `rusticl`。

输出原文的关键行：

```
  TEST load PASS
  TEST platforms PASS
  TEST devices PASS
  TEST context PASS
  TEST build PASS
  TEST vecadd PASS
  RESULT pass=6 fail=0 exit=0
```

> 注意：电脑上原有的其它平台会一起列出来，例如 NVIDIA 的 CUDA 平台与 Intel 的平台。判据只看 `fail=0` 与列表里有 `rusticl`，不要按平台个数判。
>
> 注意：电脑上别的厂的 ICD 偶尔会在列设备时结束进程，输出里就没有末行。脚本只在"没有 `RESULT` 行"时重试一次，并打一行 `INFO`；两次都没有才判失败。

## 源码与许可

| 项 | 内容 |
|---|---|
| 加载器 | Khronos `OpenCL-ICD-Loader`，Apache-2.0，标签 `v2026.05.29`，`OpenCL-ICD-Loader-v2026.05.29.tar.gz` 115,091 字节，SHA256 `48fd0c5181db7cd046f4f731d5955694892e10998d49d09ee0d997e7e04fd939` |
| 头文件 | Khronos `OpenCL-Headers`，Apache-2.0，同一标签，`OpenCL-Headers-v2026.05.29.tar.gz` 89,035 字节，SHA256 `d9e6c48357de5002da11ce45de600e0c3ffe6ab4f628a3b9fe2b38603161658a` |

源码包在 `<工作区>\tools-dl\opencl-icd-loader\`，解出的目录在它的 `src\` 下。`tools\opencl\build-icd-loader.ps1` 按解出目录名里的标签找到同一标签的源码包，把它的大小与 SHA256 记进产物的 `source.txt`（`tarball` 两行），不与上表比较，也不核对解出的目录与源码包是否一致。核对来源时，把 `source.txt` 的 `tarball` 两行与上表逐项对照。许可原文在两个解出目录的 `LICENSE` 文件里 [参考: OpenCL-ICD-Loader v2026.05.29/LICENSE、OpenCL-Headers v2026.05.29/LICENSE]。

## 排障

| 现象（原文） | 原因 | 处理 |
|---|---|---|
| `fatal error C1083: 无法打开包括文件: "cl_khr_icd2.h"` | 少了加载器自己的 `include\` 目录 | 脚本已把 `<加载器源码>\include` 加进 `/I`；手工编时自己加 |
| `LNK2019: 无法解析的外部符号 __imp_RegOpenKeyExA` 与 `__imp_StringFromGUID2` | 上游 `CMakeLists.txt` 只链 `cfgmgr32` 与 `runtimeobject`，用 `cl` 直接链接时缺 `advapi32` 与 `ole32` | 脚本的链接命令里带 `advapi32.lib` 与 `ole32.lib` |
| `error LNK2001` 列出所有 `cl*` 符号 | `icd_dispatch.c`、`icd_dispatch_generated.c` 没编过（缺头文件时只报警告以外的错误，链接才暴露） | 看该架构的 `build.txt` 里有没有 `C1083`，把 `/I` 目录补齐后重新运行 |
