/*
 * gpu-win/mesa/tests/vkgeom/vkgeom_mesh2.h：vkgeom 的 -mesh2 组（任务段与网格段的 17 项）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VK-GTS-MESH
 *
 * 用途：先在电脑的 GPU 上把 PanVK 要接的任务段形状运行通——任务段写 payload、按 EmitMeshTasksEXT 派生网格
 * 组，网格段读 payload 并按组号画像素；再用间接绘制、查询、多视图与条件渲染核对驱动对这几条路径的处理。
 * 与 -mesh 组相同，这一组不参与"不给选择开关时运行的全部组"：任务段只在打开了任务段的驱动上有意义，
 * 缺省组因此不含这一组。
 *
 * 每一项一个图形管线（任务段 + 网格段 + 片元段，间接绘制与条件渲染那几项没有任务段），画布 64×64、
 * 清屏色 (20,20,30,255)，读回后逐像素判。期望值按规范里补丁号到颜色的算式推出，不取 PanVK 的输出。
 * 片元段与 -mesh 组共用 mesh_col.frag。
 * 前 8 项是直接绘制：task-one、task-grid、task-zero、task-3d、task-payload、task-atomic、task-order、
 * task-many。后 9 项：ind-one（一条间接记录）、ind-multi（三条记录按 gl_DrawID 画三格）、ind-zero
 * （第一条记录 0 个工作组）、ind-count（计数缓冲截断绘制次数，三次绘制各自读回）、ind-task（带任务段的
 * 间接绘制）、ind-many（带任务段的 4096 条）、query（任务与网格调用数、网格图元生成三个读数）、
 * multiview（视图掩码 0b11、两层图像）、cond（条件值与反转标志各画两格）。
 *
 * 整组要 VK_EXT_mesh_shader 与 meshShader、taskShader 两个特性，缺时 17 项都 SKIP 并写原因；各项另按
 * 任务工作组调用数与 payload 上限、任务派发网格的计数上限、网格输出与共享内存的上限判，不足时单项
 * SKIP 并写字段与取值。只在后 9 项用到的能力按项判：多条间接记录要 multiDrawIndirect，计数缓冲要
 * drawIndirectCount，三个读数要 pipelineStatisticsQuery 与 meshShaderQueries，多视图要 multiview 与
 * multiviewMeshShader，条件渲染要 VK_EXT_conditional_rendering 与 conditionalRendering。
 */

#include "mesh2_one_task_spv.h"
#include "mesh2_one_mesh_spv.h"
#include "mesh2_grid_task_spv.h"
#include "mesh2_grid_mesh_spv.h"
#include "mesh2_zero_task_spv.h"
#include "mesh2_zero_mesh_spv.h"
#include "mesh2_3d_task_spv.h"
#include "mesh2_3d_mesh_spv.h"
#include "mesh2_payload_task_spv.h"
#include "mesh2_payload_mesh_spv.h"
#include "mesh2_atomic_task_spv.h"
#include "mesh2_atomic_mesh_spv.h"
#include "mesh2_order_task_spv.h"
#include "mesh2_order_mesh_spv.h"
#include "mesh2_many_task_spv.h"
#include "mesh2_many_mesh_spv.h"
#include "mesh2_drawid_mesh_spv.h"
#include "mesh2_view_task_spv.h"
#include "mesh2_view_mesh_spv.h"
#include "mesh2_cond_mesh_spv.h"

/* 着色器模块的编号：每一项的段按项排，最后几段是与 -mesh 组共用的片元段与后 9 项新增的段 */
enum {
   MSH2_ONE_TASK,
   MSH2_ONE_MESH,
   MSH2_GRID_TASK,
   MSH2_GRID_MESH,
   MSH2_ZERO_TASK,
   MSH2_ZERO_MESH,
   MSH2_3D_TASK,
   MSH2_3D_MESH,
   MSH2_PAYLOAD_TASK,
   MSH2_PAYLOAD_MESH,
   MSH2_ATOMIC_TASK,
   MSH2_ATOMIC_MESH,
   MSH2_ORDER_TASK,
   MSH2_ORDER_MESH,
   MSH2_MANY_TASK,
   MSH2_MANY_MESH,
   MSH2_DRAWID_MESH, /* ind-multi、ind-zero、ind-count 的网格段：按 gl_DrawID 画第 DrawID 格 */
   MSH2_VIEW_TASK,   /* multiview 的任务段与网格段 */
   MSH2_VIEW_MESH,
   MSH2_COND_MESH,   /* cond 的网格段：按推送常量的格号画一格 */
   MSH2_COL_FS,
   MSH2_NSH
};

static VkShaderModule mesh2_sh[MSH2_NSH];

/* 十七项的名字：整组 SKIP 时逐项打印，名字与 TEST 行一致 */
static const char *const mesh2_names[17] = {
   "task-one",  "task-grid",   "task-zero", "task-3d",  "task-payload", "task-atomic",
   "task-order", "task-many",  "ind-one",   "ind-multi", "ind-zero",    "ind-count",
   "ind-task",  "ind-many",    "query",     "multiview", "cond",
};

static void
mesh2_shaders_create(void)
{
   static const struct {
      const uint32_t *code;
      uint32_t words;
   } codes[MSH2_NSH] = {
      {mesh2_one_task_spv, MESH2_ONE_TASK_SPV_WORDS},
      {mesh2_one_mesh_spv, MESH2_ONE_MESH_SPV_WORDS},
      {mesh2_grid_task_spv, MESH2_GRID_TASK_SPV_WORDS},
      {mesh2_grid_mesh_spv, MESH2_GRID_MESH_SPV_WORDS},
      {mesh2_zero_task_spv, MESH2_ZERO_TASK_SPV_WORDS},
      {mesh2_zero_mesh_spv, MESH2_ZERO_MESH_SPV_WORDS},
      {mesh2_3d_task_spv, MESH2_3D_TASK_SPV_WORDS},
      {mesh2_3d_mesh_spv, MESH2_3D_MESH_SPV_WORDS},
      {mesh2_payload_task_spv, MESH2_PAYLOAD_TASK_SPV_WORDS},
      {mesh2_payload_mesh_spv, MESH2_PAYLOAD_MESH_SPV_WORDS},
      {mesh2_atomic_task_spv, MESH2_ATOMIC_TASK_SPV_WORDS},
      {mesh2_atomic_mesh_spv, MESH2_ATOMIC_MESH_SPV_WORDS},
      {mesh2_order_task_spv, MESH2_ORDER_TASK_SPV_WORDS},
      {mesh2_order_mesh_spv, MESH2_ORDER_MESH_SPV_WORDS},
      {mesh2_many_task_spv, MESH2_MANY_TASK_SPV_WORDS},
      {mesh2_many_mesh_spv, MESH2_MANY_MESH_SPV_WORDS},
      {mesh2_drawid_mesh_spv, MESH2_DRAWID_MESH_SPV_WORDS},
      {mesh2_view_task_spv, MESH2_VIEW_TASK_SPV_WORDS},
      {mesh2_view_mesh_spv, MESH2_VIEW_MESH_SPV_WORDS},
      {mesh2_cond_mesh_spv, MESH2_COND_MESH_SPV_WORDS},
      {mesh_col_spv, MESH_COL_SPV_WORDS},
   };
   for (int i = 0; i < MSH2_NSH; i++) {
      VkShaderModuleCreateInfo ci;
      memset(&ci, 0, sizeof(ci));
      ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      ci.codeSize = (size_t)codes[i].words * 4u;
      ci.pCode = codes[i].code;
      VK_TRY(vkCreateShaderModule(g.dev, &ci, NULL, &mesh2_sh[i]));
   }
}

