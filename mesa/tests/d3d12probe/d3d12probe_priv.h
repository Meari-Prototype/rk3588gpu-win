/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_priv.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST
 *
 * d3d12probe 各源文件共用的私有头：SDK 头、printf 换名、跨源文件用到的类型与常量、全局的 extern 与
 * 跨源文件调用的函数原型。只在一个源文件里用到的保持 static，留在那个文件里。
 *
 * 由 d3d12probe.c、d3d12probe_core.c、d3d12probe_device.c、d3d12probe_usage.c 各包含一次；片段头
 * d3d12probe_<组>.h 仍由 d3d12probe.c 在原位置包含，不直接包含本头。d3d12probe.c 先包含 <initguid.h>
 * 再包含本头，所以 SDK 头里的 IID 与下面 DXCore 一节的 7 个 DEFINE_GUID 只在 d3d12probe.c 里给出定义，
 * 其余源文件见到的是 extern 声明。
 *
 * 次序是硬约束：先 <stdio.h>，再带 format 属性的 d12p_printf 原型，最后 #define printf d12p_printf。
 * 源文件第一个包含本头：不经这个宏的 printf 不走 d12p_printf，末行 RESULT 的 skip= 会少计
 * （d3d12probe_core.c 的 d12p_count_skip）。
 */
#ifndef D3D12PROBE_PRIV_H
#define D3D12PROBE_PRIV_H

#include <windows.h>
#include <dxgi.h>
#include <dxgi1_4.h> /* IDXGIFactory4::EnumWarpAdapter（-warp） */
#include <d3d12.h>   /* D3D12CreateDevice 与 CheckFeatureSupport */
#include <d3d12sdklayers.h> /* ID3D12InfoQueue、D3D12_MESSAGE 与 IID_ID3D12InfoQueue（-debuglayer） */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给），与 d3d11probe 相同 */
#endif
#include <d3dkmthk.h> /* D3DKMTOpenAdapterFromLuid / D3DKMTQueryAdapterInfo / D3DKMTCloseAdapter（gdi32 导出） */
#include <psapi.h>    /* K32GetProcessMemoryInfo：-device 建拆循环的私有内存，由 kernel32 导出 */
#include <tlhelp32.h> /* CreateToolhelp32Snapshot：列进程模块（kernel32 导出） */

/* ---- 标准输出按行写出（说明见 d3d12probe_core.c 同名一节） ---- */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
int
d12p_printf(const char *fmt, ...);
#define printf d12p_printf

