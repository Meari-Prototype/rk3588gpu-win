/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_share.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -share 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_cache.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、建队列（d12p_queue_create）、建缓冲（d12p_buffer_create）、纹理描述
 * （d12p_tex_texture_desc、d12p_tex_format_name）、图形组的 11_0 运行器
 * （d12p_gfx_run_group：适配器最高只到核心级或给了 -core 时整组 SKIP reason=core_level，
 * 换设备的规则与 -present 相同）、-draw 的队列三件套（d12p_draw_pass_create、
 * d12p_draw_pass_destroy）与 -cmd 的执行等待（D12P_CMD_RUN、d12p_cmd_execute_wait）。
 *
 * 本组测 D3D12 的跨进程共享：按 11_0 建设备与直接队列，堆、缓冲与纹理按 NT 句柄
 * （CreateSharedHandle / OpenSharedHandle）交到另一个进程打开、读回比对。不开窗口，
 * 不画任何东西，只做拷贝、读回与等待。
 *
 * 子测试：
 *   share_caps            查 D3D12_FEATURE_D3D12_OPTIONS 的 CrossNodeSharingTier 与
 *                         CrossAdapterRowMajorTextureSupported、D3D12_FEATURE_D3D12_OPTIONS4
 *                         的 SharedResourceCompatibilityTier。三项能力只打印、不判取值，
 *                         PASS 只要求两次查询都成功。
 *   share_heap            CreateHeap（DEFAULT、SHARED、64 KiB×4、ALLOW_ONLY_BUFFERS），
 *                         父进程在偏移 0 与 65536 各放一个 64 KiB 缓冲，经上传堆各写一份
 *                         图样（种子相邻），对堆取可继承的 NT 句柄；子进程按句柄
 *                         OpenSharedHandle 打开 ID3D12Heap，在同样偏移放同样描述的缓冲，
 *                         拷进回读堆逐字节比对两份图样。
 *   share_buffer          提交缓冲 65536 字节（堆标志 SHARED），写图样、取句柄，子进程按
 *                         ID3D12Resource 打开、拷进回读堆比对。
 *   share_tex_rt          提交纹理 256×256 B8G8R8A8_UNORM、ALLOW_RENDER_TARGET（本驱动
 *                         预计按 AFBC 建）。
 *   share_tex_uav         提交纹理 256×256 R8G8B8A8_UNORM、ALLOW_UNORDERED_ACCESS（预计
 *                         u-interleaved）。
 *   share_tex_mips        提交纹理 256×256 R8G8B8A8_UNORM、7 级 mip，每级用不同的图样
 *                         （种子在子资源号上加一）。
 *   share_tex_fmt         64×64 的 R10G10B10A2_UNORM、R16G16B16A16_FLOAT 与 R8_UNORM
 *                         （跨 API 格式集合 TIER_1 的 R8_TYPELESS 族）各一张，各取一个
 *                         句柄、各起一次子进程，三例都过才 PASS。
 *   share_tex_ds          提交纹理 64×64 的 D32_FLOAT、D16_UNORM、D24_UNORM_S8_UINT 与
 *                         D32_FLOAT_S8X24_UINT，ALLOW_DEPTH_STENCIL，各一例。父进程按
 *                         深度 0.5、模板 3 清（ClearDepthStencilView），期望子进程打开
 *                         成功（本驱动按同一组建图参数重建，WARP 本来就打开）：子进程把
 *                         各平面（深度平面与模板平面）拷进回读堆，按清除值的编码逐像素
 *                         比对，打一行 D12P-SHARECHILD-DS outcome=opened（格式、平面数、
 *                         两平面行距与足迹格式、首像素的深度字与模板字节、不符像素数）；
 *                         全符之后子进程在自己的设备上清成深度 0.25、模板 5（反向写），
 *                         打一行 D12P-SHARECHILD-DS write。父进程等子进程退出，用自己的
 *                         设备读回，与 0.25 与 5 比对，打一行 D12P-SHARE … readback（首像素
 *                         的深度字、模板字节与不符像素数）。驱动退回拒绝时子进程仍打
 *                         outcome=rejected（打开码、移除原因），父进程按 step=outcome 报
 *                         失败；读回不符记 step=readback。四例都过才 PASS。
 *   share_cross_adapter   只记录、不判（计入 pass）：CreateHeap（SHARED |
 *                         SHARED_CROSS_ADAPTER，即跨适配器要求的 ALLOW_ALL_BUFFERS_AND_
 *                         TEXTURES）在 DEFAULT 与 CUSTOM L0 NOT_AVAILABLE 两种堆属性下各
 *                         建一次；DEFAULT 建出时在其偏移 0 放一个带 ALLOW_CROSS_ADAPTER
 *                         的 64 KiB 缓冲；再提交一张 64×64 R8G8B8A8_UNORM、
 *                         ALLOW_CROSS_ADAPTER、行主序的纹理（堆标志 SHARED |
 *                         SHARED_CROSS_ADAPTER）。四步各打一行 hr。
 *
 * 纹理的写与读：上传堆缓冲按 GetCopyableFootprints 的行距排图样，经 CopyTextureRegion
 * 写进纹理（COMMON→COPY_DEST→COMMON 的转换录在一张列表里）；子进程把回读堆缓冲按足迹
 * 排，经 CopyTextureRegion 读出（COMMON→COPY_SOURCE→COMMON）。比对逐字节；
 * R16G16B16A16_FLOAT 也是逐字节比——写进与读出的都是原始字节，逐字节相等即按位相等，
 * 不做浮点比较。图样只与字节序号和种子有关：第 seed 组的第 i 个字节取
 * (i * 13 + 7 + seed * 29) & 0xff，share_heap 的两个缓冲用相邻的两个种子，
 * share_tex_mips 的每级 mip 在种子上加子资源号。行内只填与只比有效字节
 * （GetCopyableFootprints 的行大小），行距里的填充不比。
 *
 * 跨进程的次序：父进程把图样写进共享对象并等队列完成（栅栏与事件，上限 5 s）之后才取
 * 句柄、起子进程；子进程读回比对、share_tex_ds 另做一次反向写、打印一行关键行后退出；
 * 父进程等子进程退出（限时 d12p_share_ms，缺省 60000 ms，-t 改）之后，share_tex_ds 再读回
 * 一次，然后才关句柄、释放对象。
 *
 * -d3d11（与 -share 同用）：在十二项之后追加六项，D3D11 与 D3D12 在同一 LUID 的适配器上
 * 互开纹理并读回比对，全部在本进程内完成，不起子进程。D3D11 经 LoadLibraryA("d3d11.dll")
 * 动态取 D3D11CreateDevice（不加链接库），接口 QueryInterface 到 ID3D11Device1；D3D11
 * 建、D3D12 开的三项：share11_to_12_rt（256×256 B8G8R8A8_UNORM、RT | SRV，整张写四象限
 * 图样，象限号 0=左上 1=右上 2=左下 3=右下）、share11_to_12_mips（64×64 R8G8B8A8_UNORM
 * 7 级 mip；D3D11 设备不报 ExtendedResourceSharing 时 SKIP 与
 * reason=no_ext_resource_sharing）与 share11_to_12_nv12（256×256 NV12、SRV，两个平面，
 * 色度平面的图样在种子上加 1；D3D11 设备不报 NV12 可共享——FORMAT_SUPPORT2 的
 * SHAREABLE 位——时 SKIP 与 reason=nv12_not_shareable）。D3D12 建、D3D11 开的三项：
 * share12_to_11_rt、share12_to_11_uav 与 share12_to_11_mips，描述与 -share 的
 * share_tex_rt、share_tex_uav、share_tex_mips 三张相同（种子同），D3D11 按
 * OpenSharedResource1 打开、整资源拷进 staging 逐级映射比对。D3D11 建的纹理带
 * MISC_SHARED | MISC_SHARED_NTHANDLE，经 IDXGIResource1::CreateSharedHandle 出句柄；
 * D3D12 打开用 OpenSharedHandle。同步：D3D11 一侧 Flush 后用 D3D11_QUERY_EVENT 等完
 * （上限 5 s），D3D12 一侧用栅栏等完；不用键控互斥。六项的种子：11→12 三项 0x41、
 * 0x42 与 0x43；12→11 三项沿用 share_tex_* 的 4、5 与 6。每项一行 TEST，失败的原因取
 * 四步之一：step=create|handle|open|compare（compare 步带不符的字节数与首个坏像素）。
 * D3D11 一侧取不到（d3d11.dll、设备或 ID3D11Device1）时六项各自打 SKIP 与
 * reason=no_d3d11（环境限制，不计入 pass 与 fail）。share12_to_11_uav 与
 * share12_to_11_mips 另带一道环境门：先建一张 4×4 同形状（格式与资源标志同、级数取
 * min(级数, 3)）的共享纹理试开一次，运行时拒开（电脑 WARP 实测：D3D11 的打开路径只重建
 * ALLOW_RENDER_TARGET 与单级 mip 的标准组合，UAV 绑定与多级 mip 的 D3D12 纹理一律回
 * E_INVALIDARG；D3D11 与 D3D11 之间经 NT 句柄打开同一组合不受此限）时打 SKIP 与
 * reason=cross_api_open，不计入 pass 与 fail；真例的判定不因此放宽。
 *
 * 子进程：内部参数 -sharechild <子测试名> <句柄值> <LUID 高:低> <图样种子>（句柄、LUID
 * 与种子按十六进制，父进程起子进程时带上）。子进程按 LUID 找同一适配器、自建 11_0 设备
 * 与直接队列，按句柄 OpenSharedHandle（share_heap 打开 ID3D12Heap，share_buffer 打开
 * ID3D12Resource 的缓冲，share_tex_* 打开 ID3D12Resource 的纹理，形状由 GetDesc 得出），
 * 读回比对。正常只打一条关键行 D12P-SHARECHILD <名> PASS|FAIL step=<步> hr=…（步骤取
 * adapter、device、queue、open、place、readback、run、map、compare、format、write，PASS 的
 * step=all）；compare 失败时另带 diff=<不符字节数>。退出码 0 = PASS、1 = FAIL。父进程把子进程
 * 的输出逐行 "    child: " 前缀转印，再把关键行折进自己的 TEST 行；起不来得 step=spawn、
 * 限时未退得 step=child_timeout、没有关键行得 step=child_exit。
 *
 * -rtpriv（与 -share 同用）：取运行时私有数据的样本。第一次建出设备之后打一行
 * D12P-RTPRIV-RUNTIME（本进程装载的 D3D12Core.dll 的架构、Agility SDK 版本、路径与
 * 版本）；父进程每取到一个 NT 句柄（各子测试、各例都算），在同一 LUID 的适配器上经
 * D3DKMT 读回运行时私有数据与资源级私有数据，按双字打一行 D12P-RTPRIV；十二项之后
 * 追加只取样、不起子进程的 share_rtpriv_tex64。读回失败只写返回码，不影响判定；不给
 * -rtpriv 时本组的输出逐字节不变。行的格式与用途见下面"-rtpriv"一节。
 *
 * 明细行的前缀是 D12P-SHARE；每个子测试一行 TEST（share_cross_adapter 恒 PASS），
 * 末行 RESULT 由 main 打印。
 */
#ifndef D12PROBE_SHARE_H
#define D12PROBE_SHARE_H

/* -d3d11 的六项用 D3D11 打开与读回：d3d11_1.h 给出 ID3D11Device1（OpenSharedResource1）
 * 与它的 IID——本文件在 initguid.h（d3d12probe.c 文件首）之后包含它，d3d11.h 文件末尾
 * 的 DEFINE_GUID 块在本文件里给出 IID 的定义，不经 d3d11.lib；D3D11CreateDevice 本身由
 * 下面的 -d3d11 一节在运行时取。IDXGIResource1（CreateSharedHandle）与
 * DXGI_SHARED_RESOURCE_READ / DXGI_SHARED_RESOURCE_WRITE 来自文件首已包含的 dxgi1_4.h。 */
#include <d3d11_1.h>

/* 明细行前缀与子进程的关键行前缀 */
#define D12P_SHARE_TAG       "D12P-SHARE"
#define D12P_SHARE_CHILD_TAG "D12P-SHARECHILD"

/* 子进程的收割限时：缺省 60000 ms，-t <ms> 改（1000～600000）。参数解析与 usage 文本
 * 引用同一组数。限时只看子进程：父进程自己的 GPU 等待上限 5 s（d12p_cmd_execute_wait） */
#define D12P_SHARE_TIMEOUT_DEFAULT 60000u
#define D12P_SHARE_TIMEOUT_MIN     1000u
#define D12P_SHARE_TIMEOUT_MAX     600000u
static unsigned d12p_share_ms = D12P_SHARE_TIMEOUT_DEFAULT;
static int g_share; /* -share：跨进程共享的十二个子测试（11_0 设备；-warp 时测 WARP） */

/* -sharechild（内部参数）：父进程起子进程时带上；子进程在 main 的分派里只运行
 * d12p_share_child_run 并按它的返回值退出，不跑枚举与其它组 */
static const char *d12p_share_child_name;          /* 子测试名 */
static unsigned long long d12p_share_child_handle; /* 共享句柄值（继承来的 NT 句柄，数值与父进程相同） */
static unsigned d12p_share_child_luid_hi;          /* 父进程适配器的 LUID（十六进制） */
static unsigned d12p_share_child_luid_lo;
static unsigned d12p_share_child_seed;             /* 图样种子 */

/* share_heap 的缓冲大小；堆是它的四倍，两个缓冲放在偏移 0 与 64 KiB。子进程用同一组数 */
#define D12P_SHARE_BUF_BYTES D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT /* 64 KiB */

/* 纹理子资源的上限：本组最多 7 级 mip；GetCopyableFootprints 的数组按它开 */
#define D12P_SHARE_MAX_SUB 8u
/* 一张上传堆缓冲的上限（256×256×8 字节×8 级远小于它）：超出按失败处理 */
#define D12P_SHARE_MAX_BYTES (64u << 20)

/* ---- 图样 -------------------------------------------------------------------- */

/* 第 seed 组图样的第 i 个字节。父进程与子进程各算一遍，两边不传内容只传种子 */
static unsigned char
d12p_share_pattern(unsigned seed, unsigned i)
{
   return (unsigned char)((i * 13u + 7u + seed * 29u) & 0xffu);
}

/* 按每个子资源的行有效字节填图样。buf 是上传堆缓冲的映射；fp、rows 与 row_bytes 来自
 * GetCopyableFootprints。种子的加法（子资源号）与比对侧一致 */
static void
d12p_share_fill_footprints(unsigned char *buf, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                           const UINT *rows, const UINT64 *row_bytes, unsigned nsub, unsigned seed)
{
   for (unsigned s = 0; s < nsub; s++) {
      for (UINT y = 0; y < rows[s]; y++) {
         unsigned char *line = buf + (SIZE_T)fp[s].Offset + (SIZE_T)y * fp[s].Footprint.RowPitch;
         const unsigned rb = (unsigned)row_bytes[s];

         for (UINT x = 0; x < row_bytes[s]; x++)
            line[x] = d12p_share_pattern(seed + s, y * rb + x);
      }
   }
}

/* 读回缓冲与图样比对：逐字节（R16G16B16A16_FLOAT 也是逐字节，即按位），返回不符的字节数 */
static UINT64
d12p_share_compare_footprints(const unsigned char *buf, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                              const UINT *rows, const UINT64 *row_bytes, unsigned nsub, unsigned seed)
{
   UINT64 bad = 0;

   for (unsigned s = 0; s < nsub; s++) {
      for (UINT y = 0; y < rows[s]; y++) {
         const unsigned char *line = buf + (SIZE_T)fp[s].Offset + (SIZE_T)y * fp[s].Footprint.RowPitch;
         const unsigned rb = (unsigned)row_bytes[s];

         for (UINT x = 0; x < row_bytes[s]; x++)
            if (line[x] != d12p_share_pattern(seed + s, y * rb + x))
               bad++;
      }
   }
   return bad;
}

/* 连续字节的图样填充与比对（缓冲的映射与回读用） */
static void
d12p_share_fill_bytes(unsigned char *buf, UINT64 bytes, unsigned seed)
{
   for (UINT64 i = 0; i < bytes; i++)
      buf[i] = d12p_share_pattern(seed, (unsigned)i);
}

static UINT64
d12p_share_compare_bytes(const unsigned char *buf, UINT64 bytes, unsigned seed)
{
   UINT64 bad = 0;

   for (UINT64 i = 0; i < bytes; i++)
      if (buf[i] != d12p_share_pattern(seed, (unsigned)i))
         bad++;
   return bad;
}

/* ---- 共享对象与上传暂存的建法 ------------------------------------------------ */

/* 共享的提交缓冲：默认堆、堆标志 SHARED */
static HRESULT
d12p_share_buffer_create(ID3D12Device *dev, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_SHARED, &desc,
                                               D3D12_RESOURCE_STATE_COMMON, NULL,
                                               &IID_ID3D12Resource, (void **)out);
}

/* 共享的提交纹理：默认堆、堆标志 SHARED；资源标志与布局由调用方给 */
static HRESULT
d12p_share_tex_create(ID3D12Device *dev, unsigned w, unsigned h, unsigned mips, DXGI_FORMAT fmt,
                      D3D12_RESOURCE_FLAGS flags, D3D12_TEXTURE_LAYOUT layout, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, w, h, 1, (UINT16)mips, fmt, 1, flags);
   desc.Layout = layout;
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_SHARED, &desc,
                                               D3D12_RESOURCE_STATE_COMMON, NULL,
                                               &IID_ID3D12Resource, (void **)out);
}

/* 上传堆暂存缓冲：建出即映射写入连续字节的图样并解除映射 */
static HRESULT
d12p_share_upload_bytes(ID3D12Device *dev, UINT64 bytes, unsigned seed, ID3D12Resource **out)
{
   D3D12_RANGE read_range = { 0, 0 }; /* 只写：CPU 不会读回 */
   D3D12_RANGE none = { 0, 0 };
   void *p = NULL;
   HRESULT hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, out);

   if (SUCCEEDED(hr) && *out != NULL)
      hr = (*out)->lpVtbl->Map(*out, 0, &read_range, &p);
   if (SUCCEEDED(hr) && p != NULL) {
      d12p_share_fill_bytes((unsigned char *)p, bytes, seed);
      (*out)->lpVtbl->Unmap(*out, 0, &none);
   } else if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   return hr;
}

/* 上传堆暂存缓冲：按足迹排图样（纹理的各子资源）。调用方先取好足迹与总字节数 */
static HRESULT
d12p_share_upload_footprints(ID3D12Device *dev, UINT64 bytes, unsigned nsub,
                             const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp, const UINT *rows,
                             const UINT64 *row_bytes, unsigned seed, ID3D12Resource **out)
{
   D3D12_RANGE read_range = { 0, 0 };
   D3D12_RANGE none = { 0, 0 };
   void *p = NULL;
   HRESULT hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, out);

   if (SUCCEEDED(hr) && *out != NULL)
      hr = (*out)->lpVtbl->Map(*out, 0, &read_range, &p);
   if (SUCCEEDED(hr) && p != NULL) {
      d12p_share_fill_footprints((unsigned char *)p, fp, rows, row_bytes, nsub, seed);
      (*out)->lpVtbl->Unmap(*out, 0, &none);
   } else if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   return hr;
}

/* ---- -rtpriv：运行时私有数据的取样 ---------------------------------------------
 * -share -rtpriv 时，父进程每取到一个 NT 句柄（d12p_share_handle 成功之后，各子测试、
 * 各例都算），就在同一 LUID 的适配器上经 D3DKMT 读回这个共享对象的运行时私有数据
 * （D3D12 运行时自己写的，D3D12 自建对象 280 字节）与资源级私有数据（本项目的 D3D12
 * 用户态驱动写的 56 字节头部加描述块），按双字打一行：
 *   D12P-RTPRIV test=<子测试> item=<例名> query_nt=0x… open_nt=0x… rt_bytes=<n>
 *   dwords= %08x … res_bytes=<n> res_dwords= %08x …
 * 运行开始（第一次建出设备之后）另打一行本进程装载的 D3D12Core.dll：
 *   D12P-RTPRIV-RUNTIME arch=<arm64|x64|x86> sdk=<0|620> path="…" ver=a.b.c.d
 *   ms=0x… ls=0x…
 * 这两种行是 kmod 比对规则（mesa 的 pan_wddm_rt_priv.h 的 pan_wddm_rt_priv_compare）
 * 的样本来源：贴进 pan_wddm_rt_priv_samples.h。
 * D3DKMT 的步骤照 vkinterop 的 vki_kmt_inspect_nt_priv：D3DKMTOpenAdapterFromLuid、
 * D3DKMTCreateDevice 各做一次（LUID 变了时重开），每个句柄
 * D3DKMTQueryResourceInfoFromNtHandle 加 D3DKMTOpenResourceFromNtHandle，三块缓冲按
 * Query 报的长度给，打完按资源关掉这次打开（D3DKMTDestroyAllocation2，只关句柄、
 * 不销毁对方的分配），-share 跑完时销毁设备、关适配器。只读回、不写；读回失败只
 * 写这一行的返回码，不影响子测试的判定。D3DKMT 入口经 GetProcAddress 从 gdi32 取。
 * 版本照 mesa 的 pan_wddm_rt_version.c（read_loaded）：读已映射模块的版本资源
 * （FindResourceW、LoadResource、VerQueryValueW），不用 GetFileVersionInfoW（未声明
 * 清单的进程读系统文件时主版本交回 6.2）。 */
#pragma comment(lib, "version.lib")

