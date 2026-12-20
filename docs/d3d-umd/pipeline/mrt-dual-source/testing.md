# 多渲染目标与双源混合的测试

## 单元测试

单元测试是 `d3d10umd_shader`，覆盖双源的三组用例（`d3d10umd/meson.build`）。

| 用例 | 覆盖什么 |
|---|---|
| `ps_dual_src` | 变体开时 `o1` 变成 `DATA0` 加双源下标、src1 类型为 32 位浮点；变体关时保留 `DATA1`、不发 src1；只写 `o0` 的着色器两种变体二进制相同 |
| `ps_single_out` | 不写第二个输出的着色器不受变体影响 |
| `blend_reads_src1` | 判据的边界：混合关、逻辑运算、只有 1 号目标读 SRC1、常规 alpha 混合都不视为双源 |

- 用例在 `ShaderTGSI_test.c`。

1. 配一个开了单测的 x64 档。参数照 `mesa\x4-panfrost.ps1 -D3d10umd -Arch x64`，把 `-Dbuild-tests=false` 换成 `true`；单测要 panfrost，软件档的 `mesa\build.ps1 -D3d10umd` 编不出来。
2. 运行这一组。

   ```
   mesa\build\<构建目录>\src\gallium\frontends\d3d10umd\d3d10umd_shader_test.exe
   ```

   结果：`ps_dual_src: key off DATA1=1 idx1=0 src1=0x0; key on DATA1=0 idx1=1 src1=0xa0`、`blend_reads_src1: checked`、`PASSED: 0 failure(s)`。

- 带 `--dual-src` 时按变体打开编，可用来对比同一批着色器的二进制。

## 开发板测试

工具是包内的 `d3d11probe`（`mesa/tests/d3d11probe/d3d11probe.c`）。

| 探针项 | 覆盖什么 |
|---|---|
| `d2d_dualsrc` | 双输出着色器加 `(SRC1_ALPHA, INV_SRC1_ALPHA)` 混合，整张读回应为 128 灰 |
| `fl101_indep_blend` | 两个渲染目标各自混合：0 号目标相加、1 号目标乘，两张 16×16 整张比对 |

1. 运行双源项所在的 Direct2D 套。

   ```
   d3d11probe -d2dtext -t 60000
   ```

   结果：`TEST d2d_dualsrc    PASS`，`RESULT pass=12 fail=0 exit=0`。

2. 运行多渲染目标项所在的功能等级套。

   ```
   d3d11probe -fl101 -t 60000
   ```

   结果：`FL101 indep_blend rt0: all 16x16 = 128,192,64,255`、`FL101 indep_blend rt1: all 16x16 = 32,64,0,255`、`TEST fl101_indep_blend PASS`。

- 双源失败时的样子：`got 0,0,0,0 want 128,128,128,128`，即 src1 读成 0、结果等于清屏色。
- 多目标失败时的样子：1 号目标读回清屏色，说明该目标根本没被写。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.949 | `d2d_dualsrc` 失败，src1 读到 0，结果为 0 |
| 2026-10-16 | 0.0.1016.1407 | Direct2D 套 12/12，`d2d_dualsrc` 通过 |
| 2026-10-16 | 0.0.1016.2306 | 功能等级套 12/12，`fl101_indep_blend` 两个目标都通过 |
