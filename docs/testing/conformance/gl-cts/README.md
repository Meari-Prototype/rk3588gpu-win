---
id: TST-CONF-GLCTS
title: OpenGL 一致性测试
paths:
  - tools/cts/build-glcts.ps1
  - tools/cts/run-glcts.ps1
  - tools/cts/glcts-groups.psd1
  - tools/cts/run-deqp-vk.ps1
  - tools/cts/compare-baseline.ps1
  - tools/cts/gl-expect.txt
  - tools/cts/test/run-tests.ps1
---
# OpenGL 一致性测试

用 VK-GL-CTS 的 KHR-GL 组检查系统 OpenGL 的一致性：在电脑上交叉编出 ARM64 的 `glcts.exe`，拷到开发板上运行，再与 Mesa 在 RK3588 上的 zink 结果比对。本目录写构建、运行、选组与比对的要求与限制；单元测试、板上步骤与验证记录见 [testing.md](testing.md)。

## 测什么

- 被测的 OpenGL 实现是系统 `opengl32.dll`：它经 ICD 交给 zink，zink 建在 Vulkan 驱动 `vulkan_panfrost.dll` 上。程序目录不放驱动包自带的 `opengl32.dll`，也不设 `GALLIUM_DRIVER`。
- 用例是 KHR-GL 的 mustpass 清单，每个 GL 版本一份。`-GlVersion 46` 用 `gl46-main.txt`，18,647 条、112 组；`-GlVersion 33` 用 `gl33-main.txt`，9,881 条、31 组。
- 表面建在隐藏窗口上：无窗口，屏幕上不画任何东西。

## 职责

