# 来宾里 ICD 查找的设计

本文写三套图形接口注册值在来宾里经过哪几步变成一条可用路径，x64 进程与 ARM64 进程各走哪条路，每一步的依据，以及哪些环节没有开发板记录。注册值本身、类型与取值见 [README.md](README.md)；Vulkan 加载器的通用规则见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md)。未确认项的核对命令与判据见 [testing.md](testing.md) 的"未确认项与核对方法"；按现象查原因见 [troubleshooting.md](troubleshooting.md)。

## 查找链

来宾里的程序找本驱动经过五步。ARM64 进程与 x64 进程只在第 1 步与第 5 步不同，第 2、3、4 步相同。

1. 程序装入系统的加载器：Vulkan 用 `vulkan-1.dll`，OpenGL 用 `opengl32.dll`，OpenCL 用 `OpenCL.dll`。
2. 加载器枚举适配器，再向适配器要注册值。Vulkan 与 OpenCL 走 `D3DKMTEnumAdapters2` 加 `D3DKMTQueryAdapterInfo` 的注册表查询（`KMTQAITYPE_QUERYREGISTRY` = 48）`[SDK: shared/d3dkmthk.h:2417]`。64 位进程读 `VulkanDriverName`，32 位（WOW64）进程读 `VulkanDriverNameWow`，规则见[32 位程序](../../../opengl/loading/x86/README.md)与[程序与 dwm](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)；两个值写在 `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`。OpenGL 由系统 `opengl32.dll` 在进程第一次设像素格式或交换时取 `OpenGLDriverName` 一组，dxgkrnl 把值交给它，见[系统 opengl32 使用 GPU](../../../opengl/loading/system-icd/README.md)。
3. 来宾的 dxgkrnl 把这次查询交给宿主一侧的驱动实例，取回宿主适配器键里的值。宿主的值是 `%13%` 展开后的全路径。来宾系统把 `<系统盘>:\Windows\System32\DriverStore\FileRepository\` 换成 `<来宾系统盘>:\Windows\System32\HostDriverStore\FileRepository\`，其余部分不变 `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization，DriverStore in the VM 节]`。
4. 加载器按换好的路径装入 DLL。`panfrost_icd.aarch64.json` 的 `library_path` 是 `.\vulkan_panfrost.dll`，由 Vulkan 加载器按清单所在目录解析（`tools/build.ps1` 改写清单的 `library_path`；`driver/rk3588gpu.inf` 的 `[Gpu_CopyFiles]` 节）。
5. 注册名 `vulkan_panfrost.dll` 是 ARM64X 垫片。第一次调用导出时，垫片取自身全路径，换成同目录实体名：原生视图装 `vulkan_panfrost_arm64.dll`，x64 视图装 `vulkan_panfrost_x64.dll`（`umdfwd/README.md`；`umdfwd/shimcore.h` 的 `rk_load_entity`）。

第 3 步是半虚拟化适配器与普通适配器的唯一区别。宿主上的第 1 到第 5 步不变，路径落在宿主自己的 `DriverStore` 里。

## x64 进程的路线

x64 进程在来宾里与宿主上经过同一条查找链，只有第 3 步的路径根不同。逐步对照：

| 步 | 来宾里的 x64 进程 | 宿主上的 x64 进程 | 依据 |
|---|---|---|---|
| 1. 加载器 | 装入来宾 `C:\Windows\System32\vulkan-1.dll`，版本 1.3.277.0。x64 进程要能装它，文件必须有 x64 可装的视图（ARM64X，或纯 x64）；来宾这份是 ARM64X | 装入宿主 `C:\Windows\System32\vulkan-1.dll`，版本 1.3.300.0 | 来宾这份的 PE 头与符号的检查见本文[结论与未确认](#结论与未确认)；宿主版本见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md) |
| 2. 读哪个值 | `VulkanDriverName`，不是 `VulkanDriverNameWow`。x64 模拟进程是 64 位，`IsWow64Process` 为 FALSE | 同左 | `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`；[32 位程序](../../../opengl/loading/x86/README.md)；[程序与 dwm](../../../external/apps-dwm/README.md#不同架构的进程读哪套注册值)；加载器 1.3.277 的选择规则与 1.3.300、1.3.301 相同 `[推断]` |
| 3. 路径翻译 | 值 `%13%\panfrost_icd.aarch64.json` 由宿主适配器键回答；来宾把 `System32\DriverStore\FileRepository` 换成 `System32\HostDriverStore\FileRepository` | 值落在宿主自己的 `DriverStore`，不换目录 | `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]`；开发板实测 |
| 4. 清单 | 读 `C:\Windows\System32\HostDriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\panfrost_icd.aarch64.json`；`library_path` 是 `.\vulkan_panfrost.dll`，同目录解析；`library_arch` 是 `64`，同时适用于 ARM64 与 x64 | 读宿主 `DriverStore` 里的同一份清单 | `tools/build.ps1` 改写清单的 `library_path`；`driver/rk3588gpu.inf` 的 `[Gpu_CopyFiles]` 节 |
| 5. 实体 | 装同目录 `vulkan_panfrost.dll`（ARM64X 垫片）；x64 视图装 `vulkan_panfrost_x64.dll`。后者是 x64 PE（`machine=0x8664`），不是 ARM64EC 映像；ARM64EC 指的是 ARM64X 垫片的 x64 视图 | 同左 | `umdfwd/README.md`；`tools/build.ps1` 的 `Test-PeMachine`；`umdfwd/shimcore.h` 的 `rk_load_entity` |

x64 实体装上以后，枚举适配器、按 LUID 建设备、提交都走与 ARM64 相同的一层，见 [kmod Windows 后端](../../umd-guest/kmod/README.md)的"适配器枚举与识别"。

宿主的 x64 路线运行通过。开发板实测：宿主上 x64 版 `vkmini` 经 `vulkan-1.dll` 1.3.301 报告 `RESULT devices=1 mali=1 exit=0`。

## 来宾里的现象

本节写两个 Vulkan 值是 `REG_MULTI_SZ` 时的现象。来宾 ARM64 的 `vkmini` 能报 `RESULT devices=1 mali=1 exit=0`。x64 的 `vkmini` 与 `vkcompute` 都在加载器读驱动清单时停止响应。两个值改成 `REG_SZ` 后，x64 的 `vkmini` 与 `vkcompute` 都通过，见"结论与未确认"。开发板实测：x64 转储的主线程栈是 `vkEnumerateInstanceExtensionProperties` → `loader_icd_scan` → `loader_get_data_files` → `windows_read_data_files_in_registry` → `windows_read_manifest_from_d3d_adapters` → `NtGdiDdDDIQueryAdapterInfo`。应用帧位于第一次列实例扩展的调用，栈上没有 `vkCreateInstance`。

这次停止响应不是等待加载器锁。转储只有主线程与两个空闲线程池线程，`!locks` 没有列出被持有的临界区，`LdrpLoaderLock` 是 `NOT LOCKED`。主线程约 60 秒中内核态占 7.921 秒、用户态占 0.453 秒，符合反复进入系统调用的现象（开发板实测）。

### 查询参数与返回的回执

主线程这次查询的三个适配器中的第 0 个。ARM64EC 当前帧的 `x0` 指向 `D3DKMT_QUERYADAPTERINFO`，按 SDK 布局解出的字段如下 `[SDK: shared/d3dkmthk.h:2470-2476；SDK: shared/d3dukmdt.h:2014-2064]`：

| 字段 | 转储里的值 |
|---|---|
| `hAdapter` | `0x400006c0` |
| `Type` | `0x30`，即 `KMTQAITYPE_QUERYREGISTRY`（48） |
| `PrivateDriverDataSize` | `0x318`（792）；减去 `sizeof(D3DDDI_QUERYREGISTRY_INFO)` 的 `0x228`，输出区容量是 `0xf0`（240）字节 |
| `QueryType` | `D3DDDI_QUERYREGISTRY_ADAPTERKEY`（1） |
| `QueryFlags` | 1，即 `TranslatePath=1` |
| `ValueName` | `VulkanDriverName` |
| `ValueType` | `REG_MULTI_SZ`（7） |
| `PhysicalAdapterIndex` | 0 |
| `Status` | `D3DDDI_QUERYREGISTRY_STATUS_BUFFER_OVERFLOW`（1） |
| `OutputValueSize` | `0xf6`（246）字节 |
| 已写出的字符串 | `C:\Windows\System32\HostDriverStore\filerepository\rk3588gpu.inf_arm64_ebad4787606d0ac1\panfrost_icd.aarch64.json` |

快照停在系统调用包装返回之前，当前这一次调用的最终 NTSTATUS 因此尚未写回。缓冲区里保留的是上一轮回执；加载器只有上一轮 NTSTATUS 为 0 才会再次进入这次调用。该清单路径有 113 个字符，按一个字符串的 `REG_MULTI_SZ` 计算只需 230 字节。第一次取大小要求 240 字节，提供 240 字节容量后的上一轮回执要求 246 字节。转储没有包含任何提供 246 字节容量的调用，不能据此推断提供 246 后会返回什么。路径本身已经正确翻译成 `HostDriverStore`；取这份转储时 INF 写的值是 `REG_MULTI_SZ`（开发板实测）。

### 加载器为什么不往下走

实际 `vulkan-1.dll` 1.3.277.0 的反汇编给出无上限的重试循环：先用 `REG_MULTI_SZ` 查询；NTSTATUS 非零时改用 `REG_SZ` 再查；NTSTATUS 为 0 且 `Status == BUFFER_OVERFLOW` 时，从栈上的初始结构读取 `initial.OutputValueSize`，加 `0x228` 后分配，再调 `D3DKMTQueryAdapterInfo`。它不读取当前堆缓冲区回执中的 `OutputValueSize`，也不检查重试次数。堆缓冲区重试阶段的 NTSTATUS 非零时，直接退出整个清单函数。

转储的栈上初始查询保留了第一次取大小的结果：`initial.OutputValueSize=240`、`Status=BUFFER_OVERFLOW`。当前堆缓冲区是据此分配的 240 字节输出区，而它的上一轮回执是 `OutputValueSize=246`、`Status=BUFFER_OVERFLOW`。后续重试仍始终按首次的 240 字节分配，当前回执的 246 不参与容量计算。因此，后续仍报溢出时，加载器反复用相同的 240 字节容量查询，无法走到读取清单和创建实例。

已证实的停止机制是加载器始终按首次 240 字节容量进行无上限重试。宿主驱动在同一时段没有收到这次查询；本驱动的垫片与 ICD 不在这条重试路径上（开发板实测）。

同一份反汇编还给出三点，探针按它们复刻：

- 堆缓冲区一次扫描里各适配器共用。只在第一次分配时把栈上的请求头拷进去；后面的适配器沿用上一个适配器留下的请求头与输出区内容，输出区从不清零。扫描结束才释放，下一次扫描再从堆上重新分配。
- 堆缓冲区上的回执最后不是 `SUCCESS`、或 NTSTATUS 非零时，加载器退出整个函数，后面的适配器这一次扫描不再查。
- 成功时，`REG_MULTI_SZ` 里的每一个字符串都被当成一份清单路径加进列表，直到遇到空串。多出的 `"n"` 也会被加进去。

### 值为什么会变长

查询回的值时长时短，多出来的都是一个字符的字符串 `"n"`：

| 来源 | 回执 |
|---|---|
| 探针，ARM64 与 x64 相同（开发板实测） | 适配器 0：先 240，再 `SUCCESS` 230，即清单路径（113 个字符）加两个 NUL。适配器 1：先 240，再 `SUCCESS` 234，多一个 `"n"` 字符串 |
| x64 `vkmini` 停止响应时的转储 | 堆缓冲区 240 字节输出区里是路径、NUL，再 3 个 `"n"` 与各自的 NUL；回执要 246 字节，即路径加 4 个 `"n"` 再加结尾的 NUL。另一块堆内存里留着一份路径后跟一个 `"n"` 的旧结果 |
| x64 程序在来宾里运行 6 次（开发板实测） | 1 次 4 秒内通过，5 次到限时。同一次开机里 ARM64 的 `vkmini`、`vkcompute`、`clprobe` 单独运行都通过 |

`"n"` 是路径最后一个字符。加载器共用的堆缓冲区里，上一个结果的尾巴会留在这次结果的后面：电脑上的探针就看到 Intel 的路径比前一个适配器的 NVIDIA 路径短 2 个字符，NVIDIA 路径最后的 `n` 留在 `OutputValueSize` 之后（电脑实测，`RAW ... after=6e00...`）。电脑上系统不把它计入值；来宾里回执的长度把 `"n"` 计入了值。

原因：来宾这条路（来宾 dxgkrnl，或宿主为虚拟机翻译路径的那一段）按调用方输出区里已有的内容找 `REG_MULTI_SZ` 的结尾，把旧内容里的 `"n"` 当成后续字符串计入长度。旧内容越多，值越长；首次的 240 不够时加载器就一直重试。是否发生取决于进程堆的旧内容，因此时有时无。`REG_SZ` 的值不受影响。`vkregprobe` 的三步判法给出这一结论（开发板实测，ARM64 与 x64 两份探针）：

| 判法 | 结果 |
|---|---|
| `-loop 50`，不填输出区 | ARM64 `LOOP_RESULT iterations=50 adapters=3 diff_iterations=46 diffs=92 second_overflow=86 limited=86 aborts=0 failed_iterations=0`；x64 `diff_iterations=47 diffs=94 second_overflow=90 limited=90`。典型的一轮：适配器 0 先 240、堆上第一次要 246 仍是 `BUFFER_OVERFLOW`，`RAW` 行的 `tail_text="\|n\|n\|\|\|\|"` |
| `-fill 00`，一轮 | 适配器 0 与 1 都是 `SUCCESS`、`output_size=230`、`strings=1`、`tail_text="4.json\|\|"` |
| `-fill 6e`，一轮 | 适配器 1 从第 2 次调用起都是 `BUFFER_OVERFLOW`、`output_size=248`、`strings=3`，到探针的 12 次上限 |
| `-value OpenGLDriverName`（`REG_SZ`），一轮 | 适配器 0 与 1 都是 `SUCCESS`、`output_size=222`、`strings=1`、`tail_text="dll\|\|\|\|\|"` |

输出区先填 `00` 时值不变长，先填 `6e`（字符 `n`）时变长：多出的字符串来自调用方输出区的旧内容。同一组查询换成 `REG_SZ` 的值时只有一个字符串。据此把 `VulkanDriverName` 与 `VulkanDriverNameWow` 改写成 `REG_SZ`，见"注册值类型"一节。第 3 个适配器（索引 2）在各次运行里都是 `QUERY_STOP ... status=0xC0000034`，没有这个值，与本问题无关。

### 绕法

在 x64 进程的环境里用 `VK_DRIVER_FILES` 指定 HostDriverStore 中的 `panfrost_icd.aarch64.json` 全路径，加载器走强制清单，不枚举适配器注册值。旧名 `VK_ICD_FILENAMES` 也在这份加载器中。实际二进制的 `loader_get_data_files` 先读搜索路径，搜索路径给出跳过标志时不会进入注册表扫描。不要使用 `VK_ADD_DRIVER_FILES`，它是在自动发现之外追加清单，不能绕过这次查询。

这个变量只在不提权的进程里生效。加载器把完整性级别不低于 `High` 的进程当成提权进程，忽略这些环境变量，并打 `Loader is running with elevated permissions. Environment variable VK_DRIVER_FILES will be ignored`（开发板实测）。经 PowerShell Direct 起的进程都是 `High`；`runas /trustlevel:0x20000` 不降完整性级别，也不行。要用 [来宾内测试运行](../../platform/guest-run/README.md) 的 `-Limited`：程序以完整性级别降为 `Medium` 的令牌运行，运行前后的 `RUN token` 行写出 `elevated=0`。

注册值改成 `REG_SZ` 以后，这个绕法只在排查时用，例如要确认问题在注册表查询之后。

## 注册值类型

INF 把 `VulkanDriverName` 与 `VulkanDriverNameWow` 写成 `REG_SZ`（标志 `0x00000000`），一个清单路径，取值不变（`driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`）。这是电脑上 NVIDIA 与 Intel 的写法（电脑实测：两家的这两个值都是 `REG_SZ`）。

改类型的前提是读这两个值的每一个加载器都接受 `REG_SZ`。Khronos 的加载器文档规定这两个值可以是 `REG_SZ` 或 `REG_MULTI_SZ` `[网页: https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderDriverInterface.md，Driver Discovery on Windows 节]`。各加载器的核对：

| 加载器 | 读它的进程 | 依据 | 结论 |
|---|---|---|---|
| 来宾 `System32\vulkan-1.dll` 1.3.277.0 的原生视图（文件是 ARM64X） | 来宾 ARM64 进程 | `windows_read_manifest_from_d3d_adapters+0x13c` 在栈上的请求里写 `ValueType=7`（`REG_MULTI_SZ`）；`+0x1c0` 在 NTSTATUS 非零时改写 `ValueType=1`（`REG_SZ`）再查一次；`+0x344` 读堆上回执的 `ValueType`，为 1 时只把第一个字符串加进清单列表 `[反汇编: 来宾 vulkan-1.dll 1.3.277.0，公共符号]` | 接受，只取一条路径 |
| 同一文件的 ARM64EC 视图 | 来宾 x64 进程 | 同样的三处在 `#windows_read_manifest_from_d3d_adapters+0x120`、`+0x1ac`、`+0x33c` `[反汇编: 同上]` | 接受，只取一条路径 |
| 来宾 `SysWOW64\vulkan-1.dll` | 来宾 x86 进程 | 文件不在电脑上，没有反汇编。Khronos 文档的规定同上；与 System32 那份是同一版本的加载器源码 `[推断]` | 接受。开发板实测：来宾 x86 `vkmini` 通过 |
| 宿主 `System32\vulkan-1.dll` 1.3.300.0 | 宿主 ARM64 与 x64 进程 | 文件不在电脑上。Khronos 文档的规定同上 | 接受。开发板实测：宿主 ARM64 与 x64 的 `vkmini -q` 都是 `RESULT devices=1 mali=1 exit=0` |
| 宿主 `SysWOW64\vulkan-1.dll` | 宿主 x86 进程 | 同上 | 接受。开发板实测：宿主 x86 的 `vkmini -q` 是 `RESULT devices=1 mali=1 exit=0` |
| 电脑 `System32` 与 `SysWOW64` 的 `vulkan-1.dll` 1.4.363.0 | 电脑 x64 与 x86 进程 | 电脑实测：NVIDIA 与 Intel 的 `VulkanDriverName`、`VulkanDriverNameWow` 都是 `REG_SZ`，`HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 与它的 `WOW6432Node` 都没有值；x64 与 x86 的 `vkmini` 都报 `RESULT devices=2 mali=0 exit=0`，两块显卡都找到 | 接受 |

`REG_SZ` 的值在来宾里只有一个字符串，输出区的旧内容不计入值，加载器的首次大小足够，不再重试。判据：重新制作来宾虚拟硬盘后，`vkregprobe -loop 50` 在 ARM64 与 x64 上都没有 `LOOP_DIFF`、`second_overflow=0`，适配器 0 与 1 都是 `strings=1`；x64 `vkmini` 不设 `VK_DRIVER_FILES` 也报告 `RESULT devices=1`。命令见 [testing.md](testing.md) 的"来宾查询探针"。

`UserModeDriverName` 一组与两个 OpenCL 值仍是 `REG_MULTI_SZ`，不改：前者是三项的 `REG_MULTI_SZ`，每项给一个 D3D 版本（`driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`）；后者在来宾里测试通过（开发板实测：来宾 ARM64 `clprobe` 为 `pass=6 fail=0`）。

## 定位用的跟踪日志

加载器内部的执行过程无法观察。仅看程序自己的输出时，无法区分"加载器没有到达 ICD"与"到达 ICD 后停在本驱动一侧"。因此，垫片与本驱动写跟踪行，每个事件一行。两者的开关不同：

| 谁写 | 开关 | 开关关闭时 |
|---|---|---|
| 垫片（`umdfwd/shimcore.h` 的 `rk_trace`） | 进程的环境变量 `RKSHIM_TRACE` 恰为 `1` 时打开；未设、为空或其它取值都关闭。每进程在第一次跟踪时读一次 | 不打开跟踪文件，不写标准错误。实体装载失败的 `RKSHIM` 诊断行仍写 `OutputDebugStringA`。Vulkan 垫片不包装 `vkEnumerateInstanceExtensionProperties`，把实体的入口原样交给加载器 |
| 本驱动（`src/panfrost/vulkan/panvk_instance.c` 的 `panvk_trace`） | 没有开关 | 不适用：每个事件都写 |

`tools/virt/run-in-guest.ps1` 生成的来宾脚本在起程序之前设 `RKSHIM_TRACE=1`，程序继承这个环境变量，加 `-Limited` 时也一样。在来宾里手工运行程序时，先在同一个窗口里执行 `$env:RKSHIM_TRACE = '1'`。

跟踪打开时，同一行写两个去处：

| 去处 | 怎么取 |
|---|---|
| 来宾的跟踪日志文件 | 垫片写 `C:\rock5t\tmp\vkshim-trace.log`（目录由建盘脚本建）；本驱动写 `<系统临时目录>\RK3588\vkshim-trace.log`（目录须自行创建，不在时不写文件、只写标准错误）。运行前删除这两个文件，运行结束后在来宾里用 `Get-Content` 读取；`run-in-guest.ps1` 不取这两个文件，要另行复制回宿主 |
| 程序的标准错误 | `run-in-guest.ps1` 已把它取回成 `stderr.txt`。加载器的 `VK_LOADER_DEBUG` 输出也在同一份文件里，两边的先后顺序直接可对 |

每行以 `RKSHIM TRACE`（垫片）或 `RKVKTRACE`（本驱动）开头，带 pid。各行的含义：

| 行里的片段 | 谁写 | 说明什么 |
|---|---|---|
| `entity-load ok path=<实体全路径>` | 垫片 | 垫片把同目录实体装进了进程 |
| `RKSHIM <垫片名> view <视图>: <操作> failed for <实体全路径>, GetLastError <n>` | 垫片 | 实体没装上。行里有视图、路径与错误码。`<操作>` 是失败的那一步，例如 `LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH)` |
| `icd-negotiate-in #<n> loader_requested=<版本>` | 垫片 | 加载器第 n 次查询 ICD 接口版本，带它请求的版本号 |
| `icd-negotiate-out #<n> version=<版本> result=<结果>` | 垫片 | 第 n 次协商的结果，`version` 是协商到的版本 |
| `gipa #<n> name=vkCreateInstance result=found`（或 `result=null`） | 垫片 | 加载器第 n 次向 ICD 取 `vkCreateInstance`，以及取到没有 |
| `gipa #<n> name=vkEnumerateInstanceExtensionProperties ...` | 垫片 | 同上，取列扩展的入口 |
| `ext-props-in pLayerName=<none\|名字>` | 垫片 | 加载器调 `vkEnumerateInstanceExtensionProperties`，带层名；没有层时写 `none` |
| `ext-props-out result=<结果> count=<个数>` | 垫片 | 这一调的结果码与报出的扩展个数。`<结果>` 是 `VkResult` 的 32 位无符号值：0 是 `VK_SUCCESS`，-6 写成 4294967290 |
| `create-instance-in api=<版本> extensions=<个数> layers=<个数>` | 本驱动 | `panvk_CreateInstance` 进入，带应用要的接口版本与两个个数。`api=` 后是十六进制的原值，例如 1.3 写 `0x00403000` |
| `create-instance-out result=<结果>` | 本驱动 | `panvk_CreateInstance` 返回，`<结果>` 是 `VkResult` 的数值 |
| `physical-devices-in` / `physical-devices-out result=<结果> devices=<个数>` | 本驱动 | 枚举物理设备的进入与返回 |

