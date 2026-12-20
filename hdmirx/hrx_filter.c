// hrx_filter.c：过滤器与引脚的描述、数据范围与交集处理、过滤器的标准属性与设备接口缓存的更新。
// 文档：HRX-CAP-AVS-FLT（avstream/design.md 的"过滤器""数据范围""交集处理""标准属性"四节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 过滤器描述：一个输出引脚（PIN_CATEGORY_CAPTURE、PINNAME_VIDEO_CAPTURE，写法照
// windows-driver-samples 的 avshws 样例，MS-PL，代码另写）；类别为私有类别（hrx_diag.h 的
// HRX_CAP_CATEGORY_PRIVATE，hrxdiag 经它打开过滤器）加相机的三个类别
// （KSCATEGORY_VIDEO_CAMERA、KSCATEGORY_VIDEO、KSCATEGORY_CAPTURE——相机应用、Media
// Foundation 与 DirectShow 应用经它们枚举到设备，[HRX-CAP-AVS] 的"概述"）。引脚的
// 处理函数与状态切换在 hrx_pin.c（引脚与帧交付一节），本文件的分派表引用它们。
// 过滤器的自动化表是两张属性集的合成表：私有诊断属性集（hrx_diag.c 的 HrxDiagPropertySets）
// 与标准属性集 PROPSETID_VIDCAP_VIDEODECODER（信号锁定状态，"标准属性"一节）；引脚的
// 自动化表在 hrx_pin.c（PROPSETID_VIDCAP_DROPPEDFRAMES 的丢帧计数）。
// 数据范围在每个过滤器实例创建时按当前信号与 EDID 档位生成（hrx_calc.h 的
// HrxModeTableBuild）：应用每次打开设备都新建过滤器实例，在创建时生成，就不必在实例
// 存活时改描述。Create 分派里 KsEdit 复制本实例的过滤器描述与引脚描述（复制进本实例的
// 对象包，随实例释放），换上生成的数据范围表——模板的描述是静态的，所有实例共用，
// 不能直接改。KsEdit 与 KsAddItemToObjectBag 要求调用方已持有对象包的互斥体（过滤器的
// 包属过滤器控制互斥体，Mutexes in AVStream）：本文件的 Create 分派与 SetDataFormat 期间
// 该锁由 AVStream 代持，因此这两处都不再取锁。
// 交集处理照 avshws/capture.cpp 的 IntersectHandler：调用方缓冲为 0 长时返回
// STATUS_BUFFER_OVERFLOW 与所需长度；接受时返回调用方的宽高与帧间隔，biSizeImage 按
// 紧密排列重算。拒绝一律 STATUS_NO_MATCH，原因按"同一原因只写第一次"写日志。
// SetDataFormat 核对连接格式在本实例的范围内（对表里匹配它的那一个数据范围核对），
// 引脚建立之后把宽、高、子类型与帧间隔记进引脚上下文（HRX_PIN_CONTEXT 的 Format，hrx.h）；
// 引脚 Create 另初始化无信号节拍的定时器与 DPC（hrx_pin.c 的 HrxPinNoSignalDpc）。
// 设备接口缓存的更新（"数据范围"的更新时机）：信号描述的代号变化后，一个工作项
// （IoQueueWorkItem，PASSIVE_LEVEL）调 KsFilterFactoryUpdateCacheData 使重新打开设备的
// 应用看到新的首选模式。触发有三处：引脚处理函数发现代号变化（hrx_pin.c）、FRAME 诊断
// 发现代号变化（hrx_diag.c）与本文件的一个 1 秒周期的检查（没有引脚运行时也要更新），
// 三处走同一个排队判定（HrxFilterCacheUpdateQueue），同一代号只更新一次。锁、定时器、DPC
// 与工作项是设备级资源，添加设备时建立（HrxFilterCacheInit，hrx_driver.c 的 Add 调用）；第一个
// 过滤器实例的 Create 开动 1 秒检查，最后一个实例的 Close 停检查但不等工作项（Close 在 AVStream
// 的设备互斥体下运行，见 HrxFilterClose），释放设备上下文时等工作项退出再释放它
// （HrxFilterCacheRelease）。

#include "hrx.h"
#include "hrx_conv.h"      // HRX_CONV_OUT_*：与 HRX_MODE_FMT_* 的取值核对
#include "hrx_diag.h"      // 私有类别 GUID 的声明（定义在 hrx_driver.c 的 initguid 处）
#include <ksmedia.h>       // KS_DATARANGE_VIDEO、KS_VIDEOINFOHEADER 与 STATIC_ 的 GUID 值

// 本文件新分配的内存（数据范围表、指针表、引脚上下文）的池标签。
#define HRX_FILTER_POOL_TAG 'XRMH'

// 输出格式码与格式转换的输出格式码取同一组数值（hrx_calc.h 的 HrxModeImageBytes 与
// hrx_conv.c 共用同一套字节宽度）。
C_ASSERT(HRX_MODE_FMT_NV12 == HRX_CONV_OUT_NV12);
C_ASSERT(HRX_MODE_FMT_YUY2 == HRX_CONV_OUT_YUY2);
C_ASSERT(HRX_MODE_FMT_RGB32 == HRX_CONV_OUT_RGB32);
C_ASSERT(HRX_PIN_ALLOCATOR_FRAMES == 4u);

// ---- 本文件使用的 GUID 值（不做 initguid 定义，只取 STATIC_ 的值）----

// 类型与格式块：KSDATAFORMAT_TYPE_VIDEO、FORMAT_VideoInfo（ksmedia.h 的 STATIC_ 值）。
static const GUID HrxTypeVideo     = { STATICGUIDOF(KSDATAFORMAT_TYPE_VIDEO) };
static const GUID HrxSpecVideoInfo = { STATICGUIDOF(KSDATAFORMAT_SPECIFIER_VIDEOINFO) };
static const GUID HrxTypeWildcard  = { STATICGUIDOF(KSDATAFORMAT_TYPE_WILDCARD) };

// 采集引脚的类别与名字（PIN_CATEGORY_CAPTURE 与 PINNAME_VIDEO_CAPTURE 同一个 GUID，
// ksmedia.h 的 STATIC_PINNAME_VIDEO_CAPTURE；定义在本文件，写法与 avshws 样例相同）。
static const GUID HrxPinCategoryCapture = { STATIC_PINNAME_VIDEO_CAPTURE };
static const GUID HrxPinNameVideoCapture = { STATIC_PINNAME_VIDEO_CAPTURE };

// 过滤器的类别表：私有类别加相机的三个标准类别。类别表按值放 GUID（KSFILTER_DESCRIPTOR
// 的 Categories 是数组），静态初始化要用字面量，不能引用 hrx_diag.h 声明的 GUID 变量
// （DEFINE_GUID 无 initguid 时是 extern 声明，不是编译期常量），因此私有类别在这里按
// STATIC_ 宏再写一遍（取值必须与 hrx_diag.h 的 DEFINE_GUID 一致）。相机三个取 ks.h 的
// STATIC_KSCATEGORY_CAPTURE 与 STATIC_KSCATEGORY_VIDEO_CAMERA、ksmedia.h 的
// STATIC_KSCATEGORY_VIDEO 的同值宏；DirectShow 与 Media Foundation 的应用按这三个枚举到
// 设备（[HRX-CAP-AVS] 的"概述"）。
#define STATIC_HRX_CAP_CATEGORY_PRIVATE \
    0x4c51c988L, 0x2997, 0x4b8c, 0x95, 0x5d, 0x80, 0x50, 0xfb, 0x10, 0xfe, 0xf7

static const GUID HrxFilterCategories[4] = {
    { STATIC_HRX_CAP_CATEGORY_PRIVATE },                   // 私有类别（hrxdiag 打开过滤器用）
    { STATIC_KSCATEGORY_VIDEO_CAMERA },                    // 相机应用与 Frame Server
    { STATIC_KSCATEGORY_VIDEO },                           // DirectShow 的视频采集
    { STATIC_KSCATEGORY_CAPTURE }                          // 通用采集
};

// 子类型 GUID：RGB32 取 SDK shared/uuids.h 的 MEDIASUBTYPE_RGB32（KSDATAFORMAT_SUBTYPE_
// RGB32 的同值 GUID），NV12 与 YUY2 按 FOURCC 的 GUID 自定义；写法照
// avscamera/sys/CameraSimulatorCommon.h 的同名定义。顺序即数据范围的顺序。
#define STATIC_HRX_SUBTYPE_NV12  \
    0x3231564EL, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
#define STATIC_HRX_SUBTYPE_YUY2  \
    0x32595559L, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
#define STATIC_HRX_SUBTYPE_RGB32 \
    0xe436eb7eL, 0x524f, 0x11ce, 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70

static const GUID HrxSubtypeGuids[3] = {
    { STATIC_HRX_SUBTYPE_NV12 },
    { STATIC_HRX_SUBTYPE_YUY2 },
    { STATIC_HRX_SUBTYPE_RGB32 }
};

// biCompression 的取值：NV12 与 YUY2 是 FOURCC，RGB32 是 BI_RGB（ksmedia.h 的 KS_BI_RGB）。
static const ULONG HrxSubtypeFourcc[3] = {
    0x3231564Eu,  // 'NV12'（mmioFOURCC('N','V','1','2')）
    0x32595559u,  // 'YUY2'
    (ULONG)KS_BI_RGB
};

static const WORD HrxSubtypeBitCount[3] = { 12u, 16u, 32u };

