---
id: TST-CONF-CTS
title: API 一致性测试
paths:
  - tools/cts/build-deqp-vk.ps1
  - tools/cts/run-deqp-vk.ps1
  - tools/cts/compare-baseline.ps1
  - tools/cts/test/run-tests.ps1
---
# API 一致性测试

用 VK-GL-CTS 检查 Vulkan 驱动的接口一致性：在电脑上把 CTS 交叉编成 ARM64 程序，拷到开发板上运行，再用 Mesa 在 RK3588 上的已知结果比对。本目录写构建、运行、比对的要求与限制；自测与验证记录见 [testing.md](testing.md)。

## 测什么

- Vulkan CTS：按驱动上报的 Vulkan 版本运行必测项。被测驱动是 Vulkan 驱动 `vulkan_panfrost.dll`。
- D3D 一致性测试：HLK 的 `WGF11 D3DWDDM` 等 D3D 功能级别测试项。被测驱动是 D3D 用户态驱动 `rk3588gpu_umd*.dll`。这一项归硬件认证测试（HLK），由 HLK 控制器与客户端运行。
- XPS 光栅化：HLK 显卡测试里的 XPS 光栅化项。当前 HLK 没有这一项。

## OpenCL CTS

OpenCL 的一致性测试集另成一个模块，测试的是 OpenCL 实现而不是图形 API。它的构建、板上运行与基线比对见[一致性测试](../../../compute/opencl-testing/cts/README.md)（`CMP-CTS-CTS`）。

VK-GL-CTS 的 OpenGL 部分另成一个模块：用同一份 CTS 源码另编一个 `glcts`，运行 KHR-GL 的 mustpass 清单，见[OpenGL 一致性测试](../gl-cts/README.md)（`TST-CONF-GLCTS`）。

## 要哪些软件

Vulkan CTS 的编译机和运行机不同。

| 机器 | 软件 | 用途 |
|---|---|---|
| 电脑（Windows x64） | Visual Studio 2022 生成工具，含"适用于 ARM64 的 C++ 生成工具"与 Windows SDK | 交叉编译 |
| 电脑 | CMake 3.20 以上、Ninja | 配置与构建 |
| 电脑 | Python 3 与 lxml 模块 | 构建期生成 Vulkan 框架的 `.inl` |
| 开发板 | PowerShell 7；VC 运行库随包拷贝 | 运行 `run-deqp-vk.ps1`；脚本只用自带功能 |

- CMake 与 Ninja 由生成工具的 CMake 工具组件提供，不在 `PATH` 里。构建脚本自己按固定路径找。
- 交叉编译环境用 `vcvarsall x64_arm64`，由构建脚本导入。

## 要下载什么

- Khronos VK-GL-CTS 源码，标签 `vulkan-cts-1.4.4.2`，许可 Apache-2.0。下载到 `<工作区>\tools-dl\vk-gl-cts\src`，约 2.0 GB。
- 依赖用 CTS 自带的 `external\fetch_sources.py` 拉齐，放在 `src\external\` 下：glslang、spirv-tools、spirv-headers、amber、vulkan-docs、jsoncpp、zlib、libpng、vulkan-video-samples 等。
- 不需要另找 Vulkan-Headers 与 Vulkan-Loader。Windows 上 CTS 运行时才加载 `vulkan-1.dll` 取入口点 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/win32/tcuWin32VulkanPlatform.cpp:40]`，链接期不用导入库。
- 这个标签与 Mesa 在 RK3588 上测 PanVK 时用的相同（`DEQP_VK_VERSION=1.4.4.2`）。
- D3D 一致性测试另要 HLK 安装镜像，由微软提供。
- 视频编解码用例的样例片源要单独下载，本项目没有下载。影响与比对口径见“限制”。
- 运行与比对不下载任何东西。脚本读本地已有的清单与结果。

## 代码位置

- 构建脚本 `tools/cts/build-deqp-vk.ps1`。
- 运行脚本 `tools/cts/run-deqp-vk.ps1`，在开发板上运行。
- 比对脚本 `tools/cts/compare-baseline.ps1`，在电脑上运行。
- 自测入口 `tools/cts/test/run-tests.ps1`，在电脑上运行。
- CTS 源码在 `tools-dl/vk-gl-cts/src`。构建目录 `tools-dl/vk-gl-cts/build-arm64` 与产物目录 `tools-dl/vk-gl-cts/pkg-arm64/` 都不进版本管理。
- 驱动侧没有专用代码。测试由外部工具运行，本项目只准备驱动包与开发板。

## 构建

