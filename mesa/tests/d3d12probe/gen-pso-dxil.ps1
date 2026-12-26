# 把 HLSL 编成 DXBC 容器，写入同目录的头文件。手工运行，不进入构建。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 文档：D12-TEST
#
# dxc 与 fxc 的 -Fo 都写出容器全文。CreateComputePipelineState 与
# CreateGraphicsPipelineState 接收的就是这一段，因此这里不取出里面的程序
# 部分，也不按程序头截断。入口都是 main。
#
# 二十八套名单，各写一个头文件，互不影响（重新生成一套不改另一套的字节）：
#   -Set pso      语料的十二份计算着色器，次序固定，写 d3d12probe_pso_dxil.h；
#                 -HlslDir 给驱动单测的语料目录。缺省是这一套。
#   -Set compute  只给 -compute 组用的着色器，写 d3d12probe_compute_dxil.h；
#                 -HlslDir 给本目录下的 hlsl 目录。
#   -Set gfx      只给 -gfx 组用的图形阶段着色器（顶点、像素、几何各按自己的档编），
#                 写 d3d12probe_gfx_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set fl       功能等级探针的着色器：UINT 输出与 UAV 写入两份像素着色器（查询与建管线
#                 状态用），盖满视口的顶点、斜边三角形的顶点、写覆盖位数的像素、输出白色的
#                 像素、按采样读 4 倍采样纹理的计算着色器与把光栅化采样数和采样位置写进
#                 可读写纹理的像素（绘制子测试用），写
#                 d3d12probe_fl_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set gsh      只给 -gsh 组用的着色器：六份计算着色器（读写纹理、采样、静态采样器、
#                 最小 LOD、空描述符、纹理 UAV）与十五份图形阶段着色器（资源、像素系统值、
#                 UAV、拒绝项、像素段经静态采样器采样），写 d3d12probe_gsh_dxil.h；
#                 -HlslDir 给本目录下的 hlsl 目录。名单与阶段档可由后续小单追加，
#                 重新生成一套不改另一套。
#   -Set dxbc     只给 -gsh 的 DXBC 子测试用的 SM 5.0/5.1 着色器，用 fxc 按
#                 vs_5_0、ps_5_0、vs_5_1、ps_5_1、cs_5_0、cs_5_1 六档各编一份，
#                 写 d3d12probe_dxbc.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set draw     只给 -draw 组用的着色器：逐实例偏移的顶点着色器，读两个系统值的
#                 顶点与像素着色器，写 d3d12probe_draw_dxil.h；-HlslDir 给本目录下的
#                 hlsl 目录。
#   -Set sm6      只给 -sm6 组用的着色器：各项按自己的着色器模型档编（6.0、6.2、6.4、6.5、
#                 6.6、6.7、6.8、6.9；重心坐标与按顶点读属性的八个图形着色器按 6.1
#                 编，64 位原始 gather 按 6.7，带采样器偏置的比较采样按 6.8），6.2 的三份加
#                 -enable-16bit-types，其中
#                 sm6_denorm_ftz 与 sm6_denorm_preserve 另加 -denorm ftz 与 -denorm
#                 preserve；6.9 的两份（sm69_isspecial_f16、sm69_long_vector8）只由
#                 -Dxc69 指定的 Vulkan SDK 的 dxc 编（Windows SDK 的 dxc 不认识
#                 cs_6_9），并加 -enable-16bit-types，写 d3d12probe_sm6_dxil.h；
#                 -HlslDir 给本目录下的 hlsl 目录。缺 -Dxc69 时不编这两份，保留头文件
#                 里已有的同名条目。
#   -Set qry      只给 -qry 组用的着色器：工作组 64×1×1 的计算着色器，写
#                 d3d12probe_qry_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set gts      只给 -gts 组用的着色器：几何类的七份（两个几何着色器按 gs_6_0 编，
#                 三个顶点与两个像素按 vs_6_0、ps_6_0 编，其中 gts_vpidx_vs 写视口号、
#                 gts_vpidx_ps 读视口号）与细分十四项用的五十份（七个顶点、二十三个
#                 外壳、十三个域、六个像素与一个直通几何，各按自己的阶段档编；其中
#                 gts_tess_fxc_vs/hs/ds/ps 四份按 vs_5_0、hs_5_0、ds_5_0、ps_5_0 由
#                 fxc 编——这一项的四个阶段都编成 DXBC，运行时拒绝 DXBC 与 DXIL
#                 混在同一份管线状态里——其余按 dxc 编），写 d3d12probe_gts_dxil.h；
#                 -HlslDir 给本目录下的 hlsl 目录。这一套同时要 -Dxc 与 -Fxc。
#                 其后三份是流输出三项用的（gts_so_vs、gts_so_gs 与 gts_so_ds_ds）；
#                 再其后三份是带邻接拓扑一项用的（gts_adj_vs 按 vs_6_0，gts_adj_line_gs
#                 与 gts_adj_tri_gs 按 gs_6_0）；最后两份 gts_patch_gs 与 gts_patch_tri_gs 按
#                 gs_6_0 编（以未细分的补丁为输入的几何，与它逻辑相同、以三角形为输入的
#                 对照）。
#                 gts_clip 的像素着色器复用 -gfx 一套的 gfx_color_ps。
#   -Set ebar     只给 -ebar 组用的着色器：四个计算着色器按 cs_6_0 编（写 UAV、加 1、
#                 读 SRV 写 UAV、取纹理写 UAV），一个覆盖整张渲染目标的顶点着色器按
#                 vs_6_0 编，两个像素着色器按 ps_6_0 编（按像素坐标输出、输出常量颜色），
#                 写 d3d12probe_ebar_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set hang     只给 -hang 组用的两个计算着色器按 cs_6_0 编：死循环的 hang_cs 与恢复
#                 一步写 1024 个元素的 hang_fill_cs，写 d3d12probe_hang_dxil.h；-HlslDir
#                 给本目录下的 hlsl 目录。
#   -Set vres     只给 -vres 组用的计算着色器 vres_planes_cs 按 cs_6_0 编（读亮度与色度两个
#                 平面 SRV、写 UAV 缓冲），写 d3d12probe_vres_dxil.h；-HlslDir 给本目录下的
#                 hlsl 目录。
#   -Set indir    只给 -indir 组用的着色器：一个按四个根常量把一个 DRAW 参数写进 UAV 的
#                 计算着色器、读两个系统值的一对顶点与像素着色器，写 d3d12probe_indir_dxil.h；
#                 -HlslDir 给本目录下的 hlsl 目录。
#   -Set pred     只给 -pred 组用的计算着色器：pred_value_cs 把两个根常量写成一个 64 位
#                 谓词值、pred_so_cs 比较流输出统计的两项写 64 位布尔，写
#                 d3d12probe_pred_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set input    只给 -input 组用的图形阶段着色器：input_ids、input_step 的两对顶点与
#                 像素着色器按 vs_6_0 与 ps_6_0、两个透传的几何着色器按 gs_6_0 编，
#                 input_formats 的三对顶点与像素着色器（float4、uint4、int4 三类各一对）
#                 与 input_offsets、input_missing、input_unused、input_unbound、input_oob
#                 的顶点与像素着色器各按 vs_6_0 与 ps_6_0 编，写
#                 d3d12probe_input_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set inputdxbc  只给 -input 组的 input_ids_dxbc 用：与 -Set input 的 input_ids_vs、
#                 input_ids_ps 同一份 HLSL 由 fxc 按 vs_5_0 与 ps_5_0 各编一份，写
#                 d3d12probe_input_dxbc.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set x12      只给 -x12 组用的图形阶段着色器：一个没有顶点缓冲、按 SV_VertexID 覆盖
#                 整张渲染目标的顶点着色器（vs_6_0）、一个读渲染目标自身的像素着色器
#                 （ps_6_0），以及视图实例化四项用的三个（按 vs_6_1 与 ps_6_1 编：按
#                 SV_ViewID 放在左半或右半的、覆盖整张的、按 SV_ViewID 取色的）、输出
#                 SV_ViewID 的一个像素着色器，以及逐视图展开两项用的四个（按 gs_6_1、
#                 vs_6_1、hs_6_1、ds_6_1 编：几何、控制点顶点、外壳与域），写
#                 d3d12probe_x12_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set istat    只给 -istat 组用的着色器：五个顶点、一个像素、一个几何与两个计算
#                 着色器（几何按 gs_6_0 编），写 d3d12probe_istat_dxil.h；-HlslDir 给
#                 本目录下的 hlsl 目录。
#   -Set tile     只给 -tile -tier2 用的计算着色器（反馈与读回、最小 LOD 钳制、最小/最大
#                 归约过滤三份，按 cs_6_0 编），写 d3d12probe_tile_dxil.h；-HlslDir 给
#                 本目录下的 hlsl 目录。
#   -Set dbt      只给 -dbt 组用的三份图形着色器（一个顶点、两个像素，按 vs_6_0 与
#                 ps_6_0 编），写 d3d12probe_dbt_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set sfb      只给 -sfb 组用的三份着色器：按级写入的计算着色器按 cs_6_5 编，写
#                 反馈的像素着色器按 ps_6_5 编（采样器反馈的四种写入只在着色器模型
#                 6.5 及以上的档可用，dxc 在 cs_6_0 与 ps_6_0 下拒绝），全屏四边形
#                 的顶点着色器按 vs_6_0 编；写 d3d12probe_sfb_dxil.h；-HlslDir 给本
#                 目录下的 hlsl 目录。
#   -Set rpl      只给 -rplayers 组用的三份图形着色器：不写层号与写层号的两个顶点着色器
#                 按 vs_6_0 编，按层号属性原子计数的像素着色器按 ps_6_0 编，写
#                 d3d12probe_rpl_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set rq       只给 -rq 组用的光线查询着色器：计算着色器按 cs_6_5 编两份（同一份源码
#                 另加 -DRQ_ROOT_SRV，加速结构分别从描述符表与根 SRV 取），像素着色器按
#                 ps_6_5 编，发点光线的顶点着色器按 vs_6_5 编，盖满目标的四边形顶点按
#                 vs_6_0 编，写 d3d12probe_rq_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set mesh     只给 -mesh 组用的着色器：网格着色器按 ms_6_5、放大着色器按 as_6_5、
#                 像素着色器按 ps_6_5 编（网格与放大两段只在着色器模型 6.5 及以上的档
#                 可用），写 d3d12probe_mesh_dxil.h；-HlslDir 给本目录下的 hlsl 目录。
#   -Set rtp      只给 -rtp 组用的光线追踪库：rtp_lib.hlsl 按 lib_6_3 编成一个 DXIL 库，
#                 库里的十一个着色器都是导出，写 d3d12probe_rtp_dxil.h；-HlslDir 给本目录
#                 下的 hlsl 目录。库档不带 -E：lib_* 编的是整份库，入口是每个导出函数。
#   -Set rtp11    同一份 rtp_lib.hlsl 按 lib_6_5 加 -DRTP_TIER11=1 编成的库：库里的四个最近
#                 命中写 GeometryIndex()（着色器模型 6.5 的操作码），光线生成与 HG0 的第二条
#                 光线按根常量给的几何号乘数发光线，写 d3d12probe_rtp11_dxil.h；-HlslDir
#                 给本目录下的 hlsl 目录。库档不带 -E。
#   -Set omm      只给 -omm 组用的光线追踪库：omm_lib.hlsl 按 lib_6_3 编成一个 DXIL 库，
#                 库里的光线生成、未命中、任意命中与最近命中都是导出，写
#                 d3d12probe_omm_dxil.h；-HlslDir 给本目录下的 hlsl 目录。库档不带 -E。
#   -Set gva      只给 -gva 组用的计算着色器：gva_root_copy 按 cs_6_0 编，根 SRV t0 读、
#                 根 UAV u0 写（高地址上的根描述符），写 d3d12probe_gva_dxil.h；-HlslDir
#                 给本目录下的 hlsl 目录。
#
# -Set dxbc 与 -Set inputdxbc 全套用 fxc 编 SM 5.0/5.1，-Set gts 只有四份用 fxc（名单与
# 档在 $FxcNames 给出），其余各套全用 dxc，两种都写容器全文。
# 用法：
#   pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc <dxc.exe> [-Dxc69 <dxc.exe>] -HlslDir <HLSL 目录> [-Set <pso|compute|gfx|gsh|dxbc|draw|sm6|qry|gts|ebar|hang|vres|indir|pred|input|inputdxbc|x12|istat|tile|fl|dbt|sfb|rpl|rq|mesh|rtp|rtp11|omm|gva>]
#   pwsh -NoProfile -File gen-pso-dxil.ps1 -Fxc <fxc.exe> -HlslDir <HLSL 目录> -Set dxbc
#   pwsh -NoProfile -File gen-pso-dxil.ps1 -Fxc <fxc.exe> -HlslDir <HLSL 目录> -Set inputdxbc
#   pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc <dxc.exe> -Fxc <fxc.exe> -HlslDir <HLSL 目录> -Set gts
# -Dxc 可以省略：省略时按 Windows Kits 的安装路径找 dxc.exe（-Set dxbc 与 -Set inputdxbc
# 只用 fxc，不需要 -Dxc）。-Dxc69 只在 -Set sm6 的 6.9 两份用；不给时这两份按头文件里
# 已有的同名条目保留。
# 头文件写到本脚本所在目录。

