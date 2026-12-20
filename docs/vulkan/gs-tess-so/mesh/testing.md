# 网格着色模拟的测试

本文件写网格着色模拟的离线单测、`vkgeom -mesh` 与 `-mesh2` 的命令与期望、开发板判据与验证记录。

- 文档号：`VK-GTS-MESH`。

## 离线单测

单测只在 x64 主机上编，不建设备，输入是 `glslc` 编出的真实 SPIR-V，形状取着色器声明里实际出现的上限。构建目录用 `mesa\build\a-vk-x64`，源码用 `mesa\src\mesa-a`：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src mesa\src\mesa-a -BuildDir mesa\build\a-vk-x64 -Target "panvk_mesh_layout_test panvk_mesh_plan_test panvk_mesh_caps_test panvk_nir_lower_mesh_test panvk_nir_lower_task_test panvk_clip_cull_test panvk_cmd_gs_params_test panvk_nir_lower_poly_test panvk_passthrough_gs_test panvk_polygon_mode_gs_test panvk_shader_binary_env_test panvk_shader_cache_key_test panvk_cache_uuid_test"
```

编完后逐个运行 `<构建目录>\src\panfrost\vulkan\<目标>.exe`。末行：

| 目标 | 覆盖什么 | 末行 |
|---|---|---|
| `panvk_mesh_layout_test` | 七个布局用例（A～G）的步长、偏移、槽次序与槽大小；十个组号还原；七个网格核对；开发板派发 `(4,2,3)` 一例（24 个组号还原、一批 `(0,24)`、144 个光栅段顶点、批内各组的槽起点）；拒绝条件；类型与 16 位掩码；布局序列化往返 | `RESULT pass (0 failure(s))` |
| `panvk_mesh_plan_test` | 控制块各字段的偏移与两份前缀和参数的位置；控制区、任务区、批数上限与 heap 字节数；七种 payload 字节数下的记录步长、`T`、网格区起点与 `B`；九个批计划用例（含 0 与上限）；组数规则的九个用例；压缩查找（三角与线两组累计值，共 14 个顶点号）；任务映射的 9 个线性号；前缀和内核只读的三项字段偏移 | `RESULT pass (0 failure(s))` |
| `panvk_mesh_caps_test` | 12 个开关用例：9 个是 `RK_VK_MESH` 的取值（未设、`1`、`0`、`2`、空字符串、`' 0'`、`'0 '`，另加 `RK_VK_GS=0` 下未设与 `1` 各一），另 3 个是 v9、v12、v13 各一；只有正好是 `0` 时关闭，其余取值与未设一样打开。两档 `maxFramebufferLayers` 与 `maxMultiviewViewCount`（256/8、2048/32）下的全部属性；报出的名字 | `RESULT pass (0 failure(s))` |
| `panvk_nir_lower_mesh_test` | 六份真实 SPIR-V（A、A 的 16 位变体、C、D、F，以及与 `vkgeom` 的 `mesh-grid` 逐字节相同的 H）的主段降低：布局、槽头与剔除位清零、组号还原、屏障、16 位零扩展、编出非空二进制；有任务段时的记录查找与 payload 读（两组记录的初值、`task_groups = 2/3`）；末尾的顶点数数组与三条计数（三角 `np=[2,0,3,1,2]`、累计 `[6,6,15,18,24]`；线 `np=[4,4,0,1]`、累计 `[8,16,16,18]`）；光栅段的槽次序、标量写掩码、除数的立即数、压缩后的顶点号二分（最多 16 轮）、编出非空二进制；最大顶点数超限的拒绝。H 另按 `(4,2,3)` 逐组执行：派发组号与本地调用号代成常数后折叠，核对两批（从线性组 0 起 24 组、从线性组 10 起 14 组）每组的位置、颜色（`gl_WorkGroupID` 与 `gl_NumWorkGroups` 的取值）、索引与剔除字落在本组槽内的地址；sysval 改从推常量读时（除数不是常数）也编出非空二进制 | `RESULT pass (0 failure(s))` |
| `panvk_nir_lower_task_test` | 四份真实任务 SPIR-V（`task-basic`、`task-noemit`、`task-big`、`task-atomic`）的降低：payload 换成全局内存的读、写与原子（地址落在 `task_off + 组号 × stride + 16` 的记录里）；记录头写入与 `mesh_total` 原子加；组数规则的九个数；任务组号还原与 `gl_NumWorkGroups`；payload 的显式化幂等；三条拒绝（payload 超过 16384 字节、工作组超过 128 个调用、读写自己的输出）。另核对准备内核的 NIR：阶段为计算、工作组 1×1×1、`DRAW` 与 `AFTER_TASK` 两种模式的四个用例分支（含 `(4,2,3)` 总数 24 与 4096 按 1023 分批） | `RESULT pass (0 failure(s))` |
| `panvk_mesh_compile_test` | `vkgeom -mesh` 的全部 16 项，表驱动、每项一行：网格段与片元段（`mesh_col`、`mesh_ppcol`、`mesh_primid_fs` 之一）用开发板上同一份 SPIR-V，管线布局与 `vkgeom` 相同（`mesh-ssbo` 一个集合，0 号绑定为只对网格阶段可见的存储缓冲，推送常量 `{MESH, 0, 16}`；其余项没有集合与推送常量）。经离线设备（开发板的 GPU 参数）与驱动的 `compile_shader_variants` 走完整编译链，每项先编片元段，网格段收片元段的 `noperspective` 与读图元号两项。每项核对：两段二进制非空；主段工作组等于网格段声明的 `local_size`，每组调用数不超过 `pan_compute_max_thread_count` 按主段工作寄存器数与开发板线程参数（每核 2048、每组 1024、每核寄存器 0x10000）计算的上限；布局的最大顶点数、最大图元数与图元顶点数等于网格段的声明，`slot_B` 不为 0 且等于 `panvk_mesh_layout_init` 按同一组槽计算的值；两段的 sysval 位图落在图形 sysval 结构之内，按录制打包推常量的规则写出的字数等于 FAU 总数且不超过 64；主段只读 `mesh.heap_cell`；`mesh-ssbo` 的主段 `used_set_mask` 为 `0x1`、动态缓冲 0 个、读到推送常量。每项打印四行 `info`（片元段、主段、光栅段与布局），共 64 行。另编两份任务段（`task_basic` 的 4 字节 payload 与 `task_big` 的 16384 字节）：核对编成一个计算变体、带 `is_task` 标记、payload 字节数记在着色器上、sysval 只用 `heap_cell`、二进制非空。`mesh-tri` 与 `mesh-batch` 另打印七步编译耗时，只打印、不判定。最后编一对普通顶点与片元程序并打印序列化二进制的 SHA-256，网格与任务阶段的改动不应改变它们 | `panvk_mesh_compile: all checks passed` |
| `panvk_clip_cull_test` | 网格阶段同时写裁剪与剔除距离时不把剔除并进裁剪；真实 GLSL 编出的网格 SPIR-V | `RESULT pass (0 failure(s))` |
| `panvk_cmd_gs_params_test` | 顶点/分块子队列的阶段掩码含网格与任务两位 | `panvk_cmd_gs_params: all checks passed` |
| `panvk_nir_lower_poly_test` | 几何着色器的降低与光栅段 | `RESULT pass (0 failure(s))` |
| `panvk_passthrough_gs_test`、`panvk_polygon_mode_gs_test` | 直通几何着色器与多边形模式变体 | `RESULT pass (0 failure(s))` |
| `panvk_shader_binary_env_test` | 着色器二进制的环境 | `panvk_shader_binary_env: all checks passed` |
| `panvk_shader_cache_key_test` | 着色器二进制的缓存键 | `panvk_shader_cache_key: all checks passed` |
| `panvk_cache_uuid_test` | 二进制格式版本 12 的缓存 UUID | `panvk_cache_uuid: all checks passed` |
| `panvk_draw_vertex_sysvals_test` | 绘制准备里硬件顶点阶段推常量的脏位判定：开发板实测的 `vkgeom -mesh` 形状（顶点着色器指针为空，光栅段位图 `{0x00000000, 0x0000200c}`，脏位图 `{0x0ffffe70, 0x00000008}`）取光栅段的位图、判为重打包；普通绘制、网格优先、两者都没有 | `RESULT pass (0 failure(s))` |
| `panvk_viewport_array_test` | 视口数组要不要分配：1 个视口、只有网格阶段读数组时要分配；元操作的绘制不算应用的网格着色器 | `RESULT pass (0 failure(s))` |

四个网格单测按 `panvk_nir_lower_poly_test.c` 末尾的写法打印末行。exe 的退出码非 0 即失败。

单测里的期望值由规范与一份算式脚本给出，脚本的输出不在版本管理内。理由是：布局、heap 划分与压缩查找的期望值手工推导容易出错，脚本能按同一算式重新计算；测试文件里只保留计算出的常数。

`tests\mesh_shaders\` 的 GLSL 用 `glslc --target-env=vulkan1.2 -fshader-stage=mesh` 编成 `.spv`，再用 `mesa\tests\tools\spv2h.py` 生成 `*_spv.h`，命令写在各文件头。目标环境用 1.2 的理由见[测试着色器的目标环境](design.md#测试着色器的目标环境)：`vkgeom` 按 Vulkan 1.2 建实例，1.3 目标编出的 SPIR-V 1.6 触发两条校验错误。

`tests\mesh_shaders\vkgeom_*.spv` 是从 `mesa\tests\vkgeom\` 逐字节复制的 `vkgeom` 网格段与片元段，名字前加 `vkgeom_`，头文件同样由 `spv2h.py` 生成，头里记着 sha256。`vkgeom` 打印的 `mesh shaders:` 摘要列出其中 13 份，这 13 份的 sha256 前 16 位与摘要相同；摘要未列出的 `mesh_count`、`mesh_cull`、`mesh_lines`、`mesh_points`、`mesh_zero` 与 `mesa\tests\vkgeom\` 下的同名 `.spv` 逐字节相同。`mesh-grid` 不使用 `vkgeom_*.spv`，沿用已有的 `mesh_shaders\mesh_grid.spv`，它与 `mesa\tests\vkgeom\mesh_grid.spv` 逐字节相同。`vkgeom` 的着色器改了之后，要重新复制并重新生成头文件。

## 测试程序 `vkgeom`

`mesa\tests\vkgeom\vkgeom.c` 是零依赖的离屏 Vulkan 程序。画布固定 64×64，颜色附件用 `R8G8B8A8_UNORM`，提交后拷进读回缓冲逐像素比对。`-mesh` 组有 16 项，每项一个图形管线（网格段 + 片元段，没有顶点输入），清屏色 `(20,20,30,255)`。

| 项 | 网格段 | 期望 |
|---|---|---|
| `mesh-tri` | 1 组，4 顶点、2 个三角组成 `x[8,24) y[8,24)` 的方块 | 方块内为 `(40,200,70)`，其余为清屏色 |
| `mesh-grid` | `DispatchMesh(4,2,3)`，组 `(x,y,z)` 画第 `x + 4y + 8z` 个 8×8 格 | 24 个格逐个正确；`y ≥ 24` 为清屏色 |
| `mesh-perprim` | 2 个三角共用一条对角边，每图元颜色不同 | 两个三角各一种颜色，与 provoking vertex 无关 |
| `mesh-cull` | 4 个方块共 8 个三角，第 2、4 个方块的图元写 `gl_CullPrimitiveEXT` | 第 1、3 个方块有颜色，第 2、4 个为清屏色 |
| `mesh-count` | 先画一次填满 heap，再画 `SetMeshOutputsEXT(12,6)` 的 3 个方块 | 只有 3 个方块有颜色 |
| `mesh-zero` | `DispatchMesh(8,1,1)`，奇数号组输出 0 个图元 | 第 0、2、4、6 格有颜色 |
| `mesh-lines` | `OutputLinesEXT`，4 条水平线 | 每条线所在行有颜色，上下两行为清屏色 |
| `mesh-points` | `OutputPoints`，8 个点、`gl_PointSize = 4` | 每个点覆盖的 4×4 方块有颜色 |
| `mesh-layer` | 4 层二维数组图像，每图元写 `gl_Layer` | 每层整幅为该层颜色 |
| `mesh-viewport` | 4 个视口各占画布一角，每图元写 `gl_ViewportIndex` | 四角各一种颜色 |
| `mesh-primid` | 每图元写 `gl_PrimitiveID = 100 + 图元号`，片元段读回它 | 第 n 个方块两个三角的红色分量为 `(2n)×12+40` 与 `(2n+1)×12+40` |
| `mesh-clip` | `gl_ClipDistance[0] = x_ndc` | 左半为清屏色，右半有颜色，边界 1 像素不判 |
| `mesh-wg128` | 工作组 128，经共享内存与 `barrier()` 交换相邻调用的坐标 | 32 个格都有颜色；交换出错时格内出现清屏色 |
| `mesh-ssbo` | 顶点位置从存储缓冲读，颜色取推送常量 | 4 个方块为推送常量的颜色 |
| `mesh-batch` | 4096 组，每组覆盖一个像素，颜色由组号计算 | 4096 个像素逐个正确；`-v` 下打印从录制到读回的毫秒数 |
| `mesh-order` | 3 组画同一大方块，颜色依次不同；第 2 组另画一个中心方块 | 大方块为第 3 组的颜色，中心方块为第 2 组第二个图元的颜色 |

整组需要 `VK_EXT_mesh_shader` 与 `meshShader`。缺时 16 项全部 `SKIP` 并写 `VK_EXT_mesh_shader missing`；各项另按输出顶点数、图元数、工作组调用数、层数、视口数、裁剪距离等能力判，不足时单项 `SKIP` 并写字段与取值。`-mesh` 不进“不给选择开关时运行的全部组”：网格着色只在打开了网格着色的驱动上有意义，缺省组的计数保持与现有文档一致。

`mesh-batch` 的期望只由组号决定：在原生实现上没有分批，在 PanVK 上分成三批，像素值相同。批的大小随设备打开的特性变化：`vkgeom` 建设备时打开驱动报出的 `multiViewport`，驱动给没写视口号的网格着色器补写每图元的视口号，256 个图元的输出槽从 36928 字节增加到 41024 字节，一批从 1816 组减少到 1635 组，三批为 1635、1635、826 组。不打开 `multiViewport` 时三批为 1816、1816、464 组。

### `-mesh2` 组的 17 项

`-mesh2` 组每项一个图形管线（任务段 + 网格段 + 片元段；`ind-one`、`ind-multi`、`ind-zero`、`ind-count` 与 `cond` 没有任务段），画布与清屏色同 `-mesh`，片元段与 `-mesh` 组共用 `mesh_col.frag`。前 8 项是直接绘制，后 9 项覆盖两条间接命令、查询、多视图与条件渲染。

| 项 | 任务段与网格段 | 期望 |
|---|---|---|
| `task-one` | 1 个任务工作组，12 字节 payload；网格 4 个调用、4 顶点、2 个三角组成 `x[8,24) y[8,24)` | 方块内为 `(40,200,70)` |
| `task-grid` | 任务 `(2,2,1)`，任务 `(tx,ty)` 的线性号 `t = tx + 2ty` 派生 `(2,1,1)`；组画第 `2t + x` 个 8×8 格 | 8 个格的颜色 `(40+50t, 40+100x, 70)` 逐个正确 |
| `task-zero` | `(8,1,1)` 个任务，只有偶数号任务派生 1 组 | 第 0、2、4、6 格有颜色 |
| `task-3d` | 1 个任务派生 `(3,2,2)`；组按三维组号画第 `x + 3y + 6z` 格 | 12 个格的颜色 `(40+60x, 40+80y, 40+120z)` 逐个正确 |
| `task-payload` | 128 个调用写满 16384 字节 payload，网格段 128 个调用逐字核对 | 全对时方块为绿色，否则为红色 |
| `task-atomic` | 32 个调用对 payload 的同一个字原子加 1 | 网格段读到 32 时绿色，否则红色 |
| `task-order` | 3 个任务派生的组都画 `x[8,56) y[8,56)`，颜色依次红、绿、蓝 | 方块为蓝色（第 3 个任务的组） |
| `task-many` | 4096 个任务各派生 1 组，每组盖住一个像素；任务号取 payload | 像素 `(g mod 64, g div 64)` 的颜色为 `((37g) mod 200 + 40, (11g) mod 200 + 40, 40 + 50 × (g div 1024))` |
| `ind-one` | 一条间接记录 `(4,2,3)`，网格段用 `-mesh` 组的 `mesh_grid` | 与 `mesh-grid` 的 24 个格相同 |
| `ind-multi` | 3 条记录、步长 32、各 `(1,1,1)`；网格段按 `gl_DrawID` 画第 0、1、2 格 | 前三格有颜色，其余清屏色 |
| `ind-zero` | 2 条记录、步长 12；第一条 `(0,1,1)` 不派发，第二条 `(1,1,1)` 画第 1 格（`gl_DrawID` 照样加一） | 只有第 1 格有颜色 |
| `ind-count` | 计数缓冲的三次绘制：计数 2、`maxDrawCount` 4 画 2 次；计数 5、3 画 3 次；计数 0、4 不画 | 三次读回的彩色格数依次是 2、3、0 |
| `ind-task` | 带任务段的间接绘制，参数 `(2,2,1)`，两段与 `task-grid` 相同 | 与 `task-grid` 的 8 个格相同 |
| `ind-many` | 带任务段的间接绘制，参数 `(4096,1,1)`，两段与 `task-many` 相同 | 与 `task-many` 的 4096 个像素相同 |
| `query` | 一次 `task-grid`（任务 128 个调用、网格 32 个调用、16 个图元）与一次 `mesh-grid`（无任务段，0、96、48） | 三个读数依次是 `128`、`32`、`16` 与 `0`、`96`、`48` |
| `multiview` | 视图掩码 `0b11` 的渲染通道、两层图像；网格段按 `gl_ViewIndex` 画同一个方块 | 第 0 层红 `(200,40,40)`，第 1 层蓝 `(40,40,200)` |
| `cond` | 四次间接绘制，各用条件渲染缓冲的一个字与反转标志；条件值 `{1,0,1,0}`，第 3、4 次带反转 | 第 0 格与第 3 格有颜色 |

整组需要 `VK_EXT_mesh_shader`、`meshShader` 与 `taskShader`。缺时 17 项全部 `SKIP` 并写 `VK_EXT_mesh_shader missing`、`VkPhysicalDeviceMeshShaderFeaturesEXT.meshShader=0` 或 `VkPhysicalDeviceMeshShaderFeaturesEXT.taskShader=0`；各项另按任务工作组调用数与 payload 上限、任务派发网格的计数上限、网格输出与共享内存的上限判。只在后 9 项用到的能力按项判：多条间接记录要 `multiDrawIndirect`，计数缓冲要 `VK_KHR_draw_indirect_count`，三个读数要 `pipelineStatisticsQuery` 与 `meshShaderQueries`，多视图要 `multiview` 与 `multiviewMeshShader`，条件渲染要 `VK_EXT_conditional_rendering`。`-mesh2` 同样不进缺省组：任务段只在打开了任务段的驱动上有意义。

## 在电脑上运行

1. 编 x64 与 ARM64 两个版本的测试程序：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vkgeom -Src mesa\src\mesa-a
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vkgeom -Src mesa\src\mesa-a
   ```

   结果：末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` 与 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64`。

