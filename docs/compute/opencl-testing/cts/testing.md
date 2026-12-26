# 一致性测试的测试

- 文档号：`CMP-CTS-CTS`。

本文件写 OpenCL 一致性测试（OpenCL CTS）的测法：基线清单取哪一份、结果表怎么与基线比对、电脑上怎么自测、开发板上怎么运行、判据是什么、验证记录。

判据的末行是比对脚本的 `COMPARE-BASELINE:` 一行。开发板上没有可见画面。

## 基线清单

### 取哪一份

两份下载来的 mesa 源码里都有 Mali-G610 的 OpenCL CTS 基线，清单在各自的 `src\panfrost\ci\` 下。取 mesa 26.3.0-rc2 那一份：

| 版本 | 钉住的 CTS 提交 | 清单里的 OpenCL 段 |
|---|---|---|
| 26.2.5 | `349973878bd92be01eefc489206d73bdbe5e7aed` | `# OpenCL (rusticl) failures`、`# OpenCL-CTS quick profile`、`# Caused by the outdated SPIR-V LLVM Translator in the test image` |
| 26.3.0-rc2 | `43111c0c7c7ffcdbacc5775a6baff8016bada9e2` | 前两段，另加 `# Failing after updating SPIR-V LLVM Translator in the test image` 与 `# OpenCL-CTS uprev` |

理由两条：

- 本项目编的 CTS 就是 26.3.0-rc2 钉住的提交，见 `tools\cts\build-opencl-cts.ps1` 的 `$CtsCommit`。26.2.5 钉的是更早的一个提交，它的清单对应那一份 CTS。
- 26.2.5 的清单缺 `# Failing after updating SPIR-V LLVM Translator` 与 `# OpenCL-CTS uprev` 两段。这两段正是 CTS 升到当前提交之后新出现的失败，换基线就不能判它们。

依据：两个提交见 `mesa 26.2.5/.gitlab-ci/container/build-opencl-cts.sh` 与 `mesa 26.3.0-rc2/.gitlab-ci/container/build-opencl-cts.sh` 第 14 行；段落的行号见两个版本的 `src/panfrost/ci/panfrost-g610-fails.txt` 中对应的段标题。

基线目录：

```
<工作区>\tools-dl\mesa-26.3.0-rc2\src\mesa-26.3.0-rc2\src\panfrost\ci\
```

这些清单由 mesa 的 `panfrost-g610-opencl-cts-quick` 作业产生，运行在 rock-5b 上（Linux、panthor 内核），每个测试超时 5000 秒，作业总时限 2 小时，见 `mesa 26.3.0-rc2/src/panfrost/ci/` 下的 `gitlab-ci.yml` 与 `deqp-panfrost-g610-opencl-cts-quick.toml`。它不是 Windows 上的驱动测出来的，因此只用作"哪些子测试本来就不通过"的参照，绝对值不能直接比。

### 三份清单与只留哪些行

比对脚本读其中三份：`panfrost-g610-fails.txt`、`panfrost-g610-flakes.txt`、`panfrost-g610-skips.txt`。第四份 `panvk-skips.txt` 只有 Vulkan 的条目，OpenCL 口径不读。

三份清单里混着 OpenGL、Vulkan、piglit 与 OpenCL 的条目，只留两类条件同时满足的行：

1. 名字（`@` 之前的部分）出现在快速清单的第一列里。快速清单是 `opencl_conformance_tests_mesa.csv`，由构建脚本拷进产物目录。这一段带 `*` 时按通配符比对组名。
2. 不是 piglit 的 CL 用例。piglit 的用例以测试程序名开头，形如 `api@cllinkprogram,Fail`、`program@execute@vector-conversion,Fail`。

后一类单独判一次，报告里写出跳过了几行。组名与快速清单逐字比对（带 `*` 的按通配符），区分大小写。名字里的括号是普通字符，不按正则解释：带 `*` 的先把整条转义，再把 `*` 换成 `.*`；其余按精确名字比对。

26.3.0-rc2 这三份清单过滤后：

| 清单 | 留下的行 | 说明 |
|---|---|---|
| `fails` | 17 | 12 行 `# OpenCL-CTS quick profile` 段、3 行 SPIR-V 段、2 行 `# OpenCL-CTS uprev` 段的 `Basic` 与 `Basic@enqueue_map_image` |
| `flakes` | 0 | 这一份里只有 `dEQP-VK` 的条目 |
| `skips` | 0 | 唯一的 OpenCL 条目是 `OpenCL-GL Sharing`，它在快速清单里被注释掉，本项目也不编互操作组 |
| piglit 行 | 跳过 9 行 | 都在 `# OpenCL (rusticl) failures` 段 |

依据：17 行与 9 行的数取自电脑上一次 OpenCL 比对的 `baseline:` 行（实测）。

## 比对怎么做

脚本 `tools\cts\compare-baseline.ps1`。缺省口径是 Vulkan（`-Suite vk`），OpenCL 口径由 `-Suite opencl` 选。

