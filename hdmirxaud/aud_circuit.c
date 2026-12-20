// aud_circuit.c：录音电路——ACX 电路、主机与桥两个引脚、插孔与格式表。
// 文档：HRX-CAP-AUD-EP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 结构参照 ACX 样例 AudioCodec 的 CaptureCircuit.cpp（Samples\Common）：静态电路在
// PrepareHardware 建立并经 AcxDeviceAddCircuit 加入设备（设备进入 D0 后端点可见）；
// ReleaseHardware 调用 AcxDeviceRemoveCircuit，由 ACX 移除并删除电路，驱动无需再调用
// WdfObjectDelete（acx-circuits.md）；重复启动时先移除旧电路再重建。样例在 EvtDeviceAdd
// 建立电路、在 PrepareHardware 仅执行加入；本驱动在 PrepareHardware 建立电路，使移除（即删除）
// 之后的再次启动仍有新电路可加入。
//
// 电路拓扑与样例一致：主机引脚（Source / Sink / KSCATEGORY_AUDIO，音频引擎在此建流）→ 音量元素
// （AcxVolumeCreate 建立的 ACXVOLUME，经 AcxCircuitAddElements 加入电路）→ 桥引脚（Sink / None /
// KSNODETYPE_DIGITAL_AUDIO_INTERFACE，物理连接器一侧），插孔挂在桥引脚上。当电路中没有元素时，
// ACX 无法在请求 sink 引脚与设备桥引脚之间建立默认连接路径（acx-summary-of-objects.md），
// 音频端点生成器（AudioEndpointBuilder，监视 KSCATEGORY_AUDIO 接口并要求桥引脚到主机引脚存在路径，
// audio-endpoint-builder-algorithm.md）不会生成任何端点（开发板实测：无元素时连未插入状态的端点
// 也不会生成）。因此，电路保留立体声音量元素以打通主机引脚到桥引脚的路径。
//
// 桥引脚类别取 KSNODETYPE_DIGITAL_AUDIO_INTERFACE（aud_calc.h 的 AUD_BRIDGE_PIN_CATEGORY_INIT，
// 对应 ksmedia.h 的 DEFINE_USB_TERMINAL_GUID(0x0602)）：当桥引脚使用 KSNODETYPE_MICROPHONE 时，
// AudioEndpointBuilder 将端点形态映射为 Microphone，并按 ks.inf 的 MediaCategories 将端点类型描述
// （PKEY_Device_DeviceDesc）设为 "Microphone"（开发板实测），还会赋予麦克风级别的默认录音设备排名；
// 当使用 KSNODETYPE_HDMI_INTERFACE 时，该类别面向数字音频显示输出接收端（DigitalAudioDisplayDevice），
// 且 ks.inf 的 MediaCategories 未登记其名称。因此，采用 USB 音频外部终端 0x0602 对应的
// KSNODETYPE_DIGITAL_AUDIO_INTERFACE，系统将其形态映射为 UnknownDigitalPassthrough（默认排名权重为 0，
// 不会抢占外接耳机或麦克风），ks.inf 登记的类型描述为 "Digital Audio Interface"。
//
// 电路类别保持 ACX 缺省行为（仅调用 AcxCircuitInitSetCircuitType(AcxCircuitTypeCapture)，不调用
// AcxCircuitInitAssignCategories，与 CaptureCircuit.cpp 一致）：Acx01000.sys 对含 AcxPinTypeSink 引脚的
// 电路自动注册六个设备接口（内部电路接口、KSCATEGORY_AUDIO、RENDER、CAPTURE、REALTIME、TOPOLOGY），
// 且要求类别数组首项为未公开的内部 GUID {2c6bb644-e1ae-47f8-9a2b-1d1fa750f2fa}，否则
// AcxDeviceAddCircuit 返回 STATUS_INVALID_DEVICE_STATE。AudioEndpointBuilder 仅监视 KSCATEGORY_AUDIO
// 并按引脚数据流方向生成录音端点，不会生成播放端点。
//
// 桥引脚另设名称 GUID（aud_calc.h 的 AUD_BRIDGE_PIN_NAME_INIT，样例 CaptureCircuit.cpp 的
// pinCfg.Name = MicCustomName 同一做法）：INF 在设备软件键的 MediaCategories 下为它登记名称
// "HDMI Input"，KSPROPERTY_PIN_NAME 先按名称 GUID 查找（friendly-names-for-audio-endpoint-devices.md）。
// 电路名（设备接口的引用串）取 aud_calc.h 的 AUD_CIRCUIT_NAME_ASCII。
//
// 与样例的不同之处：
//   - 格式表含三种：PCM 2 声道 16 位 48000、44100、32000 Hz（aud_calc.h 的 AUD_FORMAT_RATES_INIT，
//     48000 在首位并作缺省格式），全部加入主机引脚的 raw 模式表。与样例相同只登记 raw 一个模式：
//     ACX 在建引脚时自动建立 raw 模式表并代为应答模式、格式、缺省格式与数据交集的查询
//     （acx-data-formats.md），驱动至少支持 raw 或 default 之一即可（audio-signal-processing-modes.md），
//     样例的建流回调也只接受 raw 模式。
//   - 插孔存在状态恒报告已连接（*IsConnected = TRUE）：当插孔随输入音频有效位报告未连接时，
//     AudioEndpointBuilder 将端点置为 DEVICE_STATE_UNPLUGGED（mmdeviceapi.h），系统音频引擎随即
//     以 AUDCLNT_E_DEVICE_INVALIDATED（Audioclient.idl）作废并关闭正在运行的录音流。因此，设备
//     运行期间检索回调（EVT_ACX_JACK_RETRIEVE_PRESENCE_STATE，PASSIVE_LEVEL）恒返回已连接，
//     无有效音频输入时由实时流的静音时钟持续向录音流提供零样本（与 USB 音频类 HDMI 采集设备一致）。
//   - 插孔类型：ACX 与 KS 的连接类型枚举均无 HDMI 值（acxpin.h 的 ACX_JACK_CONNECTION_TYPE 与
//     ksmedia.h 的 EPcxConnectionType 同表），HDMI 以 GeoLocation = AcxGeoLocHDMI 表达，
//     ConnectionType 取数字接口 AcxConnTypeOtherDigital。
//   - 格式列表跟随输入（AudCircuitFollowInput）：设备启动时三种、缺省 48000；收到 Valid = 1、采样率 X
//     的状态后只留 X、缺省为 X，让端点生成器按信号源的采样率换缺省格式（dynamic-format-change.md
//     的末段）；Valid = 0 时不动。主机引脚的 EvtAcxPinSetDataFormat 只接受当前列表里的格式。
// GUID 常量在本文件定义（桥引脚类别由 aud_calc.h 的 AUD_BRIDGE_PIN_CATEGORY_INIT 统一给出；工程不含
// initguid.h，与 aud_i2s.c 对 pl330dma 接口 GUID 的做法相同）。

