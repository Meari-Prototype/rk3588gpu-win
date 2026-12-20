# 动态状态的测试

上级：[动态状态](README.md)。PanVK 一侧的用例随 `D12-PVK-DEV` 运行（见[绘制与输入装配的测试](../draws/testing.md)的开头）；本文件写命令列表一侧的动态状态与刷新的电脑上的检查，与上板时要核对的项。

## 电脑上的检查

动态状态没有单独的套件名：规则头的换算用例在 `D12-DRAW-DRAW (rules)`，入口与刷新的用例在 `D12-DRAW-DRAW (input assembly)`（都在 meson 的 `d3d12` 套件，框架见[单测框架](../../testing/unit-harness/README.md)）；在 `rk3588gpu-win` 仓库根目录下运行：

```sh
pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Test -Src mesa/src/mesa-26.0.8 -BuildDir mesa/build/d12-bind-x64
```

通过条件：`d3d12` 套件的条数不减，上面两条是 OK；套件外既有测试的计数不减（`pan_wddm_kmod_video` 一条因跨仓库的契约漂移失败，与本模块无关）。

### 规则头（`d3d12_draw_rules_test`）

只 include `d3d12_draw_rules.h` 逐值输入，无对象与表。动态状态相关的是视口与裁剪框两组：Y 翻转（正高度 y 取 `TopLeftY` 加 `Height`、高度取负；负高度转正；高 0 时 y 不动、高度取负得 0）、宽度不大于 0 写 1×0、深度范围钳到 [0, 1]（含 NaN 归 0）、`RECT` 折成非负的偏移与宽高（倒置折 0、负的左上角钳到 0 并缩短宽高、`LONG_MIN` 到 `LONG_MAX`），刷新时裁剪框钳到视口与渲染区域之内的各种情形。逐条清单见[绘制与输入装配的测试](../draws/testing.md)。

### 动态状态四项与刷新（`d3d12_cmd_draw_test`）

设备、提交缓冲、池、录制器与列表用假后端与假运行时建出，经 `d3d12_ddi_area_memory` 与 `d3d12_ddi_area_command_lists` 装表后调被测入口；四个入口只存状态（刷新用例经真后端表交假后端）：

1. 按区填表：四个入口都非空（与输入装配三项同一用例）。
2. 视口：个数 1 存换算后的取值（y 取 `TopLeftY` 加 `Height`、高度取负；深度越出 [0, 1] 钳进范围；宽 0 写 1×0；高 0 时 y 不动、高度为 0；负高转正；NaN 归 0）；个数 2 与 16 全部存下（有效上限 16），个数 17 仅存前 16 个、第一次写整行原因、之后只计数；另把假后端的图形能力改成 `multi_viewport` 为假，个数 2 仅存 1 个并写一行含 `multiViewport` 的原因（`case_dynamic_viewport_limit`）；数组为空但个数大于 0 写原因、已存的值不动；个数 0 记未设、不写原因；置视口与裁剪框两位脏位（交给后端的裁剪框钳在视口之内）。
3. 裁剪框：个数 1 存折算后的偏移与宽高（`top = -4` 钳到 0、高缩短到 6，倒置折 0）；个数 2 与 16 全部存下，17 仅存前 16 个、原因只写一次；数组为空写原因；个数 0 记未设；只置裁剪框一位脏位。
4. 混合系数与模板参考值：四个浮点照存；指针为空写原因、已存的值不动；参考值照存（含高位取值）；脏位两类各自记。
5. 刷新（`d3d12_cmd_draw_flush_dynamic` 经真后端表交假后端）：状态没有分配按缺省（混合系数交 1、1、1、1、模板参考值交 0，视口交 1×1 的占位视口、裁剪框交一个空矩形）；存四类后刷新逐类一次、参数与命令缓冲逐字段核对（视口交换算后的值，裁剪框交钳到视口之内的值：(5, 10) 20×30 钳到视口 (10, 20) 30×40 得 (10, 20) 15×20）、脏位清掉；再刷新没有新的调用；只脏混合系数一类只发一类；渲染区域变成 12×16 时裁剪框没有新设也重算一次；只设视口时视口与裁剪框两个脏位都置上、裁剪框随之重算；视口个数改成 0 时交占位视口与空裁剪框各一次。
6. 复位缺省：存过非缺省的视口、混合系数与模板参考值后复位，视口与裁剪框个数 0、混合系数 1、1、1、1、模板参考值 0、全部脏位置上、内存保留（同一指针）。

