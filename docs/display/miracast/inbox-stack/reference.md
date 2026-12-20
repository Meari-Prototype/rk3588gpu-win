# 系统 Miracast 栈的读数工具的参考

- 文档号：`DSP-MIRA-STACK`。

本文件写三个工具的输出行与含义：`kmtprobe miracast` 读显卡一侧的判定，`mira-state.ps1` 汇总无线显示相关的系统状态，旁路探针 `castsim` 不经 Wi-Fi 与接收端重放投屏管线里本驱动负责的部分。职责见 [README.md](README.md)，外部规则与未确认项的出处见 [platform.md](platform.md)。

## kmtprobe miracast

用法（开发板或电脑）：

```
kmtprobe-arm64.exe miracast [-All] [-Want <NOT_SUPPORTED|IHV|MS>]
```

对每个适配器各发两次查询：Miracast 驱动类型（`KMTQAITYPE_QUERY_MIRACAST_DRIVER_TYPE`）与配套驱动名（`KMTQAITYPE_MIRACASTCOMPANIONDRIVERNAME`）。不带 `-Want` 时两个查询的 NTSTATUS 原样输出，不判 PASS 与 FAIL；末行恒为 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。`-All` 把 compute-only 与 display-only 的适配器也列进来，与 `enum` 的 `-All` 相同。带 `-Want` 时另判本驱动那一行，见下文"判定本驱动的一行"。

每个适配器一行（电脑实测，本仓库的开发电脑：五个渲染适配器，系统全部判微软栈、配套驱动名为空；开发板上的读数待取）：

```
MIRACAST adapter=0x00000000:0x00020AF2 ours=0 type=MS nt_type=0x00000000 nt_name=0x00000000 name=""
```

| 字段 | 含义 |
|---|---|
| `adapter` | 适配器的 LUID，`高 32 位:低 32 位` 十六进制 |
| `ours` | 1 = 本项目的渲染适配器。识别方法与 `enum` 相同：私有查询应答的 magic，或驱动描述含 RK3588 与 Mali；display-only 的同族适配器记 0 |
| `type` | 系统给这块适配器的 Miracast 驱动类型：`NOT_SUPPORTED`（0）、`IHV`（1，厂商栈）、`MS`（2，微软栈）；其它数值按十进制原样输出。类型查询失败时输出 `unknown`，此时类型取值无意义 |
| `nt_type` | 类型查询的 NTSTATUS，`0x00000000` = 查询成功 |
| `nt_name` | 配套驱动名查询的 NTSTATUS |
| `name` | Miracast 配套驱动名；查询失败时为空串 |

判读：

