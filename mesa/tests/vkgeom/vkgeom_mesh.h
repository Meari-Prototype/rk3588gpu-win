/*
 * gpu-win/mesa/tests/vkgeom/vkgeom_mesh.h：vkgeom 的 -mesh 组（网格着色器的 16 项）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VK-GTS-MESH
 *
 * 用途：先在电脑的 GPU 上把 PanVK 要接的 VK_EXT_mesh_shader 形状运行通，驱动一侧的降低有错时先在
 * 电脑上查出来，判据本身的错误不上板。这一组不参与"不给选择开关时运行的全部组"：网格着色只在
 * 打开了网格着色的驱动上有意义，缺省组因此不含这一组。
 *
 * 每一项一个图形管线（网格段 + 片元段，没有顶点输入），画布 64×64、清屏色 (20,20,30,255)，读回后
 * 逐像素判。期望值按规范里补丁号到颜色的算式推出，不取 PanVK 的输出。位置按像素坐标给，网格段里换算
 * 成 NDC（画布 64×64，y 向下与读回行号一致）。
 *
 * 前 8 项：mesh-tri、mesh-grid、mesh-perprim、mesh-cull、mesh-count、mesh-zero、mesh-lines、mesh-points。
 * 后 8 项：mesh-layer（4 层帧缓冲，每图元写 gl_Layer）、mesh-viewport（4 个视口，每图元写
 * gl_ViewportIndex）、mesh-primid（每图元写 gl_PrimitiveID，片元段读回它）、mesh-clip（0 号裁剪距离取
 * NDC 的 x）、mesh-wg128（工作组 128 个调用经共享内存与 barrier 交换坐标）、mesh-ssbo（顶点位置从
 * 存储缓冲读、颜色取推送常量）、mesh-batch（4096 组、每组一个像素，跨驱动的三批）、mesh-order（组间
 * 按组号、组内按图元号的次序）。
 *
 * 整组要 VK_EXT_mesh_shader 与 meshShader 特性，缺时 16 项都 SKIP 并写原因；各项另按输出顶点数、
 * 图元数、工作组调用数上限与层数、视口数、裁剪距离等能力判，不足时单项 SKIP 并写字段与取值。
 */

#include "mesh_col_spv.h"
#include "mesh_ppcol_spv.h"
#include "mesh_tri_spv.h"
#include "mesh_grid_spv.h"
#include "mesh_perprim_spv.h"
#include "mesh_cull_spv.h"
#include "mesh_count_spv.h"
#include "mesh_zero_spv.h"
#include "mesh_lines_spv.h"
#include "mesh_points_spv.h"
#include "mesh_layer_spv.h"
#include "mesh_viewport_spv.h"
#include "mesh_primid_spv.h"
#include "mesh_primid_fs_spv.h"
#include "mesh_clip_spv.h"
#include "mesh_wg128_spv.h"
#include "mesh_ssbo_spv.h"
#include "mesh_batch_spv.h"
#include "mesh_order_spv.h"

/* 着色器模块的编号：前十六项是网格段，后三项是片元段 */
enum {
   MSH_TRI,
   MSH_GRID,
   MSH_PERPRIM,
   MSH_CULL,
   MSH_COUNT,
   MSH_ZERO,
   MSH_LINES,
   MSH_POINTS,
   MSH_LAYER,
   MSH_VIEWPORT,
   MSH_PRIMID,
   MSH_CLIP,
   MSH_WG128,
   MSH_SSBO,
   MSH_BATCH,
   MSH_ORDER,
   MSH_COL_FS,     /* 每顶点颜色的片元段：除 mesh-perprim 与 mesh-primid 外的十四项都用它 */
   MSH_PPCOL_FS,   /* 每图元颜色的片元段：mesh-perprim 用 */
   MSH_PRIMID_FS,  /* 读 gl_PrimitiveID 的片元段：mesh-primid 用 */
   MSH_NSH
};

static VkShaderModule mesh_sh[MSH_NSH];

/* 十六项的名字：整组 SKIP 时逐项打印，名字与 TEST 行一致 */
static const char *const mesh_names[16] = {
   "mesh-tri",      "mesh-grid", "mesh-perprim", "mesh-cull",  "mesh-count", "mesh-zero",
   "mesh-lines",    "mesh-points", "mesh-layer", "mesh-viewport", "mesh-primid", "mesh-clip",
   "mesh-wg128",    "mesh-ssbo", "mesh-batch",  "mesh-order",
};

