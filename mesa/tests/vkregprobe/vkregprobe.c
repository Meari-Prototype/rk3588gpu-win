// 按 Vulkan 加载器 1.3.277 读适配器驱动清单的顺序查询注册值，逐次打印回执并限制重试次数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 一轮与加载器的 windows_read_manifest_from_d3d_adapters 相同（取自来宾 vulkan-1.dll 1.3.277.0 的反汇编）：
//   1. D3DKMTEnumAdapters2 两次：先取个数，再取适配器表。适配器句柄不关，加载器也不关。
//   2. 每个适配器在栈上建查询：ADAPTERKEY、TranslatePath、REG_MULTI_SZ、值名。NTSTATUS 非零时改 REG_SZ
//      再查一次；仍非零、或状态不是 BUFFER_OVERFLOW 时跳到下一个适配器。
//   3. 溢出时按栈上第一次回的大小加结构长度 realloc 堆缓冲区。这块缓冲区一轮里各适配器共用，只在第一次
//      分配时拷入栈上的请求头；后面的适配器沿用上一个适配器留下的请求头与输出区内容。
//   4. 在堆缓冲区上反复查，直到状态不是 BUFFER_OVERFLOW。NTSTATUS 非零、或最后的状态不是 SUCCESS 时，
//      加载器退出整个函数，这一轮也就结束。
// 探针只多加两个上限：每个适配器最多查 12 次，输出区最多 1 MiB。
//
// 参数：
//   -loop N      同一进程里做 N 轮（1 到 1000，缺省 1）。首轮打全部行，之后只打与首轮不同的适配器。
//   -fill XX     每次在堆缓冲区上查之前，把输出区填成十六进制字节 XX。不给时与加载器一样保留旧内容。
//   -value NAME  查别的注册值，缺省 VulkanDriverName。
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MAX_CALLS_PER_ADAPTER 12u
#define MAX_OUTPUT_BYTES (1024u * 1024u)
#define MAX_LOOPS 1000ul
#define TAIL_BYTES 16u
#define RAW_LINE 512
#define OUTPUT_OFFSET offsetof(D3DDDI_QUERYREGISTRY_INFO, OutputString)

typedef NTSTATUS(APIENTRY *enum_adapters_fn)(D3DKMT_ENUMADAPTERS2 *parameters);
typedef NTSTATUS(APIENTRY *query_adapter_fn)(const D3DKMT_QUERYADAPTERINFO *parameters);

struct options {
    unsigned long loops;
    int fill;                 // -1：不填
    const wchar_t *value;
};

struct totals {
    unsigned long queries;
    unsigned long manifests;
    unsigned long limited;
    unsigned long stops;
    unsigned long aborts;
};

// 一次查询的回执：NTSTATUS、注册表状态与 OutputValueSize。
struct reply {
    NTSTATUS nt;
    ULONG status;
    ULONG size;
};

// 一个适配器在一轮里的结果。首轮作基准，之后每轮逐项与它比较。
struct adapter_run {
    ULONG value_type;         // 栈上查询最后用的类型（REG_MULTI_SZ 失败后是 REG_SZ）
    struct reply first;       // 栈上的查询（退 REG_SZ 时是第二次）
    struct reply second;      // 堆缓冲区上的第一次查询，加载器按 first.size 给它分配
    int has_second;
    unsigned long calls;
    const char *outcome;      // ok、skip、limit、size_limit、abort、oom
    unsigned long strings;    // 最后一次回执里 REG_MULTI_SZ 的字符串个数
    char raw[RAW_LINE];       // 最后一次堆缓冲区回执的 RAW 行
};

static const char *status_name(ULONG status) {
    switch (status) {
    case D3DDDI_QUERYREGISTRY_STATUS_SUCCESS: return "SUCCESS";
    case D3DDDI_QUERYREGISTRY_STATUS_BUFFER_OVERFLOW: return "BUFFER_OVERFLOW";
    case D3DDDI_QUERYREGISTRY_STATUS_FAIL: return "FAIL";
    default: return "UNKNOWN";
    }
}

static const char *value_type_name(ULONG type) {
    switch (type) {
    case REG_SZ: return "REG_SZ";
    case REG_MULTI_SZ: return "REG_MULTI_SZ";
    default: return "OTHER";
    }
}

