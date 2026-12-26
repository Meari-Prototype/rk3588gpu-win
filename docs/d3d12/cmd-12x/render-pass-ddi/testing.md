# 渲染通道接口的测试

本文件写渲染通道接口在电脑上的两个单测、探针 `-x12` 的渲染通道八项在 WARP 上的结果、上板时要核对与判读的项，以及验证记录。判定与理由见 [design.md](design.md)，表项、结构与日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell，`<mesa 工作树>` 与 `<构建目录>` 换成实际路径）：

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| x64 的两个单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_rpass_rules_test d3d12_cmd_rpass_test"` | 两个 exe 的退出码都是 0 |
| 直接运行单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_rpass_rules_test.exe"` 与 `...\d3d12_cmd_rpass_test.exe` | 末行分别是 `d3d12_rpass_rules_test: PASS (0 checks failed)` 与 `d3d12_cmd_rpass_test: PASS (0 checks failed)` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -x12 -warp` | 末行 `RESULT pass=16 fail=0 exit=0`，渲染通道八项的结果见下面的"电脑上的结果" |

meson 里的测试名是 `D12-X12-RPASS (rules)` 与 `D12-X12-RPASS`，两个都在 `d3d12` 套件里。失败时打印第一处不符的表达式与行号。

### `D12-X12-RPASS (rules)`

只 include `d3d12_rpass_rules.h` 逐值输入，不建设备、不写日志：

| 分组 | 覆盖的内容 |
|---|---|
| 上光栅与槽位 | 规格第 634～641 行的例子：五项（`PRESERVE_LOCAL_SRV`、`NO_ACCESS`、`PRESERVE_LOCAL_RENDER`、`PRESERVE_LOCAL_UAV`、`PRESERVE`）里上光栅两项，槽位 0、1 对应描述下标 2、4；开始访问七个取值各自的上光栅与加载方式；颜色面的 `PRESERVE_LOCAL_SRV` 带只读标志也仍不上光栅 |
| 深度模板的面 | 五例：深度 `CLEAR`、模板 `NO_ACCESS`（D24S8）→ 绑 DSV、只挂深度、深度加载 `CLEAR`；两面 `NO_ACCESS` → 不绑；深度 `PRESERVE_LOCAL_SRV` 带只读深度标志 → 绑、只挂深度、加载 `LOAD`；不带标志 → 不绑；D32 的深度 `PRESERVE`、模板 `DISCARD` → 只挂深度、加载 `LOAD`（模板一面被忽略） |
| 加载方式与清除值 | `DISCARD`、`PRESERVE`、`CLEAR` 各一项得 `DONT_CARE`、`LOAD`、`CLEAR`；同一组带恢复位（0x4）全部得 `LOAD`；清除值逐字节等于输入 |
| 解析清单 | 两项颜色 `RESOLVE` 与一项深度 `RESOLVE` → 清单三项，次序为颜色（描述下标的次序）、深度；参数指针指向输入；带挂起位（0x2）→ 清单为空；D32 的模板 `RESOLVE` 不收 |
| 拒绝 | 开始类型 7、结束类型 7、`NumRenderTargets=9`、个数非 0 而数组为空、`RESOLVE` 而 `SubresourceCount` 为 0、`RESOLVE` 而子数组为空各一例，核对原因枚举、字段名、下标与取值；类型错误排在解析错误之前；标志 0x20 与 `0xFFFFFFFF` 只记未知位而不算错 |
| 空的通道 | 个数 0、两个数组为空、标志 0 → 成功、没有任何附件与解析 |

输入值的取法：两个访问类型的枚举没有"未定""未指定"一类的成员（0～6 全部列出），因此 0～6 每个取值都输入一遍，再输入表外的 7 与 `0xFFFFFFFF`；标志的五个已知位、它们的组合与表外位各输入一遍。开发板上的实收值在第一次上板时取得（下面的"开发板上的检查"）。

### `D12-X12-RPASS`

