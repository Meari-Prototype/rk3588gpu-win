/*
 * gpu-win/mesa/tests/castsim/castsim_core.h：旁路探针 castsim 的纯逻辑部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：DSP-MIRA-STACK（输出行与判读见 docs/display/miracast/inbox-stack/reference.md 与 testing.md）
 *
 * 四组纯函数，探针 castsim.c 与电脑单测 castsim_test.c 共用，不调任何系统接口：
 *   1. 结构化错误行（pe_*）：ERR、ENV、SKIP、ERRSUM 四种行的写法。同一 (case, obj, field) 只写第一次，
 *      之后只计数；末行 RESULT 之前写一行 ERRSUM。行经调用方给的输出函数写出，单测把它接到缓冲上核对原文。
 *      这一组只依赖 C 运行库，可以原样搬成探针共用的头文件。
 *   2. 暂存资源映射的判定（csc_map_*）：DONOTWAIT 轮询的忙次数、连续忙时与截止。
 *   3. 用户态驱动日志的扫描（csc_umd_*）：d3d10umd 日志里共享同步与线程栈块的行。
 *   4. NV12 平面的取样（csc_nv12_*）：灰阶块的亮度与色度均值，按 BT.709 有限范围核对。
 */
#ifndef GPUWIN_CASTSIM_CORE_H
#define GPUWIN_CASTSIM_CORE_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "castmark.h"

/* ---- 1. 结构化错误行 ------------------------------------------------------------------------------------------------- */

/* 一行最长的字节数（含结尾 0），与去重表的大小 */
#define PE_LINE_MAX   1024
#define PE_KEY_MAX    160
#define PE_SEEN_MAX   64

/* 输出函数：line 不带换行 */
typedef void (*pe_sink)(void *user, const char *line);

typedef struct {
  char key[PE_KEY_MAX];   /* "<种类> <case> <obj> <field>" */
  unsigned repeats;       /* 第一次之后又出现的次数 */
} pe_seen;

typedef struct {
  const char *src;        /* 行里的 <源>：程序名 */
  pe_sink sink;
  void *user;
  unsigned err;           /* 写出的 ERR 行数（不含重复） */
  unsigned env;           /* 写出的 ENV 行数 */
  unsigned skip;          /* 写出的 SKIP 行数 */
  unsigned repeats;       /* 因重复没有写出的行数（三种合计） */
  unsigned nseen;
  int full;               /* 去重表满了之后照写不去重；ERRSUM 不受影响 */
  pe_seen seen[PE_SEEN_MAX];
} pe_log;

static inline void
pe_init(pe_log *l, const char *src, pe_sink sink, void *user)
{
  memset(l, 0, sizeof(*l));
  l->src = src;
  l->sink = sink;
  l->user = user;
}

/* 值的写法：NULL 或空串写 "-"；含空格、双引号或等号时加双引号，内部的双引号写成 \"。
 * 写进 buf（容量 n）并返回 buf；放不下时截断，引号仍成对。 */
static inline const char *
pe_value(char *buf, size_t n, const char *v)
{
  size_t i, o = 0;
  int quote = 0;

  if (n == 0) {
    return buf;
  }
  if (!v || !v[0]) {
    snprintf(buf, n, "-");
    return buf;
  }
  for (i = 0; v[i]; i++) {
    if (v[i] == ' ' || v[i] == '"' || v[i] == '=' || v[i] == '\t') {
      quote = 1;
      break;
    }
  }
  if (!quote) {
    snprintf(buf, n, "%s", v);
    return buf;
  }
  if (n < 3) {
    buf[0] = 0;
    return buf;
  }
  buf[o++] = '"';
  for (i = 0; v[i] && o + 3 < n; i++) {
    if (v[i] == '"') {
      if (o + 4 >= n) {
        break;
      }
      buf[o++] = '\\';
    }
    buf[o++] = v[i];
  }
  buf[o++] = '"';
  buf[o] = 0;
  return buf;
}

/* 返回码的写法：0x%08X(名字)；名字为 NULL 时只写十六进制 */
static inline const char *
pe_rc(char *buf, size_t n, uint32_t code, const char *name)
{
  if (name && name[0]) {
    snprintf(buf, n, "0x%08X(%s)", (unsigned)code, name);
  } else {
    snprintf(buf, n, "0x%08X", (unsigned)code);
  }
  return buf;
}

