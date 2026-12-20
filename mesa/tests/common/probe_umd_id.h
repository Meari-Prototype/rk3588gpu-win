/*
 * gpu-win/mesa/tests/common/probe_umd_id.h：D3D 与 Vulkan 探针自报实际载入的 UMD/ICD 路径与 SHA256。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途（普查快-5 / §1.3 快速通道读回）：
 *   开发板快速通道与叠加验证时，仅靠包版本号不足以证明进程实际载入了新 UMD 或 Vulkan ICD
 *   （例如 DriverVer 未高于实装、进程钉住旧 UMD、或 VK_DRIVER_FILES 未生效）。各主要 D3D / Vulkan
 *   探针在设备或实例建立后调用 probe_umd_report(kind)，枚举本进程已载入的模块，匹配本项目 UMD/ICD
 *   后读取磁盘文件计算 SHA-256，打印固定格式的自报行：
 *
 *     PROBE-UMD kind=<d3d|d3d12|vk|all> name=<文件名> sha256=<64位小写hex|unreadable> path=<完整UTF-8路径>
 *
 *   未载入任何本项目 UMD/ICD（例如电脑上跑在 NVIDIA/WARP 上）时打印一行：
 *
 *     PROBE-UMD kind=<kind> none
 *
 * 零额外 DLL 依赖：
 *   - 模块枚举经 kernel32.dll 的 K32EnumProcessModules（GetProcAddress 动态获取），不链 psapi.lib；
 *   - SHA-256 为自包含 FIPS 180-4 纯 C 实现，不链 bcrypt.lib；
 *   - 在 C / C++、ARM64 / x64 / x86、/W4 /WX 下零警告，通过 mesa/tests/build-tests.ps1 的系统 DLL 白名单核对。
 */
#ifndef GPUWIN_PROBE_UMD_ID_H
#define GPUWIN_PROBE_UMD_ID_H

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

/* ---- 自包含 FIPS 180-4 SHA-256（无外部库依赖） ---- */

typedef struct {
   uint32_t state[8];
   uint64_t bits;
   uint8_t buf[64];
   size_t buf_len;
} probe_sha256_ctx;

static inline uint32_t
probe_sha256_rotr(uint32_t x, unsigned n)
{
   return (x >> n) | (x << (32u - n));
}

static inline void
probe_sha256_transform(probe_sha256_ctx *ctx, const uint8_t block[64])
{
   static const uint32_t k[64] = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
      0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
      0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
      0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
      0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
      0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
   };
   uint32_t w[64];
   unsigned i;
   for (i = 0; i < 16u; ++i) {
      w[i] = ((uint32_t)block[i * 4u] << 24) | ((uint32_t)block[i * 4u + 1u] << 16) |
             ((uint32_t)block[i * 4u + 2u] << 8) | (uint32_t)block[i * 4u + 3u];
   }
   for (i = 16u; i < 64u; ++i) {
      uint32_t s0 = probe_sha256_rotr(w[i - 15u], 7u) ^ probe_sha256_rotr(w[i - 15u], 18u) ^ (w[i - 15u] >> 3);
      uint32_t s1 = probe_sha256_rotr(w[i - 2u], 17u) ^ probe_sha256_rotr(w[i - 2u], 19u) ^ (w[i - 2u] >> 10);
      w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
   }
   uint32_t a = ctx->state[0];
   uint32_t b = ctx->state[1];
   uint32_t c = ctx->state[2];
   uint32_t d = ctx->state[3];
   uint32_t e = ctx->state[4];
   uint32_t f = ctx->state[5];
   uint32_t g = ctx->state[6];
   uint32_t h = ctx->state[7];
   for (i = 0; i < 64u; ++i) {
      uint32_t S1 = probe_sha256_rotr(e, 6u) ^ probe_sha256_rotr(e, 11u) ^ probe_sha256_rotr(e, 25u);
      uint32_t ch = (e & f) ^ ((~e) & g);
      uint32_t temp1 = h + S1 + ch + k[i] + w[i];
      uint32_t S0 = probe_sha256_rotr(a, 2u) ^ probe_sha256_rotr(a, 13u) ^ probe_sha256_rotr(a, 22u);
      uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      uint32_t temp2 = S0 + maj;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
   }
   ctx->state[0] += a;
   ctx->state[1] += b;
   ctx->state[2] += c;
   ctx->state[3] += d;
   ctx->state[4] += e;
   ctx->state[5] += f;
   ctx->state[6] += g;
   ctx->state[7] += h;
}

