/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_bind.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -bind 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译：用那里的判定与输出
 * （d12p_test）、进程用量（d12p_proc_usage）、缓冲的建法（d12p_buffer_create）、每台
 * 设备查一次的能力（D12P_CTX 里的 D12P_DEVCAPS、d12p_caps_core_only）与子测试的公共
 * 运行器（d12p_run_group：每个适配器建一次 1_0_CORE 设备、依次运行下面的子测试表、
 * 设备被移除后换新设备）。
 *
 * 子测试：
 *   bind_heaps    四类各建 CPU 侧堆 1 个与 4096 个；着色器可见的 CBV/SRV/UAV 堆建
 *                 1 个与层级 1 上限（1,000,000）个，采样器堆建 1 个与上限 2048 个，
 *                 这些须为 S_OK。视图堆上限加 1、采样器堆上限加 1、着色器可见的
 *                 RTV 与 DSV 只打印 hr，不判定。适配器最高只到核心级时（每台设备查
 *                 一次 D3D12_FEATURE_FEATURE_LEVELS），采样器、RTV 与 DSV 堆照常
 *                 调用并打印 hr，但不判定：核心级没有采样器与图形管线，运行时在
 *                 调用驱动之前拒绝这三类堆。每行末尾写 judged=<0|1>，不判定时再写
 *                 reason=<core_level|print_only>；
 *   bind_handles  四类的 GetDescriptorHandleIncrementSize 都大于 0。两块着色器可见
 *                 视图堆的 CPU 起点与 GPU 起点都非 0，两段 GPU 句柄区间不重叠。
 *                 一块 CPU 侧视图堆的 CPU 起点非 0；
 *   bind_loop     建拆 1,000,000 个的着色器可见视图堆 20 次、4096 个的 CPU 侧堆
 *                 200 次，前后打印句柄数与私有字节数。只打印，不判定；
 *   bind_views    建 65536 字节的上传堆缓冲与默认堆缓冲，在 16 个描述符的 CPU 侧
 *                 CBV/SRV/UAV 堆上写 11 个缓冲视图。写完后设备未被移除才通过。每个
 *                 视图的明细行末尾写建完这个视图时的设备状态（removed=）。适配器
 *                 最高只到核心级时，运行时拒绝类型化缓冲视图（非原始、步长为 0 的
 *                 缓冲 SRV 与 UAV，资源为空时同样拒绝）并移除设备：两个类型化视图
 *                 不建，槽位行末尾写 judged=0 reason=core_level；两个空视图的描述
 *                 改按结构化缓冲（步长 4）填写，照常建；
 *   bind_copy     16 个描述符从 CPU 侧源堆拷到着色器可见堆；目的区间 3、2 对源区间
 *                 1、4 再拷一次；16 个从 CPU 侧源堆拷到 CPU 侧目的堆。打印拷贝次数。
 *                 设备未被移除才通过；
 *   bind_resident 对着色器可见的视图堆、采样器堆与 CPU 侧视图堆各做 MakeResident
 *                 与 Evict。六次返回值都是 S_OK 才通过。适配器最高只到核心级时
 *                 采样器堆一项照常调用并打印，不判定（judged=0 reason=core_level），
 *                 其余四次返回值都是 S_OK 才通过。
 *
 * 建不成设备时六个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail。
 * 描述符堆与缓冲用完即释放。不开窗口，不绘制，不改注册表。
 */
#ifndef D12PROBE_BIND_H
#define D12PROBE_BIND_H

/*
 * Windows 的 C 接口把取堆起点的结果作为输出参数 RetVal 传出。本程序按 C 编译，
 * 且没有定义 COBJMACROS，d3d12.h 里的同名宏因此没有展开。这里按该头的
 * _WIN32 写法补上，调用处传 RetVal。
 */
#ifndef ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart
#define ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(This, RetVal) \
   ((This)->lpVtbl->GetCPUDescriptorHandleForHeapStart((This), (RetVal)))
#endif
#ifndef ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart
#define ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(This, RetVal) \
   ((This)->lpVtbl->GetGPUDescriptorHandleForHeapStart((This), (RetVal)))
#endif

/* CPU 侧大堆的描述符个数。这是探针选用的规模，不是硬件上限。 */
#define D12P_BIND_CPU_LARGE 4096u
/* bind_handles 里每块堆的描述符个数。区间按这个个数乘增量计算。 */
#define D12P_BIND_HANDLE_COUNT 1u
/* bind_loop：着色器可见视图堆与 CPU 侧堆的建拆次数 */
#define D12P_BIND_LOOP_SHADER_N 20u
#define D12P_BIND_LOOP_CPU_N 200u
/*
 * bind_views 的 CPU 侧堆个数，也是 bind_copy 每块堆的个数与
 * CopyDescriptorsSimple 的个数。16 能放下槽位 0～10，也能放下区间拷贝用到的
 * 下标 0～4。
 */
#define D12P_BIND_BLOCK 16u
/* 原始缓冲视图的元素个数：64 个 R32，共 256 字节，且是 16 字节的整数倍 */
#define D12P_BIND_RAW_ELEMENTS 64u
/* 结构化缓冲视图：步长 16 字节，16 个元素，共 256 字节 */
#define D12P_BIND_STRUCT_STRIDE 16u
#define D12P_BIND_STRUCT_ELEMENTS 16u
/* 类型化 SRV：R32G32B32A32_FLOAT，每个元素 16 字节 */
#define D12P_BIND_FLOAT4_ELEMENTS 16u
/* 类型化 UAV：R32_UINT，每个元素 4 字节 */
#define D12P_BIND_UINT_ELEMENTS 64u

