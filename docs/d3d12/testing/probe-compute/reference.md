# 探针：能力与计算的参考

上级：[探针：能力与计算](README.md)。

## 命令行

```
d3d12probe.exe [-caps | -device [-loop <次数>] | -devloop <次数> | -mem | -gva | -pso | -queue | -bind | -cmd | -compute | -hang [<毫秒>] [-dry [-remove]] | -tex] [-warp] [-core] [-h]
```

- 不带参数时等于 `-caps`。
- `-loop` 取 1～1000 的整数，缺省 50。给出 `-loop` 而未给 `-device`、缺少数值、或数值越界时，向 stderr 写原因并退出码 2。
- `-devloop` 取 1～1000 的整数，没有缺省值。缺少数值、数值越界、或与 `-device` 同时给出时，向 stderr 写原因并退出码 2。
- `-mem` 与 `-device`、`-devloop` 同时给出时，向 stderr 写原因并退出码 2。
- `-hang` 的毫秒数取 1000～60000，缺省 10000；数值越界或不是整数时，向 stderr 写原因并退出码 2。`-hang` 与除 `-dry` 之外的组开关互斥。
- `-gva` 与其余任一组同给时，向 stderr 写 `d3d12probe: -gva cannot be used with any other subcommand` 并退出码 2。可带 `-warp`（地址只记录、不判）与 `-only gva_high` 或 `-only gva_frag`。
- `-dry` 只与 `-hang` 同用；单独给出、或与除 `-hang` 之外的组开关同用时，向 stderr 写原因并退出码 2。
- `-remove` 只与 `-hang -dry` 同用；缺 `-hang` 或 `-dry` 时向 stderr 写 `d3d12probe: -remove requires -hang -dry` 并退出码 2。
- `-core` 与 `-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute` 同用：把每个适配器都按最高只到核心级处理，各组选核心级的写法，用于在电脑上运行这些写法。运行时不因这个开关拒绝任何调用。
- 退出码：0 表示 `fail=0`；1 表示有探针自身的错误；2 表示参数错误（未知参数；此时向 stderr 打原因并向 stdout 打用法）；4 表示 `-hang` 的看门狗终止了进程。`-h` 打印用法与画面说明，退出码 0。

下列四个参数可以与各组同用，用来缩短上板的运行与读出冷缓存：

| 参数 | 作用 | 限制 |
|---|---|---|
| `-only <名字,…>` | 只运行列出的子测试（`TEST` 行的名字，逗号分隔）。能力项（`rtp_caps`、`rtas_caps`、`rq_caps`）与组的准备总是运行；被选项依赖的前一项一并运行（`-rtp` 的派发各项依赖 `rtp_so`）；同一个函数判的几项一起运行（例如 `rtp_cfg1_none`、`_tri`、`_proc` 三项）。其余各项打 `TEST <名字> SKIP a<序号> reason=not_selected` | 只与 `-rtp`、`-rtas`、`-rq` 中的一个同用；名字不是该组的子测试时按参数错误处理，退出码 2 |
| `-adapter first` | 适配器表里只留 DXGI 枚举次序中第一个硬件（非软件）适配器 | 与 `-warp` 同给时按参数错误处理 |
| `-adapter <高 32 位>:<低 32 位>` | 适配器表里只留 LUID 相同的那一个（十六进制） | 同上 |
| `-coldcache` | 每个适配器第一次建出设备之后调一次 `ID3D12Device9::ShaderCacheControl(D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER, D3D12_SHADER_CACHE_CONTROL_FLAG_CLEAR)`，清空运行时替驱动保管的着色器缓存；同一适配器之后再建的设备不再清 | 清空失败只写进 `D12P-COLDCACHE` 一行，不计入 `fail`。运行时只在开发者模式下接受这个调用 [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:171] |
| `-fresh` | `-rtp` 的每个子测试都自己建状态对象，不取同一次运行里描述相同的那一份 | 只与 `-rtp` 同用，单独给出时按参数错误处理 |

- `-coldcache` 之后这一次运行是不是冷缓存，按驱动日志的 `shader cache summary` 一行判：`lookups` 等于 `misses` 即为冷缓存。
- 给了 `-adapter` 时适配器表里只有留下的那一个，它在 `D12P-ADAPTER` 行与其后各行里写 `a1`。

## 输出行

每类输出行以固定前缀开头，一行一个对象。

