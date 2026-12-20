/*
 * gpu-win/mesa/tests/capprobe/cap_rec.c：capprobe 的录屏方式（-method rec）的实现。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D3D-PRES-CAPT
 *
 * 流程：Windows.Graphics.Capture 的会话由 capprobe.c 建立（与 wgc 方式共用），本文件每 -every 毫秒取一帧，
 * 拷到 STAGING 并映射，按 BT.709 限幅换成 NV12，用 IMFSinkWriter 编成 H.264 写进 MP4；结束之后释放
 * Sink Writer，用 IMFSourceReader 打开同一个文件、按 RGB32 读回解码后的帧，首末两帧与写出时的 BGRA 帧
 * 对照。Sink Writer 的接法照 hmftprobe\hmftenc.c 的 RunSinkWriter：输出类型 H.264、输入类型 NV12、
 * 硬件变换开关与设备管理器两个属性、GetTransformForStream 取选中的编码器。
 *
 * 四种组合：
 *   sw-cpu  -encoder sw -manager none    系统软件 H.264 编码器，输入是系统内存的 NV12。证明取帧、
 *         Sink Writer 与写文件本身可用。
 *   sw-gpu  -encoder sw -input gpu -manager d3d11  同一条 WGC 会话，帧纹理先拷进探针自己的纹理池，
 *         再经 MFCreateDXGISurfaceBuffer 包成 RGB32 样本；D3D11 设备管理器交给 Sink Writer，由它插入
 *         视频处理器换色给系统软件编码器。软件编码器不收 GPU 表面，视频处理器经本驱动的拷贝与映射读回、
 *         在 CPU 上换色（开发板实测：VideoVpBlt 0 次）。不开硬件变换开关（cap_rec_hw_transforms），
 *         选中的编码器是硬件 MFT 时判 FAIL（cap_rec_sw_encoder_error）。
 *   hw      -encoder hw -manager d3d12   本项目的 Microsoft AVC DX12 Encoder HMFT，D3D12 设备管理器交给
 *         Sink Writer。选中的编码器友好名不是它时判 FAIL。开发板实测这一接法下 Sink Writer 不选它
 *         （encoder="-"，换成系统软件编码器），只用来记录选择的结果。
 *   hw-gpu  -encoder hw -input gpu -manager d3d11  与 sw-gpu 同一条 GPU 输入（RGB32 的 DXGI 表面缓冲、
 *         D3D11 设备管理器），另开硬件变换开关：Sink Writer 插入视频处理器换色，再选本项目的 HMFT 编码
 *         （开发板实测选中）。HMFT 走 D3D11 输入路径：把视频处理器的输出拷进可共享的
 *         NV12、在 D3D12 一侧打开、经共享栅栏同步。选中的编码器不是它时判 FAIL。
 *
 * 输出行：
 *   REC stage=<setup|capture|encoder-create|write|finalize|readback|judge> ok ms=<毫秒>
 *   REC stage=<环节> FAIL call=<调用> hr=0x<HRESULT>
 *   REC encoder="<友好名>" hardware_url=<值|-> manager=<none|d3d12|d3d11>
 *     取不到的项写 `-`，与硬件 URL 同一约定；编码器的变换属性仓没有 MFT_FRIENDLY_NAME_Attribute 时
 *     友好名也写 `-`。
 *   REC transform[<i>] category=<类别名> name="<友好名>" hardware_url=<值|->
 *     Sink Writer 为该流接上的变换链，逐个序号打到取不到为止；三种组合都打。
 *   REC-ENUM hardware count=<n> hr=0x<值> / REC-ENUM hardware item=<i> name="<友好名>"
 *   REC-ENUM software count=<n> hr=0x<值> / REC-ENUM software item=<i> name="<友好名>"
 *   REC-ENUM approved count=<n> hr=0x<值> / REC-ENUM approved item=<i> name="<友好名>"
 *     -enum 时列出系统按排序枚举到的硬件与软件 H.264 编码器，以及"批准的插件"策略下的硬件编码器
 *     （MFT_ENUM_FLAG_SORTANDFILTER_APPROVED_ONLY：没有优先级的第三方 MFT 不列出，见
 *     docs/video/encode/hmft/platform.md"排序与策略过滤"），只记录。
 *   REC transform[<i>] disable_frc hr=0x<值>
 *     变换链里的视频处理器关掉帧率转换（MF_XVP_DISABLE_FRC），每个视频处理器一行，见 rec_disable_frc。
 *   REC-HWTRY step=<调用> hr=0x<值> / REC-HWTRY result=accepted|rejected …
 *     hw、hw-gpu 组合选中的编码器不是本项目的 HMFT 时，探针照 Sink Writer 的接法把同一组设置（同一个
 *     设备管理器）交给本项目的 HMFT 逐步试一遍，见 rec_hw_try。只记录，不改结论。
 *   REC-APPREC hr=0x<值> can_record=<0|1> can_record_timespan=<0|1>
 *   REC-APPREC details is_any_app_broadcasting=<0|1> … is_disabled_by_system=<0|1>
 *     -apprec 时读系统录制状态（Windows.Media.AppRecording.AppRecordingManager），只记录；idl 没有
 *     语义说明页，细项含义不解释。
 *   REC pair=<first|last> written=<x>,<y> readback=<x>,<y>
 *     写出时与读回后两帧的方块中心（帧内像素坐标），两帧都认出方块时才打。
 *   REC color=<first|last> written=<b>,<g>,<r> readback=<b>,<g>,<r> readback_verdict=<…> readback_bg=<%> …
 *     首末两帧判读区域左上角的底色（8x8 中位数），见 cap_rec_color_line。
 *   REC frames judged=<n> app=<n> black=<n> stale=<n> other=<n> first_bad=<i>:<结论>|- last_bad=<i>:<结论>|-
 *     warm=<n> warm_app=<n> tail=<n> tail_app=<n> tail_stale=<n> skip=<n>
 *     读回视频的逐帧判读：中间帧也要是场景画面。判读起点是第一帧读回的探针画面（起步窗口 16 帧给出
 *     上限，糊越过窗口时起点顺着读回画面往后挪，最多到第 32 帧），起点之前的帧跳过（skip 是跳过的
 *     帧数，等于起点帧号），之后场景画面不到 95%、或有黑帧（全程计数）、起步窗口里或起点之前有 stale
 *     时 FAIL，见 cap_rec_frames_verdict。
 *   REC written=<n> readback=<n> first=<app|…> last=<app|…> dx=<n> dy=<n> first_index=<n>
 *     dx、dy 是最后一对判过的读回减写出；第一对不符时判读停在第一对。first 与 first_index 是判读起点
 *     那一帧的判读结论与帧号（首帧对照拿它与写出时同一帧号比）。
 *   TEST cap_rec_<sw-cpu|sw-gpu|hw|hw-gpu> PASS|FAIL|SKIP written=<n> readback=<n>
 *     [judged=<n> app=<n> black=<n> stale=<n> other=<n>] reason=<…>
 *     方括号里的四个计数在判读跑过时写出，与 REC frames 行同源同值（capture-check.ps1 的 CAPCHECK 行
 *     按它们报 app/other）；探针在判读之前退出时没有这几个字段。
 *   RESULT pass=… fail=… skip=… exit=…
 *
 * 看门狗每个阶段 30 秒：WriteSample、Finalize 与 Source Reader 的 ReadSample 都没有超时参数，驱动或编码器
 * 不返回时主线程会一直等，超出时写 FAIL 与汇总行后结束进程（与 hmftenc 相同）。汇总行带到点时已写入与
 * 已读回的帧数。
 *
 * 样本时刻按写入序号排：第 n 帧的时刻是 n 乘一帧的时长（1/60 秒），不用 WGC 帧的系统时刻。开发板上
 * 取一帧加写一帧要 0.3～0.8 秒，按系统时刻打的样本之间有大段空档；sw-gpu 的 Sink Writer 插入的视频处理器
 * 缺省做帧率转换，按输出帧率把空档补成重复帧，MP4 里的帧数是写入数的十几倍，Finalize 与软件解码的读回
 * 都按它算时间（开发板实测：写入 14 帧，Finalize 16.7 秒，读回 30 秒仍没读完，期间
 * 用户态驱动没有一次调用；同一驱动包 sw-cpu 没有视频处理器，写入 26 帧、读回 26 帧用 3.3 秒）。
 * 判读只对照首末两帧与帧数，不看样本时刻。另外把变换链里视频处理器的帧率转换关掉（rec_disable_frc）。
 * 视频处理器的帧率转换关掉之后 sw-gpu 写入 66 帧、读回 66 帧，Finalize 0.14 秒、读回 7.3 秒。
 *
 * 取帧函数交来的纹理在本轮用完之前不会被帧池复用：capprobe.c 的 cap_rec_wgc_get 拿住 WGC 帧到下一次
 * 取帧。sw-gpu 对同一纹理读两遍（拷到 STAGING 作对照、拷进纹理池交给编码），两遍须是同一帧。
 *
 * 不是系统调用返回的失败（写入帧数不足、读回数不符、对照不符、编码器不是本项目的 HMFT）沿用
 * E_FAIL 写 hr；看门狗超时用 HRESULT_FROM_WIN32(ERROR_TIMEOUT)。这样每个失败都落到一个阶段名并带
 * HRESULT，与系统调用的失败同一形状。
 *
 * 本程序不建窗口、不绘制任何东西：录屏的画面由被截的程序产生，P0 的画面规则与此无关。
 */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#include <d3d12.h>
#include <d3d12video.h>
#include <dxgi.h>
#include <roapi.h>
#include <winstring.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>

#include "cap_judge.h"
#include "cap_rec.h"

/* d3d12.h / d3d12video.h 的 IID 只在 INITGUID 的翻译单元里定义；本文件不引入 initguid.h（capprobe.c 已经
 * 定义了一批 GUID，两个翻译单元同时定义会重复）。这里只定义本文件用到的两个 D3D12 IID。
 * 取值取自 SDK 的 um\d3d12.h 与 um\d3d12video.h。 */
static const GUID CAP_IID_D3D12_DEVICE = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
static const GUID CAP_IID_D3D12_VIDEO_DEVICE = { 0x1f052807, 0x0b46, 0x4acc, { 0x8a, 0x89, 0x36, 0x4f, 0x79, 0x37, 0x18, 0xa4 } };
/* 视频处理器 MFT 的"关掉帧率转换"属性（UINT32，TRUE 为关），取值取自 SDK 的 um\mfidl.h 的 MF_XVP_DISABLE_FRC；
 * 同样不靠 INITGUID 在本文件定义 */
static const GUID CAP_MF_XVP_DISABLE_FRC = { 0x2c0afa19, 0x7a97, 0x4d5a, { 0x9e, 0xe8, 0x16, 0xd4, 0xfc, 0x51, 0x8d, 0x8c } };

/* 本项目的硬件 H.264 编码 MFT 的友好名，取自 hmftprobe\hmftreg.h 的 HmftCodecs[0].friendly */
#define CAP_REC_HW_FRIENDLY L"Microsoft AVC DX12 Encoder HMFT"
/* 本驱动适配器的厂商号，取自 hmftprobe\hmftenc.c 的 ENC_RK3588_VENDOR_ID */
#define CAP_REC_RK3588_VENDOR_ID 0x50434b52u

/* 输出类型的帧率 60/1 与平均码率；D3D 的尺寸向下取偶数 */
#define CAP_REC_FPS 60u
#define CAP_REC_FRAME_DURATION 166667 /* 100 纳秒，60 帧每秒 */
#define CAP_REC_BITRATE 2000000u

/* 看门狗每个阶段的上限（毫秒），与 hmftenc 的 ENC_STAGE_MS 相同 */
#define CAP_REC_STAGE_MS 30000u

/* ---- 纯函数：BGRA 换成 NV12、首末帧对照、读回计数判定 ------------------------------------------------ */

static int
rec_round_clamp(double v, int lo, int hi)
{
   const int r = (int)lround(v);

   return r < lo ? lo : (r > hi ? hi : r);
}

void
cap_rec_bgra_to_nv12(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, uint8_t *nv12, uint32_t nv12_pitch)
{
   uint8_t *uv = nv12 + (size_t)nv12_pitch * (size_t)h;

   for (uint32_t y = 0; y < h; y++) {
      const uint8_t *row = bgra + (size_t)y * (size_t)pitch;

      for (uint32_t x = 0; x < w; x++) {
         const uint8_t *p = row + (size_t)x * 4u;
         const double r = (double)p[2] / 255.0;
         const double g = (double)p[1] / 255.0;
         const double b = (double)p[0] / 255.0;
         const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;

         nv12[(size_t)y * (size_t)nv12_pitch + x] = (uint8_t)rec_round_clamp(16.0 + 219.0 * luma, 16, 235);
      }
   }
   /* 2x2 一组取色度：四个像素各自按 BT.709 算 Cb、Cr，再取平均 */
   for (uint32_t y = 0; y < h; y += 2u) {
      for (uint32_t x = 0; x < w; x += 2u) {
         double cb = 0.0, cr = 0.0;

         for (uint32_t dy = 0; dy < 2u; dy++) {
            const uint8_t *row = bgra + (size_t)(y + dy) * (size_t)pitch;

            for (uint32_t dx = 0; dx < 2u; dx++) {
               const uint8_t *p = row + (size_t)(x + dx) * 4u;
               const double r = (double)p[2] / 255.0;
               const double g = (double)p[1] / 255.0;
               const double b = (double)p[0] / 255.0;
               const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;

               cb += (b - luma) / 1.8556;
               cr += (r - luma) / 1.5748;
            }
         }
         cb *= 0.25;
         cr *= 0.25;
         uv[(size_t)(y / 2u) * (size_t)nv12_pitch + x] = (uint8_t)rec_round_clamp(128.0 + 224.0 * cb, 16, 240);
         uv[(size_t)(y / 2u) * (size_t)nv12_pitch + x + 1u] =
            (uint8_t)rec_round_clamp(128.0 + 224.0 * cr, 16, 240);
      }
   }
}

/* 一帧里以 (cx,cy) 为中心的 8x8 中位数，三个通道分别取。越界的框向内平移。返回 1 成功，0 帧太小 */
static int
rec_median8(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, int32_t cx, int32_t cy, uint8_t out[3])
{
   uint8_t v[3][64];
   int x0, y0;

   if (w < 8u || h < 8u) {
      return 0;
   }
   x0 = cx - 4;
   y0 = cy - 4;
   if (x0 < 0) {
      x0 = 0;
   }
   if (y0 < 0) {
      y0 = 0;
   }
   if (x0 > (int)w - 8) {
      x0 = (int)w - 8;
   }
   if (y0 > (int)h - 8) {
      y0 = (int)h - 8;
   }
   for (int y = 0; y < 8; y++) {
      const uint8_t *row = bgra + (size_t)(y0 + y) * (size_t)pitch;

      for (int x = 0; x < 8; x++) {
         const uint8_t *p = row + (size_t)(x0 + x) * 4u;
         const int k = y * 8 + x;

         v[0][k] = p[0]; /* 蓝 */
         v[1][k] = p[1]; /* 绿 */
         v[2][k] = p[2]; /* 红 */
      }
   }
   for (int c = 0; c < 3; c++) {
      for (int i = 1; i < 64; i++) {
         const uint8_t t = v[c][i];
         int j = i - 1;

         while (j >= 0 && v[c][j] > t) {
            v[c][j + 1] = v[c][j];
            j--;
         }
         v[c][j + 1] = t;
      }
      /* 64 个数取中间两个的平均 */
      out[c] = (uint8_t)(((unsigned)v[c][31] + (unsigned)v[c][32]) / 2u);
   }
   return 1;
}

int
cap_rec_sample_from_frame(const uint8_t *bgra, uint32_t pitch, uint32_t w, uint32_t h, const cap_region *r,
                          const cap_frame *f, cap_rec_sample *out)
{
   if (!f->block_found) {
      return 0;
   }
   out->block_x = f->block.x;
   out->block_y = f->block.y;
   out->block_w = f->block.w;
   out->block_h = f->block.h;
   if (!rec_median8(bgra, pitch, w, h, f->block.x + f->block.w / 2, f->block.y + f->block.h / 2, out->block_med)) {
      return 0;
   }
   if (!rec_median8(bgra, pitch, w, h, r->x + 12, r->y + 12, out->bg_lo_med)) {
      return 0;
   }
   if (!rec_median8(bgra, pitch, w, h, r->x + r->w - 12, r->y + r->h - 12, out->bg_hi_med)) {
      return 0;
   }
   return 1;
}

static int
rec_diff_u8(int a, int b)
{
   const int d = a - b;

   return d < 0 ? -d : d;
}