static void
mesh_shaders_create(void)
{
   static const struct {
      const uint32_t *code;
      uint32_t words;
   } codes[MSH_NSH] = {
      {mesh_tri_spv, MESH_TRI_SPV_WORDS},
      {mesh_grid_spv, MESH_GRID_SPV_WORDS},
      {mesh_perprim_spv, MESH_PERPRIM_SPV_WORDS},
      {mesh_cull_spv, MESH_CULL_SPV_WORDS},
      {mesh_count_spv, MESH_COUNT_SPV_WORDS},
      {mesh_zero_spv, MESH_ZERO_SPV_WORDS},
      {mesh_lines_spv, MESH_LINES_SPV_WORDS},
      {mesh_points_spv, MESH_POINTS_SPV_WORDS},
      {mesh_layer_spv, MESH_LAYER_SPV_WORDS},
      {mesh_viewport_spv, MESH_VIEWPORT_SPV_WORDS},
      {mesh_primid_spv, MESH_PRIMID_SPV_WORDS},
      {mesh_clip_spv, MESH_CLIP_SPV_WORDS},
      {mesh_wg128_spv, MESH_WG128_SPV_WORDS},
      {mesh_ssbo_spv, MESH_SSBO_SPV_WORDS},
      {mesh_batch_spv, MESH_BATCH_SPV_WORDS},
      {mesh_order_spv, MESH_ORDER_SPV_WORDS},
      {mesh_col_spv, MESH_COL_SPV_WORDS},
      {mesh_ppcol_spv, MESH_PPCOL_SPV_WORDS},
      {mesh_primid_fs_spv, MESH_PRIMID_FS_SPV_WORDS},
   };
   for (int i = 0; i < MSH_NSH; i++) {
      VkShaderModuleCreateInfo ci;
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      ci.codeSize = (size_t)codes[i].words * 4u;
      ci.pCode = codes[i].code;
      VK_TRY(vkCreateShaderModule(g.dev, &ci, NULL, &mesh_sh[i]));
   }
}

static void
mesh_shaders_destroy(void)
{
   for (int i = MSH_NSH - 1; i >= 0; i--) {
      if (mesh_sh[i] != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, mesh_sh[i], NULL);
      mesh_sh[i] = VK_NULL_HANDLE;
   }
}

/* 崩溃行的步骤名：网格组每一项把 g_step 写成"项名: 阶段"，崩溃行据此指到项与阶段。
 * 阶段依次是：
 *   record           开始录制、开渲染通道、绑管线与派发（命令录制在驱动里完成）；
 *   create pipeline  vkCreateGraphicsPipelines（两段的编译在这里）；
 *   submit           结束渲染通道、读回拷贝、vkEndCommandBuffer、vkQueueSubmit 与等 fence；
 *   destroy pipeline vkDestroyPipeline；
 *   readback         按读回图判定。
 * 整组开头与结尾另记 "mesh: create shader modules" 与 "mesh: destroy shader modules"。
 * 缓冲区是静态的，崩溃处理只读不写。 */
static char mesh_step_buf[64];
static const char *mesh_cur_test = "mesh";

static void
mesh_phase(const char *phase)
{
   snprintf(mesh_step_buf, sizeof(mesh_step_buf), "%s: %s", mesh_cur_test, phase);
   g_step = mesh_step_buf;
}

/* 每一项开头调一次：之后的阶段都记在这一项名下 */
static void
mesh_begin(const char *test)
{
   mesh_cur_test = test;
   mesh_phase("record");
}

/* end_render_and_wait 的外包：提交之前记 submit，返回之后记 readback */
static double
mesh_submit_and_wait(int img_index, uint32_t layers, const char *test)
{
   mesh_phase("submit");
   const double ms = end_render_and_wait(img_index, layers, test);
   mesh_phase("readback");
   return ms;
}

static void
mesh_pipeline_destroy(VkPipeline pipe)
{
   mesh_phase("destroy pipeline");
   vkDestroyPipeline(g.dev, pipe, NULL);
   mesh_phase("readback");
}

/* 网格管线：网格段 + 片元段，没有顶点输入。输入装配与顶点输入的描述是空表：规范规定这两项在
 * 含网格段的管线里被忽略，但要给校验层一份合法的结构。视口与裁剪框用动态状态，个数按调用方给的
 * 视口个数声明（mesh-viewport 用 4 个），绘制时用 vkCmdSetViewport 设同数的矩形。管线布局按调用方
 * 给：带存储缓冲与推送常量的项传自己的布局，其余传没有描述符的 g.pl */
static VkPipeline
mesh_pipeline_ex(VkShaderModule ms, VkShaderModule fs, uint32_t viewport_count, VkPipelineLayout layout)
{
   VkPipelineShaderStageCreateInfo st[2];
   memset(st, 0, sizeof(st));
   st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[0].stage = VK_SHADER_STAGE_MESH_BIT_EXT;
   st[0].module = ms;
   st[0].pName = "main";
   st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   st[1].module = fs;
   st[1].pName = "main";

   VkPipelineVertexInputStateCreateInfo vi;
   memset(&vi, 0, sizeof(vi));
   vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

   VkPipelineInputAssemblyStateCreateInfo ia;
   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

   VkPipelineViewportStateCreateInfo vp;
   memset(&vp, 0, sizeof(vp));
   vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vp.viewportCount = viewport_count;
   vp.scissorCount = viewport_count;

   VkPipelineRasterizationStateCreateInfo rs;
   memset(&rs, 0, sizeof(rs));
   rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rs.polygonMode = VK_POLYGON_MODE_FILL;
   rs.cullMode = VK_CULL_MODE_NONE;
   rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   rs.lineWidth = 1.0f;

   VkPipelineMultisampleStateCreateInfo mss;
   memset(&mss, 0, sizeof(mss));
   mss.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   mss.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

   VkPipelineColorBlendAttachmentState cba;
   memset(&cba, 0, sizeof(cba));
   cba.blendEnable = VK_FALSE;
   cba.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
   VkPipelineColorBlendStateCreateInfo cbs;
   memset(&cbs, 0, sizeof(cbs));
   cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cbs.attachmentCount = 1;
   cbs.pAttachments = &cba;

   const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineDynamicStateCreateInfo ds;
   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   ds.dynamicStateCount = 2;
   ds.pDynamicStates = dyn;

   VkGraphicsPipelineCreateInfo pci;
   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pci.stageCount = 2;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pViewportState = &vp;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &mss;
   pci.pColorBlendState = &cbs;
   pci.pDynamicState = &ds;
   pci.layout = layout;
   pci.renderPass = g.rp;
   pci.subpass = 0;
   VkPipeline pipe = VK_NULL_HANDLE;
   mesh_phase("create pipeline");
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &pci, NULL, &pipe));
   mesh_phase("record");
   return pipe;
}

