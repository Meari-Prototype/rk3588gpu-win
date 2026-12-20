/*
 * ortdmlprobe：ONNX Runtime 的 DirectML 与 CPU 执行提供程序探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途：在内存里建一个 ONNX 图 Y = MatMul(X, W) + B（X 4×8、W 8×4、B 4，fp32），交给 ONNX
 * Runtime 的 CPU 执行提供程序与 DirectML 执行提供程序各运行一次，把 Y 与期望值逐位比对。
 * 两项子测试：ort_cpu、ort_dml。输入 X[r][c]=((8r+c)%7-3)/2、W[r][c]=((4r+c)%5-2)/4、
 * B=[0.5,-0.25,1.0,0.0]，Y 以 fp32 的位型写在程序里。生成式的乘积与部分和都是 2 的负幂的
 * 整数倍、绝对值很小，任何累加次序与是否用 FMA 都得出同一个值，判据是逐位相等，不是容差
 * 比较。程序另按生成式算一遍 Y 并与写死的位型核对，两者相符才说明两处写的是同一组数。
 *
 * 建图用 ONNX Runtime 的模型编辑接口（OrtModelEditorApi，1.22 起）：CreateModel、CreateGraph、
 * SetGraphInputs/SetGraphOutputs、AddInitializerToGraph、AddNodeToGraph、AddGraphToModel，
 * 再经 CreateSessionFromModel 建会话；不读外部的 .onnx 文件。载入的 ONNX Runtime 提供不了
 * 本程序编译时用的 C API 版本（24），或者没有模型编辑接口（只读的最小构建）时，两项子测试
 * 记 SKIP，并写出版本与原因。
 *
 * 入口全部动态取：用 LoadLibraryW 载入 onnxruntime.dll 后取 OrtGetApiBase，不链接
 * onnxruntime.lib。DirectML 的执行提供程序接口经 OrtApi::GetExecutionProviderApi("DML",
 * ORT_API_VERSION) 取。载入 ONNX Runtime 之前先按名字把 DirectML.dll 钉进进程，程序目录有
 * 这份时优先用它，于是 ONNX Runtime 之后自己按名字装载时拿到同一个模块；两份 DLL 的实际
 * 路径与文件版本都打印出来。
 *
 * 适配器：ort_dml 的设备号是 DXGI 枚举的序号（0 起）。ONNX Runtime 的设备号按
 * IDXGIFactory::EnumAdapters 的顺序解释（dml_provider_factory.h 的注释），本程序因此用
 * IDXGIFactory1::EnumAdapters1 枚举，序号与它一致。选法：给了 -luid 就按 LUID 选；否则取
 * 第一个有渲染能力（D3DKMT 的 KMTQAITYPE_ADAPTERTYPE 报 RenderSupported）、不是虚拟显示器
 * （IndirectDisplayDevice 为 0）、不是软件适配器的。不写死 0：本驱动在开发板上报出一个与
 * 本 GPU 同名同 ID 的虚拟显示器，序号在它前面。选中的序号与 LUID 都打印；会话建好后经
 * OrtDmlApi::GetDMLDevice 与 GetDMLCommandQueue 取实际 D3D12 设备的 LUID，与所选 LUID 对照，
 * 不一致时 ort_dml 记 FAIL（防止 DirectML 落到虚拟显示器上）。
 *
 * 输出：每步一行 ORTP-*，每项一行 TEST <名> PASS|FAIL|SKIP，末行
 * RESULT pass=<n> fail=<n> exit=<n>。每个 FAIL 与 SKIP 写出步骤与返回码或原因。
 * 不开窗口，不画到屏幕，不碰注册表。
 *
 * 用法：ortdmlprobe [-only cpu|dml] [-luid <高>:<低>] [-ort <onnxruntime.dll>] [-dml <DirectML.dll>] [-h]
 * 开发板上要把 onnxruntime.dll、onnxruntime_providers_shared.dll 与 DirectML.dll 复制到
 * ortdmlprobe.exe 所在目录，并设 RK_D3D12=1；要 11_0 等级时另设 RK_D3D12_LEVEL=11_0。
 */

#define COBJMACROS

#include <windows.h>
#include <winver.h>
#include <dxgi.h>
#include <d3d12.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS，windows.h 不给 */
#endif

#include <d3dkmthk.h>

#include "onnxruntime_c_api.h"
#include "dml_provider_factory.h"

/* 图与期望值：X 4×8、W 8×4、B 4，Y 4×4，都是 fp32。期望的 Y 是
 * [[0.375,-1.375,2.0,0.625],[-1.25,0.25,2.5,0.625],[0.625,1.0,2.125,-0.25],[1.625,0.875,0.875,-2.0]]
 * 的位型（按行优先）。 */
