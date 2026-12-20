/*
 * mjpgtool：硬件 MJPEG 解码 MFT 的单测工具。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-MJMFT
 *
 * 本工具把 DLL 的源文件直接编进来（mjpgdec.c、mjpglog.c、mjpgdev.c、mjpgsys.c），不经 DLL 导出调用内部函数：
 * 单测因此能调用纯逻辑与内部函数，也不用先注册 COM 类。编本工具时定义 MJD_TOOL，
 * mjpgdec.c 的五个导出与 DllMain 不编进去。
 *
 * 子命令：
 *   selftest  运行各 mjpgtest_*.h 的用例。每项失败写一行 check <名>: FAIL <原因>；末行
 *             mjpgtool selftest: PASS (<n> checks) 或 FAIL (<失败数> of <n>)；退出码 0 或 1。
 *             用例集按 g_suites 的次序运行：log（日志）、reg（注册值与片段）、parse（JPEG 头解析
 *             与拒绝原因）、types（媒体类型规则与对象同步部分）、dev（D3D11 解码引擎，模拟接口）、
 *             async（异步处理：需要输入的计数、进出样本、格式变化、排空、清空、标记、关闭与
 *             设备更换的 MEError）、sys（没有设备管理器时：选适配器与系统内存的逐行拷贝）。
 *   inf       把注册片段写到标准输出（ASCII，行尾只有 \n），退出码 0。片段由 mjpgreg.h 的表生成，
 *             入库的 driver\rk3588gpu-mjpgdec-addreg.inf 由本命令重定向得到。
 *   infcheck <片段文件>  重新生成片段并与文件逐字节相同，再运行 mjpgtest_reg.h 的全部核对与本机
 *             一个真实硬件解码 MFT 属性仓的往返核对。每项一行 check <名>: ok/FAIL，末行
 *             mjpgtool infcheck: PASS (<n> checks) 或 FAIL (<第一处不符>)；退出码 0 或 1。
 *   devprobe [-own]  在每个硬件 DXGI 适配器上建 D3D11 设备与设备管理器，调用解码引擎的 MjdOpen 与
 *             MjdCaps(1280, 720)，每个适配器一行 DEVPROBE adapter=<序号> vendor=0x<VendorId>
 *             mjpeg420=<0|1> mjpeg422=<0|1> mjpeg444=<0|1> yuy2=<0|1> hr=<HRESULT>，末行
 *             mjpgtool devprobe: done (<n> adapters)。本机没有 MJPEG 解码 profile 时三个即三个 0，
 *             这一行是"电脑上不能真实解码"的负例。
 *             -own 采用没有设备管理器时的自建设备路径（MjsOpenOwnDevice）：选中一个适配器时写一行
 *             DEVPROBE own: adapter=<序号> luid=<高>-<低> mjpeg420=<0|1> nv12=<0|1> hr=<HRESULT>，
 *             没有时写 DEVPROBE own: none (no adapter reports an MJPEG decode profile)，再写
 *             done (own)。
 *
 * 后续小单在分派表 g_suites 里加一行、在文件头的子命令说明里加一行，单测本体放各自的
 * mjpgtest_*.h。
 */
#include "mjpglog.h"
#include "mjpgreg.h"
#include "mjpgtest_log.h"
#include "mjpgtest_dev.h"
#include "mjpgtest_async.h"
#include "mjpgtest_parse.h"
#include "mjpgtest_reg.h"
#include "mjpgtest_sys.h"
#include "mjpgtest_types.h"

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <d3d11.h>
#include <dxgi.h>
#include <mfapi.h>
#include <mfobjects.h>

/* infcheck 的参照属性仓要读注册表：注册函数在 advapi32.lib，构建脚本的库表由 DLL 与工具共用，
 * 本文件自己带上这个库，不改构建脚本。 */
#pragma comment(lib, "advapi32.lib")

typedef unsigned long (*MjtSuiteRun)(MjtReport *report);

typedef struct MjtSuite {
    const char *name;
    MjtSuiteRun run;
} MjtSuite;

/* 分派表：每行一套用例。 */
static const MjtSuite g_suites[] = {
    { "log", MjtLogRun },
    { "reg", MjtRegRun },
    { "parse", MjtParseRun },
    { "types", MjtTypesRun },
    { "dev", MjtDevRun },
    { "async", MjtAsyncRun },
    { "sys", MjtSysRun },
};

