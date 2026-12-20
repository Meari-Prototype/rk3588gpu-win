/*
 * cmat_recipe.h：协作矩阵探针（vkcompute -cmat 与 panvk 的 panvk_cmat_lower 主机单测）
 * 共用的输入配方与期望编码。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 一份源、两处编译：正本是 mesa/tests/vkcompute/cmat_recipe.h，mesa 源码树里的
 * src/panfrost/vulkan/tests/cmat_recipe.h 是逐字节相同的副本（编 vkcompute 时由
 * mesa/tests/build-tests.ps1 比对两份，不一致就停）。改这里之后照抄过去。
 *
 * 为什么只有一份：期望值要按精确整数和取 fp16 位模式，编码两边各写一套就会分叉——
 * 探针原先用一张 9 个表项的整数表（只覆盖 |v| ≤ 8），f16 累加矩阵的和最大 516，
 * 按和取表越界读到的 0x0000 成了期望值，于是主机单测通过、板上四行 FAIL
 * （C[0][0] 给 18.0 与 72.0 而期望 0）。现在填充与期望出自同一处，单测再用
 * _mesa_float_to_half 交叉核对这里的编码。
 *
 * 头里没有 mesa 与 Vulkan 的依赖：vkcompute 是只链系统 DLL 的离屏探针，单测在
 * mesa 树里编，两边都要能直接包含。
 */
#pragma once

#include <stdint.h>

/* 类型组：F32、F16、S8、U8 与 vkcompute 的 enum cmat_kind、单测的 enum probe_kind 同序，
 * 第五组是 f16 的 A、B 与 f16 的累加矩阵（ncnn 的 *_cm.comp 一族的取法）。 */
enum cmat_recipe_kind {
   CMAT_RECIPE_F32,
   CMAT_RECIPE_F16,
   CMAT_RECIPE_S8,
   CMAT_RECIPE_U8,
   CMAT_RECIPE_F16ACC,
   CMAT_RECIPE_KIND_COUNT,
};

/* 配方：A 的 (r, c)（M×K，c 沿 K）、B 的 (k, c)（K×N）、C 的 (r, c)（M×N）。
 * f32 与 f16 的 A、B 取 [-8, 8]、C 取 [-64, 64]；s8 取全范围、u8 取 [0, 255]，
 * 整数类型的 C 为 0；乘积与和在 f32 与 32 位整数里精确。
 * f16 累加矩阵一档取 [-4, 4]：累加矩阵本身是 fp16，K 片每一步的部分和都要是 fp16
 * 里精确的整数（最大 4 + 32 × 4 × 4 = 516 ≤ 2048），这样"每片 K 收敛一次"与
 * "整条和收敛一次"结果相同，主机可以按精确整数和算期望。 */
static inline int
cmat_recipe_a(int kind, unsigned r, unsigned c)
{
   switch (kind) {
   case CMAT_RECIPE_S8: return (int)((r * 31u + c * 17u) & 0xffu) - 128;
   case CMAT_RECIPE_U8: return (int)((r * 31u + c * 17u) & 0xffu);
   case CMAT_RECIPE_F16ACC: return (int)((r * 5u + c * 3u) % 9u) - 4;
   default: return (int)((r * 5u + c * 3u) % 17u) - 8;
   }
}

static inline int
cmat_recipe_b(int kind, unsigned k, unsigned c)
{
   switch (kind) {
   case CMAT_RECIPE_S8: return (int)((k * 13u + c * 29u) & 0xffu) - 128;
   case CMAT_RECIPE_U8: return (int)((k * 13u + c * 29u) & 0xffu);
   case CMAT_RECIPE_F16ACC: return (int)((k * 7u + c * 2u) % 9u) - 4;
   default: return (int)((k * 7u + c * 2u) % 17u) - 8;
   }
}

static inline int
cmat_recipe_c(int kind, unsigned r, unsigned c)
{
   switch (kind) {
   case CMAT_RECIPE_S8:
   case CMAT_RECIPE_U8: return 0;
   case CMAT_RECIPE_F16ACC: return (int)((r * 3u + c * 5u) % 9u) - 4;
   default: return (int)((r * 3u + c * 5u) % 129u) - 64;
   }
}

/* fp16 里能精确表示的整数上界取 2048 = 2^11：到 2^11 为止都不丢位；再往上的 2^12
 * 也精确，但 2049 起就有奇数丢位，故以 2048 作界。 */
#define CMAT_RECIPE_F16_EXACT_MAX 2048

/* 这个整数在 fp16 里是否精确（期望值能不能按 cmat_recipe_f16_bits 编码）。 */
static inline int
cmat_recipe_f16_exact(int v)
{
   return v >= -CMAT_RECIPE_F16_EXACT_MAX && v <= CMAT_RECIPE_F16_EXACT_MAX;
}

/* 整数 → binary16 的位模式（IEEE 754-2008 binary16，与 _mesa_float_to_half 同值）。
 * 只对 |v| ≤ CMAT_RECIPE_F16_EXACT_MAX 的整数精确：这个范围里有效位 ≤ 12 位，
 * 移进 10 位尾数不发生舍入，所以这里不做舍入；越界返回 ±inf，让误用当场 FAIL，
 * 而不是给出一个看着像数的位模式。 */
static inline uint16_t
cmat_recipe_f16_bits(int v)
{
   const unsigned neg = v < 0;
   const unsigned mag = (unsigned)(neg ? -v : v);

   if (mag == 0)
      return 0x0000u;
   if (mag > (unsigned)CMAT_RECIPE_F16_EXACT_MAX)
      return (uint16_t)((neg ? 0x8000u : 0u) | 0x7c00u);

   /* 指数：mag 的最高位位置；mag 的 bit e 是隐式 1，移进 10 位尾数之后落在 bit 10，
    * 由下面的掩码去掉，剩下的就是小数部分。 */
   unsigned e = 0;
   while ((mag >> (e + 1)) != 0)
      e++;

   const unsigned frac = e <= 10 ? (mag << (10 - e)) & 0x3ffu : 0u;

   return (uint16_t)((neg ? 0x8000u : 0u) | ((e + 15u) << 10) | frac);
}