/* 去重：第一次见到这个键返回 1 并记下，此后返回 0 并计数 */
static inline int
pe_first(pe_log *l, const char *kind, const char *kase, const char *obj, const char *field)
{
  char key[PE_KEY_MAX];
  unsigned i;

  snprintf(key, sizeof(key), "%s %s %s %s", kind, kase ? kase : "-", obj ? obj : "-", field ? field : "-");
  for (i = 0; i < l->nseen; i++) {
    if (strcmp(l->seen[i].key, key) == 0) {
      l->seen[i].repeats++;
      l->repeats++;
      return 0;
    }
  }
  if (l->nseen < PE_SEEN_MAX) {
    snprintf(l->seen[l->nseen].key, PE_KEY_MAX, "%s", key);
    l->seen[l->nseen].repeats = 0;
    l->nseen++;
  } else {
    l->full = 1;
  }
  return 1;
}

/* 拼一行：<种类> <源> case= obj= field= want= got= [rc=] [basis=] [ctx="…"] */
static inline void
pe_emit(pe_log *l, const char *kind, const char *kase, const char *obj, const char *field, const char *want,
        const char *got, const char *rc, const char *basis, const char *ctx)
{
  char line[PE_LINE_MAX], a[PE_KEY_MAX], b[PE_KEY_MAX], c[PE_KEY_MAX], d[384], e[384];
  size_t o;

  o = (size_t)snprintf(line, sizeof(line), "%s %s case=%s obj=%s field=%s want=%s got=%s", kind, l->src,
                       pe_value(a, sizeof(a), kase), pe_value(b, sizeof(b), obj), pe_value(c, sizeof(c), field),
                       pe_value(d, sizeof(d), want), pe_value(e, sizeof(e), got));
  if (rc && rc[0] && o < sizeof(line)) {
    o += (size_t)snprintf(line + o, sizeof(line) - o, " rc=%s", rc);
  }
  if (basis && basis[0] && o < sizeof(line)) {
    o += (size_t)snprintf(line + o, sizeof(line) - o, " basis=%s", pe_value(d, sizeof(d), basis));
  }
  if (ctx && ctx[0] && o < sizeof(line)) {
    /* ctx 总是加引号：内容是逗号分隔的 k=v */
    size_t i, k = 0;
    char q[384];
    for (i = 0; ctx[i] && k + 2 < sizeof(q); i++) {
      if (ctx[i] == '"') {
        if (k + 3 >= sizeof(q)) {
          break;
        }
        q[k++] = '\\';
      }
      q[k++] = ctx[i];
    }
    q[k] = 0;
    (void)snprintf(line + o, sizeof(line) - o, " ctx=\"%s\"", q);
  }
  if (l->sink) {
    l->sink(l->user, line);
  }
}

/* ERR：判 FAIL 的一项。写出返回 1，重复（只计数）返回 0 */
static inline int
pe_err(pe_log *l, const char *kase, const char *obj, const char *field, const char *want, const char *got,
       const char *rc, const char *basis, const char *ctx)
{
  if (!pe_first(l, "ERR", kase, obj, field)) {
    return 0;
  }
  l->err++;
  pe_emit(l, "ERR", kase, obj, field, want, got, rc, basis, ctx);
  return 1;
}

/* ENV：被测设备不在或前提不满足（判 INVALID） */
static inline int
pe_env(pe_log *l, const char *kase, const char *obj, const char *field, const char *want, const char *got,
       const char *ctx)
{
  if (!pe_first(l, "ENV", kase, obj, field)) {
    return 0;
  }
  l->env++;
  pe_emit(l, "ENV", kase, obj, field, want, got, NULL, NULL, ctx);
  return 1;
}

/* SKIP：设备在但不支持 */
static inline int
pe_skip(pe_log *l, const char *kase, const char *obj, const char *field, const char *want, const char *got,
        const char *ctx)
{
  if (!pe_first(l, "SKIP", kase, obj, field)) {
    return 0;
  }
  l->skip++;
  pe_emit(l, "SKIP", kase, obj, field, want, got, NULL, NULL, ctx);
  return 1;
}

/* 并入别处（例如子进程）已写出的行数：子进程自己写出了行，这里只把计数加进汇总 */
static inline void
pe_add_counts(pe_log *l, unsigned err, unsigned env, unsigned skip, unsigned repeats)
{
  l->err += err;
  l->env += env;
  l->skip += skip;
  l->repeats += repeats;
}