static void
mesh2_shaders_destroy(void)
{
   for (int i = MSH2_NSH - 1; i >= 0; i--) {
      if (mesh2_sh[i] != VK_NULL_HANDLE)
         vkDestroyShaderModule(g.dev, mesh2_sh[i], NULL);
      mesh2_sh[i] = VK_NULL_HANDLE;
   }
}

/* 崩溃行的步骤名：与 -mesh 组同一写法，把 g_step 写成"项名: 阶段"。
 * 阶段依次是 record、create pipeline、submit、destroy pipeline、readback；
 * 整组开头与结尾另记 "mesh2: create shader modules" 与 "mesh2: destroy shader modules"。 */
static char mesh2_step_buf[64];
static const char *mesh2_cur_test = "mesh2";

static void
mesh2_phase(const char *phase)
{
   snprintf(mesh2_step_buf, sizeof(mesh2_step_buf), "%s: %s", mesh2_cur_test, phase);
   g_step = mesh2_step_buf;
}

/* 每一项开头调一次：之后的阶段都记在这一项名下 */
static void
mesh2_begin(const char *test)
{
   mesh2_cur_test = test;
   mesh2_phase("record");
}

/* end_render_and_wait 的外包：提交之前记 submit，返回之后记 readback */
static double
mesh2_submit_and_wait(int img_index, uint32_t layers, const char *test)
{
   mesh2_phase("submit");
   const double ms = end_render_and_wait(img_index, layers, test);
   mesh2_phase("readback");
   return ms;
}

static void
mesh2_pipeline_destroy(VkPipeline pipe)
{
   mesh2_phase("destroy pipeline");
   vkDestroyPipeline(g.dev, pipe, NULL);
   mesh2_phase("readback");
}

/* 任务 + 网格 + 片元三段的图形管线：没有顶点输入，视口与裁剪框用动态状态、个数 1。task 为空表示没有
 * 任务段（间接绘制与条件渲染那几项只有网格段与片元段）。rp 为空表示用整幅画布的 g.rp，多视图那一项传
 * 带视图掩码的渲染通道；layout 为空表示用没有描述符的 g.pl，条件渲染那一项传带推送常量的布局。 */
static VkPipeline
mesh2_pipeline_ex(VkShaderModule task, VkShaderModule ms, VkShaderModule fs, VkRenderPass rp,
                  VkPipelineLayout layout)
{
   VkPipelineShaderStageCreateInfo st[3];
   memset(st, 0, sizeof(st));
   uint32_t nst = 0;
   if (task != VK_NULL_HANDLE) {
      st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      st[nst].stage = VK_SHADER_STAGE_TASK_BIT_EXT;
      st[nst].module = task;
      st[nst].pName = "main";
      nst++;
   }
   st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[nst].stage = VK_SHADER_STAGE_MESH_BIT_EXT;
   st[nst].module = ms;
   st[nst].pName = "main";
   nst++;
   st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[nst].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   st[nst].module = fs;
   st[nst].pName = "main";
   nst++;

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
   vp.viewportCount = 1;
   vp.scissorCount = 1;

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

   /* 关闭混合：task-order 按后画的盖住先画的判次序 */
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
   pci.stageCount = nst;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pViewportState = &vp;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &mss;
   pci.pColorBlendState = &cbs;
   pci.pDynamicState = &ds;
   pci.layout = layout != VK_NULL_HANDLE ? layout : g.pl;
   pci.renderPass = rp != VK_NULL_HANDLE ? rp : g.rp;
   pci.subpass = 0;
   VkPipeline pipe = VK_NULL_HANDLE;
   mesh2_phase("create pipeline");
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &pci, NULL, &pipe));
   mesh2_phase("record");
   return pipe;
}

/* 任务段 + 网格段 + 片元段：前 8 项与带任务段的间接绘制用 */
static VkPipeline
mesh2_pipeline(VkShaderModule task, VkShaderModule ms, VkShaderModule fs)
{
   return mesh2_pipeline_ex(task, ms, fs, VK_NULL_HANDLE, VK_NULL_HANDLE);
}

/* 只有网格段 + 片元段：没有任务段的间接绘制用 */
static VkPipeline
mesh2_mesh_pipeline(VkShaderModule ms, VkShaderModule fs)
{
   return mesh2_pipeline_ex(VK_NULL_HANDLE, ms, fs, VK_NULL_HANDLE, VK_NULL_HANDLE);
}

/* 间接记录的写法与读法共用一份：BUF_INDIRECT 从 offset 起按 stride 放 count 条 (gx,gy,gz)。
 * 步长大于记录（12 字节）时，记录之间的字节按 0xFFFFFFFF 填：规范规定这部分被忽略，填非零值让
 * 驱动误读成参数时立刻画错，而不是画出一个合法的空绘制。 */
static void
mesh2_indirect_records(uint32_t offset, uint32_t stride, uint32_t count, uint32_t gx, uint32_t gy, uint32_t gz)
{
   uint8_t *p = (uint8_t *)g.map[BUF_INDIRECT];
   const uint32_t bytes = offset + stride * count;
   memset(p, 0xFF, bytes);
   for (uint32_t i = 0; i < count; i++) {
      uint32_t *rec = (uint32_t *)(p + offset + stride * i);
      rec[0] = gx;
      rec[1] = gy;
      rec[2] = gz;
   }
   flush_mem(BUF_INDIRECT);
}

/* 带计数的间接绘制把实际绘制数写进 BUF_COUNT 的第一个字 */
static void
mesh2_count_write(uint32_t value)
{
   memcpy(g.map[BUF_COUNT], &value, sizeof(value));
   flush_mem(BUF_COUNT);
}

