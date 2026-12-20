# 管线库的测试

上级：[管线库](README.md)。本文件写管线库的单元测试、探针 `-cache` 与开发板判据。入口与格式见 [reference.md](reference.md)。

## 单元测试

| 目标 | meson 测试名 | 末行原文 | 核对的内容 |
|---|---|---|---|
| `d3d12_pipeline_library_test.exe` | `D12-CACH-PLIB` | `d3d12_pipeline_library_test: PASS (0 checks failed)` | 六个入口、条目与序列化、建库时的校验与丢弃、按段存取的多段条目（阶段表与链接块）、第 5 版三类（视图实例化按份、补空片元段的合成键、网格与放大段）的存入、读校验与按段换用 |
| `d3d12_cache_rules_test.exe` | `D12-CACH-SHC+D12-CACH-PLIB (rules)` | `d3d12_cache_rules_test: PASS (0 checks failed)` | 库头的写与校验、各字段改一处的原因码 |
| `d3d12_ddi_tables_test.exe` | `D12-LOAD-DDI (fill)` | `d3d12_ddi_tables_test: PASS (0 checks failed)` | 表内下标 85～90 指向本模块的六个实现，84 与 91 不变 |
| `d3d12_pipeline_test.exe` | `D12-DXIL-CPSO` | `d3d12_pipeline_test: PASS (0 checks failed)` | 不带 `LibraryReference` 的计算管线，行为与接入之前相同 |
| `d3d12_pipeline_gfx_test.exe` | `D12-PSO-GPSO` | `d3d12_pipeline_gfx_test: PASS (0 checks failed)` | 不带 `LibraryReference` 的图形管线，行为与接入之前相同 |

- 末行是 `d3d12_<目标名>: PASS (0 checks failed)`；退出码非 0 即失败。目标的登记在 `meson.build`。

## 用例与输入

`d3d12_pipeline_library_test`：