#define PROBE_ROWS 4
#define PROBE_INNER 8
#define PROBE_COLS 4

static const unsigned kExpectY[PROBE_ROWS * PROBE_COLS] = {
   0x3ec00000u, 0xbfb00000u, 0x40000000u, 0x3f200000u,
   0xbfa00000u, 0x3e800000u, 0x40200000u, 0x3f200000u,
   0x3f200000u, 0x3f800000u, 0x40080000u, 0xbe800000u,
   0x3fd00000u, 0x3f600000u, 0x3f600000u, 0xc0000000u,
};

static const char *const kInputName = "X";
static const char *const kOutputName = "Y";
static const char *const kWeightName = "W";
static const char *const kBiasName = "B";
static const char *const kProductName = "mm";

static const OrtApi *g_ort;
static const OrtModelEditorApi *g_editor;
static int g_pass;
static int g_fail;
static int g_fatal;

static float g_weight[PROBE_INNER * PROBE_COLS];
static float g_bias[PROBE_COLS];

/* ---- 标准输出按行写出 ---------------------------------------------------------
 * 开发板上探针的标准输出与驱动的日志进同一个管道。标准输出写进管道时 C 运行库整块缓冲，
 * 一行的中途可能被驱动的日志行插进来。格式串以换行结尾时刷新一次，一行输出一次写调用
 * 交给系统。 */
static int
OrtPrintf(const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   const int n = vprintf(fmt, ap);
   va_end(ap);
   const size_t len = strlen(fmt);
   if (len != 0 && fmt[len - 1] == '\n')
      fflush(stdout);
   return n;
}

#define printf OrtPrintf

static void
Utf8FromWide(const WCHAR *wide, char *out, size_t cap)
{
   out[0] = '\0';
   if (wide != NULL && cap > 1)
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, NULL, NULL);
   out[cap - 1] = '\0';
}

/* 打判定行：pass 大于 0 为 PASS，等于 0 为 FAIL（带原因），小于 0 为 SKIP（带原因）。 */
static void
ReportTest(const char *name, int pass, const char *why)
{
   if (pass > 0) {
      printf("TEST %-8s PASS\n", name);
      g_pass++;
   } else if (pass == 0) {
      printf("TEST %-8s FAIL %s\n", name, why);
      g_fail++;
   } else {
      printf("TEST %-8s SKIP %s\n", name, why);
   }
}

/* ONNX Runtime 的返回码：成功时返回 1；失败时写出步骤、错误码与原文并释放状态。 */
static int
OrtDone(OrtStatus *status, const char *step)
{
   if (status == NULL)
      return 1;
   printf("ORTP-ERROR step=%s code=%d msg=\"%s\"\n", step, (int)g_ort->GetErrorCode(status),
          g_ort->GetErrorMessage(status));
   g_ort->ReleaseStatus(status);
   return 0;
}

/* ---- 模块 ------------------------------------------------------------------- */

/* 打印模块的实际路径与文件版本。取不到版本时打印 missing 或 unknown，不改变判定。 */
static void
PrintModule(const char *name, HMODULE module)
{
   WCHAR wide[MAX_PATH] = L"";
   char path[MAX_PATH * 3];
   DWORD ignored = 0;
   DWORD size;
   void *block;
   VS_FIXEDFILEINFO *info = NULL;
   UINT info_len = 0;

   GetModuleFileNameW(module, wide, MAX_PATH);
   Utf8FromWide(wide, path, sizeof(path));
   printf("ORTP-MODULE name=%s path=\"%s\"", name, path);
   size = GetFileVersionInfoSizeW(wide, &ignored);
   if (size == 0) {
      printf(" version=missing");
   } else {
      block = malloc(size);
      if (block != NULL && GetFileVersionInfoW(wide, 0, size, block) &&
          VerQueryValueW(block, L"\\", (void **)&info, &info_len) && info != NULL) {
         printf(" version=%u.%u.%u.%u", (unsigned)HIWORD(info->dwFileVersionMS),
                (unsigned)LOWORD(info->dwFileVersionMS), (unsigned)HIWORD(info->dwFileVersionLS),
                (unsigned)LOWORD(info->dwFileVersionLS));
      } else {
         printf(" version=unknown");
      }
      free(block);
   }
   printf("\n");
}

/* 按名字载入一份 DLL：给了显式路径就用它；否则程序目录里有同名文件时先用它（与系统缺省的
 * 搜索次序一致，写出来是为了不依赖 SafeDllSearchMode 的设置），再退回按名字搜索。 */
