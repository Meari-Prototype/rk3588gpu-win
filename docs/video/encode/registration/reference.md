# MFT 注册的取值与工具

本文件逐项列出注册片段里的键与值、属性仓的字节格式，以及生成与核对用的两个子命令。写在哪里的理由见 [design.md](design.md)，系统规则见 [platform.md](platform.md)。

- 文档号：`VID-ENC-REG`。

## 两个编码的固定值

| 编码 | CLSID | 友好名（也是 URL 属性的值） | 上游产物 | 注册名（64 位视图，ARM64X 垫片） | 注册名（32 位视图） | 三份实体 | 输出子类型 |
|---|---|---|---|---|---|---|---|
| H.264 | `{8994DB7C-288A-4C62-A136-A3C3C2A208A8}` | `Microsoft AVC DX12 Encoder HMFT` | `msh264enchmft.dll` | `rk3588gpu_hmft_h264.dll` | `rk3588gpu_hmft_h264_x86.dll` | `rk3588gpu_hmft_h264_arm64.dll`、`rk3588gpu_hmft_h264_x64.dll`、`rk3588gpu_hmft_h264_x86.dll` | `MFVideoFormat_H264` |
| HEVC | `{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}` | `Microsoft HEVC DX12 Encoder HMFT` | `msh265enchmft.dll` | `rk3588gpu_hmft_hevc.dll` | `rk3588gpu_hmft_hevc_x86.dll` | `rk3588gpu_hmft_hevc_arm64.dll`、`rk3588gpu_hmft_hevc_x64.dll`、`rk3588gpu_hmft_hevc_x86.dll` | `MFVideoFormat_HEVC` |

- CLSID 与友好名出自上游源码，DLL 的类工厂只接受这个 CLSID[参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\dllmain.cpp:34-41]。
- 输入类型三种，次序照上游：NV12、P010、AYUV；输出类型一种[参考: mesa\src\mesa-26.0.8\src\gallium\frontends\mediafoundation\hmft_entrypoints.cpp:57-67]。
- 上游产物名出自上游的构建脚本[参考: mesa\src\mesa-26.0.8\src\gallium\targets\mediafoundation\meson.build:56]。

## 注册值逐项

`HKR` 指 GPU 适配器的软件键。表里的标志是 `AddReg` 行的第 4 个字段。

| 子键 | 值名 | 标志 | 取值 |
|---|---|---|---|
| `Classes\CLSID\{<CLSID 大写>}\InprocServer32` | 缺省值 | `0x00000000` | `%13%\rk3588gpu_hmft_<codec>.dll`（`REG_SZ`，安装时换成驱动库目录里的全路径） |
| 同上 | `ThreadingModel` | `0x00000000` | `Both` |
| `MediaFoundation\Transforms\<CLSID 小写>` | 缺省值 | `0x00000000` | 该编码的友好名 |
| 同上 | `InputTypes` | `0x00000001` | 96 字节（三个 `MFT_REGISTER_TYPE_INFO`） |
| 同上 | `OutputTypes` | `0x00000001` | 32 字节（一个 `MFT_REGISTER_TYPE_INFO`） |
| 同上 | `Attributes` | `0x00000001` | 属性仓的序列化；H.264 226 字节，HEVC 228 字节 |
| 同上 | `MFTFlags` | `0x00010001` | `0x00000004` |
| `MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\<CLSID 小写>` | 无 | `0x00000010` | 只建键 |