前提有两条：`tools-dl\vk-gl-cts\src` 已下载好，且运行过 `external\fetch_sources.py`。

1. 打开 PowerShell 7。
2. 运行构建脚本：

   ```
   pwsh -NoProfile -File tools\cts\build-deqp-vk.ps1
   ```

   结果：倒数第二行是 `pkg: <产物目录>`，末行是 `BUILD-DEQP-VK: OK`。
3. 把打印出的产物目录整个拷到开发板。

脚本依次做五件事：导入 MSVC 的 ARM64 交叉环境、用 CMake 配置、编译 `deqp-vk`、核对 PE 机器类型与导入表、整理产物。

### 选项

| 选项 | 作用 |
|---|---|
| `-Jobs N` | 并行编译作业数。缺省是逻辑核数的一半 |
| `-Clean` | 删掉构建目录，从头编 |
| `-Reconfigure` | 重新运行 CMake 配置，保留已编的目标文件 |
| `-NoPackage` | 只编不打包 |
| `-CtsRoot` | 改 CTS 源码目录 |
| `-BuildDir` | 改构建目录 |
| `-PkgRoot`、`-PkgName` | 改产物根目录和本次产物目录名 |

### 编译时间

- 从干净的构建目录全量编译约 8 分钟，编 1397 个目标。机器是 20 个逻辑核，脚本缺省开 10 个并行作业。
- 全核并行会让 `cl.exe` 因内存不足被系统终止，ninja 只报 `FAILED`、没有诊断。单独重编同一个文件能过。
- 再运行一次只重拷数据文件，编译阶段约 10 秒，整轮约 1 分钟。改了源码只重编受影响的部分。
- 构建目录约 3.3 GB。

### 产物目录布局

`tools-dl\vk-gl-cts\pkg-arm64\<时间>\` 共约 430 MB。

| 路径 | 内容 |
|---|---|
| `deqp-vk.exe` | 测试程序，ARM64，约 50 MB |
| `vulkan\` | 运行时要读的数据文件，18 MB |
| `vk-default.txt` | 用例清单的索引，按相对路径引用 `vk-default\` |
| `vk-default\` | 用例清单的分组文件，95 个文件（含 `image\astc-sample.txt`），共 366 MB |
| `msvcp140.dll`、`vcruntime140.dll` | ARM64 VC 运行库，放 exe 旁边。exe 与 msvcp140 只导入这两个 |
| `build-info.txt` | 源码标签与提交、编译器版本、构建选项、没编的部分、导入的 DLL |
| `SHA256SUMS` | 上面各文件的 SHA256 |

编译器是 MSVC 14.44，主机 x64，目标 ARM64。运行库走应用本地部署，板上不必装 VC 运行库。

包里的文件不改。运行脚本在 `-WorkDir` 下新建目录。缺省是 `<PkgDir>\run-<时间>`；建议放到包外，例如 `C:\cts\run-fraction3`。

只拷 `msvcp140.dll` 与 `vcruntime140.dll` 两个。生成工具的 `arm64\Microsoft.VC143.CRT\` 下那份 `vcruntime140_1.dll` 是 x64 映像（PE 机器类型 0x8664），exe 与 msvcp140 都不导入它。

### 关掉的可选部分

CTS 缺省编所有目标。脚本用 `-DSELECTED_BUILD_TARGETS=deqp-vk` 只编 Vulkan 测试程序。

| 没编的东西 | 原因 |
|---|---|
| `deqp-gles2`、`deqp-gles3`、`deqp-gles31`、`deqp-egl` | OpenGL 与 EGL 部分，本项目不做 |
| `deqp-vksc`、`vkscserver`、`vkscpc` | Vulkan SC，不是本驱动要测的 Vulkan |
| `vk-build-programs` | 只在更新源码里的预编译 SPIR-V 时用，运行时不需要 |
| `VkLayer_khronos_validation` | CTS 在 Windows 上本来就不编校验层 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkan-validationlayers/CMakeLists.txt:22]` |

- 视频编解码用例随 `deqp-vk` 一起编。CTS 没有关掉它们的 CMake 开关。

### 为什么 CPU 标识写 X86_64

脚本给 CMake 传 `-DDE_CPU=DE_CPU_X86_64`，产出的却是 ARM64 程序。原因是一处上游的类型定义。

