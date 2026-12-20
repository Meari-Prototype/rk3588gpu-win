/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_cache.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-CACH、D12-TEST-PGFX
 *
 * d3d12probe 的 -cache 组（文档 docs\d3d12\cache\ 与
 * docs\d3d12\testing\probe-graphics\）。本文件由 d3d12probe.c 在
 * d3d12probe_present.h 之后包含一次，不单独编译。用那里的判定与共用的小工具：
 * 设备与能力（D12P_CTX）、图形组共用的 11_0 运行器 d12p_gfx_run_group（适配器最高
 * 只到核心级时整组 SKIP）、换设备的 d12p_gfx_renew_device、渲染目标与命令列表
 * （d12p_draw_target_create、d12p_draw_pass_create、d12p_draw_begin、d12p_draw_copy、
 * d12p_draw_read、d12p_draw_want_tri）、缓冲与描述符堆（d12p_buffer_create、
 * d12p_bind_create、d12p_bind_starts、d12p_compute_uav）、根签名与着色器容器
 * （d12p_pso_open_rs、d12p_pso_fill_tables、d12p_gfx_fill_ia_rs、d12p_pso_container_ok、
 * d12p_compute_find、d12p_gfx_find）、执行与等待（d12p_cmd_execute_wait），以及与
 * D3D12 创建入口同样的"每个适配器只有一台设备"的处理（用 d12p_gfx_renew_device 换）。
 *
 * 做法（离屏，不建窗口）：
 *   第一半（-cache）：建 11_0 设备，查 ID3D12Device1 并用空内容建一个管线库
 *   （CreatePipelineLibrary(NULL, 0)）；建计算与图形两份管线状态（直接建），存进库
 *   （StorePipeline，两个名字），GetSerializedSize + Serialize 写成 %TEMP% 下的固定文件；
 *   再用这两份直接建的管线状态各跑一轮（计算派发 64 组读回 64 个双字、离屏画左上四分之
 *   一的四边形读回整张 64×64），字节存作参考。释放全部对象后用 d12p_gfx_renew_device
 *   换一台新设备（同一适配器上旧设备的引用先放完，见 d12p_group_device 的说明）。
 *   第二半（-cache 与 -cache -second 都做）：从该文件读回，用 ID3D12Device1 建库
 *   （CreatePipelineLibrary(blob, size)），LoadComputePipeline、LoadGraphicsPipeline 按
 *   同样的名字与同样的描述取回；再各跑一轮，与第一半的参考字节逐字节比对。
 *   -cache -second 只做第二半（文件由前一次运行留下，供跨进程核对）：没有同一进程里的
 *   直接建那一轮，因此读回按着色器的确定输出判（计算严格等于 i + 1，图形用与 -draw 的
 *   draw_tri 相同的逐像素期望、每通道容差 1），不比参考字节。
 *
 * 每项一行 "D12P-CACHE <项> PASS|FAIL"（项：library-create、pso-compute、pso-graphics、
 * store-compute、store-graphics、serialize、library-load、load-compute、load-graphics、
 * dispatch-readback、draw-readback），FAIL 带 hr 与一步；另打印库文件的路径与一次耗时行
 * （direct_us 是直接建两份管线状态的耗时，load_us 是建库与两份取回的耗时）。判定计入
 * RESULT 的 pass 与 fail。前面某项没成、后面的项做不了时按本程序其它组的 SKIP 惯例打
 * "TEST <项> SKIP a<idx> hr=… reason=…"，不判定、不计数（-cache -second 在没有库文件时
 * 整组这样 SKIP，reason=no_library，不当作失败）。
 *
 * 第二个子测试 cache_lib_stage_mismatch（只在 -cache 运行，-second 时 SKIP）：在新建的空库里
 * 以名字 "gs" 存一份带几何段的图形管线状态，以同名、去掉几何段的描述载入，再以原描述载入；
 * 明细行 "D12P-CACHE a<序号> test=cache_lib_stage_mismatch step=<步> hr=…"，判定行是
 * "TEST cache_lib_stage_mismatch PASS|FAIL"，判据见 d12p_cache_lib_stage 的说明。
 *
 * 第三至第五个子测试也只在 -cache 运行，-second 时各一行 SKIP（reason=second_mode_loads_file_only）：
 *   cache_lib_gts：在一个空库里以名字 patch_gs、tess、tess_gs、so、gs_so 存入 -gts 的五份图形
 *   管线状态（gts_patch_gs、gts_tess_quad、gts_tess_gs、gts_so_vs、gts_so_gs 的着色器与描述），
 *   序列化到内存，放掉库与五份管线状态，用这份数据建新库并同名同描述取回，各画一轮，按 -gts
 *   同名子测试的期望判（像素或流输出缓冲）。每种形状一行 "D12P-CACHE a<序号>
 *   test=cache_lib_gts shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>"，
 *   五种都通过才 "TEST cache_lib_gts PASS"。
 *   cache_lib_vinst：在一个空库里按 -x12 的四个同名项（vinst_two、vinst_mask、vinst_gs、
 *   vinst_samelayer）的着色器、视图位置与视口数建带视图实例化的管线状态（描述走流描述，
 *   与 -x12 建同类管线状态时逐字段相同），以同名存进库，序列化到内存后建新库并用
 *   ID3D12PipelineLibrary1::LoadPipeline 取回，各画一轮，按 -x12 同名项的逐层左右两半
 *   期望判。视图实例化层级 0 时四个形状各写一行 skip=<原因>，整项 SKIP。
 *   cache_cpso_tess_so：用 gts_so_ds（域段直接带流输出）建管线状态，GetCachedBlob 取数据，
 *   再以同一描述加 CachedPSO 建第二份，画一轮按 gts_so_ds 的期望判；一行 "D12P-CACHE a<序号>
 *   test=cache_cpso_tess_so blob=0x<8 位> bytes=<n> create=0x<8 位> judged=<n> mismatch=<m>"，
 *   判定行是 "TEST cache_cpso_tess_so PASS|FAIL"。运行时是否经管线库把 CachedPSO 交给驱动
 *   不由探针判（docs\d3d12\cache\cached-pso\platform.md 的推断），上板时由判据记成读数。
 *
 * 第六、第七个子测试也只在 -cache 运行，-second 时各一行 SKIP：
 *   cache_lib_mdb：在一个空库里按 -mesh 与 -dbt 的同名项存入三份形状——ms_tri（网格加像素）、
 *   as_ms（放大加网格加像素）与 dbt_occlusion（补空片元段：深度范围打开、没有像素段、没有
 *   渲染目标，期望 512 个遮挡采样）。三份的流描述与建那份管线状态时用的完全相同（网格的
 *   子对象集合照 d12p_mesh_pso_create、次序按子对象类型从小到大，补空片元段照
 *   d12p_dbt_pso），序列化到内存后建新库，用 ID3D12PipelineLibrary1::LoadPipeline 取回并
 *   各跑一轮。网格形状在 MeshShaderTier 为 0 时各写一行 skip=mesh_tier_0，补空片元段在
 *   DepthBoundsTestSupported 为 0 时写 skip=depth_bounds_unsupported；带放大或网格段的
 *   管线状态存得进、载不回（本机的运行时按不带这两段的描述比对，LoadPipeline 回
 *   E_INVALIDARG），这两种形状各写一行 skip=runtime_refuses_mesh_psos，不判失败。能跑的
 *   形状都通过才 PASS。每种形状一行 "D12P-CACHE a<序号> test=cache_lib_mdb shape=<名字>
 *   store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>"。
 *   cache_cpso_vmesh：用 vi_mesh（网格加视图实例化、两个视图、两层目标）的流描述建管线状态，
 *   GetCachedBlob 取数据，再以同一份流加 CachedPSO 建第二份，画一轮按 vi_mesh 的期望判；
 *   带网格段的这一份加 CachedPSO 时 CreatePipelineState 回 E_INVALIDARG（同一份带视图实例化
 *   的图形流加 CachedPSO 建得成），这一种按 SKIP reason=runtime_refuses_cached_mesh_psos
 *   记一行。一行 "D12P-CACHE a<序号> test=cache_cpso_vmesh blob=0x<8 位> bytes=<n>
 *   create=0x<8 位> judged=<n> mismatch=<m>"。
 *
 * WARP：库的格式由运行时自己实现，本组只核对流程与读回，不断言驱动的库字节。
 * 错误路径：CreatePipelineLibrary 与 Load*Pipeline 失败时打印 HRESULT 与该项 FAIL，不崩溃；
 * 库建不出时后面的项 SKIP，不判定。
 */
#ifndef D12PROBE_CACHE_H
#define D12PROBE_CACHE_H

#include <wchar.h>

/* 明细行前缀 */
#define D12P_CACHE_TAG "D12P-CACHE"

/* 库文件：%TEMP% 下的固定名字（跨进程核对用） */
static const WCHAR d12p_cache_file[] = L"d3d12probe_cache.pso";
/* 两份管线状态在库里的名字（StorePipeline 与 Load*Pipeline 用同一组） */
static const WCHAR d12p_cache_cs_name[] = L"cache_compute";
static const WCHAR d12p_cache_gfx_name[] = L"cache_graphics";

/* 读回的库文件上限：库只是一组已编好的管线状态的序列化，正常是几十 KiB */
#define D12P_CACHE_MAX_BYTES (16u * 1024u * 1024u)

/* 计算一轮：cs_table_typed 写 buf[id.x] = id.x + 1，派发 64 组、读回 64 个双字 */
#define D12P_CACHE_CS_ELEMENTS 64u
#define D12P_CACHE_CS_BYTES (D12P_CACHE_CS_ELEMENTS * 4u)
/* 图形一轮：与 -draw 的 draw_tri 同一张 64×64 的 R8G8B8A8_UNORM 目标 */
#define D12P_CACHE_DRAW_BYTES (D12P_DRAW_SIZE * D12P_DRAW_SIZE * D12P_DRAW_BPP)

static int g_cache;        /* -cache：管线库的存与取（-warp 时测 WARP） */
static int g_cache_second; /* -cache -second：只做载入一半，库文件由前一次运行留下 */

/* 第一半直接建的那一轮读回的字节，作第二半的参考；只有读回成功才置有参考 */
static unsigned char d12p_cache_cs_ref[D12P_CACHE_CS_BYTES];
static unsigned char d12p_cache_draw_ref[D12P_CACHE_DRAW_BYTES];
static int d12p_cache_have_cs_ref;
static int d12p_cache_have_draw_ref;

/* ---- 库文件 ------------------------------------------------------------------ */

/* %TEMP% 下的库文件路径。取不到临时目录时退到当前目录；放不下时写空路径。 */
static void
d12p_cache_path(WCHAR *path, size_t nchars)
{
   WCHAR dir[MAX_PATH + 1];
   DWORD len = GetTempPathW(MAX_PATH, dir);

   if (len == 0 || len >= (DWORD)MAX_PATH) {
      dir[0] = L'.';
      dir[1] = L'\0';
      len = 1;
   } else if (dir[len - 1] != L'\\') {
      dir[len++] = L'\\';
      dir[len] = L'\0';
   }
   const size_t nlen = wcslen(d12p_cache_file);
   if ((size_t)len + nlen < nchars) {
      memcpy(path, dir, (size_t)len * sizeof(WCHAR));
      memcpy(path + len, d12p_cache_file, (nlen + 1u) * sizeof(WCHAR));
   } else {
      path[0] = L'\0';
   }
}

/* 整块写文件；字节数不符也按失败 */
static HRESULT
d12p_cache_write_file(const WCHAR *path, const void *data, SIZE_T bytes)
{
   HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   DWORD written = 0;
   HRESULT hr;

   if (h == INVALID_HANDLE_VALUE)
      return HRESULT_FROM_WIN32(GetLastError());
   const BOOL ok = WriteFile(h, data, (DWORD)bytes, &written, NULL);
   hr = (ok && written == (DWORD)bytes) ? S_OK : (ok ? E_FAIL : HRESULT_FROM_WIN32(GetLastError()));
   CloseHandle(h);
   return hr;
}

/* 整块读文件；大小为零或超过上限按失败。出参 buf 由调用方 free。 */
static HRESULT
d12p_cache_read_file(const WCHAR *path, void **out, SIZE_T *out_bytes)
{
   HANDLE h;
   LARGE_INTEGER size;
   DWORD read = 0;
   HRESULT hr = E_FAIL;

   *out = NULL;
   *out_bytes = 0;
   h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
   if (h == INVALID_HANDLE_VALUE)
      return HRESULT_FROM_WIN32(GetLastError());
   if (!GetFileSizeEx(h, &size)) {
      hr = HRESULT_FROM_WIN32(GetLastError());
   } else if (size.QuadPart <= 0 || size.QuadPart > (LONGLONG)D12P_CACHE_MAX_BYTES) {
      hr = E_FAIL;
   } else {
      void *buf = malloc((size_t)size.QuadPart);

      if (buf == NULL) {
         hr = E_OUTOFMEMORY;
      } else {
         const BOOL ok = ReadFile(h, buf, (DWORD)size.QuadPart, &read, NULL);

         if (ok && read == (DWORD)size.QuadPart) {
            *out = buf;
            *out_bytes = (SIZE_T)size.QuadPart;
            hr = S_OK;
         } else {
            hr = ok ? E_FAIL : HRESULT_FROM_WIN32(GetLastError());
            free(buf);
         }
      }
   }
   CloseHandle(h);
   return hr;
}

/* 两个字节块的差异个数 */
static unsigned
d12p_cache_bytes_diff(const unsigned char *a, const unsigned char *b, unsigned n)
{
   unsigned d = 0;

   for (unsigned i = 0; i < n; i++)
      if (a[i] != b[i])
         d++;
   return d;
}

/* ---- 明细行 ------------------------------------------------------------------ */

/* 一项一行。PASS 计进 RESULT 的 pass；FAIL 记 fail 并写 hr 与 tail（tail 以空格开头或为空）。 */
static void
d12p_cache_item(const char *item, int pass, HRESULT hr, const char *tail)
{
   if (pass) {
      printf("%s %-17s PASS%s\n", D12P_CACHE_TAG, item, tail);
      g_pass++;
   } else {
      printf("%s %-17s FAIL hr=0x%08lx%s\n", D12P_CACHE_TAG, item, (unsigned long)hr, tail);
      g_fail++;
   }
}

/* 一项做不了：与其它组的 SKIP 行同形，不判定、不计数 */
static void
d12p_cache_skip(const char *item, unsigned idx, unsigned long hr, const char *reason)
{
   printf("TEST %-17s SKIP a%u hr=0x%08lx %s\n", item, idx, hr, reason);
}

/* ---- 两份管线状态 ------------------------------------------------------------ */

/* 两份管线状态与它们的描述。描述留到第二半：Load*Pipeline 要按同一份描述取回。 */
typedef struct D12P_CACHE_PSO {
   ID3D12RootSignature *rs_cs;
   ID3D12RootSignature *rs_gfx;
   ID3D12PipelineState *pso_cs;
   ID3D12PipelineState *pso_gfx;
   D3D12_COMPUTE_PIPELINE_STATE_DESC cs_desc;
   D3D12_GRAPHICS_PIPELINE_STATE_DESC gfx_desc;
} D12P_CACHE_PSO;

static void
d12p_cache_pso_free(D12P_CACHE_PSO *p)
{
   if (p->pso_gfx != NULL)
      p->pso_gfx->lpVtbl->Release(p->pso_gfx);
   if (p->pso_cs != NULL)
      p->pso_cs->lpVtbl->Release(p->pso_cs);
   if (p->rs_gfx != NULL)
      p->rs_gfx->lpVtbl->Release(p->rs_gfx);
   if (p->rs_cs != NULL)
      p->rs_cs->lpVtbl->Release(p->rs_cs);
   memset(p, 0, sizeof(*p));
}

/* 两份根签名：计算用一张 UAV 描述符表（1.1 版，与 -compute 的 compute_table 相同），
 * 图形用带输入汇编标志的空根签名（1.2 版，与 -draw 的 draw_tri 相同）。stage 写出失败
 * 发生的一步（d12p_pso_open_rs 自己写 serialize 或 create）。 */