个数 0、1、16、17 与空指针的取值按[真实输入](../../testing/unit-harness/README.md)的口径输入（本模块的入口在开发板上还没有实收参数）。四个入口的状态门（已建、已关闭与没有建出被拒）与分配失败的原因行与输入装配共用（核对在 `D12-DRAW-DRAW (input assembly)` 的状态门用例）。

### 内部设备的启用特性（`d3d12_panvk_device_test`）

"内部设备要启用的特性"一节（[design.md](design.md)）的结论由 `d3d12_panvk_device_test` 的启用特性两个用例核对（单独运行该 exe，末行 `RESULT PASS`）：

1. 交集函数：`maintenance5`、`extendedDynamicState`、`extendedDynamicState2` 是名单的第 86～88 项，与其余各项一样逐项核对——报告全为真时全启用、全为假时全不启用、只留一项为真时交集恰好只有这一项；`smoothLines` 与 `extendedDynamicState2LogicOp` 报告为真也不启用。
2. 假 kmod 设备（开发板实测应答，v10）上建出的内部逻辑设备：PanVK 报告这三项，设备的 `enabled_features` 三项为真，`VK_KHR_maintenance5`、`VK_EXT_extended_dynamic_state`、`VK_EXT_extended_dynamic_state2` 三个扩展已启用；`extendedDynamicState2LogicOp` 与 `smoothLines` 为假；名单其余九十三项逐项等于物理设备的报告。
3. 特性报告为真、扩展不报告时的降级（`case_extension_not_reported`）：在同一台物理设备上把 `VK_KHR_maintenance5`、`VK_EXT_extended_dynamic_state`、`VK_EXT_extended_dynamic_state2` 的报告逐个暂时改为不报告（`VK_KHR_robustness2` 同样一支），各建一台内部逻辑设备。先核物理设备对这一项扩展与它的特性都报告为真；建成后核：设备照建，扩展不在启用名单里，随该扩展的特性结构交的项不启用（`maintenance5`；`extendedDynamicState`；`extendedDynamicState2` 与 `extendedDynamicState2PatchControlPoints`），名单其余各项与第一台相同。特性结构是否挂在链上在建成的设备上看不到：入口在扩展不报告时先把这几项清零，挂与不挂得到的启用位相同，用例按"这几项没有启用"核对。

## 上板核对

四个入口在开发板上的实收参数随绘制模块的上板核对取回（详细开关下每个入口第一次调用的参数行），取回后按原样补进用例（"开发板实测"）。上板时核对：

1. 用户态驱动日志（详细开关）：设视口、设裁剪框、设混合系数与设模板参考值各有一行参数行，取值与应用设进的一致；没有桩行。
2. 绘制结果：视口与裁剪框的位置（Y 翻转后画在应用指定的区域）、混合系数（配 `BLEND_FACTOR` 的混合判半值）与模板参考值（比较通过的面）经 `d3d12probe -draw` 的子测试核对，判定表见[探针图形组](../../testing/probe-graphics/README.md)。
3. 内核日志 E 0、页错误 0、超时恢复 0。
4. 用户态驱动日志里建内部设备的一行（`internal logical device ready`）：设备扩展含 `VK_KHR_maintenance5` 与 `VK_EXT_extended_dynamic_state`，启用特性一段含 `maintenance5=1, extendedDynamicState=1, extendedDynamicState2=1`；`d3d12probe -draw`、`-gfx`、`-gsh` 的结果与启用前的包相同。