`glwTypes.inl` 只在 `WIN32` 且 `DE_CPU_X86_64` 时把 `GLintptr`、`GLsizeiptr` 定成 64 位，其它情况用 `long`。Windows 的 `long` 在 ARM64 上也是 32 位，于是 `glwDefs.cpp` 的静态断言编不过 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/opengl/wrapper/glwDefs.cpp:55]`。

全树按 `DE_CPU_X86_64` 分支的地方与影响如下表。

| 位置 | 分支内容 | 影响 |
|---|---|---|
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/opengl/wrapper/glwTypes.inl:73]` | 把 `GLintptr`、`GLsizeiptr` 定成 64 位 | 报 `ARM_64` 时编不过。这是必须报 `X86_64` 的唯一原因 |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/debase/deDefs.h:301]` | 断点宏用 `__debugbreak()` | 全树没有代码调用断点宏，只影响宏的定义 |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/debase/deDefs.h:322]` | 报 `ARM_64` 时的断点宏用 `DebugBreak()` | 与上一行行为等价：两者在 ARM64 上都产生断点 |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/vktInfoTests.cpp:102]` | 把 CPU 编号转成名字 | 板上 `dEQP-VK.info.build` 打印 `DE_CPU: DE_CPU_X86_64`，见"限制" |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/libpng/CMakeLists.txt:43]`、`[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/libpng/CMakeLists.txt:50]` | 不认为目标是 ARM64，关掉 ARM NEON | 只影响 PNG 解码速度，不影响测试结果 |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/debase/deDefs.c:41]`、`[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/debase/deDefs.h:171]` | 指针宽度与字节序的一致性检查 | 检查都通过，无影响 |
| `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/CMakeLists.txt:122]` | 64 位时加入校验层的子目录 | 校验层在 Windows 上不编，无影响 |

其余代码的 CPU 判断由编译器给，不受这个宏影响。

`DE_CPU` 与 `DE_ENDIANNESS` 不传也得到同样取值：`Defs.cmake` 在指针为 8 字节时选 `DE_CPU_X86_64` `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/cmake/Defs.cmake:117-123]`，`deDefs.h` 在 x86 分支取 `DE_LITTLE_ENDIAN` `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/delibs/debase/deDefs.h:148-152]`。显式写是为了把取值来源留在命令行里。真正不能改的是 `DE_CPU` 不能报 `ARM_64`。

> 注意：上游修正这处类型定义后，应改回 `-DDE_CPU=DE_CPU_ARM_64`。

## 运行

运行机是开发板。把产物目录整个拷到板上，再把 `tools/cts/run-deqp-vk.ps1` 拷到板上。脚本只用 PowerShell 7 自带功能。

1. 打开 PowerShell 7。经 ssh 运行时的路径是 `C:\Program Files\PowerShell\7\pwsh.exe`。
2. 不用设 `GALLIUM_DRIVER`。测试程序启动时系统的 OpenGL 经 zink 先建一个 Vulkan 设备，它与测试自己的设备共用同一进程的一份 GPU 地址预留，两者不抢地址（开发板实测：不设时冒烟 6 条全部通过）。

3. 先运行冒烟用例。下面从 `api.txt` 取出 smoke 用例，写成小清单：

   ```
   Select-String -Path C:\cts\20261026-173047\vk-default\api.txt -Pattern '^dEQP-VK\.api\.smoke\.' |
     ForEach-Object { $_.Line } | Set-Content -Encoding utf8NoBOM C:\cts\smoke.txt
   pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Caselist C:\cts\smoke.txt -Fraction 1 -Jobs 1 -WorkDir C:\cts\run-smoke
   ```

   结果：`C:\cts\run-smoke\results.csv` 有 6 条用例；末行是 `RUN-DEQP-VK: DONE`。
4. 按 Mesa 的配置运行一轮。清单用 `vk-default`，每 3 条取 1 条：

   ```
   pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Fraction 3 -Jobs 4 -BatchSize 10000 -WorkDir C:\cts\run-fraction3
   ```

   结果：`results.csv` 在 `C:\cts\run-fraction3\`；每批的原始日志在同目录的 `logs\` 下。

选项：

| 选项 | 作用 |
|---|---|
| `-PkgDir` | 产物目录，含 `deqp-vk.exe`、`vulkan\`、`vk-default.txt`。缺省是脚本所在目录 |
| `-Exe` | 测试程序路径。缺省 `<PkgDir>\deqp-vk.exe` |
| `-Caselist` | 用例清单。缺省 `<PkgDir>\vk-default.txt` |
| `-Fraction`、`-FractionStart` | 每 N 条取 1 条，起点 1 到 N。缺省 1、1 |
| `-Jobs` | 并行进程数。缺省 4 |
| `-BatchSize` | 每批用例数。缺省 10000 |
| `-TestTimeoutSec` | 单条超时秒数，0 = 不限。缺省 300 |
| `-WorkDir` | 工作目录。缺省 `<PkgDir>\run-<时间>`；继续运行给同一个目录 |
| `-LogImages` | 把图像写进 qpa。缺省关掉，日志会小很多 |
| `-DropUnstartedCrash` | 继续运行前删掉 `results.csv` 里从没开始过的用例的 `Crash` 行，用于清理旧版脚本的结果，见"批次与继续运行" |
| `-ExtraArgs` | 追加给每个 deqp 进程的参数，按空格分开。OpenGL 一致性测试用它给表面大小、种子与隐藏窗口 |
| `-Include` | 只运行名字以这些前缀开头的用例，逗号分开。在展开清单之后、抽样之前过滤；不给时运行整份清单 |
| `-WhatIf` | 只统计用例数与批次数，不运行测试。与 `-DropUnstartedCrash` 一起用时只报要删几行，不改文件 |

### 抽样

`-Fraction 3` 取清单的第 1、4、7……条（从 1 数）。这与 Mesa 的 deqp-runner 一致。

Mesa 给单分片的参数是 `--fraction-start` 与 `--fraction` `[参考: mesa/src/mesa-26.0.8/.gitlab-ci/deqp-runner.sh:143-144]`。`CI_NODE_INDEX` 未设时起点是 1。配置里 `DEQP_FRACTION: 3` `[参考: mesa/src/mesa-26.0.8/src/panfrost/ci/gitlab-ci.yml:184]`。本项目是单个开发板、单分片，取值同样是 1/3、起点 1。

`vk-default.txt` 是索引，列出 94 个分组文件。按顺序展开后共 2,839,222 条用例。每 3 条取 1 条后是 946,408 条。用 `-WhatIf` 核对：

```
pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Fraction 3 -WhatIf
```

结果里的关键行：

```
cases: 2839222
sampled: 946408
batches: 95 (10000 per batch)
```

### 批次与继续运行

- 脚本把选中的用例切成每批 `BatchSize` 条。每批一个 `deqp-vk.exe` 进程，最多 `Jobs` 个进程同时运行。
- 同时运行的进程各用各的着色器缓存文件，见"着色器缓存文件"。
- 一条用例超过 `TestTimeoutSec` 没有结果时，脚本杀掉整棵进程树。这一条记 `Timeout`。
- 个别用例需要更久时调大 `-TestTimeoutSec`，或设 0 关掉超时。
- 进程中途退出时，"已经开始、没有结果"的那一条这样处理，"已经开始"看两处：
  - qpa 里有这条的 `#beginTestCaseResult`，没有结束标记：这条记 `Crash`。
  - 只有 stdout 最后一条 `Test case '<用例>'..` 是这条、后面没有结果行：qpa 里已经有别的结果时同样记 `Crash`；qpa 一条结果都没有时只算这一条的一次尝试，见下一条。deqp 先打这一行，再写 qpa `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuTestSessionExecutor.cpp:223-232]`。
