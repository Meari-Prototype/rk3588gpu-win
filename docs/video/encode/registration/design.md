# MFT 注册的设计：键值、位置、片段文件与生成器

本文件写本项目为两个硬件视频编码 MFT 写入的注册值、写在哪里、为什么这样写，以及注册名上的垫片、注册片段文件与生成器。系统规则见 [platform.md](platform.md)，逐项取值见 [reference.md](reference.md)，核对方法见 [testing.md](testing.md)。

- 文档号：`VID-ENC-REG`。

## 写入的键值

两个 MFT 各一套：H.264 的 CLSID 是 `{8994DB7C-288A-4C62-A136-A3C3C2A208A8}`，HEVC 是 `{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}`。下表以 `<codec>` 代指 `h264` 或 `hevc`，`<CLSID 小写>` 与 `<CLSID 大写>` 是该 CLSID 的两种文本形式。

| 项 | 子键（`HKR` 指 GPU 适配器的软件键） | 值名 | 标志 | 取值 |
|---|---|---|---|---|
| COM 类 | `Classes\CLSID\{<CLSID 大写>}\InprocServer32` | 缺省值 | `0x00000000` | `%13%\rk3588gpu_hmft_<codec>.dll` |
| COM 类 | 同上 | `ThreadingModel` | `0x00000000` | `Both` |
| 变换键 | `MediaFoundation\Transforms\<CLSID 小写>` | 缺省值 | `0x00000000` | 该编码的友好名 |
| 变换键 | 同上 | `InputTypes` | `0x00000001` | 96 字节：视频主类型加 NV12、P010、AYUV 三个子类型 |
| 变换键 | 同上 | `OutputTypes` | `0x00000001` | 32 字节：视频主类型加 H.264 或 HEVC 子类型 |
| 变换键 | 同上 | `Attributes` | `0x00000001` | 属性仓的序列化：厂商号 `VEN_50434B52`、URL 为友好名、`MF_SA_D3D11_AWARE` = 1、`MF_SA_D3D12_AWARE` = 1；H.264 226 字节，HEVC 228 字节 |
| 变换键 | 同上 | `MFTFlags` | `0x00010001` | `0x00000004`（只有 `MFT_ENUM_FLAG_HARDWARE`） |
| 类别键 | `MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\<CLSID 小写>` | 无 | `0x00000010` | 只建键 |

- 不写 `MFT_CODEC_MERIT_Attribute`：没有 OPM 证书时写了会使 `ActivateObject` 失败（见 [../hmft/platform.md](../hmft/platform.md)的"激活与优先级核验"一节）。
- 不写 `EnableEncoders`：该键供整机厂商使用（见 [../hmft/platform.md](../hmft/platform.md)的"证书与优先级的约束范围"一节）。
- 不给 CLSID 键写缺省值（友好名）：上游的 `WriteClassToRegistry` 只写 `InprocServer32` 的两项。
- 注册名是 ARM64X 垫片 `rk3588gpu_hmft_<codec>.dll`，见下面"垫片"一节。

## 为什么写在 GPU 适配器的软件键下

1. 相机 Device MFT 的说明页规定 MFT 与 COM 类都注册在设备软件键下，给出改前与改后的对照，并说明这样"避免创建全局注册表键，从而保持驱动包隔离"[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\stream\dmft-design.md:391]。
2. Windows 驱动要过 `infverif /w`，它同时检查通用 INF 与驱动包隔离；通用 INF 的 `AddReg` 只许 `HKR`，例外是 COM 与硬件 MFT 的全局位置[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\using-a-universal-inf-file.md:16-62]。通用 INF 的规则允许这两类全局位置，但 `/w` 的驱动包隔离检查把 `HKCR` 下的键报成 1320、1321：把 `[Hmft_Global_AddReg]` 一节也附进盖章的 INF 时，`infverif` 报

   ```
   ERROR(1320) in ...\rk3588gpu.inf, line 252: Registry root 'HKCR\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}\InprocServer32' is not isolated to HKR.
   ERROR(1321) in ...\rk3588gpu.inf, line 252: Registry root (HKCR\MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8) of value 'Attributes' is not isolated to HKR.
   ```

   并以退出码 1627 结束 [本机实测，`infverif` 10.0.26100.6584]。因此驱动包只引用 `[Hmft_Device_AddReg]` 一节。
3. 设备卸载时设备软件键随之删除，系统上不留指向已删除驱动库目录的注册。
4. 上游的两个 CLSID 是 Microsoft 的值；写进全局 `HKCR` 会与系统中的同名类混在一起。
5. 开发板实测：把测试 MFT 的变换键、类别键与 COM 类只复制到 GPU 适配器的软件键下，它在 `MFTEnumEx` 的 `0x4`、`0x44` 两组与本驱动两个适配器的 `MFTEnum2` 里都列出，`ActivateObject` 返回 `S_OK`；全局的键删除之后它不再列出。读数见 [platform.md](platform.md)的"写在哪个位置"一节。
6. 限制：说明页没有写 Media Foundation 是否读取设备软件键，这一点的依据只有开发板读数与电脑上 Intel 适配器软件键里存在同样两组键的观察[推断]。

