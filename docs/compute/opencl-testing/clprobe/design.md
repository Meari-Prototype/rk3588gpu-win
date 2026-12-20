# clprobe 的设计

- 文档号：`CMP-CTS-PROBE`。

本文件写 clprobe 的两个模式怎样取入口、为什么这样取，以及设计选择与依赖的原因。

## 概述

程序缺省按顺序执行六项测试：`load`、`platforms`、`devices`、`context`、`build`、`vecadd`。每项打印一行 `TEST <名字> PASS|FAIL`，末行是 `RESULT pass=… fail=… exit=…`。各项做什么、判据是什么，见 [testing.md](testing.md)。

另有五项运行方式（`-multiq`、`-writeread`、`-groupfault`、`-semloop`、`-destroyhang`），在六项之后追加运行，缺省不运行。它们核的是驱动内部的行为，一致性测试不覆盖，因此放在本程序里运行；每一项的用途、命令与判据见 [testing.md](testing.md) 的"五项运行方式"一节。

程序不链 `OpenCL.lib`：两个模式的入口都在运行时按名字取。因此同一个二进制既能测一个单独的 ICD，也能测加载器找到的全部实现。

## 两个模式的差别

| 项 | `-icd <DLL 路径>` | `-loader` |
|---|---|---|
| 载入谁 | 参数指定的 DLL | 固定 `OpenCL.dll` |
| 入口从哪来 | 先 `GetProcAddress` 取 `clGetExtensionFunctionAddress`，经它取 `clIcdGetPlatformIDsKHR` 与 `clGetPlatformInfo`；其余 `cl*` 入口从平台对象的分派表取 | 每个 `cl*` 入口按名字 `GetProcAddress` |
| 能加载哪些驱动 | 只有参数指定的这一个 DLL | 加载器找到的全部 ICD |
| 什么时候用 | 驱动没注册，或要单独看一个 ICD | 加载器已经装好，要一次看完所有实现 |

## 核心入口从哪取

`-icd` 模式要取核心入口，只能从平台对象的分派表取。ICD 只导出 `clGetPlatformInfo`、`clGetExtensionFunctionAddress`、`clIcdGetPlatformIDsKHR` 三个函数，`clGetDeviceIDs`、`clBuildProgram` 这类核心入口不在导出表里。因此程序先取 `clGetExtensionFunctionAddress`，经它取那两个平台入口，再从平台对象取分派表，逐项填其余入口。取扩展入口与三个导出函数见 `src/gallium/frontends/rusticl/api/icd.rs` 的 `clGetExtensionFunctionAddress`。

平台对象的第一个指针就是分派表：对象的 `CLObjectBase` 首字段 `dispatch` 指向它，同一个文件里定义了 `CLObjectBase`。表本身的布局是 `cl_icd.h` 的 `struct _cl_icd_dispatch` [参考: mesa/src/mesa-26.0.8/include/CL/cl_icd.h:45-332]。

Khronos 加载器做的是同一件事：加载器只用 `clGetExtensionFunctionAddress` 取 `clIcdGetPlatformIDsKHR`，其余入口经分派表取。

入口表 `g_entries` 有 26 行，按去重计是 25 个入口：命令队列入口 `clCreateCommandQueueWithProperties` 与 `clCreateCommandQueue` 是两个变体，视为一个入口。其中 `clFlush`、`clGetEventInfo`、`clSetEventCallback`、`clWaitForEvents`、`clReleaseEvent` 五个只有 `evquery` 使用，不是必需入口，缺少时只令 `evquery` 失败。`CheckApi` 列 19 项必需入口，再加这两个变体之一。`-loader` 模式按名字取这 25 个；`-icd` 模式在 `load` 阶段只核 `clGetExtensionFunctionAddress` 与 `clIcdGetPlatformIDsKHR` 两项，其余在 `platforms` 阶段用 `ResolveFromDispatch` 取、用 `CheckApi` 核。

## 平台后缀

`CL_PLATFORM_ICD_SUFFIX_KHR` 是 `cl_khr_icd` 扩展的平台信息项，取值 `0x0920`，由平台报出一段短后缀 [参考: mesa/src/mesa-26.0.8/include/CL/cl_ext.h:887]。加载器按它在平台名后面加编号，直连 ICD 时用它核对平台属于哪个实现。

## 五项运行方式

五项都只改本程序，不改驱动；每一项复现的驱动内部行为与判据见 [testing.md](testing.md)。这里写为什么这样实现。