- 负责：构建、板上运行、与 zink 基线比对，以及本模块三个脚本（构建、运行、比对）、共用运行器的 GL 部分和电脑单测。
- 不负责：Vulkan CTS，见 [API 一致性测试](../cts/README.md)（`TST-CONF-CTS`）。
- 不负责：OpenGL 库与 zink、WGL 前端的实现，归 [OpenGL 库](../../../opengl/README.md)（`GL`）。
- 依赖：开发板上装有测试签名的驱动包，其中含 Vulkan 驱动与 mesa 的 zink、WGL 前端。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools\cts\build-glcts.ps1` | 电脑上交叉编译，收成可拷到开发板的产物目录 |
| `tools\cts\run-glcts.ps1` | 开发板上运行：选组、取参数、核对渲染器、调运行器 |
| `tools\cts\glcts-groups.psd1` | 组到模块的规则，以及按改动路径选组的规则 |
| `tools\cts\run-deqp-vk.ps1` | 批次、继续运行、超时与结果表。本模块用它的 `-Include` 与 `-ExtraArgs` |
| `tools\cts\compare-baseline.ps1` | `-Suite gl` 的比对，电脑上运行 |
| `tools\cts\gl-expect.txt` | 本项目的已知失败清单 |
| `tools\cts\test\run-tests.ps1` | 电脑单测的入口 |

## 构建

前提是 `tools-dl\vk-gl-cts\src` 已经备齐，见 [API 一致性测试](../cts/README.md)（`TST-CONF-CTS`）的"要下载什么"一节。

1. 打开 PowerShell 7。
2. 运行构建脚本：

   ```
   pwsh -NoProfile -File tools\cts\build-glcts.ps1
   ```

   结果：倒数第二行是 `pkg: <产物目录>`，末行是 `BUILD-GLCTS: OK`。失败时末行是 `BUILD-GLCTS: FAIL (<原因>)`，退出码 1。
3. 把打印出的产物目录整个拷到开发板。

脚本依次做五件事：导入 MSVC 的 ARM64 交叉环境、用 CMake 配置、编译 `glcts`、核对产物的 PE 机器类型是 ARM64 并列出导入的 DLL、整理产物。配置仅选 `glcts` 一个目标（`-DSELECTED_BUILD_TARGETS=glcts`），`deqp-vk`、`deqp-gles*`、`deqp-egl` 不编。

### 选项

| 选项 | 作用 |
|---|---|
| `-Jobs N` | 并行编译作业数。缺省是逻辑核数的一半 |
| `-Clean` | 删掉构建目录，从头配置和编译 |
| `-Reconfigure` | 重新运行 CMake 配置，保留已编的目标文件 |
| `-NoPackage` | 编完不整理产物 |
| `-CtsRoot` | 改 CTS 源码目录，缺省 `tools-dl\vk-gl-cts\src` |
| `-BuildDir` | 改构建目录，缺省 `tools-dl\vk-gl-cts\build-arm64-gl` |
| `-PkgRoot`、`-PkgName` | 改产物根目录与本次产物目录名，缺省 `tools-dl\vk-gl-cts\pkg-arm64-gl\<时间>` |

### 产物目录

`tools-dl\vk-gl-cts\pkg-arm64-gl\<时间>\`。

| 路径 | 内容 |
|---|---|
| `glcts.exe` | 测试程序，ARM64 |
| `gl_cts\` | 运行时要读的数据，例如着色器与纹理 |
| `gles2\`、`gles3\`、`gles31\` | 运行时要读的数据 |
| `mustpass\` | 12 份 KHR-GL 清单与 `mustpass.xml` |
| `msvcp140.dll`、`vcruntime140.dll` | ARM64 VC 运行库，放 exe 旁边 |
| `LICENSE` | CTS 的许可 |
| `build-info.txt` | 源码标签、编译器版本与构建选项 |
| `SHA256SUMS` | 上面各文件的 SHA256 |

- 清单是 `gl30-main.txt` 到 `gl46-main.txt` 共 11 份，另有 `gl42-compat-main.txt`。`*-gtf-main.txt` 不打包，原因见"限制"。
- 运行数据的目录名固定。运行器按程序名选数据目录：`glcts.exe` 用 `gl_cts\`，`deqp-vk.exe` 用 `vulkan\`。缺目录时报 `runtime data dir not found: <路径> (package incomplete)`。
- 包里的文件不改。运行脚本在 `-WorkDir` 下新建目录，缺省是 `<PkgDir>\run-gl<版本>-<时间>`。

### 为什么 CPU 标识写 X86_64

脚本给 CMake 传 `-DDE_CPU=DE_CPU_X86_64`，产出的却是 ARM64 程序。原因与 Vulkan CTS 相同：`glwTypes.inl` 仅在 WIN32 加 X86_64 时把 `GLintptr`、`GLsizeiptr` 定成 64 位，报 `ARM_64` 时这两个类型退回 32 位 `long`，`glwDefs.cpp` 的静态断言编不过。其余受这个宏影响的地方与完整的分支表见 [API 一致性测试](../cts/README.md)（`TST-CONF-CTS`）的"为什么 CPU 标识写 X86_64"一节。

## 运行

运行机是开发板。把产物目录整个拷到板上，再把 `run-glcts.ps1` 与 `run-deqp-vk.ps1` 放到同一个目录。

1. 打开 PowerShell 7。
2. 先看选组与用例数，不运行测试：

   ```
   pwsh -NoProfile -File C:\cts\run-glcts.ps1 -PkgDir C:\cts\glcts-<时间> -Plan
   ```

   结果：`GLCTS: cases=<条数> groups=<组数>`、`GLCTS: selected groups=<组数> cases=<条数>`，其后是每个选中组的计划行。打印完即退出，退出码 0。
3. 先运行 `info` 一组，核对渲染器：

   ```
   pwsh -NoProfile -File C:\cts\run-glcts.ps1 -PkgDir C:\cts\glcts-<时间> -GlVersion 33 -Groups info
   ```

   结果：先打印 `GLCTS: renderer <串> matches <正则>`，再运行这一组；末行是 `GLCTS: done exit=0 …`。结果表在缺省工作目录 `<PkgDir>\run-gl33-<时间>\` 下。
4. 运行整轮：

   ```
   pwsh -NoProfile -File C:\cts\run-glcts.ps1 -PkgDir C:\cts\glcts-<时间> -GlVersion 46 -All -Jobs 4
   ```

   结果：同上；整轮耗时长。

执行次序：

1. 读产物目录下的清单 `mustpass\gl<版本>-main.txt`。
2. 从用例名的第二段算组与条数。
3. 按组表给每组定模块。
4. 按五个选组参数选组。`-Plan` 在这一步之后打印并退出。
5. 从 `mustpass.xml` 取这份清单的第 `-Config` 种配置，末尾加 `--deqp-visibility=hidden`。
6. 先运行一条 `KHR-GL<版本>.info.renderer`，核对渲染器。
7. 把整轮交给 `run-deqp-vk.ps1`：`-Exe glcts.exe`、`-Include <选中的组前缀>`、`-ExtraArgs <第 5 步的参数>`。

切批、继续运行、单条超时与 `results.csv` 由 `run-deqp-vk.ps1` 负责，本模块不另写一份。它的参数见 [API 一致性测试](../cts/README.md) 的"运行"一节。

### 参数

| 选项 | 作用 |
|---|---|
| `-PkgDir` | 产物目录，含 `glcts.exe`、`gl_cts\`、`mustpass\`。缺省是脚本所在目录 |
| `-GlVersion` | GL 版本，取 30 到 46。决定清单名与 `info` 用例的名字。缺省 46 |
| `-Config` | 取 `mustpass.xml` 里这份清单的第几种配置，从 1 数。缺省 1 |
| `-ExpectRenderer` | 期望的渲染器正则。缺省 `zink.*Mali-G610` |
| `-Modules`、`-Changed`、`-ChangedFile`、`-Groups`、`-All` | 选组，见"选组" |
| `-Jobs` | 并行的 `glcts.exe` 进程数。缺省 4 |
| `-BatchSize` | 每批用例数。缺省 500 |
| `-TestTimeoutSec` | 单条用例的超时秒数，0 = 不限。缺省 300 |
| `-WorkDir` | 工作目录，放 `results.csv`、`logs\` 与渲染器核对用的子目录。缺省 `<PkgDir>\run-gl<版本>-<时间>` |
| `-Plan` | 打印选组结果后退出，不运行测试 |
| `-WhatIf` | 交给运行器，仅统计用例数与批次数 |

- 渲染器核对写在 `<WorkDir>\renderer\` 下，每次运行前整个删掉。主轮的 `results.csv` 里不留这条用例。原因：渲染器不是 zink 时测到的不是本驱动，这一次运行的结果不能算。
- 探测没有留下日志，或读到的渲染器与 `-ExpectRenderer` 不符时停下、退出码 1，停止行写出读到的串。核对通过而探测进程的退出码非 0（那一条被重排或崩溃）时只写一行 `warn` 并继续。
- 退出码：0 = 运行完或仅打印计划；1 = 输入或脚本出错、渲染器不符、运行器报错。

### 表面与隐藏窗口

- 参数取 `mustpass.xml` 的第 1 种配置：表面 64×64、种子 1。`-Config` 的缺省值 1 取的就是这一种。
- WGL 平台提供可见与隐藏两种窗口，没有 pbuffer。Mesa 在 Linux 上用 pbuffer 与 256×256 表面，这两种表面在 Windows 上无法创建。
- 因此第 5 步在配置参数末尾加 `--deqp-visibility=hidden`。窗口隐藏，屏幕上不画任何东西，会话 0 也能建 GL 上下文。
- 其余几种配置换表面尺寸，或带 `--deqp-surface-type=fbo`、`--deqp-gl-config-name`。本模块取第 1 种，表面落在隐藏窗口上。

### 选组

- 组是用例名的第二段：`KHR-GL33.transform_feedback.…` 的组是 `transform_feedback`。
- 组表 `tools\cts\glcts-groups.psd1` 仅写规则，不列组名：
  - `GroupRules` 6 条，按组名通配给出模块，第一条命中即定。
  - `ModulesAll` 是 `KMD`、`UMC` 两个模块号。
  - `PathRules` 5 条，按改动的路径选组；`PathDefault` 一个组都不选。
- 每组在规则给出的模块之外，再算上一个 zink 的模块号。GL 经 zink 建在 Vulkan 驱动上，失败可能落在任一侧。
- 组与条数在运行时从清单计算。换 GL 版本或换 CTS 提交时，组表不用改。
- 选组的判定次序与计划行的格式见 `tools\lib\test-select.ps1` 的文件头。
- `-Include` 的前缀带组名后面的点：`KHR-GL46.transform_feedback.`。不带点时 `transform_feedback` 会同时选中 `transform_feedback2`。
- 代价：一条规则都命不中时报错停下，不按缺省模块继续。原因：组表漏写一条会让一整类用例被静默跳过。

## 与 zink 基线比对

比对在电脑上运行，读板上的 `results.csv`。

1. 把板上的 `results.csv` 拷回电脑。
2. 运行比对脚本：

   ```
   pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Suite gl `
     -Results C:\cts\results.csv -OutFile C:\cts\compare-gl.txt
   ```

   结果：末行是 `COMPARE-BASELINE: OK (no unique failures)` 或 `COMPARE-BASELINE: FAIL (<n> unique failures, <n> regressions, <n> unregistered zink-known)`。