- 本驱动不实现厂商 Miracast 栈（[design.md](design.md#设计选择)），因此不会出现 `type=IHV`。
- `type` 反映的是全系统的判定，不是这块适配器自己的属性：内核按虚拟拓扑能力给一个回答，所有适配器得到同一个值。开发板上缺省全是 `NOT_SUPPORTED`，把开关 `PostComp` 置 1 后全是 `MS`（[platform.md](platform.md#开发板读数)）。
- 系统对满足上述条件的适配器给出 `MS`；条件的细节见 [platform.md](platform.md#显卡一侧的判定)。
- 打开适配器失败时，`nt_type` 与 `nt_name` 记打开的 NTSTATUS，`type=unknown`。
- 没有适配器时输出一行 `MIRACAST INFO ... nothing to query`，末行仍是 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0。
- 这一查询不依赖无线网卡，是"显卡一侧的判定"的读法之一；两处判定的关系见 [platform.md](platform.md#显卡一侧的判定)。

### 判定本驱动的一行

`-Want` 给出期望的类型（`NOT_SUPPORTED`、`IHV` 或 `MS`），只判 `ours=1` 的那一行；其余适配器照常只记录。开关 `PostComp` 的读数取服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 的 `PostComp`（DWORD，写成十进制；没有该值时写 `absent`）。

| 情形 | 输出 | 计数与退出码 |
|---|---|---|
| 类型与期望相符 | `MIRACAST PASS adapter=<LUID> want=<期望> got=<类型> PostComp=<读数>` | 记一项通过；末行 `RESULT pass=1 fail=0 skip=0 exit=0` |
| 支持与否不同（期望与读数一个是 `NOT_SUPPORTED`、一个不是） | `ERR kmtprobe case=miracast obj=adapter field=VirtualModeSupport want=<0\|1> got=<0\|1> ctx="PostComp=<读数>,type=<类型>,adapter=<LUID>"` | 记一项失败，退出码 1 |
| 同为支持而类型不同（`IHV` 与 `MS`） | `ERR kmtprobe case=miracast obj=adapter field=MiracastDriverType want=<期望> got=<类型> ctx="PostComp=<读数>,adapter=<LUID>"` | 记一项失败，退出码 1 |
| 类型查询失败 | `ERR kmtprobe case=miracast obj=adapter field=MiracastDriverType want=<期望> got=unknown rc=<NTSTATUS> ctx="PostComp=<读数>,adapter=<LUID>"` | 记一项失败，退出码 1 |
| 没有本驱动的适配器 | `ENV kmtprobe case=miracast obj=adapter field=ours want=1 got=0 ctx="adapters=<n>"` | 前提不满足，不是失败：末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0 |

- 判定之后写一行 `ERRSUM kmtprobe err=<ERR 行数> env=<0\|1> skip=0 repeats=0`。
- 支持与否不同时写 `VirtualModeSupport`：系统的判定只取决于驱动在类型 16 应答里报不报它，本驱动只在 `PostComp` 为 1 时报（[platform.md](platform.md#显卡一侧的判定)），所以 `ctx` 里的 `PostComp` 读数就是原因。开发板缺省时的一行：`want=1 got=0 ctx="PostComp=absent,type=NOT_SUPPORTED,…"`。
- `-Want` 的取值写错、或配在 `miracast` 以外的子命令上，是用法错：退出 2，不打末行。

## mira-state.ps1

只读汇总脚本，源码在 `tools/board/mira-state.ps1`，开发板与电脑都可运行：

```
pwsh -NoProfile -File mira-state.ps1 [-EventMinutes <分钟>]
```

脚本读六节。个别查询失败时输出一行 `ERROR: <节名>: <原因>`，继续读后面的节；末行 `RESULT INFO sections=6 errors=<失败的节数>`，退出码 0；用法错误退出 2。没有无线网卡是正常情况：节 1、节 2 与节 5 按原样写出没有无线接口这一事实，退出码仍为 0。

| 节 | 输出 | 回答的问题 |
|---|---|---|
| 1 | `netsh wlan show drivers` 输出中含 `Wireless Display` 的行 | "支持无线显示"判定，括号里分别写显卡驱动与 Wi-Fi 驱动两项 |
| 2 | `netsh wlan show wirelesscapabilities` 输出中含 `WDI`、`Direct`、`P2P`、`Miracast`、`Channel Switch` 的行 | Wi-Fi 驱动与网卡报告的 Wi-Fi Direct 能力 |
| 3 | 视频编码组件：先写全局注册（`scope=global`）的计数与每个组件，再对每个显示类设备写按适配器注册（`scope="<设备友好名>" key=<驱动软件键>`）的计数与每个组件；每个组件两行，第一行 `mft <组件 GUID> scope=…`，第二行 `name="<名称>" mftflags=<数值> (<位名>)`，计数为 0 时写一行 `none: no component under this category key`；末尾一行 `HardwareMFT present=<yes\|no> key=<路径>`，键在时再写 `EnableEncoders`、`EnableDecoders`、`EnableVideoProcessors` 三行，值不存在写 `absent` | 系统能选到哪些 H.264 编码组件，以及它们注册在哪一处 |
| 4 | 每个 `Get-NetConnectionProfile` 一行：网络名称与类别（public、private、domain authenticated） | 当前网络的连接类别；系统只在可信连接上经现有网络投屏 |
| 5 | `Get-NetAdapter -IncludeHidden` 中名称为 `WLAN*` 的适配器一行：名称、状态、描述 | 无线网卡是否在位、什么状态 |
| 6 | 日志名含 `Miracast`、`WFD`、`WiFiDisplay`、`WiFi-Direct`、`Projection`、`WLAN-AutoConfig` 的事件日志，每条一行 `log <日志名> records=<记录数> enabled=<yes\|no\|n/a>` | 投屏会话的事件记在哪些日志里 |

- `mftflags` 是组件注册的 `MFTFlags` 值，括号里按 `MFT_ENUM_FLAG` 的位名展开（例如 `HARDWARE`）；注册表没有这个值时写 `n/a`。组件的名称取组件键的缺省值。
- 组件的注册位置有两类：全局 `HKLM\SOFTWARE\Classes\MediaFoundation\Transforms`，与按适配器的设备软件键（`HKLM\SYSTEM\CurrentControlSet\Control\Class\<驱动软件键>\MediaFoundation\Transforms`）。本驱动的安装包只写按适配器这一处，全局那一处列出的是系统与其它厂商注册的组件，因此两处都读、分别计数。类别键名不带花括号。
- 读某个设备的驱动软件键失败时写一行 `ERROR: video encoder MFTs: …`，继续读下一个设备，退出码仍为 0。
- 给 `-EventMinutes <n>` 时，节 6 另按日志导出最近 n 分钟的事件，每条事件一行：时刻、日志、事件号、级别、提供者与消息首行。
- 系统语言不是英文时，`netsh` 经管道输出的本地化文本按缺省代码页解出来是乱码，脚本把解码强制成 UTF-8 再收（电脑实测：中文 Windows 上两节都得到英文行）；`netsh` 仍按系统语言输出时，节 1 按原样写出"命令成功但没有匹配行"。本项目开发板的 `netsh` 输出是英文（[platform.md](platform.md#显卡一侧的判定)的开发板实测）。
- 判定的判读见 [design.md](design.md#显卡一侧的判定)；各节回答的未确认项见 [platform.md](platform.md#未确认项与确认方法)。

## castsim

旁路探针，源码在 `mesa/tests/castsim/`，由 `mesa/tests/build-tests.ps1` 编出 ARM64 与 x64 两版。它按开发板实测的投屏宿主调用次序，在一个离屏程序里重放取帧、BGRA 到 NV12 的转换、暂存资源的 `DONOTWAIT` 映射与 H.264 编码，逐帧核对画面上的计数标记。不开窗口、不写注册表、不经 Wi-Fi 与接收端。

```
castsim.exe [-seconds <2..600>] [-width <w> -height <h>] [-adapter <DXGI 序号>] [-encode-frames <0..64>]
            [-manager d3d12|d3d11|none] [-nochild] [-noencode]
```

| 参数 | 缺省 | 含义 |
|---|---|---|
| `-seconds` | 10 | 主循环的时长 |
| `-width`、`-height` | 适配器第一个输出的当前模式，读不到时 1920×1080 | 源帧尺寸，取偶数，不小于 256×192 |
| `-adapter` | 本驱动的适配器 | 按 DXGI 序号改用别的适配器；只对本驱动成立的门槛在别的适配器上记 `INFO` |
| `-encode-frames` | 24 | 留作编码的帧数（每个计数一帧） |
| `-manager` | `d3d12` | 交给编码器的第一种设备管理器；不成时依次换 `d3d11`、`none`，每种都重新激活编码器 |
| `-nochild`、`-noencode` | — | 不起子进程、不编码，对应各项记 `SKIP` |

画面（只在离屏表面上）：底色灰（RGB 192）；左上一个计数标记，外框静止，内部 4×4 黑白块（共 64×64 像素）编 12 位计数与 4 位校验，每 500 ms 变一次；标记右侧两块静止灰阶（RGB 16 与 235）；一块 32×32 像素的白方块每帧平移 2 像素，到边折返。

### 项

每项一行 `TEST <项> PASS|FAIL|SKIP err=<该项 ERR 行数> adapter=<序号> …`。

| 项 | 内容 | `SKIP` 的情形 |
|---|---|---|
| `vpcaps` | 三次 `CreateVideoProcessorEnumerator`（640×480，30000/1001）各配一次 `CheckVideoProcessorFormat`（R8_UNORM、R16_UNORM、R16_UNORM，读数只记录），再建一块 1280×720 的 NV12（渲染目标与着色器资源） | 设备没有视频接口 |
| `convert` | 着色器两遍把共享的 BGRA 画进 NV12 的亮度与色度平面（顶点、几何、像素着色器，几何着色器带 1536 字节的局部数组；像素着色器的色彩系数放在 288 字节的立即数常量表里，按常量缓冲给的色彩空间号读，与投屏宿主的转换着色器同一种读法，表读错时由 `marks` 的灰阶核对查出） | NV12 不能作渲染目标 |
| `map` | NV12 拷进暂存资源（bind 0、misc 0）后逐拍 `DONOTWAIT` 映射：连续忙过 2000 ms 记超时，一次都没映射成记 `never` | — |
| `marks` | 映射出来的每帧解出计数标记并核两块灰阶（BT.709 有限范围，期望 Y 为 29.74 与 217.82，容差 4） | — |
| `vpblt` | 每秒一次 `VideoProcessorBlt` 把 BGRA 转成另一块 NV12，同样核标记与灰阶 | 视频处理器不能输出 NV12 |
| `child` | 子进程打开共享的 NV12 与 BGRA：读 NV12 核计数，对 BGRA 右上角写一块 16×16（值 90），父进程读回 | 子进程报前提不满足 |
| `barrier` | 子进程的用户态驱动日志：对打开来的共享资源写之前有 `SharedSync` 屏障行 | 日志不在（不是本驱动，或日志目录不在） |
| `umd` | 本进程的用户态驱动日志：对自建的暂存资源没有屏障行 | 同上 |
| `encode` | 按本适配器的 LUID 取硬件 H.264 编码器，把留下的帧编码 | 没有硬件编码器、没有留下帧 |
| `decode` | 系统的 H.264 解码器解出各帧，逐帧核计数；PSNR 不低于 `VPC_PSNR_FLOOR_QP30`（`vencprobe_core.h`，33 dB），只在本驱动且编码器接受固定 QP 时判 | 编码没有做或失败 |

### 输出行

| 行 | 含义 |
|---|---|
| `CASTSIM seconds=… encode_frames=… manager=… child=… pid=…` | 开头一行，参数与进程号 |
| `ADAPTER index=… vendor=… luid=… desc="…" <说明>` | 每个 DXGI 适配器一行，选中的一行带 `selected` |
| `SIZE w=… h=… from=<output\|default\|arg>` | 源帧尺寸与来处 |
| `SETUP step=<n> call=<调用> begin`、`… hr=<HRESULT> ms=<毫秒>` | 每个准备步骤的开始与结果，卡住时看门狗按最后一步写原因 |
| `VPFMT …`、`DEVICE …`、`FORMAT …` | 视频处理器格式、转换设备与 NV12 格式支持的读数 |
| `STAT castsim t_ms=… frames=… converted=… copies=… map_tries=… map_ok=… map_busy=… map_busy_run_max=… map_ms_max=… map_timeouts=… marks_ok=… marks_bad=… patches_bad=… count=… vp_blt=… vp_ok=…` | 每秒一行累计读数 |
| `CHILD …`、`CHILDSUM pass=… fail=… skip=… err=… env=… repeats=…` | 子进程的行（父进程转发） |
| `STAT castsim-umd lines=… map_barrier=… map_skip=… update_barrier=… timeouts_max=… tls_created=… tls_large=… tls_kinds=… tls_per_thread_max=… capped=…` | 本进程用户态驱动日志的读数：屏障行、跳过行、线程栈块的新建行（`tls_large` 是 0x4c00000 字节一档的块数） |
| `INFO castsim did not take a 0x4c00000 thread stack block …` | 本次运行没有取到大线程栈块，内核日志里这一档的计数不能说明有上限的复用 |
| `ENUM …`、`ENCODER item=… clsid=… name="…" hardware=…`、`MANAGER kind=…` | 编码器枚举、选中的编码器与接受的设备管理器 |
| `VERIFY frames=… marks_bad=… psnr_min=<Y>/<U>/<V> floor=… qp=…` | 解码核对的读数 |
| `ERR castsim case=<项> obj=… field=… want=… got=… [rc=…] [basis=…] [ctx="…"]` | 结构化的错误行，同一原因只写第一次 |
| `ENV castsim case=adapter …` | 没有本驱动的适配器、又没给 `-adapter`：末行 `RESULT pass=0 fail=0 skip=1 exit=2 reason=no-adapter`，退出码 2 |
| `SKIP castsim case=<项> …` | 跳过的原因 |
| `ERRSUM castsim err=… env=… skip=… repeats=…`、`RESULT pass=… fail=… skip=… exit=…` | 末两行；`exit` 等于进程退出码，有 `FAIL` 时为 1 |

- 看门狗：每个阶段 30 s，主循环另加 `-seconds`。到时写 `ERR castsim case=watchdog obj=process field=stage want=returns got=stuck(<阶段>)`、`ERRSUM` 与末行，进程以 1 结束。
- 映射的截止 2000 ms 按开发板实测定：投屏宿主上下文提交到完成的九成位 264 ms、单个作业最长 266 ms。投屏宿主只出第一帧时，2048 次 `DONOTWAIT` 映射全部报"还在画"，探针在这种情形下判 `map` 为 `never` 并写 `ERR castsim case=map obj=staging-nv12 field=DONOTWAIT`。
