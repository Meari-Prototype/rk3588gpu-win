# glcts-groups.psd1：KHR-GL 的组到模块的规则，以及按改动路径选组的规则，供 run-glcts.ps1 组出组表交给 tools\lib\test-select.ps1。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 组是用例名的第二段（KHR-GL33.transform_feedback.… 的组是 transform_feedback），运行时从 mustpass 清单算出来，
# 因此本文件只写规则、不列组名。组的模块由 GroupRules 第一条命中的规则给出，每组另加 GL-ZINK（GL 走 zink 建在 PanVK 上）。
# 分得开的是几何、光栅化、稀疏与计算这几类在 Vulkan 一侧有独立中模块的组；其余组都落到 PanVK 的命令与着色器上，
# 按文件细分到组没有可靠依据，所以缺省算 VK-CMD。
#
# PathRules 的 Match 匹配从仓库根目录算起、反斜杠已换成 / 的路径；Select 取 all、none 或组名（也接受组名通配）。
# 判定取第一条命中的规则：先排除单元测试，再看 OpenGL 与 Vulkan 驱动、共享代码、本套运行器，其余不算 OpenGL 的改动。
@{
  GroupRules = @(
    @{ Match = @('transform_feedback*', 'separable_programs_tf', 'geometry_shader', 'tessellation_shader',
        'pipeline_statistics_query_tests_ARB'); Modules = @('VK-GTS') }
    @{ Match = @('clip_distance', 'cull_distance', 'clip_control*', 'viewport_array', 'polygon_offset_clamp',
        'shader_viewport_layer_array', 'frag_coord_conventions', 'primitive_restart', 'nearest_edge'); Modules = @('VK-RAST') }
    @{ Match = @('sparse_*'); Modules = @('VK-DEV') }
    @{ Match = @('compute_shader', 'shader_storage_buffer_object', 'shader_image_*', 'shader_atomic_*', 'bind_image_texture',
        'texture_barrier*', 'indirect_parameters_tests', 'draw_indirect*', 'conditional_render_inverted'); Modules = @('VK-CMD') }
    @{ Match = @('gl_spirv', 'spirv_extensions'); Modules = @() }
    @{ Match = @('*'); Modules = @('VK-CMD') }
  )
  ModulesAll = @('KMD', 'UMC')
  PathRules = @(
    @{ Match = '^src/.*/tests/'; Select = 'none'; Reason = 'host unit test only' }
    @{ Match = '^src/gallium/(drivers/zink|frontends/wgl|targets/wgl)/'; Select = 'all'; Reason = 'OpenGL driver' }
    @{ Match = '^src/(panfrost/vulkan|vulkan)/'; Select = 'all'; Reason = 'Vulkan driver' }
    @{ Match = '^(src/panfrost/(lib|compiler|libpan|genxml|shared)/|src/compiler/|src/util/|src/gallium/auxiliary/|driver/|subprojects/)'; Select = 'all'; Reason = 'shared code' }
    @{ Match = '(^|/)tools/cts/'; Select = @('info'); Reason = 'runner change' }
  )
  PathDefault = @{ Select = 'none'; Reason = 'outside OpenGL' }
}
