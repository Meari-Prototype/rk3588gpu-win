# clprobe 的测试

- 文档号：`CMP-CTS-PROBE`。

本文件写 clprobe 的六项测试与五项运行方式的判据、编译与自测命令、输出样例与验证记录。

## 测试项与判据

程序缺省按顺序执行六项，每项打印一行 `TEST <名字> PASS|FAIL`。五项运行方式（`-multiq`、`-writeread`、`-groupfault`、`-semloop`、`-destroyhang`）在六项之后追加运行，各自也打一行 `TEST <名字> PASS|FAIL`；缺省不运行，缺省输出的项数不变。五项见下面的"五项运行方式"一节。

| 名字 | 做什么 | PASS 的条件 |
|---|---|---|
| `load` | 载入模块，解析入口 | 模块载入成功，且本模式的入口都取到。`-loader`：从 `OpenCL.dll` 按名字取 20 个去重入口，缺的报 `step=ResolveFromModule`；`-icd`：只核 `clGetExtensionFunctionAddress` 与 `clIcdGetPlatformIDsKHR` 两项，核心入口在 `platforms` 阶段才核（见下） |
| `platforms` | 取平台列表，打印每个平台的名称、厂商、版本、profile、扩展、ICD 后缀 | 平台数大于 0，取列表成功；打印的信息项查询失败只告警，不影响该项结论 |
| `devices` | 每个平台列设备，打印名称、类型、版本、驱动版本、OpenCL C 版本、扩展、最大工作组大小、最大工作组维度、本地内存、全局内存、计算单元数、最大内存分配 | 至少一个平台报出至少一个设备，`clGetDeviceIDs` 返回 `CL_SUCCESS`；打印的信息项查询失败只告警，不影响该项结论 |
| `context` | 建上下文与命令队列 | 两个对象都非空，返回 `CL_SUCCESS` |
| `build` | 编译内嵌的 `vecadd` 内核，打印编译耗时 | `clBuildProgram` 返回 `CL_SUCCESS` |
| `vecadd` | 送 100 万元素的两个输入，执行 1 次预热加 5 次计时，读回的缓冲与 CPU 参考结果逐个比对 | 100 万个结果全部等于 CPU 计算的 `a[i] + b[i]` |
| `evquery`（只在 `-evquery` 时） | 定标后入队一个约 1.5 秒的空转内核 `spin`，`clFlush` 后等 300 ms，计时调用 `clGetEventInfo(CL_EVENT_COMMAND_EXECUTION_STATUS)` 与 `clSetEventCallback(CL_COMPLETE)`，再 `clWaitForEvents` | 查询时状态不是 `CL_COMPLETE`（查询确实落在内核执行期间）；两次调用各在 100 ms 内返回；回调恰好执行一次、状态 `CL_COMPLETE`，最终状态 `CL_COMPLETE` |

判据的细节：