static int g_share_rtpriv; /* -rtpriv（与 -share 同用）：取运行时私有数据的样本 */

static struct {
   int tried;          /* 按 luid 试过一次（成败都记，失败不重试） */
   int ready;
   LUID luid;
   const char *step;   /* 失败的那一步 */
   NTSTATUS nt;
   D3DKMT_HANDLE hadapter, hdevice;
   PFND3DKMT_CREATEDEVICE CreateDevice;
   PFND3DKMT_DESTROYDEVICE DestroyDevice;
   PFND3DKMT_QUERYRESOURCEINFOFROMNTHANDLE QueryResourceInfoFromNtHandle;
   PFND3DKMT_OPENRESOURCEFROMNTHANDLE OpenResourceFromNtHandle;
   PFND3DKMT_DESTROYALLOCATION2 DestroyAllocation2;
} g_rtpriv_kmt;

/* 本进程的架构名与编进去的 Agility SDK 版本（d3d12probe-agility 为 620，其余 0；
 * 给了 -agility 时取 -agilityver） */
static const char *
d12p_rtpriv_arch(void)
{
#if defined(_M_ARM64) || defined(__aarch64__)
   return "arm64";
#elif defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__)
   return "x64";
#elif defined(_M_IX86) || defined(__i386__)
   return "x86";
#else
   return "unknown";
#endif
}

static unsigned
d12p_rtpriv_sdk(void)
{
#ifdef D12P_AGILITY
   return D12P_AGILITY;
#else
   return g_agility_path != NULL ? g_agility_ver : 0u;
#endif
}

/* D12P-RTPRIV-RUNTIME 一行，只打一次。D3D12Core.dll 在第一次建设备时由 d3d12.dll
 * 装载，所以在子测试里（设备已经建出）调用 */
static void
d12p_rtpriv_runtime_line(void)
{
   static int printed;
   wchar_t path[MAX_PATH];
   HMODULE mod;
   HRSRC res;
   HGLOBAL data;
   const void *src;
   DWORD size, n;
   void *block;
   VS_FIXEDFILEINFO *ffi = NULL;
   UINT len = 0;
   const char *step = NULL;
   DWORD gle = 0;

   if (!g_share_rtpriv || printed)
      return;
   printed = 1;
   path[0] = L'\0';
   mod = GetModuleHandleW(L"D3D12Core.dll");
   if (mod == NULL) {
      step = "GetModuleHandleW";
      gle = GetLastError();
   } else {
      n = GetModuleFileNameW(mod, path, MAX_PATH);
      if (n == 0 || n >= MAX_PATH) {
         path[0] = L'\0';
         step = "GetModuleFileNameW";
         gle = GetLastError();
      }
   }
   if (step == NULL) {
      /* 版本资源的名字恒为 1（VS_VERSION_INFO），类型 RT_VERSION（16）；映射的资源
       * 只读，复制一份交 VerQueryValueW */
      res = FindResourceW(mod, MAKEINTRESOURCEW(VS_VERSION_INFO), MAKEINTRESOURCEW(16));
      size = res != NULL ? SizeofResource(mod, res) : 0;
      data = res != NULL ? LoadResource(mod, res) : NULL;
      src = data != NULL ? LockResource(data) : NULL;
      block = (size != 0 && src != NULL) ? malloc(size) : NULL;
      if (res == NULL) {
         step = "FindResourceW";
         gle = GetLastError();
      } else if (size == 0 || src == NULL) {
         step = "LoadResource";
         gle = GetLastError();
      } else if (block == NULL) {
         step = "malloc";
         gle = ERROR_NOT_ENOUGH_MEMORY;
      } else {
         memcpy(block, src, size);
         if (!VerQueryValueW(block, L"\\", (void **)&ffi, &len) || ffi == NULL || len < sizeof(*ffi)) {
            step = "VerQueryValueW";
            gle = GetLastError();
         } else if (ffi->dwSignature != VS_FFI_SIGNATURE) {
            step = "VS_FIXEDFILEINFO.dwSignature";
            gle = ffi->dwSignature;
         } else {
            printf("D12P-RTPRIV-RUNTIME arch=%s sdk=%u path=\"%ls\" ver=%u.%u.%u.%u ms=0x%08lx ls=0x%08lx\n",
                   d12p_rtpriv_arch(), d12p_rtpriv_sdk(), path, (unsigned)(ffi->dwFileVersionMS >> 16),
                   (unsigned)(ffi->dwFileVersionMS & 0xffffu), (unsigned)(ffi->dwFileVersionLS >> 16),
                   (unsigned)(ffi->dwFileVersionLS & 0xffffu), (unsigned long)ffi->dwFileVersionMS,
                   (unsigned long)ffi->dwFileVersionLS);
         }
         free(block);
      }
   }
   if (step != NULL)
      printf("D12P-RTPRIV-RUNTIME arch=%s sdk=%u path=\"%ls\" ver=unknown step=%s error=%lu\n",
             d12p_rtpriv_arch(), d12p_rtpriv_sdk(), path, step, (unsigned long)gle);
}

/* 关掉 -rtpriv 的 D3DKMT 设备与适配器（-share 跑完、或换 LUID 时） */
static void
d12p_rtpriv_kmt_close(void)
{
   if (g_rtpriv_kmt.hdevice != 0 && g_rtpriv_kmt.DestroyDevice != NULL) {
      D3DKMT_DESTROYDEVICE dd;

      memset(&dd, 0, sizeof(dd));
      dd.hDevice = g_rtpriv_kmt.hdevice;
      (void)g_rtpriv_kmt.DestroyDevice(&dd);
   }
   if (g_rtpriv_kmt.hadapter != 0) {
      D3DKMT_CLOSEADAPTER ca;

      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = g_rtpriv_kmt.hadapter;
      (void)D3DKMTCloseAdapter(&ca);
   }
   memset(&g_rtpriv_kmt, 0, sizeof(g_rtpriv_kmt));
}

/* 按 LUID 开适配器与设备；同一 LUID 只试一次 */
static int
d12p_rtpriv_kmt_open(const LUID *luid)
{
   HMODULE gdi;
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_CREATEDEVICE cd;

   if (g_rtpriv_kmt.tried && g_rtpriv_kmt.luid.LowPart == luid->LowPart &&
       g_rtpriv_kmt.luid.HighPart == luid->HighPart)
      return g_rtpriv_kmt.ready;
   d12p_rtpriv_kmt_close();
   g_rtpriv_kmt.tried = 1;
   g_rtpriv_kmt.luid = *luid;
   gdi = GetModuleHandleA("gdi32.dll");
   if (gdi == NULL) {
      g_rtpriv_kmt.step = "gdi32";
      return 0;
   }
   g_rtpriv_kmt.CreateDevice = (PFND3DKMT_CREATEDEVICE)(void *)GetProcAddress(gdi, "D3DKMTCreateDevice");
   g_rtpriv_kmt.DestroyDevice = (PFND3DKMT_DESTROYDEVICE)(void *)GetProcAddress(gdi, "D3DKMTDestroyDevice");
   g_rtpriv_kmt.QueryResourceInfoFromNtHandle = (PFND3DKMT_QUERYRESOURCEINFOFROMNTHANDLE)(void *)GetProcAddress(
      gdi, "D3DKMTQueryResourceInfoFromNtHandle");
   g_rtpriv_kmt.OpenResourceFromNtHandle =
      (PFND3DKMT_OPENRESOURCEFROMNTHANDLE)(void *)GetProcAddress(gdi, "D3DKMTOpenResourceFromNtHandle");
   g_rtpriv_kmt.DestroyAllocation2 =
      (PFND3DKMT_DESTROYALLOCATION2)(void *)GetProcAddress(gdi, "D3DKMTDestroyAllocation2");
   if (g_rtpriv_kmt.CreateDevice == NULL || g_rtpriv_kmt.DestroyDevice == NULL ||
       g_rtpriv_kmt.QueryResourceInfoFromNtHandle == NULL || g_rtpriv_kmt.OpenResourceFromNtHandle == NULL ||
       g_rtpriv_kmt.DestroyAllocation2 == NULL) {
      g_rtpriv_kmt.step = "GetProcAddress";
      return 0;
   }
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = *luid;
   g_rtpriv_kmt.nt = D3DKMTOpenAdapterFromLuid(&oa);
   if (g_rtpriv_kmt.nt != 0 || oa.hAdapter == 0) {
      g_rtpriv_kmt.step = "D3DKMTOpenAdapterFromLuid";
      return 0;
   }
   g_rtpriv_kmt.hadapter = oa.hAdapter;
   memset(&cd, 0, sizeof(cd));
   cd.hAdapter = oa.hAdapter;
   g_rtpriv_kmt.nt = g_rtpriv_kmt.CreateDevice(&cd);
   if (g_rtpriv_kmt.nt != 0 || cd.hDevice == 0) {
      g_rtpriv_kmt.step = "D3DKMTCreateDevice";
      return 0;
   }
   g_rtpriv_kmt.hdevice = cd.hDevice;
   g_rtpriv_kmt.ready = 1;
   return 1;
}

/* 缓冲按双字打进 line（" %08x" 逐个），末尾不足 4 字节的不打 */
static void
d12p_rtpriv_dwords(char *line, size_t cap, const void *buf, UINT bytes)
{
   size_t n = 0;

   line[0] = '\0';
   for (UINT i = 0; buf != NULL && i + 4u <= bytes && n + 10u < cap; i += 4u) {
      uint32_t v;

      memcpy(&v, (const unsigned char *)buf + i, sizeof(v));
      n += (size_t)snprintf(line + n, cap - n, " %08x", (unsigned)v);
   }
}

/* 一个 NT 句柄的 D12P-RTPRIV 行 */
static void
d12p_rtpriv_dump(const LUID *luid, const char *test, const char *item, HANDLE h)
{
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE qr;
   D3DKMT_OPENRESOURCEFROMNTHANDLE orr;
   D3DDDI_OPENALLOCATIONINFO2 oi[4];
   void *rt_buf = NULL, *res_buf = NULL, *tot_buf = NULL;
   NTSTATUS qnt, ont = (NTSTATUS)-1;
   char rt_line[1024], res_line[4096];

   if (!g_share_rtpriv || h == NULL)
      return;
   d12p_rtpriv_runtime_line();
   if (!d12p_rtpriv_kmt_open(luid)) {
      printf("D12P-RTPRIV test=%s item=%s kmt=%s nt=0x%08lx\n", test, item,
             g_rtpriv_kmt.step != NULL ? g_rtpriv_kmt.step : "?", (unsigned long)g_rtpriv_kmt.nt);
      return;
   }
   memset(&qr, 0, sizeof(qr));
   qr.hDevice = g_rtpriv_kmt.hdevice;
   qr.hNtHandle = h;
   qnt = g_rtpriv_kmt.QueryResourceInfoFromNtHandle(&qr);
   if (qnt != 0 || qr.NumAllocations == 0 || qr.NumAllocations > 4) {
      printf("D12P-RTPRIV test=%s item=%s query_nt=0x%08lx allocations=%u\n", test, item, (unsigned long)qnt,
             (unsigned)qr.NumAllocations);
      return;
   }
   rt_buf = qr.PrivateRuntimeDataSize ? calloc(1, qr.PrivateRuntimeDataSize) : NULL;
   res_buf = qr.ResourcePrivateDriverDataSize ? calloc(1, qr.ResourcePrivateDriverDataSize) : NULL;
   tot_buf = qr.TotalPrivateDriverDataSize ? calloc(1, qr.TotalPrivateDriverDataSize) : NULL;
   if ((qr.PrivateRuntimeDataSize && rt_buf == NULL) || (qr.ResourcePrivateDriverDataSize && res_buf == NULL) ||
       (qr.TotalPrivateDriverDataSize && tot_buf == NULL)) {
      printf("D12P-RTPRIV test=%s item=%s query_nt=0x%08lx open_nt=n/a reason=out_of_memory\n", test, item,
             (unsigned long)qnt);
   } else {
      memset(oi, 0, sizeof(oi));
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_rtpriv_kmt.hdevice;
      orr.hNtHandle = h;
      orr.NumAllocations = qr.NumAllocations;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = qr.PrivateRuntimeDataSize;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = qr.ResourcePrivateDriverDataSize;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = qr.TotalPrivateDriverDataSize;
      ont = g_rtpriv_kmt.OpenResourceFromNtHandle(&orr);
      if (ont == 0) {
         d12p_rtpriv_dwords(rt_line, sizeof(rt_line), rt_buf, qr.PrivateRuntimeDataSize);
         d12p_rtpriv_dwords(res_line, sizeof(res_line), res_buf, qr.ResourcePrivateDriverDataSize);
         printf("D12P-RTPRIV test=%s item=%s query_nt=0x%08lx open_nt=0x%08lx rt_bytes=%u dwords=%s "
                "res_bytes=%u res_dwords=%s\n",
                test, item, (unsigned long)qnt, (unsigned long)ont, (unsigned)qr.PrivateRuntimeDataSize,
                rt_buf != NULL ? rt_line : " none", (unsigned)qr.ResourcePrivateDriverDataSize,
                res_buf != NULL ? res_line : " none");
         if (orr.hResource != 0) {
            D3DKMT_DESTROYALLOCATION2 da;

            memset(&da, 0, sizeof(da));
            da.hDevice = g_rtpriv_kmt.hdevice;
            da.hResource = orr.hResource;
            (void)g_rtpriv_kmt.DestroyAllocation2(&da);
         }
      } else {
         printf("D12P-RTPRIV test=%s item=%s query_nt=0x%08lx open_nt=0x%08lx rt_bytes=%u res_bytes=%u\n", test,
                item, (unsigned long)qnt, (unsigned long)ont, (unsigned)qr.PrivateRuntimeDataSize,
                (unsigned)qr.ResourcePrivateDriverDataSize);
      }
   }
   free(tot_buf);
   free(res_buf);
   free(rt_buf);
}

/* 可继承的 NT 句柄：GENERIC_ALL，句柄随 CreateProcess 的继承表交给子进程（数值相同）。
 * 给了 -rtpriv 时取到句柄之后另打一行 D12P-RTPRIV（luid、test、item 只用于这一行；
 * luid 为空时不取样，-d3d11 的环境门与 -sharefence 这样传） */
static HRESULT
d12p_share_handle(ID3D12Device *dev, ID3D12DeviceChild *obj, const LUID *luid, const char *test,
                  const char *item, HANDLE *out)
{
   SECURITY_ATTRIBUTES sa;
   HRESULT hr;

   memset(&sa, 0, sizeof(sa));
   sa.nLength = (DWORD)sizeof(sa);
   sa.bInheritHandle = TRUE;
   *out = NULL;
   hr = dev->lpVtbl->CreateSharedHandle(dev, obj, &sa, GENERIC_ALL, NULL, out);
   if (SUCCEEDED(hr) && *out != NULL && g_share_rtpriv && luid != NULL)
      d12p_rtpriv_dump(luid, test, item, *out);
   return hr;
}

/* 目标适配器的 LUID（ctx 里的适配器描述），子进程按它自建设备 */
static LUID
d12p_share_luid(const D12P_CTX *ctx)
{
   DXGI_ADAPTER_DESC1 d;

   memset(&d, 0, sizeof(d));
   if (ctx != NULL && ctx->dxgi != NULL)
      ctx->dxgi->lpVtbl->GetDesc1(ctx->dxgi, &d);
   return d.AdapterLuid;
}

/* ---- 子进程的起与收割 -------------------------------------------------------- */

/* -share 与 -sharefence 共用的子进程起法与收割。子进程的标准输出与标准错误接同一条匿名
 * 管道；起子进程之后另起一个读线程，把管道内容一直读进按需增长的内存缓冲，直到子进程
 * 一侧的写端全部关闭（子进程退出）。原因：匿名管道的缓冲只有约 4 KiB（CreatePipe 的
 * nSize 为 0 时取缺省大小），父进程在等子进程的事件、等栅栏或做自己的 GPU 工作时不读
 * 管道，子进程写满缓冲后会阻塞在写调用里；开发板上开着详细档时，驱动经标准错误写出的
 * 日志在子进程打开共享对象之前就超过这个大小。读线程让父进程的等待逻辑与管道大小无关。 */

/* 收集子进程输出的上限：超过时其余字节丢弃并计数（子进程行写 output_dropped=1），子进程
 * 照样不阻塞。开发板详细档下一个子进程的输出约数 KiB，4 MiB 留足余量 */
#define D12P_CHILD_OUT_MAX (4u * 1024u * 1024u)
/* 收割时等读线程读完的上限：子进程退出后写端即关，读线程随即结束；超过这个时间说明写端
 * 仍被别的进程持有，改为叫停读线程 */
#define D12P_CHILD_READER_JOIN_MS 5000u
/* 叫停读线程：置 stop 后每隔 D12P_CHILD_READER_POLL_MS 取消一次它的同步读调用，直到它结束，
 * 总共最多 D12P_CHILD_READER_STOP_MS。单取消一次不够：读线程若正处在两次 ReadFile 之间，
 * 取消扑空，它随后再进 ReadFile 就会一直阻塞；stop 让它在下一轮开头退出，反复取消覆盖
 * "查过 stop、尚未进入 ReadFile"的窗口。 */
#define D12P_CHILD_READER_POLL_MS 100u
#define D12P_CHILD_READER_STOP_MS 5000u

typedef struct D12P_CHILD {
   HANDLE proc;                 /* 子进程句柄 */
   HANDLE rd;                   /* 管道读端，只由读线程读 */
   HANDLE reader;               /* 读线程 */
   DWORD pid;
   DWORD wd0;                   /* 看门狗的起点（GetTickCount），从起子进程算起 */
   volatile LONG stop;          /* 收割一步置 1：读线程在下一轮开头退出 */
   char *out;                   /* 子进程输出全文，以 NUL 结尾；收割之前只由读线程写 */
   size_t len, cap;
   unsigned long long dropped;  /* 超过 D12P_CHILD_OUT_MAX 丢弃的字节数 */
} D12P_CHILD;

/* 读线程：阻塞读管道，追加进 c->out，直到管道断开（子进程一侧写端全部关闭）、读调用被
 * 取消或 c->stop 被置位。收割一步等它结束之后才读 c->out，两边不同时访问，不需要锁 */
static DWORD WINAPI
d12p_child_reader(void *arg)
{
   D12P_CHILD *c = (D12P_CHILD *)arg;
   char chunk[4096];
   DWORD got;

   while (InterlockedCompareExchange(&c->stop, 0, 0) == 0 &&
          ReadFile(c->rd, chunk, (DWORD)sizeof(chunk), &got, NULL) && got > 0) {
      DWORD keep = got;

      if (c->len + keep + 1 > c->cap && c->cap < D12P_CHILD_OUT_MAX + 1) {
         size_t ncap = c->cap != 0 ? c->cap : 8192;
         char *n;

         while (ncap < c->len + keep + 1 && ncap < D12P_CHILD_OUT_MAX + 1)
            ncap *= 2;
         if (ncap > D12P_CHILD_OUT_MAX + 1)
            ncap = D12P_CHILD_OUT_MAX + 1;
         n = (char *)realloc(c->out, ncap);
         if (n != NULL) {
            c->out = n;
            c->cap = ncap;
         }
      }
      if (c->len + keep + 1 > c->cap)
         keep = c->cap > c->len + 1 ? (DWORD)(c->cap - c->len - 1) : 0;
      if (keep > 0) {
         memcpy(c->out + c->len, chunk, keep);
         c->len += keep;
         c->out[c->len] = '\0';
      }
      c->dropped += got - keep;
   }
   return 0;
}

/* 起子进程：命令行是本程序的路径加 args；继承表（PROC_THREAD_ATTRIBUTE_HANDLE_LIST）只放
 * 管道写端与 inherit 里的 n 个句柄，子进程拿到的句柄值与父进程相同。起来之后关掉父进程的
 * 写端（子进程退出后管道才会断）并起读线程。回 0 = 起来了，之后必须 d12p_child_reap；
 * 回 -1 = 管道、进程或读线程起不来，*gle 给原因（读线程起不来时已结束子进程）。 */
static int
d12p_child_start(D12P_CHILD *c, const char *args, const HANDLE *inherit, unsigned n, DWORD *gle)
{
   HANDLE wr = NULL, inh[8];
   LPPROC_THREAD_ATTRIBUTE_LIST al = NULL;
   SIZE_T asz = 0;
   int al_ok = 0;
   char exe[MAX_PATH];
   char cmd[MAX_PATH + 320];
   STARTUPINFOEXA si;
   PROCESS_INFORMATION pi;

   memset(c, 0, sizeof(*c));
   memset(&si, 0, sizeof(si));
   memset(&pi, 0, sizeof(pi));
   *gle = 0;
   if (n + 1 > sizeof(inh) / sizeof(inh[0])) {
      *gle = ERROR_INVALID_PARAMETER;
      return -1;
   }
   if (!CreatePipe(&c->rd, &wr, NULL, 0) || !SetHandleInformation(wr, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
      goto fail;
   InitializeProcThreadAttributeList(NULL, 1, 0, &asz); /* 只取大小（按约定回 FALSE） */
   al = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(asz);
   if (al == NULL || !InitializeProcThreadAttributeList(al, 1, 0, &asz))
      goto fail;
   al_ok = 1;
   inh[0] = wr;
   for (unsigned i = 0; i < n; i++)
      inh[1 + i] = inherit[i];
   if (!UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inh, (n + 1) * sizeof(HANDLE),
                                  NULL, NULL))
      goto fail;
   if (GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe)) == 0)
      goto fail;
   snprintf(cmd, sizeof(cmd), "\"%s\" %s", exe, args);
   si.StartupInfo.cb = sizeof(si);
   si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
   si.StartupInfo.hStdOutput = wr;
   si.StartupInfo.hStdError = wr;
   si.lpAttributeList = al;
   if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL,
                       &si.StartupInfo, &pi))
      goto fail;
   c->wd0 = GetTickCount();
   DeleteProcThreadAttributeList(al);
   free(al);
   al = NULL;
   CloseHandle(pi.hThread);
   CloseHandle(wr);
   wr = NULL;
   c->proc = pi.hProcess;
   c->pid = pi.dwProcessId;
   c->reader = CreateThread(NULL, 0, d12p_child_reader, c, 0, NULL);
   if (c->reader == NULL) {
      *gle = GetLastError();
      TerminateProcess(c->proc, 4);
      WaitForSingleObject(c->proc, 5000);
      CloseHandle(c->proc);
      CloseHandle(c->rd);
      memset(c, 0, sizeof(*c));
      return -1;
   }
   return 0;

