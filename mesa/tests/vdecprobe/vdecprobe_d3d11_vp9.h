/*
 * vdecprobe_d3d11_vp9.h：-d3d11dec 组的 VP9 三项（dec_vp9_array、dec_vp9_separate、
 * dec_vp9_counters），以及三项共用的一帧提交。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 三项与 -vp9 组用同一份向量与同一套判据：非压缩头由 vdecprobe_vp9.h 解析，
 * DXVA_PicParams_VP9 与 DXVA_Slice_VPx_Short 由 Vpp9FrameBuild 按标准语义填写，
 * 期望是 vdecprobe_vp9_vectors.h 里每个显示帧的 CRC32；隐藏帧不比输出。
 * 本组只解 profile 0 的两段：三段里的 vp9-conf-10bit-yuv420（profile 2）不在这里逐帧解，
 * 各写一行 INFO；profile 2 经 D3D11 只由 dec_vp9p2_build 建解码器与 P010 输出视图
 * （vdecprobe_d3d11_hevc.h），P010 的逐帧转换由 HEVC Main10 一项核对。
 *
 * 一帧走 ID3D11VideoContext 的标准流程（三类缓冲，没有量化矩阵）：
 * DecoderBeginFrame → GetDecoderBuffer/ReleaseDecoderBuffer 填图像参数、片控制与
 * 码流 → SubmitDecoderBuffers → DecoderEndFrame。输出纹理是 NV12、带
 * D3D11_BIND_DECODER：dec_vp9_array 用一块 10 层的数组（层数 = 表面池上限），
 * 每帧解进它的表面号那一层；dec_vp9_separate 每帧一块单层纹理，层号恒为 0、
 * 与表面号不同。读回用 CopySubresourceRegion 到暂存、Map 后算 CRC32。
 * dec_vp9_counters 前后各读一次 0xE08：Done 的增加量等于提交的帧数。
 *
 * 判据与 SKIP/FAIL 的界线照 vdecprobe_d3d11.h：不带 -anyadapter（对本驱动）时
 * 解码器/纹理/视图建不出来或某一步被拒判 FAIL 并写 hr，解出但与期望不符判 FAIL；
 * 带 -anyadapter 时这两种情况都记 SKIP 并写原因。计数经本组已有的 KMT 设备读，
 * 带 -anyadapter 时不开，该项记 SKIP。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11.h 之后包含，直接用其中的
 * VpD3d11* 辅助函数、VpUnbuilt、VpDecMismatch 与 VpCounters*。不单独编译。
 */
#ifndef VDECPROBE_D3D11_VP9_H
#define VDECPROBE_D3D11_VP9_H

/* dec_vp9_separate 最多为一段的每一帧留一块单层纹理；当前三段最多的 lf-deltas 有 32 帧。 */
#define VPD11VP9_FRAMES_MAX 64u

/* 三项共用的结果：让每一项只有一个 TEST 行，段与帧的读数在 INFO 里。
   Broken 是探针自己的数据不成立（与 GPU 无关），Build 是对象建不出来或某一步被拒
   （Hr 记返回值、Why 记对象），Mismatch 是解出但与期望不同。 */
typedef struct {
  int      Broken;
  char     BrokenWhy[320];
  int      Build;
  HRESULT  Hr;
  char     BuildWhy[320];
  int      Mismatch;
  uint32_t Frames;                    /* 走到比对阶段的显示帧数 */
} VPD11VP9_RUN;

/* 枚举解码 profile，找 VP9 profile 0。回 1 = 找到并填 V->vp9p0；0 = 没有报。 */
static int
Vpd11vp9GrabProfile (VP_D3D11 *V)
{
  UINT count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT i;

  V->haveVp9p0 = 0;
  V->vp9p0 = k_vpVP9Profile0;
  for (i = 0u; i < count; i++) {
    GUID g;

    memset (&g, 0, sizeof (g));
    if (V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, i, &g) != S_OK) {
      continue;
    }
    if (IsEqualGUID (&g, &k_vpVP9Profile0) != 0) {
      V->vp9p0 = g;
      V->haveVp9p0 = 1;
      return 1;
    }
  }
  return 0;
}

