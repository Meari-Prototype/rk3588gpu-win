# webgpu-groups.psd1：WebGPU CTS 的组表，run-web-cts.ps1 与 tools\lib\test-select.ps1 读。
# 组的通配与模块按下面的 GroupRules 定，第一条命中即定；组名由查询串的前置段算出
# （api,operation,adapter、shader,execution,expression 这样的三段，web_platform 这样的单段）。
# 每条规则给两列模块：ModulesD3D11 与 ModulesD3D12，运行器按 -Backend 取一列。
# 验证类的组（api,validation,*、shader,validation,*、idl、util、examples、compat、print_environment）没有模块号：
# 它们在浏览器里由 Dawn 与 Tint 判定，基本不到驱动，只在 -All 与 -Groups 时运行。
# 路径规则第一条命中即定；Select 取 all、none 或组名通配的列表，Reason 由选组计划原样输出（英文）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  GroupRules = @(
    @{ Match = 'shader,execution,*'; ModulesD3D11 = @('D3D-SHD', 'D11-SM5'); ModulesD3D12 = @('D12-DXIL', 'D12-SM6') }
    @{ Match = 'api,operation,compute*'; ModulesD3D11 = @('D11-CS'); ModulesD3D12 = @('D12-CMD') }
    @{ Match = 'api,operation,buffers'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,command_buffer'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,memory_sync'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,resource_init'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,sampling'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,storage_texture'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,texture_view'; ModulesD3D11 = @('D3D-RES'); ModulesD3D12 = @('D12-TEX', 'D12-MEM') }
    @{ Match = 'api,operation,render_pass'; ModulesD3D11 = @('D3D-PIPE'); ModulesD3D12 = @('D12-PSO', 'D12-DRAW') }
    @{ Match = 'api,operation,render_pipeline'; ModulesD3D11 = @('D3D-PIPE'); ModulesD3D12 = @('D12-PSO', 'D12-DRAW') }
    @{ Match = 'api,operation,rendering'; ModulesD3D11 = @('D3D-PIPE'); ModulesD3D12 = @('D12-PSO', 'D12-DRAW') }
    @{ Match = 'api,operation,vertex_state'; ModulesD3D11 = @('D3D-PIPE'); ModulesD3D12 = @('D12-PSO', 'D12-DRAW') }
    @{ Match = 'api,operation,*'; ModulesD3D11 = @('D3D-GAL'); ModulesD3D12 = @('D12-CMD') }
    @{ Match = 'web_platform'; ModulesD3D11 = @('D3D-PRES', 'D3D-RES'); ModulesD3D12 = @('D12-PRES', 'D12-SHR') }
    @{ Match = 'api,validation,*'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'shader,validation,*'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'idl'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'util'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'examples'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'compat'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    @{ Match = 'print_environment'; ModulesD3D11 = @(); ModulesD3D12 = @() }
    # 其余：查询串的分段与上表都不符时按通用适配层算
    @{ Match = '*'; ModulesD3D11 = @('D3D-GAL'); ModulesD3D12 = @('D12-CMD') }
  )
  ModulesAll = @('KMD', 'UMC')
  PathRules = @(
    # 上游自带的主机单测：不跑一致性测试
    @{ Match = '^src/.*/tests/'; Select = 'none'; Reason = 'host unit test only' }
    # D3D10 UMD 前端与 Panfrost 的 gallium 驱动：D3D11 后端跑全部组
    @{ Match = '^src/gallium/(frontends/d3d10umd|drivers/panfrost)/'; Select = 'all'; Reason = 'driver code' }
    # D3D12 后端自己的代码。选组库只按路径与模块号选，认不出 -Backend，
    # 因此这条规则在两个后端上都选全部组：D3D11 后端多选全部组，只费时间，不会漏测。
    @{ Match = '^src/panfrost/d3d12/'; Select = 'all'; Reason = 'd3d12 backend: all groups' }
    # 与测试结果相关的公共层：管线、编译、工具与内核驱动接口
    @{ Match = '^(src/panfrost/(lib|compiler|libpan|genxml|shared)/|src/compiler/|src/util/|src/gallium/auxiliary/|driver/|subprojects/)'; Select = 'all'; Reason = 'shared code' }
    # 运行器与驱动页改动：只跑适配器一组，确认页面仍能取得适配器
    @{ Match = '(^|/)tools/webcts/'; Select = @('api,operation,adapter'); Reason = 'runner change' }
  )
  PathDefault = @{ Select = 'none'; Reason = 'outside WebGPU' }
}
