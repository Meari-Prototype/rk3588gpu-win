/*
 * vdecprobe_d3d11_vp8.h：-d3d11legacy 组的 VP8 一半——经 D3D11 视频接口解 -vp8 组的同一份向量。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 期望：节点元数据里有名为 "VDPU121" 的节点时 D3D11 报 VP8_VLD（{90b899ea-3a62-4705-88b3-8df04b2744e7}，SDK
 * um/d3d11.h 的 D3D11_DECODER_PROFILE_VP8_VLD），没有时不报。每段建一个 VP8_VLD 解码器（尺寸取段的宽高按 2 取整，
 * NV12 的要求）、一块 VP8H_SURFACES 层的 NV12 纹理数组与每层一个输出视图；Host 解析（vdecprobe_vp8.h）给出的
 * 表面号就是纹理层号。一帧走 DecoderBeginFrame → 图像参数、片控制、码流三类缓冲 → SubmitDecoderBuffers →
 * DecoderEndFrame；显示帧把那一层拷进暂存、Map 后按 I420 三个平面逐行算 MD5（亮度取行距的前宽字节，色度把 NV12
 * 的交织 CbCr 拆开），与 libvpx 的 .md5 比，判据与 -vp8 组相同。
 *
 * 各项：dec_vp8_profile（报不报与期望相符）、每段一项 dec_vp8_<段号>（逐帧 INFO）、dec_vp8_counters（0xE08 的
 * VDPU121 段：LegDone 增加量不少于提交的帧数，LegFail、LegTimeout 不变）。
 * SKIP 与 FAIL 的界线照 vdecprobe_d3d11.h：对本驱动，应报而没报、对象建不出或某一步被拒、解出不符判 FAIL；
 * 没有 VDPU121 节点而不报时各项 SKIP 并写原因；带 -anyadapter 时建不出与不符都记 SKIP。
 *
 * 组入口 VpRunD3d11Legacy 在 vdecprobe_mpeg_d3d.h：先运行 MPEG 一半，再调这里的 VpRunD3d11LegacyVp8。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_d3d11.h 与 vdecprobe_vp8.h 之后包含。不单独编译。
 */
#ifndef VDECPROBE_D3D11_VP8_H
#define VDECPROBE_D3D11_VP8_H

static const GUID k_vpVp8Vld = { 0x90b899eau, 0x3a62u, 0x4705u,
  { 0x88u, 0xb3u, 0x8du, 0xf0u, 0x4bu, 0x27u, 0x44u, 0xe7u } };

/* 节点元数据里有没有名为 Name 的节点：回节点序，没有回 0；*Readable 为 0 时元数据读不到（不判期望）。 */
static UINT
Vpd11NodeByName (APP *A, const VP_D3D11 *V, const char *Name, int *Readable)
{
  char NodeName[64];
  UINT Engine = 0u;
  UINT N;

  *Readable = 0;
  if ((V->kmt.open == 0) || (QueryNode (A, 0u, NULL, 0u, NULL) == 0)) {
    return 0u;
  }
  *Readable = 1;
  for (N = 1u; N < 32u; N++) {
    if (QueryNode (A, N, NodeName, sizeof (NodeName), &Engine) == 0) {
      break;
    }
    if (strcmp (NodeName, Name) == 0) {
      return N;
    }
  }
  return 0u;
}

/* 枚举里有没有 Profile。 */
static int
Vpd11HaveProfile (VP_D3D11 *V, const GUID *Profile)
{
  UINT Count = V->videoDev->lpVtbl->GetVideoDecoderProfileCount (V->videoDev);
  UINT I;

  for (I = 0u; I < Count; I++) {
    GUID G;

    memset (&G, 0, sizeof (G));
    if ((V->videoDev->lpVtbl->GetVideoDecoderProfile (V->videoDev, I, &G) == S_OK) && IsEqualGUID (&G, Profile)) {
      return 1;
    }
  }
  return 0;
}

