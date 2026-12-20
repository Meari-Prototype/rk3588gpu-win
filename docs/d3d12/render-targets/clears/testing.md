# 清除与丢弃的测试

本文件写两种清除与丢弃在电脑上的单测与上板时要核对的项。判定与理由见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过（跨仓库契约漂移的失败与本次改动无关）；`d3d12` 套件里的 `D12-RT-BIND` 与 `D12-DRAW-DRAW (rules)` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告；`rk3588gpu_umd12.dll` 仅导出 `OpenAdapter12` |

三项的用例分在两个既有套件里：`D12-RT-BIND`（`src/panfrost/d3d12/tests/d3d12_cmd_rt_test.c`）经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_descriptors` 与 `d3d12_ddi_area_command_lists` 装表后调三个表项，与运行时同一条路径；`D12-DRAW-DRAW (rules)`（`tests/d3d12_draw_rules_test.c`）逐个输入两个纯函数。设备、RTV 与 DSV 堆、颜色与深度模板纹理、视图、命令池、录制器与列表用假后端与假运行时建出；通道的开与结束、清附件与参数经假后端的绘制记录逐字段核对。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 通道没开 | 整视图开一条 `LOAD_OP_CLEAR` 的小通道（颜色、渲染区域、层数与清除值逐字段核对）；一条与两条矩形开 `LOAD` 的小通道加通道内清（附件下标、aspect 位、矩形与层范围）；越界与负坐标矩形求交；全部矩形为空时什么也不录 |
| 通道开着且是附件 | 空槽在前的两个槽位：附件下标取视图所在的槽位；整视图补一个整幅矩形；两条矩形原样交；不开也不结束通道 |
| 通道开着但不是附件 | 通道开在深度模板视图上、清颜色视图：被清视图与开着的通道的附件没有子资源重叠时通道保持开着、清除记为待清，待清经公共解析兑现（先结束通道、开只含该视图的小通道、随即结束） |
| 清除值四类 | `R8G8B8A8_UNORM` 与 `R32_FLOAT` 交浮点原值（含负数、越界与 NaN）；`R8G8B8A8_UINT` 与 `R8G8B8A8_SINT` 按每通道位宽钳位（含负数、越界与 NaN），逐位核对交下去的四个字 |
| 深度模板的面与标志 | 标志 1、2、3 各挂对应的面；带一条矩形；标志 0 与 4 写原因、整次忽略；只读深度、只读模板与两面只读各写原因、不录命令；单平面格式（`D32_FLOAT`）的模板面写原因、深度照清 |
| 深度模板的通道内与通道外 | 通道开在 DSV 上：通道内清（aspect 两位）；通道开在颜色视图上：通道保持开着、待清经公共解析兑现 |
| 拒绝 | 状态门（已建与已关闭）；颜色数组为空；句柄为 0；句柄在别的类型的堆里；空记录；有矩形而数组为空；开通道的后端失败进入出错态，之后的调用按"忽略"接受 |
| 整视图清除推迟 | 整视图且不是附件：不录任何命令、待清表一项；绑定同一视图开通道并入为 `LOAD_OP_CLEAR`（清除值逐字段核对，没有通道内清）；深度模板整视图记为待清、并入两面 `CLEAR`；带矩形照旧立即开 `LOAD` 小通道加通道内清、不进待清；兑现先结束开着的通道再开小通道随即结束；只读面在清除入口被跳过、不进待清 |
| 丢弃 | 表项装进下标 9；整资源丢弃（`pArgs` 为空）逐子资源记为待清（记录的 mip、层、尺寸与全 0 清除值逐项核对，第一次调用写关键行）；经公共解析兑现，逐项开清零的小通道；单个子资源与子资源范围；范围越界写原因、忽略；子资源个数为 0 什么也不录；带矩形只写详细行；矩形数组为空写原因；深度模板整资源两面并成一项（`D24_UNORM_S8_UINT` 的 16 个子资源并成 8 项）；单平面深度只有深度一面；不带 RT、DS 标志的纹理只写详细行；无类型渲染目标选族内第一个可作附件的有类型成员（`R8G8B8A8_TYPELESS` 选出 `R8G8B8A8_UNORM`）；无类型深度模板选出 `D32_FLOAT`、单平面只挂深度；通道开着且该子资源是附件时通道内清（补一个整幅矩形，清除值全 0）；先丢弃后绑定开通道并入为 `LOAD_OP_CLEAR`；句柄为空与资源没有建出各写原因；关闭后的列表被拒 |
| 纯函数 | 矩形求交（范围内、部分越界、空、完全在外、`LONG` 边界）；深度模板的面（标志 0～4、单平面格式、只读标志） |

清除标志按"未定、未指定"逐个输入（0、1、2、3 与 4）；矩形个数 0、1 与 2 各一遍，另有越界与负坐标；视图句柄为 0、别的类型的堆与空记录各一遍。丢弃按子资源范围逐个输入（整资源、单个、范围、越界、个数为 0）；`pArgs` 为空与非空各一遍；三种资源形状（渲染目标、两平面深度模板、单平面深度）与两个无类型资源各一遍。开发板上还没有收到这三个入口的实收参数，取得实收值后按原样补入用例并写"开发板实测"。

## 上板时要核对的项

- 详细开关下的 `clear rendering pass opened`、`render target ... cleared with a single-attachment pass` 与 `... cleared in the open rendering pass` 行给出走的是哪条路径、附件下标、渲染区域与矩形个数；与运行时的调用次序对照。
- 每一类拒绝按原因键写第一次全文、之后计数；上板日志里同一原因出现多次时由汇总行给出次数。
- 通道内清落在开着的通道里：同一段录制里通道的开与结束各一次，清除行在两者之间；小通道的开与结束紧挨着清除行。
- 丢弃与解析的探针子测试：`draw_resolve`、`draw_discard` 两个子测试在 `d3d12probe_draw.h` 的 `-draw` 组里；`-draw`、`-present` 两个开关、`draw_clear` 子测试、末行 `RESULT pass=<n> fail=<n> exit=<n>` 与驱动日志路径都已有。运行下面的命令，无可见画面（离屏，读回比对）：

  ```
  $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -draw
  ```

  判据：`draw_resolve`、`draw_discard` 两行 `PASS`，末行 `RESULT` 的 fail 为 0，`draw_clear` 仍 `PASS`。驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 里第一次出现的关键行有 `pfnResourceResolveSubresource: command list`（[多重采样解析的参考](../resolve/reference.md)）与 `pfnDiscardResource: command list`。
- 清除并入：打开详细开关（`$env:RK_D3D12_VERBOSE='1'`，或在日志目录 `C:\rock5t\tmp\` 下放一个 `rk_d3d12_verbose.txt`），再按上一条的命令运行一遍 `-draw`。判据：日志里 `draw_clear` 子测试"清除之后第一次绘制"开的通道带 `LOAD_OP_CLEAR`，即详细行 `deferred clear of view ... merged into the pass` 出现（[渲染通道推断的参考](../pass-inference/reference.md)），且在它之前没有该视图的 `executed with a single-attachment pass` 行。
- 画面：清除的结果由探针回读比对（整幅清与两个矩形清之后逐像素比较），随探针的绘制一组补进[探针：图形](../../testing/probe-graphics/README.md)。