`HKCR` 一节的子键与值相同，只有两处差别：前缀是 `HKCR`，COM 类的子键不带 `Classes\` 而直接写 `CLSID\{...}`，且 `InprocServer32` 的缺省值用 `0x00020000`（`REG_EXPAND_SZ`）。

32 位视图只写 COM 类：`HKR,Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32` 的缺省值是 `%13%\rk3588gpu_hmft_<codec>_x86.dll`（`REG_SZ`），`ThreadingModel` 为 `Both`。变换键与类别键不另写：32 位进程枚举的是不分位数的 `<A>\MediaFoundation\Transforms`，与 64 位进程共用上面的一张表；<A>\WOW6432Node\MediaFoundation 下的键它不读。理由与开发板读数见 [../mft-x86/design.md](../mft-x86/design.md)的“32 位注册的位置与文件名”一节。

片段行有 5 个字段：`前缀,子键,值名,标志,取值`。只建键的一行是 `前缀,子键,,0x00000010`。含空格的字符串加双引号。二进制值写成逗号分隔的两位大写十六进制，不加空格。

## 缺省 INF 删去的键

仓库里的 `driver\rk3588gpu.inf` 在 `[Gpu_Device.NT]` 里引用 `DelReg       = Hmft_Device_DelReg`（`AddReg       = Gpu_Software_AddReg` 与 MJPEG 解码 MFT 的一行 `AddReg` 之后）。`[Hmft_Device_DelReg]` 一节有 8 行，每行只写前缀与子键（不写值名与标志，删除整个子键）；两个视图的 COM 类键各只写父键一行，删去它就连它下面的 `InprocServer32` 一起删去：

```
HKR,MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\8994db7c-288a-4c62-a136-a3c3c2a208a8
HKR,MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5
HKR,MediaFoundation\Transforms\8994db7c-288a-4c62-a136-a3c3c2a208a8
HKR,MediaFoundation\Transforms\e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5
HKR,Classes\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}
HKR,Classes\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}
HKR,Classes\WOW6432Node\CLSID\{8994DB7C-288A-4C62-A136-A3C3C2A208A8}
HKR,Classes\WOW6432Node\CLSID\{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}
```

- 8 个键里 4 个是 `[Hmft_Device_AddReg]` 的叶子子键：两个类别键 `MediaFoundation\Transforms\Categories\f79eac7d-…\{<CLSID 小写>}` 与两个变换键 `MediaFoundation\Transforms\{<CLSID 小写>}`；另 2 个是 64 位视图的 COM 类父键 `Classes\CLSID\{<CLSID 大写>}`（`AddReg` 建 `InprocServer32` 子键时连带建出、只属于这个 MFT）。
- 后 2 个键是 32 位视图的 COM 类：`[Hmft_WowDevice_AddReg]` 只写 `Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32`。两个视图的 COM 类键都只列父键一行、不列它下面的 `InprocServer32`：删除父键即连子键一起删去。开发板读数（包 `30.26.1214.1717` 覆盖安装之后）：只写一行的 32 位视图两个键都不见了，那时写两行（先 `{…}\InprocServer32` 再 `{…}`）的 64 位视图反而把父键留下，见 [testing.md](testing.md) 的"开发板验证记录"。
- 节里任何一行都不是另一行的祖先：不写"先删子键、再删父键"的两行。
- 不删空的父键 `MediaFoundation`、`MediaFoundation\Transforms`、`Categories\f79eac7d-e545-4387-bdee-d647d7bde42a`、`Classes\CLSID` 与 `Classes\WOW6432Node\CLSID`，理由见 [design.md](design.md)的"覆盖安装时删去 MFT 注册"一节。
- 带 MFT 的包删去这条引用与 `[Hmft_Device_DelReg]` 整节（见下面"INF 的五处改动"第 4 项）。

## 属性仓的内容

属性仓有四项，不写优先级（`MFT_CODEC_MERIT_Attribute`）：

| 属性 | GUID | 类型 | 取值 |
|---|---|---|---|
| `MFT_ENUM_HARDWARE_VENDOR_ID_Attribute` | `{3AECB0CC-035B-4BCC-8185-2B8D551EF3AF}` | 字符串 | `VEN_50434B52` |
| `MFT_ENUM_HARDWARE_URL_Attribute` | `{2FB866AC-B078-4942-AB6C-003D05CDA674}` | 字符串 | 该编码的友好名 |
| `MF_SA_D3D11_AWARE` | `{206B4FC8-FCF9-4C51-AFE3-9764369E33A0}` | UINT32 | 1 |
| `MF_SA_D3D12_AWARE` | `{77F0BACB-17A8-4A50-9A7D-A5CC09D39D44}` | UINT32 | 1 |

GUID 与类型见 SDK 的头文件[SDK: um/mftransform.h:1618,1633,1647]、[SDK: um/mfd3d12.h:334]。厂商号 `VEN_50434B52` 的理由见 [../hmft/platform.md](../hmft/platform.md)的"按适配器枚举"一节。

序列化之后的字节：

- 8 字节头：`41 46 4D 49`（"AFMI"）加 4 字节项数（4）。
- 每项 32 字节：属性 GUID（16 字节，按内存次序）、4 字节类型（`0x13` 为 UINT32，`0x1F` 为字符串）、4 字节填充（0）、8 字节值。UINT32 项的值在前 4 字节，字符串项是 4 字节字节数与 4 字节偏移。
- 项数组之后是字符串区，偏移从字节流的开头算起。H.264 一种：头 8 字节，项数组到 136，URL 字符串 64 字节，厂商号字符串 26 字节，共 226 字节；HEVC 的 URL 字符串 66 字节，共 228 字节。
- 项的次序是 Media Foundation 自己的次序，不是 `SetString`、`SetUINT32` 的调用次序：生成的字节里 `MF_SA_D3D11_AWARE` 在前、厂商号在后[推断]。读回时按 GUID 查找，次序不影响取值。
- 格式的依据：Intel 与 NVIDIA 显卡 INF 的 `Attributes` 值字节[参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1830]、[参考: ext-src\vendor-gpu-inf\nv_dispig.inf:10345]，以及 `MFGetAttributesAsBlobSize`、`MFGetAttributesAsBlob`、`MFInitAttributesFromBlob` 三个函数[SDK: um/mfapi.h:1836-1853]。

## 类型数组的字节

两个数组都是"主类型 GUID + 子类型 GUID"，每组 32 字节，GUID 按内存次序：

| 数组 | 组数 | 内容 |
|---|---|---|
| `InputTypes` | 3 | 视频主类型加 NV12、视频主类型加 P010、视频主类型加 AYUV |
| `OutputTypes` | 1 | 视频主类型加该编码的子类型 |

视频主类型的 GUID 是 `{73646976-0000-0010-8000-00AA00389B71}`，字节 `76 69 64 73 00 00 10 00 80 00 00 AA 00 38 9B 71`；Intel 显卡 INF 的 `InputTypes` 开头 16 字节与它逐字节相同[参考: ext-src\vendor-gpu-inf\iigd_dch.inf:1828]。子类型的 GUID 按 FOURCC 编码：NV12 为 `3231564E`、P010 为 `30313050`、AYUV 为 `56555941`、H.264 为 `34363248`、HEVC 为 `43564548`。

## `hmftprobe inf`

```
mesa\tests\out\x64\hmftprobe.exe inf
```

- 把片段写到标准输出，退出码 0。输出只有片段本身：英文注释头 9 行、空行、`[Hmft_Device_AddReg]` 节 16 行、空行、`[Hmft_WowDevice_AddReg]` 节 4 行、空行、`[Hmft_Global_AddReg]` 节 16 行。行尾只有 `\n`（程序把标准输出切到二进制模式）。
- 入库的片段用本命令生成，重定向到 `driver\rk3588gpu-hmft-addreg.inf`：

  ```
  cmd /c "mesa\tests\out\x64\hmftprobe.exe inf > driver\rk3588gpu-hmft-addreg.inf"
  ```

- 每一节里两种编码依次是 H.264 与 HEVC。`[Hmft_Device_AddReg]` 与 `[Hmft_Global_AddReg]` 每种编码 8 行：`InprocServer32` 缺省值、`ThreadingModel`、变换键缺省值、`InputTypes`、`OutputTypes`、`Attributes`、`MFTFlags`、类别键。
- `[Hmft_WowDevice_AddReg]` 每种编码只有 2 行：`Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32` 的缺省值（指向 `_x86.dll`）与 `ThreadingModel`。变换键与类别键只在 64 位一节写一次。
- 不写注册表，不需要管理员。

## `hmftprobe infcheck`

```
mesa\tests\out\x64\hmftprobe.exe infcheck driver\rk3588gpu-hmft-addreg.inf
```

退出码 0 表示全部核对通过，1 表示失败。每项一行 `check <项>: ok` 或 `check <项>: FAIL <第一处不符>`，末行 `hmftprobe infcheck: PASS (<n> checks)` 或 `hmftprobe infcheck: FAIL (<第一处不符>)`。

核对项：

| 项 | 内容 |
|---|---|
| `text-matches-file` | 重新生成的文本与文件逐字节相同（两边都去掉 `\r`）；不同时打印第一处不同处的行号与两边的整行 |
| `ascii` | 文件只含可打印 ASCII 与 `\n` |
| `line-length` | 每行不超过 4096 个字符 |
| `sections` | 注释头在前，三节依次是 `[Hmft_Device_AddReg]`、`[Hmft_WowDevice_AddReg]`、`[Hmft_Global_AddReg]`，各出现一次（按整行找节头，注释里提到节名不算） |
| `blob-size-h264`、`blob-size-hevc` | 属性仓分别是 226 与 228 字节 |
| `blob-header` | 两个属性仓的开头 8 字节都是 `41 46 4D 49 04 00 00 00` |
| `blob-roundtrip-h264`、`blob-roundtrip-hevc` | 读回后四项齐全、厂商号与 URL 正确、两个 `AWARE` 都是 1、没有优先级属性、再序列化与原字节相同 |
| `input-types` | 96 字节，与视频主类型加 NV12、P010、AYUV 的字节相同 |
| `output-types-h264`、`output-types-hevc` | 各 32 字节，与视频主类型加该编码子类型的字节相同 |
| `mftflags-lines` | `[Hmft_Device_AddReg]` 与 `[Hmft_Global_AddReg]` 各 2 行，共 4 行，都是 `0x00010001,0x00000004`；32 位节 0 行 |
| `inprocserver32-lines` | 6 行（两种编码乘三节）的缺省值与标志都对：HKR 两节用 `0x00000000`，32 位一节指向 `_x86.dll`，HKCR 一节用 `0x00020000` |
| `wow-class-keys` | 32 位节只有 4 行，每行都在 `HKR,Classes\WOW6432Node\CLSID\{<CLSID 大写>}` 下，两种编码的 CLSID 与 64 位相同，没有变换键与类别键 |
| `wow-inprocserver32` | 两种编码的 32 位 `InprocServer32` 指向 `_x86.dll`，`ThreadingModel` 一行与 64 位一节逐字相同（只有子键不同） |
| `reference-blob` | 从本机注册取一个真实的硬件编码变换，`MFInitAttributesFromBlob` 读回后再序列化与原字节相同；本机没有这样的变换时打印 `skip` |

`reference-blob` 只读 `HKCR` 下的键（`RegOpenKeyExW` 带 `KEY_READ`），不写注册表。电脑上的读数是 Intel H.264 编码器：

```
check reference-blob: ok (4be8d3c0-0515-4a37-ad55-e4bae19af471)
```

`skip` 行不计入 `checks` 的数目，也不算失败。

## 随驱动包打包

`tools\build.ps1` 的开关 `-WithHmft` 把两个编码 MFT 放进驱动包，并在盖章的 INF 里登记它们。不给本开关时，本节的文件、INF 改写、核对与 `build-info.txt` 的行都不出现；仓库里的 `driver\rk3588gpu.inf` 不改。

### 开关

| 参数 | 取值 |
|---|---|
| `-WithHmft` | 带上两个编码 MFT。不再要求 `-WithD3d12`：D3D12 用户态驱动总是随包，MFT 经它使用编码核。 |
| `-HmftDir` | `mesa\build.ps1 -Hmft` 的产物目录，其下 `arm64\`、`x64\` 与 `x86\` 各有 `msh264enchmft.dll` 与 `msh265enchmft.dll`。缺省取 `mesa\out` 下名字形如 `yyyyMMdd-HHmmss-hmft` 的最新目录。只给 `-HmftDir` 不给 `-WithHmft` 时脚本在开头停止。 |

生成驱动包之前的核对（任一项不符即停止，失败行写出文件与取值）：

- 六份实体都在。ARM64 两份的 PE 机器类型是 `0xAA64`，x64 两份是 `0x8664`，x86 两份是 `0x014C`。
- 每份实体的导出恰好 5 个名字，同一编码的三个架构逐条相同，并含 `DllGetClassObject` 与 `DllCanUnloadNow`。
- 各架构的 `source.txt` 的提交不同时只警告，警告写进 `build-info.txt`。

### 驱动包里的文件

`wddm\` 多 8 个文件，次序是每种编码依次为垫片、ARM64 实体、x64 实体、x86 实体，H.264 在前：

| 文件 | 来源 |
|---|---|
| `rk3588gpu_hmft_h264.dll` | ARM64X 垫片，生成驱动包时由 `umdfwd\build-umdfwd.ps1 -Kind mft` 从 `umdfwd\mftshim.c` 构建；文件版本等于包版本 |
| `rk3588gpu_hmft_h264_arm64.dll` | `<HmftDir>\arm64\msh264enchmft.dll` 改名 |
| `rk3588gpu_hmft_h264_x64.dll` | `<HmftDir>\x64\msh264enchmft.dll` 改名 |
| `rk3588gpu_hmft_h264_x86.dll` | `<HmftDir>\x86\msh264enchmft.dll` 改名；不经垫片，32 位进程按 32 位 COM 类的 `InprocServer32` 直接装载；文件版本是 mesa 的版本，打包不改写 |
| `rk3588gpu_hmft_hevc.dll` | ARM64X 垫片，同上 |
| `rk3588gpu_hmft_hevc_arm64.dll` | `<HmftDir>\arm64\msh265enchmft.dll` 改名 |
| `rk3588gpu_hmft_hevc_x64.dll` | `<HmftDir>\x64\msh265enchmft.dll` 改名 |
| `rk3588gpu_hmft_hevc_x86.dll` | `<HmftDir>\x86\msh265enchmft.dll` 改名；同上 |

每个垫片构建一次，工作目录是 `out\umdfwd\<时间>-hmft-<codec>`，日志是 `logs\build\<时间>\build-umdfwd-hmft-<codec>.txt`。构建之后核对垫片的文件版本等于包版本。

包根另放两个探针、`probe-x64\` 与 `probe-x86\` 各放一份，开发板判据使用它们：

| 文件 | 来源 |
|---|---|
| `hmftprobe.exe`、`hmftenc.exe` | `mesa\tests\out\arm64\` |
| `probe-x64\hmftprobe.exe`、`probe-x64\hmftenc.exe` | `mesa\tests\out\x64\` |
| `probe-x86\hmftprobe.exe`、`probe-x86\hmftenc.exe` | `mesa\tests\out\x86\` |

六个探针缺任一个时脚本停止，失败行写出期望的路径。探针由 `mesa\tests\build-tests.ps1` 构建，本脚本不构建它们。

### INF 的五处改动

只改 `wddm\` 的盖章 INF，`mcdm\` 的 INF 不改。改动在 D3D12 的三处改写之后、`infverif` 之前进行，由纯函数 `Convert-HmftInf` 完成。函数的输入是 INF 原文、片段文件 `driver\rk3588gpu-hmft-addreg.inf` 的原文与选用的节名，输出是改写后的原文。选用的节由脚本里的常量 `$hmftRegSections` 给出，取值是 `Hmft_Device_AddReg` 与 `Hmft_WowDevice_AddReg`：变换键与类别键只写一份（64 位与 32 位进程共用），32 位一节只写 32 位 COM 类。理由与开发板读数见 [../mft-x86/design.md](../mft-x86/design.md)。

1. `[SourceDisksFiles]` 一节的最后一个条目之后加 8 行：

   ```
   rk3588gpu_hmft_h264.dll = 1
   rk3588gpu_hmft_h264_arm64.dll = 1
   rk3588gpu_hmft_h264_x64.dll = 1
   rk3588gpu_hmft_h264_x86.dll = 1
   rk3588gpu_hmft_hevc.dll = 1
   rk3588gpu_hmft_hevc_arm64.dll = 1
   rk3588gpu_hmft_hevc_x64.dll = 1
   rk3588gpu_hmft_hevc_x86.dll = 1
   ```

2. `[Gpu_CopyFiles]` 一节的最后一个条目之后加 8 行，内容是上面 8 个文件名，不带 `= 1`。
3. `[Gpu_Device.NT]` 里 `AddReg       = Gpu_Software_AddReg` 一行之后加一行：

   ```
   AddReg       = Hmft_Device_AddReg,Hmft_WowDevice_AddReg
   ```

   选用多个节时，节名用逗号分隔写在同一行。
4. 删去 `[Gpu_Device.NT]` 里的 `DelReg       = Hmft_Device_DelReg` 一行。带 MFT 的包因此不执行 `[Hmft_Device_DelReg]`，不依赖同一节里 `DelReg` 与 `AddReg` 的先后。`[Hmft_Device_DelReg]` 一节不再被引用，随之整节删去（节头到下一个节头之前）：留着时 `infverif /w /v` 报一行 `WARNING(2083)`（`[hmft_device_delreg]` 没有被引用），而本项目的 INF 有警告即生成失败。
5. 文件末尾追加选用的每一节的全文：节头与其后的条目，取自片段文件，节前空一行。行尾换成 INF 的换行符（CRLF）。

函数在以下情况抛出异常，失败行写出缺少的是哪一处，不返回改了一半的文本：

- INF 里没有 `[SourceDisksFiles]` 或 `[Gpu_CopyFiles]` 一节，或该节没有条目；
- INF 里没有 `AddReg       = Gpu_Software_AddReg` 一行，或有多于一行；
- INF 里 `DelReg       = Hmft_Device_DelReg` 一行或 `[Hmft_Device_DelReg]` 节头不是恰好一处（消息写出找到的次数）；
- INF 里已有 `rk3588gpu_hmft_`（重复改写）；
- 片段里没有选用的节，或该节没有条目。

改写结果仍须是 ASCII。改写之后 `infverif /w /v` 仍然核对 `wddm\` 的 INF，0 条警告。

### 驱动包的核对

脚本在写 `build-info.txt` 之前按包里的文件再核对一次，任一项不符即停止：

- `wddm\` 有上表的 8 个文件；两个垫片是 ARM64X，原生视图对应 `_arm64` 实体，ARM64EC 视图对应 `_x64` 实体，导出名与同目录的实体逐个相同，没有转发导出，导入只有系统 DLL。
- 盖章的 INF 仍是 ASCII；8 个文件名各有恰好一行 `<名> = 1`（`[SourceDisksFiles]`）与恰好一行只有文件名（`[Gpu_CopyFiles]`）。
- `AddReg       = <选用的节>` 一行恰好出现一次；每个选用的节头恰好出现一次。
- `DelReg       = Hmft_Device_DelReg` 一行出现 0 次。
- `[Hmft_WowDevice_AddReg]` 一节的内容取自片段：4 行都在 `Classes\WOW6432Node\CLSID` 下。

通过时日志有一行：

```
  hmft check: wddm\ carries 2 ARM64X shims + 4 64-bit entities + 2 x86 entities; INF adds 8 files, 1 AddReg line and section(s) Hmft_Device_AddReg, Hmft_WowDevice_AddReg, removes the DelReg line and the whole [Hmft_Device_DelReg] section; still ASCII
```

不给 `-WithHmft` 时，`wddm\` 里不许有这 8 个文件。

### build-info.txt 的行

只在给 `-WithHmft` 时加以下几行：

| 行首 | 内容 |
|---|---|
| `hmft h264`、`hmft hevc` | 垫片的 SHA256 与文件版本、构建的工作目录 |
| `hmft h264 arm64` 等 6 行 | 每份实体的 SHA256、来源路径与 `source.txt` 的提交；x86 一行另写文件版本（mesa 的版本，不经垫片，打包不改写） |
| `hmft addreg` | 选用的节、片段文件的路径、插入的 `AddReg` 行与实体目录 |
| `hmft warnings` | 各架构的提交不同时的警告（没有警告时不写） |
| `probe hmft` | 6 个探针的相对路径与 SHA256 |

## 常数

| 名称 | 取值 |
|---|---|
| 注册厂商号 | `VEN_50434B52` |
| 上游的厂商号 | `VEN_1414` |
| 注册标志 | `MFT_ENUM_FLAG_HARDWARE`（`0x4`） |
| 编码类别 | `MFT_CATEGORY_VIDEO_ENCODER`（`{f79eac7d-e545-4387-bdee-d647d7bde42a}`） |
