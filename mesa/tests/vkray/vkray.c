/*
 * gpu-win/mesa/tests/vkray/vkray.c：加速结构与光线查询的离屏 Vulkan 验证。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VK-CMD-RAYQ
 *
 * 用途：先在电脑与开发板上把 PanVK 的 VK_KHR_acceleration_structure、VK_KHR_ray_query 与
 * VK_KHR_ray_tracing_pipeline 必须满足的判据运行通，判据本身的错误不上板。程序不建窗口、不呈现任何东西：
 * 结构只建、查询、拷贝与读回，光线查询的计算段与片元段写存储缓冲后读回，片元段的离屏渲染目标不读回
 * （P0 的不闪烁规则不涉及）；光追管线建自己的场景与各份管线，派发九遍与各变体的光线后读回记录缓冲，
 * 不呈现任何东西。
 *
 * 子测试（五组，不给选择开关时按次序全部运行；caps 与 sizes 互不依赖，build 失败时依赖它的各项记
 * SKIP；光追管线组不依赖前两组建出来的东西）：
 *   caps      打印四个扩展是否在设备上，以及两个扩展的特性、属性与驱动 UUID；判 accelerationStructure
 *             与 rayQuery 为真、maxGeometryCount / maxInstanceCount / maxPrimitiveCount 等于 2^24 /
 *             2^24 / 2^29（与 D3D12 的三个上限相同）
 *   sizes     三类几何 × 七个叶数（1、2、3、4、7、100、1000）的 accelerationStructureSize、
 *             buildScratchSize 与 updateScratchSize 各打印一行；-strict 时判 accelerationStructureSize
 *             等于按规范推得的布局值，缺省只打印（供 PanVK 以外的设备运行）
 *   build     按场景建两份底层结构与一份顶层结构，每份结构用自己的一块草稿缓冲；判三份设备地址非 0，
 *             有 rayTracingMaintenance1 时另判查询到的当前字节数大于 0 且不大于预建大小。
 *             VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR 写的是"the number of bytes required by the
 *             acceleration structure"，克隆的目标只须"at least as large as the queried
 *             VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR size"（vulkan-docs 的 chapters/accelstructures.adoc
 *             中 vkCmdWriteAccelerationStructuresPropertiesKHR 与 VkCopyAccelerationStructureModeKHR 两节），
 *             规范不要求它等于预建大小。RADV 与 ANV 对带 ALLOW_COMPACTION 的结构报压缩后的实际大小，小于
 *             预建大小；本场景的三份结构都带 ALLOW_COMPACTION
 *
 * 光线查询组（紧接 build 运行：期望值按建好的场景算，update 会改动底层结构 0 的三角形。九遍光线按
 * 与 d3d12probe 的 -rq 组共用的同一份场景算出；设备不报 VK_KHR_ray_query 时
 * 整组 SKIP）：
 *   rq_comp_A～I  计算段的九遍（A_none、B_mask01、C_cull_back、D_cull_front、E_skip_procedural、
 *                 F_skip_triangles、G_cull_non_opaque、H_tmax_4_5、I_force_opaque_first_hit），加速
 *                 结构从描述符集的 0 号绑定取；每遍 256 条光线、一条一个线程
 *   rq_addr_A     同一份计算段从推常量里的设备地址取加速结构（accelerationStructureEXT(uint64_t)），
 *                 结果应当与 rq_comp_A 相同
 *   rq_frag_A     片元段的 A_none：盖满 16×16 离屏渲染目标的四边形，像素 (i,j) 发第 j*16+i 条光线
 *   rq_frag_C     片元段的 C_cull_back（只留程序化命中），旁证正反面约定
 *   rq_null       描述符写空加速结构（要 VK_EXT_robustness2 的 nullDescriptor）与地址 0 各运行一遍
 *                 A_none，判每条光线的状态为 0
 *   判据与 -rq 组相同：分组计数（状态、InstanceID、几何号三元组的条数）与整数校验和与同一份场景的参照值
 *   相同，各组首条光线的 t 与重心坐标相差不超过 1e-5；其余光线按同一公式在程序里算（rq_reference_ray，
 *   按解析求交公式写），整数字段逐位相同、浮点字段相差不超过 1e-5。
 *   不符时打印前四条不符光线的下标与记录。
 *
 *   compact   查询顶层结构的压缩后大小，按该大小建一份结构并把原结构拷进去（COMPACT）；判压缩后大小
 *             不大于原结构的大小，有 rayTracingMaintenance1 时另判副本的当前字节数不大于压缩后大小
 *   serialize 把顶层结构序列化到主机可见缓冲，读回 56 字节的头；判驱动 UUID 等于
 *             VkPhysicalDeviceIDProperties::driverUUID、头里的总大小等于查询到的序列化大小、头里的底层
 *             指针个数为 4，按头里的反序列化大小建新结构并反序列化，判新结构可用
 *   update    底层结构 0 的三角形整体沿 z 平移 +1，先原地更新一次（源等于目标），再以更新后的结构为源
 *             异地更新一次；判两次提交都不移除设备，有 rayTracingMaintenance1 时另判两份结构的当前字节数
 *             都等于 build 一项查到的底层结构 0 的当前字节数（更新不改拓扑，见 build 一项）
 *   queries   四种查询类型：压缩后大小不大于原大小、序列化大小等于压缩后大小加 56 加 8×实例数、
 *             顶层结构的底层指针数为 4 与底层结构为 0、当前字节数大于 0 且不大于预建大小（后两项要
 *             rayTracingMaintenance1，缺该特性时各打印一行跳过原因）
 *
 * 光追管线组（排在加速结构组之后，自带场景；设备不报 VK_KHR_ray_tracing_pipeline 时整组 SKIP）：
 *   rtp_caps      打印 VK_KHR_ray_tracing_pipeline 的扩展、特性与属性。缺省判规范的下限与上限：组句柄
 *                 32 字节（恰好）、最大递归深度不小于 1、最大组步长不小于 4096、基址对齐不大于 64 且为
 *                 2 的幂、组句柄对齐不大于 32 且为 2 的幂、捕获重放的句柄上限不大于 64、最大派发调用数
 *                 不小于 2^30、命中属性上限不小于 32；-strict 时另判等于本驱动要报的取值（32、31、
 *                 16384、32、16、0、2^30、32）
 *   rtp_handles   建完整管线（七个组、递归深度 2）与单体管线（六组、递归深度 1），取完整管线的七个
 *                 组句柄；判两两不同、都不全为 0，-strict 时另判前 4 字节非 0、其余为 0。按组句柄搭
 *                 着色器表（光线生成、未命中、命中、可调用四条表，每条记录 align(32 + 4, 组句柄对齐)，
 *                 命中记录的第 32 字节起写标签 0x11、0x22、0x33），判表里的句柄与查询到的一致、
 *                 记录的步长与各表基址按驱动报的对齐取值
 *   rtp_A～rtp_J  九遍（A、B、C、E、F、G、H、I、J，D 与 A 相同不单列）：16×16×1 直接派发，每遍一次
 *                 提交与一次读回；判分组计数（状态、实例自定义号、几何号、第二条光线的实例自定义号）、
 *                 整数校验和与各组首条记录（HitT 按 1e-5 容差）
 *   rtp_flat_A    单体管线的 A 遍，HG0 不发第二条光线、不调用可调用着色器，记录第 7 个字为 0
 *   rtp_partial   A 遍派发 13×7；记录缓冲先填 0xdeadbeef，判 91 条记录的结果与 165 条保持原值
 *   rtp_stride    命中组表的步长改为 64、标签在记录第 32 字节，判据同 rtp_A
 *   rtp_indirect  vkCmdTraceRaysIndirectKHR：三个维度放在设备缓冲里，三次（16×16×1 同 rtp_A、
 *                 13×7×1 同 rtp_partial、0×16×1 整份保持预填值）
 *   rtp_indirect2 vkCmdTraceRaysIndirect2KHR：整份 VkTraceRaysIndirectCommand2KHR 放在设备缓冲里，
 *                 判据同 rtp_A（要 rayTracingPipelineTraceRaysIndirect2，缺时 SKIP）
 *   rtp_library   库 1（光线生成与两个未命中）与库 2（三个命中组与可调用）链接成最终管线，判据同
 *                 rtp_A；报 pipelineLibraryGroupHandles 时另判库 1 的光线生成组句柄与最终管线里的相同
 *                 （要 VK_KHR_pipeline_library，缺时 SKIP）
 *   rtp_stack     对每组里实际存在的着色器角色查 vkGetRayTracingShaderGroupStackSizeKHR 并打印，组里
 *                 没有的角色打印 unused 后跳过：角色为 VK_SHADER_UNUSED_KHR 时不得调用该函数
 *                 （VUID-vkGetRayTracingShaderGroupStackSizeKHR-groupShader-03609）。按规范公式由
 *                 打印值算出缺省栈大小，带动态栈状态的管线用该值设置后运行 A 遍；读数只记录，不设门槛
 *   rtp_pflags_tri、rtp_pflags_aabb
 *                 rtp_A 那一份完整管线（九个阶段、七个组、递归深度 2）另建两份，建管线时分别带
 *                 VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR 与
 *                 VK_PIPELINE_CREATE_RAY_TRACING_SKIP_AABBS_BIT_KHR，光线标志为 0 派 A 遍。管线上的跳过
 *                 图元标志等同于给管线里每一次追踪光线的指令带上对应的光线标志，判据因此与 rtp_F、
 *                 rtp_E 相同：365836、544615563 [参考: ext-src/vulkan-docs/chapters/pipelines.adoc:676～683]
 *                 [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:3677～3678]
 *
 * 光追管线组的场景与加速结构组相同（内容相同的另一份顶点与 AABB 输入：update 一项把加速结构组的
 * 顶点沿 z 平移 1，共用会改掉本组的期望值），但实例 12 的
 * instanceShaderBindingTableRecordOffset 为 2，命中组因此是 HG2；这一组自己建三份结构，既不依赖
 * build，也不受 update 改动底层结构 0 的影响。光线生成写 8 个 uint 的记录，第 8 个载荷字段是递归
 * 深度；判据按共同规则算出的参照值。
 *
 * 光追管线的组：0 光线生成、1 未命中 0、2 未命中 1、3 命中组 HG0（底层结构 0 的三角形几何 0）、
 * 4 命中组 HG1（三角形几何 1，带任意命中）、5 命中组 HG2（程序化 AABB，带相交）、6 可调用。着色器见
 * 同目录的 rtp.rgen、rtp_hg0.rchit、rtp_hg0_flat.rchit、rtp_hg1.rahit、rtp_hg1.rchit、rtp_hg2.rint、
 * rtp_hg2.rchit、rtp_miss0.rmiss、rtp_miss1.rmiss 与 rtp_call.rcall。
 *
 * 层级 1.2 的两组（各自在设备报对应扩展时运行；不报时整组 SKIP）：
 *   -omm（十四项）VK_EXT_opacity_micromap：五个三角形的一份底层结构——0 号链接一份微贴图，1～3 号用
 *                 特殊下标 -1、-2、-3，4 号是更远的不透明挡板；19 条光线打向十六个微三角形质心与三个
 *                 特殊三角形的质心。同一份四态细分级 2 的微贴图运行四个光线标志（0、ForceOMM2State、
 *                 Opaque、NoOpaque）与两个实例标志（FORCE_OMM_2_STATE、DISABLE_OMMS）；另运行两态
 *                 细分级 2、四态细分级 0 与 5、克隆、序列化往返与压缩副本，最后一遍用光线查询（参见
 *                 omm.rgen、omm.rchit、omm.rahit、omm.rmiss 与 omm_rq.comp）。判据由本文件的 CPU
 *                 参照（omm_micro_index、omm_classify）逐条算出；-selftest 单独核对期望值第 1、3 条
 *   -ser（七项）VK_EXT_ray_tracing_invocation_reorder：复用光追管线组的场景与组表，ser.rgen 按推常量
 *                 的模执行命中对象追踪/重排提示/执行、各读取方法、RecordMiss、RecordEmpty、改着色器表
 *                 下标与 RecordFromQuery；ser_chit 在最近命中里用命中对象再发一条光线（参见 ser.rgen
 *                 与 ser_chit.rchit）
 *
 * 场景（与 d3d12probe 的 -rq 组共用，取自同一份场景）：底层结构 0 两份几何，各一个
 * R32G32B32_SFLOAT、无索引的三角形，几何 0 带 VK_GEOMETRY_OPAQUE_BIT_KHR、几何 1 不带；底层结构 1 一个
 * VkAabbPositionsKHR，不带不透明标志；顶层结构 4 个实例，InstanceID、掩码、缩放与平移取自下面的实例表，
 * 实例标志全为 0。顶点变换按屏幕上 x 向右、y 向上、视线沿 +z 给出，三角形都是逆时针即背面。
 *
 * 用法：vkray [-d <设备序号>] [-t <超时 ms>] [-strict] [-split] [-omm] [-ser] [-selftest] [-perf]
 *             [-reps <n>] [-only <列表>] [-v] [-q]
 *   -d 选设备，缺省取第一个报 VK_KHR_acceleration_structure 的设备
 *   -t fence 超时，缺省 60000 ms
 *   -strict 判 sizes 的结果等于按规范推得的布局值（这个布局由本驱动的 BVH 格式决定），光追管线组的
 *           属性另判等于本驱动要报的取值
 *   -split build 的三份结构各自一次提交（缺省同一次提交），用于找出挂起的是哪一份结构的构建
 *   -perf 只运行性能用例（vkray_perf.h 的九项构建与更新、四项遍历），不运行上面六十一项子测试。性能场景
 *         自带输入与结构：M64/M256 网格、T(8, M256) 与 T(64, M64) 两份顶层结构、16 份 M64 的两次录法；
 *         遍历用例另建一份 PREFER_FAST_TRACE 的 T(8, M256) 与两种入口的管线（光追管线与光线查询，各两种
 *         光线，见 perf.rgen/perf.rchit/perf.rmiss 与 perf_rq.comp）。每个用例一行 TEST
 *         perf_<用例> PASS|FAIL|SKIP 与一行读数 VKRAY-PERF case=… what=build|update|trace samples=…
 *         median_us=… min_us=… max_us=…；构建与更新另带 prebuild/compacted/leaves，遍历另带
 *         rays/hits/checksum_id/checksum_t；开头一行写设备名、timestampPeriod 与四个旋钮环境变量的原文
 *         （未设写 unset）。每个用例 1 次预热、-reps 次正式采样，每次采样一次提交，时间戳只框住被测的
 *         那一段（遍历用例只框住那一次 vkCmdTraceRaysKHR 或 vkCmdDispatch）；设备不报时间戳时整组 SKIP
 *         reason=no_timestamps；单次提交超过 1.5 秒判 FAIL。遍历用例的 checksum_id 是正确性的依据：同一
 *         进程里各次采样的它不一致、或两种入口对同一种光线报出的 hits 不同时判 FAIL；命中号逐条对照
 *         另打印一行 VKRAY-PERF compare=…（不计入判据）。设备不报光追管线或光线查询时各自的两项 SKIP。
 *         不给 -perf 时程序的输出逐行不变
 *   -reps 正式采样次数，缺省 5，范围 3～15（只与 -perf 一起用）
 *   -only 只运行逗号分隔列出的项：caps、sizes、build、rq（光线查询组十三项）、compact、serialize、
 *         update、queries、rtp（光追管线组二十项，也可写任意 rtp_* 名字）、omm（十四项）、ser（七项）；-perf 下改用例名与两个组名
 *         perf_build、perf_trace。其余项记 SKIP，原因 not_selected。build 之后的项都依赖 build，
 *         选中它们时 build 正常运行；rtp 不依赖 build。
 *         没有设备报 VK_KHR_acceleration_structure 时（例如 PanVK 设 RK_VK_RT=0，整组光追扩展都不
 *         报告），选中的项记 SKIP reason=no_acceleration_structure，其余项照样记 not_selected
 *   每次提交之前打印 VKRAY progress step="<步骤>" submit 并刷新输出，完成后打印 … done ms=<耗时>：
 *   GPU 挂起、进程被终止时，最后一行 progress 指明卡在哪一次提交
 *   -v 打印 VK_EXT_debug_utils 的 INFO 级消息
 *   -q 不启用 VK_EXT_debug_utils
 *   -h 打印本段用法。不开窗口；片元段画进 16×16 的离屏渲染目标，不呈现。光追管线组不绘制、
 *      不呈现任何东西（建场景与各份管线、派发光线、读回记录缓冲）
 * 退出码：0 = 全过（skip 不算失败）；1 = 有子测试判不通过；2 = vulkan-1.dll 加载失败；
 *         3 = vkCreateInstance 失败；4 = 某步 Vulkan 调用失败；5 = fence 超时；
 *         6 = 没有合适的设备或内存类型；64 = 用法错误；0xC00000xx = 崩溃（先打 CRASH 段）。
 * 判定行：TEST <名字> PASS|FAIL|SKIP  (<原因或取值>) ms=<分段用时>。ms= 是从上一行判定行（第一行从 main
 * 开始，含建 instance 与 device）到这一行的毫秒数；整次运行只建一个 instance 与一个 device，各项共用。
 * 最后一行：RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"。
 *
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL；
 * 运行时 LoadLibraryW("vulkan-1.dll")）。
 *
 * 骨架与行格式照同目录的 vkgeom.c（动态加载、GLOBAL/INSTANCE/DEVICE 三张函数指针表、VK_TRY、finish、
 * TEST 与 RESULT 行）；建结构、拷贝、序列化与属性查询的写法照 Khronos Vulkan CTS 的
 * external/vulkancts/framework/vulkan/vkRayTracingUtil.cpp 的设备地址取法、build、copyFrom、
 * serialize、deserialize、属性查询与序列化大小的查询。
 * 与 CTS 不同处：只建设备侧结构（VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR），不做主机侧构建、
 * 延迟操作、不透明微图与批量构建；草稿缓冲每份结构一块，串行提交，不共用。
 * 光线查询组的场景、遍历规则与判据照 mesa/tests/d3d12probe/d3d12probe_rq.h（-rq 组）：同一张实例表、同一条
 * "非不透明三角形一律确认、程序化按进入 t 生成命中"的规则、同一组分组期望与整数校验和。与 -rq 组
 * 不同处：Vulkan 一侧一个工作组一个线程（与 HLSL 版本相同），片元段画进 16×16 的离屏渲染目标；
 * 另加描述符与设备地址两种加速结构取法的对照，以及空加速结构的两次。
 * 光追管线组的组划分、组句柄与着色器表的记录布局照 Vulkan 规范的 raytracing.adoc（"Shader Binding
 * Table" 一节：命中记录的地址为基址加步长乘记录下标，记录前 32 字节是组句柄）与 lavapipe 的
 * src/gallium/frontends/lavapipe/lvp_ray_tracing_pipeline.c（组句柄 32 字节、命中记录之后是应用
 * 数据）；管线属性与递归深度的取值按规定的层级设计，见 rtp_caps 的 -strict 判据。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>

#include <stdint.h>
#include <stdarg.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "rq_spv.h"
#include "rq_addr_spv.h"
#include "rq_frag_spv.h"
#include "rq_quad_vert_spv.h"
#include "rtp_rgen_spv.h"
#include "rtp_hg0_rchit_spv.h"
#include "rtp_hg0_flat_rchit_spv.h"
#include "rtp_hg1_rahit_spv.h"
#include "rtp_hg1_rchit_spv.h"
#include "rtp_hg2_rint_spv.h"
#include "rtp_hg2_rchit_spv.h"
#include "rtp_miss0_rmiss_spv.h"
#include "rtp_miss1_rmiss_spv.h"
#include "rtp_call_rcall_spv.h"
#include "perf_rgen_spv.h"
#include "perf_rchit_spv.h"
#include "perf_rmiss_spv.h"
#include "perf_rq_comp_spv.h"
#include "omm_rgen_spv.h"
#include "omm_rchit_spv.h"
#include "omm_rahit_spv.h"
#include "omm_rmiss_spv.h"
#include "omm_rq_comp_spv.h"
#include "ser_rgen_spv.h"
#include "ser_chit_rchit_spv.h"

#define VKRAY_VERSION "1.3 (gpu-win, 2026-11-30)"
#define VKRAY_MAX_LEAVES 1000u  /* sizes 与建结构用的叶数上限：顶点、AABB 与实例缓冲按它开 */
#define VKRAY_LEAF_COUNTS 7u    /* sizes 的七个叶数：1、2、3、4、7、100、1000 */
#define VKRAY_GEOM_KINDS 3u     /* sizes 的三类几何：三角形、AABB、实例 */
#define VKRAY_INSTANCES 4u      /* 顶层结构的实例数 */
#define VKRAY_SCRATCH_PAD 512u  /* 草稿地址对齐最多向上让出的字节数 */
#define VKRAY_SERIAL_HEADER 56u /* 序列化头的字节数（驱动 UUID 16、兼容 16、总大小 8、反序列化大小 8、指针数 8） */
#define VKRAY_SERIAL_CAP 4096u  /* 序列化缓冲的初始字节数；不够时按查询到的总大小重建一次 */

/* 光线查询组：16×16 条光线，每条记录 8 个 uint（与 d3d12probe 的 -rq 组同一份网格与记录） */
#define VKRAY_RQ_GRID 16u
#define VKRAY_RQ_RAYS (VKRAY_RQ_GRID * VKRAY_RQ_GRID)
#define VKRAY_RQ_REC 8u
#define VKRAY_RQ_STEP 0.25f
#define VKRAY_RQ_OFFSET 0.3f
#define VKRAY_RQ_TMIN 0.001f
#define VKRAY_RQ_PASSES 9u /* A～I 九遍 */
#define VKRAY_RQ_GROUPS_MAX 16u
#define VKRAY_RQ_GROUPS_TEXT 512u
#define VKRAY_RQ_TEX 16u /* 片元段的离屏渲染目标边长（像素） */

/* 光追管线组：七个组（光线生成、两个未命中、三个命中组、一个可调用），着色器记录在句柄之后写
 * 一个标签；记录步长按 align(32 + 4, 组句柄对齐) 算，各表基址按组句柄基址对齐向上取整 */
#define VKRAY_RTP_GROUPS 7u        /* 完整管线的组数 */
#define VKRAY_RTP_GROUPS_FLAT 6u   /* 单体管线的组数（去掉可调用组，HG0 换成不发第二条光线的变体） */
#define VKRAY_RTP_RAYGEN 0u        /* 组号：光线生成 */
#define VKRAY_RTP_MISS0 1u         /* 组号：未命中 0 */
#define VKRAY_RTP_MISS1 2u         /* 组号：未命中 1 */
#define VKRAY_RTP_HIT0 3u          /* 组号：命中组 HG0 */
#define VKRAY_RTP_HIT1 4u          /* 组号：命中组 HG1 */
#define VKRAY_RTP_HIT2 5u          /* 组号：命中组 HG2 */
#define VKRAY_RTP_CALLABLE 6u      /* 组号：可调用 */
#define VKRAY_RTP_SBT_TAGS 3u      /* 命中表三条记录的标签：0x11、0x22、0x33 */
#define VKRAY_RTP_TAG_BASE 0x11u   /* 0x11 × (1, 2, 3) 即 0x11、0x22、0x33 */
#define VKRAY_RTP_SBT_PAD 64u      /* 表基址对齐最多向上让出的字节数 */
#define VKRAY_RTP_APP_DATA 4u      /* 每条记录在句柄之后留的应用数据（命中表的标签） */

/* 光追管线组的九遍与各变体：16×16 条光线，每条记录 8 个 uint，与光线查询组同一份网格与记录 */
#define VKRAY_RTP_REC 8u        /* 一条记录的 uint 数 */
#define VKRAY_RTP_GRID 16u      /* 启动网格的宽与高（光线生成按它排记录） */
#define VKRAY_RTP_RAYS (VKRAY_RTP_GRID * VKRAY_RTP_GRID)
#define VKRAY_RTP_PASSES 9u     /* A、B、C、E、F、G、H、I、J 九遍（D 与 A 相同，不单列） */
#define VKRAY_RTP_PREFILL 0xdeadbeefu /* 部分网格与零派发的变体预填的记录值 */
#define VKRAY_RTP_HIT_STRIDE 64u      /* rtp_stride 的命中表步长 */
#define VKRAY_RTP_HIT_TAG_OFF 32u     /* rtp_stride 的标签在记录内的偏移 */
#define VKRAY_RTP_PAYLOAD 36u   /* 载荷字节数：8 个 uint 加一个深度 */
#define VKRAY_RTP_HIT_ATTR 8u   /* 命中属性字节数：vec2 */
#define VKRAY_RTP_GROUPS_MAX 16u   /* 分组计数的上限 */
#define VKRAY_RTP_GROUPS_TEXT 512u
#define VKRAY_RTP_INDIRECT_BYTES 128u /* 间接命令缓冲的字节数：两种命令结构都放得下 */

/* -omm 组：19 条光线（十六个微三角形质心加三个特殊下标三角形的质心）、每条 8 个 uint。
 * 十四项：能力、六个标志组合、四种微贴图、三种拷贝、光线查询 */
#define VKRAY_OMM_RAYS 19u
#define VKRAY_OMM_REC 8u
#define VKRAY_OMM_GRID 16u
#define VKRAY_OMM_TESTS 14u
/* -ser 组：七项（A、读取方法、未命中、空对象、改记录下标、光线查询、最近命中里的命中对象） */
#define VKRAY_SER_TESTS 7u

/* 全部子测试的名字，按运行次序：结构与属性查询的七项，中间是光线查询组的十三项（它们要用建好
 * 且没有被 update 改过的场景，所以排在 update 之前），其后是改场景的三项，最后是光追管线组的
 * 二十项（自带场景，不依赖上面任何一项建出来的东西） */
#define VKRAY_TESTS_FIRST_RQ 3u
#define VKRAY_TESTS_RQ 13u
#define VKRAY_TESTS_AS_END 20u /* 依赖 build 的子测试的结束位置：rq 十三项与改场景的四项 */
#define VKRAY_TESTS_FIRST_RTP VKRAY_TESTS_AS_END
#define VKRAY_TESTS_RTP 20u
/* 两组新测试接在光追管线组之后：-omm 十四项、-ser 七项 */
#define VKRAY_TESTS_OMM_FIRST (VKRAY_TESTS_AS_END + VKRAY_TESTS_RTP)
#define VKRAY_TESTS_SER_FIRST (VKRAY_TESTS_OMM_FIRST + VKRAY_OMM_TESTS)
#define VKRAY_TESTS (VKRAY_TESTS_SER_FIRST + VKRAY_SER_TESTS)

static const char *const vkray_test_names[VKRAY_TESTS] = {
   "caps", "sizes", "build",
   "rq_comp_A", "rq_comp_B", "rq_comp_C", "rq_comp_D", "rq_comp_E", "rq_comp_F", "rq_comp_G", "rq_comp_H",
   "rq_comp_I", "rq_addr_A", "rq_frag_A", "rq_frag_C", "rq_null",
   "compact", "serialize", "update", "queries",
   "rtp_caps", "rtp_handles",
   "rtp_A", "rtp_B", "rtp_C", "rtp_E", "rtp_F", "rtp_G", "rtp_H", "rtp_I", "rtp_J",
   "rtp_flat_A", "rtp_partial", "rtp_stride", "rtp_indirect", "rtp_indirect2", "rtp_library", "rtp_stack",
   "rtp_pflags_tri", "rtp_pflags_aabb",
   "omm_caps", "omm_4state", "omm_ray_2state", "omm_ray_opaque", "omm_ray_noopaque", "omm_inst_2state",
   "omm_inst_disable", "omm_map_2state", "omm_level0", "omm_level5", "omm_clone", "omm_serial", "omm_compact",
   "omm_rq",
   "ser_A", "ser_get", "ser_miss", "ser_nop", "ser_sbt", "ser_rq", "ser_chit",
};

/* -only 认的名字：位号 i 对应 vkray_only_names[i]；rq 代表光线查询组的十三项，rtp 代表光追管线组的
 * 二十项。build 之后的七项都依赖 build 的产物，选中其中任何一项时 build 正常运行；rtp 不必 */
#define VKRAY_ONLY_COUNT 11u
#define VKRAY_ONLY_RTP 8u
#define VKRAY_ONLY_OMM 9u
#define VKRAY_ONLY_SER 10u
/* 依赖 build 产物的 -only 位：rq、compact、serialize、update、queries（caps、sizes 与 rtp 不依赖） */
#define VKRAY_ONLY_BUILD_BITS (((1u << VKRAY_ONLY_RTP) - 1u) & ~3u)
static const char *const vkray_only_names[VKRAY_ONLY_COUNT] = {
   "caps", "sizes", "build", "rq", "compact", "serialize", "update", "queries", "rtp", "omm", "ser",
};

/* -only 的别名：光追管线组也可以按二十项子测试的名字选（组名 rtp 与这些名字选中同一位） */
static const struct {
   const char *name;
   uint32_t bit;
} vkray_only_aliases[] = {
   { "rtp_caps", VKRAY_ONLY_RTP },     { "rtp_handles", VKRAY_ONLY_RTP }, { "rtp_A", VKRAY_ONLY_RTP },
   { "rtp_B", VKRAY_ONLY_RTP },        { "rtp_C", VKRAY_ONLY_RTP },       { "rtp_E", VKRAY_ONLY_RTP },
   { "rtp_F", VKRAY_ONLY_RTP },        { "rtp_G", VKRAY_ONLY_RTP },       { "rtp_H", VKRAY_ONLY_RTP },
   { "rtp_I", VKRAY_ONLY_RTP },        { "rtp_J", VKRAY_ONLY_RTP },       { "rtp_flat_A", VKRAY_ONLY_RTP },
   { "rtp_partial", VKRAY_ONLY_RTP },  { "rtp_stride", VKRAY_ONLY_RTP },  { "rtp_indirect", VKRAY_ONLY_RTP },
   { "rtp_indirect2", VKRAY_ONLY_RTP }, { "rtp_library", VKRAY_ONLY_RTP }, { "rtp_stack", VKRAY_ONLY_RTP },
   { "rtp_pflags_tri", VKRAY_ONLY_RTP }, { "rtp_pflags_aabb", VKRAY_ONLY_RTP },
};

enum {
   EXIT_PASS = 0,
   EXIT_MISMATCH = 1,
   EXIT_NO_LOADER = 2,
   EXIT_INSTANCE = 3,
   EXIT_VK_ERROR = 4,
   EXIT_TIMEOUT = 5,
   EXIT_NO_DEVICE = 6,
   EXIT_USAGE = 64,
};

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针（与 vkgeom 相同：运行时 LoadLibrary，不链 vulkan-1.lib）
 * ------------------------------------------------------------------------------------------------------------------ */
#define GLOBAL_FUNCS(X)                                                                                            \
   X(vkEnumerateInstanceVersion) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)

#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceQueueFamilyProperties)   \
   X(vkGetPhysicalDeviceMemoryProperties) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice)               \
   X(vkGetDeviceProcAddr)

#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueWaitIdle)                                   \
   X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)       \
   X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkFlushMappedMemoryRanges)                              \
   X(vkInvalidateMappedMemoryRanges) X(vkGetBufferDeviceAddress) X(vkCreateCommandPool) X(vkDestroyCommandPool)    \
   X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)               \
   X(vkCmdPipelineBarrier) X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdResetQueryPool)                       \
   X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences)             \
   X(vkWaitForFences)                                                                                              \
   X(vkGetFenceStatus) X(vkQueueSubmit) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)         \
   X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateRenderPass) X(vkDestroyRenderPass)    \
   X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateShaderModule) X(vkDestroyShaderModule)                 \
   X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreateDescriptorPool)                        \
   X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreatePipelineLayout)      \
   X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)        \
   X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDispatch) X(vkCmdBeginRenderPass)  \
   X(vkCmdEndRenderPass) X(vkCmdDraw) X(vkCmdSetViewport) X(vkCmdSetScissor)

#define DECLARE_PFN(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;

/* VK_KHR_acceleration_structure 的入口：设备不报这个扩展时留空，整个组 SKIP */
static PFN_vkCreateAccelerationStructureKHR vkCreateAccelerationStructureKHR;
static PFN_vkDestroyAccelerationStructureKHR vkDestroyAccelerationStructureKHR;
static PFN_vkGetAccelerationStructureBuildSizesKHR vkGetAccelerationStructureBuildSizesKHR;
static PFN_vkGetAccelerationStructureDeviceAddressKHR vkGetAccelerationStructureDeviceAddressKHR;
static PFN_vkCmdBuildAccelerationStructuresKHR vkCmdBuildAccelerationStructuresKHR;
static PFN_vkCmdCopyAccelerationStructureKHR vkCmdCopyAccelerationStructureKHR;
static PFN_vkCmdCopyAccelerationStructureToMemoryKHR vkCmdCopyAccelerationStructureToMemoryKHR;
static PFN_vkCmdCopyMemoryToAccelerationStructureKHR vkCmdCopyMemoryToAccelerationStructureKHR;
static PFN_vkCmdWriteAccelerationStructuresPropertiesKHR vkCmdWriteAccelerationStructuresPropertiesKHR;

/* VK_KHR_ray_tracing_pipeline 的入口：设备不报这个扩展时留空，光追管线组 SKIP */
static PFN_vkCreateRayTracingPipelinesKHR vkCreateRayTracingPipelinesKHR;
static PFN_vkGetRayTracingShaderGroupHandlesKHR vkGetRayTracingShaderGroupHandlesKHR;
static PFN_vkCmdTraceRaysKHR vkCmdTraceRaysKHR;
static PFN_vkCmdTraceRaysIndirectKHR vkCmdTraceRaysIndirectKHR;
static PFN_vkCmdTraceRaysIndirect2KHR vkCmdTraceRaysIndirect2KHR;
static PFN_vkGetRayTracingShaderGroupStackSizeKHR vkGetRayTracingShaderGroupStackSizeKHR;
static PFN_vkCmdSetRayTracingPipelineStackSizeKHR vkCmdSetRayTracingPipelineStackSizeKHR;

/* VK_EXT_opacity_micromap 的入口：设备不报这个扩展时留空，-omm 组 SKIP */
static PFN_vkCreateMicromapEXT vkCreateMicromapEXT;
static PFN_vkDestroyMicromapEXT vkDestroyMicromapEXT;
static PFN_vkGetMicromapBuildSizesEXT vkGetMicromapBuildSizesEXT;
static PFN_vkCmdBuildMicromapsEXT vkCmdBuildMicromapsEXT;
static PFN_vkCmdCopyMicromapEXT vkCmdCopyMicromapEXT;
static PFN_vkCmdCopyMicromapToMemoryEXT vkCmdCopyMicromapToMemoryEXT;
static PFN_vkCmdCopyMemoryToMicromapEXT vkCmdCopyMemoryToMicromapEXT;

/* 一份缓冲：句柄、内存、映射指针与设备地址。本探针的全部缓冲都建成 HOST_VISIBLE（读回与写入都直
 * 接用映射指针），另按调用方给的用途加 SHADER_DEVICE_ADDRESS；加速结构的存储缓冲另加
 * ACCELERATION_STRUCTURE_STORAGE，构建输入另加 BUILD_INPUT_READ_ONLY。 */
typedef struct VKRAY_BUF {
   VkBuffer buf;
   VkDeviceMemory mem;
   void *map;
   int coherent;
   VkDeviceAddress addr;
} VKRAY_BUF;

/* 一份加速结构：句柄、类型、承载它的缓冲、建结构时给的大小与设备地址 */
typedef struct VKRAY_AS {
   VkAccelerationStructureKHR as;
   VkAccelerationStructureTypeKHR type;
   VKRAY_BUF storage;
   VkDeviceSize size;
   VkDeviceAddress addr;
} VKRAY_AS;

/* 场景：三块输入缓冲、三份结构、五块草稿与压缩副本/反序列化副本。草稿每份结构一块，串行提交时不共用 */
enum {
   VKRAY_SCR_BUILD0 = 0, /* 底层结构 0 的构建草稿 */
   VKRAY_SCR_BUILD1,     /* 底层结构 1 的构建草稿 */
   VKRAY_SCR_BUILD_TLAS, /* 顶层结构的构建草稿 */
   VKRAY_SCR_UPDATE0,    /* 原地更新的更新草稿 */
   VKRAY_SCR_UPDATE1,    /* 异地更新的更新草稿 */
   VKRAY_SCRATCHES
};

typedef struct VKRAY_SCENE {
   VKRAY_BUF vtx;   /* VKRAY_MAX_LEAVES 个三角形，各 3 个 R32G32B32_SFLOAT */
   VKRAY_BUF aabb;  /* VKRAY_MAX_LEAVES 个 VkAabbPositionsKHR */
   VKRAY_BUF inst;  /* VKRAY_MAX_LEAVES 个 VkAccelerationStructureInstanceKHR，前 4 个是场景实例 */
   VKRAY_AS blas0;  /* 两个三角形，几何 0 不透明 */
   VKRAY_AS blas1;  /* 一个 AABB，不带不透明标志 */
   VKRAY_AS tlas;   /* 4 个实例 */
   VKRAY_AS blas0_copy; /* 异地更新的目标 */
   VKRAY_AS tlas_compact; /* 压缩副本 */
   VKRAY_AS tlas_deser;   /* 反序列化副本 */
   VKRAY_BUF scratch[VKRAY_SCRATCHES];
   VkAccelerationStructureBuildSizesInfoKHR sizes_blas0;
   VkAccelerationStructureBuildSizesInfoKHR sizes_blas1;
   VkAccelerationStructureBuildSizesInfoKHR sizes_tlas;
   uint64_t blas0_current; /* build 一项查到的底层结构 0 的当前字节数，update 一项与它比较；没查时为 0 */
} VKRAY_SCENE;

/* 光线查询组的推常量：与 rq.comp、rq_addr.comp、rq.frag 的 RqParams 逐项对应。
 * 地址放在最后（偏移 40，8 字节对齐），只有 rq_addr.comp 读它 */
typedef struct VKRAY_RQ_PARAMS {
   float dir[3];       /* 光线方向，按单位向量使用 */
   float grid_step;    /* 网格步长 */
   float grid_offset;
   float tmin;
   float tmax;
   uint32_t mask;      /* 实例掩码 */
   uint32_t flags;     /* 动态光线标志，Vulkan 与 D3D12 的这一组取值相同 */
   uint32_t record_base; /* 本遍光线在记录缓冲里的起始元素 */
   uint64_t as_addr;   /* 顶层加速结构的设备地址（描述符那一支不用） */
} VKRAY_RQ_PARAMS;

_Static_assert(sizeof(VKRAY_RQ_PARAMS) == 48u, "push constants must be 48 bytes so that they match RqParams");

/* 光线查询组的资源：记录缓冲、一个描述符集（加速结构与记录缓冲）、三份管线、离屏渲染目标。
 * 设备不报 VK_KHR_ray_query 或资源建不成时整组按原因 SKIP，这里的句柄全为空 */
typedef struct VKRAY_RQ {
   VKRAY_BUF records; /* 256 条 × 8 个 uint */
   VkDescriptorSetLayout set_layout;
   VkDescriptorPool pool;
   VkDescriptorSet set;
   VkPipelineLayout layout;
   VkShaderModule mod_comp, mod_addr, mod_vert, mod_frag;
   VkPipeline pipe_comp, pipe_addr, pipe_gfx;
   VkRenderPass pass;
   VkImage img;
   VkDeviceMemory img_mem;
   VkImageView view;
   VkFramebuffer fb;
} VKRAY_RQ;

/* 光追管线组的推常量：与 rtp.rgen 的 RtpParams 逐项对应。标志、掩码与 tmax 每遍不同 */
typedef struct VKRAY_RTP_PARAMS {
   float tmax;      /* 主光线的 tmax */
   uint32_t mask;   /* 实例掩码 */
   uint32_t flags;  /* 动态光线标志 */
} VKRAY_RTP_PARAMS;

_Static_assert(sizeof(VKRAY_RTP_PARAMS) == 12u, "push constants must be 12 bytes so that they match RtpParams");

/* 一份着色器表：四条区域与它们所在的一块缓冲。各表基址按 shaderGroupBaseAlignment 对齐；
 * 可调用表没有记录时四个成员全为 0 */
typedef struct VKRAY_RTP_SBT {
   VKRAY_BUF buf;
   VkStridedDeviceAddressRegionKHR raygen;   /* 光线生成表：1 条记录 */
   VkStridedDeviceAddressRegionKHR miss;     /* 未命中表：2 条记录 */
   VkStridedDeviceAddressRegionKHR hit;      /* 命中表：3 条记录（HG0～HG2） */
   VkStridedDeviceAddressRegionKHR callable; /* 可调用表：1 条记录 */
   uint32_t stride;                          /* 未命中、命中与可调用表的步长（光线生成表同值） */
} VKRAY_RTP_SBT;

/* 光追管线组的资源：自己的场景、描述符集、记录缓冲、七份管线、七份着色器表与一个间接命令缓冲。
 * 属性、句柄与表的取值都按设备报的属性算，设备不报 VK_KHR_ray_tracing_pipeline 或建不成时整组
 * 按原因 SKIP，这里的句柄全为空 */
typedef struct VKRAY_RTP {
   VkDescriptorSetLayout set_layout; /* 0 号加速结构，1 号记录缓冲 */
   VkPipelineLayout layout;
   VkShaderModule mod_rgen, mod_hg0, mod_hg0_flat, mod_hg1_ahit, mod_hg1_chit, mod_hg2_isec, mod_hg2_chit;
   VkShaderModule mod_miss0, mod_miss1, mod_call;
   VkPipeline pipe;      /* 完整管线：七个组，递归深度 2 */
   VkPipeline pipe_flat; /* 单体管线：六组，递归深度 1 */
   VkPipeline pipe_dyn;  /* 带动态栈大小的完整管线（rtp_stack） */
   VkPipeline pipe_linked; /* 库 1 与库 2 链接成的管线（rtp_library） */
   VkPipeline pipe_skip_tri;  /* 完整管线，建管线时带跳过三角形的标志（rtp_pflags_tri） */
   VkPipeline pipe_skip_aabb; /* 完整管线，建管线时带跳过 AABB 的标志（rtp_pflags_aabb） */
   VkPipeline lib1, lib2;  /* 两份管线库（rtp_library） */
   VKRAY_BUF handles;    /* 完整管线的 VKRAY_RTP_GROUPS 个组句柄，各 shaderGroupHandleSize 字节 */
   VKRAY_BUF records;    /* 256 条 × 8 个 uint，光线生成写、主机读回 */
   VKRAY_BUF indirect;   /* 间接派发的命令（VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT） */
   VKRAY_RTP_SBT sbt;        /* 完整管线 */
   VKRAY_RTP_SBT sbt_flat;   /* 单体管线 */
   VKRAY_RTP_SBT sbt_stride; /* 命中表步长 64、标签在记录第 32 字节 */
   VKRAY_RTP_SBT sbt_dyn;    /* 动态栈大小的管线 */
   VKRAY_RTP_SBT sbt_lib;    /* 链接成的管线 */
   VKRAY_RTP_SBT sbt_skip_tri;  /* 带跳过三角形标志的管线 */
   VKRAY_RTP_SBT sbt_skip_aabb; /* 带跳过 AABB 标志的管线 */
   /* 光追管线组自己的场景：与加速结构组的场景相同，但实例 12 的 SBT 记录偏移为 2。
    * 单独建一套，既不依赖 build 一项，也不受 update 一项改动底层结构 0 的影响 */
   VKRAY_AS blas0, blas1, tlas;
   VKRAY_BUF vtx, aabb;  /* 本组自己的顶点与 AABB 输入（update 会平移加速结构组的那一份） */
   VKRAY_BUF inst;       /* 4 个实例，实例 12 的 instanceShaderBindingTableRecordOffset 为 2 */
   VKRAY_BUF scratch[3]; /* 三份结构各一块构建草稿 */
   VkDescriptorPool pool;
   VkDescriptorSet set;
   uint32_t handle_size;    /* shaderGroupHandleSize */
   uint32_t handle_align;   /* shaderGroupHandleAlignment */
   uint32_t base_align;     /* shaderGroupBaseAlignment */
   uint32_t rec_stride;     /* 每条记录：align(handle_size + 4, handle_align) */
} VKRAY_RTP;

/* -omm 组：四份微贴图（四态细分级 2、两态细分级 2、四态细分级 0、四态细分级 5）加三份从第一份
 * 拷贝出来的微贴图（克隆、序列化往返、压缩），每份微贴图各建一份底层结构；一份顶层结构里三个
 * 实例指向同一份底层结构，实例标志分别为 0、FORCE_OPACITY_MICROMAP_2_STATE、DISABLE_OPACITY_MICROMAPS，
 * 掩码 0x01、0x02、0x04 由光线掩码选出。记录缓冲 19 条 × 8 个 uint，光追管线与光线查询计算段各一份 */
#define VKRAY_OMM_MM_MAX 8u
#define VKRAY_OMM_BLAS_MAX 8u
typedef struct VKRAY_OMM {
   VKRAY_BUF vtx;  /* 5 个三角形：0～3 带微贴图链接（0 正常、1～3 特殊下标），4 是挡板 */
   VKRAY_BUF idx;  /* 三角形 0～3 的微贴图下标：0、-1、-2、-3 */
   VKRAY_BUF data; /* 当前一份微贴图的状态数据（按 256 字节对齐取地址） */
   VKRAY_BUF tri;  /* VkMicromapTriangleEXT[1]（按 256 字节对齐取地址） */
   VKRAY_BUF mm_storage[VKRAY_OMM_MM_MAX];
   VKRAY_BUF mm_scratch[VKRAY_OMM_MM_MAX];
   VkMicromapEXT mm[VKRAY_OMM_MM_MAX];
   uint32_t mm_count;
   uint32_t mm_level[VKRAY_OMM_MM_MAX];
   uint32_t mm_four[VKRAY_OMM_MM_MAX];
   VkDeviceSize mm_size[VKRAY_OMM_MM_MAX];
   VKRAY_AS blas[VKRAY_OMM_BLAS_MAX];
   VKRAY_BUF blas_scratch[VKRAY_OMM_BLAS_MAX];
   uint32_t blas_count;
   VKRAY_BUF inst[VKRAY_OMM_BLAS_MAX];   /* 每份底层结构一份实例缓冲（三个实例） */
   VKRAY_AS tlas[VKRAY_OMM_BLAS_MAX];
   VKRAY_BUF tlas_scratch[VKRAY_OMM_BLAS_MAX];
   VKRAY_BUF records;
   VkDescriptorSetLayout set_layout; /* 0 号加速结构，1 号记录缓冲 */
   VkDescriptorPool pool;
   VkDescriptorSet set;
   VkPipelineLayout layout;
   VkShaderModule mod_rgen, mod_rchit, mod_rahit, mod_rmiss, mod_rq;
   VkPipeline pipe;
   VkPipeline pipe_rq;
   VKRAY_RTP_SBT sbt;
   VkDeviceSize serial_off, serial_size;
   VKRAY_BUF serial;
} VKRAY_OMM;

/* -ser 组：复用光追管线组的场景、描述符集与组表；只换光线生成着色器（ser.rgen 按推常量选模式），
 * 另建一份把最近命中换成 ser_chit.rchit 的管线。推常量 16 字节（tmax、mask、flags、mode） */
typedef struct VKRAY_SER {
   VkPipelineLayout layout;
   VkShaderModule mod_rgen, mod_chit;
   VkPipeline pipe, pipe_chit;
   VKRAY_RTP_SBT sbt, sbt_chit;
} VKRAY_SER;

static struct {
   HMODULE lib;
   VkInstance inst;
   VkDebugUtilsMessengerEXT messenger;
   VkPhysicalDevice pd;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   VkDevice dev;
   VkQueue queue;
   uint64_t timeout_ns;
   int strict, verbose, quiet;
   /* -split：三份结构各自一次提交；-only：只运行选中的子测试，位号见 vkray_only_names */
   int split_build;
   uint32_t only_mask;
   int quiet_unselected; /* -omm/-ser：其余组不写 not_selected 行、不计 skip */
   int selftest; /* -selftest：只运行 CPU 参照的自检，不建 instance 与 device */
   int perf; /* -perf：只运行性能用例（vkray_perf.h 的九项构建与更新），不运行现有六十一项 */
   int ext_as, ext_rq, ext_dho, ext_maint1, ext_rob2, ext_rtp, ext_rtp_dev, ext_plib, ext_plib_handles;
   int ext_omm, ext_omm_dev, ext_ser, ext_ser_dev;
   const char *plib_handles_ext; /* 报出来的库句柄扩展名：KHR 或 EXT，两个名字是同一个特性 */
   VkPhysicalDeviceAccelerationStructureFeaturesKHR as_feat;
   VkPhysicalDeviceAccelerationStructurePropertiesKHR as_props;
   VkPhysicalDeviceRayQueryFeaturesKHR rq_feat;
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR rtp_feat;
   VkPhysicalDeviceRayTracingPipelinePropertiesKHR rtp_props;
   VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR rt1_feat;
   VkPhysicalDevicePipelineLibraryGroupHandlesFeaturesEXT plib_handles_feat;
   VkPhysicalDeviceRobustness2FeaturesEXT rob2_feat;
   VkPhysicalDeviceOpacityMicromapFeaturesEXT omm_feat;
   VkPhysicalDeviceOpacityMicromapPropertiesEXT omm_props;
   VkPhysicalDeviceRayTracingInvocationReorderFeaturesEXT ser_feat;
   VkPhysicalDeviceRayTracingInvocationReorderPropertiesEXT ser_props;
   VkPhysicalDeviceFeatures core_feat;
   VkPhysicalDeviceIDProperties id_props;
   VkPhysicalDeviceVulkan12Features v12_feat;
   VkCommandPool cpool;
   VkCommandBuffer cmd;
   VkFence fence;
   int pass, fail, skip;
   VKRAY_SCENE scene;
   VKRAY_RQ rq;
   VKRAY_RTP rtp;
   VKRAY_OMM omm;
   VKRAY_SER ser;
} g;

static const char *volatile g_step = "startup";

/* 一项是否要运行：没给 -only 时全部运行 */
static int
selected(const char *name)
{
   if (g.only_mask == 0)
      return 1;
   for (uint32_t i = 0; i < VKRAY_ONLY_COUNT; i++) {
      if (strcmp(name, vkray_only_names[i]) == 0)
         return (g.only_mask >> i) & 1u;
   }
   return 0;
}

/* 子测试 i（vkray_test_names 的下标）是否在 -only 选中的范围里，没给 -only 时都算选中。rq 组的
 * 十三项对应 -only 名字 rq，光追管线组的二十项对应 rtp，其余各项对应同名的 -only 名字。build 另在
 * 依赖它的项被选中时算选中：正常路径里这时 build 正常运行并写出自己的结果行 */
static int
test_selected(uint32_t i)
{
   if (g.only_mask == 0)
      return 1;
   if (i >= VKRAY_TESTS_SER_FIRST)
      return selected("ser");
   if (i >= VKRAY_TESTS_OMM_FIRST)
      return selected("omm");
   if (i >= VKRAY_TESTS_FIRST_RTP)
      return selected("rtp");
   if (i >= VKRAY_TESTS_FIRST_RQ && i < VKRAY_TESTS_FIRST_RQ + VKRAY_TESTS_RQ)
      return selected("rq");
   if (strcmp(vkray_test_names[i], "build") == 0 && (g.only_mask & VKRAY_ONLY_BUILD_BITS) != 0)
      return 1;
   return selected(vkray_test_names[i]);
}

/* 解析 -only 的逗号分隔列表；有不认的名字时回 0。缓冲按光追管线组二十项名字的全长开 */
static int
parse_only(const char *list, uint32_t *mask)
{
   char buf[512];
   char *ctx = NULL;
   *mask = 0;
   if (strlen(list) >= sizeof(buf))
      return 0;
   strcpy(buf, list);
   for (char *tok = strtok_s(buf, ",", &ctx); tok != NULL; tok = strtok_s(NULL, ",", &ctx)) {
      uint32_t i;
      for (i = 0; i < VKRAY_ONLY_COUNT; i++) {
         if (strcmp(tok, vkray_only_names[i]) == 0)
            break;
      }
      if (i < VKRAY_ONLY_COUNT) {
         *mask |= 1u << i;
         continue;
      }
      for (i = 0; i < (uint32_t)(sizeof(vkray_only_aliases) / sizeof(vkray_only_aliases[0])); i++)
         if (strcmp(tok, vkray_only_aliases[i].name) == 0)
            break;
      if (i == (uint32_t)(sizeof(vkray_only_aliases) / sizeof(vkray_only_aliases[0])))
         return 0;
      *mask |= 1u << vkray_only_aliases[i].bit;
   }
   return *mask != 0;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 公共辅助：调试回调、结束、VkResult 名字、失败与内存类型
 * ------------------------------------------------------------------------------------------------------------------ */
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)user;
   (void)types;
   if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
      if (sev < VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT && !g.verbose)
         return VK_FALSE;
      printf("VK_DEBUG %s [%s] %s\n",
             sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT     ? "ERROR"
             : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARN"
                                                                     : "INFO",
             data != NULL && data->pMessageIdName != NULL ? data->pMessageIdName : "-",
             data != NULL && data->pMessage != NULL ? data->pMessage : "");
      fflush(stdout);
   }
   return VK_FALSE;
}

static void cleanup(void);

static int
finish(int code)
{
   printf("RESULT pass=%d fail=%d skip=%d exit=%d device=\"%s\"\n", g.pass, g.fail, g.skip, code, g.dev_name);
   fflush(stdout);
   return code;
}

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
      R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_EVENT_SET) R(VK_EVENT_RESET) R(VK_INCOMPLETE)
      R(VK_ERROR_OUT_OF_HOST_MEMORY) R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED)
      R(VK_ERROR_DEVICE_LOST) R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_LAYER_NOT_PRESENT)
      R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT) R(VK_ERROR_INCOMPATIBLE_DRIVER)
      R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL)
      R(VK_ERROR_UNKNOWN) R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_SHADER_NV)
#undef R
      default: return "VK_RESULT_?";
   }
}

static void
fail_vk(const char *call, VkResult r)
{
   printf("ERROR: %s -> %s (%d) in step '%s'%s\n", call, vk_result_str(r), (int)r, g_step,
          r == VK_ERROR_DEVICE_LOST ? "  [GPU fault / job timeout / engine reset: check the GPU driver log]" : "");
   fflush(stdout);
   cleanup();
   exit(finish(strcmp(g_step, "vkCreateInstance") == 0 ? EXIT_INSTANCE : EXIT_VK_ERROR));
}

static void
fail_other(int code, const char *msg)
{
   printf("ERROR: %s (step '%s')\n", msg, g_step);
   fflush(stdout);
   cleanup();
   exit(finish(code));
}

#define VK_TRY(call)                                                                                               \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS)                                                                                        \
         fail_vk(#call, r_);                                                                                       \
   } while (0)

static double now_ms(void);

/* 分段用时：上一行判定行（第一行之前是 main 开始）的时刻。TEST 行末尾的 ms= 写两者之差，即从上一项
 * 判定到这一项判定之间的用时；第一行的 ms= 含装载 vulkan-1.dll、建 instance 与 device。各项共用同一个
 * instance 与 device，整次运行的用时按这一列拆到各项上，读者据此找出慢在哪一项。 */
static double g_test_t0;

static double
test_split_ms(void)
{
   const double t = now_ms();
   const double d = t - g_test_t0;
   g_test_t0 = t;
   return d;
}

/* 判断与跳过：一项一行 TEST，括号里写原因或取值，末尾写分段用时 ms=；同一原因反复出现时由调用方按
 * 次数汇总，不刷屏 */
static void
test_line(const char *test, int ok, const char *fmt, ...)
{
   char why[400];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(why, sizeof(why), fmt, ap);
   va_end(ap);
   if (ok) {
      g.pass++;
      printf("TEST %-14s PASS  (%s) ms=%.1f\n", test, why, test_split_ms());
   } else {
      g.fail++;
      printf("TEST %-14s FAIL  (%s) ms=%.1f\n", test, why, test_split_ms());
   }
   fflush(stdout);
}

static void
skip_line(const char *test, const char *fmt, ...)
{
   char why[400];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(why, sizeof(why), fmt, ap);
   va_end(ap);
   g.skip++;
   printf("TEST %-14s SKIP  (%s) ms=%.1f\n", test, why, test_split_ms());
   fflush(stdout);
}

/* 未选中的项：-omm/-ser 只运行两组时不写这一行、也不计 skip（rt12-vk 切片要求 skip=0）；
 * -only 的语义不变，仍逐项写 not_selected */
static void
skip_not_selected(const char *test)
{
   if (!g.quiet_unselected)
      skip_line(test, "reason=not_selected");
}

/* 设备一侧整组不可用（没有报 VK_KHR_acceleration_structure 的设备）时逐项记 SKIP：-only 选中的项
 * 写给出的原因，其余项照 -only 的约定写 not_selected，与设备可用时未选中的项相同 */
static void
skip_all(const char *reason)
{
   for (uint32_t i = 0; i < VKRAY_TESTS; i++) {
      if (test_selected(i))
         skip_line(vkray_test_names[i], "%s", reason);
      else
         skip_not_selected(vkray_test_names[i]);
   }
}

/* 毫秒计时：QueryPerformanceCounter */
static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER t;
   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t);
   return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static uint64_t
align_up(uint64_t v, uint64_t a)
{
   return a == 0 ? v : (v + a - 1u) / a * a;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 缓冲与结构
 * ------------------------------------------------------------------------------------------------------------------ */
static uint32_t
find_memtype(const VkMemoryRequirements *req, VkMemoryPropertyFlags must, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (int pass = 0; pass < 2; pass++) {
      const VkMemoryPropertyFlags need = pass == 0 ? (must | want) : must;
      for (uint32_t t = 0; t < mp.memoryTypeCount; t++)
         if ((req->memoryTypeBits & (1u << t)) != 0 && (mp.memoryTypes[t].propertyFlags & need) == need)
            return t;
   }
   return UINT32_MAX;
}

static void
buf_create(VKRAY_BUF *b, VkDeviceSize bytes, VkBufferUsageFlags usage, const char *what)
{
   memset(b, 0, sizeof(*b));
   if (bytes == 0)
      bytes = 4;
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &b->buf));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, b->buf, &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX) {
      printf("ERROR: no HOST_VISIBLE memory type for %s (%llu bytes)\n", what, (unsigned long long)bytes);
      fail_other(EXIT_NO_DEVICE, "no host visible memory type");
   }
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   b->coherent = (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &b->mem));
   VK_TRY(vkBindBufferMemory(g.dev, b->buf, b->mem, 0));
   VK_TRY(vkMapMemory(g.dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->map));
   VkBufferDeviceAddressInfo dbi;
   memset(&dbi, 0, sizeof(dbi));
   dbi.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
   dbi.buffer = b->buf;
   b->addr = vkGetBufferDeviceAddress(g.dev, &dbi);
}

static void
buf_destroy(VKRAY_BUF *b)
{
   if (b->buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, b->buf, NULL);
   if (b->map != NULL) {
      vkUnmapMemory(g.dev, b->mem);
      b->map = NULL;
   }
   if (b->mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, b->mem, NULL);
   memset(b, 0, sizeof(*b));
}

static void
buf_invalidate(VKRAY_BUF *b)
{
   if (b->coherent || b->mem == VK_NULL_HANDLE)
      return;
   VkMappedMemoryRange r;
   memset(&r, 0, sizeof(r));
   r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   r.memory = b->mem;
   r.offset = 0;
   r.size = VK_WHOLE_SIZE;
   (void)vkInvalidateMappedMemoryRanges(g.dev, 1, &r);
}

static void
buf_flush(VKRAY_BUF *b)
{
   if (b->coherent || b->mem == VK_NULL_HANDLE)
      return;
   VkMappedMemoryRange r;
   memset(&r, 0, sizeof(r));
   r.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   r.memory = b->mem;
   r.offset = 0;
   r.size = VK_WHOLE_SIZE;
   (void)vkFlushMappedMemoryRanges(g.dev, 1, &r);
}

/* 草稿地址：草稿缓冲按对齐上限多开 512 字节，这里按 minAccelerationStructureScratchOffsetAlignment
 * 把它的设备地址向上取整。驱动报 0 时按 1 算（规范允许不要求对齐） */
static VkDeviceAddress
scratch_addr(VKRAY_BUF *b, VkDeviceSize size)
{
   const uint64_t align = g.as_props.minAccelerationStructureScratchOffsetAlignment != 0
                             ? (uint64_t)g.as_props.minAccelerationStructureScratchOffsetAlignment
                             : 1u;
   if (b->addr == 0) {
      printf("ERROR: scratch buffer for %llu bytes has no device address\n", (unsigned long long)size);
      fail_other(EXIT_VK_ERROR, "scratch buffer has no device address");
   }
   return (VkDeviceAddress)align_up((uint64_t)b->addr, align);
}

static void
as_create(VKRAY_AS *a, VkAccelerationStructureTypeKHR type, VkDeviceSize size, const char *what)
{
   memset(a, 0, sizeof(*a));
   a->type = type;
   a->size = size;
   buf_create(&a->storage, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, what);
   VkAccelerationStructureCreateInfoKHR ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
   ci.buffer = a->storage.buf;
   ci.offset = 0;
   ci.size = size;
   ci.type = type;
   VK_TRY(vkCreateAccelerationStructureKHR(g.dev, &ci, NULL, &a->as));
   VkAccelerationStructureDeviceAddressInfoKHR ai;
   memset(&ai, 0, sizeof(ai));
   ai.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
   ai.accelerationStructure = a->as;
   a->addr = vkGetAccelerationStructureDeviceAddressKHR(g.dev, &ai);
}

static void
as_destroy(VKRAY_AS *a)
{
   if (a->as != VK_NULL_HANDLE)
      vkDestroyAccelerationStructureKHR(g.dev, a->as, NULL);
   buf_destroy(&a->storage);
   memset(a, 0, sizeof(*a));
}

/* 构建之后、拷贝与查询之前：加速结构写 → 读与写的屏障（照 CTS build 末尾的做法） */
static void
barrier_as_write_to_read(VkCommandBuffer cmd)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
   mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                        VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        0, 1, &mb, 0, NULL, 0, NULL);
}

/* 序列化写到设备地址上的缓冲，读回之前把这一次写（规范归在加速结构构建阶段）转到 HOST 阶段 */
static void
barrier_as_copy_to_host(VkCommandBuffer cmd)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                        VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 录制与提交
 * ------------------------------------------------------------------------------------------------------------------ */
static void
begin_record(void)
{
   VK_TRY(vkResetCommandBuffer(g.cmd, 0));
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   VK_TRY(vkBeginCommandBuffer(g.cmd, &bi));
}

/* 结束录制、提交并等 fence。超时打印当前步骤后终止进程（主线程可能卡在驱动调用里，不卸载 DLL） */
static void
submit_wait(const char *step)
{
   VK_TRY(vkEndCommandBuffer(g.cmd));
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   VK_TRY(vkResetFences(g.dev, 1, &g.fence));
   /* 进度行在提交之前写出并刷新：GPU 挂起、进程被终止时，最后一行 progress 指明卡在哪一次提交 */
   g_step = step;
   printf("VKRAY progress step=\"%s\" submit\n", step);
   fflush(stdout);
   const double t0 = now_ms();
   VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
   const VkResult r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   if (r == VK_TIMEOUT) {
      printf("TIMEOUT: %s: fence not signaled after %.0f ms (vkGetFenceStatus -> %s); exiting without cleanup\n", step,
             (double)g.timeout_ns / 1e6, vk_result_str(vkGetFenceStatus(g.dev, g.fence)));
      g.fail++;
      finish(EXIT_TIMEOUT);
      fflush(stdout);
      TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   }
   if (r != VK_SUCCESS)
      fail_vk("vkWaitForFences", r);
   VK_TRY(vkQueueWaitIdle(g.queue));
   printf("VKRAY progress step=\"%s\" done ms=%.3f\n", step, now_ms() - t0);
   fflush(stdout);
}

/* 一类查询：建一个临时查询池，重置、写属性，提交后读回 count 个 64 位结果 */
static void
as_query_props(uint32_t count, const VkAccelerationStructureKHR *as, VkQueryType type, uint64_t *out,
               const char *what)
{
   VkQueryPoolCreateInfo qci;
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qci.queryType = type;
   qci.queryCount = count;
   VkQueryPool pool = VK_NULL_HANDLE;
   VK_TRY(vkCreateQueryPool(g.dev, &qci, NULL, &pool));
   begin_record();
   vkCmdResetQueryPool(g.cmd, pool, 0, count);
   vkCmdWriteAccelerationStructuresPropertiesKHR(g.cmd, count, as, type, pool, 0);
   submit_wait(what);
   VK_TRY(vkGetQueryPoolResults(g.dev, pool, 0, count, (size_t)count * sizeof(uint64_t), out, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
   vkDestroyQueryPool(g.dev, pool, NULL);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 场景：顶点、AABB、实例与三份结构
 * ------------------------------------------------------------------------------------------------------------------ */
/* 底层结构 0 的两个三角形：屏幕上 x 向右、y 向上，都在 z = 0 平面；按规范的正面约定两者都是背面 */
static const float vkray_tri_verts[6][3] = {
   { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
   { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
};

/* 底层结构 1 的一个 AABB（物体空间） */
static const float vkray_box_min[3] = { 0.25f, 0.25f, -0.25f };
static const float vkray_box_max[3] = { 0.75f, 0.75f, 0.25f };

/* 顶层结构的 4 个实例：InstanceID、实例掩码、底层结构号、缩放、平移。缩放为 s 的实例里，
 * 物体空间 = (世界 - 平移) / s。实例标志全为 0 */
static const struct {
   uint32_t id;
   uint32_t mask;
   uint32_t blas;
   float scale;
   float tx, ty, tz;
} vkray_inst_table[VKRAY_INSTANCES] = {
   { 10u, 0x01u, 0u, 1.0f, 0.0f, 0.0f, 5.0f },
   { 11u, 0x02u, 0u, 2.0f, 2.0f, 0.0f, 6.0f },
   { 12u, 0x01u, 1u, 1.0f, 0.0f, 2.0f, 4.0f },
   { 13u, 0x04u, 0u, 0.5f, 0.0f, 0.0f, 3.0f },
};

/* 一份实例描述 VkAccelerationStructureInstanceKHR：变换矩阵按行主序，物体空间 = 世界空间的点乘它的逆
 * （只有缩放与平移时就是 (世界 - 平移) / 缩放）；InstanceID 写进 instanceCustomIndex；
 * sbt_off 写进 instanceShaderBindingTableRecordOffset（光追管线组的实例 12 为 2） */
static void
inst_set(VkAccelerationStructureInstanceKHR *inst, uint32_t id, uint32_t mask, uint32_t sbt_off, float scale,
         float tx, float ty, float tz, VkDeviceAddress blas)
{
   memset(inst, 0, sizeof(*inst));
   inst->transform.matrix[0][0] = scale;
   inst->transform.matrix[1][1] = scale;
   inst->transform.matrix[2][2] = scale;
   inst->transform.matrix[0][3] = tx;
   inst->transform.matrix[1][3] = ty;
   inst->transform.matrix[2][3] = tz;
   inst->instanceCustomIndex = id & 0xffffffu;
   inst->mask = (uint8_t)mask;
   inst->instanceShaderBindingTableRecordOffset = sbt_off & 0xffffffu;
   inst->flags = 0;
   inst->accelerationStructureReference = blas;
}

/* 场景的三块输入缓冲按叶数上限开：三角形与 AABB 每个叶占 1 个，实例每个叶占 1 个 64 字节的记录。
 * sizes 子测试按任意叶数调用时输入缓冲都足够大，交给驱动的只是 maxPrimitiveCount 与地址 */
static void
scene_create(void)
{
   VKRAY_SCENE *s = &g.scene;
   const VkBufferUsageFlags input = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   buf_create(&s->vtx, (VkDeviceSize)VKRAY_MAX_LEAVES * 3u * 3u * sizeof(float), input, "scene vertices");
   buf_create(&s->aabb, (VkDeviceSize)VKRAY_MAX_LEAVES * 24u, input, "scene aabbs");
   buf_create(&s->inst, (VkDeviceSize)VKRAY_MAX_LEAVES * sizeof(VkAccelerationStructureInstanceKHR), input,
              "scene instances");
   float *v = (float *)s->vtx.map;
   for (uint32_t i = 0; i < VKRAY_MAX_LEAVES; i++) {
      v[i * 9u + 0u] = 0.0f;
      v[i * 9u + 1u] = 0.0f;
      v[i * 9u + 2u] = 0.0f;
      v[i * 9u + 3u] = 1.0f;
      v[i * 9u + 4u] = 0.0f;
      v[i * 9u + 5u] = 0.0f;
      v[i * 9u + 6u] = 0.0f;
      v[i * 9u + 7u] = 1.0f;
      v[i * 9u + 8u] = 0.0f;
   }
   memcpy(v, vkray_tri_verts, sizeof(vkray_tri_verts));
   VkAabbPositionsKHR *boxes = (VkAabbPositionsKHR *)s->aabb.map;
   for (uint32_t i = 0; i < VKRAY_MAX_LEAVES; i++) {
      boxes[i].minX = vkray_box_min[0];
      boxes[i].minY = vkray_box_min[1];
      boxes[i].minZ = vkray_box_min[2];
      boxes[i].maxX = vkray_box_max[0];
      boxes[i].maxY = vkray_box_max[1];
      boxes[i].maxZ = vkray_box_max[2];
   }
   VkAccelerationStructureInstanceKHR *inst = (VkAccelerationStructureInstanceKHR *)s->inst.map;
   for (uint32_t i = 0; i < VKRAY_MAX_LEAVES; i++)
      inst_set(&inst[i], 0u, 0xffu, 0u, 1.0f, 0.0f, 0.0f, 0.0f, 0u);
   memset(&s->sizes_blas0, 0, sizeof(s->sizes_blas0));
   memset(&s->sizes_blas1, 0, sizeof(s->sizes_blas1));
   memset(&s->sizes_tlas, 0, sizeof(s->sizes_tlas));
}

/* 两份底层结构的设备地址已知之后把场景的 4 个实例写进去（顶层结构按它构建） */
static void
scene_fill_instances(void)
{
   VkAccelerationStructureInstanceKHR *inst = (VkAccelerationStructureInstanceKHR *)g.scene.inst.map;
   VkDeviceAddress blas[2];
   blas[0] = g.scene.blas0.addr;
   blas[1] = g.scene.blas1.addr;
   for (uint32_t i = 0; i < VKRAY_INSTANCES; i++)
      inst_set(&inst[i], vkray_inst_table[i].id, vkray_inst_table[i].mask, 0u, vkray_inst_table[i].scale,
               vkray_inst_table[i].tx, vkray_inst_table[i].ty, vkray_inst_table[i].tz,
               blas[vkray_inst_table[i].blas]);
   buf_flush(&g.scene.inst);
}

static void
scene_destroy(void)
{
   VKRAY_SCENE *s = &g.scene;
   as_destroy(&s->tlas_deser);
   as_destroy(&s->tlas_compact);
   as_destroy(&s->blas0_copy);
   as_destroy(&s->tlas);
   as_destroy(&s->blas1);
   as_destroy(&s->blas0);
   for (int i = 0; i < VKRAY_SCRATCHES; i++)
      buf_destroy(&s->scratch[i]);
   buf_destroy(&s->vtx);
   buf_destroy(&s->aabb);
   buf_destroy(&s->inst);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 几何描述
 * ------------------------------------------------------------------------------------------------------------------ */
static void
geom_triangles(VkAccelerationStructureGeometryKHR *g, VkDeviceAddress vtx, uint32_t max_vertex,
               VkGeometryFlagsKHR flags)
{
   memset(g, 0, sizeof(*g));
   g->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
   g->geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
   g->flags = flags;
   g->geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
   g->geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
   g->geometry.triangles.vertexData.deviceAddress = vtx;
   g->geometry.triangles.vertexStride = 3u * sizeof(float);
   g->geometry.triangles.maxVertex = max_vertex;
   g->geometry.triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
   g->geometry.triangles.indexData.deviceAddress = 0;
   g->geometry.triangles.transformData.deviceAddress = 0;
}

static void
geom_aabbs(VkAccelerationStructureGeometryKHR *g, VkDeviceAddress aabb, VkGeometryFlagsKHR flags)
{
   memset(g, 0, sizeof(*g));
   g->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
   g->geometryType = VK_GEOMETRY_TYPE_AABBS_KHR;
   g->flags = flags;
   g->geometry.aabbs.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR;
   g->geometry.aabbs.data.deviceAddress = aabb;
   g->geometry.aabbs.stride = 24u;
}

static void
geom_instances(VkAccelerationStructureGeometryKHR *g, VkDeviceAddress inst, VkGeometryFlagsKHR flags)
{
   memset(g, 0, sizeof(*g));
   g->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
   g->geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
   g->flags = flags;
   g->geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
   g->geometry.instances.arrayOfPointers = VK_FALSE;
   g->geometry.instances.data.deviceAddress = inst;
}

static void
build_sizes(VkAccelerationStructureBuildGeometryInfoKHR *info, const uint32_t *max_primitives,
            VkAccelerationStructureBuildSizesInfoKHR *out)
{
   memset(out, 0, sizeof(*out));
   out->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
   vkGetAccelerationStructureBuildSizesKHR(g.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, info,
                                          max_primitives, out);
}

/* 把一份构建录进当前命令缓冲。src 为空时是 BUILD，否则是 UPDATE（原地更新时 src 与 dst 相同）。
 * 构建完成之后立刻插一条加速结构写 → 读的屏障，后续的拷贝与查询不必自己再插 */
static void
record_build(VKRAY_AS *dst, const VKRAY_AS *src, VkBuildAccelerationStructureFlagsKHR flags,
             const VkAccelerationStructureGeometryKHR *geoms, uint32_t geom_count,
             const VkAccelerationStructureBuildRangeInfoKHR *ranges, VkDeviceAddress scratch)
{
   VkAccelerationStructureBuildGeometryInfoKHR info;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info.type = dst->type;
   info.flags = flags;
   info.mode = src != NULL ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR
                           : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
   info.srcAccelerationStructure = src != NULL ? src->as : VK_NULL_HANDLE;
   info.dstAccelerationStructure = dst->as;
   info.geometryCount = geom_count;
   info.pGeometries = geoms;
   info.ppGeometries = NULL;
   info.scratchData.deviceAddress = scratch;
   const VkAccelerationStructureBuildRangeInfoKHR *range_ptr = ranges;
   vkCmdBuildAccelerationStructuresKHR(g.cmd, 1, &info, &range_ptr);
   barrier_as_write_to_read(g.cmd);
}

/* 性能用例（-perf）：场景、计时与用例表。放在这里因为要用上面全部公共辅助（缓冲、结构、草稿地址、
 * 预建大小查询、属性查询与判定行）；程序不给 -perf 时不运行它 */
#include "vkray_perf.h"

/* ------------------------------------------------------------------------------------------------------------------
 * 子测试：caps、sizes
 * ------------------------------------------------------------------------------------------------------------------ */
static void
uuid_str(const uint8_t u[16], char out[33])
{
   for (int i = 0; i < 16; i++)
      snprintf(&out[i * 2], 3u, "%02x", (unsigned)u[i]);
   out[32] = '\0';
}

/* 扩展表在选设备时枚举过，这里打印四项、两个扩展的特性、属性与驱动 UUID。
 * 判据：两个特性为真，三个上限等于 D3D12 的三个上限（2^24、2^24、2^29，本驱动在扩展回答里取这三个值） */
static int
run_caps(void)
{
   char drv_uuid[33];
   uuid_str(g.id_props.driverUUID, drv_uuid);
   printf("VKRAY caps extension VK_KHR_acceleration_structure=%s VK_KHR_ray_query=%s "
          "VK_KHR_deferred_host_operations=%s VK_KHR_ray_tracing_maintenance1=%s\n",
          g.ext_as ? "present" : "missing", g.ext_rq ? "present" : "missing",
          g.ext_dho ? "present" : "missing", g.ext_maint1 ? "present" : "missing");
   printf("VKRAY caps features accelerationStructure=%u captureReplay=%u indirectBuild=%u hostCommands=%u "
          "descriptorBindingAccelerationStructureUpdateAfterBind=%u\n",
          (unsigned)g.as_feat.accelerationStructure, (unsigned)g.as_feat.accelerationStructureCaptureReplay,
          (unsigned)g.as_feat.accelerationStructureIndirectBuild, (unsigned)g.as_feat.accelerationStructureHostCommands,
          (unsigned)g.as_feat.descriptorBindingAccelerationStructureUpdateAfterBind);
   printf("VKRAY caps features rayQuery=%u rayTracingMaintenance1=%u rayTracingPipelineTraceRaysIndirect2=%u "
          "bufferDeviceAddress=%u\n",
          (unsigned)g.rq_feat.rayQuery, (unsigned)g.rt1_feat.rayTracingMaintenance1,
          (unsigned)g.rt1_feat.rayTracingPipelineTraceRaysIndirect2, (unsigned)g.v12_feat.bufferDeviceAddress);
   printf("VKRAY caps properties maxGeometryCount=%llu maxInstanceCount=%llu maxPrimitiveCount=%llu "
          "minAccelerationStructureScratchOffsetAlignment=%u\n",
          (unsigned long long)g.as_props.maxGeometryCount, (unsigned long long)g.as_props.maxInstanceCount,
          (unsigned long long)g.as_props.maxPrimitiveCount,
          (unsigned)g.as_props.minAccelerationStructureScratchOffsetAlignment);
   printf("VKRAY caps properties maxPerStageDescriptorAccelerationStructures=%u "
          "maxPerStageDescriptorUpdateAfterBindAccelerationStructures=%u "
          "maxDescriptorSetAccelerationStructures=%u maxDescriptorSetUpdateAfterBindAccelerationStructures=%u\n",
          (unsigned)g.as_props.maxPerStageDescriptorAccelerationStructures,
          (unsigned)g.as_props.maxPerStageDescriptorUpdateAfterBindAccelerationStructures,
          (unsigned)g.as_props.maxDescriptorSetAccelerationStructures,
          (unsigned)g.as_props.maxDescriptorSetUpdateAfterBindAccelerationStructures);
   printf("VKRAY caps device driverUUID=%s deviceLUIDValid=%u\n", drv_uuid, (unsigned)g.id_props.deviceLUIDValid);

   const int ok = g.as_feat.accelerationStructure == VK_TRUE && g.rq_feat.rayQuery == VK_TRUE &&
                  g.as_props.maxGeometryCount == (1ull << 24) &&
                  g.as_props.maxInstanceCount == (1ull << 24) &&
                  g.as_props.maxPrimitiveCount == (1ull << 29);
   test_line("caps", ok, "accelerationStructure=%u rayQuery=%u limits %llu/%llu/%llu (expect 2^24/2^24/2^29)",
             (unsigned)g.as_feat.accelerationStructure, (unsigned)g.rq_feat.rayQuery,
             (unsigned long long)g.as_props.maxGeometryCount, (unsigned long long)g.as_props.maxInstanceCount,
             (unsigned long long)g.as_props.maxPrimitiveCount);
   return ok;
}

/* sizes 的期望值：按规范算式推出的布局，三类几何 × 七个叶数。
 * 这个布局由本驱动的 BVH 格式决定（头部 112 字节、底层结构另有每份几何 16 字节的几何表、父链接、
 * 四叉 box32），只在 -strict 时判 */
static const uint32_t vkray_leaf_counts[VKRAY_LEAF_COUNTS] = { 1u, 2u, 3u, 4u, 7u, 100u, 1000u };
static const char *const vkray_geom_names[VKRAY_GEOM_KINDS] = { "triangles", "aabbs", "instances" };
static const uint64_t vkray_expect_size[VKRAY_GEOM_KINDS][VKRAY_LEAF_COUNTS] = {
   /* triangles */ { 384u, 576u, 768u, 832u, 1344u, 16064u, 158848u },
   /* aabbs */ { 384u, 576u, 768u, 832u, 1344u, 16064u, 158848u },
   /* instances */ { 384u, 704u, 960u, 1088u, 1792u, 22848u, 226880u },
};

/* 三类几何 × 七个叶数。三角形按 3 顶点/叶给地址与 maxVertex，AABB 与实例按 1 个输入/叶；
 * 输入缓冲按 1000 叶开好，驱动只读 maxPrimitiveCount 与地址，不读数据 */
static void
run_sizes(void)
{
   uint32_t checked = 0, mismatches = 0;
   for (uint32_t k = 0; k < VKRAY_GEOM_KINDS; k++) {
      for (uint32_t j = 0; j < VKRAY_LEAF_COUNTS; j++) {
         const uint32_t leaves = vkray_leaf_counts[j];
         VkAccelerationStructureGeometryKHR geom;
         VkAccelerationStructureBuildGeometryInfoKHR info;
         memset(&info, 0, sizeof(info));
         info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
         info.type = k == 2u ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                             : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
         info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
         info.geometryCount = 1;
         if (k == 0u)
            geom_triangles(&geom, g.scene.vtx.addr, leaves * 3u - 1u, 0);
         else if (k == 1u)
            geom_aabbs(&geom, g.scene.aabb.addr, 0);
         else
            geom_instances(&geom, g.scene.inst.addr, 0);
         info.pGeometries = &geom;
         VkAccelerationStructureBuildSizesInfoKHR sz;
         build_sizes(&info, &leaves, &sz);
         const uint64_t expect = vkray_expect_size[k][j];
         const int match = sz.accelerationStructureSize == (VkDeviceSize)expect;
         if (g.strict) {
            checked++;
            if (!match)
               mismatches++;
         }
         printf("VKRAY sizes geom=%-9s leaves=%-4u size=%-8llu scratch=%-8llu update=%-8llu%s\n",
                vkray_geom_names[k], leaves, (unsigned long long)sz.accelerationStructureSize,
                (unsigned long long)sz.buildScratchSize, (unsigned long long)sz.updateScratchSize,
                g.strict ? (match ? " expect=ok" : " expect=mismatch") : "");
         if (g.strict && !match)
            printf("VKRAY sizes mismatch geom=%s leaves=%u got=%llu expect=%llu\n", vkray_geom_names[k], leaves,
                   (unsigned long long)sz.accelerationStructureSize, (unsigned long long)expect);
      }
   }
   if (g.strict)
      test_line("sizes", mismatches == 0, "%u of %u accelerationStructureSize values match the reference",
                checked - mismatches, checked);
   else
      test_line("sizes", 1, "printed 21 values without judging (give -strict to compare with the reference)");
}

/* ------------------------------------------------------------------------------------------------------------------
 * 子测试：build
 * ------------------------------------------------------------------------------------------------------------------ */
/* 场景的三份结构：底层结构 0 两份三角形几何（几何 0 带 OPAQUE）、底层结构 1 一个 AABB、顶层 4 个实例。
 * 两份底层结构带 ALLOW_COMPACTION 与 ALLOW_UPDATE，顶层带 ALLOW_COMPACTION。每份结构一块草稿缓冲 */
static int
run_build(void)
{
   VKRAY_SCENE *s = &g.scene;
   VkAccelerationStructureGeometryKHR b0_geom[2];
   VkAccelerationStructureBuildRangeInfoKHR b0_range[2];
   VkAccelerationStructureGeometryKHR b1_geom[1];
   VkAccelerationStructureBuildRangeInfoKHR b1_range[1];
   VkAccelerationStructureGeometryKHR tl_geom[1];
   VkAccelerationStructureBuildRangeInfoKHR tl_range[1];
   const VkBuildAccelerationStructureFlagsKHR blas_flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
   const VkBuildAccelerationStructureFlagsKHR tlas_flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;

   geom_triangles(&b0_geom[0], s->vtx.addr, 2u, VK_GEOMETRY_OPAQUE_BIT_KHR);
   geom_triangles(&b0_geom[1], s->vtx.addr + 3u * 3u * sizeof(float), 2u, 0);
   memset(b0_range, 0, sizeof(b0_range));
   b0_range[0].primitiveCount = 1u;
   b0_range[1].primitiveCount = 1u;
   geom_aabbs(&b1_geom[0], s->aabb.addr, 0);
   memset(b1_range, 0, sizeof(b1_range));
   b1_range[0].primitiveCount = 1u;
   geom_instances(&tl_geom[0], s->inst.addr, 0);
   memset(tl_range, 0, sizeof(tl_range));
   tl_range[0].primitiveCount = VKRAY_INSTANCES;

   VkAccelerationStructureBuildGeometryInfoKHR info;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;

   const uint32_t b0_max[2] = { 1u, 1u };
   const uint32_t b1_max[1] = { 1u };
   const uint32_t tl_max[1] = { VKRAY_INSTANCES };
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
   info.flags = blas_flags;
   info.geometryCount = 2u;
   info.pGeometries = b0_geom;
   build_sizes(&info, b0_max, &s->sizes_blas0);
   info.geometryCount = 1u;
   info.pGeometries = b1_geom;
   build_sizes(&info, b1_max, &s->sizes_blas1);
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
   info.flags = tlas_flags;
   info.pGeometries = tl_geom;
   build_sizes(&info, tl_max, &s->sizes_tlas);

   printf("VKRAY build prebuild structure=BLAS0 size=%llu scratch=%llu update_scratch=%llu\n",
          (unsigned long long)s->sizes_blas0.accelerationStructureSize,
          (unsigned long long)s->sizes_blas0.buildScratchSize,
          (unsigned long long)s->sizes_blas0.updateScratchSize);
   printf("VKRAY build prebuild structure=BLAS1 size=%llu scratch=%llu update_scratch=%llu\n",
          (unsigned long long)s->sizes_blas1.accelerationStructureSize,
          (unsigned long long)s->sizes_blas1.buildScratchSize,
          (unsigned long long)s->sizes_blas1.updateScratchSize);
   printf("VKRAY build prebuild structure=TLAS size=%llu scratch=%llu update_scratch=%llu\n",
          (unsigned long long)s->sizes_tlas.accelerationStructureSize,
          (unsigned long long)s->sizes_tlas.buildScratchSize,
          (unsigned long long)s->sizes_tlas.updateScratchSize);

   as_create(&s->blas0, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
             s->sizes_blas0.accelerationStructureSize, "BLAS0 storage");
   as_create(&s->blas1, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
             s->sizes_blas1.accelerationStructureSize, "BLAS1 storage");
   as_create(&s->tlas, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, s->sizes_tlas.accelerationStructureSize,
             "TLAS storage");
   buf_create(&s->scratch[VKRAY_SCR_BUILD0], s->sizes_blas0.buildScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "BLAS0 scratch");
   buf_create(&s->scratch[VKRAY_SCR_BUILD1], s->sizes_blas1.buildScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "BLAS1 scratch");
   buf_create(&s->scratch[VKRAY_SCR_BUILD_TLAS], s->sizes_tlas.buildScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "TLAS scratch");
   scene_fill_instances();

   /* -split 时三份结构各自一次提交，GPU 挂起时最后一行 progress 指明是哪一份结构的构建 */
   begin_record();
   record_build(&s->blas0, NULL, blas_flags, b0_geom, 2u, b0_range,
                scratch_addr(&s->scratch[VKRAY_SCR_BUILD0], s->sizes_blas0.buildScratchSize));
   if (g.split_build) {
      submit_wait("build BLAS0 (2 triangle geometries, 1 primitive each)");
      begin_record();
   }
   record_build(&s->blas1, NULL, blas_flags, b1_geom, 1u, b1_range,
                scratch_addr(&s->scratch[VKRAY_SCR_BUILD1], s->sizes_blas1.buildScratchSize));
   if (g.split_build) {
      submit_wait("build BLAS1 (1 AABB)");
      begin_record();
   }
   record_build(&s->tlas, NULL, tlas_flags, tl_geom, 1u, tl_range,
                scratch_addr(&s->scratch[VKRAY_SCR_BUILD_TLAS], s->sizes_tlas.buildScratchSize));
   submit_wait(g.split_build ? "build TLAS (4 instances)" : "build three structures");

   printf("VKRAY build structure=BLAS0 address=0x%llx bytes=%llu\n", (unsigned long long)s->blas0.addr,
          (unsigned long long)s->blas0.size);
   printf("VKRAY build structure=BLAS1 address=0x%llx bytes=%llu\n", (unsigned long long)s->blas1.addr,
          (unsigned long long)s->blas1.size);
   printf("VKRAY build structure=TLAS address=0x%llx bytes=%llu\n", (unsigned long long)s->tlas.addr,
          (unsigned long long)s->tlas.size);
   const int usable = s->blas0.addr != 0 && s->blas1.addr != 0 && s->tlas.addr != 0;

   int ok = usable;
   if (g.rt1_feat.rayTracingMaintenance1 == VK_TRUE) {
      const VkAccelerationStructureKHR hs[3] = { s->blas0.as, s->blas1.as, s->tlas.as };
      uint64_t cur[3] = { 0, 0, 0 };
      as_query_props(3, hs, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR, cur,
                     "query current size after build");
      printf("VKRAY build current structure=BLAS0 bytes=%llu prebuild=%llu\n", (unsigned long long)cur[0],
             (unsigned long long)s->sizes_blas0.accelerationStructureSize);
      printf("VKRAY build current structure=BLAS1 bytes=%llu prebuild=%llu\n", (unsigned long long)cur[1],
             (unsigned long long)s->sizes_blas1.accelerationStructureSize);
      printf("VKRAY build current structure=TLAS bytes=%llu prebuild=%llu\n", (unsigned long long)cur[2],
             (unsigned long long)s->sizes_tlas.accelerationStructureSize);
      /* 当前字节数是结构实际占用的字节数，不大于预建大小即可（依据见文件头 build 一项） */
      ok = ok && cur[0] != 0 && cur[0] <= s->sizes_blas0.accelerationStructureSize &&
           cur[1] != 0 && cur[1] <= s->sizes_blas1.accelerationStructureSize &&
           cur[2] != 0 && cur[2] <= s->sizes_tlas.accelerationStructureSize;
      s->blas0_current = cur[0];
      test_line("build", ok, "three structures built; current bytes are non-zero and not above the prebuild sizes");
   } else {
      printf("VKRAY build skip type=VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR "
             "reason=rayTracingMaintenance1=false\n");
      test_line("build", ok, "three structures built; current size not queried (no rayTracingMaintenance1)");
   }
   return usable;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 子测试：compact、serialize
 * ------------------------------------------------------------------------------------------------------------------ */
static uint64_t
load_u64(const uint8_t *p)
{
   uint64_t v;
   memcpy(&v, p, sizeof(v));
   return v;
}

/* 顶层结构的压缩：查压缩后大小，按该大小建一份结构，把原结构拷进去。判压缩后大小不大于原大小，
 * 有 rayTracingMaintenance1 时另判副本的当前字节数不大于压缩后大小 */
static void
run_compact(void)
{
   VKRAY_SCENE *s = &g.scene;
   uint64_t comp = 0;
   const VkAccelerationStructureKHR tlas = s->tlas.as;
   as_query_props(1, &tlas, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, &comp, "query compacted size");
   printf("VKRAY compact structure=TLAS compacted=%llu source_bytes=%llu\n", (unsigned long long)comp,
          (unsigned long long)s->tlas.size);
   if (comp == 0) {
      printf("ERROR: compacted size is 0 (VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR returned 0)\n");
      test_line("compact", 0, "compacted size is 0 for a structure built with ALLOW_COMPACTION");
      return;
   }
   as_create(&s->tlas_compact, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, (VkDeviceSize)comp,
             "TLAS compacted");
   begin_record();
   VkCopyAccelerationStructureInfoKHR ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR;
   ci.src = s->tlas.as;
   ci.dst = s->tlas_compact.as;
   ci.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR;
   vkCmdCopyAccelerationStructureKHR(g.cmd, &ci);
   barrier_as_write_to_read(g.cmd);
   submit_wait("compact copy");

   int ok = comp <= (uint64_t)s->tlas.size && s->tlas_compact.addr != 0;
   if (g.rt1_feat.rayTracingMaintenance1 == VK_TRUE) {
      const VkAccelerationStructureKHR h = s->tlas_compact.as;
      uint64_t cur = 0;
      as_query_props(1, &h, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR, &cur, "query compacted current size");
      printf("VKRAY compact copy current=%llu compacted=%llu\n", (unsigned long long)cur, (unsigned long long)comp);
      ok = ok && cur <= comp;
      test_line("compact", ok, "compacted %llu <= source %llu, copy current %llu <= compacted", (unsigned long long)comp,
                (unsigned long long)s->tlas.size, (unsigned long long)cur);
   } else {
      printf("VKRAY compact skip type=VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR "
             "reason=rayTracingMaintenance1=false\n");
      test_line("compact", ok, "compacted %llu <= source %llu; copy current not queried",
                (unsigned long long)comp, (unsigned long long)s->tlas.size);
   }
}

/* 顶层结构的序列化往返：查到序列化大小，拷进主机可见缓冲，读回 56 字节的头，再按头里的反序列化
 * 大小建一份新结构并反序列化。头的布局与 参照表同字段相同：驱动 UUID @0、兼容数据 @16、
 * 总大小 @32、反序列化大小 @40、（顶层结构）底层指针个数 @48。串行化数据里实例引用的底层地址就是
 * 现有两份底层结构的地址，反序列化前不必改写 */
static void
run_serialize(void)
{
   VKRAY_SCENE *s = &g.scene;
   uint64_t ser = 0;
   const VkAccelerationStructureKHR tlas = s->tlas.as;
   as_query_props(1, &tlas, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR, &ser,
                  "query serialization size");
   printf("VKRAY serialize structure=TLAS serialization_size=%llu\n", (unsigned long long)ser);
   if (ser < VKRAY_SERIAL_HEADER) {
      test_line("serialize", 0, "serialization size %llu is smaller than the %u-byte header",
                (unsigned long long)ser, (unsigned)VKRAY_SERIAL_HEADER);
      return;
   }
   const VkDeviceSize bytes = (VkDeviceSize)(ser > VKRAY_SERIAL_CAP ? ser : VKRAY_SERIAL_CAP);
   VKRAY_BUF serial;
   buf_create(&serial, bytes,
              VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "serialized TLAS");
   memset(serial.map, 0xCD, (size_t)bytes);
   buf_flush(&serial);
   begin_record();
   VkCopyAccelerationStructureToMemoryInfoKHR ci;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_TO_MEMORY_INFO_KHR;
   ci.src = s->tlas.as;
   ci.dst.deviceAddress = serial.addr;
   ci.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_SERIALIZE_KHR;
   vkCmdCopyAccelerationStructureToMemoryKHR(g.cmd, &ci);
   barrier_as_copy_to_host(g.cmd);
   submit_wait("serialize TLAS");
   buf_invalidate(&serial);

   const uint8_t *hdr = (const uint8_t *)serial.map;
   const uint64_t hdr_serial = load_u64(hdr + 32);
   const uint64_t hdr_deser = load_u64(hdr + 40);
   const uint64_t hdr_count = load_u64(hdr + 48);
   char drv_uuid[33], hdr_uuid[33];
   uuid_str(g.id_props.driverUUID, drv_uuid);
   uuid_str(hdr, hdr_uuid);
   printf("VKRAY serialize header driver_uuid=%s device_driver_uuid=%s serialization_size=%llu "
          "deserialized_size=%llu bottom_level_pointers=%llu\n",
          hdr_uuid, drv_uuid, (unsigned long long)hdr_serial, (unsigned long long)hdr_deser,
          (unsigned long long)hdr_count);

   const int uuid_ok = memcmp(hdr, g.id_props.driverUUID, 16u) == 0;
   int ok = uuid_ok && hdr_serial == ser && hdr_count == VKRAY_INSTANCES;
   if (hdr_deser < 256u) {
      printf("ERROR: serialized header deserialized size is %llu (expected at least 256)\n",
             (unsigned long long)hdr_deser);
      test_line("serialize", 0, "header deserialized size %llu is too small to create a structure",
                (unsigned long long)hdr_deser);
      buf_destroy(&serial);
      return;
   }
   as_create(&s->tlas_deser, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, (VkDeviceSize)hdr_deser,
             "TLAS deserialized");
   begin_record();
   VkCopyMemoryToAccelerationStructureInfoKHR dmi;
   memset(&dmi, 0, sizeof(dmi));
   dmi.sType = VK_STRUCTURE_TYPE_COPY_MEMORY_TO_ACCELERATION_STRUCTURE_INFO_KHR;
   dmi.src.deviceAddress = serial.addr;
   dmi.dst = s->tlas_deser.as;
   dmi.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_DESERIALIZE_KHR;
   vkCmdCopyMemoryToAccelerationStructureKHR(g.cmd, &dmi);
   barrier_as_write_to_read(g.cmd);
   submit_wait("deserialize TLAS");
   printf("VKRAY serialize deserialized address=0x%llx bytes=%llu\n",
          (unsigned long long)s->tlas_deser.addr, (unsigned long long)s->tlas_deser.size);
   ok = ok && s->tlas_deser.addr != 0;
   test_line("serialize", ok,
             "driver UUID %s, header size %llu == queried %llu, %llu bottom-level pointers, deserialized bytes %llu",
             uuid_ok ? "matches" : "differs", (unsigned long long)hdr_serial, (unsigned long long)ser,
             (unsigned long long)hdr_count, (unsigned long long)hdr_deser);
   buf_destroy(&serial);
}

/* 底层结构 0 的两个三角形整体沿 z 平移 +1，先原地更新（源等于目标），再以更新后的结构为源异地更新
 * 到一份同样大小的副本。判两次提交都不移除设备；有 rayTracingMaintenance1 时另判当前字节数不变 */
static void
run_update(void)
{
   VKRAY_SCENE *s = &g.scene;
   const VkBuildAccelerationStructureFlagsKHR flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
   VkAccelerationStructureGeometryKHR geom[2];
   VkAccelerationStructureBuildRangeInfoKHR range[2];
   geom_triangles(&geom[0], s->vtx.addr, 2u, VK_GEOMETRY_OPAQUE_BIT_KHR);
   geom_triangles(&geom[1], s->vtx.addr + 3u * 3u * sizeof(float), 2u, 0);
   memset(range, 0, sizeof(range));
   range[0].primitiveCount = 1u;
   range[1].primitiveCount = 1u;

   float *v = (float *)s->vtx.map;
   for (uint32_t i = 0; i < 6u; i++)
      v[i * 3u + 2u] += 1.0f;
   buf_flush(&s->vtx);
   printf("VKRAY update vertices z += 1 for BLAS0\n");

   buf_create(&s->scratch[VKRAY_SCR_UPDATE0], s->sizes_blas0.updateScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "BLAS0 update scratch (in place)");
   buf_create(&s->scratch[VKRAY_SCR_UPDATE1], s->sizes_blas0.updateScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "BLAS0 update scratch (out of place)");
   as_create(&s->blas0_copy, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
             s->sizes_blas0.accelerationStructureSize, "BLAS0 update copy");

   begin_record();
   record_build(&s->blas0, &s->blas0, flags, geom, 2u, range,
                scratch_addr(&s->scratch[VKRAY_SCR_UPDATE0], s->sizes_blas0.updateScratchSize));
   submit_wait("update BLAS0 in place");
   printf("VKRAY update structure=BLAS0 mode=in_place done\n");

   begin_record();
   record_build(&s->blas0_copy, &s->blas0, flags, geom, 2u, range,
                scratch_addr(&s->scratch[VKRAY_SCR_UPDATE1], s->sizes_blas0.updateScratchSize));
   submit_wait("update BLAS0 out of place");
   printf("VKRAY update structure=BLAS0 target=copy mode=out_of_place done address=0x%llx\n",
          (unsigned long long)s->blas0_copy.addr);

   int ok = s->blas0.addr != 0 && s->blas0_copy.addr != 0;
   if (g.rt1_feat.rayTracingMaintenance1 == VK_TRUE) {
      const VkAccelerationStructureKHR hs[2] = { s->blas0.as, s->blas0_copy.as };
      uint64_t cur[2] = { 0, 0 };
      as_query_props(2, hs, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR, cur, "query size after update");
      printf("VKRAY update current structure=BLAS0 bytes=%llu after_build=%llu\n", (unsigned long long)cur[0],
             (unsigned long long)s->blas0_current);
      printf("VKRAY update current structure=BLAS0_copy bytes=%llu after_build=%llu\n", (unsigned long long)cur[1],
             (unsigned long long)s->blas0_current);
      ok = ok && s->blas0_current != 0 && cur[0] == s->blas0_current && cur[1] == s->blas0_current;
      test_line("update", ok, "in-place and out-of-place updates done; current bytes %llu and %llu unchanged",
                (unsigned long long)cur[0], (unsigned long long)cur[1]);
   } else {
      printf("VKRAY update skip type=VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR "
             "reason=rayTracingMaintenance1=false\n");
      test_line("update", ok, "in-place and out-of-place updates done; current size not queried");
   }
}

/* 四种查询类型：压缩后大小（顶层与底层）、序列化大小（顶层）、底层指针个数（顶层 4、底层 0）与
 * 当前字节数（顶层大于 0 且不大于预建大小，依据见文件头 build 一项）。后两项要 rayTracingMaintenance1，缺该特性时各写一行跳过原因 */
static void
run_queries(void)
{
   VKRAY_SCENE *s = &g.scene;
   const VkAccelerationStructureKHR as[2] = { s->tlas.as, s->blas0.as };
   uint64_t comp[2] = { 0, 0 };
   as_query_props(2, as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, comp, "query compacted sizes");
   printf("VKRAY queries type=COMPACTED_SIZE structure=TLAS bytes=%llu source_bytes=%llu\n",
          (unsigned long long)comp[0], (unsigned long long)s->tlas.size);
   printf("VKRAY queries type=COMPACTED_SIZE structure=BLAS0 bytes=%llu source_bytes=%llu\n",
          (unsigned long long)comp[1], (unsigned long long)s->blas0.size);

   uint64_t ser = 0;
   const VkAccelerationStructureKHR tlas = s->tlas.as;
   as_query_props(1, &tlas, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR, &ser,
                  "query serialization size");
   const uint64_t expect_ser = comp[0] + VKRAY_SERIAL_HEADER + 8u * VKRAY_INSTANCES;
   printf("VKRAY queries type=SERIALIZATION_SIZE structure=TLAS bytes=%llu header_plus_pointers=%llu\n",
          (unsigned long long)ser, (unsigned long long)expect_ser);

   int ok = comp[0] <= (uint64_t)s->tlas.size && comp[1] <= (uint64_t)s->blas0.size && ser == expect_ser;

   if (g.rt1_feat.rayTracingMaintenance1 == VK_TRUE) {
      uint64_t ptrs[2] = { 0, 0 };
      as_query_props(2, as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_BOTTOM_LEVEL_POINTERS_KHR, ptrs,
                     "query bottom level pointers");
      printf("VKRAY queries type=SERIALIZATION_BOTTOM_LEVEL_POINTERS structure=TLAS count=%llu\n",
             (unsigned long long)ptrs[0]);
      printf("VKRAY queries type=SERIALIZATION_BOTTOM_LEVEL_POINTERS structure=BLAS0 count=%llu\n",
             (unsigned long long)ptrs[1]);
      uint64_t cur = 0;
      as_query_props(1, &tlas, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR, &cur, "query current size");
      printf("VKRAY queries type=SIZE structure=TLAS bytes=%llu prebuild=%llu\n", (unsigned long long)cur,
             (unsigned long long)s->tlas.size);
      ok = ok && ptrs[0] == VKRAY_INSTANCES && ptrs[1] == 0 && cur != 0 && cur <= (uint64_t)s->tlas.size;
      test_line("queries", ok,
                "compacted %llu <= %llu and %llu <= %llu, serialization %llu == compacted + %u + 8*%u, "
                "pointers %llu/%llu, size %llu",
                (unsigned long long)comp[0], (unsigned long long)s->tlas.size, (unsigned long long)comp[1],
                (unsigned long long)s->blas0.size, (unsigned long long)ser, (unsigned)VKRAY_SERIAL_HEADER,
                (unsigned)VKRAY_INSTANCES, (unsigned long long)ptrs[0], (unsigned long long)ptrs[1],
                (unsigned long long)cur);
   } else {
      printf("VKRAY queries skip type=SERIALIZATION_BOTTOM_LEVEL_POINTERS "
             "reason=rayTracingMaintenance1=false\n");
      printf("VKRAY queries skip type=SIZE reason=rayTracingMaintenance1=false\n");
      test_line("queries", ok,
                "compacted %llu <= %llu and %llu <= %llu, serialization %llu equals compacted + %u + 8*%u; "
                "pointers and current size not queried",
                (unsigned long long)comp[0], (unsigned long long)s->tlas.size, (unsigned long long)comp[1],
                (unsigned long long)s->blas0.size, (unsigned long long)ser, (unsigned)VKRAY_SERIAL_HEADER,
                (unsigned)VKRAY_INSTANCES);
   }
}

/* ------------------------------------------------------------------------------------------------------------------
 * 光线查询组：九遍光线的期望、参照实现与判定
 * ------------------------------------------------------------------------------------------------------------------ */
/* 光线标志：Vulkan 的这一组取值与 D3D12 的相同，一遍的参数可以直接从头文件的表里取。
 * ACCEPT_FIRST_HIT_AND_END_SEARCH 只出现在 I 遍的 flags 里；参照实现（与 解析求交公式、-rq 组
 * 相同）按"最近的命中"判定，I 遍的期望值也是按它算出的，-rq 组在 WARP 上的实测与之相同 */
enum {
   VKRAY_RQ_FORCE_OPAQUE = 0x001u,      /* VK_RAY_FLAG_FORCE_OPAQUE */
   VKRAY_RQ_ACCEPT_FIRST_HIT_AND_END_SEARCH = 0x004u,
   VKRAY_RQ_CULL_BACK_FACING_TRIANGLES = 0x010u,
   VKRAY_RQ_CULL_FRONT_FACING_TRIANGLES = 0x020u,
   VKRAY_RQ_CULL_NON_OPAQUE = 0x080u,   /* VK_RAY_FLAG_CULL_NO_OPAQUE */
   VKRAY_RQ_SKIP_TRIANGLES = 0x100u,
   VKRAY_RQ_SKIP_PROCEDURAL_PRIMITIVES = 0x200u,
};

/* 一组期望：状态、InstanceID、几何号、条数、首条光线的序号与其 t 与重心坐标 */
typedef struct VKRAY_RQ_GROUP_EXPECT {
   uint32_t status;
   uint32_t iid;
   uint32_t geom;
   uint32_t count;
   uint32_t first_ray;
   float t;
   float bary_x;
   float bary_y;
} VKRAY_RQ_GROUP_EXPECT;

/* 一遍的期望：光线标志、掩码、tmax 与整数校验和 */
typedef struct VKRAY_RQ_PASS {
   const char *name;
   uint32_t flags;
   uint32_t mask;
   float tmax;
   uint32_t checksum;
   const VKRAY_RQ_GROUP_EXPECT *groups;
   uint32_t group_count;
} VKRAY_RQ_PASS;

/* 九遍的分组期望与整数校验和按共同的场景与规则算出，
 * 与 -rq 组的同一张表（d3d12probe_rq.h）逐项相同 */
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_A_none[] = {
   { 0, 0, 0, 172, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_B_mask01[] = {
   { 0, 0, 0, 236, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 10, 0, 5.000000f, 0.075000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_C_cull_back[] = {
   { 0, 0, 0, 252, 0, 0.000000f, 0.000000f, 0.000000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_D_cull_front[] = {
   { 0, 0, 0, 172, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_E_skip_procedural[] = {
   { 0, 0, 0, 176, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 6, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 11, 1, 28, 31, 6.000000f, 0.075000f, 0.087500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_F_skip_triangles[] = {
   { 0, 0, 0, 252, 0, 0.000000f, 0.000000f, 0.000000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_G_cull_non_opaque[] = {
   { 0, 0, 0, 210, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 7, 2, 5.000000f, 0.575000f, 0.075000f },
   { 1, 11, 0, 36, 8, 6.000000f, 0.037500f, 0.037500f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_H_tmax_4_5[] = {
   { 0, 0, 0, 248, 2, 0.000000f, 0.000000f, 0.000000f },
   { 1, 13, 0, 3, 0, 3.000000f, 0.150000f, 0.150000f },
   { 1, 13, 1, 1, 17, 3.000000f, 0.300000f, 0.350000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};
static const VKRAY_RQ_GROUP_EXPECT vkray_rq_groups_I_force_opaque_first_hit[] = {
   { 0, 0, 0, 236, 4, 0.000000f, 0.000000f, 0.000000f },
   { 1, 10, 0, 10, 0, 5.000000f, 0.075000f, 0.075000f },
   { 1, 10, 1, 6, 19, 5.000000f, 0.150000f, 0.175000f },
   { 2, 12, 0, 4, 145, 3.750000f, 0.000000f, 0.000000f },
};

static const VKRAY_RQ_PASS vkray_rq_passes[VKRAY_RQ_PASSES] = {
   { "A_none", 0x000u, 0xffu, 100.0f, 2363u, vkray_rq_groups_A_none, 8u },
   { "B_mask01", 0x000u, 0x01u, 100.0f, 494u, vkray_rq_groups_B_mask01, 4u },
   { "C_cull_back", 0x010u, 0xffu, 100.0f, 128u, vkray_rq_groups_C_cull_back, 2u },
   { "D_cull_front", 0x020u, 0xffu, 100.0f, 2363u, vkray_rq_groups_D_cull_front, 8u },
   { "E_skip_procedural", 0x200u, 0xffu, 100.0f, 2235u, vkray_rq_groups_E_skip_procedural, 7u },
   { "F_skip_triangles", 0x100u, 0xffu, 100.0f, 128u, vkray_rq_groups_F_skip_triangles, 2u },
   { "G_cull_non_opaque", 0x080u, 0xffu, 100.0f, 1191u, vkray_rq_groups_G_cull_non_opaque, 4u },
   { "H_tmax_4_5", 0x000u, 0xffu, 4.5f, 277u, vkray_rq_groups_H_tmax_4_5, 4u },
   { "I_force_opaque_first_hit", 0x005u, 0x01u, 100.0f, 494u, vkray_rq_groups_I_force_opaque_first_hit, 4u },
};

enum {
   VKRAY_RQ_PASS_A = 0,
   VKRAY_RQ_PASS_C = 2,
};

static float
rq_asfloat(uint32_t u)
{
   float f;
   memcpy(&f, &u, sizeof(f));
   return f;
}

static uint32_t
rq_asuint(float f)
{
   uint32_t u;
   memcpy(&u, &f, sizeof(u));
   return u;
}

/* 参照命中：光线沿 +z 与 z=const 平面上的三角形求交，做法按解析求交公式
 * （重心坐标按物体空间算，缩放与平移把世界坐标换成物体坐标）。det 为负表示屏幕上从光线起点
 * 看去是顺时针，按规范是正面；本场景的两个三角形 det 为正，是背面 */
typedef struct VKRAY_RQ_HIT {
   double t;
   double u;
   double v;
   int front;
} VKRAY_RQ_HIT;

static int
rq_tri_hit(double ox, double oy, const float tri[3][3], double s, double tx, double ty, double tz,
           VKRAY_RQ_HIT *h)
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
rq_box_hit(double ox, double oy, double s, double tx, double ty, double tz, double *out_t)
{
   const double lx = (ox - tx) / s;
   const double ly = (oy - ty) / s;

   if (!((double)vkray_box_min[0] < lx && lx < (double)vkray_box_max[0] && (double)vkray_box_min[1] < ly &&
         ly < (double)vkray_box_max[1]))
      return 0;
   *out_t = tz + (double)vkray_box_min[2] * s;
   return 1;
}

/* 第 j*16+i 条光线的参照记录：按实例表逐个实例求候选、取最近的命中，再按一遍的光线标志、
 * 掩码与 tmax 过滤。与解析求交的 PASSES 循环、d3d12probe_rq.h 的 d12p_rq_reference_ray
 * 逐句对应 */
static void
rq_reference_ray(const VKRAY_RQ_PASS *p, uint32_t i, uint32_t j, uint32_t *rec)
{
   const double ox = ((double)i + (double)VKRAY_RQ_OFFSET) * (double)VKRAY_RQ_STEP;
   const double oy = ((double)j + (double)VKRAY_RQ_OFFSET) * (double)VKRAY_RQ_STEP;
   double best_t = 0.0, best_u = 0.0, best_v = 0.0;
   uint32_t best_status = 0, best_iid = 0, best_inst = 0, best_geom = 0;
   uint32_t k;
   int found = 0;

   for (k = 0; k < VKRAY_RQ_REC; k++)
      rec[k] = 0u;

   for (k = 0; k < VKRAY_INSTANCES; k++) {
      const uint32_t iid = vkray_inst_table[k].id;
      const double s = (double)vkray_inst_table[k].scale;
      const double tx = (double)vkray_inst_table[k].tx, ty = (double)vkray_inst_table[k].ty;
      const double tz = (double)vkray_inst_table[k].tz;

      if ((vkray_inst_table[k].mask & p->mask) == 0)
         continue;

      if (vkray_inst_table[k].blas == 0u) {
         uint32_t g;

         if ((p->flags & VKRAY_RQ_SKIP_TRIANGLES) != 0)
            continue;
         for (g = 0; g < 2u; g++) {
            VKRAY_RQ_HIT h;
            int opaque = (g == 0u);
            int tri;

            tri = rq_tri_hit(ox, oy, &vkray_tri_verts[g * 3u], s, tx, ty, tz, &h);
            if (!tri)
               continue;
            if ((p->flags & VKRAY_RQ_FORCE_OPAQUE) != 0)
               opaque = 1;
            if ((p->flags & VKRAY_RQ_CULL_NON_OPAQUE) != 0 && !opaque)
               continue;
            if ((p->flags & VKRAY_RQ_CULL_BACK_FACING_TRIANGLES) != 0 && !h.front)
               continue;
            if ((p->flags & VKRAY_RQ_CULL_FRONT_FACING_TRIANGLES) != 0 && h.front)
               continue;
            if (h.t < (double)VKRAY_RQ_TMIN || h.t > (double)p->tmax)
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
         int opaque = (p->flags & VKRAY_RQ_FORCE_OPAQUE) != 0;
         int hit;

         if ((p->flags & VKRAY_RQ_SKIP_PROCEDURAL_PRIMITIVES) != 0)
            continue;
         hit = rq_box_hit(ox, oy, s, tx, ty, tz, &t);
         if (!hit)
            continue;
         if ((p->flags & VKRAY_RQ_CULL_NON_OPAQUE) != 0 && !opaque)
            continue;
         if (t < (double)VKRAY_RQ_TMIN || t > (double)p->tmax)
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
   rec[5] = rq_asuint((float)best_t);
   rec[6] = rq_asuint((float)best_u);
   rec[7] = rq_asuint((float)best_v);
}

/* 一条记录的分组归类：状态、InstanceID 与几何号相同的并成一格 */
typedef struct VKRAY_RQ_TALLY {
   uint32_t status;
   uint32_t iid;
   uint32_t geom;
   uint32_t count;
} VKRAY_RQ_TALLY;

static uint32_t
rq_tally(const uint32_t *rec, VKRAY_RQ_TALLY *tally)
{
   uint32_t n = 0, r;

   for (r = 0; r < VKRAY_RQ_RAYS; r++) {
      const uint32_t *one = rec + r * VKRAY_RQ_REC;
      uint32_t k;

      for (k = 0; k < n; k++) {
         if (tally[k].status == one[0] && tally[k].iid == one[1] && tally[k].geom == one[4]) {
            tally[k].count++;
            break;
         }
      }
      if (k == n && n < VKRAY_RQ_GROUPS_MAX) {
         tally[n].status = one[0];
         tally[n].iid = one[1];
         tally[n].geom = one[4];
         tally[n].count = 1u;
         n++;
      }
   }
   return n;
}

/* 分组计数串，按插入次序写 */
static void
rq_groups_text(const VKRAY_RQ_TALLY *tally, uint32_t n, char *out, size_t outsz)
{
   size_t used = 0;
   uint32_t k;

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
rq_record_text(const uint32_t *rec, char *out, size_t outsz)
{
   (void)snprintf(out, outsz, "0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x", rec[0], rec[1], rec[2],
                  rec[3], rec[4], rec[5], rec[6], rec[7]);
}

/* 一条光线与参照记录的比对：整数字段逐位相同，t 与重心坐标相差不超过 1e-5 */
static int
rq_ray_ok(const uint32_t *got, const uint32_t *want, const char **field)
{
   uint32_t k;

   for (k = 0; k < 5u; k++) {
      if (got[k] != want[k]) {
         *field = (k == 0) ? "status" : (k == 1) ? "instance_id" : (k == 2) ? "instance_index"
                  : (k == 3) ? "primitive_index" : "geometry_index";
         return 0;
      }
   }
   for (k = 5u; k < VKRAY_RQ_REC; k++) {
      const float diff = rq_asfloat(got[k]) - rq_asfloat(want[k]);

      if (!(diff <= 1e-5f && diff >= -1e-5f)) {
         *field = (k == 5u) ? "t" : (k == 6u) ? "bary_x" : "bary_y";
         return 0;
      }
   }
   return 1;
}

/* 一遍的判定：分组计数与整数校验和、各组首条光线的 t 与重心坐标、其余光线的整条记录。
 * 通过返回 1；不通过时打印最多四条不符光线的下标与记录 */
static int
rq_judge(const char *test, uint32_t pass, const uint32_t *rec)
{
   const VKRAY_RQ_PASS *p = &vkray_rq_passes[pass];
   VKRAY_RQ_TALLY tally[VKRAY_RQ_GROUPS_MAX];
   char groups[VKRAY_RQ_GROUPS_TEXT];
   uint32_t n, r, k, bad_rays = 0, bad_groups = 0, bad_first = 0, sum = 0;
   int ok;

   memset(tally, 0, sizeof(tally));
   n = rq_tally(rec, tally);
   rq_groups_text(tally, n, groups, sizeof(groups));

   for (r = 0; r < VKRAY_RQ_RAYS; r++) {
      const uint32_t *one = rec + r * VKRAY_RQ_REC;

      for (k = 0; k < 5u; k++)
         sum = (sum + (k + 1u) * one[k]) & 0xffffffffu;
   }

   /* 分组计数：每个期望分组都要在实测的计分里找到同一条数 */
   for (k = 0; k < p->group_count; k++) {
      uint32_t t;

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

   /* 各组首条光线：t 与重心坐标与同一份场景的参照值 的同一条相差不超过 1e-5 */
   for (k = 0; k < p->group_count; k++) {
      const uint32_t *one = rec + p->groups[k].first_ray * VKRAY_RQ_REC;
      const float dt = rq_asfloat(one[5]) - p->groups[k].t;
      const float dx = rq_asfloat(one[6]) - p->groups[k].bary_x;
      const float dy = rq_asfloat(one[7]) - p->groups[k].bary_y;

      if (!(dt <= 1e-5f && dt >= -1e-5f && dx <= 1e-5f && dx >= -1e-5f && dy <= 1e-5f && dy >= -1e-5f))
         bad_first++;
   }

   /* 其余光线：与程序内按同一公式算出的参照记录逐条比对 */
   for (r = 0; r < VKRAY_RQ_RAYS; r++) {
      uint32_t want[VKRAY_RQ_REC];
      const char *field = "?";

      rq_reference_ray(p, r % VKRAY_RQ_GRID, r / VKRAY_RQ_GRID, want);
      if (rq_ray_ok(rec + r * VKRAY_RQ_REC, want, &field))
         continue;
      bad_rays++;
      if (bad_rays <= 4u) {
         char got_text[128], want_text[128];

         rq_record_text(rec + r * VKRAY_RQ_REC, got_text, sizeof(got_text));
         rq_record_text(want, want_text, sizeof(want_text));
         printf("VKRAY rq ray=%u test=%s pass=%s field=%s got=%s want=%s\n", r, test, p->name, field, got_text,
                want_text);
      }
   }

   printf("VKRAY rq test=%s pass=%s records=%u groups=%s checksum=%u expect_checksum=%u bad_groups=%u "
          "bad_first=%u bad_rays=%u\n",
          test, p->name, VKRAY_RQ_RAYS, groups, sum, p->checksum, bad_groups, bad_first, bad_rays);

   ok = bad_groups == 0 && bad_first == 0 && bad_rays == 0 && sum == p->checksum;
   test_line(test, ok, "%s checksum=%u expect=%u groups=%u expect_groups=%u bad_groups=%u bad_first=%u bad_rays=%u",
             p->name, sum, p->checksum, n, p->group_count, bad_groups, bad_first, bad_rays);
   return ok;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 光线查询组：资源、管线与三次派发
 * ------------------------------------------------------------------------------------------------------------------ */
/* 着色器写 → 主机读：记录缓冲挂在主机可见的内存在下，提交之后按 SHADER_WRITE 转到 HOST_READ */
static void
barrier_shader_to_host(VkCommandBuffer cmd)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* 0 号绑定写一份加速结构描述符。as 为 VK_NULL_HANDLE 时写空描述符，要 robustness2 的
 * nullDescriptor（rq_null 用） */
static void
rq_write_as_descriptor(VkAccelerationStructureKHR as)
{
   VkWriteDescriptorSetAccelerationStructureKHR was;
   VkWriteDescriptorSet w;

   memset(&was, 0, sizeof(was));
   was.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
   was.accelerationStructureCount = 1;
   was.pAccelerationStructures = &as;
   memset(&w, 0, sizeof(w));
   w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   w.pNext = &was;
   w.dstSet = g.rq.set;
   w.dstBinding = 0;
   w.descriptorCount = 1;
   w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   vkUpdateDescriptorSets(g.dev, 1, &w, 0, NULL);
}

/* 一份着色器模块；失败时打印原因并返回空句柄（rq 组与光追管线组共用） */
static VkShaderModule
vkray_module(const uint32_t *words, uint32_t count, const char *what)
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
      printf("ERROR: vkCreateShaderModule(%s) -> %s (%d)\n", what, vk_result_str(r), (int)r);
      return VK_NULL_HANDLE;
   }
   return m;
}

/* 一份计算管线；失败时返回空句柄并写一行原因（rq_addr 的 Int64 由设备决定，不能中止整个程序） */
static VkPipeline
rq_compute_pipeline(VkShaderModule mod, const char *what)
{
   VkComputePipelineCreateInfo ci;
   VkPipeline p = VK_NULL_HANDLE;
   VkResult r;

   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   ci.stage.module = mod;
   ci.stage.pName = "main";
   ci.layout = g.rq.layout;
   r = vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p);
   if (r != VK_SUCCESS) {
      printf("ERROR: vkCreateComputePipelines(%s) -> %s (%d)\n", what, vk_result_str(r), (int)r);
      return VK_NULL_HANDLE;
   }
   return p;
}

/* 建光线查询组的全部资源与管线。返回 1 表示这一组可以运行；失败时已写原因，调用方整组 SKIP */
static int
rq_create(void)
{
   VKRAY_RQ *r = &g.rq;
   VKRAY_SCENE *s = &g.scene;

   buf_create(&r->records, (VkDeviceSize)VKRAY_RQ_RAYS * VKRAY_RQ_REC * sizeof(uint32_t),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "ray query records");

   /* 描述符集：0 号是加速结构，1 号是记录缓冲；计算段与片元段都只读加速结构、只写记录缓冲 */
   VkDescriptorSetLayoutBinding bind[2];
   memset(bind, 0, sizeof(bind));
   bind[0].binding = 0;
   bind[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   bind[0].descriptorCount = 1;
   bind[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
   bind[1].binding = 1;
   bind[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   bind[1].descriptorCount = 1;
   bind[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
   VkDescriptorSetLayoutCreateInfo sl;
   memset(&sl, 0, sizeof(sl));
   sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   sl.bindingCount = 2;
   sl.pBindings = bind;
   VK_TRY(vkCreateDescriptorSetLayout(g.dev, &sl, NULL, &r->set_layout));

   VkDescriptorPoolSize ps[2];
   memset(ps, 0, sizeof(ps));
   ps[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   ps[0].descriptorCount = 1;
   ps[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   ps[1].descriptorCount = 1;
   VkDescriptorPoolCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   pci.maxSets = 1;
   pci.poolSizeCount = 2;
   pci.pPoolSizes = ps;
   VK_TRY(vkCreateDescriptorPool(g.dev, &pci, NULL, &r->pool));
   VkDescriptorSetAllocateInfo ai;
   memset(&ai, 0, sizeof(ai));
   ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   ai.descriptorPool = r->pool;
   ai.descriptorSetCount = 1;
   ai.pSetLayouts = &r->set_layout;
   VK_TRY(vkAllocateDescriptorSets(g.dev, &ai, &r->set));

   rq_write_as_descriptor(s->tlas.as);
   VkDescriptorBufferInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.buffer = r->records.buf;
   bi.offset = 0;
   bi.range = VK_WHOLE_SIZE;
   VkWriteDescriptorSet wb;
   memset(&wb, 0, sizeof(wb));
   wb.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   wb.dstSet = r->set;
   wb.dstBinding = 1;
   wb.descriptorCount = 1;
   wb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   wb.pBufferInfo = &bi;
   vkUpdateDescriptorSets(g.dev, 1, &wb, 0, NULL);

   /* 管线布局：一个描述符集与 48 字节推常量（rq_addr.comp 读最后 8 字节） */
   VkPushConstantRange pcr;
   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
   pcr.offset = 0;
   pcr.size = (uint32_t)sizeof(VKRAY_RQ_PARAMS);
   VkPipelineLayoutCreateInfo pli;
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &r->set_layout;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pcr;
   VK_TRY(vkCreatePipelineLayout(g.dev, &pli, NULL, &r->layout));

   r->mod_comp = vkray_module(rq_spv, RQ_SPV_WORDS, "rq.comp");
   r->mod_addr = vkray_module(rq_addr_spv, RQ_ADDR_SPV_WORDS, "rq_addr.comp");
   r->mod_vert = vkray_module(rq_quad_vert_spv, RQ_QUAD_VERT_SPV_WORDS, "rq_quad.vert");
   r->mod_frag = vkray_module(rq_frag_spv, RQ_FRAG_SPV_WORDS, "rq.frag");
   if (r->mod_comp == VK_NULL_HANDLE || r->mod_vert == VK_NULL_HANDLE || r->mod_frag == VK_NULL_HANDLE)
      return 0;
   r->pipe_comp = rq_compute_pipeline(r->mod_comp, "rq.comp");
   if (r->pipe_comp == VK_NULL_HANDLE)
      return 0;
   /* 地址那一支要 shaderInt64；设备不报时只记一行原因，rq_addr_A 与 rq_null 的地址一半 SKIP */
   if (g.core_feat.shaderInt64 == VK_TRUE)
      r->pipe_addr = rq_compute_pipeline(r->mod_addr, "rq_addr.comp");
   else
      printf("VKRAY rq skip pipeline=rq_addr reason=shaderInt64=false\n");

   /* 离屏渲染目标：16×16、R8G8B8A8_UNORM、只作颜色附件；内容不读回 */
   VkImageCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = VK_FORMAT_R8G8B8A8_UNORM;
   ici.extent.width = VKRAY_RQ_TEX;
   ici.extent.height = VKRAY_RQ_TEX;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, &r->img));
   VkMemoryRequirements ireq;
   vkGetImageMemoryRequirements(g.dev, r->img, &ireq);
   const uint32_t itype = find_memtype(&ireq, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (itype == UINT32_MAX) {
      printf("ERROR: no memory type for the %ux%u offscreen colour image\n", (unsigned)VKRAY_RQ_TEX,
             (unsigned)VKRAY_RQ_TEX);
      return 0;
   }
   VkMemoryAllocateInfo imai;
   memset(&imai, 0, sizeof(imai));
   imai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   imai.allocationSize = ireq.size;
   imai.memoryTypeIndex = itype;
   VK_TRY(vkAllocateMemory(g.dev, &imai, NULL, &r->img_mem));
   VK_TRY(vkBindImageMemory(g.dev, r->img, r->img_mem, 0));

   VkImageViewCreateInfo vci;
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = r->img;
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = VK_FORMAT_R8G8B8A8_UNORM;
   vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = 1;
   VK_TRY(vkCreateImageView(g.dev, &vci, NULL, &r->view));

   VkAttachmentDescription att;
   memset(&att, 0, sizeof(att));
   att.format = VK_FORMAT_R8G8B8A8_UNORM;
   att.samples = VK_SAMPLE_COUNT_1_BIT;
   att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkAttachmentReference att_ref;
   memset(&att_ref, 0, sizeof(att_ref));
   att_ref.attachment = 0;
   att_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkSubpassDescription sub;
   memset(&sub, 0, sizeof(sub));
   sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sub.colorAttachmentCount = 1;
   sub.pColorAttachments = &att_ref;
   VkSubpassDependency dep;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = VK_SUBPASS_EXTERNAL;
   dep.dstSubpass = 0;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   VkRenderPassCreateInfo rpi;
   memset(&rpi, 0, sizeof(rpi));
   rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   rpi.attachmentCount = 1;
   rpi.pAttachments = &att;
   rpi.subpassCount = 1;
   rpi.pSubpasses = &sub;
   rpi.dependencyCount = 1;
   rpi.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &rpi, NULL, &r->pass));

   VkFramebufferCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fci.renderPass = r->pass;
   fci.attachmentCount = 1;
   fci.pAttachments = &r->view;
   fci.width = VKRAY_RQ_TEX;
   fci.height = VKRAY_RQ_TEX;
   fci.layers = 1;
   VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &r->fb));

   VkPipelineShaderStageCreateInfo stages[2];
   memset(stages, 0, sizeof(stages));
   stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
   stages[0].module = r->mod_vert;
   stages[0].pName = "main";
   stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   stages[1].module = r->mod_frag;
   stages[1].pName = "main";
   VkPipelineVertexInputStateCreateInfo vin;
   memset(&vin, 0, sizeof(vin));
   vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   VkPipelineInputAssemblyStateCreateInfo ia;
   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   VkPipelineViewportStateCreateInfo vps;
   memset(&vps, 0, sizeof(vps));
   vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vps.viewportCount = 1;
   vps.scissorCount = 1;
   VkPipelineRasterizationStateCreateInfo raster;
   memset(&raster, 0, sizeof(raster));
   raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   raster.polygonMode = VK_POLYGON_MODE_FILL;
   raster.cullMode = VK_CULL_MODE_NONE;
   raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   raster.lineWidth = 1.0f;
   VkPipelineMultisampleStateCreateInfo ms;
   memset(&ms, 0, sizeof(ms));
   ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
   VkPipelineColorBlendAttachmentState cba;
   memset(&cba, 0, sizeof(cba));
   cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                        VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo cb;
   memset(&cb, 0, sizeof(cb));
   cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cb.attachmentCount = 1;
   cb.pAttachments = &cba;
   const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo ds;
   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   ds.dynamicStateCount = 2;
   ds.pDynamicStates = dyn;
   VkGraphicsPipelineCreateInfo gp;
   memset(&gp, 0, sizeof(gp));
   gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   gp.stageCount = 2;
   gp.pStages = stages;
   gp.pVertexInputState = &vin;
   gp.pInputAssemblyState = &ia;
   gp.pViewportState = &vps;
   gp.pRasterizationState = &raster;
   gp.pMultisampleState = &ms;
   gp.pColorBlendState = &cb;
   gp.pDynamicState = &ds;
   gp.layout = r->layout;
   gp.renderPass = r->pass;
   gp.subpass = 0;
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &gp, NULL, &r->pipe_gfx));

   return 1;
}

static void
rq_destroy(void)
{
   VKRAY_RQ *r = &g.rq;

   if (g.dev != VK_NULL_HANDLE) {
      if (r->pipe_gfx != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, r->pipe_gfx, NULL);
      if (r->pipe_addr != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, r->pipe_addr, NULL);
      if (r->pipe_comp != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, r->pipe_comp, NULL);
      if (r->fb != VK_NULL_HANDLE)
         vkDestroyFramebuffer(g.dev, r->fb, NULL);
      if (r->pass != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, r->pass, NULL);
      if (r->view != VK_NULL_HANDLE)
         vkDestroyImageView(g.dev, r->view, NULL);
      if (r->img != VK_NULL_HANDLE)
         vkDestroyImage(g.dev, r->img, NULL);
      if (r->img_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, r->img_mem, NULL);
      if (r->mod_frag != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, r->mod_frag, NULL);
      if (r->mod_vert != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, r->mod_vert, NULL);
      if (r->mod_addr != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, r->mod_addr, NULL);
      if (r->mod_comp != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, r->mod_comp, NULL);
      if (r->layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, r->layout, NULL);
      if (r->pool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, r->pool, NULL);
      if (r->set_layout != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, r->set_layout, NULL);
      buf_destroy(&r->records);
   }
   memset(r, 0, sizeof(*r));
}

/* 一遍的计算段：派发 16×16 个工作组、一组一个线程；返回记录缓冲的映射指针（调用方读回） */
static const uint32_t *
rq_dispatch_compute(const char *what, VkPipeline pipe, uint32_t pass, uint64_t as_addr)
{
   const VKRAY_RQ_PASS *p = &vkray_rq_passes[pass];
   VKRAY_RQ_PARAMS pc;

   memset(&pc, 0, sizeof(pc));
   pc.dir[2] = 1.0f;
   pc.grid_step = VKRAY_RQ_STEP;
   pc.grid_offset = VKRAY_RQ_OFFSET;
   pc.tmin = VKRAY_RQ_TMIN;
   pc.tmax = p->tmax;
   pc.mask = p->mask;
   pc.flags = p->flags;
   pc.record_base = 0;
   pc.as_addr = as_addr;

   /* 记录缓冲先填 0xcd：某条光线没有写记录时读回的值与全 0 不同，不会被误判成"未命中" */
   memset(g.rq.records.map, 0xcd, (size_t)VKRAY_RQ_RAYS * VKRAY_RQ_REC * sizeof(uint32_t));
   buf_flush(&g.rq.records);

   begin_record();
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.rq.layout, 0, 1, &g.rq.set, 0, NULL);
   vkCmdPushConstants(g.cmd, g.rq.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
   vkCmdDispatch(g.cmd, VKRAY_RQ_GRID, VKRAY_RQ_GRID, 1);
   barrier_shader_to_host(g.cmd);
   submit_wait(what);
   buf_invalidate(&g.rq.records);
   return (const uint32_t *)g.rq.records.map;
}

/* 一遍的片元段：盖满离屏渲染目标的四边形，像素 (i,j) 发第 j*16+i 条光线 */
static const uint32_t *
rq_dispatch_frag(const char *what, uint32_t pass)
{
   const VKRAY_RQ_PASS *p = &vkray_rq_passes[pass];
   VKRAY_RQ_PARAMS pc;

   memset(&pc, 0, sizeof(pc));
   pc.dir[2] = 1.0f;
   pc.grid_step = VKRAY_RQ_STEP;
   pc.grid_offset = VKRAY_RQ_OFFSET;
   pc.tmin = VKRAY_RQ_TMIN;
   pc.tmax = p->tmax;
   pc.mask = p->mask;
   pc.flags = p->flags;
   pc.record_base = 0;

   /* 记录缓冲先填 0xcd：某条光线没有写记录时读回的值与全 0 不同，不会被误判成"未命中" */
   memset(g.rq.records.map, 0xcd, (size_t)VKRAY_RQ_RAYS * VKRAY_RQ_REC * sizeof(uint32_t));
   buf_flush(&g.rq.records);

   begin_record();
   VkClearValue clear;
   memset(&clear, 0, sizeof(clear));
   clear.color.float32[0] = 0.25f;
   clear.color.float32[1] = 0.5f;
   clear.color.float32[2] = 0.75f;
   clear.color.float32[3] = 1.0f;
   VkRenderPassBeginInfo rp;
   memset(&rp, 0, sizeof(rp));
   rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rp.renderPass = g.rq.pass;
   rp.framebuffer = g.rq.fb;
   rp.renderArea.extent.width = VKRAY_RQ_TEX;
   rp.renderArea.extent.height = VKRAY_RQ_TEX;
   rp.clearValueCount = 1;
   rp.pClearValues = &clear;
   vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.rq.pipe_gfx);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.rq.layout, 0, 1, &g.rq.set, 0, NULL);
   vkCmdPushConstants(g.cmd, g.rq.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
   VkViewport vp;
   memset(&vp, 0, sizeof(vp));
   vp.width = (float)VKRAY_RQ_TEX;
   vp.height = (float)VKRAY_RQ_TEX;
   vp.maxDepth = 1.0f;
   vkCmdSetViewport(g.cmd, 0, 1, &vp);
   VkRect2D sc;
   memset(&sc, 0, sizeof(sc));
   sc.extent.width = VKRAY_RQ_TEX;
   sc.extent.height = VKRAY_RQ_TEX;
   vkCmdSetScissor(g.cmd, 0, 1, &sc);
   vkCmdDraw(g.cmd, 6, 1, 0, 0);
   vkCmdEndRenderPass(g.cmd);
   barrier_shader_to_host(g.cmd);
   submit_wait(what);
   buf_invalidate(&g.rq.records);
   return (const uint32_t *)g.rq.records.map;
}

/* 空加速结构：描述符写空句柄与地址 0 各一遍 A_none，判每条光线的状态为 0 */
static void
run_rq_null(void)
{
   uint32_t halves = 0, bad_addr = 0, bad_desc = 0, r;

   if (g.rq.pipe_addr != VK_NULL_HANDLE) {
      const uint32_t *rec = rq_dispatch_compute("rq_null as_addr=0", g.rq.pipe_addr, VKRAY_RQ_PASS_A, 0);

      for (r = 0; r < VKRAY_RQ_RAYS; r++)
         if (rec[r * VKRAY_RQ_REC] != 0u)
            bad_addr++;
      halves++;
   } else {
      printf("VKRAY rq_null skip half=address0 reason=no_shader_int64\n");
   }

   if (g.ext_rob2 && g.rob2_feat.nullDescriptor == VK_TRUE) {
      const uint32_t *rec;

      rq_write_as_descriptor(VK_NULL_HANDLE);
      rec = rq_dispatch_compute("rq_null null descriptor", g.rq.pipe_comp, VKRAY_RQ_PASS_A, 0);
      for (r = 0; r < VKRAY_RQ_RAYS; r++)
         if (rec[r * VKRAY_RQ_REC] != 0u)
            bad_desc++;
      rq_write_as_descriptor(g.scene.tlas.as);
      halves++;
   } else {
      printf("VKRAY rq_null skip half=null_descriptor reason=VK_EXT_robustness2 nullDescriptor=false\n");
   }

   if (halves == 0) {
      skip_line("rq_null", "reason=no_null_path (neither shaderInt64 nor robustness2 nullDescriptor)");
      return;
   }
   test_line("rq_null", bad_addr == 0u && bad_desc == 0u,
             "%u ray statuses over %u empty-acceleration-structure halves are 0 (non_zero=%u)", halves * VKRAY_RQ_RAYS,
             halves, bad_addr + bad_desc);
}

/* 光线查询组的入口：不报 VK_KHR_ray_query 时整组 SKIP；资源建不成时同样 SKIP 并写原因 */
static void
run_rq(void)
{
   VKRAY_RQ *r = &g.rq;
   uint32_t i;

   if (g.ext_rq != VK_TRUE || g.rq_feat.rayQuery != VK_TRUE) {
      printf("VKRAY skip group reason=no_ray_query: VK_KHR_ray_query %s, rayQuery feature %u\n",
             g.ext_rq ? "present" : "missing", (unsigned)g.rq_feat.rayQuery);
      for (i = VKRAY_TESTS_FIRST_RQ; i < VKRAY_TESTS_FIRST_RQ + VKRAY_TESTS_RQ; i++)
         skip_line(vkray_test_names[i], "reason=no_ray_query");
      return;
   }
   if (!rq_create()) {
      printf("VKRAY skip group reason=rq_setup_failed: the ray query pipelines could not be created\n");
      for (i = VKRAY_TESTS_FIRST_RQ; i < VKRAY_TESTS_FIRST_RQ + VKRAY_TESTS_RQ; i++)
         skip_line(vkray_test_names[i], "reason=rq_setup_failed");
      return;
   }

   for (i = 0; i < VKRAY_RQ_PASSES; i++) {
      char name[24];

      snprintf(name, sizeof(name), "rq_comp_%c", (char)('A' + (int)i));
      rq_judge(name, i, rq_dispatch_compute(name, r->pipe_comp, i, 0));
   }

   if (r->pipe_addr != VK_NULL_HANDLE)
      rq_judge("rq_addr_A", VKRAY_RQ_PASS_A, rq_dispatch_compute("rq_addr_A", r->pipe_addr, VKRAY_RQ_PASS_A,
                                                               g.scene.tlas.addr));
   else
      skip_line("rq_addr_A", "reason=no_shader_int64");

   rq_judge("rq_frag_A", VKRAY_RQ_PASS_A, rq_dispatch_frag("rq_frag_A", VKRAY_RQ_PASS_A));
   rq_judge("rq_frag_C", VKRAY_RQ_PASS_C, rq_dispatch_frag("rq_frag_C", VKRAY_RQ_PASS_C));
   run_rq_null();
}

/* ------------------------------------------------------------------------------------------------------------------
 * 光追管线组：能力、两份管线、组句柄与着色器表
 * ------------------------------------------------------------------------------------------------------------------ */
static int
is_pow2(uint32_t v)
{
   return v != 0u && (v & (v - 1u)) == 0u;
}

/* 一条着色器阶段；九个阶段的名字里 pName 一律是 main */
static void
rtp_stage(VkPipelineShaderStageCreateInfo *s, VkShaderStageFlagBits stage, VkShaderModule mod)
{
   memset(s, 0, sizeof(*s));
   s->sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   s->stage = stage;
   s->module = mod;
   s->pName = "main";
}

/* 一组组记录：四个阶段号先填 VK_SHADER_UNUSED_KHR，调用方按组的种类填 */
static void
rtp_group(VkRayTracingShaderGroupCreateInfoKHR *s, VkRayTracingShaderGroupTypeKHR type)
{
   memset(s, 0, sizeof(*s));
   s->sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
   s->type = type;
   s->generalShader = VK_SHADER_UNUSED_KHR;
   s->closestHitShader = VK_SHADER_UNUSED_KHR;
   s->anyHitShader = VK_SHADER_UNUSED_KHR;
   s->intersectionShader = VK_SHADER_UNUSED_KHR;
}

/* 一条期望分组：状态、实例自定义号、几何号、第二条光线的实例自定义号（记录第 7 个字的低 16 位）、
 * 条数、首条光线的序号、首条光线的整条记录与它的 HitT。取值照 按共同规则算出的参照值，不在
 * 此处推算；HitT 按 float 容差比，其余字段逐位相同 */
typedef struct VKRAY_RTP_EXPECT {
   uint32_t status;
   uint32_t cid;
   uint32_t geom;
   uint32_t second;
   uint32_t count;
   uint32_t first_ray;
   uint32_t rec[VKRAY_RTP_REC];
   float t;
} VKRAY_RTP_EXPECT;

/* 一遍的期望：名称、标志、掩码、tmax、派发宽高、整数校验和、保持预填值的记录条数与首条、
 * 分组表与分组数。has_records 为 0 的变体只核对分组计数与校验和（参照表没有列出记录） */
typedef struct VKRAY_RTP_PASS {
   const char *name;
   uint32_t flags;
   uint32_t mask;
   float tmax;
   uint32_t width;
   uint32_t height;
   uint32_t checksum;
   uint32_t untouched;
   uint32_t untouched_first;
   const VKRAY_RTP_EXPECT *groups;
   uint32_t group_count;
   int has_records;
} VKRAY_RTP_PASS;

/* 校验和的算式里 k ≠ 5 的权数之和：(1+2+3+4+5+7+8) = 30 */
#define VKRAY_RTP_CHECKSUM_WEIGHTS 30u
/* 整份缓冲保持预填值时的校验和：每条记录 30 × 0xdeadbeef */
#define VKRAY_RTP_UNTOUCHED_CHECKSUM                                                                               \
   ((uint32_t)(((uint64_t)VKRAY_RTP_RAYS * VKRAY_RTP_CHECKSUM_WEIGHTS) * VKRAY_RTP_PREFILL))

/* 九遍的分组期望与整数校验和按共同的场景与规则算出 */
static const VKRAY_RTP_EXPECT vkray_rtp_groups_A_none[] = {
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
static const VKRAY_RTP_EXPECT vkray_rtp_groups_B_mask01[] = {
   { 0x0u, 0u, 0u, 0x00u, 236u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                       0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 10u, 0u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                      0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_C_cull_back[] = {
   { 0x0u, 0u, 0u, 0x00u, 252u, 0u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_E_skip_procedural[] = {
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
static const VKRAY_RTP_EXPECT vkray_rtp_groups_F_skip_triangles[] = {
   { 0x0u, 0u, 0u, 0x00u, 252u, 0u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_G_cull_non_opaque[] = {
   { 0x0u, 0u, 0u, 0x00u, 210u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 7u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 11u, 0u, 0xffu, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x001700ffu }, 6.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_H_tmax_4_5[] = {
   { 0x0u, 0u, 0u, 0x00u, 248u, 2u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x001b000au }, 3.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000022ffu, 0x00000000u }, 3.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_I_force_opaque_first_hit[] = {
   { 0x0u, 0u, 0u, 0x00u, 236u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 10u, 0u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                      0x000011ffu, 0x001500ffu }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};
static const VKRAY_RTP_EXPECT vkray_rtp_groups_J_skip_closest_hit[] = {
   { 0x0u, 0u, 0u, 0x00u, 200u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0xffffffffu, 0u, 0u, 0x00u, 56u, 0u, { 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                            0x00000000u, 0x00000000u, 0x00000000u }, 0.000000f },
};

static const VKRAY_RTP_PASS vkray_rtp_passes[VKRAY_RTP_PASSES] = {
   { "A_none", 0x000u, 0xffu, 100.0f, 16u, 16u, 544981399u, 0u, 0u, vkray_rtp_groups_A_none, 7u, 1 },
   { "B_mask01", 0x000u, 0x01u, 100.0f, 16u, 16u, 111185850u, 0u, 0u, vkray_rtp_groups_B_mask01, 4u, 1 },
   { "C_cull_back", 0x010u, 0xffu, 100.0f, 16u, 16u, 365836u, 0u, 0u, vkray_rtp_groups_C_cull_back, 2u, 1 },
   { "E_skip_procedural", 0x200u, 0xffu, 100.0f, 16u, 16u, 544615563u, 0u, 0u, vkray_rtp_groups_E_skip_procedural, 6u,
     1 },
   { "F_skip_triangles", 0x100u, 0xffu, 100.0f, 16u, 16u, 365836u, 0u, 0u, vkray_rtp_groups_F_skip_triangles, 2u, 1 },
   { "G_cull_non_opaque", 0x080u, 0xffu, 100.0f, 16u, 16u, 555220733u, 0u, 0u, vkray_rtp_groups_G_cull_non_opaque, 4u,
     1 },
   { "H_tmax_4_5", 0x000u, 0xffu, 4.5f, 16u, 16u, 42993013u, 0u, 0u, vkray_rtp_groups_H_tmax_4_5, 4u, 1 },
   { "I_force_opaque_first_hit", 0x005u, 0x01u, 100.0f, 16u, 16u, 111185850u, 0u, 0u,
     vkray_rtp_groups_I_force_opaque_first_hit, 4u, 1 },
   { "J_skip_closest_hit", 0x008u, 0xffu, 100.0f, 16u, 16u, 4294967240u, 0u, 0u, vkray_rtp_groups_J_skip_closest_hit,
     2u, 1 },
};

/* 单体变体的 A 遍：HG0 不发第二条光线、不调用可调用着色器，记录第 7 个字一律为 0 */
static const VKRAY_RTP_EXPECT vkray_rtp_groups_flat_A[] = {
   { 0x0u, 0u, 0u, 0x00u, 200u, 4u, { 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
                                      0x00000000u, 0x00000000u }, 0.000000f },
   { 0x1u, 10u, 0u, 0x00u, 6u, 2u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000000u, 0x40a00000u,
                                     0x000011ffu, 0x00000000u }, 5.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0x00000001u, 0x0000000au, 0x00000000u, 0x00000000u, 0x00000001u, 0x40a00000u,
                                      0x000022ffu, 0x00000000u }, 5.000000f },
   { 0x1u, 11u, 0u, 0x00u, 36u, 8u, { 0x00000001u, 0x0000000bu, 0x00000001u, 0x00000000u, 0x00000000u, 0x40c00000u,
                                      0x000011ffu, 0x00000000u }, 6.000000f },
   { 0x1u, 13u, 0u, 0x00u, 3u, 0u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000000u, 0x40400000u,
                                     0x000011ffu, 0x00000000u }, 3.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0x00000001u, 0x0000000du, 0x00000003u, 0x00000000u, 0x00000001u, 0x40400000u,
                                      0x000022ffu, 0x00000000u }, 3.000000f },
   { 0x2u, 12u, 0u, 0x00u, 4u, 145u, { 0x00000002u, 0x0000000cu, 0x00000002u, 0x00000000u, 0x00000000u, 0x40700000u,
                                       0x00003305u, 0x00000000u }, 3.750000f },
};

/* 部分网格的变体：A 遍派发 13×7，只有 91 条记录被写，其余 165 条保持预填值（首条是 13 号） */
static const VKRAY_RTP_EXPECT vkray_rtp_groups_partial[] = {
   { 0x0u, 0u, 0u, 0x00u, 46u, 4u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
   { 0x1u, 10u, 0u, 0xffu, 6u, 2u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
   { 0x1u, 10u, 1u, 0x00u, 6u, 19u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
   { 0x1u, 11u, 0u, 0xffu, 29u, 8u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
   { 0x1u, 13u, 0u, 0x0au, 3u, 0u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
   { 0x1u, 13u, 1u, 0x00u, 1u, 17u, { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u }, 0.000000f },
};

static const VKRAY_RTP_PASS vkray_rtp_pass_flat_A = {
   "flat_A", 0x000u, 0xffu, 100.0f, 16u, 16u, 2257399u, 0u, 0u, vkray_rtp_groups_flat_A, 7u, 1,
};
static const VKRAY_RTP_PASS vkray_rtp_pass_partial = {
   "partial_13x7", 0x000u, 0xffu, 100.0f, 13u, 7u, 3472122760u, 165u, 13u, vkray_rtp_groups_partial, 6u, 0,
};
/* 间接派发的零尺寸一次：三个维度里有一个为 0 时一条光线也不发，整份缓冲保持预填值 */
static const VKRAY_RTP_PASS vkray_rtp_pass_zero = {
   "zero_0x16", 0x000u, 0xffu, 100.0f, 0u, 16u, VKRAY_RTP_UNTOUCHED_CHECKSUM, VKRAY_RTP_RAYS, 0u, NULL, 0u, 0,
};

/* 管线跳过图元的两个标志：光线标志为 0 的 A 遍。管线标志等同于给管线里每一次追踪光线的指令带上对应的
 * 光线标志，判据因此与 rtp_F（光线标志 0x100）、rtp_E（0x200）相同
 * [参考: ext-src/vulkan-docs/chapters/pipelines.adoc:676～683]
 * [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:3677～3678] */
static const VKRAY_RTP_PASS vkray_rtp_pass_pflags_tri = {
   "pflags_tri", 0x000u, 0xffu, 100.0f, 16u, 16u, 365836u, 0u, 0u, vkray_rtp_groups_F_skip_triangles, 2u, 1,
};
static const VKRAY_RTP_PASS vkray_rtp_pass_pflags_aabb = {
   "pflags_aabb", 0x000u, 0xffu, 100.0f, 16u, 16u, 544615563u, 0u, 0u, vkray_rtp_groups_E_skip_procedural, 6u, 1,
};

/* 完整管线每个组里出现的着色器角色：0 号光线生成、1 与 2 号未命中、6 号可调用都是通用着色器，
 * 命中组 HG0 只有最近命中，HG1 有任意命中与最近命中，HG2 有相交与最近命中 */
#define VKRAY_RTP_ROLE_GENERAL 0x1u
#define VKRAY_RTP_ROLE_CLOSEST_HIT 0x2u
#define VKRAY_RTP_ROLE_ANY_HIT 0x4u
#define VKRAY_RTP_ROLE_INTERSECTION 0x8u
static const uint32_t vkray_rtp_group_roles[VKRAY_RTP_GROUPS] = {
   VKRAY_RTP_ROLE_GENERAL, VKRAY_RTP_ROLE_GENERAL, VKRAY_RTP_ROLE_GENERAL, VKRAY_RTP_ROLE_CLOSEST_HIT,
   VKRAY_RTP_ROLE_ANY_HIT | VKRAY_RTP_ROLE_CLOSEST_HIT,
   VKRAY_RTP_ROLE_INTERSECTION | VKRAY_RTP_ROLE_CLOSEST_HIT, VKRAY_RTP_ROLE_GENERAL,
};
static const VkShaderGroupShaderKHR vkray_rtp_role_shader[4] = {
   VK_SHADER_GROUP_SHADER_GENERAL_KHR, VK_SHADER_GROUP_SHADER_CLOSEST_HIT_KHR,
   VK_SHADER_GROUP_SHADER_ANY_HIT_KHR, VK_SHADER_GROUP_SHADER_INTERSECTION_KHR,
};

/* 光追管线组的一次提交：结束录制、提交并等 fence。超时或设备丢失时返回 0 并把当前项判失败，
 * 不终止进程（组内其余各项正常运行）；其余失败同样返回 0。第一、二段沿用 submit_wait 的做法 */
static int
rtp_submit(const char *what)
{
   VkSubmitInfo si;
   VkResult res;

   res = vkEndCommandBuffer(g.cmd);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkEndCommandBuffer(%s) -> %s (%d)\n", what, vk_result_str(res), (int)res);
      return 0;
   }
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   res = vkResetFences(g.dev, 1, &g.fence);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkResetFences(%s) -> %s (%d)\n", what, vk_result_str(res), (int)res);
      return 0;
   }
   g_step = what;
   printf("VKRAY progress step=\"%s\" submit\n", what);
   fflush(stdout);
   const double t0 = now_ms();
   res = vkQueueSubmit(g.queue, 1, &si, g.fence);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkQueueSubmit(%s) -> %s (%d); the subtest fails and the group continues\n", what,
             vk_result_str(res), (int)res);
      fflush(stdout);
      return 0;
   }
   res = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   if (res == VK_TIMEOUT) {
      printf("TIMEOUT: %s: fence not signaled after %.0f ms (vkGetFenceStatus -> %s); the subtest fails and the "
             "group continues\n",
             what, (double)g.timeout_ns / 1e6, vk_result_str(vkGetFenceStatus(g.dev, g.fence)));
      fflush(stdout);
      return 0;
   }
   if (res != VK_SUCCESS) {
      printf("ERROR: vkWaitForFences(%s) -> %s (%d); the subtest fails and the group continues\n", what,
             vk_result_str(res), (int)res);
      fflush(stdout);
      return 0;
   }
   res = vkQueueWaitIdle(g.queue);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkQueueWaitIdle(%s) -> %s (%d); the subtest fails and the group continues\n", what,
             vk_result_str(res), (int)res);
      fflush(stdout);
      return 0;
   }
   printf("VKRAY progress step=\"%s\" done ms=%.3f\n", what, now_ms() - t0);
   fflush(stdout);
   return 1;
}

/* 光追管线组自己的场景：两份底层结构与一份顶层结构。与加速结构组的场景相同，但实例 12 的
 * instanceShaderBindingTableRecordOffset 为 2（记录下标 2 即 HG2），其余三个实例为 0。
 * 单独建一套：既不依赖 build 一项，也不受 update 一项改动底层结构 0 的影响。
 * 失败时已打印原因并返回 0 */
static int
rtp_scene_create(void)
{
   VKRAY_RTP *p = &g.rtp;
   static const uint32_t sbt_off[VKRAY_INSTANCES] = { 0u, 0u, 2u, 0u };
   VkAccelerationStructureGeometryKHR b0[2], b1[1], tl[1];
   VkAccelerationStructureBuildRangeInfoKHR r0[2], r1[1], rt[1];
   VkAccelerationStructureBuildSizesInfoKHR sz0, sz1, szt;
   VkAccelerationStructureBuildGeometryInfoKHR info;
   const uint32_t max0[2] = { 1u, 1u };
   const uint32_t max1[1] = { 1u };
   const uint32_t maxt[1] = { VKRAY_INSTANCES };

   /* 顶点与 AABB 输入缓冲另开一份：加速结构组的 update 一项把它的顶点沿 z 平移 1，共用会改掉
    * 本组的期望值。内容与 scene_create 写进加速结构组的两块缓冲相同 */
   buf_create(&p->vtx, (VkDeviceSize)VKRAY_MAX_LEAVES * 3u * 3u * sizeof(float),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              "rtp scene vertices");
   buf_create(&p->aabb, (VkDeviceSize)VKRAY_MAX_LEAVES * 24u,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              "rtp scene aabbs");
   {
      float *v = (float *)p->vtx.map;
      VkAabbPositionsKHR *boxes = (VkAabbPositionsKHR *)p->aabb.map;

      for (uint32_t i = 0; i < VKRAY_MAX_LEAVES; i++) {
         v[i * 9u + 0u] = 0.0f;
         v[i * 9u + 1u] = 0.0f;
         v[i * 9u + 2u] = 0.0f;
         v[i * 9u + 3u] = 1.0f;
         v[i * 9u + 4u] = 0.0f;
         v[i * 9u + 5u] = 0.0f;
         v[i * 9u + 6u] = 0.0f;
         v[i * 9u + 7u] = 1.0f;
         v[i * 9u + 8u] = 0.0f;
         boxes[i].minX = vkray_box_min[0];
         boxes[i].minY = vkray_box_min[1];
         boxes[i].minZ = vkray_box_min[2];
         boxes[i].maxX = vkray_box_max[0];
         boxes[i].maxY = vkray_box_max[1];
         boxes[i].maxZ = vkray_box_max[2];
      }
      memcpy(v, vkray_tri_verts, sizeof(vkray_tri_verts));
      buf_flush(&p->vtx);
      buf_flush(&p->aabb);
   }

   /* 几何与加速结构组的两份底层结构逐项相同，地址取本组自己的输入缓冲 */
   geom_triangles(&b0[0], p->vtx.addr, 2u, VK_GEOMETRY_OPAQUE_BIT_KHR);
   geom_triangles(&b0[1], p->vtx.addr + 3u * 3u * sizeof(float), 2u, 0);
   memset(r0, 0, sizeof(r0));
   r0[0].primitiveCount = 1u;
   r0[1].primitiveCount = 1u;
   geom_aabbs(&b1[0], p->aabb.addr, 0);
   memset(r1, 0, sizeof(r1));
   r1[0].primitiveCount = 1u;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
   info.geometryCount = 2u;
   info.pGeometries = b0;
   build_sizes(&info, max0, &sz0);
   info.geometryCount = 1u;
   info.pGeometries = b1;
   build_sizes(&info, max1, &sz1);

   buf_create(&p->inst, (VkDeviceSize)VKRAY_INSTANCES * sizeof(VkAccelerationStructureInstanceKHR),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              "rtp scene instances");
   geom_instances(&tl[0], p->inst.addr, 0);
   memset(rt, 0, sizeof(rt));
   rt[0].primitiveCount = VKRAY_INSTANCES;
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
   info.geometryCount = 1u;
   info.pGeometries = tl;
   build_sizes(&info, maxt, &szt);

   as_create(&p->blas0, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz0.accelerationStructureSize,
             "rtp BLAS0 storage");
   as_create(&p->blas1, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz1.accelerationStructureSize,
             "rtp BLAS1 storage");
   as_create(&p->tlas, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, szt.accelerationStructureSize,
             "rtp TLAS storage");
   buf_create(&p->scratch[0], sz0.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "rtp BLAS0 scratch");
   buf_create(&p->scratch[1], sz1.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "rtp BLAS1 scratch");
   buf_create(&p->scratch[2], szt.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "rtp TLAS scratch");
   {
      VkAccelerationStructureInstanceKHR *inst = (VkAccelerationStructureInstanceKHR *)p->inst.map;
      VkDeviceAddress blas[2];
      blas[0] = p->blas0.addr;
      blas[1] = p->blas1.addr;
      for (uint32_t i = 0; i < VKRAY_INSTANCES; i++)
         inst_set(&inst[i], vkray_inst_table[i].id, vkray_inst_table[i].mask, sbt_off[i],
                  vkray_inst_table[i].scale, vkray_inst_table[i].tx, vkray_inst_table[i].ty,
                  vkray_inst_table[i].tz, blas[vkray_inst_table[i].blas]);
      buf_flush(&p->inst);
   }

   begin_record();
   record_build(&p->blas0, NULL, 0, b0, 2u, r0, scratch_addr(&p->scratch[0], sz0.buildScratchSize));
   record_build(&p->blas1, NULL, 0, b1, 1u, r1, scratch_addr(&p->scratch[1], sz1.buildScratchSize));
   record_build(&p->tlas, NULL, 0, tl, 1u, rt, scratch_addr(&p->scratch[2], szt.buildScratchSize));
   if (!rtp_submit("rtp build three structures (4 instances, instance 12 SBT record offset 2)"))
      return 0;

   printf("VKRAY rtp scene structure=BLAS0 address=0x%llx structure=BLAS1 address=0x%llx structure=TLAS "
          "address=0x%llx instance12RecordOffset=2\n",
          (unsigned long long)p->blas0.addr, (unsigned long long)p->blas1.addr, (unsigned long long)p->tlas.addr);
   if (p->blas0.addr == 0 || p->blas1.addr == 0 || p->tlas.addr == 0) {
      printf("ERROR: rtp scene: a structure has no device address (BLAS0=0x%llx BLAS1=0x%llx TLAS=0x%llx)\n",
             (unsigned long long)p->blas0.addr, (unsigned long long)p->blas1.addr,
             (unsigned long long)p->tlas.addr);
      return 0;
   }
   return 1;
}

/* 建完整管线（flat=0：九个阶段、七个组、递归深度 2）或单体管线（flat=1：八个阶段、六组、深度 1）。
 * dyn 作为 pDynamicState（rtp_stack 建带动态栈大小的那一份）；flags 进 ci.flags（两份管线各带一个
 * 跳过图元的标志，其余各份为 0）。失败时已打印原因并返回 0 */
static int
rtp_make_pipeline(int flat, VkPipeline *out, const VkPipelineDynamicStateCreateInfo *dyn, VkPipelineCreateFlags flags,
                  const char *what)
{
   VKRAY_RTP *p = &g.rtp;
   VkPipelineShaderStageCreateInfo st[9];
   VkRayTracingShaderGroupCreateInfoKHR gr[VKRAY_RTP_GROUPS];
   VkRayTracingPipelineCreateInfoKHR ci;
   const uint32_t group_count = flat ? VKRAY_RTP_GROUPS_FLAT : VKRAY_RTP_GROUPS;
   VkResult res;

   rtp_stage(&st[0], VK_SHADER_STAGE_RAYGEN_BIT_KHR, p->mod_rgen);
   rtp_stage(&st[1], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss0);
   rtp_stage(&st[2], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss1);
   rtp_stage(&st[3], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, flat ? p->mod_hg0_flat : p->mod_hg0);
   rtp_stage(&st[4], VK_SHADER_STAGE_ANY_HIT_BIT_KHR, p->mod_hg1_ahit);
   rtp_stage(&st[5], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg1_chit);
   rtp_stage(&st[6], VK_SHADER_STAGE_INTERSECTION_BIT_KHR, p->mod_hg2_isec);
   rtp_stage(&st[7], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg2_chit);
   if (!flat)
      rtp_stage(&st[8], VK_SHADER_STAGE_CALLABLE_BIT_KHR, p->mod_call);

   for (uint32_t i = 0; i < group_count; i++)
      rtp_group(&gr[i], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
   gr[VKRAY_RTP_RAYGEN].generalShader = 0u;
   gr[VKRAY_RTP_MISS0].generalShader = 1u;
   gr[VKRAY_RTP_MISS1].generalShader = 2u;
   gr[VKRAY_RTP_HIT0].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT0].closestHitShader = 3u;
   gr[VKRAY_RTP_HIT1].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT1].anyHitShader = 4u;
   gr[VKRAY_RTP_HIT1].closestHitShader = 5u;
   gr[VKRAY_RTP_HIT2].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT2].intersectionShader = 6u;
   gr[VKRAY_RTP_HIT2].closestHitShader = 7u;
   if (!flat)
      gr[VKRAY_RTP_CALLABLE].generalShader = 8u;

   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
   ci.stageCount = flat ? 8u : 9u;
   ci.pStages = st;
   ci.groupCount = group_count;
   ci.pGroups = gr;
   ci.maxPipelineRayRecursionDepth = flat ? 1u : 2u;
   ci.pDynamicState = dyn;
   ci.flags = flags;
   ci.layout = p->layout;
   res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &ci, NULL, out);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreateRayTracingPipelinesKHR(%s) -> %s (%d): stages=%u groups=%u depth=%u flags=0x%x\n", what,
             vk_result_str(res), (int)res, ci.stageCount, ci.groupCount, ci.maxPipelineRayRecursionDepth,
             (unsigned)flags);
      return 0;
   }
   return 1;
}

/* 四条表的组号与记录数：光线生成 0；未命中 1、2；命中 HG0、HG1、HG2 即 3、4、5；可调用 6。
 * 命中表的记录顺序与实例的 SBT 记录偏移相加（实例 12 用偏移 2 取 HG2）。单体管线的组号是它自己
 * 的 0～5，可调用表没有记录 */
static const uint32_t vkray_rtp_table_full[4][VKRAY_RTP_SBT_TAGS] = {
   { VKRAY_RTP_RAYGEN, 0u, 0u },
   { VKRAY_RTP_MISS0, VKRAY_RTP_MISS1, 0u },
   { VKRAY_RTP_HIT0, VKRAY_RTP_HIT1, VKRAY_RTP_HIT2 },
   { VKRAY_RTP_CALLABLE, 0u, 0u },
};
static const uint32_t vkray_rtp_recs_full[4] = { 1u, 2u, VKRAY_RTP_SBT_TAGS, 1u };
static const uint32_t vkray_rtp_table_flat[4][VKRAY_RTP_SBT_TAGS] = {
   { 0u, 0u, 0u },
   { 1u, 2u, 0u },
   { 3u, 4u, 5u },
   { 0u, 0u, 0u },
};
static const uint32_t vkray_rtp_recs_flat[4] = { 1u, 2u, VKRAY_RTP_SBT_TAGS, 0u };

/* 按一份管线的组句柄搭四条着色器表：四条表依次放在一块缓冲里，各表基址按 shaderGroupBaseAlignment
 * 向上取整，多开 VKRAY_RTP_SBT_PAD 字节让出取整的余量。命中记录的步长为 hit_stride、标签写在记录
 * 内的 hit_tag_off 处；两者为 0 时用缺省步长 rec_stride 与标签偏移 handle_size（rtp_stride 用 64 与
 * 32）。记录数为 0 的表不建，四个成员保持 0。失败时已打印原因并返回 0 */
static int
rtp_sbt_create(VKRAY_RTP_SBT *t, VkPipeline pipe, uint32_t group_count,
               const uint32_t groups[4][VKRAY_RTP_SBT_TAGS], const uint32_t recs[4], uint32_t hit_stride,
               uint32_t hit_tag_off, const char *what)
{
   VKRAY_RTP *p = &g.rtp;
   const uint32_t stride = p->rec_stride;
   const uint32_t hstride = hit_stride != 0u ? hit_stride : stride;
   const uint32_t htag = hit_tag_off != 0u ? hit_tag_off : p->handle_size;
   VkDeviceSize off[4];
   VkDeviceSize total = 0;
   VkDeviceAddress base;
   uint8_t *handles;
   uint8_t *sbt;
   VkResult res;

   memset(t, 0, sizeof(*t));
   handles = (uint8_t *)malloc((size_t)group_count * (size_t)p->handle_size);
   if (handles == NULL) {
      printf("ERROR: %s: no host memory for %u group handles of %u bytes\n", what, group_count, p->handle_size);
      return 0;
   }
   res = vkGetRayTracingShaderGroupHandlesKHR(g.dev, pipe, 0u, group_count,
                                             (size_t)group_count * (size_t)p->handle_size, handles);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkGetRayTracingShaderGroupHandlesKHR(%s groups=%u size=%u) -> %s (%d)\n", what, group_count,
             p->handle_size, vk_result_str(res), (int)res);
      free(handles);
      return 0;
   }

   for (uint32_t i = 0; i < 4u; i++) {
      total = align_up(total, p->base_align);
      off[i] = total;
      total += (VkDeviceSize)recs[i] * (i == 2u ? hstride : stride);
   }
   buf_create(&t->buf, total + VKRAY_RTP_SBT_PAD, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR, what);
   base = (VkDeviceAddress)align_up((uint64_t)t->buf.addr, p->base_align);
   sbt = (uint8_t *)t->buf.map + (size_t)(base - t->buf.addr);
   memset(sbt, 0, (size_t)total);
   for (uint32_t i = 0; i < 4u; i++) {
      for (uint32_t k = 0; k < recs[i]; k++) {
         uint8_t *rec = sbt + off[i] + (VkDeviceSize)k * (i == 2u ? hstride : stride);

         memcpy(rec, handles + (size_t)groups[i][k] * (size_t)p->handle_size, p->handle_size);
         if (i == 2u) {
            /* 命中记录句柄之后的应用数据：HG0 0x11、HG1 0x22、HG2 0x33 */
            const uint32_t tag = VKRAY_RTP_TAG_BASE * (k + 1u);

            memcpy(rec + htag, &tag, sizeof(tag));
         }
      }
   }
   buf_flush(&t->buf);
   free(handles);

   t->stride = stride;
   t->raygen.deviceAddress = base + off[0];
   t->raygen.size = (VkDeviceSize)recs[0] * stride;
   t->raygen.stride = stride;
   if (recs[1] != 0u) {
      t->miss.deviceAddress = base + off[1];
      t->miss.size = (VkDeviceSize)recs[1] * stride;
      t->miss.stride = stride;
   }
   if (recs[2] != 0u) {
      t->hit.deviceAddress = base + off[2];
      t->hit.size = (VkDeviceSize)recs[2] * hstride;
      t->hit.stride = hstride;
   }
   if (recs[3] != 0u) {
      t->callable.deviceAddress = base + off[3];
      t->callable.size = (VkDeviceSize)recs[3] * stride;
      t->callable.stride = stride;
   }
   return 1;
}

/* 记录缓冲先填 0xdeadbeef：部分网格与零派发的变体据此判哪些记录没有被写 */
static void
rtp_prefill(void)
{
   uint32_t *rec = (uint32_t *)g.rtp.records.map;

   for (uint32_t i = 0; i < VKRAY_RTP_RAYS * VKRAY_RTP_REC; i++)
      rec[i] = VKRAY_RTP_PREFILL;
   buf_flush(&g.rtp.records);
}

/* 绑管线、绑描述符集、写推常量；直接与两种间接派发共用 */
static void
rtp_bind(const VKRAY_RTP_PASS *pass, VkPipeline pipe)
{
   VKRAY_RTP *p = &g.rtp;
   VKRAY_RTP_PARAMS pc;

   pc.tmax = pass->tmax;
   pc.mask = pass->mask;
   pc.flags = pass->flags;
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipe);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, p->layout, 0, 1, &p->set, 0, NULL);
   vkCmdPushConstants(g.cmd, p->layout, VK_SHADER_STAGE_RAYGEN_BIT_KHR, 0, sizeof(pc), &pc);
}

/* 一次直接派发、一次提交、一次读回：返回记录缓冲的映射指针，提交没有完成时返回 NULL。
 * stack_size 非 0 时在追踪之前设置动态栈大小（带该动态状态的管线要求同一命令缓冲里先有这一条） */
static const uint32_t *
rtp_trace(const char *what, VkPipeline pipe, const VKRAY_RTP_SBT *t, const VKRAY_RTP_PASS *pass, uint32_t width,
          uint32_t height, uint32_t depth, uint32_t stack_size)
{
   rtp_prefill();
   begin_record();
   rtp_bind(pass, pipe);
   if (stack_size != 0u)
      vkCmdSetRayTracingPipelineStackSizeKHR(g.cmd, stack_size);
   vkCmdTraceRaysKHR(g.cmd, &t->raygen, &t->miss, &t->hit, &t->callable, width, height, depth);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&g.rtp.records);
   return (const uint32_t *)g.rtp.records.map;
}

/* vkCmdTraceRaysIndirectKHR 的一次：三个维度先由主机写进间接命令缓冲 */
static const uint32_t *
rtp_trace_indirect(const char *what, const VKRAY_RTP_PASS *pass, uint32_t width, uint32_t height, uint32_t depth)
{
   VKRAY_RTP *p = &g.rtp;
   VkTraceRaysIndirectCommandKHR cmd;

   cmd.width = width;
   cmd.height = height;
   cmd.depth = depth;
   memcpy(p->indirect.map, &cmd, sizeof(cmd));
   buf_flush(&p->indirect);
   rtp_prefill();
   begin_record();
   rtp_bind(pass, p->pipe);
   vkCmdTraceRaysIndirectKHR(g.cmd, &p->sbt.raygen, &p->sbt.miss, &p->sbt.hit, &p->sbt.callable, p->indirect.addr);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&p->records);
   return (const uint32_t *)p->records.map;
}

/* vkCmdTraceRaysIndirect2KHR 的一次：整份 VkTraceRaysIndirectCommand2KHR（四个表的地址、大小、步长
 * 与三个维度）由主机写进间接命令缓冲 */
static const uint32_t *
rtp_trace_indirect2(const char *what, const VKRAY_RTP_PASS *pass)
{
   VKRAY_RTP *p = &g.rtp;
   VkTraceRaysIndirectCommand2KHR cmd;

   memset(&cmd, 0, sizeof(cmd));
   cmd.raygenShaderRecordAddress = p->sbt.raygen.deviceAddress;
   cmd.raygenShaderRecordSize = p->sbt.raygen.size;
   cmd.missShaderBindingTableAddress = p->sbt.miss.deviceAddress;
   cmd.missShaderBindingTableSize = p->sbt.miss.size;
   cmd.missShaderBindingTableStride = p->sbt.miss.stride;
   cmd.hitShaderBindingTableAddress = p->sbt.hit.deviceAddress;
   cmd.hitShaderBindingTableSize = p->sbt.hit.size;
   cmd.hitShaderBindingTableStride = p->sbt.hit.stride;
   cmd.callableShaderBindingTableAddress = p->sbt.callable.deviceAddress;
   cmd.callableShaderBindingTableSize = p->sbt.callable.size;
   cmd.callableShaderBindingTableStride = p->sbt.callable.stride;
   cmd.width = pass->width;
   cmd.height = pass->height;
   cmd.depth = 1u;
   memcpy(p->indirect.map, &cmd, sizeof(cmd));
   buf_flush(&p->indirect);
   rtp_prefill();
   begin_record();
   rtp_bind(pass, p->pipe);
   vkCmdTraceRaysIndirect2KHR(g.cmd, p->indirect.addr);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&p->records);
   return (const uint32_t *)p->records.map;
}

/* 一遍的判定结果 */
typedef struct VKRAY_RTP_VERDICT {
   uint32_t groups;    /* 实测分组数 */
   uint32_t checksum;  /* 实测整数校验和 */
   uint32_t untouched; /* 保持预填值的记录条数 */
   uint32_t bad_groups;
   uint32_t bad_records;
   int ok;
} VKRAY_RTP_VERDICT;

typedef struct VKRAY_RTP_TALLY {
   uint32_t status;
   uint32_t cid;
   uint32_t geom;
   uint32_t second;
   uint32_t count;
} VKRAY_RTP_TALLY;

/* 一遍的判定：分组计数（状态、实例自定义号、几何号、第二条光线的实例自定义号）、保持预填值的
 * 记录条数与首条、整数校验和；参照表列出记录的遍另比首条记录（除 HitT 外逐字相同，
 * HitT 相差不超过 1e-5）。不通过时打印最多四条不符的分组或记录 */
static VKRAY_RTP_VERDICT
rtp_settle(const char *test, const VKRAY_RTP_PASS *p, const uint32_t *rec)
{
   VKRAY_RTP_TALLY tally[VKRAY_RTP_GROUPS_MAX];
   VKRAY_RTP_VERDICT v;
   char groups[VKRAY_RTP_GROUPS_TEXT];
   size_t used = 0;
   uint32_t n = 0, r, k, j;
   uint32_t untouched = 0, first_untouched = UINT32_MAX;

   memset(&v, 0, sizeof(v));
   memset(tally, 0, sizeof(tally));
   for (r = 0; r < VKRAY_RTP_RAYS; r++) {
      const uint32_t *one = rec + (size_t)r * VKRAY_RTP_REC;
      int all_prefill = 1;

      for (k = 0; k < VKRAY_RTP_REC; k++) {
         if (k != 5u)
            v.checksum = (uint32_t)((v.checksum + (uint64_t)(k + 1u) * one[k]) & 0xffffffffu);
         if (one[k] != VKRAY_RTP_PREFILL)
            all_prefill = 0;
      }
      if (all_prefill) {
         untouched++;
         if (first_untouched == UINT32_MAX)
            first_untouched = r;
         continue;
      }
      for (k = 0; k < n; k++)
         if (tally[k].status == one[0] && tally[k].cid == one[1] && tally[k].geom == one[4] &&
             tally[k].second == (one[7] & 0xffffu)) {
            tally[k].count++;
            break;
         }
      if (k == n && n < VKRAY_RTP_GROUPS_MAX) {
         tally[n].status = one[0];
         tally[n].cid = one[1];
         tally[n].geom = one[4];
         tally[n].second = one[7] & 0xffffu;
         tally[n].count = 1u;
         n++;
      }
   }
   groups[0] = '\0';
   for (k = 0; k < n; k++) {
      const int wrote = snprintf(groups + used, sizeof(groups) - used, "%s%u/%u/%u/%u:%u", k ? "," : "",
                                 tally[k].status, tally[k].cid, tally[k].geom, tally[k].second, tally[k].count);

      if (wrote < 0 || (size_t)wrote >= sizeof(groups) - used)
         break;
      used += (size_t)wrote;
   }

   for (k = 0; k < p->group_count; k++) {
      for (j = 0; j < n; j++)
         if (tally[j].status == p->groups[k].status && tally[j].cid == p->groups[k].cid &&
             tally[j].geom == p->groups[k].geom && tally[j].second == p->groups[k].second)
            break;
      if (j == n || tally[j].count != p->groups[k].count) {
         v.bad_groups++;
         if (v.bad_groups <= 4u)
            printf("VKRAY rtp group test=%s pass=%s want=%u/%u/%u/%u:%u got=%s\n", test, p->name,
                   p->groups[k].status, p->groups[k].cid, p->groups[k].geom, p->groups[k].second,
                   p->groups[k].count, groups);
      }
   }
   if (n != p->group_count)
      v.bad_groups++;
   if (untouched != p->untouched)
      v.bad_groups++;
   if (p->untouched != 0u && first_untouched != p->untouched_first)
      v.bad_groups++;

   if (p->has_records) {
      for (k = 0; k < p->group_count; k++) {
         const uint32_t *one = rec + (size_t)p->groups[k].first_ray * VKRAY_RTP_REC;
         const float dt = rq_asfloat(one[5]) - p->groups[k].t;
         int bad = 0;

         for (j = 0; j < VKRAY_RTP_REC; j++)
            if (j != 5u && one[j] != p->groups[k].rec[j])
               bad = 1;
         if (!(dt <= 1e-5f && dt >= -1e-5f))
            bad = 1;
         if (!bad)
            continue;
         v.bad_records++;
         if (v.bad_records <= 4u) {
            char got_text[128], want_text[128];

            rq_record_text(one, got_text, sizeof(got_text));
            rq_record_text(p->groups[k].rec, want_text, sizeof(want_text));
            printf("VKRAY rtp record test=%s pass=%s ray=%u got=%s want=%s got_t=%.6f want_t=%.6f\n", test, p->name,
                   p->groups[k].first_ray, got_text, want_text, (double)rq_asfloat(one[5]),
                   (double)p->groups[k].t);
         }
      }
   }

   v.groups = n;
   v.untouched = untouched;
   v.ok = v.bad_groups == 0u && v.bad_records == 0u && v.checksum == p->checksum;
   printf("VKRAY rtp test=%s pass=%s records=%u groups=%s groups_n=%u expect_groups=%u untouched=%u "
          "expect_untouched=%u checksum=%u expect_checksum=%u bad_groups=%u bad_records=%u\n",
          test, p->name, VKRAY_RTP_RAYS, groups, n, p->group_count, untouched, p->untouched, v.checksum,
          p->checksum, v.bad_groups, v.bad_records);
   fflush(stdout);
   return v;
}

/* 返回 1 = 判据全部相符，0 = 判据不符，-1 = 提交没有完成 */
static int
rtp_apply(const char *test, const VKRAY_RTP_PASS *p, const uint32_t *rec, VKRAY_RTP_VERDICT *v)
{
   memset(v, 0, sizeof(*v));
   if (rec == NULL)
      return -1;
   *v = rtp_settle(test, p, rec);
   return v->ok ? 1 : 0;
}

/* 一项的 TEST 行：提交未完成时只写原因（上一行已打印），判据不符时写明各项计数 */
static void
rtp_emit(const char *test, const VKRAY_RTP_PASS *p, int verdict, const VKRAY_RTP_VERDICT *v)
{
   if (verdict < 0) {
      test_line(test, 0, "%s: the submission did not complete (reason above)", p->name);
      return;
   }
   test_line(test, verdict != 0,
             "%s checksum=%u expect=%u groups=%u expect_groups=%u untouched=%u expect_untouched=%u "
             "bad_groups=%u bad_records=%u",
             p->name, v->checksum, p->checksum, v->groups, p->group_count, v->untouched, p->untouched, v->bad_groups,
             v->bad_records);
}

/* 一项直接派发：派发尺寸与 tmax 取自期望表，深度为 1 */
static void
rtp_check_direct(const char *test, const VKRAY_RTP_PASS *p, VkPipeline pipe, const VKRAY_RTP_SBT *t,
                 uint32_t stack_size)
{
   VKRAY_RTP_VERDICT v;
   const int verdict =
      rtp_apply(test, p, rtp_trace(test, pipe, t, p, p->width, p->height, 1u, stack_size), &v);

   rtp_emit(test, p, verdict, &v);
}

/* 建光追管线组的场景、描述符集、管线布局、十个着色器模块、两份管线、组句柄与三份着色器表。
 * 返回 1 表示这一组可以运行；失败时已打印原因，调用方判组内各项不通过 */
static int
rtp_create(void)
{
   VKRAY_RTP *p = &g.rtp;
   VkResult res;

   p->handle_size = g.rtp_props.shaderGroupHandleSize;
   p->handle_align = g.rtp_props.shaderGroupHandleAlignment != 0u ? g.rtp_props.shaderGroupHandleAlignment : 1u;
   p->base_align = g.rtp_props.shaderGroupBaseAlignment != 0u ? g.rtp_props.shaderGroupBaseAlignment : 1u;
   p->rec_stride = (uint32_t)align_up(p->handle_size + VKRAY_RTP_APP_DATA, p->handle_align);
   if (p->handle_size == 0u || p->rec_stride == 0u) {
      printf("ERROR: rtp shader group properties: shaderGroupHandleSize=%u shaderGroupHandleAlignment=%u\n",
             p->handle_size, g.rtp_props.shaderGroupHandleAlignment);
      return 0;
   }
   if (!rtp_scene_create())
      return 0;

   /* 描述符集：0 号加速结构（光线生成与 HG0 的最近命中读），1 号记录缓冲（只有光线生成写） */
   VkDescriptorSetLayoutBinding bind[2];
   memset(bind, 0, sizeof(bind));
   bind[0].binding = 0;
   bind[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   bind[0].descriptorCount = 1;
   bind[0].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_MISS_BIT_KHR |
                        VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR | VK_SHADER_STAGE_ANY_HIT_BIT_KHR |
                        VK_SHADER_STAGE_INTERSECTION_BIT_KHR;
   bind[1].binding = 1;
   bind[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   bind[1].descriptorCount = 1;
   bind[1].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   VkDescriptorSetLayoutCreateInfo sl;
   memset(&sl, 0, sizeof(sl));
   sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   sl.bindingCount = 2;
   sl.pBindings = bind;
   res = vkCreateDescriptorSetLayout(g.dev, &sl, NULL, &p->set_layout);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreateDescriptorSetLayout(rtp) -> %s (%d)\n", vk_result_str(res), (int)res);
      return 0;
   }

   VkPushConstantRange pcr;
   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   pcr.offset = 0;
   pcr.size = (uint32_t)sizeof(VKRAY_RTP_PARAMS);
   VkPipelineLayoutCreateInfo pli;
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1;
   pli.pSetLayouts = &p->set_layout;
   pli.pushConstantRangeCount = 1;
   pli.pPushConstantRanges = &pcr;
   res = vkCreatePipelineLayout(g.dev, &pli, NULL, &p->layout);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreatePipelineLayout(rtp) -> %s (%d)\n", vk_result_str(res), (int)res);
      return 0;
   }

   /* 记录缓冲与描述符：256 条 × 8 个 uint */
   buf_create(&p->records, (VkDeviceSize)VKRAY_RTP_RAYS * VKRAY_RTP_REC * sizeof(uint32_t),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "rtp records");
   VkDescriptorPoolSize dps[2];
   memset(dps, 0, sizeof(dps));
   dps[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   dps[0].descriptorCount = 1;
   dps[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   dps[1].descriptorCount = 1;
   VkDescriptorPoolCreateInfo dpci;
   memset(&dpci, 0, sizeof(dpci));
   dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpci.maxSets = 1;
   dpci.poolSizeCount = 2;
   dpci.pPoolSizes = dps;
   res = vkCreateDescriptorPool(g.dev, &dpci, NULL, &p->pool);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreateDescriptorPool(rtp) -> %s (%d)\n", vk_result_str(res), (int)res);
      return 0;
   }
   VkDescriptorSetAllocateInfo dsai;
   memset(&dsai, 0, sizeof(dsai));
   dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   dsai.descriptorPool = p->pool;
   dsai.descriptorSetCount = 1;
   dsai.pSetLayouts = &p->set_layout;
   res = vkAllocateDescriptorSets(g.dev, &dsai, &p->set);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkAllocateDescriptorSets(rtp) -> %s (%d)\n", vk_result_str(res), (int)res);
      return 0;
   }
   {
      VkAccelerationStructureKHR as = p->tlas.as;
      VkWriteDescriptorSetAccelerationStructureKHR was;
      VkWriteDescriptorSet wa;

      memset(&was, 0, sizeof(was));
      was.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
      was.accelerationStructureCount = 1;
      was.pAccelerationStructures = &as;
      memset(&wa, 0, sizeof(wa));
      wa.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wa.pNext = &was;
      wa.dstSet = p->set;
      wa.dstBinding = 0;
      wa.descriptorCount = 1;
      wa.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
      vkUpdateDescriptorSets(g.dev, 1, &wa, 0, NULL);
   }
   {
      VkDescriptorBufferInfo bi;
      VkWriteDescriptorSet wb;

      memset(&bi, 0, sizeof(bi));
      bi.buffer = p->records.buf;
      bi.offset = 0;
      bi.range = VK_WHOLE_SIZE;
      memset(&wb, 0, sizeof(wb));
      wb.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wb.dstSet = p->set;
      wb.dstBinding = 1;
      wb.descriptorCount = 1;
      wb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      wb.pBufferInfo = &bi;
      vkUpdateDescriptorSets(g.dev, 1, &wb, 0, NULL);
   }

   p->mod_rgen = vkray_module(rtp_rgen_spv, RTP_RGEN_SPV_WORDS, "rtp.rgen");
   p->mod_hg0 = vkray_module(rtp_hg0_rchit_spv, RTP_HG0_RCHIT_SPV_WORDS, "rtp_hg0.rchit");
   p->mod_hg0_flat = vkray_module(rtp_hg0_flat_rchit_spv, RTP_HG0_FLAT_RCHIT_SPV_WORDS, "rtp_hg0_flat.rchit");
   p->mod_hg1_ahit = vkray_module(rtp_hg1_rahit_spv, RTP_HG1_RAHIT_SPV_WORDS, "rtp_hg1.rahit");
   p->mod_hg1_chit = vkray_module(rtp_hg1_rchit_spv, RTP_HG1_RCHIT_SPV_WORDS, "rtp_hg1.rchit");
   p->mod_hg2_isec = vkray_module(rtp_hg2_rint_spv, RTP_HG2_RINT_SPV_WORDS, "rtp_hg2.rint");
   p->mod_hg2_chit = vkray_module(rtp_hg2_rchit_spv, RTP_HG2_RCHIT_SPV_WORDS, "rtp_hg2.rchit");
   p->mod_miss0 = vkray_module(rtp_miss0_rmiss_spv, RTP_MISS0_RMISS_SPV_WORDS, "rtp_miss0.rmiss");
   p->mod_miss1 = vkray_module(rtp_miss1_rmiss_spv, RTP_MISS1_RMISS_SPV_WORDS, "rtp_miss1.rmiss");
   p->mod_call = vkray_module(rtp_call_rcall_spv, RTP_CALL_RCALL_SPV_WORDS, "rtp_call.rcall");
   if (p->mod_rgen == VK_NULL_HANDLE || p->mod_hg0 == VK_NULL_HANDLE || p->mod_hg0_flat == VK_NULL_HANDLE ||
       p->mod_hg1_ahit == VK_NULL_HANDLE || p->mod_hg1_chit == VK_NULL_HANDLE ||
       p->mod_hg2_isec == VK_NULL_HANDLE || p->mod_hg2_chit == VK_NULL_HANDLE ||
       p->mod_miss0 == VK_NULL_HANDLE || p->mod_miss1 == VK_NULL_HANDLE || p->mod_call == VK_NULL_HANDLE)
      return 0;

   if (!rtp_make_pipeline(0, &p->pipe, NULL, 0u, "rtp"))
      return 0;
   if (!rtp_make_pipeline(1, &p->pipe_flat, NULL, 0u, "rtp_flat"))
      return 0;
   /* 两份带跳过图元标志的完整管线：阶段、组与递归深度都与 p->pipe 相同，只多一位建管线的标志 */
   if (!rtp_make_pipeline(0, &p->pipe_skip_tri, NULL, VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR,
                         "rtp_pflags_tri"))
      return 0;
   if (!rtp_make_pipeline(0, &p->pipe_skip_aabb, NULL, VK_PIPELINE_CREATE_RAY_TRACING_SKIP_AABBS_BIT_KHR,
                         "rtp_pflags_aabb"))
      return 0;

   /* 组句柄：完整管线的七个组，rtp_handles 一项打印它们；各份着色器表各自查询所用管线的句柄 */
   buf_create(&p->handles, (VkDeviceSize)VKRAY_RTP_GROUPS * p->handle_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              "rtp group handles");
   res = vkGetRayTracingShaderGroupHandlesKHR(g.dev, p->pipe, 0, VKRAY_RTP_GROUPS,
                                             (size_t)VKRAY_RTP_GROUPS * p->handle_size, p->handles.map);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkGetRayTracingShaderGroupHandlesKHR(groups=%u size=%u) -> %s (%d)\n", VKRAY_RTP_GROUPS,
             p->handle_size, vk_result_str(res), (int)res);
      return 0;
   }

   if (!rtp_sbt_create(&p->sbt, p->pipe, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full, 0u, 0u,
                       "rtp shader binding table"))
      return 0;
   if (!rtp_sbt_create(&p->sbt_flat, p->pipe_flat, VKRAY_RTP_GROUPS_FLAT, vkray_rtp_table_flat,
                       vkray_rtp_recs_flat, 0u, 0u, "rtp_flat shader binding table"))
      return 0;
   if (!rtp_sbt_create(&p->sbt_stride, p->pipe, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full,
                       VKRAY_RTP_HIT_STRIDE, VKRAY_RTP_HIT_TAG_OFF, "rtp_stride hit table"))
      return 0;
   if (!rtp_sbt_create(&p->sbt_skip_tri, p->pipe_skip_tri, VKRAY_RTP_GROUPS, vkray_rtp_table_full,
                       vkray_rtp_recs_full, 0u, 0u, "rtp_pflags_tri shader binding table"))
      return 0;
   if (!rtp_sbt_create(&p->sbt_skip_aabb, p->pipe_skip_aabb, VKRAY_RTP_GROUPS, vkray_rtp_table_full,
                       vkray_rtp_recs_full, 0u, 0u, "rtp_pflags_aabb shader binding table"))
      return 0;
   /* 间接派发的命令缓冲：两种间接命令结构都不超过 100 字节 */
   buf_create(&p->indirect, VKRAY_RTP_INDIRECT_BYTES, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, "rtp indirect command");

   printf("VKRAY rtp pipeline full groups=%u stages=9 depth=2; flat groups=%u stages=8 depth=1\n",
          VKRAY_RTP_GROUPS, VKRAY_RTP_GROUPS_FLAT);
   printf("VKRAY rtp pflags pipelines skipTriangles=0x%x skipAabbs=0x%x\n",
          (unsigned)VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR,
          (unsigned)VK_PIPELINE_CREATE_RAY_TRACING_SKIP_AABBS_BIT_KHR);
   printf("VKRAY rtp sbt handleSize=%u handleAlignment=%u baseAlignment=%u stride=%u raygen=0x%llx miss=0x%llx "
          "hit=0x%llx callable=0x%llx\n",
          p->handle_size, p->handle_align, p->base_align, p->rec_stride,
          (unsigned long long)p->sbt.raygen.deviceAddress, (unsigned long long)p->sbt.miss.deviceAddress,
          (unsigned long long)p->sbt.hit.deviceAddress, (unsigned long long)p->sbt.callable.deviceAddress);
   printf("VKRAY rtp sbt_stride hitStride=%u tagOffset=%u hitAddress=0x%llx\n", VKRAY_RTP_HIT_STRIDE,
          VKRAY_RTP_HIT_TAG_OFF, (unsigned long long)p->sbt_stride.hit.deviceAddress);
   return 1;
}

static void
rtp_destroy(void)
{
   VKRAY_RTP *p = &g.rtp;

   if (g.dev != VK_NULL_HANDLE) {
      buf_destroy(&p->handles);
      buf_destroy(&p->records);
      buf_destroy(&p->indirect);
      buf_destroy(&p->sbt.buf);
      buf_destroy(&p->sbt_flat.buf);
      buf_destroy(&p->sbt_stride.buf);
      buf_destroy(&p->sbt_dyn.buf);
      buf_destroy(&p->sbt_lib.buf);
      buf_destroy(&p->sbt_skip_tri.buf);
      buf_destroy(&p->sbt_skip_aabb.buf);
      if (p->pipe_linked != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe_linked, NULL);
      if (p->pipe_dyn != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe_dyn, NULL);
      if (p->lib1 != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->lib1, NULL);
      if (p->lib2 != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->lib2, NULL);
      if (p->pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe, NULL);
      if (p->pipe_flat != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe_flat, NULL);
      if (p->pipe_skip_tri != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe_skip_tri, NULL);
      if (p->pipe_skip_aabb != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, p->pipe_skip_aabb, NULL);
      if (p->pool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, p->pool, NULL);
      VkShaderModule mods[10];
      mods[0] = p->mod_rgen;
      mods[1] = p->mod_hg0;
      mods[2] = p->mod_hg0_flat;
      mods[3] = p->mod_hg1_ahit;
      mods[4] = p->mod_hg1_chit;
      mods[5] = p->mod_hg2_isec;
      mods[6] = p->mod_hg2_chit;
      mods[7] = p->mod_miss0;
      mods[8] = p->mod_miss1;
      mods[9] = p->mod_call;
      for (uint32_t i = 0; i < 10u; i++)
         if (mods[i] != VK_NULL_HANDLE)
            vkDestroyShaderModule(g.dev, mods[i], NULL);
      if (p->layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, p->layout, NULL);
      if (p->set_layout != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, p->set_layout, NULL);
      for (int i = 2; i >= 0; i--)
         buf_destroy(&p->scratch[i]);
      buf_destroy(&p->inst);
      buf_destroy(&p->vtx);
      buf_destroy(&p->aabb);
      as_destroy(&p->tlas);
      as_destroy(&p->blas1);
      as_destroy(&p->blas0);
   }
   memset(p, 0, sizeof(*p));
}

/* 打印光追管线的特性与属性，缺省判规范的下限与上限，-strict 时另判等于本驱动要报的取值 */
static void
run_rtp_caps(void)
{
   const VkPhysicalDeviceRayTracingPipelinePropertiesKHR *pp = &g.rtp_props;

   printf("VKRAY rtp caps extension VK_KHR_ray_tracing_pipeline=%s\n", g.ext_rtp ? "present" : "missing");
   printf("VKRAY rtp caps extensions VK_KHR_pipeline_library=%s VK_KHR_pipeline_library_group_handles=%s "
          "pipelineLibraryGroupHandles=%u\n",
          g.ext_plib ? "present" : "missing", g.ext_plib_handles ? "present" : "missing",
          (unsigned)g.plib_handles_feat.pipelineLibraryGroupHandles);
   printf("VKRAY rtp caps features rayTracingPipeline=%u shaderGroupHandleCaptureReplay=%u "
          "shaderGroupHandleCaptureReplayMixed=%u traceRaysIndirect=%u primitiveCulling=%u\n",
          (unsigned)g.rtp_feat.rayTracingPipeline, (unsigned)g.rtp_feat.rayTracingPipelineShaderGroupHandleCaptureReplay,
          (unsigned)g.rtp_feat.rayTracingPipelineShaderGroupHandleCaptureReplayMixed,
          (unsigned)g.rtp_feat.rayTracingPipelineTraceRaysIndirect, (unsigned)g.rtp_feat.rayTraversalPrimitiveCulling);
   printf("VKRAY rtp caps properties shaderGroupHandleSize=%u maxRayRecursionDepth=%u maxShaderGroupStride=%u "
          "shaderGroupBaseAlignment=%u\n",
          pp->shaderGroupHandleSize, pp->maxRayRecursionDepth, pp->maxShaderGroupStride, pp->shaderGroupBaseAlignment);
   printf("VKRAY rtp caps properties shaderGroupHandleCaptureReplaySize=%u maxRayDispatchInvocationCount=%u "
          "shaderGroupHandleAlignment=%u maxRayHitAttributeSize=%u\n",
          pp->shaderGroupHandleCaptureReplaySize, pp->maxRayDispatchInvocationCount, pp->shaderGroupHandleAlignment,
          pp->maxRayHitAttributeSize);

   /* 规范的下限与上限（limits.adoc 的 ray tracing pipeline 与 acceleration structure 两段） */
   int ok = g.rtp_feat.rayTracingPipeline == VK_TRUE && pp->shaderGroupHandleSize == 32u &&
            pp->maxRayRecursionDepth >= 1u && pp->maxShaderGroupStride >= 4096u &&
            pp->shaderGroupBaseAlignment <= 64u && is_pow2(pp->shaderGroupBaseAlignment) &&
            pp->shaderGroupHandleCaptureReplaySize <= 64u &&
            pp->maxRayDispatchInvocationCount >= (1u << 30) && pp->shaderGroupHandleAlignment <= 32u &&
            is_pow2(pp->shaderGroupHandleAlignment) && pp->maxRayHitAttributeSize >= 32u;
   int strict_ok = 1;
   if (g.strict) {
      /* 本驱动要报的取值：组句柄 32、递归深度 31（第三段要用）、组步长 16384、基址对齐 32、
       * 句柄对齐 16、不报捕获重放、派发调用数 2^30、命中属性 32 */
      strict_ok = pp->shaderGroupHandleSize == 32u && pp->maxRayRecursionDepth == 31u &&
                  pp->maxShaderGroupStride == 16384u && pp->shaderGroupBaseAlignment == 32u &&
                  pp->shaderGroupHandleAlignment == 16u && pp->shaderGroupHandleCaptureReplaySize == 0u &&
                  pp->maxRayDispatchInvocationCount == (1u << 30) && pp->maxRayHitAttributeSize == 32u;
   }
   test_line("rtp_caps", ok && strict_ok,
             "rayTracingPipeline=%u handleSize=%u depth=%u stride=%u baseAlign=%u handleAlign=%u invocations=%u "
             "hitAttr=%u captureReplaySize=%u (spec limits%s)",
             (unsigned)g.rtp_feat.rayTracingPipeline, pp->shaderGroupHandleSize, pp->maxRayRecursionDepth,
             pp->maxShaderGroupStride, pp->shaderGroupBaseAlignment, pp->shaderGroupHandleAlignment,
             pp->maxRayDispatchInvocationCount, pp->maxRayHitAttributeSize, pp->shaderGroupHandleCaptureReplaySize,
             g.strict ? " and the values this driver should report" : "");
}

/* 七个组句柄与着色器表：句柄两两不同、都不全为 0（-strict 时另判前 4 字节非 0、其余为 0）；
 * 表里的句柄与查询到的逐字节相同，命中记录的标签按 0x11、0x22、0x33 递增，基址与步长按属性对齐 */
static void
run_rtp_handles(void)
{
   VKRAY_RTP *p = &g.rtp;
   const uint8_t *h = (const uint8_t *)p->handles.map;
   int distinct = 1, nonzero = 1, strict_ok = 1, sbt_ok = 1;

   for (uint32_t i = 0; i < VKRAY_RTP_GROUPS; i++) {
      int any = 0;
      for (uint32_t b = 0; b < p->handle_size; b++)
         any |= h[(size_t)i * p->handle_size + b] != 0;
      nonzero &= any;
      printf("VKRAY rtp handle group=%u", i);
      for (uint32_t b = 0; b < p->handle_size; b++)
         printf("%s%02x", b % 4u == 0u ? " " : "", h[(size_t)i * p->handle_size + b]);
      printf("\n");
      if (g.strict) {
         int head = 0;
         for (uint32_t b = 0; b < p->handle_size; b++) {
            const uint8_t v = h[(size_t)i * p->handle_size + b];
            if (b < 4u)
               head |= v != 0;
            else if (v != 0)
               strict_ok = 0;
         }
         strict_ok &= head;
      }
      for (uint32_t j = 0; j < i; j++)
         if (memcmp(h + (size_t)i * p->handle_size, h + (size_t)j * p->handle_size, p->handle_size) == 0)
            distinct = 0;
   }

   /* 四条表：组号与记录数与 vkray_rtp_table_full、vkray_rtp_recs_full 相同。表的内容按各表的设备地址
    * 换算回映射指针（表的基址在缓冲内按 shaderGroupBaseAlignment 向上取整），逐条与句柄比较；
    * 命中记录在句柄之后有一个 uint 的标签 */
   const VkStridedDeviceAddressRegionKHR *regions[4] = { &p->sbt.raygen, &p->sbt.miss, &p->sbt.hit,
                                                         &p->sbt.callable };
   for (uint32_t t = 0; t < 4u; t++) {
      const VkStridedDeviceAddressRegionKHR *r = regions[t];
      sbt_ok &= r->stride == p->rec_stride && r->stride % p->handle_align == 0u && r->stride >= p->handle_size &&
                r->deviceAddress % p->base_align == 0u &&
                r->size == (VkDeviceSize)vkray_rtp_recs_full[t] * p->rec_stride;
      const uint8_t *rec0 = (const uint8_t *)p->sbt.buf.map + (size_t)(r->deviceAddress - p->sbt.buf.addr);
      for (uint32_t k = 0; k < vkray_rtp_recs_full[t]; k++) {
         const uint8_t *rec = rec0 + (size_t)k * r->stride;
         sbt_ok &= memcmp(rec, h + (size_t)vkray_rtp_table_full[t][k] * p->handle_size, p->handle_size) == 0;
         if (t == 2u) {
            uint32_t tag = 0;
            memcpy(&tag, rec + p->handle_size, sizeof(tag));
            sbt_ok &= tag == VKRAY_RTP_TAG_BASE * (k + 1u);
         }
      }
   }
   test_line("rtp_handles", nonzero && distinct && strict_ok && sbt_ok,
             "groups=%u handleSize=%u distinct=%d nonzero=%d sbt=%d%s", VKRAY_RTP_GROUPS, p->handle_size, distinct,
             nonzero, sbt_ok, g.strict ? " strict=on" : "");
}

/* 九遍：A、B、C、E、F、G、H、I、J。名字取自 vkray_test_names 的 rtp 一段（前两项是 caps 与
 * handles，其后才是九遍） */
static void
run_rtp_passes(void)
{
   for (uint32_t i = 0; i < VKRAY_RTP_PASSES; i++)
      rtp_check_direct(vkray_test_names[VKRAY_TESTS_FIRST_RTP + 2u + i], &vkray_rtp_passes[i], g.rtp.pipe,
                       &g.rtp.sbt, 0u);
}

/* 单体变体的 A 遍：单体管线与它的着色器表，判据照 "variant flat_A" 的参照值 */
static void
run_rtp_flat(void)
{
   rtp_check_direct("rtp_flat_A", &vkray_rtp_pass_flat_A, g.rtp.pipe_flat, &g.rtp.sbt_flat, 0u);
}

/* 部分网格：A 遍派发 13×7，其余 165 条记录保持预填值 */
static void
run_rtp_partial(void)
{
   rtp_check_direct("rtp_partial", &vkray_rtp_pass_partial, g.rtp.pipe, &g.rtp.sbt, 0u);
}

/* 命中表的步长为 64、记录数据（标签）在第 32 字节：结果与 rtp_A 相同 */
static void
run_rtp_stride(void)
{
   rtp_check_direct("rtp_stride", &vkray_rtp_passes[0], g.rtp.pipe, &g.rtp.sbt_stride, 0u);
}

/* 判定的三种结果写成一行说明 */
static const char *
rtp_verdict_text(int verdict)
{
   return verdict < 0 ? "not_completed" : verdict != 0 ? "match" : "mismatch";
}

/* vkCmdTraceRaysIndirectKHR：三个维度 16、16、1 放在设备缓冲里，判据同 rtp_A；再一次 13、7、1，
 * 判据同 rtp_partial；再一次 0、16、1，判整份缓冲保持预填值 */
static void
run_rtp_indirect(void)
{
   const char *test = "rtp_indirect";
   const VKRAY_RTP_PASS *a = &vkray_rtp_passes[0];
   const VKRAY_RTP_PASS *partial = &vkray_rtp_pass_partial;
   const VKRAY_RTP_PASS *zero = &vkray_rtp_pass_zero;
   VKRAY_RTP_VERDICT v16, v13, v0;
   int ok16, ok13, ok0;

   if (vkCmdTraceRaysIndirectKHR == NULL || g.rtp_feat.rayTracingPipelineTraceRaysIndirect != VK_TRUE) {
      skip_line(test, "reason=rayTracingPipelineTraceRaysIndirect=%u vkCmdTraceRaysIndirectKHR=%s",
                (unsigned)g.rtp_feat.rayTracingPipelineTraceRaysIndirect,
                vkCmdTraceRaysIndirectKHR != NULL ? "present" : "missing");
      return;
   }

   ok16 = rtp_apply(test, a, rtp_trace_indirect("rtp_indirect 16x16x1", a, 16u, 16u, 1u), &v16);
   ok13 = rtp_apply(test, partial, rtp_trace_indirect("rtp_indirect 13x7x1", partial, 13u, 7u, 1u), &v13);
   ok0 = rtp_apply(test, zero, rtp_trace_indirect("rtp_indirect 0x16x1", zero, 0u, 16u, 1u), &v0);
   test_line(test, ok16 == 1 && ok13 == 1 && ok0 == 1,
             "16x16x1 %s checksum=%u expect=%u groups=%u expect=%u; 13x7x1 %s checksum=%u expect=%u untouched=%u "
             "expect=%u; 0x16x1 %s untouched=%u expect=%u",
             rtp_verdict_text(ok16), v16.checksum, a->checksum, v16.groups, a->group_count, rtp_verdict_text(ok13),
             v13.checksum, partial->checksum, v13.untouched, partial->untouched, rtp_verdict_text(ok0), v0.untouched,
             zero->untouched);
}

/* vkCmdTraceRaysIndirect2KHR：整份 VkTraceRaysIndirectCommand2KHR 放在设备缓冲里，判据同 rtp_A */
static void
run_rtp_indirect2(void)
{
   const char *test = "rtp_indirect2";
   const VKRAY_RTP_PASS *a = &vkray_rtp_passes[0];
   VKRAY_RTP_VERDICT v;

   if (vkCmdTraceRaysIndirect2KHR == NULL || g.rt1_feat.rayTracingPipelineTraceRaysIndirect2 != VK_TRUE) {
      skip_line(test, "reason=rayTracingPipelineTraceRaysIndirect2=%u vkCmdTraceRaysIndirect2KHR=%s "
                      "VK_KHR_ray_tracing_maintenance1=%s",
                (unsigned)g.rt1_feat.rayTracingPipelineTraceRaysIndirect2,
                vkCmdTraceRaysIndirect2KHR != NULL ? "present" : "missing",
                g.ext_maint1 ? "present" : "missing");
      return;
   }
   rtp_emit(test, a, rtp_apply(test, a, rtp_trace_indirect2(test, a), &v), &v);
}

/* 管线库：库 1 含光线生成与两个未命中，库 2 含三个命中组与可调用着色器，链接成最终管线
 * （pLibraryInterface 的载荷 36 字节、命中属性 8 字节）。判据同 rtp_A；设备报
 * VK_KHR_pipeline_library_group_handles 时另判库 1 的光线生成组在库里与最终管线里的句柄相同
 * （该扩展的说明：从库取得的句柄在链接它的任何管线里逐位相同） */
static void
run_rtp_library(void)
{
   const char *test = "rtp_library";
   const VKRAY_RTP_PASS *a = &vkray_rtp_passes[0];
   VKRAY_RTP *p = &g.rtp;
   VkRayTracingPipelineInterfaceCreateInfoKHR iface;
   VkResult res;
   VKRAY_RTP_VERDICT v;
   int verdict, handles_ok = -1;

   if (!g.ext_plib) {
      skip_line(test, "reason=VK_KHR_pipeline_library=%s", g.ext_plib ? "present" : "missing");
      return;
   }
   memset(&iface, 0, sizeof(iface));
   iface.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_INTERFACE_CREATE_INFO_KHR;
   iface.maxPipelineRayPayloadSize = VKRAY_RTP_PAYLOAD;
   iface.maxPipelineRayHitAttributeSize = VKRAY_RTP_HIT_ATTR;

   /* 库 1：光线生成与两个未命中 */
   {
      VkPipelineShaderStageCreateInfo st[3];
      VkRayTracingShaderGroupCreateInfoKHR gr[3];
      VkRayTracingPipelineCreateInfoKHR ci;

      rtp_stage(&st[0], VK_SHADER_STAGE_RAYGEN_BIT_KHR, p->mod_rgen);
      rtp_stage(&st[1], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss0);
      rtp_stage(&st[2], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss1);
      for (uint32_t i = 0; i < 3u; i++) {
         rtp_group(&gr[i], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
         gr[i].generalShader = i;
      }
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
      ci.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
      ci.stageCount = 3u;
      ci.pStages = st;
      ci.groupCount = 3u;
      ci.pGroups = gr;
      ci.maxPipelineRayRecursionDepth = 2u;
      ci.pLibraryInterface = &iface;
      ci.layout = p->layout;
      res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &ci, NULL, &p->lib1);
      if (res != VK_SUCCESS) {
         test_line(test, 0, "library 1 (raygen and two miss groups) could not be created: "
                            "vkCreateRayTracingPipelinesKHR -> %s (%d) stages=%u groups=%u payload=%u hitAttr=%u",
                   vk_result_str(res), (int)res, ci.stageCount, ci.groupCount, iface.maxPipelineRayPayloadSize,
                   iface.maxPipelineRayHitAttributeSize);
         return;
      }
   }
   /* 库 2：三个命中组与可调用着色器 */
   {
      VkPipelineShaderStageCreateInfo st[6];
      VkRayTracingShaderGroupCreateInfoKHR gr[4];
      VkRayTracingPipelineCreateInfoKHR ci;

      rtp_stage(&st[0], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg0);
      rtp_stage(&st[1], VK_SHADER_STAGE_ANY_HIT_BIT_KHR, p->mod_hg1_ahit);
      rtp_stage(&st[2], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg1_chit);
      rtp_stage(&st[3], VK_SHADER_STAGE_INTERSECTION_BIT_KHR, p->mod_hg2_isec);
      rtp_stage(&st[4], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg2_chit);
      rtp_stage(&st[5], VK_SHADER_STAGE_CALLABLE_BIT_KHR, p->mod_call);
      rtp_group(&gr[0], VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR);
      gr[0].closestHitShader = 0u;
      rtp_group(&gr[1], VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR);
      gr[1].anyHitShader = 1u;
      gr[1].closestHitShader = 2u;
      rtp_group(&gr[2], VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR);
      gr[2].intersectionShader = 3u;
      gr[2].closestHitShader = 4u;
      rtp_group(&gr[3], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
      gr[3].generalShader = 5u;
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
      ci.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
      ci.stageCount = 6u;
      ci.pStages = st;
      ci.groupCount = 4u;
      ci.pGroups = gr;
      ci.maxPipelineRayRecursionDepth = 2u;
      ci.pLibraryInterface = &iface;
      ci.layout = p->layout;
      res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &ci, NULL, &p->lib2);
      if (res != VK_SUCCESS) {
         test_line(test, 0, "library 2 (three hit groups and the callable group) could not be created: "
                            "vkCreateRayTracingPipelinesKHR -> %s (%d) stages=%u groups=%u payload=%u hitAttr=%u",
                   vk_result_str(res), (int)res, ci.stageCount, ci.groupCount, iface.maxPipelineRayPayloadSize,
                   iface.maxPipelineRayHitAttributeSize);
         return;
      }
   }
   /* 链接：最终管线自身没有阶段与组，组号按库的出现次序接在 0 之后（库 1 的 0～2、库 2 的 3～6） */
   {
      VkPipeline libs[2];
      VkPipelineLibraryCreateInfoKHR li;
      VkRayTracingPipelineCreateInfoKHR ci;

      libs[0] = p->lib1;
      libs[1] = p->lib2;
      memset(&li, 0, sizeof(li));
      li.sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR;
      li.libraryCount = 2u;
      li.pLibraries = libs;
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
      ci.pLibraryInfo = &li;
      ci.pLibraryInterface = &iface;
      ci.maxPipelineRayRecursionDepth = 2u;
      ci.layout = p->layout;
      res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &ci, NULL, &p->pipe_linked);
      if (res != VK_SUCCESS) {
         test_line(test, 0, "the linked pipeline (2 libraries) could not be created: "
                            "vkCreateRayTracingPipelinesKHR -> %s (%d) payload=%u hitAttr=%u depth=%u",
                   vk_result_str(res), (int)res, iface.maxPipelineRayPayloadSize, iface.maxPipelineRayHitAttributeSize,
                   ci.maxPipelineRayRecursionDepth);
         return;
      }
   }
   if (!rtp_sbt_create(&p->sbt_lib, p->pipe_linked, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full, 0u,
                       0u, "rtp_library shader binding table")) {
      test_line(test, 0, "the shader binding table of the linked pipeline could not be built (reason above)");
      return;
   }
   verdict = rtp_apply(test, a, rtp_trace(test, p->pipe_linked, &p->sbt_lib, a, 16u, 16u, 1u, 0u), &v);
   if (verdict < 0) {
      rtp_emit(test, a, verdict, &v);
      return;
   }

   /* 库 1 的光线生成组句柄：只有报了 pipelineLibraryGroupHandles 才能从库里查询 */
   if (g.plib_handles_feat.pipelineLibraryGroupHandles == VK_TRUE) {
      uint8_t *lib_h = (uint8_t *)malloc(p->handle_size);
      uint8_t *linked_h = (uint8_t *)malloc(p->handle_size);

      if (lib_h == NULL || linked_h == NULL) {
         printf("ERROR: rtp_library: no host memory for two group handles of %u bytes\n", p->handle_size);
         free(lib_h);
         free(linked_h);
         handles_ok = 0;
      } else {
         const VkResult r1 = vkGetRayTracingShaderGroupHandlesKHR(g.dev, p->lib1, 0u, 1u, p->handle_size, lib_h);
         const VkResult r2 =
            vkGetRayTracingShaderGroupHandlesKHR(g.dev, p->pipe_linked, 0u, 1u, p->handle_size, linked_h);

         if (r1 != VK_SUCCESS || r2 != VK_SUCCESS) {
            printf("ERROR: rtp_library group handle query: library=%s (%d) linked=%s (%d)\n", vk_result_str(r1),
                   (int)r1, vk_result_str(r2), (int)r2);
            handles_ok = 0;
         } else {
            handles_ok = memcmp(lib_h, linked_h, p->handle_size) == 0;
            printf("VKRAY rtp_library handle group=0 library=0x%08x linked=0x%08x identical=%d\n",
                   (unsigned)(lib_h[0] | (lib_h[1] << 8) | (lib_h[2] << 16) | ((uint32_t)lib_h[3] << 24)),
                   (unsigned)(linked_h[0] | (linked_h[1] << 8) | (linked_h[2] << 16) |
                              ((uint32_t)linked_h[3] << 24)),
                   handles_ok);
         }
         free(lib_h);
         free(linked_h);
      }
   } else {
      printf("VKRAY rtp_library skip part=library_handles reason=pipelineLibraryGroupHandles=%u "
             "VK_KHR_pipeline_library_group_handles=%s\n",
             (unsigned)g.plib_handles_feat.pipelineLibraryGroupHandles,
             g.ext_plib_handles ? "present" : "missing");
   }

   test_line(test, verdict != 0 && handles_ok != 0,
             "A pass %s checksum=%u expect=%u groups=%u expect=%u; library group 0 handle %s",
             rtp_verdict_text(verdict), v.checksum, a->checksum, v.groups, a->group_count,
             handles_ok < 0 ? "not compared (reason above)" : handles_ok ? "identical" : "differs");
}

/* 栈大小：对每组里实际存在的着色器角色查 vkGetRayTracingShaderGroupStackSizeKHR 并打印，组里没有的
 * 角色打印 unused 后跳过。组里不存在的角色不能查询：所选角色为 VK_SHADER_UNUSED_KHR 时不得调用该
 * 函数（VUID-vkGetRayTracingShaderGroupStackSizeKHR-groupShader-03609，Vulkan 规范的
 * chapters/pipelines.adoc 第 7906～7913 行）。按规范公式由打印值算出缺省栈大小；带
 * VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR 再建一份管线，用该值设置后运行 A 遍。
 * 读数只记录，不设门槛（本驱动没有出处） */
static void
run_rtp_stack(void)
{
   const char *test = "rtp_stack";
   static const char *const role_names[4] = { "general", "closest_hit", "any_hit", "intersection" };
   VKRAY_RTP *p = &g.rtp;
   uint64_t ray_gen = 0, closest_hit = 0, miss = 0, any_hit = 0, intersection = 0, callable = 0;
   uint64_t depth_max, top, hit_miss, stack_size;
   VkDynamicState dyn_state = VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR;
   VkPipelineDynamicStateCreateInfo dyn;

   if (vkGetRayTracingShaderGroupStackSizeKHR == NULL || vkCmdSetRayTracingPipelineStackSizeKHR == NULL) {
      skip_line(test, "reason=vkGetRayTracingShaderGroupStackSizeKHR=%s vkCmdSetRayTracingPipelineStackSizeKHR=%s",
                vkGetRayTracingShaderGroupStackSizeKHR != NULL ? "present" : "missing",
                vkCmdSetRayTracingPipelineStackSizeKHR != NULL ? "present" : "missing");
      return;
   }

   for (uint32_t i = 0; i < VKRAY_RTP_GROUPS; i++) {
      for (uint32_t role = 0; role < 4u; role++) {
         VkDeviceSize bytes;

         if ((vkray_rtp_group_roles[i] & (1u << role)) == 0u) {
            printf("VKRAY rtp_stack group=%u shader=%s unused\n", i, role_names[role]);
            continue;
         }
         bytes = vkGetRayTracingShaderGroupStackSizeKHR(g.dev, p->pipe, i, vkray_rtp_role_shader[role]);
         printf("VKRAY rtp_stack group=%u shader=%s bytes=%llu\n", i, role_names[role],
                (unsigned long long)bytes);
         if (i == VKRAY_RTP_RAYGEN) {
            if (bytes > ray_gen)
               ray_gen = bytes;
         } else if (i == VKRAY_RTP_MISS0 || i == VKRAY_RTP_MISS1) {
            if (bytes > miss)
               miss = bytes;
         } else if (i == VKRAY_RTP_CALLABLE) {
            if (bytes > callable)
               callable = bytes;
         } else if (role == 1u) {
            if (bytes > closest_hit)
               closest_hit = bytes;
         } else if (role == 2u) {
            if (bytes > any_hit)
               any_hit = bytes;
         } else if (bytes > intersection) {
            intersection = bytes;
         }
      }
   }

   /* 规范 raytracing.adoc "Ray Tracing Pipeline Stack" 一节：rayGenStackMax + min(1, depth) ×
    * max(closestHit, miss, intersection + anyHit) + max(0, depth − 1) × max(closestHit, miss) +
    * 2 × callableStackMax；完整管线的 maxPipelineRayRecursionDepth 为 2 */
   depth_max = 2u;
   hit_miss = closest_hit > miss ? closest_hit : miss;
   top = hit_miss;
   if (intersection + any_hit > top)
      top = intersection + any_hit;
   stack_size = ray_gen + (depth_max < 1u ? depth_max : 1u) * top +
                (depth_max > 0u ? depth_max - 1u : 0u) * hit_miss + 2u * callable;
   printf("VKRAY rtp_stack default rayGen=%llu closestHit=%llu miss=%llu intersection=%llu anyHit=%llu "
          "callable=%llu depth=%llu bytes=%llu\n",
          (unsigned long long)ray_gen, (unsigned long long)closest_hit, (unsigned long long)miss,
          (unsigned long long)intersection, (unsigned long long)any_hit, (unsigned long long)callable,
          (unsigned long long)depth_max, (unsigned long long)stack_size);
   if (stack_size == 0u) {
      skip_line(test, "reason=default_stack_size=0 (every queried stack size is 0)");
      return;
   }
   if (stack_size > 0xffffffffull) {
      test_line(test, 0, "the default stack size %llu does not fit the uint32_t of "
                         "vkCmdSetRayTracingPipelineStackSizeKHR",
                (unsigned long long)stack_size);
      return;
   }

   memset(&dyn, 0, sizeof(dyn));
   dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   dyn.dynamicStateCount = 1;
   dyn.pDynamicStates = &dyn_state;
   if (!rtp_make_pipeline(0, &p->pipe_dyn, &dyn, 0u, "rtp_stack dynamic stack size")) {
      test_line(test, 0, "the pipeline with VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR could not be "
                         "created (reason above)");
      return;
   }
   if (!rtp_sbt_create(&p->sbt_dyn, p->pipe_dyn, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full, 0u,
                       0u, "rtp_stack shader binding table")) {
      test_line(test, 0, "the shader binding table of the dynamic stack size pipeline could not be built "
                         "(reason above)");
      return;
   }
   rtp_check_direct(test, &vkray_rtp_passes[0], p->pipe_dyn, &p->sbt_dyn, (uint32_t)stack_size);
}

/* 两个管线跳过图元的标志：与 rtp_A 同一套着色器、组与表，只差建管线的标志；光线标志为 0 派 A 遍 */
static void
run_rtp_pflags(void)
{
   rtp_check_direct("rtp_pflags_tri", &vkray_rtp_pass_pflags_tri, g.rtp.pipe_skip_tri, &g.rtp.sbt_skip_tri, 0u);
   rtp_check_direct("rtp_pflags_aabb", &vkray_rtp_pass_pflags_aabb, g.rtp.pipe_skip_aabb, &g.rtp.sbt_skip_aabb, 0u);
}

/* 光追管线组：设备没有启用扩展、缺入口或建不成场景与管线时整组按原因跳过 */
static void
run_rtp(void)
{
   if (!g.ext_rtp_dev || g.rtp_feat.rayTracingPipeline != VK_TRUE) {
      printf("VKRAY skip group reason=no_ray_tracing_pipeline: VK_KHR_ray_tracing_pipeline %s, "
             "device extension %s, rayTracingPipeline feature %u\n",
             g.ext_rtp ? "present" : "missing", g.ext_rtp_dev ? "enabled" : "not enabled",
             (unsigned)g.rtp_feat.rayTracingPipeline);
      for (uint32_t i = VKRAY_TESTS_FIRST_RTP; i < VKRAY_TESTS_FIRST_RTP + VKRAY_TESTS_RTP; i++)
         skip_line(vkray_test_names[i], "reason=no_ray_tracing_pipeline");
      return;
   }
   if (vkCreateRayTracingPipelinesKHR == NULL || vkGetRayTracingShaderGroupHandlesKHR == NULL ||
       vkCmdTraceRaysKHR == NULL) {
      printf("VKRAY skip group reason=no_ray_tracing_pipeline: vkCreateRayTracingPipelinesKHR=%s "
             "vkGetRayTracingShaderGroupHandlesKHR=%s vkCmdTraceRaysKHR=%s\n",
             vkCreateRayTracingPipelinesKHR != NULL ? "present" : "missing",
             vkGetRayTracingShaderGroupHandlesKHR != NULL ? "present" : "missing",
             vkCmdTraceRaysKHR != NULL ? "present" : "missing");
      for (uint32_t i = VKRAY_TESTS_FIRST_RTP; i < VKRAY_TESTS_FIRST_RTP + VKRAY_TESTS_RTP; i++)
         skip_line(vkray_test_names[i], "reason=no_ray_tracing_pipeline");
      return;
   }

   run_rtp_caps();
   if (!rtp_create()) {
      for (uint32_t i = VKRAY_TESTS_FIRST_RTP + 1u; i < VKRAY_TESTS_FIRST_RTP + VKRAY_TESTS_RTP; i++)
         test_line(vkray_test_names[i], 0, "the ray tracing pipeline group could not be set up (reason above)");
      return;
   }
   run_rtp_handles();
   run_rtp_passes();
   run_rtp_flat();
   run_rtp_partial();
   run_rtp_stride();
   run_rtp_indirect();
   run_rtp_indirect2();
   run_rtp_library();
   run_rtp_stack();
   run_rtp_pflags();
}

/* ------------------------------------------------------------------------------------------------------------------
 * -omm 组：不透明度微贴图（VK_EXT_opacity_micromap）
 * ------------------------------------------------------------------------------------------------------------------ */

/* 十六个微三角形质心的重心坐标（细分级 2；与 omm.rgen 的 OMM_UV 逐项相同）。u 是三角形顶点 1 的
 * 权重、v 是顶点 2 的权重 */
static const float vkray_omm_uv[VKRAY_OMM_GRID][2] = {
   { 1.0f / 12.0f, 1.0f / 12.0f }, { 1.0f / 6.0f, 1.0f / 6.0f },   { 1.0f / 3.0f, 1.0f / 12.0f },
   { 1.0f / 12.0f, 1.0f / 3.0f },  { 1.0f / 6.0f, 5.0f / 12.0f },  { 1.0f / 3.0f, 1.0f / 3.0f },
   { 5.0f / 12.0f, 5.0f / 12.0f }, { 5.0f / 12.0f, 1.0f / 6.0f },  { 7.0f / 12.0f, 1.0f / 12.0f },
   { 2.0f / 3.0f, 1.0f / 6.0f },   { 5.0f / 6.0f, 1.0f / 12.0f },   { 7.0f / 12.0f, 1.0f / 3.0f },
   { 1.0f / 3.0f, 7.0f / 12.0f },  { 1.0f / 6.0f, 2.0f / 3.0f },   { 1.0f / 12.0f, 7.0f / 12.0f },
   { 1.0f / 12.0f, 5.0f / 6.0f },
};

enum {
   VKRAY_OMM_4STATE2 = 0, /* 四态、细分级 2：十六个微三角形，状态按编号循环取 0、1、2、3 */
   VKRAY_OMM_2STATE2,     /* 两态、细分级 2：状态按编号取 0、1 */
   VKRAY_OMM_4STATE0,     /* 四态、细分级 0：一个微三角形，不透明 */
   VKRAY_OMM_4STATE5,     /* 四态、细分级 5：1024 个微三角形，状态按编号循环 */
   VKRAY_OMM_CASES
};
static const struct {
   const char *name;
   uint32_t level;
   uint32_t four;
} vkray_omm_cases[VKRAY_OMM_CASES] = {
   { "4state2", 2u, 1u }, { "2state2", 2u, 0u }, { "4state0", 0u, 1u }, { "4state5", 5u, 1u },
};

/* 一份微贴图的状态数据字节数：两态 max(1, 4^N / 8)、四态 max(1, 4^N / 4) */
static uint32_t
omm_data_bytes(uint32_t level, uint32_t four)
{
   const uint64_t micros = (uint64_t)1u << (2u * level);
   const uint64_t bits = four ? micros * 2u : micros;
   const uint64_t bytes = (bits + 7u) / 8u;

   return bytes < 1u ? 1u : (uint32_t)bytes;
}

/* 编号 idx 的状态值：两态 0/1，四态 0～3；细分级 0 的只有一个微三角形，取不透明 */
static uint32_t
omm_status_value(uint32_t c, uint32_t idx)
{
   if (vkray_omm_cases[c].level == 0u)
      return 1u;
   return vkray_omm_cases[c].four ? (idx & 3u) : (idx & 1u);
}

/* 参考代码 BarycentricsToSpaceFillingCurveIndex（Vulkan 附录 VK_EXT_opacity_micromap 第 86～143 行
 * 逐句移植）：重心坐标 (u, v) 到空间填充曲线下标 */
static uint32_t
omm_micro_index(float u, float v, uint32_t level)
{
   const uint32_t n = 1u << level;
   uint32_t iu, iv, iuv, iw, b0, b1, t, f;

   if (u < 0.0f)
      u = 0.0f;
   if (u > 1.0f)
      u = 1.0f;
   if (v < 0.0f)
      v = 0.0f;
   if (v > 1.0f)
      v = 1.0f;
   const float fu = u * (float)n;
   const float fv = v * (float)n;

   iu = (uint32_t)fu;
   iv = (uint32_t)fv;
   const float uf = fu - (float)iu;
   const float vf = fv - (float)iv;
   if (iu >= n)
      iu = n - 1u;
   if (iv >= n)
      iv = n - 1u;
   iuv = iu + iv;
   if (iuv >= n)
      iu -= iuv - n + 1u;
   iw = ~(iu + iv);
   if (uf + vf >= 1.0f && iuv < n - 1u)
      --iw;

   b0 = ~(iu ^ iw);
   b0 &= n - 1u;
   t = (iu ^ iv) & b0;
   f = t;
   f ^= f >> 1u;
   f ^= f >> 2u;
   f ^= f >> 4u;
   f ^= f >> 8u;
   b1 = ((f ^ iu) & ~b0) | t;
   b0 = (b0 | (b0 << 8u)) & 0x00ff00ffu;
   b0 = (b0 | (b0 << 4u)) & 0x0f0f0f0fu;
   b0 = (b0 | (b0 << 2u)) & 0x33333333u;
   b0 = (b0 | (b0 << 1u)) & 0x55555555u;
   b1 = (b1 | (b1 << 8u)) & 0x00ff00ffu;
   b1 = (b1 | (b1 << 4u)) & 0x0f0f0f0fu;
   b1 = (b1 | (b1 << 2u)) & 0x33333333u;
   b1 = (b1 | (b1 << 1u)) & 0x55555555u;
   return b0 | (b1 << 1u);
}

/* 缓冲里按 align 向上取整的设备地址；偏移写进 *off（主机写读用 map + *off） */
static VkDeviceAddress
buf_aligned_addr(const VKRAY_BUF *b, uint64_t align, VkDeviceSize *off)
{
   *off = (VkDeviceSize)(align_up((uint64_t)b->addr, align) - b->addr);
   return b->addr + *off;
}

/* 一份微贴图的状态数据按 LSB 到 MSB 打包（规范 micromaps.adoc 第 93～96 行） */
static void
omm_fill_data(uint32_t c)
{
   const uint32_t level = vkray_omm_cases[c].level;
   const uint32_t four = vkray_omm_cases[c].four;
   const uint32_t bytes = omm_data_bytes(level, four);
   const uint64_t micros = (uint64_t)1u << (2u * level);
   VkDeviceSize off;
   uint8_t *p;

   (void)buf_aligned_addr(&g.omm.data, 256u, &off);
   p = (uint8_t *)g.omm.data.map + off;
   memset(p, 0, bytes);
   for (uint64_t i = 0; i < micros; i++) {
      const uint32_t v = omm_status_value(c, (uint32_t)i);
      const uint32_t bit = four ? (uint32_t)(2u * i) : (uint32_t)i;

      if (four)
         p[bit >> 3] |= (uint8_t)(v << (bit & 7u));
      else if (v != 0u)
         p[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
   }
   buf_flush(&g.omm.data);
}

/* 微贴图构建写之后：让后续的加速结构构建看见它（用全内存写 → 读写，跨提交也成立） */
static void
barrier_micromap_build(void)
{
   VkMemoryBarrier mb;

   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
   mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
   vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb,
                        0, NULL, 0, NULL);
}

/* 建一份微贴图（一份微贴图含一个三角形）：状态数据、VkMicromapTriangleEXT、按直方图查询大小、
 * 建草稿缓冲、录制构建并提交。成功返回 1，失败写原因并返回 0 */
static int
omm_mm_create(uint32_t c, const char *what)
{
   const uint32_t level = vkray_omm_cases[c].level;
   const uint32_t four = vkray_omm_cases[c].four;
   const uint32_t format = four ? VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT : VK_OPACITY_MICROMAP_FORMAT_2_STATE_EXT;
   VkDeviceSize data_off, tri_off;
   const VkDeviceAddress data_addr = buf_aligned_addr(&g.omm.data, 256u, &data_off);
   const VkDeviceAddress tri_addr = buf_aligned_addr(&g.omm.tri, 256u, &tri_off);
   VkMicromapTriangleEXT *tri = (VkMicromapTriangleEXT *)((uint8_t *)g.omm.tri.map + tri_off);
   const VkMicromapUsageEXT usage = { 1u, level, format };
   VkMicromapBuildInfoEXT bi;
   VkMicromapBuildSizesInfoEXT sz;
   VkMicromapCreateInfoEXT ci;
   VkDeviceSize mm_off;
   const uint32_t i = g.omm.mm_count;

   if (i >= VKRAY_OMM_MM_MAX) {
      printf("ERROR: omm: more than %u micromaps\n", VKRAY_OMM_MM_MAX);
      return 0;
   }
   omm_fill_data(c);
   tri->dataOffset = 0u;
   tri->subdivisionLevel = (uint16_t)level;
   tri->format = (uint16_t)format;
   buf_flush(&g.omm.tri);

   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_INFO_EXT;
   bi.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
   bi.flags = VK_BUILD_MICROMAP_ALLOW_COMPACTION_BIT_EXT;
   bi.mode = VK_BUILD_MICROMAP_MODE_BUILD_EXT;
   bi.usageCountsCount = 1u;
   bi.pUsageCounts = &usage;
   bi.data.deviceAddress = data_addr;
   bi.triangleArray.deviceAddress = tri_addr;
   bi.triangleArrayStride = sizeof(VkMicromapTriangleEXT);
   memset(&sz, 0, sizeof(sz));
   sz.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_SIZES_INFO_EXT;
   vkGetMicromapBuildSizesEXT(g.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, &sz);
   if (sz.micromapSize == 0u) {
      printf("ERROR: %s: vkGetMicromapBuildSizesEXT returned micromapSize=0 (level=%u format=%u)\n", what, level,
             format);
      return 0;
   }

   buf_create(&g.omm.mm_storage[i], sz.micromapSize + 512u, VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT, what);
   mm_off = (VkDeviceSize)(align_up((uint64_t)g.omm.mm_storage[i].addr, 256u) - g.omm.mm_storage[i].addr);
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT;
   ci.buffer = g.omm.mm_storage[i].buf;
   ci.offset = mm_off;
   ci.size = sz.micromapSize;
   ci.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
   VK_TRY(vkCreateMicromapEXT(g.dev, &ci, NULL, &g.omm.mm[i]));
   buf_create(&g.omm.mm_scratch[i], sz.buildScratchSize + 256u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, what);
   bi.dstMicromap = g.omm.mm[i];
   bi.scratchData.deviceAddress = buf_aligned_addr(
      &g.omm.mm_scratch[i], g.as_props.minAccelerationStructureScratchOffsetAlignment, &data_off);

   begin_record();
   vkCmdBuildMicromapsEXT(g.cmd, 1u, &bi);
   barrier_micromap_build();
   submit_wait(what);
   g.omm.mm_count = i + 1u;
   g.omm.mm_level[i] = level;
   g.omm.mm_four[i] = four;
   g.omm.mm_size[i] = sz.micromapSize;
   return 1;
}

/* 一份底层结构：一个三角形几何，五个三角形——0 号带微贴图链接（下标 0），1～3 号用特殊下标 -1、-2、
 * -3，4 号是更远的不透明挡板（特殊下标 -2）。构建标志带 ALLOW_OPACITY_MICROMAP_UPDATE 与
 * ALLOW_DISABLE_OPACITY_MICROMAPS */
static int
omm_blas_create(uint32_t mm_index, const char *what)
{
   const uint32_t i = g.omm.blas_count;
   VkAccelerationStructureTrianglesOpacityMicromapEXT link;
   const VkMicromapUsageEXT usage = { 1u, g.omm.mm_level[mm_index], g.omm.mm_four[mm_index]
                                               ? VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT
                                               : VK_OPACITY_MICROMAP_FORMAT_2_STATE_EXT };
   VkAccelerationStructureGeometryKHR geom;
   const VkAccelerationStructureBuildRangeInfoKHR range = { 5u, 0u, 0u, 0u };
   const uint32_t max_prims[1] = { 5u };
   VkAccelerationStructureBuildGeometryInfoKHR info;
   VkAccelerationStructureBuildSizesInfoKHR sz;
   const VkBuildAccelerationStructureFlagsKHR flags =
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_OPACITY_MICROMAP_UPDATE_BIT_EXT |
      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_DISABLE_OPACITY_MICROMAPS_BIT_EXT;

   if (i >= VKRAY_OMM_BLAS_MAX) {
      printf("ERROR: omm: more than %u bottom level structures\n", VKRAY_OMM_BLAS_MAX);
      return 0;
   }
   memset(&link, 0, sizeof(link));
   link.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_TRIANGLES_OPACITY_MICROMAP_EXT;
   link.indexType = VK_INDEX_TYPE_UINT32;
   link.indexBuffer.deviceAddress = g.omm.idx.addr;
   link.indexStride = sizeof(uint32_t);
   link.baseTriangle = 0u;
   link.usageCountsCount = 1u;
   link.pUsageCounts = &usage;
   link.micromap = g.omm.mm[mm_index];

   geom_triangles(&geom, g.omm.vtx.addr, 14u, 0u);
   geom.geometry.triangles.pNext = &link;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
   info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
   info.flags = flags;
   info.geometryCount = 1u;
   info.pGeometries = &geom;
   build_sizes(&info, max_prims, &sz);
   as_create(&g.omm.blas[i], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sz.accelerationStructureSize, what);
   buf_create(&g.omm.blas_scratch[i], sz.buildScratchSize + VKRAY_SCRATCH_PAD, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              what);
   begin_record();
   record_build(&g.omm.blas[i], NULL, flags, &geom, 1u, &range,
                scratch_addr(&g.omm.blas_scratch[i], sz.buildScratchSize));
   submit_wait(what);
   g.omm.blas_count = i + 1u;
   return 1;
}

/* 一份顶层结构：三个实例都指向同一份底层结构，实例标志 0、FORCE_OPACITY_MICROMAP_2_STATE、
 * DISABLE_OPACITY_MICROMAPS，掩码 0x01、0x02、0x04，实例自定义号 10、11、12 */
static int
omm_tlas_create(uint32_t blas_index, const char *what)
{
   VkAccelerationStructureInstanceKHR *inst;
   VkAccelerationStructureGeometryKHR geom;
   const VkAccelerationStructureBuildRangeInfoKHR range = { 3u, 0u, 0u, 0u };
   const uint32_t max_prims[1] = { 3u };
   VkAccelerationStructureBuildGeometryInfoKHR info;
   VkAccelerationStructureBuildSizesInfoKHR sz;
   static const uint32_t flags[3] = { 0u,
                                      VK_GEOMETRY_INSTANCE_FORCE_OPACITY_MICROMAP_2_STATE_BIT_EXT,
                                      VK_GEOMETRY_INSTANCE_DISABLE_OPACITY_MICROMAPS_BIT_EXT };

   buf_create(&g.omm.inst[blas_index], 3u * sizeof(VkAccelerationStructureInstanceKHR),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              what);
   inst = (VkAccelerationStructureInstanceKHR *)g.omm.inst[blas_index].map;
   for (uint32_t v = 0; v < 3u; v++) {
      inst_set(&inst[v], 10u + v, 1u << v, 0u, 1.0f, 0.0f, 0.0f, 0.0f, g.omm.blas[blas_index].addr);
      inst[v].flags = flags[v];
   }
   buf_flush(&g.omm.inst[blas_index]);

   geom_instances(&geom, g.omm.inst[blas_index].addr, 0u);
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
   info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
   info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
   info.geometryCount = 1u;
   info.pGeometries = &geom;
   build_sizes(&info, max_prims, &sz);
   as_create(&g.omm.tlas[blas_index], VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sz.accelerationStructureSize,
             what);
   buf_create(&g.omm.tlas_scratch[blas_index], sz.buildScratchSize + VKRAY_SCRATCH_PAD,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, what);
   begin_record();
   record_build(&g.omm.tlas[blas_index], NULL, 0u, &geom, 1u, &range,
                scratch_addr(&g.omm.tlas_scratch[blas_index], sz.buildScratchSize));
   submit_wait(what);
   return 1;
}

/* 把一份微贴图拷成新对象：mode 为 CLONE 时大小等于源，COMPACT 时目标开得足够大（压缩后大小一定
 * 不超过源的大小，规范只要求目标不小于压缩后大小） */
static int
omm_mm_copy(uint32_t src, VkCopyMicromapModeEXT mode, const char *what)
{
   const uint32_t i = g.omm.mm_count;
   VkDeviceSize size = g.omm.mm_size[src];
   VkCopyMicromapInfoEXT ci;
   VkMicromapCreateInfoEXT mci;
   VkDeviceSize off;

   if (i >= VKRAY_OMM_MM_MAX)
      return 0;
   if (mode == VK_COPY_MICROMAP_MODE_COMPACT_EXT)
      size = g.omm.mm_size[src] + 4096u;
   buf_create(&g.omm.mm_storage[i], size + 512u, VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT, what);
   off = (VkDeviceSize)(align_up((uint64_t)g.omm.mm_storage[i].addr, 256u) - g.omm.mm_storage[i].addr);
   memset(&mci, 0, sizeof(mci));
   mci.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT;
   mci.buffer = g.omm.mm_storage[i].buf;
   mci.offset = off;
   mci.size = size;
   mci.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
   VK_TRY(vkCreateMicromapEXT(g.dev, &mci, NULL, &g.omm.mm[i]));
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COPY_MICROMAP_INFO_EXT;
   ci.src = g.omm.mm[src];
   ci.dst = g.omm.mm[i];
   ci.mode = mode;
   begin_record();
   vkCmdCopyMicromapEXT(g.cmd, &ci);
   barrier_micromap_build();
   submit_wait(what);
   g.omm.mm_count = i + 1u;
   g.omm.mm_level[i] = g.omm.mm_level[src];
   g.omm.mm_four[i] = g.omm.mm_four[src];
   g.omm.mm_size[i] = size;
   return 1;
}

/* 序列化往返：把微贴图序列化到 256 字节对齐的设备地址（缓冲按源大小加 64 KiB 开，足够容纳任何
 * 序列化头），再反序列化进一份同样大小的新微贴图 */
static int
omm_mm_serialize(uint32_t src, const char *what)
{
   const uint32_t i = g.omm.mm_count;
   const VkDeviceSize serial_cap = g.omm.mm_size[src] + 65536u;
   VkDeviceSize off;
   VkDeviceAddress dst;
   VkCopyMicromapToMemoryInfoEXT to;
   VkCopyMemoryToMicromapInfoEXT from;
   VkMicromapCreateInfoEXT mci;

   if (i >= VKRAY_OMM_MM_MAX)
      return 0;
   buf_create(&g.omm.serial, serial_cap + 512u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, what);
   dst = buf_aligned_addr(&g.omm.serial, 256u, &g.omm.serial_off);
   g.omm.serial_size = serial_cap;

   buf_create(&g.omm.mm_storage[i], serial_cap + 512u, VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT, what);
   off = (VkDeviceSize)(align_up((uint64_t)g.omm.mm_storage[i].addr, 256u) - g.omm.mm_storage[i].addr);
   memset(&mci, 0, sizeof(mci));
   mci.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT;
   mci.buffer = g.omm.mm_storage[i].buf;
   mci.offset = off;
   mci.size = serial_cap;
   mci.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
   VK_TRY(vkCreateMicromapEXT(g.dev, &mci, NULL, &g.omm.mm[i]));

   memset(&to, 0, sizeof(to));
   to.sType = VK_STRUCTURE_TYPE_COPY_MICROMAP_TO_MEMORY_INFO_EXT;
   to.src = g.omm.mm[src];
   to.dst.deviceAddress = dst;
   to.mode = VK_COPY_MICROMAP_MODE_SERIALIZE_EXT;
   begin_record();
   vkCmdCopyMicromapToMemoryEXT(g.cmd, &to);
   barrier_micromap_build();
   submit_wait(what);

   memset(&from, 0, sizeof(from));
   from.sType = VK_STRUCTURE_TYPE_COPY_MEMORY_TO_MICROMAP_INFO_EXT;
   from.src.deviceAddress = dst;
   from.dst = g.omm.mm[i];
   from.mode = VK_COPY_MICROMAP_MODE_DESERIALIZE_EXT;
   begin_record();
   vkCmdCopyMemoryToMicromapEXT(g.cmd, &from);
   barrier_micromap_build();
   submit_wait(what);

   g.omm.mm_count = i + 1u;
   g.omm.mm_level[i] = g.omm.mm_level[src];
   g.omm.mm_four[i] = g.omm.mm_four[src];
   g.omm.mm_size[i] = serial_cap;
   return 1;
}

/* 0 号绑定的加速结构描述符换成给定的顶层结构（每份底层结构都有自己的顶层结构） */
static void
omm_write_as(VkAccelerationStructureKHR as)
{
   VkWriteDescriptorSetAccelerationStructureKHR was;
   VkWriteDescriptorSet w;

   memset(&was, 0, sizeof(was));
   was.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
   was.accelerationStructureCount = 1u;
   was.pAccelerationStructures = &as;
   memset(&w, 0, sizeof(w));
   w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   w.pNext = &was;
   w.dstSet = g.omm.set;
   w.dstBinding = 0;
   w.descriptorCount = 1u;
   w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
   vkUpdateDescriptorSets(g.dev, 1, &w, 0, NULL);
}

/* 建 -omm 组的几何输入、七份微贴图与各自的底层结构、顶层结构、描述符集与两条管线 */
static int
omm_setup(void)
{
   VKRAY_OMM *o = &g.omm;
   static const float vtx[5][3][3] = {
      { { 0.0f, 0.0f, 2.0f }, { 1.0f, 0.0f, 2.0f }, { 0.0f, 1.0f, 2.0f } },
      { { 10.0f, 0.0f, 2.0f }, { 11.0f, 0.0f, 2.0f }, { 10.0f, 1.0f, 2.0f } },
      { { 20.0f, 0.0f, 2.0f }, { 21.0f, 0.0f, 2.0f }, { 20.0f, 1.0f, 2.0f } },
      { { 30.0f, 0.0f, 2.0f }, { 31.0f, 0.0f, 2.0f }, { 30.0f, 1.0f, 2.0f } },
      { { -1.0f, -1.0f, 4.0f }, { 3.0f, -1.0f, 4.0f }, { -1.0f, 3.0f, 4.0f } },
   };
   const int32_t idx[5] = { 0, -1, -2, -3, -2 };
   VkResult res;

   /* rtp_sbt_create 用量、对齐与记录步长取 g.rtp 的四个字段：-only omm（不建光追管线组）时先按
    * 设备属性填一份，光追管线组之后会写同样的值 */
   if (g.rtp.handle_size == 0u) {
      g.rtp.handle_size = g.rtp_props.shaderGroupHandleSize;
      g.rtp.handle_align = g.rtp_props.shaderGroupHandleAlignment != 0u ? g.rtp_props.shaderGroupHandleAlignment : 1u;
      g.rtp.base_align = g.rtp_props.shaderGroupBaseAlignment != 0u ? g.rtp_props.shaderGroupBaseAlignment : 1u;
      g.rtp.rec_stride = (uint32_t)align_up(g.rtp.handle_size + VKRAY_RTP_APP_DATA, g.rtp.handle_align);
   }

   buf_create(&o->vtx, sizeof(vtx),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              "omm scene vertices");
   memcpy(o->vtx.map, vtx, sizeof(vtx));
   buf_flush(&o->vtx);
   buf_create(&o->idx, sizeof(idx),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
              "omm scene micromap indices");
   memcpy(o->idx.map, idx, sizeof(idx));
   buf_flush(&o->idx);
   buf_create(&o->data, omm_data_bytes(5u, 1u) + 512u,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT,
              "omm micromap data");
   buf_create(&o->tri, 512u,
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT,
              "omm micromap triangle");

   for (uint32_t c = 0; c < VKRAY_OMM_CASES; c++) {
      char what[64];

      snprintf(what, sizeof(what), "omm build micromap %s", vkray_omm_cases[c].name);
      if (!omm_mm_create(c, what))
         return 0;
      snprintf(what, sizeof(what), "omm build BLAS %s", vkray_omm_cases[c].name);
      if (!omm_blas_create(c, what) || !omm_tlas_create(c, what))
         return 0;
   }
   /* 第一份（四态、细分级 2）的克隆、序列化往返与压缩副本 */
   if (!omm_mm_copy(0u, VK_COPY_MICROMAP_MODE_CLONE_EXT, "omm clone micromap 4state2"))
      return 0;
   if (!omm_blas_create(4u, "omm build BLAS clone") || !omm_tlas_create(4u, "omm build TLAS clone"))
      return 0;
   if (!omm_mm_serialize(0u, "omm serialize micromap 4state2"))
      return 0;
   if (!omm_blas_create(5u, "omm build BLAS serialized") || !omm_tlas_create(5u, "omm build TLAS serialized"))
      return 0;
   if (!omm_mm_copy(0u, VK_COPY_MICROMAP_MODE_COMPACT_EXT, "omm compact micromap 4state2"))
      return 0;
   if (!omm_blas_create(6u, "omm build BLAS compacted") || !omm_tlas_create(6u, "omm build TLAS compacted"))
      return 0;

   /* 描述符集：0 号加速结构，1 号记录缓冲 */
   {
      VkDescriptorSetLayoutBinding bind[2];
      VkDescriptorPoolSize ps[2];
      VkDescriptorPoolCreateInfo pci;
      VkDescriptorSetAllocateInfo ai;

      memset(bind, 0, sizeof(bind));
      bind[0].binding = 0;
      bind[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
      bind[0].descriptorCount = 1u;
      bind[0].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_COMPUTE_BIT;
      bind[1].binding = 1;
      bind[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      bind[1].descriptorCount = 1u;
      bind[1].stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_COMPUTE_BIT;
      VkDescriptorSetLayoutCreateInfo sl;
      memset(&sl, 0, sizeof(sl));
      sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
      sl.bindingCount = 2u;
      sl.pBindings = bind;
      res = vkCreateDescriptorSetLayout(g.dev, &sl, NULL, &o->set_layout);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkCreateDescriptorSetLayout(omm) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
      memset(ps, 0, sizeof(ps));
      ps[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
      ps[0].descriptorCount = 1u;
      ps[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      ps[1].descriptorCount = 1u;
      memset(&pci, 0, sizeof(pci));
      pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      pci.maxSets = 1u;
      pci.poolSizeCount = 2u;
      pci.pPoolSizes = ps;
      res = vkCreateDescriptorPool(g.dev, &pci, NULL, &o->pool);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkCreateDescriptorPool(omm) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
      memset(&ai, 0, sizeof(ai));
      ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      ai.descriptorPool = o->pool;
      ai.descriptorSetCount = 1u;
      ai.pSetLayouts = &o->set_layout;
      res = vkAllocateDescriptorSets(g.dev, &ai, &o->set);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkAllocateDescriptorSets(omm) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
      omm_write_as(o->tlas[VKRAY_OMM_4STATE2].as);
   }
   {
      VkDescriptorBufferInfo bi;
      VkWriteDescriptorSet wb;

      buf_create(&o->records, (VkDeviceSize)VKRAY_OMM_RAYS * VKRAY_OMM_REC * sizeof(uint32_t),
                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "omm records");
      memset(&bi, 0, sizeof(bi));
      bi.buffer = o->records.buf;
      bi.offset = 0u;
      bi.range = VK_WHOLE_SIZE;
      memset(&wb, 0, sizeof(wb));
      wb.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wb.dstSet = o->set;
      wb.dstBinding = 1;
      wb.descriptorCount = 1u;
      wb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      wb.pBufferInfo = &bi;
      vkUpdateDescriptorSets(g.dev, 1, &wb, 0, NULL);
   }
   {
      VkPushConstantRange pcr;
      VkPipelineLayoutCreateInfo pli;

      memset(&pcr, 0, sizeof(pcr));
      pcr.stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_COMPUTE_BIT;
      pcr.offset = 0u;
      pcr.size = (uint32_t)sizeof(VKRAY_RTP_PARAMS);
      memset(&pli, 0, sizeof(pli));
      pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      pli.setLayoutCount = 1u;
      pli.pSetLayouts = &o->set_layout;
      pli.pushConstantRangeCount = 1u;
      pli.pPushConstantRanges = &pcr;
      res = vkCreatePipelineLayout(g.dev, &pli, NULL, &o->layout);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkCreatePipelineLayout(omm) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
   }

   o->mod_rgen = vkray_module(omm_rgen_spv, OMM_RGEN_SPV_WORDS, "omm.rgen");
   o->mod_rchit = vkray_module(omm_rchit_spv, OMM_RCHIT_SPV_WORDS, "omm.rchit");
   o->mod_rahit = vkray_module(omm_rahit_spv, OMM_RAHIT_SPV_WORDS, "omm.rahit");
   o->mod_rmiss = vkray_module(omm_rmiss_spv, OMM_RMISS_SPV_WORDS, "omm.rmiss");
   o->mod_rq = vkray_module(omm_rq_comp_spv, OMM_RQ_COMP_SPV_WORDS, "omm_rq.comp");
   if (o->mod_rgen == VK_NULL_HANDLE || o->mod_rchit == VK_NULL_HANDLE || o->mod_rahit == VK_NULL_HANDLE ||
       o->mod_rmiss == VK_NULL_HANDLE || o->mod_rq == VK_NULL_HANDLE)
      return 0;
   {
      VkPipelineShaderStageCreateInfo st[4];
      VkRayTracingShaderGroupCreateInfoKHR gr[3];
      VkRayTracingPipelineCreateInfoKHR ci;

      rtp_stage(&st[0], VK_SHADER_STAGE_RAYGEN_BIT_KHR, o->mod_rgen);
      rtp_stage(&st[1], VK_SHADER_STAGE_MISS_BIT_KHR, o->mod_rmiss);
      rtp_stage(&st[2], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, o->mod_rchit);
      rtp_stage(&st[3], VK_SHADER_STAGE_ANY_HIT_BIT_KHR, o->mod_rahit);
      rtp_group(&gr[0], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
      gr[0].generalShader = 0u;
      rtp_group(&gr[1], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
      gr[1].generalShader = 1u;
      rtp_group(&gr[2], VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR);
      gr[2].closestHitShader = 2u;
      gr[2].anyHitShader = 3u;
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
      ci.flags = VK_PIPELINE_CREATE_RAY_TRACING_OPACITY_MICROMAP_BIT_EXT;
      ci.stageCount = 4u;
      ci.pStages = st;
      ci.groupCount = 3u;
      ci.pGroups = gr;
      ci.maxPipelineRayRecursionDepth = 1u;
      ci.layout = o->layout;
      res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1u, &ci, NULL, &o->pipe);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkCreateRayTracingPipelinesKHR(omm) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
   }
   {
      VkComputePipelineCreateInfo ci;

      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
      ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
      ci.stage.module = o->mod_rq;
      ci.stage.pName = "main";
      ci.layout = o->layout;
      res = vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1u, &ci, NULL, &o->pipe_rq);
      if (res != VK_SUCCESS) {
         printf("ERROR: vkCreateComputePipelines(omm_rq) -> %s (%d)\n", vk_result_str(res), (int)res);
         return 0;
      }
   }
   {
      static const uint32_t table[4][VKRAY_RTP_SBT_TAGS] = {
         { 0u, 0u, 0u }, { 1u, 0u, 0u }, { 2u, 0u, 0u }, { 0u, 0u, 0u },
      };
      static const uint32_t recs[4] = { 1u, 1u, 1u, 0u };

      if (!rtp_sbt_create(&o->sbt, o->pipe, 3u, table, recs, 0u, 0u, "omm shader binding table"))
         return 0;
   }
   return 1;
}

/* ------------------------------------------------------------------------------------------------------------------
 * -omm 组：判定与运行
 * ------------------------------------------------------------------------------------------------------------------ */

/* 微贴图状态值 × 两态折算 × 光线强制位的合成结果：0 忽略、1 不透明、2 非不透明（期望值第 3 条） */
static uint32_t
omm_result(uint32_t value, uint32_t flags, int force_two_state)
{
   if (value == 0u)
      return 0u;
   if (force_two_state) {
      if (value == 2u)
         value = 0u;
      else if (value == 3u)
         value = 1u;
   }
   if (value == 0u)
      return 0u;
   {
      int opaque = value == 1u;

      if ((flags & 0x1u) != 0u) /* gl_RayFlagsOpaqueEXT */
         opaque = 1;
      else if ((flags & 0x2u) != 0u) /* gl_RayFlagsNoOpaqueEXT */
         opaque = 0;
      return opaque ? 1u : 2u;
   }
}

/* 一次三角形候选的分类：0 忽略（继续遍历）、1 不透明（提交、不调任意命中）、2 非不透明（调任意命中）。
 * variant：0 实例标志 0、1 FORCE_OPACITY_MICROMAP_2_STATE、2 DISABLE_OPACITY_MICROMAPS。prim 0 是带
 * 微贴图的三角形，1～3 是特殊下标 -1、-2、-3，4 是不透明挡板（特殊下标 -2） */
static uint32_t
omm_classify(uint32_t c, uint32_t flags, uint32_t variant, uint32_t r, uint32_t prim)
{
   const int disabled = variant == 2u;
   uint32_t value;

   if (disabled) {
      /* 实例带 DISABLE_OPACITY_MICROMAPS：不看微贴图，按几何的不透明位（本几何为 0）判 */
      int opaque = 0;

      if ((flags & 0x1u) != 0u)
         opaque = 1;
      else if ((flags & 0x2u) != 0u)
         opaque = 0;
      return opaque ? 1u : 2u;
   }
   if (prim == 0u && r < VKRAY_OMM_GRID) {
      const uint32_t level = vkray_omm_cases[c].level;
      const uint32_t idx = omm_micro_index(vkray_omm_uv[r][0], vkray_omm_uv[r][1], level);

      value = omm_status_value(c, idx);
   } else if (prim == 1u) {
      value = 0u; /* -1：整体透明 */
   } else if (prim == 3u) {
      value = 2u; /* -3：整体未知透明 */
   } else {
      value = 1u; /* -2：整体不透明（2 号与挡板 4 号） */
   }
   return omm_result(value, flags, (flags & 0x400u) != 0u || variant == 1u);
}

/* CPU 参照的自检（-selftest，不建 instance 与 device）：微三角形编号对期望值第 1 条的四个与十六个
 * 质心逐格、分类表对期望值第 3 条逐格。返回 1 表示全对 */
static int
omm_selftest(void)
{
   static const float uv1[4][2] = {
      { 1.0f / 6.0f, 1.0f / 6.0f }, { 1.0f / 3.0f, 1.0f / 3.0f },
      { 2.0f / 3.0f, 1.0f / 6.0f }, { 1.0f / 6.0f, 2.0f / 3.0f },
   };
   static const struct {
      uint32_t value, flags, force2, want;
   } cells[] = {
      { 0u, 0x0u, 0, 0u }, { 0u, 0x1u, 0, 0u }, { 0u, 0x2u, 0, 0u }, { 0u, 0x400u, 0, 0u },
      { 1u, 0x0u, 0, 1u }, { 1u, 0x1u, 0, 1u }, { 1u, 0x2u, 0, 2u }, { 1u, 0x0u, 1, 1u },
      { 2u, 0x0u, 0, 2u }, { 2u, 0x1u, 0, 1u }, { 2u, 0x2u, 0, 2u }, { 2u, 0x0u, 1, 0u },
      { 3u, 0x0u, 0, 2u }, { 3u, 0x1u, 0, 1u }, { 3u, 0x2u, 0, 2u }, { 3u, 0x0u, 1, 1u },
   };
   uint32_t bad_idx = 0u, bad_cell = 0u;

   for (uint32_t i = 0; i < 4u; i++)
      if (omm_micro_index(uv1[i][0], uv1[i][1], 1u) != i)
         bad_idx++;
   for (uint32_t i = 0; i < VKRAY_OMM_GRID; i++)
      if (omm_micro_index(vkray_omm_uv[i][0], vkray_omm_uv[i][1], 2u) != i)
         bad_idx++;
   for (uint32_t i = 0; i < sizeof(cells) / sizeof(cells[0]); i++)
      if (omm_result(cells[i].value, cells[i].flags, cells[i].force2 != 0u) != cells[i].want) {
         bad_cell++;
         printf("VKRAY omm selftest cell value=%u flags=0x%x force2=%u want=%u\n", cells[i].value, cells[i].flags,
                cells[i].force2, cells[i].want);
      }
   test_line("omm_selftest", bad_idx == 0u && bad_cell == 0u,
             "micro_index level1=%u level2=%u bad=%u classification cells=%u bad=%u", 4u, VKRAY_OMM_GRID, bad_idx,
             (uint32_t)(sizeof(cells) / sizeof(cells[0])), bad_cell);
   return bad_idx == 0u && bad_cell == 0u;
}

typedef struct VKRAY_OMM_EXPECT {
   uint32_t hit, geom, prim, ah;
   float t;
} VKRAY_OMM_EXPECT;

/* CPU 参照：先三角形 0～3（t=2），再挡板 4（t=4，只在光线 0～15 的路上）。非不透明候选调任意命中，
 * 光线序号为奇数时接受、偶数时忽略；忽略之后继续枚举下一个候选 */
static void
omm_expect(uint32_t c, uint32_t flags, uint32_t variant, uint32_t r, VKRAY_OMM_EXPECT *e)
{
   const uint32_t p = r < VKRAY_OMM_GRID ? 0u : (r - VKRAY_OMM_GRID + 1u);
   uint32_t ah = 0u;
   uint32_t st = omm_classify(c, flags, variant, r, p);

   memset(e, 0, sizeof(*e));
   if (st == 1u) {
      e->hit = 1u;
      e->prim = p;
      e->t = 2.0f;
   } else if (st == 2u) {
      ah++;
      if ((r & 1u) != 0u) {
         e->hit = 1u;
         e->prim = p;
         e->t = 2.0f;
      }
   }
   if (e->hit == 0u && r < VKRAY_OMM_GRID) {
      st = omm_classify(c, flags, variant, r, 4u);
      if (st == 1u) {
         e->hit = 1u;
         e->prim = 4u;
         e->t = 4.0f;
      } else if (st == 2u) {
         ah++;
         if ((r & 1u) != 0u) {
            e->hit = 1u;
            e->prim = 4u;
            e->t = 4.0f;
         }
      }
   }
   e->ah = ah;
}

/* 一遍的判定：逐条光线比状态、几何号、图元号、光线序号、任意命中次数与 t（1e-5 容差）。base 非空时
 * 另比整条记录（拷贝与序列化往返的结果必须与第一遍逐位相同）；rq 为 1 时任意命中次数不比（光线查询
 * 一份没有任意命中着色器） */
static int
omm_judge(const char *test, const uint32_t *rec, uint32_t c, uint32_t flags, uint32_t variant, const uint32_t *base,
          int rq)
{
   uint32_t bad = 0u, r;

   if (rec == NULL) {
      test_line(test, 0, "the submission did not complete (reason above)");
      return 0;
   }
   for (r = 0; r < VKRAY_OMM_RAYS; r++) {
      const uint32_t *one = rec + (size_t)r * VKRAY_OMM_REC;
      VKRAY_OMM_EXPECT e;
      int ok;

      omm_expect(c, flags, variant, r, &e);
      ok = one[0] == e.hit && one[1] == e.geom && one[2] == e.prim && one[3] == r && one[7] == 0u;
      if (!rq)
         ok &= one[4] == e.ah;
      ok &= rq_asfloat(one[5]) <= e.t + 1e-5f && rq_asfloat(one[5]) >= e.t - 1e-5f;
      if (ok && base != NULL)
         ok = memcmp(one, base + (size_t)r * VKRAY_OMM_REC, sizeof(uint32_t) * VKRAY_OMM_REC) == 0;
      if (!ok) {
         bad++;
         if (bad <= 4u)
            printf("VKRAY omm ray test=%s case=%s flags=0x%x instance=%u ray=%u got=[%u %u %u %u %u %.6f] "
                   "want=[%u %u %u %u %u %.6f]\n",
                   test, vkray_omm_cases[c].name, flags, variant, r, one[0], one[1], one[2], one[3], one[4],
                   (double)rq_asfloat(one[5]), e.hit, e.geom, e.prim, r, e.ah, (double)e.t);
      }
   }
   printf("VKRAY omm test=%s case=%s flags=0x%x instance=%u rays=%u bad=%u%s\n", test, vkray_omm_cases[c].name, flags,
          variant, VKRAY_OMM_RAYS, bad, base != NULL ? " compared_with_base=1" : "");
   fflush(stdout);
   test_line(test, bad == 0u, "case=%s flags=0x%x instance=%u rays=%u bad=%u", vkray_omm_cases[c].name, flags,
             variant, VKRAY_OMM_RAYS, bad);
   return bad == 0u;
}

/* 一次光追管线派发：绑微贴图管线与描述符集、写 12 字节推常量、派发 19×1×1 条光线、读回记录 */
static const uint32_t *
omm_trace(const char *what, uint32_t blas_index, uint32_t flags, uint32_t variant)
{
   VKRAY_RTP_PARAMS pc;

   omm_write_as(g.omm.tlas[blas_index].as);
   pc.tmax = 100.0f;
   pc.mask = 1u << variant;
   pc.flags = flags;
   begin_record();
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, g.omm.pipe);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, g.omm.layout, 0u, 1u, &g.omm.set, 0u, NULL);
   vkCmdPushConstants(g.cmd, g.omm.layout, VK_SHADER_STAGE_RAYGEN_BIT_KHR, 0u, sizeof(pc), &pc);
   vkCmdTraceRaysKHR(g.cmd, &g.omm.sbt.raygen, &g.omm.sbt.miss, &g.omm.sbt.hit, &g.omm.sbt.callable, VKRAY_OMM_RAYS,
                     1u, 1u);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&g.omm.records);
   return (const uint32_t *)g.omm.records.map;
}

/* 光线查询一份的一次派发：19 个工作组、每组一个线程 */
static const uint32_t *
omm_trace_rq(const char *what, uint32_t blas_index)
{
   VKRAY_RTP_PARAMS pc;

   omm_write_as(g.omm.tlas[blas_index].as);
   pc.tmax = 100.0f;
   pc.mask = 0x01u;
   pc.flags = 0u;
   begin_record();
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.omm.pipe_rq);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.omm.layout, 0u, 1u, &g.omm.set, 0u, NULL);
   vkCmdPushConstants(g.cmd, g.omm.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0u, sizeof(pc), &pc);
   vkCmdDispatch(g.cmd, VKRAY_OMM_RAYS, 1u, 1u);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&g.omm.records);
   return (const uint32_t *)g.omm.records.map;
}

static void
omm_destroy(void)
{
   VKRAY_OMM *o = &g.omm;

   if (g.dev != VK_NULL_HANDLE) {
      for (uint32_t i = 0; i < o->blas_count && i < VKRAY_OMM_BLAS_MAX; i++) {
         as_destroy(&o->tlas[i]);
         buf_destroy(&o->tlas_scratch[i]);
         buf_destroy(&o->inst[i]);
         as_destroy(&o->blas[i]);
         buf_destroy(&o->blas_scratch[i]);
      }
      if (o->pipe_rq != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, o->pipe_rq, NULL);
      if (o->pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, o->pipe, NULL);
      VkShaderModule mods[5];
      mods[0] = o->mod_rgen;
      mods[1] = o->mod_rchit;
      mods[2] = o->mod_rahit;
      mods[3] = o->mod_rmiss;
      mods[4] = o->mod_rq;
      for (uint32_t i = 0; i < 5u; i++)
         if (mods[i] != VK_NULL_HANDLE)
            vkDestroyShaderModule(g.dev, mods[i], NULL);
      if (o->layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, o->layout, NULL);
      if (o->pool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, o->pool, NULL);
      if (o->set_layout != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, o->set_layout, NULL);
      buf_destroy(&o->sbt.buf);
      buf_destroy(&o->records);
      for (uint32_t i = 0; i < o->mm_count && i < VKRAY_OMM_MM_MAX; i++) {
         if (o->mm[i] != VK_NULL_HANDLE)
            vkDestroyMicromapEXT(g.dev, o->mm[i], NULL);
         buf_destroy(&o->mm_storage[i]);
         buf_destroy(&o->mm_scratch[i]);
      }
      buf_destroy(&o->serial);
      buf_destroy(&o->tri);
      buf_destroy(&o->data);
      buf_destroy(&o->idx);
      buf_destroy(&o->vtx);
   }
   memset(o, 0, sizeof(*o));
}

/* -omm 组：设备不报扩展或特性时整组 SKIP；能力一行；其余十三项各一份微贴图与标志组合 */
static void
run_omm(void)
{
   VKRAY_OMM *o = &g.omm;
   uint32_t base[VKRAY_OMM_RAYS * VKRAY_OMM_REC];
   int ok;

   if (!g.ext_omm_dev || g.omm_feat.micromap != VK_TRUE || vkCreateMicromapEXT == NULL) {
      const char *why = !g.ext_omm                        ? "extension_missing"
                        : !g.ext_omm_dev                  ? "extension_not_enabled"
                        : g.omm_feat.micromap != VK_TRUE  ? "feature_missing"
                                                          : "entry_missing";

      printf("VKRAY skip group reason=no_opacity_micromap: VK_EXT_opacity_micromap %s, device extension %s, "
             "micromap feature %u\n",
             g.ext_omm ? "present" : "missing", g.ext_omm_dev ? "enabled" : "not enabled",
             (unsigned)g.omm_feat.micromap);
      /* 显式选了这一组时整组写一行 SKIP（不计入 RESULT 的 skip）；无参数运行时不写，T91 之前
       * PanVK 缺省不报这个扩展，现有 vkray 切片的 pass=40 fail=0 skip=0 因此不变 */
      if (g.only_mask != 0u) {
         printf("SKIP omm reason=%s %s\n", why, VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME);
         fflush(stdout);
      }
      return;
   }
   printf("VKRAY omm caps extension=VK_EXT_opacity_micromap micromap=%u captureReplay=%u hostCommands=%u "
          "max2StateLevel=%u max4StateLevel=%u\n",
          (unsigned)g.omm_feat.micromap, (unsigned)g.omm_feat.micromapCaptureReplay,
          (unsigned)g.omm_feat.micromapHostCommands, g.omm_props.maxOpacity2StateSubdivisionLevel,
          g.omm_props.maxOpacity4StateSubdivisionLevel);
   test_line("omm_caps",
             g.omm_feat.micromap == VK_TRUE && g.omm_props.maxOpacity2StateSubdivisionLevel >= 2u &&
                g.omm_props.maxOpacity4StateSubdivisionLevel >= 2u,
             "micromap=%u max2StateLevel=%u max4StateLevel=%u captureReplay=%u hostCommands=%u",
             (unsigned)g.omm_feat.micromap, g.omm_props.maxOpacity2StateSubdivisionLevel,
             g.omm_props.maxOpacity4StateSubdivisionLevel, (unsigned)g.omm_feat.micromapCaptureReplay,
             (unsigned)g.omm_feat.micromapHostCommands);

   if (!omm_setup()) {
      for (uint32_t i = VKRAY_TESTS_OMM_FIRST + 1u; i < VKRAY_TESTS_OMM_FIRST + VKRAY_OMM_TESTS; i++)
         test_line(vkray_test_names[i], 0, "the opacity micromap group could not be set up (reason above)");
      return;
   }

   ok = omm_judge("omm_4state", omm_trace("omm_4state", 0u, 0x0u, 0u), 0u, 0x0u, 0u, NULL, 0);
   if (ok)
      memcpy(base, o->records.map, sizeof(base));
   omm_judge("omm_ray_2state", omm_trace("omm_ray_2state", 0u, 0x400u, 0u), 0u, 0x400u, 0u, NULL, 0);
   omm_judge("omm_ray_opaque", omm_trace("omm_ray_opaque", 0u, 0x1u, 0u), 0u, 0x1u, 0u, NULL, 0);
   omm_judge("omm_ray_noopaque", omm_trace("omm_ray_noopaque", 0u, 0x2u, 0u), 0u, 0x2u, 0u, NULL, 0);
   omm_judge("omm_inst_2state", omm_trace("omm_inst_2state", 0u, 0x0u, 1u), 0u, 0x0u, 1u, NULL, 0);
   omm_judge("omm_inst_disable", omm_trace("omm_inst_disable", 0u, 0x0u, 2u), 0u, 0x0u, 2u, NULL, 0);
   omm_judge("omm_map_2state", omm_trace("omm_map_2state", 1u, 0x0u, 0u), 1u, 0x0u, 0u, NULL, 0);
   omm_judge("omm_level0", omm_trace("omm_level0", 2u, 0x0u, 0u), 2u, 0x0u, 0u, NULL, 0);
   if (g.omm_props.maxOpacity4StateSubdivisionLevel >= 5u)
      omm_judge("omm_level5", omm_trace("omm_level5", 3u, 0x0u, 0u), 3u, 0x0u, 0u, NULL, 0);
   else
      skip_line("omm_level5", "reason=maxOpacity4StateSubdivisionLevel=%u",
                g.omm_props.maxOpacity4StateSubdivisionLevel);
   omm_judge("omm_clone", omm_trace("omm_clone", 4u, 0x0u, 0u), 0u, 0x0u, 0u, ok ? base : NULL, 0);
   omm_judge("omm_serial", omm_trace("omm_serial", 5u, 0x0u, 0u), 0u, 0x0u, 0u, ok ? base : NULL, 0);
   omm_judge("omm_compact", omm_trace("omm_compact", 6u, 0x0u, 0u), 0u, 0x0u, 0u, ok ? base : NULL, 0);
   omm_judge("omm_rq", omm_trace_rq("omm_rq", 0u), 0u, 0x0u, 0u, NULL, 1);
}

/* ------------------------------------------------------------------------------------------------------------------
 * -ser 组：命中对象（VK_EXT_ray_tracing_invocation_reorder）
 * ------------------------------------------------------------------------------------------------------------------ */

typedef struct VKRAY_SER_PARAMS {
   float tmax;
   uint32_t mask;
   uint32_t flags;
   uint32_t mode;
} VKRAY_SER_PARAMS;

_Static_assert(sizeof(VKRAY_SER_PARAMS) == 16u, "ser push constants must be 16 bytes so that they match SerParams");

/* 建 -ser 组的两条管线：一条用 ser.rgen 选模式，一条把最近命中换成 ser_chit.rchit。其余阶段与组
 * 与光追管线组的完整管线相同 */
static int
ser_make_pipeline(VkShaderModule raygen, VkShaderModule hg0, VkPipeline *out, const char *what)
{
   VKRAY_RTP *p = &g.rtp;
   VkPipelineShaderStageCreateInfo st[9];
   VkRayTracingShaderGroupCreateInfoKHR gr[VKRAY_RTP_GROUPS];
   VkRayTracingPipelineCreateInfoKHR ci;
   VkResult res;

   rtp_stage(&st[0], VK_SHADER_STAGE_RAYGEN_BIT_KHR, raygen);
   rtp_stage(&st[1], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss0);
   rtp_stage(&st[2], VK_SHADER_STAGE_MISS_BIT_KHR, p->mod_miss1);
   rtp_stage(&st[3], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, hg0);
   rtp_stage(&st[4], VK_SHADER_STAGE_ANY_HIT_BIT_KHR, p->mod_hg1_ahit);
   rtp_stage(&st[5], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg1_chit);
   rtp_stage(&st[6], VK_SHADER_STAGE_INTERSECTION_BIT_KHR, p->mod_hg2_isec);
   rtp_stage(&st[7], VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, p->mod_hg2_chit);
   rtp_stage(&st[8], VK_SHADER_STAGE_CALLABLE_BIT_KHR, p->mod_call);
   for (uint32_t i = 0; i < VKRAY_RTP_GROUPS; i++)
      rtp_group(&gr[i], VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR);
   gr[VKRAY_RTP_RAYGEN].generalShader = 0u;
   gr[VKRAY_RTP_MISS0].generalShader = 1u;
   gr[VKRAY_RTP_MISS1].generalShader = 2u;
   gr[VKRAY_RTP_HIT0].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT0].closestHitShader = 3u;
   gr[VKRAY_RTP_HIT1].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT1].anyHitShader = 4u;
   gr[VKRAY_RTP_HIT1].closestHitShader = 5u;
   gr[VKRAY_RTP_HIT2].type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR;
   gr[VKRAY_RTP_HIT2].intersectionShader = 6u;
   gr[VKRAY_RTP_HIT2].closestHitShader = 7u;
   gr[VKRAY_RTP_CALLABLE].generalShader = 8u;

   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
   ci.stageCount = 9u;
   ci.pStages = st;
   ci.groupCount = VKRAY_RTP_GROUPS;
   ci.pGroups = gr;
   ci.maxPipelineRayRecursionDepth = 2u;
   ci.layout = g.ser.layout;
   res = vkCreateRayTracingPipelinesKHR(g.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1u, &ci, NULL, out);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreateRayTracingPipelinesKHR(%s) -> %s (%d)\n", what, vk_result_str(res), (int)res);
      return 0;
   }
   return 1;
}

static int
ser_setup(void)
{
   VKRAY_SER *s = &g.ser;
   VkPushConstantRange pcr;
   VkPipelineLayoutCreateInfo pli;
   VkResult res;

   memset(&pcr, 0, sizeof(pcr));
   pcr.stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   pcr.offset = 0u;
   pcr.size = (uint32_t)sizeof(VKRAY_SER_PARAMS);
   memset(&pli, 0, sizeof(pli));
   pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   pli.setLayoutCount = 1u;
   pli.pSetLayouts = &g.rtp.set_layout;
   pli.pushConstantRangeCount = 1u;
   pli.pPushConstantRanges = &pcr;
   res = vkCreatePipelineLayout(g.dev, &pli, NULL, &s->layout);
   if (res != VK_SUCCESS) {
      printf("ERROR: vkCreatePipelineLayout(ser) -> %s (%d)\n", vk_result_str(res), (int)res);
      return 0;
   }
   s->mod_rgen = vkray_module(ser_rgen_spv, SER_RGEN_SPV_WORDS, "ser.rgen");
   s->mod_chit = vkray_module(ser_chit_rchit_spv, SER_CHIT_RCHIT_SPV_WORDS, "ser_chit.rchit");
   if (s->mod_rgen == VK_NULL_HANDLE || s->mod_chit == VK_NULL_HANDLE)
      return 0;
   if (!ser_make_pipeline(s->mod_rgen, g.rtp.mod_hg0, &s->pipe, "ser"))
      return 0;
   if (!ser_make_pipeline(g.rtp.mod_rgen, s->mod_chit, &s->pipe_chit, "ser_chit"))
      return 0;
   if (!rtp_sbt_create(&s->sbt, s->pipe, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full, 0u, 0u,
                       "ser shader binding table"))
      return 0;
   if (!rtp_sbt_create(&s->sbt_chit, s->pipe_chit, VKRAY_RTP_GROUPS, vkray_rtp_table_full, vkray_rtp_recs_full, 0u,
                       0u, "ser_chit shader binding table"))
      return 0;
   return 1;
}

/* 一次 -ser 派发：16×16 条光线、模式由推常量给出、着色器表取给定的一份 */
static const uint32_t *
ser_trace(const char *what, uint32_t mode, VkPipeline pipe, const VKRAY_RTP_SBT *t)
{
   VKRAY_SER_PARAMS pc;

   pc.tmax = 100.0f;
   pc.mask = 0xffu;
   pc.flags = 0u;
   pc.mode = mode;
   rtp_prefill();
   begin_record();
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipe);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, g.ser.layout, 0u, 1u, &g.rtp.set, 0u, NULL);
   vkCmdPushConstants(g.cmd, g.ser.layout, VK_SHADER_STAGE_RAYGEN_BIT_KHR, 0u, sizeof(pc), &pc);
   vkCmdTraceRaysKHR(g.cmd, &t->raygen, &t->miss, &t->hit, &t->callable, VKRAY_RTP_GRID, VKRAY_RTP_GRID, 1u);
   barrier_shader_to_host(g.cmd);
   if (!rtp_submit(what))
      return NULL;
   buf_invalidate(&g.rtp.records);
   return (const uint32_t *)g.rtp.records.map;
}

static void
ser_destroy(void)
{
   VKRAY_SER *s = &g.ser;

   if (g.dev != VK_NULL_HANDLE) {
      buf_destroy(&s->sbt_chit.buf);
      buf_destroy(&s->sbt.buf);
      if (s->pipe_chit != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, s->pipe_chit, NULL);
      if (s->pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, s->pipe, NULL);
      if (s->mod_rgen != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, s->mod_rgen, NULL);
      if (s->mod_chit != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, s->mod_chit, NULL);
      if (s->layout != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, s->layout, NULL);
   }
   memset(s, 0, sizeof(*s));
}

/* -ser 组：设备不报扩展或特性时整组 SKIP。ser_A 取 pass A 的判据（与 rtp_A 逐位相同），其余各项
 * 按各自的读取值与执行结果写 PASS/FAIL */
static void
run_ser(void)
{
   VKRAY_SER *s = &g.ser;
   const VKRAY_RTP_PASS *a = &vkray_rtp_passes[0];
   uint32_t saved[VKRAY_RTP_RAYS * VKRAY_RTP_REC];
   const uint32_t *rec;
   uint32_t bad, r;
   VKRAY_RTP_VERDICT v;
   int verdict;

   if (!g.ext_ser_dev || g.ser_feat.rayTracingInvocationReorder != VK_TRUE) {
      const char *why = !g.ext_ser                               ? "extension_missing"
                        : !g.ext_ser_dev                         ? "extension_not_enabled"
                        : g.ser_feat.rayTracingInvocationReorder != VK_TRUE ? "feature_missing"
                                                                             : "entry_missing";

      printf("VKRAY skip group reason=no_ray_tracing_invocation_reorder: VK_EXT_ray_tracing_invocation_reorder %s, "
             "device extension %s, feature %u\n",
             g.ext_ser ? "present" : "missing", g.ext_ser_dev ? "enabled" : "not enabled",
             (unsigned)g.ser_feat.rayTracingInvocationReorder);
      /* 同 -omm：显式选了才整组写一行 SKIP，不计数 */
      if (g.only_mask != 0u) {
         printf("SKIP ser reason=%s %s\n", why, VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME);
         fflush(stdout);
      }
      return;
   }
   if (g.rtp.pipe == VK_NULL_HANDLE && !rtp_create()) {
      for (uint32_t i = VKRAY_TESTS_SER_FIRST; i < VKRAY_TESTS_SER_FIRST + VKRAY_SER_TESTS; i++)
         test_line(vkray_test_names[i], 0, "the ray tracing pipeline scene could not be set up (reason above)");
      return;
   }
   if (!ser_setup()) {
      for (uint32_t i = VKRAY_TESTS_SER_FIRST; i < VKRAY_TESTS_SER_FIRST + VKRAY_SER_TESTS; i++)
         test_line(vkray_test_names[i], 0, "the invocation reorder group could not be set up (reason above)");
      return;
   }

   /* ser_A：命中对象追踪 + 重排提示 + 执行，结果与 rtp_A 逐位相同 */
   memset(saved, 0, sizeof(saved));
   rec = ser_trace("ser_A", 0u, s->pipe, &s->sbt);
   verdict = rtp_apply("ser_A", a, rec, &v);
   rtp_emit("ser_A", a, verdict, &v);
   if (rec != NULL)
      memcpy(saved, rec, sizeof(saved));

   /* ser_get：命中对象的各读取方法与执行得到的载荷逐项比较 */
   rec = ser_trace("ser_get", 1u, s->pipe, &s->sbt);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS; r++)
         if (rec[(size_t)r * VKRAY_RTP_REC + 7u] != 0u) {
            bad++;
            if (bad <= 12u)
               printf("VKRAY ser_get ray=%u cid=%u geom=%u prim=%u mismatch_mask=0x%x\n", r,
                      saved[(size_t)r * VKRAY_RTP_REC + 1u], saved[(size_t)r * VKRAY_RTP_REC + 4u],
                      saved[(size_t)r * VKRAY_RTP_REC + 3u], rec[(size_t)r * VKRAY_RTP_REC + 7u]);
         }
   test_line("ser_get", rec != NULL && bad == 0u, "rays=%u mismatched=%u", VKRAY_RTP_RAYS, bad);

   /* ser_miss：把命中对象记成未命中 1 再执行，未命中 1 写第 1 个字 0xff */
   rec = ser_trace("ser_miss", 2u, s->pipe, &s->sbt);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS; r++) {
         const uint32_t *one = rec + (size_t)r * VKRAY_RTP_REC;

         if (one[0] != 0u || one[1] != 0xffu)
            bad++;
      }
   test_line("ser_miss", rec != NULL && bad == 0u, "rays=%u not_miss1=%u", VKRAY_RTP_RAYS, bad);

   /* ser_nop：空对象执行之后不运行任何着色器，载荷保持预填的 0xdeadbeef */
   rec = ser_trace("ser_nop", 3u, s->pipe, &s->sbt);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS * VKRAY_RTP_REC; r++)
         if (rec[r] != VKRAY_RTP_PREFILL)
            bad++;
   test_line("ser_nop", rec != NULL && bad == 0u, "words=%u changed=%u", VKRAY_RTP_RAYS * VKRAY_RTP_REC, bad);

   /* ser_sbt：把着色器表下标改到命中记录 1（HG1），命中记录的标签是 0x22 */
   rec = ser_trace("ser_sbt", 4u, s->pipe, &s->sbt);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS; r++) {
         const uint32_t *one = rec + (size_t)r * VKRAY_RTP_REC;

         if (one[0] == 1u && (one[6] >> 8) != 0x22u)
            bad++;
         else if (one[0] != 0u && one[0] != 1u)
            bad++;
      }
   test_line("ser_sbt", rec != NULL && bad == 0u, "rays=%u wrong_tag=%u", VKRAY_RTP_RAYS, bad);

   /* ser_rq：光线查询提交之后记成命中对象再执行，载荷与已提交值逐项比较 */
   rec = ser_trace("ser_rq", 5u, s->pipe, &s->sbt);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS; r++)
         if (rec[(size_t)r * VKRAY_RTP_REC + 7u] != 0u) {
            bad++;
            if (bad <= 4u)
               printf("VKRAY ser_rq ray=%u mismatch_mask=0x%x\n", r, rec[(size_t)r * VKRAY_RTP_REC + 7u]);
         }
   test_line("ser_rq", rec != NULL && bad == 0u, "rays=%u mismatched=%u", VKRAY_RTP_RAYS, bad);

   /* ser_chit：最近命中里再用命中对象发第二条光线；记录前 7 个字与 rtp_A 相同，第 8 个字是 rtp_A
    * 的第 8 个字去掉可调用着色器写下的高 16 位 */
   rec = ser_trace("ser_chit", 0u, s->pipe_chit, &s->sbt_chit);
   bad = 0u;
   if (rec != NULL)
      for (r = 0; r < VKRAY_RTP_RAYS; r++) {
         const uint32_t *one = rec + (size_t)r * VKRAY_RTP_REC;
         const uint32_t *was = saved + (size_t)r * VKRAY_RTP_REC;

         if (memcmp(one, was, sizeof(uint32_t) * 7u) != 0 || one[7] != (was[7] & 0xffffu)) {
            bad++;
            if (bad <= 4u)
               printf("VKRAY ser_chit ray=%u got=[%u %u %u %u %u %u %u %u] want=[%u %u %u %u %u %u %u %u]\n", r, one[0],
                      one[1], one[2], one[3], one[4], one[5], one[6], one[7], was[0], was[1], was[2], was[3], was[4],
                      was[5], was[6], was[7] & 0xffffu);
         }
      }
   test_line("ser_chit", rec != NULL && bad == 0u, "rays=%u mismatched=%u", VKRAY_RTP_RAYS, bad);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 清理、用法与 main
 * ------------------------------------------------------------------------------------------------------------------ */
static void
cleanup(void)
{
   g_step = "cleanup";
   if (g.dev != VK_NULL_HANDLE) {
      if (vkDeviceWaitIdle != NULL)
         (void)vkDeviceWaitIdle(g.dev);
      rq_destroy();
      ser_destroy();
      omm_destroy();
      rtp_destroy();
      scene_destroy();
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL);
      vkDestroyDevice(g.dev, NULL);
   }
   g.fence = VK_NULL_HANDLE;
   g.cpool = VK_NULL_HANDLE;
   g.cmd = VK_NULL_HANDLE;
   g.queue = VK_NULL_HANDLE;
   g.dev = VK_NULL_HANDLE;
   if (g.messenger != VK_NULL_HANDLE)
      vkDestroyDebugUtilsMessengerEXT(g.inst, g.messenger, NULL);
   g.messenger = VK_NULL_HANDLE;
   if (g.inst != VK_NULL_HANDLE)
      vkDestroyInstance(g.inst, NULL);
   g.inst = VK_NULL_HANDLE;
}

static void
usage(void)
{
   printf("vkray " VKRAY_VERSION "\n"
          "usage: vkray [-d <device index>] [-t <timeout ms>] [-strict] [-split] [-omm] [-ser] [-selftest]\n"
          "             [-perf] [-reps <n>] [-only <list>] [-v] [-q]\n"
          "  The acceleration structure group runs in order: caps (extensions, features, properties, limits),\n"
          "  sizes (triangles, AABBs and instances at 1, 2, 3, 4, 7, 100 and 1000 leaves), build, compact,\n"
          "  serialize (a round trip through a host-visible buffer and the 56-byte serialized header), update\n"
          "  (in place and out of place) and queries (the four acceleration structure query types). The device\n"
          "  must report VK_KHR_acceleration_structure; without it every subtest is skipped with a reason.\n"
          "  The ray query group then runs 256 rays (a 16x16 grid) through nine passes with the compute shader\n"
          "  (rq_comp_A..I), once with the acceleration structure taken from the push constant device address\n"
          "  (rq_addr_A), twice with the fragment shader into an offscreen 16x16 target (rq_frag_A, rq_frag_C)\n"
          "  and twice with an empty acceleration structure (rq_null: a null descriptor and address 0).\n"
          "  The ray tracing pipeline group then prints the VK_KHR_ray_tracing_pipeline features and\n"
          "  properties against the spec limits (rtp_caps), builds its own scene (instance 12 takes hit\n"
          "  record 2), creates the seven-group pipeline and the monolithic variant, checks the seven\n"
          "  group handles and the shader binding table (rtp_handles), traces the nine passes\n"
          "  (rtp_A..rtp_J), the monolithic variant (rtp_flat_A), a 13x7 grid with a pre-filled record\n"
          "  buffer (rtp_partial), a 64-byte hit record stride (rtp_stride), the two indirect commands\n"
          "  (rtp_indirect, rtp_indirect2), two linked pipeline libraries (rtp_library), the stack\n"
          "  sizes with the dynamic stack size state (rtp_stack) and two copies of the full pipeline\n"
          "  with the skip-triangles and skip-AABBs pipeline flags (rtp_pflags_tri,\n"
          "  rtp_pflags_aabb). It draws nothing and presents nothing.\n"
          "  Nothing is presented, no window is created.\n"
          "  -d <n>   pick physical device n (default: first device with VK_KHR_acceleration_structure)\n"
          "  -t <ms>  fence timeout, default 60000\n"
          "  -strict  judge the sizes subtest against the BVH layout recorded in the reference table (and the ray\n"
          "           tracing pipeline properties against the values this driver should report)\n"
          "  -split   build BLAS0, BLAS1 and the TLAS in three separate submissions (default: one)\n"
          "  -omm     run only the opacity micromap group (VK_EXT_opacity_micromap): a four-state level 2\n"
          "           micromap (transparent, opaque, unknown transparent, unknown opaque by index), the ray\n"
          "           flags and the two instance flags, a two-state map, level 0 and level 5, a clone, a\n"
          "           serialized round trip, a compacted copy and the same scene through a ray query\n"
          "  -ser     run only the invocation reorder group (VK_EXT_ray_tracing_invocation_reorder): the A\n"
          "           pass through hit objects, the getters, record miss/empty, the shader binding table\n"
          "           index, record from a ray query and a hit object in the closest hit shader\n"
          "  -selftest  only run the CPU reference self check (microtriangle numbering against the expected\n"
          "           table and the opacity classification table); no instance or device is created\n"
          "  -perf    only run the performance cases on their own scene (the forty subtests above are\n"
          "           not run): nine build and update cases, then four trace cases on a PREFER_FAST_TRACE\n"
          "           T(8, M256) with 1280x720 rays (trace_primary, trace_scatter through the ray tracing\n"
          "           pipeline; rq_primary, rq_scatter through a ray query in an 8x8 compute shader).\n"
          "           Each case prints TEST perf_<case> PASS|FAIL|SKIP and a VKRAY-PERF readout line:\n"
          "           case, what=build|update|trace, samples, median_us, min_us, max_us; build and update\n"
          "           also print prebuild, compacted and leaves, the trace cases rays, hits, checksum_id\n"
          "           and checksum_t. One warm-up and n timed samples, one submission per sample with a\n"
          "           TOP_OF_PIPE and a BOTTOM_OF_PIPE timestamp around the measured command only; the\n"
          "           trace cases also fail when checksum_id changes between samples or the two entries\n"
          "           report a different number of hits (the per-ray comparison prints a compare= line).\n"
          "           A single submission above 1.5 s fails the case; without a device timestamp the\n"
          "           whole group is skipped with reason=no_timestamps\n"
          "  -reps <n> timed samples per perf case, default 5, range 3..15 (only meaningful with -perf)\n"
          "  -only <list>  run only these, comma separated: caps, sizes, build, rq, compact, serialize,\n"
          "           update, queries, rtp, omm, ser (or any rtp_* name); under -perf: the perf case names\n"
          "           and the groups perf_build and perf_trace. The others print SKIP\n"
          "           reason=not_selected. build also runs when anything after it is selected (rtp does\n"
          "           not depend on build: it builds its own scene)\n"
          "  Every submission prints 'VKRAY progress step=\"...\" submit' before it and '... done ms=' after it.\n"
          "  Every TEST line ends with ms=<time since the previous TEST line> (the first one counts from the\n"
          "  start of main, loader, instance and device included); one instance and one device serve all\n"
          "  subtests.\n"
          "  -v       also print VK_EXT_debug_utils INFO messages\n"
          "  -q       do not enable VK_EXT_debug_utils\n"
          "  -h       print this usage\n"
          "exit codes: 0 pass (skips allowed), 1 mismatch, 2 no loader, 3 instance, 4 Vulkan error, 5 timeout,\n"
          "            6 no suitable device, 64 usage\n");
}

static int
parse_u32(const char *s, uint32_t *out)
{
   char *end = NULL;
   const unsigned long v = strtoul(s, &end, 0);
   if (end == s || *end != '\0' || v > 0xFFFFFFFFul)
      return 0;
   *out = (uint32_t)v;
   return 1;
}

/* 崩溃时打印一行，便于板上判读：异常码与当前步骤 */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   const unsigned long code = ep != NULL ? (unsigned long)ep->ExceptionRecord->ExceptionCode : 0ul;
   printf("\nCRASH: exception 0x%08lx in step '%s'\n", code, g_step);
   fflush(stdout);
   TerminateProcess(GetCurrentProcess(), (UINT)code);
   return EXCEPTION_CONTINUE_SEARCH;
}

/* abort() 的崩溃行：UCRT 先发 SIGABRT，处理函数返回后以 __fastfail 结束进程，不经过 crash_filter */
static void
abort_handler(int sig)
{
   (void)sig;
   fflush(stdout);
   printf("\nCRASH: abort in step '%s'\n", g_step);
   fflush(stdout);
}

/* 设备是否报某个扩展 */
static int
device_has_ext(VkPhysicalDevice pd, const char *name)
{
   uint32_t n = 0;
   if (vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL) != VK_SUCCESS || n == 0)
      return 0;
   VkExtensionProperties *ep = (VkExtensionProperties *)calloc(n, sizeof(*ep));
   if (ep == NULL)
      return 0;
   int found = 0;
   if (vkEnumerateDeviceExtensionProperties(pd, NULL, &n, ep) >= 0)
      for (uint32_t i = 0; i < n; i++)
         if (strcmp(ep[i].extensionName, name) == 0) {
            found = 1;
            break;
         }
   free(ep);
   return found;
}

int
main(int argc, char **argv)
{
   g_test_t0 = now_ms();
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, abort_handler);
   uint32_t want_dev = UINT32_MAX, timeout_ms = 60000;
   const char *only_list = NULL; /* -only 的原文：等全部参数读完再按是否 -perf 解析 */
   uint32_t reps = 0;            /* -reps 的取值，0 表示没给 */
   int reps_given = 0;
   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-d") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &want_dev)) {
         i++;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &timeout_ms)) {
         i++;
      } else if (strcmp(a, "-strict") == 0) {
         g.strict = 1;
      } else if (strcmp(a, "-split") == 0) {
         g.split_build = 1;
      } else if (strcmp(a, "-omm") == 0) {
         g.only_mask |= 1u << VKRAY_ONLY_OMM;
         g.quiet_unselected = 1;
      } else if (strcmp(a, "-ser") == 0) {
         g.only_mask |= 1u << VKRAY_ONLY_SER;
         g.quiet_unselected = 1;
      } else if (strcmp(a, "-selftest") == 0) {
         g.selftest = 1;
      } else if (strcmp(a, "-perf") == 0) {
         g.perf = 1;
      } else if (strcmp(a, "-reps") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &reps)) {
         i++;
         reps_given = 1;
         if (reps < VKRAY_PERF_REPS_MIN || reps > VKRAY_PERF_REPS_MAX) {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-only") == 0 && i + 1 < argc) {
         only_list = argv[i + 1];
         i++;
      } else if (strcmp(a, "-v") == 0) {
         g.verbose = 1;
      } else if (strcmp(a, "-q") == 0) {
         g.quiet = 1;
      } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0 || strcmp(a, "/?") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   /* -only 的名单按是否 -perf 解析：-perf 下认性能用例名与 perf_build、perf_trace 两个组名，
   * 否则按九个组名解析；-reps 只在 -perf 下有意义 */
   if (g.selftest) {
      const int ok = omm_selftest();

      return finish(ok ? EXIT_PASS : EXIT_MISMATCH);
   }
   if (only_list != NULL) {
      if (g.perf) {
         if (!vkray_perf_only_parse(only_list)) {
            usage();
            return EXIT_USAGE;
         }
      } else if (!parse_only(only_list, &g.only_mask)) {
         usage();
         return EXIT_USAGE;
      }
   }
   if (reps_given && !g.perf) {
      usage();
      return EXIT_USAGE;
   }
   if (g.perf) {
      perf.reps = reps_given ? reps : VKRAY_PERF_DEFAULT_REPS;
      /* 没给 -only 时全部运行；给了就由 vkray_perf_only_parse 清零 only_all 并逐项置位 */
      perf.only_all = only_list == NULL;
   }
   if (timeout_ms == 0) {
      usage();
      return EXIT_USAGE;
   }
   g.timeout_ns = (uint64_t)timeout_ms * 1000000ull;

   printf("vkray %s, %s build; timeout %u ms%s\n", VKRAY_VERSION,
#if defined(_M_ARM64)
          "ARM64",
#elif defined(_M_IX86)
          "x86",
#else
          "x64",
#endif
          timeout_ms, g.strict ? "; strict" : "");
   fflush(stdout);

   /* ---- loader ---- */
   g_step = "LoadLibraryW(vulkan-1.dll)";
   g.lib = LoadLibraryW(L"vulkan-1.dll");
   if (g.lib == NULL) {
      printf("ERROR: LoadLibraryW(vulkan-1.dll) failed (GetLastError %lu)\n", GetLastError());
      return finish(EXIT_NO_LOADER);
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g.lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf("ERROR: vulkan-1.dll has no vkGetInstanceProcAddr\n");
      return finish(EXIT_NO_LOADER);
   }
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf("ERROR: vulkan-1.dll has no vkCreateInstance\n");
      return finish(EXIT_NO_LOADER);
   }

   /* ---- instance：Vulkan 1.2 起（bufferDeviceAddress 是核心特性）；调试回调在层或驱动给出时建 ---- */
   uint32_t loader_ver = VK_API_VERSION_1_1;
   if (vkEnumerateInstanceVersion != NULL && vkEnumerateInstanceVersion(&loader_ver) != VK_SUCCESS)
      loader_ver = VK_API_VERSION_1_1;
   const uint32_t inst_api = loader_ver >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;
   g_step = "vkCreateInstance";
   {
      VkApplicationInfo app;
      memset(&app, 0, sizeof(app));
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.pApplicationName = "vkray";
      app.applicationVersion = 1;
      app.pEngineName = "gpu-win";
      app.engineVersion = 1;
      app.apiVersion = inst_api;
      int use_debug = 0;
      if (!g.quiet && vkEnumerateInstanceExtensionProperties != NULL) {
         VkExtensionProperties ext[256];
         uint32_t next = 256;
         const VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &next, ext);
         for (uint32_t i = 0; (r == VK_SUCCESS || r == VK_INCOMPLETE) && i < next; i++)
            if (strcmp(ext[i].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
               use_debug = 1;
      }
      static const char *const debug_ext[] = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME };
      VkDebugUtilsMessengerCreateInfoEXT mci;
      memset(&mci, 0, sizeof(mci));
      mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                            (g.verbose ? VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT : 0);
      mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
      mci.pfnUserCallback = debug_cb;
      VkInstanceCreateInfo ici;
      memset(&ici, 0, sizeof(ici));
      ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      ici.pApplicationInfo = &app;
      if (use_debug) {
         ici.pNext = &mci;
         ici.enabledExtensionCount = 1;
         ici.ppEnabledExtensionNames = debug_ext;
      }
      VK_TRY(vkCreateInstance(&ici, NULL, &g.inst));
      if (use_debug) {
         vkCreateDebugUtilsMessengerEXT =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkCreateDebugUtilsMessengerEXT");
         vkDestroyDebugUtilsMessengerEXT =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkDestroyDebugUtilsMessengerEXT");
         if (vkCreateDebugUtilsMessengerEXT != NULL && vkDestroyDebugUtilsMessengerEXT != NULL &&
             vkCreateDebugUtilsMessengerEXT(g.inst, &mci, NULL, &g.messenger) != VK_SUCCESS)
            g.messenger = VK_NULL_HANDLE;
      }
   }
#define LOAD_INSTANCE(name)                                                                                        \
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                        \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing instance entry point " #name);
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

   /* ---- 选设备：缺省取第一个报 VK_KHR_acceleration_structure 的 ---- */
   g_step = "select device";
   uint32_t ndev = 0;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, NULL);
      if (r == VK_ERROR_INITIALIZATION_FAILED)
         ndev = 0;
      else if (r != VK_SUCCESS)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   if (ndev == 0)
      fail_other(EXIT_NO_DEVICE, "0 physical devices (PanVK: device missing / not brought up)");
   VkPhysicalDevice pds[16];
   if (ndev > 16u)
      ndev = 16u;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);
      if (r != VK_SUCCESS && r != VK_INCOMPLETE)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < ndev; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      const int has_as = device_has_ext(pds[i], VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
      printf("VKRAY device[%u] %s (api %u.%u.%u, VK_KHR_acceleration_structure %s)\n", i, p.deviceName,
             VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
             VK_API_VERSION_PATCH(p.apiVersion), has_as ? "present" : "missing");
      if (want_dev == UINT32_MAX && pick == UINT32_MAX && has_as)
         pick = i;
   }
   if (want_dev != UINT32_MAX) {
      if (want_dev >= ndev)
         fail_other(EXIT_USAGE, "-d is beyond the device count");
      pick = want_dev;
   } else if (pick == UINT32_MAX) {
      printf("VKRAY skip group reason=no_acceleration_structure: no device reports "
             "VK_KHR_acceleration_structure; every subtest is skipped\n");
      if (g.perf)
         vkray_perf_skip_all("reason=no_acceleration_structure");
      else
         skip_all("reason=no_acceleration_structure");
      cleanup();
      return finish(EXIT_PASS);
   }
   g.pd = pds[pick];
   {
      VkPhysicalDeviceProperties props;
      vkGetPhysicalDeviceProperties(g.pd, &props);
      snprintf(g.dev_name, sizeof(g.dev_name), "%s", props.deviceName);
   }
   printf("VKRAY using device[%u] %s\n", pick, g.dev_name);

   /* ---- 扩展与特性：五个扩展、特性链与属性链。VK_KHR_ray_tracing_pipeline 的依赖是 Vulkan 1.2 或
    * VK_KHR_spirv_1_4，本探针只按 1.2 启用它（实例按 1.1 建时不启用，光追管线组按扩展未启用跳过） ---- */
   g.ext_as = device_has_ext(g.pd, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
   g.ext_rq = device_has_ext(g.pd, VK_KHR_RAY_QUERY_EXTENSION_NAME);
   g.ext_dho = device_has_ext(g.pd, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
   g.ext_maint1 = device_has_ext(g.pd, VK_KHR_RAY_TRACING_MAINTENANCE_1_EXTENSION_NAME);
   g.ext_rob2 = device_has_ext(g.pd, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
   g.ext_rtp = device_has_ext(g.pd, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
   g.ext_rtp_dev = g.ext_rtp && inst_api >= VK_API_VERSION_1_2;
   g.ext_plib = device_has_ext(g.pd, VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
   g.ext_omm = device_has_ext(g.pd, VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME);
   g.ext_omm_dev = g.ext_omm && inst_api >= VK_API_VERSION_1_1;
   g.ext_ser = device_has_ext(g.pd, VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME);
   g.ext_ser_dev = g.ext_ser && g.ext_rtp_dev;
   /* 库句柄的扩展先查 KHR 名、再查 EXT 名（两者是同一个特性，结构类型与枚举值都相同） */
   g.plib_handles_ext = NULL;
   if (device_has_ext(g.pd, "VK_KHR_pipeline_library_group_handles"))
      g.plib_handles_ext = "VK_KHR_pipeline_library_group_handles";
   else if (device_has_ext(g.pd, VK_EXT_PIPELINE_LIBRARY_GROUP_HANDLES_EXTENSION_NAME))
      g.plib_handles_ext = VK_EXT_PIPELINE_LIBRARY_GROUP_HANDLES_EXTENSION_NAME;
   g.ext_plib_handles = g.plib_handles_ext != NULL;
   if (!g.ext_as) {
      printf("VKRAY skip group reason=no_acceleration_structure: device[%u] %s does not report "
             "VK_KHR_acceleration_structure\n",
             pick, g.dev_name);
      if (g.perf)
         vkray_perf_skip_all("reason=no_acceleration_structure");
      else
         skip_all("reason=no_acceleration_structure");
      cleanup();
      return finish(EXIT_PASS);
   }
   memset(&g.as_feat, 0, sizeof(g.as_feat));
   memset(&g.rq_feat, 0, sizeof(g.rq_feat));
   memset(&g.rtp_feat, 0, sizeof(g.rtp_feat));
   memset(&g.rt1_feat, 0, sizeof(g.rt1_feat));
   memset(&g.plib_handles_feat, 0, sizeof(g.plib_handles_feat));
   memset(&g.rob2_feat, 0, sizeof(g.rob2_feat));
   memset(&g.omm_feat, 0, sizeof(g.omm_feat));
   memset(&g.omm_props, 0, sizeof(g.omm_props));
   memset(&g.ser_feat, 0, sizeof(g.ser_feat));
   memset(&g.ser_props, 0, sizeof(g.ser_props));
   memset(&g.core_feat, 0, sizeof(g.core_feat));
   memset(&g.v12_feat, 0, sizeof(g.v12_feat));
   memset(&g.as_props, 0, sizeof(g.as_props));
   memset(&g.rtp_props, 0, sizeof(g.rtp_props));
   memset(&g.id_props, 0, sizeof(g.id_props));
   g.as_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
   g.rq_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
   g.rtp_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;
   g.rt1_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_MAINTENANCE_1_FEATURES_KHR;
   g.plib_handles_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_LIBRARY_GROUP_HANDLES_FEATURES_EXT;
   g.rob2_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
   g.omm_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;
   g.omm_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_PROPERTIES_EXT;
   g.ser_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_EXT;
   g.ser_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_PROPERTIES_EXT;
   g.v12_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   g.as_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
   g.rtp_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;
   g.id_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
   {
      void *fchain = &g.v12_feat;
      if (g.ext_rob2) {
         g.rob2_feat.pNext = fchain;
         fchain = &g.rob2_feat;
      }
      if (g.ext_maint1) {
         g.rt1_feat.pNext = fchain;
         fchain = &g.rt1_feat;
      }
      if (g.ext_rtp) {
         g.rtp_feat.pNext = fchain;
         fchain = &g.rtp_feat;
      }
      if (g.ext_plib_handles) {
         g.plib_handles_feat.pNext = fchain;
         fchain = &g.plib_handles_feat;
      }
      if (g.ext_rq) {
         g.rq_feat.pNext = fchain;
         fchain = &g.rq_feat;
      }
      if (g.ext_omm_dev) {
         g.omm_feat.pNext = fchain;
         fchain = &g.omm_feat;
      }
      if (g.ext_ser_dev) {
         g.ser_feat.pNext = fchain;
         fchain = &g.ser_feat;
      }
      g.as_feat.pNext = fchain;
      VkPhysicalDeviceFeatures2 f2;
      memset(&f2, 0, sizeof(f2));
      f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      f2.pNext = &g.as_feat;
      vkGetPhysicalDeviceFeatures2(g.pd, &f2);
      g.core_feat = f2.features;
   }
   g.rtp_props.pNext = &g.id_props;
   g.ser_props.pNext = NULL;
   g.omm_props.pNext = NULL;
   if (g.ext_ser_dev)
      g.ser_props.pNext = &g.rtp_props;
   if (g.ext_omm_dev) {
      if (g.ext_ser_dev)
         g.omm_props.pNext = &g.ser_props;
      else
         g.omm_props.pNext = &g.rtp_props;
   }
   if (g.ext_omm_dev)
      g.as_props.pNext = &g.omm_props;
   else if (g.ext_ser_dev)
      g.as_props.pNext = &g.ser_props;
   else
      g.as_props.pNext = &g.rtp_props;
   {
      VkPhysicalDeviceProperties2 p2;
      memset(&p2, 0, sizeof(p2));
      p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
      p2.pNext = &g.as_props;
      vkGetPhysicalDeviceProperties2(g.pd, &p2);
   }
   printf("VKRAY capabilities extensions acceleration_structure=%s ray_query=%s deferred_host_operations=%s "
          "ray_tracing_maintenance1=%s robustness2=%s ray_tracing_pipeline=%s opacity_micromap=%s "
          "ray_tracing_invocation_reorder=%s\n",
          g.ext_as ? "present" : "missing", g.ext_rq ? "present" : "missing", g.ext_dho ? "present" : "missing",
          g.ext_maint1 ? "present" : "missing", g.ext_rob2 ? "present" : "missing",
          g.ext_rtp ? "present" : "missing", g.ext_omm ? "present" : "missing", g.ext_ser ? "present" : "missing");
   printf("VKRAY capabilities tier12 opacity_micromap=%u max2StateLevel=%u max4StateLevel=%u "
          "invocationReorder=%u reorderMode=%u\n",
          (unsigned)g.omm_feat.micromap, g.omm_props.maxOpacity2StateSubdivisionLevel,
          g.omm_props.maxOpacity4StateSubdivisionLevel, (unsigned)g.ser_feat.rayTracingInvocationReorder,
          (unsigned)g.ser_props.rayTracingInvocationReorderReorderingHint);
   printf("VKRAY capabilities ray_query_extras shaderInt64=%u nullDescriptor=%u\n",
          (unsigned)g.core_feat.shaderInt64, g.ext_rob2 ? (unsigned)g.rob2_feat.nullDescriptor : 0u);
   if (g.v12_feat.bufferDeviceAddress != VK_TRUE) {
      printf("ERROR: VkPhysicalDeviceVulkan12Features.bufferDeviceAddress=%u is required to build acceleration "
             "structures\n",
             (unsigned)g.v12_feat.bufferDeviceAddress);
      if (g.perf)
         vkray_perf_skip_all("reason=no_buffer_device_address");
      else
         for (uint32_t i = 0; i < VKRAY_TESTS; i++)
            skip_line(vkray_test_names[i], "reason=no_buffer_device_address");
      cleanup();
      return finish(EXIT_PASS);
   }

   /* ---- 队列族：优先 GRAPHICS，其次 COMPUTE；两条都没有时无法构建 ---- */
   uint32_t qfam = UINT32_MAX;
   {
      uint32_t nq = 0;
      VkQueueFamilyProperties qf[16];
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
      if (nq > 16u)
         nq = 16u;
      vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
      uint32_t graphics = UINT32_MAX, compute = UINT32_MAX;
      for (uint32_t i = 0; i < nq; i++) {
         if (graphics == UINT32_MAX && (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && qf[i].queueCount > 0)
            graphics = i;
         if (compute == UINT32_MAX && (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0 && qf[i].queueCount > 0)
            compute = i;
      }
      qfam = graphics != UINT32_MAX ? graphics : compute;
      if (qfam == UINT32_MAX) {
         printf("ERROR: no queue family with GRAPHICS or COMPUTE\n");
         if (g.perf)
            vkray_perf_skip_all("reason=no_queue_family");
         else
            for (uint32_t i = 0; i < VKRAY_TESTS; i++)
               skip_line(vkray_test_names[i], "reason=no_queue_family");
         cleanup();
         return finish(EXIT_PASS);
      }

      /* ---- 设备：bufferDeviceAddress 是构建的前提；两个扩展的特性按设备报的取值打开 ---- */
      g_step = "vkCreateDevice";
      const float prio = 1.0f;
      VkDeviceQueueCreateInfo qci;
      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = qfam;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      VkPhysicalDeviceVulkan12Features w12;
      VkPhysicalDeviceAccelerationStructureFeaturesKHR was;
      VkPhysicalDeviceRayQueryFeaturesKHR wrq;
      VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR wrt1;
      VkPhysicalDeviceRobustness2FeaturesEXT wrob;
      VkPhysicalDeviceRayTracingPipelineFeaturesKHR wrtp;
      VkPhysicalDevicePipelineLibraryGroupHandlesFeaturesEXT wplib;
      VkPhysicalDeviceOpacityMicromapFeaturesEXT womm;
      VkPhysicalDeviceRayTracingInvocationReorderFeaturesEXT wser;
      memset(&w12, 0, sizeof(w12));
      memset(&was, 0, sizeof(was));
      memset(&wrq, 0, sizeof(wrq));
      memset(&wrt1, 0, sizeof(wrt1));
      memset(&wrob, 0, sizeof(wrob));
      memset(&wrtp, 0, sizeof(wrtp));
      memset(&wplib, 0, sizeof(wplib));
      memset(&womm, 0, sizeof(womm));
      memset(&wser, 0, sizeof(wser));
      w12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
      w12.bufferDeviceAddress = VK_TRUE;
      was.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
      was.accelerationStructure = VK_TRUE;
      wrq.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
      wrq.rayQuery = g.rq_feat.rayQuery;
      wrt1.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_MAINTENANCE_1_FEATURES_KHR;
      wrt1.rayTracingMaintenance1 = g.rt1_feat.rayTracingMaintenance1;
      wrt1.rayTracingPipelineTraceRaysIndirect2 = g.rt1_feat.rayTracingPipelineTraceRaysIndirect2;
      wrob.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
      wrob.nullDescriptor = g.ext_rob2 ? g.rob2_feat.nullDescriptor : VK_FALSE;
      wrtp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;
      wrtp.rayTracingPipeline = g.rtp_feat.rayTracingPipeline;
      wrtp.rayTracingPipelineTraceRaysIndirect = g.rtp_feat.rayTracingPipelineTraceRaysIndirect;
      wrtp.rayTraversalPrimitiveCulling = g.rtp_feat.rayTraversalPrimitiveCulling;
      wplib.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_LIBRARY_GROUP_HANDLES_FEATURES_EXT;
      wplib.pipelineLibraryGroupHandles = g.ext_plib_handles ? g.plib_handles_feat.pipelineLibraryGroupHandles
                                                            : VK_FALSE;
      womm.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT;
      womm.micromap = g.ext_omm_dev ? g.omm_feat.micromap : VK_FALSE;
      wser.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_EXT;
      wser.rayTracingInvocationReorder = g.ext_ser_dev ? g.ser_feat.rayTracingInvocationReorder : VK_FALSE;
      void *chain = &w12;
      if (g.ext_rob2) {
         wrob.pNext = chain;
         chain = &wrob;
      }
      if (g.ext_maint1) {
         wrt1.pNext = chain;
         chain = &wrt1;
      }
      if (g.ext_rtp_dev) {
         wrtp.pNext = chain;
         chain = &wrtp;
      }
      if (g.ext_rtp_dev && g.ext_plib_handles) {
         wplib.pNext = chain;
         chain = &wplib;
      }
      if (g.ext_rq) {
         wrq.pNext = chain;
         chain = &wrq;
      }
      if (g.ext_ser_dev) {
         wser.pNext = chain;
         chain = &wser;
      }
      if (g.ext_omm_dev) {
         womm.pNext = chain;
         chain = &womm;
      }
      was.pNext = chain;
      chain = &was;
      VkPhysicalDeviceFeatures2 wf2;
      memset(&wf2, 0, sizeof(wf2));
      wf2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
      wf2.pNext = chain;
      /* 允许的全部打开；shaderInt64 是 rq_addr.comp 从推常量取地址的前提 */
      wf2.features.shaderInt64 = g.core_feat.shaderInt64;
      const char *exts[12];
      uint32_t next = 0;
      exts[next++] = VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME;
      if (g.ext_dho)
         exts[next++] = VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME;
      if (g.ext_rq)
         exts[next++] = VK_KHR_RAY_QUERY_EXTENSION_NAME;
      if (g.ext_maint1)
         exts[next++] = VK_KHR_RAY_TRACING_MAINTENANCE_1_EXTENSION_NAME;
      if (g.ext_rob2)
         exts[next++] = VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;
      if (g.ext_rtp_dev)
         exts[next++] = VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME;
      /* 管线库与库句柄两项只在光追管线扩展启用时使用（rtp_library 一项） */
      if (g.ext_rtp_dev && g.ext_plib)
         exts[next++] = VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME;
      if (g.ext_rtp_dev && g.ext_plib_handles)
         exts[next++] = g.plib_handles_ext;
      if (g.ext_omm_dev)
         exts[next++] = VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME;
      if (g.ext_ser_dev)
         exts[next++] = VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME;
      VkDeviceCreateInfo dci;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.pNext = &wf2;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      dci.enabledExtensionCount = next;
      dci.ppEnabledExtensionNames = exts;
      VK_TRY(vkCreateDevice(g.pd, &dci, NULL, &g.dev));
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                            \
   if (name == NULL)                                                                                               \
      fail_other(EXIT_VK_ERROR, "missing device entry point " #name);
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   vkCreateAccelerationStructureKHR =
      (PFN_vkCreateAccelerationStructureKHR)vkGetDeviceProcAddr(g.dev, "vkCreateAccelerationStructureKHR");
   vkDestroyAccelerationStructureKHR =
      (PFN_vkDestroyAccelerationStructureKHR)vkGetDeviceProcAddr(g.dev, "vkDestroyAccelerationStructureKHR");
   vkGetAccelerationStructureBuildSizesKHR =
      (PFN_vkGetAccelerationStructureBuildSizesKHR)vkGetDeviceProcAddr(g.dev,
                                                                        "vkGetAccelerationStructureBuildSizesKHR");
   vkGetAccelerationStructureDeviceAddressKHR = (PFN_vkGetAccelerationStructureDeviceAddressKHR)vkGetDeviceProcAddr(
      g.dev, "vkGetAccelerationStructureDeviceAddressKHR");
   vkCmdBuildAccelerationStructuresKHR = (PFN_vkCmdBuildAccelerationStructuresKHR)vkGetDeviceProcAddr(
      g.dev, "vkCmdBuildAccelerationStructuresKHR");
   vkCmdCopyAccelerationStructureKHR =
      (PFN_vkCmdCopyAccelerationStructureKHR)vkGetDeviceProcAddr(g.dev, "vkCmdCopyAccelerationStructureKHR");
   vkCmdCopyAccelerationStructureToMemoryKHR = (PFN_vkCmdCopyAccelerationStructureToMemoryKHR)vkGetDeviceProcAddr(
      g.dev, "vkCmdCopyAccelerationStructureToMemoryKHR");
   vkCmdCopyMemoryToAccelerationStructureKHR = (PFN_vkCmdCopyMemoryToAccelerationStructureKHR)vkGetDeviceProcAddr(
      g.dev, "vkCmdCopyMemoryToAccelerationStructureKHR");
   vkCmdWriteAccelerationStructuresPropertiesKHR = (PFN_vkCmdWriteAccelerationStructuresPropertiesKHR)
      vkGetDeviceProcAddr(g.dev, "vkCmdWriteAccelerationStructuresPropertiesKHR");
   /* VK_EXT_opacity_micromap 的入口：扩展没有启用时全空，-omm 组 SKIP。任何一个取不到时关掉
    * g.ext_omm_dev，让这一组整组按原因跳过而不是在调用空指针时崩 */
   if (g.ext_omm_dev) {
      vkCreateMicromapEXT = (PFN_vkCreateMicromapEXT)vkGetDeviceProcAddr(g.dev, "vkCreateMicromapEXT");
      vkDestroyMicromapEXT = (PFN_vkDestroyMicromapEXT)vkGetDeviceProcAddr(g.dev, "vkDestroyMicromapEXT");
      vkGetMicromapBuildSizesEXT =
         (PFN_vkGetMicromapBuildSizesEXT)vkGetDeviceProcAddr(g.dev, "vkGetMicromapBuildSizesEXT");
      vkCmdBuildMicromapsEXT =
         (PFN_vkCmdBuildMicromapsEXT)vkGetDeviceProcAddr(g.dev, "vkCmdBuildMicromapsEXT");
      vkCmdCopyMicromapEXT = (PFN_vkCmdCopyMicromapEXT)vkGetDeviceProcAddr(g.dev, "vkCmdCopyMicromapEXT");
      vkCmdCopyMicromapToMemoryEXT =
         (PFN_vkCmdCopyMicromapToMemoryEXT)vkGetDeviceProcAddr(g.dev, "vkCmdCopyMicromapToMemoryEXT");
      vkCmdCopyMemoryToMicromapEXT =
         (PFN_vkCmdCopyMemoryToMicromapEXT)vkGetDeviceProcAddr(g.dev, "vkCmdCopyMemoryToMicromapEXT");
      if (vkCreateMicromapEXT == NULL || vkDestroyMicromapEXT == NULL || vkGetMicromapBuildSizesEXT == NULL ||
          vkCmdBuildMicromapsEXT == NULL || vkCmdCopyMicromapEXT == NULL ||
          vkCmdCopyMicromapToMemoryEXT == NULL || vkCmdCopyMemoryToMicromapEXT == NULL) {
         printf("VKRAY omm entry points missing: VK_EXT_opacity_micromap is enabled but an entry point is NULL; "
                "the omm group is skipped\n");
         g.ext_omm_dev = 0;
      }
   }
   /* 光追管线的入口：设备没有启用扩展时留空，光追管线组据此 SKIP。两种间接派发与栈大小的三个入口
    * 由组内各项按需检查（缺了只 SKIP 对应的一项） */
   if (g.ext_rtp_dev) {
      vkCreateRayTracingPipelinesKHR =
         (PFN_vkCreateRayTracingPipelinesKHR)vkGetDeviceProcAddr(g.dev, "vkCreateRayTracingPipelinesKHR");
      vkGetRayTracingShaderGroupHandlesKHR = (PFN_vkGetRayTracingShaderGroupHandlesKHR)vkGetDeviceProcAddr(
         g.dev, "vkGetRayTracingShaderGroupHandlesKHR");
      vkCmdTraceRaysKHR = (PFN_vkCmdTraceRaysKHR)vkGetDeviceProcAddr(g.dev, "vkCmdTraceRaysKHR");
      vkCmdTraceRaysIndirectKHR =
         (PFN_vkCmdTraceRaysIndirectKHR)vkGetDeviceProcAddr(g.dev, "vkCmdTraceRaysIndirectKHR");
      vkCmdTraceRaysIndirect2KHR =
         (PFN_vkCmdTraceRaysIndirect2KHR)vkGetDeviceProcAddr(g.dev, "vkCmdTraceRaysIndirect2KHR");
      vkGetRayTracingShaderGroupStackSizeKHR = (PFN_vkGetRayTracingShaderGroupStackSizeKHR)vkGetDeviceProcAddr(
         g.dev, "vkGetRayTracingShaderGroupStackSizeKHR");
      vkCmdSetRayTracingPipelineStackSizeKHR = (PFN_vkCmdSetRayTracingPipelineStackSizeKHR)vkGetDeviceProcAddr(
         g.dev, "vkCmdSetRayTracingPipelineStackSizeKHR");
      printf("VKRAY rtp entry points vkCreateRayTracingPipelinesKHR=%s vkGetRayTracingShaderGroupHandlesKHR=%s "
             "vkCmdTraceRaysKHR=%s vkCmdTraceRaysIndirectKHR=%s vkCmdTraceRaysIndirect2KHR=%s\n",
             vkCreateRayTracingPipelinesKHR != NULL ? "present" : "missing",
             vkGetRayTracingShaderGroupHandlesKHR != NULL ? "present" : "missing",
             vkCmdTraceRaysKHR != NULL ? "present" : "missing",
             vkCmdTraceRaysIndirectKHR != NULL ? "present" : "missing",
             vkCmdTraceRaysIndirect2KHR != NULL ? "present" : "missing");
      printf("VKRAY rtp entry points vkGetRayTracingShaderGroupStackSizeKHR=%s "
             "vkCmdSetRayTracingPipelineStackSizeKHR=%s\n",
             vkGetRayTracingShaderGroupStackSizeKHR != NULL ? "present" : "missing",
             vkCmdSetRayTracingPipelineStackSizeKHR != NULL ? "present" : "missing");
   }
   if (vkCreateAccelerationStructureKHR == NULL || vkDestroyAccelerationStructureKHR == NULL ||
       vkGetAccelerationStructureBuildSizesKHR == NULL || vkGetAccelerationStructureDeviceAddressKHR == NULL ||
       vkCmdBuildAccelerationStructuresKHR == NULL || vkCmdCopyAccelerationStructureKHR == NULL ||
       vkCmdCopyAccelerationStructureToMemoryKHR == NULL ||
       vkCmdCopyMemoryToAccelerationStructureKHR == NULL ||
       vkCmdWriteAccelerationStructuresPropertiesKHR == NULL)
      fail_other(EXIT_VK_ERROR, "VK_KHR_acceleration_structure entry points are incomplete");

   g_step = "create command pool and fence";
   VkCommandPoolCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   pci.queueFamilyIndex = qfam;
   VK_TRY(vkCreateCommandPool(g.dev, &pci, NULL, &g.cpool));
   VkCommandBufferAllocateInfo cbi;
   memset(&cbi, 0, sizeof(cbi));
   cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cbi.commandPool = g.cpool;
   cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cbi.commandBufferCount = 1;
   VK_TRY(vkAllocateCommandBuffers(g.dev, &cbi, &g.cmd));
   VkFenceCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g.fence));
   vkGetDeviceQueue(g.dev, qfam, 0, &g.queue);
   if (g.queue == VK_NULL_HANDLE)
      fail_other(EXIT_VK_ERROR, "vkGetDeviceQueue returned NULL");

   /* -perf：只运行性能用例。性能场景自带输入与结构，不建下面那套场景，也不运行六十一项子测试 */
   if (g.perf) {
      g_step = "perf";
      vkray_perf_run(qfam);
      g_step = "destroy all objects";
      cleanup();
      return finish(g.fail == 0 ? EXIT_PASS : EXIT_MISMATCH);
   }

   g_step = "create scene inputs";
   scene_create();

   /* ---- 子测试：caps 与 sizes 不依赖建好的结构；后五项依赖 build 的产物。
    * caps 判的是 PanVK 的扩展回答（两个特性与三个上限），它不通过时其余项正常运行：
    * 设备报了 VK_KHR_acceleration_structure 就能建结构，能力的差异由 caps 一行写出 ---- */
   if (selected("caps"))
      run_caps();
   else
      skip_not_selected("caps");
   if (selected("sizes"))
      run_sizes();
   else
      skip_not_selected("sizes");
   /* build 之后的各项都要用建好的结构：选中其中任何一项时 build 正常运行；光追管线组不依赖 build，
    * 它的 -only 位不参与这个判断 */
   const int need_build = g.only_mask == 0 || (g.only_mask & VKRAY_ONLY_BUILD_BITS) != 0;
   int built = need_build ? run_build() : 0;
   if (!need_build) {
      for (uint32_t i = 2; i < VKRAY_TESTS_AS_END; i++)
         skip_not_selected(vkray_test_names[i]);
   } else if (!built) {
      for (uint32_t i = 3; i < VKRAY_TESTS_AS_END; i++)
         skip_line(vkray_test_names[i], "reason=build_failed");
   } else {
      /* 光线查询组的期望值按建好的场景算，update 会把底层结构 0 的三角形沿 z 平移，所以这一组
       * 排在任何改动场景的子测试之前 */
      if (selected("rq")) {
         run_rq();
      } else {
         for (uint32_t i = VKRAY_TESTS_FIRST_RQ; i < VKRAY_TESTS_FIRST_RQ + VKRAY_TESTS_RQ; i++)
            skip_not_selected(vkray_test_names[i]);
      }
      if (selected("compact"))
         run_compact();
      else
         skip_not_selected("compact");
      if (selected("serialize"))
         run_serialize();
      else
         skip_not_selected("serialize");
      if (selected("update"))
         run_update();
      else
         skip_not_selected("update");
      if (selected("queries"))
         run_queries();
      else
         skip_not_selected("queries");
   }

   /* 光追管线组：不依赖 build，单独按 -only 的 rtp 一项运行 */
   if (selected("rtp"))
      run_rtp();
   else
      for (uint32_t i = VKRAY_TESTS_FIRST_RTP; i < VKRAY_TESTS_FIRST_RTP + VKRAY_TESTS_RTP; i++)
         skip_not_selected(vkray_test_names[i]);

   /* 层级 1.2 的两组：-omm 与 -ser 各自按扩展报告运行（也不依赖 build） */
   if (selected("omm"))
      run_omm();
   else
      for (uint32_t i = VKRAY_TESTS_OMM_FIRST; i < VKRAY_TESTS_OMM_FIRST + VKRAY_OMM_TESTS; i++)
         skip_not_selected(vkray_test_names[i]);
   if (selected("ser"))
      run_ser();
   else
      for (uint32_t i = VKRAY_TESTS_SER_FIRST; i < VKRAY_TESTS_SER_FIRST + VKRAY_SER_TESTS; i++)
         skip_not_selected(vkray_test_names[i]);

   g_step = "destroy all objects";
   cleanup();
   return finish(g.fail == 0 ? EXIT_PASS : EXIT_MISMATCH);
}