/* 整幅画布、一个视口、没有描述符的布局：前十四项与 mesh-ssbo 之外的后三项都用它 */
static VkPipeline
mesh_pipeline(VkShaderModule ms, VkShaderModule fs)
{
   return mesh_pipeline_ex(ms, fs, 1u, g.pl);
}

/* 一次网格派发：绑管线，按组数派发。调用方先用 begin_render 打开渲染通道 */
static void
mesh_dispatch(VkPipeline pipe, uint32_t gx, uint32_t gy, uint32_t gz)
{
   mesh_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksEXT(g.cmd, gx, gy, gz);
}

/* 一项要的输出上限够不够：顶点数、图元数、工作组调用数逐项判，不足时 SKIP 并写字段与取值 */
static int
mesh_output_ok(const char *test, uint32_t nv, uint32_t np, uint32_t wg)
{
   if (nv > g.mesh_props.maxMeshOutputVertices) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputVertices=%u < %u (this item outputs %u "
                 "vertices)",
                 g.mesh_props.maxMeshOutputVertices, nv, nv);
      return 0;
   }
   if (np > g.mesh_props.maxMeshOutputPrimitives) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputPrimitives=%u < %u (this item outputs %u "
                 "primitives)",
                 g.mesh_props.maxMeshOutputPrimitives, np, np);
      return 0;
   }
   if (wg > g.mesh_props.maxMeshWorkGroupInvocations) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshWorkGroupInvocations=%u < %u (this item uses "
                 "%u invocations)",
                 g.mesh_props.maxMeshWorkGroupInvocations, wg, wg);
      return 0;
   }
   return 1;
}

/* 三项共用一种颜色：填充值是 8 位通道，与读回图逐像素比 */
static void
mesh_color(uint8_t c[4], uint32_t r, uint32_t g_, uint32_t b)
{
   c[0] = (uint8_t)r;
   c[1] = (uint8_t)g_;
   c[2] = (uint8_t)b;
   c[3] = 255;
}

/* 1 组画 16×16 的方块（4 个顶点、2 个三角），每顶点颜色 (40,200,70) */
static void
run_mesh_tri(void)
{
   const char *test = "mesh-tri";
   mesh_begin(test);
   if (!mesh_output_ok(test, 4, 2, 4))
      return;
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh;
   sh_rect(&sh, 8.0f, 8.0f, 24.0f, 24.0f, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_TRI], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* DispatchMesh(4,2,3)，组 (x,y,z) 画第 x + 4y + 8z 个 8×8 格，颜色 (40+50x, 40+100y, 40+70z) */
static void
run_mesh_grid(void)
{
   const char *test = "mesh-grid";
   mesh_begin(test);
   if (!mesh_output_ok(test, 4, 2, 4))
      return;
   shape_t sh[24];
   uint8_t cols[24][4];
   for (uint32_t i = 0; i < 24; i++) {
      const uint32_t wgx = i % 4u, wgy = (i % 8u) / 4u, wgz = i / 8u;
      const float x0 = (float)((i % 8u) * 8u), y0 = (float)((i / 8u) * 8u);
      mesh_color(cols[i], 40u + 50u * wgx, 40u + 100u * wgy, 40u + 70u * wgz);
      sh_rect(&sh[i], x0, y0, x0 + 8.0f, y0 + 8.0f, cols[i]);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_GRID], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 4, 2, 3);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 24), ms);
}

/* 两个三角共用对角线 0-2，每图元颜色：图元 0 (200,40,40)、图元 1 (40,40,200) */
static void
run_mesh_perprim(void)
{
   const char *test = "mesh-perprim";
   mesh_begin(test);
   if (!mesh_output_ok(test, 4, 2, 4))
      return;
   uint8_t red[4], blue[4];
   mesh_color(red, 200, 40, 40);
   mesh_color(blue, 40, 40, 200);
   shape_t sh[2];
   sh_tri(&sh[0], 8.0f, 8.0f, 24.0f, 8.0f, 24.0f, 24.0f, red);
   sh_tri(&sh[1], 8.0f, 8.0f, 24.0f, 24.0f, 8.0f, 24.0f, blue);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_PERPRIM], mesh_sh[MSH_PPCOL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2), ms);
}

