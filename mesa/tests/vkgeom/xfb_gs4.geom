// gpu-win/mesa/tests/vkgeom/xfb_gs4.geom：有几何着色器的流输出，4 条流各写一个缓冲
//
// 每个输入三角形往 0～3 号流各发 3 个点，位置分别进 0～3 号缓冲。
// 用来传入满 VkPhysicalDeviceTransformFeedbackPropertiesEXT 的流号 0～3，并逐个流查写入的图元数。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_gs4.geom -o xfb_gs4.spv
//   python ../tools/spv2h.py xfb_gs4.spv xfb_gs4_spv.h xfb_gs4_spv
#version 450

layout(triangles) in;
layout(points, max_vertices = 12) out;

layout(location = 0, stream = 0, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 s0_pos;
layout(location = 1, stream = 1, xfb_buffer = 1, xfb_offset = 0, xfb_stride = 16) out vec4 s1_pos;
layout(location = 2, stream = 2, xfb_buffer = 2, xfb_offset = 0, xfb_stride = 16) out vec4 s2_pos;
layout(location = 3, stream = 3, xfb_buffer = 3, xfb_offset = 0, xfb_stride = 16) out vec4 s3_pos;

void main() {
   for (int i = 0; i < 3; i++) {
      gl_Position = gl_in[i].gl_Position;
      gl_PointSize = 1.0;
      s0_pos = gl_in[i].gl_Position;
      EmitStreamVertex(0);
      EndStreamPrimitive(0);
      s1_pos = gl_in[i].gl_Position;
      EmitStreamVertex(1);
      EndStreamPrimitive(1);
      s2_pos = gl_in[i].gl_Position;
      EmitStreamVertex(2);
      EndStreamPrimitive(2);
      s3_pos = gl_in[i].gl_Position;
      EmitStreamVertex(3);
      EndStreamPrimitive(3);
   }
}