| 前缀 | 格式 | 含义 |
|---|---|---|
| `D12P-PROC` | `pid=<进程号> exe=d3d12probe.exe arch=<arm64\|x64\|x86> host=<arm64\|amd64> os=<主版本.次版本.构建号>` | 进程与系统 |
| `D12P-ADAPTER` | `a<序号> luid=<高 32 位>:<低 32 位> desc="<名称>" ven=0x<厂商号> dev=0x<设备号> software=<0\|1>` | DXGI 枚举到的适配器；`-device`、`-devloop`、`-mem` 下只有目标适配器 |
| `D12P-DXCORE` | `attr=<d3d11_graphics\|d3d12_graphics\|d3d12_core_compute\|d3d12_generic_ml> hr=0x<8 位> count=<个数> luids=<LUID 列表>` | DXCore 按属性列出的适配器 |
| `D12P-KMT` | `a<序号> umd9=<文件名或 status_0x8 位> umd10=<…> umd11=<…> umd12=<…>` | 四个接口的用户态驱动文件名 |
| `D12P-CREATE` | `a<序号> via=<dxgi\|dxcore> fl=<1_0_core\|1_0_generic\|11_0\|12_0> hr=0x<8 位> loaded=<DLL 名列表或 -> unloaded=<DLL 名列表或 -> [us=<微秒>]` | 一次 `D3D12CreateDevice` 的结果与期间装载、卸载的 DLL；`us=` 只在 `-device` 与 `-mem` 下出现 |
| `D12P-DEVICE` | `a<序号> fl=<请求的等级> max_fl=0x<值> binding_tier=<值> max_sm=0x<值> uma=<0\|1> tbdr=<0\|1>` | 建出设备时查询到的能力（`-caps`） |
| `D12P-FEAT` | `a<序号> fl=<等级> feat=<项目名> hr=0x<8 位> <字段>=<值> …` | `CheckFeatureSupport` 的一项（`-device`） |
| `D12P-DEVOBJ` | `a<序号> fl=<等级> nodes=<节点数> desc_inc=<cbv_srv_uav>,<sampler>,<rtv>,<dsv> removed=0x<8 位> refs=<Release 的返回值>` | 设备对象的三项事实（`-device`） |
| `D12P-LOOP` | `a<序号> fl=<等级> n=<次数> ok=<建出次数> first_fail=<序号>:0x<8 位>\|- handles=<前>-><后> private_kb=<前>-><后>` | 建拆循环的结果与进程的句柄数、私有内存（`-device`） |
| `D12P-DEVLOOP` | `a<序号> fl=1_0_core n=<次数> ok=<建出次数> first_fail=<序号>:0x<8 位>\|- handles=<前>-><后> private_bytes=<前>-><后>` | 只做建拆循环时的结果与进程的句柄数、私有字节数（`-devloop`） |
| `D12P-DEV` | `a<序号> caps fl_hr=0x<8 位> max_fl=0x<等级> opt_hr=0x<8 位> binding_tier=<层级> opt19_hr=0x<8 位> custom_heap=<0\|1> core=<0\|1> forced_core=<0\|1>`；`a<序号> device removed by <子测试名\|create> reason=0x<8 位>`；`a<序号> device recreated for <子测试名> refs=<引用数\|-> hr=0x<8 位> removed=0x<8 位> us=<微秒>` | `-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute` 与 `-tex` 的设备：每台设备查到的能力一行；一个子测试开始前发现设备已被移除时的原因一行与换新设备一行。含义见 [README.md](README.md) 的"子测试的运行与换设备" |
| `D12P-MEM` | `a<序号> test=<子测试名> <字段>=<值> …` | `-mem` 子测试的明细；子测试名与字段见"`-mem` 的输出行"一节 |
| `D12P-GVA` | `a<序号> test=<gva_high\|gva_frag> <字段>=<值> …`；字段见"`-gva` 的输出行"一节 | `-gva` 的明细 |
| `D12P-HANG` | `a<序号> step=<步骤名> <PASS\|FAIL\|INFO> <字段>=<值> …`；另有 `a<序号> SKIP reason=<warp_needs_dry\|not_this_driver\|no_watchdog>` 与 `WATCHDOG step=<步骤名> elapsed_ms=<毫秒>` | `-hang` 的每一步；字段见"`-hang` 的输出行"一节 |
| `D12P-MODS` | `<模块名>=<全路径>; ...` | 进程里与 D3D 有关的模块 |
| `TEST` | `<测试名> PASS\|FAIL\|SKIP [<原因>]` | 一项判定的结果；`SKIP` 只出现在 `-mem` 建不成设备时，原因写 `a<序号> hr=0x<8 位>` |
| `D12P-ADAPTER-PICK` | `mode=first kept=<个数> dropped=<个数>`；`mode=luid luid=<高 32 位>:<低 32 位> kept=<个数> dropped=<个数>` | 给了 `-adapter` 时紧接 `D12P-ADAPTER` 各行写一行：选法、留下与放弃的适配器个数 |
| `D12P-COLDCACHE` | `adapter=<第几个适配器> kinds=0x<缓存种类> control=clear device9_hr=0x<8 位> clear_hr=0x<8 位>` | 给了 `-coldcache` 时每个适配器一行：取 `ID3D12Device9` 与清空缓存两次调用的返回值 |
| `RESULT` | `pass=<个数> fail=<个数> exit=<退出码> skip=<个数>` | 末行；`skip` 是本进程打出的 `TEST <名字> SKIP` 行的条数。`skip=` 写在 `exit=` 之后，按 `fail=0 exit=0` 相接认这一行的写法仍然成立 |