/* ERRSUM：末行 RESULT 之前写一次 */
static inline void
pe_errsum(pe_log *l)
{
  char line[PE_LINE_MAX];
  snprintf(line, sizeof(line), "ERRSUM %s err=%u env=%u skip=%u repeats=%u", l->src, l->err, l->env, l->skip,
           l->repeats);
  if (l->sink) {
    l->sink(l->user, line);
  }
}

/* ---- 2. 暂存资源映射的判定 ------------------------------------------------------------------------------------------- */

/*
 * 每一帧的截止（毫秒）：从拷进暂存资源到 DONOTWAIT 映射成功，超过它判这一帧超时。出处：开发板实测投屏宿主的
 * 上下文提交到完成中位 112 ms、九成位 264 ms，单个作业执行最长 266 ms；截止取 2000 ms，比最长一次多出七倍以上，
 * 只拦"一直忙、永不就绪"（共享同步屏障等一个不会到点的值）这一类，不拦正常的慢帧。
 */
#define CSC_MAP_DEADLINE_MS 2000.0
#define CSC_MAP_DEADLINE_BASIS "submit-to-complete-p90=264ms,max-job=266ms(board)"

typedef struct {
  unsigned tries;           /* DONOTWAIT 映射的次数 */
  unsigned busy;            /* 其中报还在用（WASSTILLDRAWING）的次数 */
  unsigned ok;              /* 映射成功的次数（含截止后改用阻塞映射成功的） */
  unsigned timeouts;        /* 截止时仍忙、改用阻塞映射的帧数 */
  unsigned errors;          /* 映射返回其它失败码的次数 */
  unsigned run;             /* 当前这一帧连续忙的次数 */
  unsigned longest_run;     /* 最长一段连续忙的次数 */
  double longest_ms;        /* 最长一段从拷贝到就绪的毫秒数 */
} csc_map_stats;

typedef enum {
  CSC_MAP_OK = 0,           /* 有映射成功，没有超时 */
  CSC_MAP_NEVER,            /* 一次都没映射成功、全部忙：投屏只出第一帧的形态 */
  CSC_MAP_TIMEOUT,          /* 有成功，但有帧超过截止 */
  CSC_MAP_ERROR,            /* 映射返回了忙以外的失败码 */
  CSC_MAP_NONE              /* 一次都没试 */
} csc_map_verdict;

/* 一次 DONOTWAIT 映射的结果：busy 为 1 表示还在用；ms 是这一帧从拷贝到现在的毫秒数。
 * 返回 1 表示这一帧超过截止（调用方写 ERR 并改用阻塞映射，再调 csc_map_after_block）。 */
static inline int
csc_map_try(csc_map_stats *s, int busy, double ms)
{
  s->tries++;
  if (busy) {
    s->busy++;
    s->run++;
    if (s->run > s->longest_run) {
      s->longest_run = s->run;
    }
    return ms > CSC_MAP_DEADLINE_MS;
  }
  s->ok++;
  s->run = 0;
  if (ms > s->longest_ms) {
    s->longest_ms = ms;
  }
  return 0;
}

/* 截止之后的阻塞映射：成功时计 ok 与超时一帧 */
static inline void
csc_map_after_block(csc_map_stats *s, int ok, double ms)
{
  s->timeouts++;
  s->run = 0;
  if (ok) {
    s->ok++;
  } else {
    s->errors++;
  }
  if (ms > s->longest_ms) {
    s->longest_ms = ms;
  }
}

static inline csc_map_verdict
csc_map_judge(const csc_map_stats *s)
{
  if (s->tries == 0 && s->ok == 0) {
    return CSC_MAP_NONE;
  }
  if (s->errors) {
    return CSC_MAP_ERROR;
  }
  if (s->ok == 0 || (s->ok == s->timeouts && s->busy == s->tries)) {
    return CSC_MAP_NEVER;
  }
  if (s->timeouts) {
    return CSC_MAP_TIMEOUT;
  }
  return CSC_MAP_OK;
}

static inline const char *
csc_map_verdict_name(csc_map_verdict v)
{
  switch (v) {
  case CSC_MAP_OK:
    return "ok";
  case CSC_MAP_NEVER:
    return "never-ready";
  case CSC_MAP_TIMEOUT:
    return "timeout";
  case CSC_MAP_ERROR:
    return "error";
  case CSC_MAP_NONE:
    return "none";
  }
  return "?";
}

/* ---- 3. 用户态驱动日志的扫描 ----------------------------------------------------------------------------------------- */