// 输出区里 REG_MULTI_SZ 的字符串个数：只数 end 字节以内、空串之前的。
static unsigned long count_strings(const BYTE *area, size_t end) {
    const wchar_t *text = (const wchar_t *)area;
    size_t chars = end / sizeof(wchar_t);
    size_t i = 0;
    unsigned long count = 0;
    while (i < chars && text[i] != 0) {
        count++;
        while (i < chars && text[i] != 0)
            i++;
        i++;
    }
    return count;
}

static void hex_bytes(char *out, size_t out_size, const BYTE *bytes, size_t count) {
    size_t i;
    out[0] = '\0';
    for (i = 0; i < count && (i * 2 + 2) < out_size; i++)
        sprintf_s(out + i * 2, out_size - i * 2, "%02x", bytes[i]);
}

// RAW 行：回执里值的原始字节数、末尾 16 个字节、紧跟其后的至多 16 个字节（输出区以内）。
// tail_text 把末尾 16 个字节按 UTF-16 字符写出：NUL 写 '|'，不可打印的写 '.'。
// 有了 after 一段，能分清多出的字符在 OutputValueSize 以内（系统给的），还是在它之外（缓冲区旧内容）。
static void format_raw(char *line, size_t line_size, unsigned long iter, unsigned long index,
                       unsigned long call, const D3DDDI_QUERYREGISTRY_INFO *info, size_t area_size) {
    const BYTE *area = (const BYTE *)info + OUTPUT_OFFSET;
    size_t end = info->OutputValueSize < area_size ? info->OutputValueSize : area_size;
    size_t tail_start = end > TAIL_BYTES ? end - TAIL_BYTES : 0;
    size_t after_end = end + TAIL_BYTES < area_size ? end + TAIL_BYTES : area_size;
    char tail[TAIL_BYTES * 2 + 1];
    char after[TAIL_BYTES * 2 + 1];
    char text[TAIL_BYTES / 2 + 1];
    size_t i;
    size_t n = 0;

    hex_bytes(tail, sizeof(tail), area + tail_start, end - tail_start);
    hex_bytes(after, sizeof(after), area + end, after_end - end);
    for (i = tail_start & ~(size_t)1; i + 1 < end && n + 1 < sizeof(text); i += 2) {
        wchar_t ch = (wchar_t)(area[i] | (area[i + 1] << 8));
        text[n++] = ch == 0 ? '|' : (ch >= 0x20 && ch < 0x7f ? (char)ch : '.');
    }
    text[n] = '\0';
    sprintf_s(line, line_size,
              "RAW iter=%lu adapter=%lu call=%lu status=%s(%lu) output_size=%lu area=%zu strings=%lu "
              "tail=%s tail_text=\"%s\" after=%s",
              iter, index, call, status_name(info->Status), info->Status, info->OutputValueSize,
              area_size, count_strings(area, end), tail[0] ? tail : "-", text, after[0] ? after : "-");
}

static void print_manifests(unsigned long index, const D3DDDI_QUERYREGISTRY_INFO *info,
                            ULONG capacity, struct totals *totals) {
    const wchar_t *text = info->OutputString;
    size_t remaining = info->OutputValueSize;
    unsigned long string_index = 0;

    if (remaining > capacity) {
        printf("MANIFEST_BOUNDS adapter=%lu output_size=%lu capacity=%lu action=clamp\n",
               index, info->OutputValueSize, capacity);
        remaining = capacity;
    }
    remaining /= sizeof(wchar_t);
    while (remaining && *text) {
        size_t length = wcsnlen(text, remaining);
        printf("MANIFEST adapter=%lu index=%lu length=%zu text=\"%.*ls\"%s\n",
               index, string_index, length, (int)length, text,
               length == remaining ? " truncated=1" : "");
        totals->manifests++;
        string_index++;
        if (length == remaining || info->ValueType == REG_SZ)
            break;
        text += length + 1;
        remaining -= length + 1;
    }
}

// 一轮里共用的状态：堆缓冲区与它的大小，与加载器的 full_info / full_info_size 相同。
struct scan_buffer {
    D3DDDI_QUERYREGISTRY_INFO *info;
    size_t size;
};

