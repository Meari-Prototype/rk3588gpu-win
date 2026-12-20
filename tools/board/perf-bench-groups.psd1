# perf-bench-groups.psd1：图形基准的组表，23 组（d3d11.* 5 组、d3d12.* 5 组、vk.* 8 组、gl.* 5 组）。
# 键的用法：
#   Groups      Name（组名）、Modules（该组压到的中模块号）、Needs（要的开关名，本表都不需要）、
#               Threshold（比对时允许的比值差，缺省 0.05）、MaxSpread（可选：这一次的离散度超过它即判 unstable，
#               不写时取缺省 0.15；按同一包同一次开机连续运行的标定读数逐组给出）、Command（程序与参数，相对套件目录）、
#               Env（只加给子进程的环境变量）、Runs（跑几次，读数取中位数）、Metric（从输出取哪一行，见下）。
#   ModulesAll  KMD、UMC 的改动落在四个 API 的公共层，选中全部组。
#   PathRules   改动的路径按正则从上到下第一条命中定下的组；Select 取 all、none 或组名通配的列表。
#   PathDefault 一条规则都不命中时的组与理由。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# Metric 两种：
#   bench   Scene：从基准程序的 BENCH 行取读数，单位与离散度也在那一行里。
#   vkperf  Readings：每一项从 vkperf 的一条 RESULT 行取一个读数。Pattern 是匹配那一行的正则；Field 是取哪个字段；
#           PerSecond 为 $true 时把字段（微秒）换成每秒次数；FlagBit 给出时要求 flags=0x… 的对应位为 1。
#           一个组可以有多个读数（vk.submit 同时记提交与空派发的每秒次数，因此命令跑 submit 与 dispatch 两项测试）。
@{
    Groups = @(
        @{ Name = 'd3d11.fill'; Modules = @('D3D-PIPE', 'D3D-GAL'); Needs = ''; Threshold = 0.05;
           Command = 'd3d11bench.exe -s fill'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'fill' } }
        @{ Name = 'd3d11.tex'; Modules = @('D3D-RES', 'D3D-SHD', 'D3D-GAL'); Needs = ''; Threshold = 0.05;
           Command = 'd3d11bench.exe -s tex'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'tex' } }
        @{ Name = 'd3d11.alu'; Modules = @('D3D-SHD', 'D11-SM5'); Needs = ''; Threshold = 0.05;
           Command = 'd3d11bench.exe -s alu'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'alu' } }
        @{ Name = 'd3d11.geom'; Modules = @('D3D-PIPE', 'D3D-GAL'); Needs = ''; Threshold = 0.05;
           Command = 'd3d11bench.exe -s geom'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'geom' } }
        @{ Name = 'd3d11.draws'; Modules = @('D3D-GAL', 'D3D-PIPE', 'D3D-LOAD'); Needs = ''; Threshold = 0.05;
           Command = 'd3d11bench.exe -s draws'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'draws' } }

        # D3D12 驱动缺省关，子进程设 RK_D3D12=1 才打开。驱动不设 RK_D3D12_LEVEL 时报最高等级，基准程序按 11_0 建设备不依赖这一开关；
        # 这里另设 RK_D3D12_LEVEL=11_0，把驱动报的等级与能力固定在 11_0，使各次读数在同一组能力下可比 [推断]。
        @{ Name = 'd3d12.fill'; Modules = @('D12-PSO', 'D12-RT', 'D12-DRAW', 'D12-PVK'); Needs = ''; Threshold = 0.05;
           Command = 'd3d12bench.exe -s fill'; Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'fill' } }
        @{ Name = 'd3d12.tex'; Modules = @('D12-TEX', 'D12-BIND', 'D12-DXIL', 'D12-PVK'); Needs = ''; Threshold = 0.05;
           Command = 'd3d12bench.exe -s tex'; Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'tex' } }
        @{ Name = 'd3d12.alu'; Modules = @('D12-DXIL', 'D12-SM6', 'D12-PVK'); Needs = ''; Threshold = 0.05;
           Command = 'd3d12bench.exe -s alu'; Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'alu' } }
        @{ Name = 'd3d12.geom'; Modules = @('D12-DRAW', 'D12-PSO', 'D12-PVK'); Needs = ''; Threshold = 0.05;
           Command = 'd3d12bench.exe -s geom'; Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'geom' } }
        @{ Name = 'd3d12.draws'; Modules = @('D12-CMD', 'D12-BIND', 'D12-QUE', 'D12-PVK'); Needs = ''; Threshold = 0.05;
           Command = 'd3d12bench.exe -s draws'; Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'draws' } }

        @{ Name = 'vk.fill'; Modules = @('VK-CMD', 'VK-RAST'); Needs = ''; Threshold = 0.05;
           Command = 'vkbench.exe -s fill'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'fill' } }
        @{ Name = 'vk.tex'; Modules = @('VK-CMD', 'VK-DEV'); Needs = ''; Threshold = 0.05;
           Command = 'vkbench.exe -s tex'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'tex' } }
        @{ Name = 'vk.alu'; Modules = @('VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'vkbench.exe -s alu'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'alu' } }
        @{ Name = 'vk.geom'; Modules = @('VK-CMD', 'VK-RAST'); Needs = ''; Threshold = 0.05;
           Command = 'vkbench.exe -s geom'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'geom' } }
        @{ Name = 'vk.draws'; Modules = @('VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'vkbench.exe -s draws'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'draws' } }
        # vkperf 打印的 FP32 类型名是 fp32（管线名 PIPE_FMA32）；fma32 是文档与单测里的叫法，两种都认。
        @{ Name = 'vk.compute'; Modules = @('VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'vkperf.exe -t compute'; Env = @{}; Runs = 5;
           Metric = @{ Kind = 'vkperf'; Readings = @(
               @{ Name = 'gflops'; Unit = 'GFLOPS'; Field = 'gflops';
                  Pattern = '^RESULT compute .*\btype=(fp32|fma32)\b.*\bwg=256\b' } ) } }
        @{ Name = 'vk.bandwidth'; Modules = @('VK-DEV', 'VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'vkperf.exe -t bandwidth'; Env = @{}; Runs = 5;
           Metric = @{ Kind = 'vkperf'; Readings = @(
               @{ Name = 'gbs'; Unit = 'GB/s'; Field = 'gbs'; FlagBit = 1;
                  Pattern = '^RESULT bandwidth .*\btest=copy\b' } ) } }
        @{ Name = 'vk.submit'; Modules = @('VK-DEV', 'VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'vkperf.exe -t submit,dispatch'; Env = @{}; Runs = 5;
           Metric = @{ Kind = 'vkperf'; Readings = @(
               @{ Name = 'submit_per_s'; Unit = '1/s'; Field = 'avg_us'; PerSecond = $true;
                  Pattern = '^RESULT submit .*\bcmdbufs=1\b' }
               @{ Name = 'dispatch_per_s'; Unit = '1/s'; Field = 'avg_us'; PerSecond = $true;
                  Pattern = '^RESULT dispatch .*\bbarrier=0\b' } ) } }

        # gl.* 的 Env 留空：系统 ICD 的路径还没有在开发板上核对，不设 GALLIUM_DRIVER。
        @{ Name = 'gl.fill'; Modules = @('GL-ZINK', 'VK-CMD', 'VK-RAST'); Needs = ''; Threshold = 0.05;
           Command = 'glbench.exe -s fill'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'fill' } }
        @{ Name = 'gl.tex'; Modules = @('GL-ZINK', 'VK-CMD', 'VK-DEV'); Needs = ''; Threshold = 0.05;
           Command = 'glbench.exe -s tex'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'tex' } }
        @{ Name = 'gl.alu'; Modules = @('GL-ZINK', 'VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'glbench.exe -s alu'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'alu' } }
        @{ Name = 'gl.geom'; Modules = @('GL-ZINK', 'VK-CMD', 'VK-RAST'); Needs = ''; Threshold = 0.05;
           Command = 'glbench.exe -s geom'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'geom' } }
        @{ Name = 'gl.draws'; Modules = @('GL-ZINK', 'VK-CMD'); Needs = ''; Threshold = 0.05;
           Command = 'glbench.exe -s draws'; Env = @{}; Runs = 1;
           Metric = @{ Kind = 'bench'; Scene = 'draws' } }
    )

    ModulesAll = @('KMD', 'UMC')

    PathRules = @(
        @{ Match = '(^|/)mesa/tests/gfxbench/d3d11bench\.c$'; Select = @('d3d11.*'); Reason = 'bench program' }
        @{ Match = '(^|/)mesa/tests/gfxbench/d3d12bench\.c$'; Select = @('d3d12.*'); Reason = 'bench program' }
        @{ Match = '(^|/)mesa/tests/gfxbench/vkbench\.c$';
           Select = @('vk.fill', 'vk.tex', 'vk.alu', 'vk.geom', 'vk.draws'); Reason = 'bench program' }
        @{ Match = '(^|/)mesa/tests/gfxbench/glbench\.c$'; Select = @('gl.*'); Reason = 'bench program' }
        @{ Match = '(^|/)mesa/tests/gfxbench/'; Select = 'all'; Reason = 'bench common code' }
        @{ Match = '(^|/)mesa/tests/vkperf/'; Select = @('vk.compute', 'vk.bandwidth', 'vk.submit');
           Reason = 'bench program' }
        @{ Match = '^src/.*/tests/'; Select = 'none'; Reason = 'host unit test only' }
        @{ Match = '^src/panfrost/d3d12/'; Select = @('d3d12.*'); Reason = 'D3D12 driver' }
        @{ Match = '^src/gallium/(frontends/d3d10umd|drivers/panfrost)/'; Select = @('d3d11.*');
           Reason = 'D3D10/11 driver' }
        @{ Match = '^src/gallium/(drivers/zink|frontends/wgl|targets/wgl)/'; Select = @('gl.*');
           Reason = 'OpenGL over zink' }
        @{ Match = '^src/(panfrost/vulkan|vulkan)/'; Select = @('vk.*', 'gl.*', 'd3d12.*');
           Reason = 'Vulkan driver (also under OpenGL and D3D12)' }
        @{ Match = '^(src/panfrost/(lib|compiler|libpan|genxml|shared)/|src/compiler/|src/util/|src/gallium/auxiliary/|driver/|subprojects/)';
           Select = 'all'; Reason = 'shared code' }
    )

    PathDefault = @{ Select = 'none'; Reason = 'outside the benchmarked stacks' }
}