| 参数 | 缺省 | 作用 |
|---|---|---|
| `-Results` | 无，必给 | `run-deqp-vk.ps1` 或 `run-opencl-cts.ps1` 写出的 `results.csv` |
| `-Suite` | `vk` | `vk` = dEQP-VK，读 4 份清单；`opencl` = OpenCL CTS，读 3 份并按 `-Profile` 过滤 |
| `-Profile` | 无 | `opencl` 必给。快速清单 CSV，取第一列作组名白名单 |
| `-MesaCi` | `vk` 缺省取仓库根的 `mesa\src\mesa-26.0.8\src\panfrost\ci` | 清单所在目录。`opencl` 必给，因为 26.0.8 的 CI 没有 OpenCL CTS 的清单 |
| `-OutFile` | 无 | 把同样的报告另存一份，便于存档 |

一次 OpenCL 比对：

```
pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Results C:\cts\out\results.csv -Suite opencl `
  -Profile C:\cts\20261029-041929\opencl_conformance_tests_mesa.csv `
  -MesaCi <工作区>\tools-dl\mesa-26.3.0-rc2\src\mesa-26.3.0-rc2\src\panfrost\ci `
  -OutFile C:\cts\out\compare-branch.txt
```

输出三段，与 Vulkan 口径相同：

1. 本项目独有的失败：硬失败且不在任何一份清单里的行。
2. 基线失败而本项目通过：基线 `fails` 里列了、这次却是 `Pass` 的行。基线可能过期，需要人工看。
3. 汇总：总数、通过数、硬失败数，以及已知基线失败、已知 flake、mesa 跳过、不支持、独有失败各自的条数。

组级条目（例如 `Basic,Fail`）不展开成子测试。基线里标了整组失败的组，其未逐条列出的子测试仍会进"本项目独有的失败"：两轮都出现 `Basic@arrayimagecopy3d,Timeout`，而基线里只有 `Basic,Fail`，就是这一条。比对只按整条名字查（`compare-baseline.ps1` 的 `Find-BaselineEntry`），不看同名的组级行。

硬失败是 `Fail`、`Crash`、`Timeout`、`ResourceError`、`InternalError`、`DeviceLost` 六种。`NotSupported` 不算失败：它表示设备不支持这条测试，按不失败处理。

电脑上运行一小组后的比对输出：

```
baseline: fails=17 flakes=0 skips=0 (OpenCL CTS entries of the quick profile; piglit rows skipped: 9)
unique failures: 7
  Basic@arrayimagecopy3d,Timeout
  API,Fail
  API@clone_kernel_with_exec_info,Fail
  API@clone_kernel_with_svm_ptrs,Fail
  Images (API Info),Fail
  Images (API Info)@2D,Fail
  Images (API Info)@1Darray,Fail
baseline failures that pass here: 0
summary:
  total=238
  pass=217
  hard_failures=8
  ...
COMPARE-BASELINE: FAIL (7 unique failures)
```

退出码 0 = 没有本项目独有的失败，2 = 有，1 = 输入有错。末行 `COMPARE-BASELINE: OK` 或 `FAIL (<n> unique failures)`。

> 注意：`results.csv` 每行三列（`case,result,seconds`）。`run-opencl-cts.ps1` 给 `-Append` 时会在第二轮前面多写一行 `# run <时间>`，那一行不是三列，比对脚本会报错退出。交给比对用的一轮一个文件，也就是运行脚本不开 `-Append`。

## 电脑上的自测

电脑上只有 llvmpipe 这一档。它证明三个脚本与比对脚本能用，不作驱动的判据；通过率只记录。

### 脚本自测

```
pwsh -NoProfile -File tools\cts\test\run-tests.ps1
```

结果：`checks: 396`、`ALL PASSED`。其中 12 条要读 `mesa\src\mesa-26.0.8\src\panfrost\ci`，没有 `mesa\src\` 的工作树里这 12 条失败，与 OpenCL 无关。

判据两条：Vulkan 原有用例的条数与结果不变；新增用例全过。

平台选择的用例用开发板上 `clprobe -loader` 的原文（`tools\cts\test\opencl-clprobe-loader-two-same.out`）：两个平台的 `driver version` 相同，取第一个并写一行说明；版本不同仍停下。

自判不支持的用例用 `tools\cts\test\opencl-spir.out`（`test_spir` 判 `cl_khr_spir` 不支持时的输出）：以 0 退出记 `NotSupported`，退出码不为 0 记 `Crash`。

比对的部分用真实输入：基线样本逐行取自 26.3.0-rc2 的 `panfrost-g610-fails.txt` 原文（`tools\cts\test\opencl-baseline-fails.txt`），快速清单样本取自包内 CSV 的第 10、15、16、54、55 行（`opencl-compare-profile.csv`），结果样本取自电脑上一小组的 `results.csv` 原文（`opencl-results-sample.csv`）。

### 一小组实际运行

参数：

| 项 | 取值 |
|---|---|
| CTS 产物 | `<CTS 产物目录>` |
| 被测 DLL | x64 档的 `RusticlOpenCL.dll`，144,522,752 字节 |
| 环境变量 | `RUSTICL_ENABLE=llvmpipe` |
| `-ExpectDriver` | 被测 DLL 的提交号 |
| `-Filter` | `Compute Info\|Basic\|API` |
| `-TimeoutSec` | `120` |

```
$env:RUSTICL_ENABLE = 'llvmpipe'
pwsh -NoProfile -File tools\cts\run-opencl-cts.ps1 `
  -CtsDir <CTS 产物目录> `
  -Icd <x64 档的 RusticlOpenCL.dll> `
  -ExpectDriver <提交号> -Filter 'Compute Info|Basic|API' -TimeoutSec 120 `
  -OutDir <输出目录> `
  -ClProbe <x64 的 clprobe.exe>
```

