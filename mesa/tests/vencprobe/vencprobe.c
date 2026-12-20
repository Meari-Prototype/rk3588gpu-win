/*
 * gpu-win/mesa/tests/vencprobe/vencprobe.c：视频编码探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：把编码寄存器库算出的写表经 D3DKMT 提交到本驱动的编码节点，再按系统 Media Foundation 的
 * H.264 解码器解出的帧、码流的语法核对结果与两遍编码的逐字节比对判定输出。程序不开窗口，屏幕上
 * 不绘制任何内容，输出英文；以管理员运行（读驱动日志）。
 *
 * 组（每项一行 TEST <名字> PASS|FAIL，末行 RESULT pass=<n> fail=<n> exit=<n>）：
 *   -selftest  不碰编码节点：用 MF 的 H.264 解码器（软件模式，不交设备管理器）解 vdecprobe_vectors.h 的
 *              四段码流，逐帧把裁剪后的 NV12 与向量里的 CRC32 比较，并打印每帧的 MD5；再用每块硬件适配器的
 *              D3D11 HEVC 解码器解 vdecprobe_hevc_vectors.h 的两段 8 位向量（10 位一段不做），同样逐帧比
 *              CRC32；后一段证明 HEVC 的解码路径本身没错（系统没有 HEVC 解码器的 MFT）。末尾两项 JPEG：库写
 *              的 JFIF 头（venc_jpeg_header）与生成脚本写的头逐字节比较，接生成脚本给的熵编码段（一张不分段、
 *              一张三段带 RST，末段按"末段 EOI 由硬件写"补 EOI），核标记结构，再用 WIC 的系统 JPEG 解码器解
 *              成 Y、Cb、Cr 三个平面与源图样比 PSNR。电脑与开发板都能运行。
 *   -reject    单元 3 的每条拒绝规则一张只违反它的写表，判据是提交返回成功、驱动日志写出该条原因；末尾
 *              四项核对 Escape 0xE0A VIDEO_ENC_RESULT（被拒那一笔的用户序号、环里没有的序号、序号为 0、
 *              没带 hContext）。之后是单元 6 的段：VEPU121 校验的每条规则一张只违反它的写表交给第一个核
 *              （同一原因每个进程每个单元只写第一次时按该核的 Reject 计数判），最后一项不改表编一帧证明
 *              核仍可用（reject-u6-<规则>、reject-u6-valid）；组前组后各读一次 VIDEO_STATE 写该核的
 *              Reject 与 Start 增量（只写 INFO）。没有编码节点时单元 3 的各项整组 SKIP；没有 VEPU121
 *              节点时单元 6 的段每个名字一行 SKIP 并写原因（各节点的序号、引擎类型与名字）。
 *   -h264e     按段表的七段（vencprobe_core.h 的 VpcSegmentPlan）：每帧组写表、提交到编码上下文、等栅栏、按用户序号取结果环的一项、
 *              由库判定；每段结束做语法核对、用 MF 的 H.264 解码器（软件模式）解整段比逐帧 PSNR 与 MD5、
 *              核 0x400C 换算的平均 QP，图样 B 的两段另核 P 帧远小于 IDR（帧间预测）；再隔一段别的编码把整段
 *              编一遍，两遍逐字节相同（不同时写出第一处不同的帧与字节偏移）。没有编码节点时整组 SKIP 并写原因。
 *              缺省组是 -reject -h264e。
 *   -h265e     按 HEVC 的段表（VpcH265SegmentPlan）的六段：每帧由 HEVC 编码库（venc_h265.h）出写表、提交、
 *              取结果、由库判定；每段结束核整段码流的语法、核 0x400C 换算的平均 QP（除数按编码尺寸里的 8×8
 *              块数），图样 B 的一段另核帧间预测；再隔一段别的编码把整段编一遍，两遍逐字节相同；4096×2304 一段
 *              另判 SPS 的 level。没有编码节点时整组 SKIP 并写原因。这一组不解码（HEVC 的复核在电脑上用 -verify
 *              做），不进缺省组。
 *   -mcore     一个进程两台设备（A、B，同一个适配器），各建一个编码上下文：A 编 high_1280x720、B 编
 *              high_1920x1080。先在 A 上把两段各单独编一次作参照（单个上下文，全部在编码核 0 上），再建 B，
 *              两次运行（次序 AB 与 BA）：每次运行先准备两个上下文的全部帧，再连续提交先手的全部帧、连续提交
 *              后手的全部帧，最后才按提交次序逐帧等结果；先手的作业进编码核 0，后手的作业排在先手之后上报、
 *              一直在途，进编码核 1。每段码流与参照逐字节相同；每次运行前后各读一次 VIDEO_STATE，判错误计数、
 *              两个核的启动数与"另一引擎正在执行时启动"。读 VIDEO_STATE 判编码核 1 没有起来时整组 SKIP。不进
 *              缺省组。
 *   -mcorefault 两次故障运行：A 的坏帧（四个码流地址指到一段没有映射的地址）第一次落编码核 0、第二次落编码核 1，
 *              B 在它的页错误、上报与复位期间一直逐帧提交与等待。判四项：坏帧按失败收尾并对上日志、B 每帧与每遍
 *              都通过且不被置为出错、页错误与复位只在一个核上、B 至少一帧整个落在那个核的复位期间（按日志行的先后
 *              判）。之后两个上下文按 -mcore 的运行 1 再编一次（一项 recovery）。不进缺省组。
 *   -fault     两个失败用例（码流地址没有映射、看门狗立即到期），期望页错误或看门狗、编码核复位；每项之后
 *              重建设备与编码上下文，再编一帧判通过。之后是单元 6 的段：第二个核（只找到一个核时用它）上
 *              码流地址（0x134）指到 0xE02 核实没有映射的地址的坏帧，期望该核页错误并复位（fault-u6-
 *              badaddr）；重建设备之后每个找到的核各编一帧图样 A 640x480（fault-u6-after-<k>，判据同
 *              -jpege）；组末判肇事核的 Fault 与 Reset 各加 1、其它核的错误计数不变（fault-u6-state）。
 *              没有 VEPU121 节点时这一段每个名字一行 SKIP。不进缺省组。
 *   -jpege     VEPU121 四个 JPEG 编码核的第一个（优先 VEPU121-0）上按 vencprobe_jpege.h 的用例表编 98 个
 *              用例（图样 A、B × 四种尺寸 × 两档 Q × 六种输入，另两个旋转用例；每个不分段），另加三项：
 *              同一用例连编两遍逐字节相同（jpege-repeat）、输出容量给 64 KiB 的作业必须失败且护栏页完好
 *              没有页错误（jpege-bufful）、整组的日志段里没有本进程的超时、页错误与复位行（jpege-log）。
 *              每个用例核结果、段尾、标记结构、WIC 解出的三个平面的 PSNR。没有 VEPU121 节点时整组 SKIP 并
 *              写原因（各节点的序号、引擎类型与名字）。不进缺省组。
 *   -jpegemc   三张大图（图样 B 1920x1080、图样 B 3840x2160、图样 A 8176x8176，NV12、Q90）按找到的核数
 *              分段，段 k 交给第 k 个核，四段全部交出之后再依次等；拼接后判标记、WIC 解码与 PSNR。另三
 *              项：1920x1080 在第一个核上不分段编一次（jpegemc-1080p-single，与四段比耗时）、每个找到的
 *              核各编一张 1280x720 同时在途（jpegemc-quad-<k>，四份输出逐字节相同，jpegemc-quad-same）、
 *              组前组后各读一次 VIDEO_STATE 判每核的完成计数与四项错误计数（jpegemc-state）。找到的核
 *              少于 2 个时整组 SKIP。-save 与它同用时每个通过项写 .jpg 与 .src。不进缺省组。
 *   -jdump     不碰 GPU：1920x1080 NV12 Q90 不分段与四段、1280x720 NV12 Q90 不分段各一次，用固定的假地址
 *              打印计划、头长与 CRC32、每段 venc_jpeg_img 的七个寄存器（0x0C0、0x0C4、0x0F0、0x134、0x19C、
 *              0x1AC、0x1B4）与 venc_jpeg_emit 的结果、条目数、地址条目数（jdump-single、jdump-parts4、
 *              jdump-small；打印的值与寄存器库单测的写表期望逐项对照）。与 -regs 一起用时每段另打印条数行
 *              与逐条写表。不进缺省组。
 *   -rc <配置>[,<配置>…] 与 -h264e 或 -h265e 同用：所选的编码不运行固定 QP 的段表，改为按码率配置各编 270 帧
 *              （1920×1080、30 帧/秒、3 个码率窗口、GOP 60、图样 C）。五种配置是 cbr1、cbr2、cbr4（1、2、4 Mbit/s
 *              的 CBR）、vbr2p3（峰值受限 VBR，平均 2 Mbit/s、峰值 3 Mbit/s）与 ldvbr2（低延迟 VBR，峰值
 *              2 Mbit/s、缓冲 100 ms），也可以用 all。每帧经码率控制取帧 QP、宏块 QP 的上下限与目标位数，编完把
 *              结果交回码率控制；打印逐帧行、累计行与最后一个码率窗口的一行，每种配置一项 TEST
 *              rc_<h264|h265>_<配置>。这一组只编、不存盘、不解码。没有编码节点时每份配置一项 SKIP 并写原因。
 *   -verify <目录> 读 -save 写下的三份文件，用 MF 的软件模式与每块硬件适配器各解一次（本驱动的适配器只在 -hw
 *              时用，它要打开 H.264 开关），逐帧 MD5 与 PSNR 与 -save 记下的比对；记录里没有板上解码结果（板上
 *              没有 MF 的 H.264 解码器）的帧按 .yuv 算 PSNR、与 VpcPsnrFloor 的下限比。H.264 的六段之后接着判
 *              HEVC 的五段：每块硬件适配器的 D3D11 HEVC 解码器各解一遍，帧数必须相等，PSNR 按 VpcPsnrFloor 的
 *              下限判（-h265e -save 不解码，记录里没有 MD5 与 PSNR），另有逐帧 MD5 的跨适配器对照行。
 *   -dump      不访问 GPU，用固定的假地址打印每段每帧的配置、参数集与写表（条数、地址条数）；H.264 的七段
 *              之后接着打 HEVC 的六段（另打印 0x3B4 与 0x3B8 两个语法寄存器）；与 -c 一起用时把首段 IDR 与
 *              第一个 P 帧的输入、写表与库的可写区段表写成 C 数组（供库的单测）。
 *   -rdump     不访问 GPU，打印开 ROI 的四段（H.264 与 HEVC 的相对、绝对模式各一段，都是 1920x1080、IDR 与 P
 *              两帧、帧 QP 30）：每段的块图（DUMPMAP 两块）、每帧的配置行（与 -dump 的配置行同形，另带矩形与
 *              八个区的 QP 上下限）、写表（条数行、地址条数、逐条 entry 行）与两块 ROI 配置块的字节（DUMPMEM，
 *              行形同解码探针）。ROI 的配置由编码寄存器库的 venc_roi_build 按 16x16 块图生成。不进缺省组。
 *   -regs      与 -dump 或 -jdump 一起用：每帧（-jdump 的每段）在条数行之后逐条打印写表（entry 行，行形与
 *              解码探针相同）。不给时 -dump 与 -jdump 的输出都不变。
 *   -save <目录> 写每段的 .264 或 .265、源图样的 .yuv 与逐帧读数的 MD5 文本（与 -h264e 或 -h265e 一起用）；
 *              与 -jpege、-jpegemc 一起用时每个通过项写 <名字>.jpg 与 <名字>.src。
 *   -fill <字节> 与 -h265e 一起用（不与 -rc）：两遍的每一段在第一帧之前把重建帧、缩略帧与同位运动矢量缓冲
 *              填成这个字节（十六进制两位），启动行写 fill 0x<字节>。用于诊断硬件是否读到本序列没写过的区域。
 *   -hw        与 -verify 一起用：本驱动的适配器也解一次（开发板上打开 H.264 开关之后可选的一步）。
 *   -Luid <高32位>:<低32位>、-Timeout <毫秒> 的含义见用法。
 *
 * 除 -verify 之外各组都直接提交到编码节点；-verify 只读磁盘上的文件与 MF 解码器。-fault、-mcore、-mcorefault 与
 * -verify 只在显式给出时运行。
 *
 * 文件分工：纯逻辑（两种源图样、PSNR、MD5、语法核对、码率配置与判据、两核组的计划与判定、两核故障组的四项判定）
 * 在 vencprobe_core.h，由 vencprobe_test 单测；JPEG 各组的纯逻辑（六种输入的源图样写法、参照平面、PSNR 下限、
 * 标记与段尾核对）在 vencprobe_jpege.h，同由 vencprobe_test 单测；MF 解码在 vencprobe_mf.h；D3D11 的 HEVC 解码在
 * vencprobe_d11.h；WIC 的平面解码在 vencprobe_wic.h（只由本文件包含，放在 <initguid.h> 之后：接口 IID 用
 * DEFINE_GUID 本地定义，其余 GUID 靠 initguid 在本翻译单元里定义）；-selftest 两项 JPEG 的自测码流在
 * vencprobe_jpege_data.h（由 vencprobe_jpege_gen.py 生成，不手改）；D3DKMT 层在 vencprobe_kmt.h；HEVC 一组与
 * -dump 的 HEVC 段在 vencprobe_h265.h；两核组与两核故障组在 vencprobe_mcore.h；码率组在 vencprobe_rc.h；JPEG
 * 各组的设备层与三组（-jpege、-jpegemc、-jdump）在 vencprobe_jpege_run.h（本文件在 -dump 一节之前包含这几个头，
 * 两种格式与各组共用提交、结果环与护栏页的辅助函数）；-rdump 一组在 vencprobe_roi.h（同样在 -dump 一节之后
 * 包含：它用这一节的假地址与逐条写表的打印）。
 * 只读包含 ../vdecprobe 的 vdecprobe_h264.h、vdecprobe_gen.h、vdecprobe_vectors.h、vdecprobe_hevc.h 与
 * vdecprobe_hevc_vectors.h，不改解码探针的任何文件。
 *
 * 用法：vencprobe [-selftest] [-reject] [-h264e] [-h265e] [-mcore] [-mcorefault] [-fault] [-jpege]
 *                 [-jpegemc] [-jdump] [-verify <目录> [-hw]] [-dump [-c <文件>]] [-rdump] [-regs]
 *                 [-rc <配置>[,<配置>…] | -rc all] [-save <目录>] [-fill <字节>]
 *                 [-Luid <高32位>:<低32位>] [-Timeout <毫秒>]

 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64 -Only vencprobe -Src <mesa 槽位>
 *       （clang-cl /W4 /WX；同一次编译把 src/rockchip/venc 下除 *_test.c 以外的 .c 编进本程序）
 */

#include <windows.h>              /* HRESULT、LUID、CoInitializeEx */
#include <initguid.h>             /* 必须排在接口头之前：让 MF 与 D3D 的 GUID 在本翻译单元里真正定义 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int g_pass;
static int g_fail;

/* ---- 输出 -------------------------------------------------------------------------------------------------------- */

/* 一项判定。失败说明只写在 FAIL 行上：PASS 行带上这段话时，读结果的人会把通过读成失败。 */
static void
Test (const char *Name, int Ok, const char *Why)
{
  if (Ok != 0) {
    printf ("TEST %s PASS\n", Name);
    g_pass++;
    return;
  }
  printf ("TEST %s FAIL%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
          ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
  g_fail++;
}

/* 一行读数：期望值与读到的值都要写出来，判定失败时据此定位。不计对数。 */
static void
Info (const char *Fmt, ...)
{
  va_list Ap;

  printf ("INFO  ");
  va_start (Ap, Fmt);
  vprintf (Fmt, Ap);
  va_end (Ap);
  printf ("\n");
}

/* 一项不判通过也不判失败（没有可核对的对象），写原因。 */
static void
Skip (const char *Name, const char *Why)
{
  printf ("TEST %s SKIP%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
          ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
}

/* ---- CRC32 ------------------------------------------------------------------------------------------------------- */

/* CRC32（反射式，多项式 0xEDB88320）。初值 0xFFFFFFFF、最后取反由调用方做，与 vdecprobe_vectors.h 里
   每帧的 Crc32 同一算法：先亮度行、再色度行。 */
static uint32_t
VpCrc32 (uint32_t Crc, const uint8_t *Data, size_t Bytes)
{
  size_t I;
  unsigned Bit;

  for (I = 0; I < Bytes; I++) {
    Crc ^= (uint32_t)Data[I];
    for (Bit = 0; Bit < 8u; Bit++) {
      Crc = (Crc >> 1) ^ ((Crc & 1u) ? 0xEDB88320u : 0u);
    }
  }
  return Crc;
}

#include "vencprobe_core.h"
#include "../vdecprobe/vdecprobe_vectors.h"
#include "venc_h264.h"            /* 编码寄存器库：布局、参数集、每帧写表、结果判定 */
#include "vepu580_regs.h"         /* 寄存器偏移与 0x02C 的位：-fault 要改的两笔与看门狗位按它的名字取 */
#include "vencprobe_mf.h"
#include "vencprobe_kmt.h"
#include "vencprobe_d11.h"        /* D3D11 的 HEVC 解码：-verify 与 -selftest 的 HEVC 部分，只依赖 vdecprobe_hevc.h */
#include "../vdecprobe/vdecprobe_hevc_vectors.h"   /* -selftest 的 HEVC 两段 8 位向量与两块显卡的参照 CRC32 */
#include "vencprobe_jpege.h"      /* JPEG 各组的纯逻辑：布局、参照平面、PSNR 下限、标记与段尾核对 */
#include "vencprobe_wic.h"        /* JPEG 各组的平面解码（系统的 WIC JPEG 解码器）：只由本文件包含，须在 <initguid.h> 之后 */
#include "vencprobe_jpege_data.h" /* -selftest 两项 JPEG 的自测码流：vencprobe_jpege_gen.py 生成，不手改 */

/* ---- -selftest：MF 软件模式解四段向量 ---------------------------------------------------------------------------- */

/* 一次给全部四段记同一 FAIL：COM 或 MF 启停失败时用，此时一帧都没解，不能报成功。调用方在 Info 行
   写下 hr，判定失败时据此定位。系统没有 H.264 解码器是另一回事，由各段按 SKIP 记。 */
static void
VpSelfTestAllFail (const char *Why)
{
  uint32_t I;
  char Name[64];

  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    snprintf (Name, sizeof (Name), "selftest_%s", k_vdv_segments[I].Name);
    Test (Name, 0, Why);
  }
}

/* 一段解下来逐帧比 CRC32。返回 1 = 帧数与逐帧 CRC32 都与向量相同。 */
static int
VpSelfTestSegment (const VDV_SEGMENT *Seg, const VPMF_SEGMENT *Got)
{
  uint32_t F;
  int Ok = 1;
  size_t LumaBytes = (size_t)Seg->Width * (size_t)Seg->Height;
  size_t ChromaBytes = (size_t)Seg->Width * (size_t)(Seg->Height / 2u);

  if (Got->Count != Seg->FrameCount) {
    Info ("selftest %s: the decoder produced %u of %u frame(s)", Seg->Name, (unsigned)Got->Count,
          (unsigned)Seg->FrameCount);
    Ok = 0;
  }
  for (F = 0u; (F < Got->Count) && (F < Seg->FrameCount); F++) {
    const VPMF_FRAME *Fr = &Got->Frame[F];
    uint32_t Crc = 0xFFFFFFFFu;
    uint32_t Want = Seg->Frames[F].Crc32;

    Crc = VpCrc32 (Crc, Fr->Luma, LumaBytes);
    Crc = VpCrc32 (Crc, Fr->Chroma, ChromaBytes);
    Crc ^= 0xFFFFFFFFu;
    Info ("selftest %s: frame %u (poc %ld) crc=0x%08x want=0x%08x md5=%s", Seg->Name, (unsigned)F,
          (long)Seg->Frames[F].Poc, (unsigned)Crc, (unsigned)Want, Fr->Md5Hex);
    if (Crc != Want) {
      Ok = 0;
    }
  }
  return Ok;
}

/* HEVC 的两段自检在 -verify 的辅助函数之后：它要用 VpvAdaptersOpen 枚举适配器，见那一节。JPEG 的两项（库写的头
   接生成脚本的熵编码段，经 WIC 解出比 PSNR）也定义在后面，函数体见 -selftest 的 HEVC 段之后。 */
static void VpRunSelfTestHevc (void);
static void VpRunSelfTestJpege (void);
/* 单元 6 的两段在 vencprobe_jpege_run.h 里（本文件后面才包含）：-reject、-fault 的单元 3 各项末尾各接一段，
   自己建 JPEG 四核的设备层，没有 VEPU121 节点时每个名字一行 SKIP。 */
static void VpjRunRejectU6 (const char *LuidArg, DWORD TimeoutMs);
static void VpjRunFaultU6 (const char *LuidArg, DWORD TimeoutMs);

static void
VpRunSelfTest (void)
{
  HRESULT hr;
  int ComInit = 0;
  int MfInit = 0;
  int MfOk = 1;
  uint32_t I;

  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (SUCCEEDED (hr)) {
    ComInit = 1;
  } else if (hr != RPC_E_CHANGED_MODE) {
    Info ("selftest: CoInitializeEx(COINIT_MULTITHREADED) failed hr=0x%08lx", (unsigned long)hr);
    VpSelfTestAllFail ("CoInitializeEx(COINIT_MULTITHREADED) failed");
    MfOk = 0;
  }
  if (MfOk != 0) {
    hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
    if (FAILED (hr)) {
      Info ("selftest: MFStartup failed hr=0x%08lx", (unsigned long)hr);
      VpSelfTestAllFail ("MFStartup failed");
      MfOk = 0;
    } else {
      MfInit = 1;
    }
  }

  for (I = 0u; (MfOk != 0) && (I < VDV_SEGMENT_COUNT); I++) {
    const VDV_SEGMENT *Seg = &k_vdv_segments[I];
    VPMF_DEC D;
    VPMF_SEGMENT Got;
    const char *Why = NULL;
    int NoDecoder = 0;
    char Name[64];

    snprintf (Name, sizeof (Name), "selftest_%s", Seg->Name);
    memset (&Got, 0, sizeof (Got));
    hr = VpmfOpen (&D, 0, NULL, NULL, &Why, &NoDecoder);
    if (FAILED (hr)) {
      Info ("selftest %s: hr=0x%08lx", Seg->Name, (unsigned long)hr);
      /* 系统没有 H.264 解码器时没有可核对的对象，记 SKIP；其余失败一帧都没解，记 FAIL。 */
      if (NoDecoder != 0) {
        Skip (Name, Why);
      } else {
        Test (Name, 0, Why);
      }
      continue;
    }
    hr = VpmfDecode (&D, Seg->Data, Seg->Bytes, Seg->Width, Seg->Height, &Got, &Why);
    VpmfClose (&D);
    if (FAILED (hr)) {
      Info ("selftest %s: hr=0x%08lx", Seg->Name, (unsigned long)hr);
      Test (Name, 0, Why);
      VpmfFreeSegment (&Got);
      continue;
    }
    Test (Name, VpSelfTestSegment (Seg, &Got),
          "the frame count or a frame's CRC32 differs from the vector in vdecprobe_vectors.h (readings above)");
    VpmfFreeSegment (&Got);
  }

  /* HEVC 一段不经 MF：系统没有 HEVC 解码器的 MFT，这一组的解码路径是显卡的 D3D11 解码器。MF 起不来时照运行。
     JPEG 的两项在最后：库写的头与 WIC 的解码都不经 MF，COM 在 VpRunSelfTestJpege 里自己配对。 */
  VpRunSelfTestHevc ();
  VpRunSelfTestJpege ();

  if (MfInit != 0) {
    (void)MFShutdown ();
  }
  if (ComInit != 0) {
    CoUninitialize ();
  }
}

/* ---- -reject：单元 3 的每条拒绝规则一张写表 ---------------------------------------------------------------------- */

/*
 * 每一条拒绝规则一张只违反它的写表（docs/video/engine/validation/reference.md 第 1.3、4 节）。判据是"提交返回
 * 成功、驱动日志写出该条原因"：被拒的提交不发作业、不碰编码核的寄存器，因此 -reject 不需要编码核在运行。
 *
 * 原因码 0（私有数据长度不足、魔数）、2（单元号不在 1～3、单元号与编码上下文不符）、7（内核自管/不可写）与 9
 * （标志位）各有多个来源，驱动的去重键是（进程号，单元号，原因码）：同一个进程在单元 3 上只写第一次。因此每一码的
 * 第一源按日志原文判，其余来源改用"本步没有作业开始行、且编码的拒绝计数恰好加一"判（与 vdecprobe 处理原因码 9
 * 头来源的做法相同）。
 */
enum {
  VPRJ_SHORT_PRIV = 0,
  VPRJ_MAGIC,
  VPRJ_VERSION,
  VPRJ_UNIT,
  VPRJ_FORMAT,
  VPRJ_COUNT,
  VPRJ_ALIGN,
  VPRJ_KERNEL_START,
  VPRJ_KERNEL_STATE,
  VPRJ_KERNEL_ADDRESS,
  VPRJ_DUP,
  VPRJ_FLAGS_ENTRY,
  VPRJ_FLAGS_HEADER,
  VPRJ_IOVA_HI,
  VPRJ_IOVA_RESV,
  VPRJ_UNIT_MISMATCH,
  VPRJ_TOTAL
};

/*
 * 长度不足的一项按解码节点的私有数据长度（3088 字节）提交。它排在第一项：原因码 0 的两个来源共用一行日志，
 * 先运行的那一项写出原文，长度来源的原文带驱动收到的字节数，能直接证明系统把 3088 这个长度原样交给了驱动；
 * 魔数来源排第二，按计数判。系统若在调用驱动之前就拒绝这个长度，提交返回失败，这一项记 SKIP 并写返回码。
 */
#define VPRJ_SHORT_PRIV_BYTES ((UINT)RKG_VID_SUB_PRIV_SIZE)

typedef struct {
  const char *Name;       /* TEST 名 */
  const char *Want;       /* 日志里应出现的原文片段；NULL = 按拒绝计数与"本步没有作业开始行"判 */
  const char *Why;        /* 判据的说明，进 INFO 行 */
  int         NeedResv;   /* 1 = 这一条要本进程有内核预留区才可能被拒 */
  UINT        PrivBytes;  /* 交出的私有数据长度；0 = 整个 16408 字节的结构（写表加用户序号） */
} VPRJ_CASE;

static const VPRJ_CASE k_vprj[VPRJ_TOTAL] = {
  { "reject_short_priv",    "(umd 3088 bytes of 16408) is not a readable 16408-byte write table", "reason 0 from the length: the 3088-byte decode-node private data is not the 16408-byte encode submission", 0, VPRJ_SHORT_PRIV_BYTES },
  { "reject_magic",         NULL,                           "reason 0 from the header: magic 'VKGR' is not 'WKGR'", 0, 0u },
  { "reject_version",       "version 2 != 1",               "reason 1: header version", 0, 0u },
  { "reject_unit",          "!= 3 (VEPU580)",               "reason 2: unit number", 0, 0u },
  { "reject_format",        VPK_WANT_REJECT_FORMAT,         "reason 3: format number 0 is neither 0x100 (H.264) nor 0x101 (HEVC)", 0, 0u },
  { "reject_count",         "> 2048",                       "reason 4: entry count over the cap", 0, 0u },
  { "reject_align",         "not 4-byte aligned",           "reason 5: register offset not 4-byte aligned", 0, 0u },
  { "reject_kernel_start",  "is kernel-owned (not-writable)", "reason 7: the start register 0x010 is not writable", 0, 0u },
  { "reject_kernel_state",  NULL,                           "reason 7 from the state segment: register 0x4000 is not writable", 0, 0u },
  { "reject_kernel_address", NULL,                           "reason 7 from the address table: 0x030 carries the IOVA flag but is not an address register", 0, 0u },
  { "reject_dup",           "at entry ",                    "reason 8: the same register twice", 0, 0u },
  { "reject_flags_entry",   " flags 0x2",                   "reason 9 from an entry: reserved flag bits", 0, 0u },
  { "reject_flags_header",  NULL,                           "reason 9 from the header: the write table must not run", 0, 0u },
  { "reject_iova_hi",       ">= 0xFFE00000",                "reason 10: address at or above 0xFFE00000", 0, 0u },
  { "reject_iova_resv",     "in reservation [",             "reason 11: address inside the process reservation", 1, 0u },
  { "reject_unit_mismatch", NULL,                           "reason 2 from the context: a valid unit-1 table on the encode context", 0, 0u },
};

/* 单元 3 的写表头：单元号 3、格式号 0x100（格式 0x100 的 HEVC 是第二段）。 */
static void
VprjHeader (RKG_VID_SUB_PRIV_VEPU580 *Sp)
{
  memset (Sp, 0, sizeof (*Sp));
  Sp->Magic = RKG_VID_SUB_PRIV_MAGIC;
  Sp->Version = (uint16_t)RKG_VID_SUB_PRIV_VERSION;
  Sp->Unit = (uint16_t)RKG_VID_SUB_UNIT_VEPU580;
  Sp->Format = (uint16_t)RKG_VID_SUB_FMT_H264E;
}

static void
VprjEntry (RKG_VID_SUB_PRIV_VEPU580 *Sp, uint16_t Reg, uint16_t Flags, uint32_t Value)
{
  if (Sp->Count >= (uint16_t)RKG_VID_SUB_MAX_ENTRIES_VEPU580) {
    return;
  }
  Sp->Entry[Sp->Count].Reg = Reg;
  Sp->Entry[Sp->Count].Flags = Flags;
  Sp->Entry[Sp->Count].Value = Value;
  Sp->Count++;
}

/* 设备侧状态（含 2 MiB 的日志汇总）放在静态区：放在栈上会溢出（缺省栈 1 MiB）。 */
static VPK_APP g_vprjApp;

/* 一条规则的写表。0x030～0x05C 是控制段（可写，不是地址寄存器），0x010 与 0x4000 不在可写区段里，
   0x280 是 32 个地址寄存器之一。 */
static void
VprjBuild (int Kind, const VPK_APP *A, RKG_VID_SUB_PRIV_VEPU580 *Sp)
{
  uint64_t Va;

  VprjHeader (Sp);
  switch (Kind) {
  case VPRJ_MAGIC:                     /* 原因码 0：别的本驱动魔数（'VKGR' 是上下文的） */
    Sp->Magic = RKG_VID_CTX_PRIV_MAGIC;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  case VPRJ_VERSION:                   /* 原因码 1 */
    Sp->Version = 2u;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  case VPRJ_UNIT:                      /* 原因码 2：单元号 0 不在 1、2、3 之内 */
    Sp->Unit = 0u;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  case VPRJ_FORMAT:                    /* 原因码 3：0（HEVC）不是 0x100 */
    Sp->Format = (uint16_t)RKG_VID_SUB_FMT_HEVC;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  case VPRJ_COUNT:                     /* 原因码 4：超上限不截断；条目数组写不下第 2049 条 */
    Sp->Count = (uint16_t)(RKG_VID_SUB_MAX_ENTRIES_VEPU580 + 1u);
    break;
  case VPRJ_ALIGN:                     /* 原因码 5：0x033 不是 4 的倍数（对齐先于可写区段） */
    VprjEntry (Sp, 0x033u, 0u, 1u);
    break;
  case VPRJ_KERNEL_START:              /* 原因码 7（种类 not-writable）：启动位 0x010 */
    VprjEntry (Sp, 0x010u, 0u, 1u);
    break;
  case VPRJ_KERNEL_STATE:              /* 原因码 7（又一个 not-writable）：状态段 0x4000 不可写 */
    VprjEntry (Sp, 0x4000u, 0u, 0u);
    break;
  case VPRJ_KERNEL_ADDRESS:            /* 原因码 7（种类 not-address）：0x030 可写但不是地址寄存器 */
    VprjEntry (Sp, 0x030u, RKG_VID_REG_F_IOVA, 0x10000u);   /* 板上实测的命令缓冲地址，在预留区之下 */
    break;
  case VPRJ_DUP:                       /* 原因码 8：同一 Reg 两次（0x030 在可写区段里） */
    VprjEntry (Sp, 0x030u, 0u, 1u);
    VprjEntry (Sp, 0x030u, 0u, 2u);
    break;
  case VPRJ_FLAGS_ENTRY:               /* 原因码 9（条目来源）：保留位置了非 0 */
    VprjEntry (Sp, 0x030u, 0x0002u, 1u);
    break;
  case VPRJ_FLAGS_HEADER:              /* 原因码 9（头来源）：条目全合法 */
    Sp->Flags = 1u;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  case VPRJ_IOVA_HI:                   /* 原因码 10：地址不小于 0xFFE00000 */
    VprjEntry (Sp, 0x280u, RKG_VID_REG_F_IOVA, 0xFFE00000u);
    break;
  case VPRJ_IOVA_RESV:                 /* 原因码 11：地址落在本进程的预留区之内 */
    Va = A->ResvStart + (((A->ResvSize > (2u * VPK_PAGE_BYTES)) ? VPK_PAGE_BYTES : 0u));
    VprjEntry (Sp, 0x280u, RKG_VID_REG_F_IOVA, (uint32_t)Va);
    break;
  case VPRJ_UNIT_MISMATCH:             /* 原因码 2（上下文来源）：单元 1、H.264 解码、0 条，校验本身通过；单元号与
                                          编码上下文的单元 3 不符。命令长度非 0，不按空提交当场完成 */
    Sp->Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
    Sp->Format = (uint16_t)RKG_VID_SUB_FMT_H264;
    break;
  case VPRJ_SHORT_PRIV:                /* 原因码 0（长度来源）：交出的私有数据只有解码节点的 3088 字节。魔数仍按上下文的
                                          写错：系统若把它补足 16408 字节交给驱动，驱动按魔数拒绝（日志里没有长度那一句，
                                          本项判失败），编码核不会因此被启动 */
    Sp->Magic = RKG_VID_CTX_PRIV_MAGIC;
    VprjEntry (Sp, 0x030u, 0u, 1u);
    break;
  default:
    break;
  }
}

/* 最后一笔判为"已拒绝"的整长提交的用户序号（0 = 还没有）。被拒的提交也按序完成并写结果环；环长
   RKGPU_VENC_RESULT_RING（16）、满了覆盖最旧一项，-reject 在同一上下文上提交 16 笔以上，取最后一笔才保证那一项
   还在环里。长度不足的一笔不算：驱动读不到它的用户序号。 */
static uint64_t g_vprjRefusedSeq;

/* 一条规则：提交 → 监视栅栏 → 读日志 → 判据。 */
static void
VprjRunCase (VPK_APP *A, int Kind)
{
  RKG_VID_SUB_PRIV_VEPU580 Sp;
  const VPRJ_CASE        *C = &k_vprj[Kind];
  VPK_STEP                S;
  const char             *Hit;
  uint32_t                Grew = 0u;
  int                     Seen;
  int                     Earlier = 0;
  char                    Why[640];

  VprjBuild (Kind, A, &Sp);
  VpkStep (A, C->Name, &Sp, C->PrivBytes, C->Want, &S);
  Why[0] = '\0';
  if ((S.SubmitNt != 0) && (C->PrivBytes != 0u)) {
    /* 系统在调用驱动之前按长度拒绝：驱动的这一条判定走不到，没有可核对的对象 */
    snprintf (Why, sizeof (Why), "D3DKMTSubmitCommand refused the %u-byte private data before the driver saw it (%s); "
              "the context reports %u bytes, so the driver's length check cannot be reached this way", C->PrivBytes,
              VpkNtStr (S.SubmitNt), (unsigned)RKG_VID_SUB_PRIV_SIZE_VEPU580);
    Skip (C->Name, Why);
    return;
  }
  if (S.SubmitNt != 0) {
    snprintf (Why, sizeof (Why), "submit returned %s; a refused submission must return STATUS_SUCCESS",
              VpkNtStr (S.SubmitNt));
  } else if (S.FenceOk == 0) {
    snprintf (Why, sizeof (Why), "the completion fence %llu was not reached within %lu ms (signal nt=%s); the "
              "refusal cannot be attributed to this submission", (unsigned long long)S.FenceValue,
              (unsigned long)A->TimeoutMs, VpkNtStr (S.SignalNt));
  } else if (C->Want != NULL) {
    Seen = VpkSawSince (A, C->Want, "", &Earlier);
    if (Seen == 0) {
      char Note[160];

      snprintf (Why, sizeof (Why), "no log line with \"%s\" (docs/video/engine/validation/reference.md section 2)%s",
                C->Want, VpkDroppedNote (Note, sizeof (Note), A->RunDropped, sizeof (A->Run)));
    }
  } else {
    /* 同一个原因码在单元 3 上每个进程只写第一次，这一源与早先那一例共用一行：判据是"本步没有作业开始行"，
       并且本步的拒绝计数恰好加一（证明这一笔到了驱动的校验）。计数可能晚于提交返回才读得到，先轮询到上限。 */
    int GrewOk = VpkRejectGrew (A, &S, &Grew);

    Hit = VpkLineFind (A, A->Step, "vdec: job ", " start: pid ", 1);
    if (Hit != NULL) {
      snprintf (Why, sizeof (Why), "the job started (\"%s\"): the write table passed the validation", VpkOneLine (Hit));
    } else if (GrewOk == 0) {
      if ((S.Have0 == 0) || (S.Have1 == 0)) {
        snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable, so this step has no evidence that "
                  "the submission reached the driver");
      } else if (Grew == 0u) {
        snprintf (Why, sizeof (Why), "the encode reject counter (VIDEO_STATE EncReject) stayed at %u: the submission "
                  "was not refused (no job start line either, so it did not reach the write table)", S.Reject0);
      } else {
        snprintf (Why, sizeof (Why), "the encode reject counter (VIDEO_STATE EncReject) went %u -> %u, want exactly "
                  "one more: another refused submission fell into this step", S.Reject0, S.Reject1);
      }
    }
  }
  Test (C->Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] != '\0') {
    return;
  }
  if (C->PrivBytes == 0u) {
    g_vprjRefusedSeq = S.Seq;
  }
  if (C->Want != NULL) {
    Info ("%s: %s; the log line was %s", C->Name, C->Why,
          (Earlier != 0) ? "written by an earlier submission of this process (one line per reason, per process and "
                           "unit)" : "written now");
  } else {
    Info ("%s: %s; no job start line and the encode reject counter %u -> %u (this reason code is written once per process "
          "and unit)", C->Name, C->Why, S.Reject0, S.Reject1);
  }
}