/* 建一个 NV12 的 VP9 profile 0 解码器。配置取第一个 ConfigBitstreamRaw = 1 的：探针交的是整帧的片控制
   （DXVA_Slice_VPx_Short，一项），只有这一种配置读得懂（取法见 VpD3d11BuildDecoderFor）。回 NULL 并写 *Hr。 */
static ID3D11VideoDecoder *
Vpd11vp9BuildDecoder (VP_D3D11 *V, UINT W, UINT H, HRESULT *Hr, UINT *CfgRaw)
{
  return VpD3d11BuildDecoderFor (V, &V->vp9p0, DXGI_FORMAT_NV12, W, H, 1u, "dec_vp9", "VP9 ", Hr, CfgRaw);
}

/* 建第 Layer 层的 VP9 profile 0 解码输出视图。 */
static ID3D11VideoDecoderOutputView *
Vpd11vp9OutView (VP_D3D11 *V, ID3D11Texture2D *tex, UINT Layer, HRESULT *Hr)
{
  return VpD3d11OutViewFor (V, &V->vp9p0, tex, Layer, Hr);
}

/* 一帧交给 D3D11 解码器：图像参数、片控制、码流三类缓冲（VP9 没有量化矩阵）。
   回 1 = 每一步都成；0 = 某一步失败，*Why 写哪一步，*Hr 写返回值。 */
static int
Vpd11vp9Submit (VP_D3D11 *V, ID3D11VideoDecoder *dec, ID3D11VideoDecoderOutputView *view,
                const VPP9_DXVA *Dxva, const uint8_t *Stream, uint32_t Bytes, HRESULT *Hr, const char **Why)
{
  static const D3D11_VIDEO_DECODER_BUFFER_TYPE k_type[3] = {
    D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL,
    D3D11_VIDEO_DECODER_BUFFER_BITSTREAM
  };
  static const char *k_name[3] = { "PICTURE_PARAMETERS", "SLICE_CONTROL", "BITSTREAM" };
  static const char *k_why[3] = {
    "the picture-parameters decoder buffer is unavailable or too small (INFO above)",
    "the slice-control decoder buffer is unavailable or too small for one slice (INFO above)",
    "the bitstream decoder buffer is unavailable or too small for the frame (INFO above)"
  };
  ID3D11VideoContext *vc = V->videoCtx;
  D3D11_VIDEO_DECODER_BUFFER_DESC bd[3];
  const void *src[3];
  UINT        bytes[3];
  UINT        i;
  HRESULT     hr;
  const char *sink;

  if (Why == NULL) {
    Why = &sink;
  }
  *Why = NULL;
  src[0] = &Dxva->Pic;
  src[1] = &Dxva->Slice;
  src[2] = Stream;
  bytes[0] = (UINT)sizeof (DXVA_PicParams_VP9);
  bytes[1] = (UINT)sizeof (DXVA_Slice_VPx_Short);
  bytes[2] = Bytes;

  hr = vc->lpVtbl->DecoderBeginFrame (vc, dec, view, 0u, NULL);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderBeginFrame failed";
    return 0;
  }
  memset (bd, 0, sizeof (bd));
  for (i = 0u; i < 3u; i++) {
    if (VpD3d11PutBuffer (vc, dec, k_type[i], k_name[i], src[i], bytes[i], Hr) == 0) {
      (void)vc->lpVtbl->DecoderEndFrame (vc, dec);
      *Why = k_why[i];
      return 0;
    }
    bd[i].BufferType = k_type[i];
    bd[i].DataOffset = 0u;
    bd[i].DataSize = bytes[i];
  }
  hr = vc->lpVtbl->SubmitDecoderBuffers (vc, dec, 3u, bd);
  *Hr = hr;
  if (FAILED (hr)) {
    Info ("decode: VP9 SubmitDecoderBuffers hr=0x%08lx sizes pic=%u slice=%u bitstream=%u", (unsigned long)hr,
          (unsigned)bytes[0], (unsigned)bytes[1], (unsigned)bytes[2]);
    (void)vc->lpVtbl->DecoderEndFrame (vc, dec);
    *Why = "SubmitDecoderBuffers failed (sizes in the INFO above)";
    return 0;
  }
  hr = vc->lpVtbl->DecoderEndFrame (vc, dec);
  *Hr = hr;
  if (FAILED (hr)) {
    *Why = "DecoderEndFrame failed";
    return 0;
  }
  return 1;
}

