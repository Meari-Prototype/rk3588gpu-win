# 寄存器对照测试台的设计

本文件写寄存器对照测试台的程序结构、翻译单元的划分、POSIX 替身与 OS 层，以及设计选择。MPP 的外部事实见 [platform.md](platform.md)，构建参数、程序用法与退出码见 [reference.md](reference.md)。

## 概述

测试台在电脑上用本项目的工具链编译 MPP 的解码栈与 H.264、HEVC、JPEG 三条编码栈，让 MPP 自己的解析器与 HAL 解内置的码流、让它的编码器与编码 HAL 编本程序的帧，把 HAL 写出的寄存器与本项目寄存器库的写表逐帧逐寄存器比较。编码栈由同一份清单编进同一个可执行文件，编码一侧的入口由 MPP 自己的文件提供（见"假平台、运行时、分配器与桩"）。MPP 的源文件原样编译：不改、不打补丁、不运行它的 CMake 与脚本，编译输入只有清单列出的 `.c`。

程序 `regoracle` 由三部分组成：

- MPP 的翻译单元：清单里的 `.c`，每个文件一个目标文件，编译参数见 [reference.md](reference.md)。
- 替身与驱动：`mppwin/mppwin.c` 提供 MPP 需要的 POSIX 接口，`mppwin/os_layer.c` 提供 MPP 的 OS 层；平台、运行时、分配器与设备由本程序另写（见"假平台、运行时、分配器与桩"与其中的取舍表）。
- 比较器与入口：`regoracle.c`、四个段与作业的翻译单元、`regoracle_cmp.c`。

程序只在电脑上运行，只编 x64，不上板、不进任何包。产物写在 `mesa/tests/out/regoracle-x64/`，不在 `ext-src` 下写任何文件。

## 翻译单元的划分

MPP 的语法头（`mpp/common/h264d_syntax.h`、`h265d_syntax.h` 等）定义了与 SDK 的 `dxva.h` 同名而布局不同的结构：`DXVA_PicParams_H264`、`DXVA_Slice_H264_Short` 等。同一个翻译单元不能同时包含两边的头语，否则同名结构与不同布局会冲突。因此按"包含哪一组头"分三类：

| 翻译单元 | 包含的头 | 原因 |
|---|---|---|
| MPP 的 `.c`（清单里的 158 个文件） | MPP 自己的头，另经强制包含 `mppwin/mppwin_prelude.h` | 原样编译；替身头补上 Linux 的声明与常量 |
| `mppwin/mppwin.c` | Windows、C 运行库与 `mppwin/` 的替身头 | 实现替身；不包含 MPP 的头，类型只在 `mppwin/pthread.h` 等一处定义 |
| `mppwin/os_layer.c` | C 运行库头、MPP 的 `os_mem.h`、`os_env.h`、`os_log.h` | 只取原型；MPP 的这三个头不含语法头 |
| `regoracle.c`、`regoracle.h` | 只有本项目的头 | 入口与自测，不接触 MPP 与 SDK 的结构 |
| `regoracle_streams.c` | `mesa/tests/vdecprobe/` 的四个向量头与 `vdecprobe_gen.h` | HEVC 的向量头包含 `windows.h` 与 `dxva.h`；与 MPP 一侧分开 |
| `regoracle_mpp.c`、`rofake_plat.c`、`rofake_dev.c` | MPP 的头 | 平台、设备与 MPI 驱动；与向量头分开 |
| `regoracle_cmp.c` | `driver/video_wtab.h`、`mesa/tests/vencprobe/vencprobe_dump_data.h` | 单元可写表与地址表，以及编码段自测用的真实写表（`k_venc_dump_table`）；不与 MPP 的语法头同处 |

`struct timeval` 也是分开的原因之一：Windows 的 `winsock2.h` 与替身的 `sys/time.h` 各自定义它。含 MPP 头的文件不包含 `winsock2.h`，含向量头的文件不包含 MPP 的 `sys/time.h`。

## POSIX 替身

替身头与 Linux 的头同名，排在包含路径最前面，MPP 的 `#include <unistd.h>` 一类原样落到替身头。头里只有声明、类型与常量；实现在 `mppwin/mppwin.c` 一处，失败桩的原因行因此只有一处写。

| 接口 | 实现 |
|---|---|
| 互斥量 | `CRITICAL_SECTION`，本身可重入，`PTHREAD_MUTEX_NORMAL` 与 `RECURSIVE` 行为相同；静态初始化器只放空指针，首次加锁时建立 |
| 条件变量 | `CONDITION_VARIABLE` 与 `SleepConditionVariableCS`；限时等待把调用方的绝对时间按该条件变量登记的时钟换成毫秒，向上取整 |
| 线程 | `_beginthreadex`；线程私有块记句柄、返回值、分离状态，`pthread_self` 与 `pthread_equal` 按块指针判断 |
| 读写锁 | `SRWLOCK`；读侧计数、写侧标记。解码路径不用读写锁；读写嵌套混用不支持 |
| 一次初始化 | `pthread_once_t` 是 `long`，放不下 `INIT_ONCE` 的指针，改用"未开始、进行中、完成"三个状态加一把锁与一个条件变量；回调在锁外执行 |
| 信号量 | `CreateSemaphore`；另记一个计数供 `sem_getvalue` 使用 |
| 时钟 | `CLOCK_MONOTONIC` 用 `QueryPerformanceCounter`，`CLOCK_REALTIME` 用 `GetSystemTimePreciseAsFileTime`，`CLOCK_REALTIME_COARSE` 用 `GetSystemTimeAsFileTime` |
| 睡眠与调度 | `usleep`、`sleep` 用 `Sleep`（精度是系统时钟节拍），`sched_yield` 用 `SwitchToThread`，`sysconf` 供页大小与处理器数查询 |
| 进程 | `getpid` 返回 `GetCurrentProcessId()`；Windows 没有同名函数，MPP 只把它用在日志与对象名 |
| 文件 | 见下 |

文件接口按路径分三段：

- `/proc/device-tree/compatible` 读成 `rockchip,rk3588` 加一个 0 字节，共 16 字节，一次 `read` 读出；MPP 的 `read_soc_name` 因此读到 RK3588 [参考: ext-src/rockchip-mpp/osal/mpp_soc.c:1120-1148]。
- `/proc/`、`/sys/`、`/dev/` 下的其余路径返回 −1、`errno` 置 `ENOENT`：电脑上没有这些设备节点与内核文件。
- 其余路径交给 C 运行库，打开方式按位换成 `_O_*`；不认识的位拒绝，避免把写标志漏成读。

Linux 系统调用实现为失败桩：`ioctl`、`mmap`、`munmap`、`mprotect`、`memfd_create`、`timerfd_*`、`epoll_*`、`eventfd`、`poll`、`syscall` 返回 −1（`mmap` 返回 `MAP_FAILED`）并把 `errno` 置 `ENOSYS`；`opendir` 返回空指针。每个函数第一次被调用时向标准错误写一行原因，之后只返回失败：MPP 会反复尝试打开不存在的设备，重复写同一行会盖住有用的输出。`fcntl` 只做描述符复制（`mpp_dup` 用的 `F_DUPFD_CLOEXEC`），其余命令返回 −1、`EINVAL`。

`access` 在 MPP 的翻译单元里到不了替身，见"设计选择"表的最后一行。

## OS 层

MPP 的 `osal/linux/os_mem.c`、`os_env.c`、`os_log.c` 全部包在 `#if defined(linux) && !defined(__ANDROID__)` 里，在 Windows 上即使被编译也是空的翻译单元；本程序不把它们放进清单，符号由 `mppwin/os_layer.c` 按 MPP 的三个头的原型提供 [参考: ext-src/rockchip-mpp/osal/os_mem.h:13-15][参考: ext-src/rockchip-mpp/osal/os_env.h:15-19][参考: ext-src/rockchip-mpp/osal/os_log.h:22-27]。

- 内存：`_aligned_malloc`、`_aligned_realloc`、`_aligned_free`。三者必须成族使用：`allocator_std.c` 与 `mpp_mem.c` 把 `os_malloc` 的指针直接交给 `os_free`，混用普通堆的 `realloc` 会让 `_aligned_free` 收到非对齐分配的块而失败。对齐参数按 `posix_memalign` 的要求核对（2 的幂且不小于指针宽度）；对齐不合要求、分配失败时返回错误码并写一行原因（同一原因只写第一次）。
- 环境变量：`getenv` 读，`_putenv_s` 写；`0x` 前缀按十六进制解析，解析失败时取缺省值；写入失败时返回错误码并写一行原因。
- 日志：写标准错误，行形与 Linux 版相同（`tag: msg`）。本程序的标准输出只放自己的行；日志的去向与"不写标准输出"的约定见 [reference.md](reference.md)。

## 假平台、运行时、分配器与桩

MPP 认为自己在 RK3588 上运行：芯片名由替身的 `open` 提供（`/proc/device-tree/compatible` 读成 `rockchip,rk3588`），芯片表、能力掩码与各解码 HAL 的芯片列表都是 MPP 自己的。本程序另写三处，都实现在 `rofake_plat.c`：

- 平台（替换 `osal/mpp_platform.c`）：`mpp_get_ioctl_version()` 报 `IOCTL_MPP_SERVICE_V1`；`mpp_get_kernel_version()` 报 `KERNEL_6_1`；`mpp_get_2d_hw_flag()` 报 0；`mpp_get_vcodec_type()` 返回 MPP 芯片表里 RK3588 一行的掩码（`0x000D321A`）；`mpp_get_client_hw_id()` 只回答 `VPU_CLIENT_RKVDEC`（`0x53813F05`）与 `VPU_CLIENT_AV1DEC`（`0x98180001`），都是开发板实测的读数，其余客户端返回 0 并写一行原因。原因按客户端各记一次，行里带客户端号：`VPU_CLIENT_VDPU2` 与 `VPU_CLIENT_JPEG_DEC` 的 HAL 不读产品号（四份 HAL 的源码里没有这个调用），返回 0 不影响它们的选取与写表。掩码取 MPP 自己的芯片表而不写常量：MPP 更新芯片表后，能力位与 HAL 的芯片列表不会脱节。`mpp_get_mpp_service_cmd_cap()` 报查询不可用时的那组缺省能力表（见 [platform.md](platform.md) 的"编码 HAL"一节）。
- 运行时（替换 `osal/mpp_runtime.c`）：只报 `NORMAL` 与 `DMA_HEAP` 可用，ION 与 DRM 各写一行原因；`mpp_rt_get_rw_path()` 返回空指针（电脑上没有 MPP 判据里的可写目录）；`mpp_rt_get_kmpp_cap()` 返回 0，因为 `/proc/kmpp` 不存在，MPP 把它当作内核不支持。
- 分配器（替换 `osal/allocator/allocator_ion.c`、`allocator_drm.c`、`allocator_dma_heap.c`、`allocator_ext_dma.c`，`allocator_std.c` 照编）：`allocator_dma_heap` 是真的假分配器，内存来自 C 运行库的 4 KiB 对齐分配并清零，`fd` 从 64 起取当前最小的空闲号、释放即回收，`fd` 到大小的对应记下来供打印地址寄存器时查（`rofake_fd_size`）；`allocator_ion`、`allocator_drm`、`allocator_ext_dma` 只返回失败。MPP 的 `mpp_allocator.c` 在 `DMA_HEAP` 可用时把 ION 与 DRM 两种请求都交给它 [参考: ext-src/rockchip-mpp/osal/mpp_allocator.c:146-173]，解码用的缓冲区因此都来自假分配器。

环形缓冲（替换 `osal/mpp_ring.c`）：MPP 用 `memfd_create` 加两次 `mmap` 把同一段内存映射到相邻的两处，HEVC 的分帧解析器要的就是这块内存；替身的这两个调用都返回 `ENOSYS`，HEVC 段会一个作业都出不来。本程序改用 Windows 的页面文件节区做同样的双映射：同一个节区映射到相邻的两个视口，绕回处可以直接连着读写；内容按节区自动清零，resize 新建更大的节区并复制旧内容。两个视口的别名在 C 语言里是两个不同的地址，自测存取时用 `volatile`，避免编译器按"不同地址互不相干"重排。

别名边界与 `p->ring_size` 的关系：节区大小按分配粒度（64 KiB）取整，而 HEVC 的分帧解析器在放大时按 `MPP_MAX(needed * 3 / 2, ring_size * 2)` 定新大小 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_spliter.c:237-239]，这个数不保证是 64 KiB 的整数倍；穿绕回处的两次 `memcpy` [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_spliter.c:316,345] 依赖别名边界恰为 `p->ring_size`。本程序送入的 HEVC 段不会走到放大分支：环形缓冲从 512 KiB 起（8 个 64 KiB），三段码流的整包字节数分别是 6215、23659、5413（`Params` 加各帧 `Data`），而 `needed` 是当前帧累计的字节数加这一包剩余的长度再加 8 字节的填充（`MPP_INPUT_BUFFER_PADDING_SIZE` [参考: ext-src/rockchip-mpp/mpp/common/h265_syntax.h:104]），不会超过整包字节数；以 `h265d_debug=2` 运行三段也没有出现 `resize` 行。三段的别名边界因此都等于 `p->ring_size`，`.316` 与 `.345` 的跨绕回 `memcpy` 与 Linux 上的双映射一致。整包远大于 512 KiB 的码流会走到放大分支，那时 `new_size` 不是 64 KiB 的整数倍，需要把节区大小改成 `new_size` 的整数倍或让别名边界取 `new_size`，使两者相等。

设备接口的桩：`mpp_device.h` 的 `mpp_dev_init`、`mpp_dev_deinit`、`mpp_dev_ioctl`、`mpp_dev_set_reg_offset` 在 `rofake_plat.c` 里以弱符号定义，`mpp_dev_init` 先按能力掩码核对客户端再返回失败。设备替身接管这组接口时以强符号定义同名函数，链接器用强的定义，本文件不必改。本程序不编 `osal/driver/` 下的五个文件。

视频后处理的桩：`dec_vproc_*` 是强符号的失败桩，后处理的源文件不进清单。MPP 的 `mpp_dec.c` 见 `dec_vproc_init` 失败即关掉解交织 [参考: ext-src/rockchip-mpp/mpp/codec/mpp_dec.c:273-300]。

编码入口由 MPP 自己的文件提供：H.264、HEVC 与 JPEG 三条编码栈（`mpp/codec/mpp_enc_*.c`、`mpp/codec/enc/h264/`、`mpp/codec/enc/h265/`、`mpp/codec/enc/jpeg/`、`mpp/codec/rc/`）、编码 HAL 的框架 `mpp/hal/mpp_enc_hal.c`、VEPU580 的两种编码 HAL 与 VEPU2 的 JPEG 编码 HAL 都在清单里。仍是桩的只有 `mpp_get_api`：它是 kmpp 的编码路径选取 [参考: ext-src/rockchip-mpp/mpp/mpp.c:196-215]，`mpp.c` 只在置了 `mVencInitKcfg` 的编码上下文里调用它，本程序不置这一项。VP8 的编码器与其余芯片的编码 HAL 不进清单，`enc_impl.c` 的编码器表按 `HAVE_H264E`、`HAVE_H265E`、`HAVE_JPEGE` 只开这三项。

`mpp_sys_attach` 与 `mpp_sys_detach` 由本程序提供，返回"没有系统服务线程"：MPP 的 `mpp_sys.c` 要编过就得声明 `mkfifo`，替身头里没有 `sys/stat.h`，电脑上也没有这个函数；MPP 只在 `mpp_sys_debug` 置位时才建命令管道，默认状态下这两个调用返回 `rk_nok`，`mpi.c` 不看返回值。

每个拒绝在第一次出现时向标准错误写一行原因（对象、调用与取值），之后只返回失败。

### 平台文件的取舍

| 文件 | 取舍 | 说明 |
|---|---|---|
| `osal/mpp_platform.c` | 替换 | 电脑上没有 `/dev/mpp_service` 与厂商内核；取值见上一节 |
| `osal/mpp_runtime.c` | 替换 | 没有 `/dev/ion`、`/dev/dri`、`/dev/dma_heap`，可写目录也不存在 |
| `osal/mpp_ring.c` | 替换 | `memfd_create` 与两次 `mmap` 在 Windows 上失败，HEVC 的分帧解析器要求它成功 |
| `osal/allocator/allocator_dma_heap.c` | 替换 | 假分配器，提供内存与文件号 |
| `osal/allocator/allocator_ion.c` | 替换 | 只返回失败；运行时把 ION 的请求交给假分配器 |
| `osal/allocator/allocator_drm.c` | 替换 | 只返回失败；同上 |
| `osal/allocator/allocator_ext_dma.c` | 替换 | 只返回失败 |
| `osal/allocator/allocator_std.c` | 原样编译 | 分配函数返回失败；NORMAL 类型的缓冲区组不走分配器，选不到它 |
| `osal/linux/os_mem.c`、`os_env.c`、`os_log.c` | 不收 | Windows 上是空的翻译单元；符号由 `mppwin/os_layer.c` 提供 |
| `osal/driver/mpp_device.c`、`mpp_service.c`、`mpp_server.c`、`mpp_vcodec_client.c`、`vcodec_service.c` | 不收 | 设备替身按 `mpp_device.h` 的接口实现 |
| `osal/mpp_eventfd.c` | 原样编译 | 失败桩：`eventfd` 返回失败；只有 `mpp_sys.c` 用它，而 `mpp_sys.c` 不在清单 |
| `osal/mpp_dmabuf.c` | 原样编译 | 失败桩：`ioctl(DMA_BUF_IOCTL_SYNC)` 返回失败，缓冲区同步的返回值被记录，数据不变 |
| `osal/mpp_time.c` | 原样编译 | 时钟走实现了的 `clock_gettime`；`timerfd` 与 `epoll` 的定时器线程走不到 |
| `osal/mpp_trace.c` | 原样编译 | 失败桩：打开 `/sys/kernel/debug/tracing` 失败，ftrace 关闭 |
| `osal/mpp_sgln_base.c`、`mpp_singleton.c`、`mpp_soc.c`、`mpp_mem_pool.c`、`mpp_callback.c`、`mpp_thread.c`、`mpp_compat.c`、`mpp_common.c`、`mpp_queue.c`、`mpp_lock.c`、`mpp_list.c`、`mpp_mem.c`、`mpp_env.c`、`mpp_log.c`、`osal_2str.c`、`mpp_allocator.c` | 原样编译 | 登记、单例、芯片识别、内存、线程、日志与分配器的分派；不触失败桩 |
| `kmpp/base/kmpp_obj.c` | 原样编译 | 失败桩加回落：打开 `/dev/kmpp_objs` 失败后由调用方注册用户态的对象定义（运行时核过） |
| `kmpp/base/kmpp_ioc.c` | 原样编译 | 内核对象的 ioctl 路径走不到 |
| `mpp/mpp_sys.c` | 不收 | 要声明 `mkfifo`；`mpp_sys_attach` 与 `mpp_sys_detach` 由本程序提供 |
| `mpp/vproc/mpp_dec_vproc.c`、`mpp_vproc_dev.c` | 不收 | `dec_vproc_*` 由失败桩提供 |
| 编码栈：`mpp/codec/enc/h264/`、`mpp/codec/enc/h265/`、`mpp/codec/enc/jpeg/`、`mpp/codec/rc/`、`mpp/codec/mpp_enc_*.c`、`mpp/codec/enc_impl.c`、`mpp/codec/mpp_rc.c`、`mpp/hal/mpp_enc_hal.c`、`mpp/hal/common/h264/hal_h264e_stream_amend.c`、`mpp/hal/common/h265/hal_h265e_stream_amend.c`、`mpp/hal/common/jpeg/hal_jpege_hdr.c`、`mpp/hal/vpu/jpege/`、`mpp/hal/vpu/common/vepu_common.c`、`mpp/hal/rkenc/` | 原样编译（H.264、HEVC 与 JPEG） | 三条编码器与码率控制、VEPU580 的两种编码 HAL、VEPU2 的 JPEG 编码 HAL 与它用的 `vepu_common.c`；`enc_impl.c` 的编码器表按 `HAVE_H264E`、`HAVE_H265E`、`HAVE_JPEGE` 开三项，见 [platform.md](platform.md) |
| VP8 的编码器（`mpp/codec/enc/vp8/`）、`mpp/hal/vpu/jpege/hal_jpege_vepu1_v2.c` 与 `mpp/hal/rkenc/jpege/` 的三份 HAL | 不收 | 编码器表里没有 VP8 的项，编进来只会多一个没有对照的编码；VEPU1 的 JPEG HAL 与 `rkenc/jpege/` 的 `vepu511`、`vepu540c`、`vpu720` 是别的芯片的单元，RK3588 上选不到；码率控制一侧仍编 VP8 的模型（`rc_api.c` 的登记表引用四个） |
| `mpp/codec/dec/m2v/`、`mpg4/`、`vp8/`、`jpeg/` 的解析器 | 原样编译 | MPEG-1/2、MPEG-4 Part 2、VP8 与 JPEG 的解析器；编码宏取 `mpp/codecs.cmake` 的写法，见 [platform.md](platform.md) |
| `mpp/codec/dec/h263/`、`mpp/hal/vpu/h263d/` | 不收 | 解码探针没有 H.263 的码流与走读，本程序没有可对照的段；编进来只会多一个没有对照的编码 |
| `mpp/hal/vpu/m2vd/hal_m2vd_vdpu2.c`、`mpg4d/hal_m4vd_com.c`、`mpg4d/hal_m4vd_vdpu2.c`、`vp8d/hal_vp8d_vdpu2.c` | 原样编译 | VDPU121 的三份 HAL，客户端 `VPU_CLIENT_VDPU2`；只列 RK3588 用到的这一档 |
| `mpp/hal/vpu/*/hal_*_vdpu1.c`（m2vd、mpg4d、vp8d、jpegd 各一份） | 不收 | VDPU1 不是 RK3588 的单元；不进清单的文件不被登记 |
| `mpp/hal/vpu/jpegd/hal_jpegd_rkv.c`、`hal_jpegd_common.c`、`hal_jpegd_vpu7xx_com.c` | 原样编译 | RK3588 上 MJPEG 取到 `jpegd_rkv`（客户端 `VPU_CLIENT_JPEG_DEC`）；后两份是两份 MJPEG HAL 共用的公共部分 |
| `mpp/hal/vpu/jpegd/hal_jpegd_vdpu2.c`、`hal_jpegd_vpu730.c` | 不收 | RK3588 的 `mpp_hal_init` 先取客户端 13 的 `jpegd_rkv`，这一份选不到；`vpu730` 不是 RK3588 的单元 |

