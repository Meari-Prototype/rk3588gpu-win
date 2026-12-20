/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_mem.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -mem 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译：用那里的缓冲建法
 * （d12p_buffer_desc、d12p_buffer_create）、判定与输出（d12p_test）、每台设备查一次的
 * 能力（D12P_CTX 里的 D12P_DEVCAPS、d12p_caps_core_only、d12p_caps_core_no_custom_heap）
 * 与子测试的公共运行器（d12p_run_group：建设备、依次运行下面的子测试表、设备被移除
 * 后换新设备）。
 *
 * 各子测试的 GPU 拷贝都经 d12p_mem_copy_ops 在拷贝队列上执行，不建直接队列：核心级设备
 * 只有计算与拷贝队列，同一写法在 11_0 等更高等级的设备上同样成立。
 *
 * 子测试：
 *   mem_heap       五种堆（默认、上传、回读、自定义 L0 写合并、自定义 L0 写回），每种按
 *                  64 KiB 与 4 MiB 对齐各建一次。每行末尾写 judged=<0|1>；适配器最高只到
 *                  核心级、且驱动没有报 ComputeOnlyCustomHeapSupported 时，两种自定义堆
 *                  照常调用并打印 hr，不判定（judged=0 reason=core_level）；
 *   mem_alloc_info 缓冲 1、65536、65537 字节的分配大小与对齐；
 *   mem_gva        两个提交缓冲的 GPU 地址非 0、64 KiB 对齐且不重叠；
 *   mem_upload     上传堆的 64 KiB 提交缓冲经映射写入图样，再映射读回逐个字节比对；
 *   mem_map_write_thread 上传堆的 64 KiB 提交缓冲映射一次，工作线程在映射指针上反复
 *                  写图样，主线程同时把它拷进回读堆并等完成；判据用线程结束之后的那
 *                  一次拷贝（逐字节等于图样），并发期间那一次的结果只打印；`PANVK_DEBUG=trace`
 *                  下跑同一个子测试看 trace 记录与 CPU 写并发时是否稳；
 *   mem_readback   回读堆的 64 KiB 提交缓冲经映射写入图样，再映射读回逐个字节比对；
 *   mem_placed     128 KiB 的 CPU 可映射堆上偏移 0 与 64 KiB 两个放置缓冲的地址差为
 *                  64 KiB；同一偏移两个放置缓冲经映射互相看到写入。堆用自定义 L0 写合并
 *                  堆（行末 heap=custom_wc）；适配器最高只到核心级时改用上传堆（行末
 *                  heap=upload）；
 *   mem_resident   上传堆的提交缓冲写入图样后 Evict 再 MakeResident，读回内容不变；
 *   mem_budget     建 64 MiB 堆前后各查一次本地与非本地两段的 Budget 与 CurrentUsage，只打印；
 *   mem_tight_caps 紧密放置对齐的特性 54 的 SupportTier，为 1 通过；明细行把运行时的返回值
 *                  （runtime_hr）与驱动经运行时转交的等级（driver_tier）分成两个字段；
 *   mem_tight_info 带紧密标志的缓冲的分配信息：Width 1、100、256、257、65537 的对齐 256，
 *                  大小为 256、256、256、512、65792，同一描述再查一次；不带标志的 Width=100
 *                  为 65536/65536；
 *   mem_tight_placed 64 KiB 的默认堆缓冲堆上偏移 0、256、65280 各放一块 Width=100 的紧密
 *                  缓冲，经上传缓冲写图样、拷到回读缓冲比对，三个 GPU 地址之差是 256 与 65024；
 *   mem_tight_tex  二维 64×64 R8G8B8A8_UNORM、布局 UNKNOWN 的分配信息：紧密 4096、紧密带
 *                  渲染目标 65536、不紧密且 Alignment=0 为 65536（规范的缺省）、不紧密且
 *                  Alignment=4096 为 4096（小资源特例，作"紧密不比不紧密差"的对照）；
 *                  四项的大小都不得是 UINT64_MAX（查询失败）。
 *   mem_heap_caps  六项相关能力：ARCHITECTURE1、EXISTING_HEAPS、OPTIONS16、OPTIONS17、
 *                  OPTIONS19、OPTIONS20，逐项打印查询的返回值与字段，查询失败的一项为 -1；
 *   mem_gpu_upload 按 ARCHITECTURE1 换算 GPU_UPLOAD 的堆属性并与 GetCustomHeapProperties
 *                  比对；支持时建 64 KiB 的 GPU 上传缓冲，CPU 写、GPU 拷进回读缓冲比对，
 *                  再由上传缓冲拷进它、CPU 映射读回比对；不支持时建一次核对运行时拒绝；
 *                  适配器最高只到核心级时判定用的缓冲不带 ALLOW_UNORDERED_ACCESS，带该标志
 *                  的一次只打印 hr（judged=0 reason=core_level_uav）；判定用的缓冲在核心级
 *                  设备上仍建不出（运行时在调用驱动之前拒绝）时打 SKIP，不判；
 *                  另建一个带共享标志的同类堆，只打印返回值；
 *   mem_write_watch 默认堆带 ALLOW_WRITE_WATCH 建一次，期望被拒绝；五种 CPU 可见的堆各建
 *                  一个 64 KiB 的堆并核对 GetWriteWatch 报告的页与一次数据拷贝；无法创建堆
 *                  的种类只打印返回值，GetWriteWatch 返回非 0 时页的结果只记录；
 *   mem_manual_track 手动写入跟踪的标志在 ManualWriteTrackingResourceSupported 为假时
 *                  建一次上传堆，期望被拒绝；为真时只打印；
 *   mem_existing_wb 从一段 VirtualAlloc 的写回缓存（PAGE_READWRITE）内存打开 128 KiB
 *                  的堆，打印堆描述，偏移 0 与 64 KiB 各放一个 64 KiB 缓冲，核对 GPU
 *                  读到应用写的内容、GPU 写入之后应用经自己的地址读到的内容；
 *   mem_existing_wc 同上，保护属性加 PAGE_WRITECOMBINE；运行时拒绝打开时只打印返回值；
 *   mem_existing_map 同上，内存来自匿名文件映射，经 OpenExistingHeapFromFileMapping
 *                  打开。
 *
 * 后四项依赖运行时的特性 54：运行时没有这个特性时，四项各打一行 SKIP 并写
 * reason=runtime_no_feature_54；运行时答了特性 54 而等级为 0 时（运行时不把紧密标志
 * 交给驱动），四项同样跳过，原因写 reason=runtime_tight_alignment_tier_0 与等级。
 * 上述四项之后的七个子测试与特性 54 无关，运行时跳过那四项时照常运行。
 *
 * 建不成设备时二十个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail：建设备
 * 失败是被测结果。开发板实测设备能建出，mem_heap 的四次 CreateHeap 返回 0x80070057，其后
 * 的调用不是 0x887a0005，设备没有被移除（见 docs\d3d12\testing\probe-compute\testing.md 的开发板记录）。
 *
 * 适配器最高只到核心级时，运行时按驱动报的 ComputeOnlyCustomHeapSupported
 * （D3D12_FEATURE_D3D12_OPTIONS19）决定收不收自定义堆：为假时在调用驱动之前以
 * E_INVALIDARG 拒绝（开发板实测），返回值不反映驱动，mem_heap 不判定这两种堆；为真时
 * 把自定义堆交给驱动，mem_heap 照常判定。这两项每台设备查一次；最高等级查询失败时
 * 按能建自定义堆处理，各项照常判定，mem_heap 的明细行末尾再写查询的返回值（fl_hr=）。
 * mem_placed 在只到核心级的适配器上一律用上传堆，不随这项能力改变：它核对的是放置，
 * 自定义堆建不建得出由 mem_heap 核对。
 *
 * 堆的标志用 ALLOW_ONLY_BUFFERS：资源堆层级 1 的适配器必须声明堆的类别，层级 2 也接受。
 * 堆与缓冲建完即拆；映射只落在本程序自己建的分配上，写进去的是与内存块大小无关的图样。
 * 不开窗口，不绘制，不改注册表。
 */
#ifndef D12PROBE_MEM_H
#define D12PROBE_MEM_H

/* ---- 紧密放置对齐的三项定义 ------------------------------------------------
 * 本机 Windows SDK 10.0.26100 的 um\d3d12.h 没有特性号 54、能力结构与资源标志（只有两个
 * 拼作 ALIGNEMNT 的对齐常量）。下面按 DirectX-Headers 的 d3d12.h 补：特性号 54 在该文件
 * 第 2747 行，D3D12_TIGHT_ALIGNMENT_TIER 与 D3D12_FEATURE_DATA_TIGHT_ALIGNMENT 在第
 * 3341～3350 行，D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT（0x400）在第 3495 行
 * [参考: ext-src\ms-directx-headers-tight\d3d12.h]。
 * 头文件更新后这些名字已存在时不再重复定义。 */
#ifndef D3D12_FEATURE_D3D12_TIGHT_ALIGNMENT
#define D3D12_FEATURE_D3D12_TIGHT_ALIGNMENT 54
#endif

#ifndef D3D12_TIGHT_ALIGNMENT_TIER_1
typedef enum D3D12_TIGHT_ALIGNMENT_TIER {
   D3D12_TIGHT_ALIGNMENT_TIER_NOT_SUPPORTED = 0,
   D3D12_TIGHT_ALIGNMENT_TIER_1 = (D3D12_TIGHT_ALIGNMENT_TIER_NOT_SUPPORTED + 1),
} D3D12_TIGHT_ALIGNMENT_TIER;

typedef struct D3D12_FEATURE_DATA_TIGHT_ALIGNMENT {
   D3D12_TIGHT_ALIGNMENT_TIER SupportTier;
} D3D12_FEATURE_DATA_TIGHT_ALIGNMENT;
#endif

#ifndef D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT
#define D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT 0x400
#endif

/* 紧密对齐的取值：放置缓冲的对齐上限是 256 字节、数据大小等于 Width；小纹理收紧到 4 KiB
 * [参考: ext-src\DirectX-Specs\d3d\D3D12TightPlacedResourceAlignment.md:58-69]。
 * 放置堆按 64 KiB 建，三段紧密缓冲各占 256 字节。 */
#define D12P_MEM_TIGHT_BUFFER_ALIGNMENT 256u
#define D12P_MEM_TIGHT_TEXTURE_ALIGNMENT 4096u
#define D12P_MEM_TIGHT_HEAP_SIZE (64u * 1024u)

/* 两个对齐：D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT（64 KiB）与
 * D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT（4 MiB）。后者的堆也按 4 MiB 建。 */
static const UINT64 d12p_mem_aligns[2] = {
   D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
   D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT,
};

/* 五种堆。默认、上传、回读三种只给类型，CPU 页属性与内存池交给运行时换算；自定义的
 * 两种显式给 L0 与写合并、写回，对应开发板上两种 CPU 可见的内存。类型为 CUSTOM 的
 * 两种在只到核心级的适配器上不判定。 */
typedef struct D12P_MEM_HEAPKIND {
   const char *name;
   D3D12_HEAP_TYPE type;
   D3D12_CPU_PAGE_PROPERTY cpu;
   D3D12_MEMORY_POOL pool;
} D12P_MEM_HEAPKIND;

static const D12P_MEM_HEAPKIND d12p_mem_heap_kinds[5] = {
   { "default",   D3D12_HEAP_TYPE_DEFAULT,  D3D12_CPU_PAGE_PROPERTY_UNKNOWN,       D3D12_MEMORY_POOL_UNKNOWN },
   { "upload",    D3D12_HEAP_TYPE_UPLOAD,   D3D12_CPU_PAGE_PROPERTY_UNKNOWN,       D3D12_MEMORY_POOL_UNKNOWN },
   { "readback",  D3D12_HEAP_TYPE_READBACK, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,       D3D12_MEMORY_POOL_UNKNOWN },
   { "custom_wc", D3D12_HEAP_TYPE_CUSTOM,   D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE, D3D12_MEMORY_POOL_L0 },
   { "custom_wb", D3D12_HEAP_TYPE_CUSTOM,   D3D12_CPU_PAGE_PROPERTY_WRITE_BACK,    D3D12_MEMORY_POOL_L0 },
};

/* 大小按 alignment 向上取整；alignment 是 2 的幂 */
static UINT64
d12p_mem_round_up(UINT64 size, UINT64 alignment)
{
   return (size + alignment - 1) / alignment * alignment;
}

/* mem_heap：五种堆 × 两种对齐各建一次，建出即拆。每行末尾写 judged=<0|1>：运行时在
 * 调用驱动之前拒绝自定义堆的适配器上两种自定义堆不判定（judged=0 reason=core_level，
 * 条件见文件头），调用照常进行并打印 hr。最高等级查询失败时全部判定，每行末尾再写
 * 查询的返回值。返回时判定一行。 */
static void
d12p_mem_heap(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_DEVCAPS *caps = &ctx->caps;
   char why[256] = "";
   char fl_txt[32] = "";
   unsigned want = 0, made = 0;
   const int core = d12p_caps_core_no_custom_heap(caps);

   if (FAILED(caps->fl_hr))
      snprintf(fl_txt, sizeof(fl_txt), " fl_hr=0x%08lx", (unsigned long)caps->fl_hr);

   for (unsigned k = 0; k < 5; k++) {
      for (unsigned a = 0; a < 2; a++) {
         const UINT64 align = d12p_mem_aligns[a];
         D3D12_HEAP_DESC desc;
         ID3D12Heap *heap = NULL;

         memset(&desc, 0, sizeof(desc));
         desc.SizeInBytes = align;
         desc.Properties.Type = d12p_mem_heap_kinds[k].type;
         desc.Properties.CPUPageProperty = d12p_mem_heap_kinds[k].cpu;
         desc.Properties.MemoryPoolPreference = d12p_mem_heap_kinds[k].pool;
         desc.Properties.CreationNodeMask = 1;
         desc.Properties.VisibleNodeMask = 1;
         desc.Alignment = align;
         /* 层级 1 的适配器必须声明堆能放的资源类别；只放缓冲时留 DENY_BUFFERS 不设 */
         desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;

         const HRESULT hr = dev->lpVtbl->CreateHeap(dev, &desc, &IID_ID3D12Heap, (void **)&heap);
         const int judged = !(core && d12p_mem_heap_kinds[k].type == D3D12_HEAP_TYPE_CUSTOM);

         printf("D12P-MEM a%u test=mem_heap kind=%s align=%llu size=%llu hr=0x%08lx judged=%d%s%s\n", idx,
                d12p_mem_heap_kinds[k].name, (unsigned long long)align, (unsigned long long)desc.SizeInBytes,
                (unsigned long)hr, judged, judged ? "" : " reason=core_level", fl_txt);
         if (judged) {
            want++;
            if (SUCCEEDED(hr) && heap != NULL)
               made++;
            else if (why[0] == '\0')
               snprintf(why, sizeof(why), "kind=%s align=%llu size=%llu hr=0x%08lx", d12p_mem_heap_kinds[k].name,
                        (unsigned long long)align, (unsigned long long)desc.SizeInBytes, (unsigned long)hr);
         }
         if (heap != NULL)
            heap->lpVtbl->Release(heap);
      }
   }
   d12p_test("mem_heap", made == want, made == want ? "" : why);
}

/* mem_alloc_info：三种缓冲大小的分配信息。本驱动按 64 KiB 取整、对齐 64 KiB；
 * 缓冲不受小资源对齐（4 KiB）的影响。返回时判定一行。 */