fail:
   *gle = GetLastError();
   if (al != NULL) {
      if (al_ok)
         DeleteProcThreadAttributeList(al);
      free(al);
   }
   if (wr != NULL)
      CloseHandle(wr);
   if (c->rd != NULL)
      CloseHandle(c->rd);
   memset(c, 0, sizeof(*c));
   return -1;
}

/* 收割：等子进程退出，上限是 d12p_share_ms（-t 改）从起子进程算起的剩余时间，用完时
 * TerminateProcess（退出码 4）并置 *timed_out；再等读线程读完管道，打一行子进程行
 * "<tag> a<idx> child <label> pid=… exit=… timeout=… watchdog=… ms"，关进程句柄与管道。
 * 子进程的输出留在 c->out（d12p_child_output 取），用完 d12p_child_free。 */
static void
d12p_child_reap(D12P_CHILD *c, const char *tag, unsigned idx, const char *label, DWORD *code, int *timed_out)
{
   const DWORD elapsed = (DWORD)(GetTickCount() - c->wd0);
   const DWORD budget = elapsed < d12p_share_ms ? d12p_share_ms - elapsed : 0;

   *timed_out = 0;
   *code = (DWORD)-1;
   if (WaitForSingleObject(c->proc, budget) != WAIT_OBJECT_0) {
      TerminateProcess(c->proc, 4);
      WaitForSingleObject(c->proc, 5000);
      *timed_out = 1;
   }
   if (WaitForSingleObject(c->reader, D12P_CHILD_READER_JOIN_MS) != WAIT_OBJECT_0) {
      const DWORD s0 = GetTickCount();
      int joined = 0;

      InterlockedExchange(&c->stop, 1);
      while (!joined && (DWORD)(GetTickCount() - s0) < D12P_CHILD_READER_STOP_MS) {
         CancelSynchronousIo(c->reader);
         joined = WaitForSingleObject(c->reader, D12P_CHILD_READER_POLL_MS) == WAIT_OBJECT_0;
      }
      if (!joined) {
         /* 读线程停不下来：它还可能写 c 里的缓冲，c 又在调用方的栈上，继续运行不安全。
          * 写出原因后立即结束本进程，不无限等待。 */
         printf("%s a%u child %s pid=%lu reader_stuck=1 reason=pipe-read-not-cancelled join=%u ms stop=%u ms\n",
                tag, idx, label, (unsigned long)c->pid, D12P_CHILD_READER_JOIN_MS, D12P_CHILD_READER_STOP_MS);
         fflush(stdout);
         ExitProcess(1);
      }
   }
   GetExitCodeProcess(c->proc, code);
   printf("%s a%u child %s pid=%lu exit=0x%08lx timeout=%d watchdog=%u ms%s\n", tag, idx, label,
          (unsigned long)c->pid, (unsigned long)*code, *timed_out, d12p_share_ms,
          c->dropped != 0 ? " output_dropped=1" : "");
   CloseHandle(c->reader);
   CloseHandle(c->rd);
   CloseHandle(c->proc);
   c->reader = NULL;
   c->rd = NULL;
   c->proc = NULL;
}

/* 收割之后的子进程输出全文（没有输出时为空串） */
static const char *
d12p_child_output(const D12P_CHILD *c)
{
   return c->out != NULL ? c->out : "";
}

static void
d12p_child_free(D12P_CHILD *c)
{
   free(c->out);
   c->out = NULL;
   c->len = c->cap = 0;
}

/* 子进程的输出逐行 "    child: " 前缀转印（空行与行尾的 \r 不印）；回指向第一条以
 * "<child_tag> " 开头的关键行的指针，没有则 NULL */
static const char *
d12p_child_reprint(const char *out, const char *child_tag)
{
   const char *key = NULL;
   const char *p = out;
   const size_t tag = strlen(child_tag);

   while (p != NULL && *p != '\0') {
      const char *nl = strchr(p, '\n');
      size_t n = nl != NULL ? (size_t)(nl - p) : strlen(p);

      if (n > 0 && p[n - 1] == '\r')
         n--;
      if (n > 0) {
         printf("    child: %.*s\n", (int)n, p);
         if (key == NULL && n > tag + 1 && strncmp(p, child_tag, tag) == 0 && p[tag] == ' ')
            key = p;
      }
      if (nl == NULL)
         break;
      p = nl + 1;
   }
   return key;
}

/* -share 的子进程：起（内部参数 -sharechild）并收割，只继承管道写端与共享句柄。回 0 =
 * 起来了、退出码在 *code、输出在 *c（调用方用完 d12p_child_free）；回 -1 = 起不来，
 * *gle 给原因。 */
static int
d12p_share_spawn(unsigned idx, const char *name, unsigned long long handle, unsigned seed,
                 const LUID *luid, D12P_CHILD *c, DWORD *code, int *timed_out, DWORD *gle)
{
   char args[256], label[96];
   HANDLE inh[1];

   *timed_out = 0;
   *code = (DWORD)-1;
   inh[0] = (HANDLE)(uintptr_t)handle;
   snprintf(args, sizeof(args), "-sharechild %s 0x%llx 0x%x:0x%x 0x%x", name, handle,
            (unsigned)luid->HighPart, (unsigned)luid->LowPart, seed);
   if (d12p_child_start(c, args, inh, 1, gle) != 0)
      return -1;
   snprintf(label, sizeof(label), "name=%s", name);
   d12p_child_reap(c, D12P_SHARE_TAG, idx, label, code, timed_out);
   return 0;
}

/* 子进程的结果折进 why：过 = 起来了、没超时、退出码 0 且关键行 PASS。FAIL 的原因写
 * 子进程关键行里 step= 起的整段（step、hr、diff 都在），没有关键行时写退出码 */
static int
d12p_share_child_ok(int spawned, int timed_out, DWORD code, DWORD gle, const char *key,
                    char *why, size_t whysz)
{
   if (!spawned) {
      snprintf(why, whysz, "step=spawn hr=0x%08lx", (unsigned long)HRESULT_FROM_WIN32(gle));
      return 0;
   }
   if (timed_out) {
      snprintf(why, whysz, "step=child_timeout watchdog=%u ms", d12p_share_ms);
      return 0;
   }
   /* 关键行的形如 "D12P-SHARECHILD <名> PASS step=all hr=0x0"：PASS 在名字之后，按
    * " PASS " 找，不按固定偏移 */
   if (code == 0 && key != NULL && strstr(key, " PASS ") != NULL)
      return 1;
   if (key != NULL) {
      const char *st = strstr(key, "step=");

      if (st != NULL)
         snprintf(why, whysz, "child %.*s", (int)strcspn(st, "\r\n"), st);
      else
         snprintf(why, whysz, "step=child_exit code=0x%08lx", (unsigned long)code);
   } else {
      snprintf(why, whysz, "step=child_exit code=0x%08lx", (unsigned long)code);
   }
   return 0;
}

/* ---- 子测试 ------------------------------------------------------------------ */

/* share_caps：三项能力只打印、不判取值，PASS 只要求两次查询都成功 */
static void
d12p_share_caps(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_FEATURE_DATA_D3D12_OPTIONS4 opts4;
   HRESULT opts_hr, opts4_hr;
   char why[128] = "";

   (void)ctx;
   d12p_rtpriv_runtime_line(); /* -rtpriv：运行开始打本进程装载的运行时（设备已建出） */
   memset(&opts, 0, sizeof(opts));
   memset(&opts4, 0, sizeof(opts4));
   opts_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   opts4_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS4, &opts4, (UINT)sizeof(opts4));
   printf(D12P_SHARE_TAG " a%u test=share_caps opts_hr=0x%08lx", idx, (unsigned long)opts_hr);
   if (SUCCEEDED(opts_hr))
      printf(" cross_node=%u row_major=%u", (unsigned)opts.CrossNodeSharingTier,
             opts.CrossAdapterRowMajorTextureSupported ? 1u : 0u);
   printf(" opts4_hr=0x%08lx", (unsigned long)opts4_hr);
   if (SUCCEEDED(opts4_hr))
      printf(" compat_tier=%u", (unsigned)opts4.SharedResourceCompatibilityTier);
   printf("\n");
   if (FAILED(opts_hr))
      snprintf(why, sizeof(why), "opts_hr=0x%08lx", (unsigned long)opts_hr);
   else if (FAILED(opts4_hr))
      snprintf(why, sizeof(why), "opts4_hr=0x%08lx", (unsigned long)opts4_hr);
   d12p_test("share_caps", why[0] == '\0', why);
}

/* share_heap：共享堆的两个放置缓冲。种子 1 与 2 分别在偏移 0 与 64 KiB；子进程打开堆后
 * 在同样偏移放同样描述的缓冲比对 */
static void
d12p_share_heap(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC bdesc;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *p0 = NULL, *p1 = NULL, *up0 = NULL, *up1 = NULL;
   HANDLE sh = NULL;
   LUID luid;
   HRESULT heap_hr, p0_hr = E_FAIL, p1_hr = E_FAIL, up_hr = E_FAIL, close_hr = E_FAIL,
           handle_hr = E_FAIL;
   D12P_CHILD child;
   char why[192];
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   why[0] = '\0';
   luid = d12p_share_luid(ctx);
   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = 4u * D12P_SHARE_BUF_BYTES;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   heap_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap);
   d12p_buffer_desc(&bdesc, D12P_SHARE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      p0_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &bdesc, D3D12_RESOURCE_STATE_COMMON,
                                                NULL, &IID_ID3D12Resource, (void **)&p0);
      p1_hr = dev->lpVtbl->CreatePlacedResource(dev, heap, D12P_SHARE_BUF_BYTES, &bdesc,
                                                D3D12_RESOURCE_STATE_COMMON, NULL,
                                                &IID_ID3D12Resource, (void **)&p1);
   }
   if (SUCCEEDED(p0_hr) && SUCCEEDED(p1_hr))
      up_hr = d12p_share_upload_bytes(dev, D12P_SHARE_BUF_BYTES, 1u, &up0);
   if (SUCCEEDED(up_hr))
      up_hr = d12p_share_upload_bytes(dev, D12P_SHARE_BUF_BYTES, 2u, &up1);
   if (SUCCEEDED(up_hr))
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && p0 != NULL && p1 != NULL && up0 != NULL && up1 != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->CopyBufferRegion(cl, p0, 0, up0, 0, D12P_SHARE_BUF_BYTES);
      cl->lpVtbl->CopyBufferRegion(cl, p1, 0, up1, 0, D12P_SHARE_BUF_BYTES);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && p0 != NULL && p1 != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)heap, &luid, "share_heap", "heap", &sh);
   printf(D12P_SHARE_TAG " a%u test=share_heap heap_hr=0x%08lx place_hr=0x%08lx,0x%08lx up_hr=0x%08lx "
                         "close_hr=0x%08lx wait=%lu handle_hr=0x%08lx\n",
          idx, (unsigned long)heap_hr, (unsigned long)p0_hr, (unsigned long)p1_hr, (unsigned long)up_hr,
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, "share_heap", (unsigned long long)(uintptr_t)sh, 1u, &luid,
                                      &child, &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, sizeof(why));
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   } else if (why[0] == '\0') {
      if (!SUCCEEDED(heap_hr) || heap == NULL)
         snprintf(why, sizeof(why), "step=heap hr=0x%08lx", (unsigned long)heap_hr);
      else if (!SUCCEEDED(p0_hr) || !SUCCEEDED(p1_hr))
         snprintf(why, sizeof(why), "step=place hr=0x%08lx,0x%08lx", (unsigned long)p0_hr,
                  (unsigned long)p1_hr);
      else if (FAILED(up_hr))
         snprintf(why, sizeof(why), "step=upload hr=0x%08lx", (unsigned long)up_hr);
      else
         snprintf(why, sizeof(why), "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh); /* 等子进程退出之后才关 */
   if (up1 != NULL)
      up1->lpVtbl->Release(up1);
   if (up0 != NULL)
      up0->lpVtbl->Release(up0);
   if (p1 != NULL)
      p1->lpVtbl->Release(p1);
   if (p0 != NULL)
      p0->lpVtbl->Release(p0);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_draw_pass_destroy(&pass);
   d12p_test("share_heap", ok, ok ? "" : why);
}

/* share_buffer：共享的提交缓冲（种子 3） */
static void
d12p_share_buffer(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Resource *buf = NULL, *up = NULL;
   HANDLE sh = NULL;
   LUID luid;
   HRESULT create_hr, up_hr = E_FAIL, close_hr = E_FAIL, handle_hr = E_FAIL;
   D12P_CHILD child;
   char why[192];
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   why[0] = '\0';
   luid = d12p_share_luid(ctx);
   create_hr = d12p_share_buffer_create(dev, D12P_SHARE_BUF_BYTES, &buf);
   if (SUCCEEDED(create_hr) && buf != NULL)
      up_hr = d12p_share_upload_bytes(dev, D12P_SHARE_BUF_BYTES, 3u, &up);
   if (SUCCEEDED(up_hr))
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && buf != NULL && up != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->CopyBufferRegion(cl, buf, 0, up, 0, D12P_SHARE_BUF_BYTES);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && buf != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)buf, &luid, "share_buffer", "buffer", &sh);
   printf(D12P_SHARE_TAG " a%u test=share_buffer bytes=%llu create_hr=0x%08lx up_hr=0x%08lx "
                         "close_hr=0x%08lx wait=%lu handle_hr=0x%08lx\n",
          idx, (unsigned long long)D12P_SHARE_BUF_BYTES, (unsigned long)create_hr, (unsigned long)up_hr,
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, "share_buffer", (unsigned long long)(uintptr_t)sh, 3u, &luid,
                                      &child, &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, sizeof(why));
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   } else if (why[0] == '\0') {
      if (!SUCCEEDED(create_hr) || buf == NULL)
         snprintf(why, sizeof(why), "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(up_hr))
         snprintf(why, sizeof(why), "step=upload hr=0x%08lx", (unsigned long)up_hr);
      else
         snprintf(why, sizeof(why), "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   d12p_draw_pass_destroy(&pass);
   d12p_test("share_buffer", ok, ok ? "" : why);
}

/* 一例共享纹理的父进程一半：建纹理、写图样、取句柄、起子进程与收割；等子进程退出后才
 * 释放。why 写失败的一步（父进程各步或子进程的关键行）。返回 0 = 通过。 */
static int
d12p_share_tex_case(unsigned idx, ID3D12Device *dev, const LUID *luid, const char *test, const char *item,
                    DXGI_FORMAT fmt, unsigned w, unsigned h, unsigned mips, unsigned flags, unsigned seed,
                    char *why, size_t whysz)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SHARE_MAX_SUB];
   UINT rows[D12P_SHARE_MAX_SUB];
   UINT64 row_bytes[D12P_SHARE_MAX_SUB], total = 0;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Resource *tex = NULL, *up = NULL;
   HANDLE sh = NULL;
   HRESULT create_hr = E_FAIL, foot_hr = S_OK, up_hr = E_FAIL, close_hr = E_FAIL, handle_hr = E_FAIL;
   D12P_CHILD child;
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;
   unsigned nsub = mips;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   why[0] = '\0';
   create_hr = d12p_share_tex_create(dev, w, h, mips, fmt, (D3D12_RESOURCE_FLAGS)flags,
                                     D3D12_TEXTURE_LAYOUT_UNKNOWN, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL) {
      tex->lpVtbl->GetDesc(tex, &desc);
      if (desc.MipLevels != mips)
         foot_hr = E_FAIL; /* 与建的不一致：足迹表不能按请求的子资源数取 */
      else
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, fp, rows, row_bytes, &total);
      if (total == 0 || total > D12P_SHARE_MAX_BYTES)
         foot_hr = E_FAIL;
   }
   if (SUCCEEDED(create_hr) && SUCCEEDED(foot_hr))
      up_hr = d12p_share_upload_footprints(dev, total, nsub, fp, rows, row_bytes, seed, &up);
   if (SUCCEEDED(up_hr))
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && tex != NULL && up != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned s = 0; s < nsub; s++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = s;
         memset(&src, 0, sizeof(src));
         src.pResource = up;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[s];
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && tex != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex, luid, test, item, &sh);
   printf(D12P_SHARE_TAG " a%u test=%s item=%s %ux%u mips=%u fmt=%s flags=0x%x bytes=%llu "
                         "create_hr=0x%08lx up_hr=0x%08lx close_hr=0x%08lx wait=%lu handle_hr=0x%08lx\n",
          idx, test, item, w, h, mips, d12p_tex_format_name(fmt), flags, (unsigned long long)total,
          (unsigned long)create_hr, (unsigned long)up_hr, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, test, (unsigned long long)(uintptr_t)sh, seed, luid, &child,
                                      &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, whysz);
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   } else if (why[0] == '\0') {
      if (!SUCCEEDED(create_hr) || tex == NULL)
         snprintf(why, whysz, "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(foot_hr))
         snprintf(why, whysz, "step=footprint bytes=%llu", (unsigned long long)total);
      else if (FAILED(up_hr))
         snprintf(why, whysz, "step=upload hr=0x%08lx", (unsigned long)up_hr);
      else
         snprintf(why, whysz, "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* 三例渲染目标 / UAV / mip 链共用的一张表：子测试名、明细 item、格式、大小、资源标志与
 * 种子。share_tex_mips 的每级图样在种子上加子资源号（父与子同一口径） */
static const struct {
   const char *test;
   const char *item;
   DXGI_FORMAT fmt;
   unsigned w, h, mips;
   unsigned flags;
   unsigned seed;
} d12p_share_tex_cases[3] = {
   { "share_tex_rt", "rt", DXGI_FORMAT_B8G8R8A8_UNORM, 256u, 256u, 1u,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 4u },
   { "share_tex_uav", "uav", DXGI_FORMAT_R8G8B8A8_UNORM, 256u, 256u, 1u,
     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 5u },
   { "share_tex_mips", "mips", DXGI_FORMAT_R8G8B8A8_UNORM, 256u, 256u, 7u,
     D3D12_RESOURCE_FLAG_NONE, 6u },
};

static void
d12p_share_tex_rt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   ok = d12p_share_tex_case(idx, dev, &luid, d12p_share_tex_cases[0].test, d12p_share_tex_cases[0].item,
                            d12p_share_tex_cases[0].fmt, d12p_share_tex_cases[0].w,
                            d12p_share_tex_cases[0].h, d12p_share_tex_cases[0].mips,
                            d12p_share_tex_cases[0].flags, d12p_share_tex_cases[0].seed, why, sizeof(why));
   d12p_test("share_tex_rt", ok, ok ? "" : why);
}

static void
d12p_share_tex_uav(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   ok = d12p_share_tex_case(idx, dev, &luid, d12p_share_tex_cases[1].test, d12p_share_tex_cases[1].item,
                            d12p_share_tex_cases[1].fmt, d12p_share_tex_cases[1].w,
                            d12p_share_tex_cases[1].h, d12p_share_tex_cases[1].mips,
                            d12p_share_tex_cases[1].flags, d12p_share_tex_cases[1].seed, why, sizeof(why));
   d12p_test("share_tex_uav", ok, ok ? "" : why);
}

static void
d12p_share_tex_mips(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   ok = d12p_share_tex_case(idx, dev, &luid, d12p_share_tex_cases[2].test, d12p_share_tex_cases[2].item,
                            d12p_share_tex_cases[2].fmt, d12p_share_tex_cases[2].w,
                            d12p_share_tex_cases[2].h, d12p_share_tex_cases[2].mips,
                            d12p_share_tex_cases[2].flags, d12p_share_tex_cases[2].seed, why, sizeof(why));
   d12p_test("share_tex_mips", ok, ok ? "" : why);
}

/* share_tex_fmt：三种格式的 64×64，各一例（跨 API 格式集合 TIER_1 的 R8_TYPELESS 族含
 * R8_UNORM）。三例各起一次子进程，都过才 PASS；原因写第一例失败的 why */
static void
d12p_share_tex_fmt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const struct {
      const char *item;
      DXGI_FORMAT fmt;
      unsigned seed;
   } cases[3] = {
      { "r10g10b10a2", DXGI_FORMAT_R10G10B10A2_UNORM, 0x11u },
      { "r16g16b16a16", DXGI_FORMAT_R16G16B16A16_FLOAT, 0x22u },
      { "r8", DXGI_FORMAT_R8_UNORM, 0x33u },
   };
   LUID luid = d12p_share_luid(ctx);
   char why[192], one[192];
   int ok = 1;

   for (unsigned i = 0; i < 3; i++) {
      const int pass =
          d12p_share_tex_case(idx, dev, &luid, "share_tex_fmt", cases[i].item, cases[i].fmt, 64u, 64u, 1u,
                              D3D12_RESOURCE_FLAG_NONE, cases[i].seed, one, sizeof(one));

      if (!pass && ok) {
         memcpy(why, one, sizeof(why));
         ok = 0;
      }
   }
   d12p_test("share_tex_fmt", ok, ok ? "" : why);
}

/* share_tex_ds 的四例：64×64 的 D32_FLOAT 与 D16_UNORM（一个平面）、D24_UNORM_S8_UINT 与
 * D32_FLOAT_S8X24_UINT（深度与模板两个平面），ALLOW_DEPTH_STENCIL。父进程按深度 0.5、模板 3
 * 清，子进程打开后把各平面拷进回读缓冲比对；全符之后子进程在自己的设备上清成深度 0.25、
 * 模板 5（反向写），父进程等它退出之后再读回比对——两侧读写同一份内容才算通过。
 *
 * 期望的编码不手算，由脚本按两次清除值算出：0.5 的 32 位浮点位型是 0x3F000000、0.25 是
 * 0x3E800000；24 位与 16 位 UNORM 的乘积按清除值定，0.5 的两种都是 .5（8388607.5 与
 * 32767.5），0.25 的两种都是 .75（4194303.75 与 16383.75），取最近值时两种舍入都收，两种
 * 取值并列写出。24 位深度的平面每像素 4 字节，高 8 位是填充，不比 */

/* 两次清除的期望编码：序号 0 是父进程的 0.5 与 3，序号 1 是子进程反向写的 0.25 与 5 */
#define D12P_SHARE_DS_PARENT 0u
#define D12P_SHARE_DS_CHILD  1u
#define D12P_SHARE_DS_CLEARS 2u
static const struct {
   float depth;            /* ClearDepthStencilView 的 Depth */
   const char *depth_text; /* 同一个值，打明细行时用 */
   unsigned d32;           /* 32 位浮点深度的位型 */
   unsigned d24[2];        /* 24 位深度的两种取近 */
   unsigned d16[2];        /* 16 位深度的两种取近 */
   unsigned stencil;       /* 模板值 */
} d12p_share_ds_clears[D12P_SHARE_DS_CLEARS] = {
   { 0.5f, "0.5", 0x3F000000u, { 0x007FFFFFu, 0x00800000u }, { 0x7FFFu, 0x8000u }, 3u },
   { 0.25f, "0.25", 0x3E800000u, { 0x003FFFFFu, 0x00400000u }, { 0x3FFFu, 0x4000u }, 5u },
};

/* 一次深度模板读回的读数：纹理格式、平面数、两平面的足迹格式与行距、首像素的深度字与
 * 模板字节。足迹格式由 GetCopyableFootprints 交回，按它选每像素的字节数与比法 */
typedef struct D12P_SHARE_DS_READING {
   DXGI_FORMAT fmt;       /* 纹理格式 */
   unsigned planes;       /* 平面数（子资源号即平面号） */
   unsigned row_pitch[2]; /* 两平面的足迹行距，单平面时第二项为 0 */
   unsigned fp_fmt[2];    /* 两平面的足迹格式号 */
   unsigned depth0;       /* 首像素的深度字（16 位的平面按读到的值零扩展） */
   unsigned stencil0;     /* 首像素的模板字节，单平面时为 0 */
} D12P_SHARE_DS_READING;

/* 足迹格式的读回比法：1 = 32 位浮点深度按位比，2 = 24 位深度比低 24 位，3 = 16 位深度按
 * 两种取近比，4 = 8 位模板逐字节比；0 = 表外（不回读）。bpp 写每像素的字节数。
 * 运行时给两平面深度模板交回的是无类型格式（电脑 WARP 实测：平面 0 是 R32_TYPELESS、平面 1
 * 是 R8_TYPELESS；单平面的 D32_FLOAT 与 D16_UNORM 交回带 D 的格式），R32_TYPELESS 的比法按
 * 纹理格式定：D32_FLOAT 与 D32_FLOAT_S8X24_UINT 的深度都是 32 位浮点，D24_UNORM_S8_UINT 的
 * 是 24 位 */
static unsigned
d12p_share_ds_fp_kind(DXGI_FORMAT tex_fmt, DXGI_FORMAT fp_fmt, unsigned *bpp)
{
   switch (fp_fmt) {
   case DXGI_FORMAT_D24_UNORM_S8_UINT:
   case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
   case DXGI_FORMAT_R24G8_TYPELESS:
      *bpp = 4;
      return 2;
   case DXGI_FORMAT_R32_TYPELESS:
      *bpp = 4;
      if (tex_fmt == DXGI_FORMAT_D32_FLOAT || tex_fmt == DXGI_FORMAT_D32_FLOAT_S8X24_UINT)
         return 1;
      return 2;
   case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
   case DXGI_FORMAT_R32G8X24_TYPELESS:
   case DXGI_FORMAT_D32_FLOAT:
   case DXGI_FORMAT_R32_FLOAT:
   case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
      *bpp = 4;
      return 1;
   case DXGI_FORMAT_D16_UNORM:
   case DXGI_FORMAT_R16_UNORM:
      *bpp = 2;
      return 3;
   case DXGI_FORMAT_R8_TYPELESS:
   case DXGI_FORMAT_R8_UINT:
   case DXGI_FORMAT_R8_UNORM:
      *bpp = 1;
      return 4;
   default:
      *bpp = 0;
      return 0;
   }
}

/* 一个像素的读数是否等于第 clear 次清除的期望值 */
static int
d12p_share_ds_pixel_ok(unsigned kind, const unsigned char *at, unsigned clear)
{
   const unsigned want = d12p_share_ds_clears[clear].stencil;
   unsigned v;

   switch (kind) {
   case 1:
      memcpy(&v, at, sizeof(v));
      return v == d12p_share_ds_clears[clear].d32;
   case 2:
      memcpy(&v, at, sizeof(v));
      v &= 0x00FFFFFFu;
      return v == d12p_share_ds_clears[clear].d24[0] || v == d12p_share_ds_clears[clear].d24[1];
   case 3:
      v = (unsigned)at[0] | ((unsigned)at[1] << 8);
      return v == d12p_share_ds_clears[clear].d16[0] || v == d12p_share_ds_clears[clear].d16[1];
   default:
      return at[0] == want;
   }
}

/* 读回一张深度模板纹理的各平面，与第 clear 次清除的期望值逐像素比对。平面数按纹理格式
 * （带模板的两种格式为 2，子资源号即平面号），每像素的字节数与比法按 GetCopyableFootprints
 * 交回的足迹格式，整平面拷进回读堆（COMMON→COPY_SOURCE→COMMON）。回 0 = 全符；step 写失败
 * 的一步（format、readback、run、map、compare），hr 写返回值，bad 写不符的像素数 */
static int
d12p_share_ds_readback(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *tex, unsigned clear,
                       D12P_SHARE_DS_READING *rd, const char **step, HRESULT *hr, UINT64 *bad)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[2];
   UINT rows[2];
   UINT64 row_bytes[2], total = 0;
   unsigned kind[2], bpp[2];
   ID3D12Resource *rb = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RANGE all, none = { 0, 0 };
   void *m = NULL;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(fp, 0, sizeof(fp));
   *bad = 0;
   tex->lpVtbl->GetDesc(tex, &desc);
   rd->fmt = desc.Format;
   if (desc.Format == DXGI_FORMAT_D24_UNORM_S8_UINT || desc.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT)
      rd->planes = 2;
   else if (desc.Format == DXGI_FORMAT_D32_FLOAT || desc.Format == DXGI_FORMAT_D16_UNORM)
      rd->planes = 1;
   else {
      *hr = E_FAIL;
      *step = "format";
      return 1;
   }
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, rd->planes, 0, fp, rows, row_bytes, &total);
   {
      int known = 1;

      for (unsigned p = 0; p < rd->planes; p++) {
         rd->fp_fmt[p] = (unsigned)fp[p].Footprint.Format;
         rd->row_pitch[p] = (unsigned)fp[p].Footprint.RowPitch;
         kind[p] = d12p_share_ds_fp_kind(desc.Format, fp[p].Footprint.Format, &bpp[p]);
         if (kind[p] == 0)
            known = 0;
      }
      if (!known) {
         /* 足迹格式不在表内：打的 fp_fmt 就是运行时交回的格式号 */
         *hr = E_FAIL;
         *step = "format";
         return 1;
      }
   }
   if (total == 0 || total > D12P_SHARE_MAX_BYTES) {
      *hr = E_FAIL;
      *step = "readback";
      return 1;
   }
   *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (!SUCCEEDED(*hr) || rb == NULL) {
      *step = "readback";
      goto done;
   }
   *hr = d12p_draw_pass_create(dev, &pass);
   if (!SUCCEEDED(*hr) || pass.list == NULL) {
      *step = "run";
      goto done;
   }
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   for (unsigned p = 0; p < rd->planes; p++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp[p];
      memset(&src, 0, sizeof(src));
      src.pResource = tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = p;
      pass.list->lpVtbl->CopyTextureRegion(pass.list, &dst, 0, 0, 0, &src, NULL);
   }
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
   {
      const HRESULT close_hr = pass.list->lpVtbl->Close(pass.list);

      d12p_cmd_execute_wait(dev, q, pass.list, &run);
      if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0) {
         *hr = FAILED(close_hr) ? close_hr : E_FAIL;
         *step = "run";
         goto done;
      }
   }
   all.Begin = 0;
   all.End = (SIZE_T)total;
   *hr = rb->lpVtbl->Map(rb, 0, &all, &m);
   if (FAILED(*hr) || m == NULL) {
      *step = "map";
      *bad = (UINT64)desc.Width * desc.Height * rd->planes;
      goto done;
   }
   for (unsigned p = 0; p < rd->planes; p++) {
      const UINT64 npx = (UINT64)row_bytes[p] / bpp[p];
      const UINT64 ncmp = npx < desc.Width ? npx : desc.Width;

      /* 行有效字节放不下整行像素时，缺的像素按不符计 */
      if (npx < desc.Width)
         *bad += (UINT64)desc.Width - npx;
      for (UINT y = 0; y < rows[p]; y++) {
         const unsigned char *line = (const unsigned char *)m + (SIZE_T)fp[p].Offset +
                                     (SIZE_T)y * fp[p].Footprint.RowPitch;

         for (UINT x = 0; x < (UINT)ncmp; x++) {
            const unsigned char *at = line + (SIZE_T)x * bpp[p];

            if (y == 0 && x == 0) {
               if (kind[p] == 4) {
                  if (p == 1)
                     rd->stencil0 = at[0];
               } else if (kind[p] == 3) {
                  rd->depth0 = (unsigned)at[0] | ((unsigned)at[1] << 8);
               } else {
                  unsigned v;

                  memcpy(&v, at, sizeof(v));
                  rd->depth0 = v;
               }
            }
            if (!d12p_share_ds_pixel_ok(kind[p], at, clear))
               (*bad)++;
         }
      }
   }
   *step = "compare";
   rb->lpVtbl->Unmap(rb, 0, &none);
   m = NULL;
   *hr = S_OK;

