/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_rtp.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -rtp 组：D3D12 的光线追踪管线状态对象、DispatchRays 与着色器表。着色器库是
 * hlsl/rtp_lib.hlsl（dxc 按 lib_6_3 编成一个 DXIL 库），gen-pso-dxil.ps1 -Set rtp 生成的
 * d3d12probe_rtp_dxil.h 给出容器全文。同一份源码另按 lib_6_5 定义 RTP_TIER11 编一份，
 * gen-pso-dxil.ps1 -Set rtp11 生成的 d3d12probe_rtp11_dxil.h 给出那一份的容器全文：它的
 * 四个最近命中按 GeometryIndex() 写记录第 4 个字，两个 TraceRay 的几何号乘数取根常量，
 * 层级 1.1 的 rtp_gi_A 与 rtp_gi_mul0 用这一份证明整条路通（着色器模型 6.3 没有
 * GeometryIndex()）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_rq.h 之后包含一次，不单独编译。判定（d12p_test、
 * d12p_test_skip、d12p_skip_line）、能力与换设备（d12p_devcaps、d12p_caps_line、
 * d12p_caps_core_only）、最高着色器模型（d12p_highest_sm）、建根签名（d12p_pso_open_rs）、
 * 场景与加速结构（d12p_rtas_scene_create、d12p_rtas_scene_build、d12p_rtas_scene_destroy）、
 * 缓冲与命令列表（d12p_rtas_buf_new、d12p_rtas_upload_new、d12p_rtas_pass_create、
 * d12p_rtas_pass_exec、d12p_buffer_create、d12p_bind_create、d12p_compute_transition、
 * d12p_rtas_uav_barrier）、命令签名（d12p_istat_item、d12p_istat_item_const、
 * d12p_istat_signature）与看门狗限时（d12p_share_ms）都复用前面的文件。看门狗与 -rq 组同一
 * 写法（按步限时），只是换成本组的明细行前缀，超时打印 WATCHDOG 行并以退出码 4 结束。
 *
 * 状态对象（子对象按 D3D12 光线追踪管线状态规范组合，与 Vulkan 探针 vkray 的 rtp 组同构）：
 *   - 一个 DXIL 库子对象，NumExports 为 0：库里十一个函数都成为导出；
 *   - 三个命中组：HG0（三角形，最近命中 rtp_hg0_chit）、HG1（三角形，任意命中 rtp_hg1_ahit
 *     加最近命中 rtp_hg1_chit）、HG2（程序化，相交 rtp_hg2_isec 加最近命中 rtp_hg2_chit）；
 *   - 着色器配置：载荷 36 字节、命中属性 8 字节；管线配置：递归深度 2；
 *   - 全局根签名：0 号 32 位根常量 b0（tmax、实例掩码、光线标志）、1 号根 SRV t2（加速
 *     结构）、2 号描述符表的 u0 一项（记录缓冲）；三个参数对所有导出可见；
 *   - 局部根签名：b1 空间 0 的一个根常量（命中组的标签），经一个子对象关联三个命中组与
 *     单体变体的那个最近命中。局部根签名占用的寄存器与全局的不重叠（规范要求两者不能占用
 *     同一个寄存器）；
 *   - 另一个局部根签名（b2 一个根常量、根 SRV t3、描述符表 t4 一项、b3 三个根常量）关联
 *     rtp_local_raygen：局部根参数变体的光线生成。库按 NumExports 0 全部导出，运行时逐项核对
 *     每个导出的资源与根签名，因此完整与单体两个状态对象都要挂上它，漏掉时整个状态对象被拒绝。
 *     局部根参数变体的状态对象只导出这一个光线生成（NumExports 为 1）。
 *
 * 状态对象与关联的建法照两个 DXR 样例：DXIL 库的导出、三角形命中组、着色器配置、管线配置、
 * 全局与局部根签名，以及局部根签名经一个关联子对象挂到逐个写出的导出上，与 HelloWorld 样例的
 * 七个子对象相同，本文件把命中组写成三个
 * [参考: DirectX-Graphics-Samples 68a2b1e97f71/Samples/Desktop/D3D12Raytracing/src/D3D12RaytracingHelloWorld/D3D12RaytracingHelloWorld.cpp:155-225]。
 * 局部根签名挂到命中组而不挂到光线生成，照 SimpleLighting 样例
 * [参考: DirectX-Graphics-Samples 68a2b1e97f71/Samples/Desktop/D3D12Raytracing/src/D3D12RaytracingSimpleLighting/D3D12RaytracingSimpleLighting.cpp:259-329]；样例的关联只写一个
 * 导出，本文件写四个（三个命中组与单体变体的最近命中，原因见上一段）。
 * 建状态对象、按名字取标识与栈大小、核对管线栈大小的次序，照 vkd3d-proton 的管线测试
 * [参考: ext-src\vkd3d-proton\tests\d3d12_raytracing.c:1227]。
 * 着色器表的搭法照 vkd3d-proton 的派发（各表基址按 64 字节取整，光线生成区的步长取其大小）
 * [参考: ext-src\vkd3d-proton\libs\vkd3d\command.c:21828-21945]。
 *
 * 场景与 -rq、-rtas 组同一份（d12p_rtas_scene_create），只有一处不同：实例 12 的
 * InstanceContributionToHitGroupIndex 为 2，光线打到它（底层结构 1 的 AABB）的几何 0 时取
 * 命中组表第 2 条记录（HG2）。命中组下标 = 实例贡献值 + 光线生成贡献值 + 几何号乘数 × 几何号，
 * 本组取光线生成的贡献值 0、几何号乘数 1。
 *
 * 着色器表（按 D3D12 的 DispatchRays 表布局）：光线生成记录 32 字节（没有
 * 局部根参数）、未命中与可调用的步长 32、命中组步长 64（32 字节标识加一个双字的标签），各表
 * 起点 64 字节对齐；命中组记录第 32 字节写标签 0x11、0x22、0x33，命中组的着色器从局部根常量
 * b1 读到各自的标签。局部根参数变体的光线生成记录是 68 字节、步长 96，四个参数在标识之后的
 * 偏移 0、8、16、24（同一节的 rtp_local 一行）。表建在默认堆上、状态
 * NON_PIXEL_SHADER_RESOURCE（规范要求的着色器表状态），内容经上传堆拷进去。
 *
 * 子测试（次序固定，每项一行 TEST 行）：
 *   rtp_caps   打印 D3D12_OPTIONS5 的 RaytracingTier 与设备回答的最高着色器模型；层级低于
 *              1.0（值 10）时其余子测试整组 SKIP reason=raytracing_tier_<值>。
 *   rtp_so     建完整状态对象并判 hr；取七个标识（光线生成、两个未命中、三个命中组、可调用），
 *              判都非空、两两不同、都不全为 0；判命中组里的单个着色器名（rtp_hg1_ahit）与
 *              不存在的名字都回空。
 *   rtp_stack  对六个名字取栈大小并打印（光线生成、未命中、可调用、HG0::closesthit、
 *              HG1::anyhit、HG2::intersection），另取三个最近命中与两个未命中供缺省管线栈
 *              大小的公式使用；判不带后缀的命中组名（HG0）与不存在的名字回 0xffffffff、
 *              GetPipelineStackSize 等于公式由这些读数算出的结果、SetPipelineStackSize(4096)
 *              之后回 4096。栈大小的读数只记录，不设门槛。
 *   rtp_A～rtp_J  九遍（A、B、C、E、F、G、H、I、J，D 与 A 相同不单列）：派发 16×16×1，
 *              每遍一次提交、一次读回，判分组计数、整数校验和与各组首条记录。E、F 两遍用到
 *              层级 1.1 才有的两个跳过图元的光线标志，层级低于 1.1 时 SKIP reason=tier_1_0。
 *   rtp_flat_A 递归深度 1、HG0 用 rtp_hg0_flat_chit、不含可调用记录的状态对象的 A 遍，
 *              判校验和与「第 7 个字一律为 0」。
 *   rtp_partial A 遍派发 13×7×1，记录缓冲先填 0xdeadbeef，判 165 条保持原值（首条 13 号）与
 *              整数校验和。
 *   rtp_stride 命中组步长 128，判据同 rtp_A。
 *   rtp_local  局部根参数变体：只含光线生成的状态对象，判光线生成读到的四个参数与写进记录
 *              的值相同，并打印那六个值。
 *   rtp_collection 集合 1（光线生成与两个未命中）与集合 2（三个命中组与可调用）链接成光追
 *              管线，判据同 rtp_A；另打印集合与光追管线对同名导出回的标识是否相同（只记录）。
 *   rtp_bundle 在 Bundle 里录 SetPipelineState1 与 DispatchRays，直接列表设根签名与根参数后
 *              执行 Bundle，判据同 rtp_A。
 *   rtp_gi_A   层级 1.1：lib_6_5 的库（rtp_lib.hlsl 加 RTP_TIER11）建一个与 rtp_so 同样组合的
 *              状态对象（两份局部根签名都挂上），全局根签名换成四个根常量的一份，几何号乘数取
 *              1，判据同 rtp_A。这一份库的四个最近命中按 GeometryIndex() 写记录第 4 个字。
 *   rtp_gi_mul0 同一个状态对象，几何号乘数取 0（光线生成与 HG0 的第二条光线都不乘几何号）：
 *              底层结构 0 的两份几何都落到 HG0，判分组计数、校验和与各组首条记录。
 *   rtp_cfg1_none、rtp_cfg1_tri、rtp_cfg1_proc  lib_6_3 的库、与 rtp_so 同样组合，管线配置换成
 *              RAYTRACING_PIPELINE_CONFIG1，Flags 分别取 0、SKIP_TRIANGLES（0x100）与
 *              SKIP_PROCEDURAL_PRIMITIVES（0x200），各派发一遍 A。管线标志等同于给每一次
 *              TraceRay 加上同名的光线标志，因此三者的记录与 A、F、E 三遍相同。
 *   rtp_cfg1_both  Flags 取 0x300：两位互斥，CreateStateObject 须回非 S_OK。
 *   rtp_add    父对象 P（STATE_OBJECT_CONFIG 带 ALLOW_STATE_OBJECT_ADDITIONS）设过管线栈大小
 *              4096 之后经 ID3D12Device7::AddToStateObject 追加 HG1、HG2 得 C：判回 S_OK、C 对
 *              P 的五个名字回的 32 字节标识与 P 的相同、HG1 与 HG2 的标识非空且与这五个两两
 *              不同、P 对 HG1 回空、C 的当前管线栈大小为 4096（WARP 对追加出来的对象回 0，
 *              软件适配器上这一项不判，明细行写 stack_check=warp-skip），再经 C 派发一遍 A。
 *   rtp_add_orphan  先销毁 P 再经 C 派发一遍 A；然后把一个集合追加到 C 得 D，判七个旧名字的
 *              标识与 C 的相同、HGF 的标识非空，再经 D 派发一遍 A。
 *   rtp_ei_A  层级 1.1 的间接派发：命令签名只含一项 DISPATCH_RAYS（步长 104、不带根签名），
 *              参数缓冲里一条 16×16×1 的命令，各表地址与 rtp_A 相同，判据同 rtp_A。
 *   rtp_ei_partial 同上一份签名，参数缓冲里一条 13×7×1 的命令；记录缓冲每次派发前填
 *              0xdeadbeef，判 165 条保持原值（首条 13 号）与整数校验和。
 *   rtp_ei_zero 同上一份签名，参数缓冲里一条 0×16×1 的命令，一条光线都不派发，判整份记录
 *              保持预填值。
 *   rtp_ei_count  MaxCommandCount 2，两条命令依次为 13×7×1 与 16×16×1，带计数缓冲；计数取
 *              0、1、2、5 各派发一遍（每次重新预填），分别判四个校验和，四次都对才 PASS。
 *   rtp_ei_state  命令签名是「两项根常量（0 号根参数、偏移 1、两个双字）加 DISPATCH_RAYS」
 *              （步长 112、带全局根签名），直接列表先把 tmax 设成 100；两条命令
 *              {掩码 0xff、标志 0、16×16×1} 与 {掩码 0xff、标志 0x08、13×7×1}，判分组计数、
 *              校验和与各组首条记录。
 *   最后十三项要层级 1.1，层级低于 1.1 时 SKIP reason=tier_1_0。
 *
 * 记录（按 D3D12 光线查询的记录布局）：8 个 uint，依次是状态（0 未命中、1 三角形、
 * 2 程序化、0xffffffff 光线生成写的初值）、实例自定义号、实例号、图元号、几何号（着色器模型
 * 6.3 没有 GeometryIndex()，最近命中按局部根常量里的标签换算：HG1 的 0x22 写 1，其余写 0；
 * 层级 1.1 的 rtp_gi_A 与 rtp_gi_mul0 用的是 lib_6_5 的那一份库，直接写 GeometryIndex()）、
 * asuint(命中 t)、命中种类与标签（标签在 bit 8..15）、第 7 个字（HG0 为可调用输出与第二条
 * 光线命中的实例自定义号）。整数校验和是 sum over records of sum_{k≠5} (k+1)*rec[k]，按 2^32
 * 取模，第 5 个字（t 的位型）按下标单独按 1e-5 的容差比。
 *
 * 整组按 11_0 建一次设备；看门狗每一步缺省 60000 ms（-t 改）。不开窗口，不绘制：所有取值写进 UAV
 * 后读回比对，屏幕上看不到任何内容。设备在某一项之后被移除时，该项判失败并写出原因，其后各项
 * 照常运行。
 *
 * 状态对象缓存：同一台设备上描述相同的状态对象只建一次（d12p_rtp_so_get，按描述与 DXIL 字节的
 * 哈希查），rtp_ei_* 取 rtp_so 建的那一份；每次取打一行 so=cached 或 so=built（带建立的毫秒数）。
 * -fresh 时每一项都自己建。判建立本身的 rtp_so 与 rtp_cfg1_both 总是自己建。
 *
 * -only <名字,…>：只运行列出的子测试，其余打 SKIP reason=not_selected。rtp_caps 与组的准备
 * （根签名、场景）总是运行；选中 rtp_stack 或任何派发项（rtp_A～rtp_bundle）时 rtp_so 一并运行；
 * 一个函数判的几项一起运行（rtp_gi_*、rtp_cfg1_none/_tri/_proc、rtp_ei_*）；选中 rtp_add_orphan
 * 时 rtp_add 一并运行。
 */
#ifndef D12PROBE_RTP_H
#define D12PROBE_RTP_H

#include "d3d12probe_rtp_dxil.h"
#include "d3d12probe_rtp11_dxil.h"

/* 明细行的前缀 */
#define D12P_RTP_TAG "D12P-RTP"

/* 光线的网格与记录的 uint 个数，与 hlsl/rtp_lib.hlsl 的 RTP_GRID、RTP_REC 相同 */
#define D12P_RTP_GRID 16u
#define D12P_RTP_REC 8u
#define D12P_RTP_RAYS (D12P_RTP_GRID * D12P_RTP_GRID)

/* 状态对象的三个数值：载荷、命中属性与递归深度，与 rtp_lib.hlsl 的结构逐项对应 */
#define D12P_RTP_PAYLOAD_BYTES 36u
#define D12P_RTP_ATTRIB_BYTES 8u
#define D12P_RTP_DEPTH 2u
/* 单体变体的递归深度 */
#define D12P_RTP_FLAT_DEPTH 1u

/* 着色器标识 32 字节（D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES）。命中组的记录是标识加一个双字
 * 的标签，按 32 对齐后步长 64；rtp_stride 变体用 128 字节的步长 */
#define D12P_RTP_IDENT 32u
#define D12P_RTP_HG_ARGS 4u
#define D12P_RTP_HG_STRIDE 64u
#define D12P_RTP_HG_STRIDE_WIDE 128u

/* 规范要求表起点按 64 字节对齐、步长是 32 的倍数 */
#define D12P_RTP_TABLE_ALIGN 64u
#define D12P_RTP_RGEN_STRIDE 32u
#define D12P_RTP_MISS_STRIDE 32u
#define D12P_RTP_CALL_STRIDE 32u

/* 局部根参数变体的光线生成记录：标识之后 36 字节的参数，按 32 对齐后步长 96 */
#define D12P_RTP_LOCAL_ARGS 36u
#define D12P_RTP_LOCAL_STRIDE 96u
#define D12P_RTP_LOCAL_ARG_OFF 32u

/* 三个命中组的标签，写在着色器记录里标识之后的第一个双字，由局部根常量读出 */
#define D12P_RTP_TAG_HG0 0x11u
#define D12P_RTP_TAG_HG1 0x22u
#define D12P_RTP_TAG_HG2 0x33u

/* 记录缓冲的字节数：256 条记录，各 8 个双字 */
#define D12P_RTP_REC_BYTES (D12P_RTP_RAYS * D12P_RTP_REC * 4u)

/* 部分网格变体预填的记录值 */
#define D12P_RTP_PREFILL 0xdeadbeefu

/* 局部根参数变体写进记录缓冲的六个值：四个局部根参数各一个，其中根 SRV 与描述符表读的是
 * 缓冲里的第一个双字。判据是光线生成读到的值等于这些值 */
enum {
   D12P_RTP_L_HEAD = 0x000000a1, /* 偏移 0：b2 的一个双字 */
   D12P_RTP_L_SRV = 0x000000b2,  /* 根 SRV t3 的第 0 个字 */
   D12P_RTP_L_TABLE = 0x000000c3, /* 描述符表 t4 的第 0 个字 */
   D12P_RTP_L_T0 = 0x000000d4,   /* 偏移 24：b3 的第一个双字 */
   D12P_RTP_L_T1 = 0x000000d5,
   D12P_RTP_L_T2 = 0x000000d6,
   D12P_RTP_L_VALUES = 6
};

/* 根常量：与 rtp_lib.hlsl 的 RtpParams 逐项对应，三个双字 */
typedef struct D12P_RTP_PARAMS {
   float tmax;    /* 主光线的 tmax */
   unsigned mask; /* 实例掩码 */
   unsigned flags; /* 动态光线标志 */
} D12P_RTP_PARAMS;

/* lib_6_5 的那份库的根常量：末尾多一个几何号乘数，与 rtp_lib.hlsl 里定义 RTP_TIER11
 * 时的 RtpParams 相同（四个双字）。非层级 1.1 的派发只设前三个双字 */
typedef struct D12P_RTP_PARAMS11 {
   float tmax;
   unsigned mask;
   unsigned flags;
   unsigned geom_mul; /* 两个 TraceRay 的几何号乘数 */
} D12P_RTP_PARAMS11;

/* ---- 看门狗 ----------------------------------------------------------------
 * 与 -rq 的同一做法：超时打印当前子测试与步骤后终止进程，退出码 4。主线程可能阻塞在驱动
 * 调用里，因此不走 DLL 卸载与 atexit。
 *
 * 限时按步计：d12p_rtp_wd_mark 每换一个子测试或步骤就重新起算，同一步超过限时（缺省
 * 60000 ms，-t 改）仍未结束才判为挂住，WATCHDOG 行的 elapsed_ms 是这一步的用时。
 * 看门狗用来发现挂住，不限整组的总用时：转译运行的 x64 探针在开发板上建状态对象与管线
 * 状态都要数秒，整组的总用时随对象的个数增长，按总用时计会把慢当成挂住。 */
typedef struct D12P_RTP_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_RTP_WD;

/* 当前这一步开始时的计数器读数（d12p_ticks）。主线程写、看门狗线程读，经 Interlocked
 * 存取，两个线程看到的都是完整的 64 位值。 */
static volatile LONG64 g_rtp_wd_t0;
static volatile unsigned g_rtp_wd_idx;
static const char *volatile g_rtp_wd_test = "start";
static const char *volatile g_rtp_wd_step = "start";

static void
d12p_rtp_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_rtp_wd_idx = idx;
   g_rtp_wd_test = test;
   g_rtp_wd_step = step;
   InterlockedExchange64(&g_rtp_wd_t0, (LONG64)d12p_ticks());
}

static DWORD WINAPI
d12p_rtp_watchdog(LPVOID arg)
{
   D12P_RTP_WD *wd = (D12P_RTP_WD *)arg;

   for (;;) {
      /* 按当前这一步的起点算已用的时间；不到限时就只等剩下的一段，醒来后按那时的起点
       * 重算（期间换过步骤时起点已经更新，剩下的一段随之变长）。 */
      const unsigned long long t0 = (unsigned long long)InterlockedCompareExchange64(&g_rtp_wd_t0, 0, 0);
      const unsigned long long step_ms = d12p_us_since(t0) / 1000ull;

      if (step_ms >= (unsigned long long)d12p_share_ms) {
         printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu\n", D12P_RTP_TAG, g_rtp_wd_idx, g_rtp_wd_test,
                g_rtp_wd_step, step_ms);
         printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
         TerminateProcess(GetCurrentProcess(), 4);
         return 0;
      }
      if (WaitForSingleObject(wd->stop, (DWORD)((unsigned long long)d12p_share_ms - step_ms)) != WAIT_TIMEOUT)
         return 0;
   }
}

