# WSL 与 /dev/dxg 探针：测试

上级：[WSL 与 /dev/dxg 探针](README.md)。脚本与探针的选项、输出行、退出码见 [reference.md](reference.md)。

本文写自测的命令与覆盖、电脑上的验证记录、开发板的验证步骤。

## 离线验证与覆盖范围

在电脑上可用 `-DryRun` 或 `-Sample <探针输出文件>` 直接验证 `tools\wsl\wsl-probe.ps1` 的命令计划与解析函数，不运行 WSL：

```
pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 -ProbeDir <探针目录> -DryRun
pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 -Sample <探针输出样例文件> [-ExpectRk3588]
```

离线回归用 `ConvertFrom-DxgProbeOutput` 与 `-Sample`、`-DryRun` 覆盖下列 11 类输入场景：

| 文件 | 来源 | 覆盖什么 |
|---|---|---|
| `pc-wsl-20261031-default.txt` | 在电脑的 WSL（`Ubuntu-24.04`，x86_64）里运行 x86_64 探针的原文，不带 `-device`。宿主是 Intel 与 NVIDIA 两块适配器 | 两块适配器、没有本 GPU、`DRIVERSTOREPATH` 失败、`OpenGLDriverName` 推出驱动库目录 |
| `pc-wsl-20261031-device.txt` | 同上，带 `-device` 的原文 | `DEVICE` 行不影响汇总 |
| `board-wsl-20261101-device.txt` | 在开发板的 WSL（`Ubuntu-24.04`，aarch64）里运行探针的原文，带 `-device`。其中三行按现行探针的识别规则改写：`ADAPTER 0 RK3588 match=` 改成 1、`RESULT` 里的 `rk3588` 改成 1、补上 `DRIVERSTOREDIR` 一行（`from=vulkan`）。这三行不是开发板的输出原文 | 认本 GPU 靠驱动描述与 Vulkan 驱动名路径、驱动库目录从 Vulkan 路径推 |
| `rk3588-paravirt.txt` | 造。适配器名取自开发板实测的来宾清单，`VulkanDriverName` 的形状照 INF 写（`driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]`）；LUID、显存与目录哈希是造的 | 本 GPU 带 `Paravirtualized`（bit 7 为 1），驱动库目录在 |
| `rk3588-no-paravirt.txt` | 造 | 本 GPU 的 `Paravirtualized` 为 0；另一个适配器的类型位全 0（`bits=-`） |
| `rk3588-no-driverstore.txt` | 造 | 本 GPU 带 `Paravirtualized`，`DRIVERSTOREDIR present=0` |
| `no-libdxcore.txt` | 造 | 缺 `libdxcore.so`，探针退出码 2 |
| `no-dxg.txt` | 造 | `/dev/dxg` 不在，枚举成功但没有适配器 |
| `enum-fail.txt` | 造 | `D3DKMTEnumAdapters2` 失败，探针退出码 1 |
| `query-fail.txt` | 造 | 单项查询失败（行里没有 `value`）、`bits=-`、关适配器句柄失败 |
| `empty.txt` | 造，空文件 | 没有可解析的行 |

自测核对的内容：

- 两份电脑上的真实输出：适配器个数、LUID、Intel 适配器的类型位原值 `0x20A1`、NVIDIA 适配器的 `0x91`、没有本 GPU 时 `paravirt=0` 与 `driverstore=n/a`。
- 开发板的样例：适配器 1 个、`rk3588=1`、`paravirt=1`、`driverstore=ok`、`probe_exit=0`；驱动库目录的来源是 `vulkan`，目录名带 `rk3588gpu.inf`；按 `-ExpectRk3588` 解析这份样例时退出码 0，没有 `FAIL` 行，末行是 `RESULT wsl=sample distro=- dxg=1 adapters=1 rk3588=1 paravirt=1 driverstore=ok probe_exit=0 exit=0`。
- 本 GPU 的样例：`Paravirtualized` 的 0 与 1、驱动库目录的 `ok` 与 `missing` 各取一遍；`-ExpectRk3588` 的三条失败判据（没有本 GPU、不带 `Paravirtualized`、驱动库目录不在）都有一份样例，并核对其 `FAIL` 行的适配器序号、LUID 与取值。
- 失败路径：缺 `libdxcore`、没有 `/dev/dxg`、枚举失败、空输出、样例文件不存在。进程退出码覆盖样例里 `RESULT` 行的 `exit=`。
- 脚本级：`-Sample` 的末行 `RESULT` 逐字比对；输出是可打印 ASCII、没有异常文本；`-DryRun` 末行是 `DONE wsl-probe dry-run`，列出的命令含 `--status`、`-l -v`、`wslpath` 与探针，加 `-Device` 时计划里带 `-device`。`-DryRun` 的探针路径与实际运行用同一套解析：`-ProbeDir` 下直接放 `dxgprobe` 时，列出的探针与 `wslpath` 转换的路径都是这一个文件。