// 分配器帧描述的模板：非分页内核内存、4 帧（与硬件 DMA 环 4 块对齐，[HRX-CAP-AVS] 的"过滤器"表）；
// 帧大小在引脚建立与格式更新时按协商的图像大小改写（本文件 HrxPinCreate / HrxPinSetDataFormat）。
DECLARE_SIMPLE_FRAMING_EX(HrxPinAllocatorFraming,
                          STATICGUIDOF(KSMEMORY_TYPE_KERNEL_NONPAGED),
                          KSALLOCATOR_REQUIREMENTF_SYSTEM_MEMORY |
                              KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY,
                          HRX_PIN_ALLOCATOR_FRAMES,
                          0u,
                          2u * PAGE_SIZE,
                          2u * PAGE_SIZE);

// 缓存更新检查的周期：1 秒（100 ns 单位，KeSetTimer 的相对到期时间）。
#define HRX_FILTER_CACHE_CHECK_100NS 10000000ll

// ---- 前置声明（分派表在定义之前引用它们）----
static NTSTATUS HrxFilterCreate(PKSFILTER Filter, PIRP Irp);
static NTSTATUS HrxFilterClose(PKSFILTER Filter, PIRP Irp);
static NTSTATUS HrxPinCreate(PKSPIN Pin, PIRP Irp);
static NTSTATUS HrxPinSetDataFormat(PKSPIN Pin, PKSDATAFORMAT OldFormat,
                                    PKSMULTIPLE_ITEM OldAttributeList,
                                    const KSDATARANGE *DataRange,
                                    const KSATTRIBUTE_LIST *AttributeRange);
static NTSTATUS HrxIntersectHandler(PVOID Context, PIRP Irp, PKSP_PIN PinInstance,
                                    PKSDATARANGE CallerDataRange, PKSDATARANGE DescriptorDataRange,
                                    ULONG BufferSize, PVOID Data, PULONG DataSize);
static VOID HrxFilterCacheCheckDpc(PKDPC Dpc, PVOID DeferredContext,
                                   PVOID SystemArgument1, PVOID SystemArgument2);
static VOID HrxFilterCacheUpdateWorker(PDEVICE_OBJECT DeviceObject, PVOID Context);

static const KSFILTER_DISPATCH HrxFilterDispatch = {
    HrxFilterCreate,  // Create：生成本实例的数据范围（见文件头注释）
    HrxFilterClose,   // Close：最后一个实例关闭时停 1 秒检查（不等工作项，见函数注释）
    NULL,             // Process：过滤器没有处理函数（以引脚为中心）
    NULL              // Reset
};

static const KSPIN_DISPATCH HrxPinDispatch = {
    HrxPinCreate,              // Create：记下协商格式、初始化节拍，分配器帧描述改为 4 帧与图像大小
    HrxPinClose,               // Close：外层 Filter Control Mutex 下有界等待专用唤醒线程排空（hrx_pin.c）
    HrxPinProcess,             // Process：处理函数（hrx_pin.c，PASSIVE_LEVEL）
    NULL,                      // Reset
    HrxPinSetDataFormat,       // SetDataFormat：核对格式在本实例的范围内并记录
    HrxPinSetDeviceState,      // SetDeviceState：状态切换与帧交付的开始停止（hrx_pin.c）
    NULL,                      // Connect
    NULL,                      // Disconnect
    NULL,                      // Clock
    NULL                       // Allocator
};

// 引脚描述的模板：输出、采集类别、实例数 1、只在 RUN 态处理（[HRX-CAP-AVS] 的
// "过滤器"表）。处理函数在 PASSIVE_LEVEL 运行（不设 KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING，
// "引脚与帧交付"一节）。DataRanges 为空：实例创建时换上生成的表（HrxFilterCreate）。
static const KSPIN_DESCRIPTOR_EX HrxPinDescriptorTemplate = {
    &HrxPinDispatch,
    &HrxPinAutomation,                 // AutomationTable：标准属性 PROPSETID_VIDCAP_DROPPEDFRAMES
                                       // （hrx_pin.c，[HRX-CAP-AVS] 的"标准属性"）
    {
        0, NULL,                       // Interfaces：缺省（标准接口）
        0, NULL,                       // Mediums：缺省（标准介质）
        0, NULL,                       // DataRanges：实例创建时生成
        KSPIN_DATAFLOW_OUT,
        KSPIN_COMMUNICATION_BOTH,
        &HrxPinCategoryCapture,        // Category（本文件的 GUID，值即 PIN_CATEGORY_CAPTURE）
        &HrxPinNameVideoCapture,       // Name
        0                              // Reserved（与 ConstrainedDataRanges 共用一体）
    },
    KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY,
    1u,                                // InstancesPossible
    1u,                                // InstancesNecessary
    &HrxPinAllocatorFraming,
    HrxIntersectHandler
};

// 过滤器描述（hrx.h 声明，hrx_driver.c 的 KsCreateFilterFactory 使用）。模板与所有实例
// 共用，实例创建时才复制并换上本实例的数据范围（文件头注释）。
const KSFILTER_DESCRIPTOR HrxFilterDescriptor = {
    &HrxFilterDispatch,
    &HrxFilterAutomation,              // 私有诊断属性集加 VIDEODECODER 标准属性（本文件的
                                       // HrxFilterAutomation）
    KSFILTER_DESCRIPTOR_VERSION,
    0,                                 // Flags
    NULL,                              // ReferenceGuid：设备接口由引用串 GLOBAL 与类别表决定
    1u,                                // PinDescriptorsCount
    sizeof(KSPIN_DESCRIPTOR_EX),
    &HrxPinDescriptorTemplate,
    4u,                                // CategoriesCount：私有类别加相机三个类别（INF 的
                                       // AddInterface 与之一一对应）
    &HrxFilterCategories[0],
    0u,                                // NodeDescriptorsCount
    sizeof(KSNODE_DESCRIPTOR),
    NULL,
    0u,                                // ConnectionsCount
    NULL,
    NULL                               // ComponentId
};

// ---- 过滤器的标准属性（[HRX-CAP-AVS] 的"标准属性"）----

// PROPSETID_VIDCAP_VIDEODECODER 的三个只读属性：CAPS（能力）、STATUS 与 STATUS2（信号锁定
// 状态）。应用（DirectShow 的采集图、Frame Server 的设备节点）以它们查询本设备能否报告
// 锁定状态与当前是否锁定。出参是 ksmedia.h 的 KSPROPERTY_VIDEODECODER_CAPS_S 等结构
// （KSPROPERTY 头加字段），ks.sys 核对出参缓冲后把数据区交给处理函数。

// GET 请求的公共检查（与 hrx_diag.c 的 HrxDiagCheckGet 同一写法）：flags 只允许 GET
// （BASICSUPPORT 由 ks.sys 按属性表缺省处理，不进处理函数），出参缓冲不小于 MinData。
// 不满足时写一行原因（同一原因只写第一次）。
static NTSTATUS
HrxStdPropCheckGet(PKSIDENTIFIER Request, PIO_STACK_LOCATION Stack, ULONG MinData, PCSTR Name)
{
    if ((Request->Flags & KSPROPERTY_TYPE_GET) == 0 || (Request->Flags & ~KSPROPERTY_TYPE_GET) != 0) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "std prop: flags",
                         "prop %s: unsupported flags 0x%08X -> STATUS_INVALID_PARAMETER",
                         Name, Request->Flags);
        return STATUS_INVALID_PARAMETER;
    }
    if (Stack->Parameters.DeviceIoControl.OutputBufferLength < MinData) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "std prop: buffer",
                         "prop %s: output buffer %u bytes, need %u -> STATUS_BUFFER_TOO_SMALL",
                         Name, Stack->Parameters.DeviceIoControl.OutputBufferLength, MinData);
        return STATUS_BUFFER_TOO_SMALL;
    }
    return STATUS_SUCCESS;
}

// 由属性请求的 IRP 取设备上下文（与 hrx_diag.c 的 HrxDiagContext 同一写法）：文件对象对应
// 本驱动建的过滤器实例，经它回设备。取不到时写一行并返回 NULL，调用者按设备未就绪拒绝。
static PHRX_DEVICE
HrxStdPropContext(PIRP Irp, PCSTR Name)
{
    PKSFILTER filter = KsGetFilterFromIrp(Irp);
    PKSDEVICE device = (filter != NULL) ? KsFilterGetDevice(filter) : NULL;
    PHRX_DEVICE ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;

    if (ctx == NULL) {
        HrxLogLine(HRX_LOG_ERROR, "prop %s: no device context on the request IRP", Name);
    }
    return ctx;
}

// KSPROPERTY_VIDEODECODER_CAPS：能力位只声明"能报告锁定状态"（KS_VIDEODECODER_FLAGS_CAN_
// INDICATE_LOCKED）；StandardsSupported 写 0（HDMI 接收没有模拟视频的场频标准），
// SettlingTime 与 HSyncPerVSync 对数字输入没有意义，写 0。
static NTSTATUS
HrxViddecCapsHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    KSPROPERTY_VIDEODECODER_CAPS_S *out = (KSPROPERTY_VIDEODECODER_CAPS_S *)Data;
    PHRX_DEVICE ctx;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxStdPropCheckGet(Request, stack, sizeof(KSPROPERTY_VIDEODECODER_CAPS_S), "decoder caps");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    ctx = HrxStdPropContext(Irp, "decoder caps");
    if (ctx == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    out->StandardsSupported = 0u;
    out->Capabilities = KS_VIDEODECODER_FLAGS_CAN_INDICATE_LOCKED;
    out->SettlingTime = 0u;
    out->HSyncPerVSync = 0u;
    Irp->IoStatus.Information = sizeof(KSPROPERTY_VIDEODECODER_CAPS_S);
    return STATUS_SUCCESS;
}

