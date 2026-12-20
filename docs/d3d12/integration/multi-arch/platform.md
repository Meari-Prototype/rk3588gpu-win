# x64 与 x86 的外部规则

本文件写 D3D12 用户态驱动在三种进程上的外部规则：每种进程读哪个注册值、32 位运行时的装载与版本、能力 1002 与视频架构能力的 `IOCoherent` 在三种进程上的差别。本项目的做法见 [design.md](design.md)，包内文件名与 INF 里的 D3D12 各行见 [reference.md](reference.md)，三个架构各装载哪个文件见 [README.md](README.md)。

- 模块文档：`D12-INTG-ARCH`。

## 各架构的进程读哪个注册值

| 进程 | 读的注册值 | 装载的文件 |
|---|---|---|
| 原生 ARM64 | `UserModeDriverName` 的第 4 项 | 垫片 `rk3588gpu_umd12.dll` 的原生视图，转到 `rk3588gpu_umd12_arm64.dll` |
| x64 模拟 | `UserModeDriverName` 的第 4 项 | 同一个垫片的 ARM64EC 视图，转到 `rk3588gpu_umd12_x64.dll` |
| 32 位 x86 | `UserModeDriverNameWow` 的第 4 项 | `rk3588gpu_umd12_x86.dll`，直接装载，不经垫片 |

- dxgkrnl 把两个值各拆成一张表，按进程的机器类型选：`PsGetProcessMachine` 为 `0x8664` 时用 `X64` 表，该值为空时用本机表；WoW64 进程按 `PsWow64GetProcessMachine`，`0x1C4`（ARM32）用 `Wow2` 表，其余（x86）用 `Wow` 表。本包的 INF 不设 `X64` 值，x64 模拟进程因此落回 `UserModeDriverName`。见[转发 DLL 与多架构的外部规则](../../../d3d-umd/loading/forwarder/platform.md)。
- 64 位进程不读 `Wow` 值。ARM32 进程读 `Wow2`，本包的 INF 不设它：ARM32 不在本驱动的范围内。
- 命名模型：三个实体都只导出 `OpenAdapter12`，注册值里的路径是 `%13%` 下的全路径；DriverStore 目录不受 WoW64 的文件重定向，32 位进程能按全路径读到同一目录里的 x86 映像。

## 32 位运行时

