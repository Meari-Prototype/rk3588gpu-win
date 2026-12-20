# 磁盘着色器缓存的设计

- 文档号：`CMP-RCL-DCACH`。

本文件写 OpenCL 一侧的磁盘缓存：屏的缓存在什么时候打开、一个 OpenCL 进程里的三个缓存各存什么、它们在同一目录里怎样互不相撞，以及 ICD 加载器与进程退出对写队列的影响。缓存的 Windows 一层见[磁盘着色器缓存的设计](../../../umd-common/shader-compiler/disk-cache/design.md)。

## 概述

rusticl 编一个内核要走三步：OpenCL C 到 SPIR-V（clang 与 SPIRV-LLVM-Translator），SPIR-V 到 NIR（`spirv_to_nir` 与 rusticl 的 NIR 处理），NIR 到 GPU 二进制（gallium 驱动的编译器）。前两步的结果存在 rusticl 的缓存与屏的缓存里，第三步的结果存在屏的缓存里。三步的结果都命中时，第二次运行同一个程序不再编译。

Windows 上 gallium panfrost 建屏时不打开屏的缓存：D3D10/11 与 D3D9 用同一个建屏函数，D3D10/11 用运行时的着色器缓存，建屏就打开会让它多存一份。没有运行时缓存接口的前端在屏建好之后显式打开一次，D3D9 与 OpenCL 都属这一类。

## 打开时机

1. rusticl 经 `pipe_loader_probe` 取设备，经 `pipe_loader_create_screen` 建屏（`mesa/pipe/device.rs` 的 `load_devs`、`load_screen`）。Windows 上设备来自 pipe-loader 的 WDDM 后端，驱动名 `panfrost`。
2. WDDM 后端的 `wddm_create_screen` 调 `panfrost_wddm_screen_create` 建出 gallium panfrost 屏。
3. 屏非空时调一次 `panfrost_screen_open_disk_cache(screen)`，之后才套 `debug_screen_wrap`。打开函数把参数当作 panfrost 屏本身，必须在套壳之前调用。
4. rusticl 经 `screen.shader_cache()` 取屏的缓存（`mesa/pipe/screen.rs`，内部调屏的 `get_disk_shader_cache`）。屏上没有打开缓存时得到空，rusticl 仍然编译，只是不存。