// STATUS 与 STATUS2 的锁定判定：信号描述持 SigLock 复制一份（[HRX-CAP] 的"锁"），
// SignalLocked = 已锁定且受支持（hrx_calc.h 的 HrxSignalUnsupported 为 NONE），
// NumberOfLines = 信号的高（未锁定时信号描述已清，为 0）。
static VOID
HrxViddecLockedFromSignal(PHRX_DEVICE Ctx, uint32_t *Locked, uint32_t *Lines)
{
    HRX_SIGNAL sig;
    KIRQL oldIrql;

    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    sig = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    *Locked = (sig.Locked != 0u && HrxSignalUnsupported(&sig) == HRX_UNSUPPORTED_NONE) ? 1u : 0u;
    *Lines = sig.Height;
}

static NTSTATUS
HrxViddecStatusHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    KSPROPERTY_VIDEODECODER_STATUS_S *out = (KSPROPERTY_VIDEODECODER_STATUS_S *)Data;
    PHRX_DEVICE ctx;
    uint32_t locked;
    uint32_t lines;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxStdPropCheckGet(Request, stack, sizeof(KSPROPERTY_VIDEODECODER_STATUS_S), "decoder status");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    ctx = HrxStdPropContext(Irp, "decoder status");
    if (ctx == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    HrxViddecLockedFromSignal(ctx, &locked, &lines);
    out->SignalLocked = locked;
    out->NumberOfLines = lines;
    Irp->IoStatus.Information = sizeof(KSPROPERTY_VIDEODECODER_STATUS_S);
    return STATUS_SUCCESS;
}

static NTSTATUS
HrxViddecStatus2Handler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    KSPROPERTY_VIDEODECODER_STATUS2_S *out = (KSPROPERTY_VIDEODECODER_STATUS2_S *)Data;
    PHRX_DEVICE ctx;
    uint32_t locked;
    uint32_t lines;
    NTSTATUS status;

    PAGED_CODE();
    status = HrxStdPropCheckGet(Request, stack, sizeof(KSPROPERTY_VIDEODECODER_STATUS2_S), "decoder status2");
    if (!NT_SUCCESS(status)) {
        return status;
    }
    ctx = HrxStdPropContext(Irp, "decoder status2");
    if (ctx == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    HrxViddecLockedFromSignal(ctx, &locked, &lines);
    out->SignalLocked = locked;
    out->NumberOfLines = lines;
    // ChromaLock 随锁定状态：HDMI 的信号锁定后色度与亮度同时可恢复，没有单独的色度锁定态。
    out->ChromaLock = locked;
    Irp->IoStatus.Information = sizeof(KSPROPERTY_VIDEODECODER_STATUS2_S);
    return STATUS_SUCCESS;
}

static const KSPROPERTY_ITEM HrxViddecPropertyItems[] = {
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_VIDEODECODER_CAPS, HrxViddecCapsHandler,
                           sizeof(KSPROPERTY), sizeof(KSPROPERTY_VIDEODECODER_CAPS_S),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_VIDEODECODER_STATUS, HrxViddecStatusHandler,
                           sizeof(KSPROPERTY), sizeof(KSPROPERTY_VIDEODECODER_STATUS_S),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_VIDEODECODER_STATUS2, HrxViddecStatus2Handler,
                           sizeof(KSPROPERTY), sizeof(KSPROPERTY_VIDEODECODER_STATUS2_S),
                           NULL, NULL, 0, NULL, NULL, 0),
};

// 过滤器的属性集表：私有诊断属性集（hrx_diag.c 的 HrxDiagPropertySets，同一集合只定义
// 一次；条目数是 hrx.h 的 HRX_DIAG_PROPSET_COUNT，属性表与快速路径字段照它的取值——
// 静态初始化只能用常量表达式，不能逐字段复制它的条目）加 PROPSETID_VIDCAP_VIDEODECODER
// 的标准属性。
static const KSPROPERTY_SET HrxFilterPropertySets[2] = {
    {
        &HRX_CAP_PROPSET_DIAG,
        HRX_DIAG_PROPSET_COUNT,
        HrxDiagPropertyItems,              // hrx_diag.c 的条目表（地址，hrx.h 的声明）
        0,
        NULL
    },
    {
        &PROPSETID_VIDCAP_VIDEODECODER,
        SIZEOF_ARRAY(HrxViddecPropertyItems),
        HrxViddecPropertyItems,
        0,
        NULL
    }
};

// 过滤器的自动化表（hrx.h 声明，上面的过滤器描述引用）。
DEFINE_KSAUTOMATION_TABLE(HrxFilterAutomation) {
    DEFINE_KSAUTOMATION_PROPERTIES(HrxFilterPropertySets),
    DEFINE_KSAUTOMATION_METHODS_NULL,
    DEFINE_KSAUTOMATION_EVENTS_NULL
};

// ---- 数据范围的生成 ----

// 把一个模式与一个子类型填成一个 KS_DATARANGE_VIDEO（格式块 FORMAT_VideoInfo）：
// biHeight 为正（RGB32 的正号表示自下而上，输出按自下而上写，[HRX-CAP-FDMA] 的
// "无信号帧"与转换的 BottomUp），biSizeImage 按紧密排列；ConfigCaps 的输出尺寸与
// 输入尺寸都是模式本身（本驱动按模式的大小输出，缩放到协商尺寸由转换做）；帧间隔范围
// 是该档两个场频的范围（hrx_calc.h 的 HrxModeTableBuild 已算好）。
static VOID HrxFillDataRange(KS_DATARANGE_VIDEO *Range, const HRX_MODE *Mode, uint32_t Subtype)
{
    ULONG imageBytes = HrxModeImageBytes(Subtype, Mode->Width, Mode->Height);
    ULONG bitRate = (ULONG)(((uint64_t)imageBytes * 8ull * 10000000ull) / Mode->AvgTimePerFrame);

    RtlZeroMemory(Range, sizeof(*Range));
    Range->DataRange.FormatSize = sizeof(KS_DATARANGE_VIDEO);
    Range->DataRange.Flags = 0u;
    Range->DataRange.SampleSize = imageBytes;
    Range->DataRange.Reserved = 0u;
    Range->DataRange.MajorFormat = HrxTypeVideo;
    Range->DataRange.SubFormat = HrxSubtypeGuids[Subtype];
    Range->DataRange.Specifier = HrxSpecVideoInfo;
    Range->bFixedSizeSamples = TRUE;
    Range->bTemporalCompression = FALSE;
    Range->StreamDescriptionFlags = 0u;
    Range->MemoryAllocationFlags = 0u;
    Range->ConfigCaps.guid = HrxSpecVideoInfo;
    Range->ConfigCaps.VideoStandard = KS_AnalogVideo_None;
    Range->ConfigCaps.InputSize.cx = (LONG)Mode->Width;
    Range->ConfigCaps.InputSize.cy = (LONG)Mode->Height;
    Range->ConfigCaps.MinCroppingSize.cx = (LONG)Mode->Width;
    Range->ConfigCaps.MinCroppingSize.cy = (LONG)Mode->Height;
    Range->ConfigCaps.MaxCroppingSize.cx = (LONG)Mode->Width;
    Range->ConfigCaps.MaxCroppingSize.cy = (LONG)Mode->Height;
    Range->ConfigCaps.CropGranularityX = 1;
    Range->ConfigCaps.CropGranularityY = 1;
    Range->ConfigCaps.CropAlignX = 1;
    Range->ConfigCaps.CropAlignY = 1;
    Range->ConfigCaps.MinOutputSize.cx = (LONG)Mode->Width;
    Range->ConfigCaps.MinOutputSize.cy = (LONG)Mode->Height;
    Range->ConfigCaps.MaxOutputSize.cx = (LONG)Mode->Width;
    Range->ConfigCaps.MaxOutputSize.cy = (LONG)Mode->Height;
    Range->ConfigCaps.OutputGranularityX = 1;
    Range->ConfigCaps.OutputGranularityY = 1;
    Range->ConfigCaps.StretchTapsX = 0;
    Range->ConfigCaps.StretchTapsY = 0;
    Range->ConfigCaps.ShrinkTapsX = 0;
    Range->ConfigCaps.ShrinkTapsY = 0;
    Range->ConfigCaps.MinFrameInterval = (LONGLONG)Mode->MinFrameInterval;
    Range->ConfigCaps.MaxFrameInterval = (LONGLONG)Mode->MaxFrameInterval;
    Range->ConfigCaps.MinBitsPerSecond = (LONG)bitRate;
    Range->ConfigCaps.MaxBitsPerSecond = (LONG)bitRate;
    Range->VideoInfoHeader.AvgTimePerFrame = (LONGLONG)Mode->AvgTimePerFrame;
    Range->VideoInfoHeader.bmiHeader.biSize = sizeof(KS_BITMAPINFOHEADER);
    Range->VideoInfoHeader.bmiHeader.biWidth = (LONG)Mode->Width;
    Range->VideoInfoHeader.bmiHeader.biHeight = (LONG)Mode->Height;
    Range->VideoInfoHeader.bmiHeader.biPlanes = 1;
    Range->VideoInfoHeader.bmiHeader.biBitCount = HrxSubtypeBitCount[Subtype];
    Range->VideoInfoHeader.bmiHeader.biCompression = HrxSubtypeFourcc[Subtype];
    Range->VideoInfoHeader.bmiHeader.biSizeImage = imageBytes;
}