static int
rec_channels_close(const uint8_t a[3], const uint8_t b[3])
{
   return rec_diff_u8(a[0], b[0]) <= CAP_REC_COLOR_MAX && rec_diff_u8(a[1], b[1]) <= CAP_REC_COLOR_MAX &&
          rec_diff_u8(a[2], b[2]) <= CAP_REC_COLOR_MAX;
}

int
cap_rec_judge_pair(const cap_rec_sample *readback, const cap_rec_sample *written, int32_t *dx, int32_t *dy,
                   const char **reason)
{
   /* 比外接框中心，按半像素算：2 * x + w 是中心横坐标的两倍。H.264 把方块边缘压糊时，判读按颜色认出的
    * 外接框会少掉一侧的几列，左边界随之挪动而方块本身没动；比中心时单侧少 k 列只挪 k/2 像素。 */
   const int32_t dx2 = (2 * readback->block_x + readback->block_w) - (2 * written->block_x + written->block_w);
   const int32_t dy2 = (2 * readback->block_y + readback->block_h) - (2 * written->block_y + written->block_h);

   *dx = dx2 >= 0 ? (dx2 + 1) / 2 : -((1 - dx2) / 2);
   *dy = dy2 >= 0 ? (dy2 + 1) / 2 : -((1 - dy2) / 2);
   *reason = "none";
   if (rec_diff_u8(dx2, 0) > 2 * CAP_REC_SHIFT_MAX || rec_diff_u8(dy2, 0) > 2 * CAP_REC_SHIFT_MAX) {
      *reason = "block moved";
      return 0;
   }
   if (!rec_channels_close(readback->block_med, written->block_med)) {
      *reason = "block colour differs";
      return 0;
   }
   if (!rec_channels_close(readback->bg_lo_med, written->bg_lo_med)) {
      *reason = "top-left background differs";
      return 0;
   }
   if (!rec_channels_close(readback->bg_hi_med, written->bg_hi_med)) {
      *reason = "bottom-right background differs";
      return 0;
   }
   return 1;
}

int
cap_rec_count_verdict(uint32_t written, uint32_t readback, uint32_t min_frames, const char **reason)
{
   *reason = "none";
   if (written < min_frames) {
      *reason = "too few frames written";
      return 0;
   }
   if (readback != written) {
      *reason = "readback count differs from written count";
      return 0;
   }
   return 1;
}

const char *
cap_rec_stage_name(int stage)
{
   switch (stage) {
   case CAP_REC_STAGE_SETUP:
      return "setup";
   case CAP_REC_STAGE_CAPTURE:
      return "capture";
   case CAP_REC_STAGE_ENCODER_CREATE:
      return "encoder-create";
   case CAP_REC_STAGE_WRITE:
      return "write";
   case CAP_REC_STAGE_FINALIZE:
      return "finalize";
   case CAP_REC_STAGE_READBACK:
      return "readback";
   case CAP_REC_STAGE_JUDGE:
      return "judge";
   case CAP_REC_STAGE_DONE:
      return "done";
   default:
      return "unknown";
   }
}

/* ---- 组合校验与输出行的格式（纯函数） -------------------------------------------------------------- */

int
cap_rec_hw_transforms(int enc_hw, int input_gpu)
{
   (void)input_gpu;
   return enc_hw ? 1 : 0;
}

const char *
cap_rec_sw_encoder_error(int enc_hw, int has_hardware_url)
{
   if (enc_hw || !has_hardware_url) {
      return NULL;
   }
   return "the sink writer picked a hardware encoder; -encoder sw wants the system software encoder";
}

const char *
cap_rec_combo_error(int enc_hw, int input_gpu, int manager_d3d12, int manager_d3d11)
{
   (void)enc_hw;
   if (input_gpu && !manager_d3d11) {
      return "-input gpu needs -manager d3d11; the GPU input path hands a D3D11 device manager to Sink Writer";
   }
   if (!input_gpu && manager_d3d11) {
      return "-manager d3d11 belongs to -input gpu; use -manager none or d3d12 without -input gpu";
   }
   if (manager_d3d12 && manager_d3d11) {
      return "-manager d3d12 and -manager d3d11 cannot be combined";
   }
   return NULL;
}

const char *
cap_rec_test_name(int enc_hw, int input_gpu)
{
   if (input_gpu) {
      return enc_hw ? "hw-gpu" : "sw-gpu";
   }
   return enc_hw ? "hw" : "sw-cpu";
}

const char *
cap_rec_category_name(const GUID *category)
{
   if (IsEqualGUID(category, &MFT_CATEGORY_VIDEO_ENCODER)) {
      return "video-encoder";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_VIDEO_EFFECT)) {
      return "video-effect";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_VIDEO_PROCESSOR)) {
      return "video-processor";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_VIDEO_DECODER)) {
      return "video-decoder";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_MULTIPLEXER)) {
      return "multiplexer";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_DEMULTIPLEXER)) {
      return "demultiplexer";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_AUDIO_ENCODER)) {
      return "audio-encoder";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_AUDIO_EFFECT)) {
      return "audio-effect";
   }
   if (IsEqualGUID(category, &MFT_CATEGORY_AUDIO_DECODER)) {
      return "audio-decoder";
   }
   return "unknown";
}

void
cap_rec_transform_line(char *out, size_t sz, unsigned index, const GUID *category, const char *name, const char *url)
{
   snprintf(out, sz, "REC transform[%u] category=%s name=\"%s\" hardware_url=%s", index, cap_rec_category_name(category),
            (name != NULL && name[0] != '\0') ? name : "-", (url != NULL && url[0] != '\0') ? url : "-");
}

void
cap_rec_enum_header_line(char *out, size_t sz, const char *group, unsigned count, HRESULT hr)
{
   snprintf(out, sz, "REC-ENUM %s count=%u hr=0x%08lX", group, count, (unsigned long)hr);
}

void
cap_rec_enum_item_line(char *out, size_t sz, const char *group, unsigned index, const char *name)
{
   snprintf(out, sz, "REC-ENUM %s item=%u name=\"%s\"", group, index,
            (name != NULL && name[0] != '\0') ? name : "-");
}

LONGLONG
cap_rec_sample_time(uint32_t index)
{
   return (LONGLONG)index * (LONGLONG)CAP_REC_FRAME_DURATION;
}

void
cap_rec_hwtry_result_line(char *out, size_t sz, const char *failed_step, HRESULT hr)
{
   if (failed_step == NULL) {
      snprintf(out, sz, "REC-HWTRY result=accepted");
   } else {
      snprintf(out, sz, "REC-HWTRY result=rejected step=%s hr=0x%08lX", failed_step, (unsigned long)hr);
   }
}

void
cap_rec_pair_line(char *out, size_t sz, const char *pair, const cap_rec_sample *written,
                  const cap_rec_sample *readback)
{
   snprintf(out, sz, "REC pair=%s written=%ld,%ld %ldx%ld readback=%ld,%ld %ldx%ld", pair, (long)written->block_x,
            (long)written->block_y, (long)written->block_w, (long)written->block_h, (long)readback->block_x,
            (long)readback->block_y, (long)readback->block_w, (long)readback->block_h);
}

void
cap_rec_frames_init(cap_rec_frames *f)
{
   memset(f, 0, sizeof(*f));
   f->first_bad = CAP_REC_NO_FRAME;
   f->last_bad = CAP_REC_NO_FRAME;
   f->warm_last_bad = CAP_REC_NO_FRAME;
   f->first_bad_verdict = CAP_VERDICT_APP;
   f->last_bad_verdict = CAP_VERDICT_APP;
}

void
cap_rec_frames_add(cap_rec_frames *f, uint32_t index, int verdict)
{
   const int warm = f->judged < CAP_REC_WARMUP_FRAMES;
   int in_region = 0; /* 这一帧算进判读段（判读起点之后） */

   if (warm) {
      f->warm_judged++;
      if (verdict == CAP_VERDICT_APP)
         f->warm_app++;
      else if (verdict == CAP_VERDICT_STALE)
         f->warm_stale++;
      else if (verdict != CAP_VERDICT_BLACK)
         f->warm_other++;
      /* 判读起点取在第一帧读回的探针画面：记下起步窗口里最后一帧不是场景画面的帧号。窗口里排在它
       * 之后的帧按构造都是场景画面，起点在窗口里就定得下来；窗口最后一帧仍是坏帧时起点还没定，
       * 留给下面的非窗口分支顺着读回画面往后找。 */
      if (verdict != CAP_VERDICT_APP)
         f->warm_last_bad = index;
      if (f->warm_judged == CAP_REC_WARMUP_FRAMES) {
         const uint32_t pre = f->warm_last_bad == CAP_REC_NO_FRAME ? 0u : f->warm_last_bad + 1u;

         f->start = pre;
         f->start_fixed = pre < CAP_REC_WARMUP_FRAMES;
      }
      /* 窗口里起点之后的帧由 rec_frames_region 的 moved 补进判读段，这里不再计进 tail */
   } else if (!f->start_fixed) {
      /* 起点跟着读回画面走：起步窗口结束时最后一帧还是坏帧，就从窗口外往后看，第一帧探针画面才是
       * 起点（它之前连着的那几帧仍是起步糊，一并跳过）。 */
      if (verdict == CAP_VERDICT_APP) {
         f->start = index;
         f->start_fixed = 1;
         in_region = 1;
      } else if (index + 1u >= CAP_REC_START_MAX) {
         /* 到上限仍一帧探针画面都没有：判读没有起点，cap_rec_frames_verdict 判 FAIL */
         f->start = CAP_REC_START_MAX;
         f->start_lost = 1;
      }
   } else if (!f->start_lost && index >= f->start) {
      in_region = 1;
   }
   if (in_region) {
      f->tail_judged++;
      if (verdict == CAP_VERDICT_APP)
         f->tail_app++;
      if (verdict == CAP_VERDICT_STALE)
         f->tail_stale++;
   } else if (verdict == CAP_VERDICT_STALE) {
      /* 起步窗口之外、判读起点之前的那几帧：起点跟着读回画面走之后这一段能有十几帧长，
       * 里面的 stale（抓到桌面或别的窗口）与窗口里的 stale 一样一帧也不容忍 */
      f->pre_stale++;
   }
   f->judged++;
   switch (verdict) {
   case CAP_VERDICT_APP:
      f->app++;
      return;
   case CAP_VERDICT_BLACK:
      f->black++;
      break;
   case CAP_VERDICT_STALE:
      f->stale++;
      break;
   default:
      f->other++;
      break;
   }
   if (f->first_bad == CAP_REC_NO_FRAME) {
      f->first_bad = index;
      f->first_bad_verdict = verdict;
   }
   f->last_bad = index;
   f->last_bad_verdict = verdict;
}

uint32_t
cap_rec_frames_start(const cap_rec_frames *f)
{
   uint32_t pre;

   if (f->start_fixed)
      return f->start;
   if (f->start_lost)
      return CAP_REC_START_MAX;
   /* 起点还没定：起步窗口里最后一帧坏帧之后那一帧（短片看不到窗口时也按这个口径） */
   pre = f->warm_last_bad == CAP_REC_NO_FRAME ? 0u : f->warm_last_bad + 1u;
   return pre < CAP_REC_START_MAX ? pre : CAP_REC_START_MAX;
}

/* 判读段里判过的帧数与其中场景画面的帧数：起步窗口里排在起点之后的帧按构造都是场景画面（起点紧跟
 * 窗口里最后一帧坏帧），并入判读段一起按比例判；窗口之外的帧由 tail_judged/tail_app 记着。
 * skip 是判读起点之前跳过的帧数，等于起点的帧号。 */
static void
rec_frames_region(const cap_rec_frames *f, uint32_t *judged, uint32_t *app, uint32_t *skipped)
{
   const uint32_t start = cap_rec_frames_start(f);
   const uint32_t moved = f->warm_judged > start ? f->warm_judged - start : 0u;

   *skipped = start;
   *judged = moved + f->tail_judged;
   *app = moved + f->tail_app;
}

int
cap_rec_frames_verdict(const cap_rec_frames *f, const char **reason)
{
   uint32_t judged, app, skipped;

   *reason = "none";
   if (f->judged == 0u) {
      *reason = "no read back frame was judged";
      return 0;
   }
   if (f->black > 0u) {
      *reason = "black frames in the read back video";
      return 0;
   }
   /* 起步窗口里的 stale 说明抓到了桌面或别的窗口，不是编码起步的糊，一帧也不容忍 */
   if (f->warm_stale > 0u) {
      *reason = "stale frames in the encoder start-up window";
      return 0;
   }
   /* 起步窗口之外、判读起点之前的 stale 同样不容忍：起点跟着读回画面走之后这一段能有十几帧长，
    * 只当成"糊"吞掉就会把抓到桌面或别的窗口那件事藏起来 */
   if (f->pre_stale > 0u) {
      *reason = "stale frame before the read back judging start";
      return 0;
   }
   /* 起步糊一直不收敛：前 CAP_REC_START_MAX 帧里一帧探针画面都没有，判读没有起点 */
   if (f->start_lost) {
      *reason = "no probe scene frame within the first 32 frames of the read back video";
      return 0;
   }
   rec_frames_region(f, &judged, &app, &skipped);
   (void)skipped;
   if (judged == 0u) {
      *reason = "no probe scene frame after the encoder start-up";
      return 0;
   }
   if ((double)app < CAP_RUN_APP_FRAC * (double)judged) {
      *reason = "read back frames below 95% probe scene after the encoder start-up";
      return 0;
   }
   return 1;
}

void
cap_rec_frames_line(char *out, size_t sz, const cap_rec_frames *f)
{
   char fb[32] = "-";
   char lb[32] = "-";

   if (f->first_bad != CAP_REC_NO_FRAME) {
      snprintf(fb, sizeof(fb), "%u:%s", (unsigned)f->first_bad, cap_verdict_name(f->first_bad_verdict));
   }
   if (f->last_bad != CAP_REC_NO_FRAME) {
      snprintf(lb, sizeof(lb), "%u:%s", (unsigned)f->last_bad, cap_verdict_name(f->last_bad_verdict));
   }
   {
      uint32_t judged, app, skipped;

      rec_frames_region(f, &judged, &app, &skipped);
      snprintf(out, sz,
               "REC frames judged=%u app=%u black=%u stale=%u other=%u first_bad=%s last_bad=%s warm=%u warm_app=%u "
               "tail=%u tail_app=%u tail_stale=%u skip=%u",
               (unsigned)f->judged, (unsigned)f->app, (unsigned)f->black, (unsigned)f->stale, (unsigned)f->other, fb,
               lb, (unsigned)f->warm_judged, (unsigned)f->warm_app, (unsigned)judged, (unsigned)app,
               (unsigned)f->tail_stale, (unsigned)skipped);
   }
}

void
cap_rec_color_line(char *out, size_t sz, const char *pair, const uint8_t written[3], const uint8_t readback[3],
                   const cap_frame *rb)
{
   snprintf(out, sz,
            "REC color=%s written=%u,%u,%u readback=%u,%u,%u readback_verdict=%s readback_bg=%.1f "
            "readback_black=%.1f",
            pair, (unsigned)written[0], (unsigned)written[1], (unsigned)written[2], (unsigned)readback[0],
            (unsigned)readback[1], (unsigned)readback[2], cap_verdict_name(rb->verdict), rb->bg_frac * 100.0,
            rb->black_frac * 100.0);
}

/* ---- 看门狗 ----------------------------------------------------------------------------------------- */

static SRWLOCK g_rec_watch_lock = SRWLOCK_INIT;
static char g_rec_watch_stage[64] = "setup";
static LONGLONG g_rec_watch_deadline;
static HANDLE g_rec_watch_done;
static HANDLE g_rec_watch_changed;
static volatile LONG g_rec_written;
static volatile LONG g_rec_readback;
static char g_rec_test_name[8] = "sw-cpu";

/* 换阶段：阶段名整串复制，期限从现在起算 CAP_REC_STAGE_MS */
static void
rec_watch_stage(int stage)
{
   AcquireSRWLockExclusive(&g_rec_watch_lock);
   snprintf(g_rec_watch_stage, sizeof(g_rec_watch_stage), "%s", cap_rec_stage_name(stage));
   g_rec_watch_deadline = (LONGLONG)(GetTickCount64() + CAP_REC_STAGE_MS);
   ReleaseSRWLockExclusive(&g_rec_watch_lock);
   if (g_rec_watch_changed != NULL) {
      SetEvent(g_rec_watch_changed);
   }
}