- 单独给出 `-device` 时输出 `D12P-PROC`、`D12P-ADAPTER`、`D12P-CREATE`、`D12P-FEAT`、`D12P-DEVOBJ`、`D12P-LOOP`、`D12P-MODS` 与 `RESULT`；`-devloop` 时输出 `D12P-PROC`、`D12P-ADAPTER`、`D12P-DEVLOOP`、`D12P-MODS` 与 `RESULT`；`-mem` 时输出 `D12P-PROC`、`D12P-ADAPTER`、`D12P-CREATE`、`D12P-MEM`、`TEST`、`D12P-MODS` 与 `RESULT`；`-hang` 时输出 `D12P-PROC`、`D12P-ADAPTER`、`D12P-CREATE`、`D12P-HANG`、`D12P-MODS` 与 `RESULT`。四者都不做 DXCore 与 KMT 两步，因此没有 `D12P-DXCORE`、`D12P-KMT`，也不判 `enum_dxgi`、`enum_dxcore`、`kmt_umdname`、`create`。`-caps` 与 `-warp` 不输出 `D12P-FEAT`、`D12P-DEVOBJ`、`D12P-LOOP`、`D12P-DEVLOOP`、`D12P-MEM`、`D12P-HANG`。
- `D12P-PROC` 的 `host=` 是宿主机的机器类型（`IsWow64Process2` 的询问结果），取 `arm64` 或 `amd64`；调用失败或机器类型不是这两者时打 `n/a`。
- DLL 名列表只写文件名，逗号分隔。
- 文件名中的非 ASCII 字符按 UTF-8 输出。
- LUID 一律写成 `高 32 位:低 32 位` 的十六进制（`%x`，不补零）。`luids=` 列表按列表顺序逗号分隔；读不出 `InstanceLuid` 属性的适配器写 `null`。
- `a<序号>`：DXGI 枚举的序号（`-warp` 下 WARP 适配器是 `a1`）。`via=dxcore` 的行用 LUID 对应的 DXGI 适配器序号；DXCore 独有、没有 DXGI 对应的适配器接着 DXGI 排在后面。DXCore 侧对同一适配器只调用一次（跨四个属性列表按 LUID 去重）。
- `D12P-KMT` 的文件名是查询得到的 `UmDriverPath` 原样输出：本项目这类放在驱动包 `%13%` 目录下的用户态驱动是全路径，System32 自带的驱动（例如 WARP 的 `d3d10warp.dll`）没有目录部分。适配器打开失败时四项都是打开调用的状态码，`kmt_umdname` 判 FAIL；单项查询失败（例如本项目适配器的 `umd12`）打 `status_<状态码>`，仍算"有结果"，不判 FAIL。
- `D12P-CREATE` 的 `loaded=` 与 `unloaded=` 按发生顺序记录，来自 `LdrRegisterDllNotification` 在该次调用前后登记的通知；超过 64 条时只记前 64 条。
- `D12P-DEVICE` 的各项能力查询失败时对应字段为 0；`max_fl` 与 `max_sm` 按 `0x<值>` 十六进制输出。`max_sm` 是运行时写回 `HighestShaderModel` 的值，取法与 `D12P-FEAT` 的 `shader_model` 一行相同。
- `D12P-MODS` 没有命中任何模块时打 `D12P-MODS -`。

## `-device` 的能力查询

`D12P-FEAT` 的 `feat=` 与 `<字段>=<值>`：

| `feat=` | 请求的结构 | 字段 |
|---|---|---|
| `feature_levels` | `D3D12_FEATURE_DATA_FEATURE_LEVELS`，请求 `12_0`、`11_0`、`1_0_CORE`、`1_0_GENERIC` | `max=0x<返回的最高等级>` |
| `d3d12_options` | `D3D12_FEATURE_DATA_D3D12_OPTIONS` | `binding=<资源绑定层级> tiled=<平铺资源层级> heap=<资源堆层级>` |
| `d3d12_options1` | `D3D12_FEATURE_DATA_D3D12_OPTIONS1` | `wave_ops=<0\|1> wave_min=<波宽下限> wave_max=<波宽上限> lanes=<总线程数> int64=<0\|1>` |
| `d3d12_options3` | `D3D12_FEATURE_DATA_D3D12_OPTIONS3` | `copy_ts=<0\|1> imm_flags=0x<立即写入的队列标志>` |
| `architecture1` | `D3D12_FEATURE_DATA_ARCHITECTURE1`，`NodeIndex=0` | `uma=<0\|1> cc_uma=<0\|1> tbdr=<0\|1> iso_mmu=<0\|1>` |
| `shader_model` | `D3D12_FEATURE_DATA_SHADER_MODEL`，输入从 6.8 往下试到 6.0，第一次成功即停 | `max=0x<运行时写回的最高着色器模型> requested=0x<这次调用的输入值>` |
| `gpu_va` | `D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT` | `per_res=<每资源位数> per_proc=<每进程位数>` |
| `root_signature` | `D3D12_FEATURE_DATA_ROOT_SIGNATURE`，从 1.2 往下试到 1.0 | `version=0x<驱动接受的最高版本>` |
| `cmd_queue_priority` | `D3D12_FEATURE_DATA_COMMAND_QUEUE_PRIORITY`，`CommandListType=COMPUTE`、`Priority=100`（高） | `type=<队列类型取值> prio=<请求的优先级> supported=<0\|1>` |
| `shader_cache` | `D3D12_FEATURE_DATA_SHADER_CACHE` | `flags=0x<支持标志>` |

