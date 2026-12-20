# 硬件 MFT 的 x86 版的测试：电脑自测与开发板判据

本文件说明 x86 实体的构建与核对、32 位注册片段与驱动包的核对，以及开发板上 32 位进程的枚举、激活与编码判据。构建档与注册位置的理由见 [design.md](design.md)；注册值的取值见 [MFT 注册](../registration/reference.md)。

## 电脑自测

### 构建两份 x86 实体

```
pwsh -NoProfile -File mesa\build.ps1 -Hmft -Arch x86 -Src <mesa 源码树> -BuildDir <构建目录>
```

结果：末三行是两份 DLL 的 `产物：…（<n> 字节）` 与 `产物：<输出目录>；source.txt：head <提交>，dirty 0 tracked file(s) modified`，产物在 `mesa\out\<时间>-hmft\x86\msh264enchmft.dll` 与 `msh265enchmft.dll`。两份的 PE 机器类型是 `14C machine (x86)`（`dumpbin /headers`），导出 5 个不带修饰的名字，依赖只有系统 DLL 与 `d3d12.dll`、`dxgi.dll`、`MFPlat.DLL`。

### 三个 x86 探针

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x86 -Only hmftprobe,hmfttest,hmftenc -Src <mesa 源码树>
```

结果：末行 `BUILD-TESTS PASS arch=x86 programs=3 warnings=0 machine=X86`，产物在 `mesa\tests\out\x86\`。探针用 clang-cl 编，与 MFT 实体用不同的工具链。

### 32 位注册片段

`hmftprobe inf` 生成的片段里，`[Hmft_WowDevice_AddReg]` 一节只有 4 行：两种编码各一条 `Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32` 的缺省值（`%13%\rk3588gpu_hmft_<codec>_x86.dll`）与 `ThreadingModel`。变换键与类别键只在 `[Hmft_Device_AddReg]` 写一次。

```
mesa\tests\out\x64\hmftprobe.exe infcheck driver\rk3588gpu-hmft-addreg.inf
```

结果：末行 `hmftprobe infcheck: PASS (17 checks)`。其中 `sections` 要求三节依次是 `[Hmft_Device_AddReg]`、`[Hmft_WowDevice_AddReg]`、`[Hmft_Global_AddReg]`，`wow-class-keys` 要求 32 位节只有 4 行且在 `Classes\WOW6432Node\CLSID` 下，`wow-inprocserver32` 要求两种编码指向 `_x86.dll` 且 `ThreadingModel` 与 64 位一节相同。核对项逐条见 [MFT 注册](../registration/reference.md)的"`hmftprobe infcheck`"一节。

负例：片段里删去一行 32 位 `InprocServer32`、或把它的 CLSID 改成另一个值，`infcheck` 的退出码为 1，`text-matches-file` 与/或 `wow-class-keys` 报出第一处不符。

### 驱动包

```
pwsh -NoProfile -File tools\build.ps1 <其余参数> -WithD3d12 -WithHmft -HmftDir <mesa\build.ps1 -Hmft 的产物目录>
```

通过时：

- `wddm\` 有 `rk3588gpu_hmft_h264_x86.dll` 与 `rk3588gpu_hmft_hevc_x86.dll`，来源是 `<HmftDir>\x86\` 的两份上游产物改名；两份不经垫片，文件版本是 mesa 的版本。
- `probe-x86\` 有 `hmftprobe.exe` 与 `hmftenc.exe`。
- 盖章的 INF 在 `[Gpu_Device.NT]` 里有一行 `AddReg       = Hmft_Device_AddReg,Hmft_WowDevice_AddReg`，文末追加这两节；32 位节只有 `Classes\WOW6432Node\CLSID` 下的键。
- 日志的 `hmft check` 一行写出 `2 ARM64X shims + 4 64-bit entities + 2 x86 entities` 与 `8 files`。
- `tools\build.ps1` 自带的 `infverif /w /v` 通过，0 条警告：`[Hmft_Device_DelReg]` 不再被引用，改写时整节删去。

不给 `-WithHmft` 时，`wddm\` 里没有这两份 x86 DLL，盖章的 INF 不变（只有缺省的删除节引用），`build-info.txt` 没有 `hmft` 行。

### INF 改写核对

打包脚本 `tools\build.ps1` 的 `Convert-HmftInf` 负责核对：8 个文件名各恰好一行、`[Hmft_WowDevice_AddReg]` 只有 4 行都在 `Classes\WOW6432Node\CLSID` 下、缺省 INF 的 `[Hmft_Device_DelReg]` 与两节注册键一一对应（8 个：四个叶子子键与四个 COM 类父键，两个视图的 COM 类键都只写父键一行）。打包时脚本自带的 `infverif /w /v` 与上文的 `hmftprobe infcheck` 可直接验证结果。

## 开发板判据

在开发板上安装带 MFT 的驱动包（照 `install-resident.ps1` 的做法），以管理员运行。`<A>` 是 GPU 适配器的软件键，查法见 [MFT 注册](../registration/testing.md)的"开发板判据"一节。全部步骤没有可见画面。32 位进程的判据用包内 `probe-x86\hmftprobe.exe` 与 `probe-x86\hmftenc.exe`；它们在开发板上经 WoW64 运行。

1. 注册表：

   ```
   reg query "<A>\Classes\WOW6432Node\CLSID" /s
   reg query "<A>\WOW6432Node" /s
   ```

   通过：`<A>\Classes\WOW6432Node\CLSID` 下有两个 CLSID `{8994DB7C-288A-4C62-A136-A3C3C2A208A8}` 与 `{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}`，`InprocServer32` 各是驱动库目录里 `rk3588gpu_hmft_h264_x86.dll`、`rk3588gpu_hmft_hevc_x86.dll` 的全路径，`ThreadingModel` 为 `Both`；`<A>\Classes\CLSID` 下同一对 CLSID 的 `InprocServer32` 是 `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll`。`<A>\WOW6432Node` 不存在：32 位进程不读 `<A>\WOW6432Node\MediaFoundation`，驱动包也不写它。
2. 枚举与激活（32 位进程）：`probe-x86\hmftprobe.exe list -activate`。通过：`0x4`、`0x44` 两组各列出两个编码 MFT（两者与 64 位进程读同一份变换键），每个结果 `activate hr=0x00000000`；32 位进程按 `<A>\Classes\WOW6432Node\CLSID` 下的 `InprocServer32` 直接装载 `_x86` 实体。
3. 编码：`probe-x86\hmftenc.exe -codec h264 -enum -frames 60 -qp 26` 与 `-codec hevc` 各一次，末行 `hmftenc: PASS (...)`。前提是 32 位 D3D12 用户态驱动（`rk3588gpu_umd12_x86.dll`）与上游 MFT 的读回路径在 32 位进程里都正常；探针报出的第一处失败写进判读记录。HEVC 一次另核逐帧语法：验证记录里那次失败（`slice.nal_unit_type is 19, expected <残值>`）是探针的 HEVC 逐帧期望没整体写 `VPC_H265_NOCARE`（现在整个数组按字节写 `0xFF`），不是编码的错；修复后的重跑在 [../hmft/testing.md](../hmft/testing.md)“开发板判据：驱动包中的 MFT”第 7 步，切片 `VID-ENC-HMFT:hevc-x86` 跑步骤本身从电脑上传的三个探针（x86 的 HEVC 与 H.264 各一次、ARM64 的 HEVC 一次作跨架构对照），开关也由该切片写进 `Switches` 并在组末还原。

   本驱动的 D3D12 视频编码缺省关，运行这一步之前先打开下面的开关，再重启 GPU 设备；做完恢复原值。开关与 [D3D12 视频编码器的开发板判据](../../d3d12-video/encoder/testing.md)相同，下表四项同时满足才报编码，这里写明每个值所在的键：

   | 键 | 值 | 取值 | 用途 |
   |---|---|---|---|
   | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` | `VideoEnable` | 1（取 2 时只对这一次启动生效，驱动读后写回 0） | 视频单元上电，`0xE08` 报视频开、正在运行 |
   | 同上 | `VideoEnc` | 1 或 2（2 同样只对这一次启动生效） | 编码核 0 上电，内核报告 VEPU580 的节点 |
   | 同上 | `HwSch` | 0（驱动包的 INF 写 1，所以要先改成 0） | 硬件调度生效时编码核不上电，VEPU580 没有节点 |
   | 适配器键 `<A>` | `VideoEncodeH264`、`VideoEncodeHevc` | 1 | 两种编码的专利开关，缺省关；D3D12 用户态驱动经 `KMTQAITYPE_QUERYREGISTRY` 读 |

   不设这些开关时，32 位与 64 位进程同样得到 `d3d12 encoder codec <codec> supported=0 hr=0x00000000`，其后一行 `INFO the RK3588 driver reports the D3D12 <codec> encoder only when ...`，D3D12 用户态驱动日志的 `video: caps summary` 一行写 `VEPU580=0` 与 `enc-h264-switch=missing(0) enc-hevc-switch=missing(0)`，`video: caps verdict` 一行写 `encode=0`。这是驱动按设计不报编码，不是 32 位一侧的缺陷。

   32 位进程读开关的结构与 64 位相同：`D3DDDI_QUERYREGISTRY_INFO` 只含 4 字节的成员与定长的 `ValueName`，`OutputDword` 在偏移 544，整个结构 552 字节，32 位、x64 与 ARM64 三种目标的编译期核对都成立 [SDK: `shared/d3dukmdt.h`:2219]。`D3DKMT_ALIGN64` 在 Windows 上展开为空 [SDK: `shared/d3dukmdt.h`:278]，查询结构里只有 `D3DKMT_QUERYADAPTERINFO.pPrivateDriverData` 一个指针，由 WoW64 换算，私有数据的布局两边相同，不需要换算。依据是头文件同处的注释 "The WOW64 thunking layer will handle translation"，系统的换算代码没有核对 [推断]。本驱动的内核部分不处理 `KMTQAITYPE_QUERYREGISTRY`，这项查询由 dxgkrnl 回答，内核驱动里也没有区分 32 位调用方的代码。
