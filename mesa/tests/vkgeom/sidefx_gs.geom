// gpu-win/mesa/tests/vkgeom/sidefx_gs.geom：有副作用的几何着色器
//
// 几何段做两件有副作用的事，判据都从存储缓冲读回：
//   1. 按调用号写一个槽：store[gl_PrimitiveIDIn] = gl_PrimitiveIDIn * 7 + 3。同一个输入图元运行多次调用时
//      写的是同一个值，所以程序按"每个图元号只有一个取值"核对；实现可能多运行调用（越界挡线程、空图元），
//      多出来的调用写到的槽程序不判。
//   2. 原子加 1：每次调用加一次，程序按"不少于输入图元数"判（实现可以多运行，不能少运行）。
// 输出的图元是输入的三角形原样：位置与颜色都不变，所以带几何段与不带几何段画出来的画面相同。
// 槽数上限 4096 与程序里的 SIDEFX_STORE_LEN 一致；超过上限的线程不写，免得越界。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O sidefx_gs.geom -o sidefx_gs.spv
//   python ../tools/spv2h.py sidefx_gs.spv sidefx_gs_spv.h sidefx_gs_spv
#version 450

layout(std430, set = 0, binding = 0) buffer Store { uint store[]; };
layout(std430, set = 0, binding = 1) buffer Counters { uint counter; };

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   const uint n = uint(gl_PrimitiveIDIn);
   if (n < 4096u)
      store[n] = n * 7u + 3u;
   atomicAdd(counter, 1u);

   for (int i = 0; i < 3; i++) {
      gl_Position = gl_in[i].gl_Position;
      g_col = v_col[i];
      EmitVertex();
   }
   EndPrimitive();
}
