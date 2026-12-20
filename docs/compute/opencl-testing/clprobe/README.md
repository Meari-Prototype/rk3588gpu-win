---
id: CMP-CTS-PROBE
title: clprobe
paths:
  - mesa/tests/clprobe/clprobe.c
---
# clprobe

`clprobe` 是一个 OpenCL 探针程序：载入一个实现，列平台与设备，编译一个向量加内核，把 100 万元素的结果与 CPU 参考结果逐个比对，用文本报告结果。它不开窗口，没有可见画面，不改注册表，不写 OpenCL 的厂商清单。

## 职责

- 负责：在 OpenCL 驱动未注册进系统时，验证一个实现能列设备、能编内核、结果与 CPU 参考一致。
- 程序自己 `LoadLibraryW` 载入实现，不依赖 ICD 注册。驱动没有写进 `HKLM\SOFTWARE\Khronos\OpenCL\Vendors` 时也能测。
- 程序输出英文，源码注释中文。中文经 ssh 传回会变成乱码。因此程序的字符串一律英文。
- 不负责：性能上限，归[回归与实际程序](../apps/README.md)（`CMP-CTS-APPS`）。
- 不负责：一致性测试集，归[一致性测试](../cts/README.md)（`CMP-CTS-CTS`）。

## 用法

两种调用方式二选一。没有参数时打印用法并以 64 退出。

```
clprobe -icd <DLL 路径> [-evquery] [-multiq [N]] [-writeread] [-groupfault] [-semloop <N>] [-destroyhang]
        [-platform <子串>] [-device <子串>]
clprobe -loader [-evquery] [-multiq [N]] [-writeread] [-groupfault] [-semloop <N>] [-destroyhang]
        [-platform <子串>] [-device <子串>]
clprobe -help
```