#include "aud.h"

// =====================================================================================================================
// KSDATAFORMAT 与波形的结构镜像（共享头的 ks.h / mmreg.h / ksmedia.h 面向用户态，内核 C
// 模式无法直接包含；这里的布局与 SDK 逐字节一致——WAVEFORMATEX 18 字节紧排，WAVEFORMATEXTENSIBLE
// 在 18 字节处接有效位、20 字节处接声道掩码、24 字节处接 SubFormat，整块 40 字节，接在 64 字节
// 的 KSDATAFORMAT 之后共 104 字节；ACX 按内存将其解析为 KSDATAFORMAT，格式大小与各字段的偏移
// 必须一致）。mmreg.h 全文置于 pshpack1 之内，两个波形结构均须在定义处紧排；仅在外层结构紧排不会
// 改变已定义的内层布局。下面的 C_ASSERT 按 SDK 的大小与偏移逐项核对（18、40、偏移 18/20/24、64、104）。
// =====================================================================================================================

// 与 ks.h 的 KSDATAFORMAT 同布局：16 字节头（大小、标志、样本字节数、保留）+ 三个 GUID
typedef struct {
    ULONG FormatSize;
    ULONG Flags;
    ULONG SampleSize;
    ULONG Reserved;
    GUID  MajorFormat;
    GUID  SubFormat;
    GUID  Specifier;
} AUD_KS_DATAFORMAT;

#include <pshpack1.h>
// 与 mmreg.h 的 WAVEFORMATEX 同布局（18 字节；内核头没有 WORD/DWORD，用同宽的 USHORT/ULONG）
typedef struct {
    USHORT wFormatTag;
    USHORT nChannels;
    ULONG  nSamplesPerSec;
    ULONG  nAvgBytesPerSec;
    USHORT nBlockAlign;
    USHORT wBitsPerSample;
    USHORT cbSize;
} AUD_WAVEFORMATEX;

// 与 mmreg.h 的 WAVEFORMATEXTENSIBLE 同布局（40 字节：格式 18 + 有效位 2 + 掩码 4 + SubFormat 16）
typedef struct {
    AUD_WAVEFORMATEX Format;
    union {
        USHORT wValidBitsPerSample;
        USHORT wSamplesPerBlock;
        USHORT wReserved;
    } Samples;
    ULONG dwChannelMask;
    GUID  SubFormat;
} AUD_WAVEFORMATEXTENSIBLE;

// 与 ksmedia.h 的 KSDATAFORMAT_WAVEFORMATEXTENSIBLE 同布局（64 + 40 = 104 字节）
typedef struct {
    AUD_KS_DATAFORMAT        DataFormat;
    AUD_WAVEFORMATEXTENSIBLE WaveFormatExtensible;
} AUD_KS_WAVE_FORMAT;
#include <poppack.h>

C_ASSERT(sizeof(AUD_KS_DATAFORMAT) == 64);
C_ASSERT(sizeof(AUD_WAVEFORMATEX) == 18);
C_ASSERT(sizeof(AUD_WAVEFORMATEXTENSIBLE) == 40);
C_ASSERT(FIELD_OFFSET(AUD_WAVEFORMATEXTENSIBLE, Samples) == 18);
C_ASSERT(FIELD_OFFSET(AUD_WAVEFORMATEXTENSIBLE, dwChannelMask) == 20);
C_ASSERT(FIELD_OFFSET(AUD_WAVEFORMATEXTENSIBLE, SubFormat) == 24);
C_ASSERT(FIELD_OFFSET(AUD_KS_WAVE_FORMAT, WaveFormatExtensible) == 64);
C_ASSERT(sizeof(AUD_KS_WAVE_FORMAT) == 104);

// WAVE_FORMAT_EXTENSIBLE（mmreg.h 的 0xFFFE）与立体声的声道掩码（ksmedia.h 的
// KSAUDIO_SPEAKER_STEREO = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT = 0x1 | 0x2）
#define AUD_WAVE_FORMAT_EXTENSIBLE 0xFFFEu
#define AUD_CIRCUIT_SPEAKER_STEREO 0x00000003ul

// 音量元素（照样例 CaptureCircuit.cpp 的 Private.h）：电平单位 0x10000 = 1 dB，范围 0～-96 dB、
// 步进 0x8000（0.5 dB），初始电平取范围内的中点对齐到步进；声道数与端点相同（立体声），
// 全声道号取 0xFFFFFFFF（样例的 ALL_CHANNELS_ID = UINT32_MAX，KS 属性用它表示全部声道）
#define AUD_VOLUME_LEVEL_MAXIMUM  ((LONG)0x00000000)
#define AUD_VOLUME_LEVEL_MINIMUM  ((LONG)-96 * 0x10000)
#define AUD_VOLUME_STEPPING       0x8000ul
#define AUD_VOLUME_ALL_CHANNELS   0xFFFFFFFFul
#define AUD_CIRCUIT_MAX_CHANNELS  2u

