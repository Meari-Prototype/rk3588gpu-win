/*
 * mjpgdev.h：硬件 MJPEG 解码 MFT 的 D3D11 解码引擎。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 引擎是 D3D11 视频接口的使用者：从设备管理器取设备句柄，在设备上找三个 MJPEG 解码 profile
 * 与解码配置，按 (profile, 宽, 高, 输出格式) 建解码器，建一个输出纹理数组（每层一个输出视图与
 * 一个 DXGI 媒体缓冲；样本在每次交出时新建），每帧交四类缓冲（图像参数、量化矩阵、霍夫曼表、
 * 码流）。调用次序照
 * ext-src/ms-win32-medfound/desktop-src/medfound/supporting-direct3d-11-video-decoding-in-media-foundation.md
 * 的全文与 mesa/tests/vdecprobe/vdecprobe_jpegd3d.h 的 Vpj3Decode。
 *
 * 调用者持有 MFT 对象锁时调用本文件的函数；引擎另有一把锁，保护槽位簿记、解码调用与设备资源：
 * 样本回收回调在任意线程上到达，只在那把锁里把该槽标成空闲，不调 D3D11（解码路径已经在锁里时是
 * 一次递归进入）。锁的次序是 MFT 对象锁 → 引擎锁，没有第三把锁。
 *
 * 引擎不注册任何东西、不写注册表；日志经 mjpglog.h 写出，本文件不写日志。
 *
 * 单测注入（mjpgtest_dev.h）：MjdSetTestCalls 把解码调用面换成模拟的 ID3D11VideoContext 虚表，
 * MjdSetTestFactory 把建解码器换成模拟的工厂，MjdSetTestDevice 把设备更换、能力读数与移除原因换成
 * 模拟的设备，MjdTestPool 建一个没有纹理、每槽一块内存缓冲的池，MjdSetTestSystemCopy 把系统内存拷贝换成
 * 模拟实现，MjdSetTestPoolResult 让测试池按给定的 HRESULT 失败，MjdSetTestRealReopen 让装了模拟设备
 * 时重开仍走真实的 MjsReopenOwnDevice，MjdSetTestAdapters 让选适配器用一张注入的读数表代替 DXGI
 * 枚举与逐行探测。这些函数只给单测用，正常路径不调用。
 */
#ifndef MJPGDEV_H
#define MJPGDEV_H

#include "mjpglog.h"
#include "mjpgparse.h"
#include "mjpgtypes.h"

#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>

/* SDK 的 d3d11.h 与 d3d10.h 里有不带名称的联合，/W4 下报 C4201；本模块必须用它们，因此在包含
 * 期间关掉这一条，其余警告照常。dxgi.h 与 Media Foundation 的头文件不报这一条。 */
#pragma warning(push)
#pragma warning(disable : 4201)
#include <d3d11.h>
#include <d3d10.h>          /* ID3D10Multithread（设备的多线程保护） */
#pragma warning(pop)

#include <dxgi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>

#include <stdint.h>

/* 输出纹理池的槽数上限：MJT_POOL_MAX 份给下游，另 2 份是本 MFT 自己的（正在解码、已解完待取）。 */
#define MJD_MAX_SLOTS (MJT_POOL_MAX + 2u)

/* 每层输出视图按解码 profile 分三种（4:2:0、4:2:2、4:4:4）：同一层的纹理可以用三种 profile 的
 * 输出视图，视图在第一次用到时建。 */
#define MJD_PROFILE_COUNT 3u

/* 三个解码 profile 在设备上的读数。位掩码的 bit0、bit1、bit2 依次是 MJPEG 4:2:0、4:2:2、4:4:4。 */
typedef struct MJD_CAPS {
    UINT32 PresentMask;   /* GetVideoDecoderProfile 枚举到的那几个 */
    UINT32 Nv12Mask;      /* CheckVideoDecoderFormat(NV12) 回真的那几个 */
    int    Yuy2;          /* 4:2:2 的 profile 收 YUY2（只有它能直接输出 YUY2） */
    UINT32 Configs;       /* 4:2:0 的 profile 在查询尺寸与 NV12 下的配置数 */
    UINT32 LuidLow;       /* 设备的适配器 LUID */
    UINT32 LuidHigh;
} MJD_CAPS;

/* 解码调用面。正常路径直接调 ID3D11VideoContext 的六个方法；单测把这张表换成模拟实现，
 * 引擎因此能在没有设备时走完一帧的全部步骤。 */