[CmdletBinding()]
param(
    [string]$Dxc,
    [string]$Dxc69,
    [string]$Fxc,
    [Parameter(Mandatory = $true)]
    [string]$HlslDir,
    [ValidateSet('pso', 'compute', 'gfx', 'gsh', 'dxbc', 'draw', 'sm6', 'qry', 'gts', 'ebar', 'hang', 'vres', 'indir', 'pred', 'input', 'inputdxbc', 'x12', 'istat', 'tile', 'fl', 'dbt', 'sfb', 'rpl', 'rq', 'mesh', 'rtp', 'rtp11', 'omm', 'gva')]
    [string]$Set = 'pso'
)

$ErrorActionPreference = 'Stop'
if (Get-Variable -Name PSNativeCommandUseErrorActionPreference -Scope Global -ErrorAction SilentlyContinue) {
    $PSNativeCommandUseErrorActionPreference = $false
}

$Names = @(
    'cs_empty',
    'cs_root_uav_raw',
    'cs_root_cbv',
    'cs_root_constants',
    'cs_table_structured',
    'cs_table_raw',
    'cs_table_typed',
    'cs_table_unbounded',
    'cs_counter',
    'cs_limits',
    'cs_wave',
    'cs_int64'
)
$OutName = 'd3d12probe_pso_dxil.h'
$Guard = 'D12PROBE_PSO_DXIL_H'
$Stem = 'pso'
$Profile = 'cs_6_0'
# gfx 一套里每份着色器用自己的阶段档，名单里写名字与档，缺省档不适用
$Profiles = @{}
# 档以外另加的编译参数，按名字给（目前只有 sm6 与 rq 两套用到）
$Extra = @{}
# 名字与源码文件名不同的项，按名字给源码名（rq 一套的根 SRV 变体与描述符表变体同一份源码）
$Sources = @{}
# 用 fxc 编的名字与档（其余用 dxc）；目前 -Set gts 的两份 SM 5.0 外壳与域用到
$FxcNames = @{}
# 用 -Dxc69 编的名字与档；只有 -Set sm6 的 6.9 两份用到
$Dxc69Names = @{}
if ($Set -eq 'compute') {
    $Names = @('cs_table_struct_id')
    $OutName = 'd3d12probe_compute_dxil.h'
    $Guard = 'D12PROBE_COMPUTE_DXIL_H'
    $Stem = 'compute'
}
if ($Set -eq 'gfx') {
    $Names = @('gfx_internal_vs', 'gfx_color_ps', 'gfx_input_vs', 'gfx_interp_ps', 'gfx_rta_ps', 'gfx_geom_gs')
    $Profiles = @{
        'gfx_internal_vs' = 'vs_6_0'
        'gfx_color_ps'    = 'ps_6_0'
        'gfx_input_vs'    = 'vs_6_0'
        'gfx_interp_ps'   = 'ps_6_0'
        'gfx_rta_ps'      = 'ps_6_0'
        'gfx_geom_gs'     = 'gs_6_0'
    }
    $OutName = 'd3d12probe_gfx_dxil.h'
    $Guard = 'D12PROBE_GFX_DXIL_H'
    $Stem = 'gfx'
}
if ($Set -eq 'fl') {
    # 两份像素着色器给查询与建管线状态用（UINT 输出、无渲染目标的 UAV 写入）；
    # 五份给绘制子测试：盖满视口的顶点、两块斜边三角形的顶点、写覆盖位数的像素、
    # 输出白色的像素、按采样读 4 倍采样纹理的计算着色器；最后一份把光栅化采样数与 1 号
    # 采样的位置写进可读写纹理的像素着色器。
    $Names = @('fl_uint_ps', 'fl_uav_ps', 'fl_full_vs', 'fl_tri_vs', 'fl_cov_ps', 'fl_solid_ps',
               'fl_msaa_read_cs', 'fl_sampleinfo_ps')
    $Profiles = @{
        'fl_uint_ps'       = 'ps_6_0'
        'fl_uav_ps'        = 'ps_6_0'
        'fl_full_vs'       = 'vs_6_0'
        'fl_tri_vs'        = 'vs_6_0'
        'fl_cov_ps'        = 'ps_6_0'
        'fl_solid_ps'      = 'ps_6_0'
        'fl_msaa_read_cs'  = 'cs_6_0'
        'fl_sampleinfo_ps' = 'ps_6_0'
    }
    $OutName = 'd3d12probe_fl_dxil.h'
    $Guard = 'D12PROBE_FL_DXIL_H'
    $Stem = 'fl'
}
if ($Set -eq 'gsh') {
    $Names = @('cs_tex_load', 'cs_tex_sample', 'cs_tex_static', 'cs_tex_minlod', 'cs_null_desc', 'cs_tex_uav',
               'gsh_res_vs', 'gsh_res_ps', 'gsh_ps_depth', 'gsh_ps_depth_ge', 'gsh_ps_coverage',
               'gsh_ps_sampleindex', 'gsh_ps_stencilref', 'gsh_ps_earlydepth', 'gsh_ps_discard',
               'gsh_ps_dualsrc', 'gsh_vs_pos', 'gsh_vs_uav', 'gsh_ps_uav',
               'gsh_reject_vis_ps', 'gsh_ps_static')
    # 头六份是 cs_6_0；图形阶段按名字给档。
    $Profiles = @{
        'gsh_res_vs'          = 'vs_6_0'
        'gsh_res_ps'          = 'ps_6_0'
        'gsh_ps_depth'        = 'ps_6_0'
        'gsh_ps_depth_ge'     = 'ps_6_0'
        'gsh_ps_coverage'     = 'ps_6_0'
        'gsh_ps_sampleindex'  = 'ps_6_0'
        'gsh_ps_stencilref'   = 'ps_6_0'
        'gsh_ps_earlydepth'   = 'ps_6_0'
        'gsh_ps_discard'      = 'ps_6_0'
        'gsh_ps_dualsrc'      = 'ps_6_0'
        'gsh_vs_pos'          = 'vs_6_0'
        'gsh_vs_uav'          = 'vs_6_0'
        'gsh_ps_uav'          = 'ps_6_0'
        'gsh_reject_vis_ps'   = 'ps_6_0'
        'gsh_ps_static'       = 'ps_6_0'
    }
    $OutName = 'd3d12probe_gsh_dxil.h'
    $Guard = 'D12PROBE_GSH_DXIL_H'
    $Stem = 'gsh'
}
if ($Set -eq 'dxbc') {
    $Names = @('dxbc_vs_5_0', 'dxbc_ps_5_0', 'dxbc_vs_5_1', 'dxbc_ps_5_1',
               'dxbc_cs_5_0', 'dxbc_cs_5_1')
    # 每份着色器用自己的阶段档；-Fxc 给 fxc.exe，档写到 $Profiles。
    $Profiles = @{
        'dxbc_vs_5_0' = 'vs_5_0'
        'dxbc_ps_5_0' = 'ps_5_0'
        'dxbc_vs_5_1' = 'vs_5_1'
        'dxbc_ps_5_1' = 'ps_5_1'
        'dxbc_cs_5_0' = 'cs_5_0'
        'dxbc_cs_5_1' = 'cs_5_1'
    }
    $OutName = 'd3d12probe_dxbc.h'
    $Guard = 'D12PROBE_DXBC_H'
    $Stem = 'dxbc'
}
if ($Set -eq 'draw') {
    $Names = @('draw_inst_vs', 'draw_sysval_vs', 'draw_sysval_ps')
    $Profiles = @{
        'draw_inst_vs'   = 'vs_6_0'
        'draw_sysval_vs' = 'vs_6_0'
        'draw_sysval_ps' = 'ps_6_0'
    }
    $OutName = 'd3d12probe_draw_dxil.h'
    $Guard = 'D12PROBE_DRAW_DXIL_H'
    $Stem = 'draw'
}