/* 一次任务派发：绑管线，按任务组数派发。调用方先用 begin_render 打开渲染通道 */
static void
mesh2_dispatch(VkPipeline pipe, uint32_t gx, uint32_t gy, uint32_t gz)
{
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksEXT(g.cmd, gx, gy, gz);
}

/* 任务段要的调用数与 payload：调用数按任务工作组的上限与一维大小判，payload 按任务侧的两个上限判 */
static int
mesh2_task_ok(const char *test, uint32_t invocations, uint32_t payload_bytes)
{
   const VkPhysicalDeviceMeshShaderPropertiesEXT *p = &g.mesh_props;
   if (invocations > p->maxTaskWorkGroupInvocations) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskWorkGroupInvocations=%u < %u (this item uses "
                 "%u invocations)",
                 p->maxTaskWorkGroupInvocations, invocations, invocations);
      return 0;
   }
   if (invocations > p->maxTaskWorkGroupSize[0]) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskWorkGroupSize=(%u,%u,%u) has x < %u (this item "
                 "uses a one-dimensional workgroup)",
                 p->maxTaskWorkGroupSize[0], p->maxTaskWorkGroupSize[1], p->maxTaskWorkGroupSize[2], invocations);
      return 0;
   }
   if (payload_bytes > p->maxTaskPayloadSize) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskPayloadSize=%u < %u (this item passes a %u "
                       "byte payload)",
                 p->maxTaskPayloadSize, payload_bytes, payload_bytes);
      return 0;
   }
   if (payload_bytes > p->maxTaskPayloadAndSharedMemorySize) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskPayloadAndSharedMemorySize=%u < %u (this item uses "
                 "a %u byte payload and no task shared memory)",
                 p->maxTaskPayloadAndSharedMemorySize, payload_bytes, payload_bytes);
      return 0;
   }
   return 1;
}

/* 一项派发的任务组数在设备的计数上限内：逐维与总数分别判 */
static int
mesh2_task_grid_ok(const char *test, uint32_t gx, uint32_t gy, uint32_t gz)
{
   const VkPhysicalDeviceMeshShaderPropertiesEXT *p = &g.mesh_props;
   if (gx > p->maxTaskWorkGroupCount[0] || gy > p->maxTaskWorkGroupCount[1] || gz > p->maxTaskWorkGroupCount[2]) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskWorkGroupCount=(%u,%u,%u) < (%u,%u,%u) (this item "
                 "dispatches that many task workgroups)",
                 p->maxTaskWorkGroupCount[0], p->maxTaskWorkGroupCount[1], p->maxTaskWorkGroupCount[2], gx, gy, gz);
      return 0;
   }
   if ((uint64_t)gx * gy * gz > p->maxTaskWorkGroupTotalCount) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxTaskWorkGroupTotalCount=%u < %llu (this item dispatches "
                 "that many task workgroups)",
                 p->maxTaskWorkGroupTotalCount, (unsigned long long)((uint64_t)gx * gy * gz));
      return 0;
   }
   return 1;
}

/* 网格段要的输出与资源：顶点数、图元数、工作组调用数与一维大小、共享内存，payload 与共享内存合计 */
static int
mesh2_mesh_ok(const char *test, uint32_t nv, uint32_t np, uint32_t invocations, uint32_t payload_bytes,
              uint32_t shared_bytes)
{
   const VkPhysicalDeviceMeshShaderPropertiesEXT *p = &g.mesh_props;
   if (nv > p->maxMeshOutputVertices) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputVertices=%u < %u (this item outputs %u "
                 "vertices)",
                 p->maxMeshOutputVertices, nv, nv);
      return 0;
   }
   if (np > p->maxMeshOutputPrimitives) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshOutputPrimitives=%u < %u (this item outputs %u "
                 "primitives)",
                 p->maxMeshOutputPrimitives, np, np);
      return 0;
   }
   if (invocations > p->maxMeshWorkGroupInvocations) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshWorkGroupInvocations=%u < %u (this item uses %u "
                 "invocations)",
                 p->maxMeshWorkGroupInvocations, invocations, invocations);
      return 0;
   }
   if (invocations > p->maxMeshWorkGroupSize[0]) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshWorkGroupSize=(%u,%u,%u) has x < %u (this item uses "
                 "a one-dimensional workgroup)",
                 p->maxMeshWorkGroupSize[0], p->maxMeshWorkGroupSize[1], p->maxMeshWorkGroupSize[2], invocations);
      return 0;
   }
   if (shared_bytes > p->maxMeshSharedMemorySize) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshSharedMemorySize=%u < %u (this item uses %u "
                       "bytes of mesh shared memory)",
                 p->maxMeshSharedMemorySize, shared_bytes, shared_bytes);
      return 0;
   }
   if (payload_bytes + shared_bytes > p->maxMeshPayloadAndSharedMemorySize) {
      skip_testf(test,
                 "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshPayloadAndSharedMemorySize=%u < %u (this item reads "
                 "a %u byte payload and uses %u bytes of mesh shared memory)",
                 p->maxMeshPayloadAndSharedMemorySize, payload_bytes + shared_bytes, payload_bytes, shared_bytes);
      return 0;
   }
   return 1;
}

/* 三项共用一种颜色：填充值是 8 位通道，与读回图逐像素比 */
static void
mesh2_color(uint8_t c[4], uint32_t r, uint32_t g_, uint32_t b)
{
   c[0] = (uint8_t)r;
   c[1] = (uint8_t)g_;
   c[2] = (uint8_t)b;
   c[3] = 255;
}

/* 第 cell 格：格子按 8×8 排、每行 8 格，每格是 8×8 像素的方块（任务段与网格段里同一个式子） */
static void
mesh2_cell_shape(shape_t *sh, uint32_t cell, const uint8_t *col)
{
   const float x0 = (float)((cell % 8u) * 8u), y0 = (float)((cell / 8u) * 8u);
   sh_rect(sh, x0, y0, x0 + 8.0f, y0 + 8.0f, col);
}

/* 1 个任务派生 1 组，payload 里的颜色画 x[8,24) y[8,24) 的方块 */
static void
run_mesh2_one(void)
{
   const char *test = "task-one";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 1, 12u) || !mesh2_task_grid_ok(test, 1, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 12u, 0))
      return;
   uint8_t col[4];
   mesh2_color(col, 40, 200, 70);
   shape_t sh;
   sh_rect(&sh, 8.0f, 8.0f, 24.0f, 24.0f, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_ONE_TASK], mesh2_sh[MSH2_ONE_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 1, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 任务 (tx,ty) 的线性号 t = tx + 2ty，派生 (2,1,1)：格子号 2t + x，颜色 (40+50t, 40+100x, 70) */
static void
run_mesh2_grid(void)
{
   const char *test = "task-grid";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 32, 4u) || !mesh2_task_grid_ok(test, 2, 2, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;
   shape_t sh[8];
   uint8_t cols[8][4];
   for (uint32_t t = 0; t < 4u; t++) {
      for (uint32_t x = 0; x < 2u; x++) {
         const uint32_t cell = 2u * t + x;
         mesh2_color(cols[cell], 40u + 50u * t, 40u + 100u * x, 70u);
         mesh2_cell_shape(&sh[cell], cell, cols[cell]);
      }
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_GRID_TASK], mesh2_sh[MSH2_GRID_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 2, 2, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 8), ms);
}