static HMODULE
LoadRuntime(const WCHAR *explicit_path, const WCHAR *file_name)
{
   WCHAR exe[MAX_PATH] = L"";
   WCHAR beside[MAX_PATH + 64];
   WCHAR *slash;
   HMODULE module;

   if (explicit_path != NULL)
      return LoadLibraryW(explicit_path);
   GetModuleFileNameW(NULL, exe, MAX_PATH);
   slash = wcsrchr(exe, L'\\');
   if (slash != NULL) {
      *slash = L'\0';
      _snwprintf(beside, MAX_PATH + 64, L"%s\\%s", exe, file_name);
      beside[MAX_PATH + 63] = L'\0';
      if (GetFileAttributesW(beside) != INVALID_FILE_ATTRIBUTES) {
         module = LoadLibraryExW(beside, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
         if (module != NULL)
            return module;
         printf("ORTP-LOAD path=\"%ls\" error=%lu (falling back to the search path)\n", beside,
                (unsigned long)GetLastError());
      }
   }
   return LoadLibraryW(file_name);
}

/* ---- 适配器 ----------------------------------------------------------------- */

struct AdapterRow {
   LUID luid;
   char desc[256];
   unsigned vendor;
   unsigned device;
   int software;
   int render;
   int indirect;
};

/* 按 LUID 查适配器类型。返回是否查到（查询失败时 render 与 indirect 保持 -1）。 */
static int
QueryAdapterType(LUID luid, int *render, int *indirect)
{
   D3DKMT_OPENADAPTERFROMLUID open;
   D3DKMT_ADAPTERTYPE type;
   D3DKMT_QUERYADAPTERINFO query;
   D3DKMT_CLOSEADAPTER close;
   NTSTATUS status;

   *render = -1;
   *indirect = -1;
   memset(&open, 0, sizeof(open));
   open.AdapterLuid = luid;
   status = D3DKMTOpenAdapterFromLuid(&open);
   if (status != 0)
      return 0;
   memset(&type, 0, sizeof(type));
   memset(&query, 0, sizeof(query));
   query.hAdapter = open.hAdapter;
   query.Type = KMTQAITYPE_ADAPTERTYPE;
   query.pPrivateDriverData = &type;
   query.PrivateDriverDataSize = (UINT)sizeof(type);
   status = D3DKMTQueryAdapterInfo(&query);
   memset(&close, 0, sizeof(close));
   close.hAdapter = open.hAdapter;
   D3DKMTCloseAdapter(&close);
   if (status != 0)
      return 0;
   *render = type.RenderSupported ? 1 : 0;
   *indirect = type.IndirectDisplayDevice ? 1 : 0;
   return 1;
}

/* 枚举适配器，打印每个的序号（DXGI 序号，0 起）与属性，按规则选一个。返回选中的序号，
 * 没有时返回 -1。选中行的信息写到 chosen。 */
static int
ChooseAdapter(int luid_given, LUID want, struct AdapterRow *chosen)
{
   IDXGIFactory1 *factory = NULL;
   HRESULT hr;
   int result = -1;

   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr)) {
      printf("ORTP-ABORT reason=CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
      return -1;
   }
   for (unsigned i = 0; i < 16; i++) {
      IDXGIAdapter1 *adapter = NULL;
      DXGI_ADAPTER_DESC1 desc;
      struct AdapterRow row;
      char render[8] = "?";
      char indirect[8] = "?";

      hr = IDXGIFactory1_EnumAdapters1(factory, i, &adapter);
      if (hr == DXGI_ERROR_NOT_FOUND || FAILED(hr))
         break;
      memset(&desc, 0, sizeof(desc));
      if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc))) {
         printf("ORTP-ADAPTER index=%u error=GetDesc1\n", i);
         IDXGIAdapter1_Release(adapter);
         continue;
      }
      memset(&row, 0, sizeof(row));
      row.luid = desc.AdapterLuid;
      Utf8FromWide(desc.Description, row.desc, sizeof(row.desc));
      row.vendor = desc.VendorId;
      row.device = desc.DeviceId;
      row.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ? 1 : 0;
      QueryAdapterType(row.luid, &row.render, &row.indirect);
      if (row.render >= 0)
         snprintf(render, sizeof(render), "%d", row.render);
      if (row.indirect >= 0)
         snprintf(indirect, sizeof(indirect), "%d", row.indirect);
      printf("ORTP-ADAPTER index=%u luid=%x:%x desc=\"%s\" ven=0x%04x dev=0x%04x software=%d "
             "render=%s indirect=%s\n",
             i, (unsigned)row.luid.HighPart, (unsigned)row.luid.LowPart, row.desc, row.vendor,
             row.device, row.software, render, indirect);
      if (result < 0) {
         if (luid_given) {
            if (row.luid.HighPart == want.HighPart && row.luid.LowPart == want.LowPart) {
               result = (int)i;
               *chosen = row;
            }
         } else if (!row.software && row.render == 1 && row.indirect == 0) {
            result = (int)i;
            *chosen = row;
         }
      }
      IDXGIAdapter1_Release(adapter);
   }
   IDXGIFactory1_Release(factory);
   if (result < 0) {
      printf("ORTP-ABORT reason=no_adapter luid_requested=%d\n", luid_given ? 1 : 0);
      return -1;
   }
   printf("ORTP-DEVICE index=%d luid=%x:%x desc=\"%s\" reason=%s\n", result,
          (unsigned)chosen->luid.HighPart, (unsigned)chosen->luid.LowPart, chosen->desc,
          luid_given ? "luid" : "render_not_indirect");
   return result;
}