/*
 * d3d10umd 日志（C:\rock5t\tmp\d3d10umd-<pid>.log）里本探针要读的四种行（写出处见 mesa 树
 * src/gallium/frontends/d3d10umd/common/SharedSync.cpp 与 src/gallium/drivers/panfrost/pan_job.c）：
 *   SharedSync #<n> (<入口>): hAllocation=0x… [MiscFlags=… BindFlags=… opened=<0|1>] barrier on group=… timeouts=<t> …
 *   SharedSync skip #<n> (<入口>): hAllocation=0x… MiscFlags=… BindFlags=… opened=0: …
 *   MESA: info: panfrost: batch #<b>: thread local storage block created: … bytes in all (0x<大小>); #<k> of this kind
 *   === log capped …
 * 两种 SharedSync 行都限频（头几次各一行，之后抽样），所以这里只用"有没有"与最大值，不用行数当次数。
 * 入口名是 ResourceMap 与 ResourceUpdateSubResourceUP 两个（CPU 访问前做屏障的两处）。
 */
#define CSC_TLS_LARGE_BYTES 0x4c00000u

typedef struct {
  unsigned lines;              /* 读过的行数 */
  unsigned barrier_map;        /* SharedSync # 行，入口 ResourceMap */
  unsigned barrier_update;     /* SharedSync # 行，入口 ResourceUpdateSubResourceUP */
  unsigned barrier_opened;     /* 其中带 opened=1 的 */
  unsigned skip_map;           /* SharedSync skip # 行，入口 ResourceMap */
  unsigned skip_update;        /* SharedSync skip # 行，入口 ResourceUpdateSubResourceUP */
  unsigned timeouts_max;       /* SharedSync # 行里 timeouts= 的最大值 */
  unsigned tls_created;        /* 线程栈块新建行 */
  unsigned tls_large;          /* 其中整块 0x4c00000 的 */
  unsigned tls_kind_max;       /* 行尾 "#<k> of this kind" 的最大 k（这一进程累计新建的块数） */
  unsigned tls_per_thread_max; /* "<n> bytes per thread requested" 的最大 n */
  unsigned capped;             /* "=== log capped" 行 */
  char first_barrier_map[200]; /* 第一条 ResourceMap 屏障行的开头（写进 ERR 的 ctx） */
} csc_umd_scan;

static inline void
csc_umd_init(csc_umd_scan *s)
{
  memset(s, 0, sizeof(*s));
}

/* 在 s 里找 key 之后的十进制数；没有返回 0 并置 *found 为 0 */
static inline unsigned long
csc_num_after(const char *s, const char *key, int *found)
{
  const char *p = strstr(s, key);
  char *end = NULL;
  unsigned long v;

  if (found) {
    *found = 0;
  }
  if (!p) {
    return 0;
  }
  p += strlen(key);
  v = strtoul(p, &end, 10);
  if (end == p) {
    return 0;
  }
  if (found) {
    *found = 1;
  }
  return v;
}

/* 行首是否为 prefix 后跟 '#' 与数字，再跟 " (<入口>):"；是时把入口名写进 where 并返回 1 */
static inline int
csc_umd_entry(const char *line, const char *prefix, char *where, size_t n)
{
  size_t pl = strlen(prefix);
  const char *p, *q;

  if (strncmp(line, prefix, pl) != 0 || line[pl] != '#') {
    return 0;
  }
  p = line + pl + 1;
  if (*p < '0' || *p > '9') {
    return 0;
  }
  while (*p >= '0' && *p <= '9') {
    p++;
  }
  if (p[0] != ' ' || p[1] != '(') {
    return 0;
  }
  p += 2;
  q = strchr(p, ')');
  if (!q || q[1] != ':') {
    return 0;
  }
  if ((size_t)(q - p) + 1 > n) {
    return 0;
  }
  memcpy(where, p, (size_t)(q - p));
  where[q - p] = 0;
  return 1;
}

