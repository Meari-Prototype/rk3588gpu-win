/*
 * gpu-win/mesa/tests/gammaprobe/gammaprobe.c：Gamma 斜坡探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-CLR-LUT
 *
 * 用途：用 GDI 的 GetDeviceGammaRamp / SetDeviceGammaRamp 在会话 1 里慢速改、慢速恢复
 * 每个显示器的 Gamma 斜坡，供上板判据用。不开窗口，不碰注册表（不改 GdiIcmGammaRange）。
 *
 * 子命令：
 *   -list   列出桌面上的显示器（序号、设备名、是否主屏），读当前斜坡，打印每通道第 0、
 *           128、255 项与是否恒等。只调 GetDeviceGammaRamp。
 *   -ramp   从当前斜坡用 S 秒渐变到「恒等 × 系数」，保持 H 秒，再用 S 秒渐变回恒等。
 *           -keep 时停在目标不恢复；-dry-run 时只打印计划的每一步，不调 SetDeviceGammaRamp。
 *   -reset  所有显示器从当前斜坡用 3 秒渐变回恒等。
 *
 * 防闪烁（见 docs/testing/display-safety.md）：
 *   - 系数只许 0.70～1.00；-seconds 下限 3，-hold 下限 1。越界参数拒绝运行并写明原因，
 *     不夹值静默运行。
 *   - 每步 100 ms（10 步/秒），步数 = 秒数 × 10，因此每步系数变化是总变化的 1/(10×秒数)，
 *     不超过 1/30，满足「不超过总变化的 1/29」。
 *   - 只有一次渐变出、一次渐变回，不来回交替。
 *   - Ctrl-C 与关闭控制台只置标志，主循环从当前斜坡照常慢速渐变回恒等再退出。
 *
 * 输出：每 10 步一行 STEP n/N r=… g=… b=… ok；SetDeviceGammaRamp 失败时打印
 * GetLastError()、步号、这一步的系数与相对恒等的最大偏差并判 FAIL；末尾
 * TEST gamma_ramp_up|gamma_hold|gamma_restore PASS|FAIL 与
 * RESULT pass=<p> fail=<f> exit=<码> mode=<list|ramp|reset|dry-run>。
 *
 * 退出码：0 = 全过（含 -list、-dry-run），1 = 有判据 FAIL，2 = 没有显示器或建不出显示 DC，
 *         64 = 用法错或参数越界。
 *
 * 用法：gammaprobe -list
 *       gammaprobe -reset
 *       gammaprobe -ramp -display N -blue F [-red F] [-green F] -seconds S -hold H [-keep] [-dry-run]
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64（clang-cl /W4 /WX，链 gdi32.lib user32.lib）
 */

#include <windows.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROBE_VERSION "1.0 (gpu-win S13-58, 2026-10-27)"

#define RAMP_ENTRIES 256
#define PROBE_MAX_MONITORS 16

/* 防闪烁界限，见 docs/testing/display-safety.md。 */
#define MIN_COEF 0.70
#define MAX_COEF 1.00
#define MIN_SECONDS 3
#define MIN_HOLD 1
#define STEP_INTERVAL_MS 100                    /* 每步 100 ms：10 步/秒，不低于 50 ms */
#define MAX_COEF_STEPS 29                       /* 每步变化 <= 总变化的 1/29 */
#define MAX_DEVIATION_OK 512                    /* 恒等判定容差，16 位值，约 2/256 */
#define RESET_SECONDS 3

typedef struct {
    WCHAR name[CCHDEVICENAME];
    BOOL primary;
} MONITOR;

/* GDI 的斜坡是 WORD[3][256]（R、G、B 各 256 项），这里用同布局的结构体。 */
typedef struct {
    WORD v[3][RAMP_ENTRIES];
} RAMP;

typedef struct {
    int list;
    int ramp;
    int reset;
    int dryRun;
    int keep;
    int display;
    int seconds;
    int hold;
    int hasDisplay;
    int hasSeconds;
    int hasHold;
    int hasRed;
    int hasGreen;
    int hasBlue;
    double red;
    double green;
    double blue;
} OPTIONS;

static MONITOR g_mon[PROBE_MAX_MONITORS];
static int g_monCount;
static volatile LONG g_stop;
static volatile LONG g_active;      /* 正在改斜坡：关闭控制台时处理线程要等主循环恢复 */