/* 读回一层并算 CRC32；Display 为 0 的隐藏帧只提交、不读回。回 1 = 读到了。
   失败时写 *Why 与 *Hr。 */
static int
Vpd11vp9ReadLayer (VP_D3D11 *V, ID3D11Texture2D *tex, UINT Layer, ID3D11Texture2D *staging,
                   UINT W, UINT H, uint32_t *Crc, HRESULT *Hr, const char **Why)
{
  D3D11_MAPPED_SUBRESOURCE m;
  const uint8_t *p;

  p = VpD3d11CopyMapRead (V, tex, Layer, staging, &m, Hr);
  if (p == NULL) {
    *Why = "the decoded layer could not be copied to the staging texture and mapped";
    return 0;
  }
  *Crc = VpD3d11Nv12Crc (p, (UINT)m.RowPitch, W, H);
  V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)staging, 0u);
  return 1;
}

/* 把一段的帧按表预填的 DXVA 走一遍：每帧解析头、填 DXVA、提交。Array 非 0 时解进
   一块 10 层数组的表面号那一层；为 0 时每帧一块单层纹理（层号恒为 0），表面号到
   纹理的对应记进 SurfTex，供 show_existing 读回。Display 为 0 的隐藏帧不读回；
   显示帧读回后与向量头的 CRC32 比。结果累加进 Run。 */
