/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_tile.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -tile 组（文档 docs\d3d12\testing\probe-12x\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具、命令等待与 -draw 两组之后包含一次，不单独编译。
 * 用那里的判定（d12p_test、d12p_test_skip、d12p_skip_line）、建设备与查能力
 * （d12p_create12、d12p_devcaps、d12p_caps_line、d12p_caps_core_only）、子测试之间
 * 换设备（d12p_gfx_ensure_device）、计时（d12p_ticks、d12p_us_since）、缓冲与纹理描述
 * （d12p_buffer_desc、d12p_buffer_create、d12p_tex_texture_desc、d12p_tex_heap、
 * d12p_tex_format_name）、状态转换（d12p_compute_transition）、直接队列三件套
 * （d12p_draw_pass_create、d12p_draw_pass_destroy）、执行与等待（D12P_CMD_RUN、
 * d12p_cmd_execute_wait、d12p_cmd_run_why）以及看门狗限时（d12p_share_ms）。
 *
 * 本组在每个目标适配器上按 11_0 建一次设备与直接队列，先打印平铺能力（tile_caps），
 * TiledResourcesTier 为 0 时其余全部子测试整组 SKIP（reason=tier）；否则运行保留缓冲、
 * 四张保留纹理（A、C、D、E）的 GetResourceTiling 核对、UpdateTileMappings 的三组写读回
 * 用例与 SKIP/NULL 核对（tile_map_rw）、两块堆映射同一资源（tile_map_two_heaps）、
 * CopyTileMappings（tile_copy_mappings）、CopyTiles 双向与 200000 字节部分末块
 * （tile_copytiles_to_buffer、tile_copytiles_from_buffer）、两资源别名共享与 ALIASING 屏障
 * （tile_alias_reuse）、先放堆再解映释放资源（tile_heap_first），以及队列 GPU 等一个由 CPU
 * 以后才信号的栅栏期间的块映射、映射拷贝与待做零页绑定（tile_queued_wait、
 * tile_queued_pending），以及按 GPU 地址写保留缓冲的两个入口：WriteBufferImmediate
 * （tile_reserved_write_immediate）与流输出（tile_reserved_so，着色器沿用 -gts 组的
 * gts_so_vs）。给 -tier2 时再运行层级 2 的六项（tier2_null_read、
 * tier2_filter_straddle、tier2_feedback、tier2_minlod、tier2_minmax、tier2_copy_dst_null）；
 * tier < 2 时该六项打 SKIP reason=tier。
 *
 * 全部离屏，不开窗口，不绘制任何屏幕内容；写入仅限本程序自己建立的资源与堆。
 * 看门狗缺省 60000 ms（-t 改，取值范围 1000～600000 ms），超时打印 WATCHDOG 与 RESULT
 * 后以退出码 4 终止进程。
 */
#ifndef D12PROBE_TILE_H
#define D12PROBE_TILE_H

#include <math.h> /* floorf、ceilf、fabsf：tile_filter_straddle 与 footprint 期望计算 */
#include "d3d12probe_tile_dxil.h"

#define D12P_TILE_TAG "D12P-TILE"

/* 一块平铺页的大小（64 KiB） */
#define D12P_TILE_BYTES D3D12_TILED_RESOURCE_TILE_SIZE_IN_BYTES
/* tile_create_buffer 与 CopyTiles 缓冲项的保留缓冲大小、块数及末块有效字节：按 200000 字节的保留缓冲与 64 KiB 的标准块算出，末块有效字节是 200000 减去整块数 × 65536 */
#define D12P_TILE_BUF_BYTES 200000ull
#define D12P_TILE_BUF_TILES 4u
#define D12P_TILE_BUF_TAIL_BYTES (200000u - 3u * D12P_TILE_BYTES)
/* CopyTiles 纹理盒 (1,2) 2×1 的缓冲起始偏移：2 × 65536 = 131072（D12P_TILE_COPY_OFFSET） */
#define D12P_TILE_COPY_OFFSET 131072ull

/* tile_map_rw / tile_map_two_heaps / tile_copy_mappings / CopyTiles / tier2 使用的 512×512 RGBA8 纹理规格 */
#define D12P_TILE_TEX_W 512u
#define D12P_TILE_TEX_H 512u
#define D12P_TILE_TEX_MIPS 3u
#define D12P_TILE_TEX_TILES 16u
#define D12P_TILE_STD_W 128u
#define D12P_TILE_STD_H 128u
#define D12P_TILE_STD_BPP 4u
#define D12P_TILE_STD_PITCH (D12P_TILE_STD_W * D12P_TILE_STD_BPP)
#define D12P_TILE_RW_HEAP_TILES 32u
#define D12P_TILE_RW_TOTAL_TILES 21u
#define D12P_TILE_TWO_HEAP_TILES 16u
#define D12P_TILE_MAX_MIPS 16u
#define D12P_TILE_BASE_COUNT 17u

/* ---- 看门狗 ---------------------------------------------------------------- */

typedef struct D12P_TILE_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_TILE_WD;

static unsigned long long g_tile_wd_t0;
static volatile unsigned g_tile_wd_idx;
static const char *volatile g_tile_wd_test = "start";
static const char *volatile g_tile_wd_step = "start";

static void
d12p_tile_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_tile_wd_idx = idx;
   g_tile_wd_test = test;
   g_tile_wd_step = step;
}

static DWORD WINAPI
d12p_tile_watchdog(LPVOID arg)
{
   D12P_TILE_WD *wd = (D12P_TILE_WD *)arg;

   if (WaitForSingleObject(wd->stop, (DWORD)d12p_share_ms) == WAIT_TIMEOUT) {
      printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu\n", D12P_TILE_TAG, g_tile_wd_idx, g_tile_wd_test,
             g_tile_wd_step, d12p_us_since(g_tile_wd_t0) / 1000ull);
      printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
      /* 主线程可能阻塞在驱动调用里：不运行 DLL 卸载与 atexit */
      TerminateProcess(GetCurrentProcess(), 4);
   }
   return 0;
}

static int
d12p_tile_wd_start(D12P_TILE_WD *wd)
{
   memset(wd, 0, sizeof(*wd));
   g_tile_wd_t0 = d12p_ticks();
   d12p_tile_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_tile_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_tile_wd_stop(D12P_TILE_WD *wd)
{
   if (wd->stop != NULL)
      SetEvent(wd->stop);
   if (wd->thread != NULL) {
      WaitForSingleObject(wd->thread, 1000u);
      CloseHandle(wd->thread);
   }
   if (wd->stop != NULL)
      CloseHandle(wd->stop);
   memset(wd, 0, sizeof(*wd));
}

/* ---- 公共小工具 ------------------------------------------------------------ */

static UINT
d12p_tile_query_tier(ID3D12Device *dev, HRESULT *out_hr)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opt0;
   HRESULT hr;

   memset(&opt0, 0, sizeof(opt0));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opt0, (UINT)sizeof(opt0));
   if (out_hr != NULL)
      *out_hr = hr;
   return SUCCEEDED(hr) ? (UINT)opt0.TiledResourcesTier : 0u;
}

/* 保留二维纹理描述：布局固定 64KB_UNDEFINED_SWIZZLE，初始状态 COMMON */
static void
d12p_tile_tex2d_desc(D3D12_RESOURCE_DESC *desc, UINT width, UINT height, UINT16 mips, DXGI_FORMAT fmt)
{
   d12p_tex_texture_desc(desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, 1u, mips, fmt, 1u,
                         D3D12_RESOURCE_FLAG_NONE);
   desc->Layout = D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE;
}

/* 建一张上传缓冲，按 64 KiB 一块把每块的像素写成 patterns[slot] */
static HRESULT
d12p_tile_create_upload_slots(ID3D12Device *dev, const UINT32 *patterns, unsigned nslots, ID3D12Resource **out)
{
   const UINT64 total = (UINT64)nslots * D12P_TILE_BYTES;
   D3D12_RANGE none = { 0, 0 };
   void *mapped = NULL;
   HRESULT hr;

   *out = NULL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, out);
   if (FAILED(hr) || *out == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*out)->lpVtbl->Map(*out, 0, &none, &mapped);
   if (FAILED(hr) || mapped == NULL) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   for (unsigned s = 0; s < nslots; s++) {
      UINT32 *dst = (UINT32 *)((unsigned char *)mapped + (SIZE_T)s * D12P_TILE_BYTES);
      const UINT32 val = patterns[s];
      const unsigned ndwords = D12P_TILE_BYTES / 4u;

      for (unsigned k = 0; k < ndwords; k++)
         dst[k] = val;
   }
   (*out)->lpVtbl->Unmap(*out, 0, NULL);
   return S_OK;
}

typedef struct D12P_TILE_WRITE_OP {
   unsigned mip;
   unsigned tx;
   unsigned ty;
   unsigned slot;
} D12P_TILE_WRITE_OP;

/* 把 writes 中的已映射块经 CopyTextureRegion 从 upload 写进保留纹理，再整张拷出前 num_mips 个
 * subresource 到回读缓冲 rb，并把纹理恢复到 COMMON 供后续步骤复用。
 * 调用条件：pass 已建、res、upload、rb 与 rb_fp 非空。返回 1 表示录制、执行、等待与读回都
 * 成功；返回 0 时 why 写失败的一步与 hr，out_reset_hr、out_close_hr 与 exec 写出各步的结果。 */
static int
d12p_tile_exec_rw(ID3D12Device *dev, D12P_DRAW_PASS *pass, ID3D12Resource *res, ID3D12Resource *upload,
                  ID3D12Resource *rb, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *rb_fp, unsigned num_mips,
                  const D12P_TILE_WRITE_OP *writes, unsigned nwrites, int reset_pass, HRESULT *out_reset_hr,
                  HRESULT *out_close_hr, D12P_CMD_RUN *exec, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   HRESULT hr;

   *out_reset_hr = S_OK;
   *out_close_hr = E_FAIL;
   memset(exec, 0, sizeof(*exec));
   exec->wait = WAIT_FAILED;
   if (reset_pass) {
      hr = pass->alloc->lpVtbl->Reset(pass->alloc);
      if (FAILED(hr)) {
         *out_reset_hr = hr;
         snprintf(why, whysz, "alloc_reset_hr=0x%08lx", (unsigned long)hr);
         return 0;
      }
      hr = cl->lpVtbl->Reset(cl, pass->alloc, NULL);
      if (FAILED(hr)) {
         *out_reset_hr = hr;
         snprintf(why, whysz, "list_reset_hr=0x%08lx", (unsigned long)hr);
         return 0;
      }
   }

   if (nwrites > 0u) {
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned i = 0; i < nwrites; i++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;
         D3D12_BOX box;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = res;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = writes[i].mip;

         memset(&src, 0, sizeof(src));
         src.pResource = upload;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint.Offset = (UINT64)writes[i].slot * D12P_TILE_BYTES;
         src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
         src.PlacedFootprint.Footprint.Width = D12P_TILE_STD_W;
         src.PlacedFootprint.Footprint.Height = D12P_TILE_STD_H;
         src.PlacedFootprint.Footprint.Depth = 1u;
         src.PlacedFootprint.Footprint.RowPitch = D12P_TILE_STD_PITCH;

         box.left = 0u;
         box.top = 0u;
         box.front = 0u;
         box.right = D12P_TILE_STD_W;
         box.bottom = D12P_TILE_STD_H;
         box.back = 1u;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, writes[i].tx * D12P_TILE_STD_W, writes[i].ty * D12P_TILE_STD_H,
                                       0u, &src, &box);
      }
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
   } else {
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   }

   for (unsigned m = 0; m < num_mips; m++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = rb_fp[m];

      memset(&src, 0, sizeof(src));
      src.pResource = res;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = m;

      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
   }
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);

   *out_close_hr = cl->lpVtbl->Close(cl);
   if (FAILED(*out_close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)*out_close_hr);
      return 0;
   }
   d12p_cmd_execute_wait(dev, pass->queue, cl, exec);
   if (exec->wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", exec);
      return 0;
   }
   return 1;
}

/* 逐字节比对回读足迹 fp 内块 (tx, ty) 是否等于 32 位图样 want_dword */
static int
d12p_tile_check_tile(const unsigned char *rb_base, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp, unsigned tx,
                     unsigned ty, UINT32 want_dword, unsigned *out_x, unsigned *out_y, UINT32 *out_got)
{
   unsigned char want[4];

   want[0] = (unsigned char)(want_dword & 0xffu);
   want[1] = (unsigned char)((want_dword >> 8) & 0xffu);
   want[2] = (unsigned char)((want_dword >> 16) & 0xffu);
   want[3] = (unsigned char)((want_dword >> 24) & 0xffu);

   for (unsigned py = 0; py < D12P_TILE_STD_H; py++) {
      const unsigned char *row = rb_base + (SIZE_T)fp->Offset +
                                 (SIZE_T)(ty * D12P_TILE_STD_H + py) * fp->Footprint.RowPitch +
                                 (SIZE_T)(tx * D12P_TILE_STD_W) * D12P_TILE_STD_BPP;

      for (unsigned px = 0; px < D12P_TILE_STD_W; px++) {
         const unsigned char *p = row + (SIZE_T)px * D12P_TILE_STD_BPP;

         if (p[0] != want[0] || p[1] != want[1] || p[2] != want[2] || p[3] != want[3]) {
            *out_x = tx * D12P_TILE_STD_W + px;
            *out_y = ty * D12P_TILE_STD_H + py;
            *out_got = (UINT32)p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) | ((UINT32)p[3] << 24);
            return 0;
         }
      }
   }
   return 1;
}

/* 逐字节比对同一足迹内两块是否相同（REUSE_SINGLE_TILE 验证） */
static int
d12p_tile_compare_two_tiles(const unsigned char *rb_base, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                            unsigned tx0, unsigned ty0, unsigned tx1, unsigned ty1, unsigned *out_x,
                            unsigned *out_y)
{
   for (unsigned py = 0; py < D12P_TILE_STD_H; py++) {
      const unsigned char *r0 = rb_base + (SIZE_T)fp->Offset +
                                (SIZE_T)(ty0 * D12P_TILE_STD_H + py) * fp->Footprint.RowPitch +
                                (SIZE_T)(tx0 * D12P_TILE_STD_W) * D12P_TILE_STD_BPP;
      const unsigned char *r1 = rb_base + (SIZE_T)fp->Offset +
                                (SIZE_T)(ty1 * D12P_TILE_STD_H + py) * fp->Footprint.RowPitch +
                                (SIZE_T)(tx1 * D12P_TILE_STD_W) * D12P_TILE_STD_BPP;

      if (memcmp(r0, r1, D12P_TILE_STD_PITCH) != 0) {
         *out_x = tx1 * D12P_TILE_STD_W;
         *out_y = ty1 * D12P_TILE_STD_H + py;
         return 0;
      }
   }
   return 1;
}

/* ---- 1. tile_caps ---------------------------------------------------------- */

static const DXGI_FORMAT d12p_tile_cap_formats[5] = {
   DXGI_FORMAT_R8G8B8A8_UNORM,
   DXGI_FORMAT_B8G8R8A8_UNORM,
   DXGI_FORMAT_R16G16B16A16_FLOAT,
   DXGI_FORMAT_BC1_UNORM,
   DXGI_FORMAT_R32_FLOAT,
};

static UINT
d12p_tile_caps_probe(unsigned idx, ID3D12Device *dev, int *out_ok, char *why, size_t whysz)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opt0;
   D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS ms;
   HRESULT opt0_hr, ms_hr;
   HRESULT fmt_hrs[5];
   unsigned tiled_bits[5] = { 0, 0, 0, 0, 0 };
   UINT tier = 0u;
   UINT msaa4_q = 0u;
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_caps", "check_feature_support");
   memset(&opt0, 0, sizeof(opt0));
   opt0_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opt0, (UINT)sizeof(opt0));
   if (SUCCEEDED(opt0_hr))
      tier = (UINT)opt0.TiledResourcesTier;
   else {
      ok = 0;
      snprintf(why, whysz, "opt0_hr=0x%08lx", (unsigned long)opt0_hr);
   }

   for (unsigned i = 0; i < 5u; i++) {
      D3D12_FEATURE_DATA_FORMAT_SUPPORT fs;

      memset(&fs, 0, sizeof(fs));
      fs.Format = d12p_tile_cap_formats[i];
      fmt_hrs[i] = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_SUPPORT, &fs, (UINT)sizeof(fs));
      if (SUCCEEDED(fmt_hrs[i])) {
         tiled_bits[i] = (fs.Support2 & D3D12_FORMAT_SUPPORT2_TILED) ? 1u : 0u;
      } else {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, whysz, "format=%s hr=0x%08lx", d12p_tex_format_name(d12p_tile_cap_formats[i]),
                     (unsigned long)fmt_hrs[i]);
      }
   }

   memset(&ms, 0, sizeof(ms));
   ms.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   ms.SampleCount = 4u;
   ms.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_TILED_RESOURCE;
   ms_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &ms, (UINT)sizeof(ms));
   if (SUCCEEDED(ms_hr))
      msaa4_q = ms.NumQualityLevels;
   else {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, whysz, "msaa4_hr=0x%08lx", (unsigned long)ms_hr);
   }

   printf("%s a%u test=tile_caps tier=%u rgba8_tiled=%u bgra8_tiled=%u rgba16f_tiled=%u bc1_tiled=%u "
          "r32f_tiled=%u msaa4_tiled_quality=%u opt0_hr=0x%08lx rgba8_hr=0x%08lx bgra8_hr=0x%08lx "
          "rgba16f_hr=0x%08lx bc1_hr=0x%08lx r32f_hr=0x%08lx msaa4_hr=0x%08lx\n",
          D12P_TILE_TAG, idx, tier, tiled_bits[0], tiled_bits[1], tiled_bits[2], tiled_bits[3], tiled_bits[4],
          msaa4_q, (unsigned long)opt0_hr, (unsigned long)fmt_hrs[0], (unsigned long)fmt_hrs[1],
          (unsigned long)fmt_hrs[2], (unsigned long)fmt_hrs[3], (unsigned long)fmt_hrs[4],
          (unsigned long)ms_hr);

   *out_ok = ok;
   return tier;
}

static void
d12p_tile_caps_test(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";
   int ok = 0;

   (void)d12p_tile_caps_probe(idx, dev, &ok, why, sizeof(why));
   d12p_test("tile_caps", ok, ok ? "" : why);
}

/* ---- 2. tile_create_buffer ------------------------------------------------- */

static void
d12p_tile_create_buffer(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *res = NULL;
   UINT num_tiles = 0u;
   D3D12_PACKED_MIP_INFO packed;
   D3D12_TILE_SHAPE shape;
   D3D12_SUBRESOURCE_TILING sub;
   UINT nsub = 1u;
   HRESULT hr, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_create_buffer", "create_reserved_buffer");
   memset(&packed, 0, sizeof(packed));
   memset(&shape, 0, sizeof(shape));
   memset(&sub, 0, sizeof(sub));
   d12p_buffer_desc(&desc, D12P_TILE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);

   hr = dev->lpVtbl->CreateReservedResource(dev, &desc, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                            (void **)&res);
   if (SUCCEEDED(hr) && res != NULL) {
      d12p_tile_wd_mark(idx, "tile_create_buffer", "get_resource_tiling");
      dev->lpVtbl->GetResourceTiling(dev, res, &num_tiles, &packed, &shape, &nsub, 0u, &sub);
   } else if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   printf("%s a%u test=tile_create_buffer bytes=%llu hr=0x%08lx num_tiles=%u std_mips=%u packed_mips=%u "
          "packed_tiles=%u packed_start=%u sub_n=%u sub_tiles=%ux%ux%u sub_start=%u removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long long)D12P_TILE_BUF_BYTES, (unsigned long)hr, num_tiles,
          (unsigned)packed.NumStandardMips, (unsigned)packed.NumPackedMips, packed.NumTilesForPackedMips,
          packed.StartTileIndexInOverallResource, nsub, sub.WidthInTiles, (unsigned)sub.HeightInTiles,
          (unsigned)sub.DepthInTiles, sub.StartTileIndexInOverallResource, (unsigned long)removed);

   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "create_hr=0x%08lx", (unsigned long)hr);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   } else if (num_tiles != D12P_TILE_BUF_TILES || packed.NumPackedMips != 0u) {
      ok = 0;
      snprintf(why, sizeof(why), "want tiles=%u packed_mips=0 got tiles=%u packed_mips=%u", D12P_TILE_BUF_TILES,
               num_tiles, (unsigned)packed.NumPackedMips);
   }

   if (res != NULL)
      res->lpVtbl->Release(res);
   d12p_test("tile_create_buffer", ok, why);
}

/* ---- 3. tile_create_tex_* -------------------------------------------------- */

typedef struct D12P_TILE_TEX_CASE {
   const char *test_name;
   UINT width;
   UINT height;
   UINT16 mips;
   DXGI_FORMAT format;
   unsigned bpp;
   int is_bc1;
} D12P_TILE_TEX_CASE;

static const D12P_TILE_TEX_CASE d12p_tile_tex_cases[4] = {
   { "tile_create_tex_a", 1024u, 1024u, 11u, DXGI_FORMAT_R8G8B8A8_UNORM, 32u, 0 },
   { "tile_create_tex_c", 2048u, 2048u, 12u, DXGI_FORMAT_BC1_UNORM, 0u, 1 },
   { "tile_create_tex_d", 512u, 256u, 10u, DXGI_FORMAT_R16G16B16A16_FLOAT, 64u, 0 },
   { "tile_create_tex_e", 4096u, 4096u, 13u, DXGI_FORMAT_R8_UNORM, 8u, 0 },
};

/* 按 D3D12 平铺资源的规则计算标准块形状、标准 mip 数与各级块数、起始块号 */
static void
d12p_tile_calc_expect(const D12P_TILE_TEX_CASE *c, UINT tier, UINT *out_tw, UINT *out_th, UINT *out_std_mips,
                      UINT want_cx[D12P_TILE_MAX_MIPS], UINT want_cy[D12P_TILE_MAX_MIPS],
                      UINT want_start[D12P_TILE_MAX_MIPS], UINT *out_packed_start)
{
   const UINT tier_rule = (tier == 1u) ? 1u : 2u;
   UINT tw = 0u, th = 0u;
   UINT fp = c->mips;
   UINT start = 0u;

   /* 1x 采样的标准块形状（D3D12_TILE_SHAPE） */
   if (c->is_bc1) {
      tw = 512u;
      th = 256u;
   } else if (c->bpp == 8u) {
      tw = 256u;
      th = 256u;
   } else if (c->bpp == 16u) {
      tw = 256u;
      th = 128u;
   } else if (c->bpp == 32u) {
      tw = 128u;
      th = 128u;
   } else if (c->bpp == 64u) {
      tw = 128u;
      th = 64u;
   } else {
      tw = 64u;
      th = 64u;
   }

   for (UINT m = 0u; m < c->mips; m++) {
      const UINT w = (c->width >> m) > 0u ? (c->width >> m) : 1u;
      const UINT h = (c->height >> m) > 0u ? (c->height >> m) : 1u;

      if (tier_rule == 1u && ((w % tw) != 0u || (h % th) != 0u)) {
         fp = m;
         break;
      }
      if (tier_rule == 2u && (w < tw || h < th)) {
         fp = m;
         break;
      }
   }

   for (UINT m = 0u; m < fp; m++) {
      const UINT w = (c->width >> m) > 0u ? (c->width >> m) : 1u;
      const UINT h = (c->height >> m) > 0u ? (c->height >> m) : 1u;

      want_cx[m] = (w + tw - 1u) / tw;
      want_cy[m] = (h + th - 1u) / th;
      want_start[m] = start;
      start += want_cx[m] * want_cy[m];
   }

   *out_tw = tw;
   *out_th = th;
   *out_std_mips = fp;
   *out_packed_start = start;
}