done:
   if (m != NULL && rb != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   return (*hr == S_OK && *bad == 0) ? 0 : 1;
}

/* 一例共享深度模板纹理的父进程一半：建纹理、按 DSV 清成第 D12P_SHARE_DS_PARENT 组的期望值、
 * 取句柄、起子进程与收割；子进程读回全符并在它的设备上反向写之后，父进程读回比对；等子进程
 * 退出后才释放。why 写失败的一步。返回 1 = 通过 */
static int
d12p_share_ds_case(unsigned idx, ID3D12Device *dev, const LUID *luid, const char *item, DXGI_FORMAT fmt,
                   char *why, size_t whysz)
{
   D3D12_DESCRIPTOR_HEAP_DESC hdesc;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *tex = NULL;
   HANDLE sh = NULL;
   HRESULT create_hr, heap_hr = E_FAIL, close_hr = E_FAIL, handle_hr = E_FAIL;
   D12P_CHILD child;
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;
   const int stencil = fmt == DXGI_FORMAT_D24_UNORM_S8_UINT || fmt == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
   /* 两种适配器都期望打开成功：本驱动按同一组建图参数重建，WARP 本来就打开。子进程对拒绝
    * 照旧核自己的两个条件（E_OUTOFMEMORY 且设备不移除），驱动退回拒绝时下面按 step=outcome
    * 报失败，原因里带着子进程打的那一段 */
   const char *expected = "outcome=opened";

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(&dsv, 0, sizeof(dsv));
   why[0] = '\0';
   create_hr = d12p_share_tex_create(dev, 64u, 64u, 1u, fmt, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                     D3D12_TEXTURE_LAYOUT_UNKNOWN, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL) {
      memset(&hdesc, 0, sizeof(hdesc));
      hdesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
      hdesc.NumDescriptors = 1;
      hdesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
      heap_hr = dev->lpVtbl->CreateDescriptorHeap(dev, &hdesc, &IID_ID3D12DescriptorHeap, (void **)&heap);
   }
   if (SUCCEEDED(heap_hr) && heap != NULL)
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && heap != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &dsv);
      dev->lpVtbl->CreateDepthStencilView(dev, tex, NULL, dsv);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearDepthStencilView(cl, dsv,
                                        stencil ? (D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL)
                                                : D3D12_CLEAR_FLAG_DEPTH,
                                        d12p_share_ds_clears[D12P_SHARE_DS_PARENT].depth,
                                        (UINT8)d12p_share_ds_clears[D12P_SHARE_DS_PARENT].stencil, 0, NULL);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && tex != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex, luid, "share_tex_ds", item, &sh);
   printf(D12P_SHARE_TAG " a%u test=share_tex_ds item=%s 64x64 fmt=%s depth=%s stencil=%u create_hr=0x%08lx "
                         "dsv_heap_hr=0x%08lx close_hr=0x%08lx wait=%lu handle_hr=0x%08lx\n",
          idx, item, d12p_tex_format_name(fmt), d12p_share_ds_clears[D12P_SHARE_DS_PARENT].depth_text,
          stencil ? d12p_share_ds_clears[D12P_SHARE_DS_PARENT].stencil : 0u,
          (unsigned long)create_hr, (unsigned long)heap_hr, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, "share_tex_ds", (unsigned long long)(uintptr_t)sh, 0u, luid,
                                      &child, &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, whysz);
      /* 期望：子进程打开成功并读回一致。子进程对两种结果都核过各自的条件，这里只核结果是
       * 期望的那一种 */
      if (ok) {
         const char *got = key != NULL ? strstr(key, "outcome=") : NULL;

         if (got == NULL || strncmp(got, expected, strlen(expected)) != 0) {
            snprintf(why, whysz, "step=outcome expected %s, child reported %.*s", expected,
                     got != NULL ? (int)strcspn(got, "\r\n") : 4, got != NULL ? got : "none");
            ok = 0;
         }
      }
      /* 反向写：子进程在它的设备上把那几张平面清成 0.25 与 5 并等到完成才退出，这里用自己的
       * 设备读回，与子进程读回用同一份函数 */
      if (ok) {
         D12P_SHARE_DS_READING after;
         const char *rb_step = "readback";
         HRESULT rb_hr = E_FAIL;
         UINT64 rb_bad = 0;

         memset(&after, 0, sizeof(after));
         d12p_share_ds_readback(dev, pass.queue, tex, D12P_SHARE_DS_CHILD, &after, &rb_step, &rb_hr, &rb_bad);
         printf(D12P_SHARE_TAG " a%u test=share_tex_ds item=%s readback depth0=0x%08x stencil0=%u bad=%llu\n",
                idx, item, after.depth0, after.stencil0, (unsigned long long)rb_bad);
         if (rb_bad != 0 || strcmp(rb_step, "compare") != 0)
            ok = 0;
         if (!ok) {
            if (strcmp(rb_step, "compare") == 0)
               snprintf(why, whysz, "step=readback bad=%llu", (unsigned long long)rb_bad);
            else
               snprintf(why, whysz, "step=readback %s hr=0x%08lx", rb_step, (unsigned long)rb_hr);
         }
      }
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   } else if (why[0] == '\0') {
      if (!SUCCEEDED(create_hr) || tex == NULL)
         snprintf(why, whysz, "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (!SUCCEEDED(heap_hr) || heap == NULL)
         snprintf(why, whysz, "step=dsv_heap hr=0x%08lx", (unsigned long)heap_hr);
      else
         snprintf(why, whysz, "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* share_tex_ds：四例都过才 PASS；原因写第一例失败的 why */
static void
d12p_share_tex_ds(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const struct {
      const char *item;
      DXGI_FORMAT fmt;
   } cases[4] = {
      { "d32", DXGI_FORMAT_D32_FLOAT },
      { "d16", DXGI_FORMAT_D16_UNORM },
      { "d24s8", DXGI_FORMAT_D24_UNORM_S8_UINT },
      { "d32s8", DXGI_FORMAT_D32_FLOAT_S8X24_UINT },
   };
   LUID luid = d12p_share_luid(ctx);
   char why[192], one[192];
   int ok = 1;

   for (unsigned i = 0; i < 4; i++) {
      const int pass = d12p_share_ds_case(idx, dev, &luid, cases[i].item, cases[i].fmt, one, sizeof(one));

      if (!pass && ok) {
         memcpy(why, one, sizeof(why));
         ok = 0;
      }
   }
   d12p_test("share_tex_ds", ok, ok ? "" : why);
}

/* share_tex_1d、share_tex_3d 与 share_tex_msaa：可共享布局表只表达二维单采样颜色布局，
 * 这三种形状由本驱动按同一组建图参数重建（描述块布局类别 4）。父进程建共享纹理、写图样
 * 或清成已知颜色、取句柄、起子进程；子进程打开后按同一口径读回比对。
 *
 *   - share_tex_1d：256×1 的 R8G8B8A8_UNORM，一维、一个子资源，按足迹写图样（种子 0x51）；
 *   - share_tex_3d：32×32×4 的 R8G8B8A8_UNORM，三维、四个子资源（深度 4），各子资源的
 *     图样在种子上加子资源号（种子 0x52）；
 *   - share_tex_msaa：64×64、4 采样的 R8G8B8A8_UNORM 渲染目标，父进程清成
 *     (64, 128, 192, 255) 的字节值，子进程把它解析（ResolveSubresource）成单采样纹理后
 *     读回首像素比对。
 *
 * 三项都期望打开成功并读回一致：本驱动写类别 4，WARP 本来就打开。三项各打一行
 * D12P-SHARE 明细，子进程的关键行折进 TEST 行。 */

/* 多采样那一例的清除值与期望字节：清除值取 64/255、128/255、192/255 与 1.0，
 * R8G8B8A8_UNORM 的最近取值就是 64、128、192、255，不依赖舍入方式 */
static const float d12p_share_msaa_clear[4] = { 64.0f / 255.0f, 128.0f / 255.0f,
                                                192.0f / 255.0f, 1.0f };
static const unsigned char d12p_share_msaa_bytes[4] = { 64u, 128u, 192u, 255u };

/* 一张纹理的子资源数：一维与二维是 mip 级数 × DepthOrArraySize（层数），三维只有 mip
 * 级数——D3D12 把三维纹理的深度算在子资源内部，不另分子资源（与
 * d3d12_texture_rules_subresource_count 同一口径）。DepthOrArraySize 为 0 时按 1 算。 */
static unsigned
d12p_share_tex_subresources(const D3D12_RESOURCE_DESC *desc)
{
   if (desc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D)
      return (unsigned)desc->MipLevels;
   return (unsigned)desc->MipLevels * (desc->DepthOrArraySize != 0 ? desc->DepthOrArraySize : 1u);
}

/* 按描述建共享提交纹理（堆标志 SHARED），维度取描述的一维、二维或三维 */
static HRESULT
d12p_share_tex_create_shape(ID3D12Device *dev, const D3D12_RESOURCE_DESC *desc, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_SHARED, desc,
                                               D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                               (void **)out);
}

/* 一维与三维的父进程一半：按描述建纹理、按足迹写 nsub 个子资源的图样、取句柄、起子进程
 * 并收割。返回 0 = 通过；why 写失败的一步 */
static int
d12p_share_tex_shape_case(unsigned idx, ID3D12Device *dev, const LUID *luid, const char *test,
                          const char *item, const D3D12_RESOURCE_DESC *shape, unsigned seed,
                          char *why, size_t whysz)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SHARE_MAX_SUB];
   UINT rows[D12P_SHARE_MAX_SUB];
   UINT64 row_bytes[D12P_SHARE_MAX_SUB], total = 0;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Resource *tex = NULL, *up = NULL;
   HANDLE sh = NULL;
   HRESULT create_hr = E_FAIL, foot_hr = S_OK, up_hr = E_FAIL, close_hr = E_FAIL, handle_hr = E_FAIL;
   D12P_CHILD child;
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;
   unsigned nsub = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   why[0] = 0;
   create_hr = d12p_share_tex_create_shape(dev, shape, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL) {
      tex->lpVtbl->GetDesc(tex, &desc);
      nsub = d12p_share_tex_subresources(&desc);
      if (desc.MipLevels != shape->MipLevels || desc.DepthOrArraySize != shape->DepthOrArraySize ||
          nsub == 0 || nsub > D12P_SHARE_MAX_SUB)
         foot_hr = E_FAIL; /* 与建的不一致：足迹表不能按请求的子资源数取 */
      else
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, fp, rows, row_bytes, &total);
      if (total == 0 || total > D12P_SHARE_MAX_BYTES)
         foot_hr = E_FAIL;
   }
   if (SUCCEEDED(create_hr) && SUCCEEDED(foot_hr))
      up_hr = d12p_share_upload_footprints(dev, total, nsub, fp, rows, row_bytes, seed, &up);
   if (SUCCEEDED(up_hr))
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && tex != NULL && up != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned s = 0; s < nsub; s++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = s;
         memset(&src, 0, sizeof(src));
         src.pResource = up;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[s];
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && tex != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex, luid, test, item, &sh);
   printf(D12P_SHARE_TAG " a%u test=%s item=%s %llux%ux%u mips=%u fmt=%s flags=0x%x subs=%u bytes=%llu "
                         "create_hr=0x%08lx up_hr=0x%08lx close_hr=0x%08lx wait=%lu handle_hr=0x%08lx\n",
          idx, test, item, (unsigned long long)shape->Width, shape->Height, shape->DepthOrArraySize,
          shape->MipLevels, d12p_tex_format_name(shape->Format), (unsigned)shape->Flags, nsub,
          (unsigned long long)total, (unsigned long)create_hr, (unsigned long)up_hr,
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, test, (unsigned long long)(uintptr_t)sh, seed, luid, &child,
                                      &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, whysz);
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   } else if (why[0] == 0) {
      if (!SUCCEEDED(create_hr) || tex == NULL)
         snprintf(why, whysz, "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(foot_hr))
         snprintf(why, whysz, "step=footprint subs=%u bytes=%llu", nsub,
                  (unsigned long long)total);
      else if (FAILED(up_hr))
         snprintf(why, whysz, "step=upload hr=0x%08lx", (unsigned long)up_hr);
      else
         snprintf(why, whysz, "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* share_tex_msaa 的父进程一半：建 4 采样的共享渲染目标、清成已知颜色、取句柄、起子进程。
 * 返回 0 = 通过；why 写失败的一步 */
static int
d12p_share_msaa_case(unsigned idx, ID3D12Device *dev, const LUID *luid, unsigned samples,
                     char *why, size_t whysz)
{
   D3D12_DESCRIPTOR_HEAP_DESC hdesc;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_RESOURCE_DESC shape;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *tex = NULL;
   HANDLE sh = NULL;
   HRESULT create_hr, heap_hr = E_FAIL, close_hr = E_FAIL, handle_hr = E_FAIL;
   D12P_CHILD child;
   const char *key = NULL;
   DWORD code = (DWORD)-1, gle = 0;
   int timed_out = 0, spawned = 0, ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(&rtv, 0, sizeof(rtv));
   memset(&hdesc, 0, sizeof(hdesc));
   why[0] = 0;
   d12p_tex_texture_desc(&shape, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 64u, 64u, 1u, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, samples, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   create_hr = d12p_share_tex_create_shape(dev, &shape, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL) {
      hdesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
      hdesc.NumDescriptors = 1;
      hdesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
      heap_hr = dev->lpVtbl->CreateDescriptorHeap(dev, &hdesc, &IID_ID3D12DescriptorHeap, (void **)&heap);
   }
   if (SUCCEEDED(heap_hr) && heap != NULL)
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && heap != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &rtv);
      dev->lpVtbl->CreateRenderTargetView(dev, tex, NULL, rtv);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->ClearRenderTargetView(cl, rtv, d12p_share_msaa_clear, 0, NULL);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && tex != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex, luid, "share_tex_msaa", "msaa", &sh);
   printf(D12P_SHARE_TAG " a%u test=share_tex_msaa item=msaa 64x64 samples=%u fmt=%s clear=%u,%u,%u,%u "
                         "create_hr=0x%08lx rtv_heap_hr=0x%08lx close_hr=0x%08lx wait=%lu "
                         "handle_hr=0x%08lx\n",
          idx, samples, d12p_tex_format_name(DXGI_FORMAT_R8G8B8A8_UNORM), d12p_share_msaa_bytes[0],
          d12p_share_msaa_bytes[1], d12p_share_msaa_bytes[2], d12p_share_msaa_bytes[3],
          (unsigned long)create_hr, (unsigned long)heap_hr, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)handle_hr);
   if (SUCCEEDED(handle_hr) && sh != NULL) {
      const int rc = d12p_share_spawn(idx, "share_tex_msaa", (unsigned long long)(uintptr_t)sh, 0u, luid,
                                      &child, &code, &timed_out, &gle);

      spawned = (rc == 0);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SHARE_CHILD_TAG);
      ok = d12p_share_child_ok(spawned, timed_out, code, gle, key, why, whysz);
      d12p_child_free(&child);
   } else if (why[0] == 0) {
      if (!SUCCEEDED(create_hr) || tex == NULL)
         snprintf(why, whysz, "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (!SUCCEEDED(heap_hr) || heap == NULL)
         snprintf(why, whysz, "step=rtv_heap hr=0x%08lx", (unsigned long)heap_hr);
      else
         snprintf(why, whysz, "step=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)run.wait);
   }
   if (sh != NULL)
      CloseHandle(sh);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

static void
d12p_share_tex_1d(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_RESOURCE_DESC shape;
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   d12p_tex_texture_desc(&shape, D3D12_RESOURCE_DIMENSION_TEXTURE1D, 256u, 1u, 1u, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   ok = d12p_share_tex_shape_case(idx, dev, &luid, "share_tex_1d", "1d", &shape, 0x51u, why, sizeof(why));
   d12p_test("share_tex_1d", ok, ok ? "" : why);
}

static void
d12p_share_tex_3d(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_RESOURCE_DESC shape;
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   d12p_tex_texture_desc(&shape, D3D12_RESOURCE_DIMENSION_TEXTURE3D, 32u, 32u, 4u, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   ok = d12p_share_tex_shape_case(idx, dev, &luid, "share_tex_3d", "3d", &shape, 0x52u, why, sizeof(why));
   d12p_test("share_tex_3d", ok, ok ? "" : why);
}

static void
d12p_share_tex_msaa(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   char why[192];
   int ok;

   ok = d12p_share_msaa_case(idx, dev, &luid, 4u, why, sizeof(why));
   d12p_test("share_tex_msaa", ok, ok ? "" : why);
}

/* share_cross_adapter：只记录、不判（计入 pass）。四步各打一行 hr：DEFAULT 与 CUSTOM L0
 * NOT_AVAILABLE 两种堆属性下的跨适配器堆、其上的 ALLOW_CROSS_ADAPTER 缓冲与行主序的
 * ALLOW_CROSS_ADAPTER 提交纹理 */
static void
d12p_share_cross_adapter(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_HEAP_DESC hdesc;
   D3D12_RESOURCE_DESC bdesc;
   ID3D12Heap *heap_def = NULL, *heap_custom = NULL;
   ID3D12Resource *buf = NULL, *tex = NULL;
   HRESULT def_hr, cust_hr, buf_hr = E_FAIL, tex_hr;

   (void)ctx;
   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = 4u * D12P_SHARE_BUF_BYTES;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   /* 跨适配器堆：标志 SHARED | SHARED_CROSS_ADAPTER，即 ALLOW_ALL_BUFFERS_AND_TEXTURES；
    * 两种堆属性各建一次，DEFAULT 与 CUSTOM L0 NOT_AVAILABLE */
   hdesc.Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   def_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap_def);
   printf(D12P_SHARE_TAG " a%u test=share_cross_adapter item=heap_default type=default flags=0x%x "
                         "hr=0x%08lx\n",
          idx, (unsigned)hdesc.Flags, (unsigned long)def_hr);
   hdesc.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
   hdesc.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_NOT_AVAILABLE;
   hdesc.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   cust_hr = dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)&heap_custom);
   printf(D12P_SHARE_TAG " a%u test=share_cross_adapter item=heap_custom type=custom_l0_na flags=0x%x "
                         "hr=0x%08lx\n",
          idx, (unsigned)hdesc.Flags, (unsigned long)cust_hr);
   d12p_buffer_desc(&bdesc, D12P_SHARE_BUF_BYTES, D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER);
   if (SUCCEEDED(def_hr) && heap_def != NULL)
      buf_hr = dev->lpVtbl->CreatePlacedResource(dev, heap_def, 0, &bdesc, D3D12_RESOURCE_STATE_COMMON,
                                                 NULL, &IID_ID3D12Resource, (void **)&buf);
   printf(D12P_SHARE_TAG " a%u test=share_cross_adapter item=buffer bytes=%llu flags=0x%x hr=0x%08lx\n",
          idx, (unsigned long long)D12P_SHARE_BUF_BYTES, (unsigned)bdesc.Flags, (unsigned long)buf_hr);
   tex_hr = d12p_share_tex_create(dev, 64u, 64u, 1u, DXGI_FORMAT_R8G8B8A8_UNORM,
                                  D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER, D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                                  &tex);
   tex_hr = (SUCCEEDED(tex_hr) && tex == NULL) ? E_FAIL : tex_hr;
   printf(D12P_SHARE_TAG " a%u test=share_cross_adapter item=texture fmt=%s layout=row_major flags=0x%x "
                         "hr=0x%08lx\n",
          idx, d12p_tex_format_name(DXGI_FORMAT_R8G8B8A8_UNORM),
          (unsigned)D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER, (unsigned long)tex_hr);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (heap_def != NULL)
      heap_def->lpVtbl->Release(heap_def);
   if (heap_custom != NULL)
      heap_custom->lpVtbl->Release(heap_custom);
   d12p_test("share_cross_adapter", 1, ""); /* 只记录：四步的 hr 在上面的 INFO 行里 */
}

/* ---- 子进程 ------------------------------------------------------------------ */

/* 子进程按 LUID 找适配器、自建 11_0 设备与直接队列。失败时 *step 写到哪一步。设备经统一入口
 * d12p_create_device 建立，子进程的输出因此同样带一行实际装载的 D3D12Core.dll */
static HRESULT
d12p_share_child_device(const LUID *luid, ID3D12Device **out_dev, ID3D12CommandQueue **out_q,
                        const char **step)
{
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);

   *out_dev = NULL;
   *out_q = NULL;
   if (FAILED(hr) || factory == NULL) {
      *step = "adapter";
      return FAILED(hr) ? hr : E_FAIL;
   }
   for (unsigned i = 0;; i++) {
      IDXGIAdapter1 *a = NULL;
      DXGI_ADAPTER_DESC1 d;

      if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL)
         break;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc1(a, &d);
      if (d.AdapterLuid.HighPart == luid->HighPart && d.AdapterLuid.LowPart == luid->LowPart) {
         ad = a;
         break;
      }
      a->lpVtbl->Release(a);
   }
   if (ad == NULL) {
      factory->lpVtbl->Release(factory);
      *step = "adapter";
      return E_FAIL;
   }
   hr = d12p_create_device((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)out_dev);
   ad->lpVtbl->Release(ad);
   factory->lpVtbl->Release(factory);
   if (FAILED(hr) || *out_dev == NULL) {
      *step = "device";
      return FAILED(hr) ? hr : E_FAIL;
   }
   hr = d12p_queue_create(*out_dev, D3D12_COMMAND_LIST_TYPE_DIRECT, out_q);
   if (FAILED(hr) || *out_q == NULL) {
      *step = "queue";
      return FAILED(hr) ? hr : E_FAIL;
   }
   return S_OK;
}