3. 看退出码：0 = 没有 `unique`、`regress` 与未在本项目清单登记的 `zink-known`；2 = 有；1 = 输入有错。

参数：

| 选项 | 作用 |
|---|---|
| `-Results` | 本次运行的结果表 |
| `-Previous` | 上一轮的结果表。上一轮 `Pass`、本次硬失败的用例记 `regress` |
| `-ExpectFile` | 本项目的已知失败清单，缺省脚本同目录的 `gl-expect.txt` |
| `-MesaCi` | Mesa 的 zink 清单目录，缺省 `mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci` |
| `-OutFile` | 把同样的报告另写一份到这个文件 |

### 五段

| 段 | 含义 |
|---|---|
| `unique` | 硬失败，且不在任何清单里。本项目独有的失败 |
| `regress` | 上一轮 `Pass`、本次硬失败 |
| `zink-known` | Mesa 的 zink 清单里已登记、且本次结果类别与清单一致。原因一列写命中的文件名。计入退出码 |
| `known` | `gl-expect.txt` 里登记、且本次结果类别与登记一致的本项目已知失败。不计入退出码 |
| `stale` | `gl-expect.txt` 写了失败、本次 `Pass`。这一条可以从清单里删掉 |

- 每段先写一行 `unique: <n>` 形式的条数，其后每条一行。
- `stale` 的每一行写成 `用例,Pass,expected=<清单里的结果>`。
- 仅处理 `KHR-GL` 开头的行。同一份结果表里别的套件的行不计入，报告里写 `results: khr-gl=<n> other=<n>`。
- 硬失败是 `Fail`、`Crash`、`Timeout`、`ResourceError`、`InternalError`、`DeviceLost`。`NotSupported` 单列计数，两种 Warning 不计入失败。
- 归类次序是 `known` → `regress` → `zink-known` → `unique`，第一条命中即定。`known` 要求本次结果类别与 `gl-expect.txt` 登记的一致；类别不同时继续往下判。
- `zink-known` 与 `regress` 一样计入退出码。要在退出码上放过一条，必须把它按相同结果类别登记进 `gl-expect.txt`。
- 汇总行写 `COMPARE-BASELINE: gl unique=<n> regress=<n> zink_known=<n> known=<n> stale=<n> pass=<n> not_supported=<n>`。`zink-known` 的条数在汇总行计数，但不再表示“可以放过”。
- 结果表里一条 `KHR-GL` 行都没有时判输入错，退出码 1。

