/*
 * gpu-win/mesa/tests/hmftprobe/hmfttest.c：最小测试 MFT，一个进程内 COM 类。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-ENC-HMFT
 *
 * 用途：查证没有优先级证书的硬件 MFT 能否被 Media Foundation 枚举与激活。本 DLL 只提供
 * COM 对象，注册与注销由 hmftprobe.exe 的 register、unregister 子命令完成（注册只有一条
 * 路径，并且可以带参数），所以不导出 DllRegisterServer。
 *
 * 对象实现 IMFTransform：
 *   - GetAttributes 返回一个属性仓，含 Media Foundation "Hardware MFTs"一页要求硬件 MFT
 *     在创建时设置的三项：MF_TRANSFORM_ASYNC = 1、MFT_ENUM_HARDWARE_URL_Attribute（与注册
 *     时的 URL 相同）、MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE = 1。
 *   - GetStreamLimits、GetStreamCount 按一个输入流、一个输出流回答。
 *   - 其余方法回 E_NOTIMPL。本对象不做编码，不使用 D3D，不发事件。
 *
 * 测试 CLSID 与友好名必须与 hmftprobe.c 里的同名常量相同。
 */
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>

/* 测试 CLSID {6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}，与 hmftprobe.c 的 HMFT_TEST_CLSID 相同。 */
DEFINE_GUID(HMFT_TEST_CLSID, 0x6f4fca6b, 0x708a, 0x4957, 0xb0, 0x7b, 0xb3, 0xc4, 0xc3, 0xed, 0x30, 0x70);

/* 友好名；上游前端把友好名同时用作 MFT_ENUM_HARDWARE_URL_Attribute 的值，这里照做。 */
static const WCHAR HmftTestName[] = L"gpu-win HMFT Test Encoder";

/* 模块级计数：活着的对象数与类工厂的 LockServer 计数，DllCanUnloadNow 据此回答。 */
static volatile LONG g_Objects;
static volatile LONG g_Locks;

typedef struct HMFT_TEST {
  IMFTransform Iface;
  volatile LONG Refs;
  IMFAttributes *Attrs;
} HMFT_TEST;

static HMFT_TEST *HtFrom(IMFTransform *This) { return CONTAINING_RECORD(This, HMFT_TEST, Iface); }

static HRESULT STDMETHODCALLTYPE HtQueryInterface(IMFTransform *This, REFIID riid, void **ppv)
{
  if (!ppv) return E_POINTER;
  if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IMFTransform)) {
    *ppv = This;
    IMFTransform_AddRef(This);
    return S_OK;
  }
  *ppv = NULL;
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE HtAddRef(IMFTransform *This)
{
  return (ULONG)InterlockedIncrement(&HtFrom(This)->Refs);
}