// 生成数据范围表：模式表 × 三种子类型（NV12、YUY2、RGB32 依次），两个数组一起分配——
// KS_DATARANGE_VIDEO 的数组与指针表（KSPIN_DESCRIPTOR.DataRanges 指向指针表）。两张表
// 在调用方加入过滤器的对象包（随过滤器实例释放）。成功返回 STATUS_SUCCESS 并写
// *Ranges、*Ptrs 与 *Count；失败返回状态码，两块都不用调用方释放。
static NTSTATUS HrxBuildDataRanges(const HRX_MODE_TABLE *Table,
                                   KS_DATARANGE_VIDEO **Ranges, const PKSDATARANGE **Ptrs,
                                   ULONG *Count)
{
    ULONG count = Table->Count * 3u;
    KS_DATARANGE_VIDEO *ranges;
    PKSDATARANGE *ptrs;
    ULONG i;

    ranges = (KS_DATARANGE_VIDEO *)ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                                   (SIZE_T)count * sizeof(KS_DATARANGE_VIDEO),
                                                   HRX_FILTER_POOL_TAG);
    ptrs = (PKSDATARANGE *)ExAllocatePool2(POOL_FLAG_NON_PAGED,
                                           (SIZE_T)count * sizeof(PKSDATARANGE),
                                           HRX_FILTER_POOL_TAG);
    if (ranges == NULL || ptrs == NULL) {
        if (ranges != NULL) {
            ExFreePoolWithTag(ranges, HRX_FILTER_POOL_TAG);
        }
        if (ptrs != NULL) {
            ExFreePoolWithTag(ptrs, HRX_FILTER_POOL_TAG);
        }
        HrxLogLine(HRX_LOG_ERROR, "filter: data ranges allocation failed (%u ranges)", count);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0u; i < Table->Count; i++) {
        HrxFillDataRange(&ranges[i * 3u + 0u], &Table->Mode[i], HRX_MODE_FMT_NV12);
        HrxFillDataRange(&ranges[i * 3u + 1u], &Table->Mode[i], HRX_MODE_FMT_YUY2);
        HrxFillDataRange(&ranges[i * 3u + 2u], &Table->Mode[i], HRX_MODE_FMT_RGB32);
        ptrs[i * 3u + 0u] = &ranges[i * 3u + 0u].DataRange;
        ptrs[i * 3u + 1u] = &ranges[i * 3u + 1u].DataRange;
        ptrs[i * 3u + 2u] = &ranges[i * 3u + 2u].DataRange;
    }
    *Ranges = ranges;
    *Ptrs = ptrs;
    *Count = count;
    return STATUS_SUCCESS;
}

// 子类型 GUID 码：三个子类型之一返回 HRX_MODE_FMT_*，其余（含通配）返回 3。
static uint32_t HrxSubtypeFromGuid(const GUID *Guid)
{
    uint32_t i;

    for (i = 0u; i < 3u; i++) {
        if (IsEqualGUID(Guid, &HrxSubtypeGuids[i])) {
            return i;
        }
    }
    return 3u;
}

// 由描述里的一个 KS_DATARANGE_VIDEO 取回模式（交集与 SetDataFormat 的核对用它：
// 宽高取默认格式的 bmiHeader，帧间隔范围取 ConfigCaps）。
static VOID HrxModeFromRange(const KS_DATARANGE_VIDEO *Range, HRX_MODE *Mode)
{
    Mode->Width = (uint32_t)Range->VideoInfoHeader.bmiHeader.biWidth;
    Mode->Height = (uint32_t)Range->VideoInfoHeader.bmiHeader.biHeight;
    Mode->AvgTimePerFrame = (uint64_t)Range->VideoInfoHeader.AvgTimePerFrame;
    Mode->MinFrameInterval = (uint64_t)Range->ConfigCaps.MinFrameInterval;
    Mode->MaxFrameInterval = (uint64_t)Range->ConfigCaps.MaxFrameInterval;
}

// ---- 过滤器 Create：生成本实例的数据范围（[HRX-CAP-AVS] 的"数据范围"）----

static NTSTATUS HrxFilterCreate(PKSFILTER Filter, PIRP Irp)
{
    PKSDEVICE device = KsFilterGetDevice(Filter);
    PHRX_DEVICE ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;
    HRX_SIGNAL sig;
    HRX_MODE_TABLE table;
    KS_DATARANGE_VIDEO *ranges = NULL;
    const PKSDATARANGE *ptrs = NULL;
    uint32_t profile;
    ULONG count = 0u;
    KIRQL oldIrql;
    NTSTATUS status;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    if (ctx == NULL) {
        HrxLogLine(HRX_LOG_ERROR, "filter: create with no device context");
        return STATUS_DEVICE_DOES_NOT_EXIST;
    }
    // 信号描述与 EDID 档位的复制：信号描述持 SigLock 拷出（[HRX-CAP] 的"锁"）；
    // EDID 档位由每次 bring-up 重读注册表（hrx_driver.c 的 HrxRefreshEdidProfile），写方持
    // CtlLock，这里也持 CtlLock 拷一份，拿到的是这次创建实例时的当前值。
    KeAcquireSpinLock(&ctx->SigLock, &oldIrql);
    sig = ctx->Signal;
    KeReleaseSpinLock(&ctx->SigLock, oldIrql);
    KeAcquireSpinLock(&ctx->CtlLock, &oldIrql);
    profile = ctx->EdidProfile;
    KeReleaseSpinLock(&ctx->CtlLock, oldIrql);

    // 模式表（hrx_calc.h 的 HrxModeTableBuild）：当前信号排第一（实测帧率），其后是
    // EDID 档位声明的模式；当前信号已在表中时不重复。
    if (HrxModeTableBuild(&sig, profile, &table, HRX_MODE_MAX) != HRX_MODE_TABLE_OK) {
        HrxLogLine(HRX_LOG_ERROR,
                   "filter: mode table does not fit (profile %u, signal %ux%u, needed modes"
                   " exceed the %u-entry table), filter create fails with"
                   " STATUS_INSUFFICIENT_RESOURCES",
                   profile, sig.Width, sig.Height, (ULONG)HRX_MODE_MAX);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    status = HrxBuildDataRanges(&table, &ranges, &ptrs, &count);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    // 两张表挂进本实例的对象包（随过滤器实例释放）；失败时释放未挂进去的。
    // 第一张失败时两张都还没进包，各自释放；第二张失败时第一张已在包里（随包释放），
    // 只释放指针表。
    status = KsAddItemToObjectBag(Filter->Bag, ranges, NULL);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag((PVOID)ptrs, HRX_FILTER_POOL_TAG);
        ExFreePoolWithTag(ranges, HRX_FILTER_POOL_TAG);
        HrxLogLine(HRX_LOG_ERROR, "filter: bag add ranges failed (status 0x%08X)", status);
        return status;
    }
    status = KsAddItemToObjectBag(Filter->Bag, (PVOID)ptrs, NULL);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag((PVOID)ptrs, HRX_FILTER_POOL_TAG);
        HrxLogLine(HRX_LOG_ERROR, "filter: bag add range pointers failed (status 0x%08X)", status);
        return status;
    }

    // 复制本实例的过滤器描述与引脚描述（KsEdit 把它们复制进对象包并改指针），换上
    // 生成的数据范围表：复制之后才可写（模板是静态的、所有实例共用）。
    status = KsEdit(Filter, &Filter->Descriptor, HRX_FILTER_POOL_TAG);
    if (NT_SUCCESS(status)) {
        status = KsEdit(Filter, &Filter->Descriptor->PinDescriptors, HRX_FILTER_POOL_TAG);
    }
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR, "filter: KsEdit descriptor failed (status 0x%08X)", status);
        return status;
    }
    {
        PKSFILTER_DESCRIPTOR desc = (PKSFILTER_DESCRIPTOR)Filter->Descriptor;
        PKSPIN_DESCRIPTOR_EX pin = (PKSPIN_DESCRIPTOR_EX)(ULONG_PTR)desc->PinDescriptors;

        pin[0].PinDescriptor.DataRanges = ptrs;
        pin[0].PinDescriptor.DataRangesCount = count;
    }
    HrxLogLine(HRX_LOG_INFO, "filter: created, %u modes, %u ranges, generation %u",
               table.Count, count, sig.Generation);

    // 设备接口缓存的更新（文件头注释）：记下实例数，第一个实例开动 1 秒的代号检查。锁、
    // 定时器、DPC 与工作项在添加设备时已建好（HrxFilterCacheInit）；实例的建立与关闭由 AVStream
    // 的设备互斥体串行化，这里与 Close 的启停不会交错。
    if (InterlockedIncrement(&ctx->CacheFilterInstances) == 1) {
        if (ctx->CacheUpdateWorkItem == NULL) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "filter: cache no work item",
                             "filter: no cache update work item (allocation failed at add device);"
                             " the device interface cache is not refreshed for this device");
        } else {
            LARGE_INTEGER due;

            KeAcquireSpinLock(&ctx->CacheLock, &oldIrql);
            InterlockedExchange(&ctx->CacheCheckEnabled, 1);
            KeReleaseSpinLock(&ctx->CacheLock, oldIrql);
            due.QuadPart = -(LONGLONG)HRX_FILTER_CACHE_CHECK_100NS;
            (VOID)KeSetTimer(&ctx->CacheCheckTimer, due, &ctx->CacheCheckDpc);
        }
    }
    return STATUS_SUCCESS;
}

