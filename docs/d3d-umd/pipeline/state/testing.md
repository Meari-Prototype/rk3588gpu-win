# 管线状态的测试

## 单元测试

本模块状态的翻译要建 CSO，覆盖靠开发板上的探针。视口与裁剪框的槽位与硬件并集、深度偏移按图元的开关、绑定入口的槽上限截断是纯函数，另有主机单测：

| 单测 | 覆盖什么 |
|---|---|
| `pan_depth_bias`（`pan_depth_bias_test.c`，注册在 `src/gallium/drivers/panfrost/meson.build`，开 panfrost 与单测的 x64 档） | D3D10/11 前端的光栅状态（置 `offset_tri` 与 `offset_line`）：实心模式三角形开、线与点关，偏移取开发板实测的 Tropics 阴影图 DepthBias 125 与 SlopeScaledDepthBias 2.437707；只给斜率偏移；两项都为 0；线框模式（三角形照 `offset_tri`，线与点一律不开：展开的线偏移在几何着色器里加，同一状态下的真正线图元按功能规范 15.10 节不加）。D3D9 前端的光栅状态（只置 `offset_tri`）：线框与点填充时三角形照 `offset_tri`、线与点不开，实心模式的线与点关。两面填充模式不同；条带、邻接与补丁图元经 `u_reduced_prim` 后的取值 |
| `d3d10umd_tess_shader`（`TessShaderPolicy_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build`，套件 `d3d10umd-d3d11`） | 绑定入口的槽上限截断：资源视图 128、采样器 16、API 常量缓冲 14 与流输出目标 4 四个上限上逐上限核界内、末槽恰好一个、部分越界截到剩余槽位、起槽越界与坏大个数一个不绑（`CheckSlotRange`）；流输出目标的两步逐组核绑与清的个数（`CheckSoTargets`，`SoSetTargets` 与单测共用） |
| `pan_viewport_array`（`pan_viewport_array_test.c`，两处注册：`src/panfrost/lib/kmod/meson.build` 供默认 x64 单测档，`src/gallium/drivers/panfrost/meson.build` 供开 panfrost 的档） | 区间夹到 0～15 号槽（个数 0、1、2、16、17 与起始槽）；绘制取几个槽；视口号 0、15、16、`0xFFFFFFFF` 越界取 0；写入后的活动个数；视口数组的记录格式与取值（dwm 的 1920×1080 视口、探针的两个视口、未设视口的全 0、深度上下限相等）；按视口号取记录的字节偏移（个数 0、1、16，下标 0、15、16、`0xFFFFFFFF`，两个半条）；顶点程序用的活动个数（0、1、2、16、17 截到 16）；单视口时框与深度同改前逐值相同（dwm 的 1920×1080 视口）；两个视口与 16 个条带的并集；空框不参与并集；深度范围取并与倒置范围 |

## 开发板测试

工具是包内的 `d3d11probe`（`mesa/tests/d3d11probe/d3d11probe.c`）。覆盖本模块的项：

| 探针项 | 覆盖什么 |
|---|---|
| `draw_solid` | 只靠 `SV_VertexID` 的绘制：无输入布局的输入装配、视口、光栅化、默认深度模板态的屏蔽 |
| `vb_draw` | 输入布局、顶点缓冲、视口与裁剪：内点在三角里、外点在清屏色 |
| `clear_readback` | 渲染目标的清除与读回，用来区分"没画上"与"GPU 没写" |

1. 运行缺省套。

   ```
   d3d11probe -t 60000
   ```

   结果：`RESULT pass=8 fail=0 exit=0`，其中 `draw_solid` 与 `vb_draw` 是 PASS。

2. 运行功能等级 10_1 的套，看多渲染目标与双源（见[多渲染目标与双源混合](../mrt-dual-source/testing.md)）。

   ```
   d3d11probe -fl101 -t 60000
   ```

- 判定要看像素值：`px0..3` 全 0 表示 GPU 没写，等于清屏色表示没画上。
- 多视口的 16 个视口与裁剪框由 `fl11probe` 的 `opt_vp16` 覆盖（`docs/d3d11/validation/probe-fl/README.md`），本模块的 `d3d11probe` 只设一个视口。
- 深度偏移由 `fl11probe -lod` 的四项覆盖，都画在离屏目标上，没有可见画面：
  - `depth_bias`：D24 与 D32F 上常量偏移、斜率偏移的生效与符号。
  - `depth_bias_line`、`depth_bias_point`：同一个带 DepthBias +1000 的光栅状态下依次画三角形、线或点、三角形，线与点不加偏移，前后两个三角形加偏移；光栅状态只设一次，因此同时覆盖"只换图元时重发深度模板描述符"。电脑上 `-warp`、NVIDIA 与 Intel 的硬件驱动都是这个结果。
  - `depth_bias_wireline`：同一个带 DepthBias +1000、FillMode WIREFRAME 的光栅状态下依次画三角形、线、三角形（三角形的三条边都在 16×16 的区域内）。线框三角形的边是"线框模式画的线"，加偏移，边上的像素红；`LINELIST` 的线是真正的线图元，填充模式只作用于三角形，不加偏移，像素绿。依据是功能规范 15.10 节 "Depth Bias is not applied to any point or line primitives, except for lines drawn in wireframe mode"。

  ```
  fl11probe -lod -only depth_bias,depth_bias_line,depth_bias_point,depth_bias_wireline
  ```

  结果（电脑 x64 `-warp`）：四项 PASS，`RESULT pass=6 fail=0 skip=0`；`depth_bias_line` 的细节为 `D24: DepthBias +1000 skipped on lines, applied to the triangles before and after`，`depth_bias_wireline` 的细节为 `D24 wireframe: DepthBias +1000 skipped on line primitives, applied to the wireframe triangle edges before and after`。
