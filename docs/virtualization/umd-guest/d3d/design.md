# 认适配器与来宾里的固定路径的设计

本文写 D3D 用户态驱动怎样认出本 GPU 的适配器、结果放在哪里、取不到时怎么办。本文还写注册表开关为什么读两次，以及为什么不按适配器类型跳过任何调用。日志行原文在 [README.md](README.md) 与 [reference.md](reference.md)，开关的来源在 [D3D 用户态驱动 › 开关与日志](../../../d3d-umd/loading/README.md)。

## 取法

打开适配器时枚举所有适配器，逐个认是不是本驱动，再读选中那个适配器的半虚拟化位。认法照 kmod 的 Windows 后端：先查 `KMTQAITYPE_ADAPTERTYPE`，再查 `KMTQAITYPE_UMDRIVERPRIVATE` 的应答头（`src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_kmod_enumerate_adapters` 与 `wddm_adapter_probe`）。

按枚举顺序取第一个渲染侧的本驱动适配器，跳过显示侧。来宾的 KMT 适配器表有三条，类型值取 `D3DKMT_ADAPTERTYPE.Value` 的原值，为开发板实测：

| 序号 | 类型值 | 位 | 是什么 | 应答头 |
|---|---|---|---|---|
| 0 | `0x10a` | `DisplaySupported`、`PostDevice` | 本 GPU 在来宾里的显示侧，`RenderSupported=0` | `'QKGR'` |
| 1 | `0x181` | `RenderSupported`、`Paravirtualized`（bit 7）、`ACGSupported` | 本 GPU 在来宾里的渲染侧 | `'QKGR'` |
| 2 | `0x105` | `RenderSupported`、`SoftwareDevice` | 别的驱动（Hyper-V 一侧的显示适配器与 `Microsoft Basic Render Driver` 都是这一类） | 不是 `'QKGR'` |

取第一条带显示源的适配器时会选到第 0 条显示侧，日志写 `pv adapter: 0`。`0x10a` 不是 Hyper-V 的显示适配器，Hyper-V 一侧的显示适配器是第三条 `0x105`。显示侧与渲染侧都返回 `'QKGR'`，因此仅按应答头识别不够，还要看渲染位。来宾的 KMT 适配器表里有几项以 `pv adapter scan:` 那一行为准。

1. `D3DKMTEnumAdapters2` 取适配器表。表里的 `hAdapter` 已是打开状态，查完直接关，不再按 LUID 另开一个。
2. 每个适配器查一次 `KMTQAITYPE_ADAPTERTYPE`。查询成功且 `IndirectDisplayDevice` 置位时排除这个适配器。间接显示设备的私有查询也返回本驱动的应答头，仅看应答头会把它识别为第二块 GPU（开发板实测）。
3. 其余适配器查一次 `KMTQAITYPE_UMDRIVERPRIVATE`。请求头是 `RKG_QAI_PRIV_HDR`，应答头的 `Magic` 等于 `'QKGR'`（`RKG_QAI_PRIV_MAGIC`）时认定为本驱动（`driver/rk3588gpu_wddm.h`）。
4. 按枚举顺序取第一个渲染侧的本驱动适配器。返回 `'QKGR'`、类型查询成功、类型值非 0 且 `RenderSupported=0` 的是显示侧，跳过；后面还有渲染侧时继续往后找。这与 kmod 的 `pan_wddm_kmod_adapter_verdict` 逐条相同（`src/panfrost/lib/kmod/pan_wddm_kmod.c`），因此 D3D 用户态驱动与 Vulkan 一侧识别的是同一条适配器。
5. 读选中那条的 `D3DKMT_ADAPTERTYPE` 的 `Paravirtualized` 位 `[SDK: shared/d3dkmthk.h:1979-2019]`。
6. 类型查询失败时位域不可读。仍按应答头选中，但半虚拟化位按未知处理，即按宿主处理，日志写原因。

