# 可变输出数量的流输出与邻接条带重启的测试

本文件写探针覆盖的内容与开发板验证记录。排障见 [troubleshooting.md](troubleshooting.md)。

## 单元测试

离线编译测试 `d3d10umd_shader_test`（`src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c`）默认把几何着色器送进 poly 拆分并编译各段，覆盖 count 着色器与 rast。14 个真实几何着色器与 11 个探针几何着色器全部编译通过，输出行是 `replay gs14: ok=14 bad=0 total=14` 与 `replay gsprobe: ok=11 bad=0 total=11`。顶点着色器的软件变体由 `--vs-sw` 覆盖，见[带索引、实例化与 DrawAuto](../indexed-instanced/testing.md)（`D3D-GSSO-INST`）。

## 开发板测试

`mesa/tests/d3d11probe/d3d11probe.c` 的 `-gs` 组，每项画在 64×64 渲染目标上，按矩形区域逐像素核对。

| 项 | 判据 |
|---|---|
| `gs_so_dynamic` | 4 个输入三角形各发 0 至 3 个输出图元，数量取首顶点 alpha 乘 4；18 个顶点逐个 float 核对；第 18 个之后仍是哨兵值；`SO_STATISTICS` 的 written 等于 needed 等于 6；光栅化按 4 列 × 3 格核对 |
| `gs_adj_strip_restart` | 带索引的三角形带邻接，16 位索引中间一个 `0xFFFF`；两段四边形各自填满、切断处空隙为空、放邻接顶点的顶部带为空 |

- 探针只覆盖带几何着色器的那条路。不带几何着色器的邻接条带重启没有探针项，只有代码审查。
- 写满即停没有用例：`gs_so_dynamic` 的缓冲放得下全部输出。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.954 | `gs_adj_strip_restart` 通过；`gs_so_dynamic` 失败，原因与修法见[几何着色器加流输出](../gs-with-so/troubleshooting.md)的"现象与处理"一节 |
| 2026-10-22 | 0.0.1022.1122 | 用户态驱动 mesa `229a12b`；`-gs` 21 项全部通过，连续运行 5 次；两项都通过 |