- 查询返回成功时打印字段；失败时只打印 `hr=`，不打印字段，因为失败时驱动可能未写入结构。
- 本项目适配器的期望值：`d3d12_options1` 是 `wave_ops=0 wave_min=16 wave_max=16 lanes=64 int64=0`。这五项由本驱动对着色器能力（1004）的回答换算而来：波操作与 64 位整数运算报告不支持，波宽下限与上限是 16，总通道数是 64。取值依据见[能力回答的参考](../../loading/caps/reference.md)。
- `shader_model` 与 `root_signature` 的 `hr=` 是同组尝试中最后一次调用的返回值：有一项成功时即成功的返回值。
- `shader_model` 的 `max=` 与 `requested=`：`HighestShaderModel` 既是输入也是输出。调用前写入调用方认识的最高档；运行时不认识这一档时返回 `E_INVALIDARG`，因此探针从 6.8 往下试；调用成功后，同一字段是设备支持的、不高于输入的最高档 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_shader_model]。`max=` 取调用成功后的字段值，是设备的能力；`requested=` 是这次调用的输入值，只说明运行时认识到哪一档。例：驱动回答最高 6.0、运行时认识 6.8 时，这一行是 `max=0x60 requested=0x68`。全部尝试都失败时 `max=0x0`，`requested=` 是最后一次尝试的输入值 `0x60`。这一行不因查询失败省略字段。
- `D12P-DEVOBJ` 的 `desc_inc` 是 `GetDescriptorHandleIncrementSize` 对 `CBV_SRV_UAV`、`SAMPLER`、`RTV`、`DSV` 的返回值，`removed` 是 `GetDeviceRemovedReason`，`refs` 是打印前那次 `Release` 的返回值（设备已销毁时为 0）。
- `D12P-LOOP` 的 `first_fail` 是第一个失败的建拆序号（从 1 起），`0` 表示预热那一次失败，全部建出时为 `-`。`handles` 与 `private_kb` 在预热之后与循环之后各取一次，取值为 `GetProcessHandleCount` 与 `K32GetProcessMemoryInfo` 的 `PrivateUsage`（换算为 KB）。
- `D12P-DEVLOOP` 的 `first_fail`、`handles` 与 `D12P-LOOP` 相同。`private_bytes` 是 `PrivateUsage` 的原值，单位字节，不做换算。
- `D12P-CREATE` 的 `us=` 是该次 `D3D12CreateDevice` 调用的耗时，单位微秒，由 `QueryPerformanceCounter` 测得。系统不提供计时频率时写 0。

## `-mem` 的输出行

`D12P-MEM` 的 `test=` 与字段：