| 输入 | 期望 |
|---|---|
| 建空库；把一个计算管线存为下标 0、一个图形管线存为下标 1 | 空库没有条目；两次加入都成功；库有两个条目；第一次加入写一行条目行，第二次只写详细行 |
| 同一个下标再存一次 | 返回 `E_INVALIDARG`，写一行原因，两个条目不变 |
| 同一个库序列化两次 | 大小相同、字节相同 |
| 用这份数据建新库 | 新库两个条目；两库的下标、阶段数、各阶段的阶段号、键与序列化字节逐项相同；各阶段的字节与直接序列化对应着色器得到的字节相同 |
| 取一个库里没有的下标 | 找不到 |
| 库头的魔数、格式版本（改成上一个版本 3）、编译器标识、GPU 号各改一处 | 建库失败；前三处返回 `0x887e0002`，GPU 号返回 `0x887e0001`；各写一行原因，行里有数据里读到的取值与期望值（版本一例带数据里的 3 与期望的 4） |
| 第二个条目截断 | 建库成功，只有第一个条目，写一行原因；第一条内容不变 |
| 图形条目第二段的保留字改成非 0 | 建库成功，只剩计算条目，写一行原因；留下的条目与原库的第一条逐项相同 |
| 建计算管线带 `LibraryReference`（下标 0，键相同） | 编译入口不进；写一行库命中行；摘要、键与直接建的相同；两份着色器序列化字节相同，都经后端表绑定并派发 1x1x1 |
| 建计算管线带一个没有的下标 | 写一行原因（下标、哪一段、键的前 8 字节）；按普通建管线编译一次，管线建成，不报错给运行时 |
| 建图形管线带 `LibraryReference`（下标 1，两段键相同） | 图形编译入口不进；写两段的命中行；两段字节与直接建的相同 |
| 库里存一条实心填充的图形管线，载入时只把光栅化状态换成线框 | 两段键都因填充模式不同而不符；写一行键不符的原因，不换用条目里的二进制，两段重编一次；条目里仍是实心那一条的键 |
| 带几何段（原样转发 `SV_Position`）的管线状态存为下标 0 | 存入返回 `S_OK`，条目 3 段（顶点、几何、像素）、段组成 `0x1`；序列化数据里的链接块与按规则算出的 `gs_tri` 期望值逐字节相同（112 字节固定部分）；写一行 `… is stored by stage with stage composition 0x1: 3 stages (vertex+geometry+pixel), a 112-byte link block, 0 stream output item(s), 1 variant(s)`；序列化后建新库、再序列化，两份数据逐字节相同 |
| 带流输出（顶点段的 `SV_Position` 写进缓冲 0、步长 16，对象放在几何句柄里）的管线状态 | 条目 2 段（顶点、像素）、段组成 `0x4`；链接块与 `so_vs_position` 相同（124 字节、一项，表项从 112 起）；存入行带 `a 124-byte link block, 1 stream output item(s)` |
| 带外壳与域段（语料 `GFX_VS_PATCH`、`GFX_HS_PATCH_CONSTS`、`GFX_DS_PATCH_CONSTS`、`GFX_PS_READ_ONE`，补片拓扑）的管线状态 | 条目 4 段（顶点、外壳、域、像素）、段组成 `0x2`；链接块与 `tess_patch_consts` 相同（112 字节固定部分，三角域、整数划分、顺时针、3 进 3 出） |
| 把上面三份库数据的链接块改一处：拓扑 `UNDEFINED`（顶点管线接受，条目保留）、拓扑不是补片而带细分、几何补丁控制点数与拓扑不符、域 `UNSPECIFIED`、划分 `4`、输出拓扑 `UNSPECIFIED` 或与三角域不相容、输入控制点数 `0`、输出控制点数 `33`、`RasterizedStream` 为 `4`、源阶段与段组成不符、表项数 `513`、步长 `2049`、裁剪与剔除个数取接近 `UINT32_MAX` 的值（32 位之和回绕到 1）、表项保留字节非 `0`、表项数为 `0`、长度字段与表项数不符或差一个字节、条目内容少到放不下链接块 | 每例建库返回 `S_OK`，这一条被丢弃、写一行原因，原因里有对应的字段名（`topology type`、`geometry patch control points`、`tess domain`、`tess partitioning`、`tess output topology`、`hull input control points`、`tess output control points`、`rasterized stream`、`stream output source stage`、`stream output item count`、`stream output stride`、`clip and cull count`、`stream output item`、`link block length`）与取值的十六进制或十进制；裁剪与剔除个数那一例的取值是两个个数（`4294967295` 与 `2`）。改字节的用例都按新内容重算第 5 版的条目校验和 |
| 带视图实例化（`ViewInstanceCount` = 2，视图 0、1 到渲染目标数组的层 0、1，视口号都是 0，`Flags` = `NONE`）的管线状态，载入去掉视图实例化 | 存入返回 `S_OK`，条目 2 段、段组成 `0x8`、变体数 1，链接块与 `vinst_two` 相同（112 字节）；序列化后重建的库仍有这一条；按存入时的描述载入命中、编译次数为 0（命中行带 ` with 1 variant(s)`）；按没有视图实例化的描述载入编译一次（编译次数加 1）、返回 `S_OK`、写 `stage composition differs` 一行、没有库命中 |
| 新库：下标 0 存 `ViewInstanceCount` = 2、`NONE`；下标 1 存 `ViewInstanceCount` = 2、`ENABLE_VIEW_INSTANCE_MASKING`。再以 `ViewInstanceCount` = 4（视图 0～3 到层 0～3）、其余相同的描述带下标 0 载入（模拟运行时已认定描述相符而驱动内部的视图数不同）；以带掩码标志的原描述带下标 1 载入 | 两次存入都返回 `S_OK`，条目 2 段、段组成 `0x8`，变体数分别是 1 与 3；带掩码标志的一条编三份。四视图的载入查库、视图段的视图数不符（`view count differs (entry 2, request 4)`）、编译一次、返回 `S_OK`，`view instancing present (4 views` 原因行写一次，没有库命中，建成的管线状态是四个视图、层掩码 `0xf`；带掩码标志的载入按份命中、编译次数为 0、命中行带 ` with 3 variant(s)` |
| 库数据里计算条目（1 段）的段组成改为 `0x24`（网格与几何同在） | 建库成功，这一条丢弃，写一行原因（`stage composition 0x24 (stage composition combination)`）；图形条目保留（2 段、段组成 0） |
| 库数据里计算条目的段组成改为未定义的 `0x40` | 同上，原因 `carries stage composition 0x40` |
| 打开深度范围测试、DSV 为 `D32_FLOAT`、没有像素着色器的管线状态（后端补了空片元段）存为下标 1 | 返回 `S_OK`；条目 2 段（顶点、像素）、段组成 `0x10`、变体数 1，像素键的码流字节数为 0；写一行 `… is stored by stage with stage composition 0x10: 2 stages (vertex+pixel), a 112-byte link block, 0 stream output item(s), 1 variant(s)` |
| 第 5 版的条目（三类各一例：`vinst_mask` 三份、`dbt_occlusion`、`ms_tri`、`as_basic`+`ms_payload`） | 条目的阶段数、段组成、变体数与阶段表与按规则算出的期望值相同；第 0 份各段与第 1 份起各段的字节与直接建的第 v 份同一段相同；序列化后建新库逐字节相同；条目长度等于 24 + 链接块 + 各段记录 |
| 第 5 版读校验十二例以上：载荷末字节取反、顶点系出现阶段 13、放大段不在首段、`0x10` 而像素键码流非 0、段组成 0 而像素键码流 0、第 1 份记录的变体号错、不带 `0x8` 而变体数 2、段组成 `0x24`、视图段四例（视图数、层号、视图号表、写视口号）、网格拓扑 3、顶点管线拓扑 0 | 载荷末字节取反按 `entry checksum` 丢弃（不重算校验和）；其余各例丢弃并写对应字段名（`stage table`、`synthetic pixel key`、`variant table`、`variant count`、`stage composition combination`、`view count`、`view layer`、`view index table`、`viewport output`、`topology type`）；顶点拓扑 0 的条目保留 |
| 旧库：库头版本改回 4 | 建库失败，返回 `0x887e0002`，原因行带数据里的 `4` 与期望的 `5` |