/* 4 个方块 8 个三角，图元 2、3 与 6、7（第 2、4 个方块）的剔除位为 true */
static void
run_mesh_cull(void)
{
   const char *test = "mesh-cull";
   mesh_begin(test);
   if (!mesh_output_ok(test, 16, 8, 16))
      return;
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh[2];
   sh_rect(&sh[0], 2.0f, 24.0f, 14.0f, 36.0f, col);
   sh_rect(&sh[1], 34.0f, 24.0f, 46.0f, 36.0f, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_CULL], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2), ms);
}

/* 先画一次 mesh-grid 填满输出槽，清屏后再画 SetMeshOutputsEXT(12,6) 的三个方块。
 * 两遍都在同一条命令缓冲里：第二遍只按数量画 6 个三角，槽里余下位置的旧数据不许画出来 */
static void
run_mesh_count(void)
{
   const char *test = "mesh-count";
   mesh_begin(test);
   if (!mesh_output_ok(test, 12, 16, 12))
      return;
   uint8_t col[4];
   mesh_color(col, 240, 60, 160);
   shape_t sh[3];
   for (uint32_t i = 0; i < 3; i++)
      sh_rect(&sh[i], (float)(8u * i), 8.0f, (float)(8u * i + 8u), 16.0f, col);

   const VkPipeline p_grid = mesh_pipeline(mesh_sh[MSH_GRID], mesh_sh[MSH_COL_FS]);
   const VkPipeline p_count = mesh_pipeline(mesh_sh[MSH_COUNT], mesh_sh[MSH_COL_FS]);
   begin_recording();
   begin_pass(FB_SINGLE);
   mesh_dispatch(p_grid, 4, 2, 3);
   vkCmdEndRenderPass(g.cmd);
   /* 第二遍用同一个帧缓冲、同一个渲染通道，LOAD_OP_CLEAR 再清一次屏 */
   begin_pass(FB_SINGLE);
   mesh_dispatch(p_count, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(p_count);
   mesh_pipeline_destroy(p_grid);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 3), ms);
}

/* 派发 8 组，奇数号组输出 0 个顶点与 0 个图元：只有第 0、2、4、6 格有颜色 */
static void
run_mesh_zero(void)
{
   const char *test = "mesh-zero";
   mesh_begin(test);
   if (!mesh_output_ok(test, 4, 2, 4))
      return;
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh[4];
   for (uint32_t i = 0; i < 4; i++) {
      const float x0 = (float)(16u * i);
      sh_rect(&sh[i], x0, 8.0f, x0 + 8.0f, 16.0f, col);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_ZERO], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 8, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4), ms);
}

/* 4 条 1 像素宽的水平线，端点取在像素中心：逐行判"该行有颜色、上下两行为清屏色" */
static void
run_mesh_lines(void)
{
   const char *test = "mesh-lines";
   mesh_begin(test);
   if (!mesh_output_ok(test, 8, 4, 8))
      return;
   uint8_t col[4], clear[4];
   mesh_color(col, 200, 200, 40);
   mesh_color(clear, CLEAR_RGBA[0], CLEAR_RGBA[1], CLEAR_RGBA[2]);
   /* 线所在的 3 行不逐像素判（线宽与覆盖规则属光栅化）：用清屏色的小矩形把这三行排除，
    * 矩形边界 1 像素内的点同样不判，所以整块都不判 */
   shape_t sh[4];
   for (uint32_t i = 0; i < 4; i++) {
      const float y = 10.5f + 10.0f * (float)i;
      /* 矩形只有 2 像素高（y 上下各 1 像素）：边界 1 像素内的点都不判，内部的点也不存在 */
      sh_rect(&sh[i], 7.0f, y - 1.0f, 57.0f, y + 1.0f, clear);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_LINES], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   uint32_t bad = verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4);
   for (uint32_t i = 0; i < 4; i++)
      bad += verify_line(test, (const uint8_t *)g.map[BUF_READBACK], 8.0f, 56.0f, 10.5f + 10.0f * (float)i, col);
   report(test, bad, ms);
}

/* 8 个点、gl_PointSize = 4，中心在像素边界上：每个点覆盖 4×4 的方块 */
static void
run_mesh_points(void)
{
   const char *test = "mesh-points";
   mesh_begin(test);
   if (!mesh_output_ok(test, 8, 8, 8))
      return;
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh[8];
   for (uint32_t i = 0; i < 8; i++) {
      const float cx = 8.0f + 16.0f * (float)(i % 4u);
      const float cy = i < 4u ? 8.0f : 40.0f;
      sh_rect(&sh[i], cx - 2.0f, cy - 2.0f, cx + 2.0f, cy + 2.0f, col);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_POINTS], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 8), ms);
}