static void
Usage(void)
{
    printf("gammaprobe %s\n", PROBE_VERSION);
    printf("no window; changes the whole-screen color slowly (>= 3 s ramps); no flashing\n");
    printf("usage:\n");
    printf("  gammaprobe -list\n");
    printf("      list the monitors on this desktop and print the current gamma ramp\n");
    printf("  gammaprobe -ramp -display N -blue F [-red F] [-green F] -seconds S -hold H [-keep]\n");
    printf("      ramp from the current ramp to identity*F over S seconds, hold H seconds,\n");
    printf("      then ramp back to identity over S seconds; -keep stops at the target\n");
    printf("      F is 0.70..1.00, S >= 3, H >= 1; -dry-run prints the steps only\n");
    printf("  gammaprobe -reset\n");
    printf("      ramp every monitor from the current ramp back to identity over 3 seconds\n");
    printf("  -dry-run\n");
    printf("      with -ramp: print every planned step, do not call SetDeviceGammaRamp\n");
    printf("exit codes: 0 all pass, 1 test failed, 2 no display, 64 usage error\n");
}

/* Ctrl-C 与关闭控制台：只置标志，主循环照常慢速渐变回恒等再退出。 */
static BOOL WINAPI
CtrlHandler(DWORD type)
{
    int i;

    switch (type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
        InterlockedExchange(&g_stop, 1);
        return TRUE;
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        /*
         * 关闭控制台时系统在处理函数返回后终止进程，主循环来不及恢复。正在改斜坡时
         * 处理线程在这里等主循环慢速恢复到恒等；主循环退出后进程结束，本等待随之结束。
         * 最长等 15 秒，避免异常情况下关不掉。
         */
        InterlockedExchange(&g_stop, 1);
        for (i = 0; i < 150 && g_active; i++)
            Sleep(100);
        return TRUE;
    default:
        return FALSE;
    }
}

static BOOL CALLBACK
MonEnum(HMONITOR hmon, HDC hdc, LPRECT rc, LPARAM lp)
{
    MONITORINFOEXW mi;
    (void)hdc;
    (void)rc;
    (void)lp;

    if (g_monCount >= PROBE_MAX_MONITORS)
        return FALSE;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, (LPMONITORINFO)&mi))
        return TRUE;
    lstrcpynW(g_mon[g_monCount].name, mi.szDevice, CCHDEVICENAME);
    g_mon[g_monCount].primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    g_monCount++;
    return TRUE;
}

static void
EnumProbeMonitors(void)
{
    g_monCount = 0;
    EnumDisplayMonitors(NULL, NULL, MonEnum, 0);
}

static HDC
DisplayDC(int index)
{
    return CreateDCW(L"DISPLAY", g_mon[index].name, NULL, NULL);
}

static void
RampIdentity(RAMP *r)
{
    int c, i;

    for (c = 0; c < 3; c++) {
        for (i = 0; i < RAMP_ENTRIES; i++)
            r->v[c][i] = (WORD)(i * 257);
    }
}

/* 目标斜坡 = 恒等 × 系数。系数从 0.70 起，整屏最暗到恒等的 70%。 */
static void
RampScale(RAMP *r, const double coef[3])
{
    int c, i;

    RampIdentity(r);
    for (c = 0; c < 3; c++) {
        for (i = 0; i < RAMP_ENTRIES; i++)
            r->v[c][i] = (WORD)((double)r->v[c][i] * coef[c] + 0.5);
    }
}

static WORD
LerpWord(WORD from, WORD to, double t)
{
    double v = (double)from + ((double)to - (double)from) * t;

    if (v < 0.0)
        v = 0.0;
    if (v > 65535.0)
        v = 65535.0;
    return (WORD)(v + 0.5);
}

/* 相对恒等的最大偏差，16 位值。恢复后用它核对读回是否恒等。 */
static int
RampMaxDeviation(const RAMP *r)
{
    int c, i, max = 0;

    for (c = 0; c < 3; c++) {
        for (i = 0; i < RAMP_ENTRIES; i++) {
            int d = (int)r->v[c][i] - i * 257;
            if (d < 0)
                d = -d;
            if (d > max)
                max = d;
        }
    }
    return max;
}

/*
 * 慢速渐变。
 *
 * 为什么这样设计：这里改的是整屏颜色，任何一次快速的大面积亮暗变化都可能诱发光敏性
 * 癫痫。因此步间隔固定 100 ms、步数随秒数增长（每秒 10 步，至少 30 步），每步系数变化
 * 不超过总变化的 1/30；只有一次渐变出、一次渐变回，不来回交替。
 *
 * 禁止改为频闪（例如每帧在目标与恒等之间来回、缩短到几十毫秒一步、做红绿交替）：
 * 这种画面属于 docs/testing/display-safety.md 禁止的闪烁。任何参数组合都不能出快于
 * 每秒 3 次的大面积变化。
 */
