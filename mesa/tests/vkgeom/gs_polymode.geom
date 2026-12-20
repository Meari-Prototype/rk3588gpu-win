// gpu-win/mesa/tests/vkgeom/gs_polymode.geom：vkgeom 的 gs-polymode-line 与 gs-polymode-point 两项的几何着色器
//
// 用途：应用自己绑了几何着色器时，几何段输出的三角形仍要按管线的多边形模式（LINE、POINT）画，
// 并按 cullMode 剔除背面。这一段不读输入的位置与颜色，每次调用输出同样的两条条带，所以
// "顶点段直接接几何段"与"细分之后接几何段"两种来源画出的图像相同，程序用同一套判据。
//   条带 A：左半幅一个矩形，像素坐标 (4.5,8.5)～(28.5,56.5)。顶点按条带顺序给：左上、左下、右上、右下，
//           两个三角形 (左上, 左下, 右上) 与 (左下, 右下, 右上)，对角线是左下到右上。Vulkan 帧缓冲坐标
//           y 向下，这两个三角形在屏幕上是逆时针，正面取 VK_FRONT_FACE_COUNTER_CLOCKWISE 时是正面。
//   条带 B：右半幅一个三角形 (36.5,8.5) (60.5,8.5) (48.5,56.5)，屏幕上是顺时针，同一正面方向下是背面，
//           cullMode = VK_CULL_MODE_BACK_BIT 时整块被剔除。
// 顶点都取在像素中心（i+0.5）：线框的水平与竖直边正好穿过像素中心，点模式下每个顶点正好一个像素。
// 像素坐标按 64×64 画布换算成 NDC（p / 32 - 1），换算在 float 下是精确的。
// 不写 gl_PointSize：写它要 shaderTessellationAndGeometryPointSize；输出图元是三角形条带，
// 规范不要求写。PanVK 报 polygonModePointSize = false，多边形模式 POINT 的点大小按 1。
// 颜色是常量 (230, 210, 40)，与程序里的 YELLOW_RGBA 相同。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_polymode.geom -o gs_polymode.spv
//   python ../tools/spv2h.py gs_polymode.spv gs_polymode_spv.h gs_polymode_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 7) out;

layout(location = 0) out vec3 g_col;

// 像素坐标换算成 NDC，与程序的 ndc_x、ndc_y 相同
vec4 px(float x, float y) {
   return vec4(x / 32.0 - 1.0, y / 32.0 - 1.0, 0.0, 1.0);
}

void emit(float x, float y) {
   gl_Position = px(x, y);
   // 输出变量不会跨 EmitVertex 保留，每个顶点都要重写颜色
   g_col = vec3(230.0, 210.0, 40.0) / 255.0;
   EmitVertex();
}

void main() {
   // 条带 A：正面矩形
   emit(4.5, 8.5);
   emit(4.5, 56.5);
   emit(28.5, 8.5);
   emit(28.5, 56.5);
   EndPrimitive();
   // 条带 B：背面三角形
   emit(36.5, 8.5);
   emit(60.5, 8.5);
   emit(48.5, 56.5);
   EndPrimitive();
}