- 32 位进程用 `C:\Windows\SysWOW64\` 下的运行时：`d3d12.dll`、`D3D12Core.dll`、`dxgi.dll`、`dxcore.dll`。64 位进程用 `C:\Windows\System32\` 下的同名文件。两个目录是两份文件，版本可以不同。
- 开发板实测（系统 10.0.26100、UBR 9457）：`SysWOW64` 下 `d3d12.dll`、`D3D12Core.dll`、`dxcore.dll`、`d3d10warp.dll` 都是 10.0.26100.9278，`dxgi.dll` 是 10.0.26100.9444；`System32` 下 `D3D12Core.dll` 与 `d3d12.dll` 都是 10.0.26100.9457。32 位一侧的核对以 `SysWOW64` 的版本为准，不能拿 `System32` 的版本推断。
- `SysWOW64` 下 `dxcore.dll` 存在，32 位程序可以静态导入它。探针的 x86 版因此直接链 `dxcore.lib`，不在运行期按名字取入口。
- WoW64 的文件重定向：32 位进程访问 `C:\Windows\System32\` 时实际落到 `SysWOW64\` [网页: https://learn.microsoft.com/en-us/windows/win32/winprog64/file-system-redirector]。32 位探针打印的 `d3d12core.dll=C:\WINDOWS\SYSTEM32\D3D12Core.dll` 是重定向之后的路径，文件是 `SysWOW64` 下那一份。
- 32 位运行时对能力、函数表大小与参数的核对是否与 64 位运行时逐项相同：未确认。本项目的判据是 x86 版探针在开发板上各组的末行与同一包上 ARM64 的相同，即运行时对两者的核对结果相同。
- 32 位进程的 DDI 调用与私有数据经 WoW64 原样交给 64 位内核驱动，因此交给内核驱动的结构里不能有随指针宽度变化的字段，见 [design.md](design.md#32-位)。

## `IOCoherent` 的架构差异

- 能力 1002（`D3D12DDICAPS_TYPE_MEMORY_ARCHITECTURE`）的 `IOCoherent` 由实体按编译目标回答，不按进程：ARM64 实体按硬件的实际回答报假，x64 与 x86 实体报真。
- 硬件一侧的实际是假：`GPU_COHERENCY_PROTOCOL` 为 31（NONE），GPU 页表遍历不与 CPU 侦听，见[能力回答的设计](../../loading/caps/design.md)的 1002 一节。
- 原因在运行时：x86/amd64 版 `D3D12Core.dll` 在收下 1002 的回答之后核对这一位，为假时写一条校验信息并以 `0x887A0020`（`DXGI_ERROR_DRIVER_INTERNAL_ERROR`）终止建设备；ARM64 版运行时收下假回答并继续查询 1003。校验信息原文写明这是 x86/amd64 的要求。依据、反汇编与开发板现场见[设备的外部规则](../../loading/device/platform.md)的"根因：x86/amd64 版运行时对 1002 的 IOCoherent 核对"一节。
- 后果：x86/amd64 的运行时从此不手动冲 CPU 缓存，这块硬件的缓存维护由本驱动的内存与同步路径负责；ARM64 的运行时自己冲缓存。两种实体的这一差别只在这一位上，其余能力回答相同。
- 视频架构能力（设备视频表第 46 类 `D3D12DDICAPS_TYPE_VIDEO_0098_ARCHITECTURE`，应用侧 `D3D12_FEATURE_VIDEO_ARCHITECTURE`）[SDK: um/d3d12umddi.h:17835-17838] [SDK: um/d3d12video.h:313] 与能力 1002 不同：本驱动三个架构实体均返回 `IOCoherent = TRUE`（内核将包括 `READBACK` / `WRITE_BACK` 在内的全部 CPU 可见堆均按写合并 `MmWriteCombined` 映射、无脏 CPU 缓存行，且避免 Windows 11 `D3D12Core.dll` 拒收 Edge/Chromium 在 `READBACK` 堆上创建的编码码流与解析缓冲）。开发板上三种进程查询该项均获得 `1`：
  - `D3D12Core.dll` 在 `ID3D12VideoDevice::CheckFeatureSupport` 中仅当 `GetNativeSystemInfo` 返回 `PROCESSOR_ARCHITECTURE_ARM`（`5`）或 `PROCESSOR_ARCHITECTURE_ARM64`（`12`）时才调用驱动第 46 类，其余取值不调用驱动而直接写入 `IOCoherent = TRUE` `编译电脑实测`。
  - 原生 ARM64 进程的 `GetNativeSystemInfo` 返回 `12`；32 位 x86 进程中，`SysWOW64\KernelBase.dll!GetNativeSystemInfo` 识别微软操作系统签名的内置模块 `SysWOW64\D3D12Core.dll` 后豁免架构伪装，转调 `RtlGetNativeSystemInformation` 返回真实宿主架构 `12`，两者均调用驱动第 46 类并获得 `1`（历史返回 `0` `开发板实测`）`编译电脑实测`。
  - 64 位 x64 仿真进程中，`System32\KernelBase.dll!GetNativeSystemInfo` 与 `GetSystemInfo` 逐指令相同、无内置模块豁免，返回 `9`（`PROCESSOR_ARCHITECTURE_AMD64`），`System32\D3D12Core.dll` 不调用驱动而直接返回 `1` `编译电脑实测`、`开发板实测`。反汇编依据与详细链路见[D3D12 视频接口的平台事实](../../../video/d3d12-video/ddi/platform.md)。
  - 本驱动将包括 `WRITE_BACK` 在内的全部 CPU 可见堆均按写合并（WC）映射（见[CPU 映射与缓存属性](../../memory/cpu-access/README.md)），因此三种进程收到 `IOCoherent = 1` 并省略手动刷新 CPU 缓存时，视频与图形缓冲在硬件上仍然一致，不存在缓存一致性风险。

## 32 位程序的探针

- 包内三个架构各有一份 `d3d12probe.exe`：ARM64 在包根，x64 与 x86 在 `probe-x64\` 与 `probe-x86\`。32 位进程的各组用 `probe-x86\` 那份。
- x86 版与 x64 版编同一份源码（`mesa/tests/d3d12probe/`）。打印 `SIZE_T` 与指针时按 `%llu`、`0x%llx` 加显式转换，或按 `%p`；`%zu` 只用于 `size_t`，两种架构都成立。三份都由 `mesa/tests/build-tests.ps1` 出。
- 电脑上的三组 WARP 自测与输出对照见[探针的测试](../../testing/probe-compute/testing.md)。