/* 4 层帧缓冲：1 组画 4 个全画布方块，每图元写 gl_Layer = 图元号 / 2，每层一种颜色 */
static void
run_mesh_layer(void)
{
   const char *test = "mesh-layer";
   mesh_begin(test);
   if (!mesh_output_ok(test, 16, 8, 16))
      return;
   if (!g.layer_feat) {
      skip_testf(test,
                 "VkPhysicalDeviceVulkan12Features.shaderOutputLayer=%s: the mesh shader writes gl_Layer",
                 g.layer_feat ? "true" : "false");
      return;
   }
   if (g.max_fb_layers < LAYERS) {
      skip_testf(test, "VkPhysicalDeviceLimits.maxFramebufferLayers=%u < %u (this item uses %u layers)",
                 g.max_fb_layers, LAYERS, LAYERS);
      return;
   }
   if (g.mesh_props.maxMeshOutputLayers < LAYERS) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputLayers=%u < %u (this item writes layer %u)",
                 g.mesh_props.maxMeshOutputLayers, LAYERS, LAYERS - 1u);
      return;
   }
   uint8_t cols[LAYERS][4];
   mesh_color(cols[0], 200, 40, 40);
   mesh_color(cols[1], 40, 200, 40);
   mesh_color(cols[2], 40, 40, 200);
   mesh_color(cols[3], 200, 200, 40);

   begin_render(FB_LAYERED);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_LAYER], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_LAYERED, LAYERS, test);
   mesh_pipeline_destroy(pipe);

   /* 每层整幅是该层的颜色：形状取整幅画布，边界 1 像素不判 */
   uint32_t bad = 0;
   for (uint32_t l = 0; l < LAYERS; l++) {
      shape_t sh;
      sh_rect(&sh, 0.0f, 0.0f, (float)CANVAS, (float)CANVAS, cols[l]);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK] + (size_t)l * CANVAS * CANVAS * 4u;
      char name[32];
      snprintf(name, sizeof(name), "mesh-layer[%u]", l);
      bad += verify_image(name, img, &sh, 1);
   }
   report(test, bad, ms);
}

/* 4 个视口各占画布一角：1 组画 4 个方块（在各自的视口里铺满），每图元写 gl_ViewportIndex = 图元号 / 2 */
static void
run_mesh_viewport(void)
{
   const char *test = "mesh-viewport";
   mesh_begin(test);
   if (!mesh_output_ok(test, 16, 8, 16))
      return;
   if (!g.vp_index_feat) {
      skip_testf(test,
                 "VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex=%s: the mesh shader writes "
                 "gl_ViewportIndex",
                 g.vp_index_feat ? "true" : "false");
      return;
   }
   if (!g.feat.multiViewport || g.max_viewports < 4u) {
      skip_testf(test, "VkPhysicalDeviceFeatures.multiViewport=%s, VkPhysicalDeviceLimits.maxViewports=%u "
                       "(this item uses 4 viewports)",
                 g.feat.multiViewport ? "true" : "false", g.max_viewports);
      return;
   }
   uint8_t cols[4][4];
   mesh_color(cols[0], 200, 40, 40);
   mesh_color(cols[1], 40, 200, 40);
   mesh_color(cols[2], 40, 40, 200);
   mesh_color(cols[3], 200, 200, 40);
   VkViewport vps[4];
   VkRect2D scs[4];
   shape_t sh[4];
   for (uint32_t k = 0; k < 4u; k++) {
      const float x = (float)((k % 2u) * 32u), y = (float)((k / 2u) * 32u);
      const VkViewport vp = {x, y, 32.0f, 32.0f, 0.0f, 1.0f};
      const VkRect2D sc = {{(int32_t)x, (int32_t)y}, {32u, 32u}};
      vps[k] = vp;
      scs[k] = sc;
      sh_rect(&sh[k], x, y, x + 32.0f, y + 32.0f, cols[k]);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline_ex(mesh_sh[MSH_VIEWPORT], mesh_sh[MSH_COL_FS], 4u, g.pl);
   /* 视口与裁剪框的个数要跟绑的管线一致：管线声明了 4 个，这里就设 4 个 */
   vkCmdSetViewport(g.cmd, 0, 4u, vps);
   vkCmdSetScissor(g.cmd, 0, 4u, scs);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4), ms);
}

/* 8 个方块、16 个图元，每图元写 gl_PrimitiveID = 100 + 图元号；片元段输出 (图元号) × 12 + 40 的红色分量 */
static void
run_mesh_primid(void)
{
   const char *test = "mesh-primid";
   mesh_begin(test);
   if (!mesh_output_ok(test, 32, 16, 32))
      return;
   shape_t sh[16];
   uint8_t cols[16][4];
   for (uint32_t b = 0; b < 8u; b++) {
      const float x0 = (float)(8u + 12u * (b % 4u)), y0 = (float)(8u + 12u * (b / 4u));
      const uint32_t p0 = 2u * b, p1 = p0 + 1u;
      /* 两个三角各一个红色分量：图元 (2b) × 12 + 40 与 (2b+1) × 12 + 40 */
      mesh_color(cols[p0], p0 * 12u + 40u, 0, 0);
      mesh_color(cols[p1], p1 * 12u + 40u, 0, 0);
      sh_tri(&sh[p0], x0, y0, x0 + 12.0f, y0, x0 + 12.0f, y0 + 12.0f, cols[p0]);
      sh_tri(&sh[p1], x0, y0, x0 + 12.0f, y0 + 12.0f, x0, y0 + 12.0f, cols[p1]);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_PRIMID], mesh_sh[MSH_PRIMID_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 16), ms);
}