static int
RampSlow(HDC hdc, int display, const RAMP *from, const RAMP *to, int steps,
         const double coefFrom[3], const double coefTo[3], int dryRun, int honorStop,
         RAMP *lastGood)
{
    int n, c, i;

    for (n = 1; n <= steps; n++) {
        double t = (double)n / (double)steps;
        double coef[3];
        RAMP r;

        if (honorStop && g_stop) {
            printf("NOTE: stop requested; ramp stays at step %d/%d\n", n - 1, steps);
            break;
        }
        for (c = 0; c < 3; c++) {
            for (i = 0; i < RAMP_ENTRIES; i++)
                r.v[c][i] = LerpWord(from->v[c][i], to->v[c][i], t);
            coef[c] = coefFrom[c] + (coefTo[c] - coefFrom[c]) * t;
        }
        if (!dryRun) {
            if (!SetDeviceGammaRamp(hdc, &r)) {
                printf("ERROR: SetDeviceGammaRamp(display %d) failed gle=%lu step=%d/%d "
                       "r=%.3f g=%.3f b=%.3f maxdev=%d\n",
                       display, (unsigned long)GetLastError(), n, steps,
                       coef[0], coef[1], coef[2], RampMaxDeviation(&r));
                return 1;
            }
            *lastGood = r;
        }
        /* 每 10 步一行，避免日志太长；-dry-run 打印每一步。 */
        if (dryRun || (n % 10) == 0 || n == steps) {
            printf("STEP %d/%d r=%.3f g=%.3f b=%.3f %s\n", n, steps,
                   coef[0], coef[1], coef[2], dryRun ? "dry-run" : "ok");
        }
        if (!dryRun)
            Sleep(STEP_INTERVAL_MS);
    }
    return 0;
}

/* 保持阶段按 10 ms 一片睡，Ctrl-C 后能很快转入恢复。 */
static void
HoldSeconds(int seconds)
{
    int i, slices = seconds * 100;

    printf("HOLD %d s\n", seconds);
    for (i = 0; i < slices; i++) {
        if (g_stop) {
            printf("NOTE: stop requested during hold\n");
            return;
        }
        Sleep(10);
    }
}

static int
RunList(void)
{
    int i, pass = 0, fail = 0;

    EnumProbeMonitors();
    if (g_monCount == 0) {
        printf("ERROR: no monitors attached to this desktop\n");
        return 2;
    }
    for (i = 0; i < g_monCount; i++) {
        RAMP r;
        HDC hdc = DisplayDC(i);

        printf("DISPLAY %d %ls primary=%s\n", i + 1, g_mon[i].name,
               g_mon[i].primary ? "yes" : "no");
        if (!hdc) {
            printf("ERROR: CreateDC(display %d, %ls) failed gle=%lu\n",
                   i + 1, g_mon[i].name, (unsigned long)GetLastError());
            fail++;
            continue;
        }
        if (!GetDeviceGammaRamp(hdc, &r)) {
            printf("ERROR: GetDeviceGammaRamp(display %d) failed gle=%lu\n",
                   i + 1, (unsigned long)GetLastError());
            fail++;
            DeleteDC(hdc);
            continue;
        }
        printf("  ramp r[0]=%u r[128]=%u r[255]=%u g[0]=%u g[128]=%u g[255]=%u "
               "b[0]=%u b[128]=%u b[255]=%u identity=%s maxdev=%d\n",
               (unsigned)r.v[0][0], (unsigned)r.v[0][128], (unsigned)r.v[0][255],
               (unsigned)r.v[1][0], (unsigned)r.v[1][128], (unsigned)r.v[1][255],
               (unsigned)r.v[2][0], (unsigned)r.v[2][128], (unsigned)r.v[2][255],
               RampMaxDeviation(&r) <= MAX_DEVIATION_OK ? "yes" : "no",
               RampMaxDeviation(&r));
        DeleteDC(hdc);
    }
    if (fail == 0)
        pass = 1;
    printf("TEST gamma_list %s\n", fail == 0 ? "PASS" : "FAIL");
    printf("RESULT pass=%d fail=%d exit=%d mode=list\n", pass, fail, fail == 0 ? 0 : 1);
    return fail == 0 ? 0 : 1;
}