static HRESULT
d12p_cache_rs_open(ID3D12Device *dev, D12P_CACHE_PSO *p, const char **stage)
{
   static const struct d12p_pso_span spans[1] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   D3D12_DESCRIPTOR_RANGE1 ranges[1];
   D3D12_ROOT_PARAMETER1 params[1];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *stage = "cs-rs";
   d12p_pso_fill_tables(ranges, params, 1u, spans, &ver);
   hr = d12p_pso_open_rs(dev, &ver, &p->rs_cs, stage);
   if (FAILED(hr) || p->rs_cs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "gfx-rs";
   d12p_gfx_fill_ia_rs(&ver);
   hr = d12p_pso_open_rs(dev, &ver, &p->rs_gfx, stage);
   if (FAILED(hr) || p->rs_gfx == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "ok";
   return S_OK;
}

/* 两份管线状态的描述。计算取 cs_table_typed（UAV 表，64 个元素）；图形取 gfx_input_vs 与
 * gfx_color_ps、一个 R8G8B8A8_UNORM 渲染目标、两元素输入布局、剔除关、深度关，与 -draw 的
 * draw_tri 逐字段相同（同一份描述才能让 LoadGraphicsPipeline 命中同一份）。
 * 调之前的根签名与描述都是空的。返回缺的着色器名；都有时返回 NULL。 */
static const char *
d12p_cache_desc_fill(D12P_CACHE_PSO *p)
{
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const struct d12p_pso_dxil *sh = d12p_compute_find("cs_table_typed");
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");

   if (!d12p_pso_container_ok(sh))
      return "cs_table_typed";
   if (!d12p_pso_container_ok(vs))
      return "gfx_input_vs";
   if (!d12p_pso_container_ok(ps))
      return "gfx_color_ps";
   memset(&p->cs_desc, 0, sizeof(p->cs_desc));
   p->cs_desc.pRootSignature = p->rs_cs;
   p->cs_desc.CS.pShaderBytecode = sh->bytes;
   p->cs_desc.CS.BytecodeLength = sh->size;
   p->cs_desc.NodeMask = 0;
   p->cs_desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

   memset(&p->gfx_desc, 0, sizeof(p->gfx_desc));
   p->gfx_desc.pRootSignature = p->rs_gfx;
   p->gfx_desc.VS.pShaderBytecode = vs->bytes;
   p->gfx_desc.VS.BytecodeLength = vs->size;
   p->gfx_desc.PS.pShaderBytecode = ps->bytes;
   p->gfx_desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&p->gfx_desc.BlendState);
   d12p_gfx_default_rasterizer(&p->gfx_desc.RasterizerState);
   d12p_gfx_default_depth_stencil(&p->gfx_desc.DepthStencilState);
   p->gfx_desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   p->gfx_desc.DepthStencilState.DepthEnable = FALSE;
   p->gfx_desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   p->gfx_desc.SampleMask = 0xFFFFFFFFu;
   p->gfx_desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   p->gfx_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p->gfx_desc.NumRenderTargets = 1;
   p->gfx_desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   p->gfx_desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   p->gfx_desc.SampleDesc.Count = 1;
   p->gfx_desc.SampleDesc.Quality = 0;
   p->gfx_desc.NodeMask = 0;
   p->gfx_desc.InputLayout.pInputElementDescs = elems;
   p->gfx_desc.InputLayout.NumElements = 2;
   p->gfx_desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return NULL;
}

/* ---- 库对象 ------------------------------------------------------------------ */

typedef struct D12P_CACHE_LIB {
   ID3D12Device1 *dev1;          /* 建库用的 ID3D12Device1 */
   ID3D12PipelineLibrary *lib;  /* 管线库 */
   void *blob;                   /* 序列化后的库内容（第二半是从文件读回的） */
   SIZE_T blob_bytes;
} D12P_CACHE_LIB;

static void
d12p_cache_lib_free(D12P_CACHE_LIB *l)
{
   if (l->lib != NULL)
      l->lib->lpVtbl->Release(l->lib);
   if (l->dev1 != NULL)
      l->dev1->lpVtbl->Release(l->dev1);
   if (l->blob != NULL)
      free(l->blob);
   memset(l, 0, sizeof(*l));
}

/* ---- 两轮运行 ---------------------------------------------------------------- */

/* 计算一轮：UAV 表绑 0 号描述符、派发 64 组、整块拷进回读堆，读回 D12P_CACHE_CS_BYTES 字节
 * 写进 out 并判每个双字是不是 i + 1（diff 写不符的个数）。tail 写失败的一步。 */
static HRESULT
d12p_cache_run_cs(ID3D12Device *dev, ID3D12RootSignature *rs, ID3D12PipelineState *pso,
                  unsigned char *out, unsigned *diff, char *tail, size_t tailsz)
{
   D12P_COMPUTE_PASS pass;
   ID3D12Resource *uav = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   SIZE_T cpu = 0;
   UINT64 gpu = 0;
   UINT inc = 0;
   D12P_CMD_RUN exec;
   HRESULT hr, close_hr = E_FAIL;
   void *mapped = NULL;
   D3D12_RANGE all = { 0, (SIZE_T)D12P_CACHE_CS_BYTES };
   D3D12_RANGE none = { 0, 0 };
   ID3D12GraphicsCommandList *cl;

   memset(&pass, 0, sizeof(pass));
   memset(&exec, 0, sizeof(exec));
   *diff = D12P_CACHE_CS_ELEMENTS;
   tail[0] = '\0';
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (FAILED(hr)) {
      snprintf(tail, tailsz, " stage=pass hr=0x%08lx", (unsigned long)hr);
      d12p_compute_pass_destroy(&pass);
      return hr;
   }
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_CACHE_CS_BYTES,
                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_CACHE_CS_BYTES,
                              D3D12_RESOURCE_FLAG_NONE, &rb);
   if (SUCCEEDED(hr))
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
   if (SUCCEEDED(hr) && heap != NULL) {
      d12p_bind_starts(heap, &cpu, &gpu);
      inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      if (inc == 0 || gpu == 0)
         hr = E_FAIL;
   }
   if (FAILED(hr)) {
      snprintf(tail, tailsz, " stage=buffer hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   d12p_compute_uav(dev, uav, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_CACHE_CS_ELEMENTS, 0u, 0u,
                    d12p_bind_slot(cpu, 0u, inc));

   cl = pass.list;

   d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   cl->lpVtbl->SetComputeRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(gpu, 0u, inc));
   cl->lpVtbl->Dispatch(cl, D12P_CACHE_CS_ELEMENTS, 1, 1);
   d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0, uav, 0, D12P_CACHE_CS_BYTES);
   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);

   if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
      hr = FAILED(close_hr) ? close_hr : E_FAIL;
      snprintf(tail, tailsz, " stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
               (unsigned long)exec.wait);
      goto done;
   }
   hr = rb->lpVtbl->Map(rb, 0, &all, &mapped);
   if (FAILED(hr) || mapped == NULL) {
      hr = FAILED(hr) ? hr : E_FAIL;
      snprintf(tail, tailsz, " stage=read hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   memcpy(out, mapped, (size_t)D12P_CACHE_CS_BYTES);
   *diff = 0;
   for (unsigned i = 0; i < D12P_CACHE_CS_ELEMENTS; i++)
      if (((const UINT32 *)mapped)[i] != (UINT32)i + 1u)
         (*diff)++;
   rb->lpVtbl->Unmap(rb, 0, &none);
   mapped = NULL;
   hr = S_OK;

done:
   if (mapped != NULL && rb != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   d12p_compute_pass_destroy(&pass);
   return hr;
}

/* 把回读缓冲里的 64×64 按行拷进 out（行距取布局里的 RowPitch） */
static HRESULT
d12p_cache_capture(const D12P_DRAW_TARGET *t, unsigned char *out)
{
   D3D12_RANGE all = { 0, (SIZE_T)t->total };
   D3D12_RANGE none = { 0, 0 };
   void *p = NULL;
   HRESULT hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);

   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      memcpy(out + (size_t)y * D12P_DRAW_SIZE * D12P_DRAW_BPP,
             (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                (SIZE_T)y * t->fp.Footprint.RowPitch,
             (size_t)D12P_DRAW_SIZE * D12P_DRAW_BPP);
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, &none);
   return S_OK;
}

/* 图形一轮：与 -draw 的 draw_tri 同一组顶点与同一张目标，画六个顶点，拷回读堆。judged 与
 * mismatch 是逐像素期望（d12p_draw_want_tri，每通道容差 1）的结果，out 是整张的原始字节。 */
static HRESULT
d12p_cache_run_draw(ID3D12Device *dev, ID3D12RootSignature *rs, ID3D12PipelineState *pso,
                    unsigned char *out, unsigned *judged, unsigned *mismatch, char *tail, size_t tailsz)
{
   static const float verts[6][5] = {
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f },
   };
   D12P_DRAW_TARGET t;
   D12P_DRAW_PASS pass;
   ID3D12Resource *vb = NULL;
   const char *stage = "";
   D12P_CMD_RUN exec;
   HRESULT hr, close_hr = E_FAIL;
   ID3D12GraphicsCommandList *cl;
   D3D12_VERTEX_BUFFER_VIEW vbv;

   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(&exec, 0, sizeof(exec));
   *judged = 0;
   *mismatch = 0;
   tail[0] = '\0';
   hr = d12p_draw_target_create(dev, &t, &stage);
   if (SUCCEEDED(hr))
      hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr))
      hr = d12p_draw_upload(dev, verts, (UINT64)sizeof(verts), &vb);
   if (FAILED(hr)) {
      snprintf(tail, tailsz, " stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      goto done;
   }

   cl = pass.list;
   vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

   d12p_draw_begin(cl, &t, rs, pso);
   cl->lpVtbl->ClearRenderTargetView(cl, t.rtv, d12p_draw_clear_color, 0, NULL);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
   d12p_draw_copy(cl, &t);
   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
   if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
      hr = FAILED(close_hr) ? close_hr : E_FAIL;
      snprintf(tail, tailsz, " stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
               (unsigned long)exec.wait);
      goto done;
   }
   hr = d12p_draw_read(&t, d12p_draw_want_tri, judged, mismatch);
   if (SUCCEEDED(hr))
      hr = d12p_cache_capture(&t, out);
   if (FAILED(hr))
      snprintf(tail, tailsz, " stage=read hr=0x%08lx", (unsigned long)hr);

done:
   d12p_draw_pass_destroy(&pass);
   d12p_draw_target_destroy(&t);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
   return hr;
}

/* ---- 一个子测试：两半 -------------------------------------------------------- */

/* 第一半没成时给第二半的项打 SKIP；reason 是原因 */
static void
d12p_cache_skip_load(unsigned idx, unsigned long hr, const char *reason)
{
   d12p_cache_skip("library-load", idx, hr, reason);
   d12p_cache_skip("load-compute", idx, hr, reason);
   d12p_cache_skip("load-graphics", idx, hr, reason);
   d12p_cache_skip("dispatch-readback", idx, hr, reason);
   d12p_cache_skip("draw-readback", idx, hr, reason);
}

static void
d12p_cache_one(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_CACHE_PSO p;
   D12P_CACHE_LIB l;
   WCHAR path[MAX_PATH + 1];
   char path_txt[MAX_PATH * 2];
   unsigned char got_cs[D12P_CACHE_CS_BYTES];
   unsigned char got_draw[D12P_CACHE_DRAW_BYTES];
   char tail[192];
   char why[128];
   const char *stage = "";
   const char *skip_reason = "reason=no_library";
   unsigned long long us_direct_cs = 0, us_direct_gfx = 0, us_load_cs = 0, us_load_gfx = 0, us_lib = 0;
   unsigned cs_diff = D12P_CACHE_CS_ELEMENTS, judged = 0, mismatch = 0, ref_diff = 0;
   int cs_ok, draw_ok, skip_load = 0;
   HRESULT hr;

   (void)ctx;
   memset(&p, 0, sizeof(p));
   memset(&l, 0, sizeof(l));
   memset(got_cs, 0, sizeof(got_cs));
   memset(got_draw, 0, sizeof(got_draw));
   memset(tail, 0, sizeof(tail));
   why[0] = '\0';
   d12p_cache_path(path, sizeof(path) / sizeof(path[0]));
   d12p_w2u(path, path_txt, sizeof(path_txt));
   printf("%s file path=\"%s\" mode=%s\n", D12P_CACHE_TAG, path_txt, g_cache_second ? "second" : "store+load");

   /* ---- 第一半：建库、建两份管线状态、存与序列化、直接建的一轮取参考 ---- */
   if (!g_cache_second) {
      /* 运行时里的管线库对象：先查 ID3D12Device1，再用空内容建一个空库 */
      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&(l.dev1));
      if (SUCCEEDED(hr) && l.dev1 != NULL)
         hr = l.dev1->lpVtbl->CreatePipelineLibrary(l.dev1, NULL, 0, &IID_ID3D12PipelineLibrary,
                                                    (void **)&(l.lib));
      else if (SUCCEEDED(hr))
         hr = E_NOINTERFACE;
      if (SUCCEEDED(hr) && l.lib == NULL)
         hr = E_FAIL;
      d12p_cache_item("library-create", SUCCEEDED(hr) && l.lib != NULL, hr, "");
      if (FAILED(hr) || l.lib == NULL) {
         d12p_cache_skip("pso-compute", idx, (unsigned long)hr, "reason=no_library");
         d12p_cache_skip("pso-graphics", idx, (unsigned long)hr, "reason=no_library");
         d12p_cache_skip("store-compute", idx, (unsigned long)hr, "reason=no_library");
         d12p_cache_skip("store-graphics", idx, (unsigned long)hr, "reason=no_library");
         d12p_cache_skip("serialize", idx, (unsigned long)hr, "reason=no_library");
         skip_reason = "reason=no_library";
         skip_load = 1;
         goto after_store;
      }

      hr = d12p_cache_rs_open(dev, &p, &stage);
      if (FAILED(hr)) {
         snprintf(tail, sizeof(tail), " stage=%s", stage);
         d12p_cache_item("pso-compute", 0, hr, tail);
         d12p_cache_item("pso-graphics", 0, hr, tail);
         d12p_cache_skip("store-compute", idx, (unsigned long)hr, "reason=no_pso");
         d12p_cache_skip("store-graphics", idx, (unsigned long)hr, "reason=no_pso");
         d12p_cache_skip("serialize", idx, (unsigned long)hr, "reason=no_pso");
         skip_reason = "reason=no_pso";
         skip_load = 1;
         goto after_store;
      }
      {
         const char *missing = d12p_cache_desc_fill(&p);

         if (missing != NULL) {
            snprintf(tail, sizeof(tail), " shader=%s", missing);
            d12p_cache_item("pso-compute", 0, E_FAIL, tail);
            d12p_cache_item("pso-graphics", 0, E_FAIL, tail);
            d12p_cache_skip("store-compute", idx, (unsigned long)E_FAIL, "reason=no_shader");
            d12p_cache_skip("store-graphics", idx, (unsigned long)E_FAIL, "reason=no_shader");
            d12p_cache_skip("serialize", idx, (unsigned long)E_FAIL, "reason=no_shader");
            skip_reason = "reason=no_shader";
            skip_load = 1;
            goto after_store;
         }
      }

      /* 直接建的两份管线状态（第一半的耗时就是这里） */
      unsigned long long t0 = d12p_ticks();

      stage = "cs-pso";
      hr = dev->lpVtbl->CreateComputePipelineState(dev, &p.cs_desc, &IID_ID3D12PipelineState,
                                                   (void **)&(p.pso_cs));
      us_direct_cs = d12p_us_since(t0);
      if (SUCCEEDED(hr) && p.pso_cs == NULL)
         hr = E_FAIL;
      snprintf(tail, sizeof(tail), " us=%llu", us_direct_cs);
      d12p_cache_item("pso-compute", SUCCEEDED(hr) && p.pso_cs != NULL, hr,
                      (SUCCEEDED(hr) && p.pso_cs != NULL) ? tail : "");
      if (FAILED(hr) && p.pso_cs != NULL) {
         p.pso_cs->lpVtbl->Release(p.pso_cs);
         p.pso_cs = NULL;
      }

      t0 = d12p_ticks();
      stage = "gfx-pso";
      hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &p.gfx_desc, &IID_ID3D12PipelineState,
                                                    (void **)&(p.pso_gfx));
      us_direct_gfx = d12p_us_since(t0);
      if (SUCCEEDED(hr) && p.pso_gfx == NULL)
         hr = E_FAIL;
      snprintf(tail, sizeof(tail), " us=%llu", us_direct_gfx);
      d12p_cache_item("pso-graphics", SUCCEEDED(hr) && p.pso_gfx != NULL, hr,
                      (SUCCEEDED(hr) && p.pso_gfx != NULL) ? tail : "");
      if (FAILED(hr) && p.pso_gfx != NULL) {
         p.pso_gfx->lpVtbl->Release(p.pso_gfx);
         p.pso_gfx = NULL;
      }

      /* 存进库：两份各一项 */
      hr = p.pso_cs != NULL ? l.lib->lpVtbl->StorePipeline(l.lib, d12p_cache_cs_name, p.pso_cs) : E_FAIL;
      if (p.pso_cs == NULL)
         d12p_cache_skip("store-compute", idx, (unsigned long)hr, "reason=no_pso");
      else
         d12p_cache_item("store-compute", SUCCEEDED(hr), hr, "");
      hr = p.pso_gfx != NULL ? l.lib->lpVtbl->StorePipeline(l.lib, d12p_cache_gfx_name, p.pso_gfx) : E_FAIL;
      if (p.pso_gfx == NULL)
         d12p_cache_skip("store-graphics", idx, (unsigned long)hr, "reason=no_pso");
      else
         d12p_cache_item("store-graphics", SUCCEEDED(hr), hr, "");

      /* 序列化到 %TEMP% 下的文件（一项） */
      if (p.pso_cs == NULL || p.pso_gfx == NULL) {
         hr = E_FAIL;
         d12p_cache_skip("serialize", idx, (unsigned long)hr, "reason=no_pso");
         skip_reason = "reason=no_pso";
         skip_load = 1;
         goto after_store;
      }
      const SIZE_T blob_bytes = l.lib->lpVtbl->GetSerializedSize(l.lib);

      if (blob_bytes == 0 || blob_bytes > (SIZE_T)D12P_CACHE_MAX_BYTES) {
         hr = E_FAIL;
         snprintf(tail, sizeof(tail), " bytes=%llu", (unsigned long long)blob_bytes);
         d12p_cache_item("serialize", 0, hr, tail);
      } else {
         l.blob = malloc((size_t)blob_bytes);
         hr = l.blob != NULL ? l.lib->lpVtbl->Serialize(l.lib, l.blob, blob_bytes) : E_OUTOFMEMORY;
         if (SUCCEEDED(hr))
            hr = d12p_cache_write_file(path, l.blob, blob_bytes);
         l.blob_bytes = blob_bytes;
         snprintf(tail, sizeof(tail), " bytes=%llu", (unsigned long long)blob_bytes);
         d12p_cache_item("serialize", SUCCEEDED(hr) && l.blob != NULL, hr,
                         (SUCCEEDED(hr) && l.blob != NULL) ? tail : "");
      }
      if (FAILED(hr)) {
         skip_reason = "reason=no_file";
         skip_load = 1;
         goto after_store;
      }

      /* 直接建的两份各跑一轮，字节留下作第二半的参考（不单独判定） */
      if (SUCCEEDED(d12p_cache_run_cs(dev, p.rs_cs, p.pso_cs, d12p_cache_cs_ref, &cs_diff, why,
                                      sizeof(why))))
         d12p_cache_have_cs_ref = 1;
      else
         printf("%s direct=cache_compute hr=0x%08lx%s\n", D12P_CACHE_TAG, (unsigned long)E_FAIL, why);
      if (SUCCEEDED(d12p_cache_run_draw(dev, p.rs_gfx, p.pso_gfx, d12p_cache_draw_ref, &judged, &mismatch,
                                        why, sizeof(why))))
         d12p_cache_have_draw_ref = 1;
      else
         printf("%s direct=cache_graphics hr=0x%08lx%s\n", D12P_CACHE_TAG, (unsigned long)E_FAIL, why);
   }

