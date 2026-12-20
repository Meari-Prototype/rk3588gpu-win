/*
 * gpu-win/mesa/tests/vkray/vkray_perf.h：vkray -perf 的性能用例（场景、构建/更新与遍历计时）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VK-CMD-RAYQ
 *
 * 由 vkray.c 在全部公共辅助之后包含（同一编译单元），计时、场景与用例表都在这里。计时、读数与判定的
 * 设计见下文各条：
 *   - 每次采样一次提交，命令缓冲里只有被测的那一段（一次构建调用，build_m64_x16_calls 是 16 次调用），
 *     首尾各写一个 TOP_OF_PIPE / BOTTOM_OF_PIPE 时间戳，提交后等栅栏再读时间戳；
 *   - 每个用例 1 次预热、reps 次正式采样，取中位数与 [最小值, 最大值]；
 *   - 读数行 VKRAY-PERF case=<用例> what=build|update|trace samples=<n> median_us=… min_us=… max_us=…，
 *     构建与更新另带 prebuild=<字节> compacted=<字节> leaves=<个数>，遍历另带 rays=<条数> hits=<条数>
 *     checksum_id=0x<8 位> checksum_t=0x<8 位>；
 *   - 判定行 TEST perf_<用例> PASS|FAIL|SKIP (<原因或取值>) ms=<分段用时>；设备不报时间戳时整组 SKIP
 *     reason=no_timestamps；单次提交超过 1.5 秒判 FAIL（接近 2 秒的超时检测）。
 * 计时写法照 mesa/tests/vkperf/vkperf.c：命令缓冲首尾各写一个时间戳，提交后等栅栏再读回；
 * timestampPeriod 取自设备属性，timestampValidBits 取自队列族属性。5 秒的栅栏上限只用于一次采样：
 * 一次挂起不必让后面的用例各等一分钟，1.5 秒的判据也远低于它。
 *
 * 场景：
 *   M(G)   xy 平面上 [-1, 1]² 的 G×G 网格、2G² 个三角形。顶点 (i, j) 的 x = -1 + 2i/G、y = -1 + 2j/G、
 *          z = 0.05·sin(2πx)·cos(2πy)（单精度，先算 x、y 再算 z）；顶点号 j·(G+1) + i；每格两个三角形
 *          (i,j)(i+1,j)(i+1,j+1) 与 (i,j)(i+1,j+1)(i,j+1)；R32G32B32_SFLOAT、32 位索引、几何带 OPAQUE。
 *          M64 是 8,192 个三角形，M256 是 131,072 个。
 *   T(K, M)  K×K 个实例，实例 (a, b) 的号与 customIndex 都是 b·K + a；变换是先绕 z 轴转 90°·((a+b) mod 4)，
 *          再平移 (2.5·(a − (K−1)/2), 2.5·(b − (K−1)/2), 0)；掩码 0xff、着色器表偏移 0、实例标志 0。网格
 *          半宽 1、实例间距 2.5，实例之间不重叠、任何光线不会在两个实例上得到相同的 t。
 *          T(8, M256) 的实例引用 M256 的参照底层结构，T(64, M64) 引用 M64 的那一份。
 *
 * 用例（九项构建与更新、四项遍历；遍历用例归 perf_trace 组）：build_m256_none、build_m256_fast_trace、
 * build_m256_fast_build、build_m256_allow_update、update_m256、build_tlas_8x8、build_tlas_64x64、
 * build_m64_x16_calls、build_m64_x16_batch、trace_primary、trace_scatter、rq_primary、rq_scatter。构建用例
 * 每份结构都另加 ALLOW_COMPACTION，以便查压缩后大小；16 份的两项（prebuild、compacted）写合计。
 * update_m256 用与 build_m256_allow_update 相同的标志与网格另建一份结构（各用例互不依赖，-only 选它时也
 * 能单独运行），每次采样先恢复顶点再原地更新。
 *
 * 遍历用例：场景是 PREFER_FAST_TRACE 建的 T(8, M256)，1280×720 条光线。trace_primary 与
 * trace_scatter 用光追管线（光线生成、最近命中、未命中各一个，见 perf.rgen/perf.rchit/perf.rmiss），
 * rq_primary 与 rq_scatter 用计算着色器里的光线查询（8×8 工作组，见 perf_rq.comp）。主光线的起点
 * E = (0, 0, 12)，方向 normalize(P − E)，P = (−12 + 24·(x + 0.5)/1280, −6.75 + 13.5·(y + 0.5)/720, 0)，
 * tmin 0.001、tmax 100；散射光线只对主光线命中的像素发出，起点是命中点沿 +z 抬高 0.001，方向按像素线性号
 * 的 PCG 哈希在单位球面上均匀取，tmin 0、tmax 4，未命中的像素直接记未命中。每条光线记录 4 个字：
 * 状态（1 命中、0 未命中）、实例自定义号、图元号、asuint(t)，按像素线性号 y·1280 + x 排布。
 * checksum_id 是逐条 hash32(状态, 实例自定义号, 图元号) 按 2^32 取模相加，checksum_t 是逐条 hash32(t 的位)
 * 相加，hash32 用 FNV-1a 32 位（偏移 0x811c9dc5、质数 0x01000193，小端逐字节）；checksum_id 是正确性的
 * 依据，checksum_t 只记录。同一进程里各次采样的 checksum_id 不一致时判 FAIL（结果随采样变化）；两种入口
 * 对同一种光线的 hits 不同也判 FAIL，命中号逐条对照的不符条数另打印一行 VKRAY-PERF compare=…（落在共享边
 * 或顶点上的少数光线可能由两种入口报出相邻的两个图元，这一行不计入判据）。设备不报光追管线或光线查询时，
 * 各自的两项 SKIP。
 *
 * 只用 -only 时：用例名（上列名字）与两个组名 perf_build、perf_trace 都认；未选中的用例写
 * TEST perf_<用例> SKIP (reason=not_selected)。
 */
#ifndef VKRAY_PERF_H
#define VKRAY_PERF_H

#include <math.h>

#define VKRAY_PERF_MAX_CASES 32u
#define VKRAY_PERF_GROUP_BUILD 0u
#define VKRAY_PERF_GROUP_TRACE 1u
#define VKRAY_PERF_GROUPS 2u
#define VKRAY_PERF_DEFAULT_REPS 5u
#define VKRAY_PERF_REPS_MIN 3u
#define VKRAY_PERF_REPS_MAX 15u
#define VKRAY_PERF_MESH_BIG 256u   /* M256：256×256 格，131,072 个三角形 */
#define VKRAY_PERF_MESH_SMALL 64u  /* M64：64×64 格，8,192 个三角形 */
#define VKRAY_PERF_TLAS_SMALL 8u   /* T(8, M256)：64 个实例 */
#define VKRAY_PERF_TLAS_BIG 64u    /* T(64, M64)：4,096 个实例 */
#define VKRAY_PERF_X16 16u         /* build_m64_x16_* 的份数 */
#define VKRAY_PERF_LIMIT_US 1500000.0 /* 单次提交的上限：1.5 秒，比超时检测的 2 秒留出余量 */
#define VKRAY_PERF_FENCE_NS 5000000000ull /* 一次采样的栅栏等待上限 5 秒（远大于 1.5 秒的判据） */
#define VKRAY_PERF_WHY 200u

/* 遍历用例：1280×720 条光线，场景是 PREFER_FAST_TRACE 建的 T(8, M256)。每条光线的
 * 记录 4 个字：状态（1 命中、0 未命中）、实例自定义号、图元号、asuint(t)，按像素线性号 y·1280 + x 排布 */
#define VKRAY_PERF_TRACE_W 1280u
#define VKRAY_PERF_TRACE_H 720u
#define VKRAY_PERF_TRACE_RAYS (VKRAY_PERF_TRACE_W * VKRAY_PERF_TRACE_H)
#define VKRAY_PERF_TRACE_REC 4u
#define VKRAY_PERF_TRACE_MODE_PRIMARY 0u
#define VKRAY_PERF_TRACE_MODE_SCATTER 1u
#define VKRAY_PERF_TRACE_ENTRIES 2u /* 两种入口：0 光追管线、1 光线查询 */
#define VKRAY_PERF_TRACE_RAYS_KINDS 2u /* 两种光线：0 主光线、1 散射光线 */

/* 一条用例：名字（TEST 行与读数行用）、组（-only 的 perf_build / perf_trace）与运行函数 */
struct VKRAY_PERF_CASE {
   const char *name;
   uint32_t group;
   void (*run)(void);
};

/* 性能用例的资源与选择状态。两份网格、两份参照底层结构与两个实例数组在整次 -perf 运行里只建一次，
 * 目的结构与草稿按用例建、用完销毁（内存峰值限于单个用例） */
static struct {
   VKRAY_BUF mesh64_vtx, mesh64_idx;   /* M64 的顶点与 32 位索引 */
   VKRAY_BUF mesh256_vtx, mesh256_idx; /* M256 的顶点与 32 位索引 */
   VKRAY_BUF inst8, inst64;            /* T(8, M256) 与 T(64, M64) 的实例数组 */
   VKRAY_AS blas64, blas256;           /* 两份参照底层结构：实例数组引用的就是它们 */
   uint32_t reps;                      /* 正式采样次数：缺省 5，范围 3～15 */
   int only_all;                       /* 没给 -only 时全部运行 */
   uint32_t only_case[VKRAY_PERF_MAX_CASES];  /* 按用例下标选中 */
   uint32_t only_group[VKRAY_PERF_GROUPS];    /* 按组选中：perf_build、perf_trace */
   int has_timestamps;
   double timestamp_period_ns;
   uint64_t timestamp_mask;
   uint64_t fence_ns;
   VkQueryPool ts_pool;
   char why[VKRAY_PERF_WHY]; /* 最近一次失败的原文：判定行的括号里写它 */
   /* 遍历用例：T(8, M256) 的顶层结构与两种入口的管线与描述符，整次 -perf 运行只建一次 */
   VKRAY_AS trace_tlas;
   int trace_scene_ready;
   int trace_rtp_ready;                          /* 光追管线建好可以派发 */
   char trace_rtp_why[160];                      /* 没建好的原因 */
   VkDescriptorSetLayout trace_rtp_set_layout;
   VkDescriptorPool trace_rtp_pool;
   VkDescriptorSet trace_rtp_set_primary;        /* 输出指向主光线记录缓冲 */
   VkDescriptorSet trace_rtp_set_scatter;        /* 输出指向散射光线记录缓冲 */
   VkPipelineLayout trace_rtp_layout;
   VkShaderModule trace_mod_rgen, trace_mod_rchit, trace_mod_rmiss;
   VkPipeline trace_rtp_pipe;
   VKRAY_BUF trace_sbt;                          /* 射线生成、未命中、命中三条表放一块缓冲 */
   VkStridedDeviceAddressRegionKHR trace_sbt_raygen, trace_sbt_miss, trace_sbt_hit, trace_sbt_callable;
   int trace_rq_ready;                          /* 光线查询的计算管线建好可以派发 */
   char trace_rq_why[160];
   VkDescriptorSetLayout trace_rq_set_layout;
   VkDescriptorPool trace_rq_pool;
   VkDescriptorSet trace_rq_set_primary;
   VkDescriptorSet trace_rq_set_scatter;
   VkPipelineLayout trace_rq_layout;
   VkShaderModule trace_mod_rq;
   VkPipeline trace_rq_pipe;
   /* 两种入口、两种光线的读数：[入口][主光线/散射光线]，跨入口比对 hits 与 checksum_id */
   struct {
      uint32_t hits;
      uint32_t checksum_id;
      uint32_t checksum_t;
      int valid;
   } trace_result[VKRAY_PERF_TRACE_ENTRIES][VKRAY_PERF_TRACE_RAYS_KINDS];
   /* 较先运行的那一种入口的记录缓冲：后一种入口逐条对照它，不符时打印前四条（整次运行拆开用两块，
    * 峰值多留一块 1280×720×16 字节的记录缓冲） */
   VKRAY_BUF trace_keep_rec[VKRAY_PERF_TRACE_RAYS_KINDS];
   int trace_keep_valid[VKRAY_PERF_TRACE_RAYS_KINDS];
} perf;