void MjtCheck(MjtReport *report, const char *name, int ok, const char *fmt, ...)
{
    va_list ap;

    report->checks++;
    if (ok) {
        return;
    }
    report->failures++;
    printf("check %s: FAIL ", name);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

static int mjt_selftest(void)
{
    MjtReport report;
    size_t i;

    report.checks = 0;
    report.failures = 0;
    for (i = 0; i < sizeof(g_suites) / sizeof(g_suites[0]); i++) {
        (void)g_suites[i].run(&report);
    }
    if (report.failures != 0) {
        printf("mjpgtool selftest: FAIL (%lu of %lu)\n", report.failures, report.checks);
        return 1;
    }
    printf("mjpgtool selftest: PASS (%lu checks)\n", report.checks);
    return 0;
}

/* ---- inf：把注册片段写到标准输出 ---------------------------------------------------------------- */

static int mjt_inf(void)
{
    MjrInfFail fail;
    char *text;

    fail.stage[0] = 0;
    fail.hr = E_OUTOFMEMORY;
    text = MjrInfText(&fail);
    if (!text) {
        printf("mjpgtool inf: FAIL (build fragment %s hr=0x%08lX)\n",
               fail.stage[0] ? fail.stage : "unknown", (unsigned long)fail.hr);
        return 1;
    }
    /* 标准输出的文本模式会把行尾的 \n 换成 \r\n；片段只写 \n，因此切成二进制模式，重定向到
     * 文件时字节就是生成的字节。 */
    _setmode(_fileno(stdout), _O_BINARY);
    fputs(text, stdout);
    free(text);
    return 0;
}

/* ---- infcheck：把入库的片段与生成结果、注册值逐项对照 -------------------------------------------- */

static int g_InfChecks;
static char g_InfFirstFail[200];

/* 一项检查打印一行；第一处失败记下来，作为末行的内容。 */
static void mjt_inf_check(void *context, const char *name, int ok, const char *detail)
{
    (void)context;
    g_InfChecks++;
    printf("check %s: %s%s%s\n", name, ok ? "ok" : "FAIL", detail[0] ? " " : "", detail);
    if (!ok && g_InfFirstFail[0] == 0) {
        snprintf(g_InfFirstFail, sizeof(g_InfFirstFail), "%s %s", name, detail);
    }
}

/* 复制一段字节并去掉 \r（片段只有 \n，片段文件可能被编辑器写成 \r\n）。返回 malloc 的缓冲，
 * 同时写出长度；失败时返回 NULL。 */
static char *mjt_strip_cr(const char *src, size_t srcLen, size_t *lenOut)
{
    size_t i, n = 0;
    char *out = (char *)malloc(srcLen + 1);
    if (!out) return NULL;
    for (i = 0; i < srcLen; i++) {
        if (src[i] != '\r') out[n++] = src[i];
    }
    out[n] = 0;
    *lenOut = n;
    return out;
}

/* 读整个文件；失败时返回 NULL 并写出 errno。返回的缓冲带结尾零。 */
static char *mjt_read_file(const char *path, size_t *lenOut)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *buf;

    *lenOut = 0;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        errno = EIO;
        return NULL;
    }
    buf = (char *)malloc((size_t)size + 1);
    if (!buf) {
        fclose(f);
        errno = ENOMEM;
        return NULL;
    }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        errno = EIO;
        return NULL;
    }
    buf[size] = 0;
    fclose(f);
    *lenOut = (size_t)size;
    return buf;
}

/* 逐行比较两段文本（都已去掉 \r）。不同时打印第一处不同处两边的整行，返回 0 并写出行号。
 * 逐行比较不看每行末尾的 \n，因此另断言两段的总字节数相同、末尾都是 \n：去掉末尾换行的文件
 * 逐行仍然相同，但那不是逐字节相同。字节数或末尾换行不符时返回 0，行号写 0。 */
static int mjt_texts_equal(const char *generated, const char *file, size_t *lineOut)
{
    size_t genLen = strlen(generated), fileLen = strlen(file);
    size_t gp = 0, fp = 0, gl = 0, fl = 0, line = 0;

    if (genLen != fileLen || genLen == 0 || generated[genLen - 1] != '\n' || file[fileLen - 1] != '\n') {
        *lineOut = 0;
        printf("info byte length generated=%zu file=%zu\n", genLen, fileLen);
        return 0;
    }
    while (1) {
        const char *g = MjtNextLine(generated, &gp, &gl);
        const char *f = MjtNextLine(file, &fp, &fl);
        line++;
        if (!g && !f) return 1;
        if (!g || !f || gl != fl || memcmp(g, f, gl) != 0) {
            *lineOut = line;
            printf("info line %zu file=", line);
            if (f) printf("\"%.*s\"\n", (int)fl, f);
            else printf("(no line)\n");
            printf("info line %zu generated=", line);
            if (g) printf("\"%.*s\"\n", (int)gl, g);
            else printf("(no line)\n");
            return 0;
        }
    }
}

