# 通用驱动合规的测试

本文件写本模块的电脑自测：各 INF 的 `infverif` 核对、用户态 DLL 的 ApiValidator 核对，以及生成驱动包时的日志与 `build-info.txt` 一行。

- 文档号：`INS-PKG-DCH`。

## 纯函数与静态核对

以下纯函数与静态核对规则可按 AST 离线校验，不运行 `infverif`、不运行 ApiValidator、不读写注册表与设备：

| 组 | 覆盖内容 |
|---|---|
| ApiValidator | `Get-PeMachine`、`Get-ApiValidatorArgs`、`ConvertFrom-ApiValidatorOutput`、`Test-ApiValidatorException`、`Get-ApiValidatorVerdict`：真实 DLL 的 PE 头、工具输出的原文行、例外表 |
| infverif 模式表 | `Get-InfVerifMode` 的十个名字、两份定义逐字相同；静态核对每一次 `& $infverif` 都取模式表的参数 |
| 组件化 | `Test-IddInstancePath`、`Test-IddComponentDevice`、`Get-IddMigrationPlan`：旧根设备的两种实例路径与开发板实测的组件设备实例路径 `SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0`、组件设备按硬件 ID `SWC\RKCP3005_RK3588IDD` 认（没有硬件 ID 时按实例路径形状）、开发板第二次安装时的起点（旧根设备启用、组件设备已在场）删掉旧根设备、旧根设备是否删除、组件设备的终态；静态核对扩展 INF 的 `AddComponent` / `ComponentIDs` / `ExtensionId` 与组件 INF 的 `SWC\` 型号行，生成驱动包与安装脚本不再引用 `devgen` |

- 模式表的期望：八个本项目的 INF 得 `/w /v` 与理由 `Windows Driver requirements (declarative and driver package isolation)`；`pl330dma.inf` 与 `rk3xi2c.inf` 得 `/v`，理由写明第三方、自己的 `.sys` 与 `DIRID 12`；全路径与大写的文件名同样按名字匹配；表外的名字抛异常并写出名字。
- 静态核对：`tools\build.ps1` 与 `idd\build.ps1` 里的每一次 `& $infverif` 都传 `Get-InfVerifMode` 给出的参数；`tools\build-usbc.ps1` 与 `tools\build-regpeek.ps1` 有 `& $infverif /w /v`。

## 电脑自测

### 单份 INF 的核对

1. 复制一份 INF 到临时目录，把 `DriverVer` 改成 `11/24/2026,30.0.1124.1`。仓库里的 INF 是 `0.0.0.0`，直接核对会先报 `ERROR(1217)`。
2. 按模式表给参数运行（`<WDK 包根>` 取 `%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.x64.10.0.26100.6584`）：

   ```
   & <WDK 包根>\c\tools\10.0.26100.0\x64\infverif.exe /w /v <盖章副本>
   ```

3. 结果：倒数第三行 `INF is VALID`，末行 `Checked 1 INF(s) in 0 m 0 s <n> ms`，退出码 0。
   - 失败的原文与退出码：`ERROR(1322)` 与 1627，目标目录不是 `DIRID 13`；`ERROR(1320)`、`ERROR(1321)` 与 1627，注册表根不是 `HKR`。
   - 社区驱动的两份 INF 用 `/v`（缺省要求）核对，结果同为 `INF is VALID`；用 `/w` 核对时两份都在第 52 行报 1322。

### 负例

在盖章副本的 `[Gpu_Software_AddReg]` 里加一行 `HKCR,CLSID\{00000000-0000-0000-0000-000000000001},,0x00000000,"x"`，按 `/w /v` 运行：退出码 1627，原文 `ERROR(1320) ... line <行号>: Registry root 'HKCR\CLSID\{00000000-0000-0000-0000-000000000001}' is not isolated to HKR.`。

### 生成驱动包

1. `pwsh -NoProfile -File tools\build.ps1 -WithD3d12 <输入>`：`logs\build\<时间戳>\infverif-*.txt` 的第一行是 `mode: /w /v (Windows Driver requirements (declarative and driver package isolation))`，结论 `INF is VALID`、0 条 `WARNING`，生成驱动包的日志每份 INF 一行 `infverif ok (<INF 名>, /w /v, 0 warning(s))`；带社区驱动时 `infverif-pl330dma.txt`、`infverif-rk3xi2c.txt` 的第一行是 `mode: /v (third-party community driver: ...)`。
2. `pwsh -NoProfile -File idd\build.ps1 -Version <版本>`：`idd\out\logs\<时间戳>\infverif-rk3588idd.txt` 与 `infverif-rk3588idd-ext.txt` 的第一行同上，结论 `INF is VALID`、0 条 `WARNING`，日志两行 `infverif ok (rk3588idd.inf, /w /v, 0 warning(s))` 与 `infverif ok (rk3588idd-ext.inf, /w /v, 0 warning(s))`；`idd\` 下有两份 INF 与两份签名的 `.cat`，没有 `devgen.exe`。
3. `pwsh -NoProfile -File tools\build-usbc.ps1`、`pwsh -NoProfile -File tools\build-regpeek.ps1`：`usbc\build\infverif.txt`、`regpeek\build\infverif.txt` 的结论 `INF is VALID`。
4. `build-info.txt` 的 `infverif` 一行按核对的次序逐份列出 `<INF 名> <模式> <n> warning(s)`，分号分隔，例如 `infverif       rk3588gpu.inf /w /v 0 warning(s); …; rk3xi2c.inf /v 0 warning(s) (third-party)`。本项目的 INF 都是 `/w /v 0 warning(s)`；社区驱动的模式是 `/v`，后面标 `(third-party)`。不给 `-Pl330Dir` 与 `-RkI2cDir` 时没有社区驱动的两项。

## 开发板测试

本模块没有开发板上的判据：模式与结论在电脑上生成驱动包时确定。装包后的核对（文件落在驱动库、注册只写设备软件键）见[安装与升级](../../setup/README.md)与各驱动模块的测试文档。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.648（输入取 30.0.1126.430 用过的一组） | 十份 INF（八份本项目的 INF 与两个社区驱动）的模式与结论如"电脑自测"；`idd\` 的两份 INF 由 `idd\build.ps1` 各过一次 `/w`；`build-info.txt` 的 `infverif` 一行写明两个社区驱动用缺省模式；负例报 `ERROR(1320)`、退出码 1627 |
| 2026-11-26 | 虚拟显示器 30.0.1125.1（`idd\build.ps1`） | `rk3588idd.inf` 与 `rk3588idd-ext.inf` 的 `/w /v` 结论都是 `INF is VALID`、0 条告警；`inf2cat` 一次生成并签名 `rk3588idd.cat` 与 `rk3588idd-ext.cat`；`idd\` 下没有 `devgen.exe` |