/* ---- 图与期望值 ------------------------------------------------------------- */

/* 按生成式填常量与输入。 */
static void
FillConstants(void)
{
   for (int r = 0; r < PROBE_INNER; r++)
      for (int c = 0; c < PROBE_COLS; c++)
         g_weight[r * PROBE_COLS + c] = (float)(((r * 4 + c) % 5) - 2) / 4.0f;
   g_bias[0] = 0.5f;
   g_bias[1] = -0.25f;
   g_bias[2] = 1.0f;
   g_bias[3] = 0.0f;
}

static void
FillInput(float *x)
{
   for (int r = 0; r < PROBE_ROWS; r++)
      for (int c = 0; c < PROBE_INNER; c++)
         x[r * PROBE_INNER + c] = (float)(((r * 8 + c) % 7) - 3) / 2.0f;
}

/* 按生成式算一遍 Y，与写死的位型对照。程序里的生成式与期望值脚本不一致时返回 0。 */
static int
SelfCheck(void)
{
   float x[PROBE_ROWS * PROBE_INNER];
   float y[PROBE_ROWS * PROBE_COLS];
   int ok = 1;

   FillInput(x);
   for (int r = 0; r < PROBE_ROWS; r++) {
      for (int c = 0; c < PROBE_COLS; c++) {
         float acc = 0.0f;
         for (int k = 0; k < PROBE_INNER; k++)
            acc += x[r * PROBE_INNER + k] * g_weight[k * PROBE_COLS + c];
         y[r * PROBE_COLS + c] = acc + g_bias[c];
      }
   }
   for (int i = 0; i < PROBE_ROWS * PROBE_COLS; i++) {
      unsigned bits;
      memcpy(&bits, &y[i], sizeof(bits));
      if (bits != kExpectY[i]) {
         printf("ORTP-SELFCHECK index=%d formula=0x%08x expect=0x%08x\n", i, bits, kExpectY[i]);
         ok = 0;
      }
   }
   printf("ORTP-SELFCHECK result=%s\n", ok ? "ok" : "mismatch");
   return ok;
}

/* 建一个只含值信息与形状的输入或输出。失败时打印并返回 NULL。 */
static OrtValueInfo *
MakeValueInfo(const char *name, const int64_t *dims, size_t dim_count)
{
   OrtTensorTypeAndShapeInfo *shape = NULL;
   OrtTypeInfo *type = NULL;
   OrtValueInfo *info = NULL;

   if (!OrtDone(g_ort->CreateTensorTypeAndShapeInfo(&shape), "CreateTensorTypeAndShapeInfo"))
      return NULL;
   if (!OrtDone(g_ort->SetTensorElementType(shape, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT),
                "SetTensorElementType"))
      goto done;
   if (!OrtDone(g_ort->SetDimensions(shape, dims, dim_count), "SetDimensions"))
      goto done;
   if (!OrtDone(g_editor->CreateTensorTypeInfo(shape, &type), "CreateTensorTypeInfo"))
      goto done;
   if (!OrtDone(g_editor->CreateValueInfo(name, type, &info), "CreateValueInfo"))
      info = NULL;
done:
   if (type != NULL)
      g_ort->ReleaseTypeInfo(type);
   if (shape != NULL)
      g_ort->ReleaseTensorTypeAndShapeInfo(shape);
   return info;
}

/* 一个已填好数据的初始量。失败时打印并返回 NULL。 */
static OrtValue *
MakeInitializer(const float *values, const int64_t *dims, size_t dim_count)
{
   OrtAllocator *allocator = NULL;
   OrtValue *value = NULL;
   float *destination = NULL;
   size_t count = 1;

   if (!OrtDone(g_ort->GetAllocatorWithDefaultOptions(&allocator), "GetAllocatorWithDefaultOptions"))
      return NULL;
   if (!OrtDone(g_ort->CreateTensorAsOrtValue(allocator, dims, dim_count,
                                              ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &value),
                "CreateTensorAsOrtValue")) {
      return NULL;
   }
   if (!OrtDone(g_ort->GetTensorMutableData(value, (void **)&destination), "GetTensorMutableData")) {
      g_ort->ReleaseValue(value);
      return NULL;
   }
   for (size_t i = 0; i < dim_count; i++)
      count *= (size_t)dims[i];
   memcpy(destination, values, count * sizeof(float));
   return value;
}

