---
id: CMP-CTS-CTS
title: 一致性测试
paths:
  - tools/cts/compare-baseline.ps1
  - tools/cts/build-opencl-cts.ps1
  - tools/cts/run-opencl-cts.ps1
  - tools/cts/test/run-tests.ps1
---
# 一致性测试

在电脑上构建、在开发板上运行 OpenCL 一致性测试集（OpenCL CTS），与 mesa 在 RK3588 上的基线比对。

- 本目录的文件：`README.md`（本文件）、`reference.md`（构建与运行的参数、产物、结果取值）、`testing.md`（基线、比对、自测、板上步骤、判据与验证记录）。

## 职责

- 负责：OpenCL CTS 的构建、板上运行与基线比对。
- 负责：三个脚本的维护与自测。`compare-baseline.ps1` 与 Vulkan CTS 共用，改动不得改变 Vulkan 口径。
- 不负责：实现的注册值，归 [ICD 注册](../../opencl-reg/icd/README.md)（`CMP-REG-ICD`）。
- 不负责：单个实现的快速判定，归 [clprobe](../clprobe/README.md)（`CMP-CTS-PROBE`）。
- 依赖：`CMP-RCL`。板上要有一个能加载的 ICD，测试集才有对象。
- 依赖：`CMP-REG-ICD`。测试集经加载器找到实现，注册之后才谈板上运行。

## 三个脚本

构建与比对在电脑上做，运行在开发板上做。

| 脚本 | 在哪运行 | 做什么 |
|---|---|---|
| `tools\cts\build-opencl-cts.ps1` | 电脑 | 编 CTS 的 ARM64 与 x64 两档，收成产物目录 |
| `tools\cts\run-opencl-cts.ps1` | 开发板 | 按 mesa 的快速清单逐组串行运行，写结果表 |
| `tools\cts\compare-baseline.ps1 -Suite opencl` | 电脑 | 读结果表，与 mesa 的基线清单比对 |

### 构建脚本

两档都编到末行 `BUILD-OPENCL-CTS: OK`。x64 档在本机编译，ARM64 档交叉编译。

ARM64 档要一个 26 行的补丁，见 `tools\cts\opencl-patches\0001-cmake-target-arch-from-command-line.patch`。

补丁解决的事：CTS 按 `CMAKE_SYSTEM_PROCESSOR` 推断目标架构。用 Ninja 生成器时这个变量是宿主架构，交叉档推断成 x86_64。CTS 于是给全部目标加 `/D__SSE__`，`xmmintrin.h` 报 C1189。补丁让命令行给的架构不再被覆盖。

### 运行脚本

`run-opencl-cts.ps1` 在开发板上按快速清单逐组运行。一组一个进程，一组带一组参数，全程串行。

平台序号不假定。脚本先运行一次 `clprobe -loader`，取每个平台 driver version 里的提交号。含 `-ExpectDriver` 提交号的那个平台被选中，序号写进 `CL_PLATFORM_INDEX`。

每运行完一组打一行结论，同时把结果折成 `results.csv` 的行。末行是 `RESULT groups=... pass=... fail=... platform="..." driver="..."`。

### 比对脚本

`compare-baseline.ps1` 与 Vulkan CTS 共用，用 `-Suite opencl` 选 OpenCL 口径，用 `-Profile` 给快速清单。

`-Suite opencl` 读 mesa 的三份 panfrost 清单。`-Profile` 给快速清单，用来只留清单里有的组。

缺省仍是 `-Suite vk`。Vulkan 口径的行为与自测结果不变。

## 基线从哪来

基线取 mesa 26.3.0-rc2 的 `src\panfrost\ci\`。目录里有 `panfrost-g610-fails.txt`、`panfrost-g610-flakes.txt` 与 `panfrost-g610-skips.txt` 三份清单，见 `mesa 26.3.0-rc2/src/panfrost/ci/`。

这三份清单由 mesa 的 `panfrost-g610-opencl-cts-quick` 作业产生。作业运行在 rock-5b 上，Linux、panthor 内核、Mali-G610。

不取 26.2.5 的清单，理由两条：

- 26.2.5 钉的 CTS 提交与本次编的不同，它的清单对应更早的 CTS。
- 26.2.5 的清单缺 `# Failing after updating SPIR-V LLVM Translator` 与 `# OpenCL-CTS uprev` 两段。这两段是 CTS 换到当前提交后新出现的失败，缺了就不能判它们。

基线出自 Linux 上的驱动。因此它只用来回答"哪些子测试本来就不通过"，绝对值不能与 Windows 上的结果直接比。

每条基线段最后留下几行、piglit 的行怎么跳过，在[测试](testing.md#基线清单)的"基线清单"一节写全。

## 与 Vulkan CTS 的异同

两个口径共用一套脚本骨架，差别在测试集与运行单位上。

相同的部分：

| 项 | 说明 |
|---|---|
| 结果表 | 都是 `case,result,seconds` 三列 |
| 比对脚本 | 同一个 `compare-baseline.ps1`，靠 `-Suite` 选口径 |
| 结束标记 | 运行有 `RESULT` 末行，比对有 `COMPARE-BASELINE:` 末行 |
| 自测入口 | 都是 `tools\cts\test\run-tests.ps1` |
| 判失败的取值 | 都是 `Fail`、`Crash`、`Timeout` 一类；`NotSupported` 都按不失败算，见 `tools/cts/compare-baseline.ps1` 与 `tools/cts/run-opencl-cts.ps1` |

不同的部分：

| 项 | OpenCL CTS | Vulkan CTS |
|---|---|---|
| 被测驱动 | rusticl，`RusticlOpenCL.dll` | 一个 Vulkan 驱动，板上是 `vulkan_panfrost.dll` |
| 测试集 | Khronos OpenCL-CTS 的提交由 mesa CI 固定，见 `tools/cts/build-opencl-cts.ps1` 的 `$CtsCommit` | Khronos VK-GL-CTS 的标签 `vulkan-cts-1.4.4.2` |
| 测试框架 | Khronos 的 OpenCL 测试框架 `test_common` | deqp 框架 `framework` |
| 架构档 | ARM64 与 x64 两档 | 只编 ARM64 |
| 用例清单 | mesa 的快速清单，118 行 `[参考: mesa 26.3.0-rc2/.gitlab-ci/opencl_conformance_tests_mesa.csv:1-118]` | `vk-default`，约 284 万条 |
| 运行单位 | 一组一个进程，全程串行 | 用例切批，多进程并发 |
| 基线段 | 三份清单的 OpenCL 段，另跳过 piglit 的行 `[参考: mesa 26.3.0-rc2/src/panfrost/ci/panfrost-g610-fails.txt:281-320]` | 四份清单的全部条目 |
| 结果名 | `<组名>@<子测试>` 与整组一行 | `dEQP-VK.<用例>` |

电脑上只用 x64 档运行一小组，用来证明这三个脚本能用。这次运行不作驱动的判据，做法与实测见[测试](testing.md#电脑上的自测)的"电脑上的自测"一节。

组、子测试、总结行、快速清单等术语见[参考](reference.md#术语)的术语一节。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
被依赖：无
<!-- docs-tree:deps:end -->