/* 子进程读一个打开的共享堆：在偏移 0 与 64 KiB 各放一个 64 KiB 缓冲，拷进两块回读堆，
 * 按种子 seed 与 seed+1 逐字节比对。回 0 = 全符；失败时 *step、*hr 与 *bad 写详情 */
static int
d12p_share_child_heap(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Heap *heap, unsigned seed,
                      const char **step, HRESULT *hr, UINT64 *bad)
{
   D3D12_RESOURCE_DESC bdesc;
   ID3D12Resource *p0 = NULL, *p1 = NULL, *rb0 = NULL, *rb1 = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RANGE all, none = { 0, 0 };
   void *m0 = NULL, *m1 = NULL;
   HRESULT h0, h1;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   d12p_buffer_desc(&bdesc, D12P_SHARE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);
   *hr = dev->lpVtbl->CreatePlacedResource(dev, heap, 0, &bdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                           &IID_ID3D12Resource, (void **)&p0);
   if (SUCCEEDED(*hr) && p0 != NULL)
      *hr = dev->lpVtbl->CreatePlacedResource(dev, heap, D12P_SHARE_BUF_BYTES, &bdesc,
                                              D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                              (void **)&p1);
   if (!SUCCEEDED(*hr) || p0 == NULL || p1 == NULL) {
      *step = "place";
      goto done;
   }
   *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_SHARE_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE,
                            &rb0);
   if (SUCCEEDED(*hr))
      *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_SHARE_BUF_BYTES,
                               D3D12_RESOURCE_FLAG_NONE, &rb1);
   if (!SUCCEEDED(*hr) || rb0 == NULL || rb1 == NULL) {
      *step = "readback";
      goto done;
   }
   if (!SUCCEEDED(d12p_draw_pass_create(dev, &pass)) || pass.list == NULL) {
      *hr = E_FAIL;
      *step = "run";
      goto done;
   }
   pass.list->lpVtbl->CopyBufferRegion(pass.list, rb0, 0, p0, 0, D12P_SHARE_BUF_BYTES);
   pass.list->lpVtbl->CopyBufferRegion(pass.list, rb1, 0, p1, 0, D12P_SHARE_BUF_BYTES);
   {
      const HRESULT close_hr = pass.list->lpVtbl->Close(pass.list);

      d12p_cmd_execute_wait(dev, q, pass.list, &run);
      if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0) {
         *hr = FAILED(close_hr) ? close_hr : E_FAIL;
         *step = "run";
         goto done;
      }
   }
   all.Begin = 0;
   all.End = (SIZE_T)D12P_SHARE_BUF_BYTES;
   h0 = rb0->lpVtbl->Map(rb0, 0, &all, &m0);
   h1 = rb1->lpVtbl->Map(rb1, 0, &all, &m1);
   if (FAILED(h0) || FAILED(h1) || m0 == NULL || m1 == NULL) {
      *hr = FAILED(h0) ? h0 : h1;
      *step = "map";
      *bad = D12P_SHARE_BUF_BYTES;
      goto done;
   }
   *bad = d12p_share_compare_bytes((const unsigned char *)m0, D12P_SHARE_BUF_BYTES, seed) +
          d12p_share_compare_bytes((const unsigned char *)m1, D12P_SHARE_BUF_BYTES, seed + 1u);
   *step = "compare";
   rb0->lpVtbl->Unmap(rb0, 0, &none);
   rb1->lpVtbl->Unmap(rb1, 0, &none);
   m0 = NULL;
   m1 = NULL;
   *hr = S_OK;

done:
   if (m1 != NULL && rb1 != NULL)
      rb1->lpVtbl->Unmap(rb1, 0, NULL);
   if (m0 != NULL && rb0 != NULL)
      rb0->lpVtbl->Unmap(rb0, 0, NULL);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (rb1 != NULL)
      rb1->lpVtbl->Release(rb1);
   if (rb0 != NULL)
      rb0->lpVtbl->Release(rb0);
   if (p1 != NULL)
      p1->lpVtbl->Release(p1);
   if (p0 != NULL)
      p0->lpVtbl->Release(p0);
   return (*hr == S_OK && *bad == 0) ? 0 : 1;
}

/* 子进程读一个打开的共享缓冲：拷进回读堆，按种子逐字节比对。回 0 = 全符 */
static int
d12p_share_child_buffer(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *buf, unsigned seed,
                        const char **step, HRESULT *hr, UINT64 *bad)
{
   D3D12_RESOURCE_DESC desc;
   UINT64 bytes;
   ID3D12Resource *rb = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RANGE all, none = { 0, 0 };
   void *m = NULL;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   buf->lpVtbl->GetDesc(buf, &desc);
   bytes = desc.Width;
   if (bytes == 0 || bytes > D12P_SHARE_MAX_BYTES) {
      *hr = E_FAIL;
      *step = "readback";
      return 1;
   }
   *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (!SUCCEEDED(*hr) || rb == NULL) {
      *step = "readback";
      goto done;
   }
   if (!SUCCEEDED(d12p_draw_pass_create(dev, &pass)) || pass.list == NULL) {
      *hr = E_FAIL;
      *step = "run";
      goto done;
   }
   pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0, buf, 0, bytes);
   {
      const HRESULT close_hr = pass.list->lpVtbl->Close(pass.list);

      d12p_cmd_execute_wait(dev, q, pass.list, &run);
      if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0) {
         *hr = FAILED(close_hr) ? close_hr : E_FAIL;
         *step = "run";
         goto done;
      }
   }
   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   *hr = rb->lpVtbl->Map(rb, 0, &all, &m);
   if (FAILED(*hr) || m == NULL) {
      *step = "map";
      *bad = bytes;
      goto done;
   }
   *bad = d12p_share_compare_bytes((const unsigned char *)m, bytes, seed);
   *step = "compare";
   rb->lpVtbl->Unmap(rb, 0, &none);
   m = NULL;
   *hr = S_OK;

done:
   if (m != NULL && rb != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   return (*hr == S_OK && *bad == 0) ? 0 : 1;
}

/* 子进程读一个打开的共享纹理：按 GetDesc 与 GetCopyableFootprints 取足迹，整条拷进回读
 * 堆（COMMON→COPY_SOURCE→COMMON），按种子与子资源号比对。回 0 = 全符 */
static int
d12p_share_child_tex(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *tex, unsigned seed,
                     const char **step, HRESULT *hr, UINT64 *bad)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SHARE_MAX_SUB];
   UINT rows[D12P_SHARE_MAX_SUB];
   UINT64 row_bytes[D12P_SHARE_MAX_SUB], total = 0;
   unsigned nsub;
   ID3D12Resource *rb = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RANGE all, none = { 0, 0 };
   void *m = NULL;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   tex->lpVtbl->GetDesc(tex, &desc);
   nsub = d12p_share_tex_subresources(&desc);
   if (nsub == 0 || nsub > D12P_SHARE_MAX_SUB) {
      *hr = E_FAIL;
      *step = "readback";
      return 1;
   }
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, fp, rows, row_bytes, &total);
   if (total == 0 || total > D12P_SHARE_MAX_BYTES) {
      *hr = E_FAIL;
      *step = "readback";
      return 1;
   }
   *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (!SUCCEEDED(*hr) || rb == NULL) {
      *step = "readback";
      goto done;
   }
   if (!SUCCEEDED(d12p_draw_pass_create(dev, &pass)) || pass.list == NULL) {
      *hr = E_FAIL;
      *step = "run";
      goto done;
   }
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
   for (unsigned s = 0; s < nsub; s++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = fp[s];
      memset(&src, 0, sizeof(src));
      src.pResource = tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = s;
      pass.list->lpVtbl->CopyTextureRegion(pass.list, &dst, 0, 0, 0, &src, NULL);
   }
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
   {
      const HRESULT close_hr = pass.list->lpVtbl->Close(pass.list);

      d12p_cmd_execute_wait(dev, q, pass.list, &run);
      if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0) {
         *hr = FAILED(close_hr) ? close_hr : E_FAIL;
         *step = "run";
         goto done;
      }
   }
   all.Begin = 0;
   all.End = (SIZE_T)total;
   *hr = rb->lpVtbl->Map(rb, 0, &all, &m);
   if (FAILED(*hr) || m == NULL) {
      *step = "map";
      *bad = total;
      goto done;
   }
   *bad = d12p_share_compare_footprints((const unsigned char *)m, fp, rows, row_bytes, nsub, seed);
   *step = "compare";
   rb->lpVtbl->Unmap(rb, 0, &none);
   m = NULL;
   *hr = S_OK;

done:
   if (m != NULL && rb != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   return (*hr == S_OK && *bad == 0) ? 0 : 1;
}

/* 子进程在自己的设备上把一张打开的深度模板纹理清成第 clear 组的期望值（反向写）：建一个
 * DSV 堆与 DSV，COMMON→DEPTH_WRITE 之后 ClearDepthStencilView，再转回 COMMON，等队列完成，
 * 打一行 D12P-SHARECHILD-DS write（纹理格式、深度、模板、Close 与等待结果）。回 0 = 清完并等到 */
static int
d12p_share_child_ds_write(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *tex, unsigned clear,
                          const char **step, HRESULT *hr)
{
   D3D12_DESCRIPTOR_HEAP_DESC hdesc;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv;
   D3D12_RESOURCE_DESC desc;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12DescriptorHeap *heap = NULL;
   HRESULT close_hr = E_FAIL;
   int stencil;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(&dsv, 0, sizeof(dsv));
   memset(&hdesc, 0, sizeof(hdesc));
   *step = "write";
   tex->lpVtbl->GetDesc(tex, &desc);
   stencil = desc.Format == DXGI_FORMAT_D24_UNORM_S8_UINT || desc.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
   hdesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
   hdesc.NumDescriptors = 1;
   hdesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
   *hr = dev->lpVtbl->CreateDescriptorHeap(dev, &hdesc, &IID_ID3D12DescriptorHeap, (void **)&heap);
   if (FAILED(*hr) || heap == NULL)
      goto done;
   *hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(*hr) || pass.list == NULL)
      goto done;
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &dsv);
   dev->lpVtbl->CreateDepthStencilView(dev, tex, NULL, dsv);
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
   pass.list->lpVtbl->ClearDepthStencilView(pass.list, dsv,
                                            stencil ? (D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL)
                                                    : D3D12_CLEAR_FLAG_DEPTH,
                                            d12p_share_ds_clears[clear].depth,
                                            (UINT8)d12p_share_ds_clears[clear].stencil, 0, NULL);
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COMMON);
   close_hr = pass.list->lpVtbl->Close(pass.list);
   d12p_cmd_execute_wait(dev, q, pass.list, &run);
   printf(D12P_SHARE_CHILD_TAG "-DS write fmt=%s depth=%s stencil=%u close_hr=0x%08lx wait=%lu\n",
          d12p_tex_format_name(desc.Format), d12p_share_ds_clears[clear].depth_text,
          stencil ? d12p_share_ds_clears[clear].stencil : 0u,
          (unsigned long)close_hr, (unsigned long)run.wait);
   if (FAILED(close_hr)) {
      *hr = close_hr;
      goto done;
   }
   if (run.wait != WAIT_OBJECT_0) {
      *hr = E_FAIL;
      goto done;
   }
   *hr = S_OK;

