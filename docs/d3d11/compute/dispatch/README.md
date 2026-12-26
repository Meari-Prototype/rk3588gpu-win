---
id: D11-CS-DISP
title: 调度与间接调度
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Compute.cpp
  - mesa:src/gallium/frontends/d3d10umd/Query.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
---
# 调度与间接调度

`Dispatch` 与 `DispatchIndirect` 的派发、0 组不派发，以及管线统计里的计算调用数。

## 职责

- 负责：`pfnDispatch` 收三个线程组数；`pfnDispatchIndirect` 收参数缓冲与偏移 `[SDK: um/d3d10umddi.h:2369-2372、:2551-2552]`。
- 负责：任一维线程组数为 0 时不派发。这是 D3D11 的规则，直接与间接两条路都成立。
- 负责：管线统计查询的 CS 调用数。panfrost 的 `PIPE_QUERY_PIPELINE_STATISTICS` 不填 `cs_invocations`，由前端按派发参数累计。
- 不负责：计算着色器的建删与绑定，归[着色器对象与绑定](../shader-binding/README.md)（`D11-CS-BIND`）。
- 不负责：可读写资源的视图与绑定，归[可读写资源 › 视图对象](../../uav/views/README.md)（`D11-UAV-VIEW`）。
- 不负责：每维与每组的线程上限，归[线程组上限](../group-limits/README.md)（`D11-CS-LIMIT`）。
- 依赖：`D11-CS-BIND`（着色器对象与绑定）。没有绑定好的计算着色器，派发不做事。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。派发要执行的着色器由它翻译，线程组大小也由它写进 TGSI 属性。

## 直接派发

入口是 `Compute.cpp` 的 `Dispatch`。函数表由 `Device.cpp` 在填完 11.0 新增段之后覆盖 `pfnDispatch`。步骤：

1. 取设备记着的绑着的计算着色器 `Device::bound_cs`。`Compute.cpp` 的 `CsSetShader` 每次绑定时更新它；`Shader.cpp` 的 `DestroyShader` 删到它时清空，派发不会引用到已释放的对象。
2. 三个线程组数任一为 0 时立即返回：不调 `launch_grid`，也不累计调用数。
3. 没有绑着色器，或绑的着色器没建成（`Shader::handle` 为空）时只记一行日志后返回。void 入口回不了错。
4. 调 `Query.cpp` 的 `CheckPredicate`：谓词为假时返回，不调 `launch_grid`，也不累计调用数。D3D11 功能规范 20.2 节把 `Dispatch*` 列在遵守谓词的操作里，管线统计一节写明此时 `CSInvocations` 不增加 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:17834-17846、:18226-18227]`。panfrost 的 `launch_grid` 不查渲染条件，所以在前端判；判法与谓词日志行同 `GenMips` 等其它遵守谓词的入口。
5. 填 `pipe_grid_info`：

   | 字段 | 取值 | 依据 |
   |---|---|---|
   | `work_dim` | 3 | D3D11 的派发总是三维 |
   | `grid[0..2]` | 运行时给的三组数 | `[SDK: um/d3d10umddi.h:2369-2370]` |
   | `block[0..2]` | `Shader::cs_block`，为 0 时按 1 | `Compute.cpp` 的 `Dispatch` |

6. 调 `pipe->launch_grid`。panfrost 交给 CSF 派发，软件屏在 `launch_grid` 里解释执行。

`Shader::cs_block` 是计算着色器的线程组大小，建着色器时由 `Compute.cpp` 的 `ComputeScanBlock` 从翻译后的 TGSI 属性 `TGSI_PROPERTY_CS_FIXED_BLOCK_WIDTH` / `HEIGHT` / `DEPTH` 取。这三条属性由 cs_5_0 的 `dcl_thread_group` 生成，`tgsi_to_nir` 与 softpipe 也从它们取每组线程数，三处一致。

每维线程组数的上限是 65535 `[SDK: um/d3d11.h:516]`。运行时在 API 层按 D3D11 的规则校验，panfrost 的屏能力也报三维网格（`pan_screen.c` 的 `panfrost_init_compute_caps`），前端不再钳。

## 间接派发

入口是 `Compute.cpp` 的 `DispatchIndirect`。资源带的杂项标志 `DRAWINDIRECT_ARGS`（0x10）由 `Resource.cpp` 的 `CreateResource11` 收下，并映成 gallium 的命令参数缓冲。

前 3 步与直接派发相同（取绑着的着色器、检查 0 组、检查着色器是否建成）。之后：

1. 校验参数资源：必须是缓冲（`pipe_resource::target == PIPE_BUFFER`）且非空。否则记原因后返回。
2. 校验偏移：按 4 字节对齐，且从偏移起留得下 12 字节（三个 `UINT32`：x、y、z 线程组数）。否则记原因后返回。
3. 调 `CheckPredicate`，谓词为假时返回（同直接派发的第 4 步）。
4. 填 `pipe_grid_info` 的 `indirect` 与 `indirect_offset`，`block[]` 与直接派发相同，然后调 `pipe->launch_grid`。三组数由驱动从缓冲读，前端不映射：
   - panfrost v10 的 CSF 在 GPU 上读：`csf_launch_grid` 按 `info->indirect` 发一次 load `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c:1326-1334]`。
   - 软件屏（softpipe / llvmpipe）在 `launch_grid` 里用 `pipe_buffer_map_range` 读三个字 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_compute.c:136-157；mesa/src/mesa-26.0.8/src/gallium/drivers/llvmpipe/lp_state_cs.c:1775-1795]`。