/* 四类描述符堆。顺序与 D3D12_DESCRIPTOR_HEAP_TYPE 的 0～3 相同。 */
static const D3D12_DESCRIPTOR_HEAP_TYPE d12p_bind_types[4] = {
   D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
   D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,
   D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
   D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
};

/* 一次建堆。judge 为 1 时 hr 必须是 S_OK；为 0 时只打印 hr。 */
typedef struct D12P_BIND_HEAPCASE {
   D3D12_DESCRIPTOR_HEAP_TYPE type;
   UINT count;
   D3D12_DESCRIPTOR_HEAP_FLAGS flags;
   int judge;
} D12P_BIND_HEAPCASE;

/*
 * CPU 侧堆的 Flags 是 NONE：API 没有单独的 CPU 可见位，不带 SHADER_VISIBLE
 * 的堆只在 CPU 上使用。着色器可见堆带 SHADER_VISIBLE。NodeMask 在建堆函数里
 * 固定为 0（单适配器）。超限与着色器可见的 RTV、DSV 不判定。
 */
static const D12P_BIND_HEAPCASE d12p_bind_heap_cases[] = {
   { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_CPU_LARGE, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, D12P_BIND_CPU_LARGE, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, D12P_BIND_CPU_LARGE, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_DSV, D12P_BIND_CPU_LARGE, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1,
     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 1 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1 + 1,
     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE + 1,
     D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 },
   { D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 },
};

static const char *
d12p_bind_type_name(D3D12_DESCRIPTOR_HEAP_TYPE type)
{
   switch (type) {
   case D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV:
      return "cbv_srv_uav";
   case D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER:
      return "sampler";
   case D3D12_DESCRIPTOR_HEAP_TYPE_RTV:
      return "rtv";
   case D3D12_DESCRIPTOR_HEAP_TYPE_DSV:
      return "dsv";
   default:
      return "other";
   }
}

static const char *
d12p_bind_vis_name(D3D12_DESCRIPTOR_HEAP_FLAGS flags)
{
   return (flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) ? "shader" : "cpu";
}

/* 单适配器的节点掩码为 0。运行时再写成设备上的节点位。 */
static HRESULT
d12p_bind_create(ID3D12Device *dev, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count,
                 D3D12_DESCRIPTOR_HEAP_FLAGS flags, ID3D12DescriptorHeap **out)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumDescriptors = count;
   desc.Flags = flags;
   desc.NodeMask = 0;
   *out = NULL;
   return dev->lpVtbl->CreateDescriptorHeap(dev, &desc, &IID_ID3D12DescriptorHeap, (void **)out);
}

/* 用 RetVal 取 CPU 起点与 GPU 起点。堆必须已建成。 */
static void
d12p_bind_starts(ID3D12DescriptorHeap *heap, SIZE_T *cpu, UINT64 *gpu)
{
   D3D12_CPU_DESCRIPTOR_HANDLE cpu_h;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_h;

   memset(&cpu_h, 0, sizeof(cpu_h));
   memset(&gpu_h, 0, sizeof(gpu_h));
   ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap, &cpu_h);
   ID3D12DescriptorHeap_GetGPUDescriptorHandleForHeapStart(heap, &gpu_h);
   *cpu = cpu_h.ptr;
   *gpu = gpu_h.ptr;
}

/*
 * 只到核心级的适配器上不判定的堆类型：采样器、RTV 与 DSV。核心级没有纹理采样器，
 * 也没有渲染目标等图形管线功能，运行时在调用驱动之前以 E_INVALIDARG 拒绝这三类堆，
 * 返回值不反映驱动。调用照常进行并打印 hr。
 */
static int
d12p_bind_core_unjudged(const D12P_DEVCAPS *caps, D3D12_DESCRIPTOR_HEAP_TYPE type)
{
   return d12p_caps_core_only(caps) && type != D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
}

/*
 * bind_heaps：按用例表建堆并立即拆。每行末尾写 judged=<0|1>；不判定的行再写原因：
 * reason=core_level 是适配器只到核心级时的采样器、RTV 与 DSV 堆，reason=print_only
 * 是用例表里 judge 为 0 的用例。返回时判定一行。
 */
static void
d12p_bind_heaps(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_DEVCAPS *caps = &ctx->caps;
   char why[256] = "";
   unsigned want = 0, made = 0;
   const unsigned n = (unsigned)(sizeof(d12p_bind_heap_cases) / sizeof(d12p_bind_heap_cases[0]));

   for (unsigned i = 0; i < n; i++) {
      const D12P_BIND_HEAPCASE *c = &d12p_bind_heap_cases[i];
      ID3D12DescriptorHeap *heap = NULL;
      const HRESULT hr = d12p_bind_create(dev, c->type, c->count, c->flags, &heap);
      const int core = d12p_bind_core_unjudged(caps, c->type);
      const int judged = c->judge && !core;

      printf("D12P-BIND a%u test=bind_heaps type=%s vis=%s count=%u hr=0x%08lx judged=%d%s\n", idx,
             d12p_bind_type_name(c->type), d12p_bind_vis_name(c->flags), c->count, (unsigned long)hr, judged,
             judged ? "" : (core ? " reason=core_level" : " reason=print_only"));
      if (judged) {
         want++;
         if (hr == S_OK && heap != NULL)
            made++;
         else if (why[0] == '\0')
            snprintf(why, sizeof(why), "type=%s vis=%s count=%u hr=0x%08lx", d12p_bind_type_name(c->type),
                     d12p_bind_vis_name(c->flags), c->count, (unsigned long)hr);
      }
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
   }
   d12p_test("bind_heaps", made == want, made == want ? "" : why);
}