2. 在 NVIDIA 设备上运行网格组：

   ```
   mesa\tests\out\x64\vkgeom.exe -mesh --validate -d 0
   ```

   结果：16 项全部 `PASS`，末两行

   ```
   VALIDATION errors=2 warnings=2 perf=0
   RESULT pass=16 fail=0 skip=0 exit=7 device="NVIDIA GeForce RTX 4070 SUPER"
   ```

3. 在 Intel 设备上运行网格组：

   ```
   mesa\tests\out\x64\vkgeom.exe -mesh --validate -d 1
   ```

   结果：16 项全部 `SKIP (VK_EXT_mesh_shader missing)`，末两行

   ```
   VALIDATION errors=2 warnings=1 perf=0
   RESULT pass=0 fail=0 skip=16 exit=7 device="Intel(R) UHD Graphics 770"
   ```

4. 在 NVIDIA 设备上运行任务与网格组：

   ```
   mesa\tests\out\x64\vkgeom.exe -mesh2 --validate -d 0
   ```

   结果：17 项全部 `PASS`，末行

   ```
   RESULT pass=17 fail=0 skip=0 exit=7 device="NVIDIA GeForce RTX 4070 SUPER"
   ```

   校验错误仍是基线 2 条 `VUID-RuntimeSpirv-maintenance4-06817`，`exit=7` 由它产生。