4. 换回不带 MFT 的驱动包：用同一棵树、不带 `-WithHmft` 的驱动包覆盖安装，再做第 1、2 步。通过：`<A>\Classes\WOW6432Node\CLSID` 与 `<A>\Classes\CLSID` 下都不再有这两个 CLSID，`probe-x86\hmftprobe.exe list -activate` 不再列出两个编码 MFT。

判读：

| 现象 | 先查 |
|---|---|
| 第 1 步 `<A>\Classes\WOW6432Node\CLSID` 没有键 | 盖章 INF 里是否有 `AddReg       = Hmft_Device_AddReg,Hmft_WowDevice_AddReg` 一行与 `[Hmft_WowDevice_AddReg]` 一节；`setupapi.dev.log` 里本驱动包的 `AddReg` 记录 |
| 第 2 步列出而 `activate hr=0x80040154` | `<A>\Classes\WOW6432Node\CLSID` 下的键名与 `InprocServer32` 的路径；`_x86.dll` 是否在驱动库目录 |
| 第 2 步列出而 `activate hr=0x80070002` | `InprocServer32` 指向的类文件不存在；`_x86.dll` 的文件名与包内名是否一致 |
| 第 2 步不列出 | 变换键是否只在 `<A>\MediaFoundation\Transforms` 下（32 位进程不读 `<A>\WOW6432Node\MediaFoundation`）；本进程是否先解锁了异步 MFT |
| 第 3 步 `supported=0 hr=0x00000000` | 上面表里的开关是否都已打开、GPU 设备是否已重启；D3D12 用户态驱动日志的 `video: caps summary` 一行里 `VEPU580=` 的节点序与 `enc-h264-switch=`、`enc-hevc-switch=` 的原因短词，`video: caps verdict` 一行的 `encode=`。同一组开关下 ARM64 报编码、x86 不报时，比较两个架构的这两行 |
| 第 3 步失败 | 探针的首行失败原因；`rk3588gpu_umd12_x86.dll` 是否随包安装；本机的 `MFVideoFormat` 协商结果 |