// ---- 交集处理（[HRX-CAP-AVS] 的"交集处理"）----

static NTSTATUS HrxIntersectHandler(PVOID Context, PIRP Irp, PKSP_PIN PinInstance,
                                    PKSDATARANGE CallerDataRange, PKSDATARANGE DescriptorDataRange,
                                    ULONG BufferSize, PVOID Data, PULONG DataSize)
{
    const KS_DATARANGE_VIDEO *caller;
    const KS_DATARANGE_VIDEO *desc;
    KS_DATARANGE_VIDEO descCopy;
    HRX_MODE mode;
    HRX_MODE_MATCH match;
    uint32_t subtype;
    ULONG videoHeaderSize;
    ULONG dataFormatSize;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Irp);
    UNREFERENCED_PARAMETER(PinInstance);
    UNREFERENCED_PARAMETER(DataSize);
    if (CallerDataRange == NULL || DescriptorDataRange == NULL || DataSize == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    // 只处理格式块 FORMAT_VideoInfo 且长度足够的范围；其余一律没有交集（写一次原因）。
    if (!IsEqualGUID(&CallerDataRange->Specifier, &HrxSpecVideoInfo) ||
        CallerDataRange->FormatSize < sizeof(KS_DATARANGE_VIDEO)) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: specifier",
                         "intersect: caller range is not FORMAT_VideoInfo or too short"
                         " (specifier data1 0x%08X, format size %u, want FORMAT_VideoInfo"
                         " and %u bytes)",
                         CallerDataRange->Specifier.Data1, CallerDataRange->FormatSize,
                         (ULONG)sizeof(KS_DATARANGE_VIDEO));
        return STATUS_NO_MATCH;
    }
    caller = (const KS_DATARANGE_VIDEO *)CallerDataRange;
    desc = (const KS_DATARANGE_VIDEO *)DescriptorDataRange;

    // 本实例的一个数据范围项：子类型、宽、高、帧间隔范围。描述项是本文件生成的
    // KS_DATARANGE_VIDEO（字段值固定），复制一份避免直接解引用 const。
    descCopy = *desc;
    HrxModeFromRange(&descCopy, &mode);
    subtype = HrxSubtypeFromGuid(&descCopy.DataRange.SubFormat);
    if (subtype > HRX_MODE_FMT_RGB32) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: subtype",
                         "intersect: descriptor subtype is not NV12/YUY2/RGB32 (subtype data1 0x%08X)",
                         descCopy.DataRange.SubFormat.Data1);
        return STATUS_NO_MATCH;
    }

    // 调用方的范围：主类型是视频或通配；子类型与描述项相同或通配（通配 = 应用不限，
    // 取描述项的子类型）。其余字段不一致、子类型对不上都没有交集（写一次原因）。
    if (!IsEqualGUID(&caller->DataRange.MajorFormat, &HrxTypeVideo) &&
        !IsEqualGUID(&caller->DataRange.MajorFormat, &HrxTypeWildcard)) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: major format",
                         "intersect: caller major format is not video or wildcard"
                         " (major format data1 0x%08X, format size %u)",
                         caller->DataRange.MajorFormat.Data1, caller->DataRange.FormatSize);
        return STATUS_NO_MATCH;
    }
    if (!IsEqualGUID(&caller->DataRange.SubFormat, &descCopy.DataRange.SubFormat) &&
        !IsEqualGUID(&caller->DataRange.SubFormat, &HrxTypeWildcard)) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: subtype",
                         "intersect: caller subtype does not match the descriptor's"
                         " (caller subtype first data1 0x%02X, descriptor bit count %u)",
                         caller->DataRange.SubFormat.Data1, HrxSubtypeBitCount[subtype]);
        return STATUS_NO_MATCH;
    }
    if (caller->bFixedSizeSamples != descCopy.bFixedSizeSamples ||
        caller->bTemporalCompression != descCopy.bTemporalCompression ||
        caller->StreamDescriptionFlags != descCopy.StreamDescriptionFlags ||
        caller->MemoryAllocationFlags != descCopy.MemoryAllocationFlags) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: range fields",
                         "intersect: caller range fields differ from the descriptor's"
                         " (fixed samples %d vs %d, temporal %d vs %d)",
                         (int)caller->bFixedSizeSamples, (int)descCopy.bFixedSizeSamples,
                         (int)caller->bTemporalCompression, (int)descCopy.bTemporalCompression);
        return STATUS_NO_MATCH;
    }

    // 调用方视频头的 biSize 不得越过它的范围缓冲（溢出核对照 avshws/capture.cpp）。
    videoHeaderSize = KS_SIZE_VIDEOHEADER(&caller->VideoInfoHeader);
    dataFormatSize = FIELD_OFFSET(KS_DATARANGE_VIDEO, VideoInfoHeader) + videoHeaderSize;
    if (videoHeaderSize < caller->VideoInfoHeader.bmiHeader.biSize ||
        dataFormatSize < videoHeaderSize ||
        dataFormatSize > caller->DataRange.FormatSize) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "intersect: header size",
                         "intersect: caller video header size %u overruns the range buffer"
                         " (range format size %u)", videoHeaderSize, caller->DataRange.FormatSize);
        return STATUS_INVALID_PARAMETER;
    }

    // 交集判定（hrx_calc.h 的 HrxModeIntersect）：子类型是三者之一、宽高与模式相同、
    // 帧间隔在模式的范围内（调用方给 0 表示不限帧率）。宽高与帧间隔取调用方给的。
    if (!HrxModeIntersect(&mode, subtype,
                          (uint32_t)caller->VideoInfoHeader.bmiHeader.biWidth,
                          (uint32_t)caller->VideoInfoHeader.bmiHeader.biHeight,
                          (uint64_t)caller->VideoInfoHeader.AvgTimePerFrame, &match)) {
        HrxLogRejectOnce(HRX_LOG_INFO, "intersect: mode",
                         "intersect: no match (subtype code %u, size %ux%u, interval %I64u,"
                         " mode interval %I64u..%I64u)",
                         subtype, caller->VideoInfoHeader.bmiHeader.biWidth,
                         caller->VideoInfoHeader.bmiHeader.biHeight,
                         (uint64_t)caller->VideoInfoHeader.AvgTimePerFrame,
                         mode.MinFrameInterval, mode.MaxFrameInterval);
        return STATUS_NO_MATCH;
    }

    // 两段式：缓冲为 0 长是只查长度，返回所需长度与 STATUS_BUFFER_OVERFLOW。
    dataFormatSize = sizeof(KSDATAFORMAT) + KS_SIZE_VIDEOHEADER(&caller->VideoInfoHeader);
    *DataSize = dataFormatSize;
    if (BufferSize == 0u) {
        return STATUS_BUFFER_OVERFLOW;
    }
    if (BufferSize < dataFormatSize) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    {
        PKS_DATAFORMAT_VIDEOINFOHEADER out = (PKS_DATAFORMAT_VIDEOINFOHEADER)Data;

        RtlCopyMemory(&out->DataFormat, &descCopy, sizeof(KSDATAFORMAT));
        out->DataFormat.FormatSize = dataFormatSize;
        RtlCopyMemory(&out->VideoInfoHeader, &caller->VideoInfoHeader,
                      KS_SIZE_VIDEOHEADER(&caller->VideoInfoHeader));
        // 返回的格式：调用方的宽高与帧间隔；biSizeImage 与样本大小按紧密排列重算。
        out->VideoInfoHeader.bmiHeader.biSizeImage = (ULONG)match.SizeImage;
        out->DataFormat.SampleSize = (ULONG)match.SizeImage;
        if (match.AvgTimePerFrame != 0ull) {
            out->VideoInfoHeader.AvgTimePerFrame = (LONGLONG)match.AvgTimePerFrame;
        }
    }
    return STATUS_SUCCESS;
}

// ---- 连接格式的核对（SetDataFormat 与引脚 Create 共用）----