5. 在 Intel 设备上运行任务与网格组：

   ```
   mesa\tests\out\x64\vkgeom.exe -mesh2 --validate -d 1
   ```

   结果：17 项全部 `SKIP (VK_EXT_mesh_shader missing)`，末行

   ```
   RESULT pass=0 fail=0 skip=17 exit=7 device="Intel(R) UHD Graphics 770"
   ```

6. 运行不给选择开关的全部组，确认其余组没有变化：

   ```
   mesa\tests\out\x64\vkgeom.exe --validate -d 0
   ```

   结果：`RESULT pass=98 fail=0 skip=2 exit=7`；跳过的 2 项是 `gs-polymode-smoothlines`（`driverID=4 is not VK_DRIVER_ID_MESA_PANVK (20): smoothLines=VK_FALSE is only required of PanVK`）与 `raster-sloc-16`（`VkPhysicalDeviceLimits.framebufferColorSampleCounts=0xf does not include VK_SAMPLE_COUNT_16_BIT`）。

> 注意：上面几条 `VALIDATION errors=2` 是 2 条 `VUID-RuntimeSpirv-maintenance4-06817`，由缺省组的两个着色器触发，在缺省组、`-stats`、`-mesh` 与 `-mesh2` 几种运行里都出现。`exit=7` 是校验层报错时的退出码，不是网格组引入的失败。

