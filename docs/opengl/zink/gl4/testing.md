# OpenGL 4.x 的测试

本文件写 `glprobe` 四个子命令的判定、电脑与开发板上的运行方法，以及验证记录。图样与逐项判据见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。

## 构建与运行

1. 构建 x64 档（电脑上用）：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only glprobe,glprobe_test
   ```

   结果：生成 `mesa\tests\out\x64\glprobe.exe` 与 `glprobe_test.exe`，编译与链接 0 警告。

2. 构建 ARM64 档（开发板用）：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only glprobe
   ```

   结果：生成 `mesa\tests\out\arm64\glprobe.exe`。

3. 电脑上直接运行，使用系统 `opengl32.dll` 找到的驱动。

4. 开发板上把 exe 复制到驱动包的 `vulkan\` 目录。同目录有 `opengl32.dll` 与 `libgallium_wgl.dll` 时使用本项目的 OpenGL 库。

5. 屏幕：程序仅建一个 256×256 的隐藏窗口，不调 `ShowWindow`，不调 `SwapBuffers`。`-caps` 不画任何东西；`-tess`、`-fp64`、`-gl4` 画进 64×64 的帧缓冲对象后读回。屏上不出现画面。

6. 看门狗：`-t <毫秒>` 修改时限，缺省 60000。超时打印 `TIMEOUT` 段，退出码 4。

## `-caps` 的判定

- 核心配置与兼容配置各建一次上下文。每个配置先从请求 4.6 向下试到 3.2，第一个建成的留下。
- 核心配置的 `GL_VERSION` 必须等于按版本要求表得出的最高级。不等时判 `FAIL`，并打印两个值。
- 兼容配置仅要求上下文建成。
- 通过条件：两项 `PASS`，末行 `RESULT pass=2 fail=0 exit=0`；没有缺口时没有 `GLP-GAP` 行。
- 开发板上的判据：核心与兼容两种配置的 `GL_VERSION` 都是 4.6，没有 `GLP-GAP` 行，末行 `fail=0`。
- 另一个判据：不放 Mesa 的 `opengl32.dll`、在系统 opengl32 一路运行时，结果与放驱动包时相同。

## `-tess` 的判定

上下文低于 4.0 或没有 `GL_ARB_tessellation_shader` 时，五项全记 `SKIP reason=no_tess`。

| 子测试 | 判据 |
|---|---|
| `tess_quads_4` | 四边形域、级别 4：32 个图元；中心像素颜色 `(130,130,0)`，容差 ±3 |
| `tess_tri_3` | 三角形域、级别 3：13 个图元 |
| `tess_tri_4` | 三角形域、级别 4：24 个图元 |
| `tess_iso_3x5` | 等值线、外级别 (3, 5)：15 条线段 |
| `tess_primid` | 一次绘制四个补丁，四个象限中心的红通道为 0、60、120、180，容差 ±1 |

- 图元数由 OpenGL 4.6 第 11.2.2 节的环形结构决定，五组都用等间距与整数级别，计数固定。
- 通过条件：末行 `RESULT pass=5 fail=0 exit=0`。

## `-fp64` 的判定

- `fp64_compute` 需要 4.3 与 `GL_ARB_compute_shader`，不满足时记 `SKIP reason=no_compute`。
- `fp64_vs_attrib` 需要 4.1 与 `GL_ARB_vertex_attrib_64bit`，不满足时记 `SKIP reason=no_vertex_attrib_64bit`。
- 判法：

  | 运算 | 判法 |
  |---|---|
  | 加、减、乘、`floor`、`fract`、`float(a)`、整数转双精度、`a0 + 1e-10` | 与 IEEE 754 双精度的期望位型逐位相同 |
  | 除、平方根、`fma` | 逐位相同，或相对误差不超过 2^-40 |
  | 期望值是次正规数的一项 | 精确值或 0 都接受 |
  | 第 1 组的 `a/b` | 必须是正无穷 |

- 不符时打印组号、运算名、期望与实得。每组打印一行 `FP64 group=<i> ms=<毫秒>`，耗时仅作性能参照，不判。
- 通过条件：末行 `RESULT pass=2 fail=0 exit=0`。
- 六组耗时记入本文件的验证记录。

## `-gl4` 的判定

上下文版本低于某一级时，该级的两个子测试记 `SKIP reason=gl_<主><次>`。颜色每通道容差 ±2，计数逐值相同。

| 子测试 | 级 | 判据 |
|---|---|---|
| `gl40_cube_array` | 4.0 | 立方体数组第 1 层的 +X 面为绿，第 0 层为黑 |
| `gl40_sample_shading` | 4.0 | 4 倍多重采样解析后中心红通道 128 |
| `gl41_viewport_array` | 4.1 | 四个视口对应的象限红通道 0、60、120、180 |
| `gl41_tex_limits` | 4.1 | 建 16384×4 与 2048×2×2 的纹理各采样一次为蓝，没有 GL 错误 |
| `gl42_image_store` | 4.2 | 计数器 4096；图像逐像素等于坐标编码 |
| `gl42_bptc` | 4.2 | 没有 GL 错误；解码颜色 (254,0,128,254) |
| `gl43_compute_ssbo` | 4.3 | 存储缓冲的和为 32640 |
| `gl43_texture_view` | 4.3 | 先读后采样与先采样后读两种次序下，整数读回视图、按原格式读回原纹理、经整数视图采样都与原数据逐字节相同 |
| `gl44_buffer_storage` | 4.4 | 持久映射写入的三角形内为 (0,200,100)，角落为底色 |
| `gl44_clear_texture` | 4.4 | 清成 (10,20,30,40)，逐字节相同 |
| `gl45_cull_distance` | 4.5 | 被剔除的三角形所在象限为底色 |
| `gl45_dsa` | 4.5 | 直接状态访问建的纹理与原数据相同 |
| `gl46_indirect_count` | 4.6 | 计数为 2：前两个象限有色，第三个为底色 |
| `gl46_polygon_offset_clamp` | 4.6 | 钳住偏移后下半幅通过深度测试，上半幅不通过 |

- 除 `gl43_compute_ssbo` 外，每个子测试各建帧缓冲对象，前一项失败不影响后一项。
- `gl43_texture_view` 在视图上把缩小与放大过滤都设为 `GL_NEAREST`：视图是新的纹理对象，过滤参数取缺省值，不继承原纹理（OpenGL 4.6 第 8.18 节）；整数格式在过滤不是 `NEAREST` 时纹理不完整（第 8.17 节），对不完整纹理的 `texelFetch` 结果未定义（第 11.1.3.2 节）。zink 对不完整纹理读出 0，有的驱动不检查完整性，两者都符合规范。
- `gl43_texture_view` 用两对纹理，按两种次序各测一次：
  - 先读后采样：新建的原纹理与视图不经采样，先整数读回视图（`raw_first_mismatch`），再按原格式读回原纹理（`raw_first_base_mismatch`）。zink 在这个次序下于读回的 blit 中第一次见到整数格式，在 blit 内把原纹理换成可变格式的图像并拷贝内容。
  - 先采样后读：经视图采样（`image_mismatch`），再整数读回视图（`raw_mismatch`），再按原格式读回原纹理（`base_mismatch`）。zink 在绑定采样视图时换图。
  - OpenGL 4.6 第 8.11.4 节的读回与纹理完整性、采样状态无关，两种次序必须得到同样的数据。
- 读数的判读：只有整数读回不为 0 时，数据仍在、整数视图的读法有误；按原格式读回也不为 0 时，换成可变格式图像的过程丢了数据。两种次序结果不同时，问题与换图发生的位置（blit 内或绑定采样视图时）有关。
- 经视图采样（`image_mismatch`）与两次按原格式读回都为 0、只有两次整数读回不为 0 时，换图与视图本身都正确，失败在整数读回所走的 blit 这一段：mesa 把视图 blit 进一张 `R32G32B32A32_UINT`、用途为渲染目标的暂存纹理再映射读出，zink 对这次 blit 用 `u_blitter` 画一次。已判定的根因是这次绘制的片段输出类型为浮点、与整数附件不符，见 [design.md](design.md#根因：片段输出的类型与渲染目标不符)。改动后仍失败时，按[分段取证](#纹理视图整数读回的分段取证)再往下分。
- 通过条件：末行 `RESULT pass=14 fail=0 exit=0`。

### 纹理视图整数读回的分段取证

只有整数读回不符、其余读数为 0 时，在开发板的会话 0、驱动包的 `vulkan\` 目录下依次运行下面三次，每次只设一个环境变量，运行完清掉：

1. 让 mesa 不走 blit，改用计算着色器或映射读回：

   ```
   $env:MESA_COMPUTE_PBO = '1'; .\glprobe.exe -gl4; Remove-Item Env:MESA_COMPUTE_PBO
   ```

   `MESA_COMPUTE_PBO` 置上后，`st_init_pbo_helpers`（`src/mesa/state_tracker/st_pbo.c`）置 `force_compute_based_texture_transfer`，`st_GetTexSubImage`（`src/mesa/state_tracker/st_cb_texture.c`）开头即转到非 blit 的一支：先由 `st_GetTexSubImage_shader` 以计算着色器读视图写缓冲，不成时由 `_mesa_GetTexSubImage_sw` 映射纹理、在主机上换格式。这一支不建暂存渲染目标，不经 `u_blitter`。这一支的转换参数布局缺陷已修正（见 [design.md](design.md#MESA_COMPUTE_PBO=1%20一支)），修正前在电脑上经 NVIDIA 的 Vulkan 驱动运行同样得到全 0（见验证记录）。下表第 1 行的判读只在这一支通过时成立。

2. 让 PanVK 把全部图像建成线性排布：

   ```
   $env:PANVK_DEBUG = 'linear'; .\glprobe.exe -gl4; Remove-Item Env:PANVK_DEBUG
   ```

3. 取 zink 编出的全部着色器（`u_blitter` 的片段着色器在其中），输出很长，重定向到文件：

   ```
   $env:ZINK_DEBUG = 'nir'; .\glprobe.exe -gl4 *> glp-zink-nir.txt; Remove-Item Env:ZINK_DEBUG
   ```

判读（看 `GLP-GL4 name=gl43_texture_view` 的 `raw_first_mismatch=`、`raw_mismatch=` 两行与 `TEST gl43_texture_view` 一行）：

| 第 1 次 | 第 2 次 | 归属 |
|---|---|---|
| `PASS`，两项 `raw_*` 都是 `0 of 4096` | — | 失败在 blit 这一段：`u_blitter` 画进 `R32G32B32A32_UINT` 暂存纹理的那一次绘制没有写出数据，或片段着色器取到的纹素在视图之外（越界取数读到 0），或这张渲染目标用途的暂存纹理映射读回出错。三种可能用第 2、3 次的输出与[排障](troubleshooting.md)一行所列的探针补项分开 |
| `FAIL`，读数与原样相同 | — | 不在 blit 这一段：计算与映射两条路径读同一个视图也得 0，与经视图采样通过不一致，要查的是视图在 blit 以外的读法 |
| — | `PASS` | 与 PanVK 的图像排布有关（128 位每像素的渲染目标与拷贝两侧的排布） |

第 3 次的输出里找输入为 `usampler2D`、输出为 `uvec4` 的片段着色器（`u_blitter` 的整数拷贝着色器），记下它取纹素用的是 `txf` 还是 `tex`、坐标来自哪个输入变量及其插值方式，与 `util_make_fragment_tex_shader`（`src/gallium/auxiliary/util/u_simple_shaders.c`）对照。

## 开发板上的步骤

1. 安装含 OpenGL 库与 Vulkan 驱动的驱动包。

2. 把 `mesa\tests\out\arm64\glprobe.exe` 复制到驱动包的 `vulkan\` 目录。

3. 在会话 0 运行 `-caps`：

   ```
   .\glprobe.exe -caps
   ```

4. 运行 `-tess`：

   ```
   .\glprobe.exe -tess
   ```

5. 运行 `-fp64`：

   ```
   .\glprobe.exe -fp64
   ```

6. 运行 `-gl4`：

   ```
   .\glprobe.exe -gl4
   ```

7. 按上面各节核对末行与 `GLP-` 行。`-fp64` 的每组耗时写入验证记录。

8. 在 `C:\rock5t\tmp\` 下另运行一次 `-caps`，该目录不放 Mesa 的 `opengl32.dll`。结果应与第 3 步相同。

## 单元测试

`glprobe_test` 覆盖 `-caps`、`-tess`、`-fp64`、`-gl4` 用到的纯函数：

- 版本串与 GLSL 版本串的解析，含空串与无法解析的串。
- 扩展查找按整词；一个扩展位的多个别名任一命中即满足。
- 纹理边长到层级数的换算。
- 按版本要求表计算最高级与缺口，输入用开发板实测的常量（16383、16383、14 级、10 级）：期望 `reached=4.0`、缺口 4 项；四项改为满足下限后期望 `reached=4.6`、缺口 0。
- 细分颜色的容差与四个补丁的象限中心。
- 双精度的比较规则：逐位相同、相差 1 个最低位、次正规数与 0、正无穷与最大有限数、相对误差的 2^-41 与 2^-39。
- BPTC 数据块的长度、模式与端点。

运行：

```
mesa\tests\out\x64\glprobe_test.exe
```

结果：末行 `glprobe_test: PASS (0 checks failed)`。构建 x64 档时脚本编完即运行该程序。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | —（电脑，系统 OpenGL，NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`） | `-caps`：核心与兼容配置 `reached=4.6`、没有缺口，`RESULT pass=2 fail=0 exit=0`。 |
| 2026-11-27 | 30.0.1127.1549（开发板，系统 opengl32 经 ICD 注册加载） | `-caps`：核心与兼容配置都是 `reached=4.6 first_missing=none`，版本串 `4.6 (Core Profile) Mesa 26.0.8`、`4.6 (Compatibility Profile) Mesa 26.0.8`，GLSL `4.60`，渲染器 `zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))`。 |
| 2026-11-27 | —（电脑，系统 OpenGL，NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`） | `-tess`：5 项通过，`RESULT pass=5 fail=0 exit=0`。 |
| 2026-11-27 | —（电脑，系统 OpenGL，NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`，硬件双精度） | `-fp64`：2 项通过；加、减、乘、`floor`、`fract`、`float(a)`、整数转双精度逐位相同，除、平方根、`fma` 在相对误差 2^-40 以内；每组耗时 2.375、0.128、0.113、0.051、0.063、0.070 ms。 |
| 2026-11-27 | —（电脑，系统 OpenGL，NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`） | `-gl4`：14 项通过，`RESULT pass=14 fail=0 exit=0`。 |
| 2026-11-28 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan；临时让 zink 在报 `shaderFloat64` 的设备上也走软件双精度） | `-fp64`：`RESULT pass=2 fail=0 exit=0`；`a0+uDelta` 的读数与开发板相同。 |
| 2026-11-28 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan） | `-gl4`：视图不设 `GL_NEAREST` 时 `gl43_texture_view` 的 `image_mismatch bytes=16255 of 16384`（不完整纹理读出 0）；设后 `image_mismatch`、`raw_mismatch`、`base_mismatch` 都为 0，`RESULT pass=14 fail=0 exit=0`。 |
| 2026-11-28 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan，Vulkan 同步校验层打开） | 视图不设 `GL_NEAREST` 时，zink 在整数读回的 blit 内换可变格式图像，`raw_mismatch=0 of 4096`；同步校验层没有报告冒险。开发板在同一次序下 `raw_mismatch=4096 of 4096`、读回全为 0。 |
| 2026-11-28 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan） | 两种次序的新探针：`raw_first_mismatch`、`raw_first_base_mismatch`、`image_mismatch`、`raw_mismatch`、`base_mismatch` 都为 0，`RESULT pass=14 fail=0 exit=0`；系统 OpenGL（`4.6.0 NVIDIA 610.88`）结果相同。 |
| 2026-11-28 | 30.0.1128.1454（开发板，ARM64 与 x64 的 `glprobe`，各在原样、`PANVK_DEBUG=noafbc`、`ZINK_DEBUG=noreorder`、`PANVK_DEBUG=sync` 下运行） | 8 次读数逐字相同：`raw_first_mismatch=4096 of 4096`（第一处 `pixel=(0,0) value=0,0,0,0 expect=0,0,128,255`）、`raw_first_base_mismatch bytes=0`、`image_mismatch bytes=0`、`raw_mismatch=4096 of 4096`、`base_mismatch bytes=0`；其余 13 项通过，`RESULT pass=13 fail=1 exit=1`。MESA 日志没有 zink 的 blit 拒绝行与回退行。结论：两种次序下换图与视图采样都正确，三种开关都不改变结果，失败推断在整数读回的 blit 这一段（见上文的判读与分段取证）。同一次运行的 `gl42_image_store` 用同一种整数读回读 `GL_RGBA32UI` 纹理（由 `imageStore` 写入的存储图像；格式与读回格式相同，走映射读回，不经 blit），读数 `image_mismatch=0`，说明存储图像用途的 128 位每像素图像映射读回正常；渲染目标用途的暂存纹理的读回未覆盖。 |
| 2026-11-28 | 30.0.1128.2109（开发板，ARM64 的 `glprobe`，原样、`MESA_COMPUTE_PBO=1`、`PANVK_DEBUG=linear`、`ZINK_DEBUG=nir` 各一次） | 四次读数逐字相同：`raw_first_mismatch=4096 of 4096`（第一处 `pixel=(0,0) value=0,0,0,0 expect=0,0,128,255`）、`raw_first_base_mismatch bytes=0 of 16384`、`image_mismatch bytes=0 of 16384`、`raw_mismatch=4096 of 4096`，`RESULT pass=13 fail=1 exit=1`，内核日志没有 E 行与页错误。`ZINK_DEBUG=nir` 取到 `u_blitter` 的片段着色器 `TTN1`：采样器 `usampler2D`，`(uint32)txf` 的结果写进类型为 `vec4` 的 `out_0`，`untyped_color_outputs: true`。 |
| 2026-11-29 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan） | `ZINK_DEBUG=spirv`：这次 blit 的片段着色器输出 `OpVariable %_ptr_Output_v4float`，`OpImageFetch %v4uint` 的结果经 `OpBitcast %v4float` 写出。`VK_LAYER_KHRONOS_validation`（SDK 1.4.363.0）没有关于输出类型与附件格式的报告。原样 `RESULT pass=14 fail=0 exit=0`；`MESA_COMPUTE_PBO=1` 下 `raw_first_mismatch=4096 of 4096`、`raw_mismatch=4096 of 4096`（第一处 `value=0,0,0,0`），`RESULT pass=13 fail=1 exit=1`，与开发板相同。 |
| 2026-11-29 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan） | 这次 blit 的片段着色器输出 `OpVariable %_ptr_Output_v4uint`，`OpImageFetch %v4uint` 的结果直接写出。`-gl4` 的 `RESULT pass=14 fail=0 exit=0`，`-caps` 的 `RESULT pass=2 fail=0 exit=0`，`-tess` 的 `RESULT pass=5 fail=0 exit=0`。 |
| 2026-11-29 | 30.0.1129.546（开发板，ARM64 与 x64 的 `glprobe`，会话 0） | 整数读回的 blit 片段着色器改为直接写整数输出之后：不设开关与 `MESA_COMPUTE_PBO=1` 都是 `RESULT pass=14 fail=0 exit=0`，`gl43_texture_view` `raw_first_mismatch=0 of 4096`、`raw_mismatch=0 of 4096`；内核日志 E 行 0 |
| 2026-11-29 | —（电脑，本项目 x64 OpenGL 库，`GALLIUM_DRIVER=zink`，NVIDIA Vulkan） | `struct pbo_data` 为 16 字节（`clang-cl -Xclang -fdump-record-layouts`），`channels`～`bits4` 在第 12～15 字节；`MESA_COMPUTE_PBO=1` 与原样两次 `raw_first_mismatch=0 of 4096`、`raw_mismatch=0 of 4096`，都是 `RESULT pass=14 fail=0 exit=0`。 |
