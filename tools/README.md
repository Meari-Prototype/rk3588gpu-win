# 工具说明：打包、安装、恢复与测试

本目录是 GPU 驱动的构建、安装、恢复、测试与诊断脚本。构建入口是 `build.ps1`，它在生成驱动包之前运行 `test\run.ps1`。

- 构建、打包与签名的说明见[构建与打包](../docs/install/package/build/README.md)。
- 安装与恢复见[安装与恢复](../docs/install/setup/README.md)。
- 开发板测试见[开发板测试](../docs/testing/board/README.md)，合规测试见[合规测试](../docs/testing/conformance/README.md)。
- 诊断工具见[诊断工具](../docs/testing/helpers/diag-tools/README.md)。
- 文档工具与仓库内的开发流程工具只在开发仓库维护，不随公开仓库发布。
- 术语见文末"术语"一节。

## 1. 脚本总表

运行位置："电脑"指 Windows x64 开发电脑；"开发板"指开发板上的 Windows；"Armbian"指开发板上的 Armbian。

| 名称 | 运行位置 | 用途 |
|---|---|---|
| `build.ps1` | 电脑 | 编译、签名并生成驱动包 |
| `build-ssdt.ps1` | 电脑 | 编译并核对测试 ACPI 表 `ACPITABL.DAT` |
| `install-resident.ps1` | 开发板 | 安装、升级或回退当前配置。主流程。 |
| `resident-recover.ps1` | 开发板 | 不卸载驱动的恢复手段。主流程。 |
| `install-gpu.ps1` | 开发板 | 安装单个驱动变体和测试 ACPI 表 |
| `uninstall-gpu.ps1` | 开发板 | 删除驱动包，移走测试 ACPI 表 |
| `install-vulkan.ps1` | 开发板 | 安装、核对或卸载 Vulkan 驱动的注册 |
| `recover.sh` | Armbian | Windows 无法启动时禁用驱动、移走 ACPI 表、收集日志 |
| `recover-disable-mcdm.sh` | Armbian | 禁用 Display 类和 ComputeAccelerator 类的 GPU 内核驱动文件 |
| `run-stage2-t4b.ps1` | 开发板 | GPU 内核驱动回归测试 |
| `kmtprobe.c` | 电脑编译，开发板运行 | 内核接口探针：适配器、Escape、计数、显存与页表 |
| `kmtsmoke.c` | 电脑编译，开发板运行 | 任务提交冒烟与压力测试 |
| `board/wasrec.c`、`board/build-wasrec.ps1` | 电脑编译，开发板运行 | WASAPI 共享录音、PCM16 WAV 与每秒峰值/RMS；x64 仅作主机自检 |
| `gpudiag.ps1` | 开发板 | 读取 GPU 内核驱动的状态、计数和日志，控制渲染引擎 |
| `fetch-logs.ps1` | 电脑 | 把开发板日志取回电脑 |
| `linkr-corner.ps1` | 电脑 | 判断 Linkr 截图右下角标记的颜色 |
| `x8-run1.ps1`、`board/` | 开发板、电脑 | 开发板常用脚本，见第 6 节 |
| `vconf/` | 电脑、开发板 | 一致性码流的运行脚本：生成运行清单与套件包、每段一个进程运行解码探针、对照预期清单归类，见[一致性码流测试](../docs/video/testing/conformance/README.md) |
| `test/`、`check-abi.ps1` | 电脑 | 工具脚本的回归测试，见第 7 节 |
| `fmtcheck.py` | 电脑 | 核对驱动日志调用的格式占位符个数与实参个数，见第 7 节 |
| `gen-disp-calc-decls.py` | 电脑 | 按 `driver/dispout_calc.c` 的定义生成 `driver/dispout_calc.h` 的原型段；`--check` 只核对，不一致时回 1。改动 `dispout_calc.c` 的函数签名或增删函数后运行 |

不再使用的脚本见第 8 节。