## 设备替身与捕获

`rofake_dev.c` 实现 `mpp_device.h` 声明的一组接口，顶替 `osal/driver/` 下的五个文件。`rofake_plat.c` 里的同名函数是弱符号，链接器取本文件的强符号：本程序的桩不必删，本文件也不必改。

每个设备句柄记客户端号与一份字粒度的寄存器镜像（`0x5000` 字节，带"本作业写过"的位图）。镜像的值跨作业保留，位图每个作业清一次：捕获只含本作业写过的字，写 0 的字也算写过。容量取 `0x5000` 字节，到 `VEPU580_DBG_OFFSET` 为止：编码的七段写（`0x000` 的 CTL 段到 `0x3000` 的 OSD 段末尾）与状态段的读（`0x4000` 起 `sizeof(Vepu580Status)` 的 `0x2D0` 字节）都在其中 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:13-22]。解码各客户端的范围也在这里面：VDPU381 的寄存器到 `0x458`，MPP 的 AV1 寄存器结构 `VdpuAv1dRegSet` 是 `0x800` 字节（从偏移 0 写整份结构），VDPU121 的 `M2vdVdpu2Reg` 是 159 个字（`0x27C` 字节），rkjpegd 的 `JpegRegSet` 是 42 个字（`0xA8` 字节）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/m2vd/hal_m2vd_vdpu2_reg.h:22-204][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv_reg.h:19-254]。一张表一种大小，不按客户端取上限：回填、捕获与越界判定都不分支，解码客户端多看一段 0 的代价是每个句柄 20 KB。

| 命令 | 处理 |
|---|---|
| `MPP_DEV_REG_WR` | 把 `size` 字节按字写进镜像的 `offset` 起，同一偏移后写的覆盖先写的，并置位图；越界的字写一行原因后忽略 |
| `MPP_DEV_REG_OFFSET`、`MPP_DEV_REG_OFFS` | 记寄存器号到缓冲内偏移的对应，同一寄存器号再给一次时覆盖；偏移为 0 的条目不记 |
| `MPP_DEV_RCB_INFO` | 记寄存器号与行缓冲大小，供 `-v` 打印 |
| `MPP_DEV_REG_RD` | 记读区间的缓冲指针、大小与偏移，作业内最多八段 |
| `MPP_DEV_DELIMIT` | 作业边界：把此前写过的寄存器字、偏移表与读区间结成本次送出的一份，另刻一份这一刻的整份镜像；然后清位图、两张小表与读区间，其后的写属于下一份。一次送出最多四份（`MAX_CORE_NUM`），越过时写一行原因（客户端、个数、上限）并返回失败 |
| `MPP_DEV_CMD_SEND` | 把最后一份也结掉，再把本次的各份按结成的次序各追加一条捕获；编码客户端另记下 `0x300` 与 `0x310` 的取值 |
| `MPP_DEV_CMD_POLL` | 每调用一次回填一份：先用该份结成时刻的镜像回填它自己的读区间，再按客户端的回填表写表里的各偏移。份数用完时：还有未回填的读区间则按当前镜像回填并返回成功，没有未回填的读区间则写一行原因（客户端、送出份数、本次是第几次）并返回失败 |
| 批处理、回调、信息、映射与挂接 | 返回成功，不影响写表；`ATTACH_FD` 的 `iova` 取缓冲的文件号 |

设备替身接六个客户端：RKVDEC（H.264、HEVC、VP9）、AV1DEC、VDPU2（MPEG-1/2、MPEG-4、VP8）、JPEG_DEC（JPEG 解码）、RKVENC（VEPU580 的 H.264 与 HEVC）与 VEPU2_JPEG（VEPU121 的 JPEG 编码，客户端号 19）。回填按客户端一张"偏移 → 值"表，表与客户端登记在同一张数据里（`rofake_dev.c` 的 `k_ro_dev_clients`）：解码客户端的项是开发板实测或内核判定表给出的状态字，编码客户端的项见下一段。

- 开发板实测：RKVDEC 的 `0x380` 写 `0x00000107`（bit0、bit1、bit2、bit8 置起、错误位全清，位义见技术参考手册第一册 PDF 第 518 页）；AV1 的 `0x004`（`swreg1`）写 `0x00001100`（bit12 是就绪位 `sw_dec_rdy_int`，bit8 同为置起 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2343]）。
- 内核判定表：VDPU121 的 `0x0DC`（`sw55`）写 `0x00000011`（bit0 `dec_irq`、bit4 `dec_rdy_int`；内核判 `0x31` 失败、`0x2001` 硬件超时 [参考: docs/video/engine/jobs/design.md:55-92]）；rkjpegd 的 `0x004`（`reg1_int`）写 `0x00000340`（bit6 `dec_irq_raw`、bit8 `dec_irq`、bit9 `dec_rdy_sta`；`0x4340` 也判完成，错误位全清 [参考: docs/video/engine/jobs/design.md:69]）。这两个取值不是开发板读数：开发板读数取回后改用读数。

编码客户端（RKVENC）的回填是完成位、两项常量与一组统计字：

- `0x02C`（`int_sta`）写 `0x00000001`：开发板实测正常完成一帧时的取值，bit0 `enc_done_sta` 置起、四个错误位全清。两种格式的 HAL 判完成只看这一项与错误位，读的是同一寄存器的同一位 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2293-2335][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3347]。
- `0x4000`（`bs_lgth_l32`）写 256。码流长度没有可推算的真值：电脑上没有硬件，而 HAL 用它回填 `task->hw_length` 与码率控制，它是读回值、不进可写表 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2447][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3060]。取 256 是因为它小于任一段的码流缓冲（最小的 `base_176x144` 是 103,552 字节）。
- `0x400C`（`qp_sum`）按本作业写过的两个寄存器现算：`0x300` 的 `enc_stnd`（bit0）与 `pic_qp`（`[13:8]`），`0x310` 的 `pic_wd8_m1`（`[10:0]`）与 `pic_hd8_m1`（`[26:16]`）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:334-371]。硬件的累加粒度按 `enc_stnd` 分两种，QP 和都是这个粒度下的块数 × `pic_qp`：

  | `enc_stnd` | 格式 | 块数 | 两个尺寸的对齐 | 出处 |
  |---|---|---|---|---|
  | 0 | H.264 | `((pic_wd8_m1 + 1) / 2) × ((pic_hd8_m1 + 1) / 2)`，即宏块数（两个尺寸以 8 像素为单位，16 像素一个宏块） | 按 16 对齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:742-745] |
  | 1 | HEVC | `(pic_wd8_m1 + 1) × (pic_hd8_m1 + 1)`，即编码尺寸里的 8×8 块数 | 按 8 对齐 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:2788-2791] |

  两个公式在固定 QP、不开 AQ 时给出硬件的真实结果，每个块的 QP 都是设定值。开发板实测：`base_176x144` 两帧的平均 QP 都是 30.00，即 99 × 30 = 2,970（`0xB9A`）；HEVC 的 `0x400C` 只累加编码尺寸里的 8×8 块，按 CTU 数 × 64 作除数时 `hevc_176x144` 十帧的平均 QP 都是 17.88（26 × 396 / 576），按 396 作除数就是设定的 26 [参考: docs/video/testing/vencprobe/design.md:158]。MPP 的 HEVC HAL 一侧按 64×64 的 CTU 数乘 64 得除数，与硬件的累加粒度不同，两边的平均 QP 因此有差别，不由本文件拉平 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3051-3053][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3103]。粒度只看本作业写过的 `0x300`，不按编码号或段名选：设备替身不知道段与格式，`enc_stnd` 正是 HAL 交给硬件、硬件据以决定累加粒度的位。两个寄存器有一个本作业没写时 `0x400C` 留 0 并写一行原因（客户端、缺的偏移）。
- 状态段的其余统计字（`0x4004`、`0x4008`、`0x4010`～`0x401C`、`0x4100`～`0x4150`）写 0：SSE、SAO 与 RDO 的位长、八个分块计数、`madp`、`madi` 与按阈值分档的四个计数。电脑上没有硬件，不凭空造与输入无关的统计；HAL 与调优据此推进的寄存器由比较结果判读 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2447-2501][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:251-265]。换统计量的那个核对取值时，两个分母计数（`0x4124` 的 `st_bnum_cme`、`0x412C` 的 `st_bnum_b16`）一起换成同一个值，HAL 除 `madi` 与 `madp` 时不会除到 0。

`0x300` 与 `0x310` 的快照在 `CMD_SEND` 时取：位图在送出之后清空，而 QP 和要到 `CMD_POLL` 时才算。`ro_dev_enc_fill_override(bs_len, stat)` 把 `0x4000` 与各统计字换成给定的取值，缺省 256 与 0；它只供核对开关用，用来证明这两个取值不进写表、找出随统计量变的寄存器。
JPEG 编码客户端（VEPU121，客户端号 19）的回填两项，都按该作业自己那一份镜像算：

- `0x0D4`（`regs[53]`）写码流位数 = 256 字节 × 8 = `0x00000800`。必须回填：MPP 的 `multi_core_wait` 取每一段读回的这个字除以 8 作段长，从该段的分段缓冲拷进输出缓冲 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:779-785]；写入时它是这一段的缓冲余量（几兆字节），不回填就会按余量拷到缓冲之外。码流长度没有可推算的真值，取 256 字节是因为它小于任一段的输出缓冲。`ro_dev_enc_fill_override` 的 `bs_len` 对它生效（读回 `bs_len × 8`），`stat` 对它没有作用：这一路的回填表里没有统计字。
- `0x1B4`（`regs[109]`）是中断与完成位：取本作业写入的值清去 bit6～0，再置 bit0（中断）与一个完成位。本作业 `0x1AC` 的 bit24 是 `part_not_end`（MPP 的 `regs[107]`）：为 1 时这一份不是末段，报片完成 bit2；为 0 时报帧完成 bit1。位义见 [JPEG 编码的接口](../../encode/jpeg/reference.md) 的"位域头"一节：bit0 状态、bit1 帧完成、bit2 片完成、bit4～6 三个错误位（`0x70`）。这个取值不是开发板读数：末段报帧完成、非末段报片完成在 JPEG 编码库文档里仍标为推断（[JPEG 编码的设计](../../encode/jpeg/design.md) 的"要上板核对的推断"一节），开发板读数取回后改用读数。MPP 只取读回值的 `val & 0x70` 三个错误位 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:761][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:779]，完成位取哪一个不进 MPP 的任何分支。

其余客户端返回失败并写一行原因，原因里带客户端号：`VPU_CLIENT_VEPU2`（18）在能力掩码 `0x000D321A` 里而没有设备后端，本阶段没有走它的路径。编码与解码的 HAL 都整份写、整份读自己的寄存器结构。

一次 `CMD_SEND` 可以带几个作业：MPP 在 JPEG 的四段分核里对每一段写一份寄存器，段与段之间发 `MPP_DEV_DELIMIT`，最后统一发一次 `CMD_SEND`（[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:577-733] 的 `multi_core_start`：每一份依次 `REG_WR` 整份 184 个字、`REG_RD` 整份读回、`REG_OFFS` 三个输入平面的偏移，不是最后一份时再 `DELIMIT`；循环结束后 `CMD_SEND` 一次）。设备替身在 `DELIMIT` 处切分：此前写过的字、偏移表与读区间结成本次送出的一份，其后的写属于下一份；`CMD_SEND` 把最后一份也结掉，再把各份按结成的次序各记一条捕获。份数上限取 MPP 的 `MAX_CORE_NUM`（同一文件第 42 行）的 4。理由：`DELIMIT` 是设备层的通用命令，MPP 自己的设备层也在这一条命令处把偏移表结进当前这一份寄存器、再追加一条分隔请求（[参考: ext-src/rockchip-mpp/osal/driver/mpp_service.c:441-480] 的 `mpp_service_delimit`：先发 `MPP_CMD_SET_REG_ADDR_OFFSET` 把偏移表结清，再发 `MPP_CMD_SET_SESSION_FD` 并置 `MPP_FLAGS_MULTI_MSG`）；按命令序列切分与内核的作业边界一致，按客户端分支会把同一语义写两遍。四段写的是同一组偏移，镜像里只剩最后一段的值，因此每一份在结成时刻另刻一份整份镜像，回填只用自己那一份。

回填的第一层因此取该份结成时刻的镜像；读区间已经登记而作业未送出时（自测与"先登记读区间再轮询"的用法）按当前镜像回填，行为与改动前相同。全都回填完还调用 `CMD_POLL` 时返回失败并写一行原因（客户端、送出份数、本次是第几次）：MPP 的 HAL 每一份轮询一次，多出来的调用说明作业数与轮询数对不上。

读回先取镜像、再按回填表写：AV1 的 HAL 从偏移 0 读回整份寄存器结构，只写状态字会把其余读回清成 0，改变 HAL 之后的行为；表外的字保持镜像值（该作业自己那一份镜像，不是整个设备的当前镜像）。

设备的地址寄存器写的是假分配器给的文件号；缓冲在作业结束后就释放，每个字的大小因此在 `CMD_SEND` 时按假分配器的文件号表快照，打印时不再查。能力掩码里没有的客户端，`mpp_dev_init` 按 MPP 原样返回 `MPP_ERR_VALUE` 并写一行原因。

取表：表在作业送出的时刻才完整。MPP 的 HAL 在送出之前已用 CPU 把表写进它自己的缓冲，送出之后同一块缓冲会被下一个作业改写。设备替身在 `CMD_SEND` 时按表规格把表从缓冲里拷出来，存进作业的捕获。规格按当前段的单元与格式取，不按客户端取：同一个客户端（RKVDEC）承载 H.264、HEVC 与 VP9，同一个寄存器在不同格式里指向长度不同的表（`0x284` 在 H.264 是 12,416 字节、在 HEVC 是 7,168 字节）。驱动循环在每段开始时把段表的单元与格式交进捕获。

对规格的每一项：寄存器本作业写过且非 0 时，以寄存器值为文件号在假分配器的表里查到内存与大小，加上本作业记下的缓冲内偏移（寄存器号 = 字节偏移 / 4，没有记下为 0），拷出规格长度的字节。寄存器没写过或写的是 0 的项不记表也不记缺：那一帧没有这张表，硬件不读它。文件号查不到、或"偏移 + 长度"超出缓冲大小时，这张表记缺并记原因（文件号、偏移、长度、缓冲大小）。缺是工具错误，不是差异：它说明规格长度超出了 MPP 的缓冲，或者寄存器写的不是文件号。缺的原因第一次出现时向标准错误写一行，之后只计数。

编码客户端的作业走同一个循环，不另写一份：驱动在每段开始时交的单元与格式对编码段是单元 3 与格式 `0x100`（H.264）、`0x101`（HEVC），规格里这两个格式各有 ROI 的两块配置块（`0x2C8` 的 `roi_base`、`0x2CC` 的 `roi_qp`，见"表规格"），HAL 把两块缓冲的文件号写进这两个寄存器，设备替身按文件号取出规格长度的字节。不开 ROI 的编码段把这两个寄存器写 0，按上一条规则既不记表也不记缺：`-mpp-dump -enc` 的逐作业写表行与 `-mem` 的输出因此与改动前逐字节相同。`0x2C8` 与 `0x2CC` 在单元 3 的地址表里（基础段的 `0x0280`～`0x02DC`）[参考: driver/video_wtab.h:358-368]，与解码一侧的 `0x284` 一类是同一张表的同一取法。

编码作业的 QP 和有第三个核对开关：`ro_dev_enc_qpsum_bias(bias)` 让回填的 `0x400C` 加上 `bias`，缺省 0，只经 `-mpp-dump -enc -enc-qpsum-bias <n>` 设置。开了 ROI 之后硬件的 QP 和是各块调整后 QP 的和，而设备替身仍按"块数 × 帧 QP"回填：那只是 MPP 码率统计的输入，按上面的两个寄存器（`0x300`、`0x310`）现算，不进任何写表。加一个偏差就足以看出它是否进了后一帧的写表，不必在替身里按图重算一遍 QP 和。

AV1 的 CDF 回填：电脑上没有硬件，硬件不解码时不会更新 CDF。MPP 的 HAL 在解码完成后把输出表（寄存器 171，`0x2AC`）交给解析器，解析器从那里读回 CDF 存进参考槽 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1368-1400]。不拷时那个输出表全是 0，帧间帧的 CDF 两边必然不同。设备替身在 `CMD_POLL` 里、在回填读区间与回填表之后，把输入表（寄存器 173，`0x2B4`，规格长度）原样拷进输出表；两个寄存器任一没写、文件号查不到或越界时不拷并写一行原因。设备替身只对已送出过的作业回填（送出以 `CMD_SEND` 为准）。没有送出过作业的设备替身跳过回填，也不写原因行。设备替身从未有过作业时，写一条"寄存器没写"的原因是噪声；作业已送出而寄存器没写的情形仍然写原因行。这与解码探针"不解码，CDF 输出表按输入表原样填，相当于硬件没有更新 CDF"是同一假设。回填只改输出表的内容，不改任何寄存器：不带 `-mem` 的 `-mpp-dump -v` 与改动前逐字节相同。

### 表规格

`regoracle_tables.h` 按项列出每帧由 CPU 写、硬件按地址寄存器读的表。每项八列：单元、格式、地址寄存器的字节偏移、表名、规格长度、两处出处（我方常量与 MPP 的源码位置）、我方一侧的长度（`OurLength`）与 MPP 一侧的长度（`MppLength`）。表名与解码探针 `-dump -mem` 的 `DUMPMEM` 表名逐字相同。规格长度取两边长度的较小者：逐字节比只比这个长度。`OurLength` 与 `MppLength` 分别记两边的长度，规格长度取的是这两列中较小的一列；两列不等时，从取值可以看出规格长度取的是哪一边。设备替身与比较器共用这张表，两边的头不能同处一个翻译单元，因此它单独成头、只含本项目的类型与常量。

| 单元、格式 | 表名 | 寄存器 | 我方长度 | MPP 一侧的长度 | 规格长度 |
|---|---|---|---|---|---|
| 1、H.264（1） | `spspps` | `0x284` | 12,416 | 12,416 | 12,416 |
| 1、H.264 | `rps` | `0x28C` | 384 | 384 | 384 |
| 1、H.264 | `scaling` | `0x2D0` | 352 | 352 | 352 |
| 1、HEVC（0） | `spspps` | `0x284` | 7,168 | 7,168 | 7,168 |
| 1、HEVC | `rps` | `0x28C` | 3,200 | 19,200 | 3,200 |
| 1、HEVC | `scaling` | `0x2D0` | 1,360 | 1,360 | 1,360 |
| 1、VP9（2） | `delta` | `0x280` | 8,192 | 4,864 | 4,864 |
| 2、AV1（17） | `cdf` | `0x2B4` | 12,288 | 12,288 | 12,288 |
| 2、AV1 | `film-grain` | `0x17C` | 13,056 | 13,056 | 13,056 |
| 2、AV1 | `global-model` | `0x14C` | 224 | 224 | 224 |
| 2、AV1 | `tile-info` | `0x29C` | 2,048 | 2,048 | 2,048 |
| 3、H.264 编码（`0x100`） | `roi_base` | `0x2C8` | 65,280 | 65,280 | 65,280 |
| 3、H.264 编码 | `roi_qp` | `0x2CC` | 16,320 | 16,320 | 16,320 |
| 3、HEVC 编码（`0x101`） | `roi_base` | `0x2C8` | 32,640 | 32,640 | 32,640 |
| 3、HEVC 编码 | `roi_qp` | `0x2CC` | 130,560 | 130,560 | 130,560 |
| 4、MPEG-2（`0x205`） | `qtable` | `0x0F4` | 256 | 256 | 256 |
| 4、MPEG-1（`0x206`） | `qtable` | `0x0F4` | 256 | 256 | 256 |
| 4、MPEG-4（`0x201`） | `qtable` | `0x0F4` | 128 | 128 | 128 |
| 4、VP8（`0x20A`） | `prob` | `0x0F4` | 1,208 | 1,208 | 1,208 |
| 5、JPEG（`0x300`） | `table` | `0x024` | 1,280 | 1,280 | 1,280 |

MPEG-2 与 MPEG-1 是两个格式号，各占一项；其余每个单元、格式里表名唯一。

单元 3 的四项是 VEPU580 的 ROI 配置块，同一单元里格式 `0x100` 与 `0x101` 各两张、两种格式同名（`roi_base`、`roi_qp`）：规格按"单元、格式、表名"三列查，同名不冲突，编码探针 `-rdump` 的两块配置块也用这一对名字。长度都是 1920×1080 的常量，两边的取法不同而结果相同：我方按宏块（H.264，宏块列数 120 向上取到 4 的倍数、行数 68 同）与 CTU（HEVC，`ceil(1920 / 64)` = 30、`ceil(1080 / 64)` = 17）的行距与行数乘每项字节数（基础项 8 与 64、QP 项 2 与 256）[参考: mesa/src/rockchip/venc/venc_roi.c:149-162]，MPP 按 `MPP_ALIGN(宽, 64)` 与 `MPP_ALIGN(高, 64)` 取整后乘同一组每项字节数 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:713-727]。HEVC 的 QP 块每 CTU 分配 256 字节、表里只写前 192 字节，两边分配的长度都是 256。编码段不在段表里（原因见"编码段的表"），这四项只由设备替身与比较器在运行编码段时按段的单元与格式取到，`tables-spec-wellformed` 的第四项（段表里每个格式至少一项）不涉及单元 3；前三项（寄存器是该单元该格式的地址寄存器、表名在同一单元格式内唯一、长度大于 0）照核，由 `-selftest` 的 `tables-spec-enc-roi` 另核一遍取值。

两边长度不同的两项：

- HEVC 的 `rps`：我方 3,200 字节（`VCODEC_HEVC_PRIV_RPS_SIZE`），MPP 是 19,200 字节（`RPS_SIZE`，81 组硬件参考，每组 32 个字）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.h:29]。取较小者 3,200 字节：两边的参考集布局不同，只比前 3,200 字节。
- VP9 的 `delta`：我方 8,192 字节（`VCODEC_VP9_DELTA_SIZE`），MPP 是 4,864 字节（`PROB_SIZE`）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:59]。取较小者 4,864 字节。

