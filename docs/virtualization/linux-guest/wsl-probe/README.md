---
id: VRT-LNX-PROBE
title: WSL 与 /dev/dxg 探针
paths:
  - tools/wsl/dxgprobe.c
  - tools/wsl/build-dxgprobe.ps1
  - tools/wsl/build-dxgprobe.sh
  - tools/wsl/wsl-probe.ps1
---
# WSL 与 /dev/dxg 探针

上级：[Linux 来宾](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本小模块的探针在 WSL 来宾里确认三件事：`/dev/dxg` 在不在、`libdxcore.so` 能不能加载、能不能用 Windows 的 `D3DKMT*` 接口读出适配器信息。它把结果按固定格式打成文本，交给宿主侧脚本判断。

## 职责

- 枚举全部 GPU 适配器，打出 LUID 与显示源个数。
- 每个适配器读类型位、WDDM 版本、适配器名与芯片名、驱动描述、显存大小、引擎信息。
- 读适配器键下的驱动库路径与 `VulkanDriverName`、`OpenGLDriverName`。
- 按驱动描述与 Vulkan 驱动名路径识别出本驱动（RK3588）。本驱动的 INF 以前没写 `HardwareInformation.*`，来宾里 `ADAPTERREGISTRYINFO` 回 `0xC0000033`（`STATUS_OBJECT_NAME_INVALID`，值名不在），适配器名取不到，不用它做判据（这一项照旧查，并用另一个适配器的同一次查询作对照，见 [reference.md](reference.md) 的“适配器名与芯片名这一项的对照”）。这些值写在适配器软件键上（`[Gpu_Device.NT]` 引用的 `[Gpu_HardwareInformation_AddReg]`）。判据见 [reference.md](reference.md) 的"认本 GPU 的规则"。
- 查驱动库目录在 WSL 里是否存在。目录按 `DRIVERSTOREPATH`、`VulkanDriverName` 的上一层、`OpenGLDriverName` 的上层的顺序取。

## 边界

- 只读查询。只有 `-device` 时建一个设备再立即销毁，不建分配、不提交、不发 Escape。
- 不判断 WSL 的发行版、不启动探针、不取回输出：这些归宿主侧脚本 `tools/wsl/wsl-probe.ps1`。
- 不解释查询失败：查询不支持或值不存在时写对象（适配器序号与 LUID）、查询名与 NTSTATUS，是否算问题由调用方判。
- 不装包、不改 WSL 配置、不碰开发板。

## 代码位置

| 文件 | 作用 |
|---|---|
| `tools/wsl/dxgprobe.c` | 探针本体。按 SDK 头的字段顺序与名字自己声明结构，字段宽度照 Windows 的 64 位 ABI，`WCHAR` 按 WSL 的 4 字节 `wchar_t`（见 [reference.md](reference.md) 的"结构布局"）；经 `dlopen`/`dlsym` 调 `libdxcore.so` |
| `tools/wsl/build-dxgprobe.ps1` | 在电脑的 WSL 里编两档：x86_64（`gcc`）与 aarch64（`aarch64-linux-gnu-gcc`） |
| `tools/wsl/build-dxgprobe.sh` | 被上一个脚本调用，在 WSL 里跑两次编译器 |
| `tools/wsl/wsl-probe.ps1` | 在 Windows 宿主上运行探针、取回输出、判断 `-ExpectRk3588` 的三条判据，打末行 `RESULT` |

产物不进版本控制：`<OutDir>\x86_64\dxgprobe` 给电脑的 WSL 用，`<OutDir>\aarch64\dxgprobe` 给开发板的 WSL 用。

## 依赖

- 运行环境：WSL 2 的来宾，`/dev/dxg` 与 `/usr/lib/wsl/lib/libdxcore.so` 由 WSL 提供。
- 编译环境：WSL 里的 `gcc` 与 `aarch64-linux-gnu-gcc`，只用到 C 标准库与 `-ldl`。
- 被依赖：探针的输出格式固定，供宿主侧脚本解析（[reference.md](reference.md) 的"探针输出行"一节）；Linux 来宾的后续模块用同一套 `D3DKMT` 调用路线。

## 本目录的其他文件

- [reference.md](reference.md)：宿主侧脚本与探针的选项、每行输出的含义、退出码、结构布局与已知限制。
- [testing.md](testing.md)：自测的命令与样例、电脑上的验证记录、开发板的验证步骤。