after_store:
   /* 第一半的对象先全部放完，再换设备：同一适配器上旧设备的引用没放完时
    * D3D12CreateDevice 拿到的是旧设备（见 d12p_group_device 的说明）。 */
   if (!g_cache_second) {
      d12p_cache_pso_free(&p);
      d12p_cache_lib_free(&l);
      if (!skip_load) {
         char why_renew[168];

         if (d12p_gfx_renew_device(d12p_gfx_runner.create12, idx, d12p_gfx_runner.ctx,
                                   d12p_gfx_runner.dev, "cache_store", "cache_load", 1, why_renew,
                                   sizeof(why_renew))) {
            dev = *d12p_gfx_runner.dev;
         } else {
            skip_reason = "reason=no_device";
            skip_load = 1;
         }
      }
   }

   /* ---- 第二半：从文件建库、两份取回、各跑一轮与参考比 ---- */
   if (skip_load) {
      d12p_cache_skip_load(idx, (unsigned long)E_FAIL, skip_reason);
      return;
   }

   hr = d12p_cache_read_file(path, &l.blob, &l.blob_bytes);
   if (FAILED(hr)) {
      snprintf(tail, sizeof(tail), " bytes=0");
      d12p_cache_item("library-load", 0, hr, tail);
      d12p_cache_skip_load(idx, (unsigned long)hr, "reason=no_file");
      d12p_cache_lib_free(&l);
      return;
   }
   {
      unsigned long long t0 = d12p_ticks();

      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&(l.dev1));
      if (SUCCEEDED(hr) && l.dev1 != NULL)
         hr = l.dev1->lpVtbl->CreatePipelineLibrary(l.dev1, l.blob, l.blob_bytes, &IID_ID3D12PipelineLibrary,
                                                    (void **)&(l.lib));
      else if (SUCCEEDED(hr))
         hr = E_NOINTERFACE;
      if (SUCCEEDED(hr) && l.lib == NULL)
         hr = E_FAIL;
      us_lib = d12p_us_since(t0);
      snprintf(tail, sizeof(tail), " bytes=%llu us=%llu", (unsigned long long)l.blob_bytes, us_lib);
      d12p_cache_item("library-load", SUCCEEDED(hr) && l.lib != NULL, hr,
                      (SUCCEEDED(hr) && l.lib != NULL) ? tail : "");
   }
   if (FAILED(hr) || l.lib == NULL) {
      d12p_cache_skip("load-compute", idx, (unsigned long)hr, "reason=no_library");
      d12p_cache_skip("load-graphics", idx, (unsigned long)hr, "reason=no_library");
      d12p_cache_skip("dispatch-readback", idx, (unsigned long)hr, "reason=no_library");
      d12p_cache_skip("draw-readback", idx, (unsigned long)hr, "reason=no_library");
      d12p_cache_lib_free(&l);
      return;
   }

   hr = d12p_cache_rs_open(dev, &p, &stage);
   if (FAILED(hr)) {
      snprintf(tail, sizeof(tail), " stage=%s", stage);
      d12p_cache_item("load-compute", 0, hr, tail);
      d12p_cache_skip("load-graphics", idx, (unsigned long)hr, "reason=no_rs");
      d12p_cache_skip("dispatch-readback", idx, (unsigned long)hr, "reason=no_rs");
      d12p_cache_skip("draw-readback", idx, (unsigned long)hr, "reason=no_rs");
      d12p_cache_pso_free(&p);
      d12p_cache_lib_free(&l);
      return;
   }
   {
      const char *missing = d12p_cache_desc_fill(&p);

      if (missing != NULL) {
         snprintf(tail, sizeof(tail), " shader=%s", missing);
         d12p_cache_item("load-compute", 0, E_FAIL, tail);
         d12p_cache_skip("load-graphics", idx, (unsigned long)E_FAIL, "reason=no_shader");
         d12p_cache_skip("dispatch-readback", idx, (unsigned long)E_FAIL, "reason=no_shader");
         d12p_cache_skip("draw-readback", idx, (unsigned long)E_FAIL, "reason=no_shader");
         d12p_cache_pso_free(&p);
         d12p_cache_lib_free(&l);
         return;
      }
   }

   /* 两份取回：名字与描述都要与存进去时相同才会命中；耗时就是载入那一半的耗时 */
   unsigned long long t_load = d12p_ticks();

   hr = l.lib->lpVtbl->LoadComputePipeline(l.lib, d12p_cache_cs_name, &p.cs_desc,
                                           &IID_ID3D12PipelineState, (void **)&(p.pso_cs));
   us_load_cs = d12p_us_since(t_load);
   if (SUCCEEDED(hr) && p.pso_cs == NULL)
      hr = E_FAIL;
   snprintf(tail, sizeof(tail), " us=%llu", us_load_cs);
   d12p_cache_item("load-compute", SUCCEEDED(hr) && p.pso_cs != NULL, hr,
                   (SUCCEEDED(hr) && p.pso_cs != NULL) ? tail : "");
   if (FAILED(hr) && p.pso_cs != NULL) {
      p.pso_cs->lpVtbl->Release(p.pso_cs);
      p.pso_cs = NULL;
   }

   t_load = d12p_ticks();
   hr = l.lib->lpVtbl->LoadGraphicsPipeline(l.lib, d12p_cache_gfx_name, &p.gfx_desc,
                                            &IID_ID3D12PipelineState, (void **)&(p.pso_gfx));
   us_load_gfx = d12p_us_since(t_load);
   if (SUCCEEDED(hr) && p.pso_gfx == NULL)
      hr = E_FAIL;
   snprintf(tail, sizeof(tail), " us=%llu", us_load_gfx);
   d12p_cache_item("load-graphics", SUCCEEDED(hr) && p.pso_gfx != NULL, hr,
                   (SUCCEEDED(hr) && p.pso_gfx != NULL) ? tail : "");
   if (FAILED(hr) && p.pso_gfx != NULL) {
      p.pso_gfx->lpVtbl->Release(p.pso_gfx);
      p.pso_gfx = NULL;
   }

   printf("%s timing direct_compute_us=%llu direct_graphics_us=%llu library_us=%llu load_compute_us=%llu "
          "load_graphics_us=%llu\n",
          D12P_CACHE_TAG, us_direct_cs, us_direct_gfx, us_lib, us_load_cs, us_load_gfx);

   /* 计算轮：-cache 与直接建的参考逐字节相同；-second 没有同一进程的参考，按 i + 1 判 */
   if (p.pso_cs == NULL) {
      d12p_cache_skip("dispatch-readback", idx, (unsigned long)E_FAIL, "reason=no_pso");
   } else {
      why[0] = '\0';
      hr = d12p_cache_run_cs(dev, p.rs_cs, p.pso_cs, got_cs, &cs_diff, why, sizeof(why));
      if (SUCCEEDED(hr) && cs_diff == 0 && d12p_cache_have_cs_ref)
         ref_diff = d12p_cache_bytes_diff(d12p_cache_cs_ref, got_cs, D12P_CACHE_CS_BYTES);
      cs_ok = SUCCEEDED(hr) && cs_diff == 0 &&
              (g_cache_second || (d12p_cache_have_cs_ref && ref_diff == 0));
      if (g_cache_second)
         snprintf(tail, sizeof(tail), " diff=%u ref=- %s", cs_diff, why);
      else
         snprintf(tail, sizeof(tail), " diff=%u ref=%u %s", cs_diff, ref_diff, why);
      d12p_cache_item("dispatch-readback", cs_ok, hr, tail);
   }

   /* 图形轮：同上；类似 -draw 的逐像素期望（每通道容差 1），-cache 另比参考字节 */
   if (p.pso_gfx == NULL) {
      d12p_cache_skip("draw-readback", idx, (unsigned long)E_FAIL, "reason=no_pso");
   } else {
      why[0] = '\0';
      hr = d12p_cache_run_draw(dev, p.rs_gfx, p.pso_gfx, got_draw, &judged, &mismatch, why, sizeof(why));
      if (SUCCEEDED(hr) && judged > 0 && mismatch == 0 && d12p_cache_have_draw_ref)
         ref_diff = d12p_cache_bytes_diff(d12p_cache_draw_ref, got_draw, D12P_CACHE_DRAW_BYTES);
      draw_ok = SUCCEEDED(hr) && judged > 0 && mismatch == 0 &&
                (g_cache_second || (d12p_cache_have_draw_ref && ref_diff == 0));
      if (g_cache_second)
         snprintf(tail, sizeof(tail), " judged=%u mismatch=%u ref=- %s", judged, mismatch, why);
      else
         snprintf(tail, sizeof(tail), " judged=%u mismatch=%u ref=%u %s", judged, mismatch, ref_diff, why);
      d12p_cache_item("draw-readback", draw_ok, hr, tail);
   }

   d12p_cache_pso_free(&p);
   d12p_cache_lib_free(&l);
}

/* ---- 段组成不同的载入 -------------------------------------------------------- */

/* 带几何段的管线状态在库里的名字 */
static const WCHAR d12p_cache_gs_name[] = L"gs";
#define D12P_CACHE_STAGE_TEST "cache_lib_stage_mismatch"

/* 一步的明细行：步名、HRESULT 与对象是否建出 */
static void
d12p_cache_stage_line(unsigned idx, const char *step, HRESULT hr, const void *obj)
{
   printf("%s a%u test=%s step=%s hr=0x%08lx object=%s\n", D12P_CACHE_TAG, idx, D12P_CACHE_STAGE_TEST, step,
          (unsigned long)hr, obj != NULL ? "present" : "null");
}

/* cache_lib_stage_mismatch：在新建的空库里以名字 "gs" 存一份带几何段的图形管线状态（顶点
 * gfx_input_vs、几何 gfx_geom_gs、像素 gfx_color_ps，其余字段与 cache_graphics 相同），再
 * 以同一名字、去掉几何段的描述 LoadGraphicsPipeline，最后以同一名字、原描述再载入一次。
 *
 * 判定：
 *   - 去掉几何段的载入：两种适配器都收 E_INVALIDARG 与 S_OK。LoadGraphicsPipeline 的文档
 *     写明描述与库里的数据不符时返回 E_INVALIDARG；名字表与描述的核对在 D3D12 运行时一侧，
 *     运行时按这一条拒绝时不调用驱动（驱动日志里这一步没有带库引用的建管线调用）。返回
 *     S_OK 时，取回的管线状态画一轮，结果须与同一描述直接建的管线状态画的一轮逐字节相同，
 *     并满足 draw_tri 的逐像素期望（库里的段不得被换用到不同段组成的管线状态里）。其它返回
 *     码判失败。
 *   - 原描述的再次载入：不论上一步返回哪一种，两种适配器都要 S_OK。
 * -second 只核对跨进程的库文件，这一项不运行。 */
static void
d12p_cache_lib_stage(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const struct d12p_pso_dxil *gs = d12p_gfx_find("gfx_geom_gs");
   const int software = g_ad[idx - 1u].software;
   D12P_CACHE_PSO p;
   ID3D12Device1 *dev1 = NULL;
   ID3D12PipelineLibrary *lib = NULL;
   ID3D12PipelineState *pso_gs = NULL, *pso_direct = NULL, *pso_load = NULL, *pso_reload = NULL;
   D3D12_GRAPHICS_PIPELINE_STATE_DESC gs_desc;
   unsigned char ref[D12P_CACHE_DRAW_BYTES];
   unsigned char got[D12P_CACHE_DRAW_BYTES];
   const char *stage = "";
   const char *outcome = "";
   char tail[192];
   char why[256] = "";
   unsigned judged = 0, mismatch = 0, ref_diff = 0;
   HRESULT hr, hr_load = E_FAIL, hr_reload = E_FAIL;
   int ok = 0;

   (void)ctx;
   memset(&p, 0, sizeof(p));
   if (g_cache_second) {
      d12p_test_skip(D12P_CACHE_STAGE_TEST, idx, "second_mode_loads_file_only");
      return;
   }

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&dev1);
   if (SUCCEEDED(hr) && dev1 != NULL)
      hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, NULL, 0, &IID_ID3D12PipelineLibrary, (void **)&lib);
   else if (SUCCEEDED(hr))
      hr = E_NOINTERFACE;
   d12p_cache_stage_line(idx, "library", hr, lib);
   if (FAILED(hr) || lib == NULL) {
      snprintf(why, sizeof(why), "a%u step=library hr=0x%08lx", idx, (unsigned long)hr);
      goto done;
   }
   hr = d12p_cache_rs_open(dev, &p, &stage);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "a%u step=rs stage=%s hr=0x%08lx", idx, stage, (unsigned long)hr);
      goto done;
   }
   {
      const char *missing = d12p_cache_desc_fill(&p);

      if (missing == NULL && !d12p_pso_container_ok(gs))
         missing = "gfx_geom_gs";
      if (missing != NULL) {
         snprintf(why, sizeof(why), "a%u step=shader shader=%s", idx, missing);
         goto done;
      }
   }
   /* 带几何段的描述：去掉几何段之后与 p.gfx_desc 逐字段相同 */
   gs_desc = p.gfx_desc;
   gs_desc.GS.pShaderBytecode = gs->bytes;
   gs_desc.GS.BytecodeLength = gs->size;

   hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &gs_desc, &IID_ID3D12PipelineState, (void **)&pso_gs);
   d12p_cache_stage_line(idx, "pso_gs", hr, pso_gs);
   if (FAILED(hr) || pso_gs == NULL) {
      snprintf(why, sizeof(why), "a%u step=pso_gs hr=0x%08lx", idx, (unsigned long)hr);
      goto done;
   }
   hr = lib->lpVtbl->StorePipeline(lib, d12p_cache_gs_name, pso_gs);
   d12p_cache_stage_line(idx, "store_gs", hr, pso_gs);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "a%u step=store_gs hr=0x%08lx", idx, (unsigned long)hr);
      goto done;
   }

   /* 参考：同一份去掉几何段的描述直接建、画一轮 */
   hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &p.gfx_desc, &IID_ID3D12PipelineState,
                                                 (void **)&pso_direct);
   d12p_cache_stage_line(idx, "pso_direct", hr, pso_direct);
   if (FAILED(hr) || pso_direct == NULL) {
      snprintf(why, sizeof(why), "a%u step=pso_direct hr=0x%08lx", idx, (unsigned long)hr);
      goto done;
   }
   tail[0] = '\0';
   hr = d12p_cache_run_draw(dev, p.rs_gfx, pso_direct, ref, &judged, &mismatch, tail, sizeof(tail));
   printf("%s a%u test=%s step=draw_direct hr=0x%08lx judged=%u mismatch=%u%s\n", D12P_CACHE_TAG, idx,
          D12P_CACHE_STAGE_TEST, (unsigned long)hr, judged, mismatch, tail);
   if (FAILED(hr) || judged == 0 || mismatch != 0) {
      snprintf(why, sizeof(why), "a%u step=draw_direct hr=0x%08lx judged=%u mismatch=%u", idx,
               (unsigned long)hr, judged, mismatch);
      goto done;
   }

   /* 同名、去掉几何段的描述载入 */
   hr_load = lib->lpVtbl->LoadGraphicsPipeline(lib, d12p_cache_gs_name, &p.gfx_desc, &IID_ID3D12PipelineState,
                                               (void **)&pso_load);
   d12p_cache_stage_line(idx, "load_without_gs", hr_load, pso_load);
   if (hr_load == S_OK && pso_load != NULL) {
      tail[0] = '\0';
      judged = 0;
      mismatch = 0;
      hr = d12p_cache_run_draw(dev, p.rs_gfx, pso_load, got, &judged, &mismatch, tail, sizeof(tail));
      if (SUCCEEDED(hr))
         ref_diff = d12p_cache_bytes_diff(ref, got, D12P_CACHE_DRAW_BYTES);
      printf("%s a%u test=%s step=draw_loaded hr=0x%08lx judged=%u mismatch=%u ref=%u%s\n", D12P_CACHE_TAG, idx,
             D12P_CACHE_STAGE_TEST, (unsigned long)hr, judged, mismatch, ref_diff, tail);
      if (FAILED(hr) || judged == 0 || mismatch != 0 || ref_diff != 0) {
         snprintf(why, sizeof(why), "a%u step=draw_loaded hr=0x%08lx judged=%u mismatch=%u ref=%u", idx,
                  (unsigned long)hr, judged, mismatch, ref_diff);
         goto done;
      }
      outcome = "compiled_without_gs";
   } else if (hr_load == E_INVALIDARG && pso_load == NULL) {
      outcome = "rejected_as_documented";
   } else {
      snprintf(why, sizeof(why), "a%u step=load_without_gs hr=0x%08lx object=%s software=%d want=S_OK|E_INVALIDARG",
               idx, (unsigned long)hr_load, pso_load != NULL ? "present" : "null", software);
      goto done;
   }

   /* 同名、原描述再载入 */
   hr_reload = lib->lpVtbl->LoadGraphicsPipeline(lib, d12p_cache_gs_name, &gs_desc, &IID_ID3D12PipelineState,
                                                 (void **)&pso_reload);
   d12p_cache_stage_line(idx, "load_with_gs", hr_reload, pso_reload);
   if (hr_reload != S_OK || pso_reload == NULL) {
      snprintf(why, sizeof(why), "a%u step=load_with_gs hr=0x%08lx object=%s want=S_OK", idx,
               (unsigned long)hr_reload, pso_reload != NULL ? "present" : "null");
      goto done;
   }
   ok = 1;

done:
   printf("%s a%u test=%s software=%d load_without_gs=0x%08lx load_with_gs=0x%08lx outcome=%s\n", D12P_CACHE_TAG,
          idx, D12P_CACHE_STAGE_TEST, software, (unsigned long)hr_load, (unsigned long)hr_reload,
          ok ? outcome : "fail");
   d12p_test(D12P_CACHE_STAGE_TEST, ok, why);
   if (pso_reload != NULL)
      pso_reload->lpVtbl->Release(pso_reload);
   if (pso_load != NULL)
      pso_load->lpVtbl->Release(pso_load);
   if (pso_direct != NULL)
      pso_direct->lpVtbl->Release(pso_direct);
   if (pso_gs != NULL)
      pso_gs->lpVtbl->Release(pso_gs);
   d12p_cache_pso_free(&p);
   if (lib != NULL)
      lib->lpVtbl->Release(lib);
   if (dev1 != NULL)
      dev1->lpVtbl->Release(dev1);
}

/* ---- 带几何、细分或流输出的图形管线状态经管线库存取 -------------------------- */

/* 五份形状在库里的名字。明细行的 shape= 用同一组名字（去掉引号），与 -gts 的子测试名
 * 之间的对应见各自的注释。 */
static const WCHAR d12p_cache_gts_patch_gs_name[] = L"patch_gs";
static const WCHAR d12p_cache_gts_tess_name[] = L"tess";
static const WCHAR d12p_cache_gts_tess_gs_name[] = L"tess_gs";
static const WCHAR d12p_cache_gts_so_name[] = L"so";
static const WCHAR d12p_cache_gts_gs_so_name[] = L"gs_so";

/* gts_patch_gs 的输入布局与流输出声明，与 -gts 的同名项相同：一个 24 字节的顶点
 * （POSITION 的 xy 与 COLOR 的 rgba），流输出按位置 xy、间隔、颜色 rgba 排成 24 字节。 */
static const D3D12_INPUT_ELEMENT_DESC d12p_cache_gts_patch_elems[2] = {
   { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
};
static const D3D12_INPUT_LAYOUT_DESC d12p_cache_gts_patch_layout = { d12p_cache_gts_patch_elems, 2 };
static const D3D12_SO_DECLARATION_ENTRY d12p_cache_gts_patch_so_decl[2] = {
   { 0, "SV_Position", 0, 0, 2, 0 },
   { 0, "COLOR", 0, 0, 4, 0 },
};
static const UINT d12p_cache_gts_patch_so_strides[1] = { 24 };
static const D3D12_STREAM_OUTPUT_DESC d12p_cache_gts_patch_so = {
   d12p_cache_gts_patch_so_decl, 2, d12p_cache_gts_patch_so_strides, 1, D3D12_SO_NO_RASTERIZED_STREAM,
};

/* gts_so_vs 的流输出声明：位置 xy、一个间隔、TEXCOORD0 的 yzw，24 字节。 */
static const D3D12_SO_DECLARATION_ENTRY d12p_cache_gts_so_vs_decl[3] = {
   { 0, "SV_Position", 0, 0, 2, 0 },
   { 0, NULL, 0, 0, 1, 0 },
   { 0, "TEXCOORD", 0, 1, 3, 0 },
};
static const UINT d12p_cache_gts_so_vs_strides[1] = { 24 };
static const D3D12_STREAM_OUTPUT_DESC d12p_cache_gts_so_vs = {
   d12p_cache_gts_so_vs_decl, 3, d12p_cache_gts_so_vs_strides, 1, 0,
};

/* gts_so_gs 的流输出声明：两条流各一块缓冲，TEXCOORD0 步长 16、TEXCOORD1 步长 8。 */
static const D3D12_SO_DECLARATION_ENTRY d12p_cache_gts_so_gs_decl[2] = {
   { 0, "TEXCOORD", 0, 0, 4, 0 },
   { 1, "TEXCOORD", 1, 0, 2, 1 },
};
static const UINT d12p_cache_gts_so_gs_strides[2] = { 16, 8 };
static const D3D12_STREAM_OUTPUT_DESC d12p_cache_gts_so_gs = {
   d12p_cache_gts_so_gs_decl, 2, d12p_cache_gts_so_gs_strides, 2, 0,
};

/* gts_so_ds 的流输出声明：域段的 TEXCOORD0 四个分量，步长 16。 */
static const D3D12_SO_DECLARATION_ENTRY d12p_cache_gts_so_ds_decl[1] = {
   { 0, "TEXCOORD", 0, 0, 4, 0 },
};
static const UINT d12p_cache_gts_so_ds_strides[1] = { 16 };
static const D3D12_STREAM_OUTPUT_DESC d12p_cache_gts_so_ds = {
   d12p_cache_gts_so_ds_decl, 1, d12p_cache_gts_so_ds_strides, 1, 0,
};

/* 一份形状：各段着色器容器的名字（NULL 表示没有这一段）、拓扑类型、输入布局与流输出
 * 声明，以及画一轮并判读的函数。拓扑类型与绘制时的 IA 拓扑是两件事：前者进管线状态的
 * 描述，后者由 draw 自己设。 */
typedef struct D12P_CACHE_GTS_SHAPE {
   const char *name;   /* 明细行的 shape=；库名见 lib_name */
   const WCHAR *lib_name;
   const char *vs, *hs, *ds, *gs, *ps;
   D3D12_PRIMITIVE_TOPOLOGY_TYPE topo;
   const D3D12_INPUT_LAYOUT_DESC *layout;
   const D3D12_STREAM_OUTPUT_DESC *so;
   void (*draw)(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name, unsigned *judged,
                unsigned *mismatch, char *why, size_t whysz);
} D12P_CACHE_GTS_SHAPE;

static void d12p_cache_gts_draw_patch_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                                         unsigned *judged, unsigned *mismatch, char *why, size_t whysz);
static void d12p_cache_gts_draw_tess_quad(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                                          unsigned *judged, unsigned *mismatch, char *why, size_t whysz);
static void d12p_cache_gts_draw_tess_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                                        unsigned *judged, unsigned *mismatch, char *why, size_t whysz);
static void d12p_cache_gts_draw_so_vs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                                      unsigned *judged, unsigned *mismatch, char *why, size_t whysz);
static void d12p_cache_gts_draw_so_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                                      unsigned *judged, unsigned *mismatch, char *why, size_t whysz);