## 验证记录

| 日期 | 对象 | 结论 |
|---|---|---|
| 2026-11-26 | 测试 MFT 的 32 位注册（`hmftprobe register` 写的三份键，x86 进程） | 变换键与类别键放 `<A>\WOW6432Node\MediaFoundation`、CLSID 放 `<A>\Classes\WOW6432Node\CLSID` 时，11 次枚举（`0x4`、`0x44` 与两个 GPU 适配器的 `MFTEnum2`）都不列出；改把变换键与类别键放 `<A>\MediaFoundation`、CLSID 仍放 `<A>\Classes\WOW6432Node\CLSID` 时 6 次枚举都列出，每次 `activate hr=0x00000000 merit=absent async=1 dynfmt=1`；CLSID 放 `<A>\WOW6432Node\Classes\CLSID` 时 6 次列出而每次 `activate hr=0x80070002`。 |
| 2026-11-26 | 电脑：`hmftprobe infcheck driver\rk3588gpu-hmft-addreg.inf` | `PASS (17 checks)`；`check wow-class-keys: ok 4 lines: 2 COM class keys per codec under Classes\WOW6432Node\CLSID`、`check wow-inprocserver32: ok 2 codecs: _x86.dll, the same ThreadingModel`、`check reference-blob: ok (4be8d3c0-0515-4a37-ad55-e4bae19af471)`。 |
| 2026-11-26 | 电脑：INF 改写单测（`Convert-HmftInf` 组） | 三组选用节（含 `Hmft_Device_AddReg` + `Hmft_WowDevice_AddReg`）全部通过，缺省 INF 的删除节与两节注册键一一对应 10 个（当轮删除节 10 行；此后改成 8 行：两个视图的 COM 类键各只列父键一行，见 [../registration/reference.md](../registration/reference.md) 的"缺省 INF 删去的键"）。 |
| 2026-11-26 | 30.0.1126.1606，开发板：`probe-x86\hmftenc.exe -codec h264 -enum -frames 60 -qp 26` 与 `-codec hevc`，没有打开编码开关（`Parameters` 下只有 `VideoEnable` = 1） | 两次都是 `d3d12 encoder codec <codec> supported=0 hr=0x00000000`、末行 FAIL；32 位一侧的驱动日志没有取回。同包 ARM64 与 x64 的 `d3d12probe -vcaps` 同样 `encode=0`，驱动日志写 `VEPU580=0` 与 `enc-h264-switch=missing(0) enc-hevc-switch=missing(0)`。按开关缺失判读，打开开关后的读数待取 |
| 2026-11-26 | 电脑：`D3DDDI_QUERYREGISTRY_INFO` 的布局，clang-cl 对 i686、x86_64、aarch64 三个目标编译期核对 | 三个目标都成立：`QueryFlags` 偏移 4、`ValueName` 8、`ValueType` 528、`PhysicalAdapterIndex` 532、`OutputValueSize` 536、`Status` 540、`OutputDword` 544，结构 552 字节，接 8 字节尾部的查询块 560 字节 |
| 2026-11-26 | 电脑：`tools\build.ps1 -WithD3d12 -WithHmft` | `wddm\` 比同参数不带 `-WithHmft` 的包多 8 个文件（含两份 `_x86.dll`），盖章 INF 多 `[Hmft_Device_AddReg]` 与 `[Hmft_WowDevice_AddReg]` 两节，`infverif /v` 通过。 |
| 2026-11-27 | 30.0.1127.640，开发板：第 3 步，按上表打开 `VideoEnable`、`VideoEnc`、`VideoEncodeH264`、`VideoEncodeHevc`（`HwSch` 不存在），重启 GPU 设备 | 驱动日志 `node-map ... VEPU580=2 ... enc-h264-switch=on(1) enc-hevc-switch=on(1)`、`video: caps verdict ... encode=1`。`-codec h264`：`hmftenc: PASS (codec=h264 frames=60 activation=enum adapter=0x50434B52)`，通过。`-codec hevc`：`ENCODE codec=hevc frames_in=60 frames_out=60 bytes=9909 first_clean_point=1`，末行 `hmftenc: FAIL (HEVC frames 0..19: slice.nal_unit_type is 19, expected 48788584 (frame 0))`；探针给 HEVC 逐帧期望赋值时只写了片类型、POC 与 QP，NAL 类型一项没有初始化，期望值是残值。HEVC 一项按探针缺陷判读。探针的 HEVC 逐帧期望整体写 `VPC_H265_NOCARE`（`hmftenc.c` 的 `VerifySyntax`），重跑见切片 `VID-ENC-HMFT:hevc-x86`（[../hmft/testing.md](../hmft/testing.md) 第 7 步）。同包 ARM64 两条都 `PASS`；x86 与 ARM64 `d3d12probe -vcaps -expect-h264e on -expect-hevce on` 都 `RESULT pass=16 fail=0` |