static void
Vpd11vp9RunSegment (VP_D3D11 *V, const VDV_VP9_SEGMENT *Seg, int Array, VPD11VP9_RUN *Run)
{
  VPP9_STATE  State;
  ID3D11VideoDecoder *dec = NULL;
  ID3D11Texture2D *tex = NULL;              /* Array 非 0 时是 10 层的数组 */
  ID3D11Texture2D *staging = NULL;
  ID3D11VideoDecoderOutputView *views[VPP9_MAX_SURFACES];
  ID3D11VideoDecoderOutputView *fview[VPD11VP9_FRAMES_MAX];
  ID3D11Texture2D *ftex[VPD11VP9_FRAMES_MAX];
  ID3D11Texture2D *SurfTex[VPP9_MAX_SURFACES];
  HRESULT     hr = S_OK;
  const char *why = NULL;
  UINT        cfgRaw = 0u;
  uint32_t    F;
  uint32_t    SegFrames = 0u;
  int         SegMismatch = 0;
  UINT        i;

  memset (views, 0, sizeof (views));
  memset (fview, 0, sizeof (fview));
  memset (ftex, 0, sizeof (ftex));
  memset (SurfTex, 0, sizeof (SurfTex));
  Vpp9StateInit (&State);
  if (Seg->FrameCount > VPD11VP9_FRAMES_MAX) {
    snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s has %u frames, more than the %u this item holds",
              Seg->Name, (unsigned)Seg->FrameCount, (unsigned)VPD11VP9_FRAMES_MAX);
    Run->Broken = 1;
    return;
  }

  dec = Vpd11vp9BuildDecoder (V, Seg->Width, Seg->Height, &hr, &cfgRaw);
  if (dec == NULL) {
    Run->Build = 1;
    Run->Hr = hr;
    snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
              "the VP9 profile 0 decoder for %ux%u could not be created (GetVideoDecoderConfig or CreateVideoDecoder)",
              (unsigned)Seg->Width, (unsigned)Seg->Height);
    goto done;
  }
  if (Array != 0) {
    tex = VpD3d11DecTexture (V, Seg->Width, Seg->Height, VPP9_MAX_SURFACES, 0, &hr);
    if (tex == NULL) {
      Run->Build = 1;
      Run->Hr = hr;
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                "the %u-layer %ux%u NV12 texture with D3D11_BIND_DECODER could not be created",
                (unsigned)VPP9_MAX_SURFACES, (unsigned)Seg->Width, (unsigned)Seg->Height);
      goto done;
    }
    for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
      views[i] = Vpd11vp9OutView (V, tex, i, &hr);
      if (views[i] == NULL) {
        Run->Build = 1;
        Run->Hr = hr;
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                  "the VP9 decoder output view on layer %u of %u (%ux%u) could not be created", (unsigned)i,
                  (unsigned)VPP9_MAX_SURFACES, (unsigned)Seg->Width, (unsigned)Seg->Height);
        goto done;
      }
    }
    staging = VpD3d11Staging (V, Seg->Width, Seg->Height, &hr);
    if (staging == NULL) {
      Run->Build = 1;
      Run->Hr = hr;
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %ux%u staging NV12 texture could not be created",
                (unsigned)Seg->Width, (unsigned)Seg->Height);
      goto done;
    }
  }

  for (F = 0u; F < Seg->FrameCount; F++) {
    const VDV_VP9_FRAME *Vf = &Seg->Frames[F];
    VPP9_HEADER          H;
    VPP9_DXVA            Dxva;
    uint32_t             Surface;
    uint32_t             Crc = 0u;
    char                 Name[160];
    int                  Hidden = (Vf->ShowFrame == 0u);
    UINT                 Layer;

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, (unsigned)F);
    if (Vf->ShowExisting != 0u) {
      uint32_t Slot;

      if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &State.Slots, &H) != VPP9_OK) {
        Run->Broken = 1;
        snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: the uncompressed header could not be parsed: %s = %u",
                  Name, (H.ErrField != NULL) ? H.ErrField : "?", (unsigned)H.ErrValue);
        goto done;
      }
      Slot = H.ShowExistingRef;
      if ((Slot >= 8u) || (State.SlotSurface[Slot] == VPP9_NO_SURFACE)) {
        Run->Broken = 1;
        snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy),
                  "%s: show_existing_frame refers to slot %u, which holds no surface", Name, (unsigned)Slot);
        goto done;
      }
      Surface = State.SlotSurface[Slot];
      if (Array != 0) {
        if (Vpd11vp9ReadLayer (V, tex, Surface, staging, Seg->Width, Seg->Height, &Crc, &hr, &why) == 0) {
          Run->Build = 1;
          Run->Hr = hr;
          snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: %s", Name, why);
          goto done;
        }
      } else {
        if ((Surface >= VPP9_MAX_SURFACES) || (SurfTex[Surface] == NULL)) {
          Run->Broken = 1;
          snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy),
                    "%s: show_existing_frame refers to surface %u, which this item has not drawn", Name,
                    (unsigned)Surface);
          goto done;
        }
        if (Vpd11vp9ReadLayer (V, SurfTex[Surface], 0u, staging, Seg->Width, Seg->Height, &Crc, &hr, &why) == 0) {
          Run->Build = 1;
          Run->Hr = hr;
          snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: %s", Name, why);
          goto done;
        }
      }
      Info ("%s: show_existing_frame: slot %u holds surface %u; crc 0x%08X (want 0x%08X); the frame is not submitted",
            Name, (unsigned)Slot, (unsigned)Surface, Crc, Vf->Crc32);
      Run->Frames++;
      SegFrames++;
      if (Crc != Vf->Crc32) {
        SegMismatch = 1;
        Run->Mismatch = 1;
      }
      continue;
    }

    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &State.Slots, &H) != VPP9_OK) {
      Run->Broken = 1;
      snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: the uncompressed header could not be parsed: %s = %u",
                Name, (H.ErrField != NULL) ? H.ErrField : "?", (unsigned)H.ErrValue);
      goto done;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &State, &Dxva) != VPP9_OK) {
      Run->Broken = 1;
      snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: the DXVA structures could not be filled", Name);
      goto done;
    }
    Surface = (uint32_t)Dxva.Pic.CurrPic.Index7Bits;
    if (Surface >= VPP9_MAX_SURFACES) {
      Run->Broken = 1;
      snprintf (Run->BrokenWhy, sizeof (Run->BrokenWhy), "%s: surface index %u is out of the pool", Name,
                (unsigned)Surface);
      goto done;
    }
    if (Array != 0) {
      Layer = Surface;
    } else {
      ftex[F] = VpD3d11DecTexture (V, Seg->Width, Seg->Height, 1u, 0, &hr);
      if (ftex[F] == NULL) {
        Run->Build = 1;
        Run->Hr = hr;
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                  "%s: a single-layer %ux%u NV12 texture with D3D11_BIND_DECODER could not be created", Name,
                  (unsigned)Seg->Width, (unsigned)Seg->Height);
        goto done;
      }
      fview[F] = Vpd11vp9OutView (V, ftex[F], 0u, &hr);
      if (fview[F] == NULL) {
        Run->Build = 1;
        Run->Hr = hr;
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy),
                  "%s: the VP9 decoder output view on a single-layer texture could not be created", Name);
        goto done;
      }
      SurfTex[Surface] = ftex[F];
      Layer = 0u;
    }
    if (staging == NULL) {
      staging = VpD3d11Staging (V, Seg->Width, Seg->Height, &hr);
      if (staging == NULL) {
        Run->Build = 1;
        Run->Hr = hr;
        snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "the %ux%u staging NV12 texture could not be created",
                  (unsigned)Seg->Width, (unsigned)Seg->Height);
        goto done;
      }
    }
    if (Vpd11vp9Submit (V, dec, (Array != 0) ? views[Layer] : fview[F], &Dxva, Vf->Data, Vf->Bytes, &hr,
                        &why) == 0) {
      Run->Build = 1;
      Run->Hr = hr;
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: %s (cfg raw=%u)", Name, why, (unsigned)cfgRaw);
      goto done;
    }
    if (Hidden != 0) {
      Info ("%s: hidden frame submitted to surface %u (layer %u); output not compared", Name, (unsigned)Surface,
            (unsigned)Layer);
      continue;
    }
    if (Vpd11vp9ReadLayer (V, (Array != 0) ? tex : ftex[F], Layer, staging, Seg->Width, Seg->Height, &Crc, &hr,
                           &why) == 0) {
      Run->Build = 1;
      Run->Hr = hr;
      snprintf (Run->BuildWhy, sizeof (Run->BuildWhy), "%s: %s", Name, why);
      goto done;
    }
    Run->Frames++;
    SegFrames++;
    Info ("%s: %s frame %u (surface %u, layer %u) crc 0x%08X expected 0x%08X", Name,
          (Array != 0) ? "array" : "separate", (unsigned)F, (unsigned)Surface, (unsigned)Layer, Crc, Vf->Crc32);
    if (Crc != Vf->Crc32) {
      SegMismatch = 1;
      Run->Mismatch = 1;
      if ((V->SaveDir != NULL) && (V->SaveDir[0] != '\0') && (V->anyAdapter == 0)) {
        D3D11_MAPPED_SUBRESOURCE m;
        const uint8_t *p = VpD3d11CopyMapRead (V, (Array != 0) ? tex : ftex[F], Layer, staging, &m, &hr);

        if (p != NULL) {
          (void)VpD3d11SaveNv12 (V->SaveDir, Seg->Name, F, p, (UINT)m.RowPitch, Seg->Width, Seg->Height);
          V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)staging, 0u);
        }
      }
    }
  }

