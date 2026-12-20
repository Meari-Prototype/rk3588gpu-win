# 光线追踪的测试

上级：[光线追踪](README.md)。子测试与输出行的设计见 [reference.md](reference.md)，实现见 [design.md](design.md)。

本文件写四组探针在电脑上与开发板上的运行方法、子测试与判据，两个 DXR 样例的画面判据，以及验证记录。四组探针是 `d3d12probe -rtas`、`d3d12probe -rq`、`d3d12probe -rtp` 与独立程序 `vkray`。四组都不开窗口：`-rtas` 只建设、拷贝与读回；`-rq` 与 `vkray` 的像素一支画进 16×16 的离屏渲染目标后读回，不呈现；`-rtp` 只建设状态对象、派发光线与读回记录缓冲；`vkray` 的光追管线组同样只建设与读回。屏幕上不绘制任何内容。两个 DXR 样例开窗口，画面判据见"开发板上的检查"的"两个 DXR 样例"一节。

## 电脑上的自测

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell）。

1. 编译两个架构的探针。`-Only` 指定程序，`-Src` 提供 mesa 源目录：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d12probe -Src <mesa 源目录>
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vkray -Src <mesa 源目录>
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vkray -Src <mesa 源目录>
   ```

   编译以 `/W4 /WX` 进行，任何警告都是失败。

2. 改动了 `hlsl\rq_*.hlsl` 或 `gen-pso-dxil.ps1` 时，在 `mesa\tests\d3d12probe\` 下重新生成 `-rq` 组的着色器：

   ```
   pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set rq
   ```

   改动了 `rq.comp`、`rq.frag`、`rq_addr.comp` 或 `rq_quad.vert` 时，在 `mesa\tests\vkray\` 下用 glslang 重新生成四份 SPIR-V 与三个头文件。

   改动了 `hlsl\rtp_lib.hlsl` 时，用同一条命令加 `-Set rtp` 重新生成 `d3d12probe_rtp_dxil.h`（按 `lib_6_3` 编一个 DXIL 库）。mesa 单测用同一份库，随后在 mesa 源码树的根目录重新生成单测的头文件：

   ```
   python -I src\panfrost\d3d12\tests\gen_rtp_probe_lib.py --probe <仓库根目录>\mesa\tests\d3d12probe\d3d12probe_rtp_dxil.h --out src\panfrost\d3d12\tests\d3d12_rtp_probe_lib.h
   ```

3. 在 WARP 上运行两组：

   ```
   mesa\tests\out\x64\d3d12probe.exe -rtas -warp
   ```

   ```
   mesa\tests\out\x64\d3d12probe.exe -rq -warp
   ```

   ```
   mesa\tests\out\x64\d3d12probe.exe -rtp -warp
   ```

   WARP 报层级 1.1，全部子测试应通过。三条命令的末行分别是 `RESULT pass=10 fail=0 exit=0 skip=0`、`RESULT pass=18 fail=0 exit=0 skip=0` 与 `RESULT pass=34 fail=0 exit=0 skip=0`：WARP 只有一个适配器，3 项框架检查加适配器的能力项与子测试（`-rtas` 七项含能力项、`-rq` 十五项含能力项、`-rtp` 三十一项含能力项）。

4. 在电脑上运行 `vkray`：

   ```
   mesa\tests\out\x64\vkray.exe
   ```

   `vkray` 用系统 Vulkan 驱动，先选第一个报 `VK_KHR_acceleration_structure` 的设备。`sizes` 的布局值由本驱动的 BVH 格式决定，系统驱动的回答与它不同，因此 `sizes` 不带 `-strict`；`compact` 与 `serialize` 的判据按本驱动的布局写，系统驱动的压缩后大小与序列化大小与它不同，这两项的输出只作对照。电脑上的运行用于检查探针本身与扩展可用性，判据以开发板上运行 PanVK 的结果为准。

   光追管线组用 `-only rtp` 单独运行：

   ```
   mesa\tests\out\x64\vkray.exe -only rtp
   ```

   本机（x64，NVIDIA GeForce RTX 4070 SUPER）的参照结果：二十项全部 `PASS`，其余二十项记 `SKIP`（`reason=not_selected`），末行 `RESULT pass=20 fail=0 skip=20 exit=0 device="NVIDIA GeForce RTX 4070 SUPER"`。NVIDIA 报告的属性是组句柄 32、递归深度 31、组步长 4096、基址对齐 64、句柄对齐 32、派发调用数 2^30、命中属性 32、捕获重放句柄 64，与本驱动的取值不同，因此电脑上不加 `-strict`；`-strict` 的八项取值只在开发板上核对。

   开发板上 `RK_VK_RT=0` 的跳过路径可以在电脑上用 Vulkan SDK 的 profiles 层模拟：层隐藏五个光追扩展之后，系统驱动与设了 `RK_VK_RT=0` 的 PanVK 一样不报告这组扩展。

   ```
   $env:VK_ADD_LAYER_PATH='<Vulkan SDK>\Bin'; $env:VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_profiles'; $env:VK_KHRONOS_PROFILES_EXCLUDE_DEVICE_EXTENSIONS='VK_KHR_acceleration_structure,VK_KHR_ray_query,VK_KHR_ray_tracing_pipeline,VK_KHR_ray_tracing_maintenance1,VK_KHR_deferred_host_operations'; mesa\tests\out\x64\vkray.exe -only rtp
   ```

   结果与下文"Vulkan 一侧的 `vkray`"第 8 步的判据相同：二十项 `rtp_*` 记 `reason=no_acceleration_structure`，二十项记 `reason=not_selected`，末行 `RESULT pass=0 fail=0 skip=40 exit=0 device=""`。运行之后删去这三个环境变量。

- 单测：`d3d12_rt_rules_test`、`d3d12_cmd_rtas_test`、`d3d12_buffer_view_test`、`d3d12_ebar_rules_test`、`panvk_as_layout_test`、`panvk_rt_switch_test`、`panvk_rt_dispatch_test`、`panvk_rt_groups_test`、`panvk_rt_sbt_test`、`panvk_rt_launch_test`、`panvk_rt_stack_test`、`panvk_nir_rt_pipeline_test`、`panvk_nir_rt_calls_test` 在 x64 构建目录里运行，末行都是 `<exe 名>: PASS (0 checks failed)`；`panvk_d3d12_rt_postbuild_test` 的末行是 `panvk_d3d12_rt_postbuild_test: OK`。`panvk_rt_dispatch_test` 核对遍历按结点类型分派：四种类型落到的分支，以及一次"顶层根 `box32` → 实例 → 底层根 `box32` → 三角形"的 C 参照遍历；`panvk_d3d12_rt_postbuild_test` 核对 `CURRENT_SIZE` 读头部的 `d3d12_current_size`（偏移 100，4 字节）并把目的地高 4 字节填 0。
- 状态对象的两个单测在 x64 构建目录里按套件 `d3d12-adv` 运行，末行分别是 `d3d12_rtso_rules_test: PASS (0 checks failed)` 与 `d3d12_rt_state_object_test: PASS (0 checks failed)`。DXIL 库的两种形态各有用例：`d3d12_rtso_rules_test` 按开发板实测的首个双字 `0x00060063` 输入程序头，核对收下的形态与长度，以及两种头都不是、长度小于头、长度超过 64 MiB 时的原因串；`d3d12_rt_state_object_test` 把探针 `-rtp` 组的库先按容器全文、再按其中的 DXIL 部分各建一次状态对象，两次交给后端的阶段、SPIR-V 字节数、组与导出表逐项相同，运行时打一行 `program form: probe library DXIL part (first dword 0x00060063, 7720 bytes) builds the same pipeline as its 14512-byte container`。第 3 套另有一例：一份已编译集合自带局部静态采样器（全局两项加它那份一项），管线自己没有局部根签名时按库链接、集合的导出不重译（后端收到一条库、两段阶段），管线自己先带一份带采样器的局部根签名时集合的块起点从 2 挪到 3、改为并入重译（零条库、三段阶段）；两例的第 3 套项数与编码次序逐项核对，末行 `collection static sampler sets: linked at base 2, merged and retranslated at base 3`。
- 两个单测另按运行时经 DDI 交来的形态构造子对象数组（命中组不进函数摘要，关联写在组件着色器的摘要结点里），输入取开发板实测：函数摘要里没有 HelloWorld 的命中组 `MyHitGroup`（子对象 1）；探针 `-rtp` 的 `rtp_hg0_chit` 的关联两次列出局部根签名子对象 7；层级 1.0 的同一探针进程按 `_0075` 读时，管线配置子对象 5 第 4 字节起在两块适配器上分别读出 0 与 `0x287`。期望值：
  - `d3d12_rtso_rules_test` 的运行时形态用例：HelloWorld 形态（三个着色器结点加命中组子对象 1）收下，导出表 4 项，命中组追加在第 4 项、没有修饰名与关联；探针形态（9 个结点、三个命中组、着色器配置 36/8、管线配置深度 2）在层级 1.0 下收下，导出表 12 项，命中组在第 10～12 项，管线配置按 `_0054` 读；层级 1.0 下管线配置按 `_0054` 交、其后 4 字节为 0 或 `0x287` 时都收下，`Flags` 按 0，导出表与前一例逐项相同；层级 1.1 下其后 4 字节为 0 时收下，为 `0x287` 时以 `pipeline config subobject 5 has Flags 0x287, which are not raytracing pipeline flags; the DDI flags are SKIP_TRIANGLES 0x100, SKIP_PROCEDURAL_PRIMITIVES 0x200 and ALLOW_OPACITY_MICROMAPS_0110 0x400` 回 `E_INVALIDARG`，同一输入按 DDI 构建号 0054 读时收下；`0x300` 以 `mutually exclusive` 回 `E_INVALIDARG`；`0x400` 收下并原值记进中立描述（`ALLOW_OPACITY_MICROMAPS_0110`，换成 Vulkan 的 bit 24），与任一位跳过标志同时置位时也收下；第二个局部根签名子对象引用同一个根签名对象时收下，引用另一个对象时以 `two local root signatures (subobject 7 and 9)` 拒绝；取值相同的第二份着色器配置与重复的管线配置收下；命中组带 `SummaryFlags` `0x1`、`0x2`、`0x4` 时光追管线以 `"HG1" (subobject 2)` 拒绝、集合收下；导出表已有 256 项时追加命中组以 `"HitGroup" of subobject 1 would be export 257` 拒绝。
  - `d3d12_rt_state_object_test` 的运行时形态用例：用例开始前按层级 1.0 的应答打开一次适配器（后端不报光追管线的一档），记下层级 1.0。探针形态经两个入口建成，三个命中组在导出表第 10～12 项，标识按各自的组取自后端；建立输入的转储写出 `created input: type 3, 9 subobject(s), DDI build 110, raytracing tier 10`、管线配置一行 `MaxTraceRecursionDepth 2 (read as _0054)`、命中组子对象 1 的一行与 `rtp_hg0_chit` 的摘要行 `5 association(s): 4 (0x9) 5 (0xa) 6 (0x1) 7 (0x2) 7 (0x2)`；`_0054` 加 0 与加 `0x287` 两例都建成，没有拒绝行。再按层级 1.1 的应答打开一次适配器记下层级 1.1：`_0054` 加 0 时建成，转储写 `dword at byte 4 (0075 Flags) 0x00000000`；加 `0x287` 时求大小回 0、建立回 `E_INVALIDARG`，拒绝之后的转储写 `raytracing tier 11` 与 `dword at byte 4 (0075 Flags) 0x00000287`；之后换回层级 1.0。集合用例：两个集合链接成的光追管线只带两个 `EXISTING_COLLECTION` 与一份函数摘要，建成后取集合的配置（深度 2、36/8），导出表 4 项，命中组 `HG0` 的标识与集合回的相同；把命中集合的载荷改成 40 字节时以 `existing collection subobject 1 has a shader config (max payload 40, max attribute 8) that differs from the state object's (max payload 36, max attribute 8)` 回 `E_INVALIDARG`。两个用例结束时各打一行 `runtime form: ...` 与 `runtime collections: ...`。
