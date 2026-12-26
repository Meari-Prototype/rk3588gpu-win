/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_probe.c：探针判定纯函数组：拒绝计数、坏地址形态、能力与期望 GUID、AV1 故障判定、两核组、找未映射地址、-etwfault、故障行、-load 与帧间隔
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunProbe 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 两核组的纯逻辑（vdecprobe_mcore.h）覆盖按轮提交的计划（六次运行的两个引擎启动数、
 * 成对轮数与每帧的引擎，取自参考脚本）、VIDEO_STATE 第 6 版的字段布局、前置判定（含
 * 开发板实测的第 4 版读数）、按次运行的三项、dispatch 一项的三条判法（含开发板实测的两次
 * 运行）、坏帧落核的判定与故障运行的四项。
 * 各故障组共用的找未映射地址（vdecprobe_judge.h 的 VpPtJudge 与 VpUnmappedScan）用一张模拟的 0xE02 出参表核对：
 * 根未知（开发板实测 levels 0、flags 0）不判未映射而继续找、叶描述符无效时选中、有映射（开发板实测 levels 4、
 * flags c9）时跳过、全部跳过时返回找不到，另有上级块描述符、读失败、预留区、范围太小与 0xE02 发不出去。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vectors.h"
#include "vdecprobe_hevc_vectors.h"

/* 探针的判定纯函数（vdecprobe_judge.h，从 vdecprobe.c 原样搬出）：测试直接执行与探针相同的一份实现，设备代码不进测试程序。 */
#include "vdecprobe_judge.h"

/* vdecprobe_d3d9.h 的纯逻辑部分（期望 GUID 表的推导）：只编入纯函数段，
   D3D9 的设备部分编在 vdecprobe.exe 里。 */
#define VDECPROBE_D3D9_PURE
#include "vdecprobe_d3d9.h"
#undef VDECPROBE_D3D9_PURE

/* vdecprobe_mcore.h 的纯逻辑部分（先手重复提交的计划、前置判定、按次运行与故障隔离的判定）：
   只编入这一段，两核组的设备部分编在 vdecprobe.exe 里。 */
#define VDECPROBE_MCORE_PURE
#include "vdecprobe_mcore.h"
#undef VDECPROBE_MCORE_PURE

/* 拒绝计数只在严格多 1 时成立。开发板实测的 15 -> 16 是正常输入；不动、跨两个值与 32 位回绕都不能
   证明本次提交恰好被拒绝一次。回绕前的最后一个正常加一仍应通过。 */
static void
ExpectRejectCounter (const char *Name, uint32_t Before, uint32_t After, int Want)
{
  int Got = VpRejectAdvanced (Before, After);

  g_why[0] = '\0';
  if (Got != Want) {
    Why ("VpRejectAdvanced(%u, %u) returned %d, want %d", (unsigned)Before, (unsigned)After, Got, Want);
  }
  Expect (Name, Got == Want);
}

static void
TestRejectCounter (void)
{
  ExpectRejectCounter ("reject-counter-board-15-16", 15u, 16u, 1);
  ExpectRejectCounter ("reject-counter-unchanged", 15u, 15u, 0);
  ExpectRejectCounter ("reject-counter-jump", 15u, 17u, 0);
  ExpectRejectCounter ("reject-counter-wrap", UINT32_MAX, 0u, 0);
  ExpectRejectCounter ("reject-counter-pre-wrap", UINT32_MAX - 1u, UINT32_MAX, 1);
}

/* 坏地址提交的受理形态（vdecprobe_judge.h 的 VpBadAddrKind）：
   - 页错误行优先：有页错误行就是 PAGE_FAULT，不看别的读数；
   - 本步日志有 refused: 行就是 LOG_REFUSED；
   - 同进程同原因第 2 次拒收（日志被去重，没有 refused: 行）：0xE08 读成功、Reject 恰好 15 -> 16、Fail 与 Timeout
     都没动，仍是提交入口拒收（E08_REFUSED）；
   - 反例：0xE08 没读到、Reject 没增（或一次跳两格）、Fail 增加、Timeout 增加都判 MISSING（用例 FAIL）。 */
static void
ExpectBadAddrKind (const char *Name, int PageFault, int LogRefused, int E08Ok, uint32_t RejectBefore,
                   uint32_t RejectAfter, uint32_t FailBefore, uint32_t FailAfter, uint32_t TimeoutBefore,
                   uint32_t TimeoutAfter, int Want)
{
  int Got = VpBadAddrKind (PageFault, LogRefused, E08Ok, RejectBefore, RejectAfter, FailBefore, FailAfter,
                           TimeoutBefore, TimeoutAfter);

  g_why[0] = '\0';
  if (Got != Want) {
    Why ("VpBadAddrKind(page=%d, log=%d, e08=%d, reject %u->%u, fail %u->%u, timeout %u->%u) returned %d, want %d",
         PageFault, LogRefused, E08Ok, (unsigned)RejectBefore, (unsigned)RejectAfter, (unsigned)FailBefore,
         (unsigned)FailAfter, (unsigned)TimeoutBefore, (unsigned)TimeoutAfter, Got, Want);
  }
  Expect (Name, Got == Want);
}

