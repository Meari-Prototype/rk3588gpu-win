# 翻译框架的测试

本文件写翻译框架的单元测试、开发板测试与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
meson test -C mesa\build\d3d10-x64 d3d10umd_shader_sm5
```

| 用例 | 覆盖什么 | 判据 |
|---|---|---|
| `run_program_type_tests` | 只有版本与总长两个 DWORD 的 `hs_5_0`、`hs_4_0`、`ds_5_0`、`ds_4_0`、`cs_4_0`、`cs_4_1`、cs 4.2 | 空的 `hs_5_0`、`ds_5_0` 因缺必需声明回错（原因含 `hull shader`、`domain shader`）；`hs_4_0`、`ds_4_0` 回错含 `5.0 only`；`cs_4_0`、`cs_4_1` 翻译通过；cs 4.2 回错含 `4.0, 4.1 and 5.0 only` |
| `run_parse_error_reason_tests` | 解析失败的原因经 `Shader_tgsi_translate` 转出 | 翻译原因与解析原因同一段文字；函数返回后仍可读 |
| `run_opcode_table_tests` | 分派入口对未分派与坏操作码的处理 | 原因只留第一条，后续失败不覆盖 |
| `run_corpus_tests` | 77 条语料各起一个子进程运行整链 | 与期望表逐条比对；汇总行 `76 passed, 1 planned reject, 0 planned abort, 0 unexpected` |

- 整链通过还要求 `Shader_tgsi_translate` 返回非空 TGSI、`tgsi_to_nir` 返回非空 NIR，且 panfrost 出的二进制非空。
- 子进程以退出码 3 结束表示断言中止；父进程把断言行归类，按计划中止与新的中止分开统计。
- 4.x 的放行路径由 SM4 用例覆盖，见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## 开发板测试

功能等级缺省报 11_1（`RK_UMD_FL11=0` 退到 10_1），报 11_x 的进程会送 SM5 字节码，框架的 SM5 分派在那些进程里执行。上板另核 4.x 路径不变，做法见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1942 | 回归 0 失败；`d3d11probe` 缺省套与 `-fl101`、`-gs`、`-so` 全过；开机后 17 份用户态驱动日志里着色器翻译失败行 0 条 |
