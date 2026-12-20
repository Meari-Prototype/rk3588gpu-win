# 着色器模型 4.0 与 4.1 的测试

本文件写主机单元测试、离线普查工具、开发板测试和验证记录。

## 单元测试

一个可执行文件两种用法：不指定参数时运行内置用例，`meson test` 用这一种；指定文件参数时是离线普查工具。

内置用例经过与开发板上相同的一条链：D3D 字节码 → TGSI → `tgsi_to_nir` → `nir_validate_shader` → panfrost 的 v10 编译。假屏的能力位取 panfrost 的值，GPU ID 取 Mali-G610 的 `0xa8670000`。用例的输入取自开发板实测的 59 个 dwm 着色器字节码，可以整批重放，判据是全部通过且输出逐字节相同。

1. 编测试档。测试目标只在指定 `-Dbuild-tests=true` 的构建档里出现，上板的 arm64 档不指定它。在仓库根目录运行：

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d3d10-x64t -Suites d3d10umd
   ```

   结果：构建目录里出现 `d3d10umd_shader_test.exe`。

2. 运行测试。

   ```
   meson test -C mesa\build\d3d10-x64t d3d10umd_shader
   ```

   结果：`1/1 d3d10umd - mesa:d3d10umd_shader OK`，末行 `PASSED: 0 failure(s)`。

组名用文档号 `D3D-SHD-SM4`。

| 用例组 | 覆盖什么 |
|---|---|
| `*_array_const`、`*_array_dynamic`、`ps_array_dynamic_big` | 可索引临时的常量下标与动态下标；大数组使用 scratch 空间 |
| `*_icb_const`、`ps_icb_dynamic` | 立即数常量缓冲的相对读 |
| `*_min_precision` | 最小精度扩展记号不改变结果 |
| `*_early_return` | 顶点着色器写完输出后提前返回 |
| `many_arrays` | 第 257 个可索引临时数组无法获得数组号，要识别出来 |
| `vs_input_indirect_*`、`vs_input_untyped` | 输入寄存器的相对寻址 |
| `ps_dual_src`、`blend_reads_src1` | 双源混合的变体选择 |
| `clean_errors`、`indirect_errors` | 无法翻译的输入返回错误，不终止进程 |
| `sm41` 的 13 个用例 | 4.1 的四条指令、立方体数组、`ldms`、采样号、`oMask`、两种插值位置 |
| `gs`、`gs_errors` | 几何着色器的输入、`emit` 和图元类型；无法翻译的输入返回错误 |
| `switch_*`、`loop_*_cont`、`cont_values` | switch 的各种形态与循环里的 `continue` |

- 两个大表在堆上分配，内置用例全部通过，59 个 dwm 着色器的重放输出与改动前逐字节相同。
- 本模块的几条回错与像素输入另有用例在 `d3d10umd_shader_sm5`（手写 token 流）：
  - `gs_input_patch3`：几何着色器 `dcl_inputprimitive patch3` 回错，原因含 `input primitive 10`；`cb_relative_70000`：`mov o0, cb0[r0.x + 70000]` 回错，原因含 `70000`；`resinfo_rcp_t200`：`resinfo_rcpFloat r0, l(0), t200` 回错（槽号越过 128 个资源）。
  - `resinfo_rcp_cube_array`：立方体数组上的 `resinfo_rcpFloat` 发两条 `RCP`（宽与高），整链编过 panfrost。
  - `ps_siv_scalar`：`dcl_input_ps_siv constant v1.z, render_target_array_index` 与 `v2.w, viewport_array_index`，`mov o0.x, v1.z`、`mov o0.y, v2.w` 两条 `MOV` 的源分量选择都是 `x`，整链编过 panfrost。

### 离线普查工具

1. 把落盘的着色器文件逐个输入工具。

   ```
   d3d10umd_shader_test C:\rock5t\tmp\shaders\*.dxbc
   ```

   结果：每个文件一行 `RESULT`，含 `bin_hash=`、`gs=`、`pan=` 等字段。

- 参数 `--tgsi`、`--nir` 打印中间结果；`--dual-src` 按双源混合编像素着色器；`--vs-sw` 另编顶点着色器的软件变体。
- `--dump-selftest` 手动核对转储开关与落盘路径：开关文件不存在时核成功与失败路径都不写盘、说明行是 `dump=off`；开关打开时会在 `C:\rock5t\tmp\shaders` 写一个文件再删掉。`meson test` 不运行它。
- 断言失败时进程终止，退出码 3，因此普查脚本按文件逐个起进程。
- 着色器模型 5.0 的 HLSL 语料和对应的另一套单测属于[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`），本文件不写。