static void
TestBadAddrKind (void)
{
  ExpectBadAddrKind ("badaddr-kind-page-fault", 1, 0, 1, 15u, 16u, 0u, 0u, 0u, 0u, VP_BAD_KIND_PAGE_FAULT);
  ExpectBadAddrKind ("badaddr-kind-page-fault-priority", 1, 1, 1, 15u, 16u, 0u, 0u, 0u, 0u, VP_BAD_KIND_PAGE_FAULT);
  ExpectBadAddrKind ("badaddr-kind-log-refused", 0, 1, 1, 15u, 15u, 0u, 0u, 0u, 0u, VP_BAD_KIND_LOG_REFUSED);
  ExpectBadAddrKind ("badaddr-kind-e08-refused-second", 0, 0, 1, 15u, 16u, 0u, 0u, 0u, 0u, VP_BAD_KIND_E08_REFUSED);
  ExpectBadAddrKind ("badaddr-kind-e08-not-read", 0, 0, 0, 15u, 16u, 0u, 0u, 0u, 0u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-reject-unchanged", 0, 0, 1, 15u, 15u, 0u, 0u, 0u, 0u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-reject-jump", 0, 0, 1, 15u, 17u, 0u, 0u, 0u, 0u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-reject-wrap", 0, 0, 1, UINT32_MAX, 0u, 0u, 0u, 0u, 0u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-fail-up", 0, 0, 1, 15u, 16u, 0u, 1u, 0u, 0u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-timeout-up", 0, 0, 1, 15u, 16u, 0u, 0u, 0u, 1u, VP_BAD_KIND_MISSING);
  ExpectBadAddrKind ("badaddr-kind-all-zero", 0, 0, 1, 0u, 0u, 0u, 0u, 0u, 0u, VP_BAD_KIND_MISSING);
}

/* -d3d11caps 的 caps_formats 与 caps_format_vp9p2 的判定（vdecprobe_judge.h 的 VpCapsFormatsOk、VpCapsVp9p2Ok）。
   读数取开发板实测：视频关掉（VideoEnable = 0）时四种格式的 CheckFormatSupport 输出 NV12 0x3a82c320、
   P010 0x2282c320、YUY2 0x22820320、AYUV 0x2282f320，VP9 profile 2 的三次 CheckVideoDecoderFormat 都回
   0x80070057；视频打开时 P010 为 0x2a82c320（其余三种同上），VP9 profile 2 只对 P010 为真。NV12 关掉时也带
   DECODER_OUTPUT（运行时按必需位置上），不判；P010 关掉时带这一位、打开时不带都应判失败。 */
static void
ExpectCapsFormats (const char *Name, const uint32_t Support[4], int ExpectNoVideo, int Want)
{
  int Got = 1;
  unsigned I;

  for (I = 0u; I < 4u; ++I) {
    if (VpCapsFormatsOk (I, 0, Support[I], ExpectNoVideo) == 0) {
      Got = 0;
    }
  }
  g_why[0] = '\0';
  if (Got != Want) {
    Why ("caps_formats judge returned %d, want %d (video off %d, support 0x%08x 0x%08x 0x%08x 0x%08x)", Got, Want,
         ExpectNoVideo, (unsigned)Support[0], (unsigned)Support[1], (unsigned)Support[2], (unsigned)Support[3]);
  }
  Expect (Name, Got == Want);
}

static void
TestCapsJudges (void)
{
  static const uint32_t BoardOff[4] = { 0x3a82c320u, 0x2282c320u, 0x22820320u, 0x2282f320u };
  static const uint32_t BoardOn[4] = { 0x3a82c320u, 0x2a82c320u, 0x22820320u, 0x2282f320u };
  static const uint32_t NoNv12[4] = { 0x3282c320u, 0x2a82c320u, 0x22820320u, 0x2282f320u };
  static const uint32_t NoNv12Off[4] = { 0x3282c320u, 0x2282c320u, 0x22820320u, 0x2282f320u };
  static const uint32_t Yuy2Dec[4] = { 0x3a82c320u, 0x2282c320u, 0x2a820320u, 0x2282f320u };
  static const long BoardOffHr[3] = { (long)0x80070057, (long)0x80070057, (long)0x80070057 };
  static const int BoardOffGot[3] = { -1, -1, -1 };
  static const long OkHr[3] = { 0, 0, 0 };
  static const int BoardOnGot[3] = { 0, 1, 0 };
  static const int Nv12Got[3] = { 1, 1, 0 };
  static const long OneOkHr[3] = { (long)0x80070057, 0, (long)0x80070057 };

  ExpectCapsFormats ("caps-formats-board-video-off", BoardOff, 1, 1);
  ExpectCapsFormats ("caps-formats-board-video-on", BoardOn, 0, 1);
  ExpectCapsFormats ("caps-formats-p010-decoder-output-while-off", BoardOn, 1, 0);
  ExpectCapsFormats ("caps-formats-p010-missing-while-on", BoardOff, 0, 0);
  ExpectCapsFormats ("caps-formats-nv12-missing-while-on", NoNv12, 0, 0);
  ExpectCapsFormats ("caps-formats-nv12-not-judged-while-off", NoNv12Off, 1, 1);
  ExpectCapsFormats ("caps-formats-yuy2-decoder-output-while-off", Yuy2Dec, 1, 0);
  Why ("the judge's answer differs from the one the test name describes");
  Expect ("caps-formats-call-failed", VpCapsFormatsOk (1u, (long)0x80070057, 0u, 1) == 0);
  Expect ("caps-formats-want-nv12-off-not-judged", VpCapsFormatsWant (0u, 1) == -1);
  Expect ("caps-formats-want-index-past-end", VpCapsFormatsWant (4u, 0) == 0);

  Expect ("caps-vp9p2-board-video-off", VpCapsVp9p2Ok (BoardOffHr, BoardOffGot, 1) == 1);
  Expect ("caps-vp9p2-board-video-on", VpCapsVp9p2Ok (OkHr, BoardOnGot, 0) == 1);
  Expect ("caps-vp9p2-answered-while-off", VpCapsVp9p2Ok (OneOkHr, BoardOffGot, 1) == 0);
  Expect ("caps-vp9p2-failed-while-on", VpCapsVp9p2Ok (BoardOffHr, BoardOffGot, 0) == 0);
  Expect ("caps-vp9p2-nv12-while-on", VpCapsVp9p2Ok (OkHr, Nv12Got, 0) == 0);
}

/* ---- D3D9 组的期望 GUID 表 ------------------------------------------------------------------------------------ */

/* 一份读数的五个字段。开发板实测：nodes 3、VideoEnable 1、Running 1、版本 2、104 字节
   （docs/video/platform/diagnostics/reference.md 的 VIDEO_STATE 一节，gpudiag state 的 video_jobs 一行是
   nodes 3）。VideoEnable = 0 的一行按同一份文档的说明取 nodes 1、Running 0。 */
static void
TestD3d9CapsWant (void)
{
  static const VPD9_VIDEOSTATE Board = { 104u, 2u, 3u, 1u, 1u };
  static const VPD9_VIDEOSTATE BoardV1 = { 64u, 1u, 2u, 1u, 1u };
  static const VPD9_VIDEOSTATE Nodes2 = { 104u, 2u, 2u, 1u, 1u };
  static const VPD9_VIDEOSTATE VideoOff = { 104u, 2u, 1u, 0u, 0u };
  static const VPD9_VIDEOSTATE NotRunning = { 104u, 2u, 3u, 1u, 0u };
  static const VPD9_VIDEOSTATE BadSize = { 64u, 2u, 3u, 1u, 1u };
  static const VPD9_VIDEOSTATE BadVersion = { 0u, 0u, 0u, 0u, 0u };   /* 读不到时的读数（全 0） */
  static const uint32_t All = VPD9_BIT (VPD9_PROFILE_H264) | VPD9_BIT (VPD9_PROFILE_HEVC_MAIN) |
                              VPD9_BIT (VPD9_PROFILE_HEVC_MAIN10) | VPD9_BIT (VPD9_PROFILE_VP9_P0) |
                              VPD9_BIT (VPD9_PROFILE_VP9_P2) | VPD9_BIT (VPD9_PROFILE_AV1);
  static const uint32_t NoAv1 = All & ~VPD9_BIT (VPD9_PROFILE_AV1);
  static const uint32_t NoHevc = All & ~(VPD9_BIT (VPD9_PROFILE_HEVC_MAIN) | VPD9_BIT (VPD9_PROFILE_HEVC_MAIN10));
  static const uint32_t NoH264 = All & ~VPD9_BIT (VPD9_PROFILE_H264);
  static const struct {
    const char *Name;
    unsigned    Profile;
    int         Nv12;
    int         P010;
    unsigned    Raw;
  } k_rows[VPD9_PROFILE_COUNT] = {
    { "h264", VPD9_PROFILE_H264, 1, 1, 2u },
    { "hevc-main", VPD9_PROFILE_HEVC_MAIN, 1, 0, 1u },
    { "hevc-main10", VPD9_PROFILE_HEVC_MAIN10, 0, 1, 1u },
    { "vp9-p0", VPD9_PROFILE_VP9_P0, 1, 0, 1u },
    { "vp9-p2", VPD9_PROFILE_VP9_P2, 0, 1, 1u },
    { "av1", VPD9_PROFILE_AV1, 1, 1, 1u },
  };
  uint32_t W = 0u;
  uint32_t O = 0u;
  unsigned I;

  Vpd9CapsWant (&Board, 1, 1, 1, &W, &O);
  Why ("board reading (nodes 3, both switches on, -expect-av1 on): want 0x%02x optional 0x%02x", (unsigned)W,
       (unsigned)O);
  Expect ("d3d9-caps-want-board-all", (W == All) && (O == 0u));

  Vpd9CapsWant (&Board, 1, 1, -1, &W, &O);
  Why ("-expect-av1 not given: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-av1-not-given", (W == NoAv1) && (O == VPD9_BIT (VPD9_PROFILE_AV1)));

  Vpd9CapsWant (&Board, 1, 1, 0, &W, &O);
  Why ("-expect-av1 off: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-av1-off", (W == NoAv1) && (O == 0u));

  Vpd9CapsWant (&Board, 0, 1, 1, &W, &O);
  Why ("-expect-h264 off: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-h264-off", (W == NoH264) && (O == 0u));

  Vpd9CapsWant (&Board, 1, 0, 1, &W, &O);
  Why ("-expect-hevc off: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-hevc-off", (W == NoHevc) && (O == 0u));

  Vpd9CapsWant (&BoardV1, 1, 1, 1, &W, &O);
  Why ("version 1 reading (64 bytes, nodes 2): want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-version1-no-av1", (W == NoAv1) && (O == 0u));

  Vpd9CapsWant (&Nodes2, 1, 1, 1, &W, &O);
  Why ("nodes 2, -expect-av1 on: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-nodes2-no-av1", (W == NoAv1) && (O == 0u));

  Vpd9CapsWant (&VideoOff, 1, 1, 1, &W, &O);
  Why ("VideoEnable 0: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-video-off", (W == 0u) && (O == 0u));

  Vpd9CapsWant (&NotRunning, 1, 1, 1, &W, &O);
  Why ("Running 0: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-not-running", (W == 0u) && (O == 0u));

  Vpd9CapsWant (&BadSize, 1, 1, 1, &W, &O);
  Why ("version 2 with 64 bytes: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-bad-size", (W == 0u) && (O == 0u));

  Vpd9CapsWant (&BadVersion, 1, 1, 1, &W, &O);
  Why ("version 0: want 0x%02x optional 0x%02x", (unsigned)W, (unsigned)O);
  Expect ("d3d9-caps-want-bad-version", (W == 0u) && (O == 0u));

  for (I = 0u; I < (unsigned)VPD9_PROFILE_COUNT; I++) {
    char Name[64];

    snprintf (Name, sizeof (Name), "d3d9-caps-row-%s", k_rows[I].Name);
    Why ("%s reports NV12=%d P010=%d ConfigBitstreamRaw=%u, want NV12=%d P010=%d raw=%u", k_rows[I].Name,
         Vpd9ProfileNv12 (k_rows[I].Profile), Vpd9ProfileP010 (k_rows[I].Profile),
         Vpd9ProfileConfigRaw (k_rows[I].Profile), k_rows[I].Nv12, k_rows[I].P010, k_rows[I].Raw);
    Expect (Name, (Vpd9ProfileNv12 (k_rows[I].Profile) == k_rows[I].Nv12) &&
                  (Vpd9ProfileP010 (k_rows[I].Profile) == k_rows[I].P010) &&
                  (Vpd9ProfileConfigRaw (k_rows[I].Profile) == k_rows[I].Raw));
  }
  Why ("a profile index outside the table has no name");
  Expect ("d3d9-caps-row-name-past-end", strcmp (Vpd9ProfileName ((unsigned)VPD9_PROFILE_COUNT), "?") == 0);
}

/* ---- 不给 -expect-av1 时按节点元数据推 AV1 期望 ---------------------------------------------------------------- */

/* 节点表取开发板实测：内核日志 vdec: nodes 一行括号里的节点名，节点元数据的名字就是这些串；引擎类型解码为 2、
   编码为 3。四种开关组合各一行，另加一行名字对而引擎类型不符。 */
static void
TestAv1ExpectFromNodes (void)
{
  static const VPD_NODE AllOn[3] = { { "VDPU381", 2u }, { "VDPU981", 2u }, { "VEPU580", 3u } };
  static const VPD_NODE Av1OffEncOn[2] = { { "VDPU381", 2u }, { "VEPU580", 3u } };
  static const VPD_NODE Av1OnEncOff[2] = { { "VDPU381", 2u }, { "VDPU981", 2u } };
  static const VPD_NODE WrongEngine[1] = { { "VDPU981", 3u } };

  Why ("nodes VDPU381/2, VDPU981/2, VEPU580/3 (board, VideoAv1=1 VideoEnc=1): AV1 must be expected");
  Expect ("av1-expect-board-all-on", VpAv1ExpectFromNodes (AllOn, 3u) == 1);
  Why ("nodes VDPU381/2, VEPU580/3 (board, VideoAv1=0 VideoEnc=1, also three nodes): AV1 must not be expected");
  Expect ("av1-expect-board-av1-off-enc-on", VpAv1ExpectFromNodes (Av1OffEncOn, 2u) == 0);
  Why ("nodes VDPU381/2, VDPU981/2 (board, VideoAv1=1 VideoEnc=0): AV1 must be expected");
  Expect ("av1-expect-board-av1-on-enc-off", VpAv1ExpectFromNodes (Av1OnEncOff, 2u) == 1);
  Why ("no video node (board, VideoEnable=0, nodes 1): AV1 must not be expected");
  Expect ("av1-expect-board-video-off", VpAv1ExpectFromNodes (NULL, 0u) == 0);
  Why ("node VDPU981 with engine type 3 (VIDEO_ENCODE): AV1 must not be expected");
  Expect ("av1-expect-wrong-engine", VpAv1ExpectFromNodes (WrongEngine, 1u) == 0);
}

/* ---- D3D9 组对 GetDecoderDeviceGuids 结果的判定 ----------------------------------------------------------------- */

/* 0x80004005 取开发板实测：VideoEnable=0 时驱动对 GETDECODEGUIDCOUNT 回 0 个，D3D9 运行时自己返回 E_FAIL。 */
static void
TestD3d9GuidsJudge (void)
{
  Why ("nothing expected, hr=0x80004005 (board): d9_caps_guids passes and the list items skip");
  Expect ("d3d9-guids-none-efail-board", Vpd9GuidsJudge (1, (long)0x80004005, 0u) == VPD9_GUIDS_NONE);
  Why ("nothing expected, hr=0 count=0: d9_caps_guids passes and the list items skip");
  Expect ("d3d9-guids-none-empty", Vpd9GuidsJudge (1, 0L, 0u) == VPD9_GUIDS_NONE);
  Why ("profiles expected, hr=0x80004005: the call failure is a failure");
  Expect ("d3d9-guids-expected-efail", Vpd9GuidsJudge (0, (long)0x80004005, 0u) == VPD9_GUIDS_FAIL);
}

/* ---- -d3d9mf 的读回几何 --------------------------------------------------------------------------------------- */

/* 表面描述的宽高取自系统解码器建出来的表面：电脑实测 320×240 的码流给出 320×240 的表面，
   `-d3d11mf` 的纹理则是 320×256（对齐到 64 行），两种都按描述尺寸读；另按 64×64、66×66、
   176×144、1920×1080 与 4096×2304 各一例；表面比逻辑尺寸小时读不回来。 */
static void
TestD3d9MfReadGeom (void)
{
  static const struct {
    const char *Name;
    unsigned    W;
    unsigned    H;
    unsigned    DescW;
    unsigned    DescH;
    int         Ok;
    unsigned    ChromaRow;
  } k_rows[] = {
    { "desktop-320x240", 320u, 240u, 320u, 256u, 1, 256u },
    { "logical-320x240", 320u, 240u, 320u, 240u, 1, 240u },
    { "64x64", 64u, 64u, 64u, 64u, 1, 64u },
    { "66x66", 66u, 66u, 66u, 80u, 1, 80u },
    { "176x144", 176u, 144u, 176u, 192u, 1, 192u },
    { "1080p", 1920u, 1080u, 1920u, 1088u, 1, 1088u },
    { "4096x2304", 4096u, 2304u, 4096u, 2304u, 1, 2304u },
    { "short", 320u, 240u, 320u, 239u, 0, 0u },
    { "narrow", 320u, 240u, 319u, 256u, 0, 0u },
    { "zero-height", 320u, 240u, 320u, 0u, 0, 0u },
    { "zero-width", 320u, 240u, 0u, 256u, 0, 0u },
  };
  unsigned I;

  for (I = 0u; I < (unsigned)(sizeof (k_rows) / sizeof (k_rows[0])); I++) {
    char     Name[64];
    unsigned Row = 12345u;
    int      Ok;

    snprintf (Name, sizeof (Name), "d3d9-mf-geom-%s", k_rows[I].Name);
    Ok = Vpd9MfReadGeom (k_rows[I].W, k_rows[I].H, k_rows[I].DescW, k_rows[I].DescH, &Row);
    Why ("%ux%u on a %ux%u surface reads back %d, chroma row %u", k_rows[I].W, k_rows[I].H, k_rows[I].DescW,
         k_rows[I].DescH, Ok, Row);
    Expect (Name, (Ok == k_rows[I].Ok) && (Row == k_rows[I].ChromaRow));
  }
}

/* -av1fault 两项的判定名与期望（VpaFaultVerdict、VpaFaultExpectOk）。开发板实测：
   - badaddr（输出地址 0xFFC00000）：job done (fail)、av1 fail 72->73、swreg1 = 0x00002109、没有 AV1 页错误行。
     起点的探针只认页错误行，判 FAIL；修后按总线错误（bit13）判通过。
   - hwtimeout：提交落在引擎 1 复位期间，驱动按"只报完成"受理，没有 job done 行，av1 fail 74->74、timeout 0->0。
     起点判 "unknown"；修后判名 "skipped"，仍不符合期望（这一帧没有执行），由重建后等复位完成避免。 */
static void
TestAv1FaultVerdict (void)
{
  const char *V;
  int         Ok = 1;

  g_why[0] = '\0';
  /* 判定名：有 job done 行时取它；没有时按计数差推 */
  V = VpaFaultVerdict ("fail", 72u, 73u, 0u, 0u);
  if (strcmp (V, "fail") != 0) { Why ("job line fail -> %s", V); Ok = 0; }
  V = VpaFaultVerdict ("page fault", 0u, 0u, 0u, 0u);
  if (strcmp (V, "page fault") != 0) { Why ("job line page fault -> %s", V); Ok = 0; }
  V = VpaFaultVerdict (NULL, 72u, 73u, 0u, 0u);
  if (strcmp (V, "fail") != 0) { Why ("fail counter 72->73 -> %s", V); Ok = 0; }
  V = VpaFaultVerdict ("", 5u, 5u, 1u, 2u);
  if (strcmp (V, "timeout") != 0) { Why ("timeout counter 1->2 -> %s", V); Ok = 0; }
  V = VpaFaultVerdict (NULL, 74u, 74u, 0u, 0u);
  if (strcmp (V, "skipped") != 0) { Why ("board hwtimeout: counters unchanged -> %s, want skipped", V); Ok = 0; }
  Expect ("av1-fault-verdict-name", Ok);

  Ok = 1;
  g_why[0] = '\0';
  /* badaddr：开发板实测 fail + 0x00002109 通过；页错误行或判 page fault 通过；fail 但没有 bit13、skipped 不通过 */
  if (VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "fail", 0x00002109u, 0) != 1) {
    Why ("board badaddr: fail with swreg1 0x00002109 is not accepted"); Ok = 0;
  }
  if (VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "fail", 0x00001000u, 1) != 1 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "page fault", 0u, 0) != 1) {
    Why ("badaddr: a page fault line or verdict is not accepted"); Ok = 0;
  }
  /* 驱动在提交入口拒绝没有映射的地址（原因码 12）：判 "refused" 也算这一项成立 */
  if (VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "refused", 0u, 0) != 1 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "refused", 0x00002109u, 0) != 1) {
    Why ("badaddr: a refused submission (reason 12) is not accepted"); Ok = 0;
  }
  if (VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "fail", 0x00010109u, 0) != 0 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "done", 0x00001109u, 0) != 0 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, "skipped", 0x00002109u, 0) != 0 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_BADADDR, NULL, 0x00002109u, 1) != 0) {
    Why ("badaddr: fail without bit13, done, skipped (stale last 0x2109) or no verdict is accepted"); Ok = 0;
  }
  Expect ("av1-fault-expect-badaddr", Ok);

  Ok = 1;
  g_why[0] = '\0';
  /* hwtimeout：timeout 或 fail 通过；开发板上的 skipped 与 done 不通过；未知的项号不通过 */
  if (VpaFaultExpectOk (VPA_FAULT_CASE_HWTIMEOUT, "timeout", 0x00041109u, 0) != 1 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_HWTIMEOUT, "fail", 0x00002109u, 0) != 1) {
    Why ("hwtimeout: timeout or fail is not accepted"); Ok = 0;
  }
  if (VpaFaultExpectOk (VPA_FAULT_CASE_HWTIMEOUT, "skipped", 0x00002109u, 0) != 0 ||
      VpaFaultExpectOk (VPA_FAULT_CASE_HWTIMEOUT, "done", 0x00001109u, 0) != 0 ||
      VpaFaultExpectOk (2u, "fail", 0x00002109u, 1) != 0) {
    Why ("hwtimeout: skipped, done or an unknown case is accepted"); Ok = 0;
  }
  Expect ("av1-fault-expect-hwtimeout", Ok);
}

/* 提交侧检查的拒绝行（VpaRefusedLine）：只认带 refused: 与 has no mapping in the process's 的行，地址按写表里的
   32 位值比（十六进制大小写都认），pid 由调用方给时不符即不认。 */
static void
TestAv1RefusedLine (void)
{
  const char *k_hit =
    "W vdec: submit 3 refused: pid 0000000000000EBC ctx FFFFCC8F0B8BCF40 entry 7 reg 0x1B0 iova 0x300000 has no "
    "mapping in the process's vdec page table (the unit can only reach what that 4 GiB directory covers); the job "
    "fails instead of reading unmapped memory";
  const char *k_upper =
    "W vdec: submit 4 refused: pid 0000000000000EBC ctx FFFFCC8F0B8BCF40 entry 4 reg 0x134 iova 0xFFC00000 has no "
    "mapping in the process's venc page table";
  int         Ok = 1;

  g_why[0] = '\0';
  if (VpaRefusedLine (k_hit, 0x300000u, NULL) != 1) { Why ("lowercase hex address not accepted"); Ok = 0; }
  if (VpaRefusedLine (k_upper, 0xFFC00000u, NULL) != 1) { Why ("uppercase hex address not accepted"); Ok = 0; }
  if (VpaRefusedLine (k_hit, 0x300000u, "0EBC") != 1) { Why ("a line whose pid text is present is not accepted"); Ok = 0; }
  if (VpaRefusedLine (k_hit, 0x300001u, NULL) != 0) { Why ("a different address is accepted"); Ok = 0; }
  if (VpaRefusedLine (k_hit, 0x300000u, "0AAA") != 0) { Why ("a different pid text is accepted"); Ok = 0; }
  if (VpaRefusedLine ("vdec: submit 3 refused: pid 0EBC ctx 0 entry 1 reg 0x1B0 iova 0x300000 iova out of range",
                      0x300000u, NULL) != 0) {
    Why ("a refusal line without the shadow mapping text is accepted"); Ok = 0;
  }
  if (VpaRefusedLine ("vdec: page fault group 0 addr 0x300000 write", 0x300000u, NULL) != 0) {
    Why ("a page fault line is taken for a refusal"); Ok = 0;
  }
  if (VpaRefusedLine (NULL, 0x300000u, NULL) != 0) { Why ("NULL is accepted"); Ok = 0; }
  Expect ("av1-fault-refused-line", Ok);
}