static void
d12p_tile_run_tex_case(unsigned idx, ID3D12Device *dev, const D12P_TILE_TEX_CASE *c)
{
   HRESULT tier_hr = E_FAIL;
   const UINT tier = d12p_tile_query_tier(dev, &tier_hr);
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *res = NULL;
   UINT num_tiles = 0u;
   D3D12_PACKED_MIP_INFO packed;
   D3D12_TILE_SHAPE shape;
   D3D12_SUBRESOURCE_TILING subs[D12P_TILE_MAX_MIPS];
   UINT nsub = c->mips;
   UINT want_tw = 0u, want_th = 0u, want_std = 0u, want_packed_start = 0u;
   UINT want_cx[D12P_TILE_MAX_MIPS] = { 0 };
   UINT want_cy[D12P_TILE_MAX_MIPS] = { 0 };
   UINT want_start[D12P_TILE_MAX_MIPS] = { 0 };
   HRESULT hr, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, c->test_name, "create_reserved_tex");
   memset(&packed, 0, sizeof(packed));
   memset(&shape, 0, sizeof(shape));
   memset(subs, 0, sizeof(subs));
   if (FAILED(tier_hr) || tier == 0u) {
      snprintf(why, sizeof(why), "tier=%u tier_hr=0x%08lx", tier, (unsigned long)tier_hr);
      d12p_test(c->test_name, 0, why);
      return;
   }

   d12p_tile_calc_expect(c, tier, &want_tw, &want_th, &want_std, want_cx, want_cy, want_start, &want_packed_start);
   d12p_tile_tex2d_desc(&desc, c->width, c->height, c->mips, c->format);
   hr = dev->lpVtbl->CreateReservedResource(dev, &desc, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                            (void **)&res);
   if (SUCCEEDED(hr) && res != NULL) {
      d12p_tile_wd_mark(idx, c->test_name, "get_resource_tiling");
      dev->lpVtbl->GetResourceTiling(dev, res, &num_tiles, &packed, &shape, &nsub, 0u, subs);
   } else if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   printf("%s a%u test=%s fmt=%s size=%ux%u mips=%u tier=%u hr=0x%08lx total_tiles=%u std_mips=%u "
          "packed_mips=%u packed_tiles=%u packed_start=%u tile_shape=%ux%ux%u queried_subs=%u removed=0x%08lx\n",
          D12P_TILE_TAG, idx, c->test_name, d12p_tex_format_name(c->format), c->width, c->height,
          (unsigned)c->mips, tier, (unsigned long)hr, num_tiles, (unsigned)packed.NumStandardMips,
          (unsigned)packed.NumPackedMips, packed.NumTilesForPackedMips, packed.StartTileIndexInOverallResource,
          shape.WidthInTexels, shape.HeightInTexels, shape.DepthInTexels, nsub, (unsigned long)removed);

   if (SUCCEEDED(hr) && res != NULL) {
      const unsigned print_mips = (unsigned)packed.NumStandardMips < nsub ? (unsigned)packed.NumStandardMips : nsub;

      for (unsigned m = 0u; m < print_mips; m++) {
         printf("%s a%u test=%s mip=%u width_in_tiles=%u height_in_tiles=%u depth_in_tiles=%u start_tile=%u\n",
                D12P_TILE_TAG, idx, c->test_name, m, subs[m].WidthInTiles, (unsigned)subs[m].HeightInTiles,
                (unsigned)subs[m].DepthInTiles, subs[m].StartTileIndexInOverallResource);
      }
   }

   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "create_hr=0x%08lx", (unsigned long)hr);
   } else if (removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   } else if (shape.WidthInTexels != want_tw || shape.HeightInTexels != want_th || shape.DepthInTexels != 1u) {
      ok = 0;
      snprintf(why, sizeof(why), "shape want=%ux%ux1 got=%ux%ux%u", want_tw, want_th, shape.WidthInTexels,
               shape.HeightInTexels, shape.DepthInTexels);
   } else if ((UINT)packed.NumStandardMips < want_std ||
              (UINT)packed.NumStandardMips + (UINT)packed.NumPackedMips != (UINT)c->mips || nsub < want_std) {
      /* 规范允许驱动少打包或不打包末尾小 mip（如 WARP 报 NumPackedMips=0），但不得把强制标准级打进打包区 */
      ok = 0;
      snprintf(why, sizeof(why), "mips std_want>=%u total=%u got_std=%u got_packed=%u nsub=%u", want_std,
               (unsigned)c->mips, (unsigned)packed.NumStandardMips, (unsigned)packed.NumPackedMips, nsub);
   } else {
      const UINT got_std = (UINT)packed.NumStandardMips;
      UINT exp_packed_start = packed.StartTileIndexInOverallResource;

      if (packed.NumPackedMips == 0u) {
         exp_packed_start = 0u;
      } else if (got_std == want_std) {
         exp_packed_start = want_packed_start;
      } else if (nsub >= got_std && got_std > 0u) {
         exp_packed_start = subs[got_std - 1u].StartTileIndexInOverallResource +
                            subs[got_std - 1u].WidthInTiles * (UINT)subs[got_std - 1u].HeightInTiles *
                               (UINT)subs[got_std - 1u].DepthInTiles;
      }
      if (packed.StartTileIndexInOverallResource != exp_packed_start) {
         ok = 0;
         snprintf(why, sizeof(why), "packed_start want=%u got=%u", exp_packed_start,
                  packed.StartTileIndexInOverallResource);
      }
      for (UINT m = 0u; ok && m < want_std; m++) {
         if (subs[m].WidthInTiles != want_cx[m] || (UINT)subs[m].HeightInTiles != want_cy[m] ||
             subs[m].DepthInTiles != 1u || subs[m].StartTileIndexInOverallResource != want_start[m]) {
            ok = 0;
            snprintf(why, sizeof(why), "mip=%u want=%ux%ux1@%u got=%ux%ux%u@%u", m, want_cx[m], want_cy[m],
                     want_start[m], subs[m].WidthInTiles, (unsigned)subs[m].HeightInTiles,
                     (unsigned)subs[m].DepthInTiles, subs[m].StartTileIndexInOverallResource);
            break;
         }
      }
   }

   if (res != NULL)
      res->lpVtbl->Release(res);
   d12p_test(c->test_name, ok, why);
}

static void
d12p_tile_create_tex_a(unsigned idx, ID3D12Device *dev)
{
   d12p_tile_run_tex_case(idx, dev, &d12p_tile_tex_cases[0]);
}

static void
d12p_tile_create_tex_c(unsigned idx, ID3D12Device *dev)
{
   d12p_tile_run_tex_case(idx, dev, &d12p_tile_tex_cases[1]);
}

static void
d12p_tile_create_tex_d(unsigned idx, ID3D12Device *dev)
{
   d12p_tile_run_tex_case(idx, dev, &d12p_tile_tex_cases[2]);
}

static void
d12p_tile_create_tex_e(unsigned idx, ID3D12Device *dev)
{
   d12p_tile_run_tex_case(idx, dev, &d12p_tile_tex_cases[3]);
}

/* ---- 4. tile_map_rw -------------------------------------------------------- */

/* 按 512×512 RGBA8 3 级资源的整资源块号换算 (mip, tx, ty)：mip0 16 块 (4×4)、mip1 4 块 (2×2) */
static void
d12p_tile_rw_coord(unsigned tile_idx, unsigned *out_mip, unsigned *out_tx, unsigned *out_ty)
{
   if (tile_idx < 16u) {
      *out_mip = 0u;
      *out_tx = tile_idx % 4u;
      *out_ty = tile_idx / 4u;
   } else if (tile_idx < 20u) {
      const unsigned k = tile_idx - 16u;

      *out_mip = 1u;
      *out_tx = k % 2u;
      *out_ty = k / 2u;
   } else {
      *out_mip = 2u;
      *out_tx = 0u;
      *out_ty = 0u;
   }
}

/* 执行一步读写与整张 mip0、mip1 回读比对；skip_tile_for_reuse >= 0 时跳过该虚拟块的写入，
 * 使同一物理堆块的别名测试必须通过另一块写入的数据来读回 */
static int
d12p_tile_rw_verify_step(unsigned idx, ID3D12Device *dev, D12P_DRAW_PASS *pass, ID3D12Resource *res,
                         ID3D12Resource *upload, ID3D12Resource *rb, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT rb_fp[2],
                         UINT64 rb_total, const int want_heap_tile[20], int skip_write_tile, int do_write,
                         int check_reuse_pair, unsigned step_id, int reset_pass, char *why, size_t whysz)
{
   D12P_TILE_WRITE_OP writes[20];
   unsigned nwrites = 0u;
   HRESULT reset_hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   D12P_CMD_RUN exec;
   unsigned bad_x = 0u, bad_y = 0u, bad_tile = 0u, bad_mip = 0u;
   UINT32 bad_got = 0u, bad_want = 0u;
   unsigned checked = 0u;
   int ok = 1;

   if (do_write) {
      for (unsigned t = 0u; t < 20u; t++) {
         if (want_heap_tile[t] < 0 || (int)t == skip_write_tile)
            continue;
         d12p_tile_rw_coord(t, &writes[nwrites].mip, &writes[nwrites].tx, &writes[nwrites].ty);
         writes[nwrites].slot = (unsigned)want_heap_tile[t];
         nwrites++;
      }
   }

   if (!d12p_tile_exec_rw(dev, pass, res, upload, rb, rb_fp, 2u, writes, nwrites, reset_pass, &reset_hr, &close_hr,
                          &exec, why, whysz)) {
      ok = 0;
   } else {
      D3D12_RANGE all = { 0, (SIZE_T)rb_total };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      read_hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
      if (FAILED(read_hr) || p == NULL) {
         if (SUCCEEDED(read_hr))
            read_hr = E_FAIL;
         ok = 0;
         snprintf(why, whysz, "step=%u read_hr=0x%08lx", step_id, (unsigned long)read_hr);
      } else {
         for (unsigned t = 0u; t < 20u; t++) {
            unsigned mip, tx, ty;
            UINT32 want_dword;

            if (want_heap_tile[t] < 0)
               continue;
            d12p_tile_rw_coord(t, &mip, &tx, &ty);
            want_dword = (UINT32)want_heap_tile[t] * 0x01010101u;
            checked++;
            if (!d12p_tile_check_tile(p, &rb_fp[mip], tx, ty, want_dword, &bad_x, &bad_y, &bad_got)) {
               ok = 0;
               bad_tile = t;
               bad_mip = mip;
               bad_want = want_dword;
               snprintf(why, whysz, "step=%u tile=%u mip=%u at=%u,%u want=0x%08lx got=0x%08lx", step_id, bad_tile,
                        bad_mip, bad_x, bad_y, (unsigned long)bad_want, (unsigned long)bad_got);
               break;
            }
         }
         if (ok && check_reuse_pair) {
            unsigned rx = 0u, ry = 0u;

            if (!d12p_tile_compare_two_tiles(p, &rb_fp[0], 2u, 3u, 3u, 3u, &rx, &ry)) {
               ok = 0;
               snprintf(why, whysz, "step=%u reuse tile14!=tile15 at=%u,%u", step_id, rx, ry);
            }
         }
         rb->lpVtbl->Unmap(rb, 0u, &none);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, whysz, "step=%u removed=0x%08lx", step_id, (unsigned long)removed);
   }

   printf("%s a%u test=tile_map_rw step=%u writes=%u checked=%u reset_hr=0x%08lx close_hr=0x%08lx "
          "wait=%lu read_hr=0x%08lx ok=%d removed=0x%08lx\n",
          D12P_TILE_TAG, idx, step_id, nwrites, checked, (unsigned long)reset_hr, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, ok, (unsigned long)removed);
   return ok;
}

static void
d12p_tile_map_rw(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PACKED_MIP_INFO packed;
   D3D12_TILE_SHAPE shape;
   D3D12_SUBRESOURCE_TILING subs[D12P_TILE_TEX_MIPS];
   UINT num_tiles = 0u, nsub = D12P_TILE_TEX_MIPS;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT rb_fp[2];
   UINT rb_rows[2];
   UINT64 rb_total = 0ull;
   UINT32 patterns[D12P_TILE_RW_HEAP_TILES];
   const char *stage = "pass";
   char why[192] = "";
   HRESULT pass_hr, res_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL;
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_map_rw", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&packed, 0, sizeof(packed));
   memset(&shape, 0, sizeof(shape));
   memset(subs, 0, sizeof(subs));
   memset(rb_fp, 0, sizeof(rb_fp));
   memset(rb_rows, 0, sizeof(rb_rows));

   for (unsigned k = 0u; k < D12P_TILE_RW_HEAP_TILES; k++)
      patterns[k] = k * 0x01010101u;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, D12P_TILE_TEX_MIPS, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      stage = "reserved";
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(pass_hr) && SUCCEEDED(res_hr)) {
      dev->lpVtbl->GetResourceTiling(dev, res, &num_tiles, &packed, &shape, &nsub, 0u, subs);
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_RW_HEAP_TILES * D12P_TILE_BYTES,
                              D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
      if (SUCCEEDED(heap_hr) && heap == NULL)
         heap_hr = E_FAIL;
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "upload";
      up_hr = d12p_tile_create_upload_slots(dev, patterns, D12P_TILE_RW_HEAP_TILES, &upload);
   }
   if (SUCCEEDED(up_hr)) {
      stage = "readback";
      dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0u, 2u, 0ull, rb_fp, rb_rows, NULL, &rb_total);
      rb_hr = rb_total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, rb_total, D3D12_RESOURCE_FLAG_NONE,
                                                   &rb)
                              : E_FAIL;
      if (SUCCEEDED(rb_hr) && rb == NULL)
         rb_hr = E_FAIL;
   }

   printf("%s a%u test=tile_map_rw stage=setup pass_hr=0x%08lx res_hr=0x%08lx heap_hr=0x%08lx up_hr=0x%08lx "
          "rb_hr=0x%08lx tiles=%u std_mips=%u rb_total=%llu\n",
          D12P_TILE_TAG, idx, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)heap_hr,
          (unsigned long)up_hr, (unsigned long)rb_hr, num_tiles, (unsigned)packed.NumStandardMips,
          (unsigned long long)rb_total);

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)res_hr);
   } else if (FAILED(heap_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   } else if (FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "up_hr=0x%08lx", (unsigned long)up_hr);
   } else if (FAILED(rb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rb_hr=0x%08lx", (unsigned long)rb_hr);
   } else if (packed.NumStandardMips < 2u || nsub < 2u || subs[0].WidthInTiles != 4u ||
              subs[0].HeightInTiles != 4u || subs[0].StartTileIndexInOverallResource != 0u ||
              subs[1].WidthInTiles != 2u || subs[1].HeightInTiles != 2u ||
              subs[1].StartTileIndexInOverallResource != 16u) {
      ok = 0;
      snprintf(why, sizeof(why), "unexpected tiling std=%u m0=%ux%u@%u m1=%ux%u@%u", (unsigned)packed.NumStandardMips,
               subs[0].WidthInTiles, (unsigned)subs[0].HeightInTiles, subs[0].StartTileIndexInOverallResource,
               subs[1].WidthInTiles, (unsigned)subs[1].HeightInTiles, subs[1].StartTileIndexInOverallResource);
   }

    /* 依次执行 UpdateTileMappings 的三组用例，随后追加第 4 步核对
    * SKIP 保留已映射块与 NULL 解除已映射块。 */
   if (ok) {
      int table[20];

      for (unsigned t = 0u; t < 20u; t++)
         table[t] = -1;

      /* 用例 1：mip0 盒 (1,1) 2×2 连续映射到堆块 10..13 */
      {
         const D3D12_TILED_RESOURCE_COORDINATE coord = { 1u, 1u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE size = { 4u, TRUE, 2u, 2u, 1u };
         const D3D12_TILE_RANGE_FLAGS rflag = D3D12_TILE_RANGE_FLAG_NONE;
         const UINT hstart = 10u;
         const UINT rcount = 4u;

         d12p_tile_wd_mark(idx, "tile_map_rw", "case1_update");
         pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &coord, &size, heap, 1u, &rflag, &hstart,
                                                &rcount, D3D12_TILE_MAPPING_FLAG_NONE);
         table[5] = 10;
         table[6] = 11;
         table[9] = 12;
         table[10] = 13;
         d12p_tile_wd_mark(idx, "tile_map_rw", "case1_rw");
         ok = d12p_tile_rw_verify_step(idx, dev, &pass, res, upload, rb, rb_fp, rb_total, table, -1, 1, 0, 1u, 0,
                                       why, sizeof(why));
      }

      /* 用例 2：mip0 (2,3) 起线性 4 块跨入 mip1 前两块：REUSE(7)×2、SKIP×1、NULL×1。
       * 仅通过 tile 14 写入 H[7]，使 tile 15 必须通过同一物理堆块读到相同图样 */
      if (ok) {
         const D3D12_TILED_RESOURCE_COORDINATE coord = { 2u, 3u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE size = { 4u, FALSE, 0u, 0u, 0u };
         const D3D12_TILE_RANGE_FLAGS rflags[3] = { D3D12_TILE_RANGE_FLAG_REUSE_SINGLE_TILE,
                                                    D3D12_TILE_RANGE_FLAG_SKIP, D3D12_TILE_RANGE_FLAG_NULL };
         const UINT hstarts[3] = { 7u, 0u, 0u };
         const UINT rcounts[3] = { 2u, 1u, 1u };

         d12p_tile_wd_mark(idx, "tile_map_rw", "case2_update");
         pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &coord, &size, heap, 3u, rflags, hstarts,
                                                rcounts, D3D12_TILE_MAPPING_FLAG_NONE);
         table[14] = 7;
         table[15] = 7;
         d12p_tile_wd_mark(idx, "tile_map_rw", "case2_rw");
         ok = d12p_tile_rw_verify_step(idx, dev, &pass, res, upload, rb, rb_fp, rb_total, table, 15, 1, 1, 2u, 1,
                                       why, sizeof(why));
      }

      /* 用例 3：两个重叠区域，后一个覆盖前一个：(0,0) 盒 2×1 映 0..1，(1,0) 单块映 30；
       * 此处改为通过 tile 15 写入 H[7] 反向核对别名 */
      if (ok) {
         const D3D12_TILED_RESOURCE_COORDINATE coords[2] = { { 0u, 0u, 0u, 0u }, { 1u, 0u, 0u, 0u } };
         const D3D12_TILE_REGION_SIZE sizes[2] = { { 2u, TRUE, 2u, 1u, 1u }, { 1u, FALSE, 0u, 0u, 0u } };
         const D3D12_TILE_RANGE_FLAGS rflags[2] = { D3D12_TILE_RANGE_FLAG_NONE, D3D12_TILE_RANGE_FLAG_NONE };
         const UINT hstarts[2] = { 0u, 30u };
         const UINT rcounts[2] = { 2u, 1u };

         d12p_tile_wd_mark(idx, "tile_map_rw", "case3_update");
         pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 2u, coords, sizes, heap, 2u, rflags, hstarts,
                                                rcounts, D3D12_TILE_MAPPING_FLAG_NONE);
         table[0] = 0;
         table[1] = 30;
         d12p_tile_wd_mark(idx, "tile_map_rw", "case3_rw");
         ok = d12p_tile_rw_verify_step(idx, dev, &pass, res, upload, rb, rb_fp, rb_total, table, 14, 1, 1, 3u, 1,
                                       why, sizeof(why));
      }

      /* 第 4 步：核对 SKIP 保留已映射块（tile 1 仍为 H[30]）、NULL 解除已映射块（tile 5 置为 NULL） */
      if (ok) {
         const D3D12_TILED_RESOURCE_COORDINATE coord = { 1u, 0u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE size = { 2u, TRUE, 1u, 2u, 1u };
         const D3D12_TILE_RANGE_FLAGS rflags[2] = { D3D12_TILE_RANGE_FLAG_SKIP, D3D12_TILE_RANGE_FLAG_NULL };
         const UINT hstarts[2] = { 0u, 0u };
         const UINT rcounts[2] = { 1u, 1u };

         d12p_tile_wd_mark(idx, "tile_map_rw", "case4_skip_null");
         pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &coord, &size, NULL, 2u, rflags, hstarts,
                                                rcounts, D3D12_TILE_MAPPING_FLAG_NONE);
         table[5] = -1;
         ok = d12p_tile_rw_verify_step(idx, dev, &pass, res, upload, rb, rb_fp, rb_total, table, -1, 0, 1, 4u, 1,
                                       why, sizeof(why));
      }
   }

   d12p_test("tile_map_rw", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (res != NULL)
      res->lpVtbl->Release(res);
}

/* ---- 5. tile_map_two_heaps ------------------------------------------------- */

