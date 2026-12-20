// gpu-win/mesa/tests/vkgeom/tess_primid_gs.geom：tess-primid-gs 的几何着色器
//
// 直通：把细分出来的三角形原样发出（级别 1 时整个补丁就是一个三角形），颜色取
// gl_PrimitiveIDIn：R = (gl_PrimitiveIDIn % 3) * 0.25 + 0.25，G = 0.25，B = 0。
// 细分之后几何段读到的应当是补丁号；读到别的（比如全局调用号）时三个补丁颜色错。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_primid_gs.geom -o tess_primid_gs.spv
//   python ../tools/spv2h.py tess_primid_gs.spv tess_primid_gs_spv.h tess_primid_gs_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) out vec3 g_col;

void main() {
   float r = float(gl_PrimitiveIDIn % 3) * 0.25 + 0.25;
   for (int i = 0; i < 3; i++) {
      gl_Position = gl_in[i].gl_Position;
      g_col = vec3(r, 0.25, 0.0);
      EmitVertex();
   }
   EndPrimitive();
}
