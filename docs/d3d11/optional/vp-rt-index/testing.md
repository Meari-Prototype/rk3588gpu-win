# 测试

编译期核对、单测、着色器单测、`bin_hash`、离线编译、探针、开发板切片与判据汇总；最后写已知限制。

## 编译期核对

- `Adapter.cpp` 用 `static_assert` 把 `CAPS_TYPE_D3D11_OPTIONS3` 与 `D3DDWDDM2_0DDICAPS_D3D11_OPTIONS3`、应答结构的大小与一个 `UINT` 同判。WDK 头换了取值或结构形状时编不过。
- `UmdPolicy_test` 逐值核对类型 152 的应答与运行时判据。

## 单测

- mesa 单测（`mesa\build.ps1 -Arch x64 -Test -Suites panfrost`）：`Ok: 118  Fail: 0`，`tgsi_to_nir_txd` 覆盖裁剪与剔除距离的个数属性（clip-only、cull-only、1+2 与 4+4），`pan_tess_compile` 的裁剪与剔除用例保持通过。
  - `pan_gs_tess_so_test`：域同时写 `SV_Position`、四个 varying 与两个整层选择，直通几何着色器生成后输出掩码含 `VARYING_SLOT_LAYER` 与 `VARYING_SLOT_VIEWPORT`；`nir_lower_io` 之后两个输出各写 3 次（每个输出顶点一次），poly 的 rast 段各写至少一次。另核 `SV_PrimitiveID` 仍被拒、两个整层选择不再被拒。
  - `pan_csf_layers`：CS 解释器执行 FIRST/MIDDLE 表选择与批尾普通/LAST 描述符选择。次数为 0 取 FIRST 与普通描述符，非 0 取 MIDDLE 与 LAST；地址各不相同，便于看出选错。原有的逐层 `RUN_FRAGMENT`、逐 tiler 描述符回收与寄存器保持用例继续覆盖 1、8、9、16、256 层。
  - `pan_ir_fbd`：除带标记的逐层指针外，核正常描述符生成后备用描述符仍从批开始状态生成，以及普通路径与 LAST 路径的 CRC 有效位按交集合并。待读的增量渲染报告队列（`pan_ir_oom_report_queue`）：完成点没到的记录不取出，到点的按提交顺序取出；下标绕过数组末尾；填满 256 条之后每记一条挤出最旧的一条，余下的顺序不变。
  - `pan_tess_compile`：vary 缓冲的固定槽掩码（`pan_tess.h` 的 `pan_tess_varying_fixed_mask`）不含层号与图元编号，两者都写进位置流。输入取开发板上运行的三种顶点程序的输出掩码：`opt_rtidx_*` 的几何链 rast 段（位置、`VAR1` 的颜色、层号）、u_blitter 分层清屏的顶点着色器（位置、`VAR0`、层号）、`opt_vprt_vs` 的顶点着色器（再加视口号，掩码只剩视口号）。前两种配只读普通 varying 的片段着色器，核顶点程序写普通 varying 的槽号与片段着色器用 `LD_VAR_BUF` 读的槽号相同。
    - 写视口号的顶点程序：按绘制的视口槽数与"光栅化前最后一个阶段写不写视口号"选变体（`pan_viewport_multi_variant`），再按两侧补上的视口号与 `LD_VAR_BUF` 的取舍（`pan_fs_use_ld_var_buf`）算槽号。输入是 `opt_vpidx_one` 的顶点程序（位置、`VAR1`、`VAR2`、视口号，一个视口槽）配读 `VAR1`、`VAR2` 的片段着色器，`opt_vp16` 的 rast 段（16 个视口槽），以及不写视口号的 `opt_rtidx_*` rast 段（一个视口槽，须留在单视口变体）。选变体只看视口槽数时，前一种用例报 `the vertex program writes VAR1 to slot 2, the fragment shader reads slot 1 through LD_VAR_BUF`。
    - 读层号的片段着色器：按 `opt_rtidx_psread` 的像素着色器手工搭 NIR（`VAR1` 的透视读与 `VARYING_SLOT_LAYER` 的平面读），走 `panfrost_nir_lower_fs_layer_input` 后核：层号的 varying 读一条不剩、改成一条层号副本（`PAN_LAYER_COPY_SLOT`）的读、没有 `load_layer_id`、两侧的固定槽掩码都只有副本（`0x40000000`）、不用 `LD_VAR_BUF`、`VAR1` 的槽号与写副本的 rast 段相同，并按 v10 编出非空二进制。改回读 `load_layer_id` 时副本读与 `load_layer_id` 两条失败。
    - 写层号的顶点程序（`run_vs_layer_case`）：按 `opt_rtidx_psread`、`opt_vprt_oor` 的顶点着色器搭（位置、`VAR1`、层号取实例号），走 `panfrost_nir_store_layer_copy` 与 `panfrost_nir_clamp_layer_output` 后核：固定槽掩码只有副本、层号写的是 `bcsel`（不小于层数换 0）、副本写的是 `bcsel` 之前的原值、登记了 `PAN_SYSVAL_LAYER_COUNT`、按 IDVS 编出。不写层号的顶点程序（`opt_vpidx_one` 一类）副本写常量 0、不夹。去掉夹取时三条失败。
  - 裁剪距离：`pan_fs_clip_plane_enable` 逐值（打开位 0 与写 0、2、8 个裁剪距离；D3D9 的打开位 `0x5` 与 `0xff`）；`opt_clipdist` 的三种顶点程序（位置、`VAR1`、`VAR2`、`CLIP_DIST0`）配读 `VAR1`、`VAR2` 的片段着色器，一个视口与 16 个视口各核槽号；`run_fs_clip_case` 用 `nir_lower_clip_fs` 编进两个裁剪距离的丢弃，核固定槽掩码只有 `CLIP_DIST0`、不用 `LD_VAR_BUF`、有丢弃、能编。只按光栅状态的打开位取半空间时这几条失败，其中槽号一条报 `opt_clipdist (1 viewport slot(s), single-viewport variant): the vertex program writes VAR1 to slot 2, the fragment shader reads slot 1 through LD_VAR_BUF`。
  - 域的硬件变体：`opt_vp16_ds`（16 个视口槽、域只写位置与两个普通 varying）的键（`panfrost_vs_key_link` 按单测给的取值填，与 `panfrost_build_vs_key` 同一个入口）只带多视口一位，编出的程序写视口号（`pan_vs_variant_writes_viewport`），片元阶段逐视口裁剪取到 16 个槽（`pan_fs_viewport_scissor_slots`）。键不带多视口时报 `opt_vp16_ds: the per-viewport scissor sees 0 slots, want 16`。
  - 输出集合与输入集合不一致的配对（`run_linked_varying_cases`）：按片元键 `vs_fixed_varyings`（`pan_fs_vs_fixed_varyings`）与 `pan_fs_use_ld_var_buf_linked` 的取舍，核片段着色器读的每个 varying 的槽号与顶点程序写的相同。形状取视频合成器（顶点着色器写位置、`COL0`、`VAR0`～`VAR2`；片段着色器只读 `VAR0`、只读 `VAR1` 与 `VAR2`、读 `COL0` 与 `VAR0`）与 D3D9 的语义映射（顶点着色器写 `COL0`、`TEX0`、`VAR8`、`VAR16`，像素着色器只读雾、读镜面色与雾、只读纹理坐标、全读、不读；顶点着色器写 `TEX0`、`TEX7`、`VAR21`，像素着色器只读法线），另有背面颜色、不编进裁剪丢弃时的裁剪距离、片段着色器读顶点程序没写的颜色。顶点程序只写普通 varying、或只写层号与图元编号时仍用 `LD_VAR_BUF`；v5、v7 上键位为假。对照一条：不看顶点一侧时合成器的配对相差一槽。只读 `VAR0` 的片段着色器按键位的两个取值各编一遍，两份二进制不同。这些配对尚未上板。
  - 剔除距离：`pan_cull_inside_count` 逐值（1 + 2、0 + 8、4 + 4、8 + 0、3 + 8 截成 5、9 + 1 为 0）与 `pan_cull_inside_bits`；`opt_culldist` 的顶点程序（位置、`VAR1`、`VAR2`、`CLIP_DIST0`、插值量槽）配读 `VAR1`、`VAR2` 的片段着色器核槽号。`run_vs_cull_case` 三种形状走 `panfrost_nir_store_cull_inside` 后常量折叠，按值核插值量：`opt_culldist` 实例 0 的 0 号顶点（1 个裁剪距离、剔除距离 +1、−3 → 1、0）；跨两个槽（2 个裁剪距离、剔除距离 0.0、−0.0、NaN、−1 → 1、1、0、0）；只有剔除距离（6 个，占两个插值量槽）。另核每个插值量槽一条分量从 0 起的写、固定槽掩码、按 IDVS 编出；不写剔除距离的程序不改。`run_fs_cull_case` 按 `opt_culldist` 的片元键（1 个裁剪距离、2 个剔除距离）走 `nir_lower_clip_fs` 与 `panfrost_nir_lower_fs_cull`，核固定槽掩码 `CLIP_DIST0` 加插值量槽、一条插值量读、两对导数且都在两条丢弃之前、不用 `LD_VAR_BUF`、能编。把插值量的比较改成"小于 0"、去掉 x 方向导数时共 12 条失败，例如 `vs cull case (opt_culldist): cull distance 0 (1) gives inside 0, want 1`、`fs cull case: 1 cull inside load(s), 0 ddx, 2 ddy; want 1, 2, 2`。