/*
 * 半开区间 [start, start + count * increment) 是否相交。
 * increment 为 0 时区间长度为 0，不相交；调用方已把增量为 0 判为失败。
 */
static int
d12p_bind_ranges_overlap(UINT64 a, UINT64 b, UINT count, UINT increment)
{
   const UINT64 span = (UINT64)count * (UINT64)increment;
   const UINT64 a_end = a + span;
   const UINT64 b_end = b + span;

   return a < b_end && b < a_end;
}

/* bind_handles：打印四类增量，再核对两块着色器可见视图堆与一块 CPU 侧视图堆。 */
static void
d12p_bind_handles(unsigned idx, ID3D12Device *dev)
{
   char why[320] = "";
   UINT inc_view = 0;
   UINT64 gpu[2] = { 0, 0 };

   for (unsigned t = 0; t < 4; t++) {
      const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, d12p_bind_types[t]);

      printf("D12P-BIND a%u test=bind_handles type=%s increment=%u\n", idx,
             d12p_bind_type_name(d12p_bind_types[t]), inc);
      if (d12p_bind_types[t] == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)
         inc_view = inc;
      if (inc == 0 && why[0] == '\0')
         snprintf(why, sizeof(why), "type=%s increment=0", d12p_bind_type_name(d12p_bind_types[t]));
   }

   /*
    * 两块堆必须同时存在再取起点。先释放再建立时，运行时可以把刚交还的描述符
    * 地址交给下一块堆，两块的起点相同，区间比较没有意义。
    */
   {
      ID3D12DescriptorHeap *heap[2] = { NULL, NULL };

      for (unsigned i = 0; i < 2; i++) {
         SIZE_T cpu = 0;
         const HRESULT hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_HANDLE_COUNT,
                                             D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap[i]);

         if (hr == S_OK && heap[i] != NULL)
            d12p_bind_starts(heap[i], &cpu, &gpu[i]);
         printf("D12P-BIND a%u test=bind_handles heap=shader%u vis=shader type=cbv_srv_uav count=%u "
                "hr=0x%08lx cpu=0x%llx gpu=0x%llx\n",
                idx, i, (unsigned)D12P_BIND_HANDLE_COUNT, (unsigned long)hr, (unsigned long long)cpu,
                (unsigned long long)gpu[i]);
         if (why[0] == '\0') {
            if (hr != S_OK || heap[i] == NULL)
               snprintf(why, sizeof(why), "heap=shader%u count=%u hr=0x%08lx", i, (unsigned)D12P_BIND_HANDLE_COUNT,
                        (unsigned long)hr);
            else if (cpu == 0 || gpu[i] == 0)
               snprintf(why, sizeof(why), "heap=shader%u cpu=0x%llx gpu=0x%llx", i, (unsigned long long)cpu,
                        (unsigned long long)gpu[i]);
         }
      }
      for (unsigned i = 0; i < 2; i++)
         if (heap[i] != NULL)
            heap[i]->lpVtbl->Release(heap[i]);
   }

   if (why[0] == '\0' && d12p_bind_ranges_overlap(gpu[0], gpu[1], D12P_BIND_HANDLE_COUNT, inc_view))
      snprintf(why, sizeof(why), "gpu0=0x%llx gpu1=0x%llx increment=%u count=%u overlap",
               (unsigned long long)gpu[0], (unsigned long long)gpu[1], inc_view,
               (unsigned)D12P_BIND_HANDLE_COUNT);

   {
      ID3D12DescriptorHeap *heap = NULL;
      SIZE_T cpu = 0;
      UINT64 gpu_cpu_heap = 0;
      const HRESULT hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_HANDLE_COUNT,
                                          D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &heap);

      if (hr == S_OK && heap != NULL)
         d12p_bind_starts(heap, &cpu, &gpu_cpu_heap);
      printf("D12P-BIND a%u test=bind_handles heap=cpu vis=cpu type=cbv_srv_uav count=%u hr=0x%08lx "
             "cpu=0x%llx gpu=0x%llx\n",
             idx, (unsigned)D12P_BIND_HANDLE_COUNT, (unsigned long)hr, (unsigned long long)cpu,
             (unsigned long long)gpu_cpu_heap);
      if (why[0] == '\0') {
         if (hr != S_OK || heap == NULL)
            snprintf(why, sizeof(why), "heap=cpu count=%u hr=0x%08lx", (unsigned)D12P_BIND_HANDLE_COUNT,
                     (unsigned long)hr);
         else if (cpu == 0)
            snprintf(why, sizeof(why), "heap=cpu cpu=0x%llx", (unsigned long long)cpu);
      }
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
   }

   d12p_test("bind_handles", why[0] == '\0', why);
}

