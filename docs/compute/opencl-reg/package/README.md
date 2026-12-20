---
id: CMP-REG-PKG
title: 打包
paths:
  - mesa/package-opencl.ps1
  - umdfwd/build-umdfwd.ps1
  - tools/build.ps1
---
# 打包

把 OpenCL 的三架构产物与三个测试探针收成一个包，并核对包里的每一件。

## 职责

- 负责：打包时收件，把 OpenCL 的各档产物收进驱动包。
- 负责：核对机器类型与导出，确认包里每一件的架构与导出表与预期一致。
- 不负责：组驱动包本身，归 [驱动包](../../../install/package/README.md)（`INS-PKG`）。
- 不负责：DLL 的导出表怎么定，归 [目标库与导出](../../rusticl-win/target/README.md)（`CMP-RCL-TGT`）。
- 依赖：`CMP-RCL`。要有产物才谈收件。
- 依赖：`CMP-REG-ARCH`。收哪几档实体、叫什么名字，由各架构的产物清单决定。
- 依赖：`INS-PKG`。包的结构与核对脚本在那一模块，本模块只提供 OpenCL 的收件与核对项。

## 包里的文件

包由 `mesa/package-opencl.ps1` 现出，缺省目录是 `mesa\out\<yyyyMMdd-HHmmss>-clpkg\`；`-OutRoot <目录>` 换这个父目录，包目录名不变。包里有八件，另加一份 `SHA256SUMS`。

| 包内文件 | 是什么 | 机器类型 | 大小（字节） |
|---|---|---|---|
| `RusticlOpenCL.dll` | ARM64X 垫片，两个视图各装同目录的一份实体 | ARM64X：原生视图 ARM64，ARM64EC 视图 x64 | 23,040 |
| `RusticlOpenCL_arm64.dll` | ARM64 实体，装给注册名的原生视图 | AA64 | 106,945,536 |
| `RusticlOpenCL_x64.dll` | x64 实体，装给注册名的 ARM64EC 视图 | 8664 | 140,952,064 |
| `RusticlOpenCL_x86.dll` | x86 实体，32 位进程直接装它，不经垫片 | 14C | 97,912,832 |
| `clprobe-arm64.exe` | ARM64 探针 | AA64 | 43,520 |
| `clprobe-x64.exe` | x64 探针 | 8664 | 50,688 |
| `clprobe-x86.exe` | x86 探针 | 14C | 39,424 |
| `build-info.txt` | 三份 `source.txt` 原文、mesa 提交、每件大小与 SHA256 | — | — |
| `SHA256SUMS` | `"<小写哈希>  <文件名>"`，覆盖包里除它自己以外的全部文件 | — | — |

七件二进制合计 345,967,104 字节（约 330 MiB），其中三份实体占 345,810,432 字节。`build-info.txt` 与 `SHA256SUMS` 不含在这个数里。

四件的命名与谁装谁见 [x64 与 x86](../multi-arch/README.md)（`CMP-REG-ARCH`）。垫片按自己所在目录装载实体，因此四件必须同目录，见 `umdfwd/shimcore.h`。

包里不放 Khronos ICD 加载器。加载器由 Windows 自带，有两份，进程按自己的位宽用其中一份，见 [ICD 注册](../icd/README.md)（`CMP-REG-ICD`）。

## 收件清单

| 包内文件 | 从哪来 |
|---|---|
| `RusticlOpenCL.dll` | 现编：`umdfwd\build-umdfwd.ps1 -Kind cl` 写进包目录 |
| `RusticlOpenCL_arm64.dll` | `mesa\out\<时间>-opencl\arm64\RusticlOpenCL.dll` |
| `RusticlOpenCL_x64.dll` | `mesa\out\<时间>-opencl\x64-panfrost\RusticlOpenCL.dll` |
| `RusticlOpenCL_x86.dll` | `mesa\out\<时间>-opencl\x86\RusticlOpenCL.dll`，改名 |
| `clprobe-<架构>.exe` | `mesa\tests\out\<arm64 或 x64 或 x86>\clprobe.exe`，改名 |
| `build-info.txt`、`SHA256SUMS` | 脚本写 |

- 三份实体缺省取 `mesa\out` 下时间戳最新的那一档。用 `-Arm64Dll`、`-X64Dll`、`-X86Dll` 可以指定别的档。
- 三个探针的父目录用 `-TestsDir` 指，缺省 `mesa\tests\out`。
- 缺一件就停，不生成驱动包。停时打印缺的那件的全路径。
- 三份实体旁必须有 `mesa\build-opencl.ps1` 写的 `source.txt`。`arch` 一行要与收件位置一致（`arm64`、`x64`、`x86`），`gallium` 一行要是 `panfrost`，不符或缺这两行就停。
- x64 档必须是只编 panfrost 的档（`-Gallium panfrost`）。带 llvmpipe 的档与它机器类型相同，按 `gallium` 一行拦下；原因见 [x64 与 x86](../multi-arch/README.md)。
- `dirty` 一行不为 0 时打一行 `WARNING`，包照出：实体含未提交的改动，`head` 一行不能完全说明它的源码。
- 三份实体的 `head` 不同只报警告，包照出：包里的三件应出自同一个 mesa 提交。

## 包的生成

```
pwsh -NoProfile -File mesa\package-opencl.ps1
```

- 包放在 `mesa\out\` 下。`-OutRoot <目录>` 换父目录，包目录仍是 `<时间>-clpkg`。
- 包目录名取当前时间。`-Stamp <名字>` 换掉时间部分，包目录名是 `<名字>-clpkg`。
- 同名包已存在时停下，打印那个目录。把旧包挪走，或换一个 `-Stamp` 再运行。
- 垫片的工作目录用 `-WorkDir` 指，缺省 `out\umdfwd\<包名>`。
- 脚本不改源码、不改 `build\`，只在包目录下新建文件。
- 核对期间包写在 `<包名>.partial`，八件齐、核对全过之后才改名成 `<包名>-clpkg`。半路停下的 `.partial` 目录不是包，命令用 `-OutRoot` 或 `-Stamp` 换一个名字就能重新运行。

结果：中间依次打印垫片的核对行与七件的 dumpbin 结果，末尾是八行的哈希表、一行件数与合计字节数，末行是包目录。

```
package-opencl: 8 files, 345967104 bytes (329.9 MiB)
output: mesa\out\20261029-054842-clpkg
```

## 核对项

脚本按下面的表核对包里每一件，任何一项不符就停，不写 `build-info.txt`。

| 核对项 | 判据 | 不符时 |
|---|---|---|
| 收件 | 六个源件齐（三份实体与三个探针），垫片构建成功 | 打印缺的件的全路径，退出码 1 |
| 机器类型 | 垫片含 `(ARM64X)`；实体与探针分别 AA64、8664、14C | 打印文件名、实读的 machine 行与期望式样 |
| 导出 | 垫片与三份实体都是那 3 个名字，且逐条相同（名字与顺序） | 打印该件的导出名单 |
| 依赖 | 只有系统 DLL 与 `api-ms-win-*` | 打印白名单外的名字 |
| 加载器 | 包里没有 `OpenCL.dll` | 停 |

- 导出名取 `dumpbin` 写在等号前的那一个。x86 实体上这一行是 `clGetPlatformInfo = _clGetPlatformInfo`，等号后的内部符号名不带 `@N`。
- 依赖白名单与 `mesa\tests\build-tests.ps1` 相同。Rust 的 std 静态链接后带 `bcryptprimitives.dll`；x64 实体另有 `ws2_32.dll`、`userenv.dll`、`version.dll`、`oleaut32.dll`，白名单见 `mesa/tests/build-tests.ps1`。
- `dumpbin /dependents` 把同一个依赖写两遍（导入目录与延迟导入各一遍），脚本去重后再判。
- 垫片的两个视图、导出与实体相同、没有转发项、导入只有 `kernel32.dll`，这些由 `umdfwd\build-umdfwd.ps1` 核。它失败时本脚本按垫片构建失败停下。

## 驱动包里的收件

`tools\build.ps1` 把这个包收进驱动包，七件二进制分两处放：

| 驱动包内位置 | 文件 | 后续 |
|---|---|---|
| `wddm\` | `RusticlOpenCL.dll` 与三份实体 | GPU 的 INF 用 `Gpu_CopyFiles` 装进 `%13%`；加载器按 `OpenCLDriverName` / `OpenCLDriverNameWow` 找它们 |
| `opencl\` | `clprobe-arm64.exe`、`clprobe-x64.exe`、`clprobe-x86.exe` | 不装进系统，板上从包目录直接运行 |

- 包目录用 `-OpenClPkg` 指；不给时取 `mesa\out` 下时间戳最新的 `<yyyyMMdd-HHmmss>-clpkg`。找不到、没有 `SHA256SUMS` 或缺件就停：INF 的 `CopyFiles` 与两个注册值写死了那四件的名字，见 `tools/build.ps1`。
- 收件前按包自己的 `SHA256SUMS` 逐件核对收进来的七件（垫片、三份实体、三个探针），有一件不符或清单里没有它就停。生成 OpenCL 包之后包目录里的件被替换时，驱动包因此不会照收，见 `tools/build.ps1`。
- 收件时再核一遍：垫片的两个视图与同目录实体逐条同名、导出不转发、导入只有系统 DLL（`Test-ShimDll`，与 ICD、UMD 的注册名同一套核对）；三份实体的机器类型是 AA64、8664、14C；x86 实体的导出与 ARM64 实体逐条相同，见 `tools/build.ps1`。
- `wddm\` 里出现 `OpenCL.dll` 时组包失败：加载器是系统组件，驱动包不带它，见 `tools/build.ps1`。
- 收件后打一行结论，`build-info.txt` 的 `opencl` 行写包目录与七件各自的大小，见 `tools/build.ps1`：

  ```
  opencl check: wddm\ carries RusticlOpenCL.dll (ARM64X shim) + 3 entities, no loader (the system one is used); opencl\ carries 3 clprobe
  ```

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `mesa/package-opencl.ps1` | 收件、核对的每一项、写 `build-info.txt` 与 `SHA256SUMS` |
| `umdfwd/build-umdfwd.ps1` | `-Kind cl` 现编垫片，包脚本调用它 |
| `tools/build.ps1` | `-OpenClPkg` 收包，组驱动包时再核一遍 |

## 测试

### 主机自测

按上面"包的生成"一节的命令运行一次，再核对三个反例各停在哪一条。反例的输入取 `mesa\out` 下现成的档：

| 反例 | 输入 | 停在哪一条 |
|---|---|---|
| 探针目录指到空目录 | `-TestsDir <空目录>` | 收件 |
| x86 位置给 x64 实体 | `-X86Dll mesa\out\<时间>-opencl\x64-panfrost\RusticlOpenCL.dll`（x64-panfrost 实体） | `source.txt` 的 `arch` 一行 |
| x64 位置给带 llvmpipe 的档 | `-X64Dll mesa\out\<时间>-opencl\x64\RusticlOpenCL.dll`（x64 的 llvmpipe 档） | `source.txt` 的 `gallium` 一行 |

三个反例的输出原文（`<空目录>` 是 `-TestsDir` 给的路径，`<x64-panfrost 档>`、`<x64 档>` 是 `mesa\out` 下对应档的目录）：

```
package-opencl.ps1: missing <空目录>\arm64\clprobe.exe
package-opencl.ps1: <x64-panfrost 档>\source.txt: arch line is 'x64', expected 'x86' (entity <x64-panfrost 档>\RusticlOpenCL.dll)
package-opencl.ps1: <x64 档>\source.txt: gallium line is 'llvmpipe', expected 'panfrost' (entity <x64 档>\RusticlOpenCL.dll; the x64 entity must come from mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost)
```

- 三个反例都在建包目录之前停下，`-OutRoot` 下既没有 `<包名>.partial`，也没有 `<包名>-clpkg`。

开发板上的判据是驱动包的总大小与装包耗时，与上一个包比较。步骤、预期结果与验证记录见 [testing.md](testing.md)。三个架构的装载判据见 [x64 与 x86](../multi-arch/README.md)（`CMP-REG-ARCH`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）、[驱动包](../../../install/package/README.md)（`INS-PKG`）
被依赖：[OpenCL 功能与互操作](../../opencl-features/README.md)（`CMP-FEAT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：为什么单独生成驱动包、先写 `.partial`、包内改名与附加文件的取舍。
- [testing.md](testing.md)：包与驱动包的正例、反例、板上步骤、预期结果与验证记录。