/* 全画布方块，0 号裁剪距离取 NDC 的 x：左半幅是清屏色，右半幅有颜色 */
static void
run_mesh_clip(void)
{
   const char *test = "mesh-clip";
   mesh_begin(test);
   if (!mesh_output_ok(test, 4, 2, 4))
      return;
   if (!g.feat.shaderClipDistance) {
      skip_testf(test,
                 "VkPhysicalDeviceFeatures.shaderClipDistance=%s: the mesh shader writes gl_ClipDistance",
                 g.feat.shaderClipDistance ? "true" : "false");
      return;
   }
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh;
   sh_rect(&sh, 32.0f, 0.0f, (float)CANVAS, (float)CANVAS, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_CLIP], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 工作组 128 个调用：每个调用经共享内存与 barrier 读相邻调用的坐标，128 个顶点组成 32 个 8×8 方格 */
static void
run_mesh_wg128(void)
{
   const char *test = "mesh-wg128";
   mesh_begin(test);
   if (!mesh_output_ok(test, 128, 64, 128))
      return;
   if (g.mesh_props.maxMeshWorkGroupSize[0] < 128u) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshWorkGroupSize=(%u,%u,%u) < (128,1,1)",
                 g.mesh_props.maxMeshWorkGroupSize[0], g.mesh_props.maxMeshWorkGroupSize[1],
                 g.mesh_props.maxMeshWorkGroupSize[2]);
      return;
   }
   uint8_t col[4];
   mesh_color(col, 40, 200, 70);
   shape_t sh[32];
   for (uint32_t c = 0; c < 32u; c++) {
      const float x0 = 8.0f * (float)(c % 8u), y0 = 8.0f + 8.0f * (float)(c / 8u);
      sh_rect(&sh[c], x0, y0, x0 + 8.0f, y0 + 8.0f, col);
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_WG128], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 32), ms);
}

/* mesh-ssbo 的存储缓冲与描述符：16 个 vec2 的顶点位置，整组建一次、用完销毁 */
static VkBuffer mesh_ssbo_buf;
static VkDeviceMemory mesh_ssbo_mem;
static void *mesh_ssbo_map;
static VkDescriptorSetLayout mesh_ssbo_dsl;
static VkDescriptorPool mesh_ssbo_pool;
static VkDescriptorSet mesh_ssbo_set;
static VkPipelineLayout mesh_ssbo_pl;

/* 4 个 8×8 方块的 16 个顶点位置：方块 b 在 x[8+16b, 16+16b)、y[24,32) */
static void
mesh_ssbo_create(void)
{
   static const float corner[4][2] = {{0.0f, 0.0f}, {8.0f, 0.0f}, {8.0f, 8.0f}, {0.0f, 8.0f}};
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = 16u * 2u * sizeof(float);
   bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &mesh_ssbo_buf));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, mesh_ssbo_buf, &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the mesh storage buffer");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &mesh_ssbo_mem));
   VK_TRY(vkBindBufferMemory(g.dev, mesh_ssbo_buf, mesh_ssbo_mem, 0));
   VK_TRY(vkMapMemory(g.dev, mesh_ssbo_mem, 0, VK_WHOLE_SIZE, 0, &mesh_ssbo_map));
   float *pos = (float *)mesh_ssbo_map;
   for (uint32_t b = 0; b < 4u; b++) {
      for (uint32_t k = 0; k < 4u; k++) {
         pos[(4u * b + k) * 2u + 0u] = 8.0f + 16.0f * (float)b + corner[k][0];
         pos[(4u * b + k) * 2u + 1u] = 24.0f + corner[k][1];
      }
   }
   VkMappedMemoryRange mr;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = mesh_ssbo_mem;
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkFlushMappedMemoryRanges(g.dev, 1, &mr));

   VkDescriptorSetLayoutBinding b;
   memset(&b, 0, sizeof(b));
   b.binding = 0;
   b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   b.descriptorCount = 1;
   b.stageFlags = VK_SHADER_STAGE_MESH_BIT_EXT;
   VkDescriptorSetLayoutCreateInfo dlci;
   memset(&dlci, 0, sizeof(dlci));
   dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   dlci.bindingCount = 1;
   dlci.pBindings = &b;
   VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &mesh_ssbo_dsl));

   VkDescriptorPoolSize ps;
   memset(&ps, 0, sizeof(ps));
   ps.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   ps.descriptorCount = 1;
   VkDescriptorPoolCreateInfo dpci;
   memset(&dpci, 0, sizeof(dpci));
   dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpci.maxSets = 1;
   dpci.poolSizeCount = 1;
   dpci.pPoolSizes = &ps;
   VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &mesh_ssbo_pool));

   VkDescriptorSetAllocateInfo dsai;
   memset(&dsai, 0, sizeof(dsai));
   dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   dsai.descriptorPool = mesh_ssbo_pool;
   dsai.descriptorSetCount = 1;
   dsai.pSetLayouts = &mesh_ssbo_dsl;
   VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &mesh_ssbo_set));

   VkDescriptorBufferInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.buffer = mesh_ssbo_buf;
   bi.range = VK_WHOLE_SIZE;
   VkWriteDescriptorSet w;
   memset(&w, 0, sizeof(w));
   w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   w.dstSet = mesh_ssbo_set;
   w.dstBinding = 0;
   w.descriptorCount = 1;
   w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   w.pBufferInfo = &bi;
   vkUpdateDescriptorSets(g.dev, 1, &w, 0, NULL);

   VkPushConstantRange pr;
   memset(&pr, 0, sizeof(pr));
   pr.stageFlags = VK_SHADER_STAGE_MESH_BIT_EXT;
   pr.offset = 0;
   pr.size = 16u;
   VkPipelineLayoutCreateInfo plci;
   memset(&plci, 0, sizeof(plci));
   plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   plci.setLayoutCount = 1;
   plci.pSetLayouts = &mesh_ssbo_dsl;
   plci.pushConstantRangeCount = 1;
   plci.pPushConstantRanges = &pr;
   VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &mesh_ssbo_pl));
}

