# 通用驱动合规的设计

本文件说明微软的通用驱动三条原则在本驱动包里的落法、用户态组件的核对方式与例外。

- 文档号：`INS-PKG-DCH`。

## 三条原则在本驱动包里的落法

| 原则 | 本驱动包的做法 | 核对手段 |
|---|---|---|
| 声明式：安装只用 INF 的声明式指令 | 本项目的 INF 没有 `CoInstallers`、`RegisterDlls`。安装脚本里不由 INF 声明的步骤（ACPI 表、`DisableAutoAcpiPostDeivce`、仅计算变体的 OpenCL 全局键）属于开发板的系统配置与测试形态，不进 INF | `infverif /k` 的退出码为 0 |
| 驱动包隔离：文件与注册表都在隔离位置 | 文件装进 `13`（驱动库），注册表只写 `HKR` | `infverif /w`，失败即停 |
| 组件化：可选的定制与基础包分开 | 基础包是 GPU 的 INF：内核驱动、固件、D3D 与 D3D12 用户态驱动、图形接口与 OpenCL 的 ICD、MJPEG 解码 MFT；硬件编码 MFT 只在出包时给了 `-WithHmft` 才进。可选部分是单独的驱动包：虚拟显示器（扩展 INF 加组件驱动 INF）、HDMI 输入采集、输入音频、补丁版 `pl330dma`、诊断用的 `usbc` 与 `regpeek` | 包内目录与各 INF 的 `CopyFiles` |

- 支持应用（HSA）：本驱动没有界面组件，这一条不适用。
- Linux 来宾的载荷（`.so`、`glprobe-linux`）留在基础包：来宾经 `HostDriverStore` 按整目录取用，拆到单独的包会改变来宾的发现路径。

## 虚拟显示器的组件化

