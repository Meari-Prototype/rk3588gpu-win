// gpu-win/mesa/tests/vkgeom/gs_polymode_inv.geom：vkgeom 的 gs-polymode-inv 一项的几何着色器
//
// 用途：同 gs_polymode.geom，几何段改为实例化（invocations = 2）。0 号调用输出条带 A（左半幅的正面
// 矩形，两个三角形），1 号调用输出条带 B（右半幅的背面三角形），坐标、顶点序与颜色都与
// gs_polymode.geom 相同，程序用同一套判据（gs_polymode_check）。驱动把实例化展开成同一次调用里的
// 循环时，两个调用的输出要各自按多边形模式换成线或点，并各自按 cullMode 剔除。
// 不写 gl_PointSize，理由同 gs_polymode.geom。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_polymode_inv.geom -o gs_polymode_inv.spv
//   python ../tools/spv2h.py gs_polymode_inv.spv gs_polymode_inv_spv.h gs_polymode_inv_spv
#version 450

layout(triangles, invocations = 2) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) out vec3 g_col;

// 像素坐标换算成 NDC，与程序的 ndc_x、ndc_y 相同
vec4 px(float x, float y) {
   return vec4(x / 32.0 - 1.0, y / 32.0 - 1.0, 0.0, 1.0);
}

void emit(float x, float y) {
   gl_Position = px(x, y);
   g_col = vec3(230.0, 210.0, 40.0) / 255.0;
   EmitVertex();
}

void main() {
   if (gl_InvocationID == 0) {
      // 条带 A：正面矩形
      emit(4.5, 8.5);
      emit(4.5, 56.5);
      emit(28.5, 8.5);
      emit(28.5, 56.5);
   } else {
      // 条带 B：背面三角形
      emit(36.5, 8.5);
      emit(60.5, 8.5);
      emit(48.5, 56.5);
   }
   EndPrimitive();
}
