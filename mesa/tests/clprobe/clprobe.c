/*
 * gpu-win/mesa/tests/clprobe/clprobe.c：OpenCL 探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-CTS-PROBE
 *
 * 用途：不经 Khronos 加载器（缺省）或用加载器（-loader）载入一个 OpenCL 实现，列平台与设备，
 * 编一个向量加内核，读回与 CPU 参考结果逐个比对，供上板判据用。不开窗口，没有可见画面。
 *
 * 两个模式：
 *   -icd <DLL 路径>  直接用 LoadLibraryW 载入 ICD。入口分两段取：先 GetProcAddress 取
 *                    clGetExtensionFunctionAddress，再经它取 clIcdGetPlatformIDsKHR 与
 *                    clGetPlatformInfo；其余 cl* 入口从平台对象里的 ICD 分派表取（cl_icd.h 的
 *                    struct _cl_icd_dispatch）。ICD 只导出三个函数（clGetPlatformInfo、
 *                    clGetExtensionFunctionAddress、clIcdGetPlatformIDsKHR），所以核心入口只能
 *                    走分派表，这与 Khronos 加载器做的事相同。
 *   -loader          载入 OpenCL.dll，每个 cl* 入口按名字 GetProcAddress。电脑上可在注册之前试。
 *
 * 不链 OpenCL.lib：两个模式都在运行时解析入口，dumpbin /dependents 里没有 OpenCL.dll。
 *
 * 测试项（每项一行 TEST <名字> PASS|FAIL|SKIP；-platform 没有匹配时其后各项为 SKIP，-device 没有匹配时
 * devices 与其后各项为 SKIP）：
 *   load       载入模块并解析全部入口；缺哪个入口写名字。
 *   platforms  至少一个平台，打印名称、厂商、版本、profile、扩展与 CL_PLATFORM_ICD_SUFFIX_KHR。
 *   devices    至少一个设备，打印名称、类型、版本、OpenCL C 版本、扩展、最大工作组、本地内存、
 *              全局内存、计算单元数、最大内存分配。给了 -platform 或 -device 且设备报
 *              cl_khr_device_uuid 时另打一行 luid（CL_DEVICE_LUID_KHR，内存序合成高 32 位与低 32 位）；
 *              不报或两个选项都不给时不打，缺省输出保持不变。
 *   context    建上下文与命令队列，打出所用设备在平台里的下标（与 -device 选中的是同一个）。
 *   build      编入程序里的向量加内核，打印 clBuildProgram 耗时；失败打印构建日志前 20 行。
 *   vecadd     100 万元素 a+b，先送输入，跑 1 次预热与 5 次计时，读回后与 CPU 参考结果逐个比对。
 *   evquery    只在给了 -evquery 时运行（缺省不运行，缺省输出的项数不变）：入队一个约 1.5 秒的空转内核，
 *              clFlush 后等 300 ms，在内核执行期间查询 CL_EVENT_COMMAND_EXECUTION_STATUS 并注册
 *              CL_COMPLETE 回调，两次调用各须在 100 ms 内返回；内核完成后回调恰好执行一次、状态为
 *              CL_COMPLETE。用于核对队列线程执行命令期间，应用线程查询事件状态不被阻塞。
 *   multiq     只在给了 -multiq 时运行（缺省不运行，缺省输出的项数不变）：N-1 条队列循环派发一个声明
 *              __local float tmp[1024]、按工作组求和的内核，第 N 条队列循环派发短内核；每组的和与单队列
 *              的结果逐项比较。N 缺省 9，九条队列超过每块 BO 记录的上下文数（pan_bo_sync.h 的
 *              PAN_BO_SYNC_SLOTS = 8）。用于核对 BO 回缓存后的空闲判定按上下文记的读写点。
 *   writeread  只在给了 -writeread 时运行：队列 A 入队一个约 100 ms 的内核，它读缓冲 X 并把读到的值
 *              写到 Y，紧接着阻塞写 X 为新值；另 8 条队列循环派发短内核。Y 不得出现新值。用于核对
 *              写映射等的是本上下文的提交栅栏，而不只是 VM 时间线。
 *   groupfault 只在给了 -groupfault 时运行：一个故意写未映射地址（全局指针加 0x100000000）的内核使组
 *              进入故障，系统把 D3DKMT 设备置成错误态，驱动不重建上下文、按设备丢失上报。判据：故障
 *              内核与之后同一上下文再排的两个正常内核的事件都在 10 秒内以负的错误码结束（不挂住、
 *              不完成）；进程不崩溃。之后另加一步只打印、不判定：释放旧 cl_context，在同一设备上新建
 *              cl_context 与队列跑一次 addone，打一行 INFO groupfault.newctx err=<码> result=<ok|wrong|n/a>
 *              （设备丢失之后新建上下文能不能建、能不能算，供后续选恢复做法）。重建与上报的日志行程序
 *              只提示找哪一行，不判。CPU 设备上不运行。
 *   semloop    只在给了 -semloop <N> 时运行：循环建、放 N 个信号量，前后各读一次进程私有字节与句柄数，
 *              打印差值。判据由调用方按 N=1000 与 N=10000 两次运行比较，程序只判循环里的调用是否都
 *              成功，不判差值。
 *   destroyhang 只在给了 -destroyhang 时运行：起一个子进程（本 exe 加 --peer）扮演对端，它建一个
 *              可导出的信号量并导出 NT 句柄，收到父进程的 signal 命令之前不发信号；父进程按句柄导入，
 *              排一次 GPU 等待与一个作业，再在工作线程里释放程序、内核、缓冲、队列、信号量与上下文。
 *              clReleaseCommandQueue 返回时队列还没收尾：队列线程在 Queue 放下之后才退出，退出之前做
 *              flush().wait() 与 D3DKMTDestroyContext。规范要求队列上排的命令完成之后队列才删除，所以
 *              对端不发信号时队列线程不退出是符合规范的：释放开始 2 秒后只打一行 INFO（释放是否返回、
 *              本队列的线程还剩几个），不判。随后让对端发信号，对端回 peer signaled err=0 之后，
 *              10 秒内释放返回、本队列的线程都消失才算通过。本队列的线程是建队列前后两次线程号快照
 *              之差；判据按这些线程号，不按线程总数，进程里别的线程增减不影响结论。rusticl 缺省
 *              reuse_context = true 时上下文只进复用池、销毁不执行，所以本项在载入 ICD 之前把
 *              no_reuse_context 加进 RUSTICL_DEBUG。对端回不来或 err 非 0 记 FAIL（这时释放还没返回
 *              就同样以 2 退出）；发信号之后 10 秒释放仍没返回或本队列的线程还在时打印这些线程号与
 *              取栈的办法、收掉子进程，以 2 退出。
 *              建队列没有多出线程、或取不到线程列表（快照失败，或线程多到记不下）时判据退回"发信号
 *              之后释放返回"。
 *              内核是否还等在那里打一行说明（已完成、事件带错误码、clGetEventInfo 失败、clFlush 与
 *              clGetEventInfo 入口缺失这几种打 WARN），释放返回的错误码也打
 *              WARN：都不改这一项的结论，也不跳过释放。设备不报信号量扩展时只打印原因，不建信号量
 *              （llvmpipe 上建会崩）。
 *
 * platforms 那一项之后另打一行或几行 "module <全路径>"，列出本进程里文件名以 RusticlOpenCL 开头的模块。
 * 回归靠它判 x64 / x86 进程装的是哪一份实体（_x64 / _x86），不按平台名猜。
 *
 * 失败时打印一行 FAIL，写哪一步（step）、对象（object）、参数（param）与错误码（err 与名字）。
 * 同一原因只影响一项测试，不重复打出大量行；逐元素比对不一致时只打前 8 个。
 *
 * 输出末行 RESULT pass=<n> fail=<n> exit=<n>；退出码 0 = 没有 FAIL（SKIP 不算），1 = 有 FAIL，2 = destroyhang 的释放或队列线程
 * 没有收尾（对端发信号之后 10 秒仍没返回，或对端没能发信号时释放还没返回），64 = 用法错。
 *
 * 用法：clprobe -icd <DLL 路径> [-evquery] [-multiq [N]] [-writeread] [-groupfault] [-semloop <N>]
 *       [-destroyhang] [-platform <子串>] [-device <子串>]
 *       clprobe -loader [-evquery] [-multiq [N]] [-writeread] [-groupfault] [-semloop <N>] [-destroyhang]
 *       [-platform <子串>] [-device <子串>]
 *
 * -platform <子串>：只用名称含该子串的平台（ASCII 大小写不敏感）。platforms 一项在没有匹配时
 * 列出全部平台名并判失败，写 reason=no_match；平台不存在说明实现没有装上，属于安装失败。其后各项
 * 打印 TEST <名字> SKIP 与原因，不计入 pass 与 fail，退出码是 1。
 * -device <子串>：在选中的平台里只用名称含该子串的设备。没有匹配说明这台机器上没有该设备，不是
 * 被测实现的失败：写一行 SKIP step=devices … reason=no_match 并列出全部设备名，devices 与其后各项
 * 打印 TEST <名字> SKIP 与原因，不计入 pass 与 fail，没有别的失败时退出码是 0。列设备名用 devices
 * 循环里记下的名字，跳过的 OpenCLOn12 平台只写 not queried，不另查它的设备。两个都不给时行为不变，
 * 连 luid 一行也不打：那一行只随这两个选项出现，供按名称选中设备时核对选中的是哪一个。
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64|x86（clang-cl /W4 /WX，-I <源码树>\include，
 *       不链 OpenCL.lib）
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告），所以先定义成 OpenCL 3.0。 */
#define CL_TARGET_OPENCL_VERSION 300

#include <windows.h>
#include <psapi.h>
/* destroyhang 用 CreateToolhelp32Snapshot 列本进程的线程号：建队列之后才出现的线程号都消失，队列线程才退出。 */
#include <tlhelp32.h>

/* cl_khr_external_semaphore_dx_fence 与 cl_khr_external_semaphore_win32 的句柄类型常量在头文件里归在
 * beta 扩展的开关下，不定义这个宏就取不到 CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR 那几个。 */
#define CL_ENABLE_BETA_EXTENSIONS 1

#include <CL/cl.h>
#include <CL/cl_ext.h>
#include <CL/cl_icd.h>

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define PROBE_VERSION "1.1 (gpu-win, 2026-11-14)"

#define ELEM_COUNT 1000000u           /* 向量加的元素数，与工作流判据一致 */
#define LOCAL_WANT 64u                /* 期望的局部工作组；超过内核允许值时下调 */
#define KERNEL_RUNS 5                 /* 计时次数，另跑一次预热 */
#define INFO_BUF 1024                 /* 平台与设备信息字符串的缓冲 */
#define EXT_BUF 8192                  /* 扩展列表的缓冲，长列表不截断成乱码 */
#define BUILDLOG_LINES 20             /* 内核编译失败时打印的构建日志行数 */
#define MISMATCH_SHOWN 8              /* 逐个比对时打印的几个不一致 */
#define MODULE_LIST_MAX 1024u         /* 模块行的一次取量；本进程远到不了 */
#define EVQ_TARGET_MS 1500.0          /* evquery：空转内核的目标时长 */
#define EVQ_DELAY_MS 300u             /* evquery：clFlush 之后等多久再查询，使查询落在内核执行期间 */
#define EVQ_LIMIT_MS 100.0            /* evquery：查询与注册回调各自的时限 */
#define EVQ_CB_WAIT_MS 2000u          /* evquery：clWaitForEvents 返回后等回调执行的时限 */
#define MQ_QUEUES_DEFAULT 9u          /* multiq：缺省队列数，比 PAN_BO_SYNC_SLOTS（8）多一条 */
#define MQ_MAX_QUEUES 32u             /* multiq：队列数上限，超过时按用法错退出 */
#define MQ_GROUPS 64u                 /* multiq：工作组数，也是逐组比对的项目数 */
#define MQ_LOCAL 256u                 /* multiq：期望的局部大小；超过设备上限时下调 */
#define MQ_LOCAL_DECL 1024u           /* multiq：内核里 __local float tmp[1024] 的声明长度 */
#define MQ_REF_ROUNDS 3u              /* multiq：单队列参考跑几轮 */
#define MQ_ROUNDS 8u                  /* multiq：每条工作队列跑几轮 */
#define MQ_SHORT_PER_ROUND 8u         /* multiq：每轮在第 N 条队列上派发几个短内核 */
#define MQ_SHORT_ITEMS 256u           /* multiq 与 writeread：短内核的工作项数 */
#define WR_X_ITEMS 64u                /* writeread：缓冲 X 的元素数 */
#define WR_SHORT_QUEUES 8u            /* writeread：另开的短内核队列数 */
#define WR_SHORT_ROUNDS 4u            /* writeread：每条短内核队列派发几次 */
#define WR_TARGET_MS 100.0            /* writeread：读 X 的内核目标时长 */
#define WR_OLD 0x11111111u            /* writeread：X 的旧值，内核应当读到它 */
#define WR_NEW 0x22222222u            /* writeread：阻塞写写进 X 的新值 */
#define WR_SENTINEL 0xdeadbeefu       /* writeread：Y 的初值，用来发现内核没有写 */
#define GF_ITEMS 256u                 /* groupfault：两个正常内核的元素数 */
#define GF_FAULT_OFFSET 0x100000000ull /* groupfault：故意写未映射地址的偏移，内核里按字节加 */
#define GF_WAIT_MS 10000u             /* groupfault：等故障内核与两个正常内核的事件结束的上限；设备置错后
                                       * 事件应以负错误码结束，等不到或完成了都判失败，不无限挂住 */
#define GF_POLL_MS 10u                /* groupfault：轮询事件状态的间隔 */
#define SL_MAX_COUNT 1000000u         /* semloop：N 的上限，超过时按用法错退出 */
#define DH_UNSIGNALED_MS 2000u        /* destroyhang：释放开始之后、让对端发信号之前等多久；到时只打一行 INFO，
                                       * 不判：规范要求队列上排的命令完成之后队列才删除 */
#define DH_TEARDOWN_MS 10000u         /* destroyhang：对端发信号之后，释放返回与本队列的线程都退出的上限；
                                       * 超过时打印取栈的办法并以 2 退出 */
#define DH_THREADS_MAX 256u           /* destroyhang：记下的线程号上限；llvmpipe 上本进程有几十个线程 */
#define DH_PEER_WAIT_MS 10000u        /* destroyhang：等子进程写出句柄、等它回报发信号结果的上限 */
#define DH_SEMA_VALUE 1ull            /* destroyhang：父进程要等的栅栏点，也是对端发信号用的取值；对端发信号
                                       * 之前这个点到不了 */
#define DH_ITEMS 64u                  /* destroyhang：排在 GPU 等待之后的作业的元素数 */
#define DH_POLL_MS 500u               /* destroyhang：核对作业还没有完成时的轮询上限 */
#define DH_POLL_STEP_MS 10u           /* destroyhang：核对作业状态时的轮询间隔 */
#define DH_HANDLE_TYPES_MAX 16u       /* destroyhang：设备报的导入与导出句柄类型表的上限 */

/* ---- 入口类型 ------------------------------------------------------------------------------------ */
/* clCreateCommandQueue 与 clGetExtensionFunctionAddress 的 typedef 在头文件里标了 deprecated，
 * 用到会触发 -Wdeprecated-declarations（/WX 下编不过），所以这里自己写类型。 */
typedef cl_command_queue(CL_API_CALL *PFN_CreateCommandQueue)(cl_context context,
                                                             cl_device_id device,
                                                             cl_command_queue_properties properties,
                                                             cl_int *errcode_ret);
typedef void *(CL_API_CALL *PFN_GetExtensionFunctionAddress)(const char *func_name);
/* cl_khr_semaphore 的入口不在 ICD 分派表里，按名字取；平台版取地址入口是取它们的主要途径。 */
typedef void *(CL_API_CALL *PFN_GetExtensionFunctionAddressForPlatform)(cl_platform_id platform,
                                                                        const char *func_name);
/* cl_khr_semaphore 的两个入口：不在 ICD 分派表里，按名字取。 */
typedef cl_semaphore_khr(CL_API_CALL *PFN_CreateSemaphore)(cl_context context,
                                                           const cl_semaphore_properties_khr *sema_props,
                                                           cl_int *errcode_ret);
typedef cl_int(CL_API_CALL *PFN_ReleaseSemaphore)(cl_semaphore_khr sema_object);
/* destroyhang 用：按句柄导入之后排一次 GPU 等待；对端进程导出句柄。 */
typedef cl_int(CL_API_CALL *PFN_EnqueueWaitSemaphores)(cl_command_queue command_queue, cl_uint num_sema_objects,
                                                       const cl_semaphore_khr *sema_objects,
                                                       const cl_semaphore_payload_khr *sema_payload_list,
                                                       cl_uint num_events_in_wait_list,
                                                       const cl_event *event_wait_list, cl_event *event);
/* destroyhang 的对端收到 signal 命令时用它给导出的信号量发信号。参数与等待入口相同。 */
typedef PFN_EnqueueWaitSemaphores PFN_EnqueueSignalSemaphores;
typedef cl_int(CL_API_CALL *PFN_GetSemaphoreHandleForType)(cl_semaphore_khr sema_object, cl_device_id device,
                                                           cl_external_semaphore_handle_type_khr handle_type,
                                                           size_t handle_size, void *handle_ptr,
                                                           size_t *handle_size_ret);

/* 所有入口都从模块里取，程序不链 OpenCL.lib。 */
typedef struct {
    clGetPlatformInfo_fn GetPlatformInfo;
    clGetDeviceIDs_fn GetDeviceIDs;
    clGetDeviceInfo_fn GetDeviceInfo;
    clCreateContext_fn CreateContext;
    clCreateCommandQueueWithProperties_fn CreateCommandQueueWithProperties;
    PFN_CreateCommandQueue CreateCommandQueue;   /* OpenCL 1.x 的后备入口 */
    clCreateBuffer_fn CreateBuffer;
    clCreateProgramWithSource_fn CreateProgramWithSource;
    clBuildProgram_fn BuildProgram;
    clGetProgramBuildInfo_fn GetProgramBuildInfo;
    clCreateKernel_fn CreateKernel;
    clSetKernelArg_fn SetKernelArg;
    clEnqueueNDRangeKernel_fn EnqueueNDRangeKernel;
    clEnqueueWriteBuffer_fn EnqueueWriteBuffer;
    clEnqueueReadBuffer_fn EnqueueReadBuffer;
    clFinish_fn Finish;
    clReleaseKernel_fn ReleaseKernel;
    clReleaseProgram_fn ReleaseProgram;
    clReleaseMemObject_fn ReleaseMemObject;
    clReleaseCommandQueue_fn ReleaseCommandQueue;
    clReleaseContext_fn ReleaseContext;
    /* 以下只有 evquery 使用；缺少时只令 evquery 失败 */
    clFlush_fn Flush;
    clGetEventInfo_fn GetEventInfo;
    clSetEventCallback_fn SetEventCallback;
    clWaitForEvents_fn WaitForEvents;
    clReleaseEvent_fn ReleaseEvent;
} API;

/* 入口名字表：-loader 模式按名字取，也用来报告缺了哪个。 */
typedef struct {
    const char *Name;
    size_t Offset;
} ENTRY;

static const ENTRY g_entries[] = {
    {"clGetPlatformInfo", offsetof(API, GetPlatformInfo)},
    {"clGetDeviceIDs", offsetof(API, GetDeviceIDs)},
    {"clGetDeviceInfo", offsetof(API, GetDeviceInfo)},
    {"clCreateContext", offsetof(API, CreateContext)},
    {"clCreateCommandQueueWithProperties", offsetof(API, CreateCommandQueueWithProperties)},
    {"clCreateCommandQueue", offsetof(API, CreateCommandQueue)},
    {"clCreateBuffer", offsetof(API, CreateBuffer)},
    {"clCreateProgramWithSource", offsetof(API, CreateProgramWithSource)},
    {"clBuildProgram", offsetof(API, BuildProgram)},
    {"clGetProgramBuildInfo", offsetof(API, GetProgramBuildInfo)},
    {"clCreateKernel", offsetof(API, CreateKernel)},
    {"clSetKernelArg", offsetof(API, SetKernelArg)},
    {"clEnqueueNDRangeKernel", offsetof(API, EnqueueNDRangeKernel)},
    {"clEnqueueWriteBuffer", offsetof(API, EnqueueWriteBuffer)},
    {"clEnqueueReadBuffer", offsetof(API, EnqueueReadBuffer)},
    {"clFinish", offsetof(API, Finish)},
    {"clReleaseKernel", offsetof(API, ReleaseKernel)},
    {"clReleaseProgram", offsetof(API, ReleaseProgram)},
    {"clReleaseMemObject", offsetof(API, ReleaseMemObject)},
    {"clReleaseCommandQueue", offsetof(API, ReleaseCommandQueue)},
    {"clReleaseContext", offsetof(API, ReleaseContext)},
    {"clFlush", offsetof(API, Flush)},
    {"clGetEventInfo", offsetof(API, GetEventInfo)},
    {"clSetEventCallback", offsetof(API, SetEventCallback)},
    {"clWaitForEvents", offsetof(API, WaitForEvents)},
    {"clReleaseEvent", offsetof(API, ReleaseEvent)},
};

/* 向量加内核：源码嵌在程序里，避免运行时找 .cl 文件。越界的那几个工作项直接返回（n 不是局部大小的整数倍）。 */
static const char *g_vecaddSource =
    "__kernel void vecadd(__global const float *a,\n"
    "                     __global const float *b,\n"
    "                     __global float *c,\n"
    "                     const unsigned int n)\n"
    "{\n"
    "    unsigned int i = (unsigned int)get_global_id(0);\n"
    "    if (i < n)\n"
    "        c[i] = a[i] + b[i];\n"
    "}\n"
    /* evquery 的空转内核：每个工作项做 n 轮线性同余并写回结果，编译器不能删去循环 */
    "__kernel void spin(__global uint *o, const uint n)\n"
    "{\n"
    "    uint x = (uint)get_global_id(0);\n"
    "    for (uint i = 0; i < n; i++)\n"
    "        x = x * 1664525u + 1013904223u;\n"
    "    o[get_global_id(0)] = x;\n"
    "}\n";

/* multiq 与 writeread 用的内核。这两项各编一份程序，缺省路径不编它，缺省的输出与项数都不变。 */
static const char *g_multiSource =
    /* 按工作组求和。__local 数组声明 1024 个 float，使每批的共享内存块固定落在 4 KiB 档，
     * 九条队列时同一档的块会在设备级缓存里跨上下文复用。输入取 1..8 的整数，任何求和次序
     * 在 float 里都精确，逐组比对可以直接用相等。 */
    "__kernel void localsum(__global const float *in, __global float *out, const uint n)\n"
    "{\n"
    "    __local float tmp[1024];\n"
    "    uint gid = (uint)get_global_id(0);\n"
    "    uint lid = (uint)get_local_id(0);\n"
    "    uint lsize = (uint)get_local_size(0);\n"
    "    tmp[lid] = (gid < n) ? in[gid] : 0.0f;\n"
    "    barrier(CLK_LOCAL_MEM_FENCE);\n"
    "    for (uint s = lsize >> 1; s > 0; s >>= 1) {\n"
    "        if (lid < s)\n"
    "            tmp[lid] += tmp[lid + s];\n"
    "        barrier(CLK_LOCAL_MEM_FENCE);\n"
    "    }\n"
    "    if (lid == 0)\n"
    "        out[get_group_id(0)] = tmp[0];\n"
    "}\n"
    /* 短内核：只写一个元素，用来在别的队列上推进 VM 时间线 */
    "__kernel void shortk(__global uint *o, const uint n)\n"
    "{\n"
    "    uint i = (uint)get_global_id(0);\n"
    "    if (i < n)\n"
    "        o[i] = i * 2654435761u;\n"
    "}\n"
    /* 空转一段之后才读 X，读哪个元素由空转结果决定，编译器不能把这次读提到空转之前 */
    "__kernel void readx(__global const uint *x, __global uint *y, const uint n)\n"
    "{\n"
    "    uint v = (uint)get_global_id(0) + 1u;\n"
    "    for (uint k = 0; k < n; k++)\n"
    "        v = v * 1664525u + 1013904223u;\n"
    "    y[0] = x[v >> 31];\n"
    "}\n";

/* groupfault 用的内核。这一项单独编一份程序，缺省路径不编它，缺省的输出与项数都不变。 */
static const char *g_faultSource =
    /* 故意写未映射地址：全局指针按字节加 0x100000000 之后写一个值，使组发生页错误。写的是别的地址，
     * 传入的缓冲本身不被改动。 */
    "__kernel void faultwrite(__global uint *o)\n"
    "{\n"
    "    __global uint *bad = (__global uint *)((__global char *)o + 0x100000000ul);\n"
    "    bad[0] = 0xdeadbeefu;\n"
    "}\n"
    /* 正常内核：每个元素加一，用来核对重建之后同一队列还能算对 */
    "__kernel void addone(__global const uint *in, __global uint *out, const uint n)\n"
    "{\n"
    "    uint i = (uint)get_global_id(0);\n"
    "    if (i < n)\n"
    "        out[i] = in[i] + 1u;\n"
    "}\n";

/* ---- 计数与输出 ---------------------------------------------------------------------------------- */
static int g_pass;
static int g_fail;
/* destroyhang 的释放超时：主流程打完 TEST 行与 RESULT 行之后直接结束进程，不再走别的释放 */
static int g_destroyhangHung;
/* destroyhang 是否把 no_reuse_context 放进了 RUSTICL_DEBUG（见 DhSetNoReuseContext） */
static int g_dhNoReuse;

