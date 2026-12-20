/*
 * shimcore.h：ARM64X 垫片 DLL 的公共部分。包含它的编译单元各得一份独立状态，
 * 每个垫片（vulkan_panfrost.dll、libgallium_wgl.dll）都是一个编译单元加这份头。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：D3D-LOAD-FWD
 *
 * 为什么是垫片：纯转发导出（PE forwarder）的目标 DLL 由加载器按进程缺省搜索路径解析，
 * 驱动库目录（INF 的 %13%）不在其中——系统 Vulkan 加载器 1.3.300 与系统 opengl32 都用
 * 标志 0 装载 ICD，GetProcAddress 取转发导出时报 127（开发板实测：flags 0x8 / 0x1100 能取到，
 * flags 0x0 / 0x1000 取不到）。垫片自己用全路径
 * LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH) 装同目录实体，再按完整原型转调。
 *
 * 同一份源码编两次（ARM64 与 ARM64EC）链接成 ARM64X：两个视图各自烧死自己的实体名，
 * 编译期宏区分（/arm64EC 定义 _M_ARM64EC 且不定义 _M_ARM64）。ARM64EC 视图调 x64 实体
 * 经过函数指针的间接调用，编译器按原型生成出口转换（__os_arm64x_dispatch_*），所以每个
 * 导出的原型必须写全（见各垫片的 .c 文件），不许用无原型的汇编跳转。
 *
 * 构建脚本传入三个宏（都是不带扩展名的基名）：RK_FWD_SELF（垫片自己的注册名）、
 * RK_FWD_ARM64、RK_FWD_X64（两个实体）。
 * 本文件不进链接（/Zl 编译，只依赖 kernel32.dll；/NOENTRY 装载，没有 DllMain——
 * DllMain 里持有加载器锁，不能在那里 LoadLibrary）。
 */
#ifndef RK_SHIMCORE_H
#define RK_SHIMCORE_H

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>

/* 把 /D 传入的标识符变成字面量（两层的原因：先替换实参再 stringify；宽窄各一套） */
#define RK_STRN_(s) #s
#define RK_STRN(s) RK_STRN_(s)
#define RK_STRW_(s) L#s
#define RK_STRW(s) RK_STRW_(s)

/* 视图对应的实体：原生 ARM64 视图装 *_arm64.dll；ARM64EC 视图与 PC 演练的纯 x64 版装 *_x64.dll */
#if defined(_M_ARM64)
#define RK_ENTITY_W RK_STRW(RK_FWD_ARM64) L".dll"
#define RK_VIEW "arm64"
#elif defined(_M_ARM64EC)
#define RK_ENTITY_W RK_STRW(RK_FWD_X64) L".dll"
#define RK_VIEW "arm64ec"
#elif defined(_M_AMD64)
#define RK_ENTITY_W RK_STRW(RK_FWD_X64) L".dll"
#define RK_VIEW "x64"
#else
#error "rk shim: unsupported architecture (need ARM64, ARM64EC or x64)"
#endif

#define RK_COUNTOF(a) (sizeof(a) / sizeof((a)[0]))

/* rk_proc 的返回值（FARPROC）赋给各原型指针是函数↔数据指针转换：MSVC 生成的代码正确，
 * C4152 只是可移植性提示。这里统一按下，两处赋值（vkshim.c / wglshim.c）都盖到。 */
#pragma warning(disable : 4152)

extern IMAGE_DOS_HEADER __ImageBase; /* 链接器提供：/NOENTRY 拿不到 HINSTANCE，用映像基址代替 */

static INIT_ONCE g_rkOnce = INIT_ONCE_STATIC_INIT;
static HMODULE g_rkEntity;                                  /* 实体模块；NULL = 载入失败（只试一次） */
static WCHAR g_rkEntityPath[520];                           /* 实体全路径，诊断用 */

/* 只用 kernel32 的字符串函数，避免引入 CRT（/Zl、/GS-、/NOENTRY） */
static char *rk_append(char *p, char *end, const char *s)
{
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *rk_u32dec(char *p, char *end, unsigned long v)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    } while (v);
    while (n-- > 0 && p < end)
        *p++ = tmp[n];
    return p;
}