/* 8 个任务里只有偶数号派生 1 组：第 0、2、4、6 格有颜色，其余是清屏色 */
static void
run_mesh2_zero(void)
{
   const char *test = "task-zero";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 1, 4u) || !mesh2_task_grid_ok(test, 8, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;
   uint8_t col[4];
   mesh2_color(col, 40, 200, 70);
   shape_t sh[4];
   for (uint32_t k = 0; k < 4u; k++)
      mesh2_cell_shape(&sh[k], 2u * k, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_ZERO_TASK], mesh2_sh[MSH2_ZERO_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 8, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 4), ms);
}

/* 1 个任务派生 (3,2,2)：网格组按三维组号画第 x + 3y + 6z 格，颜色 (40+60x, 40+80y, 40+120z) */
static void
run_mesh2_3d(void)
{
   const char *test = "task-3d";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 1, 0u) || !mesh2_task_grid_ok(test, 1, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;
   shape_t sh[12];
   uint8_t cols[12][4];
   for (uint32_t z = 0; z < 2u; z++) {
      for (uint32_t y = 0; y < 2u; y++) {
         for (uint32_t x = 0; x < 3u; x++) {
            const uint32_t cell = x + 3u * y + 6u * z;
            mesh2_color(cols[cell], 40u + 60u * x, 40u + 80u * y, 40u + 120u * z);
            mesh2_cell_shape(&sh[cell], cell, cols[cell]);
         }
      }
   }

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_3D_TASK], mesh2_sh[MSH2_3D_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 1, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 12), ms);
}

/* 128 个调用写满 16384 字节的 payload，网格段 128 个调用逐字核对：全对画绿色、否则红色 */
static void
run_mesh2_payload(void)
{
   const char *test = "task-payload";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 128, 16384u) || !mesh2_task_grid_ok(test, 1, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 128, 16384u, 4u))
      return;
   uint8_t col[4];
   mesh2_color(col, 40, 200, 70);
   shape_t sh;
   sh_rect(&sh, 8.0f, 8.0f, 24.0f, 24.0f, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe =
      mesh2_pipeline(mesh2_sh[MSH2_PAYLOAD_TASK], mesh2_sh[MSH2_PAYLOAD_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 1, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 32 个调用都对 payload 的同一个字原子加 1，网格段按这个字是否为 32 判定：对时画绿色、否则红色 */
static void
run_mesh2_atomic(void)
{
   const char *test = "task-atomic";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 32, 4u) || !mesh2_task_grid_ok(test, 1, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 32, 4u, 0))
      return;
   uint8_t col[4];
   mesh2_color(col, 40, 200, 70);
   shape_t sh;
   sh_rect(&sh, 8.0f, 8.0f, 24.0f, 24.0f, col);

   begin_render(FB_SINGLE);
   const VkPipeline pipe =
      mesh2_pipeline(mesh2_sh[MSH2_ATOMIC_TASK], mesh2_sh[MSH2_ATOMIC_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 1, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 3 个任务派生的组都画 x[8,56) y[8,56)，颜色依次红、绿、蓝：关闭混合与深度时方块是蓝色 */
static void
run_mesh2_order(void)
{
   const char *test = "task-order";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 1, 4u) || !mesh2_task_grid_ok(test, 3, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;
   uint8_t blue[4];
   mesh2_color(blue, 40, 40, 200);
   shape_t sh;
   sh_rect(&sh, 8.0f, 8.0f, 56.0f, 56.0f, blue);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_ORDER_TASK], mesh2_sh[MSH2_ORDER_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 3, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 4096 个像素逐个与算式比：任务 g 盖住像素 (g % 64, g / 64)，颜色 ((37g) % 200 + 40, (11g) % 200 + 40,
 * 40 + 50 × (g / 1024))。返回不符的像素数 */
static uint32_t
mesh2_many_verify(const uint8_t *img)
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
            printf("    task-many: task %u px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", g, i, j, got[0], got[1],
                   got[2], got[3], want[0], want[1], want[2], want[3]);
         bad++;
      }
   }
   return bad;
}

/* 4096 个任务各派生 1 组，每组盖住一个像素：任务号取 payload，颜色按任务号算 */
static void
run_mesh2_many(void)
{
   const char *test = "task-many";
   mesh2_begin(test);
   if (!mesh2_task_ok(test, 1, 4u) || !mesh2_task_grid_ok(test, 4096, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_MANY_TASK], mesh2_sh[MSH2_MANY_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_dispatch(pipe, 4096, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, mesh2_many_verify((const uint8_t *)g.map[BUF_READBACK]), ms);
}

/* 第 cell 格（8×8 排、每行 8 格）的颜色：R = 40 + 50×格号，G = 40，B = 70。间接绘制与条件渲染的
 * 各项按格号着色，画错格或用错 gl_DrawID / 推送常量时颜色与位置同时不符 */
static void
mesh2_cell_colour(uint32_t cell, uint8_t col[4])
{
   mesh2_color(col, 40u + 50u * cell, 40, 70);
}

/* 前 cells 格是彩色、其余是清屏色：ind-multi 与 ind-count 按实际画出的格数判读回图 */
static uint32_t
mesh2_verify_cells(const char *test, uint32_t cells)
{
   shape_t sh[4];
   uint8_t cols[4][4];
   for (uint32_t c = 0; c < cells; c++) {
      mesh2_cell_colour(c, cols[c]);
      mesh2_cell_shape(&sh[c], c, cols[c]);
   }
   return verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, (int)cells);
}

/* 一条间接记录、参数 (4,2,3)，网格段用 -mesh 组的 mesh_grid：读回与 mesh-grid 相同 */
static void
run_mesh2_ind_one(void)
{
   const char *test = "ind-one";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;
   shape_t sh[24];
   uint8_t cols[24][4];
   for (uint32_t i = 0; i < 24u; i++) {
      const uint32_t wgx = i % 4u, wgy = (i % 8u) / 4u, wgz = i / 8u;
      const float x0 = (float)((i % 8u) * 8u), y0 = (float)((i / 8u) * 8u);
      mesh2_color(cols[i], 40u + 50u * wgx, 40u + 100u * wgy, 40u + 70u * wgz);
      sh_rect(&sh[i], x0, y0, x0 + 8.0f, y0 + 8.0f, cols[i]);
   }
   mesh2_indirect_records(0, sizeof(VkDrawMeshTasksIndirectCommandEXT), 1, 4, 2, 3);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_mesh_pipeline(mesh_sh[MSH_GRID], mesh_sh[MSH_COL_FS]);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 0, 1, sizeof(VkDrawMeshTasksIndirectCommandEXT));
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 24), ms);
}