// 引脚与音量元素的上下文：引脚上下文指向设备上下文，音量元素存两个声道的当前电平
typedef struct _AUD_PIN_CONTEXT {
    PAUD_DEVICE_CONTEXT DevCtx;
} AUD_PIN_CONTEXT, *PAUD_PIN_CONTEXT;
typedef struct _AUD_VOLUME_CONTEXT {
    LONG VolumeLevel[AUD_CIRCUIT_MAX_CHANNELS];
} AUD_VOLUME_CONTEXT, *PAUD_VOLUME_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(AUD_PIN_CONTEXT, AudGetPinContext)
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(AUD_VOLUME_CONTEXT, AudGetVolumeContext)

// 电路的上下文：三种 PCM 的格式对象与主机引脚 raw 列表的现状。格式对象以电路为父对象，从列表删去后
// 仍留着，采样率变回时原样加回（AudCircuitFollowInput）。List 是本驱动对列表做过的改动的记录：列表只由
// 本驱动改（ACX 只读它应答查询），记录即现状；EvtAcxPinSetDataFormat 按它核对格式。List 在 ListLock 内
// 读写，锁只护这两个字，不在持锁时调 ACX（ACX 在结束迭代时可能同步回调本驱动）。
typedef struct _AUD_CIRCUIT_CONTEXT {
    ACXDATAFORMAT   Formats[AUD_FORMAT_RATE_COUNT];  // 次序同 AUD_FORMAT_RATES_INIT
    KSPIN_LOCK      ListLock;
    AUD_FORMAT_LIST List;                            // 列表里有哪几个采样率与缺省格式
} AUD_CIRCUIT_CONTEXT, *PAUD_CIRCUIT_CONTEXT;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(AUD_CIRCUIT_CONTEXT, AudGetCircuitContext)

// 电路的组件 ID（厂商自定义的电路实例标识，AudioCodec 样例的 CODEC_CAPTURE_COMPONENT_GUID
// 同一位置；本驱动自取一个值）
static const GUID AudCircuitComponentGuid =
    { 0x7B1D3E52, 0x8A04, 0x4B7C, { 0x9D, 0x63, 0x2E, 0xF1, 0xA5, 0xC8, 0x04, 0xB9 } };

// 引脚类别与数据格式的 GUID（值取自 ksmedia.h 的 STATIC_ 宏；桥引脚类别由 aud_calc.h 统一定义）
static const GUID AudGuidKsCategoryAudio =
    { 0x6994AD04, 0x93EF, 0x11D0, { 0xA3, 0xCC, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };  // KSCATEGORY_AUDIO
static const GUID AudGuidBridgePinCategory =
    AUD_BRIDGE_PIN_CATEGORY_INIT;                                                          // KSNODETYPE_DIGITAL_AUDIO_INTERFACE
C_ASSERT(sizeof(AudGuidBridgePinCategory) == 16);
static const GUID AudGuidBridgePinName =
    AUD_BRIDGE_PIN_NAME_INIT;                                                              // 桥引脚的名称 GUID（INF 登记 "HDMI Input"）
static const GUID AudGuidTypeAudio =
    { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };  // KSDATAFORMAT_TYPE_AUDIO
static const GUID AudGuidSubtypePcm =
    { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };  // KSDATAFORMAT_SUBTYPE_PCM
static const GUID AudGuidSpecifierWaveformatex =
    { 0x05589F81, 0xC356, 0x11CE, { 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A } };  // KSDATAFORMAT_SPECIFIER_WAVEFORMATEX

// 电路与接口的引用名（必须与 rk3588hdmirxaud.inf 的 %KSNAME_HdmiIn% 一致，AudioCodec 样例的
// captureCircuitName 与 KSNAME_Microphone 同一约定；取值见 aud_calc.h 的 AUD_CIRCUIT_NAME_ASCII）
#define AUD_WIDEN2(x) L##x
#define AUD_WIDEN(x)  AUD_WIDEN2(x)
DECLARE_CONST_UNICODE_STRING(AudCircuitName, AUD_WIDEN(AUD_CIRCUIT_NAME_ASCII));

// 格式表（三种，首项 48000 为缺省）；端点适配器名由 INF 的 FriendlyName 给（ROCK 5T HDMI Input）
static const ULONG AudCircuitRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;

// 电路的建流回调（AcxCircuitInitAssignAcxCreateStreamCallback 登记的那个）：转发给
// aud_stream.c 的 AudStreamCreate（流的建立、包与 DMA 缓冲都在那一侧；信号处理模式写进建流日志）。
static NTSTATUS AudStreamCreateForward(WDFDEVICE Device, ACXCIRCUIT Circuit, ACXPIN Pin,
                                       PACXSTREAM_INIT StreamInit, ACXDATAFORMAT StreamFormat,
                                       const GUID *SignalProcessingMode, ACXOBJECTBAG VarArguments)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(VarArguments);
    return AudStreamCreate(Device, Circuit, Pin, StreamInit, StreamFormat, SignalProcessingMode);
}

// =====================================================================================================================
// 回调（引脚与插孔）
// =====================================================================================================================