| 运行方式 | 复现的行为 | 为什么在本程序里做 |
|---|---|---|
| `-multiq` | BO 回缓存后的空闲判定按上下文记的读写点，不按 VM 时间线 | 要 N 条队列同时派发、并且 N 超过每块 BO 记录的上下文数（8），一致性测试没有这种用例 |
| `-writeread` | 写映射与读映射等的是本上下文的提交栅栏 | 要一条队列上读缓冲的内核与阻塞写同一个缓冲竞争，另几条队列同时派发 |
| `-groupfault` | 组故障之后重建 | 要故意写未映射地址让组进入故障；一致性测试不做故障注入 |
| `-semloop` | 信号量的同步对象与句柄随释放归还 | 要循环建、放上千个信号量并读进程的私有字节与句柄数 |
| `-destroyhang` | 作业被外部信号量的 GPU 等待扣住时释放队列与上下文，对端随后发信号，队列线程能否收尾、`D3DKMTDestroyContext` 是否返回 | 要一个受控发信号的对端进程，要能在收尾不完成时退出，还要能看出销毁在队列线程里做完了 |

`-destroyhang` 的实现要点：

- 对端必须是另一个进程：同一进程里的信号量等待会被本进程的信号满足，造不出"对端不发信号就满足不了的 GPU 等待"。因此程序用同一个 exe 加内部参数 `--peer <句柄类型>` 起子进程，子进程建一个可导出的信号量、导出 NT 句柄、把句柄值打到标准输出，然后逐行读标准输入，只在收到 `signal` 时发信号。子进程不新建程序，编译与打包都只多一个参数。
- 句柄要复制：NT 句柄值只在导出的进程里有效，父进程用 `DuplicateHandle` 把子进程的那个句柄复制进本进程，再按句柄导入信号量。
- 对端不发信号时的处理：规范要求队列上排的命令完成之后队列才删除，用到信号量的命令完成之后信号量才删除（见 [OpenCL 外部内存与外部信号量 › 设计](../../opencl-features/external/design.md) 的"等待永不满足时释放队列与上下文"一节）。这时队列线程不退出是符合规范的，因此不判。释放放在工作线程里做，主线程等 2 秒，打一行 `INFO destroyhang.unsignaled`，写释放是否返回（没返回时写卡在哪一个释放调用）与本队列的线程还剩几个。
- 发信号的协议：父进程往子进程的标准输入写一行 `signal`；子进程第一次收到时建一条队列（只建一次），用 `clEnqueueSignalSemaphoresKHR` 对导出的信号量入队发信号（取值 1，与父进程等待的点相同），再 `clFinish`，打一行 `peer signaled err=<码>`。父进程在 10 秒内读回这一行，读不到或 `err` 非 0 判 FAIL；其间子进程打的 `peer error: ...` 行原样转出。子进程读到标准输入结束或别的输入就退出，父进程关掉写端即可收掉它。
- 收尾要有上限：对端回 `err=0` 之后，主线程每 10 ms 看一次，10 秒内释放返回、本队列的线程都消失为通过，打印从对端回报到线程退出的毫秒数。10 秒的理由：发信号之后只剩一次 GPU 等待满足、一个空内核与队列拆除，程序里等 GPU 栅栏与等对端的上限都是 10 秒，与"仍然挂住"相差一个数量级以上。超时后打印阻塞在哪一步、仍在的线程号与取栈的办法，收掉子进程，以 2 退出，不无限挂住。对端没能发信号而释放线程未返回时，释放线程手里的对象未放完，主流程不能再放，同样以 2 退出。
- 判据是队列线程退出，不是释放调用返回：`clReleaseCommandQueue` 只把队列的引用放掉，队列线程（`Queue` 的 `_thread_worker`）在 `Queue` 放下之后才退出，退出之前做 `flush().wait()` 与 `D3DKMTDestroyContext`（`SendableQueueContext::drop` → `Device::recycle_context` → `PipeContext::drop`）。本项因此自己建一条队列，建队列前后各记一次本进程的线程号，两次之差就是本队列的线程（rusticl 给一条队列建工作线程与信号线程两个）；发信号之后等这些线程号都消失。判据只看这些线程号：建队列之后进程里出现的别的线程、或基线里退出的线程，都不影响结论。队列线程没有可读的名字（Rust 标准库在 Windows 上只给调试器发线程名异常，不设 `SetThreadDescription`），因此按线程号判，不按名字找线程。建队列没有多出线程、或取不到线程列表（快照失败，或线程多到记不下）时，判据退回"发信号之后释放返回"。
- 销毁要在释放时发生：rusticl 缺省 `reuse_context = true`（`core/platform.rs`），`recycle_context` 只把 `PipeContext` 压进复用池，`D3DKMTDestroyContext` 不执行，这一项就测不到销毁。程序在载入 ICD 之前把 `no_reuse_context` 加进 `RUSTICL_DEBUG`（逗号分隔的开关表），并在输出里写明。
- 释放的次序：程序、内核、缓冲、队列、信号量、上下文。rusticl 里 D3DKMT 上下文不是 `cl_context` 的：`Queue::new` 给每条命令队列各建一个（`core/queue.rs` 的 `SendableQueueContext` 调 `Device::create_context`），队列线程结束时由 `SendableQueueContext::drop` 交回 `Device::recycle_context`，`D3DKMTDestroyContext` 在 `PipeContext::drop` 里；`Context::drop`（`core/context.rs`）只执行删除回调，与 `cl_context` 的引用计数无关。
- 次序为什么这样排：程序持 `Arc<Context>`（`core/program.rs` 的 `Program::context`），内核持 `Arc<Program>`（`core/kernel.rs` 的 `Kernel::prog`），因此内核也间接持上下文；这两个不放，上下文最后放也销毁不了，因此先放它们。内核的参数只持缓冲的 `Weak<Buffer>`，强引用由 `Kernel::launch` 升级之后交给入队的命令持有（`core/kernel.rs` 的 `KernelArgValue::Buffer` 与 `launch` 里的 `buffer_arcs`）：事件不完成，这些强引用就不放，因此放掉程序与内核不改变缓冲的引用计数，缓冲的引用计数要等队列上的等待与作业结束才降下来。缓冲与信号量都引用上下文，队列也引用上下文。队列上挂着一次永不满足的 GPU 等待，信号量是这次等待的对象，因此先放队列（队列线程收尾、D3DKMT 上下文回收），再放信号量。上下文最后放：队列对象自己持有 `Arc<Context>`。
- 句柄类型优先 `CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR`（0x2059）：按 D3D12 栅栏导入的信号量由应用给取值，对端不发信号就等不到。设备只报别的类型时取导入与导出两张表都有的第一个，并打印用了哪一个。
- 只打 `WARN`、不改结论的有：内核已完成、事件带错误码、`clGetEventInfo` 失败（以及 `clFlush` 与 `clGetEventInfo` 入口缺失）、三个释放返回的错误码。"内核仍在等"打的是普通说明行，不是 `WARN`。
- 设备不报 `cl_khr_semaphore` 与 `cl_khr_external_semaphore` 时只打印原因并记 FAIL：建信号量要屏幕的钩子，钩子为空时进程会崩（llvmpipe 就是这样）。