done:
  if (Run->Broken != 0) {
    Info ("dec_vp9: %s: %u display frame(s) compared; the vector could not be run to its end", Seg->Name,
          (unsigned)SegFrames);
  } else if (Run->Build != 0) {
    Info ("dec_vp9: %s: %u display frame(s) compared; the decoder or its textures could not be built", Seg->Name,
          (unsigned)SegFrames);
  } else {
    Info ("dec_vp9: %s: %u display frame(s) compared, %s", Seg->Name, (unsigned)SegFrames,
          (SegMismatch != 0) ? "output differs from the vector" : "all match the vector");
  }
  if (staging != NULL) { staging->lpVtbl->Release (staging); }
  for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
    if (views[i] != NULL) { views[i]->lpVtbl->Release (views[i]); }
  }
  for (F = 0u; F < VPD11VP9_FRAMES_MAX; F++) {
    if (fview[F] != NULL) { fview[F]->lpVtbl->Release (fview[F]); }
    if (ftex[F] != NULL) { ftex[F]->lpVtbl->Release (ftex[F]); }
  }
  if (tex != NULL) { tex->lpVtbl->Release (tex); }
  if (dec != NULL) { dec->lpVtbl->Release (dec); }
}

/* 跑完一个 VP9 项的各段：每段一行 INFO，profile 0 的两段进 Run；10 位一段不在这里解。
   结果按"探针数据不成立 > 建不出来 > 解出但与期望不符"收成一行 TEST。 */