- `D3D12DDI_VIEW_INSTANCING_FLAGS` 只有 `NONE`（0）与 `ENABLE_VIEW_INSTANCE_MASKING`（1）两个取值 [SDK: ext-src/wdk-arm64-10.0.28000.1839/extracted/c/Include/10.0.28000.0/um/d3d12umddi.h:6283-6287]，两个取值各存入、载入一遍。视图实例化的管线状态尚无开发板实测的描述。
- 视图实例化、深度范围测试补空片元段与网格三类也按段存：视图实例化按实际编出的份数（最多 15）存全部变体，补出的空片元段用码流字节数为 0 的合成键，网格按网格系阶段表（[放大 14]、网格 13、[像素 0]）。
- 改动前的对照：改动前这三类条目存 0 段；用旧的序列化数据建库时按库头版本 4 整份拒绝（原因行带 4 与 5）。
- 网格管线状态（`MS_TRI` 加 `PS_MESH_COLOR`）的存入与读校验在 `d3d12_pipeline_library_test`（真后端）：条目 2 段（网格、像素）、段组成 `0x20`、链接块 112 字节；`as_basic`+`ms_payload` 是三段（放大、网格、像素）。`d3d12_pipeline_gfx_test` 用假后端，各段的着色器对象不是 PanVK 对象，不能交进序列化，因此该文件不再存网格条目。
- 真实输入：管线状态用真的 PanVK 逻辑设备编出（假 kmod 设备上的内部实例、物理设备与逻辑设备），一个带根常量与根 UAV 的计算管线、一个顶点加像素的图形管线；键取自管线状态创建时存下的副本，序列化字节取自 PanVK 一侧的入口。用例不伪造键，也不伪造字节。
- 链接块的读校验由纯函数单测 `d3d12_cache_link_test`（`D12-CACH-CPSO (link)`）覆盖：裁剪与剔除个数先按两项各自的上限判，再判和，两个个数取接近 `UINT32_MAX` 的值、32 位之和回绕到 1 与 0 的各一例按 `clip and cull count` 拒绝，各 4（和等于上限 8）接受、单项 9 拒绝。开发板实测的两个个数都是 0（顶点段写 `SV_Position`、步长 16 的流输出管线状态）。
- 语料里没有开发板实测哈希的着色器（`cs_root_constants`、`GFX_VS_POSITION` 等）用全 0 的 `ShaderCodeHash`，只求与运行时的调用形状相同。