static void
mesh_ssbo_destroy(void)
{
   if (mesh_ssbo_pl != VK_NULL_HANDLE)
      vkDestroyPipelineLayout(g.dev, mesh_ssbo_pl, NULL);
   if (mesh_ssbo_pool != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(g.dev, mesh_ssbo_pool, NULL);
   if (mesh_ssbo_dsl != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(g.dev, mesh_ssbo_dsl, NULL);
   if (mesh_ssbo_map != NULL) {
      vkUnmapMemory(g.dev, mesh_ssbo_mem);
      mesh_ssbo_map = NULL;
   }
   if (mesh_ssbo_buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, mesh_ssbo_buf, NULL);
   if (mesh_ssbo_mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, mesh_ssbo_mem, NULL);
   mesh_ssbo_pl = VK_NULL_HANDLE;
   mesh_ssbo_pool = VK_NULL_HANDLE;
   mesh_ssbo_dsl = VK_NULL_HANDLE;
   mesh_ssbo_set = VK_NULL_HANDLE;
   mesh_ssbo_buf = VK_NULL_HANDLE;
   mesh_ssbo_mem = VK_NULL_HANDLE;
}

/* 1 组：顶点位置从存储缓冲读（4 个方块的 16 个顶点），颜色取推送常量 (60,180,220) */
static void
run_mesh_ssbo(void)
{
   const char *test = "mesh-ssbo";
   mesh_begin(test);
   if (!mesh_output_ok(test, 16, 8, 16))
      return;
   uint8_t col[4];
   mesh_color(col, 60, 180, 220);
   shape_t sh[4];
   for (uint32_t b = 0; b < 4u; b++) {
      const float x0 = 8.0f + 16.0f * (float)b;
      sh_rect(&sh[b], x0, 24.0f, x0 + 8.0f, 32.0f, col);
   }
   const float push[4] = {60.0f / 255.0f, 180.0f / 255.0f, 220.0f / 255.0f, 1.0f};

   mesh_ssbo_create();
   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline_ex(mesh_sh[MSH_SSBO], mesh_sh[MSH_COL_FS], 1u, mesh_ssbo_pl);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mesh_ssbo_pl, 0, 1, &mesh_ssbo_set, 0, NULL);
   vkCmdPushConstants(g.cmd, mesh_ssbo_pl, VK_SHADER_STAGE_MESH_BIT_EXT, 0, 16u, push);
   mesh_dispatch(pipe, 1, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   mesh_ssbo_destroy();
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4), ms);
}

/* 4096 个像素逐个与算式比：组 g 盖住像素 (g % 64, g / 64)，
 * 颜色 ((37g) % 200 + 40, (11g) % 200 + 40, 40 + 50 × (g / 1024))。返回不符的像素数 */
static uint32_t
mesh_batch_verify(const uint8_t *img)
{
   uint32_t bad = 0;
   for (uint32_t g = 0; g < 4096u; g++) {
      const uint32_t i = g % 64u, j = g / 64u;
      const uint8_t want[4] = {(uint8_t)((37u * g) % 200u + 40u), (uint8_t)((11u * g) % 200u + 40u),
                               (uint8_t)(40u + 50u * (g / 1024u)), 255u};
      const uint8_t *got = img + ((size_t)j * CANVAS + (size_t)i) * 4u;
      if (abs((int)got[0] - (int)want[0]) > 1 || abs((int)got[1] - (int)want[1]) > 1 ||
          abs((int)got[2] - (int)want[2]) > 1 || abs((int)got[3] - (int)want[3]) > 1) {
         if (bad < MAX_REPORT)
            printf("    mesh-batch: group %u px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", g, i, j, got[0], got[1],
                   got[2], got[3], want[0], want[1], want[2], want[3]);
         bad++;
      }
   }
   return bad;
}

/* 4096 组、每组 4 个顶点 2 个三角盖住一个像素：用例 B 的形状（上限 256 顶点、256 图元、每顶点 7 个
 * varying）。-v 下打印这一项从开始录制到读回完成的毫秒数，供上板判读驱动按最大图元数占位的代价 */