| `test=` | 字段 | 含义 |
|---|---|---|
| `mem_heap` | `kind=<default\|upload\|readback\|custom_wc\|custom_wb> align=<对齐> size=<字节数> hr=0x<8 位> judged=<0\|1> [reason=core_level] [fl_hr=0x<8 位>]` | 一次 `CreateHeap`。堆的大小等于对齐，标志为 `D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS`。`hr` 是建设结果。`judged=1` 表示这一行的 `hr` 须为成功；`judged=0 reason=core_level` 表示适配器最高只到核心级，这一行是自定义堆，只打印不判定。`fl_hr` 只在最高功能等级查询失败时出现，是查询的返回值，此时各行都判定 |
| `mem_alloc_info` | `bytes=<请求字节数> size=<分配大小> align=<对齐>` | `GetResourceAllocationInfo` 的结果。请求字节数取 1、65536、65537 |
| `mem_gva` | `buffer=<1\|2> size=<字节数> addr=0x<地址> create_hr=0x<8 位>` | 一个 64 KiB 提交缓冲的 GPU 地址与 `CreateCommittedResource` 的返回值 |
| `mem_upload` | `bytes=<字节数> create_hr=0x<8 位> map_hr=0x<8 位> readmap_hr=0x<8 位> mismatch=<个数>` | 上传堆一次映射往返。`map_hr` 是写入那次 `Map` 的返回值，`readmap_hr` 是读回那次 |
| `mem_map_write_thread` | `bytes=<字节数> create_hr=0x<8 位> map_hr=0x<8 位> copy_hr=0x<8 位> wait_ms=<毫秒> concurrent_mismatch=<个数> writer_rounds=<n> after_hr=0x<8 位> after_ms=<毫秒> mismatch=<个数> readmap_hr=0x<8 位>` | 上传堆的 64 KiB 提交缓冲映射一次，工作线程在映射指针上反复写整块图样，主线程同时把它拷进回读堆并等栅栏（第一次拷贝与 `copy_hr`、`wait_ms`、`readmap_hr`）。`concurrent_mismatch` 是线程还在写时那一趟的不一致数，`writer_rounds` 是工作线程写完的趟数，两者只记录、不作判据：并发时可能取到写了一半的图样。线程结束之后的那一次拷贝是判据：`after_hr`、`after_ms` 与 `mismatch`（`readmap_hr` 是它的读回映射）
| `mem_readback` | 同上 | 回读堆一次映射往返 |
| `mem_placed` | `heap_size=<字节数> heap_hr=0x<8 位> create_hr=0x<8 位> addr0=0x<地址> addr1=0x<地址> delta=<字节数> alias_map_hr=0x<8 位> alias_readmap_hr=0x<8 位> alias_mismatch=<个数> heap=<upload\|custom_wc>` | 128 KiB 的堆上四个 64 KiB 放置缓冲。`heap=custom_wc` 是自定义 L0 写合并堆；`heap=upload` 是上传堆，适配器最高只到核心级时用它。`create_hr` 是第一个失败的 `CreatePlacedResource`（都成功时为 0）；`delta` 是偏移 0 与 65536 的地址差；别名一项是同一偏移写一个、读另一个 |
| `mem_resident` | `bytes=<字节数> create_hr=0x<8 位> map_hr=0x<8 位> evict_hr=0x<8 位> make_hr=0x<8 位> readmap_hr=0x<8 位> mismatch=<个数>` | 提交缓冲写入、`Evict`、`MakeResident` 与读回。`map_hr`、`evict_hr`、`make_hr`、`readmap_hr` 各是一次调用 |
| `mem_budget` | `when=<before\|after> group=<local\|non_local> budget=<字节数> usage=<字节数> hr=0x<8 位>` | 建 64 MiB 堆前后各一次 `IDXGIAdapter3::QueryVideoMemoryInfo`；堆没建出时打 `when=after heap_size=<字节数> heap_hr=0x<8 位>` 一行 |
| `mem_heap_caps` | `arch1_hr=0x<8 位> uma=<0\|1\|-1> ccuma=<0\|1\|-1> existing_hr=0x<8 位> existing=<0\|1\|-1> o16_hr=0x<8 位> gpu_upload=<0\|1\|-1> o17_hr=0x<8 位> manual_track=<0\|1\|-1> o19_hr=0x<8 位> co_custom=<0\|1\|-1> o20_hr=0x<8 位> co_write_watch=<0\|1\|-1>` | 六项 `CheckFeatureSupport`（`ARCHITECTURE1`、`EXISTING_HEAPS`、`OPTIONS16`、`OPTIONS17`、`OPTIONS19`、`OPTIONS20`）的返回值与字段。查询失败的一项字段写 -1。每台设备只打一次，后三个子测试用同一份取值 |
| `mem_gpu_upload` | `props_cpu=<n> props_pool=<n> expect_cpu=<n> expect_pool=<n> supported=<0\|1\|-1> flags=0x<标志> create_hr=0x<8 位> cpu_to_gpu_fnv=0x<8 位> gpu_to_cpu_fnv=0x<8 位> mismatch=<个数> shared_hr=0x<8 位> [skipped=<not_supported\|unknown_gpu_upload\|core_feature_level_no_custom_heap>]` | `GetCustomHeapProperties` 对 `GPU_UPLOAD` 返回的两项与按 `ARCHITECTURE1` 换算的期望。`supported` 是 `OPTIONS16` 的 `GPUUploadHeapSupported`，查询失败时为 -1 并写 `skipped=unknown_gpu_upload`，不支持时为 0 并写 `skipped=not_supported`。判定用的缓冲在核心级设备上仍无法创建时写 `skipped=core_feature_level_no_custom_heap`：运行时在调用驱动之前拒绝，这一项打 `SKIP` 并写同一原因，不判；是否核心级按本设备建 3D 队列的返回值判。`flags` 是判定用的 64 KiB `GPU_UPLOAD` 提交缓冲的资源标志：适配器最高只到核心级时为 0，其余为 `ALLOW_UNORDERED_ACCESS`（0x4）。`create_hr` 是它的建堆结果；适配器最高只到核心级时这一行之前另有一行 `heap=gpu_upload bytes=65536 flags=0x4 create_hr=0x<8 位> judged=0 reason=core_level_uav`，是带该标志的一次（同一种堆、同一大小），只打印；`cpu_to_gpu_fnv` 是 CPU 写进该缓冲、GPU 拷进回读缓冲后的内容，`gpu_to_cpu_fnv` 是上传缓冲拷进该缓冲后 CPU 映射读回的内容；两者没有测到时写 `0xffffffff`，`mismatch` 是两处逐字节比对的不一致数之和。`shared_hr` 是同类堆带 `SHARED` 标志的建堆结果，只记录 |
| `mem_write_watch` | `heap=<default\|upload\|readback\|custom_wc\|custom_wb\|gpu_upload> flags=0x<标志> create_hr=0x<8 位> place_hr=0x<8 位> map_hr=0x<8 位> ww_ret=<n> ww_err=<n> count=<n> gran=<n> offsets=<十六进制，逗号分隔\|-> reset_count=<n> data_fnv=0x<8 位> judged=<0\|1>` | 一种堆一行，标志是 `ALLOW_ONLY_BUFFERS` 与 `ALLOW_WRITE_WATCH` 之和（0x2c0）。`place_hr` 是偏移 0 的 64 KiB 放置缓冲，`map_hr` 是它的映射。`ww_ret` 是 `GetWriteWatch` 的返回值（0 为成功），`ww_err` 是它失败时 `GetLastError()` 的取值；`count`、`gran`、`offsets` 是它报告的页数、页大小与页偏移（相对映射的起点），`reset_count` 是 `ResetWriteWatch` 之后再查的页数。`data_fnv` 是一次种子 0x5A 的 64 KiB 拷贝核对的内容。没有执行的一步写 `place_hr=0xffffffff`、`ww_ret=-1`、`count=-1`/`gran=-1`/`reset_count=-1`、`offsets=-`、`data_fnv=0xffffffff`。`judged=0` 表示这一行只打印（无法创建堆的种类）：运行时凭什么拒绝写监视堆还没有文档，结果由开发板读出。`GetWriteWatch` 返回非 0 时 `count`、`gran` 写 0，页的结果只记录，不计失败 |
| `mem_manual_track` | `manual_track=<0\|1\|-1> flags=0x<标志> create_hr=0x<8 位> judged=<0\|1>` | 64 KiB 上传堆带 `ALLOW_ONLY_BUFFERS` 与 `TOOLS_USE_MANUAL_WRITE_TRACKING`（0x20c0）。`manual_track` 是 `OPTIONS17` 的 `ManualWriteTrackingResourceSupported`。`judged=1` 只在它为 0 时，这一行须无法创建；为 1 或查询失败（-1）时只打印 |
| `mem_existing_wb` | `bytes=<字节数> open_hr=0x<8 位> desc_type=<n> desc_cpu=<n> desc_pool=<n> desc_flags=0x<标志> desc_size=<n> place0_hr=0x<8 位> place1_hr=0x<8 位> place_noxa_hr=0x<8 位> gpu_read_fnv0=0x<8 位> gpu_read_fnv1=0x<8 位> gpu_write_fnv0=0x<8 位> gpu_write_fnv1=0x<8 位> gpu_read_mismatch=<个数> gpu_write_mismatch=<个数> first_bad=<偏移\|-1> map_hr=0x<8 位> map_same=<0\|1> map_fnv=0x<8 位> judged=<0\|1>` | 一段 128 KiB 的 `VirtualAlloc` 写回缓存内存经 `OpenExistingHeapFromAddress` 打开。`open_hr` 是打开的返回值；`desc_*` 是 `GetDesc` 的取值（没打开时写 -1、`desc_flags=0xffffffff`）。`place0_hr`、`place1_hr` 是偏移 0 与 65536 的带 `ALLOW_CROSS_ADAPTER` 的放置缓冲，`place_noxa_hr` 是偏移 0 不带该标志的一个（建出即释放）。`gpu_read_fnv*` 是回读缓冲两段内容的 FNV-1a，`gpu_write_fnv*` 是拷进放置缓冲之后经应用的地址读到的两段；没有测到时写 `0xffffffff`。`gpu_read_mismatch`、`gpu_write_mismatch` 是逐字节不一致数，`first_bad` 是两处合起来的第一处不一致的偏移（没有时为 -1）。`map_hr`、`map_fnv` 是偏移 0 的放置缓冲经 `Map` 读回的结果，`map_same=1` 表示映射指针等于应用的地址。没有测到的不一致数写整块字节数（131072），其余没有执行的一步写 `0xffffffff` |
| `mem_existing_wc` | 同上 | 同上，来源内存的保护属性是 `PAGE_READWRITE \| PAGE_WRITECOMBINE`，`desc_cpu` 期望 2。运行时拒绝打开时这一行的 `judged=0`，明细行之后是 `TEST mem_existing_wc SKIP a<序号> reason=open_hr=0x<8 位> object=OpenExistingHeapFromAddress field=protection value=PAGE_READWRITE\|PAGE_WRITECOMBINE`，不判定 |
| `mem_existing_map` | 同上 | 同上，来源内存是 `CreateFileMappingW(INVALID_HANDLE_VALUE, …)` 的匿名映射，`open_hr` 是 `OpenExistingHeapFromFileMapping` 的返回值；除打开入口之外的各步都用 `MapViewOfFile` 的视图作为应用的地址。`map_same` 在 WARP 上是 0：运行时经自己的映射返回指针，不保证等于应用的地址 |

