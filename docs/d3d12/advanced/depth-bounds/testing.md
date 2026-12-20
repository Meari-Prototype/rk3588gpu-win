# 深度范围测试的测试

本文件写深度范围测试在电脑上的单测与开发板上的检查。行为见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0、0 警告；`d3d12` 套件全部通过；下表列出的程序各自末行 `PASS (0 checks failed)` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；Vulkan 主档的导出表与 `vulkan_panfrost.dll` 的大小差写进回复 |
| 探针 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` | `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` |

## 单测的用例

| 程序 | 覆盖的内容 |
|---|---|
| `d3d12_caps_test` | 1006 的 `DepthBoundsTestSupported`：`DataSize` 为 32、100、124 时写 1；更早的版本不写这一字段、结构之外的字节不动；回答行与说明行各只写一次 |
| `d3d12_depth_stencil_vk_test` | `DepthBoundsTestEnable` 取 0 与非 0：非 0 收下且 `depth_bounds_test_enable` 为真；Vulkan 的 `depthBoundsTestEnable` 保持假；两个界限的缺省是 0 与 1；不拒绝 |
| `d3d12_cmd_draw_test` | `pfnOMSetDepthBounds` 存两个浮点并置脏位；绘制前打开测试且脏时经后端项交两个值；没有 DSV 时交 −FLT_MAX 与 +FLT_MAX 且列表原值不变；DSV 绑定有无变化时重发；后端项缺失与失败进入出错态；复位置回 0 与 1 |
| `d3d12_cmd_bundle_test` | `pfnOMSetDepthBounds` 在 Bundle 上录成命令包；重放调直接列表的入口；执行完之后界限留在直接列表上；Bundle 开始不复位 |
| `d3d12_pipeline_gfx_test` | 变体键的 `depth_bounds` 一位：为假时不加序言、编译结果与没有这一项时逐条相同；为真时编译带序言的像素段；没有像素着色器时补空片元着色器 |
| `d3d12_gfx_shader_compile_test`、`d3d12_shader_compile_test` | 序言在 NIR 里的形状：深度输入附件读、`demote`、多重采样的覆盖掩码合成；提前测试被去掉时摘要里的标记 |
| `d3d12_gfx_shader_compile_test` | 输入附件的静态目标（`panvk_input_attachment_static_target`）：D3D12 编译入口给的映射把下标 0 定到深度模板附件；深度与模板为"不用"时下标 0 不映射；颜色按映射定号、超出颜色个数与"不用"的颜色槽不映射；深度带下标 2 时下标 3 定到深度模板附件 |
| `d3d12_gfx_shader_compile_test` | 深度范围变体的描述符引用：开发板实测的管线状态（深度模板视图 `D32_FLOAT`、单采样、深度写关、一个 `R8G8B8A8_UNORM` 渲染目标、常量颜色像素）、多重采样 4、没有像素着色器三组整条编译；编出的片元变体 `used_set_mask` 为 0，与同一输入不开深度范围时相同；`input_attachment_read` 第 0 位为 1；不开深度范围的对照变体 `used_set_mask` 与 `input_attachment_read` 都为 0 |

## 真实输入

- 能力回答取开发板实测：1006 的 `DataSize=124`（`_0089`）。另按头文件取 32（`_0025`）与 100 各输入一次。
- 探针与单测的纹理取 64×16 的 `R8G8B8A8_UNORM` 与 `D32_FLOAT`；多重采样一项的颜色是 4 采样。
- 描述符引用一项的管线状态取开发板实测：`depth test=1 write=0 compare=7 bounds=1`，深度模板视图 `Z32_FLOAT`、64×16、单采样，RTV 格式 28，绘制前不设描述符表。深度测试与比较函数不进编译入口的状态，单测只取深度范围、深度写与深度格式三项。
- 界限取探针的七组：0.25/0.75、0/1、0.75/0.25（倒置）、0/0、0/0.5、`16.5/64`/`47.5/64`，以及 0.4/0.6。
- 枚举按未定、未指定取值输入：`DepthBoundsTestEnable` 取 0、1 与 `0xFFFFFFFF`；界限取 `-FLT_MAX`、`+FLT_MAX`、NaN 与正负无穷。

## 开发板上的检查

探针的 `-dbt` 组在开发板上运行十二项子测试，全部在 64×16 的离屏纹理上绘制并读回，不上屏。判据与期望值：

| 子测试 | 界限 | 期望 |
|---|---|---|
| `dbt_mid` | 0.25、0.75 | 第 16～47 列通过，共 32 列 |
| `dbt_full` | 0、1 | 64 列通过 |
| `dbt_inverted` | 0.75、0.25 | 0 列通过 |
| `dbt_nan_as_zero` | NaN、NaN（运行时换成 0、0） | 0 列通过 |
| `dbt_left` | 0、0.5 | 第 0～31 列通过 |
| `dbt_exact_edge` | `16.5/64`、`47.5/64` | 第 16～47 列通过（端点含） |
| `dbt_msaa4` | `16.5/64`、`47.5/64`、4 采样 | 第 16 与第 47 列 4 个样本里过 2 个（绿色分量 127 或 128）；第 17～46 列全过 |
| `dbt_occlusion` | 0.25、0.75 | 查询样本数 512；不通过的样本不计入 |
| `dbt_no_dsv` | 0.25、0.75，不绑 DSV | 64 列全过 |

另两项：`dbt_dynamic` 在同一张列表上先后设两组界限，分别按 0～31 与 16～47 判；`dbt_bundle` 按 Bundle 继承与"Bundle 里设的界限留在直接列表"判三张目标（16～47、0～31、0～31）。

末行 `RESULT pass=12 fail=0 exit=0`。`dbt_early` 只打印三项读数（通过的列数、深度读回的平均值、UAV 计数器的值），不计判定；它用于判读提前测试打开时序言读到的是写之前的深度。电脑上 WARP 的读数是 `columns=64 depth_average=0.25 counter=1024`，即全部通过，与"读到写之前的深度 0.5"一致。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 电脑上单测与 WARP `RESULT pass=12 fail=0 exit=0` 通过；`dbt_early` 读数 `columns=64 depth_average=0.25 counter=1024`；开发板尚未上板 |
| 2026-11-29 | 30.0.1129.20 | 开发板两个架构不通过：`RESULT pass=0 fail=24 exit=1`，每个子测试第一次带深度范围的绘制报 `panvk: command buffer ... rejected descriptor resource table entry (set=0, status=1, address=0x0, desc_count=0, descriptor_size=32)`，绘制被丢，列表关闭失败（`Close value=0x887a0005`）。原因：输入附件降低为序言的深度读保留了经描述符的一支，片元变体记成用到第 0 个集。处理见 [design.md](design.md) 的"序言读深度的路线"与 [troubleshooting.md](troubleshooting.md)；电脑上新加的描述符引用单测通过，开发板待下一个驱动包复测 |
| 2026-11-29 | 30.0.1129.255 | 通过（两个架构）：`RESULT pass=24 fail=0 exit=0`；`dbt_occlusion samples=512 expected=512 close_hr=0x00000000`，两个适配器都有；`rejected descriptor resource table entry` 与 `draw on command buffer … dropped` 0 行；`dbt_early` `columns=64 depth_average=0.249999992 counter=1024` |
