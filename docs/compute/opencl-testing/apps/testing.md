# 回归的 OpenCL 轮与实际程序的测试

- 文档号：`CMP-CTS-APPS`。

本文件写回归脚本里 OpenCL 那一轮的步骤、判据、输出格式与验证记录，以及 clinfo、clpeak、CLBlast 三个实际程序在开发板与电脑上的运行步骤、判据与验证记录。

## 运行方法

回归运行在开发板上，一条命令运行完整轮。OpenCL 轮在 Vulkan 轮之后、重启设备之前，不单独运行。

```
pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident
```

- `-NoOpenCl`：整轮跳过，汇总表里记一条 INFO，原因写 `-NoOpenCl`。设备上没有 OpenCL 相关东西要看时用它。
- `-Variant`：只计算变体（mcdm）上 GPU 软件键没有 `OpenCLDriverName` 与 `OpenCLDriverNameWow`，因为 `rk3588gpu-mcdm.inf` 不写这两个值，OpenCL 由安装脚本写的 Khronos 全局键注册。于是 `CMP-REG-ICD` 的注册值一步记 INFO 并写原因，`CMP-CTS-PROBE` 没有可载入的路径也记 INFO 跳过，两步 `-loader` 照判。
- 计划：`-DryRun` 打印的计划里能先看到这次运行的四步与命令原文。

结果：汇总表里各步写 PASS、FAIL 或 INFO，每步后面一行写判据摘要。

> 注意：OpenCL 轮要在驱动包装好之后运行。它判的是注册值、系统加载器与三份实体，不是单独一个 DLL。

## 步骤与判据