if ($Set -eq 'sm6') {
    $Names = @('sm6_wave_match', 'sm6_wave_multiprefix', 'sm6_fp16', 'sm6_denorm_ftz', 'sm6_denorm_preserve',
               'sm6_dot4add', 'sm6_int64_atomic', 'sm6_wavesize16',
               'sm66_deriv_1d', 'sm66_deriv_2d', 'sm66_calc_lod', 'sm66_pack', 'sm66_helper_cs',
               'sm66_int64_heap',
               'sm67_quad_vote',
               'sm67_helper_vs', 'sm67_helper_ps', 'sm67_helper_ps_nohint',
               'sm67_cmp_level', 'sm67_raw_gather', 'sm67_prog_offset', 'sm67_int_sample',
               'sm67_msaa_uav_write', 'sm67_msaa_uav_read',
               'sm68_cmp', 'sm68_start_vertex_vs', 'sm68_start_vertex_ps',
               'sm61_bary_vs', 'sm61_bary_ps', 'sm61_bary_np_ps',
               'sm61_attr_vs', 'sm61_attr_ps', 'sm61_attr_diff_ps',
               'sm61_strip_vs', 'sm61_strip_ps',
               'sm68_cmp_sampler_bias', 'sm67_raw_gather64',
               'bt3_unpopulated', 'bt3_heap_srv_uav', 'bt3_heap_sampler',
               'sm69_isspecial_f16', 'sm69_long_vector8',
               'sm66_typed_i64_tex', 'sm66_typed_i64_buf', 'sm66_typed_i64_cmpxchg',
               'sm60_wave_vs', 'sm60_wave_feed_vs', 'sm60_wave_hs', 'sm60_wave_ds', 'sm60_wave_gs',
               'sm60_wave_ps')
    # 每份着色器用自己的档；6.2 的三份另要 16 位类型，反规格化的两份按 -denorm 各编一份。
    $Profiles = @{
        'sm6_wave_match'       = 'cs_6_5'
        'sm6_wave_multiprefix' = 'cs_6_5'
        'sm6_fp16'             = 'cs_6_2'
        'sm6_denorm_ftz'       = 'cs_6_2'
        'sm6_denorm_preserve'  = 'cs_6_2'
        'sm6_dot4add'          = 'cs_6_4'
        'sm6_int64_atomic'     = 'cs_6_6'
        'sm6_wavesize16'       = 'cs_6_6'
        'sm66_deriv_1d'        = 'cs_6_6'
        'sm66_deriv_2d'        = 'cs_6_6'
        'sm66_calc_lod'        = 'cs_6_6'
        'sm66_pack'            = 'cs_6_6'
        'sm66_helper_cs'       = 'cs_6_6'
        'sm66_int64_heap'      = 'cs_6_6'
        'sm67_quad_vote'       = 'cs_6_7'
        'sm67_helper_vs'       = 'vs_6_7'
        'sm67_helper_ps'       = 'ps_6_7'
        'sm67_helper_ps_nohint' = 'ps_6_7'
        'sm67_cmp_level'       = 'cs_6_7'
        'sm67_raw_gather'      = 'cs_6_7'
        'sm67_prog_offset'     = 'cs_6_7'
        'sm67_int_sample'      = 'cs_6_7'
        'sm67_msaa_uav_write'  = 'cs_6_7'
        'sm67_msaa_uav_read'   = 'cs_6_7'
        'sm68_cmp'             = 'cs_6_8'
        'sm68_start_vertex_vs' = 'vs_6_8'
        'sm68_start_vertex_ps' = 'ps_6_8'
        # 重心坐标与按顶点读属性是 6.1 的语法，三个图形项按 6.1 编
        'sm61_bary_vs'         = 'vs_6_1'
        'sm61_bary_ps'         = 'ps_6_1'
        'sm61_bary_np_ps'      = 'ps_6_1'
        'sm61_attr_vs'         = 'vs_6_1'
        'sm61_attr_ps'         = 'ps_6_1'
        'sm61_attr_diff_ps'    = 'ps_6_1'
        'sm61_strip_vs'        = 'vs_6_1'
        'sm61_strip_ps'        = 'ps_6_1'
        'sm68_cmp_sampler_bias' = 'cs_6_8'
        'sm67_raw_gather64'    = 'cs_6_7'
        'bt3_unpopulated'      = 'cs_6_0'
        'bt3_heap_srv_uav'     = 'cs_6_6'
        'bt3_heap_sampler'     = 'cs_6_6'
        'sm69_isspecial_f16'   = 'cs_6_9'
        'sm69_long_vector8'    = 'cs_6_9'
        'sm66_typed_i64_tex'   = 'cs_6_6'
        'sm66_typed_i64_buf'   = 'cs_6_6'
        'sm66_typed_i64_cmpxchg' = 'cs_6_6'
        'sm60_wave_vs'         = 'vs_6_0'
        'sm60_wave_feed_vs'    = 'vs_6_0'
        'sm60_wave_hs'         = 'hs_6_0'
        'sm60_wave_ds'         = 'ds_6_0'
        'sm60_wave_gs'         = 'gs_6_0'
        'sm60_wave_ps'         = 'ps_6_0'
    }
    # 档以外另加的编译参数：16 位类型，以及只对 fp32 起作用的反规格化方式。
    $Extra = @{
        'sm6_fp16'             = @('-enable-16bit-types')
        'sm6_denorm_ftz'       = @('-enable-16bit-types', '-denorm', 'ftz')
        'sm6_denorm_preserve'  = @('-enable-16bit-types', '-denorm', 'preserve')
        'sm69_isspecial_f16'   = @('-enable-16bit-types')
        'sm69_long_vector8'    = @('-enable-16bit-types')
    }
    # 6.9 的两份只能由 -Dxc69 给的 Vulkan SDK 的 dxc 编：Windows SDK 的 dxc 不认识
    # cs_6_9。其余各份仍用 -Dxc。
    $Dxc69Names = @{
        'sm69_isspecial_f16' = 'cs_6_9'
        'sm69_long_vector8'  = 'cs_6_9'
    }
    $OutName = 'd3d12probe_sm6_dxil.h'
    $Guard = 'D12PROBE_SM6_DXIL_H'
    $Stem = 'sm6'
}

if ($Set -eq 'qry') {
    $Names = @('qry_stats_cs')
    $OutName = 'd3d12probe_qry_dxil.h'
    $Guard = 'D12PROBE_QRY_DXIL_H'
    $Stem = 'qry'
}