/* 跟踪开关：本进程的环境变量 RKSHIM_TRACE 恰为 "1" 时打开；未设、为空或其它取值都关闭。
 * 缺省关闭的原因：D3D 垫片装在 dwm、浏览器与所有 D3D 程序里，跟踪行写进标准错误会混进把
 * 标准错误当数据读的程序的输出，跟踪文件随每个进程追加、不截断。开关每进程只读一次（第一
 * 次跟踪时），之后改环境变量不生效。几个线程同时第一次读时各自读到同一个值，结果相同。
 * 取值：0 = 尚未读，1 = 关，2 = 开。 */
static volatile LONG g_rkTraceState;

static BOOL rk_trace_on(void)
{
    LONG s = g_rkTraceState;

    if (s == 0) {
        char v[4];
        DWORD n = GetEnvironmentVariableA("RKSHIM_TRACE", v, (DWORD)sizeof(v));
        /* n 是不含结尾 NUL 的长度；缓冲装不下时是所需大小，必然大于 1 */
        s = (n == 1 && v[0] == '1') ? 2 : 1;
        InterlockedExchange(&g_rkTraceState, s);
    }
    return s == 2;
}

/* 跟踪日志：定位来宾里 vkCreateInstance 停在加载器哪一步。开关关闭（缺省）时直接返回，
 * 不打开文件、不写标准错误。开关打开时同一行写两个去处：来宾 C:\rock5t\tmp\vkshim-trace.log
 * （目录由建盘脚本建，不在时跳过）与本进程的标准错误。前者是在来宾里留着的一份；后者由
 * run-in-guest.ps1 取回成 stderr.txt，与加载器的 VK_LOADER_DEBUG 输出在同一份文件里，两边的
 * 先后顺序能直接对着看（run-in-guest.ps1 在来宾里设 RKSHIM_TRACE=1）。每个事件只写一行。
 * 只在 kernel32 上做（本文件 /Zl 编译，没有 CRT）。 */
static void rk_trace(const char *msg)
{
    static const WCHAR path[] = L"C:\\rock5t\\tmp\\vkshim-trace.log";
    char line[768];
    char *p = line, *end = line + sizeof(line) - 2;
    HANDLE h;
    DWORD written;

    if (!rk_trace_on())
        return;
    p = rk_append(p, end, "RKSHIM TRACE pid=");
    p = rk_u32dec(p, end, (unsigned long)GetCurrentProcessId());
    p = rk_append(p, end, " ");
    p = rk_append(p, end, msg);
    *p++ = '\n';
    *p = '\0';

    h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        WriteFile(h, line, (DWORD)(p - line), &written, NULL);
        CloseHandle(h);
    }
    h = GetStdHandle(STD_ERROR_HANDLE);
    if (h != NULL && h != INVALID_HANDLE_VALUE)
        WriteFile(h, line, (DWORD)(p - line), &written, NULL);
}

/* 实体装入成功的一行，只在跟踪开关打开时写。失败的情形由下面 rk_fail 写。 */
static void rk_trace_entity_loaded(void)
{
    char pathA[RK_COUNTOF(g_rkEntityPath)];
    char msg[RK_COUNTOF(pathA) + 64];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    if (!rk_trace_on())
        return;
    if (!WideCharToMultiByte(CP_ACP, 0, g_rkEntityPath, -1, pathA, (int)sizeof(pathA), NULL, NULL))
        pathA[0] = '\0';
    p = rk_append(p, end, "entity-load ok path=");
    p = rk_append(p, end, pathA);
    *p = '\0';
    rk_trace(msg);
}

/* 失败诊断：一行英文，含实体的全路径与 GetLastError。只在初始化里调用（每进程至多一次
 * 每原因一次），不会让重复行占满日志。OutputDebugStringA 一路不受跟踪开关控制，调试器与 DebugView 可见；
 * 跟踪开关打开时同一行再经 rk_trace 写进跟踪日志与标准错误（来宾里经 ssh 取得到）。 */
static void rk_fail(const char *op, unsigned long err)
{
    char pathA[RK_COUNTOF(g_rkEntityPath)];
    char msg[RK_COUNTOF(pathA) + 128];
    char *p = msg, *end = msg + sizeof(msg) - 1;

    if (!WideCharToMultiByte(CP_ACP, 0, g_rkEntityPath, -1, pathA, (int)sizeof(pathA), NULL, NULL))
        pathA[0] = '\0';
    p = rk_append(p, end, "RKSHIM ");
    p = rk_append(p, end, RK_STRN(RK_FWD_SELF));
    p = rk_append(p, end, " view ");
    p = rk_append(p, end, RK_VIEW);
    p = rk_append(p, end, ": ");
    p = rk_append(p, end, op);
    p = rk_append(p, end, " failed for ");
    p = rk_append(p, end, pathA);
    p = rk_append(p, end, ", GetLastError ");
    p = rk_u32dec(p, end, err);
    *p = '\0';
    OutputDebugStringA(msg);
    rk_trace(msg);
}