static NTSTATUS query_once(query_adapter_fn query, D3DKMT_HANDLE adapter, void *data, size_t size,
                           struct totals *totals) {
    D3DKMT_QUERYADAPTERINFO parameters;
    memset(&parameters, 0, sizeof(parameters));
    parameters.hAdapter = adapter;
    parameters.Type = KMTQAITYPE_QUERYREGISTRY;
    parameters.pPrivateDriverData = data;
    parameters.PrivateDriverDataSize = (UINT)size;
    totals->queries++;
    return query(&parameters);
}

static void print_query(int verbose, unsigned long index, unsigned long call,
                        const D3DDDI_QUERYREGISTRY_INFO *info, ULONG capacity, size_t size, NTSTATUS nt) {
    if (!verbose)
        return;
    printf("QUERY adapter=%lu call=%lu kmt=QUERYREGISTRY(%u) registry=ADAPTERKEY(%u) "
           "value=%ls value_type=%s(%lu) flags=0x%lx capacity=%lu private_size=%zu "
           "nt=0x%08lX status=%s(%lu) output_size=%lu\n",
           index, call, (unsigned)KMTQAITYPE_QUERYREGISTRY, (unsigned)info->QueryType, info->ValueName,
           value_type_name(info->ValueType), info->ValueType, info->QueryFlags.Value, capacity, size,
           (unsigned long)nt, status_name(info->Status), info->Status, info->OutputValueSize);
}

// 一个适配器。返回 0 继续下一个适配器，1 表示加载器会在这里结束整轮，-1 表示内存不够。
static int query_adapter(query_adapter_fn query, D3DKMT_HANDLE adapter, unsigned long iter,
                         unsigned long index, const struct options *options, struct scan_buffer *buffer,
                         struct adapter_run *run, struct totals *totals, int verbose) {
    D3DDDI_QUERYREGISTRY_INFO initial;
    NTSTATUS nt;
    unsigned long call = 1;

    memset(run, 0, sizeof(*run));
    run->outcome = "skip";
    memset(&initial, 0, sizeof(initial));
    initial.QueryType = D3DDDI_QUERYREGISTRY_ADAPTERKEY;
    initial.QueryFlags.TranslatePath = 1;
    initial.ValueType = REG_MULTI_SZ;
    wcscpy_s(initial.ValueName, MAX_PATH, options->value);

    nt = query_once(query, adapter, &initial, sizeof(initial), totals);
    print_query(verbose, index, call, &initial, 0, sizeof(initial), nt);
    if (nt != 0) {
        // 类型不符时 NTSTATUS 非零，加载器改 REG_SZ 再查一次。
        initial.ValueType = REG_SZ;
        call++;
        nt = query_once(query, adapter, &initial, sizeof(initial), totals);
        print_query(verbose, index, call, &initial, 0, sizeof(initial), nt);
    }
    run->value_type = initial.ValueType;
    run->first.nt = nt;
    run->first.status = initial.Status;
    run->first.size = initial.OutputValueSize;
    run->calls = call;
    if (nt != 0 || initial.Status != D3DDDI_QUERYREGISTRY_STATUS_BUFFER_OVERFLOW) {
        if (verbose) {
            if (nt != 0)
                printf("QUERY_STOP adapter=%lu reason=nt status=0x%08lX\n", index, (unsigned long)nt);
            else
                printf("QUERY_STOP adapter=%lu reason=first_status status=%s(%lu)\n",
                       index, status_name(initial.Status), initial.Status);
        }
        totals->stops++;
        return 0;
    }

    for (;;) {
        // 加载器每次都按栈上第一次回的大小分配，堆上本次回的大小不参与。
        ULONG capacity = initial.OutputValueSize;
        size_t size = sizeof(D3DDDI_QUERYREGISTRY_INFO) + capacity;
        D3DDDI_QUERYREGISTRY_INFO *info;
        int needs_copy = buffer->info == NULL;

        if (call >= MAX_CALLS_PER_ADAPTER) {
            run->outcome = "limit";
            totals->limited++;
            if (verbose)
                printf("QUERY_LIMIT adapter=%lu calls=%lu reason=buffer_overflow initial_output_size=%lu "
                       "current_output_size=%lu\n", index, call, capacity, buffer->info->OutputValueSize);
            return 0;
        }
        if (capacity > MAX_OUTPUT_BYTES) {
            run->outcome = "size_limit";
            totals->stops++;
            if (verbose)
                printf("SIZE_LIMIT adapter=%lu initial_output_size=%lu max=%u\n", index, capacity, MAX_OUTPUT_BYTES);
            return 0;
        }
        info = (D3DDDI_QUERYREGISTRY_INFO *)realloc(buffer->info, size);
        if (info == NULL) {
            run->outcome = "oom";
            printf("OOM iter=%lu adapter=%lu bytes=%zu\n", iter, index, size);
            return -1;
        }
        buffer->info = info;
        buffer->size = size;
        if (needs_copy)
            memcpy(info, &initial, sizeof(initial));
        if (options->fill >= 0)
            memset((BYTE *)info + OUTPUT_OFFSET, options->fill, size - OUTPUT_OFFSET);

        call++;
        nt = query_once(query, adapter, info, size, totals);
        print_query(verbose, index, call, info, capacity, size, nt);
        run->calls = call;
        if (!run->has_second) {
            run->has_second = 1;
            run->second.nt = nt;
            run->second.status = info->Status;
            run->second.size = info->OutputValueSize;
        }
        if (nt == 0) {
            size_t area = size - OUTPUT_OFFSET;
            size_t end = info->OutputValueSize < area ? info->OutputValueSize : area;
            run->strings = count_strings((const BYTE *)info + OUTPUT_OFFSET, end);
            format_raw(run->raw, sizeof(run->raw), iter, index, call, info, area);
            if (verbose)
                printf("%s\n", run->raw);
        }
        if (nt != 0) {
            run->outcome = "abort";
            totals->aborts++;
            if (verbose)
                printf("QUERY_ABORT adapter=%lu reason=retry_nt status=0x%08lX\n", index, (unsigned long)nt);
            return 1;
        }
        if (info->Status == D3DDDI_QUERYREGISTRY_STATUS_BUFFER_OVERFLOW)
            continue;
        if (info->Status != D3DDDI_QUERYREGISTRY_STATUS_SUCCESS) {
            run->outcome = "abort";
            totals->aborts++;
            if (verbose)
                printf("QUERY_ABORT adapter=%lu reason=retry_status status=%s(%lu)\n",
                       index, status_name(info->Status), info->Status);
            return 1;
        }
        run->outcome = "ok";
        if (verbose)
            print_manifests(index, info, capacity, totals);
        return 0;
    }
}