static void
d12p_tile_map_two_heaps(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL, *rb = NULL;
   ID3D12Heap *h1 = NULL, *h2 = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT rb_fp;
   UINT rb_rows = 0u;
   UINT64 rb_total = 0ull;
   UINT32 patterns[D12P_TILE_TWO_HEAP_TILES];
   D12P_TILE_WRITE_OP writes[D12P_TILE_TWO_HEAP_TILES];
   const char *stage = "pass";
   char why[192] = "";
   HRESULT pass_hr, res_hr = E_FAIL, h1_hr = E_FAIL, h2_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL;
   HRESULT reset_hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   D12P_CMD_RUN exec;
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_map_two_heaps", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&rb_fp, 0, sizeof(rb_fp));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   /* 前 8 块映到 H1 的 0..7，后 8 块映到 H2 的 4..11；两个堆使用高位不同的唯一图样，
    * 使块号重叠（4..7）时也能分辨是否真正落到各自的堆 */
   for (unsigned i = 0u; i < 8u; i++) {
      patterns[i] = 0x40000000u + (i + 1u) * 0x01010101u;
      patterns[8u + i] = 0x80000000u + (4u + i + 1u) * 0x01010101u;
   }
   for (unsigned t = 0u; t < D12P_TILE_TWO_HEAP_TILES; t++) {
      writes[t].mip = 0u;
      writes[t].tx = t % 4u;
      writes[t].ty = t / 4u;
      writes[t].slot = t;
   }

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      stage = "reserved";
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(pass_hr) && SUCCEEDED(res_hr)) {
      stage = "heap1";
      h1_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_TWO_HEAP_TILES * D12P_TILE_BYTES,
                            D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &h1);
      if (SUCCEEDED(h1_hr) && h1 == NULL)
         h1_hr = E_FAIL;
   }
   if (SUCCEEDED(h1_hr)) {
      stage = "heap2";
      h2_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_TWO_HEAP_TILES * D12P_TILE_BYTES,
                            D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &h2);
      if (SUCCEEDED(h2_hr) && h2 == NULL)
         h2_hr = E_FAIL;
   }
   if (SUCCEEDED(h2_hr)) {
      stage = "upload";
      up_hr = d12p_tile_create_upload_slots(dev, patterns, D12P_TILE_TWO_HEAP_TILES, &upload);
   }
   if (SUCCEEDED(up_hr)) {
      stage = "readback";
      dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0u, 1u, 0ull, &rb_fp, &rb_rows, NULL, &rb_total);
      rb_hr = rb_total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, rb_total, D3D12_RESOURCE_FLAG_NONE,
                                                   &rb)
                              : E_FAIL;
      if (SUCCEEDED(rb_hr) && rb == NULL)
         rb_hr = E_FAIL;
   }

   printf("%s a%u test=tile_map_two_heaps stage=setup pass_hr=0x%08lx res_hr=0x%08lx h1_hr=0x%08lx "
          "h2_hr=0x%08lx up_hr=0x%08lx rb_hr=0x%08lx rb_total=%llu\n",
          D12P_TILE_TAG, idx, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)h1_hr,
          (unsigned long)h2_hr, (unsigned long)up_hr, (unsigned long)rb_hr, (unsigned long long)rb_total);

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)res_hr);
   } else if (FAILED(h1_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "h1_hr=0x%08lx", (unsigned long)h1_hr);
   } else if (FAILED(h2_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "h2_hr=0x%08lx", (unsigned long)h2_hr);
   } else if (FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "up_hr=0x%08lx", (unsigned long)up_hr);
   } else if (FAILED(rb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rb_hr=0x%08lx", (unsigned long)rb_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE c1 = { 0u, 0u, 0u, 0u };
      const D3D12_TILED_RESOURCE_COORDINATE c2 = { 0u, 2u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE sz = { 8u, TRUE, 4u, 2u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT off1 = 0u, off2 = 4u, cnt = 8u;

      d12p_tile_wd_mark(idx, "tile_map_two_heaps", "update_and_rw");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &c1, &sz, h1, 1u, &rf, &off1, &cnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &c2, &sz, h2, 1u, &rf, &off2, &cnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      if (!d12p_tile_exec_rw(dev, &pass, res, upload, rb, &rb_fp, 1u, writes, D12P_TILE_TWO_HEAP_TILES, 0,
                             &reset_hr, &close_hr, &exec, why, sizeof(why))) {
         ok = 0;
      } else {
         D3D12_RANGE all = { 0, (SIZE_T)rb_total };
         D3D12_RANGE none = { 0, 0 };
         const unsigned char *p = NULL;

         read_hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
         if (FAILED(read_hr) || p == NULL) {
            if (SUCCEEDED(read_hr))
               read_hr = E_FAIL;
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else {
            for (unsigned t = 0u; t < D12P_TILE_TWO_HEAP_TILES; t++) {
               unsigned bx = 0u, by = 0u;
               UINT32 got = 0u;

               if (!d12p_tile_check_tile(p, &rb_fp, t % 4u, t / 4u, patterns[t], &bx, &by, &got)) {
                  ok = 0;
                  snprintf(why, sizeof(why), "tile=%u at=%u,%u want=0x%08lx got=0x%08lx", t, bx, by,
                           (unsigned long)patterns[t], (unsigned long)got);
                  break;
               }
            }
            rb->lpVtbl->Unmap(rb, 0u, &none);
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_map_two_heaps close_hr=0x%08lx wait=%lu read_hr=0x%08lx ok=%d removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)close_hr, (unsigned long)exec.wait, (unsigned long)read_hr, ok,
          (unsigned long)removed);

   d12p_test("tile_map_two_heaps", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (h2 != NULL)
      h2->lpVtbl->Release(h2);
   if (h1 != NULL)
      h1->lpVtbl->Release(h1);
   if (res != NULL)
      res->lpVtbl->Release(res);
}

/* ---- 6. tile_copy_mappings ------------------------------------------------- */

static void
d12p_tile_copy_mappings(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *src = NULL, *dst = NULL, *upload = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT rb_fp;
   UINT rb_rows = 0u;
   UINT64 rb_total = 0ull;
   const UINT32 patterns[4] = { 0x0a0a0a0au, 0x0b0b0b0bu, 0x0c0c0c0cu, 0x0d0d0d0du };
   const D12P_TILE_WRITE_OP writes[4] = {
      { 0u, 1u, 1u, 0u },
      { 0u, 2u, 1u, 1u },
      { 0u, 1u, 2u, 2u },
      { 0u, 2u, 2u, 3u },
   };
   const char *stage = "pass";
   char why[192] = "";
   HRESULT pass_hr, src_hr = E_FAIL, dst_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL;
   HRESULT close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, read_hr = E_FAIL, removed;
   D12P_CMD_RUN exec1, exec2;
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_copy_mappings", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&rb_fp, 0, sizeof(rb_fp));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, D12P_TILE_TEX_MIPS, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      stage = "src";
      src_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&src);
      if (SUCCEEDED(src_hr) && src == NULL)
         src_hr = E_FAIL;
   }
   if (SUCCEEDED(src_hr)) {
      stage = "dst";
      dst_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&dst);
      if (SUCCEEDED(dst_hr) && dst == NULL)
         dst_hr = E_FAIL;
   }
   if (SUCCEEDED(dst_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_RW_HEAP_TILES * D12P_TILE_BYTES,
                              D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
      if (SUCCEEDED(heap_hr) && heap == NULL)
         heap_hr = E_FAIL;
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "upload";
      up_hr = d12p_tile_create_upload_slots(dev, patterns, 4u, &upload);
   }
   if (SUCCEEDED(up_hr)) {
      stage = "readback";
      dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0u, 1u, 0ull, &rb_fp, &rb_rows, NULL, &rb_total);
      rb_hr = rb_total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, rb_total, D3D12_RESOURCE_FLAG_NONE,
                                                   &rb)
                              : E_FAIL;
      if (SUCCEEDED(rb_hr) && rb == NULL)
         rb_hr = E_FAIL;
   }

   printf("%s a%u test=tile_copy_mappings stage=setup pass_hr=0x%08lx src_hr=0x%08lx dst_hr=0x%08lx "
          "heap_hr=0x%08lx up_hr=0x%08lx rb_hr=0x%08lx rb_total=%llu\n",
          D12P_TILE_TAG, idx, (unsigned long)pass_hr, (unsigned long)src_hr, (unsigned long)dst_hr,
          (unsigned long)heap_hr, (unsigned long)up_hr, (unsigned long)rb_hr, (unsigned long long)rb_total);

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(src_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)src_hr);
   } else if (FAILED(dst_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "dst_hr=0x%08lx", (unsigned long)dst_hr);
   } else if (FAILED(heap_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   } else if (FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "up_hr=0x%08lx", (unsigned long)up_hr);
   } else if (FAILED(rb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rb_hr=0x%08lx", (unsigned long)rb_hr);
   }

   /* 先把 src 盒 (1,1) 2×2 映到堆块 10..13 并写入图样，等待完成后用 CopyTileMappings 把
    * 映射拷到 dst (0,0)，直接从 dst 读回，核对 dst (0,0) 2×2 读出同一组堆块图样 */
   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE src_coord = { 1u, 1u, 0u, 0u };
      const D3D12_TILED_RESOURCE_COORDINATE dst_coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { 4u, TRUE, 2u, 2u, 1u };
      const D3D12_TILE_RANGE_FLAGS rflag = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 10u, rcount = 4u;

      d12p_tile_wd_mark(idx, "tile_copy_mappings", "src_write");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, src, 1u, &src_coord, &size, heap, 1u, &rflag, &hstart,
                                             &rcount, D3D12_TILE_MAPPING_FLAG_NONE);
      if (!d12p_tile_exec_rw(dev, &pass, src, upload, rb, &rb_fp, 1u, writes, 4u, 0, &reset_hr, &close1_hr, &exec1,
                             why, sizeof(why))) {
         ok = 0;
      } else {
         d12p_tile_wd_mark(idx, "tile_copy_mappings", "copy_and_readback");
         pass.queue->lpVtbl->CopyTileMappings(pass.queue, dst, &dst_coord, src, &src_coord, &size,
                                              D3D12_TILE_MAPPING_FLAG_NONE);
         if (!d12p_tile_exec_rw(dev, &pass, dst, upload, rb, &rb_fp, 1u, NULL, 0u, 1, &reset_hr, &close2_hr,
                                &exec2, why, sizeof(why))) {
            ok = 0;
         } else {
            D3D12_RANGE all = { 0, (SIZE_T)rb_total };
            D3D12_RANGE none = { 0, 0 };
            const unsigned char *p = NULL;

            read_hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
            if (FAILED(read_hr) || p == NULL) {
               if (SUCCEEDED(read_hr))
                  read_hr = E_FAIL;
               ok = 0;
               snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
            } else {
               for (unsigned i = 0u; i < 4u; i++) {
                  const unsigned tx = i % 2u;
                  const unsigned ty = i / 2u;
                  unsigned bx = 0u, by = 0u;
                  UINT32 got = 0u;

                  if (!d12p_tile_check_tile(p, &rb_fp, tx, ty, patterns[i], &bx, &by, &got)) {
                     ok = 0;
                     snprintf(why, sizeof(why), "dst_tile=%u,%u at=%u,%u want=0x%08lx got=0x%08lx", tx, ty, bx, by,
                              (unsigned long)patterns[i], (unsigned long)got);
                     break;
                  }
               }
               rb->lpVtbl->Unmap(rb, 0u, &none);
            }
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_copy_mappings close1_hr=0x%08lx wait1=%lu reset_hr=0x%08lx close2_hr=0x%08lx "
          "wait2=%lu read_hr=0x%08lx ok=%d removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)close1_hr, (unsigned long)exec1.wait, (unsigned long)reset_hr,
          (unsigned long)close2_hr, (unsigned long)exec2.wait, (unsigned long)read_hr, ok,
          (unsigned long)removed);

   d12p_test("tile_copy_mappings", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   if (src != NULL)
      src->lpVtbl->Release(src);
}

/* ---- 第二段与 -tier2 公共辅助 ----------------------------------------------- */

static const struct d12p_pso_dxil *
d12p_tile_find_dxil(const char *name)
{
   for (unsigned i = 0u; i < d12p_tile_dxil_count; i++) {
      if (strcmp(d12p_tile_dxil_table[i].name, name) == 0)
         return &d12p_tile_dxil_table[i];
   }
   return NULL;
}

static float
d12p_tile_f32(UINT32 bits)
{
   union {
      UINT32 u;
      float f;
   } v;

   v.u = bits;
   return v.f;
}

/* 像素坐标确定性图样：使坐标与块位置可区分，用于 CopyTiles 与别名测试 */
static UINT32
d12p_tile_pixel_pat(unsigned x, unsigned y)
{
   const UINT32 r = (x * 7u + y * 13u + 1u) & 0xffu;
   const UINT32 g = (y * 11u + (x >> 1) * 5u + 3u) & 0xffu;
   const UINT32 b = ((x >> 7) * 41u + (y >> 7) * 67u + (x ^ y) + 17u) & 0xffu;
   return r | (g << 8) | (b << 16) | 0xff000000u;
}

/* 200000 字节保留缓冲末块 3392 字节的有效图样 */
static unsigned char
d12p_tile_tail_byte(unsigned off)
{
   return (unsigned char)((off * 13u + 0x17u) & 0xffu);
}

/* 建一张 UPLOAD 缓冲并由回调函数填充全部字节 */
static HRESULT
d12p_tile_create_buf_filled(ID3D12Device *dev, UINT64 bytes, unsigned char fill_byte,
                            unsigned char (*fn)(unsigned off), unsigned fn_start, unsigned fn_len,
                            ID3D12Resource **out)
{
   D3D12_RANGE none = { 0, 0 };
   unsigned char *p = NULL;
   HRESULT hr;

   *out = NULL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, out);
   if (FAILED(hr) || *out == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*out)->lpVtbl->Map(*out, 0u, &none, (void **)&p);
   if (FAILED(hr) || p == NULL) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   memset(p, (int)fill_byte, (size_t)bytes);
   if (fn != NULL && fn_len > 0u && (UINT64)fn_start + fn_len <= bytes) {
      for (unsigned k = 0u; k < fn_len; k++)
         p[fn_start + k] = fn(k);
   }
   (*out)->lpVtbl->Unmap(*out, 0u, NULL);
   return S_OK;
}

/* 复位并重开命令分配器与命令列表 */
static HRESULT
d12p_tile_reset_pass(D12P_DRAW_PASS *pass, const char **stage)
{
   HRESULT hr = pass->alloc->lpVtbl->Reset(pass->alloc);

   if (FAILED(hr)) {
      *stage = "alloc_reset";
      return hr;
   }
   hr = pass->list->lpVtbl->Reset(pass->list, pass->alloc, NULL);
   if (FAILED(hr)) {
      *stage = "list_reset";
      return hr;
   }
   return S_OK;
}

/* 建并填充 512×512 RGBA8 1 级上传缓冲（用于 CopyTextureRegion 整张或单块上传） */
static HRESULT
d12p_tile_create_tex_upload(ID3D12Device *dev, UINT width, UINT height, UINT32 (*pixel_fn)(unsigned x, unsigned y),
                            UINT32 const_dword, unsigned base_x, unsigned base_y, ID3D12Resource **out_up,
                            D3D12_PLACED_SUBRESOURCE_FOOTPRINT *out_fp, UINT64 *out_total)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_RANGE none = { 0, 0 };
   UINT rows = 0u;
   unsigned char *p = NULL;
   HRESULT hr;

   *out_up = NULL;
   *out_total = 0ull;
   memset(out_fp, 0, sizeof(*out_fp));
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, width, height, 1u, 1u,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1u, D3D12_RESOURCE_FLAG_NONE);
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0u, 1u, 0ull, out_fp, &rows, NULL, out_total);
   if (*out_total == 0ull)
      return E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, *out_total, D3D12_RESOURCE_FLAG_NONE, out_up);
   if (FAILED(hr) || *out_up == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*out_up)->lpVtbl->Map(*out_up, 0u, &none, (void **)&p);
   if (FAILED(hr) || p == NULL) {
      (*out_up)->lpVtbl->Release(*out_up);
      *out_up = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   memset(p, 0, (size_t)*out_total);
   for (UINT y = 0u; y < height; y++) {
      UINT32 *row = (UINT32 *)(p + (SIZE_T)out_fp->Offset + (SIZE_T)y * out_fp->Footprint.RowPitch);

      for (UINT x = 0u; x < width; x++)
         row[x] = (pixel_fn != NULL) ? pixel_fn(base_x + x, base_y + y) : const_dword;
   }
   (*out_up)->lpVtbl->Unmap(*out_up, 0u, NULL);
   return S_OK;
}

/* ---- 7. tile_copytiles_to_buffer ------------------------------------------- */