done:
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   return *hr == S_OK ? 0 : 1;
}

/* 子进程处理一个打开的共享深度模板纹理：先按父进程的清除值（0.5 与 3）读回比对，打一行
 * D12P-SHARECHILD-DS outcome=opened 明细（足迹格式号一并打出：表外的格式由此看出）；全符之后
 * 在自己的设备上清成 0.25 与 5，打一行 write 明细。回 0 = 两段都成 */
static int
d12p_share_child_ds(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *tex, const char **step,
                    HRESULT *hr, UINT64 *bad)
{
   D12P_SHARE_DS_READING rd;
   int ok;

   memset(&rd, 0, sizeof(rd));
   ok = d12p_share_ds_readback(dev, q, tex, D12P_SHARE_DS_PARENT, &rd, step, hr, bad) == 0;
   printf(D12P_SHARE_CHILD_TAG "-DS outcome=opened fmt=%s planes=%u row_pitch=%u,%u fp_fmt=%u,%u "
                               "depth0=0x%08x stencil0=%u bad=%llu\n",
          d12p_tex_format_name(rd.fmt), rd.planes, rd.row_pitch[0], rd.row_pitch[1], rd.fp_fmt[0],
          rd.fp_fmt[1], rd.depth0, rd.stencil0, (unsigned long long)*bad);
   if (!ok)
      return 1;
   return d12p_share_child_ds_write(dev, q, tex, D12P_SHARE_DS_CHILD, step, hr);
}

/* 子进程读一个打开的多采样共享纹理：按描述核对维度、采样数与格式，解析
 * （ResolveSubresource）成同格式、同大小的单采样纹理，再把首行拷进回读缓冲比对首像素的
 * 四个字节。回 0 = 全符；失败时 *step、*hr 与 *bad 写详情 */
static int
d12p_share_child_msaa(ID3D12Device *dev, ID3D12CommandQueue *q, ID3D12Resource *tex, const char **step,
                      HRESULT *hr, UINT64 *bad)
{
   D3D12_RESOURCE_DESC desc, one;
   D3D12_HEAP_PROPERTIES props;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows = 0;
   UINT64 row_bytes = 0, total = 0;
   ID3D12Resource *dst = NULL, *rb = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   D3D12_RANGE all, none = { 0, 0 };
   void *m = NULL;
   const unsigned char *px;
   int ok = 1;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(&props, 0, sizeof(props));
   tex->lpVtbl->GetDesc(tex, &desc);
   /* 打开出的描述与父进程建的那张要对上：二维、4 采样、同格式与大小 */
   if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 4u ||
       desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM || desc.Width != 64u || desc.Height != 64u) {
      printf(D12P_SHARE_CHILD_TAG "-MSAA outcome=opened dimension=%u samples=%u fmt=%s %llux%u "
                                   "px=0,0,0,0 bad=%llu\n",
             (unsigned)desc.Dimension, desc.SampleDesc.Count, d12p_tex_format_name(desc.Format),
             (unsigned long long)desc.Width, desc.Height, 0ull);
      *hr = E_FAIL;
      *step = "format";
      return 1;
   }
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_tex_texture_desc(&one, D3D12_RESOURCE_DIMENSION_TEXTURE2D, desc.Width, desc.Height, 1u, 1,
                         desc.Format, 1, D3D12_RESOURCE_FLAG_NONE);
   *hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &one,
                                              D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                              (void **)&dst);
   if (FAILED(*hr) || dst == NULL) {
      *step = "resolve";
      goto done;
   }
   dev->lpVtbl->GetCopyableFootprints(dev, &one, 0, 1, 0, &fp, &rows, &row_bytes, &total);
   if (total == 0 || total > D12P_SHARE_MAX_BYTES) {
      *hr = E_FAIL;
      *step = "readback";
      goto done;
   }
   *hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(*hr) || rb == NULL) {
      *step = "readback";
      goto done;
   }
   if (!SUCCEEDED(d12p_draw_pass_create(dev, &pass)) || pass.list == NULL) {
      *hr = E_FAIL;
      *step = "run";
      goto done;
   }
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
   d12p_compute_transition(pass.list, dst, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
   pass.list->lpVtbl->ResolveSubresource(pass.list, dst, 0, tex, 0, desc.Format);
   d12p_compute_transition(pass.list, dst, D3D12_RESOURCE_STATE_RESOLVE_DEST,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
   d12p_compute_transition(pass.list, tex, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_COMMON);
   {
      D3D12_TEXTURE_COPY_LOCATION to, from;

      memset(&to, 0, sizeof(to));
      to.pResource = rb;
      to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      to.PlacedFootprint = fp;
      memset(&from, 0, sizeof(from));
      from.pResource = dst;
      from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      from.SubresourceIndex = 0;
      pass.list->lpVtbl->CopyTextureRegion(pass.list, &to, 0, 0, 0, &from, NULL);
   }
   {
      const HRESULT close_hr = pass.list->lpVtbl->Close(pass.list);

      d12p_cmd_execute_wait(dev, q, pass.list, &run);
      if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0) {
         *hr = FAILED(close_hr) ? close_hr : E_FAIL;
         *step = "run";
         goto done;
      }
   }
   all.Begin = 0;
   all.End = (SIZE_T)total;
   *hr = rb->lpVtbl->Map(rb, 0, &all, &m);
   if (FAILED(*hr) || m == NULL) {
      *step = "map";
      *bad = total;
      goto done;
   }
   px = (const unsigned char *)m + (SIZE_T)fp.Offset;
   *bad = 0;
   for (unsigned i = 0; i < 4; i++) {
      if (px[i] != d12p_share_msaa_bytes[i])
         (*bad)++;
   }
   printf(D12P_SHARE_CHILD_TAG "-MSAA outcome=opened dimension=%u samples=%u fmt=%s %llux%u "
                               "px=%u,%u,%u,%u bad=%llu\n",
          (unsigned)desc.Dimension, desc.SampleDesc.Count, d12p_tex_format_name(desc.Format),
          (unsigned long long)desc.Width, desc.Height, px[0], px[1], px[2], px[3],
          (unsigned long long)*bad);
   *step = "compare";
   rb->lpVtbl->Unmap(rb, 0, &none);
   m = NULL;
   *hr = S_OK;
   ok = (*bad == 0) ? 0 : 1;

done:
   if (m != NULL && rb != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   return ok;
}

/* -sharechild（内部参数，由 -share 父进程起）：同一 LUID 适配器自建 11_0 设备与直接队列，
 * 按句柄打开共享对象，读回比对。单行纪律：正常只打一条关键行
 * D12P-SHARECHILD <名> PASS|FAIL step=<步> hr=…（stdout 不缓冲，被终止时已写的行还在）。
 * 退出码 0 = PASS、1 = FAIL；父进程把关键行折进自己的 TEST 行。 */
static int
d12p_share_child_run(void)
{
   const char *step = "adapter";
   LUID luid;
   ID3D12Device *dev = NULL;
   ID3D12CommandQueue *q = NULL;
   HRESULT hr = S_OK;
   UINT64 bad = 0;
   int ok = 0;
   const int is_heap = strcmp(d12p_share_child_name, "share_heap") == 0;
   const int is_buffer = strcmp(d12p_share_child_name, "share_buffer") == 0;
   const int is_ds = strcmp(d12p_share_child_name, "share_tex_ds") == 0;
   const int is_msaa = strcmp(d12p_share_child_name, "share_tex_msaa") == 0;
   const char *outcome = "none";

   setvbuf(stdout, NULL, _IONBF, 0);
   luid.HighPart = (LONG)d12p_share_child_luid_hi;
   luid.LowPart = (DWORD)d12p_share_child_luid_lo;
   hr = d12p_share_child_device(&luid, &dev, &q, &step);
   if (SUCCEEDED(hr)) {
      step = "open";
      if (is_heap) {
         ID3D12Heap *heap = NULL;

         hr = dev->lpVtbl->OpenSharedHandle(dev, (HANDLE)(uintptr_t)d12p_share_child_handle,
                                            &IID_ID3D12Heap, (void **)&heap);
         if (SUCCEEDED(hr) && heap != NULL) {
            ok = d12p_share_child_heap(dev, q, heap, d12p_share_child_seed, &step, &hr, &bad) == 0;
            heap->lpVtbl->Release(heap);
         }
      } else {
         ID3D12Resource *res = NULL;

         hr = dev->lpVtbl->OpenSharedHandle(dev, (HANDLE)(uintptr_t)d12p_share_child_handle,
                                            &IID_ID3D12Resource, (void **)&res);
         if (SUCCEEDED(hr) && res != NULL) {
            if (is_buffer)
               ok = d12p_share_child_buffer(dev, q, res, d12p_share_child_seed, &step, &hr, &bad) == 0;
            else if (is_ds) {
               outcome = "opened";
               ok = d12p_share_child_ds(dev, q, res, &step, &hr, &bad) == 0;
            } else if (is_msaa) {
               outcome = "opened";
               ok = d12p_share_child_msaa(dev, q, res, &step, &hr, &bad) == 0;
            } else
               ok = d12p_share_child_tex(dev, q, res, d12p_share_child_seed, &step, &hr, &bad) == 0;
            res->lpVtbl->Release(res);
         } else if (is_ds || is_msaa) {
            /* 打开被拒：只收 E_OUTOFMEMORY 且本设备没有被移除（运行时对别的失败码移除
             * 设备）。是否期望拒绝由父进程按适配器判 */
            const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

            outcome = "rejected";
            printf(D12P_SHARE_CHILD_TAG "%s outcome=rejected open_hr=0x%08lx removed=0x%08lx\n",
                   is_ds ? "-DS" : "-MSAA", (unsigned long)hr, (unsigned long)removed);
            ok = hr == E_OUTOFMEMORY && removed == S_OK;
            if (!ok && removed != S_OK)
               step = "device_removed";
         }
      }
   }
   if (ok && (is_ds || is_msaa))
      printf(D12P_SHARE_CHILD_TAG " %s PASS step=all hr=0x%08lx outcome=%s\n", d12p_share_child_name,
             (unsigned long)hr, outcome);
   else if (ok)
      printf(D12P_SHARE_CHILD_TAG " %s PASS step=all hr=0x0\n", d12p_share_child_name);
   else if (is_ds || is_msaa)
      printf(D12P_SHARE_CHILD_TAG " %s FAIL step=%s hr=0x%08lx diff=%llu outcome=%s\n", d12p_share_child_name,
             step, (unsigned long)hr, (unsigned long long)bad, outcome);
   else
      printf(D12P_SHARE_CHILD_TAG " %s FAIL step=%s hr=0x%08lx diff=%llu\n", d12p_share_child_name, step,
             (unsigned long)hr, (unsigned long long)bad);
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   return ok ? 0 : 1;
}

/* ---- -d3d11：D3D11 与 D3D12 互开 ---------------------------------------------- */

/* -d3d11（与 -share 同用）：在十二项之后追加六项，D3D11 与 D3D12 在同一 LUID 的适配器上
 * 互开纹理并读回比对。全部在本进程内完成（两台设备），不起子进程 */
static int g_share_d3d11;

/* 11→12 三项的图样种子；12→11 三项与 -share 的 share_tex_* 同描述，沿用它们的种子 */
#define D12P_SHARE11_SEED_RT   0x41u
#define D12P_SHARE11_SEED_MIPS 0x42u
#define D12P_SHARE11_SEED_NV12 0x43u

/* D3D11 一侧的等待上限（事件查询轮询到完成），与 -cmd 的执行等待同值 */
#define D12P_SHARE11_WAIT_MS D12P_CMD_WAIT_MS

/* D3D11CreateDevice 运行时经 LoadLibraryA("d3d11.dll") 取：探针的链接行不因 -d3d11
 * 改变（写法照 d3d9probe 的 -share） */
typedef HRESULT(WINAPI *PfnShare11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                                const D3D_FEATURE_LEVEL *, UINT, UINT,
                                                ID3D11Device **, D3D_FEATURE_LEVEL *,
                                                ID3D11DeviceContext **);
static HMODULE d12p_share11_mod;
static PfnShare11CreateDevice d12p_share11_create;

static int
d12p_share11_load(void)
{
   if (d12p_share11_mod == NULL) {
      d12p_share11_mod = LoadLibraryA("d3d11.dll");
      if (d12p_share11_mod != NULL)
         d12p_share11_create = (PfnShare11CreateDevice)(void *)(uintptr_t)GetProcAddress(
             d12p_share11_mod, "D3D11CreateDevice");
   }
   return d12p_share11_create != NULL;
}

/* D3D11 设备与立即上下文，建在 D3D12 设备的同一块适配器上（ctx 里的适配器指针，先 11_1
 * 再 11_0）。回 1 = 可用（*out_fl 是实建的功能等级，调用方用完释放两个接口）；回 0 =
 * 环境不可用（d3d11.dll 取不到、设备建不出或取不到 ID3D11Device1），原因写进 why，调用
 * 方打 SKIP reason=no_d3d11。 */
static int
d12p_share11_device(const D12P_CTX *ctx, ID3D11Device1 **out_dev1, ID3D11DeviceContext **out_ctx11,
                    unsigned *out_fl, char *why, size_t whysz)
{
   static const D3D_FEATURE_LEVEL fls[2] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   D3D_FEATURE_LEVEL got = 0;
   HRESULT hr = S_OK;

   *out_dev1 = NULL;
   *out_ctx11 = NULL;
   *out_fl = 0;
   if (!d12p_share11_load()) {
      snprintf(why, whysz, "step=d3d11_load");
      return 0;
   }
   for (unsigned i = 0; i < 2 && dev == NULL; i++)
      hr = d12p_share11_create((IDXGIAdapter *)ctx->dxgi, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1,
                               D3D11_SDK_VERSION, &dev, &got, &ctx11);
   if (FAILED(hr) || dev == NULL || ctx11 == NULL) {
      snprintf(why, whysz, "step=d3d11_device hr=0x%08lx", (unsigned long)hr);
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (ctx11 != NULL)
         ctx11->lpVtbl->Release(ctx11);
      return 0;
   }
   if (FAILED(dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)out_dev1)) ||
       *out_dev1 == NULL) {
      snprintf(why, whysz, "step=d3d11_dev1 hr=0x%08lx", (unsigned long)hr);
      dev->lpVtbl->Release(dev);
      ctx11->lpVtbl->Release(ctx11);
      return 0;
   }
   *out_ctx11 = ctx11;
   *out_fl = (unsigned)got;
   dev->lpVtbl->Release(dev); /* ID3D11Device1 另持一份引用；原始接口的引用放掉 */
   return 1;
}

/* D3D11 一侧等完：事件查询作 End、Flush，轮询查询直到完成（上限 D12P_SHARE11_WAIT_MS）。
 * 回 S_OK = 完成、S_FALSE = 超时、其余 = 查询建出的 hr；*out_ms 记等待毫秒 */
static HRESULT
d12p_share11_flush_wait(ID3D11Device1 *dev1, ID3D11DeviceContext *ctx11, unsigned *out_ms)
{
   D3D11_QUERY_DESC qd;
   ID3D11Query *query = NULL;
   unsigned long long t0;
   HRESULT hr, status = S_FALSE;

   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   qd.MiscFlags = 0;
   *out_ms = 0;
   hr = dev1->lpVtbl->CreateQuery(dev1, &qd, &query);
   if (FAILED(hr) || query == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   ctx11->lpVtbl->End(ctx11, (ID3D11Asynchronous *)query);
   ctx11->lpVtbl->Flush(ctx11);
   t0 = d12p_ticks();
   for (;;) {
      status = ctx11->lpVtbl->GetData(ctx11, (ID3D11Asynchronous *)query, NULL, 0, 0);
      if (status == S_OK || d12p_us_since(t0) > (unsigned long long)D12P_SHARE11_WAIT_MS * 1000u)
         break;
      Sleep(1);
   }
   *out_ms = (unsigned)(d12p_us_since(t0) / 1000u);
   query->lpVtbl->Release(query);
   return status;
}

/* D3D11 纹理的可继承 NT 句柄：IDXGIResource1::CreateSharedHandle（MISC_SHARED |
 * MISC_SHARED_NTHANDLE 的纹理才有这个接口） */
static HRESULT
d12p_share11_handle(ID3D11Texture2D *tex, HANDLE *out)
{
   IDXGIResource1 *r1 = NULL;
   SECURITY_ATTRIBUTES sa;
   HRESULT hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&r1);

   *out = NULL;
   if (FAILED(hr) || r1 == NULL)
      return SUCCEEDED(hr) ? E_FAIL : hr;
   memset(&sa, 0, sizeof(sa));
   sa.nLength = (DWORD)sizeof(sa);
   sa.bInheritHandle = TRUE;
   hr = r1->lpVtbl->CreateSharedHandle(r1, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                       NULL, out);
   r1->lpVtbl->Release(r1);
   return hr;
}

/* 四象限图样：象限号 q（0=左上、1=右上、2=左下、3=右下）的 4 个字节。字节值取 -share 的
 * 同一图样函数（种子加象限号，序号在象限号乘 4 上加字节号）；11 与 12 两侧同一口径 */
static void
d12p_share11_quad_bytes(unsigned seed, unsigned q, unsigned char out[4])
{
   for (unsigned b = 0; b < 4u; b++)
      out[b] = d12p_share_pattern(seed + q, q * 4u + b);
}

/* 读回缓冲与四象限图样比对：整张逐像素（4 字节一组），回不符的像素数，首个坏像素的坐标
 * 写 *out_x 与 *out_y */
static UINT64
d12p_share11_compare_quad(const unsigned char *map, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                          unsigned w, unsigned h, unsigned seed, unsigned *out_x, unsigned *out_y)
{
   UINT64 bad = 0;

   for (unsigned y = 0; y < h; y++) {
      const unsigned char *line = map + (SIZE_T)fp[0].Offset + (SIZE_T)y * fp[0].Footprint.RowPitch;

      for (unsigned x = 0; x < w; x++) {
         unsigned char want[4];

         d12p_share11_quad_bytes(seed, (y >= h / 2u) * 2u + (x >= w / 2u), want);
         if (memcmp(line + (SIZE_T)x * 4u, want, 4u) != 0) {
            if (bad == 0) {
               *out_x = x;
               *out_y = y;
            }
            bad++;
         }
      }
   }
   return bad;
}

/* D3D11 staging 映射里一级子资源的比对：行有效字节 rb 与写入侧同一口径（D3D12 足迹表的
 * 行大小），回不符的字节数，首个坏字节坐标写 *out_x 与 *out_y */
static UINT64
d12p_share11_compare_rows(const unsigned char *map, SIZE_T pitch, UINT nrows, unsigned rb, unsigned seed,
                          unsigned *out_x, unsigned *out_y)
{
   UINT64 bad = 0;

   for (UINT y = 0; y < nrows; y++) {
      const unsigned char *line = map + (SIZE_T)y * pitch;

      for (unsigned x = 0; x < rb; x++)
         if (line[x] != d12p_share_pattern(seed, (unsigned)y * rb + x)) {
            if (bad == 0) {
               *out_x = x;
               *out_y = (unsigned)y;
            }
            bad++;
         }
   }
   return bad;
}

/* 11→12 共用的打开与读回（mips 一项用子进程读回的 d12p_share_child_tex）：按句柄
 * OpenSharedHandle 打开 ID3D12Resource，按 GetDesc 与调用方给的子资源数取足迹，整条拷进
 * 回读堆（COMMON→COPY_SOURCE→COMMON，栅栏等完，上限 5 s）并映射。回 1 = *out_map 可比
 * （调用方比对后解除映射，再释放 *out_rb 与 *out_tex）；回 0 = 失败，*step 写 open 或
 * compare（成功也写 compare，表示读回已走完）、*out_hr 给原因。 */