不收的表有三类：解码之后由硬件写回的内容（AV1 的 CDF 输出表、VP9 的计数区与帧上下文、colmv、VP8 的分段图）；两边都只在初始化时写一次、内容恒不变的静态表（H.264 与 HEVC 的 CABAC 表、VP9 的缺省概率表）；只有一边写了地址的表。这三类不逐字节比，它们的地址偏移仍要比较。

## MPI 无线程驱动

`regoracle_mpp.c` 对外只有两个函数：按段运行 MPP（`ro_mpp_run`），以及把取包回调包成一次运行的 `ro_mpp_dump_segment`。循环照 MPP 的 `test/mpi_dec_nt_test.c`：

1. `mpp_create`。
2. 修用户态配置对象的更新位（见下一节）。
3. `MPP_SET_DISABLE_THREAD`。
4. `mpp_init(ctx, MPP_CTX_DEC, 编码)`。
5. 按段的分包方式设分帧模式（`MPP_DEC_SET_PARSER_SPLIT_MODE`）。
6. 逐包 `mpi->decode`，直到包的长度归零；每包最多 4096 次调用，超过说明解析器不再前进，按工具错误退出。
7. 交回信息变化帧时回 `MPP_DEC_SET_INFO_CHANGE_READY`；本程序用 MPP 的内部帧缓冲组，不设外部缓冲组。
8. 每个输出帧取出即释放。
9. 最后送带 EOS 标志的空包，取到 EOS 帧为止；一次 `decode` 没有交出帧即收尾，最多 256 次调用。
10. `mpp_destroy`。

JPEG 的包另挂一块 MPP 缓冲：每张图从本段建的内部缓冲组取一块与图像等长的缓冲，拷入整份文件，用 `mpp_packet_init_with_buffer` 挂到包上（样例的 "jpeg decoding" 一支），段结束后释放缓冲组。原因：rkjpegd 的 HAL 取包槽缓冲的文件号写寄存器；包自带缓冲时 `mpp_dec_no_thread` 才把输出槽排进显示队列，不带缓冲的包走拷贝路径。缓冲由假分配器供内存，包 deinit 时归还这一分引用。

第 9 步的收尾条件不用"等到 EOS 帧"：无线程模式下每次 `decode` 同步完成一项任务，或走"没有任务、带 EOS"的分支把显示队列里的帧一次全推出来（含带 EOS 标志的那一帧）[参考: ext-src/rockchip-mpp/mpp/codec/mpp_dec_no_thread.c:75-89]。因此一次调用没有交出帧就说明没有遗留任务、也没有待出的帧，再送同一个空包不会再有输出。MPEG-4 的解析器不发 EOS 帧：空包只让它把参考帧排进显示队列，EOS 标志留在解析器自己身上，之后每次 prepare 都直接返回 [参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_api.c:192-196][参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_api.c:308-312]。

用 `mpi->decode` 而不用 `decode_put_packet` 与 `decode_get_frame`：无线程模式下 `mpp_put_packet` 直接返回失败并写明这种情况必须用 `mpi_decode` 接口 [参考: ext-src/rockchip-mpp/mpp/mpp.c:472-475]。分帧模式在 `mpp_init` 之后设：H.264 的解析器每次取包时读解码配置的 `split_parse` 字段 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_api.c:594-604]。

任何一步失败写一行原因（段名、调用、返回值），该段记工具错误，继续下一段。初始化后核对解码配置的 `base:disable_thread` 与 `base:split_parse`：生效前者的标志是 `mpp_init` 为无线程模式分配了单任务，缺它时 `mpp_decode` 会解引用空指针；后者决定解析器按 NAL 切帧还是整包当一帧。

动态段另认一种截断：`mpi->decode` 返回非 0 时，`ro_mpp_run` 记下已捕获的作业数与原因（`RoMppStop`），不再送剩余的包，送 EOS 空包收尾后按成功返回。截断之前的作业仍可比，比较器按截断点配对（`-ours` 一侧见"比较口径"）。收尾那一支再报错时停止收尾、不算工具错误：截断之后的作业由比较器判，这里再记一个工具错误会把两件事混在一起。内置段不带这一项，报错即工具错误。

只认 `mpi->decode` 的返回值，不看 HAL 跳过的任务：电脑上的设备替身在 `CMD_POLL` 恒回填成功状态字，HAL 的 `wait` 不会报错；解析器标了 `parse_err` 或 `ref_err` 的任务，HAL 在 `gen_regs` 与 `start` 里直接返回、不调设备，表现为作业数少 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:728-729][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:862-863]。那类跳过按对齐规则判，不设 `MPP_DEC_SET_DISABLE_ERROR`：比的是 MPP 缺省配置下的寄存器。

### clang 的位域布局与配置对象的更新位

MPP 的用户态配置对象（`mpp_dec_cfg`、`mpp_sys_cfg`）把"改过的字段"记在 entry 之后 flags 区的更新位里：`kmpp_obj_update` 只搬更新位已置起的字段，`mpp_sys_cfg_set_u32` 也用更新位是否存在判断字段是否可写 [参考: ext-src/rockchip-mpp/kmpp/base/kmpp_obj.c:2177-2228][参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:531-547]。更新位的位置记在 `KmppEntry` 的 `flag_offset`。

`KmppEntry` 由混合类型的位域组成。同一个结构在 GCC 下是 8 字节、在 clang-cl 下是 16 字节。clang-cl 19.1.5 下的布局：`type` 与 `flag` 在字节 0，`elem_type` 在字节 1，`elem_size` 在字节 4～5，`elem_offset` 在字节 6～7（与 `elem_size` 同处一个 4 字节分配单元），`flag_offset` 在字节 8～9；联合体因含 `rk_u64` 按 8 字节对齐，大小因此是 16 字节。`mpp_trie_add_entry` 只把整个结构的前 8 字节（`val`）复制进 trie [参考: ext-src/rockchip-mpp/mpp/base/mpp_trie.c:895-906]，`flag_offset` 落在 `val` 的 8 字节之外，因此丢失；用 clang 编出的用户态对象定义里所有字段的更新位都是 0。

后果有两处：`mpp_init` 把 `MPP_SET_DISABLE_THREAD` 记下的 `base:disable_thread` 搬进解码配置的那一步不生效，无线程模式没有分配单任务；`mpp_sys_cfg_set_*` 把解码缓冲校验的十几个输入字段都报成只读，缓冲大小得到 0，`mpp_buffer_get` 失败。电脑上没有 `/dev/mpp_service` 的校验服务，这些输入字段本来由 MPP 的 `mpp_sys_dec_buf_chk_proc` 在用户态计算大小；更新位修好之后走的正是这条 MPP 自己的计算路径。

`dec_buf_chk:` 是整组共用一个更新位的：除了上面这些输入字段，组内还有 9 个 `FLAG_NONE` 的输出字段（`cap_fbc`、`cap_tile`、`h_stride_by_pixel`、`offset_y`、`size_total`、`size_fbc_hdr`、`size_fbc_bdy`、`size_metadata`、`size_thumbnail` [参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:66-74]），它们的 setter 同样失效。补丁按前缀把 `dec_buf_chk:` 全部条目的 `flag_offset` 置起，这 9 个输出字段的 setter 因此也不再被只读判定拦住：`MPP_CFG_SET_ACCESS` 只以 `flag_offset == 0` 判只读 [参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:531-548]。本程序不调用这些 setter，这 9 个字段的取值仍由 `mpp_sys_dec_buf_chk_proc` 计算，行为不变。

做法：`mpp_create` 之后把 `base:disable_thread` 与 `dec_buf_chk:*` 两组字段的更新位指向 flags 区的第一位（`entry_size × 8`）。更新位只用来判断"这个字段被设过"，本程序不看它们的先后次序，同一位置对多个字段无害。MPP 的源码不动。分帧模式因此在初始化之后设，避开同一条失效路径。

## MPI 编码驱动

`regoracle_mpp.c` 的 `ro_mpp_encode_segment` 按段表的编码配置编一段。循环照 MPP 的 `test/mpi_enc_test.c` 的同步用法：

1. `mpp_create`。
2. 修编码配置对象的更新位（见下一节）。
3. `MPP_SET_OUTPUT_TIMEOUT` 设成阻塞。
4. `mpp_init(ctx, MPP_CTX_ENC, <段的编码号>)`：H.264 段是 `MPP_VIDEO_CodingAVC`，HEVC 段是 `MPP_VIDEO_CodingHEVC`，由编码表的 `Coding` 一项给出。
5. 取一份 `mpp_enc_cfg`，第一次 `MPP_ENC_SET_CFG` 设全部配置（见下）。
6. 逐帧：从一段内部缓冲组取一块 NV12 缓冲，按段的图样与段内帧号填满，`mpp_frame_init` 加上宽高、行距、`MPP_FMT_YUV420SP` 与缓冲，`mpi->encode_put_frame`，再 `mpi->encode_get_packet` 取到一包即释放。
7. 最后一帧带 EOS；随后 `mpp_destroy`。

不设 `MPP_SET_INPUT_TIMEOUT`，输入超时保持缺省（阻塞）：这样 `mpp_init` 取一块任务、作业数 1、走 `mpp_enc_start_v2` 单核路径；设成非阻塞时 MPP 把作业数改为 2 并打开 HAL 的双核链，作业次序也不等于送帧次序 [参考: ext-src/rockchip-mpp/mpp/mpp.c:264-310][参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_v2.c:250-284]。编码线程仍在（MPP 的编码没有无线程模式），但每次只有一帧在途，作业次序就是送帧次序；设备替身按 `CMD_SEND` 次序编号，与解码一路相同。

第一次 `MPP_ENC_SET_CFG` 设的配置：

| 配置项 | 取值 |
|---|---|
| `prep:width`、`prep:height`、`prep:hor_stride`、`prep:ver_stride` | 本帧的尺寸与行距 |
| `prep:format` | `MPP_FMT_YUV420SP` |
| `base:low_delay` | 1（不重排输出；只对 H.264 与 HEVC 段，JPEG 段是 0） |
| `rc:mode` | `MPP_ENC_RC_MODE_FIXQP` |
| `rc:qp_init`、`rc:qp_min`、`rc:qp_max`、`rc:qp_min_i`、`rc:qp_max_i` | 本帧的 QP（五个都取同一值；只对 H.264 与 HEVC 段） |
| `rc:qp_ip` | 0（帧内与帧间的 QP 相同，与探针一致；只对 H.264 与 HEVC 段） |
| `rc:fps_in_num`、`rc:fps_in_denorm`、`rc:fps_out_num`、`rc:fps_out_denorm` | 30、1、30、1，`*_flex` 为 0（探针判 level 用 30 帧/秒） |
| `rc:gop` | 本段的帧数（段内只有第一帧是 IDR） |
| `rc:max_reenc_times`、`rc:drop_mode` | 0、0（不重编码、不丢帧） |
| `h264:profile`、`h264:level` | 段的 profile 与本帧的 level（只对 H.264 段） |
| `h264:cabac_en`、`h264:cabac_idc` | 按 profile；不开 CABAC 时 `cabac_idc` 为 −1（只对 H.264 段） |
| `h264:trans8x8` | 按 profile（只有 High 开）（只对 H.264 段） |
| `h264:dblk_disable`、`h264:dblk_alpha`、`h264:dblk_beta` | 0、0、0（去块开着、两个偏移 0）（只对 H.264 段） |
| `h265:profile`、`h265:level` | 段的 profile 与本帧的 level（只对 HEVC 段） |

格式自己的几项由 `ro_enc_set_format` 按编码表的 `Coding` 分三支。HEVC 段只设 `h265:profile` 与 `h265:level` 两项，`h265:*` 的其余项（去块、SAO、时域运动矢量预测、`auto_tile`、`lcu_size`、参考集写法等）保持 MPP 的缺省：这些项在两边的取值是各自实现的选择，由[编码寄存器库的文档](../../encode/hevc-regs/design.md)判读，驱动去改等于替判读先下结论。JPEG 段只设质量三项，见下一节。

按帧只发变了的几项：QP 变的帧（`qp_176x144` 的第 2、4 帧）重发五个 QP；尺寸变的帧（`edge` 的第 2 帧）重发 `prep:` 的四个尺寸与格式的 level（H.264 是 `h264:level`，HEVC 是 `h265:level`）。MPP 在 `prep` 变化时置 `change_res`，编码器据此编 IDR。HEVC 的六段都只有一个尺寸，不会发这一支。

JPEG 段的质量不经 `rc:qp_*`，由 `jpeg:` 一组给。MPP 对 MJPEG 按 `init_quality = 100 - jpeg:q_factor` 取质量目标 [参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_impl.c:1625-1637]，`hal_jpege_vepu2_gen_regs` 又在 `q_mode == JPEG_QFACTOR` 时取 `q_factor = 100 - quality_target` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:422-426]，两端相消，硬件用的 `q_factor` 就是送进去的那个值。量化表按 `s = Q < 50 ? 5000 / Q : 200 - 2 × Q` 换算 [参考: ext-src/rockchip-mpp/mpp/hal/common/jpeg/hal_jpege_hdr.c:927-945]，本库的换算与两张基准表与它同一份源码，质量相同时两张表应逐个相同。三段都取 90（`s = 20`）：

| 配置项 | 取值 |
|---|---|
| `jpeg:q_factor` | 段表的 `JpegQuality`（三段都是 90） |
| `jpeg:qf_min`、`jpeg:qf_max` | 1、99（MPP 允许的边界） |
| `base:low_delay` | 0 |

设 `jpeg:q_factor` 还有一处作用：`proc_jpeg_cfg` 按"`q_factor` 与 `q_factor_ext` 不同"把 `q_mode` 置成 `JPEG_QFACTOR` [参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_impl.c:1133-1220]，量化表才按上面那条换算；不设这一项时 `q_mode` 停在 `JPEG_QP_NA`、表取 `quant` 一条，与探针的质量无关。两个上下限不参与 `JPEG_QFACTOR` 一支的换算，取 MPP 的边界值：留 0 会被判越界、被改成 1 与 99，并向标准错误各写一行日志。

每帧之后核对两件事：设备替身捕获的作业数恰好加段表登记的每帧作业数（H.264 与 HEVC 一段是 1，`jpege_parts4_1920x1080` 是 4；不是时写段名、帧号、实际与登记的个数，该段记工具错误）；包的 `KEY_OUTPUT_INTRA` 与段配置的帧类型一致（探针在第 1 帧与换尺寸的帧上编 IDR）。编码没有乱序输出，作业数不等于帧数说明驱动或 MPP 的重编码、丢帧没有关掉 [参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_impl.c:2765-2768]。

JPEG 段不核对帧类型：MPP 的 MJPEG 只在四核分核那一支把帧标成帧内（`hal_jpege_vepu2_get_task` 末尾的 `task->rc_task->frm.is_intra = 1`），不分图的一支从分段判断处直接跳到 `MULTI_CORE_SPLIT_DONE`、跳过这一句 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:153-340]，包的 `KEY_OUTPUT_INTRA` 于是是 0。JPEG 只有帧内编码，两种取值都不说明两边的段落不符。

HEVC 的段还要守住一帧一个作业。MPP 的 HEVC HAL 按 `tile_num` 循环送作业（`hal_h265e_v580_start`），tile 列数在 RK3588 上按宽度定 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:481-497]：

| 宽度 | 列数 | 说明 |
|---|---|---|
| 大于 8192 | 4 | 本阶段没有这么宽的段 |
| 大于 4096 | 2 | 本阶段没有这么宽的段（最宽的一段是 4,096） |
| 其余 | 1 | `h265:auto_tile` 为 1 时 2 列，缺省 0 即 1 列 |

`h265:auto_tile` 与 `split:*` 都保持缺省，本阶段的六段因此都是一个 tile、一帧一个作业：`-mpp-dump -enc` 的 HEVC 五段 42 个作业逐帧核对作业数恰好加 1，五段的作业数都等于帧数。`h265:level` 取 SPS 的 `general_level_idc`（级数 × 30）：MPP 的 `H265_LEVEL*` 就是这个编号（`H265_LEVEL2` 60、`H265_LEVEL3_1` 93、`H265_LEVEL4` 120、`H265_LEVEL6` 180），`h265e_ps.c` 把它原样写进 VPS 与 SPS 的 `general_level_idc` [参考: ext-src/rockchip-mpp/mpp/common/h265_syntax.h:170-184][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_ps.c:142-153]。MPP 的缺省是 120，按段设成探针的读数；编号相同，不需要换算。

### 每帧的 QP 图（ROI）

段表的 `RoiMode` 不是 0 的段（编码表的四个 ROI 段）每帧带一份 QP 图。驱动在 `encode_put_frame` 之前做四步，取到包之后释放：

1. `mpp_enc_roi_init(&ctx, 宽, 高, 段的编码号, 区域数)`：宽高取可见尺寸（1,920 × 1,080）。RK3588 上它选 `ROI_TYPE_2`，即 VEPU580 的两块式配置 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:645-654]；环境变量 `roi_type` 不设。两块缓冲的长度按 `MPP_ALIGN(宽, 64) / 16 × MPP_ALIGN(高, 64) / 16 × 8` 与 `× 2`（H.264）、`/ 64` 后 `× 64` 与 `× 256`（HEVC）算 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:710-728]，与表规格的两项相同。
2. 逐个区域 `mpp_enc_roi_add_region`，区域由段配置生成（`ro_enc_roi_regions`）：相对模式的段每帧一个区域（`qp_mode` 0、取值 −6），绝对模式的段每帧两个区域，先一个盖满全图的（`qp_mode` 1、取值取帧 QP 30），再段里登记的矩形（`qp_mode` 1、取值 22）。`force_intra` 都是 0。
3. `mpp_enc_roi_setup_meta(ctx, mpp_frame_get_meta(frame))`：元数据键是 `KEY_ROI_DATA2`，HAL 在起任务时读它（H.264 的 `hal_h264e_vepu580.c` 由 `setup_vepu580_roi` 写 `roi_en`、两块地址与 `roi_qp_en` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1552-1600]；HEVC 的 `hal_h265e_vepu580.c` 的 `vepu580_h265_set_roi_regs` 同 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1864-1900]）。这一步还按矩形把两块配置块的字节写进 MPP 自己的缓冲。
4. 这一帧取到包之后 `mpp_enc_roi_deinit`。

每帧新建一份上下文，不沿用上一帧的：两帧的矩形不同，`mpp_enc_roi_add_region` 只能加不能清（它把区域追加进数组并把计数加一 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:833-847]），沿用会把上一帧的矩形带过来。

绝对模式为什么要加盖满全图的那一个区域：本库在绝对模式下每一块都是有效的块 QP，矩形外取帧 QP，而 MPP 写基础块时只看"这一块被哪个区域盖住"（`gen_vepu580_roi_h264` 的 `if (ctx->cu_map[...])`，没盖住的块两份表都留 0，即"不调整"）[参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:480-500]，只加矩形时两边的配置块整张不同。

区域的书写次序是"后加的盖住先加的"：`gen_vepu54x_roi` 的第二步按加入的次序逐个区域、逐个块 `memcpy` 中间表，后一个区域覆盖前一个 [参考: ext-src/rockchip-mpp/utils/mpp_enc_roi_utils.c:276-311]：先加全图、后加矩形，矩形内的取值不会被全图那一个盖回去。自测 `enc-roi-gen-h264` 按 QP 块的两项核对这个次序。

八个区的 QP 上下限：段配置的 `RoiQpMin`、`RoiQpMax`（四个 ROI 段都是 10 与 51）写进 `rc:qp_min`、`rc:qp_max`、`rc:qp_min_i`、`rc:qp_max_i`，`rc:qp_init` 写本帧的 QP（30）。固定 QP 下 `rc_model_v2_start` 的 `RC_FIXQP` 一支把 `min_quality`、`max_quality`（帧内取两个 `_i` 项）原样交给编码任务 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1468-1504]，HAL 再把它们写进八个区（H.264 的 `setup_vepu580_base` 写 `roi_qthd0`～`roi_qthd3`、帧 QP 单独写 `pic_qp` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1291-1316]；HEVC 的 `vepu580_h265_set_rc_regs` 另按 `h265->qpmin_map[i]`、`qpmax_map[i]` 覆盖，这两组在 MPP 里没有写入的地方，恒为 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1984-2002]）。八个作业的读数：`0x0300` 的 `pic_qp` 是 30、`roi_en`（bit1）置起；`0x0390` 的 `roi_qp_en`（bit0）置起；`0x1030`～`0x103C` 的八对上下限是 10 与 51、`qpmap_mode` 是 1。`-mpp-dump -enc -v` 里 `0x1030` 的值是 `0x0ACCACCA`、`0x1034` 是 `0x332B32B3`、`0x1038` 是 `0x0ACCACCA`、`0x103C` 是 `0x40000033`（后者低 6 位是 `qpmax_area7` = 51，bit30～31 是 `qpmap_mode` = 1）。

ROI 是否真的生效由驱动逐帧核对：该帧取到包之后读本作业写表里的 `0x0300` 与 `0x02C8`，`0x0300` 的 bit1（`roi_en`）未置起或 `0x02C8` 为 0 时该段记工具错误，原因行写段名、帧号与这两个寄存器的取值（只写一次，该段在第一个这样的帧处停下）。为什么必须核对：HAL 只在基础块的缓冲不小于按 `prep` 尺寸计算的长度时才置 `roi_en` 与 `0x02C8`，不够时只往标准错误写一行 `roi base cfg buf not enough` 并仍然编码；设备替身对这种没写过或写 0 的地址寄存器既不记表也不记缺，因此没有这一处核对时，ROI 没有生效的段既不写 `MPPMEM` 也不写 `SEGERR`、退出码仍是 0。

### 编码配置的更新位

编码配置的更新位与解码那一份（见上一节）有三处不同，做法因此不是"全部指向第一位"：

- `mpp_enc_cfg` 的条目按组（`base:`、`rc:`、`prep:`、`h264:`、`h265:`、`vp8:`、`jpeg:`、`split:`、`hw:`、`tune:`）各占一个 32 位"change"字，组首条目的 `flag_offset / 8` 就是这个字的字节位置（`mpp_enc_cfg.c` 的 `TO_CHANGE_POS`）[参考: ext-src/rockchip-mpp/mpp/base/mpp_enc_cfg.c:340-360]。
- 编码器按组判断"这一组改过"（`*mpp_enc_cfg_*_change(enc->set)` 非 0），另按**每个条目自己的位**判断个别项（`kmpp_obj_tbl_test`，例如 `prep:width`、`prep:format`、`prep:rotation`）[参考: ext-src/rockchip-mpp/mpp/codec/mpp_enc_impl.c:470-513]。所有条目指向同一位会让每次设置都被当成"整组都改过"或"都没改"，结果取决于组首条目。
- `TO_CHANGE_POS` 在第一次调用时把组首条目的位置缓存进函数内的静态变量。更新位在第一次 `MPP_ENC_SET_CFG` 之前修好。

