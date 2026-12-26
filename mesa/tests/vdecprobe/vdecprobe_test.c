/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test.c：解码探针纯逻辑部分的电脑单测（骨架与 main）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件只测不依赖设备的部分：码流生成、NAL 与参数集解析、DXVA 填写、拒绝计数判定。它们不调
 * D3DKMT*，所以电脑上不装本驱动也能跑；vdecprobe.c 的测试组只在有本驱动的开发板
 * 上运行，两组分开。计数判定与 -load 秒数解析（vdecprobe_test_probe.c）直接包含 vdecprobe_judge.h（vdecprobe.c 的纯函数段），
 * 不复制实现。
 *
 * 本文件是骨架：g_pass/g_fail/g_why、Why 与 Expect 系断言（含 ExpectAv1Str）、ext-src 目录函数
 * （ExtSrcDir、Vp9StreamDir、LegacyExtDir）与 main。全部 12 组用例已拆到各自的分片：
 * vdecprobe_test_{h264,h264dpb,probe,vpp,hevc,vp9,av1hdr,av1,conf,confseq,confbuild,legacy}.c
 * （各组的说明见对应分片文件头），main 依次调用 12 个组入口 VdtRun*。共用声明在 vdecprobe_test_priv.h，
 * 一致性链的包含在 vdecprobe_test_conf_priv.h。
 *
 * 程序返回 0 表示全过，返回 1 表示有失败；build-tests.ps1 在 x64 档编完立即运行它，
 * 失败即构建失败。
 */
#include "vdecprobe_test_priv.h"

int g_pass;
int g_fail;
char g_why[256];

void
Why (const char *Fmt, ...)
{
  va_list Ap;

  va_start (Ap, Fmt);
  vsnprintf (g_why, sizeof (g_why), Fmt, Ap);
  va_end (Ap);
}

void
Expect (const char *Name, int Ok)
{
  if (Ok != 0) {
    printf ("TEST %s PASS\n", Name);
    g_pass++;
    return;
  }
  printf ("TEST %s FAIL  %s\n", Name, g_why);
  g_fail++;
}

int
ExpectU32 (const char *Field, uint32_t Got, uint32_t Want)
{
  if (Got != Want) {
    Why ("%s is %u, expected %u", Field, (unsigned)Got, (unsigned)Want);
    return 0;
  }
  return 1;
}

int
ExpectStr (const char *Field, const char *Got, const char *Want)
{
  if (strcmp (Got, Want) != 0) {
    Why ("%s is \"%s\", expected \"%s\"", Field, Got, Want);
    return 0;
  }
  return 1;
}

int
ExpectI32 (const char *Field, int32_t Got, int32_t Want)
{
  if (Got != Want) {
    Why ("%s is %d, expected %d", Field, (int)Got, (int)Want);
    return 0;
  }
  return 1;
}

/* 下载的码流都在 ext-src 下（维护者本机放第三方参考资料的目录，不随仓库发布，见 docs/external/ext-src.md）。
   根目录取环境变量 RK3588GPU_EXT_SRC，没设时是 ../ext-src（在仓库根运行时即仓库旁边的 ext-src）。
   把 <根>/<Sub> 写进 Buf 并返回 Buf；各组用例自己的环境变量优先于这里。 */
#define EXT_SRC_ROOT_DEFAULT "../ext-src"

const char *
ExtSrcDir (char *Buf, size_t Cap, const char *Sub)
{
  const char *Root = getenv ("RK3588GPU_EXT_SRC");

  if ((Root == NULL) || (Root[0] == '\0')) {
    Root = EXT_SRC_ROOT_DEFAULT;
  }
  if ((Sub == NULL) || (Sub[0] == '\0')) {
    (void)snprintf (Buf, Cap, "%s", Root);
  } else {
    (void)snprintf (Buf, Cap, "%s/%s", Root, Sub);
  }
  return Buf;
}

/* libvpx 一致性码流的目录，只读打开，不复制、不改写。目录用环境变量 VDECPROBE_VP9_STREAMS 覆盖，
   缺省是 ext-src 下的 libvpx-vp9-full（ExtSrcDir）。码流不在时用例写 SKIP 与路径，不判失败。 */
#define VP9_STREAM_SUBDIR "libvpx-vp9-full"

const char *
Vp9StreamDir (void)
{
  static char Def[512];
  const char *Env = getenv ("VDECPROBE_VP9_STREAMS");

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Def, sizeof (Def), VP9_STREAM_SUBDIR);
}

int
ExpectAv1Str (const char *Field, const char *Got, const char *Want)
{
  if ((Got == NULL) || (strcmp (Got, Want) != 0)) {
    Why ("%s is %s, expected %s", Field, (Got != NULL) ? Got : "(null)", Want);
    return 0;
  }
  return 1;
}

/* ext-src 的根目录，只读打开，不复制、不改写。目录用环境变量 VDECPROBE_EXT_SRC 覆盖，缺省同 ExtSrcDir
   （RK3588GPU_EXT_SRC，没设时是 ../ext-src）。码流不在时用例写一行 SKIP 与路径，不判失败。 */
const char *
LegacyExtDir (void)
{
  static char Def[512];
  const char *Env = getenv ("VDECPROBE_EXT_SRC");

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Def, sizeof (Def), NULL);
}

int
main (void)
{
  VdtRunH264 ();
  VdtRunH264Dpb ();
  VdtRunProbe ();
  VdtRunVpp ();
  VdtRunHevc ();
  VdtRunVp9 ();
  VdtRunAv1Hdr ();
  VdtRunAv1 ();
  VdtRunConf ();
  VdtRunConfSeq ();
  VdtRunConfBuild ();
  VdtRunLegacy ();

  printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
  return (g_fail == 0) ? 0 : 1;
}