- 一批只有某条用例的开头行、一条结果都没有时：这一次只算这条用例的一次尝试，不写 `results.csv`，整批重排（崩的那条仍排在新批次的第一条）；同一条 3 次都这样才记它自己 `Crash`。日志里每批一行 `attempt b0419: exit 3, 0 results, case without result 1/3: <用例>, 9999 queued again, 12 s; stderr: ...`，带批次号、退出码、第几次尝试与剩余条数。
  - 这样分开处理，是因为进程一启动就中断，可能不是这条用例的问题，而是前几批留下的设备丢失带下去的。开发板实测（`-Fraction 3` 一轮停在 b0428 时），停下前的六批按批分开看：
    - b0419、b0421：`.out` 各只有一行 16 位存储用例的开头，`.err` 的最后一行是着色器编译期的 assert：前者的条件是 `poly_nir_lower_gs.c` 的 `nir_src_bit_size(intr->src[0]) == 32`，后者是 `nir_builder.c` 的 `src_bit_size == bit_size`。
    - b0423：`.out` 同样只有一行 16 位存储用例的开头，`.err` 先写 `Escape(TILER_HEAP_DESTROY) failed: device removed (STATUS_DEVICE_REMOVED)`，再写 unmap GPU VA 失败，最后一行是 `panvk_priv_bo.c` 的 assert `!ret`。这是设备移除之后走到 unmap 时的断言，不是编译期 assert。
    - b0426、b0427、b0428：`.out` 是 0 字节。
  - b0419、b0421、b0423 这三批"一条结果都没有"依 stdout 与 `.out` 判定：`.out` 是该批 stdout 的重定向，最后一条 `Test case '<用例>'..` 之后没有结果行。这三批只取回了 `.out` 与 `.err`，没有取回 qpa，因此"qpa 一条结果都没有"只是推断 [推断]。