### 1.1 开发板目录

| 目录 | 内容 |
|---|---|
| `C:\rock5t\drivers\rk3588gpu\<版本>\` | 驱动包 |
| `C:\rock5t\gpu\tools\` | 安装脚本复制过来的工具，包括 `resident-recover.ps1` |
| `C:\rock5t\gpu\logs\` | 安装与测试日志；GPU 内核驱动的内核日志（旧 HDMI 显示驱动的日志只在回退包里） |
| `C:\rock5t\gpu\backup\` | 安装和恢复前的备份 |
| `C:\rock5t\gpu\vulkan\` | `install-vulkan.ps1` 安装的 Vulkan 驱动 |
| `C:\rock5t\idd\logs\` | 虚拟显示器驱动日志 |
| `C:\rock5t\tmp\` | 临时文件；D3D 用户态驱动日志 `d3d10umd-<进程号>.log` |

- 开发板上的脚本需要 PowerShell 7 和管理员权限。SSH 登录的会话已是管理员。
- `.sh` 文件必须使用 LF 换行。

### 1.2 依赖图与 NOW.html

路线图的依赖图、状态格与根目录的 `NOW.html` 不再生成：工作项与状态只在开发仓库维护，不随公开仓库发布。

## 2. 打包

打包由 `tools\build.ps1` 串完自测、编译、签名与组包，另两个脚本单独出 ACPI 表和板上程序。前提、步骤、包目录与判读见[构建与打包](../docs/install/package/build/README.md)，参数、日志与输出行见[构建的参数与判读](../docs/install/package/build/reference.md)。

### 2.1 build.ps1

`build.ps1` 编译三个内核变体，签名，再把 mesa 包、三份 D3D 用户态驱动与其它组件组成一个驱动包。签名只用测试证书，证书来源与板上信任见[签名](../docs/install/package/signing/README.md)。

### 2.2 其他打包脚本

`build.ps1` 自动调用以下脚本，也可以单独运行。`build-ssdt.ps1` 用 WSL 的 iasl 编译并核对测试 ACPI 表，参数与检查分组见[GPU 设备节点的检查](../docs/install/acpi/gpu-node/testing.md)。

- `build-kmtprobe.ps1`、`build-kmtsmoke.ps1`：`-Arch arm64\|x64\|all`，缺省 `all`。用 MSVC 编译，要求 0 警告。输出 `out\kmtprobe\`、`out\kmtsmoke\`。

## 3. 安装与恢复

当前配置由 GPU 内核驱动（含显示输出）与 D3D 用户态驱动两部分组成，开机后 dwm 在 GPU 上合成桌面，脚本中称 resident。HDMI 显示驱动与虚拟显示器已退役，只在存档的回退包里；`idd\` 在生成驱动包时缺省带上，加 `-NoIdd` 才不带。首次安装、常驻升级与恢复三者的选用见[安装与恢复](../docs/install/setup/README.md)。

### 3.1 install-resident.ps1

`install-resident.ps1` 用一条命令安装、升级或回退当前配置，组件与包相同时跳过。步骤与跳过判定见[常驻安装与升级](../docs/install/setup/resident/README.md)，参数、退出码与汇总行见[常驻安装的参数、退出码与日志](../docs/install/setup/resident/reference.md)。

> 注意：早期驱动包的允许列表只有 `dwm.exe` 和 `WUDFHost.exe`。安装这些包后，按开发板手册恢复允许列表。

### 3.2 resident-recover.ps1

`resident-recover.ps1` 不卸载驱动就改开关恢复桌面，所有模式都能经 SSH 运行。五个模式与参数见[恢复脚本的参考](../docs/install/setup/recovery/reference.md)，按现象选模式见[恢复脚本的排障](../docs/install/setup/recovery/troubleshooting.md)。

> 注意：退回只计算配置的流程未在当前驱动包上验证。恢复当前配置时，重新运行 `install-resident.ps1`。

### 3.3 install-gpu.ps1

`install-gpu.ps1` 装驱动包里的一个变体，需要时放入测试 ACPI 表，装后核对失败就回退。变体、参数、退出码与关键输出见[安装脚本的参数与输出](../docs/install/setup/first-install/reference.md)，全新系统的安装顺序见[首次安装](../docs/install/setup/first-install/README.md)。

### 3.4 uninstall-gpu.ps1

`uninstall-gpu.ps1` 删驱动包、移走测试 ACPI 表、撤 Vulkan ICD，不修改虚拟显示器驱动与用户态驱动的名单文件，当前配置下不使用。参数与互斥关系见[安装脚本的参数与输出](../docs/install/setup/first-install/reference.md)，卸载做与不做的事见[首次安装的流程](../docs/install/setup/first-install/design.md)。

### 3.5 install-vulkan.ps1

`install-vulkan.ps1` 把 Vulkan 驱动复制到 `C:\rock5t\gpu\vulkan\` 并注册 ICD，不需要重启。三种用法与退出码见[安装脚本的参数与输出](../docs/install/setup/first-install/reference.md)。

### 3.6 recover.sh

Windows 无法启动时，在 Armbian 中以 root 运行 `recover.sh`，它只处理 GPU 内核驱动和测试 ACPI 表。命令、挂载要求与输出见[恢复脚本的参考](../docs/install/setup/recovery/reference.md)，什么时候用它见[恢复脚本的排障](../docs/install/setup/recovery/troubleshooting.md)。

### 3.7 recover-disable-mcdm.sh

`recover-disable-mcdm.sh` 把 DriverStore 中 INF 类为 Display 或 ComputeAccelerator 的 `rk3588gpu.sys` 改名，早期 KMDF 驱动包不受影响。`--force-rw` 强制以读写方式挂载未正常关闭的 NTFS 卷，必须事先得到维护者批准，参数与判据见[恢复脚本的参考](../docs/install/setup/recovery/reference.md)。

## 4. GPU 内核驱动测试

开发板上的 GPU 内核驱动测试由回归脚本与两个测试程序 `kmtprobe`、`kmtsmoke` 完成（见 `kmtprobe.c`、`kmtsmoke.c` 的文件头）。回归的步骤与判据见[回归测试脚本](../docs/testing/board/regression/README.md)，两个测试程序的子命令与判据见[内核测试工具](../docs/testing/board/kmt-tools/README.md)。

### 4.1 run-stage2-t4b.ps1：GPU 内核驱动回归测试

`run-stage2-t4b.ps1` 一条命令完成装包、接口探针、提交链、故障注入、计数对账、Vulkan 轮与显示变体轮。有失败步时退出码等于失败步数；`RESULT: STOPPED` 时退出码为 1。上板全过程与典型命令见[开发板测试](../docs/testing/board/README.md)，两条显示路径上不同的判据见[回归的判据](../docs/testing/board/regression/testing.md)。常驻配置的收尾步骤 R9 在 finally 里。R9 只在 R1 执行过后运行；T4b-1 安装失败或在 R1 之前中止时不运行。旧路径恢复 IDD 与 dwm，新路径只核对 GPU 设备与版本。

| 参数 | 说明 |
|---|---|
| `-Package <目录>` | 驱动包目录。必填。 |
| `-Resident` | 在当前配置上测试，隐含 `-Variant wddm`。 |
| `-Variant mcdm\|wddm` | 安装的变体。缺省 `mcdm`。 |
| `-VulkanExpect enum\|device\|compute\|gfx` | Vulkan 测试的判据。`gfx` 要求计算和图形测试全部通过。缺省 `enum`，只记录。 |
| `-GlExpect none\|pass` | OpenGL 测试的判据。`pass` 要求全部通过且渲染器为 zink。缺省 `none`，只记录。 |
| `-SkipInstall`、`-SkipFaultInject` | 不安装，只核对设备版本；跳过故障注入。 |
| `-NoVulkan`、`-NoDisp` | 跳过 Vulkan 测试、显示设备与 ICD 轮。 |
| `-NoKhronos` | 安装时删除 Vulkan 的 Khronos 注册表注册，只保留 INF `%13%` 的注册。 |
| `-Session1` | 用一次性计划任务在会话 1 运行 OpenGL 窗口显示测试。 |
| `-KmtTimeoutSec`、`-LogWaitSec`、`-LogDir` | 每个工具的超时，缺省 120 秒；等待内核日志写入文件的上限，缺省 20 秒；日志目录，缺省 `C:\rock5t\gpu\logs`。 |
| `-DryRun` | 只做前置检查并打印每一步的命令。可以在电脑上运行。 |

结果判读：
- `RESULT: STOPPED`：装包返回 3010 时，重启后再运行；新路径上设备版本与包版本不一致时，先在旧路径装包，再切回新路径。
- `PRECHECK FAILED`：不是管理员、缺文件、缺设备，或旧路径不完整、计划表缺键。退出码为 1，脚本不创建任何文件。
- 内核日志不完整时，日志判据降为 `INFO`。

### 4.2 kmtprobe

kmtprobe 通过 D3DKMT 接口检查 GPU 内核驱动。用法：`kmtprobe-arm64.exe <子命令> [-All] [-Adapter <LUID>] [-Log <路径>] [-v]`。适配器形态与 `offer` 的判据见[内核测试工具](../docs/testing/board/kmt-tools/README.md)。其余子命令的参数见不带子命令运行时的用法输出。

| 子命令 | 作用 |
|---|---|
| `enum`、`open` | 列出全部适配器并识别本项目的适配器；打开适配器，查询适配器信息 |
| `counters`、`escctx`、`loopback <字节数>...` | 打印驱动的诊断计数；读取 Escape 调用上下文；Escape 回环 |
| `irqtest` | 三路中断各触发一次并核对计数。需要管理员权限。 |
| `alloc` | 显存分配、映射、驻留、CPU 访问、逐出、销毁的完整序列 |
| `walk -Va <地址>` | 遍历本进程的 GPU 页表。需要管理员权限。 |
| `heap`、`state` | tiler 堆的创建与销毁；查询 VM 与组的状态 |
| `scanseg` | 在可扫描段里建 8 MiB 分配、写入图样并翻译段内地址；销毁后再建一个分配读回全零。没有可扫描段时记 INFO。 |
| `offer [-OfferPressure <MiB>]` | 显存让出与收回：三个 32 MiB 分配按三种方式让出，再一次收回并读回 |
| `shapetest` | 在电脑上把板上适配器的数值重放进形态判据 |

驱动包根目录有 `kmtprobe-arm64.exe`，`install-gpu.ps1` 把它复制为 `C:\rock5t\gpu\tools\kmtprobe.exe`。

### 4.3 kmtsmoke

kmtsmoke 走一遍完整的任务提交链：分配、映射、驻留、创建上下文、提交 24 字节的命令流、等待围栏、读回核对。正常链不需要管理员权限。驱动包根目录有 `kmtsmoke-arm64.exe`。挂死、旁观者与杀进程轮的判据见[内核测试工具](../docs/testing/board/kmt-tools/README.md)。

| 参数 | 说明 |
|---|---|
| （无） | 单上下文、单次提交 |
| `-Submits <n>`、`-Contexts <k>` | 每个上下文连续提交 n 次（1～64）；k 个上下文轮流提交（1～16） |
| `-Fault` | 命令流写未映射的地址，观察 GPU 页错误的处理 |
| `-Hang` | 命令流永远等待，观察 TDR。可加 `-HoldMs`、`-GroupState`。 |
| `-Kill <n>`、`-Children <k>`、`-Share` | 子进程提交后被结束；多个进程同时驻留；跨进程共享分配 |
| `-Timeout <毫秒>` | 等待上限。缺省 5000，`-Fault`、`-Hang` 下缺省 10000。 |
| `-DryRun` | 只建到上下文为止，不提交 |

- `-Fault`、`-Hang` 是观察型测试：看到预期的错误处理时为 PASS，没看到时为 INFO。详细判断要看内核日志。

> 注意：当前配置下 dwm 也在使用 GPU。手工运行 `-Fault`、`-Hang` 前，先运行 `resident-recover.ps1 -Mode idd-disable`（旧路径的回归也这样做；新路径上回归不动设备与 dwm）。

## 5. 诊断

诊断工具在开发板上读 GPU 内核驱动的状态、计数与日志，在电脑上把开发板日志取回。子命令、输出、退出码与取回内容见[诊断工具](../docs/testing/helpers/diag-tools/README.md)和[诊断工具的参考](../docs/testing/helpers/diag-tools/reference.md)。

### 5.1 gpudiag.ps1

`gpudiag.ps1` 通过 Escape 或 IOCTL 读取驱动状态、寄存器与日志，并控制渲染引擎。用法、每个子命令的输出与对应接口、退出码与当前驱动下的限制见[诊断工具的参考](../docs/testing/helpers/diag-tools/reference.md)。

### 5.2 fetch-logs.ps1

`fetch-logs.ps1` 在电脑上运行，把开发板日志与系统状态取回 `logs\board\<时间戳>\`，核对哈希后打印内核日志末尾。参数、取回内容与过程见[诊断工具的参考](../docs/testing/helpers/diag-tools/reference.md)，它不收集哪两类日志见[诊断工具](../docs/testing/helpers/diag-tools/README.md)。

### 5.3 linkr-corner.ps1

旧的 HDMI 显示驱动在画面右下角 64×64 像素处画标记：启动后为洋红，每次画面复制后为绿；这个标记只在存档的回退包里。`linkr-corner.ps1` 判断截图中该区域的颜色。

用法：`pwsh -NoProfile -File tools\linkr-corner.ps1 -Image <截图> [-Expect magenta|green|none]`

- 每张图输出一行 `CORNER <文件> mean=(r,g,b) class=<颜色>`。给出 `-Expect` 时，任一张不符则退出码为 1。
- `green`：画面复制在运行中；`magenta`：驱动已启动但未复制画面；`none`：该区域被其他内容覆盖。

## 6. 开发板脚本

`tools/board/` 和 `tools/x8-run1.ps1` 是开发板常用脚本的源码，开发板上的副本在 `C:\rock5t\tmp\` 下（`x8-run1.ps1` 在 `C:\rock5t\tmp\x8\`）。切换显示路径、查询与设置模式及拓扑、在会话 1 运行程序、判读 Linkr 截图见[开发板辅助脚本](../docs/testing/helpers/board-scripts/README.md)，其余脚本的用法见开发板手册第 4.2 节。

- `board/set-allow.ps1`：修改拒绝名单文件（文件名沿用旧名；现在写 `rk_umd_deny.txt`）。`board/r-edge.sh`、`board/r-chrome.sh`：浏览器测试，在电脑上运行。
- `board/g.ps1`、`board/seg.ps1`、`board/cnt.ps1`：搜索文本、截取内核日志段、统计日志行。
- `board/mira-state.ps1`：投屏判定与 Miracast 相关状态的只读汇总（`netsh` 的判定行与能力行、视频编码组件、网络类别、`WLAN*` 适配器、相关事件日志；`-EventMinutes <n>` 导出最近 n 分钟的事件）。输出行的含义见[系统 Miracast 栈的读数工具的参考](../docs/display/miracast/inbox-stack/reference.md)。

## 7. 电脑上的回归测试

以下测试只在电脑上运行，不连接开发板。按改动的文件选出要运行的主机自测并依次运行：`pwsh -NoProfile -File test\run-changed.ps1`（`-List` 只列出不运行），选法见[电脑上的测试 › 按改动选测](../docs/testing/host/README.md#按改动选测)。工具脚本、`gpudiag` 与接口定义的自测判据见[回归测试脚本 › 电脑上的单测](../docs/testing/board/regression/testing.md#电脑上的单测)和[诊断工具 › 电脑上的自测](../docs/testing/helpers/diag-tools/reference.md#电脑上的自测)。

`recover.sh` 与 `tools/test/` 下的测试脚本只在开发仓库维护，不随公开仓库发布。

- 修改 `driver\rk3588gpu_ioctl.h` 或 `driver\rk3588gpu_wddm.h` 后，运行 `check-abi.ps1`。
- 新增或修改驱动的日志行后，运行 `python -I tools\fmtcheck.py driver\*.c`。它核对 `GpuLog` 与 `RtlStringCbPrintfA` 的格式占位符个数与实参个数：编译器不核对这两个调用的格式串，占位符少一个时后面的取值会错位。结果：末行 `fmtcheck: N call(s) checked, S skipped, 0 mismatch(es)`，退出码 0；有不一致时每处一行 `MISMATCH <文件>:<行号>`，退出码 1。脚本只数个数，不核对类型；格式串里的字符串宏与实参里的函数式宏按定义展开一层，格式串里有查不到定义的标识符时这一处不判，计入 `skipped`。

## 8. 旧流程（不再使用）

以下脚本服务于早期配置或一次性验证，当前流程不使用。

| 脚本 | 原用途 |
|---|---|
| `run-stage0.ps1` | 早期 KMDF 驱动的上电、复位、固件加载验收 |
| `run-stage2-t4a.ps1` | WDDM 驱动第一次上板时的验收 |
| `run-stage2-t4b-mem.ps1` | 只计算变体的显存管理专项验收，含 Driver Verifier 两段式重启 |
| `deploy-gpu.ps1` | 复制驱动包并运行 `install-gpu.ps1`、`run-stage0.ps1` |
| `x1-umd.ps1` | 早期注册 D3D 用户态驱动。现由 INF 注册。仍可临时指向实验 DLL。 |
| `run-mesa-tests.ps1`、`run-nir-compare.ps1` | 在开发板上运行 mesa 单元测试；对比 NIR 单元测试在 ARM64 上的差异 |
| `board-ref/` | 在 Armbian 上采集 GPU 寄存器参考值 |
| `fwparse.py` | 解析 Mali 固件。现由主机自测 `test\run.ps1` 用作参照。 |

## 术语

| 术语 | 定义 |
|---|---|
| 当前配置 | GPU 内核驱动（Display 类，含显示输出）与 D3D 用户态驱动的组合。脚本中称 resident。HDMI 显示驱动与虚拟显示器只在存档的回退包里。 |
| 只计算配置 | GPU 内核驱动以 ComputeAccelerator 类安装，不参与桌面显示。对应驱动包中的 `mcdm\` 变体。 |
| 早期 KMDF 驱动包 | 项目早期的 GPU 内核驱动，是 `install-gpu.ps1` 的回退目标。 |
| 测试 ACPI 表 | `ACPITABL.DAT`。Windows 从 System32 读取它，从而识别 GPU 设备。 |
| 拒绝名单文件 | D3D 用户态驱动旁的 `rk_umd_deny.txt`。缺省放行所有进程，只有名单里的进程被拒（`*` 拒所有）。早期叫允许列表 `rk_umd_allow.txt`。 |
| Escape | 用户态程序向内核驱动发送私有请求的 WDDM 接口。 |
| TDR | Windows 的 GPU 超时检测与恢复。GPU 任务超时后，系统复位 GPU。 |
| 会话 0、会话 1 | 会话 0 是 SSH 等服务所在的会话；会话 1 是控制台桌面会话。窗口显示和拓扑设置需要会话 1。 |