typedef struct MJD_CALLS {
    HRESULT (*BeginFrame)(void *context, void *decoder, ID3D11VideoDecoderOutputView *view,
                          UINT contentKeySize, const void *contentKey);
    HRESULT (*GetBuffer)(void *context, void *decoder, D3D11_VIDEO_DECODER_BUFFER_TYPE type,
                         UINT *size, void **data);
    HRESULT (*ReleaseBuffer)(void *context, void *decoder, D3D11_VIDEO_DECODER_BUFFER_TYPE type);
    HRESULT (*Submit)(void *context, void *decoder, UINT count,
                      const D3D11_VIDEO_DECODER_BUFFER_DESC *descriptors);
    HRESULT (*EndFrame)(void *context, void *decoder);
} MJD_CALLS;

/* 建解码器的调用面：正常路径是 ID3D11VideoDevice::CreateVideoDecoder 与解码器的 Release。 */
typedef struct MJD_DECODER_FACTORY {
    HRESULT (*Create)(void *context, const D3D11_VIDEO_DECODER_DESC *desc,
                      const D3D11_VIDEO_DECODER_CONFIG *config, ID3D11VideoDecoder **decoder);
    void (*Release)(void *context, ID3D11VideoDecoder *decoder);
} MJD_DECODER_FACTORY;

struct MJD;   /* 引擎结构在后面定义：下发这个单测注入的函数指针只用到它的指针 */
struct MJD_TEST_ADAPTERS;   /* 单测的选适配器行级注入，定义在 MJD_ADAPTER 之后 */

/* 自建设备的系统内存拷贝（MjsCopyToSystem）。单测把它换成模拟实现：没有真实纹理时也能走完
 * 自建设备一路的交付，并能让拷贝按给定的 HRESULT 失败（核对设备丢失的判定）。 */
typedef HRESULT (*MJD_SYSTEM_COPY)(void *context, struct MJD *d, UINT32 slot, const MJT_GEOM *geom,
                                   DXGI_FORMAT format, IMFSample **out);

/* 分配器回调对象与每槽的状态对象在 mjpgdev.c 里定义；这里只提前向声明它们的指针。 */
struct MJD_ALLOCATOR;
struct MJD_SLOT_STATE;

/* 引擎。零初始化即"未打开"：全部指针为空、没有设备。MjdInit 建锁与分配器，MjdOpen 取设备，
 * MjdClose 放设备与池，MjdFini 删锁。 */