static void
d12p_tile_copytiles_to_buffer(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *tex = NULL, *tex_up = NULL, *lin_buf = NULL, *lin_up = NULL, *lin_rb = NULL;
   ID3D12Resource *rbuf = NULL, *rbuf_up = NULL, *btgt = NULL, *btgt_up = NULL, *btgt_rb = NULL;
   ID3D12Heap *tex_heap = NULL, *buf_heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT tex_fp;
   UINT64 tex_up_total = 0ull;
   const UINT64 lin_bytes = D12P_TILE_COPY_OFFSET + 2ull * D12P_TILE_BYTES;
   D12P_CMD_RUN exec1, exec2;
   HRESULT pass_hr = E_FAIL, tex_hr = E_FAIL, theap_hr = E_FAIL, tup_hr = E_FAIL;
   HRESULT lin_hr = E_FAIL, rbuf_hr = E_FAIL, bheap_hr = E_FAIL, btgt_hr = E_FAIL;
   HRESULT close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, lin_read_hr = E_FAIL, btgt_read_hr = E_FAIL;
   HRESULT removed;
   const char *stage = "setup";
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_copytiles_to_buffer", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&tex_fp, 0, sizeof(tex_fp));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      tex_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&tex);
      if (SUCCEEDED(tex_hr) && tex == NULL)
         tex_hr = E_FAIL;
   }
   if (SUCCEEDED(tex_hr)) {
      theap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_TEX_TILES * D12P_TILE_BYTES,
                               D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &tex_heap);
   }
   if (SUCCEEDED(theap_hr)) {
      tup_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_TEX_W, D12P_TILE_TEX_H, d12p_tile_pixel_pat, 0u, 0u, 0u,
                                           &tex_up, &tex_fp, &tex_up_total);
   }
   if (SUCCEEDED(tup_hr)) {
      lin_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, lin_bytes, D3D12_RESOURCE_FLAG_NONE, &lin_buf);
      if (SUCCEEDED(lin_hr))
         lin_hr = d12p_tile_create_buf_filled(dev, lin_bytes, 0xA5u, NULL, 0u, 0u, &lin_up);
      if (SUCCEEDED(lin_hr))
         lin_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, lin_bytes, D3D12_RESOURCE_FLAG_NONE, &lin_rb);
   }
   if (SUCCEEDED(lin_hr)) {
      D3D12_RESOURCE_DESC bdesc;

      d12p_buffer_desc(&bdesc, D12P_TILE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);
      rbuf_hr = dev->lpVtbl->CreateReservedResource(dev, &bdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                    &IID_ID3D12Resource, (void **)&rbuf);
      if (SUCCEEDED(rbuf_hr) && rbuf == NULL)
         rbuf_hr = E_FAIL;
   }
   if (SUCCEEDED(rbuf_hr)) {
      bheap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_BUF_TILES * D12P_TILE_BYTES,
                               D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &buf_heap);
   }
   if (SUCCEEDED(bheap_hr)) {
      rbuf_hr = d12p_tile_create_buf_filled(dev, D12P_TILE_BUF_BYTES, 0x33u, d12p_tile_tail_byte,
                                            (unsigned)(3u * D12P_TILE_BYTES), D12P_TILE_BUF_TAIL_BYTES, &rbuf_up);
   }
   if (SUCCEEDED(rbuf_hr)) {
      btgt_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE, &btgt);
      if (SUCCEEDED(btgt_hr))
         btgt_hr = d12p_tile_create_buf_filled(dev, D12P_TILE_BYTES, 0x5Au, NULL, 0u, 0u, &btgt_up);
      if (SUCCEEDED(btgt_hr))
         btgt_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE,
                                      &btgt_rb);
   }

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(tex_hr) || FAILED(theap_hr) || FAILED(tup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "tex_hr=0x%08lx theap_hr=0x%08lx tup_hr=0x%08lx", (unsigned long)tex_hr,
               (unsigned long)theap_hr, (unsigned long)tup_hr);
   } else if (FAILED(lin_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "lin_hr=0x%08lx", (unsigned long)lin_hr);
   } else if (FAILED(rbuf_hr) || FAILED(bheap_hr) || FAILED(btgt_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rbuf_hr=0x%08lx bheap_hr=0x%08lx btgt_hr=0x%08lx", (unsigned long)rbuf_hr,
               (unsigned long)bheap_hr, (unsigned long)btgt_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE t_all_c = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE t_all_s = { D12P_TILE_TEX_TILES, TRUE, 4u, 4u, 1u };
      const D3D12_TILED_RESOURCE_COORDINATE b_all_c = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE b_all_s = { D12P_TILE_BUF_TILES, FALSE, 0u, 0u, 0u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, tcnt = D12P_TILE_TEX_TILES, bcnt = D12P_TILE_BUF_TILES;
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      d12p_tile_wd_mark(idx, "tile_copytiles_to_buffer", "upload");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, tex, 1u, &t_all_c, &t_all_s, tex_heap, 1u, &rf, &hstart,
                                             &tcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, rbuf, 1u, &b_all_c, &b_all_s, buf_heap, 1u, &rf, &hstart,
                                             &bcnt, D3D12_TILE_MAPPING_FLAG_NONE);

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = tex_up;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = tex_fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);

      d12p_compute_transition(cl, lin_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, lin_buf, 0ull, lin_up, 0ull, lin_bytes);

      d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, rbuf, 0ull, rbuf_up, 0ull, D12P_TILE_BUF_BYTES);
      d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);

      d12p_compute_transition(cl, btgt, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, btgt, 0ull, btgt_up, 0ull, D12P_TILE_BYTES);

      close1_hr = cl->lpVtbl->Close(cl);
      if (FAILED(close1_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close1_hr=0x%08lx", (unsigned long)close1_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec1);
         if (exec1.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec1", &exec1);
         }
      }
   }

   if (ok) {
      reset_hr = d12p_tile_reset_pass(&pass, &stage);
      if (FAILED(reset_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)reset_hr);
      } else {
         /* 盒 (1,2) 2×1 拷到缓冲起点 131072（2 × 65536）；200000 字节缓冲拷第 3 块（末块 3408 字节） */
         const D3D12_TILED_RESOURCE_COORDINATE box_c = { 1u, 2u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE box_s = { 2u, TRUE, 2u, 1u, 1u };
         const D3D12_TILED_RESOURCE_COORDINATE tail_c = { 3u, 0u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE tail_s = { 1u, FALSE, 0u, 0u, 0u };
         ID3D12GraphicsCommandList *cl = pass.list;

         d12p_tile_wd_mark(idx, "tile_copytiles_to_buffer", "copy_tiles");
         cl->lpVtbl->CopyTiles(cl, tex, &box_c, &box_s, lin_buf, D12P_TILE_COPY_OFFSET,
                               D3D12_TILE_COPY_FLAG_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER);
         d12p_compute_transition(cl, lin_buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, lin_rb, 0ull, lin_buf, 0ull, lin_bytes);

         cl->lpVtbl->CopyTiles(cl, rbuf, &tail_c, &tail_s, btgt, 0ull,
                               D3D12_TILE_COPY_FLAG_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER);
         d12p_compute_transition(cl, btgt, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, btgt_rb, 0ull, btgt, 0ull, D12P_TILE_BYTES);

         close2_hr = cl->lpVtbl->Close(cl);
         if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "close2_hr=0x%08lx", (unsigned long)close2_hr);
         } else {
            d12p_cmd_execute_wait(dev, pass.queue, cl, &exec2);
            if (exec2.wait != WAIT_OBJECT_0) {
               ok = 0;
               d12p_cmd_stage_why(why, sizeof(why), "exec2", &exec2);
            }
         }
      }
   }

   if (ok) {
      D3D12_RANGE all_lin = { 0, (SIZE_T)lin_bytes };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      lin_read_hr = lin_rb->lpVtbl->Map(lin_rb, 0u, &all_lin, (void **)&p);
      if (FAILED(lin_read_hr) || p == NULL) {
         lin_read_hr = FAILED(lin_read_hr) ? lin_read_hr : E_FAIL;
         ok = 0;
         snprintf(why, sizeof(why), "lin_read_hr=0x%08lx", (unsigned long)lin_read_hr);
      } else {
         /* 核对缓冲起始偏移之前保持哨兵字节 0xA5 未被改写 */
         for (UINT64 k = 0ull; k < D12P_TILE_COPY_OFFSET; k++) {
            if (p[k] != 0xA5u) {
               ok = 0;
               snprintf(why, sizeof(why), "prefix offset=%llu got=0x%02x want=0xA5", (unsigned long long)k,
                        (unsigned)p[k]);
               break;
            }
         }
         /* 按拷贝起点 131072、每块 65536 字节、块内行距 512 与像素区核两块 */
         for (unsigned i = 0u; ok && i < 2u; i++) {
            const unsigned tx = 1u + i;
            const unsigned ty = 2u;
            const UINT64 base_off = D12P_TILE_COPY_OFFSET + (UINT64)i * D12P_TILE_BYTES;

            for (unsigned py = 0u; ok && py < D12P_TILE_STD_H; py++) {
               const unsigned char *row = p + (SIZE_T)(base_off + (UINT64)py * D12P_TILE_STD_PITCH);

               for (unsigned px = 0u; px < D12P_TILE_STD_W; px++) {
                  const unsigned x = tx * D12P_TILE_STD_W + px;
                  const unsigned y = ty * D12P_TILE_STD_H + py;
                  const UINT32 want = d12p_tile_pixel_pat(x, y);
                  const unsigned char *q = row + (SIZE_T)px * 4u;
                  const UINT32 got = (UINT32)q[0] | ((UINT32)q[1] << 8) | ((UINT32)q[2] << 16) | ((UINT32)q[3] << 24);

                  if (got != want) {
                     ok = 0;
                     snprintf(why, sizeof(why), "tile=%u at=%u,%u off=%llu got=0x%08lx want=0x%08lx", i, x, y,
                              (unsigned long long)(base_off + (UINT64)py * D12P_TILE_STD_PITCH + (UINT64)px * 4u),
                              (unsigned long)got, (unsigned long)want);
                     break;
                  }
               }
            }
         }
         lin_rb->lpVtbl->Unmap(lin_rb, 0u, &none);
      }
   }

   if (ok) {
      D3D12_RANGE all_btgt = { 0, (SIZE_T)D12P_TILE_BYTES };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      btgt_read_hr = btgt_rb->lpVtbl->Map(btgt_rb, 0u, &all_btgt, (void **)&p);
      if (FAILED(btgt_read_hr) || p == NULL) {
         btgt_read_hr = FAILED(btgt_read_hr) ? btgt_read_hr : E_FAIL;
         ok = 0;
         snprintf(why, sizeof(why), "btgt_read_hr=0x%08lx", (unsigned long)btgt_read_hr);
      } else {
         /* 200000 字节缓冲第 3 块只判前 3392 字节有效数据，其余 62144 字节不判 */
         for (unsigned k = 0u; k < D12P_TILE_BUF_TAIL_BYTES; k++) {
            const unsigned char want = d12p_tile_tail_byte(k);

            if (p[k] != want) {
               ok = 0;
               snprintf(why, sizeof(why), "buf_tail off=%u got=0x%02x want=0x%02x", k, (unsigned)p[k],
                        (unsigned)want);
               break;
            }
         }
         btgt_rb->lpVtbl->Unmap(btgt_rb, 0u, &none);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_copytiles_to_buffer tex_hr=0x%08lx rbuf_hr=0x%08lx close1_hr=0x%08lx wait1=%lu "
          "reset_hr=0x%08lx close2_hr=0x%08lx wait2=%lu lin_read_hr=0x%08lx btgt_read_hr=0x%08lx "
          "buf_valid=%u removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)tex_hr, (unsigned long)rbuf_hr, (unsigned long)close1_hr,
          (unsigned long)exec1.wait, (unsigned long)reset_hr, (unsigned long)close2_hr, (unsigned long)exec2.wait,
          (unsigned long)lin_read_hr, (unsigned long)btgt_read_hr, D12P_TILE_BUF_TAIL_BYTES, (unsigned long)removed);

   d12p_test("tile_copytiles_to_buffer", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (btgt_rb != NULL)   btgt_rb->lpVtbl->Release(btgt_rb);
   if (btgt_up != NULL)   btgt_up->lpVtbl->Release(btgt_up);
   if (btgt != NULL)      btgt->lpVtbl->Release(btgt);
   if (rbuf_up != NULL)   rbuf_up->lpVtbl->Release(rbuf_up);
   if (buf_heap != NULL)  buf_heap->lpVtbl->Release(buf_heap);
   if (rbuf != NULL)      rbuf->lpVtbl->Release(rbuf);
   if (lin_rb != NULL)    lin_rb->lpVtbl->Release(lin_rb);
   if (lin_up != NULL)    lin_up->lpVtbl->Release(lin_up);
   if (lin_buf != NULL)   lin_buf->lpVtbl->Release(lin_buf);
   if (tex_up != NULL)    tex_up->lpVtbl->Release(tex_up);
   if (tex_heap != NULL)  tex_heap->lpVtbl->Release(tex_heap);
   if (tex != NULL)       tex->lpVtbl->Release(tex);
}

/* ---- 8. tile_copytiles_from_buffer ----------------------------------------- */

static void
d12p_tile_copytiles_from_buffer(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *tex = NULL, *tex_up = NULL, *tex_rb = NULL, *lin_src = NULL, *lin_up = NULL;
   ID3D12Resource *rbuf = NULL, *rbuf_up = NULL, *rbuf_rb = NULL, *bsrc = NULL, *bsrc_up = NULL;
   ID3D12Heap *tex_heap = NULL, *buf_heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT tex_fp;
   UINT64 tex_fp_total = 0ull;
   const UINT64 lin_bytes = D12P_TILE_COPY_OFFSET + 2ull * D12P_TILE_BYTES;
   D12P_CMD_RUN exec1, exec2;
   HRESULT pass_hr = E_FAIL, tex_hr = E_FAIL, theap_hr = E_FAIL, tup_hr = E_FAIL, trb_hr = E_FAIL;
   HRESULT lin_hr = E_FAIL, rbuf_hr = E_FAIL, bheap_hr = E_FAIL, bsrc_hr = E_FAIL;
   HRESULT close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, tex_read_hr = E_FAIL, buf_read_hr = E_FAIL;
   HRESULT removed;
   const char *stage = "setup";
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_copytiles_from_buffer", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&tex_fp, 0, sizeof(tex_fp));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      tex_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&tex);
      if (SUCCEEDED(tex_hr) && tex == NULL)
         tex_hr = E_FAIL;
   }
   if (SUCCEEDED(tex_hr)) {
      theap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_TEX_TILES * D12P_TILE_BYTES,
                               D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &tex_heap);
   }
   if (SUCCEEDED(theap_hr)) {
      tup_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_TEX_W, D12P_TILE_TEX_H, NULL, 0x11223344u, 0u, 0u, &tex_up,
                                           &tex_fp, &tex_fp_total);
      if (SUCCEEDED(tup_hr))
         trb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, tex_fp_total, D3D12_RESOURCE_FLAG_NONE, &tex_rb);
   }
   if (SUCCEEDED(tup_hr) && SUCCEEDED(trb_hr)) {
      lin_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, lin_bytes, D3D12_RESOURCE_FLAG_NONE, &lin_src);
      if (SUCCEEDED(lin_hr))
         lin_hr = d12p_tile_create_buf_filled(dev, lin_bytes, 0xEEu, NULL, 0u, 0u, &lin_up);
      if (SUCCEEDED(lin_hr)) {
         D3D12_RANGE none = { 0, 0 };
         unsigned char *p = NULL;
         HRESULT mhr = lin_up->lpVtbl->Map(lin_up, 0u, &none, (void **)&p);

         if (FAILED(mhr) || p == NULL) {
            lin_hr = FAILED(mhr) ? mhr : E_FAIL;
         } else {
            /* 在缓冲 131072 偏移起依次写入 tile0 (1,2) 与 tile1 (2,2) 的线性块（行距 512） */
            for (unsigned i = 0u; i < 2u; i++) {
               const unsigned tx = 1u + i;
               const unsigned ty = 2u;
               const UINT64 base_off = D12P_TILE_COPY_OFFSET + (UINT64)i * D12P_TILE_BYTES;

               for (unsigned py = 0u; py < D12P_TILE_STD_H; py++) {
                  UINT32 *row = (UINT32 *)(p + (SIZE_T)(base_off + (UINT64)py * D12P_TILE_STD_PITCH));

                  for (unsigned px = 0u; px < D12P_TILE_STD_W; px++)
                     row[px] = d12p_tile_pixel_pat(tx * D12P_TILE_STD_W + px, ty * D12P_TILE_STD_H + py);
               }
            }
            lin_up->lpVtbl->Unmap(lin_up, 0u, NULL);
         }
      }
   }
   if (SUCCEEDED(lin_hr)) {
      D3D12_RESOURCE_DESC bdesc;

      d12p_buffer_desc(&bdesc, D12P_TILE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);
      rbuf_hr = dev->lpVtbl->CreateReservedResource(dev, &bdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                    &IID_ID3D12Resource, (void **)&rbuf);
      if (SUCCEEDED(rbuf_hr) && rbuf == NULL)
         rbuf_hr = E_FAIL;
   }
   if (SUCCEEDED(rbuf_hr)) {
      bheap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_BUF_TILES * D12P_TILE_BYTES,
                               D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &buf_heap);
   }
   if (SUCCEEDED(bheap_hr)) {
      rbuf_hr = d12p_tile_create_buf_filled(dev, D12P_TILE_BUF_BYTES, 0x77u, NULL, 0u, 0u, &rbuf_up);
      if (SUCCEEDED(rbuf_hr))
         rbuf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE,
                                      &rbuf_rb);
   }
   if (SUCCEEDED(rbuf_hr)) {
      bsrc_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE, &bsrc);
      if (SUCCEEDED(bsrc_hr))
         bsrc_hr = d12p_tile_create_buf_filled(dev, D12P_TILE_BYTES, 0xEEu, d12p_tile_tail_byte, 0u,
                                               D12P_TILE_BUF_TAIL_BYTES, &bsrc_up);
   }

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(tex_hr) || FAILED(theap_hr) || FAILED(tup_hr) || FAILED(trb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "tex_hr=0x%08lx theap_hr=0x%08lx tup_hr=0x%08lx trb_hr=0x%08lx",
               (unsigned long)tex_hr, (unsigned long)theap_hr, (unsigned long)tup_hr, (unsigned long)trb_hr);
   } else if (FAILED(lin_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "lin_hr=0x%08lx", (unsigned long)lin_hr);
   } else if (FAILED(rbuf_hr) || FAILED(bheap_hr) || FAILED(bsrc_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rbuf_hr=0x%08lx bheap_hr=0x%08lx bsrc_hr=0x%08lx", (unsigned long)rbuf_hr,
               (unsigned long)bheap_hr, (unsigned long)bsrc_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE t_all_c = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE t_all_s = { D12P_TILE_TEX_TILES, TRUE, 4u, 4u, 1u };
      const D3D12_TILED_RESOURCE_COORDINATE b_all_c = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE b_all_s = { D12P_TILE_BUF_TILES, FALSE, 0u, 0u, 0u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, tcnt = D12P_TILE_TEX_TILES, bcnt = D12P_TILE_BUF_TILES;
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      d12p_tile_wd_mark(idx, "tile_copytiles_from_buffer", "upload");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, tex, 1u, &t_all_c, &t_all_s, tex_heap, 1u, &rf, &hstart,
                                             &tcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, rbuf, 1u, &b_all_c, &b_all_s, buf_heap, 1u, &rf, &hstart,
                                             &bcnt, D3D12_TILE_MAPPING_FLAG_NONE);

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = tex_up;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = tex_fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);

      d12p_compute_transition(cl, lin_src, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, lin_src, 0ull, lin_up, 0ull, lin_bytes);
      d12p_compute_transition(cl, lin_src, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);

      d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, rbuf, 0ull, rbuf_up, 0ull, D12P_TILE_BUF_BYTES);

      d12p_compute_transition(cl, bsrc, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, bsrc, 0ull, bsrc_up, 0ull, D12P_TILE_BYTES);
      d12p_compute_transition(cl, bsrc, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);

      close1_hr = cl->lpVtbl->Close(cl);
      if (FAILED(close1_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close1_hr=0x%08lx", (unsigned long)close1_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec1);
         if (exec1.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec1", &exec1);
         }
      }
   }

   if (ok) {
      reset_hr = d12p_tile_reset_pass(&pass, &stage);
      if (FAILED(reset_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)reset_hr);
      } else {
         const D3D12_TILED_RESOURCE_COORDINATE box_c = { 1u, 2u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE box_s = { 2u, TRUE, 2u, 1u, 1u };
         const D3D12_TILED_RESOURCE_COORDINATE tail_c = { 3u, 0u, 0u, 0u };
         const D3D12_TILE_REGION_SIZE tail_s = { 1u, FALSE, 0u, 0u, 0u };
         ID3D12GraphicsCommandList *cl = pass.list;
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         d12p_tile_wd_mark(idx, "tile_copytiles_from_buffer", "copy_tiles");
         cl->lpVtbl->CopyTiles(cl, tex, &box_c, &box_s, lin_src, D12P_TILE_COPY_OFFSET,
                               D3D12_TILE_COPY_FLAG_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE);
         d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex_rb;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dst.PlacedFootprint = tex_fp;
         memset(&src, 0, sizeof(src));
         src.pResource = tex;
         src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         src.SubresourceIndex = 0u;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);

         cl->lpVtbl->CopyTiles(cl, rbuf, &tail_c, &tail_s, bsrc, 0ull,
                               D3D12_TILE_COPY_FLAG_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE);
         d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rbuf_rb, 0ull, rbuf, 0ull, D12P_TILE_BUF_BYTES);

         close2_hr = cl->lpVtbl->Close(cl);
         if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "close2_hr=0x%08lx", (unsigned long)close2_hr);
         } else {
            d12p_cmd_execute_wait(dev, pass.queue, cl, &exec2);
            if (exec2.wait != WAIT_OBJECT_0) {
               ok = 0;
               d12p_cmd_stage_why(why, sizeof(why), "exec2", &exec2);
            }
         }
      }
   }

   if (ok) {
      D3D12_RANGE all_tex = { 0, (SIZE_T)tex_fp_total };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      tex_read_hr = tex_rb->lpVtbl->Map(tex_rb, 0u, &all_tex, (void **)&p);
      if (FAILED(tex_read_hr) || p == NULL) {
         tex_read_hr = FAILED(tex_read_hr) ? tex_read_hr : E_FAIL;
         ok = 0;
         snprintf(why, sizeof(why), "tex_read_hr=0x%08lx", (unsigned long)tex_read_hr);
      } else {
         for (unsigned y = 0u; ok && y < D12P_TILE_TEX_H; y++) {
            const UINT32 *row = (const UINT32 *)(p + (SIZE_T)tex_fp.Offset + (SIZE_T)y * tex_fp.Footprint.RowPitch);

            for (unsigned x = 0u; x < D12P_TILE_TEX_W; x++) {
               const int in_box = (x >= 128u && x < 384u && y >= 256u && y < 384u);
               const UINT32 want = in_box ? d12p_tile_pixel_pat(x, y) : 0x11223344u;
               const UINT32 got = row[x];

               if (got != want) {
                  ok = 0;
                  snprintf(why, sizeof(why), "tex at=%u,%u in_box=%d got=0x%08lx want=0x%08lx", x, y, in_box,
                           (unsigned long)got, (unsigned long)want);
                  break;
               }
            }
         }
         tex_rb->lpVtbl->Unmap(tex_rb, 0u, &none);
      }
   }

   if (ok) {
      D3D12_RANGE all_buf = { 0, (SIZE_T)D12P_TILE_BUF_BYTES };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      buf_read_hr = rbuf_rb->lpVtbl->Map(rbuf_rb, 0u, &all_buf, (void **)&p);
      if (FAILED(buf_read_hr) || p == NULL) {
         buf_read_hr = FAILED(buf_read_hr) ? buf_read_hr : E_FAIL;
         ok = 0;
         snprintf(why, sizeof(why), "buf_read_hr=0x%08lx", (unsigned long)buf_read_hr);
      } else {
         for (unsigned k = 0u; k < (unsigned)(3u * D12P_TILE_BYTES); k++) {
            if (p[k] != 0x77u) {
               ok = 0;
               snprintf(why, sizeof(why), "buf_prefix off=%u got=0x%02x want=0x77", k, (unsigned)p[k]);
               break;
            }
         }
         for (unsigned k = 0u; ok && k < D12P_TILE_BUF_TAIL_BYTES; k++) {
            const unsigned char want = d12p_tile_tail_byte(k);
            const unsigned off = 3u * D12P_TILE_BYTES + k;

            if (p[off] != want) {
               ok = 0;
               snprintf(why, sizeof(why), "buf_tail off=%u got=0x%02x want=0x%02x", off, (unsigned)p[off],
                        (unsigned)want);
               break;
            }
         }
         rbuf_rb->lpVtbl->Unmap(rbuf_rb, 0u, &none);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_copytiles_from_buffer tex_hr=0x%08lx rbuf_hr=0x%08lx close1_hr=0x%08lx wait1=%lu "
          "reset_hr=0x%08lx close2_hr=0x%08lx wait2=%lu tex_read_hr=0x%08lx buf_read_hr=0x%08lx "
          "buf_valid=%u removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)tex_hr, (unsigned long)rbuf_hr, (unsigned long)close1_hr,
          (unsigned long)exec1.wait, (unsigned long)reset_hr, (unsigned long)close2_hr, (unsigned long)exec2.wait,
          (unsigned long)tex_read_hr, (unsigned long)buf_read_hr, D12P_TILE_BUF_TAIL_BYTES, (unsigned long)removed);

   d12p_test("tile_copytiles_from_buffer", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (bsrc_up != NULL)   bsrc_up->lpVtbl->Release(bsrc_up);
   if (bsrc != NULL)      bsrc->lpVtbl->Release(bsrc);
   if (rbuf_rb != NULL)   rbuf_rb->lpVtbl->Release(rbuf_rb);
   if (rbuf_up != NULL)   rbuf_up->lpVtbl->Release(rbuf_up);
   if (buf_heap != NULL)  buf_heap->lpVtbl->Release(buf_heap);
   if (rbuf != NULL)      rbuf->lpVtbl->Release(rbuf);
   if (lin_up != NULL)    lin_up->lpVtbl->Release(lin_up);
   if (lin_src != NULL)   lin_src->lpVtbl->Release(lin_src);
   if (tex_rb != NULL)    tex_rb->lpVtbl->Release(tex_rb);
   if (tex_up != NULL)    tex_up->lpVtbl->Release(tex_up);
   if (tex_heap != NULL)  tex_heap->lpVtbl->Release(tex_heap);
   if (tex != NULL)       tex->lpVtbl->Release(tex);
}

/* ---- 9. tile_alias_reuse --------------------------------------------------- */

static void
d12p_tile_alias_reuse(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res1 = NULL, *res2 = NULL, *upload = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT64 fp_total = 0ull;
   D12P_CMD_RUN exec;
   HRESULT pass_hr = E_FAIL, r1_hr = E_FAIL, r2_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_alias_reuse", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&fp, 0, sizeof(fp));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      r1_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                  &IID_ID3D12Resource, (void **)&res1);
      if (SUCCEEDED(r1_hr) && res1 == NULL)
         r1_hr = E_FAIL;
   }
   if (SUCCEEDED(r1_hr)) {
      r2_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                  &IID_ID3D12Resource, (void **)&res2);
      if (SUCCEEDED(r2_hr) && res2 == NULL)
         r2_hr = E_FAIL;
   }
   if (SUCCEEDED(r2_hr)) {
      heap_hr = d12p_tex_heap(dev, 4ull * D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      up_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_STD_W, D12P_TILE_STD_H, d12p_tile_pixel_pat, 0u,
                                          D12P_TILE_STD_W, D12P_TILE_STD_H, &upload, &fp, &fp_total);
      if (SUCCEEDED(up_hr))
         rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, fp_total, D3D12_RESOURCE_FLAG_NONE, &rb);
   }

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(r1_hr) || FAILED(r2_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "r1_hr=0x%08lx r2_hr=0x%08lx", (unsigned long)r1_hr, (unsigned long)r2_hr);
   } else if (FAILED(heap_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   } else if (FAILED(up_hr) || FAILED(rb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "up_hr=0x%08lx rb_hr=0x%08lx", (unsigned long)up_hr, (unsigned long)rb_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 1u, 1u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { 1u, TRUE, 1u, 1u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 2u, rcnt = 1u;
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_TEXTURE_COPY_LOCATION dst, src;
      D3D12_BOX box_up, box_rb;
      D3D12_RESOURCE_BARRIER alias;

      d12p_tile_wd_mark(idx, "tile_alias_reuse", "write_alias_read");
      /* 两张保留纹理的同一块 (1,1) 映射到同一个堆块 2，满足 5.9.4.4.7 的同格式同维度兼容条件 */
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res1, 1u, &coord, &size, heap, 1u, &rf, &hstart, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res2, 1u, &coord, &size, heap, 1u, &rf, &hstart, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);

      d12p_compute_transition(cl, res1, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = res1;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      box_up.left = 0u;
      box_up.top = 0u;
      box_up.front = 0u;
      box_up.right = D12P_TILE_STD_W;
      box_up.bottom = D12P_TILE_STD_H;
      box_up.back = 1u;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, D12P_TILE_STD_W, D12P_TILE_STD_H, 0u, &src, &box_up);
      d12p_compute_transition(cl, res1, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);

      memset(&alias, 0, sizeof(alias));
      alias.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
      alias.Aliasing.pResourceBefore = res1;
      alias.Aliasing.pResourceAfter = res2;
      cl->lpVtbl->ResourceBarrier(cl, 1u, &alias);

      d12p_compute_transition(cl, res2, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp;
      memset(&src, 0, sizeof(src));
      src.pResource = res2;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = 0u;
      box_rb.left = D12P_TILE_STD_W;
      box_rb.top = D12P_TILE_STD_H;
      box_rb.front = 0u;
      box_rb.right = 2u * D12P_TILE_STD_W;
      box_rb.bottom = 2u * D12P_TILE_STD_H;
      box_rb.back = 1u;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, &box_rb);
      d12p_compute_transition(cl, res2, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);

      close_hr = cl->lpVtbl->Close(cl);
      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         if (exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec", &exec);
         }
      }
   }

   if (ok) {
      D3D12_RANGE all = { 0, (SIZE_T)fp_total };
      D3D12_RANGE none = { 0, 0 };
      const unsigned char *p = NULL;

      read_hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
      if (FAILED(read_hr) || p == NULL) {
         read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
         ok = 0;
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
      } else {
         for (unsigned py = 0u; ok && py < D12P_TILE_STD_H; py++) {
            const UINT32 *row = (const UINT32 *)(p + (SIZE_T)fp.Offset + (SIZE_T)py * fp.Footprint.RowPitch);

            for (unsigned px = 0u; px < D12P_TILE_STD_W; px++) {
               const unsigned x = D12P_TILE_STD_W + px;
               const unsigned y = D12P_TILE_STD_H + py;
               const UINT32 want = d12p_tile_pixel_pat(x, y);
               const UINT32 got = row[px];

               if (got != want) {
                  ok = 0;
                  snprintf(why, sizeof(why), "at=%u,%u got=0x%08lx want=0x%08lx", x, y, (unsigned long)got,
                           (unsigned long)want);
                  break;
               }
            }
         }
         rb->lpVtbl->Unmap(rb, 0u, &none);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_alias_reuse r1_hr=0x%08lx r2_hr=0x%08lx heap_hr=0x%08lx close_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)r1_hr, (unsigned long)r2_hr, (unsigned long)heap_hr,
          (unsigned long)close_hr, (unsigned long)exec.wait, (unsigned long)read_hr, (unsigned long)removed);

   d12p_test("tile_alias_reuse", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)     rb->lpVtbl->Release(rb);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (heap != NULL)   heap->lpVtbl->Release(heap);
   if (res2 != NULL)   res2->lpVtbl->Release(res2);
   if (res1 != NULL)   res1->lpVtbl->Release(res1);
}

/* ---- 10. tile_heap_first --------------------------------------------------- */

static void
d12p_tile_heap_first(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL;
   ID3D12Heap *heap = NULL;
   D12P_DRAW_PASS pass;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT64 fp_total = 0ull;
   D12P_CMD_RUN exec1, exec2;
   HRESULT pass_hr = E_FAIL, res_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL;
   HRESULT close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, removed;
   ULONG heap_refs = 0ul, res_refs = 0ul;
   const char *stage = "setup";
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_heap_first", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&fp, 0, sizeof(fp));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;

   d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
   pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(res_hr)) {
      heap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_TEX_TILES * D12P_TILE_BYTES,
                              D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      up_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_STD_W, D12P_TILE_STD_H, NULL, 0x22446688u, 0u, 0u, &upload,
                                          &fp, &fp_total);
   }

   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "res_hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(heap_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx", (unsigned long)heap_hr);
   } else if (FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "up_hr=0x%08lx", (unsigned long)up_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { D12P_TILE_TEX_TILES, TRUE, 4u, 4u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, rcnt = D12P_TILE_TEX_TILES;
      ID3D12GraphicsCommandList *cl = pass.list;
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      d12p_tile_wd_mark(idx, "tile_heap_first", "map_and_touch");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &coord, &size, heap, 1u, &rf, &hstart, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = res;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      close1_hr = cl->lpVtbl->Close(cl);
      if (FAILED(close1_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close1_hr=0x%08lx", (unsigned long)close1_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec1);
         if (exec1.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec1", &exec1);
         }
      }
   }

   /* 先 Release 堆，再把全部块 UpdateTileMappings 成 NULL 并排一次队列同步，最后 Release 资源 */
   if (heap != NULL) {
      d12p_tile_wd_mark(idx, "tile_heap_first", "release_heap_then_null");
      heap_refs = heap->lpVtbl->Release(heap);
      heap = NULL;
   }
   if (ok && res != NULL) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { D12P_TILE_TEX_TILES, TRUE, 4u, 4u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf_null = D3D12_TILE_RANGE_FLAG_NULL;
      const UINT rcnt = D12P_TILE_TEX_TILES;

      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &coord, &size, NULL, 1u, &rf_null, NULL, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      reset_hr = d12p_tile_reset_pass(&pass, &stage);
      if (FAILED(reset_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)reset_hr);
      } else {
         close2_hr = pass.list->lpVtbl->Close(pass.list);
         if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "close2_hr=0x%08lx", (unsigned long)close2_hr);
         } else {
            d12p_cmd_execute_wait(dev, pass.queue, pass.list, &exec2);
            if (exec2.wait != WAIT_OBJECT_0) {
               ok = 0;
               d12p_cmd_stage_why(why, sizeof(why), "exec2", &exec2);
            }
         }
      }
   }
   if (res != NULL) {
      res_refs = res->lpVtbl->Release(res);
      res = NULL;
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_heap_first res_hr=0x%08lx heap_hr=0x%08lx close1_hr=0x%08lx wait1=%lu "
          "heap_refs=%lu reset_hr=0x%08lx close2_hr=0x%08lx wait2=%lu res_refs=%lu removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)res_hr, (unsigned long)heap_hr, (unsigned long)close1_hr,
          (unsigned long)exec1.wait, (unsigned long)heap_refs, (unsigned long)reset_hr, (unsigned long)close2_hr,
          (unsigned long)exec2.wait, (unsigned long)res_refs, (unsigned long)removed);

   d12p_test("tile_heap_first", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (upload != NULL) upload->lpVtbl->Release(upload);
}