static const char *
ClErrorName(cl_int err)
{
    switch (err) {
    case CL_SUCCESS: return "CL_SUCCESS";
    case CL_DEVICE_NOT_FOUND: return "CL_DEVICE_NOT_FOUND";
    case CL_DEVICE_NOT_AVAILABLE: return "CL_DEVICE_NOT_AVAILABLE";
    case CL_COMPILER_NOT_AVAILABLE: return "CL_COMPILER_NOT_AVAILABLE";
    case CL_MEM_OBJECT_ALLOCATION_FAILURE: return "CL_MEM_OBJECT_ALLOCATION_FAILURE";
    case CL_OUT_OF_RESOURCES: return "CL_OUT_OF_RESOURCES";
    case CL_OUT_OF_HOST_MEMORY: return "CL_OUT_OF_HOST_MEMORY";
    case CL_PROFILING_INFO_NOT_AVAILABLE: return "CL_PROFILING_INFO_NOT_AVAILABLE";
    case CL_MEM_COPY_OVERLAP: return "CL_MEM_COPY_OVERLAP";
    case CL_IMAGE_FORMAT_MISMATCH: return "CL_IMAGE_FORMAT_MISMATCH";
    case CL_IMAGE_FORMAT_NOT_SUPPORTED: return "CL_IMAGE_FORMAT_NOT_SUPPORTED";
    case CL_BUILD_PROGRAM_FAILURE: return "CL_BUILD_PROGRAM_FAILURE";
    case CL_MAP_FAILURE: return "CL_MAP_FAILURE";
    case CL_MISALIGNED_SUB_BUFFER_OFFSET: return "CL_MISALIGNED_SUB_BUFFER_OFFSET";
    case CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST: return "CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST";
    case CL_COMPILE_PROGRAM_FAILURE: return "CL_COMPILE_PROGRAM_FAILURE";
    case CL_LINKER_NOT_AVAILABLE: return "CL_LINKER_NOT_AVAILABLE";
    case CL_LINK_PROGRAM_FAILURE: return "CL_LINK_PROGRAM_FAILURE";
    case CL_DEVICE_PARTITION_FAILED: return "CL_DEVICE_PARTITION_FAILED";
    case CL_KERNEL_ARG_INFO_NOT_AVAILABLE: return "CL_KERNEL_ARG_INFO_NOT_AVAILABLE";
    case CL_INVALID_VALUE: return "CL_INVALID_VALUE";
    case CL_INVALID_DEVICE_TYPE: return "CL_INVALID_DEVICE_TYPE";
    case CL_INVALID_PLATFORM: return "CL_INVALID_PLATFORM";
    case CL_INVALID_DEVICE: return "CL_INVALID_DEVICE";
    case CL_INVALID_CONTEXT: return "CL_INVALID_CONTEXT";
    case CL_INVALID_QUEUE_PROPERTIES: return "CL_INVALID_QUEUE_PROPERTIES";
    case CL_INVALID_COMMAND_QUEUE: return "CL_INVALID_COMMAND_QUEUE";
    case CL_INVALID_HOST_PTR: return "CL_INVALID_HOST_PTR";
    case CL_INVALID_MEM_OBJECT: return "CL_INVALID_MEM_OBJECT";
    case CL_INVALID_BINARY: return "CL_INVALID_BINARY";
    case CL_INVALID_BUILD_OPTIONS: return "CL_INVALID_BUILD_OPTIONS";
    case CL_INVALID_PROGRAM: return "CL_INVALID_PROGRAM";
    case CL_INVALID_PROGRAM_EXECUTABLE: return "CL_INVALID_PROGRAM_EXECUTABLE";
    case CL_INVALID_KERNEL_NAME: return "CL_INVALID_KERNEL_NAME";
    case CL_INVALID_KERNEL_DEFINITION: return "CL_INVALID_KERNEL_DEFINITION";
    case CL_INVALID_KERNEL: return "CL_INVALID_KERNEL";
    case CL_INVALID_ARG_INDEX: return "CL_INVALID_ARG_INDEX";
    case CL_INVALID_ARG_VALUE: return "CL_INVALID_ARG_VALUE";
    case CL_INVALID_ARG_SIZE: return "CL_INVALID_ARG_SIZE";
    case CL_INVALID_KERNEL_ARGS: return "CL_INVALID_KERNEL_ARGS";
    case CL_INVALID_WORK_DIMENSION: return "CL_INVALID_WORK_DIMENSION";
    case CL_INVALID_WORK_GROUP_SIZE: return "CL_INVALID_WORK_GROUP_SIZE";
    case CL_INVALID_WORK_ITEM_SIZE: return "CL_INVALID_WORK_ITEM_SIZE";
    case CL_INVALID_GLOBAL_OFFSET: return "CL_INVALID_GLOBAL_OFFSET";
    case CL_INVALID_EVENT_WAIT_LIST: return "CL_INVALID_EVENT_WAIT_LIST";
    case CL_INVALID_OPERATION: return "CL_INVALID_OPERATION";
    case CL_INVALID_BUFFER_SIZE: return "CL_INVALID_BUFFER_SIZE";
    case CL_INVALID_GLOBAL_WORK_SIZE: return "CL_INVALID_GLOBAL_WORK_SIZE";
    case CL_INVALID_PROPERTY: return "CL_INVALID_PROPERTY";
    case CL_PLATFORM_NOT_FOUND_KHR: return "CL_PLATFORM_NOT_FOUND_KHR";
    default: return "unknown";
    }
}

/* 一行失败：哪一步、对象、参数、错误码。 */
static void
FailStep(const char *step, const char *object, const char *param, cl_int err)
{
    printf("   FAIL step=%s object=%s param=%s err=%d (%s)\n", step, object, param, (int)err, ClErrorName(err));
}

/* 一行告警：信息类查询失败只记一行，不改这一项的结论。
 * 判据只看平台数、设备数与算得对不对，所以板上来一个 err=-30 不能让末行还写 fail=0。 */
static void
WarnStep(const char *step, const char *object, const char *param, cl_int err)
{
    printf("   WARN step=%s object=%s param=%s err=%d (%s) (informational)\n", step, object, param, (int)err,
           ClErrorName(err));
}

/* 一项测试的结论。 */
static void
TestResult(const char *name, int ok)
{
    printf("TEST %s %s\n", name, ok ? "PASS" : "FAIL");
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
    }
}

/* 前面的测试没过，这项跑不了：仍打印 TEST 行，计入 fail，并写原因。 */
static void
TestSkipped(const char *name, const char *why)
{
    printf("TEST %s FAIL\n", name);
    printf("   not run: %s\n", why);
    g_fail++;
}

/* 这项没有可用的平台或设备，跳过：打印 TEST 行与原因，不计入 pass 与 fail。用于 -platform 或
 * -device 没有匹配之后的各项，以及 -device 没有匹配时的 devices 一项本身。退出码只看 fail：
 * -platform 没有匹配时 platforms 一项已判失败，退出码是 1；-device 没有匹配且没有别的失败时是 0。 */
static void
TestNotRun(const char *name, const char *why)
{
    printf("TEST %s SKIP\n", name);
    printf("   not run: %s\n", why);
}

/* 末行 RESULT 与进程退出码只在这里算：hung 非 0（destroyhang 的释放没有收尾）为 2，否则有 FAIL
 * 为 1、没有为 0。打印的 exit= 与返回值是同一个值。 */
static int
FinishResult(int hung)
{
    int code = hung ? 2 : (g_fail == 0 ? 0 : 1);

    printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, code);
    return code;
}

/* 基础测试项按运行次序排列；前一项之后跑不下去时，StopFrom 为其余各项打印 TEST 行。 */
static const char *const g_baseTests[] = {"load", "platforms", "devices", "context", "build", "vecadd"};

/* 从 first 一项起（含）其余基础测试项不再运行：前面的项失败时 failed 非 0，各项记 FAIL 并计入
 * fail；筛选没有匹配时 failed 为 0，各项记 SKIP、不计数。随后打印末行，返回退出码。 */
static int
StopFrom(const char *first, int failed, const char *why)
{
    size_t i;
    int reached = 0;

    for (i = 0; i < sizeof g_baseTests / sizeof g_baseTests[0]; i++) {
        if (!reached && strcmp(g_baseTests[i], first) == 0) {
            reached = 1;
        }
        if (reached) {
            if (failed) {
                TestSkipped(g_baseTests[i], why);
            } else {
                TestNotRun(g_baseTests[i], why);
            }
        }
    }
    return FinishResult(0);
}

/* 毫秒计时，用性能计数器。频率只取一次。 */
static double
NowMs(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;

    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static void
Usage(void)
{
    printf("clprobe %s\n", PROBE_VERSION);
    printf("no window; loads an OpenCL implementation, lists platforms and devices,\n");
    printf("builds a vector-add kernel and compares 1,000,000 results with the CPU.\n");
    printf("usage:\n");
    printf("  clprobe -icd <DLL path>\n");
    printf("      load the ICD directly (LoadLibraryW) and resolve the entry points through\n");
    printf("      clGetExtensionFunctionAddress and the platform dispatch table\n");
    printf("  clprobe -loader\n");
    printf("      load OpenCL.dll (the Khronos ICD loader) and resolve every entry point by name\n");
    printf("  -evquery (with either mode)\n");
    printf("      also run evquery: while a ~1.5 s kernel executes, clGetEventInfo(EXECUTION_STATUS)\n");
    printf("      and clSetEventCallback must each return within 100 ms; the callback runs once\n");
    printf("  -multiq [N] (with either mode)\n");
    printf("      also run multiq: N-1 queues loop a per-workgroup sum kernel that declares\n");
    printf("      __local float tmp[1024], queue N loops a short kernel, and every group sum must\n");
    printf("      equal the single-queue result. N defaults to 9, one more than PAN_BO_SYNC_SLOTS (8)\n");
    printf("  -writeread (with either mode)\n");
    printf("      also run writeread: a ~100 ms kernel on queue A reads buffer X into Y, then a\n");
    printf("      blocking write sets X to a new value while 8 other queues run short kernels;\n");
    printf("      Y must keep the old value\n");
    printf("  -groupfault (with either mode, not on a CPU device)\n");
    printf("      also run groupfault: a kernel writes through a global pointer plus 0x100000000 so the\n");
    printf("      group faults and the system puts the D3DKMT device in the error state; the driver does\n");
    printf("      not rebuild the context and reports the device as lost. The fault kernel and the two\n");
    printf("      normal kernels after it must all end with a negative error code within 10 seconds (no\n");
    printf("      hang, no completion; the process must survive). It then releases the old cl_context,\n");
    printf("      creates a new one with a queue on the same device and runs one addone, printing only\n");
    printf("      an INFO line (groupfault.newctx) about whether that works\n");
    printf("  -semloop <N> (with either mode)\n");
    printf("      also run semloop: create and release N semaphores and print the change in process\n");
    printf("      private bytes and handle count. The probe does not judge the change; run it with\n");
    printf("      -semloop 1000 and -semloop 10000 and compare the two deltas\n");
    printf("  -destroyhang (with either mode, needs cl_khr_semaphore and cl_khr_external_semaphore)\n");
    printf("      also run destroyhang: a child process (this exe with --peer) creates a semaphore and\n");
    printf("      exports the handle, and signals it only when the probe asks; the probe imports the handle,\n");
    printf("      creates its own queue, queues one GPU wait and a kernel behind it, then releases the\n");
    printf("      program, the kernel, the buffers, the queue, the semaphore and the context.\n");
    printf("      clReleaseCommandQueue returns before the queue is torn down: the queue worker thread runs\n");
    printf("      flush().wait() and D3DKMTDestroyContext after the queue is dropped, and the specification\n");
    printf("      deletes a queue only after its commands complete. So 2 s after the release starts the probe\n");
    printf("      only prints an INFO line (whether the release returned, how many queue threads are left).\n");
    printf("      Then it asks the peer to signal; the peer must answer \"peer signaled err=0\" within 10 s,\n");
    printf("      and within 10 s after that the release must return and every thread that appeared when this\n");
    printf("      queue was created must be gone. If creating the queue adds no thread, or the thread list\n");
    printf("      cannot be read, the criterion falls back to the release returning after the signal. The\n");
    printf("      probe adds no_reuse_context to RUSTICL_DEBUG before it loads the ICD: with the default\n");
    printf("      reuse_context the queue context only goes into the reuse pool and D3DKMTDestroyContext never\n");
    printf("      runs. If the release or those threads do not finish within 10 s of the signal, the probe\n");
    printf("      prints the threads and how to take a stack of this process, and exits with code 2.\n");
    printf("      Whether the kernel is still waiting for the semaphore is printed as a plain line; a completed\n");
    printf("      kernel, an event with an error code, a failed clGetEventInfo, a missing clFlush or\n");
    printf("      clGetEventInfo entry point, and the error codes the releases return are printed as WARN, and\n");
    printf("      none of them changes the verdict\n");
    printf("  -platform <substring>, -device <substring> (with either mode)\n");
    printf("      use only platforms whose name contains the substring and, within them, only a device\n");
    printf("      whose name contains it (ASCII case-insensitive). When no platform matches, the probe prints\n");
    printf("      every platform name and fails the platforms test with reason=no_match (the implementation\n");
    printf("      is not installed); the tests after it print TEST <name> SKIP with the reason, are not\n");
    printf("      counted in pass or fail, and the exit code is 1. When no device matches, the probe prints\n");
    printf("      SKIP ... reason=no_match and every device name; the devices test and the tests after it\n");
    printf("      print TEST <name> SKIP with the reason, are not counted in pass or fail, and the exit code\n");
    printf("      is 0 unless another test failed. A skipped OpenCLOn12 platform is listed as not queried in\n");
    printf("      the device names. With either option a device that\n");
    printf("      reports cl_khr_device_uuid also gets a luid line, and the context line tells which device of\n");
    printf("      the platform was selected\n");
    printf("output: one TEST <name> PASS|FAIL|SKIP line per test, last line RESULT pass=<n> fail=<n> exit=<n>\n");
    printf("exit codes: 0 no test failed (SKIP does not count), 1 test failed, 2 the release or the queue thread exit in destroyhang\n");
    printf("did not finish after the peer signalled (or the peer could not signal and the release had not\n");
    printf("returned), 64 usage error\n");
}

/* ---- 入口解析 ------------------------------------------------------------------------------------ */
/* 从模块按名字取全部入口。取不到的名字逐条列出；clCreateCommandQueue 与
 * clCreateCommandQueueWithProperties 只要有一个就够，由 CreateQueue 处理。 */
static int
ResolveFromModule(HMODULE mod, API *api)
{
    size_t i;
    int missing = 0;

    memset(api, 0, sizeof *api);
    for (i = 0; i < sizeof g_entries / sizeof g_entries[0]; i++) {
        void *fn = (void *)GetProcAddress(mod, g_entries[i].Name);
        *(void **)((char *)api + g_entries[i].Offset) = fn;
        if (fn != NULL) {
            printf("   %-38s %p (module export)\n", g_entries[i].Name, fn);
        }
    }
    if (api->CreateCommandQueueWithProperties == NULL && api->CreateCommandQueue == NULL) {
        printf("   FAIL step=ResolveFromModule object=queue entry param=clCreateCommandQueueWithProperties|clCreateCommandQueue err=0 (export missing)\n");
        missing++;
    }
    /* 取不到的可选入口不算失败，其余由调用方按需检查。 */
    return missing == 0;
}

/* -icd 模式：从平台对象取 ICD 分派表（平台对象的第一个指针指向它）。
 * clGetPlatformInfo 先问 clGetExtensionFunctionAddress，其余入口只能走分派表。 */
static int
ResolveFromDispatch(API *api, cl_platform_id platform, PFN_GetExtensionFunctionAddress ext)
{
    struct _cl_icd_dispatch *const *slot = (struct _cl_icd_dispatch *const *)(const void *)platform;
    struct _cl_icd_dispatch *d;
    int missing = 0;

    memset(api, 0, sizeof *api);
    if (slot == NULL || *slot == NULL) {
        printf("   FAIL step=dispatch object=platform param=dispatch table err=0 (null dispatch table)\n");
        return 0;
    }
    d = *slot;
    api->GetDeviceIDs = d->clGetDeviceIDs;
    api->GetDeviceInfo = d->clGetDeviceInfo;
    api->CreateContext = d->clCreateContext;
    api->CreateCommandQueue = d->clCreateCommandQueue;
    api->CreateBuffer = d->clCreateBuffer;
    api->CreateProgramWithSource = d->clCreateProgramWithSource;
    api->BuildProgram = d->clBuildProgram;
    api->GetProgramBuildInfo = d->clGetProgramBuildInfo;
    api->CreateKernel = d->clCreateKernel;
    api->SetKernelArg = d->clSetKernelArg;
    api->EnqueueNDRangeKernel = d->clEnqueueNDRangeKernel;
    api->EnqueueWriteBuffer = d->clEnqueueWriteBuffer;
    api->EnqueueReadBuffer = d->clEnqueueReadBuffer;
    api->Finish = d->clFinish;
    api->ReleaseKernel = d->clReleaseKernel;
    api->ReleaseProgram = d->clReleaseProgram;
    api->ReleaseMemObject = d->clReleaseMemObject;
    api->ReleaseCommandQueue = d->clReleaseCommandQueue;
    api->ReleaseContext = d->clReleaseContext;
    api->Flush = d->clFlush;
    api->GetEventInfo = d->clGetEventInfo;
    api->SetEventCallback = d->clSetEventCallback;
    api->WaitForEvents = d->clWaitForEvents;
    api->ReleaseEvent = d->clReleaseEvent;
#ifdef CL_VERSION_2_0
    api->CreateCommandQueueWithProperties = d->clCreateCommandQueueWithProperties;
#endif
    /* clGetExtensionFunctionAddress 是平台无关的入口，ICD 与加载器都会给 clGetPlatformInfo。 */
    if (ext != NULL) {
        /* 平台无关的入口也可以从 clGetExtensionFunctionAddress 取；分派表里没有再问它。 */
        size_t i;

        for (i = 0; i < sizeof g_entries / sizeof g_entries[0]; i++) {
            if (*(void **)((char *)api + g_entries[i].Offset) == NULL) {
                *(void **)((char *)api + g_entries[i].Offset) = ext(g_entries[i].Name);
            }
        }
    }
    if (api->GetPlatformInfo == NULL) {
        api->GetPlatformInfo = d->clGetPlatformInfo;
    }
    if (api->GetPlatformInfo == NULL) {
        printf("   FAIL step=ResolveFromDispatch object=platform param=clGetPlatformInfo err=0 (null entry)\n");
        missing++;
    }
    return missing == 0;
}

/* 检查做测试要用的入口都在。缺一个就写名字，返回 0。 */
static int
CheckApi(const API *api, const char *when)
{
    static const ENTRY required[] = {
        {"clGetPlatformInfo", offsetof(API, GetPlatformInfo)},
        {"clGetDeviceIDs", offsetof(API, GetDeviceIDs)},
        {"clGetDeviceInfo", offsetof(API, GetDeviceInfo)},
        {"clCreateContext", offsetof(API, CreateContext)},
        {"clCreateBuffer", offsetof(API, CreateBuffer)},
        {"clCreateProgramWithSource", offsetof(API, CreateProgramWithSource)},
        {"clBuildProgram", offsetof(API, BuildProgram)},
        {"clGetProgramBuildInfo", offsetof(API, GetProgramBuildInfo)},
        {"clCreateKernel", offsetof(API, CreateKernel)},
        {"clSetKernelArg", offsetof(API, SetKernelArg)},
        {"clEnqueueNDRangeKernel", offsetof(API, EnqueueNDRangeKernel)},
        {"clEnqueueWriteBuffer", offsetof(API, EnqueueWriteBuffer)},
        {"clEnqueueReadBuffer", offsetof(API, EnqueueReadBuffer)},
        {"clFinish", offsetof(API, Finish)},
        {"clReleaseKernel", offsetof(API, ReleaseKernel)},
        {"clReleaseProgram", offsetof(API, ReleaseProgram)},
        {"clReleaseMemObject", offsetof(API, ReleaseMemObject)},
        {"clReleaseCommandQueue", offsetof(API, ReleaseCommandQueue)},
        {"clReleaseContext", offsetof(API, ReleaseContext)},
    };
    size_t i;
    int ok = 1;

    for (i = 0; i < sizeof required / sizeof required[0]; i++) {
        const void *fn = *(void *const *)((const char *)api + required[i].Offset);
        if (fn == NULL) {
            printf("   FAIL step=%s object=entry point param=%s err=0 (null entry)\n", when, required[i].Name);
            ok = 0;
        }
    }
    if (api->CreateCommandQueueWithProperties == NULL && api->CreateCommandQueue == NULL) {
        printf("   FAIL step=%s object=entry point param=clCreateCommandQueueWithProperties|clCreateCommandQueue err=0 (null entry)\n", when);
        ok = 0;
    }
    return ok;
}

/* 取一个扩展入口：平台的取地址入口优先，再退到 clGetExtensionFunctionAddress，最后按名字找模块导出。
 * *how 写取到的方式，取不到时写 "not found"。这些入口不放进 g_entries：放进去会改变缺省输出。 */
static void *
ResolveOptional(HMODULE mod, cl_platform_id platform, PFN_GetExtensionFunctionAddressForPlatform extPlatform,
                PFN_GetExtensionFunctionAddress ext, const char *name, const char **how)
{
    void *fn = NULL;

    if (extPlatform != NULL) {
        fn = extPlatform(platform, name);
        if (fn != NULL) {
            *how = "via clGetExtensionFunctionAddressForPlatform";
            return fn;
        }
    }
    if (ext == NULL) {
        ext = (PFN_GetExtensionFunctionAddress)(void *)GetProcAddress(mod, "clGetExtensionFunctionAddress");
    }
    if (ext != NULL) {
        fn = ext(name);
        if (fn != NULL) {
            *how = "via clGetExtensionFunctionAddress";
            return fn;
        }
    }
    fn = (void *)GetProcAddress(mod, name);
    if (fn != NULL) {
        *how = "module export";
        return fn;
    }
    *how = "not found";
    return NULL;
}

/* -icd 模式：分派表里的平台版取地址入口（clinterop 用同一个入口取扩展函数）。 */
static PFN_GetExtensionFunctionAddressForPlatform
IcdExtLookup(cl_platform_id platform)
{
    struct _cl_icd_dispatch *const *slot = (struct _cl_icd_dispatch *const *)(const void *)platform;

    if (slot == NULL || *slot == NULL) {
        return NULL;
    }
    return (PFN_GetExtensionFunctionAddressForPlatform)(void *)(*slot)->clGetExtensionFunctionAddressForPlatform;
}

/* ---- 平台与设备信息 ------------------------------------------------------------------------------ */
/* 下面几个只取来打印的信息项：失败打一行 WARN，不参与这一项的判定。 */
static int
PlatformStr(const API *api, cl_platform_id p, cl_platform_info name, const char *object, const char *param,
            char *buf, size_t cap)
{
    cl_int err;
    size_t got = 0;

    if (buf == NULL || cap == 0) {
        return 0;
    }
    buf[0] = '\0';
    err = api->GetPlatformInfo(p, name, cap, buf, &got);
    if (err != CL_SUCCESS) {
        buf[0] = '\0';
        WarnStep("clGetPlatformInfo", object, param, err);
        return 0;
    }
    buf[cap - 1] = '\0';
    return 1;
}

static int
DeviceParam(const API *api, cl_device_id dev, cl_device_info name, size_t size, void *value, const char *object,
            const char *param)
{
    cl_int err;

    err = api->GetDeviceInfo(dev, name, size, value, NULL);
    if (err != CL_SUCCESS) {
        WarnStep("clGetDeviceInfo", object, param, err);
        return 0;
    }
    return 1;
}

static int
DeviceStr(const API *api, cl_device_id dev, cl_device_info name, const char *object, const char *param, char *buf,
          size_t cap)
{
    buf[0] = '\0';
    if (!DeviceParam(api, dev, name, cap, buf, object, param)) {
        buf[0] = '\0';
        return 0;
    }
    buf[cap - 1] = '\0';
    return 1;
}

/* 设备类型位名：只列标准四位，其余按十六进制打。 */
static void
DeviceTypeStr(cl_device_type type, char *buf, size_t cap)
{
    static const struct {
        cl_device_type Bit;
        const char *Name;
    } names[] = {
        {CL_DEVICE_TYPE_DEFAULT, "DEFAULT"},
        {CL_DEVICE_TYPE_CPU, "CPU"},
        {CL_DEVICE_TYPE_GPU, "GPU"},
        {CL_DEVICE_TYPE_ACCELERATOR, "ACCELERATOR"},
        {CL_DEVICE_TYPE_CUSTOM, "CUSTOM"},
    };
    size_t i;
    size_t used = 0;

    buf[0] = '\0';
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        if ((type & names[i].Bit) == 0) {
            continue;
        }
        if (used != 0) {
            used += (size_t)snprintf(buf + used, cap - used, "|");
        }
        if (used < cap) {
            used += (size_t)snprintf(buf + used, cap - used, "%s", names[i].Name);
        }
    }
    if (used == 0) {
        snprintf(buf, cap, "0");
    }
}

/* 一处关闭文件的判法：存在且不是目录（GetFileAttributes 取不到属性时按不存在算），
 * 与驱动的 d3d12_policy_off_file_present 相同。 */
static int
D3d12OffFilePresent(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);

    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

/* 本驱动 D3D12 用户态驱动的关闭开关。D3D12 缺省打开，只有下列三处之一命中才算关，
 * 次序与判法照 docs\d3d12\loading\policy\README.md 的"D3D12 关闭开关"一节，前面的赢：
 *   1. 环境变量 RK_D3D12 恰好是 "0"（空串、"1" 与别的取值都不改变结果）；
 *   2. 文件 C:\rock5t\rk_d3d12_off.txt 存在且不是目录；
 *   3. 本程序同目录的 rk_d3d12_off.txt 存在且不是目录。驱动取 DLL 同目录的那一份，
 *      探针没有随驱动安装的 DLL，按同一判法取本 exe 所在目录。
 * 旧打开文件 C:\rock5t\rk_d3d12_on.txt 已不再改变结论，这里不读。
 * 返回 1 表示关闭：驱动会拒绝 OpenAdapter12，D3D12CreateDevice 建不出设备。 */
static int
D3d12SwitchOff(void)
{
    char env[8];
    DWORD n = GetEnvironmentVariableA("RK_D3D12", env, sizeof env);
    wchar_t path[MAX_PATH + 32];
    wchar_t *slash;
    DWORD len;

    if (n == 1 && env[0] == '0') {
        return 1;
    }
    if (D3d12OffFilePresent(L"C:\\rock5t\\rk_d3d12_off.txt")) {
        return 1;
    }
    len = GetModuleFileNameW(NULL, path, (DWORD)(sizeof path / sizeof path[0]));
    if (len == 0 || len >= sizeof path / sizeof path[0]) {
        return 0;
    }
    slash = wcsrchr(path, L'\\');
    if (slash == NULL || (size_t)(slash + 1 - path) + (sizeof L"rk_d3d12_off.txt" / sizeof(wchar_t)) >
                             sizeof path / sizeof path[0]) {
        return 0;
    }
    memcpy(slash + 1, L"rk_d3d12_off.txt", sizeof L"rk_d3d12_off.txt");
    return D3d12OffFilePresent(path);
}

/* OpenCLOn12（OpenCL 建在 D3D12 之上的实现，随兼容包 Microsoft.D3DMappingLayers 装上，经 Khronos 加载器出现）
 * 回答 CL_DEVICE_GLOBAL_MEM_SIZE 时先以 D3D_FEATURE_LEVEL_1_0_CORE 建一个 D3D12 设备；建不出时 WIL 的
 * THROW_IF_FAILED 抛出 C++ 异常，clGetDeviceInfo 只捕获 _com_error 与 std::bad_alloc，异常越出 C 接口，
 * 进程经 std::terminate、abort 与 __fastfail 以 0xC0000409 结束
 * [参考: ext-src/ms-openclon12/OpenCLOn12/src/openclon12/device.cpp 的 clGetDeviceInfo 与 Device::GetGlobalMemSize 等处]
 * [SDK: Source\10.0.26100.0\ucrt\startup\abort.cpp 的 abort 与 __fastfail 处理]。
 * 它按 DXCore 的 D3D12 核心计算属性列适配器（platform.cpp 的 Platform::Platform 构造函数）。本驱动注册了 D3D12 用户态驱动之后，DXCore
 * 就把本适配器列进这一属性；而 D3D12 关闭开关命中时，驱动拒绝 OpenAdapter12，D3D12CreateDevice 失败。
 * 这时本程序不逐项查询这个平台的设备，打印一行 SKIP 后继续其余平台，回归的 Rusticl 一段照常跑完。
 * 缺省配置（D3D12 打开）不跳过：关掉的那三处之外，平台照旧逐项查询。
 * 返回 1 表示跳过。平台名取不到时不跳过，照旧查询。 */