typedef struct MJD {
    /* 设备。Manager 是打开时加过引用的一份：客户交的那份由 MFT 对象自己持有，没有设备管理器时
     * 是本模块自己建的（OwnDevice = 1）。 */
    IMFDXGIDeviceManager      *Manager;
    HANDLE                     Device;
    ID3D11Device              *D3DDevice;
    ID3D11VideoDevice         *VideoDevice;
    ID3D11DeviceContext       *DeviceContext;   /* 立即上下文，自己持有一次引用 */
    ID3D11VideoContext        *VideoContext;
    LUID                       Luid;
    int                        Open;
    HRESULT                    RebuildHr;       /* 最近一次设备更换的结果，成功重建池后清除 */
    int                        CapsValid;       /* Caps 与 CapsWidth、CapsHeight 是否有效 */

    /* 能力读数：设备更换后的重开用它重新核对 */
    MJD_CAPS                   Caps;
    UINT32                     CapsWidth;
    UINT32                     CapsHeight;

    /* 解码器：按 (profile, 宽, 高, 输出格式) 建；四项任一项变了才重建 */
    ID3D11VideoDecoder        *Decoder;
    GUID                       DecoderProfile;
    UINT32                     DecoderWidth;
    UINT32                     DecoderHeight;
    DXGI_FORMAT                DecoderFormat;

    /* 输出纹理池：一个 ArraySize = Slots 的纹理数组；每层每 profile 一个输出视图，每层一个媒体缓冲。
     * 缓冲在槽空闲时由槽持有；交出时转进新建的样本（该项置空），样本归还时由回调取回，核对是本层
     * 的缓冲才收回。HandedOut 只给测试池（没有纹理）核对用：交出的缓冲地址，不持引用。 */
    ID3D11Texture2D           *PoolTexture;
    ID3D11VideoDecoderOutputView *Views[MJD_MAX_SLOTS][MJD_PROFILE_COUNT];
    IMFMediaBuffer            *Buffers[MJD_MAX_SLOTS];
    const void                *HandedOut[MJD_MAX_SLOTS];
    int                        Busy[MJD_MAX_SLOTS];
    UINT32                     SlotGenerations[MJD_MAX_SLOTS];   /* 该槽的样本属于哪个池 */
    UINT32                     Slots;
    UINT32                     FreeSlots;
    UINT32                     Generation;      /* 池代号，从 1 起每次重建加 1 */
    DXGI_FORMAT                PoolFormat;
    UINT32                     PoolWidth;
    UINT32                     PoolHeight;
    UINT32                     PoolCount;       /* 重建用的参数：份数、额外的绑定标志与杂项标志 */
    UINT32                     PoolBindFlags;
    UINT32                     PoolMiscFlags;
    IMFAsyncCallback          *PoolOnRelease;   /* 客户端通知回调（可为 NULL），池重建时换掉 */
    struct MJD_ALLOCATOR      *PoolAllocator;   /* 当前池的跟踪样本分配器（池销毁时放掉） */
    struct MJD_SLOT_STATE     *States[MJD_MAX_SLOTS];

    /* 图像参数的 statusReportFeedbackNumber：从 1 起每帧加 1，回绕时跳过 0 */
    UINT32                     Feedback;

    /* 没有设备管理器时的自建设备（mjpgsys.c）：OwnDevice 为 1 表示 Manager 是本模块自己建的，
     * 关设备时随它一起放掉。OwnAdapter 是选中的 DXGI 适配器序号（只在日志与 devprobe 用）。
     * Staging 是拷进系统内存用的暂存纹理：一份，按尺寸与格式复用，池里的纹理只供解码。
     * ReopenTick 是最近一次重开自建设备的时刻（GetTickCount64），0 表示还没有试过。LostTick 与
     * ReopenAttempts 记这一轮设备丢失：第一次尝试的时刻与已经试了几次，成功重开的一行写出等了多久、
     * 试了几次，关闭时还没有回来则由 mjpgdec.c 写出；成功之后清零。重试的间隔由 mjpgdec.c 的定时器
     * 掌握（MJD_REOPEN_INTERVAL_MS），引擎每次被调用只试一次。 */
    int                        OwnDevice;
    UINT32                     OwnAdapter;
    int                        OwnAdapterTypeKnown;   /* 选中的适配器查到了类型位（打开行写 render 还是 type unknown） */
    UINT64                     ReopenTick;
    UINT64                     LostTick;
    UINT32                     ReopenAttempts;
    ID3D11Texture2D           *Staging;
    UINT32                     StagingWidth;
    UINT32                     StagingHeight;
    DXGI_FORMAT                StagingFormat;

    /* 最近一次重开自建设备失败的一步、那一步的 HRESULT 与那一次的读数：客户面的 MEError 原因行
     * 用它（"设备回来了，不再给出当前输出"一类）。成功重开之后不再有效。 */
    int                        ReopenStep;
    HRESULT                    ReopenHr;
    MJD_CAPS                   ReopenCaps;

    /* 单测注入（正常路径全为空） */
    const MJD_CALLS           *TestCalls;
    void                      *TestCallContext;
    const MJD_DECODER_FACTORY *TestFactory;
    void                      *TestFactoryContext;
    const struct MJD_TEST_DEVICE *TestDevice;
    void                      *TestDeviceContext;
    UINT32                     TestPoolSlots;   /* MjdTestPool 的份数：设备更换后按它重建测试池 */
    HRESULT                    TestPoolHr;      /* 单测：测试池按这个 HRESULT 失败（S_OK 时正常建） */
    int                        TestRealReopen;  /* 单测：装了模拟设备时重开仍走 MjsReopenOwnDevice */
    MJD_SYSTEM_COPY            TestSystemCopy;  /* MjsCopyToSystem 的模拟实现（NULL 时用真实的一路） */
    void                      *TestSystemCopyContext;
    struct MJD_TEST_ADAPTERS  *TestAdapters;    /* 单测：选适配器的一轮读数（NULL 时按 DXGI 枚举） */

    CRITICAL_SECTION           Lock;            /* 槽位簿记与解码调用 */
} MJD;

/* 设备更换与能力读数的模拟（单测）：装上之后 MjdTestDevice 不再问设备管理器，重开、能力读数与
 * 移除原因由模拟对象给。四个函数都在引擎锁里被调用，返回值与真实调用同义。 */
typedef struct MJD_TEST_DEVICE {
    /* IMFDXGIDeviceManager::TestDevice 的结果：MF_E_DXGI_NEW_VIDEO_DEVICE 表示设备换了。 */
    HRESULT (*Test)(void *context);
    /* "重开"：把模拟设备装进引擎（Open 置 1、Device 非空）。失败按打开失败处理。 */
    HRESULT (*Open)(void *context, MJD *d);
    /* 能力读数：填满 caps 的五个读数项；失败表示新设备读不出 MJPEG 能力。 */
    HRESULT (*Caps)(void *context, UINT32 width, UINT32 height, MJD_CAPS *caps);
    /* ID3D11Device::GetDeviceRemovedReason 的结果（为 NULL 时按 S_OK）：模拟"这一步回 E_FAIL 而设备
     * 已被移除"的开发板读数。 */
    HRESULT (*RemovedReason)(void *context);
} MJD_TEST_DEVICE;