static int
d12p_rtp_wd_start(D12P_RTP_WD *wd)
{
   memset(wd, 0, sizeof(*wd));
   d12p_rtp_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_rtp_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_rtp_wd_stop(D12P_RTP_WD *wd)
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

/* ---- 容器、根签名与状态对象 ------------------------------------------------ */

static const struct d12p_pso_dxil *
d12p_rtp_dxil_find(const char *name)
{
   unsigned i;

   for (i = 0; i < d12p_rtp_dxil_count; i++) {
      if (strcmp(d12p_rtp_dxil_table[i].name, name) == 0)
         return &d12p_rtp_dxil_table[i];
   }
   return NULL;
}

/* lib_6_5 的那一份（-DRTP_TIER11=1），库名与上面相同 */
static const struct d12p_pso_dxil *
d12p_rtp11_dxil_find(const char *name)
{
   unsigned i;

   for (i = 0; i < d12p_rtp11_dxil_count; i++) {
      if (strcmp(d12p_rtp11_dxil_table[i].name, name) == 0)
         return &d12p_rtp11_dxil_table[i];
   }
   return NULL;
}

/* 状态对象缓存的条数：一个适配器上描述各不相同、建成功的状态对象不超过这个数（rtp_so、单体、
 * 局部根参数、gi、cfg1 三份，共七份），放满之后新建的不再存 */
#define D12P_RTP_CACHE_MAX 8u

/* 状态对象缓存的一条：描述的哈希、对象（缓存持有一份引用）与建它的子测试 */
typedef struct D12P_RTP_CACHED {
   unsigned long long key;
   ID3D12StateObject *so;
   const char *test;
} D12P_RTP_CACHED;

/* 一个适配器上共用的对象：三份根签名、完整状态对象与它的属性入口、场景与场景是否建好，
 * 以及这台设备上的状态对象缓存（d12p_rtp_so_get） */
typedef struct D12P_RTP_CTX {
   ID3D12RootSignature *rs;              /* 全局根签名 */
   ID3D12RootSignature *rs11;            /* 层级 1.1 的全局根签名：0 号根常量四个双字 */
   ID3D12RootSignature *local_rs;        /* 命中组标签的局部根签名 */
   ID3D12RootSignature *local_raygen_rs; /* 局部根参数变体的光线生成的局部根签名 */
   ID3D12StateObject *so;                /* 完整的光追管线状态对象 */
   ID3D12StateObjectProperties *props;
   D12P_RTAS_SCENE scene;
   int scene_ok;
   D12P_RTP_CACHED cache[D12P_RTP_CACHE_MAX];
   unsigned cache_count;
} D12P_RTP_CTX;

/* 全局根签名，三个参数：0 号 32 位根常量 b0（constants 个双字，lib_6_3 的库要 3 个，
 * lib_6_5 的库多一个几何号乘数要 4 个），1 号根 SRV t2（加速结构），2 号描述符表的 u0
 * 一项（记录缓冲）。三个参数都对所有着色器可见：光追着色器没有单独的图形或计算阶段口径。 */
static HRESULT
d12p_rtp_rs_create(ID3D12Device *dev, unsigned constants, const char *stage, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param[3];
   D3D12_DESCRIPTOR_RANGE range;

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   range.RegisterSpace = 0;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(param, 0, sizeof(param));
   param[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param[0].Constants.ShaderRegister = 0;
   param[0].Constants.RegisterSpace = 0;
   param[0].Constants.Num32BitValues = constants;
   param[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
   param[1].Descriptor.ShaderRegister = 2;
   param[1].Descriptor.RegisterSpace = 0;
   param[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param[2].DescriptorTable.NumDescriptorRanges = 1;
   param[2].DescriptorTable.pDescriptorRanges = &range;
   param[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 3;
   ver.Desc_1_0.pParameters = param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 局部根签名，一个参数：b1 空间 0 的一个双字根常量。局部根签名必须带
 * LOCAL_ROOT_SIGNATURE 标志，参数的可见性必须是 ALL。 */
static HRESULT
d12p_rtp_local_rs_create(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param;
   const char *stage = "local_rs";

   memset(&param, 0, sizeof(param));
   param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param.Constants.ShaderRegister = 1;
   param.Constants.RegisterSpace = 0;
   param.Constants.Num32BitValues = D12P_RTP_HG_ARGS / 4u; /* 4 字节的标签 = 1 个双字 */
   param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 1;
   ver.Desc_1_0.pParameters = &param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 局部根参数变体的光线生成的局部根签名，四个参数按着色器记录里的次序：0 号一个双字根常量
 * b2、1 号根 SRV t3、2 号一项 SRV 描述符表 t4、3 号三个双字根常量 b3。参数占 36 字节，与
 * 光线生成记录里的 local root arguments 布局一致。 */
static HRESULT
d12p_rtp_local_raygen_rs_create(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param[4];
   D3D12_DESCRIPTOR_RANGE range;
   const char *stage = "local_raygen_rs";
   unsigned i;

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 4;
   range.RegisterSpace = 0;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(param, 0, sizeof(param));
   param[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param[0].Constants.ShaderRegister = 2;
   param[0].Constants.RegisterSpace = 0;
   param[0].Constants.Num32BitValues = 1;
   param[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
   param[1].Descriptor.ShaderRegister = 3;
   param[1].Descriptor.RegisterSpace = 0;
   param[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param[2].DescriptorTable.NumDescriptorRanges = 1;
   param[2].DescriptorTable.pDescriptorRanges = &range;
   param[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param[3].Constants.ShaderRegister = 3;
   param[3].Constants.RegisterSpace = 0;
   param[3].Constants.Num32BitValues = 3;
   for (i = 0; i < 4u; i++)
      param[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 4;
   ver.Desc_1_0.pParameters = param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 一个 DXIL 库子对象。exports 为 0 时整库导出（NumExports 为 0） */
static void
d12p_rtp_sub_library(D3D12_STATE_SUBOBJECT *sub, D3D12_DXIL_LIBRARY_DESC *desc, const struct d12p_pso_dxil *lib,
                     D3D12_EXPORT_DESC *exports, unsigned n)
{
   memset(desc, 0, sizeof(*desc));
   desc->DXILLibrary.pShaderBytecode = lib->bytes;
   desc->DXILLibrary.BytecodeLength = lib->size;
   desc->NumExports = n;
   desc->pExports = (n != 0u) ? exports : NULL;
   memset(sub, 0, sizeof(*sub));
   sub->Type = D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY;
   sub->pDesc = desc;
}

/* 一个显式导出的描述：库里的原名，不改名 */
static void
d12p_rtp_export(D3D12_EXPORT_DESC *e, LPCWSTR name)
{
   memset(e, 0, sizeof(*e));
   e->Name = name;
}

/* 建状态对象。stage 写出失败发生的一步 */
static HRESULT
d12p_rtp_state_object(ID3D12Device *dev, D3D12_STATE_OBJECT_TYPE type, const D3D12_STATE_SUBOBJECT *sub, unsigned n,
                      ID3D12StateObject **so, const char **stage)
{
   ID3D12Device5 *dev5 = NULL;
   D3D12_STATE_OBJECT_DESC desc;
   HRESULT hr;

   *so = NULL;
   *stage = "device5";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL)
      return SUCCEEDED(hr) ? E_NOINTERFACE : hr;
   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumSubobjects = n;
   desc.pSubobjects = sub;
   *stage = "create";
   hr = dev5->lpVtbl->CreateStateObject(dev5, &desc, &IID_ID3D12StateObject, (void **)so);
   dev5->lpVtbl->Release(dev5);
   if (FAILED(hr) && *so != NULL) {
      (*so)->lpVtbl->Release(*so);
      *so = NULL;
   }
   return FAILED(hr) ? hr : S_OK;
}

/* 一个命中组子对象 */
static void
d12p_rtp_sub_hit_group(D3D12_STATE_SUBOBJECT *sub, const D3D12_HIT_GROUP_DESC *hg)
{
   memset(sub, 0, sizeof(*sub));
   sub->Type = D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP;
   sub->pDesc = hg;
}

/* 一个关联子对象：把 target 关联到 exports 列出的导出 */
static void
d12p_rtp_sub_association(D3D12_STATE_SUBOBJECT *sub, D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION *assoc,
                         const D3D12_STATE_SUBOBJECT *target, LPCWSTR *exports, unsigned n)
{
   memset(assoc, 0, sizeof(*assoc));
   assoc->pSubobjectToAssociate = target;
   assoc->NumExports = n;
   assoc->pExports = exports;
   memset(sub, 0, sizeof(*sub));
   sub->Type = D3D12_STATE_SUBOBJECT_TYPE_SUBOBJECT_TO_EXPORTS_ASSOCIATION;
   sub->pDesc = assoc;
}

/* 三个命中组：HG0（三角形，最近命中）、HG1（三角形，任意命中加最近命中）、HG2（程序化，
 * 相交加最近命中）。flat 为 1 时 HG0 的最近命中换成不发第二条光线、不调可调用着色器的那个 */
static void
d12p_rtp_fill_hit_groups(D3D12_HIT_GROUP_DESC *hg, int flat)
{
   memset(hg, 0, sizeof(*hg) * 3u);
   hg[0].HitGroupExport = L"HG0";
   hg[0].Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
   hg[0].ClosestHitShaderImport = flat ? L"rtp_hg0_flat_chit" : L"rtp_hg0_chit";
   hg[1].HitGroupExport = L"HG1";
   hg[1].Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
   hg[1].AnyHitShaderImport = L"rtp_hg1_ahit";
   hg[1].ClosestHitShaderImport = L"rtp_hg1_chit";
   hg[2].HitGroupExport = L"HG2";
   hg[2].Type = D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE;
   hg[2].IntersectionShaderImport = L"rtp_hg2_isec";
   hg[2].ClosestHitShaderImport = L"rtp_hg2_chit";
}

/* 一份状态对象描述。子对象按固定次序拼：库、命中组、着色器配置、管线配置、
 * STATE_OBJECT_CONFIG（可选）、全局根签名、命中组标签的局部根签名与它的关联、局部根参数
 * 变体的局部根签名与它的关联。库与命中组的描述由调用方持有，只在这一帧里用。 */
typedef struct D12P_RTP_SO_DESC {
   const char *lib;          /* 库的名字，与生成的头文件里表的 name 相同 */
   int lib11;                /* 1 = 取 lib_6_5 的那一份 */
   const WCHAR **exports;    /* 库子对象的显式导出；个数为 0 时整库导出 */
   unsigned export_count;
   const D3D12_HIT_GROUP_DESC *hg;
   unsigned hg_count;
   const WCHAR **tag_exports;    /* 命中组标签的局部根签名关联的导出 */
   unsigned tag_export_count;
   const WCHAR **raygen_exports; /* 局部根参数变体的光线生成的局部根签名关联的导出 */
   unsigned raygen_export_count;
   ID3D12RootSignature *global_rs;
   ID3D12RootSignature *local_rs;
   ID3D12RootSignature *local_raygen_rs;
   unsigned depth;             /* 管线配置的递归深度 */
   unsigned flags;             /* 管线配置的 Flags，只在 config1 时有用 */
   int config1;                /* 1 = 用 RAYTRACING_PIPELINE_CONFIG1 子对象 */
   int allow_additions;        /* 1 = 加 STATE_OBJECT_CONFIG 子对象带 0x4 */
   D3D12_STATE_OBJECT_TYPE type;
} D12P_RTP_SO_DESC;

/* 拼子对象用的描述与它们的存储。调用方的这一份要活到 CreateStateObject 或 AddToStateObject
 * 返回为止（运行时在调用期间读描述） */
typedef struct D12P_RTP_SO_STORE {
   D3D12_STATE_SUBOBJECT sub[12];
   D3D12_DXIL_LIBRARY_DESC dxil;
   D3D12_EXPORT_DESC exports[8];
   D3D12_RAYTRACING_SHADER_CONFIG shader_cfg;
   D3D12_RAYTRACING_PIPELINE_CONFIG cfg;
   D3D12_RAYTRACING_PIPELINE_CONFIG1 cfg1;
   D3D12_STATE_OBJECT_CONFIG so_cfg;
   D3D12_GLOBAL_ROOT_SIGNATURE global_rs;
   D3D12_LOCAL_ROOT_SIGNATURE local_root;
   D3D12_LOCAL_ROOT_SIGNATURE local_raygen;
   D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION assoc_tag;
   D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION assoc_raygen;
   unsigned count;
} D12P_RTP_SO_STORE;

/* 按描述拼子对象。容器不完整时回 0（不建状态对象） */
static int
d12p_rtp_so_fill(const D12P_RTP_SO_DESC *d, D12P_RTP_SO_STORE *st)
{
   const struct d12p_pso_dxil *lib = d->lib11 ? d12p_rtp11_dxil_find(d->lib) : d12p_rtp_dxil_find(d->lib);
   unsigned n = 0u, i;

   if (!d12p_pso_container_ok(lib))
      return 0;

   memset(st, 0, sizeof(*st));
   for (i = 0; i < d->export_count; i++)
      d12p_rtp_export(&st->exports[i], d->exports[i]);
   d12p_rtp_sub_library(&st->sub[n++], &st->dxil, lib, st->exports, d->export_count);
   for (i = 0; i < d->hg_count; i++)
      d12p_rtp_sub_hit_group(&st->sub[n++], &d->hg[i]);

   st->shader_cfg.MaxPayloadSizeInBytes = D12P_RTP_PAYLOAD_BYTES;
   st->shader_cfg.MaxAttributeSizeInBytes = D12P_RTP_ATTRIB_BYTES;
   st->sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
   st->sub[n++].pDesc = &st->shader_cfg;

   if (d->config1) {
      st->cfg1.MaxTraceRecursionDepth = d->depth;
      st->cfg1.Flags = (D3D12_RAYTRACING_PIPELINE_FLAGS)d->flags;
      st->sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG1;
      st->sub[n++].pDesc = &st->cfg1;
   } else {
      st->cfg.MaxTraceRecursionDepth = d->depth;
      st->sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG;
      st->sub[n++].pDesc = &st->cfg;
   }

   if (d->allow_additions) {
      st->so_cfg.Flags = D3D12_STATE_OBJECT_FLAG_ALLOW_STATE_OBJECT_ADDITIONS;
      st->sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_STATE_OBJECT_CONFIG;
      st->sub[n++].pDesc = &st->so_cfg;
   }

   st->global_rs.pGlobalRootSignature = d->global_rs;
   st->sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
   st->sub[n++].pDesc = &st->global_rs;

   if (d->tag_export_count != 0u) {
      D3D12_STATE_SUBOBJECT *target = &st->sub[n];

      st->local_root.pLocalRootSignature = d->local_rs;
      target->Type = D3D12_STATE_SUBOBJECT_TYPE_LOCAL_ROOT_SIGNATURE;
      target->pDesc = &st->local_root;
      n++;
      d12p_rtp_sub_association(&st->sub[n++], &st->assoc_tag, target, d->tag_exports, d->tag_export_count);
   }
   if (d->raygen_export_count != 0u) {
      D3D12_STATE_SUBOBJECT *target = &st->sub[n];

      st->local_raygen.pLocalRootSignature = d->local_raygen_rs;
      target->Type = D3D12_STATE_SUBOBJECT_TYPE_LOCAL_ROOT_SIGNATURE;
      target->pDesc = &st->local_raygen;
      n++;
      d12p_rtp_sub_association(&st->sub[n++], &st->assoc_raygen, target, d->raygen_exports, d->raygen_export_count);
   }

   st->count = n;
   return 1;
}

/* 按描述建一个状态对象。stage 写出失败发生的一步 */
static HRESULT
d12p_rtp_so_build(ID3D12Device *dev, const D12P_RTP_SO_DESC *d, ID3D12StateObject **so, const char **stage)
{
   D12P_RTP_SO_STORE st;

   *so = NULL;
   *stage = "container";
   if (!d12p_rtp_so_fill(d, &st))
      return E_FAIL;
   return d12p_rtp_state_object(dev, d->type, st.sub, st.count, so, stage);
}

/* ---- 状态对象缓存 ----------------------------------------------------------
 * 同一台设备上描述相同的状态对象只建一次：d12p_rtp_so_get 先按描述的哈希查 c->cache，查到时
 * 给出那一份（AddRef，调用方照常 Release），查不到时建一份并存进去。哈希取 FNV-1a 64，覆盖
 * 决定建出什么的全部内容：DXIL 容器的字节、是哪一份库、显式导出、命中组的名字与成员、两组局部
 * 根签名关联的导出、三份根签名的指针（同一台设备上的同一份对象）、递归深度、管线配置的种类与
 * Flags、是否允许追加，以及状态对象的类型。
 *
 * 只有描述相同的子测试才共用：完整状态对象由 rtp_so 建（它判 CreateStateObject 本身，总是自己
 * 建，建好后存进缓存），rtp_ei_* 与它描述相同，取缓存里的那一份；rtp_cfg1_both 判建立被拒，
 * 总是自己建；rtp_add 的父对象带 ALLOW_STATE_OBJECT_ADDITIONS 且要在 rtp_add_orphan 里真正销毁，
 * rtp_add_orphan 的集合与 rtp_collection 的两个集合不走这里。-fresh 时一律自己建、不存。
 *
 * 每次取都打一行
 *   D12P-RTP a<n> test=<子测试> so=cached from=<建它的子测试> key=<哈希>
 *   D12P-RTP a<n> test=<子测试> so=built ms=<CreateStateObject 的毫秒数> key=<哈希> hr=<返回值>
 * 读者据此知道哪一项省了建立、每一次建立用了多久。 */
static unsigned long long
d12p_rtp_fnv(unsigned long long h, const void *p, size_t n)
{
   const unsigned char *b = (const unsigned char *)p;

   for (size_t i = 0; i < n; i++) {
      h ^= b[i];
      h *= 0x100000001b3ull;
   }
   return h;
}

/* 宽字符串连同结尾的 0 一并计入；NULL 计成一个 0xff 字节，与空串区分 */
static unsigned long long
d12p_rtp_fnv_wstr(unsigned long long h, const WCHAR *s)
{
   static const unsigned char null_mark = 0xffu;

   if (s == NULL)
      return d12p_rtp_fnv(h, &null_mark, 1u);
   return d12p_rtp_fnv(h, s, (wcslen(s) + 1u) * sizeof(WCHAR));
}

static unsigned long long
d12p_rtp_fnv_u32(unsigned long long h, unsigned v)
{
   return d12p_rtp_fnv(h, &v, sizeof(v));
}

static unsigned long long
d12p_rtp_so_key(const D12P_RTP_SO_DESC *d, const struct d12p_pso_dxil *lib)
{
   unsigned long long h = 0xcbf29ce484222325ull;
   unsigned i;

   h = d12p_rtp_fnv(h, lib->bytes, lib->size);
   h = d12p_rtp_fnv_u32(h, (unsigned)d->lib11);
   h = d12p_rtp_fnv_u32(h, d->export_count);
   for (i = 0; i < d->export_count; i++)
      h = d12p_rtp_fnv_wstr(h, d->exports[i]);
   h = d12p_rtp_fnv_u32(h, d->hg_count);
   for (i = 0; i < d->hg_count; i++) {
      h = d12p_rtp_fnv_wstr(h, d->hg[i].HitGroupExport);
      h = d12p_rtp_fnv_u32(h, (unsigned)d->hg[i].Type);
      h = d12p_rtp_fnv_wstr(h, d->hg[i].AnyHitShaderImport);
      h = d12p_rtp_fnv_wstr(h, d->hg[i].ClosestHitShaderImport);
      h = d12p_rtp_fnv_wstr(h, d->hg[i].IntersectionShaderImport);
   }
   h = d12p_rtp_fnv_u32(h, d->tag_export_count);
   for (i = 0; i < d->tag_export_count; i++)
      h = d12p_rtp_fnv_wstr(h, d->tag_exports[i]);
   h = d12p_rtp_fnv_u32(h, d->raygen_export_count);
   for (i = 0; i < d->raygen_export_count; i++)
      h = d12p_rtp_fnv_wstr(h, d->raygen_exports[i]);
   h = d12p_rtp_fnv(h, &d->global_rs, sizeof(d->global_rs));
   h = d12p_rtp_fnv(h, &d->local_rs, sizeof(d->local_rs));
   h = d12p_rtp_fnv(h, &d->local_raygen_rs, sizeof(d->local_raygen_rs));
   h = d12p_rtp_fnv_u32(h, d->depth);
   h = d12p_rtp_fnv_u32(h, d->flags);
   h = d12p_rtp_fnv_u32(h, (unsigned)d->config1);
   h = d12p_rtp_fnv_u32(h, (unsigned)d->allow_additions);
   h = d12p_rtp_fnv_u32(h, (unsigned)d->type);
   return h;
}

/* 按描述取一个状态对象。lookup 为 0 时不查缓存、总是自己建（判建立本身的子测试用），建成功
 * 后仍存进缓存。-fresh 时不查也不存。*so 由调用方 Release。 */
static HRESULT
d12p_rtp_so_get(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, const D12P_RTP_SO_DESC *d, const char *test,
                int lookup, ID3D12StateObject **so, const char **stage)
{
   const struct d12p_pso_dxil *lib = d->lib11 ? d12p_rtp11_dxil_find(d->lib) : d12p_rtp_dxil_find(d->lib);
   unsigned long long key, t0;
   HRESULT hr;
   unsigned i;

   *so = NULL;
   if (!d12p_pso_container_ok(lib)) {
      *stage = "container";
      return E_FAIL;
   }
   key = d12p_rtp_so_key(d, lib);
   if (lookup && !g_rtp_fresh) {
      for (i = 0; i < c->cache_count; i++) {
         if (c->cache[i].key == key) {
            *so = c->cache[i].so;
            (*so)->lpVtbl->AddRef(*so);
            *stage = "cache";
            printf("%s a%u test=%s so=cached from=%s key=%016llx\n", D12P_RTP_TAG, idx, test, c->cache[i].test, key);
            return S_OK;
         }
      }
   }
   t0 = d12p_ticks();
   hr = d12p_rtp_so_build(dev, d, so, stage);
   printf("%s a%u test=%s so=built ms=%llu key=%016llx hr=0x%08lx\n", D12P_RTP_TAG, idx, test,
          d12p_us_since(t0) / 1000ull, key, (unsigned long)hr);
   if (SUCCEEDED(hr) && *so != NULL && !g_rtp_fresh && c->cache_count < D12P_RTP_CACHE_MAX) {
      (*so)->lpVtbl->AddRef(*so);
      c->cache[c->cache_count].key = key;
      c->cache[c->cache_count].so = *so;
      c->cache[c->cache_count].test = test;
      c->cache_count++;
   }
   return hr;
}

/* 完整状态对象的两组关联：命中组标签的局部根签名挂的导出（单体变体的最近命中虽然是 HG0 的
 * 成员而不必单列，仍一并写出；漏掉要关联的导出时运行时拒绝整个状态对象），以及局部根参数
 * 变体的光线生成的局部根签名挂的导出 */
static const WCHAR *d12p_rtp_tag_exports[5] = { L"HG0", L"HG1", L"HG2", L"rtp_hg0_chit",
                                                L"rtp_hg0_flat_chit" };
static const WCHAR *d12p_rtp_raygen_exports[1] = { L"rtp_local_raygen" };

/* 完整的光追管线状态对象（flat = 0，递归深度 2，HG0 用 rtp_hg0_chit）与单体变体（flat = 1，
 * 深度 1，HG0 用 rtp_hg0_flat_chit）。子对象依次是 DXIL 库（十一个函数全是导出）、三个命中组、
 * 着色器配置、管线配置、全局根签名、命中组标签的局部根签名与它的关联、局部根参数变体的局部
 * 根签名与它的关联。经状态对象缓存取（d12p_rtp_so_get），test 与 lookup 照那里的说明。 */
static HRESULT
d12p_rtp_pipeline_so_create(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, int flat, const char *test, int lookup,
                            ID3D12StateObject **so, const char **stage)
{
   D12P_RTP_SO_DESC d;
   D3D12_HIT_GROUP_DESC hg[3];

   memset(&d, 0, sizeof(d));
   d12p_rtp_fill_hit_groups(hg, flat);
   d.lib = "rtp_lib";
   d.hg = hg;
   d.hg_count = 3u;
   d.tag_exports = d12p_rtp_tag_exports;
   d.tag_export_count = 5u;
   d.raygen_exports = d12p_rtp_raygen_exports;
   d.raygen_export_count = 1u;
   d.global_rs = c->rs;
   d.local_rs = c->local_rs;
   d.local_raygen_rs = c->local_raygen_rs;
   d.depth = flat ? D12P_RTP_FLAT_DEPTH : D12P_RTP_DEPTH;
   d.type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   return d12p_rtp_so_get(idx, dev, c, &d, test, lookup, so, stage);
}


/* 局部根参数变体的状态对象：只导出光线生成 rtp_local_raygen，深度 1，挂它自己的局部根签名。
 * 经状态对象缓存取 */
static HRESULT
d12p_rtp_local_so_create(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, ID3D12StateObject **so,
                         const char **stage)
{
   D12P_RTP_SO_DESC d;

   memset(&d, 0, sizeof(d));
   d.lib = "rtp_lib";
   d.exports = d12p_rtp_raygen_exports;
   d.export_count = 1u;
   d.raygen_exports = d12p_rtp_raygen_exports;
   d.raygen_export_count = 1u;
   d.global_rs = c->rs;
   d.local_raygen_rs = c->local_raygen_rs;
   d.depth = 1u;
   d.type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   return d12p_rtp_so_get(idx, dev, c, &d, "rtp_local", 1, so, stage);
}

/* 两个集合：集合 1 含光线生成与两个未命中，集合 2 含三个命中组与可调用，各带自己的配置与
 * 根签名子对象。集合必须能把依赖解完才能立即编译（规范对集合的要求），两份都自足：着色器调用
 * 的函数、资源的绑定点都在集合里。 */
static HRESULT
d12p_rtp_collections_create(ID3D12Device *dev, D12P_RTP_CTX *c, ID3D12StateObject **col1, ID3D12StateObject **col2,
                            const char **stage)
{
   const struct d12p_pso_dxil *lib = d12p_rtp_dxil_find("rtp_lib");
   D3D12_STATE_SUBOBJECT sub[9];
   D3D12_DXIL_LIBRARY_DESC dxil;
   D3D12_EXPORT_DESC exports[6];
   D3D12_HIT_GROUP_DESC hg[3];
   D3D12_RAYTRACING_SHADER_CONFIG shader_cfg;
   D3D12_RAYTRACING_PIPELINE_CONFIG pipeline_cfg;
   D3D12_GLOBAL_ROOT_SIGNATURE global_rs;
   D3D12_LOCAL_ROOT_SIGNATURE local_root;
   D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION assoc;
   LPCWSTR first[3] = { L"rtp_raygen", L"rtp_miss0", L"rtp_miss1" };
   LPCWSTR second[6] = { L"rtp_hg0_chit", L"rtp_hg1_ahit", L"rtp_hg1_chit",
                         L"rtp_hg2_isec", L"rtp_hg2_chit", L"rtp_call" };
   LPCWSTR tag_exports[3] = { L"HG0", L"HG1", L"HG2" };
   HRESULT hr;
   unsigned i;

   *col1 = NULL;
   *col2 = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(lib))
      return E_FAIL;

   memset(&shader_cfg, 0, sizeof(shader_cfg));
   shader_cfg.MaxPayloadSizeInBytes = D12P_RTP_PAYLOAD_BYTES;
   shader_cfg.MaxAttributeSizeInBytes = D12P_RTP_ATTRIB_BYTES;
   memset(&pipeline_cfg, 0, sizeof(pipeline_cfg));
   pipeline_cfg.MaxTraceRecursionDepth = D12P_RTP_DEPTH;
   global_rs.pGlobalRootSignature = c->rs;
   local_root.pLocalRootSignature = c->local_rs;

   /* 集合 1：光线生成与两个未命中 */
   memset(sub, 0, sizeof(sub));
   for (i = 0; i < 3u; i++)
      d12p_rtp_export(&exports[i], first[i]);
   d12p_rtp_sub_library(&sub[0], &dxil, lib, exports, 3u);
   sub[1].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
   sub[1].pDesc = &shader_cfg;
   sub[2].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG;
   sub[2].pDesc = &pipeline_cfg;
   sub[3].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
   sub[3].pDesc = &global_rs;
   *stage = "collection1";
   hr = d12p_rtp_state_object(dev, D3D12_STATE_OBJECT_TYPE_COLLECTION, sub, 4u, col1, stage);
   if (FAILED(hr) || *col1 == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   /* 集合 2：三个命中组与可调用，命中组从局部根常量读标签 */
   memset(sub, 0, sizeof(sub));
   for (i = 0; i < 6u; i++)
      d12p_rtp_export(&exports[i], second[i]);
   d12p_rtp_sub_library(&sub[0], &dxil, lib, exports, 6u);
   d12p_rtp_fill_hit_groups(hg, 0);
   for (i = 0; i < 3u; i++)
      d12p_rtp_sub_hit_group(&sub[1u + i], &hg[i]);
   sub[4].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
   sub[4].pDesc = &shader_cfg;
   sub[5].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG;
   sub[5].pDesc = &pipeline_cfg;
   sub[6].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
   sub[6].pDesc = &global_rs;
   sub[7].Type = D3D12_STATE_SUBOBJECT_TYPE_LOCAL_ROOT_SIGNATURE;
   sub[7].pDesc = &local_root;
   d12p_rtp_sub_association(&sub[8], &assoc, &sub[7], tag_exports, 3u);
   *stage = "collection2";
   hr = d12p_rtp_state_object(dev, D3D12_STATE_OBJECT_TYPE_COLLECTION, sub, 9u, col2, stage);
   return hr;
}

/* 引用两个集合的光追管线：集合里的导出、配置与根签名都随集合带进来，这里只写两项 */
static HRESULT
d12p_rtp_linked_so_create(ID3D12Device *dev, ID3D12StateObject *col1, ID3D12StateObject *col2,
                          ID3D12StateObject **so, const char **stage)
{
   D3D12_STATE_SUBOBJECT sub[2];
   D3D12_EXISTING_COLLECTION_DESC existing[2];

   *so = NULL;
   memset(existing, 0, sizeof(existing));
   existing[0].pExistingCollection = col1;
   existing[1].pExistingCollection = col2;

   memset(sub, 0, sizeof(sub));
   sub[0].Type = D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION;
   sub[0].pDesc = &existing[0];
   sub[1].Type = D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION;
   sub[1].pDesc = &existing[1];

   *stage = "linked";
   return d12p_rtp_state_object(dev, D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE, sub, 2u, so, stage);
}

/* ---- 场景 ------------------------------------------------------------------ */

/* 场景与 -rtas 组同一份，只把实例 12 的 InstanceContributionToHitGroupIndex 写成 2：光线打到
 * 它（底层结构 1 的 AABB）的几何 0 时取命中组表第 2 条记录。必须在构建顶层结构之前写 */
static int
d12p_rtp_scene_instances(D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   D3D12_RAYTRACING_INSTANCE_DESC inst[4];
   HRESULT hr;
   unsigned i;

   memset(inst, 0, sizeof(inst));
   for (i = 0; i < 4u; i++) {
      inst[i].Transform[0][0] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[1][1] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[2][2] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[0][3] = d12p_rtas_inst_table[i].tx;
      inst[i].Transform[1][3] = d12p_rtas_inst_table[i].ty;
      inst[i].Transform[2][3] = d12p_rtas_inst_table[i].tz;
      inst[i].InstanceID = d12p_rtas_inst_table[i].id & 0xffffffu;
      inst[i].InstanceMask = d12p_rtas_inst_table[i].mask & 0xffu;
      inst[i].InstanceContributionToHitGroupIndex = (i == 2u) ? 2u : 0u;
      inst[i].Flags = 0u;
      inst[i].AccelerationStructure =
          s->as[d12p_rtas_inst_table[i].blas]->lpVtbl->GetGPUVirtualAddress(s->as[d12p_rtas_inst_table[i].blas]);
   }
   hr = d12p_rtas_upload_fill(s->inst, inst, sizeof(inst));
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=scene_instances hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* ---- 着色器表 -------------------------------------------------------------- */

/* 四条表在缓冲里的次序 */
enum { D12P_RTP_TBL_RGEN = 0, D12P_RTP_TBL_MISS, D12P_RTP_TBL_HIT, D12P_RTP_TBL_CALL, D12P_RTP_TBLS };

/* 光线生成记录里的局部根参数。偏移按规范：根常量按 4 字节紧排，根 SRV 与描述符表句柄各
 * 8 字节并对齐到 8，因此四个参数的偏移是 0、8、16、24 */
typedef struct D12P_RTP_RGEN_ARGS {
   unsigned head;    /* 偏移 0：b2 的一个双字 */
   UINT64 srv;       /* 偏移 8：根 SRV t3 的缓冲地址 */
   UINT64 table;     /* 偏移 16：描述符表 t4 的 GPU 描述符句柄 */
   unsigned tail[3]; /* 偏移 24：b3 的三个双字 */
} D12P_RTP_RGEN_ARGS;

/* 一套表的组名与步长。call 为空时没有可调用记录，args 为空时光线生成记录里没有局部根参数 */
typedef struct D12P_RTP_TABLE_SPEC {
   const WCHAR *rgen;
   const WCHAR *miss0, *miss1;
   const WCHAR *hit0, *hit1, *hit2;
   const WCHAR *call;
   unsigned hit_stride;
   const D12P_RTP_RGEN_ARGS *args;
} D12P_RTP_TABLE_SPEC;

/* 一套搭好的表：缓冲、各表的偏移、大小、步长与记录数 */
typedef struct D12P_RTP_TABLES {
   ID3D12Resource *res;
   UINT64 va;
   UINT64 off[D12P_RTP_TBLS];
   UINT64 size[D12P_RTP_TBLS];
   UINT64 stride[D12P_RTP_TBLS];
   unsigned count[D12P_RTP_TBLS];
   UINT64 bytes;
} D12P_RTP_TABLES;

/* 命中组的三个标签，按下标依次是 HG0、HG1、HG2 的记录 */
static const unsigned d12p_rtp_hit_tags[3] = { D12P_RTP_TAG_HG0, D12P_RTP_TAG_HG1, D12P_RTP_TAG_HG2 };

static UINT64
d12p_rtp_align64(UINT64 v)
{
   return (v + (UINT64)D12P_RTP_TABLE_ALIGN - 1ull) & ~((UINT64)D12P_RTP_TABLE_ALIGN - 1ull);
}

/* 按规范搭四条表：各表起点 64 字节对齐，记录是 32 字节标识加局部根参数，步长是 32 的倍数；
 * 命中组的记录在标识之后写标签。表建在默认堆上，初始状态 COPY_DEST，内容经上传堆拷进去，
 * 拷完转到 NON_PIXEL_SHADER_RESOURCE（规范要求的着色器表状态）。 */
static int
d12p_rtp_tables_create(ID3D12Device *dev, D12P_RTAS_PASS *pass, ID3D12StateObjectProperties *props,
                       const D12P_RTP_TABLE_SPEC *spec, D12P_RTP_TABLES *t, char *why, size_t whysz)
{
   const WCHAR *names[D12P_RTP_TBLS][3] = {
      { spec->rgen, NULL, NULL },
      { spec->miss0, spec->miss1, NULL },
      { spec->hit0, spec->hit1, spec->hit2 },
      { spec->call, NULL, NULL },
   };
   ID3D12Resource *stage = NULL;
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC rd;
   D3D12_RANGE rng = { 0, 0 }; /* 只写：CPU 不会读回 */
   unsigned char *p = NULL;
   UINT64 rel[D12P_RTP_TBLS];
   UINT64 total = 0ull;
   UINT64 shift;
   HRESULT hr;
   unsigned i, k;
   char nb[128];

   memset(t, 0, sizeof(*t));
   t->count[D12P_RTP_TBL_RGEN] = 1u;
   t->count[D12P_RTP_TBL_MISS] = (spec->miss0 != NULL) ? 2u : 0u;
   t->count[D12P_RTP_TBL_HIT] = (spec->hit0 != NULL) ? 3u : 0u;
   t->count[D12P_RTP_TBL_CALL] = (spec->call != NULL) ? 1u : 0u;
   t->stride[D12P_RTP_TBL_RGEN] = (spec->args != NULL) ? D12P_RTP_LOCAL_STRIDE : D12P_RTP_RGEN_STRIDE;
   t->stride[D12P_RTP_TBL_MISS] = D12P_RTP_MISS_STRIDE;
   t->stride[D12P_RTP_TBL_HIT] = spec->hit_stride;
   t->stride[D12P_RTP_TBL_CALL] = D12P_RTP_CALL_STRIDE;

   for (i = 0; i < D12P_RTP_TBLS; i++) {
      total = d12p_rtp_align64(total);
      rel[i] = total;
      total += (UINT64)t->count[i] * t->stride[i];
   }
   /* 多留一段：表起点要对齐到 64，缓冲的起始地址不保证已经对齐 */
   t->bytes = total + (UINT64)D12P_RTP_TABLE_ALIGN;

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_DEFAULT;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   d12p_buffer_desc(&rd, t->bytes, D3D12_RESOURCE_FLAG_NONE);
   hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                             NULL, &IID_ID3D12Resource, (void **)&t->res);
   if (FAILED(hr) || t->res == NULL) {
      snprintf(why, whysz, "step=table_buffer bytes=%llu hr=0x%08lx", (unsigned long long)t->bytes,
               (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   t->va = t->res->lpVtbl->GetGPUVirtualAddress(t->res);
   shift = ((UINT64)D12P_RTP_TABLE_ALIGN - (t->va & ((UINT64)D12P_RTP_TABLE_ALIGN - 1ull))) &
           ((UINT64)D12P_RTP_TABLE_ALIGN - 1ull);
   for (i = 0; i < D12P_RTP_TBLS; i++) {
      t->off[i] = shift + rel[i];
      t->size[i] = (UINT64)t->count[i] * t->stride[i];
   }

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_UPLOAD;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   d12p_buffer_desc(&rd, t->bytes, D3D12_RESOURCE_FLAG_NONE);
   hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                             NULL, &IID_ID3D12Resource, (void **)&stage);
   if (FAILED(hr) || stage == NULL) {
      snprintf(why, whysz, "step=table_stage hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   hr = stage->lpVtbl->Map(stage, 0, &rng, (void **)&p);
   if (FAILED(hr) || p == NULL) {
      snprintf(why, whysz, "step=table_map hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      stage->lpVtbl->Release(stage);
      return 0;
   }
   memset(p, 0, (size_t)t->bytes);
   for (i = 0; i < D12P_RTP_TBLS; i++) {
      for (k = 0; k < t->count[i]; k++) {
         const void *id = props->lpVtbl->GetShaderIdentifier(props, names[i][k]);

         if (id == NULL) {
            d12p_w2u(names[i][k], nb, sizeof(nb));
            snprintf(why, whysz, "step=identifier table=%u export=%s", i, nb);
            goto done;
         }
         memcpy(p + t->off[i] + (UINT64)k * t->stride[i], id, D12P_RTP_IDENT);
      }
   }
   for (k = 0; k < t->count[D12P_RTP_TBL_HIT]; k++)
      memcpy(p + t->off[D12P_RTP_TBL_HIT] + (UINT64)k * t->stride[D12P_RTP_TBL_HIT] + D12P_RTP_IDENT,
             &d12p_rtp_hit_tags[k], sizeof(unsigned));
   if (spec->args != NULL) {
      unsigned char *rec = p + t->off[D12P_RTP_TBL_RGEN] + D12P_RTP_LOCAL_ARG_OFF;

      memcpy(rec + 0, &spec->args->head, sizeof(unsigned));
      memcpy(rec + 8, &spec->args->srv, sizeof(UINT64));
      memcpy(rec + 16, &spec->args->table, sizeof(UINT64));
      memcpy(rec + 24, spec->args->tail, 3u * sizeof(unsigned));
   }
   stage->lpVtbl->Unmap(stage, 0, NULL);

   pass->base.list->lpVtbl->CopyBufferRegion(pass->base.list, t->res, 0ull, stage, 0ull, t->bytes);
   d12p_compute_transition(pass->base.list, t->res, D3D12_RESOURCE_STATE_COPY_DEST,
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   if (!d12p_rtas_pass_exec(dev, pass, why, whysz))
      goto done;
   stage->lpVtbl->Release(stage);
   return 1;

done:
   stage->lpVtbl->Unmap(stage, 0, NULL);
   stage->lpVtbl->Release(stage);
   return 0;
}

/* ---- 一次派发 -------------------------------------------------------------- */

/* 一个状态对象与它的表：查询属性入口、建一条命令列表、搭好四条表 */
typedef struct D12P_RTP_PIPE {
   ID3D12StateObject *so;
   ID3D12StateObjectProperties *props;
   D12P_RTAS_PASS pass;
   D12P_RTP_TABLES tbl;
} D12P_RTP_PIPE;

static int
d12p_rtp_pipe_open(ID3D12Device *dev, ID3D12StateObject *so, const D12P_RTP_TABLE_SPEC *spec, D12P_RTP_PIPE *pipe,
                   char *why, size_t whysz)
{
   HRESULT hr;

   memset(pipe, 0, sizeof(*pipe));
   pipe->so = so;
   if (so == NULL) {
      snprintf(why, whysz, "step=state_object");
      return 0;
   }
   hr = so->lpVtbl->QueryInterface(so, &IID_ID3D12StateObjectProperties, (void **)&pipe->props);
   if (FAILED(hr) || pipe->props == NULL) {
      snprintf(why, whysz, "step=properties hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   if (!d12p_rtas_pass_create(dev, &pipe->pass, why, whysz))
      return 0;
   return d12p_rtp_tables_create(dev, &pipe->pass, pipe->props, spec, &pipe->tbl, why, whysz);
}

static void
d12p_rtp_pipe_close(D12P_RTP_PIPE *pipe)
{
   if (pipe->tbl.res != NULL)
      pipe->tbl.res->lpVtbl->Release(pipe->tbl.res);
   d12p_rtas_pass_destroy(&pipe->pass);
   if (pipe->props != NULL)
      pipe->props->lpVtbl->Release(pipe->props);
   memset(pipe, 0, sizeof(*pipe));
}

/* 一份派发描述：光线生成记录、三张表的地址、大小与步长，以及派发的三维。直接派发与参数缓冲
 * 里的命令本体都按这一份填，两边的表因此是同一批 */
static void
d12p_rtp_rays_desc(const D12P_RTP_TABLES *t, unsigned width, unsigned height, D3D12_DISPATCH_RAYS_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->RayGenerationShaderRecord.StartAddress = t->va + t->off[D12P_RTP_TBL_RGEN];
   d->RayGenerationShaderRecord.SizeInBytes = t->size[D12P_RTP_TBL_RGEN];
   if (t->count[D12P_RTP_TBL_MISS] != 0u) {
      d->MissShaderTable.StartAddress = t->va + t->off[D12P_RTP_TBL_MISS];
      d->MissShaderTable.SizeInBytes = t->size[D12P_RTP_TBL_MISS];
      d->MissShaderTable.StrideInBytes = t->stride[D12P_RTP_TBL_MISS];
   }
   if (t->count[D12P_RTP_TBL_HIT] != 0u) {
      d->HitGroupTable.StartAddress = t->va + t->off[D12P_RTP_TBL_HIT];
      d->HitGroupTable.SizeInBytes = t->size[D12P_RTP_TBL_HIT];
      d->HitGroupTable.StrideInBytes = t->stride[D12P_RTP_TBL_HIT];
   }
   if (t->count[D12P_RTP_TBL_CALL] != 0u) {
      d->CallableShaderTable.StartAddress = t->va + t->off[D12P_RTP_TBL_CALL];
      d->CallableShaderTable.SizeInBytes = t->size[D12P_RTP_TBL_CALL];
      d->CallableShaderTable.StrideInBytes = t->stride[D12P_RTP_TBL_CALL];
   }
   d->Width = width;
   d->Height = height;
   d->Depth = 1u;
}

/* 一次间接派发用的命令签名与参数缓冲。参数缓冲的命令由调用方按签名排好；counted 为 1 时
 * 另建一个计数缓冲，值是本次派发开始时写进去的 count_value */
typedef struct D12P_RTP_EI {
   ID3D12CommandSignature *sig;
   const void *args;
   UINT64 args_bytes;
   unsigned max_commands;
   int counted;
   unsigned count_value;
} D12P_RTP_EI;

/* 在录制中的列表里把 data 写进默认堆的缓冲：先转到 COPY_DEST 从上传堆拷进去，再转到
 * INDIRECT_ARGUMENT（应用读参数缓冲与计数缓冲的状态）。buffer 与 stage 都由调用方释放 */
static int
d12p_rtp_ei_buffer(ID3D12Device *dev, ID3D12GraphicsCommandList *cl, const char *step, const void *data,
                   UINT64 bytes, ID3D12Resource **buffer, ID3D12Resource **stage, char *why, size_t whysz)
{
   *buffer = NULL;
   *stage = NULL;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_DEFAULT, step, bytes, buffer, why, whysz))
      return 0;
   if (!d12p_rtas_upload_new(dev, step, data, bytes, stage, why, whysz))
      return 0;
   d12p_compute_transition(cl, *buffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
   cl->lpVtbl->CopyBufferRegion(cl, *buffer, 0ull, *stage, 0ull, bytes);
   d12p_compute_transition(cl, *buffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
   return 1;
}

/* 一次派发的参数。heap 非空时用它（0 号槽由派发写记录缓冲的 UAV，1 号槽的局部根参数内容由
 * 调用方预先写好），为空时派发自己建一张；ei 非空时改为经 ExecuteIndirect 派发 */
typedef struct D12P_RTP_LAUNCH {
   UINT64 tlas;               /* 顶层结构的 GPU 地址 */
   unsigned width, height, depth;
   float tmax;
   unsigned mask, flags;
   int prefill;               /* 1 = 记录缓冲先填 0xdeadbeef */
   int bundle;                /* 1 = 在 Bundle 里录 SetPipelineState1 与 DispatchRays */
   ID3D12DescriptorHeap *heap; /* 非空时用这张堆，调用方保证 1 号槽已填好 */
   unsigned geom_mul;         /* 几何号乘数，只在 rs 非空时进根常量 */
   ID3D12RootSignature *rs;   /* 非空时用它当全局根签名（0 号根常量四个双字的那份） */
   const D12P_RTP_EI *ei;     /* 非空时改为经 ExecuteIndirect 派发，三维与表在参数缓冲里 */
} D12P_RTP_LAUNCH;

/* 一次派发：建记录缓冲、回读缓冲与（需要时）一张两槽的描述符堆，设全局根参数、绑光追管线、
 * DispatchRays，随后读回 256 条记录。派发用的是计算根签名与计算根参数（规范：光追用计算根
 * 签名与计算根参数）。l->ei 非空时改为把参数缓冲（与计数缓冲）建在默认堆上、经上传堆拷进去、
 * 转到 INDIRECT_ARGUMENT，再录一次 ExecuteIndirect。 */
static int
d12p_rtp_launch(ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe, const D12P_RTP_LAUNCH *l, unsigned *rec,
                char *why, size_t whysz)
{
   static unsigned prefill_words[D12P_RTP_REC_BYTES / 4u];
   static int prefill_ready;
   ID3D12Resource *rbuf = NULL, *rback = NULL, *up = NULL;
   ID3D12Resource *abuf = NULL, *aup = NULL, *cbuf = NULL, *cup = NULL;
   ID3D12DescriptorHeap *heap = l->heap;
   ID3D12CommandAllocator *balloc = NULL;
   ID3D12GraphicsCommandList4 *bundle = NULL;
   D3D12_DISPATCH_RAYS_DESC desc;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   D12P_RTP_PARAMS11 params;
   ID3D12GraphicsCommandList *cl = pipe->pass.base.list;
   ID3D12GraphicsCommandList4 *cl4 = pipe->pass.list4;
   const D12P_RTP_TABLES *t = &pipe->tbl;
   void *mapped = NULL;
   HRESULT map_hr = E_FAIL;
   HRESULT hr;
   unsigned i;
   int ok = 0;

   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "rtp_rec", D12P_RTP_REC_BYTES, &rbuf, why, whysz))
      return 0;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_RTP_REC_BYTES, D3D12_RESOURCE_FLAG_NONE, &rback);
   if (FAILED(hr) || rback == NULL) {
      snprintf(why, whysz, "step=readback hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   if (l->prefill) {
      if (!prefill_ready) {
         for (i = 0; i < D12P_RTP_REC_BYTES / 4u; i++)
            prefill_words[i] = D12P_RTP_PREFILL;
         prefill_ready = 1;
      }
      if (!d12p_rtas_upload_new(dev, "rtp_prefill", prefill_words, D12P_RTP_REC_BYTES, &up, why, whysz))
         goto done;
   }

   if (heap == NULL) {
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (FAILED(hr) || heap == NULL) {
         snprintf(why, whysz, "step=heap hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
         heap = NULL;
         goto done;
      }
   }
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu);
   heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
   memset(&uav, 0, sizeof(uav));
   uav.Format = DXGI_FORMAT_UNKNOWN;
   uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
   uav.Buffer.FirstElement = 0;
   uav.Buffer.NumElements = D12P_RTP_REC_BYTES / 4u;
   uav.Buffer.StructureByteStride = 4u; /* RWStructuredBuffer<uint> */
   dev->lpVtbl->CreateUnorderedAccessView(dev, rbuf, NULL, &uav, cpu);

   memset(&desc, 0, sizeof(desc));
   if (l->ei == NULL)
      d12p_rtp_rays_desc(t, l->width, l->height, &desc);

   memset(&params, 0, sizeof(params));
   params.tmax = l->tmax;
   params.mask = l->mask;
   params.flags = l->flags;
   params.geom_mul = l->geom_mul;

   hr = pipe->pass.base.alloc->lpVtbl->Reset(pipe->pass.base.alloc);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=allocator_reset hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   hr = cl4->lpVtbl->Reset(cl4, pipe->pass.base.alloc, NULL);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=list_reset hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   if (up != NULL) {
      d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, rbuf, 0ull, up, 0ull, D12P_RTP_REC_BYTES);
      d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   }
   if (l->ei != NULL) {
      if (!d12p_rtp_ei_buffer(dev, cl, "ei_args", l->ei->args, l->ei->args_bytes, &abuf, &aup, why, whysz))
         goto done;
      if (l->ei->counted) {
         const unsigned value = l->ei->count_value;

         if (!d12p_rtp_ei_buffer(dev, cl, "ei_count", &value, sizeof(value), &cbuf, &cup, why, whysz))
            goto done;
      }
   }
   cl->lpVtbl->SetComputeRootSignature(cl, (l->rs != NULL) ? l->rs : c->rs);
   cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
   /* 0 号根常量三个双字；lib_6_5 的库的那份根签名多一个几何号乘数 */
   cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, (l->rs != NULL) ? 4u : 3u, &params, 0);
   cl->lpVtbl->SetComputeRootShaderResourceView(cl, 1, l->tlas);
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 2, gpu);

   if (l->ei != NULL) {
      /* 间接的一支：管线状态换成光追管线之后执行参数缓冲里的命令。签名改根参数时，每条命令
       * 里的根常量覆盖直接列表设的对应双字 */
      cl4->lpVtbl->SetPipelineState1(cl4, pipe->so);
      cl->lpVtbl->ExecuteIndirect(cl, l->ei->sig, l->ei->max_commands, abuf, 0ull, cbuf, 0ull);
   } else if (l->bundle) {
      hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE, &IID_ID3D12CommandAllocator,
                                              (void **)&balloc);
      if (FAILED(hr) || balloc == NULL) {
         snprintf(why, whysz, "step=bundle_allocator hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
         goto done;
      }
      hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, balloc, NULL,
                                          &IID_ID3D12GraphicsCommandList4, (void **)&bundle);
      if (FAILED(hr) || bundle == NULL) {
         snprintf(why, whysz, "step=bundle_list hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
         goto done;
      }
      bundle->lpVtbl->SetPipelineState1(bundle, pipe->so);
      bundle->lpVtbl->DispatchRays(bundle, &desc);
      hr = bundle->lpVtbl->Close(bundle);
      if (FAILED(hr)) {
         snprintf(why, whysz, "step=bundle_close hr=0x%08lx", (unsigned long)hr);
         goto done;
      }
      cl->lpVtbl->ExecuteBundle(cl, (ID3D12GraphicsCommandList *)bundle);
   } else {
      cl4->lpVtbl->SetPipelineState1(cl4, pipe->so);
      cl4->lpVtbl->DispatchRays(cl4, &desc);
   }
   d12p_rtas_uav_barrier(cl, NULL);
   d12p_compute_transition(cl, rbuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rback, 0ull, rbuf, 0ull, D12P_RTP_REC_BYTES);

   if (!d12p_rtas_pass_exec(dev, &pipe->pass, why, whysz))
      goto done;
   mapped = d12p_rtas_map(rback, D12P_RTP_REC_BYTES, &map_hr);
   if (mapped == NULL) {
      snprintf(why, whysz, "step=map hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   memcpy(rec, mapped, (size_t)D12P_RTP_REC_BYTES);
   d12p_rtas_unmap(rback);
   mapped = NULL;
   ok = 1;

done:
   if (bundle != NULL)
      bundle->lpVtbl->Release(bundle);
   if (balloc != NULL)
      balloc->lpVtbl->Release(balloc);
   if (l->heap == NULL && heap != NULL)
      heap->lpVtbl->Release(heap);
   if (cup != NULL)
      cup->lpVtbl->Release(cup);
   if (cbuf != NULL)
      cbuf->lpVtbl->Release(cbuf);
   if (aup != NULL)
      aup->lpVtbl->Release(aup);
   if (abuf != NULL)
      abuf->lpVtbl->Release(abuf);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rback != NULL)
      rback->lpVtbl->Release(rback);
   if (rbuf != NULL)
      rbuf->lpVtbl->Release(rbuf);
   return ok;
}

/* ---- 期望值与判据 ---------------------------------------------------------- */

/* 一条期望的分组：状态、实例自定义号、几何号、第二条光线的实例自定义号（记录第 7 个字的低
 * 16 位）、条数、首条光线的序号、首条光线的整条记录与它的 HitT。取值照
 * 场景的实例表与上面的记录规则算出；HitT 按 1e-5 的容差比，其余字段逐位相同 */
typedef struct D12P_RTP_EXPECT {
   unsigned status;
   unsigned cid;
   unsigned geom;
   unsigned second;
   unsigned count;
   unsigned first_ray;
   unsigned rec[D12P_RTP_REC];
   float t;
} D12P_RTP_EXPECT;

/* 一遍的期望：子测试名、遍名、光线标志、实例掩码、tmax、整数校验和、是否要层级 1.1、
 * 分组表与分组数。分组条数之和为 256 */
typedef struct D12P_RTP_PASS {
   const char *test;
   const char *name;
   unsigned flags;
   unsigned mask;
   float tmax;
   unsigned checksum;
   int tier11;
   const D12P_RTP_EXPECT *groups;
   unsigned group_count;
   unsigned geom_mul; /* 交给根常量的几何号乘数 */
   int lib11;         /* 1 = 派发时用四个根常量的全局根签名（lib_6_5 的库） */
} D12P_RTP_PASS;

static const D12P_RTP_EXPECT d12p_rtp_groups_A[] = {
   { 0x0u, 0u, 0u, 0x00u, 200u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 6u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x1u, 11u, 0u, 0xffu, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000022ffu, 0x00000000u }, 3.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_B[] = {
   { 0x0u, 0u, 0u, 0x00u, 236u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 10u, 0u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                      0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_C[] = {
   { 0x0u, 0u, 0u, 0x00u, 252u, 0u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_E[] = {
   { 0x0u, 0u, 0u, 0x00u, 204u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 6u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x1u, 11u, 0u, 0xffu, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000022ffu, 0x00000000u }, 3.000000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_F[] = {
   { 0x0u, 0u, 0u, 0x00u, 252u, 0u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_G[] = {
   { 0x0u, 0u, 0u, 0x00u, 210u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 7u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 11u, 0u, 0xffu, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_H[] = {
   { 0x0u, 0u, 0u, 0x00u, 248u, 2u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000022ffu, 0x00000000u }, 3.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_I[] = {
   { 0x0u, 0u, 0u, 0x00u, 236u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 10u, 0u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                      0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

static const D12P_RTP_EXPECT d12p_rtp_groups_J[] = {
   { 0x0u, 0u, 0u, 0x00u, 200u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0xffffffffu, 0u, 0u, 0x00u, 56u, 0u, { 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                            0x00000000u, 0x00000000u, 0x00000000u }, 0.000000f },
};

/* rtp_gi_mul0：同一个 lib_6_5 的库，几何号乘数取 0。命中组因此不看几何号：底层结构 0 的两份
 * 几何都落到 HG0，底层结构 1 的几何 0 仍取实例贡献值给的 HG2；记录第 4 个字仍是
 * GeometryIndex()。取值按场景表与几何号乘数 0 的规则算出 */
static const D12P_RTP_EXPECT d12p_rtp_groups_gi_mul0[] = {
   { 0x0u, 0u, 0u, 0x00u, 172u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 6u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0xffu, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 11u, 0u, 0xffu, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 11u, 1u, 0xffu, 28u, 31u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000001u, 0x40c00000u,
                                       0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
   { 0x1u, 13u, 1u, 0x0au, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000011ff, 0x001b000au }, 3.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

/* rtp_ei_state：两条命令排在一个参数缓冲里。第 0 条是 A 遍的 16×16×1（光线标志 0），第 1 条
 * 是 J 遍的 13×7×1（光线标志 SKIP_CLOSEST_HIT_SHADER）；两条的实例掩码都是 0xff，tmax 由直接
 * 列表设成 100。i<13 且 j<7 的 91 条光线按第 1 条命令的 J 遍写，其余按 A 遍写，因此分组只有
 * 四组。取值按场景表与这两条命令的参数算出 */
static const D12P_RTP_EXPECT d12p_rtp_groups_ei_state[] = {
   { 0x0u, 0u, 0u, 0x00u, 200u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 11u, 0u, 0xffu, 7u, 13u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u,
                                      0x40c00000u, 0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u,
                                       0x40700000u, 0x00003305u, 0x00000000u }, 3.750000f },
   { 0xffffffffu, 0u, 0u, 0x00u, 45u, 0u, { 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u,
                                            0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u }, 0.000000f },
};

/* 九遍。E、F 两个跳过图元的光线标志是层级 1.1 才有的，层级低于 1.1 时跳过 */
#define D12P_RTP_PASS_COUNT 9u
static const D12P_RTP_PASS d12p_rtp_passes[D12P_RTP_PASS_COUNT] = {
   { "rtp_A", "A_none", 0x000u, 0xffu, 100.0f, 544981399u, 0, d12p_rtp_groups_A, 7u, 0u, 0 },
   { "rtp_B", "B_mask01", 0x000u, 0x01u, 100.0f, 111185850u, 0, d12p_rtp_groups_B, 4u, 0u, 0 },
   { "rtp_C", "C_cull_back", 0x010u, 0xffu, 100.0f, 365836u, 0, d12p_rtp_groups_C, 2u, 0u, 0 },
   { "rtp_E", "E_skip_procedural", 0x200u, 0xffu, 100.0f, 544615563u, 1, d12p_rtp_groups_E, 6u, 0u, 0 },
   { "rtp_F", "F_skip_triangles", 0x100u, 0xffu, 100.0f, 365836u, 1, d12p_rtp_groups_F, 2u, 0u, 0 },
   { "rtp_G", "G_cull_non_opaque", 0x080u, 0xffu, 100.0f, 555220733u, 0, d12p_rtp_groups_G, 4u, 0u, 0 },
   { "rtp_H", "H_tmax_4_5", 0x000u, 0xffu, 4.5f, 42993013u, 0, d12p_rtp_groups_H, 4u, 0u, 0 },
   { "rtp_I", "I_force_opaque_first_hit", 0x005u, 0x01u, 100.0f, 111185850u, 0, d12p_rtp_groups_I, 4u, 0u, 0 },
   { "rtp_J", "J_skip_closest_hit", 0x008u, 0xffu, 100.0f, 4294967240u, 0, d12p_rtp_groups_J, 2u, 0u, 0 },
};

/* 整数校验和：每条记录取 sum_{k≠5} (k+1) * rec[k]，按 2^32 取模。第 5 个字（t 的位型）
 * 不参与，它单独按容差比 */
static unsigned
d12p_rtp_checksum(const unsigned *rec)
{
   unsigned sum = 0u;
   unsigned i, k;

   for (i = 0; i < D12P_RTP_RAYS; i++) {
      const unsigned *r = &rec[i * D12P_RTP_REC];

      for (k = 0; k < D12P_RTP_REC; k++) {
         if (k != 5u)
            sum = (sum + (k + 1u) * r[k]) & 0xffffffffu;
      }
   }
   return sum;
}

static float
d12p_rtp_asfloat(unsigned u)
{
   float f;

   memcpy(&f, &u, sizeof(f));
   return f;
}

/* 两个 HitT 相差不超过 1e-5 */
static int
d12p_rtp_close(float a, float b)
{
   float d = a - b;

   if (d < 0.0f)
      d = -d;
   return d <= 1e-5f;
}

/* 记录缓冲里仍是预填值 0xdeadbeef 的条数与首条的序号：没有被派发到的光线保持原值 */
static void
d12p_rtp_prefilled(const unsigned *rec, unsigned *count, unsigned *first)
{
   unsigned n = 0u, f = 0xffffffffu;
   unsigned i, k;

   for (i = 0; i < D12P_RTP_RAYS; i++) {
      const unsigned *r = &rec[i * D12P_RTP_REC];
      int kept = 1;

      for (k = 0; k < D12P_RTP_REC; k++)
         if (r[k] != D12P_RTP_PREFILL)
            kept = 0;
      if (kept) {
         if (n == 0u)
            f = i;
         n++;
      }
   }
   *count = n;
   *first = f;
}

/* 判一遍：整数校验和、每组的分组条数与首条记录（第 5 个字按 1e-5 的容差比，其余逐位相同），
 * 以及各组条数之和是否覆盖全部 256 条。首条不符时写出字段名、序号与取值 */
static int
d12p_rtp_judge(const D12P_RTP_PASS *p, const unsigned *rec, unsigned *checksum_out, char *why, size_t whysz)
{
   static const char *const fields[D12P_RTP_REC] = { "status", "cid", "instance", "primitive", "geometry",
                                                     "t",      "kind", "second" };
   const unsigned checksum = d12p_rtp_checksum(rec);
   unsigned counted = 0u;
   unsigned g, i, k;
   int ok = 1;

   *checksum_out = checksum;
   if (checksum != p->checksum) {
      snprintf(why, whysz, "checksum got=%u want=%u", checksum, p->checksum);
      ok = 0;
   }
   for (g = 0; g < p->group_count; g++) {
      const D12P_RTP_EXPECT *e = &p->groups[g];
      unsigned n = 0u, first = 0xffffffffu;

      for (i = 0; i < D12P_RTP_RAYS; i++) {
         const unsigned *r = &rec[i * D12P_RTP_REC];

         if (r[0] == e->status && r[1] == e->cid && r[4] == e->geom && (r[7] & 0xffffu) == e->second) {
            n++;
            if (first == 0xffffffffu)
               first = i;
         }
      }
      counted += n;
      if (n != e->count) {
         if (ok)
            snprintf(why, whysz, "group status=0x%x cid=%u geom=%u second=0x%02x count=%u want=%u", e->status, e->cid,
                     e->geom, e->second, n, e->count);
         ok = 0;
         continue;
      }
      if (first != e->first_ray) {
         if (ok)
            snprintf(why, whysz, "group status=0x%x cid=%u geom=%u first=%u want=%u", e->status, e->cid, e->geom, first,
                     e->first_ray);
         ok = 0;
         continue;
      }
      for (k = 0; k < D12P_RTP_REC; k++) {
         const unsigned got = rec[first * D12P_RTP_REC + k];
         const int bad = (k == 5u) ? !d12p_rtp_close(d12p_rtp_asfloat(got), e->t) : (got != e->rec[k]);

         if (bad) {
            if (ok) {
               if (k == 5u)
                  snprintf(why, whysz, "first field=%s ray=%u got=%.6f want=%.6f", fields[k], first,
                           (double)d12p_rtp_asfloat(got), (double)e->t);
               else
                  snprintf(why, whysz, "first field=%s ray=%u got=0x%08x want=0x%08x", fields[k], first, got,
                           e->rec[k]);
            }
            ok = 0;
            break;
         }
      }
   }
   if (ok && counted != D12P_RTP_RAYS) {
      snprintf(why, whysz, "records counted=%u want=%u", counted, D12P_RTP_RAYS);
      ok = 0;
   }
   return ok;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 完整状态对象与它的表用的组名 */
static void
d12p_rtp_spec_full(D12P_RTP_TABLE_SPEC *s, unsigned hit_stride)
{
   memset(s, 0, sizeof(*s));
   s->rgen = L"rtp_raygen";
   s->miss0 = L"rtp_miss0";
   s->miss1 = L"rtp_miss1";
   s->hit0 = L"HG0";
   s->hit1 = L"HG1";
   s->hit2 = L"HG2";
   s->call = L"rtp_call";
   s->hit_stride = hit_stride;
}

/* 单体变体的表：HG0 的最近命中换成不发第二条光线的那个，可调用表不建 */
static void
d12p_rtp_spec_flat(D12P_RTP_TABLE_SPEC *s)
{
   memset(s, 0, sizeof(*s));
   s->rgen = L"rtp_raygen";
   s->miss0 = L"rtp_miss0";
   s->miss1 = L"rtp_miss1";
   s->hit0 = L"HG0";
   s->hit1 = L"HG1";
   s->hit2 = L"HG2";
   s->call = NULL;
   s->hit_stride = D12P_RTP_HG_STRIDE;
}

/* 标识的全部 32 字节都是 0：正常的标识不会如此，出错时有些实现回一块全 0 的内存 */
static int
d12p_rtp_ident_zero(const void *id)
{
   const unsigned char *p = (const unsigned char *)id;
   unsigned k;

   for (k = 0; k < D12P_RTP_IDENT; k++)
      if (p[k] != 0)
         return 0;
   return 1;
}

/* rtp_so：建完整状态对象，取七个标识与两个应当回空的名字。七个标识两两按 32 字节比较。 */
static void
d12p_rtp_so(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const WCHAR *const names[7] = { L"rtp_raygen", L"rtp_miss0", L"rtp_miss1",
                                          L"HG0",        L"HG1",       L"HG2",
                                          L"rtp_call" };
   static const char *const labels[7] = { "raygen", "miss0", "miss1", "HG0", "HG1", "HG2", "call" };
   char why[192] = "";
   const char *stage = "rs";
   void *id[7];
   HRESULT hr;
   unsigned i, j;
   unsigned distinct = 0u;
   int ok = 1;

   memset(id, 0, sizeof(id));
   d12p_rtp_wd_mark(idx, "rtp_so", "state_object");
   hr = d12p_rtp_pipeline_so_create(idx, dev, c, 0, "rtp_so", 0, &c->so, &stage);
   if (FAILED(hr) || c->so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_so %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_so", 0, why);
      return;
   }
   hr = c->so->lpVtbl->QueryInterface(c->so, &IID_ID3D12StateObjectProperties, (void **)&c->props);
   if (FAILED(hr) || c->props == NULL) {
      (void)snprintf(why, sizeof(why), "stage=properties hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_so %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_so", 0, why);
      return;
   }

   /* 七个标识：非空、不全为 0、两两不同 */
   for (i = 0; i < 7u; i++) {
      id[i] = c->props->lpVtbl->GetShaderIdentifier(c->props, names[i]);
      if (id[i] == NULL) {
         if (ok)
            (void)snprintf(why, sizeof(why), "no_identifier name=%s", labels[i]);
         ok = 0;
         continue;
      }
      if (d12p_rtp_ident_zero(id[i])) {
         if (ok)
            (void)snprintf(why, sizeof(why), "zero_identifier name=%s", labels[i]);
         ok = 0;
      }
   }
   for (i = 0; i < 7u; i++) {
      int unique = 1;

      if (id[i] == NULL)
         continue;
      for (j = 0; j < 7u; j++) {
         if (j == i || id[j] == NULL)
            continue;
         if (memcmp(id[i], id[j], D12P_RTP_IDENT) == 0) {
            /* 同一对只报一次，报较小的那一对 */
            if (i < j && ok) {
               (void)snprintf(why, sizeof(why), "same_identifier names=%s,%s", labels[i], labels[j]);
               ok = 0;
            }
            unique = 0;
         }
      }
      if (unique)
         distinct++;
   }

   /* 命中组里的单个着色器名与不存在的名字都回空：标识只对光线生成、命中组、未命中与
    * 可调用四种导出有效 */
   {
      void *single = c->props->lpVtbl->GetShaderIdentifier(c->props, L"rtp_hg1_ahit");
      void *unknown = c->props->lpVtbl->GetShaderIdentifier(c->props, L"rtp_missing");

      printf("%s a%u test=rtp_so hr=0x%08lx ident=7 distinct=%u single=0x%p unknown=0x%p\n", D12P_RTP_TAG, idx,
             (unsigned long)hr, distinct, single, unknown);
      if (single != NULL) {
         if (ok)
            (void)snprintf(why, sizeof(why), "single_shader_has_identifier name=rtp_hg1_ahit");
         ok = 0;
      }
      if (unknown != NULL) {
         if (ok)
            (void)snprintf(why, sizeof(why), "unknown_name_has_identifier name=rtp_missing");
         ok = 0;
      }
   }
   d12p_test("rtp_so", ok, why);
}

/* 栈大小一项用的名字：次序固定 */
enum {
   D12P_RTP_S_RGS = 0, /* 光线生成 */
   D12P_RTP_S_MS0,     /* 0 号未命中 */
   D12P_RTP_S_MS1,     /* 1 号未命中 */
   D12P_RTP_S_CALL,    /* 可调用 */
   D12P_RTP_S_HG0_CHS, /* HG0 的最近命中 */
   D12P_RTP_S_HG1_AHS, /* HG1 的任意命中 */
   D12P_RTP_S_HG1_CHS, /* HG1 的最近命中 */
   D12P_RTP_S_HG2_IS,  /* HG2 的相交 */
   D12P_RTP_S_HG2_CHS, /* HG2 的最近命中 */
   D12P_RTP_S_COUNT
};

static const WCHAR *const d12p_rtp_stack_names[D12P_RTP_S_COUNT] = {
   L"rtp_raygen", L"rtp_miss0", L"rtp_miss1", L"rtp_call",
   L"HG0::closesthit", L"HG1::anyhit", L"HG1::closesthit", L"HG2::intersection", L"HG2::closesthit",
};

/* 明细行里用的短名，与上面的名字逐项对应 */
static const char *const d12p_rtp_stack_labels[D12P_RTP_S_COUNT] = {
   "rtp_raygen", "rtp_miss0", "rtp_miss1", "rtp_call",
   "HG0::closesthit", "HG1::anyhit", "HG1::closesthit", "HG2::intersection", "HG2::closesthit",
};

static UINT64
d12p_rtp_max2(UINT64 a, UINT64 b)
{
   return a > b ? a : b;
}

/* rtp_stack：九项栈大小读数、两个应当回 0xffffffff 的名字、缺省管线栈大小与设定后的读数。
 * 缺省值按规范（Raytracing.md 第 2650～2708 行）由同一批读数算出：
 *   RGSMax + max(CHSMax, MSMax, ISMax+AHSMax) * min(1, depth)
 *          + max(CHSMax, MSMax) * max(depth-1, 0) + 2 * CSMax
 * 栈大小的数值只记录：各实现对同一段着色器给出的字节数不同，判的是三者之间的关系。 */
static void
d12p_rtp_stack(unsigned idx, D12P_RTP_CTX *c)
{
   char why[192] = "";
   UINT64 v[D12P_RTP_S_COUNT];
   UINT64 chs, ms, top, want, got, after;
   UINT64 bare, unknown;
   unsigned i;
   int ok = 1;

   d12p_rtp_wd_mark(idx, "rtp_stack", "shader_sizes");
   for (i = 0; i < D12P_RTP_S_COUNT; i++) {
      v[i] = c->props->lpVtbl->GetShaderStackSize(c->props, d12p_rtp_stack_names[i]);
      if (v[i] == 0xffffffffull) {
         if (ok)
            (void)snprintf(why, sizeof(why), "no_stack_size name=%s", d12p_rtp_stack_labels[i]);
         ok = 0;
      }
   }

   chs = d12p_rtp_max2(d12p_rtp_max2(v[D12P_RTP_S_HG0_CHS], v[D12P_RTP_S_HG1_CHS]), v[D12P_RTP_S_HG2_CHS]);
   ms = d12p_rtp_max2(v[D12P_RTP_S_MS0], v[D12P_RTP_S_MS1]);
   top = d12p_rtp_max2(d12p_rtp_max2(chs, ms), v[D12P_RTP_S_HG2_IS] + v[D12P_RTP_S_HG1_AHS]);
   want = v[D12P_RTP_S_RGS] + top * (D12P_RTP_DEPTH > 0u ? 1ull : 0ull) +
          d12p_rtp_max2(chs, ms) * (D12P_RTP_DEPTH > 1u ? (UINT64)(D12P_RTP_DEPTH - 1u) : 0ull) +
          2ull * v[D12P_RTP_S_CALL];

   d12p_rtp_wd_mark(idx, "rtp_stack", "pipeline_size");
   got = c->props->lpVtbl->GetPipelineStackSize(c->props);
   bare = c->props->lpVtbl->GetShaderStackSize(c->props, L"HG0");
   unknown = c->props->lpVtbl->GetShaderStackSize(c->props, L"rtp_missing");

   printf("%s a%u test=rtp_stack raygen=%llu miss0=%llu miss1=%llu callable=%llu HG0_chit=%llu HG1_ahit=%llu "
          "HG1_chit=%llu HG2_isec=%llu HG2_chit=%llu default=%llu pipeline=%llu HG0=0x%llx unknown=0x%llx\n",
          D12P_RTP_TAG, idx, (unsigned long long)v[D12P_RTP_S_RGS], (unsigned long long)v[D12P_RTP_S_MS0],
          (unsigned long long)v[D12P_RTP_S_MS1], (unsigned long long)v[D12P_RTP_S_CALL],
          (unsigned long long)v[D12P_RTP_S_HG0_CHS], (unsigned long long)v[D12P_RTP_S_HG1_AHS],
          (unsigned long long)v[D12P_RTP_S_HG1_CHS], (unsigned long long)v[D12P_RTP_S_HG2_IS],
          (unsigned long long)v[D12P_RTP_S_HG2_CHS], (unsigned long long)want, (unsigned long long)got,
          (unsigned long long)bare, (unsigned long long)unknown);

   if (bare != 0xffffffffull) {
      if (ok)
         (void)snprintf(why, sizeof(why), "hit_group_name_has_size name=HG0 value=%llu", (unsigned long long)bare);
      ok = 0;
   }
   if (unknown != 0xffffffffull) {
      if (ok)
         (void)snprintf(why, sizeof(why), "unknown_name_has_size name=rtp_missing value=%llu",
                       (unsigned long long)unknown);
      ok = 0;
   }
   if (got != want) {
      if (ok)
         (void)snprintf(why, sizeof(why), "pipeline_stack_size got=%llu want=%llu depth=%u",
                       (unsigned long long)got, (unsigned long long)want, (unsigned)D12P_RTP_DEPTH);
      ok = 0;
   }

   /* 设定值按最优的方式存回：设 4096 之后读回 4096。运行时丢弃大于等于 0xffffffff 的设定，
    * 4096 在范围之内 */
   d12p_rtp_wd_mark(idx, "rtp_stack", "set_size");
   c->props->lpVtbl->SetPipelineStackSize(c->props, 4096ull);
   after = c->props->lpVtbl->GetPipelineStackSize(c->props);
   if (after != 4096ull) {
      if (ok)
         (void)snprintf(why, sizeof(why), "set_pipeline_stack_size set=4096 got=%llu", (unsigned long long)after);
      ok = 0;
   }
   d12p_test("rtp_stack", ok, why);
}

/* 一遍跑一次：派发、判据、打一行明细与一行判定 */
static void
d12p_rtp_run_one(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe, const D12P_RTP_PASS *p,
                 int bundle, int prefill)
{
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   D12P_RTP_LAUNCH l;
   char why[192] = "";
   unsigned checksum = 0u;
   int ok;

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.width = D12P_RTP_GRID;
   l.height = D12P_RTP_GRID;
   l.depth = 1u;
   l.tmax = p->tmax;
   l.mask = p->mask;
   l.flags = p->flags;
   l.prefill = prefill;
   l.bundle = bundle;
   l.geom_mul = p->geom_mul;
   l.rs = p->lib11 ? c->rs11 : NULL;

   d12p_rtp_wd_mark(idx, p->test, p->name);
   if (!d12p_rtp_launch(dev, c, pipe, &l, rec, why, sizeof(why))) {
      printf("%s a%u test=%s pass=%s step=launch %s\n", D12P_RTP_TAG, idx, p->test, p->name, why);
      d12p_test(p->test, 0, why);
      return;
   }
   ok = d12p_rtp_judge(p, rec, &checksum, why, sizeof(why));
   printf("%s a%u test=%s pass=%s checksum=%u want=%u groups=%u\n", D12P_RTP_TAG, idx, p->test, p->name, checksum,
          p->checksum, p->group_count);
   d12p_test(p->test, ok, why);
}

/* 九遍：每遍一次提交、一次读回。E、F 要层级 1.1 */
static void
d12p_rtp_pass_loop(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe, unsigned tier)
{
   unsigned i;

   for (i = 0; i < D12P_RTP_PASS_COUNT; i++) {
      const D12P_RTP_PASS *p = &d12p_rtp_passes[i];

      if (!d12p_only_want(p->test)) {
         d12p_test_skip(p->test, idx, "not_selected");
         continue;
      }
      if (p->tier11 && tier < (unsigned)D3D12_RAYTRACING_TIER_1_1) {
         d12p_test_skip(p->test, idx, "tier_1_0");
         continue;
      }
      d12p_rtp_run_one(idx, dev, c, pipe, p, 0, 0);
   }
}

/* rtp_flat_A：单体变体（递归深度 1、HG0 用 rtp_hg0_flat_chit、没有可调用表）跑 A 遍。
 * 判校验和与「记录第 7 个字一律为 0」 */
static void
d12p_rtp_flat(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const D12P_RTP_PASS flat = { "rtp_flat_A", "flat_A", 0x000u, 0xffu, 100.0f, 2257399u, 0, NULL, 0u, 0u,
                                       0 };
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   ID3D12StateObject *so = NULL;
   const char *stage = "container";
   D12P_RTP_LAUNCH l;
   char why[192] = "";
   unsigned checksum = 0u, nonzero = 0u, first_nonzero = 0xffffffffu;
   HRESULT hr;
   unsigned i;
   int ok = 1;

   d12p_rtp_wd_mark(idx, "rtp_flat_A", "state_object");
   hr = d12p_rtp_pipeline_so_create(idx, dev, c, 1, "rtp_flat_A", 1, &so, &stage);
   if (FAILED(hr) || so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      d12p_test("rtp_flat_A", 0, why);
      return;
   }
   d12p_rtp_spec_flat(&spec);
   if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_flat_A step=pipe %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_flat_A", 0, why);
      so->lpVtbl->Release(so);
      return;
   }

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.width = D12P_RTP_GRID;
   l.height = D12P_RTP_GRID;
   l.depth = 1u;
   l.tmax = flat.tmax;
   l.mask = flat.mask;
   l.flags = flat.flags;

   d12p_rtp_wd_mark(idx, "rtp_flat_A", "launch");
   if (!d12p_rtp_launch(dev, c, &pipe, &l, rec, why, sizeof(why))) {
      printf("%s a%u test=rtp_flat_A step=launch %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_flat_A", 0, why);
   } else {
      checksum = d12p_rtp_checksum(rec);
      for (i = 0; i < D12P_RTP_RAYS; i++) {
         if (rec[i * D12P_RTP_REC + 7] != 0u) {
            if (nonzero == 0u)
               first_nonzero = i;
            nonzero++;
         }
      }
      if (checksum != flat.checksum) {
         (void)snprintf(why, sizeof(why), "checksum got=%u want=%u", checksum, flat.checksum);
         ok = 0;
      }
      if (ok && nonzero != 0u) {
         (void)snprintf(why, sizeof(why), "word7 nonzero=%u first=%u", nonzero, first_nonzero);
         ok = 0;
      }
      printf("%s a%u test=rtp_flat_A pass=flat_A checksum=%u want=%u word7_nonzero=%u depth=%u\n", D12P_RTP_TAG, idx,
             checksum, flat.checksum, nonzero, (unsigned)D12P_RTP_FLAT_DEPTH);
      d12p_test("rtp_flat_A", ok, why);
   }

   d12p_rtp_pipe_close(&pipe);
   so->lpVtbl->Release(so);
}

/* rtp_partial：A 遍派发 13×7×1，记录缓冲先填 0xdeadbeef。判 165 条保持原值（首条 13 号）与
 * 整数校验和 */
static void
d12p_rtp_partial(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe)
{
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   D12P_RTP_LAUNCH l;
   char why[192] = "";
   unsigned checksum, untouched = 0u, first_untouched = 0xffffffffu;
   int ok = 1;

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.width = 13u;
   l.height = 7u;
   l.depth = 1u;
   l.tmax = 100.0f;
   l.mask = 0xffu;
   l.flags = 0u;
   l.prefill = 1;

   d12p_rtp_wd_mark(idx, "rtp_partial", "launch");
   if (!d12p_rtp_launch(dev, c, pipe, &l, rec, why, sizeof(why))) {
      printf("%s a%u test=rtp_partial step=launch %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_partial", 0, why);
      return;
   }
   checksum = d12p_rtp_checksum(rec);
   d12p_rtp_prefilled(rec, &untouched, &first_untouched);
   if (checksum != 3472122760u) {
      (void)snprintf(why, sizeof(why), "checksum got=%u want=3472122760", checksum);
      ok = 0;
   }
   if (ok && untouched != 165u) {
      (void)snprintf(why, sizeof(why), "untouched got=%u want=165", untouched);
      ok = 0;
   }
   if (ok && first_untouched != 13u) {
      (void)snprintf(why, sizeof(why), "untouched_first got=%u want=13", first_untouched);
      ok = 0;
   }
   printf("%s a%u test=rtp_partial pass=partial_13x7 dispatch=13,7,1 checksum=%u want=3472122760 untouched=%u "
          "first=%u\n",
          D12P_RTP_TAG, idx, checksum, untouched, first_untouched);
   d12p_test("rtp_partial", ok, why);
}

/* rtp_stride：命中组步长 128，判据同 A 遍 */
static void
d12p_rtp_stride(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const D12P_RTP_PASS stride = { "rtp_stride", "stride_128", 0x000u, 0xffu, 100.0f, 544981399u, 0,
                                         d12p_rtp_groups_A, 7u, 0u, 0 };
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   char why[192] = "";

   d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE_WIDE);
   d12p_rtp_wd_mark(idx, "rtp_stride", "pipe");
   if (!d12p_rtp_pipe_open(dev, c->so, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_stride step=pipe %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_stride", 0, why);
      return;
   }
   d12p_rtp_run_one(idx, dev, c, &pipe, &stride, 0, 0);
   d12p_rtp_pipe_close(&pipe);
}

/* rtp_bundle：在 Bundle 里录 SetPipelineState1 与 DispatchRays，直接列表设根签名与根参数后
 * 执行 Bundle，判据同 A 遍 */
static void
d12p_rtp_bundle(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe)
{
   static const D12P_RTP_PASS first = { "rtp_bundle", "A_none", 0x000u, 0xffu, 100.0f, 544981399u, 0,
                                        d12p_rtp_groups_A, 7u, 0u, 0 };

   d12p_rtp_run_one(idx, dev, c, pipe, &first, 1, 0);
}

/* rtp_local：局部根参数变体。光线生成把四个局部根参数各读出一个值写进记录缓冲，判读到的
 * 值与写进着色器记录的值相同。记录里的偏移是 0、8、16、24，记录 68 字节、步长 96 */
#define D12P_RTP_LOCAL_BUF_BYTES 256u /* 两个缓冲都按 256 字节建，原始视图取 64 个元素 */

static int
d12p_rtp_local_buf(ID3D12Device *dev, const char *step, unsigned value, ID3D12Resource **out, char *why,
                   size_t whysz)
{
   static unsigned words[D12P_RTP_LOCAL_BUF_BYTES / 4u];

   memset(words, 0, sizeof(words));
   words[0] = value;
   return d12p_rtas_upload_new(dev, step, words, sizeof(words), out, why, whysz);
}

static void
d12p_rtp_local(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const unsigned want[D12P_RTP_L_VALUES] = { D12P_RTP_L_HEAD, D12P_RTP_L_SRV, D12P_RTP_L_TABLE,
                                                     D12P_RTP_L_T0,   D12P_RTP_L_T1,  D12P_RTP_L_T2 };
   static const char *const labels[D12P_RTP_L_VALUES] = { "b2", "srv_t3", "table_t4", "b3_0", "b3_1", "b3_2" };
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_RGEN_ARGS args;
   D12P_RTP_PIPE pipe;
   ID3D12StateObject *so = NULL;
   ID3D12Resource *srv_buf = NULL, *tbl_buf = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D12P_RTP_LAUNCH l;
   const char *stage = "container";
   char why[192] = "";
   UINT increment;
   HRESULT hr;
   unsigned i;
   int ok = 1;

   /* 两个 256 字节的缓冲：根 SRV 与描述符表各读第一个双字 */
   if (!d12p_rtp_local_buf(dev, "rtp_local_srv", D12P_RTP_L_SRV, &srv_buf, why, sizeof(why))) {
      printf("%s a%u test=rtp_local step=srv %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
      return;
   }
   if (!d12p_rtp_local_buf(dev, "rtp_local_table", D12P_RTP_L_TABLE, &tbl_buf, why, sizeof(why))) {
      printf("%s a%u test=rtp_local step=table %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
      srv_buf->lpVtbl->Release(srv_buf);
      return;
   }
   increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                         &heap);
   if (FAILED(hr) || heap == NULL) {
      (void)snprintf(why, sizeof(why), "step=heap hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_local %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
      tbl_buf->lpVtbl->Release(tbl_buf);
      srv_buf->lpVtbl->Release(srv_buf);
      return;
   }
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu);
   heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
   {
      /* 1 号槽是描述符表的内容：原始视图，R32_TYPELESS 加 RAW 标志 */
      D3D12_CPU_DESCRIPTOR_HANDLE slot = cpu;

      slot.ptr += (SIZE_T)increment;
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R32_TYPELESS;
      srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Buffer.FirstElement = 0;
      srv.Buffer.NumElements = D12P_RTP_LOCAL_BUF_BYTES / 4u;
      srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
      dev->lpVtbl->CreateShaderResourceView(dev, tbl_buf, &srv, slot);
   }

   d12p_rtp_wd_mark(idx, "rtp_local", "state_object");
   hr = d12p_rtp_local_so_create(idx, dev, c, &so, &stage);
   if (FAILED(hr) || so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_local %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
      heap->lpVtbl->Release(heap);
      tbl_buf->lpVtbl->Release(tbl_buf);
      srv_buf->lpVtbl->Release(srv_buf);
      return;
   }

   /* 记录里的四个参数：0 号一个双字、偏移 8 的根 SRV 地址、偏移 16 的描述符表句柄、
    * 偏移 24 的三个双字。句柄取堆的 1 号槽，派发用的就是这张堆 */
   memset(&args, 0, sizeof(args));
   args.head = D12P_RTP_L_HEAD;
   args.srv = srv_buf->lpVtbl->GetGPUVirtualAddress(srv_buf);
   args.table = gpu.ptr + (UINT64)increment;
   args.tail[0] = D12P_RTP_L_T0;
   args.tail[1] = D12P_RTP_L_T1;
   args.tail[2] = D12P_RTP_L_T2;

   memset(&spec, 0, sizeof(spec));
   spec.rgen = L"rtp_local_raygen";
   spec.hit_stride = D12P_RTP_HG_STRIDE;
   spec.args = &args;

   d12p_rtp_wd_mark(idx, "rtp_local", "pipe");
   if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_local step=pipe %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
      so->lpVtbl->Release(so);
      heap->lpVtbl->Release(heap);
      tbl_buf->lpVtbl->Release(tbl_buf);
      srv_buf->lpVtbl->Release(srv_buf);
      return;
   }

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.width = 1u;
   l.height = 1u;
   l.depth = 1u;
   l.tmax = 100.0f;
   l.mask = 0xffu;
   l.flags = 0u;
   l.heap = heap;

   d12p_rtp_wd_mark(idx, "rtp_local", "launch");
   if (!d12p_rtp_launch(dev, c, &pipe, &l, rec, why, sizeof(why))) {
      printf("%s a%u test=rtp_local step=launch %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_local", 0, why);
   } else {
      for (i = 0; i < D12P_RTP_L_VALUES; i++) {
         if (rec[i] != want[i]) {
            if (ok)
               (void)snprintf(why, sizeof(why), "value field=%s got=0x%08x want=0x%08x", labels[i], rec[i], want[i]);
            ok = 0;
         }
      }
      printf("%s a%u test=rtp_local values=%u,%u,%u,%u,%u,%u args=%u record=%u stride=%u tail=%u,%u\n",
             D12P_RTP_TAG, idx, rec[0], rec[1], rec[2], rec[3], rec[4], rec[5], (unsigned)D12P_RTP_LOCAL_ARGS,
             (unsigned)(D12P_RTP_IDENT + D12P_RTP_LOCAL_ARGS), (unsigned)D12P_RTP_LOCAL_STRIDE, rec[6], rec[7]);
      d12p_test("rtp_local", ok, why);
   }

   d12p_rtp_pipe_close(&pipe);
   so->lpVtbl->Release(so);
   heap->lpVtbl->Release(heap);
   tbl_buf->lpVtbl->Release(tbl_buf);
   srv_buf->lpVtbl->Release(srv_buf);
}

/* rtp_collection：两个集合链接成光追管线跑 A 遍；另打印集合与光追管线对同名导出回的标识
 * 是否相同（只记录） */
static void
d12p_rtp_collection(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const D12P_RTP_PASS first = { "rtp_collection", "A_none", 0x000u, 0xffu, 100.0f, 544981399u, 0,
                                        d12p_rtp_groups_A, 7u, 0u, 0 };
   static const WCHAR *const names[3] = { L"rtp_raygen", L"rtp_miss0", L"rtp_miss1" };
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   ID3D12StateObject *col1 = NULL, *col2 = NULL, *so = NULL;
   ID3D12StateObjectProperties *col1_props = NULL;
   const char *stage = "container";
   char why[192] = "";
   HRESULT hr;
   unsigned same = 0u, i;

   d12p_rtp_wd_mark(idx, "rtp_collection", "collections");
   hr = d12p_rtp_collections_create(dev, c, &col1, &col2, &stage);
   if (FAILED(hr) || col1 == NULL || col2 == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_collection %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_collection", 0, why);
      if (col2 != NULL)
         col2->lpVtbl->Release(col2);
      if (col1 != NULL)
         col1->lpVtbl->Release(col1);
      return;
   }
   d12p_rtp_wd_mark(idx, "rtp_collection", "linked");
   hr = d12p_rtp_linked_so_create(dev, col1, col2, &so, &stage);
   if (FAILED(hr) || so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_collection %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_collection", 0, why);
      col2->lpVtbl->Release(col2);
      col1->lpVtbl->Release(col1);
      return;
   }

   d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
   d12p_rtp_wd_mark(idx, "rtp_collection", "pipe");
   if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_collection step=pipe %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_collection", 0, why);
   } else {
      d12p_rtp_run_one(idx, dev, c, &pipe, &first, 0, 0);

      /* 集合 1 与光追管线对同名导出回的标识是否相同：只记录 */
      hr = col1->lpVtbl->QueryInterface(col1, &IID_ID3D12StateObjectProperties, (void **)&col1_props);
      if (SUCCEEDED(hr) && col1_props != NULL) {
         for (i = 0; i < 3u; i++) {
            const void *a = col1_props->lpVtbl->GetShaderIdentifier(col1_props, names[i]);
            const void *b = pipe.props->lpVtbl->GetShaderIdentifier(pipe.props, names[i]);

            if (a != NULL && b != NULL && memcmp(a, b, D12P_RTP_IDENT) == 0)
               same++;
         }
         col1_props->lpVtbl->Release(col1_props);
      }
      printf("%s a%u test=rtp_collection ident_same=%u/3\n", D12P_RTP_TAG, idx, same);
      d12p_rtp_pipe_close(&pipe);
   }

   so->lpVtbl->Release(so);
   col2->lpVtbl->Release(col2);
   col1->lpVtbl->Release(col1);
}

/* ---- 层级 1.1 的八项 ------------------------------------------------------- */

/* 经一个状态对象派发一遍 A（16×16×1、光线标志 0、掩码 0xff、tmax 100）并按一遍的期望判定。
 * 派发失败时打出原因并回 0；checksum 给明细行用 */
static int
d12p_rtp_launch_a(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe, const D12P_RTP_PASS *p,
                  const char *test, unsigned *checksum, char *why, size_t whysz)
{
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   D12P_RTP_LAUNCH l;

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.width = D12P_RTP_GRID;
   l.height = D12P_RTP_GRID;
   l.depth = 1u;
   l.tmax = p->tmax;
   l.mask = p->mask;
   l.flags = p->flags;
   l.geom_mul = p->geom_mul;
   l.rs = p->lib11 ? c->rs11 : NULL;

   d12p_rtp_wd_mark(idx, test, "launch");
   if (!d12p_rtp_launch(dev, c, pipe, &l, rec, why, whysz)) {
      printf("%s a%u test=%s step=launch %s\n", D12P_RTP_TAG, idx, test, why);
      return 0;
   }
   return d12p_rtp_judge(p, rec, checksum, why, whysz);
}

/* 一遍的明细行与判定行，与第三阶段九遍的写法相同 */
static void
d12p_rtp_a_result(unsigned idx, const D12P_RTP_PASS *p, int ok, unsigned checksum, const char *why)
{
   printf("%s a%u test=%s pass=%s checksum=%u want=%u groups=%u\n", D12P_RTP_TAG, idx, p->test, p->name, checksum,
          p->checksum, p->group_count);
   d12p_test(p->test, ok, why);
}

/* rtp_gi_A 与 rtp_gi_mul0：一个 lib_6_5 的库（rtp_lib.hlsl 加 RTP_TIER11）建的状态对象，与
 * rtp_so 同样组合（两份局部根签名都挂上），全局根签名换成四个根常量的一份，几何号乘数取 1
 * 与 0 各派发一遍 A。四个最近命中按 GeometryIndex() 写记录第 4 个字 */
static void
d12p_rtp_gi(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const D12P_RTP_PASS mul1 = { "rtp_gi_A", "gi_A_mul1", 0x000u, 0xffu, 100.0f, 544981399u, 1,
                                       d12p_rtp_groups_A, 7u, 1u, 1 };
   static const D12P_RTP_PASS mul0 = { "rtp_gi_mul0", "gi_A_mul0", 0x000u, 0xffu, 100.0f, 963598967u, 1,
                                       d12p_rtp_groups_gi_mul0, 8u, 0u, 1 };
   D12P_RTP_SO_DESC d;
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   D3D12_HIT_GROUP_DESC hg[3];
   ID3D12StateObject *so = NULL;
   const char *stage = "container";
   char why[192] = "";
   unsigned checksum = 0u;
   HRESULT hr;
   int ok;

   d12p_rtp_wd_mark(idx, "rtp_gi_A", "state_object");
   memset(&d, 0, sizeof(d));
   d12p_rtp_fill_hit_groups(hg, 0);
   d.lib = "rtp_lib";
   d.lib11 = 1;
   d.hg = hg;
   d.hg_count = 3u;
   d.tag_exports = d12p_rtp_tag_exports;
   d.tag_export_count = 5u;
   d.raygen_exports = d12p_rtp_raygen_exports;
   d.raygen_export_count = 1u;
   d.global_rs = c->rs11;
   d.local_rs = c->local_rs;
   d.local_raygen_rs = c->local_raygen_rs;
   d.depth = D12P_RTP_DEPTH;
   d.type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   hr = d12p_rtp_so_get(idx, dev, c, &d, "rtp_gi_A", 1, &so, &stage);
   if (FAILED(hr) || so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_gi_A step=state_object %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_gi_A", 0, why);
      d12p_test("rtp_gi_mul0", 0, why);
      return;
   }

   d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
   d12p_rtp_wd_mark(idx, "rtp_gi_A", "pipe");
   if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_gi_A step=pipe %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_gi_A", 0, why);
      d12p_test("rtp_gi_mul0", 0, why);
      so->lpVtbl->Release(so);
      return;
   }
   ok = d12p_rtp_launch_a(idx, dev, c, &pipe, &mul1, "rtp_gi_A", &checksum, why, sizeof(why));
   d12p_rtp_a_result(idx, &mul1, ok, checksum, why);
   ok = d12p_rtp_launch_a(idx, dev, c, &pipe, &mul0, "rtp_gi_mul0", &checksum, why, sizeof(why));
   d12p_rtp_a_result(idx, &mul0, ok, checksum, why);
   d12p_rtp_pipe_close(&pipe);
   so->lpVtbl->Release(so);
}

/* 管线配置 1 的一份状态对象：lib_6_3 的库、与 rtp_so 同样组合，管线配置换成
 * RAYTRACING_PIPELINE_CONFIG1，Flags 取给定的值。经状态对象缓存取，test 与 lookup 照那里的说明 */
static HRESULT
d12p_rtp_cfg1_so(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, unsigned flags, const char *test, int lookup,
                 ID3D12StateObject **so, const char **stage)
{
   D12P_RTP_SO_DESC d;
   D3D12_HIT_GROUP_DESC hg[3];

   memset(&d, 0, sizeof(d));
   d12p_rtp_fill_hit_groups(hg, 0);
   d.lib = "rtp_lib";
   d.hg = hg;
   d.hg_count = 3u;
   d.tag_exports = d12p_rtp_tag_exports;
   d.tag_export_count = 5u;
   d.raygen_exports = d12p_rtp_raygen_exports;
   d.raygen_export_count = 1u;
   d.global_rs = c->rs;
   d.local_rs = c->local_rs;
   d.local_raygen_rs = c->local_raygen_rs;
   d.depth = D12P_RTP_DEPTH;
   d.config1 = 1;
   d.flags = flags;
   d.type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   return d12p_rtp_so_get(idx, dev, c, &d, test, lookup, so, stage);
}

/* rtp_cfg1_none、rtp_cfg1_tri、rtp_cfg1_proc：Flags 取 0、0x100、0x200 各建一个状态对象并派发
 * 一遍 A。管线标志等同于给每一次 TraceRay 加上同名的光线标志，光线标志本身仍是 0，因此分组
 * 与只加光线标志的 A、F、E 三遍相同 */
static void
d12p_rtp_cfg1(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const D12P_RTP_PASS none = { "rtp_cfg1_none", "cfg1_none", 0x000u, 0xffu, 100.0f, 544981399u, 1,
                                       d12p_rtp_groups_A, 7u, 0u, 0 };
   static const D12P_RTP_PASS tri = { "rtp_cfg1_tri", "cfg1_tri", 0x000u, 0xffu, 100.0f, 365836u, 1,
                                      d12p_rtp_groups_F, 2u, 0u, 0 };
   static const D12P_RTP_PASS proc = { "rtp_cfg1_proc", "cfg1_proc", 0x000u, 0xffu, 100.0f, 544615563u, 1,
                                       d12p_rtp_groups_E, 6u, 0u, 0 };
   static const D12P_RTP_PASS *const passes[3] = { &none, &tri, &proc };
   static const unsigned flags[3] = { 0u, 0x100u, 0x200u };
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   ID3D12StateObject *so = NULL;
   const char *stage = "container";
   char why[192] = "";
   unsigned checksum = 0u;
   unsigned i;
   int ok;

   for (i = 0; i < 3u; i++) {
      d12p_rtp_wd_mark(idx, passes[i]->test, "state_object");
      if (FAILED(d12p_rtp_cfg1_so(idx, dev, c, flags[i], passes[i]->test, 1, &so, &stage)) || so == NULL) {
         (void)snprintf(why, sizeof(why), "stage=%s flags=0x%x", stage, flags[i]);
         printf("%s a%u test=%s step=state_object %s\n", D12P_RTP_TAG, idx, passes[i]->test, why);
         d12p_test(passes[i]->test, 0, why);
         continue;
      }
      d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
      d12p_rtp_wd_mark(idx, passes[i]->test, "pipe");
      if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
         printf("%s a%u test=%s step=pipe %s\n", D12P_RTP_TAG, idx, passes[i]->test, why);
         d12p_test(passes[i]->test, 0, why);
      } else {
         ok = d12p_rtp_launch_a(idx, dev, c, &pipe, passes[i], passes[i]->test, &checksum, why, sizeof(why));
         d12p_rtp_a_result(idx, passes[i], ok, checksum, why);
         d12p_rtp_pipe_close(&pipe);
      }
      so->lpVtbl->Release(so);
      so = NULL;
   }
}

/* rtp_cfg1_both：Flags 取 0x300。两位互斥（Raytracing.md 5485-5486 行），CreateStateObject 须回
 * 非 S_OK；运行时先拒绝时不进驱动，记录的是运行时拒绝 */
static void
d12p_rtp_cfg1_both(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   ID3D12StateObject *so = NULL;
   const char *stage = "container";
   char why[192] = "";
   HRESULT hr;

   d12p_rtp_wd_mark(idx, "rtp_cfg1_both", "state_object");
   hr = d12p_rtp_cfg1_so(idx, dev, c, 0x300u, "rtp_cfg1_both", 0, &so, &stage);
   printf("%s a%u test=rtp_cfg1_both flags=0x300 stage=%s hr=0x%08lx\n", D12P_RTP_TAG, idx, stage,
          (unsigned long)hr);
   if (so != NULL)
      so->lpVtbl->Release(so);
   if (SUCCEEDED(hr))
      (void)snprintf(why, sizeof(why), "flags=0x300 accepted hr=0x%08lx", (unsigned long)hr);
   d12p_test("rtp_cfg1_both", FAILED(hr), why);
}

/* 取一个导出的 32 字节标识并复制下来：标识指向状态对象的内部，父对象销毁之后不能再用。
 * 取不到时写出名字并回 0 */
static int
d12p_rtp_ident_fetch(ID3D12StateObjectProperties *props, const WCHAR *name, const char *label, unsigned char *out,
                     char *why, size_t whysz)
{
   const void *id = props->lpVtbl->GetShaderIdentifier(props, name);

   if (id == NULL) {
      (void)snprintf(why, whysz, "no_identifier name=%s", label);
      return 0;
   }
   memcpy(out, id, D12P_RTP_IDENT);
   return 1;
}

/* 追加用到的七个标识：前五个是父对象导出的，后两个是追加部分新加的 */
#define D12P_RTP_ADD_IDENTS 7u

static const WCHAR *const d12p_rtp_add_names[D12P_RTP_ADD_IDENTS] = {
   L"rtp_raygen", L"rtp_miss0", L"rtp_miss1", L"HG0", L"rtp_call", L"HG1", L"HG2",
};

static const char *const d12p_rtp_add_labels[D12P_RTP_ADD_IDENTS] = {
   "rtp_raygen", "rtp_miss0", "rtp_miss1", "HG0", "rtp_call", "HG1", "HG2",
};

/* rtp_add 与 rtp_add_orphan 之间的状态：父对象、子对象、子对象的属性入口与七个标识的 32 字节
 * 副本（父对象销毁之后仍要用它们比较） */
typedef struct D12P_RTP_ADD {
   ID3D12StateObject *parent;
   ID3D12StateObject *child;
   ID3D12StateObjectProperties *child_props;
   unsigned char ident[D12P_RTP_ADD_IDENTS][D12P_RTP_IDENT];
} D12P_RTP_ADD;

/* 放掉两个状态对象与子对象的属性入口 */
static void
d12p_rtp_add_destroy(D12P_RTP_ADD *add)
{
   if (add->child_props != NULL)
      add->child_props->lpVtbl->Release(add->child_props);
   if (add->child != NULL)
      add->child->lpVtbl->Release(add->child);
   if (add->parent != NULL)
      add->parent->lpVtbl->Release(add->parent);
   memset(add, 0, sizeof(*add));
}

/* 调 ID3D12Device7::AddToStateObject：addition 是一份完整的建立描述（不引用父对象的内容），
 * parent 是父对象的驱动句柄。运行时不支持 ID3D12Device7 或建立失败时回失败、*so 为空 */
static HRESULT
d12p_rtp_add_to_state_object(ID3D12Device *dev, const D3D12_STATE_OBJECT_DESC *addition, ID3D12StateObject *parent,
                             ID3D12StateObject **so, const char **stage)
{
   ID3D12Device7 *dev7 = NULL;
   HRESULT hr;

   *so = NULL;
   *stage = "device7";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device7, (void **)&dev7);
   if (FAILED(hr) || dev7 == NULL)
      return SUCCEEDED(hr) ? E_NOINTERFACE : hr;
   *stage = "add";
   hr = dev7->lpVtbl->AddToStateObject(dev7, addition, parent, &IID_ID3D12StateObject, (void **)so);
   dev7->lpVtbl->Release(dev7);
   if (FAILED(hr) && *so != NULL) {
      (*so)->lpVtbl->Release(*so);
      *so = NULL;
   }
   return FAILED(hr) ? hr : S_OK;
}

/* 父对象、追加部分与追回到子对象的集合各自的导出与命中组。父对象只导出光线生成、两个未命中、
 * HG0 的最近命中与可调用；追加部分只导出 HG1、HG2 的四个着色器：子对象的导出是这两份之和，
 * 两份之间没有同名的导出 */
static const WCHAR *d12p_rtp_parent_exports[5] = { L"rtp_raygen", L"rtp_miss0", L"rtp_miss1",
                                                   L"rtp_hg0_chit", L"rtp_call" };
static const WCHAR *d12p_rtp_parent_tag[2] = { L"HG0", L"rtp_hg0_chit" };
static const WCHAR *d12p_rtp_growth_exports[4] = { L"rtp_hg1_ahit", L"rtp_hg1_chit", L"rtp_hg2_isec",
                                                   L"rtp_hg2_chit" };
static const WCHAR *d12p_rtp_growth_tag[4] = { L"HG1", L"rtp_hg1_chit", L"HG2", L"rtp_hg2_chit" };
static const WCHAR *d12p_rtp_grand_exports[1] = { L"rtp_hg0_flat_chit" };
static const WCHAR *d12p_rtp_grand_tag[2] = { L"HGF", L"rtp_hg0_flat_chit" };

/* 父对象 P：带 ALLOW_STATE_OBJECT_ADDITIONS 的光追管线，命中组只有 HG0，b1 局部根签名关联它 */
static void
d12p_rtp_parent_desc(D12P_RTP_SO_DESC *d, D12P_RTP_CTX *c, D3D12_HIT_GROUP_DESC *hg)
{
   memset(d, 0, sizeof(*d));
   memset(hg, 0, sizeof(*hg));
   hg->HitGroupExport = L"HG0";
   hg->Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
   hg->ClosestHitShaderImport = L"rtp_hg0_chit";
   d->lib = "rtp_lib";
   d->exports = d12p_rtp_parent_exports;
   d->export_count = 5u;
   d->hg = hg;
   d->hg_count = 1u;
   d->tag_exports = d12p_rtp_parent_tag;
   d->tag_export_count = 2u;
   d->global_rs = c->rs;
   d->local_rs = c->local_rs;
   d->depth = D12P_RTP_DEPTH;
   d->allow_additions = 1;
   d->type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
}

/* 追加部分：带 ALLOW_STATE_OBJECT_ADDITIONS 的光追管线，命中组 HG1（三角形）与 HG2（程序化） */
static void
d12p_rtp_growth_desc(D12P_RTP_SO_DESC *d, D12P_RTP_CTX *c, D3D12_HIT_GROUP_DESC *hg)
{
   memset(d, 0, sizeof(*d));
   memset(hg, 0, sizeof(hg[0]) * 2u);
   hg[0].HitGroupExport = L"HG1";
   hg[0].Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
   hg[0].AnyHitShaderImport = L"rtp_hg1_ahit";
   hg[0].ClosestHitShaderImport = L"rtp_hg1_chit";
   hg[1].HitGroupExport = L"HG2";
   hg[1].Type = D3D12_HIT_GROUP_TYPE_PROCEDURAL_PRIMITIVE;
   hg[1].IntersectionShaderImport = L"rtp_hg2_isec";
   hg[1].ClosestHitShaderImport = L"rtp_hg2_chit";
   d->lib = "rtp_lib";
   d->exports = d12p_rtp_growth_exports;
   d->export_count = 4u;
   d->hg = hg;
   d->hg_count = 2u;
   d->tag_exports = d12p_rtp_growth_tag;
   d->tag_export_count = 4u;
   d->global_rs = c->rs;
   d->local_rs = c->local_rs;
   d->depth = D12P_RTP_DEPTH;
   d->allow_additions = 1;
   d->type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
}

/* 追回到子对象的那一个集合 Q：带 ALLOW_STATE_OBJECT_ADDITIONS，只导出单体变体的最近命中，
 * 命中组 HGF（三角形）用它。集合必须自足（规范对集合的要求）：这个着色器不调用别的函数 */
static void
d12p_rtp_grand_desc(D12P_RTP_SO_DESC *d, D12P_RTP_CTX *c, D3D12_HIT_GROUP_DESC *hg)
{
   memset(d, 0, sizeof(*d));
   memset(hg, 0, sizeof(*hg));
   hg->HitGroupExport = L"HGF";
   hg->Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
   hg->ClosestHitShaderImport = L"rtp_hg0_flat_chit";
   d->lib = "rtp_lib";
   d->exports = d12p_rtp_grand_exports;
   d->export_count = 1u;
   d->hg = hg;
   d->hg_count = 1u;
   d->tag_exports = d12p_rtp_grand_tag;
   d->tag_export_count = 2u;
   d->global_rs = c->rs;
   d->local_rs = c->local_rs;
   d->depth = D12P_RTP_DEPTH;
   d->allow_additions = 1;
   d->type = D3D12_STATE_OBJECT_TYPE_COLLECTION;
}

/* 一组标识两两不同且都不全为 0：同一对只报一次 */
static int
d12p_rtp_idents_distinct(const unsigned char ident[][D12P_RTP_IDENT], unsigned n, char *why, size_t whysz)
{
   unsigned i, j;

   for (i = 0; i < n; i++) {
      if (d12p_rtp_ident_zero(ident[i])) {
         (void)snprintf(why, whysz, "zero_identifier name=%s", d12p_rtp_add_labels[i]);
         return 0;
      }
      for (j = i + 1u; j < n; j++) {
         if (memcmp(ident[i], ident[j], D12P_RTP_IDENT) == 0) {
            (void)snprintf(why, whysz, "same_identifier names=%s,%s", d12p_rtp_add_labels[i],
                           d12p_rtp_add_labels[j]);
            return 0;
         }
      }
   }
   return 1;
}

/* rtp_add：父对象 P 设过管线栈大小之后追加 HG1、HG2 得子对象 C。判 AddToStateObject 回 S_OK、
 * C 对 P 的五个名字回的 32 字节与 P 的逐字节相同、HG1 与 HG2 的标识非空且与这五个两两不同、
 * P 对 HG1 回空、C 的当前管线栈大小等于 P 设的 4096（WARP 对追加出来的对象回 0，软件适配器
 * 上这一项不判），随后经 C 派发一遍 A。P 与 C 留给
 * rtp_add_orphan */
static void
d12p_rtp_add(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_ADD *add)
{
   static const D12P_RTP_PASS pass = { "rtp_add", "A_none", 0x000u, 0xffu, 100.0f, 544981399u, 1,
                                       d12p_rtp_groups_A, 7u, 0u, 0 };
   D12P_RTP_SO_STORE store;
   D12P_RTP_SO_DESC d;
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   D3D12_HIT_GROUP_DESC hg[2];
   D3D12_STATE_OBJECT_DESC desc;
   ID3D12StateObjectProperties *parent_props = NULL;
   unsigned char from_parent[5][D12P_RTP_IDENT];
   char why[192] = "";
   unsigned checksum = 0u;
   const char *stage = "container";
   const int software = g_ad[idx - 1u].software;
   UINT64 stack = 0ull, parent_stack = 0ull;
   const char *stack_check = "";
   HRESULT hr, add_hr = E_FAIL;
   unsigned i;
   int ok = 1;

   memset(add, 0, sizeof(*add));

   d12p_rtp_wd_mark(idx, "rtp_add", "parent");
   d12p_rtp_parent_desc(&d, c, hg);
   hr = d12p_rtp_so_build(dev, &d, &add->parent, &stage);
   if (FAILED(hr) || add->parent == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_add step=parent %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      return;
   }
   hr = add->parent->lpVtbl->QueryInterface(add->parent, &IID_ID3D12StateObjectProperties, (void **)&parent_props);
   if (FAILED(hr) || parent_props == NULL) {
      (void)snprintf(why, sizeof(why), "stage=parent_properties hr=0x%08lx",
                     (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_add %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }

   /* 父对象的五个标识与它当前的管线栈大小。P 里没有 HG1：标识只对状态对象自己的导出有效 */
   for (i = 0; i < 5u; i++) {
      if (!d12p_rtp_ident_fetch(parent_props, d12p_rtp_add_names[i], d12p_rtp_add_labels[i], from_parent[i], why,
                                sizeof(why))) {
         ok = 0;
         break;
      }
   }
   if (ok && parent_props->lpVtbl->GetShaderIdentifier(parent_props, L"HG1") != NULL) {
      (void)snprintf(why, sizeof(why), "parent_has_identifier name=HG1");
      ok = 0;
   }
   parent_props->lpVtbl->SetPipelineStackSize(parent_props, 4096ull);
   parent_stack = parent_props->lpVtbl->GetPipelineStackSize(parent_props);
   /* 父对象的属性入口读到这里就够了，下面每条路径都不再需要它：先放掉，后面的提前 return 不会漏 */
   parent_props->lpVtbl->Release(parent_props);
   parent_props = NULL;
   if (!ok) {
      printf("%s a%u test=rtp_add %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }

   /* 追加部分：一份完整的建立描述，带 ALLOW_STATE_OBJECT_ADDITIONS */
   d12p_rtp_wd_mark(idx, "rtp_add", "addition");
   d12p_rtp_growth_desc(&d, c, hg);
   if (!d12p_rtp_so_fill(&d, &store)) {
      (void)snprintf(why, sizeof(why), "stage=addition_container");
      printf("%s a%u test=rtp_add %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }
   memset(&desc, 0, sizeof(desc));
   desc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   desc.NumSubobjects = store.count;
   desc.pSubobjects = store.sub;
   hr = d12p_rtp_add_to_state_object(dev, &desc, add->parent, &add->child, &stage);
   add_hr = hr;
   if (FAILED(hr) || add->child == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_add step=add_to_state_object %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }
   hr = add->child->lpVtbl->QueryInterface(add->child, &IID_ID3D12StateObjectProperties, (void **)&add->child_props);
   if (FAILED(hr) || add->child_props == NULL) {
      (void)snprintf(why, sizeof(why), "stage=child_properties hr=0x%08lx",
                     (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      printf("%s a%u test=rtp_add %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }

   /* 子对象对父对象的五个名字回的标识与父对象的逐字节相同；HG1 与 HG2 是新加的 */
   for (i = 0; i < D12P_RTP_ADD_IDENTS; i++) {
      if (!d12p_rtp_ident_fetch(add->child_props, d12p_rtp_add_names[i], d12p_rtp_add_labels[i], add->ident[i], why,
                                sizeof(why))) {
         ok = 0;
         break;
      }
      if (i < 5u && memcmp(add->ident[i], from_parent[i], D12P_RTP_IDENT) != 0) {
         (void)snprintf(why, sizeof(why), "inherited_identifier_changed name=%s", d12p_rtp_add_labels[i]);
         ok = 0;
         break;
      }
   }
   if (ok && !d12p_rtp_idents_distinct(add->ident, D12P_RTP_ADD_IDENTS, why, sizeof(why)))
      ok = 0;

   /* 子对象的当前管线栈大小从父对象此刻的值开始（Raytracing.md 3782 行）。WARP 实测父对象
    * 设 4096 之后读回 4096、追加出来的子对象创建之后立即读回 0，因此只有软件适配器（WARP）上
    * 不判这一项，明细行写 stack_check=warp-skip；其余适配器上一律要求等于 4096 */
   stack = add->child_props->lpVtbl->GetPipelineStackSize(add->child_props);
   stack_check = software ? "warp-skip" : "4096";
   if (ok && !software && stack != 4096ull) {
      (void)snprintf(why, sizeof(why), "child_pipeline_stack got=%llu want=4096",
                     (unsigned long long)stack);
      ok = 0;
   }
   printf("%s a%u test=rtp_add hr=0x%08lx idents=%u inherited=5 parent_stack=%llu child_stack=%llu "
          "stack_check=%s\n",
          D12P_RTP_TAG, idx, (unsigned long)add_hr, (unsigned)D12P_RTP_ADD_IDENTS,
          (unsigned long long)parent_stack, (unsigned long long)stack, stack_check);

   /* 经子对象派发一遍 A：七个标识都取自子对象 */
   if (ok) {
      d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
      d12p_rtp_wd_mark(idx, "rtp_add", "pipe");
      if (!d12p_rtp_pipe_open(dev, add->child, &spec, &pipe, why, sizeof(why))) {
         printf("%s a%u test=rtp_add step=pipe %s\n", D12P_RTP_TAG, idx, why);
         ok = 0;
      } else {
         ok = d12p_rtp_launch_a(idx, dev, c, &pipe, &pass, "rtp_add", &checksum, why, sizeof(why));
         /* 这一项的判定行在本函数末尾统一打一次：这里只打明细 */
         printf("%s a%u test=rtp_add pass=A_none checksum=%u want=%u groups=%u\n", D12P_RTP_TAG, idx,
                checksum, pass.checksum, pass.group_count);
         d12p_rtp_pipe_close(&pipe);
      }
   }
   if (!ok && why[0] == 0)
      (void)snprintf(why, sizeof(why), "checksum got=%u want=%u", checksum, pass.checksum);
   d12p_test("rtp_add", ok, why);
}

/* rtp_add_orphan：先销毁父对象（此前的命令都已执行完，没有别的引用），再经子对象派发一遍 A；
 * 然后把一个集合追加到子对象得孙对象 D，判七个旧名字的标识不变、HGF 的标识非空，并经 D 派发
 * 一遍 A。结束时释放全部对象 */
static void
d12p_rtp_add_orphan(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_ADD *add)
{
   static const D12P_RTP_PASS pass = { "rtp_add_orphan", "A_none", 0x000u, 0xffu, 100.0f, 544981399u, 1,
                                       d12p_rtp_groups_A, 7u, 0u, 0 };
   D12P_RTP_SO_DESC d;
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   D3D12_HIT_GROUP_DESC hg;
   D3D12_STATE_OBJECT_DESC desc;
   D3D12_STATE_SUBOBJECT sub[2];
   D3D12_EXISTING_COLLECTION_DESC existing;
   D3D12_STATE_OBJECT_CONFIG so_cfg;
   ID3D12StateObject *collection = NULL, *grand = NULL;
   ID3D12StateObjectProperties *grand_props = NULL;
   const void *hgf = NULL;
   char why[192] = "";
   unsigned checksum = 0u;
   const char *stage = "container";
   HRESULT hr;
   unsigned i;
   int ok = 1;

   if (add->child == NULL || add->child_props == NULL) {
      printf("%s a%u test=rtp_add_orphan step=rtp_add\n", D12P_RTP_TAG, idx);
      d12p_test("rtp_add_orphan", 0, "step=rtp_add");
      d12p_rtp_add_destroy(add);
      return;
   }

   /* 父对象先销毁：子对象的标识与派发此后都不依赖它 */
   d12p_rtp_wd_mark(idx, "rtp_add_orphan", "release_parent");
   add->parent->lpVtbl->Release(add->parent);
   add->parent = NULL;

   d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
   d12p_rtp_wd_mark(idx, "rtp_add_orphan", "pipe_child");
   if (!d12p_rtp_pipe_open(dev, add->child, &spec, &pipe, why, sizeof(why))) {
      printf("%s a%u test=rtp_add_orphan step=pipe_child %s\n", D12P_RTP_TAG, idx, why);
      d12p_test("rtp_add_orphan", 0, why);
      d12p_rtp_add_destroy(add);
      return;
   }
   ok = d12p_rtp_launch_a(idx, dev, c, &pipe, &pass, "rtp_add_orphan", &checksum, why, sizeof(why));
   printf("%s a%u test=rtp_add_orphan step=after_parent checksum=%u want=%u\n", D12P_RTP_TAG, idx, checksum,
          pass.checksum);
   d12p_rtp_pipe_close(&pipe);

   /* 集合 Q 与追加部分 {EXISTING_COLLECTION(Q), STATE_OBJECT_CONFIG(0x4)} */
   d12p_rtp_wd_mark(idx, "rtp_add_orphan", "collection");
   d12p_rtp_grand_desc(&d, c, &hg);
   hr = d12p_rtp_so_build(dev, &d, &collection, &stage);
   if (FAILED(hr) || collection == NULL) {
      if (ok)
         (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      ok = 0;
      goto done;
   }
   d12p_rtp_wd_mark(idx, "rtp_add_orphan", "grand");
   memset(&existing, 0, sizeof(existing));
   existing.pExistingCollection = collection;
   memset(&so_cfg, 0, sizeof(so_cfg));
   so_cfg.Flags = D3D12_STATE_OBJECT_FLAG_ALLOW_STATE_OBJECT_ADDITIONS;
   memset(sub, 0, sizeof(sub));
   sub[0].Type = D3D12_STATE_SUBOBJECT_TYPE_EXISTING_COLLECTION;
   sub[0].pDesc = &existing;
   sub[1].Type = D3D12_STATE_SUBOBJECT_TYPE_STATE_OBJECT_CONFIG;
   sub[1].pDesc = &so_cfg;
   memset(&desc, 0, sizeof(desc));
   desc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   desc.NumSubobjects = 2u;
   desc.pSubobjects = sub;
   hr = d12p_rtp_add_to_state_object(dev, &desc, add->child, &grand, &stage);
   if (FAILED(hr) || grand == NULL) {
      if (ok)
         (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      ok = 0;
      goto done;
   }
   hr = grand->lpVtbl->QueryInterface(grand, &IID_ID3D12StateObjectProperties, (void **)&grand_props);
   if (FAILED(hr) || grand_props == NULL) {
      if (ok)
         (void)snprintf(why, sizeof(why), "stage=grand_properties hr=0x%08lx",
                        (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      ok = 0;
      goto done;
   }

   /* 七个旧名字的标识与子对象上的逐字节相同，HGF 是新加的 */
   for (i = 0; ok && i < D12P_RTP_ADD_IDENTS; i++) {
      const void *id = grand_props->lpVtbl->GetShaderIdentifier(grand_props, d12p_rtp_add_names[i]);

      if (id == NULL) {
         (void)snprintf(why, sizeof(why), "no_identifier name=%s", d12p_rtp_add_labels[i]);
         ok = 0;
      } else if (memcmp(id, add->ident[i], D12P_RTP_IDENT) != 0) {
         (void)snprintf(why, sizeof(why), "inherited_identifier_changed name=%s", d12p_rtp_add_labels[i]);
         ok = 0;
      }
   }
   hgf = grand_props->lpVtbl->GetShaderIdentifier(grand_props, L"HGF");
   if (ok && hgf == NULL) {
      (void)snprintf(why, sizeof(why), "no_identifier name=HGF");
      ok = 0;
   }
   printf("%s a%u test=rtp_add_orphan grand_idents=%u hgf=%s\n", D12P_RTP_TAG, idx,
          (unsigned)D12P_RTP_ADD_IDENTS, (hgf != NULL) ? "yes" : "no");

   if (ok) {
      char pipe_why[192] = "";

      d12p_rtp_wd_mark(idx, "rtp_add_orphan", "pipe_grand");
      if (!d12p_rtp_pipe_open(dev, grand, &spec, &pipe, pipe_why, sizeof(pipe_why))) {
         printf("%s a%u test=rtp_add_orphan step=pipe_grand %s\n", D12P_RTP_TAG, idx, pipe_why);
         (void)snprintf(why, sizeof(why), "%s", pipe_why);
         ok = 0;
      } else {
         ok = d12p_rtp_launch_a(idx, dev, c, &pipe, &pass, "rtp_add_orphan", &checksum, why, sizeof(why));
         printf("%s a%u test=rtp_add_orphan step=grand checksum=%u want=%u\n", D12P_RTP_TAG, idx, checksum,
                pass.checksum);
         d12p_rtp_pipe_close(&pipe);
      }
   }

done:
   if (!ok && why[0] == 0)
      (void)snprintf(why, sizeof(why), "checksum got=%u want=%u", checksum, pass.checksum);
   d12p_test("rtp_add_orphan", ok, why);
   if (grand_props != NULL)
      grand_props->lpVtbl->Release(grand_props);
   if (grand != NULL)
      grand->lpVtbl->Release(grand);
   if (collection != NULL)
      collection->lpVtbl->Release(collection);
   d12p_rtp_add_destroy(add);
}

/* ---- 层级 1.1 的 ExecuteIndirect 五项 --------------------------------------- */

/* 一条 DISPATCH_RAYS 命令的字节数：D3D12_DISPATCH_RAYS_DESC 的大小，各字段的偏移见
 * D3D12_DISPATCH_RAYS_DESC 的结构布局。改根参数的签名在命令本体之前另有 8 字节的两项
 * 根常量（实例掩码与光线标志），命令本体因此起于偏移 8 */
#define D12P_RTP_EI_CMD_BYTES 104u
#define D12P_RTP_EI_CONST_BYTES 8u
#define D12P_RTP_EI_STRIDE_CONST (D12P_RTP_EI_CONST_BYTES + D12P_RTP_EI_CMD_BYTES)

/* 经一次 ExecuteIndirect 派发一遍。派发的三维与各表地址在参数缓冲里；直接列表设的根常量给
 * tmax（签名改根参数时，每条命令里的两项只覆盖掩码与光线标志这两个双字）。记录缓冲每次派发
 * 之前填 0xdeadbeef */
static int
d12p_rtp_ei_launch(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c, D12P_RTP_PIPE *pipe, const D12P_RTP_EI *ei,
                   const char *test, unsigned *rec, char *why, size_t whysz)
{
   D12P_RTP_LAUNCH l;

   memset(&l, 0, sizeof(l));
   l.tlas = c->scene.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(c->scene.as[D12P_RTAS_TLAS]);
   l.tmax = 100.0f;
   l.mask = 0xffu;
   l.flags = 0u;
   l.prefill = 1;
   l.ei = ei;

   d12p_rtp_wd_mark(idx, test, "launch");
   if (!d12p_rtp_launch(dev, c, pipe, &l, rec, why, whysz)) {
      printf("%s a%u test=%s step=launch %s\n", D12P_RTP_TAG, idx, test, why);
      return 0;
   }
   return 1;
}

/* 五项一起判失败：共用的状态对象、表或命令签名建不成时，五项各打一行明细与一行 TEST，
 * 原因只写这一份 why */
static void
d12p_rtp_ei_fail(unsigned idx, const char *const *names, unsigned n, const char *why)
{
   unsigned i;

   for (i = 0; i < n; i++) {
      printf("%s a%u test=%s step=setup %s\n", D12P_RTP_TAG, idx, names[i], why);
      d12p_test(names[i], 0, why);
   }
}

/* rtp_ei_A、rtp_ei_partial、rtp_ei_zero、rtp_ei_count、rtp_ei_state：DISPATCH_RAYS 的五种
 * 间接派发。签名两份：只含 DISPATCH_RAYS 的一份（步长 104、不带根签名）与根常量加
 * DISPATCH_RAYS 的一份（步长 112、带全局根签名）。参数缓冲与计数缓冲建在默认堆、经上传堆
 * 拷进去、转到 INDIRECT_ARGUMENT；记录缓冲每次派发前填 0xdeadbeef。取值按前面两条命令的参数与场景表算出
 */
static void
d12p_rtp_ei(unsigned idx, ID3D12Device *dev, D12P_RTP_CTX *c)
{
   static const char *const names[5] = { "rtp_ei_A", "rtp_ei_partial", "rtp_ei_zero", "rtp_ei_count",
                                         "rtp_ei_state" };
   static const D12P_RTP_PASS full = { "rtp_ei_A", "ei_A_16x16", 0x000u, 0xffu, 100.0f, 544981399u, 0,
                                       d12p_rtp_groups_A, 7u, 0u, 0 };
   static const D12P_RTP_PASS state = { "rtp_ei_state", "ei_state_2cmds", 0x000u, 0xffu, 100.0f, 85016364u, 0,
                                        d12p_rtp_groups_ei_state, 4u, 0u, 0 };
   static const unsigned counts[4] = { 0u, 1u, 2u, 5u };
   static const unsigned count_checksum[4] = { 1549795840u, 3472122760u, 544981399u, 544981399u };
   /* rtp_ei_state 两条命令各自的光线标志：0 与 SKIP_CLOSEST_HIT_SHADER */
   static const unsigned state_flags[2] = { 0x000u, 0x008u };
   static unsigned rec[D12P_RTP_RAYS * D12P_RTP_REC];
   static unsigned char args_plain[2u * D12P_RTP_EI_CMD_BYTES];
   static unsigned char args_const[2u * D12P_RTP_EI_STRIDE_CONST];
   D12P_RTP_TABLE_SPEC spec;
   D12P_RTP_PIPE pipe;
   ID3D12StateObject *so = NULL;
   ID3D12CommandSignature *sig = NULL, *sig_const = NULL;
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   D3D12_DISPATCH_RAYS_DESC d[2];
   D12P_RTP_EI ei;
   const char *stage = "container";
   char why[192] = "";
   unsigned got[4] = { 0u, 0u, 0u, 0u };
   unsigned checksum = 0u, untouched = 0u, first = 0u;
   HRESULT hr;
   unsigned i;
   int ok;

   /* 命令本体的大小按头文件核对：期望值文件与两份签名的步长都按 104 字节写。头文件的大小
    * 不同时五项都不成立，运行时也无法按 104 字节的步长解释参数缓冲 */
   if (sizeof(D3D12_DISPATCH_RAYS_DESC) != D12P_RTP_EI_CMD_BYTES) {
      (void)snprintf(why, sizeof(why), "step=command_bytes got=%u want=%u",
                     (unsigned)sizeof(D3D12_DISPATCH_RAYS_DESC), D12P_RTP_EI_CMD_BYTES);
      d12p_rtp_ei_fail(idx, names, 5u, why);
      return;
   }

   d12p_rtp_wd_mark(idx, "rtp_ei_A", "state_object");
   hr = d12p_rtp_pipeline_so_create(idx, dev, c, 0, "rtp_ei_A", 1, &so, &stage);
   if (FAILED(hr) || so == NULL) {
      (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      d12p_rtp_ei_fail(idx, names, 5u, why);
      return;
   }
   d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
   d12p_rtp_wd_mark(idx, "rtp_ei_A", "pipe");
   if (!d12p_rtp_pipe_open(dev, so, &spec, &pipe, why, sizeof(why))) {
      d12p_rtp_ei_fail(idx, names, 5u, why);
      so->lpVtbl->Release(so);
      return;
   }

   d12p_rtp_wd_mark(idx, "rtp_ei_A", "signature");
   d12p_istat_item(&items[0], D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_RAYS);
   hr = d12p_istat_signature(dev, items, 1u, D12P_RTP_EI_CMD_BYTES, NULL, &sig);
   if (SUCCEEDED(hr) && sig != NULL) {
      d12p_istat_item_const(&items[0], 0u, 1u, 2u);
      d12p_istat_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_RAYS);
      hr = d12p_istat_signature(dev, items, 2u, D12P_RTP_EI_STRIDE_CONST, c->rs, &sig_const);
   }
   if (FAILED(hr) || sig == NULL || sig_const == NULL) {
      (void)snprintf(why, sizeof(why), "step=signature stride=%u,%u hr=0x%08lx", D12P_RTP_EI_CMD_BYTES,
                     D12P_RTP_EI_STRIDE_CONST, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      d12p_rtp_ei_fail(idx, names, 5u, why);
      if (sig_const != NULL)
         sig_const->lpVtbl->Release(sig_const);
      if (sig != NULL)
         sig->lpVtbl->Release(sig);
      d12p_rtp_pipe_close(&pipe);
      so->lpVtbl->Release(so);
      return;
   }

   /* rtp_ei_A：一条 16×16×1，判据同 A 遍 */
   why[0] = '\0';
   memset(&ei, 0, sizeof(ei));
   ei.sig = sig;
   ei.args = args_plain;
   ei.args_bytes = D12P_RTP_EI_CMD_BYTES;
   ei.max_commands = 1u;
   d12p_rtp_rays_desc(&pipe.tbl, D12P_RTP_GRID, D12P_RTP_GRID, &d[0]);
   memcpy(args_plain, &d[0], D12P_RTP_EI_CMD_BYTES);
   ok = d12p_rtp_ei_launch(idx, dev, c, &pipe, &ei, "rtp_ei_A", rec, why, sizeof(why));
   if (ok)
      ok = d12p_rtp_judge(&full, rec, &checksum, why, sizeof(why));
   printf("%s a%u test=rtp_ei_A pass=%s stride=%u cmd_bytes=%u commands=1 dispatch=%u,%u,1 checksum=%u "
          "want=%u groups=%u\n",
          D12P_RTP_TAG, idx, full.name, D12P_RTP_EI_CMD_BYTES, (unsigned)sizeof(D3D12_DISPATCH_RAYS_DESC),
          d[0].Width, d[0].Height, checksum, full.checksum, full.group_count);
   d12p_test("rtp_ei_A", ok, why);

   /* rtp_ei_partial：一条 13×7×1，165 条保持预填值（首条 13 号） */
   why[0] = '\0';
   memset(&ei, 0, sizeof(ei));
   ei.sig = sig;
   ei.args = args_plain;
   ei.args_bytes = D12P_RTP_EI_CMD_BYTES;
   ei.max_commands = 1u;
   d12p_rtp_rays_desc(&pipe.tbl, 13u, 7u, &d[0]);
   memcpy(args_plain, &d[0], D12P_RTP_EI_CMD_BYTES);
   ok = d12p_rtp_ei_launch(idx, dev, c, &pipe, &ei, "rtp_ei_partial", rec, why, sizeof(why));
   if (ok) {
      checksum = d12p_rtp_checksum(rec);
      d12p_rtp_prefilled(rec, &untouched, &first);
      if (checksum != 3472122760u) {
         (void)snprintf(why, sizeof(why), "checksum got=%u want=3472122760", checksum);
         ok = 0;
      } else if (untouched != 165u) {
         (void)snprintf(why, sizeof(why), "untouched got=%u want=165", untouched);
         ok = 0;
      } else if (first != 13u) {
         (void)snprintf(why, sizeof(why), "untouched_first got=%u want=13", first);
         ok = 0;
      }
   }
   printf("%s a%u test=rtp_ei_partial pass=ei_partial_13x7 stride=%u commands=1 dispatch=%u,%u,1 checksum=%u "
          "want=3472122760 untouched=%u first=%u\n",
          D12P_RTP_TAG, idx, D12P_RTP_EI_CMD_BYTES, d[0].Width, d[0].Height, checksum, untouched, first);
   d12p_test("rtp_ei_partial", ok, why);

   /* rtp_ei_zero：一条 0×16×1，一条光线都不派发，整份记录保持预填值 */
   why[0] = '\0';
   memset(&ei, 0, sizeof(ei));
   ei.sig = sig;
   ei.args = args_plain;
   ei.args_bytes = D12P_RTP_EI_CMD_BYTES;
   ei.max_commands = 1u;
   d12p_rtp_rays_desc(&pipe.tbl, 0u, D12P_RTP_GRID, &d[0]);
   memcpy(args_plain, &d[0], D12P_RTP_EI_CMD_BYTES);
   ok = d12p_rtp_ei_launch(idx, dev, c, &pipe, &ei, "rtp_ei_zero", rec, why, sizeof(why));
   if (ok) {
      checksum = d12p_rtp_checksum(rec);
      d12p_rtp_prefilled(rec, &untouched, &first);
      if (checksum != 1549795840u) {
         (void)snprintf(why, sizeof(why), "checksum got=%u want=1549795840", checksum);
         ok = 0;
      } else if (untouched != D12P_RTP_RAYS) {
         (void)snprintf(why, sizeof(why), "untouched got=%u want=%u", untouched, D12P_RTP_RAYS);
         ok = 0;
      } else if (first != 0u) {
         (void)snprintf(why, sizeof(why), "untouched_first got=%u want=0", first);
         ok = 0;
      }
   }
   printf("%s a%u test=rtp_ei_zero pass=ei_zero_0x16 stride=%u commands=1 dispatch=%u,%u,1 checksum=%u "
          "want=1549795840 untouched=%u first=%u\n",
          D12P_RTP_TAG, idx, D12P_RTP_EI_CMD_BYTES, d[0].Width, d[0].Height, checksum, untouched, first);
   d12p_test("rtp_ei_zero", ok, why);

   /* rtp_ei_count：两条命令（13×7×1 与 16×16×1），计数缓冲取 0、1、2、5 各派发一遍：执行
    * min(计数, 2) 条，四次都对才 PASS */
   why[0] = '\0';
   memset(&ei, 0, sizeof(ei));
   ei.sig = sig;
   ei.args = args_plain;
   ei.args_bytes = 2u * D12P_RTP_EI_CMD_BYTES;
   ei.max_commands = 2u;
   ei.counted = 1;
   d12p_rtp_rays_desc(&pipe.tbl, 13u, 7u, &d[0]);
   d12p_rtp_rays_desc(&pipe.tbl, D12P_RTP_GRID, D12P_RTP_GRID, &d[1]);
   memcpy(args_plain, &d[0], D12P_RTP_EI_CMD_BYTES);
   memcpy(args_plain + D12P_RTP_EI_CMD_BYTES, &d[1], D12P_RTP_EI_CMD_BYTES);
   ok = 1;
   for (i = 0; i < 4u; i++) {
      ei.count_value = counts[i];
      checksum = 0u;
      if (!d12p_rtp_ei_launch(idx, dev, c, &pipe, &ei, "rtp_ei_count", rec, why, sizeof(why))) {
         /* 失败的那一步与取值已由 d12p_rtp_ei_launch 打出，四项都判不过 */
         ok = 0;
         break;
      }
      got[i] = d12p_rtp_checksum(rec);
      if (got[i] != count_checksum[i]) {
         (void)snprintf(why, sizeof(why), "count=%u checksum got=%u want=%u", counts[i], got[i], count_checksum[i]);
         ok = 0;
         break;
      }
   }
   printf("%s a%u test=rtp_ei_count pass=ei_count stride=%u commands=2 counts=%u,%u,%u,%u checksum="
          "%u,%u,%u,%u want=%u,%u,%u,%u\n",
          D12P_RTP_TAG, idx, D12P_RTP_EI_CMD_BYTES, counts[0], counts[1], counts[2], counts[3], got[0], got[1],
          got[2], got[3], count_checksum[0], count_checksum[1], count_checksum[2], count_checksum[3]);
   d12p_test("rtp_ei_count", ok, why);

   /* rtp_ei_state：两条命令各带两项根常量（实例掩码 0xff 与光线标志），签名带全局根签名，
    * tmax 由直接列表设成 100 */
   why[0] = '\0';
   memset(&ei, 0, sizeof(ei));
   ei.sig = sig_const;
   ei.args = args_const;
   ei.args_bytes = sizeof(args_const);
   ei.max_commands = 2u;
   d12p_rtp_rays_desc(&pipe.tbl, D12P_RTP_GRID, D12P_RTP_GRID, &d[0]);
   d12p_rtp_rays_desc(&pipe.tbl, 13u, 7u, &d[1]);
   for (i = 0; i < 2u; i++) {
      const unsigned words[2] = { 0xffu, state_flags[i] };

      memcpy(args_const + i * D12P_RTP_EI_STRIDE_CONST, words, sizeof(words));
      memcpy(args_const + i * D12P_RTP_EI_STRIDE_CONST + D12P_RTP_EI_CONST_BYTES, &d[i], D12P_RTP_EI_CMD_BYTES);
   }
   checksum = 0u;
   ok = d12p_rtp_ei_launch(idx, dev, c, &pipe, &ei, "rtp_ei_state", rec, why, sizeof(why));
   if (ok)
      ok = d12p_rtp_judge(&state, rec, &checksum, why, sizeof(why));
   printf("%s a%u test=rtp_ei_state pass=%s stride=%u const_bytes=%u commands=2 flags=0x%x,0x%x checksum=%u "
          "want=%u groups=%u\n",
          D12P_RTP_TAG, idx, state.name, D12P_RTP_EI_STRIDE_CONST, D12P_RTP_EI_CONST_BYTES, state_flags[0],
          state_flags[1], checksum, state.checksum, state.group_count);
   d12p_test("rtp_ei_state", ok, why);

   sig_const->lpVtbl->Release(sig_const);
   sig->lpVtbl->Release(sig);
   d12p_rtp_pipe_close(&pipe);
   so->lpVtbl->Release(so);
}

/* ---- 组的运行器 ------------------------------------------------------------ */

/* 全组的子测试名，按运行次序。前三项只用状态对象，其后的各项都派发 */
static const char *const d12p_rtp_subtests[] = {
   "rtp_caps",       "rtp_so",         "rtp_stack",     "rtp_A",        "rtp_B",         "rtp_C",
   "rtp_E",          "rtp_F",          "rtp_G",         "rtp_H",        "rtp_I",         "rtp_J",
   "rtp_flat_A",     "rtp_partial",    "rtp_stride",    "rtp_local",    "rtp_collection", "rtp_bundle",
   "rtp_gi_A",       "rtp_gi_mul0",    "rtp_cfg1_none", "rtp_cfg1_tri", "rtp_cfg1_proc",  "rtp_cfg1_both",
   "rtp_add",        "rtp_add_orphan", "rtp_ei_A",      "rtp_ei_partial", "rtp_ei_zero", "rtp_ei_count",
   "rtp_ei_state",
};
#define D12P_RTP_SUBTESTS ((unsigned)(sizeof(d12p_rtp_subtests) / sizeof(d12p_rtp_subtests[0])))
/* 第一个要派发的子测试在表里的下标 */
#define D12P_RTP_FIRST_LAUNCH 3u
/* 第一个层级 1.1 的子测试在表里的下标：它之前的各项都用一个完整状态对象派发，之后的各项各自
 * 建自己的状态对象，因此上面两处「前面的各项没跑成」的循环都停在这里 */
#define D12P_RTP_FIRST_RT11 18u

/* 第 i 个子测试名，供 main 核对 -only 的名字 */
static const char *
d12p_rtp_name_at(unsigned i)
{
   return d12p_rtp_subtests[i];
}

/* -only 时下标 [from, to) 的各项：选中的打 SKIP reason，没选中的打 SKIP not_selected */
static void
d12p_rtp_skip_range(unsigned idx, unsigned from, unsigned to, const char *reason)
{
   for (unsigned t = from; t < to; t++)
      d12p_test_skip(d12p_rtp_subtests[t], idx, d12p_only_want(d12p_rtp_subtests[t]) ? reason : "not_selected");
}

/* 下标 [from, to) 的各项因同一原因失败：选中的打明细行（step 为这一步）与 FAIL，没选中的打
 * SKIP not_selected，不让没要求运行的项判失败 */
static void
d12p_rtp_fail_range(unsigned idx, unsigned from, unsigned to, const char *step, const char *why)
{
   for (unsigned t = from; t < to; t++) {
      if (!d12p_only_want(d12p_rtp_subtests[t])) {
         d12p_test_skip(d12p_rtp_subtests[t], idx, "not_selected");
         continue;
      }
      printf("%s a%u test=%s step=%s %s\n", D12P_RTP_TAG, idx, d12p_rtp_subtests[t], step, why);
      d12p_test(d12p_rtp_subtests[t], 0, why);
   }
}

/* -only 时 rtp_so 与组的准备要不要运行：rtp_so 本身或它之后任一项被选中。rtp_stack 与派发的各项
 * 都在 rtp_so 建出的完整状态对象之后运行，选中其中任一项时 rtp_so 一并运行 */
static int
d12p_rtp_need_so(void)
{
   for (unsigned t = 1; t < D12P_RTP_FIRST_RT11; t++)
      if (d12p_only_want(d12p_rtp_subtests[t]))
         return 1;
   return 0;
}

/* -only 是否选中 name：没选中时打 SKIP not_selected 并回 0 */
static int
d12p_rtp_want(unsigned idx, const char *name)
{
   if (d12p_only_want(name))
      return 1;
   d12p_test_skip(name, idx, "not_selected");
   return 0;
}

/* 一个函数判的几项（names）任一项被选中时回 1，这个函数整个运行；都没选中时各打 SKIP
 * not_selected 并回 0 */
static int
d12p_rtp_want_any(unsigned idx, const char *const *names, unsigned n)
{
   if (d12p_only_any(names, n))
      return 1;
   d12p_only_skip(names, n, idx);
   return 0;
}

/* -only 时层级 1.1 的各项里有没有被选中的 */
static int
d12p_rtp_need_rt11(void)
{
   return d12p_only_any(d12p_rtp_subtests + D12P_RTP_FIRST_RT11, D12P_RTP_SUBTESTS - D12P_RTP_FIRST_RT11);
}

static void
d12p_rtp_ctx_destroy(D12P_RTP_CTX *c)
{
   for (unsigned i = 0; i < c->cache_count; i++)
      c->cache[i].so->lpVtbl->Release(c->cache[i].so);
   if (c->props != NULL)
      c->props->lpVtbl->Release(c->props);
   if (c->so != NULL)
      c->so->lpVtbl->Release(c->so);
   if (c->scene_ok)
      d12p_rtas_scene_destroy(&c->scene);
   if (c->local_raygen_rs != NULL)
      c->local_raygen_rs->lpVtbl->Release(c->local_raygen_rs);
   if (c->local_rs != NULL)
      c->local_rs->lpVtbl->Release(c->local_rs);
   if (c->rs11 != NULL)
      c->rs11->lpVtbl->Release(c->rs11);
   if (c->rs != NULL)
      c->rs->lpVtbl->Release(c->rs);
   memset(c, 0, sizeof(*c));
}

/* 运行 -rtp 组：每个目标适配器按 11_0 建一次设备，先运行并判定 rtp_caps，层级低于 1.0 时
 * 其余子测试整组 SKIP。三份根签名与场景每个适配器建一次；完整状态对象由 rtp_so 建，其后的
 * 派发各项用它。设备在某一项之后被移除时，其后各项照常运行并各自写出原因。 */
static int
d12p_rtp_run_group(PfnD3D12CreateDevice create12)
{
   D12P_RTP_WD wd;
   unsigned t;
   int ran = 0;

   if (!d12p_rtp_wd_start(&wd)) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_RTP_TAG);
      for (unsigned i = 0; i < g_nad; i++) {
         if (!g_warp && g_ad[i].software)
            continue;
         d12p_rtp_skip_range(i + 1u, 0u, D12P_RTP_SUBTESTS, "no_watchdog");
      }
      return 0;
   }

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_DEVCAPS caps;
      ID3D12Device *dev = NULL;
      D12P_RTP_CTX rtp;
      char lb[1024], ub[1024];
      char why[192] = "";
      char reason[40];
      unsigned long long us = 0ull;
      unsigned tier = 0u, max_sm = 0u, requested_sm = 0u;
      int caps_ok = 1, setup_ok = 1;
      const char *stage = "rs";
      HRESULT hr = E_FAIL;

      if (!g_warp && g_ad[i].software)
         continue;
      memset(&rtp, 0, sizeof(rtp));

      d12p_rtp_wd_mark(idx, "create", "device_11_0");
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      if (dev == NULL) {
         for (t = 0; t < D12P_RTP_SUBTESTS; t++) {
            if (d12p_only_want(d12p_rtp_subtests[t]))
               d12p_skip_line(d12p_rtp_subtests[t], idx, (unsigned long)hr);
            else
               d12p_test_skip(d12p_rtp_subtests[t], idx, "not_selected");
         }
         continue;
      }

      d12p_devcaps(dev, &caps);
      d12p_caps_line(idx, &caps);
      if (d12p_caps_core_only(&caps)) {
         d12p_rtp_skip_range(idx, 0u, D12P_RTP_SUBTESTS, "core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }

      d12p_rtp_wd_mark(idx, "rtp_caps", "check_feature_support");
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
         printf("%s a%u test=rtp_caps tier=%u max_sm=0x%x opt5_hr=0x%08lx sm_hr=0x%08lx removed=0x%08lx\n",
                D12P_RTP_TAG, idx, tier, max_sm, (unsigned long)opt5_hr, (unsigned long)sm_hr,
                (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
         if (!caps_ok)
            (void)snprintf(why, sizeof(why), "options5_hr=0x%08lx shader_model_hr=0x%08lx", (unsigned long)opt5_hr,
                           (unsigned long)sm_hr);
      }
      d12p_test("rtp_caps", caps_ok, why);
      if (!caps_ok) {
         d12p_rtp_skip_range(idx, 1u, D12P_RTP_SUBTESTS, "options5");
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (tier < (unsigned)D3D12_RAYTRACING_TIER_1_0) {
         (void)snprintf(reason, sizeof(reason), "raytracing_tier_%u", tier);
         d12p_rtp_skip_range(idx, 1u, D12P_RTP_SUBTESTS, reason);
         dev->lpVtbl->Release(dev);
         continue;
      }

      /* 三份根签名与层级 1.1 的第四份：状态对象的子对象引用它们，派发时也用同一份全局根签名 */
      d12p_rtp_wd_mark(idx, "setup", "root_signature");
      hr = d12p_rtp_rs_create(dev, (unsigned)(sizeof(D12P_RTP_PARAMS) / sizeof(unsigned)), "rs", &rtp.rs);
      if (FAILED(hr) || rtp.rs == NULL) {
         (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)(FAILED(hr) ? hr : E_FAIL));
         setup_ok = 0;
      }
      if (setup_ok) {
         stage = "local_rs";
         hr = d12p_rtp_local_rs_create(dev, &rtp.local_rs);
         if (FAILED(hr) || rtp.local_rs == NULL) {
            (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage,
                           (unsigned long)(FAILED(hr) ? hr : E_FAIL));
            setup_ok = 0;
         }
      }
      if (setup_ok) {
         stage = "local_raygen_rs";
         hr = d12p_rtp_local_raygen_rs_create(dev, &rtp.local_raygen_rs);
         if (FAILED(hr) || rtp.local_raygen_rs == NULL) {
            (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage,
                           (unsigned long)(FAILED(hr) ? hr : E_FAIL));
            setup_ok = 0;
         }
      }
      /* 层级 1.1 的全局根签名：0 号根常量四个双字。它是独立的一份，层级 1.0 上也建，建不出来
       * 只影响层级 1.1 的八项 */
      if (setup_ok) {
         stage = "rs11";
         hr = d12p_rtp_rs_create(dev, 4u, stage, &rtp.rs11);
         if (FAILED(hr) || rtp.rs11 == NULL) {
            (void)snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage,
                           (unsigned long)(FAILED(hr) ? hr : E_FAIL));
            setup_ok = 0;
         }
      }

      /* 场景（三份加速结构）建一次，派发的各项共用。实例的贡献值必须在构建顶层结构之前写 */
      if (setup_ok) {
         d12p_rtp_wd_mark(idx, "setup", "scene");
         if (!d12p_rtas_scene_create(dev, &rtp.scene, why, sizeof(why)))
            setup_ok = 0;
         else
            rtp.scene_ok = 1;
      }
      if (setup_ok) {
         if (!d12p_rtp_scene_instances(&rtp.scene, why, sizeof(why)))
            setup_ok = 0;
         else if (!d12p_rtas_scene_build(dev, &rtp.scene, why, sizeof(why)))
            setup_ok = 0;
      }
      if (!setup_ok) {
         d12p_rtp_fail_range(idx, 1u, D12P_RTP_SUBTESTS, "setup", why);
         d12p_rtp_ctx_destroy(&rtp);
         dev->lpVtbl->Release(dev);
         continue;
      }

      ran = 1;

      /* rtp_so 建完整状态对象并取标识，rtp_stack 接着用它的属性入口。-only 没有选中 rtp_so 及其后
       * 用它的任何一项时，这一段整段打 SKIP not_selected */
      if (!d12p_rtp_need_so()) {
         d12p_only_skip(d12p_rtp_subtests + 1u, D12P_RTP_FIRST_RT11 - 1u, idx);
         goto rt11;
      }
      d12p_rtp_so(idx, dev, &rtp);
      if (!d12p_rtp_want(idx, "rtp_stack")) {
         /* 没选中，已打 SKIP */
      } else if (rtp.props != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK) {
            printf("%s a%u test=rtp_stack device removed by rtp_so reason=0x%08lx\n", D12P_RTP_TAG, idx,
                   (unsigned long)removed);
            d12p_test_skip("rtp_stack", idx, "device_removed");
         } else {
            d12p_rtp_stack(idx, &rtp);
         }
      } else {
         d12p_test("rtp_stack", 0, "no_state_object_properties");
      }

      /* 派发的各项：完整状态对象的表由一个 pipe 持有，各变体自己建需要的对象 */
      if (!d12p_only_any(d12p_rtp_subtests + D12P_RTP_FIRST_LAUNCH, D12P_RTP_FIRST_RT11 - D12P_RTP_FIRST_LAUNCH)) {
         d12p_only_skip(d12p_rtp_subtests + D12P_RTP_FIRST_LAUNCH, D12P_RTP_FIRST_RT11 - D12P_RTP_FIRST_LAUNCH, idx);
      } else if (rtp.so != NULL && rtp.props != NULL) {
         D12P_RTP_TABLE_SPEC spec;
         D12P_RTP_PIPE pipe;
         char pipe_why[192] = "";

         d12p_rtp_spec_full(&spec, D12P_RTP_HG_STRIDE);
         d12p_rtp_wd_mark(idx, "rtp_A", "pipe");
         if (!d12p_rtp_pipe_open(dev, rtp.so, &spec, &pipe, pipe_why, sizeof(pipe_why))) {
            d12p_rtp_fail_range(idx, D12P_RTP_FIRST_LAUNCH, D12P_RTP_FIRST_RT11, "pipe", pipe_why);
         } else {
            d12p_rtp_pass_loop(idx, dev, &rtp, &pipe, tier);
            if (d12p_rtp_want(idx, "rtp_flat_A"))
               d12p_rtp_flat(idx, dev, &rtp);
            if (d12p_rtp_want(idx, "rtp_partial"))
               d12p_rtp_partial(idx, dev, &rtp, &pipe);
            if (d12p_rtp_want(idx, "rtp_stride"))
               d12p_rtp_stride(idx, dev, &rtp);
            if (d12p_rtp_want(idx, "rtp_local"))
               d12p_rtp_local(idx, dev, &rtp);
            if (d12p_rtp_want(idx, "rtp_collection"))
               d12p_rtp_collection(idx, dev, &rtp);
            if (d12p_rtp_want(idx, "rtp_bundle"))
               d12p_rtp_bundle(idx, dev, &rtp, &pipe);
            d12p_rtp_pipe_close(&pipe);
         }
      } else {
         d12p_rtp_fail_range(idx, D12P_RTP_FIRST_LAUNCH, D12P_RTP_FIRST_RT11, "state_object", "no_state_object");
      }

      /* 层级 1.1 的十三项：各自建自己的状态对象，不依赖上面那一份完整状态对象。层级低于 1.1
       * 时整组 SKIP：GeometryIndex()、管线配置 1、AddToStateObject 与 DISPATCH_RAYS 的间接派发
       * 都只在 1.1 及以上的运行时上可用。-only 时按函数取舍：一个函数判的几项任一项被选中就整个
       * 运行；rtp_add_orphan 接着 rtp_add 的对象做，选中它时 rtp_add 一并运行 */
   rt11:
      if (tier < (unsigned)D3D12_RAYTRACING_TIER_1_1) {
         d12p_rtp_skip_range(idx, D12P_RTP_FIRST_RT11, D12P_RTP_SUBTESTS, "tier_1_0");
      } else if (!d12p_rtp_need_rt11()) {
         d12p_only_skip(d12p_rtp_subtests + D12P_RTP_FIRST_RT11, D12P_RTP_SUBTESTS - D12P_RTP_FIRST_RT11, idx);
      } else {
         static const char *const gi[2] = { "rtp_gi_A", "rtp_gi_mul0" };
         static const char *const cfg1[3] = { "rtp_cfg1_none", "rtp_cfg1_tri", "rtp_cfg1_proc" };
         static const char *const ei[5] = { "rtp_ei_A", "rtp_ei_partial", "rtp_ei_zero", "rtp_ei_count",
                                            "rtp_ei_state" };
         D12P_RTP_ADD add;

         if (d12p_rtp_want_any(idx, gi, 2u))
            d12p_rtp_gi(idx, dev, &rtp);
         if (d12p_rtp_want_any(idx, cfg1, 3u))
            d12p_rtp_cfg1(idx, dev, &rtp);
         if (d12p_rtp_want(idx, "rtp_cfg1_both"))
            d12p_rtp_cfg1_both(idx, dev, &rtp);
         if (d12p_only_want("rtp_add") || d12p_only_want("rtp_add_orphan")) {
            memset(&add, 0, sizeof(add));
            d12p_rtp_add(idx, dev, &rtp, &add);
            if (d12p_rtp_want(idx, "rtp_add_orphan"))
               d12p_rtp_add_orphan(idx, dev, &rtp, &add);
            else
               d12p_rtp_add_destroy(&add);
         } else {
            d12p_test_skip("rtp_add", idx, "not_selected");
            d12p_test_skip("rtp_add_orphan", idx, "not_selected");
         }
         if (d12p_rtp_want_any(idx, ei, 5u))
            d12p_rtp_ei(idx, dev, &rtp);
      }

      d12p_rtp_ctx_destroy(&rtp);
      {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by -rtp reason=0x%08lx\n", idx, (unsigned long)removed);
      }
      dev->lpVtbl->Release(dev);
   }

   d12p_rtp_wd_stop(&wd);
   return ran;
}

#endif /* D12PROBE_RTP_H */