/* ---- 11～12. 队列等待期间的块映射：公共部分 ---------------------------------- */

/* 看护线程的等待时长。只用于区分"入口阻塞到栅栏 F 被信号才返回"与"入口立即返回"两种
 * 行为：任何远大于一次入口调用耗时的值都可以；在入口里阻塞的实现在看护触发之前不会返回。
 * 两项各最多多占 10000 ms，仍在整组看门狗的缺省 60000 ms 之内。 */
#define D12P_TILE_GUARD_MS 10000u
/* 放开 F 之后 CPU 等栅栏 D 的上限：与看护时长取同一量级，只用于判"队列在上限内排空" */
#define D12P_TILE_QDONE_MS 10000u
/* 本节的保留缓冲两块（128 KiB），回读缓冲一块（64 KiB） */
#define D12P_TILE_Q_RES_BYTES (2ull * D12P_TILE_BYTES)

/* 看护线程：等 D12P_TILE_GUARD_MS 后若栅栏 gate 仍为 0，就由 CPU 把它信号到 1。
 * 主线程在一串队列入口调用之后读 fired：为 1 说明某个入口一直阻塞到 gate 被看护信号。 */
typedef struct D12P_TILE_GUARD {
   ID3D12Fence *gate;
   HANDLE stop;
   HANDLE thread;
   volatile LONG fired;
   HRESULT signal_hr;
} D12P_TILE_GUARD;

static DWORD WINAPI
d12p_tile_guard_main(LPVOID arg)
{
   D12P_TILE_GUARD *g = (D12P_TILE_GUARD *)arg;

   if (WaitForSingleObject(g->stop, D12P_TILE_GUARD_MS) == WAIT_TIMEOUT &&
       g->gate->lpVtbl->GetCompletedValue(g->gate) == 0ull) {
      /* 先置标志再信号：被阻塞的入口在信号之后才返回，主线程随后读到的必为 1 */
      InterlockedExchange(&g->fired, 1);
      g->signal_hr = g->gate->lpVtbl->Signal(g->gate, 1ull);
   }
   return 0;
}

static int
d12p_tile_guard_start(D12P_TILE_GUARD *g, ID3D12Fence *gate)
{
   memset(g, 0, sizeof(*g));
   g->gate = gate;
   g->signal_hr = S_OK;
   g->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (g->stop == NULL)
      return 0;
   g->thread = CreateThread(NULL, 0, d12p_tile_guard_main, g, 0, NULL);
   if (g->thread == NULL) {
      CloseHandle(g->stop);
      g->stop = NULL;
      return 0;
   }
   return 1;
}

/* 停止看护并等线程退出；返回后 fired 不再变化 */
static void
d12p_tile_guard_stop(D12P_TILE_GUARD *g)
{
   if (g->stop != NULL)
      SetEvent(g->stop);
   if (g->thread != NULL) {
      WaitForSingleObject(g->thread, INFINITE);
      CloseHandle(g->thread);
   }
   if (g->stop != NULL)
      CloseHandle(g->stop);
   g->thread = NULL;
   g->stop = NULL;
}

/* CPU 等栅栏 f 到达 value，上限 ms；返回 WaitForSingleObject 的结果（已到达时为 WAIT_OBJECT_0） */
static DWORD
d12p_tile_fence_wait(ID3D12Fence *f, UINT64 value, DWORD ms)
{
   HANDLE ev;
   DWORD w = WAIT_FAILED;

   if (f->lpVtbl->GetCompletedValue(f) >= value)
      return WAIT_OBJECT_0;
   ev = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (ev == NULL)
      return WAIT_FAILED;
   if (SUCCEEDED(f->lpVtbl->SetEventOnCompletion(f, value, ev)))
      w = WaitForSingleObject(ev, ms);
   CloseHandle(ev);
   return w;
}

/* 建一个直接命令分配器与一张打开的直接命令列表 */
static HRESULT
d12p_tile_list_create(ID3D12Device *dev, ID3D12CommandAllocator **alloc, ID3D12GraphicsCommandList **list)
{
   HRESULT hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                                    (void **)alloc);

   if (FAILED(hr) || *alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, *alloc, NULL,
                                       &IID_ID3D12GraphicsCommandList, (void **)list);
   return (FAILED(hr) || *list == NULL) ? (FAILED(hr) ? hr : E_FAIL) : S_OK;
}

/* 只提交一张已关闭的列表，不等待 */
static void
d12p_tile_submit(ID3D12CommandQueue *q, ID3D12GraphicsCommandList *cl)
{
   ID3D12CommandList *lists[1];

   lists[0] = (ID3D12CommandList *)cl;
   q->lpVtbl->ExecuteCommandLists(q, 1, lists);
}

/* 映射回读缓冲 rb 的前 bytes 字节，逐双字比对 want。全部相符时 out 写 "ok" 并返回 1；
 * 否则 out 写首个不符的字节偏移与读到的值并返回 0。映射失败时 out 写 map_hr。 */
static int
d12p_tile_check_dwords(ID3D12Resource *rb, UINT64 bytes, UINT32 want, char *out, size_t outsz)
{
   D3D12_RANGE all = { 0, (SIZE_T)bytes };
   D3D12_RANGE none = { 0, 0 };
   const UINT32 *p = NULL;
   HRESULT hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
   int ok = 1;

   if (FAILED(hr) || p == NULL) {
      snprintf(out, outsz, "map_hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   snprintf(out, outsz, "ok");
   for (UINT64 k = 0ull; k < bytes / 4ull; k++) {
      if (p[k] != want) {
         snprintf(out, outsz, "0x%llx:0x%08lx", (unsigned long long)(k * 4ull), (unsigned long)p[k]);
         ok = 0;
         break;
      }
   }
   rb->lpVtbl->Unmap(rb, 0u, &none);
   return ok;
}

/* ---- 11. tile_queued_wait -------------------------------------------------- */

/* 队列先 GPU 等一个以后才由 CPU 信号的栅栏 F，此后在同一队列上提交拷贝、改块映射、拷贝映射。
 * D3D12 允许应用这样做，驱动不得因此在入口里阻塞（WDDM 设计文档 tile-resources.md："those
 * operations will be queued behind an arbitrary long GPU wait (the app could even deadlock and
 * never signal)"）。块映射与映射拷贝按队列次序生效：先提交的 L1 读到旧映射（堆 H1），改映射
 * 之后提交的 L2 读到堆 H2，映射拷贝之后提交的 L3 从块 1 读到块 0 的新映射（堆 H2）。 */
static void
d12p_tile_queued_wait(unsigned idx, ID3D12Device *dev)
{
   const UINT32 pat_a = 0xA1A1A1A1u, pat_b = 0xB2B2B2B2u;
   const UINT32 patterns[2] = { 0xA1A1A1A1u, 0xB2B2B2B2u };
   const D3D12_TILED_RESOURCE_COORDINATE c0 = { 0u, 0u, 0u, 0u };
   const D3D12_TILED_RESOURCE_COORDINATE c1 = { 1u, 0u, 0u, 0u };
   const D3D12_TILE_REGION_SIZE one = { 1u, FALSE, 0u, 0u, 0u };
   const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
   const UINT hstart = 0u, rcnt = 1u;
   D3D12_RESOURCE_DESC rdesc, pdesc;
   D12P_DRAW_PASS pass;
   D12P_TILE_GUARD guard;
   D12P_CMD_RUN fill;
   ID3D12Resource *res = NULL, *upload = NULL, *placed[2] = { NULL, NULL }, *rb[3] = { NULL, NULL, NULL };
   ID3D12Heap *heap[2] = { NULL, NULL };
   ID3D12Fence *gate = NULL, *done = NULL;
   ID3D12CommandAllocator *alloc[3] = { NULL, NULL, NULL };
   ID3D12GraphicsCommandList *list[3] = { NULL, NULL, NULL };
   HRESULT hr, init_sig_hr = E_FAIL, qwait_hr = E_FAIL, qsig_hr = E_FAIL, release_hr = S_OK, removed;
   DWORD init_wait = WAIT_FAILED, done_wait = WAIT_FAILED;
   unsigned long long calls_ms = 0ull;
   const char *stage = "pass";
   char why[192] = "", rbs[3][48];
   int ok = 1, fired = 0, guard_ok = 0, rb_ok[3] = { 0, 0, 0 }, leak = 0;

   d12p_tile_wd_mark(idx, "tile_queued_wait", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&guard, 0, sizeof(guard));
   memset(&fill, 0, sizeof(fill));
   fill.wait = WAIT_FAILED;
   for (unsigned i = 0u; i < 3u; i++)
      snprintf(rbs[i], sizeof(rbs[i]), "not_run");

   d12p_buffer_desc(&rdesc, D12P_TILE_Q_RES_BYTES, D3D12_RESOURCE_FLAG_NONE);
   d12p_buffer_desc(&pdesc, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr)) {
      stage = "reserved";
      hr = dev->lpVtbl->CreateReservedResource(dev, &rdesc, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                               (void **)&res);
      if (SUCCEEDED(hr) && res == NULL)
         hr = E_FAIL;
   }
   for (unsigned i = 0u; i < 2u && SUCCEEDED(hr); i++) {
      stage = i == 0u ? "heap1" : "heap2";
      hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &heap[i]);
      if (SUCCEEDED(hr) && heap[i] == NULL)
         hr = E_FAIL;
      if (SUCCEEDED(hr)) {
         stage = i == 0u ? "placed1" : "placed2";
         hr = d12p_tex_placed_resource(dev, heap[i], 0ull, &pdesc, &placed[i]);
         if (SUCCEEDED(hr) && placed[i] == NULL)
            hr = E_FAIL;
      }
   }
   if (SUCCEEDED(hr)) {
      stage = "upload";
      hr = d12p_tile_create_upload_slots(dev, patterns, 2u, &upload);
   }
   for (unsigned i = 0u; i < 3u && SUCCEEDED(hr); i++) {
      stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb[i]);
      if (SUCCEEDED(hr) && rb[i] == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "fence_f";
      hr = dev->lpVtbl->CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&gate);
   }
   if (SUCCEEDED(hr)) {
      stage = "fence_d";
      hr = dev->lpVtbl->CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&done);
   }
   for (unsigned i = 0u; i < 3u && SUCCEEDED(hr); i++) {
      stage = "lists";
      hr = d12p_tile_list_create(dev, &alloc[i], &list[i]);
   }
   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }

   /* 经放置缓冲把 H1 写满图样 A、H2 写满图样 B；完成后释放放置缓冲，此后只有保留缓冲 R 访问两块堆 */
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_tile_wd_mark(idx, "tile_queued_wait", "fill_heaps");
      cl->lpVtbl->CopyBufferRegion(cl, placed[0], 0ull, upload, 0ull, D12P_TILE_BYTES);
      cl->lpVtbl->CopyBufferRegion(cl, placed[1], 0ull, upload, D12P_TILE_BYTES, D12P_TILE_BYTES);
      hr = cl->lpVtbl->Close(cl);
      if (FAILED(hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "fill_close_hr=0x%08lx", (unsigned long)hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &fill);
         if (fill.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "fill", &fill);
         }
      }
   }
   for (unsigned i = 0u; i < 2u; i++) {
      if (placed[i] != NULL)
         placed[i]->lpVtbl->Release(placed[i]);
      placed[i] = NULL;
   }

   /* 第 1 步：建立初始映射 R 块 0 → H1，CPU 等 D 到 1（不计入判定） */
   if (ok) {
      d12p_tile_wd_mark(idx, "tile_queued_wait", "initial_map");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &c0, &one, heap[0], 1u, &rf, &hstart, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      init_sig_hr = pass.queue->lpVtbl->Signal(pass.queue, done, 1ull);
      init_wait = SUCCEEDED(init_sig_hr) ? d12p_tile_fence_wait(done, 1ull, D12P_TILE_QDONE_MS) : WAIT_FAILED;
      if (FAILED(init_sig_hr) || init_wait != WAIT_OBJECT_0) {
         ok = 0;
         snprintf(why, sizeof(why), "initial_map signal_hr=0x%08lx wait=%lu", (unsigned long)init_sig_hr,
                  (unsigned long)init_wait);
      }
   }

   /* 三张拷贝列表先录好：L1、L2 读 R 块 0，L3 读 R 块 1。录制时刻不影响读到的映射，
    * 映射按提交到队列的次序生效。 */
   for (unsigned i = 0u; i < 3u && ok; i++) {
      const UINT64 src_off = i == 2u ? D12P_TILE_BYTES : 0ull;

      list[i]->lpVtbl->CopyBufferRegion(list[i], rb[i], 0ull, res, src_off, D12P_TILE_BYTES);
      hr = list[i]->lpVtbl->Close(list[i]);
      if (FAILED(hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "l%u_close_hr=0x%08lx", i + 1u, (unsigned long)hr);
      }
   }

   /* 第 2 步：起看护线程 */
   if (ok) {
      guard_ok = d12p_tile_guard_start(&guard, gate);
      if (!guard_ok) {
         ok = 0;
         snprintf(why, sizeof(why), "guard_thread_failed");
      }
   }

   /* 第 3 步：队列先等 F，再依次提交与改映射；入口都应立即返回 */
   if (ok) {
      const unsigned long long t0 = d12p_ticks();

      d12p_tile_wd_mark(idx, "tile_queued_wait", "queue_wait_f");
      qwait_hr = pass.queue->lpVtbl->Wait(pass.queue, gate, 1ull);
      d12p_tile_wd_mark(idx, "tile_queued_wait", "execute_l1");
      d12p_tile_submit(pass.queue, list[0]);
      d12p_tile_wd_mark(idx, "tile_queued_wait", "update_tile_mappings_h2");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &c0, &one, heap[1], 1u, &rf, &hstart, &rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_wd_mark(idx, "tile_queued_wait", "execute_l2");
      d12p_tile_submit(pass.queue, list[1]);
      d12p_tile_wd_mark(idx, "tile_queued_wait", "copy_tile_mappings");
      pass.queue->lpVtbl->CopyTileMappings(pass.queue, res, &c1, res, &c0, &one, D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_wd_mark(idx, "tile_queued_wait", "execute_l3");
      d12p_tile_submit(pass.queue, list[2]);
      qsig_hr = pass.queue->lpVtbl->Signal(pass.queue, done, 2ull);
      calls_ms = d12p_us_since(t0) / 1000ull;
      fired = (int)InterlockedCompareExchange(&guard.fired, 0, 0);
   }

   /* 第 4 步：停看护；看护没有信号 F 时由主线程信号，再 CPU 等 D 到 2 */
   if (guard_ok) {
      d12p_tile_wd_mark(idx, "tile_queued_wait", "release_f");
      d12p_tile_guard_stop(&guard);
      if (!guard.fired)
         release_hr = gate->lpVtbl->Signal(gate, 1ull);
      done_wait = d12p_tile_fence_wait(done, 2ull, D12P_TILE_QDONE_MS);
      /* 队列未在上限内排空时，GPU 可能仍在使用这些对象：不释放，留给进程退出 */
      leak = done_wait != WAIT_OBJECT_0;
   }

   /* 第 5 步：判定 */
   if (ok) {
      if (FAILED(qwait_hr) || FAILED(qsig_hr) || FAILED(release_hr) || FAILED(guard.signal_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "queue_wait_hr=0x%08lx signal_hr=0x%08lx release_hr=0x%08lx guard_hr=0x%08lx",
                  (unsigned long)qwait_hr, (unsigned long)qsig_hr, (unsigned long)release_hr,
                  (unsigned long)guard.signal_hr);
      } else if (fired) {
         ok = 0;
         snprintf(why, sizeof(why), "guard_fired=1 (a queue entry blocked until fence F was signaled)");
      } else if (done_wait != WAIT_OBJECT_0) {
         ok = 0;
         snprintf(why, sizeof(why), "done_wait=%lu limit_ms=%u", (unsigned long)done_wait,
                  (unsigned)D12P_TILE_QDONE_MS);
      }
   }
   /* D 到达 2 时三张列表都已执行完；看护触发等失败情形下也读回，供诊断 */
   if (done_wait == WAIT_OBJECT_0) {
      d12p_tile_wd_mark(idx, "tile_queued_wait", "readback");
      rb_ok[0] = d12p_tile_check_dwords(rb[0], D12P_TILE_BYTES, pat_a, rbs[0], sizeof(rbs[0]));
      rb_ok[1] = d12p_tile_check_dwords(rb[1], D12P_TILE_BYTES, pat_b, rbs[1], sizeof(rbs[1]));
      rb_ok[2] = d12p_tile_check_dwords(rb[2], D12P_TILE_BYTES, pat_b, rbs[2], sizeof(rbs[2]));
      if (ok && !(rb_ok[0] && rb_ok[1] && rb_ok[2])) {
         ok = 0;
         snprintf(why, sizeof(why), "rb1=%s rb2=%s rb3=%s (want rb1=0x%08lx rb2=rb3=0x%08lx)", rbs[0], rbs[1], rbs[2],
                  (unsigned long)pat_a, (unsigned long)pat_b);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_queued_wait calls_ms=%llu guard_fired=%d rb1=%s rb2=%s rb3=%s queue_wait_hr=0x%08lx "
          "signal_hr=0x%08lx done_wait=%lu removed=0x%08lx\n",
          D12P_TILE_TAG, idx, calls_ms, fired, rbs[0], rbs[1], rbs[2], (unsigned long)qwait_hr, (unsigned long)qsig_hr,
          (unsigned long)done_wait, (unsigned long)removed);

   d12p_test("tile_queued_wait", ok, why);
   if (leak)
      return;
   for (unsigned i = 0u; i < 3u; i++) {
      if (list[i] != NULL)
         list[i]->lpVtbl->Release(list[i]);
      if (alloc[i] != NULL)
         alloc[i]->lpVtbl->Release(alloc[i]);
      if (rb[i] != NULL)
         rb[i]->lpVtbl->Release(rb[i]);
   }
   if (done != NULL)
      done->lpVtbl->Release(done);
   if (gate != NULL)
      gate->lpVtbl->Release(gate);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (res != NULL)
      res->lpVtbl->Release(res);
   for (unsigned i = 0u; i < 2u; i++) {
      if (heap[i] != NULL)
         heap[i]->lpVtbl->Release(heap[i]);
   }
   d12p_draw_pass_destroy(&pass);
}

/* ---- 12. tile_queued_pending ----------------------------------------------- */

/* 队列先 GPU 等以后才由 CPU 信号的栅栏 F，再建一份新的保留缓冲并在同一队列上提交读它的
 * 拷贝：这次提交会执行驱动在建立时挂上的待做零页绑定。入口同样不得阻塞到 F 被信号。
 * 层级 1 上读未映射块的结果未定义，回读只记首 4 字节、不判。 */
static void
d12p_tile_queued_pending(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC rdesc;
   D12P_DRAW_PASS pass;
   D12P_TILE_GUARD guard;
   ID3D12Resource *res = NULL, *rb = NULL;
   ID3D12Fence *gate = NULL, *done = NULL;
   HRESULT hr, res_hr = E_FAIL, close_hr = E_FAIL, qwait_hr = E_FAIL, qsig_hr = E_FAIL, release_hr = S_OK;
   HRESULT read_hr = E_FAIL, removed;
   DWORD done_wait = WAIT_FAILED;
   unsigned long long calls_ms = 0ull;
   UINT32 rb_head = 0u;
   const char *stage = "pass";
   char why[192] = "";
   int ok = 1, fired = 0, guard_ok = 0, leak = 0;

   d12p_tile_wd_mark(idx, "tile_queued_pending", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&guard, 0, sizeof(guard));
   d12p_buffer_desc(&rdesc, D12P_TILE_Q_RES_BYTES, D3D12_RESOURCE_FLAG_NONE);

   hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr)) {
      stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
      if (SUCCEEDED(hr) && rb == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "fence_f";
      hr = dev->lpVtbl->CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&gate);
   }
   if (SUCCEEDED(hr)) {
      stage = "fence_d";
      hr = dev->lpVtbl->CreateFence(dev, 0ull, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&done);
   }
   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      guard_ok = d12p_tile_guard_start(&guard, gate);
      if (!guard_ok) {
         ok = 0;
         snprintf(why, sizeof(why), "guard_thread_failed");
      }
   }

   if (ok) {
      const unsigned long long t0 = d12p_ticks();
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_tile_wd_mark(idx, "tile_queued_pending", "queue_wait_f");
      qwait_hr = pass.queue->lpVtbl->Wait(pass.queue, gate, 1ull);
      d12p_tile_wd_mark(idx, "tile_queued_pending", "create_reserved");
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &rdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
      if (SUCCEEDED(res_hr)) {
         cl->lpVtbl->CopyBufferRegion(cl, rb, 0ull, res, 0ull, D12P_TILE_BYTES);
         close_hr = cl->lpVtbl->Close(cl);
         if (SUCCEEDED(close_hr)) {
            d12p_tile_wd_mark(idx, "tile_queued_pending", "execute");
            d12p_tile_submit(pass.queue, cl);
         }
      }
      qsig_hr = pass.queue->lpVtbl->Signal(pass.queue, done, 1ull);
      calls_ms = d12p_us_since(t0) / 1000ull;
      fired = (int)InterlockedCompareExchange(&guard.fired, 0, 0);
   }

   if (guard_ok) {
      d12p_tile_wd_mark(idx, "tile_queued_pending", "release_f");
      d12p_tile_guard_stop(&guard);
      if (!guard.fired)
         release_hr = gate->lpVtbl->Signal(gate, 1ull);
      done_wait = d12p_tile_fence_wait(done, 1ull, D12P_TILE_QDONE_MS);
      /* 队列未在上限内排空时，GPU 可能仍在使用这些对象：不释放，留给进程退出 */
      leak = done_wait != WAIT_OBJECT_0;
   }

   if (ok) {
      if (FAILED(res_hr) || FAILED(close_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "res_hr=0x%08lx close_hr=0x%08lx", (unsigned long)res_hr,
                  (unsigned long)close_hr);
      } else if (FAILED(qwait_hr) || FAILED(qsig_hr) || FAILED(release_hr) || FAILED(guard.signal_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "queue_wait_hr=0x%08lx signal_hr=0x%08lx release_hr=0x%08lx guard_hr=0x%08lx",
                  (unsigned long)qwait_hr, (unsigned long)qsig_hr, (unsigned long)release_hr,
                  (unsigned long)guard.signal_hr);
      } else if (fired) {
         ok = 0;
         snprintf(why, sizeof(why), "guard_fired=1 (a queue entry blocked until fence F was signaled)");
      } else if (done_wait != WAIT_OBJECT_0) {
         ok = 0;
         snprintf(why, sizeof(why), "done_wait=%lu limit_ms=%u", (unsigned long)done_wait,
                  (unsigned)D12P_TILE_QDONE_MS);
      }
   }
   if (done_wait == WAIT_OBJECT_0 && SUCCEEDED(close_hr)) {
      D3D12_RANGE head = { 0, 4 };
      D3D12_RANGE none = { 0, 0 };
      const UINT32 *p = NULL;

      read_hr = rb->lpVtbl->Map(rb, 0u, &head, (void **)&p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         rb_head = p[0];
         rb->lpVtbl->Unmap(rb, 0u, &none);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_queued_pending calls_ms=%llu guard_fired=%d res_hr=0x%08lx close_hr=0x%08lx "
          "queue_wait_hr=0x%08lx signal_hr=0x%08lx done_wait=%lu read_hr=0x%08lx rb_head=0x%08lx removed=0x%08lx\n",
          D12P_TILE_TAG, idx, calls_ms, fired, (unsigned long)res_hr, (unsigned long)close_hr,
          (unsigned long)qwait_hr, (unsigned long)qsig_hr, (unsigned long)done_wait, (unsigned long)read_hr,
          (unsigned long)rb_head, (unsigned long)removed);

   d12p_test("tile_queued_pending", ok, why);
   if (leak)
      return;
   if (done != NULL)
      done->lpVtbl->Release(done);
   if (gate != NULL)
      gate->lpVtbl->Release(gate);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_draw_pass_destroy(&pass);
}