设备序号按 `vkEnumeratePhysicalDevices` 的顺序；程序启动时打印每台设备的名字与网格着色支持情况。查不通过的原因时加 `-v` 打整幅判定图（`' '` 不判、`'.'` 对、`'#'` 错），加 `-o <目录>` 把读回图存成 BMP。

### 崩溃行

`vkgeom` 在进程中途结束时打印一行崩溃行，没有 `RESULT` 行。崩溃行有两种：

| 崩溃行 | 何时打印 | 退出码 |
|---|---|---|
| `CRASH: exception 0x<异常码> in step '<步骤>'` | 未处理的异常，例如访问违例（0xc0000005）。由 `SetUnhandledExceptionFilter` 装的过滤器打印 | 异常码 |
| `CRASH: abort in step '<步骤>'` | 断言失败或调用 `abort()`，包括驱动 DLL 里的断言。标准错误另有一行 `Assertion failed: <表达式>, file <文件>, line <行号>`（断言时） | 0xc0000409 |

断言与 `abort()` 不经过异常过滤器。UCRT 的 `abort()` 先发出 `SIGABRT` 信号，处理函数返回后再结束进程。`SIGABRT` 是由 `abort` 调用触发的信号，取值为 22 [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\ucrt\signal.h:35]。`signal` 函数为指定信号安装处理函数 [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\ucrt\signal.h:62]。`abort` 与 `_set_abort_behavior` 都声明在 `stdlib.h` 中，`_CALL_REPORTFAULT`（0x2）是 `_set_abort_behavior` 的一个标志位 [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\ucrt\stdlib.h:60-70]。头文件没有写明该标志位的作用。当该标志位置位时，`abort()` 在处理函数返回后调用 `__fastfail` 结束进程，退出码为 0xc0000409 [推断]。该推断的依据是电脑上实测的退出码。`vkgeom` 用 `signal(SIGABRT, …)` 另装一个处理函数，打印 `CRASH: abort` 行。处理函数返回后，仍由 CRT 结束进程，退出码不变。驱动 DLL 与 `vkgeom` 都按"混合 CRT"链接：`/MT` 编译，链接系统的 `ucrtbase.dll`，共用同一份 `signal` 与 `abort`。电脑上已在 x64 实测：exe 安装处理函数，另一个用同样编译与链接参数的 DLL 中 `assert` 失败。此时 exe 的处理函数打印 `CRASH: abort` 行，退出码为 0xc0000409。开发板 ARM64 上驱动 DLL 中的断言同样打印这一行，开发板上未实测 [推断]。