/* 计划里每个上下文每帧的引擎串：按帧号从 0 起逐位写引擎号（0 = vdec0，1 = vdec1）。 */
static void
McoreEngineText (const uint32_t *Engines, uint32_t Frames, char *Text, size_t Cap)
{
  uint32_t I;

  for (I = 0u; (I < Frames) && (I < VPM_FRAMES_MAX) && ((size_t)I + 1u < Cap); I++) {
    Text[I] = (Engines[I] == 0u) ? '0' : '1';
  }
  Text[I] = '\0';
}

/* 计划：两核组六次运行的段长与次序（-mcore 的运行 1～6），先手整段重复到不少于 LeadJobs 个作业。
   期望值取自参考脚本 plan_ref.py 的输出 plan_ref.txt：遍数、两个引擎的启动数与每个上下文每帧的
   引擎。先手的每一帧都进引擎 0，后手的每一帧都进引擎 1。 */
static void
TestMcorePlan (void)
{
  static const struct {
    const char *Order;
    uint32_t    FramesA;
    uint32_t    FramesB;
  } k_runs[] = {
    { "AB", 3u, 3u },
    { "BA", 3u, 3u },
    { "AB", 3u, 4u },
    { "AB", 8u, 8u },
    { "BA", 8u, 8u },
    { "AB", 6u, 8u }
  };
  static const uint32_t k_passes64[] = { 22u, 22u, 22u, 8u, 8u, 11u };
  static const uint32_t k_start64[][2] = { { 66u, 3u }, { 66u, 3u }, { 66u, 4u }, { 64u, 8u }, { 64u, 8u }, { 66u, 8u } };
  VPM_PLAN   Plan;
  char       Text[VPM_FRAMES_MAX + 1];
  int        Ok = 1;
  unsigned   R;
  uint32_t   F;

  g_why[0] = '\0';
  for (R = 0u; R < (unsigned)(sizeof (k_runs) / sizeof (k_runs[0])); R++) {
    if (VpmSchedule (k_runs[R].Order, k_runs[R].FramesA, k_runs[R].FramesB, 64u, &Plan) == 0) {
      Why ("run %u: the order %s was refused", R + 1u, k_runs[R].Order);
      Ok = 0;
      continue;
    }
    if ((Plan.Passes != k_passes64[R]) || (Plan.Starts[0] != k_start64[R][0]) ||
        (Plan.Starts[1] != k_start64[R][1])) {
      Why ("run %u: passes %u, starts %u + %u; expected %u and %u + %u", R + 1u, (unsigned)Plan.Passes,
           (unsigned)Plan.Starts[0], (unsigned)Plan.Starts[1], (unsigned)k_passes64[R],
           (unsigned)k_start64[R][0], (unsigned)k_start64[R][1]);
      Ok = 0;
      continue;
    }
    for (F = 0u; F < k_runs[R].FramesA; F++) {
      uint32_t Want = (k_runs[R].Order[0] == 'A') ? 0u : 1u;

      if (Plan.EngineA[F] != Want) {
        Why ("run %u: A frame %u on engine %u, expected %u", R + 1u, (unsigned)F, (unsigned)Plan.EngineA[F],
             (unsigned)Want);
        Ok = 0;
      }
    }
    for (F = 0u; F < k_runs[R].FramesB; F++) {
      uint32_t Want = (k_runs[R].Order[0] == 'B') ? 0u : 1u;

      if (Plan.EngineB[F] != Want) {
        Why ("run %u: B frame %u on engine %u, expected %u", R + 1u, (unsigned)F, (unsigned)Plan.EngineB[F],
             (unsigned)Want);
        Ok = 0;
      }
    }
    if ((Plan.EngineA[k_runs[R].FramesA] != VPM_ENGINE_NONE) ||
        (Plan.EngineB[k_runs[R].FramesB] != VPM_ENGINE_NONE)) {
      Why ("run %u: frame %u of A or frame %u of B has an engine; expected none", R + 1u,
           (unsigned)k_runs[R].FramesA, (unsigned)k_runs[R].FramesB);
      Ok = 0;
    }
  }
  Expect ("mcore-plan-lead-64", Ok);

  /* LeadJobs 为 1 时每一段都只提交一遍；启动数是先手段长与后手段长。 */
  Ok = 1;
  g_why[0] = '\0';
  for (R = 0u; R < (unsigned)(sizeof (k_runs) / sizeof (k_runs[0])); R++) {
    uint32_t LeadFrames = (k_runs[R].Order[0] == 'A') ? k_runs[R].FramesA : k_runs[R].FramesB;
    uint32_t NextFrames = (k_runs[R].Order[0] == 'A') ? k_runs[R].FramesB : k_runs[R].FramesA;

    if (VpmSchedule (k_runs[R].Order, k_runs[R].FramesA, k_runs[R].FramesB, 1u, &Plan) == 0) {
      Why ("run %u: the order %s was refused", R + 1u, k_runs[R].Order);
      Ok = 0;
      continue;
    }
    if ((Plan.Passes != 1u) || (Plan.Starts[0] != LeadFrames) || (Plan.Starts[1] != NextFrames)) {
      Why ("run %u: passes %u, starts %u + %u; expected 1 and %u + %u", R + 1u, (unsigned)Plan.Passes,
           (unsigned)Plan.Starts[0], (unsigned)Plan.Starts[1], (unsigned)LeadFrames, (unsigned)NextFrames);
      Ok = 0;
    }
  }
  Expect ("mcore-plan-lead-1", Ok);

  /* 次序 AB：A 的三帧都进引擎 0、B 的三帧都进引擎 1；第四帧是 VPM_ENGINE_NONE。 */
  Ok = 1;
  g_why[0] = '\0';
  if (VpmSchedule ("AB", 3u, 3u, 64u, &Plan) == 0) {
    Why ("the order AB was refused");
    Ok = 0;
  } else {
    McoreEngineText (Plan.EngineA, 3u, Text, sizeof (Text));
    if (strcmp (Text, "000") != 0) {
      Why ("A on engines %s, expected 000", Text);
      Ok = 0;
    }
    McoreEngineText (Plan.EngineB, 3u, Text, sizeof (Text));
    if (strcmp (Text, "111") != 0) {
      Why ("B on engines %s, expected 111", Text);
      Ok = 0;
    }
    if (Plan.EngineA[3] != VPM_ENGINE_NONE) {
      Why ("A frame 3 has engine %u, expected VPM_ENGINE_NONE", (unsigned)Plan.EngineA[3]);
      Ok = 0;
    }
  }
  Expect ("mcore-plan-engines-ab", Ok);

  /* 次序 BA：B 的三帧都进引擎 0、A 的三帧都进引擎 1。 */
  Ok = 1;
  g_why[0] = '\0';
  if (VpmSchedule ("BA", 3u, 3u, 64u, &Plan) == 0) {
    Why ("the order BA was refused");
    Ok = 0;
  } else {
    McoreEngineText (Plan.EngineB, 3u, Text, sizeof (Text));
    if (strcmp (Text, "000") != 0) {
      Why ("B on engines %s, expected 000", Text);
      Ok = 0;
    }
    McoreEngineText (Plan.EngineA, 3u, Text, sizeof (Text));
    if (strcmp (Text, "111") != 0) {
      Why ("A on engines %s, expected 111", Text);
      Ok = 0;
    }
  }
  Expect ("mcore-plan-engines-ba", Ok);

  /* 次序只接受 "AB" 与 "BA"：其余回 0 并把计划清空。 */
  Ok = 1;
  g_why[0] = '\0';
  {
    static const char *const k_bad[3] = { "AA", NULL, "ab" };
    unsigned B;

    for (B = 0u; B < 3u; B++) {
      memset (&Plan, 0x5A, sizeof (Plan));
      if (VpmSchedule (k_bad[B], 3u, 3u, 64u, &Plan) != 0) {
        Why ("order %s was accepted", (k_bad[B] != NULL) ? k_bad[B] : "<missing>");
        Ok = 0;
        continue;
      }
      if ((Plan.Passes != 0u) || (Plan.Starts[0] != 0u) || (Plan.Starts[1] != 0u) ||
          (Plan.EngineA[0] != VPM_ENGINE_NONE) || (Plan.EngineB[0] != VPM_ENGINE_NONE)) {
        Why ("order %s: the plan was not cleared (passes %u, starts %u + %u)", (k_bad[B] != NULL) ? k_bad[B] : "<missing>",
             (unsigned)Plan.Passes, (unsigned)Plan.Starts[0], (unsigned)Plan.Starts[1]);
        Ok = 0;
      }
    }
  }
  Expect ("mcore-plan-refused", Ok);
}

/* 先手段长与作业数算遍数：至少一遍，段长为 0 时为 0（这一段没有帧，不提交）。 */
static void
TestMcoreLeadPasses (void)
{
  static const struct {
    uint32_t Jobs;
    uint32_t Frames;
    uint32_t Passes;
  } k_cases[] = {
    { 64u, 3u, 22u },
    { 64u, 8u, 8u },
    { 64u, 6u, 11u },
    { 1u, 3u, 1u },
    { 3u, 3u, 1u },
    { 4u, 3u, 2u },
    { 512u, 8u, 64u },
    { 64u, 0u, 0u },
    { 0u, 3u, 1u }
  };
  unsigned I;
  int      Ok = 1;

  g_why[0] = '\0';
  for (I = 0u; I < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    uint32_t Passes = VpmLeadPasses (k_cases[I].Jobs, k_cases[I].Frames);

    if (Passes != k_cases[I].Passes) {
      Why ("%u job(s) over %u frame(s): %u pass(es), expected %u", (unsigned)k_cases[I].Jobs,
           (unsigned)k_cases[I].Frames, (unsigned)Passes, (unsigned)k_cases[I].Passes);
      Ok = 0;
    }
  }
  Expect ("mcore-lead-passes", Ok);
}

/* 同一段的输出面号互不相同：六次运行用到的四段 H.264 与三段 HEVC 各一组。
   H.264 的表面号按计划生成的规则（段内第 n 帧用 SurfaceFirst + n，这里 SurfaceFirst 为 0），
   帧数取自向量表；HEVC 的表面号直接取向量头里每帧的 CurrPic.Index7Bits。 */
static void
TestMcoreSurfaces (void)
{
  static const char *const k_h264[4] = { "main", "high", "baseline", "main-b" };
  static const char *const k_hevc[3] = { "hevc-main-320x240", "hevc-main-1280x720", "hevc-main10-320x240" };
  uint32_t Index[VPM_FRAMES_MAX];
  int      Ok = 1;
  unsigned I;
  uint32_t F;

  g_why[0] = '\0';
  for (I = 0u; I < 4u; I++) {
    const VDV_SEGMENT *Seg = NULL;
    uint32_t           S;

    for (S = 0u; S < VDV_SEGMENT_COUNT; S++) {
      if (strcmp (k_vdv_segments[S].Name, k_h264[I]) == 0) {
        Seg = &k_vdv_segments[S];
      }
    }
    if (Seg == NULL) {
      Why ("%s is not in the H.264 vector table", k_h264[I]);
      Ok = 0;
      continue;
    }
    memset (Index, 0, sizeof (Index));
    for (F = 0u; (F < Seg->FrameCount) && (F < VPM_FRAMES_MAX); F++) {
      Index[F] = F;
    }
    if (VpmSurfacesUnique (Index, Seg->FrameCount, NULL) == 0) {
      Why ("%s: the planned output surfaces are not all different", k_h264[I]);
      Ok = 0;
    }
  }
  for (I = 0u; I < 3u; I++) {
    const VDVH_SEGMENT *Seg = NULL;
    uint32_t            S;

    for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
      if (strcmp (k_vdvh_segments[S].Name, k_hevc[I]) == 0) {
        Seg = &k_vdvh_segments[S];
      }
    }
    if (Seg == NULL) {
      Why ("%s is not in the HEVC vector table", k_hevc[I]);
      Ok = 0;
      continue;
    }
    memset (Index, 0, sizeof (Index));
    for (F = 0u; (F < Seg->FrameCount) && (F < VPM_FRAMES_MAX); F++) {
      DXVA_PicParams_HEVC Pic;

      memcpy (&Pic, Seg->Frames[F].PicParams, sizeof (Pic));
      Index[F] = (uint32_t)Pic.CurrPic.Index7Bits;
    }
    {
      uint32_t Dup = 0u;

      if (VpmSurfacesUnique (Index, Seg->FrameCount, &Dup) == 0) {
        Why ("%s: frame %u writes surface %u again", k_hevc[I], (unsigned)Dup, (unsigned)Index[Dup]);
        Ok = 0;
      }
    }
  }
  Expect ("mcore-surfaces-unique", Ok);

  /* 设想值：{0,1,0} 的第 2 帧与第 0 帧同号。 */
  g_why[0] = '\0';
  {
    static const uint32_t k_dup[3] = { 0u, 1u, 0u };
    uint32_t              Dup = 0xFFu;
    int                   Good = VpmSurfacesUnique (k_dup, 3u, &Dup);

    if ((Good != 0) || (Dup != 2u)) {
      Why ("{0,1,0}: returned %d, the first repeat is frame %u; expected 0 and 2", Good, (unsigned)Dup);
      Ok = 0;
    } else {
      Ok = 1;
    }
  }
  Expect ("mcore-surfaces-dup", Ok);
}

/* -mcorelead 的作业数：整数 1～512 收，其余拒；拒绝时把输入原文写进原因。 */
static void
TestMcoreLeadJobs (void)
{
  static const struct {
    const char *Text;
    const char *Name;
    uint32_t    Jobs;
    int         Accepted;
  } Cases[] = {
    { "64",     "mcorelead-64",         64u,  1 },
    { "1",      "mcorelead-1",          1u,   1 },
    { "512",    "mcorelead-512",        512u, 1 },
    { "0",      "mcorelead-zero",       0u,   0 },
    { "513",    "mcorelead-513",        0u,   0 },
    { "-1",     "mcorelead-negative",   0u,   0 },
    { "6x",     "mcorelead-text",       0u,   0 },
    { "",       "mcorelead-empty",      0u,   0 },
    { NULL,     "mcorelead-missing",    0u,   0 }
  };
  unsigned I;

  for (I = 0u; I < (sizeof (Cases) / sizeof (Cases[0])); I++) {
    uint32_t Jobs = 0xDEADBEEFu;
    int      Accepted = VpmParseLeadJobs (Cases[I].Text, &Jobs);
    int      Ok = (Accepted == Cases[I].Accepted) &&
                  ((Cases[I].Accepted == 0) || (Jobs == Cases[I].Jobs));

    g_why[0] = '\0';
    if (Ok == 0) {
      Why ("input \"%s\": accepted=%d jobs=%u", (Cases[I].Text != NULL) ? Cases[I].Text : "<missing>", Accepted,
           (unsigned)Jobs);
    }
    Expect (Cases[I].Name, Ok);
  }
}