/* ---- -tier2 公共计算管线与期望计算 ------------------------------------------ */

typedef struct D12P_TILE_CS {
   D12P_DRAW_PASS pass;
   ID3D12DescriptorHeap *vheap;
   ID3D12DescriptorHeap *sheap;
   SIZE_T vcpu, scpu;
   UINT64 vgpu, sgpu;
   UINT vinc, sinc;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   ID3D12Resource *out;
   ID3D12Resource *rb;
   UINT64 out_bytes;
} D12P_TILE_CS;

static void
d12p_tile_cs_destroy(D12P_TILE_CS *c)
{
   if (c->pso != NULL)   c->pso->lpVtbl->Release(c->pso);
   if (c->rs != NULL)    c->rs->lpVtbl->Release(c->rs);
   if (c->sheap != NULL) c->sheap->lpVtbl->Release(c->sheap);
   if (c->vheap != NULL) c->vheap->lpVtbl->Release(c->vheap);
   if (c->rb != NULL)    c->rb->lpVtbl->Release(c->rb);
   if (c->out != NULL)   c->out->lpVtbl->Release(c->out);
   d12p_draw_pass_destroy(&c->pass);
   memset(c, 0, sizeof(*c));
}

static void
d12p_tile_srv_tex2d(ID3D12Device *dev, ID3D12Resource *res, DXGI_FORMAT fmt, UINT mips,
                    D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;

   memset(&srv, 0, sizeof(srv));
   srv.Format = fmt;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Texture2D.MostDetailedMip = 0u;
   srv.Texture2D.MipLevels = mips;
   dev->lpVtbl->CreateShaderResourceView(dev, res, &srv, slot);
}

static void
d12p_tile_make_sampler(ID3D12Device *dev, D3D12_FILTER filter, D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SAMPLER_DESC sd;

   memset(&sd, 0, sizeof(sd));
   sd.Filter = filter;
   sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.MipLODBias = 0.0f;
   sd.MaxAnisotropy = 1u;
   sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   sd.MinLOD = 0.0f;
   sd.MaxLOD = D3D12_FLOAT32_MAX;
   dev->lpVtbl->CreateSampler(dev, &sd, slot);
}

/* 建立计算着色器管线与读回缓冲。minmax_static 非 0 时使用两个静态归约采样器（不建采样器堆），
 * 否则建 t0/u0/s0 描述符表与 4 双字根常量 b0。 */
static HRESULT
d12p_tile_cs_init(ID3D12Device *dev, const char *shader, UINT64 out_bytes, UINT nviews, UINT nsamp,
                  int minmax_static, D12P_TILE_CS *c, const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_tile_find_dxil(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[3];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_STATIC_SAMPLER_DESC ss[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   memset(c, 0, sizeof(*c));
   c->out_bytes = out_bytes;
   *stage = "container";
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;

   *stage = "pass";
   hr = d12p_draw_pass_create(dev, &c->pass);
   if (FAILED(hr))
      return hr;

   *stage = "buffers";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, out_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                           &c->out);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, out_bytes, D3D12_RESOURCE_FLAG_NONE, &c->rb);
   if (FAILED(hr) || c->out == NULL || c->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "vheap";
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, nviews,
                         D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &c->vheap);
   if (FAILED(hr) || c->vheap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_bind_starts(c->vheap, &c->vcpu, &c->vgpu);
   c->vinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   if (c->vinc == 0u)
      return E_FAIL;

   if (nsamp > 0u) {
      *stage = "sheap";
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, nsamp,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &c->sheap);
      if (FAILED(hr) || c->sheap == NULL)
         return FAILED(hr) ? hr : E_FAIL;
      d12p_bind_starts(c->sheap, &c->scpu, &c->sgpu);
      c->sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
      if (c->sinc == 0u)
         return E_FAIL;
   }

   /* 输出缓冲的原始 UAV 固定放在视图堆最后一个槽位（nviews - 1） */
   d12p_compute_uav(dev, c->out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, (unsigned)(out_bytes / 4ull), 0u, 0ull,
                    d12p_bind_slot(c->vcpu, nviews - 1u, c->vinc));

   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   memset(&ver, 0, sizeof(ver));
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 1u;
   ranges[0].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[1].NumDescriptors = 1u;
   ranges[1].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[0].DescriptorTable.NumDescriptorRanges = 1u;
   params[0].DescriptorTable.pDescriptorRanges = &ranges[0];
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[1].DescriptorTable.NumDescriptorRanges = 1u;
   params[1].DescriptorTable.pDescriptorRanges = &ranges[1];
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

   if (minmax_static) {
      memset(ss, 0, sizeof(ss));
      for (unsigned k = 0u; k < 2u; k++) {
         ss[k].Filter = (k == 0u) ? D3D12_FILTER_MINIMUM_MIN_MAG_MIP_LINEAR
                                  : D3D12_FILTER_MAXIMUM_MIN_MAG_MIP_LINEAR;
         ss[k].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         ss[k].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         ss[k].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         ss[k].MaxAnisotropy = 1u;
         ss[k].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
         ss[k].MinLOD = 0.0f;
         ss[k].MaxLOD = D3D12_FLOAT32_MAX;
         ss[k].ShaderRegister = k;
         ss[k].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      }
      ver.Desc_1_1.NumParameters = 2u;
      ver.Desc_1_1.NumStaticSamplers = 2u;
      ver.Desc_1_1.pStaticSamplers = ss;
   } else {
      ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
      ranges[2].NumDescriptors = 1u;
      ranges[2].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[2].DescriptorTable.NumDescriptorRanges = 1u;
      params[2].DescriptorTable.pDescriptorRanges = &ranges[2];
      params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
      params[3].Constants.Num32BitValues = 4u;
      params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      ver.Desc_1_1.NumParameters = 4u;
   }

   *stage = "rs";
   hr = d12p_pso_open_rs(dev, &ver, &c->rs, stage);
   if (FAILED(hr) || c->rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, c->rs, sh, &c->pso);
   if (FAILED(hr) || c->pso == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   return S_OK;
}

/* 关闭命令列表、执行等待并把输出 UAV 的内容读进 dst（以 32 位双字计） */
static int
d12p_tile_cs_exec_read(unsigned idx, const char *test, ID3D12Device *dev, D12P_TILE_CS *c, UINT32 *dst,
                       UINT64 nwords, HRESULT *out_close_hr, D12P_CMD_RUN *exec, HRESULT *out_read_hr, char *why,
                       size_t whysz)
{
   ID3D12GraphicsCommandList *cl = c->pass.list;
   D3D12_RANGE all = { 0, (SIZE_T)c->out_bytes };
   D3D12_RANGE none = { 0, 0 };
   void *p = NULL;
   UINT64 copy_words = c->out_bytes / 4ull;

   (void)idx;
   (void)test;
   d12p_compute_transition(cl, c->out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, c->rb, 0ull, c->out, 0ull, c->out_bytes);
   *out_close_hr = cl->lpVtbl->Close(cl);
   if (FAILED(*out_close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)*out_close_hr);
      return 0;
   }
   d12p_cmd_execute_wait(dev, c->pass.queue, cl, exec);
   if (exec->wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "exec", exec);
      return 0;
   }
   *out_read_hr = c->rb->lpVtbl->Map(c->rb, 0u, &all, &p);
   if (FAILED(*out_read_hr) || p == NULL) {
      *out_read_hr = FAILED(*out_read_hr) ? *out_read_hr : E_FAIL;
      snprintf(why, whysz, "read_hr=0x%08lx", (unsigned long)*out_read_hr);
      return 0;
   }
   if (copy_words > nwords)
      copy_words = nwords;
   memcpy(dst, p, (size_t)(copy_words * 4ull));
   c->rb->lpVtbl->Unmap(c->rb, 0u, &none);
   return 1;
}

/* 按下面的双线性权重在 C 里算出期望 R（不抄常量） */
static float
d12p_tile_calc_straddle_r(float x, float y)
{
   const int x0 = (int)floorf(x - 0.5f);
   const int y0 = (int)floorf(y - 0.5f);
   const float fx = (x - 0.5f) - (float)x0;
   const float fy = (y - 0.5f) - (float)y0;
   float acc = 0.0f;

   for (int dx = 0; dx <= 1; dx++) {
      const float wx = (dx == 0) ? (1.0f - fx) : fx;

      for (int dy = 0; dy <= 1; dy++) {
         const float wy = (dy == 0) ? (1.0f - fy) : fy;
         const int px = x0 + dx;
         const int py = y0 + dy;
         const int tx = px / (int)D12P_TILE_STD_W;
         const int ty = py / (int)D12P_TILE_STD_H;
         const float val = (px >= 0 && py >= 0 && tx == 0 && ty == 0) ? 255.0f : 0.0f;

         acc += wx * wy * val;
      }
   }
   return acc;
}

/* 按下面的足迹规则在 C 里算出：权重非零的纹素是否全部落在块 (1, 1) 内 */
static int
d12p_tile_calc_footprint_mapped(float u, float v, int is_linear)
{
   const float x = u * (float)D12P_TILE_TEX_W;
   const float y = v * (float)D12P_TILE_TEX_H;

   if (!is_linear) {
      int px = (int)floorf(x);
      int py = (int)floorf(y);

      if (px < 0)
         px = 0;
      else if (px >= (int)D12P_TILE_TEX_W)
         px = (int)D12P_TILE_TEX_W - 1;
      if (py < 0)
         py = 0;
      else if (py >= (int)D12P_TILE_TEX_H)
         py = (int)D12P_TILE_TEX_H - 1;
      return ((px / (int)D12P_TILE_STD_W) == 1 && (py / (int)D12P_TILE_STD_H) == 1) ? 1 : 0;
   }

   {
      const int x0 = (int)floorf(x - 0.5f);
      const int y0 = (int)floorf(y - 0.5f);
      const float fx = (x - 0.5f) - (float)x0;
      const float fy = (y - 0.5f) - (float)y0;

      for (int dx = 0; dx <= 1; dx++) {
         const float wx = (dx == 0) ? (1.0f - fx) : fx;

         for (int dy = 0; dy <= 1; dy++) {
            const float wy = (dy == 0) ? (1.0f - fy) : fy;
            int px, py;

            if (wx * wy == 0.0f)
               continue;
            px = x0 + dx;
            py = y0 + dy;
            if (px < 0)
               px = 0;
            else if (px >= (int)D12P_TILE_TEX_W)
               px = (int)D12P_TILE_TEX_W - 1;
            if (py < 0)
               py = 0;
            else if (py >= (int)D12P_TILE_TEX_H)
               py = (int)D12P_TILE_TEX_H - 1;
            if ((px / (int)D12P_TILE_STD_W) != 1 || (py / (int)D12P_TILE_STD_H) != 1)
               return 0;
         }
      }
   }
   return 1;
}

typedef struct D12P_TILE_FB_CONSTS {
   UINT32 mode;
   UINT32 out_off;
   float coord_x;
   float coord_y;
} D12P_TILE_FB_CONSTS;

/* ---- 13. tier2_null_read ------------------------------------------------- */

static void
d12p_tile_tier2_null_read(unsigned idx, ID3D12Device *dev)
{
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL;
   ID3D12Heap *heap = NULL;
   D12P_TILE_CS cs;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT64 fp_total = 0ull;
   UINT32 words[10];
   D12P_CMD_RUN exec;
   const char *stage = "setup";
   HRESULT setup_hr = E_FAIL, res_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_null_read", "setup");
   memset(&cs, 0, sizeof(cs));
   memset(&fp, 0, sizeof(fp));
   memset(words, 0, sizeof(words));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   setup_hr = d12p_tile_cs_init(dev, "tile_feedback_cs", 40ull, 2u, 1u, 0, &cs, &stage);
   if (SUCCEEDED(setup_hr)) {
      d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
      stage = "reserved";
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(res_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "upload";
      up_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_STD_W, D12P_TILE_STD_H, d12p_tile_pixel_pat, 0u, 0u, 0u,
                                          &upload, &fp, &fp_total);
   }

   if (FAILED(setup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)setup_hr);
   } else if (FAILED(res_hr) || FAILED(heap_hr) || FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s res_hr=0x%08lx heap_hr=0x%08lx up_hr=0x%08lx", stage,
               (unsigned long)res_hr, (unsigned long)heap_hr, (unsigned long)up_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { 1u, TRUE, 1u, 1u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, rcnt = 1u;
      ID3D12GraphicsCommandList *cl = cs.pass.list;
      ID3D12DescriptorHeap *heaps[2] = { cs.vheap, cs.sheap };
      D3D12_TEXTURE_COPY_LOCATION dst, src;
      D12P_TILE_FB_CONSTS cdata;

      d12p_tile_wd_mark(idx, "tier2_null_read", "dispatch");
      /* 只映射块 (0, 0)；其余 15 块保持 NULL */
      cs.pass.queue->lpVtbl->UpdateTileMappings(cs.pass.queue, res, 1u, &coord, &size, heap, 1u, &rf, &hstart,
                                                &rcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_srv_tex2d(dev, res, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, d12p_bind_slot(cs.vcpu, 0u, cs.vinc));
      d12p_tile_make_sampler(dev, D3D12_FILTER_MIN_MAG_MIP_POINT, d12p_bind_slot(cs.scpu, 0u, cs.sinc));

      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = res;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      d12p_compute_transition(cl, cs.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs.rs);
      cl->lpVtbl->SetPipelineState(cl, cs.pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2u, heaps);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, d12p_compute_gpu_slot(cs.vgpu, 0u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, d12p_compute_gpu_slot(cs.vgpu, 1u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 2u, d12p_compute_gpu_slot(cs.sgpu, 0u, cs.sinc));

      /* 派发 0：Load 块 (0,0) 中心 (64, 64) */
      cdata.mode = 0u;
      cdata.out_off = 0u;
      cdata.coord_x = 64.0f;
      cdata.coord_y = 64.0f;
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3u, 4u, &cdata, 0u);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);

      /* 派发 1：Load NULL 块 (1,1) 中心 (192, 192) */
      cdata.out_off = 20u;
      cdata.coord_x = 192.0f;
      cdata.coord_y = 192.0f;
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3u, 4u, &cdata, 0u);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);

      if (!d12p_tile_cs_exec_read(idx, "tier2_null_read", dev, &cs, words, 10ull, &close_hr, &exec, &read_hr,
                                  why, sizeof(why))) {
         ok = 0;
      } else {
         const UINT32 want0 = d12p_tile_pixel_pat(64u, 64u);
         const UINT32 got0_r = (UINT32)(d12p_tile_f32(words[0]) * 255.0f + 0.5f);
         const UINT32 got0_g = (UINT32)(d12p_tile_f32(words[1]) * 255.0f + 0.5f);
         const UINT32 got0_b = (UINT32)(d12p_tile_f32(words[2]) * 255.0f + 0.5f);
         const UINT32 got0_a = (UINT32)(d12p_tile_f32(words[3]) * 255.0f + 0.5f);
         const UINT32 got0_packed = got0_r | (got0_g << 8) | (got0_b << 16) | (got0_a << 24);

         if (got0_packed != want0) {
            ok = 0;
            snprintf(why, sizeof(why), "coord=64,64 got=0x%08lx want=0x%08lx", (unsigned long)got0_packed,
                     (unsigned long)want0);
         } else {
            for (unsigned c = 0u; c < 4u; c++) {
               if (d12p_tile_f32(words[5u + c]) != 0.0f) {
                  ok = 0;
                  snprintf(why, sizeof(why), "coord=192,192 comp=%u got=%g want=0", c,
                           (double)d12p_tile_f32(words[5u + c]));
                  break;
               }
            }
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_null_read setup_hr=0x%08lx res_hr=0x%08lx close_hr=0x%08lx wait=%lu read_hr=0x%08lx "
          "mapped=(%.3f,%.3f,%.3f,%.3f) null=(%.3f,%.3f,%.3f,%.3f) removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)setup_hr, (unsigned long)res_hr, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, (double)d12p_tile_f32(words[0]),
          (double)d12p_tile_f32(words[1]), (double)d12p_tile_f32(words[2]), (double)d12p_tile_f32(words[3]),
          (double)d12p_tile_f32(words[5]), (double)d12p_tile_f32(words[6]), (double)d12p_tile_f32(words[7]),
          (double)d12p_tile_f32(words[8]), (unsigned long)removed);

   d12p_test("tier2_null_read", ok, why);
   d12p_tile_cs_destroy(&cs);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (heap != NULL)   heap->lpVtbl->Release(heap);
   if (res != NULL)    res->lpVtbl->Release(res);
}

/* ---- 14. tier2_filter_straddle ------------------------------------------- */

