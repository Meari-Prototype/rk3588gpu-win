# 顶点输入的测试

上级：[顶点输入](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-GSH-INPUT` | `d3d12_element_layout_test` | `d3d12_element_layout.c`、`d3d12_vertex_input_vk.c` 与 `d3d12_pipeline_area.c` |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\g-d12-x64
```

通过时末行是：

```
d3d12_element_layout_test: PASS (0 checks failed)
```

退出码非 0 表示失败。整档结束后逐条打印各测试程序的末行，`d3d12` 套件里本条为 `D12-GSH-INPUT ... OK`。

## 设备与输入

用例不经模拟运行时的适配器与设备创建路径，只取它的核心层回调表。设备对象在用例里就地构造，只填输入布局模块读的两项：运行时设备句柄与核心层回调表（取自 `d3d12_fake_rt.c`）。模拟的运行时的 `pfnSetErrorCb` 把每次收到的错误码按次序记下，用例核对拒绝的码。

私有内存由用例自备：两块 4 KiB、16 字节对齐的静态缓冲，按大小函数的回答交给建立入口。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

元素表与输入签名有两处来源：

- 开发板实测：运行时内部图形管线在 `11_0` 与核心级都传 `hElementLayout=NULL`；`-draw` 组在开发板上交来的三份布局与签名按原样输入单测——`draw_tri` 的两元素（槽 0、偏移 0 与 12、格式 6 与 16、寄存器 0 与 1）配两条用户语义的签名，`draw_sysval` 的一元素配三条签名（两条系统值在各自的寄存器），`draw_inst` 的按实例元素（槽 1、分类 1、步进率 1）；`-input` 组 `input_unused` 在开发板上由运行时剔除中间未读取元素后交来的两元素布局（槽 0、偏移 0 与非连续显式偏移 24、格式 16 与 42、寄存器 0 与 1）配三条签名（两条用户语义加 `SystemValue=6`）按原样输入翻译单测；`input_unbnd_vs` 在开发板上交来的两元素布局（槽 0 与槽 2、偏移均为 0、格式均为 6、分类均为 0、步进率均为 0、寄存器 0 与 1）按原样输入绘制单测；`input_oob` 在开发板上交来的单元素布局（槽 1、偏移 0、格式 6、分类 0、步进率 0、寄存器 0）、两条输入签名（寄存器 0 用户条目与寄存器 1 的 `SystemValue=6`）及视图 `SizeInBytes=24, StrideInBytes=12`、`DrawInstanced(4, 1, 0, 0)` 按原样输入绘制单测与真后端单测。
- 构造取值：SDK 头 `d3d12.h` 与 WDK 头 `d3d12umddi.h` 的枚举与结构。未被读取元素的 `InputRegister` 按运行时可能交来的三种取值各输入一遍（不在签名里的寄存器号、32 与 `0xffffffff`）；格式输入 `R32G32B32A32_TYPELESS`、表外的 `DXGI_FORMAT_UNKNOWN`（0）、`B8G8R8X8_UNORM` 与 47 个允许取值。

## 用例

| 用例 | 输入 | 核对 |
|---|---|---|
| 对照 DDI | 元素结构与建立参数结构各按 WDK 头写一份镜像；两张枚举的取值；按区填表用一张全零的 0109 设备核心表 | 整体大小与每个字段的偏移；分类取值 0 与 1；`D3D12_APPEND_ALIGNED_ELEMENT` 为 `0xffffffff`；槽位与元素上限 32；三个入口赋给 DDI 的函数指针类型；输入布局三项换成实现，着色器、三种状态对象与输入布局合计二十项，几何、外壳、域的入口仍为空 |
| 一个元素的对象 | 槽位 0、偏移 0、`R32G32B32_FLOAT`、按顶点、步进率 0、寄存器 0 | 私有内存等于大小函数的回答且是 4 的倍数；元素表复制进对象（改写运行时的表后副本不变）；建成行写出元素数 1、槽位掩码 `0x00000001` 与元素的六个字段；存活输入布局 0→1→0；空布局（元素数 0、表为空）建成后 `count` 为 0、`elements` 为空 |
| 多元素与追加对齐 | 12 字节的 `R32G32B32_FLOAT`，追加 1 字节的 `R8_UNORM`，再追加 4 字节的 `R32_FLOAT`；另一组显式偏移 8、0 之后追加 | 追加偏移 12 与 16（按 min(4, 字节数) 取整）；步进字节数 20；显式偏移按原值（4 与 8）；显式偏移回退后追加的偏移取前一元素终点 4，步进字节数仍取最大终点 12 |
| 两个输入槽 | 槽位 0 的 `R32G32B32_FLOAT` 与槽位 1 的 `R32G32_FLOAT`，寄存器 0 与 1 | 两条绑定 12 与 8 字节，各一条属性，次序按槽位号 |
| 按实例的步进率 | 槽位 1 按实例，步进率 1、3、0、4，另加实现不报按实例步进率的两次 | 步进率 1 不写 divisor 条目；3 与 0 各一条，divisor 等于步进率；0 在实现不报零 divisor 时拒绝；4 写一条；实现不报按实例步进率时步进率 1 建成、2 拒绝 |
| 格式没有元素字节数 | `R32G32B32A32_TYPELESS`、`DXGI_FORMAT_UNKNOWN`（0），被读取与未被读取的元素各一次 | 拒绝、`unsupported` 为假，原因写出元素序号与 DXGI 格式、句中有 "no element byte count"（原因键 `element format size`）；未被读取的元素同样拒绝 |
| 开发板实测的布局与签名 | `draw_tri` 的两元素（槽 0、偏移 0 与 12、格式 6 与 16、寄存器 0 与 1）配两条用户语义签名；`draw_sysval` 的一元素配三条签名（两条系统值在各自的寄存器）；`input_unused` 运行时剔除中间未读取元素后交来的两元素（槽 0、偏移 0 与 24、格式 16 与 42、寄存器 0 与 1）配三条签名（含 `SV_VertexID`） | 绑定、属性与 divisor 逐项核对；`input_unused` 翻译出偏移 0 与 24 的两条属性、绑定步长 28 且无 `the element is ignored` 日志；系统值条目不产生属性、不计入读 0 与零绑定 |
| 未被读取的元素 | 中间元素寄存器 5 不在签名里；`InputRegister` 取 32 与 `0xffffffff` 且独占槽 3；签名先列系统值条目再列同寄存器的用户条目，另一元素指向只有系统值的寄存器 | 属性只含被读取的元素（中间元素被跳过后位置号 1 的偏移是 16）；只有被读取槽位的绑定（独占槽 3 的元素不产生槽 3 的绑定）；每种取值一行 `the element is ignored` 原因；追加偏移与步进字节数计入未被读取的元素 |
| 顶点取数格式 | `B8G8R8X8_UNORM` 追加、`R32_FLOAT` 追加；能力掩码：被读取元素的位为 0、未被读取元素的位为 0、未被读取元素格式为 0 | 88 的属性格式是取数格式 `B8G8R8_UNORM` 换出的 `VkFormat`（30）、两个偏移是 0 与 4；被读取元素位为 0 拒绝且 `unsupported` 为真、原因含 `D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER`；未被读取元素位为 0 仍然建出；未被读取元素格式为 0 按元素字节数拒绝且 `unsupported` 为假 |
| 缺元素的输入与零绑定 | 一个元素配两条用户语义签名；没有元素表而签名有两条用户语义（分量类型 `UINT32`、`SINT32`、`FLOAT32` 各一遍）；能力按 16 个绑定构造且 16 个槽都被占；元素占槽 0 与 2；零绑定取到槽 31；没有元素表也没有签名（开发板实测的内部图形管线）；签名两项中一项是系统值 | 缺元素项计入 `zero_filled_inputs` 并挂到零绑定：属性按分量类型取 `VK_FORMAT_R32G32B32A32_UINT`、`_SINT`、`_SFLOAT`（107、108、109）、偏移 0，零绑定一条步长 0、按顶点的绑定；槽全占时不挂、写一行 `zero binding` 原因；零绑定槽号为 1 与 31；没有元素表也没有签名时输出三组空数组、`zero_binding` 为无、不写行；系统值不计入 |
| 建成行的零绑定 | 有缺元素输入与没有缺元素输入的管线状态各建一份 | 建成行的顶点输入一段分别写出 `zero-binding=1` 与 `zero-binding=none` |
| 位置号取顶点变体键 | 元素寄存器 3，签名寄存器 3；键里的位置号改成 4；键里没有这一寄存器 | 属性位置号 3；键里为 4 时取 4；键里没有时取寄存器号 3 |
| 没法复制的参数 | 元素数 33；元素表为空而元素数 2；参数为空 | 建立入口经 `pfnSetErrorCb` 返回 `E_INVALIDARG`，原因写出元素数；私有内存的每个字节保持原值（未写入）；存活计数不变；元素数 33 与参数为空时大小入口返回 0 |
| 元素取值不合法 | 槽位 32；分类 2；按顶点而步进率 1；同槽位分类与步进率不一致；显式偏移加 16 字节回绕；追加偏移回绕 | 建立入口照样建成、不报告错误，元素表副本与输入相同；同一张表交给 `d3d12_element_layout_validate` 得到原因（字段与原值） |
| 库引用 | `LibraryReference.hLibrary` 非空、`PipelineIndex=7` | 建成、不报告错误；`d3d12_element_layout_get_info` 交出的 `library` 是原值（图形管线状态回 `E_NOTIMPL`） |
| 实现能力的上限 | 能力按 v9 以前的 16 构造：17 个元素；槽位 16；步进字节数 8 的限制；两个元素落同一位置号；结果结构为空；能力为空 | 前四项按 `design.md` 的上限拒绝（前三项的 `unsupported` 为真，同位置号的为假）；结果结构为空返回字面量 `"output=NULL"`；能力为空拒绝 |
| 32 个槽与 32 个属性 | 图形管线状态的单测：32 个元素、槽 0～31；槽 32；两元素布局放在槽 30 与 31（能力取假后端的缺省值，即 PanVK v10 的 32） | 32 个元素翻成 32 条绑定与 32 条属性，绑定号即槽号；槽 32 由合法性规则拒绝，原因写出槽号与上限；两元素布局整条管线建成，绑定号 30 与 31 |
| 格式判定与能力回答同源（`d3d12_pipeline_gfx_test`） | 假后端缓冲特性含 `VERTEX_BUFFER` 时对 47 个允许格式各建一份单元素管线状态，另对 29、65、67（允许表外）与 68、70（0 字节）各建一份；缓冲特性不含 `VERTEX_BUFFER` 时 47 个各建一份；同一组格式经 `d3d12_format_check_support` 回答的 `VERTEX_BUFFER` 位与建成与否逐个比对 | 47 个允许格式都返回 `S_OK`；29、65、67 返回 `E_NOTIMPL` 且各有一行原因；68、70 返回 `E_INVALIDARG`；无特性时 47 个全 `E_NOTIMPL`；一致性断言写成循环，失败时打印格式取值 |
| 零绑定、未绑定槽与越界视图的绘制（`d3d12_cmd_draw_test`） | 缺元素输入的管线状态、应用在槽 1 绑了缓冲；开发板实测的 `input_unbnd_vs` 两元素布局（槽 0 与槽 2、格式 6、偏移 0）与槽 2 大偏移（`AlignedByteOffset=8192`）管线状态，按未绑、绑上与再解绑槽 2 各画一次；开发板实测的 `input_oob` 单元素布局（槽 1、格式 6、偏移 0）配两条签名，分别按 `SizeInBytes=48` 与越界的 `SizeInBytes=24`（`StrideInBytes=12`）录制 `DrawInstanced(4, 1, 0, 0)`；整数属性落在未绑定槽；后端替换失败、建设备全零缓冲分配失败与绘制时设备缺失全零缓冲 | 零绑定与未绑定槽一律绑 64 字节设备级全零顶点缓冲（偏移 0、大小 64、步长 0），没有未绑定槽且无零绑定的绘制序列与改前逐条相同；越界绘制的后端调用序列与正常绑定非越界绘制逐条完全一致（不调用 `cmd_set_vertex_attribute_formats`，槽 1 原样绑定真实应用缓冲、`size=24`、`stride=12`）；未绑定槽的属性在设图形状态之后、绑顶点缓冲之前经 `cmd_set_vertex_attribute_formats` 换成取零格式且偏移置 0（`mask=0x2`、格式 109、偏移 0，整数属性 107），绑上后恢复原格式与原偏移（8192），记账相同不再交；三类失败各写一行原因并按失败处理 |
| PanVK 入口与真后端录制（`d3d12_panvk_api_test_c`、`d3d12_panvk_api_test_cpp`、`d3d12_panvk_device_test`） | 全零顶点缓冲建拆入口与改写属性格式偏移入口的函数指针核对；真后端在两槽布局（槽 2 原偏移 4096）上录未绑定槽与重绑两次绘制；真后端按开发板实测 `input_oob` 布局与签名在槽 1 绑定 `SizeInBytes=24, StrideInBytes=12` 并录制 `DrawInstanced(4, 1, 0, 0)`；真实 PanVK v10 物理与逻辑设备上查询四个 4444 格式及 `B5G6R5_UNORM`、`B5G5R5A1_UNORM` 的特性，并经 D3D12 入口查询能力与建立单元素图形管线 | 三个入口符号解析通过；未绑定槽时读回动态顶点输入格式 109、偏移 0、步长 0，且 `cmdbuf->state.gfx.vb.bufs[2]` 的 `address != 0`、`size == 64`（不生成 `NULL_DESCRIPTOR`），重绑后恢复原格式、偏移 4096 与真实缓冲地址；越界绘制录制不断言、不崩溃，读回 `cmdbuf->state.gfx.vb.bufs[1]` 的 `address != 0`、`size == 24`（未绑全零缓冲），动态属性 `attributes[0].format == VK_FORMAT_R32G32B32_SFLOAT`、步长 12，v10 物理设备报告 `robustBufferAccess` 为真、`robustBufferAccess2` 为假，内部逻辑设备 `nullDescriptor` 为真、`robustBufferAccess2` 为假；v10 真设备上四个 4444 格式保持采样与渲染目标特性但缓冲特性不含 `VERTEX_BUFFER`，`B4G4R4A4_UNORM`（115）经 `pfnCheckFormatSupport` 无 `VERTEX_BUFFER` 位且 `pfnCreatePipelineState` 返回 `E_NOTIMPL` 并写入原因行，`B5G6R5_UNORM`（85）与 `B5G5R5A1_UNORM`（86）含 `VERTEX_BUFFER` 位且图形管线成功建立 |
| 计数与销毁 | 两个对象依次建、拆；未建成的对象（私有内存保持原值）；空句柄 | 存活输入布局 0→2→1→0；未建成的对象与空句柄只写原因，不改计数 |

## 对照 DDI

用例把三个入口赋给 DDI 的函数指针类型（`PFND3D12DDI_CALCPRIVATEELEMENTLAYOUTSIZE_0010`、`PFND3D12DDI_CREATEELEMENTLAYOUT_0010`、`PFND3D12DDI_DESTROYELEMENTLAYOUT`），赋值在编译期核对类型。两个参数结构各按 WDK 头写一份镜像结构，核对整体大小与每个字段的偏移；另核对分类枚举的两个取值、`D3D12_APPEND_ALIGNED_ELEMENT`、`D3D12_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT`、`D3D12_VS_INPUT_REGISTER_COUNT` 与变体键的 32 项上限。按区填表用一张全零的设备核心表核对输入布局三项的取值。

## 探针

取数与读出值的端到端核对归 `d3d12probe` 的 `-input` 组：基值与步进率四项、必需 44 项与可选 3 项及禁止 3 项格式的能力位核对与支持格式的取数、追加与显式偏移、未读取的元素、缺元素的输入、未绑定的槽与越界取数（[探针：图形](../../testing/probe-graphics/README.md)）。WARP 上十项全过；开发板上 Mali v10 对 `B4G4R4A4_UNORM` 回答 `ia_vertex=0` 并跳过建管线与绘制，其余 46 个允许格式建立管线并核对取数，`input_oob` 界内顶点核对完整四分量期望，越界顶点核对非缺失前三分量为 0 并通过 `oob_a` 记录第四分量观察值（Mali v10 为 `0x00000000`），判据见探针文档的 [testing.md](../../testing/probe-graphics/testing.md)。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_element_layout.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_vertex_input_vk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_area.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_device.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_element_layout_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 输入布局对象与顶点输入接入：三个设备核心表项把元素表复制进对象，不合法描述返回 `E_INVALIDARG`、库引用返回 `E_NOTIMPL`；`d3d12_vertex_input_translate` 把元素表翻成绑定、属性与 divisor 三组数组，位置号按顶点变体键的输入表取，签名缺元素读出 0。x64 单测 211 OK、0 fail、1 skip，`d3d12` 套件 62 条，新增 `D12-GSH-INPUT` 一条；ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,717,120 字节，仍只导出 `OpenAdapter12`；`-device`、`-pso`、`-compute` 三组 WARP 探针的末行与改动前相同，规范化后逐行相同。改动的编译单元按原命令加 `/WX` 另编，两个架构各退出码 0、`warning:` 0 行。 |
| 2026-11-22 | —（未上板） | 未被读取的元素忽略、缺元素的输入挂零绑定、未绑定槽的格式替换与顶点缓冲格式判定同源：`d3d12_element_layout_test`、`d3d12_pipeline_gfx_test`、`d3d12_cmd_draw_test`、`d3d12_format_test`、`d3d12_format_support_test` 与两个 PanVK api 测试全过；改动的驱动源文件在 x64 与 ARM64 构建目录上按原命令加 `/WX` 另编，退出码 0、`warning:` 0 行；`-input` 组在 WARP 上十项全过（`RESULT pass=10 fail=0 exit=0`），`-draw` 组二十项不变。行为待开发板核对：运行时对未被读取元素交来的 `InputRegister` 取值、`input_formats` 在硬件上的取数偏差。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