- `pan_viewport_array` 单测的 `test_unset_slot`：按 `opt_vp_unset` 的 4 个视口（`opt_layer_viewports` 的 0～3 号格子），视口号 0、4、1、8、2、15、3、16、0xffffffff 选到的顶点记录与片元框都是"不小于 16 取 0、其余取自己"，选到的视口有像素的只有 0～3 号（16 与 0xffffffff 落到 0 号）；`pan_viewport_slot_state` 取同号槽、从没设过时取 0 号；并集只含设过的 4 个格子。把槽改回按设过的个数夹时 5 条失败，例如 `viewport index 8 with 4 viewports set: the selected viewport has pixels, want none`。
  - `UmdPolicy_test`：类型 152 在 `DataSize` 为 0、3、4、8、12、16、96、104、232 时的字数与取值；`DataSize` 小于 4 时 `words[0]` 为 0，为 4 及以上时为 1。屏能力不支持（`RK_GS=0`）时 `DataSize` 为 0、3、4、8、12 的字数不变、`words[0]` 为 0，且类型 145、153、155 的回答不受影响。`VpRtIndexFromAnyShaderSupported`：开关开着时硬件屏与 `pan10` 仿真为真、软件屏为假，开关关着时都为假。运行时判据逐值：11.1 与 1.3 为假，2.0、2.1、2.2、2.6 为真；另输入 2.0 构建 6（假）与构建 7（真）核边界。