/* ------------------------------------------------------------------------------------------------------------------
 * 计时：一次采样的命令缓冲首尾各写一个时间戳
 * ------------------------------------------------------------------------------------------------------------------ */
/* 开始一次采样：重置命令缓冲、重置时间戳查询池并写 TOP_OF_PIPE 时间戳 */
static void
perf_begin(void)
{
   begin_record();
   vkCmdResetQueryPool(g.cmd, perf.ts_pool, 0, 2);
   vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, perf.ts_pool, 0);
}

/* 结束一次采样：写 BOTTOM_OF_PIPE 时间戳、提交、等栅栏、读回两个时间戳。回 0 表示成功，us 是两次
 * 时间戳之差；失败时 why 写一行原文。src_stage 非 0 时在时间戳之后补一条该阶段写 → 主机读的屏障
 * （遍历用例读回记录缓冲要它；屏障在时间戳之后，不改变读数的区间） */
static int
perf_finish_sample(double *us, VkPipelineStageFlags src_stage)
{
   vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, perf.ts_pool, 1);
   if (src_stage != 0u) {
      VkMemoryBarrier mb;
      memset(&mb, 0, sizeof(mb));
      mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      vkCmdPipelineBarrier(g.cmd, src_stage, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   }
   const VkResult r_end = vkEndCommandBuffer(g.cmd);
   if (r_end != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkEndCommandBuffer -> %s", vk_result_str(r_end));
      return 1;
   }
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   VkResult r = vkResetFences(g.dev, 1, &g.fence);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkResetFences -> %s", vk_result_str(r));
      return 1;
   }
   r = vkQueueSubmit(g.queue, 1, &si, g.fence);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkQueueSubmit -> %s", vk_result_str(r));
      return 1;
   }
   r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, perf.fence_ns);
   if (r == VK_TIMEOUT) {
      snprintf(perf.why, sizeof(perf.why), "fence timeout after %llu ms (GPU job did not finish)",
               (unsigned long long)(perf.fence_ns / 1000000ull));
      return 1;
   }
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkWaitForFences -> %s", vk_result_str(r));
      return 1;
   }
   uint64_t ts[2] = { 0u, 0u };
   r = vkGetQueryPoolResults(g.dev, perf.ts_pool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                             VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkGetQueryPoolResults -> %s", vk_result_str(r));
      return 1;
   }
   /* 两个时间戳之差（按 64 位回绕）乘 timestampPeriod 得纳秒，再换成微秒；有效位数不足 64 时按掩码截 */
   *us = (double)((ts[1] - ts[0]) & perf.timestamp_mask) * perf.timestamp_period_ns / 1000.0;
   return 0;
}

static int
perf_end(double *us)
{
   return perf_finish_sample(us, 0u);
}

/* 预热与参照结构的准备提交：只提交，不计时、不判 1.5 秒 */
static int
perf_submit_only(void)
{
   const VkResult r_end = vkEndCommandBuffer(g.cmd);
   if (r_end != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkEndCommandBuffer -> %s", vk_result_str(r_end));
      return 1;
   }
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   VkResult r = vkResetFences(g.dev, 1, &g.fence);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkResetFences -> %s", vk_result_str(r));
      return 1;
   }
   r = vkQueueSubmit(g.queue, 1, &si, g.fence);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkQueueSubmit -> %s", vk_result_str(r));
      return 1;
   }
   r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, perf.fence_ns);
   if (r == VK_TIMEOUT) {
      snprintf(perf.why, sizeof(perf.why), "fence timeout after %llu ms (GPU job did not finish)",
               (unsigned long long)(perf.fence_ns / 1000000ull));
      return 1;
   }
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkWaitForFences -> %s", vk_result_str(r));
      return 1;
   }
   return 0;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 读数与判定
 * ------------------------------------------------------------------------------------------------------------------ */
static int
perf_cmp_double(const void *a, const void *b)
{
   const double x = *(const double *)a, y = *(const double *)b;
   return x < y ? -1 : x > y ? 1 : 0;
}

/* 中位数：先排序，奇数取中间，偶数取中间两个的平均 */
static double
perf_median(const double *v, uint32_t n)
{
   double sorted[VKRAY_PERF_REPS_MAX];
   for (uint32_t i = 0; i < n; i++)
      sorted[i] = v[i];
   qsort(sorted, n, sizeof(sorted[0]), perf_cmp_double);
   return (n & 1u) != 0 ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2.0;
}

/* 一个用例的读数行与判定行。us 是采样值（n 个，失败时可能少于 reps）；with_sizes 为真时（构建与更新）
 * 另写 prebuild、compacted 与 leaves；failed 非 0 时 why 是失败原文 */
static void
perf_report(const char *name, const char *what, const double *us, uint32_t n, uint64_t prebuild,
            uint64_t compacted, uint32_t leaves, int with_sizes, int failed)
{
   char tn[64];
   snprintf(tn, sizeof(tn), "perf_%s", name);
   double mn = 0.0, mx = 0.0;
   if (n > 0u) {
      mn = us[0];
      mx = us[0];
      for (uint32_t i = 1u; i < n; i++) {
         if (us[i] < mn)
            mn = us[i];
         if (us[i] > mx)
            mx = us[i];
      }
      printf("VKRAY-PERF case=%s what=%s samples=%u median_us=%.1f min_us=%.1f max_us=%.1f", name, what, n,
             perf_median(us, n), mn, mx);
      if (with_sizes)
         printf(" prebuild=%llu compacted=%llu leaves=%u", (unsigned long long)prebuild,
                (unsigned long long)compacted, leaves);
      printf("\n");
      fflush(stdout);
   }
   if (!failed) {
      /* 单次提交超过 1.5 秒：判据要的是稳定读数，不是压测 */
      for (uint32_t i = 0; i < n; i++) {
         if (us[i] > VKRAY_PERF_LIMIT_US) {
            snprintf(perf.why, sizeof(perf.why),
                     "one submission took %.0f us, too close to the 2 s GPU timeout check", us[i]);
            failed = 1;
            break;
         }
      }
   }
   if (failed)
      test_line(tn, 0, "%s", perf.why);
   else if (n == 0u)
      test_line(tn, 0, "no sample was collected");
   else
      test_line(tn, 1, "median_us=%.1f over %u samples, max_us=%.1f is below the %.0f us limit",
                perf_median(us, n), n, mx, VKRAY_PERF_LIMIT_US);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 场景：M(G) 网格与 T(K, M) 实例
 * ------------------------------------------------------------------------------------------------------------------ */
static const float vkray_perf_two_pi = 6.28318531f;

/* M(G) 的顶点按公式写进主机可见缓冲。dz 是 update 用例整体抬高的量；先算 x、y 再算 z，全部单精度 */
static void
perf_mesh_write_vertices(VKRAY_BUF *vtx, uint32_t dim, float dz)
{
   float *v = (float *)vtx->map;
   for (uint32_t j = 0; j <= dim; j++) {
      for (uint32_t i = 0; i <= dim; i++) {
         const uint32_t n = j * (dim + 1u) + i;
         const float x = -1.0f + 2.0f * (float)i / (float)dim;
         const float y = -1.0f + 2.0f * (float)j / (float)dim;
         const float z = 0.05f * sinf(vkray_perf_two_pi * x) * cosf(vkray_perf_two_pi * y) + dz;
         v[n * 3u + 0u] = x;
         v[n * 3u + 1u] = y;
         v[n * 3u + 2u] = z;
      }
   }
   buf_flush(vtx);
}

/* M(G) 的索引：每格两个三角形 (i,j)(i+1,j)(i+1,j+1) 与 (i,j)(i+1,j+1)(i,j+1) */
static void
perf_mesh_write_indices(VKRAY_BUF *idx, uint32_t dim)
{
   uint32_t *ix = (uint32_t *)idx->map;
   uint32_t k = 0u;
   for (uint32_t j = 0; j < dim; j++) {
      for (uint32_t i = 0; i < dim; i++) {
         const uint32_t v00 = j * (dim + 1u) + i;
         const uint32_t v10 = v00 + 1u;
         const uint32_t v01 = v00 + (dim + 1u);
         const uint32_t v11 = v01 + 1u;
         ix[k++] = v00;
         ix[k++] = v10;
         ix[k++] = v11;
         ix[k++] = v00;
         ix[k++] = v11;
         ix[k++] = v01;
      }
   }
   buf_flush(idx);
}

/* M(G) 的顶点与 32 位索引缓冲：按 2G² 个三角形、每三角形 3 个索引开 */
static void
perf_mesh_create(VKRAY_BUF *vtx, VKRAY_BUF *idx, uint32_t dim, float dz)
{
   const uint32_t nv = (dim + 1u) * (dim + 1u);
   const uint32_t nt = 2u * dim * dim;
   const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   char what[64];
   snprintf(what, sizeof(what), "perf M%u vertices", dim);
   buf_create(vtx, (VkDeviceSize)nv * 3u * sizeof(float), usage, what);
   snprintf(what, sizeof(what), "perf M%u indices", dim);
   buf_create(idx, (VkDeviceSize)nt * 3u * sizeof(uint32_t), usage, what);
   perf_mesh_write_vertices(vtx, dim, dz);
   perf_mesh_write_indices(idx, dim);
}

/* M(G) 的三角形几何：R32G32B32_SFLOAT、32 位索引、几何带 OPAQUE */
static void
perf_geom_mesh(VkAccelerationStructureGeometryKHR *geom, VkDeviceAddress vtx, VkDeviceAddress idx,
               uint32_t max_vertex)
{
   memset(geom, 0, sizeof(*geom));
   geom->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
   geom->geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
   geom->flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
   geom->geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
   geom->geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
   geom->geometry.triangles.vertexData.deviceAddress = vtx;
   geom->geometry.triangles.vertexStride = 3u * sizeof(float);
   geom->geometry.triangles.maxVertex = max_vertex;
   geom->geometry.triangles.indexType = VK_INDEX_TYPE_UINT32;
   geom->geometry.triangles.indexData.deviceAddress = idx;
   geom->geometry.triangles.transformData.deviceAddress = 0;
}

/* T(K, M) 的实例数组：实例 (a, b) 的号与 customIndex 都是 b·K + a；变换先绕 z 轴转 90°·((a+b) mod 4)
 * 再平移；掩码 0xff、着色器表偏移 0、实例标志 0。90° 的整数倍用精确的 0、±1，免得 sin/cos 带进误差 */
static void
perf_instances_fill(VKRAY_BUF *inst, uint32_t k, VkDeviceAddress blas)
{
   static const float rot[4][2] = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } };
   VkAccelerationStructureInstanceKHR *arr = (VkAccelerationStructureInstanceKHR *)inst->map;
   const float half = (float)(k - 1u) / 2.0f;
   for (uint32_t b = 0; b < k; b++) {
      for (uint32_t a = 0; a < k; a++) {
         const uint32_t n = b * k + a;
         const uint32_t q = (a + b) & 3u;
         const float c = rot[q][0], s = rot[q][1];
         const float tx = 2.5f * ((float)a - half);
         const float ty = 2.5f * ((float)b - half);
         VkAccelerationStructureInstanceKHR *in = &arr[n];
         memset(in, 0, sizeof(*in));
         in->transform.matrix[0][0] = c;
         in->transform.matrix[0][1] = -s;
         in->transform.matrix[0][3] = tx;
         in->transform.matrix[1][0] = s;
         in->transform.matrix[1][1] = c;
         in->transform.matrix[1][3] = ty;
         in->transform.matrix[2][2] = 1.0f;
         in->transform.matrix[2][3] = 0.0f;
         in->instanceCustomIndex = n & 0xffffffu;
         in->mask = 0xffu;
         in->instanceShaderBindingTableRecordOffset = 0u;
         in->flags = 0u;
         in->accelerationStructureReference = blas;
      }
   }
   buf_flush(inst);
}

