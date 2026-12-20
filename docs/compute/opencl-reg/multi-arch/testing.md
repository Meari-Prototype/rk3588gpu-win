# x64 与 x86 的测试

- 文档号：`CMP-REG-ARCH`。

本文件写三个架构的加载测试。内容分三部分：电脑上能核到哪一步、板上按编号步骤判什么、预期结果与验证记录。

## 电脑上

| 项 | 覆盖什么 | 怎么运行 |
|---|---|---|
| 三份实体的导出面 | 机器类型 AA64、8664 与 14C；导出正好 3 个、不带修饰、逐条相同；依赖只有系统 DLL | OpenCL 包脚本已代核，核对项见 [打包](../package/README.md#核对项)（`CMP-REG-PKG`） |
| 垫片两个视图 | 两个视图各 3 个导出、不转发、导入只有 `kernel32.dll`；`-cl` 的正例与负例 | `pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <ARM64 实体> -X64Dll <x64 实体> -OutputName RusticlOpenCL.dll -Arm64Target RusticlOpenCL_arm64.dll -X64Target RusticlOpenCL_x64.dll -ShimSource clshim.c -Kind cl -WorkDir tmp\<名>\umdfwd`，明细见 [转发 DLL](../../../d3d-umd/loading/forwarder/testing.md)（`D3D-LOAD-FWD`） |
| x86 的探针 | 32 位探针编得过，0 警告 | `pwsh -File mesa\tests\build-tests.ps1 -Arch x86` |

- 电脑上只能核 x64 那一侧：ARM64X 文件在 x64 Windows 上报 193 装不进。垫片的 ARM64 视图要到板上核。
- `clprobe-x64.exe -icd <x64 实体>` 在电脑上 `devices` 一步 FAIL，属预期：电脑上没有本驱动的适配器。

## 开发板测试

前提：板上装了普通变体的驱动包，包根的 `opencl\` 里有三个探针。命令里的 `<版本>` 是板上包目录名。

1. 运行 x64 探针，让它经 ARM64EC 视图加载。

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-x64.exe -loader
   ```

   结果：末行 `RESULT pass=6 fail=0 exit=0`。平台恰好一个 `rusticl`，设备是 `Mali-G610 MC4 (Panfrost)`。模块行有 `RusticlOpenCL.dll` 与 `RusticlOpenCL_x64.dll`。

2. 运行 x86 探针。

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-x86.exe -loader
   ```

   结果：末行 `RESULT pass=6 fail=0 exit=0`。平台恰好一个 `rusticl`，设备是 `Mali-G610 MC4 (Panfrost)`。模块行只有 `RusticlOpenCL_x86.dll`，没有垫片。

3. 运行 ARM64 探针做对照。

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-arm64.exe -loader
   ```

   结果：末行 `RESULT pass=6 fail=0 exit=0`。平台恰好一个 `rusticl`，设备是 `Mali-G610 MC4 (Panfrost)`（开发板实测）。模块行有 `RusticlOpenCL.dll` 与 `RusticlOpenCL_arm64.dll`。

4. 记下三份探针的编译与执行耗时。

5. 看内核日志。只允许进程退出拆除的两类行：`pg … unlink` 与 `pg … evict hook … idle group(s) suspended`（都是 `I`）；没有页错误，也没有 `FATAL_FAULT` 行。判法见[页表 › 排障](../../../kmd/memory/page-tables/troubleshooting.md)的"进程退出时的预留区脱链"一节。

6. 查系统日志有没有显示驱动程序超时恢复事件。

   ```
   Get-WinEvent -FilterHashtable @{LogName='System'; Id=4101,4102} -MaxEvents 5
   ```

   结果：没有输出。有事件说明三次探针里有进程被打断。

- 模块行的取法与三种进程的名单见 [clprobe 的模块行](../../opencl-testing/clprobe/README.md#模块行)（`CMP-CTS-PROBE`）。
- 标准错误里有 `MESA: info: panfrost: BO cache …` 一类行，判读只看标准输出。

## 开发板判据

上面六步写成同目录 [board-checks.psd1](board-checks.psd1) 的切片 `three-arch`，一个步骤依次运行包根 `opencl\` 下的三个探针，不用手敲。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `three-arch` | 第 1～6 步：x64、x86、ARM64 三个 `clprobe -loader`，之后查本步骤开始以来的 4101、4102 事件 | 三个探针都在；每个探针末行 `RESULT pass=6 fail=0 exit=0`、进程以 0 退出；每个探针列出的平台里名为 `rusticl` 的恰好一个；x64 与 ARM64 进程的模块行有垫片 `RusticlOpenCL.dll` 与各自的实体，x86 进程只有 `RusticlOpenCL_x86.dll`；内核日志干净；没有 4101、4102 事件 |

- 每行输出前加 `<架构>| `，判据按架构分开；每个探针另记一行墙钟耗时 `ARCH-RUN <架构> exit=<退出码> wall_ms=<毫秒>`。
- 第 4 步的读数（设备名、`build time`、`kernel time` 与墙钟耗时）只记 INFO，不立门槛：耗时随着色器缓存冷热而变。
- 设备名不写进判据：平台与模块行已能说明装的是哪份实体。
- 探针随驱动包走，不经上传；改了探针要重新生成驱动包。

## 预期结果

| 步骤 | 预期 | 状态 |
|---|---|---|
| 1 | `RESULT pass=6 fail=0 exit=0`；平台一个；设备 `Mali-G610 MC4 (Panfrost)`；模块行有垫片与 `_x64` 实体 | 通过 |
| 2 | `RESULT pass=6 fail=0 exit=0`；平台一个；设备 `Mali-G610 MC4 (Panfrost)`；模块行只有 `_x86` 实体 | 通过 |
| 3 | `RESULT pass=6 fail=0 exit=0`；平台一个；设备 `Mali-G610 MC4 (Panfrost)`；模块行有垫片与 `_arm64` 实体 | 部分通过：`RESULT`、平台与设备通过；模块行未记录 |
| 4 | 三个架构各有一次编译与执行耗时 | 未验证 |
| 5 | 只有退出拆除的两类行，没有别的页错误 | 未验证 |
| 6 | 没有 4101、4102 事件 | 未验证 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1244 | 第 1～3 步的 `RESULT`、平台与设备通过：三个架构 `clprobe -loader` 都是 6/6，各一个 `rusticl` 平台（记录见 [ICD 注册的测试](../icd/testing.md)）。第 4～6 步没做。 |
| 2026-10-30 | 0.0.1030.140 | 第 1、2 步的模块行通过：回归 OpenCL 轮的 `CMP-REG-ARCH` 两步（x64 与 x86 探针 `-loader`，判 `fail=0`、平台恰好一个 `rusticl` 与模块行）都 PASS（记录见 [回归的 OpenCL 轮](../../opencl-testing/apps/testing.md)）。 |

## 判据汇总

本表列出本模块的源码范围与开发板判据切片：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module CMP-REG-ARCH[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行取本模块自己的三个文件：OpenCL 垫片与两份交叉文件。README"代码位置"表里其余几项（`mesa/build-opencl.ps1`、`umdfwd/shimcore.h`、`umdfwd/build-umdfwd.ps1`、`mesa/tests/build-tests.ps1` 与 rusticl 的几个文件）另装着别的模块的代码，写进 `源码` 行会让别的模块的改动把本模块的读数判旧，因此不写进；判据文件不写 `Paths`，取"代码位置"表全部，改动这些文件时切片同样入选。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:umdfwd/clshim.c`、`gpu-win:mesa/cross/opencl-rust-x64.ini`、`gpu-win:mesa/cross/opencl-rust-x86.txt` | — |
| `three-arch` | 切片 | `CMP-REG-ARCH:three-arch` | — |

表里没有 `L2` 行：垫片的核对由 `umdfwd\build-umdfwd.ps1 -Kind cl` 在现编时做，要先有三份编好的实体，见上文"电脑上"一节。