/* 期限到了仍未换阶段：写阶段 FAIL 行与汇总行后结束进程。不做清理：此时编码器可能停在驱动里 */
static DWORD WINAPI
rec_watchdog(LPVOID unused)
{
   (void)unused;
   for (;;) {
      HANDLE h[2];
      char stage[sizeof(g_rec_watch_stage)];
      LONGLONG now, deadline;

      h[0] = g_rec_watch_done;
      h[1] = g_rec_watch_changed;
      AcquireSRWLockShared(&g_rec_watch_lock);
      now = (LONGLONG)GetTickCount64();
      deadline = g_rec_watch_deadline;
      memcpy(stage, g_rec_watch_stage, sizeof(stage));
      ReleaseSRWLockShared(&g_rec_watch_lock);
      if (now >= deadline) {
         const HRESULT hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);

         printf("REC stage=%s FAIL call=watchdog hr=0x%08lX\n", stage, (unsigned long)hr);
         /* readback 是读回阶段到点时已读出的样本数：读回卡住时看得出 MP4 里的帧数是否远多于写入数 */
         printf("TEST cap_rec_%s FAIL written=%ld readback=%ld reason=stage timeout\n", g_rec_test_name,
                (long)g_rec_written, (long)g_rec_readback);
         printf("RESULT pass=0 fail=1 skip=0 exit=1\n");
         fflush(stdout);
         TerminateProcess(GetCurrentProcess(), 1);
      }
      if (WaitForMultipleObjects(2, h, FALSE, (DWORD)(deadline - now)) == WAIT_OBJECT_0) {
         return 0;
      }
   }
}

static void
rec_watch_start(const char *test_name)
{
   HANDLE t = NULL;

   snprintf(g_rec_test_name, sizeof(g_rec_test_name), "%s", test_name);
   g_rec_watch_done = CreateEventW(NULL, TRUE, FALSE, NULL);
   g_rec_watch_changed = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (g_rec_watch_done != NULL && g_rec_watch_changed != NULL) {
      t = CreateThread(NULL, 0, rec_watchdog, NULL, 0, NULL);
   }
   if (t != NULL) {
      CloseHandle(t);
   } else {
      printf("INFO the watchdog could not be started (error %lu); the run has no time limit\n",
             (unsigned long)GetLastError());
   }
   rec_watch_stage(CAP_REC_STAGE_SETUP);
}

static void
rec_watch_stop(void)
{
   if (g_rec_watch_done != NULL) {
      SetEvent(g_rec_watch_done);
   }
}

/* ---- 输出行 ----------------------------------------------------------------------------------------- */

static void
rec_stage_ok(int stage, ULONGLONG t0)
{
   printf("REC stage=%s ok ms=%llu\n", cap_rec_stage_name(stage), (unsigned long long)(GetTickCount64() - t0));
}

static void
rec_stage_fail(int stage, const char *call, HRESULT hr)
{
   printf("REC stage=%s FAIL call=%s hr=0x%08lX\n", cap_rec_stage_name(stage), call, (unsigned long)hr);
}

/* ---- 帧的拷出与 NV12 样本 ---------------------------------------------------------------------------- */

typedef struct rec_staging {
   ID3D11Texture2D *tex;
   uint32_t w, h;
} rec_staging;

/* 按纹理的尺寸与格式取一块 STAGING 纹理，尺寸变了就重建 */
static HRESULT
rec_staging_get(rec_staging *st, ID3D11Device *dev, const D3D11_TEXTURE2D_DESC *src)
{
   D3D11_TEXTURE2D_DESC d;
   HRESULT hr;

   if (st->tex != NULL && st->w == src->Width && st->h == src->Height) {
      return S_OK;
   }
   if (st->tex != NULL) {
      st->tex->lpVtbl->Release(st->tex);
      st->tex = NULL;
   }
   d = *src;
   d.MipLevels = 1;
   d.ArraySize = 1;
   d.SampleDesc.Count = 1;
   d.SampleDesc.Quality = 0;
   d.Usage = D3D11_USAGE_STAGING;
   d.BindFlags = 0;
   d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   d.MiscFlags = 0;
   hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &st->tex);
   if (FAILED(hr) || st->tex == NULL) {
      st->tex = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   st->w = src->Width;
   st->h = src->Height;
   return S_OK;
}

/* 把一帧拷到普通内存的 BGRA。dst 按 dst_pitch 一行，拷 out_w x out_h（不超出帧）。失败时 call 写出
 * 停在哪一个调用。返回 HRESULT */
static HRESULT
rec_copy_bgra(rec_staging *st, ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, uint8_t *dst,
              uint32_t dst_pitch, uint32_t out_w, uint32_t out_h, char *call, size_t callsz)
{
   D3D11_TEXTURE2D_DESC desc;
   D3D11_MAPPED_SUBRESOURCE mp;
   HRESULT hr;

   snprintf(call, callsz, "ID3D11Texture2D::GetDesc");
   tex->lpVtbl->GetDesc(tex, &desc);
   if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
      return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
   }
   if (out_w > desc.Width || out_h > desc.Height) {
      return E_INVALIDARG;
   }
   snprintf(call, callsz, "ID3D11Device::CreateTexture2D");
   hr = rec_staging_get(st, dev, &desc);
   if (FAILED(hr)) {
      return hr;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)st->tex, (ID3D11Resource *)tex);
   snprintf(call, callsz, "ID3D11DeviceContext::Map");
   memset(&mp, 0, sizeof(mp));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st->tex, 0, D3D11_MAP_READ, 0, &mp);
   if (FAILED(hr) || mp.pData == NULL) {
      return FAILED(hr) ? hr : E_FAIL;
   }
   if (mp.RowPitch < out_w * 4u) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
      return E_INVALIDARG;
   }
   for (uint32_t y = 0; y < out_h; y++) {
      memcpy(dst + (size_t)y * (size_t)dst_pitch, (const uint8_t *)mp.pData + (size_t)y * (size_t)mp.RowPitch,
             (size_t)out_w * 4u);
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st->tex, 0);
   return S_OK;
}

/* 一帧系统内存的 NV12 写进 Sink Writer。返回 WriteSample 的 HRESULT */
static HRESULT
rec_write_nv12(IMFSinkWriter *writer, DWORD stream, const uint8_t *nv12, uint32_t w, uint32_t h, LONGLONG time,
               LONGLONG duration)
{
   IMFMediaBuffer *buf = NULL;
   IMFSample *sample = NULL;
   BYTE *p = NULL;
   const DWORD bytes = (DWORD)((uint64_t)w * h * 3u / 2u);
   HRESULT hr;

   hr = MFCreateMemoryBuffer(bytes, &buf);
   if (SUCCEEDED(hr)) {
      hr = IMFMediaBuffer_Lock(buf, &p, NULL, NULL);
   }
   if (SUCCEEDED(hr)) {
      memcpy(p, nv12, (size_t)bytes);
      (void)IMFMediaBuffer_Unlock(buf);
      hr = IMFMediaBuffer_SetCurrentLength(buf, bytes);
   }
   if (SUCCEEDED(hr)) {
      hr = MFCreateSample(&sample);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_AddBuffer(sample, buf);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_SetSampleTime(sample, time);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_SetSampleDuration(sample, duration);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSinkWriter_WriteSample(writer, stream, sample);
   }
   if (sample != NULL) {
      IMFSample_Release(sample);
   }
   if (buf != NULL) {
      IMFMediaBuffer_Release(buf);
   }
   return hr;
}

/* ---- GPU 输入：探针自己的纹理池与 DXGI 表面缓冲的样本 ------------------------------------------------ */

/* WGC 的帧纹理会被帧池复用，不能直接把它的表面交给 Sink Writer；每帧先拷进下面这几张纹理。三张轮换，
 * 编码器还在读上一张时不会写到同一张上。纹理按可渲染 + 可作着色器资源建：视频处理器要能采样它，
 * Sink Writer 插入的视频处理器读这一张（配软件编码器时经本驱动的拷贝与映射读回，见文件头）。 */
#define CAP_REC_POOL 3
typedef struct rec_pool {
   ID3D11Texture2D *tex[CAP_REC_POOL];
   uint32_t w, h;
   unsigned next;
} rec_pool;

static void
rec_pool_close(rec_pool *p)
{
   for (unsigned i = 0; i < CAP_REC_POOL; i++) {
      if (p->tex[i] != NULL) {
         p->tex[i]->lpVtbl->Release(p->tex[i]);
         p->tex[i] = NULL;
      }
   }
   p->w = 0u;
   p->h = 0u;
}

/* 把一帧从 src 拷进纹理池的下一张。src 须是 B8G8R8A8_UNORM 且不小于 w x h。*out 是拷好的那张，
 * 引用仍由纹理池持有 */
static HRESULT
rec_pool_copy(rec_pool *p, ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *src, uint32_t w, uint32_t h,
              ID3D11Texture2D **out, char *call, size_t callsz)
{
   D3D11_TEXTURE2D_DESC sd;
   ID3D11Texture2D *dst;
   HRESULT hr;

   snprintf(call, callsz, "ID3D11Texture2D::GetDesc");
   src->lpVtbl->GetDesc(src, &sd);
   if (sd.Format != DXGI_FORMAT_B8G8R8A8_UNORM || sd.Width < w || sd.Height < h) {
      return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
   }
   if (p->w != w || p->h != h) {
      rec_pool_close(p);
   }
   if (p->tex[0] == NULL) {
      D3D11_TEXTURE2D_DESC d;

      memset(&d, 0, sizeof(d));
      d.Width = w;
      d.Height = h;
      d.MipLevels = 1;
      d.ArraySize = 1;
      d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d.SampleDesc.Count = 1;
      d.Usage = D3D11_USAGE_DEFAULT;
      d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      snprintf(call, callsz, "ID3D11Device::CreateTexture2D");
      for (unsigned i = 0; i < CAP_REC_POOL; i++) {
         hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &p->tex[i]);
         if (FAILED(hr) || p->tex[i] == NULL) {
            rec_pool_close(p);
            return FAILED(hr) ? hr : E_FAIL;
         }
      }
      p->w = w;
      p->h = h;
   }
   dst = p->tex[p->next];
   p->next = (p->next + 1u) % CAP_REC_POOL;
   snprintf(call, callsz, "ID3D11DeviceContext::CopySubresourceRegion");
   ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)dst, 0, 0, 0, 0, (ID3D11Resource *)src, 0, NULL);
   *out = dst;
   return S_OK;
}

/* 一张 RGB32 的纹理包成 DXGI 表面缓冲的样本写出。缓冲与样本拿住纹理的引用，写完之后释放。
 * 表面缓冲要先用 GetMaxLength 取得平面大小再 SetCurrentLength，否则部分编码器按长度 0 拒收
 * （Chromium 的 InitializeSampleFromTexture 与 ProcessInput 两处都这样做）[参考: ext-src/
 * chromium-mf-encode/mf_helpers.cc 的 InitializeSampleFromTexture]。写之前 Flush 一次 D3D11 上下文，NVIDIA 的 MFT 才看得到
 * 刚拷进纹理的数据 [参考: ext-src/chromium-mf-encode/media_foundation_video_encode_accelerator_win.cc 的 PopulateInputSampleBuffer] */
static HRESULT
rec_write_surface(IMFSinkWriter *writer, DWORD stream, ID3D11Texture2D *tex, ID3D11DeviceContext *ctx, LONGLONG time,
                  LONGLONG duration)
{
   IMFMediaBuffer *buf = NULL;
   IMFSample *sample = NULL;
   HRESULT hr;

   hr = MFCreateDXGISurfaceBuffer(&IID_ID3D11Texture2D, (IUnknown *)(void *)tex, 0, FALSE, &buf);
   if (SUCCEEDED(hr) && buf != NULL) {
      DWORD len = 0;

      hr = IMFMediaBuffer_GetMaxLength(buf, &len);
      if (SUCCEEDED(hr)) {
         hr = IMFMediaBuffer_SetCurrentLength(buf, len);
      }
   }
   if (SUCCEEDED(hr) && buf != NULL) {
      hr = MFCreateSample(&sample);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_AddBuffer(sample, buf);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_SetSampleTime(sample, time);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSample_SetSampleDuration(sample, duration);
   }
   if (SUCCEEDED(hr) && ctx != NULL) {
      ctx->lpVtbl->Flush(ctx);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFSinkWriter_WriteSample(writer, stream, sample);
   }
   if (sample != NULL) {
      IMFSample_Release(sample);
   }
   if (buf != NULL) {
      IMFMediaBuffer_Release(buf);
   }
   return FAILED(hr) ? hr : S_OK;
}

/* 输出与输入的两种类型。output 为 1 时是该编码的 H.264 类型，否则是 NV12 输入类型 */
static HRESULT
rec_make_type(int output, uint32_t w, uint32_t h, IMFMediaType **out)
{
   IMFMediaType *t = NULL;
   HRESULT hr = MFCreateMediaType(&t);

   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, output ? &MFVideoFormat_H264 : &MFVideoFormat_NV12);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)w << 32) | h);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)CAP_REC_FPS << 32) | 1u);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1u);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
   }
   if (SUCCEEDED(hr) && output) {
      hr = IMFMediaType_SetUINT32(t, &MF_MT_AVG_BITRATE, CAP_REC_BITRATE);
      if (SUCCEEDED(hr)) {
         hr = IMFMediaType_SetUINT32(t, &MF_MT_MPEG2_PROFILE, (UINT32)eAVEncH264VProfile_Main);
      }
   }
   if (SUCCEEDED(hr) && !output) {
      /* 正值 = 自上而下；探针的帧是自上而下的 BGRA 换来的 */
      hr = IMFMediaType_SetUINT32(t, &MF_MT_DEFAULT_STRIDE, w);
   }
   if (FAILED(hr) && t != NULL) {
      IMFMediaType_Release(t);
      t = NULL;
   }
   *out = t;
   return hr;
}

/* 读回的 RGB32 类型 */
static HRESULT
rec_make_rgb32(uint32_t w, uint32_t h, IMFMediaType **out)
{
   IMFMediaType *t = NULL;
   HRESULT hr = MFCreateMediaType(&t);

   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)w << 32) | h);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT32(t, &MF_MT_DEFAULT_STRIDE, w * 4u);
   }
   if (FAILED(hr) && t != NULL) {
      IMFMediaType_Release(t);
      t = NULL;
   }
   *out = t;
   return hr;
}

/* GPU 输入的 RGB32 类型：纹理是 B8G8R8A8_UNORM，自上而下，行距为宽度 x 4 */
static HRESULT
rec_make_input_rgb32(uint32_t w, uint32_t h, IMFMediaType **out)
{
   IMFMediaType *t = NULL;
   HRESULT hr = MFCreateMediaType(&t);

   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &MFVideoFormat_RGB32);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)w << 32) | h);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_FRAME_RATE, ((UINT64)CAP_REC_FPS << 32) | 1u);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT64(t, &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1u);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT32(t, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
   }
   if (SUCCEEDED(hr)) {
      hr = IMFMediaType_SetUINT32(t, &MF_MT_DEFAULT_STRIDE, w * 4u);
   }
   if (FAILED(hr) && t != NULL) {
      IMFMediaType_Release(t);
      t = NULL;
   }
   *out = t;
   return hr;
}

/* ---- 编码器 ----------------------------------------------------------------------------------------- */

/* 取 Sink Writer 为该流选用的编码器：逐个序号取变换，取到 MFT_CATEGORY_VIDEO_ENCODER 的一个，
 * 读它的友好名与硬件 URL。取不到时返回失败 */
static HRESULT
rec_encoder_get(IMFSinkWriter *writer, DWORD stream, WCHAR **friendly, WCHAR **url)
{
   IMFSinkWriterEx *ex = NULL;
   HRESULT hr = IMFSinkWriter_QueryInterface(writer, &IID_IMFSinkWriterEx, (void **)&ex);
   int found = 0;

   if (FAILED(hr) || ex == NULL) {
      return FAILED(hr) ? hr : E_NOINTERFACE;
   }
   for (DWORD i = 0; !found; i++) {
      GUID category;
      IMFTransform *t = NULL;

      if (FAILED(IMFSinkWriterEx_GetTransformForStream(ex, stream, i, &category, &t))) {
         break;
      }
      if (IsEqualGUID(&category, &MFT_CATEGORY_VIDEO_ENCODER)) {
         IMFAttributes *attrs = NULL;

         found = 1;
         if (SUCCEEDED(IMFTransform_GetAttributes(t, &attrs)) && attrs != NULL) {
            (void)IMFAttributes_GetAllocatedString(attrs, &MFT_FRIENDLY_NAME_Attribute, friendly, NULL);
            (void)IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, url, NULL);
            IMFAttributes_Release(attrs);
         }
      }
      IMFTransform_Release(t);
   }
   IMFSinkWriterEx_Release(ex);
   return found ? S_OK : E_FAIL;
}

/* 查 D3D12 的 VIDEO_ENCODER_CODEC 是否支持 H.264。dm 是可能的 HRESULT，supported 是结论。
 * 返回 1 查询成功（supported 有效），0 查询失败（*hr 写出原因） */