static void
d12p_mem_alloc_info(unsigned idx, ID3D12Device *dev)
{
   static const UINT64 sizes[3] = { 1, 65536, 65537 };
   char why[256] = "";
   int ok = 1;

   for (unsigned i = 0; i < 3; i++) {
      D3D12_RESOURCE_DESC desc;
      const UINT64 want_size = d12p_mem_round_up(sizes[i], D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT);

      d12p_buffer_desc(&desc, sizes[i], D3D12_RESOURCE_FLAG_NONE);
      D3D12_RESOURCE_ALLOCATION_INFO info;
      memset(&info, 0, sizeof(info));
      /* Windows 的虚表以第一个出参返回该值（后面才是 visibleMask 等三个参数） */
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      printf("D12P-MEM a%u test=mem_alloc_info bytes=%llu size=%llu align=%llu\n", idx,
             (unsigned long long)sizes[i], (unsigned long long)info.SizeInBytes,
             (unsigned long long)info.Alignment);
      if (info.SizeInBytes != want_size || info.Alignment != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why),
                     "bytes=%llu want size=%llu align=%llu got size=%llu align=%llu", (unsigned long long)sizes[i],
                     (unsigned long long)want_size, (unsigned long long)D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
                     (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
      }
   }
   d12p_test("mem_alloc_info", ok, ok ? "" : why);
}

/* mem_gva：两个提交缓冲的 GPU 地址。判非 0、64 KiB 对齐、差值不小于缓冲大小（不重叠），
 * 地址照原值打印。返回时判定一行。 */
static void
d12p_mem_gva(unsigned idx, ID3D12Device *dev)
{
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *res[2] = { NULL, NULL };
   UINT64 addr[2] = { 0, 0 };
   char why[256] = "";
   int ok = 1;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);

   for (unsigned i = 0; i < 2; i++) {
      const HRESULT hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                                              D3D12_RESOURCE_STATE_COMMON, NULL,
                                                              &IID_ID3D12Resource, (void **)&res[i]);
      if (SUCCEEDED(hr) && res[i] != NULL)
         addr[i] = res[i]->lpVtbl->GetGPUVirtualAddress(res[i]);
      printf("D12P-MEM a%u test=mem_gva buffer=%u size=%llu addr=0x%llx create_hr=0x%08lx\n", idx, i + 1u,
             (unsigned long long)bytes, (unsigned long long)addr[i], (unsigned long)hr);
      if (!SUCCEEDED(hr) || res[i] == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "buffer=%u create failed: size=%llu hr=0x%08lx", i + 1u,
                     (unsigned long long)bytes, (unsigned long)hr);
      }
   }

   if (ok) {
      const UINT64 diff = addr[0] > addr[1] ? addr[0] - addr[1] : addr[1] - addr[0];

      for (unsigned i = 0; i < 2; i++) {
         if (addr[i] == 0) {
            ok = 0;
            snprintf(why, sizeof(why), "buffer=%u addr=0x%llx", i + 1u, (unsigned long long)addr[i]);
            break;
         }
         if ((addr[i] & (D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT - 1)) != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "buffer=%u addr=0x%llx is not 64 KiB aligned", i + 1u,
                     (unsigned long long)addr[i]);
            break;
         }
      }
      if (ok && diff < bytes) {
         ok = 0;
         snprintf(why, sizeof(why), "addr1=0x%llx addr2=0x%llx overlap, size=%llu", (unsigned long long)addr[0],
                  (unsigned long long)addr[1], (unsigned long long)bytes);
      }
   }

   for (unsigned i = 0; i < 2; i++)
      if (res[i] != NULL)
         res[i]->lpVtbl->Release(res[i]);
   d12p_test("mem_gva", ok, ok ? "" : why);
}

/* ---- 映射与图样 ------------------------------------------------------------
 * mem_upload、mem_readback、mem_placed、mem_resident 四个子测试都经映射写一个
 * 图样再读回比对。图样只与字节序号有关，与堆、缓冲的地址和大小无关；每轮先解除
 * 映射再重新映射一次读回，因此不依赖 CPU 缓存的状态。 */

/* 第 i 个字节的图样值 */
static unsigned char
d12p_mem_pattern(size_t i)
{
   return (unsigned char)((i * 13u + 7u) & 0xffu);
}

/* 写入图样 */
static void
d12p_mem_fill(unsigned char *p, size_t n)
{
   for (size_t i = 0; i < n; i++)
      p[i] = d12p_mem_pattern(i);
}

/* 与图样不一致的字节数 */
static UINT64
d12p_mem_count_bad(const unsigned char *p, size_t n)
{
   UINT64 bad = 0;

   for (size_t i = 0; i < n; i++)
      if (p[i] != d12p_mem_pattern(i))
         bad++;
   return bad;
}

/* 从图样的第 base 个字节起填充 n 个字节。mem_tight_placed 的三段各用自己的 base，
 * 因此三段内容不同，拷错段也能看出来。 */
static void
d12p_mem_fill_from(unsigned char *p, size_t n, size_t base)
{
   for (size_t i = 0; i < n; i++)
      p[i] = d12p_mem_pattern(base + i);
}

/* 与从第 base 个字节起的图样不一致的字节数 */
static UINT64
d12p_mem_count_bad_from(const unsigned char *p, size_t n, size_t base)
{
   UINT64 bad = 0;

   for (size_t i = 0; i < n; i++)
      if (p[i] != d12p_mem_pattern(base + i))
         bad++;
   return bad;
}

/* 经映射写入图样；返回映射调用的结果。Unmap 声明 CPU 写过整块。 */
static HRESULT
d12p_mem_write(ID3D12Resource *res, UINT64 bytes)
{
   D3D12_RANGE read_range = { 0, 0 }; /* 只写：CPU 不会读回 */
   void *p = NULL;

   const HRESULT hr = res->lpVtbl->Map(res, 0, &read_range, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_mem_fill((unsigned char *)p, (size_t)bytes);
   res->lpVtbl->Unmap(res, 0, NULL);
   return S_OK;
}

/* 映射读回并比对；read_hr 写出映射调用的结果。映射失败时返回 bytes（全不一致）。 */
static UINT64
d12p_mem_read_bad(ID3D12Resource *res, UINT64 bytes, HRESULT *read_hr)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   *read_hr = res->lpVtbl->Map(res, 0, &all, &p);
   if (FAILED(*read_hr) || p == NULL)
      return bytes;
   const UINT64 bad = d12p_mem_count_bad((const unsigned char *)p, (size_t)bytes);
   res->lpVtbl->Unmap(res, 0, &none);
   return bad;
}

/* 同一块分配的映射往返：写入、解除映射、读回比对 */
static UINT64
d12p_mem_write_read(ID3D12Resource *res, UINT64 bytes, HRESULT *write_hr, HRESULT *read_hr)
{
   *read_hr = E_FAIL; /* 写失败时不会读 */
   *write_hr = d12p_mem_write(res, bytes);
   if (FAILED(*write_hr))
      return bytes;
   return d12p_mem_read_bad(res, bytes, read_hr);
}

/* mem_upload / mem_readback：一个 64 KiB 提交缓冲经映射写入图样再读回比对。
 * 两种堆走同一段代码，差别只在堆类型。回读堆在 D3D12 里定位为 GPU 写完由 CPU
 * 读，这里没有命令队列，因此只核对映射往返这一项。 */
static void
d12p_mem_roundtrip(unsigned idx, ID3D12Device *dev, D3D12_HEAP_TYPE type, const char *name)
{
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   ID3D12Resource *res = NULL;
   HRESULT create_hr, write_hr = E_FAIL, read_hr = E_FAIL;
   UINT64 bad = bytes;
   char why[256] = "";

   create_hr = d12p_buffer_create(dev, type, bytes, D3D12_RESOURCE_FLAG_NONE, &res);
   if (SUCCEEDED(create_hr) && res != NULL)
      bad = d12p_mem_write_read(res, bytes, &write_hr, &read_hr);
   printf("D12P-MEM a%u test=%s bytes=%llu create_hr=0x%08lx map_hr=0x%08lx readmap_hr=0x%08lx mismatch=%llu\n",
          idx, name, (unsigned long long)bytes, (unsigned long)create_hr, (unsigned long)write_hr,
          (unsigned long)read_hr, (unsigned long long)bad);
   if (FAILED(create_hr) || res == NULL)
      snprintf(why, sizeof(why), "bytes=%llu create_hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)create_hr);
   else if (FAILED(write_hr) || FAILED(read_hr))
      snprintf(why, sizeof(why), "bytes=%llu map_hr=0x%08lx readmap_hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)write_hr, (unsigned long)read_hr);
   else if (bad != 0)
      snprintf(why, sizeof(why), "bytes=%llu mismatch=%llu", (unsigned long long)bytes, (unsigned long long)bad);
   if (res != NULL)
      res->lpVtbl->Release(res);
   d12p_test(name, why[0] == '\0', why);
}

static void
d12p_mem_upload(unsigned idx, ID3D12Device *dev)
{
   d12p_mem_roundtrip(idx, dev, D3D12_HEAP_TYPE_UPLOAD, "mem_upload");
}

static void
d12p_mem_readback(unsigned idx, ID3D12Device *dev)
{
   d12p_mem_roundtrip(idx, dev, D3D12_HEAP_TYPE_READBACK, "mem_readback");
}

/* mem_placed：128 KiB 的 CPU 可映射堆，偏移 0 与 64 KiB 各放一个 64 KiB 缓冲，核对
 * 地址差；再在同一偏移放两个缓冲，经映射写第一个、读第二个。
 * 堆用自定义 L0 写合并堆，放置缓冲从 COMMON 开始。适配器最高只到核心级时不用
 * 自定义堆（原因见文件头），改用上传堆：CPU 页属性与内存池留 UNKNOWN，放置缓冲从
 * GENERIC_READ 开始（上传堆上的资源只接受这一个初始状态
 * [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_heap_type]）。
 * 明细行末尾写 heap=<upload|custom_wc>。 */
static void
d12p_mem_placed(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const int upload = d12p_caps_core_only(&ctx->caps);
   const char *heap_name = upload ? "upload" : "custom_wc";
   const D3D12_RESOURCE_STATES init = upload ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON;
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   const UINT64 heap_size = 2 * bytes;
   const UINT64 offsets[4] = { 0, bytes, 0, 0 };
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC desc;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *r[4] = { NULL, NULL, NULL, NULL };
   UINT64 addr[2] = { 0, 0 };
   UINT64 alias_bad = bytes;
   UINT64 delta = 0;
   HRESULT heap_hr, create_hr = S_OK, write_hr = E_FAIL, read_hr = E_FAIL;
   char why[256] = "";

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = heap_size;
   if (upload) {
      hdesc.Properties.Type = D3D12_HEAP_TYPE_UPLOAD;
   } else {
      hdesc.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
      hdesc.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
      hdesc.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   }
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0; /* 对齐交给运行时：缓冲是 64 KiB */
   hdesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      for (unsigned i = 0; i < 4; i++) {
         const HRESULT hr = dev->lpVtbl->CreatePlacedResource(dev, heap, offsets[i], &desc, init, NULL,
                                                             &IID_ID3D12Resource, (void **)&r[i]);
         if (FAILED(hr) && create_hr == S_OK)
            create_hr = hr;
      }
      if (r[0] != NULL)
         addr[0] = r[0]->lpVtbl->GetGPUVirtualAddress(r[0]);
      if (r[1] != NULL) {
         addr[1] = r[1]->lpVtbl->GetGPUVirtualAddress(r[1]);
         if (addr[1] >= addr[0])
            delta = addr[1] - addr[0];
      }
      /* 同一偏移的两个缓冲：写第一个的映射，读第二个的映射 */
      if (r[2] != NULL && r[3] != NULL) {
         write_hr = d12p_mem_write(r[2], bytes);
         if (SUCCEEDED(write_hr))
            alias_bad = d12p_mem_read_bad(r[3], bytes, &read_hr);
      }
   }
   printf("D12P-MEM a%u test=mem_placed heap_size=%llu heap_hr=0x%08lx create_hr=0x%08lx addr0=0x%llx "
          "addr1=0x%llx delta=%llu alias_map_hr=0x%08lx alias_readmap_hr=0x%08lx alias_mismatch=%llu "
          "heap=%s\n",
          idx, (unsigned long long)heap_size, (unsigned long)heap_hr, (unsigned long)create_hr,
          (unsigned long long)addr[0], (unsigned long long)addr[1], (unsigned long long)delta,
          (unsigned long)write_hr, (unsigned long)read_hr, (unsigned long long)alias_bad, heap_name);
   if (FAILED(heap_hr) || heap == NULL)
      snprintf(why, sizeof(why), "heap_size=%llu heap_hr=0x%08lx heap=%s", (unsigned long long)heap_size,
               (unsigned long)heap_hr, heap_name);
   else if (create_hr != S_OK)
      snprintf(why, sizeof(why), "offsets=0,65536,0,0 create_hr=0x%08lx", (unsigned long)create_hr);
   else if (addr[0] == 0 || delta != bytes)
      snprintf(why, sizeof(why), "addr0=0x%llx addr1=0x%llx delta=%llu want=%llu", (unsigned long long)addr[0],
               (unsigned long long)addr[1], (unsigned long long)delta, (unsigned long long)bytes);
   else if (FAILED(write_hr) || FAILED(read_hr))
      snprintf(why, sizeof(why), "alias_map_hr=0x%08lx alias_readmap_hr=0x%08lx", (unsigned long)write_hr,
               (unsigned long)read_hr);
   else if (alias_bad != 0)
      snprintf(why, sizeof(why), "offset=0 alias_mismatch=%llu of %llu", (unsigned long long)alias_bad,
               (unsigned long long)bytes);
   for (unsigned i = 0; i < 4; i++)
      if (r[i] != NULL)
         r[i]->lpVtbl->Release(r[i]);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_test("mem_placed", why[0] == '\0', why);
}

/* mem_resident：上传堆的 64 KiB 提交缓冲写入图样，Evict 再 MakeResident，读回
 * 内容不变。应用级驻留与逐出都经运行时的核心层回调，探针只调设备上的两个方法。 */
static void
d12p_mem_resident(unsigned idx, ID3D12Device *dev)
{
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   ID3D12Resource *res = NULL;
   ID3D12Pageable *page = NULL;
   HRESULT create_hr, write_hr = E_FAIL, read_hr = E_FAIL, evict_hr = E_FAIL, make_hr = E_FAIL;
   UINT64 bad = bytes;
   char why[256] = "";

   create_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, &res);
   if (SUCCEEDED(create_hr) && res != NULL) {
      page = (ID3D12Pageable *)(void *)res;
      write_hr = d12p_mem_write(res, bytes);
      if (SUCCEEDED(write_hr)) {
         evict_hr = dev->lpVtbl->Evict(dev, 1, &page);
         make_hr = dev->lpVtbl->MakeResident(dev, 1, &page);
         bad = d12p_mem_read_bad(res, bytes, &read_hr);
      }
   }
   printf("D12P-MEM a%u test=mem_resident bytes=%llu create_hr=0x%08lx map_hr=0x%08lx evict_hr=0x%08lx "
          "make_hr=0x%08lx readmap_hr=0x%08lx mismatch=%llu\n",
          idx, (unsigned long long)bytes, (unsigned long)create_hr, (unsigned long)write_hr,
          (unsigned long)evict_hr, (unsigned long)make_hr, (unsigned long)read_hr, (unsigned long long)bad);
   if (FAILED(create_hr) || res == NULL)
      snprintf(why, sizeof(why), "bytes=%llu create_hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)create_hr);
   else if (FAILED(write_hr))
      snprintf(why, sizeof(why), "bytes=%llu map_hr=0x%08lx", (unsigned long long)bytes, (unsigned long)write_hr);
   else if (FAILED(evict_hr))
      snprintf(why, sizeof(why), "bytes=%llu evict_hr=0x%08lx", (unsigned long long)bytes, (unsigned long)evict_hr);
   else if (FAILED(make_hr))
      snprintf(why, sizeof(why), "bytes=%llu make_hr=0x%08lx", (unsigned long long)bytes, (unsigned long)make_hr);
   else if (bad != 0)
      snprintf(why, sizeof(why), "bytes=%llu mismatch=%llu", (unsigned long long)bytes, (unsigned long long)bad);
   if (res != NULL)
      res->lpVtbl->Release(res);
   d12p_test("mem_resident", why[0] == '\0', why);
}

/* mem_budget的一段：打印一个内存段的 Budget 与 CurrentUsage，返回查询结果 */
static HRESULT
d12p_mem_budget_line(unsigned idx, IDXGIAdapter3 *ad3, const char *when, DXGI_MEMORY_SEGMENT_GROUP group,
                     const char *gname)
{
   DXGI_QUERY_VIDEO_MEMORY_INFO info;
   memset(&info, 0, sizeof(info));
   const HRESULT hr = ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, group, &info);
   printf("D12P-MEM a%u test=mem_budget when=%s group=%s budget=%llu usage=%llu hr=0x%08lx\n", idx, when,
          gname, (unsigned long long)info.Budget, (unsigned long long)info.CurrentUsage, (unsigned long)hr);
   return hr;
}