`d3d12_ddi_tables_test` 的装表核对：下标 85～90 逐个等于 `d3d12_pipeline_library_*` 的六个函数，相邻的第 91 项仍是桩，与只填桩的表逐项相同。

## 探针

`d3d12probe -cache`（`11_0`，离屏，不建窗口）：

1. 建一台设备与一个 `ID3D12PipelineLibrary`，把一个计算管线与一个图形管线存进库，序列化到 `%TEMP%` 下的文件。
2. 释放设备；建第二台设备，用该文件的内容建库，再 `LoadComputePipeline` 与 `LoadGraphicsPipeline` 取回两份管线状态。
3. 两份取回的管线状态各派发或离屏绘制一次，读回与直接建的逐字节相同；打印载入与直接建各自的耗时。
4. 每项一行 `D12P-CACHE <项> PASS|FAIL`，末行 `RESULT pass=<n> fail=0 exit=0 skip=<n>`。

`-cache -second` 只做载入一半：文件由前一次运行留下，不再建两份管线状态、也不序列化，只从文件建库并取回，供跨进程核对。WARP 有自己的库格式，电脑上只核对探针流程与读回。

## 开发板判据

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

不设环境变量（D3D12 缺省打开、功能级缺省 `11_0`），离屏运行。

切片 `D12-CACH-PLIB:cache` 只运行一次 `-cache`，预算 30 秒（实测 33.4 秒，其中探针 8 秒、取回用户态驱动日志 6 秒、取回内核日志 8 秒；切片不再取用户态驱动日志）。它判下表第一行里探针输出的部分：末行 `fail=0 exit=0`、没有 `FAIL` 行、每个本驱动的硬件适配器一行 `TEST cache_lib_stage_mismatch PASS` 与一行段组成不符的读数，以及内核日志干净。下表中读驱动日志的各项不在切片里判：要读时在开发板上打开详细日志另跑一次。

| 项目 | 判据 |
|---|---|
| `d3d12probe -cache` | 各项 `PASS`，末行 `RESULT pass=<n> fail=0 exit=0 skip=<n>`；驱动日志有管线库载入条目数的行（`pfnCreatePipelineLibrary: library … built from … initial bytes: … of … declared entr(ies) loaded`，详细开关打开时写出）；载入那一半的编译次数为 0 |
| `d3d12probe -cache -second` | 只做载入一半，同样各项 `PASS`，末行 `fail=0` |
| 驱动一侧 | `pfnAddPipelineStateToLibrary` 的条目行带下标与两段的序列化字节数；`pfnSerializeLibrary` 写出的大小与 `pfnCalcSerializedLibrarySize` 相同；每次 `pfnDestroyDevice` 后没有 `unreleased after teardown` 的非零计数 |
| 回归 | `-pso` 与 `-gsh` 的末行与上一个总包相同；`d3d12_pipeline_test`、`d3d12_pipeline_gfx_test` 的末行原文不变 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.228 | 开发板（arm64，两个 GPU 适配器，离屏，`11_0`，2026-11-18）：`-cache` 两个适配器共 22 项 `PASS`，`-cache -second` 共 10 项 `PASS`，末行都是 `fail=0 exit=0`。载入那一半取回的两份管线状态都带取自管线库的后缀，没有编译（同一窗口里另外 6 个不带后缀的建成行属于第二个适配器建设备时的内部管线）。序列化 16878 字节，`-second` 载入 15788 字节；耗时（微秒）：直接建计算 12068、直接建图形 29545、建库 214、载入计算 14210、载入图形 42757。`-pso`、`-gsh` 末行与上一包相同；`unreleased after teardown` 计数全为 0 |