static int
rec_hw_codec_supported(ID3D12Device *dev, HRESULT *hr)
{
   ID3D12VideoDevice *vd = NULL;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC data;
   HRESULT h;

   h = ID3D12Device_QueryInterface(dev, &CAP_IID_D3D12_VIDEO_DEVICE, (void **)&vd);
   if (FAILED(h) || vd == NULL) {
      *hr = FAILED(h) ? h : E_NOINTERFACE;
      return 0;
   }
   memset(&data, 0, sizeof(data));
   data.Codec = D3D12_VIDEO_ENCODER_CODEC_H264;
   h = ID3D12VideoDevice_CheckFeatureSupport(vd, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &data, (UINT)sizeof(data));
   ID3D12VideoDevice_Release(vd);
   *hr = h;
   if (FAILED(h)) {
      return 0;
   }
   return data.IsSupported ? 1 : 0x100; /* 1 = 支持，0x100 = 查询成功但不支持 */
}

/* ---- 诊断行：变换链、编码器列举与系统录制状态 -------------------------------------------------------- */

/* 打印 Sink Writer 为该流接上的全部变换。逐个序号取到失败为止（MF_E_INVALIDINDEX 表示没有下一个）。
 * 每种组合都打：sw-cpu 通常只有编码器一个，sw-gpu 另有一个视频处理器 [推断] */
static void
rec_print_transforms(IMFSinkWriter *writer, DWORD stream)
{
   IMFSinkWriterEx *ex = NULL;
   HRESULT hr = IMFSinkWriter_QueryInterface(writer, &IID_IMFSinkWriterEx, (void **)&ex);

   if (FAILED(hr) || ex == NULL) {
      printf("INFO the Sink Writer has no transform chain to read (IMFSinkWriterEx hr=0x%08lX)\n",
             (unsigned long)hr);
      return;
   }
   for (unsigned i = 0; i < 32u; i++) {
      GUID category;
      IMFTransform *t = NULL;
      IMFAttributes *attrs = NULL;
      WCHAR *friendly = NULL, *url = NULL;
      char fb[256] = "-", ub[512] = "-", line[1024];

      hr = IMFSinkWriterEx_GetTransformForStream(ex, stream, i, &category, &t);
      if (FAILED(hr)) {
         if (hr != MF_E_INVALIDINDEX) {
            printf("INFO the transform chain could not be read past index %u (hr=0x%08lX)\n", i,
                   (unsigned long)hr);
         }
         break;
      }
      if (SUCCEEDED(IMFTransform_GetAttributes(t, &attrs)) && attrs != NULL) {
         (void)IMFAttributes_GetAllocatedString(attrs, &MFT_FRIENDLY_NAME_Attribute, &friendly, NULL);
         (void)IMFAttributes_GetAllocatedString(attrs, &MFT_ENUM_HARDWARE_URL_Attribute, &url, NULL);
         IMFAttributes_Release(attrs);
      }
      if (friendly != NULL) {
         (void)WideCharToMultiByte(CP_UTF8, 0, friendly, -1, fb, (int)sizeof(fb), NULL, NULL);
      }
      if (url != NULL) {
         (void)WideCharToMultiByte(CP_UTF8, 0, url, -1, ub, (int)sizeof(ub), NULL, NULL);
      }
      cap_rec_transform_line(line, sizeof(line), i, &category, fb, ub);
      printf("%s\n", line);
      CoTaskMemFree(friendly);
      CoTaskMemFree(url);
      IMFTransform_Release(t);
   }
   IMFSinkWriterEx_Release(ex);
}

/* 变换链里的视频处理器关掉帧率转换（MF_XVP_DISABLE_FRC = TRUE），每个视频处理器打一行。返回找到的视频处理器
 * 个数；变换链读不到（Sink Writer 还没建好它）时返回 0。样本时刻已按写入序号排（见文件头），这一项防的是
 * 视频处理器仍按自己的输出节拍补帧 [推断]。 */
static unsigned
rec_disable_frc(IMFSinkWriter *writer, DWORD stream)
{
   IMFSinkWriterEx *ex = NULL;
   unsigned found = 0;

   if (FAILED(IMFSinkWriter_QueryInterface(writer, &IID_IMFSinkWriterEx, (void **)&ex)) || ex == NULL) {
      return 0;
   }
   for (DWORD i = 0; i < 32u; i++) {
      GUID category;
      IMFTransform *t = NULL;
      IMFAttributes *attrs = NULL;
      HRESULT hr;

      if (FAILED(IMFSinkWriterEx_GetTransformForStream(ex, stream, i, &category, &t))) {
         break;
      }
      if (IsEqualGUID(&category, &MFT_CATEGORY_VIDEO_PROCESSOR)) {
         found++;
         hr = IMFTransform_GetAttributes(t, &attrs);
         if (SUCCEEDED(hr) && attrs != NULL) {
            hr = IMFAttributes_SetUINT32(attrs, &CAP_MF_XVP_DISABLE_FRC, TRUE);
            IMFAttributes_Release(attrs);
         } else if (SUCCEEDED(hr)) {
            hr = E_NOINTERFACE;
         }
         printf("REC transform[%lu] disable_frc hr=0x%08lX\n", (unsigned long)i, (unsigned long)hr);
      }
      IMFTransform_Release(t);
   }
   IMFSinkWriterEx_Release(ex);
   return found;
}

/* hw 与 hw-gpu 组合的 Sink Writer 没有选本项目的 HMFT 时，探针照 Sink Writer 的接法把同一组设置交给它逐步试：
 * 按硬件 H.264 编码器枚举、按友好名找到它、激活、解锁异步、交同一个设备管理器（hw 是 D3D12，hw-gpu 是 D3D11）、设同样的 H.264
 * 输出类型与 NV12 输入类型。每步一行 REC-HWTRY step=<调用> hr=<值>，停在第一个失败的一步，末行写结论。
 * 全部接受时，没选中的原因在 Sink Writer 的选择一侧（例如它按"批准的插件"策略枚举，见 REC-ENUM approved）；
 * 某一步拒收时，原因在 HMFT 或驱动报的编码能力一侧，拒收的细节看本进程的 d3d12umd 日志。只记录，不改结论。 */
static void
rec_hw_try(IMFDXGIDeviceManager *manager, uint32_t w, uint32_t h)
{
   const MFT_REGISTER_TYPE_INFO out_info = { MFMediaType_Video, MFVideoFormat_H264 };
   IMFActivate **acts = NULL;
   IMFActivate *ours = NULL;
   IMFTransform *t = NULL;
   IMFAttributes *attrs = NULL;
   IMFMediaType *type = NULL;
   UINT count = 0;
   const char *step = "MFTEnumEx";
   char line[256];
   HRESULT hr;

   hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, NULL, &out_info,
                  &acts, &count);
   printf("REC-HWTRY step=%s hr=0x%08lX count=%u\n", step, (unsigned long)hr, SUCCEEDED(hr) ? (unsigned)count : 0u);
   if (SUCCEEDED(hr) && acts != NULL) {
      for (UINT i = 0; i < count; i++) {
         WCHAR *friendly = NULL;

         if (acts[i] == NULL) {
            continue;
         }
         (void)IMFAttributes_GetAllocatedString((IMFAttributes *)(void *)acts[i], &MFT_FRIENDLY_NAME_Attribute,
                                                &friendly, NULL);
         if (ours == NULL && friendly != NULL && wcscmp(friendly, CAP_REC_HW_FRIENDLY) == 0) {
            ours = acts[i];
            ours->lpVtbl->AddRef(ours);
         }
         CoTaskMemFree(friendly);
         acts[i]->lpVtbl->Release(acts[i]);
      }
   }
   CoTaskMemFree(acts);
   if (SUCCEEDED(hr) && ours == NULL) {
      step = "find(Microsoft AVC DX12 Encoder HMFT)";
      hr = MF_E_NOT_FOUND;
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   if (SUCCEEDED(hr)) {
      step = "IMFActivate::ActivateObject";
      hr = ours->lpVtbl->ActivateObject(ours, &IID_IMFTransform, (void **)&t);
      if (SUCCEEDED(hr) && t == NULL) {
         hr = E_NOINTERFACE;
      }
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   if (SUCCEEDED(hr)) {
      step = "MF_TRANSFORM_ASYNC_UNLOCK";
      hr = IMFTransform_GetAttributes(t, &attrs);
      if (SUCCEEDED(hr) && attrs != NULL) {
         hr = IMFAttributes_SetUINT32(attrs, &MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
         IMFAttributes_Release(attrs);
      } else if (SUCCEEDED(hr)) {
         hr = E_NOINTERFACE;
      }
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   if (SUCCEEDED(hr)) {
      step = "MFT_MESSAGE_SET_D3D_MANAGER";
      hr = IMFTransform_ProcessMessage(t, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)(void *)manager);
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   if (SUCCEEDED(hr)) {
      step = "IMFTransform::SetOutputType";
      hr = rec_make_type(1, w, h, &type);
      if (SUCCEEDED(hr)) {
         hr = IMFTransform_SetOutputType(t, 0, type, 0);
      }
      if (type != NULL) {
         IMFMediaType_Release(type);
         type = NULL;
      }
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   if (SUCCEEDED(hr)) {
      step = "IMFTransform::SetInputType";
      hr = rec_make_type(0, w, h, &type);
      if (SUCCEEDED(hr)) {
         hr = IMFTransform_SetInputType(t, 0, type, 0);
      }
      if (type != NULL) {
         IMFMediaType_Release(type);
         type = NULL;
      }
      printf("REC-HWTRY step=%s hr=0x%08lX\n", step, (unsigned long)hr);
   }
   cap_rec_hwtry_result_line(line, sizeof(line), SUCCEEDED(hr) ? NULL : step, hr);
   printf("%s\n", line);
   if (t != NULL) {
      IMFTransform_Release(t);
   }
   if (ours != NULL) {
      (void)ours->lpVtbl->ShutdownObject(ours);
      ours->lpVtbl->Release(ours);
   }
}

/* 按给出的枚举标志列一组 H.264 编码器。MFTEnumEx 的排序在同一声明里给出，结果只记录 */
static void
rec_enum_group(const char *group, UINT32 flags)
{
   const MFT_REGISTER_TYPE_INFO in = { MFMediaType_Video, MFVideoFormat_H264 };
   IMFActivate **acts = NULL;
   UINT count = 0;
   HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, NULL, &in, &acts, &count);
   char line[512];

   cap_rec_enum_header_line(line, sizeof(line), group, SUCCEEDED(hr) ? (unsigned)count : 0u, hr);
   printf("%s\n", line);
   if (SUCCEEDED(hr) && acts != NULL) {
      for (unsigned i = 0; i < count; i++) {
         WCHAR *friendly = NULL;
         char fb[256] = "-";

         if (acts[i] != NULL) {
            /* IMFActivate 继承 IMFAttributes，基类的槽位在同一位置；经 void 转换避开指针类型的告警 */
            (void)IMFAttributes_GetAllocatedString((IMFAttributes *)(void *)acts[i], &MFT_FRIENDLY_NAME_Attribute,
                                                   &friendly, NULL);
         }
         if (friendly != NULL) {
            (void)WideCharToMultiByte(CP_UTF8, 0, friendly, -1, fb, (int)sizeof(fb), NULL, NULL);
         }
         cap_rec_enum_item_line(line, sizeof(line), group, i, fb);
         printf("%s\n", line);
         CoTaskMemFree(friendly);
         if (acts[i] != NULL) {
            acts[i]->lpVtbl->Release(acts[i]);
         }
      }
   }
   CoTaskMemFree(acts);
}

/* Windows.Media.AppRecording 的 C 视图：idl 只有声明、没有说明页，调用与输出按 idl 的属性名原样写，
 * 不解释细项含义。槽位 6 起按 idl 的声明顺序（propget 各占一个）。 */
typedef struct rec_winrt_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
} rec_winrt_vtbl;
typedef struct rec_winrt {
   const rec_winrt_vtbl *lpVtbl;
} rec_winrt;

typedef struct rec_apprec_statics rec_apprec_statics;
typedef struct rec_apprec_manager rec_apprec_manager;
typedef struct rec_apprec_status rec_apprec_status;
typedef struct rec_apprec_details rec_apprec_details;

typedef struct rec_apprec_statics_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *GetDefault)(void *self, rec_apprec_manager **result);
} rec_apprec_statics_vtbl;
struct rec_apprec_statics {
   const rec_apprec_statics_vtbl *lpVtbl;
};

typedef struct rec_apprec_manager_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *GetStatus)(void *self, rec_apprec_status **result);
} rec_apprec_manager_vtbl;
struct rec_apprec_manager {
   const rec_apprec_manager_vtbl *lpVtbl;
};

typedef struct rec_apprec_status_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_CanRecord)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_CanRecordTimeSpan)(void *self, unsigned char *value);
   void *get_HistoricalBufferDuration;
   HRESULT(STDMETHODCALLTYPE *get_Details)(void *self, rec_apprec_details **result);
} rec_apprec_status_vtbl;
struct rec_apprec_status {
   const rec_apprec_status_vtbl *lpVtbl;
};

typedef struct rec_apprec_details_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(void *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(void *self);
   ULONG(STDMETHODCALLTYPE *Release)(void *self);
   HRESULT(STDMETHODCALLTYPE *GetIids)(void *self, ULONG *count, IID **iids);
   HRESULT(STDMETHODCALLTYPE *GetRuntimeClassName)(void *self, HSTRING *name);
   HRESULT(STDMETHODCALLTYPE *GetTrustLevel)(void *self, TrustLevel *level);
   HRESULT(STDMETHODCALLTYPE *get_IsAnyAppBroadcasting)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsCaptureResourceUnavailable)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsGameStreamInProgress)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsTimeSpanRecordingDisabled)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsGpuConstrained)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsAppInactive)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsBlockedForApp)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsDisabledByUser)(void *self, unsigned char *value);
   HRESULT(STDMETHODCALLTYPE *get_IsDisabledBySystem)(void *self, unsigned char *value);
} rec_apprec_details_vtbl;
struct rec_apprec_details {
   const rec_apprec_details_vtbl *lpVtbl;
};

/* 只需激活工厂这一个 IID；manager、status 与 details 由前面几个方法按各自的返回类型给出 */
static const GUID REC_IID_APPREC_STATICS = { 0x50e709f7, 0x38ce, 0x4bd3,
                                              { 0x9d, 0xb2, 0xe7, 0x2b, 0xbe, 0x9d, 0xe1, 0x1d } };

static void
rec_winrt_release(void *obj)
{
   if (obj != NULL) {
      ((const rec_winrt *)obj)->lpVtbl->Release(obj);
   }
}