/* mem_budget：建 64 MiB 堆前后各查一次本地与非本地两段的 Budget 与 CurrentUsage。
 * 取值只打印、不判定：预算由运行时的显存管理器给出，与驱动的行为无关。 */
static void
d12p_mem_budget(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   IDXGIAdapter1 *dxgi = ctx->dxgi;
   const UINT64 bytes = 64ull << 20; /* 64 MiB */
   D3D12_HEAP_DESC hdesc;
   IDXGIAdapter3 *ad3 = NULL;
   ID3D12Heap *heap = NULL;
   HRESULT q3_hr, before_local, before_non, heap_hr, after_local = E_FAIL, after_non = E_FAIL;
   char why[256] = "";

   q3_hr = dxgi->lpVtbl->QueryInterface(dxgi, &IID_IDXGIAdapter3, (void **)&ad3);
   if (FAILED(q3_hr) || ad3 == NULL) {
      snprintf(why, sizeof(why), "IDXGIAdapter3 missing: hr=0x%08lx", (unsigned long)q3_hr);
      d12p_test("mem_budget", 0, why);
      return;
   }

   before_local = d12p_mem_budget_line(idx, ad3, "before", DXGI_MEMORY_SEGMENT_GROUP_LOCAL, "local");
   before_non = d12p_mem_budget_line(idx, ad3, "before", DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, "non_local");

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      after_local = d12p_mem_budget_line(idx, ad3, "after", DXGI_MEMORY_SEGMENT_GROUP_LOCAL, "local");
      after_non = d12p_mem_budget_line(idx, ad3, "after", DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, "non_local");
   } else {
      printf("D12P-MEM a%u test=mem_budget when=after heap_size=%llu heap_hr=0x%08lx\n", idx,
             (unsigned long long)bytes, (unsigned long)heap_hr);
   }

   if (FAILED(before_local) || FAILED(before_non))
      snprintf(why, sizeof(why), "before query failed: local=0x%08lx non_local=0x%08lx",
               (unsigned long)before_local, (unsigned long)before_non);
   else if (FAILED(heap_hr) || heap == NULL)
      snprintf(why, sizeof(why), "heap_size=%llu heap_hr=0x%08lx", (unsigned long long)bytes,
               (unsigned long)heap_hr);
   else if (FAILED(after_local) || FAILED(after_non))
      snprintf(why, sizeof(why), "after query failed: local=0x%08lx non_local=0x%08lx",
               (unsigned long)after_local, (unsigned long)after_non);

   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   ad3->lpVtbl->Release(ad3);
   d12p_test("mem_budget", why[0] == '\0', why);
}

/* ---- 紧密放置对齐的四个子测试 ----------------------------------------------
 * 特性 54 只在运行时认得紧密放置对齐（DDI 0111）时可用；运行时不认得时四项各打一行
 * SKIP，旧项的结果不受影响。 */

/* 查询特性 54：返回 CheckFeatureSupport 的结果，成功时 *tier 写出 SupportTier */
static HRESULT
d12p_mem_tight_query(ID3D12Device *dev, unsigned *tier)
{
   D3D12_FEATURE_DATA_TIGHT_ALIGNMENT data;

   memset(&data, 0, sizeof(data));
   *tier = 0;
   const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, (D3D12_FEATURE)D3D12_FEATURE_D3D12_TIGHT_ALIGNMENT,
                                                      &data, (UINT)sizeof(data));
   if (SUCCEEDED(hr))
      *tier = (unsigned)data.SupportTier;
   return hr;
}

/* 特性 54 不可用时写本项的 SKIP 行：查询失败写原因 runtime_no_feature_54 与返回值；查询成功
 * 而等级为 0 写原因 runtime_tight_alignment_tier_0 与等级（运行时不把紧密标志交给驱动，
 * 资源行为不可测；WARP 实测就是这一种）。 */
static void
d12p_mem_tight_skip(const char *name, unsigned idx, HRESULT hr, unsigned tier)
{
   if (FAILED(hr))
      printf("TEST %-12s SKIP a%u reason=runtime_no_feature_54 hr=0x%08lx\n", name, idx, (unsigned long)hr);
   else
      printf("TEST %-12s SKIP a%u reason=runtime_tight_alignment_tier_0 tier=%u\n", name, idx, tier);
   g_test_reported = 1;
}

/* 后四项的前置判断：运行时没有特性 54 或答等级 0 时写本项的 SKIP 行并返回 0 */
static int
d12p_mem_tight_ready(const char *name, unsigned idx, ID3D12Device *dev)
{
   unsigned tier = 0;
   const HRESULT hr = d12p_mem_tight_query(dev, &tier);

   if (FAILED(hr) || tier < (unsigned)D3D12_TIGHT_ALIGNMENT_TIER_1) {
      d12p_mem_tight_skip(name, idx, hr, tier);
      return 0;
   }
   return 1;
}

/* mem_tight_caps：特性 54 的 SupportTier。先打一行明细，把两方的回答分成两个字段：
 *   runtime_hr   CheckFeatureSupport 的返回值，失败表示运行时不认得特性 54（缺前提，与驱动无关）；
 *   driver_tier  运行时认得时转交的 SupportTier（运行时向驱动查能力 1089 得到），运行时不认得时写 none；
 *   sdk          探针导出的 D3D12SDKVersion（与 D12P loader 一行相同），读者据此知道要的是哪一版运行时。
 * 判据据此分开两种情形：运行时不认得判不出驱动（INVALID），运行时认得而驱动答 0 才是驱动不支持。
 * 等级为 1 及以上通过；运行时不认得或等级为 0 时本项打 SKIP 并写原因，探针不替判据决定是不是失败。 */
static void
d12p_mem_tight_caps(unsigned idx, ID3D12Device *dev)
{
   unsigned tier = 0;
   const HRESULT hr = d12p_mem_tight_query(dev, &tier);
   char driver_tier[16] = "none";

   if (SUCCEEDED(hr))
      (void)snprintf(driver_tier, sizeof(driver_tier), "%u", tier);
   printf("D12P-MEM a%u test=mem_tight_caps runtime_hr=0x%08lx driver_tier=%s sdk=%s\n", idx, (unsigned long)hr,
          driver_tier, D12P_SDK_EXPORT_TEXT);
   if (FAILED(hr) || tier < (unsigned)D3D12_TIGHT_ALIGNMENT_TIER_1) {
      d12p_mem_tight_skip("mem_tight_caps", idx, hr, tier);
      return;
   }
   d12p_test("mem_tight_caps", 1, "");
}

/* mem_tight_info：紧密缓冲的分配信息。对齐 256；数据大小等于 Width 按 256 取整，即
 * 256、256、256、512、65792。同一描述再查一次，两次逐字段相同。不紧密的同一宽度按
 * 64 KiB 取整与对齐，作为对照组。 */
static void
d12p_mem_tight_info(unsigned idx, ID3D12Device *dev)
{
   static const UINT64 widths[5] = { 1, 100, 256, 257, 65537 };
   static const UINT64 want_sizes[5] = { 256, 256, 256, 512, 65792 };
   char why[256] = "";
   int ok = 1;

   if (!d12p_mem_tight_ready("mem_tight_info", idx, dev))
      return;

   for (unsigned i = 0; i < 5; i++) {
      D3D12_RESOURCE_DESC desc;
      D3D12_RESOURCE_ALLOCATION_INFO info, again;

      d12p_buffer_desc(&desc, widths[i], D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT);
      memset(&info, 0, sizeof(info));
      memset(&again, 0, sizeof(again));
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      dev->lpVtbl->GetResourceAllocationInfo(dev, &again, 0, 1, &desc);
      printf("D12P-MEM a%u test=mem_tight_info width=%llu size=%llu align=%llu\n", idx,
             (unsigned long long)widths[i], (unsigned long long)info.SizeInBytes,
             (unsigned long long)info.Alignment);
      if (info.SizeInBytes != want_sizes[i] || info.Alignment != D12P_MEM_TIGHT_BUFFER_ALIGNMENT) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "width=%llu want size=%llu align=%u got size=%llu align=%llu",
                     (unsigned long long)widths[i], (unsigned long long)want_sizes[i],
                     D12P_MEM_TIGHT_BUFFER_ALIGNMENT, (unsigned long long)info.SizeInBytes,
                     (unsigned long long)info.Alignment);
      } else if (again.SizeInBytes != info.SizeInBytes || again.Alignment != info.Alignment) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "width=%llu second query size=%llu align=%llu, first size=%llu align=%llu",
                     (unsigned long long)widths[i], (unsigned long long)again.SizeInBytes,
                     (unsigned long long)again.Alignment, (unsigned long long)info.SizeInBytes,
                     (unsigned long long)info.Alignment);
      }
   }

   {
      D3D12_RESOURCE_DESC desc;
      D3D12_RESOURCE_ALLOCATION_INFO info;

      d12p_buffer_desc(&desc, 100, D3D12_RESOURCE_FLAG_NONE);
      memset(&info, 0, sizeof(info));
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      printf("D12P-MEM a%u test=mem_tight_info width=100 size=%llu align=%llu tight=0\n", idx,
             (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
      if (info.SizeInBytes != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT ||
          info.Alignment != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "width=100 without the flag want size=%llu align=%llu got size=%llu align=%llu",
                     (unsigned long long)D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
                     (unsigned long long)D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT,
                     (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
      }
   }
   d12p_test("mem_tight_info", ok, ok ? "" : why);
}

/* 拷贝的一步：barrier 为空时是一条 CopyBufferRegion（dst 的 dst_off 起写 src 的 src_off 起
 * bytes 字节）；barrier 非空时是该缓冲从 COPY_DEST 到 COPY_SOURCE 的转换屏障（同一张列表里
 * 先作拷贝目的、再作拷贝源的缓冲要这一步）。 */
typedef struct D12P_MEM_COPY_OP {
   ID3D12Resource *dst;
   UINT64 dst_off;
   ID3D12Resource *src;
   UINT64 src_off;
   UINT64 bytes;
   ID3D12Resource *barrier;
} D12P_MEM_COPY_OP;

/* 按 ops 录一张拷贝列表，在拷贝队列上执行，Signal 后等栅栏（5000 ms）。-mem 的拷贝一律用
 * 拷贝队列：核心级设备只有计算与拷贝队列（"Compute and copy queues only"
 * [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/core-feature-levels.md:71]），
 * 直接队列建不出来。缓冲不另写屏障时靠隐式状态提升：COMMON 的缓冲在第一次 GPU 访问
 * 时提升为 COPY_SOURCE 或 COPY_DEST，不分队列类型；列表执行完衰减回
 * COMMON [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/
 * using-resource-barriers-to-synchronize-resource-states-in-direct3d-12.md:96、102-126、
 * 140-143]。队列、分配器、列表、栅栏与事件都在本函数内建拆。返回第一个失败的步骤；
 * 5 秒内等不到完成时返回 E_FAIL 并把 *timed_out 置 1。*wait_ms 写等栅栏的毫秒数。 */
static HRESULT
d12p_mem_copy_ops(ID3D12Device *dev, const D12P_MEM_COPY_OP *ops, unsigned count, unsigned long long *wait_ms,
                  int *timed_out)
{
   ID3D12CommandQueue *queue = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *list = NULL;
   ID3D12Fence *fence = NULL;
   ID3D12CommandList *lists[1];
   HANDLE event = NULL;
   HRESULT step;

   *wait_ms = 0;
   *timed_out = 0;
   step = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &queue);
   if (FAILED(step) || queue == NULL)
      goto done;
   step = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COPY, &IID_ID3D12CommandAllocator,
                                              (void **)&alloc);
   if (FAILED(step) || alloc == NULL)
      goto done;
   step = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COPY, alloc, NULL,
                                         &IID_ID3D12GraphicsCommandList, (void **)&list);
   if (FAILED(step) || list == NULL)
      goto done;
   for (unsigned i = 0; i < count; i++) {
      if (ops[i].barrier != NULL) {
         D3D12_RESOURCE_BARRIER b;

         memset(&b, 0, sizeof(b));
         b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
         b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
         b.Transition.pResource = ops[i].barrier;
         b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
         b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
         b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
         list->lpVtbl->ResourceBarrier(list, 1, &b);
      } else {
         list->lpVtbl->CopyBufferRegion(list, ops[i].dst, ops[i].dst_off, ops[i].src, ops[i].src_off,
                                        ops[i].bytes);
      }
   }
   step = list->lpVtbl->Close(list);
   if (FAILED(step))
      goto done;
   lists[0] = (ID3D12CommandList *)list;
   queue->lpVtbl->ExecuteCommandLists(queue, 1, lists);
   step = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
   if (FAILED(step) || fence == NULL)
      goto done;
   step = queue->lpVtbl->Signal(queue, fence, 1);
   if (FAILED(step))
      goto done;
   event = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (event == NULL) {
      step = HRESULT_FROM_WIN32(GetLastError());
      goto done;
   }
   step = fence->lpVtbl->SetEventOnCompletion(fence, 1, event);
   if (FAILED(step))
      goto done;
   {
      const unsigned long long t0 = d12p_ticks();

      if (WaitForSingleObject(event, 5000) != WAIT_OBJECT_0) {
         step = E_FAIL; /* 5 秒内没有完成：按失败处理，等的时间照写 */
         *timed_out = 1;
      }
      *wait_ms = d12p_us_since(t0) / 1000ull;
   }
done:
   if (event != NULL)
      CloseHandle(event);
   if (fence != NULL)
      fence->lpVtbl->Release(fence);
   if (list != NULL)
      list->lpVtbl->Release(list);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (queue != NULL)
      queue->lpVtbl->Release(queue);
   return step;
}

/* 一次缓冲拷贝（d12p_mem_copy_ops 的一步）。等不到完成时打一行 timeout=5000。*hr_out 与
 * 返回值相同，是第一个失败的步骤。 */
static HRESULT
d12p_mem_copy(ID3D12Device *dev, ID3D12Resource *dst, UINT64 dst_off, ID3D12Resource *src,
              UINT64 src_off, UINT64 bytes, HRESULT *hr_out)
{
   D12P_MEM_COPY_OP op;
   unsigned long long wait_ms = 0;
   int timed_out = 0;

   memset(&op, 0, sizeof(op));
   op.dst = dst;
   op.dst_off = dst_off;
   op.src = src;
   op.src_off = src_off;
   op.bytes = bytes;
   *hr_out = d12p_mem_copy_ops(dev, &op, 1, &wait_ms, &timed_out);
   if (timed_out)
      printf("D12P-MEM copy timeout=5000 wait_ms=%llu\n", wait_ms);
   return *hr_out;
}

/* mem_tight_placed：64 KiB 的默认堆缓冲堆上偏移 0、256、65280 各放一块 Width=100 的紧密
 * 缓冲。默认堆不能由 CPU 映射，所以经上传缓冲写三段不同的图样、用复制队列依次拷进三块
 * 放置缓冲、再拷进回读缓冲比对。判：堆与三块缓冲都建出；三个 GPU 地址之差是 256 与
 * 65024（偏移 65280 减 256）；三段拷贝都完成；三段读回都与各自的图样一致。 */
