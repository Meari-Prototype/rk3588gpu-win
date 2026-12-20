// wasrec.c：按端点名或 ID 进行 WASAPI 共享模式录音，转为 PCM16 WAV，并输出每秒电平与末行 STAT wasrec。
// STAT wasrec 的计数（零段、重复块、裁切、直流与左右相关）与录音路径共用同一个统计函数；无出处的阈值只记录，不设门槛。
// --selftest 用合成缓冲逐场景核对 STAT wasrec 的计数与 WAV 头，不打开录音设备。
// 文档：TST-HLP-SCRPT、HRX-CAP-AUD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdint.h>
#include <math.h>
#include <float.h>
#include <errno.h>
#include <io.h>
#include <fcntl.h>

// C 接口只声明这些常量，当前 SDK 的 uuid.lib 未提供定义；值逐项取自 SDK 的接口 UUID
// （um/mmdeviceapi.h 的 IID_IMMDeviceEnumerator、IID_IMMEndpoint，um/audioclient.h 的 IID_IAudioClient、IID_IAudioCaptureClient）。
DEFINE_GUID(IID_IMMEndpoint, 0x1be09788, 0x6894, 0x4089, 0x85, 0x86, 0x9a, 0x2a, 0x6c, 0x26, 0x5a, 0xc5);
DEFINE_GUID(IID_IMMDeviceEnumerator, 0xa95664d2, 0x9614, 0x4f35, 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6);
DEFINE_GUID(CLSID_MMDeviceEnumerator, 0xbcde0395, 0xe52f, 0x467c, 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e);
DEFINE_GUID(IID_IAudioClient, 0x1cb9ad4c, 0xdbfa, 0x4c32, 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2);
DEFINE_GUID(IID_IAudioCaptureClient, 0xc8adbd64, 0xe71e, 0x48a0, 0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17);