// 列表现状写成一行文字（日志用）："48000/44100/32000 Hz, default 48000 Hz"；空列表写 "no rate"。
static VOID AudCircuitListText(const AUD_FORMAT_LIST *L, PCHAR Buf, size_t Bytes)
{
    NTSTRSAFE_PSTR p = Buf;
    size_t         left = Bytes;
    BOOLEAN        first = TRUE;
    ULONG          i;

    Buf[0] = '\0';
    for (i = 0; i < AUD_FORMAT_RATE_COUNT; i++) {
        if (((L->Mask >> i) & 1u) != 0u) {
            (VOID)RtlStringCbPrintfExA(p, left, &p, &left, 0, "%s%u", first ? "" : "/", AudCircuitRates[i]);
            first = FALSE;
        }
    }
    (VOID)RtlStringCbPrintfExA(p, left, &p, &left, 0, "%s Hz, default %u Hz", first ? "no rate" : "",
                               L->DefaultRate);
}

// 主机引脚的格式变化（引擎在动态格式变化后设置设备/混合格式）。只接受当前列表里的格式：PCM 2 声道
// 16 位、采样率在列表里（格式列表跟随输入后只有一种，见 AudCircuitFollowInput）；通过后接受（返回
// 成功，ACX 记下新的混合格式），否则拒绝并写出字段、取值与当前列表（不在格式表内与不在当前列表内
// 是两个原因，各自只写第一次）。
static NTSTATUS AudEvtPinSetDataFormat(ACXPIN Pin, ACXDATAFORMAT DataFormat)
{
    PAUD_CIRCUIT_CONTEXT cctx;
    AUD_FORMAT_LIST      list;
    CHAR                 text[64];
    ULONG                fs;
    ULONG                bits;
    ULONG                channels;
    KIRQL                old;

    PAGED_CODE();
    cctx = AudGetCircuitContext(AcxPinGetCircuit(Pin));
    fs = AcxDataFormatGetSampleRate(DataFormat);
    bits = AcxDataFormatGetBitsPerSample(DataFormat);
    channels = AcxDataFormatGetChannelsCount(DataFormat);
    if (!AudCalcFormatSupported(fs, bits, channels)) {
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: pin format refuse",
                         "endpoint: pin data format %u Hz, %u bit, %u channels is not in the table"
                         " (PCM 2ch 16-bit, 48000/44100/32000) -> STATUS_NOT_SUPPORTED", fs, bits, channels);
        return STATUS_NOT_SUPPORTED;
    }
    KeAcquireSpinLock(&cctx->ListLock, &old);
    list = cctx->List;
    KeReleaseSpinLock(&cctx->ListLock, old);
    if (!AudCalcFormatInList(list.Mask, fs, bits, channels)) {
        AudCircuitListText(&list, text, sizeof(text));
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: pin format not listed",
                         "endpoint: pin data format %u Hz, %u bit, %u channels is not in the current list"
                         " (list mask 0x%X: %s; the list follows the input) -> STATUS_NOT_SUPPORTED",
                         fs, bits, channels, list.Mask, text);
        return STATUS_NOT_SUPPORTED;
    }
    AudLogLine(AUD_LOG_INFO, "endpoint: pin data format set: %u Hz, %u bit, %u channels", fs, bits, channels);
    return STATUS_SUCCESS;
}

// 插孔的存在状态检索（ACX 在建立端点或查询 KSPROPERTY_JACK_DESCRIPTION 时于 PASSIVE_LEVEL 调用；
// 返回 STATUS_SUCCESS）：当插孔报告未连接时，AudioEndpointBuilder 将端点置为 DEVICE_STATE_UNPLUGGED，
// 系统音频引擎随即作废正在运行的录音流。因此，设备运行期间恒返回 TRUE，无有效信号时由静音时钟输出零样本。
static NTSTATUS AudEvtJackRetrievePresence(ACXJACK Jack, PBOOLEAN IsConnected)
{
    PAGED_CODE();
    UNREFERENCED_PARAMETER(Jack);
    *IsConnected = AudCalcJackConnected() ? TRUE : FALSE;
    return STATUS_SUCCESS;
}

// 音量电平的设置（KSPROPERTY_AUDIO_VOLUMELEVEL 的写，PASSIVE）：存进元素上下文；
// 全声道号（0xFFFFFFFF）写全部声道，单个声道按号存（元素建时 ChannelsCount = 2），
// 0 与 1 之外的声道号拒绝并写出取值（同一原因只写第一次）。
static NTSTATUS AudEvtVolumeAssignLevel(ACXVOLUME Volume, ULONG Channel, LONG VolumeLevel)
{
    PAUD_VOLUME_CONTEXT ctx;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Volume);
    ctx = AudGetVolumeContext(Volume);
    if (Channel == AUD_VOLUME_ALL_CHANNELS) {
        ctx->VolumeLevel[0] = VolumeLevel;
        ctx->VolumeLevel[1] = VolumeLevel;
        AudLogLine(AUD_LOG_INFO, "endpoint: volume level set: all channels, %ld dB (%ld units of 0x10000)",
                   VolumeLevel / 0x10000, VolumeLevel);
    } else if (Channel < AUD_CIRCUIT_MAX_CHANNELS) {
        ctx->VolumeLevel[Channel] = VolumeLevel;
        AudLogLine(AUD_LOG_INFO, "endpoint: volume level set: channel %lu, %ld dB (%ld units of 0x10000)",
                   Channel, VolumeLevel / 0x10000, VolumeLevel);
    } else {
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: volume channel refuse",
                         "endpoint: volume assign level for channel %lu is out of the element's %u channels"
                         " -> STATUS_INVALID_PARAMETER", Channel, AUD_CIRCUIT_MAX_CHANNELS);
        return STATUS_INVALID_PARAMETER;
    }
    return STATUS_SUCCESS;
}