/* 建锁与反馈号的初值。对象创建时调用一次。 */
void MjdInit(MJD *d);

/* 放掉设备与池、删锁。对象释放时调用一次。已交出、还没归还的样本归还时回调仍会用到本引擎，
 * 调用方要等这些样本都归还之后再调用：已交出的样本持有分配器，分配器持有客户端通知；经 mjpgdec.c
 * 用时客户端通知持有 MFT 对象的引用，嵌在对象里的引擎因此活到最后一个回调结束。 */
void MjdFini(MJD *d);

/* 取设备句柄、四个接口与多线程保护。mgr 为空时返回 E_INVALIDARG；已用同一个管理器打开时直接回
 * S_OK，换了管理器时先关旧的。OpenDeviceHandle 与 GetVideoService 失败返回
 * MF_E_UNSUPPORTED_D3D_TYPE：拓扑随后发空的设备管理器重新协商（说明页的回退规则）。 */
HRESULT MjdOpen(MJD *d, IMFDXGIDeviceManager *mgr);

/* 读设备的三个 MJPEG profile 与各收哪种输出，并查 4:2:0 在 w×h、NV12 下的配置数。
 * 三个 profile 都不在、4:2:0 不收 NV12 或 4:2:0 没有配置时返回 MF_E_UNSUPPORTED_D3D_TYPE，
 * caps 照样填读数。没有打开设备时也返回 MF_E_UNSUPPORTED_D3D_TYPE。 */
HRESULT MjdCaps(MJD *d, UINT32 w, UINT32 h, MJD_CAPS *caps);

/* 按 (profile, 宽, 高, 输出格式) 建解码器；四项与当前解码器相同则不重建。配置取
 * GetVideoDecoderConfig 的第 0 项。 */
HRESULT MjdEnsureDecoder(MJD *d, const GUID *profile, UINT32 w, UINT32 h, DXGI_FORMAT fmt);

/* 建输出纹理池：w2 × h2、fmt、D3D11_USAGE_DEFAULT 的纹理数组（ArraySize = count），
 * BindFlags = D3D11_BIND_DECODER | bindFlags，MiscFlags = miscFlags。每层一个媒体缓冲
 * （MFCreateDXGISurfaceBuffer 取该层）；样本不在这里建，每次交出时新建并装跟踪。
 * onRelease 是池的客户端通知（可为 NULL）。输出视图在解码时按 profile 建。
 * 池重建时先销毁旧池（缓冲、视图、纹理一起放掉），池代号加 1。 */
HRESULT MjdPoolCreate(MJD *d, UINT32 count, UINT32 w2, UINT32 h2, DXGI_FORMAT fmt, UINT32 bindFlags,
                      UINT32 miscFlags, IMFAsyncCallback *onRelease);

/* 取一个空闲槽，标成忙。槽里没有媒体缓冲（上一个样本归还时不带本层的缓冲）时先按该层重建一个
 * DXGI 缓冲；重建失败（或测试池没有纹理可建）时写原因、该槽保持空闲，接着试下一个空闲槽。空闲槽
 * 全都备不好缓冲时返回第一次失败的 HRESULT，调用方按丢帧处理。没有空闲槽时返回 MF_E_NOTACCEPTING。 */
HRESULT MjdPoolAcquire(MJD *d, UINT32 *slot);

/* 解一帧：TestDevice → 解码器与输出视图 → DecoderBeginFrame → 取、填、放四类缓冲 →
 * SubmitDecoderBuffers → DecoderEndFrame。*slot 进来时是 MjdPoolAcquire 取到的槽；TestDevice 发现
 * 设备换过、池已重建时，旧池的槽随旧池作废，这一帧从新池重新取槽，*slot 写回实际用的槽（调用方
 * 之后按它拷贝或记日志）。新池没有空槽时这一帧按丢帧处理。
 * 成功时 *out 是新建的样本：不带时间、时长与任何属性，只装着该槽的媒体缓冲，已装跟踪；调用方与
 * 下游放掉样本与缓冲的全部引用时分配器回调取回缓冲并把槽标成空闲（out 为 NULL 表示调用方不要
 * 样本，槽当场归还）；失败时这一帧按丢帧处理：槽位归还，*out 为空，返回值是那一步的 HRESULT。
 * f 的 statusReportFeedbackNumber 由引擎覆盖，f 本身不变。 */