- `-icd <DLL 路径>`：直接载入一个 ICD 动态库。缺省用法，上板用这一条。
- `-loader`：载入 `OpenCL.dll`（Khronos ICD 加载器），每个入口按名字取。电脑上用它测已注册的驱动。
  - 加载器还会列出别的已注册实现。装了兼容包 `Microsoft.D3DMappingLayers` 的机器上有一个名为 `OpenCLOn12` 的平台（OpenCL 建在 D3D12 之上）。它按 DXCore 的 D3D12 核心计算属性列适配器，回答 `CL_DEVICE_GLOBAL_MEM_SIZE` 时以 `D3D_FEATURE_LEVEL_1_0_CORE` 建一个 D3D12 设备；无法创建时它抛出的 C++ 异常越过 `clGetDeviceInfo`，进程以 `0xC0000409` 结束（依据见 [design.md](design.md#openclon12-平台的跳过)）。
  - 本驱动的 D3D12 用户态驱动在 D3D12 关闭开关命中时拒绝建设备，而 DXCore 照样把本适配器列为 D3D12 核心计算适配器。D3D12 缺省打开，所以缺省配置下不跳过；平台名是 `OpenCLOn12`、且关闭开关命中时（环境变量 `RK_D3D12` 恰好是 `0`，或有文件 `C:\rock5t\rk_d3d12_off.txt`，或有本 exe 同目录的 `rk_d3d12_off.txt`），程序不查询这个平台的设备，打印一行 `SKIP platform=OpenCLOn12 reason=d3d12_switch_off (the platform creates a D3D12 device to answer CL_DEVICE_GLOBAL_MEM_SIZE)`，其余平台照旧列完、后面几项照旧运行。这一行不计入 `pass` 与 `fail`。
- `-evquery`：六项之后多运行一项 `evquery`，核对一条命令执行期间应用线程查询事件状态与注册回调不被阻塞。缺省不运行，缺省输出的项数不变。
- `-multiq [N]`：多运行一项 `multiq`，N−1 条队列循环派发按工作组求和的内核（声明 `__local float tmp[1024]`），第 N 条队列循环派发短内核，每组的和与单队列的结果逐项比较。N 缺省 9，比每块 BO 记录的上下文数（`PAN_BO_SYNC_SLOTS` = 8）多一条。
- `-writeread`：多运行一项 `writeread`，队列 A 上读缓冲 X 的内核与阻塞写 X 的新值竞争，另 8 条队列循环派发短内核；内核读到的旧值不得被新值顶掉。
- `-groupfault`：多运行一项 `groupfault`，一个故意写未映射地址的内核使组进入故障，之后同一队列再入队两个正常内核并核对结果。CPU 设备上不运行。
- `-semloop <N>`：多运行一项 `semloop`，循环建、放 N 个信号量，打印进程私有字节与句柄数的差值；判据按 N=1000 与 N=10000 两次运行比较。
- `-destroyhang`：多运行一项 `destroyhang`，起一个子进程扮演对端，导入它导出的信号量，自己建一条队列排一次 GPU 等待与一个作业，再释放程序、内核、缓冲、队列、信号量与上下文。对端收到命令之前不发信号：释放开始 2 秒后只打一行 `INFO`（释放是否返回、本队列的线程还剩几个），不判，因为规范要求队列上的命令完成之后队列才删除。随后让对端发信号，对端回 `peer signaled err=0` 之后 10 秒内释放返回、本队列的线程（建队列前后两次线程号快照之差）都消失为通过，打印发信号到线程退出的毫秒数；对端回不来或 `err` 非 0 判 FAIL；10 秒内没有收尾就打印仍在的线程号与取栈的办法并以 2 退出。判据按这些线程号，不按线程总数。建队列没有多出线程、或取不到线程列表（快照失败，或线程多到记不下）时判据退回"发信号之后释放返回"。内核是否还等在那里打普通说明行；已完成、事件带错误码、`clGetEventInfo` 失败（以及 `clFlush` 与 `clGetEventInfo` 入口缺失）与释放返回的错误码只打 `WARN`，都不改结论。
- `-platform <子串>`、`-device <子串>`（两个模式都可用）：只用名称含该子串的平台，并在其中只用名称含该子串的设备，ASCII 大小写不敏感。`-platform` 没有匹配时列出全部平台名，`platforms` 一项以 `reason=no_match` 判 FAIL，其后各项记 `TEST <名字> SKIP`、不计入 `pass` 与 `fail`，退出码 1（平台不存在说明实现没有装上）。`-device` 没有匹配时打印 `SKIP step=devices … reason=no_match` 并列出全部设备名，`devices` 与其后各项记 `TEST <名字> SKIP`、不计入 `pass` 与 `fail`，没有别的失败时退出码 0（这台机器上没有该设备，不是被测实现的失败）。给了任一项时，报 `cl_khr_device_uuid` 的设备另打一行 `luid`。
- `-help`、`--help`：打印用法，退出码 0。

五项运行方式在六项之后追加运行，缺省不运行，缺省输出的项数不变。每一项的用途、命令与判据见 [testing.md](testing.md) 的"五项运行方式"一节。

退出码：0 表示全部测试通过，1 表示有测试失败，2 表示 `destroyhang` 的释放或队列线程没有收尾（对端发信号之后 10 秒仍没完成，或对端没能发信号时释放未返回），64 表示用法错。

两个模式取入口的方式不同，差别与原因见 [design.md](design.md)。六项测试与五项运行方式的判据、编译与自测命令、输出样例见 [testing.md](testing.md)。

## 模块行

程序在 `TEST platforms` 那行之后另打一行或几行 `module <全路径>`，列出本进程里文件名以 `RusticlOpenCL` 开头的模块。判定六项测试时不用这些行。

- 取法：`EnumProcessModules` 扫本进程的模块表，文件名从全路径的最后一个反斜杠之后算起，不区分大小写。
- 三个进程的名单不一样。原生 ARM64 进程是垫片 `RusticlOpenCL.dll` 与 `RusticlOpenCL_arm64.dll`。x64 模拟进程是同一个垫片与 `RusticlOpenCL_x64.dll`。32 位进程只有 `RusticlOpenCL_x86.dll`，不经垫片。
- 用处：回归按这几行判 x64、x86 进程装的是哪一份实体，不按平台名猜。判法见[回归与实际程序](../apps/testing.md)（`CMP-CTS-APPS`）的"回归的 OpenCL 轮"一节。
- 取不到模块表时打 `modules: unavailable, …`，没有这类模块时打 `modules: no RusticlOpenCL* module is loaded in this process`。这两种情况都写明原因，不影响末行 `RESULT`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/clprobe/clprobe.c` | 程序本体：入口解析、平台与设备列表、向量加内核、结果比对 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
被依赖：无
<!-- docs-tree:deps:end -->

## 失败时的排查信息

每个失败打印一行 `FAIL`，字段固定。信息类查询失败打印同样字段的 `WARN`，末段多写一个 `(informational)`：它不改这一项的结论，也不计进末行 `fail`，只提示这个实现没报某项。

| 字段 | 含义 | 例子 |
|---|---|---|
| `step` | 失败的调用 | `step=clGetDeviceIDs` |
| `object` | 哪个对象失败 | `object=platform[0]`、`object=buffer:c`、`object=kernel:vecadd` |
| `param` | 这次调用的关键参数与取值 | `param=CL_DEVICE_TYPE_ALL num_entries=0` |
| `err` | 错误码与名字；Win32 失败写 `werr=<GetLastError()>` | `err=-30 (CL_INVALID_VALUE)` |

内核编译失败时另打印构建日志的前 20 行，每行前缀 `   | `，并写出日志总字节数。日志超过 20 行时后面不打印。

| 现象 | 原因 | 怎么查 |
|---|---|---|
| `step=LoadLibraryW ... werr=126` | 找不到文件，或 DLL 位数与进程不符（位数不符也报 126） | 核对路径；用 `dumpbin /headers` 看机器类型是 AA64 还是 8664 |
| `step=LoadLibraryW ... werr=193` | 文件不是 DLL | 核对扩展名与文件头 |
| `param=clIcdGetPlatformIDsKHR err=0 (not returned)` | 这个 DLL 不是 ICD，或者它不提供这个入口。Windows 随系统提供的 `OpenCL.dll` 是加载器，用 `-icd` 载入它必然是这一条；电脑上实测如此 | 改用 `-loader`；或用真正的 ICD，例如显示适配器软件键里 `OpenCLDriverName` 指的那个 DLL |
| `step=ResolveFromDispatch ... (null entry)` | 分派表里这一项是空指针，实现少提供了入口 | 看同一行写的入口名；对照实现声明的 OpenCL 版本 |
| `param=CL_DEVICE_TYPE_ALL err=-1 (CL_DEVICE_NOT_FOUND)` | 平台没有设备，常见于探测不到硬件的实现 | 先看 `TEST platforms` 的输出是不是预期的实现 |
| `TEST build FAIL` + `err=-11 (CL_BUILD_PROGRAM_FAILURE)` | 内核编译失败 | 看后面 20 行构建日志：编译器找不到、语言版本不支持、选项不支持都在这里 |
| `TEST vecadd FAIL` + `mismatches` 非 0 | 结果不对，或读回的数据不完整 | 看打印的几个 `mismatch` 行（最多 8 个）里的 `got` 与 `expect`；再看 `sample` 行是否合理 |
| `kernel time` 只有零点几毫秒 | 实现没有真正等设备执行完就返回，或数据全在缓存里 | 这不是判据，只是记录。需要确认时看实现自己的日志 |

ICD 的路径可以从显示适配器的软件键找：`HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<序号>` 下的 `OpenCLDriverName`（64 位）与 `OpenCLDriverNameWow`（32 位）。电脑上 NVIDIA 与 Intel 的 ICD 就是这样登记的。

## 本目录的文件

- [design.md](design.md)：两个模式的差别、核心入口从哪取、设计选择、依赖的原因。
- [testing.md](testing.md)：六项测试与五项运行方式的判据、编译、电脑上的整链自测、输出样例、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| ICD | 一个 OpenCL 实现的动态库，由厂商提供 |
| ICD 加载器 | Khronos 提供的 `OpenCL.dll`，按注册信息找出全部 ICD 并把调用分派到它们 |
| 分派表 | 平台对象里的函数指针数组，ICD 用它交出核心入口；布局见 `cl_icd.h` |
| 局部工作组 | 一次调度里同组的工作项数，OpenCL 里叫 local work size |