// 核对连接格式（Pin->ConnectionFormat）对描述里的一个数据范围是否可接受：格式块是
// FORMAT_VideoInfo 且长度足够，宽、高与压缩码与描述项相同，子类型是三者之一，帧间隔
// 在描述项的范围内（0 表示不限，取描述项的标称值）。可接受时 *Fmt 带回子类型码、宽、
// 高、帧间隔与图像字节数（规则与交集相同，hrx_calc.h 的 HrxModeIntersect）。
// 不可接受返回 STATUS_NO_MATCH，格式不完整返回 STATUS_INVALID_PARAMETER（原因写一次）。
static NTSTATUS HrxCheckConnectionFormat(PKSPIN Pin, const KSDATARANGE *DataRange, HRX_PIN_FORMAT *Fmt)
{
    const KS_DATAFORMAT_VIDEOINFOHEADER *fmt;
    const KS_DATARANGE_VIDEO *range;
    KS_DATARANGE_VIDEO rangeCopy;
    HRX_MODE mode;
    HRX_MODE_MATCH match;
    uint32_t subtype;
    ULONG videoHeaderSize;
    ULONG dataFormatSize;

    PAGED_CODE();
    if (Pin->ConnectionFormat == NULL ||
        Pin->ConnectionFormat->FormatSize < sizeof(KS_DATAFORMAT_VIDEOINFOHEADER) ||
        !IsEqualGUID(&Pin->ConnectionFormat->Specifier, &HrxSpecVideoInfo)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "setformat: specifier",
                         "setformat: connection format is not FORMAT_VideoInfo"
                         " (format size %u)", (Pin->ConnectionFormat != NULL)
                         ? Pin->ConnectionFormat->FormatSize : 0u);
        return STATUS_INVALID_PARAMETER;
    }
    fmt = (const KS_DATAFORMAT_VIDEOINFOHEADER *)Pin->ConnectionFormat;
    range = (const KS_DATARANGE_VIDEO *)DataRange;
    rangeCopy = *range;

    // 调用方视频头的 biSize 不得越过连接格式缓冲（溢出核对照 avshws/capture.cpp）。
    videoHeaderSize = KS_SIZE_VIDEOHEADER(&fmt->VideoInfoHeader);
    dataFormatSize = FIELD_OFFSET(KS_DATAFORMAT_VIDEOINFOHEADER, VideoInfoHeader) + videoHeaderSize;
    if (videoHeaderSize < fmt->VideoInfoHeader.bmiHeader.biSize ||
        dataFormatSize < videoHeaderSize ||
        dataFormatSize > Pin->ConnectionFormat->FormatSize) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "setformat: header size",
                         "setformat: connection video header size %u overruns the format buffer"
                         " (format size %u)", videoHeaderSize, Pin->ConnectionFormat->FormatSize);
        return STATUS_INVALID_PARAMETER;
    }

    subtype = HrxSubtypeFromGuid(&fmt->DataFormat.SubFormat);
    if (subtype > HRX_MODE_FMT_RGB32) {
        HrxLogRejectOnce(HRX_LOG_INFO, "setformat: subtype",
                         "setformat: subtype is not NV12/YUY2/RGB32 (subtype data1 0x%08X)",
                         fmt->DataFormat.SubFormat.Data1);
        return STATUS_NO_MATCH;
    }
    if (fmt->VideoInfoHeader.bmiHeader.biWidth != rangeCopy.VideoInfoHeader.bmiHeader.biWidth ||
        fmt->VideoInfoHeader.bmiHeader.biHeight != rangeCopy.VideoInfoHeader.bmiHeader.biHeight ||
        fmt->VideoInfoHeader.bmiHeader.biCompression != rangeCopy.VideoInfoHeader.bmiHeader.biCompression) {
        HrxLogRejectOnce(HRX_LOG_INFO, "setformat: dims",
                         "setformat: format differs from the selected range"
                         " (size %ldx%ld vs %ldx%ld, compression 0x%08X vs 0x%08X)",
                         fmt->VideoInfoHeader.bmiHeader.biWidth,
                         fmt->VideoInfoHeader.bmiHeader.biHeight,
                         rangeCopy.VideoInfoHeader.bmiHeader.biWidth,
                         rangeCopy.VideoInfoHeader.bmiHeader.biHeight,
                         fmt->VideoInfoHeader.bmiHeader.biCompression,
                         rangeCopy.VideoInfoHeader.bmiHeader.biCompression);
        return STATUS_NO_MATCH;
    }
    HrxModeFromRange(&rangeCopy, &mode);
    if (!HrxModeIntersect(&mode, subtype,
                          (uint32_t)fmt->VideoInfoHeader.bmiHeader.biWidth,
                          (uint32_t)fmt->VideoInfoHeader.bmiHeader.biHeight,
                          (uint64_t)fmt->VideoInfoHeader.AvgTimePerFrame, &match)) {
        HrxLogRejectOnce(HRX_LOG_INFO, "setformat: interval",
                         "setformat: frame interval %I64u outside the range %I64u..%I64u"
                         " (size %ux%u, subtype code %u)",
                         (uint64_t)fmt->VideoInfoHeader.AvgTimePerFrame,
                         mode.MinFrameInterval, mode.MaxFrameInterval,
                         mode.Width, mode.Height, subtype);
        return STATUS_NO_MATCH;
    }
    Fmt->Subtype = match.Subtype;
    Fmt->Width = match.Width;
    Fmt->Height = match.Height;
    Fmt->AvgTimePerFrame = match.AvgTimePerFrame;
    Fmt->SizeImage = match.SizeImage;
    return STATUS_SUCCESS;
}

static VOID HrxUpdatePinFraming(PKSALLOCATOR_FRAMING_EX Framing, ULONG SizeImage)
{
    Framing->FramingItem[0].Frames = HRX_PIN_ALLOCATOR_FRAMES;
    Framing->FramingItem[0].PhysicalRange.MinFrameSize = SizeImage;
    Framing->FramingItem[0].PhysicalRange.MaxFrameSize = SizeImage;
    Framing->FramingItem[0].PhysicalRange.Stepping = 0u;
    Framing->FramingItem[0].FramingRange.Range.MinFrameSize = SizeImage;
    Framing->FramingItem[0].FramingRange.Range.MaxFrameSize = SizeImage;
    Framing->FramingItem[0].FramingRange.Range.Stepping = 0u;
}

// ---- 引脚 Create：记下协商格式，初始化无信号节拍，把分配器帧描述改为图像大小 ----

static NTSTATUS HrxPinCreate(PKSPIN Pin, PIRP Irp)
{
    const KS_DATAFORMAT_VIDEOINFOHEADER *f;
    PKSDEVICE device;
    PHRX_DEVICE ctx;
    HRX_PIN_CONTEXT *pinCtx;
    NTSTATUS status;
    PKSALLOCATOR_FRAMING_EX framing;
    KIRQL oldIrql;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    device = KsPinGetDevice(Pin);
    ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;
    if (ctx == NULL) {
        HrxLogLine(HRX_LOG_ERROR, "pin: create with no device context");
        return STATUS_DEVICE_DOES_NOT_EXIST;
    }
    // 引脚建立时的连接格式是交集选出的格式（交集与建立前的 SetDataFormat 已核对过），
    // 这里只核对格式块的完整性并把宽、高、子类型与帧间隔记进引脚上下文。
    if (Pin->ConnectionFormat == NULL ||
        Pin->ConnectionFormat->FormatSize < sizeof(KS_DATAFORMAT_VIDEOINFOHEADER) ||
        !IsEqualGUID(&Pin->ConnectionFormat->Specifier, &HrxSpecVideoInfo)) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pincreate: specifier",
                         "pin create: connection format is not FORMAT_VideoInfo (format size %u)",
                         (Pin->ConnectionFormat != NULL) ? Pin->ConnectionFormat->FormatSize : 0u);
        return STATUS_INVALID_PARAMETER;
    }
    f = (const KS_DATAFORMAT_VIDEOINFOHEADER *)Pin->ConnectionFormat;
    pinCtx = (HRX_PIN_CONTEXT *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_PIN_CONTEXT),
                                                HRX_FILTER_POOL_TAG);
    if (pinCtx == NULL) {
        HrxLogLine(HRX_LOG_ERROR, "pin: context allocation failed (%u bytes)",
                   (ULONG)sizeof(HRX_PIN_CONTEXT));
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(pinCtx, sizeof(*pinCtx));
    pinCtx->Format.Subtype = HrxSubtypeFromGuid(&f->DataFormat.SubFormat);
    pinCtx->Format.Width = (uint32_t)f->VideoInfoHeader.bmiHeader.biWidth;
    pinCtx->Format.Height = (uint32_t)f->VideoInfoHeader.bmiHeader.biHeight;
    pinCtx->Format.AvgTimePerFrame = (uint64_t)f->VideoInfoHeader.AvgTimePerFrame;
    pinCtx->Format.SizeImage = HrxModeImageBytes(pinCtx->Format.Subtype, pinCtx->Format.Width,
                                                 pinCtx->Format.Height);
    if (pinCtx->Format.Subtype > HRX_MODE_FMT_RGB32 || pinCtx->Format.SizeImage == 0u) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "pincreate: format",
                         "pin create: connection format is not supported (subtype data1 0x%08X,"
                         " size %ux%u)", f->DataFormat.SubFormat.Data1,
                         pinCtx->Format.Width, pinCtx->Format.Height);
        ExFreePoolWithTag(pinCtx, HRX_FILTER_POOL_TAG);
        return STATUS_NO_MATCH;
    }
    status = KsAddItemToObjectBag(Pin->Bag, pinCtx, NULL);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(pinCtx, HRX_FILTER_POOL_TAG);
        HrxLogLine(HRX_LOG_ERROR, "pin: bag add context failed (status 0x%08X)", status);
        return status;
    }
    KeAcquireSpinLock(&ctx->RingLock, &oldIrql);
    pinCtx->PinSerial = HrxPinNextSerial(&ctx->PinSerialCounter);
    KeReleaseSpinLock(&ctx->RingLock, oldIrql);
    // 无信号节拍的定时器与 DPC（hrx_pin.c 的 HrxPinNoSignalDpc；RUN 时开，PAUSE 与 STOP 取消）。
    // DPC 的上下文是设备上下文（运行引脚经 RunningPin 取，KsPinGetDevice 只用于 PASSIVE_LEVEL）。
    KeInitializeTimer(&pinCtx->NoSignalTimer);
    KeInitializeDpc(&pinCtx->NoSignalDpc, HrxPinNoSignalDpc, ctx);
    Pin->Context = pinCtx;

    // 复制本实例的引脚描述与分配器帧描述（KsEdit 进引脚的对象包），帧数设为 4、帧大小改为协商的
    // 图像大小（写法照 avscamera/sys/Capture.cpp 的 UpdateAllocatorFraming）。
    status = KsEdit(Pin, &Pin->Descriptor, HRX_FILTER_POOL_TAG);
    if (NT_SUCCESS(status)) {
        status = KsEdit(Pin, &Pin->Descriptor->AllocatorFraming, HRX_FILTER_POOL_TAG);
    }
    if (!NT_SUCCESS(status)) {
        HrxLogLine(HRX_LOG_ERROR, "pin: KsEdit descriptor failed (status 0x%08X)", status);
        return status;
    }
    framing = (PKSALLOCATOR_FRAMING_EX)(ULONG_PTR)Pin->Descriptor->AllocatorFraming;
    HrxUpdatePinFraming(framing, (ULONG)pinCtx->Format.SizeImage);

    // 流头之后带 KS_FRAME_INFO（帧信息：PictureNumber、DropCount、行跨度）。
    Pin->StreamHeaderSize = sizeof(KSSTREAM_HEADER) + sizeof(KS_FRAME_INFO);
    HrxLogLine(HRX_LOG_INFO, "pin: created, %ux%u subtype code %u, image %u bytes, interval %I64u",
               pinCtx->Format.Width, pinCtx->Format.Height, pinCtx->Format.Subtype,
               pinCtx->Format.SizeImage, pinCtx->Format.AvgTimePerFrame);
    return STATUS_SUCCESS;
}

