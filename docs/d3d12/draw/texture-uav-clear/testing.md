# 纹理 UAV 清除的测试

本文件写纹理 UAV 清除在电脑上的单测、上板时要核对的项与验证记录。两种清除的分支见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-CMD-UCLR (rules)`、`D12-CMD-UCLR (command)`、`D12-TEX-LAYT (rules)` 与 `D12-PVK-DEV` 四行 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告（构建档不开 `/WX`，按 `ninja -t commands` 取原命令加 `/W4 /WX` 另编改动的单元） |

四个用例的分工：`D12-CMD-UCLR (rules)`（`src/panfrost/d3d12/tests/d3d12_uav_clear_rules_test.c`）只 include 规则头，测清除值的换算与拒绝；`D12-CMD-UCLR (command)`（`src/panfrost/d3d12/tests/d3d12_cmd_clear_test.c`）经填表入口调两个表项，设备、纹理、描述符堆、命令池与渲染通道用假后端与假运行时建出；`D12-TEX-LAYT (rules)`（`tests/d3d12_layout_rules_test.c`）测建图像参数里带 UAV 标志的纹理的颜色附件用途；`D12-PVK-DEV`（`tests/d3d12_draw_panvk_cases.c`）经真的后端表与内部逻辑设备录一次整张清除。

| 用例 | 覆盖的内容 |
|---|---|
| 清除值的换算（`D12-CMD-UCLR (rules)` 的纹理一组） | `R32_UINT` 的整数清除按第一个值的位串；`R8G8B8A8_UNORM` 的四个整数截断成 8 位再解码（`0x140、0x80、0xbf、0xff` 换成 `64/255、128/255、191/255、1`）；`R8G8B8A8_SNORM` 的符号扩展与 `-1` 钳位；`R16G16_SINT` 的符号扩展；`R16_FLOAT` 的半精度解码；浮点清除在 `R8G8B8A8_UNORM` 与 `R32_FLOAT` 上按原值交出；纯整数格式的浮点清除、`R11G11B10_FLOAT` 的整数清除、类型化缓冲视图、无类型格式与 `BC1_UNORM` 各写一行原因拒绝 |
| 纹理分支（`D12-CMD-UCLR (command)` 的纹理一组） | `R32_UINT` 的整张清除一次 `clear_color_image`、不开通道、不填充（图像、四个字、布局、范围是颜色 aspect 的 mip 0 一层逐个核对）；同一视图带一个 `(16,16)-(48,48)` 的矩形时开通道一次、附件清除一次、结束通道一次（附件槽 0、aspect 颜色、矩形的 x/y/宽高与层范围、通道的加载方式是 `LOAD`、区域是该 mip 的尺寸）；`R8G8B8A8_UNORM` 的浮点清除与整数清除的四个字；`R16G16_SINT` 的整数清除的符号扩展 |
| 建图像参数（`D12-TEX-LAYT (rules)`） | 带 `UNORDERED_ACCESS` 的 `R32_UINT` 与 `R8G8B8A8_UNORM` 加 `COLOR_ATTACHMENT`，`D32_FLOAT` 与 `BC1_UNORM` 不加；不带 UAV 也不带渲染目标标志时用途只有传输两向；布局类别掩码与不带 UAV 时相同（提交与放置两种放置方式各核一遍） |
| 后端表与 PanVK（`D12-PVK-DEV`） | 建一张 64×64 的 `R32_UINT` 存储图像，经真的后端表交整张清除 `{0xcafebabe,0,0,0}`、子资源 mip 0 一层；没有内部逻辑设备时返回 `E_FAIL`；图像、清除值、范围为空时各返回 `E_INVALIDARG`；命令缓冲仍然结束。像素读回不在这个用例里，由开发板探针判定 |

`D12-PVK-API (C)` 与 `D12-PVK-API (C++)` 两个用例另核对 `panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）里 `panvk_d3d12_internal_cmd_clear_color_image` 的声明与定义都可取到地址。

输入说明：开发板上还没有纹理 UAV 清除的实收参数，视图参数按描述符堆写入的内容原样输入（类别 9、格式、起始 mip 与级数、层范围），四个值取几个位模式。取回实收值后按原样补入用例并写"开发板实测"。

## 上板核对

探针 `d3d12probe.exe -draw`（开发板上设 `RK_D3D12_LEVEL=11_0`）的 `draw_uavclr` 子测试：

1. 两张 64×64 的带 UAV 纹理：`R32_UINT` 整张清 `0xcafebabe`，插一个 UAV 屏障后再清矩形 `(16,16)-(48,48)` 为 `0xfeedface`；`R8G8B8A8_UNORM` 用浮点清除整张清 `64/255、128/255、191/255、1`。两处都经 `ClearUnorderedAccessViewUint` 与 `ClearUnorderedAccessViewFloat`，执行后拷进回读缓冲逐像素比对。
2. 判据：矩形内是 `0xfeedface`、矩形外是 `0xcafebabe`；浮点纹理的四个字节是 `64、128、191、255`。判定行是 `TEST draw_uavclr PASS`；失败时写 `reason=uint` 或 `reason=fp` 与 `judged`、`diff`、`first_bad`、`got`、`want`。
3. 用户态驱动日志（详细开关）里两类录制行的参数与视图参数一致；整张清除一行、带矩形的通道一行附件清除，没有桩行。
4. 内核日志 E 级 0、页错误 0、超时恢复 0。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 30.0.1117.1631 | 开发板（arm64，两个 GPU 适配器）：`draw_uavclr` 失败，`TEST draw_uavclr FAIL reason=uint judged=4096 diff=4096 first_bad=0,0 got=0x00000000 want=0xcafebabe`。当时的驱动没有实现纹理 UAV 清除，清除没有录命令，读回的是资源的初始内容 |
| 2026-11-18 | 30.0.1118.242 | 开发板（arm64，两个 GPU 适配器）：`TEST draw_uavclr PASS` 两遍。详细档每个适配器三行录制行：`pfnClearUnorderedAccessViewUint: … descriptor index 0: texture … mip 0+1 layers 0+1 cleared whole with class 0`、`pfnClearUnorderedAccessViewUint: … mip 0 layers 0+1 cleared in a single-attachment pass: 1 rect(s), class 0`、`pfnClearUnorderedAccessViewFloat: … descriptor index 1: texture … mip 0+1 layers 0+1 cleared whole with class 2`。内核日志 E 级 0。`-draw` 末行 `RESULT pass=36 fail=2 exit=1`：其余各行与 30.0.1118.228 相同，两个失败是 `draw_wire`，属着色器缓存（见[着色器缓存回调的验证记录](../../cache/shader-cache/testing.md#验证记录)） |
