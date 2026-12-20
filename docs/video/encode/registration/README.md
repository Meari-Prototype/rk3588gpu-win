---
id: VID-ENC-REG
title: MFT 注册
paths:
  - mesa/tests/hmftprobe/hmftreg.h
  - mesa/tests/hmftprobe/hmftprobe.c
  - driver/rk3588gpu-hmft-addreg.inf
  - umdfwd/mftshim.c
  - umdfwd/build-umdfwd.ps1
  - tools/build.ps1
---
# MFT 注册

把上游 mesa 的两个 Media Foundation 编码 MFT 注册到本驱动的 GPU 适配器：注册键值、由生成器生成的注册片段、COM DLL 的 ARM64X 垫片，以及随驱动包打包。

## 职责

- 负责：两个编码 MFT 的 CLSID、友好名、输入输出类型与四项属性的表；注册片段文件的生成与一致性核对；注册键写在哪里的设计；注册名上的 ARM64X 垫片；驱动包里的六个文件与盖章 INF 的改写。
- 不负责：MFT 的枚举、激活与选择规则，归[硬件 MFT](../hmft/README.md)（`VID-ENC-HMFT`）。
- 不负责：两个上游 DLL 的构建，归[硬件 MFT](../hmft/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `tests/hmftprobe/hmftreg.h` | 两个编码的表（CLSID、友好名、注册名、两份实体、输出子类型）；三种输入类型；属性仓；CLSID 的两种文本形式 |
| `mesa/tests/hmftprobe/hmftprobe.c` | 子命令 `inf`（生成注册片段）与 `infcheck`（核对入库的片段） |
| `driver/rk3588gpu-hmft-addreg.inf` | 注册片段：`[Hmft_Device_AddReg]` 写 `HKR`，`[Hmft_Global_AddReg]` 写 `HKCR`；由 `hmftprobe inf` 生成后入库 |
| `umdfwd/mftshim.c`、`umdfwd/build-umdfwd.ps1 -Kind mft` | COM DLL 的 ARM64X 垫片：注册名 `rk3588gpu_hmft_<codec>.dll`，原生视图装载 `_arm64` 实体，ARM64EC 视图装载 `_x64` 实体 |
| `tools/build.ps1 -WithHmft` | 打包：定位四份实体、构建两个垫片、`Convert-HmftInf` 改写盖章的 INF、探针进包、驱动包的核对 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `hmftprobe infcheck` | 入库片段与生成器输出逐行一致、属性仓字节与 Media Foundation 的序列化一致（17 项） | `mesa\tests\out\x64\hmftprobe.exe infcheck driver\rk3588gpu-hmft-addreg.inf` |
| L3 | `VID-ENC-REG:hmft-reg` | 带 MFT 的驱动包上第 1～4、6 步：适配器软件键下的键与值、三个进程宽度的枚举与激活 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-REG:hmft-reg` |
| L3 | `VID-ENC-REG:delreg-default` | 第 5 步：不带 MFT 的驱动包覆盖安装后，缺省 INF 的 `DelReg` 已删去 8 个注册键，两个 MFT 不再被列出 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-REG:delreg-default` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [platform.md](platform.md)：MFT 注册的键位置、值的形式、通用 INF 与驱动包隔离的限制、Intel 与 NVIDIA 的写法、属性仓的格式。
- [design.md](design.md)：写入的键值、为什么写在 GPU 适配器的软件键下、片段的两节与选用的节、键名大小写、垫片、片段为什么入库。
- [reference.md](reference.md)：两个编码的固定值、键值逐项、属性仓的字节格式、`hmftprobe inf` 与 `infcheck` 的用法与输出、随驱动包打包（开关、文件、INF 的四处改动、build-info 的行）。
- [testing.md](testing.md)：`infcheck` 的核对项、命令、负例与电脑上的读数；INF 改写的单测；驱动包的核对；开发板判据。