/* 五份形状依次是：未细分的补丁送几何段、四边形细分的 4 控制点补丁、带几何段的三角域
 * 细分、没有几何段的流输出、带几何段的流输出。它们的着色器与描述都取自 -gts 的同名项，
 * 拓扑类型与有无像素段也随之相同（patch_gs 与两份流输出没有像素段）。 */
static const D12P_CACHE_GTS_SHAPE d12p_cache_gts_shapes[] = {
   { "patch_gs", d12p_cache_gts_patch_gs_name, "gts_adj_vs", NULL, NULL, "gts_patch_gs", NULL,
     D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, &d12p_cache_gts_patch_layout, &d12p_cache_gts_patch_so,
     d12p_cache_gts_draw_patch_gs },
   { "tess", d12p_cache_gts_tess_name, "gts_tess_corner_vs", "gts_tess_quad4_hs", "gts_tess_quad_ds", NULL,
     "gts_tess_quad_ps", D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, NULL, NULL, d12p_cache_gts_draw_tess_quad },
   { "tess_gs", d12p_cache_gts_tess_gs_name, "gts_tess_strips_vs", "gts_tess_tricw_hs", "gts_tess_tri_ds",
     "gts_tess_pass_gs", "gts_tess_quad_ps", D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH, NULL, NULL,
     d12p_cache_gts_draw_tess_gs },
   { "so", d12p_cache_gts_so_name, "gts_so_vs", NULL, NULL, NULL, NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
     NULL, &d12p_cache_gts_so_vs, d12p_cache_gts_draw_so_vs },
   { "gs_so", d12p_cache_gts_gs_so_name, "gts_point_vs", NULL, NULL, "gts_so_gs", NULL,
     D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, NULL, &d12p_cache_gts_so_gs, d12p_cache_gts_draw_so_gs },
};

#define D12P_CACHE_GTS_SHAPE_COUNT (sizeof(d12p_cache_gts_shapes) / sizeof(d12p_cache_gts_shapes[0]))

/* 一份形状的根签名：带流输出声明时加 ALLOW_STREAM_OUTPUT，其余与 -gts 相同（带输入汇编
 * 标志的空根签名；五份形状都不用根 UAV）。 */
static HRESULT
d12p_cache_gts_rs(ID3D12Device *dev, int stream_output, ID3D12RootSignature **rs, const char **stage)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   if (stream_output)
      d12p_gts_fill_so_rs(&ver);
   else
      d12p_gfx_fill_ia_rs(&ver);
   *stage = "rs";
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* 一份形状的图形管线状态描述。字段与次序同 d12p_gts_pso_create：一个 R8G8B8A8_UNORM
 * 渲染目标、单采样、深度关、剔除关、缺省混合；输入布局与流输出声明由形状给出。 */
static void
d12p_cache_gts_desc(D3D12_GRAPHICS_PIPELINE_STATE_DESC *desc, ID3D12RootSignature *rs,
                    const D12P_CACHE_GTS_SHAPE *s, const struct d12p_pso_dxil *vs,
                    const struct d12p_pso_dxil *hs, const struct d12p_pso_dxil *ds,
                    const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps)
{
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;

   memset(desc, 0, sizeof(*desc));
   desc->pRootSignature = rs;
   if (vs != NULL) {
      desc->VS.pShaderBytecode = vs->bytes;
      desc->VS.BytecodeLength = vs->size;
   }
   if (hs != NULL) {
      desc->HS.pShaderBytecode = hs->bytes;
      desc->HS.BytecodeLength = hs->size;
   }
   if (ds != NULL) {
      desc->DS.pShaderBytecode = ds->bytes;
      desc->DS.BytecodeLength = ds->size;
   }
   if (gs != NULL) {
      desc->GS.pShaderBytecode = gs->bytes;
      desc->GS.BytecodeLength = gs->size;
   }
   if (ps != NULL) {
      desc->PS.pShaderBytecode = ps->bytes;
      desc->PS.BytecodeLength = ps->size;
   }
   d12p_gfx_default_blend(&desc->BlendState);
   d12p_gfx_default_rasterizer(&rast);
   rast.CullMode = D3D12_CULL_MODE_NONE;
   desc->RasterizerState = rast;
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc->DepthStencilState = dss;
   desc->SampleMask = 0xFFFFFFFFu;
   desc->IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc->PrimitiveTopologyType = s->topo;
   desc->NumRenderTargets = 1;
   desc->RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc->DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc->SampleDesc.Count = 1;
   desc->SampleDesc.Quality = 0;
   desc->NodeMask = 0;
   if (s->layout != NULL)
      desc->InputLayout = *s->layout;
   if (s->so != NULL)
      desc->StreamOutput = *s->so;
   desc->Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
}

/* 像素形状的收尾：拷进回读堆、关闭、执行加等待、读回并按 want 逐像素比（每通道容差 1）。
 * 判定数写进 judged 与 mismatch；失败的一步写进 why。与 -gts 的 finish 相同，只是不打印
 * D12P-GTS 的运行行。 */
static int
d12p_cache_gts_finish_pixel(ID3D12Device *dev, D12P_GTS_ITEM *it, D12P_DRAW_WANT want, unsigned *judged,
                            unsigned *mismatch, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = it->pass.list;
   D12P_CMD_RUN run;
   HRESULT close_hr, read_hr = E_FAIL, removed;
   unsigned bad_x = 0, bad_y = 0;
   unsigned char got[4], expect[4];

   *judged = 0;
   *mismatch = 0;
   d12p_draw_copy(cl, &it->t);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, it->pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
      read_hr = d12p_gts_read(&it->t, want, judged, mismatch, &bad_x, &bad_y, got, expect);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (FAILED(close_hr))
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
   else if (run.wait != WAIT_OBJECT_0)
      d12p_cmd_stage_why(why, whysz, "run", &run);
   else if (FAILED(read_hr))
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)read_hr);
   else if (removed != S_OK)
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
   else if (*mismatch != 0)
      snprintf(why, whysz, "judged=%u mismatch=%u first=%u,%u got=%u,%u,%u,%u want=%u,%u,%u,%u", *judged,
               *mismatch, bad_x, bad_y, got[0], got[1], got[2], got[3], expect[0], expect[1], expect[2],
               expect[3]);
   return why[0] == '\0' && *judged > 0 && *mismatch == 0;
}

/* 流输出形状的收尾：关闭、执行加等待、读回 n 块缓冲，再逐双字比对。判定数写进 judged 与
 * mismatch；失败的一步写进 why。d12p_gts_so_exec 已经把关闭、等待与读回的错误写进 why。 */
static int
d12p_cache_gts_finish_so(ID3D12Device *dev, D12P_GTS_ITEM *it, D12P_GTS_SO *const *so, unsigned n,
                         UINT32 *const words[2], const UINT32 *const want[2], const unsigned *want_words,
                         const unsigned *want_filled, unsigned *judged, unsigned *mismatch, char *why,
                         size_t whysz)
{
   D12P_CMD_RUN run;
   unsigned filled[2] = { 0, 0 };
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL;
   unsigned total = 0, bad = 0;

   *judged = 0;
   *mismatch = 0;
   if (!d12p_gts_so_exec(dev, it, so, n, words, filled, &close_hr, &run, &read_hr, why, whysz))
      return 0;
   for (unsigned i = 0; i < n; i++) {
      const unsigned m = d12p_gts_so_count(words[i], want[i], want_words[i], i, why, whysz);

      total += want_words[i];
      bad += m;
   }
   *judged = total;
   *mismatch = bad;
   for (unsigned i = 0; i < n && bad == 0; i++) {
      if (filled[i] != want_filled[i]) {
         snprintf(why, whysz, "buffer=%u filled=%u want=%u", i, filled[i], want_filled[i]);
         bad = 1;
      }
   }
   if (bad == 0 && dev->lpVtbl->GetDeviceRemovedReason(dev) != S_OK)
      snprintf(why, whysz, "device removed=0x%08lx",
               (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   return why[0] == '\0' && *judged > 0 && *mismatch == 0;
}

/* gts_patch_gs：7 个顶点按 3 控制点补丁拓扑画，两个整补丁各出一个三角形，第 7 个控制点
 * 不成补丁。判填充大小 144 与 6 个顶点的位置与颜色，期望值同 -gts 的同名项。 */
static void
d12p_cache_gts_draw_patch_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                             unsigned *judged, unsigned *mismatch, char *why, size_t whysz)
{
   static const unsigned want_filled[1] = { 144 };
   UINT32 want[36], got[42];
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   const UINT32 *const wants[1] = { want };
   const unsigned want_words[1] = { 36 };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   ID3D12Resource *vb = NULL;
   D3D12_VERTEX_BUFFER_VIEW vbv;
   ID3D12GraphicsCommandList *cl;
   HRESULT hr;

   (void)idx;
   (void)name;
   for (unsigned p = 0; p < 2; p++) {
      const D12P_GTS_ADJ_VTX *c = &d12p_gts_patch_vtx[3u * p];
      const float color[4] = { c[0].r, c[1].g, c[2].b, 1.0f };

      for (unsigned v = 0; v < 3; v++) {
         const float pos[2] = { c[v].x / 32.0f - 1.0f, 1.0f - c[v].y / 32.0f };
         UINT32 *w = &want[6u * (3u * p + v)];

         memcpy(&w[0], pos, sizeof(pos));
         memcpy(&w[2], color, sizeof(color));
      }
   }
   hr = d12p_draw_upload(dev, d12p_gts_patch_vtx, sizeof(d12p_gts_patch_vtx), &vb);
   if (FAILED(hr) || vb == NULL) {
      snprintf(why, whysz, "reason=vb hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   hr = d12p_gts_so_create(dev, 168, &so);
   if (FAILED(hr)) {
      snprintf(why, whysz, "reason=so_buffer hr=0x%08lx", (unsigned long)hr);
      d12p_gts_so_destroy(&so);
      goto done;
   }
   vbv = d12p_draw_vbv(vb, (UINT)sizeof(d12p_gts_patch_vtx), (UINT)sizeof(D12P_GTS_ADJ_VTX));
   d12p_gts_begin(it);
   cl = it->pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 7, 1, 0, 0);
   d12p_gts_so_copy_out(cl, sop, 1);
   d12p_cache_gts_finish_so(dev, it, sop, 1, words, wants, want_words, want_filled, judged, mismatch, why,
                            whysz);
   d12p_gts_so_destroy(&so);
done:
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* gts_tess_quad：4 控制点补丁按 4 控制点补丁拓扑画 4 个顶点，判全部 4096 个像素的渐变。 */
static void
d12p_cache_gts_draw_tess_quad(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                              unsigned *judged, unsigned *mismatch, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl;

   (void)idx;
   (void)name;
   d12p_gts_begin(it);
   cl = it->pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
   d12p_cache_gts_finish_pixel(dev, it, d12p_gts_tess_want_quad, judged, mismatch, why, whysz);
}

/* gts_tess_gs：3 控制点补丁按 3 控制点补丁拓扑画 9 个顶点（3 个补丁），判三个补丁号条带。 */
static void
d12p_cache_gts_draw_tess_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                            unsigned *judged, unsigned *mismatch, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl;

   (void)idx;
   (void)name;
   d12p_gts_begin(it);
   cl = it->pass.list;
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 9, 1, 0, 0);
   d12p_cache_gts_finish_pixel(dev, it, d12p_gts_tess_want_gsid, judged, mismatch, why, whysz);
}

/* gts_so_vs：没有几何段、一个三角形、一块 72 字节的流输出缓冲，判 18 个双字与填充大小 72。 */
static void
d12p_cache_gts_draw_so_vs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                          unsigned *judged, unsigned *mismatch, char *why, size_t whysz)
{
   static const unsigned want_filled[1] = { 72 };
   UINT32 want[18], got[18];
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   UINT32 *const words[1] = { got };
   const UINT32 *const wants[1] = { want };
   const unsigned want_words[1] = { 18 };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   ID3D12GraphicsCommandList *cl;
   HRESULT hr;

   (void)idx;
   (void)name;
   for (unsigned v = 0; v < 3; v++)
      d12p_gts_so_vertex_words(v, &want[6u * v]);
   hr = d12p_gts_so_create(dev, 72, &so);
   if (FAILED(hr)) {
      snprintf(why, whysz, "reason=so_buffer hr=0x%08lx", (unsigned long)hr);
      d12p_gts_so_destroy(&so);
      return;
   }
   d12p_gts_begin(it);
   cl = it->pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
   d12p_gts_so_copy_out(cl, sop, 1);
   d12p_cache_gts_finish_so(dev, it, sop, 1, words, wants, want_words, want_filled, judged, mismatch, why,
                            whysz);
   d12p_gts_so_destroy(&so);
}

/* gts_so_gs：带几何段、两个点、两条流各一块缓冲（32 与 16 字节），判 12 个双字与两个
 * 填充大小。 */
