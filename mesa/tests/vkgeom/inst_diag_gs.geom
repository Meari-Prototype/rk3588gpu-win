// gpu-win/mesa/tests/vkgeom/inst_diag_gs.geom：逐实例属性的诊断用几何着色器
//
// 画法与 gs_inst_pt.geom 相同：每个输入点输出一个边长 12 像素的方块，颜色取顶点段传来的那一个。
// 另把顶点段交来的实例号与两个属性原值写进存储缓冲（布局与程序里的 DIAG_* 一致）：
//   store[s]           按槽 s = 实例号 & 7 原子加 1：这个实例号被几何段见到几次
//   store[16 + s*8 + k] 记录：k = 0 实例号，1～2 位置 x、y，3～5 颜色 r、g、b（都按位存），
//                      6 gl_PrimitiveIDIn，7 固定标记 0x1D1A6000
// 实现可以多运行几何段（例如按输出顶点重运行），同一调用写的记录相同，所以只按"同一实例号
// 的记录"读；次数由程序拿 1 个实例的绘制标定。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O inst_diag_gs.geom -o inst_diag_gs.spv
//   python ../tools/spv2h.py inst_diag_gs.spv inst_diag_gs_spv.h inst_diag_gs_spv
#version 450

layout(std430, set = 0, binding = 0) buffer Store { uint store[]; };

layout(points) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 v_col[];
layout(location = 1) flat in uint v_inst[];
layout(location = 2) in vec2 v_pos[];
layout(location = 0) out vec3 g_col;

void main() {
   const uint s = v_inst[0] & 7u;
   const uint r = 16u + s * 8u;
   atomicAdd(store[s], 1u);
   store[r + 0u] = v_inst[0];
   store[r + 1u] = floatBitsToUint(v_pos[0].x);
   store[r + 2u] = floatBitsToUint(v_pos[0].y);
   store[r + 3u] = floatBitsToUint(v_col[0].r);
   store[r + 4u] = floatBitsToUint(v_col[0].g);
   store[r + 5u] = floatBitsToUint(v_col[0].b);
   store[r + 6u] = uint(gl_PrimitiveIDIn);
   store[r + 7u] = 0x1D1A6000u;

   const float h = 0.1875;
   vec2 c = gl_in[0].gl_Position.xy;
   gl_Position = vec4(c.x - h, c.y - h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y - h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x - h, c.y + h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y + h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