- 同批其余没开始的用例一律不写 `results.csv`，排进新批次接着运行。deqp 按测试树的顺序运行，不按清单顺序；脚本不猜"下一条"是谁。
- 一条用例自己 3 次没开始才记 `Crash`，免得一直重排。算一次的条件：deqp 运行了同批别的用例，报整份清单走完（stdout 有 `Test run totals:`，没有 `Test run was ABORTED!`）`[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuApp.cpp:251]`、`[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuApp.cpp:264-265]`，却没有这一条的结果。这一般是清单里有、程序里没有的用例。崩溃、超时、中止的批次不算次数。日志写 `warn: case did not start after 3 attempts, recorded as Crash: <用例>`，只记这一条。
- 记成 `Crash` 的两种计数分开写汇总行：3 次没开始的写 `warn: cases recorded as Crash after 3 attempts: N total (first: <用例>)`；3 次都崩在第一批的写 `warn: cases crashed without result in 3 batches: N total (first: <用例>)`。每条只在第一次出现时写全，其后只计数。
- 每批收尾打一行 `done`，三个数的含义：
  - `results`：这一批写进 `results.csv` 的行数；
  - `failed`：其中的硬失败条数；
  - `not run`：没有结果、重新排队的条数。`results` 加 `not run` 等于这一批的条数。
- 开发板实测（`-Fraction 3` 一轮）：b0009 运行到第 6 条崩溃，重排的 b0096 又在第 1 条崩溃。按现在的规则，这两批的 `done` 行如下（行尾耗时省略；自测按板上的 stdout 与还原出的 qpa 回放核对过）：

  ```
  done b0009: 6 results, 1 failed, 9994 not run
  done b0096: 1 results, 1 failed, 9993 not run
  ```

  b0097 那一批的 qpa 没取回：自测按只有 stdout 的情形回放，它那条只算一次尝试，不写结果行。

- 一批一条结果都没有、stdout 里连用例开头都没有（程序在初始化或加载阶段就退出）：整批重新排队，不写 `results.csv`。连续 3 个这样的批次才停，有用例开头的批次不进这个计数。日志里每批一行 `empty b0001: exit 1, no case results, 5 queued again, streak 1/3; stderr: ...`，带批次号、退出码与 stderr 的 ASCII 摘要。
- 停下前先把在运行的批次收尾、已产生的结果落盘，退出码 1。停止的那一批不重新排队，日志写 `N left for next run (stopping)`；收尾的在运行批次写 `drained b0012: N results, M left for next run, exit K`。剩余用例留到下一次继续运行。
- 继续运行用同一个 `-WorkDir`。脚本读 `results.csv`，已有结果的用例跳过，不管结果是 `Pass` 还是 `Crash`。批次号接着 `logs\` 下已有的 `b*.qpa`、`b*.err`、`b*.out` 编，不覆盖上一次的日志。
- 追加 `results.csv` 时文件被别的进程占着（板上另一个进程在读它统计行数）：脚本每秒重试一次，最多 20 次、合计 60 秒。放开后正常写入，日志加一行 `results.csv: append retried N times in M.Ms, another process had it open: <路径>`。一批的结果一次写入，写到一半出错时退回到追加之前的位置，不留半行。别的错误（磁盘满、路径不可写）不重试。
- 脚本自己写的每一行同时追加到 `<WorkDir>\run-deqp-vk.log`。继续运行时接着写同一个文件，每次运行的开头写一行 `==== <时刻> run-deqp-vk: <参数>`。计划任务用 `*>>` 重定向、又在同一个进程里调用脚本时，`[Console]::WriteLine` 写的行留不下来；这个文件里有完整的进度行、每批的结果行与结尾的汇总行。写不进去时只在控制台打一行 `warn: cannot append to progress log <路径>: <原因>`，运行继续。
- `deqp-vk.exe` 的退出码 1 表示有测试失败或没运行完 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/tcuMain.cpp:84-86]`。这不是脚本失败。

#### 停止条件