## 电脑上的验证

在电脑的 Windows 上运行。宿主 `wsl.exe` 的缺省发行版是 `Ubuntu-24.04`（WSL 2，x86_64）。

```
pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 -ProbeDir <探针目录> -OutDir <输出目录>
```

输出原文（探针目录与输出目录写成占位符）：

```
PROBE wsl=present path=C:\WINDOWS\system32\wsl.exe
PROBE wsl-status default_distro=Ubuntu-24.04 default_version=2
PROBE wsl-list distro=Ubuntu-24.04 state=Running version=2 default=1
PROBE probe arch=x86_64 path=<探针目录>\x86_64\dxgprobe
PROBE probe-wsl path=<探针目录的 WSL 路径>/x86_64/dxgprobe
PROBE run exit=0 device=0 stdout=<输出目录>\probe-stdout.txt stderr=<输出目录>\probe-stderr.txt
RESULT wsl=present distro=Ubuntu-24.04 dxg=1 adapters=2 rk3588=0 paravirt=0 driverstore=n/a probe_exit=0 exit=0
```

再加 `-Device` 运行一次，末行相同（`device=1`），探针退出码 0，建设备与销毁两步都是 `nt=0x00000000`。

`driverstore=n/a` 是因为没有本 GPU 适配器：驱动库目录只对本 GPU 判定，两块宿主适配器的目录不作为本驱动的结论。

### 驱动名值的类型

探针对 `VulkanDriverName` 与 `OpenGLDriverName` 先按 `REG_SZ`、再按 `REG_MULTI_SZ` 查。在电脑的 WSL 里直接运行 x86_64 探针（运行方法见 [reference.md](reference.md) 的"构建与运行"）。输出中的四行 `ADAPTERKEY`：

```
ADAPTER 0 LUID=0x00000000:0x6A150553 ADAPTERKEY VulkanDriverName type=REG_SZ nt=0x00000000 status=0 size=380 values=["/usr/lib/wsl/drivers/iigd_dch.inf_amd64_7dec88a1950b9616/igvk64.json"]
ADAPTER 0 LUID=0x00000000:0x6A150553 ADAPTERKEY OpenGLDriverName type=REG_MULTI_SZ nt=0x00000000 status=0 size=404 values=["/usr/lib/wsl/drivers/iigd_dch.inf_amd64_7dec88a1950b9616/igxelpicd64.dll"]
ADAPTER 1 LUID=0x00000000:0x6A150664 ADAPTERKEY VulkanDriverName type=REG_SZ nt=0x00000000 status=0 size=388 values=["/usr/lib/wsl/drivers/nv_dispig.inf_amd64_cc526ccc3287f5cd/nv-vk64.json"]
ADAPTER 1 LUID=0x00000000:0x6A150664 ADAPTERKEY OpenGLDriverName type=REG_MULTI_SZ nt=0x00000000 status=0 size=396 values=["/usr/lib/wsl/drivers/nv_dispig.inf_amd64_cc526ccc3287f5cd/nvoglv64.dll"]
```