static void
d12p_mem_tight_placed(unsigned idx, ID3D12Device *dev)
{
   static const UINT64 offsets[3] = { 0, 256, 65280 };
   const UINT64 stride = 512;  /* 上传缓冲与回读缓冲的分段，三段互不重叠 */
   const unsigned bytes = 100; /* 紧密缓冲的 Width，也是每段拷贝的字节数 */
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC desc;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed[3] = { NULL, NULL, NULL };
   ID3D12Resource *upload = NULL, *readback = NULL;
   UINT64 addr[3] = { 0, 0, 0 };
   UINT64 delta01 = 0, delta12 = 0;
   UINT64 bad[3] = { bytes, bytes, bytes };
   HRESULT heap_hr, create_hr = S_OK, upload_hr = E_FAIL, readback_hr = E_FAIL;
   HRESULT copy_hr = E_FAIL, read_hr = E_FAIL;
   unsigned long long wait_ms = 0;
   char why[256] = "";

   if (!d12p_mem_tight_ready("mem_tight_placed", idx, dev))
      return;

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = D12P_MEM_TIGHT_HEAP_SIZE;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);

   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT);
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      for (unsigned i = 0; i < 3; i++) {
         const HRESULT hr = dev->lpVtbl->CreatePlacedResource(dev, heap, offsets[i], &desc,
                                                             D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                             &IID_ID3D12Resource, (void **)&placed[i]);
         if (FAILED(hr) && create_hr == S_OK)
            create_hr = hr;
      }
      for (unsigned i = 0; i < 3; i++)
         if (placed[i] != NULL)
            addr[i] = placed[i]->lpVtbl->GetGPUVirtualAddress(placed[i]);
      if (addr[1] >= addr[0])
         delta01 = addr[1] - addr[0];
      if (addr[2] >= addr[1])
         delta12 = addr[2] - addr[1];
   }

   upload_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, 3 * stride, D3D12_RESOURCE_FLAG_NONE, &upload);
   if (SUCCEEDED(upload_hr) && upload != NULL) {
      D3D12_RANGE nothing = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      upload_hr = upload->lpVtbl->Map(upload, 0, &nothing, &p);
      if (SUCCEEDED(upload_hr) && p != NULL) {
         for (unsigned i = 0; i < 3; i++)
            d12p_mem_fill_from((unsigned char *)p + stride * i, bytes, (size_t)i * bytes);
         upload->lpVtbl->Unmap(upload, 0, NULL);
      } else if (SUCCEEDED(upload_hr)) {
         upload_hr = E_FAIL;
      }
   }

   readback_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 3 * stride, D3D12_RESOURCE_FLAG_NONE,
                                    &readback);
   if (create_hr == S_OK && SUCCEEDED(upload_hr) && SUCCEEDED(readback_hr) && placed[0] != NULL &&
       placed[1] != NULL && placed[2] != NULL && readback != NULL) {
      /* 三段往返：上传缓冲的偏移 0、512、1024 起各 bytes 字节拷进三块放置缓冲，三块先作
       * 拷贝目的（COPY_DEST），作源之前显式转到 COPY_SOURCE，再各拷到回读缓冲的同一偏移。
       * 回读缓冲由 d12p_buffer_create 建成 COPY_DEST。 */
      D12P_MEM_COPY_OP ops[9];
      int timed_out = 0;

      memset(ops, 0, sizeof(ops));
      for (unsigned i = 0; i < 3; i++) {
         ops[i].dst = placed[i];
         ops[i].src = upload;
         ops[i].src_off = stride * i;
         ops[i].bytes = bytes;
         ops[3 + i].barrier = placed[i];
         ops[6 + i].dst = readback;
         ops[6 + i].dst_off = stride * i;
         ops[6 + i].src = placed[i];
         ops[6 + i].bytes = bytes;
      }
      copy_hr = d12p_mem_copy_ops(dev, ops, 9, &wait_ms, &timed_out);
   }

   if (SUCCEEDED(copy_hr) && readback != NULL) {
      D3D12_RANGE all;
      void *p = NULL;

      all.Begin = 0;
      all.End = (SIZE_T)(3 * stride);
      read_hr = readback->lpVtbl->Map(readback, 0, &all, &p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */

         for (unsigned i = 0; i < 3; i++)
            bad[i] = d12p_mem_count_bad_from((const unsigned char *)p + stride * i, bytes, (size_t)i * bytes);
         readback->lpVtbl->Unmap(readback, 0, &none);
      } else if (SUCCEEDED(read_hr)) {
         read_hr = E_FAIL;
      }
   }

   printf("D12P-MEM a%u test=mem_tight_placed heap_size=%llu heap_hr=0x%08lx create_hr=0x%08lx "
          "addr0=0x%llx addr1=0x%llx addr2=0x%llx delta01=%llu delta12=%llu map_hr=0x%08lx "
          "copy_hr=0x%08lx wait_ms=%llu readmap_hr=0x%08lx mismatch0=%llu mismatch1=%llu mismatch2=%llu\n",
          idx, (unsigned long long)hdesc.SizeInBytes, (unsigned long)heap_hr, (unsigned long)create_hr,
          (unsigned long long)addr[0], (unsigned long long)addr[1], (unsigned long long)addr[2],
          (unsigned long long)delta01, (unsigned long long)delta12, (unsigned long)upload_hr,
          (unsigned long)copy_hr, wait_ms, (unsigned long)read_hr, (unsigned long long)bad[0],
          (unsigned long long)bad[1], (unsigned long long)bad[2]);

   if (FAILED(heap_hr) || heap == NULL)
      snprintf(why, sizeof(why), "heap_size=%llu heap_hr=0x%08lx", (unsigned long long)hdesc.SizeInBytes,
               (unsigned long)heap_hr);
   else if (create_hr != S_OK)
      snprintf(why, sizeof(why), "offsets=0,256,65280 Width=%u create_hr=0x%08lx", bytes,
               (unsigned long)create_hr);
   else if (addr[0] == 0 || delta01 != D12P_MEM_TIGHT_BUFFER_ALIGNMENT || delta12 != offsets[2] - offsets[1])
      snprintf(why, sizeof(why),
               "addr0=0x%llx addr1=0x%llx addr2=0x%llx delta01=%llu delta12=%llu want=256,%llu",
               (unsigned long long)addr[0], (unsigned long long)addr[1], (unsigned long long)addr[2],
               (unsigned long long)delta01, (unsigned long long)delta12,
               (unsigned long long)(offsets[2] - offsets[1]));
   else if (FAILED(upload_hr))
      snprintf(why, sizeof(why), "upload buffer map_hr=0x%08lx", (unsigned long)upload_hr);
   else if (FAILED(readback_hr))
      snprintf(why, sizeof(why), "readback buffer create_hr=0x%08lx", (unsigned long)readback_hr);
   else if (FAILED(copy_hr))
      snprintf(why, sizeof(why), "copy_hr=0x%08lx wait_ms=%llu", (unsigned long)copy_hr, wait_ms);
   else if (FAILED(read_hr))
      snprintf(why, sizeof(why), "readmap_hr=0x%08lx", (unsigned long)read_hr);
   else if (bad[0] + bad[1] + bad[2] != 0)
      snprintf(why, sizeof(why), "mismatch=%llu,%llu,%llu of %u", (unsigned long long)bad[0],
               (unsigned long long)bad[1], (unsigned long long)bad[2], bytes);

   for (unsigned i = 0; i < 3; i++)
      if (placed[i] != NULL)
         placed[i]->lpVtbl->Release(placed[i]);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (readback != NULL)
      readback->lpVtbl->Release(readback);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_test("mem_tight_placed", why[0] == '\0', why);
}

/* 二维纹理的资源描述：单采样、一级 mip、布局 UNKNOWN；格式、标志与 Alignment 由调用方给。
 * 布局用 UNKNOWN：规范的小资源规则只对 UNKNOWN 布局的纹理成立
 * [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ns-d3d12-d3d12_resource_desc.md:173-175]。 */
static void
d12p_mem_tex_desc(D3D12_RESOURCE_DESC *desc, UINT64 width, UINT64 height, DXGI_FORMAT format,
                  D3D12_RESOURCE_FLAGS flags, UINT64 alignment)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc->Alignment = alignment;
   desc->Width = width;
   desc->Height = height;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = 1;
   desc->Format = format;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc->Flags = flags;
}

/* mem_tight_tex：二维 64×64 R8G8B8A8_UNORM 的分配信息，四项：
 *   tight    紧密标志、Alignment=0：不带渲染目标的小纹理收紧到 4096
 *            [参考: ext-src\DirectX-Specs\d3d\D3D12TightPlacedResourceAlignment.md:58-69]；
 *   tight_rt 紧密标志加 ALLOW_RENDER_TARGET、Alignment=0：渲染目标不能按 4 KiB 放置，65536；
 *   plain    不带标志、Alignment=0：运行时取缺省，非 MSAA 纹理为 64 KiB，即 65536
 *            [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ns-d3d12-d3d12_resource_desc.md:172]；
 *   small    不带标志、应用显式填 Alignment=4096：UNKNOWN 布局、非 MSAA、不带渲染目标与深度模板
 *            的小纹理可以 4 KiB 放置，4096（同一文件第 172～178 行）。这一项是紧密规范 HLK 一条的
 *            对照："紧密不比不紧密差（含小资源特例）"
 *            [参考: ext-src\DirectX-Specs\d3d\D3D12TightPlacedResourceAlignment.md:220]。
 * 每项另判 SizeInBytes 不为 UINT64_MAX：查询失败时运行时把大小填成 UINT64_MAX，对齐不能说明
 * 结果。失败原因写首个不符一项的名字、大小与对齐。 */
static void
d12p_mem_tight_tex(unsigned idx, ID3D12Device *dev)
{
   static const struct {
      const char *item;
      D3D12_RESOURCE_FLAGS flags;
      UINT64 alignment;
      UINT64 want_align;
   } cases[4] = {
      { "tight", (D3D12_RESOURCE_FLAGS)D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT, 0, D12P_MEM_TIGHT_TEXTURE_ALIGNMENT },
      { "tight_rt",
        (D3D12_RESOURCE_FLAGS)(D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), 0,
        D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT },
      { "plain", (D3D12_RESOURCE_FLAGS)D3D12_RESOURCE_FLAG_NONE, 0, D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT },
      { "small", (D3D12_RESOURCE_FLAGS)D3D12_RESOURCE_FLAG_NONE, D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT,
        D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT },
   };
   char why[256] = "";
   int ok = 1;

   if (!d12p_mem_tight_ready("mem_tight_tex", idx, dev))
      return;

   for (unsigned i = 0; i < 4; i++) {
      D3D12_RESOURCE_DESC desc;
      D3D12_RESOURCE_ALLOCATION_INFO info;

      d12p_mem_tex_desc(&desc, 64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, cases[i].flags, cases[i].alignment);
      memset(&info, 0, sizeof(info));
      dev->lpVtbl->GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      printf("D12P-MEM a%u test=mem_tight_tex item=%s w=64 h=64 fmt=R8G8B8A8_UNORM size=%llu align=%llu\n", idx,
             cases[i].item, (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
      if (info.SizeInBytes == UINT64_MAX || info.Alignment != cases[i].want_align) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "item=%s size=%llu align=%llu want align=%llu", cases[i].item,
                     (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment,
                     (unsigned long long)cases[i].want_align);
      }
   }
   d12p_test("mem_tight_tex", ok, ok ? "" : why);
}

/* ---- GPU 上传堆、写监视堆与能力四项 ----------------------------------------
 * 四项共用一份每台设备查一次的能力（d12p_mem_caps_get）：第一项打印它，后三项按它
 * 选期望与路径。GPU 上传堆在 DDI 上没有堆类型：运行时把 GPU_UPLOAD 换成自定义堆
 * 的属性（UMA 且缓存一致时为写回，其余为写合并；内存池在 UMA 上为 L0）再交给驱动，
 * 驱动一侧只回答支持与否
 * [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:70-79]。
 * 写监视堆的后备由运行时提供：Map 交回的地址是否落在写监视的区域里由 GetWriteWatch
 * 的返回值读出，非 0 时只记录，不计失败——这是运行时一侧的做法，驱动不参与。
 */

/* 没有被执行的一步写 0xffffffff，与成功的 S_OK（0）分开 */
#define D12P_MEM_NOT_RUN 0xffffffffu
/* 没有测到的 FNV-1a */
#define D12P_MEM_FNV_UNKNOWN 0xffffffffu

/* 每台设备查一次的六项相关能力。查询失败的一项为 -1。 */
typedef struct D12P_MEM_CAPS {
   const ID3D12Device *dev; /* 查询时的设备；换成新设备后重查 */
   unsigned idx;
   int filled;
   HRESULT arch1_hr, existing_hr, o16_hr, o17_hr, o19_hr, o20_hr;
   int uma, ccuma;     /* ARCHITECTURE1：UMA、缓存一致 UMA */
   int existing;       /* EXISTING_HEAPS：Supported */
   int gpu_upload;     /* OPTIONS16：GPUUploadHeapSupported */
   int manual_track;   /* OPTIONS17：ManualWriteTrackingResourceSupported */
   int co_custom;      /* OPTIONS19：ComputeOnlyCustomHeapSupported */
   int co_write_watch; /* OPTIONS20：ComputeOnlyWriteWatchSupported */
} D12P_MEM_CAPS;

static D12P_MEM_CAPS g_mem_caps;

static void
d12p_mem_caps_query(ID3D12Device *dev, unsigned idx, D12P_MEM_CAPS *c)
{
   D3D12_FEATURE_DATA_ARCHITECTURE1 arch1;
   D3D12_FEATURE_DATA_EXISTING_HEAPS existing;
   D3D12_FEATURE_DATA_D3D12_OPTIONS16 o16;
   D3D12_FEATURE_DATA_D3D12_OPTIONS17 o17;
   D3D12_FEATURE_DATA_D3D12_OPTIONS19 o19;
   D3D12_FEATURE_DATA_D3D12_OPTIONS20 o20;

   memset(c, 0, sizeof(*c));
   c->dev = dev;
   c->idx = idx;
   c->filled = 1;
   c->uma = c->ccuma = -1;
   c->existing = c->gpu_upload = c->manual_track = -1;
   c->co_custom = c->co_write_watch = -1;

   memset(&arch1, 0, sizeof(arch1));
   arch1.NodeIndex = 0;
   c->arch1_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE1, &arch1, (UINT)sizeof(arch1));
   if (SUCCEEDED(c->arch1_hr)) {
      c->uma = arch1.UMA ? 1 : 0;
      c->ccuma = arch1.CacheCoherentUMA ? 1 : 0;
   }

   memset(&existing, 0, sizeof(existing));
   c->existing_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_EXISTING_HEAPS, &existing, (UINT)sizeof(existing));
   if (SUCCEEDED(c->existing_hr))
      c->existing = existing.Supported ? 1 : 0;

   memset(&o16, 0, sizeof(o16));
   c->o16_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS16, &o16, (UINT)sizeof(o16));
   if (SUCCEEDED(c->o16_hr))
      c->gpu_upload = o16.GPUUploadHeapSupported ? 1 : 0;

   memset(&o17, 0, sizeof(o17));
   c->o17_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS17, &o17, (UINT)sizeof(o17));
   if (SUCCEEDED(c->o17_hr))
      c->manual_track = o17.ManualWriteTrackingResourceSupported ? 1 : 0;

   memset(&o19, 0, sizeof(o19));
   c->o19_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS19, &o19, (UINT)sizeof(o19));
   if (SUCCEEDED(c->o19_hr))
      c->co_custom = o19.ComputeOnlyCustomHeapSupported ? 1 : 0;

   memset(&o20, 0, sizeof(o20));
   c->o20_hr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS20, &o20, (UINT)sizeof(o20));
   if (SUCCEEDED(c->o20_hr))
      c->co_write_watch = o20.ComputeOnlyWriteWatchSupported ? 1 : 0;
}