## 两节与选用的节

片段文件里有两节：

| 节 | 前缀 | 用途 |
|---|---|---|
| `[Hmft_Device_AddReg]` | `HKR` | 注册在 GPU 适配器的软件键下。缺省用它。 |
| `[Hmft_Global_AddReg]` | `HKCR` | 注册在本机全局的类与变换键。只在设备软件键下不被枚举时改用它。 |

- 两节的差别只有前缀与 `InprocServer32` 的标志：`HKR` 写 `0x00000000`（`REG_SZ`），`HKCR` 写 `0x00020000`（`REG_EXPAND_SZ`），照 Intel 显卡 INF 的两半。
- 驱动包的生成步骤用一个节的清单决定引用哪几节，清单只含 `[Hmft_Device_AddReg]`。依据是上一节第 5 条的开发板读数。
- 改用全局一节时要放弃 `infverif /w` 的隔离一项，并在 `HKLM\SOFTWARE\Classes` 下留下键；决定这一步的依据是开发板上"只写在设备软件键下不被枚举或激活失败"的读数。

## 覆盖安装时删去 MFT 注册

开发板实测：从带 MFT 的驱动包覆盖安装到不带 MFT 的驱动包之后，GPU 适配器软件键下的变换键与类别键仍在，MFT 仍被列出而激活失败（见 [platform.md](platform.md)的"驱动更新与卸载之后"一节）。做法：

1. 仓库里的 `driver\rk3588gpu.inf`（不带 MFT 的缺省包）在 `[Gpu_Device.NT]` 里 `AddReg       = Gpu_Software_AddReg` 一行之后引用 `DelReg       = Hmft_Device_DelReg`。`[Hmft_Device_DelReg]` 一节列出 `[Hmft_Device_AddReg]` 写入的四个叶子子键（两个类别键、两个变换键）、两个 `Classes\CLSID\{<CLSID 大写>}` 父键与 32 位视图的两个 `Classes\WOW6432Node\CLSID\{<CLSID 大写>}` 父键，共 8 个（逐项见 [reference.md](reference.md)）。两个视图的 COM 类键都只写父键一行、不写它下面的 `InprocServer32`：说明页没有写删除一个仍有子键的键时是否连子键一起删除，开发板读数表明会连子键一起删——包 `30.26.1214.1717` 覆盖安装之后，只写一行的 32 位视图两个键都不见了，而先写子键一行、再写父键一行的 64 位视图反而把父键留下（见 [testing.md](testing.md) 的"开发板验证记录"）。
2. 空的父键 `MediaFoundation`、`MediaFoundation\Transforms`、`MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a`、`Classes\CLSID` 与 `Classes\WOW6432Node\CLSID` 不删：无法确认其中有没有别的组件写的项；空键不会使 MFT 被列出。
3. 带 MFT 的包由 `tools\build.ps1 -WithHmft` 改写盖章的 INF 时删去 `DelReg       = Hmft_Device_DelReg` 一行引用；`[Hmft_Device_DelReg]` 一节随之整节删去（没有引用的节不执行，留着只让 `infverif` 报 `WARNING(2083)`，而本项目的 INF 有警告即生成失败）。理由：说明页没有写同一安装节里 `DelReg` 与 `AddReg` 的先后，带 MFT 的包里没有 `DelReg`，就不依赖这一次序。
4. 代价：从一个带 MFT 的包升级到另一个 CLSID 不同的带 MFT 的包时，旧的键不删。两个 CLSID 是上游固定的值。
5. `[Hmft_Device_DelReg]` 的键与注册片段 `[Hmft_Device_AddReg]` 的键一一对应，由打包脚本的 INF 改写单测核对：片段换了 CLSID 而 INF 没有跟上时单测失败。

## 键名的大小写

- 变换键与类别键里的 CLSID 小写、不带大括号：`MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8`。
- COM 类键里的 CLSID 大写、带大括号：`Classes\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}`。
- 注册表键名不区分大小写；两种形式照 Intel 显卡 INF 的写法，便于与别的驱动的键对照，也让生成驱动包时的比对能够逐字比较。

## 垫片

