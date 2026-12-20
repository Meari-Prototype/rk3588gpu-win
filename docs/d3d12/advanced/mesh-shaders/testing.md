# 网格与放大着色器的测试

上级：[网格与放大着色器](README.md)。步骤与理由见 [design.md](design.md)。

## 电脑上的单测

网格与放大没有单独的测试可执行文件：用例在 `d3d12` 套件的既有单测里。只编列出的目标并直接运行 `exe`：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "<目标…>"
```

| 目标 | 用例 | 覆盖内容 | 末行 |
|---|---|---|---|
| `d3d12_caps_test` | `case_mesh_caps` | 五项能力位：`MeshShaderTier` 在四种依据下报 0 并各写一行原因，架构 10 与两个开关打开且着色器模型 6.5 时报 10；`DataSize` 装不下的版本不写该字段；全范围层号、每图元着色速率与含剔除图元的取值；`DerivativesInMeshAndAmplificationShaders` 的 6.6 门槛。真实输入用开发板实测的 GPU 号与 `DataSize` 124、64，层级另输 1、9 按不支持断言 | `d3d12_caps_test: PASS (0 checks failed)` |
| `d3d12_sm_rules_test` | 着色器模型的运行期核对 | 层级大于 0 而最高档低于 6.5、导数一项为真而低于 6.6 时，运行期的两条拒绝串各命中一次；6.5 与 6.6 起不再命中 | `d3d12_sm_rules_test: PASS (0 checks failed)` |
| `d3d12_panvk_device_test` | 内部设备启用特性与阶段位 | 四项网格特性随扩展与开关启用；设备扩展含 `VK_EXT_mesh_shader`；v10 的子组支持阶段为 `0xff`（含任务与网格两位）；`meshAndTaskShaderDerivatives` 随开关为真 | `RESULT PASS` |
| `d3d12_shader_test` | `case_mesh_shaders` | 三个入口建成对象：种类 13 与 14、网格范围的两组签名（顶点输出组与图元输出组）、放大段取标准两组；种类不符与寄存器越界拒绝；两组行数合计超过 32 拒绝；`pfnCalcPrivateMeshShaderSize` 的私有大小与条目相符；表里三个入口已换实现 | `d3d12_shader_test: PASS (0 checks failed)` |
| `d3d12_shader_dxil_test` | `case_gfx_mesh` | 网格与放大语料各译出一份 SPIR-V：执行模型为 `MeshEXT` 与 `TaskEXT`；阶段映射的两个方向各断言一次；图形入口收七种阶段；`SV_CullPrimitive` 与每图元输入 | `d3d12_shader_dxil_test: PASS (0 checks failed)` |
| `d3d12_ddi_tables_test` | `case_mesh_shader_members` | 设备核心表 118～120 与命令列表 67 指向实现，不是通用桩；三处声明与定义都带 `APIENTRY`，装表处不强制转换 | `d3d12_ddi_tables_test: PASS (0 checks failed)` |
| `d3d12_gfx_shader_compile_test` | `case_mesh_stages` | 内部编译收任务与网格两段：三组语料（有任务段、无任务段、带每图元输入）各编并链接，交回网格段与任务段的对象；`next_stage_mask` 指向实际下一段；掩码 `0xdf`；没有任务段时网格主段带 `NO_TASK_SHADER`；像素段的每图元输入被标上；只有任务段、网格段带流输出两种组合拒绝 | `RESULT PASS` |
| `d3d12_shader_link_test` | `case_mesh_stages` | 网格段到像素段的链接：顶点输出组与图元输出组的对位，`SV_PrimitiveID` 记进图元位图，图元组先查、顶点组后查；对不上的输入计数并写原因；种类不符与超 32 项拒绝 | `d3d12_shader_link_test: PASS (0 checks failed)` |
| `d3d12_pipeline_test` | `case_shader_handles` | 分路：只有网格段进图形路径（未建成的句柄按对象校验拒绝），只有放大段回 `E_INVALIDARG`，计算与网格同时给出交计算路径回 `E_NOTIMPL` | `d3d12_pipeline_test: PASS (0 checks failed)` |
| `d3d12_pipeline_gfx_test` | `case_mesh` | 网格管线状态：五类拒绝、根签名一致、不读输入布局与条带切断、视图实例化的两种拒绝、翻译与七段一次编译、建成行 `graphics mesh ms= as=`、缓存跳过原因只写一行、销毁成对交回、摘要的 `has_mesh` | `d3d12_pipeline_gfx_test: PASS (0 checks failed)` |
| `d3d12_compile_device_test` | 网格管线一条 | 编译设备收下网格管线，交出 0 个阶段的键、`stages_cacheable` 为假；分路与用户态驱动同一份判断 | `d3d12_compile_device_test: PASS (0 checks failed)` |
| `d3d12_pipeline_library_test` | 图形条目 | 网格管线按段存入与换用（`ms_tri`、`as_basic+ms_payload` 存入后同描述带库引用命中、编译 0 次）；管线库的包装按七段入参与出参转交 | `d3d12_pipeline_library_test: PASS (0 checks failed)` |
| `d3d12_cmd_draw_test` | `case_mesh_dispatch`、`case_mesh_dispatch_without_draw_state` | 组数的九组取值：1 录一次、0 不发、越界写原因；七段绑定（任务与片元可空）；根参数掩码网格 `0xdf`、顶点 `0x1f`；谓词区间包住一次网格绘制；全新列表只设根签名、根常量与网格管线后直接 `DispatchMesh` 也能录 | `d3d12_cmd_draw_test: PASS (0 checks failed)` |
| `d3d12_indirect_test` | `case_exec_mesh_signature`、`case_exec_mesh_state` | `DISPATCH_MESH` 的命令签名：种类为图形、动作参数 12 字节、与顶点与索引缓冲项互斥；不改状态的两支（有计数缓冲与没有）；改状态一支的补丁表、动作偏移与步长，后端换成 `cmd_draw_mesh_indirect_state` | `d3d12_indirect_test: PASS (0 checks failed)` |
| `d3d12_query_heap_test` | `case_new_heap_types`、`case_resolve_statistics` | 两类统计堆的池：`PIPELINE_STATISTICS1` 建两个池、统计池 13 位、`PIPELINE_STATISTICS` 仍是 11 位；网格图元池无法创建时退回 11 位并写原因；开始与结束对两个池各一次；解析的两次复制与 104 偏移；首次整池初始化名单带两个池 | `d3d12_query_heap_test: PASS (0 checks failed)` |
| `d3d12_query_rules_test` | 位与偏移 | 两个网格位的数值与 Vulkan 相等、13 位掩码为 `0x1fff`、三项偏移 88、96、104、两个结果结构 88 与 112 字节 | `d3d12_query_rules_test: PASS (0 checks failed)` |
| `d3d12_dxil_bindings_test`、`d3d12_root_signature_test` | 可见性 | 根签名可见性 6（放大）与 7（网格）被接受，映射到 `0x40` 与 `0x80`；表外取值拒绝 | `<目标>: PASS (0 checks failed)` |
| `d3d12_panvk_api_test_c`、`d3d12_panvk_api_test_cpp` | 符号 | 网格绘制与两段编译的内部入口、改状态入口的符号解析 | `RESULT PASS` |

输入取自真实程序：网格与放大的 DXIL 语料是 Windows SDK 的 dxc 1.8 编出的真实程序（网格三角、网格图元、放大、payload、像素读网格输出、像素读每图元输入），阶段映射的断言用同一批语料。能力位的单测除自行设想的组合外，输入开发板实测的 GPU 号 `0xa8670005` 与 `DataSize` 124、64；`D3D12DDI_MESH_SHADER_TIER` 另输入 1、9 按不支持断言。

整套单测的运行方式：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>
```