标准输出经管道或重定向到文件时是全缓冲，`abort()` 不刷新缓冲。`vkgeom` 每打印一行 `TEST` 即刷新标准输出，崩溃处理函数在写崩溃行之前也先刷新：进程中途结束时，已判完的各项与 `-v` 下已打印的判定图都在输出里。

`-mesh` 组里步骤写成 `<项名>: <阶段>`，例如 `CRASH: exception 0xc0000005 in step 'mesh-grid: create pipeline'`、`CRASH: abort in step 'mesh-ssbo: create pipeline'`。阶段如下：

| 阶段 | 包含的调用 |
|---|---|
| `record` | 开始录制、开渲染通道、绑管线与 `vkCmdDrawMeshTasksEXT`（驱动在这里录制主段派发与光栅段绘制） |
| `create pipeline` | `vkCreateGraphicsPipelines`（驱动在这里编主段与光栅段） |
| `submit` | 结束渲染通道、读回拷贝、`vkEndCommandBuffer`、`vkQueueSubmit` 与等 fence |
| `destroy pipeline` | `vkDestroyPipeline` |
| `readback` | 按读回图判定 |

整组开头与结尾的步骤是 `mesh: create shader modules` 与 `mesh: destroy shader modules`（`-mesh2` 组对应 `mesh2: ...`）。建好命令池与 fence 之后、各组开始之前，步骤改为 `test groups`；其余各组（`tess-mq` 除外）不更新步骤，在它们里面崩溃时步骤仍是 `test groups`。