做法：不复制 MPP 的条目表，而是从 MPP 自己的配置树取回每条目的位置。对象定义的登记函数除了把条目交给 trie（只复制 8 字节的 `val`），还把同一份条目交给 `mpp_cfg_set_entry`（按 `sizeof(KmppEntry)` 复制，`flag_offset` 在字节 8～9，完整保留）[参考: ext-src/rockchip-mpp/kmpp/base/inc/kmpp_obj_helper.h:98-125][参考: ext-src/rockchip-mpp/mpp/base/mpp_cfg_io.c:1050-1070]；`mpp_cfg_to_trie` 把这张配置树再写成一张 trie，其中的条目就是 16 字节的那一份 [参考: ext-src/rockchip-mpp/mpp/base/mpp_cfg_io.c:1154-1248]。`ro_mpp_patch_enc_cfg_flags` 按条目名把 `flag_offset` 抄回对象定义自己的 trie，并逐条核对它落在 flags 区内（不小于实现大小 × 8、小于对象缓冲大小 × 8）。

两处例外，都不影响本程序的比较：

- 数组条目（`rc:hier_qp_delta`、`hw:aq_thrd_i` 一类）在配置树里只留下 VLA 信息，VLA 结构里没有 `flag_offset`；指针条目（`rc:ref_cfg`）没有位置条目。这两类条目的更新位写 0（值照样写进去，只是不置位），编码器的各组字仍由标量条目置位。本程序不设这两类项。
- 更新位为 0 的条目在 setter 里按"没有更新位"处理；trie 里那一半没被复制的字节是未初始化的堆内存，可能是一个很大的数，`kmpp_obj_impl_set_arr` 会按它往对象缓冲外写。补丁把这两类条目的更新位显式写 0。

还有一处与更新位无关、但会让配置静默丢失：`kmpp_obj_impl_set_*` 只在现值与要设的值不同时才置位 [参考: ext-src/rockchip-mpp/kmpp/base/kmpp_obj.c:254-268]，而用户对象的每一项从 0 起、MPP 又把编码器的缺省配置抄进了内部那一份。要把 `rc:qp_ip` 设成 0（MPP 的 H.264 缺省是 2）就必须先设一个别的值再设回来，否则这一项进不了编码器。驱动里的每一项都这样设两次，编码器只看到最后的值与置起的位。

修好之后编码器按送进去的配置编：作业里 `0x300` 的 `pic_qp`、`enc_stnd` 与 `0x310` 的宽高逐帧等于段配置表（112 个作业逐个核对：H.264 70 个加 HEVC 42 个），帧类型与探针的段一致。

## 段表与分包

`regoracle_streams.c` 里的段表与 `vdecprobe -dump` 的段名逐字相同、次序相同。每段写编码、单元号、格式号、分包方式、解码探针的提交帧数与取包回调。58 段都接通：

| 段 | 输入 | 分包 | 提交帧数 |
|---|---|---|---|
| `pcm-176x144`、`pcm-1920x1080` | `vdecprobe_gen.h` 生成的关键帧接全跳过帧 | 整段一包，解析器分帧 | 2、2 |
| `h264-baseline`、`h264-main`、`h264-high`、`h264-main-b` | `vdecprobe_vectors.h` 的整段码流 | 整段一包，解析器分帧 | 3、3、3、4 |
| `vp9-conf-lf-deltas`、`vp9-conf-size-66x66`、`vp9-conf-10bit-yuv420` | `vdecprobe_vp9_vectors.h` 的逐帧 | 每帧一包（隐藏帧也一包），不分帧 | 32、11、11 |
| `hevc-main-320x240`、`hevc-main-1280x720`、`hevc-main10-320x240` | `vdecprobe_hevc_vectors.h` 的 `Params` 接各帧 `Data` | 整段一包，解析器分帧 | 8、8、6 |
| 八段 `av1-…` | `vdecprobe_av1_vectors.h` 的整份 IVF | 每个 IVF 帧（时间单元）一包，不分帧 | 2、2、2、4、11、2、11、2 |
| `mpeg2-matrixbench`、`mpeg2-field`、`mpeg2-matrixbench-both` | `vdecprobe_mpeg2_vectors.h` 的整段基本流（`-both` 与普通运行同一段） | 整段一包，解析器分帧 | 10、8、10 |
| `mpeg2-sony-ct3` | 同上 | 整段一包，解析器分帧 | 10（按段声明 4，见下） |
| `mpeg1-zelda`、`mpeg1-zelda-both` | 同上 | 整段一包，解析器分帧 | 10、10 |
| `mpeg1-japad` | 同上 | 整段一包，解析器分帧 | 10（12 幅中 2 幅不起作业） |
| `mpeg4-demo`、`mpeg4-packed` | `vdecprobe_mpeg4_vectors.h` 的整段基本流 | 整段一包，解析器分帧 | 4、12（`mpeg4-packed` 的 15 个 VOP 中 3 个 N-VOP 不起作业；`mpeg4-demo` 按段声明 0，见下） |
| 18 段 `vp8-own-001`～`018` | `vdecprobe_vp8_vectors.h` 的逐帧（自制码流，另有 RFC 6386 四张概率表） | 每帧一包（隐藏帧也一包），不分帧 | 各 10，`008` 为 2，合计 172 |
| 11 段 `jpeg-testorig`、`jpeg-ticket267`、`jpeg-image-small`、`jpeg-mjpeg-field`、`jpeg-landscape5`、`jpeg-20242`、`jpeg-ycbcr444`、`jpeg-ycbcr420-dri4`、`jpeg-gray`、`jpeg-crtab0`、`jpeg-big-4096` | `vdecprobe_jpeg_vectors.h` 的整份文件；`jpeg-big-4096` 由 `VpjSpliceBig` 拼出 | 每张一包，包挂 MPP 缓冲，不分帧 | 各 1 |

各格式的分包照解码探针提交的粒度，而不是照 MPP 样例的整段读文件：两边的作业要一一对应，按探针的粒度送入，MPP 的作业边界与探针的提交边界相同。

- H.264 与 HEVC：分帧模式下整段码流一次送入，解析器自己按 NAL 或起始码切帧；最后一个作业要 EOS 空包才出。
- MPEG-1/2：整段基本流一次送入，解析器按图像起始码切帧（`m2vd_parser.c` 的 `mpp_m2vd_parser_split`）。MPEG-1 与 MPEG-2 用同一个编码号与同一个解析器，单元 4 的格式号按码流取 `0x205`（MPEG-2）或 `0x206`（MPEG-1）：`-both` 两次运行的格式号取写表 `0x0D4` 的低 4 位（`matrixbench-both` 为 5、`zelda-both` 为 6）。`-both` 运行与普通运行的段名不同，但用同一段基本流。
- MPEG-2 的场图：解码探针每幅场图一个作业；`mpeg2-field` 的 8 幅 MPP 也各起一个作业，`mpeg2-sony-ct3` 的第一对场图同样如此。
- MPEG-4 Part 2：整段基本流一次送入，解析器按 VOP 起始码切帧（`mpg4d_parser.c` 的 `mpp_mpg4_parser_split`），单元 4 的格式号是 `0x201`。N-VOP（`vop_coded` 为 0）不产生任务，与解码探针一样 [参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:849-854][参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:1339-1343]，`mpeg4-packed` 的 15 个 VOP 因此起 12 个作业。`mpeg4-demo` 一个作业也不起，原因见"已知限制"。
- VP8：向量头的帧数据首尾相接，`Off` 有帧数 + 1 项，包是 `Off[i]`～`Off[i+1]`，不含 IVF 的帧头。MPP 的 VP8 解析器把整包当一帧（`vp8d_parser_prepare` 把剩下的字节原样复制），一包必须正好是一帧，段表用不分帧模式 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp8/vp8d_parser.c:409-484]。单元 4 的格式号是 `0x20A`。
- VP8 的地址字内标志位：`0x220`、`0x224` 的 bit0 是符号偏置，`0x254` 的 bit0、bit1 是分段使能与更新，这几位跟着地址写进同一个字 [参考: driver/video_wtab.h:428-430]。MPP 一侧的位置相同：`reg136_golden_ref_base`、`reg137.alternate_ref_base`、`reg149_segment_map_base` 各是同一个 32 位字 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:304][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:306-316][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2_reg.h:345]，HAL 用 `mpp_dev_set_reg_offset` 把这几位作为偏移交给设备 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:477-479][参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:494-496]，内核写寄存器时做 `reg[index] += offset` [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2000]。
- JPEG：每张图一包，单元 5 的格式号是 `0x300`。MPP 的 jpegd 解析器从包的当前位置取整包长度、再把位置推到包尾，一张图一次 prepare 就交给硬件 [参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:958-1046]，段表用不分帧模式。包必须挂 MPP 缓冲：HAL 取包槽缓冲的文件号写进寄存器 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:419-426]；没有缓冲时 `mpp_dec_no_thread` 把码流拷进自己的缓冲，且只有包自带缓冲（`input_no_copy`）时才为 JPEG 把输出槽排进显示队列 [参考: ext-src/rockchip-mpp/mpp/codec/mpp_dec_no_thread.c:110-118][参考: ext-src/rockchip-mpp/mpp/codec/mpp_dec_no_thread.c:171-175]。做法同样例的 "jpeg decoding" 一支：每张从一段内部缓冲组建的缓冲组取一块与图像等长的缓冲、拷入整份文件、用 `mpp_packet_init_with_buffer` 挂到包上，段结束后释放缓冲组 [参考: ext-src/rockchip-mpp/test/mpi_dec_nt_test.c:87-103]。
- JPEG 的 4096x4096：`VpjSpliceBig` 用与解码探针同一函数、同一参数（`k_vdvj_tile` 与 `VDVJ_BIG_BYTES + 4096` 字节的余量）在取包时拼出，长度与 CRC32 与向量头的 `VDVJ_BIG_BYTES`、`VDVJ_BIG_CRC32` 核对，不符即该段工具错误。校验通过：拼图 1,191,525 字节、CRC32 `0x88521B26`。
- VP9：向量头每项是一帧（含隐藏帧），一项一包。VP9 的解析器也按帧切包，一包正好消耗一帧。
- HEVC 的合成：`Params` 用四字节起始码、各帧 `Data` 用三字节起始码，首尾相接即合法的 Annex-B 码流；缓冲由本程序分配，段结束后释放。
- AV1：`Ivf` 是整份 `.ivf` 文件（32 字节文件头，之后每帧 12 字节帧头加载荷）。取包时逐个读出帧头里的载荷长度，依次与向量头的 `UnitBytes` 核对，包就是这段载荷。一个时间单元里可以有多帧：包数等于时间单元数，作业数可能更多。两段 `film_grain-50` 各有 10 个时间单元、14 个 AV1 帧，其中 3 个是 `show_existing_frame`，不出作业，作业数是 11。
- AV1 的寄存器偏移与单元 2 的可写表对得上：MPP 从偏移 0 一次写整份 `VdpuAv1dRegSet`（512 个字，`0x000` 到 `0x7FC`），其中 218 个偏移在单元 2 的可写表内；表外的不同偏移共 294 个（36 个作业合计 10584 行），分三类：`0x000` 与 `0x004` 两个是内核自管（产品号、启动与中断状态）；`0x008`～`0x628` 内不在可写表的 175 个，其中 73 个只装 64 位地址的高半、102 个在 MPP 的结构里未具名，全为 0 [参考: driver/video_wtab.h:225-232]；`0x62C` 以上的 117 个是后处理寄存器，含 `VdpuAv1dPPCfg` 尾部的 `0x7E0`～`0x7FC`（AFBC tile 基址与 pad 字段），也全为 0。36 个 AV1 作业的 18432 个写过的字里，非零的字只有一个在表外：`0x004`（每个作业都置启动位）。这个结果与本项目的寄存器库文档一致：`vdpu981_regs.h` 的寄存器号与 MPP 结构的 `swregN` 都是"寄存器号 × 4"的字节偏移，后处理寄存器 320～394 落在 `0x500`～`0x628`。

### 编码段的表

编码二十段（H.264 七段单元 3、格式 `0x100`，HEVC 六段单元 3、格式 `0x101`，JPEG 三段单元 6、格式 `0x402`，ROI 四段单元 3、格式 `0x100` 与 `0x101` 各两段）不在 `k_ro_segments` 里，而是 `regoracle_streams.c` 的 `k_ro_enc_segments` 加二十个 `RoSegment`（`ro_enc_segment_at` 取下标的段结构）。原因：表规格的自测要求段表里每个单元格式都有一项内存表规格（`tables-spec-wellformed`），而段表的每一项都要有取包实现；编码段没有取包回调，两者对不上。放进去会让一条与本份无关的自测项失败，段表的取包一侧也要为编码段写空实现。

- 段名、次序、逐帧的尺寸、QP 与帧类型取自编码探针的两张计划表（`vencprobe_core.h` 的 `VpcSegmentPlan` 与 `VpcH265SegmentPlan`；编码探针 `-dump` 与 `-h264e`、`-h265e` 用的是同一组计划表），本程序不再写一份。次序是 H.264 七段在前、HEVC 六段在后，与编码探针 `-dump` 的次序相同。
- level 按格式取。H.264 用与探针同一函数（`VpcLevelIdc`，表 A-1 的宏块数）按尺寸取。HEVC 的探针不算 level，它把编码库交出的参数集读回来（`vencprobe_h265.h` 的 `Want->LevelIdc = Ps->LevelIdc`），库的判定按 H.265 表 A.8 与 A.9 取能容纳编码尺寸、每秒 30 帧的最小一档；本程序按同一规则与同一张表取（`regoracle_streams.c` 的 `ro_enc_hevc_level_idc`），编码库不编进本程序，无法直接调用。
- 行距水平取宽、垂直取高，两者都向上取到 16 的倍数（`high_1920x1080` 的高是 1,088；HEVC 的 `hevc_1918x1078` 因此是 1,920 × 1,088），与探针的输入字节数 行距 × 对齐高 × 1.5 相同。
- JPEG 三段接在 HEVC 六段之后，配置写在 `regoracle_streams.c` 的 `k_ro_enc_jpeg_plan`，不取编码探针的那两张计划表：编码探针的 `-jdump` 按段自己算计划行，段名与它的 `DUMP` 行逐字相同，尺寸与行距按它的输入给（1,920 × 1,080 的行距 2,048、对齐高 1,088；1,280 × 720 的行距 1,280、对齐高 720）。这两项要与探针的输入一致：MPP 的色度平面偏移按 `hor_stride × ver_stride` 算，与探针的色度平面偏移 2,228,224 与 921,600 对上，两边才是同一张图。各一帧、帧内帧，图样 A（`-jdump` 不填像素，MPP 一方用图样 A 让输入确定）。
- JPEG 三段的每帧作业数登记在 `RoEncSegment` 的 `JobsPerFrame` 一项：H.264 与 HEVC 十三段写 1，`jpege_parts4_1920x1080` 写 4，另两段写 1。MPP 对大于 1,280 × 720 的图一律分四段（`hal_jpege_vepu2_get_task` 的分段条件），这是 RK3588 上的固定做法；驱动按登记值核对一帧起了几个作业，不按尺寸推。
- `jpege_single_1920x1080` 不比：同一尺寸在 RK3588 上必分成四段，整图不分段的那一份没有对应的作业。`-mpp-dump -enc` 与 `-ours` 对它写一行 `SKIP`，原因句在段表的 `SkipWhy` 里。
- ROI 四段接在 JPEG 三段之后，配置写在 `regoracle_streams.c` 的 `k_ro_enc_roi_plan`，取自编码探针 `-rdump` 的四段：段名与它的 `DUMP` 行逐字相同，尺寸、行距、profile、level 与图样照 `high_1920x1080` 与 `hevc_1920x1080` 的前两帧（1,920 × 1,080、行距 1,920 × 1,088、High 40 与 Main 120、图样 A），各两帧（IDR、P）。与那两段不同的只有三处：帧 QP 是 30（`high_1920x1080` 是 26）、两帧各带一个 QP 图矩形（帧 0 是与 CTU 对齐的 128、64、256×128，帧 1 是只与 16×16 块对齐的 80、96、112×48）、`RoiQpMin` 与 `RoiQpMax` 是 10 与 51。相对段矩形内取值 −6，绝对段 22（见"每帧的 QP 图（ROI）"一节）。两帧的矩形不同，每帧因此新建一份 ROI 上下文。
- 段类的判定按名字：`ro_enc_segment_of` 在编码表里按段名查，`ro_segment_lookup` 先查解码段表再查编码表。两类的段名不重叠。
- `-mpp-dump -enc` 缺省运行这二十段（`intra_352x288`、`hevc_intra_352x288` 与 `jpege_single_1920x1080` 各写一行 `SKIP`），`-seg` 按名字点名其中一段；`-mpp-dump` 不带 `-enc` 时不涉及它们。末行是 `RESULT segments=17 jobs=125 segerr=0 exit=0`：十七段参比 125 个作业（H.264 与 HEVC 十一段 112 个、JPEG 两段 5 个、ROI 四段 8 个）。
- 提交帧数写 0：编码段的作业数由驱动按段表登记的每帧作业数核对，不按提交帧数推，编码段也不并入解码那 396 帧的合计。
- `-ours` 按 `ro_segment_lookup` 认两类段：编码段的读入与比较见"比较口径"一节的"编码段"。

### 按段声明的期望作业数

个别段的 MPP 作业数不等于解码探针的提交帧数，原因在 MPP 的解析器，不在本程序的取包。段表的提交帧数仍是解码探针的值（比较器按它取写表帧），另在 `regoracle_streams.c` 的 `k_ro_segment_expects` 里按段声明 MPP 的期望作业数与每个作业的 sw51（`0x0CC`）流长：

- `-mpp-dump` 在每段结束后核对声明：作业数不等于声明值时写 `SEGERR <段>: mpp jobs <实际>, declared <声明>`；声明了流长时逐个作业核对 sw51 的低 24 位（MPP 写出的码流字节数），不符时写 `SEGERR <段>: job <k>: sw51 stream length 0x<值>, declared 0x<值>`。两种都记工具错误，退出码 2。少一个作业不算通过。
- 未声明的段在 `-mpp-dump` 里不判：比较器按"作业数等于提交帧数"，或"作业数等于图像数且多于提交帧数"两种计数之一对齐，两种都不是时写 `SEGERR`（见"比较口径"一节）。
- 目前声明三段：
  - `mpeg2-sony-ct3`：作业数 4，四个作业的 sw51 流长 16445、15602、18895、16500。解码探针同一批四幅图像的字节数是 16440、15596、18888、16493（`-dump` 的 `bytes=`），差别在两边把片头算到哪一位，只用于说明对应关系，不作断言。这 4 个作业与探针的写表帧 0～3 按出现次序一一对应。
  - `mpeg2-field`：作业数 4，四个作业的 sw51 流长 2240、211、210、210；探针同一批四幅是 2234、209、208、208。同一条已知限制，8 幅里 MPP 只起 4 个作业，与探针写表帧 0～3 一一对应（sw57 逐作业只差启动位与场序位这两处已登记的差异）。
  - `mpeg4-demo`：作业数 0，没有流长可断言（`StreamLens` 为 NULL）。这一段 MPP 一个作业都不起，原因见"已知限制"；`-mpp-dump` 要求恰好 0 个作业，多一个即工具错误。
- 声明 `mpeg2-sony-ct3`、`mpeg2-field` 的 4 的理由见"已知限制"：MPP 的 m2v 解析器按第一对场推场序，码流中途换场序的段上它判错后丢掉后半段。
- 声明 `mpeg4-demo` 的 0 的理由同样见"已知限制"：MPP 的 mpg4d 解析器不按码流重推时间增量的位数，把第 0 个 I-VOP 读成 N-VOP，I 图从未出现，后面的 P-VOP 也不产生任务。三段声明的都是实际作业数，不是放宽对齐：`-mpp-dump` 要求恰好这个数，少一个或多一个都判工具错误。三段的处理里，`mpeg4-demo` 的 4 帧不进比较（`-ours` 时该段写一行 `SKIP <段>: mpp jobs 0 (declared 0)`、0 次比较，4 帧仍计入末行的 `frames`），由解码探针的解码 CRC 测试覆盖；`mpeg2-sony-ct3` 与 `mpeg2-field` 的 4 个作业仍然逐寄存器比较，各段其余图像只由解码探针的解码 CRC 测试覆盖。

### 磁盘上的码流

`-mpp-dump -file <码流> -codec <格式>` 读磁盘上的一份码流，按一次运行建一个动态段（`regoracle_streams.c` 的 `ro_file_segment_init`）：段名取文件名去掉目录与扩展名，编码号、单元号与格式号按 `-codec` 取（与段表四组相同），`CommitFrames` 为 0。它不进 `k_ro_segments`，`ro_segment_find` 找不到它：同一份码流可能与内置段同名（`aom-av1-full/av1-1-b8-01-size-66x66.ivf` 与内置段 `av1-1-b8-01-size-66x66`），按名查会取到内置段的取包。

`-ours <输入> -file <码流> -codec <格式>` 用同一个动态段运行 MPP，只比输入里与这一段同名的那一段：输入里别的段写一行 `SKIP <段>: not the -file segment` 并跳过，不查段表；输入里没有这一段时写一行 `SEGERR <段>: the input has no DUMP lines for this segment`，退出码 2。配对与帧标识见"比较口径"一节的"截断与帧标识"。

容器按内容认，与一致性码流运行器的判定相同（`docs/video/testing/conformance/design.md` 的"容器与段名"）：`DKIF` 是 IVF，`1A 45 DF A3` 是 WebM，前 64 字节内有 `00 00 01` 起始码是 Annex B，其余不认。三种容器各有取包：

- Annex B（H.264、HEVC）：整份一包、分帧模式，与段表的 H.264、HEVC 相同。
- IVF（VP9、AV1）：文件头的 32 字节之后每帧 12 字节帧头（4 字节小端载荷长度、8 字节时间戳），每帧一包、不分帧。帧数按帧头走到文件末尾为止：下载件的文件头都写 1，不可信。
- WebM（VP9）：用 `vdecprobe_webm.h` 的 `VdwWebmParse` 拆包，每块一包。一块可以是超帧，MPP 的 VP9 解析器自己拆 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_api.c:133]，作业数因此按帧计。