static void
d12p_cache_gts_draw_so_gs(unsigned idx, ID3D12Device *dev, D12P_GTS_ITEM *it, const char *name,
                          unsigned *judged, unsigned *mismatch, char *why, size_t whysz)
{
   static const unsigned want_filled[2] = { 32, 16 };
   static const unsigned pid0[2] = { 0, 2 }, pid1[2] = { 1, 3 };
   UINT32 want0[8], want1[4], got0[8], got1[4];
   D12P_GTS_SO so0, so1;
   D12P_GTS_SO *const sop[2] = { &so0, &so1 };
   UINT32 *const words[2] = { got0, got1 };
   const UINT32 *const wants[2] = { want0, want1 };
   const unsigned want_words[2] = { 8, 4 };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   ID3D12GraphicsCommandList *cl;
   HRESULT hr0, hr1;

   (void)idx;
   (void)name;
   d12p_gts_so_gs_words0(pid0, 2, want0);
   d12p_gts_so_gs_words1(pid1, 2, want1);
   memset(&so0, 0, sizeof(so0));
   memset(&so1, 0, sizeof(so1));
   hr0 = d12p_gts_so_create(dev, 32, &so0);
   hr1 = SUCCEEDED(hr0) ? d12p_gts_so_create(dev, 16, &so1) : E_FAIL;
   if (FAILED(hr0) || FAILED(hr1)) {
      snprintf(why, whysz, "reason=so_buffer hr0=0x%08lx hr1=0x%08lx", (unsigned long)hr0,
               (unsigned long)hr1);
      d12p_gts_so_destroy(&so1);
      d12p_gts_so_destroy(&so0);
      return;
   }
   d12p_gts_begin(it);
   cl = it->pass.list;
   d12p_gts_so_prepare(cl, sop, 2, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
   d12p_gts_so_copy_out(cl, sop, 2);
   d12p_cache_gts_finish_so(dev, it, sop, 2, words, wants, want_words, want_filled, judged, mismatch, why,
                            whysz);
   d12p_gts_so_destroy(&so1);
   d12p_gts_so_destroy(&so0);
}

/* 一份形状的存档：建目标、命令列表、根签名与描述，直接建出管线状态并存入库。失败时把
 * 原因写进 it->why，store_hr 写失败的一步。直接建的管线状态在这里放掉。 */
static void
d12p_cache_gts_store(unsigned idx, ID3D12Device *dev, ID3D12PipelineLibrary *lib,
                     const D12P_CACHE_GTS_SHAPE *s, D12P_GTS_ITEM *it,
                     D3D12_GRAPHICS_PIPELINE_STATE_DESC *desc, HRESULT *store_hr)
{
   const struct d12p_pso_dxil *vs = d12p_gts_find(s->vs);
   const struct d12p_pso_dxil *hs = s->hs != NULL ? d12p_gts_find(s->hs) : NULL;
   const struct d12p_pso_dxil *ds = s->ds != NULL ? d12p_gts_find(s->ds) : NULL;
   const struct d12p_pso_dxil *gs = s->gs != NULL ? d12p_gts_find(s->gs) : NULL;
   const struct d12p_pso_dxil *ps = s->ps != NULL ? d12p_gts_find(s->ps) : NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   const char *missing = NULL;
   HRESULT hr;

   (void)idx;
   *store_hr = E_FAIL;
   if (!d12p_pso_container_ok(vs))
      missing = s->vs;
   else if (s->hs != NULL && !d12p_pso_container_ok(hs))
      missing = s->hs;
   else if (s->ds != NULL && !d12p_pso_container_ok(ds))
      missing = s->ds;
   else if (s->gs != NULL && !d12p_pso_container_ok(gs))
      missing = s->gs;
   else if (s->ps != NULL && !d12p_pso_container_ok(ps))
      missing = s->ps;
   if (missing != NULL) {
      snprintf(it->why, sizeof(it->why), "reason=shader shader=%s", missing);
      return;
   }
   hr = d12p_draw_target_create(dev, &it->t, &stage);
   if (SUCCEEDED(hr))
      hr = d12p_draw_pass_create(dev, &it->pass);
   if (FAILED(hr)) {
      snprintf(it->why, sizeof(it->why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      return;
   }
   hr = d12p_cache_gts_rs(dev, s->so != NULL, &it->rs, &stage);
   if (FAILED(hr) || it->rs == NULL) {
      snprintf(it->why, sizeof(it->why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      return;
   }
   d12p_cache_gts_desc(desc, it->rs, s, vs, hs, ds, gs, ps);
   hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, desc, &IID_ID3D12PipelineState, (void **)&pso);
   if (SUCCEEDED(hr) && pso == NULL)
      hr = E_FAIL;
   if (FAILED(hr)) {
      *store_hr = hr;
      snprintf(it->why, sizeof(it->why), "reason=pso hr=0x%08lx", (unsigned long)hr);
      return;
   }
   hr = lib->lpVtbl->StorePipeline(lib, s->lib_name, pso);
   *store_hr = hr;
   if (FAILED(hr))
      snprintf(it->why, sizeof(it->why), "reason=store hr=0x%08lx", (unsigned long)hr);
   pso->lpVtbl->Release(pso);
}

/* cache_lib_gts：在一个空库里存五份形状，序列化到内存，放掉库与五份直接建的管线状态，
 * 从这份数据建新库，按同名同描述取回并各画一轮。每种形状一行明细，五种都通过才 PASS。
 * 与 -gts 的对应见 d12p_cache_gts_shapes 的注释。 */
static void
d12p_cache_lib_gts(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_GTS_ITEM it[D12P_CACHE_GTS_SHAPE_COUNT];
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc[D12P_CACHE_GTS_SHAPE_COUNT];
   ID3D12PipelineState *pso[D12P_CACHE_GTS_SHAPE_COUNT];
   HRESULT store_hr[D12P_CACHE_GTS_SHAPE_COUNT], load_hr[D12P_CACHE_GTS_SHAPE_COUNT];
   unsigned judged[D12P_CACHE_GTS_SHAPE_COUNT], mismatch[D12P_CACHE_GTS_SHAPE_COUNT];
   char why[D12P_CACHE_GTS_SHAPE_COUNT][192];
   ID3D12Device1 *dev1 = NULL;
   ID3D12PipelineLibrary *lib = NULL;
   void *blob = NULL;
   SIZE_T blob_bytes = 0;
   char first[256] = "";
   HRESULT hr;
   int ok = 1;

   (void)ctx;
   if (g_cache_second) {
      d12p_test_skip("cache_lib_gts", idx, "second_mode_loads_file_only");
      return;
   }
   memset(it, 0, sizeof(it));
   memset(desc, 0, sizeof(desc));
   memset(pso, 0, sizeof(pso));
   memset(why, 0, sizeof(why));
   for (unsigned i = 0; i < D12P_CACHE_GTS_SHAPE_COUNT; i++) {
      store_hr[i] = E_FAIL;
      load_hr[i] = E_FAIL;
      judged[i] = 0;
      mismatch[i] = 0;
   }

   /* 一个空库与一个能建库的设备接口；五份形状各建一套对象并存入。 */
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&dev1);
   if (SUCCEEDED(hr) && dev1 != NULL)
      hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, NULL, 0, &IID_ID3D12PipelineLibrary, (void **)&lib);
   else if (SUCCEEDED(hr))
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   for (unsigned i = 0; i < D12P_CACHE_GTS_SHAPE_COUNT; i++) {
      d12p_cache_gts_store(idx, dev, lib, &d12p_cache_gts_shapes[i], &it[i], &desc[i], &store_hr[i]);
      if (FAILED(store_hr[i])) {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s %s", d12p_cache_gts_shapes[i].name, it[i].why);
      }
   }
   if (!ok)
      goto report;

   /* 序列化到内存，放掉库；直接用建的管线状态在 store 里已经放掉。 */
   blob_bytes = lib->lpVtbl->GetSerializedSize(lib);
   if (blob_bytes == 0 || blob_bytes > (SIZE_T)D12P_CACHE_MAX_BYTES) {
      snprintf(first, sizeof(first), "step=serialize bytes=%llu", (unsigned long long)blob_bytes);
      ok = 0;
      goto report;
   }
   blob = malloc((size_t)blob_bytes);
   hr = blob != NULL ? lib->lpVtbl->Serialize(lib, blob, blob_bytes) : E_OUTOFMEMORY;
   if (FAILED(hr) || blob == NULL) {
      snprintf(first, sizeof(first), "step=serialize hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   lib->lpVtbl->Release(lib);
   lib = NULL;

   /* 用同一份数据在同一设备上建新库。 */
   hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, blob, blob_bytes, &IID_ID3D12PipelineLibrary,
                                            (void **)&lib);
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library_load hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }

   /* 按同名同描述取回，各画一轮。 */
   for (unsigned i = 0; i < D12P_CACHE_GTS_SHAPE_COUNT; i++) {
      const D12P_CACHE_GTS_SHAPE *s = &d12p_cache_gts_shapes[i];

      hr = lib->lpVtbl->LoadGraphicsPipeline(lib, s->lib_name, &desc[i], &IID_ID3D12PipelineState,
                                             (void **)&pso[i]);
      load_hr[i] = hr;
      if (SUCCEEDED(hr) && pso[i] == NULL)
         load_hr[i] = E_FAIL;
      if (FAILED(load_hr[i])) {
         snprintf(why[i], sizeof(why[i]), "reason=load hr=0x%08lx", (unsigned long)load_hr[i]);
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s %s", s->name, why[i]);
         continue;
      }
      it[i].pso = pso[i];
      s->draw(idx, dev, &it[i], s->name, &judged[i], &mismatch[i], why[i], sizeof(why[i]));
      it[i].pso = NULL;
      pso[i]->lpVtbl->Release(pso[i]);
      pso[i] = NULL;
      if (mismatch[i] != 0 || judged[i] == 0 || why[i][0] != '\0') {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s judged=%u mismatch=%u %s", s->name, judged[i],
                     mismatch[i], why[i]);
      }
   }

report:
   for (unsigned i = 0; i < D12P_CACHE_GTS_SHAPE_COUNT; i++)
      printf("%s a%u test=cache_lib_gts shape=%s store=0x%08lx load=0x%08lx judged=%u mismatch=%u\n",
             D12P_CACHE_TAG, idx, d12p_cache_gts_shapes[i].name, (unsigned long)store_hr[i],
             (unsigned long)load_hr[i], judged[i], mismatch[i]);
   d12p_test("cache_lib_gts", ok, ok ? "" : first);

   if (lib != NULL)
      lib->lpVtbl->Release(lib);
   if (dev1 != NULL)
      dev1->lpVtbl->Release(dev1);
   if (blob != NULL)
      free(blob);
   for (unsigned i = 0; i < D12P_CACHE_GTS_SHAPE_COUNT; i++)
      d12p_gts_item_destroy(&it[i]);
}

/* ---- 视图实例化的四个形状 -------------------------------------------------------- */

#define D12P_CACHE_VINST_TEST "cache_lib_vinst"

/* 四个形状在库里的名字 */
static const WCHAR d12p_cache_vinst_two_name[] = L"cache_vinst_two";
static const WCHAR d12p_cache_vinst_mask_name[] = L"cache_vinst_mask";
static const WCHAR d12p_cache_vinst_gs_name[] = L"cache_vinst_gs";
static const WCHAR d12p_cache_vinst_samelayer_name[] = L"cache_vinst_samelayer";

/* 一个形状：明细行的名字、库名、各段着色器（NULL 表示没有这一段）、两个视图位置、
 * 绘制时的视口数、视图实例化标志、要判的轮数，以及每一轮每一层左右两半的期望颜色。
 * 带掩码的形状判三轮（SetViewInstanceMask 0、0x2、0x3），其余一轮；期望与 -x12 的
 * 同名项相同（x12_vinst_ps 按 SV_ViewID 输出 0.25、0、0、1 与 0、0.5、0、1）。 */
typedef struct D12P_CACHE_VINST_SHAPE {
   const char *name;
   const WCHAR *lib_name;
   const char *vs, *gs, *ps;
   D3D12_VIEW_INSTANCE_LOCATION loc[2];
   unsigned vp_count;
   D3D12_VIEW_INSTANCING_FLAGS flags;
   unsigned rounds;
   const unsigned char *want[3][2][2];
} D12P_CACHE_VINST_SHAPE;

static const D12P_CACHE_VINST_SHAPE d12p_cache_vinst_shapes[] = {
   { "vinst_two", d12p_cache_vinst_two_name, "x12_vinst_half_vs", NULL, "x12_vinst_ps",
     { { 0, 0 }, { 0, 1 } }, 1, D3D12_VIEW_INSTANCING_FLAG_NONE, 1,
     { { { d12p_x12_vi0, d12p_x12_black }, { d12p_x12_black, d12p_x12_vi1 } } } },
   { "vinst_mask", d12p_cache_vinst_mask_name, "x12_vinst_half_vs", NULL, "x12_vinst_ps",
     { { 0, 0 }, { 0, 1 } }, 1, D3D12_VIEW_INSTANCING_FLAG_ENABLE_VIEW_INSTANCE_MASKING, 3,
     { { { d12p_x12_black, d12p_x12_black }, { d12p_x12_black, d12p_x12_black } },
       { { d12p_x12_black, d12p_x12_black }, { d12p_x12_black, d12p_x12_vi1 } },
       { { d12p_x12_vi0, d12p_x12_black }, { d12p_x12_black, d12p_x12_vi1 } } } },
   { "vinst_gs", d12p_cache_vinst_gs_name, "x12_vinst_full_vs", "x12_vinst_gs", "x12_vinst_ps",
     { { 0, 0 }, { 0, 1 } }, 1, D3D12_VIEW_INSTANCING_FLAG_NONE, 1,
     { { { d12p_x12_vi0, d12p_x12_black }, { d12p_x12_black, d12p_x12_vi1 } } } },
   { "vinst_samelayer", d12p_cache_vinst_samelayer_name, "x12_vinst_full_vs", NULL, "x12_vinst_ps",
     { { 0, 0 }, { 1, 0 } }, 2, D3D12_VIEW_INSTANCING_FLAG_NONE, 1,
     { { { d12p_x12_vi0, d12p_x12_vi1 }, { d12p_x12_black, d12p_x12_black } } } },
};

#define D12P_CACHE_VINST_SHAPE_COUNT (sizeof(d12p_cache_vinst_shapes) / sizeof(d12p_cache_vinst_shapes[0]))

/* 一份形状的流描述。子对象的类型、次序与字段同 d3d12probe_x12.h 的
 * d12p_x12_pso_vinst_stages（-x12 建同类管线状态用的那一份），这样存入与取回用的是同
 * 一个描述；视图实例化段由形状给。hs 与 ds 只写类型、字节码为空（四个形状都没有这两段）。 */
static void
d12p_cache_vinst_stream(D12P_X12_PSO_STREAM *s, ID3D12RootSignature *rs, const D12P_CACHE_VINST_SHAPE *shape,
                        const struct d12p_pso_dxil *vs, const struct d12p_pso_dxil *gs,
                        const struct d12p_pso_dxil *ps)
{
   memset(s, 0, sizeof(*s));
   s->rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   s->rs.rs = rs;
   s->vs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS;
   s->vs.vs.pShaderBytecode = vs->bytes;
   s->vs.vs.BytecodeLength = vs->size;
   s->hs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS;
   s->ds.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS;
   s->gs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS;
   if (gs != NULL) {
      s->gs.vs.pShaderBytecode = gs->bytes;
      s->gs.vs.BytecodeLength = gs->size;
   }
   s->ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
   s->ps.ps.pShaderBytecode = ps->bytes;
   s->ps.ps.BytecodeLength = ps->size;
   s->blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&s->blend.state);
   s->rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&s->rast.state);
   s->rast.state.CullMode = D3D12_CULL_MODE_NONE;
   s->depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
   d12p_gfx_default_depth_stencil(&s->depth.state);
   s->depth.state.DepthEnable = FALSE;
   s->depth.state.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   s->depth.state.StencilEnable = FALSE;
   s->layout.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT;
   s->layout.layout.pInputElementDescs = NULL;
   s->layout.layout.NumElements = 0;
   s->rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   s->rtv.formats.NumRenderTargets = 1;
   s->rtv.formats.RTFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   s->dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   s->dsv.format = DXGI_FORMAT_UNKNOWN;
   s->sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   s->sample.sample.Count = 1;
   s->sample.sample.Quality = 0;
   s->mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   s->mask.value = 0xffffffffu;
   s->node.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK;
   s->node.value = 0;
   s->topo.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY;
   s->topo.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   s->strip.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE;
   s->strip.value = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   s->flags.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS;
   s->flags.flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   s->vi.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING;
   s->vi.vi.ViewInstanceCount = 2;
   s->vi.vi.pViewInstanceLocations = shape->loc;
   s->vi.vi.Flags = shape->flags;
}

/* 用一份流描述建管线状态。与 -x12 一样经 ID3D12Device2::CreatePipelineState。 */
static HRESULT
d12p_cache_vinst_pso(ID3D12Device *dev, const D12P_X12_PSO_STREAM *s, ID3D12PipelineState **pso)
{
   ID3D12Device2 *dev2 = NULL;
   D3D12_PIPELINE_STATE_STREAM_DESC desc;
   HRESULT hr;

   *pso = NULL;
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device2, (void **)&dev2);
   if (FAILED(hr) || dev2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = sizeof(*s);
   desc.pPipelineStateSubobjectStream = (void *)s;
   hr = dev2->lpVtbl->CreatePipelineState(dev2, &desc, &IID_ID3D12PipelineState, (void **)pso);
   dev2->lpVtbl->Release(dev2);
   return hr;
}

/* 一份形状的存入：按形状填流描述，建出管线状态，以库名存进库。失败时原因写进 why，
 * store_hr 写失败的一步；直接建的管线状态在这里放掉。 */
static void
d12p_cache_vinst_store(ID3D12Device *dev, ID3D12RootSignature *rs, ID3D12PipelineLibrary *lib,
                       const D12P_CACHE_VINST_SHAPE *shape, D12P_X12_PSO_STREAM *stream,
                       HRESULT *store_hr, char *why, size_t whysz)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find(shape->vs);
   const struct d12p_pso_dxil *gs = shape->gs != NULL ? d12p_x12_find(shape->gs) : NULL;
   const struct d12p_pso_dxil *ps = d12p_x12_find(shape->ps);
   ID3D12PipelineState *pso = NULL;
   const char *missing = NULL;
   HRESULT hr;

   *store_hr = E_FAIL;
   if (!d12p_pso_container_ok(vs))
      missing = shape->vs;
   else if (shape->gs != NULL && !d12p_pso_container_ok(gs))
      missing = shape->gs;
   else if (!d12p_pso_container_ok(ps))
      missing = shape->ps;
   if (missing != NULL) {
      snprintf(why, whysz, "reason=shader shader=%s", missing);
      return;
   }
   d12p_cache_vinst_stream(stream, rs, shape, vs, gs, ps);
   hr = d12p_cache_vinst_pso(dev, stream, &pso);
   if (FAILED(hr) || pso == NULL) {
      *store_hr = FAILED(hr) ? hr : E_FAIL;
      snprintf(why, whysz, "reason=pso hr=0x%08lx", (unsigned long)*store_hr);
      return;
   }
   hr = lib->lpVtbl->StorePipeline(lib, shape->lib_name, pso);
   *store_hr = hr;
   if (FAILED(hr))
      snprintf(why, whysz, "reason=store hr=0x%08lx", (unsigned long)hr);
   pso->lpVtbl->Release(pso);
}

/* 一个形状画一轮并判读：建一份两层数组目标（带掩码的形状建三份，各用 0、0x2、0x3 的
 * 掩码画一次）、一张两层目标、一条直接命令列表，按形状的视图位置与视口数画 6 个顶点，
 * 再逐层判左右两半的颜色。判定数写进 judged 与 mismatch；失败的一步写进 why。 */