/* 整组 SKIP：没有适配器、没有编码节点或设备建不起来时，每一项各写一行带原因的 SKIP。 */
static void
VprjSkipAll (const char *Why)
{
  int K;

  for (K = 0; K < (int)VPRJ_TOTAL; K++) {
    Skip (k_vprj[K].Name, Why);
  }
  Skip ("enc_result_refused", Why);
  Skip ("enc_result_not_found", Why);
  Skip ("enc_result_seq_zero", Why);
  Skip ("enc_result_no_context", Why);
  Skip ("kmt_block", Why);
}

/* Escape 0xE0A 的四条路径：被拒的那一笔的用户序号（环里有一项：判定失败、ReadOk = 0，因为作业没有执行）、
   环里没有的序号、序号为 0、没带 hContext。判据是信封状态（驱动的返回值经 Hdr->status 传回）与出参的字段。 */
static void
VprjRunEncResult (VPK_APP *A)
{
  rkgpu_video_enc_result Res;
  NTSTATUS               Nt = 0;
  int32_t                St = 0;
  uint32_t               Size = 0u;
  uint64_t               Seq = g_vprjRefusedSeq;
  const char            *Hit;
  char                   Why[640];

  /* 1) 被拒的那一笔：提交入口按序完成它（不执行的作业），完成时先写结果环再上报，因此环里有一项。作业没有执行，
        状态段一笔都没有读，ReadOk 为 0；判定是失败（与驱动的 RKG_VID_JOB_FAIL 同数） */
  Why[0] = '\0';
  if (Seq == 0u) {
    snprintf (Why, sizeof (Why), "no full-length submission of this run was judged refused, so there is no user "
              "sequence to look up");
  } else {
    (void)VpkEncResult (A, A->hContext, Seq, &Res, &Nt, &St, &Size);
    if (Nt != 0) {
      snprintf (Why, sizeof (Why), "D3DKMTEscape returned %s (the code is public but needs hContext=0x%X)",
                VpkNtStr (Nt), (unsigned)A->hContext);
    } else if (St != 0) {
      snprintf (Why, sizeof (Why), "envelope status 0x%08lX for seq %llu, want 0: the refused job is completed in "
                "order and its result is written to the ring before the completion is reported",
                (unsigned long)(ULONG)St, (unsigned long long)Seq);
    } else if (Res.Size != (uint32_t)sizeof (Res)) {
      snprintf (Why, sizeof (Why), "the item says size %u, want %u", Res.Size, (unsigned)sizeof (Res));
    } else if (Res.Version != RKGPU_VIDEO_ENC_RESULT_VERSION) {
      snprintf (Why, sizeof (Why), "the item says version %u, want %u", Res.Version,
                (unsigned)RKGPU_VIDEO_ENC_RESULT_VERSION);
    } else if (Res.UserSeq != Seq) {
      snprintf (Why, sizeof (Why), "the item is for seq %llu, want %llu", (unsigned long long)Res.UserSeq,
                (unsigned long long)Seq);
    } else if (Res.Verdict != RKGPU_VID_ENC_RD_FAIL) {
      snprintf (Why, sizeof (Why), "the item says verdict %u, want %u (fail: the write table was refused)",
                Res.Verdict, (unsigned)RKGPU_VID_ENC_RD_FAIL);
    } else if (Res.ReadOk != 0u) {
      snprintf (Why, sizeof (Why), "the item says ReadOk %u: a refused job writes no register, so the state segment "
                "must not have been read", Res.ReadOk);
    }
  }
  Test ("enc_result_refused", (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Info ("enc_result_refused: seq %llu (fence %u): verdict %u (fail), ReadOk %u, status 0x%08X, stream bytes %u, "
          "slices %u; the job was refused by the write-table validation, so the state segment holds no reading",
          (unsigned long long)Seq, Res.Fence, Res.Verdict, Res.ReadOk, Res.Status, Res.BsBytes, Res.Slices);
  }

  /* 2) 环里没有的序号：本程序的序号从 1 起逐次加 1，这个号没有提交过 */
  (void)VpkEncResult (A, A->hContext, 0xFFFFFFFFFFFFFFF0ull, &Res, &Nt, &St, &Size);
  Why[0] = '\0';
  if (Nt != 0) {
    snprintf (Why, sizeof (Why), "D3DKMTEscape returned %s", VpkNtStr (Nt));
  } else if (St != (int32_t)VPK_NT_NOT_FOUND) {
    snprintf (Why, sizeof (Why), "envelope status 0x%08lX for seq 0xFFFFFFFFFFFFFFF0, want STATUS_NOT_FOUND (0x%08lX)",
              (unsigned long)(ULONG)St, (unsigned long)(ULONG)VPK_NT_NOT_FOUND);
  }
  Test ("enc_result_not_found", (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Hit = VpkLineFind (A, A->Step, "escape video_enc_result (0xe0a): seq ", " is not in the result ring", 0);
    Info ("enc_result_not_found: seq 0xFFFFFFFFFFFFFFF0 was never submitted by this process: envelope status 0x%08lX; the "
          "reason line is %s", (unsigned long)(ULONG)St,
          (Hit != NULL) ? "in this step" : "written once per device (not necessarily in this step)");
  }

  /* 3) 用户序号为 0（"不取结果"）：入参不合格 */
  (void)VpkEncResult (A, A->hContext, 0u, &Res, &Nt, &St, &Size);
  Why[0] = '\0';
  if (Nt != 0) {
    snprintf (Why, sizeof (Why), "D3DKMTEscape returned %s", VpkNtStr (Nt));
  } else if (St != (int32_t)VPK_NT_INVALID_PARAMETER) {
    snprintf (Why, sizeof (Why), "envelope status 0x%08lX for seq 0, want STATUS_INVALID_PARAMETER (0x%08lX)",
              (unsigned long)(ULONG)St, (unsigned long)(ULONG)VPK_NT_INVALID_PARAMETER);
  }
  Test ("enc_result_seq_zero", (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Hit = VpkLineFind (A, A->Step, "escape video_enc_result (0xe0a) refused: reason ", "user sequence 0", 0);
    Info ("enc_result_seq_zero: envelope status 0x%08lX; the reason line is %s", (unsigned long)(ULONG)St,
          (Hit != NULL) ? "in this step" : "written once per device (not necessarily in this step)");
  }

  /* 4) 没带 hContext：定位链的第一条拒绝 */
  (void)VpkEncResult (A, 0u, (Seq != 0u) ? Seq : 1u, &Res, &Nt, &St, &Size);
  Why[0] = '\0';
  if (Nt != 0) {
    snprintf (Why, sizeof (Why), "D3DKMTEscape returned %s", VpkNtStr (Nt));
  } else if (St != (int32_t)VPK_NT_INVALID_PARAMETER) {
    snprintf (Why, sizeof (Why), "envelope status 0x%08lX without hContext, want STATUS_INVALID_PARAMETER (0x%08lX)",
              (unsigned long)(ULONG)St, (unsigned long)(ULONG)VPK_NT_INVALID_PARAMETER);
  }
  Test ("enc_result_no_context", (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Hit = VpkLineFind (A, A->Step, "escape video_enc_result (0xe0a) refused: reason ", "no hContext", 0);
    Info ("enc_result_no_context: envelope status 0x%08lX; the reason line is %s", (unsigned long)(ULONG)St,
          (Hit != NULL) ? "in this step" : "written once per device (not necessarily in this step)");
  }
}

/* 一组 -reject：适配器 → 编码节点 → 设备与编码上下文 → 一块分配（映射、驻留、0xE02 核实）→ 每条规则一张表 →
   0xE0A 的四条路径。没有编码节点时整组 SKIP。 */
static void
VpRunReject (const char *LuidArg, DWORD TimeoutMs)
{
  VPK_APP            *A = &g_vprjApp;
  VPK_BLOCK          Blk;
  rkgpu_video_state  St;
  char               Why[640];
  int                K;
  int                BlockOk;

  memset (A, 0, sizeof (*A));
  memset (&Blk, 0, sizeof (Blk));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId());

  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("reject: the device side is not available: %s", Why);
    VprjSkipAll (Why);
    VpkAdapterClose (A);
    /* 单元 6 的段自己建 JPEG 四核的设备层：主组建不起来时它多半也建不起来，各名字一行 SKIP（原因取自它的
       INFO 行），组才完整 */
    VpjRunRejectU6 (LuidArg, TimeoutMs);
    return;
  }
  if (VpkVideoState (A, &St, NULL, NULL) != 0) {
    Info ("reject: Escape 0xE08 VIDEO_STATE (version %u) encode section: nodes %u, running %u, submit %u, ok %u, "
          "start %u, done %u, fail %u, timeout %u, reset %u, reject %u, fault %u, last 0x%08X", St.Version, St.Nodes,
          St.Running, St.EncSubmit, St.EncOk, St.EncStart, St.EncDone, St.EncFail, St.EncTimeout, St.EncReset,
          St.EncReject, St.EncFault, St.EncLast);
  } else {
    Info ("reject: Escape 0xE08 VIDEO_STATE is not readable; the reject counter cannot be compared");
  }

  /* 一块分配：建编码上下文之后映射到 4 GiB 以下、驻留、等分页栅栏、0xE02 核实第一页与护栏页。这一项只证明
     分配这一段可用；本组的每一项提交都被拒，编码核一笔寄存器都不写。 */
  BlockOk = VpkBlockCreate (A, VPK_PAGE_BYTES, (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS,
                            VPK_LABEL_BLOCK, &Blk, "probe block");
  Test ("kmt_block", BlockOk,
        "the 4 KiB block (with one guard page) could not be created, mapped below 4 GiB, made resident, verified "
        "page by page with 0xE02 PT_WALK, or locked (readings above)");
  if (BlockOk != 0) {
    Info ("kmt_block: va=0x%llX data size %llu, guard page at +%llu, both mapped in the GPU page table",
          (unsigned long long)Blk.Gpu, (unsigned long long)Blk.Bytes, (unsigned long long)Blk.GuardOffset);
  }

  Info ("reject: unit 3 has no \"range\" step (reference.md section 1.3), so reason 6 has no case here; a register "
        "above 0x458 is refused by the writable-segment rule");
  for (K = 0; K < (int)VPRJ_TOTAL; K++) {
    if (k_vprj[K].NeedResv != 0) {
      /* 取预留区之内的一个地址（起点加一页）；预留区为空或那个地址到了上限之下时，这一条无法成立。不提交：
         地址不在预留区里时这一张表会通过校验，编码核就真的被启动一次。 */
      uint64_t Va = A->ResvStart + ((A->ResvSize > (2u * VPK_PAGE_BYTES)) ? VPK_PAGE_BYTES : 0u);

      if ((A->ResvSize == 0u) || (Va >= VPK_TOP_ADDRESS) || (Va > 0xFFFFFFFFull)) {
        char NoResv[240];

        snprintf (NoResv, sizeof (NoResv), "this process has no usable kernel reservation (0xE02 PT_WALK reports "
                  "start 0x%llX, size 0x%llX), so no address can fall inside it and this rule cannot be reached",
                  (unsigned long long)A->ResvStart, (unsigned long long)A->ResvSize);
        Skip (k_vprj[K].Name, NoResv);
        continue;
      }
    }
    VprjRunCase (A, K);
  }

  VprjRunEncResult (A);

  VpkBlockDestroy (A, &Blk);
  VpkDown (A);
  VpkAdapterClose (A);
  /* 单元 6 的段：单元 3 各项与 0xE0A 的四条路径之后，VEPU121 的每条校验规则一张写表与 valid 一帧 */
  VpjRunRejectU6 (LuidArg, TimeoutMs);
}

/* ---- 段表、缓冲与判据 ------------------------------------------------------------------------------------------- */

/* 库的常量与共享头的常量逐项相同：单元号 3、格式号 0x100、条目上限 2048、提交私有数据 16400 字节、核心时钟
   594000 kHz（看门狗 0x038 按它算）。段表用的帧类型、profile 数与选 level 所按的帧率（编码配置）也锁住。任何一边
   改了取值，这里编不过。 */
_Static_assert(VENC_WTAB_UNIT_VEPU580 == RKG_VID_SUB_UNIT_VEPU580, "the library and the driver agree on unit 3");
_Static_assert(VENC_WTAB_FMT_H264E == RKG_VID_SUB_FMT_H264E, "the library and the driver agree on format 0x100");
_Static_assert(VENC_WTAB_MAX_ENTRIES == RKG_VID_SUB_MAX_ENTRIES_VEPU580, "2048 entries on both sides");
_Static_assert(sizeof(VENC_WTAB_PRIV) == RKG_VID_SUB_PRIV_SIZE_VEPU580, "a 16400-byte write table on both sides");
_Static_assert(VENC_WTAB_CORE_KHZ == RKG_VID_VENC_CORE_CLK_KHZ, "the library and the driver agree on the 594 MHz core clock");
_Static_assert(VPC_PLAN_IDR == VENC_H264_FRAME_IDR, "VPC_PLAN_IDR is VENC_H264_FRAME_IDR");
_Static_assert(VPC_PLAN_P == VENC_H264_FRAME_P, "VPC_PLAN_P is VENC_H264_FRAME_P");
_Static_assert(VPC_PLAN_I == VENC_H264_FRAME_I, "VPC_PLAN_I is VENC_H264_FRAME_I");
_Static_assert(VPC_PROFILE_BASELINE == VENC_H264_PROFILE_BASELINE, "profile 66 on both sides");
_Static_assert(VPC_PROFILE_MAIN == VENC_H264_PROFILE_MAIN, "profile 77 on both sides");
_Static_assert(VPC_PROFILE_HIGH == VENC_H264_PROFILE_HIGH, "profile 100 on both sides");
_Static_assert(VPC_LEVEL_FPS == VENC_H264_LEVEL_FPS, "the level is chosen for the same frame rate on both sides");

/* 一次提交的写表副本：按共享头的类型交出去（库的 VENC_WTAB_PRIV 与它逐字段相同，上面已锁住大小）。 */
static RKG_VID_SUB_PRIV_VEPU580 g_vphSp;

/* 参数集最多留的字节数：本库的 SPS 与 PPS 合计不到 40 字节，留一倍余量（-dump -c 的数组按这个长度写）。 */
#define VPH_PS_BUF 128u

/* 一段的七块缓冲在哪：Src 是 NV12 输入（亮度在前、色度在行距 × 对齐高处），Stream 是码流缓冲，Recn 是两份重建帧，
   Thumb 是两份缩略帧。StreamCap 是码流缓冲的容量。-dump 用固定的假地址，-h264e 用分配之后映射到的 GPU 地址。
   Written 是作业要写的五块分配（码流、两份重建帧、两份缩略帧，次序同 k_vphWrittenName），每帧完成之后核对它们的
   护栏页；-dump 没有分配，五项都是 NULL。 */
#define VPH_WRITTEN 5u

static const char *const k_vphWrittenName[VPH_WRITTEN] = { "stream", "recn 0", "recn 1", "thumb 0", "thumb 1" };

typedef struct {
  uint64_t         Src;
  uint8_t         *SrcCpu;
  uint64_t         Stream;
  uint8_t         *StreamCpu;
  uint64_t         Recn[2];
  uint64_t         Thumb[2];
  uint32_t         StreamCap;
  const VPK_BLOCK *Written[VPH_WRITTEN];
} VPH_PLACES;

/* 一段的七块 GPU 分配与它们的大小。大小按这一段里最大的那一帧算：edge 段的两种尺寸共用这一组。 */
typedef struct {
  VPK_BLOCK Src;
  VPK_BLOCK Stream;
  VPK_BLOCK Recn[2];
  VPK_BLOCK Thumb[2];
  uint64_t  SrcBytes;
  uint64_t  StreamBytes;
  uint64_t  RecnBytes;
  uint64_t  ThumbBytes;
} VPH_BLOCKS;

/* 一遍编码的读数：每帧在整段码流里的起点、这一帧的字节数、平均 QP、解码之后的三个 PSNR 与 MD5。 */
typedef struct {
  uint32_t FrameStart[VPC_SEG_MAX_FRAMES + 1u];
  uint32_t FrameBytes[VPC_SEG_MAX_FRAMES];
  double   AvgQp[VPC_SEG_MAX_FRAMES];
  double   PsnrY[VPC_SEG_MAX_FRAMES];
  double   PsnrU[VPC_SEG_MAX_FRAMES];
  double   PsnrV[VPC_SEG_MAX_FRAMES];
  char     Md5[VPC_SEG_MAX_FRAMES][33];
  size_t   StreamBytes;
} VPH_RUN;

/* 一段的库状态与这一段这一遍的码流。写表是 16 KB，与设备侧的状态一样放静态区，不放栈上。 */
typedef struct {
  VENC_WTAB_PRIV Priv;
  VENC_H264_PS   Ps;
  VENC_H264_SEQ  Seq;
  VENC_H264_OUT  Out;
  VPH_RUN        Run;
  uint8_t       *Stream;
  size_t         StreamCap;
  uint8_t        PsBytes[VPH_PS_BUF];   /* 本段 IDR 帧写在码流开头的参数集：P 帧的语法核对要接在它后面 */
  uint32_t       PsLen;
} VPH_STATE;

static VPK_APP   g_vphApp;
static VPH_STATE g_vphState;
static uint8_t  *g_vphPass1[VPC_SEG_MAX];      /* 第一遍每一段的整段码流，第二遍逐字节比 */
static size_t    g_vphPass1Bytes[VPC_SEG_MAX];
static uint32_t  g_vphPass1Frames[VPC_SEG_MAX][VPC_SEG_MAX_FRAMES];   /* 第一遍逐帧的字节数：两遍不同时定位 */

static uint64_t
VphAlignUp (uint64_t Value, uint64_t Align)
{
  return (Value + Align - 1u) / Align * Align;
}

/* 一段里每帧的布局。行距取宽按 16 向上对齐（库要求不小于宽、是 16 的倍数）。返回 1 = 每帧都算成。 */
static int
VphSegLayouts (const VPC_PLAN_SEGMENT *Seg, VENC_H264_LAYOUT *Layout, char *Why, size_t Cap)
{
  uint32_t I;

  for (I = 0u; I < Seg->FrameCount; I++) {
    VENC_H264_LAYOUT_ERROR Le;
    uint32_t               Stride = ((Seg->Frame[I].Width + 15u) & ~15u);

    if (venc_h264_layout (Seg->Frame[I].Width, Seg->Frame[I].Height, Seg->Profile, Stride, &Layout[I], &Le) !=
        VENC_H264_LAYOUT_OK) {
      snprintf (Why, Cap, "the library refused the layout of frame %u: %s = %u (%s)", I,
                (Le.Field != NULL) ? Le.Field : "?", Le.Value, venc_h264_layout_reason_name (Le.Code));
      return 0;
    }
  }
  return 1;
}

/* 这一段的七块缓冲各要多大：每帧布局的最大值。 */
static void
VphSegSizes (const VPC_PLAN_SEGMENT *Seg, const VENC_H264_LAYOUT *Layout, VPH_BLOCKS *B)
{
  uint32_t I;

  B->SrcBytes    = 0u;
  B->StreamBytes = 0u;
  B->RecnBytes   = 0u;
  B->ThumbBytes  = 0u;
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Layout[I].InputSize > B->SrcBytes) {
      B->SrcBytes = Layout[I].InputSize;
    }
    if (Layout[I].StreamMin > B->StreamBytes) {
      B->StreamBytes = Layout[I].StreamMin;
    }
    if (Layout[I].RecnSize > B->RecnBytes) {
      B->RecnBytes = Layout[I].RecnSize;
    }
    if (Layout[I].ThumbSize > B->ThumbBytes) {
      B->ThumbBytes = Layout[I].ThumbSize;
    }
  }
}

/* 一段的七块分配：建分配、映射到 4 GiB 以下、驻留、0xE02 核第一页与护栏页。任何一块失败时返回 0（已经建好的
   由 VphBlocksDown 拆掉）。 */
static int
VphBlocksUp (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, VPH_BLOCKS *B, char *Why, size_t Cap)
{
  UINT64 Min = (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS;
  char   What[96];
  UINT32 I;

  snprintf (What, sizeof (What), "%-14s source", Seg->Name);
  if (VpkBlockCreate (A, B->SrcBytes, Min, VPK_LABEL_BLOCK + 0u, &B->Src, What) == 0) {
    snprintf (Why, Cap, "%s: the %llu-byte NV12 input could not be mapped and made resident", Seg->Name,
              (unsigned long long)B->SrcBytes);
    return 0;
  }
  snprintf (What, sizeof (What), "%-14s stream", Seg->Name);
  if (VpkBlockCreate (A, B->StreamBytes, Min, VPK_LABEL_BLOCK + 1u, &B->Stream, What) == 0) {
    snprintf (Why, Cap, "%s: the %llu-byte stream buffer could not be mapped and made resident", Seg->Name,
              (unsigned long long)B->StreamBytes);
    return 0;
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s recn %u", Seg->Name, I);
    if (VpkBlockCreate (A, B->RecnBytes, Min, VPK_LABEL_BLOCK + 2u + I, &B->Recn[I], What) == 0) {
      snprintf (Why, Cap, "%s: reconstructed frame %u (%llu bytes) could not be mapped and made resident",
                Seg->Name, I, (unsigned long long)B->RecnBytes);
      return 0;
    }
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s thumb %u", Seg->Name, I);
    if (VpkBlockCreate (A, B->ThumbBytes, Min, VPK_LABEL_BLOCK + 4u + I, &B->Thumb[I], What) == 0) {
      snprintf (Why, Cap, "%s: thumbnail %u (%llu bytes) could not be mapped and made resident", Seg->Name, I,
                (unsigned long long)B->ThumbBytes);
      return 0;
    }
  }
  return 1;
}

/* 拆掉这一段的七块分配（没有建过的按空处理）。 */
static void
VphBlocksDown (VPK_APP *A, VPH_BLOCKS *B)
{
  UINT32 I;

  for (I = 0u; I < 2u; I++) {
    VpkBlockDestroy (A, &B->Thumb[I]);
    VpkBlockDestroy (A, &B->Recn[I]);
  }
  VpkBlockDestroy (A, &B->Stream);
  VpkBlockDestroy (A, &B->Src);
}

/* 一段的缓冲地址：分配建好之后取它们映射到的 GPU 地址与 CPU 映射。 */
static void
VphPlacesGpu (const VPH_BLOCKS *B, VPH_PLACES *P)
{
  memset (P, 0, sizeof (*P));
  P->Src        = B->Src.Gpu;
  P->SrcCpu     = (uint8_t *)B->Src.Cpu;
  P->Stream     = B->Stream.Gpu;
  P->StreamCpu  = (uint8_t *)B->Stream.Cpu;
  P->StreamCap  = (uint32_t)B->Stream.Bytes;
  P->Recn[0]    = B->Recn[0].Gpu;
  P->Recn[1]    = B->Recn[1].Gpu;
  P->Thumb[0]   = B->Thumb[0].Gpu;
  P->Thumb[1]   = B->Thumb[1].Gpu;
  P->Written[0] = &B->Stream;
  P->Written[1] = &B->Recn[0];
  P->Written[2] = &B->Recn[1];
  P->Written[3] = &B->Thumb[0];
  P->Written[4] = &B->Thumb[1];
}

/* 作业完成之后核对五块要写的分配的护栏页：仍全为 VPK_GUARD_BYTE 才说明作业没有写出分配之外。返回 1 = 五块都没有
   变；否则 Why 写块名、护栏页的 GPU 地址与第一个变了的字节的偏移与取值。 */
static int
VphGuardsCheck (const VPH_PLACES *P, const char *Name, char *Why, size_t Cap)
{
  uint32_t K;

  for (K = 0u; K < VPH_WRITTEN; K++) {
    const VPK_BLOCK *B = P->Written[K];
    size_t           Off = 0u;

    if ((B != NULL) && (VpkGuardIntact (B, &Off) == 0)) {
      snprintf (Why, Cap, "%s: the guard page of the %s block (va 0x%llX + %llu) changed at byte %llu to 0x%02X (filled "
                "with 0x%02X): the job wrote past the end of the %llu-byte allocation", Name, k_vphWrittenName[K],
                (unsigned long long)B->Gpu, (unsigned long long)B->GuardOffset, (unsigned long long)Off,
                (unsigned)((const uint8_t *)B->Cpu)[(size_t)B->GuardOffset + Off], (unsigned)VPK_GUARD_BYTE,
                (unsigned long long)B->Bytes);
      return 0;
    }
  }
  return 1;
}

/* 段尾追加一段码流；容量不够时按倍增重开。返回 1 = 写进去了。 */
static int
VphStreamAppend (VPH_STATE *S, const uint8_t *Data, size_t Bytes)
{
  size_t   Need = S->Run.StreamBytes + Bytes;
  size_t   Cap;
  uint8_t *P;

  if (Need > S->StreamCap) {
    Cap = (S->StreamCap != 0u) ? S->StreamCap : (size_t)0x10000u;
    while (Cap < Need) {
      Cap *= 2u;
    }
    P = (uint8_t *)realloc (S->Stream, Cap);
    if (P == NULL) {
      return 0;
    }
    S->Stream    = P;
    S->StreamCap = Cap;
  }
  memcpy (S->Stream + S->Run.StreamBytes, Data, Bytes);
  S->Run.StreamBytes = Need;
  return 1;
}

/*
 * 取本帧的结果环一项：按这一步提交时给的用户序号（VPK_STEP.Seq）取。环里的一项由 DPC 在判定之后、上报完成之前
 * 写好；上报完成与监视栅栏之间没有保证的先后，所以在 A->TimeoutMs 之内反复试。返回 1 = 取到（*FenceOut 是驱动
 * 记下的提交栅栏号，只为与日志对照）；失败时把原因写进 Why。
 */
static int
VphEncResultTake (VPK_APP *A, uint64_t Seq, rkgpu_video_enc_result *Res, uint32_t *FenceOut, char *Why, size_t Cap)
{
  rkgpu_video_enc_result Tmp;
  NTSTATUS               Nt;
  int32_t                St;
  uint32_t               Size;
  DWORD                  Deadline = GetTickCount () + A->TimeoutMs;

  for (;;) {
    Nt   = 0;
    St   = 0;
    Size = 0u;
    if (VpkEncResult (A, A->hContext, Seq, &Tmp, &Nt, &St, &Size) != 0) {
      *Res = Tmp;
      *FenceOut = Tmp.Fence;
      return 1;
    }
    if ((Nt != 0) || ((St != 0) && (St != (int32_t)VPK_NT_NOT_FOUND))) {
      snprintf (Why, Cap, "Escape 0xE0A for seq %llu returned nt=%s status 0x%08lX size %u while taking this frame's "
                "result", (unsigned long long)Seq, VpkNtStr (Nt), (unsigned long)(ULONG)St, Size);
      return 0;
    }
    if ((long)(Deadline - GetTickCount ()) <= 0) {
      break;
    }
    Sleep (VPK_POLL_MS);
  }
  snprintf (Why, Cap, "no result for seq %llu within %lu ms: the ring of context 0x%X has no item with this user "
            "sequence (status 0x%08lX)", (unsigned long long)Seq, (unsigned long)A->TimeoutMs, (unsigned)A->hContext,
            (unsigned long)(ULONG)St);
  return 0;
}

/*
 * 段表第 F 帧的库输入：配置取段表（去块全开、两个偏移 0：段表没有别的去块配置），七块地址取 P，序列状态取
 * S->Seq，预留区按调用方给的（设备上是本进程的，-dump 是固定的假值）。-h264e、-fault 与 -dump 共用这一份，
 * 三处交给库的输入因此相同。
 */
static void
VphEncFill (const VPC_PLAN_SEGMENT *Seg, const VPC_PLAN_FRAME *F, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout,
            VPH_STATE *S, uint64_t ResvStart, uint64_t ResvSize, VENC_H264_ENCODE *Enc)
{
  memset (Enc, 0, sizeof (*Enc));
  Enc->Width        = F->Width;
  Enc->Height       = F->Height;
  Enc->Profile      = Seg->Profile;
  Enc->FrameType    = F->FrameType;
  Enc->Qp           = F->Qp;
  Enc->DeblockIdc   = 0u;
  Enc->DeblockBeta  = 0;
  Enc->DeblockAlpha = 0;
  Enc->Seq          = S->Seq;
  Enc->SrcLuma      = (uint32_t)P->Src;
  Enc->SrcChroma    = (uint32_t)(P->Src + Layout->ChromaStart);
  Enc->SrcStride    = Layout->StrideY;
  Enc->Recn[0]      = (uint32_t)P->Recn[0];
  Enc->Recn[1]      = (uint32_t)P->Recn[1];
  Enc->Thumb[0]     = (uint32_t)P->Thumb[0];
  Enc->Thumb[1]     = (uint32_t)P->Thumb[1];
  Enc->Stream       = (uint32_t)P->Stream;
  Enc->StreamCpu    = P->StreamCpu;
  Enc->StreamCap    = P->StreamCap;
  Enc->ResvStart    = ResvStart;
  Enc->ResvSize     = ResvSize;
  Enc->Layout       = Layout;
  Enc->Ps           = &S->Ps;
  Enc->Priv         = &S->Priv;
}

/* 一帧的写表：填源图样 → 填库的输入 → 库出写表（IDR 帧另把参数集写进码流开头）→ 拷进 g_vphSp。返回 1 = 写表
   建成；失败时 Why 写库拒绝的字段。 */
static int
VphBuild (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout,
          VPH_STATE *S, char *Why, size_t Cap)
{
  const VPC_PLAN_FRAME *F = &Seg->Frame[Index];
  VENC_H264_ENCODE      Enc;
  VENC_H264_BUILD_ERROR BErr;
  uint32_t              Code;

  if (P->SrcCpu != NULL) {
    VpcFillFrame (Seg->Pattern, F->Width, F->Height, Index, P->SrcCpu, Layout->StrideY,
                  P->SrcCpu + (size_t)Layout->ChromaStart, Layout->StrideY);
  }
  VphEncFill (Seg, F, P, Layout, S, A->ResvStart, A->ResvSize, &Enc);
  Code = venc_h264_build (&Enc, &S->Out, &BErr);
  if (Code != VENC_H264_BUILD_OK) {
    snprintf (Why, Cap, "the library refused the write table of frame %u: %s = %u (%s, inner %u, register 0x%X)", Index,
              (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h264_build_reason_name (Code), BErr.Inner,
              BErr.Detail);
    return 0;
  }
  memcpy (&g_vphSp, &S->Priv, sizeof (g_vphSp));
  return 1;
}

/* 提交的一半：交出 Sp（这一帧的写表）并向 A 的下一个用户序号提交，到信号栅栏为止。完成一半（VphSubmitFinish）等
   栅栏、按这一步的用户序号取结果。两半之间可以先提交另一个上下文的作业。
   PerFrame 为 0 时不读提交前后的计数（两核组每帧不判计数，计数在每次运行前后各读一次）。 */
static void
VphSubmitStart (VPK_APP *A, const RKG_VID_SUB_PRIV_VEPU580 *Sp, int PerFrame, VPK_STEP *Step)
{
  VpkStepSubmit (A, Sp, 0u, PerFrame, Step);
}

/* 提交的完成一半：等监视栅栏 → 按用户序号取结果环的一项。Name 是这一步在 INFO 行里的名字，Want 是 VpkStep 等的
   日志片段（NULL = 不等；PerFrame 为 0 时不等）。返回 1 = 提交被受理、栅栏到点、取到了结果；*Res 与 *Fence 是
   那一项与驱动记下的提交栅栏号。 */
static int
VphSubmitFinish (VPK_APP *A, const char *Name, const char *Want, int PerFrame, VPK_STEP *Step,
                 rkgpu_video_enc_result *Res, uint32_t *Fence, char *Why, size_t Cap)
{
  VpkStepFinish (A, Name, Want, PerFrame, Step);
  if (Step->SubmitNt != 0) {
    snprintf (Why, Cap, "%s: D3DKMTSubmitCommand returned %s; the job must be accepted", Name,
              VpkNtStr (Step->SubmitNt));
    return 0;
  }
  if (Step->FenceOk == 0) {
    snprintf (Why, Cap, "%s: the completion fence %llu did not arrive within %lu ms (signal nt=%s): the job neither "
              "finished nor was aborted", Name, (unsigned long long)Step->FenceValue, (unsigned long)A->TimeoutMs,
              VpkNtStr (Step->SignalNt));
    return 0;
  }
  return VphEncResultTake (A, Step->Seq, Res, Fence, Why, Cap);
}

/* 交出 g_vphSp：两半依次调用（每帧都判计数与日志行），返回值与参数的含义见两半。 */
static int
VphSubmit (VPK_APP *A, const char *Name, const char *Want, rkgpu_video_enc_result *Res, uint32_t *Fence, char *Why,
           size_t Cap)
{
  VPK_STEP Step;

  VphSubmitStart (A, &g_vphSp, 1, &Step);
  return VphSubmitFinish (A, Name, Want, 1, &Step, Res, Fence, Why, Cap);
}

/*
 * 编一帧的开始一半：建写表（VphBuild）→ 提交并信号栅栏（VphSubmitStart）。完成一半（VphFrameFinish）等栅栏、
 * 取结果、由库按状态段的读数判定、接码流，Check 非 0 时还做语法核对。返回 1 = 提交完成；失败时 Why 写第一处不符。
 * PerFrame 为 0 时两半都不读计数、不等日志行（两核组每帧只判提交、栅栏、按用户序号取到的结果与库的判定）。
 * Sp 是这一帧的写表：A 与 B 各用自己的一份缓冲，提交返回之后系统是否已经拷走私有数据不影响下一帧的提交。
 */
static int
VphFrameStart (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout,
               VPH_STATE *S, int PerFrame, const RKG_VID_SUB_PRIV_VEPU580 *Sp, VPK_STEP *Step, char *Why, size_t Cap)
{
  if (VphBuild (A, Seg, Index, P, Layout, S, Why, Cap) == 0) {
    return 0;
  }
  VphSubmitStart (A, Sp, PerFrame, Step);
  return 1;
}

/* 编一帧的完成一半：见 VphFrameStart。帧名 <段名>-<帧号> 与开始一半分开拼，两处写法相同。 */
static int
VphFrameFinish (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH_PLACES *P, VPH_STATE *S, int Check,
                int PerFrame, VPK_STEP *Step, char *Why, size_t Cap)
{
  const VPC_PLAN_FRAME  *F = &Seg->Frame[Index];
  VENC_H264_FINISH_ERROR FErr;
  VENC_H264_STATUS       St;
  rkgpu_video_enc_result Res;
  uint32_t               Fence = 0u;
  uint32_t               Code;
  uint32_t               Total;
  char                   Name[96];

  snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, Index);
  if (VphSubmitFinish (A, Name, NULL, PerFrame, Step, &Res, &Fence, Why, Cap) == 0) {
    return 0;
  }
  if (VphGuardsCheck (P, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Res.ReadOk == 0u) {
    snprintf (Why, Cap, "frame %u (fence %u): the result says ReadOk 0, so the driver read no state register; the "
              "verdict %u with 0x02C = 0x%08X and 0x4000 = %u cannot be judged", Index, Fence, Res.Verdict, Res.Status,
              Res.BsBytes);
    return 0;
  }

  St.Status      = Res.Status;
  St.StreamBytes = Res.BsBytes;
  St.WritePtr    = Res.BsPtr;
  St.StreamCap   = P->StreamCap;
  Code = venc_h264_finish (&St, &S->Out, &S->Seq, &FErr);
  if (Code != VENC_H264_FINISH_OK) {
    snprintf (Why, Cap, "frame %u (fence %u): the library rejected the job: %s = 0x%X (%s, error bits 0x%X, limit %u; "
              "0x02C = 0x%08X, 0x4000 = %u, 0x402C = 0x%08X)", Index, Fence, (FErr.Field != NULL) ? FErr.Field : "?",
              FErr.Value, venc_h264_finish_reason_name (Code), FErr.Bits, FErr.Limit, Res.Status, Res.BsBytes,
              Res.BsPtr);
    return 0;
  }

  Total = S->Out.FrameBytes;
  if ((Total == 0u) || (Total > P->StreamCap) || (P->StreamCpu == NULL)) {
    snprintf (Why, Cap, "frame %u: the judged length %u byte(s) does not fit the %u-byte stream buffer", Index, Total,
              P->StreamCap);
    return 0;
  }
  S->Run.FrameStart[Index] = (uint32_t)S->Run.StreamBytes;
  if (VphStreamAppend (S, P->StreamCpu, Total) == 0) {
    snprintf (Why, Cap, "frame %u: out of memory for the segment stream (%llu byte(s) so far)", Index,
              (unsigned long long)S->Run.StreamBytes);
    return 0;
  }
  S->Run.FrameStart[Index + 1u] = (uint32_t)S->Run.StreamBytes;
  S->Run.FrameBytes[Index]      = Total;
  S->Run.AvgQp[Index] = VpcAverageQp (Res.QpSum, S->Ps.PicWidthInMbs * S->Ps.PicHeightInMbs);

  Info ("h264e %s frame %u: %ux%u %s qp %u, %u byte(s) (%u entry(ies), %u address(es)); fence %u, avg qp %.2f, "
        "0x02C 0x%08X", Seg->Name, Index, F->Width, F->Height, VpcPlanTypeName (F->FrameType), F->Qp,
        Total, S->Out.EntryCount, S->Out.AddressCount, Fence, S->Run.AvgQp[Index], Res.Status);

  if (Check != 0) {
    VPC_SYNTAX      Syn;
    VPC_SYNTAX_WANT Want;
    static uint8_t  Tmp[VPH_PS_BUF + VPC_MAX_HEADER_BYTES];
    size_t          Take = (size_t)Total - (size_t)S->Out.HeaderLen;
    int             Rc;

    /* P 帧的码流里没有参数集（硬件从缓冲开头写片数据），核对时把本段 IDR 写下的参数集接在它前面。 */
    if (F->FrameType == VPC_PLAN_IDR) {
      if (S->Out.HeaderLen > VPH_PS_BUF) {
        snprintf (Why, Cap, "frame %u: the %u-byte parameter sets do not fit the %u-byte save buffer", Index,
                  S->Out.HeaderLen, (unsigned)VPH_PS_BUF);
        return 0;
      }
      memcpy (S->PsBytes, P->StreamCpu, S->Out.HeaderLen);
      S->PsLen = S->Out.HeaderLen;
    }
    if (S->PsLen == 0u) {
      snprintf (Why, Cap, "frame %u: the segment has no parameter sets to check the slice against", Index);
      return 0;
    }
    if (Take > VPC_MAX_HEADER_BYTES) {
      Take = VPC_MAX_HEADER_BYTES;
    }
    memcpy (Tmp, S->PsBytes, S->PsLen);
    memcpy (Tmp + S->PsLen, P->StreamCpu + S->Out.HeaderLen, Take);
    VpcSyntaxExpect (Seg, Index, &Want);
    Rc = VpcCheckSyntax (Tmp, (size_t)S->PsLen + Take, &Want, &Syn);
    /* 段里有非 IDR 的帧内帧时写出本帧片头的读数：核硬件为 nal_unit_type 1 的 I 片写的片头（判定仍按 Rc）。 */
    if ((VpcPlanHasI (Seg->Frame, Seg->FrameCount) != 0) && (Syn.SliceCount != 0u)) {
      char IdrId[16];

      if (Syn.Slice.IdrPicFlag != 0u) {
        snprintf (IdrId, sizeof (IdrId), "%u", Syn.Slice.IdrPicId);
      } else {
        snprintf (IdrId, sizeof (IdrId), "absent");
      }
      Info ("h264e %s frame %u (%s): nal_unit_type %u, slice_type %u, frame_num %u, idr_pic_id %s, "
            "pic_order_cnt_lsb %u, dec_ref_pic_marking %s, slice qp %d, header %u bit(s), cabac_alignment_one_bit %s",
            Seg->Name, Index, VpcPlanTypeName (F->FrameType), (Syn.Slice.IdrPicFlag != 0u) ? 5u : 1u,
            Syn.Slice.SliceType, Syn.Slice.FrameNum, IdrId, Syn.Slice.PicOrderCntLsb,
            (Syn.Slice.IdrPicFlag != 0u) ? "idr" : "adaptive_ref_pic_marking_mode_flag",
            26 + Syn.Pps.PicInitQpMinus26 + Syn.Slice.SliceQpDelta, Syn.SliceHeaderBits,
            (Syn.CabacAlignOk != 0u) ? "ok" : "bad");
    }
    if (Rc != VPC_SYNTAX_OK) {
      if (Syn.ErrField != NULL) {
        snprintf (Why, Cap, "frame %u: the stream does not parse at %s (parser code %d, %u NAL(s))", Index,
                  Syn.ErrField, Syn.Err, Syn.NalCount);
      } else {
        snprintf (Why, Cap, "frame %u: %u field(s) of the stream differ from the configuration, first %s want %lld "
                  "got %lld", Index, Syn.DiffCount, Syn.Diff[0].Field, (long long)Syn.Diff[0].Want,
                  (long long)Syn.Diff[0].Got);
      }
      return 0;
    }
  }
  return 1;
}

/*
 * 编一帧：开始一半与完成一半依次调用（每帧都判计数与日志行），写表用 g_vphSp。返回 1 = 通过；失败时 Why 写第一处
 * 不符。
 */
static int
VphFrame (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout,
          VPH_STATE *S, int Check, char *Why, size_t Cap)
{
  VPK_STEP Step;

  if (VphFrameStart (A, Seg, Index, P, Layout, S, 1, &g_vphSp, &Step, Why, Cap) == 0) {
    return 0;
  }
  return VphFrameFinish (A, Seg, Index, P, S, Check, 1, &Step, Why, Cap);
}

/* 一段编一遍：序列状态从头开始，逐帧调 VphFrame。返回 1 = 每帧都通过。 */
static int
VphSegmentRun (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout, VPH_STATE *S,
               int Check, char *Why, size_t Cap)
{
  uint32_t I;

  memset (&S->Seq, 0, sizeof (S->Seq));
  memset (&S->Run, 0, sizeof (S->Run));
  S->PsLen = 0u;
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (VphFrame (A, Seg, I, P, &Layout[I], S, Check, Why, Cap) == 0) {
      return 0;
    }
  }
  return 1;
}

/*
 * 一段编一遍并交出整段码流：建这一段的七块缓冲 → 编 → 拆缓冲。*Stream 由调用方 free。
 * 返回 1 = 通过（提交、栅栏、结果、库的判定，Check 非 0 时还有逐帧语法核对）。
 */
static int
VphEncodeOnce (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, VENC_H264_LAYOUT *Layout, int Check, VPH_STATE *S,
               uint8_t **Stream, size_t *Bytes, char *Why, size_t Cap)
{
  VPH_BLOCKS Blk;
  VPH_PLACES P;
  int        Ok;

  *Stream = NULL;
  *Bytes  = 0u;
  if (VphSegLayouts (Seg, Layout, Why, Cap) == 0) {
    return 0;
  }
  memset (&Blk, 0, sizeof (Blk));
  VphSegSizes (Seg, Layout, &Blk);
  if (VphBlocksUp (A, Seg, &Blk, Why, Cap) == 0) {
    VphBlocksDown (A, &Blk);
    return 0;
  }
  VphPlacesGpu (&Blk, &P);
  Ok = VphSegmentRun (A, Seg, &P, Layout, S, Check, Why, Cap);
  VphBlocksDown (A, &Blk);
  if (Ok == 0) {
    return 0;
  }
  *Stream = S->Stream;
  *Bytes  = S->Run.StreamBytes;
  S->Stream    = NULL;
  S->StreamCap = 0u;
  return 1;
}

/* 一帧的 PSNR：亮度按 W × H，色度拆成两个半分辨率平面各算一次（解码结果与源图样都是 Cb、Cr 交织的半分辨率行）。 */
static int
VphFramePsnr (uint32_t Pattern, uint32_t Frame, uint32_t W, uint32_t H, const VPMF_FRAME *Got, VPH_RUN *Run,
              uint32_t Index, char *Why, size_t Cap)
{
  size_t   YBytes = (size_t)W * (size_t)H;
  size_t   CBytes = (size_t)W * (size_t)(H / 2u);
  size_t   SBytes = (size_t)(W / 2u) * (size_t)(H / 2u);
  uint8_t *RefY   = (uint8_t *)malloc ((YBytes != 0u) ? YBytes : 1u);
  uint8_t *RefC   = (uint8_t *)malloc ((CBytes != 0u) ? CBytes : 1u);
  uint8_t *RefU   = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *RefV   = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *GotU   = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *GotV   = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  size_t   I;
  int      Ok = 1;

  if ((RefY == NULL) || (RefC == NULL) || (RefU == NULL) || (RefV == NULL) || (GotU == NULL) || (GotV == NULL)) {
    snprintf (Why, Cap, "frame %u: out of memory for the PSNR buffers", Index);
    Ok = 0;
    goto Done;
  }
  VpcFillFrame (Pattern, W, H, Frame, RefY, W, RefC, W);
  for (I = 0u; I < SBytes; I++) {
    RefU[I] = RefC[2u * I];
    RefV[I] = RefC[2u * I + 1u];
    GotU[I] = Got->Chroma[2u * I];
    GotV[I] = Got->Chroma[2u * I + 1u];
  }
  Run->PsnrY[Index] = VpcPsnr (RefY, W, Got->Luma, W, W, H);
  Run->PsnrU[Index] = VpcPsnr (RefU, W / 2u, GotU, W / 2u, W / 2u, H / 2u);
  Run->PsnrV[Index] = VpcPsnr (RefV, W / 2u, GotV, W / 2u, W / 2u, H / 2u);
  memcpy (Run->Md5[Index], Got->Md5Hex, sizeof (Run->Md5[Index]));

Done:
  free (RefY);
  free (RefC);
  free (RefU);
  free (RefV);
  free (GotU);
  free (GotV);
  return Ok;
}

/*
 * 帧间预测的一项 TEST：<Prefix><段名>-inter，每个 P 帧的字节数 × 10 不超过 IDR（VpcInterOk）。两种编码的图样 B
 * 段共用（H.264 的前缀是 "h264e-"，HEVC 是 "h265e_"）。
 */
static void
VphInterJudge (const char *Prefix, const VPC_PLAN_SEGMENT *Seg, const uint32_t *FrameBytes)
{
  char     Name[96];
  char     Why[384];
  uint32_t Frame = 0u;
  uint32_t PBytes = 0u;
  uint32_t IdrBytes = 0u;

  snprintf (Name, sizeof (Name), "%s%s-inter", Prefix, Seg->Name);
  Why[0] = '\0';
  if (VpcInterOk (Seg->Frame, FrameBytes, Seg->FrameCount, &Frame, &PBytes, &IdrBytes) == 0) {
    VpcInterText (Why, sizeof (Why), Frame, PBytes, IdrBytes);
    Test (Name, 0, Why);
    return;
  }
  Test (Name, 1, "");
}

/* 两遍不同时的 TEST 原因：按两遍逐帧的字节数找第一处不同（VpcPassDiff），写进 Why。 */
static void
VphPassDiffWhy (const uint8_t *First, size_t FirstBytes, const uint32_t *FirstFrames, const uint8_t *Second,
                size_t SecondBytes, const uint32_t *SecondFrames, uint32_t Count, char *Why, size_t Cap)
{
  VPC_PASS_DIFF D;

  (void)VpcPassDiff (First, FirstBytes, FirstFrames, Second, SecondBytes, SecondFrames, Count, &D);
  VpcPassDiffText (Why, Cap, SecondBytes, FirstBytes, &D);
}

/*
 * 一段的判据：用系统的 MF H.264 解码器（软件模式）解整段，帧数相等、逐帧三个平面的 PSNR 不低于下限、打印每帧的
 * MD5；再核 0x400C 换算的平均 QP；main_352x288 另核第 30 帧与第 2 帧的 PSNR-Y 之差。每一项一个 TEST。
 *
 * 换尺寸的段（edge）按尺寸切几段各解一次：后一种尺寸的第一帧自带 SPS、PPS 与 IDR，本身就是一段完整的码流。
 */
static void
VphJudgeSegment (const VPC_PLAN_SEGMENT *Seg, VPH_RUN *Run, const uint8_t *Stream)
{
  char     Name[96];
  char     Why[640];
  uint32_t I;
  uint32_t Piece;
  int      DecodeOk = 1;
  int      QpOk = 1;
  int      NoDecoder = 0;

  Why[0] = '\0';
  Piece  = 0u;
  while ((Piece < Seg->FrameCount) && (DecodeOk != 0)) {
    uint32_t     End = VpcPieceEnd (Seg->Frame, Seg->FrameCount, Piece);
    VPMF_DEC     D;
    VPMF_SEGMENT Got;
    const char  *Why2 = NULL;
    HRESULT      hr;

    memset (&Got, 0, sizeof (Got));
    NoDecoder = 0;
    hr = VpmfOpen (&D, 0, NULL, NULL, &Why2, &NoDecoder);
    if (FAILED (hr)) {
      if (NoDecoder != 0) {
        NoDecoder = 1;
      } else {
        snprintf (Why, sizeof (Why), "the decoder could not be opened for frames %u..%u: %s (hr=0x%08lX)", Piece,
                  End - 1u, (Why2 != NULL) ? Why2 : "-", (unsigned long)hr);
      }
      DecodeOk = 0;
      break;
    }
    hr = VpmfDecode (&D, Stream + Run->FrameStart[Piece], (size_t)Run->FrameStart[End] - Run->FrameStart[Piece],
                     Seg->Frame[Piece].Width, Seg->Frame[Piece].Height, &Got, &Why2);
    VpmfClose (&D);
    if (FAILED (hr)) {
      snprintf (Why, sizeof (Why), "the decoder failed on frames %u..%u: %s (hr=0x%08lX)", Piece, End - 1u,
                (Why2 != NULL) ? Why2 : "-", (unsigned long)hr);
      VpmfFreeSegment (&Got);
      DecodeOk = 0;
      break;
    }
    if (Got.Count != (End - Piece)) {
      snprintf (Why, sizeof (Why), "the decoder produced %u of %u frame(s) for frames %u..%u", Got.Count, End - Piece,
                Piece, End - 1u);
      DecodeOk = 0;
    }
    /* 这一拍解出的第 I - Piece 帧是段内的第 I 帧 */
    for (I = Piece; (I < End) && ((I - Piece) < Got.Count) && (DecodeOk != 0); I++) {
      double Floor = VpcPsnrFloor (Seg->Pattern, Seg->Frame[I].Qp);

      if (VphFramePsnr (Seg->Pattern, I, Seg->Frame[I].Width, Seg->Frame[I].Height, &Got.Frame[I - Piece], Run, I,
                        Why, sizeof (Why)) == 0) {
        DecodeOk = 0;
        break;
      }
      Info ("h264e %s frame %u: psnr y %.2f u %.2f v %.2f dB (floor %.2f), md5 %s", Seg->Name, I, Run->PsnrY[I],
            Run->PsnrU[I], Run->PsnrV[I], Floor, Run->Md5[I]);
      if ((Run->PsnrY[I] < Floor) || (Run->PsnrU[I] < Floor) || (Run->PsnrV[I] < Floor)) {
        snprintf (Why, sizeof (Why), "frame %u: psnr y %.2f u %.2f v %.2f dB is below the %.2f dB floor of qp %u",
                  I, Run->PsnrY[I], Run->PsnrU[I], Run->PsnrV[I], Floor, Seg->Frame[I].Qp);
        DecodeOk = 0;
      }
    }
    VpmfFreeSegment (&Got);
    Piece = End;
  }

  snprintf (Name, sizeof (Name), "h264e-%s-decode", Seg->Name);
  if (NoDecoder != 0) {
    Skip (Name, "the system has no Media Foundation H.264 decoder (CoCreateInstance failed), so the stream of this "
          "segment cannot be decoded here");
  } else {
    Test (Name, DecodeOk, Why);
  }

  /* 0x400C 换算的平均 QP：固定 QP、不开 AQ 时每个宏块的 QP 都是设定值，QP 和除以宏块数应当等于它；
     容差只吸收这份换算的取整，来由见 VPC_AVG_QP_TOL。 */
  Why[0] = '\0';
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (fabs (Run->AvgQp[I] - (double)Seg->Frame[I].Qp) > VPC_AVG_QP_TOL) {
      snprintf (Why, sizeof (Why), "frame %u: 0x400C gives an average qp of %.2f, want %u", I, Run->AvgQp[I],
                Seg->Frame[I].Qp);
      QpOk = 0;
      break;
    }
  }
  snprintf (Name, sizeof (Name), "h264e-%s-qp", Seg->Name);
  Test (Name, QpOk, Why);

  /* main_352x288：第 30 帧与第 2 帧的 PSNR-Y 之差不超过 1.5 dB（P 帧逐帧下降说明重建漂移）。 */
  if (strcmp (Seg->Name, "main_352x288") == 0) {
    double Drift;

    Why[0] = '\0';
    if (NoDecoder != 0) {
      Skip ("h264e-main_352x288-drift", "the system has no Media Foundation H.264 decoder, so the PSNR of frame 30 and "
            "frame 2 is not available");
    } else if ((Seg->FrameCount < 30u) || (DecodeOk == 0)) {
      snprintf (Why, sizeof (Why), "frame 30 and frame 2 have no PSNR (the segment was not decoded, see the decode item "
                "above)");
      Test ("h264e-main_352x288-drift", 0, Why);
    } else {
      Drift = fabs (Run->PsnrY[29] - Run->PsnrY[1]);
      Info ("h264e main_352x288: psnr y frame 30 %.2f dB, frame 2 %.2f dB, difference %.2f dB", Run->PsnrY[29],
            Run->PsnrY[1], Drift);
      Test ("h264e-main_352x288-drift", (Drift <= VPC_PSNR_DRIFT_MAX) ? 1 : 0,
            "the PSNR-Y of frame 30 and frame 2 differ by more than 1.5 dB (the reconstruction drifts along the P "
            "frames)");
    }
  }

  /* 图样 B 的段（main_352x288、high_1280x720）：帧间预测要找到逐帧 4 像素的平移，P 帧远小于 IDR */
  if (Seg->Pattern == VPC_PATTERN_B) {
    VphInterJudge ("h264e-", Seg, Run->FrameBytes);
  }
}

/* -save：写一段的 .264、源图样的 .yuv（NV12、紧凑行距）与逐帧的 MD5 文本。返回 1 = 三份都写成功。 */
static int
VphSaveSegment (const VPC_PLAN_SEGMENT *Seg, const VPH_RUN *Run, const uint8_t *Stream, size_t Bytes, const char *Dir,
                char *Why, size_t Cap)
{
  char     Path[512];
  FILE    *F;
  uint32_t I;
  int      Ok = 1;

  snprintf (Path, sizeof (Path), "%s\\%s.264", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  Ok = (fwrite (Stream, 1u, Bytes, F) == Bytes) ? 1 : 0;
  fclose (F);
  if (Ok == 0) {
    snprintf (Why, Cap, "cannot write the %llu-byte stream to %s", (unsigned long long)Bytes, Path);
    return 0;
  }

  snprintf (Path, sizeof (Path), "%s\\%s.yuv", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  for (I = 0u; (I < Seg->FrameCount) && (Ok != 0); I++) {
    uint32_t W = Seg->Frame[I].Width;
    uint32_t H = Seg->Frame[I].Height;
    uint8_t *Y = (uint8_t *)malloc ((size_t)W * (size_t)H);
    uint8_t *C = (uint8_t *)malloc ((size_t)W * (size_t)(H / 2u));

    if ((Y == NULL) || (C == NULL)) {
      snprintf (Why, Cap, "frame %u: out of memory for the source frame", I);
      Ok = 0;
    } else {
      VpcFillFrame (Seg->Pattern, W, H, I, Y, W, C, W);
      if ((fwrite (Y, 1u, (size_t)W * (size_t)H, F) != (size_t)W * (size_t)H) ||
          (fwrite (C, 1u, (size_t)W * (size_t)(H / 2u), F) != (size_t)W * (size_t)(H / 2u))) {
        snprintf (Why, Cap, "frame %u: cannot write the source frame to %s", I, Path);
        Ok = 0;
      }
    }
    free (Y);
    free (C);
  }
  fclose (F);
  if (Ok == 0) {
    return 0;
  }

  snprintf (Path, sizeof (Path), "%s\\%s.md5", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  for (I = 0u; (I < Seg->FrameCount) && (Ok != 0); I++) {
    VPC_READING R;
    char        Line[256];
    size_t      Len;

    R.Bytes = Run->FrameBytes[I];
    R.AvgQp = Run->AvgQp[I];
    R.PsnrY = Run->PsnrY[I];
    R.PsnrU = Run->PsnrU[I];
    R.PsnrV = Run->PsnrV[I];
    memcpy (R.Md5, Run->Md5[I], sizeof (R.Md5));
    /* 这一帧在板上没有解码（没有 MF 的 H.264 解码器、或解码在这一帧之前停下）：与 HEVC 的记录同一写法，
       -verify 读到时按源图样算 PSNR、与下限比 */
    if (R.Md5[0] == '\0') {
      VpcRecordNoDecode (&R);
    }
    Len = VpcRecordFormat (Line, sizeof (Line), I, &Seg->Frame[I], &R);
    if ((Len == 0u) || (fwrite (Line, 1u, Len, F) != Len)) {
      snprintf (Why, Cap, "frame %u: cannot write the record to %s", I, Path);
      Ok = 0;
    }
  }
  fclose (F);
  if (Ok == 0) {
    return 0;
  }
  Info ("save: %s\\%s.264, %s\\%s.yuv, %s\\%s.md5 (%llu byte(s) of stream, %u frame(s))", Dir, Seg->Name, Dir,
        Seg->Name, Dir, Seg->Name, (unsigned long long)Bytes, Seg->FrameCount);
  return 1;
}

/* 一整组 -h264e：适配器 → 编码节点 → 设备与上下文 → 七段各编一遍（语法核对、MF 软件解码比 PSNR、平均 QP、
   -save）→ 按左旋一段的次序再编一遍，与第一遍逐字节比（确定性）。没有编码节点时整组 SKIP 并写原因。 */
static void
VpRunH264e (const char *LuidArg, DWORD TimeoutMs, const char *SaveDir)
{
  VPK_APP           *A = &g_vphApp;
  VPC_PLAN_SEGMENT   Segs[VPC_SEG_MAX];
  VENC_H264_LAYOUT   Layout[VPC_SEG_MAX_FRAMES];
  char               Why[640];
  uint32_t           Count;
  uint32_t           S;
  uint32_t           K;

  memset (A, 0, sizeof (*A));
  memset (g_vphPass1, 0, sizeof (g_vphPass1));
  memset (g_vphPass1Bytes, 0, sizeof (g_vphPass1Bytes));
  free (g_vphState.Stream);
  memset (&g_vphState, 0, sizeof (g_vphState));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test ("h264e", 0, "the segment plan could not be built");
    return;
  }
  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("h264e: the device side is not available: %s", Why);
    for (S = 0u; S < Count; S++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "h264e-%s", Segs[S].Name);
      Skip (Name, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-decode", Segs[S].Name);
      Skip (Name, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-qp", Segs[S].Name);
      Skip (Name, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-determinism", Segs[S].Name);
      Skip (Name, Why);
      if (Segs[S].Pattern == VPC_PATTERN_B) {
        snprintf (Name, sizeof (Name), "h264e-%s-inter", Segs[S].Name);
        Skip (Name, Why);
      }
    }
    Skip ("h264e-main_352x288-drift", Why);
    VpkAdapterClose (A);
    return;
  }

  /* 第一遍：按段次序编，判据与 -save 都在这一遍 */
  for (S = 0u; S < Count; S++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[S];
    uint8_t                *Stream = NULL;
    size_t                  Bytes = 0u;
    char                    Name[96];

    snprintf (Name, sizeof (Name), "h264e-%s", Seg->Name);
    if (VphEncodeOnce (A, Seg, Layout, 1, &g_vphState, &Stream, &Bytes, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-decode", Seg->Name);
      Skip (Name, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-qp", Seg->Name);
      Skip (Name, Why);
      snprintf (Name, sizeof (Name), "h264e-%s-determinism", Seg->Name);
      Skip (Name, Why);
      if (Seg->Pattern == VPC_PATTERN_B) {
        snprintf (Name, sizeof (Name), "h264e-%s-inter", Seg->Name);
        Skip (Name, Why);
      }
      g_vphPass1Bytes[S] = 0u;
      continue;
    }
    Test (Name, 1, "");
    VphJudgeSegment (Seg, &g_vphState.Run, Stream);
    if (SaveDir != NULL) {
      if (VphSaveSegment (Seg, &g_vphState.Run, Stream, Bytes, SaveDir, Why, sizeof (Why)) == 0) {
        snprintf (Name, sizeof (Name), "h264e-%s-save", Seg->Name);
        Test (Name, 0, Why);
      }
    }
    g_vphPass1[S]      = Stream;
    g_vphPass1Bytes[S] = Bytes;
    memcpy (g_vphPass1Frames[S], g_vphState.Run.FrameBytes, sizeof (g_vphPass1Frames[S]));
  }

  /* 第二遍：左旋一段的次序再编一遍，使每一段的两次编码之间都隔着别的段（不残留上一个作业的寄存器）。 */
  for (K = 1u; K <= Count; K++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[K % Count];
    uint8_t                *Stream = NULL;
    size_t                  Bytes = 0u;
    char                    Name[96];
    uint32_t                Index = K % Count;

    snprintf (Name, sizeof (Name), "h264e-%s-determinism", Seg->Name);
    if (g_vphPass1[Index] == NULL) {
      Skip (Name, "the first pass of this segment did not produce a stream");
      continue;
    }
    if (VphEncodeOnce (A, Seg, Layout, 0, &g_vphState, &Stream, &Bytes, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      continue;
    }
    if ((Bytes != g_vphPass1Bytes[Index]) ||
        (memcmp (Stream, g_vphPass1[Index], Bytes) != 0)) {
      VphPassDiffWhy (g_vphPass1[Index], g_vphPass1Bytes[Index], g_vphPass1Frames[Index], Stream, Bytes,
                      g_vphState.Run.FrameBytes, Seg->FrameCount, Why, sizeof (Why));
      Test (Name, 0, Why);
    } else {
      Info ("h264e %s: the two passes are byte for byte the same (%llu byte(s), a different segment encoded in "
            "between)", Seg->Name, (unsigned long long)Bytes);
      Test (Name, 1, "");
    }
    free (Stream);
  }

  for (S = 0u; S < Count; S++) {
    free (g_vphPass1[S]);
    g_vphPass1[S] = NULL;
  }
  free (g_vphState.Stream);
  g_vphState.Stream    = NULL;
  g_vphState.StreamCap = 0u;
  VpkDown (A);
  VpkAdapterClose (A);
}

/* ---- -fault：页错误与看门狗 --------------------------------------------------------------------------------------- */

/*
 * 提交侧检查的拒绝行（原因码 12，RKG_VID_REJ_IOVA_MAP，driverideo_wtab.h）：写表里的地址寄存器指到本进程页表里没有
 * 映射的地址时，驱动在提交入口就拒绝，这一笔不执行、按失败上报，行原文形如
 *   "W vdec: submit 3 refused: pid 0000000000000EBC ctx … entry 4 reg 0x134 iova 0x300000 has no mapping in the
 *    process's … page table (…)"
 * 单元没有读到那一页，页错误中断行与编码核复位都不会有——这与页错误是同一件事的两种受理方式（受理点从单元挪到提交
 * 入口），不是失败。Addr 是写表里要指的那个 32 位地址；十六进制大小写两种写法都认（内核用 %x）。
 */
static int
VphRefusedLine (const char *Line, uint32_t Addr)
{
  char Needle[40];

  if (Line == NULL) {
    return 0;
  }
  if ((strstr (Line, "refused: ") == NULL) || (strstr (Line, "has no mapping in the process's") == NULL)) {
    return 0;
  }
  snprintf (Needle, sizeof (Needle), "iova 0x%x", Addr);
  if (strstr (Line, Needle) != NULL) {
    return 1;
  }
  snprintf (Needle, sizeof (Needle), "iova 0x%X", Addr);
  return (strstr (Line, Needle) != NULL) ? 1 : 0;
}

/*
 * 两项故意失败的作业，判据是"照预期失败、编码核复位、进程正常"：
 *
 *   fault_badaddr    把写表里四个码流地址（上界、下界、读起点、写起点）都写成一段 0xE02 核实没有映射的地址：
 *                    编码核写码流的第一笔就落到没有映射的页上，期望驱动写一行页错误、把该组的 INT_MASK 写 0、
 *                    作业由硬件看门狗或软件超时结束，随后由复位工作项复位编码核（等它的 done 一行）。
 *   fault_hwtimeout  把 0x038 写 1：看门狗的时限是 1 个计数单位（约 0.4 µs），编码核几乎立刻到期，期望
 *                    0x02C 的 bit8 置起、作业按超时结束、驱动写这一帧的失败行，随后复位。复位有两条路，都算通过：
 *                    驱动在 DPC 里同步软复位（成功时不排复位工作项，没有复位行），或排复位工作项并写 done 一行；
 *                    哪一条由 VpcFailRstVerdict 在下一帧编完之后判（复位计数与复位行，见 vencprobe_core.h）。
 *
 * 每项之后重建设备与编码上下文（系统把出错的设备置为出错之后，同一设备上的提交会被拒绝），再按 -h264e 的同一条
 * 路编一帧 176x144 Baseline 并判通过：重建与复位之后编码核还能编。
 */

/* 0x02C 的看门狗位（bit8）。 */
#define VPH_IRQ_WATCHDOG (VENC_580_IRQ_WATCHDOG_MASK << VENC_580_IRQ_WATCHDOG_SHIFT)

/* 一组 -fault 的设备侧状态：与 -h264e 的分开，两组同时给出时互不干扰。 */
static VPK_APP g_vphFaultApp;

/* 在 [下界, 0xFFE00000 - Need) 里从最上面往下找一段 0xE02 核实没有映射的地址：写表把它填进码流地址，作业访问这一页
   就出页错误。下界是分配映射的起点（有预留区时从预留区之后起）；Need 是码流缓冲的容量，四个地址里最大的一个是
   "起点加容量减一"，起点要留出这么多。返回 1 = 找到。 */
static int
VphFindUnmapped (VPK_APP *A, uint64_t Need, uint64_t *Bad)
{
  uint64_t Min = (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS;
  uint64_t Limit;
  uint64_t Cand;
  uint32_t Try;

  *Bad = 0u;
  if ((Min >= VPK_TOP_ADDRESS) || (Need >= VPK_TOP_ADDRESS)) {
    Info ("fault: the mapping range starts at 0x%llX and the stream buffer is %llu byte(s): there is no room for an "
          "unmapped address below 0x%llX", (unsigned long long)Min, (unsigned long long)Need,
          (unsigned long long)VPK_TOP_ADDRESS);
    return 0;
  }
  Limit = (VPK_TOP_ADDRESS - Need) & ~((uint64_t)0x200000u - 1u);
  for (Cand = Limit, Try = 0u; (Try < 64u) && (Cand >= Min); Try++, Cand -= 0x200000ull) {
    rkgpu_pt_walk_out Walk;

    if (VpkPtWalk (A, Cand, &Walk) == 0) {
      return 0;
    }
    if ((Walk.flags & RKGPU_PT_WALK_F_MAPPED) == 0u) {
      *Bad = Cand;
      Info ("fault: bad address 0x%llX is in the mapping range [0x%llX, 0x%llX) and has no mapping (0xE02 PT_WALK "
            "flags 0x%08X, levels %u)", (unsigned long long)Cand, (unsigned long long)Min,
            (unsigned long long)VPK_TOP_ADDRESS, (unsigned)Walk.flags, (unsigned)Walk.levels);
      return 1;
    }
    if (Cand < 0x200000ull) {
      break;
    }
  }
  Info ("fault: every 2 MiB slot in [0x%llX, 0x%llX) is mapped; no address can be used to make a page fault",
        (unsigned long long)Min, (unsigned long long)VPK_TOP_ADDRESS);
  return 0;
}

/* 拆掉设备与编码上下文，再建一份新的：页错误或超时上报之后系统把出事的设备置为出错（之后的提交回
   STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE），换掉的是这个设备；编码核本身由驱动在故障之后复位，不随重建动作。
   调用前旧的分配必须已经拆掉。返回 1 = 新设备、编码上下文、命令缓冲与监视栅栏都建好。 */
static int
VphDeviceRebuild (VPK_APP *A, const char *Tag)
{
  VpkDown (A);
  if (VpkDeviceCreate (A) != 0) {
    Info ("%s: D3DKMTCreateDevice failed on the adapter, so the device cannot be rebuilt", Tag);
    return 0;
  }
  if (VpkContextCreate (A) != 0) {
    Info ("%s: the encode context could not be created on the new device", Tag);
    return 0;
  }
  if (VpkCmdSetup (A) == 0) {
    Info ("%s: the command buffer could not be created on the new device", Tag);
    return 0;
  }
  if (VpkFenceInit (A) == 0) {
    Info ("%s: the completion fence could not be created on the new device", Tag);
    return 0;
  }
  Info ("%s: the device, the encode context and the completion fence are new (the encoder itself is reset by the "
        "driver after the fault, not by the rebuild)", Tag);
  return 1;
}

/* 把写表里某个偏移的那一条写成 Value（表的条目按偏移升序、每个偏移一条）。返回 1 = 找到并写入。 */
static int
VphEntrySet (RKG_VID_SUB_PRIV_VEPU580 *Sp, uint16_t Reg, uint32_t Value)
{
  uint16_t I;

  for (I = 0u; I < Sp->Count; I++) {
    if (Sp->Entry[I].Reg == Reg) {
      Sp->Entry[I].Value = Value;
      return 1;
    }
  }
  return 0;
}

/* 把写表里四个码流地址（`0x2B0` 上界、`0x2B4` 下界、`0x2B8` 读起点、`0x2BC` 写起点）改到一段没有映射的地址 Bad，上界
   按"起点加容量减一"跟着改：地址寄存器上界留在分配里时硬件不会越界写，页错误就出不来。返回 1 = 四条都改了；否则
   Why 写缺哪一条寄存器。-fault 的 fault_badaddr 与两核故障组的坏帧共用这一份。 */
static int
VphFaultStreamAddrs (RKG_VID_SUB_PRIV_VEPU580 *Sp, const VPH_PLACES *P, uint64_t Bad, char *Why, size_t Cap)
{
  static const uint16_t StreamRegs[4] = {
    VENC_580_REG_ADDR_STREAM_TOP, VENC_580_REG_ADDR_STREAM_BOTTOM,
    VENC_580_REG_ADDR_STREAM_READ, VENC_580_REG_ADDR_STREAM_START
  };
  uint32_t Top = (uint32_t)(Bad + (uint64_t)P->StreamCap - 1u);
  uint32_t I;

  for (I = 0u; I < 4u; I++) {
    uint32_t Value = (I == 0u) ? Top : (uint32_t)Bad;

    if (VphEntrySet (Sp, StreamRegs[I], Value) == 0) {
      snprintf (Why, Cap, "the write table has no entry for register 0x%03X, so the stream address cannot be moved",
                (unsigned)StreamRegs[I]);
      return 0;
    }
  }
  Info ("fault: the four stream registers 0x%03X..0x%03X point at 0x%llX (+%u byte(s) for the top), which 0xE02 says "
        "is not mapped", (unsigned)StreamRegs[0], (unsigned)StreamRegs[3], (unsigned long long)Bad, P->StreamCap);
  return 1;
}

/*
 * 编一帧并让它按预期失败：按段表第 0 帧建写表（VphBuild），改写表的一处——BADADDR 时改四个码流地址，HWTIMEOUT
 * 时把 0x038 写 1（看门狗立即到期）——再走与 VphFrame 相同的提交与取结果（VphSubmit）。返回 1 = 提交成功、栅栏
 * 到点、结果环里有这一笔；*Res 是结果环的一项，*Fence 是驱动记下的提交栅栏号。
 */
static int
VphFaultFrame (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, const VPH_PLACES *P, VENC_H264_LAYOUT *Layout, VPH_STATE *S,
               int Kind, uint64_t Bad, rkgpu_video_enc_result *Res, uint32_t *Fence, char *Why, size_t Cap)
{
  if (VphBuild (A, Seg, 0u, P, Layout, S, Why, Cap) == 0) {
    return 0;
  }
  if (Kind == VPH_FAULT_BADADDR) {
    if (VphFaultStreamAddrs (&g_vphSp, P, Bad, Why, Cap) == 0) {
      return 0;
    }
  } else {
    if (VphEntrySet (&g_vphSp, VENC_580_REG_WATCHDOG, 1u) == 0) {
      snprintf (Why, Cap, "the write table has no entry for the watchdog register 0x%03X", (unsigned)VENC_580_REG_WATCHDOG);
      return 0;
    }
    Info ("fault: the watchdog register 0x%03X is 1: one count is 1/%u ms at the %u kHz core clock, so the job must "
          "expire at once", (unsigned)VENC_580_REG_WATCHDOG, (unsigned)(VENC_WTAB_CORE_KHZ / 256u),
          (unsigned)VENC_WTAB_CORE_KHZ);
  }

  return VphSubmit (A, (Kind == VPH_FAULT_BADADDR) ? "fault-badaddr" : "fault-hwtimeout",
                    (Kind == VPH_FAULT_BADADDR) ? "video: venc page fault group " : NULL, Res, Fence, Why, Cap);
}

/* 在 A->Step 里等一行日志（Head 与 Tail 都在同一行、RequirePid 时带本进程的 pid），上限 Ms 毫秒。返回 1 = 找到。 */
static int
VphWaitStep (VPK_APP *A, const char *Head, const char *Tail, int RequirePid, DWORD Ms, const char **Hit)
{
  DWORD Deadline = GetTickCount () + Ms;

  *Hit = NULL;
  for (;;) {
    (void)VpkStepRead (A);
    *Hit = VpkLineFind (A, A->Step, Head, Tail, RequirePid);
    if (*Hit != NULL) {
      return 1;
    }
    if ((long)(Deadline - GetTickCount ()) <= 0) {
      return 0;
    }
    Sleep (VPK_POLL_MS);
  }
}

/* 等复位行的上限（毫秒），两项相同。 */
#define VPH_RESET_WAIT_MS 10000u

/* 汇总里从绝对位置 Mark（当时的 RunDropped 加 StepFrom）起的日志。汇总已经丢掉这一段的开头时从汇总的开头起：
   失败行可能在丢掉的部分里，由判定写出没有找到。 */
static const char *
VphSinceMark (VPK_APP *A, size_t Mark)
{
  if ((Mark < A->RunDropped) || ((Mark - A->RunDropped) > A->RunLen)) {
    return A->Run;
  }
  return A->Run + (Mark - A->RunDropped);
}

/* 读日志，直到 Mark 以来的日志按 VpcFailRstSettled 不必再等，上限 Ms 毫秒。Scan 写最后一次找到的行。 */
static void
VphWaitFailRst (VPK_APP *A, size_t Mark, uint32_t Fence, DWORD Ms, VPC_FAIL_RST_SCAN *Scan)
{
  DWORD Deadline = GetTickCount () + Ms;

  for (;;) {
    (void)VpkStepRead (A);
    VpcFailRstScan (VphSinceMark (A, Mark), Fence, A->PidTag, Scan);
    if ((VpcFailRstSettled (Scan) != 0) || ((long)(Deadline - GetTickCount ()) <= 0)) {
      return;
    }
    Sleep (VPK_POLL_MS);
  }
}

/* 两个编码核的复位计数之和（VIDEO_STATE 的 EncReset 与 Ve1Reset，开始过的复位次数）。返回 1 = 读到。 */
static int
VphResetCount (VPK_APP *A, uint32_t *Sum)
{
  rkgpu_video_state St;

  *Sum = 0u;
  if (VpkVideoState (A, &St, NULL, NULL) == 0) {
    return 0;
  }
  *Sum = St.EncReset + St.Ve1Reset;
  return 1;
}

/* 编码引擎那一份校验拒绝的合计数（VIDEO_STATE 的 EncReject，所有原因加在一起）：提交入口拒收没有映射的地址
   （原因码 12）时加 1。日志环被别的进程写满、拒绝行读不到时，用它判"这一笔没有执行、按失败上报"。返回 1 = 读到。 */
static int
VphEncReject (VPK_APP *A, uint32_t *Rej)
{
  rkgpu_video_state St;

  *Rej = 0u;
  if (VpkVideoState (A, &St, NULL, NULL) == 0) {
    return 0;
  }
  *Rej = St.EncReject;
  return 1;
}

/*
 * 一组 -fault：两项各一次（页错误、看门狗），每项之后重建设备与上下文，再编一帧判通过。两段都用段表的第一帧
 * （176x144、Baseline、QP 30）。没有编码节点时两项各写一行 SKIP 并写原因。
 */
static void
VpRunFault (const char *LuidArg, DWORD TimeoutMs)
{
  static const char *const Names[2] = { "fault_badaddr", "fault_hwtimeout" };
  VPK_APP           *A = &g_vphFaultApp;
  VPC_PLAN_SEGMENT   Segs[VPC_SEG_MAX];
  VPC_PLAN_SEGMENT   One;
  VENC_H264_LAYOUT   Layout[VPC_SEG_MAX_FRAMES];
  VPH_BLOCKS         Blk;
  VPH_PLACES         P;
  char               Why[768];
  uint32_t           Count;
  uint32_t           Kind;

  memset (A, 0, sizeof (*A));
  memset (&Blk, 0, sizeof (Blk));
  memset (&P, 0, sizeof (P));
  memset (&One, 0, sizeof (One));
  free (g_vphState.Stream);
  memset (&g_vphState, 0, sizeof (g_vphState));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test (Names[0], 0, "the segment plan could not be built");
    Test (Names[1], 0, "the segment plan could not be built");
    /* 单元 6 的段不依赖 H.264 的段表：仍然自建设备层运行（没有 VEPU121 节点时各名字一行 SKIP） */
    VpjRunFaultU6 (LuidArg, TimeoutMs);
    return;
  }
  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("fault: the device side is not available: %s", Why);
    Skip (Names[0], Why);
    Skip (Names[1], Why);
    VpkAdapterClose (A);
    /* 单元 6 的段自己建 JPEG 四核的设备层：主组建不起来时它多半也建不起来，各名字一行 SKIP（原因取自它的
       INFO 行），组才完整 */
    VpjRunFaultU6 (LuidArg, TimeoutMs);
    return;
  }

  One = Segs[0];
  One.FrameCount = 1u;
  if (VphSegLayouts (&One, Layout, Why, sizeof (Why)) == 0) {
    Test (Names[0], 0, Why);
    Test (Names[1], 0, Why);
    VpkDown (A);
    VpkAdapterClose (A);
    /* 单元 6 的段仍然自建设备层运行（没有 VEPU121 节点时各名字一行 SKIP） */
    VpjRunFaultU6 (LuidArg, TimeoutMs);
    return;
  }

  for (Kind = 0u; Kind < 2u; Kind++) {
    const char *Tag = Names[Kind];
    const char *Hit = NULL;
    rkgpu_video_enc_result Res;
    VPC_FAIL_RST_SCAN Scan;
    uint32_t  Fence = 0u;
    uint32_t  RstBefore = 0u;
    uint64_t  Bad = 0u;
    uint8_t  *Stream = NULL;
    size_t    Bytes = 0u;
    size_t    Mark = 0u;
    int       HaveBefore = 0;
    uint32_t  RejBefore = 0u;
    uint32_t  RejAfter = 0u;
    int       HaveRej = 0;
    int       Refused = 0;
    int       Wait = VPH_FAULT_WAIT_NONE;
    int       Ok = 1;

    Why[0] = '\0';
    memset (&Res, 0, sizeof (Res));
    memset (&Blk, 0, sizeof (Blk));
    memset (&Scan, 0, sizeof (Scan));
    VphSegSizes (&One, Layout, &Blk);

    /* 1) 这一项故意失败的作业 */
    if (VphBlocksUp (A, &One, &Blk, Why, sizeof (Why)) == 0) {
      Ok = 0;
    } else {
      VphPlacesGpu (&Blk, &P);
      /* 硬件超时一项的复位计数：提交之前读一次，下一帧编完之后再读一次（VpcFailRstVerdict） */
      if (Kind == VPH_FAULT_HWTIMEOUT) {
        HaveBefore = VphResetCount (A, &RstBefore);
      }
      if (Kind == VPH_FAULT_BADADDR) {
        HaveRej = VphEncReject (A, &RejBefore);
      }
      if ((Kind == VPH_FAULT_BADADDR) && (VphFindUnmapped (A, P.StreamCap, &Bad) == 0)) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "no unmapped address below 0x%llX could be verified with 0xE02 PT_WALK, so the page "
                  "fault cannot be provoked", (unsigned long long)VPK_TOP_ADDRESS);
      } else if (VphFaultFrame (A, &One, &P, Layout, &g_vphState, (int)Kind, Bad, &Res, &Fence, Why, sizeof (Why)) == 0) {
        Ok = 0;
      } else {
        Info ("%s: fence %u: verdict %u, ReadOk %u, 0x02C 0x%08X, 0x4000 %u byte(s), 0x402C 0x%08X", Tag, Fence,
              Res.Verdict, Res.ReadOk, Res.Status, Res.BsBytes, Res.BsPtr);
        if (Kind == VPH_FAULT_BADADDR) {
          if (VpkLineFind (A, A->Step, "video: venc page fault group ", "", 1) == NULL) {
            /* 提交入口先核对写表里的地址：影子里没有映射的那一笔不执行、按失败上报（原因码 12）。单元没有读到那一页，
               页错误行与编码核复位都不会有，栅栏照样立刻到点。这与页错误同样成立，不算失败。拒绝行的原文优先，读不到
               时按 VIDEO_STATE 的 EncReject 加 1 与"这一笔判失败"两样一起认（日志环可能已被别的进程写满）。 */
            const char *Ref = NULL;

            (void)VphWaitStep (A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
            if ((Ref != NULL) && (VphRefusedLine (Ref, (uint32_t)Bad) != 0)) {
              Refused = 1;
              Hit = Ref;
              Info ("%s: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): the "
                    "address 0x%llX has no mapping in this process's page table, so the encoder never read it and no "
                    "page fault follows", Tag, (unsigned long long)Bad);
            } else if ((HaveRej != 0) && (Res.Verdict != RKGPU_VID_ENC_RD_DONE) && (VphEncReject (A, &RejAfter) != 0) &&
                       (RejAfter > RejBefore)) {
              /* 拒绝行读不到（日志环被别的进程写满时这一行会被冲掉）：VIDEO_STATE 的 EncReject 加了 1，这一笔又按失败
                 上报，说明它没有执行——提交入口把没有映射的地址拒了。日志与页错误行两样都读不到时这是同一件事的计数读数 */
              Refused = 1;
              Info ("%s: the refused line was not in this step and no page fault line appeared; the encode reject counter "
                    "(VIDEO_STATE EncReject) went %u -> %u and the job was reported failed, so the submission was refused "
                    "before execution (reason 12 among the counted reasons)", Tag, RejBefore, RejAfter);
            } else {
              Ok = 0;
              snprintf (Why, sizeof (Why), "no \"video: venc page fault group ...\" line for this process appeared within "
                        "%lu ms of the submission and the submission was not refused either (EncReject %u -> %u, verdict %u, "
                        "fence %u, 0x02C 0x%08X)", (unsigned long)A->TimeoutMs, RejBefore, RejAfter, Res.Verdict, Fence,
                        Res.Status);
            }
          } else {
            Hit = VpkLineFind (A, A->Step, "video: venc page fault group ", "", 1);
            Info ("%s: the driver logged: %s", Tag, VpkOneLine (Hit));
          }
        } else if (Res.Verdict != RKGPU_VID_ENC_RD_TIMEOUT) {
          Ok = 0;
          snprintf (Why, sizeof (Why), "the job was judged %u, want %u (timeout: the watchdog expired); 0x02C 0x%08X",
                    Res.Verdict, (unsigned)RKGPU_VID_ENC_RD_TIMEOUT, Res.Status);
        } else if (Res.ReadOk == 0u) {
          Ok = 0;
          snprintf (Why, sizeof (Why), "fence %u: the result says ReadOk 0, so the state segment was not read and 0x02C "
                    "cannot show bit8 (the watchdog); verdict %u, 0x02C 0x%08X", Fence, Res.Verdict, Res.Status);
        } else if ((Res.Status & VPH_IRQ_WATCHDOG) == 0u) {
          Ok = 0;
          snprintf (Why, sizeof (Why), "0x02C is 0x%08X and has no bit8 (the watchdog), so the job was not ended by the "
                    "hardware watchdog", Res.Status);
        }
        if ((Ok != 0) && (Res.Verdict == RKGPU_VID_ENC_RD_DONE)) {
          Ok = 0;
          snprintf (Why, sizeof (Why), "the job was judged done (0x02C 0x%08X): the failing write table did not fail",
                    Res.Status);
        }
        Wait = VphFaultWaitKind ((int)Kind, Refused);
        if (Wait == VPH_FAULT_WAIT_RESET) {
          /* 页错误的作业由复位工作项复位：等它写完成一行，之后重建才不落在复位进行中的那一段里 */
          if (VphWaitStep (A, "video: venc engine reset (", ") done: ", 0, VPH_RESET_WAIT_MS, &Hit) == 0) {
            Ok = 0;
            snprintf (Why, sizeof (Why), "no \"video: venc engine reset (...) done\" line appeared within %u ms: the "
                      "driver did not reset the encoder after the failed job (the rebuild below does not reset the "
                      "unit)", (unsigned)VPH_RESET_WAIT_MS);
          } else {
            Info ("%s: log: %s", Tag, VpkOneLine (Hit));
          }
        } else if (Wait == VPH_FAULT_WAIT_FAIL) {
          /* 判为硬件超时的作业：驱动先在 DPC 里同步软复位，不成功才排复位工作项（VpcFailRstScan 的说明）。等到这一帧的
             失败行；复位工作项已经开始的等它做完，之后重建才不落在复位进行中的那一段里。走的是哪条路在下一帧编完之后判。
             提交入口拒收的作业没有页错误行、复位行与本帧的失败行（VPH_FAULT_WAIT_NONE），不走这一支、直接重建 */
          char Tail[48];

          Mark = A->RunDropped + A->StepFrom;
          VphWaitFailRst (A, Mark, Fence, VPH_RESET_WAIT_MS, &Scan);
          snprintf (Tail, sizeof (Tail), " job %u failed (", (unsigned)Fence);
          Hit = VpcLineFind (VphSinceMark (A, Mark), "video: venc", Tail, A->PidTag, 0);
          if (Hit != NULL) {
            Info ("%s: the driver logged: %s", Tag, VpkOneLine (Hit));
          }
          if ((Ok != 0) && ((VpcFailRstSettled (&Scan) == 0) || (Scan.FailedLine != 0))) {
            Ok = 0;
            (void)VpcFailRstVerdict (&Scan, Fence, 1, 0u, VPH_RESET_WAIT_MS, Why, sizeof (Why));
          }
        }
      }
      VphBlocksDown (A, &Blk);
    }

    /* 2) 重建设备与上下文，再编一帧：复位与重建之后编码核还能编 */
    if (Ok != 0) {
      if (VphDeviceRebuild (A, Tag) == 0) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "the device and the encode context could not be rebuilt after the fault");
      } else if (VphEncodeOnce (A, &One, Layout, 1, &g_vphState, &Stream, &Bytes, Why, sizeof (Why)) == 0) {
        Ok = 0;
      } else {
        Info ("%s: a 176x144 Baseline frame encoded after the rebuild: %llu byte(s), %u entry(ies)", Tag,
              (unsigned long long)Bytes, g_vphState.Out.EntryCount);
        if (Kind == VPH_FAULT_HWTIMEOUT) {
          /* 下一帧已经编完：排过复位工作项的话，它的开始行与复位计数的增加都在这一帧启动之前（VpcFailRstScan 的说明） */
          char     Note[512];
          uint32_t RstAfter = 0u;
          int      HaveAfter;

          VphWaitFailRst (A, Mark, Fence, VPH_RESET_WAIT_MS, &Scan);
          HaveAfter = VphResetCount (A, &RstAfter);
          if ((HaveBefore != 0) && (HaveAfter != 0)) {
            Info ("%s: reset counters (EncReset + Ve1Reset) %u before the job, %u after the next frame", Tag, RstBefore,
                  RstAfter);
          } else {
            Info ("%s: reset counters (EncReset + Ve1Reset) not readable %s", Tag,
                  (HaveBefore == 0) ? "before the job" : "after the next frame");
          }
          if (VpcFailRstVerdict (&Scan, Fence, (HaveBefore != 0) && (HaveAfter != 0), RstAfter - RstBefore,
                                 VPH_RESET_WAIT_MS, Note, sizeof (Note)) == VPC_FRST_BAD) {
            Ok = 0;
            snprintf (Why, sizeof (Why), "%s", Note);
          } else {
            Info ("%s: %s", Tag, Note);
          }
        }
      }
      free (Stream);
    }
    Test (Tag, Ok, Why);
    if (Ok != 0) {
      Info ("%s: the process is still running; the encoder was reset and a frame encoded after the rebuild", Tag);
    }
  }

  VpkDown (A);
  VpkAdapterClose (A);
  /* 单元 6 的段：单元 3 的两项之后，VEPU121 的坏帧、每核一帧与故障计数 */
  VpjRunFaultU6 (LuidArg, TimeoutMs);
}

/* ---- -verify：用电脑上的解码器复核 -save 写下的文件 ------------------------------------------------------------- */

/*
 * -save 写下三份文件：<段>.264（整段码流）、<段>.yuv（源图样，逐帧紧凑 NV12）、<段>.md5（逐帧读数）。本组读回这三份，
 * 用 MF 的 H.264 解码器解 <段>.264，逐帧比 MD5 与三个 PSNR：先软件模式（不交设备管理器），再每一块硬件适配器一次
 * （交入该适配器的 D3D11 设备）。本驱动的适配器只在 -hw 时用：开发板上它要打开 H.264 开关才能经 MF 解 H.264，
 * 电脑上一般没有它。
 *
 * 换尺寸的段（edge）按 .md5 记下的尺寸切几段各解一次：后一种尺寸的第一帧自带 SPS、PPS 与 IDR，本身就是一段完整
 * 的码流。每帧在整段码流里的起点由 .md5 的 bytes 累加得到，尺寸与帧数以 .md5 为准（目录可以是别的构建写下的），
 * 段名只用来找文件与写 TEST 名。
 */

#define VPV_MAX_ADAPTERS 8u      /* 最多用几块硬件适配器（本机两块，留余量） */
#define VPV_NAME_MAX     128u    /* 适配器名的字节数（UTF-8） */
#define VPV_PSNR_TOL     0.01    /* 复核时 PSNR 的容差：同一码流的解码结果按规范逐位确定，只允许打印的取整差 */

/* 一段读回来的三份文件与由 .md5 算出的每帧偏移。Frame 是每帧的配置（尺寸、帧类型、QP），与段表同一种结构，
   按尺寸切拍与 -h264e 的判定共用 VpcPieceEnd；Rec 是每帧的读数（板上解码得到的 MD5 等）。 */
typedef struct {
  VPC_PLAN_FRAME Frame[VPC_SEG_MAX_FRAMES];
  VPC_READING    Rec[VPC_SEG_MAX_FRAMES];
  uint32_t Count;
  uint8_t *Src;
  size_t   SrcBytes;
  uint8_t *Stream;
  size_t   StreamBytes;
  uint32_t Start[VPC_SEG_MAX_FRAMES + 1u];   /* 每帧在 .264 里的起点，末项是整段长度 */
  size_t   SrcOff[VPC_SEG_MAX_FRAMES];       /* 每帧在 .yuv 里的起点 */
} VPV_LOAD;

/* 一块用来复核的硬件适配器：DXGI 的枚举次序、名字与它上面建的 D3D11 设备；Pass 与 NotPass 是这块适配器上通过与
   没有通过（失败或跳过）的段数。 */
typedef struct {
  UINT                 Index;
  char                 Name[VPV_NAME_MAX];
  ID3D11Device        *Dev;
  ID3D11DeviceContext *Ctx;
  uint32_t             Pass;
  uint32_t             NotPass;
} VPV_ADAPTER;

static int
VpvReadFile (const char *Path, uint8_t **Out, size_t *Bytes, const char *SaveGroup, char *Why, size_t Cap)
{
  FILE    *F;
  long     Size;
  uint8_t *Buf;

  *Out = NULL;
  *Bytes = 0u;
  F = fopen (Path, "rb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for reading (run %s -save <dir> first)", Path, SaveGroup);
    return 0;
  }
  if ((fseek (F, 0, SEEK_END) != 0) || ((Size = ftell (F)) < 0) || (fseek (F, 0, SEEK_SET) != 0)) {
    fclose (F);
    snprintf (Why, Cap, "cannot size %s", Path);
    return 0;
  }
  Buf = (uint8_t *)malloc ((Size != 0) ? (size_t)Size : 1u);
  if (Buf == NULL) {
    fclose (F);
    snprintf (Why, Cap, "out of memory for the %ld byte(s) of %s", Size, Path);
    return 0;
  }
  if ((Size != 0) && (fread (Buf, 1u, (size_t)Size, F) != (size_t)Size)) {
    free (Buf);
    fclose (F);
    snprintf (Why, Cap, "cannot read the %ld byte(s) of %s", Size, Path);
    return 0;
  }
  fclose (F);
  *Out = Buf;
  *Bytes = (size_t)Size;
  return 1;
}

/* 读一段的三份文件，按 .md5 算出每帧在码流与 .yuv 里的起点，并核对三份的字节数彼此相符。Ext 是码流文件的扩展名
   （H.264 是 ".264"、HEVC 是 ".265"），SaveGroup 是写下它们的组（"-h264e"、"-h265e"），只在缺文件的原因里出现。
   返回 1 = 都读到了。 */
static int
VpvLoad (const char *Dir, const VPC_PLAN_SEGMENT *Seg, VPV_LOAD *L, const char *Ext, const char *SaveGroup,
         char *Why, size_t Cap)
{
  char     Path[512];
  FILE    *F;
  uint32_t I;
  size_t   Off = 0u;
  size_t   Src = 0u;

  memset (L, 0, sizeof (*L));
  snprintf (Path, sizeof (Path), "%s\\%s%s", Dir, Seg->Name, Ext);
  if (VpvReadFile (Path, &L->Stream, &L->StreamBytes, SaveGroup, Why, Cap) == 0) {
    return 0;
  }
  snprintf (Path, sizeof (Path), "%s\\%s.yuv", Dir, Seg->Name);
  if (VpvReadFile (Path, &L->Src, &L->SrcBytes, SaveGroup, Why, Cap) == 0) {
    return 0;
  }
  snprintf (Path, sizeof (Path), "%s\\%s.md5", Dir, Seg->Name);
  F = fopen (Path, "rb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for reading", Path);
    return 0;
  }
  for (;;) {
    char Line[512];

    if (fgets (Line, sizeof (Line), F) == NULL) {
      break;
    }
    if (L->Count >= VPC_SEG_MAX_FRAMES) {
      snprintf (Why, Cap, "%s lists more than %u frame(s)", Path, (unsigned)VPC_SEG_MAX_FRAMES);
      fclose (F);
      return 0;
    }
    if (VpcRecordParse (Line, L->Count, &L->Frame[L->Count], &L->Rec[L->Count]) == 0) {
      snprintf (Why, Cap, "%s: line %u is not the record of frame %u", Path, L->Count + 1u, L->Count);
      fclose (F);
      return 0;
    }
    L->Count++;
  }
  fclose (F);
  if (L->Count == 0u) {
    snprintf (Why, Cap, "%s lists no frame", Path);
    return 0;
  }
  for (I = 0u; I < L->Count; I++) {
    const VPC_PLAN_FRAME *Fr = &L->Frame[I];
    size_t                One;

    L->Start[I]  = (uint32_t)Off;
    L->SrcOff[I] = Src;
    One = (size_t)Fr->Width * (size_t)Fr->Height + (size_t)Fr->Width * (size_t)(Fr->Height / 2u);
    Off += (size_t)L->Rec[I].Bytes;
    Src += One;
    if ((Off > L->StreamBytes) || (Src > L->SrcBytes)) {
      snprintf (Why, Cap, "%s frame %u: the records account for more bytes than the files hold (%llu of %llu stream, "
                "%llu of %llu source)", Path, I, (unsigned long long)Off, (unsigned long long)L->StreamBytes,
                (unsigned long long)Src, (unsigned long long)L->SrcBytes);
      return 0;
    }
  }
  L->Start[L->Count] = (uint32_t)Off;
  if (Off != L->StreamBytes) {
    snprintf (Why, Cap, "%s: the records account for %llu byte(s) but the file has %llu", Path,
              (unsigned long long)Off, (unsigned long long)L->StreamBytes);
    return 0;
  }
  if (Src != L->SrcBytes) {
    snprintf (Why, Cap, "%s\\%s.yuv: the records account for %llu byte(s) but the file has %llu", Dir, Seg->Name,
              (unsigned long long)Src, (unsigned long long)L->SrcBytes);
    return 0;
  }
  return 1;
}

static void
VpvLoadFree (VPV_LOAD *L)
{
  free (L->Stream);
  free (L->Src);
  L->Stream = NULL;
  L->Src    = NULL;
}

/* 一帧的三个 PSNR：源来自 .yuv 的紧凑 NV12（亮度 W × H、色度 W × H/2 交织），另一侧是解码器裁剪后的帧。
   分配失败时三个都写 -1（调用方据此判不符）。 */
static void
VpvFramePsnr (uint32_t W, uint32_t H, const uint8_t *Src, const VPMF_FRAME *Got, double *Y, double *U, double *V)
{
  size_t   SBytes = (size_t)(W / 2u) * (size_t)(H / 2u);
  size_t   Base   = (size_t)W * (size_t)H;
  size_t   I;
  uint8_t *RefU = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *RefV = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *GotU = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);
  uint8_t *GotV = (uint8_t *)malloc ((SBytes != 0u) ? SBytes : 1u);

  *Y = -1.0;
  *U = -1.0;
  *V = -1.0;
  if ((RefU == NULL) || (RefV == NULL) || (GotU == NULL) || (GotV == NULL)) {
    goto Done;
  }
  for (I = 0u; I < SBytes; I++) {
    RefU[I] = Src[Base + 2u * I];
    RefV[I] = Src[Base + 2u * I + 1u];
    GotU[I] = Got->Chroma[2u * I];
    GotV[I] = Got->Chroma[2u * I + 1u];
  }
  *Y = VpcPsnr (Src, W, Got->Luma, W, W, H);
  *U = VpcPsnr (RefU, W / 2u, GotU, W / 2u, W / 2u, H / 2u);
  *V = VpcPsnr (RefV, W / 2u, GotV, W / 2u, W / 2u, H / 2u);

Done:
  free (RefU);
  free (RefV);
  free (GotU);
  free (GotV);
}