- 20 个入口怎么数、`g_entries` 与 `CheckApi` 各列了什么，见 [design.md](design.md) 的核心入口从哪取一节。
- `-icd` 模式下核心入口在 `platforms` 阶段核：每个平台先用 `ResolveFromDispatch` 从分派表取，再用 `CheckApi` 核一遍。缺的报 `FAIL step=ResolveFromDispatch object=entry point param=<入口名> err=0 (null entry)`，`platforms` 判 FAIL，后面几项写 `not run`；分派表本身为空报 `FAIL step=dispatch`。
- 信息项查询失败只告警，不影响该项结论：平台与设备的名称、厂商、版本、扩展、各项数值取来只打印，失败输出一行 `WARN step=… object=… param=… err=… (informational)`，该字段留空或写 `(query failed)`，不把 `platforms`/`devices` 判 FAIL，也不计进末行 `fail`。
- 输入值只用有限小数：`a[i] = (i % 1000) × 0.001`，`b[i] = ((i × 7) % 1000) × 0.0005`。不用非规格化数与 NaN，因此设备结果与参考结果可以直接用 `!=` 比，不需要容差。
- 1000000 是局部工作组大小的整数倍时正好对齐，否则全局大小向上取整，内核里用 `if (i < n)` 挡掉越界的工作项。
- 局部工作组缺省 64，按设备报的 `CL_DEVICE_MAX_WORK_GROUP_SIZE` 下调。送进去的就是这两个值，`clEnqueueNDRangeKernel` 失败行里打印的也是它们，不是常量。
- 计时用 `QueryPerformanceCounter`。编译耗时是 `clBuildProgram` 的墙钟时间；执行耗时是入队到 `clFinish` 返回的墙钟时间，打印 5 次中最小值与平均值。
- `evquery` 的定标：轮数从 65536 起每次乘 4，直到一次执行至少 50 ms，再按比例放大到 1.5 秒；设备快慢不同，不写死轮数。在 llvmpipe 上，内核在 rusticl 队列工作线程执行这条命令的工作期间同步执行完，因此这一项在电脑上核的是"工作执行期间不持事件的状态锁"；在开发板的 GPU 上提交即返回，这一项只核查询与回调的正常行为。
- 前一项失败时，后面的测试仍然打印 `TEST <名字> FAIL` 行，并另起一行写 `not run: <原因>`，同时计入 fail。程序不中断，不崩溃。
- 例外是 `-platform` 或 `-device` 没有匹配，两者判法不同：
  - `-platform` 没有匹配：`platforms` 一项写 `FAIL step=platforms … reason=no_match`，列出全部平台名，判 FAIL；其后各项打印 `TEST <名字> SKIP` 与 `not run: no platform name contains the -platform value`，不计入 `pass` 与 `fail`，末行 `exit=1`，退出码 1。原因：平台不存在说明实现没有装上，属于安装失败；后面几项没有可用的平台，不再各记一次失败。
  - `-device` 没有匹配：写 `SKIP step=devices object=device param=-device value="<子串>" reason=no_match`，列出全部设备名；`devices` 与其后三项都打印 `TEST <名字> SKIP` 与 `not run: no device name contains the -device value`，不计入 `pass` 与 `fail`；末行 `exit=` 与退出码按 `fail` 计，没有别的失败时为 0。原因：按名称选设备而名字不存在，是这台机器上没有该设备，不是被测实现的失败。
  - 列出的设备名是 `devices` 一项逐平台查设备时记下的，不另查一遍；跳过的 `OpenCLOn12` 平台写 `device names platform[<n>]: not queried (OpenCLOn12 skipped)`，没有设备的平台写 `none`。例：`-loader -device p14-no-such-device` 的末几行是 `SKIP step=devices … reason=no_match`、设备名清单、`TEST devices SKIP`、`context`、`build`、`vecadd` 三项 `SKIP`、`RESULT pass=2 fail=0 exit=0`。