5. 任一维为 0 时两边都不产生工作组：panfrost 在不能读间接参数的旧架构上显式判三个数都非 0，CSF 与软件屏按 0 组循环，循环体不执行 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c:4717-4732]`。

运行时在实测路径里会先滤掉未对齐的偏移：用 2 与 8 作偏移的两次 `DispatchIndirect` 没到 DDI，驱动日志里只有一条 `DispatchIndirect` 入口行。驱动仍按上面的规则再校验一次，防别的调用方绕过运行时。

## 管线统计的 CS 调用数

管线统计查询是 `D3D10DDI_QUERY_PIPELINESTATS` 与 `D3D11DDI_QUERY_PIPELINESTATS`，都翻成 `PIPE_QUERY_PIPELINE_STATISTICS`（`Query.cpp`）。查询对象、开始结束与取结果的其它部分见[查询](../../../d3d-umd/pipeline/queries/README.md)。

panfrost 的 `PIPE_QUERY_PIPELINE_STATISTICS` 只填 IA、VS、GS、C、PS，不填 `cs_invocations` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.c:1047-1056]`。CS 的调用数因此在**前端累计**：

| 步骤 | 做什么 | 依据 |
|---|---|---|
| 派发 | 每次直接派发按 线程组数 × 每组线程数 加到 `Device::cs_invocations` | `Compute.cpp` 的 `Dispatch` |
| `QueryBegin` | 管线统计查询记下当时的设备累计值，作为基线 | `Query.cpp` |
| `QueryEnd` | 用设备累计值减基线，把差值存进查询对象 | `Query.cpp` |
| `QueryGetData` | 11.0 的查询类型才写 `CSInvocations`（`HSInvocations`、`DSInvocations` 取 panfrost 的统计） | `Query.cpp` |