失败那一行的正文也以 `RKSHIM` 开头，因此整行有两个 `RKSHIM`。

`ext-props-in` 与 `ext-props-out` 由垫片里的一层包装写。加载器经 `vk_icdGetInstanceProcAddr` 取 `vkEnumerateInstanceExtensionProperties` 时，垫片回自己的包装函数。包装写完这两行再转调实体。实体取不到这一入口时垫片照旧回 NULL，别的导出不变（`umdfwd/vkshim.c` 的 `rk_enumerate_instance_extension_properties`）。

判读三条：

1. 第一次扫描（列实例扩展）应出现 `ext-props-in` 与 `ext-props-out` 各一行。第二次扫描没有走到 ICD：没有 `icd-negotiate-in #2`，没有 `gipa` 的第二次，也没有 `create-instance-in`。
2. 走到了 ICD、但没有返回：有 `create-instance-in`，没有对应的 `create-instance-out`。这时问题在本驱动一侧。
3. 走到了枚举设备：有 `physical-devices-in`，`physical-devices-out devices=<个数>` 里有设备数。

## 结论与未确认

已经从代码或板上确认：

- x64 进程读 `VulkanDriverName`，不读 `VulkanDriverNameWow`。
- 来宾把宿主 `DriverStore` 路径换成 `HostDriverStore`；这条链在 OpenCL 与 Vulkan 上都走通了。
- 清单的 `library_path` 是同目录的 `.\vulkan_panfrost.dll`；注册名是 ARM64X 垫片；垫片在来宾里装得上 ARM64 与 x64 两份实体。
- 来宾的系统加载器 `vulkan-1.dll` 1.3.277.0 是 ARM64X：PE 头的机器类型是 `0xAA64`，公共符号里同一函数有原生与 ARM64EC 两份（`windows_read_manifest_from_d3d_adapters` 与 `#windows_read_manifest_from_d3d_adapters`）。x64 进程的模块表里有它（开发板实测）。
- 来宾 `HostDriverStore` 里 `vulkan_panfrost_x64.dll` 在，PE 机器类型 `8664`，19,660,288 字节；它装在 `vulkan_panfrost.dll` 的同一个目录里（开发板实测）。
- 两条显示类适配器键的 `VulkanDriverName` 与 `VulkanDriverNameWow` 都读不到值，加载器经 PnP 注册表找到清单（开发板实测）。
- 加载器调试输出已取到：来宾设机器级 `VK_LOADER_DEBUG=all` 后重新运行，`stderr.txt` 有 15540 字节（开发板实测）。
- 开发板实测：x64 的 `vkmini` 在提权与受限两种令牌下都通过，`vkcompute` 在提权令牌下通过。
- 开发板实测：两个 Vulkan 值改成 `REG_SZ` 以后，来宾 `vkregprobe -loop 50` 在 ARM64 与 x64 上都是 `diff_iterations=0 diffs=0 second_overflow=0`，没有差异；x64 的 `vkmini` 与 `vkcompute` 每次都运行完。
- 开发板实测：宿主 ARM64、x64、x86 的 `vkmini -q` 与来宾 x86 的 `vkmini` 都枚举到设备，宿主加载器 1.3.300.0 与两边 `SysWOW64` 的 x86 加载器都接受 `REG_SZ` 的值。
- 开发板实测：`-Limited` 降为 `Medium` 的令牌（`integrity=Medium elevated=0`）在来宾里能启动程序，x64 `vkmini` 5 次都是 `RESULT devices=1 mali=1 exit=0`。
- 加载器 1.3.277.0 的扩容循环、堆缓冲区共用、多字符串逐个当清单、强制清单分支与"提权"判定都来自对来宾实际 DLL 的反汇编，不是从其它版本的源码推断。该版本的源码不在本机。
- 来宾里查回的值多出 `"n"` 字符串：探针的适配器 1 多 1 个，转储里的加载器缓冲区多 4 个（开发板实测）。
- 多出的 `"n"` 来自调用方输出区的旧内容；同样的查询读 `REG_SZ` 的 `OpenGLDriverName` 只有一个字符串（开发板实测，见"值为什么会变长"）。
- 来宾 `System32` 的加载器两个视图都在 `REG_MULTI_SZ` 查询失败后改查 `REG_SZ`，`REG_SZ` 的值只取一条路径（反汇编，见"注册值类型"）。
- 经 PowerShell Direct 与 `runas /trustlevel:0x20000` 起的进程，加载器都判为提权，`VK_DRIVER_FILES` 不生效（开发板实测）。