static inline void
probe_sha256_init(probe_sha256_ctx *ctx)
{
   ctx->state[0] = 0x6a09e667u;
   ctx->state[1] = 0xbb67ae85u;
   ctx->state[2] = 0x3c6ef372u;
   ctx->state[3] = 0xa54ff53au;
   ctx->state[4] = 0x510e527fu;
   ctx->state[5] = 0x9b05688cu;
   ctx->state[6] = 0x1f83d9abu;
   ctx->state[7] = 0x5be0cd19u;
   ctx->bits = 0;
   ctx->buf_len = 0;
}

static inline void
probe_sha256_update(probe_sha256_ctx *ctx, const void *data, size_t len)
{
   const uint8_t *p = (const uint8_t *)data;
   ctx->bits += (uint64_t)len * 8u;
   if (ctx->buf_len > 0) {
      size_t take = 64u - ctx->buf_len;
      if (take > len) {
         take = len;
      }
      memcpy(ctx->buf + ctx->buf_len, p, take);
      ctx->buf_len += take;
      p += take;
      len -= take;
      if (ctx->buf_len == 64u) {
         probe_sha256_transform(ctx, ctx->buf);
         ctx->buf_len = 0;
      }
   }
   while (len >= 64u) {
      probe_sha256_transform(ctx, p);
      p += 64u;
      len -= 64u;
   }
   if (len > 0) {
      memcpy(ctx->buf, p, len);
      ctx->buf_len = len;
   }
}

static inline void
probe_sha256_final(probe_sha256_ctx *ctx, uint8_t digest[32])
{
   uint64_t bits = ctx->bits;
   unsigned i;
   ctx->buf[ctx->buf_len++] = 0x80u;
   if (ctx->buf_len > 56u) {
      while (ctx->buf_len < 64u) {
         ctx->buf[ctx->buf_len++] = 0;
      }
      probe_sha256_transform(ctx, ctx->buf);
      ctx->buf_len = 0;
   }
   while (ctx->buf_len < 56u) {
      ctx->buf[ctx->buf_len++] = 0;
   }
   for (i = 0; i < 8u; ++i) {
      ctx->buf[56u + i] = (uint8_t)(bits >> (56u - i * 8u));
   }
   probe_sha256_transform(ctx, ctx->buf);
   for (i = 0; i < 8u; ++i) {
      digest[i * 4u] = (uint8_t)(ctx->state[i] >> 24);
      digest[i * 4u + 1u] = (uint8_t)(ctx->state[i] >> 16);
      digest[i * 4u + 2u] = (uint8_t)(ctx->state[i] >> 8);
      digest[i * 4u + 3u] = (uint8_t)(ctx->state[i]);
   }
}

static inline void
probe_sha256_hex(const uint8_t digest[32], char hex_out[65])
{
   static const char hex[] = "0123456789abcdef";
   unsigned i;
   for (i = 0; i < 32u; ++i) {
      hex_out[i * 2u] = hex[(digest[i] >> 4) & 0x0fu];
      hex_out[i * 2u + 1u] = hex[digest[i] & 0x0fu];
   }
   hex_out[64] = '\0';
}

/* ---- 目标模块名匹配（不区分大小写，纯函数） ---- */

static inline int
probe_umd_istarts_with(const char *s, const char *prefix)
{
   while (*prefix) {
      if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
         return 0;
      }
      ++s;
      ++prefix;
   }
   return 1;
}

static inline int
probe_umd_iends_with(const char *s, const char *suffix)
{
   size_t sl = strlen(s);
   size_t su = strlen(suffix);
   if (sl < su) {
      return 0;
   }
   return probe_umd_istarts_with(s + (sl - su), suffix);
}

/* 判断 basename 是否为 kind 关心的本项目 UMD/ICD 文件名（kind: "d3d" / "d3d12" / "vk" / "all"）。 */
static inline int
probe_umd_is_target(const char *basename, const char *kind)
{
   int is_d3d;
   int is_d3d12;
   int is_vk;
   int is_other;
   if (!basename || !basename[0] || !probe_umd_iends_with(basename, ".dll")) {
      return 0;
   }
   is_d3d12 = probe_umd_istarts_with(basename, "rk3588gpu_umd12");
   is_d3d = probe_umd_istarts_with(basename, "rk3588gpu_umd");
   is_vk = probe_umd_istarts_with(basename, "vulkan_panfrost") ||
           probe_umd_istarts_with(basename, "libgallium_wgl");
   is_other = probe_umd_istarts_with(basename, "rusticlopencl") ||
              probe_umd_istarts_with(basename, "rk3588gpu_hmft_") ||
              probe_umd_istarts_with(basename, "rk3588gpu_mjpgdec");
   if (!kind || !kind[0] || strcmp(kind, "all") == 0) {
      return is_d3d || is_vk || is_other;
   }
   if (strcmp(kind, "d3d12") == 0) {
      return is_d3d12 || is_d3d;
   }
   if (strcmp(kind, "d3d") == 0 || strcmp(kind, "d3d11") == 0 || strcmp(kind, "d3d9") == 0) {
      return is_d3d;
   }
   if (strcmp(kind, "vk") == 0 || strcmp(kind, "gl") == 0) {
      return is_vk;
   }
   return is_d3d || is_vk || is_other;
}