static int
RunRamp(const OPTIONS *o)
{
    const double one[3] = {1.0, 1.0, 1.0};
    double coef[3] = {o->red, o->green, o->blue};
    int display = o->display;
    int steps = o->seconds * 1000 / STEP_INTERVAL_MS;
    int pass = 0, fail = 0, upFail, downOk, maxdev = -1;
    double limit = 0.0, dcoef[3];
    RAMP current, target, identity, lastGood, readback;
    HDC hdc;
    int c;

    EnumProbeMonitors();
    if (g_monCount == 0) {
        printf("ERROR: no monitors attached to this desktop\n");
        return 2;
    }
    if (display < 1 || display > g_monCount) {
        printf("ERROR: -display %d out of range 1..%d (%d monitor(s) on this desktop)\n",
               display, g_monCount, g_monCount);
        return 64;
    }
    if (steps < MAX_COEF_STEPS + 1) {
        printf("ERROR: %d steps is too few; each step must stay within 1/%d of the total "
               "change (docs/testing/display-safety.md)\n", steps, MAX_COEF_STEPS);
        return 64;
    }

    hdc = DisplayDC(display - 1);
    if (!hdc) {
        printf("ERROR: CreateDC(display %d, %ls) failed gle=%lu\n",
               display, g_mon[display - 1].name, (unsigned long)GetLastError());
        return 2;
    }
    if (!GetDeviceGammaRamp(hdc, &current)) {
        printf("ERROR: GetDeviceGammaRamp(display %d) failed gle=%lu\n",
               display, (unsigned long)GetLastError());
        DeleteDC(hdc);
        return 1;
    }
    printf("CURRENT display=%d name=%ls identity=%s maxdev=%d\n", display,
           g_mon[display - 1].name,
           RampMaxDeviation(&current) <= MAX_DEVIATION_OK ? "yes" : "no",
           RampMaxDeviation(&current));

    RampIdentity(&identity);
    RampScale(&target, coef);
    for (c = 0; c < 3; c++) {
        dcoef[c] = fabs(1.0 - coef[c]) / (double)steps;
        if (fabs(1.0 - coef[c]) / (double)MAX_COEF_STEPS > limit)
            limit = fabs(1.0 - coef[c]) / (double)MAX_COEF_STEPS;
    }

    if (o->dryRun) {
        printf("PLAN display=%d steps=%d interval_ms=%d seconds=%d hold=%d keep=%s "
               "dcoef_r=%.5f dcoef_g=%.5f dcoef_b=%.5f limit=%.5f\n",
               display, steps, STEP_INTERVAL_MS, o->seconds, o->hold,
               o->keep ? "yes" : "no", dcoef[0], dcoef[1], dcoef[2], limit);
        RampSlow(hdc, display, &current, &target, steps, one, coef, 1, 0, &lastGood);
        if (o->keep) {
            printf("KEEP display=%d r=%.3f g=%.3f b=%.3f; run gammaprobe -reset to restore\n",
                   display, coef[0], coef[1], coef[2]);
        } else {
            printf("HOLD %d s\n", o->hold);
            RampSlow(hdc, display, &target, &identity, steps, coef, one, 1, 0, &lastGood);
        }
        printf("RESULT pass=0 fail=0 exit=0 mode=dry-run\n");
        DeleteDC(hdc);
        return 0;
    }

    lastGood = current;
    upFail = RampSlow(hdc, display, &current, &target, steps, one, coef, 0, 1, &lastGood);
    if (upFail) {
        fail++;
    } else {
        pass++;
    }
    printf("TEST gamma_ramp_up %s\n", upFail ? "FAIL" : "PASS");

    if (o->keep && !g_stop) {
        printf("KEEP display=%d r=%.3f g=%.3f b=%.3f; run gammaprobe -reset to restore\n",
               display, coef[0], coef[1], coef[2]);
        printf("RESULT pass=%d fail=%d exit=%d mode=ramp\n", pass, fail, fail ? 1 : 0);
        DeleteDC(hdc);
        return fail ? 1 : 0;
    }

    HoldSeconds(o->hold);
    pass++;
    printf("TEST gamma_hold PASS\n");

    /* 恢复阶段忽略停止标志：停止请求也要先慢速回恒等再退出。 */
    downOk = RampSlow(hdc, display, &lastGood, &identity, steps, coef, one, 0, 0, &lastGood) == 0;
    if (downOk) {
        if (GetDeviceGammaRamp(hdc, &readback)) {
            maxdev = RampMaxDeviation(&readback);
            printf("RESTORE readback identity=%s maxdev=%d tol=%d\n",
                   maxdev <= MAX_DEVIATION_OK ? "yes" : "no", maxdev, MAX_DEVIATION_OK);
            downOk = maxdev <= MAX_DEVIATION_OK;
        } else {
            printf("ERROR: GetDeviceGammaRamp(display %d) after restore failed gle=%lu\n",
                   display, (unsigned long)GetLastError());
            downOk = 0;
        }
    }
    if (downOk) {
        pass++;
    } else {
        fail++;
    }
    printf("TEST gamma_restore %s\n", downOk ? "PASS" : "FAIL");
    DeleteDC(hdc);

    printf("RESULT pass=%d fail=%d exit=%d mode=ramp\n", pass, fail, fail ? 1 : 0);
    return fail ? 1 : 0;
}

