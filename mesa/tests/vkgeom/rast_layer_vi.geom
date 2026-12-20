// gpu-win/mesa/tests/vkgeom/rast_layer_vi.geom：非多视图渲染里读视图号用例的几何段
//
// 把输入三角形原样输出，三个顶点都写 gl_Layer = 2：图元只画进 4 层帧缓冲的第 2 层。
// 层号取 2 而不取 0，是为了让"片元段把层号当成视图号"能看出来（层号 0 与视图号 0 分不开）。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_layer_vi.geom -o rast_layer_vi.spv
//   python ../tools/spv2h.py rast_layer_vi.spv rast_layer_vi_spv.h rast_layer_vi_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   for (int i = 0; i < 3; i++) {
      gl_Layer = 2;
      gl_Position = gl_in[i].gl_Position;
      g_col = v_col[i];
      EmitVertex();
   }
   EndPrimitive();
}