- 连续 3 个批次连用例开头都没有：退出码 1，停止行写 `no case results from 3 batches in a row (last b0428, exit 1)`。
- 追加 `results.csv` 重试后仍失败：退出码 1，停止行写文件、尝试次数、耗时与原因，即 `cannot append N results to <文件> after M tries in S.Ss: <原因>`。那一批一行也不写，继续运行时重新运行它。
- 输入有错：清单、产物目录、`deqp-vk.exe`、`vulkan\` 缺失，或 `-FractionStart` 大于 `-Fraction`。开工时即退出，退出码 1。
- 测试失败不停脚本：有失败用例时 `deqp-vk.exe` 自己返回 1，脚本仍然运行到最后，退出码 0。

#### 清理旧版脚本误记的 Crash

旧版脚本会把崩溃批次里没开始的用例记成 `Crash`。继续运行跳过这些行，这些用例就再也不运行。开发板实测一轮的 `results.csv` 有 90,000 行、17,273 条 `Crash`，其中 17,267 条是这样误记的。用旧版运行过的 `results.csv` 先删掉这些行再继续运行：

1. 只统计，不改文件。参数与原来那一轮相同，另加 `-DropUnstartedCrash -WhatIf`：

   ```
   pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Fraction 3 -Jobs 4 -BatchSize 10000 -WorkDir C:\cts\run-fraction3 -DropUnstartedCrash -WhatIf
   ```

   结果：有一行 `drop unstarted crash: would drop N Crash rows, keep M rows (...)`。开发板实测那一轮为 `would drop 17267 Crash rows, keep 72733 rows`，自测用取回的 `results.csv` 与 stdout 核对过。
2. 去掉 `-WhatIf` 再运行同一条命令。

   结果：有一行 `drop unstarted crash: dropped N Crash rows, kept M rows (...), backup C:\cts\run-fraction3\results.csv.bak-<时间>`，之后接着运行删掉的用例。

- "开始过"以 `logs\b*.out` 里的 `Test case '<用例>'..` 行为准。每批收尾时先写 `.out`，再追加 `results.csv`；写过结果的批次都有 `.out`。真正崩溃的那条在 `.out` 里开过头，会留着。
- 只读 `.out` 不读 qpa：qpa 每批几十 MB，整轮上 GB。
- `logs\` 下一个 `b*.out` 都没有时，分不清哪条开始过，脚本拒绝删，报 `no b*.out under <目录>`。多半是 `-WorkDir` 给错了。
- 当前脚本不再这样记。这个开关只在清理旧结果时用一次。

#### 着色器缓存文件

deqp 把编译好的 SPIR-V 存进一个缓存文件，同一个进程里再遇到相同的着色器源码时直接读回，不再编译。缺省的文件名是 `shadercache.bin`，相对路径按进程的当前目录解释 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuCommandLine.cpp:285-289]`。