// ---- SetDataFormat：核对格式在本实例的范围内并记录（[HRX-CAP-AVS] 的"引脚与帧交付"）----

// 两份协商格式的五个字段（子类型、宽、高、帧间隔、图像字节数）是否全部相同。
static int HrxPinFormatSame(const HRX_PIN_FORMAT *A, const HRX_PIN_FORMAT *B)
{
    return (A->Subtype == B->Subtype && A->Width == B->Width && A->Height == B->Height &&
            A->AvgTimePerFrame == B->AvgTimePerFrame && A->SizeImage == B->SizeImage) ? 1 : 0;
}

static NTSTATUS HrxPinSetDataFormat(PKSPIN Pin, PKSDATAFORMAT OldFormat,
                                    PKSMULTIPLE_ITEM OldAttributeList,
                                    const KSDATARANGE *DataRange,
                                    const KSATTRIBUTE_LIST *AttributeRange)
{
    HRX_PIN_FORMAT fmt;
    NTSTATUS status;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(OldAttributeList);
    UNREFERENCED_PARAMETER(AttributeRange);
    // DataRange 是与本连接格式配对的那一个描述数据范围（ks.sys 从本实例的表里选出）；
    // 没有时无法核对，拒绝。
    if (DataRange == NULL) {
        HrxLogRejectOnce(HRX_LOG_WARNING, "setformat: no range",
                         "setformat: no data range paired with the connection format");
        return STATUS_NO_MATCH;
    }
    status = HrxCheckConnectionFormat(Pin, DataRange, &fmt);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    // OldFormat 非空表示引脚已建立（Create 已把 Pin->Context 换成 HRX_PIN_CONTEXT），
    // 记下新的协商格式并同步更新分配器帧描述；OldFormat 为空是建立之前的核对（初始格式由引脚 Create 记）。
    if (OldFormat != NULL) {
        HRX_PIN_CONTEXT *pinCtx = (HRX_PIN_CONTEXT *)Pin->Context;

        if (pinCtx != NULL) {
            // 只在 KSSTATE_STOP 改格式。ks.sys 调本函数时持过滤器控制互斥体
            // （ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/filter-control-mutex-in-avstream.md），
            // 处理互斥体的文档没有列出本函数（同目录 processing-mutex-in-avstream.md），离开 STOP 后
            // 处理函数可能同时按 Format 与转换计划取帧；转换计划与帧 DMA 在 ACQUIRE 时按当前格式
            // 建好，此时改格式会让转换按旧计划写进按新大小分配的帧缓冲。avshws 的
            // DispatchSetFormat 在非 STOP 时同样返回 STATUS_INVALID_DEVICE_STATE
            // （ext-src/windows-driver-samples-stream/avstream/avshws/capture.cpp）。与当前格式
            // 五个字段全部相同的请求仍然接受，不改任何字段：进入 RUN 之前可能有第二次设置，文档要求
            // 尽量不让它失败（同目录 data-range-intersections-in-avstream.md）。
            if (Pin->DeviceState != KSSTATE_STOP) {
                if (HrxPinFormatSame(&pinCtx->Format, &fmt)) {
                    HrxLogLine(HRX_LOG_INFO,
                               "pin: format set again in state %d, same as the current format"
                               " (%ux%u subtype code %u), nothing changed",
                               (int)Pin->DeviceState, fmt.Width, fmt.Height, fmt.Subtype);
                    return STATUS_SUCCESS;
                }
                HrxLogRejectOnce(HRX_LOG_WARNING, "setformat: not stopped",
                                 "setformat: format change in state %d (current %ux%u subtype code %u"
                                 " image %u bytes interval %I64u, requested %ux%u subtype code %u"
                                 " image %u bytes interval %I64u); the format changes only in"
                                 " KSSTATE_STOP -> STATUS_INVALID_DEVICE_STATE",
                                 (int)Pin->DeviceState, pinCtx->Format.Width, pinCtx->Format.Height,
                                 pinCtx->Format.Subtype, pinCtx->Format.SizeImage,
                                 pinCtx->Format.AvgTimePerFrame, fmt.Width, fmt.Height, fmt.Subtype,
                                 fmt.SizeImage, fmt.AvgTimePerFrame);
                return STATUS_INVALID_DEVICE_STATE;
            }
            status = KsEdit(Pin, &Pin->Descriptor, HRX_FILTER_POOL_TAG);
            if (NT_SUCCESS(status)) {
                status = KsEdit(Pin, &Pin->Descriptor->AllocatorFraming, HRX_FILTER_POOL_TAG);
            }
            if (!NT_SUCCESS(status)) {
                HrxLogLine(HRX_LOG_ERROR, "pin: KsEdit framing on format change failed (status 0x%08X)", status);
                return status;
            }
            pinCtx->Format = fmt;
            HrxUpdatePinFraming((PKSALLOCATOR_FRAMING_EX)(ULONG_PTR)Pin->Descriptor->AllocatorFraming,
                                (ULONG)fmt.SizeImage);
            HrxLogLine(HRX_LOG_INFO,
                       "pin: format set, %ux%u subtype code %u, image %u bytes, interval %I64u",
                       fmt.Width, fmt.Height, fmt.Subtype, fmt.SizeImage, fmt.AvgTimePerFrame);
        }
    }
    return STATUS_SUCCESS;
}

// ---- 设备接口缓存的更新（[HRX-CAP-AVS] 的"数据范围"的更新时机）----

// 1 秒周期的检查 DPC（DISPATCH_LEVEL，上下文是设备上下文）：先重排下一秒再复查启用标志
// （与 hrx_pin.c 的无信号节拍同一写法：复查见 0 就取消刚重排的这一次，不会留下无人取消的
// 定时器），然后走与引脚处理函数、FRAME 诊断相同的排队判定——没有引脚运行时也更新。
static VOID
HrxFilterCacheCheckDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)DeferredContext;
    LARGE_INTEGER due;

    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);
    if (ctx == NULL) {
        return;
    }
    due.QuadPart = -HRX_FILTER_CACHE_CHECK_100NS;
    (VOID)KeSetTimer(&ctx->CacheCheckTimer, due, &ctx->CacheCheckDpc);
    if (InterlockedCompareExchange(&ctx->CacheCheckEnabled, 0, 0) == 0) {
        KeCancelTimer(&ctx->CacheCheckTimer);
        return;
    }
    HrxFilterCacheUpdateQueue(ctx);
}

// 排队一次缓存的更新（hrx.h 的说明；引脚处理函数与 FRAME 诊断在 PASSIVE_LEVEL 调用，
// 1 秒检查在 DISPATCH_LEVEL 调用）：信号代号与 CacheTargetGeneration 不同才动（同一代号
// 只更新一次），代号 0 是"还没有信号描述"（第一次发布从 1 起）。CacheLock 内判定检查
// 正在运行并占住"在队"标志，与最后一个实例的关闭互斥：关闭方持同一把锁清启用标志，本函数
// 要么先递增在队计数（释放设备上下文时等本工作项执行完才释放工作项），要么看到标志已清而
// 放弃排队（下一次实例建立后的检查对当时的代号补一次更新）。
VOID HrxFilterCacheUpdateQueue(PHRX_DEVICE Ctx)
{
    HRX_SIGNAL sig;
    LONG gen;
    KIRQL oldIrql;

    KeAcquireSpinLock(&Ctx->SigLock, &oldIrql);
    sig = Ctx->Signal;
    KeReleaseSpinLock(&Ctx->SigLock, oldIrql);
    gen = (LONG)sig.Generation;
    if (gen == 0) {
        return;
    }
    if (InterlockedCompareExchange(&Ctx->CacheTargetGeneration, gen, gen) == gen) {
        return;
    }
    InterlockedExchange(&Ctx->CacheTargetGeneration, gen);

    KeAcquireSpinLock(&Ctx->CacheLock, &oldIrql);
    if (InterlockedCompareExchange(&Ctx->CacheCheckEnabled, 0, 0) == 0 ||
        Ctx->CacheUpdateWorkItem == NULL) {
        KeReleaseSpinLock(&Ctx->CacheLock, oldIrql);
        return;
    }
    if (InterlockedCompareExchange(&Ctx->CacheWorkerBusy, 1, 0) != 0) {
        // 已有一个工作项在队或运行中：它出口复查目标代号（此刻已是本代号），补做这一次，
        // 不重复排队。
        KeReleaseSpinLock(&Ctx->CacheLock, oldIrql);
        return;
    }
    InterlockedIncrement(&Ctx->CacheWorkerActive);
    KeReleaseSpinLock(&Ctx->CacheLock, oldIrql);
    // 上下文传设备上下文：工作项例程按它取计数与工厂（传 NULL 时例程第一次运行就访问空指针）。
    IoQueueWorkItem(Ctx->CacheUpdateWorkItem, HrxFilterCacheUpdateWorker,
                    CriticalWorkQueue, Ctx);
}