`-Filter` 按正则匹配组名，`API` 同时选中了 `Images (API Info)`，因此实际运行了 4 组。结果见下表，末行是脚本的 `RESULT`：

| 组 | 结果 | 秒 | 说明 |
|---|---|---|---|
| `Compute Info` | `NotSupported` | 1.093 | `pci_bus_info` 报告不支持，其余 4 条通过 |
| `Basic` | `Timeout` | 120.121 | 第 60 条子测试 `arrayimagecopy3d` 超时，前 59 条通过 |
| `API` | `Fail` | 8.874 | 2 条失败：`clone_kernel_with_exec_info`、`clone_kernel_with_svm_ptrs` |
| `Images (API Info)` | `Fail` | 69.446 | 2 条失败：`2D`、`1Darray` |

```
RESULT groups=4 pass=0 fail=2 notsupported=1 crash=0 timeout=1 platform="rusticl" driver="26.0.8 (git-977e8e322a)"
RUN-OPENCL-CTS: DONE (0 crash, 1 timeout; see logs)
```

`Basic` 组在 llvmpipe 上很慢：120 秒时停在 `arrayimagecopy3d`（第 60 条），前 59 条通过。要运行完整组就调大 `-TimeoutSec`，缺省 5000 与 mesa 的 G610 作业同值。这一条不计入驱动判据。

判据三条：脚本正常结束（退出码 0）并有 `results.csv` 与末行 `RESULT`；比对脚本正常输出三段；驱动通过率只记录。

依据：本节的数与原文取自电脑上那一轮的 `results.csv`、`run-info.txt`、控制台输出与比对输出。

### 单个测试程序的复现

不经运行脚本，直接运行一个测试程序，用来在电脑上复现与验证 rusticl 前端的问题。参数是子测试名，不给就运行整组：

```
$env:OCL_ICD_FILENAMES = '<x64 档的 RusticlOpenCL.dll>'
$env:RUSTICL_ENABLE = 'llvmpipe'
$env:CL_PLATFORM_INDEX = '0'
cd <CTS 产物目录>\basic
.\test_basic.exe bufferreadwriterect enqueue_map_image
```

- 电脑上装有别家的 OpenCL 驱动时，加载器把 `OCL_ICD_FILENAMES` 给的实现排在第 0 个平台。
- llvmpipe 档只能复现 rusticl 前端与公共代码的问题。只在 panfrost 上出现的失败在电脑上不出现，例如 `Basic` 组的 `enqueue_map_image` 在 llvmpipe 上通过。
- 上表中 `API` 组的两条失败是 SVM 能力报告与实现不一致所致，`Printf` 组此前在电脑上 18 条里失败 16 条是输出没有跟随重定向所致，成因见"Math 组"一节末尾的两段；改正后的结果见"验证记录"。

## 开发板上的测试

整份快速清单在开发板上一遍估计要十个小时上下 `[推断]`，要放后台运行，做法见[开发板测试](../../../testing/board/README.md)。运行脚本一次只运行一组；开发板实测起点 DLL 那一遍 3 小时 21 分运行完 60 组里的 24 组，3D 图像组每组 47～53 分钟，剩下的组里还有 Math、Integer Ops 等大组（每组上限 5000 秒）。中途停下后用 `-Resume` 继续运行，已完成的组不重新运行。

### 拷什么

1. 拷 ARM64 的 CTS 产物目录到板上一个临时目录，例如 `C:\cts\20261029-041929`。
2. 拷 ARM64 的 `clprobe.exe` 到同一个临时目录，运行脚本按 `-ClProbe` 或上级目录找它。
3. 拷两份 ARM64 的 `RusticlOpenCL.dll`：起点的与分支的，分开放。

### 起点一遍