/* 两核组读的 VIDEO_STATE 字段与共享头的布局一致：程序按字段名取，这里核对单测与参考脚本用的
   偏移在同一版结构上。结构的总长跟随共享头的当前版本（第 11 版之后的各版只在尾部追加段、不改动前面的
   偏移：第 10 版 1400 字节、第 9 版 1352 字节、第 8 版 1240 字节）；两核组读的字段都在第 6 版的
   392 字节之内，偏移不随版本变。 */
static void
TestMcoreLayout (void)
{
  int Ok = 1;

  g_why[0] = '\0';
#if defined(RKGPU_VIDEO_STATE_SIZE_V10)
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V10);
#elif defined(RKGPU_VIDEO_STATE_SIZE_V9)
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V9);
#else
  Ok = Ok && ExpectU32 ("sizeof(rkgpu_video_state)", (uint32_t)sizeof (rkgpu_video_state),
                        RKGPU_VIDEO_STATE_SIZE_V8);
#endif
  Ok = Ok && ExpectU32 ("offsetof Size", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Size), 0u);
  Ok = Ok && ExpectU32 ("offsetof Version", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Version), 4u);
  Ok = Ok && ExpectU32 ("offsetof Start", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Start), 28u);
  Ok = Ok && ExpectU32 ("offsetof Fail", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Fail), 36u);
  Ok = Ok && ExpectU32 ("offsetof Timeout", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Timeout), 40u);
  Ok = Ok && ExpectU32 ("offsetof VdecNode", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, VdecNode), 144u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Start", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Start), 272u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Fail", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Fail), 280u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Timeout", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Timeout), 284u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Reset", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Reset), 288u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Fault", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Fault), 296u);
  Ok = Ok && ExpectU32 ("offsetof Vd1Node", (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, Vd1Node), 304u);
  Ok = Ok && ExpectU32 ("offsetof DecMcNodeInflightMax",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, DecMcNodeInflightMax), 360u);
  Ok = Ok && ExpectU32 ("offsetof DecMcPairStart",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, DecMcPairStart), 364u);
  Ok = Ok && ExpectU32 ("offsetof DecMcOrderHeld",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, DecMcOrderHeld), 368u);
  Ok = Ok && ExpectU32 ("offsetof DecMcOrderHeldMax",
                        (uint32_t)RKGPU_W_OFFSETOF (rkgpu_video_state, DecMcOrderHeldMax), 372u);
  Expect ("mcore-layout", Ok);
}

/* 一份版本 6 的读数：两个解码引擎都在节点 1。用例只改它关心的字段。 */
static void
McoreState (rkgpu_video_state *St)
{
  memset (St, 0, sizeof (*St));
  St->Size = (uint32_t)sizeof (rkgpu_video_state);
  St->Version = RKGPU_VIDEO_STATE_VERSION;
  St->Nodes = 2u;
  St->VideoEnable = 1u;
  St->Running = 1u;
  St->VdecNode = 1u;
  St->Vd1Node = 1u;
}

/* 前置判定（真实输入）：开发板实测的第 4 版读数——Size 168、Version 4、Nodes 2、VdecNode 1
   （开发板实测：`video_jobs` 一行写 `nodes 2`，`video_jobs_inflight` 一行写 vdec0 在节点 1，
   后一行只在读到第 4 版时打印）。版本 4 里没有 vdec1 与两核调度的字段，整组 SKIP，原因写
   版本 4 与 168 字节。 */