static int
d12p_share11_open_read(ID3D12Device *dev, ID3D12CommandQueue *q, HANDLE nt, unsigned nsub,
                       ID3D12Resource **out_tex, ID3D12Resource **out_rb, void **out_map,
                       D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp, UINT *rows, UINT64 *row_bytes,
                       HRESULT *out_hr, const char **step)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT lfp[D12P_SHARE_MAX_SUB];
   UINT lrows[D12P_SHARE_MAX_SUB];
   UINT64 lrow_bytes[D12P_SHARE_MAX_SUB], total = 0;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D12Resource *rb = NULL;
   D3D12_RANGE all = { 0, 0 };
   void *m = NULL;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   *out_tex = NULL;
   *out_rb = NULL;
   *out_map = NULL;
   *step = "compare";
   if (nsub == 0 || nsub > D12P_SHARE_MAX_SUB) {
      *out_hr = E_FAIL;
      return 0;
   }
   *out_hr = dev->lpVtbl->OpenSharedHandle(dev, nt, &IID_ID3D12Resource, (void **)out_tex);
   if (FAILED(*out_hr) || *out_tex == NULL) {
      *out_hr = FAILED(*out_hr) ? *out_hr : E_FAIL;
      *step = "open";
      return 0;
   }
   (*out_tex)->lpVtbl->GetDesc(*out_tex, &desc);
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, lfp, lrows, lrow_bytes, &total);
   if (total == 0 || total > D12P_SHARE_MAX_BYTES) {
      *out_hr = E_FAIL;
      return 0;
   }
   *out_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (SUCCEEDED(*out_hr) && rb == NULL)
      *out_hr = E_FAIL;
   if (SUCCEEDED(*out_hr))
      *out_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(*out_hr) && pass.list != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;
      HRESULT close_hr;

      d12p_compute_transition(cl, *out_tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
      for (unsigned s = 0; s < nsub; s++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = rb;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dst.PlacedFootprint = lfp[s];
         memset(&src, 0, sizeof(src));
         src.pResource = *out_tex;
         src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         src.SubresourceIndex = s;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, *out_tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, q, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         all.Begin = 0;
         all.End = (SIZE_T)total;
         *out_hr = rb->lpVtbl->Map(rb, 0, &all, &m);
         if (FAILED(*out_hr) || m == NULL) {
            *out_hr = FAILED(*out_hr) ? *out_hr : E_FAIL;
            m = NULL;
         }
      } else {
         *out_hr = FAILED(close_hr) ? close_hr : E_FAIL;
      }
   } else if (SUCCEEDED(*out_hr)) {
      *out_hr = E_FAIL;
   }
   d12p_draw_pass_destroy(&pass);
   if (m == NULL) {
      if (rb != NULL)
         rb->lpVtbl->Release(rb);
      if (SUCCEEDED(*out_hr))
         *out_hr = E_FAIL;
      return 0;
   }
   *out_rb = rb;
   *out_map = m;
   memcpy(fp, lfp, sizeof(*fp) * nsub);
   memcpy(rows, lrows, sizeof(*rows) * nsub);
   memcpy(row_bytes, lrow_bytes, sizeof(*row_bytes) * nsub);
   return 1;
}

/* share11_to_12_rt：D3D11 建 256×256 B8G8R8A8_UNORM（RT | SRV，MISC_SHARED |
 * MISC_SHARED_NTHANDLE），整张 UpdateSubresource 写四象限图样，Flush 后经事件查询等完，
 * IDXGIResource1::CreateSharedHandle 取句柄；D3D12 打开、拷进回读堆逐像素比对
 * （种子 D12P_SHARE11_SEED_RT）。 */
static void
d12p_share11_rt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const unsigned seed = D12P_SHARE11_SEED_RT;
   const unsigned w = 256u, h = 256u;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex11 = NULL;
   ID3D12CommandQueue *q12 = NULL;
   ID3D12Resource *tex12 = NULL, *rb = NULL;
   unsigned char *img = NULL;
   void *map = NULL;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[1];
   UINT rows[1];
   UINT64 row_bytes[1];
   HANDLE nt = NULL;
   D3D11_TEXTURE2D_DESC td;
   D3D12_RANGE none = { 0, 0 };
   unsigned fl11 = 0, wait11_ms = 0, first_x = 0, first_y = 0;
   char d11why[128] = "", why[192] = "";
   const char *rstep = "open";
   HRESULT create_hr = E_FAIL, wait11 = E_FAIL, handle_hr = E_FAIL,
           q12_hr = E_FAIL, open_hr = E_FAIL;
   UINT64 diff = 0;
   int d11_ok, ok = 0;

   d11_ok = d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why));
   if (d11_ok) {
      img = (unsigned char *)malloc((SIZE_T)w * h * 4u);
      if (img == NULL) {
         create_hr = E_OUTOFMEMORY;
      } else {
         for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++) {
               unsigned char qb[4];

               d12p_share11_quad_bytes(seed, (y >= h / 2u) * 2u + (x >= w / 2u), qb);
               memcpy(img + ((SIZE_T)y * w + x) * 4u, qb, 4u);
            }
         memset(&td, 0, sizeof(td));
         td.Width = w;
         td.Height = h;
         td.MipLevels = 1;
         td.ArraySize = 1;
         td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         td.SampleDesc.Count = 1;
         td.Usage = D3D11_USAGE_DEFAULT;
         td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
         td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
         create_hr = dev11->lpVtbl->CreateTexture2D(dev11, &td, NULL, &tex11);
         if (FAILED(create_hr) || tex11 == NULL)
            create_hr = FAILED(create_hr) ? create_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(create_hr) && tex11 != NULL) {
      /* UpdateSubresource 无返回值（D3D11 的入口是 void）：写进与否由 Flush 后的事件查询
       * 判，wait11 的状态就是这一步的结果 */
      ctx11->lpVtbl->UpdateSubresource(ctx11, (ID3D11Resource *)tex11, 0, NULL, img, w * 4u,
                                       (SIZE_T)w * h * 4u);
      wait11 = d12p_share11_flush_wait(dev11, ctx11, &wait11_ms);
   }
   if (SUCCEEDED(wait11) && tex11 != NULL)
      handle_hr = d12p_share11_handle(tex11, &nt);
   if (SUCCEEDED(handle_hr) && nt != NULL)
      q12_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q12);
   if (SUCCEEDED(q12_hr) && q12 != NULL)
      d12p_share11_open_read(dev, q12, nt, 1u, &tex12, &rb, &map, fp, rows, row_bytes, &open_hr, &rstep);
   if (map != NULL) {
      diff = d12p_share11_compare_quad((const unsigned char *)map, fp, w, h, seed, &first_x, &first_y);
      rb->lpVtbl->Unmap(rb, 0, &none);
   }
   printf(D12P_SHARE_TAG " a%u test=share11_to_12_rt d3d11_fl=0x%x fmt=%s size=%ux%u seed=%u "
                         "create_hr=0x%08lx wait11_status=0x%08lx wait11_ms=%u "
                         "handle_hr=0x%08lx q12_hr=0x%08lx open_hr=0x%08lx read_step=%s diff=%llu "
                         "first=%u,%u\n",
          idx, fl11, d12p_tex_format_name(DXGI_FORMAT_B8G8R8A8_UNORM), w, h, seed,
          (unsigned long)create_hr, (unsigned long)wait11, wait11_ms,
          (unsigned long)handle_hr, (unsigned long)q12_hr, (unsigned long)open_hr, rstep,
          (unsigned long long)diff, first_x, first_y);
   if (!d11_ok) {
      printf("TEST share11_to_12_rt SKIP a%u reason=no_d3d11 %s\n", idx, d11why);
   } else {
      if (FAILED(create_hr) || tex11 == NULL || img == NULL)
         snprintf(why, sizeof(why), "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(wait11))
         snprintf(why, sizeof(why), "step=create wait11_status=0x%08lx", (unsigned long)wait11);
      else if (FAILED(handle_hr) || nt == NULL)
         snprintf(why, sizeof(why), "step=handle hr=0x%08lx", (unsigned long)handle_hr);
      else if (FAILED(q12_hr) || q12 == NULL)
         snprintf(why, sizeof(why), "step=open queue_hr=0x%08lx", (unsigned long)q12_hr);
      else if (map == NULL)
         snprintf(why, sizeof(why), "step=open hr=0x%08lx", (unsigned long)open_hr);
      else
         snprintf(why, sizeof(why), "step=compare diff=%llu first=%u,%u", (unsigned long long)diff,
                  first_x, first_y);
      ok = map != NULL && diff == 0;
      d12p_test("share11_to_12_rt", ok, ok ? "" : why);
   }
   free(img);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (tex12 != NULL)
      tex12->lpVtbl->Release(tex12);
   if (nt != NULL)
      CloseHandle(nt);
   if (q12 != NULL)
      q12->lpVtbl->Release(q12);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

/* share11_to_12_mips：D3D11 建 64×64 R8G8B8A8_UNORM 7 级 mip（RT | SRV，SHARED |
 * NTHANDLE），按 D3D12 足迹表逐级 UpdateSubresource 写 -share 的图样（种子
 * D12P_SHARE11_SEED_MIPS 加子资源号），Flush 后等完、取句柄；D3D12 打开后用子进程的
 * 读回比对（d12p_share_child_tex）。D3D11 设备不报 ExtendedResourceSharing 时 SKIP。 */
static void
d12p_share11_mips(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const unsigned seed = D12P_SHARE11_SEED_MIPS;
   const unsigned w = 64u, h = 64u, mips = 7u;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex11 = NULL;
   ID3D12CommandQueue *q12 = NULL;
   ID3D12Resource *res12 = NULL;
   unsigned char *img = NULL;
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SHARE_MAX_SUB];
   UINT rows[D12P_SHARE_MAX_SUB];
   UINT64 row_bytes[D12P_SHARE_MAX_SUB], total = 0;
   HANDLE nt = NULL;
   D3D11_TEXTURE2D_DESC td;
   D3D11_FEATURE_DATA_D3D11_OPTIONS opts;
   unsigned fl11 = 0, wait11_ms = 0;
   char d11why[128] = "", why[192] = "";
   const char *rstep = "open", *cstep = "open";
   HRESULT opts_hr = E_FAIL, create_hr = E_FAIL, wait11 = E_FAIL,
           handle_hr = E_FAIL, q12_hr = E_FAIL, open_hr = E_FAIL, read_hr = E_FAIL;
   UINT64 diff = 0;
   int ers = 0, d11_ok, ok = 0;

   d11_ok = d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why));
   if (d11_ok) {
      memset(&opts, 0, sizeof(opts));
      opts_hr = dev11->lpVtbl->CheckFeatureSupport(dev11, D3D11_FEATURE_D3D11_OPTIONS, &opts,
                                                   (UINT)sizeof(opts));
      ers = SUCCEEDED(opts_hr) && opts.ExtendedResourceSharing;
   }
   if (ers) {
      /* 足迹按 D3D12 的口径算（打开后读回的比对用同一张表），D3D11 的 UpdateSubresource
       * 按它逐级喂源数据 */
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, w, h, 1, (UINT16)mips,
                            DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, mips, 0, fp, rows, row_bytes, &total);
      if (total > 0 && total <= D12P_SHARE_MAX_BYTES)
         img = (unsigned char *)malloc((SIZE_T)total);
      if (img != NULL)
         d12p_share_fill_footprints(img, fp, rows, row_bytes, mips, seed);
   }
   if (img != NULL) {
      memset(&td, 0, sizeof(td));
      td.Width = w;
      td.Height = h;
      td.MipLevels = mips;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
      create_hr = dev11->lpVtbl->CreateTexture2D(dev11, &td, NULL, &tex11);
      if (FAILED(create_hr) || tex11 == NULL)
         create_hr = FAILED(create_hr) ? create_hr : E_FAIL;
   }
   if (SUCCEEDED(create_hr) && tex11 != NULL) {
      /* UpdateSubresource 无返回值（D3D11 的入口是 void）：写进与否由 Flush 后的事件查询
       * 判，wait11 的状态就是这一步的结果 */
      for (unsigned s = 0; s < mips; s++)
         ctx11->lpVtbl->UpdateSubresource(ctx11, (ID3D11Resource *)tex11, s, NULL,
                                          img + (SIZE_T)fp[s].Offset,
                                          (SIZE_T)fp[s].Footprint.RowPitch,
                                          (SIZE_T)fp[s].Footprint.RowPitch * rows[s]);
      wait11 = d12p_share11_flush_wait(dev11, ctx11, &wait11_ms);
   }
   if (SUCCEEDED(wait11) && tex11 != NULL)
      handle_hr = d12p_share11_handle(tex11, &nt);
   if (SUCCEEDED(handle_hr) && nt != NULL)
      q12_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q12);
   if (SUCCEEDED(q12_hr) && q12 != NULL) {
      open_hr = dev->lpVtbl->OpenSharedHandle(dev, nt, &IID_ID3D12Resource, (void **)&res12);
      if (FAILED(open_hr) || res12 == NULL) {
         open_hr = FAILED(open_hr) ? open_hr : E_FAIL;
         rstep = "open";
      } else if (d12p_share_child_tex(dev, q12, res12, seed, &cstep, &read_hr, &diff) != 0) {
         rstep = cstep; /* 读回或比对没走到：read_step 与 read_hr 给详情 */
      } else {
         rstep = cstep;
      }
   }
   printf(D12P_SHARE_TAG " a%u test=share11_to_12_mips d3d11_fl=0x%x fmt=%s size=%ux%u mips=%u seed=%u "
                         "ers=%u opts_hr=0x%08lx create_hr=0x%08lx "
                         "wait11_status=0x%08lx wait11_ms=%u handle_hr=0x%08lx q12_hr=0x%08lx "
                         "open_hr=0x%08lx read_step=%s read_hr=0x%08lx diff=%llu\n",
          idx, fl11, d12p_tex_format_name(DXGI_FORMAT_R8G8B8A8_UNORM), w, h, mips, seed, (unsigned)ers,
          (unsigned long)opts_hr, (unsigned long)create_hr,
          (unsigned long)wait11, wait11_ms, (unsigned long)handle_hr, (unsigned long)q12_hr,
          (unsigned long)open_hr, rstep, (unsigned long)read_hr, (unsigned long long)diff);
   if (!d11_ok) {
      printf("TEST share11_to_12_mips SKIP a%u reason=no_d3d11 %s\n", idx, d11why);
   } else if (!ers) {
      printf("TEST share11_to_12_mips SKIP a%u reason=no_ext_resource_sharing opts_hr=0x%08lx\n", idx,
             (unsigned long)opts_hr);
   } else {
      if (FAILED(create_hr) || tex11 == NULL || img == NULL)
         snprintf(why, sizeof(why), "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(wait11))
         snprintf(why, sizeof(why), "step=create wait11_status=0x%08lx", (unsigned long)wait11);
      else if (FAILED(handle_hr) || nt == NULL)
         snprintf(why, sizeof(why), "step=handle hr=0x%08lx", (unsigned long)handle_hr);
      else if (FAILED(q12_hr) || q12 == NULL)
         snprintf(why, sizeof(why), "step=open queue_hr=0x%08lx", (unsigned long)q12_hr);
      else if (res12 == NULL)
         snprintf(why, sizeof(why), "step=open hr=0x%08lx", (unsigned long)open_hr);
      else
         snprintf(why, sizeof(why), "step=compare read_step=%s hr=0x%08lx diff=%llu", cstep,
                  (unsigned long)read_hr, (unsigned long long)diff);
      ok = res12 != NULL && read_hr == S_OK && diff == 0;
      d12p_test("share11_to_12_mips", ok, ok ? "" : why);
   }
   free(img);
   if (res12 != NULL)
      res12->lpVtbl->Release(res12);
   if (nt != NULL)
      CloseHandle(nt);
   if (q12 != NULL)
      q12->lpVtbl->Release(q12);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

/* share11_to_12_nv12：D3D11 建 256×256 NV12（SRV，SHARED | NTHANDLE），两个平面写
 * -share 的图样（种子 D12P_SHARE11_SEED_NV12，色度平面在种子上加 1；UpdateSubresource
 * 的两个平面连续：Y 之后紧跟 UV，行距同 256），Flush 后等完、取句柄；D3D12 打开、按两个
 * 平面读回比对。D3D11 设备不报 NV12 可共享（FORMAT_SUPPORT2 的 SHAREABLE 位）时 SKIP。 */
static void
d12p_share11_nv12(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const unsigned seed = D12P_SHARE11_SEED_NV12;
   const unsigned w = 256u, h = 256u, chroma_h = h / 2u;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex11 = NULL;
   ID3D12CommandQueue *q12 = NULL;
   ID3D12Resource *tex12 = NULL, *rb = NULL;
   unsigned char *img = NULL;
   void *map = NULL;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[2];
   UINT rows[2];
   UINT64 row_bytes[2];
   HANDLE nt = NULL;
   D3D11_TEXTURE2D_DESC td;
   D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs2;
   /* D3D11 侧两个平面的排法：Y 在 0、UV 紧跟（UpdateSubresource 对平面格式要求连续）；
    * 图样的种子与序号口径和读回侧的 d12p_share_compare_footprints 一致 */
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT up_fp[2] = {
      { 0, { DXGI_FORMAT_NV12, w, h, 1u, w } },
      { (UINT64)w * h, { DXGI_FORMAT_NV12, w, chroma_h, 1u, w } },
   };
   UINT up_rows[2] = { h, chroma_h };
   UINT64 up_row_bytes[2] = { w, w };
   D3D12_RANGE none = { 0, 0 };
   unsigned fl11 = 0, wait11_ms = 0, shareable = 0;
   char d11why[128] = "", why[192] = "";
   const char *rstep = "open";
   HRESULT fs2_hr = E_FAIL, create_hr = E_FAIL, wait11 = E_FAIL,
           handle_hr = E_FAIL, q12_hr = E_FAIL, open_hr = E_FAIL;
   UINT64 diff = 0;
   int d11_ok, ok = 0;

   d11_ok = d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why));
   if (d11_ok) {
      memset(&fs2, 0, sizeof(fs2));
      fs2.InFormat = DXGI_FORMAT_NV12;
      fs2_hr = dev11->lpVtbl->CheckFeatureSupport(dev11, D3D11_FEATURE_FORMAT_SUPPORT2, &fs2,
                                                  (UINT)sizeof(fs2));
      shareable = (SUCCEEDED(fs2_hr) && (fs2.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_SHAREABLE))
                      ? 1u
                      : 0u;
   }
   if (shareable) {
      img = (unsigned char *)malloc((SIZE_T)w * h + (SIZE_T)w * chroma_h);
      if (img == NULL)
         create_hr = E_OUTOFMEMORY;
   }
   if (img != NULL) {
      d12p_share_fill_footprints(img, up_fp, up_rows, up_row_bytes, 2u, seed);
      memset(&td, 0, sizeof(td));
      td.Width = w;
      td.Height = h;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_NV12;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
      create_hr = dev11->lpVtbl->CreateTexture2D(dev11, &td, NULL, &tex11);
      if (FAILED(create_hr) || tex11 == NULL)
         create_hr = FAILED(create_hr) ? create_hr : E_FAIL;
   }
   if (SUCCEEDED(create_hr) && tex11 != NULL) {
      /* UpdateSubresource 无返回值（D3D11 的入口是 void）：写进与否由 Flush 后的事件查询
       * 判，wait11 的状态就是这一步的结果 */
      ctx11->lpVtbl->UpdateSubresource(ctx11, (ID3D11Resource *)tex11, 0, NULL, img, w,
                                       (SIZE_T)w * h + (SIZE_T)w * chroma_h);
      wait11 = d12p_share11_flush_wait(dev11, ctx11, &wait11_ms);
   }
   if (SUCCEEDED(wait11) && tex11 != NULL)
      handle_hr = d12p_share11_handle(tex11, &nt);
   if (SUCCEEDED(handle_hr) && nt != NULL)
      q12_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q12);
   if (SUCCEEDED(q12_hr) && q12 != NULL)
      d12p_share11_open_read(dev, q12, nt, 2u, &tex12, &rb, &map, fp, rows, row_bytes, &open_hr, &rstep);
   if (map != NULL) {
      diff = d12p_share_compare_footprints((const unsigned char *)map, fp, rows, row_bytes, 2u, seed);
      rb->lpVtbl->Unmap(rb, 0, &none);
   }
   printf(D12P_SHARE_TAG " a%u test=share11_to_12_nv12 d3d11_fl=0x%x size=%ux%u seed=%u "
                         "fs2_hr=0x%08lx shareable=%u create_hr=0x%08lx "
                         "wait11_status=0x%08lx wait11_ms=%u handle_hr=0x%08lx q12_hr=0x%08lx "
                         "open_hr=0x%08lx read_step=%s diff=%llu\n",
          idx, fl11, w, h, seed, (unsigned long)fs2_hr, shareable, (unsigned long)create_hr,
          (unsigned long)wait11, wait11_ms, (unsigned long)handle_hr,
          (unsigned long)q12_hr, (unsigned long)open_hr, rstep, (unsigned long long)diff);
   if (!d11_ok) {
      printf("TEST share11_to_12_nv12 SKIP a%u reason=no_d3d11 %s\n", idx, d11why);
   } else if (!shareable) {
      printf("TEST share11_to_12_nv12 SKIP a%u reason=nv12_not_shareable fs2_hr=0x%08lx\n", idx,
             (unsigned long)fs2_hr);
   } else {
      if (FAILED(create_hr) || tex11 == NULL || img == NULL)
         snprintf(why, sizeof(why), "step=create hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(wait11))
         snprintf(why, sizeof(why), "step=create wait11_status=0x%08lx", (unsigned long)wait11);
      else if (FAILED(handle_hr) || nt == NULL)
         snprintf(why, sizeof(why), "step=handle hr=0x%08lx", (unsigned long)handle_hr);
      else if (FAILED(q12_hr) || q12 == NULL)
         snprintf(why, sizeof(why), "step=open queue_hr=0x%08lx", (unsigned long)q12_hr);
      else if (map == NULL)
         snprintf(why, sizeof(why), "step=open hr=0x%08lx", (unsigned long)open_hr);
      else
         snprintf(why, sizeof(why), "step=compare diff=%llu", (unsigned long long)diff);
      ok = map != NULL && diff == 0;
      d12p_test("share11_to_12_nv12", ok, ok ? "" : why);
   }
   free(img);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (tex12 != NULL)
      tex12->lpVtbl->Release(tex12);
   if (nt != NULL)
      CloseHandle(nt);
   if (q12 != NULL)
      q12->lpVtbl->Release(q12);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

/* 12→11 扩展组合的环境门（probe_open 时用）：D3D12 建一张小的同形状共享纹理（同一格式
 * 与资源标志、级数取 min(mips, 3)、尺寸 4×4），取句柄后 D3D11 试 OpenSharedResource1 一次。
 * 回 1 = 环境放行（真例照跑）；回 0 = 运行时拒开（*probe_hr 给试开的 hr），调用方打 SKIP
 * reason=cross_api_open。WARP 的 D3D11 打开路径只重建标准组合（ALLOW_RENDER_TARGET、单级
 * mip）的描述，UAV 绑定与多级 mip 的 D3D12 纹理一律回 E_INVALIDARG；带 SHARED 的纹理经
 * NT 句柄在 D3D11 与 D3D11 之间打开不受此限（电脑实测，实验记在 T2 回执）。 */
static int
d12p_share12_11_probe(ID3D12Device *dev, ID3D11Device1 *dev11, DXGI_FORMAT fmt, unsigned mips,
                      unsigned flags, HRESULT *probe_hr)
{
   ID3D12Resource *tex12 = NULL;
   ID3D11Texture2D *tex11 = NULL;
   HANDLE nt = NULL;
   int ok = 0;

   *probe_hr = E_FAIL;
   {
      HRESULT hr = d12p_share_tex_create(dev, 4u, 4u, mips > 3u ? 3u : mips, fmt,
                                         (D3D12_RESOURCE_FLAGS)flags, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                                         &tex12);
      if (SUCCEEDED(hr) && tex12 != NULL) {
         hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex12, NULL, NULL, NULL, &nt); /* 环境门不取样 */
         if (SUCCEEDED(hr) && nt != NULL) {
            *probe_hr = dev11->lpVtbl->OpenSharedResource1(dev11, nt, &IID_ID3D11Texture2D,
                                                           (void **)&tex11);
            ok = SUCCEEDED(*probe_hr) && tex11 != NULL;
            if (tex11 != NULL)
               tex11->lpVtbl->Release(tex11);
         }
      }
   }
   if (nt != NULL)
      CloseHandle(nt);
   if (tex12 != NULL)
      tex12->lpVtbl->Release(tex12);
   return ok;
}