## 开发板测试

工具是包内的 `d3d11probe`。与本模块相关的有两套：

| 套 | 覆盖什么 | 判据 |
|---|---|---|
| 缺省套 | 顶点与像素着色器 4.0 的基本翻译：绘制步骤绑的 `vs_full`、`vs_vb`、`ps_color` 都是 HLSL 编的 `vs_4_0` 与 `ps_4_0` | `RESULT pass=8 fail=0 exit=0 fl=10_1` |
| `-fl101` | 4.1 的指令：`fl101_gather4`、`fl101_lod`、`fl101_ms_depth`（`ldms`）、`fl101_sampleinfo`（含 `GetSamplePosition`）、`fl101_raster_ms` | `RESULT pass=12 fail=0 exit=0 fl=10_1` |

1. 运行缺省套。

   ```
   d3d11probe -t 60000
   ```

   结果：`TEST draw_solid PASS`、`TEST vb_draw PASS`，末行 `RESULT pass=8 fail=0 exit=0 fl=10_1`。

2. 运行 4.1 套。

   ```
   d3d11probe -fl101 -t 60000
   ```

   结果：`FL101 gather4 = …`、`FL101 lod clamped=… unclamped=…`、`FL101 sampleinfo: count 4, positions = D3D standard 4x`，末行 `RESULT pass=12 fail=0 exit=0 fl=10_1`。