static void
TestMcorePrecheckBoard (void)
{
  rkgpu_video_state St;
  VPM_PRECHECK      Pc;
  int               Ok = 1;

  memset (&St, 0, sizeof (St));
  St.Size = 168u;
  St.Version = 4u;
  St.Nodes = 2u;
  St.VdecNode = 1u;
  VpmPrecheck (&St, &Pc);
  g_why[0] = '\0';
  Ok = Ok && ExpectU32 ("board state action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_SKIP);
  Ok = Ok && ExpectU32 ("board state reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_VERSION);
  Ok = Ok && ExpectU32 ("board state version", Pc.Arg0, 4u);
  Ok = Ok && ExpectU32 ("board state size", Pc.Arg1, 168u);
  Expect ("mcore-precheck-board-v4", Ok);
}

/* 前置判定：参考脚本 mcore_probe_ref.py 第 3 节的解码一侧五行（版本 5、版本 6 而长度 264、
   Vd1Node 为 0、Vd1Node 2 而 VdecNode 1，另加正常的一份）。 */
static void
TestMcorePrecheck (void)
{
  rkgpu_video_state St;
  VPM_PRECHECK      Pc;
  int               Ok = 1;

  g_why[0] = '\0';
  McoreState (&St);
  VpmPrecheck (&St, &Pc);
  Ok = Ok && ExpectU32 ("version 6 action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_RUN);
  Ok = Ok && ExpectU32 ("version 6 reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_NONE);

  McoreState (&St);
  St.Version = 5u;
  St.Size = 264u;
  VpmPrecheck (&St, &Pc);
  Ok = Ok && ExpectU32 ("version 5 action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_SKIP);
  Ok = Ok && ExpectU32 ("version 5 reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_VERSION);
  Ok = Ok && ExpectU32 ("version 5 version", Pc.Arg0, 5u);
  Ok = Ok && ExpectU32 ("version 5 size", Pc.Arg1, 264u);

  McoreState (&St);
  St.Version = RKGPU_VIDEO_STATE_VERSION_6;
  St.Size = 264u;
  VpmPrecheck (&St, &Pc);
  Ok = Ok && ExpectU32 ("short version 6 action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_SKIP);
  Ok = Ok && ExpectU32 ("short version 6 reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_VERSION);
  Ok = Ok && ExpectU32 ("short version 6 version", Pc.Arg0, 6u);
  Ok = Ok && ExpectU32 ("short version 6 size", Pc.Arg1, 264u);

  McoreState (&St);
  St.Vd1Node = 0u;
  VpmPrecheck (&St, &Pc);
  Ok = Ok && ExpectU32 ("Vd1Node 0 action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_SKIP);
  Ok = Ok && ExpectU32 ("Vd1Node 0 reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_NO_SECOND);

  McoreState (&St);
  St.Vd1Node = 2u;
  VpmPrecheck (&St, &Pc);
  Ok = Ok && ExpectU32 ("Vd1Node 2 action", (uint32_t)Pc.Action, (uint32_t)VPM_PRE_FAIL);
  Ok = Ok && ExpectU32 ("Vd1Node 2 reason", (uint32_t)Pc.Why, (uint32_t)VPM_PRE_WHY_NODE_DIFF);
  Ok = Ok && ExpectU32 ("Vd1Node 2 second", Pc.Arg0, 2u);
  Ok = Ok && ExpectU32 ("Vd1Node 2 primary", Pc.Arg1, 1u);
  Expect ("mcore-precheck-script", Ok);
}

/* 按次运行的判定：参考脚本第 4 节的五行（好的一次、两段都进引擎 0、没有成对的启动、vdec1
   的故障、vdec0 多一次失败）。期望的启动数是运行 1 的 3 + 3。 */
static void
TestMcoreRunVerdict (void)
{
  rkgpu_video_state Before;
  rkgpu_video_state After;
  VPM_RUN           V;
  int               Ok = 1;

  g_why[0] = '\0';
  McoreState (&Before);
  Before.Start = 100u;
  Before.Vd1Start = 7u;
  Before.DecMcPairStart = 2u;
  Before.Fail = 1u;

  After = Before;
  After.Start = 103u;
  After.Vd1Start = 10u;
  After.DecMcPairStart = 5u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  if ((V.ItemOk[VPM_RUN_ERRORS] != 1) || (V.ItemOk[VPM_RUN_DISPATCH] != 1) || (V.ItemOk[VPM_RUN_PAIR] != 1)) {
    Why ("good: errors %d dispatch %d pair %d", V.ItemOk[VPM_RUN_ERRORS], V.ItemOk[VPM_RUN_DISPATCH],
         V.ItemOk[VPM_RUN_PAIR]);
    Ok = 0;
  }

  After = Before;
  After.Start = 106u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  if ((V.ItemOk[VPM_RUN_ERRORS] != 1) || (V.ItemOk[VPM_RUN_DISPATCH] != 0) || (V.ItemOk[VPM_RUN_PAIR] != 0)) {
    Why ("all on engine 0: errors %d dispatch %d pair %d", V.ItemOk[VPM_RUN_ERRORS],
         V.ItemOk[VPM_RUN_DISPATCH], V.ItemOk[VPM_RUN_PAIR]);
    Ok = 0;
  }

  After = Before;
  After.Start = 103u;
  After.Vd1Start = 10u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  /* 没有成对启动：dispatch 的第三条与 pair 一项都不成立（三条按次序判，第一条、第二条成立）。 */
  if ((V.ItemOk[VPM_RUN_ERRORS] != 1) || (V.ItemOk[VPM_RUN_DISPATCH] != 0) || (V.ItemOk[VPM_RUN_PAIR] != 0)) {
    Why ("no pair start: errors %d dispatch %d pair %d", V.ItemOk[VPM_RUN_ERRORS],
         V.ItemOk[VPM_RUN_DISPATCH], V.ItemOk[VPM_RUN_PAIR]);
    Ok = 0;
  }

  After = Before;
  After.Start = 103u;
  After.Vd1Start = 10u;
  After.DecMcPairStart = 5u;
  After.Vd1Fault = 1u;
  After.Vd1Reset = 1u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  if ((V.ItemOk[VPM_RUN_ERRORS] != 0) || (V.ItemOk[VPM_RUN_DISPATCH] != 1) || (V.ItemOk[VPM_RUN_PAIR] != 1)) {
    Why ("vdec1 fault: errors %d dispatch %d pair %d", V.ItemOk[VPM_RUN_ERRORS], V.ItemOk[VPM_RUN_DISPATCH],
         V.ItemOk[VPM_RUN_PAIR]);
    Ok = 0;
  }
  if ((V.ErrorsMask != ((1u << VPM_RUN_ERR_VD1FAULT) | (1u << VPM_RUN_ERR_VD1RESET))) ||
      (V.ErrDelta[VPM_RUN_ERR_VD1FAULT] != 1u) || (V.ErrDelta[VPM_RUN_ERR_VD1RESET] != 1u)) {
    Why ("vdec1 fault: the error fields are mask 0x%X delta fault %u reset %u", (unsigned)V.ErrorsMask,
         (unsigned)V.ErrDelta[VPM_RUN_ERR_VD1FAULT], (unsigned)V.ErrDelta[VPM_RUN_ERR_VD1RESET]);
    Ok = 0;
  }

  After = Before;
  After.Start = 103u;
  After.Vd1Start = 10u;
  After.DecMcPairStart = 5u;
  After.Fail = 2u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  if ((V.ItemOk[VPM_RUN_ERRORS] != 0) || (V.ItemOk[VPM_RUN_DISPATCH] != 1) || (V.ItemOk[VPM_RUN_PAIR] != 1)) {
    Why ("vdec0 fail +1: errors %d dispatch %d pair %d", V.ItemOk[VPM_RUN_ERRORS], V.ItemOk[VPM_RUN_DISPATCH],
         V.ItemOk[VPM_RUN_PAIR]);
    Ok = 0;
  }
  Expect ("mcore-run-verdict", Ok);

  /* 计数从驱动加载起累计，可能回绕：增量按 32 位无符号相减（参考脚本第 4 节的 wrap 一行）。 */
  Ok = 1;
  g_why[0] = '\0';
  McoreState (&Before);
  Before.Start = 0xFFFFFFFEu;
  Before.Vd1Start = 0xFFFFFFFFu;
  Before.DecMcPairStart = 0xFFFFFFFFu;
  After = Before;
  After.Start = 1u;
  After.Vd1Start = 2u;
  After.DecMcPairStart = 0u;
  VpmRunVerdict (&Before, &After, 6u, 3u, 3u, &V);
  if ((V.ItemOk[VPM_RUN_ERRORS] != 1) || (V.ItemOk[VPM_RUN_DISPATCH] != 1) || (V.ItemOk[VPM_RUN_PAIR] != 1)) {
    Why ("wrap: errors %d dispatch %d pair %d; deltas %u + %u, pair %u", V.ItemOk[VPM_RUN_ERRORS],
         V.ItemOk[VPM_RUN_DISPATCH], V.ItemOk[VPM_RUN_PAIR], (unsigned)V.StartDelta,
         (unsigned)V.Vd1StartDelta, (unsigned)V.PairDelta);
    Ok = 0;
  }
  Expect ("mcore-run-verdict-wrap", Ok);
}

/* 故障运行的判定：参考脚本第 6 节的八行。每行的十项依次是坏帧所在的引擎、坏帧栅栏到没到、
   坏帧判没判故障、另一上下文是否全过、另一台设备是否被置为出错、Vd1Fault 与 Vd1Reset 的增量、
   两个引擎各有没有复位行、恢复运行是否通过。 */
static void
TestMcoreFaultVerdict (void)
{
  static const struct {
    const char *Name;
    int         BadEngine;
    int         BadFenceOk;
    int         BadIsFault;
    int         OtherAllPass;
    int         OtherDeviceLost;
    uint32_t    Vd1Fault;
    uint32_t    Vd1Reset;
    int         ResetVdec0;
    int         ResetVdec1;
    int         RecoveryPass;
    int         Ok;
    int         Why;
  } k_cases[] = {
    { "fault on vdec0, isolated",           0, 1, 1, 1, 0, 0u, 0u, 1, 0, 1, 1, VPM_FAULT_WHY_NONE },
    { "fault on vdec1, isolated",           1, 1, 1, 1, 0, 1u, 1u, 0, 1, 1, 1, VPM_FAULT_WHY_NONE },
    { "fault on vdec1, vdec0 also reset",   1, 1, 1, 1, 0, 1u, 1u, 1, 1, 1, 0, VPM_FAULT_WHY_RESET },
    { "other device lost",                  0, 1, 1, 0, 1, 0u, 0u, 1, 0, 1, 0, VPM_FAULT_WHY_OTHER_LOST },
    { "bad frame judged done",              0, 1, 0, 1, 0, 0u, 0u, 0, 0, 1, 0, VPM_FAULT_WHY_NOT_FAULT },
    { "bad frame fence missing",            1, 0, 0, 1, 0, 0u, 0u, 0, 0, 0, 0, VPM_FAULT_WHY_NO_FENCE },
    { "fault on vdec0 but Vd1Fault +1",     0, 1, 1, 1, 0, 1u, 1u, 1, 0, 1, 0, VPM_FAULT_WHY_VD1 },
    { "recovery failed",                    1, 1, 1, 1, 0, 1u, 1u, 0, 1, 0, 0, VPM_FAULT_WHY_RECOVERY }
  };
  VPM_FAULT F;
  int       Ok = 1;
  unsigned  C;

  g_why[0] = '\0';
  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    VpmFaultVerdict (k_cases[C].BadEngine, k_cases[C].BadFenceOk, k_cases[C].BadIsFault,
                     k_cases[C].OtherAllPass, k_cases[C].OtherDeviceLost, k_cases[C].Vd1Fault,
                     k_cases[C].Vd1Reset, k_cases[C].ResetVdec0, k_cases[C].ResetVdec1,
                     k_cases[C].RecoveryPass, &F);
    if ((F.Ok != k_cases[C].Ok) || (F.Why != k_cases[C].Why)) {
      Why ("%s: verdict %d reason %d; expected %d and %d", k_cases[C].Name, F.Ok, F.Why, k_cases[C].Ok,
           k_cases[C].Why);
      Ok = 0;
    }
  }
  Expect ("mcore-fault-verdict", Ok);
}

/* dispatch 一项的新判法（VpmDispatchVerdict 的三条）。前两行的输入是开发板实测：
   m2-dmc-arm64.txt 第 1 次运行 Start +64 Vd1Start +5、提交 69、成对 +5（dec_mc_pair_start 0->5）；
   第 5 次运行 Start +18 Vd1Start +54、提交 72、成对 +54（dec_mc_pair_start 23->77）。 */
static void
TestMcoreDispatchVerdict (void)
{
  static const struct {
    const char *Name;
    uint32_t    Start0;
    uint32_t    Start1;
    uint32_t    Submitted;
    uint32_t    Pair;
    int         Ok;
    const char *Why1;      /* FAIL 的原因串要含的两段之一 */
    const char *Why2;
  } k_cases[] = {
    /* 开发板实测：m2-dmc-arm64.txt 第 1 次运行（mcore-1）。 */
    { "mc-dispatch-board-1",    64u,  5u, 69u,  5u, 1, NULL, NULL },
    /* 开发板实测：m2-dmc-arm64.txt 第 5 次运行（mcore-5），成对增量取同次运行 INFO 行的 23->77。 */
    { "mc-dispatch-board-5",    18u, 54u, 72u, 54u, 1, NULL, NULL },
    { "mc-dispatch-sum",        60u,  8u, 69u,  3u, 0, "68", "69" },
    { "mc-dispatch-one-engine", 69u,  0u, 69u,  0u, 0,
      "one of the two engines started no job this run", NULL },
    { "mc-dispatch-no-pair",    66u,  3u, 69u,  0u, 0,
      "the two engines never ran a job at the same time", NULL },
  };
  VPM_DISPATCH D;
  unsigned     C;

  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    int Ok = 1;

    g_why[0] = '\0';
    VpmDispatchVerdict (k_cases[C].Start0, k_cases[C].Start1, k_cases[C].Submitted, k_cases[C].Pair, &D);
    if (D.Ok != k_cases[C].Ok) {
      Why ("verdict %d, expected %d", D.Ok, k_cases[C].Ok);
      Ok = 0;
    } else if (k_cases[C].Ok == 0) {
      if ((k_cases[C].Why1 != NULL) && (strstr (D.Why, k_cases[C].Why1) == NULL)) {
        Why ("the reason does not carry \"%s\"", k_cases[C].Why1);
        Ok = 0;
      }
      if ((k_cases[C].Why2 != NULL) && (strstr (D.Why, k_cases[C].Why2) == NULL)) {
        Why ("the reason does not carry \"%s\"", k_cases[C].Why2);
        Ok = 0;
      }
    }
    Expect (k_cases[C].Name, Ok);
  }
}

/* 坏帧落核的判定（VpmLandingVerdict）。输入是开发板实测的情形：VIDEO_STATE 第 6 版里只有 vdec1
   一侧有页错误计数（Vd1Fault），vdec0 的页错误没有导出计数，因此落错（坏帧在 vdec0 上页错误）时
   Vd1Fault 的增量为 0，坏帧的页错误上报行已出现（BadIsFault 为 1）。 */
static void
TestMcoreLandingVerdict (void)
{
  static const struct {
    const char *Name;
    int         Want;
    int         BadIsFault;
    uint32_t    Vd1FaultDelta;
    int         Known;
    int         Ok;
    int         Actual;
  } k_cases[] = {
    /* vdec0 页错误 +1、vdec1 +0，预期 vdec1：判"落错"，实际为 vdec0。 */
    { "fault-landing-wrong", 1, 1, 0u, 1, 0, 0 },
    /* vdec0 +0、vdec1 +1，预期 vdec1：判"落对"。 */
    { "fault-landing-right", 1, 1, 1u, 1, 1, 1 },
  };
  VPM_LANDING L;
  unsigned    C;

  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    int Ok = 1;

    g_why[0] = '\0';
    VpmLandingVerdict (k_cases[C].Want, k_cases[C].BadIsFault, k_cases[C].Vd1FaultDelta, &L);
    if ((L.Known != k_cases[C].Known) || (L.Ok != k_cases[C].Ok) || (L.Actual != k_cases[C].Actual)) {
      Why ("known %d ok %d actual %d; expected %d, %d and %d", L.Known, L.Ok, L.Actual, k_cases[C].Known,
           k_cases[C].Ok, k_cases[C].Actual);
      Ok = 0;
    }
    Expect (k_cases[C].Name, Ok);
  }

  /* 运行前的读数读不到（HaveBefore 为 0）：Vd1Fault 的绝对计数不能当增量，落核判不了。输入取
     坏帧在 vdec1 上、Vd1Fault 恰为 0 的情形（计数从 0 起时绝对计数与增量都是 0，按增量判会把
     它判成 vdec0、误判"落错"）。 */
  {
    int Ok = 1;

    g_why[0] = '\0';
    VpmLandingFromState (0, 1, 1, 0u, 0u, &L);
    if ((L.Known != 0) || (L.Ok != 0) || (L.Actual != 0)) {
      Why ("known %d ok %d actual %d; expected 0, 0 and 0 without the reading before the run", L.Known, L.Ok,
           L.Actual);
      Ok = 0;
    }
    Expect ("fault-landing-no-before", Ok);
  }
}

/* 紧循环的时限判定（VpmPollExpired）：按 QueryPerformanceCounter 算出的微秒数到 200 ms 时退出；
   频率读不到、微秒数恒为 0 时按读次数上限 200000 退出。 */
static void
TestMcoreLeadPoll (void)
{
  int Ok = 1;

  g_why[0] = '\0';
  if (VpmPollExpired (199999u, VPM_LEAD_START_MS, 0u) != 0) {
    Why ("199999 us was judged expired before the %u ms limit", (unsigned)VPM_LEAD_START_MS);
    Ok = 0;
  }
  if (VpmPollExpired (200000u, VPM_LEAD_START_MS, 0u) == 0) {
    Why ("200000 us was not judged expired at the %u ms limit", (unsigned)VPM_LEAD_START_MS);
    Ok = 0;
  }
  if (VpmPollExpired (0u, VPM_LEAD_START_MS, VPM_LEAD_START_POLLS) == 0) {
    Why ("the read count %u was not judged expired when the elapsed time stays 0", (unsigned)VPM_LEAD_START_POLLS);
    Ok = 0;
  }
  Expect ("mcore-lead-poll", Ok);
}

/* 坏帧提交时主引擎的队列是否仍非空（VpmLeadQueuesMain）：判据是已提交的引导作业里还有没有未完成的，
   作业完成后才出队，正在执行的作业仍计入队列深度。输入取开发板实测：旧版探针的先手一次交
   66 个作业、后手第一次提交距它 11 µs，坏帧落在 vdec1；新探针只交 1 个引导作业、轮询到主引擎的启动
   增量（122 µs）才交坏帧，坏帧落在 vdec0。一帧的时长取 320×240 段实测的 83 µs 与 157 µs 两档。 */
static void
TestMcoreLeadQueue (void)
{
  static const struct {
    const char *Name;
    uint32_t    Jobs;
    uint32_t    StartUs;
    uint32_t    FrameUs;
    uint32_t    SubmitUs;
    uint32_t    GapUs;
    int         Want;
  } k_cases[] = {
    /* 开发板实测：旧探针 66 个作业、后手第一次提交距 11 µs，726 µs 时只完成了 7 个，其余仍在队列。 */
    { "mcore-lead-queue-board-old", 66u, 114u, 83u, 11u, 11u, 1 },
    /* 开发板实测的新探针等待时长（122 µs）：按模型这一帧要到 114 + 83 = 197 µs 才完成，这时仍在队首，
       返回 1。模型只算到交坏帧的时刻，不含此后提交路径的耗时；坏帧实际落在 vdec0，依据是坏帧分派
       时那一帧已完成并出队（轮询只等到它启动，轮询返回到分派之间另有一段提交路径的耗时）。 */
    { "mcore-lead-queue-board-new", 1u, 114u, 83u, 11u, 122u, 1 },
    /* 引导帧刚开始执行（114 µs）：作业完成才出队，它仍在队首。 */
    { "mcore-lead-queue-at-start", 1u, 114u, 83u, 11u, 114u, 1 },
    /* 开始执行之前 1 µs：还没开始，仍在队列里。 */
    { "mcore-lead-queue-before-start", 1u, 114u, 83u, 11u, 113u, 1 },
    /* 一帧取实测上限 157 µs：122 µs 时那一帧仍在执行，仍计入队列深度。 */
    { "mcore-lead-queue-frame-157", 1u, 114u, 157u, 11u, 122u, 1 },
    /* 只交 3 个作业、坏帧晚 300 µs 才提交：322 µs 时完成了两个（197、280 µs），第三个还在执行。 */
    { "mcore-lead-queue-burst-3-late", 3u, 114u, 83u, 11u, 300u, 1 },
    /* 同样 3 个作业，交完就交坏帧（33 µs，第一个还没开始）：队列里有 3 个。 */
    { "mcore-lead-queue-burst-3-now", 3u, 114u, 83u, 11u, 11u, 1 },
    /* 没有引导作业：没交任何作业，判不忙。 */
    { "mcore-lead-queue-none", 0u, 114u, 83u, 11u, 11u, 0 },
  };
  unsigned C;

  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    int Got;

    g_why[0] = '\0';
    Got = VpmLeadQueuesMain (k_cases[C].Jobs, k_cases[C].StartUs, k_cases[C].FrameUs, k_cases[C].SubmitUs,
                             k_cases[C].GapUs);
    if (Got != k_cases[C].Want) {
      Why ("queued %d, expected %d", Got, k_cases[C].Want);
      Expect (k_cases[C].Name, 0);
    } else {
      Expect (k_cases[C].Name, 1);
    }
  }
}

/* ---- 找未映射地址的公共函数（vdecprobe_judge.h 的 VpPtJudge 与 VpUnmappedScan） ---- */

/* 0xE02 出参的样本。开发板实测两份：-iep2fault 在映射任何块之前走 0xFFC00000 读到的 root 0、levels 0、
   flags 0；-iep2 在块映射之后走 0x10200000 读到的 root 0x16b569000（观察值）、levels 4、flags 0xc9、四级
   描述符原值。其余是设想值：根已知（flags 0x81 = 有根表 + 根是观察值）而叶级或上级描述符无效、上级是块
   描述符、读失败、在预留区。 */
static rkgpu_pt_walk_out
PtOut (uint64_t Root, uint32_t Levels, uint32_t Flags, uint64_t D0, uint64_t D1, uint64_t D2, uint64_t D3)
{
  rkgpu_pt_walk_out O;

  memset (&O, 0, sizeof (O));
  O.root_pa = Root;
  O.levels = Levels;
  O.flags = Flags;
  O.desc[0] = D0;
  O.desc[1] = D1;
  O.desc[2] = D2;
  O.desc[3] = D3;
  return O;
}

static rkgpu_pt_walk_out
PtBoardRootUnknown (void)
{
  return PtOut (0u, 0u, 0x0u, 0u, 0u, 0u, 0u);
}

static rkgpu_pt_walk_out
PtBoardMapped (void)
{
  return PtOut (0x16b569000ull, 4u, 0xc9u, 0x4a0c77003ull, 0x52ff7a003ull, 0x4a0c7d003ull, 0x600004f8153f47ull);
}

static rkgpu_pt_walk_out
PtLeafEmpty (void)
{
  return PtOut (0x16b569000ull, 4u, 0x81u, 0x4a0c77003ull, 0x52ff7a003ull, 0x4a0c7d003ull, 0u);
}

/* 模拟的 0xE02：第 i 次调用回 Seq[i]，用完之后都回 Rest；FailAt 次调用（从 0 数）回"发不出去"。 */
typedef struct {
  const rkgpu_pt_walk_out *Seq;
  uint32_t                 SeqCount;
  rkgpu_pt_walk_out        Rest;
  uint32_t                 FailAt;
  uint32_t                 Calls;
  uint64_t                 FirstVa;
} PT_SIM;

static int
PtSimWalk (void *Ctx, uint64_t Va, rkgpu_pt_walk_out *Out)
{
  PT_SIM  *S = (PT_SIM *)Ctx;
  uint32_t I = S->Calls++;

  if (I == 0u) {
    S->FirstVa = Va;
  }
  if (I == S->FailAt) {
    memset (Out, 0, sizeof (*Out));
    return 0;
  }
  *Out = (I < S->SeqCount) ? S->Seq[I] : S->Rest;
  Out->va = Va;
  return 1;
}

static void
PtSimInit (PT_SIM *S, const rkgpu_pt_walk_out *Seq, uint32_t SeqCount, rkgpu_pt_walk_out Rest)
{
  memset (S, 0, sizeof (*S));
  S->Seq = Seq;
  S->SeqCount = SeqCount;
  S->Rest = Rest;
  S->FailAt = 0xFFFFFFFFu;
}

/* VpPtJudge：每种出参一项。 */
void
TestPtJudge (void)
{
  rkgpu_pt_walk_out O;
  int               Ok = 1;

  g_why[0] = '\0';
  O = PtBoardRootUnknown ();
  Ok = Ok && ExpectI32 ("board root 0 levels 0 flags 0", VpPtJudge (&O), VP_PT_UNKNOWN);
  O = PtBoardMapped ();
  Ok = Ok && ExpectI32 ("board levels 4 flags c9", VpPtJudge (&O), VP_PT_MAPPED);
  O = PtLeafEmpty ();
  Ok = Ok && ExpectI32 ("levels 4 flags 81, leaf descriptor 0", VpPtJudge (&O), VP_PT_UNMAPPED);
  O = PtOut (0x16b569000ull, 2u, 0x81u, 0x4a0c77003ull, 0u, 0u, 0u);
  Ok = Ok && ExpectI32 ("levels 2, level-1 descriptor 0", VpPtJudge (&O), VP_PT_UNMAPPED);
  O = PtOut (0x16b569000ull, 2u, 0x81u, 0x4a0c77003ull, 0x40000701ull, 0u, 0u);
  Ok = Ok && ExpectI32 ("levels 2, level-1 block descriptor", VpPtJudge (&O), VP_PT_MAPPED);
  O = PtOut (0x16b569000ull, 2u, 0xa1u, 0x4a0c77003ull, 0u, 0u, 0u);
  Ok = Ok && ExpectI32 ("read failure (flags a1)", VpPtJudge (&O), VP_PT_UNKNOWN);
  O = PtOut (0x16b569000ull, 4u, 0x83u, 0x4a0c77003ull, 0x52ff7a003ull, 0x4a0c7d003ull, 0u);
  Ok = Ok && ExpectI32 ("in the reservation (flags 83)", VpPtJudge (&O), VP_PT_UNKNOWN);
  O = PtOut (0x16b569000ull, 0u, 0x81u, 0u, 0u, 0u, 0u);
  Ok = Ok && ExpectI32 ("root known but levels 0", VpPtJudge (&O), VP_PT_UNKNOWN);
  O = PtOut (0x16b569000ull, 5u, 0x81u, 0u, 0u, 0u, 0u);
  Ok = Ok && ExpectI32 ("levels 5", VpPtJudge (&O), VP_PT_UNKNOWN);
  O = PtOut (0u, 4u, 0x40u, 0u, 0u, 0u, 0x600004f8153f47ull);
  Ok = Ok && ExpectI32 ("MAPPED without ROOT", VpPtJudge (&O), VP_PT_UNKNOWN);
  Expect ("pt-judge", Ok);
}

/* VpUnmappedScan：映射范围取开发板实测的预留区末端 0x10200000 到 0xFFE00000。 */
void
TestUnmappedScan (void)
{
  rkgpu_pt_walk_out Seq[2];
  VP_UNMAPPED_SCAN  S;
  PT_SIM            Sim;
  int               Ok;

  /* 根未知（开发板实测）：每个地址都不判"没有映射"，试满 64 个，返回"找不到"并留下最后一次的出参。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtBoardRootUnknown ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 0);
  Ok = Ok && ExpectI32 ("result", S.Result, VP_UNMAPPED_EXHAUSTED);
  Ok = Ok && ExpectU32 ("first va", (uint32_t)Sim.FirstVa, 0xFFC00000u);
  Ok = Ok && ExpectU32 ("tried", S.Tried, VP_UNMAPPED_TRIES);
  Ok = Ok && ExpectU32 ("unknown", S.Unknown, VP_UNMAPPED_TRIES);
  Ok = Ok && ExpectU32 ("bad", (uint32_t)S.Bad, 0u);
  Ok = Ok && ExpectU32 ("last va", (uint32_t)S.LastVa, 0xFFC00000u - 63u * 0x200000u);
  Ok = Ok && ExpectU32 ("last levels", S.Last.levels, 0u);
  Expect ("unmapped-root-unknown", Ok);

  /* 第一个根未知、第二个 levels 4 而叶描述符无效：不停在第一个，选中第二个 0xFFA00000。 */
  g_why[0] = '\0';
  Seq[0] = PtBoardRootUnknown ();
  Seq[1] = PtLeafEmpty ();
  PtSimInit (&Sim, Seq, 2u, PtBoardMapped ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 1);
  Ok = Ok && ExpectI32 ("result", S.Result, VP_UNMAPPED_FOUND);
  Ok = Ok && ExpectU32 ("bad", (uint32_t)S.Bad, 0xFFA00000u);
  Ok = Ok && ExpectU32 ("unknown", S.Unknown, 1u);
  Ok = Ok && ExpectU32 ("last levels", S.Last.levels, 4u);
  Expect ("unmapped-skip-unknown", Ok);

  /* 第一个有映射（开发板实测 flags c9）、第二个没有：跳过第一个。 */
  g_why[0] = '\0';
  Seq[0] = PtBoardMapped ();
  Seq[1] = PtLeafEmpty ();
  PtSimInit (&Sim, Seq, 2u, PtBoardMapped ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 1);
  Ok = Ok && ExpectU32 ("bad", (uint32_t)S.Bad, 0xFFA00000u);
  Ok = Ok && ExpectU32 ("mapped", S.Mapped, 1u);
  Ok = Ok && ExpectU32 ("calls", Sim.Calls, 2u);
  Expect ("unmapped-skip-mapped", Ok);

  /* 第一个就没有映射：选中 0xFFC00000，只走一次。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtLeafEmpty ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 1);
  Ok = Ok && ExpectU32 ("bad", (uint32_t)S.Bad, 0xFFC00000u);
  Ok = Ok && ExpectU32 ("calls", Sim.Calls, 1u);
  Expect ("unmapped-first", Ok);

  /* 全都有映射：试满 64 个，"找不到"。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtBoardMapped ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 0);
  Ok = Ok && ExpectI32 ("result", S.Result, VP_UNMAPPED_EXHAUSTED);
  Ok = Ok && ExpectU32 ("mapped", S.Mapped, VP_UNMAPPED_TRIES);
  Expect ("unmapped-all-mapped", Ok);

  /* 映射范围只容得下两个 2 MiB：试两个就停。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtBoardMapped ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0xFFA00000ull, 0xFFE00000ull, &S), 0);
  Ok = Ok && ExpectU32 ("tried", S.Tried, 2u);
  Expect ("unmapped-short-range", Ok);

  /* 下界不低于上限下方第一个 2 MiB：不走表，"没有空间"。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtLeafEmpty ());
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0xFFD00000ull, 0xFFE00000ull, &S), 0);
  Ok = Ok && ExpectI32 ("result", S.Result, VP_UNMAPPED_NO_ROOM);
  Ok = Ok && ExpectU32 ("calls", Sim.Calls, 0u);
  Expect ("unmapped-no-room", Ok);

  /* 0xE02 发不出去（没有提升权限）：停在第一个地址，不继续。 */
  g_why[0] = '\0';
  PtSimInit (&Sim, NULL, 0u, PtLeafEmpty ());
  Sim.FailAt = 0u;
  Ok = ExpectI32 ("found", VpUnmappedScan (PtSimWalk, &Sim, 0x10200000ull, 0xFFE00000ull, &S), 0);
  Ok = Ok && ExpectI32 ("result", S.Result, VP_UNMAPPED_NO_WALK);
  Ok = Ok && ExpectU32 ("last va", (uint32_t)S.LastVa, 0xFFC00000u);
  Ok = Ok && ExpectU32 ("calls", Sim.Calls, 1u);
  Expect ("unmapped-no-walk", Ok);
}

/* ---- -etwfault 的三份纯逻辑（vdecprobe_judge.h 的 VpEtwFault*） ---------------------------------------------------- */

/* 开关裁决：-etwfault 与 -fault 互斥、单独运行；其余组合给出时拒绝，原因写进 Why。 */
static void
TestEtwFaultGate (void)
{
  const char *Gate = NULL;
  int         Accepted;
  int         Ok;

  g_why[0] = '\0';
  Gate = NULL;
  Accepted = VpEtwFaultGate (0, 0, 0, &Gate);
  Ok = (Accepted == 1) && (Gate == NULL);
  if (Ok == 0) {
    Why ("neither of -fault and -etwfault: accepted=%d", Accepted);
  }
  Expect ("etwfault-gate-none", Ok);

  g_why[0] = '\0';
  Gate = NULL;
  Accepted = VpEtwFaultGate (1, 0, 0, &Gate);
  Ok = (Accepted == 1) && (Gate == NULL);
  if (Ok == 0) {
    Why ("-fault alone: accepted=%d", Accepted);
  }
  Expect ("etwfault-gate-fault", Ok);

  g_why[0] = '\0';
  Gate = NULL;
  Accepted = VpEtwFaultGate (0, 1, 0, &Gate);
  Ok = (Accepted == 1) && (Gate == NULL);
  if (Ok == 0) {
    Why ("-etwfault alone: accepted=%d", Accepted);
  }
  Expect ("etwfault-gate-alone", Ok);

  g_why[0] = '\0';
  Gate = NULL;
  Accepted = VpEtwFaultGate (1, 1, 0, &Gate);
  Ok = (Accepted == 0) && (Gate != NULL) && (strstr (Gate, "mutually exclusive") != NULL);
  if (Ok == 0) {
    Why ("both switches: accepted=%d reason=%s", Accepted, (Gate != NULL) ? Gate : "<none>");
  }
  Expect ("etwfault-gate-both", Ok);

  g_why[0] = '\0';
  Gate = NULL;
  Accepted = VpEtwFaultGate (0, 1, 1, &Gate);
  Ok = (Accepted == 0) && (Gate != NULL) && (strstr (Gate, "runs alone") != NULL);
  if (Ok == 0) {
    Why ("-etwfault with another group: accepted=%d reason=%s", Accepted, (Gate != NULL) ? Gate : "<none>");
  }
  Expect ("etwfault-gate-other", Ok);
}

/* 越页短输出的地址规划：一页 4 KiB 对齐、这一页有映射、紧邻的下一页没有映射。用开发板实测的两份 0xE02
   出参（有映射 flags c9、叶描述符无效）与"根未知"的一份。 */
static void
TestEtwFaultShortPlan (void)
{
  rkgpu_pt_walk_out First;
  rkgpu_pt_walk_out Next;
  char               Gate[256];
  uint64_t           Short = 0x10200000ull;
  int                Ok;

  g_why[0] = '\0';
  First = PtBoardMapped ();
  Next = PtLeafEmpty ();
  Ok = VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate));
  if (Ok == 0) {
    Why ("the planned pair: %s", Gate);
  }
  Expect ("etwfault-plan-ok", Ok);

  g_why[0] = '\0';
  First = PtBoardMapped ();
  Next = PtLeafEmpty ();
  Ok = (VpEtwFaultShortPlan (Short + 1u, &First, &Next, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "not 4 KiB aligned") != NULL);
  if (Ok == 0) {
    Why ("unaligned page not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-unaligned", Ok);

  g_why[0] = '\0';
  First = PtLeafEmpty ();
  Next = PtLeafEmpty ();
  Ok = (VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "not judged mapped") != NULL);
  if (Ok == 0) {
    Why ("an unmapped first page not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-first-unmapped", Ok);

  g_why[0] = '\0';
  First = PtBoardRootUnknown ();
  Next = PtLeafEmpty ();
  Ok = (VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate)) == 0);
  if (Ok == 0) {
    Why ("an unknown first page not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-first-unknown", Ok);

  g_why[0] = '\0';
  First = PtBoardMapped ();
  Next = PtBoardMapped ();
  Ok = (VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "not judged unmapped") != NULL);
  if (Ok == 0) {
    Why ("a mapped page above not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-next-mapped", Ok);

  g_why[0] = '\0';
  First = PtBoardMapped ();
  Next = PtBoardRootUnknown ();
  Ok = (VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate)) == 0);
  if (Ok == 0) {
    Why ("an unknown page above not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-next-unknown", Ok);

  g_why[0] = '\0';
  First = PtBoardMapped ();
  Next = PtLeafEmpty ();
  Short = 0xFFDFF000ull;                            /* 下一页正好是 0xFFE00000：SRAM 窗口的上界 */
  Ok = (VpEtwFaultShortPlan (Short, &First, &Next, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "does not fit") != NULL);
  if (Ok == 0) {
    Why ("the top boundary not rejected: %s", Gate);
  }
  Expect ("etwfault-plan-top", Ok);
}

/* 坏 slice_type 的单字节构造：只改 00 00 01 65 后面那个 0x88，其余字节不变；非 IDR、非 0x88 与过短的输入
   都拒绝。真向量的 main 段第 0 帧的片头字节也要与 0x88 对上（D12V 的坏帧表把同一处写成 298 字节的第 4 字节）。 */
static void
TestEtwFaultBadSlice (void)
{
  uint8_t  Src[320];
  uint8_t  Dst[320];
  uint8_t  Old = 0u;
  uint8_t  New = 0u;
  char     Gate[256];
  uint32_t Off = 0u;
  uint32_t I;
  uint32_t Diff;
  size_t   Pos = 0u;
  size_t   Len = sizeof (k_vdv_main_data);
  const VDV_SEGMENT *Seg = NULL;
  unsigned SegI;
  int      Found = 0;
  int      Ok;

  g_why[0] = '\0';
  memset (Src, 0x12, sizeof (Src));                 /* 其余字节不会组成 00 00 01 xx */
  Src[0] = 0x00u;
  Src[1] = 0x00u;
  Src[2] = 0x01u;
  Src[3] = 0x65u;
  Src[4] = 0x88u;
  Src[5] = 0x80u;
  Src[6] = 0x4Bu;
  Ok = VpEtwFaultBadSlice (Src, 298u, Dst, &Off, &Old, &New, Gate, sizeof (Gate));
  Diff = 0u;
  for (I = 0u; I < 298u; I++) {
    if (Dst[I] != Src[I]) {
      Diff++;
    }
  }
  Ok = Ok && (Off == 4u) && (Old == 0x88u) && (New == 0x8Bu) && (Dst[4] == 0x8Bu) && (Diff == 1u);
  if (Ok == 0) {
    Why ("298-byte IDR: accepted=%d offset=%u old=0x%02X new=0x%02X differences=%u reason=%s", Ok ? 1 : 0,
         (unsigned)Off, (unsigned)Old, (unsigned)New, (unsigned)Diff, Gate);
  }
  Expect ("etwfault-slice-298-idr", Ok);

  g_why[0] = '\0';
  memset (Src, 0x12, sizeof (Src));
  Src[0] = 0x00u;
  Src[1] = 0x00u;
  Src[2] = 0x00u;
  Src[3] = 0x01u;
  Src[4] = 0x65u;
  Src[5] = 0x88u;
  Ok = VpEtwFaultBadSlice (Src, 8u, Dst, &Off, &Old, &New, Gate, sizeof (Gate));
  Ok = Ok && (Off == 5u) && (Old == 0x88u) && (New == 0x8Bu);
  if (Ok == 0) {
    Why ("four-byte start code: offset=%u old=0x%02X reason=%s", (unsigned)Off, (unsigned)Old, Gate);
  }
  Expect ("etwfault-slice-four-byte-start", Ok);

  g_why[0] = '\0';
  memset (Src, 0x12, sizeof (Src));
  Src[0] = 0x00u;
  Src[1] = 0x00u;
  Src[2] = 0x01u;
  Src[3] = 0x61u;                                   /* 非 IDR 片 */
  Src[4] = 0x88u;
  Ok = (VpEtwFaultBadSlice (Src, 16u, Dst, &Off, &Old, &New, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "no 00 00 01 65") != NULL);
  if (Ok == 0) {
    Why ("a non-IDR slice not rejected: %s", Gate);
  }
  Expect ("etwfault-slice-no-idr", Ok);

  g_why[0] = '\0';
  memset (Src, 0x12, sizeof (Src));
  memset (Dst, 0x5A, sizeof (Dst));
  Src[0] = 0x00u;
  Src[1] = 0x00u;
  Src[2] = 0x01u;
  Src[3] = 0x65u;
  Src[4] = 0x9Bu;                                   /* slice_type 9（I，但字节不是 0x88） */
  Ok = (VpEtwFaultBadSlice (Src, 16u, Dst, &Off, &Old, &New, Gate, sizeof (Gate)) == 0) &&
       (strstr (Gate, "is 0x9B, want 0x88") != NULL) && (Dst[4] == 0x5Au);
  if (Ok == 0) {
    Why ("a 0x9B slice header not rejected or the destination was changed: %s", Gate);
  }
  Expect ("etwfault-slice-not-0x88", Ok);

  g_why[0] = '\0';
  Ok = (VpEtwFaultBadSlice (Src, 4u, Dst, &Off, &Old, &New, Gate, sizeof (Gate)) == 0);
  if (Ok == 0) {
    Why ("a four-byte frame not rejected: %s", Gate);
  }
  Expect ("etwfault-slice-too-short", Ok);

  /* 真向量：找 "main" 段，它的第 0 帧是单片 IDR；原始码流里的 00 00 01 65 后面紧跟 0x88（first_mb_in_slice 0 +
     slice_type 7）；主机侧的坏帧表（mesa/tests/d3d12probe/d3d12probe_vpure.h）把同一处写作偏移 4。 */
  for (SegI = 0u; SegI < (unsigned)VDV_SEGMENT_COUNT; SegI++) {
    if ((k_vdv_segments[SegI].Name != NULL) && (strcmp (k_vdv_segments[SegI].Name, "main") == 0)) {
      Seg = &k_vdv_segments[SegI];
      break;
    }
  }
  while ((Pos + 5u) <= Len) {
    if ((k_vdv_main_data[Pos] == 0x00u) && (k_vdv_main_data[Pos + 1u] == 0x00u) &&
        (k_vdv_main_data[Pos + 2u] == 0x01u) && (k_vdv_main_data[Pos + 3u] == 0x65u)) {
      Found = 1;
      break;
    }
    Pos++;
  }
  g_why[0] = '\0';
  Ok = (Seg != NULL) && (Found != 0) && (k_vdv_main_data[Pos + 4u] == 0x88u) && (Seg->Width == 320u) &&
       (Seg->Height == 240u) && (Seg->FrameCount >= 1u);
  if (Ok == 0) {
    Why ("the main vector: segment=%s found=%d byte=0x%02X %ux%u frame(s)=%u",
         (Seg != NULL) ? Seg->Name : "<missing>", Found ? 1 : 0, Found ? (unsigned)k_vdv_main_data[Pos + 4u] : 0u,
         (Seg != NULL) ? (unsigned)Seg->Width : 0u, (Seg != NULL) ? (unsigned)Seg->Height : 0u,
         (Seg != NULL) ? (unsigned)Seg->FrameCount : 0u);
  }
  Expect ("etwfault-slice-main-vector", Ok);
}

/* 三条读数行：页错误行的地址与写方向、失败行的判定名与 0x380、硬件超时归属行的微秒数与栅栏号。
   行文取驱动的原文格式（vdec.c 的 vidLogVdec0PfScene、vidLogVdec0Fail，vid_reset.c 的 vidJobTmoReadout）。 */
static void
TestEtwFaultLines (void)
{
  static const char k_pfWrite[] =
    "[ 362.797226] E vdec: page fault group 1 addr 0x7ab91000 write (STATUS 0x0000006b): pid 0000000000001F48 "
    "ctx 0xFFFFA50B1C3A0000 fence 12, reported after the completion";
  static const char k_pfRead[] =
    "[ 362.797226] E vdec: page fault group 1 addr 0x7ab91000 read (STATUS 0x0000006b): pid 0000000000001F48 "
    "ctx 0xFFFFA50B1C3A0000 fence 12, reported after the completion";
  static const char k_fail[] =
    "[ 100.100001] E vdec: job 7 failed (timeout): pid 0000000000001F48, 0x380 = 0x00000023, fail bits 0x00000020, "
    "0x384/0x388/0x38C = 0x00000000/0x00000000/0x00000000, error mb x 0 y 0; iommu status 0x00000018/0x00000018";
  static const char k_ownership[] =
    "[ 100.100002] W vdec: engine 0 (node 1): job 7 hardware timeout ownership: 1004321 us since the start bit "
    "(the driver's per-job budget is 1200000 us), 0x380 = 0x00000023, fail bits 0x00000020";
  uint32_t Iova = 0u;
  uint32_t Status = 0u;
  uint32_t JobNo = 0u;
  uint64_t Us = 0u;
  char     Verdict[32];
  int      Write = 0;
  int      Ok;

  g_why[0] = '\0';
  Ok = (VpEtwFaultFaultLine (k_pfWrite, &Iova, &Write) == 1) && (Iova == 0x7ab91000u) && (Write == 1);
  if (Ok == 0) {
    Why ("the write fault line: iova=0x%08X write=%d", Iova, Write);
  }
  Expect ("etwfault-line-pf-write", Ok);

  g_why[0] = '\0';
  Iova = 0u;
  Write = 0;
  Ok = (VpEtwFaultFaultLine (k_pfRead, &Iova, &Write) == 1) && (Iova == 0x7ab91000u) && (Write == 0);
  if (Ok == 0) {
    Why ("the read fault line: iova=0x%08X write=%d", Iova, Write);
  }
  Expect ("etwfault-line-pf-read", Ok);

  g_why[0] = '\0';
  memset (Verdict, 0, sizeof (Verdict));
  Ok = (VpEtwFaultFailLine (k_fail, Verdict, sizeof (Verdict), &Status) == 1) &&
       (strcmp (Verdict, "timeout") == 0) && (Status == 0x00000023u) && ((Status & 0x20u) != 0u);
  if (Ok == 0) {
    Why ("the job failed line: verdict=\"%s\" 0x380=0x%08X", Verdict, Status);
  }
  Expect ("etwfault-line-job-failed", Ok);

  g_why[0] = '\0';
  Us = 0u;
  Ok = (VpEtwFaultTmoUs (k_ownership, 7u, &Us) == 1) && (Us == 1004321u);
  Ok = Ok && ((VpEtwFaultTmoUs (k_ownership, 8u, &Us) == 0) && (Us == 1004321u));
  if (Ok == 0) {
    Why ("the ownership line: us=%llu", (unsigned long long)Us);
  }
  Expect ("etwfault-line-ownership", Ok);

  g_why[0] = '\0';
  JobNo = 0u;
  Ok = (VpEtwFaultJobNo (k_fail, &JobNo) == 1) && (JobNo == 7u);
  Ok = Ok && (VpEtwFaultJobNo (k_ownership, &JobNo) == 1) && (JobNo == 7u);
  Ok = Ok && (VpEtwFaultJobNo ("vdec: no job here", &JobNo) == 0);
  if (Ok == 0) {
    Why ("the job numbers: %u", (unsigned)JobNo);
  }
  Expect ("etwfault-line-job-no", Ok);
}

/* VpFaultFirstMatch 只认 vdec0 的"第一次"页错误中断行。两行的输入是开发板实测：vdec1 的行
   （video: vdec1 group …）不匹配，vdec0 的行（video: group …）匹配。 */
static void
TestFaultFirstMatch (void)
{
  static const char k_vdec1Line[] =
    "[ 875.770343] E video: vdec1 group 1 page fault write at iova 0xffc00000 (INT_STATUS 0x00000001, "
    "STATUS 0x0000006b; first time, later ones are only counted)";
  static const char k_vdec0Line[] =
    "[ 362.797226] E video: group 1 page fault write at iova 0xffc00000 (INT_STATUS 0x00000001, "
    "STATUS 0x0000006b; first time, later ones are only counted)";
  const char *End;

  g_why[0] = '\0';
  End = k_vdec1Line + strlen (k_vdec1Line);
  Expect ("fault-first-match-vdec1", (VpFaultFirstMatch (k_vdec1Line, End, 1u, "write at iova") == 0) ? 1 : 0);
  g_why[0] = '\0';
  End = k_vdec0Line + strlen (k_vdec0Line);
  Expect ("fault-first-match-vdec0", (VpFaultFirstMatch (k_vdec0Line, End, 1u, "write at iova") != 0) ? 1 : 0);
}

/* 开发板实测原文：设备启动行（`v-rst1-klog.txt`）、"第一次"页错误中断行
   （`f1-fault-klog.txt`）、每处页错误的故障行（`v3a-noh264.txt` 里 fault_badaddr_again
   的那一行）。往前查的输入就是这几行按读出次序拼起来的文本。 */
#define VPF_START_LINE \
  "[ 1633.776390] I start device: rk3588gpu 30.0.1118.2232 (WDDM 3.0, driver interface version 0xf003), " \
  "LUID 00000000:004277b9, dxgkrnl interface version 0x11007 size 576, HwState OFF"
#define VPF_FIRST_LINE \
  "[  334.093531] E video: group 1 page fault write at iova 0xffc00000 (INT_STATUS 0x00000001, " \
  "STATUS 0x0000006b; first time, later ones are only counted)"
#define VPF_FAULT_LINE \
  "[ 2144.588970] E vdec: page fault group 1 addr 0xffc00000 write (STATUS 0x0000006b): " \
  "pid 0000000000001628 ctx FFFFDC0B29DA57C0 fence 1891, reported after the completion"

/* 往前查"第一次"页错误中断行（VpFaultFirstBefore），与从每处页错误的故障行取组号与读写
   （VpFaultLineAccess）。每个用例是本次运行开始之前的一段日志（换行分隔）加组号与读写。 */
static void
TestFaultBeforeRun (void)
{
  static const struct {
    const char *Name;
    const char *Text;
    uint32_t    Group;
    int         Write;
    int         Verdict;
    uint32_t    Line;
  } k_cases[] = {
    { "before-found",            VPF_START_LINE "\n" VPF_FIRST_LINE,                       1u, 1, VPG_FAULT_FOUND,    1u },
    { "before-before-start",     VPF_FIRST_LINE "\n" VPF_START_LINE,                       1u, 1, VPG_FAULT_NONE,     0u },
    { "before-second-start",     VPF_START_LINE "\n" VPF_FIRST_LINE "\n" VPF_START_LINE,   1u, 1, VPG_FAULT_NONE,     0u },
    { "before-no-start",         VPF_FIRST_LINE,                                           1u, 1, VPG_FAULT_NO_START, 0u },
    { "before-other-group",      VPF_START_LINE "\n" VPF_FIRST_LINE,                       0u, 1, VPG_FAULT_NONE,     0u },
    { "before-read",             VPF_START_LINE "\n" VPF_FIRST_LINE,                       1u, 0, VPG_FAULT_NONE,     0u },
    { "before-per-fault-line",   VPF_START_LINE "\n" VPF_FAULT_LINE,                       1u, 1, VPG_FAULT_NONE,     0u }
  };
  VPG_FAULT_BEFORE Before;
  int              Ok = 1;
  unsigned         C;

  g_why[0] = '\0';
  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    VpFaultFirstBefore (k_cases[C].Text, k_cases[C].Group, k_cases[C].Write, &Before);
    if ((Before.Verdict != k_cases[C].Verdict) || (Before.Line != k_cases[C].Line)) {
      Why ("%s: verdict %d line %u; expected %d and %u", k_cases[C].Name, Before.Verdict, (unsigned)Before.Line,
           k_cases[C].Verdict, (unsigned)k_cases[C].Line);
      Ok = 0;
      continue;
    }
    /* 找到时两行的原文都要能取到，Hit 就是"第一次"行的开头；其余两种结论没有 Hit */
    if (k_cases[C].Verdict == VPG_FAULT_FOUND) {
      if ((Before.Start == NULL) || (Before.Hit == NULL) ||
          (strncmp (Before.Hit, VPF_FIRST_LINE, strlen (VPF_FIRST_LINE)) != 0) ||
          (strncmp (Before.Start, VPF_START_LINE, strlen (VPF_START_LINE)) != 0)) {
        Why ("%s: the hit or the device start line was not taken", k_cases[C].Name);
        Ok = 0;
      }
    } else {
      if ((Before.Hit != NULL) || ((Before.Verdict == VPG_FAULT_NONE) && (Before.Start == NULL)) ||
          ((Before.Verdict == VPG_FAULT_NO_START) && (Before.Start != NULL))) {
        Why ("%s: verdict %d with hit %s and start %s", k_cases[C].Name, Before.Verdict,
             (Before.Hit != NULL) ? "set" : "null", (Before.Start != NULL) ? "set" : "null");
        Ok = 0;
      }
    }
  }
  Expect ("fault-before-run", Ok);

  /* 组号与读写取自本次运行里驱动写的故障行：开发板实测 `page fault group 1 addr 0xffc00000 write`。 */
  Ok = 1;
  g_why[0] = '\0';
  {
    uint32_t Group = 0u;
    int      Write = 0;

    if (VpFaultLineAccess (VPF_FAULT_LINE, &Group, &Write) == 0) {
      Why ("the per-fault line was not parsed");
      Ok = 0;
    } else if ((Group != 1u) || (Write != 1)) {
      Why ("group %u %s; expected group 1 write", (unsigned)Group, (Write != 0) ? "write" : "read");
      Ok = 0;
    }
  }
  Expect ("fault-line-access", Ok);
}

/* 一次读出之后留下多少字节（VpLogKeep）。读到的这一块是 [Next - Got, Next)，本次运行的第一条在
   LogStart：块在它之前或正好在它结束，整块留；越过一部分，截掉超出的；整个在它之后（日志环把本次运行
   之前的日志整段覆盖，读的起点被夹到第一条之后），一个字节都不留——少了这一条判断，调用方的 memcpy
   就会越过 64 KiB 的块缓冲。块长取 0x10000（`VP_LOG_CHUNK`），位置取 2 MiB 日志环之内的偏移。 */
static void
TestFaultLogKeep (void)
{
  static const struct {
    const char *Name;
    size_t      Got;
    uint64_t    Next;
    uint64_t    LogStart;
    size_t      Keep;
  } k_cases[] = {
    { "keep-before",    0x10000u, 0x200000u, 0x300000u, 0x10000u },
    { "keep-exact",     0x10000u, 0x300000u, 0x300000u, 0x10000u },
    { "keep-partial",   0x10000u, 0x308000u, 0x300000u, 0x8000u },
    { "keep-all-after", 0x10000u, 0x400000u, 0x300000u, 0u },
    { "keep-no-start",  0x10000u, 0x10000u, 0u,        0u }
  };
  int      Ok = 1;
  unsigned C;

  g_why[0] = '\0';
  for (C = 0u; C < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); C++) {
    size_t Keep = VpLogKeep (k_cases[C].Got, k_cases[C].Next, k_cases[C].LogStart);

    if (Keep != k_cases[C].Keep) {
      Why ("%s: kept %u byte(s); expected %u (got %u, next 0x%llX, log start 0x%llX)", k_cases[C].Name,
           (unsigned)Keep, (unsigned)k_cases[C].Keep, (unsigned)k_cases[C].Got,
           (unsigned long long)k_cases[C].Next, (unsigned long long)k_cases[C].LogStart);
      Ok = 0;
    }
  }
  Expect ("fault-log-keep", Ok);
}

static void
TestLoadSeconds (void)
{
  static const struct {
    const char *Text;
    const char *Name;
    uint32_t    Seconds;
    int         Accepted;
  } Cases[] = {
    { "30",  "load-seconds-30",      30u,  1 },
    { "1",   "load-seconds-1",       1u,   1 },
    { "600", "load-seconds-600",     600u, 1 },
    { "0",   "load-seconds-zero",    0u,   0 },
    { "601", "load-seconds-601",     0u,   0 },
    { "-5",  "load-seconds-negative", 0u,  0 },
    { "abc", "load-seconds-text",    0u,   0 },
    { NULL,  "load-seconds-missing", 0u,   0 },
  };
  unsigned I;

  for (I = 0u; I < (sizeof (Cases) / sizeof (Cases[0])); I++) {
    uint32_t Seconds = 0xDEADBEEFu;
    int      Accepted = VpParseLoadSeconds (Cases[I].Text, &Seconds);
    int      Ok = (Accepted == Cases[I].Accepted) &&
                  ((Cases[I].Accepted == 0) || (Seconds == Cases[I].Seconds));

    g_why[0] = '\0';
    if (Ok == 0) {
      Why ("input %s: accepted=%d seconds=%u", (Cases[I].Text != NULL) ? Cases[I].Text : "<missing>", Accepted,
           (unsigned)Seconds);
    }
    Expect (Cases[I].Name, Ok);
  }
}

/* -frame-gap 的解析：缺省 0；下界 0 与上界 10000 收下；超界、非数字、符号、空白、空串与缺值都拒绝，
   拒绝时出参保持调用前的值。 */
static void
TestFrameGapMs (void)
{
  static const struct {
    const char *Text;
    const char *Name;
    uint32_t    Ms;
    int         Accepted;
  } Cases[] = {
    { "0",           "frame-gap-lower-0",        0u,     1 },
    { "120",         "frame-gap-120",            120u,   1 },
    { "10000",       "frame-gap-upper-10000",    10000u, 1 },
    { "010",         "frame-gap-leading-zero",   10u,    1 },
    { "10001",       "frame-gap-above-10001",    0u,     0 },
    { "4294967296",  "frame-gap-above-2pow32",   0u,     0 },
    { "abc",         "frame-gap-text",           0u,     0 },
    { "12a",         "frame-gap-digits-text",    0u,     0 },
    { "-1",          "frame-gap-negative",       0u,     0 },
    { "+5",          "frame-gap-plus",           0u,     0 },
    { " 5",          "frame-gap-space",          0u,     0 },
    { "",            "frame-gap-empty",          0u,     0 },
    { NULL,          "frame-gap-missing",        0u,     0 },
  };
  const uint32_t Default = VP_FRAME_GAP_DEFAULT_MS;
  unsigned       I;

  g_why[0] = '\0';
  if (Default != 0u) {
    Why ("VP_FRAME_GAP_DEFAULT_MS = %u, want 0 (no wait unless -frame-gap is given)", (unsigned)Default);
  }
  Expect ("frame-gap-default-0", (Default == 0u) ? 1 : 0);
  for (I = 0u; I < (sizeof (Cases) / sizeof (Cases[0])); I++) {
    uint32_t Ms = 0xDEADBEEFu;
    int      Accepted = VpParseFrameGapMs (Cases[I].Text, &Ms);
    int      Ok = (Accepted == Cases[I].Accepted) &&
                  (((Cases[I].Accepted != 0) && (Ms == Cases[I].Ms)) || ((Cases[I].Accepted == 0) && (Ms == 0xDEADBEEFu)));

    g_why[0] = '\0';
    if (Ok == 0) {
      Why ("input \"%s\": accepted=%d ms=%u", (Cases[I].Text != NULL) ? Cases[I].Text : "<missing>", Accepted,
           (unsigned)Ms);
    }
    Expect (Cases[I].Name, Ok);
  }
}

/* -enginetdr 的日志判读（VpEtdrScan）：驱动的 ResetEngine 结论行、中止栅栏号与复位之前本进程的最后完成值。
   日志行照驱动的原文格式（ddi.c 的 "tdr: ResetEngine node ..." 与 vdec.c 的 "vdec: job ... done (...)"）。 */
static void
TestEtdrScan (void)
{
  static const char k_pid[] = "pid 0000000000001F48";
  /* 两引擎节点的一次系统复位：复位之前本进程完成 101～103，别的进程完成 200；复位清掉的作业之后才写的完成行
     （104）不算 */
  static const char k_log[] =
    "[  10.000001] I vdec: job 101 done (done): pid 0000000000001F48, 70 entry(ies), 812 us\n"
    "[  10.000002] I vdec: job 102 done (done): pid 0000000000001F48, 70 entry(ies), 790 us\n"
    "[  10.000003] I vdec: job 200 done (done): pid 0000000000002000, 70 entry(ies), 790 us\n"
    "[  10.000004] I vdec: job 103 done (done): pid 0000000000001F48, 70 entry(ies), 801 us\n"
    "[  10.100000] W vdec: ResetEngine node 1: engine 0 and engine 3 are reset in turn (system request)\n"
    "[  10.100100] W vdec: engine reset (system request): 6 step(s), no page fault to report\n"
    "[  10.100200] I vdec: job 104 done (failed): pid 0000000000001F48, 70 entry(ies), 0 us, not executed\n"
    "[  10.100300] I vdec: engine reset (system request) done: 29 job(s) aborted (last fence 132), soft 1 hard 0\n"
    "[  10.100400] W tdr: ResetEngine node 1 (video VDPU381, vdec): last aborted fence 132, 29 job(s) aborted so "
    "far, 1 video engine reset(s)\n"
    "[  10.100500] W tdr: ResetEngine node 3 (video VEPU580, venc): last aborted fence 7, 0 job(s) aborted so far, "
    "1 video engine reset(s)\n";
  /* 单引擎节点：复位的第一行是复位体的 "(system request)" 一行；结论行里的栅栏号小于最后完成值 */
  static const char k_low[] =
    "I vdec: job 4294967295 done (done): pid 0000000000001F48, 70 entry(ies), 812 us\n"
    "W vdec: engine reset (system request): 6 step(s), no page fault to report\n"
    "W tdr: ResetEngine node 1 (video VDPU381, vdec): last aborted fence 4294967290, 3 job(s) aborted so far, "
    "1 video engine reset(s)";
  /* 栅栏号回绕：最后完成 0xFFFFFFFE，之后 1，中止 2 */
  static const char k_wrap[] =
    "I vdec: job 4294967294 done (done): pid 0000000000001F48, 70 entry(ies), 812 us\n"
    "I vdec: job 1 done (done): pid 0000000000001F48, 70 entry(ies), 812 us\n"
    "W tdr: ResetEngine node 1 (video VDPU381, vdec): last aborted fence 2, 1 job(s) aborted so far, "
    "1 video engine reset(s)\n";
  /* 没有结论行；节点 11 的行不当作节点 1；结论行缺栅栏号 */
  static const char k_none[] =
    "I vdec: job 5 done (done): pid 0000000000001F48, 70 entry(ies), 812 us\n"
    "W tdr: ResetEngine node 11 (video VDPU381, vdec): last aborted fence 9, 0 job(s) aborted so far\n"
    "W tdr: ResetEngine node 1 engine 0 -> STATUS_UNSUCCESSFUL (escalate to adapter reset)\n";
  static const char k_nonum[] =
    "W tdr: ResetEngine node 1 (video VDPU381, vdec): last aborted fence x, 0 job(s) aborted so far\n";
  VP_ETDR_SCAN S;
  int          Ok;

  VpEtdrScan (k_log, k_pid, 1u, &S);
  Ok = (S.ResetLine != NULL) && (strncmp (S.ResetLine, "[  10.100400] W tdr: ResetEngine node 1 (", 41) == 0) &&
       (S.HaveAborted == 1) && (S.Aborted == 132u) && (S.DoneCount == 3u) && (S.LastDone == 103u) &&
       (VpEtdrFenceOk (S.Aborted, S.LastDone) == 1);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("line %s, have %d aborted %u, done %u last %u", (S.ResetLine != NULL) ? "found" : "missing", S.HaveAborted,
         (unsigned)S.Aborted, (unsigned)S.DoneCount, (unsigned)S.LastDone);
  }
  Expect ("etdr-scan-two-engine-node", Ok);

  VpEtdrScan (k_log, k_pid, 3u, &S);
  Ok = (S.ResetLine != NULL) && (S.HaveAborted == 1) && (S.Aborted == 7u);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("node 3: line %s, have %d aborted %u", (S.ResetLine != NULL) ? "found" : "missing", S.HaveAborted,
         (unsigned)S.Aborted);
  }
  Expect ("etdr-scan-other-node", Ok);

  VpEtdrScan (k_low, k_pid, 1u, &S);
  Ok = (S.ResetLine != NULL) && (S.HaveAborted == 1) && (S.Aborted == 4294967290u) && (S.DoneCount == 1u) &&
       (S.LastDone == 4294967295u) && (VpEtdrFenceOk (S.Aborted, S.LastDone) == 0);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("have %d aborted %u, done %u last %u, ok %d", S.HaveAborted, (unsigned)S.Aborted, (unsigned)S.DoneCount,
         (unsigned)S.LastDone, VpEtdrFenceOk (S.Aborted, S.LastDone));
  }
  Expect ("etdr-scan-aborted-below-done", Ok);

  VpEtdrScan (k_wrap, k_pid, 1u, &S);
  Ok = (S.ResetLine != NULL) && (S.Aborted == 2u) && (S.DoneCount == 2u) && (S.LastDone == 1u) &&
       (VpEtdrFenceOk (S.Aborted, S.LastDone) == 1);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("aborted %u, done %u last %u, ok %d", (unsigned)S.Aborted, (unsigned)S.DoneCount, (unsigned)S.LastDone,
         VpEtdrFenceOk (S.Aborted, S.LastDone));
  }
  Expect ("etdr-scan-fence-wrap", Ok);

  VpEtdrScan (k_none, k_pid, 1u, &S);
  Ok = (S.ResetLine == NULL) && (S.HaveAborted == 0) && (S.DoneCount == 1u) && (S.LastDone == 5u);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("line %s, have %d, done %u last %u", (S.ResetLine != NULL) ? "found" : "missing", S.HaveAborted,
         (unsigned)S.DoneCount, (unsigned)S.LastDone);
  }
  Expect ("etdr-scan-no-reset-line", Ok);

  VpEtdrScan (k_nonum, k_pid, 1u, &S);
  Ok = (S.ResetLine != NULL) && (S.HaveAborted == 0) && (S.DoneCount == 0u);
  g_why[0] = '\0';
  if (Ok == 0) {
    Why ("line %s, have %d, done %u", (S.ResetLine != NULL) ? "found" : "missing", S.HaveAborted, (unsigned)S.DoneCount);
  }
  Expect ("etdr-scan-no-fence-number", Ok);
}

