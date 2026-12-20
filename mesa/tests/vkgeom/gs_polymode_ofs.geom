// gpu-win/mesa/tests/vkgeom/gs_polymode_ofs.geom：vkgeom 的 gs-polymode-switch 一项的几何着色器
//
// 用途：同一个命令缓冲里依次绑多边形模式 LINE、FILL、POINT 三条管线（同一个几何段），各画一笔，
// 看每一笔都按自己的多边形模式画。三笔要落在不同位置，所以这一段按输入三角形第一个顶点的位置
// 摆放：以它为左上角输出一个 14×40 像素的矩形（左上、左下、右上、右下四个顶点的三角形条带，
// 两个三角形在屏幕上都是逆时针）。程序让第一个顶点落在像素中心，矩形的四个顶点也在像素中心。
// 颜色是常量 (230, 210, 40)，与程序里的 YELLOW_RGBA 相同。不写 gl_PointSize，理由同 gs_polymode.geom。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_polymode_ofs.geom -o gs_polymode_ofs.spv
//   python ../tools/spv2h.py gs_polymode_ofs.spv gs_polymode_ofs_spv.h gs_polymode_ofs_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) out vec3 g_col;

// 宽 14、高 40 像素，按 64×64 画布换算成 NDC（每像素 1/32）
const vec2 SIZE = vec2(14.0, 40.0) / 32.0;

void emit(vec2 p) {
   gl_Position = vec4(p, 0.0, 1.0);
   g_col = vec3(230.0, 210.0, 40.0) / 255.0;
   EmitVertex();
}

void main() {
   vec2 tl = gl_in[0].gl_Position.xy;
   emit(tl);
   emit(tl + vec2(0.0, SIZE.y));
   emit(tl + vec2(SIZE.x, 0.0));
   emit(tl + SIZE);
   EndPrimitive();
}