/* 建拆 n 次并打印前后的句柄数与私有字节数。不调用 d12p_test。 */
static void
d12p_bind_loop_one(unsigned idx, ID3D12Device *dev, const char *kind, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count,
                   D3D12_DESCRIPTOR_HEAP_FLAGS flags, unsigned n)
{
   unsigned handles0 = 0, handles1 = 0, ok = 0;
   unsigned long long priv0 = 0, priv1 = 0;
   unsigned long fail_hr = 0;
   int have_fail = 0;

   d12p_proc_usage(&handles0, &priv0);
   for (unsigned i = 0; i < n; i++) {
      ID3D12DescriptorHeap *heap = NULL;
      const HRESULT hr = d12p_bind_create(dev, type, count, flags, &heap);

      if (hr == S_OK && heap != NULL) {
         ok++;
      } else if (!have_fail) {
         have_fail = 1;
         fail_hr = (unsigned long)hr;
      }
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
   }
   d12p_proc_usage(&handles1, &priv1);
   printf("D12P-BIND a%u test=bind_loop kind=%s n=%u count=%u ok=%u first_fail_hr=0x%08lx handles=%u->%u "
          "private_bytes=%llu->%llu\n",
          idx, kind, n, count, ok, fail_hr, handles0, handles1, priv0, priv1);
}

/* bind_loop：两段建拆都只打印。着色器可见视图堆用层级 1 的个数上限。 */
static void
d12p_bind_loop(unsigned idx, ID3D12Device *dev)
{
   d12p_bind_loop_one(idx, dev, "shader_view", D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                      D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                      D12P_BIND_LOOP_SHADER_N);
   d12p_bind_loop_one(idx, dev, "cpu", D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_CPU_LARGE,
                      D3D12_DESCRIPTOR_HEAP_FLAG_NONE, D12P_BIND_LOOP_CPU_N);
}

/* 描述符堆起点加上 index 个增量。index 为 0 时就是起点本身 */
static D3D12_CPU_DESCRIPTOR_HANDLE
d12p_bind_slot(SIZE_T start, UINT index, UINT increment)
{
   D3D12_CPU_DESCRIPTOR_HANDLE h;

   h.ptr = start + (SIZE_T)index * (SIZE_T)increment;
   return h;
}

/* 一个视图槽位的明细行。没有计数器时 counter 打印 "-"，避免和偏移 0 相混。removed 是
 * 此刻的 GetDeviceRemovedReason。tail 接在行末（不建的视图写不判定的原因）。 */
static void
d12p_bind_view_text(ID3D12Device *dev, unsigned idx, unsigned slot, const char *kind, const char *resource,
                    const char *format, unsigned elements, unsigned stride, int raw, int has_counter,
                    unsigned long long counter, unsigned long long addr, unsigned bytes, const char *tail)
{
   char counter_txt[32];
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

   if (has_counter)
      snprintf(counter_txt, sizeof(counter_txt), "%llu", counter);
   else
      snprintf(counter_txt, sizeof(counter_txt), "-");
   printf("D12P-BIND a%u test=bind_views slot=%u kind=%s resource=%s format=%s elements=%u stride=%u raw=%d "
          "counter=%s addr=0x%llx bytes=%u removed=0x%08lx%s\n",
          idx, slot, kind, resource, format, elements, stride, raw, counter_txt, addr, bytes, (unsigned long)removed,
          tail);
}

/* 建完一个视图之后的明细行。建视图的入口没有返回值，运行时拒绝视图时移除设备，
 * 第一条 removed 不为 0 的行就是被拒的视图。 */
static void
d12p_bind_view_line(ID3D12Device *dev, unsigned idx, unsigned slot, const char *kind, const char *resource,
                    const char *format, unsigned elements, unsigned stride, int raw, int has_counter,
                    unsigned long long counter, unsigned long long addr, unsigned bytes)
{
   d12p_bind_view_text(dev, idx, slot, kind, resource, format, elements, stride, raw, has_counter, counter, addr,
                       bytes, "");
}

/* 没有建的类型化视图的明细行：字段与建了的相同，行末写 judged=0 reason=core_level。 */
static void
d12p_bind_view_core_skip(ID3D12Device *dev, unsigned idx, unsigned slot, const char *kind, const char *resource,
                         const char *format, unsigned elements, unsigned addr_bytes, unsigned long long addr)
{
   d12p_bind_view_text(dev, idx, slot, kind, resource, format, elements, 0, 0, 0, 0, addr, addr_bytes,
                       " judged=0 reason=core_level");
}

/*
 * bind_views：两块提交缓冲，一块 16 个描述符的 CPU 侧堆，11 个缓冲视图。
 * 三个创建视图的入口都没有返回值。运行时拒绝视图时把设备标成已移除。
 * 因此写完之后读 GetDeviceRemovedReason，返回 S_OK 才通过。
 *
 * 默认堆缓冲同时给出 SRV、UAV 和计数器。各视图的字节范围停在 256，计数器从
 * 4096 起占 4 字节，都在同一块 65536 字节的缓冲里，两段不相交。上传堆缓冲
 * 只给出 256 字节的 CBV。地址为 0 的 CBV 大小也是 0：地址 0 没有对应的分配，
 * 非 0 的大小会把一段不存在的字节算进视图，因此大小取 0，视图是空的。
 *
 * 适配器最高只到核心级时，运行时对缓冲 SRV 与 UAV 多三条校验，不满足即移除设备
 * （条件见模块文档"核心级设备上运行时多出的校验"）：其中"非原始、步长为 0 的类型化
 * 视图一律拒绝"与资源是否为空无关。因此槽位 5、6 不建（明细行写 judged=0
 * reason=core_level），槽位 8、9 的描述改按步长 4 的结构化缓冲填写。CBV 没有核心级
 * 的校验，槽位 0 与 10 照常建。
 */