1. 用起点的 DLL 运行一次快速清单：

   ```
   pwsh -NoProfile -File C:\cts\run-opencl-cts.ps1 -CtsDir C:\cts\20261029-041929 `
     -Icd C:\cts\bin\start\RusticlOpenCL.dll -ExpectDriver <起点提交>
   ```

   结果：逐组打印一行，末行 `RESULT groups=... platform="..." driver="..."`。

2. 把 `results.csv` 拿回电脑，用 `-Suite opencl` 比对，记下各组的通过、失败、不支持数与本项目独有的失败清单。

### 分支一遍

1. 换成分支的 DLL，重复起点一遍的两步，比对输出另存一份。
2. 判：
   - 起点通过的组与子测试，分支上没有变成失败、崩溃或超时。
   - 回移清单里写了"影响哪些 CTS 组"的条目，对应子测试的结果照实记录。
   - 本项目独有的失败按组分给后续的工作，另行处理。

### 两遍都要看的日志

- 允许每个测试进程退出时的拆除行。判法见 [GPU 内核驱动 › 显存管理 › 页表 › 排障](../../../kmd/memory/page-tables/troubleshooting.md)的"进程退出时的预留区脱链"：`pg … unlink` 与 `pg … evict hook … idle group(s) suspended` 两行，不判出错；进程退出时出现 `FATAL_FAULT` 行按该节的检查方法查。
- 出现超时恢复（4101、4102）、真页错误或蓝屏时，记下当时正在运行的测试，这一组算失败，继续运行下一组，运行完另行处理。

### Math 组

Math 组（快速清单的 `Math`，程序 `math_brute_force/test_bruteforce`，参数 `-w`）在开发板上分两段运行，两段各 106 个子测试全过（见"验证记录"）。

内置数学函数的精度：libclc（LLVM 20.1.8，spirv-mesa3d 目标）有几个函数不满足 OpenCL C 规范，mesa 的 `src/compiler/spirv/vtn_opencl.c` 在 OpenCL.std 扩展指令的翻译里替换或修正它们。改动只在 OpenCL 内核的路径上，Vulkan 与 D3D 不经过。

| 函数 | libclc 的问题 | 本项目的做法 |
|---|---|---|
| `sinpi`、`cospi`、`tanpi` | 结果为零时取错符号：规范第 7.5.1 节要求 `sinpi(n)` 取 x 的符号、`cospi(n + 0.5)` 为 +0、`tanpi(n)` 对偶数 n 取 x 的符号而对奇数 n 取反；libclc 按整数部分的奇偶翻转符号，整数（或半整数）输入的零号正好相反 | libclc 的结果为零时按规范重写符号，任意位宽 |
| `erfc`（32 位，x 在 [1.25, 28)） | `z` 只截掉低 12 位尾数（fdlibm 原式截 13 位），`z*z - 0.5625` 在 \|x\| 约 1.85 以上不能用 float 精确表示，舍入误差经 `exp` 放大：x 约 8 时达 60 多 ulp，超过规范第 7.4 节的 16 ulp | 按 fdlibm 的截法重算这一段，系数与 libclc 相同。按同一运算顺序做 float32 仿真，[1.25, 10.1) 上最大误差约 3.2 ulp。x 约 9.3 以上时结果下溢为 0，与原实现相同；不支持 float 次正规数的设备上规范允许这样 |
| `tgamma`（16、32 位） | 用 `exp(lgamma(\|x\|))`，`lgamma` 在 \|x\| 较大时的绝对误差经 `exp` 放大成几十 ulp；x = ±0 返回 +inf（规范要求 ±inf）；\|x\| 较大的负非整数在 Γ(\|x\|) 溢出后返回 +inf（规范要求带符号的 0） | 整个替换：[0, 1) 上用 12 次多项式逼近 Γ(1 + t)，其余按递推连乘（双 float 累积舍入），负数用反射公式；16 位按 32 位算完再转回。float32 仿真与 double 的 Γ 比较：x > 0 最大 1.5 ulp，x < 0 最大 4.3 ulp。64 位仍用 libclc |

- 这些实现的运算一律标 `nir_fp_exact`：双 float 的余项（`fma(a, b, -a*b)` 或 Dekker 拆分）不能被代数化简消掉。
- OpenCL 内核在 vtn 里按非结构化控制流生成，因此只能用 `bcsel` 选值，不插入 NIR 的 `if` 与循环。
- 除法用倒数乘法加一次 `fma` 残差修正（误差约 0.5 ulp）：后端的 `fdiv` 只是 `a * rcp(d)`，误差 1.5～2 ulp，这几个函数的误差预算不够用。

`printf` 的 64 位整数：OpenCL C 的长度修饰 `l` 表示 64 位整数，主机 C 库的 `l` 却是 `long`。Windows（LLP64）上 `long` 只有 32 位，当按 `%lx` 打印 64 位整数时只取到低 32 位。因此 mesa 的 `src/util/u_printf.c` 打印 64 位整数之前，把整数转换（`d`、`i`、`o`、`u`、`x`、`X`）的长度修饰换成 `ll`。

`printf` 的 `%p`：设备指针在 `printf` 缓冲区里占 8 字节。32 位进程（x86 实体）里主机 C 库的 `%p` 只取 4 字节，只打印出地址的低 32 位，而本驱动的 GPU 地址可以在 4 GiB 以上。因此 32 位主机上 `src/util/u_printf.c` 把 `%p` 换成 64 位整数的转换，输出形状与 64 位主机的 `%p` 相同：Windows 为 16 位大写十六进制、不带 `0x`，例如 `00000001FFFF4000`；其余 C 库为 `0x` 加小写十六进制。64 位主机仍用主机的 `%p`。`Printf` 组 `address_space` 的 `%p` 子项按十六进制解析输出，再与内核写回的 64 位地址比较，两种形状都能通过。

`printf` 写到哪里：内核的 `printf` 输出写到进程当前的标准输出。OpenCL 驱动静态链接 C 运行库，库内的 `stdout` 只绑定库载入时的标准输出句柄；应用用 `freopen` 或 `_dup2` 重定向自己的 `stdout` 之后，库内的 `stdout` 不跟着变。因此 rusticl 每批输出调用 `rusticl_printf_stream_open`（`src/gallium/frontends/rusticl/rusticl_system_bindings.c`）：按 `GetStdHandle(STD_OUTPUT_HANDLE)` 复制句柄另开一个流，写完关闭。进程没有标准输出时退回库内的 `stdout`，写完刷新。

`Printf` 组（`printf/test_printf`）正是这样取输出的：每个子测试先用 `freopen` 把 `stdout` 指到临时文件，运行内核，再读回文件比对。输出没有跟随重定向时，报错原文是 `verifyOutputBuffer failed with kernel:`，`got:` 一行为空。

SVM 的能力：Windows 上不能分配 SVM 指针（`clSVMAlloc` 返回空指针），`CL_DEVICE_SVM_CAPABILITIES` 报 0，扩展 `cl_arm_shared_virtual_memory` 不报。带系统级 SVM 的 gallium 驱动（llvmpipe）同样按此报告，判定在 rusticl 的 `Device::api_svm_supported`。`API` 组的 `clone_kernel_with_exec_info` 与 `clone_kernel_with_svm_ptrs` 据此跳过。

下面三类现象出现时，不能合并为某个数学函数的精度错误：

- 输出未写入：短复现中出现 `0xacdc` 与非 NaN 输入对应的异常 `-nan`，该次内核日志没有页错误与超时恢复；整组中的同类输出也早于页错误。因此，不能将全部未写入输出归因于设备丢失。
- 近零地址页错误：整组出现 VM 36、地址 `0xab00` 的错误。组 4171 的提交在抢占时尚未执行，重新提交后首次写入队列环；现有日志没有发生错误的具体指令与当时的命令流字节，成因尚未确定。
- 重建后的用户态崩溃：创建新组返回 `0xC0000017`，上下文重建失败；下一次建批返回空指针，计算派发入口未检查，随后登记全局缓冲时访问无效批次。该路径的修复与页错误是否源于 GPU 内核驱动无关。

上下文重建与 BO 缓存复用的约束见[Flush 与等待的设计](../../../d3d-umd/gallium/flush-wait/design.md)。本机修复与取证库不能替代开发板验收；各次实测结果见“验证记录”。

运行方式：包里的 OpenCL 驱动已向系统注册时，`run-opencl-cts.ps1` 的 `-Icd` 再指定同一份，`clprobe -loader` 会列出两个 `driver version` 相同的平台。脚本此时取第一个继续，并写一行说明看到几个、取了哪一个：

```
platform: 2 platforms match 'b2743a7aee' with the same driver version "26.0.8 (git-b2743a7aee)"; using platform[0] name="rusticl"
```

`driver version` 不同的多个匹配仍然停下，把看到的平台表打出来。停下时设 `OCL_ICD_FILENAMES` 后直接运行 `test_bruteforce.exe -w`。

#### 一个进程同时开几个组

程序为 CTS 的线程池每条线程建一个命令队列（`test_conformance/math_brute_force/common.h` 的 `ThreadInfoUnary::tQueue`），线程数取逻辑核数、RK3588 是 8，因此每个函数测试同时有 8 条工作线程队列加 1 条 `gQueue`。rusticl 每条 `cl_command_queue` 建一个 `pipe_context`（`core/queue.rs` 的 `SendableQueueContext::new`），gallium panfrost 的每个上下文建一个 WDDM 组（`pan_csf.c` 的 `csf_init_context` 里 `csf_wddm_group_create`），因此**一个 Math 进程同时持有 9 个 GPU 组**，而内核只有 8 个 CSG 槽，第 9 个组的绑槽会推迟（内核日志 `bind deferred … no free CSG slot`）。

#### 复现

开发板上运行几分钟：

```
$env:OCL_ICD_FILENAMES = 'C:\cts\bin\fixed\RusticlOpenCL.dll'
$env:CL_PLATFORM_INDEX  = '<按 clprobe 的 driver version 选出的序号>'
cd C:\cts\<产物目录>\math_brute_force
.\test_bruteforce.exe -w erf erfc half_log log fmod hypot isgreater ceil cospi exp2 fabs
```

- 函数名就是 `test_bruteforce` 的函数名参数，可多写几个；取三次出过问题的那一部分即可。
- 单线程对照：设置 `$env:CL_TEST_SINGLE_THREADED = '1'` 后运行同一命令，仅一条工作线程队列，加上 `gQueue` 共两个组。
- 默认线程对照：运行 `Remove-Item Env:CL_TEST_SINGLE_THREADED -ErrorAction SilentlyContinue` 后重新启动测试进程；RK3588 上八条工作线程队列，加上 `gQueue` 共九个组。
- 先使用仅取证库完成两种线程配置，再使用修复库重复两次；每次分别保存标准输出、标准错误、退出码和同时间段的内核日志。
- 每个函数在 `-w` 下运行 256 批 × 6 种向量宽度（`gWimpyReductionFactor` 32 时的 `jobCount` 与 `gMin/MaxVectorSizeIndex`），一个函数约十几秒到一分钟，十来个函数在几分钟内结束。

#### 读回之前等什么

程序用阻塞映射读回（最后一次映射阻塞，其余不阻塞，注释写 in order queue），rusticl 在队列工作线程里把 GPU 的结果抄给应用。panfrost 的读映射等这块 BO 上各上下文的写点：每块 BO 记每个上下文一项 {提交栅栏, 读点, 写点}，各上下文的提交栅栏到点即该上下文此前的提交全部完成，与同进程别的上下文（一个 Math 进程 9 个）的执行顺序无关。同 VM 共用的时间线不用于判空闲：它的读数按各组的完成顺序增长，值更大的组先落地就把值更小的点推过去。本上下文记过提交失败时读映射返回失败。判定在 `src/gallium/drivers/panfrost/pan_bo_sync.h`，x64 主机单测 `pan_bo_sync_test` 用开发板 Math 组的栅栏读数逐组断言。写映射、读写映射与判忙也用这份记录：写映射与读写映射等不到点时照样交出映射，不拒绝。

#### 上下文栅栏的等待要看读数，不只看返回码

`pan_wddm_fence_wait_from_cpu` 只复核 TDR 饱和值，不复核栅栏读数是否到点；CPU 等待回 0 而读数落后于点时，它照样回 0。`panfrost_fence_finish` 一直按 `pan_fence_wait.h` 的判定收尾（读数没到点不算完成），`panfrost_wait_context_fence` 原先只看返回码，读回路径据此在作业写完之前读。现在两处走同一份判定（`pan_context_fence_wait_action`）：到点才算完成，读数落后就再等一轮（1 ms 一轮，受等待超时约束），设备丢失、提交失败与超时按失败返回。x64 主机单测 `pan_fence_wait_test` 的 `test_context_fence_actions` 逐组断言，并数出改前会当完成的组数。

#### 重建失败后的计算派发

判定在 `src/gallium/drivers/panfrost/pan_launch_guard.h`，`panfrost_launch_grid` 在取批与前置屏障之后调用它。空批一律拒绝，日志区分“上下文丢失（重建失败）”与“建批分配失败”；随后按提交失败记账。x64 主机单测 `pan_launch_guard_test` 用开发板组号 `2147483712`、上下文等待点 `12831` 与重建失败后的 `is_init 0` 逐组断言，并覆盖重建成功后的下一次派发与健康路径。

#### 命令流与缓存复用

每个批次的命令流和描述符来自其私有池，但批次清理后，BO 会进入整个设备共用的缓存。缓存取出、过期释放与阻塞等待通过 `panfrost_bo_wait` 判断空闲：除 BO 在 VM 时间线上的点外，还等这块 BO 记录的原上下文栅栏点。VM 时间线由同进程所有组共同推进，别的组先完成会把点推过去；原组的信号排在自己的上下文栅栏上。两个条件都满足才取出；超时 0 的取出在原上下文点没到时视为忙，阻塞等待在原上下文点到达前不返回成功，VM 等待消耗的时间从超时里扣掉，总等待不超过调用方给的超时。不读上下文对象，记录的栅栏由持有者引用保活；设备已移除时按忙返回，原上下文已销毁但设备未移除时识别不了，点没到就按未完成处理；栅栏饱和按设备丢失处理，不交出这块 BO。普通 BO 没有记录原上下文点，判定不变。仅凭两次提交使用相同 GPU 地址，不能证明同时使用同一块 BO；须同时关联分配句柄、原提交上下文栅栏及复用时的读数。设计与判定的完整规则见[Flush 与等待的设计](../../../d3d-umd/gallium/flush-wait/design.md)的"BO 的空闲判定"一节。

#### 取证日志

`read-back map trace` 记录首次读回映射。累计计数行 `BO cache stats (...)` 在每新建 1,000 块 BO 与设备销毁时写；rusticl 在进程退出时不销毁设备，OpenCL 进程取最后一行 `new BO milestone` 的累计值。行内 `sync_full_waits` 是一块 BO 的 8 项访问记录已满、记新访问之前先等一项完成的次数，`sync_dropped` 是设备丢失而没记下访问的次数。它们不覆盖每个提交，不能用缺少日志行证明没有发生对应操作。

#### 多线程与单线程对照

多线程（缺省）每个 `test_bruteforce` 进程有 8 条工作线程队列加 1 条 `gQueue`，共 9 个上下文与 9 个组，缓存复用的竞争只在这时出现；单线程（`CL_TEST_SINGLE_THREADED=1`）只有 2 个组。判读时两遍各有自己的短复现与整组日志：单线程两遍应没有失败项（`erfc` 的精度已按上面的表修正）；多线程两遍若仍有没写入的输出，结合同一时间段的 GPU 内核日志判读，不能只看输出位型判定成因。整组的 `BO cache stats` 统计行与短复现各自的统计行分开记录，不相互代替。

#### 判读

| 看到 | 含义 |
|---|---|
| `… vs. 0xffffdead … at index: 0` 或实际 half 为 `0xacdc` | 结果与测试程序预填值相同，是未写入的证据；可能为读回过早、提交未执行，或命令流及描述符被提前复用，不能仅凭结果确定是哪一种 |
| `ERROR: <函数>: -nan ulp error at <输入> (0x…): *<期望> vs. -nan` | `0xffffdead` 的 FP32 表示为负 NaN，故该输出与预填值未被覆盖相符；但 `%f` 没有输出实际位型，不能将所有 `-nan` 一律判为预填值。须结合输入、期望结果与映射取证，区分异常 NaN 和数学定义允许的 NaN |
| `MESA: error: panfrost: submit failure: <原因> (ret=…), group …, context point …, fence value …` | 提交、GPU 等待或 GPU 信号失败；行里有原因、组号、上下文等待点与 fence 当前值。同一原因只写第一次，之后每 64 次一行计数 |
| `MESA: error: panfrost: compute launch skipped: no TLS/shared memory block …` | 线程栈块或工作组共享内存块没建出来（显存不足），这次派发没有交出。若把线程栈/共享内存（WLS）基址 0 交给 GPU，着色器会写到地址 0 加偏移，与 `va 0x5540`/`0x5580` 一类页错误相符 `[推断]`：工作组共享内存的实例步长是 `pan_wls_adjust_size(wls_size)`（`wls_size` 0x540 调成 0x800），地址正是 `0x540 + 10 × 0x800` |
| `MESA: error: panfrost: fence wait reports the device lost (fence …, point …, current …, wait ret …)` | 等待发现设备丢失或读数饱和；这次等待返回失败（OpenCL 回 `CL_OUT_OF_RESOURCES`），不再当成完成 |
| `MESA: error: panfrost: fence wait refused: this snapshot was created after a failed submit …`、`panfrost: fence snapshot after a failed submit …` | 建快照的上下文已记过提交失败：这份快照的等待一律失败，调用方不读回未写入的缓冲 |
| `MESA: error: panfrost: resource read-back waits refused (rsc=… alloc=… size=…, context point …, fence value …, submit failed …); map returns NULL`、`… context fence wait ret …); map returns NULL` | 读回之前的等待没等到点：本上下文记过提交失败，或本上下文的提交栅栏没到点（后一种行末给出等待的返回码）。这次映射不交出，OpenCL 一侧的映射事件转 `CL_OUT_OF_RESOURCES`。行里有资源、分配句柄、字节数、本上下文等待点与同一栅栏的当前值 |
| `MESA: error: panfrost: map refused: map after a read-back wait that did not reach its point …` | 上一条对应的映射拒绝行，给出资源、格式、修饰符与范围 |
| `MESA: error: panfrost_context_reinit failed (ret=…)`、`csf_wddm_group_create failed (ret=%d)` | 重建上下文失败，组句柄已清 0；`ret` 是建组返回的 gallium 侧返回码（0 成功，负值 `-errno` 或 `-1`），内核返回码看下一行 |
| `MESA: error: pan_wddm_kmod: D3DKMT…CreateContextVirtual(group) failed (nt=…, live groups in this process …); no group handle is handed out` | 组（WDDM 上下文）没有建出来，不交出组句柄；`nt` 是内核返回码：`0xC0000017` 是分配失败（`driver/ddi_ctx.c` 的 `RKG_CONTEXT` 分配），组数上限回 `STATUS_DEVICE_BUSY`；`live groups in this process` 是本进程活着的组数 |
| `clEnqueueMapBuffer … failed! err: -5`、`clFinish failed:-5` | 修复后的正确结果：等待按 `CL_OUT_OF_RESOURCES` 失败，程序不再读回未写入的缓冲 |

判据：出现确认未写入的输出（`0xffffdead`、`0xacdc` 或结合输入与映射证据确认的异常 `-nan`）、页错误或设备丢失即不通过；整组在 5000 秒内运行完毕，失败仅剩精度类，逐条记录。

### 另出的包

回移改了 gallium panfrost 与 Mali 编译器时，D3D 用户态驱动与 Vulkan 驱动也变了：另出三份 D3D 用户态驱动与 Vulkan 包，出驱动包、装包，回归 `run-stage2-t4b.ps1 -Session1 -GlExpect pass` 要 0 失败。

## 判据

| 序 | 判据 |
|---|---|
| 1 | `RESULT` 行里的 `groups` 等于要运行的组数，`crash` 与 `timeout` 为 0 |
| 2 | 比对末行是 `COMPARE-BASELINE: OK`，本项目独有的失败为空 |
| 3 | 起点通过的组与子测试，分支上没有变成失败、崩溃或超时 |
| 4 | 回移清单里写了影响组的条目，对应子测试的结果与预期一致，或写明未变成预期 |
| 5 | 内核日志里没有超时恢复（4101、4102）与真页错误，只有进程退出时的拆除行 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 30.0.1106.1358 | Math 组短复现 `test_bruteforce.exe -w`：11 个测试里 6 个失败（24 个子测试里 8 个）。两类读数都属于输出没有写入（`0xffffdead`、`0xacdcacdc`，单目用例印作 `-nan`）。整组没有运行 |
| 2026-11-07 | 30.0.1107.353 | Math 整组第一次跑完（9 分 43 秒）：106 个测试失败 31 个，210 个子测试失败 33 个；`0xffffdead` 9 行、`acdc` 8 行，输出没写入的那一类还在，判据不通过。11 个函数的短复现失败 7 个，同样有这两类读数。内核没有页错误与超时恢复 |
| 2026-11-07 | 30.0.1107.1147 | 运行器按驱动版本串选中平台（`2 platforms match ... using platform[0]`）。短复现 114 秒，11 个测试失败 4 个、24 个子测试失败 4 个：`0xffffdead` 0 行、`acdc` 1 行、`-nan` 2 行，另有 `erfc` 精度错误，无页错误。Math 整组在 `pow` 的 fp16 用例中崩溃（访问违例，退出码 -1073741819，`RusticlOpenCL_arm64.dll` 的 `panfrost_batch_add_bo_old+0x1c`），61 个子测试失败 24 个，363 秒；内核有一次近零地址 `0xab00` 的读页错误，出在被抢占后重新提交的作业上，之后重建上下文时建组失败，派发拿到空批次。判据不通过 |
| 2026-11-07 | 30.0.1107.1147，OpenCL 库换为带重建失败防护与取证行的版本 | 短复现多线程两遍（取证库、修复库）仍有没写入的输出：`0xffffdead` 2 与 1 行、`acdc` 5 与 2 行、`-nan` 6 与 8 行；`CL_TEST_SINGLE_THREADED=1` 的两遍只剩 `erfc` 精度一项。Math 整组 579 秒跑完，没有崩溃；106 个测试失败 50 个、210 个子测试失败 58 个，`0xffffdead` 16 行、`acdc` 29 行、`-nan` 53 行。这一遍没有建组失败，防护代码没有被走到。取证行 `BO wait overtaken` 在每一遍都出现。内核日志没有页错误与超时恢复。判据不通过 |
| 2026-11-08 | 30.0.1108.623 | OpenCL 短复现通过。Math 两段没有运行成：运行脚本按驱动版本串选平台时取错了 mesa 提交，末行 `RUN-OPENCL-CTS: FAIL (cannot pick platform by driver version …)` |
| 2026-11-08 | 30.0.1108.649 | Math 两段各 106 个子测试全过，`RESULT groups=1 pass=1 fail=0`；没有整卡复位，没有找不到组的作业。进程退出时内核日志每段有 6 行 `sched: group … on faulting VM …: FATAL_FAULT (faulted fence 0, none in flight)`：VidMm 在销毁上下文之前先撤了预留区，GPU 内核驱动按页错误处理了空闲的组（GPU 内核驱动的问题，见内核调度的排错说明），不影响测试结果 |
| 2026-11-10 | 30.0.1110.405 | 快速清单注释掉的三组（`Multiple Device/Context`、`Allocations (single maximum)`、`Allocations (total maximum)`）：`RESULT groups=3 pass=3 fail=0`，19 个子测试全部通过；最大分配期间内核日志 2 行 `map kernel object … failed: 0xc000009a`，测试仍通过。`Conversions`（`test_conversions -w`）：第 0～672 项中 612 项通过，60 项涉及双精度、设备不支持；第 672 项 `convert_half_rtp( ushort )` 编译时 `NIR validation failed after nir_lower_convert_alu_types`（16 位源生成 `ufind_msb`），进程退出，其后各项没有运行 |
| 2026-11-11 | 无（电脑，x64 档，llvmpipe） | 三个测试程序直接运行：`test_basic bufferreadwriterect enqueue_map_image` 2 条全过；`test_printf` 18 条全过；`test_api` 150 条全过。开发板没有运行 |
| 2026-11-12 | 30.0.1112.1216 | `Conversions`（`test_conversions -w`）`PASSED 900 of 900 sub-tests`，`RESULT groups=1 pass=1`。快速清单（CTS 产物 `C:\cts\ocl\20261111-082814`）运行完前 35 组后停下：721 个子测试中通过 620、失败 79、崩溃 4、超时 1、不支持 17。五处结果变差：`Compute Info@device_uuid`（`Node mask  : 00000000` 而 LUID 有效）；`Basic` 读回 16383×16384 图像时设备丢失（`D3DKMTSubmitCommand failed (nt=0xC01E0200)`），同一进程此后 68 个子测试失败；`API@sub_group_dispatch` 崩溃（`!b->shader->info.workgroup_size_variable`）；二维图像内核读写三组崩溃（`dim == 1`，`pan_cmdstream.c`）；图像填充三组的三维图像在层数超过 256 时只填前 256 层。内核日志没有页错误与超时恢复 |
| 2026-11-12 | 30.0.1112.2321 | 上一行五处变差的修复上板：设备 UUID 一项（节点掩码）、二维图像内核读写三组、`API@sub_group_dispatch`、三维图像深度超过 256 层的填充四处通过；`Basic` 大图像读回的设备丢失见下一行 |
| 2026-11-13 | 30.0.1113.924 | `Basic`：`imagedim_non_pow2` 单独运行 `Pass`；整组失败的子测试只剩 `enqueue_map_image` 1 个（11-04 起点为 2 个），页错误与超时恢复 0 |
| 2026-11-14 | 30.0.1114.155 | 快速清单里的两组单独运行（单组上限 6 小时，CTS 产物 `C:\cts\ocl\20261111-082814`）：`Images (clCopyImage 2Darrayto3D)` `PASSED 75 of 75 sub-tests`，1886 秒；`Images (Kernel 3D float)` `Pass`，9764 秒；`RESULT groups=2 pass=2 fail=0`。两组运行期间测试进程每分钟用掉约 60 秒 CPU 时间（一个核占满），不是停止响应；1200 秒、5000 秒的上限不够。内核日志 E 0、超时恢复 0、页错误 0 |

## 术语

组、子测试、总结行、快速清单等术语见[参考](reference.md)的术语一节。