/* -expect-video 的取值（VpParseExpectVideo）：off 只置 Off；jpeg-only 同时置 Off 与 JpegOnly；on、空串、大小写不同与
   NULL 都不认。 */
static void
TestExpectVideoParse (void)
{
  int Off = -1, Jpeg = -1, Ok = 1;

  Ok &= (VpParseExpectVideo ("off", &Off, &Jpeg) == 1) && (Off == 1) && (Jpeg == 0);
  Ok &= (VpParseExpectVideo ("jpeg-only", &Off, &Jpeg) == 1) && (Off == 1) && (Jpeg == 1);
  Ok &= (VpParseExpectVideo ("on", &Off, &Jpeg) == 0) && (Off == 0) && (Jpeg == 0);
  Ok &= (VpParseExpectVideo ("", &Off, &Jpeg) == 0);
  Ok &= (VpParseExpectVideo ("JPEG-ONLY", &Off, &Jpeg) == 0);
  Ok &= (VpParseExpectVideo (NULL, &Off, &Jpeg) == 0);
  Why ("off=%d jpeg=%d after the last case", Off, Jpeg);
  Expect ("expect-video-parse", Ok);
}

/* 逐帧读数行里“没有作业完成行”这一句的取舍（VpJobNote）。四种输入：
   - 找到本帧的完成行（JobFound = 1、JobSearched = 1）：不写这一句。
   - 读过本帧的内核日志，而其中没有本进程的完成行（JobFound = 0、JobSearched = 1）：写前置一个空格的
     “ (no job done line)”，形如开发板实测的读数行“vp90-2-21-resize_inter_320x180_5_1-2-0: fence 1 in
     15 ms; state fail 0->0 timeout 0->0 last=0x00000107 (no job done line)”。
   - 没读本帧的内核日志（JobFound = 0、JobSearched = 0）：不写这一句。
   - 有完成行而没有读过日志的记录（JobFound = 1、JobSearched = 0）：同样不写。
   约束与原因：驱动只为设备启动之后的前 64 个作业写完成行，这一句只表示“读过日志而其中没有本进程的
   完成行”，不表示驱动没有写；没读日志时写它，就是把没读过说成驱动没有写。逐帧判据不依赖这一句。 */