/* 取本设备的能力；设备或适配器换过时重查一次。同一台设备上只查一次。 */
static const D12P_MEM_CAPS *
d12p_mem_caps_get(ID3D12Device *dev, unsigned idx)
{
   if (!g_mem_caps.filled || g_mem_caps.dev != dev || g_mem_caps.idx != idx)
      d12p_mem_caps_query(dev, idx, &g_mem_caps);
   return &g_mem_caps;
}

/* 每台设备探测一次它是不是核心级设备，用建 3D 队列的返回值判：核心级设备只收计算与
 * 复制队列，3D 队列在 CreateCommandQueue 处被运行时以 E_INVALIDARG 拒绝，驱动收不到调用
 * （开发板实测，设备等级为 1_0_CORE）[参考:
 * ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:69-71]。
 * 不按适配器最高等级判：在能到 11_0 的适配器上按 1_0_CORE 建出的设备仍收 3D 队列，那里的
 * GPU 上传堆建得出来。结果与能力一样按设备缓存，同一台设备只探测一次。 */
typedef struct D12P_MEM_LEVEL {
   const ID3D12Device *dev; /* 探测时的设备；换成新设备后重探 */
   unsigned idx;
   int filled;
   int core;      /* 3D 队列建不成时为 1 */
   HRESULT queue_hr;
} D12P_MEM_LEVEL;

static D12P_MEM_LEVEL g_mem_level;

static const D12P_MEM_LEVEL *
d12p_mem_level_probe(ID3D12Device *dev, unsigned idx)
{
   if (!g_mem_level.filled || g_mem_level.dev != dev || g_mem_level.idx != idx) {
      ID3D12CommandQueue *queue = NULL;

      memset(&g_mem_level, 0, sizeof(g_mem_level));
      g_mem_level.dev = dev;
      g_mem_level.idx = idx;
      g_mem_level.filled = 1;
      g_mem_level.queue_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &queue);
      g_mem_level.core = FAILED(g_mem_level.queue_hr) || queue == NULL;
      if (queue != NULL)
         queue->lpVtbl->Release(queue);
   }
   return &g_mem_level;
}

/* 带种子的图样：第 i 个字节取 (i * 31 + seed) & 0xFF。两块内存用不同的种子，
 * 拷错块也能看出来。比对用 FNV-1a 32 位（初值 0x811C9DC5、乘数 0x01000193）：它与
 * 字节的位置有关，这种等差图样逐字节求和恒等，不能用求和比对。 */
static unsigned char
d12p_mem_pattern_seed(size_t i, unsigned seed)
{
   return (unsigned char)((i * 31u + seed) & 0xffu);
}

static void
d12p_mem_fill_seed(unsigned char *p, size_t n, unsigned seed)
{
   for (size_t i = 0; i < n; i++)
      p[i] = d12p_mem_pattern_seed(i, seed);
}

static UINT64
d12p_mem_count_bad_seed(const unsigned char *p, size_t n, unsigned seed, UINT64 *first_bad)
{
   UINT64 bad = 0;

   *first_bad = n; /* 没有不同的字节时为整块大小 */
   for (size_t i = 0; i < n; i++)
      if (p[i] != d12p_mem_pattern_seed(i, seed)) {
         if (bad == 0)
            *first_bad = i;
         bad++;
      }
   return bad;
}

static UINT32
d12p_mem_fnv32(const unsigned char *p, size_t n)
{
   UINT32 h = 0x811C9DC5u;

   for (size_t i = 0; i < n; i++) {
      h ^= p[i];
      h *= 0x01000193u;
   }
   return h;
}

/* 经映射写入种子图样；只写，解除映射时声明 CPU 写过整块 */
static HRESULT
d12p_mem_write_seed(ID3D12Resource *res, UINT64 bytes, unsigned seed)
{
   D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
   void *p = NULL;

   const HRESULT hr = res->lpVtbl->Map(res, 0, &none, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_mem_fill_seed((unsigned char *)p, (size_t)bytes, seed);
   res->lpVtbl->Unmap(res, 0, NULL);
   return S_OK;
}

/* 映射读回种子图样：返回内容的 FNV-1a，*map_hr 写映射的结果，*bad 写与图样不一致的
 * 字节数，*first_bad 写第一处不一致的偏移（没有时写整块大小）。映射失败时 FNV 写
 * "没有测到"，不一致数写整块，第一处写 0（从起点算起）。 */
static UINT32
d12p_mem_read_seed_fnv(ID3D12Resource *res, UINT64 bytes, unsigned seed, HRESULT *map_hr, UINT64 *bad,
                       UINT64 *first_bad)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   *map_hr = res->lpVtbl->Map(res, 0, &all, &p);
   if (FAILED(*map_hr) || p == NULL) {
      *bad = bytes;
      *first_bad = 0;
      return D12P_MEM_FNV_UNKNOWN;
   }
   *bad = d12p_mem_count_bad_seed((const unsigned char *)p, (size_t)bytes, seed, first_bad);
   const UINT32 fnv = d12p_mem_fnv32((const unsigned char *)p, (size_t)bytes);
   res->lpVtbl->Unmap(res, 0, &none);
   return fnv;
}

/* mem_heap_caps：六项相关能力，每项打印查询的返回值与字段，查询失败的一项字段为 -1。
 * EXISTING_HEAPS 决定已有系统内存堆能不能打开；OPTIONS16 决定 GPU 上传堆能不能建；
 * OPTIONS17 决定手动写入跟踪的标志收不收；OPTIONS19 与 OPTIONS20 是运行时在核心级
 * 设备上放不放自定义堆与写监视堆的依据。ARCHITECTURE1 是后三项选期望的依据，
 * 查询成功即通过，其余五项只打印。 */
static void
d12p_mem_heap_caps(unsigned idx, ID3D12Device *dev)
{
   const D12P_MEM_CAPS *c = d12p_mem_caps_get(dev, idx);
   char why[128] = "";

   printf("D12P-MEM a%u test=mem_heap_caps arch1_hr=0x%08lx uma=%d ccuma=%d existing_hr=0x%08lx "
          "existing=%d o16_hr=0x%08lx gpu_upload=%d o17_hr=0x%08lx manual_track=%d o19_hr=0x%08lx "
          "co_custom=%d o20_hr=0x%08lx co_write_watch=%d\n",
          idx, (unsigned long)c->arch1_hr, c->uma, c->ccuma, (unsigned long)c->existing_hr, c->existing,
          (unsigned long)c->o16_hr, c->gpu_upload, (unsigned long)c->o17_hr, c->manual_track,
          (unsigned long)c->o19_hr, c->co_custom, (unsigned long)c->o20_hr, c->co_write_watch);
   if (FAILED(c->arch1_hr))
      snprintf(why, sizeof(why), "D3D12_FEATURE_ARCHITECTURE1 NodeIndex=0 hr=0x%08lx",
               (unsigned long)c->arch1_hr);
   d12p_test("mem_heap_caps", SUCCEEDED(c->arch1_hr), why);
}

/* mem_gpu_upload：按 ARCHITECTURE1 换算该设备上 GPU_UPLOAD 的堆属性并与
 * GetCustomHeapProperties 的返回值比对；支持时建 64 KiB 的 GPU 上传缓冲，CPU 经映射
 * 写、GPU 拷进回读缓冲比对，再由上传缓冲拷进 GPU 上传缓冲、CPU 经映射读回比对。
 * 不支持时建一次核对运行时拒绝。另建一个带共享标志的同类堆，只打印返回值：
 * 规范写明 GPU 上传堆不收共享标志。
 * 判定用的缓冲在适配器最高只到核心级时不带 ALLOW_UNORDERED_ACCESS：核心级只规定
 * "UAV/CBV descriptors can only be made on resources from default heaps"
 * [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/core-feature-levels.md:57]，
 * 没有写带该标志在非默认堆上建资源是否被拒；开发板实测运行时对带标志的一次回
 * 0x80070057 且请求没有到驱动。带标志的一次另建、只打印 hr（judged=0
 * reason=core_level_uav）。其余适配器照旧带该标志建判定用的缓冲。
 * 判定用的缓冲仍建不出、而本设备是核心级设备（建 3D 队列被拒）时打 SKIP 不判
 * （reason=core_feature_level_no_custom_heap）：运行时在调用驱动之前拒绝，返回值不反映
 * 驱动。同一核心级设备上的自定义 L0 堆与已有内存堆都能建成（开发板实测）。 */
static void
d12p_mem_gpu_upload(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_MEM_CAPS *caps = d12p_mem_caps_get(dev, idx);
   const D12P_MEM_LEVEL *level = NULL;
   const int core = d12p_caps_core_only(&ctx->caps);
   const D3D12_RESOURCE_FLAGS judged_flags = core ? D3D12_RESOURCE_FLAG_NONE
                                                  : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
   const UINT64 bytes = 64ull * 1024ull;
   const UINT32 want_a = 0x37929dc5u; /* 种子 0xC3 的 64 KiB FNV-1a */
   const UINT32 want_b = 0x83d09dc5u; /* 种子 0x5A 的 64 KiB FNV-1a */
   const int supported = caps->gpu_upload;
   D3D12_HEAP_PROPERTIES props;
   D3D12_HEAP_DESC hdesc;
   ID3D12Resource *gu = NULL, *readback = NULL, *upload = NULL;
   ID3D12Heap *shared_heap = NULL;
   HRESULT create_hr = E_FAIL, shared_hr = E_FAIL;
   HRESULT write_a_hr = E_FAIL, readback_hr = E_FAIL, copy_a_hr = E_FAIL, map_a_hr = E_FAIL;
   HRESULT upload_hr = E_FAIL, write_b_hr = E_FAIL, copy_b_hr = E_FAIL, map_b_hr = E_FAIL;
   HRESULT copy_step = E_FAIL;
   UINT32 fnv_a = D12P_MEM_FNV_UNKNOWN, fnv_b = D12P_MEM_FNV_UNKNOWN;
   UINT64 bad_a = 0, bad_b = 0;
   UINT64 first_a = 0, first_b = 0;
   int props_cpu, props_pool, expect_cpu = -1, expect_pool = -1, props_ok = 1;
   int ok = 1, core_skip = 0;
   char skip[64] = "";
   char why[512] = "";

   /* 换算表：UMA 且缓存一致时为写回，否则写合并；内存池在 UMA 上恒为 L0，非 UMA 是 L1 */
   if (SUCCEEDED(caps->arch1_hr)) {
      if (caps->uma == 0) {
         expect_cpu = (int)D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
         expect_pool = (int)D3D12_MEMORY_POOL_L1;
      } else if (caps->ccuma == 1) {
         expect_cpu = (int)D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
         expect_pool = (int)D3D12_MEMORY_POOL_L0;
      } else {
         expect_cpu = (int)D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
         expect_pool = (int)D3D12_MEMORY_POOL_L0;
      }
   }

   memset(&props, 0, sizeof(props));
   dev->lpVtbl->GetCustomHeapProperties(dev, &props, 0, D3D12_HEAP_TYPE_GPU_UPLOAD);
   props_cpu = (int)props.CPUPageProperty;
   props_pool = (int)props.MemoryPoolPreference;

   if (expect_cpu >= 0 && (props_cpu != expect_cpu || props_pool != expect_pool)) {
      props_ok = 0;
      ok = 0;
      snprintf(why, sizeof(why), "GPU_UPLOAD props cpu=%d pool=%d want cpu=%d pool=%d (uma=%d ccuma=%d)",
               props_cpu, props_pool, expect_cpu, expect_pool, caps->uma, caps->ccuma);
   }

   create_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_GPU_UPLOAD, bytes, judged_flags, &gu);
   if (core) {
      ID3D12Resource *uav = NULL;
      const HRESULT uav_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_GPU_UPLOAD, bytes,
                                                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav);

      printf("D12P-MEM a%u test=mem_gpu_upload heap=gpu_upload bytes=%llu flags=0x%x create_hr=0x%08lx "
             "judged=0 reason=core_level_uav\n",
             idx, (unsigned long long)bytes, (unsigned)D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
             (unsigned long)uav_hr);
      if (uav != NULL)
         uav->lpVtbl->Release(uav);
   }
   if (supported == 1 && SUCCEEDED(create_hr) && gu != NULL) {
      /* CPU 经映射写，GPU 拷进回读缓冲 */
      write_a_hr = d12p_mem_write_seed(gu, bytes, 0xC3u);
      if (SUCCEEDED(write_a_hr))
         readback_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE,
                                          &readback);
      if (SUCCEEDED(readback_hr) && readback != NULL)
         copy_a_hr = d12p_mem_copy(dev, readback, 0, gu, 0, bytes, &copy_step);
      if (SUCCEEDED(copy_a_hr))
         fnv_a = d12p_mem_read_seed_fnv(readback, bytes, 0xC3u, &map_a_hr, &bad_a, &first_a);
      /* 上传缓冲写，GPU 拷进 GPU 上传缓冲，CPU 经映射读回 */
      upload_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, &upload);
      if (SUCCEEDED(upload_hr) && upload != NULL)
         write_b_hr = d12p_mem_write_seed(upload, bytes, 0x5Au);
      if (SUCCEEDED(write_b_hr))
         copy_b_hr = d12p_mem_copy(dev, gu, 0, upload, 0, bytes, &copy_step);
      if (SUCCEEDED(copy_b_hr))
         fnv_b = d12p_mem_read_seed_fnv(gu, bytes, 0x5Au, &map_b_hr, &bad_b, &first_b);
   }

   /* 判定：先报第一个不满足的步骤 */
   if (supported == 1 && props_ok) {
      if (FAILED(create_hr) || gu == NULL) {
         /* 核心级设备上运行时在调用驱动之前以 E_INVALIDARG 拒绝 GPU_UPLOAD 堆的 64 KiB
          * 缓冲（判定用的缓冲已按上面的规则去掉无序访问标志仍被拒时）；返回值不反映驱动，
          * 记 SKIP 不判
          * [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:40-42] */
         level = d12p_mem_level_probe(dev, idx);
         if (level->core)
            core_skip = 1, snprintf(skip, sizeof(skip), " skipped=core_feature_level_no_custom_heap");
         else
            ok = 0, snprintf(why, sizeof(why), "64 KiB GPU_UPLOAD buffer create_hr=0x%08lx",
                             (unsigned long)create_hr);
      } else if (FAILED(write_a_hr))
         ok = 0, snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)write_a_hr);
      else if (FAILED(readback_hr) || readback == NULL)
         ok = 0, snprintf(why, sizeof(why), "readback buffer create_hr=0x%08lx", (unsigned long)readback_hr);
      else if (FAILED(copy_a_hr))
         ok = 0, snprintf(why, sizeof(why), "copy gpu_upload->readback driver step hr=0x%08lx",
                         (unsigned long)copy_a_hr);
      else if (FAILED(map_a_hr))
         ok = 0, snprintf(why, sizeof(why), "readback readmap_hr=0x%08lx", (unsigned long)map_a_hr);
      else if (fnv_a != want_a || bad_a != 0)
         ok = 0, snprintf(why, sizeof(why),
                          "cpu_to_gpu fnv=0x%08x want 0x%08x mismatch=%llu first_bad=%llu",
                          (unsigned)fnv_a, (unsigned)want_a, (unsigned long long)bad_a,
                          (unsigned long long)first_a);
      else if (FAILED(upload_hr) || upload == NULL)
         ok = 0, snprintf(why, sizeof(why), "upload buffer create_hr=0x%08lx", (unsigned long)upload_hr);
      else if (FAILED(write_b_hr))
         ok = 0, snprintf(why, sizeof(why), "upload map_hr=0x%08lx", (unsigned long)write_b_hr);
      else if (FAILED(copy_b_hr))
         ok = 0, snprintf(why, sizeof(why), "copy upload->gpu_upload driver step hr=0x%08lx",
                         (unsigned long)copy_b_hr);
      else if (FAILED(map_b_hr))
         ok = 0, snprintf(why, sizeof(why), "gpu_upload map_hr=0x%08lx", (unsigned long)map_b_hr);
      else if (fnv_b != want_b || bad_b != 0)
         ok = 0, snprintf(why, sizeof(why),
                          "gpu_to_cpu fnv=0x%08x want 0x%08x mismatch=%llu first_bad=%llu",
                          (unsigned)fnv_b, (unsigned)want_b, (unsigned long long)bad_b,
                          (unsigned long long)first_b);
   } else if (supported == 0) {
      /* 不支持时规范要求建堆失败 */
      if (!FAILED(create_hr) || gu != NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "supported=0 but 64 KiB GPU_UPLOAD buffer create_hr=0x%08lx",
                  (unsigned long)create_hr);
      }
      snprintf(skip, sizeof(skip), " skipped=not_supported");
   } else if (supported == -1) {
      /* OPTIONS16 查询失败：建一次只打印，不判支持与否 */
      snprintf(skip, sizeof(skip), " skipped=unknown_gpu_upload");
   } else {
      /* supported == 1 而堆属性与换算不符：上面的换算一项已按失败写出两项取值与期望，
       * 不写跳过原因 */
   }

   /* 共享标志：规范写明 GPU 上传堆不收，只记录返回值 */
   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_GPU_UPLOAD;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = (D3D12_HEAP_FLAGS)(D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS | D3D12_HEAP_FLAG_SHARED);
   shared_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&shared_heap);

   printf("D12P-MEM a%u test=mem_gpu_upload props_cpu=%d props_pool=%d expect_cpu=%d expect_pool=%d "
          "supported=%d flags=0x%x create_hr=0x%08lx cpu_to_gpu_fnv=0x%08x gpu_to_cpu_fnv=0x%08x mismatch=%llu "
          "shared_hr=0x%08lx%s\n",
          idx, props_cpu, props_pool, expect_cpu, expect_pool, supported, (unsigned)judged_flags,
          (unsigned long)create_hr,
          (unsigned)fnv_a, (unsigned)fnv_b, (unsigned long long)(bad_a + bad_b), (unsigned long)shared_hr,
          skip);

   if (gu != NULL)
      gu->lpVtbl->Release(gu);
   if (readback != NULL)
      readback->lpVtbl->Release(readback);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (shared_heap != NULL)
      shared_heap->lpVtbl->Release(shared_heap);
   if (core_skip) {
      char reason[192];

      snprintf(reason, sizeof(reason),
               "core_feature_level_no_custom_heap direct_queue_hr=0x%08lx "
               "object=CreateCommittedResource field=HeapType value=GPU_UPLOAD create_hr=0x%08lx",
               (unsigned long)level->queue_hr, (unsigned long)create_hr);
      d12p_test_skip("mem_gpu_upload", idx, reason);
   } else {
      d12p_test("mem_gpu_upload", ok, why);
   }
}