未确认：

- 来宾里 OpenGL 能否建出 WGL 上下文。`wgltri` 在 PowerShell Direct 的会话 0 里无法创建 WGL 上下文，没有在交互会话里运行的开发板记录。
- OpenCL 加载器在来宾里经哪一条路读到注册值，见下一节。

来宾查询探针的命令与判据见 [testing.md](testing.md) 的"来宾查询探针"。

## 板上证据

来宾的 `clprobe -loader` 走通了 OpenCL 的第 1 到第 5 步（开发板实测）：

- 第 1 步：`module C:\Windows\SYSTEM32\OpenCL.dll`。
- 第 2 步：加载器建出 1 个平台 `rusticl`。
- 第 3、4 步：装进来的模块是 `C:\Windows\System32\HostDriverStore\filerepository\rk3588gpu.inf_arm64_e2e16ed5386f9515\rusticlopencl.dll`。
- 第 5 步：同一目录的 `RusticlOpenCL_arm64.dll` 被装入，设备 `Mali-G610 MC4 (Panfrost)`，`RESULT pass=6 fail=0 exit=0`。

这条记录证明三件事：注册值由宿主回答、路径被翻译、ARM64X 垫片在来宾里装得上实体。来宾的驱动库目录名随驱动包变化，例如 `rk3588gpu.inf_arm64_e2e16ed5386f9515` 与 `rk3588gpu.inf_arm64_8f1c428bf13c7db3`（开发板实测）。