static void
d12p_cache_vinst_draw(unsigned idx, ID3D12Device *dev, ID3D12PipelineState *pso, ID3D12RootSignature *rs,
                      const D12P_CACHE_VINST_SHAPE *shape, unsigned *judged, unsigned *mismatch,
                      char *why, size_t whysz)
{
   static const UINT masks[3] = { 0u, 0x2u, 0x3u };
   D12P_X12_TARGET t[3];
   D12P_X12_PASS pass;
   HRESULT th[3], ph, close_hr = E_FAIL, read_hr = E_FAIL;
   D12P_CMD_RUN run;
   unsigned i, layer;
   const char *stage = "";
   int ok = 1;

   (void)idx;
   *judged = 0;
   *mismatch = 0;
   memset(t, 0, sizeof(t));
   memset(th, 0, sizeof(th));
   memset(&pass, 0, sizeof(pass));
   for (i = 0; i < shape->rounds; i++) {
      th[i] = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1,
                                     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D12P_X12_VIEW_RTV, 1, &t[i],
                                     &stage);
      if (FAILED(th[i])) {
         snprintf(why, whysz, "reason=target round=%u stage=%s hr=0x%08lx", i, stage,
                  (unsigned long)th[i]);
         ok = 0;
         goto out;
      }
   }
   ph = d12p_x12_pass_create(dev, &pass);
   if (FAILED(ph)) {
      snprintf(why, whysz, "reason=pass hr=0x%08lx", (unsigned long)ph);
      ok = 0;
      goto out;
   }
   if (shape->rounds > 1 && pass.list1 == NULL) {
      snprintf(why, whysz, "reason=no_list1");
      ok = 0;
      goto out;
   }

   {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, shape->vp_count);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      for (i = 0; i < shape->rounds; i++) {
         d12p_compute_transition(cl, t[i].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[i].view, FALSE, NULL);
         cl->lpVtbl->ClearRenderTargetView(cl, t[i].view, d12p_x12_black_f, 0, NULL);
         if (shape->rounds > 1)
            pass.list1->lpVtbl->SetViewInstanceMask(pass.list1, masks[i]);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         d12p_x12_copy(cl, &t[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
      }
      close_hr = cl->lpVtbl->Close(cl);
   }
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, pass.base.queue, pass.base.list, &run);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "reason=close hr=0x%08lx", (unsigned long)close_hr);
      ok = 0;
   } else if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &run);
      ok = 0;
   } else if (dev->lpVtbl->GetDeviceRemovedReason(dev) != S_OK) {
      snprintf(why, whysz, "reason=removed hr=0x%08lx",
               (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
      ok = 0;
   }
   for (i = 0; ok && i < shape->rounds; i++) {
      for (layer = 0; layer < 2u && ok; layer++) {
         unsigned j = 0, m = 0;

         g_x12_left_color = shape->want[i][layer][0];
         g_x12_right_color = shape->want[i][layer][1];
         read_hr = d12p_x12_read(&t[i], layer, d12p_x12_want_lr, &j, &m);
         *judged += j;
         *mismatch += m;
         if (FAILED(read_hr)) {
            snprintf(why, whysz, "reason=read round=%u layer=%u hr=0x%08lx", i, layer,
                     (unsigned long)read_hr);
            ok = 0;
         }
      }
   }
   if (ok && *mismatch != 0) {
      snprintf(why, whysz, "reason=readback judged=%u mismatch=%u", *judged, *mismatch);
      ok = 0;
   }
out:
   d12p_x12_pass_destroy(&pass);
   for (i = 0; i < shape->rounds; i++)
      d12p_x12_target_destroy(&t[i]);
}

/* cache_lib_vinst：在一个空库里按 -x12 的四个同名项建带视图实例化的管线状态并存进去，
 * 序列化到内存，放掉库与直接建的管线状态，从这份数据建新库，用 ID3D12PipelineLibrary1
 * 按同名同流描述取回，各画一轮。视图实例化层级 0 时四个形状各写一行 skip 并整项 SKIP。
 * 与 -x12 的对应见 d12p_cache_vinst_shapes 的注释。 */
static void
d12p_cache_lib_vinst(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_X12_PSO_STREAM stream[D12P_CACHE_VINST_SHAPE_COUNT];
   ID3D12PipelineState *pso[D12P_CACHE_VINST_SHAPE_COUNT];
   HRESULT store_hr[D12P_CACHE_VINST_SHAPE_COUNT], load_hr[D12P_CACHE_VINST_SHAPE_COUNT];
   unsigned judged[D12P_CACHE_VINST_SHAPE_COUNT], mismatch[D12P_CACHE_VINST_SHAPE_COUNT];
   char why[D12P_CACHE_VINST_SHAPE_COUNT][192];
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;
   ID3D12RootSignature *rs = NULL;
   ID3D12Device1 *dev1 = NULL;
   ID3D12PipelineLibrary *lib = NULL;
   ID3D12PipelineLibrary1 *lib1 = NULL;
   void *blob = NULL;
   SIZE_T blob_bytes = 0;
   const char *stage = "";
   char first[256] = "";
   unsigned tier = 0;
   HRESULT hr;
   int ok = 1;

   (void)ctx;
   if (g_cache_second) {
      d12p_test_skip(D12P_CACHE_VINST_TEST, idx, "second_mode_loads_file_only");
      return;
   }
   memset(stream, 0, sizeof(stream));
   memset(pso, 0, sizeof(pso));
   memset(why, 0, sizeof(why));
   for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++) {
      store_hr[i] = E_FAIL;
      load_hr[i] = E_FAIL;
      judged[i] = 0;
      mismatch[i] = 0;
   }

   /* 视图实例化的能力。查询失败按层级 0 处理。 */
   memset(&o3, 0, sizeof(o3));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3));
   if (SUCCEEDED(hr))
      tier = (unsigned)o3.ViewInstancingTier;
   if (tier == 0u) {
      for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++)
         printf("%s a%u test=cache_lib_vinst shape=%s skip=view_instancing_tier\n", D12P_CACHE_TAG, idx,
                d12p_cache_vinst_shapes[i].name);
      d12p_test_skip(D12P_CACHE_VINST_TEST, idx, "view_instancing_tier");
      return;
   }

   /* 空库、根签名与四份形状的存入。 */
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&dev1);
   if (SUCCEEDED(hr) && dev1 != NULL)
      hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, NULL, 0, &IID_ID3D12PipelineLibrary, (void **)&lib);
   else if (SUCCEEDED(hr))
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   {
      D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (FAILED(hr) || rs == NULL) {
      snprintf(first, sizeof(first), "step=rs hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++) {
      d12p_cache_vinst_store(dev, rs, lib, &d12p_cache_vinst_shapes[i], &stream[i], &store_hr[i], why[i],
                             sizeof(why[i]));
      if (FAILED(store_hr[i])) {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s %s", d12p_cache_vinst_shapes[i].name, why[i]);
      }
   }
   if (!ok)
      goto report;

   /* 序列化到内存，放掉库；直接用建的管线状态在 store 里已经放掉。 */
   blob_bytes = lib->lpVtbl->GetSerializedSize(lib);
   if (blob_bytes == 0 || blob_bytes > (SIZE_T)D12P_CACHE_MAX_BYTES) {
      snprintf(first, sizeof(first), "step=serialize bytes=%llu", (unsigned long long)blob_bytes);
      ok = 0;
      goto report;
   }
   blob = malloc((size_t)blob_bytes);
   hr = blob != NULL ? lib->lpVtbl->Serialize(lib, blob, blob_bytes) : E_OUTOFMEMORY;
   if (FAILED(hr) || blob == NULL) {
      snprintf(first, sizeof(first), "step=serialize hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   lib->lpVtbl->Release(lib);
   lib = NULL;

   /* 用同一份数据在同一设备上建新库，取 ID3D12PipelineLibrary1 走流描述取回。 */
   hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, blob, blob_bytes, &IID_ID3D12PipelineLibrary,
                                            (void **)&lib);
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library_load hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   hr = lib->lpVtbl->QueryInterface(lib, &IID_ID3D12PipelineLibrary1, (void **)&lib1);
   if (FAILED(hr) || lib1 == NULL) {
      snprintf(first, sizeof(first), "step=library1 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      ok = 0;
      goto report;
   }

   /* 按同名同流描述取回，各画一轮。 */
   for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++) {
      const D12P_CACHE_VINST_SHAPE *s = &d12p_cache_vinst_shapes[i];
      D3D12_PIPELINE_STATE_STREAM_DESC desc;

      memset(&desc, 0, sizeof(desc));
      desc.SizeInBytes = sizeof(stream[i]);
      desc.pPipelineStateSubobjectStream = &stream[i];
      hr = lib1->lpVtbl->LoadPipeline(lib1, s->lib_name, &desc, &IID_ID3D12PipelineState, (void **)&pso[i]);
      load_hr[i] = hr;
      if (SUCCEEDED(hr) && pso[i] == NULL)
         load_hr[i] = E_FAIL;
      if (FAILED(load_hr[i])) {
         snprintf(why[i], sizeof(why[i]), "reason=load hr=0x%08lx", (unsigned long)load_hr[i]);
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s %s", s->name, why[i]);
         continue;
      }
      d12p_cache_vinst_draw(idx, dev, pso[i], rs, s, &judged[i], &mismatch[i], why[i], sizeof(why[i]));
      if (mismatch[i] != 0 || judged[i] == 0 || why[i][0] != '\0') {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s judged=%u mismatch=%u %s", s->name, judged[i], mismatch[i],
                     why[i]);
      }
   }

report:
   for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++)
      printf("%s a%u test=cache_lib_vinst shape=%s store=0x%08lx load=0x%08lx judged=%u mismatch=%u\n",
             D12P_CACHE_TAG, idx, d12p_cache_vinst_shapes[i].name, (unsigned long)store_hr[i],
             (unsigned long)load_hr[i], judged[i], mismatch[i]);
   d12p_test(D12P_CACHE_VINST_TEST, ok, ok ? "" : first);

   for (unsigned i = 0; i < D12P_CACHE_VINST_SHAPE_COUNT; i++) {
      if (pso[i] != NULL)
         pso[i]->lpVtbl->Release(pso[i]);
   }
   if (lib1 != NULL)
      lib1->lpVtbl->Release(lib1);
   if (lib != NULL)
      lib->lpVtbl->Release(lib);
   if (dev1 != NULL)
      dev1->lpVtbl->Release(dev1);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (blob != NULL)
      free(blob);
}

/* ---- GetCachedBlob 与 CachedPSO -------------------------------------------------- */

#define D12P_CACHE_CPSO_TESS_SO_TEST "cache_cpso_tess_so"

/* cache_cpso_tess_so：用 gts_so_ds（域段直接带流输出）建管线状态，GetCachedBlob 取数据，
 * 以同一描述加 CachedPSO 建第二份，画一轮按 gts_so_ds 的期望判（三个域点的 (u,v,w,1)
 * 作为集合等于三个角、填充大小 48）。运行时是否经管线库把这份数据交给驱动不由探针判，
 * 这里只核对流程与读回。 */
static void
d12p_cache_cpso_tess_so(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_GTS_ITEM it;
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
   ID3DBlob *blob = NULL;
   ID3D12PipelineState *pso = NULL, *pso_cached = NULL;
   const struct d12p_pso_dxil *vs, *hs, *ds;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC dss;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_GTS_SO so;
   D12P_GTS_SO *const sop[1] = { &so };
   static const unsigned want_filled[1] = { 48 };
   static const float corners[3][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
   UINT32 got[12];
   UINT32 *const words[1] = { got };
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   ID3D12GraphicsCommandList *cl;
   const char *stage = "";
   char why[192] = "";
   unsigned judged = 0, mismatch = 0;
   SIZE_T bytes = 0;
   HRESULT hr_blob = E_FAIL, hr_create = E_FAIL, hr;

   (void)ctx;
   memset(&it, 0, sizeof(it));
   memset(&desc, 0, sizeof(desc));
   if (g_cache_second) {
      d12p_test_skip(D12P_CACHE_CPSO_TESS_SO_TEST, idx, "second_mode_loads_file_only");
      return;
   }

   vs = d12p_gts_find("gts_tess_corner_vs");
   hs = d12p_gts_find("gts_tess_tricw_hs");
   ds = d12p_gts_find("gts_so_ds_ds");
   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(hs) || !d12p_pso_container_ok(ds)) {
      snprintf(why, sizeof(why), "reason=shader");
      goto report;
   }
   hr = d12p_draw_target_create(dev, &it.t, &stage);
   if (SUCCEEDED(hr))
      hr = d12p_draw_pass_create(dev, &it.pass);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      goto report;
   }
   memset(&ver, 0, sizeof(ver));
   d12p_gts_fill_so_rs(&ver);
   stage = "rs";
   hr = d12p_pso_open_rs(dev, &ver, &it.rs, &stage);
   if (FAILED(hr) || it.rs == NULL) {
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      goto report;
   }

   /* 描述与 gts_so_ds 相同：三角补丁、外壳与域段、没有几何与像素段、流输出 TEXCOORD0。 */
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = it.rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.HS.pShaderBytecode = hs->bytes;
   desc.HS.BytecodeLength = hs->size;
   desc.DS.pShaderBytecode = ds->bytes;
   desc.DS.BytecodeLength = ds->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&rast);
   rast.CullMode = D3D12_CULL_MODE_NONE;
   desc.RasterizerState = rast;
   d12p_gfx_default_depth_stencil(&dss);
   dss.DepthEnable = FALSE;
   dss.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.DepthStencilState = dss;
   desc.SampleMask = 0xFFFFFFFFu;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.StreamOutput = d12p_cache_gts_so_ds;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;

   /* 第一份：直接建并取缓存数据。 */
   stage = "pso";
   hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)&pso);
   if (SUCCEEDED(hr) && pso == NULL)
      hr = E_FAIL;
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)hr);
      goto report;
   }
   hr_blob = pso->lpVtbl->GetCachedBlob(pso, &blob);
   if (SUCCEEDED(hr_blob) && blob != NULL)
      bytes = blob->lpVtbl->GetBufferSize(blob);
   if (FAILED(hr_blob) || blob == NULL || bytes == 0) {
      snprintf(why, sizeof(why), "reason=blob hr=0x%08lx bytes=%llu", (unsigned long)hr_blob,
               (unsigned long long)bytes);
      goto report;
   }

   /* 第二份：同一描述加缓存数据。 */
   desc.CachedPSO.pCachedBlob = blob->lpVtbl->GetBufferPointer(blob);
   desc.CachedPSO.CachedBlobSizeInBytes = bytes;
   hr_create = dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState,
                                                        (void **)&pso_cached);
   if (SUCCEEDED(hr_create) && pso_cached == NULL)
      hr_create = E_FAIL;
   if (FAILED(hr_create)) {
      snprintf(why, sizeof(why), "reason=cached_pso hr=0x%08lx", (unsigned long)hr_create);
      goto report;
   }

   /* 画一轮：3 控制点补丁、3 个顶点、一块 48 字节的流输出缓冲，判三个域点的角。 */
   hr = d12p_gts_so_create(dev, 48, &so);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "reason=so_buffer hr=0x%08lx", (unsigned long)hr);
      d12p_gts_so_destroy(&so);
      goto report;
   }
   it.pso = pso_cached;
   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_gts_so_prepare(cl, sop, 1, views);
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
   cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
   d12p_gts_so_copy_out(cl, sop, 1);
   it.pso = NULL;
   {
      D12P_CMD_RUN run;
      unsigned filled[1] = { 0 };
      HRESULT close_hr = E_FAIL, read_hr = E_FAIL;

      if (d12p_gts_so_exec(dev, &it, sop, 1, words, filled, &close_hr, &run, &read_hr, why, sizeof(why))) {
         int used[3] = { 0, 0, 0 };

         judged = 12;
         for (unsigned v = 0; v < 3; v++) {
            int hit = -1;

            for (unsigned c = 0; c < 3 && hit < 0; c++)
               if (!used[c] && got[4u * v] == d12p_gts_f32(corners[c][0]) &&
                   got[4u * v + 1] == d12p_gts_f32(corners[c][1]) &&
                   got[4u * v + 2] == d12p_gts_f32(corners[c][2]) &&
                   got[4u * v + 3] == d12p_gts_f32(1.0f)) {
                  used[c] = 1;
                  hit = (int)c;
               }
            if (hit < 0) {
               if (mismatch == 0)
                  snprintf(why, sizeof(why), "vertex=%u u=0x%08lx v=0x%08lx w=0x%08lx", v,
                           (unsigned long)got[4u * v], (unsigned long)got[4u * v + 1],
                           (unsigned long)got[4u * v + 2]);
               mismatch++;
            }
         }
         if (mismatch == 0 && filled[0] != want_filled[0])
            snprintf(why, sizeof(why), "filled=%u want=%u", filled[0], want_filled[0]);
      }
   }
   if (dev->lpVtbl->GetDeviceRemovedReason(dev) != S_OK && why[0] == '\0')
      snprintf(why, sizeof(why), "device removed=0x%08lx",
               (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   d12p_gts_so_destroy(&so);

report:
   printf("%s a%u test=%s blob=0x%08lx bytes=%llu create=0x%08lx judged=%u mismatch=%u\n", D12P_CACHE_TAG,
          idx, D12P_CACHE_CPSO_TESS_SO_TEST, (unsigned long)hr_blob, (unsigned long long)bytes,
          (unsigned long)hr_create, judged, mismatch);
   d12p_test(D12P_CACHE_CPSO_TESS_SO_TEST,
             judged > 0 && mismatch == 0 && why[0] == '\0', why);

   if (pso_cached != NULL)
      pso_cached->lpVtbl->Release(pso_cached);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (blob != NULL)
      blob->lpVtbl->Release(blob);
   d12p_gts_item_destroy(&it);
}

/* ---- 网格、补空片元段与带视图实例化的网格 ---------------------------------------- */

#define D12P_CACHE_MDB_TEST "cache_lib_mdb"
#define D12P_CACHE_CPSO_VMESH_TEST "cache_cpso_vmesh"

/* 三份形状在库里的名字 */
static const WCHAR d12p_cache_mdb_ms_tri_name[] = L"cache_mdb_ms_tri";
static const WCHAR d12p_cache_mdb_as_ms_name[] = L"cache_mdb_as_ms";
static const WCHAR d12p_cache_mdb_dbt_name[] = L"cache_mdb_dbt";

/* CACHED_PSO 子对象：类型加缓存数据，与其它子对象一样按 8 字节对齐。 */
typedef struct __declspec(align(8)) D12P_CACHE_SUB_CACHED {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_CACHED_PIPELINE_STATE cached;
} D12P_CACHE_SUB_CACHED;

/* 网格管线的流：子对象的集合与 d12p_mesh_pso_create 相同（放大段、像素段与视图实例化
 * 可缺），另可加 CACHED_PSO。次序按子对象类型从小到大：运行时的管线库按这份流核对描述，
 * -mesh 的次序（放大与网格两段排在前）建得成，但存进库之后 LoadPipeline 会拒收，见
 * testing.md 的验证记录。本文件自建这份流，才能在存入之后以同一份流 LoadPipeline。 */
static void
d12p_cache_stream_mesh(D12P_MESH_STREAM *s, ID3D12RootSignature *rs, const struct d12p_pso_dxil *as,
                       const struct d12p_pso_dxil *ms, const struct d12p_pso_dxil *ps,
                       const D3D12_VIEW_INSTANCING_DESC *vi, ID3DBlob *cached)
{
   D12P_X12_SUB_RS sub_rs;
   D12P_X12_SUB_VS sub_as, sub_ms;
   D12P_X12_SUB_PS sub_ps;
   D12P_X12_SUB_BLEND sub_blend;
   D12P_X12_SUB_RAST sub_rast;
   D12P_X12_SUB_DEPTH sub_depth;
   D12P_X12_SUB_RTV sub_rtv;
   D12P_X12_SUB_DSV sub_dsv;
   D12P_X12_SUB_SAMPLE sub_sample;
   D12P_X12_SUB_UINT sub_mask;
   D12P_X12_SUB_VI sub_vi;
   D12P_CACHE_SUB_CACHED sub_cached;

   memset(s, 0, sizeof(*s));
   /* 根签名 0 */
   memset(&sub_rs, 0, sizeof(sub_rs));
   sub_rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   sub_rs.rs = rs;
   d12p_mesh_stream_add(s, &sub_rs, sizeof(sub_rs));
   /* 像素段 2 */
   memset(&sub_ps, 0, sizeof(sub_ps));
   if (ps != NULL) {
      sub_ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
      sub_ps.ps.pShaderBytecode = ps->bytes;
      sub_ps.ps.BytecodeLength = ps->size;
      d12p_mesh_stream_add(s, &sub_ps, sizeof(sub_ps));
   }
   /* 混合 8 */
   memset(&sub_blend, 0, sizeof(sub_blend));
   sub_blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&sub_blend.state);
   d12p_mesh_stream_add(s, &sub_blend, sizeof(sub_blend));
   /* 采样掩码 9 */
   memset(&sub_mask, 0, sizeof(sub_mask));
   sub_mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   sub_mask.value = 0xffffffffu;
   d12p_mesh_stream_add(s, &sub_mask, sizeof(sub_mask));
   /* 光栅化 10 */
   memset(&sub_rast, 0, sizeof(sub_rast));
   sub_rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&sub_rast.state);
   sub_rast.state.CullMode = D3D12_CULL_MODE_NONE;
   d12p_mesh_stream_add(s, &sub_rast, sizeof(sub_rast));
   /* 深度模板 11 */
   memset(&sub_depth, 0, sizeof(sub_depth));
   sub_depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
   d12p_gfx_default_depth_stencil(&sub_depth.state);
   sub_depth.state.DepthEnable = FALSE;
   sub_depth.state.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   sub_depth.state.StencilEnable = FALSE;
   d12p_mesh_stream_add(s, &sub_depth, sizeof(sub_depth));
   /* 渲染目标格式 15 */
   memset(&sub_rtv, 0, sizeof(sub_rtv));
   sub_rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   sub_rtv.formats.NumRenderTargets = 1;
   sub_rtv.formats.RTFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   d12p_mesh_stream_add(s, &sub_rtv, sizeof(sub_rtv));
   /* 深度模板格式 16 */
   memset(&sub_dsv, 0, sizeof(sub_dsv));
   sub_dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   sub_dsv.format = DXGI_FORMAT_UNKNOWN;
   d12p_mesh_stream_add(s, &sub_dsv, sizeof(sub_dsv));
   /* 采样描述 17 */
   memset(&sub_sample, 0, sizeof(sub_sample));
   sub_sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   sub_sample.sample.Count = 1;
   sub_sample.sample.Quality = 0;
   d12p_mesh_stream_add(s, &sub_sample, sizeof(sub_sample));
   /* 缓存数据 19 */
   memset(&sub_cached, 0, sizeof(sub_cached));
   if (cached != NULL) {
      sub_cached.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO;
      sub_cached.cached.pCachedBlob = cached->lpVtbl->GetBufferPointer(cached);
      sub_cached.cached.CachedBlobSizeInBytes = cached->lpVtbl->GetBufferSize(cached);
      d12p_mesh_stream_add(s, &sub_cached, sizeof(sub_cached));
   }
   /* 视图实例化 22 */
   memset(&sub_vi, 0, sizeof(sub_vi));
   if (vi != NULL) {
      sub_vi.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING;
      sub_vi.vi = *vi;
      d12p_mesh_stream_add(s, &sub_vi, sizeof(sub_vi));
   }
   /* 放大段 24、网格段 25 */
   memset(&sub_as, 0, sizeof(sub_as));
   if (as != NULL) {
      sub_as.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS;
      sub_as.vs.pShaderBytecode = as->bytes;
      sub_as.vs.BytecodeLength = as->size;
      d12p_mesh_stream_add(s, &sub_as, sizeof(sub_as));
   }
   memset(&sub_ms, 0, sizeof(sub_ms));
   sub_ms.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS;
   sub_ms.vs.pShaderBytecode = ms->bytes;
   sub_ms.vs.BytecodeLength = ms->size;
   d12p_mesh_stream_add(s, &sub_ms, sizeof(sub_ms));
}

