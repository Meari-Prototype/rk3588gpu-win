# 几何着色器 5.0 指令的测试

本文件写实例数与实例编号、流声明与发射切断的单元测试、语料结果与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
mesa\build\d11-sm5.t1-t11-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_sm5.exe
```

本模块的整链比外壳多一步：`tgsi_to_nir` 之后还要过 `compile_gs_panfrost`，它走驱动同一条路（`panfrost_gs_prepare_nir` → `panfrost_gs_lower_nir` → `poly_nir_lower_gs` → panfrost v10 编译）。不走基座的 `run_chain`：基座的扫流只把 4 以上的流号记成 `bad_stream`，而这里的判据要按流号分桶核 `emit_vertex`、`end_primitive` 的 `stream_id` 与 `active_stream_mask`，还要核 `invocations`。用例自建 `run_gs5_chain`，按流号分桶计数。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `run_gs5_corpus_tests` 的三条语料 | `gs5_instance`、`gs5_streams`、`gs5_tristream_restart` 是 fxc 编出的真实字节码 | `gs5_instance`：TGSI 的 `GS_INVOCATIONS` 与 NIR 的 `invocations` 都是 4，有一条 `load_invocation_id`，一条 `EMIT` 在流 0，`active_stream_mask = 0x1`，poly 的 `max_indices ≥ 4`（4 个实例展开成 4 个顶点），panfrost 编过；`gs5_streams`：两条 `EMIT`，流 0 与流 1 各一条，`active_stream_mask = 0x3`，poly 的 `multistream` 为真，panfrost 编过；`gs5_tristream_restart`：流 0 两条 `EMIT`、一条 `ENDPRIM`，poly 走动态索引形状，panfrost 编过 |
| `run_gs5_reject_tests` | 实例数 0、1～32、33；流号 0～3 与 4；流号操作数是临时寄存器；读 `vGSInstanceID` 但没声明；`vPrim` 与 `vGSInstanceID` 带 1 维下标；`emitthancut_stream m2` | 0 与 33 回错含 `must be 1..32` 与取值；1～32 每个值落成 `TGSI_PROPERTY_GS_INVOCATIONS`；实例数 1 的用例另核声明并读 `vGSInstanceID` 落成 `load_invocation_id` 且 panfrost 编过；流号 0～3 各核 `emit_vertex`、`end_primitive` 的 `stream_id` 与 `active_stream_mask = 1 << 流号`；流号 4 回错含 `stream 4` 与 `does not exist`；操作数类型不对回错含 `want a stream number` 与取到的类型；没声明就读回错含 `without dcl_input vGSInstanceID`；带下标回错含 `takes no index`；`emitthancut_stream m2` 出 TGSI 一条 `EMIT` 一条 `ENDPRIM`，NIR 流 2 上各一条，`active_stream_mask = 0x4`，panfrost 编过 |
| `run_gs5_frontend_tests` | 翻译元数据的实例数（`Shader_tgsi_translate_info`）：三条语料的字节码，另加"实例数 1 + 流 2"与截断的总长 | 语料的实例数是 4、0、0；实例数 1 + 流 2 翻译成功、实例数是 1；总长比指令多的字节码翻译失败、实例数是 0 |
| `run_gs5_layout_tests` | 只有流 0 的索引布局与单流布局逐值相同：隐式流 0（`EMIT`/`CUT`）与显式 `dcl_stream m0` + `emit_stream m0`/`cut_stream m0` 翻出的程序逐字段相同；两条流的程序带 poly 的多流标志并过 panfrost 编译 | 两个变体的 shape/mode/`max_indices`/`count_words`/`prefix_sum`/`multistream` 逐项相同且 `multistream` 为假；两流用例 `active_stream_mask = 0x3`、`multistream` 为真、panfrost 编过 |
| `run_gs_multistream_xfb_tests` | 带流号的流输出声明 → xfb_info：全是流 0 的声明 `buffer_to_stream` 全 0、`streams_written` 只有流 0；多流声明流 0/1 各写缓冲 0/1（同一个输出两条流各写一份放行）；同一流内重复分量与同一缓冲收两条流都拒 | 流 0：转换成功且归属不变；多流：`output_count = 2`、`buffers_written` 与 `streams_written` 都是 0x3、`buffer_to_stream` 是 0/1、步长都是 16 B；重复分量与两流同缓冲都回 false 且不留 `xfb_info` |

- 手写 token 流只用于语料编不出的非法形状（实例数 0/33、流号 4、错的操作数类型、没声明就读、带下标的实例编号与 `vPrim`）与 `emitthancut_stream`（fxc 的 `RestartStrip` 编成 `cut_stream`，不编 `emitthancut_stream`）。实例数 1～32 与流号 0～3 的合法值也用同一条手写流循环核。
- 手写用例要写输出（`mov o0.xyzw, l(0,0,0,1)`）：不写输出时 poly 给光栅化那一侧没有可搬的输出，panfrost 编出空程序，报的是用例自身的问题。
- 实例编号的语料 `gs5_instance` 里 4 个实例的展开由 poly 静态计算：`max_indices = 4`；实例数 1 的手写用例 `gs5_instance_1` 走静态逐实例形状（`static-per-instance`）。
- "非 0 流在建着色器时拒"已删除：流号 4 的回错在翻译层（判据不变），前端不再有流号的拒绝；声明的流号与 `RasterizedStream` 的逐值判定在 `GsStreamPolicy_test.cpp`（`d3d10umd_gs_stream`，见[几何着色器实例化与多流](../../pipeline/gs-instancing-streams/README.md)）。

## 语料结果

第二批语料里 3 条 `gs5_*`（`[instance(4)]` 与 `SV_GSInstanceID`；两个 `PointStream` 写流 0 与流 1；`TriangleStream` 的 `RestartStrip`）。三条都整链通过：

| 语料 | 结果 | 覆盖什么 |
|---|---|---|
| `gs5_instance` | 整链通过 | `[instance(4)]` 与 `SV_GSInstanceID`、`dcl_gsinstances`；TGSI 属性 4、NIR 的 `invocations` 4、4 个实例展开成 4 个顶点 |
| `gs5_streams` | 整链通过 | 两个点流：`dcl_stream` 与两条 `emit_stream`；`active_stream_mask = 0x3`、poly 报多流 |
| `gs5_tristream_restart` | 整链通过 | 三角形流的 `RestartStrip`：`emit_stream m0` 与 `cut_stream m0`；动态索引形状 |

- 语料汇总行是 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected`（77 条）：唯一按计划回错的是 `reject_double`，六条 `iface_*` 整链通过（见[测试基座与语料](../test-corpus/testing.md)）。

## 开发板测试

功能等级缺省报 11_1（`RK_UMD_FL11=0` 退到 10_1），报 11_x 的进程会送 SM5 字节码，本模块的路径在那些进程里执行。上板另核 4.x 路径不变：59 个开发板取的 dwm 着色器重放，`bin_hash` 与基线逐条相同。前端的临时拒绝也只在收到 SM5 几何着色器时触发，4.x 的几何着色器判定得到"实例数 0、流 0"，不受影响。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 41 通过 + 20 到 NIR + 3 按计划回错 + 1 按计划中止；59 个 dwm 着色器 `bin_hash` 与基线相同 |