/*
 * 解一段里的一拍（First 起到 End 前），帧数必须相等，再逐帧判：
 *   - 记录里有板上解码结果：MD5 与 .md5 记下的相同、三个 PSNR 相同；
 *   - 记录里没有（VpcRecordDecoded 为 0：板上没有 MF 的 H.264 解码器）：按 .yuv 源图样算三个 PSNR，不低于
 *     VpcPsnrFloor(Pattern, QP)；MD5 与软件解码比：Tag 为 "sw" 时把逐帧 MD5 记进 SwMd5，其余解码器写一行
 *     与它对照的 INFO（只记录，不作判据，与 HEVC 一支相同）。
 * Tag 是解码器的名字（"sw"、"hw0" 等）；Name 是段名；SwMd5 是这一段软件解码的逐帧 MD5（空串 = 没有）。
 * 返回 1 = 全对。
 */
static int
VpvPiece (VPMF_DEC *D, const char *Name, const VPV_LOAD *L, uint32_t Pattern, uint32_t First, uint32_t End,
          const char *Tag, char (*SwMd5)[33], char *Why, size_t Cap)
{
  VPMF_SEGMENT Got;
  const char  *Why2 = NULL;
  HRESULT      hr;
  uint32_t     I;
  int          Ok = 1;
  size_t       Bytes = (size_t)L->Start[End] - (size_t)L->Start[First];

  memset (&Got, 0, sizeof (Got));
  hr = VpmfDecode (D, L->Stream + L->Start[First], Bytes, L->Frame[First].Width, L->Frame[First].Height, &Got, &Why2);
  if (FAILED (hr)) {
    snprintf (Why, Cap, "%s: the decoder failed on frames %u..%u: %s (hr=0x%08lX)", Tag, First, End - 1u,
              (Why2 != NULL) ? Why2 : "-", (unsigned long)hr);
    VpmfFreeSegment (&Got);
    return 0;
  }
  if (Got.Count != (End - First)) {
    snprintf (Why, Cap, "%s: the decoder produced %u of %u frame(s) for frames %u..%u", Tag, Got.Count, End - First,
              First, End - 1u);
    VpmfFreeSegment (&Got);
    return 0;
  }
  if (D->Hardware != 0) {
    Info ("verify %s frames %u..%u %s: output texture BindFlags 0x%X (D3D11_BIND_DECODER present: the frames were "
          "decoded on the adapter)", Name, First, End - 1u, Tag, D->BindFlags);
  }
  for (I = First; I < End; I++) {
    const VPMF_FRAME *Fr = &Got.Frame[I - First];
    const VPC_READING *R = &L->Rec[I];
    double            Y = -1.0;
    double            U = -1.0;
    double            V = -1.0;

    VpvFramePsnr (L->Frame[I].Width, L->Frame[I].Height, L->Src + L->SrcOff[I], Fr, &Y, &U, &V);
    if (VpcRecordDecoded (R) == 0) {
      double Floor = VpcPsnrFloor (Pattern, L->Frame[I].Qp);

      Info ("verify %s frame %u %s: md5 %s, psnr y %.2f u %.2f v %.2f (floor %.2f: the record has no md5 and no "
            "psnr, the board did not decode)", Name, I, Tag, Fr->Md5Hex, Y, U, V, Floor);
      if (strcmp (Tag, "sw") == 0) {
        memcpy (SwMd5[I], Fr->Md5Hex, 33u);
      } else if (SwMd5[I][0] != '\0') {
        Info ("verify %s frame %u: %s md5 %s, sw md5 %s (%s)", Name, I, Tag, Fr->Md5Hex, SwMd5[I],
              (strcmp (Fr->Md5Hex, SwMd5[I]) == 0) ? "the same" : "different");
      }
      if ((Y < Floor) || (U < Floor) || (V < Floor)) {
        snprintf (Why, Cap, "%s: frame %u gives psnr y %.2f u %.2f v %.2f at qp %u, the floor is %.2f on every plane",
                  Tag, I, Y, U, V, (unsigned)L->Frame[I].Qp, Floor);
        Ok = 0;
        break;
      }
      continue;
    }
    Info ("verify %s frame %u %s: md5 %s, psnr y %.2f u %.2f v %.2f (recorded y %.2f u %.2f v %.2f)", Name, I, Tag,
          Fr->Md5Hex, Y, U, V, R->PsnrY, R->PsnrU, R->PsnrV);
    if (strcmp (Fr->Md5Hex, R->Md5) != 0) {
      snprintf (Why, Cap, "%s: frame %u decodes to md5 %s, the stream decoded on the board to %s", Tag, I, Fr->Md5Hex,
                R->Md5);
      Ok = 0;
    } else if ((fabs (Y - R->PsnrY) > VPV_PSNR_TOL) || (fabs (U - R->PsnrU) > VPV_PSNR_TOL) ||
               (fabs (V - R->PsnrV) > VPV_PSNR_TOL)) {
      snprintf (Why, Cap, "%s: frame %u gives psnr y %.2f u %.2f v %.2f, the recorded values are y %.2f u %.2f v %.2f",
                Tag, I, Y, U, V, R->PsnrY, R->PsnrU, R->PsnrV);
      Ok = 0;
    }
    if (Ok == 0) {
      break;
    }
  }
  VpmfFreeSegment (&Got);
  return Ok;
}