- 电脑上核对类型 152 的回答（软件屏，接口 2.6）：设 `RK_UMD_FL11=1`、`RK_D3D10_FAKE_SCREEN=pan10`、`RK_UMD_DDI=26`，运行 `fl11probe -swdll <x64 驱动> -opt -only opt_caps -fl 11_1`，看用户态驱动日志 `C:\rock5t\tmp\d3d10umd-<pid>.log` 的应答行：不设 `RK_GS` 时 `w0=0x1`，另设 `RK_GS=0` 时多一行原因、`w0=0x0`。软件屏在 2.6 档建 11_1 设备时功能等级核对不过（`max_texture_cube_levels` 4096），`device_created` 记失败，不影响 `GetCaps` 的读数。
- 着色器单测的 panfrost 编译（`ShaderTestHarness.c` 的 `compile_panfrost_variant_ex`）与驱动用同一份 vary 缓冲规则（`pan_tess.h`）：顶点程序的固定槽掩码取 `pan_tess_varying_fixed_mask`，片段着色器先走 `panfrost_nir_lower_fs_layer_input`，`LD_VAR_BUF` 的取舍取 `pan_fs_use_ld_var_buf`。与驱动同一规则写剔除插值量：光栅化的顶点程序按 `clip + cull` 的合并个数调 `panfrost_nir_store_cull_inside`（`pan_cull_inside_count` 的同一取法），软件变体（`--vs-sw`）不写；文件重放可用 `--fs-clip <掩码>` 按片元键的 `clip_plane_enable` 编进裁剪丢弃，顺序与驱动的 FS 变体一致（先死代码消除、删 `nir_lower_io` 之后残留的输入变量，再 `nir_lower_clip_fs`、按语义重编号）。着色器单测按单个阶段编，没有前一阶段；`--fs-clip` 不给时片元键的裁剪距离取 0，顶点键的层号副本都取 0。
- 着色器单测（`d3d10umd_shader` 与 `d3d10umd_shader_sm5`）都是 OK。新增的用例：
  - 手写的 `vs_5_0` 声明 `o0` 位置、`o1.x` 渲染目标下标、`o2.x` 视口下标并各写一次：翻译成功，NIR 有 `VARYING_SLOT_LAYER` 与 `VARYING_SLOT_VIEWPORT` 输出，panfrost 编译通过。
  - 手写的 `ds_5_0` 同形：签名按字节码的声明生成与用例自给输出签名（三条，两条是这两个系统值）各翻一次，NIR 都有两个输出；签名按字节码生成的那份经 poly 编过 panfrost v10。
  - `gs_vp_index` 与 `gs_vp_index16`（`ShaderTGSI_test.c` 的 `test_gs_viewport_index`）：输入是探针 `opt_vp16` 的两个几何着色器 `opt_gs_vp`（视口号取 `v[0][1].x` 的实例号）与 `opt_gs_vp16`（视口号写常量 16），按探针的做法（`d3dcompiler_47` 的 `D3DCompile`、`gs_5_0`、标志 0）编出的 SHEX 正文。按驱动的次序走 `panfrost_gs_prepare_nir`、`panfrost_gs_lower_nir`，rast 段再走 `panfrost_nir_lower_vs_viewport_sysvals`，核：拆分形态是 `static-per-instance`（开发板实测的 `GS draw` 行同一形态），降低前 rast 段有视口变换的两条读，降低返回真、两条读一条不剩、系统值表有视口数组的地址与个数，按 IDVS 编过 v10。输出行形如 `gs_vp_index: rast viewport transform by index=1, 0 loads left on viewport 0, 4 sysvals (viewport array yes), bytes=3200 idvs=1`。降低不顺着 `mov` 取视口号时 `gs_vp_index` 三条失败（`viewport transform not switched to the viewport index`、`2 viewport scale/offset load(s) left on viewport 0`、`viewport array address/count sysvals missing`），并打出 `a viewport scale/offset load is not dominated by the viewport index` 一行；`gs_vp_index16` 的视口号是常量，不受影响。

## `bin_hash`

dwm 着色器重放（59 个 `.dxbc`）的 `bin_hash` 与基线逐行相同。dwm 的着色器不写这两个系统值；翻译路径只在 `DCL_OUTPUT_SIV` 出现这两个名字时进入，其余着色器一步不多走。

## 离线编译

`d3d10umd_shader_test --vs-sw` 的 35 个用例全部编过（0 失败），几何着色器与流输出的离线用例结果与基线相同。内部直通几何着色器的补搬只在域写这两个系统值且带流输出时进入，其余用例的 NIR 与二进制不变。

## 探针