通过条件：`d3d12` 套件的条数不减，上述用例为 `OK`，末行 `PASS (0 checks failed)`。

## 探针 `d3d12probe -mesh`

`-mesh` 在每一个硬件适配器上建一次 11_0 设备，先打印 OPTIONS7、OPTIONS9、OPTIONS12 与 OPTIONS3 的读数，再运行 12 项子测试。全部离屏：64×64 的 `R8G8B8A8_UNORM` 目标，清屏色 (20,20,30,255)，逐像素比对（每通道容差 1），不建窗口、不在屏幕上画任何内容。

```
<工作树>\mesa\tests\out\x64\d3d12probe.exe -mesh
```

| 子测试 | 判什么 |
|---|---|
| `mesh_caps` | `OPTIONS7.MeshShaderTier`、`OPTIONS9.MeshShaderPipelineStatsSupported`、`OPTIONS12.MSPrimitivesPipelineStatisticIncludesCulledPrimitives` 三次查询成功；取值只记录 |
| `ms_tri` | 网格加像素，`DispatchMesh(1,1,1)`，4 顶点 2 三角画 `x[8,24) y[8,24)`，颜色 (40,200,70) |
| `ms_grid` | `DispatchMesh(4,2,3)`，组 `(x,y,z)` 画第 `x+4y+8z` 个 8×8 格，颜色随组号 |
| `ms_perprim` | 每图元颜色与 `SV_PrimitiveID`：两个图元各自的颜色，读错时画红色 |
| `ms_cull` | 4 个方块，第 2、4 个写 `SV_CullPrimitive = true`，这两块为清屏色 |
| `as_ms` | 放大加网格加像素，`DispatchMesh(2,2,1)`；放大组写 payload，派生 `DispatchMesh(2,1,1)`，格号 `2t + SV_GroupID.x` |
| `as_order` | 3 个放大组各派生一个网格组，都画同一块，颜色按组号；最后退出的组 2 的颜色 |
| `ei_mesh` | 只含 `DISPATCH_MESH` 的命令签名（步长 12）两遍：三条 `(1,1,1)` 画第 0 格；三条 `(4,2,3)` 配计数缓冲 2 画满 24 格 |
| `ei_mesh_root` | "根常量 + `DISPATCH_MESH`"的签名（步长 16），两条记录画格 0 与格 1 |
| `stats1` | `PIPELINE_STATISTICS1` 包住一次 `as_ms`，记录 `ASInvocations`、`MSInvocations`、`MSPrimitives` |
| `vi_mesh` | 视图实例化两个视图、两层渲染目标，网格段按 `SV_ViewID` 选颜色 |
| `pred_mesh` | `SetPredication` 与 `NOT_EQUAL_ZERO`：非 0 的缓冲跳过画第 0 格，值为 0 的缓冲执行画第 1 格 |