/* 补空片元段的管线状态流：深度范围打开、深度只写、没有像素段、没有渲染目标、一个
 * D32_FLOAT 深度目标。字段与 d12p_dbt_pso 对同一组参数写出的完全相同（-dbt 的
 * dbt_occlusion 用同一份），这样 LoadPipeline 的流与存入的那份相同。 */
static void
d12p_cache_mdb_dbt_stream(D12P_DBT_PSO_STREAM *s, ID3D12RootSignature *rs,
                          const struct d12p_pso_dxil *vs)
{
   memset(s, 0, sizeof(*s));
   s->rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   s->rs.rs = rs;
   s->vs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS;
   s->vs.code.pShaderBytecode = vs->bytes;
   s->vs.code.BytecodeLength = vs->size;
   s->ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
   s->blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&s->blend.state);
   s->blend.state.RenderTarget[0].RenderTargetWriteMask = 0;
   s->rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&s->rast.state);
   s->rast.state.CullMode = D3D12_CULL_MODE_NONE;
   s->depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1;
   d12p_gfx_default_depth_stencil((D3D12_DEPTH_STENCIL_DESC *)&s->depth.state);
   s->depth.state.DepthEnable = TRUE;
   s->depth.state.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   s->depth.state.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   s->depth.state.StencilEnable = FALSE;
   s->depth.state.DepthBoundsTestEnable = TRUE;
   s->rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   s->rtv.formats.NumRenderTargets = 0;
   s->dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   s->dsv.format = DXGI_FORMAT_D32_FLOAT;
   s->sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   s->sample.sample.Count = 1;
   s->sample.sample.Quality = 0;
   s->mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   s->mask.value = 0xffffffffu;
   s->topo.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY;
   s->topo.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
}

/* 用一段流建管线状态。d12p_cache_vinst_pso 是一份固定结构的流，这里按字节数与指针收。 */
static HRESULT
d12p_cache_stream_pso(ID3D12Device *dev, const void *stream, size_t bytes, ID3D12PipelineState **pso)
{
   ID3D12Device2 *dev2 = NULL;
   D3D12_PIPELINE_STATE_STREAM_DESC desc;
   HRESULT hr;

   *pso = NULL;
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device2, (void **)&dev2);
   if (FAILED(hr) || dev2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = bytes;
   desc.pPipelineStateSubobjectStream = (void *)stream;
   hr = dev2->lpVtbl->CreatePipelineState(dev2, &desc, &IID_ID3D12PipelineState, (void **)pso);
   dev2->lpVtbl->Release(dev2);
   if (SUCCEEDED(hr) && *pso == NULL)
      hr = E_FAIL;
   return hr;
}

/* 读一层并按矩形表逐像素比对（每通道容差 1）：矩形内缩 1 像素判该色，矩形自身最外一圈
 * 不判，不在任何矩形内时判清屏色。判法与 -mesh 的 d12p_mesh_want_rects 相同，只打印
 * D12P-CACHE 的读回行。返回 1 = 读回成功且不符数为 0。 */
static int
d12p_cache_mdb_judge_layer(unsigned idx, const char *name, const D12P_X12_TARGET *t, unsigned layer,
                           const D12P_MESH_RECT *rects, unsigned nrects, unsigned *judged,
                           unsigned *mismatch, char *why, size_t whysz)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *judged = 0;
   *mismatch = 0;
   if (t->rb == NULL || layer >= t->layers) {
      hr = E_INVALIDARG;
   } else {
      all.Begin = 0;
      all.End = (SIZE_T)t->total;
      hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
      if (SUCCEEDED(hr) && p == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
         for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
            unsigned char exp[4];
            const unsigned char *got = (const unsigned char *)p + (SIZE_T)t->fp[layer].Offset +
                                       (SIZE_T)y * t->fp[layer].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
            unsigned r;
            int inside = 0, skip = 0, bad = 0;

            for (r = 0; r < nrects; r++) {
               const D12P_MESH_RECT *q = &rects[r];

               if (x >= q->x0 && x < q->x1 && y >= q->y0 && y < q->y1) {
                  inside = 1;
                  if (x >= q->x0 + 1u && x + 1u < q->x1 && y >= q->y0 + 1u && y + 1u < q->y1)
                     memcpy(exp, q->rgba, 4);
                  else
                     skip = 1;
                  break;
               }
            }
            if (skip)
               continue;
            if (!inside)
               memcpy(exp, d12p_mesh_clear, 4);
            (*judged)++;
            for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
               const int d = (int)got[c] - (int)exp[c];

               if (d > 1 || d < -1)
                  bad = 1;
            }
            if (bad) {
               if (*mismatch < 4u)
                  printf(D12P_CACHE_TAG " a%u test=%s stage=pixel layer=%u x=%u y=%u got=%u,%u,%u,%u "
                         "want=%u,%u,%u,%u\n",
                         idx, name, layer, x, y, got[0], got[1], got[2], got[3], exp[0], exp[1], exp[2],
                         exp[3]);
               (*mismatch)++;
            }
         }
      }
      t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   }
   printf(D12P_CACHE_TAG " a%u test=%s stage=read layer=%u read_hr=0x%08lx judged=%u mismatch=%u\n", idx, name,
          layer, (unsigned long)hr, *judged, *mismatch);
   if (FAILED(hr)) {
      snprintf(why, whysz, "layer=%u read_hr=0x%08lx", layer, (unsigned long)hr);
      return 0;
   }
   if (*mismatch != 0) {
      snprintf(why, whysz, "layer=%u judged=%u mismatch=%u", layer, *judged, *mismatch);
      return 0;
   }
   return 1;
}

/* 一份网格形状画一轮并判读：layers 层目标、清屏、DispatchMesh 一次、拷贝、执行加等待，
 * 再逐层按各自的矩形表判。judged 与 mismatch 累计；失败的一步写进 why。 */
static int
d12p_cache_mdb_draw(unsigned idx, ID3D12Device *dev, const char *name, ID3D12RootSignature *rs,
                    ID3D12PipelineState *pso, unsigned layers, UINT gx, UINT gy, UINT gz,
                    const D12P_MESH_RECT *const rects[2], const unsigned nrects[2], unsigned *judged,
                    unsigned *mismatch, char *why, size_t whysz)
{
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_CMD_RUN run;
   const char *stage = "";
   HRESULT th, ph, close_hr;
   unsigned j = 0, m = 0;
   int ok = 1;

   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   *judged = 0;
   *mismatch = 0;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, layers, 1,
                               D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   if (FAILED(th) || FAILED(ph)) {
      snprintf(why, whysz, "reason=target stage=%s target_hr=0x%08lx pass_hr=0x%08lx", stage,
               (unsigned long)th, (unsigned long)ph);
      goto out;
   }
   {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_mesh_begin(cl, &t, rs, pso);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, gx, gy, gz);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      close_hr = cl->lpVtbl->Close(cl);
      memset(&run, 0, sizeof(run));
      run.wait = WAIT_FAILED;
      d12p_cmd_execute_wait(dev, pass.base.queue, cl, &run);
      if (FAILED(close_hr)) {
         snprintf(why, whysz, "reason=close hr=0x%08lx", (unsigned long)close_hr);
         ok = 0;
      } else if (run.wait != WAIT_OBJECT_0) {
         d12p_cmd_stage_why(why, whysz, "run", &run);
         ok = 0;
      } else if (dev->lpVtbl->GetDeviceRemovedReason(dev) != S_OK) {
         snprintf(why, whysz, "reason=removed hr=0x%08lx",
                  (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         ok = 0;
      }
   }
   for (unsigned l = 0; ok && l < layers; l++) {
      ok = d12p_cache_mdb_judge_layer(idx, name, &t, l, rects[l], nrects[l], &j, &m, why, whysz);
      *judged += j;
      *mismatch += m;
   }
out:
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   return ok;
}

/* 用一份网格形状的矩形表建一份矩形的副本（格表转为矩形用 d12p_mesh_rects_set_cells 的
 * 同一算法，但那一组是 -mesh 的全局表，这里不改它）。 */
static void
d12p_cache_mdb_cells_rects(const D12P_MESH_CELL *cells, unsigned n, D12P_MESH_RECT *out)
{
   for (unsigned i = 0; i < n; i++) {
      out[i].x0 = (cells[i].cell % 8u) * 8u;
      out[i].y0 = (cells[i].cell / 8u) * 8u;
      out[i].x1 = out[i].x0 + 8u;
      out[i].y1 = out[i].y0 + 8u;
      memcpy(out[i].rgba, cells[i].rgba, 4);
   }
}

/* 用取回的补空片元段管线状态跑一次遮挡查询：清深度、直接建的 prep 管线状态画一遍、在
 * 深度范围 [0.25, 0.75] 内画一遍并计数。期望与 -dbt 的 dbt_occlusion 相同（512 个采样）。 */
static HRESULT
d12p_cache_mdb_dbt_run(unsigned idx, ID3D12Device *dev, ID3D12RootSignature *rs,
                       ID3D12PipelineState *pso_test, unsigned long long *samples, char *why, size_t whysz)
{
   D12P_DRAW_PASS pass;
   D12P_DBT_DEPTH depth;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList1 *list1 = NULL;
   ID3D12PipelineState *prep = NULL;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   const char *stage = "prep_pso";
   HRESULT hr, close_hr = E_FAIL, read_hr = E_FAIL, removed;

   memset(&pass, 0, sizeof(pass));
   memset(&depth, 0, sizeof(depth));
   memset(&run, 0, sizeof(run));
   *samples = 0;
   hr = d12p_dbt_pso(dev, rs, NULL, 1, 0, 0, 1, D3D12_DEPTH_WRITE_MASK_ALL,
                     D3D12_COMPARISON_FUNC_ALWAYS, 0, DXGI_FORMAT_D32_FLOAT, &prep);
   if (SUCCEEDED(hr))
      hr = d12p_dbt_depth_create(dev, 1, 0, &depth, &stage);
   if (SUCCEEDED(hr)) {
      stage = "direct_pass";
      hr = d12p_draw_pass_create(dev, &pass);
   }
   if (SUCCEEDED(hr)) {
      stage = "command_list1";
      hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&list1);
   }
   if (SUCCEEDED(hr)) {
      stage = "query_heap";
      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
      qd.Count = 1;
      hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qheap);
   }
   if (SUCCEEDED(hr)) {
      stage = "query_readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE, &qrb);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, NULL, &depth, 1.0f);
      d12p_dbt_draw(cl, rs, prep, NULL, &depth, 0);
      list1->lpVtbl->OMSetDepthBounds(list1, 0.25f, 0.75f);
      cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      d12p_dbt_draw(cl, rs, pso_test, NULL, &depth, 0);
      cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, qrb, 0);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         D3D12_RANGE all = { 0, 8 };
         void *p = NULL;

         read_hr = qrb->lpVtbl->Map(qrb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            memcpy(samples, p, sizeof(*samples));
            qrb->lpVtbl->Unmap(qrb, 0, NULL);
         }
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_CACHE_TAG " a%u test=%s stage=occlusion samples=%llu expected=512 close_hr=0x%08lx wait=%lu "
          "removed=0x%08lx\n",
          idx, D12P_CACHE_MDB_TEST, *samples, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)removed);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=%s hr=0x%08lx", stage, (unsigned long)hr);
   } else if (FAILED(close_hr)) {
      snprintf(why, whysz, "step=close hr=0x%08lx", (unsigned long)close_hr);
   } else if (run.wait != WAIT_OBJECT_0) {
      snprintf(why, whysz, "step=run wait=%lu hr=0x%08lx", (unsigned long)run.wait,
               (unsigned long)run.fence_hr);
   } else if (removed != S_OK) {
      snprintf(why, whysz, "step=run removed=0x%08lx", (unsigned long)removed);
   } else if (FAILED(read_hr)) {
      snprintf(why, whysz, "step=read hr=0x%08lx", (unsigned long)read_hr);
   } else if (*samples != 512) {
      snprintf(why, whysz, "step=read samples=%llu expected=512", *samples);
      hr = E_FAIL;
   }
   if (qrb != NULL)   qrb->lpVtbl->Release(qrb);
   if (qheap != NULL) qheap->lpVtbl->Release(qheap);
   if (prep != NULL)  prep->lpVtbl->Release(prep);
   if (list1 != NULL) list1->lpVtbl->Release(list1);
   d12p_dbt_depth_destroy(&depth);
   d12p_draw_pass_destroy(&pass);
   return hr;
}

/* cache_lib_mdb：在一个空库里存三份形状，序列化到内存后建新库，用
 * ID3D12PipelineLibrary1 按同名同流描述 LoadPipeline 取回，再各跑一轮。
 *   ms_tri：网格 `mesh_tri_ms` 加像素 `mesh_color_ps`，DispatchMesh(1,1,1)，判 x[8,24) y[8,24)。
 *   as_ms：放大 `mesh_payload_as`、网格 `mesh_payload_ms`、像素 `mesh_color_ps`，
 *          DispatchMesh(2,2,1)，判 8 格（期望同 -mesh 的 as_ms）。
 *   dbt_occlusion：补空片元段（`dbt_depth_vs`，没有像素段、没有渲染目标、深度范围打开），
 *          跑一次遮挡查询，期望 512 个采样（开发板实测，同 -dbt 的 dbt_occlusion）。
 * 网格形状在 MeshShaderTier 为 0 时各写一行 skip=mesh_tier_0；补空片元段在
 * DepthBoundsTestSupported 为 0 时写 skip=depth_bounds_unsupported。带放大或网格段的管线状态
 * 在本机的运行时上存得进、载不回（LoadPipeline 回 E_INVALIDARG），这两种形状各写一行
 * skip=runtime_refuses_mesh_psos，不判失败。没有一份能跑时整项 SKIP。 */