/* 12→11 的一例：D3D12 建与 -share 同描述的共享纹理（d12p_share_tex_create，堆标志
 * SHARED），上传堆写图样、等队列完成（栅栏）、CreateSharedHandle 取句柄；D3D11 按
 * OpenSharedResource1 打开，整资源拷进 staging（同形状、CPU 读），Flush 后经事件查询
 * 等完、逐级映射比对（行有效字节取 D3D12 足迹表的行大小）。probe_open 为 1 时先做一次
 * 小尺寸同形状的试开（环境门）。回 1 = 过；回 0 = 失败，why 写四步之一
 * （step=create|handle|open|compare）；回 -1 = D3D11 一侧环境不可用（调用方打 SKIP
 * reason=no_d3d11，why 带原因）；回 -2 = 环境拒开扩展组合（调用方打 SKIP
 * reason=cross_api_open，why 带试开的 hr）。 */
static int
d12p_share12_11_case(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx, const char *test,
                     const char *item, DXGI_FORMAT fmt, unsigned w, unsigned h, unsigned mips,
                     unsigned flags, unsigned seed, int probe_open, char *why, size_t whysz)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_SHARE_MAX_SUB];
   UINT rows[D12P_SHARE_MAX_SUB];
   UINT64 row_bytes[D12P_SHARE_MAX_SUB], total = 0;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex11 = NULL, *staging = NULL;
   ID3D12Resource *tex12 = NULL, *up = NULL;
   HANDLE nt = NULL;
   D3D11_TEXTURE2D_DESC td, stg_td;
   D3D11_MAPPED_SUBRESOURCE mp;
   unsigned fl11 = 0, wait11_ms = 0, first_x = 0, first_y = 0;
   const unsigned nsub = mips;
   char d11why[128] = "";
   HRESULT create_hr = E_FAIL, foot_hr = S_OK, up_hr = E_FAIL, close_hr = E_FAIL,
           handle_hr = E_FAIL, open11_hr = E_FAIL, stage_hr = E_FAIL, map_hr = E_FAIL,
           wait11 = E_FAIL, probe_hr = S_OK;
   UINT64 diff = 0;
   int d11_ok, ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   why[0] = '\0';
   d11_ok = d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why));
   if (!d11_ok) {
      snprintf(why, whysz, "%s", d11why);
      return -1;
   }
   if (probe_open && !d12p_share12_11_probe(dev, dev11, fmt, mips, flags, &probe_hr)) {
      snprintf(why, whysz, "open_probe_hr=0x%08lx", (unsigned long)probe_hr);
      printf(D12P_SHARE_TAG " a%u test=%s item=%s d3d11_fl=0x%x open_probe_hr=0x%08lx\n", idx, test,
             item, fl11, (unsigned long)probe_hr);
      ctx11->lpVtbl->Release(ctx11);
      dev11->lpVtbl->Release(dev11);
      return -2;
   }
   create_hr = d12p_share_tex_create(dev, w, h, mips, fmt, (D3D12_RESOURCE_FLAGS)flags,
                                     D3D12_TEXTURE_LAYOUT_UNKNOWN, &tex12);
   if (SUCCEEDED(create_hr) && tex12 != NULL) {
      tex12->lpVtbl->GetDesc(tex12, &desc);
      if (desc.MipLevels != mips)
         foot_hr = E_FAIL; /* 与建的不一致：足迹表不能按请求的子资源数取 */
      else
         dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, nsub, 0, fp, rows, row_bytes, &total);
      if (total == 0 || total > D12P_SHARE_MAX_BYTES)
         foot_hr = E_FAIL;
   }
   if (SUCCEEDED(create_hr) && SUCCEEDED(foot_hr))
      up_hr = d12p_share_upload_footprints(dev, total, nsub, fp, rows, row_bytes, seed, &up);
   if (SUCCEEDED(up_hr))
      d12p_draw_pass_create(dev, &pass);
   if (pass.list != NULL && tex12 != NULL && up != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, tex12, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned s = 0; s < nsub; s++) {
         D3D12_TEXTURE_COPY_LOCATION dst, src;

         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex12;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = s;
         memset(&src, 0, sizeof(src));
         src.pResource = up;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[s];
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, tex12, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
   }
   if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0 && tex12 != NULL) {
      const LUID luid = d12p_share_luid(ctx);

      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex12, &luid, test, item, &nt);
   }
   if (SUCCEEDED(handle_hr) && nt != NULL) {
      open11_hr = dev11->lpVtbl->OpenSharedResource1(dev11, nt, &IID_ID3D11Texture2D, (void **)&tex11);
      if (SUCCEEDED(open11_hr) && tex11 != NULL) {
         tex11->lpVtbl->GetDesc(tex11, &td);
         /* staging：同形状、USAGE_STAGING、CPU 读；绑定与杂项位清零 */
         stg_td = td;
         stg_td.Usage = D3D11_USAGE_STAGING;
         stg_td.BindFlags = 0;
         stg_td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         stg_td.MiscFlags = 0;
         stage_hr = dev11->lpVtbl->CreateTexture2D(dev11, &stg_td, NULL, &staging);
         if (SUCCEEDED(stage_hr) && staging != NULL)
            ctx11->lpVtbl->CopyResource(ctx11, (ID3D11Resource *)staging, (ID3D11Resource *)tex11);
         if (SUCCEEDED(stage_hr) && staging != NULL)
            wait11 = d12p_share11_flush_wait(dev11, ctx11, &wait11_ms);
      }
   }
   if (wait11 == S_OK && staging != NULL) {
      for (unsigned s = 0; s < nsub; s++) {
         memset(&mp, 0, sizeof(mp));
         map_hr = ctx11->lpVtbl->Map(ctx11, (ID3D11Resource *)staging, s, D3D11_MAP_READ, 0, &mp);
         if (FAILED(map_hr) || mp.pData == NULL) {
            map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
            diff += (UINT64)rows[s] * row_bytes[s];
            break;
         }
         diff += d12p_share11_compare_rows((const unsigned char *)mp.pData, mp.RowPitch, rows[s],
                                           (unsigned)row_bytes[s], seed + s, &first_x, &first_y);
         ctx11->lpVtbl->Unmap(ctx11, (ID3D11Resource *)staging, s);
      }
   } else if (wait11 == S_OK) {
      diff = total;
   }
   printf(D12P_SHARE_TAG " a%u test=%s item=%s d3d11_fl=0x%x fmt=%s size=%ux%u mips=%u flags=0x%x "
                         "seed=%u bytes=%llu create_hr=0x%08lx up_hr=0x%08lx close_hr=0x%08lx "
                         "run_wait=%lu handle_hr=0x%08lx open11_hr=0x%08lx stage_hr=0x%08lx "
                         "map_hr=0x%08lx wait11_status=0x%08lx wait11_ms=%u diff=%llu first=%u,%u\n",
          idx, test, item, fl11, d12p_tex_format_name(fmt), w, h, mips, flags, seed,
          (unsigned long long)total, (unsigned long)create_hr, (unsigned long)up_hr,
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)handle_hr,
          (unsigned long)open11_hr, (unsigned long)stage_hr, (unsigned long)map_hr,
          (unsigned long)wait11, wait11_ms, (unsigned long long)diff, first_x, first_y);
   if (FAILED(create_hr) || tex12 == NULL || FAILED(foot_hr))
      snprintf(why, whysz, "step=create hr=0x%08lx",
               (unsigned long)(FAILED(create_hr) ? create_hr : foot_hr));
   else if (FAILED(up_hr) || up == NULL)
      snprintf(why, whysz, "step=create up_hr=0x%08lx", (unsigned long)up_hr);
   else if (FAILED(close_hr) || run.wait != WAIT_OBJECT_0)
      snprintf(why, whysz, "step=create close_hr=0x%08lx run_wait=%lu", (unsigned long)close_hr,
               (unsigned long)run.wait);
   else if (FAILED(handle_hr) || nt == NULL)
      snprintf(why, whysz, "step=handle hr=0x%08lx", (unsigned long)handle_hr);
   else if (FAILED(open11_hr) || tex11 == NULL)
      snprintf(why, whysz, "step=open hr=0x%08lx", (unsigned long)open11_hr);
   else if (FAILED(stage_hr) || staging == NULL)
      snprintf(why, whysz, "step=compare stage_hr=0x%08lx", (unsigned long)stage_hr);
   else if (wait11 != S_OK)
      snprintf(why, whysz, "step=compare wait11_status=0x%08lx", (unsigned long)wait11);
   else if (FAILED(map_hr))
      snprintf(why, whysz, "step=compare map_hr=0x%08lx", (unsigned long)map_hr);
   else
      snprintf(why, whysz, "step=compare diff=%llu first=%u,%u", (unsigned long long)diff, first_x,
               first_y);
   ok = wait11 == S_OK && diff == 0 && SUCCEEDED(handle_hr) && SUCCEEDED(open11_hr);
   if (staging != NULL)
      staging->lpVtbl->Release(staging);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (nt != NULL)
      CloseHandle(nt);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (tex12 != NULL)
      tex12->lpVtbl->Release(tex12);
   d12p_draw_pass_destroy(&pass);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
   return ok ? 1 : 0;
}

/* 12→11 的三项：描述取 -share 的描述表（d12p_share_tex_cases），测试名换成 12→11 的，
 * 明细 item 沿用表里的 item。D3D11 一侧环境不可用时打 SKIP 与 reason=no_d3d11；环境门
 * 拒开扩展组合时打 SKIP 与 reason=cross_api_open（两项带门，rt 是标准组合不带），都不
 * 计入 pass 与 fail。 */
static void
d12p_share12_11_rt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   char why[192];
   const int r = d12p_share12_11_case(idx, dev, ctx, "share12_to_11_rt", d12p_share_tex_cases[0].item,
                                      d12p_share_tex_cases[0].fmt, d12p_share_tex_cases[0].w,
                                      d12p_share_tex_cases[0].h, d12p_share_tex_cases[0].mips,
                                      d12p_share_tex_cases[0].flags, d12p_share_tex_cases[0].seed, 0,
                                      why, sizeof(why));

   if (r < 0)
      printf("TEST share12_to_11_rt SKIP a%u reason=no_d3d11 %s\n", idx, why);
   else
      d12p_test("share12_to_11_rt", r == 1, r == 1 ? "" : why);
}

static void
d12p_share12_11_uav(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   char why[192];
   const int r = d12p_share12_11_case(idx, dev, ctx, "share12_to_11_uav", d12p_share_tex_cases[1].item,
                                      d12p_share_tex_cases[1].fmt, d12p_share_tex_cases[1].w,
                                      d12p_share_tex_cases[1].h, d12p_share_tex_cases[1].mips,
                                      d12p_share_tex_cases[1].flags, d12p_share_tex_cases[1].seed, 1,
                                      why, sizeof(why));

   if (r == -2)
      printf("TEST share12_to_11_uav SKIP a%u reason=cross_api_open %s\n", idx, why);
   else if (r < 0)
      printf("TEST share12_to_11_uav SKIP a%u reason=no_d3d11 %s\n", idx, why);
   else
      d12p_test("share12_to_11_uav", r == 1, r == 1 ? "" : why);
}

static void
d12p_share12_11_mips(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   char why[192];
   const int r = d12p_share12_11_case(idx, dev, ctx, "share12_to_11_mips",
                                      d12p_share_tex_cases[2].item, d12p_share_tex_cases[2].fmt,
                                      d12p_share_tex_cases[2].w, d12p_share_tex_cases[2].h,
                                      d12p_share_tex_cases[2].mips, d12p_share_tex_cases[2].flags,
                                      d12p_share_tex_cases[2].seed, 1, why, sizeof(why));

   if (r == -2)
      printf("TEST share12_to_11_mips SKIP a%u reason=cross_api_open %s\n", idx, why);
   else if (r < 0)
      printf("TEST share12_to_11_mips SKIP a%u reason=no_d3d11 %s\n", idx, why);
   else
      d12p_test("share12_to_11_mips", r == 1, r == 1 ? "" : why);
}

/* share_rtpriv_tex64（只在 -rtpriv 时运行，追加在十二项之后）：提交纹理 64×64
 * R8G8B8A8_UNORM，不带资源标志，堆标志 SHARED，布局 UNKNOWN，与样本库（mesa 的
 * pan_wddm_rt_priv_samples.h）的 tex_plain64 同一建法。-share 现有的纹理都带渲染目标、
 * UAV、多级或特殊格式，不一定落在比对规则的纹理类里，这一项专门取纹理类的样本：取句柄
 * （d12p_share_handle 打 D12P-RTPRIV 行）之后释放，不写内容、不起子进程。PASS 要求建出
 * 纹理与取到句柄 */
static void
d12p_share_rtpriv_tex64(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   ID3D12Resource *tex = NULL;
   HANDLE sh = NULL;
   const LUID luid = d12p_share_luid(ctx);
   HRESULT create_hr, handle_hr = E_FAIL;
   char why[96];
   int ok;

   d12p_rtpriv_runtime_line();
   create_hr = d12p_share_tex_create(dev, 64u, 64u, 1u, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_NONE,
                                     D3D12_TEXTURE_LAYOUT_UNKNOWN, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL)
      handle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)tex, &luid, "share_rtpriv_tex64", "tex64", &sh);
   printf(D12P_SHARE_TAG " a%u test=share_rtpriv_tex64 item=tex64 64x64 fmt=%s flags=0x0 create_hr=0x%08lx "
                         "handle_hr=0x%08lx\n",
          idx, d12p_tex_format_name(DXGI_FORMAT_R8G8B8A8_UNORM), (unsigned long)create_hr,
          (unsigned long)handle_hr);
   ok = SUCCEEDED(create_hr) && tex != NULL && SUCCEEDED(handle_hr) && sh != NULL;
   if (!SUCCEEDED(create_hr) || tex == NULL)
      snprintf(why, sizeof(why), "step=create hr=0x%08lx", (unsigned long)create_hr);
   else if (!ok)
      snprintf(why, sizeof(why), "step=handle hr=0x%08lx", (unsigned long)handle_hr);
   else
      why[0] = '\0';
   if (sh != NULL)
      CloseHandle(sh);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   d12p_test("share_rtpriv_tex64", ok, why);
}

/* ---- 组 ---------------------------------------------------------------------- */

/* -share 的十二个子测试，按运行次序 */
static const D12P_SUBTEST d12p_share_tests[] = {
   { "share_caps", NULL, d12p_share_caps },
   { "share_heap", NULL, d12p_share_heap },
   { "share_buffer", NULL, d12p_share_buffer },
   { "share_tex_rt", NULL, d12p_share_tex_rt },
   { "share_tex_uav", NULL, d12p_share_tex_uav },
   { "share_tex_mips", NULL, d12p_share_tex_mips },
   { "share_tex_fmt", NULL, d12p_share_tex_fmt },
   { "share_tex_ds", NULL, d12p_share_tex_ds },
   { "share_tex_1d", NULL, d12p_share_tex_1d },
   { "share_tex_3d", NULL, d12p_share_tex_3d },
   { "share_tex_msaa", NULL, d12p_share_tex_msaa },
   { "share_cross_adapter", NULL, d12p_share_cross_adapter },
};
static const D12P_GROUP d12p_share_group = {
   d12p_share_tests, (unsigned)(sizeof(d12p_share_tests) / sizeof(d12p_share_tests[0])), NULL,
};

/* -d3d11 追加在十二项之后的六项，按运行次序 */
static const D12P_SUBTEST d12p_share11_tests[6] = {
   { "share11_to_12_rt", NULL, d12p_share11_rt },
   { "share11_to_12_mips", NULL, d12p_share11_mips },
   { "share11_to_12_nv12", NULL, d12p_share11_nv12 },
   { "share12_to_11_rt", NULL, d12p_share12_11_rt },
   { "share12_to_11_uav", NULL, d12p_share12_11_uav },
   { "share12_to_11_mips", NULL, d12p_share12_11_mips },
};

/* -share -d3d11 的十八项：前十二项与 d12p_share_tests 相同，后六项是 -d3d11 追加的 */
static const D12P_SUBTEST d12p_share_all_tests[18] = {
   { "share_caps", NULL, d12p_share_caps },
   { "share_heap", NULL, d12p_share_heap },
   { "share_buffer", NULL, d12p_share_buffer },
   { "share_tex_rt", NULL, d12p_share_tex_rt },
   { "share_tex_uav", NULL, d12p_share_tex_uav },
   { "share_tex_mips", NULL, d12p_share_tex_mips },
   { "share_tex_fmt", NULL, d12p_share_tex_fmt },
   { "share_tex_ds", NULL, d12p_share_tex_ds },
   { "share_tex_1d", NULL, d12p_share_tex_1d },
   { "share_tex_3d", NULL, d12p_share_tex_3d },
   { "share_tex_msaa", NULL, d12p_share_tex_msaa },
   { "share_cross_adapter", NULL, d12p_share_cross_adapter },
   { "share11_to_12_rt", NULL, d12p_share11_rt },
   { "share11_to_12_mips", NULL, d12p_share11_mips },
   { "share11_to_12_nv12", NULL, d12p_share11_nv12 },
   { "share12_to_11_rt", NULL, d12p_share12_11_rt },
   { "share12_to_11_uav", NULL, d12p_share12_11_uav },
   { "share12_to_11_mips", NULL, d12p_share12_11_mips },
};
static const D12P_GROUP d12p_share_all_group = {
   d12p_share_all_tests, (unsigned)(sizeof(d12p_share_all_tests) / sizeof(d12p_share_all_tests[0])),
   NULL,
};

/* -rtpriv 追加的一项 */
static const D12P_SUBTEST d12p_share_rtpriv_test = { "share_rtpriv_tex64", NULL, d12p_share_rtpriv_tex64 };

/* 运行 -share：经图形组的运行器跑十二个子测试；带 -d3d11 时在十二项之后追加六项 D3D11
 * 与 D3D12 互开的子测试；带 -rtpriv 时在十二项之后（-d3d11 的六项之前）插入
 * share_rtpriv_tex64，跑完关掉 -rtpriv 的 D3DKMT 设备与适配器。设备建在 11_0 上，换设备
 * 与整组 SKIP 的规则与 -present 相同（适配器最高只到核心级或给了 -core 时整组 SKIP
 * reason=core_level） */
static void
d12p_share_run(PfnD3D12CreateDevice create12)
{
   const D12P_GROUP *base = g_share_d3d11 ? &d12p_share_all_group : &d12p_share_group;
   const unsigned twelve = (unsigned)(sizeof(d12p_share_tests) / sizeof(d12p_share_tests[0]));
   static D12P_SUBTEST with_rtpriv[sizeof(d12p_share_all_tests) / sizeof(d12p_share_all_tests[0]) + 1];
   D12P_GROUP grp;
   unsigned n = 0;

   if (!g_share_rtpriv) {
      d12p_gfx_run_group(create12, base);
      return;
   }
   for (unsigned i = 0; i < base->n; i++) {
      with_rtpriv[n++] = base->tests[i];
      if (i + 1u == twelve)
         with_rtpriv[n++] = d12p_share_rtpriv_test;
   }
   grp.tests = with_rtpriv;
   grp.n = n;
   grp.gate = base->gate;
   d12p_gfx_run_group(create12, &grp);
   d12p_rtpriv_kmt_close();
}

#endif /* D12PROBE_SHARE_H */