- `OpenCLOn12` 平台在 D3D12 关闭开关命中时跳过：打印一行 `SKIP platform=OpenCLOn12 reason=d3d12_switch_off (the platform creates a D3D12 device to answer CL_DEVICE_GLOBAL_MEM_SIZE)`，不查这个平台的设备，也不从它选设备；这一行不计入 `pass` 与 `fail`。D3D12 缺省打开，缺省配置下不跳过这个平台。原因见 [design.md](design.md#OpenCLOn12%20平台的跳过)。开发板上的判据：装有兼容包时，`clprobe-arm64.exe -loader` 在缺省配置下列出两个平台、末行 `RESULT … fail=0`；设 `RK_D3D12=0` 再运行一次，打印这一行 SKIP，Rusticl 平台列完，末行 `RESULT … fail=0`（尚未上板）。
- 模块行不参与六项判定：`platforms` 之后另打一行或几行 `module <全路径>`，列出本进程里文件名以 `RusticlOpenCL` 开头的模块。回归按它判 x64、x86 进程装的是哪一份实体，取法与三个进程的名单见 [README.md](README.md) 的"模块行"一节。

## 五项运行方式

这五项核的是驱动内部的行为，一致性测试不覆盖。每项在六项之后运行，打一行 `TEST <名字> PASS|FAIL`；失败行写步骤、对象、参数与错误码。只能看日志判的部分，程序打印要取哪份日志、找哪一行，不自判。缺省不运行，缺省输出逐行稳定。

| 运行方式 | 用途 | 命令 | 判据 |
|---|---|---|---|
| `-multiq [N]` | BO 回缓存后的空闲判定按上下文记的读写点 | `clprobe -loader -multiq 9` | `TEST multiq PASS`：每组的和与单队列的结果逐项相等 |
| `-writeread` | 写映射与读映射等的是本上下文的提交栅栏，不只是 VM 时间线 | `clprobe -loader -writeread` | `TEST writeread PASS`：缓冲 Y 里没有新值 |
| `-groupfault` | 组故障之后按设备丢失上报、不重建 | `clprobe -loader -groupfault` | `TEST groupfault PASS`：故障内核与之后同一上下文排的两个正常内核的事件都在 10 秒内以负的错误码结束（不挂住、不完成），进程不崩溃；用户态日志有 `the system put the kernel device in the error state: the context is not re-initialized`，其后没有 `D3DKMTCreateContextVirtual(group) failed`；内核日志允许这一次页错误，没有 TDR 与整卡复位。输出里的 `INFO groupfault.newctx err=<码> result=<ok|wrong|n/a>` 只打印、不参与判定 |
| `-semloop <N>` | 信号量的同步对象与句柄是否随释放归还 | `clprobe -loader -semloop 1000`、`-semloop 10000` | 两次的私有字节与句柄数差值相近，不随 N 增长。程序只判循环里的调用都成功，差值由两次运行比较 |
| `-destroyhang` | 作业被外部信号量的 GPU 等待扣住时释放全部对象，对端随后发信号，队列线程能否收尾、`D3DKMTDestroyContext` 是否返回 | `clprobe -loader -destroyhang` | `TEST destroyhang PASS`：输出有 `peer signaled err=0`，其后 10 秒内释放返回、本队列的线程都退出（销毁在队列线程的收尾里），打印的发信号到线程退出的毫秒数小于 10000；退出码 0。对端发信号之前的 `INFO destroyhang.unsignaled` 一行不参与判定 |

### multiq

N−1 条队列循环派发一个声明 `__local float tmp[1024]`、按工作组求和的内核，第 N 条队列循环派发短内核。每组的和与单队列参考结果逐项比较，不一致的行写组号、得到的和与期望的和。

N 缺省 9。九条队列超过每块 BO 记录的上下文数（`PAN_BO_SYNC_SLOTS` = 8，见 `pan_bo_sync.h` 的文件头），正好走到"放不下时先等一项"的路径。N 的上限 32，超出按用法错退出。

### writeread

队列 A 入队一个约 100 ms、读缓冲 X 并把读到的值写到 Y 的内核，紧接着阻塞写 X 为新值；另 8 条队列循环派发短内核。判据是 Y 里是旧值：内核读 X 时写映射还没有把新值送上去。Y 里出现新值说明写映射只等了 VM 时间线。

### groupfault

一个内核按全局指针加 `0x100000000` 写，使组进入故障：系统把 D3DKMT 设备置成错误态，rusticl 不重建上下文、把这一批与之后同上下文排的命令的事件都置成负的错误码。判据因此是三件事：故障内核的事件以负的错误码结束；之后同一上下文排的两个正常内核的事件也以负的错误码结束（不完成——完成的正常内核说明设备没有被置错或上下文被重建了，都判 FAIL）；每个事件限时 10 秒（超过判失败，不无限挂住），进程不崩溃是前提。数据不读回：设备丢失之后没有内核能完成。

之后另加一步 `newctx`，只打印、不判定：释放旧 `cl_context`（连同它的程序、内核、缓冲与队列，上下文真正拆掉），在同一设备上新建 `cl_context` 与队列，编程序、排一次 `addone`，把结果打在一行 `INFO groupfault.newctx err=<码> result=<ok|wrong|n/a>`。`err` 是新建上下文里那次内核的事件终态（调用失败时是那个调用的错误码，`CL_COMPLETE` 时是 0）；`result` 在内核完成且 256 个元素都算对时是 `ok`，完成但算错是 `wrong`，没有完成（含新建与编译失败、事件带错误码、超时）是 `n/a`。设备丢失之后同一进程新建的上下文能不能建、能不能算，就是这一行要记下的读数；恢复做法按它选（见 `docs/d3d-umd/gallium/device-lost/design.md` 的待定一节）。

重建与上报的处置本身只能看日志：程序在末尾打印要在用户态日志找 `the system put the kernel device in the error state: the context is not re-initialized`、确认其后没有 `D3DKMTCreateContextVirtual(group) failed`，内核日志允许这一次页错误、没有 TDR 与整卡复位；程序不判这些行。

CPU 设备上不运行：llvmpipe 的缓冲就是主机内存，写 4 GiB 之外会把本进程写崩，程序打印原因并记 FAIL。

### semloop

只建带 `CL_SEMAPHORE_TYPE_BINARY_KHR` 的信号量，不要导出句柄类型：同步对象在创建时就建好，与要不要导出无关。设备不报 `cl_khr_semaphore` 时记 FAIL 并写原因，不调入口（llvmpipe 上建信号量会崩）。

判据按两次运行比较：1000 次与 10000 次的差值相近；泄漏时 10000 次的虚拟字节约多 40 MiB，每个不关的同步对象带一页栅栏值的 CPU 映射 [推断]。

### destroyhang

父进程起一个子进程（同一个 exe 加 `--peer <句柄类型>`）扮演对端：子进程建一个可导出的信号量、导出 NT 句柄、把句柄值打到标准输出，然后逐行读标准输入，收到 `signal` 才发信号，读到标准输入结束或别的输入就退出。父进程把句柄复制进本进程（NT 句柄值只在导出的进程里有效），按句柄导入，自己建一条队列，排一次 GPU 等待（要等的点 1，对端发信号之前到不了）与一个内核，核对内核还没有完成，再在工作线程里释放程序、内核、缓冲、队列、信号量与上下文。

释放的一组里为什么有队列：rusticl 里 D3DKMT 上下文是每条命令队列各建一个（`core/queue.rs` 的 `SendableQueueContext`），在队列侧回收，`D3DKMTDestroyContext` 在队列线程收尾的 `PipeContext::drop` 里；`Context::drop`（`core/context.rs`）只执行删除回调。次序是程序、内核、缓冲、队列、信号量、上下文：程序持 `Arc<Context>`（`core/program.rs` 的 `Program::context`），内核持 `Arc<Program>`（`core/kernel.rs` 的 `Kernel::prog`），这两个不放，上下文最后放也销毁不了，因此先放它们。内核的参数只持缓冲的 `Weak<Buffer>`，强引用由 `Kernel::launch` 升级之后交给入队的命令持有（`core/kernel.rs` 的 `KernelArgValue::Buffer`），事件不完成就不放，因此放掉程序与内核不改变缓冲的引用计数。队列上挂着永不满足的等待，信号量是这次等待的对象，因此先放队列再放信号量。上下文最后放：队列对象自己持有 `Arc<Context>`。

判据是队列线程退出，不是释放调用返回：`clReleaseCommandQueue` 只把队列的引用放掉，队列线程在 `Queue` 放下之后才退出，退出之前做 `flush().wait()` 与 `D3DKMTDestroyContext`。程序因此自己建一条队列，建队列前后各列一次本进程的线程号（`CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD)`），两次之差是本队列的线程，打印 `threads that appeared with this queue: <n>`。rusticl 给一条队列建两个线程（工作线程与信号线程），因此这些线程号能测出来。判据只看这些线程号：之后进程里出现的别的线程、基线里退出的线程都不影响结论。建队列没有多出线程、或取不到线程列表（`CreateToolhelp32Snapshot` 失败，或线程多到记不下）时打一行说明，判据退回"发信号之后释放返回"；取不到线程列表不算"线程号都消失"。

判定分三段：

1. 对端未发信号。释放开始 2 秒后打一行 `INFO destroyhang.unsignaled after 2000 ms: release <returned|still in clRelease…>; queue threads left <n> of <m>, threads now <k> (not judged: …)`，不判：规范要求队列上排的命令完成之后队列才删除，这时队列线程不退出是符合规范的（依据见 [OpenCL 外部内存与外部信号量 › 设计](../../opencl-features/external/design.md) 的"等待永不满足时释放队列与上下文"一节）。
2. 让对端发信号。父进程往子进程的标准输入写一行 `signal`，打 `asking the peer to signal the semaphore (payload 1)`；子进程第一次收到时建一条队列，`clEnqueueSignalSemaphoresKHR` 对导出的信号量发信号（取值 1）、`clFinish`，打 `peer signaled err=<码>`。父进程 10 秒内读回 `err=0` 时打 `peer signaled err=0 (<毫秒> ms after the request)`；读不到时打 `FAIL step=peer signal … param=wait 10000 ms for "peer signaled"`，`err` 非 0 时打 `FAIL step=peer signal … err=<码>` 与读到的行。子进程在这一步打的 `peer error: …` 行由父进程以 `peer: ` 开头原样转出。
3. 等收尾。从对端回报起每 10 ms 看一次，10 秒内释放返回、本队列的线程都消失判 PASS，打印形如 `threads: 47 before this queue, 49 after creating it, 47 now; 0 of the 2 that appeared with this queue are left` 与 `the threads that appeared with this queue are gone <毫秒> ms after the peer signaled`。

销毁要在释放时发生：rusticl 缺省 `reuse_context = true`（`core/platform.rs`），`recycle_context` 只把 `PipeContext` 压进复用池，`D3DKMTDestroyContext` 不执行。程序在载入 ICD 之前把 `no_reuse_context` 加进 `RUSTICL_DEBUG`（逗号分隔的开关表，已有的值保留），输出里打 `RUSTICL_DEBUG carries no_reuse_context`。

对端发信号之后 10 秒仍没收尾时判 FAIL：释放没返回时打 `FAIL step=<卡住的释放调用> … param=wait 10000 ms after the peer signaled`；释放返回了而本队列的线程号还在时打 `FAIL step=queue teardown … param=wait 10000 ms after the peer signaled`，写出三个时刻的线程数与还剩几个；最后取不到线程列表时打印快照失败，不按"线程号都消失"算。三种情况都打印仍在的线程号与取栈的办法、收掉子进程，打 `TEST destroyhang FAIL` 与末行 `RESULT ... exit=2` 后结束进程。第 2 段对端没能发信号时：释放已返回则以 1 退出；释放未返回则同样以 2 退出，因为释放线程手里的对象未放完，主流程不能再放。

只打 `WARN`、不改这一项结论的有：内核已完成、事件带错误码、`clGetEventInfo` 失败（以及 `clFlush` 与 `clGetEventInfo` 入口缺失）、三个释放返回的错误码。"内核仍在等"打的是普通说明行（`the kernel is still waiting for the semaphore after 500 ms`），不是 `WARN`。

取栈的办法：`procdump -ma <pid> <文件>`，或用任务管理器的"创建转储文件"；再用 `kd -z <文件> -y <符号目录> -cf <命令文件>`，命令文件里写 `~*k`。栈经过 `flush().wait()` 或 `D3DKMTDestroyContext` 的那个线程是要报的那一个；程序会把本队列仍在的线程号列出来，就是这几个。

句柄类型优先 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）；设备只报别的类型时取导入与导出两张表都有的第一个，并打印用了哪一个。设备不报 `cl_khr_semaphore` 与 `cl_khr_external_semaphore` 时记 FAIL 并写原因，不建信号量、不起子进程。

子进程建导出信号量的属性表在句柄类型之后排列表结束符：`CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR`、句柄类型、`CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR`、`CL_SEMAPHORE_TYPE_KHR`、`CL_SEMAPHORE_TYPE_BINARY_KHR`、0。规范把 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` 的取值定为"以 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR` 结尾的句柄类型表" `[参考: ext-src\opencl-docs\api\opencl_runtime_layer.asciidoc:13610-13616]`，扩展规范的示例在句柄类型之后紧排结束符再排下一属性 `[参考: ext-src\opencl-docs\api\cl_khr_external_semaphore.asciidoc:215-228]`；结束符的取值是 0（mesa 树 `include/CL/cl_ext.h` 的 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR`）。漏写结束符时，其后的属性会被实现当成类型表的一部分：rusticl 以属性名之后连续的取值个数当类型表长度，长度不为 1 时回 `CL_INVALID_VALUE`（开发板实测：报 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR = 3 rejected: the export handle type list takes exactly one handle type`，`CL_SEMAPHORE_TYPE_KHR` 与 `CL_SEMAPHORE_TYPE_BINARY_KHR` 被数进了类型表；判长在 rusticl `api/semaphore.rs` 的 `CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR` 分支）。

`--peer` 是内部参数，不写进 `-h`，只给 `-destroyhang` 用。子进程出错时打 `peer error: ...`，父进程把这些行原样转出来。

## 主机自测

编译：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
pwsh -File mesa\tests\build-tests.ps1 -Arch x64
pwsh -File mesa\tests\build-tests.ps1 -Arch x86
```

- 产物在 `mesa\tests\out\<架构>\clprobe.exe`。
- 三个架构都编：x86 版用来核对 32 位进程走 x86 实体这条路（32 位调用约定不对时进程会崩或返回乱码）。x86 档的程序表白名单里有它，末行 `BUILD-TESTS PASS arch=x86 programs=5 warnings=0`。
- CL 头来自 `-I <源码树>\include`，源码里自己定义 `CL_TARGET_OPENCL_VERSION 300`，因为头文件没有这个宏时会输出一条 `#pragma message`，`/WX` 下视为警告。
- 32 位上 `size_t` 是 4 字节，`unsigned long` 也是 4 字节。打印 64 位量（`cl_ulong`、字节数、`size_t` 换算的全局大小）一律先转 `unsigned long long` 再用 `%llu`；打印入口地址用 `%p` 并转成 `void *`。这样三个架构共用一套格式串，`/W4 /WX` 下 0 警告。
- 不链 `OpenCL.lib`：两个模式的入口都在运行时解析。`dumpbin /dependents` 里只有 `KERNEL32.dll` 与 `api-ms-win-crt-*`。
- 编译选项与其它探针相同：clang-cl `/W4 /WX /O2 /MT`，链接 `lld-link` 加 `/WX`。

在电脑上直接运行三个架构的探针，用来判"载入"与"平台列表"两段，判不了设备段：

1. arm64 版只能在开发板上运行，电脑是 x64 的 Windows，不能执行 ARM64 程序。
2. 运行 x64 版对 x64 实体：

   ```
   mesa\tests\out\x64\clprobe.exe -icd mesa\out\<时间>-opencl\x64-panfrost\RusticlOpenCL.dll
   ```

   结果：`TEST load PASS`、`TEST platforms PASS`（平台名 `rusticl`）；`devices` 判 FAIL，因为电脑上没有本驱动的适配器，`clGetDeviceIDs` 回 `CL_DEVICE_NOT_FOUND`；末行 `RESULT pass=2 fail=4 exit=1`，进程正常退出。
3. 运行 x86 版对 x86 实体：

   ```
   mesa\tests\out\x86\clprobe.exe -icd mesa\out\<时间>-opencl\x86\RusticlOpenCL.dll
   ```

   结果：与 x64 那次同形，末行 `RESULT pass=2 fail=4 exit=1`。本次运行同时核了 32 位调用约定：`platforms` 段的平台名是从分派表经 `clGetPlatformInfo` 取来的，调用约定不对时进程会在这一步崩掉或返回乱码。

两处 FAIL 后的四项写 `not run: devices failed`，仍然计入末行 `fail`，因此退出码是 1 而不是 0。有 FAIL 步时退出码为 1 是既定行为，与"进程崩溃"不是一回事。

整链自测：x64 档的 rusticl DLL 与 x64 的 `clprobe.exe` 都编出来后，用 `tools\opencl\selftest-x64.ps1` 一次运行整个链。

```
pwsh -NoProfile -File tools\opencl\selftest-x64.ps1
```

1. 脚本在本进程设 `RUSTICL_ENABLE=llvmpipe`。它按缺省路径找 x64 档的 `RusticlOpenCL.dll` 与 `clprobe.exe`，`-Dll`、`-Probe` 可以指定别处。
2. 运行 `clprobe -icd <DLL>`，把输出原样转出。
3. 判据只看末行 `RESULT pass=<n> fail=<n> exit=<n>`：`fail=0` 且 `exit=0` 才视为通过。通过时末两行是：

   ```
      RESULT line: RESULT pass=6 fail=0 exit=0
   OPENCL-SELFTEST: PASS
   ```

4. 再运行一次 `clprobe -loader`，结果只记录、不参与判据。本机 `C:\Windows\System32\OpenCL.dll` 实测列出 NVIDIA 与 Intel 两个平台，没有 rusticl。这个加载器是否识别 `OCL_ICD_FILENAMES`、会不会去找没注册的 DLL，未确认。
5. 末行固定 `OPENCL-SELFTEST: PASS|FAIL`，退出码 0 或 1。DLL 或探针不存在时脚本直接判 FAIL，同时打印补齐命令 `mesa\build-opencl.ps1 -Arch x64` 或 `mesa\tests\build-tests.ps1 -Arch x64`。

`clprobe` 在这一档上曾偶尔不打印任何输出，退出码仍是 0：实测 60 次里有 17 次，两批各 30 次分别遇到 10 次与 7 次，成簇出现，最长连续 3 次。原因未查到，换 `LP_NUM_THREADS=1` 也一样。那时 `clprobe` 用 CRT 缺省的缓冲：标准输出接管道或文件时全缓冲，进程若被别的模块以 `ExitProcess` 或 `TerminateProcess` 结束，缓冲里的行全部丢失，看不出停在哪一步。

`clprobe` 现在在 `main` 开头关掉标准输出的缓冲（`setvbuf(stdout, NULL, _IONBF, 0)`），每次 `printf` 立即写出；没有 `RESULT` 行的那一次会留下它走到的最后一行，自测脚本把这一行与退出码一起打印。关掉缓冲之后，电脑上标准输出重定向到文件连续运行 60 次，60 次都有 `RESULT pass=6 fail=0 exit=0`，该现象未复现，原因仍未查明。脚本仍在没有 `RESULT` 行时重新运行，最多 6 次，最终失败时把每次尝试的退出码一并打印。

复检没有把根因找出来：把 `setvbuf` 那行临时去掉，编了一版无掩盖的 `clprobe.exe`，标准输出重定向到文件连续跑 90 次（30 次与 60 次两批），90 次全部有 `RESULT pass=6 fail=0 exit=0`，现象仍未复现；再用本机的 cdb（Windows SDK 调试器，`C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe`）在退出点上断点连跑 20 次，每一次的退出路径都是同一条 `clprobe!__scrt_common_main_seh` → `ucrtbase!common_exit` → `KERNEL32!ExitProcessImplementation` → `ntdll!RtlExitUserProcess`，没有一次出现外来模块调 `ExitProcess` 或 `TerminateProcess`。所以 `setvbuf` 与自测的 6 次重跑保持不变：去掉它们要等根因修掉，否则会把"无输出、退出码 0"重新暴露出来。现象成簇出现说明与机器当时的状态有关（当时的驱动版本、ICD 清单、是否刚重启都值得记）。

再遇到这一现象时，先按最后一行判断停在哪一步；要查是哪个模块结束了进程，用 cdb 在退出点上断点看调用栈，不改注册表、不用 IFEO。命令文件五行（每行的引号照写，最后单独一行 `g`）：

```
bu kernel32!ExitProcess "k 18; .echo ====; g"
bu kernelbase!ExitProcess "k 18; .echo ====; g"
bu kernel32!TerminateProcess "k 18; .echo ====; g"
bu kernelbase!TerminateProcess "k 18; .echo ====; g"
bp ntdll!RtlExitUserProcess "k 18; .echo ====; g"
g
```

用法 `cdb -logo <日志文件> -cf <上面的命令文件> clprobe.exe -loader`。正常退出只有一次 `RtlExitUserProcess`，栈顶是 `clprobe!__scrt_common_main_seh` → `ucrtbase!common_exit` → `KERNEL32!ExitProcessImplementation`；栈顶出现别的调用方（vendor DLL 直接调 `ExitProcess`、或任何一次 `TerminateProcess`）就是根因，`k` 的输出会写出那个模块的名字。

## 输出样例

电脑上用 `-loader` 实际运行的节选（扩展列表省略）：

```
mode=loader dll=OpenCL.dll
== load
   module C:\WINDOWS\SYSTEM32\OpenCL.dll
   clGetPlatformInfo                      00007FFA1ECF24A0 (module export)
   ...
TEST load PASS
== platforms
   2 platform(s)
platform[0] name=NVIDIA CUDA
   vendor     NVIDIA Corporation
   version    OpenCL 3.0 CUDA 13.1.123
   profile    FULL_PROFILE
   icd suffix NV
   extensions cl_khr_global_int32_base_atomics ...
TEST platforms PASS
   modules: no RusticlOpenCL* module is loaded in this process
== devices
   platform[0]: 1 device(s)
device[0.0] name=NVIDIA GeForce RTX 4070 SUPER
   vendor               NVIDIA Corporation
   type                 GPU (0x00000004)
   version              OpenCL 3.0 CUDA
   driver version       591.86
   opencl c version     OpenCL C 1.2
   max compute units    56
   max work group size  1024
   max work item sizes  1024 1024 64
   local memory         49152 bytes (CL_LOCAL)
   global memory        12878086144 bytes (12281 MiB)
   max mem alloc        3219521536 bytes
   extensions           cl_khr_global_int32_base_atomics ...
TEST devices PASS
== context
   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[0] device[0])
TEST context PASS
== build
   build time 1178.1 ms (clBuildProgram)
TEST build PASS
== vecadd
   N=1000000 elements, global=1000000 local=64 groups=15625
   upload 2 x 4000000 bytes in 4.2 ms
   run 1: 0.04 ms
   run 2: 0.03 ms
   run 3: 0.02 ms
   run 4: 0.02 ms
   run 5: 0.02 ms
   kernel time min=0.02 ms avg=0.03 ms (5 runs)
   readback 0.6 ms, compare 1.2 ms
   sample out[0]=0 out[1]=0.00450000027 out[999999]=1.49550009
   mismatches 0 of 1000000
TEST vecadd PASS
RESULT pass=6 fail=0 exit=0
```

本次运行的 `platforms` 之后是 `modules: no RusticlOpenCL* module is loaded in this process`：电脑上没装本驱动，加载器找到的实现里没有本项目的。板上有 rusticl 时那里是几行 `module <全路径>`，例如 x64 模拟进程的 `…\DriverStore\FileRepository\rk3588gpu.inf_arm64_…\RusticlOpenCL.dll` 与同目录的 `RusticlOpenCL_x64.dll`。这段没有开发板原文，按程序的打印格式写。

没有可用的实现时，程序同样正常退出，输出完全部 `TEST` 行与末行 `RESULT`：

```
mode=icd dll=C:\nope\nothere.dll
== load
   FAIL step=LoadLibraryW object=C:\nope\nothere.dll param=-icd werr=126 (Win32 error)
TEST load FAIL
TEST platforms FAIL
   not run: load failed
...
RESULT pass=0 fail=6 exit=1
```

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 电脑 | `-loader` 列出 NVIDIA 与 Intel 两个平台，六项全部通过，末行 `RESULT pass=6 fail=0 exit=0` |
| 2026-11-15 | 电脑 | x64 llvmpipe 档 `-icd <x64 档 DLL> -destroyhang`（`RUSTICL_ENABLE=llvmpipe`）：设备不报信号量扩展，打印原因、`TEST destroyhang FAIL`，末行 `RESULT pass=6 fail=1 exit=1`，进程正常退出，未建信号量 |
| 2026-11-15 | 电脑 | x64 llvmpipe 档 `-destroyhang`：设备不报信号量扩展，`TEST destroyhang FAIL`，末行 `RESULT pass=6 fail=1 exit=1`；线程判据的三条分支在电脑上分别判 PASS、FAIL、FAIL，读数分别是建队列 47→49 个线程后释放即消失、释放后仍有线程不退出、释放 3 秒不返回；真实 ICD 的队列线程收尾与 120 秒超时只能在开发板上核 |
| 2026-11-17 | 电脑 | 判据改为"对端随后发信号，10 秒内收尾"后：x64 llvmpipe 档与 NVIDIA 实现都因设备不报信号量扩展记 `TEST destroyhang FAIL`，末行 `RESULT pass=6 fail=1 exit=1`；三段判定在电脑上核过：通过支 96 ms 后本队列线程全部消失，不置完成支 10 秒后仍有 2 个线程，对端回 `err=-59` 的一支写 `FAIL step=peer signal`；真实信号量的发信号与开发板上的毫秒数只能在开发板上核 |
| 2026-11-28 | 电脑 | `-device` 没有匹配改记 `SKIP` 之后，x64 `-loader -device gpu-win-no-such-device`：`SKIP step=devices … reason=no_match`、两行设备名清单、`TEST devices SKIP` 与其后三项 `SKIP`，末行 `RESULT pass=2 fail=0 exit=0`，退出码 0；`-loader -platform gpu-win-no-such-platform` 仍为 `TEST platforms FAIL`，末行 `RESULT pass=1 fail=1 exit=1`，退出码 1；`-loader -device intel` 与不带筛选项都是 `RESULT pass=6 fail=0 exit=0` |
| 2026-11-14 | 电脑 | 关掉标准输出缓冲后，x64 llvmpipe 档 `-icd`（`RUSTICL_ENABLE=llvmpipe`，标准输出重定向到文件）连续 60 次，60 次都是 `RESULT pass=6 fail=0 exit=0`，没有出现无输出的一次；`tools\opencl\selftest-x64.ps1` 末行 `OPENCL-SELFTEST: PASS` |
| 2026-10-29 | 电脑 | 电脑上 32 位版 `-icd` 对 x86 实体：`load`、`platforms` 通过，平台名 `rusticl`；`devices` 判 FAIL（`CL_DEVICE_NOT_FOUND`）；末行 `RESULT pass=2 fail=4 exit=1`，进程正常退出，未破坏栈 |