/* 放置缓冲的初始状态按堆类型取，与 d12p_buffer_create 的规则相同：上传堆只接受
 * GENERIC_READ，回读堆只接受 COPY_DEST，其余从 COMMON 开始。 */
static D3D12_RESOURCE_STATES
d12p_mem_init_state(D3D12_HEAP_TYPE type)
{
   switch (type) {
   case D3D12_HEAP_TYPE_UPLOAD:
      return D3D12_RESOURCE_STATE_GENERIC_READ;
   case D3D12_HEAP_TYPE_READBACK:
      return D3D12_RESOURCE_STATE_COPY_DEST;
   default:
      return D3D12_RESOURCE_STATE_COMMON;
   }
}

/* 写监视的堆。前四种必测，GPU 上传堆一种只在 OPTIONS16 报支持时测。标志为
 * ALLOW_ONLY_BUFFERS 与 ALLOW_WRITE_WATCH（0x2c0）。 */
typedef struct D12P_MEM_WWKIND {
   const char *name;
   D3D12_HEAP_TYPE type;
   D3D12_CPU_PAGE_PROPERTY cpu;
   D3D12_MEMORY_POOL pool;
   int gpu_upload_only;
} D12P_MEM_WWKIND;

static const D12P_MEM_WWKIND d12p_mem_ww_kinds[5] = {
   { "upload", D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0 },
   { "readback", D3D12_HEAP_TYPE_READBACK, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0 },
   { "custom_wc", D3D12_HEAP_TYPE_CUSTOM, D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE, D3D12_MEMORY_POOL_L0, 0 },
   { "custom_wb", D3D12_HEAP_TYPE_CUSTOM, D3D12_CPU_PAGE_PROPERTY_WRITE_BACK, D3D12_MEMORY_POOL_L0, 0 },
   { "gpu_upload", D3D12_HEAP_TYPE_GPU_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1 },
};

/* 写监视的一种堆：建 64 KiB 的堆，偏移 0 放一个 64 KiB 缓冲，核对 GetWriteWatch 报告
 * 的页（写第 0、5、15 页各一个字节，期望 3 页、页大小 4096、偏移 0x0/0x5000/0xf000，
 * 复位后为 0），再做一次数据核对（种子 0x5A，FNV-1a 期望 0x83d09dc5；回读堆一种改为
 * 从上传缓冲拷进它、映射读回）。
 * judged=1 表示这一行参与判定。无法创建堆的种类 judged=0，只打印建堆的返回值：运行时
 * 凭什么拒绝还没有文档，结果由开发板上读出。GetWriteWatch 返回非 0 时页的结果只记录
 * （Map 交回的地址不在写监视的区域，见文件头）。 */
static void
d12p_mem_ww_kind(unsigned idx, ID3D12Device *dev, const D12P_MEM_WWKIND *kind, int *ok, char *why,
                 size_t whysz)
{
   const UINT64 bytes = 64ull * 1024ull;
   const UINT32 want_fnv = 0x83d09dc5u; /* 种子 0x5A 的 64 KiB FNV-1a */
   const D3D12_HEAP_FLAGS hflags =
       (D3D12_HEAP_FLAGS)(D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS | D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH);
   const unsigned char marks[3] = { 0x11, 0x22, 0x33 };
   const SIZE_T page_off[3] = { 0, 5u * 4096u, 15u * 4096u };
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC rdesc;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *res = NULL, *readback = NULL, *upload = NULL;
   void *p = NULL;
   PVOID addrs[16];
   ULONG_PTR count = 16, count2 = 16;
   DWORD gran = 0;
   UINT ret, ret2;
   int ww_ret = -1, ww_err = 0, ww_count = -1, ww_gran = -1, reset_count = -1, ww_ok = 1;
   int judged, mapped, row_ok = 1;
   const unsigned char *base = NULL; /* 映射交回的地址；解除映射后仍用它算偏移 */
   HRESULT create_hr, place_hr = (HRESULT)D12P_MEM_NOT_RUN, map_hr = (HRESULT)D12P_MEM_NOT_RUN;
   HRESULT data_buf_hr = E_FAIL, data_write_hr = E_FAIL, data_copy_hr = E_FAIL, data_map_hr = E_FAIL;
   HRESULT copy_step = E_FAIL;
   UINT32 data_fnv = D12P_MEM_FNV_UNKNOWN;
   UINT64 data_bad = 0, data_first = 0;
   char offsets[160] = "-";
   char row_why[256] = "";

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = kind->type;
   hdesc.Properties.CPUPageProperty = kind->cpu;
   hdesc.Properties.MemoryPoolPreference = kind->pool;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = hflags;
   create_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   judged = SUCCEEDED(create_hr) && heap != NULL;

   if (judged) {
      d12p_buffer_desc(&rdesc, bytes, D3D12_RESOURCE_FLAG_NONE);
      place_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &rdesc, d12p_mem_init_state(kind->type), NULL,
                                                   &IID_ID3D12Resource, (void **)&res);
      if (SUCCEEDED(place_hr) && res != NULL) {
         D3D12_RANGE none = { 0, 0 }; /* 只写：后面的页检查与图样都由 CPU 写 */

         map_hr = res->lpVtbl->Map(res, 0, &none, &p);
      }
      mapped = SUCCEEDED(map_hr) && p != NULL;

      if (mapped) {
         base = (const unsigned char *)p;
         /* 先复位，再写三页各一个字节；页由系统按写监视记录 */
         ResetWriteWatch(p, (SIZE_T)bytes);
         for (unsigned i = 0; i < 3; i++)
            ((unsigned char *)p)[page_off[i]] = marks[i];
         memset(addrs, 0, sizeof(addrs));
         count = 16;
         gran = 0;
         ret = GetWriteWatch(0, p, (SIZE_T)bytes, addrs, &count, &gran);
         ww_ret = (int)ret;
         if (ret == 0) {
            ww_count = (int)count;
            ww_gran = (int)gran;
            /* 期望正好三页、页大小 4096、偏移是写过的三页（按升序） */
            if (count != 3 || gran != 4096) {
               ww_ok = 0;
            } else {
               size_t used = 0;

               offsets[0] = '\0';
               for (unsigned i = 0; i < (unsigned)count; i++) {
                  const SIZE_T delta = (SIZE_T)((const unsigned char *)addrs[i] - base);

                  if (delta != page_off[i])
                     ww_ok = 0;
                  used += (size_t)snprintf(offsets + used, sizeof(offsets) - used, "%s0x%llx",
                                           i ? "," : "", (unsigned long long)delta);
               }
            }
         } else {
            /* 地址不在写监视的区域：写出系统的错误码，页的结果只记录 */
            ww_err = (int)GetLastError();
            ww_count = 0;
            ww_gran = 0;
            ww_ok = 0;
         }

         /* 复位后再查一次，期望没有页 */
         ResetWriteWatch(p, (SIZE_T)bytes);
         memset(addrs, 0, sizeof(addrs));
         count2 = 16;
         gran = 0;
         ret2 = GetWriteWatch(0, p, (SIZE_T)bytes, addrs, &count2, &gran);
         if (ret2 == 0)
            reset_count = (int)count2;

         /* 数据核对：回读堆不能作拷入的来源，改为从上传缓冲拷进它再映射读回 */
         if (kind->type == D3D12_HEAP_TYPE_READBACK) {
            res->lpVtbl->Unmap(res, 0, NULL);
            p = NULL;
            data_buf_hr =
                d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, &upload);
            if (SUCCEEDED(data_buf_hr) && upload != NULL) {
               data_write_hr = d12p_mem_write_seed(upload, bytes, 0x5Au);
               if (SUCCEEDED(data_write_hr))
                  data_copy_hr = d12p_mem_copy(dev, res, 0, upload, 0, bytes, &copy_step);
               if (SUCCEEDED(data_copy_hr))
                  data_fnv = d12p_mem_read_seed_fnv(res, bytes, 0x5Au, &data_map_hr, &data_bad, &data_first);
            }
         } else {
            d12p_mem_fill_seed((unsigned char *)p, (size_t)bytes, 0x5Au);
            res->lpVtbl->Unmap(res, 0, NULL);
            p = NULL;
            data_buf_hr =
                d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &readback);
            if (SUCCEEDED(data_buf_hr) && readback != NULL) {
               data_copy_hr = d12p_mem_copy(dev, readback, 0, res, 0, bytes, &copy_step);
               if (SUCCEEDED(data_copy_hr))
                  data_fnv = d12p_mem_read_seed_fnv(readback, bytes, 0x5Au, &data_map_hr, &data_bad, &data_first);
            }
         }
      }

      if (FAILED(place_hr) || res == NULL)
         row_ok = 0, snprintf(row_why, sizeof(row_why), "heap=%s offset=0 place_hr=0x%08lx", kind->name,
                              (unsigned long)place_hr);
      else if (!mapped)
         row_ok = 0, snprintf(row_why, sizeof(row_why), "heap=%s map_hr=0x%08lx", kind->name,
                              (unsigned long)map_hr);
      else if (ww_ret == 0 && (!ww_ok || reset_count != 0))
         row_ok = 0, snprintf(row_why, sizeof(row_why),
                              "heap=%s write watch count=%d gran=%d reset_count=%d offsets=%s", kind->name,
                              ww_count, ww_gran, reset_count, offsets);
      else if (FAILED(data_buf_hr))
         row_ok = 0, snprintf(row_why, sizeof(row_why), "heap=%s data buffer create_hr=0x%08lx", kind->name,
                              (unsigned long)data_buf_hr);
      else if (FAILED(data_copy_hr))
         row_ok = 0, snprintf(row_why, sizeof(row_why), "heap=%s data copy driver step hr=0x%08lx", kind->name,
                              (unsigned long)data_copy_hr);
      else if (FAILED(data_map_hr))
         row_ok = 0, snprintf(row_why, sizeof(row_why), "heap=%s data readmap_hr=0x%08lx", kind->name,
                              (unsigned long)data_map_hr);
      else if (data_fnv != want_fnv || data_bad != 0)
         row_ok = 0, snprintf(row_why, sizeof(row_why),
                              "heap=%s data_fnv=0x%08x want 0x%08x mismatch=%llu first_bad=%llu",
                              kind->name, (unsigned)data_fnv, (unsigned)want_fnv,
                              (unsigned long long)data_bad, (unsigned long long)data_first);
   }

   printf("D12P-MEM a%u test=mem_write_watch heap=%s flags=0x%x create_hr=0x%08lx place_hr=0x%08lx "
          "map_hr=0x%08lx ww_ret=%d ww_err=%d count=%d gran=%d offsets=%s reset_count=%d data_fnv=0x%08x "
          "judged=%d\n",
          idx, kind->name, (unsigned)hflags, (unsigned long)create_hr, (unsigned long)place_hr,
          (unsigned long)map_hr, ww_ret, ww_err, ww_count, ww_gran, offsets, reset_count, (unsigned)data_fnv,
          judged);

   if (row_ok == 0 && *ok != 0)
      snprintf(why, whysz, "%s", row_why);
   if (row_ok == 0)
      *ok = 0;

   if (readback != NULL)
      readback->lpVtbl->Release(readback);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (res != NULL) {
      if (p != NULL)
         res->lpVtbl->Unmap(res, 0, NULL);
      res->lpVtbl->Release(res);
   }
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* mem_write_watch：默认堆带着写监视标志建一次，期望被拒绝（规范写明该标志不能与
 * D3D12_HEAP_TYPE_DEFAULT 组合）；再按 d12p_mem_ww_kinds 依次建五种 CPU 可见的堆并
 * 核对。非默认堆无法创建只打印、不计失败：运行时凭什么拒绝还没有文档，由开发板上的
 * 结果读出。 */
static void
d12p_mem_write_watch(unsigned idx, ID3D12Device *dev)
{
   const D12P_MEM_CAPS *caps = d12p_mem_caps_get(dev, idx);
   const UINT64 bytes = 64ull * 1024ull;
   const D3D12_HEAP_FLAGS hflags =
       (D3D12_HEAP_FLAGS)(D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS | D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH);
   D3D12_HEAP_DESC hdesc;
   ID3D12Heap *heap = NULL;
   HRESULT hr;
   int ok = 1;
   char why[512] = "";

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = hflags;
   hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   printf("D12P-MEM a%u test=mem_write_watch heap=default flags=0x%x create_hr=0x%08lx place_hr=0x%08lx "
          "map_hr=0x%08lx ww_ret=-1 ww_err=0 count=-1 gran=-1 offsets=- reset_count=-1 data_fnv=0x%08x "
          "judged=1\n",
          idx, (unsigned)hflags, (unsigned long)hr, (unsigned long)D12P_MEM_NOT_RUN,
          (unsigned long)D12P_MEM_NOT_RUN, (unsigned)D12P_MEM_FNV_UNKNOWN);
   if (!FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap=default flags=0x%x create_hr=0x%08lx, want failure", (unsigned)hflags,
               (unsigned long)hr);
   }
   if (heap != NULL)
      heap->lpVtbl->Release(heap);

   for (unsigned k = 0; k < 5; k++) {
      if (d12p_mem_ww_kinds[k].gpu_upload_only && caps->gpu_upload != 1)
         continue;
      d12p_mem_ww_kind(idx, dev, &d12p_mem_ww_kinds[k], &ok, why, sizeof(why));
   }
   d12p_test("mem_write_watch", ok, why);
}