/* 一个算子节点。输出只有一个。失败时打印并返回 NULL。 */
static OrtNode *
MakeNode(const char *op, const char *node_name, const char *const *inputs, size_t input_count,
         const char *output)
{
   OrtNode *node = NULL;
   const char *outputs[1];

   outputs[0] = output;
   if (!OrtDone(g_editor->CreateNode(op, "", node_name, inputs, input_count, outputs, 1, NULL, 0,
                                    &node),
                "CreateNode"))
      return NULL;
   return node;
}

/* 建图：Y = MatMul(X, W) + B。成功返回模型，图的输入输出与初始量的所有权都交给模型。 */
static OrtModel *
BuildModel(void)
{
   static const int64_t kDimsX[2] = {PROBE_ROWS, PROBE_INNER};
   static const int64_t kDimsW[2] = {PROBE_INNER, PROBE_COLS};
   static const int64_t kDimsB[1] = {PROBE_COLS};
   static const int64_t kDimsY[2] = {PROBE_ROWS, PROBE_COLS};
   const char *const domains[1] = {""};
   int opsets[1] = {13};
   OrtModel *model = NULL;
   OrtGraph *graph = NULL;
   OrtValueInfo *info = NULL;
   OrtValue *tensor = NULL;
   OrtNode *node = NULL;
   const char *product_inputs[2];
   const char *sum_inputs[2];

   if (!OrtDone(g_editor->CreateModel(domains, opsets, 1, &model), "CreateModel"))
      goto fail;
   if (!OrtDone(g_editor->CreateGraph(&graph), "CreateGraph"))
      goto fail;

   info = MakeValueInfo(kInputName, kDimsX, 2);
   if (info == NULL)
      goto fail;
   if (!OrtDone(g_editor->SetGraphInputs(graph, &info, 1), "SetGraphInputs"))
      goto fail;
   info = NULL; /* 所有权已交给图 */

   info = MakeValueInfo(kOutputName, kDimsY, 2);
   if (info == NULL)
      goto fail;
   if (!OrtDone(g_editor->SetGraphOutputs(graph, &info, 1), "SetGraphOutputs"))
      goto fail;
   info = NULL;

   tensor = MakeInitializer(g_weight, kDimsW, 2);
   if (tensor == NULL)
      goto fail;
   if (!OrtDone(g_editor->AddInitializerToGraph(graph, kWeightName, tensor, false),
                "AddInitializerToGraph(W)"))
      goto fail;
   tensor = NULL;

   tensor = MakeInitializer(g_bias, kDimsB, 1);
   if (tensor == NULL)
      goto fail;
   if (!OrtDone(g_editor->AddInitializerToGraph(graph, kBiasName, tensor, false),
                "AddInitializerToGraph(B)"))
      goto fail;
   tensor = NULL;

   product_inputs[0] = kInputName;
   product_inputs[1] = kWeightName;
   node = MakeNode("MatMul", "matmul", product_inputs, 2, kProductName);
   if (node == NULL)
      goto fail;
   if (!OrtDone(g_editor->AddNodeToGraph(graph, node), "AddNodeToGraph(MatMul)"))
      goto fail;
   node = NULL;

   sum_inputs[0] = kProductName;
   sum_inputs[1] = kBiasName;
   node = MakeNode("Add", "add", sum_inputs, 2, kOutputName);
   if (node == NULL)
      goto fail;
   if (!OrtDone(g_editor->AddNodeToGraph(graph, node), "AddNodeToGraph(Add)"))
      goto fail;
   node = NULL;

   if (!OrtDone(g_editor->AddGraphToModel(model, graph), "AddGraphToModel"))
      goto fail;
   graph = NULL;
   return model;

fail:
   if (node != NULL)
      g_ort->ReleaseNode(node);
   if (tensor != NULL)
      g_ort->ReleaseValue(tensor);
   if (info != NULL)
      g_ort->ReleaseValueInfo(info);
   if (graph != NULL)
      g_ort->ReleaseGraph(graph);
   if (model != NULL)
      g_ort->ReleaseModel(model);
   return NULL;
}

/* ---- 运行一项 --------------------------------------------------------------- */

/* 取 DirectML 实际用的 D3D12 设备的 LUID，与所选适配器对照。返回 1 相符、0 不符、
 * -1 查不到（查不到只打印原因，不改变判定）。 */