/* 这一块 DXGI 适配器是不是本驱动：按 LUID 开一个 KMT 适配器问 QKGR。开不起来就当不是。 */
static int
VpvLuidIsOurs (LUID L)
{
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER        C;
  int                        Ours;

  memset (&O, 0, sizeof (O));
  O.AdapterLuid = L;
  if (D3DKMTOpenAdapterFromLuid (&O) != 0) {
    return 0;
  }
  Ours = VpkIsOurs (O.hAdapter);
  memset (&C, 0, sizeof (C));
  C.hAdapter = O.hAdapter;
  (void)D3DKMTCloseAdapter (&C);
  return Ours;
}

/* 宽字符的适配器名转成 UTF-8（日志与 TEST 名里用）。 */
static void
VpvName (char *Dst, size_t Cap, const WCHAR *Src)
{
  int N;

  Dst[0] = '\0';
  N = WideCharToMultiByte (CP_UTF8, 0u, Src, -1, Dst, (int)Cap - 1, NULL, NULL);
  if (N <= 0) {
    Dst[0] = '\0';
  }
}

/*
 * 枚举 DXGI 的硬件适配器，给每一块建一个带视频标志的 D3D11 设备：MF 的硬件解码经交入的设备管理器走这块设备，
 * D3D11 的 HEVC 解码直接用这块设备。软件适配器（Microsoft Basic Render Driver）与建不起设备的适配器跳过并写一
 * 行 INFO；本驱动的适配器只在 HwFlag 非 0 时用。*OursSeen 回写是否找到了本驱动的适配器。Tag 是 INFO 行的组名
 * （"verify"、"selftest"），只用于辨认输出属于哪一组。返回用到的适配器个数。
 */