// 音量电平的读取（KSPROPERTY_AUDIO_VOLUMELEVEL 的读，PASSIVE）：回元素上下文存的电平；
// 全声道号回声道 0 的电平（照样例），0 与 1 之外的声道号拒绝并写出取值。
static NTSTATUS AudEvtVolumeRetrieveLevel(ACXVOLUME Volume, ULONG Channel, PLONG VolumeLevel)
{
    PAUD_VOLUME_CONTEXT ctx;

    PAGED_CODE();
    UNREFERENCED_PARAMETER(Volume);
    ctx = AudGetVolumeContext(Volume);
    if (Channel == AUD_VOLUME_ALL_CHANNELS) {
        *VolumeLevel = ctx->VolumeLevel[0];
    } else if (Channel < AUD_CIRCUIT_MAX_CHANNELS) {
        *VolumeLevel = ctx->VolumeLevel[Channel];
    } else {
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: volume channel refuse",
                         "endpoint: volume retrieve level for channel %lu is out of the element's %u channels"
                         " -> STATUS_INVALID_PARAMETER", Channel, AUD_CIRCUIT_MAX_CHANNELS);
        return STATUS_INVALID_PARAMETER;
    }
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 电路的建立与移除
// =====================================================================================================================

// 填一个 PCM 2 声道 16 位的 KSDATAFORMAT_WAVEFORMATEXTENSIBLE（写法照样例 Inc\AudioFormats.h
// 的 Pcm48000c2；结构与 GUID 用本文件的镜像与常量）
static VOID AudFillPcmFormat(ULONG Fs, AUD_KS_WAVE_FORMAT *F)
{
    RtlZeroMemory(F, sizeof(*F));
    F->DataFormat.FormatSize = sizeof(AUD_KS_WAVE_FORMAT);
    F->DataFormat.MajorFormat = AudGuidTypeAudio;
    F->DataFormat.SubFormat = AudGuidSubtypePcm;
    F->DataFormat.Specifier = AudGuidSpecifierWaveformatex;
    F->WaveFormatExtensible.Format.wFormatTag = (USHORT)AUD_WAVE_FORMAT_EXTENSIBLE;
    F->WaveFormatExtensible.Format.nChannels = 2;
    F->WaveFormatExtensible.Format.nSamplesPerSec = Fs;
    F->WaveFormatExtensible.Format.nAvgBytesPerSec = Fs * 4u;
    F->WaveFormatExtensible.Format.nBlockAlign = 4;
    F->WaveFormatExtensible.Format.wBitsPerSample = 16;
    F->WaveFormatExtensible.Format.cbSize = sizeof(AUD_WAVEFORMATEXTENSIBLE) - sizeof(AUD_WAVEFORMATEX);
    F->WaveFormatExtensible.Samples.wValidBitsPerSample = 16;
    F->WaveFormatExtensible.dwChannelMask = AUD_CIRCUIT_SPEAKER_STEREO;
    F->WaveFormatExtensible.SubFormat = AudGuidSubtypePcm;
}