/* 读系统录制状态。任何一步失败只写一句 hr 与调用名；激活失败（类未注册）同样是这一句，不算失败 */
static void
rec_apprec(void)
{
   const WCHAR cls_name[] = L"Windows.Media.AppRecording.AppRecordingManager";
   HSTRING cls = NULL;
   rec_apprec_statics *statics = NULL;
   rec_apprec_manager *manager = NULL;
   rec_apprec_status *status = NULL;
   rec_apprec_details *details = NULL;
   unsigned char can_record = 0, can_record_ts = 0;
   HRESULT hr;

   hr = WindowsCreateString(cls_name, (UINT32)wcslen(cls_name), &cls);
   if (FAILED(hr) || cls == NULL) {
      printf("REC-APPREC hr=0x%08lX call=WindowsCreateString\n", (unsigned long)hr);
      return;
   }
   hr = RoGetActivationFactory(cls, &REC_IID_APPREC_STATICS, (void **)&statics);
   WindowsDeleteString(cls);
   if (FAILED(hr) || statics == NULL) {
      printf("REC-APPREC hr=0x%08lX call=RoGetActivationFactory(Windows.Media.AppRecording.AppRecordingManager)\n",
             (unsigned long)hr);
      return;
   }
   hr = statics->lpVtbl->GetDefault(statics, &manager);
   if (FAILED(hr) || manager == NULL) {
      printf("REC-APPREC hr=0x%08lX call=IAppRecordingManagerStatics::GetDefault\n", (unsigned long)hr);
      goto out;
   }
   hr = manager->lpVtbl->GetStatus(manager, &status);
   if (FAILED(hr) || status == NULL) {
      printf("REC-APPREC hr=0x%08lX call=IAppRecordingManager::GetStatus\n", (unsigned long)hr);
      goto out;
   }
   hr = status->lpVtbl->get_CanRecord(status, &can_record);
   if (FAILED(hr)) {
      printf("REC-APPREC hr=0x%08lX call=IAppRecordingStatus::CanRecord\n", (unsigned long)hr);
      goto out;
   }
   hr = status->lpVtbl->get_CanRecordTimeSpan(status, &can_record_ts);
   if (FAILED(hr)) {
      printf("REC-APPREC hr=0x%08lX call=IAppRecordingStatus::CanRecordTimeSpan\n", (unsigned long)hr);
      goto out;
   }
   printf("REC-APPREC hr=0x%08lX can_record=%u can_record_timespan=%u\n", (unsigned long)hr,
          (unsigned)can_record, (unsigned)can_record_ts);
   hr = status->lpVtbl->get_Details(status, &details);
   if (FAILED(hr) || details == NULL) {
      printf("REC-APPREC details hr=0x%08lX call=IAppRecordingStatus::Details\n", (unsigned long)hr);
      goto out;
   }
   {
      const struct {
         HRESULT(STDMETHODCALLTYPE *fn)(void *, unsigned char *);
         const char *name;
      } props[] = {
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsAnyAppBroadcasting,
           "is_any_app_broadcasting" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsCaptureResourceUnavailable,
           "is_capture_resource_unavailable" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsGameStreamInProgress,
           "is_game_stream_in_progress" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsTimeSpanRecordingDisabled,
           "is_time_span_recording_disabled" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsGpuConstrained,
           "is_gpu_constrained" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsAppInactive,
           "is_app_inactive" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsBlockedForApp,
           "is_blocked_for_app" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsDisabledByUser,
           "is_disabled_by_user" },
         { (HRESULT(STDMETHODCALLTYPE *)(void *, unsigned char *))details->lpVtbl->get_IsDisabledBySystem,
           "is_disabled_by_system" },
      };
      unsigned char v[9];
      char line[1024];
      size_t n = 0;

      memset(v, 0, sizeof(v));
      for (unsigned i = 0; i < 9u; i++) {
         hr = props[i].fn(details, &v[i]);
         if (FAILED(hr)) {
            printf("REC-APPREC details hr=0x%08lX call=IAppRecordingStatusDetails::%s\n", (unsigned long)hr,
                   props[i].name);
            goto out;
         }
      }
      n = (size_t)snprintf(line, sizeof(line), "REC-APPREC details");
      for (unsigned i = 0; i < 9u && n < sizeof(line); i++) {
         n += (size_t)snprintf(line + n, sizeof(line) - n, " %s=%u", props[i].name, (unsigned)v[i]);
      }
      printf("%s\n", line);
   }
out:
   rec_winrt_release(details);
   rec_winrt_release(status);
   rec_winrt_release(manager);
   rec_winrt_release(statics);
}

/* -enum 与 -apprec 的两组诊断。只记录，不影响汇总结论 */
static void
rec_diagnostics(const cap_rec_opts *o)
{
   if (o->enum_encoders) {
      rec_enum_group("hardware", MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER);
      rec_enum_group("software",
                     MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER);
      /* "批准的插件"策略下的硬件编码器：Sink Writer 内部用什么标志枚举查不到，这一组与 hardware 一组对照，
       * 看没有优先级的本项目 HMFT 在这种策略下列不列出（开发板实测：不列出它） */
      rec_enum_group("approved", MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER_APPROVED_ONLY);
   }
   if (o->apprec) {
      rec_apprec();
   }
}

/* 一帧的首帧对照采样。判读起点最多落在第 CAP_REC_START_MAX 帧（起点跟着读回画面走，见 cap_rec.h），
 * 首帧对照要写出与读回两侧同一帧号的那一帧（方块每帧都在动），因此两侧都给帧号 0～CAP_REC_START_MAX
 * 各留一份采样，不留整帧：写出侧录制时取，读回侧逐帧判读时取。 */
typedef struct rec_head {
   int ok;         /* 判出是探针画面、取到了采样 */
   int have_color; /* 判读区域左上角内侧 12 像素处的 8x8 中位数取到了 */
   int judged;     /* cap_judge_frame 判过（读回一侧用；写出一侧总是 0） */
   cap_rec_sample s;
   cap_frame f; /* 这一帧的判读结论与两种占比（读回一侧用；reason 指向 cap_judge.c 的固定串） */
   uint8_t color[3];
} rec_head;

static void
rec_head_take(rec_head *out, const uint8_t *bgra, uint32_t w, uint32_t h, const cap_region *r, const cap_expect *e)
{
   cap_frame f;

   memset(out, 0, sizeof(*out));
   memset(&f, 0, sizeof(f));
   if (cap_judge_frame(bgra, w * 4u, w, h, r, e, &f) && f.verdict == CAP_VERDICT_APP) {
      out->ok = cap_rec_sample_from_frame(bgra, w * 4u, w, h, r, &f, &out->s);
   }
   out->have_color = rec_median8(bgra, w * 4u, w, h, r->x + 12, r->y + 12, out->color);
}

/* 读回一侧的同一种采样：jf 是这一帧的 cap_judge_frame 结论 */
static void
rec_head_from_frame(rec_head *out, const uint8_t *bgra, uint32_t w, uint32_t h, const cap_region *r,
                    const cap_frame *jf)
{
   memset(out, 0, sizeof(*out));
   out->judged = 1;
   out->f = *jf;
   if (jf->verdict == CAP_VERDICT_APP) {
      out->ok = cap_rec_sample_from_frame(bgra, w * 4u, w, h, r, jf, &out->s);
   }
   out->have_color = rec_median8(bgra, w * 4u, w, h, r->x + 12, r->y + 12, out->color);
}

/* ---- 读回：Source Reader 读解码后的 RGB32 帧 ---------------------------------------------------------- */

/* 读回一个 MP4 的全部视频样本。head 是帧号 0～CAP_REC_START_MAX 的采样表（判读起点那一帧从这里按
 * cap_rec_frames_start 取，起点由读回的画面自己定，不在循环里猜），last 留末帧的 BGRA（自上而下，
 * 宽 w*4），*samples 是样本数，*have 是是否至少有 1 帧。每一帧另按 region（帧内坐标）与 expect 判读，
 * 计进 frames（cap_rec_frames_add，帧号就是读回次序，与写出侧同一帧号），中间帧读错时由它给出第几帧、
 * 哪一类。返回 HRESULT */
static HRESULT
rec_readback(const WCHAR *path, uint32_t w, uint32_t h, rec_head *head, uint8_t *last, uint32_t *samples, int *have,
             const cap_region *region, const cap_expect *expect, cap_rec_frames *frames, char *call, size_t callsz)
{
   IMFAttributes *attrs = NULL;
   IMFSourceReader *reader = NULL;
   IMFMediaType *type = NULL;
   HRESULT hr;
   const size_t need = (size_t)w * h * 4u;

   *samples = 0u;
   *have = 0;
   snprintf(call, callsz, "MFCreateSourceReaderFromURL");
   hr = MFCreateAttributes(&attrs, 1);
   if (SUCCEEDED(hr)) {
      hr = IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
   }
   if (SUCCEEDED(hr)) {
      hr = MFCreateSourceReaderFromURL(path, attrs, &reader);
   }
   if (attrs != NULL) {
      IMFAttributes_Release(attrs);
   }
   if (FAILED(hr) || reader == NULL) {
      if (reader != NULL) {
         IMFSourceReader_Release(reader);
      }
      return FAILED(hr) ? hr : E_FAIL;
   }
   (void)IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
   (void)IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
   snprintf(call, callsz, "MFCreateMediaType(RGB32)");
   hr = rec_make_rgb32(w, h, &type);
   if (SUCCEEDED(hr)) {
      snprintf(call, callsz, "IMFSourceReader::SetCurrentMediaType");
      hr = IMFSourceReader_SetCurrentMediaType(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, type);
   }
   if (type != NULL) {
      IMFMediaType_Release(type);
   }
   if (FAILED(hr)) {
      IMFSourceReader_Release(reader);
      return hr;
   }
   snprintf(call, callsz, "IMFSourceReader::ReadSample");
   for (;;) {
      DWORD index = 0, flags = 0;
      LONGLONG ts = 0;
      IMFSample *sample = NULL;

      hr = IMFSourceReader_ReadSample(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &ts, &sample);
      if (FAILED(hr)) {
         IMFSourceReader_Release(reader);
         return hr;
      }
      if (sample != NULL) {
         IMFMediaBuffer *buf = NULL;

         snprintf(call, callsz, "IMFSample::GetBufferByIndex");
         hr = IMFSample_GetBufferByIndex(sample, 0, &buf);
         if (SUCCEEDED(hr) && buf != NULL) {
            BYTE *p = NULL;
            DWORD len = 0;

            hr = IMFMediaBuffer_Lock(buf, &p, NULL, &len);
            if (SUCCEEDED(hr) && p != NULL) {
               if (len < need) {
                  hr = E_INVALIDARG;
               } else {
                  for (uint32_t y = 0; y < h; y++) {
                     memcpy(last + (size_t)y * (size_t)(w * 4u), p + (size_t)y * (size_t)(w * 4u),
                            (size_t)w * 4u);
                  }
                  {
                     cap_frame jf;

                     memset(&jf, 0, sizeof(jf));
                     if (cap_judge_frame(last, w * 4u, w, h, region, expect, &jf)) {
                        /* 判读起点可能落在起步窗口之后（起点跟着读回画面走），因此帧号 0～
                         * CAP_REC_START_MAX 的采样都留一份，判读完成后按 cap_rec_frames_start 取 */
                        if (*samples <= CAP_REC_START_MAX) {
                           rec_head_from_frame(&head[*samples], last, w, h, region, &jf);
                        }
                        cap_rec_frames_add(frames, *samples, jf.verdict);
                     }
                  }
                  *have = 1;
                  *samples = *samples + 1u;
                  g_rec_readback = (LONG)*samples;
               }
               (void)IMFMediaBuffer_Unlock(buf);
            } else if (SUCCEEDED(hr)) {
               hr = E_FAIL;
            }
            IMFMediaBuffer_Release(buf);
         } else if (SUCCEEDED(hr)) {
            hr = E_FAIL;
         }
         IMFSample_Release(sample);
      }
      if (FAILED(hr)) {
         IMFSourceReader_Release(reader);
         return hr;
      }
      if ((flags & MF_SOURCE_READERF_ERROR) != 0) {
         IMFSourceReader_Release(reader);
         return E_FAIL;
      }
      if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
         break;
      }
   }
   IMFSourceReader_Release(reader);
   return S_OK;
}

/* ---- 主流程 ----------------------------------------------------------------------------------------- */

/* TEST 行上的逐帧计数：判读跑过时把读回视频的四个计数一并写出，与 `REC frames` 行同源同值，供
 * capture-check.ps1 的 CAPCHECK 行报 app/other（那一侧不再拿读回样本数当 app，见脚本里的映射注释）。
 * 探针在判读之前退出（stage timeout 等）时留空，那条路径仍按 written/readback 报数。 */
static void
rec_test_counts(char *out, size_t sz, int have_dec, const cap_rec_frames *f)
{
   out[0] = '\0';
   if (have_dec) {
      snprintf(out, sz, " judged=%u app=%u black=%u stale=%u other=%u", (unsigned)f->judged, (unsigned)f->app,
               (unsigned)f->black, (unsigned)f->stale, (unsigned)f->other);
   }
}

/* UTF-8 的路径换 WCHAR。返回 1 成功 */
static int
rec_path_w(const char *src, WCHAR *out, size_t outsz)
{
   const int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, out, (int)outsz);

   return n > 0;
}

