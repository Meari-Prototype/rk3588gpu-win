# 解析与操作码表的测试

本文件写解析层的单元测试、开发板测试与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
meson test -C mesa\build\d3d10-x64 d3d10umd_shader_sm5
```

| 用例 | 覆盖什么 | 判据 |
|---|---|---|
| `run_operand_type_tests` | 每个操作数类型值，含未定义与保留值 | 类型、分量个数与 0 分量允许表逐个相等；坏类型有原因 |
| `run_component_selection_tests` | `xyzw` / `rgba` 两种分量写法与 0 分量 | 解析出的分量与选择方式相等 |
| `run_operand_index_tests` | 立即数、相对与间接三种下标表示 | 下标值与表示方式逐个相等 |
| `run_resource_tests` | 资源维度与四个分量的返回类型，逐个值含未定义值 | 合法值解析相等；未定义值与坏组合回错 |
| `run_uav_flag_tests` | UAV 的 `glc`、计数标志与保留位 | 标志解析相等；保留位回错 |
| `run_declaration_tests` | 线程组、组内共享内存、全局标志、同步范围等声明字段 | 字段值与共享内存字节数逐个相等 |
| `run_corpus_field_tests` | 36 条语料的字段与手写 token 流 | 同一套解析字段的结果逐项相等 |
| `run_extended_token_tests` | 扩展操作码记号链与资源返回类型 | 记号个数、立即数偏移、维度、返回类型与步长逐个相等 |
| `run_opcode_table_tests` | 表内每个操作码值、第二部分与调试指令、保留项、表外值 | 认识 / 按类别回错正确；只留第一条原因 |
| `run_parse_only_tests` | 77 条语料逐条只解析 | 游标停在 `header.size`；76 条 `parser->error` 为空，1 条按计划记 `unsupported opcode` |
| `run_parse_error_reason_tests` | 表外操作码与 `abort` 的失败原因 | 原因含操作码名与编号、阶段名；并进翻译原因后仍可读 |

- 每个类型与枚举值都按 WDK 头取原值输入，不只输设想值。
- 解析层遇到坏长度、截断操作数或保留位只回错，不断言、不中止进程。

## 开发板测试

功能等级缺省报 11_1（`RK_UMD_FL11=0` 退到 10_1），报 11_x 的进程会送 SM5 字节码，解析层的 SM5 路径在那些进程里执行。上板另核 4.x 路径不变，做法见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1942 | 回归 0 失败；`d3d11probe` 缺省套与 `-fl101`、`-gs`、`-so` 全过；开机后 17 份用户态驱动日志里着色器翻译失败行 0 条 |