static void
d12p_cache_lib_mdb(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   enum { SHAPE_MS_TRI = 0, SHAPE_AS_MS = 1, SHAPE_DBT = 2, SHAPE_COUNT = 3 };
   static const char *const names[SHAPE_COUNT] = { "ms_tri", "as_ms", "dbt_occlusion" };
   static const WCHAR *const lib_names[SHAPE_COUNT] = {
      d12p_cache_mdb_ms_tri_name, d12p_cache_mdb_as_ms_name, d12p_cache_mdb_dbt_name,
   };
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7;
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 o2;
   const struct d12p_pso_dxil *as = d12p_mesh_find("mesh_payload_as");
   const struct d12p_pso_dxil *ms_tri = d12p_mesh_find("mesh_tri_ms");
   const struct d12p_pso_dxil *ms_payload = d12p_mesh_find("mesh_payload_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   const struct d12p_pso_dxil *vs = d12p_dbt_find("dbt_depth_vs");
   D12P_MESH_STREAM mstream[2];
   D12P_DBT_PSO_STREAM dstream;
   const void *stream[SHAPE_COUNT];
   size_t stream_bytes[SHAPE_COUNT];
   ID3D12PipelineState *pso[SHAPE_COUNT] = { NULL, NULL, NULL };
   D12P_MESH_RECT cells[D12P_MESH_MAX_RECTS];
   D12P_MESH_RECT plaq;
   const D12P_MESH_RECT *rects[2];
   unsigned nrects[2];
   HRESULT store_hr[SHAPE_COUNT], load_hr[SHAPE_COUNT];
   unsigned judged[SHAPE_COUNT], mismatch[SHAPE_COUNT], ran = 0;
   int refused[SHAPE_COUNT];
   char why[SHAPE_COUNT][192];
   ID3D12RootSignature *rs = NULL;
   ID3D12Device1 *dev1 = NULL;
   ID3D12PipelineLibrary *lib = NULL;
   ID3D12PipelineLibrary1 *lib1 = NULL;
   void *blob = NULL;
   SIZE_T blob_bytes = 0;
   char first[256] = "";
   unsigned tier = 0;
   int dbt_ok;
   HRESULT hr;
   int ok = 1;

   (void)ctx;
   memset(mstream, 0, sizeof(mstream));
   memset(&dstream, 0, sizeof(dstream));
   memset(pso, 0, sizeof(pso));
   memset(why, 0, sizeof(why));
   memset(cells, 0, sizeof(cells));
   memset(&plaq, 0, sizeof(plaq));
   memset(refused, 0, sizeof(refused));
   for (unsigned i = 0; i < SHAPE_COUNT; i++) {
      store_hr[i] = E_FAIL;
      load_hr[i] = E_FAIL;
      judged[i] = 0;
      mismatch[i] = 0;
      stream[i] = NULL;
      stream_bytes[i] = 0;
   }
   if (g_cache_second) {
      d12p_test_skip(D12P_CACHE_MDB_TEST, idx, "second_mode_loads_file_only");
      return;
   }

   memset(&o7, 0, sizeof(o7));
   if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS7, &o7, (UINT)sizeof(o7))))
      tier = (unsigned)o7.MeshShaderTier;
   memset(&o2, 0, sizeof(o2));
   dbt_ok = SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &o2,
                                                       (UINT)sizeof(o2))) &&
              o2.DepthBoundsTestSupported;
   const unsigned can_mesh = tier != 0u;
   if (!can_mesh && !dbt_ok) {
      for (unsigned i = 0; i < SHAPE_COUNT; i++)
         printf("%s a%u test=%s shape=%s skip=%s\n", D12P_CACHE_TAG, idx, D12P_CACHE_MDB_TEST, names[i],
                i == SHAPE_DBT ? "depth_bounds_unsupported" : "mesh_tier_0");
      d12p_test_skip(D12P_CACHE_MDB_TEST, idx, "mesh_tier_0");
      return;
   }

   /* 空库、空根签名（三份形状都用同一张空根签名，网格与补空片元段的描述本来就是同一张）。 */
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device1, (void **)&dev1);
   if (SUCCEEDED(hr) && dev1 != NULL)
      hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, NULL, 0, &IID_ID3D12PipelineLibrary, (void **)&lib);
   else if (SUCCEEDED(hr))
      hr = E_NOINTERFACE;
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   {
      D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
      const char *stage = "rs";

      d12p_pso_fill_empty(&ver);
      hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (FAILED(hr) || rs == NULL) {
      snprintf(first, sizeof(first), "step=rs hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }

   /* 三份形状各建一份流与直接建的管线状态，存进库。流留到载入那一半。 */
   if (can_mesh) {
      if (!d12p_pso_container_ok(ms_tri) || !d12p_pso_container_ok(ps)) {
         snprintf(first, sizeof(first), "shape=ms_tri reason=shader");
         ok = 0;
      } else {
         d12p_cache_stream_mesh(&mstream[0], rs, NULL, ms_tri, ps, NULL, NULL);
         if (mstream[0].overflow) {
            snprintf(first, sizeof(first), "shape=ms_tri reason=stream");
            ok = 0;
         } else {
            stream[SHAPE_MS_TRI] = mstream[0].q;
            stream_bytes[SHAPE_MS_TRI] = mstream[0].used;
            hr = d12p_cache_stream_pso(dev, stream[SHAPE_MS_TRI], stream_bytes[SHAPE_MS_TRI],
                                       &pso[SHAPE_MS_TRI]);
            if (FAILED(hr) || pso[SHAPE_MS_TRI] == NULL) {
               store_hr[SHAPE_MS_TRI] = FAILED(hr) ? hr : E_FAIL;
               snprintf(why[SHAPE_MS_TRI], sizeof(why[SHAPE_MS_TRI]), "reason=pso hr=0x%08lx",
                        (unsigned long)store_hr[SHAPE_MS_TRI]);
               ok = 0;
            } else {
               store_hr[SHAPE_MS_TRI] = lib->lpVtbl->StorePipeline(lib, lib_names[SHAPE_MS_TRI],
                                                                   pso[SHAPE_MS_TRI]);
               if (FAILED(store_hr[SHAPE_MS_TRI]))
                  snprintf(why[SHAPE_MS_TRI], sizeof(why[SHAPE_MS_TRI]), "reason=store hr=0x%08lx",
                           (unsigned long)store_hr[SHAPE_MS_TRI]);
            }
         }
      }
      if (!d12p_pso_container_ok(as) || !d12p_pso_container_ok(ms_payload) || !d12p_pso_container_ok(ps)) {
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=as_ms reason=shader");
         ok = 0;
      } else {
         d12p_cache_stream_mesh(&mstream[1], rs, as, ms_payload, ps, NULL, NULL);
         if (mstream[1].overflow) {
            if (first[0] == '\0')
               snprintf(first, sizeof(first), "shape=as_ms reason=stream");
            ok = 0;
         } else {
            stream[SHAPE_AS_MS] = mstream[1].q;
            stream_bytes[SHAPE_AS_MS] = mstream[1].used;
            hr = d12p_cache_stream_pso(dev, stream[SHAPE_AS_MS], stream_bytes[SHAPE_AS_MS],
                                       &pso[SHAPE_AS_MS]);
            if (FAILED(hr) || pso[SHAPE_AS_MS] == NULL) {
               store_hr[SHAPE_AS_MS] = FAILED(hr) ? hr : E_FAIL;
               snprintf(why[SHAPE_AS_MS], sizeof(why[SHAPE_AS_MS]), "reason=pso hr=0x%08lx",
                        (unsigned long)store_hr[SHAPE_AS_MS]);
               ok = 0;
            } else {
               store_hr[SHAPE_AS_MS] = lib->lpVtbl->StorePipeline(lib, lib_names[SHAPE_AS_MS],
                                                                   pso[SHAPE_AS_MS]);
               if (FAILED(store_hr[SHAPE_AS_MS]))
                  snprintf(why[SHAPE_AS_MS], sizeof(why[SHAPE_AS_MS]), "reason=store hr=0x%08lx",
                           (unsigned long)store_hr[SHAPE_AS_MS]);
            }
         }
      }
   } else {
      printf("%s a%u test=%s shape=ms_tri skip=mesh_tier_0\n", D12P_CACHE_TAG, idx, D12P_CACHE_MDB_TEST);
      printf("%s a%u test=%s shape=as_ms skip=mesh_tier_0\n", D12P_CACHE_TAG, idx, D12P_CACHE_MDB_TEST);
   }
   if (dbt_ok) {
      if (!d12p_pso_container_ok(vs)) {
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=dbt_occlusion reason=shader");
         ok = 0;
      } else {
         d12p_cache_mdb_dbt_stream(&dstream, rs, vs);
         stream[SHAPE_DBT] = &dstream;
         stream_bytes[SHAPE_DBT] = sizeof(dstream);
         hr = d12p_cache_stream_pso(dev, stream[SHAPE_DBT], stream_bytes[SHAPE_DBT], &pso[SHAPE_DBT]);
         if (FAILED(hr) || pso[SHAPE_DBT] == NULL) {
            store_hr[SHAPE_DBT] = FAILED(hr) ? hr : E_FAIL;
            snprintf(why[SHAPE_DBT], sizeof(why[SHAPE_DBT]), "reason=pso hr=0x%08lx",
                     (unsigned long)store_hr[SHAPE_DBT]);
            ok = 0;
         } else {
            store_hr[SHAPE_DBT] = lib->lpVtbl->StorePipeline(lib, lib_names[SHAPE_DBT], pso[SHAPE_DBT]);
            if (FAILED(store_hr[SHAPE_DBT]))
               snprintf(why[SHAPE_DBT], sizeof(why[SHAPE_DBT]), "reason=store hr=0x%08lx",
                        (unsigned long)store_hr[SHAPE_DBT]);
         }
      }
   } else {
      printf("%s a%u test=%s shape=dbt_occlusion skip=depth_bounds_unsupported\n", D12P_CACHE_TAG, idx,
             D12P_CACHE_MDB_TEST);
   }
   if (!ok) {
      /* 已存进去的部分照样序列化，取回后能跑的形状仍判；建的失败写进第一行原因。 */
      if (first[0] == '\0')
         snprintf(first, sizeof(first), "reason=store");
   }
   for (unsigned i = 0; i < SHAPE_COUNT; i++) {
      if (pso[i] != NULL) {
         pso[i]->lpVtbl->Release(pso[i]);
         pso[i] = NULL;
      }
   }
   /* 一条都没存进去时不必再走载入那一半。 */
   {
      unsigned stored = 0;

      for (unsigned i = 0; i < SHAPE_COUNT; i++)
         if (stream[i] != NULL && SUCCEEDED(store_hr[i]))
            stored++;
      if (stored == 0) {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "step=store stored=0");
         goto report;
      }
   }

   /* 序列化到内存，放掉库，用这份数据建新库并取 Library1。 */
   blob_bytes = lib->lpVtbl->GetSerializedSize(lib);
   if (blob_bytes == 0 || blob_bytes > (SIZE_T)D12P_CACHE_MAX_BYTES) {
      snprintf(first, sizeof(first), "step=serialize bytes=%llu", (unsigned long long)blob_bytes);
      ok = 0;
      goto report;
   }
   blob = malloc((size_t)blob_bytes);
   hr = blob != NULL ? lib->lpVtbl->Serialize(lib, blob, blob_bytes) : E_OUTOFMEMORY;
   if (FAILED(hr) || blob == NULL) {
      snprintf(first, sizeof(first), "step=serialize hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   lib->lpVtbl->Release(lib);
   lib = NULL;
   hr = dev1->lpVtbl->CreatePipelineLibrary(dev1, blob, blob_bytes, &IID_ID3D12PipelineLibrary,
                                            (void **)&lib);
   if (SUCCEEDED(hr) && lib == NULL)
      hr = E_FAIL;
   if (FAILED(hr) || lib == NULL) {
      snprintf(first, sizeof(first), "step=library_load hr=0x%08lx", (unsigned long)hr);
      ok = 0;
      goto report;
   }
   hr = lib->lpVtbl->QueryInterface(lib, &IID_ID3D12PipelineLibrary1, (void **)&lib1);
   if (FAILED(hr) || lib1 == NULL) {
      snprintf(first, sizeof(first), "step=library1 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      ok = 0;
      goto report;
   }

   /* 按同名同流描述取回，能跑的形状各跑一轮。 */
   rects[0] = &plaq;
   rects[1] = NULL;
   nrects[0] = 1;
   nrects[1] = 0;
   for (unsigned i = 0; i < SHAPE_COUNT; i++) {
      D3D12_PIPELINE_STATE_STREAM_DESC desc;

      if (stream[i] == NULL)
         continue;
      memset(&desc, 0, sizeof(desc));
      desc.SizeInBytes = stream_bytes[i];
      desc.pPipelineStateSubobjectStream = (void *)stream[i];
      hr = lib1->lpVtbl->LoadPipeline(lib1, lib_names[i], &desc, &IID_ID3D12PipelineState, (void **)&pso[i]);
      load_hr[i] = hr;
      if (SUCCEEDED(hr) && pso[i] == NULL)
         load_hr[i] = E_FAIL;
      if (FAILED(load_hr[i])) {
         /* 带放大或网格段的管线状态在本机的 D3D12 运行时上存得进、载不回：运行时的库
          * 按不带这两段的描述比对，载入时返回 E_INVALIDARG。WARP 与两个厂商的硬件适配器
          * 实测相同（见 testing.md 的验证记录）。这一种按跳过记一行，不判失败；换到支持
          * 这两段的运行时上照常判。 */
         if (i != SHAPE_DBT && load_hr[i] == E_INVALIDARG) {
            refused[i] = 1;
            printf("%s a%u test=%s shape=%s skip=runtime_refuses_mesh_psos load=0x%08lx\n", D12P_CACHE_TAG,
                   idx, D12P_CACHE_MDB_TEST, names[i], (unsigned long)load_hr[i]);
            continue;
         }
         snprintf(why[i], sizeof(why[i]), "reason=load hr=0x%08lx", (unsigned long)load_hr[i]);
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s %s", names[i], why[i]);
         continue;
      }
      ran++;
      if (i == SHAPE_DBT) {
         unsigned long long samples = 0;

         hr = d12p_cache_mdb_dbt_run(idx, dev, rs, pso[i], &samples, why[i], sizeof(why[i]));
         judged[i] = 1;
         mismatch[i] = samples == 512u ? 0 : 1;
      } else {
         if (i == SHAPE_MS_TRI) {
            plaq.x0 = 8;
            plaq.y0 = 8;
            plaq.x1 = 24;
            plaq.y1 = 24;
            memcpy(plaq.rgba, d12p_mesh_green, 4);
            rects[0] = &plaq;
            nrects[0] = 1;
         } else {
            d12p_cache_mdb_cells_rects(d12p_mesh_asms_cells, 8, cells);
            rects[0] = cells;
            nrects[0] = 8;
         }
         d12p_cache_mdb_draw(idx, dev, names[i], rs, pso[i], 1, i == SHAPE_AS_MS ? 2u : 1u,
                             i == SHAPE_AS_MS ? 2u : 1u, 1, rects, nrects, &judged[i], &mismatch[i], why[i],
                             sizeof(why[i]));
         hr = (mismatch[i] == 0 && judged[i] != 0) ? S_OK : E_FAIL;
      }
      if (FAILED(hr) || why[i][0] != '\0') {
         ok = 0;
         if (first[0] == '\0')
            snprintf(first, sizeof(first), "shape=%s judged=%u mismatch=%u %s", names[i], judged[i],
                     mismatch[i], why[i]);
      }
   }

report:
   for (unsigned i = 0; i < SHAPE_COUNT; i++) {
      if (stream[i] == NULL || refused[i])
         continue;
      printf("%s a%u test=%s shape=%s store=0x%08lx load=0x%08lx judged=%u mismatch=%u\n", D12P_CACHE_TAG,
             idx, D12P_CACHE_MDB_TEST, names[i], (unsigned long)store_hr[i], (unsigned long)load_hr[i],
             judged[i], mismatch[i]);
   }
   if (!ok)
      d12p_test(D12P_CACHE_MDB_TEST, 0, first[0] != '\0' ? first : "reason=no_shape");
   else if (ran != 0)
      d12p_test(D12P_CACHE_MDB_TEST, 1, "");
   else
      d12p_test_skip(D12P_CACHE_MDB_TEST, idx, "no_shape_loaded");

   for (unsigned i = 0; i < SHAPE_COUNT; i++) {
      if (pso[i] != NULL)
         pso[i]->lpVtbl->Release(pso[i]);
   }
   if (lib1 != NULL)
      lib1->lpVtbl->Release(lib1);
   if (lib != NULL)
      lib->lpVtbl->Release(lib);
   if (dev1 != NULL)
      dev1->lpVtbl->Release(dev1);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (blob != NULL)
      free(blob);
}

/* cache_cpso_vmesh：建 `vi_mesh`（网格加视图实例化、两个视图、两层目标）的管线状态，
 * GetCachedBlob 取数据，再以同一份流加 CACHED_PSO 建第二份，画一轮按 -mesh 的 vi_mesh
 * 期望判（第 0 层红、第 1 层蓝，方块 x[8,56) y[8,56)）。MeshShaderTier 为 0 时整项
 * SKIP reason=mesh_tier_0，ViewInstancingTier 为 0 时 SKIP reason=view_instancing_tier；
 * 带网格段的这份加 CachedPSO 时 CreatePipelineState 回 E_INVALIDARG，按 SKIP
 * reason=runtime_refuses_cached_mesh_psos 记一行（同一份带视图实例化的图形流加 CachedPSO
 * 建得成）。运行时是否经管线库把 CachedPSO 交给驱动不由探针判，只核对应用侧的三步与读回。 */
static void
d12p_cache_cpso_vmesh(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   const struct d12p_pso_dxil *ms = d12p_mesh_find("mesh_vi_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_MESH_STREAM mstream;
   D12P_MESH_RECT rects[2][1];
   const D12P_MESH_RECT *rp[2];
   unsigned nr[2];
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7;
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;
   ID3D12RootSignature *rs = NULL;
   ID3DBlob *blob = NULL;
   ID3D12PipelineState *pso = NULL, *pso_cached = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned judged = 0, mismatch = 0, tier = 0, vitier = 0;
   SIZE_T bytes = 0;
   HRESULT hr_blob = E_FAIL, hr_create = E_FAIL, hr;

   (void)ctx;
   memset(&vi, 0, sizeof(vi));
   memset(&mstream, 0, sizeof(mstream));
   memset(rects, 0, sizeof(rects));
   if (g_cache_second) {
      d12p_test_skip(D12P_CACHE_CPSO_VMESH_TEST, idx, "second_mode_loads_file_only");
      return;
   }
   memset(&o7, 0, sizeof(o7));
   if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS7, &o7, (UINT)sizeof(o7))))
      tier = (unsigned)o7.MeshShaderTier;
   memset(&o3, 0, sizeof(o3));
   if (SUCCEEDED(dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3))))
      vitier = (unsigned)o3.ViewInstancingTier;
   if (tier == 0u) {
      d12p_test_skip(D12P_CACHE_CPSO_VMESH_TEST, idx, "mesh_tier_0");
      return;
   }
   if (vitier == 0u) {
      d12p_test_skip(D12P_CACHE_CPSO_VMESH_TEST, idx, "view_instancing_tier");
      return;
   }
   if (!d12p_pso_container_ok(ms) || !d12p_pso_container_ok(ps)) {
      snprintf(why, sizeof(why), "reason=shader");
      goto report;
   }
   vi.ViewInstanceCount = 2;
   vi.pViewInstanceLocations = loc;
   vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
   {
      D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

      d12p_pso_fill_empty(&ver);
      stage = "rs";
      hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (FAILED(hr) || rs == NULL) {
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      goto report;
   }

   /* 第一份：直接建，取缓存数据。 */
   d12p_cache_stream_mesh(&mstream, rs, NULL, ms, ps, &vi, NULL);
   if (mstream.overflow) {
      snprintf(why, sizeof(why), "reason=stream");
      goto report;
   }
   hr = d12p_cache_stream_pso(dev, mstream.q, mstream.used, &pso);
   if (FAILED(hr) || pso == NULL) {
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto report;
   }
   hr_blob = pso->lpVtbl->GetCachedBlob(pso, &blob);
   if (SUCCEEDED(hr_blob) && blob != NULL)
      bytes = blob->lpVtbl->GetBufferSize(blob);
   if (FAILED(hr_blob) || blob == NULL || bytes == 0) {
      snprintf(why, sizeof(why), "reason=blob hr=0x%08lx bytes=%llu", (unsigned long)hr_blob,
               (unsigned long long)bytes);
      goto report;
   }

   /* 第二份：同一份流加 CACHED_PSO。 */
   d12p_cache_stream_mesh(&mstream, rs, NULL, ms, ps, &vi, blob);
   if (mstream.overflow) {
      snprintf(why, sizeof(why), "reason=stream_cached");
      goto report;
   }
   hr_create = d12p_cache_stream_pso(dev, mstream.q, mstream.used, &pso_cached);
   if (FAILED(hr_create) || pso_cached == NULL) {
      hr_create = FAILED(hr_create) ? hr_create : E_FAIL;
      snprintf(why, sizeof(why), "reason=cached_pso hr=0x%08lx", (unsigned long)hr_create);
      goto report;
   }

   /* 画一轮：第 0 层红、第 1 层蓝。 */
   rects[0][0].x0 = 8;
   rects[0][0].y0 = 8;
   rects[0][0].x1 = 56;
   rects[0][0].y1 = 56;
   memcpy(rects[0][0].rgba, d12p_mesh_prim0, 4);
   rects[1][0] = rects[0][0];
   memcpy(rects[1][0].rgba, d12p_mesh_prim1, 4);
   rp[0] = rects[0];
   rp[1] = rects[1];
   nr[0] = 1;
   nr[1] = 1;
   d12p_cache_mdb_draw(idx, dev, D12P_CACHE_CPSO_VMESH_TEST, rs, pso_cached, 2, 1, 1, 1, rp, nr, &judged,
                       &mismatch, why, sizeof(why));
   if (mismatch != 0 && why[0] == '\0')
      snprintf(why, sizeof(why), "reason=readback judged=%u mismatch=%u", judged, mismatch);

report:
   printf("%s a%u test=%s blob=0x%08lx bytes=%llu create=0x%08lx judged=%u mismatch=%u\n", D12P_CACHE_TAG,
          idx, D12P_CACHE_CPSO_VMESH_TEST, (unsigned long)hr_blob, (unsigned long long)bytes,
          (unsigned long)hr_create, judged, mismatch);
   /* 带网格段的管线状态在本机的运行时上加 CACHED_PSO 建第二份返回 E_INVALIDARG（网格与
    * 放大两段没有进运行时的缓存数据；同一份带视图实例化的图形流加 CACHED_PSO 建得成）。
    * WARP 与两个厂商的硬件适配器实测相同（见 testing.md 的验证记录）。这一种按跳过记一行，
    * 不判失败；换到支持这两段的运行时上照常判。 */
   if (FAILED(hr_create) && hr_create == E_INVALIDARG)
      d12p_test_skip(D12P_CACHE_CPSO_VMESH_TEST, idx, "runtime_refuses_cached_mesh_psos");
   else
      d12p_test(D12P_CACHE_CPSO_VMESH_TEST, judged > 0 && mismatch == 0 && why[0] == '\0', why);

   if (pso_cached != NULL)
      pso_cached->lpVtbl->Release(pso_cached);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (blob != NULL)
      blob->lpVtbl->Release(blob);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* ---- 组 ---------------------------------------------------------------------- */

/* -second 只核对跨进程：库文件不在时整组 SKIP（原因行写路径与 reason=no_library），
 * 与其它组缺前提时的写法相同，不当作失败。 */
static int
d12p_cache_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   WCHAR path[MAX_PATH + 1];
   char path_txt[MAX_PATH * 2];

   (void)dev;
   (void)ctx;
   if (!g_cache_second)
      return 1;
   d12p_cache_path(path, sizeof(path) / sizeof(path[0]));
   d12p_w2u(path, path_txt, sizeof(path_txt));
   if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
      return 1;
   printf("%s file path=\"%s\" missing reason=no_library\n", D12P_CACHE_TAG, path_txt);
   d12p_cache_skip("cache", idx, (unsigned long)HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),
                   "reason=no_library");
   return 0;
}

static const D12P_SUBTEST d12p_cache_tests[] = {
   { "cache", NULL, d12p_cache_one },
   { D12P_CACHE_STAGE_TEST, NULL, d12p_cache_lib_stage },
   { "cache_lib_gts", NULL, d12p_cache_lib_gts },
   { D12P_CACHE_VINST_TEST, NULL, d12p_cache_lib_vinst },
   { D12P_CACHE_MDB_TEST, NULL, d12p_cache_lib_mdb },
   { D12P_CACHE_CPSO_TESS_SO_TEST, NULL, d12p_cache_cpso_tess_so },
   { D12P_CACHE_CPSO_VMESH_TEST, NULL, d12p_cache_cpso_vmesh },
};
static const D12P_GROUP d12p_cache_group = {
   d12p_cache_tests, (unsigned)(sizeof(d12p_cache_tests) / sizeof(d12p_cache_tests[0])), d12p_cache_gate,
};

#endif