## OpenCLOn12 平台的跳过

装了兼容包 `Microsoft.D3DMappingLayers` 的开发板上，`-loader` 列出两个平台：Rusticl 与 `OpenCLOn12`。D3D12 开关不开时，列到 `OpenCLOn12` 的设备、打印完 `local memory` 一行之后，进程以 `0xC0000409` 结束（开发板实测，故障模块 `ucrtbase.dll`）。查明的经过：

1. `clprobe` 打印设备信息时，`local memory` 之后的下一次查询是 `CL_DEVICE_GLOBAL_MEM_SIZE`（`PrintDevice`）。探针一侧的出参是 `cl_ulong`，格式是 `%llu`，两者相符。
2. OpenCLOn12 回答这一项时调用 `GetGlobalMemSize`，后者先调 `IsUMA`，`IsUMA` 调 `CacheCaps`；`CacheCaps` 以 `D3D_FEATURE_LEVEL_1_0_CORE` 调 `D3D12CreateDevice`，失败时经 `THROW_IF_FAILED` 抛出异常 [参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\device.cpp:170、:430-445、:471-478、:664-672]。
3. `THROW_IF_FAILED` 来自 WIL，OpenCLOn12 在包含它之前定义 `WIL_ENABLE_EXCEPTIONS` [参考: 同目录 platform.hpp:43-44]。这时 WIL 抛出的是 `wil::ResultException`，它派生自 `std::exception` [推断]。WIL 的源码不在本机，这一条按 WIL 公开的 `result_macros.h` 的约定写。
4. `clGetDeviceInfo` 有 `try`，但只捕获 `_com_error` 与 `std::bad_alloc` [参考: device.cpp:87、:327-328]，捕获不到这个异常。异常越出函数，C++ 运行时调用 `std::terminate`，进而调用 `abort`；`abort` 以 `__fastfail(FAST_FAIL_FATAL_APP_EXIT)` 结束进程 [SDK: Source\10.0.26100.0\ucrt\startup\abort.cpp:71-77]，异常码就是 `0xC0000409`。前面打印的各项都不需要 D3D12 设备。
5. OpenCLOn12 按 DXCore 的 `DXCORE_ADAPTER_ATTRIBUTE_D3D12_CORE_COMPUTE` 列适配器 [参考: platform.cpp:138]。注册了 D3D12 用户态驱动（`UserModeDriverName` 第 4 项）之后，DXCore 就把本适配器列进这一属性（开发板实测，见[运行时对适配器的调用](../../../d3d12/loading/adapter/platform.md)）。D3D12 关闭开关命中、无法创建设备时，OpenCLOn12 仍列出本适配器（实测时 D3D12 还缺省关闭；开发板实测：没有设 `RK_D3D12` 的进程里 `device[1.0] name=RK3588 Mali-G610 GPU`）。这一属性按注册决定，不按能否创建设备决定 [推断]。
6. D3D12 关闭开关命中时，本驱动的 `OpenAdapter12` 返回 `E_FAIL`（[开关与放行](../../../d3d12/loading/policy/README.md)），`D3D12CreateDevice` 随之失败。驱动的这一回答是 DDI 允许的拒绝，崩溃发生在 OpenCLOn12 没有捕获自己抛出的异常。