typedef HRESULT (WINAPI *PfnD3D12CreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

/* ---- Agility SDK 运行时（导出与说明见 d3d12probe.c 同名一节） ---- */
#ifdef D12P_AGILITY
#define D12P_SDK_EXPORT_TEXT D12P_STR(D12P_AGILITY)
#define D12P_STR(x) D12P_STR2(x)
#define D12P_STR2(x) #x
#else
#define D12P_SDK_EXPORT_TEXT "none"
#endif

/* ---- DXCore：C 模式自带的接口定义 ----------------------------------------
 * 属性 InstanceLuid = 0 与四个属性 GUID、三个接口的 GUID 与虚表顺序取自 SDK 的
 * um\dxcore_interface.h（IDXCoreAdapter、IDXCoreAdapterList、IDXCoreAdapterFactory）。
 * 只定义槽位到被调用的最深一个为止。 */

DEFINE_GUID(D12P_IID_IDXCoreAdapterFactory, 0x78ee5945, 0xc36e, 0x4b13, 0xa6, 0x69, 0x00, 0x5d, 0xd1, 0x1c, 0x0f, 0x06);
DEFINE_GUID(D12P_IID_IDXCoreAdapterList, 0x526c7776, 0x40e9, 0x459b, 0xb7, 0x11, 0xf3, 0x2a, 0xd7, 0x6d, 0xfc, 0x28);
DEFINE_GUID(D12P_IID_IDXCoreAdapter, 0xf0db4c7f, 0xfe5a, 0x42a2, 0xbd, 0x62, 0xf2, 0xa6, 0xcf, 0x6f, 0xc8, 0x3e);
DEFINE_GUID(D12P_ATTR_D3D11_GRAPHICS, 0x8c47866b, 0x7583, 0x450d, 0xf0, 0xf0, 0x6b, 0xad, 0xa8, 0x95, 0xaf, 0x4b);
DEFINE_GUID(D12P_ATTR_D3D12_GRAPHICS, 0x0c9ece4d, 0x2f6e, 0x4f01, 0x8c, 0x96, 0xe8, 0x9e, 0x33, 0x1b, 0x47, 0xb1);
DEFINE_GUID(D12P_ATTR_D3D12_CORE_COMPUTE, 0x248e2800, 0xa793, 0x4724, 0xab, 0xaa, 0x23, 0xa6, 0xde, 0x1b, 0xe0, 0x90);
DEFINE_GUID(D12P_ATTR_D3D12_GENERIC_ML, 0xb71b0d41, 0x1088, 0x422f, 0xa2, 0x7c, 0x02, 0x50, 0xb7, 0xd3, 0xa9, 0x88);

#define D12P_DXC_PROP_INSTANCELUID 0u /* DXCoreAdapterProperty::InstanceLuid */

typedef struct D12P_DXC_ADAPTER_VTBL D12P_DXC_ADAPTER_VTBL;
typedef struct D12P_DXC_ADAPTER { D12P_DXC_ADAPTER_VTBL *lpVtbl; } D12P_DXC_ADAPTER;
struct D12P_DXC_ADAPTER_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_ADAPTER *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_ADAPTER *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_ADAPTER *);
   bool (STDMETHODCALLTYPE *IsValid)(D12P_DXC_ADAPTER *);
   bool (STDMETHODCALLTYPE *IsAttributeSupported)(D12P_DXC_ADAPTER *, REFGUID);
   bool (STDMETHODCALLTYPE *IsPropertySupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *GetProperty)(D12P_DXC_ADAPTER *, UINT32, size_t, void *);
   HRESULT (STDMETHODCALLTYPE *GetPropertySize)(D12P_DXC_ADAPTER *, UINT32, size_t *);
   bool (STDMETHODCALLTYPE *IsQueryStateSupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *QueryState)(D12P_DXC_ADAPTER *, UINT32, size_t, const void *, size_t, void *);
   bool (STDMETHODCALLTYPE *IsSetStateSupported)(D12P_DXC_ADAPTER *, UINT32);
   HRESULT (STDMETHODCALLTYPE *SetState)(D12P_DXC_ADAPTER *, UINT32, size_t, const void *, size_t, const void *);
   HRESULT (STDMETHODCALLTYPE *GetFactory)(D12P_DXC_ADAPTER *, REFIID, void **);
};

typedef struct D12P_DXC_LIST_VTBL D12P_DXC_LIST_VTBL;
typedef struct D12P_DXC_LIST { D12P_DXC_LIST_VTBL *lpVtbl; } D12P_DXC_LIST;
struct D12P_DXC_LIST_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_LIST *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_LIST *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_LIST *);
   HRESULT (STDMETHODCALLTYPE *GetAdapter)(D12P_DXC_LIST *, UINT32, REFIID, void **);
   UINT32 (STDMETHODCALLTYPE *GetAdapterCount)(D12P_DXC_LIST *);
   bool (STDMETHODCALLTYPE *IsStale)(D12P_DXC_LIST *);
   HRESULT (STDMETHODCALLTYPE *GetFactory)(D12P_DXC_LIST *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *Sort)(D12P_DXC_LIST *, UINT32, const UINT32 *);
   bool (STDMETHODCALLTYPE *IsAdapterPreferenceSupported)(D12P_DXC_LIST *, UINT32);
};