/* 三条记录、步长 32、各 (1,1,1)：网格段按 gl_DrawID 画第 0、1、2 格，第 3 格起是清屏色 */
static void
run_mesh2_ind_multi(void)
{
   const char *test = "ind-multi";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!g.multi_draw_indirect) {
      skip_testf(test, "VkPhysicalDeviceFeatures.multiDrawIndirect=false (this item draws 3 records in one call)");
      return;
   }
   if (!mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;
   if (!g.draw_parameters) {
      skip_testf(test, "VkPhysicalDeviceVulkan11Features.shaderDrawParameters=false (the mesh shader reads gl_DrawID)");
      return;
   }
   mesh2_indirect_records(0, 32u, 3u, 1, 1, 1);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_mesh_pipeline(mesh2_sh[MSH2_DRAWID_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 0, 3, 32u);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, mesh2_verify_cells(test, 3u), ms);
}

/* 两条记录、步长 12：第一条 (0,1,1) 不派发工作组，第二条 (1,1,1) 画第 1 格（gl_DrawID 照样加一） */
static void
run_mesh2_ind_zero(void)
{
   const char *test = "ind-zero";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!g.multi_draw_indirect) {
      skip_testf(test, "VkPhysicalDeviceFeatures.multiDrawIndirect=false (this item draws 2 records in one call)");
      return;
   }
   if (!mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;
   if (!g.draw_parameters) {
      skip_testf(test, "VkPhysicalDeviceVulkan11Features.shaderDrawParameters=false (the mesh shader reads gl_DrawID)");
      return;
   }
   uint32_t *rec = (uint32_t *)g.map[BUF_INDIRECT];
   memset(rec, 0xFF, 2u * 12u);
   rec[0] = 0; /* 第一条记录 0 个工作组：这一步不画 */
   rec[1] = 1;
   rec[2] = 1;
   rec[3] = 1;
   rec[4] = 1;
   rec[5] = 1;
   flush_mem(BUF_INDIRECT);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_mesh_pipeline(mesh2_sh[MSH2_DRAWID_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 0, 2, 12u);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   /* 第 1 格有颜色：格子 0 是清屏色，用 cell 1 的单格判 */
   shape_t sh;
   uint8_t col[4];
   mesh2_cell_colour(1u, col);
   mesh2_cell_shape(&sh, 1u, col);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], &sh, 1), ms);
}

/* 计数缓冲的三次绘制：计数 2、maxDrawCount 4 画 2 次；计数 5、maxDrawCount 3 画 3 次；计数 0 不画。
 * 三次之间清屏、各自读回：绘制次数等于读回图上彩色格的个数 */
static void
run_mesh2_ind_count(void)
{
   const char *test = "ind-count";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectCountEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectCountEXT entry point (this item draws "
                       "with it)");
      return;
   }
   if (!g.have_indirect_count) {
      skip_testf(test, "VK_KHR_draw_indirect_count is missing (this item draws with a count buffer)");
      return;
   }
   if (!g.multi_draw_indirect) {
      skip_testf(test, "VkPhysicalDeviceFeatures.multiDrawIndirect=false (this item draws up to 3 records in one "
                       "call)");
      return;
   }
   if (!mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;
   if (!g.draw_parameters) {
      skip_testf(test, "VkPhysicalDeviceVulkan11Features.shaderDrawParameters=false (the mesh shader reads gl_DrawID)");
      return;
   }
   /* 4 条有效记录，都是 (1,1,1)；计数缓冲决定实际用几条 */
   mesh2_indirect_records(0, 12u, 4u, 1, 1, 1);
   static const struct {
      uint32_t count;
      uint32_t max_draws;
      uint32_t cells; /* 期望画出的格数 */
   } steps[3] = {{2, 4, 2}, {5, 3, 3}, {0, 4, 0}};

   const VkPipeline pipe = mesh2_mesh_pipeline(mesh2_sh[MSH2_DRAWID_MESH], mesh2_sh[MSH2_COL_FS]);
   uint32_t bad = 0;
   double ms = 0.0;
   for (uint32_t s = 0; s < 3u; s++) {
      mesh2_count_write(steps[s].count);
      begin_render(FB_SINGLE);
      mesh2_phase("record");
      vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
      vkCmdDrawMeshTasksIndirectCountEXT(g.cmd, g.buf[BUF_INDIRECT], 0, g.buf[BUF_COUNT], 0, steps[s].max_draws,
                                         12u);
      ms += mesh2_submit_and_wait(IMG_SINGLE, 1, test);
      bad += mesh2_verify_cells(test, steps[s].cells);
   }
   mesh2_pipeline_destroy(pipe);
   report(test, bad, ms);
}

/* 带任务段的间接绘制，参数 (2,2,1)，任务段与网格段用 task-grid 的：读回与 task-grid 相同 */
static void
run_mesh2_ind_task(void)
{
   const char *test = "ind-task";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!mesh2_task_ok(test, 32, 4u) || !mesh2_task_grid_ok(test, 2, 2, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;
   shape_t sh[8];
   uint8_t cols[8][4];
   for (uint32_t t = 0; t < 4u; t++) {
      for (uint32_t x = 0; x < 2u; x++) {
         const uint32_t cell = 2u * t + x;
         mesh2_color(cols[cell], 40u + 50u * t, 40u + 100u * x, 70u);
         mesh2_cell_shape(&sh[cell], cell, cols[cell]);
      }
   }
   mesh2_indirect_records(0, sizeof(VkDrawMeshTasksIndirectCommandEXT), 1, 2, 2, 1);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_GRID_TASK], mesh2_sh[MSH2_GRID_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 0, 1, sizeof(VkDrawMeshTasksIndirectCommandEXT));
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 8), ms);
}