/* 实例几何：arrayOfPointers 为假，一个实例数组 */
static void
perf_geom_instances(VkAccelerationStructureGeometryKHR *geom, VkDeviceAddress inst)
{
   memset(geom, 0, sizeof(*geom));
   geom->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
   geom->geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
   geom->flags = 0;
   geom->geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
   geom->geometry.instances.arrayOfPointers = VK_FALSE;
   geom->geometry.instances.data.deviceAddress = inst;
}

/* 把一份构建的几何信息填成规定值（类型、模式、标志、几何数组与草稿地址） */
static void
perf_build_info(VkAccelerationStructureBuildGeometryInfoKHR *info, VkAccelerationStructureTypeKHR type,
                VkBuildAccelerationStructureFlagsKHR flags,
                const VkAccelerationStructureGeometryKHR *geoms, uint32_t ngeom, VkDeviceAddress scratch)
{
   memset(info, 0, sizeof(*info));
   info->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info->type = type;
   info->flags = flags;
   info->mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
   info->geometryCount = ngeom;
   info->pGeometries = geoms;
   info->ppGeometries = NULL;
   info->scratchData.deviceAddress = scratch;
}

/* 录一份构建，不加屏障也不加别的命令：x16 的 16 次调用与一次调用两种录法共用，被测的只有构建调用本身 */
static void
perf_record_build_plain(VKRAY_AS *dst, const VkAccelerationStructureGeometryKHR *geoms, uint32_t ngeom,
                        const VkAccelerationStructureBuildRangeInfoKHR *ranges,
                        VkBuildAccelerationStructureFlagsKHR flags, VkDeviceAddress scratch)
{
   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, dst->type, flags, geoms, ngeom, scratch);
   info.dstAccelerationStructure = dst->as;
   const VkAccelerationStructureBuildRangeInfoKHR *range_ptr = ranges;
   vkCmdBuildAccelerationStructuresKHR(g.cmd, 1, &info, &range_ptr);
}

/* 录一份原地更新（源等于目标），同样不加屏障 */
static void
perf_record_update_plain(VKRAY_AS *dst, const VkAccelerationStructureGeometryKHR *geoms, uint32_t ngeom,
                         const VkAccelerationStructureBuildRangeInfoKHR *ranges,
                         VkBuildAccelerationStructureFlagsKHR flags, VkDeviceAddress scratch)
{
   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, dst->type, flags, geoms, ngeom, scratch);
   info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
   info.srcAccelerationStructure = dst->as;
   info.dstAccelerationStructure = dst->as;
   const VkAccelerationStructureBuildRangeInfoKHR *range_ptr = ranges;
   vkCmdBuildAccelerationStructuresKHR(g.cmd, 1, &info, &range_ptr);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用例：单份 M256 的四种构建
 * ------------------------------------------------------------------------------------------------------------------ */
/* 单份结构的构建用例：按用例自己的标志查预建大小、建目的结构、预热一次、reps 次采样、查压缩后大小。
 * 预热与每次采样都重建同一个目的结构（同一块缓冲覆盖写）。每次采样之间等过栅栏，后一次构建自然排在前
 * 一次的完成之后，时间戳之间因此不需要屏障；屏障也不放进被测的那一段 */
static void
perf_case_m256_build(const char *name, VkBuildAccelerationStructureFlagsKHR extra)
{
   const uint32_t leaves = 2u * VKRAY_PERF_MESH_BIG * VKRAY_PERF_MESH_BIG;
   const uint32_t max_vertex = (VKRAY_PERF_MESH_BIG + 1u) * (VKRAY_PERF_MESH_BIG + 1u) - 1u;
   const VkBuildAccelerationStructureFlagsKHR flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR | extra;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;
   perf_geom_mesh(&geom, perf.mesh256_vtx.addr, perf.mesh256_idx.addr, max_vertex);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;

   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0) {
      snprintf(perf.why, sizeof(perf.why), "vkGetAccelerationStructureBuildSizesKHR returned 0 bytes");
      perf_report(name, "build", NULL, 0u, 0u, 0u, leaves, 1, 1);
      return;
   }
   VKRAY_AS dst;
   as_create(&dst, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize, name);
   VKRAY_BUF scratch;
   buf_create(&scratch, sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, name);
   const VkDeviceAddress saddr = scratch_addr(&scratch, sz.buildScratchSize);

   g_step = name;
   double us[VKRAY_PERF_REPS_MAX];
   uint32_t n = 0u;
   int failed = 0;
   /* 预热一次：不计时，也不判 1.5 秒 */
   perf_begin();
   perf_record_build_plain(&dst, &geom, 1u, &range, flags, saddr);
   if (perf_submit_only() != 0)
      failed = 1;
   for (; !failed && n < perf.reps; n++) {
      perf_begin();
      perf_record_build_plain(&dst, &geom, 1u, &range, flags, saddr);
      if (perf_end(&us[n]) != 0) {
         failed = 1;
         break;
      }
   }
   uint64_t compacted = 0u;
   if (!failed)
      as_query_props(1, &dst.as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, &compacted,
                     "query compacted size (perf)");
   perf_report(name, "build", us, n, (uint64_t)sz.accelerationStructureSize, compacted, leaves, 1, failed);
   buf_destroy(&scratch);
   as_destroy(&dst);
}

static void
perf_case_build_m256_none(void)
{
   perf_case_m256_build("build_m256_none", 0);
}