HRESULT MjdDecode(MJD *d, UINT32 *slot, const MJP_FRAME *f, const uint8_t *bits, IMFSample **out);

/* 每帧之前调：TestDevice 报 MF_E_DXGI_NEW_VIDEO_DEVICE 时按说明页的次序重建（关句柄、放解码器与
 * 池、重开、重新取能力、重建池），changed 置 1 并计数。重建后按当前输出类型的格式与尺寸（池创建时
 * 记下的那三项）再核一次；新设备不再满足时返回 MF_E_UNSUPPORTED_D3D_TYPE 并写一行原因（客户端据此
 * 报 MEError）。没有设备（模拟接口或没有设备管理器）时回 S_OK。 */
HRESULT MjdTestDevice(MJD *d, BOOL *changed);

/* ---- 设备丢失（判定与做法见 design.md 的"设备丢失"一节） -------------------------------------- */

/* 自建设备丢失之后重开的重试间隔：一次尝试失败（设备还没有回来）之后，mjpgdec.c 的定时器隔这么多毫秒
 * 再试一次，其间不要输入。DXGI 只要求设备移除之后重新枚举适配器，没有给出重试的间隔与上限
 * [参考: ext-src\ms-dxgi-swapchain\d3d10-graphics-programming-guide-dxgi.md:67]，
 * 这个取值因此没有出处，只记录：成功重开的一行写出等了多久、试了几次，不设总上限。 */
#define MJD_REOPEN_INTERVAL_MS 1000u

/* 设备丢失的两种判定结果。 */
#define MJD_LOST_NONE   0
#define MJD_LOST_DEVICE 1

/* 判一次失败是不是设备丢失：hr 是 DXGI 的 DEVICE_REMOVED、DEVICE_HUNG、DEVICE_RESET 或
 * DRIVER_INTERNAL_ERROR 之一，或 removedReason（ID3D11Device::GetDeviceRemovedReason 的返回值）
 * 是失败码，即判为丢失；其余失败不是（按普通的丢帧处理）。纯函数：不取锁、不读设备、不写日志，
 * 单测直接核对这张表（mjpgtool selftest 的 dev 套件）。 */
int MjdLostKind(HRESULT hr, HRESULT removedReason);

/* 判为设备丢失时报给客户的状态（客户管理器一路的 MEError 事件状态）：总是四个 DXGI 设备失效码之一，
 * 客户据此知道要重建设备。hr 本身是其中之一时取 hr；否则取 removedReason（设备的
 * GetDeviceRemovedReason）——开发板实测提交回 E_FAIL（0x80004005）而设备的移除原因是
 * DXGI_ERROR_DEVICE_REMOVED，E_FAIL 不能让客户分辨出设备丢失；removedReason 是别的失败码（例如
 * DXGI_ERROR_INVALID_CALL）时取 DXGI_ERROR_DEVICE_REMOVED，客户再自己读移除原因。按 MjdLostKind
 * 不是设备丢失时原样回 hr。纯函数，单测直接核表。 */
HRESULT MjdLostStatus(HRESULT hr, HRESULT removedReason);

/* 一次失败是不是设备丢失：先按 MjdLostKind 判 hr 与当前设备的 GetDeviceRemovedReason；自建设备在
 * 上一次重开失败之后处于关着的状态（Open 为 0），此后每一帧的任何失败都按设备丢失处理，直到重开
 * 成功。判为丢失且 status 非空时写 MjdLostStatus 的结果（报给客户的状态）。 */
int MjdLostDevice(MJD *d, HRESULT hr, HRESULT *status);

/* 设备丢失之后由本 MFT 重开自建设备，每次调用试一次：按 MjsReopenOwnDevice 重新选适配器（每次新建
 * DXGI 工厂重新枚举；客户写了 MFT_ENUM_ADAPTER_LUID 而重启之后找不到那个 LUID 时退回按 DXGI 次序取
 * 第一个满足的），重读能力、复核当前输出类型、按原参数重建池，计数 device_changes。重试的时机与间隔
 * 由调用者掌握（mjpgdec.c：判出丢失时试一次，之后由定时器每隔 MJD_REOPEN_INTERVAL_MS 试一次）。
 * 只有自建设备（OwnDevice 为 1）才重开：用客户的设备管理器时返回 E_INVALIDARG，MFT 不能替客户换设备。
 * 失败（设备还没有回来、读不出能力、不再给出当前输出、池建不回来）时引擎回到"设备关着、没有池"的
 * 一致状态：Open 为 0、OwnDevice 仍为 1、池参数与池的回收通知留着，下一次调用照样能试。
 * cause 是触发这次重开的那个失败的 HRESULT，写进"设备丢失"一行的读数。
 * kind 非空时写这一次失败属于哪一类（MJD_REOPEN_WAIT 或 MJD_REOPEN_OUTPUT，见 MjsReopenKind）；
 * 成功时不写。失败的一步、HRESULT 与读数另记在引擎的 ReopenStep、ReopenHr 与 ReopenCaps 里，客户面的
 * MEError 原因行用它。这一轮的第一次尝试时刻与次数记在 LostTick 与 ReopenAttempts。 */