### Mesa 的 zink 结果怎样用

- 缺省读 `mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci` 下全部 18 份 `zink-*-fails.txt`，共 3,360 条。`-MesaCi` 改目录。
- Mesa 把 GL 的已知失败都登记在 4.6 的名字下。因此查之前把名字里的 `KHR-GL<数字>.` 换成 `KHR-GL46.`。
- 命中时比较结果类别：清单每行右边的结果（这些文件里都是 `Fail`）必须与本次结果一致，才算 `zink-known`，原因一列写命中的全部文件名，多个文件用 `;` 连接。清单写 `Fail`、本次 `Crash`/`Timeout`/`DeviceLost` 时，失败比清单登记的重，归 `unique`，并在行尾写 `zink-expected=Fail`。
- 判读：命中仅说明 Mesa 在某个 Vulkan 驱动上见过同一失败，不能证明本驱动没有问题；而且命中本身也计入退出码。确认属驱动以外的原因后，按本次实际结果类别登记到 `gl-expect.txt`，才转为 `known` 并放过。
- 代价：不同 GL 版本的用例换成同一个名字去查，可能多认几条已知失败。判读时按原因一列的文件名核对。

### 清单格式

- `tools\cts\gl-expect.txt` 一行一条，写 `用例或带 * 的通配,结果`。
- 结果写 6 种硬失败之一；比对要求本次结果与登记类别一致，类别不同（登记 `Fail`、本次 `Crash`）不按 `known` 放过。写了 `Pass` 的条目不表示失败。
- `#` 起为本行注释，比对仅读 `#` 之前的两列。注释写模块号与原因，登记一条必须能说明为什么属驱动以外。
- 带 `*` 的按通配匹配，区分大小写；其余按精确名字匹配。
- Mesa 的清单一行一个用例名，行尾带 `,结果` 时仅取名字。

