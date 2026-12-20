/*
 * gpu-win/mesa/tests/common/rk_probe_json.h：探针结构化 JSON 末行（RESULT-JSON）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 * 与 probe_result.h 的 RESULT 行并存（双行兼容，不破坏既有 .psd1 判据）：
 *   RESULT pass=<N> fail=<M> skip=<K> exit=<E>
 *   RESULT-JSON {"probe":"<名>","schema":1,"pass":<N>,"fail":<M>,"skip":<K>,"exit":<E>,"metrics":{...}}
 *
 * 供 board-checks.ps1 的 Kind = 'json-result' 按强类型字段判定，避免手写正则误报。
 * 仅依赖标准库 <stdio.h> 与同目录 probe_result.h，可在 C 与 C++ 下直接包含（/W4 /WX 零告警）。
 */
#ifndef GPUWIN_RK_PROBE_JSON_H
#define GPUWIN_RK_PROBE_JSON_H

#include <stdio.h>
#include "probe_result.h"

static inline void rk_probe_fprint_json_str(FILE *fp, const char *s)
{
    const unsigned char *p = (const unsigned char *)(s ? s : "");
    fputc('"', fp);
    for (; *p; p++) {
        unsigned char c = *p;
        if (c == '"') {
            fputs("\\\"", fp);
        } else if (c == '\\') {
            fputs("\\\\", fp);
        } else if (c == '\b') {
            fputs("\\b", fp);
        } else if (c == '\f') {
            fputs("\\f", fp);
        } else if (c == '\n') {
            fputs("\\n", fp);
        } else if (c == '\r') {
            fputs("\\r", fp);
        } else if (c == '\t') {
            fputs("\\t", fp);
        } else if (c < 0x20u) {
            fprintf(fp, "\\u%04x", (unsigned)c);
        } else {
            fputc((int)c, fp);
        }
    }
    fputc('"', fp);
}

/* 打印一行 RESULT-JSON。metrics_json 为 NULL 或空串时输出 {}；非空时须为合法 JSON 对象文本（如 "{\"fps\":60}"）。 */
static inline void rk_probe_print_json(const char *probe, unsigned pass, unsigned fail,
                                       unsigned skip, int exit_code, const char *metrics_json)
{
    const char *m = (metrics_json && metrics_json[0] != '\0') ? metrics_json : "{}";
    fputs("RESULT-JSON {\"probe\":", stdout);
    rk_probe_fprint_json_str(stdout, probe);
    fprintf(stdout, ",\"schema\":1,\"pass\":%u,\"fail\":%u,\"skip\":%u,\"exit\":%d,\"metrics\":%s}\n",
            pass, fail, skip, exit_code, m);
    fflush(stdout);
}

/* 双行输出：先打旧版 RESULT 行，再打新版 RESULT-JSON 行，兼容新旧判据。 */
static inline void rk_probe_print_both(const char *probe, unsigned pass, unsigned fail,
                                       unsigned skip, int exit_code, const char *metrics_json)
{
    PROBE_PRINT_RESULT(pass, fail, skip, exit_code);
    rk_probe_print_json(probe, pass, fail, skip, exit_code, metrics_json);
}

#endif /* GPUWIN_RK_PROBE_JSON_H */