分包方式要交给 MPP 的分帧模式，而文件在 `Open` 里才读：`ro_file_segment_init` 因此先读文件头前 64 字节嗅探容器，把 `Split` 定下来；读不到时不判错，`Open` 会用 `errno` 的文字写出原因，那时这个值用不上。

拒绝的四种组合各写一行原因：容器与格式不符（写文件名、容器、fourcc 或编码）、文件读不进（写文件名与 `errno` 的文字）、WebM 拆包失败（写文件名与格式，拆包器自己那行写前缀为段名的原因）、三种容器之外（写文件名与编码）。这些是工具错误，原因与第一条 `SEGERR` 行同形。

## 比较口径

比较器（`regoracle_cmp.c`）读 `vdecprobe -dump` 的文本，把每一段的写表与 MPP 的捕获逐帧逐寄存器对照。本节的写法就是判据：它保护的是"差异可判读"，任何放宽都会让未解释的差异藏进计数里。

对齐：

- 我方取每段里有写表条目的帧（下称 F），跳过 `not submitted` 的项；MPP 取本段的作业（J）按 `CMD_SEND` 次序编号；另记本段出现过的图像号个数（P，`-dump` 里 `frame <k>:` 的不同 `k`，含只有要点行、没有写表的图像）。三种计数各定一种对齐，其余一律记工具错误（`SEGERR`）、不比，原因写三个数：

  | 计数 | 对齐 | `SEG` 的 `frames` |
  |---|---|---|
  | J = F | 按出现次序一一对应 | F |
  | J = P 且 P > F | 按图像号对齐：MPP 的第 i 个作业对应我方升序的第 i 幅图像 | F |
  | J 等于段表按段声明的期望作业数且不为 0 | 按出现次序与有写表的前 J 帧一一对应 | F |

  - 第二种对齐里，落在我方没有写表的图像上的作业写一行 `MPPONLY <段> picture <k>: no write table in the dump`（`k` 是 `-dump` 的帧号），不比较、不计 `compared`，计入该段与末行的 `mpp_only`。
  - 声明为 0 的段整段不进比较：写一行 `SKIP <段>: mpp jobs 0 (declared 0)`，`compared` 为 0，其提交帧数仍计入末行的 `frames`。这一段的解码正确性由解码探针的解码 CRC 测试覆盖（见"已知限制"）。
  - 声明了期望作业数而实际作业数不等于声明值时，按"其余"处理，原因写 `mpp jobs <J>, declared <D>`。声明值只认实际作业数，不是放宽对齐。
- 每帧的条目数要与该帧 `entries= … addresses= …` 行的条数相同；不同时整段记工具错误、不比，原因写两个数。`entries=` 是段对齐的判据，条目数对不上时偏移集合不可信。
- AV1 的两段 `film_grain-50` 各有三个 `show_existing_frame`：`-dump` 不为它们打印写表，MPP 也不为它们出作业，两边的编号都跳过它们，不需要另加映射。

截断与帧标识（只用于 `-file` 的动态段）：

- 截断点：我方的 r 取这一段的 `DUMPSTOP <段> at <r>: <原因>`（探针停写处写的已写表帧数），没有时取提交帧数 F；MPP 的 m 取 `RoMppStop.AtJob`（`mpi->decode` 返回非 0 时已捕获的作业数），没有时取作业数 J。两者都没有时按上面的三种计数对齐。
- 有截断时只配对前 L = min(r, m) 个写表帧与前 L 个作业，按次序一一对应，不套用图像号对齐：截断后的作业数不是整段的计数，套用会把错位当作 `MPPONLY` 放过。`SEG` 的 `frames` 记 L。
- 输出 `TRUNC`：我方先停（L = r）时写 `TRUNC <段> at <r>: <DUMPSTOP 的原因>`；MPP 先停（m < r）时写 `TRUNC <段> at <m>: mpp <MPPSTOP 的原因>`。两边都停时只写较小者那一行，r = m 时写我方那一行。截断不是工具错误，不改变退出码。
- 作业数不足：MPP 一侧必须到达的作业数，在它报错且停在我方之前时是 m，否则是 r。作业数少于它时整段记工具错误（`mpp jobs <J> are fewer than the cut point <L>`）：MPP 没有报错而作业数少于我方停写点，说明它静默跳过了任务（HAL 对解析器标了 `parse_err`、`ref_err` 的任务不起作业），两边的作业对不上。
- 帧标识核对：动态段的 H.264（格式 1）与 HEVC（格式 0）逐对比 `0x104`（顶场 POC）与 `0x108`（底场 POC）。场图像上 MPP 只在顶场写 `0x104`、底场写 `0x108`，另一个为 0；我方两处都写当前 POC。因此判据取两边的或值：`(0x104 | 0x108)` 相同即同一个 POC，不管写在一处还是两处。第一处不等写 `SEGERR <段>: job <i> is out of step: reg=0x104|0x108 mpp=0x<值> ours=0x<值>`（两个值都是或值），该段不比：两边按同一图像配对才有寄存器差异可言，作业数够而整体错一位时，下面每个寄存器都会记成差异。
  - 一幅图像的顶场与底场各有一个 POC 时（场对，见 MBAFF），两边的两个 POC 不同步：我方一帧写出两个不同的 POC，MPP 只写当前场的那一个。这时或值不是一个 POC，两个寄存器都不能当帧标识。这一段的每一对我方都有两个不同的 POC 时整段跳过这项核对，在该段 `SEG` 之前写一行 `STEPNA <段>: the POC registers differ within a picture (field pair); frame identity is not checked`，比较仍按计数对齐进行，不记工具错误、不影响 `frames` 与 `compared`。判断按整段做，不逐帧切换；段里有一幅帧编码的图像（我方两处写同一个 POC）时仍按或值核对，此时或值是有效的 POC。
  - 清单里的实例：`CVFI1_Sony_D`、`CVPA1_TOSHIBA_B`、`CAPAMA3_Sand_F` 的每一幅我方两处都写同一个 POC；`camp_mot_picaff0_full` 的 45 幅里 15 幅是场对、其余是帧编码；这四份的或值逐帧与 MPP 相同。`Sharp_MP_Field_1_B` 的 30 幅全部是场对，MPP 每幅只写当前场，整段写一行 `STEPNA`。
  - VP9、AV1 不做这项：每包一帧，`show_existing_frame` 两边都不出作业，作业数不同时按截断判。
- 上限：图像表与配对表按这一段的帧数与作业数分配（清单里 300 帧的码流要装下 300 对），分配失败整段记工具错误、原因写字节数。`-seg` 的段数上限仍是 `RO_CMP_MAX_SEGS`。
- 内置段（不带 `-file`）照旧读 `DUMPSTOP`（读入时核对 `r` 不大于该段的写表帧数，不符即整份读入错误），但不按它截断、不核对帧标识，读数与不带 `-file` 时逐字节相同。

偏移集合：

- 取单元可写表（`RkgVidValidUnits[单元].Writable(格式号, 偏移, &Kind)` 为 1）里的全部 4 字节偏移。枚举时按单元的范围（`RegFirst`～`RegLast`）每 4 字节查询一次，单元 1 是 `0x000`～`0x458` 里的 166 个，单元 2 是 `0x008`～`0x628` 里的 218 个。
- 可写表以外的偏移不比、不计：MPP 会写内核自管的寄存器（例如 `0x028` 的启动位），我方库不写它们，写进计数只会把内核的行为当成库的差异。

取值：

- MPP 一侧取本作业写过的字，没写过的记"缺"；我方一侧取该偏移的条目，没有条目记"缺"；同一偏移出现多次时取最后一次（与硬件以最后一次写为准一致）。两边都缺时不参与比较。
- 地址寄存器（`Address(格式号, 偏移)` 为 1）只比两边是否都写非 0：一方缺按 0 计，两边同为非 0 或同为 0 记 `addr_ok`；一零一非零时查已知差异表里的地址项，放通记 `known`，否则记 `unknown`。不比数值：MPP 写的是缓冲号，我方写的是假地址，两者本来就不同。
- 地址字内的标志位：单元 4 的格式 `0x20A`（VP8）里 `0x220`（寄存器 136）与 `0x224`（137）的 bit0 是黄金帧与替代帧的符号偏置，`0x254`（149）的 bit0、bit1 是分段使能与段图更新，这几位跟地址写在同一个字里 [参考: driver/video_wtab.h:428-430]。这三个偏移仍是地址寄存器（只比有没有写），另把两边取值与掩码（前两个 `0x1`，`0x254` 为 `0x3`）相与后按非地址寄存器比较，类别 `addrflag`：两边相同记 `equal`，不同时查已知差异表的 `addrflag` 项，盖住全部不同的位记 `known`，否则记 `unknown`。布局表不用于标志位。一处标志位算一次比较，因此这三个寄存器每帧各多算一次 `compared`。
  - MPP 一侧的标志位取自它交给设备的寄存器增量（`mpp_dev_set_reg_offset`）：内核写寄存器时做 `reg[index] += offset`，地址是页对齐的，增量落进同一个字就是按位或 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/vp8d/hal_vp8d_vdpu2.c:477-496][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2000]。设备替身把增量与取值分开记，比较时只取增量。地址寄存器的取值本身是假分配器的文件号，它的低位是编号而不是地址的低位，不参与标志位比较。
- 布局字段（`regoracle_layout.h` 的布局表）不比数值，按规则核对：行距与平面大小要求两边都非 0、我方不小于 MPP；码流与缓冲长度要求两边都非 0、我方不大于 MPP；码流起始位要求两边都是 8 的倍数；带条件的项另要求同一帧两边的一个寄存器取指定的值。理由见下一节。

每个参与比较的寄存器恰好归入六类之一（互斥，`compared` 等于六类之和）：

| 类 | 条件 |
|---|---|
| `addr_ok` | 地址寄存器，两边的"是否非 0"相同 |
| `absent_zero` | 其余寄存器，一方缺、另一方的值为 0 |
| `equal` | 其余寄存器（含地址字内的标志位），两边都写过且取值相同 |
| `known` | 地址寄存器一零一非零而已知差异表的地址项放通；或其余寄存器取值不同（一方缺按 0 计），适用的已知差异项与规则成立的布局字段合起来盖住全部不同的位，且其中有已知差异项的位；或参考槽寄存器逐槽不同、按 POC 配对后相同（HEVC 与 H.264，见"HEVC 参考槽的配对"与"H.264 参考槽的配对"两节） |
| `layout` | 其余寄存器取值不同，不同的位全在规则成立的布局字段里 |
| `unknown` | 以上都不是：地址寄存器一零一非零且没有地址项放通，或其余寄存器去掉放通的位后仍有不同的位 |

已知差异表（`regoracle_known.h`）按寄存器、位与条件登记"有意不同"：每项写单元、格式号（或任意）、偏移、忽略位掩码、附加条件（MPP 一侧的位、我方的位、同一帧另一个寄存器的值）、标识、理由与出处。一项适用于一处差异，要求掩码与不同的位有交集、附加条件全部成立；同一寄存器可以有几项，各管不重叠的位。表按寄存器与位定义，不按段或帧开例外：登记一项只能放通文档写明的那几个位，同一寄存器的其余字段仍受比较。表为空时任何差异都是未解释的。

每一项按自己的类别只适用于一处比较：地址项（`RO_KNOWN_F_ADDR_MPP_ZERO` 或反方向的 `RO_KNOWN_F_ADDR_MPP_NONZERO`）只用于地址寄存器的"有没有写"这一处比较，标志位项（`RO_KNOWN_F_ADDR_FLAG`）只用于地址字内的标志位，地址偏移项（`RO_KNOWN_F_ADDR_OFF`）只用于地址寄存器在缓冲里的偏移，其余项只用于非地址寄存器。三个地址类别互斥，两个地址方向也互斥；标志位项的掩码必须落在那几个标志位里、地址偏移项的偏移必须是地址寄存器（`known-table-wellformed` 核对）。

输出与退出码：每处未解释的差异一行 `DIFF`，已知差异与布局差异只在 `-v` 时写 `DIFF`，行尾加 `known=<标识>` 或 `layout=<标识>`（两者都有时依次写）；每段一行 `SEG`，末行 `RESULT`，两行都带 `mpp_only`（`MPPONLY` 的作业数，不计入 `compared`）。有未解释的差异退出 1，有工具错误退出 2，两者都没有退出 0，用法错误（含输入文件读不到）退出 64。内存表里未解释的差异（`mem_unknown`）与地址偏移里未解释的差异（`addroff_unknown`）一样使退出码为 1。行形见 [reference.md](reference.md)。

### 编码段

编码段（单元 3、格式 `0x100` 与 `0x101`；JPEG 是单元 6、格式 `0x402`）与解码段走同一段循环，只有下面几处不同：

- 读入认编码探针的条数行 `DUMP <段> frame <k>: entries <n> addresses <m>`（没有等号）。同一帧的另外两行 `DUMP`（段的配置与参数集）跳过，不参与比较；`frame <k>:` 一出现就记下帧号，与解码段相同。HEVC 的条数行尾另写两个读数（`, 0x3B4 0x001C0001, 0x3B8 0x00222D40`）：行形按原样核对后略过，两个读数不参与比较，这两个寄存器本身按写表里的条目比。行形认得而尾不对（例如只写了第一组读数）时按读入错误处理，原因写那一行（`dump entries line with an unexpected tail: <行>`）。JPEG 的 `-jdump -regs` 与 `-dump -regs` 同一行形：一段一帧，条数行之后是这一帧的 184 行 `entry`；每段前后的 `INFO`（计划行与 `img ok, emit ok` 读数行）、`TEST` 与 `RESULT` 行不属于写表，读入时跳过，不算解析错误。
- 每帧的 `entries` 与该帧的逐条行数、`addresses` 与该帧 `flags` bit0 置起的条数都要相等。任一不等时整段记工具错误、不比，原因写两个数：`frame <k> has <a> entries, entries= says <b>`、`frame <k> has <a> address entries, addresses says <b>`。后一项只对编码段做：编码的 `addresses` 是库交出的地址条目数，与写表里 `flags` bit0 置起的条数相同；解码探针的 `addresses=` 没有核过这一口径，为不改动解码段的读数不扩展到这里。
- 段的类别由段表判定，不由行形猜：`ro_segment_lookup` 先查解码段表再查编码表，`ro_enc_segment_of` 认出编码段。段表按段名登记了格式号，比较器按它取表：H.264 是 `0x100`（1,341 个可写偏移）、HEVC 是 `0x101`（1,419 个可写偏移），地址表两种格式共用（32 个偏移）；JPEG 是单元 6、格式 `0x402`，可写范围 `0x000`～`0x2DC` 的 184 个偏移全部可写，地址表 10 个偏移。条数行尾的 `, 0x3B4 …` 一类常量只用来核对行形，读入之后不参与取表。编码段没有取包回调，运行走编码驱动（`ro_mpp_encode_segment`，与 `-mpp-dump -enc` 同一个），一帧一个作业，对齐只有 J = F 一种（JPEG 的四段分核不另立一种对齐：探针为切开的四段各写一帧写表，MPP 一张图起四个作业，作业数仍等于写表帧数）；作业数不等于写表帧数时记工具错误（`mpp jobs <J>, dump frames <F>, dump pictures <P>`），不套用图像号对齐，也不按段声明的期望作业数判（声明只在解码段表里）。
- 内存表与地址偏移按输入里有没有块图分两支。不带 `DUMPMAP` 与 `DUMPMEM` 的输入（`-dump -regs` 与 JPEG 的 `-jdump -regs`）按 `NOMEM` 一支：`mem_` 与 `addroff_` 各项为 0，末行 `RESULT` 之前写一行 `NOMEM`。编码探针 `-rdump` 的四段带两行 `DUMPMAP`（两块配置块）与 `DUMPMEM`：内存表按表规格比（两块的名字是`roi_base` 与 `roi_qp`，见"内存表"一节），地址偏移只对落在块图里的地址寄存器比。
- 地址寄存器在不带块图的输入里照解码的口径只比两边是否都写非 0：编码探针的地址是固定的假地址（`0x20000000` 起），MPP 一侧是假分配器的文件号，数值本来就不同。带块图时，不落在任何一块里的地址寄存器同样只比有没有写，不记工具错误（理由见"地址偏移"一节）。
- 一处未解释的差异同样写 `DIFF` 行，已知差异表与布局表按单元的格式号（H.264 是单元 3 格式 `0x100`、HEVC 是单元 3 格式 `0x101`、JPEG 是单元 6 格式 `0x402`）查；这两张表的编码项见本文的"已知差异"与"布局字段"两节，两张表里都没有的差异记未解释。

不比的编码段写一行 `SKIP <段>: <原因>`，不计入 `segments=`、`frames=` 与 `compared`，也不是工具错误：

- `intra_352x288` 与 `hevc_intra_352x288`：原因取编码表登记的那一句（MPP 把帧内帧恒定为 IDR 帧，探针这两段的两帧非 IDR 帧内帧——H.264 是 I、HEVC 是 CRA——没有对应的作业）。两段的理由各写一句，见 [reference.md](reference.md) 的"编码段"。
- HEVC 的其余五段参与比较，不写 `SKIP`：五段 42 帧，每帧 1,419 个可写偏移，`compared` 为 59,598；连同 H.264 六段共 112 帧、153,468 次。
- `jpege_single_1920x1080`：原因取编码表登记的那一句（RK3588 的 MPP 把大于 1280×720 的图一律分给四个核，`hal_jpege_vepu2_get_task` 只对不大于 1280×720 的图不分段，因此这一尺寸的不分段写法没有 MPP 的对应），见 [reference.md](reference.md) 的"编码段"。`jpege_parts4_1920x1080` 与 `jpege_small_1280x720` 参与比较：四段 736 次、小图 184 次，共 920 次。

### HEVC 参考槽的配对

HEVC 的参考槽 i 的 POC（reg067～082，`0x10C` 起）、有效位（reg099，`0x18C`）、参考帧地址（reg164～179，`0x290` 起）、参考 colmv 地址（reg181～196，`0x2D4` 起）与 POC 高位（reg200、reg201，`0x320`、`0x324`，每格 4 位）都取 DXVA 的 `RefPicList[i]`；硬件按 POC 找参考，槽的次序由主机的 DPB 决定（[HEVC 的接口](../../decode-regs/hevc/reference.md) 第 8.1 节）。MPP 按自己的 DPB 数组填 `RefPicList`，数组项要等图离开参考集且已输出才空出；解码探针按定位置的 DPB 填、只按参考集移出。同一帧两边的参考集合相同时，槽的次序仍可以不同，逐槽比较会把同一组参考记成几处 POC 差异。比较器因此对单元 1、格式 0 的每一对帧先做配对：

1. 每边按 reg099 取出十五个槽里有效的槽与它们的 POC。写表里没有长期参考的位（两边都只写 POC、地址与有效位），多重集的键只有 POC。任一边缺 reg099、或缺某个有效槽的 POC 寄存器、或两边的 POC 多重集不同（含有效槽条数不同）时不配对，照旧逐槽比较。
2. 多重集相同时按 POC 升序（同 POC 按槽号先后）把我方的有效槽对到 MPP 的有效槽；两边的空槽按槽号先后对齐；第十六格（下标 15）没有有效位，始终对自己。映射恒等时与逐槽比较完全相同，读数不变。
3. 映射不恒等时，上面五类寄存器按映射后的槽比较：整字一格的三类（POC、参考帧地址、参考 colmv 地址）取 MPP 里对应槽的寄存器，reg099 与 POC 高位按对应槽的位与格拼出 MPP 一侧的值。逐槽已经相同的照旧记 `equal`、`absent_zero` 或 `addr_ok`；逐槽不同而映射后相同的记 `known`，标识 `hevc-ref-slot-order`；映射后仍不同的取映射后的判定（查已知差异表与布局表，盖不住记 `unknown`），`DIFF` 行写两边这一偏移的原值。地址偏移同样按映射后的槽比：两边都非 0 的判定取映射后那一槽的地址，偏移相等而逐槽不等的记 `addroff_known`（同一标识；登记了落点规则的参考 colmv 不用这一条，按落点规则核对，见"地址偏移"一节），仍不等时按映射后那一槽的偏移查已知差异表与偏移布局表，`ADDROFF` 行的 `mpp_off=` 是映射后那一槽的偏移。
4. `-v` 时映射不恒等的帧在比较前写一行 `REFMAP`，列出我方每个有效槽对到的 MPP 槽（行形见 [reference.md](reference.md)）。

配对只换槽，不放宽每个槽内的比较：同一参考的 POC、地址与有效位在两边都写在同一个槽里，映射后仍要逐项相同。错误参考（reg132）不在配对之内：两边都在 POC 距离相同时取 `RefPicList` 里靠前的一项，槽的次序不同时两边可以选到不同的参考；它是地址寄存器，比较器只比两边是否都非 0 与缓冲内偏移，这一选择差异在计数里不出现。不改解码探针去模仿 MPP 的 DPB 次序：那只让对照台变干净，不更接近真实的 DXVA 主机，库也不依赖这一次序。

H.264 的做法与 HEVC 相同，寄存器与两张私有表的取法见下一节；两条规则共用同一份配对代码（`ro_ref_slot_map`），按单元与格式取槽内的寄存器布局。

### H.264 参考槽的配对

H.264 的参考槽 i 取 DXVA 的 `RefPicList[i]`，参与配对的寄存器与位如下（[H.264 的接口](../../decode-regs/h264/reference.md) 第 8.3、8.4、8.5 节）：

| 寄存器 | 内容 | 槽内的取法 |
|---|---|---|
| reg067～098（`0x10C` 起） | 参考的顶场与底场 POC | 每槽两个字，第 2i 个是槽 i 的顶场、第 2i + 1 个是底场 |
| reg099～102（`0x18C` 起） | 参考信息位：bit0 该表面按场编码、bit1 顶场使用、bit2 底场使用、bit3 colmv 有效 | 每槽一个字节，空槽这 8 位全写 0 |
| reg164～179（`0x290` 起） | 参考帧的表面 | 每槽一个字 |
| reg181～196（`0x2D4` 起） | 参考的 colmv | 每槽一个字 |
| reg200～203（`0x320` 起） | 参考 0～15 顶底两场的 POC 高位 | 每槽两格：第 2i 格是顶场、第 2i + 1 格是底场，每格 4 位、每个寄存器 8 格 |