OpenCL 加载器有两条读到注册值的路：`D3DKMT` 与设备管理器的软件键，见 [ICD 注册的设计](../../../compute/opencl-reg/icd/design.md)。来宾里走的是哪一条未确认；两条都用 `OpenCLDriverName`，路径翻译的结论不受影响。

判据：来宾里设 `OCL_ICD_ENABLE_TRACE=1` 再运行 `clprobe -loader`，看跟踪行里有没有 `Path:` 行。这行仅由设备管理器那条路输出 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:145]`：有它即软件键读到了值，没有时查 `D3DKMT` 段是否取到名字 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:147-164]`。另查来宾 `HKLM\SOFTWARE\Khronos\OpenCL\Vendors` 无本驱动的值，排除全局键那条。

## 垫片为什么在来宾里能用

`vulkan_panfrost.dll`、`libgallium_wgl.dll`、`RusticlOpenCL.dll` 三个注册名都是 ARM64X 垫片 DLL，带代码，不是纯转发（`umdfwd/README.md`）。导出由垫片自己实现。ARM64X 有两个视图：原生进程用 ARM64 视图，x64 模拟进程用 ARM64EC 视图（`umdfwd/README.md`）。

第一次调用某个导出时，垫片做三步：

1. 用 `GetModuleFileNameW` 取自身全路径（`umdfwd/shimcore.h` 的 `rk_load_entity`）。
2. 只换文件名，保留目录前缀：原生视图换成 `*_arm64.dll`，ARM64EC 视图换成 `*_x64.dll`（`umdfwd/shimcore.h` 的 `rk_load_entity`）。
3. 用这条全路径调 `LoadLibraryExW(…, LOAD_WITH_ALTERED_SEARCH_PATH)` 装实体，再 `GetProcAddress` 取函数指针转调（`umdfwd/shimcore.h` 的 `rk_load_entity` 与 `rk_proc`）。