// 建录音电路并加进设备。PASSIVE（PrepareHardware）。失败时清掉已建的 ACX 对象（引脚、插孔
// 与格式的父对象都是电路，删电路一并回收；circuitInit 由 AcxCircuitCreate 接管或这里释放）。
static NTSTATUS AudCircuitCreate(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx)
{
    WDF_OBJECT_ATTRIBUTES           attr;
    ACXCIRCUIT                      circuit = NULL;
    ACXPIN                          hostPin = NULL;
    ACXPIN                          bridgePin = NULL;
    ACXJACK                         jack = NULL;
    ACXELEMENT                      elements[1] = { 0 };
    PACXCIRCUIT_INIT                circuitInit = NULL;
    ACX_PIN_CONFIG                  pinCfg;
    ACX_PIN_CALLBACKS               pinCallbacks;
    ACX_JACK_CONFIG                 jackCfg;
    ACX_JACK_CALLBACKS              jackCallbacks;
    ACX_VOLUME_CALLBACKS            volumeCallbacks;
    ACX_VOLUME_CONFIG               volumeCfg;
    ACXDATAFORMATLIST               formatList;
    AUD_KS_WAVE_FORMAT              fmt[AUD_FORMAT_RATE_COUNT];
    ACXDATAFORMAT                   formats[AUD_FORMAT_RATE_COUNT] = { 0 };
    ACX_DATAFORMAT_CONFIG           formatCfg;
    ACXPIN                          pins[2];
    PAUD_CIRCUIT_CONTEXT            cctx;
    NTSTATUS                        st;
    ULONG                           i;

    // 电路：组件 ID、名字（与 INF 的引用串一致）、类型 Capture、建流回调
    circuitInit = AcxCircuitInitAllocate(Device);
    if (circuitInit == NULL) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxCircuitInitAllocate returned NULL -> device start fails");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    AcxCircuitInitSetComponentId(circuitInit, &AudCircuitComponentGuid);
    st = AcxCircuitInitAssignName(circuitInit, (PUNICODE_STRING)&AudCircuitName);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxCircuitInitAssignName failed (status 0x%08X) -> device start fails", st);
        AcxCircuitInitFree(circuitInit);
        return st;
    }
    AcxCircuitInitSetCircuitType(circuitInit, AcxCircuitTypeCapture);
    st = AcxCircuitInitAssignAcxCreateStreamCallback(circuitInit, AudStreamCreateForward);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the stream-create callback cannot be assigned (status 0x%08X)"
                   " -> device start fails", st);
        AcxCircuitInitFree(circuitInit);
        return st;
    }
    // 电路的上下文存三种格式对象与列表现状（格式列表跟随输入要用，见 AUD_CIRCUIT_CONTEXT）
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_CIRCUIT_CONTEXT);
    attr.ParentObject = Device;
    st = AcxCircuitCreate(Device, &attr, &circuitInit, &circuit);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxCircuitCreate failed (status 0x%08X) -> device start fails", st);
        AcxCircuitInitFree(circuitInit);
        return st;
    }
    cctx = AudGetCircuitContext(circuit);
    KeInitializeSpinLock(&cctx->ListLock);
    AudCalcFormatListInitial(&cctx->List);

    // 音量元素（样例 CaptureCircuit.cpp 的电路图：主机引脚 → Volume Node → 桥引脚）。端点生成器
    // 要求从桥引脚到主机引脚有路径，ACX 按加入次序把元素从请求 sink 引脚连到设备的桥引脚
    // （见文件头）；电平存元素上下文，上限 0 dB、下限 -96 dB、步进 0.5 dB，初始取中点
    ACX_VOLUME_CALLBACKS_INIT(&volumeCallbacks);
    volumeCallbacks.EvtAcxVolumeAssignLevel = AudEvtVolumeAssignLevel;
    volumeCallbacks.EvtAcxVolumeRetrieveLevel = AudEvtVolumeRetrieveLevel;
    ACX_VOLUME_CONFIG_INIT(&volumeCfg);
    volumeCfg.ChannelsCount = AUD_CIRCUIT_MAX_CHANNELS;
    volumeCfg.Minimum = AUD_VOLUME_LEVEL_MINIMUM;
    volumeCfg.Maximum = AUD_VOLUME_LEVEL_MAXIMUM;
    volumeCfg.SteppingDelta = AUD_VOLUME_STEPPING;
    volumeCfg.Callbacks = &volumeCallbacks;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_VOLUME_CONTEXT);
    attr.ParentObject = circuit;
    st = AcxVolumeCreate(circuit, &attr, &volumeCfg, (ACXVOLUME *)&elements[0]);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the volume element cannot be created (status 0x%08X) -> device start fails", st);
        goto fail;
    }
    AudGetVolumeContext(elements[0])->VolumeLevel[0] =
        (AUD_VOLUME_LEVEL_MAXIMUM + AUD_VOLUME_LEVEL_MINIMUM) / 2 / (LONG)AUD_VOLUME_STEPPING * (LONG)AUD_VOLUME_STEPPING;
    AudGetVolumeContext(elements[0])->VolumeLevel[1] =
        AudGetVolumeContext(elements[0])->VolumeLevel[0];
    st = AcxCircuitAddElements(circuit, elements, 1);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxCircuitAddElements failed (status 0x%08X) -> device start fails", st);
        goto fail;
    }

    // 主机引脚（引擎在这里建流）：Source / Sink / KSCATEGORY_AUDIO + 格式变化回调
    ACX_PIN_CALLBACKS_INIT(&pinCallbacks);
    pinCallbacks.EvtAcxPinSetDataFormat = AudEvtPinSetDataFormat;
    ACX_PIN_CONFIG_INIT(&pinCfg);
    pinCfg.Type = AcxPinTypeSource;
    pinCfg.Communication = AcxPinCommunicationSink;
    pinCfg.Category = &AudGuidKsCategoryAudio;
    pinCfg.PinCallbacks = &pinCallbacks;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_PIN_CONTEXT);
    attr.ParentObject = circuit;
    st = AcxPinCreate(circuit, &attr, &pinCfg, &hostPin);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the host pin cannot be created (status 0x%08X) -> device start fails", st);
        goto fail;
    }
    AudGetPinContext(hostPin)->DevCtx = Ctx;

    // 桥引脚（端点一侧）：Sink / None / KSNODETYPE_DIGITAL_AUDIO_INTERFACE，名称 GUID 指向 INF 登记的
    // "HDMI Input"（不设 EvtAcxPinRetrieveName，样例两种取名方式二选一）
    ACX_PIN_CALLBACKS_INIT(&pinCallbacks);
    ACX_PIN_CONFIG_INIT(&pinCfg);
    pinCfg.Type = AcxPinTypeSink;
    pinCfg.Communication = AcxPinCommunicationNone;
    pinCfg.Category = &AudGuidBridgePinCategory;
    pinCfg.Name = &AudGuidBridgePinName;
    pinCfg.PinCallbacks = &pinCallbacks;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, AUD_PIN_CONTEXT);
    attr.ParentObject = circuit;
    st = AcxPinCreate(circuit, &attr, &pinCfg, &bridgePin);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the bridge pin cannot be created (status 0x%08X) -> device start fails", st);
        goto fail;
    }
    AudGetPinContext(bridgePin)->DevCtx = Ctx;

    // 插孔：连接类型枚举无 HDMI 值，HDMI 以 GeoLocation = AcxGeoLocHDMI 表达（见文件头）；
    // 设备运行期间存在状态检索恒返回已连接，使录音端点保持 DEVICE_STATE_ACTIVE，拔线期间不关闭流
    ACX_JACK_CALLBACKS_INIT(&jackCallbacks);
    jackCallbacks.EvtAcxJackRetrievePresenceState = AudEvtJackRetrievePresence;
    ACX_JACK_CONFIG_INIT(&jackCfg);
    jackCfg.Flags = AcxJackConfigJackDetection;
    jackCfg.Callbacks = &jackCallbacks;
    jackCfg.Description.ChannelMapping = AUD_CIRCUIT_SPEAKER_STEREO;
    jackCfg.Description.Color = 0x00000000;
    jackCfg.Description.ConnectionType = AcxConnTypeOtherDigital;
    jackCfg.Description.GeoLocation = AcxGeoLocHDMI;
    jackCfg.Description.GenLocation = AcxGenLocPrimaryBox;
    jackCfg.Description.PortConnection = AcxPortConnJack;
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = bridgePin;
    st = AcxJackCreate(bridgePin, &attr, &jackCfg, &jack);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the jack cannot be created (status 0x%08X) -> device start fails", st);
        goto fail;
    }
    st = AcxPinAddJacks(bridgePin, &jack, 1);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the jack cannot be added to the bridge pin (status 0x%08X)"
                   " -> device start fails", st);
        goto fail;
    }

    // 格式表：三种 PCM 按 48000、44100、32000 的次序加进主机引脚的 raw 模式表，缺省 48000
    // （acx-data-formats.md：表由 ACX 代为应答格式查询与交集，表变化后 ACX 自动发格式变化事件）。
    // 三个格式对象另记进电路上下文：列表跟随输入删去的格式在采样率变回时原样加回
    formatList = AcxPinGetRawDataFormatList(hostPin);
    if (formatList == NULL) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the host pin has no raw data format list -> device start fails");
        st = STATUS_INSUFFICIENT_RESOURCES;
        goto fail;
    }
    for (i = 0; i < AUD_FORMAT_RATE_COUNT; i++) {
        WDF_OBJECT_ATTRIBUTES_INIT(&attr);
        attr.ParentObject = circuit;
        AudFillPcmFormat(AudCircuitRates[i], &fmt[i]);
        ACX_DATAFORMAT_CONFIG_INIT_KS(&formatCfg, &fmt[i]);
        st = AcxDataFormatCreate(Device, &attr, &formatCfg, &formats[i]);
        if (!NT_SUCCESS(st)) {
            AudLogLine(AUD_LOG_ERROR, "endpoint: the %u Hz data format cannot be created (status 0x%08X)"
                       " -> device start fails", AudCircuitRates[i], st);
            goto fail;
        }
        cctx->Formats[i] = formats[i];
        st = AcxDataFormatListAddDataFormat(formatList, formats[i]);
        if (!NT_SUCCESS(st)) {
            AudLogLine(AUD_LOG_ERROR, "endpoint: the %u Hz data format cannot be added to the list"
                       " (status 0x%08X) -> device start fails", AudCircuitRates[i], st);
            goto fail;
        }
    }
    st = AcxDataFormatListAssignDefaultDataFormat(formatList, formats[AUD_FORMAT_DEFAULT_RATE_INDEX]);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: the default data format cannot be assigned (status 0x%08X)"
                   " -> device start fails", st);
        goto fail;
    }

    // 引脚挂上电路，电路挂上设备（设备进 D0 后端点可见）
    pins[0] = hostPin;
    pins[1] = bridgePin;
    st = AcxCircuitAddPins(circuit, pins, 2);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxCircuitAddPins failed (status 0x%08X) -> device start fails", st);
        goto fail;
    }
    st = AcxDeviceAddCircuit(Device, circuit);
    if (!NT_SUCCESS(st)) {
        AudLogLine(AUD_LOG_ERROR, "endpoint: AcxDeviceAddCircuit failed (status 0x%08X) -> device start fails", st);
        goto fail;
    }

    Ctx->Circuit = circuit;
    Ctx->HostPin = hostPin;
    Ctx->CircuitAdded = TRUE;
    AudLogLine(AUD_LOG_INFO, "endpoint: circuit %ws added (raw mode formats PCM 2ch 16-bit at %u, %u and %u Hz"
               " in this order, default %u Hz, bridge pin KSNODETYPE_DIGITAL_AUDIO_INTERFACE named %s,"
               " volume element on the host-bridge path, jack always connected)",
               AudCircuitName.Buffer, AudCircuitRates[0], AudCircuitRates[1], AudCircuitRates[2],
               AudCircuitRates[AUD_FORMAT_DEFAULT_RATE_INDEX], AUD_BRIDGE_PIN_NAME_STRING);
    return STATUS_SUCCESS;