/* mem_manual_track：手动写入跟踪的标志只在 ManualWriteTrackingResourceSupported
 * （OPTIONS17）为真时可用，缺省为假、由 PIX 一类工具改写。为假时建一次 64 KiB 的
 * 上传堆并期望被拒绝；为真或查询失败时只打印。 */
static void
d12p_mem_manual_track(unsigned idx, ID3D12Device *dev)
{
   const D12P_MEM_CAPS *caps = d12p_mem_caps_get(dev, idx);
   const UINT64 bytes = 64ull * 1024ull;
   const D3D12_HEAP_FLAGS hflags = (D3D12_HEAP_FLAGS)(D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS |
                                                      D3D12_HEAP_FLAG_TOOLS_USE_MANUAL_WRITE_TRACKING);
   const int manual_track = caps->manual_track;
   const int judged = manual_track == 0;
   D3D12_HEAP_DESC hdesc;
   ID3D12Heap *heap = NULL;
   HRESULT hr;
   char why[128] = "";

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = bytes;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_UPLOAD;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = hflags;
   hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   printf("D12P-MEM a%u test=mem_manual_track manual_track=%d flags=0x%x create_hr=0x%08lx judged=%d\n", idx,
          manual_track, (unsigned)hflags, (unsigned long)hr, judged);
   if (judged && !FAILED(hr))
      snprintf(why, sizeof(why), "manual_track=0 but flags=0x%x create_hr=0x%08lx, want failure",
               (unsigned)hflags, (unsigned long)hr);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_test("mem_manual_track", why[0] == '\0', why);
}

/* ---- 已有系统内存的堆：三种来源 ----------------------------------------------
 * 运行时经 KMT 的 EXISTINGHEAP 标准分配建堆，再以 pfnOpenHeapAndResource 交给驱动
 * （路径见 docs/d3d12/integration/dred/design.md 的"已有堆在用户态驱动里的路径"）。
 * 应用提供内存的三种方式各测一次，用来分辨两种原因：三个来源的 GPU 写入都落不到应用
 * 的地址上、而经 Map 读回是 GPU 写的内容，说明后备不是应用的这块内存；只有写回缓存的
 * 两种对不上、写合并一种对得上，说明是 CPU 缓存与 GPU 不一致。探针打印这两项事实与
 * 判定。
 */

/* 内存区域的字节数与每一段的字节数：两段各放一个 64 KiB 放置缓冲 */
#define D12P_MEM_EXIST_BYTES (128ull * 1024ull)
#define D12P_MEM_EXIST_CHUNK (64ull * 1024ull)

/* 打开后的堆描述，取值取自 WARP 上的原生运行时实测：Type=4（CUSTOM）、
 * MemoryPoolPreference=1（L0）、Flags=0x421（SHARED | SHARED_CROSS_ADAPTER |
 * ALLOW_SHADER_ATOMICS）、SizeInBytes 等于整段区域；CPUPageProperty 跟随来源内存的
 * 保护属性，写回缓存与文件映射为 3（WRITE_BACK）、写合并为 2（WRITE_COMBINE）。
 * vkd3d-proton 是运行时的替代实现，它给这种堆的描述是 Type=4、CPUPageProperty=3、
 * MemoryPoolPreference=1、Flags=0xe1（ALLOW_ONLY_BUFFERS | SHARED |
 * SHARED_CROSS_ADAPTER）
 * [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:7569-7578]。
 * 与它不同之处：Flags 上原生运行时把打开的堆标成共享、跨适配器并允许着色器原子操作，
 * 不声明只放缓冲；写合并来源的 CPUPageProperty 原生运行时报 2 而不是 3。探针按运行时
 * 实际给出的值判定：堆由运行时创建并交给驱动，驱动看到的就是这个描述。 */
#define D12P_MEM_EXIST_DESC_TYPE 4          /* D3D12_HEAP_TYPE_CUSTOM */
#define D12P_MEM_EXIST_DESC_CPU_WB 3        /* D3D12_CPU_PAGE_PROPERTY_WRITE_BACK */
#define D12P_MEM_EXIST_DESC_CPU_WC 2        /* D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE */
#define D12P_MEM_EXIST_DESC_POOL 1          /* D3D12_MEMORY_POOL_L0 */
#define D12P_MEM_EXIST_DESC_FLAGS 0x421ul   /* SHARED | SHARED_CROSS_ADAPTER | ALLOW_SHADER_ATOMICS */

/* 两段种子的比对：p 的前后各 chunk 字节分别按 seed0、seed1 的图样检查，返回总的不
 * 一致字节数；*first_bad 写第一处不一致的偏移（两段都一致时写 UINT64_MAX），同时写
 * 出两段内容的 FNV-1a。 */
static UINT64
d12p_mem_two_fnv(const unsigned char *p, size_t chunk, unsigned seed0, unsigned seed1, UINT32 *fnv0,
                 UINT32 *fnv1, UINT64 *first_bad)
{
   UINT64 b0, b1, f0, f1;

   b0 = d12p_mem_count_bad_seed(p, chunk, seed0, &f0);
   b1 = d12p_mem_count_bad_seed(p + chunk, chunk, seed1, &f1);
   *fnv0 = d12p_mem_fnv32(p, chunk);
   *fnv1 = d12p_mem_fnv32(p + chunk, chunk);
   if (b0 != 0)
      *first_bad = f0;
   else if (b1 != 0)
      *first_bad = (UINT64)chunk + f1;
   else
      *first_bad = UINT64_MAX;
   return b0 + b1;
}

/* 内存的来源。三者的打开入口与保护属性不同，后面各步相同。 */
typedef enum D12P_MEM_EXIST_KIND {
   D12P_MEM_EXIST_WB,  /* VirtualAlloc，PAGE_READWRITE */
   D12P_MEM_EXIST_WC,  /* VirtualAlloc，PAGE_READWRITE | PAGE_WRITECOMBINE */
   D12P_MEM_EXIST_MAP, /* 匿名文件映射（CreateFileMappingW 加 MapViewOfFile） */
} D12P_MEM_EXIST_KIND;

/* 一个已有内存堆的子测试，三个来源共用这一段代码：
 *   1. 取内存，打开之前应用经自己的地址把前 64 KiB 写成种子 0x11、后 64 KiB 写成
 *      种子 0x12（64 KiB 的 FNV-1a 依次为 0x22389dc5、0x0b789dc5）；
 *   2. 打开堆、打印描述；
 *   3. 偏移 0 与 64 KiB 各放一个带 ALLOW_CROSS_ADAPTER 的 64 KiB 放置缓冲，另试一个
 *      不带该标志的放置缓冲，只打印返回值；
 *   4. GPU 读：两个放置缓冲各拷进同一回读缓冲的两段，映射读回比对 0x22389dc5 与
 *      0x0b789dc5；
 *   5. GPU 写：两块 64 KiB 上传缓冲各写种子 0x5A、0x5B（FNV-1a 0x83d09dc5、
 *      0x41f29dc5），各拷进一个放置缓冲，完成后经应用的地址比对；
 *   6. 映射偏移 0 的放置缓冲，比对 0x83d09dc5 并打印映射指针是否等于应用的地址；
 *   7. 释放两个放置缓冲、堆与应用的内存，堆释放之后经应用的地址读一个字节。
 * 判定：打开成功、两个放置缓冲建成、GPU 读与 GPU 写都一致。写合并内存打不开时只打印
 * 返回值、不判（运行时对写合并内存的规则没有文档）。 */
static void
d12p_mem_existing(unsigned idx, ID3D12Device *dev, const char *name, D12P_MEM_EXIST_KIND kind)
{
   const UINT64 bytes = D12P_MEM_EXIST_BYTES;
   const UINT64 chunk = D12P_MEM_EXIST_CHUNK;
   const unsigned seed_app[2] = { 0x11u, 0x12u };
   const unsigned seed_gpu[2] = { 0x5au, 0x5bu };
   const UINT32 want_app[2] = { 0x22389dc5u, 0x0b789dc5u };
   const UINT32 want_gpu[2] = { 0x83d09dc5u, 0x41f29dc5u };
   const long long want_desc_cpu =
       kind == D12P_MEM_EXIST_WC ? D12P_MEM_EXIST_DESC_CPU_WC : D12P_MEM_EXIST_DESC_CPU_WB;
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC rdesc;
   ID3D12Device3 *dev3 = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *r[2] = { NULL, NULL };
   ID3D12Resource *noxa = NULL, *readback = NULL, *upload[2] = { NULL, NULL };
   void *mem = NULL;
   HANDLE hmap = NULL, view = NULL;
   unsigned char *app = NULL; /* 应用的地址；文件映射一种是视图 */
   HRESULT qi_hr, open_hr = E_FAIL, noxa_hr = (HRESULT)D12P_MEM_NOT_RUN, step;
   HRESULT place_hr[2] = { (HRESULT)D12P_MEM_NOT_RUN, (HRESULT)D12P_MEM_NOT_RUN };
   HRESULT readback_hr = E_FAIL, readmap_hr = (HRESULT)D12P_MEM_NOT_RUN;
   HRESULT copy_read[2] = { E_FAIL, E_FAIL }, copy_write[2] = { E_FAIL, E_FAIL };
   HRESULT upload_hr[2] = { E_FAIL, E_FAIL }, write_hr[2] = { E_FAIL, E_FAIL };
   HRESULT map_hr = (HRESULT)D12P_MEM_NOT_RUN;
   long long desc_type = -1, desc_cpu = -1, desc_pool = -1, desc_size = -1;
   unsigned long desc_flags = 0xfffffffful;
   UINT32 read_fnv[2] = { D12P_MEM_FNV_UNKNOWN, D12P_MEM_FNV_UNKNOWN };
   UINT32 write_fnv[2] = { D12P_MEM_FNV_UNKNOWN, D12P_MEM_FNV_UNKNOWN };
   UINT32 map_fnv = D12P_MEM_FNV_UNKNOWN;
   UINT64 read_bad = bytes, write_bad = bytes, read_first = 0, write_first = 0;
   int map_same = 0, judged, ok = 1;
   long long first_bad = -1;
   char why[512] = "";

   /* 取内存。写回缓存与写合并两种来自 VirtualAlloc，文件映射一种来自匿名映射对象 */
   if (kind == D12P_MEM_EXIST_MAP) {
      hmap = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD)bytes, NULL);
      if (hmap != NULL)
         view = MapViewOfFile(hmap, FILE_MAP_ALL_ACCESS, 0, 0, 0);
      app = (unsigned char *)view;
   } else {
      const DWORD protect =
          kind == D12P_MEM_EXIST_WC ? (DWORD)(PAGE_READWRITE | PAGE_WRITECOMBINE) : (DWORD)PAGE_READWRITE;

      mem = VirtualAlloc(NULL, (SIZE_T)bytes, MEM_COMMIT | MEM_RESERVE, protect);
      app = (unsigned char *)mem;
   }

   /* 打开之前先经应用的地址写两段图样：打开的堆应当能看到这两段内容 */
   if (app != NULL) {
      d12p_mem_fill_seed(app, (size_t)chunk, seed_app[0]);
      d12p_mem_fill_seed(app + chunk, (size_t)chunk, seed_app[1]);
   }

   qi_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device3, (void **)&dev3);
   if (app != NULL && SUCCEEDED(qi_hr) && dev3 != NULL) {
      if (kind == D12P_MEM_EXIST_MAP) {
         if (hmap != NULL)
            open_hr = dev3->lpVtbl->OpenExistingHeapFromFileMapping(dev3, hmap, &IID_ID3D12Heap, (void **)&heap);
      } else {
         open_hr = dev3->lpVtbl->OpenExistingHeapFromAddress(dev3, mem, &IID_ID3D12Heap, (void **)&heap);
      }
   }

   /* 写合并内存打不开时只打印返回值：运行时凭什么拒绝没有文档，结果由开发板上读出 */
   judged = !(FAILED(open_hr) && kind == D12P_MEM_EXIST_WC);

   if (SUCCEEDED(open_hr) && heap != NULL) {
      heap->lpVtbl->GetDesc(heap, &hdesc);
      desc_type = (long long)hdesc.Properties.Type;
      desc_cpu = (long long)hdesc.Properties.CPUPageProperty;
      desc_pool = (long long)hdesc.Properties.MemoryPoolPreference;
      desc_flags = (unsigned long)hdesc.Flags;
      desc_size = (long long)hdesc.SizeInBytes;

      d12p_buffer_desc(&rdesc, chunk, D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER);
      for (unsigned i = 0; i < 2; i++)
         place_hr[i] = dev->lpVtbl->CreatePlacedResource(dev, heap, chunk * i, &rdesc,
                                                         D3D12_RESOURCE_STATE_COMMON, NULL,
                                                         &IID_ID3D12Resource, (void **)&r[i]);
      /* 跨适配器堆上只收带 ALLOW_CROSS_ADAPTER 的资源：不带标志的放一块，只打印并释放 */
      {
         D3D12_RESOURCE_DESC noxa_desc;

         d12p_buffer_desc(&noxa_desc, chunk, D3D12_RESOURCE_FLAG_NONE);
         noxa_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &noxa_desc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                     &IID_ID3D12Resource, (void **)&noxa);
         if (noxa != NULL)
            noxa->lpVtbl->Release(noxa);
         noxa = NULL;
      }

      if (r[0] != NULL && r[1] != NULL) {
         /* GPU 读：两个放置缓冲各拷进回读缓冲的一段，映射一次读两段 */
         readback_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE,
                                          &readback);
         if (SUCCEEDED(readback_hr) && readback != NULL) {
            for (unsigned i = 0; i < 2; i++)
               copy_read[i] = d12p_mem_copy(dev, readback, chunk * i, r[i], 0, chunk, &step);
            if (SUCCEEDED(copy_read[0]) && SUCCEEDED(copy_read[1])) {
               D3D12_RANGE all;
               void *p = NULL;

               all.Begin = 0;
               all.End = (SIZE_T)bytes;
               readmap_hr = readback->lpVtbl->Map(readback, 0, &all, &p);
               if (SUCCEEDED(readmap_hr) && p != NULL) {
                  D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */

                  read_bad = d12p_mem_two_fnv((const unsigned char *)p, (size_t)chunk, seed_app[0], seed_app[1],
                                              &read_fnv[0], &read_fnv[1], &read_first);
                  readback->lpVtbl->Unmap(readback, 0, &none);
               }
            }
         }

         /* GPU 写：两块上传缓冲各写一段，各拷进一个放置缓冲 */
         for (unsigned i = 0; i < 2; i++) {
            upload_hr[i] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, chunk, D3D12_RESOURCE_FLAG_NONE,
                                              &upload[i]);
            if (SUCCEEDED(upload_hr[i]) && upload[i] != NULL)
               write_hr[i] = d12p_mem_write_seed(upload[i], chunk, seed_gpu[i]);
         }
         if (SUCCEEDED(write_hr[0]) && SUCCEEDED(write_hr[1])) {
            for (unsigned i = 0; i < 2; i++)
               copy_write[i] = d12p_mem_copy(dev, r[i], 0, upload[i], 0, chunk, &step);
         }
         if (SUCCEEDED(copy_write[0]) && SUCCEEDED(copy_write[1]))
            write_bad = d12p_mem_two_fnv(app, (size_t)chunk, seed_gpu[0], seed_gpu[1], &write_fnv[0],
                                         &write_fnv[1], &write_first);

         /* 经运行时的映射读回偏移 0 的放置缓冲；映射指针是否就是应用的地址一并打印 */
         {
            D3D12_RANGE all, none = { 0, 0 }; /* 只读：没有写回 */
            void *p = NULL;

            all.Begin = 0;
            all.End = (SIZE_T)chunk;
            map_hr = r[0]->lpVtbl->Map(r[0], 0, &all, &p);
            if (SUCCEEDED(map_hr) && p != NULL) {
               map_fnv = d12p_mem_fnv32((const unsigned char *)p, (size_t)chunk);
               map_same = (unsigned char *)p == app ? 1 : 0;
               r[0]->lpVtbl->Unmap(r[0], 0, &none);
            }
         }
      }
   }

   if (read_bad != 0)
      first_bad = (long long)read_first;
   else if (write_bad != 0)
      first_bad = (long long)write_first;

   printf("D12P-MEM a%u test=%s bytes=%llu open_hr=0x%08lx desc_type=%lld desc_cpu=%lld desc_pool=%lld "
          "desc_flags=0x%lx desc_size=%lld place0_hr=0x%08lx place1_hr=0x%08lx place_noxa_hr=0x%08lx "
          "gpu_read_fnv0=0x%08x gpu_read_fnv1=0x%08x gpu_write_fnv0=0x%08x gpu_write_fnv1=0x%08x "
          "gpu_read_mismatch=%llu gpu_write_mismatch=%llu first_bad=%lld map_hr=0x%08lx map_same=%d "
          "map_fnv=0x%08x judged=%d\n",
          idx, name, (unsigned long long)bytes, (unsigned long)open_hr, desc_type, desc_cpu, desc_pool,
          desc_flags, desc_size, (unsigned long)place_hr[0], (unsigned long)place_hr[1], (unsigned long)noxa_hr,
          (unsigned)read_fnv[0], (unsigned)read_fnv[1], (unsigned)write_fnv[0], (unsigned)write_fnv[1],
          (unsigned long long)read_bad, (unsigned long long)write_bad, first_bad, (unsigned long)map_hr, map_same,
          (unsigned)map_fnv, judged);

   if (judged) {
      if (app == NULL)
         ok = 0, snprintf(why, sizeof(why), "object=%s bytes=%llu mem=%d hmap=%d value=NULL", name,
                          (unsigned long long)bytes, mem != NULL ? 1 : 0, hmap != NULL ? 1 : 0);
      else if (FAILED(open_hr) || heap == NULL)
         ok = 0, snprintf(why, sizeof(why), "object=existing_heap bytes=%llu open_hr=0x%08lx heap=%d",
                          (unsigned long long)bytes, (unsigned long)open_hr, heap != NULL ? 1 : 0);
      else if (desc_type != D12P_MEM_EXIST_DESC_TYPE || desc_cpu != want_desc_cpu ||
               desc_pool != D12P_MEM_EXIST_DESC_POOL || desc_flags != D12P_MEM_EXIST_DESC_FLAGS ||
               desc_size != (long long)bytes)
         ok = 0,
         snprintf(why, sizeof(why),
                  "desc type=%lld cpu=%lld pool=%lld flags=0x%lx size=%lld want type=%d cpu=%lld pool=%d "
                  "flags=0x%lx size=%llu",
                  desc_type, desc_cpu, desc_pool, desc_flags, desc_size, D12P_MEM_EXIST_DESC_TYPE, want_desc_cpu,
                  D12P_MEM_EXIST_DESC_POOL, D12P_MEM_EXIST_DESC_FLAGS, (unsigned long long)bytes);
      else if (place_hr[0] != S_OK || place_hr[1] != S_OK || r[0] == NULL || r[1] == NULL)
         ok = 0, snprintf(why, sizeof(why), "offset=0,65536 place0_hr=0x%08lx place1_hr=0x%08lx",
                          (unsigned long)place_hr[0], (unsigned long)place_hr[1]);
      else if (FAILED(copy_read[0]) || FAILED(copy_read[1]) || FAILED(readmap_hr) || read_bad != 0 ||
               read_fnv[0] != want_app[0] || read_fnv[1] != want_app[1])
         ok = 0,
         snprintf(why, sizeof(why),
                  "gpu_read copy=0x%08lx,0x%08lx readmap_hr=0x%08lx fnv=0x%08x,0x%08x want=0x%08x,0x%08x "
                  "mismatch=%llu first_bad=%lld",
                  (unsigned long)copy_read[0], (unsigned long)copy_read[1], (unsigned long)readmap_hr,
                  (unsigned)read_fnv[0], (unsigned)read_fnv[1], (unsigned)want_app[0], (unsigned)want_app[1],
                  (unsigned long long)read_bad, read_bad != 0 ? (long long)read_first : -1);
      else if (FAILED(upload_hr[0]) || FAILED(upload_hr[1]) || FAILED(write_hr[0]) || FAILED(write_hr[1]) ||
               FAILED(copy_write[0]) || FAILED(copy_write[1]) || write_bad != 0 ||
               write_fnv[0] != want_gpu[0] || write_fnv[1] != want_gpu[1])
         ok = 0,
         snprintf(why, sizeof(why),
                  "gpu_write upload=0x%08lx,0x%08lx map=0x%08lx,0x%08lx copy=0x%08lx,0x%08lx "
                  "fnv=0x%08x,0x%08x want=0x%08x,0x%08x mismatch=%llu first_bad=%lld",
                  (unsigned long)upload_hr[0], (unsigned long)upload_hr[1], (unsigned long)write_hr[0],
                  (unsigned long)write_hr[1], (unsigned long)copy_write[0], (unsigned long)copy_write[1],
                  (unsigned)write_fnv[0], (unsigned)write_fnv[1], (unsigned)want_gpu[0], (unsigned)want_gpu[1],
                  (unsigned long long)write_bad, write_bad != 0 ? (long long)write_first : -1);
   }

   for (unsigned i = 0; i < 2; i++)
      if (upload[i] != NULL)
         upload[i]->lpVtbl->Release(upload[i]);
   if (readback != NULL)
      readback->lpVtbl->Release(readback);
   if (r[1] != NULL)
      r[1]->lpVtbl->Release(r[1]);
   if (r[0] != NULL)
      r[0]->lpVtbl->Release(r[0]);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (dev3 != NULL)
      dev3->lpVtbl->Release(dev3);
   /* 堆释放之后应用的内存仍归应用：经应用的地址读一个字节，只要不崩溃即可 */
   if (app != NULL) {
      const volatile unsigned char app_byte = app[0];

      (void)app_byte;
   }
   if (view != NULL)
      UnmapViewOfFile(view);
   if (hmap != NULL)
      CloseHandle(hmap);
   if (mem != NULL)
      VirtualFree(mem, 0, MEM_RELEASE);

   if (judged) {
      d12p_test(name, ok, why);
   } else {
      char reason[160];

      snprintf(reason, sizeof(reason),
               "open_hr=0x%08lx object=OpenExistingHeapFromAddress field=protection "
               "value=PAGE_READWRITE|PAGE_WRITECOMBINE", (unsigned long)open_hr);
      d12p_test_skip(name, idx, reason);
   }
}