代价是每次打开适配器枚举两次、每个适配器两次查询与一次关句柄。打开适配器不是热路径，不额外缓存。

逐适配器的日志只在枚举结果变化时重写。最终选中的那一行也只在结果变化时重写。因此日志不会被每个适配器在每个进程里的重复行占满。

## 结果放在哪里

`Adapter.cpp` 里存一个进程内的值（`d3d10umd_adapter_pv()` 读它），每次打开适配器覆盖。几个线程可能同时打开适配器，这个值的读写都用互锁操作。

半虚拟化是这个 Windows 实例的属性，一个进程里的适配器都来自同一台机器，按进程记一个值与按适配器记同义。

注册表开关一路的结果不同：它存在适配器记录上（`State.h` 的 `Adapter::fl100_registry`、`fl100_registry_why`、`fl100_reread_done`），开关链经参数收它。两个线程同时打开适配器时，一个线程读到的结果不会被另一个线程的读取覆盖。

## 取不到时

按"不是半虚拟化"处理，日志行写原因，不拦任何调用。原因分五种：

1. `gdi32` 缺导出，写导出的名字。
2. 枚举失败，写返回值与适配器个数。
3. 内存不够建适配器表或适配器记录。
4. 没有一条是渲染侧的本驱动适配器（一条都不是本驱动，或只有显示侧），写枚举个数。
5. 选中的适配器类型查询失败，写返回码；此时半虚拟化位未知。

打开与关闭枚举给出的句柄不产生失败原因：关句柄的返回值不影响判定。

## 来宾里为什么没有要跳过的路径

按码表的[来宾属性](../../kmd-pv/escape-policy/README.md)核对用户态驱动实际发的码：kmod 发 `0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`，D3D 用户态驱动的交帧登记发 `0xC41`，视频能力查询发 `0xE08`，七个都带来宾属性、全部放行。其余码用户态驱动不发，来宾里不存在"发出去一定被拒"的调用。本模块不按适配器类型关掉任何路径，也不加运行时的跳过判断。

这条结论要用到内核侧的两件事：来宾属性只对虚拟机进程生效、非虚拟机进程逐码不变，见 [Escape 与诊断接口的限制](../../kmd-pv/escape-policy/README.md)。

## 日志

每次打开适配器第一次枚举时写一行 `pv adapter scan:` 加每个适配器一行，最后写一行 `pv adapter: 0/1`。枚举结果不变时只重写最后一行。原文与读法见 [README.md](README.md)。日志不受详细开关控制：一个进程打开适配器一次到几次，量不大；上板判据认 `pv adapter:` 这一行。

## 开关的注册表这一路怎样取

来宾里读不到宿主的驱动注册表，系统的注册表查询经宿主一侧回答。开发板实测：宿主适配器键设 `RK_UMD_FL100` = 1 时，来宾 `fl=10_0`；删除后回到宿主当时的缺省功能等级（`fl=10_1`）。做法有四个取舍：

1. 用适配器回调里的 `pfnQueryAdapterInfoCb2`，不用 `D3DKMTQueryAdapterInfo(KMTQAITYPE_QUERYREGISTRY)`。回调在打开适配器的参数里就有（`pOpenData->pAdapterCallbacks`）`[SDK: um/d3dumddi.h:4629-4640]`。
2. 读适配器键，不读服务键的 `Parameters`。适配器键由系统按设备实例给出，来宾里也有这一个。服务键的 `Parameters` 在来宾里可能是宿主安装服务时的副本 `[推断]`。没有在来宾里读服务键 `Parameters` 的开发板记录。
3. 查询放在 `Adapter.cpp`，判定放在 `UmdPolicy.h`。回调只在打开适配器与 `GetSupportedVersions` 的参数里拿得到。`Adapter.cpp` 读一次、把结果留成进程内的值，`x3_fl100_switch` 取它作四处来源里的第二处（紧随环境变量）。
4. 读在开关链判定之前、进程名单门之后。名单外的进程直接回 `E_FAIL`，不必为它查注册表。