static inline void
csc_umd_line(csc_umd_scan *s, const char *line)
{
  char where[64];
  int found = 0;
  unsigned long v;

  s->lines++;
  if (csc_umd_entry(line, "SharedSync skip ", where, sizeof(where))) {
    if (strcmp(where, "ResourceMap") == 0) {
      s->skip_map++;
    } else if (strcmp(where, "ResourceUpdateSubResourceUP") == 0) {
      s->skip_update++;
    }
    return;
  }
  if (csc_umd_entry(line, "SharedSync ", where, sizeof(where))) {
    if (strcmp(where, "ResourceMap") == 0) {
      if (s->barrier_map == 0) {
        snprintf(s->first_barrier_map, sizeof(s->first_barrier_map), "%.*s", 150, line);
      }
      s->barrier_map++;
    } else if (strcmp(where, "ResourceUpdateSubResourceUP") == 0) {
      s->barrier_update++;
    }
    if (strstr(line, " opened=1 ")) {
      s->barrier_opened++;
    }
    v = csc_num_after(line, " timeouts=", &found);
    if (found && v > s->timeouts_max) {
      s->timeouts_max = (unsigned)v;
    }
    return;
  }
  if (strstr(line, "thread local storage block created:")) {
    s->tls_created++;
    v = csc_num_after(line, "bytes in all (0x", &found);
    if (found) {
      /* 括号里是十六进制：重读一次 */
      const char *p = strstr(line, "bytes in all (0x") + strlen("bytes in all (0x");
      unsigned long hex = strtoul(p, NULL, 16);
      if (hex == CSC_TLS_LARGE_BYTES) {
        s->tls_large++;
      }
    }
    v = csc_num_after(line, "; #", &found);
    if (found && v > s->tls_kind_max) {
      s->tls_kind_max = (unsigned)v;
    }
    v = csc_num_after(line, "created: ", &found);
    if (found && v > s->tls_per_thread_max) {
      s->tls_per_thread_max = (unsigned)v;
    }
    return;
  }
  if (strncmp(line, "=== log capped", 14) == 0) {
    s->capped++;
  }
}

/* 一整段文本（\n 或 \r\n 分行）逐行扫描 */
static inline void
csc_umd_text(csc_umd_scan *s, const char *text, size_t len)
{
  char line[2048];
  size_t i = 0;

  while (i < len) {
    size_t k = 0;
    while (i < len && text[i] != '\n') {
      if (k + 1 < sizeof(line) && text[i] != '\r') {
        line[k++] = text[i];
      }
      i++;
    }
    line[k] = 0;
    if (i < len) {
      i++;
    }
    csc_umd_line(s, line);
  }
}

/* ---- 4. NV12 平面的取样 ---------------------------------------------------------------------------------------------- */

/* 色度平面上以亮度坐标 (fx, fy) 为中心、亮度半宽 hx、半高 hy 的矩形里 Cb 与 Cr 的均值（行距 pitch 字节，
 * 色度平面 width/2 x height/2 对，每对两个字节）。矩形为空时两者为 -1。 */
static inline void
csc_nv12_mean_uv(const uint8_t *uv, size_t pitch, int width, int height, double fx, double fy, double hx, double hy,
                 double *cb, double *cr)
{
  int cw = width / 2, ch = height / 2;
  int x0 = (int)((fx - hx) / 2.0 + 0.5), x1 = (int)((fx + hx) / 2.0 + 0.5);
  int y0 = (int)((fy - hy) / 2.0 + 0.5), y1 = (int)((fy + hy) / 2.0 + 0.5);
  double su = 0.0, sv = 0.0;
  long n = 0;
  int i, j;

  if (x1 <= x0) x1 = x0 + 1;
  if (y1 <= y0) y1 = y0 + 1;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > cw) x1 = cw;
  if (y1 > ch) y1 = ch;
  for (j = y0; j < y1; j++) {
    for (i = x0; i < x1; i++) {
      su += uv[(size_t)j * pitch + 2u * (size_t)i];
      sv += uv[(size_t)j * pitch + 2u * (size_t)i + 1u];
      n++;
    }
  }
  *cb = n ? su / (double)n : -1.0;
  *cr = n ? sv / (double)n : -1.0;
}

/*
 * 灰阶块的容差（码值）。BT.709 有限范围下 RGB 16 的亮度是 29.74，误用全范围时是 16，相差 14；RGB 235 分别是
 * 217.82 与 235，相差 17。容差取 4：不到 14 的一半，能分开两种范围；又大于 UNORM 取整（0.5）、视频处理器的
 * 系数取整与 H.264 量化在平坦块上的偏差。灰色的色度是 128，同一容差。
 */
#define CSC_PATCH_TOL 4.0
#define CSC_PATCH_BASIS "BT.709-limited,tol=4<half(full-vs-limited gap 14)"