static void
d12p_mem_existing_wb(unsigned idx, ID3D12Device *dev)
{
   d12p_mem_existing(idx, dev, "mem_existing_wb", D12P_MEM_EXIST_WB);
}

static void
d12p_mem_existing_wc(unsigned idx, ID3D12Device *dev)
{
   d12p_mem_existing(idx, dev, "mem_existing_wc", D12P_MEM_EXIST_WC);
}

static void
d12p_mem_existing_map(unsigned idx, ID3D12Device *dev)
{
   d12p_mem_existing(idx, dev, "mem_existing_map", D12P_MEM_EXIST_MAP);
}

/* mem_map_write_thread 的工作线程：往已映射的上传堆反复写整块图样，每趟写完把
 * 计数加一；第一趟写完时置一次事件（事件句柄置空，之后不再置）。只写 CPU 内存，
 * 不调 D3D12 接口。 */
typedef struct D12P_MEM_MAP_WRITER {
   unsigned char *p;
   size_t bytes;
   volatile LONG rounds;
   volatile LONG stop;
   void *volatile first_pass; /* HANDLE，第一趟写完置一次 */
} D12P_MEM_MAP_WRITER;

static DWORD
WINAPI d12p_mem_map_writer(void *arg)
{
   D12P_MEM_MAP_WRITER *w = (D12P_MEM_MAP_WRITER *)arg;

   while (InterlockedCompareExchange(&w->stop, 0, 0) == 0) {
      HANDLE ev;

      d12p_mem_fill(w->p, w->bytes);
      InterlockedIncrement(&w->rounds);
      ev = (HANDLE)InterlockedExchangePointer((void *volatile *)&w->first_pass, NULL);
      if (ev != NULL)
         SetEvent(ev);
   }
   return 0;
}

/* mem_map_write_thread：另一线程写已映射的上传堆。上传堆的 64 KiB 提交缓冲映射一次
 * （写范围整块），工作线程在这个映射指针上反复写图样，主线程同时录一张拷贝列表把
 * 这块拷进回读堆、交在拷贝队列上等完成。CPU 侧的写与提交（`PANVK_DEBUG=trace` 下
 * 还有 trace 记录）因此并发发生，这是此前 `d3d12probe -mem` 崩掉时缺的
 * 一项。
 *
 * 判据只看线程结束之后的那一次拷贝：映射、拷贝、等栅栏都不失败，回读堆的 64 KiB
 * 与图样逐字节相同。工作线程还在写时那一趟的比对结果只打出来（
 * concurrent_mismatch）：它可能取到写了一半的图样，不作为判据、也不限频。
 * 行末写 writer_rounds 与两次等栅栏的毫秒数。 */
static void
d12p_mem_map_write_thread(unsigned idx, ID3D12Device *dev)
{
   const UINT64 bytes = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
   ID3D12Resource *up = NULL, *rb = NULL;
   D3D12_RANGE write_range = { 0, 0 }; /* 只写：CPU 不会读回上传堆 */
   D12P_MEM_COPY_OP ops[2];
   D12P_MEM_MAP_WRITER w;
   HANDLE thread = NULL, first_pass = NULL;
   HRESULT create_hr = E_FAIL, map_hr = E_FAIL, copy_hr = E_FAIL, after_hr = E_FAIL;
   HRESULT read_hr = E_FAIL, read2_hr = E_FAIL;
   unsigned long long wait_ms = 0, after_ms = 0;
   int timed_out = 0, after_timeout = 0;
   UINT64 concurrent_bad = 0, final_bad = bytes;
   void *p = NULL;
   char why[256] = "";

   memset(&w, 0, sizeof(w));
   memset(ops, 0, sizeof(ops));
   create_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, &up);
   if (SUCCEEDED(create_hr) && up != NULL)
      create_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (SUCCEEDED(create_hr) && up != NULL && rb != NULL)
      map_hr = up->lpVtbl->Map(up, 0, &write_range, &p);
   if (SUCCEEDED(map_hr) && p != NULL) {
      first_pass = CreateEvent(NULL, 0, 0, NULL);
      w.p = (unsigned char *)p;
      w.bytes = (size_t)bytes;
      w.first_pass = (void *)first_pass;
      thread = CreateThread(NULL, 0, d12p_mem_map_writer, &w, 0, NULL);
      if (thread != NULL && first_pass != NULL)
         WaitForSingleObject(first_pass, 5000);
      /* 第一次拷贝：工作线程还在写的期间交出，结果只打印。 */
      ops[0].dst = rb;
      ops[0].src = up;
      ops[0].bytes = bytes;
      copy_hr = d12p_mem_copy_ops(dev, ops, 1, &wait_ms, &timed_out);
      if (SUCCEEDED(copy_hr))
         concurrent_bad = d12p_mem_read_bad(rb, bytes, &read_hr);
      /* 让工作线程停下并等它结束，再拷一次作判据。 */
      InterlockedExchange(&w.stop, 1);
      if (thread != NULL) {
         WaitForSingleObject(thread, 5000);
         CloseHandle(thread);
         thread = NULL;
      }
      ops[1].dst = rb;
      ops[1].src = up;
      ops[1].bytes = bytes;
      after_hr = d12p_mem_copy_ops(dev, ops + 1, 1, &after_ms, &after_timeout);
      if (SUCCEEDED(after_hr))
         final_bad = d12p_mem_read_bad(rb, bytes, &read2_hr);
   }
   printf("D12P-MEM a%u test=mem_map_write_thread bytes=%llu create_hr=0x%08lx map_hr=0x%08lx "
          "copy_hr=0x%08lx wait_ms=%llu concurrent_mismatch=%llu writer_rounds=%ld "
          "after_hr=0x%08lx after_ms=%llu mismatch=%llu readmap_hr=0x%08lx\n",
          idx, (unsigned long long)bytes, (unsigned long)create_hr, (unsigned long)map_hr,
          (unsigned long)copy_hr, wait_ms, (unsigned long long)concurrent_bad,
          (long)InterlockedCompareExchange(&w.rounds, 0, 0), (unsigned long)after_hr, after_ms,
          (unsigned long long)final_bad, (unsigned long)read2_hr);
   if (FAILED(create_hr) || up == NULL || rb == NULL)
      snprintf(why, sizeof(why), "create_hr=0x%08lx", (unsigned long)create_hr);
   else if (FAILED(map_hr) || p == NULL)
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)map_hr);
   else if (FAILED(after_hr))
      snprintf(why, sizeof(why), "after_hr=0x%08lx timed_out=%d", (unsigned long)after_hr,
               after_timeout);
   else if (FAILED(read2_hr))
      snprintf(why, sizeof(why), "readmap_hr=0x%08lx", (unsigned long)read2_hr);
   else if (final_bad != 0)
      snprintf(why, sizeof(why), "bytes=%llu mismatch=%llu", (unsigned long long)bytes,
               (unsigned long long)final_bad);
   if (p != NULL)
      up->lpVtbl->Unmap(up, 0, NULL);
   if (first_pass != NULL)
      CloseHandle(first_pass);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_test("mem_map_write_thread", why[0] == '\0', why);
}

/* -mem 的二十个子测试，按运行次序 */
static const D12P_SUBTEST d12p_mem_tests[] = {
   { "mem_heap", NULL, d12p_mem_heap },
   { "mem_alloc_info", d12p_mem_alloc_info, NULL },
   { "mem_gva", d12p_mem_gva, NULL },
   { "mem_upload", d12p_mem_upload, NULL },
   { "mem_map_write_thread", d12p_mem_map_write_thread, NULL },
   { "mem_readback", d12p_mem_readback, NULL },
   { "mem_placed", NULL, d12p_mem_placed },
   { "mem_resident", d12p_mem_resident, NULL },
   { "mem_budget", NULL, d12p_mem_budget },
   { "mem_tight_caps", d12p_mem_tight_caps, NULL },
   { "mem_tight_info", d12p_mem_tight_info, NULL },
   { "mem_tight_placed", d12p_mem_tight_placed, NULL },
   { "mem_tight_tex", d12p_mem_tight_tex, NULL },
   { "mem_heap_caps", d12p_mem_heap_caps, NULL },
   { "mem_gpu_upload", NULL, d12p_mem_gpu_upload },
   { "mem_write_watch", d12p_mem_write_watch, NULL },
   { "mem_manual_track", d12p_mem_manual_track, NULL },
   { "mem_existing_wb", d12p_mem_existing_wb, NULL },
   { "mem_existing_wc", d12p_mem_existing_wc, NULL },
   { "mem_existing_map", d12p_mem_existing_map, NULL },
};
static const D12P_GROUP d12p_mem_group = {
   d12p_mem_tests, (unsigned)(sizeof(d12p_mem_tests) / sizeof(d12p_mem_tests[0])), NULL,
};

#endif