只读 `REG_DWORD`，不读字符串：字符串要做路径翻译与长度协商，而开关只要一个布尔。

### 为什么读两次

`pfnQueryAdapterInfoCb2` 失败时常回 `0x88760873`。这个值是 `D3DDDIERR_INVALIDHANDLE`（`MAKE_D3DDDIHRESULT(2163)`，2163 = 0x873）`[SDK: um/d3dumddi.h:4717、:4726]`，但它不只表示句柄不能用：

- D3D11 运行时把注册表查询换成 `D3DKMTQueryAdapterInfo` 发给内核，内核以 `RTL_QUERY_REGISTRY_REQUIRED` 查值，值不存在时回 `STATUS_OBJECT_NAME_NOT_FOUND`（`0xC0000034`）。运行时的 `NTStatusToHResult` 把它与 `STATUS_INVALID_HANDLE`（`0xC0000008`）等几种失败都换成 `0x88760873` 交给驱动，驱动只看得到换算后的码。反汇编依据见[解码交换链的系统条件](../../../external/d3d-runtime/decode-swapchain.md)的"开发板实测"一节。
- 开发板实测（值不存在）：探针进程打开适配器期间有一条运行时的 `JournalEntry`，原文 `Code=0xC0000034 Message=QueryAdapterInfo`；按时刻对上打开期间的这一次读 `[推断]`。
- 开发板实测（值设为 1）：进程第一次打开适配器时同样回 `0x88760873`，同一进程后一次 `OpenAdapter` 读到 `=1`；那一次的内核原码没有记录。
- 开发板实测：值不存在时，打开返回后的查询仍返回这个码；值存在时返回成功。

打开期间收到这个码时分不出"值不存在"与"此时读不到"，打开返回后再读一次才能定。做法：

1. `OpenAdapter` 读一次，回 `0x88760873` 时日志写 `not read`，原因写这个返回值与它的两种换算来源。
2. `GetSupportedVersions` 再读一次。这次读到值就按它重判 `fl101`，此时 DDI 版本表未上报，重判仍然生效；仍是 `0x88760873` 时写 `not set`，原因写"适配器键没有这个值"。
3. 其它失败写 `not read` 与返回值，按没设处理。

