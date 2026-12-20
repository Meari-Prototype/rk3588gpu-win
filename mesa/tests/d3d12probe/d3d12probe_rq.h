/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_rq.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -rq 组：在计算、像素、顶点三个着色器阶段里做内联光线查询，逐条光线写
 * 记录读回，与同一场景的参照公式算出的期望值对照。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_rtas.h 之后包含一次，不单独编译。场景、缓冲与
 * 队列的建法、命令列表的执行等待、看门狗限时全部复用 -rtas 组：加速结构由
 * d12p_rtas_scene_create 建出，顶层结构的克隆、压缩与反序列化三份副本由
 * d12p_rtas_copy_roundtrip 建出。本文件自己的看门狗按步限时（见看门狗一节），与
 * -tile、-rtas 按整组限时的两个不同；超时打印 WATCHDOG 行并以退出码 4 结束。
 *
 * 光线（与 vkray 共用同一份场景，见 expect.txt 的 probe scene 一节）：16×16 的网格，
 * 第 j*16+i 条光线的起点是 ((i+0.3)*0.25, (j+0.3)*0.25, 0)，方向 (0,0,1)，tmin 0.001；
 * 每个线程、像素或顶点一条光线。遍历规则：非不透明三角形候选一律提交，程序化候选按
 * AABB 沿 +z 的进入距离提交。记录是 8 个 uint：状态（0 未命中、1 三角形、2 程序化）、
 * InstanceID、InstanceIndex、PrimitiveIndex、GeometryID、asuint(t)、asuint(重心 x)、
 * asuint(重心 y)。
 *
 * 子测试（次序固定，每项一行 TEST 行）：
 *   rq_caps      打印 D3D12_OPTIONS5 的 RaytracingTier 与设备回答的最高着色器模型。
 *                层级低于 1.1（值 11）时其余子测试整组 SKIP reason=raytracing_tier_<值>；
 *                给了 -force 时照常建资源与管线状态并把每一步的 hr 打进判定行，用于记录
 *                层级为 0 时运行时把哪些调用交给驱动。
 *   rq_cs_<遍>   九遍计算着色器（A_none、B_mask01、C_cull_back、D_cull_front、
 *                E_skip_procedural、F_skip_triangles、G_cull_non_opaque、H_tmax_4_5、
 *                I_force_opaque_first_hit），每遍的掩码、tmax 与动态光线标志取自
 *                expect.txt。加速结构从描述符表的 t0 取。
 *   rq_cs_root_A 同一份计算着色器另编的一份：加速结构从根 SRV 的 t2 取，结果应当与
 *                rq_cs_A 相同。两种取法用的地址相同，探针只绑实际使用的那一路。
 *   rq_ps_A      像素段：盖满 16×16 离屏渲染目标的四边形，像素 (i,j) 发第 j*16+i 条光线，
 *                记录写进 UAV；渲染目标本身输出常量色 RGBA(0.25,0.5,0.75,1)，不读回比对。
 *   rq_ps_C      像素段，第三遍（只留程序化命中），旁证正反面约定。
 *   rq_vs_A      顶点段：256 个点，每个顶点一条光线，记录写进记录缓冲的第二半。
 *   rq_copies    顶层结构的克隆、压缩、反序列化三份副本各跑一遍 A_none。
 *
 * 判据：每遍的分组计数（状态、InstanceID、几何号三元组的条数）与整数校验和与 expect.txt
 * 相同；各组首条光线的 t 与重心坐标与 expect.txt 的同一组相差不超过 1e-5；其余光线按
 * 同一公式在探针里算（d12p_rq_reference_ray，按三角形与 AABB 的求交公式
 * 写），整数字段逐位相同、浮点字段相差不超过 1e-5。不符时打印前四条不符光线的下标与
 * 记录。
 *
 * 整组按 11_0 建一次设备；看门狗每一步缺省 60000 ms（-t 改）。不开窗口：像素一支画进 16×16
 * 的离屏渲染目标，不呈现；屏幕上不绘制任何内容。
 *
 * 计算一支按一个线程一个工作组派发：派发 16×16×1 个工作组，每组一个线程，合计 256 条
 * 光线。WARP 上一个工作组里同时有 256 个线程做光线查询时，同一条光线的结果会随派发
 * 变化，见 rq_cs.hlsl 文件头的说明。
 */
#ifndef D12PROBE_RQ_H
#define D12PROBE_RQ_H

#include "d3d12probe_rq_dxil.h"

/* 明细行的前缀 */
#define D12P_RQ_TAG "D12P-RQ"

/* 光线的网格与记录 */
#define D12P_RQ_GRID 16u
#define D12P_RQ_RAYS (D12P_RQ_GRID * D12P_RQ_GRID)
#define D12P_RQ_REC 8u
#define D12P_RQ_STEP 0.25
#define D12P_RQ_OFFSET 0.3
#define D12P_RQ_TMIN 0.001f

/* 记录缓冲的元素数：前一半给计算与像素两支，后一半给顶点一支 */
#define D12P_RQ_REC_UINTS (D12P_RQ_RAYS * D12P_RQ_REC)
#define D12P_RQ_BUF_UINTS (2u * D12P_RQ_REC_UINTS)
#define D12P_RQ_BUF_BYTES ((UINT64)D12P_RQ_BUF_UINTS * 4ull)

/* 根常量：与三份着色器的 RqParams 逐项对应 */
typedef struct D12P_RQ_PARAMS {
   float dir[3];     /* 光线方向 */
   float step;       /* 网格步长 */
   float offset;     /* 网格起点偏移（以步长为单位） */
   float tmin;
   float tmax;
   unsigned mask;    /* 实例掩码 */
   unsigned flags;   /* 动态光线标志 */
   unsigned record_base; /* 本支光线在记录缓冲里的起始元素 */
} D12P_RQ_PARAMS;

_Static_assert(sizeof(D12P_RQ_PARAMS) == 10u * sizeof(unsigned),
               "root constants must be ten dwords so that they match RqParams");

/* 一组期望：状态、InstanceID、几何号、条数、首条光线的序号与其 t 与重心坐标 */
typedef struct D12P_RQ_GROUP_EXPECT {
   unsigned status;
   unsigned iid;
   unsigned geom;
   unsigned count;
   unsigned first_ray;
   float t;
   float bary_x;
   float bary_y;
} D12P_RQ_GROUP_EXPECT;