typedef struct D12P_DXC_FACTORY_VTBL D12P_DXC_FACTORY_VTBL;
typedef struct D12P_DXC_FACTORY { D12P_DXC_FACTORY_VTBL *lpVtbl; } D12P_DXC_FACTORY;
struct D12P_DXC_FACTORY_VTBL {
   HRESULT (STDMETHODCALLTYPE *QueryInterface)(D12P_DXC_FACTORY *, REFIID, void **);
   ULONG (STDMETHODCALLTYPE *AddRef)(D12P_DXC_FACTORY *);
   ULONG (STDMETHODCALLTYPE *Release)(D12P_DXC_FACTORY *);
   HRESULT (STDMETHODCALLTYPE *CreateAdapterList)(D12P_DXC_FACTORY *, UINT32, const GUID *, REFIID, void **);
   HRESULT (STDMETHODCALLTYPE *GetAdapterByLuid)(D12P_DXC_FACTORY *, const LUID *, REFIID, void **);
   bool (STDMETHODCALLTYPE *IsNotificationTypeSupported)(D12P_DXC_FACTORY *, UINT32);
   HRESULT (STDMETHODCALLTYPE *RegisterEventNotification)(D12P_DXC_FACTORY *, IUnknown *, UINT32,
                                                          void (*)(void), void *, UINT32 *);
   HRESULT (STDMETHODCALLTYPE *UnregisterEventNotification)(D12P_DXC_FACTORY *, UINT32);
};

/* dxcore.h 的声明带只有 C++ 能过的 template 重载，C 模式自带这一条（链接 dxcore.lib） */
HRESULT WINAPI DXCoreCreateAdapterFactory(REFIID riid, void **ppvFactory);

/* ---- DLL 装载通知（说明见 d3d12probe_core.c 同名一节） ---- */
typedef struct D12P_UNICODE_STRING {
   USHORT Length; /* 字节数，不含结尾 0 */
   USHORT MaximumLength;
   PWSTR Buffer;
} D12P_UNICODE_STRING;

typedef struct D12P_LDR_DLL_NOTIFICATION_DATA {
   ULONG Flags;
   const D12P_UNICODE_STRING *FullDllName;
   const D12P_UNICODE_STRING *BaseDllName;
   PVOID DllBase;
   PVOID SectionHandle;
} D12P_LDR_DLL_NOTIFICATION_DATA; /* 装载与卸载两个分支布局相同，按一个结构读 */

typedef void (CALLBACK *D12P_LDR_NOTIFICATION_CB)(ULONG reason, const D12P_LDR_DLL_NOTIFICATION_DATA *, void *);
typedef NTSTATUS (WINAPI *PfnLdrRegisterDllNotification)(ULONG, D12P_LDR_NOTIFICATION_CB, void *, void **);
typedef NTSTATUS (WINAPI *PfnLdrUnregisterDllNotification)(void *);

#define D12P_LDR_LOADED 1u
#define D12P_LDR_UNLOADED 2u
#define D12P_MAX_DLLNOTES 64 /* 一次建设备期间的记录上限，超出只记截断 */
#define D12P_NAME_LEN 260

typedef struct D12P_DLLNOTES {
   char names[D12P_MAX_DLLNOTES][D12P_NAME_LEN]; /* BaseDllName 的 UTF-8 */
   unsigned char kinds[D12P_MAX_DLLNOTES];       /* D12P_LDR_LOADED / D12P_LDR_UNLOADED */
   volatile LONG count;
   int truncated;
} D12P_DLLNOTES;

/* ---- 适配器表与输出的小工具（说明见 d3d12probe_core.c 同名一节） ---- */
#define D12P_MAX_AD 16

typedef struct D12P_ADAPTER {
   IDXGIAdapter1 *dxgi; /* 引用归本表，收尾统一释放 */
   LUID luid;
   char desc[512]; /* Description 的 UTF-8 */
   unsigned ven, dev;
   int software;
} D12P_ADAPTER;

/* ---- -only、-adapter、-coldcache、-fresh（说明见 d3d12probe.c 同名一节） ---- */
enum { D12P_PICK_ALL = 0, D12P_PICK_FIRST = 1, D12P_PICK_LUID = 2 };

/* ---- 决定期望的两项能力（说明见 d3d12probe_core.c 同名一节） ---- */
typedef struct D12P_DEVCAPS {
   HRESULT fl_hr;         /* D3D12_FEATURE_FEATURE_LEVELS 的返回值 */
   unsigned max_fl;       /* MaxSupportedFeatureLevel；查询失败时为 0 */
   HRESULT opt_hr;        /* D3D12_FEATURE_D3D12_OPTIONS 的返回值 */
   unsigned binding_tier; /* ResourceBindingTier；查询失败时为 0 */
   HRESULT opt19_hr;      /* D3D12_FEATURE_D3D12_OPTIONS19 的返回值 */
   unsigned custom_heap;  /* ComputeOnlyCustomHeapSupported；查询失败时为 0 */
} D12P_DEVCAPS;