本项由 `fl11probe -opt` 组的 `opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_rtidx_ir`、`opt_rtidx_cube`、`opt_rtidx_gs`、`opt_vprt_vs`、`opt_vprt_ds`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread`、`opt_clip_tess_cp`、`opt_clip_psread1` 与 `opt_vp_unset` 验证：

- `opt_vpidx_one`：16×16 单层、一个视口。先由顶点着色器、再由几何着色器写 `SV_ViewportArrayIndex`（值为 0），同时输出两个普通 varying；像素着色器不读视口号，按两个普通 varying 出色。整幅与期望图、参照侧逐像素比对，容差 1。测的是单视口时视口号占 vary 缓冲的槽、片段着色器读普通 varying 的槽号与之对齐。
- `opt_rtidx_psread`：16×16、9 层二维数组、一个视口。先由几何着色器、再由顶点着色器按实例号写 `SV_RenderTargetArrayIndex`；像素着色器读 `SV_RenderTargetArrayIndex` 与一个普通 varying，蓝色取 `40+13×层号`。逐层与期望图、参照侧比对，容差 1。测的是片段着色器读层号的取值来源，第 8 层核跨过 tiler 描述符分界后读到的仍是整个视图里的层号。
- 这两项的顶点着色器那一段要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1，不满足时只运行几何着色器那一段，PASS 行写明原因。
- `opt_clipdist`：16×16 单层。顶点、几何、域着色器各一遍写两个分量的 `SV_ClipDistance`（x 分量在 NDC 的 x < −0.5 处为负，y 分量在 y > 0.5 处为负，裁掉左边 4 列与上边 4 行）与两个普通 varying，像素着色器只读普通 varying；先按一个视口运行三遍，再按 16 个视口（0 号铺满、其余是 4×4 小格，着色器不写视口号）运行三遍。整幅与期望图、参照侧逐像素比对，容差 1。外壳或域着色器建不成时只跳过域着色器那两遍，PASS 行写明原因。测的是裁剪距离是否参与裁剪、两个分量是否都生效，以及写裁剪距离的顶点程序与只读普通 varying 的片段着色器槽号是否对齐。
- `opt_vp16_ds`：64×64 单层，16 个 12×12 视口与各缩进 1～2 个像素的 16 个裁剪框，开裁剪；曲面细分绘制，域着色器只写位置与两个普通 varying、不写视口号。期望图只涂 0 号裁剪框。测的是多视口时光栅化前的最后一个阶段是域着色器且不写视口号时用的视口与裁剪框。外壳或域着色器建不成时整项 SKIP。
- `opt_vprt_oor`：64×64、4 层二维数组、16 个视口（与 `opt_vprt_*` 相同）。五个实例的视口号依次是 5、16、3、0xffffffff、7，层号依次是 2、1、4、0xffffffff、257；几何着色器那一遍按表写，像素着色器读两个下标与一个普通 varying，G 取 `16 + 视口号 % 200`、B 取 `64 + 层号 % 160`。期望：不小于 16 的视口号用 0 号视口，不小于 4 的层号画到第 0 层，G、B 是原值的颜色码；五个实例落到的（层，视口）互不相同。随后顶点着色器写同样的层号与范围内的视口号（5、0、3、0、7）再画一遍：WARP 在顶点着色器写越界视口号时不按规则画，不能当参照。顶点那一遍要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1。规则原文见[设计](design.md)的"越界与层数上限"。
- `opt_culldist`：16×16 单层、一个视口。顶点、几何着色器各一遍写一个 `SV_ClipDistance`（`v.x + 0.5`，裁掉左边 4 列）与两个分量的 `SV_CullDistance`，画两个全屏三角：实例 0 的 x 分量只在 0 号顶点为 +1、y 分量只在 1 号顶点为 +1（其余 −3），有正有负；实例 1 的 y 分量三个顶点都是 −1。像素着色器只读两个普通 varying，实例 0 出 (64,40,192)、实例 1 出 (220,230,30)。期望：左 4 列清屏黑，其余是实例 0 的颜色。整幅是实例 1 的颜色是剔除距离没生效；实例 0 只剩左下角是剔除距离按插值裁了。
- `opt_clip_psread`：16×16 单层、一个视口。顶点着色器写 `float4` 的 `SV_ClipDistance0`（40,80,120,160）/255 与 `float2` 的 `SV_ClipDistance1`（200,220）/255（都大于 0，不裁像素）与一个普通 varying，像素着色器读 `c0.z`、`c1.x` 与普通 varying 出色，期望整幅 (64,200,120)。G 读成 40 是两个寄存器读成了同一组距离（语义下标都取 0）。
- `opt_clip_tess_cp`：16×16 单层、一个视口、三角形域。`SV_ClipDistance0` 排在位置与两个普通 varying 之后（非零 D3D 寄存器），顶点着色器写它，外壳的控制点阶段原样传给域（隐式直通路径），域按 `SV_DomainLocation` 从 `OutputPatch` 插值后写出，x/y 分量裁掉左边 4 列与上边 4 行，像素着色器只读普通 varying。外壳或域着色器建不成时整项 FAIL（定向回归不降级）。测的是外壳与域的控制点输入、输出与隐式直通对裁剪距离寄存器的编号一致（改前语义下标取 D3D 寄存器号，非零寄存器会错落第二组距离）。fxc 的 `hs_5_0`、`ds_5_0` 只接受 `SV_ClipDistance0`（`X4502: Legal indices are in [0,0]`，电脑实测），第二组距离经外壳控制点传递的形状编不出来，这一面由上面的 `opt_clip_psread` 与主机单测覆盖。
- `opt_clip_psread1`：16×16 单层、一个视口。顶点着色器与 `opt_clip_psread` 相同；像素着色器保留完整的上游接口类型，指令只读 `c1`（第二个裁剪寄存器），输出 `(c1.x, c1.y, 120/255)`，期望整幅 (200,220,120)。R/G 读成 40/80 是第二寄存器按声明次序错编成了第一寄存器（`CLIPDIST[0]`）。测的是像素着色器只读两个裁剪寄存器之一时读对寄存器。
- `opt_clip_ps_partial`：顶点着色器同上；两个像素着色器的输入签名只含 `SV_ClipDistance1`（一个在 `v3.xy`、前面 `v2` 是上游没有的 `TEXCOORD7`；一个被 fxc 排在 `v1.xy`），期望整幅依次是 (200,220,120) 与 (64,128,120)：按寄存器号读上游同号寄存器。像素着色器的距离输入读上游另写的 `GENERIC[#]`，见 [SM4 翻译 › 裁剪距离与消隐距离](../../../d3d-umd/shader-translation/sm4/design.md)。
- `opt_clip_gs_read`：顶点着色器同上；三个几何着色器读上游的裁剪距离写进 `COLOR0`：输入签名是完整上游接口（读 `c1.xy` 与 `c0.z`）、只含 `SV_ClipDistance1` 且在 `v3.xy`（`v2` 是 `TEXCOORD7`）、只含 `SV_ClipDistance1` 且被 fxc 排在 `v1.xy`，期望整幅依次是 (200,220,120)、(200,220,120)、(64,128,120)：几何着色器的距离输入与像素着色器同一条规则，读上游另写的 `GENERIC[#]`。
- `opt_vp_unset`：64×64 单层，设 4 个 12×12 视口（`opt_vprt_*` 的 0～3 号格子），不开裁剪框；几何着色器按实例号写视口号 0、4、1、8、2、15、3。期望只有 0～3 号格子有颜色，各是写该视口号的实例的颜色；4、8、15 的图元一个像素都不画（没设过的视口各项为 0）。按 0 号视口画时奇数号实例画进 0 号格子。整组运行时这一项在一对新建的设备上运行（排在最后）：在用过 16 个视口的设备上只设 4 个时，运行时把 4～15 号槽清成 0，测的是"清过的槽"，不是"没设过的槽"；`-only opt_vp_unset` 与整组运行测的都是没设过的槽。

- `opt_rtidx_ir`：先运行单层 64×64 二维纹理，再运行 9 层 64×64 二维数组；每层提交 30000 个全屏三角形，9 层批跨过第 8 层的 tiler 描述符边界。逐层读回整幅，与期望图和参照侧比对，容差 1；着色器编不出时记 SKIP。
- `opt_rtidx_cube`：9 层二维数组与 6 面立方，每层一个实例写层号，逐层读回。
- `opt_rtidx_gs`：16 层每层整幅涂色；256 层阶段只画第 0、255 层并另读第 1 层确认没有被同时写入。
- `opt_vprt_vs`：16 层二维数组、4×4 个 16×16 格子里的 12×12 视口；顶点着色器同时写 `SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex`，16 个实例各写层号 i 与视口号 15−i。逐层逐像素与期望图、参照侧比对，容差 1。
- `opt_vprt_ds`：外壳输出三个控制点、三角形域与全 1 的细分因子；域着色器按 `SV_DomainLocation` 插值出全屏三角，并同时写两个下标。外壳或域着色器建不成时整项 SKIP。
- `opt_rtidx_ir`、`opt_rtidx_cube`、`opt_rtidx_gs`、`opt_vpidx_one`、`opt_rtidx_psread`、`opt_clipdist`、`opt_vp16_ds`、`opt_vprt_oor`、`opt_culldist`、`opt_clip_psread` 与 `opt_vp_unset` 不符时，每个不符层另写一行：不符像素数、实际侧四角与中心的 RGBA、整层实际颜色精确直方图的前三种及像素数。不符像素按任一通道与期望值的绝对差大于 1 计；颜色频次按精确 RGBA 统计。原有 `got/want` 仍指首个不符通道的单字节。

`opt_vprt_vs`、`opt_vprt_ds` 要两侧的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 都为 1 才运行；探针的比对口径与 SKIP 规则见[探针框架](../../validation/probe-fl/README.md)。全部离屏，不建窗口。

### 单视口与多视口的覆盖

- 每项在自己的绘制里设齐光栅化状态、视口、渲染目标与清屏，画完解绑，不依赖先后。电脑上 `fl11probe -warp -opt -fl 11_1 -only <一项>` 单独运行 `opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube`，三项都通过。
- `opt_vpidx_one` 与 `opt_rtidx_*` 设一个视口，是单视口绘制；`opt_vp16`、`opt_vprt_*` 与 `opt_vp16_ds` 设 16 个视口，是多视口绘制；`opt_clipdist` 先画一个视口、再画 16 个视口。两类绘制用 panfrost 的不同着色器变体：多视口时片段着色器多读视口号，读 varying 改经描述符；单视口时只读普通 varying 的片段着色器用 `LD_VAR_BUF`，按自己的输入掩码算偏移。着色器写视口号的单视口绘制（`opt_vpidx_one`）也按多视口变体画，见[设计](design.md)的"vary 缓冲的槽"。
- panfrost 的活动视口个数只增不减（`pan_viewport_array.h` 的 `pan_viewport_array_count_after_update`）。整组运行时 `opt_vp16` 之后各项都按多视口变体画。`opt_vpidx_one`、`opt_rtidx_psread` 与 `opt_clipdist` 排在 `opt_vp16` 之前（`opt_clipdist` 自己的后三遍设 16 个视口，排在另两项之后），整组运行与 `-only` 都覆盖单视口的路径；`opt_rtidx_gs`、`opt_rtidx_ir`、`opt_rtidx_cube` 排在之后，单视口路径只在 `-only` 的列表不带 `opt_vp16` 时覆盖。板上判据同时列整组运行与 `-only` 单独运行两种。
- 排障：单视口下分层项整层读回 `0x00000000`，缩小 tiler 堆时整层读回堆里残留的颜色（例如 `0xff 0xff 0x00 0xff`，或别的层的颜色），而先运行 `opt_vp16` 就通过，是顶点程序写普通 varying 的槽号与片段着色器读的槽号错开了一槽。层号与图元编号写进位置流，不计入 vary 缓冲的固定槽；计入时普通 varying 都写到高一槽，片段着色器读到低一槽、没写过的内容。槽号的一致性由上面的 `pan_tess_compile` 单测核对。
- 排障：`opt_vpidx_one` 的 G 读成 `0x80`（128，是第一个普通 varying 的 G）而不是 `0x28`，是写视口号的绘制按单视口变体画了：视口号占了顶点一侧的固定槽，片段着色器按不含视口号的掩码读。
- 排障：`opt_rtidx_psread` 只有 B 通道不对，是片段着色器没读到层号的副本：层号不在 vary 缓冲里，按 varying 读时读到的是视口号或第一个普通 varying 的槽。
- 排障：`opt_clipdist` 整幅都画了，是裁剪距离没编进片段着色器；只裁掉左边 4 列、上边 4 行照画，是第二个分量没生效（d3d10umd 按声明条数计裁剪距离）；只有颜色错，是写裁剪距离的顶点程序与只读普通 varying 的片段着色器错开了一槽。
- 排障：`opt_vp16` 报 `layer 0 vs expected pixel 292: got 0x00 want 0x35`（1 号格子裁剪框的左上角没有颜色，0 号格子正确），用户态日志有 `pan: vertex shader <名字>_rast: a viewport scale/offset load is not dominated by the viewport index … that load keeps viewport 0`，是几何链 rast 段的视口变换没有改成按视口号取：视口号 1～15 的实例也按 0 号视口变换，再被各自的裁剪框裁掉。见[设计](design.md)的"顶点程序"，主机上由上面的 `gs_vp_index` 单测复现。
- 排障：`opt_vp16_ds` 在 0 号格子外的相邻格子里也有颜色，是域的硬件变体没写视口号、片元阶段的逐视口裁剪取了 0 个槽，图元只按全部槽的并集裁。
- 排障：`opt_vprt_oor` 第 0 层少了层号 4 或 0xffffffff 的格子、或第 1 层多了视口 7 的格子，是层号没夹到 0（硬件只取低 8 位）；格子位置对而 B 读成 64，是片段着色器读到了夹过的层号，不是原值。
- 排障：`opt_vp_unset` 的 0 号格子是实例 5（视口号 15）的颜色，是视口号按设过的个数夹到了 0 号视口；0～3 号格子以外有颜色，是选到没设过的槽时片元阶段的框不为空。
- 排障：`opt_culldist` 整幅是实例 1 的颜色，是剔除距离没进 NIR（`tgsi_to_nir` 的 `NUM_CULLDIST_ENABLED`）或片段着色器没编进剔除那一段；用户态日志出现 `unsupported TGSI property` 是剔除个数属性没被转换器认下；左 4 列也有颜色是裁剪距离没生效；颜色错开是插值量的固定槽只在一侧。
- 排障：`opt_clip_psread` 一类的进程以 `exit=-1073740791`（`0xC0000409`）中止、日志末行 `Assertion failed: var->data.compact … nir_lower_clip.c`，是片段着色器的裁剪距离变体没有先删掉 `nir_lower_io` 之后残留的输入变量（见[设计](design.md)的"裁剪距离"）。

## tiler 堆缩小的板上判据

板上运行探针前设置缩小 tiler 堆的三个环境变量，分别取 `262144/1/2`、`262144/1/8`、`2097152/1/2` 三组 `pan_csf_chunk_size` / `pan_csf_initial_chunks` / `pan_csf_max_chunks`，确保压力批在一批内多次触发 tiler OOM。用户态建屏路径从 `pan_screen.c` 的 `config->options` 读取 driconf 覆盖值；内核建堆接受这些取值。

每组运行 `fl11probe -opt -only opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs`。通过时四项全部 PASS，内核日志有 `not grown (chunk limit reached)`，且没有 `pagefault:`、`job timeout`、`tdr:`，探针没有设备移除。

- `stall kick` 只记录，不判失败：环里的作业连续 `StallKickMs`（缺省 10 ms）没有完成，调度线程就写一次全局门铃，取出点只在整个作业完成时前进（[故障检测的设计](../../../kmd/recovery/fault-detection/design.md)的"停滞门铃"）。增量渲染的批本来就要运行几十到几百毫秒，开发板实测 64～345 ms，期间有 `no progress for 32 ms`、`149 ms` 的 I 级行，作业随后完成；行只在开机以来的第 1 次与每第 64 次写出，出现与否取决于总次数。真的卡住时有 `job timeout` 或 `tdr:` 行，探针有设备移除，这几条仍判失败。
- 内核在回复 TILER_OOM 前后暂缓 CSG SUSPEND（做法见[槽位调度的设计](../../../kmd/scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"）。`SUSPEND (origin …) held`、`held SUSPEND … sent after` 与 `TILER_OOM … not replied` 三种行只记录，含义见[槽位调度的接口](../../../kmd/scheduling/slot-scheduling/reference.md#日志行)。

不设环境变量时三个架构的 `fl11probe -opt` 都应为 `pass=26 fail=0 skip=0`（二十四项子测试加两项框架自检，项表是 `fl11probe_opt.h` 的 `t_opt_all`；电脑上 x64 版 `-opt -warp` 实测同值）；这组运行不走增量渲染，不能代替缩堆判据。整组运行里 `opt_rtidx_*` 按多视口变体画，单视口的路径不被覆盖（见上面的"单视口与多视口的覆盖"）。不设环境变量时另外单独运行 `-only opt_rtidx_gs`、`-only opt_rtidx_ir`、`-only opt_rtidx_cube` 与上面的四项列表，四次都应全部 PASS。

## 主机复现

两处上板失败都能在电脑上用离线工具复现，输入是开发板取回的落盘字节码：

- `opt_culldist` 的 `unsupported TGSI property`：

  ```
  d3d10umd_shader_test --vs-sw --tgsi --nir <p49>\93d768ea….dxbc
  ```

  改前末两行 `tgsi_to_nir FAILED (clean error): unsupported TGSI property`、`RESULT … nir=fail pan=skip`；改后 `nir=ok pan=ok`，NIR 的 `clip_distance_array_size: 1`、`cull_distance_array_size: 2`，`vs_sw=ok`。几何着色器那一份（`94b04…` 哈希前缀）同法，改后 rast 段 `pan=ok`。
- `opt_clip_psread` 的 compact 断言：

  ```
  d3d10umd_shader_test --fs-clip 0x3f --tgsi --nir opt_ps_clipread.dxbc
  ```

  改前进程中止（退出码 3），末行 `Assertion failed: var->data.compact, file …\nir_lower_clip.c, line 596`；改后 `RESULT … nir=ok pan=ok`。`opt_ps_clipread.dxbc` 由探针同一份 HLSL 用 fxc 编出。
- 不写剔除距离的着色器逐字节不变：`--nir` 打印 opt 组两份着色器（改前 96 行）与内置单测语料（改前 20889 行），改前改后各运行一遍，仅过滤 `pid=` 后 `fc /b` 两两 `FC: 找不到差异`。
- 上述判据同时钉进 `d3d10umd_shader` 单测（`test_clip_cull_distances`）：p49 两份 token 流与两份像素着色器作内置语料，核个数、剔除插值量的槽与写掩码（光栅化变体 `.xy` 一条、软件变体 0 条）、`CLIP_DIST0/1` 的输入位置与 panfrost 编译。

驱动在批执行完之后读 OOM 上下文的次数，非 0 时写：

```text
panfrost: tiler OOM: batch <序号> ran the incremental-rendering handler <次数> time(s), <层数> layer(s), <描述符数> tiler descriptor(s)
```

每个进程前 8 个发生增量渲染的批各写一行，此后每 256 个写一行。次数必须非 0；为 0 而探针失败说明失败与增量渲染无关。

- 提交路径不等 GPU，一批的行在它之后的某一次提交时写出，余下的在设备销毁时写出（见[设计](design.md)的"增量渲染的诊断"）。行的先后与批的提交顺序相同，但不紧跟在触发它的绘制之后。
- 探针被强行结束（没有销毁设备）时，最后几批的行可能没有写出。
- 输出有 `left the report queue unread` 行时，那一批的次数没有读到，不能据此判断它没有走增量渲染。

### 提交路径不等 GPU 的判据

逐批等 GPU 会降低每一个 D3D9、D3D10/11 程序的帧率，用 Unigine Tropics（x86，D3D9）判：

| 运行 | 通过 |
|---|---|
| Tropics 窗口 1024×768 运行 300 秒 | `presents` 不少于 3200，`crash events 0`，`kernel fault lines 0` |

开发板实测：提交路径逐批等 GPU 时 `presents 2304`～`2560`，不等时 `presents 3328`。

这一项不写成本模块的开发板切片：判据文件里没有运行 Tropics 的步骤；Tropics 是开窗口运行的 x86 D3D9 应用（经 `tools/board/d9-apps.ps1` 在控制台会话里运行，见[D3D9 应用测试](../../../d3d9/testing/apps/testing.md)），窗口里是连续变化的三维场景，写成切片要先按[画面安全](../../../testing/display-safety.md)定画面档并写明画面内容，属于 D3D9 应用测试的范围。

主机上运行 WARP 与编译检查；开发板上的上述判据在开发板上执行。

## 开发板切片

上面的板上判据写成同目录 `board-checks.psd1` 的三个切片，另有一个回归切片 `ir-susp`（见下一节），由判据运行器 `tools\ci\board-run.ps1` 运行。各切片都运行 `fl11probe -opt` 组的子测试：负载画在离屏目标上再读回比对，不建窗口，屏幕上不画任何内容。探针进程设 `RK_UMD_ALLOW=fl11probe.exe`，不设功能等级的测试开关（`-opt` 不带 `-fl` 时请求 11_1）。

| 切片 | 运行 | 通过 |
|---|---|---|
| `opt` | 每个探针架构运行一次整组 `-opt` | 末行 `pass=26 fail=0 skip=0 exit=0 fl=11_1`；没有 `opt_device` 行；内核日志没有错误行与页错误 |
| `opt-only` | ARM64 上不设环境变量，各在自己的进程里运行 `-only opt_rtidx_gs`、`-only opt_rtidx_ir`、`-only opt_rtidx_cube` 与 `-only opt_rtidx_ir,opt_rtidx_cube,opt_rtidx_gs,opt_vprt_vs` | 三个单项的末行 `pass=3`，四项列表 `pass=6`，都是 `fail=0 skip=0 exit=0`，点名的项都 `PASS`；没有 `opt_device` 行；内核日志干净 |
| `tiler-shrink` | 每个探针架构按上面"tiler 堆缩小的板上判据"的三组取值各运行一次四项列表 | 每组末行 `pass=6 fail=0 skip=0 exit=0`，四项都 `PASS`；内核日志有 `not grown (chunk limit reached)`，没有 `pagefault:`、`job timeout`、`tdr:`，也没有错误行；没有 `opt_device` 行。用户态的 `panfrost: tiler OOM: batch …` 行、`stall kick` 行与挂起暂缓的行只记录 |
| `ir-susp` | ARM64 上用 2048 KiB、上限 2 的堆运行 `-only opt_rtidx_ir`，设诊断注入开关 `OomSuspendTestUs = 200`（每次回 0 块之后 200 µs 对这个组挂起一次），开关改后重启 GPU 设备 | 末行 `pass=3 fail=0 skip=0 exit=0`，`opt_rtidx_ir` `PASS`；没有 `opt_device` 行；内核日志没有 `tdr: ResetEngine` 与 `job timeout`，至少一行 `sched: oom suspend test #`（注入发过挂起）与至少一行 `SUSPEND (origin …) held`（挂起被暂缓）。放行、不回复与暂缓到上限的行、用户态的 `panfrost: tiler OOM: batch …` 行只记录 |

- 条数的出处：`-opt` 组 24 项（`fl11probe_opt.h` 的 `t_opt_all` 项表）加两项框架自检 `compare_selfcheck`、`device_created`；`-only` 只运行点名的项，两项框架自检仍然运行。电脑上 x64 版 `fl11probe -opt -warp` 实测 `pass=26 fail=0 skip=0`，四次 `-only` 依次是 `pass=3`、`pass=3`、`pass=3`、`pass=6`，都是 `fail=0 skip=0`。探针加项或删项时这几个数随之改。
- `opt_device` 行：探针在一对设备被移除、或换新设备失败时写这一行，其后各项运行在换过的设备上或已移除的设备上，读数不能作数。
- `opt-only` 只运行 ARM64：单视口与多视口的着色器变体由 panfrost 按绘制的视口槽数选，与进程的架构无关；三个架构的整组运行在 `opt` 里。
- `tiler-shrink` 三个架构都运行：增量渲染只在缩小 tiler 堆时走到，ARM64、x64、x86 三份用户态驱动各自编译。三个取值是 panfrost 的 driconf 选项（`driinfo_panfrost.h`），mesa 建屏时 `driParseOptionInfo` 用同名的环境变量覆盖缺省值，切片把它们写成步骤的环境变量。
- 用户态的 `panfrost: tiler OOM` 行由 `mesa_logi` 写到探针进程的标准错误，步骤把标准错误收进程序输出。
- 探针自己的看门狗是整次运行 60 秒（`-t` 的缺省），到时以 4 退出，切片判不通过。
- "提交路径不等 GPU 的判据"不写成切片，原因见那一节。

### tiler OOM 回复前后挂起暂缓的回归

`tiler-shrink` 第一次上板时 9 次运行有 2 次设备移除，都在 `opt_rtidx_ir` 的九层批：堆到上限、驱动回 0 块、固件做增量渲染期间，系统的抢占使内核在回 0 块之后 116 µs（x86，256 KiB、上限 8）与 379 µs（x64，2048 KiB、上限 2）挂起了这个组，恢复后组再无进展，约 2 s 后复位（开发板实测）。内核据此在回复前后暂缓 SUSPEND，做法见[槽位调度的设计](../../../kmd/scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"。抢占何时到来不由探针决定，`ir-susp` 用诊断注入开关 `OomSuspendTestUs = 200` 让内核在每次回 0 块之后 200 µs 自己挂起一次，复现回复之后很快到来的挂起。

暂缓等到什么时候，曾有四种做法，各跑一片判定。开发板实测（ARM64，2048 KiB、上限 2 的堆，`-only opt_rtidx_ir`，`OomSuspendTestUs = 200`）：

| 做法 | 探针 | 内核日志 |
|---|---|---|
| 不暂缓 | `RESULT pass=2 fail=1 skip=0 exit=1`；`opt_device dut removed after opt_rtidx_ir (GetDeviceRemovedReason=0x887a0006)` | 第一次注入的挂起即写出（`… SUSPEND requested 200 us after the no-chunk TILER_OOM reply: sent`），2.26 s 后 `tdr: ResetEngine node 0: fences last completed 2299, last submitted 2301` |
| 等固件确认带回复的 CS 门铃 | 与不暂缓相同 | 没有暂缓行：注入挂起时门铃已确认，挂起照样写出，2.18 s 后 `tdr: ResetEngine node 0: fences last completed 2154, last submitted 2156` |
| 门铃之外，回 0 块之后等这个 CS 再报 TILER_OOM 或环里的作业完成（采用） | `RESULT pass=3 fail=0 skip=0 exit=0`；用户态 `batch 7 ran the incremental-rendering handler 13 time(s), 9 layer(s), 2 tiler descriptor(s)` | 没有复位。暂缓行（只写前 8 次）的原因都是 `incremental rendering after its no-chunk TILER_OOM reply is still running`。第一次在 1233 µs 后以 `TILER_OOM pending 0, job progress 1, doorbell pending 0` 放行（作业完成）；其后 7 次在 1099～4088 µs 后以 `TILER_OOM pending 1, job progress 0, doorbell pending 1` 放行（再报 TILER_OOM），放行时这次 TILER_OOM 不回复（`not replied`），恢复后固件再报 |
| 门铃之外，回 0 块之后只等环里的作业完成 | `RESULT pass=3 fail=0 skip=0 exit=0` | 2 次暂缓，都以 `job progress 1` 放行，分别在 1224 µs 与 60416 µs 后；第二次暂缓期间并进了系统的抢占（`origin 88`） |

结论：

- 停住与回复丢失无关：注入挂起时门铃已确认，只等门铃与不暂缓的结果相同。
- 增量渲染进行中的挂起恢复不了；固件停在等内核回复的点上时挂起可以恢复，恢复后固件再报 TILER_OOM，与 kbase 的说法相符。
- 只等作业完成也通过，但再报 TILER_OOM 时仍不放行，一次暂缓长到 60416 µs，带抢占位的请求要从 900 ms 的确认期限里扣掉这段时长。采用"等再报 TILER_OOM 或作业完成"，其余三种与选择它们的开关已删去；取舍记在[槽位调度的设计](../../../kmd/scheduling/slot-scheduling/design.md)的"设计选择"。

`ir-susp` 按采用的做法判通过（判据见上面切片表的 `ir-susp` 一行）：探针三项通过、没有设备移除与复位，注入发过挂起，且至少一次挂起被暂缓。只有注入行、没有暂缓行时，说明注入时暂缓的条件不成立（例如门铃与作业都已完成），挂起照样写出，这一次运行不能证明暂缓生效，切片判不通过。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D11-OPT-VPRT[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c`、`mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h`、`mesa:src/gallium/frontends/d3d10umd/Adapter.cpp`、`mesa:src/gallium/drivers/panfrost/pan_screen.c`、`mesa:src/gallium/drivers/panfrost/pan_shader.c`、`mesa:src/gallium/drivers/panfrost/pan_gs.h`、`mesa:src/gallium/drivers/panfrost/pan_gs.c`、`mesa:src/gallium/drivers/panfrost/pan_csf.c`、`mesa:src/gallium/drivers/panfrost/pan_csf_layers.h`、`mesa:src/gallium/drivers/panfrost/pan_ir_fbd.h`、`mesa:src/panfrost/compiler/pan_nir_lower_viewport_index.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites pan-gallium,d3d10umd-shader,d3d10umd-common` | `^meson test 退出码 0` |
| `opt` | 切片 | `D11-OPT-VPRT:opt` | — |
| `opt-only` | 切片 | `D11-OPT-VPRT:opt-only` | — |
| `tiler-shrink` | 切片 | `D11-OPT-VPRT:tiler-shrink` | — |
| `ir-susp` | 切片 | `D11-OPT-VPRT:ir-susp` | — |

- `code` 取 [README.md](README.md) "代码位置"表里的源文件（不含单测），另加编译器里与 Vulkan 驱动共用的 `pan_nir_lower_viewport_index.c`：写视口号的程序按视口号取视口变换参数就在那里做，`opt` 切片里的 `opt_vp16` 判的就是它。`pan_screen.c`、`pan_shader.c`、`pan_csf.c`、`Adapter.cpp` 与 `ShaderTGSI.c` 里也有别的模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行三个套件：`pan-gallium` 含 `pan_viewport_array`、`pan_tess_compile`、`pan_gs_tess_so`；`d3d10umd-shader` 在这个目录里只有 `tgsi_to_nir_txd`；`d3d10umd-common` 含 `d3d10umd_umd_policy`（`UmdPolicyCaps_test.cpp`，类型 152 的应答与运行时判据）。三个套件里别的单测失败时这一项同样不通过。
- 不在本表的单测：`d3d10umd_shader`、`d3d10umd_shader_sm5` 只在打开 `gallium-d3d10umd`、`build-tests` 且 `gallium-drivers` 含 `panfrost` 的构建目录里编译（见[电脑单测的套件](../../../testing/host/mesa-unit/suites.md)）；`pan_csf_layers` 与 `pan_ir_fbd` 只登记在 `src/gallium/drivers/panfrost/meson.build`，要 `gallium-drivers` 含 `panfrost` 且打开 `build-tests`。D3D12 档的目录 `gallium-drivers` 为空，这几项都没有；它们按上面"单测"一节运行。

## 已知限制

- 层号字段只有 8 位，一个批最多 256 层。绑定的视图超过 256 层时只绑前 256 层，每进程写一行原因；层号不小于绑定的层数时画到第 0 层。
- 域写 `SV_PrimitiveID` 且带流输出时不再被拒（`pan_nir_add_primitive_id_output` 之后、`pan_nir_poly` 的直通生成器逐顶点搬全部来源输出，含 `SV_PrimitiveID`；`pan_gs_tess_so_test` 的 `check_primitive_id` 核 NIR 与 poly 改写后 rast 段都写它）。旧实现（直通生成器与 poly 胶水移到共用编译器之前）曾按"直通程序搬不动"拒绝，行文见[设计](design.md)的"出错时的处理"。
- 域写满 32 个通用槽且带流输出时找不到空闲槽补搬两个整层选择，直通程序无法创建，整笔不画并写原因。带这两个系统值的输出签名最多 32 条，实际到不了这里。
- 被剔除距离剔掉的图元仍然光栅化，片元在片段着色器里丢弃（见[设计](design.md)的"剔除距离"）；像素数与不剔除时相同，只是不写。