HRESULT MjdReopenOwnDevice(MJD *d, IMFAttributes *attrs, HRESULT cause, int *kind);

/* 放掉解码器、池、设备句柄与管理器的那一份引用（d->Manager 置空、设备与暂存纹理一并放掉）。
 * 解码器的四项缓存（profile、宽、高、输出格式）一并清掉：重开之后的第一帧按新设备重建解码器。
 * 下次打开要由调用方重新交出设备管理器（mjpgdec.c 自己持有客户端的那份，自建设备在
 * mjpgsys.c 重新建）。 */
void MjdClose(MJD *d);

/* 把槽标成空闲（样本没有交出时用，例如解码失败）。generation 与槽的不一致（旧池）时只放弃。
 * 分配器回调先把取回的缓冲放回槽里再调它；单测也直接调用。 */
void MjdSampleGone(MJD *d, UINT32 slot, UINT32 generation);

/* ---- 没有设备管理器时：自建设备与系统内存输出（mjpgsys.c） ------------------------------------ */

/* D3DKMT_ADAPTERTYPE 的两位（位序按缺省的 WDDM3_2：RenderSupported 是 bit0、IndirectDisplayDevice
 * 是 bit6）[SDK: shared/d3dkmthk.h 的 D3DKMT_ADAPTERTYPE.RenderSupported 与
 * D3DKMT_ADAPTERTYPE.IndirectDisplayDevice]。本 MFT 不包含测试头，规则按
 * mesa/tests/common/adapterpick.h 的文件头另写一份。 */
#define MJS_BIT_RENDER_SUPPORTED  0x0001u
#define MJS_BIT_INDIRECT_DISPLAY  0x0040u

/* 一个 DXGI 适配器的 MJPEG 读数。Index 是 DXGI 的枚举序号；Report 是 4:2:0 的 profile 在不在，
 * Nv12 是 4:2:0 收不收 NV12。TypeOk 是 KMTQAITYPE_ADAPTERTYPE 查询成功，TypeStatus 是失败时的
 * NTSTATUS，TypeBits 是查到的类型位；ProbeHr 是在这个适配器上建设备、打开视频接口并读出能力的结果，
 * S_OK 表示读到了能力（报了什么都由 Report 与 Nv12 给出），不等于 S_OK 时是那一步的失败（例如设备
 * 建不出来）。单测直接填这张表，不建真实设备。 */
typedef struct MJD_ADAPTER {
    UINT32  Index;
    LUID    Luid;
    int     Report;
    int     Nv12;
    int     TypeOk;
    UINT32  TypeStatus;
    UINT32  TypeBits;
    HRESULT ProbeHr;
} MJD_ADAPTER;

/* 单测的选适配器行级注入（MjdSetTestAdapters）：装上之后 mjs_open_own_device 用 Rows 这一张表代替
 * 一次 DXGI 枚举、类型位查询与逐行建设备——选适配器的判定、失败的一步与分类走的仍是真实的那一段代码，
 * 因此重开失败的原因行写出真实的 step。选中一行之后在模拟设备（MjdSetTestDevice）上打开并读能力，
 * 引擎的 LUID 与 OwnAdapter 取那一行的。Calls 记下这张表被用过几次（用例据此数重开的次数）。
 * 定时器线程上的重开也读这张表：用例换表时持有引擎锁。 */
typedef struct MJD_TEST_ADAPTERS {
    const MJD_ADAPTER *Rows;
    UINT32             Count;
    UINT32             Calls;
} MJD_TEST_ADAPTERS;

/* 选适配器：先按类型排除间接显示设备（IndirectDisplayDevice 为 1）与不能渲染的适配器
 * （RenderSupported 为 0），再按 MJPEG 读数选。luid 指向的适配器是客户的选择，按原样使用（类型不符
 * 时只写一行原因，不改选）；luid 为空时按序号取第一个报 4:2:0 且收 NV12 的。都不满足时返回
 * MF_E_INVALIDMEDIATYPE。成功时 *index 是选中的一行的下标。每一条拒绝都写一行原因：类型被排除的
 * 写 not-render（同一原因只第一次写），类型查询失败的写 type-unknown（仍是候选）。 */