static uint32_t
VpvAdaptersOpen (VPV_ADAPTER *Arr, uint32_t Cap, int HwFlag, int *OursSeen, const char *Tag)
{
  IDXGIFactory1 *Factory = NULL;
  HRESULT        hr;
  UINT           I;
  uint32_t       N = 0u;

  *OursSeen = 0;
  hr = CreateDXGIFactory1 (&IID_IDXGIFactory1, (void **)&Factory);
  if ((hr != S_OK) || (Factory == NULL)) {
    Info ("%s: CreateDXGIFactory1 failed hr=0x%08lx: no hardware adapter is used", Tag, (unsigned long)hr);
    return 0u;
  }
  for (I = 0u; N < Cap; I++) {
    IDXGIAdapter1         *Ad = NULL;
    DXGI_ADAPTER_DESC1     Desc;
    D3D_FEATURE_LEVEL      Level;
    ID3D11Device          *Dev = NULL;
    ID3D11DeviceContext   *Ctx = NULL;
    char                   Name[VPV_NAME_MAX];
    int                    Ours;

    if ((Factory->lpVtbl->EnumAdapters1 (Factory, I, &Ad) != S_OK) || (Ad == NULL)) {
      break;
    }
    memset (&Desc, 0, sizeof (Desc));
    (void)Ad->lpVtbl->GetDesc1 (Ad, &Desc);
    VpvName (Name, sizeof (Name), Desc.Description);
    if ((Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) {
      Info ("%s: adapter %u \"%s\" is a software adapter: not used", Tag, (unsigned)I, Name);
      Ad->lpVtbl->Release (Ad);
      continue;
    }
    Ours = VpvLuidIsOurs (Desc.AdapterLuid);
    if (Ours != 0) {
      *OursSeen = 1;
      if (HwFlag == 0) {
        Info ("%s: adapter %u \"%s\" is this driver's: not used without -hw (it needs the H.264 switch on)",
              Tag, (unsigned)I, Name);
        Ad->lpVtbl->Release (Ad);
        continue;
      }
    }
    hr = D3D11CreateDevice ((IDXGIAdapter *)Ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                            NULL, 0u, D3D11_SDK_VERSION, &Dev, &Level, &Ctx);
    Ad->lpVtbl->Release (Ad);
    if (FAILED (hr) || (Dev == NULL) || (Ctx == NULL)) {
      Info ("%s: adapter %u \"%s\": D3D11CreateDevice with video support failed hr=0x%08lx: not used",
            Tag, (unsigned)I, Name, (unsigned long)hr);
      if (Ctx != NULL) { Ctx->lpVtbl->Release (Ctx); }
      if (Dev != NULL) { Dev->lpVtbl->Release (Dev); }
      continue;
    }
    Arr[N].Index = I;
    snprintf (Arr[N].Name, sizeof (Arr[N].Name), "%s", Name);
    Arr[N].Dev = Dev;
    Arr[N].Ctx = Ctx;
    Info ("%s: adapter %u \"%s\" luid=%s device=0x%04X%s: a D3D11 device with video support (hardware decode)",
          Tag, (unsigned)I, Name, VpkLuidStr (Desc.AdapterLuid), (unsigned)Desc.DeviceId,
          (Ours != 0) ? " (this driver)" : "");
    N++;
  }
  if (Factory != NULL) {
    Factory->lpVtbl->Release (Factory);
  }
  return N;
}

static void
VpvAdaptersClose (VPV_ADAPTER *Arr, uint32_t N)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (Arr[I].Ctx != NULL) {
      Arr[I].Ctx->lpVtbl->Release (Arr[I].Ctx);
      Arr[I].Ctx = NULL;
    }
    if (Arr[I].Dev != NULL) {
      Arr[I].Dev->lpVtbl->Release (Arr[I].Dev);
      Arr[I].Dev = NULL;
    }
  }
}