#define CHECK(call) do { hr = (call); if (FAILED(hr)) { \
    fwprintf(stderr, L"wasrec: %hs failed: HRESULT 0x%08lX\n", #call, (ULONG)hr); goto done; } } while (0)

#pragma pack(push, 1)
typedef struct {
    char Riff[4]; DWORD RiffBytes; char Wave[4]; char Fmt[4]; DWORD FmtBytes;
    WORD Tag; WORD Channels; DWORD Rate; DWORD BytesPerSecond; WORD Align; WORD Bits;
    char Data[4]; DWORD DataBytes;
} WAV_HEADER;
#pragma pack(pop)
C_ASSERT(sizeof(WAV_HEADER) == 44);

static WAV_HEADER MakeHeader(DWORD rate, WORD channels, DWORD bytes)
{
    WAV_HEADER h = { { 'R','I','F','F' }, 36 + bytes, { 'W','A','V','E' },
        { 'f','m','t',' ' }, 16, WAVE_FORMAT_PCM, channels, rate,
        rate * channels * 2, (WORD)(channels * 2), 16, { 'd','a','t','a' }, bytes };
    return h;
}

static DWORD Read32(const BYTE *p)
{
    DWORD value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static HRESULT FindDevice(IMMDeviceEnumerator *enumerator, const WCHAR *name, const WCHAR *id, IMMDevice **device)
{
    IMMDeviceCollection *list = NULL;
    IMMDevice *candidate = NULL;
    IPropertyStore *properties = NULL;
    PROPVARIANT value;
    LPWSTR candidateId = NULL;
    UINT count = 0, matches = 0;
    HRESULT hr = S_OK;
    PropVariantInit(&value);
    if (id != NULL) return IMMDeviceEnumerator_GetDevice(enumerator, id, device);
    CHECK(IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, eCapture, DEVICE_STATE_ACTIVE, &list));
    CHECK(IMMDeviceCollection_GetCount(list, &count));
    for (UINT i = 0; i < count; i++) {
        CHECK(IMMDeviceCollection_Item(list, i, &candidate));
        CHECK(IMMDevice_OpenPropertyStore(candidate, STGM_READ, &properties));
        CHECK(IPropertyStore_GetValue(properties, &PKEY_Device_FriendlyName, &value));
        if (value.vt == VT_LPWSTR && CompareStringOrdinal(value.pwszVal, -1, name, -1, TRUE) == CSTR_EQUAL) {
            CHECK(IMMDevice_GetId(candidate, &candidateId));
            wprintf(L"matched endpoint: %ls\n  ID: %ls\n", value.pwszVal, candidateId);
            CoTaskMemFree(candidateId); candidateId = NULL;
            if (matches++ == 0) { *device = candidate; IMMDevice_AddRef(candidate); }
        }
        PropVariantClear(&value);
        IPropertyStore_Release(properties); properties = NULL;
        IMMDevice_Release(candidate); candidate = NULL;
    }
    if (matches != 1) {
        fwprintf(stderr, L"wasrec: name '%ls' matched %u active capture endpoints; select one endpoint by ID\n", name, matches);
        hr = HRESULT_FROM_WIN32(matches == 0 ? ERROR_NOT_FOUND : ERROR_DUP_NAME);
    }
done:
    CoTaskMemFree(candidateId);
    PropVariantClear(&value);
    if (properties) IPropertyStore_Release(properties);
    if (candidate) IMMDevice_Release(candidate);
    if (list) IMMDeviceCollection_Release(list);
    return hr;
}

// PCM 的有效位位于容器高位；按容器宽度归一化，无需丢弃或补造低位。
static double ReadSample(const BYTE *p, WORD bytes, int floating)
{
    if (floating) {
        if (bytes == sizeof(float)) { float value; memcpy(&value, p, sizeof(value)); return value; }
        else { double value; memcpy(&value, p, sizeof(value)); return value; }
    }
    if (bytes == 1) return ((int)*p - 128) / 128.0;
    LONG value = 0;
    memcpy((BYTE *)&value + sizeof(value) - bytes, p, bytes);
    return value / 2147483648.0;
}

// ---- 录音统计（STAT wasrec 的计数） -------------------------------------------------------------------------------------
// 每帧在转换到 PCM16 的同时累积：帧数、裁切样本（|x| >= 1）、首两声道的和/平方和/左右乘积（直流与相关系数）、
// 零段与重复块。零段按帧（所有声道都为 0）计，长度达到 5 ms 且前后都有非零样本才计数；重复块按 10 ms 块计，
// 只有前后两块都含非零样本时才比较。两个长度都由采样率算出，调用方不传阈值。

#define WASREC_MAX_CHANNELS 2

typedef struct {
    DWORD       Rate;
    WORD        Channels;
    UINT64      Frames;
    UINT64      Clip;
    double      Sum[WASREC_MAX_CHANNELS];
    double      SumSq[WASREC_MAX_CHANNELS];
    double      SumLR;
    UINT        ZeroMin;
    UINT        ZeroRun;
    UINT        ZeroRuns;
    int         SeenNonzero;
    UINT        BlockFrames;
    UINT        BlockPos;
    SHORT      *Block;
    SHORT      *Previous;
    int         HavePrevious;
    int         PreviousNonzero;
    int         CurrentNonzero;
    UINT        RepeatBlocks;
} WASREC_STATS;

// 每帧（10 ms）与零段的长度按采样率换算：48000 Hz 下 480 帧与 240 帧，向上取整。
static int StatsInit(WASREC_STATS *st, DWORD rate, WORD channels)
{
    size_t bytes;
    memset(st, 0, sizeof(*st));
    st->Rate = rate;
    st->Channels = channels;
    st->ZeroMin = (UINT)(((UINT64)rate + 199) / 200);
    st->BlockFrames = (UINT)(((UINT64)rate + 99) / 100);
    if (st->ZeroMin == 0) st->ZeroMin = 1;
    if (st->BlockFrames == 0) st->BlockFrames = 1;
    bytes = (size_t)st->BlockFrames * channels * sizeof(SHORT);
    st->Block = malloc(bytes);
    st->Previous = malloc(bytes);
    if (st->Block == NULL || st->Previous == NULL) {
        free(st->Block);
        free(st->Previous);
        st->Block = NULL;
        st->Previous = NULL;
        return 0;
    }
    return 1;
}

static void StatsFeed(WASREC_STATS *st, const double *frame, SHORT *out)
{
    UINT channels = st->Channels;
    SHORT *block = st->Block + (size_t)st->BlockPos * channels;
    int nonzero = 0;
    for (WORD c = 0; c < st->Channels; c++) {
        double sample = frame[c];
        SHORT value;
        if (sample >= 1) { value = 32767; st->Clip++; }
        else if (sample <= -1) { value = -32768; st->Clip++; }
        else { value = (SHORT)(sample * 32768); }
        out[c] = value;
        block[c] = value;
        if (value != 0) nonzero = 1;
        if (c < WASREC_MAX_CHANNELS) {
            st->Sum[c] += value;
            st->SumSq[c] += (double)value * (double)value;
        }
    }
    if (st->Channels >= 2) st->SumLR += (double)out[0] * (double)out[1];
    st->Frames++;
    if (nonzero) {
        st->CurrentNonzero = 1;
    }
    if (!nonzero) {
        st->ZeroRun++;
    } else {
        if (st->SeenNonzero && st->ZeroRun >= st->ZeroMin) st->ZeroRuns++;
        st->ZeroRun = 0;
        st->SeenNonzero = 1;
    }
    st->BlockPos++;
    if (st->BlockPos >= st->BlockFrames) {
        if (st->HavePrevious && st->PreviousNonzero && st->CurrentNonzero &&
            memcmp(st->Previous, st->Block, (size_t)st->BlockFrames * channels * sizeof(SHORT)) == 0) {
            st->RepeatBlocks++;
        }
        {
            SHORT *tmp = st->Previous;
            st->Previous = st->Block;
            st->Block = tmp;
        }
        st->HavePrevious = 1;
        st->PreviousNonzero = st->CurrentNonzero;
        st->CurrentNonzero = 0;
        st->BlockPos = 0;
    }
}

static void StatsFree(WASREC_STATS *st)
{
    free(st->Block);
    free(st->Previous);
    st->Block = NULL;
    st->Previous = NULL;
}

// 首两声道最大直流偏移占满幅的比例（6 位小数）与左右声道相关系数（3 位小数；单声道或方差为 0 写 -）。
static double StatsDc(const WASREC_STATS *st)
{
    double dc = 0;
    if (st->Frames == 0) return 0;
    for (WORD c = 0; c < st->Channels && c < WASREC_MAX_CHANNELS; c++) {
        double mean = fabs(st->Sum[c] / (double)st->Frames);
        if (mean > dc) dc = mean;
    }
    return dc / 32768.0;
}

static double StatsCorrelation(const WASREC_STATS *st, int *ok)
{
    double n, sxx, syy, sxy, value;
    *ok = 0;
    if (st->Channels < 2 || st->Frames < 2) return 0;
    n = (double)st->Frames;
    sxx = st->SumSq[0] - st->Sum[0] * st->Sum[0] / n;
    syy = st->SumSq[1] - st->Sum[1] * st->Sum[1] / n;
    sxy = st->SumLR - st->Sum[0] * st->Sum[1] / n;
    if (sxx <= 0 || syy <= 0) return 0;
    value = sxy / sqrt(sxx * syy);
    if (value > 1) value = 1;
    if (value < -1) value = -1;
    *ok = 1;
    return value;
}

// 末行 "STAT wasrec frames= want= disc_packets= zero_runs_ge_5ms= repeat_blocks_10ms= clip= dc= lr_corr="。
// Suffix 在自检时为 " case=<场景>"，录音时为空。
static void PrintStats(const WCHAR *suffix, const WASREC_STATS *st, UINT64 want, UINT discontinuities)
{
    WCHAR correlation[16];
    int ok = 0;
    double value = StatsCorrelation(st, &ok);
    if (ok) (void)swprintf_s(correlation, ARRAYSIZE(correlation), L"%.3f", value);
    else (void)wcscpy_s(correlation, ARRAYSIZE(correlation), L"-");
    wprintf(L"STAT wasrec%ls frames=%llu want=%llu disc_packets=%u zero_runs_ge_5ms=%u repeat_blocks_10ms=%u clip=%llu dc=%.6f lr_corr=%ls\n",
        suffix, st->Frames, want, discontinuities, st->ZeroRuns, st->RepeatBlocks, st->Clip, StatsDc(st), correlation);
}

static void PrintLevel(UINT64 second, UINT frames, WORD channels, double peak, double sum)
{
    double rms = sqrt(sum / ((double)frames * channels));
    wprintf(L"second %llu: frames %u, peak ", second, frames);
    if (peak > 0) wprintf(L"%.2f", 20 * log10(peak)); else wprintf(L"-inf");
    wprintf(L" dBFS, RMS ");
    if (rms > 0) wprintf(L"%.2f", 20 * log10(rms)); else wprintf(L"-inf");
    wprintf(L" dBFS\n");
    fflush(stdout);
}

static void SelftestCheck(const WCHAR *name, const WCHAR *field, UINT64 got, UINT64 want, int *failures)
{
    if (got != want) {
        wprintf(L"WASREC-SELFTEST case=%ls field=%ls got=%llu want=%llu\n", name, field, got, want);
        (*failures)++;
    }
}

// 合成缓冲：1 kHz 正弦、全零、5 ms 零段、重复 10 ms 块、44.1 kHz 数据按 48 kHz 声明。逐场景核对 STAT wasrec 的计数
// 与 WAV 头；不打开录音设备。
static int Selftest(void)
{
    WASREC_STATS st;
    WAV_HEADER h = MakeHeader(48000, 2, 48000 * 2 * 2 * 10);
    WAV_HEADER h44 = MakeHeader(48000, 2, 44100 * 2 * 2);
    const BYTE *p = (const BYTE *)&h;
    const BYTE *q = (const BYTE *)&h44;
    double frame[2];
    SHORT out[2];
    UINT i;
    int failures = 0;
    int hok = sizeof(h) == 44 && memcmp(p, "RIFF", 4) == 0 && Read32(p + 4) == 1920036 &&
        memcmp(p + 8, "WAVEfmt ", 8) == 0 && Read32(p + 16) == 16 &&
        p[20] == 1 && p[21] == 0 && p[22] == 2 && p[23] == 0 &&
        Read32(p + 24) == 48000 && Read32(p + 28) == 192000 &&
        p[32] == 4 && p[33] == 0 && p[34] == 16 && p[35] == 0 &&
        memcmp(p + 36, "data", 4) == 0 && Read32(p + 40) == 1920000;
    int h44ok = Read32(q + 24) == 48000 && Read32(q + 28) == 192000 && Read32(q + 40) == 176400;
    if (!hok || !h44ok) {
        wprintf(L"WASREC-SELFTEST: FAIL (WAV header: fmt 16 %ls, 44100 frames declared at 48000 Hz %ls)\n",
            hok ? L"ok" : L"wrong", h44ok ? L"ok" : L"wrong");
        return 1;
    }
    // 1. 1 kHz 正弦 1 秒：48 kHz 下一个周期 48 帧、一个 10 ms 块 480 帧正好 10 个周期，相邻块逐样本相同。
    if (!StatsInit(&st, 48000, 2)) return 1;
    for (i = 0; i < 48000; i++) {
        double sample = 0.9 * sin(2 * 3.14159265358979323846 * 1000 * (double)i / 48000);
        frame[0] = sample;
        frame[1] = sample;
        StatsFeed(&st, frame, out);
    }
    PrintStats(L" case=sine", &st, 48000, 0);
    SelftestCheck(L"sine", L"frames", st.Frames, 48000, &failures);
    SelftestCheck(L"sine", L"zero_runs_ge_5ms", st.ZeroRuns, 0, &failures);
    SelftestCheck(L"sine", L"repeat_blocks_10ms", st.RepeatBlocks, 99, &failures);
    SelftestCheck(L"sine", L"clip", st.Clip, 0, &failures);
    {
        int ok = 0;
        (void)StatsCorrelation(&st, &ok);
        SelftestCheck(L"sine", L"lr_corr present", ok ? 1u : 0u, 1, &failures);
    }
    StatsFree(&st);
    // 2. 全零 1 秒：两头都没有非零，零段不计数；方差为 0，左右相关写 -。
    if (!StatsInit(&st, 48000, 2)) return 1;
    frame[0] = 0;
    frame[1] = 0;
    for (i = 0; i < 48000; i++) StatsFeed(&st, frame, out);
    PrintStats(L" case=silence", &st, 48000, 0);
    SelftestCheck(L"silence", L"frames", st.Frames, 48000, &failures);
    SelftestCheck(L"silence", L"zero_runs_ge_5ms", st.ZeroRuns, 0, &failures);
    SelftestCheck(L"silence", L"repeat_blocks_10ms", st.RepeatBlocks, 0, &failures);
    SelftestCheck(L"silence", L"clip", st.Clip, 0, &failures);
    StatsFree(&st);
    // 3. 1 kHz 正弦中插入 5 ms（240 帧）零段：前后都有非零，零段恰好达到门槛，计 1 次。
    if (!StatsInit(&st, 48000, 2)) return 1;
    for (i = 0; i < 48000; i++) {
        double sample = (i >= 10000 && i < 10240) ? 0 : 0.9 * sin(2 * 3.14159265358979323846 * 1000 * (double)i / 48000);
        frame[0] = sample;
        frame[1] = sample;
        StatsFeed(&st, frame, out);
    }
    PrintStats(L" case=zero-run", &st, 48000, 0);
    SelftestCheck(L"zero-run", L"frames", st.Frames, 48000, &failures);
    SelftestCheck(L"zero-run", L"zero_runs_ge_5ms", st.ZeroRuns, 1, &failures);
    StatsFree(&st);
    // 4. 10 ms 块重复 5 次：前缀 10 个块用确定性的非周期序列，之后 5 块是同一块，相邻块比较计 4 次。
    if (!StatsInit(&st, 48000, 2)) return 1;
    {
        unsigned int seed = 12345;
        double pattern[2];
        for (i = 0; i < 4800; i++) {
            seed = seed * 1103515245u + 12345u;
            frame[0] = ((double)((seed >> 8) % 2001u) - 1000.0) / 1200.0;
            frame[1] = ((double)((seed >> 16) % 2001u) - 1000.0) / 1200.0;
            StatsFeed(&st, frame, out);
        }
        for (i = 0; i < 480; i++) {
            pattern[0] = ((double)((i * 37u) % 101u) - 50.0) / 60.0;
            pattern[1] = ((double)((i * 53u) % 97u) - 48.0) / 60.0;
            frame[0] = pattern[0];
            frame[1] = pattern[1];
            StatsFeed(&st, frame, out);
            (void)out;
        }
        for (i = 0; i < 480u * 4u; i++) {
            UINT j = i % 480u;
            frame[0] = ((double)((j * 37u) % 101u) - 50.0) / 60.0;
            frame[1] = ((double)((j * 53u) % 97u) - 48.0) / 60.0;
            StatsFeed(&st, frame, out);
        }
    }
    PrintStats(L" case=repeat-blocks", &st, 4800 + 480u * 5u, 0);
    SelftestCheck(L"repeat-blocks", L"frames", st.Frames, 4800 + 480u * 5u, &failures);
    SelftestCheck(L"repeat-blocks", L"zero_runs_ge_5ms", st.ZeroRuns, 0, &failures);
    SelftestCheck(L"repeat-blocks", L"repeat_blocks_10ms", st.RepeatBlocks, 4, &failures);
    StatsFree(&st);
    // 5. 44.1 kHz 数据按 48 kHz 声明：WAV 头的采样率与每秒字节数写声明的 48 kHz，data 字节数是 44100 帧 × 4；
    //    STAT 的 frames 与 want 不同，说明帧数与声明采样率 × 秒数的差要按包判定。
    if (!StatsInit(&st, 44100, 2)) return 1;
    for (i = 0; i < 44100; i++) {
        double sample = 0.9 * sin(2 * 3.14159265358979323846 * 1000 * (double)i / 44100);
        frame[0] = sample;
        frame[1] = sample;
        StatsFeed(&st, frame, out);
    }
    PrintStats(L" case=44.1k-at-48k", &st, 48000, 0);
    SelftestCheck(L"44.1k-at-48k", L"frames", st.Frames, 44100, &failures);
    StatsFree(&st);
    wprintf(L"WASREC-SELFTEST: %ls (5 scenarios: sine, silence, zero-run, repeat-blocks, 44.1k-at-48k; 44-byte PCM WAV header fmt 16, data 1920000; %d check(s) failed)\n",
        failures ? L"FAIL" : L"PASS", failures);
    return failures ? 1 : 0;
}

int wmain(int argc, WCHAR **argv)
{
    const WCHAR *name = NULL, *id = NULL, *secondsText = NULL, *path = NULL;
    IMMDeviceEnumerator *enumerator = NULL;
    IMMDevice *device = NULL;
    IMMEndpoint *endpoint = NULL;
    IAudioClient *client = NULL;
    IAudioCaptureClient *capture = NULL;
    WAVEFORMATEX *format = NULL;
    LPWSTR endpointId = NULL;
    HANDLE event = NULL;
    FILE *file = NULL;
    SHORT *converted = NULL;
    double *frame = NULL;
    WASREC_STATS stats;
    UINT64 seconds = 0, target = 0, total = 0, deadline = 0;
    UINT32 bufferFrames = 0, heldFrames = 0;
    UINT statFrames = 0, discontinuities = 0;
    WORD tag = 0, bytes = 0;
    double peak = 0, sum = 0;
    REFERENCE_TIME period = 0;
    EDataFlow flow;
    DWORD state = 0;
    HRESULT hr;
    int floating = 0, started = 0, result = 1, statsReady = 0;
    static const GUID pcm = { STATIC_KSDATAFORMAT_SUBTYPE_PCM };
    static const GUID ieee = { STATIC_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT };
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);
    if (argc == 2 && wcscmp(argv[1], L"--selftest") == 0) return Selftest();
    for (int i = 1; i < argc; i += 2) {
        const WCHAR **field = NULL;
        if (wcscmp(argv[i], L"--name") == 0) field = &name;
        else if (wcscmp(argv[i], L"--id") == 0) field = &id;
        else if (wcscmp(argv[i], L"--seconds") == 0) field = &secondsText;
        else if (wcscmp(argv[i], L"--output") == 0) field = &path;
        else {
            fwprintf(stderr, L"wasrec: unknown option '%ls', value '%ls': expected --name, --id, --seconds or --output\n",
                argv[i], i + 1 < argc ? argv[i + 1] : L"<missing>"); goto usage;
        }
        if (i + 1 == argc) {
            fwprintf(stderr, L"wasrec: option '%ls', value <missing>: one value is required\n", argv[i]); goto usage;
        }
        if (*field != NULL) {
            fwprintf(stderr, L"wasrec: duplicate option '%ls', values '%ls' and '%ls': specify it once\n",
                argv[i], *field, argv[i + 1]); goto usage;
        }
        *field = argv[i + 1];
    }
    if ((name == NULL) == (id == NULL)) {
        fwprintf(stderr, L"wasrec: --name '%ls', --id '%ls': exactly one endpoint selector is required\n",
            name ? name : L"<missing>", id ? id : L"<missing>"); goto usage;
    }
    if ((name && !*name) || (id && !*id)) {
        fwprintf(stderr, L"wasrec: --name '%ls', --id '%ls': endpoint selector must not be empty\n",
            name ? name : L"<missing>", id ? id : L"<missing>"); goto usage;
    }
    if (!secondsText) {
        fwprintf(stderr, L"wasrec: --seconds <missing>: a positive integer duration is required\n"); goto usage;
    }
    if (!path || !*path) {
        fwprintf(stderr, L"wasrec: --output '%ls': a non-empty WAV path is required\n", path ? path : L"<missing>"); goto usage;
    }
    {
        WCHAR *end;
        errno = 0;
        seconds = wcstoull(secondsText, &end, 10);
        if (*secondsText < L'0' || *secondsText > L'9' || *end) {
            fwprintf(stderr, L"wasrec: --seconds '%ls': expected a positive decimal integer\n", secondsText); goto usage;
        }
        if (errno == ERANGE) {
            fwprintf(stderr, L"wasrec: --seconds '%ls': integer overflow\n", secondsText); goto usage;
        }
        if (seconds == 0) {
            fwprintf(stderr, L"wasrec: --seconds '%ls': duration must be greater than zero\n", secondsText); goto usage;
        }
    }
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr)) { fwprintf(stderr, L"wasrec: CoInitializeEx failed: HRESULT 0x%08lX\n", (ULONG)hr); return 1; }
    CHECK(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&enumerator));
    wprintf(L"requested endpoint %ls: %ls\n", name ? L"name" : L"ID", name ? name : id);
    CHECK(FindDevice(enumerator, name, id, &device));
    CHECK(IMMDevice_QueryInterface(device, &IID_IMMEndpoint, (void **)&endpoint));
    CHECK(IMMEndpoint_GetDataFlow(endpoint, &flow));
    CHECK(IMMDevice_GetState(device, &state));
    CHECK(IMMDevice_GetId(device, &endpointId));
    wprintf(L"endpoint ID: %ls\n", endpointId);
    if (flow != eCapture || state != DEVICE_STATE_ACTIVE) {
        fwprintf(stderr, L"wasrec: endpoint is not active capture: flow %u, state 0x%08lX\n", (UINT)flow, state); goto done;
    }
    CHECK(IMMDevice_Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client));
    CHECK(IAudioClient_GetMixFormat(client, &format));
    tag = format->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const WAVEFORMATEXTENSIBLE *ext = (const WAVEFORMATEXTENSIBLE *)format;
        WCHAR guid[39];
        StringFromGUID2(&ext->SubFormat, guid, ARRAYSIZE(guid));
        wprintf(L"extensible: subtype %ls, valid bits %u, channel mask 0x%08lX\n",
            guid, ext->Samples.wValidBitsPerSample, ext->dwChannelMask);
        if (IsEqualGUID(&ext->SubFormat, &pcm)) tag = WAVE_FORMAT_PCM;
        else if (IsEqualGUID(&ext->SubFormat, &ieee)) tag = WAVE_FORMAT_IEEE_FLOAT;
    }
    floating = tag == WAVE_FORMAT_IEEE_FLOAT;
    bytes = (WORD)(format->wBitsPerSample / 8);
    wprintf(L"mix format: tag 0x%04X, %lu Hz, %u channels, %u bits, block %u, cbSize %u\n",
        format->wFormatTag, format->nSamplesPerSec, format->nChannels, format->wBitsPerSample, format->nBlockAlign, format->cbSize);
    if ((!floating && tag != WAVE_FORMAT_PCM) || (floating ? (bytes != 4 && bytes != 8) : (bytes < 1 || bytes > 4)) ||
        format->wBitsPerSample != bytes * 8 || !format->nChannels || !format->nSamplesPerSec ||
        format->nBlockAlign != (UINT)bytes * format->nChannels ||
        format->nAvgBytesPerSec != (UINT64)format->nSamplesPerSec * format->nBlockAlign ||
        format->nChannels > UINT16_MAX / 2 || seconds > (UINT32_MAX - 36) / ((UINT64)format->nSamplesPerSec * format->nChannels * 2)) {
        fwprintf(stderr, L"wasrec: unsupported mix format or PCM WAV size overflow for %llu seconds (fields above)\n", seconds); goto done;
    }
    target = seconds * format->nSamplesPerSec;
    CHECK(IAudioClient_GetDevicePeriod(client, &period, NULL));
    if (period <= 0) { fwprintf(stderr, L"wasrec: invalid device period %lld (100 ns)\n", period); goto done; }
    wprintf(L"capture target: %llu frames, %llu seconds; device period %lld (100 ns)\n", target, seconds, period);
    CHECK(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, format, NULL));
    event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!event) { fwprintf(stderr, L"wasrec: CreateEvent failed: Win32 %lu\n", GetLastError()); goto done; }
    CHECK(IAudioClient_SetEventHandle(client, event));
    CHECK(IAudioClient_GetBufferSize(client, &bufferFrames));
    CHECK(IAudioClient_GetService(client, &IID_IAudioCaptureClient, (void **)&capture));
    converted = malloc((size_t)bufferFrames * format->nChannels * sizeof(*converted));
    if (!converted) { fwprintf(stderr, L"wasrec: cannot allocate %u PCM frames\n", bufferFrames); goto done; }
    frame = malloc((size_t)format->nChannels * sizeof(*frame));
    if (!frame) { fwprintf(stderr, L"wasrec: cannot allocate the %u-channel sample frame\n", format->nChannels); goto done; }
    if (!StatsInit(&stats, format->nSamplesPerSec, format->nChannels)) {
        fwprintf(stderr, L"wasrec: cannot allocate the statistics buffers for %lu Hz\n", format->nSamplesPerSec);
        goto done;
    }
    statsReady = 1;
    if (_wfopen_s(&file, path, L"wb") != 0) { fwprintf(stderr, L"wasrec: cannot open output '%ls': errno %d\n", path, errno); goto done; }
    {
        WAV_HEADER header = MakeHeader(format->nSamplesPerSec, format->nChannels, 0);
        if (fwrite(&header, sizeof(header), 1, file) != 1) goto ioerror;
    }
    CHECK(IAudioClient_Start(client));
    started = 1;
    deadline = GetTickCount64() + seconds * 1000 + ((UINT64)period + 9999) / 10000 + 1000;
    while (total < target) {
        UINT32 packet;
        CHECK(IAudioCaptureClient_GetNextPacketSize(capture, &packet));
        if (packet == 0) {
            UINT64 now = GetTickCount64(), remaining = deadline > now ? deadline - now : 0;
            DWORD wait = remaining > MAXDWORD - 1 ? MAXDWORD - 1 : (DWORD)remaining;
            DWORD status = WaitForSingleObject(event, wait);
            if (status == WAIT_TIMEOUT && GetTickCount64() < deadline) continue;
            if (status != WAIT_OBJECT_0) {
                fwprintf(stderr, L"wasrec: capture wait ended: status 0x%08lX, Win32 %lu, frames %llu of %llu\n",
                    status, status == WAIT_FAILED ? GetLastError() : 0, total, target); goto done;
            }
            continue;
        }
        {
            BYTE *data;
            DWORD flags;
            UINT32 frames, used;
            CHECK(IAudioCaptureClient_GetBuffer(capture, &data, &frames, &flags, NULL, NULL));
            heldFrames = frames;
            if (frames > bufferFrames) { fwprintf(stderr, L"wasrec: packet %u frames exceeds buffer %u\n", frames, bufferFrames); goto done; }
            used = target - total < frames ? (UINT32)(target - total) : frames;
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) discontinuities++;
            for (UINT32 f = 0; f < used; f++) {
                for (WORD c = 0; c < format->nChannels; c++) {
                    size_t index = (size_t)f * format->nChannels + c;
                    double sample = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0 : ReadSample(data + index * bytes, bytes, floating);
                    if (!_finite(sample)) { fwprintf(stderr, L"wasrec: non-finite sample at frame %llu, channel %u\n", total + f, c); goto done; }
                    if (fabs(sample) > peak) peak = fabs(sample);
                    sum += sample * sample;
                    frame[c] = sample;
                }
                StatsFeed(&stats, frame, converted + (size_t)f * format->nChannels);
                statFrames++;
                if (statFrames == format->nSamplesPerSec) {
                    PrintLevel((total + f + 1) / format->nSamplesPerSec, statFrames, format->nChannels, peak, sum);
                    statFrames = 0; peak = 0; sum = 0;
                }
            }
            if (fwrite(converted, (size_t)format->nChannels * sizeof(*converted), used, file) != used) goto ioerror;
            total += used;
            CHECK(IAudioCaptureClient_ReleaseBuffer(capture, frames));
            heldFrames = 0;
        }
    }
    result = 0;
    goto done;