做法：探针在 `-loader`（以及 `-icd`）的设备循环里，查设备之前先取平台名；平台名是 `OpenCLOn12` 且 D3D12 关闭开关命中时，打印一行 `SKIP` 并跳过这个平台（`SkipOpenClOn12`）。D3D12 缺省打开，关闭开关的判定与次序照[开关与放行](../../../d3d12/loading/policy/README.md)的"D3D12 关闭开关"一节：环境变量 `RK_D3D12` 恰好是 `0`，或文件 `C:\rock5t\rk_d3d12_off.txt` 存在且不是目录，或本 exe 同目录的 `rk_d3d12_off.txt` 存在且不是目录（驱动取 DLL 同目录的那一份，探针取自己所在的目录）。环境变量的其它取值（含 `1`）与旧打开文件 `C:\rock5t\rk_d3d12_on.txt` 都不改变结论。关闭开关都没命中、但被 D3D 用户态驱动的总开关或拒绝名单拒绝时仍会崩溃，探针不判断这两项。

不在驱动一侧修的原因：要让 DXCore 的属性与能否建设备一致，只能让 D3D12 在关闭开关命中时也放行，或在关闭开关命中时不注册 D3D12 用户态驱动。两者都改变 D3D12 开关的策略，由[缺省开放与等级回退](../../../d3d12/integration/enablement/README.md)决定。D3D12 改成缺省打开之后，缺省配置下这一跳过不再命中，只有关闭开关命中时才用到。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 入口在运行时解析，不链 `OpenCL.lib` | 当要测一个未注册的 ICD 时，链 `OpenCL.lib` 只能用加载器找到的已注册实现，测不到参数指定的 DLL。因此全部入口按名字解析，同一份二进制用 `-icd` 直接载入 DLL，用 `-loader` 经加载器取入口。 | 链 `OpenCL.lib`：只能测已注册的实现。 | `mesa/tests/clprobe/clprobe.c` 的 `ResolveFromModule`、`ResolveFromDispatch` |
| 电脑上的整链自测只以 `-icd` 的末行为判据 | 当 `-loader` 列出的是本机已注册的实现时，它的结果与被测 DLL 无关：本机 `C:\Windows\System32\OpenCL.dll` 实测列出 NVIDIA 与 Intel 两个平台，没有 rusticl。因此判据只看 `-icd` 的 `fail=0` 且 `exit=0`，`-loader` 只记录。 | 两个模式都作判据：`-loader` 的结果取决于本机装了什么。 | `tools/opencl/selftest-x64.ps1` |

## 依赖的原因

- 依赖构建档（`CMP-BLD-PROF`）：电脑上的整链自测要它产出的 x64 档 `RusticlOpenCL.dll` 与 `clprobe.exe`。这一档在 llvmpipe 软件设备上运行本程序。
- 依赖 rusticl Windows 移植（`CMP-RCL`）：开发板测试的对象是它产出的 ICD；导出表缺入口时，`-icd` 停在 `GetProcAddress`。
- 被依赖：构建档的自测脚本以本程序的末行 `RESULT` 作判据；[一致性测试](../cts/README.md)（`CMP-CTS-CTS`）与[回归与实际程序](../apps/README.md)（`CMP-CTS-APPS`）排在本程序之后。