static int same_run(const struct adapter_run *a, const struct adapter_run *b) {
    return a->value_type == b->value_type && a->first.nt == b->first.nt &&
           a->first.status == b->first.status && a->first.size == b->first.size &&
           a->has_second == b->has_second && a->second.nt == b->second.nt &&
           a->second.status == b->second.status && a->second.size == b->second.size &&
           a->calls == b->calls && a->strings == b->strings && strcmp(a->outcome, b->outcome) == 0;
}

static void format_reply(char *out, size_t size, const struct reply *r, int present) {
    if (!present) {
        sprintf_s(out, size, "-");
        return;
    }
    sprintf_s(out, size, "%lu/%s/0x%08lX", r->size, status_name(r->status), (unsigned long)r->nt);
}

static void print_diff(unsigned long iter, unsigned long index, const struct adapter_run *run,
                       const struct adapter_run *base) {
    char first[64], second[64], base_first[64], base_second[64];
    format_reply(first, sizeof(first), &run->first, 1);
    format_reply(second, sizeof(second), &run->second, run->has_second);
    format_reply(base_first, sizeof(base_first), &base->first, 1);
    format_reply(base_second, sizeof(base_second), &base->second, base->has_second);
    printf("LOOP_DIFF iter=%lu adapter=%lu first=%s second=%s calls=%lu outcome=%s strings=%lu "
           "base_first=%s base_second=%s base_calls=%lu base_outcome=%s base_strings=%lu\n",
           iter, index, first, second, run->calls, run->outcome, run->strings,
           base_first, base_second, base->calls, base->outcome, base->strings);
    if (run->raw[0])
        printf("%s\n", run->raw);
}