static void
d12p_tile_tier2_filter_straddle(unsigned idx, ID3D12Device *dev)
{
   static const float coords[3][2] = {
      { 127.5f, 64.5f },
      { 128.25f, 64.5f },
      { 128.0f, 128.0f },
   };
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL;
   ID3D12Heap *heap = NULL;
   D12P_TILE_CS cs;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT64 fp_total = 0ull;
   UINT32 words[15];
   float want_r[3] = { 0.0f, 0.0f, 0.0f };
   float got_r255[3] = { 0.0f, 0.0f, 0.0f };
   D12P_CMD_RUN exec;
   const char *stage = "setup";
   HRESULT setup_hr = E_FAIL, res_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_filter_straddle", "setup");
   memset(&cs, 0, sizeof(cs));
   memset(&fp, 0, sizeof(fp));
   memset(words, 0, sizeof(words));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   for (unsigned c = 0u; c < 3u; c++)
      want_r[c] = d12p_tile_calc_straddle_r(coords[c][0], coords[c][1]);

   setup_hr = d12p_tile_cs_init(dev, "tile_feedback_cs", 60ull, 2u, 1u, 0, &cs, &stage);
   if (SUCCEEDED(setup_hr)) {
      d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
      stage = "reserved";
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(res_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "upload";
      up_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_STD_W, D12P_TILE_STD_H, NULL, 0xffffffffu, 0u, 0u, &upload,
                                          &fp, &fp_total);
   }

   if (FAILED(setup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)setup_hr);
   } else if (FAILED(res_hr) || FAILED(heap_hr) || FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s res_hr=0x%08lx heap_hr=0x%08lx up_hr=0x%08lx", stage,
               (unsigned long)res_hr, (unsigned long)heap_hr, (unsigned long)up_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { 1u, TRUE, 1u, 1u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, rcnt = 1u;
      ID3D12GraphicsCommandList *cl = cs.pass.list;
      ID3D12DescriptorHeap *heaps[2] = { cs.vheap, cs.sheap };
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      d12p_tile_wd_mark(idx, "tier2_filter_straddle", "dispatch");
      cs.pass.queue->lpVtbl->UpdateTileMappings(cs.pass.queue, res, 1u, &coord, &size, heap, 1u, &rf, &hstart,
                                                &rcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_srv_tex2d(dev, res, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, d12p_bind_slot(cs.vcpu, 0u, cs.vinc));
      d12p_tile_make_sampler(dev, D3D12_FILTER_MIN_MAG_MIP_LINEAR, d12p_bind_slot(cs.scpu, 0u, cs.sinc));

      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = res;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      d12p_compute_transition(cl, cs.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs.rs);
      cl->lpVtbl->SetPipelineState(cl, cs.pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2u, heaps);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, d12p_compute_gpu_slot(cs.vgpu, 0u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, d12p_compute_gpu_slot(cs.vgpu, 1u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 2u, d12p_compute_gpu_slot(cs.sgpu, 0u, cs.sinc));

      for (unsigned c = 0u; c < 3u; c++) {
         D12P_TILE_FB_CONSTS cdata;

         cdata.mode = 1u;
         cdata.out_off = c * 20u;
         cdata.coord_x = coords[c][0] / (float)D12P_TILE_TEX_W;
         cdata.coord_y = coords[c][1] / (float)D12P_TILE_TEX_H;
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3u, 4u, &cdata, 0u);
         cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      }

      if (!d12p_tile_cs_exec_read(idx, "tier2_filter_straddle", dev, &cs, words, 15ull, &close_hr, &exec, &read_hr,
                                  why, sizeof(why))) {
         ok = 0;
      } else {
         for (unsigned c = 0u; c < 3u; c++) {
            const float r255 = d12p_tile_f32(words[c * 5u]) * 255.0f;
            const float lo = floorf(want_r[c]);
            const float hi = ceilf(want_r[c]);
            const int match = (lo == hi) ? (fabsf(r255 - want_r[c]) <= 1.0f)
                                         : (r255 >= lo - 0.05f && r255 <= hi + 0.05f);

            got_r255[c] = r255;
            if (!match && ok) {
               ok = 0;
               snprintf(why, sizeof(why), "texel=(%.2f,%.2f) got_r=%.4f want_r=%.4f (range [%.0f,%.0f])",
                        (double)coords[c][0], (double)coords[c][1], (double)r255, (double)want_r[c], (double)lo,
                        (double)hi);
            }
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_filter_straddle setup_hr=0x%08lx res_hr=0x%08lx close_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx got=(%.4f,%.4f,%.4f) want=(%.4f,%.4f,%.4f) removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)setup_hr, (unsigned long)res_hr, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, (double)got_r255[0], (double)got_r255[1],
          (double)got_r255[2], (double)want_r[0], (double)want_r[1], (double)want_r[2], (unsigned long)removed);

   d12p_test("tier2_filter_straddle", ok, why);
   d12p_tile_cs_destroy(&cs);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (heap != NULL)   heap->lpVtbl->Release(heap);
   if (res != NULL)    res->lpVtbl->Release(res);
}

/* ---- 15. tier2_feedback -------------------------------------------------- */

static void
d12p_tile_tier2_feedback(unsigned idx, ID3D12Device *dev)
{
    /* 前 4 项按足迹规则核对采样；后 2 项补测 Load(..., out status) */
   static const struct {
      const char *label;
      UINT32 mode;
      int is_linear;
      float cx;
      float cy;
   } cases[6] = {
      { "sample_pt_in",   2u, 0, 0.25f,                0.25f },
      { "sample_lin_edge",2u, 1, 0.25f,                0.25f },
      { "sample_lin_00_10",2u,1, 128.25f / 512.0f,     64.5f / 512.0f },
      { "sample_lin_02",  2u, 1, 127.5f / 512.0f,      300.5f / 512.0f },
      { "load_in",        3u, 0, 128.0f,               128.0f },
      { "load_null",      3u, 0, 64.0f,                64.0f },
   };
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res_tiled = NULL, *res_nontiled = NULL, *up_tile = NULL, *up_full = NULL;
   ID3D12Heap *heap = NULL;
   D12P_TILE_CS cs;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp_tile, fp_full;
   UINT64 total_tile = 0ull, total_full = 0ull;
   UINT32 words[60];
   int want_tiled[6];
   unsigned conservative = 0u;
   D12P_CMD_RUN exec;
   const char *stage = "setup";
   HRESULT setup_hr = E_FAIL, rt_hr = E_FAIL, rnt_hr = E_FAIL, heap_hr = E_FAIL, up1_hr = E_FAIL, up2_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_feedback", "setup");
   memset(&cs, 0, sizeof(cs));
   memset(&fp_tile, 0, sizeof(fp_tile));
   memset(&fp_full, 0, sizeof(fp_full));
   memset(words, 0, sizeof(words));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   for (unsigned c = 0u; c < 4u; c++)
      want_tiled[c] = d12p_tile_calc_footprint_mapped(cases[c].cx, cases[c].cy, cases[c].is_linear);
   want_tiled[4] = ((int)cases[4].cx / (int)D12P_TILE_STD_W == 1 && (int)cases[4].cy / (int)D12P_TILE_STD_H == 1)
                      ? 1
                      : 0;
   want_tiled[5] = ((int)cases[5].cx / (int)D12P_TILE_STD_W == 1 && (int)cases[5].cy / (int)D12P_TILE_STD_H == 1)
                      ? 1
                      : 0;

   /* 视图堆 3 槽位：0=平铺纹理 SRV, 1=非平铺纹理 SRV, 2=输出 UAV；采样器堆 2 槽位：0=点, 1=线性 */
   setup_hr = d12p_tile_cs_init(dev, "tile_feedback_cs", 240ull, 3u, 2u, 0, &cs, &stage);
   if (SUCCEEDED(setup_hr)) {
      d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM);
      stage = "reserved";
      rt_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                  &IID_ID3D12Resource, (void **)&res_tiled);
      if (SUCCEEDED(rt_hr) && res_tiled == NULL)
         rt_hr = E_FAIL;
   }
   if (SUCCEEDED(rt_hr)) {
      stage = "committed";
      rnt_hr = d12p_tex_committed(dev, &tdesc, &res_nontiled);
      if (SUCCEEDED(rnt_hr) && res_nontiled == NULL)
         rnt_hr = E_FAIL;
   }
   if (SUCCEEDED(rnt_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      stage = "upload";
      up1_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_STD_W, D12P_TILE_STD_H, d12p_tile_pixel_pat, 0u,
                                           D12P_TILE_STD_W, D12P_TILE_STD_H, &up_tile, &fp_tile, &total_tile);
      if (SUCCEEDED(up1_hr))
         up2_hr = d12p_tile_create_tex_upload(dev, D12P_TILE_TEX_W, D12P_TILE_TEX_H, NULL, 0xff4488ccu, 0u, 0u,
                                              &up_full, &fp_full, &total_full);
   }

   if (FAILED(setup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)setup_hr);
   } else if (FAILED(rt_hr) || FAILED(rnt_hr) || FAILED(heap_hr) || FAILED(up1_hr) || FAILED(up2_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s rt_hr=0x%08lx rnt_hr=0x%08lx heap_hr=0x%08lx up1_hr=0x%08lx up2_hr=0x%08lx",
               stage, (unsigned long)rt_hr, (unsigned long)rnt_hr, (unsigned long)heap_hr, (unsigned long)up1_hr,
               (unsigned long)up2_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 1u, 1u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { 1u, TRUE, 1u, 1u, 1u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, rcnt = 1u;
      ID3D12GraphicsCommandList *cl = cs.pass.list;
      ID3D12DescriptorHeap *heaps[2] = { cs.vheap, cs.sheap };
      D3D12_TEXTURE_COPY_LOCATION dst, src;
      D3D12_BOX box_tile;

      d12p_tile_wd_mark(idx, "tier2_feedback", "dispatch");
      /* 平铺纹理只映射块 (1, 1) */
      cs.pass.queue->lpVtbl->UpdateTileMappings(cs.pass.queue, res_tiled, 1u, &coord, &size, heap, 1u, &rf, &hstart,
                                                &rcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_srv_tex2d(dev, res_tiled, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, d12p_bind_slot(cs.vcpu, 0u, cs.vinc));
      d12p_tile_srv_tex2d(dev, res_nontiled, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, d12p_bind_slot(cs.vcpu, 1u, cs.vinc));
      d12p_tile_make_sampler(dev, D3D12_FILTER_MIN_MAG_MIP_POINT, d12p_bind_slot(cs.scpu, 0u, cs.sinc));
      d12p_tile_make_sampler(dev, D3D12_FILTER_MIN_MAG_MIP_LINEAR, d12p_bind_slot(cs.scpu, 1u, cs.sinc));

      d12p_compute_transition(cl, res_tiled, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = res_tiled;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = up_tile;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp_tile;
      box_tile.left = 0u;
      box_tile.top = 0u;
      box_tile.front = 0u;
      box_tile.right = D12P_TILE_STD_W;
      box_tile.bottom = D12P_TILE_STD_H;
      box_tile.back = 1u;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, D12P_TILE_STD_W, D12P_TILE_STD_H, 0u, &src, &box_tile);
      d12p_compute_transition(cl, res_tiled, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

      d12p_compute_transition(cl, res_nontiled, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      dst.pResource = res_nontiled;
      src.pResource = up_full;
      src.PlacedFootprint = fp_full;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, res_nontiled, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

      d12p_compute_transition(cl, cs.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs.rs);
      cl->lpVtbl->SetPipelineState(cl, cs.pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2u, heaps);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, d12p_compute_gpu_slot(cs.vgpu, 2u, cs.vinc));

      for (unsigned tex_kind = 0u; tex_kind < 2u; tex_kind++) {
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, d12p_compute_gpu_slot(cs.vgpu, tex_kind, cs.vinc));
         for (unsigned c = 0u; c < 6u; c++) {
            D12P_TILE_FB_CONSTS cdata;

            cl->lpVtbl->SetComputeRootDescriptorTable(
               cl, 2u, d12p_compute_gpu_slot(cs.sgpu, cases[c].is_linear ? 1u : 0u, cs.sinc));
            cdata.mode = cases[c].mode;
            cdata.out_off = (tex_kind * 6u + c) * 20u;
            cdata.coord_x = cases[c].cx;
            cdata.coord_y = cases[c].cy;
            cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3u, 4u, &cdata, 0u);
            cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
         }
      }

      if (!d12p_tile_cs_exec_read(idx, "tier2_feedback", dev, &cs, words, 60ull, &close_hr, &exec, &read_hr,
                                  why, sizeof(why))) {
         ok = 0;
      } else {
         for (unsigned c = 0u; c < 6u; c++) {
            const UINT32 got = words[c * 5u + 4u];
            const UINT32 want = (UINT32)want_tiled[c];

            if (want == 0u && got != 0u) {
               if (ok) {
                  ok = 0;
                  snprintf(why, sizeof(why), "tiled case=%s got=1 want=0", cases[c].label);
               }
            } else if (want == 1u && got == 0u) {
               conservative++;
            }
         }
         for (unsigned c = 0u; c < 6u; c++) {
            const UINT32 got = words[(6u + c) * 5u + 4u];

            if (got != 1u && ok) {
               ok = 0;
               snprintf(why, sizeof(why), "nontiled case=%s got=%lu want=1", cases[c].label, (unsigned long)got);
            }
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_feedback setup_hr=0x%08lx rt_hr=0x%08lx rnt_hr=0x%08lx close_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx tiled=%u,%u,%u,%u,%u,%u want=%d,%d,%d,%d,%d,%d nontiled=%u,%u,%u,%u,%u,%u "
          "conservative=%u removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)setup_hr, (unsigned long)rt_hr, (unsigned long)rnt_hr,
          (unsigned long)close_hr, (unsigned long)exec.wait, (unsigned long)read_hr, (unsigned)words[4],
          (unsigned)words[9], (unsigned)words[14], (unsigned)words[19], (unsigned)words[24], (unsigned)words[29],
          want_tiled[0], want_tiled[1], want_tiled[2], want_tiled[3], want_tiled[4], want_tiled[5],
          (unsigned)words[34], (unsigned)words[39], (unsigned)words[44], (unsigned)words[49], (unsigned)words[54],
          (unsigned)words[59], conservative, (unsigned long)removed);

   if (ok && conservative > 0u) {
      printf("TEST %-12s PASS conservative=1 count=%u\n", "tier2_feedback", conservative);
      g_pass++;
      g_test_reported = 1;
   } else {
      d12p_test("tier2_feedback", ok, why);
   }
   d12p_tile_cs_destroy(&cs);
   if (up_full != NULL)      up_full->lpVtbl->Release(up_full);
   if (up_tile != NULL)      up_tile->lpVtbl->Release(up_tile);
   if (heap != NULL)         heap->lpVtbl->Release(heap);
   if (res_nontiled != NULL) res_nontiled->lpVtbl->Release(res_nontiled);
   if (res_tiled != NULL)    res_tiled->lpVtbl->Release(res_tiled);
}

/* ---- 16. tier2_minlod ---------------------------------------------------- */

static void
d12p_tile_tier2_minlod(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 want[3] = { 0x10u, 0x20u, 0x30u };
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *res = NULL, *upload = NULL;
   ID3D12Heap *heap = NULL;
   D12P_TILE_CS cs;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_TILE_TEX_MIPS];
   UINT rows[D12P_TILE_TEX_MIPS];
   UINT64 total = 0ull;
   UINT32 words[3] = { 0u, 0u, 0u };
   D12P_CMD_RUN exec;
   const char *stage = "setup";
   HRESULT setup_hr = E_FAIL, res_hr = E_FAIL, heap_hr = E_FAIL, up_hr = E_FAIL;
   HRESULT close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_minlod", "setup");
   memset(&cs, 0, sizeof(cs));
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   setup_hr = d12p_tile_cs_init(dev, "tile_minlod_cs", 12ull, 2u, 1u, 0, &cs, &stage);
   if (SUCCEEDED(setup_hr)) {
      d12p_tile_tex2d_desc(&tdesc, D12P_TILE_TEX_W, D12P_TILE_TEX_H, D12P_TILE_TEX_MIPS,
                           DXGI_FORMAT_R8G8B8A8_UNORM);
      stage = "reserved";
      res_hr = dev->lpVtbl->CreateReservedResource(dev, &tdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(res_hr) && res == NULL)
         res_hr = E_FAIL;
   }
   if (SUCCEEDED(res_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_heap(dev, (UINT64)D12P_TILE_RW_TOTAL_TILES * D12P_TILE_BYTES,
                              D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);
   }
   if (SUCCEEDED(heap_hr)) {
      D3D12_RANGE none = { 0, 0 };
      unsigned char *p = NULL;

      stage = "upload";
      dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0u, D12P_TILE_TEX_MIPS, 0ull, fp, rows, NULL, &total);
      up_hr = total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, &upload)
                           : E_FAIL;
      if (SUCCEEDED(up_hr) && upload != NULL) {
         up_hr = upload->lpVtbl->Map(upload, 0u, &none, (void **)&p);
         if (SUCCEEDED(up_hr) && p != NULL) {
            memset(p, 0, (size_t)total);
            for (unsigned m = 0u; m < D12P_TILE_TEX_MIPS; m++) {
               const UINT32 val = want[m] * 0x01010101u;

               for (UINT y = 0u; y < fp[m].Footprint.Height; y++) {
                  UINT32 *row = (UINT32 *)(p + (SIZE_T)fp[m].Offset + (SIZE_T)y * fp[m].Footprint.RowPitch);

                  for (UINT x = 0u; x < fp[m].Footprint.Width; x++)
                     row[x] = val;
               }
            }
            upload->lpVtbl->Unmap(upload, 0u, NULL);
         } else {
            up_hr = FAILED(up_hr) ? up_hr : E_FAIL;
         }
      }
   }

   if (FAILED(setup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)setup_hr);
   } else if (FAILED(res_hr) || FAILED(heap_hr) || FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s res_hr=0x%08lx heap_hr=0x%08lx up_hr=0x%08lx", stage,
               (unsigned long)res_hr, (unsigned long)heap_hr, (unsigned long)up_hr);
   }

   if (ok) {
      const D3D12_TILED_RESOURCE_COORDINATE coord = { 0u, 0u, 0u, 0u };
      const D3D12_TILE_REGION_SIZE size = { D12P_TILE_RW_TOTAL_TILES, FALSE, 0u, 0u, 0u };
      const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE;
      const UINT hstart = 0u, rcnt = D12P_TILE_RW_TOTAL_TILES;
      ID3D12GraphicsCommandList *cl = cs.pass.list;
      ID3D12DescriptorHeap *heaps[2] = { cs.vheap, cs.sheap };

      d12p_tile_wd_mark(idx, "tier2_minlod", "dispatch");
      /* 512×512 RGBA8 的前 3 级均为标准块（16+4+1=21 块），全部连续映射到堆 */
      cs.pass.queue->lpVtbl->UpdateTileMappings(cs.pass.queue, res, 1u, &coord, &size, heap, 1u, &rf, &hstart,
                                                &rcnt, D3D12_TILE_MAPPING_FLAG_NONE);
      d12p_tile_srv_tex2d(dev, res, DXGI_FORMAT_R8G8B8A8_UNORM, D12P_TILE_TEX_MIPS,
                          d12p_bind_slot(cs.vcpu, 0u, cs.vinc));
      d12p_tile_make_sampler(dev, D3D12_FILTER_MIN_MAG_MIP_POINT, d12p_bind_slot(cs.scpu, 0u, cs.sinc));

      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned m = 0u; m < D12P_TILE_TEX_MIPS; m++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = res;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = m;
         memset(&src, 0, sizeof(src));
         src.pResource = upload;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[m];
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      }
      d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      d12p_compute_transition(cl, cs.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs.rs);
      cl->lpVtbl->SetPipelineState(cl, cs.pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2u, heaps);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, d12p_compute_gpu_slot(cs.vgpu, 0u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, d12p_compute_gpu_slot(cs.vgpu, 1u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 2u, d12p_compute_gpu_slot(cs.sgpu, 0u, cs.sinc));

      for (unsigned m = 0u; m < 3u; m++) {
         struct {
            float clamp_val;
            UINT32 out_off;
            float ddx_x;
            float ddy_y;
         } cdata;

         cdata.clamp_val = (float)m;
         cdata.out_off = m * 4u;
         cdata.ddx_x = 1.0f / (float)D12P_TILE_TEX_W;
         cdata.ddy_y = 1.0f / (float)D12P_TILE_TEX_H;
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3u, 4u, &cdata, 0u);
         cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      }

      if (!d12p_tile_cs_exec_read(idx, "tier2_minlod", dev, &cs, words, 3ull, &close_hr, &exec, &read_hr, why,
                                  sizeof(why))) {
         ok = 0;
      } else {
         for (unsigned m = 0u; m < 3u; m++) {
            if (words[m] != want[m]) {
               ok = 0;
               snprintf(why, sizeof(why), "clamp=%u got=0x%02lx want=0x%02lx", m, (unsigned long)words[m],
                        (unsigned long)want[m]);
               break;
            }
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_minlod setup_hr=0x%08lx res_hr=0x%08lx close_hr=0x%08lx wait=%lu read_hr=0x%08lx "
          "got=0x%02lx,0x%02lx,0x%02lx want=0x%02lx,0x%02lx,0x%02lx removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)setup_hr, (unsigned long)res_hr, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, (unsigned long)words[0], (unsigned long)words[1],
          (unsigned long)words[2], (unsigned long)want[0], (unsigned long)want[1], (unsigned long)want[2],
          (unsigned long)removed);

   d12p_test("tier2_minlod", ok, why);
   d12p_tile_cs_destroy(&cs);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (heap != NULL)   heap->lpVtbl->Release(heap);
   if (res != NULL)    res->lpVtbl->Release(res);
}

/* ---- 17. tier2_minmax ---------------------------------------------------- */

static void
d12p_tile_tier2_minmax(unsigned idx, ID3D12Device *dev)
{
   static const float texels[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
   D3D12_RESOURCE_DESC tdesc;
   ID3D12Resource *tex = NULL, *upload = NULL;
   D12P_TILE_CS cs;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows = 0u;
   UINT64 total = 0ull;
   UINT32 words[2] = { 0u, 0u };
   D12P_CMD_RUN exec;
   const char *stage = "setup";
   HRESULT setup_hr = E_FAIL, tex_hr = E_FAIL, up_hr = E_FAIL, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_minmax", "setup");
   memset(&cs, 0, sizeof(cs));
   memset(&fp, 0, sizeof(fp));
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;

   setup_hr = d12p_tile_cs_init(dev, "tile_minmax_cs", 8ull, 2u, 0u, 1, &cs, &stage);
   if (SUCCEEDED(setup_hr)) {
      d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 2u, 2u, 1u, 1u, DXGI_FORMAT_R32_FLOAT, 1u,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      tex_hr = d12p_tex_committed(dev, &tdesc, &tex);
      if (SUCCEEDED(tex_hr) && tex == NULL)
         tex_hr = E_FAIL;
   }
   if (SUCCEEDED(tex_hr)) {
      D3D12_RANGE none = { 0, 0 };
      unsigned char *p = NULL;

      stage = "upload";
      dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0u, 1u, 0ull, &fp, &rows, NULL, &total);
      up_hr = total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, &upload)
                           : E_FAIL;
      if (SUCCEEDED(up_hr) && upload != NULL) {
         up_hr = upload->lpVtbl->Map(upload, 0u, &none, (void **)&p);
         if (SUCCEEDED(up_hr) && p != NULL) {
            memset(p, 0, (size_t)total);
            for (unsigned y = 0u; y < 2u; y++) {
               float *row = (float *)(p + (SIZE_T)fp.Offset + (SIZE_T)y * fp.Footprint.RowPitch);

               row[0] = texels[y * 2u + 0u];
               row[1] = texels[y * 2u + 1u];
            }
            upload->lpVtbl->Unmap(upload, 0u, NULL);
         } else {
            up_hr = FAILED(up_hr) ? up_hr : E_FAIL;
         }
      }
   }

   if (FAILED(setup_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)setup_hr);
   } else if (FAILED(tex_hr) || FAILED(up_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s tex_hr=0x%08lx up_hr=0x%08lx", stage, (unsigned long)tex_hr,
               (unsigned long)up_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = cs.pass.list;
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      d12p_tile_wd_mark(idx, "tier2_minmax", "dispatch");
      d12p_tile_srv_tex2d(dev, tex, DXGI_FORMAT_R32_FLOAT, 1u, d12p_bind_slot(cs.vcpu, 0u, cs.vinc));

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      memset(&dst, 0, sizeof(dst));
      dst.pResource = tex;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      dst.SubresourceIndex = 0u;
      memset(&src, 0, sizeof(src));
      src.pResource = upload;
      src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      src.PlacedFootprint = fp;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0u, 0u, 0u, &src, NULL);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      d12p_compute_transition(cl, cs.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

      cl->lpVtbl->SetComputeRootSignature(cl, cs.rs);
      cl->lpVtbl->SetPipelineState(cl, cs.pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1u, &cs.vheap);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0u, d12p_compute_gpu_slot(cs.vgpu, 0u, cs.vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1u, d12p_compute_gpu_slot(cs.vgpu, 1u, cs.vinc));
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);

      if (!d12p_tile_cs_exec_read(idx, "tier2_minmax", dev, &cs, words, 2ull, &close_hr, &exec, &read_hr, why,
                                  sizeof(why))) {
         ok = 0;
      } else {
         const float got_min = d12p_tile_f32(words[0]);
         const float got_max = d12p_tile_f32(words[1]);

         if (got_min != 1.0f) {
            ok = 0;
            snprintf(why, sizeof(why), "min got=%g want=1", (double)got_min);
         } else if (got_max != 4.0f) {
            ok = 0;
            snprintf(why, sizeof(why), "max got=%g want=4", (double)got_max);
         }
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_minmax setup_hr=0x%08lx tex_hr=0x%08lx close_hr=0x%08lx wait=%lu read_hr=0x%08lx "
          "min=%g max=%g want=1,4 removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)setup_hr, (unsigned long)tex_hr, (unsigned long)close_hr,
          (unsigned long)exec.wait, (unsigned long)read_hr, (double)d12p_tile_f32(words[0]),
          (double)d12p_tile_f32(words[1]), (unsigned long)removed);

   d12p_test("tier2_minmax", ok, why);
   d12p_tile_cs_destroy(&cs);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (tex != NULL)    tex->lpVtbl->Release(tex);
}

/* ---- 18. tier2_copy_dst_null --------------------------------------------- */

/* 保留缓冲 R3 两块：块 0 映到堆、块 1 为 NULL；资源不带 ALLOW_UNORDERED_ACCESS。一次
 * CopyBufferRegion 写满整个 128 KiB，再把块 1 拷出读回。D3D11.3 功能规范 5.9.2.6
 * （D3D11_3_FunctionalSpec.htm）："Reading from unmapped tiles produces 0 and writes to unmapped
 * tiles are dropped."，层级 2 读 NULL 块为 0，所以回读应全为 0。拷贝的目的不要求可写标志，
 * 本项核对驱动在这一路径上也丢弃了写到 NULL 块的数据。 */
static void
d12p_tile_tier2_copy_dst_null(unsigned idx, ID3D12Device *dev)
{
   const D3D12_TILED_RESOURCE_COORDINATE c0 = { 0u, 0u, 0u, 0u };
   const D3D12_TILE_REGION_SIZE two = { 2u, FALSE, 0u, 0u, 0u };
   const D3D12_TILE_RANGE_FLAGS rf[2] = { D3D12_TILE_RANGE_FLAG_NONE, D3D12_TILE_RANGE_FLAG_NULL };
   const UINT hstart[2] = { 0u, 0u }, rcnt[2] = { 1u, 1u };
   D3D12_RESOURCE_DESC rdesc;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN exec1, exec2;
   ID3D12Resource *res = NULL, *upload = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   HRESULT hr, close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, removed;
   const char *stage = "pass";
   char why[192] = "", rbs[48] = "not_run";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tier2_copy_dst_null", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;
   d12p_buffer_desc(&rdesc, D12P_TILE_Q_RES_BYTES, D3D12_RESOURCE_FLAG_NONE);

   hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr)) {
      stage = "reserved";
      hr = dev->lpVtbl->CreateReservedResource(dev, &rdesc, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                               (void **)&res);
      if (SUCCEEDED(hr) && res == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "heap";
      hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, &heap);
      if (SUCCEEDED(hr) && heap == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "upload";
      hr = d12p_tile_create_buf_filled(dev, D12P_TILE_Q_RES_BYTES, 0xc3u, NULL, 0u, 0u, &upload);
   }
   if (SUCCEEDED(hr)) {
      stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
      if (SUCCEEDED(hr) && rb == NULL)
         hr = E_FAIL;
   }
   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }

   /* 第一次执行：块 0 → 堆、块 1 → NULL，把 0xC3 图样拷满整个 R3 */
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_tile_wd_mark(idx, "tier2_copy_dst_null", "map_and_copy");
      pass.queue->lpVtbl->UpdateTileMappings(pass.queue, res, 1u, &c0, &two, heap, 2u, rf, hstart, rcnt,
                                             D3D12_TILE_MAPPING_FLAG_NONE);
      cl->lpVtbl->CopyBufferRegion(cl, res, 0ull, upload, 0ull, D12P_TILE_Q_RES_BYTES);
      close1_hr = cl->lpVtbl->Close(cl);
      if (FAILED(close1_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close1_hr=0x%08lx", (unsigned long)close1_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec1);
         if (exec1.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec1", &exec1);
         }
      }
   }

   /* 第二次执行：把 NULL 块 1 拷到回读缓冲 */
   if (ok) {
      d12p_tile_wd_mark(idx, "tier2_copy_dst_null", "readback");
      reset_hr = d12p_tile_reset_pass(&pass, &stage);
      if (FAILED(reset_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)reset_hr);
      } else {
         pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0ull, res, D12P_TILE_BYTES, D12P_TILE_BYTES);
         close2_hr = pass.list->lpVtbl->Close(pass.list);
         if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "close2_hr=0x%08lx", (unsigned long)close2_hr);
         } else {
            d12p_cmd_execute_wait(dev, pass.queue, pass.list, &exec2);
            if (exec2.wait != WAIT_OBJECT_0) {
               ok = 0;
               d12p_cmd_stage_why(why, sizeof(why), "exec2", &exec2);
            }
         }
      }
   }
   if (ok && !d12p_tile_check_dwords(rb, D12P_TILE_BYTES, 0u, rbs, sizeof(rbs))) {
      ok = 0;
      snprintf(why, sizeof(why), "null_tile=%s want=0x00000000", rbs);
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tier2_copy_dst_null close1_hr=0x%08lx wait1=%lu reset_hr=0x%08lx close2_hr=0x%08lx "
          "wait2=%lu null_tile=%s removed=0x%08lx\n",
          D12P_TILE_TAG, idx, (unsigned long)close1_hr, (unsigned long)exec1.wait, (unsigned long)reset_hr,
          (unsigned long)close2_hr, (unsigned long)exec2.wait, rbs, (unsigned long)removed);

   d12p_test("tier2_copy_dst_null", ok, why);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* ---- 16. tile_reserved_write_immediate ------------------------------------- */