#ifdef RKG_DEV_UMD_REDIRECT
/* 开发/队列包专用热替换重定向（release 包绝不定义 RKG_DEV_UMD_REDIRECT）：
 * 动态解析 RegGetValueW（保持静态导入表仅有 kernel32.dll），读取受管理员 ACL 保护的
 * HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\DevUmdDir。
 * 仅接受本地绝对盘符路径（如 C:\rock5t\gpu\umd\<sha>）且不含 ".." 段；若该目录下存在
 * 本视图的实体 DLL，返回 TRUE 并写入 out，否则返回 FALSE 走 DriverStore 同目录实体。 */
typedef LONG (WINAPI *rk_reg_get_value_w_fn)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);

static BOOL rk_has_dotdot_segment(const WCHAR *p)
{
    while (*p) {
        if (p[0] == L'.' && p[1] == L'.' && (p[2] == L'\0' || p[2] == L'\\' || p[2] == L'/'))
            return TRUE;
        while (*p && *p != L'\\' && *p != L'/')
            p++;
        while (*p == L'\\' || *p == L'/')
            p++;
    }
    return FALSE;
}

static BOOL rk_try_dev_redirect_path(WCHAR *out, DWORD out_cap, const WCHAR *entity)
{
    static const WCHAR subkey[] = L"SYSTEM\\CurrentControlSet\\Services\\rk3588gpu\\Parameters";
    static const WCHAR valname[] = L"DevUmdDir";
    WCHAR dir[400];
    DWORD cb = (DWORD)sizeof(dir);
    HMODULE mod = GetModuleHandleW(L"kernelbase.dll");
    HMODULE loaded = NULL;
    rk_reg_get_value_w_fn fn = mod ? (rk_reg_get_value_w_fn)GetProcAddress(mod, "RegGetValueW") : NULL;
    if (!fn) {
        loaded = LoadLibraryExW(L"advapi32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (loaded)
            fn = (rk_reg_get_value_w_fn)GetProcAddress(loaded, "RegGetValueW");
    }
    if (!fn) {
        if (loaded)
            FreeLibrary(loaded);
        return FALSE;
    }
    /* 0x00000002 = RRF_RT_REG_SZ */
    LONG st = fn(HKEY_LOCAL_MACHINE, subkey, valname, 0x00000002u, NULL, dir, &cb);
    if (loaded)
        FreeLibrary(loaded);
    if (st != ERROR_SUCCESS || cb < (DWORD)(4 * sizeof(WCHAR)))
        return FALSE;
    dir[RK_COUNTOF(dir) - 1] = L'\0';
    DWORD len = (DWORD)lstrlenW(dir);
    if (len < 3)
        return FALSE;
    BOOL is_drive = ((dir[0] >= L'A' && dir[0] <= L'Z') || (dir[0] >= L'a' && dir[0] <= L'z')) &&
                    dir[1] == L':' && (dir[2] == L'\\' || dir[2] == L'/');
    if (!is_drive || rk_has_dotdot_segment(dir + 3))
        return FALSE;
    while (len > 3 && (dir[len - 1] == L'\\' || dir[len - 1] == L'/'))
        dir[--len] = L'\0';
    DWORD ent_len = (DWORD)lstrlenW(entity);
    BOOL need_sep = (dir[len - 1] != L'\\' && dir[len - 1] != L'/');
    if (len + (need_sep ? 1u : 0u) + ent_len + 1u > out_cap)
        return FALSE;
    lstrcpyW(out, dir);
    if (need_sep) {
        out[len] = L'\\';
        out[len + 1] = L'\0';
        lstrcpyW(out + len + 1, entity);
    } else {
        lstrcpyW(out + len, entity);
    }
    DWORD attr = GetFileAttributesW(out);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
        return FALSE;
    return TRUE;
}
#endif /* RKG_DEV_UMD_REDIRECT */

/* 取垫片所在目录，换成同目录的实体名，用 LOAD_WITH_ALTERED_SEARCH_PATH 装载。
 * 只在 InitOnce 回调里调用（不持加载器锁）。失败不重试：留 g_rkEntity = NULL，导出按
 * 各接口的失败值返回。 */
static HMODULE rk_load_entity(void)
{
    WCHAR path[RK_COUNTOF(g_rkEntityPath)];
    const WCHAR *entity = RK_ENTITY_W;
    WCHAR *base;
    DWORD n, room;

#ifdef RKG_DEV_UMD_REDIRECT
    if (rk_try_dev_redirect_path(path, RK_COUNTOF(path), entity)) {
        lstrcpyW(g_rkEntityPath, path);
        HMODULE hr = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!hr)
            rk_fail("LoadLibraryExW(dev-redirect, LOAD_WITH_ALTERED_SEARCH_PATH)", GetLastError());
        else
            rk_trace_entity_loaded();
        /* 重定向目录里显式放了目标 DLL 时不静默回退旧版，防止误把旧驱动当新版验收。 */
        return hr;
    }
#endif

    n = GetModuleFileNameW((HMODULE)&__ImageBase, path, RK_COUNTOF(path));
    if (n == 0 || n >= RK_COUNTOF(path)) {
        g_rkEntityPath[0] = L'\0';
        rk_fail("GetModuleFileNameW(shim)", GetLastError());
        return NULL;
    }
    base = path;
    for (DWORD i = 0; i < n; i++) {
        if (path[i] == L'\\' || path[i] == L'/')
            base = path + i + 1;
    }
    room = RK_COUNTOF(path) - (DWORD)(base - path); /* 含结尾 L'\0' 的可用字符数 */
    if (room <= (DWORD)lstrlenW(entity)) {
        g_rkEntityPath[0] = L'\0';
        rk_fail("entity name does not fit next to the shim", 0);
        return NULL;
    }
    lstrcpyW(base, entity); /* 覆盖文件名，保留目录前缀；g_rkEntityPath 留整条全路径 */
    lstrcpyW(g_rkEntityPath, path);
    HMODULE h = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h)
        rk_fail("LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH)", GetLastError());
    else
        rk_trace_entity_loaded();
    return h;
}