## 开发板判据

全部离屏，没有可见画面，不涉及闪烁规则。下列步骤在 ARM64 与 x64 两个 `vkgeom.exe` 上各执行一次。

1. 缺省（不设 `RK_VK_MESH`）运行两个组：

   ```
   .\vkgeom.exe -mesh -v
   .\vkgeom.exe -mesh2 -v
   ```

   结果：前者的末行 `RESULT pass=16 fail=0 skip=0 exit=0`，后者的末行 `RESULT pass=17 fail=0 skip=0 exit=0`。驱动日志里开关的信息行写着 `RK_VK_MESH=unset`（或设过的取值）与 `enabled` 的结论。

2. 打开批记录（调试档驱动包）：

   ```
   $env:PANVK_MESH_TRACE='1'
   .\vkgeom.exe -mesh -v
   .\vkgeom.exe -mesh2 -v
   ```

   结果：`mesh-batch` 一项写出三行网格批记录，起始组号与组数为 `(0,1635)`、`(1635,1635)`、`(3270,826)`（`vkgeom` 打开了 `multiViewport`，理由见上文 `-mesh` 组一节）；`task-many` 一项写出五行任务批记录，起始任务组号与任务组数为 `(0,1023)`、`(1023,1023)`、`(2046,1023)`、`(3069,1023)`、`(4092,4)`。

   批记录只写 CPU 知道的批号、起始组号与组数三项。GPU 侧展开的批不写，`rast_vertices`、`mesh_groups`、`mesh_batches` 一类 GPU 侧读数也不写。与批记录并列核对的三项与取值：`mesh-batch` 三批的 `rast_vertices` 依次是 `9810`、`9810`、`4956`（每组 6 个顶点）；`task-many` 五批的 `mesh_groups` 依次是 `1023`、`1023`、`1023`、`1023`、`4`，`mesh_batches` 每批为 `1`，`rast_vertices` 依次是 `6138`、`6138`、`6138`、`6138`、`24`。发布档没有这一行时跳过本步。