if ($Set -eq 'gts') {
    # 前七份是几何类的四项（gts_gs、gts_vp、gts_vp_vs、gts_clip）用的；其后五十份是
    # 细分的十四项用的：七个顶点（四角、16×16 条块、绕向三角形、条带三角形、剔除因子、
    # 控制点求和、fxc 编的一份）、二十三个外壳（四边形域三种因子、等值线、顺时针与逆
    # 时针三角、划分与钳制的十份等值线、剔除因子、控制点求和的五份、fxc 编的一份）、
    # 十三个域（双线性加颜色、像素中心、等值线、三角、双线性加视口号、写 UAV 的等值线、
    # 按补丁号计数、控制点求和的五份、fxc 编的一份）、六个像素（颜色直通、绿、红、补丁
    # 号、视口号、fxc 编的一份）与一个直通几何。最后四份（gts_tess_fxc_vs、
    # gts_tess_fxc_hs、gts_tess_fxc_ds、gts_tess_fxc_ps）由 fxc 按 SM 5.0 编，
    # 运行时名单在 $FxcNames；其余各份按 dxc 编。末三份是流输出的三项用的（gts_so_vs 的
    # 顶点、gts_so_gs 的几何与 gts_so_ds_ds 的域），按各自的阶段档编。再其后三份是带邻接
    # 拓扑的 gts_adj 用的（像素坐标换 NDC 的顶点、lineadj 输入与 triangleadj 输入的两个
    # 几何），像素段复用 gts_color_ps。最后两份是 gts_patch_gs 与它的对照 gts_patch_gs_tri
    # 用的（以未细分的 3 控制点补丁为输入的几何、逻辑相同而以三角形为输入的几何，顶点段
    # 都复用 gts_adj_vs）。
    $Names = @('gts_point_vs', 'gts_quad_gs', 'gts_viewport_gs', 'gts_color_ps', 'gts_clip_vs',
               'gts_vpidx_vs', 'gts_vpidx_ps',
               'gts_tess_corner_vs', 'gts_tess_tile_vs', 'gts_tess_wind_vs', 'gts_tess_strips_vs',
               'gts_tess_quad4_hs', 'gts_tess_quadp_hs', 'gts_tess_quad1_hs', 'gts_tess_line_hs',
               'gts_tess_tricw_hs', 'gts_tess_triccw_hs',
               'gts_tess_quad_ds', 'gts_tess_points_ds', 'gts_tess_line_ds', 'gts_tess_tri_ds',
               'gts_tess_vp_ds',
               'gts_tess_quad_ps', 'gts_tess_point_ps', 'gts_tess_line_ps', 'gts_tess_pid_ps',
               'gts_tess_vp_ps',
               'gts_tess_pass_gs',
               'gts_tess_sp_i3_hs', 'gts_tess_sp_i25_hs', 'gts_tess_sp_p2_hs', 'gts_tess_sp_fo35_hs',
               'gts_tess_sp_fe45_hs', 'gts_tess_sp_i100_hs', 'gts_tess_sp_fe1_hs', 'gts_tess_sp_fo64_hs',
               'gts_tess_sp_d4_hs', 'gts_tess_sp_d70_hs', 'gts_tess_sp_ds',
               'gts_tess_cull_vs', 'gts_tess_cull_hs', 'gts_tess_cull_ds',
               'gts_tess_cp_vs', 'gts_tess_cp1_hs', 'gts_tess_cp1_ds', 'gts_tess_cp3_hs',
               'gts_tess_cp3_ds', 'gts_tess_cp4_hs', 'gts_tess_cp4_ds', 'gts_tess_cp16_hs',
               'gts_tess_cp16_ds', 'gts_tess_cp32_hs', 'gts_tess_cp32_ds',
               'gts_tess_fxc_vs', 'gts_tess_fxc_hs', 'gts_tess_fxc_ds', 'gts_tess_fxc_ps',
               'gts_so_vs', 'gts_so_gs', 'gts_so_ds_ds',
               'gts_adj_vs', 'gts_adj_line_gs', 'gts_adj_tri_gs',
               'gts_patch_gs', 'gts_patch_tri_gs')
    # 各按自己的阶段档（外壳 hs_6_0、域 ds_6_0，两个几何按 gs_6_0 编，其余按各自的阶段档）
    $Profiles = @{
        'gts_point_vs'       = 'vs_6_0'
        'gts_quad_gs'        = 'gs_6_0'
        'gts_viewport_gs'    = 'gs_6_0'
        'gts_color_ps'       = 'ps_6_0'
        'gts_clip_vs'        = 'vs_6_0'
        'gts_vpidx_vs'       = 'vs_6_0'
        'gts_vpidx_ps'       = 'ps_6_0'
        'gts_tess_corner_vs' = 'vs_6_0'
        'gts_tess_tile_vs'   = 'vs_6_0'
        'gts_tess_wind_vs'   = 'vs_6_0'
        'gts_tess_strips_vs' = 'vs_6_0'
        'gts_tess_quad4_hs'  = 'hs_6_0'
        'gts_tess_quadp_hs'  = 'hs_6_0'
        'gts_tess_quad1_hs'  = 'hs_6_0'
        'gts_tess_line_hs'   = 'hs_6_0'
        'gts_tess_tricw_hs'  = 'hs_6_0'
        'gts_tess_triccw_hs' = 'hs_6_0'
        'gts_tess_quad_ds'   = 'ds_6_0'
        'gts_tess_points_ds' = 'ds_6_0'
        'gts_tess_line_ds'   = 'ds_6_0'
        'gts_tess_tri_ds'    = 'ds_6_0'
        'gts_tess_vp_ds'     = 'ds_6_0'
        'gts_tess_quad_ps'   = 'ps_6_0'
        'gts_tess_point_ps'  = 'ps_6_0'
        'gts_tess_line_ps'   = 'ps_6_0'
        'gts_tess_pid_ps'    = 'ps_6_0'
        'gts_tess_vp_ps'     = 'ps_6_0'
        'gts_tess_pass_gs'   = 'gs_6_0'
        'gts_tess_sp_i3_hs'  = 'hs_6_0'
        'gts_tess_sp_i25_hs' = 'hs_6_0'
        'gts_tess_sp_p2_hs'  = 'hs_6_0'
        'gts_tess_sp_fo35_hs' = 'hs_6_0'
        'gts_tess_sp_fe45_hs' = 'hs_6_0'
        'gts_tess_sp_i100_hs' = 'hs_6_0'
        'gts_tess_sp_fe1_hs' = 'hs_6_0'
        'gts_tess_sp_fo64_hs' = 'hs_6_0'
        'gts_tess_sp_d4_hs'  = 'hs_6_0'
        'gts_tess_sp_d70_hs' = 'hs_6_0'
        'gts_tess_sp_ds'     = 'ds_6_0'
        'gts_tess_cull_vs'   = 'vs_6_0'
        'gts_tess_cull_hs'   = 'hs_6_0'
        'gts_tess_cull_ds'   = 'ds_6_0'
        'gts_tess_cp_vs'     = 'vs_6_0'
        'gts_tess_cp1_hs'    = 'hs_6_0'
        'gts_tess_cp1_ds'    = 'ds_6_0'
        'gts_tess_cp3_hs'    = 'hs_6_0'
        'gts_tess_cp3_ds'    = 'ds_6_0'
        'gts_tess_cp4_hs'    = 'hs_6_0'
        'gts_tess_cp4_ds'    = 'ds_6_0'
        'gts_tess_cp16_hs'   = 'hs_6_0'
        'gts_tess_cp16_ds'   = 'ds_6_0'
        'gts_tess_cp32_hs'   = 'hs_6_0'
        'gts_tess_cp32_ds'   = 'ds_6_0'
        'gts_tess_fxc_vs'    = 'vs_5_0'
        'gts_tess_fxc_hs'    = 'hs_5_0'
        'gts_tess_fxc_ds'    = 'ds_5_0'
        'gts_tess_fxc_ps'    = 'ps_5_0'
        'gts_so_vs'          = 'vs_6_0'
        'gts_so_gs'          = 'gs_6_0'
        'gts_so_ds_ds'       = 'ds_6_0'
        'gts_adj_vs'         = 'vs_6_0'
        'gts_adj_line_gs'    = 'gs_6_0'
        'gts_adj_tri_gs'     = 'gs_6_0'
        'gts_patch_gs'       = 'gs_6_0'
        'gts_patch_tri_gs'   = 'gs_6_0'
    }
    # 这四份由 fxc 编（gts_tess_fxc 一项的四个阶段；运行时拒绝 DXBC 与 DXIL 在同一份
    # 管线状态里混用，WARP 实测 E_INVALIDARG），运行时要 -Fxc 给出 fxc.exe；其余各份
    # 仍用 -Dxc 的 dxc。
    $FxcNames = @{
        'gts_tess_fxc_vs' = 'vs_5_0'
        'gts_tess_fxc_hs' = 'hs_5_0'
        'gts_tess_fxc_ds' = 'ds_5_0'
        'gts_tess_fxc_ps' = 'ps_5_0'
    }
    $OutName = 'd3d12probe_gts_dxil.h'
    $Guard = 'D12PROBE_GTS_DXIL_H'
    $Stem = 'gts'
}

if ($Set -eq 'ebar') {
    $Names = @('ebar_write_uav', 'ebar_add_uav', 'ebar_read_uav_srv', 'ebar_tex_load',
               'ebar_quad_vs', 'ebar_xy_ps', 'ebar_const_ps')
    # 前四个是 cs_6_0；后面的顶点与像素着色器按各自的阶段档。
    $Profiles = @{
        'ebar_quad_vs'  = 'vs_6_0'
        'ebar_xy_ps'    = 'ps_6_0'
        'ebar_const_ps' = 'ps_6_0'
    }
    $OutName = 'd3d12probe_ebar_dxil.h'
    $Guard = 'D12PROBE_EBAR_DXIL_H'
    $Stem = 'ebar'
}

if ($Set -eq 'hang') {
    $Names = @('hang_cs', 'hang_fill_cs')
    $OutName = 'd3d12probe_hang_dxil.h'
    $Guard = 'D12PROBE_HANG_DXIL_H'
    $Stem = 'hang'
}

if ($Set -eq 'vres') {
    $Names = @('vres_planes_cs')
    $OutName = 'd3d12probe_vres_dxil.h'
    $Guard = 'D12PROBE_VRES_DXIL_H'
    $Stem = 'vres'
}

if ($Set -eq 'indir') {
    $Names = @('indir_args_cs', 'indir_sysval_vs', 'indir_sysval_ps')
    # 计算着色器按 cs_6_0 编，顶点与像素着色器按各自的阶段档
    $Profiles = @{
        'indir_sysval_vs' = 'vs_6_0'
        'indir_sysval_ps' = 'ps_6_0'
    }
    $OutName = 'd3d12probe_indir_dxil.h'
    $Guard = 'D12PROBE_INDIR_DXIL_H'
    $Stem = 'indir'
}

if ($Set -eq 'pred') {
    $Names = @('pred_value_cs', 'pred_so_cs')
    $OutName = 'd3d12probe_pred_dxil.h'
    $Guard = 'D12PROBE_PRED_DXIL_H'
    $Stem = 'pred'
}