static void
run_mesh_batch(void)
{
   const char *test = "mesh-batch";
   mesh_begin(test);
   if (!mesh_output_ok(test, 256, 256, 4))
      return;
   /* 声明 7 个 varying 加 gl_Position 共 8 个槽、31 个分量：顶点的输出内存 = 31 × 4 × 256 字节 */
   const uint32_t out_bytes = 31u * 4u * 256u;
   if (g.mesh_props.maxMeshOutputComponents < 31u) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputComponents=%u < 31 (this item writes "
                       "gl_Position and seven varyings, 31 components)",
                 g.mesh_props.maxMeshOutputComponents);
      return;
   }
   if (g.mesh_props.maxMeshOutputMemorySize < out_bytes) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputMemorySize=%u < %u (this item needs "
                       "%u bytes of per-vertex output memory)",
                 g.mesh_props.maxMeshOutputMemorySize, out_bytes, out_bytes);
      return;
   }

   const double t0 = now_ms();
   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_BATCH], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 4096u, 1u, 1u);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   const double total = now_ms() - t0;
   mesh_pipeline_destroy(pipe);
   if (g.verbose)
      printf("    mesh-batch: 4096 groups, %.3f ms from the start of recording to the readback\n", total);
   report(test, mesh_batch_verify((const uint8_t *)g.map[BUF_READBACK]), ms);
}

/* 三个组依次画同一个方块（颜色不同），2 号组另画中心方块；关闭混合与深度，后画的盖住先画的 */
static void
run_mesh_order(void)
{
   const char *test = "mesh-order";
   mesh_begin(test);
   if (!mesh_output_ok(test, 8, 4, 8))
      return;
   uint8_t blue[4], yellow[4];
   mesh_color(blue, 40, 40, 200);
   mesh_color(yellow, 200, 200, 40);
   /* 蓝与黄不重叠：方块按 y 与 x 切成四块蓝、中间一块黄，避免两个形状同时判"在里面"时都不判 */
   shape_t sh[5];
   sh_rect(&sh[0], 8.0f, 8.0f, 56.0f, 24.0f, blue);
   sh_rect(&sh[1], 8.0f, 40.0f, 56.0f, 56.0f, blue);
   sh_rect(&sh[2], 8.0f, 24.0f, 24.0f, 40.0f, blue);
   sh_rect(&sh[3], 40.0f, 24.0f, 56.0f, 40.0f, blue);
   sh_rect(&sh[4], 24.0f, 24.0f, 40.0f, 40.0f, yellow);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh_pipeline(mesh_sh[MSH_ORDER], mesh_sh[MSH_COL_FS]);
   mesh_dispatch(pipe, 3, 1, 1);
   const double ms = mesh_submit_and_wait(IMG_SINGLE, 1, test);
   mesh_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 5), ms);
}

/* -mesh 组的入口：缺能力时整组逐项 SKIP，否则建模块、运行 16 项、毁模块 */
static void
run_mesh_group(void)
{
   if (!g.have_mesh) {
      const char *why = g.ext_mesh ? "VkPhysicalDeviceMeshShaderFeaturesEXT.meshShader=0" : "VK_EXT_mesh_shader missing";
      for (int i = 0; i < 16; i++)
         skip_test(mesh_names[i], why);
      return;
   }
   mesh_phase("create shader modules");
   mesh_shaders_create();
   printf("  mesh shaders: mesh_tri %.16s mesh_col %.16s mesh_perprim %.16s mesh_ppcol %.16s\n", MESH_TRI_SPV_SHA256,
          MESH_COL_SPV_SHA256, MESH_PERPRIM_SPV_SHA256, MESH_PPCOL_SPV_SHA256);
   printf("  mesh shaders: mesh_layer %.16s mesh_viewport %.16s mesh_primid %.16s mesh_primid_fs %.16s\n",
          MESH_LAYER_SPV_SHA256, MESH_VIEWPORT_SPV_SHA256, MESH_PRIMID_SPV_SHA256, MESH_PRIMID_FS_SPV_SHA256);
   printf("  mesh shaders: mesh_clip %.16s mesh_wg128 %.16s mesh_ssbo %.16s mesh_batch %.16s mesh_order %.16s\n",
          MESH_CLIP_SPV_SHA256, MESH_WG128_SPV_SHA256, MESH_SSBO_SPV_SHA256, MESH_BATCH_SPV_SHA256,
          MESH_ORDER_SPV_SHA256);
   fflush(stdout);
   run_mesh_tri();
   run_mesh_grid();
   run_mesh_perprim();
   run_mesh_cull();
   run_mesh_count();
   run_mesh_zero();
   run_mesh_lines();
   run_mesh_points();
   run_mesh_layer();
   run_mesh_viewport();
   run_mesh_primid();
   run_mesh_clip();
   run_mesh_wg128();
   run_mesh_ssbo();
   run_mesh_batch();
   run_mesh_order();
   mesh_cur_test = "mesh";
   mesh_phase("destroy shader modules");
   mesh_shaders_destroy();
   /* 之后的组不更新 g_step：不让它们的崩溃记到网格组的最后一项名下 */
   g_step = "test groups";
}