/* 读 REG_DWORD 值；读不到、类型不是 DWORD 或长度不对时返回 0。只读。 */
static int mjt_reg_dword(HKEY root, const WCHAR *subkey, const WCHAR *name, DWORD *out)
{
    HKEY key = NULL;
    DWORD type = 0, cb = sizeof(DWORD);
    LSTATUS st;

    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return 0;
    st = RegQueryValueExW(key, name, NULL, &type, (LPBYTE)out, &cb);
    RegCloseKey(key);
    return st == ERROR_SUCCESS && type == REG_DWORD && cb == sizeof(DWORD);
}

/* 读 REG_BINARY 值；读不到或类型不对时返回 NULL。返回的缓冲用 malloc 分配。只读。 */
static UINT8 *mjt_reg_binary(HKEY root, const WCHAR *subkey, const WCHAR *name, UINT32 *sizeOut)
{
    HKEY key = NULL;
    DWORD type = 0, cb = 0;
    UINT8 *buf = NULL;

    *sizeOut = 0;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) return NULL;
    if (RegQueryValueExW(key, name, NULL, &type, NULL, &cb) == ERROR_SUCCESS && type == REG_BINARY && cb) {
        buf = (UINT8 *)malloc(cb);
        if (buf && RegQueryValueExW(key, name, NULL, &type, buf, &cb) == ERROR_SUCCESS && type == REG_BINARY) {
            *sizeOut = (UINT32)cb;
        } else {
            free(buf);
            buf = NULL;
        }
    }
    RegCloseKey(key);
    return buf;
}

/* 参照（真实输入）：从本机注册里取一个真实的硬件解码 MFT 属性仓做往返核对。类别 VIDEO_DECODER 下
 * 第一个 MFTFlags 含 MFT_ENUM_FLAG_HARDWARE 且写了 Attributes 的变换。块读回后再序列化必须与原
 * 字节相同，证明本文件对序列化格式的理解与本机注册一致。没有这样的变换时打印 skip，不计失败。
 * 只读 HKCR，不写注册表。 */