- 单位是线程调用数 = 线程组数 × 每组线程数。这个口径与 llvmpipe 的计算路径相同 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/llvmpipe/lp_state_cs.c:1839-1840]`，与 PanVK 的 `panlib_increment_cs_invocations` 相同（工作组数乘每组线程数）。
- 只在 `Begin` 与 `End` 之间计数。取结果放在 `End` 的快照上，`GetData` 之前再派发的作业不计入。
- **间接派发不计**：三组数由驱动从参数缓冲读，前端无法获得。直接派发（探针 `cs_stats` 用的那个）计数准确；需要间接派发的统计时，要在驱动侧补计。
- 10_x 的 D3D10 运行时送 `D3D10DDI_QUERY_PIPELINESTATS`（值 4），结构是 `D3D10_DDI_QUERY_DATA_PIPELINE_STATISTICS`（64 字节，没有 HS / DS / CS 三项）。查到这一类型时一个扩展字段都不写，前 8 项与 10_1 设备的路径逐位相同 `[SDK: um/d3d10umddi.h:1075-1101]`。
- D3D11 运行时（包括 10_1 功能等级的 D3D11 设备）按接口版本送 `D3D11DDI_QUERY_PIPELINESTATS`，结构 88 字节。10_1 设备上实测取结果不崩，`CSInvocations` 为 0（没有计算派发）。
- `HSInvocations` 与 `DSInvocations` 取 panfrost 管线统计查询的 `hs_invocations` 与 `ds_invocations`（`Query.cpp` 的 `QueryGetData`），不由本模块累计。

## 日志

| 日志 | 含义 | 依据 |
|---|---|---|
| `Dispatch #n: no compute shader bound - grid=AxBxC skipped` | 没有绑计算着色器（或它没建成），这次派发不做事。前 3 次全打，之后按限频 | `Compute.cpp` 的 `Dispatch` |
| `DispatchIndirect #n: no compute shader bound - hArgs=… offset=… skipped` | 同上，间接派发 | `Compute.cpp` 的 `DispatchIndirect` |
| `DispatchIndirect #n: hArgs=… is not a buffer resource - offset=… skipped` | 参数句柄不是缓冲资源 | 同上 |
| `DispatchIndirect #n: args offset=… out of range - buffer=… B, need 12 B aligned 4, hArgs=… skipped` | 偏移未对齐或留不下 12 字节 | 同上 |

- 四条都走 `d3d10umd_log_slot`：前 3 次全打，之后每 1024 次一行。
- 每次派发另有详细行 `Dispatch` / `DispatchIndirect`（`LOG_ENTRYPOINT`，只在详细开关打开时写）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Compute.cpp` | `ComputeScanBlock`（取线程组大小）、`Dispatch`、`DispatchIndirect`、`CsSetShader` 里记 `bound_cs` |
| 同目录 `Query.cpp` | 11.0 查询类型的翻译、`QueryBegin` / `QueryEnd` 的 CS 基线、`QueryGetData` 写 `CSInvocations` |
| 同目录 `State.h` | `Shader::cs_block`、`Device::bound_cs`、`Device::cs_invocations`、`Query::cs_invocations*` |
| 同目录 `Shader.cpp` | `DestroyShader` 删到绑着的计算着色器时清 `bound_cs` |
| 同目录 `Device.cpp` | `Dispatch` / `DispatchIndirect` 的声明与填表（`FillDeviceFuncs11_1`） |

## 测试

- 单测：标准自测 1 记 `Ok=64 Fail=0 Skipped=1`。派发没有独立的纯逻辑函数，用例条数不随本模块增加。
- 三架构编过：x64、x86、arm64 的用户态驱动构建退出码 0，没有 `FAILED` 行。
- 整链（`fl11probe -swdll`，`RK_UMD_FL11=1`，x64 驱动）：
  - `-cs` 九项子测试全过，末行 `RESULT pass=11 fail=0 skip=0 exit=0 fl=11_0`（另两项是 `compare_selfcheck` 与 `device_created`）。
  - `-uav` 十项子测试全过，`RESULT pass=12 fail=0 skip=0 exit=0 fl=11_0`。
  - `RK_D3D10_FAKE_SCREEN=pan10` 加开关：`TEST device_created PASS`、末行 `fl=11_0`。
  - 不设开关：`-swdll` 建 11_0 设备失败，`TEST device_created FAIL dut hr=0x887a0004`。
- 派发与统计的整链冒烟：同一份 x64 驱动与 `-swdll` 软件档，建 11_0 设备、一个 `numthreads(8,2,1)` 的空计算着色器、一个管线统计查询与一个 `DRAWINDIRECT_ARGS` 参数缓冲。结果 `RESULT t10_dispatch_smoke PASS fail=0`，关键行：
  - `Dispatch(3,4,5) numthreads(8,2,1) CSInvocations=960 (want 960)`；
  - `Dispatch(0,4,5) CSInvocations=0`；
  - `DispatchIndirect((2,3,4)) CSInvocations=0 (printed, indirect is not counted)`；
  - 未绑着色器的派发返回后不崩，日志有 `Dispatch #1: no compute shader bound - grid=1x1x1 skipped`。
- 不设开关的同一冒烟：建 10_1 设备，管线统计查询能建、能取，`CSInvocations=0`，进程不崩。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[管线与绘制](../../../d3d-umd/pipeline/README.md)（`D3D-PIPE`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