/* 一次录屏。返回退出码 0 通过、1 失败、2 接口或硬件不可用 */
int
cap_rec_run(const cap_rec_opts *o, ID3D11Device *dev, ID3D11DeviceContext *ctx, cap_rec_frame_fn get, void *user,
            uint32_t win, uint32_t hin, int32_t mon_x, int32_t mon_y, const cap_region *region, char *skip_reason,
            size_t skip_sz)
{
   const char *test_name = cap_rec_test_name(o->hw, o->input_gpu);
   const char *manager_name = o->input_gpu ? "d3d11" : (o->manager_d3d12 ? "d3d12" : "none");
   const uint32_t out_w = win & ~1u;
   const uint32_t out_h = hin & ~1u;
   const size_t frame_bytes = (size_t)out_w * (size_t)out_h * 4u;
   WCHAR path[MAX_PATH];
   char path_u8[MAX_PATH * 2];
   int delete_path = 0;
   IMFAttributes *attrs = NULL;
   IMFSinkWriter *writer = NULL;
   DWORD stream = 0;
   ID3D12Device *dev12 = NULL;
   IMFDXGIDeviceManager *manager = NULL;
   UINT manager_token = 0;
   rec_staging st;
   rec_pool pool;
   uint8_t *bgra = NULL;
   uint8_t *nv12 = NULL;
   uint8_t *src_first = NULL;
   uint8_t *src_last = NULL;
   uint8_t *dec_last = NULL;
   uint32_t written = 0, readback = 0;
   uint32_t dec_start = 0;
   rec_head src_head[CAP_REC_START_MAX + 1u];
   rec_head dec_head[CAP_REC_START_MAX + 1u];
   unsigned frc_done = 0;
   ULONGLONG capture_ms = 0, write_ms = 0;
   int have_dec = 0;
   int dec_judged_first = 0, dec_judged_last = 0;
   int rc = 1;
   int skipped = 0;
   char reason[200];
   char call[96];
   cap_region frame_region;
   cap_expect expect;
   cap_frame src_f_first, src_f_last, dec_f_first, dec_f_last;
   cap_rec_sample src_s_first, src_s_last, dec_s_first, dec_s_last;
   cap_rec_frames dec_frames;
   int32_t dx = 0, dy = 0;
   HRESULT hr;

   snprintf(reason, sizeof(reason), "none");
   snprintf(skip_reason, skip_sz, "none");
   snprintf(call, sizeof(call), "setup");
   memset(&st, 0, sizeof(st));
   memset(&pool, 0, sizeof(pool));
   memset(&expect, 0, sizeof(expect));
   memset(&src_f_first, 0, sizeof(src_f_first));
   memset(&src_f_last, 0, sizeof(src_f_last));
   memset(&dec_f_first, 0, sizeof(dec_f_first));
   memset(&dec_f_last, 0, sizeof(dec_f_last));
   memset(&src_s_first, 0, sizeof(src_s_first));
   memset(&src_s_last, 0, sizeof(src_s_last));
   memset(&dec_s_first, 0, sizeof(dec_s_first));
   memset(&dec_s_last, 0, sizeof(dec_s_last));
   memset(src_head, 0, sizeof(src_head));
   memset(dec_head, 0, sizeof(dec_head));
   cap_rec_frames_init(&dec_frames);
   expect.scene = 1;
   frame_region = *region;
   frame_region.x -= mon_x;
   frame_region.y -= mon_y;

   rec_watch_start(test_name);

   if (out_w == 0u || out_h == 0u) {
      printf("REC stage=setup FAIL call=display hr=0x%08lX\n", (unsigned long)E_INVALIDARG);
      snprintf(reason, sizeof(reason), "the selected monitor has an empty rectangle");
      goto out;
   }

   /* ---- setup：Media Foundation ---- */
   rec_watch_stage(CAP_REC_STAGE_SETUP);
   {
      const ULONGLONG t = GetTickCount64();

      hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
      if (FAILED(hr)) {
         rec_stage_fail(CAP_REC_STAGE_SETUP, "MFStartup", hr);
         snprintf(reason, sizeof(reason), "Media Foundation is not available");
         snprintf(skip_reason, skip_sz, "%s", reason);
         skipped = 1;
         goto out;
      }
      /* -enum 与 -apprec 的两组诊断：只记录，失败不改变汇总结论 */
      rec_diagnostics(o);
      rec_stage_ok(CAP_REC_STAGE_SETUP, t);
   }

   /* ---- encoder-create：选设备管理器、建 Sink Writer、取编码器 ---- */
   rec_watch_stage(CAP_REC_STAGE_ENCODER_CREATE);
   {
      const ULONGLONG t = GetTickCount64();

      /* 硬件编码的两种组合都先在截屏设备的适配器上建 D3D12 设备、查 H.264 编码能力（驱动不报时判 SKIP）；
       * hw 把这台设备装进 D3D12 设备管理器，hw-gpu 只用它查能力，交给 Sink Writer 的是 D3D11 设备管理器 */
      if (o->manager_d3d12 || o->hw) {
         IDXGIDevice *dxdev = NULL;
         IDXGIAdapter *adapter = NULL;
         DXGI_ADAPTER_DESC adesc;

         hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
         if (FAILED(hr) || dxdev == NULL) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "ID3D11Device::QueryInterface(IDXGIDevice)",
                           FAILED(hr) ? hr : E_NOINTERFACE);
            snprintf(reason, sizeof(reason), "the capture device has no DXGI device");
            goto out;
         }
         hr = dxdev->lpVtbl->GetAdapter(dxdev, &adapter);
         dxdev->lpVtbl->Release(dxdev);
         if (FAILED(hr) || adapter == NULL) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IDXGIDevice::GetAdapter", FAILED(hr) ? hr : E_NOINTERFACE);
            snprintf(reason, sizeof(reason), "the capture device has no DXGI adapter");
            goto out;
         }
         memset(&adesc, 0, sizeof(adesc));
         (void)adapter->lpVtbl->GetDesc(adapter, &adesc);
         hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &CAP_IID_D3D12_DEVICE, (void **)&dev12);
         if (FAILED(hr)) {
            hr = D3D12CreateDevice((IUnknown *)adapter, D3D_FEATURE_LEVEL_1_0_CORE, &CAP_IID_D3D12_DEVICE,
                                   (void **)&dev12);
         }
         adapter->lpVtbl->Release(adapter);
         if (FAILED(hr) || dev12 == NULL) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "D3D12CreateDevice", FAILED(hr) ? hr : E_FAIL);
            snprintf(reason, sizeof(reason), "no D3D12 device on the display adapter");
            if (o->hw) {
               snprintf(skip_reason, skip_sz, "no hardware H.264 encoder: %s", reason);
               skipped = 1;
            }
            goto out;
         }
         if (o->hw) {
            HRESULT cap_hr = S_OK;
            const int supported = rec_hw_codec_supported(dev12, &cap_hr);

            if (adesc.VendorId == CAP_REC_RK3588_VENDOR_ID) {
               printf("INFO the RK3588 driver reports the D3D12 H264 encoder only when Parameters\\VideoEnable is "
                      "1, Parameters\\VideoEnc is 1 or 2, HwSch is absent or 0 and the adapter key value "
                      "VideoEncodeH264 is 1 (see the D3D12 video module)\n");
            }
            if (supported != 1) {
               const HRESULT shown = (supported == 0x100) ? E_FAIL : cap_hr;

               rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "D3D12_FEATURE_VIDEO_ENCODER_CODEC", shown);
               snprintf(reason, sizeof(reason), "no hardware H.264 encoder on the display adapter");
               snprintf(skip_reason, skip_sz, "no hardware H.264 encoder");
               skipped = 1;
               goto out;
            }
         }
      }
      if (o->manager_d3d12) {
         hr = MFCreateDXGIDeviceManager(&manager_token, &manager);
         if (SUCCEEDED(hr)) {
            hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)dev12, manager_token);
         }
         if (FAILED(hr) || manager == NULL) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "MFCreateDXGIDeviceManager", FAILED(hr) ? hr : E_FAIL);
            snprintf(reason, sizeof(reason), "the D3D12 device manager could not be created");
            goto out;
         }
      } else if (o->input_gpu) {
         /* sw-gpu 与 hw-gpu：把截屏用的同一个 D3D11 设备（已打开视频支持与多线程保护）交给 Sink Writer */
         hr = MFCreateDXGIDeviceManager(&manager_token, &manager);
         if (SUCCEEDED(hr)) {
            hr = IMFDXGIDeviceManager_ResetDevice(manager, (IUnknown *)(void *)dev, manager_token);
         }
         if (FAILED(hr) || manager == NULL) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "MFCreateDXGIDeviceManager", FAILED(hr) ? hr : E_FAIL);
            snprintf(reason, sizeof(reason), "the D3D11 device manager could not be created");
            goto out;
         }
      }
      /* 输出路径：-save 给出的，或缺省临时文件（结束删除） */
      if (o->save != NULL) {
         if (!rec_path_w(o->save, path, sizeof(path) / sizeof(path[0]))) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "MultiByteToWideChar",
                           HRESULT_FROM_WIN32(ERROR_INVALID_NAME));
            snprintf(reason, sizeof(reason), "the -save path is not convertible");
            goto out;
         }
      } else {
         WCHAR dir[MAX_PATH];
         const DWORD n = GetTempPathW(MAX_PATH, dir);

         if (n == 0u || n >= MAX_PATH ||
             _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%scapprobe-rec-%lu.mp4", dir,
                          (unsigned long)GetCurrentProcessId()) < 0) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "GetTempPathW", HRESULT_FROM_WIN32(ERROR_INVALID_NAME));
            snprintf(reason, sizeof(reason), "the temporary MP4 path could not be formed");
            goto out;
         }
         delete_path = 1;
      }
      if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, path_u8, sizeof(path_u8), NULL, NULL)) {
         snprintf(path_u8, sizeof(path_u8), "?");
      }
      printf("REC file=\"%s\"\n", path_u8);

      hr = MFCreateAttributes(&attrs, 2);
      if (SUCCEEDED(hr) && cap_rec_hw_transforms(o->hw, o->input_gpu)) {
         hr = IMFAttributes_SetUINT32(attrs, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
      }
      if (SUCCEEDED(hr) && manager != NULL) {
         hr = IMFAttributes_SetUnknown(attrs, &MF_SINK_WRITER_D3D_MANAGER, (IUnknown *)manager);
      }
      if (SUCCEEDED(hr)) {
         hr = MFCreateSinkWriterFromURL(path, NULL, attrs, &writer);
      }
      if (attrs != NULL) {
         IMFAttributes_Release(attrs);
         attrs = NULL;
      }
      if (FAILED(hr) || writer == NULL) {
         rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "MFCreateSinkWriterFromURL", FAILED(hr) ? hr : E_FAIL);
         snprintf(reason, sizeof(reason), "the sink writer could not be created for \"%s\"", path_u8);
         goto out;
      }
      {
         IMFMediaType *type = NULL;

         hr = rec_make_type(1, out_w, out_h, &type);
         if (SUCCEEDED(hr)) {
            hr = IMFSinkWriter_AddStream(writer, type, &stream);
         }
         if (type != NULL) {
            IMFMediaType_Release(type);
         }
         if (FAILED(hr)) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriter::AddStream", hr);
            snprintf(reason, sizeof(reason), "the sink writer rejected the H.264 output type");
            goto out;
         }
      }
      {
         IMFMediaType *type = NULL;

         hr = o->input_gpu ? rec_make_input_rgb32(out_w, out_h, &type) : rec_make_type(0, out_w, out_h, &type);
         if (SUCCEEDED(hr)) {
            hr = IMFSinkWriter_SetInputMediaType(writer, stream, type, NULL);
         }
         if (type != NULL) {
            IMFMediaType_Release(type);
         }
         if (FAILED(hr)) {
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriter::SetInputMediaType", hr);
            snprintf(reason, sizeof(reason), "no encoder accepted the %s input type",
                     o->input_gpu ? "RGB32" : "NV12");
            goto out;
         }
      }
      /* 设好输入类型时 Sink Writer 已接上变换链；读不到时在 BeginWriting 之后再试一次 */
      frc_done = rec_disable_frc(writer, stream);
      hr = IMFSinkWriter_BeginWriting(writer);
      if (FAILED(hr)) {
         rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriter::BeginWriting", hr);
         snprintf(reason, sizeof(reason), "IMFSinkWriter::BeginWriting failed");
         goto out;
      }
      if (frc_done == 0u) {
         (void)rec_disable_frc(writer, stream);
      }
      {
         WCHAR *friendly = NULL, *url = NULL;
         char fb[256] = "-";

         hr = rec_encoder_get(writer, stream, &friendly, &url);
         if (friendly != NULL) {
            (void)WideCharToMultiByte(CP_UTF8, 0, friendly, -1, fb, (int)sizeof(fb), NULL, NULL);
         }
         {
            char ub[512] = "-";

            if (url != NULL) {
               (void)WideCharToMultiByte(CP_UTF8, 0, url, -1, ub, (int)sizeof(ub), NULL, NULL);
            }
            printf("REC encoder=\"%s\" hardware_url=%s manager=%s\n", fb, ub, manager_name);
         }
         if (FAILED(hr)) {
            CoTaskMemFree(friendly);
            CoTaskMemFree(url);
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriterEx::GetTransformForStream", hr);
            snprintf(reason, sizeof(reason), "no encoder was attached to the stream");
            goto out;
         }
         if (o->hw && (friendly == NULL || wcscmp(friendly, CAP_REC_HW_FRIENDLY) != 0)) {
            CoTaskMemFree(friendly);
            CoTaskMemFree(url);
            /* 先打出 Sink Writer 选中的变换链，再把同一组设置交给本项目的 HMFT 逐步试（只记录） */
            rec_print_transforms(writer, stream);
            if (manager != NULL) {
               rec_hw_try(manager, out_w, out_h);
            }
            rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriterEx::GetTransformForStream", E_FAIL);
            snprintf(reason, sizeof(reason), "the selected encoder is not \"Microsoft AVC DX12 Encoder HMFT\"");
            goto out;
         }
         {
            const char *swe = cap_rec_sw_encoder_error(o->hw, url != NULL && url[0] != L'\0');

            if (swe != NULL) {
               CoTaskMemFree(friendly);
               CoTaskMemFree(url);
               rec_print_transforms(writer, stream);
               rec_stage_fail(CAP_REC_STAGE_ENCODER_CREATE, "IMFSinkWriterEx::GetTransformForStream", E_FAIL);
               snprintf(reason, sizeof(reason), "%s", swe);
               goto out;
            }
         }
         CoTaskMemFree(friendly);
         CoTaskMemFree(url);
      }
      /* 三种组合都打变换链：sw-gpu 的链里应能看到 Sink Writer 插入的视频处理器 [推断] */
      rec_print_transforms(writer, stream);
      rec_stage_ok(CAP_REC_STAGE_ENCODER_CREATE, t);
   }

   /* ---- capture 与 write：每 -every 毫秒取一帧，换 NV12 后写入 ---- */
   bgra = (uint8_t *)malloc(frame_bytes);
   nv12 = (uint8_t *)malloc((size_t)out_w * (size_t)out_h * 3u / 2u);
   src_first = (uint8_t *)malloc(frame_bytes);
   src_last = (uint8_t *)malloc(frame_bytes);
   dec_last = (uint8_t *)malloc(frame_bytes);
   if (bgra == NULL || nv12 == NULL || src_first == NULL || src_last == NULL || dec_last == NULL) {
      rec_stage_fail(CAP_REC_STAGE_CAPTURE, "malloc", E_OUTOFMEMORY);
      snprintf(reason, sizeof(reason), "out of memory for the frame buffers");
      goto out;
   }
   {
      const ULONGLONG t0 = GetTickCount64();
      const ULONGLONG deadline_ms = (ULONGLONG)o->seconds * 1000u;

      while (GetTickCount64() - t0 < deadline_ms) {
         ID3D11Texture2D *tex = NULL;
         LONGLONG rel = 0;
         HRESULT got_hr = S_OK;
         ULONGLONG t;

         rec_watch_stage(CAP_REC_STAGE_CAPTURE);
         t = GetTickCount64();
         {
            const int got = get(user, &tex, &rel, call, sizeof(call), &got_hr);

            if (got < 0) {
               capture_ms += GetTickCount64() - t;
               rec_stage_fail(CAP_REC_STAGE_CAPTURE, call, got_hr);
               snprintf(reason, sizeof(reason), "the captured frame could not be read");
               goto out;
            }
            if (got == 0) {
               Sleep(o->every_ms);
               continue;
            }
         }
         hr = rec_copy_bgra(&st, dev, ctx, tex, bgra, out_w * 4u, out_w, out_h, call, sizeof(call));
         capture_ms += GetTickCount64() - t;
         if (FAILED(hr)) {
            tex->lpVtbl->Release(tex);
            rec_stage_fail(CAP_REC_STAGE_CAPTURE, call, hr);
            snprintf(reason, sizeof(reason), "the captured frame could not be copied out");
            goto out;
         }
         if (written == 0u) {
            memcpy(src_first, bgra, frame_bytes);
         }
         memcpy(src_last, bgra, frame_bytes);
         {
            /* 按写入序号打时刻，不用 WGC 帧的系统时刻 rel（原因见文件头） */
            const LONGLONG stime = cap_rec_sample_time(written);

            rec_watch_stage(CAP_REC_STAGE_WRITE);
            t = GetTickCount64();
            if (o->input_gpu) {
               ID3D11Texture2D *surf = NULL;

               hr = rec_pool_copy(&pool, dev, ctx, tex, out_w, out_h, &surf, call, sizeof(call));
               if (SUCCEEDED(hr)) {
                  snprintf(call, sizeof(call), "IMFSinkWriter::WriteSample(DXGI surface)");
                  hr = rec_write_surface(writer, stream, surf, ctx, stime, CAP_REC_FRAME_DURATION);
               }
            } else {
               snprintf(call, sizeof(call), "IMFSinkWriter::WriteSample");
               cap_rec_bgra_to_nv12(bgra, out_w * 4u, out_w, out_h, nv12, out_w);
               hr = rec_write_nv12(writer, stream, nv12, out_w, out_h, stime, CAP_REC_FRAME_DURATION);
            }
            write_ms += GetTickCount64() - t;
         }
         tex->lpVtbl->Release(tex);
         if (FAILED(hr)) {
            rec_stage_fail(CAP_REC_STAGE_WRITE, call, hr);
            snprintf(reason, sizeof(reason), "a frame could not be written");
            goto out;
         }
         /* 写完再取采样：编码器拿到这一帧的时刻不因判读推后。判读起点可能是起步窗口之后的帧
          * （起点跟着读回画面走，见 cap_rec.h），因此帧号 0～CAP_REC_START_MAX 都留一份 */
         if (written <= CAP_REC_START_MAX) {
            rec_head_take(&src_head[written], bgra, out_w, out_h, &frame_region, &expect);
         }
         written++;
         g_rec_written = (LONG)written;
         Sleep(o->every_ms);
      }
   }
   printf("REC stage=capture ok ms=%llu\n", (unsigned long long)capture_ms);
   printf("REC stage=write ok ms=%llu\n", (unsigned long long)write_ms);

   rec_watch_stage(CAP_REC_STAGE_FINALIZE);
   {
      const ULONGLONG t = GetTickCount64();

      hr = IMFSinkWriter_Finalize(writer);
      if (FAILED(hr)) {
         rec_stage_fail(CAP_REC_STAGE_FINALIZE, "IMFSinkWriter::Finalize", hr);
         snprintf(reason, sizeof(reason), "IMFSinkWriter::Finalize failed");
         goto out;
      }
      rec_stage_ok(CAP_REC_STAGE_FINALIZE, t);
   }
   /* Sink Writer 持有文件；释放之后 Source Reader 才能打开它 */
   IMFSinkWriter_Release(writer);
   writer = NULL;

   rec_watch_stage(CAP_REC_STAGE_READBACK);
   {
      const ULONGLONG t = GetTickCount64();

      hr = rec_readback(path, out_w, out_h, dec_head, dec_last, &readback, &have_dec, &frame_region, &expect,
                        &dec_frames, call, sizeof(call));
      if (FAILED(hr)) {
         rec_stage_fail(CAP_REC_STAGE_READBACK, call, hr);
         snprintf(reason, sizeof(reason), "the written MP4 could not be read back");
         goto out;
      }
      rec_stage_ok(CAP_REC_STAGE_READBACK, t);
   }

   /* ---- judge：读回数与写入数、首末帧各对照写出时的同一帧 ----
    * 写出一侧的首帧是第 0 帧（抓屏本身要从第一帧起就是探针画面）；读回一侧的"首帧"是判读起点那一帧
    * （cap_rec_frames_start：第一帧读回的探针画面，可能落在起步窗口之后），读回的采样与写出时同一帧号
    * 的采样（dec_head / src_head）对照。起点由读回的画面自己定，两侧按同一个帧号取，首帧对照不会再拿
    * 起步糊里的帧去比（包 30.26.1214.2325 两片 FAIL 的原因就是旧代码把起点截在窗口末尾、落在糊里） */
   rec_watch_stage(CAP_REC_STAGE_JUDGE);
   {
      const ULONGLONG t = GetTickCount64();
      const char *jwhy = "none";
      const char *jcall = "cap_rec_count_verdict";
      int bad = 0;
      int src_ok_first = 0, src_ok_last = 0, dec_ok_first = 0, dec_ok_last = 0;
      const rec_head *src_at = NULL;
      const rec_head *dec_at = NULL;
      const char *why = "";

      if (have_dec) {
         dec_start = cap_rec_frames_start(&dec_frames);
      }
      if (dec_start <= CAP_REC_START_MAX) {
         dec_at = &dec_head[dec_start];
         if (dec_start < written) {
            src_at = &src_head[dec_start];
         }
      }

      if (!cap_rec_count_verdict(written, readback, o->min_frames, &why)) {
         jwhy = why;
         bad = 1;
      }
      if (written > 0u) {
         if (cap_judge_frame(src_first, out_w * 4u, out_w, out_h, &frame_region, &expect, &src_f_first) &&
             src_f_first.verdict == CAP_VERDICT_APP) {
            src_ok_first = cap_rec_sample_from_frame(src_first, out_w * 4u, out_w, out_h, &frame_region,
                                                     &src_f_first, &src_s_first);
         }
         if (cap_judge_frame(src_last, out_w * 4u, out_w, out_h, &frame_region, &expect, &src_f_last) &&
             src_f_last.verdict == CAP_VERDICT_APP) {
            src_ok_last = cap_rec_sample_from_frame(src_last, out_w * 4u, out_w, out_h, &frame_region, &src_f_last,
                                                   &src_s_last);
         }
         if (!bad && !src_ok_first) {
            jwhy = "the written first frame is not the probe scene";
            jcall = "cap_judge_frame";
            bad = 1;
         } else if (!bad && !src_ok_last) {
            jwhy = "the written last frame is not the probe scene";
            jcall = "cap_judge_frame";
            bad = 1;
         }
      } else if (!bad) {
         jwhy = "no frames were written";
         bad = 1;
      }
      if (have_dec) {
         /* 读回的"首帧"是判读起点那一帧：它的采样在 rec_readback 里逐帧留好，这里按起点帧号取，
          * 与写出时同一帧号对照（起点由读回的画面自己定，见 cap_rec_frames_start） */
         if (dec_at != NULL && dec_at->judged) {
            dec_judged_first = 1;
            dec_f_first = dec_at->f;
            dec_ok_first = dec_at->ok;
            if (dec_ok_first) {
               dec_s_first = dec_at->s;
            }
         }
         if (cap_judge_frame(dec_last, out_w * 4u, out_w, out_h, &frame_region, &expect, &dec_f_last)) {
            dec_judged_last = 1;
            if (dec_f_last.verdict == CAP_VERDICT_APP) {
               dec_ok_last = cap_rec_sample_from_frame(dec_last, out_w * 4u, out_w, out_h, &frame_region,
                                                      &dec_f_last, &dec_s_last);
            }
         }
         if (!bad && !dec_ok_first) {
            jwhy = "the read back first frame after the encoder start-up is not the probe scene";
            jcall = "cap_judge_frame";
            bad = 1;
         } else if (!bad && !dec_ok_last) {
            jwhy = "the read back last frame is not the probe scene";
            jcall = "cap_judge_frame";
            bad = 1;
         }
      } else if (!bad) {
         jwhy = "no frames were read back";
         bad = 1;
      }
      if (!bad && (src_at == NULL || !src_at->ok)) {
         jwhy = "the written frame at the read back judging start is not the probe scene";
         jcall = "cap_judge_frame";
         bad = 1;
      }
      if (!bad && src_at != NULL && src_at->ok && dec_ok_first) {
         why = "";
         if (!cap_rec_judge_pair(&dec_s_first, &src_at->s, &dx, &dy, &why)) {
            jwhy = why;
            jcall = "cap_rec_judge_pair";
            bad = 1;
         }
      }
      if (!bad && src_ok_last && dec_ok_last) {
         why = "";
         if (!cap_rec_judge_pair(&dec_s_last, &src_s_last, &dx, &dy, &why)) {
            jwhy = why;
            jcall = "cap_rec_judge_pair";
            bad = 1;
         }
      }
      /* 中间帧：读回视频逐帧判读，起步窗口之后场景画面不到 95%、窗口里有 stale、或有黑帧时不通过
       * （首末两帧已在上面对照过） */
      if (!bad && have_dec && !cap_rec_frames_verdict(&dec_frames, &why)) {
         jwhy = why;
         jcall = "cap_rec_frames_verdict";
         bad = 1;
      }
      /* 首末两对的方块位置都写出：判读停在第一对时 dx、dy 只是第一对的差 */
      if (src_at != NULL && src_at->ok && dec_ok_first) {
         char pl[96];

         cap_rec_pair_line(pl, sizeof(pl), "first", &src_at->s, &dec_s_first);
         printf("%s\n", pl);
      }
      if (src_ok_last && dec_ok_last) {
         char pl[96];

         cap_rec_pair_line(pl, sizeof(pl), "last", &src_s_last, &dec_s_last);
         printf("%s\n", pl);
      }
      /* 首末两帧的底色与读回视频的逐帧计数，判过与没判过都写：读错时据此分开读到全 0、色彩换算不符与旧帧 */
      if (written > 0u && have_dec) {
         uint8_t wc[3], rc3[3];
         char cl[200];

         if (dec_judged_first && dec_at != NULL && dec_at->have_color && src_at != NULL && src_at->have_color) {
            cap_rec_color_line(cl, sizeof(cl), "first", src_at->color, dec_at->color, &dec_f_first);
            printf("%s\n", cl);
         }
         if (dec_judged_last &&
             rec_median8(src_last, out_w * 4u, out_w, out_h, frame_region.x + 12, frame_region.y + 12, wc) &&
             rec_median8(dec_last, out_w * 4u, out_w, out_h, frame_region.x + 12, frame_region.y + 12, rc3)) {
            cap_rec_color_line(cl, sizeof(cl), "last", wc, rc3, &dec_f_last);
            printf("%s\n", cl);
         }
      }
      if (have_dec) {
         char fl[200];

         cap_rec_frames_line(fl, sizeof(fl), &dec_frames);
         printf("%s\n", fl);
      }
      printf("REC written=%u readback=%u first=%s last=%s dx=%ld dy=%ld first_index=%u\n", written, readback,
             dec_judged_first ? cap_verdict_name(dec_f_first.verdict) : "none",
             dec_judged_last ? cap_verdict_name(dec_f_last.verdict) : "none", (long)dx, (long)dy,
             (unsigned)dec_start);
      if (bad) {
         rec_stage_fail(CAP_REC_STAGE_JUDGE, jcall, E_FAIL);
         snprintf(reason, sizeof(reason), "%s", jwhy);
         goto out;
      }
      rec_stage_ok(CAP_REC_STAGE_JUDGE, t);
      rc = 0;
   }