注册名是 ARM64X 垫片 `rk3588gpu_hmft_<codec>.dll`。源码是 `umdfwd\mftshim.c`，由 `umdfwd\build-umdfwd.ps1` 的通用路径构建：

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <ARM64 实体> -X64Dll <x64 实体> -OutputName rk3588gpu_hmft_<codec>.dll -Arm64Target rk3588gpu_hmft_<codec>_arm64.dll -X64Target rk3588gpu_hmft_<codec>_x64.dll -ShimSource mftshim.c -Kind mft -RequiredExport DllGetClassObject,DllCanUnloadNow
```

为什么要 ARM64X：x64 模拟进程无法装载纯 ARM64 映像（错误 193），而 ARM64 进程与 x64 模拟进程读同一个 64 位注册视图，注册名只能有一个。垫片的原生视图装载同目录的 `_arm64` 实体，ARM64EC 视图装载 `_x64` 实体，两个视图的代码与实体名在编译期确定；垫片按全路径装载实体，驱动包原地升级后不会复用旧目录里的同名实体。共用的装载、诊断与初始化代码在 `umdfwd\shimcore.h`。

五个导出与实体的导出逐个相同，全部由垫片自己实现：

| 导出 | 垫片的行为 | 实体缺失时 |
|---|---|---|
| `DllGetClassObject` | 转调实体 | 置 `*ppv` 为 `NULL`，返回 `E_UNEXPECTED`（`0x8000FFFF`） |
| `DllGetActivationFactory` | 转调实体 | 置 `*factory` 为 `NULL`，返回 `E_UNEXPECTED` |
| `DllCanUnloadNow` | 实体已装载时转调实体；实体未装载时直接返回 `S_OK`，不触发装载 | 返回 `S_OK`（垫片没有建过对象，可以卸载） |
| `DllRegisterServer` | 不转调，写一行 `RKSHIM` 诊断，返回 `SELFREG_E_CLASS`（`0x80040201`） | 同左 |
| `DllUnregisterServer` | 同上 | 同左 |

- 原型：`DllGetClassObject`、`DllCanUnloadNow` 照 SDK 的 `combaseapi.h`，其余三个照上游前端；64 位 Windows 上 `STDAPI` 的调用约定就是缺省调用约定。ARM64EC 视图调用 x64 实体时，编译器按完整原型生成出口转换，因此原型不能省略。
- `DllCanUnloadNow` 只回答能否卸载：COM 卸载空闲的进程内服务器时逐个调用它，它只报告有没有存活的对象。垫片用 `InitOnceBeginInitialize` 的 `INIT_ONCE_CHECK_ONLY` 只查初始化是否已完成，不开始初始化；初始化未完成时垫片没有交出过对象，返回 `S_OK`。微软的 MFT 样例同样只按类工厂的锁计数回答 [参考: ext-src\ms-classic-samples-mft-grayscale\dllmain.cpp:68-78]；Media Foundation 的 COM 规则见 [参考: ext-src\ms-win32-medfound\desktop-src\medfound\media-foundation-and-com.md:144]。
- 实体对未知 CLSID 返回 `CLASS_E_CLASSNOTAVAILABLE`（`0x80040111`），与垫片自身的 `E_UNEXPECTED` 不同：前者说明实体已装载并执行，后者说明垫片没有装载到实体。
- 两个注册导出固定返回失败：注册只经驱动包的 INF 一条路径。上游的 `DllRegisterServer` 会按 `0x6` 与 `VEN_1414` 在全局 `HKCR` 另注册一份，且取自身路径的判断写反。因此对垫片运行 `regsvr32` 时返回失败，诊断行写明注册由 INF 完成。
- 电脑上演练装载与"实体缺失"的负例由 `build-umdfwd.ps1` 完成：`shimcheck-x64 -mft` 调用 `DllGetClassObject` 并传入空 CLSID，期望 `0x80040111` 且同目录实体已装载；移走实体后，同一调用应返回 `0x8000FFFF`，并捕获到 `RKSHIM` 诊断行。

## 片段文件入库

- 片段文件是 `driver\rk3588gpu-hmft-addreg.inf`，由 `hmftprobe inf` 生成后入库。生成驱动包时只读取它，不运行生成器。
- 理由：注册值在审阅 `git diff` 时可见；生成驱动包不依赖电脑上的 Media Foundation；`hmftprobe infcheck` 保证入库的文件与生成器一致（重新生成后逐字节比较）。
- 片段不是完整的 INF：它没有版本节、厂商节与安装节，只有两个 `AddReg` 节。驱动包的生成步骤把选定的节追加到盖章的 `rk3588gpu.inf`，给 `[Gpu_Device.NT]` 加一行 `AddReg` 引用这些节，并删去同一节里的 `DelReg       = Hmft_Device_DelReg` 一行。
- 文件是 ASCII、行尾 `\n`、注释是英文；文件开头一行说明注释有意保持英文。二进制值写成逗号分隔的两位大写十六进制，照 Intel 显卡 INF。

## 生成器

- 生成器是 `hmftprobe` 的两个子命令：`hmftprobe inf` 把片段写到标准输出，`hmftprobe infcheck <文件>` 核对。
- 取值不手写：属性仓经 `MFCreateAttributes` 与 `MFGetAttributesAsBlob` 生成并序列化；类型数组由 `MFT_REGISTER_TYPE_INFO` 按内存次序写出。因此注册值与 DLL 里类工厂接受的 CLSID、上游的输入输出类型出自同一份表（`mesa\tests\hmftprobe\hmftreg.h`）。
- 不用 WDK 的 `reg2inf.exe`：`/dll` 模式要执行上游的 `DllRegisterServer`，它写的是上游的标志与厂商号，并且取自身路径的判断写反；`/key` 模式要先在电脑上写注册表。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 由驱动包的 INF 用 `AddReg` 注册 | Intel 与 NVIDIA 的显卡 INF 都这样做；安装时不执行驱动包里的代码 | 调 DLL 的 `DllRegisterServer`（`regsvr32`） | [参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1823-1841]；上游取路径的判断写反 [参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\dllmain.cpp:245-246] |
| 只写 GPU 适配器的软件键（`HKR`） | 设备软件键随设备卸载删除；过 `infverif /w`；不写全局的 Microsoft CLSID | 照 Intel 写 `HKR` 与 `HKCR` 两遍；照 NVIDIA 只写 `HKCR` | 见"为什么写在 GPU 适配器的软件键下"一节 |
| 标志只写 `MFT_ENUM_FLAG_HARDWARE`（`0x4`） | 注册时同步、异步、硬件三个标志互斥；带证书的硬件编码器都写 `0x4` | 照上游写异步加硬件（`0x6`） | [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\ne-mfapi-_mft_enum_flag.md:127] |
| 厂商号写 `VEN_50434B52` | 只归到本驱动的适配器；本驱动适配器的 DXGI `VendorId` 是 `0x50434B52` | 照上游写 `VEN_1414` | 见 [../hmft/platform.md](../hmft/platform.md)的"按适配器枚举"一节 |
| COM 类只写 `InprocServer32` 的缺省值与 `ThreadingModel` | 与上游 `WriteClassToRegistry` 相同；类键缺省值不影响激活 | 照 Intel、NVIDIA 给 CLSID 键写友好名 | [参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\dllmain.cpp:135-214] |
| 片段入库，生成驱动包时只读它 | 注册值在 `git diff` 里可见；生成驱动包不依赖 Media Foundation；`infcheck` 核对一致 | 生成驱动包时运行生成器 | 见"片段文件入库"一节 |
| 生成器放进 `hmftprobe`，用 Media Foundation 的公开函数取字节 | 该程序已链 `mfplat`，已有类型表与属性仓的代码；不手写属性仓的格式 | 另建一个程序；用 `reg2inf.exe` | [参考: ext-src\ms-sdk-api-mf\sdk-api-src\content\mfapi\nf-mfapi-mftregister.md:171] |
| 片段同时给 `HKR` 与 `HKCR` 两节 | 改选时不必重新生成，只需改生成驱动包时引用的节 | 只给 `HKR` 一节 | 见"两节与选用的节"一节 |
| 缺省 INF 用 `DelReg` 删去 MFT 注册，带 MFT 的 INF 删去这条引用 | 覆盖安装不删旧的 `AddReg` 键（开发板实测）；带 MFT 的 INF 里没有 `DelReg`，不依赖同一节里两条指令的先后 | 两种包都引用 `DelReg`，依赖"先删后加"（没有原文）；不删，靠设备卸载清除（覆盖安装时 MFT 仍被列出而激活失败） | 见"覆盖安装时删去 MFT 注册"一节；[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-delreg-directive.md:115] |
| `DelReg` 写在设备安装节，不改用通用 INF 允许的做法 | 驱动包按 `infverif /w /v` 核对、不要求 `/u`，设备安装节的 `DelReg` 在 `/w /v` 下通过；NVIDIA 的显卡 INF 在设备安装节里同样写 `DelReg` | 不删残留的键 | [参考: ext-src\vendor-gpu-inf\nv_dispig.inf:1041,9878] |
| 两个视图的 COM 类键都只写父键一行 | 开发板实测：只写父键一行时连它下面的 `InprocServer32` 一起删（32 位视图一直这么写，删干净了）；先写子键一行、再写父键一行的两行反而留下父键（包 `30.26.1214.1717` 的覆盖安装读数）。改后的写法还没有开发板读数 | 64 位视图写两行（子键 + 父键）；给父键行加 `FLG_DELREG_KEYONLY_COMMON`（`0x2000`，说明页对它的解释是"Delete the entire subkey"，本机没有板上读数支持，只有它一条时也不必用） | 见"覆盖安装时删去 MFT 注册"一节；[参考: ext-src\windows-driver-docs-stream\windows-driver-docs-pr\install\inf-delreg-directive.md:86,89,93-94] |