/* 带任务段的间接绘制，参数 (4096,1,1)，用 task-many 的两段：读回与 task-many 相同 */
static void
run_mesh2_ind_many(void)
{
   const char *test = "ind-many";
   mesh2_begin(test);
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!mesh2_task_ok(test, 1, 4u) || !mesh2_task_grid_ok(test, 4096, 1, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;
   mesh2_indirect_records(0, sizeof(VkDrawMeshTasksIndirectCommandEXT), 1, 4096, 1, 1);

   begin_render(FB_SINGLE);
   const VkPipeline pipe = mesh2_pipeline(mesh2_sh[MSH2_MANY_TASK], mesh2_sh[MSH2_MANY_MESH], mesh2_sh[MSH2_COL_FS]);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 0, 1, sizeof(VkDrawMeshTasksIndirectCommandEXT));
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   report(test, mesh2_many_verify((const uint8_t *)g.map[BUF_READBACK]), ms);
}

/* 管线统计的任务、网格调用数两位，加 VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT：
 * 一次 task-grid（任务 32 个调用、网格 32 个调用、16 个图元）与一次 mesh-grid（无任务段、96 与 48）。
 * 两次绘制之间不清屏，只判三个读数 */
static void
run_mesh2_query(void)
{
   const char *test = "query";
   mesh2_begin(test);
   if (!g.have_stats) {
      skip_testf(test, "VkPhysicalDeviceFeatures.pipelineStatisticsQuery=false (this item reads the task and mesh "
                       "invocation counters)");
      return;
   }
   if (!g.mesh_queries) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderFeaturesEXT.meshShaderQueries=false (this item reads the task, "
                       "mesh and mesh primitive counters)");
      return;
   }
   if (!mesh2_task_ok(test, 32, 4u) || !mesh2_task_grid_ok(test, 2, 2, 1) ||
       !mesh2_mesh_ok(test, 4, 2, 4, 4u, 0))
      return;

   const VkQueryPipelineStatisticFlags flags = VK_QUERY_PIPELINE_STATISTIC_TASK_SHADER_INVOCATIONS_BIT_EXT |
                                              VK_QUERY_PIPELINE_STATISTIC_MESH_SHADER_INVOCATIONS_BIT_EXT;
   VkQueryPool pool_stats = VK_NULL_HANDLE, pool_prims = VK_NULL_HANDLE;
   stats_pool(&pool_stats, flags, 2);
   VkQueryPoolCreateInfo qi;
   memset(&qi, 0, sizeof(qi));
   qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qi.queryType = VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT;
   qi.queryCount = 2;
   VK_TRY(vkCreateQueryPool(g.dev, &qi, NULL, &pool_prims));

   const VkPipeline p_task =
      mesh2_pipeline(mesh2_sh[MSH2_GRID_TASK], mesh2_sh[MSH2_GRID_MESH], mesh2_sh[MSH2_COL_FS]);
   const VkPipeline p_mesh = mesh2_mesh_pipeline(mesh_sh[MSH_GRID], mesh_sh[MSH_COL_FS]);

   begin_recording();
   vkCmdResetQueryPool(g.cmd, pool_stats, 0, 2);
   vkCmdResetQueryPool(g.cmd, pool_prims, 0, 2);
   begin_pass(FB_SINGLE);
   mesh2_phase("record");
   vkCmdBeginQuery(g.cmd, pool_stats, 0, 0);
   vkCmdBeginQuery(g.cmd, pool_prims, 0, 0);
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p_task);
   vkCmdDrawMeshTasksEXT(g.cmd, 2, 2, 1);
   vkCmdEndQuery(g.cmd, pool_prims, 0);
   vkCmdEndQuery(g.cmd, pool_stats, 0);
   vkCmdBeginQuery(g.cmd, pool_stats, 1, 0);
   vkCmdBeginQuery(g.cmd, pool_prims, 1, 0);
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p_mesh);
   vkCmdDrawMeshTasksEXT(g.cmd, 4, 2, 3);
   vkCmdEndQuery(g.cmd, pool_prims, 1);
   vkCmdEndQuery(g.cmd, pool_stats, 1);
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);

   uint64_t st[4] = {0}, pr[2] = {0};
   stats_read(pool_stats, 2, 2, st);
   stats_read(pool_prims, 2, 1, pr);
   uint32_t bad = 0;
   if (st[0] != 128u || st[1] != 32u || pr[0] != 16u) {
      printf("    query: task-grid gave task invocations %llu mesh invocations %llu mesh primitives %llu, "
             "want 128, 32 and 16\n",
             (unsigned long long)st[0], (unsigned long long)st[1], (unsigned long long)pr[0]);
      bad++;
   }
   if (st[2] != 0u || st[3] != 96u || pr[1] != 48u) {
      printf("    query: mesh-grid gave task invocations %llu mesh invocations %llu mesh primitives %llu, "
             "want 0, 96 and 48\n",
             (unsigned long long)st[2], (unsigned long long)st[3], (unsigned long long)pr[1]);
      bad++;
   }
   mesh2_pipeline_destroy(p_mesh);
   mesh2_pipeline_destroy(p_task);
   vkDestroyQueryPool(g.dev, pool_prims, NULL);
   vkDestroyQueryPool(g.dev, pool_stats, NULL);
   report(test, bad, ms);
}