static void
perf_case_build_m256_fast_trace(void)
{
   perf_case_m256_build("build_m256_fast_trace", VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
}

static void
perf_case_build_m256_fast_build(void)
{
   perf_case_m256_build("build_m256_fast_build", VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR);
}

static void
perf_case_build_m256_allow_update(void)
{
   perf_case_m256_build("build_m256_allow_update", VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用例：update_m256
 * ------------------------------------------------------------------------------------------------------------------ */
/* 对一份带 ALLOW_UPDATE 的 M256 结构原地更新：先用基准顶点建一次（不计时），预热一次更新，再 reps 次
 * 采样；每次采样之前把顶点重写成"基准 + 0.01"，更新源就是这份结构自己 */
static void
perf_case_update_m256(void)
{
   const char *name = "update_m256";
   const uint32_t leaves = 2u * VKRAY_PERF_MESH_BIG * VKRAY_PERF_MESH_BIG;
   const uint32_t max_vertex = (VKRAY_PERF_MESH_BIG + 1u) * (VKRAY_PERF_MESH_BIG + 1u) - 1u;
   const VkBuildAccelerationStructureFlagsKHR flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR |
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;
   perf_geom_mesh(&geom, perf.mesh256_vtx.addr, perf.mesh256_idx.addr, max_vertex);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;

   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0) {
      snprintf(perf.why, sizeof(perf.why), "vkGetAccelerationStructureBuildSizesKHR returned 0 bytes");
      perf_report(name, "update", NULL, 0u, 0u, 0u, leaves, 1, 1);
      return;
   }
   VKRAY_AS dst;
   as_create(&dst, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize, name);
   VKRAY_BUF scratch_build, scratch_update;
   buf_create(&scratch_build, sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "update_m256 build scratch");
   buf_create(&scratch_update, sz.updateScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "update_m256 update scratch");
   const VkDeviceAddress build_saddr = scratch_addr(&scratch_build, sz.buildScratchSize);
   const VkDeviceAddress update_saddr = scratch_addr(&scratch_update, sz.updateScratchSize);

   g_step = name;
   int failed = 0;
   double us[VKRAY_PERF_REPS_MAX];
   uint32_t n = 0u;
   /* 基准结构的构建：不带更新模式，用基准顶点（z 里不加 0.01） */
   perf_mesh_write_vertices(&perf.mesh256_vtx, VKRAY_PERF_MESH_BIG, 0.0f);
   perf_begin();
   perf_record_build_plain(&dst, &geom, 1u, &range, flags, build_saddr);
   if (perf_submit_only() != 0)
      failed = 1;
   /* 顶点整体抬高 0.01 之后预热一次更新 */
   if (!failed) {
      perf_mesh_write_vertices(&perf.mesh256_vtx, VKRAY_PERF_MESH_BIG, 0.01f);
      perf_begin();
      perf_record_update_plain(&dst, &geom, 1u, &range, flags, update_saddr);
      if (perf_submit_only() != 0)
         failed = 1;
   }
   for (; !failed && n < perf.reps; n++) {
      /* 每次采样先恢复顶点到"基准 + 0.01"，再更新（CPU 写顶点在时间戳之外） */
      perf_mesh_write_vertices(&perf.mesh256_vtx, VKRAY_PERF_MESH_BIG, 0.01f);
      perf_begin();
      perf_record_update_plain(&dst, &geom, 1u, &range, flags, update_saddr);
      if (perf_end(&us[n]) != 0) {
         failed = 1;
         break;
      }
   }
   uint64_t compacted = 0u;
   if (!failed)
      as_query_props(1, &dst.as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, &compacted,
                     "query compacted size (perf)");
   perf_report(name, "update", us, n, (uint64_t)sz.accelerationStructureSize, compacted, leaves, 1, failed);
   buf_destroy(&scratch_build);
   buf_destroy(&scratch_update);
   as_destroy(&dst);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用例：两个顶层结构
 * ------------------------------------------------------------------------------------------------------------------ */
/* T(K, M) 的构建：实例数组在整次运行里已经填好，目的顶层结构与草稿按用例建 */
static void
perf_case_tlas(const char *name, VKRAY_BUF *inst, uint32_t k)
{
   const uint32_t leaves = k * k;
   const VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;
   perf_geom_instances(&geom, inst->addr);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;

   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0) {
      snprintf(perf.why, sizeof(perf.why), "vkGetAccelerationStructureBuildSizesKHR returned 0 bytes");
      perf_report(name, "build", NULL, 0u, 0u, 0u, leaves, 1, 1);
      return;
   }
   VKRAY_AS dst;
   as_create(&dst, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sz.accelerationStructureSize, name);
   VKRAY_BUF scratch;
   buf_create(&scratch, sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, name);
   const VkDeviceAddress saddr = scratch_addr(&scratch, sz.buildScratchSize);

   g_step = name;
   double us[VKRAY_PERF_REPS_MAX];
   uint32_t n = 0u;
   int failed = 0;
   perf_begin();
   perf_record_build_plain(&dst, &geom, 1u, &range, flags, saddr);
   if (perf_submit_only() != 0)
      failed = 1;
   for (; !failed && n < perf.reps; n++) {
      perf_begin();
      perf_record_build_plain(&dst, &geom, 1u, &range, flags, saddr);
      if (perf_end(&us[n]) != 0) {
         failed = 1;
         break;
      }
   }
   uint64_t compacted = 0u;
   if (!failed)
      as_query_props(1, &dst.as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, &compacted,
                     "query compacted size (perf)");
   perf_report(name, "build", us, n, (uint64_t)sz.accelerationStructureSize, compacted, leaves, 1, failed);
   buf_destroy(&scratch);
   as_destroy(&dst);
}

static void
perf_case_build_tlas_8x8(void)
{
   perf_case_tlas("build_tlas_8x8", &perf.inst8, VKRAY_PERF_TLAS_SMALL);
}

static void
perf_case_build_tlas_64x64(void)
{
   perf_case_tlas("build_tlas_64x64", &perf.inst64, VKRAY_PERF_TLAS_BIG);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用例：16 份 M64，16 次调用与一次调用
 * ------------------------------------------------------------------------------------------------------------------ */
/* 16 份 M64 结构（PREFER_FAST_TRACE + ALLOW_COMPACTION），每份自己的存储与草稿。batch 为 1 时一次
 * vkCmdBuildAccelerationStructuresKHR 交 16 份，否则 16 次调用；两项读数的差别就是调用开销（D3D12
 * 批量合并能省下的那一部分）。16 份的目的与草稿互不重叠（Vulkan 的 VUID 03701～03704） */
static void
perf_case_x16(const char *name, int batch)
{
   const uint32_t leaves = 2u * VKRAY_PERF_MESH_SMALL * VKRAY_PERF_MESH_SMALL;
   const uint32_t max_vertex = (VKRAY_PERF_MESH_SMALL + 1u) * (VKRAY_PERF_MESH_SMALL + 1u) - 1u;
   const VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR |
                                                      VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;
   perf_geom_mesh(&geom, perf.mesh64_vtx.addr, perf.mesh64_idx.addr, max_vertex);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;

   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0) {
      snprintf(perf.why, sizeof(perf.why), "vkGetAccelerationStructureBuildSizesKHR returned 0 bytes");
      perf_report(name, "build", NULL, 0u, 0u, 0u, (uint32_t)VKRAY_PERF_X16 * leaves, 1, 1);
      return;
   }
   VKRAY_AS dst[VKRAY_PERF_X16];
   VKRAY_BUF scratch[VKRAY_PERF_X16];
   VkDeviceAddress saddr[VKRAY_PERF_X16];
   memset(dst, 0, sizeof(dst));
   memset(scratch, 0, sizeof(scratch));
   memset(saddr, 0, sizeof(saddr));
   for (uint32_t i = 0; i < VKRAY_PERF_X16; i++) {
      char what[64];
      snprintf(what, sizeof(what), "%s[%u]", name, i);
      as_create(&dst[i], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize, what);
      buf_create(&scratch[i], sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, what);
      saddr[i] = scratch_addr(&scratch[i], sz.buildScratchSize);
   }

   g_step = name;
   double us[VKRAY_PERF_REPS_MAX];
   uint32_t n = 0u;
   int failed = 0;
   for (uint32_t sample = 0u; !failed && sample <= perf.reps; sample++) {
      /* sample 0 是预热，不计时；其后 reps 次按时间戳差计 */
      perf_begin();
      if (batch) {
         VkAccelerationStructureBuildGeometryInfoKHR infos[VKRAY_PERF_X16];
         const VkAccelerationStructureBuildRangeInfoKHR *ranges[VKRAY_PERF_X16];
         for (uint32_t i = 0; i < VKRAY_PERF_X16; i++) {
            perf_build_info(&infos[i], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geom, 1u, saddr[i]);
            infos[i].dstAccelerationStructure = dst[i].as;
            ranges[i] = &range;
         }
         vkCmdBuildAccelerationStructuresKHR(g.cmd, VKRAY_PERF_X16, infos, ranges);
      } else {
         for (uint32_t i = 0; i < VKRAY_PERF_X16; i++)
            perf_record_build_plain(&dst[i], &geom, 1u, &range, flags, saddr[i]);
      }
      if (sample == 0u) {
         if (perf_submit_only() != 0)
            failed = 1;
      } else if (perf_end(&us[n]) != 0) {
         failed = 1;
         break;
      } else {
         n++;
      }
   }
   uint64_t compacted = 0u;
   if (!failed) {
      VkAccelerationStructureKHR hs[VKRAY_PERF_X16];
      uint64_t comp[VKRAY_PERF_X16];
      memset(comp, 0, sizeof(comp));
      for (uint32_t i = 0; i < VKRAY_PERF_X16; i++)
         hs[i] = dst[i].as;
      as_query_props(VKRAY_PERF_X16, hs, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, comp,
                     "query compacted sizes (perf)");
      for (uint32_t i = 0; i < VKRAY_PERF_X16; i++)
         compacted += comp[i];
   }
   perf_report(name, "build", us, n, (uint64_t)sz.accelerationStructureSize * VKRAY_PERF_X16, compacted,
               (uint32_t)VKRAY_PERF_X16 * leaves, 1, failed);
   for (uint32_t i = 0; i < VKRAY_PERF_X16; i++) {
      buf_destroy(&scratch[i]);
      as_destroy(&dst[i]);
   }
}

static void
perf_case_build_m64_x16_calls(void)
{
   perf_case_x16("build_m64_x16_calls", 0);
}

static void
perf_case_build_m64_x16_batch(void)
{
   perf_case_x16("build_m64_x16_batch", 1);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 遍历用例：T(8, M256) 的场景、两种入口的管线与四项读数
 * ------------------------------------------------------------------------------------------------------------------ */
/* FNV-1a 32 位哈希：偏移 0x811c9dc5、质数 0x01000193，按小端逐字节吃 count 个字。checksum_id 是逐条
 * hash32(状态, 实例自定义号, 图元号) 按 2^32 取模相加，checksum_t 是逐条 hash32(t 的位) 相加 */
static uint32_t
perf_fnv1a32(const uint32_t *words, uint32_t count)
{
   uint32_t h = 0x811c9dc5u;

   for (uint32_t i = 0; i < count; i++) {
      uint32_t v = words[i];
      for (uint32_t b = 0; b < 4u; b++) {
         h ^= v & 0xffu;
         h *= 0x01000193u;
         v >>= 8u;
      }
   }
   return h;
}

/* 一份记录缓冲的读数：命中条数、两个校验和（逐条按 32 位一起加，溢出即按 2^32 取模） */
static void
perf_trace_tally(const uint32_t *rec, uint32_t *hits, uint32_t *checksum_id, uint32_t *checksum_t)
{
   uint32_t n = 0u, id = 0u, t = 0u;

   for (uint32_t r = 0; r < VKRAY_PERF_TRACE_RAYS; r++) {
      const uint32_t *one = rec + (size_t)r * VKRAY_PERF_TRACE_REC;

      if (one[0] != 0u)
         n++;
      id += perf_fnv1a32(one, 3u);
      t += perf_fnv1a32(&one[3], 1u);
   }
   *hits = n;
   *checksum_id = id;
   *checksum_t = t;
}

/* 一份着色器模块；失败时写一行原因并返回空句柄（vkray.c 的 vkray_module 在性能用例之后才定义） */
static VkShaderModule
perf_trace_module(const uint32_t *words, uint32_t count, const char *what)
{
   VkShaderModuleCreateInfo ci;
   VkShaderModule m = VK_NULL_HANDLE;
   VkResult r;

   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   ci.codeSize = (size_t)count * sizeof(uint32_t);
   ci.pCode = words;
   r = vkCreateShaderModule(g.dev, &ci, NULL, &m);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreateShaderModule(%s) -> %s", what, vk_result_str(r));
      return VK_NULL_HANDLE;
   }
   return m;
}

/* 遍历用例的顶层结构：PREFER_FAST_TRACE 建的 T(8, M256)，实例数组与参照底层结构都来自整次运行共用的
 * 那一份（blas256 也是 PREFER_FAST_TRACE 建的）。建不起来时终止整个进程（两种入口都要它） */
static void
perf_trace_scene(void)
{
   if (perf.trace_scene_ready)
      return;
   const uint32_t leaves = VKRAY_PERF_TLAS_SMALL * VKRAY_PERF_TLAS_SMALL;
   const VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;

   perf_geom_instances(&geom, perf.inst8.addr);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;
   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0)
      fail_other(EXIT_VK_ERROR, "the perf trace top level structure has 0 bytes");
   as_create(&perf.trace_tlas, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sz.accelerationStructureSize,
             "perf trace TLAS");
   VKRAY_BUF scratch;
   buf_create(&scratch, sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "perf trace TLAS scratch");
   const VkDeviceAddress saddr = scratch_addr(&scratch, sz.buildScratchSize);
   g_step = "perf trace TLAS";
   begin_record();
   perf_record_build_plain(&perf.trace_tlas, &geom, 1u, &range, flags, saddr);
   if (perf_submit_only() != 0)
      fail_other(EXIT_TIMEOUT, perf.why);
   buf_destroy(&scratch);
   perf.trace_scene_ready = 1;
}

/* 遍历用例的描述符集布局：0 号加速结构、1 号输出记录、2 号主光线记录（散射光线读它）。两个阶段的
 * 位掩码分开给：加速结构只有发出光线的阶段用，两块存储缓冲由命中、未命中与光线生成（或计算段）读写 */
static VkDescriptorSetLayout
perf_trace_layout_create(VkShaderStageFlags as_stage, VkShaderStageFlags buf_stage, const char *what)
{
   VkDescriptorSetLayoutBinding bind[3];
   VkDescriptorSetLayoutCreateInfo sl;
   VkDescriptorSetLayout layout = VK_NULL_HANDLE;
   VkResult r;

   memset(bind, 0, sizeof(bind));
   bind[0].binding = 0;
   bind[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   bind[0].descriptorCount = 1;
   bind[0].stageFlags = as_stage;
   for (uint32_t i = 1u; i < 3u; i++) {
      bind[i].binding = i;
      bind[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      bind[i].descriptorCount = 1;
      bind[i].stageFlags = buf_stage;
   }
   memset(&sl, 0, sizeof(sl));
   sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   sl.bindingCount = 3;
   sl.pBindings = bind;
   r = vkCreateDescriptorSetLayout(g.dev, &sl, NULL, &layout);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreateDescriptorSetLayout(%s) -> %s", what, vk_result_str(r));
      return VK_NULL_HANDLE;
   }
   return layout;
}

/* 遍历用例的描述符池与两个集：输出分别指向主光线与散射光线的记录缓冲（两块的输入都是主光线那一块） */
static int
perf_trace_sets_create(VkDescriptorSetLayout layout, VkDescriptorPool *pool, VkDescriptorSet *set_primary,
                       VkDescriptorSet *set_scatter, const char *what)
{
   VkDescriptorPoolSize ps[2];
   VkDescriptorPoolCreateInfo pci;
   VkDescriptorSetAllocateInfo ai;
   VkResult r;

   memset(ps, 0, sizeof(ps));
   ps[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   ps[0].descriptorCount = 2u;
   ps[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   ps[1].descriptorCount = 4u;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   pci.maxSets = 2u;
   pci.poolSizeCount = 2u;
   pci.pPoolSizes = ps;
   r = vkCreateDescriptorPool(g.dev, &pci, NULL, pool);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreateDescriptorPool(%s) -> %s", what, vk_result_str(r));
      return 0;
   }
   VkDescriptorSetLayout layouts[2] = { layout, layout };
   memset(&ai, 0, sizeof(ai));
   ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   ai.descriptorPool = *pool;
   ai.descriptorSetCount = 2u;
   ai.pSetLayouts = layouts;
   VkDescriptorSet sets[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
   r = vkAllocateDescriptorSets(g.dev, &ai, sets);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkAllocateDescriptorSets(%s) -> %s", what, vk_result_str(r));
      return 0;
   }
   *set_primary = sets[0];
   *set_scatter = sets[1];
   return 1;
}

/* 写一份遍历用例的描述符集：0 号加速结构、1 号输出缓冲、2 号主光线记录缓冲 */
static void
perf_trace_write_set(VkDescriptorSet set, VkAccelerationStructureKHR as, VkBuffer out, VkBuffer in)
{
   VkAccelerationStructureKHR handle = as;
   VkWriteDescriptorSetAccelerationStructureKHR was;
   VkWriteDescriptorSet w[3];
   VkDescriptorBufferInfo bi[2];

   memset(&was, 0, sizeof(was));
   was.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
   was.accelerationStructureCount = 1;
   was.pAccelerationStructures = &handle;
   memset(w, 0, sizeof(w));
   w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   w[0].pNext = &was;
   w[0].dstSet = set;
   w[0].dstBinding = 0;
   w[0].descriptorCount = 1;
   w[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   memset(bi, 0, sizeof(bi));
   bi[0].buffer = out;
   bi[0].offset = 0;
   bi[0].range = VK_WHOLE_SIZE;
   bi[1].buffer = in;
   bi[1].offset = 0;
   bi[1].range = VK_WHOLE_SIZE;
   for (uint32_t i = 0u; i < 2u; i++) {
      w[i + 1u].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w[i + 1u].dstSet = set;
      w[i + 1u].dstBinding = 1u + i;
      w[i + 1u].descriptorCount = 1;
      w[i + 1u].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      w[i + 1u].pBufferInfo = &bi[i];
   }
   vkUpdateDescriptorSets(g.dev, 3, w, 0, NULL);
}

/* 光追管线的三条着色器表（射线生成、未命中、命中各一条记录）：各表基址按 shaderGroupBaseAlignment
 * 向上取整，多开 VKRAY_RTP_SBT_PAD 字节让出取整的余量；可调用表为空 */
static int
perf_trace_sbt_create(VkPipeline pipe)
{
   const uint32_t handle_size = g.rtp_props.shaderGroupHandleSize;
   const uint32_t handle_align = g.rtp_props.shaderGroupHandleAlignment != 0u
                                    ? g.rtp_props.shaderGroupHandleAlignment
                                    : 1u;
   const uint32_t base_align = g.rtp_props.shaderGroupBaseAlignment != 0u
                                  ? g.rtp_props.shaderGroupBaseAlignment
                                  : 1u;
   const uint32_t stride = (uint32_t)align_up(handle_size + 0u, handle_align);
   const uint32_t groups = 3u;
   uint8_t *rec = NULL;
   VkResult r;

   if (handle_size == 0u || stride == 0u) {
      snprintf(perf.why, sizeof(perf.why), "perf trace SBT: shaderGroupHandleSize=%u", handle_size);
      return 0;
   }
   rec = (uint8_t *)malloc((size_t)groups * (size_t)handle_size);
   if (rec == NULL) {
      snprintf(perf.why, sizeof(perf.why), "no host memory for %u group handles", groups);
      return 0;
   }
   r = vkGetRayTracingShaderGroupHandlesKHR(g.dev, pipe, 0u, groups,
                                            (size_t)groups * (size_t)handle_size, rec);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkGetRayTracingShaderGroupHandlesKHR(perf trace) -> %s",
               vk_result_str(r));
      free(rec);
      return 0;
   }
   VkDeviceSize off[3];
   off[0] = 0u;
   off[1] = align_up(off[0] + stride, base_align);
   off[2] = align_up(off[1] + stride, base_align);
   const VkDeviceSize total = off[2] + stride;
   buf_create(&perf.trace_sbt, total + VKRAY_RTP_SBT_PAD, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,
              "perf trace SBT");
   const VkDeviceAddress base = (VkDeviceAddress)align_up((uint64_t)perf.trace_sbt.addr, base_align);
   uint8_t *sbt = (uint8_t *)perf.trace_sbt.map + (size_t)(base - perf.trace_sbt.addr);
   memset(sbt, 0, (size_t)total);
   for (uint32_t i = 0u; i < groups; i++)
      memcpy(sbt + off[i], rec + (size_t)i * (size_t)handle_size, handle_size);
   buf_flush(&perf.trace_sbt);
   free(rec);

   const VkDeviceSize size_one = (VkDeviceSize)stride;
   perf.trace_sbt_raygen.deviceAddress = base + off[0];
   perf.trace_sbt_raygen.size = size_one;
   perf.trace_sbt_raygen.stride = size_one;
   perf.trace_sbt_miss.deviceAddress = base + off[1];
   perf.trace_sbt_miss.size = size_one;
   perf.trace_sbt_miss.stride = size_one;
   perf.trace_sbt_hit.deviceAddress = base + off[2];
   perf.trace_sbt_hit.size = size_one;
   perf.trace_sbt_hit.stride = size_one;
   memset(&perf.trace_sbt_callable, 0, sizeof(perf.trace_sbt_callable));
   return 1;
}

/* 光追管线入口的管线、描述符与着色器表：三个组（光线生成、未命中、命中），递归深度 1 */
static void
perf_trace_rtp_setup(void)
{
   /* 设备没有启用光追管线扩展时入口函数为空，调用方按 SKIP 处理（这里不建任何东西） */
   if (!g.ext_rtp_dev || g.rtp_feat.rayTracingPipeline != VK_TRUE)
      return;
   if (perf.trace_rtp_ready || perf.trace_rtp_why[0] != '\0')
      return;
   perf.trace_rtp_set_layout = perf_trace_layout_create(
      VK_SHADER_STAGE_RAYGEN_BIT_KHR,
      VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_MISS_BIT_KHR | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
      "perf trace rtp");
   if (perf.trace_rtp_set_layout == VK_NULL_HANDLE)
      goto fail;
   if (!perf_trace_sets_create(perf.trace_rtp_set_layout, &perf.trace_rtp_pool, &perf.trace_rtp_set_primary,
                               &perf.trace_rtp_set_scatter, "perf trace rtp"))
      goto fail;

   VkPushConstantRange pcr;
   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   pcr.offset = 0;
   pcr.size = (uint32_t)sizeof(uint32_t);
   VkPipelineLayoutCreateInfo pli;
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &perf.trace_rtp_set_layout;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pcr;
   VkResult r = vkCreatePipelineLayout(g.dev, &pli, NULL, &perf.trace_rtp_layout);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreatePipelineLayout(perf trace rtp) -> %s", vk_result_str(r));
      goto fail;
   }

   perf.trace_mod_rgen = perf_trace_module(perf_rgen_spv, PERF_RGEN_SPV_WORDS, "perf.rgen");
   perf.trace_mod_rchit = perf_trace_module(perf_rchit_spv, PERF_RCHIT_SPV_WORDS, "perf.rchit");
   perf.trace_mod_rmiss = perf_trace_module(perf_rmiss_spv, PERF_RMISS_SPV_WORDS, "perf.rmiss");
   if (perf.trace_mod_rgen == VK_NULL_HANDLE || perf.trace_mod_rchit == VK_NULL_HANDLE ||
       perf.trace_mod_rmiss == VK_NULL_HANDLE)
      goto fail;

   VkPipelineShaderStageCreateInfo st[3];
   VkRayTracingShaderGroupCreateInfoKHR gr[3];
   VkRayTracingPipelineCreateInfoKHR ci;
   for (uint32_t i = 0u; i < 3u; i++) {
      memset(&st[i], 0, sizeof(st[i]));
      st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[i].pName = "main";
      memset(&gr[i], 0, sizeof(gr[i]));
      gr[i].sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
      gr[i].generalShader = VK_SHADER_UNUSED_KHR;
      gr[i].closestHitShader = VK_SHADER_UNUSED_KHR;
      gr[i].anyHitShader = VK_SHADER_UNUSED_KHR;
      gr[i].intersectionShader = VK_SHADER_UNUSED_KHR;
   }
   st[0].stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   st[0].module = perf.trace_mod_rgen;
   st[1].stage = VK_SHADER_STAGE_MISS_BIT_KHR;
   st[1].module = perf.trace_mod_rmiss;
   st[2].stage = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
   st[2].module = perf.trace_mod_rchit;
   gr[0].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
   gr[0].generalShader = 0u;
   gr[1].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
   gr[1].generalShader = 1u;
   gr[2].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
   gr[2].closestHitShader = 2u;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
   ci.stageCount = 3u;
   ci.pStages = st;
   ci.groupCount = 3u;
   ci.pGroups = gr;
   ci.maxPipelineRayRecursionDepth = 1u;
   ci.layout = perf.trace_rtp_layout;
   r = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &ci, NULL, &perf.trace_rtp_pipe);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreateRayTracingPipelinesKHR(perf trace) -> %s", vk_result_str(r));
      goto fail;
   }
   if (!perf_trace_sbt_create(perf.trace_rtp_pipe))
      goto fail;
   perf.trace_rtp_ready = 1;
   return;
