# Bundle 的测试

本文件写 Bundle 在电脑上的单测、上板时要核对的项与验证记录。命令包与重放的规则见 [design.md](design.md)，表项与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里 `d3d12_cmd_bundle_test`、`d3d12_cmd_list_test`、`d3d12_cmd_rules_test` 与 `d3d12_ddi_tables_test` 四个程序的行 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告（构建档不开 `/WX`，按 `ninja -t commands` 取原命令加 `/W4 /WX` 另编改动的单元） |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` 之后运行 `d3d12probe.exe -draw -warp` | 末行 `RESULT pass=<值> fail=0 exit=0`，且有一行 `TEST draw_bundle_create PASS` 与一行 `TEST draw_bundle PASS` |

`d3d12_cmd_bundle_test`（`src/panfrost/d3d12/tests/d3d12_cmd_bundle_test.c`）经真命令列表表调录制入口，设备、池、录制器与列表用假后端与假运行时建出；`d3d12_cmd_list_test`（`tests/d3d12_cmd_list_test.c`）覆盖 Bundle 列表的建立、复位、关闭与销毁四行；`d3d12_cmd_rules_test`（`tests/d3d12_cmd_rules_test.c`）覆盖 `Type` 收 1；`d3d12_ddi_tables_test`（`tests/d3d12_ddi_tables_test.c`）覆盖命令列表表下标 15 指向本模块的重放入口。

| 分组 | 覆盖的内容 |
|---|---|
| 建列表（用例 1） | `Type` 为 1 收下，列表状态是已建，没有取命令缓冲（假后端的命令调用计数不变）；复位进入录制、包的已用长度为零、块数为 0、池的已用计数与录制中的列表都为空；关闭进入已关闭、`closed=1`、包的块保留；销毁写一行建的块数与释放的块数 |
| 追加与遍历（用例 2、3） | 1000 个大小不等的包与一个比一块大的包：包数、块数大于 2、逐包的次序与类型、长度按 8 字节向上取整、参数逐字节相同；关闭与复位之后块数不变、包数清零；再追加 3 个包的遍历只得到这 3 个 |
| 出错态（用例 4） | 录制中报一次后端失败：列表与 Bundle 都进入出错态，追加被拒并写原因；出错态关闭进入已关闭、`closed=0`；之后复位可以重新追加，遍历只得到新录的包；销毁时建的块数等于释放的块数 |
| 追加的拒绝（用例 5） | 已建（没有复位）时按已关闭对待、不能追加；长度非 0 而没有参数被拒；长度 0 的包收下；空指针的查询与遍历返回 0 与假；重复销毁是空操作 |
| 录制（用例 6） | 单测设想的六次调用（设管线状态、设图形根签名、4 个根常量、三角形列表、2 个顶点缓冲视图、一次绘制；不是探针的调用：探针在 Bundle 里只录 4 次，另 2 个包由运行时录）录成六个命令包，类型与次序、每个参数逐字段核对；改调用方的数组不影响命令包；派发与间接执行各一个包、参数逐字节相同；不允许的四个入口（设渲染目标、设视口、设裁剪框、清渲染目标）不录包，各写一行原因 |
| 重放（用例 7） | 同一个 Bundle 在一张直接列表上执行两次，两次的后端调用次序与直接做两遍相同（Bundle 的 6 个包按探针实收的 4 次调用加运行时录的 2 个包录，直接列表把同样的 6 次调用做两遍；根签名与根常量由调用方先设、Bundle 继承）；另一张直接列表执行同一个 Bundle，次序与第一次相同，Bundle 的包数不变；Bundle 设管线状态、拓扑与绘制时沿用调用方的根签名与根常量（换成与管线状态不符的根签名时绘制被拒，换回同一份时仍然绘制并上传调用方的四个双字）；Bundle 设了新管线状态时执行之后调用方的管线状态是新的那一份；Bundle 里录一个绘制签名、不带计数的间接执行，重放后录到同一次的间接绘制；在 Bundle 上执行、执行还在录制中的 Bundle 都写一行原因、不重放；Bundle 的堆与调用方不同时写原因、跳过这一条 |
| 包长回绕（用例 8） | 参数长度接近 4 GiB 时追加被拒、写原因，包数与块数都不变，遍历只得到前面那个包 |
| 三个动态状态的命令包（用例 12） | Bundle 里录设管线状态、两面参考值 (1, 2)、深度偏移 (5.0, 0, 0)、条带切断 0xFFFF、三角形带与一次带索引绘制，六个包、后端没有收到录制调用；重放的那次绘制收到三项（参考值 1/2、深度偏移开关开值 5.0、图元重启开）；执行之后三项留在调用方，再画一次不重发 |
| 开发板实测的序列（用例 13） | Bundle 是 [设缺省初始管线状态，拓扑未定义，深度偏移 (-1000, 0, 0)]，三个包的类型与次序；调用方按实测的次序设状态、执行、绘制：执行之后调用方的管线状态是缺省初始的那一份、拓扑未定义、深度偏移记为设过；绘制按"拓扑未设"跳过，后端没有绘制调用；再设管线状态并设拓扑后绘制，深度偏移回到管线状态的值（全 0、开关关） |
| 三个动态状态带出到调用方（用例 14） | Bundle 只设管线状态与三项、不绘制：执行后调用方做带索引绘制，后端收到三项；再画不重发；再设管线状态后深度偏移（全 0、开关关）与图元重启（关）按管线状态取，参考值不变。逐值各录进一个 Bundle 执行一遍：条带切断 0、1、2、3、`0xFFFFFFFF`（16 位索引的三角形带上只有 1 打开重启，2 与两个表外值关重启并写"不符"的原因，表外值另写一次原因）；两面参考值 (0, 0)、(1, 2)、(7, 255)、(256, 257)、(`0xFFFFFFFF`, `0x80000000`)；深度偏移 (0, 0, 0)、(-1000, 0, 0)、(1.5, 0.25, 2)、(0, 0.5, 0)、(NaN, 0, 0)、(负无穷, 正无穷, 0)，开关按常数项或斜率项非 0 |
| 探针 `opt_bundle` 现行的序列（用例 15） | Bundle 里先是运行时录的设初始管线状态与拓扑未定义两个包，再是应用录的设管线状态、三角形列表、顶点缓冲、深度偏移 (-1000, 0, 0) 与一次绘制，七个包；包内那次绘制带上深度偏移（应用的设管线状态覆盖初始的那一份）；执行后调用方不再设任何状态再画一次，同样画出，深度偏移与拓扑都不重发 |
| 视图实例掩码（用例 16） | 调用方掩码 `0x3`，Bundle 设管线状态与拓扑并绘制、不设掩码：里面那次绘制选不出视图、跳过，执行之后调用方的掩码是 `0`，调用方不再设掩码再画也跳过。调用方设 `0x1` 之后执行设了 `0x2` 的 Bundle：里面那次绘制按 `0x2`（变体下标 1），执行之后调用方是 `0x2`，调用方随后再画仍是 `0x2`（通道不重开）。Bundle 里设的掩码 `0`、`0x1`、`0x80000000`、`0xFFFFFFFF` 原样存进调用方，有效层掩码依次是 0、`0x1`、0、`0x3` |

输入说明：`Type`、`QueueFlags`、四个值一类的取值按 SDK 头文件的边界值输入。开发板实测的命令包内容见"验证记录"：运行时在每张 Bundle 开头都录 2 个包（设初始管线状态与拓扑未定义），`bundle close` 的包数 = 应用录的次数 + 2——探针 `draw_bundle` 在 Bundle 里录 4 次，`6 packets`；`opt_bundle` 的 Bundle 只录一次 `RSSetDepthBias`，`3 packets`（规律与四处开发板实测见 [design.md](design.md) 的"继承规则"）。假运行时不录这两个包，用例 7、13、15 按开发板实测的原样把它们录进 Bundle；那一份初始管线状态按实测的取值建出（只有顶点段、没有输入、没有像素着色器、没有输入布局与渲染目标、空根签名；光栅化开裁剪；深度模板状态两面都是 KEEP、KEEP、KEEP、ALWAYS）。`draw_bundle_create` 的 `stage=alloc hr=0x00000000`、`stage=list hr=0x887a0005`（驱动对 `Type=1` 返回 `E_NOTIMPL`）是收下 `Type=1` 之前的开发板实测，此后已收下 `Type=1`。重放的用例不建渲染目标与描述符：被测的是重放之后调用方的状态与交给后端的调用。

## 上板核对

1. 探针 `d3d12probe.exe -draw`（设 `RK_D3D12_LEVEL=11_0`）的 `draw_bundle_create`：建 Bundle 分配器与列表、录设管线状态与拓扑与顶点缓冲与一次绘制、关闭，各步打印 `hr`。判定与 WARP 相同：分配器、列表与关闭三步都成功为 `PASS`，任何一步失败为 `FAIL`；判定行是 `TEST draw_bundle_create PASS`。详细开关下每个入口第一次调用的参数行与应用设进的一致。
2. 同一组的 `draw_bundle`：同一个 Bundle 在一张直接列表上执行两次，目标分成两半各画一次；判据是两个半边都按期望图案绘制，判定行是 `TEST draw_bundle PASS`。建 Bundle 分配器或列表失败时写 `SKIP reason=bundle_create hr=… alloc_hr=… list_hr=…`，关闭失败按 `FAIL reason=bundle_close` 记。
3. 用户态驱动日志（详细开关）：`bundle create`、`bundle set pool`、`bundle reset`、`bundle close`、`bundle destroy` 五行齐全，次序与运行时对 Bundle 的调用次序一致；`bundle set pool` 一行写出运行时是否为 Bundle 分配器设了目标池。每次执行有一行 `pfnExecuteBundle: command list <地址>: bundle <地址>: <值> packets replayed; the primitive topology is <set|undefined> and the view instance mask is 0x<值>`（只在详细档），重放的包数等于 `bundle close` 行的包数。重放没有拒绝行。
4. 内核日志 E 级 0、页错误 0、超时恢复 0。
5. 探针 `d3d12probe.exe -x12` 的 `opt_bundle`（Bundle 里设管线状态、拓扑、顶点缓冲与 `RSSetDepthBias` 并画一次，调用方执行之后不再设状态再画一次）：`bundle close` 行应是 `7 packets`（应用的 5 次调用加运行时在开头录的 2 个包）；重放时调用方依次有设初始管线状态（缺省的那一份）、`topology 0, set=0`、应用的设管线状态、`topology 4, set=1`、顶点缓冲、深度偏移六行，随后两次绘制，没有 `no topology is set` 一行；判定行是 `TEST opt_bundle PASS`。按这一做法的结果尚未上板。
6. Bundle 不继承视图实例掩码、没设掩码的 Bundle 执行之后调用方的掩码留在 0：开发板上还没有判据，探针没有对应的项。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-25 | 未生成驱动包 | 电脑（x64）：包数的规律是运行时在每张 Bundle 开头都录 2 个包（设初始管线状态与拓扑未定义），`bundle close` 的包数 = 应用录的次数 + 2（`r-draw-umd.log` 4→6、`r-indir-umd.log` 与 `r-pred-umd.log` 5→7、`x1-x12-umd.log` 1→3）。单测按此录：用例 7 的 Bundle 是探针实收的 4 次调用加运行时的 2 个包共 6 个，直接列表把同样的 6 次调用做两遍；用例 15 是 7 个；末行 `d3d12_cmd_bundle_test: ok`。缺省初始管线状态的两份状态对象按日志建（光栅化 `ScissorEnable` 为 1，深度模板两面都是 KEEP、KEEP、KEEP、ALWAYS）；`pfnExecuteBundle` 的详细档一行写重放之后调用方的状态（拓扑 set/undefined 与掩码）。`-x12` 的 `opt_bundle` 上板预期 `bundle close` 行是 `7 packets`，重放先出运行时录的两行（设初始管线状态、拓扑 0）再出应用的四行 |
| 2026-11-24 | 未生成驱动包 | 电脑（x64 与 ARM64）：驱动改为 Bundle 没设视图实例掩码时调用方留在 0，`pfnExecuteBundle` 在详细档写一行。`d3d12_cmd_bundle_test` 补了上面分组的用例 12～16，并把三个现有用例的 Bundle 包首加设管线状态，末行 `d3d12_cmd_bundle_test: ok`；把驱动换回改之前的版本时视图实例掩码的用例有 4 处不符（执行之后调用方的掩码回到 `0x3`，调用方接着画没有跳过），改后 0 处。x64 与 ARM64 整档的退出码都是 0，改动的文件 0 警告，两档的 `rk3588gpu_umd12.dll` 都重新链接并含新加的那一行。掩码的规则另在本机实测（探针的临时实验版本，不入库；全文在 `bundle-exp-mask-warp-v2.txt`～`v4.txt` 与 `bundle-exp-mask-hw-v2.txt`～`v4.txt`）：调用方设掩码 `0x3` 之后执行设了管线状态与拓扑的 Bundle。WARP：Bundle 里那次绘制两层都画（继承了调用方的掩码），不设掩码的 Bundle 执行之后调用方的掩码仍是 `0x3`，设了 `0x2` 之后是 `0x2`。NVIDIA GeForce RTX 4070 SUPER 的三个 LUID：不设掩码时 Bundle 里那次绘制不出图，执行之后调用方再画也不出图；设了 `0x2` 时 Bundle 里那次绘制与调用方随后的绘制都只画第 1 层。Intel UHD Graphics 770：不设掩码时两次绘制都不出图；设了 `0x2` 时两次绘制都只画第 0 层，与本驱动按第 1 层的取值不同，原因未查。DDI 头文件与 WDK 文档对 `pfnSetViewInstanceMask` 在 Bundle 上的行为没有说明；vkd3d-proton 的 Bundle 执行前后不处理掩码，命令包继承调用方的掩码。开发板上这一条还没有判据 |
| 2026-11-24 | 30.0.1124.1226 | 开发板（arm64，两个 GPU 适配器，探针 `-x12`）：`opt_bundle` 两个适配器都是 `FAIL layer=0 judged=4096 mismatch=4096`，设备未移除。驱动日志（详细档，第一个适配器）：`bundle close: list 0000026E2D7290E0: 3 packets, 1 blocks, closed=1`，应用只录了一次 `RSSetDepthBias`；重放到调用方的三条依次是 `pfnSetPipelineState: command list 0000026E2D80D930: pipeline state 0000026E2D6741F0`、`pfnIaSetTopology: command list 0000026E2D80D930: topology 0, set=0`、`pfnRSSetDepthBias: command list 0000026E2D80D930: depth bias stored: constant -1000, clamp 0, slope 0`，随后是 `pfnDrawInstanced: command list 0000026E2D80D930: no topology is set (pfnIaSetTopology), the draw is skipped`。前两个包是运行时录的（见 [design.md](design.md) 的"继承规则"）：探针按"Bundle 继承调用方的管线状态与拓扑"写的期望不符合规范，驱动照办重放、跳过拓扑未设的绘制是对的。探针已改为在 Bundle 里设管线状态、拓扑、顶点缓冲与深度偏移并画一次，调用方执行之后不再设状态再画一次；电脑上 WARP 两张目标都整张着色，末行 `RESULT pass=16 fail=0 exit=0`。旧探针在 WARP 上移除设备的原因也查明：执行 Bundle 之后拓扑是未定义，随后的那次绘制使 WARP 在 `ExecuteCommandLists` 时移除设备（`0x887A0005`），与 0099 入口无关。九个变体的对照：执行之后不画不移除；空的 Bundle、只录 `OMSetBlendFactor` 的 Bundle 与只录 `RSSetDepthBias` 的 Bundle 一样移除；执行之后只重设拓扑不移除，只重设管线状态仍移除；Bundle 里先设管线状态再设深度偏移、执行后补拓扑再画，画出且不移除。改后的探针在开发板上的结果待下一轮 |
| 2026-11-17 | 30.0.1117.1631 | 开发板（arm64，两个 GPU 适配器）：`draw_bundle_create` 的 `stage=alloc hr=0x00000000`、`stage=list hr=0x887a0005`，驱动对 `Type=1` 返回 `E_NOTIMPL`，运行时随即移除设备；`draw_bundle` 为 `SKIP reason=bundle_create hr=0x887a0005 alloc_hr=0x00000000 list_hr=0x887a0005`。`draw_bundle_create` 当时只在 WARP 上判定，开发板上不计入 `RESULT` |
| 2026-11-18 | 30.0.1118.242 | 开发板（arm64，两个 GPU 适配器）：`draw_bundle_create`、`draw_bundle` 都是两遍 `PASS`。详细档每个适配器一组五行，次序是建立、设池、复位、关闭、销毁，第一个适配器的原文：`bundle create: list 00000247146C54D0, queue flags 0x7, flags 0x0, node mask 0x1, id 15, created, no command buffer`；`bundle set pool: list 00000247146C54D0, recorder 00000247146FA950, pool 00000247141F10F0`；`bundle reset: list 00000247146C54D0: packets 0, blocks 0 kept, recording, command list QueueFlags=0x7`；`bundle close: list 00000247146C54D0: 6 packets, 1 blocks, closed=1`；`bundle destroy: list 00000247146C54D0, 1 blocks created, 1 blocks released`。没有重放拒绝行，内核日志 E 级 0；`-compute`、`-pso`、`-gsh` 末行与 30.0.1118.228 相同 |