// 一轮。返回 0 正常，1 表示枚举失败或加载器会提前结束这一轮，-1 表示内存不够。
static int scan_once(enum_adapters_fn enum_adapters, query_adapter_fn query, const struct options *options,
                     unsigned long iter, struct adapter_run **runs_out, ULONG *count_out,
                     struct totals *totals) {
    D3DKMT_ENUMADAPTERS2 enumeration;
    D3DKMT_ADAPTERINFO *adapters = NULL;
    struct adapter_run *runs = NULL;
    struct scan_buffer buffer = {NULL, 0};
    int verbose = iter == 1;
    int rc = 0;
    ULONG count;
    ULONG index;
    NTSTATUS nt;

    *runs_out = NULL;
    *count_out = 0;
    memset(&enumeration, 0, sizeof(enumeration));
    nt = enum_adapters(&enumeration);
    if (verbose || nt != 0)
        printf("ENUM iter=%lu call=1 nt=0x%08lX adapters=%lu\n", iter, (unsigned long)nt, enumeration.NumAdapters);
    if (nt != 0)
        return 1;
    count = enumeration.NumAdapters;
    if (count == 0)
        return 0;
    adapters = (D3DKMT_ADAPTERINFO *)calloc(count, sizeof(*adapters));
    runs = (struct adapter_run *)calloc(count, sizeof(*runs));
    if (adapters == NULL || runs == NULL) {
        printf("OOM iter=%lu enum adapters=%lu\n", iter, count);
        free(adapters);
        free(runs);
        return -1;
    }
    enumeration.pAdapters = adapters;
    nt = enum_adapters(&enumeration);
    if (verbose || nt != 0)
        printf("ENUM iter=%lu call=2 nt=0x%08lX adapters=%lu\n", iter, (unsigned long)nt, enumeration.NumAdapters);
    if (nt != 0) {
        free(adapters);
        free(runs);
        return 1;
    }
    if (enumeration.NumAdapters < count)
        count = enumeration.NumAdapters;
    for (index = 0; index < count; index++) {
        if (verbose)
            printf("ADAPTER index=%lu handle=0x%08lX luid=%08lX:%08lX sources=%lu\n",
                   index, (unsigned long)adapters[index].hAdapter,
                   (unsigned long)adapters[index].AdapterLuid.HighPart,
                   (unsigned long)adapters[index].AdapterLuid.LowPart, adapters[index].NumOfSources);
        rc = query_adapter(query, adapters[index].hAdapter, iter, index, options, &buffer,
                           &runs[index], totals, verbose);
        if (rc != 0) {
            // 后面的适配器加载器这一轮不再查：标成 skip 留给比较。
            ULONG rest;
            for (rest = index + 1; rest < count; rest++)
                runs[rest].outcome = "not_reached";
            break;
        }
    }
    free(buffer.info);
    free(adapters);
    *runs_out = runs;
    *count_out = count;
    return rc;
}

static void usage(const wchar_t *arg, const char *reason) {
    puts("USAGE vkregprobe [-loop N] [-fill XX] [-value NAME]");
    printf("RESULT usage=%s arg=\"%ls\" exit=2\n", reason, arg ? arg : L"");
}

static int parse_options(int argc, wchar_t **argv, struct options *options) {
    int i;
    options->loops = 1;
    options->fill = -1;
    options->value = L"VulkanDriverName";
    for (i = 1; i < argc; i++) {
        wchar_t *end = NULL;
        if (wcscmp(argv[i], L"-loop") == 0 && i + 1 < argc) {
            unsigned long n = wcstoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != 0 || n < 1 || n > MAX_LOOPS) {
                usage(argv[i], "loop_out_of_range");
                return 0;
            }
            options->loops = n;
        } else if (wcscmp(argv[i], L"-fill") == 0 && i + 1 < argc) {
            unsigned long n = wcstoul(argv[++i], &end, 16);
            if (end == argv[i] || *end != 0 || n > 0xff || wcslen(argv[i]) > 2) {
                usage(argv[i], "fill_not_a_hex_byte");
                return 0;
            }
            options->fill = (int)n;
        } else if (wcscmp(argv[i], L"-value") == 0 && i + 1 < argc) {
            size_t n = wcslen(argv[++i]);
            if (n == 0 || n >= MAX_PATH) {
                usage(argv[i], "value_length");
                return 0;
            }
            options->value = argv[i];
        } else {
            usage(argv[i], "unknown_or_missing_argument");
            return 0;
        }
    }
    return 1;
}

