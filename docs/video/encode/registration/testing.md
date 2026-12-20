# MFT 注册的测试：注册片段、驱动包与开发板

本文件说明注册片段文件与生成器的一致性核对（`hmftprobe infcheck`）、带 MFT 的驱动包生成之后的核对，以及安装之后在开发板上的判据。注册值的取值与打包的做法见 [reference.md](reference.md)，设计见 [design.md](design.md)。

- 文档号：`VID-ENC-REG`。

## infcheck

### 命令

在 `rk3588gpu-win` 仓库根目录运行，先构建探针：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only hmftprobe -Src <mesa 源码树>
```

再核对入库的片段：

```
mesa\tests\out\x64\hmftprobe.exe infcheck driver\rk3588gpu-hmft-addreg.inf
```

结果：退出码 0，末行 `hmftprobe infcheck: PASS (17 checks)`。逐项见 [reference.md](reference.md)的"`hmftprobe infcheck`"一节。17 项 = 15 项加 `wow-class-keys`、`wow-inprocserver32` 两项。

负例：把片段复制到临时目录，改一个字节（例如把一行的 `MFTFlags` 值改成 `0x00000006`），再运行同一条命令。结果：退出码 1，末行以 `hmftprobe infcheck: FAIL (` 开头并写出行号，前面有 `info line <行号> file="..."` 与 `info line <行号> generated="..."` 两行，给出两边的整行。

### 核对的两件事

1. 入库的片段与生成器的输出一致：`infcheck` 重新生成片段，两边去掉 `\r` 后逐行比较。因此片段可以入库、生成驱动包时只读它，不需要在生成驱动包的机器上再生成。
2. 注册值的字节与 Media Foundation 的序列化一致：属性仓的大小、开头字节、读回后的四项、再序列化的字节，以及类型数组与 Intel 显卡 INF 的字节对照。

核对用的期望值有两类真实输入：

- 类型数组的字节取自 Intel 显卡 INF 的 `InputTypes`（视频主类型的 16 字节逐字节相同）与各子类型的 GUID。
- `reference-blob` 一项读本机注册表中真实的硬件编码变换的属性仓：类别 `VIDEO_ENCODER` 下第一个 `MFTFlags` 含 `0x4` 且写了 `Attributes` 的变换，读回后再序列化比较。本机没有这样的变换时打印 `skip`，不算失败。

`reference-blob` 只用 `RegOpenKeyExW(..., KEY_READ)` 读键，不写注册表。

### 电脑上的读数

机器是 Windows 11 26100、Intel UHD Graphics 770 与 NVIDIA GeForce RTX 4070 SUPER。

| 日期 | 命令 | 结果 |
|---|---|---|
| 2026-11-26 | `hmftprobe infcheck driver\rk3588gpu-hmft-addreg.inf` | `PASS (17 checks)`；`check blob-size-h264: ok size=226 expected=226`、`check blob-size-hevc: ok size=228 expected=228`、`check wow-class-keys: ok 4 lines: 2 COM class keys per codec under Classes\WOW6432Node\CLSID`、`check wow-inprocserver32: ok 2 codecs: _x86.dll, the same ThreadingModel`、`check reference-blob: ok (4be8d3c0-0515-4a37-ad55-e4bae19af471)` |
| 2026-11-18 | 同上，片段里改一个字节 | 退出码 1，`hmftprobe infcheck: FAIL (text-matches-file line 13)` |

`reference-blob` 取到的是 Intel 的 H.264 编码器 `{4BE8D3C0-0515-4A37-AD55-E4BAE19AF471}`：它的 `Attributes` 值能被 `MFInitAttributesFromBlob` 读回，再序列化与原字节相同。这一读数说明属性仓的字节格式与生成器的写法一致。

## INF 改写的核对项

打包脚本 `tools\build.ps1` 的 `Convert-HmftInf` 在打包时完成 INF 改写，下面列出它保证的行为：

- 静态核对：`Convert-HmftInf` 恰好定义一次，脚本能解析，只在 `-WithHmft` 一段里调用一次。
- 正例：仓库的 `driver\rk3588gpu.inf` 先经 D3D12 的改写函数 `Convert-Umd12Inf`，再经 `Convert-HmftInf`，片段用仓库的 `driver\rk3588gpu-hmft-addreg.inf`，选用的节取三组：`Hmft_Device_AddReg` 一节、`Hmft_Device_AddReg` 与 `Hmft_Global_AddReg` 两节、`Hmft_Device_AddReg` 与 `Hmft_WowDevice_AddReg` 两节（驱动包实际选用的那组）。核对 8 行 `<名> = 1` 各恰好一次且在 `[SourceDisksFiles]` 里、8 行文件名各恰好一次且在 `[Gpu_CopyFiles]` 里、`AddReg` 一行恰好一次且紧跟 `AddReg       = Gpu_Software_AddReg`、`DelReg       = Hmft_Device_DelReg` 一行 0 次、每个选用的节头恰好一次且节的内容与片段相同、结果是 ASCII。`[Hmft_Device_DelReg]` 节头 0 次。删去插入的 17 行、在原位置补回 `DelReg` 一行与 `[Hmft_Device_DelReg]` 整节、去掉末尾追加的节之后，与输入逐字节相同。
- 负例：缺 `[Gpu_CopyFiles]`、缺 `AddReg       = Gpu_Software_AddReg`、已含 `rk3588gpu_hmft_`、片段缺选用的节、片段里选用的节没有条目，五种各抛出异常，消息写出缺的是哪一处；输入里没有 `DelReg       = Hmft_Device_DelReg` 一行、这一行重复两次，两种各抛出异常，消息写出 `Hmft_Device_DelReg` 与找到的行数（`0 time(s)`、`2 time(s)`）；`[Hmft_Device_DelReg]` 节头没有或出现两次，同样各抛出异常并写出次数。
- 缺省 INF 的删除节：仓库 INF 的 `[Hmft_Device_DelReg]` 的键集合（不分大小写）等于片段 `[Hmft_Device_AddReg]` 的四个叶子子键（`MediaFoundation\Transforms\{<CLSID 小写>}` 与 `MediaFoundation\Transforms\Categories\f79eac7d-…\{<CLSID 小写>}`）加上两个 `Classes\CLSID\{<CLSID 大写>}` 父键，再加上片段 `[Hmft_WowDevice_AddReg]` 两种编码的父键（`Classes\WOW6432Node\CLSID\{<CLSID 大写>}`），共 8 个，多出与缺少的键都为空；节里任何一行都不是另一行的祖先——两个视图的 COM 类键各只写父键一行，不列 `…\{<CLSID 大写>}\InprocServer32`。
- 32 位一节：片段 `[Hmft_WowDevice_AddReg]` 恰好 4 行，每行都是 `HKR,Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32` 下的值，没有变换键与类别键。
- 缺省 INF 本身：每个字节小于 `0x80`；`[Gpu_Device.NT]` 里 `DelReg       = Hmft_Device_DelReg` 恰好一行。

直接核对注册片段一致性与打包后盖章 INF 合法性，运行上文 `hmftprobe infcheck` 与下文 `tools\build.ps1 -WithHmft`（内置 `infverif /w /v`）即可。

## 驱动包的核对

带 MFT 的驱动包用以下命令生成（其余参数照 D3D12 的驱动包）：

```
pwsh -NoProfile -File tools\build.ps1 <其余参数> -WithD3d12 -WithHmft -HmftDir <mesa\build.ps1 -Hmft 的产物目录>
```

通过时：

- 末行 `output: <工作树>\out\<时间>`。
- 日志有 `  hmft check: wddm\ carries 2 ARM64X shims + 4 64-bit entities + 2 x86 entities; INF adds 8 files, 1 AddReg line and section(s) Hmft_Device_AddReg, Hmft_WowDevice_AddReg, removes the DelReg line and the whole [Hmft_Device_DelReg] section; still ASCII` 一行，`wddm` 的 `infverif` 一段有 `INF is VALID`，没有 `WARNING` 行，结论行 `infverif ok (rk3588gpu.inf, /w /v, 0 warning(s))`。带 `-WithHmft` 时改写删去 `DelReg       = Hmft_Device_DelReg` 一行与 `[Hmft_Device_DelReg]` 整节，盖章的 INF 里没有这一节。
- 包根有 `hmftprobe.exe`、`hmftenc.exe`，`probe-x64\` 与 `probe-x86\` 各有两者的 x64 版与 x86 版。

不给 `-WithHmft` 时，`wddm\` 里没有上述 8 个文件，盖章的 INF 里没有 `rk3588gpu_hmft_` 与 `Hmft_` 的注册节（只有 `[Hmft_Device_DelReg]` 一节与它的引用），`build-info.txt` 里没有 `hmft` 与 `probe hmft` 行，包根、`probe-x64\` 与 `probe-x86\` 里没有探针。脚本对前一项自行核对：`wddm\` 里出现这 8 个文件之一时停止。

## 开发板判据

在开发板上安装带 MFT 的驱动包（照 `install-resident.ps1` 的做法），以管理员运行以下各步。全部步骤没有可见画面。`<A>` 是 GPU 适配器的软件键，查法：

```
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}" /s /f "RK3588" /d
```

取 `DriverDesc` 为 `RK3588 GPU` 的那个 `000N` 键（旧驱动包是 `RK3588 Mali-G610 GPU` 或 `RK3588 Mali-G610 GPU (WDDM render-only)`，上面的 `/f` 都找得到）。

1. 注册表：

   ```
   reg query "<A>\MediaFoundation\Transforms" /s
   ```

   ```
   reg query "<A>\Classes\CLSID" /s
   ```

   ```
   reg query "<A>\Classes\WOW6432Node\CLSID" /s
   ```

   另核对 `<A>\WOW6432Node` 不存在、`<A>\WOW6432Node\MediaFoundation` 不存在（32 位进程不读这两个位置）。

   通过：两个变换键 `8994db7c-288a-4c62-a136-a3c3c2a208a8` 与 `e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5` 各有 `InputTypes`、`OutputTypes`、`Attributes` 与 `MFTFlags` = `0x4`，类别键下各有一项；两个 CLSID 的 `InprocServer32` 是驱动库目录里 `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll` 的全路径，`ThreadingModel` 为 `Both`。`<A>\Classes\WOW6432Node\CLSID` 下另有两个 CLSID，它们的 `InprocServer32` 是驱动库目录里 `rk3588gpu_hmft_h264_x86.dll`、`rk3588gpu_hmft_hevc_x86.dll` 的全路径，`ThreadingModel` 为 `Both`。`HKLM\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT` 下仍没有值。
2. 枚举与激活（ARM64）：`hmftprobe.exe list -activate`。通过：`0x4`、`0x44` 两组各列出 `name="Microsoft AVC DX12 Encoder HMFT"` 与 `name="Microsoft HEVC DX12 Encoder HMFT"` 两行，`vendor=VEN_50434B52`、`merit=absent`、`tflags=0x4`；`0xC4` 一组不列出（理由见 [../hmft/platform.md](../hmft/platform.md)的"排序与策略过滤"一节）；GPU 适配器的 `MFTEnum2` 列出两个，Microsoft Basic Render Driver 的不列出；每个结果 `activate hr=0x00000000`。虚拟显示器适配器的 `MFTEnum2` 是否列出，按原样记下。
3. 激活（x64 模拟）：`probe-x64\hmftprobe.exe list -activate`。通过：结果同第 2 步。x64 进程经垫片的 ARM64EC 视图装载 `_x64` 实体。
4. 激活（x86，32 位进程）：`probe-x86\hmftprobe.exe list -activate`。通过：`0x4`、`0x44` 两组各列出两个（32 位进程枚举的是不分位数的 `<A>\MediaFoundation\Transforms`），每个结果 `activate hr=0x00000000`。32 位进程按 `<A>\Classes\WOW6432Node\CLSID` 下的 `InprocServer32` 直接装载 `_x86` 实体。
5. 换回不带 MFT 的驱动包：用同一棵树、不带 `-WithHmft` 的驱动包覆盖安装，再做第 1 步的三条 `reg query` 与第 2、4 步。通过：`<A>\MediaFoundation\Transforms` 下没有 `8994db7c-288a-4c62-a136-a3c3c2a208a8` 与 `e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5` 两个变换键，`Categories\f79eac7d-e545-4387-bdee-d647d7bde42a` 下没有这两项，`<A>\Classes\CLSID` 与 `<A>\Classes\WOW6432Node\CLSID` 下没有四个 CLSID；`hmftprobe.exe` 与 `probe-x86\hmftprobe.exe list -activate` 都不再列出 `Microsoft AVC DX12 Encoder HMFT` 与 `Microsoft HEVC DX12 Encoder HMFT`。空的父键是否还在不判。
6. 记下开发板最后停在哪一个驱动包。

第 1～4 步与第 6 步是切片 `VID-ENC-REG:hmft-reg`（同目录 `board-checks.psd1`），在带 MFT 的驱动包上从缺省状态运行，不写开关、不重启：前提读板上实装包的 `build-info.txt`，没有 `hmft addreg` 一行（包不是 `-WithHmft` 出的）时判 `INVALID`。`reg` 一步只读第 1 步的各键与值（变换键的友好名、三个类型与属性值的有无与 `MFTFlags`，四个 `InprocServer32` 另核指向的文件在），`HardwareMFT` 下不能有指向本驱动的值（值的个数只记录：系统或别的组件写的值与本模块无关），并记下实装包的版本（第 6 步）。`list` 一步在三个进程宽度各跑一次包里的 `hmftprobe list -activate`，同一步把逐行的枚举结果按“函数、标志、适配器”汇总成 `OURS-ENUM` 行（本驱动两个 MFT 各出现几次、激活失败几次，适配器是本驱动的、Microsoft Basic Render Driver 还是系统范围）。判据照第 2～4 步：三个进程宽度的 `0x4`、`0x44` 两组各列出两个且激活成功，厂商号、优先级与标志按注册值；ARM64 与 x64 另判 `0xC4` 一组不列出、本驱动每个适配器的 `MFTEnum2` 两组都列出两个且激活成功、Basic Render Driver 上一个也不列出。第 5 步是切片 `VID-ENC-REG:delreg-default`，在换装之后（板上实装的是不带 MFT 的包）运行，切片自己不装包：前提读实装包的 `build-info.txt`，有 `hmft addreg` 一行时判 `INVALID`（那时板上仍是带 MFT 的包）；`reg` 一步只读两个变换键、类别键下两项与四个 CLSID 的 64 位与 32 位视图是否还在（空的父键照原样记下，不判），并读实装 INF（`DEVPKEY_Device_DriverInfPath`，例如 `oem12.inf`）里的 `DelReg       = Hmft_Device_DelReg` 一行与 `[Hmft_Device_DelReg]` 一节——没有这一行时"键不在"说明不了 `DelReg` 起了作用，所以与键一起判；`list` 一步跑电脑上传的 ARM64 `hmftprobe list -activate`（不带 MFT 的包不带探针），要求两个友好名一个也不出现（板上没有别的硬件编码 MFT，见下面的验证记录）。换装在运行切片之前手工完成：先跑 `hmft-reg` 所在的带 MFT 包，再用同一棵树不带 `-WithHmft` 的包覆盖安装。

编码本身的判据（`hmftenc` 的直接驱动与 Sink Writer 两种模式）见 [../hmft/testing.md](../hmft/testing.md)。

判读：

| 现象 | 先查 |
|---|---|
| 第 1 步没有键 | 盖章 INF 里是否有 `AddReg       = Hmft_Device_AddReg,Hmft_WowDevice_AddReg` 一行（驱动包核对的 `hmft check` 一行）；`setupapi.dev.log` 里本驱动包的 `AddReg` 记录 |
| 第 2 步不列出 | 第 1 步的键名大小写与括号是否与片段一致；改为同时选用 `Hmft_Global_AddReg` 一节 |
| 第 2 步列出而激活失败 | `activate hr=` 的原值（`0x80040154` 是找不到类）；`InprocServer32` 的路径是否存在；垫片的两个视图（包根 `umdfwd\peview.ps1`） |
| 第 3 步失败而第 2 步通过 | x64 实体的依赖（`dumpbin /dependents`）；垫片 ARM64EC 视图的 `RKSHIM` 诊断行 |
| 第 4 步列出而激活回 `0x80040154` 或 `0x80070002` | 第 1 步 `<A>\Classes\WOW6432Node\CLSID` 下的键名与 `InprocServer32` 的路径；`0x80070002` 是找不到类文件，通常是 `InprocServer32` 指向的 `_x86.dll` 不在驱动库目录里 |
| 第 5 步变换键还在 | 不带 MFT 的盖章 INF 的 `[Gpu_Device.NT]` 里是否有 `DelReg       = Hmft_Device_DelReg` 一行；`setupapi.dev.log` 里本驱动包的 `DelReg` 记录 |

## 开发板验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1753（带 MFT） | 第 1 步通过：GPU 适配器软件键下两个变换键各有四个值，`MFTFlags` 为 `0x4`，类别键下各一项；两个 CLSID 的 `InprocServer32` 是驱动库目录里 `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll` 的全路径，`ThreadingModel` 为 `Both`；`HardwareMFT` 下没有值。 |
| 2026-11-18 | 30.0.1118.1753（带 MFT） | 第 2、3 步通过：ARM64 与 x64 两种进程里 `MFTEnumEx` `0x4`、`0x44` 各列出两个，`0xC4`、`0x144`、`0x244` 不列出；`MFTEnum2` 在两个本驱动适配器上各列出两个，Microsoft Basic Render Driver 上不列出；各 12 次激活都是 `hr=0x00000000`。 |
| 2026-11-18 | 30.0.1118.1755（同一棵树，不带 MFT，覆盖安装） | 第 5 步：两个变换键与类别键下两项都还在，值不变；两个 CLSID 的 `InprocServer32` 已不在。`hmftprobe list -activate` 仍列出两个 MFT，每次激活 `hr=0x80070002`。缺省驱动包没有删去变换键。 |
| 2026-12-09 | 电脑（不上板） | 缺省驱动包的 INF 在 `[Gpu_Device.NT]` 引用 `DelReg`，删去适配器软件键下 MFT 注册的 8 个键，与注册片段一一对应；单测 `VID-ENC-REG:infcheck` 通过。开发板上第 5 步（不带 MFT 覆盖安装后键已删去）没有重跑 |
| 2026-12-14 | 30.26.1214.1717（同一棵树，不带 MFT，覆盖安装；手工换包） | 第 5 步未通过：`REGDEL h264 transform=absent category=absent clsid64=present clsid86=absent`（hevc 同），`REGDEL inf=oem15.inf delreg=1 section=1`，`MFTGONE avc=0 hevc=0 exit=0`。两个变换键、类别键下两项与 32 位视图的 `Classes\WOW6432Node\CLSID\{…}` 都已删去，只有 64 位视图的两个 `Classes\CLSID\{…}` 还在。当时的删除节对 64 位视图写两行（先 `{…}\InprocServer32`、再 `{…}`），对 32 位视图写一行。证据：切片 `VID-ENC-REG:delreg-default` 的 reg 一步读数 |

`DelReg` 覆盖安装的读数见上表最后一行：装带 MFT 的包、再覆盖装缺省包之后，两个变换键、类别键下两项与 32 位视图的两个 COM 类键都删掉了、`MFTGONE avc=0 hevc=0`，只有 64 位视图的两个 `Classes\CLSID\{…}` 还在——那一轮的 `[Hmft_Device_DelReg]` 对 64 位视图写两行（先 `{…}\InprocServer32` 再 `{…}`）、对 32 位视图写一行。改成两个视图各写一行之后还没有开发板读数；通过时应读到 `REGDEL … clsid64=absent clsid86=absent` 与 `MFTGONE avc=0 hevc=0 exit=0` 两行。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-REG[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/hmftprobe/hmftreg.h`、`gpu-win:driver/rk3588gpu-hmft-addreg.inf`、`gpu-win:umdfwd/mftshim.c` | — |
| `infcheck` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only hmftprobe -Src {mesa-src} && mesa\tests\out\x64\hmftprobe.exe infcheck driver\rk3588gpu-hmft-addreg.inf` | `^hmftprobe infcheck: PASS \(1[67] checks\)$` |
| `hmft-reg` | 切片 | `VID-ENC-REG:hmft-reg` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本模块的三个文件：两个编码的注册值表、入库的注册片段与 COM DLL 的 ARM64X 垫片。`mftshim.c` 同时是[硬件 MJPEG 解码 MFT](../mjpeg-mft/README.md)（`VID-ENC-MJMFT`）的垫片源码，它改动时两个模块的读数都变旧。`hmftprobe.c` 同时是[硬件 MFT](../hmft/README.md)（`VID-ENC-HMFT`）的枚举探针；它的 `inf` 子命令生成的片段与入库的片段由 `infcheck` 逐行比较，片段一变就在 `code` 里体现，因此不写进来。`build-umdfwd.ps1` 与 `tools/build.ps1` 是各组件共用的构建脚本，也不写进来。
- `infcheck` 是上面"infcheck"一节的两条命令：先编 x64 的 `hmftprobe`，再核对入库的片段。本机注册表里有一个写了 `Attributes` 的硬件编码变换时 17 项，没有时 `reference-blob` 一项写 `skip`、不计数，为 16 项。
- `hmft-reg` 是“开发板判据”一节第 1～4 步与第 6 步的切片，要带 MFT 的驱动包。第 5 步（换装不带 MFT 的驱动包之后 `DelReg` 删去各键）要换包，不在切片里。