if ($Set -eq 'input') {
    $Names = @('input_ids_vs', 'input_ids_ps', 'input_step_vs', 'input_step_ps',
               'input_gs_ids_gs', 'input_gs_step_gs',
               'input_fmt_f_vs', 'input_fmt_f_ps', 'input_fmt_u_vs', 'input_fmt_u_ps',
               'input_fmt_s_vs', 'input_fmt_s_ps',
               'input_off_vs', 'input_off_ps', 'input_unused_vs',
               'input_miss_vs', 'input_miss_ps', 'input_unbnd_vs', 'input_oob_vs')
    # 两个几何着色器按 gs_6_0 编，其余按各自的阶段档
    $Profiles = @{
        'input_ids_vs'     = 'vs_6_0'
        'input_ids_ps'     = 'ps_6_0'
        'input_step_vs'    = 'vs_6_0'
        'input_step_ps'    = 'ps_6_0'
        'input_gs_ids_gs'  = 'gs_6_0'
        'input_gs_step_gs' = 'gs_6_0'
        'input_fmt_f_vs'   = 'vs_6_0'
        'input_fmt_f_ps'   = 'ps_6_0'
        'input_fmt_u_vs'   = 'vs_6_0'
        'input_fmt_u_ps'   = 'ps_6_0'
        'input_fmt_s_vs'   = 'vs_6_0'
        'input_fmt_s_ps'   = 'ps_6_0'
        'input_off_vs'     = 'vs_6_0'
        'input_off_ps'     = 'ps_6_0'
        'input_unused_vs'  = 'vs_6_0'
        'input_miss_vs'    = 'vs_6_0'
        'input_miss_ps'    = 'ps_6_0'
        'input_unbnd_vs'   = 'vs_6_0'
        'input_oob_vs'     = 'vs_6_0'
    }
    $OutName = 'd3d12probe_input_dxil.h'
    $Guard = 'D12PROBE_INPUT_DXIL_H'
    $Stem = 'input'
}

if ($Set -eq 'inputdxbc') {
    # 与 -Set input 的 input_ids_vs、input_ids_ps 同一份 HLSL，由 fxc 按 vs_5_0 与
    # ps_5_0 各编一份；-Fxc 给 fxc.exe，档写到 $Profiles。
    $Names = @('input_ids_vs', 'input_ids_ps')
    $Profiles = @{
        'input_ids_vs' = 'vs_5_0'
        'input_ids_ps' = 'ps_5_0'
    }
    $OutName = 'd3d12probe_input_dxbc.h'
    $Guard = 'D12PROBE_INPUT_DXBC_H'
    $Stem = 'input_dxbc'
}

if ($Set -eq 'x12') {
    # 前两份是渲染通道与动态状态各项用的（没有顶点缓冲的覆盖整张的顶点着色器、
    # 读渲染目标自身的像素着色器）；后四份是视图实例化各项用的：按 SV_ViewID 放在
    # 左半或右半的顶点着色器、覆盖整张的顶点着色器、按 SV_ViewID 取色的像素着色器与
    # 输出 SV_ViewID 的像素着色器。视图实例化要求着色器模型 6.1，这四份按 6.1 编。
    # 最后四份是逐视图展开两项用的（按 6.1 编）：按 SV_ViewID 放在左半或右半的几何
    # 着色器（vinst_gs），以及 vinst_tess 的控制点顶点着色器、三角域外壳着色器与按
    # SV_ViewID 放在左半或右半的域着色器。
    $Names = @('x12_quad_vs', 'x12_read_ps', 'x12_vinst_half_vs', 'x12_vinst_full_vs',
               'x12_vinst_ps', 'x12_viewid_ps', 'x12_vinst_gs', 'x12_vinst_cp_vs',
               'x12_vinst_hs', 'x12_vinst_ds')
    $Profiles = @{
        'x12_quad_vs'        = 'vs_6_0'
        'x12_read_ps'        = 'ps_6_0'
        'x12_vinst_half_vs'  = 'vs_6_1'
        'x12_vinst_full_vs'  = 'vs_6_1'
        'x12_vinst_ps'       = 'ps_6_1'
        'x12_viewid_ps'      = 'ps_6_1'
        'x12_vinst_gs'       = 'gs_6_1'
        'x12_vinst_cp_vs'    = 'vs_6_1'
        'x12_vinst_hs'       = 'hs_6_1'
        'x12_vinst_ds'       = 'ds_6_1'
    }
    $OutName = 'd3d12probe_x12_dxil.h'
    $Guard = 'D12PROBE_X12_DXIL_H'
    $Stem = 'x12'
}

if ($Set -eq 'istat') {
    # 顶点四份（原样、根常量、根常量缓冲、递增常量）、像素一份（读根 SRV）、几何一份
    # （三角形的直通）、计算两份（写 DRAW 参数、写两个常量）。
    $Names = @('istat_plain_vs', 'istat_const_vs', 'istat_views_vs', 'istat_views_ps',
               'istat_incr_vs', 'istat_gs_gs', 'istat_args_cs', 'istat_compute_cs')
    # 几何按 gs_6_0 编，顶点与像素按各自的阶段档，两个计算着色器用缺省档 cs_6_0
    $Profiles = @{
        'istat_plain_vs' = 'vs_6_0'
        'istat_const_vs' = 'vs_6_0'
        'istat_views_vs' = 'vs_6_0'
        'istat_views_ps' = 'ps_6_0'
        'istat_incr_vs'  = 'vs_6_0'
        'istat_gs_gs'    = 'gs_6_0'
    }
    $OutName = 'd3d12probe_istat_dxil.h'
    $Guard = 'D12PROBE_ISTAT_DXIL_H'
    $Stem = 'istat'
}

if ($Set -eq 'tile') {
    $Names = @('tile_feedback_cs', 'tile_minlod_cs', 'tile_minmax_cs')
    $OutName = 'd3d12probe_tile_dxil.h'
    $Guard = 'D12PROBE_TILE_DXIL_H'
    $Stem = 'tile'
}

if ($Set -eq 'dbt') {
    $Names = @('dbt_depth_vs', 'dbt_color_ps', 'dbt_early_ps')
    $Profiles = @{
        'dbt_depth_vs' = 'vs_6_0'
        'dbt_color_ps' = 'ps_6_0'
        'dbt_early_ps' = 'ps_6_0'
    }
    $OutName = 'd3d12probe_dbt_dxil.h'
    $Guard = 'D12PROBE_DBT_DXIL_H'
    $Stem = 'dbt'
}

if ($Set -eq 'sfb') {
    # 采样器反馈的写入操作只在着色器模型 6.5 及以上的档可用：dxc 在 cs_6_0、ps_6_0
    # 下报 "Opcode WriteSamplerFeedback* not valid in shader model ..."。
    $Names = @('sfb_write_level_cs', 'sfb_write_ps', 'sfb_quad_vs')
    $Profiles = @{
        'sfb_write_level_cs' = 'cs_6_5'
        'sfb_write_ps'       = 'ps_6_5'
        'sfb_quad_vs'        = 'vs_6_0'
    }
    $OutName = 'd3d12probe_sfb_dxil.h'
    $Guard = 'D12PROBE_SFB_DXIL_H'
    $Stem = 'sfb'
}

if ($Set -eq 'rpl') {
    $Names = @('rpl_flat_vs', 'rpl_layered_vs', 'rpl_count_ps')
    $Profiles = @{
        'rpl_flat_vs'    = 'vs_6_0'
        'rpl_layered_vs' = 'vs_6_0'
        'rpl_count_ps'   = 'ps_6_0'
    }
    $OutName = 'd3d12probe_rpl_dxil.h'
    $Guard = 'D12PROBE_RPL_DXIL_H'
    $Stem = 'rpl'
}

if ($Set -eq 'rq') {
    # 光线查询只在着色器模型 6.5 及以上的档可用（RayQuery 对象按 6.5 引入）。rq_cs_root
    # 与 rq_cs 是同一份源码：定义 RQ_ROOT_SRV 后加速结构从根 SRV 的 t2 取，不定义时
    # 从描述符表的 t0 取。rq_vs 在顶点段发光线，rq_ps 在像素段发光线。
    $Names = @('rq_cs', 'rq_cs_root', 'rq_ps', 'rq_vs', 'rq_quad_vs')
    $Profiles = @{
        'rq_cs'      = 'cs_6_5'
        'rq_cs_root' = 'cs_6_5'
        'rq_ps'      = 'ps_6_5'
        'rq_vs'      = 'vs_6_5'
        'rq_quad_vs' = 'vs_6_0'
    }
    $Sources = @{
        'rq_cs_root' = 'rq_cs'
    }
    $Extra = @{
        'rq_cs_root' = @('-DRQ_ROOT_SRV=1')
    }
    $OutName = 'd3d12probe_rq_dxil.h'
    $Guard = 'D3D12PROBE_RQ_DXIL_H'
    $Stem = 'rq'
}

if ($Set -eq 'mesh') {
    # 网格与放大着色器只在着色器模型 6.5 及以上的档可用（ms_6_5、as_6_5 按 6.5 引入）；
    # 与它们配对的像素着色器同样按 6.5 编。新增的项追加在名单末尾，并在 $Profiles 里
    # 写档。
    $Names = @('mesh_tri_ms', 'mesh_grid_ms', 'mesh_perprim_ms', 'mesh_cull_ms', 'mesh_payload_as',
               'mesh_payload_ms', 'mesh_color_ps', 'mesh_perprim_ps', 'mesh_order_as', 'mesh_order_ms',
               'mesh_cell0_ms', 'mesh_root_ms', 'mesh_vi_ms')
    $Profiles = @{
        'mesh_tri_ms'     = 'ms_6_5'
        'mesh_grid_ms'    = 'ms_6_5'
        'mesh_perprim_ms' = 'ms_6_5'
        'mesh_cull_ms'    = 'ms_6_5'
        'mesh_payload_as' = 'as_6_5'
        'mesh_payload_ms' = 'ms_6_5'
        'mesh_color_ps'   = 'ps_6_5'
        'mesh_perprim_ps' = 'ps_6_5'
        'mesh_order_as'   = 'as_6_5'
        'mesh_order_ms'   = 'ms_6_5'
        'mesh_cell0_ms'   = 'ms_6_5'
        'mesh_root_ms'    = 'ms_6_5'
        'mesh_vi_ms'      = 'ms_6_5'
    }
    $OutName = 'd3d12probe_mesh_dxil.h'
    $Guard = 'D12PROBE_MESH_DXIL_H'
    $Stem = 'mesh'
}