- 每个子测试的明细行之后有一行 `TEST`。判据见 [README](README.md) 的"判定"一节。
- 一个子测试让设备被移除之后，后面的子测试在新设备上运行，之间有两行 `D12P-DEV`；换不出设备的子测试打 `TEST <测试名> FAIL no usable device after <上一个子测试>: recreate hr=0x<8 位> removed=0x<8 位>`。
- 建不成设备时没有 `D12P-MEM` 明细行：二十个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=0x<8 位>`，其中四个紧密对齐项是 `mem_tight_caps`、`mem_tight_info`、`mem_tight_placed` 与 `mem_tight_tex`；`hr` 是建设备的返回值，不计入 `RESULT`。
- 地址是 `GetGPUVirtualAddress` 的原值，按十六进制打印。

## `-gva` 的输出行

`-gva` 输出 `D12P-PROC`、`D12P-ADAPTER`、`D12P-CREATE`、`D12P-DEV`、`D12P-GVA`、`TEST`、`D12P-MODS` 与 `RESULT`。每项一行 `TEST <gva_high|gva_frag> PASS|FAIL|SKIP`，`SKIP` 的原因是 `not_selected`、`wow32` 或 `low_memory`。`D12P-GVA` 的各行：

| 行 | 含义 |
|---|---|
| `a<序号> test=<名> when=<start\|full\|freed> avail_phys_mib=<MiB> avail_commit_mib=<MiB>` | 开头、建满、拆完三个时刻的可用物理内存与可用提交 |
| `a<序号> test=<名> stopped=low_memory avail_phys_mib=<MiB> avail_commit_mib=<MiB> next_mib=<MiB>` | 可用物理内存低于 2 GiB 或可用提交低于"下一块堆加 2 GiB"，停止建堆，本项 `SKIP` |
| `a<序号> test=gva_high heap=<序号> size_mib=<MiB> va=0x<地址>` | 每块堆的大小与 GPU 地址 |
| `a<序号> test=gva_high not_resident=0 first_hr=0x<8 位>` | 第一块带 `CREATE_NOT_RESIDENT` 的堆被拒，改按 256 MiB 不带这一位建 |
| `a<序号> test=gva_high created=<块数> planned=<块数> not_resident=<0\|1> first_fail_index=<序号\|-1> first_fail_hr=0x<8 位> total_mib=<MiB> min_va=0x<地址> max_va=0x<地址> high=<块数> windows=<个数> judged=<0\|1>` | 建堆的汇总：`high` 是地址不小于 `0x200000000` 的块数，`windows` 是这些堆落在几个 4 GiB 窗里，`judged=0` 表示 `-warp`、地址不判 |
| `a<序号> test=gva_high step=rw copy_ok=<0\|1> cs_ok=<0\|1> a_va=0x<地址> b_va=0x<地址> mismatch=<个数> mismatch_a=<个数> mismatch_b=<个数> device_removed=0x<8 位>` | 地址最高的一块上的拷贝与根 SRV/UAV 计算读回 |
| `a<序号> test=gva_frag round=<1..3> small_created=<块数> small_total_mib=<MiB> small_fail_hr=0x<8 位> small_freed=<块数> big_hr=0x<8 位> big_va=0x<地址> big_high=<0\|1> not_resident=<0\|1>` | 每轮的小堆个数与总量、拆掉的个数，以及 126.19 MiB 上传堆的返回码与地址 |

WARP 上实测（电脑，x64）：`D12P-GVA a1 test=gva_high created=11 planned=11 not_resident=1 first_fail_index=-1 first_fail_hr=0x00000000 total_mib=5632 min_va=0x100000000 max_va=0x1500000000 high=10 windows=11 judged=0`，末行 `RESULT pass=2 fail=0 exit=0 skip=0`。

## `-hang` 的输出行

`D12P-HANG` 的 `step=` 与字段：

| `step=` | 字段 | 含义 |
|---|---|---|
| `dred_settings` | `hr=0x<8 位> breadcrumbs=<forced_on\|-> page_fault=<forced_on\|->` | 取 DRED 设置接口的返回值；取到时两项都写 `forced_on` |
| `device` | `hr=0x<8 位> removed=0x<8 位> us=<微秒>` | 建设备的返回值、当时的移除原因与耗时 |
| `existing_heaps` | `hr=0x<8 位> supported=<0\|1>` | `CheckFeatureSupport` 查 `D3D12_FEATURE_EXISTING_HEAPS` 的返回值与是否支持从已有系统内存建堆；`INFO`，不计入。失败时同一格式，`supported=0`。WARP 上实测为 `D12P-HANG a1 step=existing_heaps INFO hr=0x00000000 supported=1` |
| `wbi_support` | `hr=0x<8 位> flags=0x<32 位>` | `CheckFeatureSupport` 查 `D3D12_FEATURE_D3D12_OPTIONS3` 的返回值与 `WriteBufferImmediateSupportFlags` 的各位（每类命令列表一位）；`INFO`，不计入。失败时同一格式。WARP 上实测为 `D12P-HANG a1 step=wbi_support INFO hr=0x00000000 flags=0x0000000f` |
| `open_existing_heap` | `qi_hr=0x<8 位> hr=0x<8 位> bytes=<字节数> size=<字节数> type=<值> cpu_page=<值> pool=<值> flags=0x<32 位>` | 取 `ID3D12Device3` 与 `OpenExistingHeapFromAddress` 的返回值，以及建出的堆的 `SizeInBytes`、`Type`、`CPUPageProperty`、`MemoryPoolPreference` 与 `Flags`；`bytes` 是交给该调用的系统内存字节数（64 KiB）。无法建出堆时改写成 `qi_hr=0x<8 位> hr=0x<8 位> bytes=<字节数> mem=<0\|1>`，`mem` 为系统内存是否已分到，`type`、`cpu_page`、`pool`、`flags` 与 `size` 不出现；`INFO`，不计入。WARP 上实测为 `D12P-HANG a1 step=open_existing_heap INFO qi_hr=0x00000000 hr=0x00000000 bytes=65536 size=65536 type=4 cpu_page=3 pool=1 flags=0x00000421` |
| `hang_submit` | `bound=0x<32 位> mask=0x<32 位> dry=<0\|1> stage=<ok 或失败的一步> submit_hr=0x<8 位>` | 循环上界、下标掩码、是否 `-dry`、建对象与录制到哪一步、提交的返回值 |
| `fence_wait` | `wait_ms=<毫秒> wait=<等待结果> completed=0x<64 位> want=<1\|>=1> saturated=<0\|1> elapsed_ms=<毫秒>` | 等待上限、`WaitForSingleObject` 的返回值、完成事件到达时读到的栅栏值、判据（`-dry` 为 `1`，板上为 `>=1`）、该值是否已是 `0xFFFFFFFFFFFFFFFF`、实际耗时 |
| `fence_after_removed` | `removed_hr=0x<8 位> name=<ok\|device_removed\|device_hung\|device_reset\|other> waited_ms=<毫秒> limit_ms=<毫秒> first=0x<64 位> after=0x<64 位> want=0xffffffffffffffff` | 只板上：轮询结束时 `GetDeviceRemovedReason` 的返回值与名字、从这一步开始到读到移除（或等满）的耗时、等待上限（`-hang` 的超时与 30000 中较小者）、`fence_wait` 读到的值、移除之后再读的值。`-dry` 时为 `INFO skipped=dry`，`hang_submit` 失败时为 `INFO skipped=hang_submit` |
| `dry_value` | `got=0x<32 位> want=0x<32 位> map_hr=0x<8 位>` | 读回的第一个双字、按同一条线性同余式计算出的期望值、映射的返回值 |
| `remove_device` | `qi_hr=0x<8 位> called=<0\|1>` | 只 `-remove`：取 `ID3D12Device5` 的返回值、是否调了 `RemoveDevice` |
| `removed_reason` | `hr=0x<8 位> name=<ok\|device_removed\|device_hung\|device_reset\|other>` | `GetDeviceRemovedReason` 的返回值与名字；`-remove` 时为 `INFO` |
| `breadcrumbs` | `qi_hr=0x<8 位> hr=0x<8 位> nodes=<个数> found=<0\|1> [not_removed=<0\|1>] [count=<个数> last=<个数> op=<操作码> [removed_by_app=1]]` | `QueryInterface` 与取输出的返回值、节点个数、是否按 A 或 W 名字找到 `d12p_hang_list`；`-dry` 时另有 `not_removed`，板上另有计数与操作码，`-remove` 时另有 `removed_by_app=1`。没有找到节点时 `count=0 last=0 op=-1` 是缺省值，不是从节点读出的 |
| `page_fault` | `qi_hr=0x<8 位> hr=0x<8 位> page_fault_va=0x<64 位>` | 取页错误分配信息输出的返回值与地址；`INFO`，不计入 |
| `submit_after_removed` | `alive=1 submissions=2 reason=0x<8 位> name=<名字>` | 移除之后旧队列两次提交都返回、进程仍在，以及原因；`INFO`，不计入 |
| `release` | `refs=<次数>` | 设备最后一次 `Release` 的返回值 |
| `recover` | `elements=<个数> create_hr=0x<8 位> us=<微秒>` | 新设备上读回的元素数与建设备的返回值、耗时；失败时改写成第一个不符的下标、期望与实际 |

- 节点行：`breadcrumbs` 一行之前，运行时交出的每个节点一行 `D12P-HANG a<序号> node=<序号> list_a=<名字> list_w=<名字> queue_a=<名字> queue_w=<名字> list_ptr=<0\|1> queue_ptr=<0\|1> count=<个数> last_ptr=<0\|1> last=<个数> history=<操作码,…> op_at_last=<操作码> match=<0\|1>`。四个名字是命令列表与队列的 `pCommandListDebugNameA`、`…W`、`pCommandQueueDebugNameA`、`…W`，空指针写 `(null)`，非 ASCII、空白与控制字符写 `?`，超过 64 个字符截断并以 `...` 结尾；`list_ptr`、`queue_ptr` 是 `pCommandList`、`pCommandQueue` 是否不为空；`count` 是 `BreadcrumbCount`；`last_ptr` 是 `pLastBreadcrumbValue` 是否不为空，`last` 是它指向的值（为空时写 0）；`history` 是 `pCommandHistory` 的前 8 项（`D3D12_AUTO_BREADCRUMB_OP` 的数值，多于 8 项时以 `,...` 结尾；为空写 `(null)`，`count` 为 0 写 `(empty)`）；`op_at_last` 是 `pCommandHistory[last]`，`last` 不小于 `count` 或没有历史时写 -1；`match` 表示这个节点是否按 A 或 W 名字等于 `d12p_hang_list`。节点行不带 `step=`，不计入 `pass` 与 `fail`。
- 跳过的行写 `a<序号> SKIP reason=<原因>`：`warp_needs_dry`（`-warp` 不带 `-dry`）、`not_this_driver`（硬件适配器上没有装载 `rk3588gpu_umd12.dll`）、`no_watchdog`（看门狗无法启动）。
- 不带 `-dry` 时 `dry_value` 打一行 `INFO skipped=not_dry`，不计入 `pass`。
- 看门狗到时写 `D12P-HANG WATCHDOG step=<当前步> elapsed_ms=<毫秒>` 与 `RESULT pass=? fail=? exit=4`，再以退出码 4 终止进程。
- 每一步的 `PASS` 与 `FAIL` 计入 `RESULT` 的 `pass` 与 `fail`，`INFO` 不计入。
- `existing_heaps`、`wbi_support` 与 `open_existing_heap` 三步都打 `INFO`，失败也只写进本行，不计入 `pass` 与 `fail`。