typedef struct {
  int marker_ok;        /* 标记解出且 CRC 相符 */
  unsigned count;       /* 解出的计数 */
  double y[2];          /* 两块灰阶的亮度均值 */
  double cb[2], cr[2];  /* 两块灰阶的色度均值（没有色度平面时为 -1） */
  double want_y[2];     /* 期望亮度（未取整） */
  int patch_ok;         /* 亮度与色度都在容差内 */
  double margin;        /* 标记格心到门限的最小距离 */
} csc_frame_check;

/* 核一帧 NV12（亮度行距 ypitch；uv 为 NULL 时不核色度）。返回 1 表示标记与灰阶都对。
 * 灰阶块按 1 倍位置取（转换与编码都不缩放）。 */
static inline int
csc_check_nv12(const uint8_t *y, size_t ypitch, const uint8_t *uv, size_t uvpitch, int width, int height,
               csc_frame_check *out)
{
  cmk_read r;
  int k;

  memset(out, 0, sizeof(*out));
  out->marker_ok = cmk_decode(y, ypitch, width, height, &r);
  out->count = r.count;
  out->margin = r.found ? r.margin : 0.0;
  out->patch_ok = 1;
  for (k = 0; k < 2; k++) {
    cmk_rect pr = cmk_patch_rect(k);
    double fx = (pr.x0 + pr.x1) / 2.0, fy = (pr.y0 + pr.y1) / 2.0;
    double hx = (pr.x1 - pr.x0) / 4.0, hy = (pr.y1 - pr.y0) / 4.0;
    out->want_y[k] = cmk_patch_expect_y(k);
    out->y[k] = cmk_mean(y, ypitch, width, height, fx, fy, hx, hy);
    if (out->y[k] < out->want_y[k] - CSC_PATCH_TOL || out->y[k] > out->want_y[k] + CSC_PATCH_TOL) {
      out->patch_ok = 0;
    }
    if (uv) {
      csc_nv12_mean_uv(uv, uvpitch, width, height, fx, fy, hx, hy, &out->cb[k], &out->cr[k]);
      if (out->cb[k] < 128.0 - CSC_PATCH_TOL || out->cb[k] > 128.0 + CSC_PATCH_TOL ||
          out->cr[k] < 128.0 - CSC_PATCH_TOL || out->cr[k] > 128.0 + CSC_PATCH_TOL) {
        out->patch_ok = 0;
      }
    } else {
      out->cb[k] = out->cr[k] = -1.0;
    }
  }
  return out->marker_ok && out->patch_ok;
}

/* ---- 5. 尺寸 --------------------------------------------------------------------------------------------------------- */

/* 尺寸取偶数并不小于画面的最小尺寸；返回 1 表示原值可用（未改动）。没有给尺寸时（0）取录到的 1920 x 1080。 */
#define CSC_DEFAULT_WIDTH  1920
#define CSC_DEFAULT_HEIGHT 1080
#define CSC_MAX_DIM        8192

static inline int
csc_fix_size(int *w, int *h)
{
  int ow = *w, oh = *h;
  if (*w <= 0 || *h <= 0) {
    *w = CSC_DEFAULT_WIDTH;
    *h = CSC_DEFAULT_HEIGHT;
    return 0;
  }
  if (*w > CSC_MAX_DIM) *w = CSC_MAX_DIM;
  if (*h > CSC_MAX_DIM) *h = CSC_MAX_DIM;
  *w &= ~1;
  *h &= ~1;
  if (*w < CMK_MIN_WIDTH) *w = CMK_MIN_WIDTH;
  if (*h < CMK_MIN_HEIGHT) *h = CMK_MIN_HEIGHT;
  return *w == ow && *h == oh;
}

/* ---- 视频处理核对的节拍 ---------------------------------------------------------------------------------------------- */

/* 视频处理核对按时间每 CSC_VP_PERIOD_MS 一次，第一次在主循环开始后 CSC_VP_FIRST_MS。不按帧号数节拍：开发板上
 * 转换一帧要几百毫秒（10 s 只跑 27 帧），按"每 60 帧一次"的节拍一次都轮不到，这一项因此判 FAIL（blt=0）。
 * 到点时回 1，并把 *next_ms 推到 now_ms + CSC_VP_PERIOD_MS；没到点回 0。 */
#define CSC_VP_FIRST_MS  500.0
#define CSC_VP_PERIOD_MS 1000.0

static inline int
csc_vp_due(double now_ms, double *next_ms)
{
  if (now_ms < *next_ms) return 0;
  *next_ms = now_ms + CSC_VP_PERIOD_MS;
  return 1;
}

#endif /* GPUWIN_CASTSIM_CORE_H */