/* 各垫片定义：装实体（rk_load_entity）并解析自己的全部导出。返回 TRUE 表示初始化完成
 * （成败都算完成：失败时导出指针留 NULL，导出按各接口的失败值返回）。 */
static BOOL CALLBACK rk_init(PINIT_ONCE once, PVOID param, PVOID *ctx);

/* 解析导出用：缺名只记第一个与总数，rk_report_missing 一次写进诊断（同一原因不让重复行占满日志）。
 * GetProcAddress 不改 GetLastError（成功路径），失败时报 127 = ERROR_PROC_NOT_FOUND。 */
static char g_rkMissFirst[128];
static int g_rkMissCount;

static FARPROC rk_proc(const char *name)
{
    FARPROC f = g_rkEntity ? GetProcAddress(g_rkEntity, name) : NULL;
    if (!f) {
        if (g_rkMissCount == 0) {
            char *p = g_rkMissFirst, *end = g_rkMissFirst + sizeof(g_rkMissFirst) - 1;
            p = rk_append(p, end, "GetProcAddress(");
            p = rk_append(p, end, name);
            p = rk_append(p, end, ")");
        }
        g_rkMissCount++;
    }
    return f;
}

static void rk_report_missing(void)
{
    if (g_rkMissCount == 0)
        return;
    char op[160];
    char *p = op, *end = op + sizeof(op) - 1;
    p = rk_append(p, end, g_rkMissFirst);
    p = rk_append(p, end, " first of ");
    p = rk_u32dec(p, end, (unsigned long)g_rkMissCount);
    p = rk_append(p, end, " missing exports");
    *p = '\0';
    rk_fail(op, ERROR_PROC_NOT_FOUND);
}

/* 每个导出第一次被调时触发。InitOnceExecuteOnce 自带完成屏障：回调写好的导出指针
 * 对等在 InitOnceExecuteOnce 上的其它线程可见，实体每进程至多装一次。 */
static void rk_ensure(void)
{
    InitOnceExecuteOnce(&g_rkOnce, rk_init, NULL, NULL);
}

#endif /* RK_SHIMCORE_H */