static void
TestJobNote (void)
{
  const char *Found = VpJobNote (1, 1);
  const char *Missing = VpJobNote (0, 1);
  const char *NotRead = VpJobNote (0, 0);
  const char *ReadFound = VpJobNote (1, 0);

  Why ("found '%s' missing '%s' not-read '%s' read-with-line '%s'", Found, Missing, NotRead, ReadFound);
  Expect ("vp9-job-note", (strcmp (Found, "") == 0) && (strcmp (Missing, " (no job done line)") == 0) &&
                         (strcmp (NotRead, "") == 0) && (strcmp (ReadFound, "") == 0));
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunProbe (void)
{
  TestRejectCounter ();
  TestBadAddrKind ();
  TestCapsJudges ();
  TestD3d9CapsWant ();
  TestAv1ExpectFromNodes ();
  TestD3d9GuidsJudge ();
  TestD3d9MfReadGeom ();
  TestLoadSeconds ();
  TestFrameGapMs ();
  TestEtdrScan ();
  TestAv1FaultVerdict ();
  TestAv1RefusedLine ();
  TestMcorePlan ();
  TestMcoreLeadPasses ();
  TestMcoreSurfaces ();
  TestMcoreLeadJobs ();
  TestMcoreLayout ();
  TestMcorePrecheckBoard ();
  TestMcorePrecheck ();
  TestMcoreRunVerdict ();
  TestMcoreFaultVerdict ();
  TestMcoreDispatchVerdict ();
  TestMcoreLandingVerdict ();
  TestMcoreLeadPoll ();
  TestMcoreLeadQueue ();
  TestFaultFirstMatch ();
  TestFaultBeforeRun ();
  TestFaultLogKeep ();
  TestEtwFaultGate ();
  TestEtwFaultShortPlan ();
  TestEtwFaultBadSlice ();
  TestEtwFaultLines ();
  TestExpectVideoParse ();
  TestJobNote ();
}
