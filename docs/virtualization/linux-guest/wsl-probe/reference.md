# WSL 与 /dev/dxg 探针：接口与输出

上级：[WSL 与 /dev/dxg 探针](README.md)。

本文件写宿主侧脚本与 `dxgprobe` 的选项、每行输出的含义、退出码，以及结构布局这个必须先知道的前提。

## 构建与运行

在电脑的 PowerShell 里构建两档产物：

```
pwsh -NoProfile -File tools\wsl\build-dxgprobe.ps1 -OutDir <目录>
```

成功末行是 `DXGPROBE-BUILD: OK <目录>`。产物在 `<目录>\x86_64\dxgprobe` 与 `<目录>\aarch64\dxgprobe`。

在电脑的 WSL 里运行 x86_64 那份：

```
wsl.exe -d Ubuntu-24.04 -- /mnt/f/<路径>/x86_64/dxgprobe
```

从 Git Bash 调 `wsl.exe` 时先设 `MSYS_NO_PATHCONV=1`，否则 `/mnt/...` 会被改写成 Windows 路径。

## 宿主侧脚本

`tools/wsl/wsl-probe.ps1` 在 Windows 宿主上运行来宾里的探针，把输出存到文件，再解析出结论。它自己不做 `D3DKMT` 调用，命令与输出格式由探针决定。

```
pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 -ProbeDir <目录> [-Distro <名>] [-OutDir <目录>] [-Device] [-ExpectRk3588]
```

