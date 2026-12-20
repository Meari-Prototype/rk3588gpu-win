# d12-regress-groups.psd1：D3D12 回归的组表，三节。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 键的用法：
#   Probe    探针（板上的 d3d12probe.exe）一组一项：
#              Name     组名，命令行与日志用的名字。
#              Args     一次运行的参数，一个元素是一次运行；元素多于一个时依次各跑一次（share 跑 -share 与 -sharefence）。
#                        参数加到探针程序名之后；参数里带空格的写法（-devloop 50）整个放在一个元素里。
#              Modules  该组压到的中模块号。
#              Needs    运行条件：'' 缺省跑；session1 要 -Session1（会话 1 里跑）；
#                       fault 要 -Fault（整卡复位）；arch 要包里带 probe-x64 与 probe-x86 两份探针。
#   Suite    板上 vkd3d-proton 测试集的组一项：Name 组名、Modules 该组压到的中模块号。
#              组名是 vkd3d-proton 的 tests\ 下源文件名去掉 d3d12_ 与 .c。
#              Modules 为空表示按模块与 -All 都不选它，只有 -Groups 点名时才跑。
#   PathAll  这些前缀（或路径中间含 "/" 加前缀）是四个 API 共享的代码，改动后全选。
#
# 运行与判定（由 d12-regress.ps1 实现）：
#   除 off 外每组给子进程设 RK_D3D12=1、RK_D3D12_LEVEL=11_0；探针组的判定只看探针自己的 RESULT 行
#   （pass 大于 0、fail=0、exit=0）。
#   off 组不设 RK_D3D12，先确认 C:\rock5t\rk_d3d12_on.txt 不存在；判据是本 GPU 一行建设备失败、
#   WARP 一行建设备成功，且本进程的用户态日志有 d3d12 off。
#   present 与 dflip 会建窗口，在会话 1 里跑；hang 会让整卡复位，只在 -Fault 时跑。
@{
    Probe = @(
        @{ Name = 'off';     Args = @('-caps');        Modules = @('D12-LOAD');                          Needs = '' }
        @{ Name = 'caps';    Args = @('-caps');        Modules = @('D12-LOAD', 'D12-PVK');               Needs = '' }
        @{ Name = 'device';  Args = @('-device');      Modules = @('D12-LOAD', 'D12-PVK', 'D12-BIND');   Needs = '' }
        @{ Name = 'devloop'; Args = @('-devloop 50');  Modules = @('D12-LOAD', 'D12-MEM');               Needs = '' }
        @{ Name = 'mem';     Args = @('-mem');         Modules = @('D12-MEM');                           Needs = '' }
        @{ Name = 'queue';   Args = @('-queue');       Modules = @('D12-QUE');                           Needs = '' }
        @{ Name = 'bind';    Args = @('-bind');        Modules = @('D12-BIND');                          Needs = '' }
        @{ Name = 'pso';     Args = @('-pso');         Modules = @('D12-DXIL', 'D12-BIND', 'D12-SM6');   Needs = '' }
        @{ Name = 'cmd';     Args = @('-cmd');         Modules = @('D12-CMD', 'D12-QUE');                Needs = '' }
        @{ Name = 'compute'; Args = @('-compute');     Modules = @('D12-CMD', 'D12-DXIL', 'D12-BIND');   Needs = '' }
        @{ Name = 'tex';     Args = @('-tex');         Modules = @('D12-TEX');                           Needs = '' }
        @{ Name = 'gfx';     Args = @('-gfx');         Modules = @('D12-PSO', 'D12-GSH', 'D12-DRAW');    Needs = '' }
        @{ Name = 'draw';    Args = @('-draw');        Modules = @('D12-DRAW', 'D12-RT', 'D12-PSO');     Needs = '' }
        @{ Name = 'qry';     Args = @('-qry');         Modules = @('D12-QRY');                           Needs = '' }
        @{ Name = 'pred';    Args = @('-pred');        Modules = @('D12-QRY');                           Needs = '' }
        @{ Name = 'indir';   Args = @('-indir');       Modules = @('D12-QRY', 'D12-CMD');                Needs = '' }
        @{ Name = 'gts';     Args = @('-gts');         Modules = @('D12-GTS');                           Needs = '' }
        @{ Name = 'gsh';     Args = @('-gsh');         Modules = @('D12-GSH', 'D12-TEX');                Needs = '' }
        @{ Name = 'input';   Args = @('-input');       Modules = @('D12-GSH');                           Needs = '' }
        @{ Name = 'istat';   Args = @('-istat');       Modules = @('D12-X12');                           Needs = '' }
        @{ Name = 'x12';     Args = @('-x12');         Modules = @('D12-X12');                           Needs = '' }
        @{ Name = 'ebar';    Args = @('-ebar');        Modules = @('D12-X12');                           Needs = '' }
        @{ Name = 'sm6';     Args = @('-sm6');         Modules = @('D12-SM6', 'D12-DXIL');               Needs = '' }
        @{ Name = 'cache';   Args = @('-cache');       Modules = @('D12-CACH');                          Needs = '' }
        @{ Name = 'share';   Args = @('-share', '-sharefence'); Modules = @('D12-SHR');                  Needs = '' }
        @{ Name = 'arch';    Args = @('-device', '-cmd', '-compute'); Modules = @('D12-INTG', 'D12-LOAD'); Needs = 'arch' }
        @{ Name = 'present'; Args = @('-present');     Modules = @('D12-PRES');                          Needs = 'session1' }
        @{ Name = 'dflip';   Args = @('-dflip');       Modules = @('D12-PRES');                          Needs = 'session1' }
        @{ Name = 'hang';    Args = @('-hang');        Modules = @('D12-INTG');                          Needs = 'fault' }
    )

    Suite = @(
        @{ Name = 'shaders';            Modules = @('D12-DXIL', 'D12-GSH') }
        @{ Name = 'depth_stencil';      Modules = @('D12-RT', 'D12-PSO') }
        @{ Name = 'descriptors';        Modules = @('D12-BIND') }
        @{ Name = 'sampler_feedback';   Modules = @('D12-ADV') }
        @{ Name = 'sm_advanced';        Modules = @('D12-SM6') }
        @{ Name = 'sparse';             Modules = @('D12-TILE') }
        @{ Name = 'command';            Modules = @('D12-CMD', 'D12-DRAW', 'D12-QUE') }
        @{ Name = 'query';              Modules = @('D12-QRY') }
        @{ Name = 'copy';               Modules = @('D12-DRAW', 'D12-CMD', 'D12-TEX') }
        @{ Name = 'clear';              Modules = @('D12-RT', 'D12-CMD') }
        @{ Name = 'resource';           Modules = @('D12-MEM', 'D12-TEX') }
        @{ Name = 'enhanced_barriers';  Modules = @('D12-X12') }
        @{ Name = 'pso';                Modules = @('D12-PSO', 'D12-CACH') }
        @{ Name = 'workgraphs';         Modules = @('D12-ADV') }
        @{ Name = 'device';             Modules = @('D12-LOAD') }
        @{ Name = 'root_signature';     Modules = @('D12-BIND') }
        @{ Name = 'raytracing';         Modules = @('D12-ADV') }
        @{ Name = 'vrs';                Modules = @('D12-ADV') }
        @{ Name = 'sync';               Modules = @('D12-QUE') }
        @{ Name = 'geometry_shader';    Modules = @('D12-GTS') }
        @{ Name = 'mesh_shader';        Modules = @('D12-ADV') }
        @{ Name = 'tessellation';       Modules = @('D12-GTS') }
        @{ Name = 'clip_cull_distance'; Modules = @('D12-GTS', 'D12-GSH') }
        @{ Name = 'render_target';      Modules = @('D12-RT') }
        @{ Name = 'streamout';          Modules = @('D12-GTS') }
        @{ Name = 'bindless';           Modules = @('D12-SM6', 'D12-BIND') }
        @{ Name = 'win32_exclusive';    Modules = @('D12-MEM', 'D12-QUE') }
        @{ Name = 'robustness';         Modules = @('D12-BIND', 'D12-MEM') }
        # vkd3d-proton 自己的设备间互操作接口，本驱动不实现；缺省不跑，已知失败在 tools/vkd3d/expect.txt。
        @{ Name = 'dxvk_interop_device'; Modules = @() }
        @{ Name = 'pso_blob';           Modules = @('D12-CACH') }
        @{ Name = 'rov';                Modules = @('D12-ADV') }
        @{ Name = 'dstorage';           Modules = @('D12-ADV') }
        @{ Name = 'va';                 Modules = @('D12-MEM') }
    )

    PathAll = @(
        'src/panfrost/vulkan/'
        'src/panfrost/lib/'
        'src/panfrost/compiler/'
        'src/compiler/'
        'subprojects/dxil-spirv'
        'subprojects/dxbc-spirv'
        'driver/'
    )
}