ioerror:
    fwprintf(stderr, L"wasrec: output write failed for '%ls': errno %d\n", path, errno);
done:
    if (heldFrames) IAudioCaptureClient_ReleaseBuffer(capture, heldFrames);
    if (started) {
        hr = IAudioClient_Stop(client);
        if (FAILED(hr)) { fwprintf(stderr, L"wasrec: Stop failed: HRESULT 0x%08lX\n", (ULONG)hr); result = 1; }
    }
    if (file) {
        WAV_HEADER header = MakeHeader(format->nSamplesPerSec, format->nChannels, (DWORD)(total * format->nChannels * 2));
        int failed = fseek(file, 0, SEEK_SET) != 0;
        if (!failed && fwrite(&header, sizeof(header), 1, file) != 1) failed = 1;
        if (fclose(file) != 0) failed = 1;
        if (failed) {
            fwprintf(stderr, L"wasrec: cannot finalize WAV '%ls': errno %d\n", path, errno); result = 1;
        }
        wprintf(L"recorded: %llu frames, %lu Hz, %u channels, PCM16; discontinuity packets %u; %ls\n",
            total, format->nSamplesPerSec, format->nChannels, discontinuities, path);
    }
    if (statsReady) PrintStats(L"", &stats, target, discontinuities);
    if (statsReady) StatsFree(&stats);
    free(frame);
    free(converted);
    if (event) CloseHandle(event);
    CoTaskMemFree(format); CoTaskMemFree(endpointId);
    if (capture) IAudioCaptureClient_Release(capture);
    if (client) IAudioClient_Release(client);
    if (endpoint) IMMEndpoint_Release(endpoint);
    if (device) IMMDevice_Release(device);
    if (enumerator) IMMDeviceEnumerator_Release(enumerator);
    CoUninitialize();
    return result;
usage:
    fwprintf(stderr, L"Usage: wasrec (--name <exact friendly name> | --id <endpoint ID>) --seconds <positive integer> --output <file.wav>\n       wasrec --selftest\n");
    return 1;
}