- 脚本给每个同时运行的进程一个自己的缓存文件。同时运行的进程各占一个槽位，槽位号是 0 到 `Jobs`-1；槽位 N 的文件是 `<WorkDir>\shadercache\jN.bin`。一批结束后，下一批接着用空出来的槽位，整轮只有 `Jobs` 个缓存文件。
- 脚本给 `deqp-vk.exe` 的两个选项是 `--deqp-shadercache-filename=<WorkDir>\shadercache\jN.bin`（绝对路径）与 `--deqp-shadercache-truncate=enable`。
- 每批的 `start` 行写出这一批用的文件，路径相对 `WorkDir`：`start b0001: 10000 cases, shader cache shadercache\j0.bin`。
- 原因：这个文件不能由几个进程共用。
  - 文件的互斥与索引都在进程内 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:422-425]`。每条记录以追加方式写入，写之前由进程自己记下文件末尾的偏移 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:634-654]`。几个进程同时追加时，后写的记录盖住先写的记录的一部分。
  - 读回时只核对记录头的哈希与记录尾的源码文本，不核对 SPIR-V 本身 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:516-541]`。一条记录的头尾完好、中间被盖住时，核对通过，交给驱动的 SPIR-V 中间一段是别的记录的内容。
  - 表现：用例整批运行时失败或崩溃，单独运行通过；stderr 有 `SPIR-V parsing FAILED`、`SPIR-V id <很大的数> is out-of-bounds` 与 `<偏移> bytes into the SPIR-V binary`；qpa 里这条用例的着色器写 `Loaded from cache`。开发板实测（4 个进程共用一个文件时）：偏移是 4076 与 8172，加 4 字节到被盖住的第一个字、再加 16 字节的记录头，是 4096 与 8192；越界的 id 是 1634684016，即 ASCII 的 `pLoa`，来自另一条记录尾部的源码文本。
- 每个进程启动时把自己的缓存文件截成 0 `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkPrograms.cpp:432-438]`。因此缓存只在一批之内起作用；上一批的进程崩溃或被杀时留下的半条记录，下一批读不到。
- 缓存文件运行结束后留在 `shadercache\` 下，可以删除。

### 运行目录

| 路径 | 内容 |
|---|---|
| `results.csv` | 第一行是 `case,result,seconds`，下面每行一条用例。结果名与 CTS 相同 |
| `run-deqp-vk.log` | 脚本自己写的每一行：进度、每批的 `done`、`attempt`、`empty`、`requeue` 行与结尾的汇总。每次运行开头有一行分隔，带时刻与参数 |
| `caselists\all.txt` | 抽样后的总清单 |
| `caselists\b0001.txt`…… | 每批的清单 |
| `logs\b0001.qpa` | 每批的原始结果日志 |
| `logs\b0001.out`、`logs\b0001.err` | 每批的 stdout 与 stderr |
| `shadercache\j0.bin`…… | 每个并行槽位的着色器缓存文件，共 `Jobs` 个，见"着色器缓存文件" |
| `results.csv.bak-<时间>` | `-DropUnstartedCrash` 删行前的原文件 |

- `deqp-vk.exe` 不开控制台，输出按系统 ANSI 代码页编码。脚本按这个代码页（注册表 `HKLM\SYSTEM\CurrentControlSet\Control\Nls\CodePage` 的 `ACP`）解码，`.out`、`.err` 存成 UTF-8。不指定时会按父进程控制台的代码页解码，经 ssh 或 UTF-8 控制台运行时中文报错会丢。
- 缺省不记图像与着色器源码。排查图像对比问题时加 `-LogImages`。
- 一批 10000 条用例的日志要占磁盘。运行前留够空间。

## 与 Mesa 基线比对

比对在电脑上运行，读 `results.csv` 与 Mesa 的 4 份清单。Mesa 的清单是 RK3588 上 PanVK 的已知结果。

1. 把板上的 `results.csv` 拷回电脑，例如放进 `<结果目录>\`。要判视频用例的缺片源，把同一轮的 `logs\` 目录一起拷回（缺省放在 `results.csv` 同级）；只拷 `results.csv` 时 video 失败一律算独有。
2. 运行比对脚本：

   ```
   pwsh -NoProfile -File tools\cts\compare-baseline.ps1 `
     -Results <结果目录>\results.csv `
     -OutFile <结果目录>\compare.txt
   ```

   结果：末行是 `COMPARE-BASELINE: OK (no unique failures)` 或 `COMPARE-BASELINE: FAIL (N unique failures)`。
3. 退出码：0 = 没有本项目独有的失败（`video-no-clip` 单列，不计入）；2 = 有；1 = 输入有错。

`-MesaCi` 改清单目录。缺省是 `mesa\src\mesa-26.0.8\src\panfrost\ci`。
`-LogDir` 改视频用例的 qpa 日志目录，缺省是 `results.csv` 同级的 `logs`。只用于 `dEQP-VK.video.*`。

清单：

| 文件 | 用法 |
|---|---|
| `panfrost-g610-fails.txt` | 行格式 `用例,结果`。命中时要求本次结果类别与清单一致；没写结果的按 `Fail`。清单 `Fail`、本次 `Crash`/`DeviceLost`/`Timeout` 等类别不同，归本项目独有的失败 |
| `panfrost-g610-flakes.txt` | 不稳定用例；只放过 `Fail`，也就是只认 `Pass`/`Fail` 之间的翻转。本次 `Crash`、`DeviceLost`、`Timeout` 等硬错归本项目独有的失败 |
| `panfrost-g610-skips.txt` | Mesa 跳过的慢用例；不计入独有失败 |
| `panvk-skips.txt` | Arm waiver；不计入独有失败。504 条都是镜像重复环绕模式下偏移不小于图像尺寸的纹理采样，是硬件限制，见 [设备枚举的设计](../../../vulkan/device-memory/enumeration/design.md#镜像重复与大偏移的硬件限制) |

匹配规则：

- 只比 `dEQP-VK` 条目。清单里还有 OpenGL 与 piglit 的条目，本项目不产生那些结果。
- `asan-` 前缀的条目属于 ASAN 作业。本项目的运行不带 ASAN，跳过这些条目。
- 名字默认精确匹配。只带 `*` 的按通配符，带 `\ [ ] ( ) { } | + ? ^ $` 的按正则，两种都带时按正则。flakes 里有一条 `dEQP-VK.wsi.*.swapchain.simulate_oom.*` `[参考: mesa/src/mesa-26.0.8/src/panfrost/ci/panfrost-g610-flakes.txt:207]`，它只含 `*`，走通配符。4 份清单里没有带正则元字符的 dEQP-VK 条目，这条分支目前只由自测覆盖。
- 同一用例命中多份清单时，按 fails、flakes、skips、panvk-skips 的顺序取第一条。
- 命中 fails 的条目不等于放过：本次结果必须等于清单右边的类别；类别不同时在“本项目独有的失败”一行的行尾写 `baseline=<清单类别>`。
- 命中 flakes 的只放过 `Fail`；其他硬错在“本项目独有的失败”一行的行尾写 `baseline=flake`。
- 硬失败是 `Fail`、`Crash`、`Timeout`、`ResourceError`、`InternalError`、`DeviceLost`。
- `NotSupported` 与两种 Warning 不算硬失败。报告里单列 `not_supported` 与 `warnings` 两项。

输出三段：

1. "本项目独有的失败"：硬失败且不在 4 份清单里（或清单类别与本次不同）的用例，逐条列 `用例,结果`，类别不同的追加 `,baseline=<清单类别>` 或 `,baseline=flake`。
2. "基线里失败而本项目通过"：在 fails 里、本项目 `Pass` 的用例。可能说明 Mesa 基线过期。
3. "汇总数"：总条数、通过数、硬失败数、已知失败/不稳定/跳过数、NotSupported 与 Warning 数。

视频用例单列：

- `dEQP-VK.video.*` 的失败不按 Mesa 清单放行，另用 `-LogDir`（缺省 `results.csv` 同级的 `logs`）里 `b*.qpa` 的 `<Result>` 原文判原因。
- 结果类别是 `ResourceError`、原文是 CTS 打不开片源的报错（解码 `failed to open input`、编码 `Failed to open file` `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/video/vktBufferedReader.hpp:46]` `[参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/common/tcuResource.cpp:51]`）时记 `video-no-clip`，单列并写 `video_no_clip=<n>`，不计入退出码。
- 其余 video 失败（包括其他 `ResourceError`、`Fail`、`Crash`）照常进“本项目独有的失败”，有 `<Result>` 原文时行尾写 `reason=<原文>`。没有日志或找不到该条的 `<Result>` 原文时不放过。
- 先按同名 `b*.out` 里出现过的 `Test case 'dEQP-VK.video.` 找批次，只扫这些 `b*.qpa`；一个 `.out` 都没提到时才扫全部。