- 有效槽由 reg099～102 判定：这一槽的 8 位全为 0 是空槽。多重集的键是两个场 POC 拼成的 64 位值（高 32 位顶场、低 32 位底场）。写表里没有单独的有效位与长期参考位（长期参考只出现在 spspps 表的位图与 RPS 的排序里），键因此只有 POC 对；同一帧的两个参考不会有相同的 POC 对。
- 四条规则与 HEVC 相同：多重集不同、任一边缺 reg099～102 与某个有效槽的两个 POC 寄存器、或映射恒等时不配对；映射不恒等时五类按映射后的槽比较，逐槽不同而映射后相同的记 `known`，标识 `h264-ref-slot-order`；`-v` 时写一行 `REFMAP`。H.264 的映射另用于两张私有表里按参考槽编号的位域，见下面两条。
- 错误参考（reg132）同样不在配对之内，理由与 HEVC 一节相同。

两张私有表里引用槽号的字节（[H.264 的接口](../../decode-regs/h264/reference.md) 第 1、3、7 节）：

1. `spspps` 表的长期参考位图：PPS 的位 88～103，第 i 位对 `RefFrameList[i]`，落在每格的第 43、44 字节。它是按参考槽编号的位域，按上面那组映射换算：我方槽 i 取 MPP 槽 `Map[i]` 的位。换算后相同、原字节不同的记 `known`（`h264-ref-slot-order`），`-v` 时在这张表的 `MEMDIFF` 之前写一行 `REFLT`，行里按我方槽号升序列出对到的 MPP 槽，与同一帧的 `REFMAP` 行相同。
2. `rps` 表的三张初始参考表：位 288～959，每张 32 项、每项 7 位，bit0～3 是 DPB 下标。三张表按 H.264 8.2.4.2 排的是同一组参考、同一层次序，两边给同一张图编的 DPB 下标却可以不同（我方是解码探针的定位置 DPB，MPP 是自己的 DPB 数组），位 0～255 的十六个 frame_num 折算值也按下标排。比较器因此另算一组 DPB 下标的映射：按项的位置把两边的下标对起来（项数、底场位、层号都要相同，一个我方下标只能对一个 MPP 下标），要求没有对上的下标两边都为 0、对上的下标两边 frame_num 折算值相同，再把 MPP 的整张表换算到我方的下标空间（位 0～255 按下标搬、三张表的每一项把下标换成我方的下标）之后逐字节比。映射恒等、任一边解不开（少于 128 字节、位 256～287 或位 960～1023 不为 0、有效位为 0 的项不全为 0、某项的下标不小于 16）、项数不同、同一位置底场位或层号不同、下标对应有冲突、或 frame_num 折算值不同时不换算，照旧逐字节比。`-v` 时在 `MEMDIFF` 之前写一行 `REFDPB`，列出我方每个对上的下标对到的 MPP 下标。

两张表都不放宽槽内的比较：换算只换编号，同一项的底场位、层号与 frame_num 折算值仍要逐项相同。

`MR1_BT_A` 第 61 帧在电脑上取到的两边读数（一致性清单 H.264 一组；我方取自解码探针 `-scan -regs -mem` 写出的 `DUMP` 与 `DUMPMEM` 行，MPP 取自 `-mpp-dump -file … -codec h264` 的 `MPP` 行，两边都不是开发板的寄存器转储）：两边的参考集合相同（POC 0x28、0x2F、0x32、0x37、0x39、0x3B、0x3C 各一对场），MPP 排成 0x2F、0x37、0x39、0x3B、0x3C、0x28、0x32，我方排成升序；七处参考槽的十四处 POC 按映射后全部相同（`known`）。`rps` 表两边都是七项，MPP 的 P 表是 DPB 下标 4、3、2、1、0、6、5，我方是 6、5、4、3、1、2、0，即同一组参考、同一层次序、下标不同；按上面那组映射换算后整张表逐字节相同。`spspps` 表每格第 43 字节的长期参考位图 MPP 为 0x60（槽 5、6）、我方为 0x05（槽 0、2），正是同一组参考换到 MPP 的槽号；换算后相同。因此"槽数不同"的怀疑不成立：两边列表的项数相同，差的是 DPB 下标的编号。

### HEVC 片头帧间预测的参考集