/* 视图掩码 0b11 的渲染通道、两层图像：网格段按 gl_ViewIndex 画同一个方块，第 0 层红、第 1 层蓝 */
static void
run_mesh2_multiview(void)
{
   const char *test = "multiview";
   mesh2_begin(test);
   if (!g.multiview_feat) {
      skip_testf(test, "VkPhysicalDeviceMultiviewFeatures.multiview=false (this item uses a view mask)");
      return;
   }
   if (!g.multiview_mesh) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderFeaturesEXT.multiviewMeshShader=false (this item draws mesh "
                       "shaders into a view mask)");
      return;
   }
   if (g.mesh_props.maxMeshMultiviewViewCount < 2u) {
      skip_testf(test, "VkPhysicalDeviceMeshShaderPropertiesEXT.maxMeshMultiviewViewCount=%u < 2 (this item uses "
                       "2 views)",
                 g.mesh_props.maxMeshMultiviewViewCount);
      return;
   }
   if (!mesh2_task_ok(test, 1, 0) || !mesh2_task_grid_ok(test, 1, 1, 1) || !mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;

   /* 渲染通道与 g.rp 只差视图掩码：附件、加载与存储操作、最终布局都相同，读回照 LAYERS 层的做法 */
   VkRenderPass rp = VK_NULL_HANDLE;
   {
      VkAttachmentDescription att;
      memset(&att, 0, sizeof(att));
      att.format = VK_FORMAT_R8G8B8A8_UNORM;
      att.samples = VK_SAMPLE_COUNT_1_BIT;
      att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
      att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      VkAttachmentReference ref;
      memset(&ref, 0, sizeof(ref));
      ref.attachment = 0;
      ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      VkSubpassDescription sp;
      memset(&sp, 0, sizeof(sp));
      sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
      sp.colorAttachmentCount = 1;
      sp.pColorAttachments = &ref;
      VkSubpassDependency dep;
      memset(&dep, 0, sizeof(dep));
      dep.srcSubpass = VK_SUBPASS_EXTERNAL;
      dep.dstSubpass = 0;
      dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      const uint32_t view_mask = 0x3u;
      const uint32_t correlation = 0x3u;
      VkRenderPassMultiviewCreateInfo mv;
      memset(&mv, 0, sizeof(mv));
      mv.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
      mv.subpassCount = 1;
      mv.pViewMasks = &view_mask;
      mv.correlationMaskCount = 1;
      mv.pCorrelationMasks = &correlation;
      VkRenderPassCreateInfo rpci;
      memset(&rpci, 0, sizeof(rpci));
      rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
      rpci.pNext = &mv;
      rpci.attachmentCount = 1;
      rpci.pAttachments = &att;
      rpci.subpassCount = 1;
      rpci.pSubpasses = &sp;
      rpci.dependencyCount = 1;
      rpci.pDependencies = &dep;
      VK_TRY(vkCreateRenderPass(g.dev, &rpci, NULL, &rp));
   }
   VkFramebuffer fb = VK_NULL_HANDLE;
   {
      VkFramebufferCreateInfo fci;
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
      fci.renderPass = rp;
      fci.attachmentCount = 1;
      fci.pAttachments = &g.view[IMG_LAYERED];
      fci.width = CANVAS;
      fci.height = CANVAS;
      /* 视图掩码不为 0 的渲染通道要求帧缓冲只有 1 层（VUID-VkFramebufferCreateInfo-renderPass-02531）：
       * 视图号选出写哪一层，图像视图本身仍覆盖 LAYERS 层 */
      fci.layers = 1;
      VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &fb));
   }

   begin_recording();
   VkClearValue cv;
   memset(&cv, 0, sizeof(cv));
   cv.color.float32[0] = (float)CLEAR_RGBA[0] / 255.0f;
   cv.color.float32[1] = (float)CLEAR_RGBA[1] / 255.0f;
   cv.color.float32[2] = (float)CLEAR_RGBA[2] / 255.0f;
   cv.color.float32[3] = 1.0f;
   VkRenderPassBeginInfo rbi;
   memset(&rbi, 0, sizeof(rbi));
   rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rbi.renderPass = rp;
   rbi.framebuffer = fb;
   rbi.renderArea.extent.width = CANVAS;
   rbi.renderArea.extent.height = CANVAS;
   rbi.clearValueCount = 1;
   rbi.pClearValues = &cv;
   vkCmdBeginRenderPass(g.cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   set_canvas_state();
   const VkPipeline pipe =
      mesh2_pipeline_ex(mesh2_sh[MSH2_VIEW_TASK], mesh2_sh[MSH2_VIEW_MESH], mesh2_sh[MSH2_COL_FS], rp, VK_NULL_HANDLE);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   vkCmdDrawMeshTasksEXT(g.cmd, 1, 1, 1);
   const double ms = mesh2_submit_and_wait(IMG_LAYERED, 2, test);
   mesh2_pipeline_destroy(pipe);
   vkDestroyFramebuffer(g.dev, fb, NULL);
   vkDestroyRenderPass(g.dev, rp, NULL);

   uint8_t red[4], blue[4];
   mesh2_color(red, 200, 40, 40);
   mesh2_color(blue, 40, 40, 200);
   uint32_t bad = 0;
   for (uint32_t l = 0; l < 2u; l++) {
      shape_t sh;
      sh_rect(&sh, 24.0f, 24.0f, 40.0f, 40.0f, l == 0u ? red : blue);
      const uint8_t *img = (const uint8_t *)g.map[BUF_READBACK] + (size_t)l * CANVAS * CANVAS * 4u;
      char name[32];
      snprintf(name, sizeof(name), "multiview[%u]", l);
      bad += verify_image(name, img, &sh, 1);
   }
   report(test, bad, ms);
}

/* 条件渲染的缓冲、推送常量布局与管线：条件值 1、0、1、0 放在一个 16 字节缓冲的四个字里，
 * 每次绘制用不同的偏移与反转标志，所以一次提交里就能运行完四种情况 */
static VkBuffer mesh2_cond_buf;
static VkDeviceMemory mesh2_cond_mem;
static void *mesh2_cond_map;

static void
mesh2_cond_resources_create(void)
{
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = 16u;
   bci.usage = VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, &mesh2_cond_buf));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, mesh2_cond_buf, &req);
   const uint32_t t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other(EXIT_NO_DEVICE, "no HOST_VISIBLE memory type for the conditional rendering buffer");
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, &mesh2_cond_mem));
   VK_TRY(vkBindBufferMemory(g.dev, mesh2_cond_buf, mesh2_cond_mem, 0));
   VK_TRY(vkMapMemory(g.dev, mesh2_cond_mem, 0, VK_WHOLE_SIZE, 0, &mesh2_cond_map));
   static const uint32_t values[4] = {1u, 0u, 1u, 0u};
   memcpy(mesh2_cond_map, values, sizeof(values));
   VkMappedMemoryRange mr;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = mesh2_cond_mem;
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkFlushMappedMemoryRanges(g.dev, 1, &mr));
}

static void
mesh2_cond_resources_destroy(void)
{
   if (mesh2_cond_map != NULL) {
      vkUnmapMemory(g.dev, mesh2_cond_mem);
      mesh2_cond_map = NULL;
   }
   if (mesh2_cond_buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, mesh2_cond_buf, NULL);
   if (mesh2_cond_mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, mesh2_cond_mem, NULL);
   mesh2_cond_buf = VK_NULL_HANDLE;
   mesh2_cond_mem = VK_NULL_HANDLE;
}

/* 四次间接绘制，各用条件渲染的一个字与反转标志：条件值为 1 画第 0 格、为 0 画第 1 格；
 * 带反转标志时条件值为 1 不画第 2 格、为 0 画第 3 格。第 0、3 格有颜色 */