因此，"实体与注册名同目录"由垫片代码保证，不靠加载器的搜索路径。系统加载器与来宾的加载器都用标志 0 装载，纯转发在那个标志下找不到目标，垫片没有这个问题，见[转发 DLL 的设计](../../../d3d-umd/loading/forwarder/design.md)。构建时也按垫片核：见到转发项直接判失败（`tools/build.ps1` 的 `Test-ShimDll`）；x64 实体的机器类型按 `0x8664` 核（`tools/build.ps1` 的 `Test-PeMachine`）。

来宾里的 `clprobe` 输出与这条机制一致：注册名 `rusticlopencl.dll` 与实体 `RusticlOpenCL_arm64.dll` 都在 HostDriverStore 的同一个目录。INF 把三个注册名与各自的实体都装进 `%13%`（`driver/rk3588gpu.inf` 的 `[Gpu_CopyFiles]` 节）；建盘脚本整目录拷进来宾（`tools/virt/new-guest-vm.ps1` 的 `driverstore-copy` 一步），同目录这条在来宾里成立。x64 实体 `vulkan_panfrost_x64.dll` 与 ARM64 实体在同一目录，x64 视图按同一规则装它；开发板实测：来宾 x64 进程的模块表里两份都装在 HostDriverStore 的同一个目录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 注册值保持 `%13%` 全路径 | 来宾系统按目录名翻译全路径，文件名与目录名都不变。来宾里不用另写一套值 | 在 INF 里另写 `HostDriverStore` 路径。安装时不知道来宾的盘符，同一份值在宿主上也要指向宿主目录 | 本文"查找链"第 3 步 |
| 不加 `CopyToVmOverwrite` / `CopyToVmWhenNewer` | 驱动包里的每个文件都经 `%13%` 注册值加载，且建盘脚本已整目录拷进来宾；加载器随系统，不在包里 | 把 ICD 或 UMD 拷进来宾 `System32`（会让两个位置各有一份，升级时容易不一致）；把加载器打进驱动包（系统组件会被更新或 `sfc` 还原） | [INF 与驱动库](../inf/README.md) |
| 两个 Vulkan 值用 `REG_SZ` | 来宾里 `REG_MULTI_SZ` 的值随调用方输出区的旧内容变长，加载器按首次大小无限重试；`REG_SZ` 不受影响，各加载器都接受 | 保持 `REG_MULTI_SZ`，在来宾里用 `VK_DRIVER_FILES` 绕过（只在不提权进程里生效，每个程序都要设） | 本文"值为什么会变长"与"注册值类型" |
| 三套值都留在适配器软件键 | 来宾里的适配器由虚拟渲染设备枚举，系统按适配器键回答查询 | 写全局键（Vulkan 加载器与系统 opengl32 都不读它） | 本文"查找链"第 2 步 |
| x64 路线只为来宾加文档与核对点，不加代码分流 | 开发板实测：来宾 x64 的停止响应来自 `REG_MULTI_SZ` 查询的回执变长，两个 Vulkan 值改成 `REG_SZ` 后 x64 的 `vkmini` 与 `vkcompute` 都通过，无需按架构分流；加分流会让宿主与来宾的行为分叉 | 在驱动里按进程架构换加载器、注册值或实体名 | 本文"结论与未确认"；[D3D 用户态驱动](../d3d/README.md)的适配器识别只用于日志 |
| 用 `VK_LOADER_DEBUG=all` 与模块列表定位 `vkmini` 停止响应的位置 | 这两个来源不依赖程序自己的缓冲输出，能看到加载器走到哪一步 | 只看程序的 stdout 判断停在哪一步 | 本文"来宾里的现象"；[testing.md](testing.md) 的"未确认项与核对方法" |
| 垫片与本驱动各写一行跟踪，同时写各自的 `vkshim-trace.log` 与标准错误。两侧都由环境变量打开、缺省关闭：垫片认 `RKSHIM_TRACE=1`，本驱动认 `RKVKTRACE=1`（不设或为 `0` 不写），`run-in-guest.ps1` 在来宾里两个都设 | 加载器内部的执行过程无法观察：仅看加载器日志无法区分"没有到达 ICD"与"到达 ICD 后停在本驱动一侧"。标准错误由 `run-in-guest.ps1` 自动取回，且与加载器日志同序；文件是在来宾里留的一份。垫片装在 dwm、浏览器与所有 D3D、Vulkan、OpenGL、OpenCL 程序里，缺省打开时每个进程都多一行标准错误，把标准错误当数据读的程序会读到它，跟踪文件也随每个进程增长、不截断 | 只用 `OutputDebugStringA`（ssh 取不到）；只写自己的文件（取回要另改 `run-in-guest.ps1` 与它的样例）；只写标准错误（程序的标准错误没被重定向时看不到）；垫片跟踪不设开关（见理由） | 本文"定位用的跟踪日志"；`umdfwd/shimcore.h` 的 `rk_trace_on`、`rk_trace`，`src/panfrost/vulkan/panvk_instance.c` 的 `panvk_trace` |
