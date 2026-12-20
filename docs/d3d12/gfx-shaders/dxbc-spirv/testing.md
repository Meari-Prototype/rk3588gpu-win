# DXBC 翻译接入的测试

上级：[DXBC 翻译接入](README.md)。设计见 [design.md](design.md)，接口见 [reference.md](reference.md)。

计算阶段与图形阶段的翻译由单测 `D12-GSH-DBSPV`（可执行文件 `d3d12_shader_dxbc_test`）核对，套件 `d3d12`。计算管线状态收 DXBC 的用例在 `D12-DXIL-CPSO (pipeline state)` 里，见[计算管线的测试](../../shaders/compute-pso/testing.md)；图形管线状态收 DXBC 的用例在 `D12-PSO-GPSO` 里，见[图形 PSO 组装的测试](../../gfx-pipelines/graphics-pso/testing.md)。这些用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是 `d3d12_shader_dxbc_test: PASS (0 checks failed)`，退出码非 0 表示失败。

## 输入

语料在 `mesa` 的 `src/panfrost/d3d12/tests/dxbc/`：HLSL 源文件与生成脚本 `gen_dxbc_corpus.py`。脚本用 fxc 编出七份计算语料、十五份像素语料与三份顶点语料，写 `tests/d3d12_dxbc_corpus.h`。每份语料保存三样：

- fxc 编出的完整 DXBC 容器（`container`）。
- 容器里 `SHEX` 部分的数据，即令牌流（`token`）。
- 按 fxc 的 `ISGN`/`OSGN` 部件转成的 DDI 签名条目（`input_signature`、`output_signature`）。

计算语料的七份是：空着色器、原始 UAV、结构化 SRV 加原始 UAV、类型化 UAV、4 个双字的根常量加原始 UAV、根 CBV 加原始 UAV，以及 SM 5.1 用资源空间 1 的原始 UAV 与根 CBV。图形语料里另有三份：`ps_5_0_const`（没有输入、输出常量颜色）、`vs_5_0_interp_two`（输出 SV_Position 与两个插值量）、`ps_5_0_read_one`（声明同样三项、只读其中一项）。开发板上还没有 DXBC 着色器的实收参数，签名条目取语料按 fxc 输出转成的 DDI 形式；开发板取得实收值后按原样补入。

## 用例

| 用例 | 输入 | 核对 |
|---|---|---|
| 七份语料译成功 | 每份语料配覆盖其资源的根签名：空语料用空签名；原始 UAV 与类型化 UAV 各用根 UAV 或 UAV 表；结构化 SRV 用 SRV 表加根 UAV；根常量用 4 个双字的根常量加根 UAV；根 CBV 用根 CBV 加根 UAV；空间 1 的语料用空间 1 的根 UAV 与根 CBV | 返回空指针；SPIR-V 以 `0x07230203` 开头、字节数是 4 的倍数；入口名 `main`、阶段为计算；工作组三维与同形 DXIL 语料相同 |
| 失败行 | 资源空间不符（空间 1 的 UAV 配空间 0 的根 UAV）；翻译库自己报错；同一阶段第二次失败 | 行里有 `bytecode=DXBC`、`sm=5_0` 或 `sm=5_1`、哈希与原因串；翻译库报错时另有 `translator=` 的第一条错误；第二次只计数不写行 |
| 拒绝 | DXBC 程序交 DXIL 入口；DXIL 程序交 DXBC 入口；顶点令牌流交计算入口；令牌流被截断；令牌流字节数不是 4 的倍数 | 各自返回原因，写出字节码种类、种类或长度；不写 SPIR-V |
| 落盘 | `RK_D3D12_DUMP_SHADERS=1` | 工作目录出现 `<哈希>.dxbc` 与 `<哈希>.spv`；容器逐项核对头、部件表、`ISG1`、`OSG1`、`SHEX` 与令牌流字节 |
| 图形：同形的一对 | `vs_5_0` 加 `ps_5_0_const`，两段都用图形入口，键由阶段链接算 | 顶点段阶段 1、`SV_Position` 是 `Position` 内建；像素段阶段 0、`SV_Target0` 在位置号 0；工作组三维为 0 |
| 图形：两个插值量 | `vs_5_0_interp_two` 加 `ps_5_0_read_one` | 两段都译出；SPIR-V 里位置号 1、分量号 0 与 2 各一处（同一寄存器的两项）；键里的名字是 `RKS`、语义号 4 与 6 |
| 图形：SM 5.1 与深度 | `vs_5_1` 加 `ps_5_0_depth` | 顶点段译出；像素段的 `SV_Depth` 是 `FragDepth` 内建 |
| 图形：系统值检查 | 改写 `ps_5_0` 的一条签名条目：像素输入的 `SystemValue=4`（`SV_RenderTargetArrayIndex`）、像素输出的 23（`SV_Barycentrics`）、像素输出的 70、像素输入的 11（细分因子）；`ps_5_0_depth`；计算令牌流交图形入口 | 4 与 5 按能力判定，23～25 无条件拒绝，原因串写出要求的字段、为假的字段与四项能力的实际取值：像素输入的 4 在四项能力都为真时放行，输出的 23 拒绝；70 与 11 不在拒绝表里，放行；`ps_5_0_depth` 的检查放行，并译出 SPIR-V；计算令牌流交图形入口时拒绝且 `unsupported` 置真 |

计算管线状态的用例用七份计算语料的 DDI 形式各建一个着色器对象与一个计算管线状态，`pShaderCode` 交完整容器。建成行的资源计数与工作组与同形 DXIL 语料相同（空语料对 DXIL 的空着色器 `cs_empty`）；空间 1 的语料在 DXIL 一侧没有空间 1 的条目，计数按一个根 UAV 加一个根 CBV 核，工作组与空语料 `cs_empty` 比。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | —（未上板） | 计算阶段的翻译入口：六份 fxc 计算语料在对应根签名下译出 SPIR-V，入口 `main`、阶段计算、工作组与同形 DXIL 语料相同；失败行写出 `bytecode=DXBC`、`sm=` 与 `translator=`；五项拒绝各返回原因；落盘的容器逐项与合成结果相同。x64 全库单测通过（外部共享契约头导致的 `pan_wddm_kmod_video` 失败不计），核心级回归的计算语料编译用例全过。 |
| 2026-11-14 | —（未上板） | 计算管线状态收 DXBC：六份计算语料的着色器对象与计算管线状态都建成，建成行的资源计数与工作组与同形 DXIL 语料相同；反射与翻译都收 DXBC，不再按字节码种类回 `E_NOTIMPL`。ARM64 产物只导出 `OpenAdapter12`。 |
| 2026-11-14 | —（未上板） | 图形阶段的两个入口：同形的一对（`vs_5_0` 加 `ps_5_0_const`）、两个插值量、SM 5.1 顶点、写 `SV_Depth` 的像素各译出 SPIR-V，位置号 1 与分量 0、2 落进顶点与像素两段；系统值的四个拒绝各写出系统值名与归属，放行的 `oDepth` 不拒绝；计算令牌流交图形入口时拒绝。图形管线状态的四个用例建成，建成行按段写各自的程序版本、DXBC 的段写 `bytecode=DXBC`，位置号表的条数与同形 DXIL 管线相同。x64 全库单测 221 过（外部共享契约头导致的 `pan_wddm_kmod_video` 失败不计）。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