- 线框与点填充（多边形模式几何着色器，见 design.md 的"线框与点填充"）的上板对照，判据都是与 `-warp` 逐像素相同：
  - 正反面：剔除关闭、线框填充下画一个正面与一个背面三角形，像素着色器按 `SV_IsFrontFace` 输出两种颜色，背面三角形的线是背面色。
  - 多视口：两个大小不同的视口、线框填充、SlopeScaledDepthBias 非 0，几何着色器写视口号 1；记下 1 号视口里线的深度读回与 WARP 的差。差不为 0 时按 PanVK 的做法给几何链补逐视口的缩放。
  - D3D9 线框与点填充：d3d9probe `-states` 的线框相与点填充相画面与 WARP 相同；带 `D3DRS_DEPTHBIAS` 的线框绘制深度读回与改前的回归基线相同（偏移由几何着色器按原三角形加）；`D3DRS_CULLMODE` 为 `D3DCULL_CCW` 时背面三角形的边与顶点不画。
  - D3D10/11 在 WIREFRAME 填充下画的真正线图元：`fl11probe -lod -only depth_bias_wireline` 在开发板上 PASS（线不加偏移，两个线框三角形的边加偏移）。
  - 应用几何着色器输出三角形带：线框填充下画成线框，与 WARP 相同；同一笔带流输出时流输出记录的是三角形（与实心填充时的记录逐字节相同）。
  - 顶点着色器带流输出、线框填充：画成线框，流输出记录与实心填充时相同。
  - 细分输出三角形、几何槽是只做流输出的域对象：画成线框，流输出记录与实心填充时相同。

单测 `pan_tess_compile`（`pan_tess_compile_test.c` 的 `run_polygon_facing_case`）核对线框正反面的两侧：多边形模式几何着色器在键的 `facing` 为真时 4 个输出顶点各写一次朝向槽、为假时不写；读 `SV_IsFrontFace` 的像素着色器经 `panfrost_nir_lower_fs_polygon_facing` 之后不剩 `load_front_face`、读一次朝向槽，两侧的固定槽掩码都只有朝向槽，VAR1 的槽号相同，产物能编。

单测 `pan_tess_compile` 的 `run_wireframe_gs_case` 核线框几何着色器的改写（输入取 TriangleStream 的两种常见写法：一个三角形 3 个顶点、一个四边形 4 个顶点；剔除与绕向取 `D3D11_RASTERIZER_DESC` 的缺省值）：输出拓扑是线带、最多输出顶点数是 4 × (n − 2)、每个原来的 `EmitVertex` 换成 4 个 `EmitVertex` 与 1 个 `CutVertex`、朝向写 4 × n 次、流输出声明去掉、poly 仍能拆成各段；两条流时只留送光栅化的那一条；结果不被读的 SSBO 写去掉、结果被读的原子留下；输出线带与送光栅化的流不是程序写的流时回 NULL 并给原因。同一用例另核多边形模式几何着色器的带邻接三角形输入只读第 0、2、4 个顶点。`run_point_fill_gs_case` 核点填充：键按 D3D9 前端的光栅状态（两面 POINT、剔除背面、`clip_halfz`、只置 `offset_tri`，深度附件 D24S8）构造，`point_mode` 与偏移的定点常数 16 × 2^-24 照建；多边形模式几何着色器输出点、每个三角形 3 个顶点、点大小各搬一次；由应用几何着色器改写的一份输出点、最多 3 × (n − 2) 个顶点、每个原来的 `EmitVertex` 换成 3 个。单测 `pan_sidefx` 的 `test_wireframe_passes` 按 64 种组合核遍数的规则，`test_polygon_fill_mode` 按四种填充模式两两组合核两面不同时取哪一种。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-23 | 0.0.1023.206 | 缺省套 8/8，`draw_solid` 与 `vb_draw` 通过 |
| 2026-10-13 | UMD 20261013-004402（包 0.0.1012.2358 换件） | 深度模板态按附件屏蔽后，缺省套 8/8 |
| 2026-10-14 | UMD 20261014-002509（包 0.0.1012.2358 换件） | 视口与裁剪框的截断生效：`Num=0 Clear=0` 时输出 `nothing to set`，没调驱动 |