HRESULT MjsPickAdapter(const MJD_ADAPTER *adapters, UINT32 count, const LUID *luid, UINT32 *index);

/* 打开行与重开行括号里的内容：`luid=<高>-<低>, render`；类型查询失败时写
 * `luid=<高>-<低>, type unknown`。日志行与单测共用这一个写法。 */
void MjsAdapterText(UINT32 luidHigh, UINT32 luidLow, int typeOk, char *out, size_t cap);

/* 重开自建设备失败的两类（表与理由见 design.md 的"设备丢失"一节）。 */
#define MJD_REOPEN_WAIT   1   /* 设备还没有回来：这一帧丢弃，停止要输入，隔 1 秒由定时器再试 */
#define MJD_REOPEN_OUTPUT 2   /* 设备回来了，不再给出当前输出：发一次 MEError，停止要输入 */

/* 一次重开失败在哪一步：原因行写出这一步的名字（select、open、caps、pool）。 */
#define MJD_STEP_SELECT 0
#define MJD_STEP_OPEN   1
#define MJD_STEP_CAPS   2
#define MJD_STEP_POOL   3

/* 那一步的名字，写进原因行。 */
const char *MjsStepName(int step);

/* 重开失败之后按哪一类处理（纯函数，单测逐行核对）。step 是失败的一步，hr 是那一步的 HRESULT，
 * adapters 与 count 是这一轮选适配器的读数（只有 MJD_STEP_SELECT 用得到）：
 * - 选适配器一步：至少一个没有按类型排除的适配器建出了设备并读到了能力，却没有一个报 MJPEG 4:2:0
 *   且收 NV12 时是 MJD_REOPEN_OUTPUT（设备回来了，配置变了）；其余（没有候选、候选都建不出设备）是
 *   MJD_REOPEN_WAIT。
 * - 读能力一步：失败码按 MjdLostKind 判为设备丢失时是 MJD_REOPEN_WAIT，其余是 MJD_REOPEN_OUTPUT。
 * - 建设备（open）与建池（pool）两步是 MJD_REOPEN_WAIT：池建不回来也算设备还没有回来（自建设备由
 *   本 MFT 持有，重启刚结束时的分配失败可能是暂时的）。 */
int MjsReopenKind(const MJD_ADAPTER *adapters, UINT32 count, int step, HRESULT hr);

/* 自建设备：读 attrs 的 MFT_ENUM_ADAPTER_LUID（没有这一项时按 DXGI 次序找）；先逐个适配器建一个
 * 带 D3D11_CREATE_DEVICE_VIDEO_SUPPORT 的设备读出能力，用 MjsPickAdapter 选出一个，再在那个适配器上
 * 建带 IMFDXGIDeviceManager 的设备并交给 MjdOpen 与 MjdCaps。此后与有设备管理器的路径共用本引擎：
 * 设备管理器由本模块持有，MjdClose 时随设备一起放掉。
 * 选不到或无法创建时返回 MF_E_INVALIDMEDIATYPE：下游据此选系统自带的软件解码器。 */
HRESULT MjsOpenOwnDevice(MJD *d, IMFAttributes *attrs, UINT32 width, UINT32 height);

/* 设备丢失之后重开自建设备：先关掉旧设备（MjdClose），再按 MjsOpenOwnDevice 的次序在 width×height
 * 上重新选适配器、读能力并打开。与 MjsOpenOwnDevice 的两处不同：一是不复用旧设备，二是客户写了
 * MFT_ENUM_ADAPTER_LUID 而重启之后那个 LUID 已经不在了（设备重启之后 LUID 会变）时，退回按 DXGI
 * 次序取第一个报 MJPEG 4:2:0 profile 且收 NV12 的适配器，并写一行原因。成功时引擎保持打开、
 * OwnDevice 与 OwnAdapter 记着这一份是自建的；失败时引擎是关着的，OwnDevice 仍为 1（下一次再试）。
 * kind 非空时写失败属于哪一类（MjsReopenKind）：选适配器与建设备两步在这一层给出，其余为 0。
 * 失败时失败的一步写回引擎的 ReopenStep（select 或 open）：MjdReopenOwnDevice 的原因行按它写出
 * `step=<select|open|caps|pool>`，因此选适配器一步失败时报的是 select，不是外层的建设备。 */
HRESULT MjsReopenOwnDevice(MJD *d, IMFAttributes *attrs, UINT32 width, UINT32 height, int *kind);