static void mjt_inf_reference_blob(void)
{
    WCHAR category[] = L"MediaFoundation\\Transforms\\Categories\\d6c02d4b-6833-45b4-971a-05a4b04bab91";
    HKEY key = NULL;
    DWORD index;
    char detail[200];

    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, category, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        printf("check reference-blob: skip (no hardware decoder registered)\n");
        return;
    }
    for (index = 0;; index++) {
        WCHAR clsid[80], transform[160];
        DWORD cch = ARRAYSIZE(clsid), flags = 0;
        UINT32 size = 0;
        UINT8 *blob;
        IMFAttributes *attrs = NULL;
        UINT8 *again = NULL;
        UINT32 againSize = 0;
        HRESULT hr;
        char name[80];
        const char *reason = NULL;
        size_t n;

        if (RegEnumKeyExW(key, index, clsid, &cch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        swprintf(transform, ARRAYSIZE(transform), L"MediaFoundation\\Transforms\\%s", clsid);
        if (!mjt_reg_dword(HKEY_CLASSES_ROOT, transform, L"MFTFlags", &flags) ||
            !(flags & (DWORD)MFT_ENUM_FLAG_HARDWARE))
            continue;
        blob = mjt_reg_binary(HKEY_CLASSES_ROOT, transform, L"Attributes", &size);
        if (!blob) continue;
        for (n = 0; clsid[n] && n + 1 < sizeof(name); n++) name[n] = (char)clsid[n];
        name[n] = 0;
        hr = MFCreateAttributes(&attrs, 0);
        if (SUCCEEDED(hr)) hr = MFInitAttributesFromBlob(attrs, blob, size);
        if (FAILED(hr)) reason = "MFInitAttributesFromBlob failed";
        if (!reason && (FAILED(MFGetAttributesAsBlobSize(attrs, &againSize)) || againSize != size))
            reason = "blob size after round-trip differs";
        if (!reason) {
            again = (UINT8 *)malloc(againSize);
            if (!again) reason = "out of memory";
            else if (FAILED(MFGetAttributesAsBlob(attrs, again, againSize)) || memcmp(again, blob, size) != 0)
                reason = "blob bytes differ after round-trip";
        }
        if (reason && !strcmp(reason, "MFInitAttributesFromBlob failed"))
            snprintf(detail, sizeof(detail), "(%s) MFInitAttributesFromBlob hr=0x%08lX", name, (unsigned long)hr);
        else if (reason)
            snprintf(detail, sizeof(detail), "(%s) %s", name, reason);
        else
            snprintf(detail, sizeof(detail), "(%s)", name);
        mjt_inf_check(NULL, "reference-blob", reason == NULL, detail);
        free(again);
        free(blob);
        if (attrs) IMFAttributes_Release(attrs);
        RegCloseKey(key);
        return;
    }
    RegCloseKey(key);
    printf("check reference-blob: skip (no hardware decoder registered)\n");
}

static int mjt_infcheck(const char *path)
{
    MjrInfFail fail;
    char *generated = NULL, *file = NULL, *cleanGen = NULL, *cleanFile = NULL;
    size_t fileLen = 0, cleanGenLen = 0, cleanFileLen = 0, line = 0;
    int ok, rc;

    g_InfChecks = 0;
    g_InfFirstFail[0] = 0;
    fail.stage[0] = 0;
    fail.hr = E_OUTOFMEMORY;

    generated = MjrInfText(&fail);
    if (!generated) {
        printf("mjpgtool infcheck: FAIL (build fragment %s hr=0x%08lX)\n",
               fail.stage[0] ? fail.stage : "unknown", (unsigned long)fail.hr);
        return 1;
    }
    file = mjt_read_file(path, &fileLen);
    if (!file) {
        printf("mjpgtool infcheck: FAIL (read %s: errno %d)\n", path, errno);
        free(generated);
        return 1;
    }
    cleanGen = mjt_strip_cr(generated, strlen(generated), &cleanGenLen);
    cleanFile = mjt_strip_cr(file, fileLen, &cleanFileLen);
    if (!cleanGen || !cleanFile) {
        printf("mjpgtool infcheck: FAIL (out of memory)\n");
        rc = 1;
        goto done;
    }

    ok = mjt_texts_equal(cleanGen, cleanFile, &line);
    {
        char detail[80];
        if (line == 0) snprintf(detail, sizeof(detail), "byte length or trailing newline differs");
        else snprintf(detail, sizeof(detail), "line %zu", line);
        mjt_inf_check(NULL, "text-matches-file", ok, ok ? "" : detail);
    }

    (void)MjtRegChecks(cleanFile, cleanFileLen, mjt_inf_check, NULL);
    mjt_inf_reference_blob();

    if (g_InfFirstFail[0]) {
        printf("mjpgtool infcheck: FAIL (%s)\n", g_InfFirstFail);
        rc = 1;
    } else {
        printf("mjpgtool infcheck: PASS (%d checks)\n", g_InfChecks);
        rc = 0;
    }

done:
    free(cleanGen);
    free(cleanFile);
    free(generated);
    free(file);
    return rc;
}

/* ---- devprobe：在每个硬件 DXGI 适配器上读解码引擎的 MJPEG 能力 --------------------------------- */

/* -own：采用没有设备管理器时的自建设备路径（mjpgdev.h 的 MjsOpenOwnDevice）。本机没有适配器报
 * MJPEG 解码 profile 时打印 none 一行，这是电脑上不能真实解码的负例。 */
static int mjt_devprobe_own(void)
{
    MJD engine;
    HRESULT hr;

    MjdInit(&engine);
    hr = MjsOpenOwnDevice(&engine, NULL, 1280u, 720u);
    if (SUCCEEDED(hr)) {
        printf("DEVPROBE own: adapter=%lu luid=%lu-%lu mjpeg420=%d nv12=%d hr=0x%08lX\n",
               (unsigned long)engine.OwnAdapter, (unsigned long)engine.Luid.HighPart,
               (unsigned long)engine.Luid.LowPart, (int)(engine.Caps.PresentMask & 1u) != 0 ? 1 : 0,
               (int)(engine.Caps.Nv12Mask & 1u) != 0 ? 1 : 0, (unsigned long)hr);
    } else {
        printf("DEVPROBE own: none (no adapter reports an MJPEG decode profile)\n");
    }
    MjdFini(&engine);
    printf("mjpgtool devprobe: done (own)\n");
    return 0;
}

static int mjt_devprobe(int own)
{
    IDXGIFactory1 *factory = NULL;
    DXGI_ADAPTER_DESC1 desc;
    UINT32 index, adapters = 0u;
    HRESULT hr;

    if (own) {
        return mjt_devprobe_own();
    }
    hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    if (FAILED(hr) || factory == NULL) {
        printf("mjpgtool devprobe: FAIL (CreateDXGIFactory1 hr=0x%08lX)\n", (unsigned long)hr);
        return 1;
    }
    for (index = 0u;; index++) {
        IDXGIAdapter1 *adapter = NULL;
        ID3D11Device *device = NULL;
        ID3D11DeviceContext *context = NULL;
        IMFDXGIDeviceManager *manager = NULL;
        MJD engine;
        MJD_CAPS caps;
        UINT32 token = 0u;
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
        HRESULT openHr, resultHr = E_FAIL;
        int engineReady = 0;

        if (IDXGIFactory1_EnumAdapters1(factory, index, &adapter) != S_OK || adapter == NULL) {
            break;
        }
        memset(&desc, 0, sizeof(desc));
        if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc)) ||
            (desc.Flags & (UINT)DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
            IDXGIAdapter1_Release(adapter);
            continue;
        }
        memset(&caps, 0, sizeof(caps));

        openHr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0u, NULL, 0u,
                                   D3D11_SDK_VERSION, &device, &level, &context);
        if (SUCCEEDED(openHr) && device != NULL) {
            openHr = MFCreateDXGIDeviceManager(&token, &manager);
        }
        if (SUCCEEDED(openHr) && manager != NULL) {
            openHr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)device, token);
        }
        if (SUCCEEDED(openHr) && manager != NULL) {
            MjdInit(&engine);
            engineReady = 1;
            openHr = MjdOpen(&engine, manager);
            resultHr = SUCCEEDED(openHr) ? MjdCaps(&engine, 1280u, 720u, &caps) : openHr;
        } else {
            resultHr = openHr;
        }
        printf("DEVPROBE adapter=%lu vendor=0x%04lX mjpeg420=%d mjpeg422=%d mjpeg444=%d yuy2=%d hr=0x%08lX\n",
               (unsigned long)index, (unsigned long)desc.VendorId, (caps.PresentMask & 1u) != 0u ? 1 : 0,
               (caps.PresentMask & 2u) != 0u ? 1 : 0, (caps.PresentMask & 4u) != 0u ? 1 : 0, caps.Yuy2,
               (unsigned long)resultHr);
        adapters++;

        if (engineReady) {
            MjdFini(&engine);
        }
        if (manager != NULL) {
            IMFDXGIDeviceManager_Release(manager);
        }
        if (context != NULL) {
            ID3D11DeviceContext_Release(context);
        }
        if (device != NULL) {
            ID3D11Device_Release(device);
        }
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory1_Release(factory);
    printf("mjpgtool devprobe: done (%lu adapters)\n", (unsigned long)adapters);
    return 0;
}