- 光追管线的单测各核一组纯计算：`panvk_rt_groups_test` 核组类型到四个下标的取法、32 字节句柄的写法与库的下标换算；`panvk_rt_sbt_test` 核命中与未命中记录的下标与 64 位地址，用例取自期望文件的"SBT record address"一节；`panvk_rt_launch_test` 核组数与启动下标，用例取自"workgroup counts"与"linear index -> launch id"两节，另核换算着色器的 C 参照；`panvk_rt_stack_test` 核缺省栈大小、组栈大小与栈容量（不带与带动态栈大小两种，以及栈容量上限与 TLS 上限的关系），栈大小用例取自"default pipeline stack size"一节；`panvk_nir_rt_pipeline_test` 核单体路径生成的 NIR 与路径判定，其中一例的阶段带只有一个来源的 phi，核内联前降返回不断言；`panvk_nir_rt_calls_test` 核切分的段号表、调用与恢复的降低、被调者的载荷基址（调用点的操作数减去帧与返回项）、调度循环，以及栈指针与两个基址进循环时都是 0、着色器声明的暂存区大于栈容量。
- `panvk_rt_spv_test` 用离线设备按驱动的次序编 `vkray` 光追管线组的十份 SPIR-V（`tests/rt_spv/` 下的头文件，与 `mesa\tests\vkray\` 的同名头文件逐字节相同）：调驱动的建管线入口建库管线，再选路径、生成整条管线的计算着色器、预处理并编出架构 10 的二进制，不上传、不派发。三份管线对应 `vkray` 的完整管线（循环调度路径）、单体管线与两个库链接成的管线，各打一行 `<名>: <阶段数> stage(s), <组数> group(s), <路径> path, binary <字节数> byte(s), tls <字节数> byte(s)`；末行 `panvk_rt_spv_test: PASS (0 checks failed)`。

  编译之前，单测用主机上的 NIR 解释器（`tests/panvk_nir_exec.c`）执行预处理之后的着色器：按本驱动的 BVH 格式搭出 `vkray` 光追管线组的同一场景，着色器表、派发表与记录缓冲照 `vkray` 填，记录缓冲先填 0xdeadbeef，暂存区每个调用开始时填 0xa5。完整管线与库链接成的管线运行 A～J 九遍，单体管线运行 `flat_A`。每遍一行：

  ```
  exec <名> <遍>: checksum=<校验和> expect=<期望> untouched=<保持预填值的记录数> failed_rays=<出错的调用数> scratch_oob=<越界的暂存区访问数> scratch_high=<访问到的最大暂存区偏移> steps=<指令条数> scratch_ld=<暂存区读的次数> scratch_st=<暂存区写的次数>
  ```

  判据：每遍 `checksum` 等于 `expect`（取自 `vkray` 的期望值，A 遍 544981399、`flat_A` 2257399），`untouched`、`failed_rays` 与 `scratch_oob` 都是 0；A 遍另核七条代表记录，命中 t 相差不超过 1e-5，其余字逐字相同。`scratch_oob` 不为 0 说明访问落在着色器声明的暂存区之外，在开发板上那里没有存储。

  循环调度路径另打印 `vkray` 的 `rtp_stack` 会读到的值，完整管线与库链接成的管线相同：

  ```
  stack full group=0 shader=general bytes=64
  stack full group=3 shader=closest_hit bytes=112
  stack full group=4 shader=closest_hit bytes=16
  stack full group=5 shader=closest_hit bytes=16
  stack full default=288 capacity=304 dynamic_capacity=304
  ```

  其余组与角色为 0。每一步之前打一行 `step <名>: ...`，断言时最后一行 `step` 指出停在哪一步；带一个参数 `full`、`flat` 或 `library` 时只建其中一份。改了阶段内联、切分或光追阶段的降低时，先在电脑上运行这个单测，再上板。

  深递归另有 `deep12`～`deep15` 四份：同一份带递归最近命中的管线（HG0 的最近命中里再发一条光线）按递归深度 12～15 建库管线并编译，各打一行，末行判三道上限（最近命中的每层帧、栈容量、每线程栈）：

  ```
  deep deep12: depth=12 closest_hit stack=112 capacity=1408 tls=6784 per_thread=8192 block=318767104
  deep deep13: depth=13 closest_hit stack=112 capacity=1520 tls=7232 per_thread=8192 block=318767104
  deep deep14: depth=14 closest_hit stack=112 capacity=1632 tls=7680 per_thread=8192 block=318767104
  deep deep15: depth=15 closest_hit stack=112 capacity=1744 tls=8128 per_thread=8192 block=318767104
  ```

  另有 `rec_tri12`、`rec_tri15`、`rec_aabb12`、`rec_aabb15` 四份，照开发板 CTS `recursiveTraces_(tri|AABB)_*` 的管线形状：每个递归层级一个命中组，组里的着色器是同一份代码的不同模块（`spv_hg0` 与 `spv_hg2_isec` 各列 15 份，每份各建一个模块）。三角形的形状是每层一个最近命中加一个任意命中，程序化的形状是每层一个最近命中加一个相交着色器，两者只差相交着色器这一项——`rec_aabb15` 的每线程栈因此比 `rec_tri15` 多 80 字节，离 8 KiB 的界只剩 48 字节：

  ```
  deep rec_tri12: depth=12 closest_hit stack=112 capacity=1408 tls=6720 per_thread=8192 block=318767104
  deep rec_tri15: depth=15 closest_hit stack=112 capacity=1744 tls=8064 per_thread=8192 block=318767104
  deep rec_aabb12: depth=12 closest_hit stack=112 capacity=1408 tls=6800 per_thread=8192 block=318767104
  deep rec_aabb15: depth=15 closest_hit stack=112 capacity=1744 tls=8144 per_thread=8192 block=318767104
  ```

  这四份与 `deep12`～`deep15` 一起判同一组上限（每层帧 112 字节、栈容量 1744 字节、每线程栈 8 KiB）：相交着色器内联进遍历回调会让编出的每线程 TLS 多 80 字节（相交着色器的局部变量与溢出），把这一档推过 8 KiB 就是 16 KiB 一档、整块 TLS 从 304 MiB 翻到 608 MiB。

  上面四份的最近命中用的是不回发光线的 `spv_hg0`（`rec_tri` 与早先的 `rec_aabb` 一对），量的是"每一层只有自己的局部变量"那一档。CTS 的 `recursiveTraces_*` 不是这一档：`RecursiveTracesTest` 的 `chitN` 除最深一层外每层都再发一条光线，每层的栈既有局部变量又有一个调用点，而且那一层的任意命中是空 `main`（驱动认出空壳、不生成分派，等价于组里没有任意命中阶段）。照这个形状建的 `rec_tri_trace12`、`rec_tri_trace15`、`rec_aabb_trace12`、`rec_aabb_trace15` 四份（最近命中换成会发光线的 `spv_ser_chit`）给出的才是开发板上那一侧的读数：

  ```text
  deep rec_tri_trace12: depth=12 closest_hit stack=208 capacity=2560 tls=11296 per_thread=16384 block=637534208
  deep rec_tri_trace15: depth=15 closest_hit stack=208 capacity=3184 tls=13792 per_thread=16384 block=637534208
  deep rec_aabb_trace12: depth=12 closest_hit stack=208 capacity=2560 tls=11408 per_thread=16384 block=637534208
  deep rec_aabb_trace15: depth=15 closest_hit stack=208 capacity=3184 tls=13904 per_thread=16384 block=637534208
  ```

  这四份另判一组上限（每层帧 208 字节、栈容量 3184 字节、每线程栈 16 KiB），只防继续变大。读法：每层帧 208 = 本地（命中属性区 16 加阶段局部变量）约 80 字节加一个调用点 128 字节（被调一层的 112 加 16 字节返回项）；深度 15 的容量 64 + 15 × 208 = 3184，每线程 TLS 13792 → 16 KiB 一档、整块 TLS 608 MiB。要回到 8 KiB 一档，每层帧得压到 122 字节以内（容量 1900 以内），差 86 字节。三角形与程序化两侧在这一档里只差相交着色器的 112 字节每线程 TLS（13792 与 13904），每层帧、栈容量与档位完全相同——即"三角形比程序化多一档"在主机上量不出来，剩下的差别只能在开发板上取读数。

  派发侧的分档：深递归的直接派发按 `min(工作组数, max_pieces)` 拆到一个工作组一片（`panvk_rt_launch.h` 的 `panvk_rt_recursive_split_pieces`），单个提交包的耗时就是一个工作组的耗时，拆分侧已经到底。工作组固定 16×1×1：降到 4×1×1（`panvk_rt_launch_workgroup_size`）时开发板上八例里七例通过但都比 16 那一档慢 25%～40%、深度 15 的三角形仍在同一个时刻丢设备（24.3 s，与工作组大小无关）。取值只有 `PANVK_RT_LAUNCH_WORKGROUP_SIZE` 一处，进编出的 local size 与直接、间接两种派发的组数（`panvk_rt_pipeline_launch_workgroup_size`），4×4 小块排布也恢复可用。

  `rec_tri_deep15` 一行：CTS `recursiveTraces_tri_15` 的真形状（最近命中每层都再发一条与进来的一条相同的光线，层号到 15 停）在主机解释器上跑满深度 15，栈窗口 `[0, capacity)` 的高水位与越界计数一起回显（`panvk_nir_exec` 的 `stack_high`／`stack_hi` 与 `scratch_oob`）。当前读数 `exec rec_tri_deep15: rays=16 hits=12 reached_depth=12 shallower=0 scratch=5008 capacity=1024 stack_high=964 scratch_oob=0 failed_rays=0 steps=248724`：12 条命中的光线都到第 15 层，栈高水位 964 字节不超 1024 的容量，暂存区 0 次越界，解释器的每条光线指令上限内退出。这一行是可执行的判据——静态形状只说容量是多少，栈够不够、调度循环退不退只有跑一遍才知道。

  每行末四列是同一份 NIR（预处理之后、送进编译入口的那一份）的静态形状：`code` 是 SSA 与内联之后的指令条数，`scratch_ld`／`scratch_st` 是暂存区读写的条数（命中状态变量、命中属性区与栈都在暂存区里），`global_ld` 是全局读（BVH 结点、命中记录、实例结点）的条数。深度 15 的三角形真形状是 `code=2213 scratch_ld=57 scratch_st=101 global_ld=66`，程序化形状是 `code=2354 scratch_ld=57 scratch_st=103 global_ld=74`：同样的候选路径上三角形不重，递归的耗时不在这一侧。
  深递归的耗时下限（开发板上 32 格实测 + CTS 源码对账）：按 CTS `RecursiveTracesTest` 的形状建管线（每层两个光线、层号到深度停），一格就是一个工作组（16 个调用者）、一次派发。32 格全部完成（`oob=0`、`mark=0x0`、`stack_hi` 三角形 64／AABB 0、`stack_cap=1072`），四个深度的耗时依次是 285～410、563～600、1131～1192、2258～2390 ms（两族几何、`rays` 1／4／16、`contig`／`stride` 之间相差不到 10%）。读法：
  - 每格的遍历数恰好是 `2^(depth+1) − 2`（8190／16382／32766／65534），调度循环趟数 `trips = 3 × trav + 2`，即每条光线三趟（遍历段、命中或未命中段、调用方恢复段），与 `panvk_nir_rt_calls.c` 的段模型一致；
  - 每光线 35.2～35.4 µs、每趟 11.75～11.80 µs，四个深度相差不到 0.5%，即耗时正比于光线条数、与遍历的迭代数（每光线 4～6 趟）无关；
  - `rays` 1 与 16、`one`／`contig`／`stride` 的耗时相同：工作组 16 个调用者是一条子组，各槽位在同一趟里跑同一条递归链，**单条光线的链长就是工作组的耗时**，缩工作组大小、换排布都不改变它（与工作组 16 → 4 的实测一致）。

  照这个读数对账 CTS 的每片工作量：`RecursiveTracesTest` 是 `m_nRaysToTest = 512`（`vktRayTracingMiscTests.cpp` 第 6092～6104 行）、一次 `traceRays` 512×1×1，按本驱动 16 个调用者一个工作组折成 **32 个工作组、32 片**；每个调用者一条主光线、每层再发两条（`chitN`／`missN` 的 `shouldTraceRays`），到深度 15 一共 `2^15 − 1 = 32767` 次最近命中加同数未命中、加 1 次光线生成 = **65535 次着色器调用**；每片 16 × 65534 = **1048544 条光线，与探针一格的 16 × 65534 逐条相同**。所以两侧的驱动侧调用数一样，CTS 每片比探针一格慢的那一截全在每次调用自己的活上：`chitN`／`missN` 每条做两次 `atomicAdd`（`nItemsStored` 与 `nCHitInvocations`／`nMissInvocations`，同一地址、跨核争用）加一次 16 字节散写，另有每层一个空壳任意命中；加上每层帧 208 字节对 64 字节（每层压栈 13 行对 4 行，`panvk_tls_layout.h` 的 packed 布局下相邻 16 字节相隔 32 KiB）。

  链长的算式与实测：每调用者的段往返 = `3 × (2^(d+1) − 2)`，深度 15 是 196602 趟；按探针实测的每趟 11.75 µs 得 **2.31 秒**，这是本驱动在深度 15 上的**下限**（最省形状：每层帧 64 字节、不做任何应用访存）。CTS 的真形状比它重，读数取引入续跑拆分之前开发板上的 `deep` 一步（34 条单进程逐条跑，四条 AABB、三条三角形有整例秒数）：`recursiveTraces_AABB_12`／`_13`／`_14`／`_15` 是 25.081／39.076／69.890／116.053 秒，`tri_12`／`_13`／`_14` 是 28.487／46.166／83.105 秒，`tri_15` 是 DeviceLost。**整例秒数不是单片秒数**：32 片各一个工作组、同一命令缓冲里按提交顺序串行（各片不跨核并行），整例 = 建管线与校验的固定开销 `a` + 32 × 单片，`a` 不是每片的开销。按 AABB 四层的四点拟合得 `a ≈ 13.8 秒`、单片(d15) ≈ **3.25 秒**（两端点拟合 3.25／`a` = 12.1，d13、d14 残差 2%～6%）；不扣 `a` 的粗算 116.053 / 32 = 3.63 秒偏大约 0.4 秒，只当判红用的上界，不当单片读数。三角形一侧 `tri_15` 只有 DeviceLost、没有整例秒数，按 `tri_12` 与 `tri_14` 两点拟合（`a ≈ 10.3 秒`，`tri_13` 残差 1.1%）**推算**单片 ≈ 4.55 秒、整例 ≈ 156 秒；均值离 5010 ms 的作业超时只差 10%，片间离散就足以让最慢一片越线——深度 15 三角形那几次 `DeviceLost` 即由此。

  由此定的判据：引入深度 `>= 8` 续跑拆分（`panvk_nir_rt_calls.h` 的 `PANVK_RT_CONTINUATION_PACKETS = 4`、`panvk_vX_cmd_dispatch.c` 的 `PANVK_RT_DISPATCH_PACKETS = 4`）后，每个工作组片拆成 4 个独立提交包，512 条光线共 32 × 4 = 128 个提交包；实测深度 15 两侧全部通过且内核零超时、零续期（`AABB_15` 整例 161.981 s 中 GPU 128 包合计 75.55 s、均每包 0.590 s，其余约 86.4 s 为建管线与 CPU 校验；`tri_15` 整例 160.169 s 中 GPU 128 包合计 76.59 s、均每包 0.598 s）。`deep` 一步把 `DEEP-TIME` 里 `Pass` 的行按总包数（缺省 128）换算成单包粗算耗时，回显 `DEEP-PIECE <用例>,<状态>,<整例秒>,128,<单包秒>`（`DEEP-PIECE-BASIS` 同时印 `pieces=32 cont=4 submits=128`）；没跑完的行（DeviceLost／Timeout）回显 `DEEP-PIECE <用例>,<状态>,<整例秒>,-,-`。深度 14、15 的单包粗算到 4.0 秒（5000 ms 留 20%）即写 `DEEP-PIECE-BAD` 由 `deep.piece` 判红，同时另加 `deep.timeout` 直接核 `deep:klog` 不含 `sched: job timeout:` 与 `deadline renewed by `，避免个别慢包被均摊掩盖。

  **"单个工作组 2 秒以内"这条线在深度 15 上到不了**：下限 2.31 秒本身就越线，与派发怎么拆、遍历怎么省都无关；要越过它只能把逐条光线的串行链打断——一个工作组里 16 条光线各跑一棵树（同一条链），若改成 16 个槽位分别处理**同一棵树的不同光线**（工作列／多趟按层拆派发），链长从 65534 降到约 4096 趟，深度 15 的单片落在 50～200 ms。本驱动目前没有这样做。

  口径："单个工作组 2 秒"这一说法在本驱动上没有出处，实测能查到的是内核的按组进展判据（`deep-klog.txt`：`sched: job timeout: group 8722 CSG 2 queue 4 waits in SYNC_WAIT with no progress for 5010 ms … progress is judged per group, deadline renewed by 5000 ms`），即一条时间线是 5000 ms、按组判进展并在续期时重算，一次 DeviceLost 是续期 5 次后（24.3 秒）才落下。判据因此按 5000 ms 留 20% 取 4.0 秒，不按 2 秒算。

  `tls` 是编出的着色器的每线程栈字节数（`pan_shader_info::tls_size`：暂存区按 Valhall 的 16 字节一个字降下来是声明值的四倍，加寄存器溢出槽），`per_thread` 是它取到的 2 的幂，`block` 是整块 TLS（每线程 × 每核 2048 个实例 × 19 个核号：8 KiB 一档 304 MiB，16 KiB 一档 608 MiB）。逐层的读数（同一份管线，深度 2）：

  - 每层帧：光线生成 64 字节，最近命中 112 字节，未命中与相交 0；每层另有 16 字节的返回项，一个调用点占 128 字节；
  - 栈容量按规范公式算，另加栈顶预留补的差额：深度 15 是 1744 字节（公式 1728），深度 12 是 1408 字节（公式 1408）；着色器自己的静态变量 240 字节排在其后。栈顶预留（命中属性区 16 字节）只补差额：各层在公式里记的帧都不小于它时，那块写入落在该层的帧里、容量已覆盖，不补（`panvk_rt_stack.h` 的 `panvk_rt_stack_capacity`）；
  - 动态读写：完整管线 A 遍 256 条光线、一层递归共 281630 条指令、暂存区读 3110 次与写 6098 次（每条光线约 1100 条指令、暂存区 36 次）；同场景的单体路径 `flat_A` 是 157599 条指令、暂存区 0 次。递归每多一层的增量约 484 条指令、约 20 次暂存区读写，其余是遍历本身；
  - 因此深递归的耗时不在溢出与栈帧保存恢复（一层约 20 次暂存区读写），而在"每层一遍遍历"的条数乘深度，以及每线程栈的 2 的幂分档：深度 14 起每层帧的一档之差就把 `tls` 从 8 KiB 推到 16 KiB，整块 TLS 从 304 MiB 翻到 608 MiB。
- 公共构建与遍历的管线在 ARM64 的 Vulkan 主档里编译，`glslang` 编出四份 `*.spv.h`。
- 光线查询的降低与 Bifrost 后端在电脑上离线核对：x64 构建目录的 `panvk_spv_to_pnir` 用离线设备按驱动建计算管线的同一条路径编 `vkray` 的 `rq.spv` 与 `rq_addr.spv`（另有一份共享内存占满、栈落到私有内存的计算变体 `rq_priv.spv`），`pan_nir_replay --disasm` 重编转储并写出汇编。旁注里加速结构的绑定写 `binding <套> <号> accel 1`（SPIR-V 反射不收加速结构）。两份都编得出、重放 `match` 即说明降低后的 NIR 里没有后端不认识的运算（例如 `ubfe`）。片元段的光线查询走私有栈，这个工具只编计算着色器，核对不到。
- 片元段的光线查询由离线编译单测 `panvk_offline_compile_test` 的 `graphics` 一组核对（mesa 套件 `offline-compile`，组名 `offline_compile_graphics`）：其中 `vkray_rq_frag` 一项用离线设备按驱动建图形管线的路径编 `vkray` 片元段那条管线的 `rq_quad.vert` 与 `rq.frag`（`tests/rt_spv/` 下的头文件，与 `mesa\tests\vkray\` 的同名头文件逐字节相同），描述符与 48 字节推常量照 `vkray` 的管线布局，打一行 `ok vkray_rq_frag (graphics pipeline, 2 stage(s), ...)`，末行 `offline-compile graphics: 3 ok, 0 failure(s)`。这个片元段寄存器压力高，寄存器分配要做 SSA 预溢出，覆盖预溢出之后 64 位源的重新配对；那一遍的写出指令表只记 SSA 值，原因与单测见 [Mali 编译器的测试](../../../umd-common/shader-compiler/compiler/testing.md)的 `bifrost_lower_split_64bit`。把表记坏时进程的堆被踩，开发板上的 x64 进程在建这条管线、编顶点段时访问违例（`vkray` 的 `rq` 一组），电脑上要在调试器下启动这个单测、由调试堆在释放时报 `HEAP: Free Heap block ... modified at ... after it was freed` 才看得出。

## 开发板上的检查

全部离屏，没有可见画面。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。

上板的判据在 [board-checks.psd1](board-checks.psd1)，分五个切片：

| 切片 | 运行 | 用时预算 |
|---|---|---|
| `rt11` | ARM64 的 `-rtp`、`-rtas`、`-rq` 各一次 | 240 秒：开发板实测整片 213.2 秒（两个适配器），`-rtp` 101.7 秒（探针 73.4 秒、取回驱动日志 9.8 秒、内核日志 18.4 秒）、`-rtas` 38.8 秒（探针 29.3 秒、内核日志 9.5 秒）、`-rq` 67.4 秒（探针 55.4 秒、内核日志 12.0 秒）；三步各取自己的日志，不能合成一次调用，预算取实测加约一成 |
| `rt11-arch` | x64 与 x86 的 `-rtp` 各一次：两个仿真架构的用户态驱动各走一遍光追管线 | 330 秒：同一次上板 x64 148 秒、x86 160 秒 |
| `vkray` | ARM64 与 x64 的 `vkray -strict` | 155 秒：开发板实测整片 121.4 秒，ARM64 一步 35.9 秒（分段 `ms=` 合计 28.9 秒，大头是 `sizes` 9.7、`caps` 5.1、`rtp_handles` 4.5 秒）、x64 一步 59.1 秒（合计 51.6 秒：`sizes` 19.0、`rtp_handles` 9.4、`caps` 5.6 秒），两步各取内核日志 8.7 秒与 10.0 秒，上传探针 7.7 秒；用时在驱动里，预算取实测加约 25% |
| `rt12-vk` | ARM64 与 x64 的 `vkray -omm -ser`：层级 1.2 的两组 | 130 秒：折算值，按 `vkray` 一步的实测乘 1.5 |
| `rt12-d3d12` | ARM64 的 `d3d12probe -omm` 与 `d3d12probe-agility.exe -omm`：系统运行时一遍只记读数，Agility 1.620.2 一遍判 | 202 秒：折算值，按 `rt11` 的实测乘 1.5 |

- 五个切片都不设功能开关：D3D12 缺省打开，功能级缺省 11_0，层级 1.2 是缺省回答；层级 1.2 的两项也缺省打开，`rt12-vk` 与 `rt12-d3d12` 不设 `RK_VK_RT12` 一类的前缀开关。判据读的驱动日志行都是 K 级（不开详细日志也写盘）。`vkray` 的两片另设诊断用的 `RK_VK_CRASH_DIAG=1`，它不改变被测功能。下面各步写的 `RK_D3D12_VERBOSE=1` 只在手工排查、要看派发行时设。
- 适配器的个数不写死：判据先从 `D12P-ADAPTER` 行数出本驱动的硬件适配器，逐项判定与末行的 `pass` 数都按这个个数算。末行写成 `RESULT pass=<n> fail=<m> exit=<e> skip=<k>`，`rt11`、`rt11-arch`、`vkray`、`rt12-vk` 与 `rt12-d3d12` 的 Agility 一遍都要求 `skip=0`。
- `RK_VK_RT=0` 时层级回答 0 的一路不上板，由主机单测 `d3d12_caps_test` 的 `case_d3d12_options_raytracing_tier` 覆盖（开关为 `"0"` 时回答 0 并写一行原因，见[能力回答的测试](../../loading/caps/testing.md)）。
- 只验证一处修复时，用 `-only` 只运行要看的子测试、`-adapter first` 只用第一个硬件适配器，例如 `d3d12probe.exe -rtp -only rtp_ei_A,rtp_add -adapter first`；没选中的项记 `SKIP reason=not_selected`，切片的判据不适用于这种运行，只在手工排查时用。参数的写法见[探针：计算与资源](../../testing/probe-compute/reference.md)。

### `-rtas`

1. 运行 `.\d3d12probe.exe -rtas`（不设任何开关）。
2. 核对首行：`test=rtas_caps tier=12 max_sm=<设备回答>`。
3. 核对六项子测试都 `PASS`：预建信息三个大小非 0；构建的两项内联构建后信息非 0，且压缩后大小不大于预建的结果大小；四种构建后信息的指针个数与大小关系成立（`TOOLS_VISUALIZATION` 报解码大小 192、88、264）；克隆、压缩、序列化、反序列化的往返与驱动匹配标识的四种状态成立；工具可视化的解码结果按规范层面与逐字节两层判定通过；原地更新不移除设备，当前大小不变。
4. 核对末行 `fail=0 exit=0 skip=0`，`pass` 等于 3 项框架检查加每个适配器的 1 项能力项与 6 项子测试：两个适配器时 `pass=17`（3+2×(1+6)）。
5. 驱动日志的要点：`pfnGetCaps: Type=1006 ... RaytracingTier=12 (1_2)`；有 `pfnBuildRaytracingAccelerationStructure` 的入参行与 `pfnEmitRaytracingAccelerationStructurePostbuildInfo`、`pfnCopyRaytracingAccelerationStructure` 的行；没有 `raytracing is not supported` 与 `is not implemented` 的原因行；`pfnCheckDriverMatchingIdentifier` 的行以 `COMPATIBLE_WITH_DEVICE` 或按取反的 GUID 返回 `UNRECOGNIZED`、`INCOMPATIBLE_VERSION`。
6. 核对 `removed=0x00000000`，内核日志无页错误、无超时恢复。

### `-rq`

1. 运行 `.\d3d12probe.exe -rq`（不设任何开关）。
2. 核对首行 `test=rq_caps tier=12`；九遍计算着色器、根描述符取法、像素两支、顶点一支与三份副本各 `PASS`，共 14 项。
3. 每遍的分组计数（状态、`InstanceID`、几何号三元组的条数）与整数校验和等于期望值；各组首条光线的 t 与重心坐标相差不超过 1e-5。
4. 核对末行 `fail=0 exit=0 skip=0`，`pass` 等于 3 项框架检查加每个适配器的 1 项能力项与 14 项子测试：两个适配器时 `pass=33`（3+2×(1+14)）。
5. 驱动日志的要点：有 `cs_6_5`、`ps_6_5`、`vs_6_5` 的管线状态行；没有带光线查询的着色器被拒的原因行；`pfnBuildRaytracingAccelerationStructure` 与屏障的行与 `-rtas` 一致。

### `-rtp`

1. 运行 `.\d3d12probe.exe -rtp`（不设任何开关）。
2. 核对首行：`test=rtp_caps tier=12 max_sm=<设备回答>`。层级不低于 1.1 时全部子测试运行；后端不报光追管线（或设 `RK_VK_RT=0`）时层级为 0，整组记 `SKIP reason=raytracing_tier_0`。
3. 核对 `rtp_so`：完整状态对象的建立返回 0；七个标识（光线生成、两个未命中、三个命中组、可调用）非空、两两不同、都不全为 0；命中组里的单个着色器名与不存在的名字回空。
4. 核对 `rtp_stack`：不带后缀的命中组名与不存在的名字回 `0xffffffff`；`GetPipelineStackSize` 等于按规范公式由九项读数计算出的缺省值；`SetPipelineStackSize(4096)` 之后读回 4096。
5. 核对九遍、六个变体与层级 1.1 的十三项，见"子测试与判据"的 `-rtp` 表。层级 1.1 的十三项分两批：`rtp_gi_A` 与 `rtp_gi_mul0`（`lib_6_5` 库的 `GeometryIndex()`）、`rtp_cfg1_none`、`rtp_cfg1_tri`、`rtp_cfg1_proc` 与 `rtp_cfg1_both`（管线配置 1 的两个跳过标志）、`rtp_add` 与 `rtp_add_orphan`（`AddToStateObject` 的追加与父对象先销毁），以及 `rtp_ei_A`、`rtp_ei_partial`、`rtp_ei_zero`、`rtp_ei_count` 与 `rtp_ei_state`（经 `ExecuteIndirect` 的 `DispatchRays`）。
6. 核对末行 `fail=0 exit=0 skip=0`，`pass` 等于 3 项框架检查加每个适配器的 31 项（1 项能力、2 项属性、九遍、6 个变体、十三项层级 1.1）：两个适配器时 `pass=65`（3+2×31）。
7. 核对状态对象的取用：自己建管线状态对象的子测试（`rtp_so`、`rtp_flat_A`、`rtp_local`、`rtp_gi_A`、四项 `rtp_cfg1_*` 与 `rtp_ei_A`）每个适配器各一行 `D12P-RTP a<序号> test=<子测试> so=built ms=<建立用时> key=<键> hr=<返回值>` 或 `so=cached from=<先建的子测试> key=<键>`。描述相同的状态对象在同一次运行里只建一次（`rtp_ei_A` 取 `rtp_so` 建的那一份），见[探针：计算与资源](../../testing/probe-compute/reference.md)的 `-rtp` 一节；要求每个子测试都自己建时加 `-fresh`。
8. 驱动日志的要点：有 `pfnCreateStateObject` 的建立行（设了详细开关时还有 `pfnSetPipelineState1`、`pfnDispatchRays` 与 `pfnExecuteIndirect` 的派发行）；没有以 `ddi stub:` 开头、成员名是七个状态对象入口、两个命令列表入口或两个追加入口的行；`pfnAddToStateObject` 每次调用有 `created input: parent <对象>` 与 `created: parent <对象>, inherited exports <个数>, new exports <个数>, …` 两种关键行；没有 `state object ... rejected` 与 `the ray dispatch is skipped` 的原因行（探针有意构造的反例除外，例如 `rtp_cfg1_both` 的 0x300）。
   建立输入的转储每个进程写一份关键行：`pfnCreateStateObject: state object <对象> created input: type 3, <个数> subobject(s), DDI build 118, raytracing tier 11`，其后每个子对象一行、函数摘要每个结点一行。核对：命中组子对象各一行，写出 `HitGroupExport "HG0"` 等名字与 `SummaryFlags 0x0`；管线配置一行是 `type 0xa (RAYTRACING_PIPELINE_CONFIG), MaxTraceRecursionDepth 2, dword at byte 4 (0075 Flags) 0x<值>`；没有 `has Flags` 的拒绝行；`rtp_hg0_chit` 的摘要行列出它的关联。`rtp_so` 的建立行里导出数比函数摘要的结点数多 3（三个命中组）。转储的内容按原样取回，作为状态对象单测的输入。
9. 核对 `removed=0x00000000`，内核日志无页错误、无超时恢复。

### Vulkan 一侧的 `vkray`

1. 运行 `vkray.exe -strict`（ARM64 与 x64 各一份）。没有 x86 一份：`mesa\tests\build-tests.ps1` 的 x86 程序表只收多架构验收用的程序，PanVK 光追代码的 32 位编译已由 `d3d12probe` 的 `-rtas`、`-rq` 与 `-rtp` 三组 x86 运行覆盖（D3D12 的 x86 用户态驱动 `rk3588gpu_umd12_x86.dll` 编进的是同一份 PanVK 源码）。上板切片的 `vkray` 步骤因此写 `Arches = @('arm64', 'x64')`。切片同时设 `RK_VK_CRASH_DIAG=1`：进程因断言或致命异常退出时，标准错误有一行 `MESA: error: panvk: crash diag: abort() in thread <号>; stack: <模块名>+0x<偏移> <- …`，用同一次构建的 `vulkan_panfrost.pdb` 把各帧的偏移对到函数与行号，就能知道断言出在哪个描述符的哪个字段；行的读法见[细分的排障](../../../vulkan/gs-tess-so/tessellation/troubleshooting.md#同一进程连续运行很多用例之后偶发画错或进程退出)。不出错时只多一行 `panvk: crash diag: enabled by RK_VK_CRASH_DIAG=1`。
2. 核对 `caps` 组：四个扩展都在，`accelerationStructure` 与 `rayQuery` 为真，`maxGeometryCount`、`maxInstanceCount`、`maxPrimitiveCount` 为 2^24、2^24、2^29，`minAccelerationStructureScratchOffsetAlignment=128`。
3. 核对 `sizes -strict` 的布局值与 [design.md](design.md) 的算式相同：三类几何各七个叶数。三角形与 AABB 的期望值是 `{ 384, 576, 768, 832, 1344, 16064, 158848 }`，实例是 `{ 384, 704, 960, 1088, 1792, 22848, 226880 }`。
4. 核对 `build`、九遍计算、`rq_addr_A`、`rq_frag_A`、`rq_frag_C`、`rq_null`、`compact`、`serialize`、`update`、`queries` 各 `PASS`；末行 `RESULT pass=40 fail=0 skip=0`。每行判定行末尾的 `ms=<毫秒>` 是从上一行判定行到这一行的用时，第一行从程序开始算、含建 instance 与 device；整次运行只建一个 instance 与一个 device，各项共用，慢在哪一项按这一栏看。
5. 驱动日志的要点：序列化头的 `driverUUID` 等于探针读到的物理设备 UUID，兼容 UUID 的前 4 字节是 `PANB`；压缩后大小不大于原结构，序列化大小等于压缩后大小加 56 加 8 乘实例数。
6. 构建挂起时的定位：每次提交之前有一行 `VKRAY progress step="<步骤>" submit`，完成后有 `... done ms=<耗时>`，最后一行没有 `done` 的 progress 就是挂起的提交。`vkray.exe -strict -split -only build` 把三份结构分成三次提交，只运行 `build` 一项（其余各项记 `SKIP`，原因 `not_selected`），用来找出是哪一份结构的构建挂起。
7. 光追管线组：`vkray.exe -strict -only rtp` 二十项各 `PASS`。`rtp_caps` 的八项属性按 `-strict` 判等于 32、31、16384、32、16、0、2^30、32；`rtp_A` 的校验和是 544981399，`rtp_partial` 的校验和是 3472122760 且 165 条记录保持预填值；`rtp_indirect` 的三例分别与 `rtp_A`、`rtp_partial` 及"整份保持预填值"相符；`rtp_library` 与 `rtp_A` 相符，设备报 `pipelineLibraryGroupHandles` 时另判库 1 的光线生成组句柄与最终管线相同（PanVK 报告这一特性，这一项照判）；`rtp_flat_A` 的校验和是 2257399。`rtp_stack` 的读数应与电脑上 `panvk_rt_spv_test` 打印的相同：`group=0 shader=general bytes=64`、`group=3 shader=closest_hit bytes=112`、`group=4 shader=closest_hit bytes=16`、`group=5 shader=closest_hit bytes=16`，其余 `bytes=0` 或 `unused`；`default ... bytes=288`；随后用 288 运行的 A 遍与 `rtp_A` 相符。
8. 设 `RK_VK_RT=0` 再运行一次 `vkray.exe -only rtp`。这个开关覆盖整组光追能力，PanVK 不报告包括 `VK_KHR_acceleration_structure` 在内的八个扩展，探针在选设备这一步就跳过：
   - 有一行 `VKRAY skip group reason=no_acceleration_structure: no device reports VK_KHR_acceleration_structure; every subtest is skipped`。
   - 光追管线组的二十项记 `SKIP`，原因 `reason=no_acceleration_structure`；未选中的二十项记 `SKIP`，原因 `reason=not_selected`。
   - 末行 `RESULT pass=0 fail=0 skip=40 exit=0 device=""`。

### `rt12-vk`

1. 运行 `vkray.exe -omm -ser`（ARM64 与 x64 各一份），除诊断用的 `RK_VK_CRASH_DIAG=1` 外不设环境变量：层级 1.2 的两项缺省打开，不设任何开关。
2. 核对末行 `RESULT pass=21 fail=0 skip=0 exit=0 device=<设备>`：`-omm` 与 `-ser` 两组全部运行、没有 `SKIP`。扩展没有报告时这两组整组记 `SKIP`，末行的 `pass` 不够，判照常失败。
3. 核对二十一项判定行：二十一行的行首是 `TEST omm_<名字>` 或 `TEST ser_<名字>` 且都 `PASS`。`-omm` 一组判微贴图的构建、拷贝、序列化与分类（`none`、`2state`、`force_opaque`、`force_non_opaque` 四遍的命中与任意命中计数），`-ser` 一组判命中对象的记录、读取与执行；`ser_chit` 走循环调度路径。
4. 核对内核日志：无页错误、无超时恢复。

### `rt12-d3d12`

1. 运行 `.\d3d12probe.exe -omm`（系统运行时）与 `d3d12probe-agility.exe -omm`（应用本地装载 Agility SDK 1.620.2），两个架构都只跑 ARM64，不设环境变量。
2. Agility 一遍判：核对末行 `RESULT pass=<n> fail=0 exit=0 skip=0`，`pass` 等于 3 项框架检查加每个适配器 3 项（1 项能力、`omm_array`、`omm_scene`）：两个适配器时 `pass=9`（3+3×2）。没有记 `SKIP` 的项：跳过的 `omm_array`、`omm_scene` 说明能力项报的层级低于 1.2。
3. 核对没有 `TEST <名字> FAIL` 的行，内核日志无页错误、无超时恢复。
4. 系统运行时一遍只记读数，不判：取它的 `RESULT` 行与每个适配器一行 `D12P-OMM a<序号> test=omm_caps`，与 Agility 一遍的读数对照。系统运行时的层级 1.2 支持与 Agility 版本不在同一进程里比较，读数写进[版本协商的测试](../../loading/versions/testing.md)。
5. 两遍的要点：`omm_caps` 行写出设备报的 `RaytracingTier`（12）；`omm_array` 的构建与构建后信息写出微贴图的大小与三角形个数；`omm_scene` 的四遍（`none`、`2state`、`force_opaque`、`force_non_opaque`）各写命中的图元号与任意命中计数，四遍之间只差状态与两个强制位。

### dEQP 抽样

两组抽样尚未在开发板上运行，两张表的结果列写"未运行"；执行时按下面的四组抽样运行 `dEQP-VK.ray_query.*`，每组的条数以开发板上 dEQP 的实际列表为准：

| 组 | 抽样内容 | 条数 | 结果 |
|---|---|---|---|
| 基础 | 一次查询的单次遍历、实例与几何的编号、候选与最近命中 | 未统计 | 未运行 |
| 光线标志与掩码 | 四个剔除标志、两个强制标志、`ACCEPT_FIRST_HIT_AND_END_SEARCH`、8 位可见性掩码 | 未统计 | 未运行 |
| 求交边界 | 共边三角形、共享顶点、背面命中、tmin 与 tmax 的边界 | 未统计 | 未运行 |
| 空与退化 | 地址 0 的加速结构、空描述符、零个实例、零个几何 | 未统计 | 未运行 |

光追管线的抽样从开发板 CTS 包的 `dEQP-VK.ray_tracing_pipeline.*` 里取，组名与条数取自该包的清单：

| 组 | 抽样内容 | 条数 | 结果 |
|---|---|---|---|
| `builtin` | 内置变量（实例号、图元号、几何号、命中种类等）的取值 | 446 | 未运行 |
| `shader_binding_table` | 四张表的记录地址、步长、偏移与零组 | 262 | 未运行 |
| `callable_shader` | 可调用着色器的进入与嵌套 | 12 | 未运行 |
| `traversal_control` | 终止与忽略 | 8 | 未运行 |
| `trace_rays_cmds` | 直接派发与间接派发的三种入口 | 30 | 未运行 |
| `trace_rays_indirect2` | `vkCmdTraceRaysIndirect2KHR` | 32 | 未运行 |
| `pipeline_library` | 管线库的链接与句柄 | 291 | 未运行 |
| `watertightness` | 共边与共享顶点的水密求交 | 90 | 未运行 |
| `misc` | 其余规则 | 110 | 未运行 |
| `data_spill` | 寄存器压力下的暂存区与栈 | 202 | 未运行 |
| `complexcontrolflow` | 着色器里的复杂控制流 | 80 | 未运行 |
| `non_uniform_args` | 非一致的 `trace_ray` 操作数 | 16 | 未运行 |
| `spec_constants` | 特化常量 | 6 | 未运行 |
| `barycentric_coordinates` | 重心坐标 | 3 | 未运行 |
| `procedural_geometry` | 程序化图元与相交着色器 | 2 | 未运行 |
| `inside_aabbs` | 光线起点在包围盒内 | 360 | 未运行 |
| `direction_length` | 方向长度与 tmin、tmax | 150 | 未运行 |
| `barrier` | 光追着色器与其它阶段的屏障 | 336 | 未运行 |
| `pipeline_no_null_shaders_flag` | 无空着色器标志的管线 | 300 | 未运行 |

- 不抽的组：加速结构的构建（`acceleration_structures`、`build`、`indirect_acceleration_structure`、`null_as`，由光线查询组与构建探针覆盖）、本驱动不报告的特性（`opacity_micromap`、`position_fetch`、`capture_replay`）、`trace_rays_cmds_maintenance_1`（抽样范围不含该组）、以及耗时过长或不属本模块边界的组（`large_shader_set`、`amber`、`memguarantee`）。清单里没有 `stack_size` 组。
- 判据文件里的四片：`cts-rq` 运行上面光线查询除加速结构、OMM、`position_fetch` 与 `stress` 以外的 13 组（开发板 CTS 包 1120 条）；`cts-rtp` 运行光追管线表的 19 组（2736 条），其中 `misc` 组的递归追踪 `recursiveTraces_`（`tri`、`AABB` 各 0～15 级）与 `maxrtinvocations_` 共 34 条在第二步单进程逐条运行，深度 14、15 那四例不再放行。实测读数见上面 `panvk_rt_spv_test` 的 `deep12`～`deep15`、`rec_tri*`／`rec_aabb*` 与 `rec_tri_trace*`／`rec_aabb_trace*` 各行：不回发光线的最近命中那一族每层帧 112 字节、深度 15 的栈容量 1744 字节、每线程 TLS 落在 8 KiB 一档（整块 304 MiB）；CTS 的 `recursiveTraces_*` 那一族（最近命中每层再发一条光线）每层帧 208 字节、容量 3184 字节、每线程 TLS 13808 字节 → 16 KiB 一档、整块 608 MiB，两族相差的就是"每层多一个调用点"的 96 字节。程序化图元（相交着色器）的形状比三角形多 96 字节每线程 TLS，档位与其余各项相同；`cts-as` 把两类的 `acceleration_structures` 组按名单次序每 20 条取 1 条（约 2165 条）；`vkd3d-rt` 运行 vkd3d-proton 测试集的 `raytracing` 组（26 条，见[测试集](../../testing/suites/README.md)）。前三片判运行结束、每条都有结果、没有 `Fail`、`Crash`、`Timeout`、`DeviceLost`、`InternalError`、`ResourceError`，内核日志干净；`vkd3d-rt` 判末行 `fail=0`、`crash=0`、`timeout=0`，两例已知的测试缺陷不计：`test_rayquery_root_table`（加速结构 SRV 传了非空资源）只有状态是 `Crash`、原因就是设备移除（板上 `exit 0xC0000005`）时算已知，改成 `Fail` 或别的原因照常判；`test_raytracing_acceleration_structure_validation` 只在第 4835 行这一处失败、失败计数为 1 时算已知（期望不带 UAV 标志的加速结构缓冲返回 `E_INVALIDARG`，Windows 上系统运行时交给驱动的标志与合法的那次相同，驱动分不出）。
- 取法与抽样比：用 `Select-String` 从 `vk-default.txt` 取出上面各组，写成用例清单，再以 `run-deqp-vk.ps1 -Fraction 20` 运行。
- 本驱动现在报告 `VK_EXT_opacity_micromap`，下面那份"十类驱动不报告的特性"里的 `opacity_micromap` 一类不再成立：这一类的判据要按开发板上 dEQP 的实际列表重定，重定之前不按本表判。

判据：没有 `Fail`、`Crash`、`Timeout`、`DeviceLost`。`NotSupported` 只允许出现在下表十类上，每类对应判据文件 `$nots` 正则里的一段，按用例名归类。用例名都在 `dEQP-VK.ray_query.` 或 `dEQP-VK.ray_tracing_pipeline.` 之下，表里省去这段前缀；第七、八类中间的 `*` 可以是零段。

| 类别 | 用例名匹配 | 依据的特性、属性或格式位 | CTS 源文件与函数 | 本驱动取值 |
|---|---|---|---|---|
| 句柄捕获重放 | `capture_replay.*`；`pipeline_library.configurations.{singlethreaded_compilation,multithreaded_compilation,multithreaded_compilation_dho}.*_check_capture_replay_handles`、同三组的 `*_check_all_handles` 与 `pipeline_library.configurations.misc.maintenance5`（`pipeline_library` 一段只有光追管线一侧） | 捕获重放特性 `rayTracingPipelineShaderGroupHandleCaptureReplay`、`accelerationStructureCaptureReplay` | `capture_replay` 按组名归类（本包只有光追管线的这组，本机没有它的源码）；`pipeline_library` 一段是 `vktRayTracingPipelineLibraryTests.cpp` 的 `RayTracingPipelineLibraryTestCase::checkSupport` | 两项都报假 |
| 位置获取 | `position_fetch.*` | `VK_KHR_ray_tracing_position_fetch` 的 `rayTracingPositionFetch` | `vktRayQueryPositionFetchTests.cpp` 的 `PositionFetchCase::checkSupport`（光追管线一侧按组名） | 不报这个扩展 |
| 运动模糊 | `motion_blur.*`、`motionblur.*` | `VK_NV_ray_tracing_motion_blur` | 按组名归类（本包清单里没有这组） | 不报这个扩展 |
| 不透明微贴图 | `opacity_micromap.*` | `VK_EXT_opacity_micromap` | `vktRayQueryOpacityMicromapTests.cpp` 的 `OpacityMicromapCase::checkSupport`（光追管线一侧按组名） | 报告（这一类不再成立，见表上方列表的末条） |
| 球体 | `spheres.*`、`linear_swept_spheres.*` | `VK_NV_ray_tracing_linear_swept_spheres` | 按组名归类（本包清单里没有这两组） | 不报这个扩展 |
| CPU 建结构 | `helper_invocations.cpu.*`（只有光线查询一侧） | `VkPhysicalDeviceAccelerationStructureFeaturesKHR::accelerationStructureHostCommands` | `vktRayQueryMiscTests.cpp` 的 `HelperInvocationsCase::checkSupport` | 报假 |
| 其它组的 CPU 建结构 | `acceleration_structures.*.cpu_built.*`、`acceleration_structures.*.cpu.*`、`pipeline_no_null_shaders_flag.cpu.*`（最后一段只有光追管线一侧） | `VkPhysicalDeviceAccelerationStructureFeaturesKHR::accelerationStructureHostCommands` | `vktRayQueryAccelerationStructuresTests.cpp` 的 `RayQueryASBasicTestCase::checkSupport`；`vktRayTracingAccelerationStructuresTests.cpp` 的 `RayTracingASBasicTestCase::checkSupport`（同文件 `QueryPoolResultsCase`、`RayTracingASComplexGeometryTestCase` 等的判法相同）；`vktRayTracingPipelineFlagsTests.cpp` 的 `PipelineFlagsCase::checkSupport` | 报假 |
| 顶点格式 | `acceleration_structures.format.{traditional,sparse_binding}_structures.*.<格式>.*`，`<格式>` 取 `r8g8b8_snorm`、`r16g16b16_snorm`、`r64g64_sfloat`、`r64g64b64_sfloat`、`r64g64b64a64_sfloat` | `VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR` | `vkRayTracingUtil.cpp` 的 `checkAccelerationStructureVertexBufferFormat` | 这五种格式不报这一位 |
| 64 位浮点 | `data_spill.<组>.{,v2,v3,v4,a5}float64`、`misc.shaderRecord{STD430,Scalar,ExplicitSTD430Offset,ExplicitScalarOffset}_{2,3}`（只有光追管线一侧） | `VkPhysicalDeviceFeatures::shaderFloat64` | `vktRayTracingDataSpillTests.cpp` 的 `DataSpillTestCase::checkSupport`；`vktRayTracingMiscTests.cpp` 的 `RayTracingTestCase::checkSupport`（按 `ShaderRecordBlockTest::usesF64` 判） | 报假 |
| 组句柄对齐 | `shader_binding_table.handle_alignment.alignment_{1,2,4,8}` 与同值的 `_longvec`（只有光追管线一侧） | 属性 `VkPhysicalDeviceRayTracingPipelinePropertiesKHR::shaderGroupHandleAlignment` | `vktRayTracingShaderBindingTableTests.cpp` 的 `ShaderGroupHandleAlignmentCase::checkSupport` | 16 |

- 第一类：`pipeline_library` 的非缺省变体先要 `VK_KHR_pipeline_library_group_handles` 或 `VK_EXT_pipeline_library_group_handles` 二者之一；检查捕获重放句柄的 `*_check_capture_replay_handles`、`*_check_all_handles` 与参数取 `CHECK_CAPTURE_REPLAY_HANDLES` 的 `misc.maintenance5` 再要 `rayTracingPipelineShaderGroupHandleCaptureReplay`。本驱动的组句柄是设备级计数器分配的号，应用不能指定，所以这项报假；DXR 没有对应的接口，vkd3d-proton 也把两项捕获重放特性强制置假。同组的 `*_check_group_handles` 不放行：本驱动报告 `VK_EXT_pipeline_library_group_handles` 与 `pipelineLibraryGroupHandles`，这批用例应当运行，报 `NotSupported` 时照样打印 `CTS-UNEXPECTED-NOTS`。DXR 允许对集合取着色器标识，缺这一特性时 vkd3d-proton 对集合返回空标识。
- 第六类：这批用例按 `VK_ACCELERATION_STRUCTURE_BUILD_TYPE_HOST_KHR` 建结构，要求 `accelerationStructureHostCommands`，本驱动报假——`panvk_vX_physical_device.c` 的特性报出处写着原因，同组的 `gpu.*` 变体照常运行。
- 第七类：判法与第六类相同，构建类型取 `VK_ACCELERATION_STRUCTURE_BUILD_TYPE_HOST_KHR` 的变体在用例名里带 `cpu_built`；光追管线的 `query_pool_results`、`copy_within_pipeline`、`update`、`complex_geometry` 四组改用 `cpu` 一段命名。规范把 `accelerationStructureHostCommands` 列为可选特性，`vk.xml` 已把主机侧构建标为 legacy；同组带 `gpu_built`、`gpu` 的变体照常运行。`pipeline_no_null_shaders_flag` 组的 `cpu.*` 变体同样按 `VK_ACCELERATION_STRUCTURE_BUILD_TYPE_HOST_KHR` 建结构，判法见 `PipelineFlagsCase::checkSupport`，同组的 `gpu.*` 变体照常运行。
- 第八类：CTS 对规范强制的格式缺这一位判 `Fail`，对非强制格式判 `NotSupported`。规范 `formats.adoc` 强制的六种是 `R32G32_SFLOAT`、`R32G32B32_SFLOAT`、`R16G16_SFLOAT`、`R16G16B16A16_SFLOAT`、`R16G16_SNORM`、`R16G16B16A16_SNORM`，表里五种都不在其中。本驱动按公共运行时 `vk_acceleration_struct_vtx_format_supported()`（`src/vulkan/runtime/vk_acceleration_structure.c`）报 15 种格式，含全部强制格式，BVH 构建的 `load_vertices` 也只解这 15 种。`sparse_binding_structures` 另要求 `sparseBinding`，这项检查排在格式之后，所以这一组按格式归类。
- 第九类：`data_spill` 三组（`execute_callable`、`trace_ray`、`report_intersection`）的 `float64` 变体各五种（标量、`v2`、`v3`、`v4`、`a5`），以及 `misc` 里变量表含 `double`、`dvec`、`dmat` 的 `shaderRecord*_2`、`shaderRecord*_3`，都要求 `shaderFloat64`，本驱动报假。Mali Valhall 没有 64 位浮点硬件，panfrost 编译器也不做软件模拟（mesa `src/panfrost/compiler/bifrost/bifrost_compile.c` 的注释写明 64 位浮点不支持）；同组其它数据类型的变体照常运行。
- 第十类：用例要求的句柄对齐小于 `shaderGroupHandleAlignment` 时判 `NotSupported`。本驱动取 16，规范的上限是 32，RADV、lavapipe、ANV 都报 16；`alignment_16`、`alignment_32` 照常运行。同一源码还有 `alignment_{1,2,4,8}_longvec` 变体，判法相同，开发板 CTS 包里没有，正则顺带放行。
- 判据文件把这十类写成正则：十类以外的 `NotSupported` 每行打印 `CTS-UNEXPECTED-NOTS`，`nofail` 的 absent 判据见到这种行即判失败（步骤另打印 `CTS-UNEXPECTED-NOTS-TOTAL` 的计数，正常为 0）；十类内的不打印，总数在 `CTS-SUMMARY` 里。

### 两个 DXR 样例

两个样例来自 DirectX-Graphics-Samples 的光线追踪一组，构建与清单见[应用与样例](../../testing/apps/README.md)（`D12-TEST-APPS`）：

| 名字 | 画面 |
|---|---|
| `dxr-hello-world` | 开窗口，静止。渐变背景上一个静止的三角形，没有动画 |
| `dxr-simple-lighting` | 开窗口，运动。立方体缓慢转动：相机 24 秒一圈、光源 8 秒一圈；不做红色与其他颜色的交替，也没有整屏高对比条纹 |

运行（PowerShell，在 `rk3588gpu-win` 仓库根目录下）：

```
pwsh -NoProfile -File tools\board\d12-apps.ps1 prepare dxr-hello-world
```

```
pwsh -NoProfile -File tools\board\d12-apps.ps1 run dxr-hello-world
```

`dxr-simple-lighting` 用同样的两条命令换名字。结果行是 `APP <名字> RESULT pass`，判据写在 `tools\board\d12-apps.ps1` 的文件头：程序正常关闭、没有设备移除、内核日志没有新的超时恢复与页错误、截屏的主色既不是纯黑也不是桌面背景色。

- 两个样例的着色器由构建脚本按 `lib_6_3` 编成 DXIL 库（`FxCompile` 条目的 `ShaderType` 是 `lib_6_3`），随程序链接进可执行文件。
- 两个样例都要在驱动回答的层级不为 0 时才有画面：后端不报光追管线（`RK_VK_RT=0`）时样例无法创建状态对象，结果行判失败。
- 驱动日志的要点：有 `pfnCreateStateObject: state object <对象> created: raytracing pipeline` 一行，导出数比同一进程 `created input summary export` 的行数多 1（命中组 `MyHitGroup`）；没有 `state object ... rejected` 的原因行。建立输入的转储按原样取回，作为状态对象单测的输入。
- 画面不闪烁：运动只有缓慢转动，任意 1 秒内大面积的亮暗与颜色变化不超过 3 次。

### 性能

性能的测法与判法见 [design.md](design.md) 的"性能的取法"，读数见 [platform.md](platform.md) 的"开发板实测：光追的性能读数"。三片性能切片都先把 GPU 夹在 594 MHz、片末恢复，全片内核日志不得有温控降档行：

| 切片 | 运行 | 判据 | 用时预算 |
|---|---|---|---|
| `rtperf` | ARM64 的 `vkray -perf` 两遍（旋钮取缺省），另以 `RK_VK_RT_STACK=private,auto` 只运行四个遍历用例一遍作同片参照 | 十三项逐项 `PASS`；四个遍历用例的 `checksum_id` 两遍相同且与基线相同；光追管线两个遍历用例两遍都比同片参照改进（`trace_primary` 中位数不大于参照的 97%，`trace_scatter` 为 95%；最大值小于参照的最小值。`trace_primary` 系数取 0.97 而不是 0.95 的原因：一处同时作用于对照组的优化使 `ref-private` 自身加速 2.6%，实测缺省仍快 4.1%～4.2% 且两遍分布零重叠、`range` 稳过）；十三项两遍的中位数都不大于基线中位数（两遍中位数的较大者）× 1.05 | 90 秒：开发板实测 37.8 秒，参照一步只运行四个遍历用例 |
| `rtperf-ab` | 旋钮各取一个候选值，每步一个旋钮，与旋钮未设的基准步比较；最后四步以候选值同时打开运行 `vkray -strict`、`d3d12probe -rtp`、`-rq`、`-rtas` | 各步十三项（栈与排布四项）逐项 `PASS`、头部行写出步骤设的旋钮；四步正确性的末行与项数与 `vkray`、`rt11` 两片相同；数值结论按读数判，不写进判据 | 600 秒：开发板实测 360.6 秒与 304.1 秒 |
| `dxrperf` | 两个 DXR 样例在会话 1 各运行两遍，每遍 20 秒、前 5 秒不计（画面说明见[样例运行器](../../testing/apps/README.md)，不闪烁） | 末行 `APP <名字> RESULT pass`；帧率样本不少于 10 个；帧时间中位数不大于基线 16.67 ms × 1.05 | 360 秒：开发板实测 322.0 秒（基线那一包） |

- `vkray -perf` 每个用例一行判定 `TEST perf_<用例> PASS|FAIL|SKIP …` 与一行读数 `VKRAY-PERF case=<用例> what=build|update|trace samples=5 median_us=<x> min_us=<x> max_us=<x> …`，构建另带预建与压缩后大小，遍历另带命中条数与两个校验和；开头一行写出程序读到的四个 PanVK 旋钮，证明步骤的环境变量生效。`-only perf_build`、`-only perf_trace` 只运行一组。单次提交超过 1.5 秒时这个用例判 `FAIL`（接近 2 秒的超时检测）。
- 判"改进"用同片参照而不是基线：旋钮未设时光追管线两个遍历用例比基线慢 0.96%～1.92%（持平之内，原因未查），拿基线判会把这部分算进旋钮的效果。其余用例按基线判不退。
- OMM 的分类常开，遍历的四个用例因此每次三角形命中多读同一叶结点里的 8 字节；`rtperf` 的判据不变（十三项都不大于基线 × 1.05）。
- 批量合并只在 D3D12 前端起作用，`vkray` 不经过它，`rtperf` 没有它的数值判据；它的正确性由 `rt11` 的三个探针与两个 DXR 样例判（缺省打开）。

## 子测试与判据

### `-rtas` 的七项（含能力项）

| 子测试 | 判据 |
|---|---|
| `rtas_caps` | 打印 `RaytracingTier` 与最高着色器模型；层级低于 11 时其余整组 `SKIP reason=raytracing_tier_<值>`，给了 `-force` 时仍然运行并记录每一步的 `hr` |
| `rtas_prebuild` | 三份结构的三个大小都非 0；结果大小是 256 的倍数时打印 `aligned=1`，只记录 |
| `rtas_build` | 两份底层结构带 `ALLOW_COMPACTION` 与 `ALLOW_UPDATE`，同一次调用带 `COMPACTED_SIZE` 与 `CURRENT_SIZE` 两项内联构建后信息；两项都非 0，压缩后大小不大于预建的结果大小；按 DXR 规范，未压缩过的结构的当前大小等于预建的结果大小 |
| `rtas_postbuild` | 四类各发一次；`SERIALIZATION` 的指针个数顶层为 4、底层为 0，序列化大小不小于压缩后大小加 56（顶层再加 4 个 8 字节指针）；`TOOLS_VISUALIZATION` 报的解码大小：底层结构 0 为 192、底层结构 1 为 88、顶层结构为 264 字节 |
| `rtas_vis` | 对三份结构与顶层结构的压缩副本各发一次 `TOOLS_VISUALIZATION`，按报告的解码大小建目的缓冲（整块先填 `0xcd`）后以 `VISUALIZATION_DECODE_FOR_TOOLS` 解码并读回。规范层面：头的 `Type` 与 `NumDescs` 对、各描述的 `Type` 与 `Flags` 对、描述里的地址落在目的缓冲之内、三角形的顶点集合与输入逐位相同、AABB 包含输入的盒子、顶层结构的实例描述与构建输入逐字节相同、压缩副本的解码结果与原件相同。逐字节：解码大小 192、88、264 与各字段、数据区偏移与位型；不给 `-warp` 时判，WARP 上只记录实测值（WARP 有自己的解码格式，明细行写 `driver=skipped reason=warp_format`） |
| `rtas_copy` | 克隆、按压缩后大小压缩、序列化后读回、按读回的头反序列化；序列化头的总大小等于构建后信息的序列化大小，指针个数顶层为 4；克隆与压缩副本的当前大小分别与原件、压缩后大小相符；`CheckDriverMatchingIdentifier` 对刚读回的头回兼容，GUID 取反后返回无法识别或版本不兼容 |
| `rtas_update` | 底层结构 0 的三角形沿 z 平移 +1 后原地更新；调用不移除设备，当前大小不变 |

### `-rq` 的十五项（含能力项）

| 子测试 | 判据 |
|---|---|
| `rq_caps` | 打印层级与最高着色器模型；层级低于 11 时其余整组 `SKIP`，`-force` 时仍然运行并记录每一步的 `hr` |
| `rq_cs_A`（`A_none` 遍） | 256 条光线，掩码 0xff，`tmax` 100，无光线标志 |
| `rq_cs_B`（`B_mask01` 遍） | 掩码 0x01，只命中掩码含第 0 位的实例 |
| `rq_cs_C`（`C_cull_back` 遍） | `CULL_BACK_FACING_TRIANGLES`，只留程序化图元的命中 |
| `rq_cs_D`（`D_cull_front` 遍） | `CULL_FRONT_FACING_TRIANGLES`，三角形全保留 |
| `rq_cs_E`（`E_skip_procedural` 遍） | `SKIP_PROCEDURAL_PRIMITIVES` |
| `rq_cs_F`（`F_skip_triangles` 遍） | `SKIP_TRIANGLES` |
| `rq_cs_G`（`G_cull_non_opaque` 遍） | `CULL_NON_OPAQUE`，只留不透明几何的命中 |
| `rq_cs_H`（`H_tmax_4_5` 遍） | `tmax` 4.5，6.0 与 5.0 的命中去掉 |
| `rq_cs_I`（`I_force_opaque_first_hit` 遍） | `FORCE_OPAQUE` 与 `ACCEPT_FIRST_HIT_AND_END_SEARCH`，掩码 0x01 |
| `rq_cs_root_A` | 加速结构从根描述符的 t2 取，结果与 `rq_cs_A` 相同 |
| `rq_ps_A` | 像素段盖满 16×16 的离屏渲染目标，结果与计算段的 A 遍相同 |
| `rq_ps_C` | 像素段的 C 遍，旁证正反面约定 |
| `rq_vs_A` | 顶点段 256 个点，结果与计算段的 A 遍相同 |
| `rq_copies` | 顶层结构的克隆、压缩、反序列化三份副本各运行一遍 A 遍，结果与原件相同 |

每组判据：分组计数与整数校验和等于期望值；首条光线的 t 与重心坐标相差不超过 1e-5；其余光线按同一公式在探针里算，整数字段逐位相同、浮点字段相差不超过 1e-5。

### `-rtp` 的三十一项（含能力项）

| 子测试 | 判据 |
|---|---|
| `rtp_caps` | 打印 `RaytracingTier` 与设备回答的最高着色器模型；层级低于 1.0 时其余整组 `SKIP reason=raytracing_tier_<值>` |
| `rtp_so` | 完整状态对象（一个 DXIL 库、三个命中组、着色器配置、管线配置、一份全局根签名与两份局部根签名）建立返回 0；七个标识非空、两两不同、都不全为 0；命中组里的单个着色器名与不存在的名字回空 |
| `rtp_stack` | 九项栈大小读数只记录；不带后缀的命中组名与不存在的名字回 `0xffffffff`；`GetPipelineStackSize` 等于按规范公式由这些读数计算出的缺省值；`SetPipelineStackSize(4096)` 之后读回 4096 |
| `rtp_A` | 16×16×1 派发，无光线标志，掩码 0xff，`tmax` 100；分组计数与整数校验和等于期望值 |
| `rtp_B` | 掩码 0x01 |
| `rtp_C` | `CULL_BACK_FACING_TRIANGLES` |
| `rtp_E` | `SKIP_PROCEDURAL_PRIMITIVES` |
| `rtp_F` | `SKIP_TRIANGLES` |
| `rtp_G` | `CULL_NON_OPAQUE` |
| `rtp_H` | `tmax` 4.5 |
| `rtp_I` | `FORCE_OPAQUE` 与 `ACCEPT_FIRST_HIT_AND_END_SEARCH` |
| `rtp_J` | `SKIP_CLOSEST_HIT_SHADER`，命中光线由光线生成写回初始状态 |
| `rtp_flat_A` | 递归深度 1、HG0 用单体最近命中的状态对象的 A 遍；第 7 个字（从 0 计）一律为 0 |
| `rtp_partial` | A 遍派发 13×7×1，记录缓冲先填 0xdeadbeef；91 条写入结果，165 条保持预填值 |
| `rtp_stride` | 命中组步长 128，判据同 `rtp_A` |
| `rtp_local` | 只含光线生成的状态对象，光线生成读到的四个局部根参数与写进记录的值相同 |
| `rtp_collection` | 集合 1（光线生成与两个未命中）与集合 2（三个命中组与可调用）链接成光追管线，判据同 `rtp_A`；集合与光追管线对同名导出的标识是否相同只记录 |
| `rtp_bundle` | 在 Bundle 里录 `SetPipelineState1` 与 `DispatchRays`，直接列表设根签名与根参数后执行 Bundle，判据同 `rtp_A` |
| `rtp_gi_A` | `lib_6_5` 的库（`RTP_TIER11`）建的与 `rtp_so` 同组合的状态对象，全局根签名换成四个根常量的一份，几何号乘数取 1；四个最近命中按 `GeometryIndex()` 写记录第 4 个字，判据同 `rtp_A`（校验和 544981399） |
| `rtp_gi_mul0` | 同一个状态对象，几何号乘数取 0（光线生成与 HG0 的第二条光线都不乘几何号）：底层结构 0 的两份几何都落到 HG0，判分组计数、校验和（963598967）与各组首条记录 |
| `rtp_cfg1_none` | 管线配置换成 `RAYTRACING_PIPELINE_CONFIG1`，`Flags` 取 0；判据与 `rtp_A` 相同（校验和 544981399） |
| `rtp_cfg1_tri` | `Flags` 取 `SKIP_TRIANGLES`（0x100）；管线标志等同于给每一次 `TraceRay` 上同名的光线标志，记录与 `rtp_F` 相同（校验和 365836） |
| `rtp_cfg1_proc` | `Flags` 取 `SKIP_PROCEDURAL_PRIMITIVES`（0x200）；记录与 `rtp_E` 相同（校验和 544615563） |
| `rtp_cfg1_both` | `Flags` 取 0x300：两位互斥，`CreateStateObject` 须回非 `S_OK`，明细行写出返回值 |
| `rtp_add` | 父对象 P 的配置带 `ALLOW_STATE_OBJECT_ADDITIONS`，设过管线栈大小 4096 之后经 `ID3D12Device7::AddToStateObject` 追加 HG1、HG2 得 C：`S_OK`；C 对 P 的五个名字回的 32 字节标识与 P 的相同；HG1、HG2 的标识非空且与这五个两两不同；P 对 HG1 回空；C 的管线栈大小为 4096（软件适配器对追加出来的对象回 0，这一项在软件适配器上不判，明细行写 `stack_check=warp-skip`）；再经 C 派发一遍 A |
| `rtp_add_orphan` | 先销毁 P 再经 C 派发一遍 A；然后把一个集合追加到 C 得 D，判七个旧名字的标识与 C 的相同、HGF 的标识非空，再经 D 派发一遍 A |
| `rtp_ei_A` | 命令签名只含一项 `DISPATCH_RAYS`（步长 104、不带根签名），参数缓冲里一条 16×16×1 的命令，各表地址与 `rtp_A` 相同；判据同 `rtp_A`（校验和 1549795840） |
| `rtp_ei_partial` | 同一份签名，一条 13×7×1 的命令；记录缓冲每次派发前填 `0xdeadbeef`，判 165 条保持原值与整数校验和 |
| `rtp_ei_zero` | 同一份签名，一条 0×16×1 的命令：一条光线都不派发，整份记录保持预填值 |
| `rtp_ei_count` | `MaxCommandCount` 2，两条命令依次为 13×7×1 与 16×16×1，带计数缓冲；计数取 0、1、2、5 各派发一遍（每次重新预填），四个校验和都对才 `PASS` |
| `rtp_ei_state` | 命令签名是「两项根常量（0 号根参数、偏移 1、两个双字）加 `DISPATCH_RAYS`」（步长 112、带全局根签名），列表先把 `tmax` 设成 100；两条命令 {掩码 0xff、标志 0、16×16×1} 与 {掩码 0xff、标志 0x08、13×7×1}，判分组计数、校验和（85016364）与各组首条记录 |

- 判定：每遍的分组计数（状态、实例自定义号、几何号三元组的条数）与整数校验和等于期望值；各组首条光线的 t 与命中种类、标签与期望相符（t 相差不超过 1e-5，其余各字逐位相同）；其余记录按探针内的公式逐条比对。
- 一组一个适配器时 `pass=34`：3 项框架检查加 31 项（1 项能力、2 项属性、九遍、6 个变体、十三项层级 1.1）。
- 状态对象的子对象：一个 DXIL 库子对象（`NumExports` 为 0，库里十一个函数都成为导出）、三个命中组、着色器配置（载荷 36 字节、命中属性 8 字节）、管线配置（递归深度 2）、一份全局根签名（`b0` 根常量、`t2` 根 SRV、`u0` 描述符表）与两份局部根签名。局部根签名关联四个导出；第二个局部根签名（`b2` 根常量、`t3` 根 SRV、`t4` 描述符表、`b3` 三个根常量）关联局部根参数变体的光线生成。
- 着色器表：光线生成记录 32 字节，未命中与可调用的步长 32，命中组步长 64（32 字节标识加一个双字的标签），各表起点按 64 字节对齐；局部根参数变体的光线生成记录 68 字节、步长 96。表建在默认堆上、状态 `NON_PIXEL_SHADER_RESOURCE`。

### `vkray` 的二十项

| 子测试 | 判据 |
|---|---|
| `caps` | 四个扩展都在；`accelerationStructure` 与 `rayQuery` 为真；三个上限为 2^24、2^24、2^29 |
| `sizes` | 三类几何各七个叶数的大小打印；`-strict` 时等于 [design.md](design.md) 的布局值：三角形与 AABB 为 `{ 384, 576, 768, 832, 1344, 16064, 158848 }`，实例为 `{ 384, 704, 960, 1088, 1792, 22848, 226880 }` |
| `build` | 三份结构建成，设备地址非 0；有 `VK_KHR_ray_tracing_maintenance1` 时当前字节数大于 0 且不大于预建大小。三份结构都带 `ALLOW_COMPACTION`，本驱动与 RADV、ANV 报压缩后的实际大小（本场景底层结构 0、底层结构 1、顶层结构依次为 384、320、832 字节，预建大小为 512、320、1088）；规范只要求它是结构需要的字节数，见 [design.md](design.md) 的"加速结构的头部" |
| `rq_comp_A`～`I` | 九遍计算段，判据与 `-rq` 的九遍相同 |
| `rq_addr_A` | 从推常量的设备地址取加速结构，结果与 `rq_comp_A` 相同 |
| `rq_frag_A` | 片元段 A 遍，结果与计算段相同 |
| `rq_frag_C` | 片元段 C 遍，旁证正反面约定 |
| `rq_null` | 空描述符与地址 0 各运行一遍 A 遍，每条光线的状态为 0 |
| `compact` | 压缩后大小不大于原结构；有 `VK_KHR_ray_tracing_maintenance1` 时副本的当前字节数不大于压缩后大小 |
| `serialize` | 驱动 UUID 等于物理设备的 `driverUUID`；头里的总大小等于查询到的序列化大小；底层指针个数为 4；反序列化出的结构可用 |
| `update` | 原地与异地更新各一次，都不移除设备；有 `VK_KHR_ray_tracing_maintenance1` 时两份结构的当前字节数都等于 `build` 查到的底层结构 0 的当前字节数 |
| `queries` | 压缩后大小不大于原大小；序列化大小等于压缩后大小加 56 加 8 乘实例数；顶层结构的指针个数为 4、底层结构为 0；顶层结构的当前字节数大于 0 且不大于预建大小 |

`vkray` 共四十项（第一、二段的二十项与光追管线组的二十项），每项一行 `TEST` 行；`RESULT` 行的 `pass` 与 `fail` 只计 `PASS` 与 `FAIL`，`SKIP` 不计数。

### `vkray` 光追管线组的二十项

| 子测试 | 判据 |
|---|---|
| `rtp_caps` | `VK_KHR_ray_tracing_pipeline` 在，`rayTracingPipeline` 为真；八项属性满足规范的下限与上限；`-strict` 时另判等于 32、31、16384、32、16、0、2^30、32 |
| `rtp_handles` | 建完整管线（七个组，递归深度 2）与单体管线（六个组，递归深度 1）；完整管线的七个句柄两两不同、都不全为 0；`-strict` 时前 4 字节非 0、其余为 0；按句柄搭四张表，表里的句柄与查询到的逐字节相同 |
| `rtp_A` | 16×16×1 直接派发，无光线标志，掩码 0xff，`tmax` 100；分组计数与整数校验和等于期望值（544981399） |
| `rtp_B` | 掩码 0x01，只命中掩码含第 0 位的实例；校验和等于期望值 |
| `rtp_C` | `CULL_BACK_FACING_TRIANGLES`，只留程序化图元的命中；校验和等于期望值 |
| `rtp_E` | `SKIP_AABBS`，只留三角形的命中；校验和等于期望值 |
| `rtp_F` | `SKIP_TRIANGLES`；校验和等于期望值 |
| `rtp_G` | `CULL_NON_OPAQUE`，只留不透明几何的命中；校验和等于期望值 |
| `rtp_H` | `tmax` 4.5，5.0 与 6.0 的命中去掉；校验和等于期望值 |
| `rtp_I` | `FORCE_OPAQUE` 与 `ACCEPT_FIRST_HIT_AND_END_SEARCH`，掩码 0x01；校验和等于期望值 |
| `rtp_J` | `SKIP_CLOSEST_HIT_SHADER`；命中光线由光线生成写回初始状态（0xffffffff）；校验和等于期望值 |
| `rtp_flat_A` | 单体管线的 A 遍；HG0 不发第二条光线、不调用可调用着色器，记录的第 7 个字（从 0 计）为 0；校验和等于期望值 |
| `rtp_partial` | A 遍派发 13×7；记录缓冲先填 0xdeadbeef；91 条记录写入结果，165 条保持预填值；校验和等于期望值 |
| `rtp_stride` | 命中组表的步长改为 64、标签在记录第 32 字节；判据同 `rtp_A` |
| `rtp_indirect` | `vkCmdTraceRaysIndirectKHR` 三例：16×16×1 同 `rtp_A`，13×7×1 同 `rtp_partial`，0×16×1 整份保持预填值 |
| `rtp_indirect2` | `vkCmdTraceRaysIndirect2KHR`，整份结构放在设备缓冲里；判据同 `rtp_A`；缺 `rayTracingPipelineTraceRaysIndirect2` 时 `SKIP` |
| `rtp_library` | 库 1（光线生成与两个未命中）与库 2（三个命中组与可调用）链接成最终管线；判据同 `rtp_A`；设备报 `pipelineLibraryGroupHandles` 时另判库 1 的光线生成组句柄与最终管线里的相同（PanVK 报告这一特性，这一项照判） |
| `rtp_stack` | 对每组里实际存在的着色器角色查 `vkGetRayTracingShaderGroupStackSizeKHR` 并打印；角色为 `VK_SHADER_UNUSED_KHR` 时不调用该函数；按打印值计算缺省栈大小，带动态栈的管线用该值设置后运行 A 遍；读数只记录，不设门槛 |
| `rtp_pflags_tri` | 完整管线建管线时带 `VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR`：三角形几何不产生相交，记录与 `rtp_F` 相同（校验和 365836） |
| `rtp_pflags_aabb` | 完整管线建管线时带 `VK_PIPELINE_CREATE_RAY_TRACING_SKIP_AABBS_BIT_KHR`：AABB 几何不产生相交，记录与 `rtp_E` 相同（校验和 544615563） |

- 二十项的场景与加速结构组相同，但实例 12 的 `instanceShaderBindingTableRecordOffset` 为 2，命中组因此是 HG2；该组自己建三份结构，不依赖 `build`，也不受 `update` 改动底层结构 0 的影响。
- 每组里同一判据：分组计数（状态、实例自定义号、几何号、第二条光线的实例自定义号）与整数校验和等于期望值；各组首条记录逐字段相同，`HitT` 相差不超过 1e-5。
- 设备报 `VK_KHR_acceleration_structure` 而不报 `VK_KHR_ray_tracing_pipeline`（或 `rayTracingPipeline` 为假），或取不到建管线、取句柄与派发的入口时，整组记 `SKIP`，原因 `reason=no_ray_tracing_pipeline`。
- 没有设备报 `VK_KHR_acceleration_structure` 时（例如 PanVK 设 `RK_VK_RT=0`），探针在选设备这一步跳过全部四十项：`-only` 选中的项记 `reason=no_acceleration_structure`，其余项记 `reason=not_selected`；不给 `-only` 时四十项都记 `reason=no_acceleration_structure`。
- 两项限制不在 `vkray` 的判据里：任意命中或相交阶段里的 `trace_ray` 在创建管线时返回 `VK_ERROR_FEATURE_NOT_PRESENT`；光追管线不出管线二进制，`vkCreatePipelineBinariesKHR` 返回 `VK_PIPELINE_BINARY_MISSING_KHR`。见 [reference.md](reference.md) 的"已知限制"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.2247 | 开发板（arm64，两块 Mali 适配器，`RK_D3D12_LEVEL=11_0`，不设任何光追开关）：`-rtas` 与 `-rq` 都在建第一份加速结构缓冲时被运行时拒绝（`E_INVALIDARG`），末行分别是 `RESULT pass=5 fail=10 exit=1` 与 `RESULT pass=5 fail=28 exit=1`；预建信息与驱动匹配标识两项设备级查询仍交给驱动，回答为 0 与不支持 |
| 2026-12-06 | 未生成驱动包 | 电脑（WARP）：`-rtp` 的状态对象缓存生效时 x64 与 x86 都是 `RESULT pass=34 fail=0 exit=0 skip=0`，`rtp_ei_A` 一行 `so=cached from=rtp_so`；`-rtas` `RESULT pass=10 fail=0 exit=0 skip=0`，`-rq` `RESULT pass=18 fail=0 exit=0 skip=0`；`-rtp -only rtp_ei_zero,rtp_add_orphan` `RESULT pass=11 fail=0 exit=0 skip=23`。上一次上板（三个架构、五步，960.6 秒）的证据按三个新切片回放：119 项全部通过 |
| 2026-12-07 | 30.0.1207.1212 | 性能基线（GPU 夹在 594 MHz，旋钮取未启用优化的取值）：`rtperf` 两遍各 `RESULT pass=13 fail=0 skip=0 exit=0`，读数见 [platform.md](platform.md) 的"性能基线"，`δ` 0.71%、`θ` 5%；`dxrperf` 四遍帧时间中位数都是 16.67 ms；两片的内核日志没有错误级的行、页错误、超时恢复与温控降档行 |
| 2026-12-08 | 30.0.1208.652 | 终判（缺省值 `RK_VK_RT_STACK=16,auto`、`RK_D3D12_RT_BATCH=1`，GPU 夹在 594 MHz，六片通过）：`rtperf` 两遍各 `RESULT pass=13 fail=0 skip=0 exit=0`；同片参照（`RK_VK_RT_STACK=private,auto`）`trace_primary` 68213.0 `[67928.0, 68422.4]`、`trace_scatter` 126480.7 `[126291.7, 126775.3]`，缺省值两遍 `trace_primary` 63608.7 `[63540.2, 64375.8]`、64455.1 `[64141.9, 64486.6]`（-6.75%、-5.51%），`trace_scatter` 117138.3 `[116878.1, 117368.7]`、117548.7 `[117134.2, 117990.0]`（-7.39%、-7.06%），两遍的最大值都低于参照的最小值，判改进；其余十一项相对基线 -1.09%～+1.24%，不退；四个 `checksum_id` 与基线相同（`0xa01b1725`、`0x68ea0321`）。`dxrperf` 四遍帧时间中位数都是 16.67 ms（样本 15、16、16、16 个），不退。正确性：`rt11` 的 ARM64 `-rtp` `RESULT pass=65 fail=0 exit=0 skip=0`、`-rtas` `RESULT pass=17 fail=0 exit=0 skip=0`、`-rq` `RESULT pass=33 fail=0 exit=0 skip=0`，`rt11-arch` 的 x64 与 x86 `-rtp` 同 ARM64，`vkray -strict` 两个架构 `RESULT pass=40 fail=0 skip=0 exit=0`，两个 DXR 样例 `RESULT pass`；样例的用户态日志写出 `RK_D3D12_RT_BATCH=1` 与 `2 raytracing build(s) recorded in one call (pfnBarrier)` |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径（读数所用的代码与当前代码在这些路径上完全相同，读数才算数），`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-ADV-RT[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- `源码` 行只列本目录 [README.md](README.md) 的"代码位置"表里属于本模块的文件。不写进这一行的有：`d3d12_caps.c`，归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`），本模块只用它回答 1006 的 `RaytracingTier` 与原因行；`d3d12_buffer_view.c` 与 `d3d12_buffer_view_test.c`，归[缓冲视图](../../binding/buffer-views/README.md)（`D12-BIND-BVIEW`）；`d3d12_descriptor_heap_test.c`，归[描述符堆](../../binding/descriptor-heaps/README.md)（`D12-BIND-DHEAP`）；`d3d12_shader_dxil_test.c`，归 DXIL 的几个模块（`D12-DXIL-NIR` 等）；`panvk_vX_physical_device.c`，属性回答与整份 PanVK 属性表共用。
- `d3d12_query_area.c` 与 `d3d12_cmd_rays.c` 归本模块，另被[抓取回放](../../integration/capture-replay/README.md)（`D12-INTG-TOOL`）与[间接派发](../../commands/dispatch-indirect/README.md)（`D12-CMD-DINDR`）写进各自的代码位置表。这两个文件改动时本模块的读数按变旧处理，重测一遍。
- 本机单测在 mesa 套件 `d3d12-adv`（`d3d12_rt_rules_test`、`d3d12_rtso_rules_test`、`d3d12_rt_state_object_test`、`d3d12_cmd_rtas_test`、`d3d12_cmd_rays_test`）与 `panvk`（`panvk_as_layout_test`、`panvk_rt_switch_test`、`panvk_rt_dispatch_test`、`panvk_rt_groups_test`、`panvk_rt_sbt_test`、`panvk_rt_launch_test`、`panvk_rt_stack_test`、`panvk_nir_rt_pipeline_test`、`panvk_nir_rt_calls_test`、`panvk_rt_spv_test`、`panvk_d3d12_rt_postbuild_test`）里，运行 `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-adv,panvk`，末行是 `meson test 退出码 0（明细：<构建目录>\meson-logs\testlog.txt）`，即下表的 `unit`。`{mesa-src}` 与 `{mesa-build-x64}` 按运行的工作树取：主工作树是 `mesa/src/mesa-26.0.8` 与 `mesa/build/d3d12-x64`（`mesa/build.ps1 -D3d12` 的缺省目录；第一次在主工作树运行之前，先用 `mesa/tools/d3d12-subprojects.ps1 -Src mesa/src/mesa-26.0.8` 把翻译库复制进源码树），槽位是各自的 mesa 源码树与 d12 的 x64 构建目录。开发板实测之外，主工作树上这两个套件共 82 项全部通过。
- 切片有三片：`rt11`（ARM64 的 `-rtp`、`-rtas`、`-rq`）、`rt11-arch`（x64 与 x86 的 `-rtp`）与 `vkray`（`vkray -strict`），判定写在上文"开发板上的检查"各步。两个 DXR 样例与 dEQP 抽样不在判据文件里（前者由 `tools/board/d12-apps.ps1` 运行，后者在开发板上按抽样表运行），本表不写这两项。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_rt_rules.h`、`mesa:src/panfrost/d3d12/d3d12_cmd_rtas.c`、`mesa:src/panfrost/d3d12/d3d12_query_area.c`、`mesa:src/panfrost/d3d12/d3d12_rt_state_object.c`、`mesa:src/panfrost/d3d12/d3d12_rt_state_object.h`、`mesa:src/panfrost/d3d12/d3d12_rtso_rules.h`、`mesa:src/panfrost/d3d12/d3d12_cmd_rays.c`、`mesa:src/panfrost/d3d12/d3d12_cmd_rays.h`、`mesa:src/panfrost/vulkan/panvk_d3d12_rt_pipeline.c`、`mesa:src/panfrost/vulkan/panvk_d3d12_rt.c`、`mesa:src/panfrost/vulkan/bvh/`、`mesa:src/panfrost/vulkan/panvk_vX_acceleration_structure.c`、`mesa:src/panfrost/vulkan/panvk_acceleration_structure.h`、`mesa:src/panfrost/vulkan/panvk_nir_rt.c`、`mesa:src/panfrost/vulkan/panvk_nir_rt.h`、`mesa:src/panfrost/vulkan/panvk_vX_rt_pipeline.c`、`mesa:src/panfrost/vulkan/panvk_rt_pipeline.h`、`mesa:src/panfrost/vulkan/panvk_rt_groups.h`、`mesa:src/panfrost/vulkan/panvk_rt_stack.h`、`mesa:src/panfrost/vulkan/panvk_nir_rt_pipeline.c`、`mesa:src/panfrost/vulkan/panvk_rt_sbt.h`、`mesa:src/panfrost/vulkan/panvk_nir_rt_calls.c`、`mesa:src/panfrost/vulkan/panvk_nir_rt_calls.h`、`mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c`、`mesa:src/panfrost/vulkan/panvk_rt_launch.h`、`mesa:src/panfrost/vulkan/panvk_nir_lower_ray_queries.c`、`mesa:src/panfrost/d3d12/tests/d3d12_rt_rules_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_cmd_rtas_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_rtso_rules_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_rt_state_object_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_cmd_rays_test.c`、`mesa:src/panfrost/d3d12/tests/d3d12_rtp_probe_lib.h`、`mesa:src/panfrost/d3d12/tests/gen_rtp_probe_lib.py`、`mesa:src/panfrost/vulkan/tests/panvk_as_layout_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_switch_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_dispatch_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_groups_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_sbt_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_launch_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_stack_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_nir_rt_pipeline_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_nir_rt_calls_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_rt_spv_test.c`、`mesa:src/panfrost/vulkan/tests/panvk_d3d12_rt_postbuild_test.c`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtas.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rq.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtp.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtp_dxil.h`、`gpu-win:mesa/tests/d3d12probe/hlsl/rtp_lib.hlsl`、`gpu-win:mesa/tests/vkray/`、`gpu-win:tools/board/d12-apps.ps1`、`gpu-win:tools/d12apps/build-d12-samples.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-adv,panvk` | `^meson test 退出码 0（` |
| `rt11` | 切片 | `D12-ADV-RT:rt11` | — |
| `rt11-arch` | 切片 | `D12-ADV-RT:rt11-arch` | — |
| `vkray` | 切片 | `D12-ADV-RT:vkray` | — |