static int
SkipOpenClOn12(const API *api, cl_platform_id p)
{
    char name[INFO_BUF];
    size_t size = 0;

    if (api->GetPlatformInfo == NULL ||
        api->GetPlatformInfo(p, CL_PLATFORM_NAME, sizeof name, name, &size) != CL_SUCCESS || size == 0 ||
        size > sizeof name) {
        return 0;
    }
    name[size - 1] = '\0';
    if (strcmp(name, "OpenCLOn12") != 0 || !D3d12SwitchOff()) {
        return 0;
    }
    printf("SKIP platform=OpenCLOn12 reason=d3d12_switch_off (the platform creates a D3D12 device to answer "
           "CL_DEVICE_GLOBAL_MEM_SIZE)\n");
    return 1;
}

/* 子串查找，ASCII 大小写不敏感：平台名与设备名是 ASCII，逐字节折小写比较即可。
 * -platform 与 -device 用它筛选中意的平台与设备。 */
static int
ContainsNoCase(const char *hay, const char *needle)
{
    size_t nlen = strlen(needle);
    const char *p;

    if (nlen == 0) {
        return 1;
    }
    for (p = hay; *p != '\0'; p++) {
        size_t k;

        for (k = 0; k < nlen; k++) {
            unsigned char a = (unsigned char)p[k];
            unsigned char b = (unsigned char)needle[k];

            if (a == '\0') {
                return 0;
            }
            if (a >= 'A' && a <= 'Z') {
                a = (unsigned char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z') {
                b = (unsigned char)(b - 'A' + 'a');
            }
            if (a != b) {
                break;
            }
        }
        if (k == nlen) {
            return 1;
        }
    }
    return 0;
}

/* 把一段文字接到 buf 末尾（*len 是已用的长度）。放不下时截断，末尾写 "...\n" 表示有删节：换行
 * 使其后打印的 TEST 行另起一行。始终留出这 4 个字符与结尾的 '\0'，截断之后不再接。
 * -device 没有匹配时列出的设备名在 devices 循环里边查边记，靠它攒成一段再打印。 */
static void
AppendText(char *buf, size_t cap, size_t *len, const char *text)
{
    static const char cut[] = "...\n";
    size_t n = strlen(text);

    if (*len + sizeof cut > cap) {
        return;
    }
    if (*len + n + sizeof cut > cap) {
        n = cap - *len - sizeof cut;
        memcpy(buf + *len, text, n);
        memcpy(buf + *len + n, cut, sizeof cut);
        *len = cap - 1;
        return;
    }
    memcpy(buf + *len, text, n + 1);
    *len += n;
}

/* 设备的 CL_DEVICE_LUID_KHR：8 个字节按内存序，低 32 位在前。按本项目日志的写法打 "高:低"，
 * 与内核日志、kmtprobe 的 0x00000000:0x000097d3 同形。valid 取 CL_DEVICE_LUID_VALID_KHR：
 * 不置位时这个值不能当作适配器的标识，所以把 valid 原样打出。 */
static void
PrintDeviceLuid(const API *api, cl_device_id dev, const char *object)
{
    cl_uchar bytes[CL_LUID_SIZE_KHR];
    cl_bool valid = CL_FALSE;
    unsigned long long low;
    unsigned long long high;

    if (!DeviceParam(api, dev, CL_DEVICE_LUID_KHR, sizeof bytes, bytes, object, "CL_DEVICE_LUID_KHR")) {
        return;
    }
    if (api->GetDeviceInfo(dev, CL_DEVICE_LUID_VALID_KHR, sizeof valid, &valid, NULL) != CL_SUCCESS) {
        valid = CL_FALSE;
    }
    low = (unsigned long long)bytes[0] | ((unsigned long long)bytes[1] << 8) |
          ((unsigned long long)bytes[2] << 16) | ((unsigned long long)bytes[3] << 24);
    high = (unsigned long long)bytes[4] | ((unsigned long long)bytes[5] << 8) |
           ((unsigned long long)bytes[6] << 16) | ((unsigned long long)bytes[7] << 24);
    printf("   luid                 0x%08llx:0x%08llx valid=%u\n", high, low, (unsigned)(valid == CL_TRUE ? 1 : 0));
}

static void
PrintPlatform(const API *api, cl_platform_id p, unsigned idx)
{
    char object[32];
    char buf[EXT_BUF];
    char name[INFO_BUF];
    char vendor[INFO_BUF];
    char version[INFO_BUF];
    char profile[INFO_BUF];
    char suffix[INFO_BUF];

    snprintf(object, sizeof object, "platform[%u]", idx);
    PlatformStr(api, p, CL_PLATFORM_NAME, object, "CL_PLATFORM_NAME", name, sizeof name);
    PlatformStr(api, p, CL_PLATFORM_VENDOR, object, "CL_PLATFORM_VENDOR", vendor, sizeof vendor);
    PlatformStr(api, p, CL_PLATFORM_VERSION, object, "CL_PLATFORM_VERSION", version, sizeof version);
    PlatformStr(api, p, CL_PLATFORM_PROFILE, object, "CL_PLATFORM_PROFILE", profile, sizeof profile);
    /* cl_khr_icd 的 CL_PLATFORM_ICD_SUFFIX_KHR：加载器按它给平台编号，直连 ICD 时用来核对答的是谁。 */
    PlatformStr(api, p, CL_PLATFORM_ICD_SUFFIX_KHR, object, "CL_PLATFORM_ICD_SUFFIX_KHR", suffix, sizeof suffix);
    printf("%s name=%s\n", object, name);
    printf("   vendor     %s\n", vendor);
    printf("   version    %s\n", version);
    printf("   profile    %s\n", profile);
    printf("   icd suffix %s\n", suffix[0] != '\0' ? suffix : "(not reported)");
    if (PlatformStr(api, p, CL_PLATFORM_EXTENSIONS, object, "CL_PLATFORM_EXTENSIONS", buf, sizeof buf)) {
        printf("   extensions %s\n", buf);
    }
}

static void
PrintDevice(const API *api, cl_device_id dev, unsigned pidx, unsigned didx, int showLuid)
{
    char object[32];
    char buf[EXT_BUF];
    char name[INFO_BUF];
    char vendor[INFO_BUF];
    char version[INFO_BUF];
    char driver[INFO_BUF];
    char clc[INFO_BUF];
    char typeName[64];
    cl_device_type type = 0;
    cl_uint units = 0;
    size_t maxWg = 0;
    size_t itemSizes[3] = {0, 0, 0};
    cl_ulong localMem = 0;
    cl_ulong globalMem = 0;
    cl_ulong maxAlloc = 0;
    cl_uint memType = 0;

    snprintf(object, sizeof object, "device[%u.%u]", pidx, didx);
    DeviceStr(api, dev, CL_DEVICE_NAME, object, "CL_DEVICE_NAME", name, sizeof name);
    DeviceStr(api, dev, CL_DEVICE_VENDOR, object, "CL_DEVICE_VENDOR", vendor, sizeof vendor);
    DeviceStr(api, dev, CL_DEVICE_VERSION, object, "CL_DEVICE_VERSION", version, sizeof version);
    DeviceStr(api, dev, CL_DRIVER_VERSION, object, "CL_DRIVER_VERSION", driver, sizeof driver);
    printf("%s name=%s\n", object, name);
    printf("   vendor               %s\n", vendor);
    if (DeviceParam(api, dev, CL_DEVICE_TYPE, sizeof type, &type, object, "CL_DEVICE_TYPE")) {
        DeviceTypeStr(type, typeName, sizeof typeName);
        printf("   type                 %s (0x%08llx)\n", typeName, (unsigned long long)type);
    }
    printf("   version              %s\n", version);
    printf("   driver version       %s\n", driver);
    /* OpenCL C 版本：不是每台设备都有（只支持 SPIR-V 的实现没这一项），缺了写出来不算失败以外的事。 */
    if (DeviceStr(api, dev, CL_DEVICE_OPENCL_C_VERSION, object, "CL_DEVICE_OPENCL_C_VERSION", clc, sizeof clc)) {
        printf("   opencl c version     %s\n", clc);
    } else {
        printf("   opencl c version     (query failed)\n");
    }
    if (DeviceParam(api, dev, CL_DEVICE_MAX_COMPUTE_UNITS, sizeof units, &units, object, "CL_DEVICE_MAX_COMPUTE_UNITS")) {
        printf("   max compute units    %u\n", (unsigned)units);
    }
    if (DeviceParam(api, dev, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof maxWg, &maxWg, object, "CL_DEVICE_MAX_WORK_GROUP_SIZE")) {
        printf("   max work group size  %llu\n", (unsigned long long)maxWg);
    }
    if (DeviceParam(api, dev, CL_DEVICE_MAX_WORK_ITEM_SIZES, sizeof itemSizes, itemSizes, object, "CL_DEVICE_MAX_WORK_ITEM_SIZES")) {
        printf("   max work item sizes  %llu %llu %llu\n", (unsigned long long)itemSizes[0], (unsigned long long)itemSizes[1],
               (unsigned long long)itemSizes[2]);
    }
    if (DeviceParam(api, dev, CL_DEVICE_LOCAL_MEM_SIZE, sizeof localMem, &localMem, object, "CL_DEVICE_LOCAL_MEM_SIZE")) {
        if (DeviceParam(api, dev, CL_DEVICE_LOCAL_MEM_TYPE, sizeof memType, &memType, object, "CL_DEVICE_LOCAL_MEM_TYPE")) {
            printf("   local memory         %llu bytes (%s)\n", (unsigned long long)localMem,
                   memType == CL_GLOBAL ? "CL_GLOBAL" : (memType == CL_LOCAL ? "CL_LOCAL" : "unknown"));
        } else {
            printf("   local memory         %llu bytes\n", (unsigned long long)localMem);
        }
    }
    if (DeviceParam(api, dev, CL_DEVICE_GLOBAL_MEM_SIZE, sizeof globalMem, &globalMem, object, "CL_DEVICE_GLOBAL_MEM_SIZE")) {
        printf("   global memory        %llu bytes (%llu MiB)\n", (unsigned long long)globalMem,
               (unsigned long long)(globalMem / (1024ull * 1024ull)));
    }
    if (DeviceParam(api, dev, CL_DEVICE_MAX_MEM_ALLOC_SIZE, sizeof maxAlloc, &maxAlloc, object, "CL_DEVICE_MAX_MEM_ALLOC_SIZE")) {
        printf("   max mem alloc        %llu bytes\n", (unsigned long long)maxAlloc);
    }
    if (DeviceStr(api, dev, CL_DEVICE_EXTENSIONS, object, "CL_DEVICE_EXTENSIONS", buf, sizeof buf)) {
        printf("   extensions           %s\n", buf);
        /* 只有报 cl_khr_device_uuid 的设备才有 LUID 可查。这一行只随 -platform 或 -device 出现：
         * 不给选项时缺省输出保持不变（文档里的输出样例照样对得上），给了选项时用来核对
         * 按名称选中的是本 GPU 还是同名的虚拟显示器。 */
        if (showLuid && strstr(buf, "cl_khr_device_uuid") != NULL) {
            PrintDeviceLuid(api, dev, object);
        }
    }
}

/* ---- 模块行 -------------------------------------------------------------------------------------- */
/* 列出本进程里文件名以 RusticlOpenCL 开头的模块，一行一个全路径。回归用 x64 / x86 进程各自的这些行判装的是
 * 哪一份实体：64 位视图经垫片再装 _x64，x86 进程直接装 _x86，两个进程的模块名单不一样。
 * EnumProcessModules 只要一个入口，不值得为它链 psapi.lib：kernel32 从 Windows 7 起带 K32 版本，按名字取。 */
static void
PrintRusticlModules(void)
{
    typedef BOOL(WINAPI * PFN_EnumProcessModules)(HANDLE, HMODULE *, DWORD, LPDWORD);
    static const WCHAR prefix[] = L"RusticlOpenCL";
    const size_t prefixLen = sizeof prefix / sizeof prefix[0] - 1;
    HMODULE k32;
    PFN_EnumProcessModules enumModules;
    HMODULE *mods;
    DWORD needed = 0;
    size_t count;
    size_t i;
    unsigned shown = 0;
    unsigned skipped = 0;
    DWORD skippedErr = 0;

    k32 = GetModuleHandleW(L"kernel32.dll");
    enumModules = (k32 != NULL) ? (PFN_EnumProcessModules)(void *)GetProcAddress(k32, "K32EnumProcessModules") : NULL;
    if (enumModules == NULL) {
        printf("   modules: unavailable, K32EnumProcessModules not found, werr=%lu\n", (unsigned long)GetLastError());
        return;
    }
    mods = (HMODULE *)calloc(MODULE_LIST_MAX, sizeof *mods);
    if (mods == NULL) {
        printf("   modules: unavailable, out of host memory (%u entries)\n", (unsigned)MODULE_LIST_MAX);
        return;
    }
    if (!enumModules(GetCurrentProcess(), mods, (DWORD)(MODULE_LIST_MAX * sizeof *mods), &needed)) {
        printf("   modules: unavailable, K32EnumProcessModules failed, werr=%lu\n", (unsigned long)GetLastError());
        free(mods);
        return;
    }
    count = (size_t)needed / sizeof *mods;
    if (count > (size_t)MODULE_LIST_MAX) {
        printf("   modules: truncated at %u, %llu loaded\n", (unsigned)MODULE_LIST_MAX, (unsigned long long)count);
        count = (size_t)MODULE_LIST_MAX;
    }
    for (i = 0; i < count; i++) {
        WCHAR path[MAX_PATH * 2];
        DWORD n = GetModuleFileNameW(mods[i], path, (DWORD)(sizeof path / sizeof path[0]));
        const WCHAR *name;

        if (n == 0 || n >= (DWORD)(sizeof path / sizeof path[0])) {
            /* 取不到名字的模块不列，但要计数写出来：回归按这些行判装的是哪份实体，少了行得有交代 */
            if (skipped++ == 0) {
                skippedErr = GetLastError();
            }
            continue;
        }
        path[n] = L'\0';
        name = wcsrchr(path, L'\\');
        name = (name != NULL) ? name + 1 : path;
        if (_wcsnicmp(name, prefix, prefixLen) != 0) {
            continue;
        }
        printf("   module %ls\n", (const wchar_t *)path);
        shown++;
    }
    free(mods);
    if (skipped != 0) {
        printf("   modules: %u module(s) skipped, GetModuleFileNameW failed, werr=%lu\n",
               skipped, (unsigned long)skippedErr);
    }
    if (shown == 0) {
        printf("   modules: no RusticlOpenCL* module is loaded in this process\n");
    }
}

/* 内核编译失败时打印构建日志的前 BUILDLOG_LINES 行。日志可能很大，只打需要的行。 */
static void
PrintBuildLog(const API *api, cl_program program, cl_device_id dev, const char *object)
{
    size_t size = 0;
    char *log;
    cl_int err;
    unsigned line = 0;
    size_t i;

    err = api->GetProgramBuildInfo(program, dev, CL_PROGRAM_BUILD_LOG, 0, NULL, &size);
    if (err != CL_SUCCESS || size == 0) {
        FailStep("clGetProgramBuildInfo", object, "CL_PROGRAM_BUILD_LOG size", err);
        return;
    }
    log = (char *)malloc(size + 1);
    if (log == NULL) {
        printf("   buildlog not shown: out of host memory (%llu bytes)\n", (unsigned long long)size);
        return;
    }
    err = api->GetProgramBuildInfo(program, dev, CL_PROGRAM_BUILD_LOG, size, log, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetProgramBuildInfo", object, "CL_PROGRAM_BUILD_LOG body", err);
        free(log);
        return;
    }
    log[size] = '\0';
    printf("   build log (first %d lines, %llu bytes total):\n", BUILDLOG_LINES, (unsigned long long)size);
    for (i = 0; i < size && line < BUILDLOG_LINES; i++) {
        if (i == 0 || log[i - 1] == '\n') {
            size_t start = i;
            size_t end = i;
            while (end < size && log[end] != '\n') {
                end++;
            }
            printf("   | %.*s\n", (int)(end - start), log + start);
            line++;
        }
    }
    if (line == 0) {
        printf("   | (empty)\n");
    }
    free(log);
}

/* ---- 主流程 -------------------------------------------------------------------------------------- */
/* 建一条命令队列：有 clCreateCommandQueueWithProperties 就用它，否则退回 OpenCL 1.x 的入口。
 * 失败时 *errOut 是错误码，*stepOut 与 *paramOut 是失败的入口名与要打印的参数。 */
static cl_command_queue
MakeQueue(const API *api, cl_context ctx, cl_device_id dev, cl_int *errOut, const char **stepOut,
          const char **paramOut)
{
    cl_int err = CL_SUCCESS;
    cl_command_queue queue;
    cl_queue_properties props = 0;

    if (api->CreateCommandQueueWithProperties != NULL) {
        *stepOut = "clCreateCommandQueueWithProperties";
        *paramOut = "CL_QUEUE_PROPERTIES=0";
        queue = api->CreateCommandQueueWithProperties(ctx, dev, &props, &err);
    } else {
        *stepOut = "clCreateCommandQueue";
        *paramOut = "properties=0";
        queue = api->CreateCommandQueue(ctx, dev, 0, &err);
    }
    *errOut = err;
    return queue;
}

static int
RunContext(const API *api, cl_device_id dev, cl_context *ctxOut, cl_command_queue *queueOut)
{
    cl_int err = CL_SUCCESS;
    cl_context ctx;
    cl_command_queue queue;
    const char *step = NULL;
    const char *param = NULL;

    ctx = api->CreateContext(NULL, 1, &dev, NULL, NULL, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        FailStep("clCreateContext", "context", "num_devices=1 pfn_notify=NULL", err);
        return 0;
    }
    *ctxOut = ctx;
    queue = MakeQueue(api, ctx, dev, &err, &step, &param);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep(step, "command queue", param, err);
        api->ReleaseContext(ctx);
        *ctxOut = NULL;
        return 0;
    }
    *queueOut = queue;
    return 1;
}

static int
RunBuild(const API *api, cl_context ctx, cl_device_id dev, cl_program *progOut)
{
    const char *src = g_vecaddSource;
    cl_int err = CL_SUCCESS;
    cl_program program;
    double t0;
    double t1;

    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=1 source=embedded", err);
        return 0;
    }
    t0 = NowMs();
    err = api->BuildProgram(program, 1, &dev, "", NULL, NULL);
    t1 = NowMs();
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", "program:vecadd", "options=\"\"", err);
        PrintBuildLog(api, program, dev, "program:vecadd");
        api->ReleaseProgram(program);
        return 0;
    }
    printf("   build time %.1f ms (clBuildProgram)\n", t1 - t0);
    *progOut = program;
    return 1;
}

static int
RunVecadd(const API *api, cl_context ctx, cl_command_queue queue, cl_device_id dev, cl_program program)
{
    const size_t bytes = (size_t)ELEM_COUNT * sizeof(cl_float);
    cl_int err = CL_SUCCESS;
    cl_mem bufA = NULL;
    cl_mem bufB = NULL;
    cl_mem bufC = NULL;
    cl_kernel kernel = NULL;
    cl_float *a = NULL;
    cl_float *b = NULL;
    cl_float *out = NULL;
    size_t local = LOCAL_WANT;
    size_t kernelWg = 0;
    size_t global;
    unsigned i;
    unsigned run;
    double tUp;
    double tDown;
    double tCmp;
    double t0;
    double t1;
    double best = 0.0;
    double total = 0.0;
    unsigned long long mismatches = 0;
    unsigned long long shown = 0;
    int ok = 1;
    char object[32];
    char param[96];

    a = (cl_float *)malloc(bytes);
    b = (cl_float *)malloc(bytes);
    out = (cl_float *)malloc(bytes);
    if (a == NULL || b == NULL || out == NULL) {
        printf("   FAIL step=malloc object=host buffers param=3 x %llu bytes err=0 (out of host memory)\n",
               (unsigned long long)bytes);
        ok = 0;
        goto done;
    }
    for (i = 0; i < ELEM_COUNT; i++) {
        /* 取值只用有限的小数，避免非规格化数与 NaN，参考结果与设备结果可以直接比。 */
        a[i] = (cl_float)(i % 1000u) * 0.001f;
        b[i] = (cl_float)((i * 7u) % 1000u) * 0.0005f;
        out[i] = -1.0f;
    }

    bufA = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, bytes, a, &err);
    if (bufA == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:a", "size=4000000 flags=READ_ONLY|COPY_HOST_PTR", err);
        ok = 0;
        goto done;
    }
    bufB = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, bytes, b, &err);
    if (bufB == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:b", "size=4000000 flags=READ_ONLY|COPY_HOST_PTR", err);
        ok = 0;
        goto done;
    }
    bufC = api->CreateBuffer(ctx, CL_MEM_WRITE_ONLY, bytes, NULL, &err);
    if (bufC == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:c", "size=4000000 flags=WRITE_ONLY", err);
        ok = 0;
        goto done;
    }

    kernel = api->CreateKernel(program, "vecadd", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:vecadd", "name=vecadd", err);
        ok = 0;
        goto done;
    }
    /* 局部大小取设备的报值与内核允许值的较小者，再不超过期望值。 */
    err = api->GetDeviceInfo(dev, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof kernelWg, &kernelWg, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_MAX_WORK_GROUP_SIZE", err);
        ok = 0;
        goto done;
    }
    if (local > kernelWg) {
        local = kernelWg;
    }
    if (local == 0) {
        local = 1;
    }
    global = ((size_t)ELEM_COUNT + local - 1) / local * local;
    snprintf(object, sizeof object, "kernel:vecadd");
    err = api->SetKernelArg(kernel, 0, sizeof bufA, &bufA);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 1, sizeof bufB, &bufB);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 2, sizeof bufC, &bufC);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 3, sizeof(cl_uint), &(cl_uint){ELEM_COUNT});
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", object, "arg index 0..3 (bufA,bufB,bufC,n)", err);
        ok = 0;
        goto done;
    }

    /* 输入用 COPY_HOST_PTR 在 clCreateBuffer 里送了，这里只量一次上传与回读的耗时（对照用）。 */
    t0 = NowMs();
    err = api->EnqueueWriteBuffer(queue, bufA, CL_TRUE, 0, bytes, a, 0, NULL, NULL);
    if (err == CL_SUCCESS) {
        err = api->EnqueueWriteBuffer(queue, bufB, CL_TRUE, 0, bytes, b, 0, NULL, NULL);
    }
    err = (err == CL_SUCCESS) ? api->Finish(queue) : err;
    t1 = NowMs();
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueWriteBuffer", "buffer:a|b", "size=4000000 blocking=CL_TRUE", err);
        ok = 0;
        goto done;
    }
    tUp = t1 - t0;

    printf("   N=%u elements, global=%llu local=%llu groups=%llu\n", (unsigned)ELEM_COUNT, (unsigned long long)global,
           (unsigned long long)local, (unsigned long long)(global / local));
    printf("   upload 2 x %llu bytes in %.1f ms\n", (unsigned long long)bytes, tUp);

    /* 预热一次，结果不计时也不比对；之后跑 KERNEL_RUNS 次计时。 */
    for (run = 0; run <= KERNEL_RUNS; run++) {
        t0 = NowMs();
        err = api->EnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, &local, 0, NULL, NULL);
        if (err == CL_SUCCESS) {
            err = api->Finish(queue);
        }
        t1 = NowMs();
        if (err != CL_SUCCESS) {
            /* 局部大小按设备报的值下调过，这里打实际送进去的两个数，不写常量。 */
            snprintf(param, sizeof param, "dim=1 global=%llu local=%llu", (unsigned long long)global,
                     (unsigned long long)local);
            FailStep("clEnqueueNDRangeKernel", object, param, err);
            ok = 0;
            goto done;
        }
        if (run == 0) {
            continue;
        }
        printf("   run %u: %.2f ms\n", run, t1 - t0);
        total += t1 - t0;
        if (run == 1 || t1 - t0 < best) {
            best = t1 - t0;
        }
    }
    printf("   kernel time min=%.2f ms avg=%.2f ms (%d runs)\n", best, total / KERNEL_RUNS, KERNEL_RUNS);

    t0 = NowMs();
    err = api->EnqueueReadBuffer(queue, bufC, CL_TRUE, 0, bytes, out, 0, NULL, NULL);
    t1 = NowMs();
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueReadBuffer", "buffer:c", "size=4000000 blocking=CL_TRUE", err);
        ok = 0;
        goto done;
    }
    tDown = t1 - t0;

    /* CPU 参考结果，逐个比对。 */
    t0 = NowMs();
    for (i = 0; i < ELEM_COUNT; i++) {
        cl_float expect = a[i] + b[i];
        if (out[i] != expect) {
            if (shown < (unsigned long long)MISMATCH_SHOWN) {
                printf("   mismatch index=%u got=%.9g expect=%.9g a=%.9g b=%.9g\n", (unsigned)i, (double)out[i],
                       (double)expect, (double)a[i], (double)b[i]);
                shown++;
            }
            mismatches++;
        }
    }
    t1 = NowMs();
    tCmp = t1 - t0;

    printf("   readback %.1f ms, compare %.1f ms\n", tDown, tCmp);
    printf("   sample out[0]=%.9g out[1]=%.9g out[%u]=%.9g\n", (double)out[0], (double)out[1], (unsigned)(ELEM_COUNT - 1),
           (double)out[ELEM_COUNT - 1]);
    printf("   mismatches %llu of %u\n", mismatches, (unsigned)ELEM_COUNT);
    if (mismatches != 0) {
        printf("   FAIL step=compare object=result buffer param=1000000 elements err=0 (result mismatch)\n");
        ok = 0;
    }

done:
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (bufC != NULL) {
        api->ReleaseMemObject(bufC);
    }
    if (bufB != NULL) {
        api->ReleaseMemObject(bufB);
    }
    if (bufA != NULL) {
        api->ReleaseMemObject(bufA);
    }
    if (out != NULL) {
        free(out);
    }
    if (b != NULL) {
        free(b);
    }
    if (a != NULL) {
        free(a);
    }
    return ok;
}

/* ---- evquery ------------------------------------------------------------------------------------- */
/* 回调在驱动的线程上执行，计数与状态用原子操作写 */
static volatile LONG g_evqCbCount;
static volatile LONG g_evqCbStatus;

static void CL_CALLBACK
EvqCallback(cl_event ev, cl_int status, void *user)
{
    (void)ev;
    (void)user;
    InterlockedExchange(&g_evqCbStatus, (LONG)status);
    InterlockedIncrement(&g_evqCbCount);
}

/* 以 n 轮跑一次 spin 并等完成，返回耗时（毫秒）；失败时写 FAIL 行并返回负数 */
static double
EvqRunOnce(const API *api, cl_command_queue queue, cl_kernel kernel, size_t global, cl_uint n)
{
    cl_int err;
    double t0;
    char param[64];

    snprintf(param, sizeof param, "global=%llu n=%u", (unsigned long long)global, (unsigned)n);
    err = api->SetKernelArg(kernel, 1, sizeof n, &n);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:spin", "arg index 1 (n)", err);
        return -1.0;
    }
    t0 = NowMs();
    err = api->EnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, NULL, 0, NULL, NULL);
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueNDRangeKernel", "kernel:spin", param, err);
        return -1.0;
    }
    return NowMs() - t0;
}