fail:
    // 引脚、插孔与格式都以电路为父对象，删电路一并回收
    WdfObjectDelete(circuit);
    return st;
}

// PrepareHardware：重复启动时先移除旧电路再重建（资源重评估会再进一次 PrepareHardware）。
NTSTATUS AudCircuitPrepareHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx)
{
    NTSTATUS st;

    PAGED_CODE();
    if (Ctx->Circuit != NULL) {
        AudCircuitReleaseHardware(Device, Ctx);
    }
    st = AudCircuitCreate(Device, Ctx);
    return st;
}

// ReleaseHardware：已加入设备的电路 AcxDeviceRemoveCircuit——ACX 移除并删除电路（引脚、插孔与
// 格式随之回收），本驱动不再 WdfObjectDelete，只清句柄（见文件头的 acx-circuits.md 原文）。
// 建成但没有加入设备的电路（AudCircuitCreate 只在加入成功后才记句柄，正常不出现）由本驱动删除。
// 移除失败时写出状态与电路；句柄同样清掉，电路随设备对象删除。可重复调用。
VOID AudCircuitReleaseHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx)
{
    NTSTATUS st;

    PAGED_CODE();
    if (Ctx->Circuit == NULL) {
        return;
    }
    if (Ctx->CircuitAdded) {
        st = AcxDeviceRemoveCircuit(Device, Ctx->Circuit);
        if (NT_SUCCESS(st)) {
            AudLogLine(AUD_LOG_INFO, "endpoint: circuit removed (release hardware)");
        } else {
            AudLogLine(AUD_LOG_ERROR, "endpoint: AcxDeviceRemoveCircuit failed (status 0x%08X, circuit %p);"
                       " the circuit stays with the device object until it is deleted", st, (PVOID)Ctx->Circuit);
        }
        Ctx->CircuitAdded = FALSE;
    } else {
        WdfObjectDelete(Ctx->Circuit);
    }
    Ctx->Circuit = NULL;
    Ctx->HostPin = NULL;
}

// =====================================================================================================================
// 格式列表跟随输入
// =====================================================================================================================