/* ---- HEVC：一块显卡的 D3D11 解码器上解一段 HEVC 码流 -------------------------------------------------------------- */

/*
 * 电脑上没有 HEVC 解码器的 MFT，HEVC 的核对在显卡的 D3D11 解码器上做（选型见 design.md 的"HEVC 用 D3D11 解码"）。
 * 解码本身在 vencprobe_d11.h：本节的函数只枚举适配器、按段读文件、按 H.264 一支的同一套判据比读数，-selftest
 * 与 -verify 共用这几段。
 */

/* 一段解码结果的逐帧 MD5（亮度在前、色度在后），与 vencprobe_mf.h 记下的逐帧摘要同一口径。本头只交回平面，
   MD5 在这里算，vencprobe_d11.h 因此不依赖探针的 MD5 实现。 */
static void
VpvFrameMd5 (VPD11_FRAME *Fr, uint32_t Width, uint32_t Height)
{
  VPC_MD5 Ctx;
  uint8_t Digest[16];

  VpcMd5Init (&Ctx);
  VpcMd5Update (&Ctx, Fr->Luma, (size_t)Width * (size_t)Height);
  VpcMd5Update (&Ctx, Fr->Chroma, (size_t)Width * (size_t)(Height / 2u));
  VpcMd5Final (&Ctx, Digest);
  VpcMd5Hex (Digest, Fr->Md5Hex);
}

/* 一段向量拼成整段 Annex B：Params（VPS、SPS、PPS）之后接每一帧的 Data（这一帧的片段 NAL，三字节起始码）。
   返回缓冲的所有权给调用方；分配失败时返回 NULL。 */
static uint8_t *
VpSelfTestHevcStream (const VDVH_SEGMENT *Vec, size_t *Bytes)
{
  size_t   Total = Vec->ParamsBytes;
  size_t   Pos   = 0u;
  uint8_t *Buf;
  uint32_t F;

  for (F = 0u; F < Vec->FrameCount; F++) {
    Total += Vec->Frames[F].Bytes;
  }
  Buf = (uint8_t *)malloc ((Total != 0u) ? Total : 1u);
  if (Buf == NULL) {
    return NULL;
  }
  memcpy (Buf, Vec->Params, Vec->ParamsBytes);
  Pos = Vec->ParamsBytes;
  for (F = 0u; F < Vec->FrameCount; F++) {
    memcpy (Buf + Pos, Vec->Frames[F].Data, Vec->Frames[F].Bytes);
    Pos += Vec->Frames[F].Bytes;
  }
  *Bytes = Pos;
  return Buf;
}

/* 一段向量解下来逐帧比 CRC32（裁剪后的 Y 平面与 UV 平面依次算，与向量头的口径相同）。返回 1 = 帧数与逐帧 CRC32
   都与向量相同。帧按解码顺序排：D3D11 的解码把每一帧解进这一帧的输出表面，没有 MFT 那样的重排延迟。 */
static int
VpSelfTestHevcSegment (const VDVH_SEGMENT *Vec, const VPD11_SEGMENT *Got)
{
  uint32_t F;
  int      Ok = 1;
  size_t   LumaBytes   = (size_t)Vec->Width * (size_t)Vec->Height;
  size_t   ChromaBytes = (size_t)Vec->Width * (size_t)(Vec->Height / 2u);

  if (Got->Count != Vec->FrameCount) {
    Info ("selftest %s: the decoder produced %u of %u frame(s)", Vec->Name, (unsigned)Got->Count,
          (unsigned)Vec->FrameCount);
    Ok = 0;
  }
  for (F = 0u; (F < Got->Count) && (F < Vec->FrameCount); F++) {
    const VPD11_FRAME *Fr   = &Got->Frame[F];
    uint32_t           Crc  = 0xFFFFFFFFu;
    uint32_t           Want = Vec->Frames[F].Crc32;

    Crc = VpCrc32 (Crc, Fr->Luma, LumaBytes);
    Crc = VpCrc32 (Crc, Fr->Chroma, ChromaBytes);
    Crc ^= 0xFFFFFFFFu;
    Info ("selftest %s: frame %u (poc %ld) crc=0x%08x want=0x%08x", Vec->Name, (unsigned)F,
          (long)Vec->Frames[F].Poc, (unsigned)Crc, (unsigned)Want);
    if (Crc != Want) {
      Ok = 0;
    }
  }
  return Ok;
}

/* -selftest 的 HEVC 段：解码探针的两段 8 位向量在每一块支持 HEVC Main/NV12 的硬件适配器上各解一遍。本驱动的
   适配器也算（开发板上它可能是唯一的硬件适配器）。10 位一段不做：本程序编不出 10 位的码流，输出缓冲只有 NV12。
   一块这样的适配器都没有时一项 SKIP。 */
static void
VpRunSelfTestHevc (void)
{
  VPV_ADAPTER   Adapters[VPV_MAX_ADAPTERS];
  VPD11         Video[VPV_MAX_ADAPTERS];
  int           Ready[VPV_MAX_ADAPTERS];
  char          Why[640];
  char          Name[128];
  int           OursSeen;
  uint32_t      AdCount;
  uint32_t      Usable = 0u;
  uint32_t      A;
  uint32_t      I;

  memset (Adapters, 0, sizeof (Adapters));
  memset (Video, 0, sizeof (Video));
  memset (Ready, 0, sizeof (Ready));
  AdCount = VpvAdaptersOpen (Adapters, VPV_MAX_ADAPTERS, 1, &OursSeen, "selftest");
  for (A = 0u; A < AdCount; A++) {
    Why[0] = '\0';
    if (Vpd11Open (&Video[A], Adapters[A].Dev, Adapters[A].Ctx, Why, sizeof (Why)) == VPD11_OK) {
      Ready[A] = 1;
      Usable++;
    } else {
      Info ("selftest: adapter %u \"%s\": %s", (unsigned)Adapters[A].Index, Adapters[A].Name, Why);
    }
  }
  if (Usable == 0u) {
    Skip ("selftest_hevc", "no hardware adapter on this machine decodes HEVC Main with NV12 output (the HEVC path "
          "needs one: the system has no HEVC decoder MFT)");
  }
  for (I = 0u; (Usable != 0u) && (I < VDVH_SEGMENT_COUNT); I++) {
    const VDVH_SEGMENT *Vec = &k_vdvh_segments[I];
    uint8_t            *Stream;
    size_t              Bytes = 0u;

    if (Vec->BitDepth != 8u) {
      continue;
    }
    Stream = VpSelfTestHevcStream (Vec, &Bytes);
    if (Stream == NULL) {
      for (A = 0u; A < AdCount; A++) {
        if (Ready[A] != 0) {
          snprintf (Name, sizeof (Name), "selftest_hevc_%s_%u", Vec->Name, (unsigned)Adapters[A].Index);
          Test (Name, 0, "out of memory for the Annex B stream of the vector");
        }
      }
      continue;
    }
    for (A = 0u; A < AdCount; A++) {
      VPD11_SEGMENT Got;
      int            Rc;

      if (Ready[A] == 0) {
        continue;
      }
      snprintf (Name, sizeof (Name), "selftest_hevc_%s_%u", Vec->Name, (unsigned)Adapters[A].Index);
      memset (&Got, 0, sizeof (Got));
      Why[0] = '\0';
      Rc = Vpd11DecodeHevc (&Video[A], Stream, Bytes, &Got, Why, sizeof (Why));
      if (Rc == VPD11_OK) {
        Info ("selftest %s: adapter %u \"%s\": %u frame(s), %ux%u visible", Vec->Name,
              (unsigned)Adapters[A].Index, Adapters[A].Name, (unsigned)Got.Count, (unsigned)Got.Width,
              (unsigned)Got.Height);
        Test (Name, VpSelfTestHevcSegment (Vec, &Got),
              "the frame count or a frame's CRC32 differs from the vector in vdecprobe_hevc_vectors.h (readings above)");
      } else if (Rc == VPD11_UNSUPPORTED) {
        /* 这一块适配器解不了这一段（建不出这个尺寸的解码器、位深不支持）：没有可核对的对象，记 SKIP 并写原因 */
        snprintf (Why, sizeof (Why), "adapter %u \"%s\": %s", (unsigned)Adapters[A].Index, Adapters[A].Name, Why);
        Skip (Name, Why);
      } else {
        snprintf (Why, sizeof (Why), "adapter %u \"%s\": %s", (unsigned)Adapters[A].Index, Adapters[A].Name, Why);
        Test (Name, 0, Why);
      }
      Vpd11FreeSegment (&Got);
    }
    free (Stream);
  }
  for (A = 0u; A < AdCount; A++) {
    if (Ready[A] != 0) {
      Vpd11Close (&Video[A]);
    }
  }
  VpvAdaptersClose (Adapters, AdCount);
}

/* ---- -selftest 的两项 JPEG：库写的头接生成脚本的熵编码段，WIC 解出比 PSNR ---------------------------------------- */

/*
 * 两项各核一张 136x72 的基线 JPEG（vencprobe_jpege_data.h，由 vencprobe_jpege_gen.py 生成，与本函数是两份独立的
 * 实现）：
 *   single：图样 A、Q75、有 APP0、无 DRI，头 624 字节，熵编码段一段（没有 DRI 所以没有 RST）；
 *   parts3：图样 B、Q90、无 APP0、DRI 18，头 616 字节，熵编码段三段（宏块行 2、2、1），非末段以 FF D0、FF D1
 *           结尾，末段不含 EOI。
 *
 * 一项的次序与判据（每项一行 TEST，另一行 INFO 写三个 PSNR 与码流长度；失败行写出是哪一步、期望与实际）：
 *   1. 计划：136x72 是库的小图，venc_jpeg_plan 只给一段；parts3 的三段计划由本函数手工改写（每段两个宏块行、
 *      末段一行，Dri = 宏块宽 x 2，HdrSize 按 venc_jpeg_header_size 重算），改写前先核段行数之和与宏块宽没变。
 *   2. 头：库写的头（venc_jpeg_header）与生成脚本写的头逐字节相同——库与脚本各自实现一次头模板，逐字节相同比
 *      单独核长度更强。
 *   3. 拼接与尾：熵编码段依次接在库写的头之后；"末段 EOI 由硬件写"的推断（VENC_JPEG_HW_WRITES_EOI）为 1 时先补
 *      FF D9（模拟硬件），再一律调 venc_jpeg_trailer（推断不成立、常量为 0 时由它补）。不论常量取哪一值，结果都
 *      只有一个 EOI（VpjMarkers 合格含这一点）。
 *   4. 标记结构（VpjMarkers）：宽高 136x72；single 期望 Rst 0、Dri 0、App0 1；parts3 期望 Rst 2、Dri 18、App0 0。
 *   5. 解码与 PSNR：WIC 的系统 JPEG 解码器解成 Y、Cb、Cr 三个平面（先 DoesSupportTransform 后 CopyPixels，色度
 *      保持 4:2:0），与图样的参照平面（VpjRefPlanes）逐平面比，下限取 VpjFloor（图样 A 45.0；图样 B 136x72 Q90
 *      为 35.3、32.7、32.8）。
 */

typedef struct {
  const char     *Name;                /* TEST 名 */
  uint32_t        Pattern;             /* vencprobe_core.h 的 VPC_PATTERN_* */
  uint32_t        Quality;             /* 质量，与生成脚本同一值 */
  uint32_t        Flags;               /* VENC_JPEG_F_*：有 APP0 为 0、无 APP0 为 F_NO_APP0 */
  uint32_t        Parts;               /* 拼接的段数（计划手工改写后的段数） */
  const uint32_t *Rows;                /* 每段的宏块行数，共 Parts 项；一段时为 NULL（用计划自己的） */
  const uint8_t  *Hdr;                 /* 生成脚本写的头 */
  size_t          HdrBytes;
  const uint8_t  *Ecs[3];              /* 生成脚本的熵编码段，至多三段 */
  size_t          EcsBytes[3];
  uint32_t        WantRst;             /* VpjMarkers 期望的 RST 个数 */
  uint32_t        WantDri;             /* 期望的 DRI 段 Ri 值 */
  uint32_t        WantApp0;            /* 期望有无 APP0 段 */
} VPJ_SELF_CASE;

static const uint32_t k_vpjSelfRows3[3] = { 2u, 2u, 1u };

static const VPJ_SELF_CASE k_vpjSelf[2] = {
  { "jpege-self-single", VPC_PATTERN_A, 75u, 0u, 1u, NULL,
    k_vpjSelfSingleHdr, sizeof (k_vpjSelfSingleHdr),
    { k_vpjSelfSingleEcs }, { sizeof (k_vpjSelfSingleEcs) }, 0u, 0u, 1u },
  { "jpege-self-parts3", VPC_PATTERN_B, 90u, VENC_JPEG_F_NO_APP0, 3u, k_vpjSelfRows3,
    k_vpjSelfParts3Hdr, sizeof (k_vpjSelfParts3Hdr),
    { k_vpjSelfParts3Ecs0, k_vpjSelfParts3Ecs1, k_vpjSelfParts3Ecs2 },
    { sizeof (k_vpjSelfParts3Ecs0), sizeof (k_vpjSelfParts3Ecs1), sizeof (k_vpjSelfParts3Ecs2) },
    2u, 18u, 0u },
};

static void
VpRunSelfTestJpege (void)
{
  uint32_t C;

  for (C = 0u; C < sizeof (k_vpjSelf) / sizeof (k_vpjSelf[0]); C++) {
    const VPJ_SELF_CASE *Sc = &k_vpjSelf[C];
    VENC_JPEG_ERROR      Err;
    VPJ_LAYOUT           Layout;
    VENC_JPEG_CFG        Cfg;
    VENC_JPEG_PLAN       Plan;
    VPJ_PLANES           P;
    VPJ_MARKERS          Mk;
    uint8_t             *Hdr = NULL;
    uint8_t             *Stream = NULL;
    uint8_t             *RefY = NULL;
    uint8_t             *RefCb = NULL;
    uint8_t             *RefCr = NULL;
    char                 Why[640];
    char                 Fail[768];
    size_t               EcsTotal;
    size_t               Total;
    size_t               Off;
    uint32_t             HdrSize;
    uint32_t             Cw;
    uint32_t             Ch;
    uint32_t             Row;
    uint32_t             u;
    double               Psnr[3];
    double               Floor[3];
    int                  Ok;

    memset (&P, 0, sizeof (P));
    memset (&Mk, 0, sizeof (Mk));
    memset (&Err, 0, sizeof (Err));
    Why[0] = '\0';

    /* 输入布局照 -jpege 的取法（VpjCaseLayout）：行距与平面偏移满足库计划的全部规则。 */
    VpjCaseLayout (VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT, VENC_JPEG_IN_NV12, &Layout);
    memset (&Cfg, 0, sizeof (Cfg));
    Cfg.Width        = VPJ_SELF_WIDTH;
    Cfg.Height       = VPJ_SELF_HEIGHT;
    Cfg.Input        = VENC_JPEG_IN_NV12;
    Cfg.Stride       = Layout.Stride;
    Cfg.Plane1Offset = Layout.Plane1Offset;
    Cfg.Plane2Offset = Layout.Plane2Offset;
    Cfg.Rotation     = 0u;
    Cfg.Quality      = Sc->Quality;
    Cfg.MaxParts     = 1u;
    Cfg.Flags        = Sc->Flags;

    memset (&Plan, 0, sizeof (Plan));
    if (venc_jpeg_plan (&Cfg, &Plan, &Err) != VENC_JPEG_OK) {
      snprintf (Why, sizeof (Why), "venc_jpeg_plan rejected the 136x72 configuration: code %u (%s) field %s "
                                   "value %u", Err.Code, venc_jpeg_reason_name (Err.Code),
                (Err.Field != NULL) ? Err.Field : "-", Err.Value);
      Test (Sc->Name, 0, Why);
      continue;
    }
    if (Sc->Parts > 1u) {
      /* 计划的手工改写：库对 136x72 只给一段（小图不分段）。段行数之和仍是计划的宏块行数、宏块宽仍是
         ceil(136/16)，两个前提不成立时改写没有意义，按 FAIL 写出读数。 */
      Row = 0u;
      for (u = 0; u < Sc->Parts; u++) {
        Row += Sc->Rows[u];
      }
      if ((Row != Plan.MbH) || (Plan.MbW != (VPJ_SELF_WIDTH + 15u) / 16u)) {
        snprintf (Why, sizeof (Why), "the plan changed under the hand-written parts: rows sum %u of MbH %u, "
                                     "MbW %u of %u", Row, Plan.MbH, Plan.MbW,
                  (VPJ_SELF_WIDTH + 15u) / 16u);
        Test (Sc->Name, 0, Why);
        continue;
      }
      Plan.Parts = Sc->Parts;
      Row = 0u;
      for (u = 0; u < Sc->Parts; u++) {
        Plan.Rows[u]     = Sc->Rows[u];
        Plan.FirstRow[u] = Row;
        Row += Sc->Rows[u];
      }
      Plan.Dri     = Plan.MbW * Sc->Rows[0];
      Plan.HdrSize = venc_jpeg_header_size (Sc->Flags, Plan.Dri);
    }

    /* 头长先对上，再核逐字节：数据头是生成脚本按同一组参数写出的头。 */
    HdrSize = Plan.HdrSize;
    if (HdrSize != Sc->HdrBytes) {
      snprintf (Why, sizeof (Why), "the plan's header size is %u, the generated data header holds %u",
                HdrSize, (unsigned)Sc->HdrBytes);
      Test (Sc->Name, 0, Why);
      continue;
    }
    Hdr = (uint8_t *)malloc (HdrSize);
    if (Hdr == NULL) {
      Test (Sc->Name, 0, "out of memory for the JFIF header");
      continue;
    }
    if (venc_jpeg_header (&Cfg, &Plan, Hdr, HdrSize) != HdrSize) {
      Test (Sc->Name, 0, "venc_jpeg_header wrote fewer bytes than the plan's HdrSize");
      goto next_case;
    }
    for (Off = 0; Off < (size_t)HdrSize; Off++) {
      if (Hdr[Off] != Sc->Hdr[Off]) {
        snprintf (Why, sizeof (Why), "the header the library wrote differs from vencprobe_jpege_data.h at "
                                     "offset %u (library 0x%02X, data header 0x%02X)", (unsigned)Off,
                  (unsigned)Hdr[Off], (unsigned)Sc->Hdr[Off]);
        Test (Sc->Name, 0, Why);
        goto next_case;
      }
    }

    /* 拼接：库写的头 + 生成脚本的各段熵编码段；末段按"末段 EOI 由硬件写"补 EOI，再调 venc_jpeg_trailer
       （常量为 0 时它写 FF D9，为 1 时什么都不写）。两种取值下结果都恰好一个 EOI。 */
    EcsTotal = 0;
    for (u = 0; u < Sc->Parts; u++) {
      EcsTotal += Sc->EcsBytes[u];
    }
    Total = (size_t)HdrSize + EcsTotal + 8u;   /* EOI 两字节加少量余量 */
    Stream = (uint8_t *)malloc (Total);
    if (Stream == NULL) {
      Test (Sc->Name, 0, "out of memory for the stream");
      goto next_case;
    }
    memcpy (Stream, Hdr, HdrSize);
    Off = HdrSize;
    for (u = 0; u < Sc->Parts; u++) {
      memcpy (Stream + Off, Sc->Ecs[u], Sc->EcsBytes[u]);
      Off += Sc->EcsBytes[u];
    }
    if (VENC_JPEG_HW_WRITES_EOI != 0u) {
      Stream[Off]      = 0xFFu;
      Stream[Off + 1u] = 0xD9u;
      Off += 2u;
    }
    Off += venc_jpeg_trailer (Stream + Off, (uint32_t)(Total - Off));

    /* 标记结构：合格之外还要宽高与 RST、DRI、APP0 都等于期望。 */
    if (VpjMarkers (Stream, Off, &Mk) != 1) {
      snprintf (Fail, sizeof (Fail), "VpjMarkers: %s", Mk.Why);
      Test (Sc->Name, 0, Fail);
      goto next_case;
    }
    if ((Mk.W != VPJ_SELF_WIDTH) || (Mk.H != VPJ_SELF_HEIGHT) || (Mk.Rst != Sc->WantRst) ||
        (Mk.Dri != Sc->WantDri) || (Mk.App0 != Sc->WantApp0)) {
      snprintf (Fail, sizeof (Fail), "VpjMarkers readings differ: expected w %u h %u rst %u dri %u app0 %u, "
                                     "got w %u h %u rst %u dri %u app0 %u", VPJ_SELF_WIDTH,
                VPJ_SELF_HEIGHT, Sc->WantRst, Sc->WantDri, Sc->WantApp0, Mk.W, Mk.H, Mk.Rst, Mk.Dri,
                Mk.App0);
      Test (Sc->Name, 0, Fail);
      goto next_case;
    }

    /* WIC 平面解码：尺寸必须是亮度 136x72、色度 68x36。 */
    if (VpjWicDecode (Stream, Off, &P, Why, sizeof (Why)) != 1) {
      snprintf (Fail, sizeof (Fail), "VpjWicDecode: %s", Why);
      Test (Sc->Name, 0, Fail);
      goto next_case;
    }
    Cw = (VPJ_SELF_WIDTH + 1u) / 2u;
    Ch = (VPJ_SELF_HEIGHT + 1u) / 2u;
    if ((P.W != VPJ_SELF_WIDTH) || (P.H != VPJ_SELF_HEIGHT) || (P.CbW != Cw) || (P.CbH != Ch)) {
      snprintf (Fail, sizeof (Fail), "VpjWicDecode returned planes %ux%u %ux%u, expected %ux%u and two of "
                                     "%ux%u", P.W, P.H, P.CbW, P.CbH, VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT, Cw, Ch);
      Test (Sc->Name, 0, Fail);
      goto next_case;
    }

    /* 参照平面与逐平面 PSNR。 */
    RefY  = (uint8_t *)malloc ((size_t)VPJ_SELF_WIDTH * VPJ_SELF_HEIGHT);
    RefCb = (uint8_t *)malloc ((size_t)Cw * Ch);
    RefCr = (uint8_t *)malloc ((size_t)Cw * Ch);
    if ((RefY == NULL) || (RefCb == NULL) || (RefCr == NULL)) {
      Test (Sc->Name, 0, "out of memory for the reference planes");
      goto next_case;
    }
    VpjRefPlanes (Sc->Pattern, VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT, VENC_JPEG_IN_NV12, RefY, RefCb, RefCr,
                  NULL);
    Psnr[0] = VpcPsnr (RefY, VPJ_SELF_WIDTH, P.Y, P.W, VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT);
    Psnr[1] = VpcPsnr (RefCb, Cw, P.Cb, P.CbW, Cw, Ch);
    Psnr[2] = VpcPsnr (RefCr, Cw, P.Cr, P.CbW, Cw, Ch);
    for (u = 0; u < 3u; u++) {
      Floor[u] = VpjFloor (Sc->Pattern, VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT, Sc->Quality, u, 0);
      if (Floor[u] < 0.0) {
        snprintf (Fail, sizeof (Fail), "no PSNR floor for pattern %u %ux%u Q%u plane %u",
                  (unsigned)Sc->Pattern, VPJ_SELF_WIDTH, VPJ_SELF_HEIGHT, Sc->Quality, (unsigned)u);
        Test (Sc->Name, 0, Fail);
        goto next_case;
      }
    }
    Ok = (Psnr[0] >= Floor[0]) && (Psnr[1] >= Floor[1]) && (Psnr[2] >= Floor[2]);
    if (Ok != 0) {
      Info ("selftest %s: bytes %u psnr Y %.2f Cb %.2f Cr %.2f (floor %.1f %.1f %.1f)", Sc->Name,
            (unsigned)Off, Psnr[0], Psnr[1], Psnr[2], Floor[0], Floor[1], Floor[2]);
      Test (Sc->Name, 1, NULL);
    } else {
      snprintf (Fail, sizeof (Fail), "PSNR Y %.2f Cb %.2f Cr %.2f is below the floor %.1f %.1f %.1f "
                                     "(readings above)", Psnr[0], Psnr[1], Psnr[2], Floor[0], Floor[1],
                Floor[2]);
      Test (Sc->Name, 0, Fail);
    }

  next_case:
    VpjPlanesFree (&P);
    free (RefY);
    free (RefCb);
    free (RefCr);
    free (Stream);
    free (Hdr);
  }
}

/* 一段 HEVC 的一份解码结果与 .md5 的记录比：帧数必须相等。记录里有 MD5 与 PSNR（-save 时解过码）时按 H.264 一支
   的同一套逐帧比；记录里没有（VpcRecordDecoded 为 0：md5 是 32 个 0、三个 psnr 是 0.00）时改按 .yuv 源图样逐帧
   算三个 PSNR，与 VpcPsnrFloor(Pattern, QP) 的下限比。返回 1 = 都对。 */
