// gpu-win/mesa/tests/vkgeom/tess_big.tesc：vkgeom 细分组 tess-instances-big 的外壳着色器
//
// 做法照 CTS 的 dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug：一次绘制 524288 个
// 实例，每个实例一个 4 控制点的补丁。实例号除以 8 的商模 8 等于 7 的补丁（每 64 个里的
// 最后 8 个，占八分之一）细分级别给 1，其余给 0（不出图元）。画出来的 65536 个补丁按
// 序号排成 256×256 格，每格一个小方块，铺满整幅画面。
//
// 与那条用例的三处不同：
// - 画布是 64×64（用例是 128×128），一格是四分之一个像素；
// - 每格向右移四分之一格、向下移半格，像素中心因此落在小方块内部（离左边四分之三
//   格、离上边半格），不在方块的边与对角线上。用例的像素中心正好落在四个方块的公共
//   顶点上，结果取决于光栅化对共边的取舍；这里判的是每个实例有没有画出来，不判那条
//   规则；
// - 没有 barrier()。用例在写细分级别之前调一次 barrier()；电脑上的 Intel UHD
//   Graphics 770（驱动报 api 1.4.323）只要外壳着色器里有 barrier()，这一笔就一个图元
//   都不出（barrier() 放在开头、级别之前、末尾都一样，去掉就画满），不能作参照。
//   barrier() 的降低由驱动的离线单测与那条用例本身核对。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_big.tesc -o tess_big_tesc.spv
//   python ../tools/spv2h.py tess_big_tesc.spv tess_big_tesc_spv.h tess_big_tesc_spv
#version 450

layout(vertices = 4) out;

layout(location = 0) in vec3 v_col[];
layout(location = 1) in uint v_inst[];
layout(location = 0) out vec3 tc_col[];

void main() {
   tc_col[gl_InvocationID] = v_col[gl_InvocationID];
   gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;

   uint inst = v_inst[gl_InvocationID];
   if (inst % 64u / 8u == 7u) {
      uint index = (inst / 64u) * 8u + inst % 8u;
      const uint grid = 256u;
      vec2 cell = vec2(index % grid, index / grid) + vec2(0.25, 0.5);
      vec2 pos = cell + gl_out[gl_InvocationID].gl_Position.xy;
      gl_out[gl_InvocationID].gl_Position.xy = pos / float(grid) * 2.0 - 1.0;

      gl_TessLevelOuter = float[4](1.0, 1.0, 1.0, 1.0);
   } else {
      gl_TessLevelOuter = float[4](0.0, 0.0, 0.0, 0.0);
   }
   gl_TessLevelInner = float[2](0.0, 0.0);
}