static void
run_mesh2_cond(void)
{
   const char *test = "cond";
   mesh2_begin(test);
   if (!g.have_cond_render) {
      skip_testf(test, "VK_EXT_conditional_rendering is missing or VkPhysicalDeviceConditionalRenderingFeaturesEXT."
                       "conditionalRendering=false (this item draws under conditional rendering)");
      return;
   }
   if (vkCmdDrawMeshTasksIndirectEXT == NULL) {
      skip_testf(test, "VK_EXT_mesh_shader has no vkCmdDrawMeshTasksIndirectEXT entry point (this item draws with it)");
      return;
   }
   if (!mesh2_mesh_ok(test, 4, 2, 4, 0, 0))
      return;

   mesh2_cond_resources_create();
   /* 四条记录都是 (1,1,1)，第 k 次绘制用第 k 条 */
   mesh2_indirect_records(0, 12u, 4u, 1, 1, 1);

   VkPushConstantRange pr;
   memset(&pr, 0, sizeof(pr));
   pr.stageFlags = VK_SHADER_STAGE_MESH_BIT_EXT;
   pr.offset = 0;
   pr.size = sizeof(uint32_t);
   VkPipelineLayoutCreateInfo plci;
   memset(&plci, 0, sizeof(plci));
   plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   plci.pushConstantRangeCount = 1;
   plci.pPushConstantRanges = &pr;
   VkPipelineLayout layout = VK_NULL_HANDLE;
   VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &layout));

   begin_render(FB_SINGLE);
   const VkPipeline pipe =
      mesh2_pipeline_ex(VK_NULL_HANDLE, mesh2_sh[MSH2_COND_MESH], mesh2_sh[MSH2_COL_FS], VK_NULL_HANDLE, layout);
   mesh2_phase("record");
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
   for (uint32_t k = 0; k < 4u; k++) {
      vkCmdPushConstants(g.cmd, layout, VK_SHADER_STAGE_MESH_BIT_EXT, 0, sizeof(uint32_t), &k);
      VkConditionalRenderingBeginInfoEXT cb;
      memset(&cb, 0, sizeof(cb));
      cb.sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT;
      cb.buffer = mesh2_cond_buf;
      cb.offset = 4u * k;
      cb.flags = k >= 2u ? VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT : 0;
      vkCmdBeginConditionalRenderingEXT(g.cmd, &cb);
      vkCmdDrawMeshTasksIndirectEXT(g.cmd, g.buf[BUF_INDIRECT], 12u * k, 1,
                                    sizeof(VkDrawMeshTasksIndirectCommandEXT));
      vkCmdEndConditionalRenderingEXT(g.cmd);
   }
   const double ms = mesh2_submit_and_wait(IMG_SINGLE, 1, test);
   mesh2_pipeline_destroy(pipe);
   vkDestroyPipelineLayout(g.dev, layout, NULL);
   mesh2_cond_resources_destroy();

   shape_t sh[2];
   uint8_t cols[2][4];
   mesh2_cell_colour(0u, cols[0]);
   mesh2_cell_shape(&sh[0], 0u, cols[0]);
   mesh2_cell_colour(3u, cols[1]);
   mesh2_cell_shape(&sh[1], 3u, cols[1]);
   report(test, verify_image(test, (const uint8_t *)g.map[BUF_READBACK], sh, 2), ms);
}

/* -mesh2 组的入口：缺能力时整组逐项 SKIP，否则建模块、运行 17 项、毁模块 */
static void
run_mesh2_group(void)
{
   if (!g.have_mesh || !g.task_feat) {
      const char *why = !g.ext_mesh ? "VK_EXT_mesh_shader missing"
                        : !g.have_mesh
                           ? "VkPhysicalDeviceMeshShaderFeaturesEXT.meshShader=0"
                           : "VkPhysicalDeviceMeshShaderFeaturesEXT.taskShader=0";
      for (int i = 0; i < 17; i++)
         skip_test(mesh2_names[i], why);
      return;
   }
   mesh2_cur_test = "mesh2";
   mesh2_phase("create shader modules");
   mesh2_shaders_create();
   /* ind-one 与 query 的第二笔用 -mesh 组的 mesh_grid 与 mesh_col：-mesh 组没有运行时这两个模块还没有，一并建出来；
    * 整组结束时一起销毁 */
   mesh_shaders_create();
   printf("  mesh2 shaders: mesh2_one_task %.16s mesh2_one_mesh %.16s mesh2_grid_task %.16s mesh2_grid_mesh %.16s\n",
          MESH2_ONE_TASK_SPV_SHA256, MESH2_ONE_MESH_SPV_SHA256, MESH2_GRID_TASK_SPV_SHA256,
          MESH2_GRID_MESH_SPV_SHA256);
   printf("  mesh2 shaders: mesh2_zero_task %.16s mesh2_zero_mesh %.16s mesh2_3d_task %.16s mesh2_3d_mesh %.16s\n",
          MESH2_ZERO_TASK_SPV_SHA256, MESH2_ZERO_MESH_SPV_SHA256, MESH2_3D_TASK_SPV_SHA256, MESH2_3D_MESH_SPV_SHA256);
   printf("  mesh2 shaders: mesh2_payload_task %.16s mesh2_payload_mesh %.16s mesh2_atomic_task %.16s "
          "mesh2_atomic_mesh %.16s\n",
          MESH2_PAYLOAD_TASK_SPV_SHA256, MESH2_PAYLOAD_MESH_SPV_SHA256, MESH2_ATOMIC_TASK_SPV_SHA256,
          MESH2_ATOMIC_MESH_SPV_SHA256);
   printf("  mesh2 shaders: mesh2_order_task %.16s mesh2_order_mesh %.16s mesh2_many_task %.16s "
          "mesh2_many_mesh %.16s mesh_col %.16s\n",
          MESH2_ORDER_TASK_SPV_SHA256, MESH2_ORDER_MESH_SPV_SHA256, MESH2_MANY_TASK_SPV_SHA256,
          MESH2_MANY_MESH_SPV_SHA256, MESH_COL_SPV_SHA256);
   printf("  mesh2 shaders: mesh2_drawid_mesh %.16s mesh2_view_task %.16s mesh2_view_mesh %.16s "
          "mesh2_cond_mesh %.16s\n",
          MESH2_DRAWID_MESH_SPV_SHA256, MESH2_VIEW_TASK_SPV_SHA256, MESH2_VIEW_MESH_SPV_SHA256,
          MESH2_COND_MESH_SPV_SHA256);
   fflush(stdout);
   run_mesh2_one();
   run_mesh2_grid();
   run_mesh2_zero();
   run_mesh2_3d();
   run_mesh2_payload();
   run_mesh2_atomic();
   run_mesh2_order();
   run_mesh2_many();
   run_mesh2_ind_one();
   run_mesh2_ind_multi();
   run_mesh2_ind_zero();
   run_mesh2_ind_count();
   run_mesh2_ind_task();
   run_mesh2_ind_many();
   run_mesh2_query();
   run_mesh2_multiview();
   run_mesh2_cond();
   mesh2_cur_test = "mesh2";
   mesh2_phase("destroy shader modules");
   mesh2_shaders_destroy();
   mesh_shaders_destroy();
   /* 之后的组不更新 g_step：不让它们的崩溃记到任务段组的最后一项名下 */
   g_step = "test groups";
}