## 依赖

- 驱动包：Vulkan 驱动与 D3D 用户态驱动；D3D 与 XPS 还需要 HLK。
- 结果用于判断接口一致性，不参与驱动加载。

## 判据

- Vulkan CTS：`vk-default` 清单里的必测项全部 `Pass`。
- 与 Mesa 在 RK3588 上的结果比对：Mesa 基线里失败的用例在本项目也失败且结果类别相同，不算回退；类别不同或不在基线里的失败是本项目的问题。
- 比对脚本的退出码 0 表示没有本项目独有的失败；2 表示有；1 表示输入有错。判读看退出码与"本项目独有的失败"一段。`video-no-clip` 单列且不计入退出码，它的每一行都带命中日志的原文。
- D3D 与 XPS：HLK Studio 里对应测试项通过。

## 限制

| 限制 | 说明 |
|---|---|
| 用例清单大 | `vk-default\` 有 366 MB，拷到板上要几十秒 |
| 全量运行得久 | 全量 2,839,222 条；每 3 条取 1 条后 946,408 条。估计数小时到十几小时（未上板验证） |
| 视频用例没有片源 | 样例片源要单独下载，本项目没有下载，也没有为了这次判据收口去下载。这些用例在板上会失败；失败类别是 `ResourceError`、日志原文是 CTS 打不开片源的报错时，比对记 `video-no-clip` 单列，不计入退出码；其他原因的 video 失败照常算本项目独有。没有把 qpa 日志拷回时无法判原因，video 失败一律算独有 |
| 超时按进程处理 | `-TestTimeoutSec` 超时后杀进程树，当前用例记 `Timeout`，不保留进程内现场 |
| 断点继续运行不重试 | `results.csv` 里已有结果的用例都跳过，包括 `Crash` 与 `Timeout`；要重试先删对应行 |
| 默认不记图像 | qpa 日志不记图像与着色器源码；排查图像对比问题时加 `-LogImages`，日志会变大 |
| 校验层不可用 | CTS 在 Windows 上不编 `VkLayer_khronos_validation`，`--deqp-validation` 用不了 |
| CPU 标识与实际不符 | 板上 `dEQP-VK.info.build` 打印 `DE_CPU: DE_CPU_X86_64`，程序本身是 ARM64。原因见"为什么 CPU 标识写 X86_64" |
| 需要窗口的用例 | 经 ssh 运行的是会话 0。WSI 用例能否在会话 0 建窗口，未验证 |