static int
RunEvquery(const API *api, cl_context ctx, cl_command_queue queue, cl_program program)
{
    const size_t global = 256;
    cl_int err = CL_SUCCESS;
    cl_mem buf = NULL;
    cl_kernel kernel = NULL;
    cl_event ev = NULL;
    cl_int stQuery = 0;
    cl_int stFinal = 0;
    cl_uint n = 1u << 16;
    double t = 0.0;
    double scaled;
    double tFlush;
    double tQuery;
    double tCb;
    double tWait;
    LONG cbCount;
    unsigned waited = 0;
    int ok = 1;
    char param[96];

    if (api->Flush == NULL || api->GetEventInfo == NULL || api->SetEventCallback == NULL ||
        api->WaitForEvents == NULL || api->ReleaseEvent == NULL) {
        printf("   FAIL step=resolve object=entry point param=clFlush|clGetEventInfo|clSetEventCallback|"
               "clWaitForEvents|clReleaseEvent err=0 (null entry)\n");
        return 0;
    }
    buf = api->CreateBuffer(ctx, CL_MEM_WRITE_ONLY, global * sizeof(cl_uint), NULL, &err);
    if (buf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:spin", "size=1024 flags=WRITE_ONLY", err);
        ok = 0;
        goto done;
    }
    kernel = api->CreateKernel(program, "spin", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:spin", "name=spin", err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof buf, &buf);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:spin", "arg index 0 (o)", err);
        ok = 0;
        goto done;
    }

    /* 定标：轮数每次乘 4，直到一次至少 50 ms，再按比例放大到目标时长；设备快慢不同，不写死轮数 */
    for (;;) {
        t = EvqRunOnce(api, queue, kernel, global, n);
        if (t < 0.0) {
            ok = 0;
            goto done;
        }
        if (t >= 50.0 || n >= (1u << 30)) {
            break;
        }
        n *= 4u;
    }
    scaled = (double)n * EVQ_TARGET_MS / (t > 0.0 ? t : 1.0);
    printf("   calibration n=%u took %.1f ms\n", (unsigned)n, t);
    n = (scaled >= 4294967295.0) ? 0xffffffffu : (cl_uint)scaled;
    err = api->SetKernelArg(kernel, 1, sizeof n, &n);
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:spin", "arg index 1 (n)", err);
        ok = 0;
        goto done;
    }

    g_evqCbCount = 0;
    g_evqCbStatus = 1;
    snprintf(param, sizeof param, "global=%llu n=%u", (unsigned long long)global, (unsigned)n);
    err = api->EnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, NULL, 0, NULL, &ev);
    if (err == CL_SUCCESS) {
        err = api->Flush(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueNDRangeKernel+clFlush", "kernel:spin", param, err);
        ok = 0;
        goto done;
    }
    tFlush = NowMs();
    Sleep(EVQ_DELAY_MS);

    /* 两次调用都发生在内核执行期间：各自计时 */
    t = NowMs();
    err = api->GetEventInfo(ev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof stQuery, &stQuery, NULL);
    tQuery = NowMs() - t;
    if (err != CL_SUCCESS) {
        FailStep("clGetEventInfo", "event:spin", "CL_EVENT_COMMAND_EXECUTION_STATUS", err);
        ok = 0;
    }
    t = NowMs();
    err = api->SetEventCallback(ev, CL_COMPLETE, EvqCallback, NULL);
    tCb = NowMs() - t;
    if (err != CL_SUCCESS) {
        FailStep("clSetEventCallback", "event:spin", "CL_COMPLETE", err);
        ok = 0;
    }

    err = api->WaitForEvents(1, &ev);
    tWait = NowMs() - tFlush;
    if (err != CL_SUCCESS) {
        FailStep("clWaitForEvents", "event:spin", "num_events=1", err);
        ok = 0;
    }
    /* 驱动先唤醒等待者、后执行回调，所以等待返回后再给回调一段时间 */
    while (g_evqCbCount == 0 && waited < EVQ_CB_WAIT_MS) {
        Sleep(10);
        waited += 10;
    }
    /* 再等一小段，多执行的回调也能计入 */
    Sleep(50);
    cbCount = g_evqCbCount;
    err = api->GetEventInfo(ev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof stFinal, &stFinal, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetEventInfo", "event:spin", "CL_EVENT_COMMAND_EXECUTION_STATUS (after wait)", err);
        ok = 0;
    }

    printf("   kernel n=%u: flush to complete %.1f ms\n", (unsigned)n, tWait);
    printf("   after %u ms: clGetEventInfo returned status %d in %.2f ms, clSetEventCallback returned in %.2f ms\n",
           EVQ_DELAY_MS, (int)stQuery, tQuery, tCb);
    printf("   callback count %ld status %ld, final status %d\n", (long)cbCount, (long)g_evqCbStatus, (int)stFinal);

    if (stQuery == CL_COMPLETE) {
        printf("   FAIL step=clGetEventInfo object=event:spin param=after %u ms err=0 (the kernel completed before "
               "the query, so the query did not overlap the kernel)\n",
               EVQ_DELAY_MS);
        ok = 0;
    }
    if (tQuery > EVQ_LIMIT_MS) {
        printf("   FAIL step=clGetEventInfo object=event:spin param=limit %.0f ms err=0 (took %.1f ms while the "
               "kernel executed)\n",
               EVQ_LIMIT_MS, tQuery);
        ok = 0;
    }
    if (tCb > EVQ_LIMIT_MS) {
        printf("   FAIL step=clSetEventCallback object=event:spin param=limit %.0f ms err=0 (took %.1f ms while the "
               "kernel executed)\n",
               EVQ_LIMIT_MS, tCb);
        ok = 0;
    }
    if (cbCount != 1 || g_evqCbStatus != CL_COMPLETE || stFinal != CL_COMPLETE) {
        printf("   FAIL step=callback object=event:spin param=CL_COMPLETE err=0 (want count 1, callback status 0 "
               "and final status 0)\n");
        ok = 0;
    }

done:
    if (ev != NULL) {
        api->ReleaseEvent(ev);
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (buf != NULL) {
        api->ReleaseMemObject(buf);
    }
    return ok;
}

/* ---- multiq、writeread 与 groupfault 的公共部分 ------------------------------------------------------ */
/* 编一份内嵌源码。object 用在失败行里，what 写在成功那一行的括号里。失败时打印构建日志，返回 0。 */
static int
BuildSource(const API *api, cl_context ctx, cl_device_id dev, const char *src, const char *object, const char *what,
            cl_program *progOut)
{
    cl_int err = CL_SUCCESS;
    cl_program program;
    double t0;
    double t1;

    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", object, "count=1 source=embedded", err);
        return 0;
    }
    t0 = NowMs();
    err = api->BuildProgram(program, 1, &dev, "", NULL, NULL);
    t1 = NowMs();
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", object, "options=\"\"", err);
        PrintBuildLog(api, program, dev, object);
        api->ReleaseProgram(program);
        return 0;
    }
    printf("   build time %.1f ms (clBuildProgram%s)\n", t1 - t0, what);
    *progOut = program;
    return 1;
}

/* multiq 与 writeread 用的那份程序。 */
static int
BuildExtra(const API *api, cl_context ctx, cl_device_id dev, cl_program *progOut)
{
    return BuildSource(api, ctx, dev, g_multiSource, "program:extra", ", localsum|shortk|readx", progOut);
}

/* ---- multiq -------------------------------------------------------------------------------------- */
/* N-1 条队列循环派发按工作组求和的内核，第 N 条队列循环派发短内核。同一块共享内存档的 BO 会在设备级
 * 缓存里跨上下文复用，核的是 BO 回缓存后的空闲判定按上下文记的读写点（pan_bo_sync.h）。每组的和与
 * 单队列的结果逐项比较。 */
static int
RunMultiq(const API *api, cl_context ctx, cl_device_id dev, cl_program program, cl_command_queue refQueue,
          unsigned nQueues)
{
    const size_t groups = MQ_GROUPS;
    cl_int err = CL_SUCCESS;
    size_t local = MQ_LOCAL;
    size_t maxWg = 0;
    cl_ulong localMem = 0;
    size_t global;
    size_t inBytes;
    size_t outBytes;
    cl_uint nElem;
    cl_uint nShort = MQ_SHORT_ITEMS;
    size_t shortGlobal = MQ_SHORT_ITEMS;
    cl_mem bufIn = NULL;
    cl_mem bufOut[MQ_MAX_QUEUES];
    cl_mem bufSink = NULL;
    cl_kernel kSum = NULL;
    cl_kernel kShort = NULL;
    cl_command_queue queues[MQ_MAX_QUEUES];
    cl_float *in = NULL;
    cl_float *expect = NULL;
    cl_float *ref = NULL;
    cl_float *got = NULL;
    unsigned workers = nQueues - 1u;
    unsigned q;
    unsigned r;
    unsigned s;
    unsigned g;
    unsigned long long compared = 0;
    unsigned long long mismatches = 0;
    unsigned long long shown = 0;
    int ok = 1;
    char object[48];
    char param[128];

    memset(bufOut, 0, sizeof bufOut);
    memset(queues, 0, sizeof queues);

    /* 内核声明 __local float tmp[1024]，设备要至少 4 KiB 局部内存 */
    err = api->GetDeviceInfo(dev, CL_DEVICE_LOCAL_MEM_SIZE, sizeof localMem, &localMem, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_LOCAL_MEM_SIZE", err);
        return 0;
    }
    if (localMem < (cl_ulong)(MQ_LOCAL_DECL * sizeof(cl_float))) {
        snprintf(param, sizeof param, "CL_DEVICE_LOCAL_MEM_SIZE=%llu need=%llu", (unsigned long long)localMem,
                 (unsigned long long)(MQ_LOCAL_DECL * sizeof(cl_float)));
        printf("   FAIL step=clGetDeviceInfo object=device param=%s err=0 (kernel:localsum declares __local float "
               "tmp[1024])\n",
               param);
        return 0;
    }
    err = api->GetDeviceInfo(dev, CL_DEVICE_MAX_WORK_GROUP_SIZE, sizeof maxWg, &maxWg, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_MAX_WORK_GROUP_SIZE", err);
        return 0;
    }
    while (local > maxWg && local > 1) {
        local >>= 1;
    }
    global = groups * local;
    inBytes = global * sizeof(cl_float);
    outBytes = groups * sizeof(cl_float);
    nElem = (cl_uint)global;

    in = (cl_float *)malloc(inBytes);
    expect = (cl_float *)malloc(outBytes);
    ref = (cl_float *)malloc(outBytes);
    got = (cl_float *)malloc(outBytes);
    if (in == NULL || expect == NULL || ref == NULL || got == NULL) {
        printf("   FAIL step=malloc object=host buffers param=in %llu bytes out %llu bytes each err=0 (out of host "
               "memory)\n",
               (unsigned long long)inBytes, (unsigned long long)outBytes);
        ok = 0;
        goto done;
    }
    /* 输入取 1..8 的整数：任何求和次序在 float 里都精确，逐组比对用相等即可 */
    for (g = 0; g < groups; g++) {
        size_t i;
        cl_float sum = 0.0f;

        for (i = 0; i < local; i++) {
            size_t idx = (size_t)g * local + i;

            in[idx] = (cl_float)((idx % 8u) + 1u);
            sum += in[idx];
        }
        expect[g] = sum;
    }

    bufIn = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, inBytes, in, &err);
    if (bufIn == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_ONLY|COPY_HOST_PTR", (unsigned long long)inBytes);
        FailStep("clCreateBuffer", "buffer:multiq in", param, err);
        ok = 0;
        goto done;
    }
    for (q = 0; q < workers; q++) {
        snprintf(object, sizeof object, "buffer:multiq out[%u]", q);
        bufOut[q] = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, outBytes, NULL, &err);
        if (bufOut[q] == NULL || err != CL_SUCCESS) {
            snprintf(param, sizeof param, "size=%llu flags=READ_WRITE", (unsigned long long)outBytes);
            FailStep("clCreateBuffer", object, param, err);
            ok = 0;
            goto done;
        }
    }
    bufSink = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, (size_t)MQ_SHORT_ITEMS * sizeof(cl_uint), NULL, &err);
    if (bufSink == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_WRITE",
                 (unsigned long long)((size_t)MQ_SHORT_ITEMS * sizeof(cl_uint)));
        FailStep("clCreateBuffer", "buffer:multiq sink", param, err);
        ok = 0;
        goto done;
    }
    kSum = api->CreateKernel(program, "localsum", &err);
    if (kSum == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:localsum", "name=localsum", err);
        ok = 0;
        goto done;
    }
    kShort = api->CreateKernel(program, "shortk", &err);
    if (kShort == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:shortk", "name=shortk", err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kShort, 0, sizeof bufSink, &bufSink);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kShort, 1, sizeof nShort, &nShort);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:shortk", "arg index 0..1 (o,n)", err);
        ok = 0;
        goto done;
    }

    /* 单队列参考：同一输入跑 MQ_REF_ROUNDS 轮，每轮读回与 CPU 参考结果逐组比对，结果留作参考 */
    err = api->SetKernelArg(kSum, 0, sizeof bufIn, &bufIn);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kSum, 1, sizeof bufOut[0], &bufOut[0]);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kSum, 2, sizeof nElem, &nElem);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:localsum", "arg index 0..2 (in,out,n)", err);
        ok = 0;
        goto done;
    }
    for (r = 0; r < MQ_REF_ROUNDS; r++) {
        err = api->EnqueueNDRangeKernel(refQueue, kSum, 1, NULL, &global, &local, 0, NULL, NULL);
        if (err == CL_SUCCESS) {
            err = api->EnqueueReadBuffer(refQueue, bufOut[0], CL_TRUE, 0, outBytes, got, 0, NULL, NULL);
        }
        if (err != CL_SUCCESS) {
            snprintf(param, sizeof param, "round=%u global=%llu local=%llu", r, (unsigned long long)global,
                     (unsigned long long)local);
            FailStep("clEnqueueNDRangeKernel+clEnqueueReadBuffer", "queue:multiq single", param, err);
            ok = 0;
            goto done;
        }
        for (g = 0; g < groups; g++) {
            if (got[g] != expect[g]) {
                if (shown < (unsigned long long)MISMATCH_SHOWN) {
                    printf("   mismatch queue=single round=%u group=%u got=%.9g expect=%.9g\n", r, g, (double)got[g],
                           (double)expect[g]);
                    shown++;
                }
                mismatches++;
            }
        }
        if (r == 0) {
            memcpy(ref, got, outBytes);
        }
    }
    if (mismatches != 0) {
        printf("   FAIL step=compare object=multiq single-queue group sums param=%llu mismatches of %u groups err=0 "
               "(result mismatch)\n",
               mismatches, (unsigned)groups);
        ok = 0;
        goto done;
    }
    printf("   single queue: %u rounds, %u group sums match the CPU reference\n", (unsigned)MQ_REF_ROUNDS,
           (unsigned)groups);

    /* N 条队列：前 N-1 条派发求和内核，第 N 条派发短内核。输入与元素数两条参数不变，只换输出缓冲 */
    for (q = 0; q < nQueues; q++) {
        const char *step = NULL;
        const char *qparam = NULL;

        queues[q] = MakeQueue(api, ctx, dev, &err, &step, &qparam);
        if (queues[q] == NULL || err != CL_SUCCESS) {
            snprintf(object, sizeof object, "queue:multiq[%u]", q);
            FailStep(step, object, qparam, err);
            ok = 0;
            goto done;
        }
    }
    err = api->SetKernelArg(kSum, 0, sizeof bufIn, &bufIn);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kSum, 2, sizeof nElem, &nElem);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:localsum", "arg index 0 and 2 (in,n)", err);
        ok = 0;
        goto done;
    }
    printf("   queues=%u workers=%u groups=%llu local=%llu rounds=%u short_per_round=%u\n", nQueues, workers,
           (unsigned long long)groups, (unsigned long long)local, (unsigned)MQ_ROUNDS, (unsigned)MQ_SHORT_PER_ROUND);

    for (r = 0; r < MQ_ROUNDS; r++) {
        for (q = 0; q < workers; q++) {
            err = api->SetKernelArg(kSum, 1, sizeof bufOut[q], &bufOut[q]);
            if (err == CL_SUCCESS) {
                err = api->EnqueueNDRangeKernel(queues[q], kSum, 1, NULL, &global, &local, 0, NULL, NULL);
            }
            if (err != CL_SUCCESS) {
                snprintf(object, sizeof object, "queue:multiq[%u]", q);
                snprintf(param, sizeof param, "round=%u global=%llu local=%llu", r, (unsigned long long)global,
                         (unsigned long long)local);
                FailStep("clSetKernelArg+clEnqueueNDRangeKernel", object, param, err);
                ok = 0;
                goto done;
            }
        }
        /* 第 N 条队列的短内核先完成，把 VM 时间线推过工作队列的点 */
        for (s = 0; s < MQ_SHORT_PER_ROUND; s++) {
            err = api->EnqueueNDRangeKernel(queues[nQueues - 1u], kShort, 1, NULL, &shortGlobal, NULL, 0, NULL, NULL);
            if (err != CL_SUCCESS) {
                snprintf(object, sizeof object, "queue:multiq[%u]", nQueues - 1u);
                snprintf(param, sizeof param, "round=%u global=%llu n=%u", r, (unsigned long long)shortGlobal,
                         (unsigned)nShort);
                FailStep("clEnqueueNDRangeKernel", object, param, err);
                ok = 0;
                goto done;
            }
        }
        for (q = 0; q < workers; q++) {
            err = api->EnqueueReadBuffer(queues[q], bufOut[q], CL_TRUE, 0, outBytes, got, 0, NULL, NULL);
            if (err != CL_SUCCESS) {
                snprintf(object, sizeof object, "queue:multiq[%u]", q);
                snprintf(param, sizeof param, "round=%u size=%llu blocking=CL_TRUE", r, (unsigned long long)outBytes);
                FailStep("clEnqueueReadBuffer", object, param, err);
                ok = 0;
                goto done;
            }
            for (g = 0; g < groups; g++) {
                compared++;
                if (got[g] != ref[g]) {
                    if (shown < (unsigned long long)MISMATCH_SHOWN) {
                        printf("   mismatch queue=%u round=%u group=%u got=%.9g single=%.9g expect=%.9g\n", q, r, g,
                               (double)got[g], (double)ref[g], (double)expect[g]);
                        shown++;
                    }
                    mismatches++;
                }
            }
        }
    }

    printf("   compared %llu group sums (%u queues x %u rounds x %u groups)\n", compared, workers,
           (unsigned)MQ_ROUNDS, (unsigned)groups);
    if (mismatches != 0) {
        printf("   FAIL step=compare object=multiq group sums param=%llu mismatches of %llu err=0 (result mismatch)\n",
               mismatches, compared);
        ok = 0;
    }
    /* 这一项还有一半只能看日志：BO 缓存统计由驱动打，程序不判它 */
    printf("   driver log: in the user-mode log of this run find the line starting \"panfrost: BO cache stats\" and\n");
    printf("   check that fetch_hit grew; this probe does not judge that line.\n");

done:
    for (q = 0; q < nQueues; q++) {
        if (queues[q] != NULL) {
            api->ReleaseCommandQueue(queues[q]);
        }
    }
    if (kShort != NULL) {
        api->ReleaseKernel(kShort);
    }
    if (kSum != NULL) {
        api->ReleaseKernel(kSum);
    }
    if (bufSink != NULL) {
        api->ReleaseMemObject(bufSink);
    }
    for (q = 0; q < workers; q++) {
        if (bufOut[q] != NULL) {
            api->ReleaseMemObject(bufOut[q]);
        }
    }
    if (bufIn != NULL) {
        api->ReleaseMemObject(bufIn);
    }
    if (got != NULL) {
        free(got);
    }
    if (ref != NULL) {
        free(ref);
    }
    if (expect != NULL) {
        free(expect);
    }
    if (in != NULL) {
        free(in);
    }
    return ok;
}

/* ---- writeread ----------------------------------------------------------------------------------- */
/* 队列 A 上一个约 100 ms 的内核先空转、再读 X 并把读到的值写到 Y；紧接着的阻塞写把新值写进 X。
 * 写映射若只等 VM 时间线，另 8 条队列的短内核先把时间线推过内核的点，CPU 就会在内核还在读 X 时
 * 覆盖它，Y 于是出现新值。 */
static int
RunWriteread(const API *api, cl_context ctx, cl_device_id dev, cl_program program, cl_command_queue queueA)
{
    const size_t xItems = WR_X_ITEMS;
    const size_t xBytes = xItems * sizeof(cl_uint);
    cl_int err = CL_SUCCESS;
    cl_mem bufX = NULL;
    cl_mem bufY = NULL;
    cl_mem bufSink = NULL;
    cl_kernel kRead = NULL;
    cl_kernel kShort = NULL;
    cl_command_queue queues[WR_SHORT_QUEUES];
    cl_uint *x = NULL;
    cl_uint y = WR_SENTINEL;
    cl_uint n = 1u << 16;
    cl_uint nShort = MQ_SHORT_ITEMS;
    size_t shortGlobal = MQ_SHORT_ITEMS;
    size_t one = 1;
    double t = 0.0;
    double scaled;
    double tEnqueue;
    double tWrite;
    double t0;
    double t1;
    unsigned q;
    unsigned r;
    int ok = 1;
    char object[48];
    char param[128];

    memset(queues, 0, sizeof queues);
    x = (cl_uint *)malloc(xBytes);
    if (x == NULL) {
        printf("   FAIL step=malloc object=host buffer param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)xBytes);
        return 0;
    }
    for (q = 0; q < xItems; q++) {
        x[q] = WR_OLD;
    }

    bufX = api->CreateBuffer(ctx, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, xBytes, x, &err);
    if (bufX == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_WRITE|COPY_HOST_PTR", (unsigned long long)xBytes);
        FailStep("clCreateBuffer", "buffer:writeread x", param, err);
        ok = 0;
        goto done;
    }
    bufY = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof(cl_uint), NULL, &err);
    if (bufY == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:writeread y", "size=4 flags=READ_WRITE", err);
        ok = 0;
        goto done;
    }
    bufSink = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, (size_t)MQ_SHORT_ITEMS * sizeof(cl_uint), NULL, &err);
    if (bufSink == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_WRITE",
                 (unsigned long long)((size_t)MQ_SHORT_ITEMS * sizeof(cl_uint)));
        FailStep("clCreateBuffer", "buffer:writeread sink", param, err);
        ok = 0;
        goto done;
    }
    kRead = api->CreateKernel(program, "readx", &err);
    if (kRead == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:readx", "name=readx", err);
        ok = 0;
        goto done;
    }
    kShort = api->CreateKernel(program, "shortk", &err);
    if (kShort == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:shortk", "name=shortk", err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kShort, 0, sizeof bufSink, &bufSink);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kShort, 1, sizeof nShort, &nShort);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:shortk", "arg index 0..1 (o,n)", err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kRead, 0, sizeof bufX, &bufX);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kRead, 1, sizeof bufY, &bufY);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:readx", "arg index 0..1 (x,y)", err);
        ok = 0;
        goto done;
    }

    /* 定标：轮数每次乘 4，直到一次至少 50 ms，再按比例放大到目标时长；设备快慢不同，不写死轮数 */
    for (;;) {
        err = api->SetKernelArg(kRead, 2, sizeof n, &n);
        if (err != CL_SUCCESS) {
            FailStep("clSetKernelArg", "kernel:readx", "arg index 2 (n)", err);
            ok = 0;
            goto done;
        }
        t0 = NowMs();
        err = api->EnqueueNDRangeKernel(queueA, kRead, 1, NULL, &one, NULL, 0, NULL, NULL);
        if (err == CL_SUCCESS) {
            err = api->Finish(queueA);
        }
        t1 = NowMs();
        if (err != CL_SUCCESS) {
            snprintf(param, sizeof param, "global=1 n=%u", (unsigned)n);
            FailStep("clEnqueueNDRangeKernel", "kernel:readx", param, err);
            ok = 0;
            goto done;
        }
        t = t1 - t0;
        if (t >= 50.0 || n >= (1u << 30)) {
            break;
        }
        n *= 4u;
    }
    scaled = (double)n * WR_TARGET_MS / (t > 0.0 ? t : 1.0);
    printf("   calibration n=%u took %.1f ms\n", (unsigned)n, t);
    n = (scaled >= 4294967295.0) ? 0xffffffffu : (cl_uint)scaled;

    for (q = 0; q < WR_SHORT_QUEUES; q++) {
        const char *step = NULL;
        const char *qparam = NULL;

        queues[q] = MakeQueue(api, ctx, dev, &err, &step, &qparam);
        if (queues[q] == NULL || err != CL_SUCCESS) {
            snprintf(object, sizeof object, "queue:writeread short[%u]", q);
            FailStep(step, object, qparam, err);
            ok = 0;
            goto done;
        }
    }

    /* 把 X 与 Y 置回初值，再入队读 X 的内核 */
    for (q = 0; q < xItems; q++) {
        x[q] = WR_OLD;
    }
    y = WR_SENTINEL;
    err = api->EnqueueWriteBuffer(queueA, bufX, CL_TRUE, 0, xBytes, x, 0, NULL, NULL);
    if (err == CL_SUCCESS) {
        err = api->EnqueueWriteBuffer(queueA, bufY, CL_TRUE, 0, sizeof y, &y, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "x size=%llu y size=4 blocking=CL_TRUE", (unsigned long long)xBytes);
        FailStep("clEnqueueWriteBuffer", "buffer:writeread x|y", param, err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kRead, 2, sizeof n, &n);
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queueA, kRead, 1, NULL, &one, NULL, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "global=1 n=%u", (unsigned)n);
        FailStep("clEnqueueNDRangeKernel", "kernel:readx", param, err);
        ok = 0;
        goto done;
    }

    /* 另 8 条队列派发短内核：它们先完成，把 VM 时间线推过内核的点 */
    t0 = NowMs();
    for (r = 0; r < WR_SHORT_ROUNDS; r++) {
        for (q = 0; q < WR_SHORT_QUEUES; q++) {
            err = api->EnqueueNDRangeKernel(queues[q], kShort, 1, NULL, &shortGlobal, NULL, 0, NULL, NULL);
            if (err != CL_SUCCESS) {
                snprintf(object, sizeof object, "queue:writeread short[%u]", q);
                snprintf(param, sizeof param, "round=%u global=%llu n=%u", r, (unsigned long long)shortGlobal,
                         (unsigned)nShort);
                FailStep("clEnqueueNDRangeKernel", object, param, err);
                ok = 0;
                goto done;
            }
        }
    }
    tEnqueue = NowMs() - t0;

    /* 紧接着阻塞写 X 为新值 */
    for (q = 0; q < xItems; q++) {
        x[q] = WR_NEW;
    }
    t0 = NowMs();
    err = api->EnqueueWriteBuffer(queueA, bufX, CL_TRUE, 0, xBytes, x, 0, NULL, NULL);
    tWrite = NowMs() - t0;
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu blocking=CL_TRUE", (unsigned long long)xBytes);
        FailStep("clEnqueueWriteBuffer", "buffer:writeread x", param, err);
        ok = 0;
        goto done;
    }
    err = api->Finish(queueA);
    if (err != CL_SUCCESS) {
        FailStep("clFinish", "queue:writeread A", "after the blocking write", err);
        ok = 0;
        goto done;
    }
    y = WR_SENTINEL;
    err = api->EnqueueReadBuffer(queueA, bufY, CL_TRUE, 0, sizeof y, &y, 0, NULL, NULL);
    if (err == CL_SUCCESS) {
        err = api->EnqueueReadBuffer(queueA, bufX, CL_TRUE, 0, xBytes, x, 0, NULL, NULL);
    }
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "y size=4 x size=%llu blocking=CL_TRUE", (unsigned long long)xBytes);
        FailStep("clEnqueueReadBuffer", "buffer:writeread y|x", param, err);
        ok = 0;
        goto done;
    }

    printf("   kernel n=%u targets %.1f ms; %u short kernels on %u queues took %.1f ms to enqueue\n", (unsigned)n,
           WR_TARGET_MS, (unsigned)(WR_SHORT_ROUNDS * WR_SHORT_QUEUES), (unsigned)WR_SHORT_QUEUES, tEnqueue);
    printf("   blocking write of X took %.1f ms\n", tWrite);
    printf("   y=0x%08x (old 0x%08x, new 0x%08x, sentinel 0x%08x)\n", (unsigned)y, (unsigned)WR_OLD, (unsigned)WR_NEW,
           (unsigned)WR_SENTINEL);
    if (y == WR_NEW) {
        printf("   FAIL step=compare object=buffer:writeread y param=y=0x%08x err=0 (the kernel read X after the "
               "blocking write overwrote it)\n",
               (unsigned)y);
        ok = 0;
    } else if (y != WR_OLD) {
        printf("   FAIL step=compare object=buffer:writeread y param=y=0x%08x err=0 (want the old value 0x%08x)\n",
               (unsigned)y, (unsigned)WR_OLD);
        ok = 0;
    }
    if (x[0] != WR_NEW) {
        printf("   FAIL step=compare object=buffer:writeread x param=x[0]=0x%08x err=0 (the blocking write did not "
               "land)\n",
               (unsigned)x[0]);
        ok = 0;
    }
    if (tEnqueue > WR_TARGET_MS * 0.5) {
        printf("   note: the short-kernel enqueues took %.1f ms of the %.1f ms kernel; the window may have been "
               "missed\n",
               tEnqueue, WR_TARGET_MS);
    }