static int
CheckDmlAdapter(const OrtDmlApi *dml_api, OrtSessionOptions *options, const LUID *want)
{
   IDMLDevice *dml_device = NULL;
   ID3D12CommandQueue *queue = NULL;
   ID3D12Device *device = NULL;
   LUID got;
   HRESULT hr;
   int match = -1;

   if (!OrtDone(dml_api->GetDMLDevice(options, &dml_device), "GetDMLDevice"))
      return -1;
   if (!OrtDone(dml_api->GetDMLCommandQueue(options, &queue), "GetDMLCommandQueue"))
      return -1;
   hr = ID3D12CommandQueue_GetDevice(queue, &IID_ID3D12Device, (void **)&device);
   if (SUCCEEDED(hr)) {
      ID3D12Device_GetAdapterLuid(device, &got);
      match = (got.HighPart == want->HighPart && got.LowPart == want->LowPart) ? 1 : 0;
      printf("ORTP-DML-LUID want=%x:%x actual=%x:%x match=%d\n", (unsigned)want->HighPart,
             (unsigned)want->LowPart, (unsigned)got.HighPart, (unsigned)got.LowPart, match);
      ID3D12Device_Release(device);
   } else {
      printf("ORTP-DML-LUID query=GetDevice hr=0x%08lx\n", (unsigned long)hr);
   }
   /* 命令队列与 DirectML 设备由会话持有，OrtDmlApi 的这两个取用函数不转交引用，
    * 这里不释放：释放会把会话的引用一起减掉，退出时崩溃。 */
   return match;
}

/* 跑一项子测试：建图、按执行提供程序建会话、跑一次、逐位比对 Y。 */
static void
RunOne(const char *name, int use_dml, OrtEnv *env, int device_index,
       const struct AdapterRow *chosen)
{
   static const int64_t kDimsX[2] = {PROBE_ROWS, PROBE_INNER};
   static const char *const input_names[1] = {kInputName};
   static const char *const output_names[1] = {kOutputName};
   const OrtDmlApi *dml_api = NULL;
   OrtModel *model = NULL;
   OrtSessionOptions *options = NULL;
   OrtSession *session = NULL;
   OrtMemoryInfo *memory = NULL;
   OrtValue *input = NULL;
   OrtValue *output = NULL;
   OrtTensorTypeAndShapeInfo *shape = NULL;
   float x[PROBE_ROWS * PROBE_INNER];
   float *got = NULL;
   size_t count = 0;
   int match = -1;
   char why[256] = "reason=unknown";
   int ok = 1;

   FillInput(x);
   model = BuildModel();
   if (model == NULL) {
      ReportTest(name, 0, "reason=model_build");
      return;
   }
   if (!OrtDone(g_ort->CreateSessionOptions(&options), "CreateSessionOptions")) {
      g_ort->ReleaseModel(model);
      ReportTest(name, 0, "reason=session_options");
      return;
   }
   if (use_dml) {
      if (!OrtDone(g_ort->GetExecutionProviderApi("DML", ORT_API_VERSION, (const void **)&dml_api),
                   "GetExecutionProviderApi(DML)")) {
         g_ort->ReleaseSessionOptions(options);
         g_ort->ReleaseModel(model);
         ReportTest(name, -1, "reason=dml_ep_unavailable (the loaded onnxruntime.dll has no DML provider)");
         return;
      }
      if (!OrtDone(dml_api->SessionOptionsAppendExecutionProvider_DML(options, device_index),
                   "SessionOptionsAppendExecutionProvider_DML")) {
         g_ort->ReleaseSessionOptions(options);
         g_ort->ReleaseModel(model);
         ReportTest(name, 0, "reason=dml_ep_append");
         return;
      }
   }
   if (!OrtDone(g_editor->CreateSessionFromModel(env, model, options, &session),
                "CreateSessionFromModel")) {
      g_ort->ReleaseSessionOptions(options);
      g_ort->ReleaseModel(model);
      ReportTest(name, 0, "reason=create_session");
      return;
   }
   g_ort->ReleaseModel(model);
   model = NULL;
   if (use_dml)
      match = CheckDmlAdapter(dml_api, options, &chosen->luid);

   if (!OrtDone(g_ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory),
                "CreateCpuMemoryInfo") ||
       !OrtDone(g_ort->CreateTensorWithDataAsOrtValue(memory, x, sizeof(x), kDimsX, 2,
                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input),
                "CreateTensorWithDataAsOrtValue")) {
      snprintf(why, sizeof(why), "reason=input_tensor");
      ok = 0;
   }
   if (ok && !OrtDone(g_ort->Run(session, NULL, input_names, (const OrtValue *const *)&input, 1,
                                 output_names, 1, &output),
                      "Run")) {
      snprintf(why, sizeof(why), "reason=run");
      ok = 0;
   }
   if (ok && (!OrtDone(g_ort->GetTensorTypeAndShape(output, &shape), "GetTensorTypeAndShape") ||
              !OrtDone(g_ort->GetTensorShapeElementCount(shape, &count),
                       "GetTensorShapeElementCount"))) {
      snprintf(why, sizeof(why), "reason=output_shape");
      ok = 0;
   } else if (ok && count != PROBE_ROWS * PROBE_COLS) {
      printf("ORTP-SHAPE ep=%s elements=%zu expect=%d\n", use_dml ? "dml" : "cpu", count,
             PROBE_ROWS * PROBE_COLS);
      snprintf(why, sizeof(why), "reason=output_shape elements=%zu", count);
      ok = 0;
   }
   if (ok && !OrtDone(g_ort->GetTensorMutableData(output, (void **)&got), "GetTensorMutableData")) {
      snprintf(why, sizeof(why), "reason=output_data");
      ok = 0;
   }
   if (ok) {
      printf("ORTP-Y ep=%s values=", use_dml ? "dml" : "cpu");
      for (int i = 0; i < PROBE_ROWS * PROBE_COLS; i++) {
         unsigned bits;
         memcpy(&bits, &got[i], sizeof(bits));
         printf("%s%g(0x%08x)", i == 0 ? "" : " ", got[i], bits);
         if (bits != kExpectY[i]) {
            printf("\nORTP-CHECK ep=%s index=%d want=0x%08x got=0x%08x value=%g\n",
                   use_dml ? "dml" : "cpu", i, kExpectY[i], bits, got[i]);
            snprintf(why, sizeof(why), "reason=value_mismatch index=%d", i);
            ok = 0;
         }
      }
      printf("\n");
   }
   if (ok && use_dml && match == 0) {
      snprintf(why, sizeof(why), "reason=dml_adapter_mismatch want=%x:%x",
               (unsigned)chosen->luid.HighPart, (unsigned)chosen->luid.LowPart);
      ok = 0;
   }
   if (ok)
      ReportTest(name, 1, "");
   else
      ReportTest(name, 0, why);

   if (shape != NULL)
      g_ort->ReleaseTensorTypeAndShapeInfo(shape);
   if (output != NULL)
      g_ort->ReleaseValue(output);
   if (input != NULL)
      g_ort->ReleaseValue(input);
   if (memory != NULL)
      g_ort->ReleaseMemoryInfo(memory);
   if (session != NULL)
      g_ort->ReleaseSession(session);
   if (options != NULL)
      g_ort->ReleaseSessionOptions(options);
}