要看内核原码时，取 D3D11 的 `JournalEntry` 事件（ETW provider `Microsoft-Windows-Direct3D11`，事件号 1820）。`GetSupportedVersions` 是运行时收下适配器后的第一个回调。老的 `OpenAdapter10` 入口没有这次重读，只在打开中读一次；现代运行时都经过 `OpenAdapter10_2`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 枚举所有适配器，按 `'QKGR'` 应答头认本 GPU，再跳过显示侧 | 不动内核、不动共用头就能认出本 GPU；来宾里三条适配器，按显示源选会选到显示侧 `0x10a` | 取第一个带显示源的适配器（来宾里选错）；按适配器名认（名字随语言与版本变）；让内核在私有数据里回一个"我是本 GPU"的位（要改内核与共用头） | 本文"取法"；开发板实测 |
| 显示侧的判定与 kmod 逐条相同（应答头 `'QKGR'` + `RenderSupported=0` + 类型值非 0） | Vulkan 一侧与 D3D 一侧要说"是哪一条适配器"，两边规则相同才不会一边交、一边不交；规则只有一处可查出处的实现（`pan_wddm_kmod_adapter_verdict`） | D3D 一侧自己写一条"看 `DisplaySupported`"的规则（两条规则在没有渲染位也没有显示位的类型值上会分叉） | 本文"取法"第 4 条；`pan_wddm_kmod_adapter_verdict`（`pan_wddm_kmod.c`） |
| 先按 `IndirectDisplayDevice` 排除，再按应答头识别 | 内置虚拟显示设备的私有查询也返回 `'QKGR'`，仅看应答头会识别为第二块 GPU | 仅按应答头识别；仅按类型识别（来宾里第三条 `0x105` 的类型没有本驱动的标识） | kmod 的同一判定 `pan_wddm_kmod_adapter_verdict`（`pan_wddm_kmod.c`）；开发板实测 |
| 用枚举给的适配器句柄，查完就关 | 枚举返回的 `hAdapter` 已是打开状态；少一次按 LUID 打开 | 自己按 LUID 打开再关（多一次调用，句柄来源相同） | 本文"取法"第 1 条 |
| 半虚拟化的结果按进程记一个值，互锁读写 | 半虚拟化是本 Windows 实例的属性，进程里的适配器都来自同一台机器 | 在 `Adapter` 加字段（读者 `d3d10umd_adapter_pv` 不带适配器） | 本文"结果放在哪里" |
| 取不到时按宿主处理并写原因 | 用户态要发的七个码都带来宾属性、全放行，来宾里没有要跳过的路径；认错只影响日志，不会让程序失败 | 取不到时拒绝打开适配器；取不到时按来宾处理（会在宿主上误导以后的路径） | 本文"取不到时"与"来宾里为什么没有要跳过的路径" |
| 判定与日志文本写成纯函数 | 电脑上能测，位字段与句柄只在 `Adapter.cpp` 里取 | 判定写在 `Adapter.cpp`（要 WDK 头，主机单测无法编译） | `UmdPolicy_test.cpp` 中"半虚拟化适配器的识别"一节 |
| 注册表开关在 `OpenAdapter` 与 `GetSupportedVersions` 各读一次 | 打开中回 `D3DDDIERR_INVALIDHANDLE` 时分不出值不存在还是此时读不到；打开返回后再读，且在报 DDI 版本之前 | 只在 `OpenAdapter` 读（值设了也可能读不到）；只在 `CreateDevice` 读（DDI 版本表已经报完，开关改不了功能等级） | 本文"为什么读两次" |
| `0x88760873` 在打开后仍出现时按"值不存在"处理 | 运行时把内核的 `STATUS_OBJECT_NAME_NOT_FOUND` 换成这个码；开发板上值存在时打开后的查询返回成功 | 一律按查询失败处理（日志不写 `not set`，判据过不了） | 本文"为什么读两次" |
| 同一结果只写第一次，结果变了再写 | 每个适配器每进程只写一遍，避免日志被重复行占满；上板判据认第一次出现的行 | 每次打开都写全部适配器行 | 本文"日志" |
| 来宾里沿用 `C:\rock5t` 与 `C:\rock5t\tmp` | 用户态驱动、测试脚本、`run-in-guest.ps1` 三处的路径都不用改；来宾里没有第二个可写的固定位置。 | 换到 `%ProgramData%` 之类的目录（要改驱动、取日志脚本与文档三处，且来宾的 dwm 环境里路径未必可写） | 本文"日志"；[来宾虚拟机的搭建与运行 › Disk：做来宾硬盘](../../platform/guest-vm/reference.md) |
| 开关的适配器键来源用 `REG_DWORD`，紧随环境变量 | 适配器键按设备实例给，来宾里也有；环境变量在 dwm 里拿不到，适配器键排在旧文件之前，能直接表达"宿主给来宾的开关" | 读服务键的 `Parameters`（来宾里可能是宿主安装时的副本）；读字符串（要协商长度与路径翻译）；给每个开关都加一路（多一个值就多一次上板确认） | 本文"开关的注册表这一路怎样取" |
| 键号与查询类型号写死在 `UmdPolicy.h` | 单测不带 WDK 头；号在 `Adapter.cpp` 用 `static_assert` 对齐 SDK | 在纯函数里引用 SDK 常量（单测无法编译） | [reference.md](reference.md) 的"注册表这一路的键与值" |
| 值不存在与类型不符合成一条原因 | 回执只给 `Status` 与 `OutputValueSize`，两者分不开；另写原因要猜 | 先按 `REG_NONE` 再查一次以读出类型（多一次查询，行为未确认） | 本文"开关的注册表这一路怎样取" |
