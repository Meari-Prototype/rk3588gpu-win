// gpu-win/mesa/tests/vkgeom/xfb_gs.geom：有几何着色器的流输出，两条流各写一个缓冲
//
// 每个输入三角形往 0 号流发 3 个点（位置进 0 号缓冲），往 1 号流发 3 个点（固定颜色进 1 号缓冲）。
// 两条流各有自己的计数缓冲与查询序号（vkCmdBeginQueryIndexedEXT 的 index 是流号）。
// 每个流每发一个顶点调用一次 EndStreamPrimitive：点的图元在每发一个顶点后结束。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_gs.geom -o xfb_gs.spv
//   python ../tools/spv2h.py xfb_gs.spv xfb_gs_spv.h xfb_gs_spv
#version 450

layout(triangles) in;
layout(points, max_vertices = 6) out;

layout(location = 0, stream = 0, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 s0_pos;
layout(location = 1, stream = 1, xfb_buffer = 1, xfb_offset = 0, xfb_stride = 16) out vec4 s1_col;

void main() {
   for (int i = 0; i < 3; i++) {
      gl_Position = gl_in[i].gl_Position;
      gl_PointSize = 1.0;
      s0_pos = gl_in[i].gl_Position;
      EmitStreamVertex(0);
      EndStreamPrimitive(0);
      s1_col = vec4(1.0, 0.5, 0.25, 1.0);
      EmitStreamVertex(1);
      EndStreamPrimitive(1);
   }
}