static int
RunReset(void)
{
    const double one[3] = {1.0, 1.0, 1.0};
    const int steps = RESET_SECONDS * 1000 / STEP_INTERVAL_MS;
    int i, pass = 0, fail = 0;

    EnumProbeMonitors();
    if (g_monCount == 0) {
        printf("ERROR: no monitors attached to this desktop\n");
        return 2;
    }
    for (i = 0; i < g_monCount; i++) {
        RAMP current, identity, lastGood, readback;
        HDC hdc = DisplayDC(i);
        double coef[3];
        int c, ok = 0, maxdev = -1;

        printf("RESET display=%d name=%ls\n", i + 1, g_mon[i].name);
        if (!hdc) {
            printf("ERROR: CreateDC(display %d, %ls) failed gle=%lu\n",
                   i + 1, g_mon[i].name, (unsigned long)GetLastError());
            fail++;
            printf("TEST gamma_restore FAIL\n");
            continue;
        }
        if (!GetDeviceGammaRamp(hdc, &current)) {
            printf("ERROR: GetDeviceGammaRamp(display %d) failed gle=%lu\n",
                   i + 1, (unsigned long)GetLastError());
            fail++;
            printf("TEST gamma_restore FAIL\n");
            DeleteDC(hdc);
            continue;
        }
        /* 起始系数按斜坡末项估，只用于打印进度。 */
        for (c = 0; c < 3; c++)
            coef[c] = (double)current.v[c][RAMP_ENTRIES - 1] / 65535.0;
        RampIdentity(&identity);
        lastGood = current;
        ok = RampSlow(hdc, i + 1, &current, &identity, steps, coef, one, 0, 0, &lastGood) == 0;
        if (ok) {
            if (GetDeviceGammaRamp(hdc, &readback)) {
                maxdev = RampMaxDeviation(&readback);
                printf("RESTORE readback identity=%s maxdev=%d tol=%d\n",
                       maxdev <= MAX_DEVIATION_OK ? "yes" : "no", maxdev, MAX_DEVIATION_OK);
                ok = maxdev <= MAX_DEVIATION_OK;
            } else {
                printf("ERROR: GetDeviceGammaRamp(display %d) after restore failed gle=%lu\n",
                       i + 1, (unsigned long)GetLastError());
                ok = 0;
            }
        }
        if (ok) {
            pass++;
        } else {
            fail++;
        }
        printf("TEST gamma_restore %s\n", ok ? "PASS" : "FAIL");
        DeleteDC(hdc);
    }
    printf("RESULT pass=%d fail=%d exit=%d mode=reset\n", pass, fail, fail ? 1 : 0);
    return fail ? 1 : 0;
}

static int
ParseDouble(const char *s, double *out)
{
    char *end = NULL;
    double v;

    if (s == NULL || *s == '\0')
        return 0;
    v = strtod(s, &end);
    if (end == s || *end != '\0')
        return 0;
    *out = v;
    return 1;
}

static int
ParseInt(const char *s, int *out)
{
    char *end = NULL;
    long v;

    if (s == NULL || *s == '\0')
        return 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < -100000 || v > 100000)
        return 0;
    *out = (int)v;
    return 1;
}

static int
CheckCoef(const char *opt, double v)
{
    if (!(v >= MIN_COEF && v <= MAX_COEF)) {
        printf("ERROR: %s %.3f out of range [%.2f, %.2f]; the coefficient limits the "
               "whole-screen change, not clamped (docs/testing/display-safety.md)\n",
               opt, v, MIN_COEF, MAX_COEF);
        return 0;
    }
    return 1;
}