/* ---- 按类型统计本进程的句柄（说明见 d3d12probe_core.c 同名一节） ---- */
#define D12P_HTYPE_MAX 48           /* 记录的类型数上限；更多的类型并入 "other" */
#define D12P_HTHREAD_MAX 64         /* 记录的线程句柄数上限；更多的只计入类型计数 */

typedef struct D12P_HTYPES {
   unsigned n;     /* t[] 中的类型数 */
   unsigned typed; /* 扫到的句柄数 */
   unsigned total; /* 扫描开始时 GetProcessHandleCount 的值 */
   struct {
      char name[32];
      unsigned count;
   } t[D12P_HTYPE_MAX];
   unsigned nthr; /* thr[] 中的线程句柄数 */
   struct {
      HANDLE h;  /* 句柄值 */
      DWORD tid; /* 句柄指向的线程 ID；句柄没有查询权限时为 0 */
   } thr[D12P_HTHREAD_MAX];
} D12P_HTYPES;

/* ---- 本进程的线程与起始地址（说明见 d3d12probe_core.c 同名一节） ---- */
#define D12P_THREAD_MAX 256         /* 记录的线程 ID 数上限 */

typedef struct D12P_THREADS {
   unsigned n;     /* tid[] 中的线程数 */
   unsigned total; /* 快照中本进程的线程数，超过上限时大于 n；取不到快照时为 0 */
   DWORD tid[D12P_THREAD_MAX];
} D12P_THREADS;

/* ---- 子测试的公共运行器（说明见 d3d12probe_core.c 同名一节） ---- */
/* 子测试能用到的、与设备同寿命的事实 */
typedef struct D12P_CTX {
   IDXGIAdapter1 *dxgi; /* 设备所在的适配器；引用归适配器表 */
   D12P_DEVCAPS caps;   /* 每台设备查一次；换新设备后重查 */
} D12P_CTX;