HEVC 的片头可以显式给出本帧的短期参考集，并由 SPS 的一个候选集合做帧间预测（`short_term_ref_pic_set_sps_flag` 为 0、`inter_ref_pic_set_prediction_flag` 为 1）。硬件从码流自己解析片头的预测语法（`delta_idx_minus1`、`delta_rps_sign`、`abs_delta_rps_minus1` 与两组标志），只从 `rps` 表取被引用的集合 `st[RefRpsIdx]`，再按 H.265 第 7.4.8 节推出本帧的候选集合 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 102～103 页]。标准 DXVA 不带被引用的集合，本库按 DXVA 给出的本帧参考反推一组 `st[RefRpsIdx]`，MPP 写 SPS 的原集合；两组字节不同，按 7.4.8 推出的本帧集合相同（[HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.3 节"片头显式且做帧间预测"一条）。逐字节比较会把这一项记成未解释，比较器因此对这一项改比推出的集合。

数据来源：解码探针 `-scan -regs -mem` 对这类帧写一行 `DUMPRPS`（行形见[解码探针的参考](../vdecprobe/reference.md)的"HEVC 片头帧间预测的参考集行 `DUMPRPS`"一节），内容是探针自己的片头解析器读出的预测语法，以及探针按 SPS 原集合推出的本帧候选集合（`s0`、`s1`）。比较器没有逐帧的片头，两边送进硬件的是同一份码流，这几个语法元素对两边相同；探针的片头解析器与被测寄存器库的片头解析是两份独立的实现，不用库的解析结果。比较器不另写 HEVC 片头解析器：那要解 VPS、SPS、PPS 与片头的大部分语法，并逐帧对齐 MPP 作业的码流位置。

读入：`DUMPRPS` 行补进同一段、同一帧号的帧，帧必须已由 `DUMP` 行建立；没有这一帧、行形不符、字段越界（`ref_rps_idx` 不小于 64 或不小于 `st_rps_idx`、`num_delta` 大于 15、两串标志的长度不等于 `num_delta + 1`、两组集合合计多于 16 项、`delta_rps` 为 0 或绝对值大于 2^15）或同一帧出现两行时，整份输入按读入错误处理，原因写那一行或段名与帧号。

规则只用于单元 1、格式 0 的 `rps` 表、带 `DUMPRPS` 的帧，只看 `[128 + 48 × ref_rps_idx, +48)` 这 48 个字节。逐字节判定时，内存已知表盖不住、且落在这个区间里的不同字节，在下面四个条件全部成立时记被盖住，标识 `hevc-rps-inter-pred-set`：

1. 两边这 48 字节都能按 [HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.1 节解开：负数项数加正数项数等于 `num_delta`，第 `num_delta` 组之后的各组与第 263～383 位（对齐与补位）全为 0。
2. 两边各自用解开的集合与 `DUMPRPS` 的 `delta_rps`、`used`、`use_delta`，按式 (7-61)(7-62) 的六段循环推出本帧候选集合（`NumNegativePics`、`NumPositivePics`、每项的 `DeltaPoc` 与 `UsedByCurrPic`）。推导函数 `ro_rps_predict` 逐段照规范原文写，不调用探针的同一推导，两份实现互相核对。
3. 两边推出的集合逐项相同（两个方向的项数、次序与每项的两个值）。
4. 两边推出的集合与 `DUMPRPS` 的 `s0`、`s1` 逐项相同：探针解析的语法或比较器的推导有错时这一条不成立，规则不放通。

比的是 7.4.8 推出的整组候选集合，含"不用于本帧"的 Foll 项，不只比"用于本帧"的子集：规范 7.4.8 的输出就是这一整组，Foll 项决定 8.3.2 里哪些图留在 DPB。代价是本库反推时 `used_by_curr_pic_flag` 为 0、`use_delta_flag` 为 1 的槽（推出 Foll 项）取任意单调值（第 7.3 节"Foll 项缺失"一条），这类帧推出的 Foll 项可以与 MPP 不同，照旧记未解释，不放宽。

区间外的字节、别的表与没有 `DUMPRPS` 的帧照旧判定。四个条件有一个不成立时，区间里的这些字节照旧记未解释。`-v` 时，规则用到（区间里有内存已知表盖不住的不同字节）的那张表在它的 `MEMDIFF` 之前写一行 `RPSPRED`，写判定结果（`same` 或第一个不成立的条件）与三组集合（行形见 [reference.md](reference.md)）。这一条是比较器里的推导规则，与上一节的槽配对同类，不进内存已知表：条件是一次推导，不是字节、位或寄存器取值的条件；内存已知表的区间不能重叠，同一集合已登记"我方为 0"一项。

### HEVC 片头用 SPS 下标时的 Foll 项

片头用 SPS 下标（`short_term_ref_pic_set_sps_flag` 为 1）时，硬件按 `short_term_ref_pic_set_idx` 从 `rps` 表取 `st[idx]`。本库写的是从 DXVA 还原的集合，不用于本帧的 Foll 项只在它的图仍在 DPB 时出现；MPP 写 SPS 的原集合，含全部 Foll 项。两边在这一组上可以只差 Foll 项，逐字节比较会把它记成未解释。这一组里只需要用于本帧的项：参考图列表只由 `RefPicSetStCurrBefore`、`RefPicSetStCurrAfter` 与 `RefPicSetLtCurr` 构造（H.265 第 8.3.4 节），片头 `list_entry_lX` 的位数取决于只数用于本帧各项的 `NumPicTotalCurr`（式 (7-57)），Foll 项是不用于本帧帧间预测的图（第 8.3.2 节 NOTE 3）[参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 100～101 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 122 页][参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf:第 125 页]。Foll 项只在片头显式且做帧间预测、引用这一组作源集合时参与推导（式 (7-61)(7-62)），那一类帧带 `DUMPRPS`，由上一节的规则处理。判定写在 [HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.3 节"片头用 SPS 下标"一条。

规则（标识 `hevc-rps-sps-foll-omitted`）只用于单元 1、格式 0 的 `rps` 表、**没有** `DUMPRPS` 的帧，只看我方非 0 的短期集合 `st[k]`（第 128 + 48 × k 字节起的 48 字节；本库只写本帧用的一组）。逐字节判定时，内存已知表盖不住、且落在我方非 0 的 `st[k]` 里的不同字节，在下面四个条件全部成立时记被盖住：

1. 我方 `st[0..63]` 恰有一组非 0，就是 `k`。
2. 两边这 48 字节都能按 [HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.1 节解开：负数项数加正数项数不超过 15，第 `num_negative_pics + num_positive_pics` 组之后的各组与第 263～383 位全为 0。
3. 我方的 S0 是 MPP 的 S0 的保序子序列，我方的 S1 是 MPP 的 S1 的保序子序列，配上的项 `DeltaPoc` 与"用于本帧"两个值都相同。
4. MPP 里没有配上的项"用于本帧"位全为 0。

条件 3、4 合起来等于"两边用于本帧的项逐项相同、次序相同，我方只少 Foll 项"：用于本帧的项不同、多出、少了或次序不同，以及我方多出任何一项，都不放通。判定由函数 `ro_rps_foll_judge` 在比字节之前做一次，解 48 字节复用上一节的 `ro_rps_unpack`。区间外的字节、别的表与带 `DUMPRPS` 的帧照旧判定；四个条件有一个不成立时，区间里的这些字节照旧记未解释。`-v` 时，规则用到（我方非 0 的 `st[k]` 里有内存已知表盖不住的不同字节）的那张表在它的 `MEMDIFF` 之前写一行 `RPSFOLL`，写判定结果（`same` 或第一个不成立的条件）与两边的集合（行形见 [reference.md](reference.md)）。

这一条同样不进内存已知表：已知表的项只能按字节区间、掩码与取值条件放通，表达不了"保序子序列"与"缺的项不用于本帧"；同一组已登记"我方为 0"一项（`hevc-rps-sps-st-sets`），它只在我方整组为 0 时放通，本规则管的是我方非 0 的那一组。

### 内存表

私有表（`regoracle_tables.h` 的表规格）按字节比，不按字比：

- 我方一侧取解码探针 `-dump -mem` 的 `DUMPMEM` 行：一张表一行表头（`table <名> reg=… off=… bytes=… crc=…`）与它后面的十六进制行（每行 64 字节，起点从 `+0x0` 起连续）。同一段的块图在 `DUMPMAP` 行里（块名、假地址与字节数）。
- 读入时核对四件事，不符时整段记工具错误、不比：十六进制行连续（每行的起点接在前面的字节之后）、字节数等于表头写的 `bytes=`、CRC32 等于表头写的 `crc=`、块图写在这一段的第一张表之前且块之间不重叠。理由写两个数（字节数或两个 CRC）或两块的名字。
- 配对按表名：我方这一帧的表与 MPP 这一作业的表同名才配成一对（`DUMPMEM` 的表名与表规格的表名逐字相同）。配对按上一节的对齐：同一帧的写表条目与同一作业一一对应，帧号同 `DIFF` 行。
- 两边都有表时比规格长度（两边的较小者，见"表规格"一节）。我方的字节数小于规格长度时记工具错误（原因写 `dump has <n> bytes, spec needs <m>`），MPP 一侧记"缺"时同样记工具错误：这两者说明输入或规格有问题，比出来的字节不可信。
- 只有一边有表时不比、不计数：`-v` 时写一行 `MEMSKIP`（`ours only` 或 `mpp only`）。地址的有无已在寄存器比较里计过一次。
- 每张表至多一行 `MEMDIFF`：`first` 是首个未被已知区间盖住的不同字节，`bytes` 是这样的字节数，`mpp=` 与 `ours=` 是两边从 `first` 起的 16 个字节（到表尾为止）。全部不同的字节都在已知区间里时记 `mem_known`，此时只在 `-v` 写 `MEMDIFF`（`first` 是首个不同的字节、`bytes` 是全部不同的字节数），行尾加 `known=<标识>`；有字节不在已知区间里时记 `mem_unknown`，`MEMDIFF` 只报那些字节。HEVC `rps` 表里被片头帧间预测引用的集合另由"HEVC 片头帧间预测的参考集"一节的规则盖住，标识 `hevc-rps-inter-pred-set` 与已知区间的标识一样写进 `known=`（多个标识以 `+` 连接）。
- 已知区间按位放通，可以再加收窄条件（`RoKnownMem` 的收窄列，见"已知差异"一节与 [reference.md](reference.md) 的"内存表的已知差异"）。一个不同字节先取出两边不同的位；字节落在某一项的区间里、且这一项的条件全部成立时，放通这一项字节掩码里的位（缺省整字节）。不同的位全被放通，这个字节才算被盖住；没盖住的字节与区间外的字节一样计入 `MEMDIFF`。四种收窄：
  - 字节掩码：同一字节里只有几位是文档写明的差异（例如 HEVC `spspps` 每格第 24 字节只有 bit1 是位 193），其余位仍要相同。
  - 我方为 0：按项判断，不按字节。只有我方在这一项的整个区间里全为 0 时才放通区间里的不同；区间里我方有任一非 0 字节时整项不放通，我方为 0、MPP 非 0 的字节也记未解释。用于我方整项不写、MPP 写了另一份内容的项（例如 HEVC `rps` 里 MPP 写 SPS 的整份集合清单、我方只写本帧那一项），区间按表里的一项划，一项一个区间。我方写了的那一项因此整项受比较：本库把这一项写短（漏写的字节为 0）时不会被盖住。
  - 寄存器条件：同一帧两边写表里某个寄存器都满足 `(值 & 掩码) == 取值`，任一边缺这个寄存器时不成立，语义与寄存器一类的条件相同（例如 VP8 `prob` 第 1～3 字节只在关键帧上放通）。
  - 表内字节条件：同一张表里另一个字节两边都满足 `(字节 & 掩码) == 取值`（例如同一格第 23 字节的 bit6 `tiles_enabled_flag` 两边都为 0）。
  整段区间放通会盖住同一张表里硬件真正读的字节，收窄把一项限在文档写明的那几位与那类帧上。不带收窄的项（八个收窄列为 0）放通区间里的整字节，与没有收窄列时相同。
- 比较粒度一律按字节，不设"32 位字"粒度：位打包的表（SPS/PPS、参考集）首个不同字节的偏移已足以对到寄存器库文档的位表，按字计只会把一处差异扩成四个字节。
- `-v` 时另对每段连续不同的字节写一行 `MEMRANGE`（全部不同的字节，含已知区间盖住的），便于按段判读。
- 段汇总与末行各加四项：`mem_tables` 是两边都有表的张数（等于 `mem_equal`、`mem_known` 与 `mem_unknown` 之和），`mem_equal` 是逐字节相同的张数，`mem_known` 是不同的字节全在已知区间里的张数，`mem_unknown` 是有字节不在已知区间里的张数。
- 输入里没有任何 `DUMPMAP` 行时，末行 `RESULT` 之前写一行 `NOMEM`，四项都是 0：没有表可比。

编码段的表取单元 3 的两项规格：`roi_base` 与 `roi_qp`，H.264（`0x100`）是 65,280 与 16,320 字节、HEVC（`0x101`）是 32,640 与 130,560 字节。两块的地址寄存器是 `0x02C8` 与 `0x02CC`，`DUMPMAP` 的块名与表名相同，因此偏移比较按块名对得上。HEVC 的 `roi_qp` 按每 CTU 192 字节排、分配 256 字节（`venc_roi.c` 的`ROI_HEVC_QP_STRIDE`，MPP 的 `CU_QP_CFG_BYTE` 相同），比长度按规格的 130,560 字节，多出的 64 字节两边都是 0。

### 地址偏移

两边的块划分不同是常态（我方是解码探针的假缓冲，MPP 是自己的帧缓冲槽与码流包），同一个地址寄存器在两边的绝对值本来就不同。可比的是"同一个寄存器在它所指缓冲里的偏移"。

- 比的对象：每个对齐的作业、每个两边都写了非 0 地址的地址寄存器。我方的偏移是"我方地址减去所在块的基址"，块是这一段的 `DUMPMAP` 行给的假地址（块名、假地址与字节数）；MPP 的偏移是这个作业记下的缓冲内偏移（设备替身记下的 `REG_OFFSET`，寄存器号 × 4 是字节偏移），没有记下按 0 计。
- 标志位：地址字内的标志位（VP8 的 `0x220`、`0x224` 的 bit0 与 `0x254` 的 bit0、bit1）不参与偏移比较，两边的取值都先与上掩码的反码：MPP 一侧掩掉的是它交给设备的寄存器增量里的那几位，我方掩掉的是假地址里的那几位。
- 我方地址（去掉标志位后）不落在本段任何一块里时，按段的类别分两种处理。解码段整段记工具错误（`SEGERR`）、不比，原因写地址与寄存器：块图不全时计算出的偏移不可信。编码段（编码表里的段）只为私有表写块图，输入、码流、重建帧与参考帧的地址是固定的假地址，按缓冲布局排不上，偏移没有可比的含义：这类地址只比有没有写（上面的判定已把它计入 `addr_ok`），不记工具错误。放宽只按段的类别生效，不按单元号，也不看输入里有没有某一块：解码段的同一情形仍是真的输入错误，规则不能跟着变。块的大小只用于这一处边界检查与"块不重叠"的核对。
- 四类判定（互斥；段汇总与末行各加四项，四项之和等于两边都写了非 0 地址的地址寄存器次数）：

  | 类 | 条件 |
  |---|---|
  | `addroff_ok` | 两边的偏移相等 |
  | `addroff_known` | 已知差异表里带 `RO_KNOWN_F_ADDR_OFF` 的项放通（单元、格式与偏移相同，附加条件成立）；或地址落点的已知差异表里的一项放通（我方地址的落点与寄存器条件都成立，见"已知差异"一节）；或参考地址按 POC 配对后的槽偏移相等（HEVC 与 H.264，见"HEVC 参考槽的配对"与"H.264 参考槽的配对"两节） |
  | `addroff_layout` | 偏移布局表里的一项放通（规则成立） |
  | 落点规则 | 寄存器在偏移布局表里登记了落点规则（`RO_LAYOUT_SEGMAP`、`RO_LAYOUT_SURFACE_COLMV`）时，两边的偏移相等也要核我方的落点：先查两张已知差异表，再要求落点规则成立（偏移相等记 `addroff_ok`、不等记 `addroff_layout`），落点不成立记 `addroff_unknown`。原因：只比偏移时，我方指到别的块而块内偏移碰巧与 MPP 相同（例如 colmv 指到表面的亮度起点、MPP 的 colmv 偏移也是 0）会记成 `addroff_ok`。参考槽按 POC 配对后偏移相等的一条（上一行）不用于登记了落点规则的寄存器，HEVC 与 H.264 的参考 colmv 都同样核落点 |
  | `addroff_unknown` | 以上都不是，写一行 `ADDROFF` |

- 未解释的偏移差异总是写一行 `ADDROFF`；已知差异与偏移布局解释掉的只在 `-v` 写，行尾加 `known=<标识>` 或 `layout=<标识>`（与 `DIFF` 行同一写法）。
- 某段没有块图时这一段不比偏移，四项都是 0（与没有表可比同理）。
- 退出码：`addroff_unknown` 与 `unknown`、`mem_unknown` 一样使退出码为 1；地址不在任何块里是工具错误，退出码 2。

### 布局字段

两边的输出表面与码流缓冲出自不同的分配，按构造就不同：

- MPP 一侧是 MPP 自己的帧缓冲槽，缺省按 `mpp_sys_dec_buf_chk_proc` 的规则对齐：RK3588 上 H.264 行距按 16 字节、高按 16 行，HEVC 行距按 64 字节、高按 8 行，VP9 行距取 256 字节的奇数倍、高按 16 行，AV1 行距按 16 字节；10 位的 AV1 按码流位深输出紧凑 10 位 [参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:324-389]。本程序经 MPI 驱动 MPP，不改这些规则：每帧的布局在 `mpp_buf_slot` 收到帧时按规则重算，应用在信息变化时给的布局不会留到下一帧 [参考: ext-src/rockchip-mpp/mpp/base/mpp_buf_slot.c:1264-1316]。
- MPP 的码流包是整个时间单元，首 tile 之前有帧头字节；载荷长度与缓冲长度都按 128 字节取整 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2107-2123]。
- 我方是解码探针的假表面与码流缓冲：行距与对齐高度按探针的选法（[解码探针的设计](../vdecprobe/design.md)的"`-dump`：固定假地址与 C 数组"一节），AV1 的 tile 数据放在 16 字节对齐处。寄存器库只把调用方给的布局写进这些字段。
- MPEG-1/2 的码流窗口也是调用方的布局：寄存器 51 的 `STREAM_LEN` 从第一片位置按 8 字节对齐的基准算到各片末尾，寄存器 122 的起始位是同一个基准窗口内的位号 [参考: docs/video/decode-regs/legacy/reference.md:234]。MPP 从它自己的包内偏移算这两个数，窗口起点不同；两边取的位置常常落在同一个 8 字节块里，这时取值相同，落不进同一块时得到不同的长度（我方不大于 MPP 的包）与不同的起始位（两边都在字节边界上）。
- MPEG-4 的码流窗口同样取调用方的缓冲：寄存器 51 的长度从 8 字节对齐的基准算到缓冲末尾，寄存器 122 的起始位是数据起点在基准之后的位号。两边的缓冲起点不同时（MPP 的第 0 个包从序列头起、我方从第一个 VOP 起），长度与起始位都可能不同，长度也不一定是我方不大于 MPP，单看一个字段的 `LEN`、`BYTE` 规则都不成立；两个字段合起来，"长度 × 8 − 起始位"是从数据起点到缓冲末尾的位数，指向码流里同一段数据时两边相等。这一类用规则 `RO_LAYOUT_WINDOW` 核对。

同一字段两边的值因此不可直接比，按数值比只会把两种分配的差别记成库的差异。比较器对这些字段改为核对"两边都描述了一块合用的缓冲"：行距与平面大小要求我方不小于 MPP（MPP 的分配就是硬件对这一帧的需要，我方的表面不能更小）；码流与缓冲长度要求我方不大于 MPP（MPP 的包多含帧头字节并按 128 取整）；码流起始位两边都按"首 tile 偏移的低 4 位 × 8"给出，要求都是 8 的倍数；长度与起始位分在两个寄存器的码流窗口（`RO_LAYOUT_WINDOW`）要求同一帧两边的长度都非 0、起始位都小于 64，且"长度 × 8 − 起始位"相等。码流窗口的规则在同一单元同一格式里恰好登记两项：掩码含 bit0 的一项是长度（单位字节），另一项是起始位（单位位）；比到其中一项时，比较器在同一帧里取两边的这两个寄存器核对，任一边缺其中一个寄存器时规则不成立，规则成立时这两个字段都记 `layout`。规则只放通这一字段：同一寄存器的其余位仍然参与比较，规则不成立时记 `unknown`。布局表的每项写出处，指向寄存器库文档里写明"这一字段取调用方的布局"的那一句。

布局项可以带条件：同一帧里两边另一个寄存器的值都要满足 `(值 & CondMask) == CondValue`，任一方缺这个偏移时条件不成立。条件让同一字段按情形适用不同的规则——两边的取值之间的关系随情形变化时（例如一边在某一段上取整块缓冲的余量、其余段取本段的缓冲），给同一寄存器登记两项、各带一种规则与一种条件，条件成立的那一项适用。同一寄存器上掩码重叠的项必须靠条件区分（至少一项带条件、两处的条件不同），布局表与已知差异表的掩码仍不重叠。

"我方不小于 MPP"一条在调用方的表面合法但比 MPP 的分配小时（例如 VP9 按 64 字节对齐的行距，MPP 取 256 字节的奇数倍）会记 `unknown`，这时按文档判读，不放宽规则。文档写明了两边取值为何不同的情形，按文档另行登记，不改这条规则：4:4:4 的 JPEG 图转 NV12 后色度行距等于亮度行距、MPP 按 4:4:4 的紧凑布局写两倍，登记为已知差异 `jpeg-nv12-uv-stride`（只在 4:4:4 上）；MPEG-4 两边的码流窗口起点不同、长度可以是我方大，按码流窗口规则 `RO_LAYOUT_WINDOW` 核对（`mpeg4-stream-window`）。

偏移布局表（`regoracle_layout.h` 的偏移布局表）是布局表的另一半：它登记地址寄存器在缓冲里的偏移由各自的分配决定、两边按构造就不同的寄存器。每一列写单元、格式号、偏移、规则、标识、理由、出处与配对寄存器（`Pair`）；偏移必须是该单元该格式可写的地址寄存器。四条规则：`RO_LAYOUT_COVER`（两边的偏移都非 0 且我方不小于 MPP）、`RO_LAYOUT_PLACE`（偏移由各自的分配决定，不比数值，规则总是成立），以及只核我方落点的 `RO_LAYOUT_SEGMAP`（我方地址在 `segmap` 块里，块内偏移按 4 KiB 对齐且不超过块大小的一半）与 `RO_LAYOUT_SURFACE_COLMV`（我方地址在某个 `surface[<i>]` 块里，块内偏移等于本帧 reg020 × 16 × 3 / 2 按 128 字节向上取整且小于块大小，即 4:2:0 数据区之后的 colmv 起点；`Pair` 非 0 时另要求本帧我方 `Pair` 寄存器的地址与 colmv 落在同一块里）。`SURFACE_COLMV` 用于单元 1 的 HEVC、H.264 与 VP9：三种格式的探针表面都是"每块一个表面，数据区之后按 128 字节对齐放该表面自己的 colmv"，三种格式的 reg020 都写亮度平面大小 / 16（[解码探针的设计](../vdecprobe/design.md)的"`-dump`：固定假地址与 C 数组"一节）。`Pair` 只用于 H.264 与 HEVC：寄存器库在这两种格式上恒以同一个表面取亮度与 colmv（当前帧的 reg130 与 reg131，参考槽 i 的 reg164+i 与 reg181+i；[H.264 的接口](../../decode-regs/h264/reference.md)第 8.4 节，[HEVC 的接口](../../decode-regs/hevc/reference.md)第 8.1 节），只核"落在某块表面的 colmv 起点"会放过"指到另一个表面的 colmv"；`Pair` 寄存器本帧没写、为 0 或不在块图里时规则不成立。VP9 不配对：reg170 是上一帧的 colmv，没有对应的亮度寄存器，三个参考的 colmv 与亮度寄存器之间另需一张映射。colmv、mv 一类的位置我方与亮度同一块、MPP 独立成块，没有大小关系可核；MPP 一侧只有文件号与偏移，看不出它指的是哪一类缓冲，能核的只有我方的落点。我方的块图由解码探针给出、块名固定（[解码探针的接口](../vdecprobe/reference.md)第 28 节），落点规则按块名与块内偏移核对，H.264、HEVC、VP9 的 colmv 与 VP9 的段图用落点规则，其余仍用 `PLACE`；色度与平面一类若出现偏移差异，两边的偏移仍有大小关系，按 `COVER` 核对。段图的上限取一半而不取恰为一半：探针按段首的尺寸把两块段图连成一块，库按本帧尺寸算每块的大小，宽高变小的帧上第二块的起点在一半之前。当前登记 75 项，32 项是 `PLACE`、2 项是 `COVER`、2 项是 `SEGMAP`、39 项是 `SURFACE_COLMV`（其中 34 项带 `Pair`）：

- H.264 与 HEVC 的当前帧 colmv（`0x20C`，`Pair` 为 `0x208`）与十六个参考的 colmv（`0x2D4`～`0x310`，第 i 项的 `Pair` 为 `0x290 + 4i`），规则 `SURFACE_COLMV`：我方在亮度、色度所在表面块的数据区之后，MPP 的 colmv 另占一块。320×240 的 HEVC 上 MPP 的偏移是 `0x0`、我方是 `0x48000`（[解码探针的设计](../vdecprobe/design.md)的"`-dump`：固定假地址与 C 数组"一节；[H.264 的接口](../../decode-regs/h264/reference.md)第 8.4 节；[HEVC 的接口](../../decode-regs/hevc/reference.md)第 1.2、8.1 节）。
- H.264 行缓冲的 `INTER_COL` 与 `FILT_COL` 的起点（`0x228`、`0x238`），规则 `COVER`：列类按帧高算，MPP 按 map unit 的高算，场图与 MBAFF 时只有帧高的一半，两类的起点因此比本库靠前，我方不小于 MPP（[公共层的缓冲布局](../../decode-regs/common/reference.md) 第 3.3 节）。
- HEVC 行缓冲的十类（`0x214`～`0x238`）：MPP 在基础系数之上另按位深、tile 数与 CTB 细化每类的大小，两边计算出的段偏移因此不同；1280×720 上 `0x238` 的 MPP 偏移是 `0x11E80`、我方是 `0x11F00`（[HEVC 的接口](../../decode-regs/hevc/reference.md) 第 1.4 节）。
- VP9 的 colmv（`0x20C`、`0x2A8`、`0x2D4`～`0x2DC`，`SURFACE_COLMV`，不配对）、概率表（`0x288`、`0x2B0`，`PLACE`）与段图（`0x2A0`、`0x2A4`，`SEGMAP`）：colmv 在探针每块表面的数据区之后，概率表与段图是调用方给的上下文块、段图块加各自的偏移，MPP 把这些块放在自己的缓冲里（[VP9 的接口](../../decode-regs/vp9/reference.md) 第 1 节与第 2.3 节）。帧内帧、容错帧与宽高变化的帧上 `0x2A0` 改指上下文块的全 0 段图区、帧内帧与容错帧上 `0x2A8` 指本帧 colmv，这两处是有意的不同，登记在地址落点的已知差异表（"已知差异"一节）。
- AV1 解码器级块与每作业块里的各段（`0x14C`、`0x154`、`0x164`、`0x16C`、`0x17C`、`0x29C`、`0x2A4`、`0x2AC`、`0x2BC`、`0x2C4`，以及 `0x2DC` 的寄存器 183 去块控制缓冲）、内部参考表面的 mv（`0x214`、`0x21C`～`0x24C`）与后处理器输出的色度（`0x520`）：各段的块内偏移由本库自定，MPP 另有自己的缓冲与输出表面（[AV1 的接口](../../decode-regs/av1/reference.md) 第 1.1～1.5 节与第 3 节）。

当前没有 `addroff_unknown`：其余地址寄存器的偏移在两边相等，或由已知差异表解释。

编码段（单元 3、格式 `0x100`）没有布局项：两边送同一份 NV12 图样、用同一个行距，编码写表里取调用方布局的尺寸与行距（`0x310`、`0x314`、`0x334`、`0x338`）两边相同，不需要按规则核对。

JPEG 编码（单元 6、格式 `0x402`）的 `0x0D4` 是从输出地址起可写的字节数，取调用方给这一段的输出缓冲容量（[JPEG 编码的设计](../../encode/jpeg/design.md) 第 107 行）。两边取法不同（同一文件第 120 行）：MPP 的第 1～3 段取各段自己的缓冲（每段约 2 字节/像素，[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:622,631]），第 0 段取整块输出缓冲减去头长。同一字段因此登记两项。

- `jpeg-enc-buf-limit`（`COVER`，不带条件）：我方的容量不小于 MPP 给这一段的需要。用于第 1～3 段与不分段的图。
- `jpeg-enc-buf-limit-first-part`（`LEN`，条件：同一帧 `0x1AC` 的低 16 位两边都是 `0xFFD0`）：第 0 段。`0x1AC` 的低 16 位是重启标记，两边都写 `0xFFD0` 加段的次序（编码库每段一个重启区间，MPP 每段记一个区间），两边都是 `0xFFD0` 即本帧的第 0 段。这一段 MPP 得到的是整块缓冲的余量，调用方的输出缓冲装得下各段时它不小于一段的容量，按 `LEN` 核对；不是第 0 段、或两边不满足"我方不大于 MPP"时仍记未解释。

## 已知差异

已知差异表在 `regoracle_known.h`，收寄存器库文档写明的、与 MPP 有意不同之处。表按寄存器、位与条件登记，不按段或帧开例外；比较器只在两边取值不同之后查表，适用的项只放通各自掩码置起的位，去掉放通的位后仍有不同的位仍记未解释。

- 掩码的含义：只覆盖文档写明的那几个位，或文档写明的整个字段（例如超时阈值 reg032 的整寄存器就是阈值字段）。同一寄存器的其余字段仍受比较。同一单元、格式与偏移可以有几项，各项的掩码不重叠，也不与布局表在同一寄存器上的字段重叠（`-selftest` 的 `known-table-wellformed` 核对）。
- 附加条件：文档写明了 MPP 一侧的取值时，用 `MppBits` 锁住它（例如超时阈值 MPP 写 `0x3FFFF`、AV1 无效参考的尺寸与缩放 MPP 留 0）；文档写明了我方的取值时用 `OursBits`；差异只在某类帧上出现时，用同一帧另一个寄存器的值做条件（AV1 寄存器 8 的 bit16 是帧内帧标志，两边对同一帧写的值相同）。附加条件把一项收窄到文档说的那种情形，例如"MPP 写 0、我方写 7"的投影参考类型在帧间帧上不放通。
- 地址项：地址寄存器只认带 `RO_KNOWN_F_ADDR_MPP_ZERO` 或 `RO_KNOWN_F_ADDR_MPP_NONZERO` 的项，各放通一个方向，一个方向不放通另一个方向。默认方向（`RO_KNOWN_F_ADDR_MPP_ZERO`）是"MPP 写 0（或没写）、我方写了非 0 地址"，用于文档写明"MPP 在这种情形下不写地址"的寄存器：H.264 的缩放表基址、AV1 帧内帧的七个参考地址。反方向（`RO_KNOWN_F_ADDR_MPP_NONZERO`）是"MPP 写了地址、我方写 0"，只用于文档写明"我方按格式或按用途不写这个地址、MPP 仍写"的寄存器：当前一项，JPEG 编码的 `0x0C8`（第三个输入平面的地址，[JPEG 编码的设计](../../encode/jpeg/design.md) 的设计选择第 8 条）。反方向能放过漏写地址的一项，因此按寄存器、按单元与格式逐项登记，不设成所有地址项的缺省。
- 地址偏移项：带 `RO_KNOWN_F_ADDR_OFF` 的项只用于地址寄存器在缓冲里的偏移，放通文档写明"两边的偏移取值本身不同"的寄存器。单元 4 的 MPEG-1/2 与 MPEG-4 的码流基址（`0x100`，本库从调用方给的 8 字节对齐的片起始基准起算，MPP 从自己的包内片起点或解析器消耗的位数起算）与 VP8 关键帧的参考地址（`0x20C`，本库写当前帧，MPP 写当前帧加宏块数）属这一类；出处见 [旧格式的设计](../../decode-regs/legacy/design.md) 的"MPEG-1/2 映像""MPEG-4 映像""VP8 映像"三节与 [旧格式的测试](../../decode-regs/legacy/testing.md)。
- 跨帧残留的位：文档写明 MPP 的某一位在初始化之后不再恢复、本库每帧重判时，用 `MppBits` 锁住 MPP 的取值、用 `OursBits` 锁住我方的取值。例如 H.264 reg021 的 bit1（错误参考的帧内模式）：MPP 只在初始化时置 1，清 0 后不再恢复（[H.264 的接口](../../decode-regs/h264/reference.md) 第 8.4 节的错误参考一条）。
- 上一帧的值：VP9 的 reg068～074 是"上一帧段 feature"，取值随调用方的 DXVA。调用方在关键帧、帧内帧与容错帧把它清 0，段关闭的帧不带新值；MPP 的解析器只清段 0 的四个使能，段 1～7 保留更早一帧的值，容错码流上两边因此不同。登记 7 项（`vp9-prev-seg-feature-cleared`），用 `OursBits` 锁住我方写 0，条件为同一帧 reg067（段 0 的四个使能与 `abs_delta`）两边都为 0：写表里没有表示本帧段功能开关的寄存器位，条件取这个能核对的最窄组合，段 0 的 reg067 不复位时仍记未解释（[VP9 的接口](../../decode-regs/vp9/reference.md) 第 2.2 节）。H.264 的 IDR 上"我方清参考表、MPP 留上一帧参考"一类（`h264-idr-stale-refs`）同属这一类。
- 出处规则：每一项的 `Source` 指向寄存器库文档里写明"这一处与 MPP 不同"或"这一取值的选择"的那一句，写文档路径与行号。技术参考手册只用来判读差异位属于哪个字段，不作登记依据。文档没写的不同不登记：那要么是缺陷，要么是缺文档，先查清是哪一种再修代码或补文档。
- 地址落点项：已知差异表另有一张地址落点表（`RoKnownPlace`），登记文档写明"我方的地址寄存器在某类帧上有意指向另一块缓冲、或与另一个寄存器同址"的差异。`RO_KNOWN_F_ADDR_OFF` 一类只放通偏移的取值，不核我方指到哪一块，改指别的块时会把"指错块"一并放过；落点表的一项因此同时锁住我方地址的落点（块名与块内偏移，或与 `SameAs` 寄存器同址）和两边都要满足的寄存器条件。条件写成"或"连接的至多 3 组、每组"且"连接的至多 2 条，每条是一个偏移的 `(值 & Mask) == Value`，至少写一组。当前 2 项，都是 VP9：`vp9-segmap-last-zero`（`0x2A0` 在 `ctx` 块偏移 40960 的全 0 段图区）与 `vp9-prev-colmv-self`（`0x2A8` 与当前帧 colmv 的 `0x20C` 同址）。文档写这两处出现在帧内帧与容错帧（前一项另含宽高变化的帧）上。条件分三组，任一组成立即成立：帧内帧一组是 reg103（`0x19C`）bit23 `intra_only` 为 1；容错帧一组是 reg075（`0x12C`）bit15 `segment_id_update` 为 1，且 reg103 bit21 `refresh_en`、bit22 `prob_save_en` 都为 0；宽高变化一组是 reg075 bit19 `size_match` 为 0，只用于 `vp9-segmap-last-zero`。三组各自对应本库写表的同一位（`vcodec_vp9.c` 的 `write_param`，取值来自 `vcodec_vp9_state.c`），MPP 写同样的位。帧内帧一组与宽高变化一组与本库的判定一一对应，没有偏宽。容错位由硬件自己从码流解析，写表里没有；容错帧上本库强制 `frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，因此 bit21、bit22 为 0 只是容错帧的必要条件。由此两项各自比文档宽的帧是：`vp9-segmap-last-zero` 多放了不容错、不是帧内帧、宽高不变、段使能并 `update_map`、`frame_parallel_decoding_mode` 为 1 且 `refresh_frame_context` 为 0 的帧；`vp9-prev-colmv-self` 多放了不容错、不是帧内帧、`frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，且段使能并 `update_map` 或宽高变化的帧。宽高变化而不容错的帧按 VP9 的设计取上一帧的 colmv，因此 `vp9-prev-colmv-self` 不取宽高变化一组。（[VP9 的设计](../../decode-regs/vp9/design.md) 的"段图轮换"与"与过去独立的帧上的上一帧段图与上一帧 colmv"两节）。
- 内存一类：已知差异表另有一张内存表（`RoKnownMem`），按单元、格式与表名登记表内的一段字节区间。区间必须落在该表的规格长度之内，同一张表的区间之间不重叠（`-selftest` 的 `known-table-wellformed` 核对）。一张表的全部不同字节都落在该表的已知区间里时记 `mem_known`，否则记 `mem_unknown`，`MEMDIFF` 只报区间外的字节。区间只放通落在区间里的字节，同一张表里有一个字节在区间外就整表记 `mem_unknown`，与寄存器一类的"掩码只覆盖文档说明的位"同一条理由。当前登记 442 项：

   - H.264 的 `spspps` 每格的第 40～42 字节（整格 48 字节；缩放表地址占 PPS 的位 56～87，即整格的第 39～42 字节，其中第 39 字节是地址的低字节，两边的值都是 0。本库写地址、MPP 写 0），256 格各一项（[H.264 的接口](../../decode-regs/h264/reference.md) 第 3、5 节）。
   - MPEG-1/2 的 `qtable` 第 128～255 字节（帧内色度与帧间色度两张；本库写满四张，MPP 只填亮度两张），MPEG-2 与 MPEG-1 各一项（[旧格式的设计](../../decode-regs/legacy/design.md) 的"MPEG-1/2 量化表"一节）。
   - JPEG 的 `table` 第 576～671 与 1088～1279 字节（第三个分量的 min code 区与值区；本库按 Cr 自己的 Td/Ta 写第三组，MPP 让第三个分量复用色度表），两项（[JPEG 的接口](../../decode-regs/jpeg/reference.md) 第 4.1 节）。
   - HEVC 的 `spspps` 每格（112 字节）第 24 字节的 bit1（PPS 位 193 `loop_filter_across_tiles_enabled_flag`），字节掩码 `0x02`、表内字节条件"同一格第 23 字节的 bit6（位 190 `tiles_enabled_flag`）两边都为 0"：tile 关闭时 DXVA 前端给 0、MPP 的解析器推断为 1，64 格各一项（[HEVC 的接口](../../decode-regs/hevc/reference.md) 第 4.2 节）。
   - HEVC 的 `rps` 第 0～127 字节的 32 个长期项（每项 4 字节）与第 128～3199 字节的 64 个短期集合（每个 48 字节），每项一个区间、带"我方为 0"：本库只写本帧要读的项、其余整项写 0，MPP 写 SPS 的整份清单，96 项（[HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.3 节）。本帧要读的那一项我方不是整项为 0，整项受比较；片头做帧间预测时被引用的那一项另按"比较口径"的"HEVC 片头帧间预测的参考集"一节比推出的集合。
   - VP8 的 `prob` 第 1～3 字节（`prob_intra`、`prob_last`、`prob_golden`），寄存器条件"reg057 的 bit14 `PIC_INTER_E` 为 0"（关键帧）：关键帧不带这三项，MPP 沿用上一帧间帧的值，一项（[旧格式的接口](../../decode-regs/legacy/reference.md) 第 9 节）。
   - H.264 的 `rps` 第 2～3 字节（第 1 个参考槽的 frame_num 折算值），"我方为 0"与寄存器条件"reg013 的 bit24 `cur_pic_is_idr` 为 1"：IDR 的参考表为空，MPP 在 IDR 解码之后才清 DPB，一项（[H.264 的接口](../../decode-regs/h264/reference.md) 第 8.5 节）。区间只取实测不同的字节。
   - HEVC 编码（单元 3、格式 `0x101`）的两块 ROI 配置块，二十项区间（`roi_base` 八项、`roi_qp` 十二项）：矩形只盖住 CTU 的一部分时两边的写法不同（[HEVC 编码的接口](../../encode/hevc-regs/reference.md) 第 13.3 节，位表见同一份的第 13.2 节）。本库逐 cu16 写自己的 QP 项与调整位，cu32、cu64 的子块取值相等时写自己的项、否则置该单元的分裂位；MPP 在只调整一部分的 CTU 上置全部十六个 cu16 的分裂位，并按第十六个块的取值写 cu8、cu32、cu64 的 QP 项。区间按本阶段的两种矩形（与 64 对齐的 P、只与 16 对齐的 Q）计算：`roi_base` 每项一段，是 CTU 31、32、61、62 各两段——第 50～53 字节（分裂位 400～424：cu8 的第 60～63 个单元、十六个 cu16、四个 cu32 与 cu64；以及调整位 425～431，即 cu8 的第 0～6 个单元）与第 63 字节（调整位 504～509：cu16 的第 79 个单元、四个 cu32 与 cu64）；`roi_qp` 的各项是同一个 CTU 里被调整的块与上层单元的 QP 项，每个 CTU 两段到四段，起点按 192 字节排。标识 `h265-roi-partial-ctu-base` 与 `h265-roi-partial-ctu-qp`，出处取上面那一节的三条。区间由脚本从矩形计算，不写成对任意图成立的规则。

   119 张表的不同字节全部落在区间里，记 `mem_known`；没有表有区间外的不同字节。

- 登记的范围：寄存器库自己的取值决定的项。文档写"由调用方给"的字段（行距、平面大小、码流长度、码流起始位、后处理行距）不进本表，按布局表的规则核对（见"比较口径"一节的"布局字段"）。文档与实测矛盾的项不登记，先查明后改库或改文档。
- 单元 4 与单元 5 的项：两个单元的启动位（VDPU121 的 reg057 bit0、rkjpegd 的 reg001 bit0）都由内核在写完其余寄存器之后最后写，库写 0、MPP 在自己的写表里置位。VDPU121 的隔行标志（reg057 bit17）库按 DXVA 的 `progressive_frame` 与场图推断、MPP 按 `!progressive_sequence`。rkjpegd 的输出转换（reg002 的 bit29～27）、表的组数（reg004 的 bit9～8、bit13～12）与三个表长（reg007 的低 5 位、bit12～8、bit21～16）由库的输出格式与按分量各自选的霍夫曼表计算，MPP 不做转换、让第三个分量复用色度表。出处见 [旧格式的设计](../../decode-regs/legacy/design.md) 与 [JPEG 的设计](../../decode-regs/jpeg/design.md) 的"设计选择"。
- 带条件的单元 4 与单元 5 的项：MPEG-2 场图的场序位（reg120 的 bit5，条件 reg057 的 bit16 `PIC_FIELDMODE_E` 为 1，`MppBits` 1、`OursBits` 0）；MPEG-1 一幅图不用的方向的 f_code（reg136 的前向两格只在 I 图、后向两格只在非 B 图放通，条件 reg057 的 bit14 `PIC_INTER_E` 与 bit15 `PIC_B_E` 为 0，`OursBits` 锁为 `0xF`）；JPEG 转 NV12 的补齐位（reg002 的 bit24，只在 reg004 的 `JPEG_MODE` 为 3 即 4:2:2 时）与色度行距（reg005 的高 16 位，只在 `JPEG_MODE` 为 5 即 4:4:4 时）。出处见 [旧格式的设计](../../decode-regs/legacy/design.md) 的"MPEG-1/2 映像"一节与 [JPEG 的设计](../../decode-regs/jpeg/design.md) 的"表缓冲与寄存器"一节。
- H.264 的 IDR：参考 POC（reg067～098）、参考信息位（reg099～102）与帧图的 POC 高位（reg200～203）在 reg013 的 bit24 `cur_pic_is_idr` 为 1 时放通，`OursBits` 锁为本库在空参考表上的取值（前两段 0、POC 高位 `0x33333333`，POC 高位另锁 MPP 为 0）：DXVA 前端在 IDR 上先清参考，MPP 在 IDR 解码之后才清 DPB（[H.264 的接口](../../decode-regs/h264/reference.md) 第 8.5 节）。
- 编码（单元 3、格式 `0x100`）的项：看门狗 `0x038` 的整寄存器就是时限，本库按一帧 16 对齐后的像素数分 50、100、200、400 毫秒四档、每毫秒 2320 个计数，MPP 每帧写同一个常量；`0x3B0` 的 `nal_ref_idc`（bit0～1）本库对作参考的帧写 3；`0x3B4` 的 `direct_8x8_inference_flag`（bit4）本库写 1、MPP 取它的 SPS 字段（跟 `transform_8x8_mode` 走），Baseline 与 Main 的段上是 0；`0x3B8` 的两个色度 QP 偏移（bit13～17 与 bit18～22）本库按宿主的参数集写 0、MPP 取它自己 PPS 的缺省 -6。后三项用 `OursBits` 锁住我方的取值。出处见 [H.264 编码的接口](../../encode/h264-regs/reference.md) 的"每帧的写表"与"参数集"两节、[H.264 编码的设计](../../encode/h264-regs/design.md) 的"每帧的写表"一节。`0x3BC` 的 `cabac_init_idc`（bit12～13）本库写 0、MPP 在 CAVLC 上写 3，文档没有写这一取值，不登记，留作未解释（判读见 [testing.md](testing.md) 的"编码段的未解释差异"一节）。HEVC 的编码（单元 3、格式 `0x101`）有四项：看门狗 `0x038` 与 `0x100` 同一理由，本库按编码宽高（8 对齐）分四档、MPP 的 HEVC 每帧写同一个负载阈值 0x1fffff；`0x034` 的读通道未完成事务的判定位（bit7）本库按与 H.264 共用的控制段在两帧都写 1、MPP 的 HEVC 只在 P 帧写 1；`0x374` 的预测运动矢量横纵范围（bit0～15）本库在帧内帧写 0、MPP 两帧都写 5 × 5；`0x103C` 的 ROI 的 QP 图模式（bit30～31）本库只在开 ROI 时写 1、MPP 的 HEVC 取配置的 `qpmap_mode`（缺省 1）。看门狗一项按整寄存器放通；其余三项里 `0x034` 与 `0x374` 用 `MppBits` 与 `OursBits` 锁住两边文档写明的取值，`0x103C` 只用 `OursBits` 锁住我方的取值。出处见 [HEVC 编码的接口](../../encode/hevc-regs/reference.md) 第 492、509、523 行与 [HEVC 编码的设计](../../encode/hevc-regs/design.md) 的"每帧的控制段与基础段"一节。HEVC 的 `0x1720`、`0x1728` 第四字节是帧内代价权重行的第 8 个值，本库与 MPP 都写 16，没有差异。
- JPEG 编码（单元 6、格式 `0x402`）的项：本库把 JPEG 头补到 8 字节的倍数、熵编码段从 8 字节对齐处写，MPP 不补齐，头与码流的分界不在 8 字节边界上时把分界之前的字节与块内的位号交给硬件。因此 `0x0CC`、`0x0D0`（输出起点之前的头余字节的高、低 32 位）与 `0x0F0` 的起始位偏移（bit21～16）本库写 0，五项里的这三处按整寄存器或那几位放通，`OursBits` 锁 0；`0x19C` 的启动位（bit0）由内核在写完其余寄存器之后最后写、库写 0，MPP 自己的写表里置 1；`0x1B4` 的片完成中断使能（bit16）本库只在非末段开（作业校验要求它与 `0x1AC` bit24 一致），MPP 分段时每段都开。出处见 [JPEG 编码的设计](../../encode/jpeg/design.md) 第 115、193、198 行（"寄存器映像"表的 `0x19C` 一行、"设计选择"表的第 1、6 条）。`0x0C8`（第三个输入平面的地址）本库按格式用不到的平面写 0、MPP 三个平面都填同一块缓冲（同一表第 8 条），按反方向的地址项 `jpeg-enc-unused-plane-addr` 登记：只有这一个寄存器、这一种单元与格式放通"MPP 非 0、我方 0"。JPEG 编码的项因此共六项。
- 当前已知差异表 125 项（其中 4 项是地址偏移类、14 项是编码段的、7 项是 VP9 上一帧段 feature 的）、地址落点表 2 项、布局表 32 项、偏移布局表 75 项、内存已知表 442 项（其中二十项是 HEVC 编码的两块 ROI 配置块）。按同一份 `vdecprobe -dump -mem` 与同一个 `<MS>` 提交完整运行（58 段），已知差异命中 714 次、布局字段 466 次、未解释 0 次；地址偏移比了 6,640 次，偏移相等 4,771 次、已知差异 94 次（地址偏移类 88 次、地址落点 6 次）、偏移布局 1,775 次、未解释 0 次；内存表两边都有 517 张，逐字节相同 398 张、不同的字节全在已知区间里 119 张、有未解释字节 0 张，只有我方有表的 17 张（H.264 的缩放表）不比。编码的十一段（112 帧）比了 153,468 次寄存器与 3,584 次地址，已知差异 347 次、未解释 10 次（都在 H.264 的 `0x3BC` 的 `cabac_init_idc`，见 [testing.md](testing.md) 的"未解释的差异"一节）；JPEG 编码的两段（5 帧）比了 920 次寄存器与 45 次地址，已知差异 21 次、布局 5 次、未解释 0 次（见同一节）；ROI 的四段（8 帧）比了 11,040 次寄存器与 256 次地址，已知差异 18 次（都是前几批的项）、未解释 0 次，十六张配置块里十二张逐字节相同、四张的不同字节全在已知区间里、偏移相等 16 次。逐项的命中次数与未解释差异的判读见 [testing.md](testing.md)。

### 已知限制：MPEG-2 场图的场序

MPP 的 m2v 解析器不读码流里的 `top_field_first`：图像结构不是帧时，它把这个位读掉不用，改按 `top_first_cnt`、`bottom_first_cnt` 两个计数推场序，两个计数相等时取"顶场在前" [参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:792-808]。判定第一场与第二场都用这个推出来的值 [参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:1151-1159][参考: ext-src/rockchip-mpp/mpp/codec/dec/m2v/m2vd_parser.c:1317-1329]。

`mpeg2-sony-ct3` 的三对场图里，第一对是顶场在前、后两对是底场在前。MPP 在第一对之后把场序推成"顶场在前"，于是第一幅底场被当成第二场；它没有前一场留下的帧槽，报 `frame alloc failed, need reset`，此后到下一幅 I 图之前的 6 幅都不起作业。这一段 MPP 只起 4 个作业。

`mpeg2-field` 同样落在这一节：8 幅全是场图，第 0 幅是顶场在前的 I 场图，之后三对场图各换一次场序，MPP 在第一对之后判错，段尾没有 I 图可复位，8 幅里只起 4 个作业，与解码探针的第 0～3 幅一一对应。

对照台对这一段的处理：

- 4 个作业仍逐寄存器比较；与解码探针的写表帧 0～3 按出现次序一一对应。作业数按段声明为 4，实际不等于 4 时判工具错误（见"段表与分包"一节的"按段声明的期望作业数"）。
- 其余 6 幅不由本程序判：MPP 没有写表可比。这 6 幅的解码正确性由解码探针的 `-mpeg2` 运行覆盖（每帧输出与参照解码器比对 CRC、PSNR，见[解码探针的设计](../vdecprobe/design.md)的"MPEG-1/2 与 MPEG-4 Part 2"一节）。
- 作业数的声明按本节处理。同一推断也落在寄存器上：场图的场序位（reg120 的 bit5 `M2_TOPFIELDFIRST_E`）本库按场对的次序写（顶场先的场对两支都写 1、底场先的两支都写 0），MPP 写它按场计数推出的那一个，[旧格式的设计](../../decode-regs/legacy/design.md)的"MPEG-1/2 映像"一节写明了这一不同，登记为已知差异 `mpeg2-field-tff`（只在场图上，条件是 reg057 的 bit16 `PIC_FIELDMODE_E`）。两边的值在"这一段码流推出来的场序与这一幅的场对次序相同"时相同（不再记差异），不同时仍按这一条放通：`mpeg2-sony-ct3` 的底场先两对与 `mpeg2-field` 的后三对属于后者。

### 已知限制：MPEG-4 的时间增量位数

`mpeg4-demo` 的 VOL 写 `vop_time_increment_resolution = 5`，按 MPEG-4 Part 2 的规则时间增量占 3 位，而这段码流的 VOP 头里时间增量实占 15 位。解码探针照参照解码器的做法，在时间增量之后的标记位不是 1 时按码流重新推出位数并沿用；MPP 的 mpg4d 解析器不重推，按 VOL 给的 3 位读。

多出来的 12 位把 VOP 头后面的字段全部移位，第 0 个 I-VOP 的 `vop_coded` 读成 0，被判成 N-VOP [参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:849-854]。I 图从未出现，`found_i_vop` 不再置起 [参考: ext-src/rockchip-mpp/mpp/codec/dec/mpg4/mpg4d_parser.c:1339-1343]，后面三个 P-VOP 也不产生任务。这一段 MPP 一个作业都不起。

对照台对这一段的处理：

- 作业数按段声明为 0，实际不是 0 时判工具错误（见"段表与分包"一节的"按段声明的期望作业数"）。0 个作业没有逐作业的 sw51 流长可断言，声明里不写流长。
- 解码探针的 4 帧写表不进比较：`-ours` 时该段 0 个作业、0 次比较。这 4 帧的解码正确性由解码探针的 `-mpeg4` 运行覆盖（每帧输出与参照解码器比对 CRC、PSNR，见[解码探针的设计](../vdecprobe/design.md)的"MPEG-1/2 与 MPEG-4 Part 2"一节）。
- 这不是寄存器取值的差异，不进已知差异表：差异来自 MPP 解析器对 VOP 头位数的取法，不是寄存器库与 MPP 对同一帧写了不同的值。

## 自测

`regoracle.exe -selftest` 不依赖 MPP：替身与 OS 层的正确性先单独证明，与 MPP 链接之后无法运行时能分清是哪一边。检查项、期望与通过时的输出见 [reference.md](reference.md)。

失败桩那一项用两个计数核对"第一次写、第二次不写"：每个桩记调用次数与写出原因行的次数，同一桩连调两次后应为 2 次调用、1 行原因。自测的每行都即时刷新，从标准输出重定向取日志时末行仍是汇总行。

## 设计选择

| 选择 | 理由 | 被否决的做法 |
|---|---|---|
| 用 VS 自带的 clang-cl 与 lld-link 在同一程序里编 MPP 与本项目 | 与 `build-tests.ps1` 同一套工具链；构造函数登记按优先级号执行，MPP 的 HAL 与解析器登记不靠链接次序；向量头可以直接包含 | MPP 一侧在 WSL 用 gcc 编、输出文本再由 Windows 一侧比较：多一份交换格式与两套环境 |
| 不引入 winpthreads 一类第三方库 | 本机没有，引入要下载；MPP 用到的 pthread 是一个小子集（互斥量、条件变量、一次初始化、线程、信号量） | 引入 winpthreads：多一个第三方依赖与 DLL |
| 替身头与 Linux 的头同名，排在包含路径最前面 | MPP 的源文件不改，`#include <unistd.h>` 一类原样生效 | 在强制包含头里给每个函数换名、再在 MPP 的头之后映射回来：映射点散落，替换出错时不易发现 |
| MPP 翻译单元里的 `access` 走 UCRT 的 `_access`，不改 MPP 源码 | `mpp_common.h` 的 `_WIN32` 分支在强制包含头之后把 `access` 定义为 `_access`，替身到不了；编进清单的 `access` 使用点只有 `osal/mpp_trace.c` 的 `ftrace` 路径探测与 `mpp/hal/common/hal_dbg.c` 的转储目录检查，两者在电脑上都不存在，两种走法都返回 −1，结果相同 | 改 MPP 源码，或在强制包含头里抢先定义 `access` 让 `mpp_common.h` 的宏重定义：前者违反"MPP 源码不改"，后者会被编译器按宏重定义处理，结果不可靠 |
| 平台替身只回答两个客户端的产品号，其余返回 0 并写原因 | 只有 `VPU_CLIENT_RKVDEC` 与 `VPU_CLIENT_AV1DEC` 的产品号有开发板实测；其余单元本程序不用，猜一个型号会让 HAL 按错误的产品号选分支 | 给每个客户端编一个产品号：HEVC 的 HAL 按产品号选硬件参考集，编错时结果无声地偏掉 |
| 不替换 `osal/mpp_soc.c`，只让替身的 `open` 读到 `rockchip,rk3588` | 芯片表里的能力掩码与各解码 HAL 的 `soc_type` 列表是同一份数据，HAL 的登记按它筛选 [参考: ext-src/rockchip-mpp/mpp/hal/mpp_hal.c:74-111] | 在假平台里另写一份芯片表：与 MPP 的版本脱节，HAL 的芯片列表对不上 |
| 设备接口的桩用弱符号 | 设备替身接管时以强符号定义同名函数，链接器用强的定义；本程序的桩不必删，也不必改本文件 | 同名强符号：链接器报重复定义，要么改 `rofake_plat.c` 的允许范围，要么另建一个只在某一单编译的文件 |
| 捕获在 `CMD_SEND` 取快照，不在 `CMD_POLL` | `CMD_SEND` 是"交给硬件的那一刻"，与内核写寄存器的时刻对应；回填状态在其后，不污染写表 | 在 `CMD_POLL` 取快照：完成状态已经写进镜像，写表里会多出程序没写的字 |
| 读回先用镜像回填整段，再按客户端的回填表写 | AV1 的 HAL 从偏移 0 读回整份寄存器结构；只写状态字会把其余读回清成 0，改变 HAL 之后的行为 | 只写状态字：AV1 的读回段其余字全成 0 |
| 回填按客户端一张"偏移 → 值"表，表与客户端登记在一处 | 解码客户端的状态字与编码客户端的完成位、码流长度与 QP 和同处一张数据，回填循环不按客户端分支（编码原则第 9 条） | 每个客户端一个状态字、编码另写一段：回填路径按客户端分支，新增一个客户端要改两处 |
| 段名与 `vdecprobe -dump` 的段名逐字相同 | 比较器按段名配对，不需要映射表；两边的段名不一致时看不出来 | 另维护一张映射表：改名时要同步两处，错配无声 |
| 用 clang-cl 编 MPP 时在 `mpp_create` 之后修配置对象的更新位 | `KmppEntry` 的位域布局在 clang 下比 GCC 宽，trie 只复制前 8 字节，更新位丢失；MPP 的源码不动，只改本程序能看到的用户态对象定义 | 用 WSL 的 GCC 编 MPP：多一套环境与交换格式；改 MPP 源码：违反"源码不改" |
| 比较器按单元可写表取偏移集合、地址判定取共享头的地址表 | 与内核、寄存器库用同一份表（`driver/video_wtab.h` 文件头："两边的结论因此相同"）；MPP 一方写的是缓冲号，靠它自己分不出哪些是地址 | 自己另列一张偏移表与地址表：与内核的可写表脱节，表外的写入会被当成差异 |
| 一方缺项按 0 比并单独计数 | 我方不写的寄存器（`0x318`、`0x31C` 一类）在作业之间取什么值由内核与复位决定，本程序看不到；按 0 比只把"一方写了非 0、另一方不写"标成差异；单独计数让读者知道有多少相符来自缺项 | 缺项直接记差异：多数寄存器两边都不写，差异表会被这类行淹没；缺项只跳过：真正的一边没有写会被漏过 |
| 已知差异只靠掩码表，不按段或帧开例外 | 例外按寄存器与位定义，与文档里"某寄存器某字段与 MPP 不同"的写法一一对应；同一寄存器的其余字段仍受比较 | 按段或帧开例外：一处例外放过的是一整段，差异不再可判读 |
| 已知差异项可以带 MPP 一侧的位、我方的位与同一帧另一寄存器的条件 | 文档常写"MPP 写某值"或"只在帧内帧上不同"，只靠掩码会把同一字段在别的情形下的差异一起放过；条件取同一帧两边都写的寄存器，不需要另读码流 | 只靠掩码：AV1 投影参考类型的一项会把帧间帧上的选参考错误一起放过 |
| 地址寄存器的已知差异按方向分两个标志，默认只放通"MPP 为 0、我方非 0"，反方向逐个登记 | 文档写明的地址差异多是"MPP 在这种情形下不写地址、本库写"；反方向大多是本库漏写地址的缺陷，但文档也写明"我方按格式或按用途不写、MPP 仍写"的一处（JPEG 编码的第三个输入平面），因此把反方向做成显式标志、只登记那一处，不设成缺省 | 地址寄存器一律不进表：文档写明的差异只能计未解释，未解释的数里混进已查明的项；按掩码放通地址寄存器：缓冲号与假地址的数值没有可比之处；把两个方向都设成缺省：漏写地址的缺陷再也不报 |
| 行距、平面大小、码流长度与起始位按布局规则核对，不比数值 | 两边的表面与码流缓冲出自不同的分配，库只写调用方给的布局；数值比较只会把两种分配的差别记成库的差异 | 让 MPP 按我方的布局分配：MPP 每收到一帧都按自己的规则重算布局，应用给的布局留不到下一帧，不改 MPP 源码做不到；把这些字段当已知差异整寄存器放通：不再核对两边是否都给了合用的缓冲 |
| 参考槽逐槽比较，只在两边有效参考的 POC 多重集相同时按配对后的槽比较 | 两边的 HAL 对 DXVA `RefPicList` 的映射逐槽相同；探针与 MPP 按同一规则填 `RefPicList`（HEVC 只收参考集里用于本帧的三组，H.264 按 8.2.4.2 排序），内置段与多数一致性码流因此逐槽相同。只在集合完全相同时换槽，集合不同的仍逐槽比较：输入的规则一旦分开会被报出来 | 一律按 POC 重排：集合本身的差异会被配对藏起来，也要另解析 `-dump` 的参考行 |
| 图像号对齐只在"作业数等于图像数且多于提交帧数"时启用 | 探针照参照解码器不解的图像（不封闭 GOP 开头的 B、N-VOP）只有要点行、没有写表；MPP 对这些图像起不起作业是 MPP 的选择，两种都合理。只认这一种确定的计数，其余计数一律报错，作业错位不会被静默重排放过 | 作业数多于帧数时一律按图像号对齐：真正的作业错位会被当成"跳过的图像"放过 |
| 地址字内的标志位按掩码当值比，地址仍只比有无 | 地址的数值两边不可比（MPP 是缓冲号、我方是假地址），标志位两边同义；分开比，地址类与标志位类差异各自可判读，标志位写错不会被"有没有写地址"掩盖 | 地址寄存器整字比：缓冲号与假地址的差别会把每一帧都记成差异；只比有无：符号偏置与分段开关写错放过去 |