if ($Set -eq 'rtp') {
    # 一项：rtp_lib.hlsl 是一个光线追踪库，十一个着色器函数都是库的导出，探针把容器全文交给
    # 状态对象的 DXIL_LIBRARY 子对象。库档 lib_6_3 的入口是每个导出函数，不写 -E。
    $Names = @('rtp_lib')
    $Profile = 'lib_6_3'
    $OutName = 'd3d12probe_rtp_dxil.h'
    $Guard = 'D12PROBE_RTP_DXIL_H'
    $Stem = 'rtp'
}

if ($Set -eq 'rtp11') {
    # 一项：同一份 rtp_lib.hlsl 按 lib_6_5 编，另定义 RTP_TIER11（GeometryIndex() 只在着色器
    # 模型 6.5 的库里可用，dxc 按 lib_6_3 编同一份源码时报 Opcode GeometryIndex not valid in
    # shader model lib_6_3）。符号前缀取 rtp11，与 -Set rtp 的那一份分得开。
    $Names = @('rtp_lib')
    $Profile = 'lib_6_5'
    $Extra = @{
        'rtp_lib' = @('-DRTP_TIER11=1')
    }
    $OutName = 'd3d12probe_rtp11_dxil.h'
    $Guard = 'D12PROBE_RTP11_DXIL_H'
    $Stem = 'rtp11'
}

if ($Set -eq 'omm') {
    # 一项：omm_lib.hlsl 是一个光线追踪库，四个着色器函数都是库的导出，探针把容器全文交给
    # 状态对象的 DXIL_LIBRARY 子对象。库档 lib_6_3 的入口是每个导出函数，不写 -E。
    $Names = @('omm_lib')
    $Profile = 'lib_6_3'
    $OutName = 'd3d12probe_omm_dxil.h'
    $Guard = 'D12PROBE_OMM_DXIL_H'
    $Stem = 'omm'
}

if ($Set -eq 'gva') {
    # 一项：gva_root_copy 按 cs_6_0 编，根 SRV t0 与根 UAV u0 都取应用堆里的高地址
    $Names = @('gva_root_copy')
    $OutName = 'd3d12probe_gva_dxil.h'
    $Guard = 'D12PROBE_GVA_DXIL_H'
    $Stem = 'gva'
}

function Die([string]$Msg) {
    [Console]::Error.WriteLine("gen-pso-dxil.ps1: $Msg")
    exit 1
}

# dxbc 与 inputdxbc 两套用 fxc 编 SM 5.0/5.1，其余各套用 dxc 编各自的阶段档。两种编译器
# 都按 -T <档> -E main -Fo 写容器全文，因此后面的编译调用只有编译器路径不同。
if ($Set -eq 'dxbc' -or $Set -eq 'inputdxbc') {
    if ([string]::IsNullOrEmpty($Fxc)) { Die "-Set dxbc and -Set inputdxbc need -Fxc <fxc.exe>" }
    $Compiler = $Fxc
} else {
    # -Dxc 省略时按 Windows Kits 的安装路径找；找不到再按现在的路径检查给出原因。
    if ([string]::IsNullOrEmpty($Dxc)) {
        $candidate = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe'
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { $Dxc = $candidate }
    }
    if ([string]::IsNullOrEmpty($Dxc)) { Die "-Dxc <dxc.exe> is required" }
    $Compiler = $Dxc
}
if (-not [System.IO.Path]::IsPathRooted($Compiler)) {
    $Compiler = Join-Path (Get-Location).Path $Compiler
}
if (-not [string]::IsNullOrEmpty($Dxc69)) {
    if (-not [System.IO.Path]::IsPathRooted($Dxc69)) {
        $Dxc69 = Join-Path (Get-Location).Path $Dxc69
    }
    $Dxc69 = [System.IO.Path]::GetFullPath($Dxc69)
}
if (-not [System.IO.Path]::IsPathRooted($HlslDir)) {
    $HlslDir = Join-Path (Get-Location).Path $HlslDir
}
$Compiler = [System.IO.Path]::GetFullPath($Compiler)
$HlslDir = [System.IO.Path]::GetFullPath($HlslDir)

if (-not (Test-Path -LiteralPath $Compiler -PathType Leaf)) {
    Die "compiler not found: $Compiler"
}
if (-not [string]::IsNullOrEmpty($Dxc69) -and -not (Test-Path -LiteralPath $Dxc69 -PathType Leaf)) {
    Die "compiler not found: $Dxc69"
}
if (-not (Test-Path -LiteralPath $HlslDir -PathType Container)) {
    Die "HLSL directory not found: $HlslDir"
}

$OutPath = Join-Path (Split-Path -Parent $PSCommandPath) $OutName
$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('pso-dxil-' + [guid]::NewGuid().ToString('n'))
New-Item -ItemType Directory -Path $Tmp | Out-Null

$Sb = New-Object System.Text.StringBuilder
function Append([string]$Line) {
    [void]$Sb.Append($Line)
    [void]$Sb.Append("`n")
}