static void
d12p_bind_views(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const int core = d12p_caps_core_only(&ctx->caps);
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   ID3D12Resource *upload = NULL;
   ID3D12Resource *def = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   HRESULT upload_hr, def_hr, heap_hr, removed;
   UINT64 upload_gpu = 0, def_gpu = 0;
   UINT increment = 0;
   char why[320] = "";
   int ready = 1;

   upload_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, &upload);
   if (upload_hr == S_OK && upload != NULL)
      upload_gpu = upload->lpVtbl->GetGPUVirtualAddress(upload);
   printf("D12P-BIND a%u test=bind_views resource=upload bytes=%llu hr=0x%08lx gpu=0x%llx\n", idx,
          (unsigned long long)bytes, (unsigned long)upload_hr, (unsigned long long)upload_gpu);

   def_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &def);
   if (def_hr == S_OK && def != NULL)
      def_gpu = def->lpVtbl->GetGPUVirtualAddress(def);
   printf("D12P-BIND a%u test=bind_views resource=default bytes=%llu hr=0x%08lx gpu=0x%llx\n", idx,
          (unsigned long long)bytes, (unsigned long)def_hr, (unsigned long long)def_gpu);

   heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_BLOCK,
                              D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &heap);
   printf("D12P-BIND a%u test=bind_views heap=cpu vis=cpu type=cbv_srv_uav count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_BIND_BLOCK, (unsigned long)heap_hr);

   if (upload_hr != S_OK || upload == NULL) {
      ready = 0;
      snprintf(why, sizeof(why), "resource=upload bytes=%llu hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)upload_hr);
   } else if (upload_gpu == 0) {
      ready = 0;
      snprintf(why, sizeof(why), "resource=upload gpu=0x%llx", (unsigned long long)upload_gpu);
   } else if (def_hr != S_OK || def == NULL) {
      ready = 0;
      snprintf(why, sizeof(why), "resource=default bytes=%llu hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)def_hr);
   } else if (def_gpu == 0) {
      ready = 0;
      snprintf(why, sizeof(why), "resource=default gpu=0x%llx", (unsigned long long)def_gpu);
   } else if (heap_hr != S_OK || heap == NULL) {
      ready = 0;
      snprintf(why, sizeof(why), "heap=cpu count=%u hr=0x%08lx", (unsigned)D12P_BIND_BLOCK, (unsigned long)heap_hr);
   } else {
      increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      if (increment == 0) {
         ready = 0;
         snprintf(why, sizeof(why), "type=cbv_srv_uav increment=0");
      }
   }

   if (ready) {
      SIZE_T cpu = 0;
      UINT64 gpu_ignored = 0;
      D3D12_CPU_DESCRIPTOR_HANDLE slot;
      D3D12_CONSTANT_BUFFER_VIEW_DESC cbv;
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      D3D12_UNORDERED_ACCESS_VIEW_DESC uav;

      d12p_bind_starts(heap, &cpu, &gpu_ignored);

      slot = d12p_bind_slot(cpu, 0, increment);
      memset(&cbv, 0, sizeof(cbv));
      cbv.BufferLocation = upload_gpu;
      cbv.SizeInBytes = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
      dev->lpVtbl->CreateConstantBufferView(dev, &cbv, slot);
      d12p_bind_view_line(dev, idx, 0, "cbv", "upload", "-", 0, 0, 0, 0, 0, upload_gpu, cbv.SizeInBytes);

      slot = d12p_bind_slot(cpu, 1, increment);
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R32_TYPELESS;
      srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Buffer.FirstElement = 0;
      srv.Buffer.NumElements = D12P_BIND_RAW_ELEMENTS;
      srv.Buffer.StructureByteStride = 0;
      srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
      dev->lpVtbl->CreateShaderResourceView(dev, def, &srv, slot);
      d12p_bind_view_line(dev, idx, 1, "srv_raw", "default", "R32_TYPELESS", D12P_BIND_RAW_ELEMENTS, 0, 1, 0, 0, def_gpu,
                          D12P_BIND_RAW_ELEMENTS * 4u);

      slot = d12p_bind_slot(cpu, 2, increment);
      memset(&uav, 0, sizeof(uav));
      uav.Format = DXGI_FORMAT_R32_TYPELESS;
      uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
      uav.Buffer.FirstElement = 0;
      uav.Buffer.NumElements = D12P_BIND_RAW_ELEMENTS;
      uav.Buffer.StructureByteStride = 0;
      uav.Buffer.CounterOffsetInBytes = 0;
      uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
      dev->lpVtbl->CreateUnorderedAccessView(dev, def, NULL, &uav, slot);
      d12p_bind_view_line(dev, idx, 2, "uav_raw", "default", "R32_TYPELESS", D12P_BIND_RAW_ELEMENTS, 0, 1, 0, 0, def_gpu,
                          D12P_BIND_RAW_ELEMENTS * 4u);

      slot = d12p_bind_slot(cpu, 3, increment);
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_UNKNOWN;
      srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Buffer.FirstElement = 0;
      srv.Buffer.NumElements = D12P_BIND_STRUCT_ELEMENTS;
      srv.Buffer.StructureByteStride = D12P_BIND_STRUCT_STRIDE;
      srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
      dev->lpVtbl->CreateShaderResourceView(dev, def, &srv, slot);
      d12p_bind_view_line(dev, idx, 3, "srv_struct", "default", "UNKNOWN", D12P_BIND_STRUCT_ELEMENTS,
                          D12P_BIND_STRUCT_STRIDE, 0, 0, 0, def_gpu,
                          D12P_BIND_STRUCT_ELEMENTS * D12P_BIND_STRUCT_STRIDE);

      slot = d12p_bind_slot(cpu, 4, increment);
      memset(&uav, 0, sizeof(uav));
      uav.Format = DXGI_FORMAT_UNKNOWN;
      uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
      uav.Buffer.FirstElement = 0;
      uav.Buffer.NumElements = D12P_BIND_STRUCT_ELEMENTS;
      uav.Buffer.StructureByteStride = D12P_BIND_STRUCT_STRIDE;
      uav.Buffer.CounterOffsetInBytes = 0;
      uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
      dev->lpVtbl->CreateUnorderedAccessView(dev, def, NULL, &uav, slot);
      d12p_bind_view_line(dev, idx, 4, "uav_struct", "default", "UNKNOWN", D12P_BIND_STRUCT_ELEMENTS,
                          D12P_BIND_STRUCT_STRIDE, 0, 0, 0, def_gpu,
                          D12P_BIND_STRUCT_ELEMENTS * D12P_BIND_STRUCT_STRIDE);

      if (core) {
         d12p_bind_view_core_skip(dev, idx, 5, "srv_typed", "default", "R32G32B32A32_FLOAT",
                                  D12P_BIND_FLOAT4_ELEMENTS, D12P_BIND_FLOAT4_ELEMENTS * 16u, def_gpu);
         d12p_bind_view_core_skip(dev, idx, 6, "uav_typed", "default", "R32_UINT", D12P_BIND_UINT_ELEMENTS,
                                  D12P_BIND_UINT_ELEMENTS * 4u, def_gpu);
      } else {
         slot = d12p_bind_slot(cpu, 5, increment);
         memset(&srv, 0, sizeof(srv));
         srv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
         srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
         srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         srv.Buffer.FirstElement = 0;
         srv.Buffer.NumElements = D12P_BIND_FLOAT4_ELEMENTS;
         srv.Buffer.StructureByteStride = 0;
         srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
         dev->lpVtbl->CreateShaderResourceView(dev, def, &srv, slot);
         d12p_bind_view_line(dev, idx, 5, "srv_typed", "default", "R32G32B32A32_FLOAT", D12P_BIND_FLOAT4_ELEMENTS, 0,
                             0, 0, 0, def_gpu, D12P_BIND_FLOAT4_ELEMENTS * 16u);

         slot = d12p_bind_slot(cpu, 6, increment);
         memset(&uav, 0, sizeof(uav));
         uav.Format = DXGI_FORMAT_R32_UINT;
         uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
         uav.Buffer.FirstElement = 0;
         uav.Buffer.NumElements = D12P_BIND_UINT_ELEMENTS;
         uav.Buffer.StructureByteStride = 0;
         uav.Buffer.CounterOffsetInBytes = 0;
         uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
         dev->lpVtbl->CreateUnorderedAccessView(dev, def, NULL, &uav, slot);
         d12p_bind_view_line(dev, idx, 6, "uav_typed", "default", "R32_UINT", D12P_BIND_UINT_ELEMENTS, 0, 0, 0, 0,
                             def_gpu, D12P_BIND_UINT_ELEMENTS * 4u);
      }

      slot = d12p_bind_slot(cpu, 7, increment);
      memset(&uav, 0, sizeof(uav));
      uav.Format = DXGI_FORMAT_UNKNOWN;
      uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
      uav.Buffer.FirstElement = 0;
      uav.Buffer.NumElements = D12P_BIND_STRUCT_ELEMENTS;
      uav.Buffer.StructureByteStride = D12P_BIND_STRUCT_STRIDE;
      uav.Buffer.CounterOffsetInBytes = D3D12_UAV_COUNTER_PLACEMENT_ALIGNMENT;
      uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
      dev->lpVtbl->CreateUnorderedAccessView(dev, def, def, &uav, slot);
      d12p_bind_view_line(dev, idx, 7, "uav_counter", "default", "UNKNOWN", D12P_BIND_STRUCT_ELEMENTS,
                          D12P_BIND_STRUCT_STRIDE, 0, 1, D3D12_UAV_COUNTER_PLACEMENT_ALIGNMENT, def_gpu,
                          D12P_BIND_STRUCT_ELEMENTS * D12P_BIND_STRUCT_STRIDE);

      /*
       * 资源与描述同时为空时，运行时把调用判为无效并移除设备。
       * 因此空视图仍给出一份缓冲维度的描述，资源指针为空。元素个数取 1，
       * 描述本身按类型化缓冲视图填写；没有资源可核对范围。只到核心级的适配器上
       * 类型化的描述被拒绝，改按步长 4 的结构化缓冲填写（格式 UNKNOWN）。
       */
      slot = d12p_bind_slot(cpu, 8, increment);
      memset(&srv, 0, sizeof(srv));
      srv.Format = core ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R32_FLOAT;
      srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Buffer.FirstElement = 0;
      srv.Buffer.NumElements = 1;
      srv.Buffer.StructureByteStride = core ? 4u : 0u;
      srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
      dev->lpVtbl->CreateShaderResourceView(dev, NULL, &srv, slot);
      d12p_bind_view_line(dev, idx, 8, "srv_null", "none", core ? "UNKNOWN" : "R32_FLOAT", 1, core ? 4u : 0u, 0, 0, 0,
                          0, 4);

      slot = d12p_bind_slot(cpu, 9, increment);
      memset(&uav, 0, sizeof(uav));
      uav.Format = core ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R32_UINT;
      uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
      uav.Buffer.FirstElement = 0;
      uav.Buffer.NumElements = 1;
      uav.Buffer.StructureByteStride = core ? 4u : 0u;
      uav.Buffer.CounterOffsetInBytes = 0;
      uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
      dev->lpVtbl->CreateUnorderedAccessView(dev, NULL, NULL, &uav, slot);
      d12p_bind_view_line(dev, idx, 9, "uav_null", "none", core ? "UNKNOWN" : "R32_UINT", 1, core ? 4u : 0u, 0, 0, 0,
                          0, 4);

      slot = d12p_bind_slot(cpu, 10, increment);
      memset(&cbv, 0, sizeof(cbv));
      cbv.BufferLocation = 0;
      cbv.SizeInBytes = 0;
      dev->lpVtbl->CreateConstantBufferView(dev, &cbv, slot);
      d12p_bind_view_line(dev, idx, 10, "cbv_zero", "none", "-", 0, 0, 0, 0, 0, 0, 0);
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-BIND a%u test=bind_views removed=0x%08lx\n", idx, (unsigned long)removed);
   if (why[0] == '\0' && removed != S_OK)
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);

   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (def != NULL)
      def->lpVtbl->Release(def);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   d12p_test("bind_views", why[0] == '\0', why);
}

/*
 * bind_copy：三块各 16 个描述符的 CBV/SRV/UAV 堆。
 * 两个拷贝入口都没有返回值。参数不被接受时运行时移除设备。
 * 因此三次调用之后读 GetDeviceRemovedReason。copies 是调用次数。
 *
 * 区间拷贝的目的在着色器可见堆：下标 0 起 3 个，下标 3 起 2 个。
 * 源在 CPU 侧源堆：下标 0 起 1 个，下标 1 起 4 个。两侧总数都是 5。
 * 另外两次 Simple 各拷 16 个：CPU 侧源堆到着色器可见堆，以及 CPU 侧源堆到 CPU 侧目的堆。
 */
static void
d12p_bind_copy(unsigned idx, ID3D12Device *dev)
{
   ID3D12DescriptorHeap *src = NULL;
   ID3D12DescriptorHeap *shader = NULL;
   ID3D12DescriptorHeap *cpu_dst = NULL;
   HRESULT src_hr, shader_hr, cpu_hr, removed;
   unsigned copies = 0;
   char why[320] = "";

   src_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_BLOCK,
                             D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &src);
   printf("D12P-BIND a%u test=bind_copy heap=src_cpu vis=cpu type=cbv_srv_uav count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_BIND_BLOCK, (unsigned long)src_hr);
   shader_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_BLOCK,
                                D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &shader);
   printf("D12P-BIND a%u test=bind_copy heap=dst_shader vis=shader type=cbv_srv_uav count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_BIND_BLOCK, (unsigned long)shader_hr);
   cpu_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_BIND_BLOCK, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                             &cpu_dst);
   printf("D12P-BIND a%u test=bind_copy heap=dst_cpu vis=cpu type=cbv_srv_uav count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_BIND_BLOCK, (unsigned long)cpu_hr);

   if (src_hr != S_OK || src == NULL) {
      snprintf(why, sizeof(why), "heap=src_cpu count=%u hr=0x%08lx", (unsigned)D12P_BIND_BLOCK, (unsigned long)src_hr);
   } else if (shader_hr != S_OK || shader == NULL) {
      snprintf(why, sizeof(why), "heap=dst_shader count=%u hr=0x%08lx", (unsigned)D12P_BIND_BLOCK,
               (unsigned long)shader_hr);
   } else if (cpu_hr != S_OK || cpu_dst == NULL) {
      snprintf(why, sizeof(why), "heap=dst_cpu count=%u hr=0x%08lx", (unsigned)D12P_BIND_BLOCK, (unsigned long)cpu_hr);
   } else {
      const UINT increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

      if (increment == 0) {
         snprintf(why, sizeof(why), "type=cbv_srv_uav increment=0");
      } else {
         SIZE_T src_cpu = 0, shader_cpu = 0, dst_cpu = 0;
         UINT64 gpu_ignored = 0;
         D3D12_CPU_DESCRIPTOR_HANDLE src_start, shader_start, dst_start;
         D3D12_CPU_DESCRIPTOR_HANDLE dest_ranges[2], src_ranges[2];
         const UINT dest_sizes[2] = { 3u, 2u };
         const UINT src_sizes[2] = { 1u, 4u };

         d12p_bind_starts(src, &src_cpu, &gpu_ignored);
         d12p_bind_starts(shader, &shader_cpu, &gpu_ignored);
         d12p_bind_starts(cpu_dst, &dst_cpu, &gpu_ignored);
         src_start = d12p_bind_slot(src_cpu, 0, increment);
         shader_start = d12p_bind_slot(shader_cpu, 0, increment);
         dst_start = d12p_bind_slot(dst_cpu, 0, increment);

         dev->lpVtbl->CopyDescriptorsSimple(dev, D12P_BIND_BLOCK, shader_start, src_start,
                                            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         copies++;
         printf("D12P-BIND a%u test=bind_copy op=simple_cpu_to_shader descriptors=%u\n", idx, (unsigned)D12P_BIND_BLOCK);

         dest_ranges[0] = d12p_bind_slot(shader_cpu, 0, increment);
         dest_ranges[1] = d12p_bind_slot(shader_cpu, 3, increment);
         src_ranges[0] = d12p_bind_slot(src_cpu, 0, increment);
         src_ranges[1] = d12p_bind_slot(src_cpu, 1, increment);
         dev->lpVtbl->CopyDescriptors(dev, 2, dest_ranges, dest_sizes, 2, src_ranges, src_sizes,
                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         copies++;
         printf("D12P-BIND a%u test=bind_copy op=ranges_cpu_to_shader descriptors=5 dest_sizes=3,2 src_sizes=1,4 "
                "dest_slots=0,3 src_slots=0,1\n",
                idx);

         dev->lpVtbl->CopyDescriptorsSimple(dev, D12P_BIND_BLOCK, dst_start, src_start,
                                            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         copies++;
         printf("D12P-BIND a%u test=bind_copy op=simple_cpu_to_cpu descriptors=%u\n", idx, (unsigned)D12P_BIND_BLOCK);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-BIND a%u test=bind_copy copies=%u removed=0x%08lx\n", idx, copies, (unsigned long)removed);
   if (why[0] == '\0' && copies != 3u)
      snprintf(why, sizeof(why), "copies=%u", copies);
   if (why[0] == '\0' && removed != S_OK)
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);

   if (cpu_dst != NULL)
      cpu_dst->lpVtbl->Release(cpu_dst);
   if (shader != NULL)
      shader->lpVtbl->Release(shader);
   if (src != NULL)
      src->lpVtbl->Release(src);
   d12p_test("bind_copy", why[0] == '\0', why);
}

/*
 * bind_resident：三块各 1 个描述符的堆，每块先 MakeResident 再 Evict。
 * 堆刚建出时已经驻留，再次 MakeResident 仍应返回 S_OK，随后 Evict 也返回 S_OK。
 * 堆建不成时两个调用不执行，返回值留 E_FAIL。
 * 每行末尾写 judged=<0|1>。适配器只到核心级时采样器堆一项不判定（judged=0
 * reason=core_level，原因见 d12p_bind_core_unjudged），其余两项照常判定。
 */
static void
d12p_bind_resident(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_DEVCAPS *caps = &ctx->caps;
   static const D3D12_DESCRIPTOR_HEAP_TYPE types[3] = {
      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
      D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,
      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
   };
   static const D3D12_DESCRIPTOR_HEAP_FLAGS flags[3] = {
      D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
      D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
      D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
   };
   char why[320] = "";

   for (unsigned i = 0; i < 3; i++) {
      ID3D12DescriptorHeap *heap = NULL;
      HRESULT make_hr = E_FAIL;
      HRESULT evict_hr = E_FAIL;
      const HRESULT create_hr = d12p_bind_create(dev, types[i], 1, flags[i], &heap);
      const int judged = !d12p_bind_core_unjudged(caps, types[i]);

      if (create_hr == S_OK && heap != NULL) {
         ID3D12Pageable *page = (ID3D12Pageable *)(void *)heap;

         make_hr = dev->lpVtbl->MakeResident(dev, 1, &page);
         evict_hr = dev->lpVtbl->Evict(dev, 1, &page);
      }
      printf("D12P-BIND a%u test=bind_resident vis=%s type=%s count=1 create_hr=0x%08lx make_hr=0x%08lx "
             "evict_hr=0x%08lx judged=%d%s\n",
             idx, d12p_bind_vis_name(flags[i]), d12p_bind_type_name(types[i]), (unsigned long)create_hr,
             (unsigned long)make_hr, (unsigned long)evict_hr, judged, judged ? "" : " reason=core_level");
      if (judged && why[0] == '\0') {
         if (create_hr != S_OK || heap == NULL)
            snprintf(why, sizeof(why), "vis=%s type=%s count=1 create_hr=0x%08lx", d12p_bind_vis_name(flags[i]),
                     d12p_bind_type_name(types[i]), (unsigned long)create_hr);
         else if (make_hr != S_OK)
            snprintf(why, sizeof(why), "vis=%s type=%s make_hr=0x%08lx", d12p_bind_vis_name(flags[i]),
                     d12p_bind_type_name(types[i]), (unsigned long)make_hr);
         else if (evict_hr != S_OK)
            snprintf(why, sizeof(why), "vis=%s type=%s evict_hr=0x%08lx", d12p_bind_vis_name(flags[i]),
                     d12p_bind_type_name(types[i]), (unsigned long)evict_hr);
      }
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
   }
   d12p_test("bind_resident", why[0] == '\0', why);
}

/* -bind 的六个子测试，按运行次序 */
static const D12P_SUBTEST d12p_bind_tests[] = {
   { "bind_heaps", NULL, d12p_bind_heaps },
   { "bind_handles", d12p_bind_handles, NULL },
   { "bind_loop", d12p_bind_loop, NULL },
   { "bind_views", NULL, d12p_bind_views },
   { "bind_copy", d12p_bind_copy, NULL },
   { "bind_resident", NULL, d12p_bind_resident },
};
static const D12P_GROUP d12p_bind_group = {
   d12p_bind_tests, (unsigned)(sizeof(d12p_bind_tests) / sizeof(d12p_bind_tests[0])), NULL,
};

#endif