static int
VpvHevcPiece (const char *Name, const char *Tag, const VPV_LOAD *L, uint32_t Pattern, const VPD11_SEGMENT *Got,
              char *Why, size_t Cap)
{
  uint32_t I;
  int      Ok = 1;

  if (Got->Count != L->Count) {
    snprintf (Why, Cap, "%s: the decoder produced %u of %u frame(s) of %s", Tag, (unsigned)Got->Count,
              (unsigned)L->Count, Name);
    return 0;
  }
  for (I = 0u; I < L->Count; I++) {
    const VPD11_FRAME    *Fr   = &Got->Frame[I];
    const VPC_PLAN_FRAME *Plan = &L->Frame[I];
    const VPC_READING    *R    = &L->Rec[I];
    VPMF_FRAME            View;
    double                Y = -1.0;
    double                U = -1.0;
    double                V = -1.0;

    /* 交给 VpvFramePsnr：与 MF 解出的帧同一形状，PSNR 的算法只写一份 */
    memset (&View, 0, sizeof (View));
    View.Luma   = Fr->Luma;
    View.Chroma = Fr->Chroma;
    memcpy (View.Md5Hex, Fr->Md5Hex, sizeof (View.Md5Hex));
    VpvFramePsnr (Plan->Width, Plan->Height, L->Src + L->SrcOff[I], &View, &Y, &U, &V);
    if (VpcRecordDecoded (R) != 0) {
      Info ("verify %s frame %u %s: md5 %s, psnr y %.2f u %.2f v %.2f (recorded y %.2f u %.2f v %.2f)", Name, I, Tag,
            Fr->Md5Hex, Y, U, V, R->PsnrY, R->PsnrU, R->PsnrV);
      if (strcmp (Fr->Md5Hex, R->Md5) != 0) {
        snprintf (Why, Cap, "%s: frame %u decodes to md5 %s, the recorded value is %s", Tag, I, Fr->Md5Hex, R->Md5);
        Ok = 0;
      } else if ((fabs (Y - R->PsnrY) > VPV_PSNR_TOL) || (fabs (U - R->PsnrU) > VPV_PSNR_TOL) ||
                 (fabs (V - R->PsnrV) > VPV_PSNR_TOL)) {
        snprintf (Why, Cap, "%s: frame %u gives psnr y %.2f u %.2f v %.2f, the recorded values are y %.2f u %.2f "
                  "v %.2f", Tag, I, Y, U, V, R->PsnrY, R->PsnrU, R->PsnrV);
        Ok = 0;
      }
    } else {
      double Floor = VpcPsnrFloor (Pattern, Plan->Qp);

      Info ("verify %s frame %u %s: md5 %s, psnr y %.2f u %.2f v %.2f (floor %.2f: the record has no md5 and no "
            "psnr, -h265e -save does not decode)", Name, I, Tag, Fr->Md5Hex, Y, U, V, Floor);
      if ((Y < Floor) || (U < Floor) || (V < Floor)) {
        snprintf (Why, Cap, "%s: frame %u gives psnr y %.2f u %.2f v %.2f at qp %u, the floor is %.2f on every plane",
                  Tag, I, Y, U, V, (unsigned)Plan->Qp, Floor);
        Ok = 0;
      }
    }
    if (Ok == 0) {
      break;
    }
  }
  return Ok;
}

/*
 * -verify 的 HEVC 段：按 HEVC 的段表找 <段名>.265，用每一块硬件适配器的 D3D11 HEVC 解码器各解一遍，逐帧判帧数、
 * PSNR 与 MD5。目录里一个 .265 都没有时写一行 INFO、不判（板上只编过 H.264 的目录就是这样）；有一部分缺文件时
 * 缺的段判 FAIL 并写出缺的文件名（照 VpvLoad 的规则）。没有可用适配器时每段 SKIP。开发板上只有本驱动的适配器，
 * 它解不了 HEVC 时同样按 SKIP，不把解码器的欠缺算到编码头上。
 */
static void
VpvVerifyHevc (const char *Dir, VPV_ADAPTER *Adapters, uint32_t AdCount)
{
  VPC_PLAN_SEGMENT Segs[VPC_H265_SEG_MAX];
  char             Path[512];
  char             Why[768];
  char             Line[896];
  char             Name[128];
  char             Tag[32];
  char             FirstTag[32];
  char             First[VPC_SEG_MAX_FRAMES][33];
  uint32_t         Count;
  uint32_t         Present = 0u;
  uint32_t         FirstCount = 0u;
  uint32_t         S;
  uint32_t         A;
  uint32_t         I;

  FirstTag[0] = '\0';
  Count = VpcH265SegmentPlan (Segs, VPC_H265_SEG_MAX);
  if (Count == 0u) {
    Info ("verify: the HEVC segment plan could not be built: the HEVC segments are not checked");
    return;
  }
  for (S = 0u; S < Count; S++) {
    snprintf (Path, sizeof (Path), "%s\\%s.265", Dir, Segs[S].Name);
    if (GetFileAttributesA (Path) != INVALID_FILE_ATTRIBUTES) {
      Present++;
    }
  }
  if (Present == 0u) {
    Info ("verify: %s holds no file of the %u HEVC segment(s): the HEVC segments are not checked (they need -h265e "
          "-save <dir> on the board)", Dir, (unsigned)Count);
    return;
  }

  for (S = 0u; S < Count; S++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[S];
    VPV_LOAD                L;

    memset (&L, 0, sizeof (L));
    snprintf (Name, sizeof (Name), "verify-%s", Seg->Name);
    if (VpvLoad (Dir, Seg, &L, ".265", "-h265e", Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      VpvLoadFree (&L);
      continue;
    }
    if (AdCount == 0u) {
      Skip (Name, "no hardware adapter is used on this machine and the HEVC code needs one: the system has no HEVC "
            "decoder MFT");
      VpvLoadFree (&L);
      continue;
    }
    FirstCount = 0u;
    for (A = 0u; A < AdCount; A++) {
      VPD11         Video;
      VPD11_SEGMENT Got;
      int           Rc;
      int           Ok;

      snprintf (Name, sizeof (Name), "verify-%s-hw%u", Seg->Name, (unsigned)Adapters[A].Index);
      snprintf (Tag, sizeof (Tag), "hw%u", (unsigned)Adapters[A].Index);
      memset (&Got, 0, sizeof (Got));
      Why[0] = '\0';
      Rc = Vpd11Open (&Video, Adapters[A].Dev, Adapters[A].Ctx, Why, sizeof (Why));
      if (Rc != VPD11_OK) {
        snprintf (Line, sizeof (Line), "adapter %u \"%s\": %s", (unsigned)Adapters[A].Index, Adapters[A].Name, Why);
        Skip (Name, Line);
        continue;
      }
      Rc = Vpd11DecodeHevc (&Video, L.Stream, L.StreamBytes, &Got, Why, sizeof (Why));
      if (Rc != VPD11_OK) {
        snprintf (Line, sizeof (Line), "adapter %u \"%s\": %s", (unsigned)Adapters[A].Index, Adapters[A].Name, Why);
        if (Rc == VPD11_UNSUPPORTED) {
          Skip (Name, Line);
        } else {
          Test (Name, 0, Line);
        }
        Vpd11FreeSegment (&Got);
        Vpd11Close (&Video);
        continue;
      }
      for (I = 0u; I < Got.Count; I++) {
        VpvFrameMd5 (&Got.Frame[I], Got.Width, Got.Height);
      }
      Ok = VpvHevcPiece (Seg->Name, Tag, &L, Seg->Pattern, &Got, Why, sizeof (Why));
      /* 逐帧 MD5 与第一块解出来的适配器对照：只记录，不作判据（两块显卡的 D3D11 HEVC 解码器应逐位相同） */
      if (FirstCount != 0u) {
        for (I = 0u; (I < Got.Count) && (I < FirstCount); I++) {
          Info ("verify %s frame %u: %s md5 %s, %s md5 %s (%s)", Seg->Name, (unsigned)I, Tag, Got.Frame[I].Md5Hex,
                FirstTag, First[I], (strcmp (Got.Frame[I].Md5Hex, First[I]) == 0) ? "the same" : "different");
        }
      } else {
        FirstCount = (Got.Count < VPC_SEG_MAX_FRAMES) ? Got.Count : VPC_SEG_MAX_FRAMES;
        for (I = 0u; I < FirstCount; I++) {
          memcpy (First[I], Got.Frame[I].Md5Hex, sizeof (First[I]));
        }
        snprintf (FirstTag, sizeof (FirstTag), "%s", Tag);
      }
      Test (Name, Ok, Why);
      Vpd11FreeSegment (&Got);
      Vpd11Close (&Video);
    }
    VpvLoadFree (&L);
  }
}

/* 一段用一档解码器解一遍：逐拍解、逐拍判，第一拍不符就停。拍按 .md5 记下的尺寸切，不由段表取：目录可以是
   别的构建写下的。Pattern 是段表里这一段的图样（定 PSNR 下限），SwMd5 见 VpvPiece。返回 1 = 每一帧都对。 */
static int
VpvSegmentWith (VPMF_DEC *D, const char *Name, const VPV_LOAD *L, uint32_t Pattern, const char *Tag,
                char (*SwMd5)[33], char *Why, size_t Cap)
{
  uint32_t First = 0u;

  while (First < L->Count) {
    uint32_t End = VpcPieceEnd (L->Frame, L->Count, First);

    if (VpvPiece (D, Name, L, Pattern, First, End, Tag, SwMd5, Why, Cap) == 0) {
      return 0;
    }
    First = End;
  }
  return 1;
}

/*
 * 一组 -verify：读 -save 的三份文件，用软件模式与每一块硬件适配器各解一遍。MEDIA FOUNDATION 起不来时只有
 * verify-mf 一项 FAIL、其余各写 SKIP。-hw 时多一项 verify-hw：本驱动的适配器找到了才算过；逐段的 -hw<n> 才解。
 * 没有本驱动适配器的机器（电脑）另有 verify-hw-decoders：至少一块硬件适配器解过全部段并都相同。
 */
static void
VpRunVerify (const char *Dir, int HwFlag)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  VPV_ADAPTER      Adapters[VPV_MAX_ADAPTERS];
  HRESULT          hr;
  int              ComInit = 0;
  int              MfInit = 0;
  int              OursSeen = 0;
  int              Ok = 1;
  uint32_t         Count;
  uint32_t         AdCount = 0u;
  uint32_t         S;
  uint32_t         A;
  int              SegOk;
  char             Why[640];
  char             Name[96];
  char             Tag[32];
  static char      SwMd5[VPC_SEG_MAX_FRAMES][33];   /* 本段软件解码的逐帧 MD5，见 VpvPiece */

  memset (Adapters, 0, sizeof (Adapters));
  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test ("verify-mf", 0, "the segment plan could not be built");
    return;
  }

  hr = CoInitializeEx (NULL, COINIT_MULTITHREADED);
  if (SUCCEEDED (hr)) {
    ComInit = 1;
  } else if (hr != RPC_E_CHANGED_MODE) {
    Info ("verify: CoInitializeEx(COINIT_MULTITHREADED) failed hr=0x%08lx", (unsigned long)hr);
    Ok = 0;
  }
  if (Ok != 0) {
    hr = MFStartup (MF_VERSION, MFSTARTUP_FULL);
    if (FAILED (hr)) {
      Info ("verify: MFStartup failed hr=0x%08lx", (unsigned long)hr);
      Ok = 0;
    } else {
      MfInit = 1;
    }
  }
  Test ("verify-mf", Ok, "the MF H.264 decoder cannot be used here (see the INFO line above): no stream can be decoded");
  if (Ok == 0) {
    for (S = 0u; S < Count; S++) {
      snprintf (Name, sizeof (Name), "verify-%s-sw", Segs[S].Name);
      Skip (Name, "Media Foundation did not start, so no stream can be decoded");
    }
    if (HwFlag != 0) {
      Skip ("verify-hw", "Media Foundation did not start, so no adapter can be used");
    }
    /* HEVC 不经 MF：这一段照开适配器、照判，不因 MEDIA FOUNDATION 起不来而少一项 */
    AdCount = VpvAdaptersOpen (Adapters, VPV_MAX_ADAPTERS, HwFlag, &OursSeen, "verify");
    VpvVerifyHevc (Dir, Adapters, AdCount);
    VpvAdaptersClose (Adapters, AdCount);
    return;
  }

  AdCount = VpvAdaptersOpen (Adapters, VPV_MAX_ADAPTERS, HwFlag, &OursSeen, "verify");
  if (HwFlag != 0) {
    Test ("verify-hw", OursSeen,
          "no DXGI adapter answers the QKGR identity block (the driver is not installed or not running), so -hw has no "
          "adapter of this driver to decode with");
  }
  if (AdCount == 0u) {
    Info ("verify: no hardware adapter is used: only the software decoder runs on this machine");
  }

  for (S = 0u; S < Count; S++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[S];
    VPV_LOAD               L;
    VPMF_DEC               D;
    const char            *Why2 = NULL;
    int                    NoDecoder = 0;

    memset (&L, 0, sizeof (L));
    memset (SwMd5, 0, sizeof (SwMd5));
    snprintf (Name, sizeof (Name), "verify-%s-sw", Seg->Name);
    if (VpvLoad (Dir, Seg, &L, ".264", "-h264e", Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      VpvLoadFree (&L);
      continue;
    }

    /* 软件模式：不交设备管理器，解码器在系统内存里解 */
    hr = VpmfOpen (&D, 0, NULL, NULL, &Why2, &NoDecoder);
    if (FAILED (hr)) {
      snprintf (Why, sizeof (Why), "%s (hr=0x%08lX)", (Why2 != NULL) ? Why2 : "VpmfOpen failed", (unsigned long)hr);
      if (NoDecoder != 0) {
        Skip (Name, Why);
      } else {
        Test (Name, 0, Why);
      }
    } else {
      Why[0] = '\0';
      Test (Name, VpvSegmentWith (&D, Seg->Name, &L, Seg->Pattern, "sw", SwMd5, Why, sizeof (Why)), Why);
      VpmfClose (&D);
    }

    /* 每一块硬件适配器：交入它的 D3D11 设备，解码器在这块设备上解 */
    for (A = 0u; A < AdCount; A++) {
      snprintf (Name, sizeof (Name), "verify-%s-hw%u", Seg->Name, (unsigned)Adapters[A].Index);
      snprintf (Tag, sizeof (Tag), "hw%u", (unsigned)Adapters[A].Index);
      hr = VpmfOpen (&D, 1, Adapters[A].Dev, Adapters[A].Ctx, &Why2, &NoDecoder);
      if (FAILED (hr)) {
        snprintf (Why, sizeof (Why), "%s \"%s\": %s (hr=0x%08lX)", Tag, Adapters[A].Name,
                  (Why2 != NULL) ? Why2 : "VpmfOpen failed", (unsigned long)hr);
        if (NoDecoder != 0) {
          Skip (Name, Why);
        } else {
          Test (Name, 0, Why);
        }
        Adapters[A].NotPass++;
        continue;
      }
      Why[0] = '\0';
      SegOk = VpvSegmentWith (&D, Seg->Name, &L, Seg->Pattern, Tag, SwMd5, Why, sizeof (Why));
      Test (Name, SegOk, Why);
      if (SegOk != 0) {
        Adapters[A].Pass++;
      } else {
        Adapters[A].NotPass++;
      }
      VpmfClose (&D);
    }
    VpvLoadFree (&L);
  }

  /* HEVC 的段：不写这里，另在下面用 D3D11 的解码器判；先解 H.264 的七段，输出行的次序因此不变。 */
  VpvVerifyHevc (Dir, Adapters, AdCount);

  /* 电脑上（没有本驱动的适配器）三方互证要求至少一块硬件解码器真的解过：它解的每一段都通过（输出纹理带
     D3D11_BIND_DECODER、MD5 与 PSNR 相同）。一块都没有时只剩软件解码一个实现，判失败。开发板上只有软件一档，
     不要求。 */
  if (OursSeen == 0) {
    uint32_t Decoders = 0u;

    for (A = 0u; A < AdCount; A++) {
      Info ("verify: adapter %u \"%s\": %u segment(s) decoded and matched, %u not", (unsigned)Adapters[A].Index,
            Adapters[A].Name, Adapters[A].Pass, Adapters[A].NotPass);
      if ((Adapters[A].Pass != 0u) && (Adapters[A].NotPass == 0u)) {
        Decoders++;
      }
    }
    snprintf (Why, sizeof (Why), "%u hardware adapter(s) were used and none decoded every segment on the adapter (see "
              "the INFO lines above): the stream is checked by the software decoder alone, not by three independent "
              "decoders", (unsigned)AdCount);
    Test ("verify-hw-decoders", (Decoders != 0u) ? 1 : 0, Why);
    if (Decoders != 0u) {
      Info ("verify: %u hardware decoder(s) decoded every segment", (unsigned)Decoders);
    }
  }

  VpvAdaptersClose (Adapters, AdCount);
  if (MfInit != 0) {
    (void)MFShutdown ();
  }
  if (ComInit != 0) {
    CoUninitialize ();
  }
}

/* ---- -dump：固定假地址、不碰 GPU --------------------------------------------------------------------------------- */

/* 假地址从 0x20000000 起（在开发板预留区之外、0xFFE00000 之下），预留区按开发板实测的 [0x200000, 0x10200000)
   交给库核对地址。每块之间按 4 KiB 对齐。 */
#define VPH_DUMP_BASE       0x20000000ull
#define VPH_DUMP_RESV_START 0x200000ull
#define VPH_DUMP_RESV_SIZE  0x10000000ull

/* 一段在假地址上的七块：按这一段里最大的那一帧摆放，返回 1 = 地址都在上限之下。 */
static int
VphDumpPlaces (const VPC_PLAN_SEGMENT *Seg, const VPH_BLOCKS *Sizes, VPH_PLACES *P, uint8_t **StreamCpu, char *Why,
               size_t Cap)
{
  uint64_t Cursor = VPH_DUMP_BASE;

  memset (P, 0, sizeof (*P));
  *StreamCpu = NULL;
  P->Src = Cursor;
  Cursor += VphAlignUp (Sizes->SrcBytes, VPK_PAGE_BYTES);
  P->Stream = Cursor;
  P->StreamCap = (uint32_t)Sizes->StreamBytes;
  Cursor += VphAlignUp (Sizes->StreamBytes, VPK_PAGE_BYTES);
  P->Recn[0] = Cursor;
  Cursor += VphAlignUp (Sizes->RecnBytes, VPK_PAGE_BYTES);
  P->Recn[1] = Cursor;
  Cursor += VphAlignUp (Sizes->RecnBytes, VPK_PAGE_BYTES);
  P->Thumb[0] = Cursor;
  Cursor += VphAlignUp (Sizes->ThumbBytes, VPK_PAGE_BYTES);
  P->Thumb[1] = Cursor;
  Cursor += VphAlignUp (Sizes->ThumbBytes, VPK_PAGE_BYTES);
  if (Cursor >= VPK_TOP_ADDRESS) {
    snprintf (Why, Cap, "%s: the fake addresses run past 0xFFE00000", Seg->Name);
    return 0;
  }
  *StreamCpu = (uint8_t *)calloc (1u, (size_t)P->StreamCap);
  if (*StreamCpu == NULL) {
    snprintf (Why, Cap, "%s: calloc(%u) failed for the CPU side of the stream buffer", Seg->Name, P->StreamCap);
    return 0;
  }
  P->StreamCpu = *StreamCpu;
  return 1;
}

/* 一帧的写表逐条打印（-regs）：行形与解码探针的 entry 行相同，比较器按同一行读入，不另写一种。 */
static void
VphDumpEntries (const char *Seg, uint32_t Frame, const RKG_VID_REG_ENTRY *Entry, uint32_t Count)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Seg, Frame, I,
            (unsigned)Entry[I].Reg, (unsigned)Entry[I].Flags, (unsigned)Entry[I].Value);
  }
}

/* HEVC 一组（-h265e）与 -dump 的 HEVC 段。放在这里是因为它用到上面的分配、提交、护栏、-save 与假地址这几组
   辅助函数，而 -dump 的 HEVC 段又由下面的 VpRunDump 调用；照解码探针按格式各写一个头、由主文件包含的做法。 */
#include "vencprobe_h265.h"

/* -rdump 一组（ROI 段的写表、块图与两块配置块）。排在 HEVC 的头之后：两种格式各一份，用上面这一节的假地址
   （VphDumpPlaces、Vph265DumpPlaces）与逐条写表的打印（VphDumpEntries）。 */
#include "vencprobe_roi.h"

/* 两核组（-mcore）：两台设备、两次交替运行。用上面的分配、写表、提交两半与库的判定，排在 H.264 各组之后。 */
#include "vencprobe_mcore.h"

/* 码率组（-rc）：用上面两种格式的分配、提交、护栏与结果环的辅助函数，所以排在 vencprobe_h265.h 之后。 */
#include "vencprobe_rc.h"

/* JPEG 各组（-jpege 起）：四核的设备层与单核组。用上面的 Test、Info、Skip、vencprobe_jpege.h 的纯逻辑、
   vencprobe_wic.h 的解码与 vencprobe_kmt.h 的设备辅助，排在两核与码率各组之后。 */
#include "vencprobe_jpege_run.h"

/* C 数组里的十六进制字节，每行 16 个。 */
static void
VphCBytes (FILE *F, const uint8_t *Data, size_t Bytes, const char *Indent)
{
  size_t I;

  for (I = 0u; I < Bytes; I++) {
    if ((I % 16u) == 0u) {
      (void)fprintf (F, "%s", Indent);
    }
    (void)fprintf (F, "0x%02X%s", (unsigned)Data[I], (I + 1u == Bytes) ? "" : ",");
    if (((I + 1u) % 16u) == 0u) {
      (void)fprintf (F, "\n");
    }
  }
  if ((Bytes % 16u) != 0u) {
    (void)fprintf (F, "\n");
  }
}

/*
 * -dump -c：把首段（base_176x144）的 IDR 与第一个 P 帧的输入、写表、参数集与库的可写区段表写成 C 数组，供
 * 真实输入互证用：用这些输入重建库的输入并逐字节核对写表。
 */
static void
VphDumpWriteC (FILE *F, const VPC_PLAN_SEGMENT *Seg, const VPH_PLACES *P, const VENC_H264_LAYOUT *Layout,
               const VENC_H264_LAYOUT *Layout0, const VENC_H264_PS *Ps, const uint32_t *Seq,
               const uint8_t Table[2][VENC_WTAB_PRIV_SIZE], const uint8_t SpsPps[2][VPH_PS_BUF],
               const uint32_t HeaderLen[2], const uint32_t Entries[2], const uint32_t Addresses[2])
{
  uint32_t I;

  (void)fprintf (F, "#define VENC_DUMP_FRAME_COUNT %uu\n", 2u);
  (void)fprintf (F, "#define VENC_DUMP_TABLE_BYTES %uu\n", (unsigned)VENC_WTAB_PRIV_SIZE);
  (void)fprintf (F, "#define VENC_DUMP_SPSPPS_BYTES %uu\n", (unsigned)VPH_PS_BUF);
  (void)fprintf (F, "\nstatic const uint32_t k_venc_dump_width = %uu;\n", Layout0->Width);
  (void)fprintf (F, "static const uint32_t k_venc_dump_height = %uu;\n", Layout0->Height);
  (void)fprintf (F, "static const uint32_t k_venc_dump_profile = %uu;\n", Seg->Profile);
  (void)fprintf (F, "static const uint32_t k_venc_dump_qp = %uu;\n", Seg->Frame[0].Qp);
  (void)fprintf (F, "static const uint32_t k_venc_dump_stride = %uu;\n", Layout0->StrideY);
  (void)fprintf (F, "static const uint32_t k_venc_dump_stream_cap = %uu;\n", (unsigned)P->StreamCap);
  (void)fprintf (F, "static const uint32_t k_venc_dump_resv_start = 0x%08Xu;\n", (unsigned)VPH_DUMP_RESV_START);
  (void)fprintf (F, "static const uint32_t k_venc_dump_resv_size = 0x%08Xu;\n", (unsigned)VPH_DUMP_RESV_SIZE);
  (void)fprintf (F, "static const uint32_t k_venc_dump_frame_type[] = {");
  for (I = 0u; I < 2u; I++) {
    (void)fprintf (F, " %uu%s", Seg->Frame[I].FrameType, (I == 1u) ? "" : ",");
  }
  (void)fprintf (F, " };\n");
  (void)fprintf (F, "static const uint32_t k_venc_dump_deblock[] = { 0u, 0u };\n");
  (void)fprintf (F, "static const uint32_t k_venc_dump_src[] = { 0x%08Xu, 0x%08Xu };\n", (unsigned)P->Src,
                 (unsigned)(P->Src + Layout0->ChromaStart));
  (void)fprintf (F, "static const uint32_t k_venc_dump_stream[] = { 0x%08Xu, 0x%08Xu };\n", (unsigned)P->Stream,
                 (unsigned)P->Stream);
  (void)fprintf (F, "static const uint32_t k_venc_dump_recn[][2] = { { 0x%08Xu, 0x%08Xu }, { 0x%08Xu, 0x%08Xu } };\n",
                 (unsigned)P->Recn[0], (unsigned)P->Recn[1], (unsigned)P->Recn[0], (unsigned)P->Recn[1]);
  (void)fprintf (F, "static const uint32_t k_venc_dump_thumb[][2] = { { 0x%08Xu, 0x%08Xu }, { 0x%08Xu, 0x%08Xu } };\n",
                 (unsigned)P->Thumb[0], (unsigned)P->Thumb[1], (unsigned)P->Thumb[0], (unsigned)P->Thumb[1]);
  (void)fprintf (F, "static const uint32_t k_venc_dump_seq[][5] = {\n");
  for (I = 0u; I < 2u * 5u; I += 5u) {
    (void)fprintf (F, "  { %uu, %uu, %uu, %uu, %uu }%s\n", Seq[I], Seq[I + 1u], Seq[I + 2u], Seq[I + 3u],
                   Seq[I + 4u], (I + 5u >= 10u) ? "" : ",");
  }
  (void)fprintf (F, "};\n");
  (void)fprintf (F, "static const uint32_t k_venc_dump_header_len[] = { %uu, %uu };\n", HeaderLen[0], HeaderLen[1]);
  (void)fprintf (F, "static const uint32_t k_venc_dump_entries[] = { %uu, %uu };\n", Entries[0], Entries[1]);
  (void)fprintf (F, "static const uint32_t k_venc_dump_addresses[] = { %uu, %uu };\n", Addresses[0], Addresses[1]);
  (void)fprintf (F, "static const uint32_t k_venc_dump_level = %uu;\n", Ps->LevelIdc);

  (void)fprintf (F, "\n/* 库的可写区段表：每项是 { 起点, 终点 }，区内每个 4 字节偏移都可写。 */\n");
  (void)fprintf (F, "static const uint16_t k_venc_dump_writable[][2] = {\n");
  for (I = 0u; I < venc_wtab_segment_count (); I++) {
    uint16_t First = 0u;
    uint16_t Last = 0u;

    (void)venc_wtab_segment (I, &First, &Last);
    (void)fprintf (F, "  { 0x%03X, 0x%03X },\n", (unsigned)First, (unsigned)Last);
  }
  (void)fprintf (F, "};\n");
  (void)fprintf (F, "static const uint32_t k_venc_dump_writable_count = %uu;\n", venc_wtab_writable_count ());
  (void)fprintf (F, "static const uint16_t k_venc_dump_address_table[] = {");
  for (I = 0u; I < venc_wtab_address_count (); I++) {
    (void)fprintf (F, " 0x%03X%s", (unsigned)venc_wtab_address (I),
                   (I + 1u == venc_wtab_address_count ()) ? "" : ",");
  }
  (void)fprintf (F, " };\n");

  (void)fprintf (F, "\nstatic const uint8_t k_venc_dump_spspps[][VENC_DUMP_SPSPPS_BYTES] = {\n");
  for (I = 0u; I < 2u; I++) {
    (void)fprintf (F, "  { /* frame %u */\n", I);
    VphCBytes (F, SpsPps[I], VPH_PS_BUF, "    ");
    (void)fprintf (F, "  },\n");
  }
  (void)fprintf (F, "};\n");

  (void)fprintf (F, "\nstatic const uint8_t k_venc_dump_table[][VENC_DUMP_TABLE_BYTES] = {\n");
  for (I = 0u; I < 2u; I++) {
    (void)fprintf (F, "  { /* frame %u */\n", I);
    VphCBytes (F, Table[I], VENC_WTAB_PRIV_SIZE, "    ");
    (void)fprintf (F, "  },\n");
  }
  (void)fprintf (F, "};\n");
  (void)fprintf (F, "/* 每帧的布局与地址：%u 字节的 NV12 输入、%u 字节的码流缓冲、两份 %u 字节的重建帧。 */\n",
                 (unsigned)Layout0->InputSize, (unsigned)P->StreamCap, (unsigned)Layout->RecnSize);
}

/* 一整组 -dump：七段各按固定的假地址调库出写表，打印每段每帧的配置、参数集与写表条数；再按同一份假地址打
   HEVC 的六段（vencprobe_h265.h 的 Vph265DumpRun）。C 非空时另把 H.264 首段的前两帧写成数组（HEVC 不进
   -c：那两份数据头是 H.264 写表的互证）。Regs 非 0 时每帧在条数行之后逐条打印写表。 */