设备、纹理、视图、描述符堆、池、录制器与列表都用假后端与假运行时建出，经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_descriptors` 与 `d3d12_ddi_area_command_lists` 装好后直接调两个入口。通道里的绘制用绘制一侧的开通道请求 `d3d12_cmd_pass_open_for_binding` 代替，屏障用公共解析 `d3d12_cmd_list_recording_target` 代替。

| 分组 | 覆盖的内容 |
|---|---|
| 访问器 | 两个状态访问器在空指针与没有建出的对象上回空；建出后显式状态未激活 |
| 一个颜色槽 | `CLEAR` 开始、`PRESERVE` 结束：开通道一次，附件加载 `CLEAR`、清除值逐字相同；绑定快照就是列表的当前绑定；结束一次，快照清空、状态复原 |
| 断开后重开 | 通道里绘制并插一个屏障：开通道两次，第二次加载 `LOAD`（显式通道的存储一律 `STORE`） |
| 深度模板的面 | 深度 `CLEAR`、模板 `NO_ACCESS`（D24S8）：只挂深度一面；断开后重开仍只挂深度、两面都 `LOAD` |
| 解析 | 颜色 `RESOLVE` 两个子资源：结束之后解析两次，源矩形与目的坐标逐项相同；列表先设谓词，解析不开谓词区间（后端没有收到 `cmd:set_predicate`） |
| 只读标志 | 带 0x8 时描述符必须是只读 DSV：可写 DSV 上写一行原因、深度一面不挂；只读 DSV 上照挂、加载 `LOAD` |
| 坏掉的深度模板句柄 | 句柄不在 DSV 堆里、记录为空两种情形各写一行原因（同一原因只写第一次），通道照开、这一面不挂、这一面的解析不发 |
| 挂起与恢复 | 结束访问是 `RESOLVE` 并带 0x2 的结束不解析；同一份描述去掉 0x2 就解析一次；带 0x4 的开始全部 `LOAD`（即使给的是 `CLEAR`） |
| 拒绝 | 结束时没有显式通道、计算列表上调用、规则头的四个错误各写一行原因、都不进出错态；未知标志位 0x20 仍然开通道并写一行 |
| 后端失败 | 注入开通道失败：列表进入出错态、报一次、显式状态不激活 |
| 复位与销毁 | 复位清显式状态与清单；销毁之后全部对象释放，分配数回基线 |

没有附件的显式通道按管线结束再开的用例在推断一侧的单测 `D12-RT-PASS`（`d3d12_cmd_pass_test`，套件 `d3d12-rt`），见[渲染通道推断的测试](../../render-targets/pass-inference/testing.md)的"显式通道的层数"。

## 探针 `-x12` 的渲染通道八项

`d3d12probe.exe -x12` 在每个目标适配器上建一次 `11_0` 设备，先打印一行设备能力，再运行十七项。渲染通道八项的共同前提是 `RenderPassesValid` 非 0、设备提供 `ID3D12GraphicsCommandList4`；不满足时该项打印 `TEST <名字> SKIP a<序号> reason=render_passes_valid`（或 `no_render_pass_list`），不计入 `RESULT` 的 `pass` 与 `fail`。其余每条路径恰好打一行 `TEST`：建目标、建列表、建管线状态失败也判 `FAIL`，原因写出对象与返回值；子测试返回时一行判定都没有，运行器打 `TEST <名字> FAIL reason=no_result` 并计入 `fail`。

层级不是前提。层级 0 时运行的仍是应用的同一串 `BeginRenderPass` 与 `EndRenderPass`，由运行时换算成设渲染目标、普通清除与解析，读回应当与层级 1 相同（见 [platform.md](platform.md) 的"应用侧的通道可用性"）。层级只写进能力行的 `render_pass_tier`，用来分辨这一遍走的是驱动的显式通道还是运行时的换算：`RK_D3D12_RPASS=0` 的那一遍就是后一种。

| 项 | 覆盖的内容 |
|---|---|
| `rpass_clear` | 一个渲染目标 `CLEAR` 加 `PRESERVE`，通道里不画 → 全幅为清除色 |
| `rpass_clear_draw` | `CLEAR` 后画左半四边形 → 左半是四边形色、右半是清除色 |
| `rpass_preserve` | 先 `ClearRenderTargetView` 填底色，通道 `PRESERVE` 画左半 → 左半是四边形色、右半是底色 |
| `rpass_discard` | `DISCARD` 开始、画一个读目标的混合四边形 → 只判栅栏完成与 `removed=0`，像素不判。四边形让像素着色器读正在写的渲染目标，这是 D3D12 不允许的用法，这一项的结果不作为驱动合规与否的依据（见"`rpass_discard` 的用法"）。WARP 上不录，整项打 `SKIP a<序号> reason=warp_rt_self_read` |
| `rpass_ds` | `D24_UNORM_S8_UINT`：先清深度 1.0、模板 7；通道深度 `CLEAR` 0.5、模板 `NO_ACCESS`；画 z=0.25 与 z=0.75 两半 → 颜色只有 z=0.25 那一半；深度平面非绘制处读回 0.5；模板平面读回全为 7（读子资源 1） |
| `rpass_resolve` | 4 倍采样目标 `CLEAR` 加画，结束 `RESOLVE` 到单采样目的（整幅）→ 与对同一内容调 `ResolveSubresource` 的参照逐像素相同，且目的里与黑色不同的像素数恰为 2048（左半 32 列 × 64 行）。只判"与参照相同"不够：通道一遍与参照一遍画得同样不全时，两份照样相同。管线状态按 4 采样建（采样数要与目标相同） |
| `rpass_resolve_rect` | 同上，目的只写 `SrcRect=(8,8,40,40)`、`DstX=DstY=4` 的区域，参照用 `ResolveSubresourceRegion`；与黑色不同的像素数恰为 768（源矩形里左半的 24 列 × 32 行）。带源矩形的解析要求 `ProgrammableSamplePositionsTier` 不低于 1，本驱动回答 0，因此在板上也 `SKIP`（见下面的"开发板上的检查"） |
| `rpass_suspend` | 列表 A 带挂起位、`CLEAR` 后画左半；列表 B 带恢复位画右半；一次 `ExecuteCommandLists` 交 A、B → 与不挂起的单通道参照逐像素相同 |

## 电脑上的结果

WARP（26100、x64）回答 `render_pass_tier=0`、`render_passes_valid=1`，电脑上这一组走的是运行时的换算。`d3d12probe.exe -x12 -warp` 的末行是 `RESULT pass=16 fail=0 exit=0`，其中渲染通道八项：

- 七项 `PASS`：`rpass_clear`、`rpass_clear_draw`、`rpass_preserve`、`rpass_ds`、`rpass_resolve`、`rpass_resolve_rect` 与 `rpass_suspend`。`rpass_ds` 的 `stencil_bad=0`（换算之后模板面没有被清）；`rpass_resolve` 的比较行 `judged=4096 diff=0 drawn=2048`，`rpass_resolve_rect` 的比较行 `judged=1024 diff=0 drawn=768`（源矩形里左半的 24 列）；`rpass_suspend` 的比较行 `judged=4096 diff=0 drawn=4096`。
- `rpass_discard` 一行 `TEST rpass_discard SKIP a1 reason=warp_rt_self_read`。这一项画的四边形让像素着色器读正在写的渲染目标，是 D3D12 不允许的用法，它的结果不作为驱动合规与否的依据（见下面"`rpass_discard` 的用法"）。WARP 上不录这一项，直接打 `SKIP`，原因名写的是触发条件。电脑上 `-x12` 只带 `-warp` 运行：不带 `-warp` 时跳过条件不生效，进程崩在这一项，它后面的各项都没有结果。

三项用法照旧：`-x12 -core -warp` 为十七行 `TEST <测试名> SKIP a1 hr=0x00000000 reason=core_level`、末行 `RESULT pass=0 fail=0 exit=0`；`-x12 -draw` 退出码 2；`-h` 退出码 0。

电脑上验证不到的是显式通道本身：WARP 的层级是 0，驱动一侧的两个入口、加载方式、清除值与解析清单只在开发板上核对。

### `rpass_discard` 的用法

`rpass_discard` 在以 `DISCARD` 开始的通道里画一个覆盖整张的四边形：像素着色器经 SRV 读这张渲染目标的同一像素，再按 0.5 混合写回。D3D12 不允许这样使用同一张纹理：

- 这张纹理处于 `RENDER_TARGET`，这是只写状态；经 SRV 读它之前必须转到 `PIXEL_SHADER_RESOURCE` 或 `NON_PIXEL_SHADER_RESOURCE` [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_resource_states.md:70-74]。
- 读写同时进行只许在带 `ALLOW_SIMULTANEOUS_ACCESS` 的资源上，且写者不得改读者正在访问的纹素 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_resource_flags.md:113-115]；探针建这张纹理时只带了 `ALLOW_RENDER_TARGET`。
- 通道里不许把当前绑定的渲染目标从 `RENDER_TARGET` 屏障到任何读状态，调试层会报错 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:256-262、287-290]；应用读不到同一通道里写的内容。

规格对 `DISCARD` 的要求是读它不能引起 GPU 挂起，最多读到未定义的数据；读指 UAV、SRV、CBV、VBV、IBV、间接参数的绑定读与混合、深度测试引起的读 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:329-336]。HLK 的检查项说的也是依赖已有内容的混合或深度操作 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:932-934]。两者都不需要像素着色器采样正在写的目标。

电脑上 WARP 与本机的 NVIDIA GeForce RTX 4070 SUPER 执行这一绘制时进程都崩溃，崩溃不违反规格：WARP 在 `d3d10warp.dll` 里读空指针，调用栈是探针的 `ExecuteCommandLists` 调用 → `D3D12Core.dll` → `d3d10warp.dll`；NVIDIA 上进程在打出这一项的建立行之后退出，没有 `TEST` 行。不带 `-warp` 运行 `-x12` 时进程崩在第一个硬件适配器的这一项上，后面的适配器与各项都没有结果（别的硬件适配器没有测到）。开发板上这一项 `PASS` 只说明驱动容忍了这一用法，分不出驱动的对错，它的结果不作为驱动合规与否的依据。

## 开发板上的检查

`-x12` 一组离屏 64×64、读回比对，不开窗口，没有可见画面。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。

1. 以 `11_0` 等级运行 `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -x12`。能力行的 `RenderPassTier=1`、`render_passes_valid=1`；渲染通道八项中七项 `PASS`，`rpass_resolve_rect` 打 `SKIP a<n> reason=ProgrammableSamplePositionsTier=0`（本驱动 1006 固定回答 `ProgrammableSamplePositionsTier=0`，带源矩形的解析要层级不低于 1，调 `ResolveSubresourceRegion` 会移除设备）；整组末行 `RESULT pass=32 fail=0 exit=0`：开发板一次运行测两个硬件适配器，`RESULT` 是两个适配器的合计，每个适配器十六行 `PASS`、一行 `SKIP`，不是十七项全 `PASS`。十七项里每一项都有一行判定，建对象失败的也判 `FAIL` 并写出对象与返回值，末行 `fail=0` 才表示十七项都判过。`rpass_discard` 是 D3D12 不允许的用法，它的 `PASS` 只说明驱动容忍了这一用法。
2. 核对同一次运行的驱动日志：有 `pfnFillDDITable: filled render pass 0053 table` 一行；有 `pfnEnableExtendedFeature: ... Feature=10 Version=2: enabled` 与 `pfnEnableExtendedFeature: render pass feature (10) version 2 enabled on device ...`；`pfnGetCaps: Type=1006` 的摘要带 `RenderPassTier=1 ViewInstancingTier=1`。渲染通道八项各至少一行 `pfnBeginRenderPass: command list ...` 关键行，说明运行时把应用的调用交给了驱动。没有 `is not a graphics command list`、`there is no render pass to end`、`asks for a read-only ... binding` 一类原因行。
3. 记下运行时的调用次序：`pfnFillDDITable: filled render pass 0053 table` 与 `pfnEnableExtendedFeature: ... Feature=10 Version=2` 两行谁在前（见 [platform.md](platform.md) 的"运行时的调用次序"）。
4. 以 `RK_D3D12_RPASS=0` 再运行一次：`$env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_RPASS='0'; .\d3d12probe.exe -x12`。能力行的 `RenderPassTier=0`；渲染通道八项里七项 `PASS`（由运行时转换，`rpass_discard` 也在内），`rpass_resolve_rect` 同第 1 步 `SKIP`；七项的读回行、比较行与深度模板行和第 1 步相同；驱动日志里有 `caps switch: RK_D3D12_RPASS="0" turns render passes off: ...` 与 `pfnGetCaps: Type=1006 RenderPassTier=0: ...` 两行，没有 `pfnBeginRenderPass` 关键行。末行同第 1 步，`RESULT pass=32 fail=0 exit=0`。
5. 判读，按输出与日志原文对照下表：

| 现象 | 先查 |
|---|---|
| 建设备失败（`0x887A0020`），日志停在 1006 或扩展特性之后 | 表类型 20 有没有填、层级与扩展特性 10 是否同一判定；用第 4 步的开关对照 |
| `rpass_clear` 读回不是清除色 | 显式开通道的加载方式与清除值；整数格式的清除值位 |
| `rpass_ds` 模板平面被改 | 深度模板只挂深度一面是否生效，断开后重开是否仍按记下的面 |
| `rpass_resolve` 与参照不同 | 解析清单的深拷贝与次序；是否误开了谓词区间 |
| 第 4 步的七项里有一项与第 1 步的读回不同 | 第 4 步走的是普通路径：驱动收到的是设渲染目标、普通清除与 `ResolveSubresource`，不经过两个入口。先看这一项在第 1 步里依赖的显式通道行为（加载方式、清除值、只挂一面、解析清单），再看对应的普通路径（[渲染通道推断](../../render-targets/pass-inference/README.md)、[多重采样解析](../../render-targets/resolve/README.md)）在哪一步不同 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-25 | 30.0.1125.1200 | 开发板（两个适配器，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`）：`-x12` `RESULT pass=32 fail=0`，`rpass_resolve` `PASS`，`rpass_resolve_rect` `SKIP`（`ProgrammableSamplePositionsTier=0`）。`RK_D3D12_RPASS=0` 时 `render_pass_tier=0`，`rpass_*`（除 `rpass_resolve_rect`）都 `PASS`，`RESULT pass=32 fail=0`，驱动日志没有 `pfnBeginRenderPass` 行。读回按逐项结论判，没有逐像素比对。内核日志 E 行 0、页错误 0、超时复位 0，满足 |
| 2026-11-25 | 未生成驱动包 | 电脑（WARP 与硬件适配器，x64）：探针的十七项改为每一项都给出结果。建目标、建列表、建管线状态失败的分支汇到各项末尾的收尾判定，打一行 `FAIL` 并写出对象与返回值；子测试返回时一行判定都没有的，运行器打 `FAIL reason=no_result` 并计入 `fail`。`-x12 -warp` 的输出与改前逐行相同：十六行 `PASS`、`rpass_discard` 一行 `SKIP`，末行 `RESULT pass=16 fail=0 exit=0`。用不入库的临时实验版本在 WARP 上各运行一遍：把 `rpass_clear` 的目标格式改成无效值，建立行 `target_hr=0x80070057`，随后是 `TEST rpass_clear FAIL target stage=tex hr=0x80070057`，末行 `RESULT pass=15 fail=1 exit=1`；让 `rpass_clear_draw` 一进入就返回，打出 `TEST rpass_clear_draw FAIL reason=no_result`，末行相同。解析两项的判分同一次收紧为与黑色不同的像素数恰等于 2048 与 768：把管线状态换回单采样的临时实验版本上两行是 `TEST rpass_resolve FAIL drawn=512 want=2048` 与 `TEST rpass_resolve_rect FAIL drawn=0 want=768`。不带 `-warp` 运行 `-x12`，第一个适配器（NVIDIA GeForce RTX 4070 SUPER）前三项 `PASS` 之后进程崩在 `rpass_discard`，没有它的 `TEST` 行，也没有 `RESULT` 行；按"`rpass_discard` 的用法"一节，这一项的结果不作为驱动合规与否的依据。x64 与 ARM64 构建各 `warnings=0` |
| 2026-11-24 | 未生成驱动包 | 电脑（WARP，x64）：WARP 回答 `render_pass_tier=0`、`render_passes_valid=1`。探针不再把层级当作前提之后，`-x12 -warp` 的末行为 `RESULT pass=15 fail=0 exit=0`（当时 `opt_bundle` 还 `SKIP`；它订正之后的末行是 16，见[探针：图形的测试](../../testing/probe-graphics/testing.md)的验证记录）：渲染通道八项里七项 `PASS`，`rpass_discard` 为 `SKIP a1 reason=warp_rt_self_read`（见"`rpass_discard` 的用法"）。同一次改动订正了探针解析两项的管线状态：原先用单采样的管线状态画进 4 采样的目标（两份采样数不一致时绘制结果没有定义），WARP 上 `rpass_resolve` 的比较行是 `diff=0 drawn=512`（左半四边形应有 2048 个像素），`rpass_resolve_rect` 为 `diff=0 drawn=0`、判 `FAIL resolve output is empty`；改为按 4 采样建之后两行是 `drawn=2048` 与 `drawn=768`，与左半四边形的像素数相符。x64 与 ARM64 构建各 `warnings=0` |
| 2026-11-24 | 30.0.1124.1226 | 开发板（两个适配器，`RK_D3D12_LEVEL=11_0`）：能力行 `render_pass_tier=1`、`render_passes_valid=1`。`rpass_clear`、`rpass_clear_draw`、`rpass_preserve`、`rpass_discard`、`rpass_ds` 与 `rpass_suspend` 两个适配器都 `PASS`，`rpass_ds` 的 `depth_bad=0 stencil_bad=0`；`rpass_resolve` 建 4 采样纹理时设备被移除（`0x887A0020`），没有 `TEST` 行（当时的探针在建对象失败的分支上不判，这一项没有计入 `RESULT`；现在的探针在这种情况下打一行 `FAIL`，见上面两行），原因是[共享堆与资源](../../sharing/shared-resources/README.md)无法创建 4 采样纹理的既有缺陷，不在本模块；`rpass_resolve_rect` 两个适配器都 `SKIP reason=ProgrammableSamplePositionsTier=0`。同一次运行以 `RK_D3D12_RPASS=0` 再运行一遍：能力行 `render_pass_tier=0`，七项 `rpass_*` 被探针打了 `SKIP reason=render_pass_tier`（探针当时把层级当作前提，层级 0 的读回没有取到；跳过条件已按 [platform.md](platform.md) 订正）。层级 0 的读回、`rpass_resolve` 在显式通道下的读回留待下一轮开发板 |
