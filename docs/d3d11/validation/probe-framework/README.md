---
id: D11-VAL-PFW
title: 探针公共框架与 WARP 比对
paths:
  - mesa/tests/fl11probe/fl11probe.c
  - mesa/tests/build-tests.ps1
---
# 探针公共框架与 WARP 比对

测试程序 fl11probe 的公共框架：同一测试在本项目适配器与 WARP 上各执行一遍，读回比对。

## 职责

- 负责：程序 fl11probe 的框架：选适配器、按功能等级建被测设备、在 WARP 上建同等级参照设备、两边同时运行负载、读回、比对、判据行与汇总行的格式、看门狗。
- 负责：比对与读回的公共函数，`-cs`、`-uav` 的子测试建在这套函数上。
- 不负责：计算与可读写资源的具体子测试，归[计算与可读写资源的探针](../probe-compute/README.md)（`D11-VAL-PCS`）。
- 不负责：驱动侧的行为（建设备、绑槽位、派发、清除），归[计算着色器](../../compute/README.md)（`D11-CS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）与[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）的文档。
- 程序不建窗口：负载画在离屏目标，读回比对，不涉及[测试画面的防闪烁规则](../../../testing/display-safety.md)。

## 用法

```
fl11probe [-cs] [-uav] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>] [-h]
```

`-cs` 运行计算着色器的九项子测试，`-uav` 运行可读写资源的十项子测试（给了任一模式时三项 smoke 不运行；两个模式可叠加，两组依次运行），子测试、容差与 SKIP 规则见[计算与可读写资源的探针](../probe-compute/README.md)。

| 参数 | 含义 |
|---|---|
| `-fl 11_0\|11_1` | 只请求这一档功能等级（缺省 11_0）。设备只按这一档建（运行时要么回这一档要么失败），"得到的等级"才有定论 |
| （缺省） | 适配器选 Description 含 `RK3588` 的第一个（不区分大小写） |
| `-warp` | 被测设备建在 Microsoft Basic Render Driver（vendor `0x1414` device `0x008c`）上，电脑上 WARP 对 WARP |
| `-luid <hex>` | 按 LUID 选适配器：`<hi>:<lo>` 或只给 `<lo>`，十六进制、可带 `0x` |
| `-swdll <dll>` | 被测设备建在 `D3D_DRIVER_TYPE_SOFTWARE` 的这个 D3D 用户态驱动上（电脑上经过整条运行时 → DDI 链）；进程没设 `RK_D3D10_SW` 时自动设 1；适配器列表照打，不要求选中 |
| `-t <ms>` | 看门狗：超时打 TIMEOUT 与 RESULT，按退出码 4 结束进程。超时的 RESULT 行 pass=、fail=、skip= 写 `?` 占位符（三项计数未知），`fl=` 与 `adapter=` 仍是实际值。缺省 60000；给了 `-swdll` 自动抬到 120000（软件光栅慢，太紧会误报超时） |
| `-h` | 用法，退出码 0 |

`-warp`、`-luid`、`-swdll` 互斥。

## 判据与输出

- 每项一行：`TEST <名> PASS|FAIL|SKIP <细节>`。SKIP 不算对也不算错，用在环境缺东西的项（`d3dcompiler_47.dll` 无法获得、着色器编不出来、没有设备无法运行负载），细节写原因。
- 末行：`RESULT pass=<n> fail=<n> skip=<n> exit=<n> fl=<得到的等级> ref=WARP adapter="<被测适配器描述>"`。`-swdll` 时 adapter 写 `swdll:<DLL 名>`。
- 比对失败写首个不一致的下标与两边的值；负载或读返回失败写哪一侧、哪一步与 HRESULT。
- 说明行统一写 `NOTE: <项名> …`（冒号后一个空格，再写项名与读数），不进 `pass=` / `fail=` / `skip=` 计数，判定不读它。逐组数据行（每组一条条数与扫描结论）同样用这个前缀。细分组的数据行用 `NOTE <项名> …`（12 处，全在 `fl11probe.c` 的 `tess_*` 项里），新加的说明行一律用 `NOTE: <项名> …`；这 12 处前缀的替换与判据无关，登记在[曲面细分与几何的探针的测试](../probe-tess-gs/testing.md)的"待办"一节。
- 退出码：0 全过；1 有 FAIL；2 没选到适配器；3 DXGI 工厂建不成；4 看门狗超时；64 用法错误。

## 公共函数

| 函数 | 用途 |
|---|---|
| `run_both` | 两边各运行一遍同一负载并各自读回；任一步失败打 FAIL 并跳过比对 |
| `readback_buffer`、`readback_tex2d` | DEFAULT 资源 → 同形状 STAGING（CPU 读）→ 主存副本。`Map(READ)` 隐式提交，但它在多流流输出的写入上不等完（WARP 上实测偶发设备移除）；读流输出结果的项因此在绘制与读回之间调一次 `pipe_gpu_flush` 显式等：建一条 `D3D11_QUERY_EVENT`、`End` 后 `GetData` 以 0 超时自旋到 `S_OK`（无法创建查询时跳过等待）。`-pipe` 的流输出项与细化分组的每组都这样等；其余小资源读回只靠映射语义 |
| `cmp_bytes`、`cmp_bytes_tol` | 逐字节比；`tol > 0` 时每字节允许差的绝对值 ≤ tol，用在允许 1 级差的 UNORM 颜色舍入与光栅化边缘 |
| `cmp_tex_rows` | 两幅同尺寸 32 位图逐行比：STAGING 的行距是实现定的，按各自行距取行内字节再比 |
| `cmp_f32_tol` | 按 float 比，差的绝对值 ≤ tol；NaN 按不一致报（探针负载不该产出 NaN） |
| `cmp_set_u32` | 多重集合比：两边排序后逐个比，重复个数也要一致。带返回值的原子、追加与消耗的结果执行次序不定，用这个 |
| `compile_hlsl` | `d3dcompiler_47.dll` 的 `D3DCompile` 动态取：`LoadLibraryA` 一次、不链导入库，导入表不出现该 DLL（与 d3d11probe 同一做法）；无法获得或编不出的项 SKIP |

比对口径：整数与原子的最终值逐字节一致；浮点按运算类别给容差，容差表随 `-cs` 写进[计算与可读写资源的探针](../probe-compute/README.md)。

## 框架自带的判据项

不带 `-cs`、`-uav` 时运行这五项，验证框架自身：

| 项 | 判什么 |
|---|---|
| `compare_selfcheck` | 不用 GPU，固定输入核四个比较函数：相等、容差内、容差外、NaN、集合（含重复个数） |
| `device_created` | 名字固定。被测设备按 `-fl` 建到请求的等级，WARP 参照设备建到同一等级 |
| `smoke_buffer` | 256 字节缓冲经 `UpdateSubresource` 写入，两边读回逐字节一致 |
| `smoke_clear` | 64×64 `R8G8B8A8_UNORM` 渲染目标 Clear 成常量色 0.25/0.75/0/1（换 UNORM 是 `0x40`/`0xBF`/`0x00`/`0xFF`，都不是半格值，不依赖舍入方向）；两边一致，再对固定期望值比一遍 |
| `smoke_draw` | 先把渲染目标 Clear 成不透明黑 0/0/0/1（换 UNORM 是 `0x00`/`0x00`/`0x00`/`0xFF`，换算无舍入。新建渲染目标的内容未定义，不清屏则两边背景不定，比对会闪断），再画全屏三角（`SV_VertexID`，`vs_5_0`/`ps_5_0`）写常量色 0.25/0.75/0/1。三角盖满全部像素中心，画完整张都应是常量色：两边按容差 1 比，再对常量色整图的固定期望值比一遍 |

画东西的负载（`smoke_draw`，以及后面 `-cs`、`-uav` 里要画的）照 `smoke_draw` 的做法：建好的着色器要经
`VSSetShader`/`PSSetShader` 绑进管线，图元拓扑要 `IASetPrimitiveTopology` 设成 `TRIANGLELIST`。不绑着色器时
`Draw` 不落地，画面停在清屏色；绑了着色器而拓扑仍是缺省 `UNDEFINED` 时，`Draw` 也不落地，WARP 上实测设备被
移除（`0x887a0005`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/fl11probe/fl11probe.c` | 框架全部：参数、适配器选择、设备创建、读回与比对公共函数、烟测判据项 |
| `mesa/tests/build-tests.ps1` | 三架构编译，x86 白名单里有 fl11probe；dumpbin 核对 machine 与依赖 |

## 测试

- 三个架构 `build-tests.ps1` 全过，0 警告，产物在 `mesa\tests\out\<arch>\fl11probe.exe`（电脑实测）。
- 电脑上 `fl11probe -warp`：`RESULT pass=5 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"`；`-fl 11_1` 同过；`-luid` 的 `<hi>:<lo>` 与单值两种写法选卡后同样全过；x86 版实际运行同过（电脑实测）。
- 不带参数（电脑上没有 RK3588 适配器）：列出全部适配器后 `RESULT … exit=2`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
