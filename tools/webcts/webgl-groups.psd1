# webgl-groups.psd1：WebGL 一致性测试（1.0.4 与 2.0.1）的组表，run-web-cts.ps1 与 tools\lib\test-select.ps1 读。
# 组的通配与模块按下面的 GroupRules 定，第一条命中即定；组名由清单算出（例如 conformance/textures，
# 取路径的前两段，因此 */textures 同时命中 conformance/textures 与 conformance2/textures）。
# 模块号是 D3D11 后端的：WebGL 经 ANGLE 走 D3D11，没有 D3D12 一列。
# 路径规则第一条命中即定；Select 取 all、none 或组名通配的列表，Reason 由选组计划原样输出（英文）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  GroupRules = @(
    # 纹理、renderbuffer 与回读：格式与拷贝落在 D3D 资源层与 D3D11 的格式转换
    @{ Match = '*/textures'; Modules = @('D3D-RES', 'D11-FL') }
    @{ Match = '*/renderbuffers'; Modules = @('D3D-RES', 'D11-FL') }
    @{ Match = '*/reading'; Modules = @('D3D-RES', 'D11-FL') }
    @{ Match = 'conformance2/samplers'; Modules = @('D3D-RES', 'D11-FL') }
    # 着色语言与程序的编译、链接、uniform
    @{ Match = '*/glsl'; Modules = @('D3D-SHD') }
    @{ Match = 'conformance2/glsl3'; Modules = @('D3D-SHD') }
    @{ Match = 'conformance/ogles'; Modules = @('D3D-SHD') }
    @{ Match = '*/uniforms'; Modules = @('D3D-SHD') }
    @{ Match = '*/programs'; Modules = @('D3D-SHD') }
    # 绘制、顶点与状态
    @{ Match = '*/rendering'; Modules = @('D3D-PIPE', 'D3D-GAL') }
    @{ Match = '*/attribs'; Modules = @('D3D-PIPE', 'D3D-GAL') }
    @{ Match = '*/buffers'; Modules = @('D3D-PIPE', 'D3D-GAL') }
    @{ Match = '*/state'; Modules = @('D3D-PIPE', 'D3D-GAL') }
    @{ Match = 'conformance2/vertex_arrays'; Modules = @('D3D-PIPE', 'D3D-GAL') }
    @{ Match = 'conformance2/transform_feedback'; Modules = @('D3D-GSSO') }
    @{ Match = 'conformance2/query'; Modules = @('D3D-PIPE') }
    @{ Match = 'conformance2/sync'; Modules = @('D3D-PIPE') }
    # 画布、上下文与合成
    @{ Match = '*/canvas'; Modules = @('D3D-PRES', 'D3D-LOAD') }
    @{ Match = '*/context'; Modules = @('D3D-PRES', 'D3D-LOAD') }
    @{ Match = '*/offscreencanvas'; Modules = @('D3D-PRES', 'D3D-LOAD') }
    # deqp 的功能测试跨着色、管线与资源三块
    @{ Match = 'deqp/*'; Modules = @('D3D-SHD', 'D3D-PIPE', 'D3D-RES') }
    # 其余：GL 状态机与出错路径，落在 D3D 的通用适配层
    @{ Match = '*'; Modules = @('D3D-GAL') }
  )
  ModulesAll = @('KMD', 'UMC')
  PathRules = @(
    # 上游自带的主机单测：不跑一致性测试
    @{ Match = '^src/.*/tests/'; Select = 'none'; Reason = 'host unit test only' }
    # D3D10 UMD 前端与 Panfrost 的 gallium 驱动是本项目的主要代码，改这些跑全部组
    @{ Match = '^src/gallium/(frontends/d3d10umd|drivers/panfrost)/'; Select = 'all'; Reason = 'driver code' }
    # 与测试结果相关的公共层：管线、编译、工具与内核驱动接口
    @{ Match = '^(src/panfrost/(lib|compiler|libpan|genxml|shared)/|src/compiler/|src/util/|src/gallium/auxiliary/|driver/|subprojects/)'; Select = 'all'; Reason = 'shared code' }
    # 运行器与驱动页改动：只跑上下文相关的一组，确认页面还能建出上下文
    @{ Match = '(^|/)tools/webcts/'; Select = @('conformance/context'); Reason = 'runner change' }
  )
  PathDefault = @{ Select = 'none'; Reason = 'outside WebGL' }
}