out:
   /* 收尾阶段不换期限、只把阶段名换成 done：释放 Sink Writer 与设备也可能停在驱动里。
    * 释放次序：读回用的 Source Reader 在 rec_readback 里已释放；临时文件在 Sink Writer 释放之后删除；
    * 设备管理器与 D3D12 设备在 Sink Writer 之后释放。 */
   rec_watch_stage(CAP_REC_STAGE_DONE);
   if (writer != NULL) {
      IMFSinkWriter_Release(writer);
   }
   if (manager != NULL) {
      IMFDXGIDeviceManager_Release(manager);
   }
   if (dev12 != NULL) {
      ID3D12Device_Release(dev12);
   }
   rec_pool_close(&pool);
   if (st.tex != NULL) {
      st.tex->lpVtbl->Release(st.tex);
   }
   free(dec_last);
   free(src_last);
   free(src_first);
   free(nv12);
   free(bgra);
   if (delete_path) {
      if (!DeleteFileW(path) && GetLastError() != ERROR_FILE_NOT_FOUND) {
         printf("INFO the temporary MP4 could not be deleted (error %lu)\n", (unsigned long)GetLastError());
      }
   }
   MFShutdown();
   rec_watch_stop();

   if (rc == 0) {
      char cnt[96];

      rec_test_counts(cnt, sizeof(cnt), have_dec, &dec_frames);
      printf("TEST cap_rec_%s PASS written=%u readback=%u%s reason=none\n", test_name, written, readback, cnt);
      printf("RESULT pass=1 fail=0 skip=0 exit=0\n");
   } else if (skipped) {
      char cnt[96];

      rec_test_counts(cnt, sizeof(cnt), have_dec, &dec_frames);
      printf("TEST cap_rec_%s SKIP written=%u readback=%u%s reason=%s\n", test_name, written, readback, cnt,
             skip_reason[0] ? skip_reason : reason);
      printf("RESULT pass=0 fail=0 skip=1 exit=2\n");
      rc = 2;
   } else {
      char cnt[96];

      rec_test_counts(cnt, sizeof(cnt), have_dec, &dec_frames);
      printf("TEST cap_rec_%s FAIL written=%u readback=%u%s reason=%s\n", test_name, written, readback, cnt, reason);
      printf("RESULT pass=0 fail=1 skip=0 exit=1\n");
   }
   return rc;
}

/* ---- -selftest ------------------------------------------------------------------------------------- */

/* 造一帧 w x h 的纯色 BGRA，pitch 是行距 */
static void
rec_fill(uint8_t *buf, uint32_t pitch, uint32_t w, uint32_t h, uint16_t b, uint16_t g, uint16_t r)
{
   for (uint32_t y = 0; y < h; y++) {
      uint8_t *row = buf + (size_t)y * (size_t)pitch;

      for (uint32_t x = 0; x < w; x++) {
         uint8_t *p = row + (size_t)x * 4u;

         p[0] = (uint8_t)b;
         p[1] = (uint8_t)g;
         p[2] = (uint8_t)r;
         p[3] = 255u;
      }
   }
}

/* 换算一组颜色的用例：整帧同色，Y 平面与 UV 平面都应是同一个值 */
static void
rec_st_color(cap_rec_st_fn st, const char *name, uint16_t b, uint16_t g, uint16_t r, int want_y, int want_u,
             int want_v)
{
   uint8_t bgra[16u * 16u * 4u];
   uint8_t nv12[16u * 16u * 2u];
   char detail[128];
   int ok;

   memset(bgra, 0, sizeof(bgra));
   memset(nv12, 0, sizeof(nv12));
   rec_fill(bgra, 16u * 4u, 16u, 16u, b, g, r);
   cap_rec_bgra_to_nv12(bgra, 16u * 4u, 16u, 16u, nv12, 16u);
   ok = nv12[0] == want_y && nv12[16u * 16u] == want_u && nv12[16u * 16u + 1u] == want_v;
   snprintf(detail, sizeof(detail), "Y=%u U=%u V=%u want Y=%d U=%d V=%d", (unsigned)nv12[0],
            (unsigned)nv12[16u * 16u], (unsigned)nv12[16u * 16u + 1u], want_y, want_u, want_v);
   st(name, ok, detail);
}