fail:
   snprintf(perf.trace_rtp_why, sizeof(perf.trace_rtp_why), "%s", perf.why);
}

/* 光线查询入口的计算管线：8×8 工作组、一条光线一个线程 */
static void
perf_trace_rq_setup(void)
{
   /* 设备不报光线查询时调用方按 SKIP 处理 */
   if (g.ext_rq != VK_TRUE || g.rq_feat.rayQuery != VK_TRUE)
      return;
   if (perf.trace_rq_ready || perf.trace_rq_why[0] != '\0')
      return;
   perf.trace_rq_set_layout = perf_trace_layout_create(VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_COMPUTE_BIT,
                                                        "perf trace rq");
   if (perf.trace_rq_set_layout == VK_NULL_HANDLE)
      goto fail;
   if (!perf_trace_sets_create(perf.trace_rq_set_layout, &perf.trace_rq_pool, &perf.trace_rq_set_primary,
                               &perf.trace_rq_set_scatter, "perf trace rq"))
      goto fail;

   VkPushConstantRange pcr;
   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   pcr.offset = 0;
   pcr.size = (uint32_t)sizeof(uint32_t);
   VkPipelineLayoutCreateInfo pli;
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &perf.trace_rq_set_layout;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pcr;
   VkResult r = vkCreatePipelineLayout(g.dev, &pli, NULL, &perf.trace_rq_layout);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreatePipelineLayout(perf trace rq) -> %s", vk_result_str(r));
      goto fail;
   }
   perf.trace_mod_rq = perf_trace_module(perf_rq_comp_spv, PERF_RQ_COMP_SPV_WORDS, "perf_rq.comp");
   if (perf.trace_mod_rq == VK_NULL_HANDLE)
      goto fail;

   VkComputePipelineCreateInfo ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   ci.stage.module = perf.trace_mod_rq;
   ci.stage.pName = "main";
   ci.layout = perf.trace_rq_layout;
   r = vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &ci, NULL, &perf.trace_rq_pipe);
   if (r != VK_SUCCESS) {
      snprintf(perf.why, sizeof(perf.why), "vkCreateComputePipelines(perf trace rq) -> %s", vk_result_str(r));
      goto fail;
   }
   perf.trace_rq_ready = 1;
   return;