static void
VpRunDump (const char *CFile, int Regs)
{
  VPC_PLAN_SEGMENT Segs[VPC_SEG_MAX];
  VENC_H264_LAYOUT Layout[VPC_SEG_MAX_FRAMES];
  VPH_BLOCKS       Sizes;
  VPH_STATE       *S = &g_vphState;
  uint8_t          Table[2][VENC_WTAB_PRIV_SIZE];
  uint8_t          SpsPps[2][VPH_PS_BUF];
  uint32_t         HeaderLen[2];
  uint32_t         Entries[2];
  uint32_t         Addresses[2];
  uint32_t         Seq[10];
  VENC_H264_PS     PsFirst;
  char             Why[640];
  FILE            *C = NULL;
  uint32_t         Count;
  uint32_t         TotalEntries = 0u;
  uint32_t         TotalAddresses = 0u;
  uint32_t         TotalFrames = 0u;
  uint32_t         H265Segments = 0u;
  uint32_t         H265Entries = 0u;
  uint32_t         H265Addresses = 0u;
  uint32_t         H265Frames = 0u;
  uint32_t         Sx;
  uint32_t         I;
  int              Ok = 1;

  memset (&g_vphState, 0, sizeof (g_vphState));
  memset (SpsPps, 0, sizeof (SpsPps));
  memset (&PsFirst, 0, sizeof (PsFirst));
  memset (Table, 0, sizeof (Table));
  Count = VpcSegmentPlan (Segs, VPC_SEG_MAX);
  if (Count == 0u) {
    Test ("dump", 0, "the segment plan could not be built");
    return;
  }
  if (CFile != NULL) {
    C = fopen (CFile, "wb");
    if (C == NULL) {
      Test ("dump", 0, "cannot open the -c output file for writing");
      return;
    }
    (void)fprintf (C, "/*\n * 本文件由 vencprobe -dump -c 生成，不要手改：%s 段前两帧的输入、写表、参数集与库的可写区段表。\n"
                  " * 生成程序：mesa/tests/vencprobe/vencprobe.c。消费者：寄存器库的 venc_vectors_test.c 与内核单测\n"
                  " * test/hosttest_core.c；mesa/tests/build-tests.ps1 的 x64 档重新生成一次，与入库的每一份逐字节比对。\n *\n * SPDX-License-Identifier: MIT\n * Copyright (c) 2026 Meari\n */\n",
                  Segs[0].Name);
  }

  for (Sx = 0u; Sx < Count; Sx++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[Sx];
    VPH_PLACES              P;
    uint8_t                *StreamCpu = NULL;

    memset (&Sizes, 0, sizeof (Sizes));
    if (VphSegLayouts (Seg, Layout, Why, sizeof (Why)) == 0) {
      Info ("dump: %s: %s", Seg->Name, Why);
      Ok = 0;
      continue;
    }
    VphSegSizes (Seg, Layout, &Sizes);
    if (VphDumpPlaces (Seg, &Sizes, &P, &StreamCpu, Why, sizeof (Why)) == 0) {
      Info ("dump: %s: %s", Seg->Name, Why);
      Ok = 0;
      continue;
    }
    memset (&S->Seq, 0, sizeof (S->Seq));
    for (I = 0u; I < Seg->FrameCount; I++) {
      const VPC_PLAN_FRAME  *F = &Seg->Frame[I];
      VENC_H264_ENCODE       Enc;
      VENC_H264_BUILD_ERROR  BErr;
      VENC_H264_SLICE       *Sl;
      char                   Name[96];
      uint32_t               A;

      VphEncFill (Seg, F, &P, &Layout[I], S, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, &Enc);
      snprintf (Name, sizeof (Name), "dump-%s-%u", Seg->Name, I);
      if (venc_h264_build (&Enc, &S->Out, &BErr) != VENC_H264_BUILD_OK) {
        Info ("dump: %s frame %u: the library refused %s = %u (%s)", Seg->Name, I,
              (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h264_build_reason_name (BErr.Code));
        Test (Name, 0, "the library refused the write table (see the INFO line above)");
        Ok = 0;
        continue;
      }
      Sl = &S->Out.Slice;
      printf ("DUMP %s frame %u: %ux%u profile %u qp %u %s pattern %s stride %u; input %llu, stream %u, recn %llu, "
              "thumb %llu byte(s)\n", Seg->Name, I, F->Width, F->Height, Seg->Profile, F->Qp,
              VpcPlanTypeName (F->FrameType), (Seg->Pattern == VPC_PATTERN_A) ? "A" : "B",
              Layout[I].StrideY, (unsigned long long)Layout[I].InputSize, P.StreamCap,
              (unsigned long long)Layout[I].RecnSize, (unsigned long long)Layout[I].ThumbSize);
      printf ("DUMP %s frame %u: sps %u + pps %u byte(s), level %u, entropy %u, transform_8x8 %u, deblock present %u, "
              "max refs %u; slice qp %u deb p %d a %d, frame_num %u, idr_pic_id %u, poc_lsb %u\n", Seg->Name, I,
              S->Ps.SpsLen, S->Ps.PpsLen, S->Ps.LevelIdc, S->Ps.EntropyMode, S->Ps.Transform8x8, S->Ps.DeblockPresent,
              S->Ps.MaxNumRefFrames, Sl->Qp, Sl->DeblockBeta, Sl->DeblockAlpha, Sl->FrameNum, Sl->IdrPicId, Sl->PocLsb);
      printf ("DUMP %s frame %u: entries %u addresses %u\n", Seg->Name, I, S->Out.EntryCount, S->Out.AddressCount);
      if (Regs != 0) {
        VphDumpEntries (Seg->Name, I, S->Priv.Entry, S->Out.EntryCount);
      }
      Test (Name, 1, "");
      TotalEntries += S->Out.EntryCount;
      TotalAddresses += S->Out.AddressCount;
      TotalFrames++;

      /* 首段的前两帧留下来写 C 数组（-c 时） */
      if ((Sx == 0u) && (I < 2u) && (C != NULL)) {
        memcpy (Table[I], &S->Priv, VENC_WTAB_PRIV_SIZE);
        if (I == 0u) {
          /* IDR 帧的参数集由库写在码流开头；P 帧的码流里没有，数组里放同一份供消费者接在片头之前 */
          memcpy (SpsPps[0], P.StreamCpu, S->Out.HeaderLen);
          HeaderLen[0] = S->Out.HeaderLen;
        } else {
          memcpy (SpsPps[1], SpsPps[0], HeaderLen[0]);
          HeaderLen[1] = 0u;
        }
        Entries[I]   = S->Out.EntryCount;
        Addresses[I] = S->Out.AddressCount;
        Seq[5u * I + 0u] = S->Seq.FrameNum;
        Seq[5u * I + 1u] = S->Seq.PocLsb;
        Seq[5u * I + 2u] = S->Seq.IdrPicId;
        Seq[5u * I + 3u] = S->Seq.RecnIndex;
        Seq[5u * I + 4u] = S->Seq.HaveIdr;
        if (I == 0u) {
          PsFirst = S->Ps;
        }
      }

      /* 序列状态按判定推进（与 -h264e 同一条路）：这里按库的 finish 推进，但状态段的读数未知，用完成位与
         一个非 0 的长度代替——序列状态只看片头字段，与读数无关。 */
      {
        VENC_H264_STATUS       St;
        VENC_H264_FINISH_ERROR FErr;

        St.Status      = 1u;
        St.StreamBytes = 1u;
        St.WritePtr    = 0u;
        St.StreamCap   = P.StreamCap;
        A = venc_h264_finish (&St, &S->Out, &S->Seq, &FErr);
        if (A != VENC_H264_FINISH_OK) {
          Info ("dump: %s frame %u: the library rejected the state readings: %s", Seg->Name, I,
                venc_h264_finish_reason_name (A));
          Ok = 0;
        }
      }
    }
    free (StreamCpu);
  }

  /* HEVC 的六段跟在 H.264 各段之后：H.264 的行因此逐字不变，HEVC 的行与计数另外写。 */
  Vph265DumpRun (&H265Segments, &H265Frames, &H265Entries, &H265Addresses, &Ok, Regs);
  printf ("INFO  dump: %u segment(s), %u frame(s), %u write-table entries and %u address entries in total; hevc %u "
          "segment(s), %u frame(s), %u write-table entries and %u address entries\n", Count, TotalFrames, TotalEntries,
          TotalAddresses, H265Segments, H265Frames, H265Entries, H265Addresses);
  if ((C != NULL) && (Ok != 0)) {
    VPH_PLACES P0;
    uint8_t   *Stream0 = NULL;

    memset (&Sizes, 0, sizeof (Sizes));
    if (VphSegLayouts (&Segs[0], Layout, Why, sizeof (Why)) == 0) {
      Ok = 0;
      Info ("dump: the C arrays cannot be written: %s", Why);
    } else {
      VphSegSizes (&Segs[0], Layout, &Sizes);
      if (VphDumpPlaces (&Segs[0], &Sizes, &P0, &Stream0, Why, sizeof (Why)) == 0) {
        Ok = 0;
        Info ("dump: the C arrays cannot be written: %s", Why);
      } else {
        VphDumpWriteC (C, &Segs[0], &P0, &Layout[1], &Layout[0], &PsFirst, Seq, Table, SpsPps, HeaderLen, Entries,
                       Addresses);
        free (Stream0);
      }
    }
  }
  if (C != NULL) {
    fclose (C);
    Info ("dump: wrote %s", CFile);
  }
  Test ("dump", Ok, "the segment table could not be dumped (see the INFO lines above)");
}

/* ---- 参数 -------------------------------------------------------------------------------------------------------- */

/* 组的开关，次序即一次运行里的执行次序。-jpegemc 与 -jdump 接在 -jpege 之后（同为 JPEG 各组）、-verify
   与 -dump 之前；-rdump 接在 -dump 之后（两组都不碰 GPU，-rdump 用 -dump 一节的假地址与打印）。 */
enum {
  VPG_SELFTEST = 0,
  VPG_REJECT,
  VPG_H264E,
  VPG_H265E,
  VPG_MCORE,
  VPG_MCOREFAULT,
  VPG_FAULT,
  VPG_JPEGE,
  VPG_JPEGEMC,
  VPG_JDUMP,
  VPG_VERIFY,
  VPG_DUMP,
  VPG_RDUMP,
  VPG_COUNT
};

static const char *const k_groupSwitch[VPG_COUNT] = {
  "-selftest", "-reject", "-h264e", "-h265e", "-mcore", "-mcorefault", "-fault", "-jpege", "-jpegemc",
  "-jdump", "-verify", "-dump", "-rdump"
};

static void
Usage (void)
{
  printf ("usage: vencprobe [-selftest] [-reject] [-h264e] [-h265e] [-mcore] [-mcorefault] [-fault] [-jpege] "
          "[-jpegemc] [-jdump] [-verify <dir> [-hw]] [-dump [-c <file>]] [-rdump] [-regs]\n"
          "                 [-rc <cfg>[,<cfg>...] | -rc all] [-save <dir>] [-fill <byte>] [-Luid <high>:<low>]\n"
          "                 [-Timeout <ms>]\n"
          "  -selftest  no encode node: decode the four H.264 vectors of vdecprobe_vectors.h with the system\n"
          "             Media Foundation decoder (software mode), compare each frame's CRC32 and\n"
          "             print its MD5; then decode the two 8-bit HEVC vectors of\n"
          "             vdecprobe_hevc_vectors.h with the D3D11 HEVC decoder of every hardware adapter\n"
          "             and compare each frame's CRC32 too; then two JPEG streams of 136x72: the JFIF\n"
          "             header the library writes must match the header in vencprobe_jpege_data.h byte for\n"
          "             byte, the generated entropy segments (one undivided stream, one in three parts\n"
          "             with RST markers) are appended after it, the markers are checked, and the system\n"
          "             WIC JPEG decoder produces the Y, Cb and Cr planes whose PSNR against the source\n"
          "             pattern must reach the floor\n"
          "  -reject    one write table per rejection rule of unit 3; the submission must succeed and\n"
          "             the driver log must name that rule; then four checks of Escape 0xE0A. Then the\n"
          "             unit-6 segment: one write table per validation rule of the JPEG cores (VEPU121),\n"
          "             all handed to the first core, the last case an unmodified table that must encode\n"
          "             (reject-u6-<rule>, reject-u6-valid); the whole segment is one SKIP per name when\n"
          "             no VEPU121 node exists\n"
          "  -h264e     encode every segment of the plan through the encode node, check the stream\n"
          "             syntax, decode it with the MF decoder and compare every frame, check the average\n"
          "             QP of 0x400C, and encode a second pass that must be byte for byte the same; the\n"
          "             default set is -reject -h264e\n"
          "  -h265e     encode every segment of the HEVC plan through the encode node, check the stream\n"
          "             syntax, check the average QP of 0x400C over the 8x8 blocks, check the level of\n"
          "             4096x2304, and encode a second pass that must be byte for byte the same; this\n"
          "             group does not decode (the HEVC review runs on the PC with -verify) and is not\n"
          "             in the default set\n"
          "  -mcore     two devices in one process on the same adapter, one encode context each: A\n"
          "             encodes high_1280x720, B high_1920x1080. Each segment is first encoded alone on A\n"
          "             as the reference (all jobs on encoder core 0); then every run prepares all the\n"
          "             frames of both contexts, submits the first context's frames and then the second's,\n"
          "             and only then waits for each frame, the order AB on the first run and BA on the\n"
          "             second, so the first context runs on encoder core 0 and the second on core 1.\n"
          "             Every segment must be byte for byte the same as its reference; before and after\n"
          "             every run the probe reads VIDEO_STATE and checks the error counters, the start\n"
          "             counts of both cores and the pair starts. The whole group is SKIP when encoder\n"
          "             core 1 is not running. Not in the default set\n"
          "  -mcorefault  two failing runs: a bad frame (the four stream addresses point at an unmapped\n"
          "             address) must be judged failed on encoder core 0 in the first run and on encoder\n"
          "             core 1 in the second, while the other context keeps encoding: every frame must\n"
          "             pass, every pass must match its reference, no page fault and no reset may appear\n"
          "             on its core, and at least one of its frames must lie inside the reset of the\n"
          "             failing core. Afterwards both contexts encode once as in the first run of -mcore.\n"
          "             The whole group is SKIP when encoder core 1 is not running. Never in the default\n"
          "             set\n"
          "  -fault     two failing jobs (an unmapped stream address, a watchdog that expires at once),\n"
          "             each followed by a rebuilt device and one frame that must pass. Then the unit-6\n"
          "             segment: a bad frame with the stream address (0x134) pointing at an unmapped\n"
          "             address on the second core (page fault and reset expected, fault-u6-badaddr),\n"
          "             one passing frame per found core after the rebuild (fault-u6-after-<k>), and the\n"
          "             per-core fault counters of VIDEO_STATE (fault-u6-state); one SKIP per name when\n"
          "             no VEPU121 node exists. Never in the default set\n"
          "  -jpege     encode the 98 cases of the case table in vencprobe_jpege.h (pattern A and B,\n"
          "             four sizes, two qualities, six input formats, plus two rotation cases) on the\n"
          "             first VEPU121 node, one part per case: every case checks the result, the part\n"
          "             tail, the JPEG markers and the Y, Cb and Cr planes of the system WIC decoder\n"
          "             against the PSNR floor; three more cases encode one image twice byte for byte\n"
          "             the same, give the encoder an output capacity far below the stream (the job\n"
          "             must fail without a page fault) and read the group's log for timeouts, page\n"
          "             faults and resets. The whole group is SKIP when no VEPU121 node exists. Not in\n"
          "             the default set\n"
          "  -jpegemc  split three large images (B 1920x1080, B 3840x2160, A 8176x8176, NV12, Q90)\n"
          "            over the found cores, part k on core k, all parts submitted before any is\n"
          "            waited for, then judge the assembled stream on markers, WIC planes and PSNR;\n"
          "            the same 1920x1080 encoded undivided on the first core (jpegemc-1080p-single),\n"
          "            one 1280x720 per core all in flight (jpegemc-quad-<k>, the four streams must\n"
          "            be byte for byte the same, jpegemc-quad-same), and the per-core counters of\n"
          "            VIDEO_STATE around the group (jpegemc-state). The whole group is SKIP when\n"
          "            fewer than 2 cores exist. Not in the default set\n"
          "  -jdump    no GPU: print the plan, the header length and CRC32 and, per part, seven\n"
          "            register values (0x0C0, 0x0C4, 0x0F0, 0x134, 0x19C, 0x1AC, 0x1B4) and the\n"
          "            write-table entry and address counts of 1920x1080 NV12 Q90 encodes at fixed\n"
          "            fake addresses, once undivided (jdump-single) and once in four parts\n"
          "            (jdump-parts4), then 1280x720 NV12 Q90 once undivided (jdump-small, the\n"
          "            largest size mpp encodes undivided on rk3588)\n"
          "  -rc <cfg>[,<cfg>...]  with -h264e or -h265e: instead of the fixed-QP segments, encode 270\n"
          "             frames (1920x1080, 30 frames per second, GOP 60, three 3-second rate windows) of\n"
          "             a noisy pattern per rate-control configuration; CBR is judged on the last rate\n"
          "             window, peak-limited VBR on the whole run. The names are cbr1, cbr2, cbr4\n"
          "             (1, 2, 4 Mbit/s CBR), vbr2p3 (peak-limited VBR, 2 Mbit/s average, 3 Mbit/s\n"
          "             peak) and ldvbr2 (low-delay VBR, 2 Mbit/s peak, 100 ms buffer); -rc all selects\n"
          "             all five. This\n"
          "             group encodes only: it neither saves a stream nor decodes\n"
          "  -verify <dir>  read the .264, .yuv and .md5 files that -save wrote, decode the stream with\n"
          "             the software decoder and with every hardware adapter of this machine, and\n"
          "             compare every frame's MD5 and PSNR; on the board only the software decoder runs.\n"
          "             Then the .265 files of the HEVC plan: each hardware adapter's D3D11 HEVC\n"
          "             decoder decodes them, the frame counts must be equal, and the PSNR must reach\n"
          "             the floor of the frame's QP (the HEVC records hold no MD5 and no PSNR)\n"
          "  -hw        with -verify: also decode with this driver's adapter (open the H.264 switch on\n"
          "             the board first)\n"
          "  -dump      no GPU: print each frame's configuration, parameter sets and write table at\n"
          "             fixed fake addresses (the HEVC segments follow the H.264 ones, with 0x3B4 and\n"
          "             0x3B8)\n"
          "  -c <file>  with -dump: write the input, the write table and the library's writable-segment\n"
          "             table of the first two frames (the IDR and the first P frame) as C arrays\n"
          "  -rdump     no GPU: print the four ROI segments (H.264 and HEVC, relative and absolute\n"
          "             mode; 1920x1080, an IDR and a P frame at QP 30) at fixed fake addresses: per\n"
          "             segment the block map of the two ROI configuration blocks (DUMPMAP), then per\n"
          "             frame the configuration line, the write table (entry and address counts and\n"
          "             one line per entry) and the bytes of the base and the QP table (DUMPMEM, one\n"
          "             header line and 64-byte hex rows each)\n"
          "  -regs      with -dump or -jdump: also print every write-table entry, one line each\n"
          "             (DUMP <segment> frame <n>: entries <count> addresses <count>, then one\n"
          "             DUMP <segment> frame <n>: entry <i> reg=0x<offset> flags=0x<flags> value=0x<value>\n"
          "             line per entry)\n"
          "  -save <dir>  write each segment's .264 or .265 stream, the source .yuv and an MD5 text;\n"
          "             with -jpege or -jpegemc: every passing case's .jpg (the assembled stream) and\n"
          "             .src (the input buffer as handed to the hardware)\n"
          "  -fill <byte>  with -h265e (not with -rc): before the first frame of every segment, in both\n"
          "             passes, fill the reconstructed frames, the thumbnails and the collocated motion\n"
          "             vector buffers with this byte (two hex digits, e.g. 00 or ff). Two runs with 00\n"
          "             and ff that give different streams show the engine reads buffer areas that the\n"
          "             sequence never wrote\n"
          "  -Luid <high>:<low>  use this adapter instead of the one that answers the QKGR block\n"
          "  -Timeout <ms>  upper bound for waiting on a fence, the log and a job (default 5000)\n"
          "No window is opened and nothing is drawn. The groups that submit jobs read the driver log\n"
          "and must run elevated; -selftest and -verify need no elevation (they decode only, the HEVC part on\n"
          "the D3D11 decoder of every hardware adapter).\n");
}

int
main (int argc, char **argv)
{
  int         Given[VPG_COUNT] = { 0 };
  int         Any = 0;
  int         HwFlag = 0;
  int         RegsFlag = 0;
  int         I;
  int         G;
  const char *LuidArg = NULL;
  const char *SaveDir = NULL;
  const char *CFile = NULL;
  const char *VerifyDir = NULL;
  uint32_t    RcMask = 0u;
  int         Fill = VPH265_FILL_NONE;
  DWORD       TimeoutMs = 5000u;

  /* 标准输出不缓冲：进程在某一项里异常退出时，已经判完的 TEST 行仍在输出里。 */
  (void)setvbuf (stdout, NULL, _IONBF, 0);

  for (I = 1; I < argc; I++) {
    for (G = 0; G < VPG_COUNT; G++) {
      if (strcmp (argv[I], k_groupSwitch[G]) == 0) {
        break;
      }
    }
    if (G < VPG_COUNT) {
      /* -verify 是带值的组开关：后一个参数是 -save 写下的目录。其余组不带值。 */
      if (G == VPG_VERIFY) {
        if (I + 1 >= argc) {
          printf ("vencprobe: -verify needs the directory that -h264e -save wrote\n");
          Usage ();
          printf ("RESULT pass=0 fail=0 exit=64\n");
          return 64;
        }
        VerifyDir = argv[I + 1];
        I++;
      }
      Given[G] = 1;
      Any = 1;
      continue;
    }
    /* -hw 是一个不带值的开关：只与 -verify 一起用 */
    if (strcmp (argv[I], "-hw") == 0) {
      HwFlag = 1;
      continue;
    }
    /* -regs 是一个不带值的开关：只与 -dump 或 -jdump 一起用，逐条打印写表 */
    if (strcmp (argv[I], "-regs") == 0) {
      RegsFlag = 1;
      continue;
    }
    /* -rc 带一个配置列表：解析在纯逻辑里（VpcRcParse），不认识的项连名字一起报出来 */
    if (strcmp (argv[I], "-rc") == 0) {
      char Bad[VPC_RC_NAME_MAX + 1u];

      Bad[0] = '\0';
      if (I + 1 >= argc) {
        printf ("vencprobe: -rc needs a configuration list (cbr1, cbr2, cbr4, vbr2p3, ldvbr2, or all)\n");
        Usage ();
        printf ("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      if (VpcRcParse (argv[I + 1], &RcMask, Bad, sizeof (Bad)) == 0) {
        printf ("vencprobe: -rc %s: unknown configuration \"%s\" (the names are cbr1, cbr2, cbr4, vbr2p3, ldvbr2, "
                "or all)\n", argv[I + 1], Bad);
        Usage ();
        printf ("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      /* -rc 是组的修饰开关：单独给出时不套缺省组，按缺少编码组报用法错（见下面的检查）。 */
      Any = 1;
      I++;
      continue;
    }
    /* -fill 带一个字节（十六进制）：解析在纯逻辑里（VpcFillParse），不成立时连原文一起报出来 */
    if (strcmp (argv[I], "-fill") == 0) {
      uint8_t Byte = 0u;

      if ((I + 1 >= argc) || (VpcFillParse (argv[I + 1], &Byte) == 0)) {
        printf ("vencprobe: -fill %s: not a byte in hexadecimal (00..ff, without 0x)\n",
                (I + 1 < argc) ? argv[I + 1] : "(missing)");
        Usage ();
        printf ("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      Fill = (int)Byte;
      I++;
      continue;
    }
    /* 带值的开关：-Luid 与 -Timeout 给所有组，-save 只给 -h264e，-c 只给 -dump */
    if ((strcmp (argv[I], "-Luid") == 0) || (strcmp (argv[I], "-Timeout") == 0) ||
        (strcmp (argv[I], "-save") == 0) || (strcmp (argv[I], "-c") == 0)) {
      if (I + 1 >= argc) {
        printf ("vencprobe: %s needs a value\n", argv[I]);
        Usage ();
        printf ("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      if (strcmp (argv[I], "-Luid") == 0) {
        LuidArg = argv[I + 1];
      } else if (strcmp (argv[I], "-Timeout") == 0) {
        TimeoutMs = (DWORD)strtoul (argv[I + 1], NULL, 10);
        if (TimeoutMs < 100u) {
          TimeoutMs = 100u;
        }
      } else if (strcmp (argv[I], "-save") == 0) {
        SaveDir = argv[I + 1];
      } else {
        CFile = argv[I + 1];
      }
      I++;
      continue;
    }
    printf ("vencprobe: unknown switch \"%s\"\n", argv[I]);
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* 不给组时运行缺省组 -reject -h264e（-fault 与 -verify 不在缺省组里）。 */
  if (Any == 0) {
    Given[VPG_REJECT] = 1;
    Given[VPG_H264E] = 1;
  }
  /* 码率组只编不存盘：两段流都要一份 270 帧 1080p 的码流留在内存里，对判据没有用处（见 design.md 的 -rc 一节）。
   * 这条冲突先于下面的 -save 检查组：-rc all -save <目录> 里没有编码组，按 -save 的检查组会先报错，说成缺组。 */
  if ((RcMask != 0u) && (SaveDir != NULL)) {
    printf ("vencprobe: -rc and -save cannot be used together: the rate-control group encodes without saving\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((SaveDir != NULL) && (Given[VPG_H264E] == 0) && (Given[VPG_H265E] == 0) &&
      (Given[VPG_JPEGE] == 0) && (Given[VPG_JPEGEMC] == 0)) {
    printf ("vencprobe: -save needs -h264e, -h265e, -jpege or -jpegemc\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((RcMask != 0u) && (Given[VPG_H264E] == 0) && (Given[VPG_H265E] == 0)) {
    printf ("vencprobe: -rc needs -h264e or -h265e\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* -fill 只对 -h265e 的固定 QP 各段生效：码率组不填，给了也不会生效，按用法错报出 */
  if ((Fill != VPH265_FILL_NONE) && ((Given[VPG_H265E] == 0) || (RcMask != 0u))) {
    printf ("vencprobe: -fill needs -h265e without -rc (it fills the buffers of the fixed-QP HEVC segments)\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((CFile != NULL) && (Given[VPG_DUMP] == 0)) {
    printf ("vencprobe: -c needs -dump\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((HwFlag != 0) && (Given[VPG_VERIFY] == 0)) {
    printf ("vencprobe: -hw needs -verify <dir>\n");
    Usage ();
    printf ("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* -regs 只与 -dump 或 -jdump 同给（可另加 -c，它不是组）：与别的组同给时逐条写表的那几行夹在别组的
   * 输出里，没有用处，按用法错报出。 */
  if (RegsFlag != 0) {
    int Other = 0;

    for (G = 0; G < VPG_COUNT; G++) {
      if ((G != VPG_DUMP) && (G != VPG_JDUMP) && (Given[G] != 0)) {
        Other = 1;
        break;
      }
    }
    if (((Given[VPG_DUMP] == 0) && (Given[VPG_JDUMP] == 0)) || (Other != 0)) {
      printf ("vencprobe: -regs is only valid together with -dump or -jdump\n");
      Usage ();
      printf ("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  /* -verify 的目录先看一次：不存在或是文件时按用法错退出，不能等到解第一段才报 */
  if (VerifyDir != NULL) {
    DWORD Attr = GetFileAttributesA (VerifyDir);

    if ((Attr == INVALID_FILE_ATTRIBUTES) || ((Attr & FILE_ATTRIBUTE_DIRECTORY) == 0u)) {
      printf ("vencprobe: -verify %s: not an existing directory (run -h264e -save <dir> first)\n", VerifyDir);
      Usage ();
      printf ("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }

  if (Given[VPG_SELFTEST] != 0) {
    Info ("group -selftest");
    VpRunSelfTest ();
  }
  if (Given[VPG_REJECT] != 0) {
    Info ("group -reject");
    VpRunReject (LuidArg, TimeoutMs);
  }
  if (Given[VPG_H264E] != 0) {
    if (RcMask != 0u) {
      Info ("group -h264e -rc");
      VpRunRcH264 (LuidArg, TimeoutMs, RcMask);
    } else {
      Info ("group -h264e");
      VpRunH264e (LuidArg, TimeoutMs, SaveDir);
    }
  }
  if (Given[VPG_H265E] != 0) {
    if (RcMask != 0u) {
      Info ("group -h265e -rc");
      VpRunRcH265 (LuidArg, TimeoutMs, RcMask);
    } else {
      if (Fill != VPH265_FILL_NONE) {
        Info ("group -h265e fill 0x%02X", (unsigned)Fill);
      } else {
        Info ("group -h265e");
      }
      VpRunH265e (LuidArg, TimeoutMs, SaveDir, Fill);
    }
  }
  if (Given[VPG_MCORE] != 0) {
    Info ("group -mcore");
    VpRunMcore (LuidArg, TimeoutMs);
  }
  if (Given[VPG_MCOREFAULT] != 0) {
    Info ("group -mcorefault");
    VpRunMcoreFault (LuidArg, TimeoutMs);
  }
  if (Given[VPG_FAULT] != 0) {
    Info ("group -fault");
    VpRunFault (LuidArg, TimeoutMs);
  }
  if (Given[VPG_JPEGE] != 0) {
    Info ("group -jpege");
    VpRunJpege (LuidArg, TimeoutMs, SaveDir);
  }
  if (Given[VPG_JPEGEMC] != 0) {
    Info ("group -jpegemc");
    VpRunJpegemc (LuidArg, TimeoutMs, SaveDir);
  }
  if (Given[VPG_JDUMP] != 0) {
    Info ("group -jdump");
    VpRunJdump (RegsFlag);
  }
  if (Given[VPG_VERIFY] != 0) {
    Info ("group -verify");
    VpRunVerify ((VerifyDir != NULL) ? VerifyDir : "", HwFlag);
  }
  if (Given[VPG_DUMP] != 0) {
    Info ("group -dump");
    VpRunDump (CFile, RegsFlag);
  }
  if (Given[VPG_RDUMP] != 0) {
    Info ("group -rdump");
    VpRunRdump ();
  }
  printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
  return (g_fail == 0) ? 0 : 1;
}