- 几何着色器与流输出的探针在[几何着色器编译与直接绘制](../../gs-so/gs-compile/README.md)与[流输出](../../gs-so/stream-output/README.md)。
- 裁剪距离由 `fl11probe -opt -only opt_clipdist` 核：顶点、几何、域着色器各写两个分量的 `SV_ClipDistance`（`o3.xy` 一条声明）与两个普通 varying，裁掉左边与上边各四分之一，像素着色器只读普通 varying；先一个视口、再 16 个视口，与 WARP 逐像素比。只裁掉左边四分之一（上边没裁）是第二个分量没生效；整幅都画了是裁剪距离没进片段着色器；颜色错是普通 varying 错开了一槽。项目说明见[探针框架 › 参考](../../../d3d11/validation/probe-fl/reference.md)。
- 片段着色器编进裁剪距离丢弃后的槽号与产物由 panfrost 的 `pan_tess_compile` 单测核（`opt_clipdist` 的三种顶点程序掩码、`run_fs_clip_case`），见[视口与渲染目标索引 › 测试](../../../d3d11/optional/vp-rt-index/testing.md)。
- 消隐距离由 `fl11probe -opt -only opt_culldist` 核：顶点、几何着色器各一遍写两个分量的 `SV_CullDistance` 与一个 `SV_ClipDistance`（`fxc` 排成 `o3.x` 的裁剪距离与 `o3.yz` 的消隐距离），两个全屏三角里一个的第二个消隐距离在三个顶点上都为负、整个丢掉，另一个有正有负、照画不裁；左边 4 列由裁剪距离裁掉。整幅是第二个三角的颜色是消隐距离没生效；大部分像素是清屏黑是消隐距离按插值裁了。插值量的写与读由 `pan_tess_compile` 的 `run_vs_cull_case`、`run_fs_cull_case` 核。
- 像素着色器读裁剪距离由 `fl11probe -opt -only opt_clip_psread` 核：顶点着色器写 `float4` 的 `SV_ClipDistance0` 与 `float2` 的 `SV_ClipDistance1`，像素着色器读 `v2.z` 与 `v3.x` 出色。G 读成 40（`c0.x`）是两个寄存器读成了同一组距离。只读第二个寄存器的形状由 `-only opt_clip_psread1` 核：像素着色器保留完整接口、指令只读 `c1`，R/G 读成 40/80 是第二寄存器按声明次序错编成了第一寄存器。像素着色器的输入签名只含 `SV_ClipDistance1` 的两种形状由 `-only opt_clip_ps_partial` 核：`v2` 放上游没有的 `TEXCOORD7`、`SV_ClipDistance1` 在 `v3.xy` 时读到上游 `o3` 的 (200,220)；只声明位置与 `SV_ClipDistance1`（fxc 排在 `v1.xy`）时读到上游 `o1` 的 `COLOR0` 的 (64,128)。R/G 读成 40/80 是距离输入按像素着色器自己的签名编号、没有按寄存器号读。裁剪距离经外壳控制点传给域着色器由 `-only opt_clip_tess_cp` 核（fxc 的 `hs_5_0`、`ds_5_0` 只接受 `SV_ClipDistance0`，第二组语义的接口编不出来）。
- 消隐距离进 NIR（`tgsi_to_nir` 的 `NUM_CULLDIST_ENABLED`）与像素着色器输入的语义下标有主机单测：`d3d10umd_shader` 的 `test_clip_cull_distances` 用开发板落盘的顶点与几何着色器、fxc 编出的两份像素着色器作语料，核两个个数、剔除插值量的写与不写、顶点与几何着色器 `CLIP_DIST0/1` 的落点与 panfrost 编译，像素着色器的距离输入读 `GENERIC[#]`、不读 `CLIP_DIST`（`generic_input_mask` 与 `clip_input_mask`）；`tgsi_to_nir_txd` 用合成 TGSI 核四个个数组合；`d3d10umd_shader_sm5` 的 `hs_sig_clipdist_reg3`、`ds_sig_clipdist_reg3` 核外壳与域的非零寄存器编号。两处上板失败的主机复现命令与改前、改后输出见[视口与渲染目标索引 › 测试 › 主机复现](../../../d3d11/optional/vp-rt-index/testing.md)。
- 几何、外壳与域着色器的距离输入有主机单测：`d3d10umd_shader` 的 `test_gs_clip_input_by_register` 用 fxc 编出的两份几何着色器（探针 `opt_clip_gs_read` 的 `full` 与 `hole`）与一份把 `dcl_input` 换成 `dcl_input_siv … clip_distance` 的变体，带 DDI 输入签名翻译，核输入里没有 `CLIP_DIST`、读的寄存器落在 `GENERIC[#]`、几何链能编过；`d3d10umd_shader_sm5` 的 `hs_sig_clipdist_reg3`、`ds_sig_clipdist_reg3`（探针 `opt_clip_tess_cp` 的外壳与域）核外壳的控制点输入与输出、域的控制点输入是 `GENERIC[3]`，域的输出是 `CLIP_DIST0` 加另写份 `GENERIC[3]`。WARP 上的对照见 `fl11probe -opt -only opt_clip_gs_read`。
- 失败时的样子：日志里出现 `shader create failed #…` 加 `reason=`。原因是前端翻译记下的时候，同时有一行 `shader translation failure` 和落盘的字节码。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.1543 | `tgsi_to_nir` 的 6 处断言改为返回错误后，板上断言 0 条，回归全部通过 |
| 2026-10-22 | 0.0.1022.1122 | 缺省套 8/8、4.1 套 12/12，`gather4`、`lod`、`sampleinfo` 的采样位置都对 |
| 2026-10-23 | 0.0.1023.206 | 缺省套 8/8，4.0 的顶点与像素着色器全部通过 |