done:
    for (q = 0; q < WR_SHORT_QUEUES; q++) {
        if (queues[q] != NULL) {
            api->ReleaseCommandQueue(queues[q]);
        }
    }
    if (kShort != NULL) {
        api->ReleaseKernel(kShort);
    }
    if (kRead != NULL) {
        api->ReleaseKernel(kRead);
    }
    if (bufSink != NULL) {
        api->ReleaseMemObject(bufSink);
    }
    if (bufY != NULL) {
        api->ReleaseMemObject(bufY);
    }
    if (bufX != NULL) {
        api->ReleaseMemObject(bufX);
    }
    if (x != NULL) {
        free(x);
    }
    return ok;
}

/* ---- groupfault ---------------------------------------------------------------------------------- */
/* 轮询一个事件的状态，最多 waitMs 毫秒；到点或出错时返回读到的状态，超时置 *timedOut。
 * 不用 clWaitForEvents：组故障之后队列可能一直不动，这里要能限时退出。 */
static cl_int
WaitEventStatus(const API *api, cl_event ev, const char *object, unsigned waitMs, int *timedOut)
{
    cl_int status = CL_QUEUED;
    double t0 = NowMs();

    *timedOut = 0;
    for (;;) {
        cl_int err = api->GetEventInfo(ev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof status, &status, NULL);

        if (err != CL_SUCCESS) {
            FailStep("clGetEventInfo", object, "CL_EVENT_COMMAND_EXECUTION_STATUS", err);
            return CL_INVALID_EVENT;
        }
        /* CL_COMPLETE 是 0，命令失败时是负的错误码；两者都是终态 */
        if (status <= CL_COMPLETE) {
            return status;
        }
        if (NowMs() - t0 >= (double)waitMs) {
            *timedOut = 1;
            return status;
        }
        Sleep(GF_POLL_MS);
    }
}

/* 组故障之后系统把 D3DKMT 设备置成错误态，驱动不重建上下文、按设备丢失上报：故障内核
 * 与同一上下文之后排的两个正常内核的事件都以负的错误码结束（限时，不挂住、不完成）。
 * 判完之后另加一步只打印、不判定（newctx）：释放旧 cl_context，在同一设备上新建
 * cl_context 与队列跑一次 addone，打一行 INFO——设备丢失之后新建上下文能不能建、
 * 能不能算，给后续选恢复做法用。旧上下文与本函数建的缓冲都在这里放掉；新建的上下文
 * 与队列交回调用方（经 ctxInOut 与 queueInOut 两个出参），调用方最后的清理照旧。 */
static int
RunGroupfault(const API *api, cl_context *ctxInOut, cl_device_id dev, cl_command_queue *queueInOut)
{
    cl_context ctx = *ctxInOut;
    cl_command_queue queue = *queueInOut;
    const size_t items = GF_ITEMS;
    const size_t bytes = items * sizeof(cl_uint);
    const size_t one = 1;
    cl_uint nElem = GF_ITEMS;
    cl_int err = CL_SUCCESS;
    cl_program program = NULL;
    cl_kernel kFault = NULL;
    cl_kernel kAdd = NULL;
    cl_mem bufFault = NULL;
    cl_mem bufIn = NULL;
    cl_mem bufOut[2] = {NULL, NULL};
    cl_event evFault = NULL;
    cl_event ev[2] = {NULL, NULL};
    cl_uint in[GF_ITEMS];
    cl_int stFault = CL_QUEUED;
    cl_int st[2] = {CL_QUEUED, CL_QUEUED};
    int timedOutFault = 0;
    int timedOut[2] = {0, 0};
    cl_device_type type = 0;
    unsigned k;
    unsigned i;
    int ok = 1;
    char object[48];
    char param[128];

    /* CPU 设备上这一项会把本进程写崩：llvmpipe 的缓冲就是主机内存，写 4 GiB 之外通常没有映射 */
    err = api->GetDeviceInfo(dev, CL_DEVICE_TYPE, sizeof type, &type, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_TYPE", err);
        return 0;
    }
    if ((type & CL_DEVICE_TYPE_CPU) != 0) {
        printf("   not run: the device is a CPU device (CL_DEVICE_TYPE_CPU); writing through a global pointer plus\n");
        printf("   0x%llx would fault this process instead of a GPU group\n", (unsigned long long)GF_FAULT_OFFSET);
        printf("   FAIL step=clGetDeviceInfo object=device param=CL_DEVICE_TYPE err=0 (a CPU device cannot run this "
               "test; run it on a GPU device)\n");
        return 0;
    }
    if (api->GetEventInfo == NULL) {
        printf("   FAIL step=resolve object=entry point param=clGetEventInfo err=0 (null entry; the events of the "
               "two normal kernels cannot be polled)\n");
        return 0;
    }

    if (!BuildSource(api, ctx, dev, g_faultSource, "program:fault", ", faultwrite|addone", &program)) {
        return 0;
    }

    /* 输入取 0..255：加一之后在 uint 里不溢出，逐元素比对用相等即可 */
    for (i = 0; i < items; i++) {
        in[i] = i;
    }
    bufFault = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof(cl_uint), NULL, &err);
    if (bufFault == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBuffer", "buffer:groupfault fault", "size=4 flags=READ_WRITE", err);
        ok = 0;
        goto done;
    }
    bufIn = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, bytes, in, &err);
    if (bufIn == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_ONLY|COPY_HOST_PTR", (unsigned long long)bytes);
        FailStep("clCreateBuffer", "buffer:groupfault in", param, err);
        ok = 0;
        goto done;
    }
    for (k = 0; k < 2; k++) {
        snprintf(object, sizeof object, "buffer:groupfault out[%u]", k);
        bufOut[k] = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, bytes, NULL, &err);
        if (bufOut[k] == NULL || err != CL_SUCCESS) {
            snprintf(param, sizeof param, "size=%llu flags=READ_WRITE", (unsigned long long)bytes);
            FailStep("clCreateBuffer", object, param, err);
            ok = 0;
            goto done;
        }
    }
    kFault = api->CreateKernel(program, "faultwrite", &err);
    if (kFault == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:faultwrite", "name=faultwrite", err);
        ok = 0;
        goto done;
    }
    kAdd = api->CreateKernel(program, "addone", &err);
    if (kAdd == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:addone", "name=addone", err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kFault, 0, sizeof bufFault, &bufFault);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kAdd, 0, sizeof bufIn, &bufIn);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kAdd, 2, sizeof nElem, &nElem);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:faultwrite|addone", "arg index 0 (o,in) or 2 (n)", err);
        ok = 0;
        goto done;
    }

    /* 故障内核：它所在的那一批在故障发生前已经提交成功，页错误在 GPU 上发生 */
    printf("   fault kernel writes through a global pointer plus 0x%llx\n", (unsigned long long)GF_FAULT_OFFSET);
    err = api->EnqueueNDRangeKernel(queue, kFault, 1, NULL, &one, NULL, 0, NULL, &evFault);
    if (err != CL_SUCCESS) {
        FailStep("clEnqueueNDRangeKernel", "kernel:faultwrite", "global=1", err);
        ok = 0;
        goto done;
    }

    /* 同一队列随后两个正常内核：设备置错之后它们的批次不再执行，事件以负的错误码结束 */
    for (k = 0; k < 2; k++) {
        snprintf(object, sizeof object, "kernel:addone[%u]", k);
        err = api->SetKernelArg(kAdd, 1, sizeof bufOut[k], &bufOut[k]);
        if (err == CL_SUCCESS) {
            err = api->EnqueueNDRangeKernel(queue, kAdd, 1, NULL, &items, NULL, 0, NULL, &ev[k]);
        }
        if (err != CL_SUCCESS) {
            snprintf(param, sizeof param, "global=%u", (unsigned)items);
            FailStep("clSetKernelArg+clEnqueueNDRangeKernel", object, param, err);
            ok = 0;
        }
    }
    if (api->Flush != NULL) {
        err = api->Flush(queue);
        if (err != CL_SUCCESS) {
            FailStep("clFlush", "queue:groupfault", "after the two normal kernels", err);
            ok = 0;
        }
    }

    /* 限时等三个事件：设备置错之后队列可能一直不动，不能在这里无限挂住。判据是
     * 全部以负的错误码结束（完成与超时挂住都判失败），进程不崩溃是前提 */
    stFault = WaitEventStatus(api, evFault, "event:groupfault fault kernel", GF_WAIT_MS, &timedOutFault);
    if (timedOutFault) {
        printf("   FAIL step=clGetEventInfo object=kernel:faultwrite param=wait %u ms err=0 (the fault kernel's "
               "event did not finish, last status %d)\n",
               (unsigned)GF_WAIT_MS, (int)stFault);
        ok = 0;
    } else if (stFault == CL_COMPLETE) {
        printf("   FAIL step=clGetEventInfo object=kernel:faultwrite param=CL_EVENT_COMMAND_EXECUTION_STATUS err=%d "
               "(%s) (the fault kernel completed; the system did not put the device in the error state)\n",
               (int)stFault, ClErrorName(stFault));
        ok = 0;
    } else {
        printf("   kernel:faultwrite refused: event status %d (%s), the group faulted\n", (int)stFault,
               ClErrorName(stFault));
    }

    for (k = 0; k < 2; k++) {
        if (ev[k] == NULL) {
            continue;
        }
        st[k] = WaitEventStatus(api, ev[k], "event:groupfault", GF_WAIT_MS, &timedOut[k]);
        snprintf(object, sizeof object, "kernel:addone[%u]", k);
        if (timedOut[k]) {
            snprintf(param, sizeof param, "wait %u ms", (unsigned)GF_WAIT_MS);
            printf("   FAIL step=clGetEventInfo object=%s param=%s err=0 (the event did not finish, last status %d)\n",
                   object, param, (int)st[k]);
            ok = 0;
        } else if (st[k] == CL_COMPLETE) {
            printf("   FAIL step=clGetEventInfo object=%s param=CL_EVENT_COMMAND_EXECUTION_STATUS err=%d (%s) (the "
                   "kernel completed although the system puts the device in the error state)\n",
                   object, (int)st[k], ClErrorName(st[k]));
            ok = 0;
        } else {
            /* 设备置错：这一批没有执行，rusticl 把事件置成负的错误码 */
            printf("   %s refused: event status %d (%s), the device is in the error state\n", object, (int)st[k],
                   ClErrorName(st[k]));
        }
    }

    /* 这一项还有一半只能看日志：上报与不重建的处置由驱动打，程序不判它 */
    printf("   driver log: in the user-mode log of this run find the line \"the system put the kernel device in "
           "the error\n");
    printf("   state: the context is not re-initialized\" and check that no \"D3DKMTCreateContextVirtual(group) "
           "failed\"\n");
    printf("   line follows; the kernel log may show this one page fault and no TDR or adapter reset. This probe\n");
    printf("   does not judge those lines.\n");

    /* ---- newctx（只打印、不判定）：释放旧 cl_context，在同一设备上新建 cl_context 与队列跑一次 addone。
     * 旧上下文按 事件、内核、缓冲、程序、队列、上下文 的次序放（程序与内核持着程序与上下文的引用，
     * 先放它们上下文才放得掉，与 destroyhang 的释放次序同一道理）。新建的上下文与队列建成都交回调用方，
     * 调用方最后的清理照旧。设备丢失之后新建上下文能不能建、能不能算，就是这一步要记下的读数。 */
    api->ReleaseEvent(evFault);
    if (ev[0] != NULL) {
        api->ReleaseEvent(ev[0]);
    }
    if (ev[1] != NULL) {
        api->ReleaseEvent(ev[1]);
    }
    api->ReleaseKernel(kFault);
    api->ReleaseKernel(kAdd);
    api->ReleaseMemObject(bufFault);
    api->ReleaseMemObject(bufIn);
    api->ReleaseMemObject(bufOut[0]);
    api->ReleaseMemObject(bufOut[1]);
    api->ReleaseProgram(program);
    api->ReleaseCommandQueue(queue);
    api->ReleaseContext(ctx);
    evFault = NULL;
    ev[0] = NULL;
    ev[1] = NULL;
    kFault = NULL;
    kAdd = NULL;
    bufFault = NULL;
    bufIn = NULL;
    bufOut[0] = NULL;
    bufOut[1] = NULL;
    program = NULL;
    queue = NULL;
    ctx = NULL;
    {
        cl_context newCtx = NULL;
        cl_command_queue newQueue = NULL;
        cl_program newProg = NULL;
        cl_kernel newAdd = NULL;
        cl_mem newIn = NULL;
        cl_mem newOut = NULL;
        cl_event newEv = NULL;
        cl_uint newGot[GF_ITEMS];
        cl_int newErr = CL_SUCCESS;
        cl_int newSt = CL_QUEUED;
        int newTimedOut = 0;
        const char *result = "n/a";
        const char *failedStep = NULL;
        unsigned newMismatches = 0;
        double t0 = NowMs();

        newCtx = api->CreateContext(NULL, 1, &dev, NULL, NULL, &newErr);
        if (newCtx == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateContext";
            goto newctx_report;
        }
        {
            const char *step = NULL;
            const char *param2 = NULL;

            newQueue = MakeQueue(api, newCtx, dev, &newErr, &step, &param2);
        }
        if (newQueue == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateCommandQueueWithProperties|clCreateCommandQueue";
            goto newctx_report;
        }
        newProg = api->CreateProgramWithSource(newCtx, 1, &g_faultSource, NULL, &newErr);
        if (newProg == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateProgramWithSource";
            goto newctx_report;
        }
        newErr = api->BuildProgram(newProg, 1, &dev, "", NULL, NULL);
        if (newErr != CL_SUCCESS) {
            failedStep = "clBuildProgram";
            goto newctx_report;
        }
        newIn = api->CreateBuffer(newCtx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, bytes, in, &newErr);
        if (newIn == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateBuffer (in)";
            goto newctx_report;
        }
        newOut = api->CreateBuffer(newCtx, CL_MEM_READ_WRITE, bytes, NULL, &newErr);
        if (newOut == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateBuffer (out)";
            goto newctx_report;
        }
        newAdd = api->CreateKernel(newProg, "addone", &newErr);
        if (newAdd == NULL || newErr != CL_SUCCESS) {
            failedStep = "clCreateKernel";
            goto newctx_report;
        }
        newErr = api->SetKernelArg(newAdd, 0, sizeof newIn, &newIn);
        if (newErr == CL_SUCCESS) {
            newErr = api->SetKernelArg(newAdd, 1, sizeof newOut, &newOut);
        }
        if (newErr == CL_SUCCESS) {
            newErr = api->SetKernelArg(newAdd, 2, sizeof nElem, &nElem);
        }
        if (newErr != CL_SUCCESS) {
            failedStep = "clSetKernelArg";
            goto newctx_report;
        }
        newErr = api->EnqueueNDRangeKernel(newQueue, newAdd, 1, NULL, &items, NULL, 0, NULL, &newEv);
        if (newErr != CL_SUCCESS || newEv == NULL) {
            failedStep = "clEnqueueNDRangeKernel";
            goto newctx_report;
        }
        /* 限时等它结束：不用 clWaitForEvents，轮询状态，到点或出错即回 */
        for (;;) {
            newErr = api->GetEventInfo(newEv, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof newSt, &newSt, NULL);
            if (newErr != CL_SUCCESS) {
                failedStep = "clGetEventInfo";
                goto newctx_report;
            }
            if (newSt <= CL_COMPLETE) {
                break;
            }
            if (NowMs() - t0 >= (double)GF_WAIT_MS) {
                newTimedOut = 1;
                break;
            }
            Sleep(GF_POLL_MS);
        }
        if (newTimedOut) {
            printf("   groupfault.newctx: the addone's event did not finish in %u ms (last status %d)\n",
                   (unsigned)GF_WAIT_MS, (int)newSt);
        } else if (newSt == CL_COMPLETE) {
            newErr = api->EnqueueReadBuffer(newQueue, newOut, CL_TRUE, 0, bytes, newGot, 0, NULL, NULL);
            if (newErr != CL_SUCCESS) {
                failedStep = "clEnqueueReadBuffer";
                goto newctx_report;
            }
            for (i = 0; i < items; i++) {
                if (newGot[i] != in[i] + 1u) {
                    newMismatches++;
                }
            }
            result = newMismatches != 0 ? "wrong" : "ok";
            printf("   groupfault.newctx: the addone completed, %u mismatch(es) of %u\n", newMismatches,
                   (unsigned)items);
        } else {
            printf("   groupfault.newctx: the addone's event ended with %d (%s), nothing was judged\n", (int)newSt,
                   ClErrorName(newSt));
        }

newctx_report:
        if (failedStep != NULL) {
            printf("   groupfault.newctx: %s failed with %d (%s)\n", failedStep, (int)newErr, ClErrorName(newErr));
        }
        printf("   INFO groupfault.newctx err=%d (%s) result=%s\n",
               failedStep != NULL ? (int)newErr : (int)(newSt != CL_COMPLETE ? newSt : 0),
               failedStep != NULL ? ClErrorName(newErr)
                                  : ClErrorName(newSt != CL_COMPLETE ? newSt : 0),
               result);

        if (newEv != NULL) {
            api->ReleaseEvent(newEv);
        }
        if (newOut != NULL) {
            api->ReleaseMemObject(newOut);
        }
        if (newIn != NULL) {
            api->ReleaseMemObject(newIn);
        }
        if (newAdd != NULL) {
            api->ReleaseKernel(newAdd);
        }
        if (newProg != NULL) {
            api->ReleaseProgram(newProg);
        }
        /* 新上下文与队列都建成时交回调用方（调用方最后的清理放它们）；建不成时
         * 把建出来的部分放掉，交回空指针 */
        if (newCtx != NULL && newQueue != NULL) {
            *ctxInOut = newCtx;
            *queueInOut = newQueue;
        } else {
            if (newQueue != NULL) {
                api->ReleaseCommandQueue(newQueue);
            }
            if (newCtx != NULL) {
                api->ReleaseContext(newCtx);
            }
        }
    }

done:
    if (evFault != NULL) {
        api->ReleaseEvent(evFault);
    }
    for (k = 0; k < 2; k++) {
        if (ev[k] != NULL) {
            api->ReleaseEvent(ev[k]);
        }
    }
    if (kAdd != NULL) {
        api->ReleaseKernel(kAdd);
    }
    if (kFault != NULL) {
        api->ReleaseKernel(kFault);
    }
    for (k = 0; k < 2; k++) {
        if (bufOut[k] != NULL) {
            api->ReleaseMemObject(bufOut[k]);
        }
    }
    if (bufIn != NULL) {
        api->ReleaseMemObject(bufIn);
    }
    if (bufFault != NULL) {
        api->ReleaseMemObject(bufFault);
    }
    if (program != NULL) {
        api->ReleaseProgram(program);
    }
    return ok;
}

/* ---- semloop ------------------------------------------------------------------------------------- */
/* 读本进程的私有字节（PROCESS_MEMORY_COUNTERS_EX 的 PrivateUsage）与句柄数。不链 psapi.lib：
 * kernel32 从 Windows 7 起带 K32 版本，按名字取。取不到时返回 0。 */
static int
ReadProcessUsage(unsigned long long *privateBytes, unsigned long *handles)
{
    typedef BOOL(WINAPI * PFN_GetProcessMemoryInfo)(HANDLE, PROCESS_MEMORY_COUNTERS *, DWORD);
    static PFN_GetProcessMemoryInfo getMem;
    static int looked;
    PROCESS_MEMORY_COUNTERS_EX counters;
    DWORD handleCount = 0;

    if (!looked) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");

        getMem = (k32 != NULL) ? (PFN_GetProcessMemoryInfo)(void *)GetProcAddress(k32, "K32GetProcessMemoryInfo") : NULL;
        looked = 1;
    }
    if (getMem == NULL) {
        return 0;
    }
    memset(&counters, 0, sizeof counters);
    counters.cb = sizeof counters;
    if (!getMem(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&counters, sizeof counters)) {
        return 0;
    }
    if (!GetProcessHandleCount(GetCurrentProcess(), &handleCount)) {
        return 0;
    }
    *privateBytes = (unsigned long long)counters.PrivateUsage;
    *handles = (unsigned long)handleCount;
    return 1;
}

/* 循环建、放 N 个信号量，前后各读一次进程私有字节与句柄数，打印差值。每个信号量在驱动里带一个内核
 * 同步对象与一页 CPU 映射；释放时若不同步对象，两项差值会随 N 增长。判据由调用方按 N=1000 与
 * N=10000 两次运行比较，程序只判循环里的调用是否都成功，不判差值。 */