| 参数 | 缺省 | 作用 |
|---|---|---|
| `-Distro` | WSL 的缺省发行版 | 在哪个发行版里运行探针 |
| `-ProbeDir` | 无；运行时必给 | 放着 `dxgprobe` 的 Windows 目录。目录里可以直接放 `dxgprobe`，也可以按架构放在 `x86_64\`、`aarch64\` 下 |
| `-OutDir` | `%TEMP%\wsl-probe` | 存 `probe-stdout.txt` 与 `probe-stderr.txt` |
| `-Device` | 关 | 给探针加 `-device` |
| `-ExpectRk3588` | 关 | 要求有本 GPU，并且它带 `Paravirtualized`、驱动库目录在 |
| `-DryRun` | 关 | 只列要执行的命令，不查 WSL。给了 `-ProbeDir` 时按上面选探针的规则在本地找到探针，列出的路径就是实际运行时要用的那个 |
| `-Sample <文件>` | 无 | 只解析这个文件里已存的探针输出，不查 WSL |

脚本按宿主架构选探针：先读 `PROCESSOR_ARCHITEW6432`，没有时读 `PROCESSOR_ARCHITECTURE`；`AMD64` 对应 `x86_64`，`ARM64` 对应 `aarch64`。选探针的规则：先找 `-ProbeDir` 下直接放的 `dxgprobe`；没有时找 `<架构>\dxgprobe`，架构已知时只试该架构，架构未知时按 `x86_64`、`aarch64` 的顺序找。WSL 2 的来宾与宿主同架构。

运行步骤：

1. 查 `wsl.exe` 在不在。
2. 运行 `wsl.exe --status`，取缺省发行版与缺省版本。
3. 运行 `wsl.exe -l -v`，取发行版表。这两条命令的标准输出是 UTF-16LE，脚本按这个编码转成文本。
4. 选出 `-Distro` 指定的发行版；没指定时用表里带 `*` 的那一行。发行版不在或版本不是 2 时写原因，退出码 2。
5. 运行 `wsl.exe -d <发行版> --exec wslpath -a -u <ProbeDir 下的探针>`，把 Windows 路径换成 WSL 路径。
6. 运行 `wsl.exe -d <发行版> --exec <WSL 路径> [-device]`，把标准输出与标准错误写到 `-OutDir`。
7. 解析标准输出，打 `FAIL` 行与末行 `RESULT`。

`-Sample` 不查 WSL，末行 `RESULT` 里 `wsl=sample`、`distro=-`；`probe_exit` 取样例里 `RESULT` 行的 `exit=`，样例没有 `RESULT` 行时为 `-1`。这个取值不在真实运行里出现，用来区分"没有运行 WSL"与"WSL 不在"。

脚本的输出行：

| 行 | 含义 |
|---|---|
| `PROBE wsl=present path=<路径>` | 找到 `wsl.exe` |
| `PROBE wsl-status default_distro=<名> default_version=<数>` | `wsl.exe --status` 的结果。取不到时写 `-` |
| `PROBE wsl-list distro=<名> state=<状态> version=<数> default=<0\|1>` | 选中的发行版在 `wsl.exe -l -v` 表里的那一行 |
| `PROBE probe arch=<架构> path=<Windows 路径>` | 选中的探针 |
| `PROBE probe-wsl path=<WSL 路径>` | 换成 WSL 路径的探针 |
| `PROBE sample=<路径> lines=<行数>` | `-Sample` 读到的文件与行数 |
| `PROBE run exit=<n> device=<0\|1> stdout=<路径> stderr=<路径>` | 探针进程的退出码与输出文件 |
| `FAIL wsl.exe not found` | 没有 `wsl.exe` |
| `FAIL wsl-list exit=<n>` | `wsl.exe -l -v` 失败 |
| `FAIL distro=<名> reason=not-found` | 发行版不在表里 |
| `FAIL distro=<名> version=<n> reason=not-wsl2` | 发行版不是 WSL 2 |
| `FAIL probe reason=probe-dir-not-given` | 运行时没给 `-ProbeDir` |
| `FAIL probe dir=<目录> arch=<架构> reason=not-found` | 目录里没有探针 |
| `FAIL wslpath path=<路径> exit=<n>` | 路径换不成 WSL 路径 |
| `FAIL sample=<路径> reason=not-found` | `-Sample` 的文件不存在 |
| `FAIL probe exit=<n>` | 探针进程退出码非 0 |
| `FAIL rk3588 missing adapters=<n>` | `-ExpectRk3588` 时没有本 GPU 适配器 |
| `FAIL paravirt missing adapter=<i> LUID=<LUID> value=0x<8 位>` | `-ExpectRk3588` 时本 GPU 的 `ADAPTERTYPE` 不带 `Paravirtualized`。`value` 是类型位原值 |
| `FAIL driverstore missing adapter=<i> LUID=<LUID> present=<0\|1\|n/a> from=<来源> via="<目录>"` | `-ExpectRk3588` 时驱动库目录不在。`present` 取探针的 `DRIVERSTOREDIR` 行 |

末行固定：

```
RESULT wsl=<present|absent|sample> distro=<名|-> dxg=<0|1> adapters=<n> rk3588=<n> paravirt=<0|1> driverstore=<ok|missing|n/a> probe_exit=<n> exit=<n>
```

| 字段 | 取值 |
|---|---|
| `wsl` | `present` 找到 `wsl.exe`；`absent` 没有；`sample` 只解析样例 |
| `distro` | 选中的发行版名；`-Sample` 或没有选中时为 `-` |
| `dxg` | 探针的 `/dev/dxg` 判定 |
| `adapters` | 枚举到的适配器个数 |
| `rk3588` | 认出本 GPU 的适配器个数 |
| `paravirt` | 第一个本 GPU 适配器的 `ADAPTERTYPE` 带 `Paravirtualized` 时为 1，否则为 0。没有本 GPU 时为 0 |
| `driverstore` | 第一个本 GPU 适配器的驱动库目录在时为 `ok`，不在或探针没给目录时为 `missing`，没有本 GPU 时为 `n/a` |
| `probe_exit` | 探针进程的退出码；`-Sample` 时取样例 `RESULT` 行的 `exit=`，取不到为 `-1` |
| `exit` | 脚本退出码，与进程退出码相同 |

脚本退出码：

| 码 | 条件 |
|---|---|
| 0 | 全部判据满足。不加 `-ExpectRk3588` 时不要求有本 GPU |
| 1 | 有 `FAIL` 行：探针退出码非 0，或 `-ExpectRk3588` 的三条判据有任一条不满足 |
| 2 | 环境问题：没有 `wsl.exe`、`wsl.exe -l -v` 失败、发行版不在或不是 WSL 2、没给或找不到 `-ProbeDir`、`wslpath` 失败、`-Sample` 的文件不存在 |

## 探针选项

| 选项 | 作用 |
|---|---|
| 无 | 枚举并查询全部适配器，不建设备 |
| `-device` | 另对每个 `RenderSupported` 的适配器建一个设备，再立即销毁 |
| `-enum3` | 另用 `D3DKMTEnumAdapters3` 两趟枚举一遍（`Filter` 置计算专用与显示专用两位，调法同 mesa 的传输），逐个适配器写 LUID 与它在 `D3DKMTEnumAdapters2` 的结果里在不在，再关掉这一遍打开的句柄。只在这一遍才出现的适配器（`in_enum2=0`：计算专用、显示专用、WARP 一类软件设备）另查一次 `ADAPTERREGISTRYINFO`，写出 `ENUM3 ADAPTER <k> … ADAPTERREGISTRYINFO` 行。只多出 `ENUM3` 行，不改末行 `RESULT` 与退出码 |
| `-h`、`--help` | 打用法，退出码 0 |
| 其它 | 打一行 `FAIL arg=... reason=unknown-option` 与用法，退出码 2 |

## 认本 GPU 的规则

本 GPU 的判定看三处，任一处成立就算识别为本 GPU：

| 判据 | 板上取值 |
|---|---|
| 驱动描述含 `RK3588` | `RK3588 Mali-G610 GPU (WDDM render-only)` |
| `VulkanDriverName` 的值路径含 `rk3588gpu.inf` | `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_ebad4787606d0ac1/panfrost_icd.aarch64.json` |
| 驱动库目录含 `rk3588gpu.inf` | `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_ebad4787606d0ac1` |

不用适配器名。WSL 的 `libdxcore.so` 对 `ADAPTERREGISTRYINFO` 返回 `0xC0000033`，适配器名与芯片名无法获得。`ADAPTERREGISTRYINFO` 这一项查询照旧保留：失败时仍写失败行，写明适配器序号、LUID、查询名与 NTSTATUS，接着查下一项。

驱动库目录这一条是原来的规则。`DRIVERSTOREPATH` 有值时靠它识别出本 GPU，它的目录名里同样带 `rk3588gpu.inf`。

判定的代码在 `dxgprobe.c` 的 `is_our_adapter`。

## 探针输出行

一行一个事实，字段用空格分隔，取值带引号。查询失败时写对象（`ADAPTER <i>` 与 `LUID=`）、查询名与 `nt=`，不写该查询的结果字段；`DRIVERSTOREPATH` 失败时仍写 `status`、`size` 与已取到的 `path`；`ADAPTERKEY` 两种类型都失败时写两次查询的 `nt` 与 `status`。失败后接着查下一项。

| 行 | 含义 |
|---|---|
| `PROBE dxg=/dev/dxg present`（或 `absent`） | `/dev/dxg` 在不在 |
| `PROBE libdxcore=<路径>` | 加载到的 `libdxcore.so`。先试 `/usr/lib/wsl/lib/libdxcore.so`，再试 `libdxcore.so` |
| `FAIL dlopen path=<路径> error="<dlerror 原文>"` | 某个路径打不开。每个试过的路径一行 |
| `FAIL dlsym name=<函数> error="<dlerror 原文>"` | 少了要用的导出 |
| `ADAPTERS count=<n>` | 枚举到的适配器个数 |
| `ADAPTER <i> LUID=0x<高 8 位>:0x<低 8 位> sources=<n>` | 适配器的 LUID 与显示源个数 |
| `ADAPTER <i> ADAPTERTYPE nt=<NTSTATUS> value=<32 位原值> bits=<位名，逗号分隔>` | 类型位。没有置位时写 `bits=-`；位名取自 `[SDK: shared/d3dkmthk.h:1983-2003]` |
| `ADAPTER <i> DRIVERVERSION nt=<NTSTATUS> value=<数> wddm=<x.y>` | 驱动接口版本。`value` 是按 100 倍记的 WDDM 版本 |
| `ADAPTER <i> ADAPTERREGISTRYINFO nt=<NTSTATUS> adapter="<名字>" chip="<芯片名>"` | 适配器名与芯片名。这两个名字是系统显示内核从适配器软件键（`Control\Class\{4d36e968-…}\000N`，与 `Control\Video\{GUID}\000N` 同一份内容）上的 `HardwareInformation.AdapterString` 与 `HardwareInformation.ChipType` 取的（[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)的"不由驱动读取的值"）。开发板实测这一项回 `0xC0000033`，当时 INF 一个 `HardwareInformation.*` 都没写；值名不存在时注册表查询回 `STATUS_OBJECT_NAME_INVALID`，与这个读数相符[推断] |
| `ADAPTER <i> LUID=0x<高 8 位>:0x<低 8 位> ADAPTERREGISTRYINFO nt=<NTSTATUS>` | 同上，查询失败：带上 LUID，写明序号、查询名与 NTSTATUS |
| `ADAPTER <i> DRIVER_DESCRIPTION nt=<NTSTATUS> text="<描述>"` | 驱动描述 |
| `ADAPTER <i> SEGMENTSIZE nt=<NTSTATUS> dedicated_video=<字节> dedicated_system=<字节> shared_system=<字节>` | 三段显存大小 |
| `ADAPTER <i> NODEMETADATA node=0 nt=<NTSTATUS> engine=<数> name=<英文名> friendly="<名字>"` | 节点 0 的引擎类型与名字。`engine` 是 SDK 的 `DXGK_ENGINE_TYPE` 数值 |
| `ADAPTER <i> LUID=0x<高 8 位>:0x<低 8 位> DRIVERSTOREPATH nt=<NTSTATUS> status=<数> size=<字节> path="<路径>"` | 驱动库路径。`status` 是注册表查询的状态（0 成功） |
| `ADAPTER <i> LUID=0x<高 8 位>:0x<低 8 位> ADAPTERKEY <值名> type=<REG_SZ\|REG_MULTI_SZ> nt=<NTSTATUS> status=<数> size=<字节> values=["<值>", ...]` | 适配器键下的驱动名值（`VulkanDriverName`、`OpenGLDriverName`）。先按 `REG_SZ` 查，失败再按 `REG_MULTI_SZ` 查，`type` 是查询成功的那种类型，即值本身的类型；`nt`、`status`、`size` 取自这次查询。`REG_SZ` 的值在 `values` 里写成一个元素。值为空时写 `values=` |
| `ADAPTER <i> LUID=0x<高 8 位>:0x<低 8 位> ADAPTERKEY <值名> type=none sz_nt=<NTSTATUS> sz_status=<数> multi_nt=<NTSTATUS> multi_status=<数>` | 两种类型都查不到：值不在，或是其它类型。`sz_` 是按 `REG_SZ` 查的结果，`multi_` 是按 `REG_MULTI_SZ` 查的结果 |
| `ADAPTER <i> DRIVERSTOREDIR present=<0\|1> from=<registry\|vulkan\|opengl> via="<目录>"` | 驱动库目录在 WSL 里是否存在。目录按三个来源依次取：`DRIVERSTOREPATH` 的回值（`from=registry`）、`VulkanDriverName` 的上一层目录（`from=vulkan`）、`OpenGLDriverName` 的上一层目录（`from=opengl`）。三个来源都没有时不打这一行 |
| `ADAPTER <i> RK3588 match=<0\|1>` | 是不是本驱动。驱动描述含 `RK3588`、`VulkanDriverName` 的值路径含 `rk3588gpu.inf`、驱动库目录含 `rk3588gpu.inf`，任一成立就算 |
| `ADAPTER <i> DEVICE create nt=<NTSTATUS> hDevice=0x<句柄> destroy nt=<NTSTATUS>` | `-device` 的建与毁两步。建设备失败时写 `destroy=skipped` |
| `FAIL enum_adapters2 nt=<NTSTATUS>` | 枚举失败。`pass=2` 表示第二趟失败；`reason=grew` 表示两趟之间多出适配器，只处理装下的部分 |
| `FAIL alloc adapters count=<n>` | 分配适配器数组失败，没有取得适配器句柄 |
| `FAIL close_adapter index=<i> LUID=0x<高 8 位>:0x<低 8 位> nt=<NTSTATUS>` | 关适配器句柄失败 |
| `ENUM3 export=missing error="<dlerror 原文>"` | `-enum3`：`libdxcore` 没有导出 `D3DKMTEnumAdapters3` |
| `ENUM3 ADAPTER <k> LUID=0x<高 8 位>:0x<低 8 位> sources=<n> in_enum2=<0\|1>` | `-enum3`：第二趟给出的一个适配器；`in_enum2=1` 表示 `D3DKMTEnumAdapters2` 的结果里有同一个 LUID |
| `ENUM3 ADAPTER <k> ADAPTERREGISTRYINFO nt=<NTSTATUS> adapter="<名字>" chip="<芯片名>"` 与 `ENUM3 ADAPTER <k> LUID=0x<高 8 位>:0x<低 8 位> ADAPTERREGISTRYINFO nt=<NTSTATUS>` | `-enum3`：只有这一趟才给出的适配器（`in_enum2=0`，计算专用、显示专用或 WARP 一类软件设备）的适配器名与芯片名，成与不成的两种写法同上。板上 WSL 只给出本 GPU 一个适配器时，它就是"别家适配器"那一路的对照 |
| `FAIL enum_adapters3 pass=2 nt=<NTSTATUS>` 与 `FAIL close_adapter enum3 index=<k> nt=<NTSTATUS>` | `-enum3`：第二趟失败；关这一遍的句柄失败 |
| `ENUM3 RESULT export=<0\|1> nt=0x<NTSTATUS> count=<n> in_enum2=<n> exit=<0\|1>` | `-enum3` 的汇总，写在末行 `RESULT` 之前。导出不在时 `export=0 exit=0`；任一趟失败时 `nt` 是那一趟的值、`exit=1`；第一趟给出 0 个适配器时 `count=0 exit=0` |
| `ADAPTERREGISTRYINFO RESULT queried=<n> ok=<n> bad=<n> ours=<ok\|bad\|n-a> other_ok=<n> other_bad=<n>` | 适配器名与芯片名这一项的对照汇总，写在末行 `RESULT` 之前，加不加 `-enum3` 都有。`queried` 是查过这一项的适配器个数（`EnumAdapters2` 的全部，加 `-enum3` 时再加只有 `EnumAdapters3` 给出的），`ok` 与 `bad` 是成与不成。`ours` 是认出本 GPU 的那个适配器的结果，没有本 GPU 时写 `n-a`；`other_ok` 与 `other_bad` 是其余适配器的成与不成。读数用法见下面"适配器名与芯片名这一项的对照" |

驱动名值按两种类型依次查，原因：查询时给的类型与值的类型不同，查询就失败（电脑的 WSL 实测返回 `0xC000000D`，与值不在时相同），只按一种类型查会把另一种类型的值误判为没有。加载器同样两种类型都查：OpenCL ICD 加载器的 D3DKMT 那条路先按 `REG_SZ`、再按 `REG_MULTI_SZ` 查 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:99、119-122]，探针用同一顺序；Windows 的 Vulkan 加载器顺序相反，先 `REG_MULTI_SZ`、再 `REG_SZ`，见[来宾里 ICD 查找的设计](../../umd-guest/icd/design.md)的"注册值类型"一节。本驱动的 `VulkanDriverName` 与 `OpenGLDriverName` 都是 `REG_SZ`，见[驱动包的 API 注册](../../../install/package/api-registration/README.md)。

驱动库目录按 `registry`、`vulkan`、`opengl` 的顺序取。`DRIVERSTOREPATH` 在电脑与开发板上都失败，实际取到的是 `VulkanDriverName` 的上一层。

末行固定：

```
RESULT libdxcore=<0|1> dxg=<0|1> adapters=<n> rk3588=<n> exit=<n>
```

`libdxcore` 按能否用算：`dlopen` 加载到且能取到本次需要的全部入口时为 1，只加载到但缺入口时为 0（`PROBE` 行仍记加载到的路径）。`exit` 与进程退出码相同。结束前关掉枚举取得的全部适配器句柄。

### 适配器名与芯片名这一项的对照

`ADAPTERREGISTRYINFO` 读的是适配器软件键上的 `HardwareInformation.*`（INF 的 `[Gpu_Device.NT]` 引用 `[Gpu_HardwareInformation_AddReg]` 写进去；写在硬件键上不成立，见下面的开发板实测）。这一项不回时，读数分三种情形（判据 `VRT-LNX-DXG:wsl-enum3` 的 `reg.ours`）：

| `ADAPTERREGISTRYINFO RESULT` 的读数 | 说明 |
|---|---|
| `ours=ok` | 本适配器答出来了：INF 的 `HardwareInformation.*` 到了系统里，这一项可用 |
| `ours=bad other_ok>=1` | 同一路查询对别家适配器成、对本驱动的适配器不成：只有本驱动失败，看本驱动的 INF 与它装出来的适配器软件键 |
| `ours=bad other_ok=0` | 两家都不成：这一路查询在 WSL 里整体不答，归 WSL 一侧（见"已知限制"） |
| `ours=n-a` | 来宾里没有本 GPU，没有可查的适配器 |

对照的那一路来自 `EnumAdapters3` 才给出的适配器（`in_enum2=0`：计算专用、显示专用、WARP 一类软件设备）。板上的 WSL 只给出本 GPU 一个适配器时 `other_ok=0 other_bad=0`，这一次没有对照，只有 `ours` 一个读数。

## 探针退出码

| 码 | 条件 |
|---|---|
| 0 | 枚举成功。不要求有本 GPU |
| 1 | 枚举失败，或分配适配器数组失败 |
| 2 | 没有 `libdxcore`、缺要用的导出、`-device` 时缺建/毁设备的导出，或选项不认识 |

## 结构布局

结构按 SDK 头的字段顺序与名字自己声明，不包含 Windows SDK 头。类型宽度照 Windows 的 64 位 ABI：`ULONG`、`UINT`、`D3DKMT_HANDLE` 是 32 位，指针与 `HANDLE` 是 64 位，`NTSTATUS` 是 32 位有符号，`LUID` 是两个 32 位 `[SDK: um/winnt.h:971-974]`。

**`WCHAR` 是例外**。Windows 上是 16 位，WSL 的 `libdxcore.so` 按 `wchar_t`（本机 4 字节）收字符串结构。按 16 位布局调用时，带字符串的三项查询回 `0xC000000D`（`STATUS_INVALID_PARAMETER`）。`libdxcore.so` 的入口按下列大小校验 `PrivateDriverDataSize` `[反汇编: libdxcore.so D3DKMTQueryAdapterInfo]`：

| 结构 | Windows SDK | libdxcore（4 字节 WCHAR） |
|---|---|---|
| `D3DKMT_ADAPTERREGISTRYINFO` | 2080 | 4160 |
| `D3DKMT_DRIVER_DESCRIPTION` | 8192 | 16384 |
| `D3DKMT_NODEMETADATA` | 78（SDK 用 pack(1)） | 142 |
| `D3DDDI_QUERYREGISTRY_INFO` | 552 | 1072 |

`D3DKMT_NODEMETADATA` 在 SDK 头的 pack(1) 段里 `[SDK: shared/d3dkmdt.h:1493-2499]`，78 与 142 都按无填充算。`D3DDDI_QUERYREGISTRY_INFO` 的 `ValueName` 是 `WCHAR[260]`，Linux 版在 1072 字节里排在 8～1047，`ValueType` 在 1048，输出值从 1064 起 `[反汇编: libdxcore.so 内部一个辅助函数的 QUERYREGISTRY 分支]`。

`dxgprobe.c` 在声明处用 `_Static_assert` 核对上表的每个大小与关键偏移，x86_64 与 aarch64 都过。Linux 版取得的字符串已经是 `wchar_t`，探针转成 UTF-8 再打印。

`D3DDDI_QUERYREGISTRY_INFO` 的缓冲要多给：`libdxcore` 把 `PrivateDriverDataSize - 1072` 的一半当内核侧的输出空位。探针给 1072 加 4 KiB。长度不够时它回 `status=1`（`BUFFER_OVERFLOW`）并写出需要的字节数，探针按这个数再查一次。

## 已知限制

电脑的 WSL（NVIDIA 与 Intel 两块适配器）上实测：

- `DRIVERSTOREPATH` 返回 `0xC000000D`，`path` 为空。WSL 的这一路查询不回答驱动库路径。电脑上从 `VulkanDriverName` 的上一层取驱动库目录，输出行里 `from=vulkan` 标出来源。
- 两块适配器的 `VulkanDriverName` 都是 `REG_SZ`，形如 `/usr/lib/wsl/drivers/<inf 目录>/<清单>.json`；`OpenGLDriverName` 都是 `REG_MULTI_SZ`，形如 `/usr/lib/wsl/drivers/<inf 目录>/<dll>`。按 `REG_MULTI_SZ` 查 `REG_SZ` 的 `VulkanDriverName` 返回 `0xC000000D`，与值不在时的返回值相同。
- `NODEMETADATA` 的 `friendly` 是空串，两块适配器都只报引擎类型 `3d`。
- 两块适配器的 `sources` 都是 0，类型位都带 `Paravirtualized`。这是 WSL 来宾的正常形态。
- `-device` 在两块适配器上都成功：建与毁都返回 0。

开发板实测（来宾是 `Ubuntu-24.04`，aarch64）：

- `ADAPTERREGISTRYINFO` 返回 `0xC0000033`，适配器名与芯片名取不到。原因是本驱动的 INF 当时一个 `HardwareInformation.*` 都没写（值名不存在时注册表查询回 `STATUS_OBJECT_NAME_INVALID`）[推断]。INF 现已按 WDDM 惯例补上，但上一轮写在设备硬件键（`[Gpu_Device.NT.HW]`）上不成立：板上五个值都在、这一项仍是 `0xC0000033`（包 30.26.1214.1718），所以落点改成适配器软件键（`[Gpu_Device.NT]` 引用的 `[Gpu_HardwareInformation_AddReg]`）。读数由切片 `VRT-LNX-DXG:wsl-enum3` 的 `ADAPTERREGISTRYINFO RESULT` 行判。电脑的 WSL 上两块适配器这一项都返回 0（`adapter="Intel(R) UHD Graphics 770" chip="Intel(R) UHD Graphics Family"`），即同一路查询对写了这几个值的驱动是通的；电脑上这两块适配器的五个值都在各自的软件键上、硬件键下一个都没有（只读实测，见[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)的"不由驱动读取的值"）。
- `DRIVERSTOREPATH` 返回 `0xC000000D`，`path` 为空。
- `VulkanDriverName` 有值，取值是 `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_ebad4787606d0ac1/panfrost_icd.aarch64.json`。该次运行的探针只按 `REG_MULTI_SZ` 查：`VulkanDriverName` 当时是 `REG_MULTI_SZ`，读到了；`OpenGLDriverName` 是 `REG_SZ`，返回 `0xC000000D`，没有读到。现在两个值都是 `REG_SZ`，探针按两种类型查，两个值都应读到，输出 `type=REG_SZ` [推断]。
- 驱动库目录从 `VulkanDriverName` 的上一层取，输出行里 `from=vulkan`，目录在 WSL 里存在。
- `ADAPTERTYPE` 带 `Paravirtualized`。
- `NODEMETADATA` 的 `friendly` 是 `Mali-G610 CSF`。
- 只枚举到一个适配器，`DRIVER_DESCRIPTION` 是 `RK3588 Mali-G610 GPU (WDDM render-only)`。

本驱动的 INF 写 `HKR,,VulkanDriverName,0x00000000,"%13%\panfrost_icd.aarch64.json"`（`REG_SZ`，`driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`）。开发板实测：适配器键里的 `VulkanDriverName` 有值，取值的文件名与 INF 写的 `%13%\panfrost_icd.aarch64.json` 一致，`%13%` 展开成 `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_ebad4787606d0ac1`。