fail:
   snprintf(perf.trace_rq_why, sizeof(perf.trace_rq_why), "%s", perf.why);
}

/* 遍历用例的共用准备：场景与两种入口的资源，第一次选中的遍历用例建一次 */
static void
perf_trace_setup(void)
{
   perf_trace_scene();
   perf_trace_rtp_setup();
   perf_trace_rq_setup();
}

/* 录一次遍历：两张时间戳之间只有这一条 vkCmdTraceRaysKHR 或 vkCmdDispatch（调用方决定是否计时）；
 * 计算段的组数为 1280/8 与 720/8 */
static void
perf_trace_record(uint32_t entry, VkDescriptorSet set, uint32_t mode)
{
   const uint32_t pc_mode = mode;

   if (entry == 0u) {
      vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, perf.trace_rtp_pipe);
      vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, perf.trace_rtp_layout, 0, 1, &set,
                              0, NULL);
      vkCmdPushConstants(g.cmd, perf.trace_rtp_layout, VK_SHADER_STAGE_RAYGEN_BIT_KHR, 0, sizeof(pc_mode),
                         &pc_mode);
      vkCmdTraceRaysKHR(g.cmd, &perf.trace_sbt_raygen, &perf.trace_sbt_miss, &perf.trace_sbt_hit,
                        &perf.trace_sbt_callable, VKRAY_PERF_TRACE_W, VKRAY_PERF_TRACE_H, 1u);
   } else {
      vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, perf.trace_rq_pipe);
      vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, perf.trace_rq_layout, 0, 1, &set, 0, NULL);
      vkCmdPushConstants(g.cmd, perf.trace_rq_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc_mode), &pc_mode);
      vkCmdDispatch(g.cmd, VKRAY_PERF_TRACE_W / 8u, VKRAY_PERF_TRACE_H / 8u, 1u);
   }
}

/* 记录里 t 的那一个字按位换回单精度（行文用；vkray.c 的 rq_asfloat 在性能用例之后才定义） */
static float
perf_trace_asfloat(uint32_t u)
{
   float f;
   memcpy(&f, &u, sizeof(f));
   return f;
}

/* 逐条对照两份记录缓冲（只比状态、实例自定义号与图元号，t 按位不比：两种入口的浮点次序可能不同），
 * 不符时打印前四条。返回不符的条数 */
static uint32_t
perf_trace_compare(const char *name, const uint32_t *got, const uint32_t *want)
{
   uint32_t bad = 0u;

   for (uint32_t r = 0; r < VKRAY_PERF_TRACE_RAYS; r++) {
      const uint32_t *a = got + (size_t)r * VKRAY_PERF_TRACE_REC;
      const uint32_t *b = want + (size_t)r * VKRAY_PERF_TRACE_REC;

      if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2])
         continue;
      bad++;
      if (bad <= 4u)
         printf("VKRAY-PERF ray=%u case=%s got=status=%u cid=%u prim=%u t=%.6f other=status=%u cid=%u prim=%u "
                "t=%.6f\n",
                r, name, a[0], a[1], a[2], (double)perf_trace_asfloat(a[3]), b[0], b[1], b[2],
                (double)perf_trace_asfloat(b[3]));
   }
   fflush(stdout);
   return bad;
}

/* 一个遍历用例的读数行与判定行：读数行 what=trace，另带 rays、hits 与两个校验和 */
static void
perf_trace_report(const char *name, const double *us, uint32_t n, uint32_t hits, uint32_t checksum_id,
                  uint32_t checksum_t, int failed, const char *failure)
{
   char tn[64];
   snprintf(tn, sizeof(tn), "perf_%s", name);
   double mn = 0.0, mx = 0.0;
   if (n > 0u) {
      mn = us[0];
      mx = us[0];
      for (uint32_t i = 1u; i < n; i++) {
         if (us[i] < mn)
            mn = us[i];
         if (us[i] > mx)
            mx = us[i];
      }
      printf("VKRAY-PERF case=%s what=trace samples=%u median_us=%.1f min_us=%.1f max_us=%.1f rays=%u hits=%u "
             "checksum_id=0x%08x checksum_t=0x%08x\n",
             name, n, perf_median(us, n), mn, mx, (unsigned)VKRAY_PERF_TRACE_RAYS, hits, checksum_id, checksum_t);
      fflush(stdout);
   }
   if (!failed) {
      for (uint32_t i = 0; i < n; i++) {
         if (us[i] > VKRAY_PERF_LIMIT_US) {
            snprintf(perf.why, sizeof(perf.why),
                     "one submission took %.0f us, too close to the 2 s GPU timeout check", us[i]);
            failed = 1;
            break;
         }
      }
   }
   if (failed)
      test_line(tn, 0, "%s", failure != NULL && failure[0] != '\0' ? failure : perf.why);
   else if (n == 0u)
      test_line(tn, 0, "no sample was collected");
   else
      test_line(tn, 1, "hits=%u checksum_id=0x%08x checksum_t=0x%08x over %u samples, max_us=%.1f is below the "
                "%.0f us limit",
                hits, checksum_id, checksum_t, n, mx, VKRAY_PERF_LIMIT_US);
}

/* 一个遍历用例：entry 0 光追管线、1 光线查询；kind 0 主光线、1 散射光线。散射光线先用同一入口派一次
 * 主光线（不计时）填好主光线记录，再预热一次散射光线、reps 次采样。每次采样一次提交，读回记录缓冲算
 * 读数；采样之间 checksum_id 不全都相同判 FAIL；两种入口对同一种光线报出的 hits 不同也判 FAIL */