void
cap_rec_selftest(cap_rec_st_fn st)
{
   cap_rec_sample src, rd;
   const char *why = "";
   int32_t dx = 0, dy = 0;
   int ok;

   memset(&src, 0, sizeof(src));
   src.block_x = 100;
   src.block_y = 500;
   src.block_w = 48;
   src.block_h = 48;
   /* 方块色 0,204,179 与底色 26,26,31，取自 cap_judge.h（BGRA 的蓝、绿、红） */
   src.block_med[0] = (uint8_t)CAP_BLOCK_B;
   src.block_med[1] = (uint8_t)CAP_BLOCK_G;
   src.block_med[2] = (uint8_t)CAP_BLOCK_R;
   src.bg_lo_med[0] = (uint8_t)CAP_BG_B;
   src.bg_lo_med[1] = (uint8_t)CAP_BG_G;
   src.bg_lo_med[2] = (uint8_t)CAP_BG_R;
   src.bg_hi_med[0] = (uint8_t)CAP_BG_B;
   src.bg_hi_med[1] = (uint8_t)CAP_BG_G;
   src.bg_hi_med[2] = (uint8_t)CAP_BG_R;

   /* BGRA -> NV12 的四个颜色。期望值按 BT.709 限幅算：
    * 底色 26,26,31 -> Y 39  U 130 V 128
    * 方块 0,204,179 -> Y 152 U 138 V 39
    * 黑 0,0,0      -> Y 16  U 128 V 128
    * 白 255,255,255 -> Y 235 U 128 V 128
    * 算法为 Y = 16 + 219 * (0.2126 R + 0.7152 G + 0.0722 B) / 255、
    * Cb = 128 + 224 * (B - Y') / 1.8556 / 255、Cr = 128 + 224 * (R - Y') / 1.5748 / 255，四舍五入。 */
   rec_st_color(st, "rec-nv12-bg", 31u, 26u, 26u, 39, 130, 128);
   rec_st_color(st, "rec-nv12-block", 179u, 204u, 0u, 152, 138, 39);
   rec_st_color(st, "rec-nv12-black", 0u, 0u, 0u, 16, 128, 128);
   rec_st_color(st, "rec-nv12-white", 255u, 255u, 255u, 235, 128, 128);

   /* 首末帧对照：方块位移 0、2、3 像素；外接框单侧少 3 列（中心挪 1.5 像素）与少 5 列（2.5 像素） */
   rd = src;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 1;
   st("rec-pair-shift0", ok && dx == 0 && dy == 0, why);
   rd = src;
   rd.block_x = src.block_x + CAP_REC_SHIFT_MAX;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 1;
   st("rec-pair-shift2", ok && dx == CAP_REC_SHIFT_MAX && dy == 0, why);
   rd = src;
   rd.block_x = src.block_x + CAP_REC_SHIFT_MAX + 1;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 0;
   st("rec-pair-shift3", ok && dx == CAP_REC_SHIFT_MAX + 1, why);
   rd = src;
   rd.block_x = src.block_x + 3;
   rd.block_w = src.block_w - 3;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 1;
   st("rec-pair-edge3", ok && dx == 2 && dy == 0, why);
   rd = src;
   rd.block_x = src.block_x + 5;
   rd.block_w = src.block_w - 5;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 0;
   st("rec-pair-edge5", ok && dx == 3, why);
   rd = src;
   rd.block_x = src.block_x - 3;
   rd.block_w = src.block_w + 2;
   ok = cap_rec_judge_pair(&rd, &src, &dx, &dy, &why) == 1;
   st("rec-pair-edge-neg", ok && dx == -2, why);

   /* 读回计数：写入 10 与读回 10 通过，读回少 1 失败，写入 9 帧失败 */
   {
      uint32_t written = 10u, readback = 10u;
      const uint32_t min_frames = 10u;

      why = "";
      ok = cap_rec_count_verdict(written, readback, min_frames, &why) == 1;
      st("rec-count-equal", ok, why);
      readback = 9u;
      why = "";
      ok = cap_rec_count_verdict(written, readback, min_frames, &why) == 0;
      st("rec-count-off-by-one", ok, why);
      written = 9u;
      readback = 9u;
      why = "";
      ok = cap_rec_count_verdict(written, readback, min_frames, &why) == 0;
      st("rec-count-nine-frames", ok, why);
   }

   /* 变换链与编码器列举的行：字段顺序、类别名与取不到的项写 `-` */
   {
      char line[512];
      const GUID unknown = { 0x01234567, 0x89ab, 0xcdef, { 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef } };

      cap_rec_transform_line(line, sizeof(line), 1, &MFT_CATEGORY_VIDEO_PROCESSOR, "Video Processor MFT", NULL);
      ok = strcmp(line, "REC transform[1] category=video-processor name=\"Video Processor MFT\" hardware_url=-") == 0;
      st("rec-transform-line", ok, line);
      cap_rec_transform_line(line, sizeof(line), 0, &unknown, "-", "-");
      ok = strcmp(line, "REC transform[0] category=unknown name=\"-\" hardware_url=-") == 0;
      st("rec-transform-unknown-category", ok, line);
      cap_rec_enum_header_line(line, sizeof(line), "hardware", 2u, S_OK);
      ok = strcmp(line, "REC-ENUM hardware count=2 hr=0x00000000") == 0;
      st("rec-enum-header", ok, line);
      cap_rec_enum_item_line(line, sizeof(line), "software", 0u, "Microsoft H264 Video Encoder MFT");
      ok = strcmp(line, "REC-ENUM software item=0 name=\"Microsoft H264 Video Encoder MFT\"") == 0;
      st("rec-enum-item", ok, line);
      cap_rec_hwtry_result_line(line, sizeof(line), NULL, S_OK);
      ok = strcmp(line, "REC-HWTRY result=accepted") == 0;
      cap_rec_hwtry_result_line(line, sizeof(line), "IMFTransform::SetOutputType", MF_E_INVALIDMEDIATYPE);
      ok = ok && strcmp(line, "REC-HWTRY result=rejected step=IMFTransform::SetOutputType hr=0xC00D36B4") == 0;
      st("rec-hwtry-line", ok, line);
      {
         cap_rec_sample ws, rs;

         memset(&ws, 0, sizeof(ws));
         memset(&rs, 0, sizeof(rs));
         ws.block_x = 931;
         ws.block_y = 540;
         ws.block_w = 48;
         ws.block_h = 48;
         rs.block_x = 880;
         rs.block_y = 540;
         rs.block_w = 45;
         rs.block_h = 48;
         cap_rec_pair_line(line, sizeof(line), "first", &ws, &rs);
         ok = strcmp(line, "REC pair=first written=931,540 48x48 readback=880,540 45x48") == 0;
         st("rec-pair-line", ok, line);
      }
   }

   /* 样本时刻按写入序号连续排：第 0 帧 0，第 1 帧 1/60 秒，第 14 帧 14/60 秒（100 纳秒单位，每帧 166667）。
    * 开发板实测的 sw-gpu 按 WGC 系统时刻打，样本间隔 0.5～0.8 秒，视频处理器把空档补成重复帧（见文件头） */
   {
      char detail[96];

      ok = cap_rec_sample_time(0u) == 0 && cap_rec_sample_time(1u) == 166667 && cap_rec_sample_time(14u) == 2333338;
      snprintf(detail, sizeof(detail), "t0=%lld t1=%lld t14=%lld", (long long)cap_rec_sample_time(0u),
               (long long)cap_rec_sample_time(1u), (long long)cap_rec_sample_time(14u));
      st("rec-sample-time", ok, detail);
   }

   /* 四种组合的用法校验：sw-gpu 与 hw-gpu 两组 GPU 输入合法；GPU 输入没有 D3D11 设备管理器（含配 D3D12 设备
    * 管理器）是用法错误，没有 GPU 输入却给 -manager d3d11 也是 */
   ok = cap_rec_combo_error(0, 1, 0, 1) == NULL && cap_rec_combo_error(1, 1, 0, 1) == NULL;
   st("rec-combo-gpu-ok", ok, ok ? "sw-gpu and hw-gpu accepted" : "a GPU input combination rejected");
   {
      const char *e1 = cap_rec_combo_error(1, 1, 1, 0);
      const char *e2 = cap_rec_combo_error(0, 1, 0, 0);
      const char *e3 = cap_rec_combo_error(0, 0, 0, 1);

      st("rec-combo-gpu-d3d12", e1 != NULL, e1 != NULL ? e1 : "accepted");
      st("rec-combo-gpu-none", e2 != NULL, e2 != NULL ? e2 : "accepted");
      st("rec-combo-cpu-d3d11", e3 != NULL, e3 != NULL ? e3 : "accepted");
   }
   ok = strcmp(cap_rec_test_name(0, 0), "sw-cpu") == 0 && strcmp(cap_rec_test_name(0, 1), "sw-gpu") == 0 &&
        strcmp(cap_rec_test_name(1, 0), "hw") == 0 && strcmp(cap_rec_test_name(1, 1), "hw-gpu") == 0;
   st("rec-test-name", ok, ok ? "sw-cpu sw-gpu hw hw-gpu" : "wrong combination name");

   /* 硬件变换开关只给硬件编码的两组；sw-gpu 不开（开发板实测：开着时 Sink Writer 在 D3D11 设备管理器下选了本项目
    * 的 HMFT，sw-gpu 就不再是软件编码），hw-gpu 开的正是这一种接法。软件编码的组合选中硬件 MFT 判错，
    * 硬件编码与没有硬件 URL 的不判。 */
   ok = cap_rec_hw_transforms(1, 0) == 1 && cap_rec_hw_transforms(1, 1) == 1 && cap_rec_hw_transforms(0, 1) == 0 &&
        cap_rec_hw_transforms(0, 0) == 0;
   st("rec-hw-transforms", ok, ok ? "hw and hw-gpu on, sw-gpu and sw-cpu off" : "wrong switch");
   {
      const char *e4 = cap_rec_sw_encoder_error(0, 1);

      ok = e4 != NULL && cap_rec_sw_encoder_error(0, 0) == NULL && cap_rec_sw_encoder_error(1, 1) == NULL;
      st("rec-sw-encoder", ok, e4 != NULL ? e4 : "hardware encoder accepted for -encoder sw");
   }

   /* 读回视频的逐帧计数与判定（起步段的边界见 cap_rec.h 的 CAP_REC_WARMUP_FRAMES）：20 帧全是场景通过；
    * 起步段里 1 帧 other（编码器起步的量化糊）通过、1 帧 stale（抓错画面）不通过；判读起点之后不到
    * 95% 不通过；有 1 帧黑帧不通过；一帧都没判过不通过；起步段之后一帧探针画面都没有（全是糊）不通过。
    * 另三条按开发板实测的形状构造：122/129 的坏帧全在起步段里时通过（record-hwenc-h264ltr 那一次）；
    * 同样 7 帧坏但落在中段时仍不通过；坏帧正好落在判读起点之后（第 16～22 帧）也仍不通过——跳过的只有
    * 起步段那几帧，边界之后一帧 other 就计入比例。输出行的字段照 cap_rec_frames_line。 */
   {
      cap_rec_frames f;
      const char *why = "";
      char line[240];
      char detail[320];
      int ok_all, ok_warm, ok_stale, ok_two, ok_black, ok_none, ok_board, ok_tail, ok_edge, ok_nostart;
      int ok_full, ok_2325, ok_ltr, ok_start16, ok_mid, ok_after, ok_lost;
      int ok_stale_out, ok_stale_pre, ok_stale_mid, ok_black_pre;

      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 20u; i++) {
         cap_rec_frames_add(&f, i, CAP_VERDICT_APP);
      }
      ok_all = cap_rec_frames_verdict(&f, &why) && f.first_bad == CAP_REC_NO_FRAME && cap_rec_frames_start(&f) == 0u;
      cap_rec_frames_line(line, sizeof(line), &f);
      ok_all = ok_all && strcmp(line, "REC frames judged=20 app=20 black=0 stale=0 other=0 first_bad=- last_bad=- "
                                      "warm=16 warm_app=16 tail=20 tail_app=20 tail_stale=0 skip=0") == 0;

      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 20u; i++) {
         cap_rec_frames_add(&f, i, i == 0u ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_warm = cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 1u;
      cap_rec_frames_line(line, sizeof(line), &f);
      ok_warm = ok_warm && strcmp(line, "REC frames judged=20 app=19 black=0 stale=0 other=1 first_bad=0:other "
                                        "last_bad=0:other warm=16 warm_app=15 tail=19 tail_app=19 tail_stale=0 skip=1") == 0;

      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 20u; i++) {
         cap_rec_frames_add(&f, i, i == 0u ? CAP_VERDICT_STALE : CAP_VERDICT_APP);
      }
      ok_stale = !cap_rec_frames_verdict(&f, &why) &&
                 strcmp(why, "stale frames in the encoder start-up window") == 0;

      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 20u; i++) {
         cap_rec_frames_add(&f, i, (i == 3u || i == 19u) ? (i == 3u ? CAP_VERDICT_OTHER : CAP_VERDICT_STALE)
                                                         : CAP_VERDICT_APP);
      }
      ok_two = !cap_rec_frames_verdict(&f, &why) &&
               strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0 &&
               f.first_bad == 3u && f.last_bad == 19u && f.last_bad_verdict == CAP_VERDICT_STALE;

      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 40u; i++) {
         cap_rec_frames_add(&f, i, i == 7u ? CAP_VERDICT_BLACK : CAP_VERDICT_APP);
      }
      ok_black = !cap_rec_frames_verdict(&f, &why) && strcmp(why, "black frames in the read back video") == 0;

      cap_rec_frames_init(&f);
      ok_none = !cap_rec_frames_verdict(&f, &why) && strcmp(why, "no read back frame was judged") == 0;

      /* 129 帧里坏 7 帧、全在起步窗口（第 3、5、…、15 帧）：开发板读数 122/129，通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 129u; i++) {
         int bad = (i >= 3u && i <= 15u && (i % 2u) == 1u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_board = cap_rec_frames_verdict(&f, &why) && f.judged == 129u && f.app == 122u && f.other == 7u &&
                 f.warm_judged == 16u && f.warm_other == 7u && f.warm_last_bad == 15u &&
                 cap_rec_frames_start(&f) == 16u && f.tail_judged == 113u &&
                 f.tail_app == 113u;

      /* 同样 7 帧坏、但落在中段（第 40～46 帧）：判读起点之后一帧坏帧就计入 95% 的比例，不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 129u; i++) {
         int bad = (i >= 40u && i <= 46u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_tail = !cap_rec_frames_verdict(&f, &why) &&
                strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0 &&
                f.warm_last_bad == CAP_REC_NO_FRAME;

      /* 坏帧正好落在判读起点之后（第 16～22 帧）：边界不吞掉边界之后的坏帧，同样不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 129u; i++) {
         int bad = (i >= 16u && i <= 22u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_edge = !cap_rec_frames_verdict(&f, &why) &&
                strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0;

      /* 起步段里全是糊（一帧探针画面都没有）：没有判读起点，不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 10u; i++) {
         cap_rec_frames_add(&f, i, CAP_VERDICT_OTHER);
      }
      ok_nostart = !cap_rec_frames_verdict(&f, &why) &&
                   strcmp(why, "no probe scene frame after the encoder start-up") == 0;

      /* 全帧探针画面、131 帧（与开发板 2325 同帧数）：起点是第 0 帧，一帧也不跳，通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         cap_rec_frames_add(&f, i, CAP_VERDICT_APP);
      }
      cap_rec_frames_line(line, sizeof(line), &f);
      ok_full = cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 0u &&
                strcmp(line, "REC frames judged=131 app=131 black=0 stale=0 other=0 first_bad=- last_bad=- "
                              "warm=16 warm_app=16 tail=131 tail_app=131 tail_stale=0 skip=0") == 0;

      /* 包 30.26.1214.2325 的 `record-hwenc` 形状（131 帧，app=116、other=15，最后一帧坏帧是第 19 帧，
       * 起步糊越过 16 帧的窗口）：起点跟着读回画面挪到第 20 帧，之后 111 帧全是探针画面，通过。
       * 旧口径在这里把起点截在窗口末尾（第 16 帧）——那一帧自己还在糊里，首帧对照必然 FAIL，就是这两片
       * 判 FAIL 的原因。整行照开发板读数写，tail/skip 是改后的值（tail 从 115 变成 111、skip 从 16 变成 20）。 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      cap_rec_frames_line(line, sizeof(line), &f);
      ok_2325 = cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 20u &&
                 f.warm_last_bad == 15u &&
                 strcmp(line,
                        "REC frames judged=131 app=116 black=0 stale=0 other=15 first_bad=2:other last_bad=19:other "
                        "warm=16 warm_app=5 tail=111 tail_app=111 tail_stale=0 skip=20") == 0;

      /* 包 30.26.1214.2325 的 `record-hwenc-h264ltr` 形状（135 帧，app=120、other=15，最后一帧坏帧是第 16
       * 帧）：起点挪到第 17 帧，之后 118 帧全是探针画面，同样通过——两片走同一个函数、同一套口径 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 135u; i++) {
         const int good = (i == 1u) || (i == 5u) || (i >= 17u);

         cap_rec_frames_add(&f, i, good ? CAP_VERDICT_APP : CAP_VERDICT_OTHER);
      }
      cap_rec_frames_line(line, sizeof(line), &f);
      ok_ltr = cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 17u &&
               strcmp(line,
                      "REC frames judged=135 app=120 black=0 stale=0 other=15 first_bad=0:other last_bad=16:other "
                      "warm=16 warm_app=2 tail=118 tail_app=118 tail_stale=0 skip=17") == 0;

      /* 起步糊到第 15 帧就结束（旧口径本来就够用的形状）：起点仍是第 16 帧、skip=16，之后全好则通过，
       * 起点帧号与 skip 同一个值 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i >= 3u && i <= 15u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_start16 = cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 16u && f.tail_judged == 115u &&
                   f.tail_app == 115u;

      /* 同一片（2325 的录屏形状）中段再坏 7 帧（第 40～46 帧）：起点之后的坏帧一帧也不赦免，仍不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u) || (i >= 40u && i <= 46u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_mid = !cap_rec_frames_verdict(&f, &why) &&
               strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0 &&
               cap_rec_frames_start(&f) == 20u;

      /* 起点之后的近处坏帧（第 23～29 帧，起点第 20 帧之后隔着两帧画面）：不跟着糊吞掉，仍不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u) || (i >= 23u && i <= 29u);

         cap_rec_frames_add(&f, i, bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_after = !cap_rec_frames_verdict(&f, &why) &&
                 strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0 &&
                 cap_rec_frames_start(&f) == 20u;

      /* 糊一直不收敛（前 32 帧里一帧探针画面都没有）：起点挪到上限仍没有画面，专门的原因串，不通过 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         cap_rec_frames_add(&f, i, i < 40u ? CAP_VERDICT_OTHER : CAP_VERDICT_APP);
      }
      ok_lost = !cap_rec_frames_verdict(&f, &why) && CAP_REC_START_MAX == 32u &&
                strcmp(why, "no probe scene frame within the first 32 frames of the read back video") == 0;

      /* 起点之前那一段（起步窗口之外到起点前）里的 stale 不容忍：2325 的形状把第 18 帧换成 stale
       * （起点仍被推到第 20 帧），这一段是起点跟着读回画面挪出来的，不能只当糊吞掉 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u);

         cap_rec_frames_add(&f, i, i == 18u ? CAP_VERDICT_STALE : (bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP));
      }
      ok_stale_out = !cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 20u && f.pre_stale == 1u &&
                     f.warm_stale == 0u &&
                     strcmp(why, "stale frame before the read back judging start") == 0;

      /* 起点正好落在第 18 帧、第 17 帧是 stale：stale 就在起点前一帧，一样判 FAIL */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 16u);

         cap_rec_frames_add(&f, i, i == 17u ? CAP_VERDICT_STALE : (bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP));
      }
      ok_stale_pre = !cap_rec_frames_verdict(&f, &why) && cap_rec_frames_start(&f) == 18u && f.pre_stale == 1u &&
                     strcmp(why, "stale frame before the read back judging start") == 0;

      /* 起点之后中段的 stale 仍按 95% 判（与 other 同一个口径，不另设原因串）：2325 的形状 + 第 40～46
       * 帧 stale → 104/111 = 93.7%，原因仍是那条 95% 的；tail_stale 计到 7 */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u);
         int verdict = bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP;

         if (i >= 40u && i <= 46u) {
            verdict = CAP_VERDICT_STALE;
         }
         cap_rec_frames_add(&f, i, verdict);
      }
      ok_stale_mid = !cap_rec_frames_verdict(&f, &why) && f.pre_stale == 0u && f.tail_stale == 7u &&
                     strcmp(why, "read back frames below 95% probe scene after the encoder start-up") == 0;

      /* 起点之前的黑帧仍判 FAIL：黑帧是全程计数，不看起点（第 18 帧换成黑帧） */
      cap_rec_frames_init(&f);
      for (uint32_t i = 0; i < 131u; i++) {
         const int bad = (i == 2u) || (i >= 6u && i <= 19u);

         cap_rec_frames_add(&f, i, i == 18u ? CAP_VERDICT_BLACK : (bad ? CAP_VERDICT_OTHER : CAP_VERDICT_APP));
      }
      ok_black_pre = !cap_rec_frames_verdict(&f, &why) && f.black == 1u &&
                     strcmp(why, "black frames in the read back video") == 0;

      ok = ok_all && ok_warm && ok_stale && ok_two && ok_black && ok_none && ok_board && ok_tail && ok_edge &&
           ok_nostart && ok_full && ok_2325 && ok_ltr && ok_start16 && ok_mid && ok_after && ok_lost &&
           ok_stale_out && ok_stale_pre && ok_stale_mid && ok_black_pre;
      snprintf(detail, sizeof(detail),
               "all=%d warm=%d stale=%d two=%d black=%d none=%d board=%d tail=%d edge=%d nostart=%d full=%d "
               "2325=%d ltr=%d start16=%d mid=%d after=%d lost=%d stale-out=%d stale-pre=%d stale-mid=%d "
               "black-pre=%d",
               ok_all, ok_warm, ok_stale, ok_two, ok_black, ok_none, ok_board, ok_tail, ok_edge, ok_nostart, ok_full,
               ok_2325, ok_ltr, ok_start16, ok_mid, ok_after, ok_lost, ok_stale_out, ok_stale_pre, ok_stale_mid,
               ok_black_pre);
      st("rec-frames", ok, detail);
   }

   /* 颜色行：读回帧是全 0 的 NV12 解出来的绿色（首末帧判 stale 的一种情形）时，底色与写出的底色差得远，
    * 判读结论与两种占比原样写出 */
   {
      const uint8_t wbg[3] = { 31u, 26u, 26u };
      const uint8_t rbg[3] = { 0u, 135u, 0u };
      cap_frame rb;
      char line[200];

      memset(&rb, 0, sizeof(rb));
      rb.verdict = CAP_VERDICT_STALE;
      rb.bg_frac = 0.0;
      rb.black_frac = 0.0;
      cap_rec_color_line(line, sizeof(line), "first", wbg, rbg, &rb);
      ok = strcmp(line, "REC color=first written=31,26,26 readback=0,135,0 readback_verdict=stale readback_bg=0.0 "
                        "readback_black=0.0") == 0;
      st("rec-color-line", ok, line);
   }
}