static int
RunSemloop(const API *api, cl_context ctx, cl_device_id dev, HMODULE mod, cl_platform_id platform,
           PFN_GetExtensionFunctionAddressForPlatform extPlatform, PFN_GetExtensionFunctionAddress ext,
           unsigned count)
{
    PFN_CreateSemaphore create;
    PFN_ReleaseSemaphore release;
    const char *howCreate = NULL;
    const char *howRelease = NULL;
    cl_semaphore_properties_khr props[3];
    char exts[EXT_BUF];
    unsigned long long privBefore = 0;
    unsigned long long privAfter = 0;
    unsigned long handlesBefore = 0;
    unsigned long handlesAfter = 0;
    unsigned i;
    int ok = 1;
    char object[48];

    /* 设备不报 cl_khr_semaphore 时不能建信号量：rusticl 的 create_semaphore 直接取屏幕的钩子，
     * 钩子为空时进程会崩（llvmpipe 就是这样），所以先核扩展再调入口。 */
    if (!DeviceStr(api, dev, CL_DEVICE_EXTENSIONS, "device", "CL_DEVICE_EXTENSIONS", exts, sizeof exts)) {
        return 0;
    }
    if (strstr(exts, "cl_khr_semaphore") == NULL) {
        printf("   FAIL step=clGetDeviceInfo object=device param=CL_DEVICE_EXTENSIONS err=0 (cl_khr_semaphore is not "
               "reported; the loop would call clCreateSemaphoreWithPropertiesKHR on a screen without "
               "semaphore_create)\n");
        return 0;
    }
    create = (PFN_CreateSemaphore)ResolveOptional(mod, platform, extPlatform, ext,
                                                  "clCreateSemaphoreWithPropertiesKHR", &howCreate);
    release = (PFN_ReleaseSemaphore)ResolveOptional(mod, platform, extPlatform, ext, "clReleaseSemaphoreKHR",
                                                    &howRelease);
    printf("   %-38s %p (%s)\n", "clCreateSemaphoreWithPropertiesKHR", (void *)create, howCreate);
    printf("   %-38s %p (%s)\n", "clReleaseSemaphoreKHR", (void *)release, howRelease);
    if (create == NULL || release == NULL) {
        printf("   FAIL step=resolve object=entry point param=clCreateSemaphoreWithPropertiesKHR|"
               "clReleaseSemaphoreKHR err=0 (null entry)\n");
        return 0;
    }

    /* 只要类型一项：导出句柄类型不在这里要。信号量的同步对象在创建时就建好，与要不要导出无关 */
    props[0] = CL_SEMAPHORE_TYPE_KHR;
    props[1] = CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[2] = 0;

    if (!ReadProcessUsage(&privBefore, &handlesBefore)) {
        printf("   FAIL step=K32GetProcessMemoryInfo object=this process param=PrivateUsage|GetProcessHandleCount "
               "err=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        return 0;
    }

    for (i = 0; i < count; i++) {
        cl_semaphore_khr sema;
        cl_int err = CL_SUCCESS;

        sema = create(ctx, props, &err);
        if (sema == NULL || err != CL_SUCCESS) {
            snprintf(object, sizeof object, "semaphore[%u]", i);
            FailStep("clCreateSemaphoreWithPropertiesKHR", object,
                     "CL_SEMAPHORE_TYPE_KHR=CL_SEMAPHORE_TYPE_BINARY_KHR", err);
            ok = 0;
            break;
        }
        err = release(sema);
        if (err != CL_SUCCESS) {
            snprintf(object, sizeof object, "semaphore[%u]", i);
            FailStep("clReleaseSemaphoreKHR", object, "reference count 1", err);
            ok = 0;
            break;
        }
    }

    if (!ReadProcessUsage(&privAfter, &handlesAfter)) {
        printf("   FAIL step=K32GetProcessMemoryInfo object=this process param=PrivateUsage|GetProcessHandleCount "
               "err=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        return 0;
    }

    printf("   N=%u semaphores created and released\n", count);
    printf("   private bytes %llu -> %llu (delta %+lld)\n", privBefore, privAfter,
           (long long)privAfter - (long long)privBefore);
    printf("   handle count  %lu -> %lu (delta %+ld)\n", handlesBefore, handlesAfter,
           (long)handlesAfter - (long)handlesBefore);
    printf("   judge: run with -semloop 1000 and -semloop 10000; the two deltas must not grow with N\n");
    printf("   (see docs/compute/opencl-testing/clprobe/testing.md). This probe does not judge the deltas.\n");
    return ok;
}

/* ---- destroyhang --------------------------------------------------------------------------------- */
/* 子进程扮演对端：建一个可导出的信号量，导出 NT 句柄，把句柄值打到标准输出，然后逐行读标准输入，
 * 收到 signal 才发信号，所以在那之前父进程排的 GPU 等待到不了。父进程按句柄导入这个信号量，排一次 GPU
 * 等待与一个作业，再在工作线程里释放程序、内核、缓冲、队列、信号量与上下文。规范要求队列上排的命令
 * 完成之后队列才删除，所以释放开始 DH_UNSIGNALED_MS 之后只打一行 INFO、不判；随后让对端发信号，
 * 之后 DH_TEARDOWN_MS 内释放返回、本队列的线程都退出为通过，超时打印取栈的办法、收掉子进程，以 2 退出。
 *
 * 判据不能只看释放调用返回：clReleaseCommandQueue 只把队列的引用放掉，队列线程（Queue 的
 * _thread_worker）在 Queue 放下之后才退出，退出之前做 flush().wait() 与 D3DKMTDestroyContext
 * （SendableQueueContext::drop → Device::recycle_context → PipeContext::drop）。所以本项自己建一条
 * 队列，建队列前后各记一次本进程的线程号，两次之差就是队列带起来的线程（工作线程与信号线程）；这些
 * 线程号都消失了，队列线程的收尾就做完了，销毁也就返回了。rusticl 缺省 reuse_context = true，
 * recycle_context 只把上下文放进复用池、销毁根本不执行，因此载入 ICD 之前把 no_reuse_context 加进
 * RUSTICL_DEBUG。 */

/* 把 no_reuse_context 加进 RUSTICL_DEBUG（逗号分隔，见 rusticl 的 core/platform.rs 的 load_env）。
 * 必须在第一次 clGetPlatformIDs 之前调用：Platform 的环境只在那一刻读一次。返回 0 表示没加成
 * （环境变量的值太长），调用方只打一行说明。 */
static int
DhSetNoReuseContext(void)
{
    WCHAR old[512];
    WCHAR buf[600];
    DWORD n = GetEnvironmentVariableW(L"RUSTICL_DEBUG", old, (DWORD)(sizeof old / sizeof old[0]));

    if (n == 0) {
        return SetEnvironmentVariableW(L"RUSTICL_DEBUG", L"no_reuse_context") != 0;
    }
    if (n >= (DWORD)(sizeof old / sizeof old[0])) {
        return 0;
    }
    if (wcsstr(old, L"no_reuse_context") != NULL) {
        return 1;
    }
    swprintf(buf, sizeof buf / sizeof buf[0], L"%ls,no_reuse_context", old);
    return SetEnvironmentVariableW(L"RUSTICL_DEBUG", buf) != 0;
}

/* 本进程的线程号：最多记下 cap 个到 ids，返回线程总数。ids 可以是 NULL（只数个数）。
 * 队列线程没有可读的名字（Rust 标准库在 Windows 上只给调试器发线程名异常，不设
 * SetThreadDescription），所以判据用线程号：建队列之后才出现的线程号都消失了，队列线程才退出了。
 * 取不到线程列表时返回 0 并把 *ok 置 0：0 个线程不是"线程号都消失"，调用方不能把它当成判据成立。
 * 线程多到记不下时只留前 cap 个，返回值仍是总数：调用方见总数达到 cap 就要按判不了处理，不能把
 * 截断后的列表当成全部线程号。 */
static unsigned
DhThreads(DWORD *ids, unsigned cap, int *ok)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    DWORD self = GetCurrentProcessId();
    unsigned total = 0;
    unsigned stored = 0;

    *ok = 0;
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    te.dwSize = (DWORD)sizeof te;
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != self) {
                continue;
            }
            if (ids != NULL && stored < cap) {
                ids[stored++] = te.th32ThreadID;
            }
            total++;
        } while (Thread32Next(snap, &te));
        *ok = 1;
    }
    CloseHandle(snap);
    return total;
}

/* id 是否在 ids[0..count) 里 */
static int
DhHasThread(const DWORD *ids, unsigned count, DWORD id)
{
    unsigned i;

    for (i = 0; i < count; i++) {
        if (ids[i] == id) {
            return 1;
        }
    }
    return 0;
}

/* ids[0..count) 里不在 baseIds 里的线程号有几个：这些是建队列之后才出现的线程。判据比的是这些线程号
 * 是否都消失，不是进程的线程总数：进程里多出一个与这条队列无关的线程时总数回不到基线，但队列带起来
 * 的那些线程号确实消失了。Windows 会复用线程号：基线里的线程退出后，新线程可能取得同一个号，那样它
 * 就被当成基线里的线程、不计入新线程。这里只记下这种情况，不改判据。 */
static unsigned
DhCountNewThreads(const DWORD *baseIds, unsigned baseIdCount, const DWORD *ids, unsigned count)
{
    unsigned i;
    unsigned n = 0;

    for (i = 0; i < count; i++) {
        if (!DhHasThread(baseIds, baseIdCount, ids[i])) {
            n++;
        }
    }
    return n;
}

/* 本队列的线程号（建队列前后两次快照之差，queueIds[0..queueIdCount)）现在还剩几个。*total 写本进程现在
 * 的线程总数。取不到线程列表时 *snapOk 置 0；线程多到记不下时 *overflow 置 1：列表被截断，排在后面的
 * 线程会算成已消失，调用方要按判不了处理。 */
static unsigned
DhQueueThreadsLeft(const DWORD *queueIds, unsigned queueIdCount, unsigned *total, int *snapOk, int *overflow)
{
    DWORD nowIds[DH_THREADS_MAX];
    unsigned nowCount;
    unsigned i;
    unsigned left = 0;

    *snapOk = 0;
    *overflow = 0;
    nowCount = DhThreads(nowIds, DH_THREADS_MAX, snapOk);
    *total = nowCount;
    if (!*snapOk) {
        return queueIdCount;
    }
    if (nowCount >= DH_THREADS_MAX) {
        *overflow = 1;
        nowCount = DH_THREADS_MAX;
    }
    for (i = 0; i < queueIdCount; i++) {
        if (DhHasThread(nowIds, nowCount, queueIds[i])) {
            left++;
        }
    }
    return left;
}

/* 句柄类型名只用于打印。设备报的可能是别的类型（旧版 rusticl 只有 OPAQUE_WIN32），所以按表查，
 * 查不到写 unknown。 */
static const char *
SemaHandleTypeName(cl_uint type)
{
    switch (type) {
    case CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR: return "CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR";
    case CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR: return "CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KHR";
    case CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KMT_KHR: return "CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_KMT_KHR";
    case CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_NAME_KHR: return "CL_SEMAPHORE_HANDLE_OPAQUE_WIN32_NAME_KHR";
    default: return "unknown";
    }
}

/* 对端进程的一次运行。句柄值是子进程里的值，只有 DuplicateHandle 复制进本进程之后才能用。 */
typedef struct {
    HANDLE Process;
    HANDLE Thread;
    HANDLE StdIn;   /* 父进程留着的写端：关掉它，子进程读到标准输入结束就退出 */
    HANDLE StdOut;  /* 读端，子进程把句柄值写到这里 */
    HANDLE Handle;  /* 复制进本进程的 NT 句柄 */
} DH_PEER;

/* 释放线程要放掉的对象。程序持 Arc<Context>，内核持 Arc<Program>，所以两者也在这一组里：不放掉它们，
 * 上下文不会销毁。缓冲的强引用在入队的命令里，与这两个的次序无关。 */
typedef struct {
    const API *Api;
    cl_program Program;
    cl_kernel Kernel;
    cl_mem Buffers[3];
    cl_command_queue Queue;
    cl_semaphore_khr Sema;
    cl_context Ctx;
    PFN_ReleaseSemaphore ReleaseSema;
    HANDLE Done;
    volatile LONG Step;   /* 0 程序，1 内核，2 缓冲，3 队列，4 信号量，5 上下文，6 完成 */
    cl_int QueueErr;
    cl_int SemaErr;
    cl_int CtxErr;
} DH_RELEASE;

static const char *
DhStepName(LONG step)
{
    switch (step) {
    case 0: return "clReleaseProgram";
    case 1: return "clReleaseKernel";
    case 2: return "clReleaseMemObject";
    case 3: return "clReleaseCommandQueue";
    case 4: return "clReleaseSemaphoreKHR";
    case 5: return "clReleaseContext";
    default: return "(returned)";
    }
}

/* 释放线程：按上面的次序放掉全部对象，最后置 Done。哪一步卡住由 Step 报出来。 */
static DWORD WINAPI
DhReleaseThread(void *arg)
{
    DH_RELEASE *rel = (DH_RELEASE *)arg;
    unsigned i;

    InterlockedExchange(&rel->Step, 0);
    if (rel->Program != NULL) {
        rel->Api->ReleaseProgram(rel->Program);
    }
    InterlockedExchange(&rel->Step, 1);
    if (rel->Kernel != NULL) {
        rel->Api->ReleaseKernel(rel->Kernel);
    }
    InterlockedExchange(&rel->Step, 2);
    for (i = 0; i < 3; i++) {
        if (rel->Buffers[i] != NULL) {
            rel->Api->ReleaseMemObject(rel->Buffers[i]);
        }
    }
    InterlockedExchange(&rel->Step, 3);
    rel->QueueErr = rel->Api->ReleaseCommandQueue(rel->Queue);
    InterlockedExchange(&rel->Step, 4);
    rel->SemaErr = rel->ReleaseSema(rel->Sema);
    InterlockedExchange(&rel->Step, 5);
    rel->CtxErr = rel->Api->ReleaseContext(rel->Ctx);
    InterlockedExchange(&rel->Step, 6);
    SetEvent(rel->Done);
    return 0;
}

/* 从管道读一行，最多等 waitMs 毫秒。返回 1 = 读到一行，0 = 管道断了或超时。
 * 用 PeekNamedPipe 先看有没有数据，避免在 ReadFile 里无限等：子进程可能卡在驱动里。 */
static int
DhReadLine(HANDLE rd, char *line, size_t cap, unsigned waitMs)
{
    double t0 = NowMs();
    size_t used = 0;

    line[0] = '\0';
    for (;;) {
        DWORD avail = 0;
        char c = '\0';
        DWORD got = 0;

        if (!PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL)) {
            return 0;
        }
        if (avail == 0) {
            if (NowMs() - t0 >= (double)waitMs) {
                return 0;
            }
            Sleep(10);
            continue;
        }
        if (!ReadFile(rd, &c, 1, &got, NULL) || got == 0) {
            return 0;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            line[used] = '\0';
            return 1;
        }
        if (used + 1 < cap) {
            line[used++] = c;
            line[used] = '\0';
        }
    }
}

/* 收掉对端进程：先关标准输入的写端让它自己退出，等不到就结束它。 */
static void
DhStopPeer(DH_PEER *peer)
{
    if (peer->StdIn != NULL) {
        CloseHandle(peer->StdIn);
        peer->StdIn = NULL;
        if (peer->Process != NULL) {
            WaitForSingleObject(peer->Process, 2000);
        }
    }
    if (peer->Process != NULL) {
        TerminateProcess(peer->Process, 0);
        CloseHandle(peer->Process);
        peer->Process = NULL;
    }
    if (peer->Thread != NULL) {
        CloseHandle(peer->Thread);
        peer->Thread = NULL;
    }
    if (peer->StdOut != NULL) {
        CloseHandle(peer->StdOut);
        peer->StdOut = NULL;
    }
    if (peer->Handle != NULL) {
        CloseHandle(peer->Handle);
        peer->Handle = NULL;
    }
}

/* 让对端给导出的信号量发信号：往它的标准输入写一行 signal，在 DH_PEER_WAIT_MS 内读回
 * "peer signaled err=<码>"，其间对端打的别的行（peer error: ...）原样转出。返回 1 = 读到 err=0，
 * *signaledAt 写读到回报的时刻；返回 0 = 写不进、读不到或 err 非 0，已打 FAIL 行。 */
static int
DhSignalPeer(DH_PEER *peer, double *signaledAt)
{
    static const char cmd[] = "signal\n";
    char line[256];
    char lastLine[256];
    DWORD wrote = 0;
    double t0 = NowMs();
    double waited;
    int peerErr = 0;
    int got = 0;

    lastLine[0] = '\0';
    printf("   asking the peer to signal the semaphore (payload %llu)\n", (unsigned long long)DH_SEMA_VALUE);
    if (!WriteFile(peer->StdIn, cmd, (DWORD)(sizeof cmd - 1), &wrote, NULL) || wrote != (DWORD)(sizeof cmd - 1)) {
        printf("   FAIL step=peer signal object=peer process param=write \"signal\" to its stdin werr=%lu "
               "(Win32 error)\n", (unsigned long)GetLastError());
        return 0;
    }
    for (;;) {
        double spent = NowMs() - t0;

        if (spent >= (double)DH_PEER_WAIT_MS ||
            !DhReadLine(peer->StdOut, line, sizeof line, (unsigned)((double)DH_PEER_WAIT_MS - spent))) {
            break;
        }
        if (sscanf(line, "peer signaled err=%d", &peerErr) == 1) {
            got = 1;
            break;
        }
        printf("   peer: %s\n", line);
        snprintf(lastLine, sizeof lastLine, "%s", line);
    }
    waited = NowMs() - t0;
    if (!got) {
        printf("   FAIL step=peer signal object=peer process param=wait %u ms for \"peer signaled\" err=0 (no answer "
               "after %.0f ms; last line read from the peer: \"%s\")\n", (unsigned)DH_PEER_WAIT_MS, waited, lastLine);
        return 0;
    }
    if (peerErr != 0) {
        printf("   FAIL step=peer signal object=peer process param=clEnqueueSignalSemaphoresKHR and clFinish in the "
               "peer err=%d (%s) (the peer answered \"%s\" after %.0f ms)\n", peerErr, ClErrorName((cl_int)peerErr),
               line, waited);
        return 0;
    }
    printf("   %s (%.0f ms after the request)\n", line, waited);
    *signaledAt = NowMs();
    return 1;
}

/* 起对端进程，读它导出的句柄值，再把那个句柄复制进本进程。子进程用同一个 exe 加 --peer，
 * 命令行里带上本进程的模式（-icd <路径> 或 -loader）与要导出的句柄类型。 */
static int
DhStartPeer(const char *icdPath, int useLoader, cl_external_semaphore_handle_type_khr handleType, DH_PEER *peer)
{
    WCHAR exe[MAX_PATH * 2];
    WCHAR icdW[MAX_PATH * 2];
    WCHAR cmd[MAX_PATH * 4 + 64];
    SECURITY_ATTRIBUTES sa;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE outRd = NULL;
    HANDLE outWr = NULL;
    HANDLE inRd = NULL;
    HANDLE inWr = NULL;
    DWORD exeLen;
    char line[256];
    unsigned long long value = 0;
    int gotHandle = 0;

    memset(peer, 0, sizeof *peer);
    exeLen = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof exe / sizeof exe[0]));
    if (exeLen == 0 || exeLen >= (DWORD)(sizeof exe / sizeof exe[0])) {
        printf("   FAIL step=GetModuleFileNameW object=this process param=the path of the peer process werr=%lu "
               "(Win32 error)\n", (unsigned long)GetLastError());
        return 0;
    }
    if (useLoader) {
        swprintf(cmd, sizeof cmd / sizeof cmd[0], L"\"%ls\" --peer 0x%x -loader", exe, (unsigned)handleType);
    } else {
        if (MultiByteToWideChar(CP_UTF8, 0, icdPath, -1, icdW, (int)(sizeof icdW / sizeof icdW[0])) <= 0) {
            printf("   FAIL step=MultiByteToWideChar object=%s param=the path of the peer process werr=%lu "
                   "(Win32 error)\n", icdPath, (unsigned long)GetLastError());
            return 0;
        }
        swprintf(cmd, sizeof cmd / sizeof cmd[0], L"\"%ls\" --peer 0x%x -icd \"%ls\"", exe, (unsigned)handleType, icdW);
    }

    sa.nLength = (DWORD)sizeof sa;
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&outRd, &outWr, &sa, 0)) {
        printf("   FAIL step=CreatePipe object=peer stdout param=0 werr=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        return 0;
    }
    if (!CreatePipe(&inRd, &inWr, &sa, 0)) {
        printf("   FAIL step=CreatePipe object=peer stdin param=0 werr=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        CloseHandle(outRd);
        CloseHandle(outWr);
        return 0;
    }
    /* 子进程只继承它用的两个端：句柄值的读端与标准输入的写端留在本进程 */
    SetHandleInformation(outRd, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inWr, HANDLE_FLAG_INHERIT, 0);

    memset(&si, 0, sizeof si);
    si.cb = (DWORD)sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRd;
    si.hStdOutput = outWr;
    si.hStdError = outWr;
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        printf("   FAIL step=CreateProcessW object=%ls param=--peer 0x%x werr=%lu (Win32 error)\n", cmd,
               (unsigned)handleType, (unsigned long)GetLastError());
        CloseHandle(outRd);
        CloseHandle(outWr);
        CloseHandle(inRd);
        CloseHandle(inWr);
        return 0;
    }
    CloseHandle(outWr);
    CloseHandle(inRd);
    peer->Process = pi.hProcess;
    peer->Thread = pi.hThread;
    peer->StdIn = inWr;
    peer->StdOut = outRd;

    /* 读子进程写的句柄值；它写不出来时最多等 DH_PEER_WAIT_MS 毫秒，不在这里无限挂住 */
    while (DhReadLine(peer->StdOut, line, sizeof line, DH_PEER_WAIT_MS)) {
        if (sscanf(line, "peer handle 0x%llx", &value) == 1) {
            gotHandle = 1;
            break;
        }
        printf("   peer: %s\n", line);
    }
    if (!gotHandle) {
        printf("   FAIL step=DhReadLine object=peer process param=\"peer handle\" within %u ms err=0 "
               "(the peer did not export a handle)\n", (unsigned)DH_PEER_WAIT_MS);
        return 0;
    }
    printf("   peer process %lu exported NT handle 0x%llx and signals it only when the probe asks\n",
           (unsigned long)pi.dwProcessId, value);

    if (!DuplicateHandle(peer->Process, (HANDLE)(uintptr_t)value, GetCurrentProcess(), &peer->Handle, 0, FALSE,
                         DUPLICATE_SAME_ACCESS)) {
        printf("   FAIL step=DuplicateHandle object=peer handle 0x%llx param=DUPLICATE_SAME_ACCESS werr=%lu "
               "(Win32 error)\n", value, (unsigned long)GetLastError());
        return 0;
    }
    return 1;
}

/* 对端进程读父进程的一行命令（去掉行尾的 \r\n，超长的部分丢弃）。返回 0 = 标准输入结束或读失败。 */
static int
PeerReadLine(char *line, size_t cap)
{
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    size_t used = 0;

    line[0] = '\0';
    for (;;) {
        char c = '\0';
        DWORD got = 0;

        if (!ReadFile(in, &c, 1, &got, NULL) || got == 0) {
            return 0;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            return 1;
        }
        if (used + 1 < cap) {
            line[used++] = c;
            line[used] = '\0';
        }
    }
}

/* 对端进程：建一个可导出的信号量，导出 NT 句柄，把句柄值打到标准输出，然后逐行读父进程的命令。
 * 收到 signal 时建一条队列（只建一次），对导出的信号量入队发信号（取值 DH_SEMA_VALUE）并 clFinish，
 * 打一行 "peer signaled err=<码>"；收到别的输入或标准输入结束就退出。它不放信号量。
 * 输出有 "peer handle 0x<值>" 与 "peer signaled err=<码>" 两种行，出错时另打 "peer error: ..."，
 * 父进程把这些行原样转出来。 */
static int
PeerRun(const char *icdPath, int useLoader, cl_external_semaphore_handle_type_khr handleType)
{
    HMODULE mod = NULL;
    PFN_GetExtensionFunctionAddress ext = NULL;
    PFN_GetExtensionFunctionAddressForPlatform extPlatform = NULL;
    clGetPlatformIDs_fn getPlatforms = NULL;
    clIcdGetPlatformIDsKHR_fn icdGetPlatforms = NULL;
    clGetDeviceIDs_fn getDeviceIDs = NULL;
    clCreateContext_fn createContext = NULL;
    PFN_CreateSemaphore create = NULL;
    PFN_GetSemaphoreHandleForType getHandle = NULL;
    const char *how = NULL;
    cl_platform_id platform = NULL;
    cl_uint platformCount = 0;
    cl_device_id dev = NULL;
    cl_context ctx = NULL;
    cl_semaphore_khr sema = NULL;
    cl_semaphore_properties_khr props[6];
    void *handle = NULL;
    size_t handleSize = 0;
    cl_int err = CL_SUCCESS;
    clCreateCommandQueueWithProperties_fn createQueueProps = NULL;
    PFN_CreateCommandQueue createQueue = NULL;
    clFinish_fn finish = NULL;
    PFN_EnqueueSignalSemaphores signalSema = NULL;
    cl_command_queue queue = NULL;
    const cl_semaphore_payload_khr payload = DH_SEMA_VALUE;

    if (useLoader) {
        mod = LoadLibraryW(L"OpenCL.dll");
        if (mod == NULL) {
            printf("peer error: LoadLibraryW OpenCL.dll werr=%lu\n", (unsigned long)GetLastError());
            return 1;
        }
        getPlatforms = (clGetPlatformIDs_fn)(void *)GetProcAddress(mod, "clGetPlatformIDs");
        getDeviceIDs = (clGetDeviceIDs_fn)(void *)GetProcAddress(mod, "clGetDeviceIDs");
        createContext = (clCreateContext_fn)(void *)GetProcAddress(mod, "clCreateContext");
        ext = (PFN_GetExtensionFunctionAddress)(void *)GetProcAddress(mod, "clGetExtensionFunctionAddress");
        extPlatform = (PFN_GetExtensionFunctionAddressForPlatform)(void *)GetProcAddress(
            mod, "clGetExtensionFunctionAddressForPlatform");
        /* 发信号用的队列入口：只在收到 signal 时用，缺了到那时再报 */
        createQueueProps = (clCreateCommandQueueWithProperties_fn)(void *)GetProcAddress(
            mod, "clCreateCommandQueueWithProperties");
        createQueue = (PFN_CreateCommandQueue)(void *)GetProcAddress(mod, "clCreateCommandQueue");
        finish = (clFinish_fn)(void *)GetProcAddress(mod, "clFinish");
        if (getPlatforms == NULL || getDeviceIDs == NULL || createContext == NULL) {
            printf("peer error: OpenCL.dll does not export clGetPlatformIDs, clGetDeviceIDs or clCreateContext\n");
            return 1;
        }
        err = getPlatforms(0, NULL, &platformCount);
    } else {
        WCHAR wide[MAX_PATH * 2];
        struct _cl_icd_dispatch *d;

        if (MultiByteToWideChar(CP_UTF8, 0, icdPath, -1, wide, (int)(sizeof wide / sizeof wide[0])) <= 0) {
            printf("peer error: MultiByteToWideChar %s werr=%lu\n", icdPath, (unsigned long)GetLastError());
            return 1;
        }
        mod = LoadLibraryW(wide);
        if (mod == NULL) {
            printf("peer error: LoadLibraryW %s werr=%lu\n", icdPath, (unsigned long)GetLastError());
            return 1;
        }
        ext = (PFN_GetExtensionFunctionAddress)(void *)GetProcAddress(mod, "clGetExtensionFunctionAddress");
        if (ext == NULL) {
            printf("peer error: the ICD does not export clGetExtensionFunctionAddress\n");
            return 1;
        }
        icdGetPlatforms = (clIcdGetPlatformIDsKHR_fn)ext("clIcdGetPlatformIDsKHR");
        if (icdGetPlatforms == NULL) {
            printf("peer error: clGetExtensionFunctionAddress does not return clIcdGetPlatformIDsKHR\n");
            return 1;
        }
        err = icdGetPlatforms(0, NULL, &platformCount);
        if (err == CL_SUCCESS && platformCount != 0) {
            err = icdGetPlatforms(1, &platform, NULL);
        }
        if (err != CL_SUCCESS || platform == NULL) {
            printf("peer error: clIcdGetPlatformIDsKHR err=%d (%s)\n", (int)err, ClErrorName(err));
            return 1;
        }
        d = *(struct _cl_icd_dispatch *const *)(const void *)platform;
        if (d == NULL) {
            printf("peer error: the platform has no dispatch table\n");
            return 1;
        }
        getDeviceIDs = d->clGetDeviceIDs;
        createContext = d->clCreateContext;
        createQueue = d->clCreateCommandQueue;
#ifdef CL_VERSION_2_0
        createQueueProps = d->clCreateCommandQueueWithProperties;
#endif
        finish = d->clFinish;
        extPlatform = IcdExtLookup(platform);
    }
    if (getPlatforms != NULL) {
        if (err == CL_SUCCESS && platformCount != 0) {
            err = getPlatforms(1, &platform, NULL);
        }
        if (err != CL_SUCCESS || platform == NULL) {
            printf("peer error: clGetPlatformIDs err=%d (%s)\n", (int)err, ClErrorName(err));
            return 1;
        }
    }
    if (getDeviceIDs == NULL || createContext == NULL) {
        printf("peer error: the implementation does not provide clGetDeviceIDs or clCreateContext\n");
        return 1;
    }
    err = getDeviceIDs(platform, CL_DEVICE_TYPE_ALL, 1, &dev, NULL);
    if (err != CL_SUCCESS || dev == NULL) {
        printf("peer error: clGetDeviceIDs err=%d (%s)\n", (int)err, ClErrorName(err));
        return 1;
    }
    ctx = createContext(NULL, 1, &dev, NULL, NULL, &err);
    if (ctx == NULL || err != CL_SUCCESS) {
        printf("peer error: clCreateContext err=%d (%s)\n", (int)err, ClErrorName(err));
        return 1;
    }

    create = (PFN_CreateSemaphore)ResolveOptional(mod, platform, extPlatform, ext,
                                                  "clCreateSemaphoreWithPropertiesKHR", &how);
    getHandle = (PFN_GetSemaphoreHandleForType)ResolveOptional(mod, platform, extPlatform, ext,
                                                               "clGetSemaphoreHandleForTypeKHR", &how);
    if (create == NULL || getHandle == NULL) {
        printf("peer error: clCreateSemaphoreWithPropertiesKHR or clGetSemaphoreHandleForTypeKHR is not available\n");
        return 1;
    }

    /* 建时就带上导出句柄类型：不带时 clGetSemaphoreHandleForTypeKHR 回 CL_INVALID_VALUE。
     * 规范规定 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR 的取值是一张"以 CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR
     * 结尾的句柄类型表"（cl_khr_external_semaphore 扩展规范的 clCreateSemaphoreWithPropertiesKHR 属性表一节，
     * 示例在句柄类型之后紧排结束符再排下一属性），结束符不写时实现把其后的属性也数进类型表，
     * 类型表长度不符的创建被拒（rusticl 对长度不为 1 的表回 CL_INVALID_VALUE）。 */
    props[0] = CL_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR;
    props[1] = (cl_semaphore_properties_khr)handleType;
    props[2] = CL_SEMAPHORE_EXPORT_HANDLE_TYPES_LIST_END_KHR;
    props[3] = CL_SEMAPHORE_TYPE_KHR;
    props[4] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[5] = 0;
    sema = create(ctx, props, &err);
    if (sema == NULL || err != CL_SUCCESS) {
        printf("peer error: clCreateSemaphoreWithPropertiesKHR handle type 0x%x err=%d (%s)\n", (unsigned)handleType,
               (int)err, ClErrorName(err));
        return 1;
    }
    err = getHandle(sema, dev, handleType, sizeof handle, &handle, &handleSize);
    if (err != CL_SUCCESS || handle == NULL) {
        printf("peer error: clGetSemaphoreHandleForTypeKHR handle type 0x%x err=%d (%s)\n", (unsigned)handleType,
               (int)err, ClErrorName(err));
        return 1;
    }

    printf("peer handle 0x%llx\n", (unsigned long long)(uintptr_t)handle);

    /* 逐行读父进程的命令：signal 给导出的信号量发一次信号并回报结果。标准输入结束（父进程关掉写端、
     * 退出或收掉本进程）或读到别的输入就退出，避免留下孤儿进程。 */
    for (;;) {
        char cmd[32];

        if (!PeerReadLine(cmd, sizeof cmd) || strcmp(cmd, "signal") != 0) {
            break;
        }
        err = CL_SUCCESS;
        /* 发信号用的队列只建一次；建不出来时下一次 signal 再试 */
        if (queue == NULL) {
            if (signalSema == NULL) {
                signalSema = (PFN_EnqueueSignalSemaphores)ResolveOptional(mod, platform, extPlatform, ext,
                                                                          "clEnqueueSignalSemaphoresKHR", &how);
            }
            if (signalSema == NULL || finish == NULL || (createQueueProps == NULL && createQueue == NULL)) {
                printf("peer error: clEnqueueSignalSemaphoresKHR %s, clFinish %s, queue entry %s\n",
                       signalSema != NULL ? "found" : "missing", finish != NULL ? "found" : "missing",
                       (createQueueProps != NULL || createQueue != NULL) ? "found" : "missing");
                err = CL_INVALID_OPERATION;
            } else if (createQueueProps != NULL) {
                cl_queue_properties qprops = 0;

                queue = createQueueProps(ctx, dev, &qprops, &err);
            } else {
                queue = createQueue(ctx, dev, 0, &err);
            }
            if (err == CL_SUCCESS && queue == NULL) {
                err = CL_INVALID_COMMAND_QUEUE;
            }
            if (queue == NULL) {
                printf("peer error: creating the queue for the signal err=%d (%s)\n", (int)err, ClErrorName(err));
            }
        }
        if (err == CL_SUCCESS) {
            err = signalSema(queue, 1, &sema, &payload, 0, NULL, NULL);
            if (err != CL_SUCCESS) {
                printf("peer error: clEnqueueSignalSemaphoresKHR payload=%llu err=%d (%s)\n",
                       (unsigned long long)payload, (int)err, ClErrorName(err));
            }
        }
        if (err == CL_SUCCESS) {
            err = finish(queue);
            if (err != CL_SUCCESS) {
                printf("peer error: clFinish after the signal err=%d (%s)\n", (int)err, ClErrorName(err));
            }
        }
        printf("peer signaled err=%d\n", (int)err);
    }
    return 0;
}

