/* 生成命令（在 mesa 源码树根运行）：python <gpu-win 仓库>\mesa\tests\glprobe\gen_glprobe_reqs.py --version-src src/mesa/main/version.c --extensions-table src/mesa/main/extensions_table.h；输入相对路径：src/mesa/main/version.c、src/mesa/main/extensions_table.h。不手工修改。 */
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
/*
 * 本文件由上面的命令从 mesa 的 compute_version（OpenGL 4.0～4.6）与
 * extensions_table.h 生成。每个版本列出该级新增的条件；ver_4_N 上累加的
 * 上一级由 glprobe_evaluate 按级顺序处理。扩展位换成该位对应的全部 GL 扩展串名，
 * 任意一个出现在 GL_EXTENSIONS 里即算满足。
 */
#ifndef GLPROBE_REQS_H
#define GLPROBE_REQS_H

#include "glprobe_core.h"

/* 版本判定覆盖的级，升序。 */
static const int glp_levels[] = {40, 41, 42, 43, 44, 45, 46};

/* 扩展位对应的 GL 扩展串名，第一位是该位自己的名字。 */
static const char *const glp_names_ARB_draw_buffers_blend[] = {"GL_ARB_draw_buffers_blend", "GL_AMD_draw_buffers_blend", "GL_EXT_draw_buffers_indexed", "GL_OES_draw_buffers_indexed"};
static const char *const glp_names_ARB_draw_indirect[] = {"GL_ARB_draw_indirect", "GL_AMD_multi_draw_indirect", "GL_ARB_multi_draw_indirect", "GL_EXT_multi_draw_indirect"};
static const char *const glp_names_ARB_gpu_shader5[] = {"GL_ARB_gpu_shader5", "GL_EXT_gpu_shader5", "GL_OES_gpu_shader5"};
static const char *const glp_names_ARB_gpu_shader_fp64[] = {"GL_ARB_gpu_shader_fp64"};
static const char *const glp_names_ARB_sample_shading[] = {"GL_ARB_sample_shading"};
static const char *const glp_names_ARB_tessellation_shader[] = {"GL_ARB_tessellation_shader", "GL_EXT_tessellation_point_size", "GL_EXT_tessellation_shader", "GL_OES_tessellation_point_size", "GL_OES_tessellation_shader"};
static const char *const glp_names_ARB_texture_buffer_object_rgb32[] = {"GL_ARB_texture_buffer_object_rgb32"};
static const char *const glp_names_ARB_texture_cube_map_array[] = {"GL_ARB_texture_cube_map_array"};
static const char *const glp_names_ARB_texture_query_lod[] = {"GL_ARB_texture_query_lod", "GL_EXT_texture_query_lod"};
static const char *const glp_names_ARB_transform_feedback2[] = {"GL_ARB_transform_feedback2"};
static const char *const glp_names_ARB_transform_feedback3[] = {"GL_ARB_transform_feedback3"};
static const char *const glp_names_ARB_ES2_compatibility[] = {"GL_ARB_ES2_compatibility"};
static const char *const glp_names_ARB_shader_precision[] = {"GL_ARB_shader_precision"};
static const char *const glp_names_ARB_vertex_attrib_64bit[] = {"GL_ARB_vertex_attrib_64bit", "GL_EXT_vertex_attrib_64bit"};
static const char *const glp_names_ARB_viewport_array[] = {"GL_ARB_viewport_array"};
static const char *const glp_names_ARB_base_instance[] = {"GL_ARB_base_instance", "GL_EXT_base_instance"};
static const char *const glp_names_ARB_conservative_depth[] = {"GL_ARB_conservative_depth", "GL_AMD_conservative_depth", "GL_EXT_conservative_depth"};
static const char *const glp_names_ARB_internalformat_query[] = {"GL_ARB_internalformat_query"};
static const char *const glp_names_ARB_shader_atomic_counters[] = {"GL_ARB_shader_atomic_counters"};
static const char *const glp_names_ARB_shader_image_load_store[] = {"GL_ARB_shader_image_load_store"};
static const char *const glp_names_ARB_shading_language_420pack[] = {"GL_ARB_shading_language_420pack"};
static const char *const glp_names_ARB_shading_language_packing[] = {"GL_ARB_shading_language_packing"};
static const char *const glp_names_ARB_texture_compression_bptc[] = {"GL_ARB_texture_compression_bptc", "GL_EXT_texture_compression_bptc"};
static const char *const glp_names_ARB_transform_feedback_instanced[] = {"GL_ARB_transform_feedback_instanced"};
static const char *const glp_names_ARB_ES3_compatibility[] = {"GL_ARB_ES3_compatibility"};
static const char *const glp_names_ARB_arrays_of_arrays[] = {"GL_ARB_arrays_of_arrays"};
static const char *const glp_names_ARB_compute_shader[] = {"GL_ARB_compute_shader"};
static const char *const glp_names_ARB_copy_image[] = {"GL_ARB_copy_image"};
static const char *const glp_names_ARB_explicit_uniform_location[] = {"GL_ARB_explicit_uniform_location"};
static const char *const glp_names_ARB_fragment_layer_viewport[] = {"GL_ARB_fragment_layer_viewport"};
static const char *const glp_names_ARB_framebuffer_no_attachments[] = {"GL_ARB_framebuffer_no_attachments"};
static const char *const glp_names_ARB_internalformat_query2[] = {"GL_ARB_internalformat_query2"};
static const char *const glp_names_ARB_robust_buffer_access_behavior[] = {"GL_ARB_robust_buffer_access_behavior", "GL_KHR_robust_buffer_access_behavior"};
static const char *const glp_names_ARB_shader_image_size[] = {"GL_ARB_shader_image_size"};
static const char *const glp_names_ARB_shader_storage_buffer_object[] = {"GL_ARB_shader_storage_buffer_object"};
static const char *const glp_names_ARB_stencil_texturing[] = {"GL_ARB_stencil_texturing"};
static const char *const glp_names_ARB_texture_buffer_range[] = {"GL_ARB_texture_buffer_range"};
static const char *const glp_names_ARB_texture_query_levels[] = {"GL_ARB_texture_query_levels"};
static const char *const glp_names_ARB_texture_view[] = {"GL_ARB_texture_view"};
static const char *const glp_names_ARB_buffer_storage[] = {"GL_ARB_buffer_storage", "GL_EXT_buffer_storage"};
static const char *const glp_names_ARB_enhanced_layouts[] = {"GL_ARB_enhanced_layouts"};
static const char *const glp_names_ARB_query_buffer_object[] = {"GL_ARB_query_buffer_object", "GL_AMD_query_buffer_object"};
static const char *const glp_names_ARB_texture_mirror_clamp_to_edge[] = {"GL_ARB_texture_mirror_clamp_to_edge", "GL_EXT_texture_mirror_clamp_to_edge"};
static const char *const glp_names_ARB_texture_stencil8[] = {"GL_ARB_texture_stencil8", "GL_OES_texture_stencil8"};
static const char *const glp_names_ARB_vertex_type_10f_11f_11f_rev[] = {"GL_ARB_vertex_type_10f_11f_11f_rev"};
static const char *const glp_names_ARB_ES3_1_compatibility[] = {"GL_ARB_ES3_1_compatibility"};
static const char *const glp_names_ARB_clip_control[] = {"GL_ARB_clip_control", "GL_EXT_clip_control"};
static const char *const glp_names_ARB_conditional_render_inverted[] = {"GL_ARB_conditional_render_inverted"};
static const char *const glp_names_ARB_cull_distance[] = {"GL_ARB_cull_distance", "GL_EXT_clip_cull_distance"};
static const char *const glp_names_ARB_derivative_control[] = {"GL_ARB_derivative_control"};
static const char *const glp_names_ARB_shader_texture_image_samples[] = {"GL_ARB_shader_texture_image_samples"};
static const char *const glp_names_NV_texture_barrier[] = {"GL_NV_texture_barrier", "GL_ARB_texture_barrier"};
static const char *const glp_names_ARB_gl_spirv[] = {"GL_ARB_gl_spirv"};
static const char *const glp_names_ARB_spirv_extensions[] = {"GL_ARB_spirv_extensions"};
static const char *const glp_names_ARB_indirect_parameters[] = {"GL_ARB_indirect_parameters"};
static const char *const glp_names_ARB_polygon_offset_clamp[] = {"GL_ARB_polygon_offset_clamp", "GL_EXT_polygon_offset_clamp"};
static const char *const glp_names_ARB_shader_atomic_counter_ops[] = {"GL_ARB_shader_atomic_counter_ops"};
static const char *const glp_names_ARB_shader_draw_parameters[] = {"GL_ARB_shader_draw_parameters"};
static const char *const glp_names_ARB_shader_group_vote[] = {"GL_ARB_shader_group_vote", "GL_EXT_shader_group_vote"};
static const char *const glp_names_ARB_texture_filter_anisotropic[] = {"GL_ARB_texture_filter_anisotropic"};
static const char *const glp_names_ARB_transform_feedback_overflow_query[] = {"GL_ARB_transform_feedback_overflow_query"};