#ifdef _WIN32

/* 计算任意本地文件的 SHA-256（流式分块读，支持只读共享已载入 DLL）。成功返回 1，失败返回 0。 */
static inline int
probe_umd_sha256_file_w(const wchar_t *path, char hex_out[65])
{
   HANDLE h;
   uint8_t buf[16384];
   DWORD nread = 0;
   probe_sha256_ctx ctx;
   uint8_t digest[32];

   hex_out[0] = '\0';
   if (!path || !path[0]) {
      return 0;
   }
   h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
   if (h == INVALID_HANDLE_VALUE) {
      return 0;
   }
   probe_sha256_init(&ctx);
   for (;;) {
      if (!ReadFile(h, buf, (DWORD)sizeof(buf), &nread, NULL)) {
         CloseHandle(h);
         return 0;
      }
      if (nread == 0) {
         break;
      }
      probe_sha256_update(&ctx, buf, (size_t)nread);
   }
   CloseHandle(h);
   probe_sha256_final(&ctx, digest);
   probe_sha256_hex(digest, hex_out);
   return 1;
}

/* 枚举当前进程已载入的模块，自报所有匹配 kind 的本项目 UMD/ICD 完整路径与 SHA256。 */
static inline int
probe_umd_report(const char *kind)
{
   typedef BOOL(WINAPI * pfn_enum_mods_t)(HANDLE, HMODULE *, DWORD, LPDWORD);
   HMODULE k32 = GetModuleHandleA("kernel32.dll");
   pfn_enum_mods_t enum_mods =
      (k32 != NULL) ? (pfn_enum_mods_t)(void *)GetProcAddress(k32, "K32EnumProcessModules") : NULL;
   HMODULE mods[1024];
   DWORD needed = 0;
   DWORD count = 0;
   DWORD i;
   int reported = 0;
   const char *klabel = (kind && kind[0]) ? kind : "all";

   if (enum_mods == NULL || !enum_mods(GetCurrentProcess(), mods, (DWORD)sizeof(mods), &needed)) {
      printf("PROBE-UMD kind=%s unavailable\n", klabel);
      fflush(stdout);
      return 0;
   }
   count = needed / (DWORD)sizeof(HMODULE);
   if (count > (DWORD)(sizeof(mods) / sizeof(mods[0]))) {
      count = (DWORD)(sizeof(mods) / sizeof(mods[0]));
   }
   for (i = 0; i < count; ++i) {
      wchar_t wpath[1024];
      char upath[2048];
      DWORD wlen = GetModuleFileNameW(mods[i], wpath, (DWORD)(sizeof(wpath) / sizeof(wpath[0])));
      const char *slash;
      const char *base;
      char hex[65];

      if (wlen == 0 || wlen >= (DWORD)(sizeof(wpath) / sizeof(wpath[0]))) {
         continue;
      }
      wpath[wlen] = L'\0';
      if (WideCharToMultiByte(CP_UTF8, 0, wpath, -1, upath, (int)sizeof(upath), NULL, NULL) <= 0) {
         continue;
      }
      slash = strrchr(upath, '\\');
      base = slash ? (slash + 1) : upath;
      if (!probe_umd_is_target(base, klabel)) {
         continue;
      }
      if (!probe_umd_sha256_file_w(wpath, hex)) {
         snprintf(hex, sizeof(hex), "unreadable");
      }
      printf("PROBE-UMD kind=%s name=%s sha256=%s path=%s\n", klabel, base, hex, upath);
      ++reported;
   }
   if (reported == 0) {
      printf("PROBE-UMD kind=%s none\n", klabel);
   }
   fflush(stdout);
   return reported;
}

#endif /* _WIN32 */

#endif /* GPUWIN_PROBE_UMD_ID_H */