/* 超时时打印取栈的办法。queueIds 是建队列时出现的线程号（本队列的线程），列出其中还在的，取栈时看
 * 它们：队列线程的栈会经过 PipeContext::drop 里的 flush().wait() 或 D3DKMTDestroyContext。 */
static void
DhPrintStackHelp(const DWORD *queueIds, unsigned queueIdCount)
{
    DWORD ids[DH_THREADS_MAX];
    int snapOk = 0;
    unsigned count = DhThreads(ids, DH_THREADS_MAX, &snapOk);
    unsigned i;
    DWORD pid = GetCurrentProcessId();

    if (!snapOk) {
        printf("   the thread list could not be read (CreateToolhelp32Snapshot failed)\n");
    }
    if (count > DH_THREADS_MAX) {
        count = DH_THREADS_MAX;
    }
    printf("   take a stack of this process (pid %lu):\n", (unsigned long)pid);
    for (i = 0; i < queueIdCount; i++) {
        if (DhHasThread(ids, count, queueIds[i])) {
            printf("   thread %lu appeared when this queue was created and is still there: report its stack\n",
                   (unsigned long)queueIds[i]);
        }
    }
    printf("   1. make a dump: Task Manager > Details > right-click clprobe.exe > Create dump file, or\n");
    printf("      procdump -ma %lu clprobe-destroyhang.dmp when procdump is available\n", (unsigned long)pid);
    printf("   2. write \"~*k\" to a command file and run\n");
    printf("      kd -z clprobe-destroyhang.dmp -y <symbols> -cf <command file>\n");
    printf("   3. the stack through flush().wait() or D3DKMTDestroyContext is the one to report\n");
}

/* 释放线程返回之后打印三个释放的错误码。错误码只告警：这一项的判据是队列线程有没有收尾，不是释放
 * 返回了什么。 */
static void
DhReportRelease(const DH_RELEASE *rel, double relStart)
{
    printf("   the release returned %.0f ms after it started\n", NowMs() - relStart);
    printf("   clReleaseCommandQueue err=%d (%s)\n", (int)rel->QueueErr, ClErrorName(rel->QueueErr));
    printf("   clReleaseSemaphoreKHR   err=%d (%s)\n", (int)rel->SemaErr, ClErrorName(rel->SemaErr));
    printf("   clReleaseContext        err=%d (%s)\n", (int)rel->CtxErr, ClErrorName(rel->CtxErr));
    if (rel->QueueErr != CL_SUCCESS || rel->SemaErr != CL_SUCCESS || rel->CtxErr != CL_SUCCESS) {
        printf("   WARN step=clReleaseContext object=context param=the queue, the semaphore and the context "
               "err=%d (%s) (a release returned an error; the criterion is that the queue threads exit)\n",
               (int)rel->CtxErr, ClErrorName(rel->CtxErr));
    }
}

/* 导入对端导出的信号量，排一次 GPU 等待与一个作业，再在工作线程里释放程序、内核、缓冲、队列、信号量
 * 与上下文。队列由本项自己建：建队列前后各记一次线程号，两次之差是本队列的线程（销毁在队列线程的
 * 收尾里，见文件头的注释）。释放开始 DH_UNSIGNALED_MS 后只打一行 INFO（规范要求命令完成之后队列才
 * 删除，对端不发信号时队列线程不退出是符合规范的）；再让对端发信号，之后 DH_TEARDOWN_MS 内释放返回、
 * 本队列的线程都消失为通过。对端回不来或 err 非 0 记 FAIL；发信号之后超时打印取栈的办法，置
 * g_destroyhangHung，由主流程以 2 退出；释放线程还没返回时也置它，主流程不能再放同一组对象。建队列
 * 没有多出线程、或取不到线程列表时，判据退回"发信号之后释放返回"。内核是否还等在那里打一行说明，
 * 释放返回的错误码打 WARN，都不改结论，也不跳过释放。 */
static int
RunDestroyhang(const API *api, cl_context *ctxIO, cl_program *programIO, cl_device_id dev,
               HMODULE mod, cl_platform_id platform, PFN_GetExtensionFunctionAddressForPlatform extPlatform,
               PFN_GetExtensionFunctionAddress ext, const char *icdPath, int useLoader)
{
    cl_context ctx = *ctxIO;
    cl_command_queue queue = NULL;
    cl_program program = *programIO;
    cl_uint importTypes[DH_HANDLE_TYPES_MAX];
    cl_uint exportTypes[DH_HANDLE_TYPES_MAX];
    size_t importBytes = 0;
    size_t exportBytes = 0;
    size_t importCount = 0;
    size_t exportCount = 0;
    cl_external_semaphore_handle_type_khr handleType = 0;
    int preferDx = 0;
    PFN_CreateSemaphore create = NULL;
    PFN_ReleaseSemaphore release = NULL;
    PFN_EnqueueWaitSemaphores waitSema = NULL;
    const char *howCreate = NULL;
    const char *howRelease = NULL;
    const char *howWait = NULL;
    DH_PEER peer;
    cl_semaphore_properties_khr props[5];
    cl_semaphore_khr sema = NULL;
    cl_semaphore_payload_khr payload = DH_SEMA_VALUE;
    cl_kernel kernel = NULL;
    cl_mem buffers[3] = {NULL, NULL, NULL};
    cl_float inA[DH_ITEMS];
    cl_float inB[DH_ITEMS];
    cl_uint nElem = DH_ITEMS;
    const size_t items = DH_ITEMS;
    cl_event ev = NULL;
    /* 释放线程在超时之后仍在跑，它读的结构不能放在本函数的栈上 */
    static DH_RELEASE rel;
    DWORD baseIds[DH_THREADS_MAX];
    DWORD afterIds[DH_THREADS_MAX];
    DWORD queueIds[DH_THREADS_MAX];
    unsigned baseIdCount = 0;
    unsigned afterIdCount = 0;
    unsigned queueIdCount = 0;
    unsigned baseThreads = 0;
    unsigned afterThreads = 0;
    unsigned nowThreads = 0;
    unsigned left = 0;
    int baseOk = 0;
    int afterOk = 0;
    int snapOk = 0;
    int overflow = 0;
    int judgeThreads = 1;
    int relDone = 0;
    const char *stepName = NULL;
    const char *paramText = NULL;
    double relStart = 0.0;
    double signaledAt = 0.0;
    double exitMs = 0.0;
    int handedOff = 0;
    cl_int err = CL_SUCCESS;
    char exts[EXT_BUF];
    char param[128];
    size_t i;
    size_t j;
    int ok = 1;

    memset(&peer, 0, sizeof peer);
    memset(&rel, 0, sizeof rel);

    /* 设备不报信号量扩展时不能建也不能导入：rusticl 的 create_semaphore 直接取屏幕的钩子，
     * 钩子为空时进程会崩（llvmpipe 就是这样），所以先核扩展再调入口。 */
    err = api->GetDeviceInfo(dev, CL_DEVICE_EXTENSIONS, sizeof exts, exts, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_EXTENSIONS", err);
        return 0;
    }
    exts[sizeof exts - 1] = '\0';
    if (strstr(exts, "cl_khr_semaphore") == NULL || strstr(exts, "cl_khr_external_semaphore") == NULL) {
        printf("   FAIL step=clGetDeviceInfo object=device param=CL_DEVICE_EXTENSIONS err=0 (cl_khr_semaphore and "
               "cl_khr_external_semaphore are needed to import a semaphore; this device does not report both)\n");
        return 0;
    }

    /* 导入与导出两张表都要有同一个类型：对端按它导出，本进程按它导入 */
    err = api->GetDeviceInfo(dev, CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR, sizeof importTypes, importTypes,
                             &importBytes);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR", err);
        return 0;
    }
    err = api->GetDeviceInfo(dev, CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR, sizeof exportTypes, exportTypes,
                             &exportBytes);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR", err);
        return 0;
    }
    importCount = importBytes / sizeof importTypes[0];
    exportCount = exportBytes / sizeof exportTypes[0];
    if (importCount > DH_HANDLE_TYPES_MAX) {
        importCount = DH_HANDLE_TYPES_MAX;
    }
    if (exportCount > DH_HANDLE_TYPES_MAX) {
        exportCount = DH_HANDLE_TYPES_MAX;
    }

    /* 优先 D3D12 栅栏（0x2059）：rusticl 导入的信号量按应用给的取值等，对端不发信号就等不到。
     * 设备只报别的类型时取第一个两边都报的，并把用了哪一个打出来。 */
    for (i = 0; i < importCount && handleType == 0; i++) {
        if (importTypes[i] != (cl_uint)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR) {
            continue;
        }
        for (j = 0; j < exportCount; j++) {
            if (exportTypes[j] == importTypes[i]) {
                handleType = importTypes[i];
                preferDx = 1;
                break;
            }
        }
    }
    for (i = 0; i < importCount && handleType == 0; i++) {
        if (importTypes[i] == 0) {
            continue;
        }
        for (j = 0; j < exportCount; j++) {
            if (exportTypes[j] == importTypes[i]) {
                handleType = importTypes[i];
                break;
            }
        }
    }
    if (handleType == 0) {
        printf("   FAIL step=clGetDeviceInfo object=device param=CL_DEVICE_SEMAPHORE_IMPORT_HANDLE_TYPES_KHR|"
               "CL_DEVICE_SEMAPHORE_EXPORT_HANDLE_TYPES_KHR err=0 (no handle type is in both lists: %u import, "
               "%u export)\n", (unsigned)importCount, (unsigned)exportCount);
        return 0;
    }
    printf("   semaphore handle type 0x%x (%s)\n", (unsigned)handleType, SemaHandleTypeName(handleType));
    if (!preferDx) {
        printf("   this is the first type that both the import and the export list report; the device does not\n");
        printf("   report 0x%x (CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR)\n",
               (unsigned)CL_SEMAPHORE_HANDLE_D3D12_FENCE_KHR);
    }

    create = (PFN_CreateSemaphore)ResolveOptional(mod, platform, extPlatform, ext,
                                                  "clCreateSemaphoreWithPropertiesKHR", &howCreate);
    release = (PFN_ReleaseSemaphore)ResolveOptional(mod, platform, extPlatform, ext, "clReleaseSemaphoreKHR",
                                                    &howRelease);
    waitSema = (PFN_EnqueueWaitSemaphores)ResolveOptional(mod, platform, extPlatform, ext,
                                                          "clEnqueueWaitSemaphoresKHR", &howWait);
    printf("   %-38s %p (%s)\n", "clCreateSemaphoreWithPropertiesKHR", (void *)create, howCreate);
    printf("   %-38s %p (%s)\n", "clReleaseSemaphoreKHR", (void *)release, howRelease);
    printf("   %-38s %p (%s)\n", "clEnqueueWaitSemaphoresKHR", (void *)waitSema, howWait);
    if (create == NULL || release == NULL || waitSema == NULL) {
        printf("   FAIL step=resolve object=entry point param=clCreateSemaphoreWithPropertiesKHR|"
               "clReleaseSemaphoreKHR|clEnqueueWaitSemaphoresKHR err=0 (null entry)\n");
        return 0;
    }

    /* 这一项自己建一条队列，不用主流程那条：建之前的线程号就是判据的基线，建队列之后才出现的线程号
     * 都消失了，队列线程才退出了。 */
    baseThreads = DhThreads(baseIds, DH_THREADS_MAX, &baseOk);
    baseIdCount = baseThreads < DH_THREADS_MAX ? baseThreads : DH_THREADS_MAX;
    queue = MakeQueue(api, ctx, dev, &err, &stepName, &paramText);
    if (queue == NULL || err != CL_SUCCESS) {
        FailStep(stepName, "queue:destroyhang", paramText, err);
        return 0;
    }
    afterThreads = DhThreads(afterIds, DH_THREADS_MAX, &afterOk);
    afterIdCount = afterThreads < DH_THREADS_MAX ? afterThreads : DH_THREADS_MAX;
    printf("   threads before this queue: %u; after creating it: %u\n", baseThreads, afterThreads);
    if (!baseOk || !afterOk || baseThreads >= DH_THREADS_MAX || afterThreads >= DH_THREADS_MAX) {
        printf("   note: the thread list could not be read, or it has more than %u entries, so the probe\n",
               (unsigned)DH_THREADS_MAX);
        printf("   cannot see the queue teardown separately from the release; the criterion falls back to\n");
        printf("   the release returning on this run\n");
        judgeThreads = 0;
    } else if (DhCountNewThreads(baseIds, baseIdCount, afterIds, afterIdCount) == 0) {
        printf("   note: creating this queue added no thread, so the probe cannot see the queue teardown\n");
        printf("   separately from the release on this implementation (rusticl adds two threads); the\n");
        printf("   criterion falls back to the release returning on this run\n");
        judgeThreads = 0;
    } else {
        /* 本队列的线程：建队列之后的快照里有、建之前没有的线程号。之后出现的别的线程不算在内 */
        for (i = 0; i < afterIdCount; i++) {
            if (!DhHasThread(baseIds, baseIdCount, afterIds[i])) {
                queueIds[queueIdCount++] = afterIds[i];
            }
        }
        printf("   threads that appeared with this queue: %u\n", queueIdCount);
    }

    if (!DhStartPeer(icdPath, useLoader, handleType, &peer)) {
        DhStopPeer(&peer);
        api->ReleaseCommandQueue(queue);
        return 0;
    }

    /* 按句柄导入：属性名就是句柄类型，后面跟一个句柄值 */
    props[0] = (cl_semaphore_properties_khr)handleType;
    props[1] = (cl_semaphore_properties_khr)(uintptr_t)peer.Handle;
    props[2] = CL_SEMAPHORE_TYPE_KHR;
    props[3] = (cl_semaphore_properties_khr)CL_SEMAPHORE_TYPE_BINARY_KHR;
    props[4] = 0;
    sema = create(ctx, props, &err);
    if (sema == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "handle type 0x%x handle=0x%llx", (unsigned)handleType,
                 (unsigned long long)(uintptr_t)peer.Handle);
        FailStep("clCreateSemaphoreWithPropertiesKHR", "semaphore:imported", param, err);
        ok = 0;
        goto done;
    }

    kernel = api->CreateKernel(program, "vecadd", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:vecadd", "name=vecadd", err);
        ok = 0;
        goto done;
    }
    for (i = 0; i < DH_ITEMS; i++) {
        inA[i] = (cl_float)i;
        inB[i] = (cl_float)(DH_ITEMS - i);
    }
    buffers[0] = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, sizeof inA, inA, &err);
    if (buffers[0] != NULL && err == CL_SUCCESS) {
        buffers[1] = api->CreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, sizeof inB, inB, &err);
    }
    if (buffers[1] != NULL && err == CL_SUCCESS) {
        buffers[2] = api->CreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof inA, NULL, &err);
    }
    if (buffers[0] == NULL || buffers[1] == NULL || buffers[2] == NULL || err != CL_SUCCESS) {
        snprintf(param, sizeof param, "size=%llu flags=READ_ONLY|COPY_HOST_PTR or READ_WRITE",
                 (unsigned long long)sizeof inA);
        FailStep("clCreateBuffer", "buffer:destroyhang a|b|c", param, err);
        ok = 0;
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof buffers[0], &buffers[0]);
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 1, sizeof buffers[1], &buffers[1]);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 2, sizeof buffers[2], &buffers[2]);
    }
    if (err == CL_SUCCESS) {
        err = api->SetKernelArg(kernel, 3, sizeof nElem, &nElem);
    }
    if (err != CL_SUCCESS) {
        FailStep("clSetKernelArg", "kernel:vecadd", "arg index 0..3", err);
        ok = 0;
        goto done;
    }

    /* 排一次 GPU 等待：对端收到 signal 之前不发信号，这个点到不了，后面的作业也就不会执行 */
    err = waitSema(queue, 1, &sema, &payload, 0, NULL, NULL);
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "num_sema_objects=1 payload=%llu", (unsigned long long)payload);
        FailStep("clEnqueueWaitSemaphoresKHR", "queue:destroyhang", param, err);
        ok = 0;
        goto done;
    }
    err = api->EnqueueNDRangeKernel(queue, kernel, 1, NULL, &items, NULL, 0, NULL, &ev);
    if (err != CL_SUCCESS) {
        snprintf(param, sizeof param, "global=%u", (unsigned)items);
        FailStep("clEnqueueNDRangeKernel", "kernel:vecadd", param, err);
        ok = 0;
        goto done;
    }
    if (api->Flush != NULL) {
        err = api->Flush(queue);
        if (err != CL_SUCCESS) {
            FailStep("clFlush", "queue:destroyhang", "after the wait and the kernel", err);
            ok = 0;
            goto done;
        }
    } else {
        printf("   WARN step=resolve object=entry point param=clFlush err=0 (null entry; the queue may not have\n");
        printf("   submitted the wait and the kernel)\n");
    }

    /* 作业若已完成或事件带错误码，说明这一项没有造出"被永不满足的等待扣住"的情形。这一条只告警：
     * 判据是队列线程退出（建队列之后才出现的线程号都消失），内核的状态不改这一项的结论，也不跳过
     * 释放。 */
    if (api->GetEventInfo != NULL) {
        cl_int status = CL_QUEUED;
        cl_int qerr = CL_SUCCESS;
        double t0 = NowMs();

        for (;;) {
            qerr = api->GetEventInfo(ev, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof status, &status, NULL);
            if (qerr != CL_SUCCESS || status <= CL_COMPLETE || NowMs() - t0 >= (double)DH_POLL_MS) {
                break;
            }
            Sleep(DH_POLL_STEP_MS);
        }
        if (qerr != CL_SUCCESS) {
            printf("   WARN step=clGetEventInfo object=kernel:vecadd param=CL_EVENT_COMMAND_EXECUTION_STATUS err=%d "
                   "(%s) (the probe cannot tell whether the kernel is still waiting; the release is still tested)\n",
                   (int)qerr, ClErrorName(qerr));
        } else if (status == CL_COMPLETE) {
            printf("   WARN step=clGetEventInfo object=kernel:vecadd param=CL_EVENT_COMMAND_EXECUTION_STATUS err=0 "
                   "(the kernel completed although the peer has not signalled the semaphore; the release is still "
                   "tested)\n");
        } else if (status < CL_COMPLETE) {
            printf("   WARN step=clGetEventInfo object=kernel:vecadd param=CL_EVENT_COMMAND_EXECUTION_STATUS err=%d "
                   "(%s) (the kernel failed before the release; the release is still tested)\n", (int)status,
                   ClErrorName(status));
        } else {
            printf("   the kernel is still waiting for the semaphore after %u ms (status %d)\n", (unsigned)DH_POLL_MS,
                   (int)status);
        }
    } else {
        printf("   WARN step=resolve object=entry point param=clGetEventInfo err=0 (null entry; the probe cannot\n");
        printf("   check that the kernel is still waiting for the semaphore)\n");
    }

    if (g_dhNoReuse) {
        printf("   RUSTICL_DEBUG carries no_reuse_context: the queue context is destroyed at release, not pooled\n");
    } else {
        printf("   note: RUSTICL_DEBUG does not carry no_reuse_context; with the default reuse_context the queue\n");
        printf("   context goes into the reuse pool and D3DKMTDestroyContext does not run at release\n");
    }

    /* 释放放在工作线程里：释放或销毁不返回时主线程要能超时退出 */
    rel.Api = api;
    rel.Program = program;
    rel.Kernel = kernel;
    rel.Buffers[0] = buffers[0];
    rel.Buffers[1] = buffers[1];
    rel.Buffers[2] = buffers[2];
    rel.Queue = queue;
    rel.Sema = sema;
    rel.Ctx = ctx;
    rel.ReleaseSema = release;
    rel.Done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (rel.Done == NULL) {
        printf("   FAIL step=CreateEventW object=the release thread param=0 werr=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        ok = 0;
        goto done;
    }
    if (CreateThread(NULL, 0, DhReleaseThread, &rel, 0, NULL) == NULL) {
        printf("   FAIL step=CreateThread object=the release thread param=0 werr=%lu (Win32 error)\n",
               (unsigned long)GetLastError());
        ok = 0;
        goto done;
    }
    handedOff = 1;
    printf("   releasing the program, the kernel, the buffers, the queue, the semaphore and the context\n");
    relStart = NowMs();

    /* 第一段：对端还没有发信号。规范要求队列上排的命令完成之后队列才删除，这时释放返回与否、本队列的
     * 线程在不在都不判，只打一行 INFO。 */
    if (WaitForSingleObject(rel.Done, DH_UNSIGNALED_MS) == WAIT_OBJECT_0) {
        relDone = 1;
        *ctxIO = NULL;
        *programIO = NULL;
        DhReportRelease(&rel, relStart);
    }
    if (judgeThreads) {
        left = DhQueueThreadsLeft(queueIds, queueIdCount, &nowThreads, &snapOk, &overflow);
    }
    printf("   INFO destroyhang.unsignaled after %u ms: release %s%s; ", (unsigned)DH_UNSIGNALED_MS,
           relDone ? "returned" : "still in ", relDone ? "" : DhStepName(rel.Step));
    if (!judgeThreads) {
        printf("thread criterion not used");
    } else if (!snapOk) {
        printf("queue threads unknown (CreateToolhelp32Snapshot failed)");
    } else {
        printf("queue threads left %u of %u%s, threads now %u", left, queueIdCount,
               overflow ? " (list truncated)" : "", nowThreads);
    }
    printf(" (not judged: a queue is deleted only after its commands complete)\n");

    /* 第二段：让对端发信号。对端回不来或 err 非 0 记 FAIL；这时释放线程还没返回的话，它手里的对象
     * 还没放完，主流程不能再放，按挂住处理、以 2 退出。 */
    if (!DhSignalPeer(&peer, &signaledAt)) {
        ok = 0;
        if (!relDone && WaitForSingleObject(rel.Done, 0) == WAIT_OBJECT_0) {
            relDone = 1;
            *ctxIO = NULL;
            *programIO = NULL;
            DhReportRelease(&rel, relStart);
        }
        if (!relDone) {
            printf("   the release has not returned (still in %s) and the peer did not signal: the probe "
                   "terminates the peer process now and exits with code 2\n", DhStepName(rel.Step));
            g_destroyhangHung = 1;
        }
        goto done;
    }

    /* 第三段：发信号之后每 DH_POLL_STEP_MS 看一次，DH_TEARDOWN_MS 内释放返回、本队列的线程都消失为通过。
     * 取不到线程列表不算"线程都消失"，继续轮询到超时；线程多到记不下时列表被截断，这一轮判不了，
     * 按"释放返回"处理。 */
    for (;;) {
        if (!relDone && WaitForSingleObject(rel.Done, 0) == WAIT_OBJECT_0) {
            relDone = 1;
            *ctxIO = NULL;
            *programIO = NULL;
            DhReportRelease(&rel, relStart);
        }
        if (relDone) {
            if (!judgeThreads) {
                break;
            }
            left = DhQueueThreadsLeft(queueIds, queueIdCount, &nowThreads, &snapOk, &overflow);
            if (snapOk && (overflow || left == 0)) {
                break;
            }
        }
        if (NowMs() - signaledAt >= (double)DH_TEARDOWN_MS) {
            break;
        }
        Sleep(DH_POLL_STEP_MS);
    }
    exitMs = NowMs() - signaledAt;
    if (!relDone) {
        printf("   FAIL step=%s object=context param=wait %u ms after the peer signaled err=0 (the release did not "
               "return)\n", DhStepName(rel.Step), (unsigned)DH_TEARDOWN_MS);
        DhPrintStackHelp(queueIds, queueIdCount);
        printf("   the probe terminates the peer process now and exits with code 2\n");
        g_destroyhangHung = 1;
        ok = 0;
        goto done;
    }
    if (!judgeThreads) {
        printf("   the release returned %.0f ms after the peer signaled; this run does not use the thread criterion "
               "(see the note above)\n", exitMs);
    } else if (!snapOk) {
        printf("   threads: %u before this queue, %u after creating it; the last snapshot failed\n",
               baseThreads, afterThreads);
        printf("   FAIL step=queue teardown object=context param=wait %u ms after the peer signaled err=0 (the "
               "thread list could not be read: CreateToolhelp32Snapshot failed; that is not counted as the threads "
               "that appeared with this queue being gone)\n", (unsigned)DH_TEARDOWN_MS);
        DhPrintStackHelp(queueIds, queueIdCount);
        printf("   the probe terminates the peer process now and exits with code 2\n");
        g_destroyhangHung = 1;
        ok = 0;
        goto done;
    } else {
        printf("   threads: %u before this queue, %u after creating it, %u now; %u of the %u that appeared with "
               "this queue are left\n", baseThreads, afterThreads, nowThreads, left, queueIdCount);
        if (overflow) {
            printf("   note: the thread list has more than %u entries now, so the probe cannot tell whether the\n"
                   "   threads that appeared with this queue are gone; the criterion falls back to the release\n"
                   "   returning on this run\n", (unsigned)DH_THREADS_MAX);
        } else if (left != 0) {
            printf("   FAIL step=queue teardown object=context param=wait %u ms after the peer signaled err=0 (the "
                   "release returned but %u of the %u thread(s) that appeared with this queue are still there: the "
                   "queue teardown has not returned)\n", (unsigned)DH_TEARDOWN_MS, left, queueIdCount);
            DhPrintStackHelp(queueIds, queueIdCount);
            printf("   the probe terminates the peer process now and exits with code 2\n");
            g_destroyhangHung = 1;
            ok = 0;
            goto done;
        } else {
            printf("   the threads that appeared with this queue are gone %.0f ms after the peer signaled: the queue "
                   "teardown returned (D3DKMTDestroyContext ran)\n", exitMs);
        }
    }

done:
    DhStopPeer(&peer);
    if (ev != NULL && api->ReleaseEvent != NULL) {
        api->ReleaseEvent(ev);
    }
    if (!handedOff) {
        if (kernel != NULL) {
            api->ReleaseKernel(kernel);
        }
        for (i = 0; i < 3; i++) {
            if (buffers[i] != NULL) {
                api->ReleaseMemObject(buffers[i]);
            }
        }
        if (queue != NULL) {
            api->ReleaseCommandQueue(queue);
        }
        if (sema != NULL) {
            release(sema);
        }
    }
    if (rel.Done != NULL && !g_destroyhangHung) {
        CloseHandle(rel.Done);
    }
    return ok;
}

