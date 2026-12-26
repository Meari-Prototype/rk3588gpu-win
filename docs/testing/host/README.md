---
id: TST-HOST
title: 电脑上的测试
paths: []
---
# 电脑上的测试

电脑上的测试都在开发电脑上编译并运行，不加载驱动、不连开发板。本文件写生成驱动包前运行哪几种测试、各在哪一步运行，以及它们共用的规则。每种测试怎样运行、判哪一行，见各小模块的文档。

## 生成驱动包前运行哪几种测试

| 测试 | 覆盖什么 | 什么时候运行 | 入口 |
|---|---|---|---|
| [GPU 内核驱动单元测试](kmd-unit/README.md) | 固件解析、页表、uapi 布局、请求信封、各模块的判定函数 | 生成驱动包脚本第 1 步按改动选中时运行，给 `-FullTest` 时整套运行 | `test\run.ps1` |
| [显示单元测试](display-unit/README.md) | EDID、送帧协议、显示纯函数 | 同上，是 `test\run.ps1` 的最后一步 | `test\run.ps1` |
| [mesa 单元测试](mesa-unit/README.md) | kmod Windows 后端、D3D10 前端、上游公共库 | 改过 mesa、要出用户态驱动时，在出 ARM64 产物之前 | `mesa\build.ps1 -Arch x64 -Test` |
| [本机内核垫片测试](kmd-unit/README.md#本机内核垫片测试) | 生产 `driver\*.c` 原样链接后的状态机、锁序、IRQL 与泄漏 | `tools\ci\host-ci.py` 与生成驱动包脚本第 1 步在 `driver\` 下的 `.c`、`.h` 或 `test\kshim\` 有改动时选中，也可手工运行；`-FullTest` 的整套 `test\run.ps1` 不含它 | `test\run-kshim.ps1` |
| [RGA3 与 IEP2 寄存器对照台](kmd-unit/README.md#RGA3%20与%20IEP2%20寄存器对照台) | 驱动给 RGA3、IEP2 的写表描述、作业写序与影子页表项，与厂商内核、MPP、librga 的同一件事逐项比较 | `tools\ci\host-ci.py` 与生成驱动包脚本第 1 步在 `test\rga3_oracle\` 或它的依赖有改动时选中，也可手工运行；`-FullTest` 的整套 `test\run.ps1` 不含它 | `test\run-rga3-oracle.ps1` |
| 虚拟显示器的单测 | 虚拟显示器驱动的渲染策略、停止响应看门狗与读回 | 改虚拟显示器驱动时手工运行，不在生成驱动包的流程里 | `idd\test\run.ps1`，见[虚拟显示器的单测](display-unit/testing.md#虚拟显示器的单测) |

- 前两行是同一支总入口：`test\run.ps1` 依次运行 `hosttest`、`hosttest1`、`run-core.ps1`、`run-disp.ps1`，任一支失败就以 1 结束。总入口不带 `-NoAsan` 调用后两支，它们按缺省开 AddressSanitizer；`hosttest`、`hosttest1` 两支不开。
- 生成驱动包脚本第 1 步缺省运行 `test\run-changed.ps1`（或 `-FullTest` 时运行整套 `test\run.ps1`）：按改动选出编译检查与主机自测（`test\run.ps1` 的组与各个 `test\run-<名>.ps1`）。虚拟显示器的单测不在生成驱动包时的自测里。

## 主机 CI 与打包前自测的分工

| 自测 | 运行什么 | 要挡什么 |
|---|---|---|
| 开发与提交前：`python -I tools\ci\host-ci.py` | 改动选中的编译检查、单文件内核编译、主机自测、mesa 套件与多架构增量编译 | 改动本身的编译与逻辑错误 |
| 出包：`tools\build.ps1` 第 1 步（`test\run-changed.ps1` 或 `test\run.ps1`） | 相对起点的改动选中的编译检查与主机自测 | 并进来的驱动源文件编进包后的逻辑错误 |

- 两处共用 `tools\ci\host-ci.py` 的选测规则。`-TestSincePass` 与主机自测起点的说明见[构建与打包 › 主机自测的起点](../../install/package/build/reference.md#主机自测的起点)。

## 生成驱动包时的顺序

1. 改过 mesa 时，先运行 x64 档的单元测试：

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test
   ```

   结果：汇总行 `Fail: 0`，脚本退出码 0。x64 产物只用于电脑上的验证与单元测试，`-Test` 不能配 ARM64；`mesa\build.ps1` 在 `-Arch arm64` 下拒绝 `-Test`。

2. 运行生成驱动包脚本 `tools\build.ps1`。它第 1 步运行 `test\run-changed.ps1 -Skip tool,check`（给 `-FullTest` 时运行 `test\run.ps1`），命令与其它参数见[构建与打包](../../install/package/build/README.md)。

   结果：日志里有 `RUN-CHANGED: PASS (<n> item(s))` 或 `run-changed: nothing to run`（`-FullTest` 时 `SELFTEST: PASS`）；自测不过时脚本在编译之前停下。`-SkipTest` 跳过这一步，自测结果记为 `skipped (-SkipTest)`。

3. 生成驱动包脚本接着编三个 ARM64 变体、签名并组包。

4. 主机自测也可以单独运行，不必走完生成驱动包的过程：

   ```
   pwsh -NoProfile -File test\run.ps1
   ```

   结果：末行 `SELFTEST: PASS`，退出码 0。

## 按改动选测

开发中与提交前不必每次运行整套 `test\run.ps1`。`tools\ci\host-ci.py` 按改动的文件选出增量编译与单测，分路并发运行，写测试报告 `test-report.json`：

```
python -I tools\ci\host-ci.py [--base <起点>] [--asan] [--analyze|--no-analyze] [--fresh] [--list] [--skip <类>[,<类>…]] [--skip-item <项名>]… [--jobs <n>] [--json] [--profile]
```

结果：末行 `HOST-CI: PASS (<n> item(s))`；有指纹与缓存中那次 `PASS` 相同的项时写 `HOST-CI: PASS (<n> item(s), <m> cached)`，见下文"结果缓存"；有项超出用时预算时另加 `, <k> over budget`，见下文"单项用时预算"。退出码 0。

### 怎样运行

- 编译检查（`build`）先依次跑完：后面的自测用到其中编出的程序（`kmtprobe`、`kmtsmoke`）。
- 其余分路同时进行：
  - 主机自测与内核编译（`host`、`compile`）共用 `test\out` 与 vcvars 缓存，排一条线依次运行；
  - mesa 套件与多架构增量编译（`mesa`、`arch`）共用 mesa 构建目录、本身用满全部核，排另一条线依次运行；
  - 其余独立的子任务各用自己的临时目录，占 `--jobs` 个并发位，缺省为逻辑核数、最多 18。
- 全部跑完之后，并发时失败的项单独再跑一次（这时没有别的项在跑），结果取这一次。日志 `<序号>-<项名>-alone.log`，报告该项另有 `parallel`（并发那一次的 `status`、`exit`、`log`、`last_line`），终端那一行的秒数后写 `alone, exit <n> alongside others`。单独跑通过的，说明失败是与别的项争用引起的，看两份日志找出争用的东西。
- `--jobs 1` 时各项依次运行，不重跑。
- `test\run.ps1` 与 `test\run-<名>.ps1`（`run-changed.ps1` 除外）开头经 `tools\lib\build-dir-lock.ps1` 的 `Enter-BuildDirLock` 取 `test\out` 目录锁，避免同一工作树内并发主机自测互相覆盖产物；本进程结束时释放。

### 改动的文件

- 缺省取三者的并集：`--base`（缺省 `main`）与 `HEAD` 的合并基之后提交的改动；相对 `HEAD` 未提交的改动（含暂存）；未跟踪且未被忽略的文件。改名按删除与新增两个路径计。
- `--paths <路径…>` 或 `--paths-file <清单>` 直接给出文件：逗号分隔，或清单里每行一个。此时不查 git。

### 选出哪些项

每个改动的文件逐个判断，一个文件可以选中多项，路径比较不分大小写。选测的映射表在 `tools\ci\host-ci.py` 开头，同时定义改动命中规则与结果缓存的输入清单。

| 类 | 选中的条件 | 运行什么 |
|---|---|---|
| `check` | 改动命中文档或注释检查范围时选文档检查（`tools\doc-lint.py`）；改动 `driver\*.c` 或 `tools\fmtcheck.py` 时选 `fmtcheck`；`--base` 下所有非文档改动文件的差异块都只含注释行时选 `comment-diff` | `tools\doc-lint.py`、`tools\fmtcheck.py`、`tools\comment-diff.ps1` |
| `compile` | `driver\` 下改动的 `.c`（仍存在的）选单文件编译（缺省开 MSVC `/analyze`，`--no-analyze` 关闭；只改 `test\compile-kernel-one.ps1` 时编 `driver\alloc.c` 一份）；`driver\` 下任一非 `.md` 文件改动且存在工程文件时另选 `kernel-ltcg` | `test\compile-kernel-one.ps1`（ARM64 `/kernel /W4 /WX` + `/analyze`）与增量 64 位 MSBuild Release ARM64 LTCG 构建（0 警告） |
| `build` | 改动的文件匹配 `BUILD_CHECKS` 表的路径前缀。表中三项：kmtprobe 与 kmtsmoke 的 x64 构建，两个工具的源文件与预登记的分文件、各自的构建脚本、契约头 `driver\rk3588gpu_wddm.h`、`driver\rk3588gpu_wddm_disp.h`、`driver\rk3588gpu_wddm_video.h` 与 `driver\rk3588gpu_uapi.h` 改动时选中；`tools\check-abi.ps1`，改 `driver\rk3588gpu_ioctl.h`、`driver\rk3588gpu_wddm.h`、`driver\rk3588gpu_wddm_disp.h`、`driver\rk3588gpu_wddm_video.h`、`idd\idd_vmon_policy.h`、`tools\gpudiag.ps1` 或它本身时选中 | 表中的脚本；排在 `host` 之前，后面的自测用 kmtprobe、kmtsmoke 构建编出的程序。`check-abi` 按 x64、ARM64 编译核对驱动 ioctl 头文件的结构布局，生成驱动包时的自测也运行它 |
| `host` | 改动的文件属于某个主机自测的依赖，见下一节 | `test\run.ps1 -Only fw`、`test\run.ps1 -Only uapi` 与各个 `test\run-<名>.ps1` |
| `tool` | 改动的文件命中各驱动工具目录自带的测试入口（如 `tools\sa\test\run-tests.ps1`、`tools\vkd3d\test\run-tests.ps1` 等，存在时运行） | 表中对应的脚本 |
| `mesa` | `mesa\` 下的文件（`mesa\tests\out\` 除外）、`tools\pkg\abi-headers.txt` 或它列出的 `driver\` 文件；`mesa\cross\` 下的机器文件只在用于 D3D12 档的 x64 构建（`win-x64-clangcl.ini`）时算 | `mesa\build.ps1 -D3d12 -Arch x64 -Test -Suites <套件>`，见本节"mesa 一项" |
| `arch` | 与 `mesa` 同一批文件，按组件与机器文件换成构建档与架构；另有 `tools\wsl\build-panvk-linux.ps1` 与同名 `.sh` 选来宾档 | 每个构建档在 ARM64、x64、x86 上各一次增量编译，涉及 `kmod` 时另加 Linux 来宾档，见本节"多架构增量编译" |

- 只改了 `driver\` 下的 `.h`、没有改 `.c` 时不做单文件编译，由 `kernel-ltcg` 与包含它们的主机自测核对；本机没有 MSBuild 或 WDK NuGet 包时 `kernel-ltcg` 记 `SKIP`。
- 运行前另扫描工作树的 `tmp\` 目录（跳过 `ci-host`、`heavy`、`gw` 与单测临时目录），发现 `.git`、`ref\` 或 `mesa\tests\out\` 副本时写一条 `NOTE` 提示改用 `git show` 或就地读取 `ref\`。
- 各工具目录 `test\` 下的自测入口 `run-tests.ps1`：`tools\sa\`（约 1 秒，另读 `tools\lib\test-select.ps1`）、`tools\vkd3d\`（约 30 秒，仓库外的 vkd3d 构建产物不在时那几条核对写 `INFO` 跳过）在表里，改该工具目录下的文件时运行。`tools\cts\` 与 `tools\webcts\` 依赖仓库外的外部 CTS 目录，默认不入自动选测表，按需手工运行。
- 有改动而一项都没选中时，`HOST-CI: PASS (0 item(s))` 之前另写一行 `NOTE no item covers the <n> changed file(s): <文件…>`，最多列 8 个，超出的写 `(+<k> more)`。

主机自测的依赖：

- 每个 `test\run-<名>.ps1`（`run-changed.ps1` 除外）的依赖是：脚本正文写出的、以仓库顶层目录开头的 `.c`（例如 `driver\`、`test\`、`hdmirx\` 下的）；按 `#include "…"` 逐层找出的头文件；正文提到的 `test\` 下的辅助脚本，例如 `hostcl.ps1`；脚本自身；`test\<名>\` 目录，以及该目录下各 `.c`（不含子目录）逐层包含的头文件。`<名>` 含连字符时，连字符换成下划线的目录同样算，例如 `run-rga3-oracle.ps1` 对应 `test\rga3_oracle\`。
- 找头文件的次序：包含者所在目录、该脚本给 `cl` 的 `/I` 目录、`driver\`、`test\compat\`，取第一个存在的；都找不到的视为系统头。`/I` 目录从脚本正文读出，认 `/I$root\<目录>`、`/I$(Join-Path $root '<目录>')`，以及 `($列表 | ForEach-Object { "/I$_" })` 中列表变量里的 `Join-Path $root '<目录>'`；仓库外的目录（WDK）与指向构建产物的目录不算。例如 `run-usbc.ps1` 给 `/I usbc`，`hosttest_usbc.c` 以 `#include "usbc_calc.h"` 包含的头文件因此归它；`run-regpeek.ps1`、`run-hrx.ps1` 同理归 `regpeek\`、`hdmirx\` 下的头文件。`test\run.ps1` 的两组各读本组的 `/I`。
- `test\core\`、`test\disp\`、`test\kshim\` 下的源文件由脚本按目录取，正文不写文件名，因此按目录归属 `run-core.ps1`、`run-disp.ps1`、`run-kshim.ps1`；`test\rga3_oracle\` 下任一文件（含 `extract_ref.py`）选中 `run-rga3-oracle.ps1`。`test\hosttest_core.c` 与 `test\hosttest_disp.c` 另记在 `run-core.ps1`、`run-disp.ps1` 名下。
- `test\run.ps1` 按组拆成两项：`-Only fw` 另含 `tools\fwparse.py` 与 `firmware\mali_csffw.bin`；`-Only uapi` 另含 `test\compat\`。`core`、`disp` 两组由 `run-core.ps1`、`run-disp.ps1` 两项代替。
- `driver\` 下任一 `.c` 或 `.h` 改动时选中 `run-kshim.ps1`：内核垫片测试直接编译生产源文件。脚本按目录取、正文不写文件名的源文件记在 `DIRECTORY_SOURCES` 表（`run-kshim.ps1` 是 `driver\*.c` 与 `driver\*.h`）：选中条件与结果缓存的输入清单取自同一行。
- `tools\env-dedup.ps1`、`test\run-changed.ps1` 或 `tools\ci\host-ci.py` 改动时选中全部主机自测。
- 脚本不存在时它不出现在表里，对应的改动不选它，也不报错。

mesa 一项：

- 改动的文件按 `tools\build.ps1` 的组件表求出组件，再按 `tools\ci\host-ci.py` 的 `COMPONENT_SUITES` 表换成 meson 套件。组件与套件的对应、它与 mesa 单元测试按目录选套件的差别，见 [mesa 单元测试的套件](mesa-unit/suites.md)中"`host-ci.py` 选的套件"一节。没有 x64 套件的组件（例如 `kmd`、`probes`）在报告里写一条说明。
- 运行一次 `mesa\build.ps1 -D3d12 -Arch x64 -Test -Suites <套件>`：只编选中测试依赖的目标并运行它们，增量编译检查与 meson 测试一次完成。
- mesa 源码树与 x64 构建目录：主工作树缺省取 `mesa\src\mesa-26.0.8` 与 `mesa\build\d3d12-x64`；其他工作树可通过 `--mesa-src` 与 `--mesa-build` 指定。目录不存在时该项判失败并写明路径；不需要这一项时加 `--skip mesa`。
- 构建目录已配置时，先按下文"构建目录的归属"只读核对它存的配置：不全属于本工作树时该项记 `SKIP`，不改写、不编译；全属于时不传 `-DriverDir`，只增量编译。目录未配置（没有 `build.ninja`）时由 `mesa\build.ps1` 新配置，此时传 `-DriverDir <工作树>\driver`。只改了机器文件 `win-x64-clangcl.ini` 时同样记 `SKIP`，原因见下文。
- `--tables <JSON>` 给出已保存的 `tools\build.ps1 -TablesJson` 输出，省去一次 pwsh 运行。

多架构增量编译（`arch`）：

- 组件换成构建档：`umd-d3d` 是 `d3d` 档（`mesa\x4-panfrost.ps1 -D3d10umd`），`umd-d3d12` 是 `d12` 档（`mesa\build.ps1 -D3d12`），`umd-vk-gl` 是 `vk` 档（`mesa\build.ps1`，不编 x86）与 `gl` 档（`-Gl`），`umd-cl` 是 `cl` 档（`mesa\build-opencl.ps1`，x64 另加 `-Gallium panfrost`），`hmft` 是 `hmft` 档（`-Hmft`）。
- 每个构建档在它编的每个架构上各一项，名为 `arch <构建目录名>`。主工作树使用各脚本缺省的构建目录（如 `mesa\build\d3d12-arm64`）。命令传 `-Arch`、`-Src <mesa 源码树>`、`-BuildDir`；`d12`、`vk` 两档另传 `-Target`，只编驱动产物（`rk3588gpu_umd12`、`vulkan_panfrost`），单测程序归 `mesa` 一项。不传 `-DriverDir`：存的契约头目录在运行前已核对为本工作树的 `driver\`，传了在存的值不同的目录上会引起改写。不传 `-NoTests`：开发用的构建目录存 `build-tests=true`，传了会改这一项、引起大面积重编。
- 构建目录的归属：运行前只读该目录的 `meson-info\intro-buildoptions.json`、`meson-info\meson-info.json` 与 `meson-private\cmd_line.txt`，逐项核对：
  - 源码目录是当前工作树对应的 mesa 源码树（给了 `--mesa-src` 时是它）；
  - 路径类选项是本工作树的位置：`rk3588gpu-driver-dir` 为 `<工作树>\driver`，`pan-precomp-dir` 为 `<工作树>\mesa\pregen`，`panthor-win-shim-dir` 为 `<工作树>\mesa\winshim`。存空串时按 mesa 的缺省从源码树推出再比；`gl` 档不开 `panthor-win`，只查契约头目录；`hmft` 档三项都不读；
  - 登记的机器文件（`cross_file`、`native_file`）在本工作树的 `mesa\cross\` 下、在构建目录里（开 sccache 时的副本），或是构建目录旁由脚本生成的 `<构建目录>.<后缀>`（`x4-panfrost.ps1` 的 x64、x86 交叉文件）。

  任一处不符时该项记 `SKIP`，原因写 `configured outside this worktree (<工作树>): <选项>=<存的值>; …`，并给出重新配置命令与 `--skip arch` 提示。不运行任何会改写配置的命令，也不编译。
- 为什么要全属于本工作树：`mesa\build.ps1` 见到存的预编译产物、头替身或契约头目录与本工作树不同就改写（`meson configure` 或 `--reconfigure`），在别的目录上留下持久的改动；`x4-panfrost.ps1`（`d3d` 档）对已配置的目录不改这两项、也不核对机器文件，照旧编出不含本工作树 `mesa\pregen\`、`mesa\winshim\` 改动的产物。
- `mesa\cross\` 下的机器文件按 `CROSS_SCOPES` 整名查用它的档与架构：`aarch64-clangcl.txt` 选各档的 ARM64；`i686-clangcl.txt` 选 `d12`、`gl`、`cl` 档的 x86，`win-x64-clangcl.ini` 选 `d12`、`vk`、`gl`、`cl` 档的 x64（`d3d` 档的 x64、x86 用 `x4-panfrost.ps1` 生成的交叉文件，不读这两份）；`build-x64-clangcl.txt` 选 `d12`、`vk`、`gl`、`cl` 档的 ARM64 与 x86，以及 `d3d` 档的三个架构；`*-msvc` 只选 `hmft` 档，`opencl-rust-*` 只选 `cl` 档，`linux-aarch64-gnu.txt` 只选来宾档。
- 只改机器文件时：ninja 触发的重新生成是 `meson setup --reconfigure`，不带 `--clearcache`，每次都重读机器文件，但只有一部分改动在增量构建里生效（非依赖查找类 `[binaries]` 与 `[properties]` 生效；编译器、`c_ld`/`cpp_ld`、已查到的依赖与 `[built-in options]` 沿用第一次配置的结果）。`host-ci.py` 分不出改的是哪一项，因此一项的改动全是机器文件时记 `SKIP` 并写明如何增量重编或用 `-Clean` 重新配置；同时还有别的改动时照常编译。
- 构建目录不在、没配置过（没有 `build.ninja`）或 mesa 源码树不在时，该项记 `SKIP` 并写原因，不算失败。
- 并发：运行一项之前再核一次归属，并用 `Get-CimInstance Win32_Process` 查命令行写着该构建目录的其他进程（构建脚本、`meson`、`ninja -C <目录>`），查到时该项记 `SKIP`（`another process is using <目录> …`），本进程及其祖先不算。
- 产物：`mesa\build.ps1`、`x4-panfrost.ps1` 与 `build-opencl.ps1` 编成后把产物拷进 `<工作树>\mesa\out\<时间>-<档>\<架构>\`（`d3d12`、`x4umd`、`hmft`、`opencl`），`host-ci.py` 在每项结束后把本项新出现且 `source.txt` 匹配本构建目录的产物移进运行目录的 `mesa-out\`，避免影响 `tools\build.ps1` 的缺省输入。
- Linux 来宾档：改动的组件编进 `kmod` 时（`umd-d3d`、`umd-d3d12`、`umd-vk-gl`、`umd-cl`）另加一项，运行 `tools\wsl\build-panvk-linux.ps1`，产物写进运行目录的 `linux-aarch64\`，不覆盖 `out\linux-aarch64\`。没有 `wsl.exe`、发行版 `Ubuntu-24.04` 或构建目录的 `build.ninja` 时记 `SKIP`。
- 用时：只想先跑单测时用 `--skip arch`（连 x64 meson 也不要时 `--skip mesa,arch`）。

### 结果缓存

同一份输入的结果不会变，`host-ci.py` 只重跑输入变了的项。缓存写在 `tmp\ci-host\cache.json`（多工作树时放在主工作树下，不入库）。缓存记每一项的指纹、结论（`PASS`）与那次 PASS 的运行目录。

一项的指纹由三部分组成，三部分的原文都写进缓存与报告（报告该项的 `cached.parts`），可以逐项核对：

| 组成 | 内容 |
|---|---|
| `files` | 这一项读的全部文件，按选测表逐文件展开，另加 `tools\ci\host-ci.py` 本身。每个文件的哈希用 `git hash-object` 取：按 git 规范化的内容，含未提交的改动，未跟踪的文件按内容算；文件增减与内容改动都换指纹 |
| `command` | 运行它的命令行，运行目录写成 `{run}` 占位，仓库下的绝对路径写成相对写法，另加脚本给它设的环境变量（例如 `--analyze` 的 `_CL_`） |
| `tools` | `python`、`pwsh` 与编译器的版本行（编译器取 `cl.exe` 的版本信息，经 `test\out\vcvars\` 的缓存导入 vcvars64），另加影响结果的环境变量（`GPUWIN_BASH`、`GPUWIN_HOSTCL_REBUILD`、`GPUWIN_SCCACHE`、`GPUWIN_VCVARS64`） |

- 指纹与缓存里记的上一次 `PASS` 相同时记 `CACHED`，不重跑，末行写 `HOST-CI: PASS (<n> item(s), <m> cached)`。
- 写回之前再核一次输入文件的修改时刻与大小：项运行期间输入变了的不写缓存。
- `--fresh` 全部重跑。每项跑完并 `PASS` 后把新指纹写回；`FAIL`、`SKIP` 的不写。读写均持有文件锁 `tmp\ci-host\cache.lock`。
- 不缓存的三类：`mesa`、`arch`（由增量构建自己判断要不要重编）；拿不到某个工具版本行；这一项的输入展开不出来。缓存文件读不出时按没有缓存处理，写一行 `NOTE`。

### 单项用时预算

每项上一次 `PASS` 的用时记在 `tmp\ci-host\last-pass.json`（与结果缓存同一把锁；沿用缓存的项不记）。跑完的项比它上一次 `PASS` 慢 3 倍以上且超过 60 秒时，报告该项记 `budget`，终端写一行 `TEST-BUDGET: <项名> took <秒> s (last pass <秒> s)`，末行括注 `<k> over budget`，判定不变。60 秒以下的项不报。

### 选项

| 选项 | 作用 |
|---|---|
| `--base <起点>` | 改动的起点，缺省 `main` |
| `--paths`、`--paths-file` | 直接给出改动的文件 |
| `--asan` | 声明 `-NoAsan` 的脚本（`run-core.ps1`、`run-disp.ps1`、`run-kshim.ps1`、`run-rga3-oracle.ps1`）缺省开 AddressSanitizer；声明 `-Asan` 的脚本加 `-Asan`；`mesa\build.ps1` 没有 ASan 选项 |
| `--analyze`、`--no-analyze` | `compile` 一项缺省用 MSVC `/analyze` 编译，给 `--no-analyze` 关闭；做法见[静态分析与驱动验证日志 › MSVC 代码分析](../conformance/static-analysis/README.md#MSVC%20代码分析) |
| `--fresh` | 全部重跑：不沿用缓存里同指纹的 `PASS` |
| `--skip <类>` | 不运行这几类：`compile`、`build`、`tool`、`host`、`mesa`、`arch` 等，可分几次给或逗号相隔。报告里记 `SKIP`，不算失败；类名写错时退出码 2 |
| `--skip-item <项名>` | 不运行这一项，项名照 `--list` 的写法，不分大小写，可重复。记 `SKIP`（`skipped by --skip-item`），也不沿用缓存。名字不是选中的项时退出码 2，列出选中的项 |
| `--list` | 只列出选中的项与原因，不运行、不写报告；末行 `HOST-CI: LIST (<n> item(s); nothing was run)` |
| `--profile` | 只读上一份报告（`tmp\ci-host\test-report.json`），打印它记的最慢 20 个用例，不选测、不运行、不写报告；末行 `HOST-CI: PROFILE (<k> of <n> case(s))` |
| `--json` | 打印一个 JSON 对象，即测试报告 |
| `--root <工作树>` | 换一棵工作树，缺省本工具所在的仓库 |

### 运行与报告

- 各项在仓库根下运行，输出写到 `tmp\ci-host\<yyyyMMdd-HHmmss>\<序号>-<项名>.log`。不能运行的项（缺脚本，`mesa` 一项缺构建目录）记失败，末行写 `not run: <原因>`；`arch` 一项缺构建目录等本机条件、`mesa` 与 `arch` 的构建目录不属于本工作树或正被别的进程使用时记 `SKIP`。
- 终端不超过 25 行，超出的行写进同一运行目录的 `host-ci.log`，末行 `HOST-CI: PASS (<n> item(s)[, <m> cached][, <k> over budget])` 或 `HOST-CI: FAIL (<j> of <n>[, <k> over budget])`。
- `test-report.json`（UTF-8 无 BOM）写在运行目录，再复制为 `tmp\ci-host\test-report.json`。

### 逐用例用时与 `SLOW` 行

报告每项除墙钟秒数外，另记该项最慢的 10 个用例（`cases`）与记下的用例数（`case_count`）。两个来源不同，报告的 `case_source` 写明是哪一个：

- `unit`：Python 单测，在 `stopTest` 里记每个用例从 `startTest` 起的墙钟时间。
- `line`：PowerShell 与其他项，按输出行到达的时刻间隔估算每一步耗时。

单独运行而超过 120 秒的项，在末行之前按秒数降序打印 `SLOW <项名> <秒> s (...)` 行。并发运行时的秒数含争用，不作为 `SLOW` 的依据（报告该项的 `alone` 为 `false`）。

`test-report.json` 的字段：

| 字段 | 内容 |
|---|---|
| `schema`、`tool` | `1`、`host-ci` |
| `result` | `PASS` 或 `FAIL` |
| `started`、`finished`、`seconds` | 起止时刻（带时区）与耗时 |
| `root`、`branch`、`head` | 工作树、分支、提交 |
| `scope`、`base`、`base_commit` | `base` 或 `paths`；起点与合并基 |
| `options` | `asan`、`analyze`、`fresh`、`skip`、`skip_items`、`jobs` |
| `changed_files` | 改动的文件 |
| `items` | 每项的 `name`、`kind`、`command`、`why`、`status`（`PASS`、`FAIL`、`SKIP`）、`exit`、`seconds`、`alone`、`case_source`、`case_count`、`cases`、`last_line`、`log`、`note`；可缓存项另有 `fingerprint` 与 `cached`；超出用时预算的项另有 `budget`；`--analyze` 时 `compile` 项另有 `diagnostics` 与 `known_diagnostics`；`arch` 项移走 `mesa\out\` 产物时另有 `mesa_out` |
| `counts` | `pass`、`fail`、`skip`、`cached`、`over_budget` |
| `notes`、`run_dir` | 说明与运行目录 |

退出码：0 全部通过或没有要运行的项；1 有项失败；2 参数错误，例如 `--base` 不是提交、清单读不出、`--skip-item` 的项名不是选中的项。

### `test\run-changed.ps1`

`test\run-changed.ps1` 的参数、输出与末行保持原样，选择取自 `tools\ci\host-ci.py` 的同一张映射表：

```
pwsh -NoProfile -File test\run-changed.ps1 [-Base <起点>] [-Paths <文件,文件>] [-PathsFile <清单>] [-Skip <类>[,<类>…]] [-List]
```

- 脚本运行 `python -I tools\ci\host-ci.py --legacy`，取回一行 JSON：改动的文件与 `build`、`host`、`tool` 几类的项。`--legacy` 只选择、不运行。
- `-Skip` 跳过指定类别，类名同 `host-ci.py --skip`。类名写错时退出码 1。
- `host-ci.py` 另外运行的 `compile`、`mesa`、`arch` 几类，本脚本不运行，也不写 `test-report.json`。
- 选中的项依次在仓库根下运行，命令、输出与判据同单独运行；末尾每项一行退出码、耗时与末行。全部退出码为 0 时末行 `RUN-CHANGED: PASS (<n> item(s))`、退出码 0，否则 `RUN-CHANGED: FAIL (<k> of <n>)`、退出码 1。选不出任何项时写 `run-changed: nothing to run`，退出码 0。`-List` 只列出选中的项与原因，不运行。
- 每项启动前估算子进程的命令行长度，超过 32000 个字符时不启动、记该项失败。找不到 python 或选择出错（例如 `-Base` 不是提交）时写一行原因，退出码 1。

`test\run.ps1` 也可以只运行其中几组：`-Only` 取 `fw`、`uapi`、`core`、`disp`，逗号分隔，例如 `-Only core,disp`。不给 `-Only` 时四组全部运行，输出与生成驱动包时相同；给了时末尾的小计行只写选中的组，判定只看选中的组。组名写错时报错并列出可选的组。

## 共同规则

- 脚本经 `tools\env-dedup.ps1` 的 `Import-VcVars64` 导入 Visual Studio 2022 BuildTools 的 `vcvars64.bat`，路径写死在函数的缺省参数里；找不到就报错退出。`vcvars64.bat` 本身要查注册表、启动多个子进程，空闲时约 5～10 秒，电脑满载时实测 70 秒以上，因此按下列次序取环境：
  1. 本进程已有 x64 的 vcvars 环境，且 `cl.exe` 在其中：不再导入。`test\run.ps1` 导入一次，它调用的 `run-core.ps1`、`run-disp.ps1` 继承这份环境。
  2. 缓存命中：缓存在 `test\out\vcvars\<键>.txt`，内容是 `vcvars64.bat` 之后 `set` 的输出。键由 `vcvars64.bat` 的路径与修改时刻、`Microsoft.VCToolsVersion.default.txt` 的内容、Windows SDK `Include` 下的子目录列表与导入前本进程的全部环境变量计算，任何一项不同就是另一个键。设置后找不到 `cl.exe` 时按第 3 步重新导入。
  3. 运行 `vcvars64.bat`，按输出逐行设置，并写入缓存。
  - 要强制重新导入时删除 `test\out\vcvars\`。
- 脚本经 `test\hostcl.ps1` 的 `Invoke-HostCl` 调用 `cl.exe`，只重编有改动的源文件：
  - 每个源文件单独以 `/c` 编译成 `/Fo` 所给目录（各脚本的 `build\`，不开 ASan 时为 `build-noasan\`）下的 `obj-<键>\<名字>-<路径散列>.obj`，同时用 `/showIncludes` 记下它读过的全部头文件；键由编译选项、`cl.exe` 的完整路径与 `INCLUDE` 环境变量计算，选项不同的可执行文件各用各的目录。
  - 目标文件与依赖记录都在、且记录里每个文件（源文件与全部头文件，含 SDK 头文件）的修改时刻与大小都与现在相同时，不重编；全部目标文件就绪后仍然链接。
  - `/Zi` 换成 `/Z7`：调试信息写进目标文件，缓存的目标文件不依赖编译期的程序数据库。生成的代码不变；原参数有 `/Zi` 时链接加 `/DEBUG`，程序数据库仍写到 `/Fd` 指定的文件。
  - 编译失败（含 `/WX` 把警告当错误）时不写依赖记录，下次一定重编。控制台输出与判据不变：编过的源文件仍然回显文件名，`cl.log` 里是逐个源文件的编译输出与链接输出。
  - 全量模式：环境变量 `GPUWIN_HOSTCL_REBUILD=1` 时不看缓存、全部重编；删除 `test\out\` 同样全部重编。
- AddressSanitizer（ASan）：`Invoke-HostCl` 的开关 `-Asan` 打开它，写法是 `Invoke-HostCl $clArgs -Asan`。`-Asan` 是函数的开关，不是 `hostcl.ps1` 的脚本参数。
  - 编译与链接都加 `/fsanitize=address`，被测的 `driver\` 源文件一起编进去。选项不同，目标文件放在另一个 `obj-<键>` 目录，与不开 ASan 的编译互不覆盖。
  - 编出的程序运行时要装载 `clang_rt.asan_dynamic-x86_64.dll`。函数在 `cl.exe` 所在目录（或 `VCToolsInstallDir` 下的 `bin\Hostx64\x64`）找它，该目录不在本进程 `PATH` 中时加到最前；找不到时报错停止，要求安装 MSVC 的 AddressSanitizer 组件。
  - `run-core.ps1`、`run-disp.ps1`、`run-kshim.ps1`、`run-rga3-oracle.ps1` 缺省开 ASan，加 `-NoAsan` 关闭。两种产物分开放：`run-core.ps1`、`run-disp.ps1`、`run-rga3-oracle.ps1` 的不开 ASan 的产物在 `build-noasan\`，`run-kshim.ps1` 的在 `test\out\kshim\noasan\`。
  - 越界、释放后使用等内存错误报在程序输出里，程序以非 0 退出，脚本判失败。
- 跨工作树编译缓存：环境变量 `GPUWIN_SCCACHE=1` 时，`Invoke-HostCl` 对每个源文件的 `/c` 编译经 sccache 运行，链接仍直接调用 `cl.exe`。
  - `sccache.exe` 在工作区（本仓库的上两级目录）的 `tools-ext\sccache\0.20.1\` 下查找。缓存目录是工作区的 `cache\sccache`，上限 20 GB（脚本设 `SCCACHE_DIR`、`SCCACHE_CACHE_SIZE`）；同一工作区下的各工作树共用这个目录。`mesa\build.ps1` 在没有设 `RK_SCCACHE` 时同样认 `GPUWIN_SCCACHE=1`，缓存目录与上限相同。
  - sccache 的服务进程在启动时读这两个变量，此后的编译沿用它。已在运行的服务进程用的是别的缓存目录时不用 sccache。
  - 找不到 `sccache.exe` 或服务进程不可用时，打印一行 `INFO: …` 写明原因，回退为直接调用 `cl.exe`；每个进程只判断一次。
  - 本仓库的目标文件缓存先于 sccache：源文件与头文件都没有变时不调用编译器。`GPUWIN_HOSTCL_REBUILD=1` 或新的产物目录才经 sccache 编译。
- `test\run.ps1` 与 `test\run-<名>.ps1` 开头取 `test\out` 的目录锁（`tools\lib\build-dir-lock.ps1`）：同一工作树里另一个主机自测、`host-ci.py` 的编译或出包正在用 `test\out` 时等它结束，打印 `BUILD-DIR-BUSY` 一行。外层已持有时（`test\run.ps1` 调用 `run-core.ps1`、`host-ci.py` 运行它们）不再取。
- 用 MSVC 编的测试开 `/W4 /WX`：出现一条 warning 或 error 就算失败。
- 测试程序自己判退出码，生成驱动包脚本只看总入口的退出码。
- 产物都在被忽略的目录里：`test\out\`、`mesa\build\`、`mesa\out\` 都不入库。
- 每支测试的输入都要包含开发板实际收到的值。三份测试文档都写了这条：单测除了自己设想的值，还要按原样输入一遍开发板上实际收到的值；未上过板的，按 SDK 头文件把每个枚举的“未定”“未指定”一类取值都输入一遍。

## 环境变量合并

电脑上的脚本在导入 vcvars 之前，先合并大小写不同的同名环境变量。合并函数 `Merge-DuplicateEnvironment` 在 `tools\env-dedup.ps1`，脚本 dot-source 后先调用它，再调用 `Import-VcVars64`。

有的会话给子进程三份 `Path`、`PATH`、`path`。vcvars 只改其中一份，后写回的两份会把它冲掉，`cl.exe` 就找不到了。函数整块重写本进程环境，每个名字只留一份：PATH 的几份按出现顺序拼接，去掉重复目录和空项；其他重名变量留第一份；`=C:` 这类隐藏项原样保留。

合并时函数输出一行 `env dedup: merged duplicates: ...`，写明合并了哪些名字、各几份。没有重名变量时函数不打印，环境块不变。

## 下级模块

<!-- docs-tree:begin -->
- [GPU 内核驱动单元测试](kmd-unit/README.md)（`TST-HOST-KMD`）：构建前测试纯逻辑模块：固件解析、页表、接口结构、Escape 参数。
- [显示单元测试](display-unit/README.md)（`TST-HOST-DISP`）：测试显示输出的纯函数，含 EDID 解析。
- [mesa 单元测试](mesa-unit/README.md)（`TST-HOST-MESA`）：测试 kmod 后端、D3D10 驱动前端和 dwm 着色器的翻译。
<!-- docs-tree:end -->
