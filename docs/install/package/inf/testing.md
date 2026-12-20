# INF 与用户态驱动注册的测试

两份 INF 不单独写单元测试。主机侧由 `infverif` 与组包脚本的核对覆盖；板上侧看装包后的软件键与驱动库目录。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `infverif` | 盖 `DriverVer` 之后的各份 INF 的语法与通用驱动的要求（`/w`：声明式与驱动包隔离） | 由 `pwsh -NoProfile -File tools\build.ps1` 在组包时运行 |
| 包内文件核对 | INF 的 `CopyFiles` 列出的文件都在 `wddm\` 或 `mcdm\` 中，机器类型正确 | 同上 |

- 结果：`infverif` 退出码 0，日志 `infverif-wddm.txt`、`infverif-mcdm.txt` 的第一行是 `mode: /w /v (...)`，里面没有 `ERROR` 与 `WARNING`（本项目的 INF 有警告即停）；生成驱动包的日志各一行 `infverif ok (rk3588gpu.inf, /w /v, 0 warning(s))` 与 `infverif ok (rk3588gpu-mcdm.inf, /w /v, 0 warning(s))`。

## 开发板测试

1. 装包后查适配器软件键的两个用户态驱动值。

   ```
   Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\000N'
   ```

   结果：`UserModeDriverName` 与 `UserModeDriverNameWow` 各三条，指向 `...\DriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\` 下的 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_x86.dll`。

2. 查驱动库目录。

   结果：`rk3588gpu.sys`、`mali_csffw.bin`、四个 UMD DLL、`rk_umd_deny.txt`、ICD 十件与 OpenCL 四件都在同一目录。

3. 换装只计算变体，查服务名。

   结果：服务 `rk3588gpuc` 存在，普通变体的 `rk3588gpu` 服务不受影响。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | `registration: ok`：两个 UMD 值各三条，指向 DriverStore 的 `rk3588gpu.inf_arm64_*` 目录；`rk3588gpu_umd_arm64.dll` 与 `rk3588gpu_umd_x64.dll` 同目录 |
| 2026-10-27 | 0.0.1027.1150 | 同上；`install-resident.ps1` 的 `umd` 行为 `ok` |