static void
Vpd11vp9ItemRun (VP_D3D11 *V, const char *Name, int Array)
{
  VPD11VP9_RUN Run;
  uint32_t     S;
  int          Ran = 0;

  memset (&Run, 0, sizeof (Run));
  if (Vpd11vp9GrabProfile (V) == 0) {
    Skip (Name, "no VP9 profile 0 decoder is reported on this GPU: no decoder can be built");
    return;
  }
  for (S = 0u; S < VDV_VP9_SEGMENT_COUNT; S++) {
    const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[S];

    if (Seg->Profile != 0u) {
      Info ("%s: %s (profile 2) is not decoded here: dec_vp9p2_build builds the profile 2 decoder and its P010 "
            "output view, dec_hevc_main10 checks the P010 output", Name, Seg->Name);
      continue;
    }
    Ran++;
    Vpd11vp9RunSegment (V, Seg, Array, &Run);
    if ((Run.Broken != 0) || (Run.Build != 0)) {
      break;
    }
  }
  if (Ran == 0u) {
    Skip (Name, "no VP9 profile 0 vector segment is available");
    return;
  }
  Info ("%s: %u display frame(s) compared", Name, (unsigned)Run.Frames);
  if (Run.Broken != 0) {
    Test (Name, 0, Run.BrokenWhy);
  } else if (Run.Build != 0) {
    VpUnbuilt (V, Name, Run.Hr, Run.BuildWhy);
  } else if (Run.Mismatch != 0) {
    VpDecMismatch (V, Name);
  } else {
    Test (Name, 1, "");
  }
}

/* dec_vp9_array：一块 10 层的纹理数组，层数 = 表面池上限；每帧解进它的表面号那一层。 */
static void
VpDecVp9Array (VP_D3D11 *V)
{
  Vpd11vp9ItemRun (V, "dec_vp9_array", 1);
}

/* dec_vp9_separate：每帧一块单层纹理，层号恒为 0，与表面号不同。 */
static void
VpDecVp9Separate (VP_D3D11 *V)
{
  Vpd11vp9ItemRun (V, "dec_vp9_separate", 0);
}

/* dec_vp9_counters：解 profile 0 的第一段（lf-deltas，32 帧），前后各读一次 0xE08：
   Done 的增加量等于提交的帧数，Fail 与 Timeout 不变。计数经本组的 KMT 设备读
   （带 -anyadapter 时不开，该项记 SKIP）。 */
