---
id: CMP-CTS-APPS
title: 回归与实际程序
paths:
  - tools/run-stage2-t4b.ps1
  - tools/opencl/build-apps.ps1
  - tools/board/opencl-apps.ps1
---
# 回归与实际程序

在回归里运行 OpenCL 段，并运行 clinfo、clpeak、CLBlast 等实际程序。

## 职责

- 负责：回归的 OpenCL 轮。它在板上一次运行完注册值、系统加载器与三个架构的探针，步骤按被测模块的文档号记。
- 负责：clinfo、clpeak、CLBlast 三个程序的运行与判据。
- 不负责：一致性测试集，归 [一致性测试](../cts/README.md)（`CMP-CTS-CTS`）。
- 不负责：驱动侧的性能修改，归 [计算性能修复](../../ai-inference/perf-fixes/README.md)（`CMP-AI-PERF`）与 [rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）。
- 依赖：`CMP-RCL`。实际程序要有能加载的 OpenCL 实现。
- 依赖：`CMP-REG-ICD`。这些程序经加载器找实现，注册之后才能运行通过。
- 依赖：`CMP-CTS-PROBE`。它先判定实现能列设备、能编内核、结果与参考一致，本模块再运行实际程序。

## 回归的 OpenCL 轮

回归脚本 `tools/run-stage2-t4b.ps1` 在 Vulkan 轮之后、重启设备之前运行一轮 OpenCL（文件名里的 `t4b` 是历史名）。各步的判据与存盘文件见 [回归的 OpenCL 轮](testing.md)。

| 步骤号 | 运行什么 | 判据 |
|---|---|---|
| `CMP-REG-ICD` | 读 GPU 适配器软件键的 `OpenCLDriverName` 与 `OpenCLDriverNameWow`；核 `System32`、`SysWOW64` 的 `OpenCL.dll` | 两个值都是 `REG_MULTI_SZ`，指向 `%13%` 下存在的文件；两份加载器都在（系统自带，只核在不在，版本记进结果行） |
| `CMP-CTS-PROBE` | `clprobe-arm64.exe -icd <软件键指的 RusticlOpenCL.dll>` | 末行 `RESULT` 的 `fail=0` |
| `CMP-REG-ICD` | `clprobe-arm64.exe -loader` | `fail=0`，且平台恰好一个、名字是 `rusticl` |
| `CMP-REG-ARCH` | `clprobe-x64.exe -loader`、`clprobe-x86.exe -loader` | 都 `fail=0`；模块行分别有 `RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` |

- 同一个号可以记几行：这次运行里 `CMP-REG-ICD` 出现两次。
- 开关：`-NoOpenCl` 时整轮跳过，记一条 INFO。包根没有 `opencl\` 时整轮记 INFO 跳过，结果行写明找的是哪个路径。只计算变体（`-Variant mcdm`）的软件键没有这两个值，注册值一步记 INFO 并写原因，两步 `-loader` 照判。
- 判读只看程序标准输出的 `TEST`、`RESULT` 与 `module` 行。rusticl 的 `MESA: info: panfrost: BO cache …` 行写在标准错误，不影响结论。
- 子进程环境清掉 `OCL_ICD_FILENAMES` 与所有 `RUSTICL_*`：留着它们，判的就不是"注册之后走系统加载器"那条路。

## 实际程序

clinfo、clpeak、CLBlast 不在回归里运行，由板上脚本 `tools\board\opencl-apps.ps1` 一次运行，每项一行 `RESULT`。运行步骤、每项判据与验证记录见 [实际程序](testing.md#实际程序)；编法与产物目录见 [实际程序的构建参考](reference.md)。回归那一轮的口径见 [回归的 OpenCL 轮](testing.md)。

| 程序 | 判什么 |
|---|---|
| clinfo | 平台名是 `rusticl` 的恰好 1 个；设备是 `Mali-G610 MC4 (Panfrost)`；`CL_DEVICE_LUID_KHR` 与脚本给的适配器 LUID 相同；扩展含各处报出的项，不含 `cl_khr_fp64` |
| clpeak | 全局内存带宽、单精度算力与半精度算力各有读数；半精度记跳过不算失败 |
| CLBlast | `xgemm` 在 256 与 1024 两个尺寸上都通过，结果行里读到的尺寸等于请求的尺寸 |

clpeak 的单精度算力与 Vulkan 侧的读数对照，记录差别。CLBlast 的 GFLOPS 只记录，不设上下限。三个程序都不开窗口，板上没有可见画面。

## 边界

- 不改驱动与安装脚本：回归按 `install-resident.ps1`、`install-gpu.ps1` 装包，不自己复制文件、不写注册表。
- 不判性能上限：只判能不能运行通过、结果对不对。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/run-stage2-t4b.ps1` | 回归的 OpenCL 轮（步骤、判据、存档） |
| `tools/opencl/build-apps.ps1` | 编 clinfo、clpeak、CLBlast 的脚本，产物写到 `<工作区>\tools-dl\opencl-apps\pkg-<arch>\` |
| `tools/board/opencl-apps.ps1` | 板上运行三个程序、抽取读数、打 `RESULT` 行与汇总；另有电脑上的 `-SelfTest` 核对抽取 |

## 本目录的文件

- `README.md`：本文件。
- `design.md`：回归的 OpenCL 轮与三个实际程序的判法为什么这样定。
- `testing.md`：两部分。回归的 OpenCL 轮的步骤、判据、输出格式与验证记录；三个实际程序的运行步骤、判据、输出格式与验证记录。
- `reference.md`：clinfo、clpeak、CLBlast 的构建脚本参数、产物目录、脚本核对的每一项、已知限制与排障。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
被依赖：无
<!-- docs-tree:deps:end -->