static void mjt_usage(void)
{
    printf("mjpgtool: hardware MJPEG decoder MFT self-test tool\n");
    printf("usage: mjpgtool selftest\n");
    printf("       mjpgtool inf\n");
    printf("       mjpgtool infcheck <registration fragment path>\n");
    printf("       mjpgtool devprobe [-own]\n");
}

int main(int argc, char **argv)
{
    HRESULT hr;
    int rc;

    if (argc < 2) {
        mjt_usage();
        return 2;
    }
    /* 单测建真实的样本与事件队列（MFCreateTrackedSample、MFCreateEventQueue），这两者要求
     * 本进程先 MFStartup；DLL 自己不调它，由宿主调。 */
    hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) {
        fprintf(stderr, "mjpgtool: MFStartup hr=0x%08lX\n", (unsigned long)hr);
        return 2;
    }
    if (strcmp(argv[1], "selftest") == 0) {
        rc = mjt_selftest();
    } else if (strcmp(argv[1], "inf") == 0) {
        rc = mjt_inf();
    } else if (strcmp(argv[1], "devprobe") == 0) {
        int own = argc >= 3 && strcmp(argv[2], "-own") == 0;

        rc = mjt_devprobe(own);
    } else if (strcmp(argv[1], "infcheck") == 0) {
        if (argc < 3) {
            fprintf(stderr, "mjpgtool: infcheck needs the fragment path\n");
            mjt_usage();
            rc = 2;
        } else {
            rc = mjt_infcheck(argv[2]);
        }
    } else {
        fprintf(stderr, "mjpgtool: unknown subcommand: %s\n", argv[1]);
        mjt_usage();
        rc = 2;
    }
    (void)MFShutdown();
    return rc;
}