/* 把一帧已映射的像素拷进 MFCreate2DMediaBuffer 建的系统内存缓冲，装进新样本交给调用方。
 * sourcePitch 是源面的行距（D3D11 映射的 RowPitch，可以大于 geom->Stride）。NV12 拷亮度 h2 行与
 * 色度 h2/2 行，YUY2 拷 h2 行；每行拷 geom->Stride 字节（NV12 的色度行也是 w2 字节）。目标面用
 * 自己的行距（IMF2DBuffer::Lock2D 给出），不拷源行距里多出的部分。这个函数不含 D3D 调用，
 * 单测用模拟的映射数据直接核对逐行拷贝。 */
HRESULT MjsCopyRowsToSample(const uint8_t *source, UINT32 sourcePitch, const MJT_GEOM *geom,
                            DXGI_FORMAT format, IMFSample **out);

/* 一帧解完之后的系统内存输出：把池里的槽（slot）拷进一份暂存纹理（D3D11_USAGE_STAGING、
 * CPU_ACCESS_READ，按尺寸与格式复用），Map 之后由 MjsCopyRowsToSample 逐行拷进系统内存样本。
 * 调用方随后当场归还该槽的池样本（不经下游回收）。失败时写一行原因（尺寸、格式或 HRESULT）。 */
HRESULT MjsCopyToSystem(MJD *d, UINT32 slot, const MJT_GEOM *geom, DXGI_FORMAT format, IMFSample **out);

/* ---- 单测注入（mjpgtest_dev.h） --------------------------------------------------------------- */

/* 把解码调用面换成模拟实现；calls 为空时恢复真实的 D3D11 调用。 */
void MjdSetTestCalls(MJD *d, const MJD_CALLS *calls, void *context);

/* 把建解码器换成模拟工厂；factory 为空时恢复 ID3D11VideoDevice::CreateVideoDecoder。 */
void MjdSetTestFactory(MJD *d, const MJD_DECODER_FACTORY *factory, void *context);

/* 把设备更换与能力读数换成模拟设备；test 为空时回到设备管理器与真实视频设备。 */
void MjdSetTestDevice(MJD *d, const MJD_TEST_DEVICE *test, void *context);

/* 建一个没有纹理的池：槽位簿记、输出格式、跟踪样本的分配器与槽状态（与真实的池同一段），每槽一块
 * MFCreateMemoryBuffer 建的内存缓冲代替纹理层，onRelease 是客户端通知（可为 NULL）。解码走模拟
 * 接口时用；交出的样本与真实的池一样新建、装跟踪，按真实的回调归还。设备更换（模拟设备）后
 * MjdTestDevice 按同样的份数重建这个池。 */
HRESULT MjdTestPool(MJD *d, UINT32 slots, DXGI_FORMAT fmt, IMFAsyncCallback *onRelease);

/* 把自建设备的系统内存拷贝（MjsCopyToSystem）换成模拟实现：没有纹理时也能走完自建设备一路的交付，
 * 并能让拷贝按给定的 HRESULT 失败；copy 为空时恢复真实的逐行拷贝。 */
void MjdSetTestSystemCopy(MJD *d, MJD_SYSTEM_COPY copy, void *context);

/* 让测试池的建立按 hr 失败（hr 为 S_OK 时恢复正常）：没有纹理时池建不回来只能靠注入，用它核对重开
 * 设备之后池建立失败一路的状态复位。 */
void MjdSetTestPoolResult(MJD *d, HRESULT hr);

/* 装了模拟设备时，重开整段走真实的路径（on 非 0 时打开）：选适配器、建设备与读能力都调真实的
 * MjsReopenOwnDevice 与 MjdOpen/MjdCaps，解码调用面与设备更换的模拟不变。用它让单测走到真实的重开
 * 路径。电脑上的硬件适配器都建得出设备但都不报 MJPEG 解码 profile，真实重开因此失败在选适配器一步，
 * 按分类属于"设备回来了，不再给出当前输出"。同时装了选适配器的行级注入（MjdSetTestAdapters）时，
 * 选中之后的打开与读能力回到模拟设备（没有真实的适配器可建）。 */
void MjdSetTestRealReopen(MJD *d, int on);

/* 装上（test 非空）或清掉（为空）选适配器的行级注入：装上之后 mjs_open_own_device 不再枚举 DXGI、
 * 不查适配器类型位、不逐个适配器建设备，直接用注入的读数表判定与分类，选中的一行在模拟设备上打开。
 * 用它让单测在真实的重开路径上走到"没有候选""候选建不出设备"与"适配器带着新的 LUID 回来"三条路
 * （真实的重开路径只在有 MJPEG 解码 profile 的机器上成功）。 */
void MjdSetTestAdapters(MJD *d, MJD_TEST_ADAPTERS *test);

#endif /* MJPGDEV_H */