/* 各级的扩展条件。 */
static const glprobe_ext_req glp_ext_reqs[] = {
   {40, glp_names_ARB_draw_buffers_blend, 4}, /* ARB_draw_buffers_blend */
   {40, glp_names_ARB_draw_indirect, 4}, /* ARB_draw_indirect */
   {40, glp_names_ARB_gpu_shader5, 3}, /* ARB_gpu_shader5 */
   {40, glp_names_ARB_gpu_shader_fp64, 1}, /* ARB_gpu_shader_fp64 */
   {40, glp_names_ARB_sample_shading, 1}, /* ARB_sample_shading */
   {40, glp_names_ARB_tessellation_shader, 5}, /* ARB_tessellation_shader */
   {40, glp_names_ARB_texture_buffer_object_rgb32, 1}, /* ARB_texture_buffer_object_rgb32 */
   {40, glp_names_ARB_texture_cube_map_array, 1}, /* ARB_texture_cube_map_array */
   {40, glp_names_ARB_texture_query_lod, 2}, /* ARB_texture_query_lod */
   {40, glp_names_ARB_transform_feedback2, 1}, /* ARB_transform_feedback2 */
   {40, glp_names_ARB_transform_feedback3, 1}, /* ARB_transform_feedback3 */
   {41, glp_names_ARB_ES2_compatibility, 1}, /* ARB_ES2_compatibility */
   {41, glp_names_ARB_shader_precision, 1}, /* ARB_shader_precision */
   {41, glp_names_ARB_vertex_attrib_64bit, 2}, /* ARB_vertex_attrib_64bit */
   {41, glp_names_ARB_viewport_array, 1}, /* ARB_viewport_array */
   {42, glp_names_ARB_base_instance, 2}, /* ARB_base_instance */
   {42, glp_names_ARB_conservative_depth, 3}, /* ARB_conservative_depth */
   {42, glp_names_ARB_internalformat_query, 1}, /* ARB_internalformat_query */
   {42, glp_names_ARB_shader_atomic_counters, 1}, /* ARB_shader_atomic_counters */
   {42, glp_names_ARB_shader_image_load_store, 1}, /* ARB_shader_image_load_store */
   {42, glp_names_ARB_shading_language_420pack, 1}, /* ARB_shading_language_420pack */
   {42, glp_names_ARB_shading_language_packing, 1}, /* ARB_shading_language_packing */
   {42, glp_names_ARB_texture_compression_bptc, 2}, /* ARB_texture_compression_bptc */
   {42, glp_names_ARB_transform_feedback_instanced, 1}, /* ARB_transform_feedback_instanced */
   {43, glp_names_ARB_ES3_compatibility, 1}, /* ARB_ES3_compatibility */
   {43, glp_names_ARB_arrays_of_arrays, 1}, /* ARB_arrays_of_arrays */
   {43, glp_names_ARB_compute_shader, 1}, /* ARB_compute_shader */
   {43, glp_names_ARB_copy_image, 1}, /* ARB_copy_image */
   {43, glp_names_ARB_explicit_uniform_location, 1}, /* ARB_explicit_uniform_location */
   {43, glp_names_ARB_fragment_layer_viewport, 1}, /* ARB_fragment_layer_viewport */
   {43, glp_names_ARB_framebuffer_no_attachments, 1}, /* ARB_framebuffer_no_attachments */
   {43, glp_names_ARB_internalformat_query2, 1}, /* ARB_internalformat_query2 */
   {43, glp_names_ARB_robust_buffer_access_behavior, 2}, /* ARB_robust_buffer_access_behavior */
   {43, glp_names_ARB_shader_image_size, 1}, /* ARB_shader_image_size */
   {43, glp_names_ARB_shader_storage_buffer_object, 1}, /* ARB_shader_storage_buffer_object */
   {43, glp_names_ARB_stencil_texturing, 1}, /* ARB_stencil_texturing */
   {43, glp_names_ARB_texture_buffer_range, 1}, /* ARB_texture_buffer_range */
   {43, glp_names_ARB_texture_query_levels, 1}, /* ARB_texture_query_levels */
   {43, glp_names_ARB_texture_view, 1}, /* ARB_texture_view */
   {44, glp_names_ARB_buffer_storage, 2}, /* ARB_buffer_storage */
   {44, glp_names_ARB_enhanced_layouts, 1}, /* ARB_enhanced_layouts */
   {44, glp_names_ARB_query_buffer_object, 2}, /* ARB_query_buffer_object */
   {44, glp_names_ARB_texture_mirror_clamp_to_edge, 2}, /* ARB_texture_mirror_clamp_to_edge */
   {44, glp_names_ARB_texture_stencil8, 2}, /* ARB_texture_stencil8 */
   {44, glp_names_ARB_vertex_type_10f_11f_11f_rev, 1}, /* ARB_vertex_type_10f_11f_11f_rev */
   {45, glp_names_ARB_ES3_1_compatibility, 1}, /* ARB_ES3_1_compatibility */
   {45, glp_names_ARB_clip_control, 2}, /* ARB_clip_control */
   {45, glp_names_ARB_conditional_render_inverted, 1}, /* ARB_conditional_render_inverted */
   {45, glp_names_ARB_cull_distance, 2}, /* ARB_cull_distance */
   {45, glp_names_ARB_derivative_control, 1}, /* ARB_derivative_control */
   {45, glp_names_ARB_shader_texture_image_samples, 1}, /* ARB_shader_texture_image_samples */
   {45, glp_names_NV_texture_barrier, 2}, /* NV_texture_barrier */
   {46, glp_names_ARB_gl_spirv, 1}, /* ARB_gl_spirv */
   {46, glp_names_ARB_spirv_extensions, 1}, /* ARB_spirv_extensions */
   {46, glp_names_ARB_indirect_parameters, 1}, /* ARB_indirect_parameters */
   {46, glp_names_ARB_polygon_offset_clamp, 2}, /* ARB_polygon_offset_clamp */
   {46, glp_names_ARB_shader_atomic_counter_ops, 1}, /* ARB_shader_atomic_counter_ops */
   {46, glp_names_ARB_shader_draw_parameters, 1}, /* ARB_shader_draw_parameters */
   {46, glp_names_ARB_shader_group_vote, 2}, /* ARB_shader_group_vote */
   {46, glp_names_ARB_texture_filter_anisotropic, 1}, /* ARB_texture_filter_anisotropic */
   {46, glp_names_ARB_transform_feedback_overflow_query, 1}, /* ARB_transform_feedback_overflow_query */
};
#define GLP_EXT_REQ_COUNT ((int)(sizeof(glp_ext_reqs) / sizeof(glp_ext_reqs[0])))

/* 各级的常量条件，need 是下限。 */
static const glprobe_const_req glp_const_reqs[] = {
   {40, GLPROBE_CONST_GLSL_VERSION, 400},
   {41, GLPROBE_CONST_GLSL_VERSION, 410},
   {41, GLPROBE_CONST_MAX_TEXTURE_SIZE, 16384},
   {41, GLPROBE_CONST_MAX_RENDERBUFFER_SIZE, 16384},
   {41, GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS, 15},
   {41, GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS, 12},
   {41, GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS, 2048},
   {42, GLPROBE_CONST_GLSL_VERSION, 420},
   {43, GLPROBE_CONST_GLSL_VERSION, 430},
   {43, GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS, 14},
   {44, GLPROBE_CONST_GLSL_VERSION, 440},
   {44, GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE, 2048},
   {45, GLPROBE_CONST_GLSL_VERSION, 450},
   {46, GLPROBE_CONST_GLSL_VERSION, 460},
};
#define GLP_CONST_REQ_COUNT ((int)(sizeof(glp_const_reqs) / sizeof(glp_const_reqs[0])))
#define GLP_LEVEL_COUNT ((int)(sizeof(glp_levels) / sizeof(glp_levels[0])))

#endif /* GLPROBE_REQS_H */