static void
VpDecVp9Counters (APP *A, VP_D3D11 *V)
{
  const char          *Name = "dec_vp9_counters";
  const VDV_VP9_SEGMENT *Seg = &k_vdv_vp9_segments[0];
  VPP9_STATE           State;
  ID3D11VideoDecoder  *dec = NULL;
  ID3D11Texture2D     *tex = NULL;
  ID3D11VideoDecoderOutputView *views[VPP9_MAX_SURFACES];
  VPP9_HEADER          H;
  VPP9_DXVA            Dxva;
  rkgpu_video_state    before;
  rkgpu_video_state    after;
  HRESULT              hr = S_OK;
  const char          *why = NULL;
  uint32_t             Frame;
  uint32_t             Submitted = 0u;
  UINT                 cfgRaw = 0u;
  UINT                 i;

  memset (views, 0, sizeof (views));
  if (VpCountersRead (A, V, Name, "before the submissions", &before) == 0) {
    return;
  }
  if (Vpd11vp9GrabProfile (V) == 0) {
    Skip (Name, "no VP9 profile 0 decoder is reported on this GPU: no decoder can be built");
    return;
  }
  if (Seg->Profile != 0u) {
    Skip (Name, "the first VP9 vector segment is not profile 0");
    return;
  }
  Vpp9StateInit (&State);
  dec = Vpd11vp9BuildDecoder (V, Seg->Width, Seg->Height, &hr, &cfgRaw);
  if (dec == NULL) {
    VpUnbuilt (V, Name, hr,
               "the VP9 profile 0 decoder could not be created (GetVideoDecoderConfig or CreateVideoDecoder)");
    goto done;
  }
  tex = VpD3d11DecTexture (V, Seg->Width, Seg->Height, VPP9_MAX_SURFACES, 0, &hr);
  if (tex == NULL) {
    VpUnbuilt (V, Name, hr, "the 10-layer NV12 texture with D3D11_BIND_DECODER could not be created");
    goto done;
  }
  for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
    views[i] = Vpd11vp9OutView (V, tex, i, &hr);
    if (views[i] == NULL) {
      VpUnbuilt (V, Name, hr, "the VP9 decoder output view on an array layer could not be created");
      goto done;
    }
  }
  for (Frame = 0u; Frame < Seg->FrameCount; Frame++) {
    const VDV_VP9_FRAME *Vf = &Seg->Frames[Frame];
    uint32_t Surface;

    if (Vf->ShowExisting != 0u) {
      continue;
    }
    if (Vpp9ParseHeader (Vf->Data, Vf->Bytes, &State.Slots, &H) != VPP9_OK) {
      Test (Name, 0, "a frame header could not be parsed (see the INFO lines above)");
      goto done;
    }
    if (Vpp9FrameBuild (&H, Vf->Bytes, &State, &Dxva) != VPP9_OK) {
      Test (Name, 0, "the DXVA structures could not be filled (see the INFO lines above)");
      goto done;
    }
    Surface = (uint32_t)Dxva.Pic.CurrPic.Index7Bits;
    if (Vpd11vp9Submit (V, dec, views[(Surface < VPP9_MAX_SURFACES) ? Surface : 0u], &Dxva, Vf->Data, Vf->Bytes,
                        &hr, &why) == 0) {
      VpUnbuilt (V, Name, hr, why);
      goto done;
    }
    Submitted++;
  }
  V->context->lpVtbl->Flush (V->context);
  VpCountersWait (A, &before, Submitted);
  if (VpCountersRead (A, V, Name, "after the submissions", &after) != 0) {
    uint32_t doneDelta = after.Done - before.Done;

    Info ("%s: luid=%s Done %u->%u (delta %u, submitted frames %u), Fail %u->%u, Timeout %u->%u, last=0x%08X", Name,
          LuidStr (A->Luid), (unsigned)before.Done, (unsigned)after.Done, (unsigned)doneDelta, (unsigned)Submitted,
          (unsigned)before.Fail, (unsigned)after.Fail, (unsigned)before.Timeout, (unsigned)after.Timeout,
          (unsigned)after.Last);
    Test (Name, ((doneDelta == Submitted) && (after.Fail == before.Fail) && (after.Timeout == before.Timeout)) ? 1 : 0,
          "the 0xE08 counters do not match: Done must rise by the submitted frame count, Fail and Timeout must stay "
          "(readings above)");
  }

done:
  for (i = 0u; i < VPP9_MAX_SURFACES; i++) {
    if (views[i] != NULL) { views[i]->lpVtbl->Release (views[i]); }
  }
  if (tex != NULL) { tex->lpVtbl->Release (tex); }
  if (dec != NULL) { dec->lpVtbl->Release (dec); }
}

#endif /* VDECPROBE_D3D11_VP9_H */