static void
perf_case_trace(uint32_t entry, uint32_t kind)
{
   char name[32];
   char why[VKRAY_PERF_WHY];
   int failed = 0;

   snprintf(name, sizeof(name), "%s_%s", entry == 0u ? "trace" : "rq",
            kind == VKRAY_PERF_TRACE_MODE_SCATTER ? "scatter" : "primary");
   g_step = name;
   why[0] = '\0';
   if (entry == 0u) {
      if (!g.ext_rtp_dev || g.rtp_feat.rayTracingPipeline != VK_TRUE) {
         char tn[64];
         snprintf(tn, sizeof(tn), "perf_%s", name);
         skip_line(tn, "reason=no_ray_tracing_pipeline");
         return;
      }
   } else {
      if (g.ext_rq != VK_TRUE || g.rq_feat.rayQuery != VK_TRUE) {
         char tn[64];
         snprintf(tn, sizeof(tn), "perf_%s", name);
         skip_line(tn, "reason=no_ray_query");
         return;
      }
   }
   perf_trace_setup();
   const int ready = entry == 0u ? perf.trace_rtp_ready : perf.trace_rq_ready;
   if (!ready) {
      snprintf(why, sizeof(why), "%s", entry == 0u ? perf.trace_rtp_why : perf.trace_rq_why);
      perf_trace_report(name, NULL, 0u, 0u, 0u, 0u, 1, why);
      return;
   }

   const int scatter = kind == VKRAY_PERF_TRACE_MODE_SCATTER;
   const VkDeviceSize bytes = (VkDeviceSize)VKRAY_PERF_TRACE_RAYS * VKRAY_PERF_TRACE_REC * sizeof(uint32_t);
   VKRAY_BUF primary, scatter_rec;
   memset(&primary, 0, sizeof(primary));
   memset(&scatter_rec, 0, sizeof(scatter_rec));
   buf_create(&primary, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "perf trace primary records");
   if (scatter)
      buf_create(&scatter_rec, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "perf trace scatter records");
   const VkDescriptorSet set_primary =
      entry == 0u ? perf.trace_rtp_set_primary : perf.trace_rq_set_primary;
   const VkDescriptorSet set_scatter =
      entry == 0u ? perf.trace_rtp_set_scatter : perf.trace_rq_set_scatter;
   perf_trace_write_set(set_primary, perf.trace_tlas.as, primary.buf, primary.buf);
   if (scatter)
      perf_trace_write_set(set_scatter, perf.trace_tlas.as, scatter_rec.buf, primary.buf);

   const VkPipelineStageFlags stage = entry == 0u ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR
                                                 : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
   double us[VKRAY_PERF_REPS_MAX];
   uint32_t n = 0u, hits = 0u, checksum_id = 0u, checksum_t = 0u;
   uint32_t first_id = 0u, timed_seen = 0u;
   int id_stable = 1;
   VKRAY_BUF *const dst = scatter ? &scatter_rec : &primary; /* 本用例读回的记录缓冲 */

   for (uint32_t sample = 0u; !failed && sample <= perf.reps; sample++) {
      /* 散射光线先派一次主光线：同一用例第一步，不计时（记录缓冲供本用例的散射光线读） */
      if (scatter && sample == 0u) {
         begin_record();
         perf_trace_record(entry, set_primary, VKRAY_PERF_TRACE_MODE_PRIMARY);
         if (perf_submit_only() != 0) {
            failed = 1;
            break;
         }
      }
      const VkDescriptorSet out_set = scatter ? set_scatter : set_primary;
      if (sample == 0u) {
         /* 预热一次：不计时，也不判 1.5 秒 */
         begin_record();
         perf_trace_record(entry, out_set, kind);
         if (perf_submit_only() != 0) {
            failed = 1;
            break;
         }
      } else {
         perf_begin();
         perf_trace_record(entry, out_set, kind);
         if (perf_finish_sample(&us[n], stage) != 0) {
            failed = 1;
            break;
         }
         n++;
      }
      buf_invalidate(dst);
      perf_trace_tally((const uint32_t *)dst->map, &hits, &checksum_id, &checksum_t);
      if (sample >= 1u) {
         if (timed_seen == 0u)
            first_id = checksum_id;
         else if (checksum_id != first_id)
            id_stable = 0;
         timed_seen++;
      }
   }
   if (failed) {
      /* 提交失败时 why 取 perf_end 写下的那一行原文 */
      snprintf(why, sizeof(why), "%s", perf.why);
   } else if (!id_stable || timed_seen != perf.reps) {
      if (!id_stable)
         snprintf(why, sizeof(why), "checksum_id changed between samples (the result varies from sample to sample)");
      else
         snprintf(why, sizeof(why), "only %u of %u samples were collected", timed_seen, perf.reps);
      failed = 1;
   } else {
      perf.trace_result[entry][kind].hits = hits;
      perf.trace_result[entry][kind].checksum_id = checksum_id;
      perf.trace_result[entry][kind].checksum_t = checksum_t;
      perf.trace_result[entry][kind].valid = 1;
      /* 两种入口对同一种光线必须命中同一批光线（hits 相同）。命中号逐条对照另打印不计入判据的行：
       * 落在共享边或顶点上的少数光线，两种入口可能报出相邻的两个图元（同一命中点），规范允许这种
       * 归属由实现定，PanVK 两种入口共用同一段软件遍历、应逐位相同 */
      const uint32_t other = 1u - entry;
      if (perf.trace_keep_valid[kind] && perf.trace_result[other][kind].valid) {
         buf_invalidate(&perf.trace_keep_rec[kind]);
         const uint32_t differing = perf_trace_compare(
            name, (const uint32_t *)dst->map, (const uint32_t *)perf.trace_keep_rec[kind].map);
         printf("VKRAY-PERF compare=%s rtp_hits=%u rtp_checksum_id=0x%08x rq_hits=%u rq_checksum_id=0x%08x "
                "differing_rays=%u\n",
                kind == VKRAY_PERF_TRACE_MODE_SCATTER ? "scatter" : "primary",
                perf.trace_result[0][kind].hits, perf.trace_result[0][kind].checksum_id,
                perf.trace_result[1][kind].hits, perf.trace_result[1][kind].checksum_id, differing);
         fflush(stdout);
         if (perf.trace_result[other][kind].hits != hits) {
            snprintf(why, sizeof(why),
                     "hits=%u differ from the %s entry (hits=%u)", hits,
                     other == 0u ? "ray tracing pipeline" : "ray query",
                     perf.trace_result[other][kind].hits);
            failed = 1;
         }
      }
   }
   perf_trace_report(name, us, n, hits, checksum_id, checksum_t, failed, why);
   /* 先运行的那一种入口留下自己的记录缓冲供后一种入口对照，整次运行的拆除再销毁它 */
   if (!perf.trace_keep_valid[kind] && n > 0u) {
      perf.trace_keep_rec[kind] = scatter ? scatter_rec : primary;
      memset(scatter ? &scatter_rec : &primary, 0, sizeof(VKRAY_BUF));
      perf.trace_keep_valid[kind] = 1;
   }
   buf_destroy(&scatter_rec);
   buf_destroy(&primary);
}

static void
perf_case_trace_primary(void)
{
   perf_case_trace(0u, VKRAY_PERF_TRACE_MODE_PRIMARY);
}

static void
perf_case_trace_scatter(void)
{
   perf_case_trace(0u, VKRAY_PERF_TRACE_MODE_SCATTER);
}

static void
perf_case_rq_primary(void)
{
   perf_case_trace(1u, VKRAY_PERF_TRACE_MODE_PRIMARY);
}

static void
perf_case_rq_scatter(void)
{
   perf_case_trace(1u, VKRAY_PERF_TRACE_MODE_SCATTER);
}