- 扩展 INF `idd\rk3588idd-ext.inf`：`Class = Extension`，`ClassGuid = {e2f84ce7-8efa-411c-aa69-97454ca4cb57}`，`ExtensionId = {8CC465C6-AEE6-569B-90B6-1669D88B2957}`，匹配 GPU 设备 `ACPI\RKCP3005`。它的 `[<DDInstall>.NT]` 为空，`[<DDInstall>.NT.Components]` 一行 `AddComponent = RK3588IDD,,Ext_Component`，该节 `ComponentIDs = RKCP3005_RK3588IDD`。
- 组件驱动 INF `idd\rk3588idd.inf` 的型号行匹配 `SWC\RKCP3005_RK3588IDD`：系统给 `ComponentIDs` 加 `SWC\` 前缀作为子设备的硬件 ID。子设备要父设备（GPU 设备）已启动才工作；GPU 设备重启时子设备随之停止再启动。
- 组件设备的实例路径由软件设备枚举器分配，不以 `SWC\` 开头。开发板实测的实例路径是 `SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0`：花括号里是扩展 INF 的 `ExtensionId`，`#` 后是 `AddComponent` 的组件名 `RK3588IDD`。`SWC\RKCP3005_RK3588IDD` 只是它的硬件 ID。安装、卸载与恢复脚本因此按硬件 ID 认组件设备（读不出硬件 ID 时按上述实例路径形状），按实例路径前缀 `ROOT\`、`SWD\` 加 `RK3588IDD` 认全部虚拟显示器节点。
- 组件设备建出的时刻：Microsoft 文档只写"For each software component referenced in an extension INF file, the system creates a virtual software-enumerated child device"，以及扩展 INF 的设置在设备安装时"applied after settings in a base driver package" [参考: ext-src\ms-wdd-dch\install_using-a-component-inf-file.md:23] [参考: ext-src\ms-wdd-dch\install_using-an-extension-inf-file.md:36]；没有写建出的时刻，也没有写 `SWD\DRIVERENUM` 实例路径的规则（无参考）。推断：组件设备在父设备的这次安装完成时建出，`pnputil` 返回前后可能仍在枚举；父设备的安装要求重启时，重启后才建出 [推断]。开发板实测：扩展 INF 装完不到 1 秒，按硬件 ID 强制绑定组件驱动返回成功；重启后组件设备在场、`OK`。`install-idd.ps1` 据此先等 30 秒，再对 GPU 设备的子树运行一次 `pnputil /scan-devices /instanceid <GPU 设备>` 并再等 30 秒；仍没有组件设备时不绑定、不迁移，旧根设备保留，以退出码 3010 要求重启后再次运行安装。不重启 GPU 设备，因为它正驱动桌面。
- 两份 INF 在同一个 `idd\` 目录、同一个构建脚本生成驱动包、同一版本号，安装时各自进驱动库一次，系统里仍是两个驱动包。扩展与组件可以分别服务，驱动包库中按 `ExtensionId` 取代旧版本的扩展。
- 旧版本的虚拟显示器是 `devgen` 建的根设备（`ROOT\DEVGEN\RK3588IDD` 一类）。升级时先由扩展 INF 建出组件设备，再用 `pnputil /remove-device` 删旧根设备，状态随旧根设备：旧设备停用的，组件设备也停用。型号行不保留 `Root\RK3588IDD`：保留它时旧根设备也能装上新驱动，两台并存的状态会一直留着。
- 只计算变体的 GPU 设备同样匹配扩展 INF，但只计算形态的安装（`install-gpu.ps1 -Variant mcdm`）不装 `idd\`，扩展包不在驱动库，不会建出组件设备。

## 用户态组件的核对

- 驱动包里的用户态 DLL 全部过一次 ApiValidator：D3D 与 D3D12 用户态驱动、ARM64X 垫片、Vulkan 与 OpenGL 实体、OpenCL 四件、虚拟显示器驱动。
- 判定不只看工具的退出码：工具一次分析多份文件，退出码为 -1 时要知道是哪一份、哪一条。脚本逐份输出结论，并按例外表决定放过与否。
- 工具与清单的路径、参数、输出行见[通用驱动合规的参考](reference.md)。

## INF 的核对模式

- 每份盖了 `DriverVer` 的 INF 过一次 `infverif`。本项目的 INF 用 `/w /v`：文件装进 `13`、注册表只写 `HKR`，`/w` 的两项检查（声明式与驱动包隔离）都通过。
- 社区驱动（`pl330dma`、`rk3xi2c`）的 INF 用缺省要求：它们把 `.sys` 装进 `DIRID 12`，`/w` 报 `ERROR(1322)`，而这些 INF 在社区源码树里，本项目不改。
- 模式与理由是 `Get-InfVerifMode` 里的数据，`tools\build.ps1` 与 `idd\build.ps1` 各一份、逐字相同（单测核对）。表外的名字抛异常，新加的 INF 先加进表再生成驱动包。
- 一份 INF 的日志第一行写 `mode: <参数> (<理由>)`，屏幕只打印 `ERROR`、`WARNING`、`INF is` 三类行。
- 判据是退出码 0，本项目的 INF 另要求 0 条 `WARNING`，有警告即停：`infverif` 遇到警告仍以 0 退出、打印 `INF is VALID`。社区驱动的 INF 归上游，警告只计数。`build-info.txt` 的 `infverif` 一行逐份写 INF 名、模式与警告条数。
- 带开关的改写在 `infverif` 之前（只有 `-WithHmft`；D3D12 的四行与两个第 4 项在仓库 INF 里，盖章只改 `DriverVer`），改写后的 INF 也按 `/w /v` 核对。`-WithHmft` 删去 `[Gpu_Device.NT]` 的 `DelReg` 一行时，把它引用的删除节 `[Hmft_Device_DelReg]` 整节一起删去：没有引用的节不执行，留着只让 `infverif` 报 `WARNING(2083)`（Section not referenced or used）。MJPEG 解码 MFT 随基础包，基础 INF 已含它的两节注册、没有它的删除节，生成驱动包时不再改写。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 各 INF 的模式放在一张表里（`Get-InfVerifMode`），两处组包脚本各一份逐字相同的副本 | 模式与理由在一处，日志能写出为什么用这个模式；表外的名字直接报错，新加的 INF 不会悄悄按缺省要求核对 | 每个调用点各写一次参数；表外的名字按缺省要求核对 | `infverif /?` 的模式列表（`/h`、`/w`、`/u`、`/k`） |
| 本项目的 INF 用 `/w`，社区驱动的 INF 用缺省要求 | 本项目的 INF 已满足隔离要求，`/w` 能查出以后写错的 `DIRID` 与 `HKR`；社区驱动的 `.sys` 装进 `DIRID 12`，`/w` 报 1322，而 INF 归上游 | 全部用 `/w`（社区驱动的包生成失败）；全部用缺省要求（本项目 INF 的隔离问题查不出） | 本机实测：`pl330dma.inf` 与 `rk3xi2c.inf` 第 52 行的 `ERROR(1322)`，退出码 1627 |
| 独立的 `tools\check-apivalidator.ps1`，`tools\build.ps1` 用 `-ApiValidate` 调用，缺省不运行 | 整包 21 份 DLL 一次约 5～12 分钟（与其它测试并发运行时本机实测约 12 分钟）。本项目的用户态组件来自 mesa 的 meson 构建与本项目的垫片，没有 WDK 的 MSBuild 工程，工具不能挂到链接之后 | 每次生成驱动包都运行；在 MSBuild 的 `AfterLink` 上挂一个目标 | 本机实测 |
| 按 PE 头的机器类型分组，不按文件名判断架构 | 垫片与实体的名字相近，改名后仍按文件实际内容分组。放错清单会得出错的结论 | 按文件名后缀判架构 | PE/COFF 文件头 |
| 同一架构的文件合成一次调用 | 每次调用都要重新调用 `aitstatic.exe`，逐份调用使耗时成倍增加 | 每份文件一次调用 | 本机实测：逐份运行 12 份用了 120 秒以上，按架构分组后 x64 两份 165 秒、x86 两份 63 秒、ARM64 四份 12 秒 |
| 例外表放在脚本里，按文件名与 API 两列匹配 | `-ExclusionList` 按 API 全局排除，会把别的文件的同一调用一起放过。表里带理由，日志能写出每一条放过的依据 | 用 `-ExclusionList`；只在退出码非 0 时整体判失败 | `apivalidator -?` 的参数说明 |
| 不加 `-StrictCompliance` | WDK 的 MSBuild 也不加。`IsApiSetImplemented` 提示针对不包含这些 API 集的 OneCore 版本，而本项目的用户态驱动与 ICD 只在带 `user32` 的桌面会话里载入 | 加 `-StrictCompliance`，把提示当错误 | `WindowsDriver.Common.targets` 的 `ApiValidator` 目标 |
| 工具退出码不是 0 或 -1 时整批判失败 | 工具出错时输出不完整，逐份的结论不可信，放过会把缺陷带进驱动包 | 只按有结论的文件判定 | `apivalidator -?` 与 `WindowsDriver.Common.targets` 对退出码的说明 |
| 虚拟显示器的 `AddComponent` 写在单独的扩展 INF，不改 GPU 的两份 INF | 虚拟显示器是可选组件（`tools\build.ps1 -NoIdd` 不带它），按组件化原则不进基础包；只计算变体的安装也不该有它 | 把 `AddComponent` 写进 `driver\rk3588gpu.inf` | 微软的组件化样例把 `AddComponent` 放在扩展 INF |
| 组件 ID 是父设备硬件 ID 加厂商自定的组件标识（`RKCP3005_RK3588IDD`），型号行只匹配 `SWC\RKCP3005_RK3588IDD`，不保留 `Root\RK3588IDD` | 子设备的硬件 ID 由组件 ID 加 `SWC\` 前缀得到；不保留旧根设备的型号行，旧根设备升级后没有匹配的驱动，由迁移删掉，不会与组件设备长期并存 | 同时保留两条型号行 | `AddComponent` 说明页的组件 ID 建议 |
| 迁移先建组件设备、再删旧根设备，删旧节点用 `pnputil /remove-device` | 中途失败时至少还有一个虚拟显示器；两台并存的几秒内桌面多一块虚拟屏，不闪烁 | 先删旧根设备再建；用 `devgen /remove` 删旧节点（驱动包不再带这一工具） | `pnputil /remove-device` 的语法页 |

## 例外与理由

| 文件 | API | 理由 |
|---|---|---|
| `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` | `bcryptprimitives.dll!ProcessPrng` | Rust 标准库的随机数来源 [推断] |

- 依据：三份文件的导入表里有 `bcryptprimitives.dll` 的 `ProcessPrng`（`dumpbin /imports` 的输出），rusticl 由 Rust 写成并链接 Rust 标准库；本项目不修改 rusticl 与 Rust 标准库 [推断]。
- `ProcessPrng` 是 `BCryptPrimitives.dll` 的公开函数，用于取得进程内每处理器的随机数生成器产生的随机字节。它不是通用驱动不允许的私有 API，工具报错的来源是 Rust 标准库直接以名字导入它，未经 API 集转发 [推断]。
- 例外按文件绑定：其他文件调用同一个 API 仍判失败。
- `IsApiSetImplemented` 提示不判失败，按文件计数。它们全部来自 `user32`、`shell32`、`ole32` 一类桌面组件，本项目的用户态驱动与 ICD 只在桌面会话里载入。