两种类型各有实例：`REG_SZ` 的值在第一次查询读到，`REG_MULTI_SZ` 的值在第二次查询读到。两块适配器的驱动库目录都改从 `VulkanDriverName` 取（`from=vulkan`），末行 `RESULT libdxcore=1 dxg=1 adapters=2 rk3588=0 exit=0`。两种类型都查不到的 `type=none` 一行在电脑上没有出现。

### D3DKMTEnumAdapters3

在电脑的 WSL 里运行 x86_64 探针 `dxgprobe -enum3`（宿主是 Intel 与 NVIDIA 两块适配器），多出的三行：

```
ENUM3 ADAPTER 0 LUID=0x00000001:0x3F606297 sources=0 in_enum2=1
ENUM3 ADAPTER 1 LUID=0x00000001:0x3F6062F3 sources=0 in_enum2=1
ENUM3 RESULT export=1 nt=0x00000000 count=2 in_enum2=2 exit=0
```

电脑上的 `libdxcore.so` 导出 `D3DKMTEnumAdapters3`，按 24 字节的结构两趟调用都成功，给出的适配器与 `D3DKMTEnumAdapters2` 相同；末行 `RESULT` 与不带 `-enum3` 时相同。开发板 WSL 里的这一项由切片 `VRT-LNX-DXG:wsl-enum3` 判，见[内核传输的测试](../kmod-dxg/testing.md)的"开发板测试"。

## 开发板验证

上板前要先装好 WSL 与发行版、开可选组件（会修改系统设置）。装 WSL 与发行版的步骤见 [Linux 来宾的参考](../reference.md) 的"在板上安装 WSL 与发行版"；导入发行版在虚拟机监控程序启动之后做。

探针这一步：

1. 把探针构建输出目录下的 `aarch64\dxgprobe` 复制到开发板的 `C:\rock5t\wsl\dxgprobe`。
2. 运行 `tools\board\hv-boot.ps1 arm`，再重启并等待。结果：`hv-boot.ps1 status` 的 `from=probe`。
3. 设注册表开关 `GpuPv` 为 1，重启 GPU 设备。
4. 运行：

   ```
   pwsh -NoProfile -File tools\wsl\wsl-probe.ps1 -ProbeDir C:\rock5t\wsl -ExpectRk3588
   ```

   判据：末行 `RESULT wsl=present distro=<发行版> dxg=1 adapters=<n> rk3588=1 paravirt=1 driverstore=ok probe_exit=0 exit=0`，没有 `FAIL` 行。
5. 加 `-Device` 再运行一次。判据：`probe_exit=0`，探针输出里的 `DEVICE` 行建设备与销毁都是 `nt=0x00000000`。
6. 记下本 GPU 的 `VulkanDriverName` 原文，供后续的 Vulkan 驱动安装用。判据：本 GPU 的 `ADAPTERKEY VulkanDriverName` 一行是 `type=REG_SZ`，与 INF 写的类型一致。
7. 收尾：运行 `wsl.exe --shutdown`，删 `GpuPv`，重启 GPU 设备，再正常重启一次。

验证记录：

| 日期 | 驱动包 | 结论 | 证据目录 |
|---|---|---|---|
| 2026-10-31 | 无（电脑的 WSL，不是开发板） | 通过：`exit=0`，两块适配器，`rk3588=0` | 电脑上的临时目录，未进仓库 |
| 2026-11-01 | 无（电脑的 WSL，不是开发板） | 通过：`exit=0`，两块适配器，`rk3588=0` | 电脑上的临时目录，未进仓库 |
| 2026-11-01 | 0.0.1101.9（开发板） | 不通过：当时运行的探针不含按驱动描述与 Vulkan 驱动名路径识别开发板的规则，`rk3588=0`，有 `FAIL rk3588 missing adapters=1`。识别规则已改成看驱动描述与 Vulkan 驱动名路径 | 内部存档（不随仓库提供） |
| 2026-11-02 | 无（电脑的 WSL，不是开发板） | 通过：探针按两种类型查驱动名值，`VulkanDriverName` 为 `REG_SZ`，`OpenGLDriverName` 为 `REG_MULTI_SZ`，`exit=0` | 电脑上的临时目录，未进仓库 |