包根的 `opencl\` 放三个探针 `clprobe-arm64.exe`、`clprobe-x64.exe`、`clprobe-x86.exe`。探针本体的用法见 [clprobe](../clprobe/README.md)（`CMP-CTS-PROBE`）。

| 步骤号 | 运行什么 | PASS 的条件 | 存档 |
|---|---|---|
| `CMP-REG-ICD` | 读 GPU 适配器的软件键（`DEVPKEY_Device_Driver` 指的 `Class` 子键） | `OpenCLDriverName` 与 `OpenCLDriverNameWow` 都在，类型都是 `REG_MULTI_SZ`，数据是一条 `%13%` 全路径（DriverStore 的 `rk3588gpu.inf_` 目录下），文件存在 | `opencl-reg.txt` |
| `CMP-REG-ICD` | 同一步核 `C:\Windows\System32\OpenCL.dll` 与 `C:\Windows\SysWOW64\OpenCL.dll` | 两份都在。只核在不在，文件版本与产品版本记进结果行与存档 | `opencl-reg.txt` |
| `CMP-CTS-PROBE` | `clprobe-arm64.exe -icd <OpenCLDriverName 指的 RusticlOpenCL.dll>` | 末行 `RESULT` 的 `fail=0` | `clprobe-arm64-icd.txt` |
| `CMP-REG-ICD` | `clprobe-arm64.exe -loader` | `fail=0`，且平台恰好一个、名字是 `rusticl` | `clprobe-arm64-loader.txt` |
| `CMP-REG-ARCH` | `clprobe-x64.exe -loader` | `fail=0`，平台恰好一个 `rusticl`，模块行有 `RusticlOpenCL_x64.dll` | `clprobe-x64-loader.txt` |
| `CMP-REG-ARCH` | `clprobe-x86.exe -loader` | `fail=0`，平台恰好一个 `rusticl`，模块行有 `RusticlOpenCL_x86.dll` | `clprobe-x86-loader.txt` |

- 步骤号是文档号，同一个号可以记几行。
- 跳过：探针文件不在包里时，那一步记 INFO 跳过，结果行写找的是哪个路径。
- 注册值判不过时 `CMP-CTS-PROBE` 不一定跳过：只有 `OpenCLDriverName` 不在或它的数据为空时才记 INFO 跳过并写原因。值在而类型不是 `REG_MULTI_SZ`、路径不在 `%13%`、文件不在时，`CMP-REG-ICD` 判 FAIL，探针照用该路径运行，按 `fail=0` 判。

## 两条值的判法与依据

- 类型：`driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` 里两个值写 `0x00010000`，即 `REG_MULTI_SZ`，各一条数据。设备管理器与 D3DKMT 两条加载路径都接受这个类型，别的类型跳过该设备，见 [ICD 注册的设计](../../opencl-reg/icd/design.md#加载器接受哪种值类型)。
- 路径：`"%13%\RusticlOpenCL.dll"` 与 `"%13%\RusticlOpenCL_x86.dll"` 在安装时展开成 FileRepository 的全路径，因此判据是"在 `DriverStore\FileRepository\rk3588gpu.inf_` 目录下且文件存在"。开发板实测同一段写的 `UserModeDriverName` 就是这个形状的全路径。
- 系统加载器：驱动包不带加载器，INF 也不往 `System32`、`SysWOW64` 复制文件。回归只核这两份在不在，版本与大小写进存档。开发板实测读数是 3.0.6.0，`System32` 那份是 ARM64X、169,472 字节，`SysWOW64` 那份是 x86、66,560 字节。

## 判读

- 只看探针标准输出的 `TEST`、`RESULT`、`platform[<n>] name=` 与 `module ` 行。归档文件里带标准错误，判读不受它影响。
- 标准错误里的噪声：`MESA: info: panfrost: BO cache fetch miss/put/hit …` 一类行，每运行一次几十行，开发板实测如此。
- `-icd` 那一步判 `fail=0` 就够，不判平台名：直连时实现只有一个，平台名靠 `-loader` 那两步判。
- 模块行判的是"这个位数的进程装的是哪份实体"：x64 模拟进程经 ARM64X 垫片的 ARM64EC 视图装 `RusticlOpenCL_x64.dll`，32 位进程直接装 `RusticlOpenCL_x86.dll`、不经垫片。垫片在 `%13%` 里叫 `RusticlOpenCL.dll`：原生 ARM64 与 x64 模拟两个进程的名单里有它，32 位进程只有 `RusticlOpenCL_x86.dll`。

## 子进程环境

每次运行探针前清掉 `OCL_ICD_FILENAMES` 与所有以 `RUSTICL_` 开头的变量。

- `OCL_ICD_FILENAMES` 让加载器去读一个没注册的 ICD，判的就不是注册值那条路。
- `RUSTICL_ENABLE`、`RUSTICL_DEBUG` 换实现或改输出量，注册值仍指同一份 DLL，但读出来的内容会变。

## 电脑上的单测

离线脚本自测覆盖两处，不需要开发板：

1. 计划行：`-DryRun` 的计划里有 `CMP-REG-ICD`、`CMP-CTS-PROBE`、`CMP-REG-ARCH` 三条与两份实体名；`-NoOpenCl -DryRun` 的计划里三个号都不出现。
2. 判读函数 `Get-OpenClRegProblem`、`Get-OpenClProbeResult`、`Get-OpenClPlatformNames`、`Get-OpenClModules`、`Get-OpenClVerdict`、`Get-OpenClStripEnv` 用 AST 从 `run-stage2-t4b.ps1` 取出后直接传入输入：
   - 开发板实测的探针输出原文，含标准错误的 `MESA: info` 行：`-icd` 判通过，摘要就是 `RESULT pass=6 fail=0 exit=0`；平台名只有一个 `rusticl`。
   - 模块行按程序打印的格式拼（这份证据里没有模块行）：x64 那组有 `RusticlOpenCL_x64.dll` 判通过，要 `RusticlOpenCL_x86.dll` 时判不过并写出缺哪一条。
   - 反例：`fail=2`、两个平台、平台名不是 `rusticl`、没有 `RESULT` 行都判不过。
   - 注册值：值不在、`REG_SZ`、`REG_MULTI_SZ`（对、路径不在 `%13%`、文件不在、数据为空）六种输入各判一次。

结果：全部通过。同一份单测里失败的那一条与 OpenCL 无关：`run-stage2-t4b.ps1` 的 `-ExpectWddm` 缺省 2.9 与计划行的 3.2 不一致。

## 回归的 OpenCL 轮的验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 开发板，0.0.1030.140，ARM64 与 x64 | 回归 `run-stage2-t4b.ps1 -Resident -Session1 -GlExpect pass` 整轮 `RESULT: PASS (0 failed step(s))`；OpenCL 轮的 `CMP-REG-ICD`、`CMP-CTS-PROBE`、`CMP-REG-ARCH` 四步 PASS |

## 实际程序

clinfo、clpeak 与 CLBlast 三个程序由板上脚本 `tools\board\opencl-apps.ps1` 一次运行，不进回归。三个程序怎么编的见[实际程序的构建参考](reference.md)。

### 运行方法

1. 把编好的产物目录整个拷到开发板，例如 `C:\rock5t\apps\pkg-arm64`。
2. 运行板上脚本，同时给出适配器 LUID：

   ```
   pwsh -NoProfile -File tools\board\opencl-apps.ps1 -AppsDir C:\rock5t\apps\pkg-arm64 -ExpectLuid 0x00000000:0x0000ac59
   ```

   结果：屏幕上一行一个 `RESULT`，末行是 `RESULT summary`，其中 `fail=0`、`exit=0`。

3. 把 `pkg-arm64` 换成 `pkg-x64` 再运行一次。结果：同样是一组 `RESULT` 行。

- 适配器 LUID 只有在板上才取得到，取值来源是 `kmtprobe enum` 的那一行。
- `-ExpectLuid` 按内核日志的写法给：高 32 位在前，例如 `0x00000000:0x0000ac59`。
- 脚本把期望值折成内存序的 16 位十六进制，再与 `CL_DEVICE_LUID_KHR` 比较。
- 原始输出存在 `-OutDir` 下，缺省是 `<AppsDir>\out`。每个程序的每一项各存一份 `.txt`，旁边的同名 `.err.txt` 是标准错误。
- 文件名：clinfo 是 `clinfo.txt`；clpeak 是 `clpeak-bw.txt`、`clpeak-sp.txt`、`clpeak-hp.txt`；CLBlast 是 `clblast-xgemm-256.txt`、`clblast-xgemm-1024.txt`。
- 脚本运行前清掉 `OCL_ICD_FILENAMES` 与所有以 `RUSTICL_` 开头的变量。留着它们，判的就不是注册之后走系统加载器那条路。要保留时加 `-KeepEnv`。
- 每项各有超时：clinfo 60 秒，clpeak 与 CLBlast 各 180 秒。
- 超时后脚本杀掉进程，该项记 `status=fail`，`reason` 写 `timeout after 180s`。
- clpeak 分三次运行，每次只运行一项，命令行是 `--devices opencl:0 --max-time-gpu 500` 加该项的开关。一项停止响应不影响别项。
- 三个程序都不开窗口，板上没有可见画面。程序输出是英文。

### 输出与判读

每项一行，格式是 `RESULT <程序> <项> <字段…> status=<pass|fail|skip>`。字段写成 `键=值`，值里有空格时加双引号。有一项 fail 时退出码是 1。

| 行 | 字段 |
|---|---|
| `RESULT clinfo platform …` | `platforms` 平台总数；`rusticl` 平台名是 rusticl 的个数；`devices` 设备数；`device` 设备名；`version` 即 `CL_DEVICE_VERSION`；`exts` 扩展个数；`luid` 即 `CL_DEVICE_LUID_KHR` 的原文；`luid_valid` 即 `CL_DEVICE_LUID_VALID_KHR`；给了 `-ExpectLuid` 时另有 `luid_expect` 与 `luid_match` |
| `RESULT clpeak …` | 项名是 `global_memory_bandwidth`、`single_precision_compute`、`half_precision_compute` 之一；`value` 与 `unit` 是程序打印的读数原文；`gflops` 或 `gbs` 是折成 GFLOPS 与 GB/s 的值 |
| `RESULT clblast xgemm_<尺寸> …` | `size` 是请求的尺寸；`m`、`n`、`k` 取自结果行；`gflops`、`ms`、`gbs` 是结果表的最后三列 |

- clinfo 那一段的头一行前面另有一行 `exts: …`，是抽出来的扩展列表。判扩展读这一行，不必翻存档。
- `status=skip` 一定带 `reason`：这一项没有读数，原因写在 reason 里。
- clpeak 在设备无法运行某一项时什么都不打印，只在 `--verbose` 下说一句。
- 因此 `half_precision_compute` 记 skip 是正常结果，不是失败。
- CLBlast 把大于等于 1024 的尺寸打成 `1K` 这样的形式，脚本折回整数再与请求的尺寸比较。电脑上 1024 那次的结果行以 `1K;       1K;       1K;      101;` 开头。
- 程序自己打印的内容都在存档里。`MESA: info: panfrost: BO cache …` 一类噪音写在 `.err.txt`，不影响 `RESULT` 行。

### 判据

| 项 | PASS 的条件 |
|---|---|
| clinfo 平台 | 平台名是 `rusticl` 的恰好 1 个 |
| clinfo 设备 | `device` 是 `Mali-G610 MC4 (Panfrost)` |
| clinfo LUID | `luid_valid=Yes`；给了 `-ExpectLuid` 时 `luid_match=yes` |
| clinfo 扩展 | `exts:` 那一行含下一行列出的扩展，且不含 `cl_khr_fp64` |
| clpeak 三项 | 三项都有 `RESULT` 行；单精度与全局内存带宽有数值，半精度有数值或记 skip |
| CLBlast 两个尺寸 | 两项都是 `status=pass`，且 `m` 等于请求的尺寸 |
| 汇总 | 末行 `fail=0`、`exit=0` |

判据里的扩展是 `cl_khr_device_uuid`、`cl_khr_image2d_from_buffer`、`cl_khr_external_memory`、`cl_khr_external_memory_win32`、`cl_khr_semaphore`、`cl_khr_external_semaphore`、`cl_khr_subgroup_shuffle`、`cl_khr_subgroup_shuffle_relative`。

`cl_khr_d3d11_sharing` 在 Windows 上缺省报。本节不判这一项：它的判据形状与 clprobe 的报告项不同，见[D3D11 互操作的测试](../../opencl-features/d3d11-sharing/testing.md)。

clpeak 的单精度算力与 Vulkan 侧的算力读数对照，记录差别。CLBlast 的 GFLOPS 只记录，不设上下限。

### 电脑上的自测

抽取函数不上板也能核对。脚本加 `-SelfTest <目录>` 时只读该目录里的程序输出，不运行程序。

1. 在目录里放程序输出的原文，文件名按 `clinfo.txt`、`clpeak.txt`、`clblast-xgemm-256.txt`、`clblast-xgemm-1024.txt`。
2. 运行：

   ```
   pwsh -NoProfile -File tools\board\opencl-apps.ps1 -SelfTest <目录>
   ```

   结果：一行一个 `SELFTEST`，末行 `SELFTEST summary checks=55 pass=55 fail=0`，退出码 0。

- 样本用电脑上运行出来的真实输出，不用手工拼的文本。
- 电脑上有两个 OpenCL 平台与两个设备，正好覆盖多平台、多设备与带 `K` 后缀的尺寸三种情形。
- 样本里没有 rusticl 平台，`rusticl` 那个计数按 0 判。
- 数个数与选设备这两条路另用改过平台名的输入判一次。

### 验证记录

| 日期 | 驱动包与环境 | 结论 |
|---|---|---|
| 2026-10-29 | 电脑，`-SelfTest`，样本是电脑上 x64 档的真实输出 | 55 项全通过，末行 `SELFTEST summary checks=55 pass=55 fail=0` |
| 2026-10-29 | 电脑，x64 档，`-AppsDir pkg-x64` | 抽取与汇总按预期：clpeak 三项与 CLBlast 两个尺寸都有读数；clinfo 报 `rusticl=0`、`status=fail`，因为电脑上没有 rusticl 平台。本次运行没有一项超时 |
| 2026-10-29 | 电脑，x64 档，`-AppsDir <x64 产物目录> -ClpeakTimeoutSec 1`，专测超时那条路 | 超时按预期：clpeak 两项记 `reason="timeout after 1s" status=fail`，一项记 skip；末行 `RESULT summary items=6 pass=2 skip=1 fail=3 exit=1`，退出码 1；`RESULT summary` 是末行 |
| 2026-10-30 | 开发板，0.0.1030.140，`opencl-apps.ps1 -ExpectLuid 0x00000000:0x004455ba`，ARM64 与 x64 | 两个架构都是 `RESULT summary items=6 pass=6 skip=0 fail=0`。ARM64：带宽 18.9 GB/s、单精度 279 GFLOPS、半精度 275 GFLOPS、CLBlast 1024 矩阵乘 73.4 GFLOPS；x64 依次 19.3、283、273、67.5。vkperf 的着色器读带宽 19.64～22.46 GB/s，见[计算性能修复的设计](../../ai-inference/perf-fixes/design.md)，同一量级 |