/* 拆除遍历用例的资源：管线、模块、描述符与场景 */
static void
perf_trace_destroy(void)
{
   if (g.dev == VK_NULL_HANDLE)
      return;
   if (perf.trace_rtp_pipe != VK_NULL_HANDLE)
      vkDestroyPipeline(g.dev, perf.trace_rtp_pipe, NULL);
   if (perf.trace_rq_pipe != VK_NULL_HANDLE)
      vkDestroyPipeline(g.dev, perf.trace_rq_pipe, NULL);
   VkShaderModule mods[4] = { perf.trace_mod_rgen, perf.trace_mod_rchit, perf.trace_mod_rmiss,
                              perf.trace_mod_rq };
   for (uint32_t i = 0u; i < 4u; i++)
      if (mods[i] != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, mods[i], NULL);
   if (perf.trace_rtp_layout != VK_NULL_HANDLE)
      vkDestroyPipelineLayout(g.dev, perf.trace_rtp_layout, NULL);
   if (perf.trace_rq_layout != VK_NULL_HANDLE)
      vkDestroyPipelineLayout(g.dev, perf.trace_rq_layout, NULL);
   if (perf.trace_rtp_pool != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(g.dev, perf.trace_rtp_pool, NULL);
   if (perf.trace_rq_pool != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(g.dev, perf.trace_rq_pool, NULL);
   if (perf.trace_rtp_set_layout != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(g.dev, perf.trace_rtp_set_layout, NULL);
   if (perf.trace_rq_set_layout != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(g.dev, perf.trace_rq_set_layout, NULL);
   buf_destroy(&perf.trace_sbt);
   for (uint32_t i = 0u; i < VKRAY_PERF_TRACE_RAYS_KINDS; i++) {
      if (perf.trace_keep_valid[i])
         buf_destroy(&perf.trace_keep_rec[i]);
      perf.trace_keep_valid[i] = 0;
   }
   if (perf.trace_scene_ready)
      as_destroy(&perf.trace_tlas);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 用例表与 -only
 * ------------------------------------------------------------------------------------------------------------------ */
static const struct VKRAY_PERF_CASE vkray_perf_cases[] = {
   { "build_m256_none", VKRAY_PERF_GROUP_BUILD, perf_case_build_m256_none },
   { "build_m256_fast_trace", VKRAY_PERF_GROUP_BUILD, perf_case_build_m256_fast_trace },
   { "build_m256_fast_build", VKRAY_PERF_GROUP_BUILD, perf_case_build_m256_fast_build },
   { "build_m256_allow_update", VKRAY_PERF_GROUP_BUILD, perf_case_build_m256_allow_update },
   { "update_m256", VKRAY_PERF_GROUP_BUILD, perf_case_update_m256 },
   { "build_tlas_8x8", VKRAY_PERF_GROUP_BUILD, perf_case_build_tlas_8x8 },
   { "build_tlas_64x64", VKRAY_PERF_GROUP_BUILD, perf_case_build_tlas_64x64 },
   { "build_m64_x16_calls", VKRAY_PERF_GROUP_BUILD, perf_case_build_m64_x16_calls },
   { "build_m64_x16_batch", VKRAY_PERF_GROUP_BUILD, perf_case_build_m64_x16_batch },
   { "trace_primary", VKRAY_PERF_GROUP_TRACE, perf_case_trace_primary },
   { "trace_scatter", VKRAY_PERF_GROUP_TRACE, perf_case_trace_scatter },
   { "rq_primary", VKRAY_PERF_GROUP_TRACE, perf_case_rq_primary },
   { "rq_scatter", VKRAY_PERF_GROUP_TRACE, perf_case_rq_scatter },
};

_Static_assert(sizeof(vkray_perf_cases) / sizeof(vkray_perf_cases[0]) <= VKRAY_PERF_MAX_CASES,
               "VKRAY_PERF_MAX_CASES must cover the perf case table");

#define VKRAY_PERF_CASE_COUNT ((uint32_t)(sizeof(vkray_perf_cases) / sizeof(vkray_perf_cases[0])))

/* 用例是否被 -only 选中：没给 -only 时全部；按用例名或组名都可以 */
static int
perf_case_selected(uint32_t i)
{
   if (perf.only_all)
      return 1;
   if (i >= VKRAY_PERF_CASE_COUNT)
      return 0;
   return perf.only_case[i] != 0 || perf.only_group[vkray_perf_cases[i].group] != 0;
}

/* 解析 -perf 下的 -only 列表：用例名、perf_build、perf_trace，逗号分隔。有不认的名字或空列表时回 0 */
static int
vkray_perf_only_parse(const char *list)
{
   char buf[512];
   char *ctx = NULL;
   int any = 0;
   if (strlen(list) >= sizeof(buf))
      return 0;
   strcpy(buf, list);
   perf.only_all = 0;
   for (uint32_t g = 0u; g < VKRAY_PERF_GROUPS; g++)
      perf.only_group[g] = 0u;
   for (uint32_t i = 0u; i < VKRAY_PERF_MAX_CASES; i++)
      perf.only_case[i] = 0u;
   for (char *tok = strtok_s(buf, ",", &ctx); tok != NULL; tok = strtok_s(NULL, ",", &ctx)) {
      if (strcmp(tok, "perf_build") == 0) {
         perf.only_group[VKRAY_PERF_GROUP_BUILD] = 1u;
         any = 1;
         continue;
      }
      if (strcmp(tok, "perf_trace") == 0) {
         perf.only_group[VKRAY_PERF_GROUP_TRACE] = 1u;
         any = 1;
         continue;
      }
      uint32_t i;
      for (i = 0u; i < VKRAY_PERF_CASE_COUNT; i++)
         if (strcmp(tok, vkray_perf_cases[i].name) == 0)
            break;
      if (i == VKRAY_PERF_CASE_COUNT)
         return 0;
      perf.only_case[i] = 1u;
      any = 1;
   }
   return any;
}

/* 设备一侧整组不可用时（-perf 下）逐项记 SKIP：-only 选中的项写给出的原因，其余写 not_selected */
static void
vkray_perf_skip_all(const char *reason)
{
   for (uint32_t i = 0; i < VKRAY_PERF_CASE_COUNT; i++) {
      char tn[64];
      snprintf(tn, sizeof(tn), "perf_%s", vkray_perf_cases[i].name);
      skip_line(tn, "%s", perf_case_selected(i) ? reason : "reason=not_selected");
   }
}

/* ------------------------------------------------------------------------------------------------------------------
 * 场景的搭建与整次运行
 * ------------------------------------------------------------------------------------------------------------------ */
/* 参照底层结构：M64 与 M256 各一份，实例数组引用它们。用 PREFER_FAST_TRACE 建（遍历用例的场景要求），
 * 建好之后整次 -perf 运行不再重建 */
static void
perf_reference_blas(VKRAY_AS *dst, VKRAY_BUF *vtx, VKRAY_BUF *idx, uint32_t leaves, uint32_t max_vertex)
{
   const VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom;
   VkAccelerationStructureBuildRangeInfoKHR range;
   perf_geom_mesh(&geom, vtx->addr, idx->addr, max_vertex);
   memset(&range, 0, sizeof(range));
   range.primitiveCount = leaves;
   VkAccelerationStructureBuildGeometryInfoKHR info;
   perf_build_info(&info, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geom, 1u, 0);
   VkAccelerationStructureBuildSizesInfoKHR sz;
   build_sizes(&info, &leaves, &sz);
   if (sz.accelerationStructureSize == 0)
      fail_other(EXIT_VK_ERROR, "the reference bottom level structure has 0 bytes");
   as_create(dst, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize,
             "perf reference BLAS");
   VKRAY_BUF scratch;
   buf_create(&scratch, sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "perf reference BLAS scratch");
   const VkDeviceAddress saddr = scratch_addr(&scratch, sz.buildScratchSize);
   g_step = "perf reference BLAS";
   begin_record();
   perf_record_build_plain(dst, &geom, 1u, &range, flags, saddr);
   if (perf_submit_only() != 0)
      fail_other(EXIT_TIMEOUT, perf.why);
   buf_destroy(&scratch);
}

/* 设备与队列族是否报时间戳：整组 SKIP 的地方。timestampValidBits 取自队列族属性，timestampPeriod 取
 * 自设备属性（两个都为非 0 才用 GPU 时间） */
static int
perf_check_timestamps(uint32_t qfam)
{
   uint32_t nq = 0;
   VkQueueFamilyProperties qf[16];
   memset(qf, 0, sizeof(qf));
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
   if (nq > 16u)
      nq = 16u;
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(g.pd, &props);
   perf.timestamp_period_ns = (double)props.limits.timestampPeriod;
   const uint32_t bits = qfam < 16u ? qf[qfam].timestampValidBits : 0u;
   perf.has_timestamps = bits > 0u && perf.timestamp_period_ns > 0.0;
   perf.timestamp_mask = bits >= 64u ? ~0ull : bits == 0u ? 0ull : (1ull << bits) - 1ull;
   return perf.has_timestamps;
}

/* 环境变量的原文：未设或空串写 unset（头部行，程序读自己的环境变量照写，证明步骤的 Env 生效） */
static const char *
perf_env_text(const char *name, char out[64])
{
   const char *v = getenv(name);
   if (v == NULL || v[0] == '\0') {
      snprintf(out, 64, "unset");
      return out;
   }
   snprintf(out, 64, "%s", v);
   return out;
}

/* 整次 -perf 运行：头部一行、整组 SKIP、场景的搭建、按 -only 逐项运行、拆除。qfam 是建 device 时用的
 * 队列族（时间戳的有效位数按它取） */
static void
vkray_perf_run(uint32_t qfam)
{
   perf.fence_ns = VKRAY_PERF_FENCE_NS;
   if (perf.reps < VKRAY_PERF_REPS_MIN || perf.reps > VKRAY_PERF_REPS_MAX)
      perf.reps = VKRAY_PERF_DEFAULT_REPS;

   /* 先取时间戳的两项属性，头部行才能写出真实的 timestamp_period_ns */
   perf_check_timestamps(qfam);
   char env_build[64], env_stack[64], env_swizzle[64], env_box16[64];
   printf("VKRAY-PERF device=\"%s\" timestamp_period_ns=%.4f RK_VK_RT_BUILD=%s RK_VK_RT_STACK=%s "
          "RK_VK_RT_SWIZZLE=%s RK_VK_RT_BOX16=%s\n",
          g.dev_name, perf.timestamp_period_ns, perf_env_text("RK_VK_RT_BUILD", env_build),
          perf_env_text("RK_VK_RT_STACK", env_stack), perf_env_text("RK_VK_RT_SWIZZLE", env_swizzle),
          perf_env_text("RK_VK_RT_BOX16", env_box16));
   fflush(stdout);

   if (!perf.has_timestamps) {
      printf("VKRAY skip group reason=no_timestamps: queue family %u timestampValidBits=0 or timestampPeriod=0\n",
             qfam);
      vkray_perf_skip_all("reason=no_timestamps");
      return;
   }

   VkQueryPoolCreateInfo qci;
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
   qci.queryCount = 2;
   VK_TRY(vkCreateQueryPool(g.dev, &qci, NULL, &perf.ts_pool));

   /* 场景：M64 与 M256 的网格、两份参照底层结构、两个顶层结构的实例数组 */
   g_step = "create perf scene";
   perf_mesh_create(&perf.mesh64_vtx, &perf.mesh64_idx, VKRAY_PERF_MESH_SMALL, 0.0f);
   perf_mesh_create(&perf.mesh256_vtx, &perf.mesh256_idx, VKRAY_PERF_MESH_BIG, 0.0f);
   perf_reference_blas(&perf.blas64, &perf.mesh64_vtx, &perf.mesh64_idx,
                       2u * VKRAY_PERF_MESH_SMALL * VKRAY_PERF_MESH_SMALL,
                       (VKRAY_PERF_MESH_SMALL + 1u) * (VKRAY_PERF_MESH_SMALL + 1u) - 1u);
   perf_reference_blas(&perf.blas256, &perf.mesh256_vtx, &perf.mesh256_idx,
                       2u * VKRAY_PERF_MESH_BIG * VKRAY_PERF_MESH_BIG,
                       (VKRAY_PERF_MESH_BIG + 1u) * (VKRAY_PERF_MESH_BIG + 1u) - 1u);
   {
      const VkBufferUsageFlags input = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                       VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
      buf_create(&perf.inst8,
                 (VkDeviceSize)VKRAY_PERF_TLAS_SMALL * VKRAY_PERF_TLAS_SMALL *
                    sizeof(VkAccelerationStructureInstanceKHR),
                 input, "perf T(8, M256) instances");
      buf_create(&perf.inst64,
                 (VkDeviceSize)VKRAY_PERF_TLAS_BIG * VKRAY_PERF_TLAS_BIG *
                    sizeof(VkAccelerationStructureInstanceKHR),
                 input, "perf T(64, M64) instances");
      perf_instances_fill(&perf.inst8, VKRAY_PERF_TLAS_SMALL, perf.blas256.addr);
      perf_instances_fill(&perf.inst64, VKRAY_PERF_TLAS_BIG, perf.blas64.addr);
   }

   /* 逐项运行：未选中的项写 SKIP reason=not_selected */
   for (uint32_t i = 0; i < VKRAY_PERF_CASE_COUNT; i++) {
      if (perf_case_selected(i))
         vkray_perf_cases[i].run();
      else {
         char tn[64];
         snprintf(tn, sizeof(tn), "perf_%s", vkray_perf_cases[i].name);
         skip_line(tn, "reason=not_selected");
      }
   }

   g_step = "destroy perf objects";
   perf_trace_destroy();
   buf_destroy(&perf.inst64);
   buf_destroy(&perf.inst8);
   as_destroy(&perf.blas256);
   as_destroy(&perf.blas64);
   buf_destroy(&perf.mesh256_idx);
   buf_destroy(&perf.mesh256_vtx);
   buf_destroy(&perf.mesh64_idx);
   buf_destroy(&perf.mesh64_vtx);
   vkDestroyQueryPool(g.dev, perf.ts_pool, NULL);
   perf.ts_pool = VK_NULL_HANDLE;
}

#endif /* VKRAY_PERF_H */