// 端点工作项每收到一条状态调用（PASSIVE）。依据：驱动要让端点生成器换缺省格式，须让旧格式的支持
// 查询失败（dynamic-format-change.md 的末段）；raw 列表由 ACX 代为应答格式查询，驱动在
// AcxDataFormatListBeginIteration 与 EndIteration 之间成组修改，结束迭代时才生效，列表变化后 ACX
// 自动发 KSEVENT_PINCAPS_FORMATCHANGE（acx-data-formats.md 的列表与迭代两段）。
// 1. 按 AudCalcFormatListTarget 判定：Valid = 0、采样率不在格式表内或列表已是"只有 X、缺省 X"时不动；
// 2. 迭代之间：X 不在列表时先加回（列表在提交前后都不为空），再删去其余采样率，最后指定缺省 X；
// 3. 结束迭代之前按各步的成败更新电路上下文里的记录：结束迭代时 ACX 可能同步回调
//    EvtAcxPinSetDataFormat，它按新记录核对；
// 4. 写一行结论：全部成功写 "format list follows the input"；有一步失败时那一步已写出 DDI、采样率与
//    状态，结论行写出想要的与实际的列表。
// 电路还没建成（状态先于电路到达）时直接返回：PrepareHardware 建成电路后再排一次工作项。
VOID AudCircuitFollowInput(PAUD_DEVICE_CONTEXT Ctx, ULONG Valid, ULONG SampleRate)
{
    ACXCIRCUIT                   circuit = Ctx->Circuit;
    ACXPIN                       hostPin = Ctx->HostPin;
    PAUD_CIRCUIT_CONTEXT         cctx;
    ACXDATAFORMATLIST            list;
    ACX_DATAFORMAT_LIST_ITERATOR it;
    AUD_FORMAT_LIST              cur;
    AUD_FORMAT_LIST              target;
    AUD_FORMAT_LIST              after;
    CHAR                         wasText[64];
    CHAR                         nowText[64];
    ULONG                        x;
    ULONG                        i;
    NTSTATUS                     st;
    KIRQL                        old;

    PAGED_CODE();
    if (circuit == NULL || hostPin == NULL) {
        return;
    }
    cctx = AudGetCircuitContext(circuit);
    KeAcquireSpinLock(&cctx->ListLock, &old);
    cur = cctx->List;
    KeReleaseSpinLock(&cctx->ListLock, old);
    if (AudCalcFormatListTarget(Valid, SampleRate, &cur, &target) == 0u) {
        if (Valid != 0u && AudCalcRateIndex(SampleRate) >= AUD_FORMAT_RATE_COUNT) {
            AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: format list rate",
                             "endpoint: format list: input fs %u Hz (valid %u) is not one of 48000/44100/32000;"
                             " the list is kept (mask 0x%X, default %u Hz)", SampleRate, Valid, cur.Mask,
                             cur.DefaultRate);
        }
        return;
    }
    list = AcxPinGetRawDataFormatList(hostPin);
    if (list == NULL) {
        AudLogRejectOnce(AUD_LOG_WARNING, "endpoint: format list missing",
                         "endpoint: format list: the host pin %p has no raw data format list; the list stays"
                         " (mask 0x%X, default %u Hz, input fs %u Hz)", (PVOID)hostPin, cur.Mask,
                         cur.DefaultRate, SampleRate);
        return;
    }
    x = AudCalcRateIndex(SampleRate);
    after = cur;
    ACX_DATAFORMAT_LIST_ITERATOR_INIT(&it);
    AcxDataFormatListBeginIteration(list, &it);
    if (((cur.Mask >> x) & 1u) == 0u) {
        st = AcxDataFormatListAddDataFormat(list, cctx->Formats[x]);
        if (NT_SUCCESS(st)) {
            after.Mask |= 1u << x;
        } else {
            AudLogLine(AUD_LOG_ERROR, "endpoint: format list: AcxDataFormatListAddDataFormat(%u Hz) failed"
                       " (status 0x%08X)", SampleRate, st);
        }
    }
    for (i = 0; i < AUD_FORMAT_RATE_COUNT; i++) {
        if (i == x || ((cur.Mask >> i) & 1u) == 0u) {
            continue;
        }
        st = AcxDataFormatListRemoveDataFormat(list, cctx->Formats[i]);
        if (NT_SUCCESS(st)) {
            after.Mask &= ~(1u << i);
        } else {
            AudLogLine(AUD_LOG_ERROR, "endpoint: format list: AcxDataFormatListRemoveDataFormat(%u Hz) failed"
                       " (status 0x%08X)", AudCircuitRates[i], st);
        }
    }
    st = AcxDataFormatListAssignDefaultDataFormat(list, cctx->Formats[x]);
    if (NT_SUCCESS(st)) {
        after.Mask |= 1u << x;                 // 缺省格式不在列表里时 ACX 一并加入（DDI 页）
        after.DefaultRate = SampleRate;
    } else {
        AudLogLine(AUD_LOG_ERROR, "endpoint: format list: AcxDataFormatListAssignDefaultDataFormat(%u Hz) failed"
                   " (status 0x%08X)", SampleRate, st);
    }
    KeAcquireSpinLock(&cctx->ListLock, &old);
    cctx->List = after;
    KeReleaseSpinLock(&cctx->ListLock, old);
    AcxDataFormatListEndIteration(list, &it);

    AudCircuitListText(&cur, wasText, sizeof(wasText));
    if (after.Mask == target.Mask && after.DefaultRate == target.DefaultRate) {
        AudLogLine(AUD_LOG_INFO, "endpoint: format list follows the input: %u Hz only (was %s)", SampleRate, wasText);
    } else {
        AudCircuitListText(&after, nowText, sizeof(nowText));
        AudLogLine(AUD_LOG_WARNING, "endpoint: format list: wanted %u Hz only, the list now holds %s (was %s)",
                   SampleRate, nowText, wasText);
    }
}