- 打开处放在 WDDM 后端，不放在 rusticl 里：这个后端只有 rusticl 用，它建的屏一定是 gallium panfrost，因此不必按驱动名判断，也不改 rusticl 的 Rust 代码与 C 绑定层。
- 每个屏只打开一次：`panfrost_screen_open_disk_cache` 在屏上已有缓存时直接返回。rusticl 在一个进程里只建一次屏（`core/platform.rs` 的 `Platform::init_once`），同一进程里建多个上下文用的是同一个屏；打开在建屏的线程里、屏交给 rusticl 之前进行，没有别的线程同时访问这个屏，打开函数因此不加锁。
- 打不开时不缓存，OpenCL 仍然编译。原因各写一行，同一原因只写第一次：取不到模块标识时写函数名与 `GetLastError` 的取值；`disk_cache_create` 回空（分配失败或写队列的线程无法启动）时写屏与渲染器名；目录、索引与加锁的失败由 Windows 一层写，见[失败处理](../../../umd-common/shader-compiler/disk-cache/design.md#失败处理)。

## 三个缓存

一个 OpenCL 进程里最多有三个磁盘缓存对象：

| 缓存 | 建在哪里 | 存什么 | 驱动标识串 | 键的输入 |
|---|---|---|---|---|
| rusticl 的缓存（名字 `rusticl`） | `core/program.rs` 的 `get_disk_cache`，第一次从源码编程序时建 | OpenCL C 到 SPIR-V 的结果（`mesa/compiler/clc/spirv.rs` 的 `from_clc`），不含 GPU 二进制 | 四个函数所在模块的标识：rusticl 自己、LLVM、clang、SPIRV-LLVM-Translator | 源码、编译选项、嵌入的头文件与设备的可选特性；编译选项带 `-I` 时不缓存 |
| 屏的缓存（gallium panfrost） | `pan_disk_cache.c` 的 `panfrost_disk_cache_create`，由上一节的打开处调用 | rusticl 存的 SPIR-V 到 NIR 的结果（`core/kernel.rs` 的 `convert_spirv_to_nir`）；panfrost 存的 Mali 二进制、着色器信息与系统值 | `panfrost_shader_cache_driver_key(PACKAGE_VERSION, 模块标识)`，模块标识取 `panfrost_disk_cache_init` 所在模块，即 `RusticlOpenCL.dll` | rusticl：SPIR-V、libclc 的哈希、内核名与特化常量；panfrost：NIR 的哈希与变体键 |
| llvmpipe 的缓存（只在 x64 自测档） | `src/gallium/drivers/llvmpipe/lp_screen.c` 的 `lp_disk_cache_create`，建屏时建 | llvmpipe 编出的 CPU 代码 | `lp_disk_cache_create` 与 `LLVMLinkInMCJIT` 所在模块的标识、gallivm 的调试位与主机 CPU 特性 | 着色器的哈希 |

- rusticl 的缓存与 llvmpipe 的缓存照上游，本模块不改。
- 模块标识是模块文件最后写入时间的摘要（`disk_cache_os.c` 的 `disk_cache_get_function_identifier`）。gallium panfrost 静态链接进 `RusticlOpenCL.dll`，换驱动包后这个文件的写入时间改变，屏的缓存里的旧条目一律不命中。

## 同一目录里互不相撞

三个缓存与 D3D9、Vulkan 的缓存共用同一个目录 `mesa_shader_cache_db`（数据库类型的目录名不随驱动变化）。条目靠键区分：

- `disk_cache_compute_key`（`src/util/disk_cache.c`）对"驱动键块 + 调用方给的数据"取 SHA1。驱动键块在 `disk_cache_type_create` 里拼成，依次是缓存格式版本、驱动标识串、渲染器名、指针宽度与驱动调试位。
- 不同缓存对象的驱动标识串或渲染器名不同，驱动键块因此不同，键空间互不重叠：rusticl 的缓存的渲染器名是 `rusticl`，llvmpipe 的是 `llvmpipe`，gallium panfrost 的是屏的 `get_name`。
- OpenCL 与 D3D9 的屏的缓存渲染器名相同，驱动标识串不同：D3D9 的模块标识取 D3D 用户态驱动的 DLL，OpenCL 的取 `RusticlOpenCL.dll`。两份文件的最后写入时间不同，驱动标识串随之不同，同一个着色器在两边得到不同的键。即使两份文件的写入时间恰好相同，键的输入里还有 NIR 的哈希（序列化的 NIR 含着色器阶段）与变体键；D3D9 没有计算着色器，与 OpenCL 的内核不会得到同一份 NIR。
- 同一屏的缓存里，rusticl 的条目与 panfrost 的条目共用驱动键块，调用方的数据不同：rusticl 给的是 SPIR-V 与内核名，panfrost 给的是 20 字节的 NIR 哈希加变体键。两者得到同一个键只能是 SHA1 碰撞。上游 Linux 上 rusticl 与 radeonsi、iris 也这样共用屏的缓存。

## ICD 加载器与进程退出

磁盘缓存把压缩与写盘交给写队列（`util_queue`），Windows 上只有一个工作线程。写队列在模块卸载与进程退出时的行为决定条目能不能写完。

### ICD 加载器不卸载 RusticlOpenCL.dll

- Khronos 的 ICD 加载器在自己的 `DllMain` 收到 `DLL_PROCESS_DETACH` 时调 `khrIcdDeinitialize`；`lpReserved` 为空（应用调 `FreeLibrary` 卸载 `OpenCL.dll`）时才要求卸载各厂商的库，进程退出时不卸载 `[参考: ext-src\khr-opencl-icd-loader-win\loader\windows\icd_windows.c:415-422]`。
- 即使要求卸载，加载器也只卸载上报为可卸载的平台：平台的扩展串里有 `cl_khr_icd_unloadable`，且 `CL_PLATFORM_UNLOADABLE_KHR` 查询为真 `[参考: OpenCL-ICD-Loader v2026.05.29/loader/icd.c:239-258]`；卸载条件是 `cur->unloadable && unloadLibraries` `[参考: OpenCL-ICD-Loader v2026.05.29/loader/icd.c:625-632]`。
- rusticl 不报 `cl_khr_icd_unloadable`（rusticl 源码里没有这个扩展名）。因此加载器从不卸载 `RusticlOpenCL.dll`，它留到进程结束。写队列不会在应用调 `FreeLibrary` 时被拆除，也就没有"持加载器锁等待工作线程退出"的死锁。
- `clprobe` 的 `-icd` 模式直接载入 `RusticlOpenCL.dll`，同样不调 `FreeLibrary`。

### 进程退出时的写队列

- rusticl 的平台对象是静态对象，进程退出时不析构，屏不拆，`disk_cache_destroy` 不被调用。因此 OpenCL 进程不写 `MESA_SHADER_CACHE_SHOW_STATS` 的统计行（统计行在 `disk_cache_destroy` 里写），判断命中改看缓存目录的文件长度，见 [testing.md](testing.md)。
- 写队列在建队列时登记一个 `atexit` 处理函数（`src/util/u_queue.c` 的 `atexit_handler`），它对每个队列调 `util_queue_kill_threads(queue, 0, false)`：置线程数为 0、唤醒并 `thrd_join` 工作线程，队列里尚未执行的作业不再执行。在 DLL 里登记的 `atexit` 函数在该 DLL 收到 `DLL_PROCESS_DETACH` 时执行：MSVC 的 C 运行库把 DLL 里登记的函数记在模块自己的表里，模块卸载时执行 [推断]。
- 进程退出时，`ExitProcess` 先结束调用线程以外的所有线程，再向各 DLL 发 `DLL_PROCESS_DETACH` `[网页: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-exitprocess]`。工作线程这时已经结束，`thrd_join` 对已结束线程的句柄 `WaitForSingleObject` 立即返回（`src/c11/impl/threads_win32.c` 的 `thrd_join`），处理函数不等待。
- 代价：进程退出前还排在队列里的条目丢失，下一次运行时这些内核重新编译并再次写入。正在写的条目若被截断，数据库后端读取时核对条目的 CRC32，不符时把这个分片的两个文件截成空、按未命中处理，之后重新写入（`src/util/mesa_cache_db.c` 的 `mesa_cache_db_read_entry` 与 `mesa_db_zap`）。OpenCL 程序通常在编完内核之后还要运行与读回，写队列在此期间写完；D3D9 与 Vulkan 的进程不拆设备就退出时与此相同。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 在 pipe-loader 的 WDDM 后端打开屏的缓存 | 这个后端只有 rusticl 用，建的屏一定是 gallium panfrost，不必按驱动名判断；rusticl 的 Rust 代码与 C 绑定层不变 | 在 rusticl 建屏处按驱动名判断后经 C 绑定层调打开函数：要改上游的 Rust 代码与绑定层，多一层薄包装 | [设备探测](../device-probe/README.md)；`pipe_loader_wddm.c` 的 `wddm_create_screen` |
| 打开函数的声明放在 `pan_public.h` | 这是 gallium panfrost 给驱动以外的调用方的头，带 `extern "C"`；`pan_context.h` 是驱动内部的头，含大量内部结构 | 在 pipe-loader 里包含 `pan_context.h`；在 `pipe_loader_wddm.c` 里另写一行局部声明 | `pan_public.h` |
| 不在 `pipe_screen` 接口里加打开缓存的回调 | 不改上游接口；Windows 上只有 panfrost 屏需要显式打开 | 给 `pipe_screen` 加 `open_disk_cache` 回调 | `src/gallium/include/pipe/p_screen.h` |
| OpenCL 与 D3D9 共用 gallium panfrost 的缓存目录与驱动标识串的算法 | 驱动标识串计入所在模块文件的写入时间，两边的键空间天然分开；目录与上限统一管理 | OpenCL 另用一个目录或另起一种标识串 | 上一节"同一目录里互不相撞" |
| 不为进程退出补一次写队列的等待 | 平台对象不析构，补等待要在 rusticl 里加进程退出钩子；丢失的只是最后几项，下次运行补写 | 在 `DllMain` 或 `atexit` 里调 `disk_cache_wait_for_idle`：DLL 卸载时等待别的线程会持着加载器锁死锁 | 上一节"进程退出时的写队列" |