static ULONG STDMETHODCALLTYPE HtRelease(IMFTransform *This)
{
  HMFT_TEST *t = HtFrom(This);
  LONG n = InterlockedDecrement(&t->Refs);
  if (n == 0) {
    if (t->Attrs) IMFAttributes_Release(t->Attrs);
    HeapFree(GetProcessHeap(), 0, t);
    InterlockedDecrement(&g_Objects);
  }
  return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE HtGetStreamLimits(IMFTransform *This, DWORD *inMin, DWORD *inMax,
                                                   DWORD *outMin, DWORD *outMax)
{
  (void)This;
  if (!inMin || !inMax || !outMin || !outMax) return E_POINTER;
  *inMin = *inMax = *outMin = *outMax = 1;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE HtGetStreamCount(IMFTransform *This, DWORD *inCount, DWORD *outCount)
{
  (void)This;
  if (!inCount || !outCount) return E_POINTER;
  *inCount = *outCount = 1;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE HtGetStreamIDs(IMFTransform *This, DWORD a, DWORD *b, DWORD c, DWORD *d)
{
  (void)This; (void)a; (void)b; (void)c; (void)d;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetInputStreamInfo(IMFTransform *This, DWORD id, MFT_INPUT_STREAM_INFO *info)
{
  (void)This; (void)id; (void)info;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetOutputStreamInfo(IMFTransform *This, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
  (void)This; (void)id; (void)info;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetAttributes(IMFTransform *This, IMFAttributes **ppAttrs)
{
  HMFT_TEST *t = HtFrom(This);
  if (!ppAttrs) return E_POINTER;
  *ppAttrs = t->Attrs;
  IMFAttributes_AddRef(t->Attrs);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE HtGetStreamAttributes(IMFTransform *This, DWORD id, IMFAttributes **ppAttrs)
{
  (void)This; (void)id; (void)ppAttrs;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtDeleteInputStream(IMFTransform *This, DWORD id)
{
  (void)This; (void)id;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtAddInputStreams(IMFTransform *This, DWORD n, DWORD *ids)
{
  (void)This; (void)n; (void)ids;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetAvailableType(IMFTransform *This, DWORD id, DWORD index, IMFMediaType **ppType)
{
  (void)This; (void)id; (void)index; (void)ppType;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtSetType(IMFTransform *This, DWORD id, IMFMediaType *pType, DWORD flags)
{
  (void)This; (void)id; (void)pType; (void)flags;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetCurrentType(IMFTransform *This, DWORD id, IMFMediaType **ppType)
{
  (void)This; (void)id; (void)ppType;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetInputStatus(IMFTransform *This, DWORD id, DWORD *flags)
{
  (void)This; (void)id; (void)flags;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtGetOutputStatus(IMFTransform *This, DWORD *flags)
{
  (void)This; (void)flags;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtSetOutputBounds(IMFTransform *This, LONGLONG lo, LONGLONG hi)
{
  (void)This; (void)lo; (void)hi;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtProcessEvent(IMFTransform *This, DWORD id, IMFMediaEvent *ev)
{
  (void)This; (void)id; (void)ev;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtProcessMessage(IMFTransform *This, MFT_MESSAGE_TYPE msg, ULONG_PTR param)
{
  (void)This; (void)msg; (void)param;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtProcessInput(IMFTransform *This, DWORD id, IMFSample *sample, DWORD flags)
{
  (void)This; (void)id; (void)sample; (void)flags;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE HtProcessOutput(IMFTransform *This, DWORD flags, DWORD count,
                                                 MFT_OUTPUT_DATA_BUFFER *bufs, DWORD *status)
{
  (void)This; (void)flags; (void)count; (void)bufs; (void)status;
  return E_NOTIMPL;
}

/* 方法表的次序照 mftransform.h 的 IMFTransformVtbl。输入与输出两侧签名相同的方法共用一个实现。 */
static const IMFTransformVtbl HtVtbl = {
  HtQueryInterface, HtAddRef, HtRelease,
  HtGetStreamLimits, HtGetStreamCount, HtGetStreamIDs,
  HtGetInputStreamInfo, HtGetOutputStreamInfo,
  HtGetAttributes, HtGetStreamAttributes, HtGetStreamAttributes,
  HtDeleteInputStream, HtAddInputStreams,
  HtGetAvailableType, HtGetAvailableType,
  HtSetType, HtSetType,
  HtGetCurrentType, HtGetCurrentType,
  HtGetInputStatus, HtGetOutputStatus, HtSetOutputBounds,
  HtProcessEvent, HtProcessMessage, HtProcessInput, HtProcessOutput,
};

static HRESULT HtCreate(REFIID riid, void **ppv)
{
  HMFT_TEST *t = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*t));
  HRESULT hr;
  if (!t) return E_OUTOFMEMORY;
  t->Iface.lpVtbl = (IMFTransformVtbl *)&HtVtbl;
  t->Refs = 1;
  InterlockedIncrement(&g_Objects);
  hr = MFCreateAttributes(&t->Attrs, 3);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(t->Attrs, &MF_TRANSFORM_ASYNC, TRUE);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetString(t->Attrs, &MFT_ENUM_HARDWARE_URL_Attribute, HmftTestName);
  if (SUCCEEDED(hr)) hr = IMFAttributes_SetUINT32(t->Attrs, &MFT_SUPPORT_DYNAMIC_FORMAT_CHANGE, TRUE);
  if (SUCCEEDED(hr)) hr = IMFTransform_QueryInterface(&t->Iface, riid, ppv);
  /* 成功时 QueryInterface 已加一次引用，这里放掉创建时的那一次；失败时这一次放掉即销毁对象。 */
  IMFTransform_Release(&t->Iface);
  return hr;
}

/* 类工厂是静态对象，引用计数固定。 */
static HRESULT STDMETHODCALLTYPE CfQueryInterface(IClassFactory *This, REFIID riid, void **ppv)
{
  if (!ppv) return E_POINTER;
  if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) {
    *ppv = This;
    return S_OK;
  }
  *ppv = NULL;
  return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE CfAddRef(IClassFactory *This) { (void)This; return 2; }
static ULONG STDMETHODCALLTYPE CfRelease(IClassFactory *This) { (void)This; return 1; }

static HRESULT STDMETHODCALLTYPE CfCreateInstance(IClassFactory *This, IUnknown *outer, REFIID riid, void **ppv)
{
  (void)This;
  if (!ppv) return E_POINTER;
  *ppv = NULL;
  if (outer) return CLASS_E_NOAGGREGATION;
  return HtCreate(riid, ppv);
}

static HRESULT STDMETHODCALLTYPE CfLockServer(IClassFactory *This, BOOL lock)
{
  (void)This;
  if (lock) InterlockedIncrement(&g_Locks);
  else InterlockedDecrement(&g_Locks);
  return S_OK;
}

static const IClassFactoryVtbl CfVtbl = { CfQueryInterface, CfAddRef, CfRelease, CfCreateInstance, CfLockServer };
static IClassFactory g_Factory = { (IClassFactoryVtbl *)&CfVtbl };

HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv)
{
  if (!ppv) return E_POINTER;
  *ppv = NULL;
  if (!IsEqualCLSID(rclsid, &HMFT_TEST_CLSID)) return CLASS_E_CLASSNOTAVAILABLE;
  return IClassFactory_QueryInterface(&g_Factory, riid, ppv);
}

HRESULT STDAPICALLTYPE DllCanUnloadNow(void)
{
  return (g_Objects == 0 && g_Locks == 0) ? S_OK : S_FALSE;
}
