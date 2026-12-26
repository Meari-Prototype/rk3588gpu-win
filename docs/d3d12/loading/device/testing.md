# 设备创建与销毁的测试

本文件写设备创建与销毁在电脑上的单测分组，以及开发板上要看的日志行。校验与流程见 [design.md](design.md)，日志行的格式见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-LOAD-DEV` 一行 `OK` |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |

- 单测直接调用 `d3d12_device_calc_private_size`、`d3d12_device_create` 与 `d3d12_device_destroy`，不建适配器、不经过模拟的运行时。私有内存、两张回调表与保留地址范围都由用例自备。
- 日志走输出钩子（`d3d12_log_set_sink`），不写日志文件。

## 单测的用例

`tests/d3d12_device_test.c`（`D12-LOAD-DEV`）按下面的分组核对。

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 私有内存大小 | `pArgs` 为空；开发板实测 `Interface=0xC0050`、`Version=0x6E0000`、`Flags=0`；`Flags` 取头文件的三个值与 `0xFFFFFFFF`；未报告的 `Interface`、`Version` 各一次 | 空参数回 0 并写错误行；其余都回设备对象的大小；版本不符只写一行取值，不拒绝 |
| 开发板实测入参 | 开发板实测的 `Interface`、`Version`、`Flags`，0 条保留范围 | 回 `S_OK`；运行时句柄、版本、标志、适配器标识、两张回调表的副本与条数都对；存活设备数为 1；建设备期间自备的回调一次也没有被调用 |
| 标志 | 头文件的三个已知值与 `0xFFFFFFFF`，逐个建设备 | 全部建出并记下；未知位写一行 `unknown flags`，同一个原因只写一行 |
| 保留地址范围 | 0、1、3 条；3 条而指针为空 | 0、1、3 条都建出，副本的起点与大小与原数组一致，每条写一行起点与大小；改动原数组不影响副本；3 条而指针为空回 `E_INVALIDARG` |
| 校验 | `pArgs`、`hDrvDevice.pDrvPrivate`、`pKTCallbacks`、`p12UMCallbacks_0062`、`pReserveRanges` 各为空一次；`Interface`、`Version` 各取一个未报告的版本 | 都回 `E_INVALIDARG`，每行写出对象、字段与取值；存活设备数不变 |
| 销毁 | 空句柄；正常建拆 | 空句柄写错误行；正常销毁后存活设备数为 0，行里带 `live=` |
| 按 GPU 号选架构函数表 | 后端交出 GPU 号 `0xa8670005`（开发板实测）、`0xcc800000`（v12）、`0xdd800000`（v13）、`0x74020000`（架构 7）、`0x07500000`（架构 5）、0；另有后端交不出 GPU 参数一次 | 前三个选到各自架构的表并写出选表行；其余回 `E_FAIL`，失败行写出 GPU 号与架构号，六步建成后按相反次序拆掉，存活设备数不变 |
| 核心层回调按档 | 0112 档传 0112 版回调表；0110 档传 0116 版的表；0111 档传 0112 版的表 | 0112 档记下 `create_native_fence_cb`、`open_native_fence_cb` 为空，建成行写 `corelayer callbacks 112`；0110、0111 档两项都为空（不读 0062 之后的尾项），建成行写 `corelayer callbacks 62`；建设备期间不调用回调 |
| PanVK 一侧的建拆次序 | 假后端记下每一步；两条保留地址范围 | 四步与两条范围的预留按次序建立（预留排在内部逻辑设备之后、绑定布局之前）、按相反次序拆除；两条范围按 64 KiB 取整后交给地址分配器；kmod 设备交进物理设备之后不再由设备对象持有；GPU 参数一行；销毁时五类未释放计数归零 |
| 预留范围先合并再预留 | 两条重叠的范围；一条落在地址堆外的范围 | 重叠的两条合并成一条，地址分配器只收到一次调用（`0x110000000`、`0x30000`），汇总行写 `2 requested, 1 after merging, 1 reserved`；堆外的一条不交给地址分配器，丢弃条数与第一条的原因各写一行。假后端缺省是首窗口径（退路口径照旧裁到首窗），不写 `data-window mode` 那一行 |
| 数据窗口径的预留范围（`case_reserve_merge` 的后一段） | 假后端 `d3d12_fake_backend_set_data_windows(true)`（`address_stats` 报 `data_window_size` 非 0）；首窗里一条 `0x110000000`+`0x10000`，首窗外相邻两条 `0x300000000`+`0x10000` 与 `0x300010000`+`0x20000` | 按整个地址空间合并成两条、原样交后端：`(0x110000000, 0x10000)` 与 `(0x300000000, 0x30000)`；写 `reserve ranges: 3 range(s) are rounded, sorted and merged over the whole GPU address space (data-window mode: the backend opens data windows of 0x0000000100000000 bytes at given addresses); the first-window GPU address heap is 0x0000000102000000 + 0x00000000fe000000`；没有丢弃行；汇总行 `3 requested, 2 after merging, 2 reserved` |
| 有一条预留占不住 | 换掉后端表 `address_reserve` 一项使它回假；一条保留地址范围 | 回 `E_INVALIDARG`；失败行写 `step 5 of 7 (reserved GPU address ranges)`，已建成的四步按相反次序拆掉、零顶点缓冲与绑定布局都没有建；范围一行与汇总行（`1 failed, return E_INVALIDARG`）各写一次；两个数组已释放；存活设备数不变 |
| 没有后端表 | 设备后端表为空 | 回 `E_FAIL` 并写一行原因，存活设备数不变 |
| 某一步失败 | 后端六步各注入一次失败 | 返回该步的 `HRESULT`；失败行写出步号、步名（共 7 步）、返回码与已建成的部分；逆操作按相反次序执行完毕（零顶点缓冲的逆操作在逻辑设备那一条里）；保留地址范围的副本已释放；五类未释放计数归零；存活设备数不变。注入零顶点缓冲或绑定布局那一步时两条范围已经交下去（预留排在它们之前） |
| 预留窗口盖住零顶点缓冲的地址 | 运行时要求留空的窗口盖住零顶点缓冲的首选地址；假后端的地址分配器把已被零顶点缓冲占住的窗口算作不空闲 | 建设备仍回 `S_OK`：预留先占住窗口，零顶点缓冲取到窗口之外的地址；次序反过来会在预留那一步回 `E_INVALIDARG` |
| 未释放计数 | 拆设备前留下未释放的对象 | 销毁行写出五类未释放计数，残留的条数出现在同一行 |
| 着色器模型 | 假后端的缺省能力；`long_vector`、`compute_derivative_group_linear`、`shader_int16` 各置假；能力一项回假；适配器没有硬件事实（`hw.valid=0`） | 缺省判到 6.9、没有不满足的条件，与适配器相同；三项置假分别判到 6.8、6.5、5.1 并写出条件名与"与适配器回答不同"一行；能力回假时按 6.0 处理并写原因；适配器没有硬件事实时适配器按 6.0 回答、设备仍判到 6.9，写一行不同并写出 `hw.valid=0`；都正常建出设备 |
| 视口号与层号、视图实例化 | 缺省；设备的 `shader_output_layer` 或 `multiview` 置假；几何着色器开关关闭；适配器是架构 12；适配器没有硬件事实 | 两侧一致时不写原因；不一致时各写一行设备一侧的字段与适配器的回答；都正常建出设备 |
| 逐项判定用的能力 | 缺省；设备的 `logic_op` 置假；设备报视口数 32 与 8；同一进程再建一台同样的设备 | 缺省不写原因；`logic_op` 置假时写一行字段、`adapter=1 device=0` 与运行时已经采用的等级 `11_1`；视口数 32 不写、8 写一行 `adapter=16 device=8`；同一项只写一次；都正常建出设备 |
| 已移除状态 | 新设备；置位一次与多次；认领报码三次；拆设备；同一块私有内存再建一台；后端 `device_lost` 为真；两个线程各置位 1000 次；`E_OUTOFMEMORY` 与移除码（开发板实测 `0x887A0006`，另取头文件的 `0x887A0005`、`0x88760870`） | 新设备为假；第一次置位回真并写一行 `first seen at`，之后回假、不写行；认领三次回真、假、假，没再报出的次数为 2；拆设备在关闭行之前写汇总行；再建的设备从 0 开始；`device_lost` 为真时查询回真；多线程只有一次回真、只写一行；`E_OUTOFMEMORY` 不置位，移除码置位并记下回调名；没有置位的设备拆时不写汇总行 |

- 输入说明：`pfnCalcPrivateDeviceSize` 的 `Flags=0` 与 `pfnCreateDevice` 的 `Interface=0xC0050`、`Version=0x6E0000`、`Flags=0` 是开发板实测值，按原样输入并在用例旁标注。头文件之外的取值按设计输入：`Flags` 取 `0xFFFFFFFF`，`Interface` 与 `Version` 各取一个未报告的版本。
- 回调表由用例自备：`D3DDDI_DEVICECALLBACKS` 的 `pfnAllocateCb` 与 `D3D12DDI_CORELAYER_DEVICECALLBACKS_0062` 的 `pfnSetErrorCb` 指向自备的函数，调用次数用于断言建设备期间没有回调。

## 模拟的运行时

`tests/d3d12_walk_test.c`（`D12-TEST-UNIT`）用[单测框架](../../testing/unit-harness/README.md)的模拟运行时从 `OpenAdapter12` 走到 `CloseAdapter`；上面的 `d3d12_device_test.c` 直接调三个函数，这一组经过适配器函数表。输入取开发板实测值。

walk 按能力回答成功后的目标次序走，`1_0_CORE` 也建出设备；开发板实测只在 `1_0_GENERIC` 上走到 `pfnCalcPrivateDeviceSize` 与 `pfnCreateDevice`，原因是当时能力回答仍返回 `E_NOTIMPL`，运行时在版本协商之后关闭了适配器（[适配器的 platform.md](../adapter/platform.md)）。

| 用例 | 输入 | 核对的内容 |
|---|---|---|
| 设备回调 | 分配、释放与核心层 `pfnSetErrorCb` 各一次 | 每次都记一条；分配与释放返回预设的 `HRESULT`，`pfnSetErrorCb` 记下收到的值 |
| 走全程一次 | `Interface=0xC0050`、`Version=0x6E0000`、`Flags=0`（开发板实测）；建设备之前只查 `Type=1074`（8 字节）；四张表按开发板实测的大小（992、600、56、32）填写；取表之后的能力类型与大小取开发板实测值 | 每一步回 `S_OK`；版本取回 `0x000C0050006E0000`；设备大小等于 `sizeof(struct d3d12_device)`；建出后存活设备数为 1，销毁后回到 0；模拟的回调只有打开适配器时的一次私有信息调用，建设备期间没有设备回调；日志里没有 `Type=1007` 与 DXGI 表 |
| 通用级加只计算 | `RK_D3D12_LEVEL=generic` 与 `RK_D3D12_COMPUTE_ONLY=1`（单测钩子注入）；其余同上 | 按开发板实测的次序从取表走到 1082，中间多一次 `pfnCheckFormatSupport`（由格式能力入口回答，输出不是 0）；全部成功；日志里没有不认识的表类型。逐步次序见[函数表与未实现项的测试](../ddi-tables/testing.md) |
| 同一适配器建拆 50 次 | 一次 `OpenAdapter12`，50 次建设备与销毁 | 50 次都建出；存活设备数在第一次建出后为 1，走完后为 0 |
| 开关适配器 50 轮 | 每轮 `OpenAdapter12`、建拆一次、`CloseAdapter` | 每轮都建出，存活设备数每轮回到 0，共 50 次私有信息调用 |
| 次序变体 | 建出设备后先 `CloseAdapter`，再 `pfnDestroyDevice` | 不崩溃，存活设备数回到 0；日志里关闭适配器的行在销毁设备的行之前；关闭行写 `device references=1`，适配器对象在销毁设备时释放 |
| 关适配器后建命令列表 | 填设备核心表与命令列表表（表号 0），建设备，`CloseAdapter`，再建、拆一个命令列表，最后销毁设备 | 选表回调收到填表时的表句柄；释放行 `pfnDestroyDevice: adapter <地址> released (last reference)` 在销毁设备的行之后，全程只出现一次 |
| 两台设备与关适配器交错 | A 建、B 建、`CloseAdapter`、A 拆、B 拆；另有先拆设备再关适配器、建设备失败（第 1 步回 `E_OUTOFMEMORY`）后关适配器两种次序 | 交错时最后一个引用（B 的）放掉时才释放；后两种次序由 `CloseAdapter` 释放，建设备失败不加引用 |

- 输入说明：1074 的输入等级取运行时的最高等级 12_2，回答不高于它；其余输入同上面的开发板实测值。

## 开发板上的检查

在开发板上设 `RK_D3D12=1`，运行 `d3d12probe.exe -device`，从驱动日志读下面几处。

| 看什么 | 日志行 | 判据 |
|---|---|---|
| 建设备成功 | `pfnCreateDevice: device <地址> created, hRTDevice=<值>, Interface=0x000c0050 Version=0x006e0000 Flags=0x00000000, reserve=<条数>, kmod device <地址>, instance <地址>, physical device <地址>, logical device <地址>, live=1, corelayer callbacks 62, create native fence cb <指针>, open native fence cb <指针>` | 每建一次一行；接口号、构建号与标志与运行时传入的一致；0110 档的两个原生栅栏回调是空指针 |
| 保留地址范围 | `pfnCreateDevice: reserve range[<序号>] StartAddress=0x<16 位> SizeInBytes=0x<16 位>` 与 `pfnCreateDevice: reserve ranges: <条数> requested, <条数> after merging, <条数> reserved` | 条数与建设备行里的 `reserve=` 一致；起点与大小取日志里的值；合并后的条数与预留成功的条数相等；普通程序（不带 `-recreate` 一类预留范围）这一行是 `0 requested` | 
| 预留占不住 | `pfnCreateDevice: the backend could not reserve StartAddress=0x<16 位> SizeInBytes=0x<16 位> (it is not free in the GPU address allocator), …` 与 `pfnCreateDevice: reserve ranges: … <条数> failed, return E_INVALIDARG (0x80070057)` | 用 PIX 重放（或探针的交预留范围路径）时不应出现；出现时建设备失败、应用拿 `E_INVALIDARG`，随后不应有 `pfnCreateDevice: device … created` 行。若某个内部预留（逻辑设备那一步的零顶点缓冲）恰好落在请求的范围里，改用没有内部分配的窗口再试 |
| 建拆配平 | `pfnDestroyDevice: device <地址> destroyed, live=0` 与 `CloseAdapter: adapter <地址> closed, live=0` | 探针建拆 50 次后两者都是 `live=0`；不为 0 时按建拆次数与日志里的 `live=` 查哪一次没有销毁 |
| 被拒绝的入参 | `pfnCreateDevice: invalid argument:` 开头的行 | 不应出现；出现时取日志里的字段与取值，与 design.md 的校验表对照 |
| 未知的标志位 | `pfnCreateDevice: unknown flags 0x<8 位> (known 0x00000003), continuing` | 不应出现；出现时记下取值，已知位之外新增的位不需要改驱动 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查项见上一节。 |
| 建设备期间的回调 | 模拟回调只在适配器打开时调用；设备回调在建设备期间没有调用 | 建设备期间不应出现运行时回调的调用记录 |

- `pfnFillDDITable` 与 `pfnCreateDevice` 的先后、`pfnCloseAdapter` 与 `pfnDestroyDevice` 的先后由日志里的行序确定；探针的 `D12P-LOOP` 与 `D12P-DEVOBJ` 行见[探针：能力与计算](../../testing/probe-compute/reference.md)。