## 限制

| 限制 | 说明 |
|---|---|
| GTF 没有源码 | GTF 清单的用例由 Khronos 会员仓库的 GTF 提供，本项目没有源码。`*-gtf-main.txt` 不打包、不运行 |
| WGL 不支持 pbuffer | WGL 提供可见与隐藏两种窗口。Mesa 在 Linux 上的 pbuffer 与 256×256 表面在 Windows 上无法创建，因此用第 1 种配置加隐藏窗口 |
| 整轮未运行 | 开发板上尚未有整轮的 GL 结果：只有 `info` 组的短时间运行，以及切片 `TST-CONF-GLCTS:short-326` 的 326 条短跑（`gl46-main.txt` 的 `VK-GTS` 8 组，判据见 [testing.md](testing.md) 的“开发板切片”）。`-All` 的整轮留到认证阶段 |
| 比对要 Mesa 源码 | 缺 `mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci` 时比对报输入错 |
| 清单按 GL 版本分开 | 不同版本的清单条数不同，`-GlVersion` 决定用哪一份；结果表按版本分目录放 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `tools\cts\test\run-tests.ps1` | 组表规则、`mustpass.xml` 取参数、渲染器核对、选组计划、数据目录与比对五段，末行 `ALL PASSED` | `pwsh -NoProfile -File tools\cts\test\run-tests.ps1` |
| L3 | `TST-CONF-GLCTS:short-326` | `gl46-main.txt` 的 `VK-GTS` 8 组 326 条逐条结果、渲染器核对与内核日志 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module TST-CONF-GLCTS:short-326` |

- L2 要 `tools-dl\vk-gl-cts\src` 与 Mesa 的 zink 清单，缺文件时失败。判定与板上读数记在 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[开发板测试](../../board/README.md)（`TST-BRD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：电脑单测覆盖什么、开发板上的步骤与判据、验证记录。
- board-checks.psd1：开发板判据，切片 `short-326` 跑 `gl46-main.txt` 里 `VK-GTS` 的 326 条并写出逐条结果。