/* 一个子测试。两个入口填一个：不看能力与适配器的填 run，要看的填 run_ctx。 */
typedef struct D12P_SUBTEST {
   const char *name;
   void (*run)(unsigned idx, ID3D12Device *dev);
   void (*run_ctx)(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
} D12P_SUBTEST;

/* 一组子测试。gate 可为空；不为空时在设备建出后调用一次，返回 0 表示这个适配器上
 * 整组不运行（gate 自己写出原因行与各子测试的 SKIP 行）。 */
typedef struct D12P_GROUP {
   const D12P_SUBTEST *tests;
   unsigned n;
   int (*gate)(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
} D12P_GROUP;

/* ---- 全局：main 解析命令行写入的选项与组开关（定义在 d3d12probe.c） ---- */
extern const char *g_agility_path;
extern unsigned g_agility_ver;
extern int g_warp;
extern int g_device;
extern int g_devloop;
extern int g_mem;
extern int g_pso;
extern int g_queue;
extern int g_bind;
extern int g_cmd;
extern int g_compute;
extern int g_hang;
extern int g_tex;
extern int g_sm6;
extern int g_vcaps;
extern int g_vres;
extern int g_vdec;
extern int g_vhist;
extern int g_vdeclegacy;
extern int g_vdecjpeg;
extern int g_venc;
extern int g_vproc;
extern int g_vlut;
extern int g_vaux;
extern int g_bgp;
extern int g_core;
extern unsigned g_loop_n;
extern unsigned g_devloop_n;
extern const char *g_only;
extern int g_coldcache;
extern int g_adapter_pick;
extern uint32_t g_adapter_luid_hi, g_adapter_luid_lo;
extern int g_debuglayer;

/* ---- 全局（定义在 d3d12probe_core.c） ---- */
extern int g_skip;
extern wchar_t g_loader_core[MAX_PATH];
extern PfnLdrRegisterDllNotification g_ldr_register;
extern PfnLdrUnregisterDllNotification g_ldr_unregister;
extern D12P_ADAPTER g_ad[D12P_MAX_AD];
extern unsigned g_nad;
extern int g_pass, g_fail;
extern int g_test_reported;
extern const D3D_FEATURE_LEVEL g_req_levels[4];

/* ---- 函数（定义在 d3d12probe_core.c） ---- */
int
d12p_wants_local_core(void);

int
d12p_loader_core_is_system(void);

HRESULT WINAPI
d12p_create_device(IUnknown *adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void **out);

const char *
d12p_notes_list(const D12P_DLLNOTES *n, unsigned kind, char *out, size_t outsz);

int
d12p_only_want(const char *name);

int
d12p_only_any(const char *const *names, unsigned n);

int
d12p_only_check(const char *group, const char *(*name_at)(unsigned), unsigned n);

int
d12p_only_syntax_ok(const char *s);

void
d12p_w2u(const WCHAR *w, char *out, size_t outsz);

void
d12p_lower(char *s);

void
d12p_test(const char *name, int pass, const char *why);

void
d12p_test_skip(const char *name, unsigned idx, const char *reason);

void
d12p_only_skip(const char *const *names, unsigned n, unsigned idx);

void
d12p_proc_line(void);

void
d12p_devcaps(ID3D12Device *dev, D12P_DEVCAPS *caps);

int
d12p_caps_core_only(const D12P_DEVCAPS *caps);

int
d12p_caps_core_no_custom_heap(const D12P_DEVCAPS *caps);

unsigned
d12p_caps_tier(const D12P_DEVCAPS *caps);

HRESULT
d12p_highest_sm(ID3D12Device *dev, unsigned *out_max, unsigned *out_requested);

void
d12p_device_line(unsigned idx, const char *flname, ID3D12Device *dev);

void
d12p_time_init(void);

unsigned long long
d12p_ticks(void);

unsigned long long
d12p_us_since(unsigned long long t0);

HRESULT
d12p_create12(PfnD3D12CreateDevice create12, IUnknown *adapter, unsigned fl, D12P_DLLNOTES *notes,
              ID3D12Device **out_dev, unsigned long long *out_us);

unsigned long long
d12p_proc_ms(void);

void
d12p_proc_usage(unsigned *handles, unsigned long long *private_bytes);

void
d12p_handle_types(D12P_HTYPES *s);

void
d12p_htypes_diff(const D12P_HTYPES *a, const D12P_HTYPES *b, char *out, size_t cap);

void
d12p_threads(D12P_THREADS *s);

void
d12p_new_threads(const D12P_THREADS *ta, const D12P_HTYPES *ha, const D12P_THREADS *tb, const D12P_HTYPES *hb,
                 char *out, size_t cap);

void
d12p_buffer_desc(D3D12_RESOURCE_DESC *desc, UINT64 bytes, D3D12_RESOURCE_FLAGS flags);

HRESULT
d12p_buffer_create(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 bytes, D3D12_RESOURCE_FLAGS flags,
                   ID3D12Resource **out);

HRESULT
d12p_queue_create(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandQueue **out);

void
d12p_skip_line(const char *name, unsigned idx, unsigned long hr);

void
d12p_caps_line(unsigned idx, const D12P_DEVCAPS *caps);

HRESULT
d12p_debug_layer_open(void);

void
d12p_debug_layer_enable(void);

void
d12p_debug_drain(ID3D12Device *dev);

int
d12p_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group);

/* ---- 函数（定义在 d3d12probe_device.c） ---- */
int
d12p_device_mode(PfnD3D12CreateDevice create12);

int
d12p_devloop_mode(PfnD3D12CreateDevice create12);

int
d12p_enum_dxgi(void);

int
d12p_kmt_line(unsigned idx, const LUID *luid);

int
d12p_enum_dxcore(D12P_DXC_FACTORY *dcf, D12P_DXC_LIST *lists[4], HRESULT *hrs);

/* ---- 函数（定义在 d3d12probe_usage.c） ---- */
void
d12p_usage(void);

#endif /* D3D12PROBE_PRIV_H */