/* 一遍的期望：光线标志、掩码、tmax 与整数校验和 */
typedef struct D12P_RQ_PASS {
   const char *name;
   unsigned flags;
   unsigned mask;
   float tmax;
   unsigned checksum;
   const D12P_RQ_GROUP_EXPECT *groups;
   unsigned group_count;
} D12P_RQ_PASS;

/* 九遍的分组期望：状态、InstanceID、几何号、条数、首条光线的序号与其 t 与重心坐标，
 * 以及整数校验和。数值按场景的实例表与下面的参照公式算出，
 * 不在此处手工推算平铺常量。 */
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_A_none[] = {
   { 0, 0, 0, 172, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_B_mask01[] = {
   { 0, 0, 0, 236, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 10, 0, 5.000000f, 0.075000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_C_cull_back[] = {
   { 0, 0, 0, 252, 0, 0.000000f, 0.000000f, 0.000000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_D_cull_front[] = {
   { 0, 0, 0, 172, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_E_skip_procedural[] = {
   { 0, 0, 0, 176, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_F_skip_triangles[] = {
   { 0, 0, 0, 252, 0, 0.000000f, 0.000000f, 0.000000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_G_cull_non_opaque[] = {
   { 0, 0, 0, 210, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 7, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_H_tmax_4_5[] = {
   { 0, 0, 0, 248, 2, 0.000000f, 0.000000f, 0.000000f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const D12P_RQ_GROUP_EXPECT d12p_rq_groups_I_force_opaque_first_hit[] = {
   { 0, 0, 0, 236, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 10, 0, 5.000000f, 0.075000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};

static const D12P_RQ_PASS d12p_rq_passes[] = {
   { "A_none", 0x000, 0xff, 100.0f, 2363, d12p_rq_groups_A_none, 8 },
   { "B_mask01", 0x000, 0x01, 100.0f, 494, d12p_rq_groups_B_mask01, 4 },
   { "C_cull_back", 0x010, 0xff, 100.0f, 128, d12p_rq_groups_C_cull_back, 2 },
   { "D_cull_front", 0x020, 0xff, 100.0f, 2363, d12p_rq_groups_D_cull_front, 8 },
   { "E_skip_procedural", 0x200, 0xff, 100.0f, 2235, d12p_rq_groups_E_skip_procedural, 7 },
   { "F_skip_triangles", 0x100, 0xff, 100.0f, 128, d12p_rq_groups_F_skip_triangles, 2 },
   { "G_cull_non_opaque", 0x080, 0xff, 100.0f, 1191, d12p_rq_groups_G_cull_non_opaque, 4 },
   { "H_tmax_4_5", 0x000, 0xff, 4.5f, 277, d12p_rq_groups_H_tmax_4_5, 4 },
   { "I_force_opaque_first_hit", 0x005, 0x01, 100.0f, 494, d12p_rq_groups_I_force_opaque_first_hit, 4 },
};

enum {
   D12P_RQ_PASS_A = 0, /* 九遍的序号，rq_ps_C 用 2 */
   D12P_RQ_PASS_C = 2
};

/* ---- 看门狗 ----------------------------------------------------------------
 * 超时打印当前子测试与步骤后终止进程，退出码 4。主线程可能阻塞在驱动调用里，因此不走
 * DLL 卸载与 atexit。
 *
 * 限时按步计：d12p_rq_wd_mark 每换一个子测试或步骤就重新起算，同一步超过限时（缺省
 * 60000 ms，-t 改）仍未结束才判为挂住，WATCHDOG 行的 elapsed_ms 是这一步的用时。
 * 看门狗用来发现挂住，不限整组的总用时：转译运行的 x64 探针在开发板上建一份管线状态要
 * 数秒，整组的总用时随管线状态的个数增长，按总用时计会把慢当成挂住。 */
typedef struct D12P_RQ_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_RQ_WD;

/* 当前这一步开始时的计数器读数（d12p_ticks）。主线程写、看门狗线程读，经 Interlocked
 * 存取，两个线程看到的都是完整的 64 位值。 */
static volatile LONG64 g_rq_wd_t0;
static volatile unsigned g_rq_wd_idx;
static const char *volatile g_rq_wd_test = "start";
static const char *volatile g_rq_wd_step = "start";

static void
d12p_rq_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_rq_wd_idx = idx;
   g_rq_wd_test = test;
   g_rq_wd_step = step;
   InterlockedExchange64(&g_rq_wd_t0, (LONG64)d12p_ticks());
}

static DWORD WINAPI
d12p_rq_watchdog(LPVOID arg)
{
   D12P_RQ_WD *wd = (D12P_RQ_WD *)arg;

   for (;;) {
      /* 按当前这一步的起点算已用的时间；不到限时就只等剩下的一段，醒来后按那时的起点
       * 重算（期间换过步骤时起点已经更新，剩下的一段随之变长）。 */
      const unsigned long long t0 = (unsigned long long)InterlockedCompareExchange64(&g_rq_wd_t0, 0, 0);
      const unsigned long long step_ms = d12p_us_since(t0) / 1000ull;

      if (step_ms >= (unsigned long long)d12p_share_ms) {
         printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu\n", D12P_RQ_TAG, g_rq_wd_idx, g_rq_wd_test,
                g_rq_wd_step, step_ms);
         printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
         TerminateProcess(GetCurrentProcess(), 4);
         return 0;
      }
      if (WaitForSingleObject(wd->stop, (DWORD)((unsigned long long)d12p_share_ms - step_ms)) != WAIT_TIMEOUT)
         return 0;
   }
}

static int
d12p_rq_wd_start(D12P_RQ_WD *wd)
{
   memset(wd, 0, sizeof(*wd));
   d12p_rq_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_rq_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_rq_wd_stop(D12P_RQ_WD *wd)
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

/* ---- 记录的解释 ------------------------------------------------------------ */

static float
d12p_rq_asfloat(unsigned u)
{
   float f;

   memcpy(&f, &u, sizeof(f));
   return f;
}

static unsigned
d12p_rq_asuint(float f)
{
   unsigned u;

   memcpy(&u, &f, sizeof(u));
   return u;
}

/* 参照命中：光线沿 +z 与 z=const 平面上的三角形求交。做法与三角形求交公式
 * 相同（重心坐标按物体空间算，缩放与平移把世界坐标换成物体坐标）。det 为负表示屏幕上
 * 从光线起点看去是顺时针，按规范是正面；本场景的两个三角形 det 为正，是背面。 */
typedef struct D12P_RQ_HIT {
   double t;
   double u;
   double v;
   int front;
} D12P_RQ_HIT;

static int
d12p_rq_tri_hit(double ox, double oy, const float tri[3][3], double s, double tx, double ty, double tz,
                D12P_RQ_HIT *h)
{
   const double lx = (ox - tx) / s;
   const double ly = (oy - ty) / s;
   const double x0 = tri[0][0], y0 = tri[0][1];
   const double x1 = tri[1][0], y1 = tri[1][1];
   const double x2 = tri[2][0], y2 = tri[2][1];
   const double det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
   const double u = ((lx - x0) * (y2 - y0) - (x2 - x0) * (ly - y0)) / det;
   const double v = ((x1 - x0) * (ly - y0) - (lx - x0) * (y1 - y0)) / det;

   /* 共边的两个三角形各占一半：u、v 与 u+v 与 1 的三种边界都判给另一半 */
   if (!(u > 0.0 && v > 0.0 && u + v < 1.0))
      return 0;
   h->t = tz;
   h->u = u;
   h->v = v;
   h->front = det < 0.0;
   return 1;
}

/* 参照命中：光线沿 +z 进入物体空间的 AABB。t 是进入面的世界空间距离 */
static int
d12p_rq_box_hit(double ox, double oy, double s, double tx, double ty, double tz, double *out_t)
{
   const double lx = (ox - tx) / s;
   const double ly = (oy - ty) / s;

   if (!(d12p_rtas_box_min[0] < lx && lx < d12p_rtas_box_max[0] && d12p_rtas_box_min[1] < ly &&
         ly < d12p_rtas_box_max[1]))
      return 0;
   *out_t = tz + (double)d12p_rtas_box_min[2] * s;
   return 1;
}

/* 第 j*16+i 条光线的参照记录：按实例表逐个实例求候选、取最近的命中，再按一遍的光线标志、
 * 掩码与 tmax 过滤。与下面的 PASSES 循环逐句对应。 */
static void
d12p_rq_reference_ray(const D12P_RQ_PASS *p, unsigned i, unsigned j, unsigned *rec)
{
   const double ox = (i + D12P_RQ_OFFSET) * D12P_RQ_STEP;
   const double oy = (j + D12P_RQ_OFFSET) * D12P_RQ_STEP;
   double best_t = 0.0, best_u = 0.0, best_v = 0.0;
   unsigned best_status = 0, best_iid = 0, best_inst = 0, best_geom = 0;
   unsigned k;
   int found = 0;

   for (k = 0; k < D12P_RQ_REC; k++)
      rec[k] = 0u;

   for (k = 0; k < 4u; k++) {
      const unsigned iid = d12p_rtas_inst_table[k].id;
      const double s = d12p_rtas_inst_table[k].scale;
      const double tx = d12p_rtas_inst_table[k].tx, ty = d12p_rtas_inst_table[k].ty;
      const double tz = d12p_rtas_inst_table[k].tz;

      if (!(d12p_rtas_inst_table[k].mask & p->mask))
         continue;

      if (d12p_rtas_inst_table[k].blas == D12P_RTAS_BLAS0) {
         unsigned g;

         if (p->flags & D3D12_RAY_FLAG_SKIP_TRIANGLES)
            continue;
         for (g = 0; g < 2u; g++) {
            D12P_RQ_HIT h;
            int opaque = (g == 0u);

            if (!d12p_rq_tri_hit(ox, oy, &d12p_rtas_tri_verts[g * 3u], s, tx, ty, tz, &h))
               continue;
            if (p->flags & D3D12_RAY_FLAG_FORCE_OPAQUE)
               opaque = 1;
            if ((p->flags & D3D12_RAY_FLAG_CULL_NON_OPAQUE) && !opaque)
               continue;
            if ((p->flags & D3D12_RAY_FLAG_CULL_BACK_FACING_TRIANGLES) && !h.front)
               continue;
            if ((p->flags & D3D12_RAY_FLAG_CULL_FRONT_FACING_TRIANGLES) && h.front)
               continue;
            if (h.t < (double)D12P_RQ_TMIN || h.t > (double)p->tmax)
               continue;
            if (!found || h.t < best_t) {
               found = 1;
               best_t = h.t;
               best_u = h.u;
               best_v = h.v;
               best_status = 1u;
               best_iid = iid;
               best_inst = k;
               best_geom = g;
            }
         }
      } else {
         double t = 0.0;
         int opaque = (p->flags & D3D12_RAY_FLAG_FORCE_OPAQUE) ? 1 : 0;

         if (p->flags & D3D12_RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES)
            continue;
         if (!d12p_rq_box_hit(ox, oy, s, tx, ty, tz, &t))
            continue;
         if ((p->flags & D3D12_RAY_FLAG_CULL_NON_OPAQUE) && !opaque)
            continue;
         if (t < (double)D12P_RQ_TMIN || t > (double)p->tmax)
            continue;
         if (!found || t < best_t) {
            found = 1;
            best_t = t;
            best_u = 0.0;
            best_v = 0.0;
            best_status = 2u;
            best_iid = iid;
            best_inst = k;
            best_geom = 0u;
         }
      }
   }

   if (!found)
      return;
   rec[0] = best_status;
   rec[1] = best_iid;
   rec[2] = best_inst;
   rec[3] = 0u; /* 每份几何只有一个图元 */
   rec[4] = best_geom;
   rec[5] = d12p_rq_asuint((float)best_t);
   rec[6] = d12p_rq_asuint((float)best_u);
   rec[7] = d12p_rq_asuint((float)best_v);
}

/* ---- 判据 ---------------------------------------------------------------- */

/* 把 256 条记录的分组计数写成 "状态/InstanceID/几何号:条数" 的逗号分隔串 */
#define D12P_RQ_GROUPS_MAX 16u
#define D12P_RQ_GROUPS_TEXT 512u

typedef struct D12P_RQ_TALLY {
   unsigned status;
   unsigned iid;
   unsigned geom;
   unsigned count;
} D12P_RQ_TALLY;

static unsigned
d12p_rq_tally(const unsigned *rec, D12P_RQ_TALLY *tally)
{
   unsigned n = 0, r;

   for (r = 0; r < D12P_RQ_RAYS; r++) {
      const unsigned *one = rec + r * D12P_RQ_REC;
      unsigned k;

      for (k = 0; k < n; k++) {
         if (tally[k].status == one[0] && tally[k].iid == one[1] && tally[k].geom == one[4]) {
            tally[k].count++;
            break;
         }
      }
      if (k == n && n < D12P_RQ_GROUPS_MAX) {
         tally[n].status = one[0];
         tally[n].iid = one[1];
         tally[n].geom = one[4];
         tally[n].count = 1u;
         n++;
      }
   }
   return n;
}

/* 分组计数串。分组多于一格时按插入次序写，判定另按 expect.txt 的次序逐个核对 */
static void
d12p_rq_groups_text(const D12P_RQ_TALLY *tally, unsigned n, char *out, size_t outsz)
{
   size_t used = 0;
   unsigned k;

   out[0] = '\0';
   for (k = 0; k < n; k++) {
      const int wrote = snprintf(out + used, outsz - used, "%s%u/%u/%u:%u", k ? "," : "", tally[k].status,
                                 tally[k].iid, tally[k].geom, tally[k].count);

      if (wrote < 0 || (size_t)wrote >= outsz - used)
         break;
      used += (size_t)wrote;
   }
}

/* 一条记录的 8 个 uint 写成十六进制串 */
static void
d12p_rq_record_text(const unsigned *rec, char *out, size_t outsz)
{
   (void)snprintf(out, outsz, "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x", rec[0], rec[1], rec[2],
                  rec[3], rec[4], rec[5], rec[6], rec[7]);
}

/* 一条光线与参照记录的比对：整数字段逐位相同，t 与重心坐标相差不超过 1e-5 */
static int
d12p_rq_ray_ok(const unsigned *got, const unsigned *want, const char **field)
{
   unsigned k;

   for (k = 0; k < 5u; k++) {
      if (got[k] != want[k]) {
         *field = (k == 0) ? "status" : (k == 1) ? "instance_id" : (k == 2) ? "instance_index"
                  : (k == 3) ? "primitive_index" : "geometry_index";
         return 0;
      }
   }
   for (k = 5u; k < D12P_RQ_REC; k++) {
      if (fabsf(d12p_rq_asfloat(got[k]) - d12p_rq_asfloat(want[k])) > 1e-5f) {
         *field = (k == 5u) ? "t" : (k == 6u) ? "bary_x" : "bary_y";
         return 0;
      }
   }
   return 1;
}

/* 一遍的判定：分组计数与整数校验和、各组首条光线的 t 与重心坐标、其余光线的整条记录。
 * 通过返回 1；不通过时把第一处不符写进 why，并打印最多四条不符光线的下标与记录。 */
static int
d12p_rq_judge(unsigned idx, const char *test, const char *extra, unsigned pass, const unsigned *rec, char *why,
              size_t whysz)
{
   const D12P_RQ_PASS *p = &d12p_rq_passes[pass];
   D12P_RQ_TALLY tally[D12P_RQ_GROUPS_MAX];
   char groups[D12P_RQ_GROUPS_TEXT];
   unsigned n, r, k, bad_rays = 0, bad_groups = 0, bad_first = 0, bad_sum = 0, sum = 0;
   int ok = 1;

   memset(tally, 0, sizeof(tally));
   n = d12p_rq_tally(rec, tally);
   d12p_rq_groups_text(tally, n, groups, sizeof(groups));

   for (r = 0; r < D12P_RQ_RAYS; r++) {
      const unsigned *one = rec + r * D12P_RQ_REC;

      for (k = 0; k < 5u; k++)
         sum = (sum + (k + 1u) * one[k]) & 0xffffffffu;
   }
   if (sum != p->checksum)
      bad_sum = 1;

   /* 分组计数：每个期望分组都要在实测的计分里找到同一条数 */
   for (k = 0; k < p->group_count; k++) {
      unsigned t;

      for (t = 0; t < n; t++) {
         if (tally[t].status == p->groups[k].status && tally[t].iid == p->groups[k].iid &&
             tally[t].geom == p->groups[k].geom)
            break;
      }
      if (t != n && tally[t].count == p->groups[k].count)
         continue;
      bad_groups++;
   }
   if (n != p->group_count)
      bad_groups++;

   /* 各组首条光线：t 与重心坐标与 expect.txt 的同一条相差不超过 1e-5 */
   for (k = 0; k < p->group_count; k++) {
      const unsigned *one = rec + p->groups[k].first_ray * D12P_RQ_REC;

      if (fabsf(d12p_rq_asfloat(one[5]) - p->groups[k].t) > 1e-5f ||
          fabsf(d12p_rq_asfloat(one[6]) - p->groups[k].bary_x) > 1e-5f ||
          fabsf(d12p_rq_asfloat(one[7]) - p->groups[k].bary_y) > 1e-5f)
         bad_first++;
   }

   /* 其余光线：与探针内按同一公式算出的参照记录逐条比对 */
   for (r = 0; r < D12P_RQ_RAYS; r++) {
      unsigned want[D12P_RQ_REC];
      const char *field = "?";

      d12p_rq_reference_ray(p, r % D12P_RQ_GRID, r / D12P_RQ_GRID, want);
      if (d12p_rq_ray_ok(rec + r * D12P_RQ_REC, want, &field))
         continue;
      bad_rays++;
      if (bad_rays <= 4u) {
         char got_text[128], want_text[128];

         d12p_rq_record_text(rec + r * D12P_RQ_REC, got_text, sizeof(got_text));
         d12p_rq_record_text(want, want_text, sizeof(want_text));
         printf("%s a%u test=%s%s ray=%u field=%s got=%s t=%.6f bary=(%.6f,%.6f) want=%s t=%.6f "
                "bary=(%.6f,%.6f)\n",
                D12P_RQ_TAG, idx, test, extra, r, field, got_text, d12p_rq_asfloat(rec[r * D12P_RQ_REC + 5u]),
                d12p_rq_asfloat(rec[r * D12P_RQ_REC + 6u]), d12p_rq_asfloat(rec[r * D12P_RQ_REC + 7u]),
                want_text, d12p_rq_asfloat(want[5]), d12p_rq_asfloat(want[6]), d12p_rq_asfloat(want[7]));
      }
   }

   printf("%s a%u test=%s%s pass=%s records=%u groups=%s checksum=%u expect_checksum=%u bad_groups=%u "
          "bad_first=%u bad_rays=%u\n",
          D12P_RQ_TAG, idx, test, extra, p->name, D12P_RQ_RAYS, groups, sum, p->checksum, bad_groups, bad_first,
          bad_rays);

   if (bad_sum) {
      ok = 0;
      (void)snprintf(why, whysz, "%s checksum=%u expect=%u", p->name, sum, p->checksum);
   } else if (bad_groups) {
      ok = 0;
      (void)snprintf(why, whysz, "%s groups=%s expect_groups=%u bad=%u", p->name, groups, p->group_count,
                     bad_groups);
   } else if (bad_first) {
      ok = 0;
      (void)snprintf(why, whysz, "%s first_ray_values_mismatch=%u", p->name, bad_first);
   } else if (bad_rays) {
      ok = 0;
      (void)snprintf(why, whysz, "%s records_mismatch=%u", p->name, bad_rays);
   }
   return ok;
}

/* ---- 管线状态 -------------------------------------------------------------- */

static const struct d12p_pso_dxil *
d12p_rq_dxil_find(const char *name)
{
   unsigned i;

   for (i = 0; i < d12p_rq_dxil_count; i++) {
      if (strcmp(d12p_rq_dxil_table[i].name, name) == 0)
         return &d12p_rq_dxil_table[i];
   }
   return NULL;
}

/* 一份根签名，四个参数：0 号根常量 b0（10 个双字），1 号描述符表的 t0 一个 SRV（加速
 * 结构），2 号根 SRV t2（同一个地址），3 号根 UAV u0（记录缓冲）。两份计算着色器各用
 * 一种加速结构取法，派发时只绑实际使用的那一路。 */
static HRESULT
d12p_rq_rs_create(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param[4];
   D3D12_DESCRIPTOR_RANGE range;
   const char *stage = "rs";

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   range.RegisterSpace = 0;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(param, 0, sizeof(param));
   param[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param[0].Constants.ShaderRegister = 0;
   param[0].Constants.RegisterSpace = 0;
   param[0].Constants.Num32BitValues = (UINT)(sizeof(D12P_RQ_PARAMS) / sizeof(unsigned));
   param[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param[1].DescriptorTable.NumDescriptorRanges = 1;
   param[1].DescriptorTable.pDescriptorRanges = &range;
   param[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
   param[2].Descriptor.ShaderRegister = 2;
   param[2].Descriptor.RegisterSpace = 0;
   param[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
   param[3].Descriptor.ShaderRegister = 0;
   param[3].Descriptor.RegisterSpace = 0;
   param[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 4;
   ver.Desc_1_0.pParameters = param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   /* 本组同时建计算与图形管线状态，图形一份要允许输入装配 */
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 计算管线状态：同一份着色器容器，加速结构取法只在着色器里不同 */
static HRESULT
d12p_rq_cs_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const char *name, ID3D12PipelineState **pso)
{
   const struct d12p_pso_dxil *sh = d12p_rq_dxil_find(name);

   *pso = NULL;
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;
   return d12p_pso_open_cs(dev, rs, sh, pso);
}

/* 图形管线状态：一个给像素一支（四边形加发光的像素段），一个给顶点一支（256 个点，
 * 没有像素段）。渲染目标是 16×16 的 R8G8B8A8_UNORM，剔除与深度都关。 */
static HRESULT
d12p_rq_gfx_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const char *vs_name, const char *ps_name,
                D3D12_PRIMITIVE_TOPOLOGY_TYPE topology, ID3D12PipelineState **pso)
{
   const struct d12p_pso_dxil *vs = d12p_rq_dxil_find(vs_name);
   const struct d12p_pso_dxil *ps = (ps_name != NULL) ? d12p_rq_dxil_find(ps_name) : NULL;
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   if (!d12p_pso_container_ok(vs) || (ps_name != NULL && !d12p_pso_container_ok(ps)))
      return E_FAIL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   if (ps != NULL) {
      desc.PS.pShaderBytecode = ps->bytes;
      desc.PS.BytecodeLength = ps->size;
   }
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.DepthStencilState.StencilEnable = FALSE;
   desc.SampleMask = UINT_MAX;
   desc.PrimitiveTopologyType = topology;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 一张 16×16 的离屏渲染目标与它的渲染目标视图 */
static int
d12p_rq_rt_create(ID3D12Device *dev, ID3D12Resource **rt, ID3D12DescriptorHeap **heap,
                  D3D12_CPU_DESCRIPTOR_HANDLE *rtv, char *why, size_t whysz)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RENDER_TARGET_VIEW_DESC rtv_desc;
   HRESULT hr;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = D12P_RQ_GRID;
   desc.Height = D12P_RQ_GRID;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
   *rt = NULL;
   hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_RENDER_TARGET, NULL, &IID_ID3D12Resource,
                                             (void **)rt);
   if (FAILED(hr) || *rt == NULL) {
      (void)snprintf(why, whysz, "step=rt_resource hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, heap);
   if (FAILED(hr) || *heap == NULL) {
      (void)snprintf(why, whysz, "step=rtv_heap hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   (*heap)->lpVtbl->GetCPUDescriptorHandleForHeapStart(*heap, rtv);
   memset(&rtv_desc, 0, sizeof(rtv_desc));
   rtv_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   rtv_desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
   dev->lpVtbl->CreateRenderTargetView(dev, *rt, &rtv_desc, *rtv);
   return 1;
}

/* 一支运行共用的对象：根签名、四份管线状态与离屏渲染目标 */
typedef struct D12P_RQ_CTX {
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso_cs;
   ID3D12PipelineState *pso_cs_root;
   ID3D12PipelineState *pso_ps;
   ID3D12PipelineState *pso_vs;
   ID3D12Resource *rt;
   ID3D12DescriptorHeap *rtv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
} D12P_RQ_CTX;

static int
d12p_rq_ctx_create(ID3D12Device *dev, D12P_RQ_CTX *c, char *why, size_t whysz)
{
   const char *step = "rs";
   HRESULT hr = E_FAIL;

   memset(c, 0, sizeof(*c));
   hr = d12p_rq_rs_create(dev, &c->rs);
   if (FAILED(hr) || c->rs == NULL)
      goto fail;
   step = "pso_cs";
   hr = d12p_rq_cs_pso(dev, c->rs, "rq_cs", &c->pso_cs);
   if (FAILED(hr) || c->pso_cs == NULL)
      goto fail;
   step = "pso_cs_root";
   hr = d12p_rq_cs_pso(dev, c->rs, "rq_cs_root", &c->pso_cs_root);
   if (FAILED(hr) || c->pso_cs_root == NULL)
      goto fail;
   step = "pso_ps";
   hr = d12p_rq_gfx_pso(dev, c->rs, "rq_quad_vs", "rq_ps", D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, &c->pso_ps);
   if (FAILED(hr) || c->pso_ps == NULL)
      goto fail;
   step = "pso_vs";
   hr = d12p_rq_gfx_pso(dev, c->rs, "rq_vs", NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, &c->pso_vs);
   if (FAILED(hr) || c->pso_vs == NULL)
      goto fail;
   step = "rt";
   if (!d12p_rq_rt_create(dev, &c->rt, &c->rtv_heap, &c->rtv, why, whysz))
      return 0;
   return 1;

fail:
   (void)snprintf(why, whysz, "step=%s hr=0x%08lx", step, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
   return 0;
}

static void
d12p_rq_ctx_destroy(D12P_RQ_CTX *c)
{
   if (c->rtv_heap != NULL)
      c->rtv_heap->lpVtbl->Release(c->rtv_heap);
   if (c->rt != NULL)
      c->rt->lpVtbl->Release(c->rt);
   if (c->pso_vs != NULL)
      c->pso_vs->lpVtbl->Release(c->pso_vs);
   if (c->pso_ps != NULL)
      c->pso_ps->lpVtbl->Release(c->pso_ps);
   if (c->pso_cs_root != NULL)
      c->pso_cs_root->lpVtbl->Release(c->pso_cs_root);
   if (c->pso_cs != NULL)
      c->pso_cs->lpVtbl->Release(c->pso_cs);
   if (c->rs != NULL)
      c->rs->lpVtbl->Release(c->rs);
   memset(c, 0, sizeof(*c));
}

/* 子测试的一条：阶段、加速结构取法、用哪一遍、用哪份副本 */
typedef struct D12P_RQ_ITEM {
   const char *name;
   char stage;      /* 'c' 计算、'p' 像素、'v' 顶点 */
   int root;        /* 计算支从根 SRV 的 t2 取加速结构 */
   unsigned pass;   /* d12p_rq_passes 的下标 */
   int copy;        /* -1 用顶层结构原件，0～2 用克隆、压缩、反序列化副本 */
} D12P_RQ_ITEM;

/* ---- 一次运行 -------------------------------------------------------------- */

/* 视口与裁剪框：整张 16×16 */
static void
d12p_rq_viewport(ID3D12GraphicsCommandList *cl)
{
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;

   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)D12P_RQ_GRID;
   vp.Height = (float)D12P_RQ_GRID;
   vp.MaxDepth = 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = (LONG)D12P_RQ_GRID;
   sc.bottom = (LONG)D12P_RQ_GRID;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
}

/* 绑资源、派发或绘制、读回 256 条记录。成功返回 1。
 *
 * 加速结构在描述符表的 t0 与根 SRV 的 t2 各占一个根参数，派发时只绑实际使用的那一路；
 * 记录缓冲走根 UAV 的 u0。像素与顶点两支把同一个正方形或点阵画进 16×16 的离屏目标，
 * 只为让对应的着色器阶段跑起来。 */
static int
d12p_rq_dispatch(ID3D12Device *dev, D12P_RQ_CTX *c, D12P_RTAS_SCENE *s, const D12P_RQ_ITEM *it, unsigned *rec,
                 char *why, size_t whysz)
{
   const D12P_RQ_PASS *p = &d12p_rq_passes[it->pass];
   ID3D12Resource *tlas = (it->copy < 0) ? s->as[D12P_RTAS_TLAS] : s->copy[it->copy];
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D12P_RQ_PARAMS params;
   D12P_RTAS_PASS pass;
   ID3D12Resource *rec_buf = NULL, *rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   D3D12_GPU_VIRTUAL_ADDRESS as_addr, rec_addr;
   const unsigned words = (unsigned)(sizeof(D12P_RQ_PARAMS) / sizeof(unsigned));
   const char *step = "tlas";
   void *mapped = NULL;
   HRESULT map_hr = E_FAIL;
   HRESULT hr = E_FAIL;
   int ok = 0;

   if (tlas == NULL) {
      (void)snprintf(why, whysz, "step=tlas copy=%d is null", it->copy);
      return 0;
   }
   as_addr = tlas->lpVtbl->GetGPUVirtualAddress(tlas);
   memset(&params, 0, sizeof(params));
   params.dir[0] = 0.0f;
   params.dir[1] = 0.0f;
   params.dir[2] = 1.0f;
   params.step = (float)D12P_RQ_STEP;
   params.offset = (float)D12P_RQ_OFFSET;
   params.tmin = D12P_RQ_TMIN;
   params.tmax = p->tmax;
   params.mask = p->mask;
   params.flags = p->flags;
   params.record_base = (it->stage == 'v') ? D12P_RQ_REC_UINTS : 0u;

   step = "rec";
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "rq_rec", D12P_RQ_BUF_BYTES, &rec_buf, why, whysz))
      goto done;
   step = "rb";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_RQ_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(hr) || rb == NULL) {
      (void)snprintf(why, whysz, "step=rb hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   step = "heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                           D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
   if (FAILED(hr) || heap == NULL) {
      (void)snprintf(why, whysz, "step=heap hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   /* 加速结构的 SRV：pResource 为空，地址写在描述符里；地址按 256 字节对齐由加速结构的
    * 缓冲保证 */
   memset(&srv, 0, sizeof(srv));
   srv.Format = DXGI_FORMAT_UNKNOWN;
   srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.RaytracingAccelerationStructure.Location = as_addr;
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu);
   heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
   dev->lpVtbl->CreateShaderResourceView(dev, NULL, &srv, cpu);

   step = "pass";
   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      goto done;
   rec_addr = rec_buf->lpVtbl->GetGPUVirtualAddress(rec_buf);
   if (it->stage == 'c') {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      cl->lpVtbl->SetComputeRootSignature(cl, c->rs);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetPipelineState(cl, it->root ? c->pso_cs_root : c->pso_cs);
      cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, words, &params, 0);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 3, rec_addr);
      if (it->root) {
         cl->lpVtbl->SetComputeRootShaderResourceView(cl, 2, as_addr);
      } else {
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, gpu);
      }
      cl->lpVtbl->Dispatch(cl, D12P_RQ_GRID, D12P_RQ_GRID, 1);
   } else {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const float clear[4] = { 0.25f, 0.5f, 0.75f, 1.0f };

      cl->lpVtbl->OMSetRenderTargets(cl, 1, &c->rtv, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, c->rtv, clear, 0, NULL);
      d12p_rq_viewport(cl);
      cl->lpVtbl->SetGraphicsRootSignature(cl, c->rs);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetPipelineState(cl, (it->stage == 'p') ? c->pso_ps : c->pso_vs);
      cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, words, &params, 0);
      cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 3, rec_addr);
      cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gpu);
      cl->lpVtbl->IASetPrimitiveTopology(cl, (it->stage == 'p') ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                                               : D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
      cl->lpVtbl->DrawInstanced(cl, (it->stage == 'p') ? 4u : D12P_RQ_RAYS, 1u, 0u, 0u);
   }
   /* 记录缓冲先对后续的拷贝可见，再转到拷贝源 */
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   d12p_compute_transition(pass.base.list, rec_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
   pass.base.list->lpVtbl->CopyBufferRegion(pass.base.list, rb, 0ull, rec_buf, 0ull, D12P_RQ_BUF_BYTES);
   step = "exec";
   if (!d12p_rtas_pass_exec(dev, &pass, why, whysz)) {
      d12p_rtas_pass_destroy(&pass);
      goto done;
   }
   d12p_rtas_pass_destroy(&pass);

   step = "map";
   mapped = d12p_rtas_map(rb, D12P_RQ_BUF_BYTES, &map_hr);
   if (mapped == NULL) {
      (void)snprintf(why, whysz, "step=map hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   memcpy(rec, (const unsigned char *)mapped + (size_t)params.record_base * sizeof(unsigned),
          (size_t)D12P_RQ_REC_UINTS * sizeof(unsigned));
   ok = 1;

done:
   if (mapped != NULL)
      d12p_rtas_unmap(rb);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (rec_buf != NULL)
      rec_buf->lpVtbl->Release(rec_buf);
   if (!ok && why[0] == '\0')
      (void)snprintf(why, whysz, "step=%s", step);
   return ok;
}

/* 一项子测试：跑一次、比对、打判定行 */
static void
d12p_rq_subtest(unsigned idx, ID3D12Device *dev, D12P_RQ_CTX *c, D12P_RTAS_SCENE *s, const D12P_RQ_ITEM *it)
{
   static unsigned rec[D12P_RQ_RAYS * D12P_RQ_REC];
   char why[192] = "";

   if (!d12p_rq_dispatch(dev, c, s, it, rec, why, sizeof(why))) {
      d12p_test(it->name, 0, why);
      return;
   }
   d12p_test(it->name, d12p_rq_judge(idx, it->name, "", it->pass, rec, why, sizeof(why)), why);
}

/* 三份顶层副本各跑一遍 A_none：克隆、压缩、反序列化 */
static void
d12p_rq_copies(unsigned idx, ID3D12Device *dev, D12P_RQ_CTX *c, D12P_RTAS_SCENE *s)
{
   static const char *const names[3] = { "clone", "compact", "deserialize" };
   static unsigned rec[D12P_RQ_RAYS * D12P_RQ_REC];
   char why[192] = "";
   char first_why[192] = "";
   unsigned k;
   int ok = 1;

   for (k = 0; k < 3u; k++) {
      D12P_RQ_ITEM it;
      char extra[32];

      memset(&it, 0, sizeof(it));
      it.name = "rq_copies";
      it.stage = 'c';
      it.root = 0;
      it.pass = D12P_RQ_PASS_A;
      it.copy = (int)k;
      memset(why, 0, sizeof(why));
      if (!d12p_rq_dispatch(dev, c, s, &it, rec, why, sizeof(why))) {
         printf("%s a%u test=rq_copies copy=%s %s\n", D12P_RQ_TAG, idx, names[k], why);
         if (ok)
            (void)snprintf(first_why, sizeof(first_why), "%s %s", names[k], why);
         ok = 0;
         continue;
      }
      (void)snprintf(extra, sizeof(extra), " copy=%s", names[k]);
      if (!d12p_rq_judge(idx, "rq_copies", extra, it.pass, rec, why, sizeof(why))) {
         if (ok)
            (void)snprintf(first_why, sizeof(first_why), "%s %s", names[k], why);
         ok = 0;
      }
   }
   d12p_test("rq_copies", ok, first_why);
}

/* ---- 组运行器 -------------------------------------------------------------- */

/* 固定的子测试表。第三列 0 表示加速结构从描述符表取，1 表示从根 SRV 取。rq_cs_<遍> 的
 * 次序与 d12p_rq_passes 相同。 */
static const D12P_RQ_ITEM d12p_rq_items[] = {
   { "rq_cs_A", 'c', 0, 0, -1 },
   { "rq_cs_B", 'c', 0, 1, -1 },
   { "rq_cs_C", 'c', 0, 2, -1 },
   { "rq_cs_D", 'c', 0, 3, -1 },
   { "rq_cs_E", 'c', 0, 4, -1 },
   { "rq_cs_F", 'c', 0, 5, -1 },
   { "rq_cs_G", 'c', 0, 6, -1 },
   { "rq_cs_H", 'c', 0, 7, -1 },
   { "rq_cs_I", 'c', 0, 8, -1 },
   { "rq_cs_root_A", 'c', 1, 0, -1 },
   { "rq_ps_A", 'p', 0, 0, -1 },
   { "rq_ps_C", 'p', 0, 2, -1 },
   { "rq_vs_A", 'v', 0, 0, -1 },
};

#define D12P_RQ_ITEM_COUNT (unsigned)(sizeof(d12p_rq_items) / sizeof(d12p_rq_items[0]))
/* 全组的判定行名字个数：rq_caps、上表各项与 rq_copies */
#define D12P_RQ_NAMES (D12P_RQ_ITEM_COUNT + 2u)

/* -only 核对用：第 i 个判定行的名字，次序同运行次序 */
static const char *
d12p_rq_name_at(unsigned i)
{
   if (i == 0u)
      return "rq_caps";
   if (i <= D12P_RQ_ITEM_COUNT)
      return d12p_rq_items[i - 1u].name;
   return "rq_copies";
}

/* 运行 -rq 组：每个目标适配器按 11_0 建一次设备，先运行并判定 rq_caps，层级低于 1.1 时
 * 其余子测试整组 SKIP（-force 时照常运行）。场景、三份副本、四份管线状态与离屏渲染目标
 * 每个适配器建一次。设备在某一项之后被移除时，其余项打 SKIP 并写明原因。
 * 给了 -only 时 rq_caps 与场景、副本、管线状态的准备照常进行，其余各项只运行列出的，没列出的打
 * SKIP reason=not_selected：各项只用准备好的共用对象，互不依赖。 */
static int
d12p_rq_run_group(PfnD3D12CreateDevice create12)
{
   D12P_RQ_WD wd;
   unsigned k;
   int ran = 0;

   if (!d12p_rq_wd_start(&wd)) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_RQ_TAG);
      for (unsigned i = 0; i < g_nad; i++) {
         if (!g_warp && g_ad[i].software)
            continue;
         d12p_test_skip("rq_caps", i + 1u, "no_watchdog");
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++)
            d12p_test_skip(d12p_rq_items[k].name, i + 1u, "no_watchdog");
         d12p_test_skip("rq_copies", i + 1u, "no_watchdog");
      }
      return 0;
   }

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_DEVCAPS caps;
      ID3D12Device *dev = NULL;
      D12P_RTAS_SCENE scene;
      D12P_RTAS_COPY_INFO info;
      D12P_RQ_CTX rq;
      char lb[1024], ub[1024];
      char why[192] = "";
      char reason[40];
      unsigned long long us = 0ull;
      unsigned tier = 0u, max_sm = 0u, requested_sm = 0u;
      int caps_ok = 1, setup_ok = 1;
      HRESULT hr = E_FAIL;

      if (!g_warp && g_ad[i].software)
         continue;
      memset(&scene, 0, sizeof(scene));
      memset(&rq, 0, sizeof(rq));
      memset(&info, 0, sizeof(info));

      d12p_rq_wd_mark(idx, "create", "device_11_0");
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         d12p_skip_line("rq_caps", idx, (unsigned long)hr);
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++)
            d12p_skip_line(d12p_rq_items[k].name, idx, (unsigned long)hr);
         d12p_skip_line("rq_copies", idx, (unsigned long)hr);
         continue;
      }

      d12p_devcaps(dev, &caps);
      d12p_caps_line(idx, &caps);
      if (d12p_caps_core_only(&caps)) {
         d12p_test_skip("rq_caps", idx, "core_level");
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++)
            d12p_test_skip(d12p_rq_items[k].name, idx, "core_level");
         d12p_test_skip("rq_copies", idx, "core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }

      d12p_rq_wd_mark(idx, "rq_caps", "check_feature_support");
      {
         D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5;
         HRESULT opt5_hr, sm_hr;

         memset(&opt5, 0, sizeof(opt5));
         opt5_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &opt5, (UINT)sizeof(opt5));
         if (SUCCEEDED(opt5_hr))
            tier = (UINT)opt5.RaytracingTier;
         else
            caps_ok = 0;
         sm_hr = d12p_highest_sm(dev, &max_sm, &requested_sm);
         if (FAILED(sm_hr))
            caps_ok = 0;
         printf("%s a%u test=rq_caps tier=%u max_sm=0x%x opt5_hr=0x%08lx sm_hr=0x%08lx removed=0x%08lx\n",
                D12P_RQ_TAG, idx, tier, max_sm, (unsigned long)opt5_hr, (unsigned long)sm_hr,
                (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         if (!caps_ok)
            (void)snprintf(why, sizeof(why), "options5_hr=0x%08lx shader_model_hr=0x%08lx",
                           (unsigned long)opt5_hr, (unsigned long)sm_hr);
      }
      d12p_test("rq_caps", caps_ok, why);
      if (!caps_ok && !g_rtas_force) {
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++)
            d12p_test_skip(d12p_rq_items[k].name, idx, "options5");
         d12p_test_skip("rq_copies", idx, "options5");
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (tier < (unsigned)D3D12_RAYTRACING_TIER_1_1 && !g_rtas_force) {
         (void)snprintf(reason, sizeof(reason), "raytracing_tier_%u", tier);
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++)
            d12p_test_skip(d12p_rq_items[k].name, idx, reason);
         d12p_test_skip("rq_copies", idx, reason);
         dev->lpVtbl->Release(dev);
         continue;
      }

      /* 场景与副本：顶层结构原件在 scene.as[TLAS]，三份副本在 scene.copy[0..2] */
      d12p_rq_wd_mark(idx, "setup", "scene");
      if (!d12p_rtas_scene_create(dev, &scene, why, sizeof(why))) {
         printf("%s a%u test=setup step=scene %s\n", D12P_RQ_TAG, idx, why);
         setup_ok = 0;
      } else if (!d12p_rtas_copy_roundtrip(idx, dev, &scene, &info, why, sizeof(why))) {
         printf("%s a%u test=setup step=copies %s\n", D12P_RQ_TAG, idx, why);
         setup_ok = 0;
      }
      if (setup_ok) {
         d12p_rq_wd_mark(idx, "setup", "pipeline");
         if (!d12p_rq_ctx_create(dev, &rq, why, sizeof(why))) {
            printf("%s a%u test=setup step=pipeline %s\n", D12P_RQ_TAG, idx, why);
            setup_ok = 0;
         }
      }

      if (!setup_ok) {
         /* -only 没选中的项不因准备失败判 FAIL，照样打 SKIP not_selected */
         for (k = 0; k <= D12P_RQ_ITEM_COUNT; k++) {
            const char *name = k < D12P_RQ_ITEM_COUNT ? d12p_rq_items[k].name : "rq_copies";

            if (!d12p_only_want(name)) {
               d12p_test_skip(name, idx, "not_selected");
               continue;
            }
            printf("%s a%u test=%s step=setup %s\n", D12P_RQ_TAG, idx, name, why);
            d12p_test(name, 0, why);
         }
      } else {
         ran = 1;
         for (k = 0; k < D12P_RQ_ITEM_COUNT; k++) {
            if (!d12p_only_want(d12p_rq_items[k].name)) {
               d12p_test_skip(d12p_rq_items[k].name, idx, "not_selected");
               continue;
            }
            d12p_rq_wd_mark(idx, d12p_rq_items[k].name, "run");
            d12p_rq_subtest(idx, dev, &rq, &scene, &d12p_rq_items[k]);
            if (dev->lpVtbl->GetDeviceRemovedReason(dev) != S_OK)
               break;
         }
         if (k < D12P_RQ_ITEM_COUNT) {
            const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

            printf("%s a%u test=%s device removed reason=0x%08lx\n", D12P_RQ_TAG, idx, d12p_rq_items[k].name,
                   (unsigned long)removed);
            for (k = k + 1u; k < D12P_RQ_ITEM_COUNT; k++)
               d12p_test_skip(d12p_rq_items[k].name, idx, "device_removed");
            d12p_test_skip("rq_copies", idx, "device_removed");
         } else if (!d12p_only_want("rq_copies")) {
            d12p_test_skip("rq_copies", idx, "not_selected");
         } else {
            d12p_rq_wd_mark(idx, "rq_copies", "run");
            d12p_rq_copies(idx, dev, &rq, &scene);
         }
      }

      d12p_rq_ctx_destroy(&rq);
      d12p_rtas_scene_destroy(&scene);
      {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by -rq reason=0x%08lx\n", idx, (unsigned long)removed);
      }
      dev->lpVtbl->Release(dev);
   }

   d12p_rq_wd_stop(&wd);
   return ran;
}

#endif /* D12PROBE_RQ_H */
