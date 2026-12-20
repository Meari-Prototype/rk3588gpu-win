# 阶段链接与插值的测试

上级：[阶段链接与插值](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-GSH-LINK` | `d3d12_shader_link_test` | `d3d12_shader_link.c` 的 `d3d12_shader_link_gfx`，以及图形翻译入口不装阶段输入输出回调时译出的位置号 |

随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <构建目录>
```

通过时末行是：

```
d3d12_shader_link_test: PASS (0 checks failed)
```

退出码非 0 表示失败。日志经 `d3d12_log_set_sink` 收进用例的缓冲，不写真实日志文件；每个用例开头清计数，因此"同一原因只写第一次"的口径逐个用例生效。

## 输入

DDI 签名副本由用例按运行时的规则从各着色器的签名构造（寄存器、掩码、系统值取 dxc `-dumpbin` 的签名表），语料是 dxc 编出的真实 DXIL 程序（`tests/d3d12_dxil_corpus.h`，由 `tests/dxil/gen_dxil_corpus.py` 生成）与 fxc 编出的 DXBC 令牌流（`tests/d3d12_dxbc_corpus.h`）。

| 用例 | 输入 | 核对 |
|---|---|---|
| 1. 同形顶点着色器加无输入像素 | `gfx_vs_position` 与 `gfx_ps_constant`；顶点输出一项取开发板实测的 OSG1：`SystemValue=1`、`Register=0`、`Mask=0xf`、`RegisterComponentType=3`、`MinPrecision=0`（开发板实测） | 顶点键输出表 1 项，系统值 1、寄存器 0、掩码 `0xf`、位置号与分量 0；像素键两表为空；两段各译一次：顶点出 `BuiltIn Position`，像素的 `SV_Target0` 在位置号 0 |
| 2. 顶点输出两个插值量、像素只读其中一个 | `gfx_vs_interp_two` 与 `gfx_ps_read_one`；`TEXCOORD0` 在寄存器 1 的 xy，`TEXCOORD1` 在寄存器 1 的 zw | 两侧位置号 1、分量 0 与 2；`linked_inputs` 2；两侧的 SPIR-V 都有位置号 1 与分量 2 |
| 3. 像素多一项顶点输出里没有的输入 | `gfx_vs_interp_two` 与 `gfx_ps_read_three`；多一项寄存器 2 的 xy | `unwritten_inputs` 1；日志恰有一行 `pixel input 3 at register 2` 与 `its value is undefined by the D3D rule`；像素段仍能译出，输入在位置号 2 |
| 4. 带裁剪与剔除距离的顶点着色器 | `gfx_vs_clip` | 两项系统值 2 与 3、位置号 0；SPIR-V 有 `BuiltIn ClipDistance` 与 `CullDistance` |
| 5. 五种插值方式各一项 | `gfx_vs_interp_modes` 与 `gfx_ps_interp_modes` | 两侧位置号逐项相同；两侧译出的 SPIR-V 各有 `Flat`、`NoPerspective`、`Centroid`、`Sample` 四种修饰（翻译库按元数据发） |
| 7. 表项超过 32 项 | 顶点输出 33 项；像素输入 33 项 | 两次都拒绝，原因带 `exceeds 32`，日志各一行 |
| 8. 没有像素着色器 | `pixel=NULL` | `has_pixel` 假；像素键两表为空；顶点仍能译出 |
| 9. 种类不符与空参数 | `out=NULL`；顶点为空；计算程序当顶点；顶点程序当像素 | `out=NULL` 回字面量；其余各写原因 |
| 10. DDI 签名是并集 | 顶点输出多一项着色器没有的寄存器 3 | 仍然算完，第二项位置号 3，顶点仍能译出 |
| 11. 同一份输入算两次 | 第 2 项的两份着色器，点拓扑一次假一次真 | 两次的键相同；点拓扑不同时不等；改一项的位置号后不等 |
| 12. DXBC 的链接 | `vs_5_0_interp_two` 与 `ps_5_0_read_one` | 位置号 1、分量 0 与 2；与同形 DXIL 管线逐项相同 |
| 13. DXBC 的插值方式 | 五份 `ps_5_0_interp_*` | 线性一份不带四种修饰；其余四份各只带 `Flat`、`Centroid`、`NoPerspective`、`Sample` 之一 |
| 14. DXBC 与 DXIL 混用 | DXBC 顶点加 DXIL 像素，反之亦然 | 两侧按寄存器与分量对位 |
| 15. 读 `SV_SampleIndex` 的像素着色器 | 开发板实测的程序（探针 `gsh_ps_sampleindex`，1240 字节，`ShaderCodeHash` 为 `f0258444c7fd85406d2d36144269c0fd`）；输入条目 `SystemValue=10 Register=4294967295 Mask=0x1 RegisterComponentType=1 MinPrecision=0`，输出条目 `SystemValue=0 Register=0 Mask=0xf RegisterComponentType=3 MinPrecision=0`（开发板实测） | 链接成功；输入记作系统值 10、寄存器 `0xffffffff`、位置号 0；两项计数 0；SPIR-V 有 `BuiltIn SampleId` |
| 16. 像素输入的系统值 | dxc 编的像素着色器，输入 `SV_Position`、`TEXCOORD0`、`SV_IsFrontFace`、`SV_PrimitiveID`、`SV_SampleIndex` | 四项系统值记作系统值、位置号 0；`TEXCOORD0` 位置号 1；`linked_inputs` 1 |
| 17. 位置号等于元数据的起始行与起始列 | `gfx_vs_interp_two` 的输出、`gfx_ps_read_one` 的输入与输出、`gfx_ps_read_three` 的输入、`gfx_vs_interp_modes` 的输出、`gfx_ps_interp_modes` 的输入 | 译出的 SPIR-V 里该存储类全部带 `Location` 的变量恰好是期望的（位置号，分量号）集合：(1,0)(1,2)；(1,0)(1,2)；(0,0)；(1,0)(1,2)(2,0)；(1,0)～(5,0) 五项。期望值取自 dxc 的签名表，与删去阶段回调之前回调写回的值相同 |
| 18. 读 `SV_ClipDistance0` 的像素着色器 | `gfx_vs_clip` 与 `gfx_ps_clip`；像素输入 `SV_Position` 与 `SV_ClipDistance`（寄存器 1 的 x） | 系统值检查放行；链接把它记作系统值；SPIR-V 有 `BuiltIn ClipDistance` |
| 19. 顶点→几何→像素三段 | `gfx_vs_interp_two`、`gfx_gs_passthrough`、`gfx_ps_read_one`；另把几何段换成 `gfx_gs_point_quad`，使几何输出少一项像素读的输入 | 几何键阶段 2、输入与输出各 3 项；`linked_geometry_inputs` 2、`unwritten_geometry_inputs` 0；几何段译出的 SPIR-V 执行模式为 `Geometry`、输出顶点 3 个；少一项时 `unwritten_inputs` 为 1 并写一行 `has no geometry output`；空几何段与两段函数的键逐项相同；计算程序当几何段时拒绝，原因含 `kind=5 is not geometry (2)` |

## 验证记录

| 项 | 结果 |
|---|---|
| 子项目 | `tools/d3d12-subprojects.ps1 -Check` 末行 `subprojects ok` |
| x64 构建与全部单测 | 退出码 0；`d3d12` 套件 61 条（原 60 条加本用例），全部 211 条中 210 通过、1 跳过、0 失败；改动的编译单元在构建日志里 0 行 `warning:` |
| ARM64 驱动 | 退出码 0；`rk3588gpu_umd12.dll` 19712512 字节，仍只导出 `OpenAdapter12`；改动的编译单元在构建日志里 0 行 `warning:` |
| 探针 | `d3d12probe -device -warp`、`-pso -warp`、`-compute -warp` 改前改后各一次，末行分别是 `RESULT pass=1 fail=0`、`RESULT pass=8 fail=0`、`RESULT pass=8 fail=0`；去掉进程号、句柄与时间戳后三份日志与改前逐行相同 |

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。`/WX` 另编受环境限制未做：另编命令无法获得 `INCLUDE`（vcvarsall 的环境由 `mesa\build.ps1` 在自己的进程里建立，另编命令无法获得；自行拼一份 `INCLUDE` 会让 clang-cl 丢掉它自动探测的 SDK 与 CRT 路径，报 `windows.h` 找不到）。上表两行的 0 警告因此由 x64 与 ARM64 各一次完整构建的日志佐证。