try {
    Append '/*'
    Append ' * SPDX-License-Identifier: MIT'
    Append ' * Copyright (c) 2026 Meari'
    Append ' *'
    if ($Set -eq 'dxbc') {
        Append ' * d3d12probe 的 -gsh 组使用的 SM 5.0/5.1 着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 fxc -T <vs|ps|cs>_5_<0|1> -E main -Fo 写出的 DXBC 容器全文。'
        Append ' * CreateGraphicsPipelineState 与 CreateComputePipelineState 接收容器全文，'
        Append ' * 运行时再按自己的规则把程序头交给用户态驱动；本文件不取出令牌流、不截断。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Fxc、-HlslDir 与 -Set dxbc。'
    } elseif ($Set -eq 'gfx' -or $Set -eq 'draw' -or $Set -eq 'fl' -or $Set -eq 'rpl') {
        Append ' * d3d12probe 使用的图形阶段着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器全文。'
        Append ' * CreateGraphicsPipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append (' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set {0}。' -f $Set)
    } elseif ($Set -eq 'gsh') {
        Append ' * d3d12probe 的 -gsh 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器全文：前六项是'
        Append ' * cs_6_0 的计算着色器（CreateComputePipelineState 接收），其后是图形子测试'
        Append ' * 用的 vs_6_0 与 ps_6_0 着色器（CreateGraphicsPipelineState 接收）。本文件'
        Append ' * 不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set gsh。'
    } elseif ($Set -eq 'sm6') {
        Append ' * d3d12probe 的 -sm6 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_<0|2|4|5|6|7|8|9> -E main -Fo 写出的 DXBC 容器全文。'
        Append ' * 6.2 的三份另加 -enable-16bit-types，其中反规格化的两份各加 -denorm ftz 与'
        Append ' * -denorm preserve。6.9 的两份（sm69_isspecial_f16 与 sm69_long_vector8）只由'
        Append ' * -Dxc69 给出的 Vulkan SDK 的 dxc 编，另加 -enable-16bit-types；Windows SDK 的'
        Append ' * dxc 不认识 cs_6_9。计算着色器的容器由 CreateComputePipelineState 接收，'
        Append ' * 6.7、6.8 两组里的顶点与像素着色器的容器由 CreateGraphicsPipelineState'
        Append ' * 接收。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-Dxc69、-HlslDir 与'
        Append ' * -Set sm6。缺 -Dxc69 时 6.9 的两份保留本文件里已有的同名条目。'
    } elseif ($Set -eq 'qry') {
        Append ' * d3d12probe 的 -qry 组使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set qry。'
    } elseif ($Set -eq 'gts') {
        Append ' * d3d12probe 的 -gts 组使用的图形阶段着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 除最后四份（gts_tess_fxc_vs、gts_tess_fxc_hs、gts_tess_fxc_ds、'
        Append ' * gts_tess_fxc_ps 按 vs_5_0、hs_5_0、ds_5_0、ps_5_0 由 -Fxc 给出的 fxc 编；'
        Append ' * 这一管线状态的四个阶段都编成 DXBC，运行时拒绝 DXBC 与 DXIL 混在同一份'
        Append ' * 管线状态里）以外，每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器'
        Append ' * 全文：前七份是几何类四项用的（其中两个几何着色器按 gs_6_0 编，gts_vpidx_vs'
        Append ' * 写视口号、gts_vpidx_ps 读视口号，其余不写系统值），其后五十份是细分'
        Append ' * 十四项用的（七个顶点、二十三个外壳、十三个域、六个像素与一个直通几何，'
        Append ' * 各按自己的阶段档）。CreateGraphicsPipelineState 接收容器。本文件不取出'
        Append ' * DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-Fxc、-HlslDir 与'
        Append ' * -Set gts。'
    } elseif ($Set -eq 'ebar') {
        Append ' * d3d12probe 的 -ebar 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器全文：前四项是'
        Append ' * cs_6_0 的计算着色器（CreateComputePipelineState 接收），其后是一个 vs_6_0'
        Append ' * 与两个 ps_6_0 的着色器（CreateGraphicsPipelineState 接收）。本文件不取出'
        Append ' * DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set ebar。'
    } elseif ($Set -eq 'hang') {
        Append ' * d3d12probe 的 -hang 组使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 两项都是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：hang_cs 是板上'
        Append ' * 让 GPU 一直跑的循环，hang_fill_cs 是恢复一步写 1024 个元素的计算着色器。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set hang。'
    } elseif ($Set -eq 'vres') {
        Append ' * d3d12probe 的 -vres 组使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 一项是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：vres_planes_cs 从'
        Append ' * 亮度平面与色度平面的 SRV 各 Load 八个固定坐标，量化后写进 UAV 缓冲。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set vres。'
    } elseif ($Set -eq 'indir') {
        Append ' * d3d12probe 的 -indir 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 第一项是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：indir_args_cs 按'
        Append ' * 四个根常量把一个 DRAW 参数写进 u0 的第 0 条命令（CreateComputePipelineState'
        Append ' * 接收）。其后两项是 vs_6_0 与 ps_6_0 的容器：indir_sysval_vs 读 SV_VertexID 与'
        Append ' * SV_InstanceID，indir_sysval_ps 把两个值写进渲染目标（CreateGraphicsPipelineState'
        Append ' * 接收）。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set indir。'
    } elseif ($Set -eq 'pred') {
        Append ' * d3d12probe 的 -pred 组使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 两项都是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：pred_value_cs 把两个'
        Append ' * 根常量写成一个 64 位谓词值，pred_so_cs 比较流输出统计的两项写 64 位布尔。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set pred。'
    } elseif ($Set -eq 'input') {
        Append ' * d3d12probe 的 -input 组使用的图形阶段着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器全文，其中两个透传的'
        Append ' * 几何着色器按 gs_6_0 编：input_ids_vs 把点的列与行取自两个输入元素并以'
        Append ' * nointerpolation 输出 SV_VertexID 与 SV_InstanceID，input_step_vs 读七个输入'
        Append ' * 元素（六个按实例的步进率），input_ids_ps 与 input_step_ps 把读到的值写进整数'
        Append ' * 渲染目标；input_fmt_f_vs、input_fmt_u_vs 与 input_fmt_s_vs 各按一类数值'
        Append ' * （float4、uint4、int4）读被测格式的一个元素 V，画点的像素位置取自根常量的'
        Append ' * 格式序号，三份像素着色器把读数写进对应类型的渲染目标；input_off_vs、'
        Append ' * input_unused_vs、input_miss_vs、input_unbnd_vs 与 input_oob_vs 分别核对'
        Append ' * 追加与显式偏移、未被读取的元素、缺失的输入、未绑定的槽与越界取数。'
        Append ' * CreateGraphicsPipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set input。'
    } elseif ($Set -eq 'inputdxbc') {
        Append ' * d3d12probe 的 -input 组的 input_ids_dxbc 一项使用的 SM 5.0 着色器容器。由'
        Append ' * gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 两项是 fxc -T vs_5_0 / -T ps_5_0 -E main -Fo 写出的 DXBC 容器全文，源码与'
        Append ' * -Set input 的 input_ids_vs、input_ids_ps 相同（同一份 HLSL 两种编译器各编'
        Append ' * 一套）。CreateGraphicsPipelineState 接收容器全文，本文件不取出令牌流、不截断。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Fxc、-HlslDir 与 -Set inputdxbc。'
    } elseif ($Set -eq 'x12') {
        Append ' * d3d12probe 的 -x12 组使用的图形阶段着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_<6_0|6_1> -E main -Fo 写出的 DXBC 容器全文：前两项按'
        Append ' * 6.0 编（没有顶点缓冲、按 SV_VertexID 覆盖整张渲染目标的顶点着色器，以及读'
        Append ' * 渲染目标自身、alpha 取 0.5 的像素着色器），后四项按 6.1 编（视图实例化要求'
        Append ' * 着色器模型 6.1：按 SV_ViewID 放在左半或右半的、覆盖整张的两个顶点着色器，'
        Append ' * 按 SV_ViewID 输出两种颜色的像素着色器，与输出 SV_ViewID 的像素着色器），最后'
        Append ' * 四项同样按 6.1 编（逐视图展开两项用的几何着色器、控制点顶点着色器、外壳着色器'
        Append ' * 与域着色器）。CreateGraphicsPipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -HlslDir 与 -Set x12。'
    } elseif ($Set -eq 'istat') {
        Append ' * d3d12probe 的 -istat 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T <阶段>_6_0 -E main -Fo 写出的 DXBC 容器全文：五个顶点前两份'
        Append ' * 按 vs_6_0（istat_plain_vs 原样摆位置、istat_const_vs 加根常量的位移），'
        Append ' * istat_views_vs 的位移取自常量缓冲、istat_views_ps 读根 SRV 取色，'
        Append ' * istat_incr_vs 按递增常量选位移；istat_gs_gs 是三角形的直通几何（gs_6_0）；'
        Append ' * 两个计算着色器按 cs_6_0。CreateGraphicsPipelineState 与'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set istat。'
    } elseif ($Set -eq 'tile') {
        Append ' * d3d12probe 的 -tile -tier2 使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 三项都是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：tile_feedback_cs'
        Append ' * 兼顾普通 Load/SampleLevel 与带 CheckAccessFullyMapped 状态反馈的重载，'
        Append ' * tile_minlod_cs 用 SampleGrad 传动态钳制值，tile_minmax_cs 用两个归约'
        Append ' * 静态采样器采样 2x2 纹理中心。CreateComputePipelineState 接收容器。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set tile。'
    } elseif ($Set -eq 'dbt') {
        Append ' * d3d12probe 的 -dbt 组使用的图形着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * dbt_depth_vs 按 vs_6_0 编，dbt_color_ps 与 dbt_early_ps 按 ps_6_0 编。'
        Append ' * 每一项都是 dxc -E main -Fo 写出的 DXBC 容器全文，HLSL 在本目录的 hlsl 下。'
        Append ' * CreateGraphicsPipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set dbt。'
    } elseif ($Set -eq 'sfb') {
        Append ' * d3d12probe 的 -sfb 组使用的着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * sfb_write_level_cs 按 cs_6_5 编，由 CreateComputePipelineState 接收；'
        Append ' * sfb_write_ps 按 ps_6_5 编、sfb_quad_vs 按 vs_6_0 编，由'
        Append ' * CreateGraphicsPipelineState 接收。采样器反馈的写入操作只在着色器模型 6.5'
        Append ' * 及以上的档可用。每一项都是 dxc -E main -Fo 写出的 DXBC 容器全文，HLSL 在'
        Append ' * 本目录的 hlsl 下。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set sfb。'
    } elseif ($Set -eq 'rq') {
        Append ' * d3d12probe 的 -rq 组使用的光线查询着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * rq_cs 按 cs_6_5 编、加速结构从描述符表的 t0 取；rq_cs_root 是同一份源码'
        Append ' * 加 -DRQ_ROOT_SRV 再编一次，加速结构从根 SRV 的 t2 取。rq_ps 按 ps_6_5 编'
        Append ' * （像素段写 UAV），rq_vs 按 vs_6_5 编（顶点段写 UAV），rq_quad_vs 按 vs_6_0'
        Append ' * 编（盖满 16×16 的离屏目标）。RayQuery 只在着色器模型 6.5 及以上的档可用。'
        Append ' * 每一项都是 dxc -E main -Fo 写出的 DXBC 容器全文，HLSL 在本目录的 hlsl 下。'
        Append ' * 本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set rq。'
    } elseif ($Set -eq 'mesh') {
        Append ' * d3d12probe 的 -mesh 组使用的网格、放大与像素着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 网格着色器按 ms_6_5、放大着色器按 as_6_5、像素着色器按 ps_6_5 编（网格与放大'
        Append ' * 两段只在着色器模型 6.5 及以上的档可用）。每一项都是 dxc -E main -Fo 写出的'
        Append ' * DXBC 容器全文，HLSL 在本目录的 hlsl 下。ID3D12Device2::CreatePipelineState 经'
        Append ' * 管线状态流接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set mesh。'
    } elseif ($Set -eq 'rtp') {
        Append ' * d3d12probe 的 -rtp 组使用的光线追踪库容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 一项是 dxc -T lib_6_3 -Fo 写出的 DXIL 库容器全文：rtp_lib.hlsl 一个库，库'
        Append ' * 导出的全部着色器（光线生成、未命中、最近命中、任意命中、相交与可调用各阶段'
        Append ' * 都有）都在其中，库档的入口是每个导出函数，因此不带 -E main。探针把容器全文'
        Append ' * 交给状态对象的 DXIL_LIBRARY 子对象（NumExports 为 0，库里全部函数都是'
        Append ' * 导出）。本文件不取出 DXIL 部分。HLSL 在本目录的 hlsl 下。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set rtp。'
    } elseif ($Set -eq 'rtp11') {
        Append ' * d3d12probe 的 -rtp 组在层级 1.1 下使用的光线追踪库容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 一项是 dxc -T lib_6_5 -Fo 写出的 DXIL 库容器全文：源码与 -Set rtp 的那一份相同'
        Append ' * （rtp_lib.hlsl），编译时定义 RTP_TIER11，因此库里的四个最近命中按 GeometryIndex()'
        Append ' * 写几何号，光线生成与 HG0 的第二条光线按根常量给的几何号乘数发光线。GeometryIndex()'
        Append ' * 只在着色器模型 6.5 及以上的库里可用，同一份源码按 lib_6_3 编会被 dxc 拒绝。库档的'
        Append ' * 入口是每个导出函数，因此不带 -E main。本文件不取出 DXIL 部分。HLSL 在本目录的'
        Append ' * hlsl 下。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set rtp11。'
    } elseif ($Set -eq 'omm') {
        Append ' * d3d12probe 的 -omm 组使用的光线追踪库容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 一项是 dxc -T lib_6_3 -Fo 写出的 DXIL 库容器全文：omm_lib.hlsl 一个库，库'
        Append ' * 导出的四个着色器（光线生成、未命中、任意命中与最近命中）都在其中，库档的入口'
        Append ' * 是每个导出函数，因此不带 -E main。探针把容器全文交给状态对象的 DXIL_LIBRARY'
        Append ' * 子对象（NumExports 为 0，库里全部函数都是导出）。本文件不取出 DXIL 部分。'
        Append ' * HLSL 在本目录的 hlsl 下。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set omm。'
    } elseif ($Set -eq 'gva') {
        Append ' * d3d12probe 的 -gva 组使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 一项是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文：gva_root_copy 经根 SRV t0'
        Append ' * 读一个缓冲、经根 UAV u0 写另一个缓冲，两个地址都在应用堆的高地址上（gva_high）。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc、-HlslDir 与 -Set gva。'
    } else {
        Append ' * d3d12probe 使用的计算着色器容器。由 gen-pso-dxil.ps1 生成。'
        Append ' *'
        Append ' * 每一项是 dxc -T cs_6_0 -E main -Fo 写出的 DXBC 容器全文。'
        Append ' * CreateComputePipelineState 接收容器。本文件不取出 DXIL 部分。'
        Append ' * 重新生成时在本目录运行 gen-pso-dxil.ps1，参数为 -Dxc 与 -HlslDir。'
    }
    if ($Set -eq 'compute') {
        Append ' * 本文件是 -Set compute 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'gfx') {
        Append ' * 本文件是 -Set gfx 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'gsh') {
        Append ' * 本文件是 -Set gsh 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'dxbc') {
        Append ' * 本文件是 -Set dxbc 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'draw') {
        Append ' * 本文件是 -Set draw 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'sm6') {
        Append ' * 本文件是 -Set sm6 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'qry') {
        Append ' * 本文件是 -Set qry 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'gts') {
        Append ' * 本文件是 -Set gts 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'ebar') {
        Append ' * 本文件是 -Set ebar 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'hang') {
        Append ' * 本文件是 -Set hang 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'vres') {
        Append ' * 本文件是 -Set vres 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'indir') {
        Append ' * 本文件是 -Set indir 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'pred') {
        Append ' * 本文件是 -Set pred 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'input') {
        Append ' * 本文件是 -Set input 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'inputdxbc') {
        Append ' * 本文件是 -Set inputdxbc 的一套：HLSL 在本目录的 hlsl 下（与 -Set input 的两份同一源码）。'
    }
    if ($Set -eq 'x12') {
        Append ' * 本文件是 -Set x12 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'istat') {
        Append ' * 本文件是 -Set istat 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'tile') {
        Append ' * 本文件是 -Set tile 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'sfb') {
        Append ' * 本文件是 -Set sfb 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'rpl') {
        Append ' * 本文件是 -Set rpl 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'rq') {
        Append ' * 本文件是 -Set rq 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'mesh') {
        Append ' * 本文件是 -Set mesh 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'rtp') {
        Append ' * 本文件是 -Set rtp 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'rtp11') {
        Append ' * 本文件是 -Set rtp11 的一套：HLSL 在本目录的 hlsl 下，源码与 -Set rtp 生成的那一份'
        Append ' * 相同，都是 hlsl/rtp_lib.hlsl。'
    }
    if ($Set -eq 'omm') {
        Append ' * 本文件是 -Set omm 的一套：HLSL 在本目录的 hlsl 下。'
    }
    if ($Set -eq 'gva') {
        Append ' * 本文件是 -Set gva 的一套：HLSL 在本目录的 hlsl 下。'
    }
    Append ' */'
    Append ('#ifndef {0}' -f $Guard)
    Append ('#define {0}' -f $Guard)
    Append ''
    if ($Set -eq 'pso') {
        Append 'struct d12p_pso_dxil {'
        Append '   const char *name;'
        Append '   const unsigned char *bytes;'
        Append '   unsigned size;'
        Append '};'
    } else {
        Append '#include "d3d12probe_pso_dxil.h" /* struct d12p_pso_dxil */'
    }
    Append ''

    $Rows = New-Object System.Collections.Generic.List[string]
    foreach ($name in $Names) {
        # 源码文件名与名单里的名字可以不同（rq 一套的两份计算着色器同一源码）
        $src = $name
        if ($Sources.ContainsKey($name)) { $src = $Sources[$name] }
        $hlsl = Join-Path $HlslDir ($src + '.hlsl')
        if (-not (Test-Path -LiteralPath $hlsl -PathType Leaf)) {
            Die "missing HLSL: $hlsl"
        }
        $dxo = Join-Path $Tmp ($name + '.dxo')
        $errFile = Join-Path $Tmp ($name + '.err')
        $target = $Profile
        if ($Profiles.ContainsKey($name)) { $target = $Profiles[$name] }
        # 档以外另加的参数（16 位类型、反规格化方式），没有给的用空表
        $moreArgs = @()
        if ($Extra.ContainsKey($name)) { $moreArgs = $Extra[$name] }
        # 这一份用 fxc 还是 dxc：$FxcNames 点名的用 fxc（没有 -Fxc 时停），其余用 dxc；
        # $Dxc69Names 点名的用 -Dxc69 给的编译器（6.9 的档只有它认识）
        $useFxc = ($Set -eq 'dxbc') -or ($Set -eq 'inputdxbc') -or $FxcNames.ContainsKey($name)
        $useDxc69 = $Dxc69Names.ContainsKey($name)
        if ($FxcNames.ContainsKey($name) -and [string]::IsNullOrEmpty($Fxc)) {
            Die "-Fxc <fxc.exe> is required for shader=$name"
        }
        $sym = 'd12p_' + $Stem + '_dxil_' + $name
        if ($useDxc69 -and [string]::IsNullOrEmpty($Dxc69)) {
            # 缺 -Dxc69 时这一份不编：从头文件里读回已生成的同名条目，原样写回。
            # 头文件里没有这一项时停下，不能静默丢掉这一份的字节。
            if (-not (Test-Path -LiteralPath $OutPath -PathType Leaf)) {
                Die ("-Dxc69 <dxc.exe> is required for shader={0}; {1} does not exist" -f $name, $OutName)
            }
            $oldText = [System.IO.File]::ReadAllText($OutPath)
            $head = 'static const unsigned char ' + $sym + '[] = {'
            $at = $oldText.IndexOf($head)
            if ($at -lt 0) {
                Die ("-Dxc69 <dxc.exe> is required for shader={0}; {1} has no existing entry" -f $name, $OutName)
            }
            $body = $oldText.Substring($at + $head.Length)
            $end = $body.IndexOf('};')
            if ($end -lt 0) {
                Die ("existing entry of shader={0} has no closing brace" -f $name)
            }
            $bytes = New-Object System.Collections.Generic.List[byte]
            foreach ($h in [regex]::Matches($body.Substring(0, $end), '0x[0-9a-fA-F]{2}')) {
                $bytes.Add([byte][Convert]::ToInt32($h.Value, 16))
            }
            $bytes = $bytes.ToArray()
        } else {
            # fxc 的诊断写标准输出，dxc 写标准错误；两套都把诊断收进 errFile，
            # 编译失败时由下面的 Die 贴出。$LASTEXITCODE 是编译器的退出码。
            # 库档（lib_*）的入口是每个导出函数，不带 -E；其余各档编单个入口 main。
            $entryArgs = @('-E', 'main')
            if ($target -like 'lib_*') { $entryArgs = @() }
            if ($useFxc) {
                & $Fxc -T $target @entryArgs -Fo $dxo $hlsl 2>&1 | Out-File -FilePath $errFile -Encoding utf8
            } elseif ($useDxc69) {
                & $Dxc69 -T $target @entryArgs @moreArgs -Fo $dxo $hlsl 2> $errFile
            } else {
                & $Compiler -T $target @entryArgs @moreArgs -Fo $dxo $hlsl 2> $errFile
            }
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $dxo -PathType Leaf)) {
                $detail = ''
                if (Test-Path -LiteralPath $errFile) {
                    $detail = ([System.IO.File]::ReadAllText($errFile)).Trim()
                }
                if ($detail.Length -gt 400) { $detail = $detail.Substring(0, 400) }
                Die ("shader={0} compiler_exit={1} {2}" -f $name, $LASTEXITCODE, $detail)
            }
            $bytes = [System.IO.File]::ReadAllBytes($dxo)
        }
        if ($bytes.Length -lt 32 -or $bytes[0] -ne 0x44 -or $bytes[1] -ne 0x58 -or
            $bytes[2] -ne 0x42 -or $bytes[3] -ne 0x43) {
            Die ("shader={0} bytes={1} magic is not DXBC" -f $name, $bytes.Length)
        }
        Append ("/* {0}: {1} 字节，DXBC 容器 */" -f $name, $bytes.Length)
        Append ("static const unsigned char {0}[] = {{" -f $sym)
        for ($i = 0; $i -lt $bytes.Length; $i++) {
            if (($i % 16) -eq 0) { [void]$Sb.Append('  ') }
            [void]$Sb.AppendFormat('0x{0:x2},', $bytes[$i])
            if (($i % 16) -eq 15 -or $i -eq ($bytes.Length - 1)) { [void]$Sb.Append("`n") }
            else { [void]$Sb.Append(' ') }
        }
        Append '};'
        Append ''
        $Rows.Add(("   {{ `"{0}`", {1}, sizeof({1}) }}," -f $name, $sym))
    }

    Append ('static const struct d12p_pso_dxil d12p_{0}_dxil_table[] = {{' -f $Stem)
    foreach ($row in $Rows) { Append $row }
    Append '};'
    Append ('static const unsigned d12p_{0}_dxil_count =' -f $Stem)
    Append ('   (unsigned)(sizeof(d12p_{0}_dxil_table) / sizeof(d12p_{0}_dxil_table[0]));' -f $Stem)
    Append ''
    Append '#endif'

    $utf8 = New-Object System.Text.UTF8Encoding $false
    $text = $Sb.ToString() -replace "(?<!`r)`n", "`r`n"
    [System.IO.File]::WriteAllText($OutPath, $text, $utf8)
}
finally {
    Remove-Item -LiteralPath $Tmp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output ("pso-dxil ok: {0} containers -> {1}" -f $Names.Count, $OutPath)
exit 0
