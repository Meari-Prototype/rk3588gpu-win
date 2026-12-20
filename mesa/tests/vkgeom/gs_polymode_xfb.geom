// gpu-win/mesa/tests/vkgeom/gs_polymode_xfb.geom：vkgeom 的 gs-polymode-xfb 一项的几何着色器
//
// 用途：应用几何着色器带流输出、多边形模式为 LINE 时，流输出捕获的是几何段输出的三角形（每图元
// 3 个顶点），光栅化的才是换出的线。这一段不读输入，每次调用输出一条 4 个顶点的三角形带（左半幅
// 的矩形，坐标与 gs_polymode.geom 的条带 A 相同）：左上、左下、右上、右下。
//   - 流输出：0 号缓冲步长 16 字节，每个顶点写 gl_Position 的同一个值（o_pos）。规范按三角形带
//     分解出的三角形写：provoking 顶点取第一个时是 (左上, 左下, 右上) 与 (左下, 右下, 右上)，
//     共 2 个图元、6 个顶点。
//   - 光栅化：程序里管线不剔除，LINE 下矩形四条边与对角线有颜色、内部是清屏色。
// 顶点都取在像素中心（i+0.5），像素坐标按 64×64 画布换算成 NDC（p / 32 - 1），换算在 float 下是
// 精确的。颜色是常量 (230, 210, 40)，与程序里的 YELLOW_RGBA 相同。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_polymode_xfb.geom -o gs_polymode_xfb.spv
//   python ../tools/spv2h.py gs_polymode_xfb.spv gs_polymode_xfb_spv.h gs_polymode_xfb_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) out vec3 g_col;
layout(location = 1, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 o_pos;

// 像素坐标换算成 NDC，与程序的 ndc_x、ndc_y 相同
vec4 px(float x, float y) {
   return vec4(x / 32.0 - 1.0, y / 32.0 - 1.0, 0.0, 1.0);
}

void emit(float x, float y) {
   gl_Position = px(x, y);
   o_pos = gl_Position;
   // 输出变量不会跨 EmitVertex 保留，每个顶点都要重写
   g_col = vec3(230.0, 210.0, 40.0) / 255.0;
   EmitVertex();
}

void main() {
   emit(4.5, 8.5);
   emit(4.5, 56.5);
   emit(28.5, 8.5);
   emit(28.5, 56.5);
   EndPrimitive();
}