/* ---- 入口 ------------------------------------------------------------------- */

static void
Usage(void)
{
   printf("ortdmlprobe: run Y = MatMul(X(4x8), W(8x4)) + B(4) in ONNX Runtime's CPU and DirectML\n"
          "             execution providers, and compare Y bitwise with the expected values.\n"
          "  -only cpu|dml       run only one of the two subtests (default: both)\n"
          "  -luid <high>:<low>  select the DXGI adapter with this LUID (hexadecimal)\n"
          "  -ort <path>         load this onnxruntime.dll (default: application directory, then system)\n"
          "  -dml <path>         load this DirectML.dll (default: application directory, then system)\n"
          "  -h                  print this text\n"
          "The DirectML device number is the DXGI ordinal of the selected adapter.\n"
          "No window is opened.\n");
}

static int
ParseLuid(const char *text, LUID *out)
{
   unsigned high;
   unsigned low;

   if (sscanf(text, "%x:%x", &high, &low) != 2)
      return 0;
   out->HighPart = (LONG)high;
   out->LowPart = (DWORD)low;
   return 1;
}

int
main(int argc, char **argv)
{
   const OrtApiBase *base = NULL;
   OrtEnv *env = NULL;
   HMODULE directml_module = NULL;
   HMODULE runtime_module = NULL;
   const WCHAR *directml_path = NULL;
   const WCHAR *runtime_path = NULL;
   WCHAR directml_path_buffer[MAX_PATH] = L"";
   WCHAR runtime_path_buffer[MAX_PATH] = L"";
   int run_cpu = 1;
   int run_dml = 1;
   int luid_given = 0;
   int device_index = -1;
   LUID want = {0, 0};
   struct AdapterRow chosen = {0};
   char arch[8];

   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
         Usage();
         return 0;
      } else if (strcmp(argv[i], "-only") == 0 && i + 1 < argc) {
         i++;
         if (strcmp(argv[i], "cpu") == 0) {
            run_dml = 0;
         } else if (strcmp(argv[i], "dml") == 0) {
            run_cpu = 0;
         } else {
            printf("ortdmlprobe: -only expects cpu or dml\n");
            return 2;
         }
      } else if (strcmp(argv[i], "-luid") == 0 && i + 1 < argc) {
         if (!ParseLuid(argv[++i], &want)) {
            printf("ortdmlprobe: -luid expects <high>:<low> in hexadecimal\n");
            return 2;
         }
         luid_given = 1;
      } else if (strcmp(argv[i], "-ort") == 0 && i + 1 < argc) {
         i++;
         if (MultiByteToWideChar(CP_ACP, 0, argv[i], -1, runtime_path_buffer, MAX_PATH) == 0) {
            printf("ortdmlprobe: cannot use the -ort path\n");
            return 2;
         }
         runtime_path = runtime_path_buffer;
      } else if (strcmp(argv[i], "-dml") == 0 && i + 1 < argc) {
         i++;
         if (MultiByteToWideChar(CP_ACP, 0, argv[i], -1, directml_path_buffer, MAX_PATH) == 0) {
            printf("ortdmlprobe: cannot use the -dml path\n");
            return 2;
         }
         directml_path = directml_path_buffer;
      } else {
         printf("ortdmlprobe: unknown argument '%s'\n", argv[i]);
         Usage();
         return 2;
      }
   }