/* NV12 暂存映射按 I420 口径算 MD5：亮度 H 行、每行 W 字节；色度 (H + 1) / 2 行，交织的 CbCr 拆成 U、V 两个平面，
   色度平面在亮度之后 RowPitch × TexH 字节处（NV12 暂存的布局）。 */
static void
Vpd11Vp8Md5 (const uint8_t *P, UINT RowPitch, UINT TexH, uint32_t W, uint32_t H, char Hex[VPA_MD5_HEX_BYTES])
{
  Vp8hI420Md5 (P, RowPitch, RowPitch * TexH, W, H, Hex);
}

/* 一段。回 1 = 每个显示帧都与向量相同；0 = 有不符或建不出（Why 写第一处，*Unbuilt 置 1 表示是建不出或被拒）。
   *Submitted 加上提交成功的帧数。 */
static int
Vpd11Vp8Segment (VP_D3D11 *V, const char *Item, const VDV8_SEGMENT *Seg, uint32_t *Submitted, int *Unbuilt,
                 HRESULT *HrOut, char *Why, size_t Cap)
{
  ID3D11VideoDecoder           *Dec = NULL;
  ID3D11Texture2D              *Tex = NULL;
  ID3D11Texture2D              *Staging = NULL;
  ID3D11VideoDecoderOutputView *View[VP8H_SURFACES];
  UINT                          W2 = (Seg->Width + 1u) & ~1u;
  UINT                          H2 = (Seg->Height + 1u) & ~1u;
  UINT                          Raw = 0u;
  VP8H_STATE                    S;
  HRESULT                       hr = S_OK;
  uint32_t                      I, Shown = 0u;
  int                           Ok = 0;

  memset (View, 0, sizeof (View));
  *Unbuilt = 0;
  Dec = VpD3d11BuildDecoderFor (V, &k_vpVp8Vld, DXGI_FORMAT_NV12, W2, H2, 1u, Item, "VP8 ", &hr, &Raw);
  if (Dec == NULL) {
    snprintf (Why, Cap, "%s: the VP8_VLD decoder %ux%u could not be created (hr=0x%08lX)", Seg->Name, W2, H2,
              (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  Tex = VpD3d11DecTextureOf (V, DXGI_FORMAT_NV12, W2, H2, VP8H_SURFACES, 0, &hr);
  Staging = (Tex != NULL) ? VpD3d11StagingOf (V, DXGI_FORMAT_NV12, W2, H2, &hr) : NULL;
  if ((Tex == NULL) || (Staging == NULL)) {
    snprintf (Why, Cap, "%s: the %u-layer NV12 decode texture or its staging copy %ux%u could not be created (hr=0x%08lX)",
              Seg->Name, (unsigned)VP8H_SURFACES, W2, H2, (unsigned long)hr);
    *Unbuilt = 1;
    goto Done;
  }
  for (I = 0u; I < VP8H_SURFACES; I++) {
    View[I] = VpD3d11OutViewFor (V, &k_vpVp8Vld, Tex, I, &hr);
    if (View[I] == NULL) {
      snprintf (Why, Cap, "%s: the decoder output view of layer %u could not be created (hr=0x%08lX)", Seg->Name,
                (unsigned)I, (unsigned long)hr);
      *Unbuilt = 1;
      goto Done;
    }
  }
  Info ("%s: %s: VP8_VLD %ux%u (texture %ux%u, %u layers, layer = surface index), cfg raw=%u, %u frame(s)", Item,
        Seg->Name, (unsigned)Seg->Width, (unsigned)Seg->Height, W2, H2, (unsigned)VP8H_SURFACES, Raw,
        (unsigned)Seg->FrameCount);
  Vp8hStateInit (&S);
  for (I = 0u; I < Seg->FrameCount; I++) {
    static const D3D11_VIDEO_DECODER_BUFFER_TYPE k_type[3] = {
      D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL,
      D3D11_VIDEO_DECODER_BUFFER_BITSTREAM
    };
    static const char *k_name[3] = { "PICTURE_PARAMETERS", "SLICE_CONTROL", "BITSTREAM" };
    ID3D11VideoContext              *Vc = V->videoCtx;
    D3D11_VIDEO_DECODER_BUFFER_DESC  Bd[3];
    const void                      *Src[3];
    UINT                             Bytes[3];
    VP8H_FRAME                       Fr;
    const uint8_t                   *Frame = Seg->Data + Seg->Off[I];
    uint32_t                         Len = Seg->Off[I + 1u] - Seg->Off[I];
    char                             FrWhy[256];
    UINT                             K;

    if (Vp8hParse (&S, Frame, Len, I, &Fr, FrWhy, sizeof (FrWhy)) == 0) {
      snprintf (Why, Cap, "%s-%u: %s", Seg->Name, (unsigned)I, FrWhy);
      goto Done;
    }
    Src[0] = &Fr.Pic;
    Src[1] = &Fr.Slice;
    Src[2] = Frame;
    Bytes[0] = (UINT)sizeof (DXVA_PicParams_VP8);
    Bytes[1] = (UINT)sizeof (DXVA_Slice_VPx_Short);
    Bytes[2] = Len;
    hr = Vc->lpVtbl->DecoderBeginFrame (Vc, Dec, View[Fr.Current], 0u, NULL);
    if (FAILED (hr)) {
      snprintf (Why, Cap, "%s-%u: DecoderBeginFrame (layer %u) hr=0x%08lX", Seg->Name, (unsigned)I, (unsigned)Fr.Current,
                (unsigned long)hr);
      *Unbuilt = 1;
      goto Done;
    }
    memset (Bd, 0, sizeof (Bd));
    for (K = 0u; K < 3u; K++) {
      if (VpD3d11PutBuffer (Vc, Dec, k_type[K], k_name[K], Src[K], Bytes[K], &hr) == 0) {
        (void)Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
        snprintf (Why, Cap, "%s-%u: the %s decoder buffer is unavailable or too small (hr=0x%08lX, INFO above)", Seg->Name,
                  (unsigned)I, k_name[K], (unsigned long)hr);
        *Unbuilt = 1;
        goto Done;
      }
      Bd[K].BufferType = k_type[K];
      Bd[K].DataSize = Bytes[K];
    }
    hr = Vc->lpVtbl->SubmitDecoderBuffers (Vc, Dec, 3u, Bd);
    if (FAILED (hr)) {
      (void)Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
      snprintf (Why, Cap, "%s-%u: SubmitDecoderBuffers hr=0x%08lX (pic=%u slice=%u bitstream=%u)", Seg->Name, (unsigned)I,
                (unsigned long)hr, (unsigned)Bytes[0], (unsigned)Bytes[1], (unsigned)Bytes[2]);
      *Unbuilt = 1;
      goto Done;
    }
    hr = Vc->lpVtbl->DecoderEndFrame (Vc, Dec);
    if (FAILED (hr)) {
      snprintf (Why, Cap, "%s-%u: DecoderEndFrame hr=0x%08lX", Seg->Name, (unsigned)I, (unsigned long)hr);
      *Unbuilt = 1;
      goto Done;
    }
    (*Submitted)++;
    if (Fr.ShowFrame != 0u) {
      D3D11_MAPPED_SUBRESOURCE M;
      const uint8_t           *P = VpD3d11CopyMapRead (V, Tex, Fr.Current, Staging, &M, &hr);
      char                     Md5[VPA_MD5_HEX_BYTES];

      if (P == NULL) {
        snprintf (Why, Cap, "%s-%u: layer %u could not be copied to the staging texture and mapped (hr=0x%08lX)", Seg->Name,
                  (unsigned)I, (unsigned)Fr.Current, (unsigned long)hr);
        *Unbuilt = 1;
        goto Done;
      }
      Vpd11Vp8Md5 (P, (UINT)M.RowPitch, H2, Seg->Width, Seg->Height, Md5);
      V->context->lpVtbl->Unmap (V->context, (ID3D11Resource *)Staging, 0u);
      Info ("%s-%u: layer %u md5 %s expected %s", Seg->Name, (unsigned)I, (unsigned)Fr.Current, Md5,
            (Shown < Seg->Md5Count) ? Seg->Md5[Shown] : "(none)");
      if ((Shown >= Seg->Md5Count) || (strcmp (Md5, Seg->Md5[Shown]) != 0)) {
        snprintf (Why, Cap, "%s-%u: display frame %u md5 %s differs from the libvpx md5 %s", Seg->Name, (unsigned)I,
                  (unsigned)Shown, Md5, (Shown < Seg->Md5Count) ? Seg->Md5[Shown] : "(none)");
        goto Done;
      }
      Shown++;
    } else {
      Info ("%s-%u: hidden frame submitted to layer %u; output not compared", Seg->Name, (unsigned)I,
            (unsigned)Fr.Current);
    }
    Vp8hFinish (&S, &Fr);
  }
  Info ("%s: %s: %u display frame(s) compared, all match the libvpx md5", Item, Seg->Name, (unsigned)Shown);
  Ok = 1;
Done:
  *HrOut = hr;
  for (I = 0u; I < VP8H_SURFACES; I++) {
    if (View[I] != NULL) {
      View[I]->lpVtbl->Release (View[I]);
    }
  }
  if (Staging != NULL) {
    Staging->lpVtbl->Release (Staging);
  }
  if (Tex != NULL) {
    Tex->lpVtbl->Release (Tex);
  }
  if (Dec != NULL) {
    Dec->lpVtbl->Release (Dec);
  }
  return Ok;
}

/* 等 VDPU121 段的计数落定：LegDone 比 Before 多出 Want 个，或 LegFail、LegTimeout 动了，或到 -Timeout 的上限。
   DecoderEndFrame 不表示内核已经把作业记成完成；这里只等，不判（VpCountersWait 等的是 vdec0 的 Done）。 */
static void
Vpd11WaitLegDone (APP *A, const rkgpu_video_state *Before, uint32_t Want)
{
  DWORD     T0 = GetTickCount ();
  VPU_COUNT B;

  VpuCountOf (Before, RKG_VID_SUB_UNIT_VDPU121, &B);
  for (;;) {
    VPU_COUNT Now;

    if ((B.Have == 0) || (VpuCountRead (A, RKG_VID_SUB_UNIT_VDPU121, &Now) == 0)) {
      return;
    }
    if (((uint32_t)(Now.Done - B.Done) >= Want) || (Now.Fail != B.Fail) || (Now.Timeout != B.Timeout)) {
      return;
    }
    if ((GetTickCount () - T0) >= A->TimeoutMs) {
      return;
    }
    Sleep (VP_POLL_MS);
  }
}

/* -d3d11legacy 的 VP8 一半。 */
static void
VpRunD3d11LegacyVp8 (APP *A, int anyAdapter)
{
  VP_D3D11          V;
  const char       *OpenWhy = NULL;
  char              Why[512];
  char              Item[64];
  rkgpu_video_state Before, After;
  uint32_t          I, Submitted = 0u;
  int               Readable = 0, Have, HaveBefore;
  UINT              Node;

  memset (&V, 0, sizeof (V));
  V.anyAdapter = anyAdapter;
  V.SaveDir = A->SaveDir;
  if (VpD3d11Open (&V, "-d3d11legacy", &OpenWhy) == 0) {
    Skip ("dec_vp8_profile", OpenWhy);
    for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
      snprintf (Item, sizeof (Item), "dec_vp8_%s", k_vdv8_segments[I].Name + 18);
      Skip (Item, OpenWhy);
    }
    Skip ("dec_vp8_counters", OpenWhy);
    VpD3d11Close (&V);
    return;
  }
  VpKmtOpen (A, &V);
  Node = Vpd11NodeByName (A, &V, RKG_VID_NODE_NAME_STR_VDPU121, &Readable);
  Have = Vpd11HaveProfile (&V, &k_vpVp8Vld);
  Info ("dec_vp8: VP8_VLD reported=%d; node metadata %s", Have,
        (Readable == 0) ? "not readable (-anyadapter or no KMT device): the expectation is not derived"
                        : ((Node != 0u) ? "has a VDPU121 node: VP8 is expected" : "has no VDPU121 node: VP8 is not expected"));
  if (Readable == 0) {
    Test ("dec_vp8_profile", 1, NULL);
  } else if (Have == ((Node != 0u) ? 1 : 0)) {
    Test ("dec_vp8_profile", 1, NULL);
  } else {
    snprintf (Why, sizeof (Why), "VP8_VLD is %s but the node metadata %s a VDPU121 node (Parameters\\VideoLegacy and the "
              "caps summary line in the driver log name the reason)", (Have != 0) ? "reported" : "not reported",
              (Node != 0u) ? "has" : "has no");
    Test ("dec_vp8_profile", 0, Why);
  }
  if (Have == 0) {
    snprintf (Why, sizeof (Why), "no VP8_VLD decoder is reported on this GPU");
    for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
      snprintf (Item, sizeof (Item), "dec_vp8_%s", k_vdv8_segments[I].Name + 18);
      if ((Readable != 0) && (Node != 0u) && (anyAdapter == 0)) {
        Test (Item, 0, Why);
      } else {
        Skip (Item, Why);
      }
    }
    Skip ("dec_vp8_counters", Why);
    VpKmtClose (A, &V);
    VpD3d11Close (&V);
    return;
  }
  HaveBefore = VpCountersRead (A, &V, "dec_vp8_counters", "before", &Before);
  for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
    int     Unbuilt = 0;
    HRESULT hr = S_OK;

    snprintf (Item, sizeof (Item), "dec_vp8_%s", k_vdv8_segments[I].Name + 18);
    Why[0] = '\0';
    if (Vpd11Vp8Segment (&V, Item, &k_vdv8_segments[I], &Submitted, &Unbuilt, &hr, Why, sizeof (Why)) != 0) {
      Test (Item, 1, NULL);
    } else if (anyAdapter != 0) {
      Skip (Item, Why);
    } else {
      Test (Item, 0, Why);
    }
  }
  if ((HaveBefore != 0) && (anyAdapter == 0)) {
    VPU_COUNT B, Af;

    Vpd11WaitLegDone (A, &Before, Submitted);
    if (VpCountersRead (A, &V, "dec_vp8_counters", "after", &After) != 0) {
      VpuCountOf (&Before, RKG_VID_SUB_UNIT_VDPU121, &B);
      VpuCountOf (&After, RKG_VID_SUB_UNIT_VDPU121, &Af);
      Info ("dec_vp8_counters: LegDone %u->%u (delta %u, submitted frames %u), LegFail %u->%u, LegTimeout %u->%u, "
            "LegLast=0x%08X", (unsigned)B.Done, (unsigned)Af.Done, (unsigned)(Af.Done - B.Done), (unsigned)Submitted,
            (unsigned)B.Fail, (unsigned)Af.Fail, (unsigned)B.Timeout, (unsigned)Af.Timeout, (unsigned)Af.Last);
      if ((B.Have == 0) || (Af.Have == 0)) {
        Test ("dec_vp8_counters", 0, "VIDEO_STATE is shorter than version 5 and has no VDPU121 segment");
      } else if (((uint32_t)(Af.Done - B.Done) < Submitted) || (Af.Fail != B.Fail) || (Af.Timeout != B.Timeout)) {
        snprintf (Why, sizeof (Why), "LegDone grew by %u for %u submitted frame(s); LegFail %u->%u, LegTimeout %u->%u",
                  (unsigned)(Af.Done - B.Done), (unsigned)Submitted, (unsigned)B.Fail, (unsigned)Af.Fail,
                  (unsigned)B.Timeout, (unsigned)Af.Timeout);
        Test ("dec_vp8_counters", 0, Why);
      } else {
        Test ("dec_vp8_counters", 1, NULL);
      }
    }
  } else if (anyAdapter != 0) {
    Skip ("dec_vp8_counters", "the job counters belong to this driver only (-anyadapter)");
  }
  VpKmtClose (A, &V);
  VpD3d11Close (&V);
}

#endif /* VDECPROBE_D3D11_VP8_H */