int
main(int argc, char **argv)
{
    const char *icdPath = NULL;
    int useLoader = 0;
    int runEvquery = 0;
    int runMultiq = 0;
    int runWriteread = 0;
    int runGroupfault = 0;
    int runSemloop = 0;
    int runDestroyhang = 0;
    int peerMode = 0;
    cl_external_semaphore_handle_type_khr peerType = 0;
    unsigned multiqQueues = MQ_QUEUES_DEFAULT;
    unsigned semloopCount = 0;
    int i;
    HMODULE mod = NULL;
    PFN_GetExtensionFunctionAddress extAddr = NULL;
    clIcdGetPlatformIDsKHR_fn icdGetPlatforms = NULL;
    clGetPlatformIDs_fn getPlatforms = NULL;
    API api;
    cl_platform_id *platforms = NULL;
    cl_uint platformCount = 0;
    cl_uint *usedIdx = NULL;          /* -platform 选中的平台下标，缺省是全部平台 */
    cl_uint usedCount = 0;
    cl_uint u;
    const char *platformFilter = NULL;
    const char *deviceFilter = NULL;
    cl_device_id device = NULL;
    cl_platform_id devicePlatform = NULL;
    cl_uint devicePlatformIndex = 0;
    cl_uint deviceIndex = 0;          /* 选中设备在所选中平台里的下标，context 一行按它打印 */
    cl_context ctx = NULL;
    cl_command_queue queue = NULL;
    cl_program program = NULL;
    cl_program extraProgram = NULL;
    cl_int err = CL_SUCCESS;
    int loadOk;
    int platformsOk;
    int platformNoMatch = 0;          /* -platform 没有匹配：后面几项记 SKIP，不记 fail */
    int devicesOk;
    static char deviceNames[EXT_BUF]; /* -device 没有匹配时列出的设备名，devices 循环里边查边记 */
    size_t deviceNamesLen = 0;
    int ok;
    WCHAR modulePath[MAX_PATH * 2];
    DWORD pathLen;
    unsigned pidx;

    /* 标准输出接管道或文件时 CRT 缺省全缓冲，进程若被别的模块以 ExitProcess/TerminateProcess
     * 结束，缓冲里的行全部丢失，只看得到"无输出"。关掉缓冲后每次 printf 立即写出，输出停在
     * 哪一行就说明进程结束在哪一步之后。 */
    setvbuf(stdout, NULL, _IONBF, 0);
    memset(&api, 0, sizeof api);
    modulePath[0] = L'\0';

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-icd") == 0) {
            if (i + 1 >= argc) {
                printf("clprobe: -icd needs a DLL path\n");
                return 64;
            }
            icdPath = argv[++i];
        } else if (strcmp(argv[i], "-loader") == 0) {
            useLoader = 1;
        } else if (strcmp(argv[i], "-evquery") == 0) {
            runEvquery = 1;
        } else if (strcmp(argv[i], "-multiq") == 0) {
            runMultiq = 1;
            multiqQueues = MQ_QUEUES_DEFAULT;
            /* 后面跟一个数就用它；不跟（或跟的是另一个开关）时按缺省的 9 条 */
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                char *end = NULL;
                long v = strtol(argv[++i], &end, 10);

                if (end == argv[i] || *end != '\0' || v < 2 || v > (long)MQ_MAX_QUEUES) {
                    printf("clprobe: -multiq needs a queue count between 2 and %u\n", (unsigned)MQ_MAX_QUEUES);
                    return 64;
                }
                multiqQueues = (unsigned)v;
            }
        } else if (strcmp(argv[i], "-writeread") == 0) {
            runWriteread = 1;
        } else if (strcmp(argv[i], "-groupfault") == 0) {
            runGroupfault = 1;
        } else if (strcmp(argv[i], "-semloop") == 0) {
            char *end = NULL;
            long v;

            runSemloop = 1;
            if (i + 1 >= argc) {
                printf("clprobe: -semloop needs a count\n");
                return 64;
            }
            v = strtol(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || v < 1 || v > (long)SL_MAX_COUNT) {
                printf("clprobe: -semloop needs a count between 1 and %u\n", (unsigned)SL_MAX_COUNT);
                return 64;
            }
            semloopCount = (unsigned)v;
        } else if (strcmp(argv[i], "-destroyhang") == 0) {
            runDestroyhang = 1;
        } else if (strcmp(argv[i], "-platform") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                printf("clprobe: -platform needs a name substring\n");
                return 64;
            }
            platformFilter = argv[++i];
        } else if (strcmp(argv[i], "-device") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                printf("clprobe: -device needs a name substring\n");
                return 64;
            }
            deviceFilter = argv[++i];
        } else if (strcmp(argv[i], "--peer") == 0) {
            /* 内部参数：-destroyhang 起的对端进程。后面跟要导出的句柄类型 */
            char *end = NULL;
            long v;

            if (i + 1 >= argc) {
                printf("clprobe: --peer needs a handle type\n");
                return 64;
            }
            v = strtol(argv[++i], &end, 0);
            if (end == argv[i] || *end != '\0' || v <= 0) {
                printf("clprobe: --peer needs a handle type\n");
                return 64;
            }
            peerMode = 1;
            peerType = (cl_external_semaphore_handle_type_khr)v;
        } else if (strcmp(argv[i], "-help") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            Usage();
            return 0;
        } else {
            printf("clprobe: unknown argument '%s'\n", argv[i]);
            Usage();
            return 64;
        }
    }
    if (icdPath != NULL && useLoader) {
        printf("clprobe: -icd and -loader are exclusive\n");
        return 64;
    }
    if (icdPath == NULL && !useLoader) {
        Usage();
        return 64;
    }

    /* 对端进程：只导出信号量、按父进程的 signal 命令发信号，不跑六项测试，也不打横幅 */
    if (peerMode) {
        return PeerRun(icdPath, useLoader, peerType);
    }

    printf("clprobe %s\n", PROBE_VERSION);
    if (useLoader) {
        printf("mode=loader dll=OpenCL.dll\n");
    } else {
        printf("mode=icd dll=%s\n", icdPath);
    }

    /* destroyhang 要看到 D3DKMTDestroyContext 真的执行：rusticl 缺省 reuse_context = true，队列放下时
     * recycle_context 只把 PipeContext 放进复用池，销毁不发生。趁 ICD 还没载入（Platform 的 load_env 在
     * 第一次 clGetPlatformIDs 时跑）把 no_reuse_context 加进 RUSTICL_DEBUG；子进程继承这个环境。 */
    if (runDestroyhang) {
        g_dhNoReuse = DhSetNoReuseContext();
        if (!g_dhNoReuse) {
            printf("   note: RUSTICL_DEBUG could not be extended with no_reuse_context (werr=%lu)\n",
                   (unsigned long)GetLastError());
        }
    }

    /* ---- load：载入模块、解析入口 ---- */
    printf("== load\n");
    if (useLoader) {
        mod = LoadLibraryW(L"OpenCL.dll");
        if (mod == NULL) {
            printf("   FAIL step=LoadLibraryW object=OpenCL.dll param=-loader werr=%lu (Win32 error)\n",
                   (unsigned long)GetLastError());
        }
    } else {
        WCHAR wide[MAX_PATH * 2];
        int wideLen;

        wideLen = MultiByteToWideChar(CP_UTF8, 0, icdPath, -1, wide, (int)(sizeof wide / sizeof wide[0]));
        if (wideLen <= 0) {
            printf("   FAIL step=MultiByteToWideChar object=%s param=-icd werr=%lu (Win32 error)\n", icdPath,
                   (unsigned long)GetLastError());
        } else {
            mod = LoadLibraryW(wide);
            if (mod == NULL) {
                printf("   FAIL step=LoadLibraryW object=%s param=-icd werr=%lu (Win32 error)\n", icdPath,
                       (unsigned long)GetLastError());
            }
        }
    }
    if (mod != NULL) {
        pathLen = GetModuleFileNameW(mod, modulePath, (DWORD)(sizeof modulePath / sizeof(WCHAR)));
        if (pathLen > 0 && pathLen < sizeof modulePath / sizeof(WCHAR) - 1) {
            modulePath[pathLen] = L'\0';
            printf("   module %ls\n", (const wchar_t *)modulePath);
        }
    }

    loadOk = (mod != NULL);
    if (loadOk && useLoader) {
        /* 按名字取全部入口，再核一遍做测试要用的那几条；缺的入口名在上面已经打出来了。 */
        (void)ResolveFromModule(mod, &api);
        loadOk = CheckApi(&api, "ResolveFromModule");
        getPlatforms = (clGetPlatformIDs_fn)(void *)GetProcAddress(mod, "clGetPlatformIDs");
        if (getPlatforms == NULL) {
            printf("   FAIL step=GetProcAddress object=OpenCL.dll param=clGetPlatformIDs err=0 (export missing)\n");
            loadOk = 0;
        }
        /* 扩展入口的后备取法。不打印：缺省输出逐行保持不变 */
        extAddr = (PFN_GetExtensionFunctionAddress)(void *)GetProcAddress(mod, "clGetExtensionFunctionAddress");
    } else if (loadOk) {
        /* ICD 只导出三个函数：clGetExtensionFunctionAddress 是入口，其余靠它和分派表。 */
        extAddr = (PFN_GetExtensionFunctionAddress)(void *)GetProcAddress(mod, "clGetExtensionFunctionAddress");
        if (extAddr == NULL) {
            printf("   FAIL step=GetProcAddress object=ICD param=clGetExtensionFunctionAddress err=0 (export missing)\n");
            loadOk = 0;
        } else {
            printf("   clGetExtensionFunctionAddress %p (module export)\n", (void *)extAddr);
            icdGetPlatforms = (clIcdGetPlatformIDsKHR_fn)(void *)extAddr("clIcdGetPlatformIDsKHR");
            if (icdGetPlatforms != NULL) {
                printf("   %-38s %p (via clGetExtensionFunctionAddress)\n", "clIcdGetPlatformIDsKHR",
                       (void *)icdGetPlatforms);
            } else {
                icdGetPlatforms = (clIcdGetPlatformIDsKHR_fn)(void *)GetProcAddress(mod, "clIcdGetPlatformIDsKHR");
                if (icdGetPlatforms != NULL) {
                    printf("   %-38s %p (module export, extension address returned null)\n", "clIcdGetPlatformIDsKHR",
                           (void *)icdGetPlatforms);
                } else {
                    printf("   FAIL step=clGetExtensionFunctionAddress object=ICD param=clIcdGetPlatformIDsKHR err=0 (not returned)\n");
                    loadOk = 0;
                }
            }
        }
    }
    TestResult("load", loadOk);
    if (!loadOk) {
        return StopFrom("platforms", 1, "load failed");
    }

    /* ---- platforms：取平台列表 ---- */
    printf("== platforms\n");
    if (useLoader) {
        err = getPlatforms(0, NULL, &platformCount);
    } else {
        err = icdGetPlatforms(0, NULL, &platformCount);
    }
    if (err != CL_SUCCESS || platformCount == 0) {
        FailStep(useLoader ? "clGetPlatformIDs" : "clIcdGetPlatformIDsKHR", "platform list", "num_entries=0", err);
        platformsOk = 0;
    } else {
        platforms = (cl_platform_id *)calloc(platformCount, sizeof *platforms);
        if (platforms == NULL) {
            printf("   FAIL step=calloc object=platform list param=%u entries err=0 (out of host memory)\n",
                   (unsigned)platformCount);
            platformsOk = 0;
        } else {
            if (useLoader) {
                err = getPlatforms(platformCount, platforms, NULL);
            } else {
                err = icdGetPlatforms(platformCount, platforms, NULL);
            }
            if (err != CL_SUCCESS) {
                FailStep(useLoader ? "clGetPlatformIDs" : "clIcdGetPlatformIDsKHR", "platform list", "num_entries=platformCount",
                         err);
                platformsOk = 0;
            } else {
                platformsOk = 1;
            }
        }
    }
    if (platformsOk) {
        /* -platform 选中的平台下标。平台数不多，一次开够；不给筛选项时全是选中的。 */
        usedIdx = (cl_uint *)calloc(platformCount, sizeof *usedIdx);
        if (usedIdx == NULL) {
            printf("   FAIL step=calloc object=platform filter param=%u entries err=0 (out of host memory)\n",
                   (unsigned)platformCount);
            platformsOk = 0;
        }
    }
    if (platformsOk) {
        printf("   %u platform(s)\n", (unsigned)platformCount);
        for (pidx = 0; pidx < platformCount; pidx++) {
            char pname[INFO_BUF];

            if (!useLoader) {
                if (!ResolveFromDispatch(&api, platforms[pidx], extAddr) || !CheckApi(&api, "ResolveFromDispatch")) {
                    platformsOk = 0;
                    break;
                }
            }
            PrintPlatform(&api, platforms[pidx], pidx);
            if (platformFilter != NULL) {
                /* 名字查不到时不能算匹配。PlatformStr 已经为查询失败打过一行 WARN。 */
                pname[0] = '\0';
                if (!PlatformStr(&api, platforms[pidx], CL_PLATFORM_NAME, "platform filter", "CL_PLATFORM_NAME", pname,
                                 sizeof pname) ||
                    !ContainsNoCase(pname, platformFilter)) {
                    continue;
                }
            }
            usedIdx[usedCount++] = (cl_uint)pidx;
        }
    }
    if (platformsOk && platformFilter != NULL && usedCount == 0) {
        /* 没有匹配：列出全部平台名，写明筛选的值与原因，这一项判失败。 */
        printf("   FAIL step=platforms object=platform param=-platform value=\"%s\" reason=no_match\n", platformFilter);
        printf("   platform names:");
        for (pidx = 0; pidx < platformCount; pidx++) {
            char pname[INFO_BUF];

            if (!useLoader) {
                (void)ResolveFromDispatch(&api, platforms[pidx], extAddr);
            }
            pname[0] = '\0';
            (void)PlatformStr(&api, platforms[pidx], CL_PLATFORM_NAME, "platform list", "CL_PLATFORM_NAME", pname,
                              sizeof pname);
            printf(" \"%s\"", pname);
        }
        printf("\n");
        platformsOk = 0;
        platformNoMatch = 1;
    } else if (platformsOk && platformFilter != NULL) {
        printf("   platform filter \"%s\": %u of %u platform(s)\n", platformFilter, (unsigned)usedCount,
               (unsigned)platformCount);
    }
    TestResult("platforms", platformsOk);
    /* 模块行紧跟在 platforms 之后：平台的判据不看它，回归用它判这个进程装的是哪一份实体。 */
    PrintRusticlModules();
    if (platformNoMatch) {
        return StopFrom("devices", 0, "no platform name contains the -platform value");
    }
    if (!platformsOk) {
        return StopFrom("devices", 1, "platforms failed");
    }

    /* ---- devices：列出选中平台的设备，按 -device 选一个做后面的测试 ---- */
    printf("== devices\n");
    devicesOk = 1;
    for (u = 0; u < usedCount && devicesOk; u++) {
        cl_uint devCount = 0;
        cl_device_id *devs = NULL;
        unsigned didx;
        char object[32];

        pidx = usedIdx[u];
        /* 每个平台用自己的分派表（直连 ICD 时）；-loader 模式下入口已经在手上。 */
        if (!useLoader && !ResolveFromDispatch(&api, platforms[pidx], extAddr)) {
            devicesOk = 0;
            break;
        }
        snprintf(object, sizeof object, "platform[%u]", pidx);
        /* D3D12 开关不开时 OpenCLOn12 的设备查询会使整个进程崩溃，原因见 SkipOpenClOn12 */
        if (SkipOpenClOn12(&api, platforms[pidx])) {
            if (deviceFilter != NULL) {
                char line[96];

                snprintf(line, sizeof line, "   device names %s: not queried (OpenCLOn12 skipped)\n", object);
                AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, line);
            }
            continue;
        }
        err = api.GetDeviceIDs(platforms[pidx], CL_DEVICE_TYPE_ALL, 0, NULL, &devCount);
        if (err == CL_DEVICE_NOT_FOUND) {
            printf("   %s has no device (CL_DEVICE_NOT_FOUND)\n", object);
            if (deviceFilter != NULL) {
                char line[96];

                snprintf(line, sizeof line, "   device names %s: none\n", object);
                AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, line);
            }
            continue;
        }
        if (err != CL_SUCCESS || devCount == 0) {
            FailStep("clGetDeviceIDs", object, "CL_DEVICE_TYPE_ALL num_entries=0", err);
            devicesOk = 0;
            break;
        }
        devs = (cl_device_id *)calloc(devCount, sizeof *devs);
        if (devs == NULL) {
            printf("   FAIL step=calloc object=device list param=%u entries err=0 (out of host memory)\n",
                   (unsigned)devCount);
            devicesOk = 0;
            break;
        }
        err = api.GetDeviceIDs(platforms[pidx], CL_DEVICE_TYPE_ALL, devCount, devs, NULL);
        if (err != CL_SUCCESS) {
            FailStep("clGetDeviceIDs", object, "CL_DEVICE_TYPE_ALL num_entries=deviceCount", err);
            devicesOk = 0;
            free(devs);
            break;
        }
        printf("   platform[%u]: %u device(s)\n", pidx, (unsigned)devCount);
        for (didx = 0; didx < devCount; didx++) {
            PrintDevice(&api, devs[didx], pidx, didx, platformFilter != NULL || deviceFilter != NULL);
        }
        if (deviceFilter == NULL) {
            if (device == NULL) {
                device = devs[0];
                devicePlatform = platforms[pidx];
                devicePlatformIndex = pidx;
                deviceIndex = 0;
            }
        } else {
            /* 逐个取设备名：记进 deviceNames 供没有匹配时列出，名字里含这个子串的第一个设备选中，
             * 与缺省取第一个设备同序。没有匹配时不再另查一遍设备，跳过的平台（OpenCLOn12）因此也
             * 不会在列名时被查询。 */
            AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, "   device names ");
            AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, object);
            AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, ":");
            for (didx = 0; didx < devCount; didx++) {
                char dname[INFO_BUF];
                int named;

                dname[0] = '\0';
                named = DeviceStr(&api, devs[didx], CL_DEVICE_NAME, object, "CL_DEVICE_NAME", dname, sizeof dname);
                AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, " \"");
                AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, dname);
                AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, "\"");
                if (device == NULL && named && ContainsNoCase(dname, deviceFilter)) {
                    device = devs[didx];
                    devicePlatform = platforms[pidx];
                    devicePlatformIndex = pidx;
                    deviceIndex = didx;
                }
            }
            AppendText(deviceNames, sizeof deviceNames, &deviceNamesLen, "\n");
        }
        free(devs);
    }
    if (devicesOk && device == NULL && deviceFilter != NULL) {
        /* 没有匹配：这台机器上没有这个名字的设备，不是被测实现的失败；平台不存在才说明实现没有装上，
         * 所以 -platform 没有匹配仍判失败。写明筛选的值与原因，列出 devices 循环里记下的全部设备名，
         * devices 与其后各项记 SKIP，不计入 pass 与 fail。 */
        printf("   SKIP step=devices object=device param=-device value=\"%s\" reason=no_match\n", deviceFilter);
        printf("%s", deviceNames);
        return StopFrom("devices", 0, "no device name contains the -device value");
    }
    if (devicesOk && device == NULL) {
        printf("   FAIL step=clGetDeviceIDs object=all platforms param=CL_DEVICE_TYPE_ALL err=%d (%s)\n",
               (int)CL_DEVICE_NOT_FOUND, ClErrorName(CL_DEVICE_NOT_FOUND));
        devicesOk = 0;
    }
    TestResult("devices", devicesOk);
    if (!devicesOk) {
        return StopFrom("context", 1, "devices failed");
    }

    /* 后面几项用选中设备所在平台的入口表（-loader 模式已经全在手上）。
     * 入口缺了就停下：空入口直接调用会崩，先把名字报出来。 */
    if (!useLoader) {
        ResolveFromDispatch(&api, devicePlatform, extAddr);
    }
    if (!CheckApi(&api, "ResolveFromDispatch")) {
        return StopFrom("context", 1, "entry points missing for the selected platform");
    }

    /* ---- context ---- */
    printf("== context\n");
    ok = RunContext(&api, device, &ctx, &queue);
    if (ok) {
        printf("   context %p queue %p (platform[%u] device[%u])\n", (void *)ctx, (void *)queue,
               (unsigned)devicePlatformIndex, (unsigned)deviceIndex);
    }
    TestResult("context", ok);
    if (!ok) {
        return StopFrom("build", 1, "context failed");
    }

    /* ---- build ---- */
    printf("== build\n");
    ok = RunBuild(&api, ctx, device, &program);
    TestResult("build", ok);
    if (!ok) {
        api.ReleaseCommandQueue(queue);
        api.ReleaseContext(ctx);
        return StopFrom("vecadd", 1, "build failed");
    }

    /* ---- vecadd ---- */
    printf("== vecadd\n");
    ok = RunVecadd(&api, ctx, queue, device, program);
    TestResult("vecadd", ok);

    /* ---- evquery（只在 -evquery 时） ---- */
    if (runEvquery) {
        printf("== evquery\n");
        ok = RunEvquery(&api, ctx, queue, program);
        TestResult("evquery", ok);
    }

    /* ---- multiq 与 writeread（只在给了对应开关时）：两项共用一份程序，缺省不编 ---- */
    if (runMultiq || runWriteread) {
        printf("== extra\n");
        if (!BuildExtra(&api, ctx, device, &extraProgram)) {
            if (runMultiq) {
                TestSkipped("multiq", "the kernels of multiq and writeread failed to build");
            }
            if (runWriteread) {
                TestSkipped("writeread", "the kernels of multiq and writeread failed to build");
            }
        } else {
            if (runMultiq) {
                printf("== multiq\n");
                TestResult("multiq", RunMultiq(&api, ctx, device, extraProgram, queue, multiqQueues));
            }
            if (runWriteread) {
                printf("== writeread\n");
                TestResult("writeread", RunWriteread(&api, ctx, device, extraProgram, queue));
            }
            api.ReleaseProgram(extraProgram);
        }
    }

    /* ---- groupfault（只在 -groupfault 时）：自己编一份程序，缺省不编。newctx 一步
     * 释放旧上下文与队列后把新建的一对交回 ctx/queue，后面各项与清理照旧用它们 ---- */
    if (runGroupfault) {
        printf("== groupfault\n");
        TestResult("groupfault", RunGroupfault(&api, &ctx, device, &queue));
    }

    /* ---- semloop（只在 -semloop 时）：循环建、放信号量，只打印差值 ---- */
    if (runSemloop) {
        PFN_GetExtensionFunctionAddressForPlatform extPlatform = NULL;

        /* -loader 用加载器的平台版取地址入口；-icd 用分派表里的同一个入口 */
        if (useLoader) {
            extPlatform = (PFN_GetExtensionFunctionAddressForPlatform)(void *)GetProcAddress(
                mod, "clGetExtensionFunctionAddressForPlatform");
        } else {
            extPlatform = IcdExtLookup(devicePlatform);
        }
        printf("== semloop\n");
        TestResult("semloop", RunSemloop(&api, ctx, device, mod, devicePlatform, extPlatform, extAddr, semloopCount));
    }

    /* ---- destroyhang（只在 -destroyhang 时）：放在最后，程序与上下文都在这一项里放掉 ---- */
    if (runDestroyhang) {
        PFN_GetExtensionFunctionAddressForPlatform extPlatform = NULL;

        /* -loader 用加载器的平台版取地址入口；-icd 用分派表里的同一个入口 */
        if (useLoader) {
            extPlatform = (PFN_GetExtensionFunctionAddressForPlatform)(void *)GetProcAddress(
                mod, "clGetExtensionFunctionAddressForPlatform");
        } else {
            extPlatform = IcdExtLookup(devicePlatform);
        }
        printf("== destroyhang\n");
        ok = RunDestroyhang(&api, &ctx, &program, device, mod, devicePlatform, extPlatform, extAddr, icdPath,
                            useLoader);
        TestResult("destroyhang", ok);
        if (g_destroyhangHung) {
            /* 释放卡在驱动里：不再走下面的释放，打完末行直接结束进程，避免卡在退出路径上 */
            (void)FinishResult(1);
            fflush(stdout);
            TerminateProcess(GetCurrentProcess(), 2);
        }
    }

    if (program != NULL) {
        api.ReleaseProgram(program);
    }
    if (queue != NULL) {
        api.ReleaseCommandQueue(queue);
    }
    if (ctx != NULL) {
        api.ReleaseContext(ctx);
    }
    free(platforms);

    return FinishResult(0);
}