// 缓存更新的工作项（PASSIVE_LEVEL，系统工作线程）：调 KsFilterFactoryUpdateCacheData，
// 使重新打开设备的应用按新的信号看到首选模式。出口先清"在队"标志（新的触发此后自己
// 排队），再复查目标代号：排队期间又有代号变化时占回标志，用本工作项再排一遍（计数
// 不减，工作项仍算在队；占不到说明新的触发已排队，它会处理新代号）；目标代号为 0
// （最后一个过滤器实例已关闭或设备上下文正在释放）或没有变化时真正退出，出口递减在队
// 计数——释放设备上下文时等它回 0 才释放工作项（HrxFilterCacheRelease）。目标代号为 0 时
// 不调 KsFilterFactoryUpdateCacheData，同样先清"在队"标志再复查，下一轮实例的排队不被残留的
// 标志挡住。
static VOID
HrxFilterCacheUpdateWorker(PDEVICE_OBJECT DeviceObject, PVOID Context)
{
    PHRX_DEVICE ctx = (PHRX_DEVICE)Context;
    PKSFILTERFACTORY factory;
    LONG gen;
    LONG now;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(DeviceObject);
    for (;;) {
        gen = InterlockedCompareExchange(&ctx->CacheTargetGeneration, 0, 0);
        factory = ctx->FilterFactory;
        if (gen != 0 && factory != NULL) {
            status = KsFilterFactoryUpdateCacheData(factory, NULL);
            if (NT_SUCCESS(status)) {
                HrxLogLine(HRX_LOG_INFO, "filter: cache data updated for generation %u",
                           (uint32_t)gen);
            } else {
                HrxLogLine(HRX_LOG_WARNING,
                           "filter: cache data update failed for generation %u (status 0x%08X)",
                           (uint32_t)gen, status);
            }
        } else if (gen != 0) {
            HrxLogRejectOnce(HRX_LOG_WARNING, "filter: cache no factory",
                             "filter: no filter factory for the cache update (generation %d)", gen);
        }
        InterlockedExchange(&ctx->CacheWorkerBusy, 0);
        now = InterlockedCompareExchange(&ctx->CacheTargetGeneration, 0, 0);
        if (now == 0 || now == gen) {
            break;
        }
        if (InterlockedCompareExchange(&ctx->CacheWorkerBusy, 1, 0) != 0) {
            break;
        }
        IoQueueWorkItem(ctx->CacheUpdateWorkItem, HrxFilterCacheUpdateWorker,
                        CriticalWorkQueue, ctx);
        return;
    }
    InterlockedDecrement(&ctx->CacheWorkerActive);
}

// 停 1 秒检查：先在 CacheLock 内清启用标志并把目标代号清 0（排队路径同锁判定，此刻的排队
// 要么已递增在队计数，要么见标志已清而放弃；目标清 0 使在队的工作项不再调
// KsFilterFactoryUpdateCacheData、尽快退出，也使下一轮实例的检查对当时的代号补一次更新），
// 再取消定时器，再等排队的 DPC 执行完（与引脚停节拍同一写法；KeFlushQueuedDpcs 只等已排队的
// DPC 运行完，有上界）。PASSIVE_LEVEL。
static VOID HrxFilterCacheCheckStop(PHRX_DEVICE Ctx)
{
    KIRQL oldIrql;

    KeAcquireSpinLock(&Ctx->CacheLock, &oldIrql);
    InterlockedExchange(&Ctx->CacheCheckEnabled, 0);
    InterlockedExchange(&Ctx->CacheTargetGeneration, 0);
    KeReleaseSpinLock(&Ctx->CacheLock, oldIrql);
    KeCancelTimer(&Ctx->CacheCheckTimer);
    KeFlushQueuedDpcs();
}

// Close 分派（AVStream 代持设备互斥体与本过滤器的控制互斥体调用）：实例数减一；最后一个
// 实例关闭时停 1 秒检查。这里不等更新工作项：查询移除、查询停止与进入 D3 的回调都要先取
// 同一个设备互斥体，Close 里的等待不结束，PnP 的停用与关机一起停住（hrx_calc.h 的
// HRX_CACHE_WORKER_WAIT_MS 一段）。工作项随设备上下文保留，在释放设备上下文时等它退出
// （HrxFilterCacheRelease，最多 HRX_CACHE_WORKER_WAIT_MS）。每次关闭写一行：停用卡住时，
// 日志能看出应用是否关掉了它的过滤器实例。
static NTSTATUS
HrxFilterClose(PKSFILTER Filter, PIRP Irp)
{
    PKSDEVICE device = KsFilterGetDevice(Filter);
    PHRX_DEVICE ctx = (device != NULL) ? (PHRX_DEVICE)device->Context : NULL;
    LONG left;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Irp);
    if (ctx == NULL) {
        HrxLogLine(HRX_LOG_WARNING, "filter: closed with no device context");
        return STATUS_SUCCESS;
    }
    left = InterlockedDecrement(&ctx->CacheFilterInstances);
    if (left == 0) {
        HrxFilterCacheCheckStop(ctx);
    }
    HrxLogLine(HRX_LOG_INFO, "filter: closed, %ld instance(s) left (cache update worker %ld active,"
               " not waited for under the AVStream device mutex)",
               left, InterlockedCompareExchange(&ctx->CacheWorkerActive, 0, 0));
    return STATUS_SUCCESS;
}

// 设备接口缓存更新的设备级资源（hrx.h）：添加设备时初始化锁、定时器与 DPC，分配工作项。
// 分配失败写一行，此后这台设备不更新缓存（过滤器实例正常建立）。PASSIVE_LEVEL。
VOID HrxFilterCacheInit(PHRX_DEVICE Ctx)
{
    KeInitializeSpinLock(&Ctx->CacheLock);
    KeInitializeTimer(&Ctx->CacheCheckTimer);
    KeInitializeDpc(&Ctx->CacheCheckDpc, HrxFilterCacheCheckDpc, Ctx);
    Ctx->CacheUpdateWorkItem = IoAllocateWorkItem(Ctx->DeviceObject);
    if (Ctx->CacheUpdateWorkItem == NULL) {
        HrxLogLine(HRX_LOG_WARNING,
                   "filter: cache update work item allocation failed (device object %p);"
                   " the device interface cache is not refreshed for this device",
                   (PVOID)Ctx->DeviceObject);
    }
}

// 释放设备上下文之前收掉缓存更新（hrx.h）：停检查（正常时最后一个实例关闭已停过，重复无害），
// 清掉工厂指针（还没开始的一轮不再调 KsFilterFactoryUpdateCacheData），等在队或运行中的
// 工作项退出，最多 HRX_CACHE_WORKER_WAIT_MS（hrx_calc.h 的 HrxPollStep 逐毫秒判定）。
// 退出了就释放工作项，返回 1；到时限仍在运行就写一行原因，工作项与设备上下文都保留
// （HrxAsyncMayRelease：它退出前还会访问二者），返回 0。PASSIVE_LEVEL，不持 AVStream 的
// 互斥体（移除回调与信号线程调用）。
int HrxFilterCacheRelease(PHRX_DEVICE Ctx)
{
    uint32_t since = (uint32_t)(KeQueryInterruptTime() / 10000ull);
    uint32_t now = since;
    uint32_t poll;
    LARGE_INTEGER delay;

    PAGED_CODE();
    HrxFilterCacheCheckStop(Ctx);
    Ctx->FilterFactory = NULL;
    delay.QuadPart = -10000LL;   // 1 ms
    for (;;) {
        poll = HrxPollStep(InterlockedCompareExchange(&Ctx->CacheWorkerActive, 0, 0) == 0 ? 1u : 0u,
                           now, since, HRX_CACHE_WORKER_WAIT_MS);
        if (poll != HRX_POLL_AGAIN) {
            break;
        }
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
        now = (uint32_t)(KeQueryInterruptTime() / 10000ull);
    }
    if (HrxAsyncMayRelease(poll) == 0u) {
        HrxLogLine(HRX_LOG_ERROR,
                   "release: the cache update work item %p is still active (%ld) %u ms after the stop"
                   " (limit %u ms); the work item and the device context %p are kept (leaked)",
                   (PVOID)Ctx->CacheUpdateWorkItem, InterlockedCompareExchange(&Ctx->CacheWorkerActive, 0, 0),
                   now - since, HRX_CACHE_WORKER_WAIT_MS, (PVOID)Ctx);
        return 0;
    }
    if (Ctx->CacheUpdateWorkItem != NULL) {
        IoFreeWorkItem(Ctx->CacheUpdateWorkItem);
        Ctx->CacheUpdateWorkItem = NULL;
    }
    return 1;
}