int wmain(int argc, wchar_t **argv) {
    HMODULE gdi32;
    enum_adapters_fn enum_adapters;
    query_adapter_fn query;
    struct options options;
    struct totals totals = {0, 0, 0, 0, 0};
    struct adapter_run *base = NULL;
    ULONG base_count = 0;
    ULONG last_count = 0;
    unsigned long iter;
    unsigned long diffs = 0, diff_iters = 0, second_overflow = 0, failed_iters = 0;
    int exit_code = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
#if defined(_M_X64)
    puts("ARCH x64");
#elif defined(_M_ARM64)
    puts("ARCH arm64");
#else
    puts("ARCH unknown");
#endif
    if (!parse_options(argc, argv, &options))
        return 2;
    printf("LIMIT calls_per_adapter=%u output_bytes=%u query_info_size=%zu output_offset=%zu\n",
           MAX_CALLS_PER_ADAPTER, MAX_OUTPUT_BYTES, sizeof(D3DDDI_QUERYREGISTRY_INFO), (size_t)OUTPUT_OFFSET);
    if (options.fill >= 0)
        printf("MODE loops=%lu fill=0x%02x value=%ls\n", options.loops, options.fill, options.value);
    else
        printf("MODE loops=%lu fill=none value=%ls\n", options.loops, options.value);
    gdi32 = GetModuleHandleW(L"gdi32.dll");
    if (gdi32 == NULL)
        gdi32 = LoadLibraryW(L"gdi32.dll");
    if (gdi32 == NULL) {
        printf("RESULT api=gdi32 error=%lu exit=1\n", GetLastError());
        return 1;
    }
    enum_adapters = (enum_adapters_fn)GetProcAddress(gdi32, "D3DKMTEnumAdapters2");
    query = (query_adapter_fn)GetProcAddress(gdi32, "D3DKMTQueryAdapterInfo");
    if (enum_adapters == NULL || query == NULL) {
        puts("RESULT api=D3DKMT resolve=failed exit=1");
        return 1;
    }

    for (iter = 1; iter <= options.loops; iter++) {
        struct adapter_run *runs = NULL;
        ULONG count = 0;
        ULONG index;
        int changed = 0;
        int rc = scan_once(enum_adapters, query, &options, iter, &runs, &count, &totals);
        if (rc < 0) {
            free(runs);
            exit_code = 1;
            break;
        }
        if (rc > 0) {
            failed_iters++;
            exit_code = 1;
        }
        last_count = count;
        for (index = 0; index < count; index++) {
            if (runs[index].has_second && runs[index].second.status == D3DDDI_QUERYREGISTRY_STATUS_BUFFER_OVERFLOW)
                second_overflow++;
        }
        if (iter == 1) {
            base = runs;
            base_count = count;
            continue;
        }
        if (count != base_count) {
            printf("LOOP_DIFF iter=%lu adapters=%lu base_adapters=%lu\n", iter, count, base_count);
            changed = 1;
            diffs++;
        }
        for (index = 0; index < count && index < base_count; index++) {
            if (same_run(&runs[index], &base[index]))
                continue;
            print_diff(iter, index, &runs[index], &base[index]);
            changed = 1;
            diffs++;
        }
        if (changed)
            diff_iters++;
        free(runs);
    }
    free(base);
    if (options.loops > 1)
        printf("LOOP_RESULT iterations=%lu adapters=%lu diff_iterations=%lu diffs=%lu second_overflow=%lu "
               "limited=%lu aborts=%lu failed_iterations=%lu\n",
               options.loops, last_count, diff_iters, diffs, second_overflow, totals.limited, totals.aborts,
               failed_iters);
    printf("RESULT adapters=%lu queries=%lu manifests=%lu limited=%lu stops=%lu exit=%d\n",
           last_count, totals.queries, totals.manifests, totals.limited, totals.stops + totals.aborts, exit_code);
    return exit_code;
}