`MeshShaderTier` 为 0 时整组每项打 `SKIP`，原因串 `reason=mesh_tier_0`，不计入 `RESULT` 的通过数与失败数；`OPTIONS7` 查询失败时 `mesh_caps` 判 `FAIL`（原因写出返回码）。每一项都必须给出一行判定；没有判定行时运行器记 `FAIL reason=no_result`。

电脑侧结果（已验证）：

- 本机三个 NVIDIA 适配器（RTX 4070 SUPER）各 12 项 `PASS`，末行 `RESULT pass=36 fail=0 exit=0`。
- `-warp` 的 `MeshShaderTier` 为 10，12 项 `PASS`，末行 `RESULT pass=12 fail=0 exit=0`；`stats1` 实读 `AS=128、MS=32、MSPrimitives=16`，与 4 个放大组各 32 线程、每个放大组派生 2 个网格组（共 8 组，每组 2×2×1 个线程、画 2 个三角）计算出的三项相符。WARP 的 `MSPrimitivesPipelineStatisticIncludesCulledPrimitives` 为 0，NVIDIA 为 1，`mesh_caps` 只记录。
- Intel UHD 770 的 `MeshShaderTier` 为 0，整组 `SKIP reason=mesh_tier_0`。

`-mesh` 与其它子命令互斥；它按每个硬件适配器各运行一次，不用 `-Luid` 选适配器。

## 开发板判据

在本包交回后的驱动包上执行（驱动包须含第二阶段）。全部离屏。ARM64 与 x64 两个 `d3d12probe.exe` 各运行一次。

1. `.\d3d12probe.exe -mesh`（探针没有 `-v` 参数，明细行总是打印）：
   - 每个硬件适配器各有一行 `D12P-MESH a<序号> test=mesh_caps feature=OPTIONS7 field=MeshShaderTier hr=0x00000000 value=10`，组的第一行 `D12P-MESH a<序号> test=caps stage=caps …` 里 `mesh_shader_tier=10`。
   - 末行 `RESULT pass=<n> fail=0 exit=0`，没有 `TEST … FAIL`。探针在每个硬件适配器上各运行 12 项子测试，每项打一行 `PASS` 时通过数加 1，打 `SKIP` 的一项不计入通过数与失败数：12 项都运行时 `n` 等于"12 × 硬件适配器个数"。`vi_mesh` 在 `OPTIONS3.ViewInstancingTier` 为 0 时打 `SKIP reason=view_instancing_tier`，此时 `n` 等于"11 × 硬件适配器个数"；`ViewInstancingTier` 的读数在组的第一行的 `view_instancing_tier=` 里。
2. `.\d3d12probe.exe -adv`：`adv_caps` 的 `OPTIONS7 field=MeshShaderTier` 读数是 10；`-adv` 的判据文件（`adv-<架构>.result`）中这一项是 10，其余项与上一次记录相同。
3. 回归（图形管线状态、绘制、间接执行与查询的公共路径）：`-pso`、`-draw`、`-indir`、`-qry`、`-pred` 各运行一次，末行的 `pass`、`fail` 与本包之前的驱动包相同。
4. 内核日志：上面各步期间没有页错误与作业超时恢复。
5. UMD 日志：`-mesh` 运行期间没有本次改动新增的拒绝行（原因串含 `mesh`、`amplification`、`DispatchMesh` 的 `skipped` 或 `rejected`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板 |