3. 关闭开关：

   ```
   $env:RK_VK_MESH='0'
   .\vkgeom.exe -mesh
   .\vkgeom.exe -mesh2
   ```

   结果：`-mesh` 的末行 `RESULT pass=0 fail=0 skip=16 exit=0`，`-mesh2` 的末行 `RESULT pass=0 fail=0 skip=17 exit=0`；`SKIP` 行写 `VK_EXT_mesh_shader missing`。

4. 回归不给选择开关的 `vkgeom` 与 `vkgfx`，各运行一次：

   ```
   .\vkgeom.exe
   .\vkgfx.exe
   ```

   结果：末行的 `pass`、`fail`、`skip` 是 `vkgeom` 缺省组的 `95/0/4`。

5. 查看内核日志：以上各步期间没有页错误与作业超时恢复。出现页错误时，地址落在 heap 范围内说明 heap 划分或批计划算错。

6. 记录 `mesh-batch` 一项在 `-v` 下从录制到读回与 `submit+wait` 的毫秒数，不判定；把两个架构的读数与第一阶段的读数（`submit+wait` 68.578 ms 与 66.236 ms）并列写进验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | `30.0.1127.1827` | 两个架构 `RK_VK_MESH=1` 下 `vkgeom -mesh -v` 在 `mesh-tri` 第一批光栅段之后访问违例（`CRASH: exception 0xc0000005 in step 'command pool + fence'`）。栈为 `mesh_record_batches` → `cmd_draw_mesh_rast` → `prepare_draw` → `cmd_prepare_draw_sysvals`：按顶点着色器的硬件变体取 sysval 位图，网格管线的顶点着色器指针为空。绑网格时取光栅段的位图 |
| 2026-11-28 | 未记录驱动包版本 | 两个架构 `RK_VK_MESH=1` 下 `mesh-tri` 通过；`mesh-grid`（`(4,2,3)` 派发）在建管线、录制、提交或读回中访问违例（`CRASH: exception 0xc0000005 in step 'command pool + fence'`），没有 `RESULT` 行，内核 E 级行 0 条。离线单测按 `(4,2,3)` 核对组号、组数与输出槽地址，与规范一致。开发板上 `mesh-grid` 待确认（见 [troubleshooting.md](troubleshooting.md)） |