#if defined(_M_IX86)
   strcpy(arch, "x86");
#else
   {
      SYSTEM_INFO system_info;
      GetSystemInfo(&system_info);
      strcpy(arch, system_info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64"
                                                                                     : "x64");
   }
#endif
   printf("ORTP-PROC pid=%lu arch=%s cpu=%d dml=%d\n", (unsigned long)GetCurrentProcessId(), arch,
          run_cpu, run_dml);

   FillConstants();

   /* DirectML 先从程序目录（或 -dml 给的路径）钉进进程，ONNX Runtime 之后按名字装载时
    * 拿到同一模块。 */
   directml_module = LoadRuntime(directml_path, L"DirectML.dll");
   if (directml_module == NULL)
      printf("ORTP-WARN reason=LoadLibraryW DirectML.dll error=%lu\n",
             (unsigned long)GetLastError());
   else
      PrintModule("DirectML.dll", directml_module);

   runtime_module = LoadRuntime(runtime_path, L"onnxruntime.dll");
   if (runtime_module == NULL) {
      printf("ORTP-ABORT reason=LoadLibraryW onnxruntime.dll error=%lu\n",
             (unsigned long)GetLastError());
      g_fatal = 1;
      goto done;
   }
   PrintModule("onnxruntime.dll", runtime_module);
   {
      typedef const OrtApiBase *(ORT_API_CALL * PfnOrtGetApiBase)(void);
      PfnOrtGetApiBase get_api_base =
         (PfnOrtGetApiBase)(void *)GetProcAddress(runtime_module, "OrtGetApiBase");
      if (get_api_base == NULL) {
         printf("ORTP-ABORT reason=GetProcAddress OrtGetApiBase\n");
         g_fatal = 1;
         goto done;
      }
      base = get_api_base();
   }
   printf("ORTP-ORT version=\"%s\" api=%u\n", base->GetVersionString(), (unsigned)ORT_API_VERSION);
   g_ort = base->GetApi(ORT_API_VERSION);
   if (g_ort == NULL) {
      printf("ORTP-ABORT reason=unsupported_api_version need=%u\n", (unsigned)ORT_API_VERSION);
      g_fatal = 1;
      goto done;
   }
   g_editor = g_ort->GetModelEditorApi();
   if (g_editor == NULL) {
      printf("ORTP-ABORT reason=no_model_editor_api\n");
      g_fatal = 1;
      goto done;
   }
   if (!SelfCheck()) {
      g_fatal = 1;
      goto done;
   }

   if (run_dml) {
      memset(&chosen, 0, sizeof(chosen));
      device_index = ChooseAdapter(luid_given, want, &chosen);
   }

   if (!OrtDone(g_ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "ortdmlprobe", &env), "CreateEnv")) {
      g_fatal = 1;
      goto done;
   }
   if (run_cpu)
      RunOne("ort_cpu", 0, env, -1, NULL);
   if (run_dml) {
      if (device_index < 0)
         ReportTest("ort_dml", -1, luid_given ? "reason=adapter_not_found" : "reason=no_adapter");
      else
         RunOne("ort_dml", 1, env, device_index, &chosen);
   }

done:
   if (g_fatal) {
      if (run_cpu)
         ReportTest("ort_cpu", -1, "reason=runtime_unavailable");
      if (run_dml)
         ReportTest("ort_dml", -1, "reason=runtime_unavailable");
   }
   if (env != NULL)
      g_ort->ReleaseEnv(env);
   printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail != 0 || g_fatal != 0) ? 1 : 0);
   return (g_fail != 0 || g_fatal != 0) ? 1 : 0;
}