int
main(int argc, char **argv)
{
    OPTIONS o;
    int i, modes;
    int bad = 0;

    memset(&o, 0, sizeof(o));
    o.red = 1.0;
    o.green = 1.0;
    o.blue = 1.0;
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *val = (i + 1 < argc) ? argv[i + 1] : NULL;

        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            Usage();
            return 0;
        } else if (!strcmp(a, "-list")) {
            o.list = 1;
        } else if (!strcmp(a, "-ramp")) {
            o.ramp = 1;
        } else if (!strcmp(a, "-reset")) {
            o.reset = 1;
        } else if (!strcmp(a, "-dry-run")) {
            o.dryRun = 1;
        } else if (!strcmp(a, "-keep")) {
            o.keep = 1;
        } else if (!strcmp(a, "-display") || !strcmp(a, "-seconds") || !strcmp(a, "-hold")) {
            int v;
            if (val == NULL || !ParseInt(val, &v)) {
                printf("ERROR: %s expects an integer, got \"%s\"\n", a, val ? val : "");
                return 64;
            }
            i++;
            if (!strcmp(a, "-display")) {
                o.display = v;
                o.hasDisplay = 1;
            } else if (!strcmp(a, "-seconds")) {
                o.seconds = v;
                o.hasSeconds = 1;
            } else {
                o.hold = v;
                o.hasHold = 1;
            }
        } else if (!strcmp(a, "-red") || !strcmp(a, "-green") || !strcmp(a, "-blue")) {
            double v;
            if (val == NULL || !ParseDouble(val, &v)) {
                printf("ERROR: %s expects a number, got \"%s\"\n", a, val ? val : "");
                return 64;
            }
            i++;
            if (!strcmp(a, "-red")) {
                o.red = v;
                o.hasRed = 1;
            } else if (!strcmp(a, "-green")) {
                o.green = v;
                o.hasGreen = 1;
            } else {
                o.blue = v;
                o.hasBlue = 1;
            }
        } else {
            printf("ERROR: unknown option \"%s\" (see -h)\n", a);
            return 64;
        }
    }

    modes = o.list + o.ramp + o.reset;
    if (modes == 0) {
        printf("ERROR: no mode given; use -list, -ramp or -reset (see -h)\n");
        return 64;
    }
    if (modes > 1) {
        printf("ERROR: -list, -ramp and -reset are mutually exclusive\n");
        return 64;
    }
    if (o.dryRun && !o.ramp) {
        printf("ERROR: -dry-run only means something with -ramp\n");
        return 64;
    }
    if (o.keep && !o.ramp) {
        printf("ERROR: -keep only means something with -ramp\n");
        return 64;
    }
    if (!o.ramp && (o.hasDisplay || o.hasSeconds || o.hasHold || o.hasRed || o.hasGreen || o.hasBlue)) {
        printf("ERROR: -display/-seconds/-hold/-red/-green/-blue only mean something with -ramp\n");
        return 64;
    }

    printf("gammaprobe %s\n", PROBE_VERSION);

    if (o.list)
        return RunList();
    if (o.reset) {
        int rc;
        g_active = 1;
        rc = RunReset();
        g_active = 0;
        return rc;
    }

    if (!o.hasDisplay) {
        printf("ERROR: -ramp needs -display N\n");
        return 64;
    }
    if (!o.hasBlue) {
        printf("ERROR: -ramp needs -blue F\n");
        return 64;
    }
    if (!o.hasSeconds) {
        printf("ERROR: -ramp needs -seconds S\n");
        return 64;
    }
    if (!o.hasHold) {
        printf("ERROR: -ramp needs -hold H\n");
        return 64;
    }
    if (o.seconds < MIN_SECONDS) {
        printf("ERROR: -seconds %d below minimum %d; shorter ramps change the whole screen "
               "too fast, not clamped (docs/testing/display-safety.md)\n",
               o.seconds, MIN_SECONDS);
        return 64;
    }
    if (o.hold < MIN_HOLD) {
        printf("ERROR: -hold %d below minimum %d, not clamped\n", o.hold, MIN_HOLD);
        return 64;
    }
    if (o.display < 1) {
        printf("ERROR: -display %d must be >= 1\n", o.display);
        return 64;
    }
    if (!CheckCoef("-red", o.red))
        bad = 1;
    if (!CheckCoef("-green", o.green))
        bad = 1;
    if (!CheckCoef("-blue", o.blue))
        bad = 1;
    if (bad)
        return 64;

    {
        int rc;
        g_active = 1;
        rc = RunRamp(&o);
        g_active = 0;
        return rc;
    }
}