/* 立即写入与流输出两项共用的保留缓冲：两块（128 KiB），块 0 映到一块 64 KiB 的堆、
 * 块 1 为 NULL；资源不带 ALLOW_UNORDERED_ACCESS，写入口不要求可写标志。 */
#define D12P_TILE_WBI_OFFSET 0x40ull
#define D12P_TILE_WBI_VALUE0 0x12345678u
#define D12P_TILE_WBI_VALUE1 0x9ABCDEF0u

/* 建保留缓冲 R（两块）与一块 64 KiB 的堆，在 queue 上把块 0 映到堆的块 0、块 1 映为
 * NULL。返回第一个失败的调用，*stage 写出失败的一步。 */
static HRESULT
d12p_tile_two_tile_reserved(ID3D12Device *dev, ID3D12CommandQueue *queue, ID3D12Resource **out_res,
                            ID3D12Heap **out_heap, const char **stage)
{
   const D3D12_TILED_RESOURCE_COORDINATE c0 = { 0u, 0u, 0u, 0u };
   const D3D12_TILE_REGION_SIZE two = { 2u, FALSE, 0u, 0u, 0u };
   const D3D12_TILE_RANGE_FLAGS rf[2] = { D3D12_TILE_RANGE_FLAG_NONE, D3D12_TILE_RANGE_FLAG_NULL };
   const UINT hstart[2] = { 0u, 0u }, rcnt[2] = { 1u, 1u };
   D3D12_RESOURCE_DESC rdesc;
   HRESULT hr;

   *out_res = NULL;
   *out_heap = NULL;
   d12p_buffer_desc(&rdesc, D12P_TILE_Q_RES_BYTES, D3D12_RESOURCE_FLAG_NONE);
   *stage = "reserved";
   hr = dev->lpVtbl->CreateReservedResource(dev, &rdesc, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                            (void **)out_res);
   if (SUCCEEDED(hr) && *out_res == NULL)
      hr = E_FAIL;
   if (FAILED(hr))
      return hr;
   *stage = "heap";
   hr = d12p_tex_heap(dev, D12P_TILE_BYTES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS, out_heap);
   if (SUCCEEDED(hr) && *out_heap == NULL)
      hr = E_FAIL;
   if (FAILED(hr))
      return hr;
   queue->lpVtbl->UpdateTileMappings(queue, *out_res, 1u, &c0, &two, *out_heap, 2u, rf, hstart, rcnt,
                                     D3D12_TILE_MAPPING_FLAG_NONE);
   return S_OK;
}

/* WriteBufferImmediate 的目的是 GPU 虚拟地址（D3D12_WRITEBUFFERIMMEDIATE_PARAMETER 的
 * Dest），保留缓冲的地址取自 GetGPUVirtualAddress。第一次执行在块 0 与块 1 的偏移 0x40
 * 各写一个值（0x12345678、0x9ABCDEF0），第二次执行把两处各 4 字节拷进回读缓冲。块 0 判
 * 读回 0x12345678；块 1 是 NULL 块：层级 2 规定"Writes to NULL-mapped tiles are
 * discarded"、读 NULL 块为 0（D3D12_TILED_RESOURCES_TIER 的层级 2 一条），因此层级 2 判
 * 读回 0；层级 1 下 NULL 块的读写未定义，只记读数。两次执行分开，是因为写到 NULL 块的值
 * 落在零页上，驱动在这一批交出之后才把零页清回 0。
 *
 * 软件适配器（WARP，Microsoft Basic Render Driver）上只写块 0：本机实测 WARP 在
 * WriteBufferImmediate 写 NULL 块时进程访问违例（退出码 0xC0000005），同一 NULL 块经
 * CopyBufferRegion 写入则正常（tier2_copy_dst_null）。WARP 上块 1 的读数不判，行里写
 * null_tile_write=0。 */
static void
d12p_tile_reserved_write_immediate(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN exec1, exec2;
   ID3D12GraphicsCommandList2 *cl2 = NULL;
   ID3D12Resource *res = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   D3D12_WRITEBUFFERIMMEDIATE_PARAMETER params[2];
   D3D12_WRITEBUFFERIMMEDIATE_MODE modes[2] = { D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT,
                                                 D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT };
   D3D12_GPU_VIRTUAL_ADDRESS va = 0ull;
   HRESULT hr, close1_hr = E_FAIL, reset_hr = S_OK, close2_hr = E_FAIL, read_hr = E_FAIL, removed;
   const char *stage = "pass";
   const UINT tier = d12p_tile_query_tier(dev, NULL);
   const int null_write = !g_ad[idx - 1u].software;
   const int judge_null = null_write && tier >= 2u;
   UINT32 got[2] = { 0u, 0u };
   char why[192] = "";
   int ok = 1;

   d12p_tile_wd_mark(idx, "tile_reserved_write_immediate", "setup");
   memset(&pass, 0, sizeof(pass));
   memset(&exec1, 0, sizeof(exec1));
   memset(&exec2, 0, sizeof(exec2));
   exec1.wait = WAIT_FAILED;
   exec2.wait = WAIT_FAILED;

   hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(hr)) {
      /* WriteBufferImmediate 只在 ID3D12GraphicsCommandList2 上 */
      stage = "list2";
      hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList2, (void **)&cl2);
      if (SUCCEEDED(hr) && cl2 == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr))
      hr = d12p_tile_two_tile_reserved(dev, pass.queue, &res, &heap, &stage);
   if (SUCCEEDED(hr)) {
      stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8u, D3D12_RESOURCE_FLAG_NONE, &rb);
      if (SUCCEEDED(hr) && rb == NULL)
         hr = E_FAIL;
   }
   if (FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }

   /* 第一次执行：R 转到 COPY_DEST（立即写入的目的要求这一状态），两块各写一个值 */
   if (ok) {
      d12p_tile_wd_mark(idx, "tile_reserved_write_immediate", "write");
      va = res->lpVtbl->GetGPUVirtualAddress(res);
      params[0].Dest = va + D12P_TILE_WBI_OFFSET;
      params[0].Value = D12P_TILE_WBI_VALUE0;
      params[1].Dest = va + D12P_TILE_BYTES + D12P_TILE_WBI_OFFSET;
      params[1].Value = D12P_TILE_WBI_VALUE1;
      d12p_compute_transition(pass.list, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl2->lpVtbl->WriteBufferImmediate(cl2, null_write ? 2u : 1u, params, modes);
      d12p_compute_transition(pass.list, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      close1_hr = pass.list->lpVtbl->Close(pass.list);
      if (FAILED(close1_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "close1_hr=0x%08lx", (unsigned long)close1_hr);
      } else {
         d12p_cmd_execute_wait(dev, pass.queue, pass.list, &exec1);
         if (exec1.wait != WAIT_OBJECT_0) {
            ok = 0;
            d12p_cmd_stage_why(why, sizeof(why), "exec1", &exec1);
         }
      }
   }

   /* 第二次执行：两处各 4 字节拷进回读缓冲 */
   if (ok) {
      d12p_tile_wd_mark(idx, "tile_reserved_write_immediate", "readback");
      reset_hr = d12p_tile_reset_pass(&pass, &stage);
      if (FAILED(reset_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)reset_hr);
      } else {
         d12p_compute_transition(pass.list, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
         pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0ull, res, D12P_TILE_WBI_OFFSET, 4ull);
         pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 4ull, res, D12P_TILE_BYTES + D12P_TILE_WBI_OFFSET,
                                             4ull);
         close2_hr = pass.list->lpVtbl->Close(pass.list);
         if (FAILED(close2_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "close2_hr=0x%08lx", (unsigned long)close2_hr);
         } else {
            d12p_cmd_execute_wait(dev, pass.queue, pass.list, &exec2);
            if (exec2.wait != WAIT_OBJECT_0) {
               ok = 0;
               d12p_cmd_stage_why(why, sizeof(why), "exec2", &exec2);
            }
         }
      }
   }
   if (ok) {
      D3D12_RANGE all = { 0, 8u };
      D3D12_RANGE none = { 0, 0 };
      const UINT32 *p = NULL;

      read_hr = rb->lpVtbl->Map(rb, 0u, &all, (void **)&p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         got[0] = p[0];
         got[1] = p[1];
         rb->lpVtbl->Unmap(rb, 0u, &none);
      } else {
         ok = 0;
         snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)(FAILED(read_hr) ? read_hr : E_FAIL));
      }
   }
   if (ok && got[0] != D12P_TILE_WBI_VALUE0) {
      ok = 0;
      snprintf(why, sizeof(why), "tile0=0x%08lx want=0x%08lx", (unsigned long)got[0],
               (unsigned long)D12P_TILE_WBI_VALUE0);
   }
   if (ok && judge_null && got[1] != 0u) {
      ok = 0;
      snprintf(why, sizeof(why), "null_tile=0x%08lx want=0x00000000 tier=%u", (unsigned long)got[1], tier);
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   printf("%s a%u test=tile_reserved_write_immediate tier=%u va=0x%016llx null_tile_write=%d close1_hr=0x%08lx "
          "wait1=%lu reset_hr=0x%08lx close2_hr=0x%08lx wait2=%lu read_hr=0x%08lx tile0=0x%08lx "
          "null_tile=0x%08lx%s removed=0x%08lx\n",
          D12P_TILE_TAG, idx, tier, (unsigned long long)va, null_write, (unsigned long)close1_hr,
          (unsigned long)exec1.wait, (unsigned long)reset_hr, (unsigned long)close2_hr, (unsigned long)exec2.wait,
          (unsigned long)read_hr, (unsigned long)got[0], (unsigned long)got[1], judge_null ? "" : "(not_judged)",
          (unsigned long)removed);

   d12p_test("tile_reserved_write_immediate", ok, why);
   if (cl2 != NULL)
      cl2->lpVtbl->Release(cl2);
   d12p_draw_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* ---- 17. tile_reserved_so --------------------------------------------------- */

/* 捕获窗口 64 字节放在 R 的偏移 0，填充大小放在偏移 0x100，都在映到堆的块 0 里 */
#define D12P_TILE_SO_WINDOW 64u
#define D12P_TILE_SO_FILLED_OFFSET 0x100u

/* 保留缓冲作流输出目标：D3D12_STREAM_OUTPUT_BUFFER_VIEW 的 BufferLocation 与
 * BufferFilledSizeLocation 都是 GPU 虚拟地址，这里都取 R 的地址加偏移。着色器与流输出
 * 声明沿用 -gts 组 gts_so_vs 一项（d3d12probe_gts.h：{SV_Position 的 xy}、{一个间隔}、
 * {TEXCOORD0 的 yzw}，步长 24），拓扑换成点、画一个点：写出顶点 0 的 24 字节
 * （d12p_gts_so_vertex_words），填充大小 24。录制前经上传缓冲把窗口填成 0xCDCDCDCD、
 * 填充大小写 0；画完把窗口与填充大小拷进回读缓冲逐双字比对：窗口第 0～5 个双字是顶点 0，
 * 其余保持 0xCDCDCDCD。 */
static void
d12p_tile_reserved_so(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_SO_DECLARATION_ENTRY decl[3] = {
      /* Stream、SemanticName、SemanticIndex、StartComponent、ComponentCount、OutputSlot */
      { 0, "SV_Position", 0, 0, 2, 0 },
      { 0, NULL, 0, 0, 1, 0 },
      { 0, "TEXCOORD", 0, 1, 3, 0 },
   };
   static const UINT strides[1] = { 24 };
   const D3D12_STREAM_OUTPUT_DESC sod = { decl, 3, strides, 1, 0 };
   const unsigned words = D12P_TILE_SO_WINDOW / 4u;
   D12P_GTS_ITEM it;
   D12P_CMD_RUN run;
   D3D12_STREAM_OUTPUT_BUFFER_VIEW views[4];
   ID3D12GraphicsCommandList *cl;
   ID3D12Resource *res = NULL, *up = NULL, *rb = NULL;
   ID3D12Heap *heap = NULL;
   D3D12_GPU_VIRTUAL_ADDRESS va = 0ull;
   HRESULT hr, close_hr = E_FAIL, read_hr = E_FAIL;
   const char *stage = "";
   UINT32 want[D12P_TILE_SO_WINDOW / 4u], got[D12P_TILE_SO_WINDOW / 4u];
   unsigned filled = 0u, judged = 0u, mismatch = 0u;
   char why[192] = "", reason[192] = "";
   int ok;

   d12p_tile_wd_mark(idx, "tile_reserved_so", "setup");
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   if (!d12p_gts_item_create(idx, "tile_reserved_so", dev, d12p_gts_find("gts_so_vs"), NULL, NULL, NULL, NULL,
                             D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, D3D12_CULL_MODE_NONE, "pso", NULL, NULL, &sod,
                             &it))
      return;

   hr = d12p_tile_two_tile_reserved(dev, it.pass.queue, &res, &heap, &stage);
   if (SUCCEEDED(hr)) {
      void *p = NULL;
      D3D12_RANGE none = { 0, 0 };

      /* 上传源：窗口 64 字节填 0xCDCDCDCD，其后 4 字节是填充大小的初值 0 */
      stage = "upload";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_TILE_SO_WINDOW + 4u, D3D12_RESOURCE_FLAG_NONE,
                              &up);
      if (SUCCEEDED(hr) && up == NULL)
         hr = E_FAIL;
      if (SUCCEEDED(hr))
         hr = up->lpVtbl->Map(up, 0u, &none, &p);
      if (SUCCEEDED(hr) && p == NULL)
         hr = E_FAIL;
      if (SUCCEEDED(hr)) {
         for (unsigned i = 0; i < words; i++)
            ((UINT32 *)p)[i] = D12P_GTS_SO_FILL;
         ((UINT32 *)p)[words] = 0u;
         up->lpVtbl->Unmap(up, 0u, NULL);
      }
   }
   if (SUCCEEDED(hr)) {
      stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TILE_SO_WINDOW + 4u, D3D12_RESOURCE_FLAG_NONE,
                              &rb);
      if (SUCCEEDED(hr) && rb == NULL)
         hr = E_FAIL;
   }
   printf("%s a%u test=tile_reserved_so stage=setup last_step=%s hr=0x%08lx\n", D12P_TILE_TAG, idx, stage,
          (unsigned long)hr);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      d12p_test("tile_reserved_so", 0, why);
      goto out;
   }

   d12p_gts_so_vertex_words(0u, want);
   for (unsigned i = 6u; i < words; i++)
      want[i] = D12P_GTS_SO_FILL;

   d12p_tile_wd_mark(idx, "tile_reserved_so", "draw");
   va = res->lpVtbl->GetGPUVirtualAddress(res);
   d12p_gts_begin(&it);
   cl = it.pass.list;
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
   cl->lpVtbl->CopyBufferRegion(cl, res, 0ull, up, 0ull, D12P_TILE_SO_WINDOW);
   cl->lpVtbl->CopyBufferRegion(cl, res, D12P_TILE_SO_FILLED_OFFSET, up, D12P_TILE_SO_WINDOW, 4ull);
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_STREAM_OUT);
   memset(views, 0, sizeof(views));
   views[0].BufferLocation = va;
   views[0].SizeInBytes = D12P_TILE_SO_WINDOW;
   views[0].BufferFilledSizeLocation = va + D12P_TILE_SO_FILLED_OFFSET;
   cl->lpVtbl->SOSetTargets(cl, 0, 4, views);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
   cl->lpVtbl->DrawInstanced(cl, 1, 1, 0, 0);
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_STREAM_OUT, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0ull, res, 0ull, D12P_TILE_SO_WINDOW);
   cl->lpVtbl->CopyBufferRegion(cl, rb, D12P_TILE_SO_WINDOW, res, D12P_TILE_SO_FILLED_OFFSET, 4ull);
   close_hr = cl->lpVtbl->Close(cl);
   if (SUCCEEDED(close_hr))
      d12p_cmd_execute_wait(dev, it.pass.queue, cl, &run);
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
      D3D12_RANGE all = { 0, (SIZE_T)D12P_TILE_SO_WINDOW + 4u };
      void *p = NULL;

      read_hr = rb->lpVtbl->Map(rb, 0u, &all, &p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         memcpy(got, p, D12P_TILE_SO_WINDOW);
         filled = *(const UINT32 *)((const unsigned char *)p + D12P_TILE_SO_WINDOW);
         rb->lpVtbl->Unmap(rb, 0u, NULL);
         judged = words;
         mismatch = d12p_gts_so_count(got, want, words, 0, reason, sizeof(reason));
         if (mismatch == 0u && filled != 24u)
            snprintf(reason, sizeof(reason), "filled=%u want=24", filled);
      } else if (SUCCEEDED(read_hr)) {
         read_hr = E_FAIL;
      }
   }
   ok = d12p_gts_so_report(idx, "tile_reserved_so", dev, close_hr, &run, read_hr, judged, mismatch, &filled, 1, 0,
                           0, 0, reason, why, sizeof(why));
   d12p_test("tile_reserved_so", ok, ok ? "" : why);

out:
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_gts_item_destroy(&it);
}

/* ---- 组表与运行器 ---------------------------------------------------------- */

static const D12P_SUBTEST d12p_tile_tests[] = {
   { "tile_caps", d12p_tile_caps_test, NULL },
   { "tile_create_buffer", d12p_tile_create_buffer, NULL },
   { "tile_create_tex_a", d12p_tile_create_tex_a, NULL },
   { "tile_create_tex_c", d12p_tile_create_tex_c, NULL },
   { "tile_create_tex_d", d12p_tile_create_tex_d, NULL },
   { "tile_create_tex_e", d12p_tile_create_tex_e, NULL },
   { "tile_map_rw", d12p_tile_map_rw, NULL },
   { "tile_map_two_heaps", d12p_tile_map_two_heaps, NULL },
   { "tile_copy_mappings", d12p_tile_copy_mappings, NULL },
   { "tile_copytiles_to_buffer", d12p_tile_copytiles_to_buffer, NULL },
   { "tile_copytiles_from_buffer", d12p_tile_copytiles_from_buffer, NULL },
   { "tile_alias_reuse", d12p_tile_alias_reuse, NULL },
   { "tile_heap_first", d12p_tile_heap_first, NULL },
   { "tile_queued_wait", d12p_tile_queued_wait, NULL },
   { "tile_queued_pending", d12p_tile_queued_pending, NULL },
   { "tile_reserved_write_immediate", d12p_tile_reserved_write_immediate, NULL },
   { "tile_reserved_so", d12p_tile_reserved_so, NULL },
   { "tier2_null_read", d12p_tile_tier2_null_read, NULL },
   { "tier2_filter_straddle", d12p_tile_tier2_filter_straddle, NULL },
   { "tier2_feedback", d12p_tile_tier2_feedback, NULL },
   { "tier2_minlod", d12p_tile_tier2_minlod, NULL },
   { "tier2_minmax", d12p_tile_tier2_minmax, NULL },
   { "tier2_copy_dst_null", d12p_tile_tier2_copy_dst_null, NULL },
};

static const D12P_GROUP d12p_tile_group = {
   d12p_tile_tests, (unsigned)(sizeof(d12p_tile_tests) / sizeof(d12p_tile_tests[0])), NULL,
};

/* 运行 -tile 组：每个目标适配器按 11_0 建设备并启动看门狗（缺省 60000 ms，-t 改）。
 * 设备建不成、适配器最高只到核心级或给了 -core 时全部子测试打 SKIP；TiledResourcesTier
 * 为 0 时先运行并打印 tile_caps，其余子测试打 SKIP reason=tier。给 -tier2 时追加层级 2
 * 的六项，tier < 2 时该六项打 SKIP reason=tier。 */
static int
d12p_tile_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   D12P_TILE_WD wd;
   const int wd_ok = d12p_tile_wd_start(&wd);
   const unsigned run_count = g_tier2 ? group->n : D12P_TILE_BASE_COUNT;
   int ran = 0;

   if (!wd_ok) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_TILE_TAG);
      for (unsigned i = 0; i < g_nad; i++) {
         const unsigned idx = i + 1u;

         if (!g_warp && g_ad[i].software)
            continue;
         for (unsigned t = 0; t < run_count; t++)
            d12p_test_skip(group->tests[t].name, idx, "no_watchdog");
      }
      return 0;
   }

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0ull;
      const char *prev = "create";
      HRESULT hr;
      int caps_ok = 0;
      char caps_why[192] = "";
      UINT tier = 0u;

      if (!g_warp && g_ad[i].software)
         continue;
      d12p_tile_wd_mark(idx, "create", "device_11_0");
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;

      if (dev == NULL) {
         D12P_DLLNOTES core_notes;
         D12P_DEVCAPS core_caps;
         ID3D12Device *core_dev = NULL;
         int core_level;

         memset(&core_caps, 0, sizeof(core_caps));
         (void)d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &core_notes,
                             &core_dev, NULL);
         if (core_dev != NULL) {
            d12p_devcaps(core_dev, &core_caps);
            core_dev->lpVtbl->Release(core_dev);
         }
         core_level = d12p_caps_core_only(&core_caps);
         for (unsigned t = 0; t < run_count; t++) {
            if (core_level)
               d12p_test_skip(group->tests[t].name, idx, "core_level");
            else
               d12p_skip_line(group->tests[t].name, idx, (unsigned long)hr);
         }
         continue;
      }

      d12p_devcaps(dev, &ctx.caps);
      d12p_caps_line(idx, &ctx.caps);
      if (d12p_caps_core_only(&ctx.caps)) {
         for (unsigned t = 0; t < run_count; t++)
            d12p_test_skip(group->tests[t].name, idx, "core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }

      /* 先运行并打印 tile_caps；tier 为 0 时其余全部子测试整组 SKIP reason=tier */
      tier = d12p_tile_caps_probe(idx, dev, &caps_ok, caps_why, sizeof(caps_why));
      d12p_test(group->tests[0].name, caps_ok, caps_ok ? "" : caps_why);
      prev = group->tests[0].name;
      if (tier == 0u) {
         for (unsigned t = 1u; t < run_count; t++)
            d12p_test_skip(group->tests[t].name, idx, "tier");
         dev->lpVtbl->Release(dev);
         continue;
      }

      ran = 1;
      for (unsigned t = 1u; t < run_count; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (t >= D12P_TILE_BASE_COUNT && tier < 2u) {
            d12p_test_skip(st->name, idx, "tier");
            continue;
         }
         d12p_tile_wd_mark(idx, st->name, "ensure_device");
         if (!d12p_gfx_ensure_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }

   d12p_tile_wd_stop(&wd);
   return ran;
}

#endif /* D12PROBE_TILE_H */
