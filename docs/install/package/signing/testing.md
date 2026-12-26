# 签名的测试

签名是否可用分两处核对：电脑上组包脚本的指纹核对，开发板上测试签名模式能否加载驱动。

## 单元测试

签名不写单元测试。组包脚本在签名后逐件核对：

| 检查 | 覆盖内容 | 命令 |
|---|---|---|
| 证书存在 | `Cert:\CurrentUser\My` 里有主题为 `CN=ROCK5T local driver test` 的证书（`-Release` 组包要 `CN=rk3588gpu-win release test`） | `pwsh -NoProfile -File tools\build.ps1` |
| 指纹一致 | 每个变体 `.sys` 与 `.cat` 的签名者指纹等于测试证书的指纹 | 同上 |
| `inf2cat` | 按 INF 生成 `.cat`，退出码 0 | 同上 |

- 结果：每个变体两行 `<变体>\rk3588gpu.sys signed by CN=ROCK5T local driver test` 与 `.cat` 一行（`-Release` 时主题为 `CN=rk3588gpu-win release test`）；任一件指纹不符即停。

## 开发板测试

1. 确认测试签名已开。

   ```
   bcdedit /enum {current}
   ```

   结果：`testsigning` 为 `Yes`。

2. 装包并重启。

   结果：`install-resident.ps1` 或 `install-gpu.ps1` 的末行 `RESULT: OK`；内核日志没有签名相关的加载失败。

3. 查驱动服务状态。

   结果：`rk3588gpu` 服务运行，设备 `ACPI\RKCP3005\0` 状态正常。

第 1、3 步与装上的 `.sys` 的签名者由判据文件 [board-checks.psd1](board-checks.psd1) 的切片 `loaded` 只读核对：启动项 `testsigning` 为 `Yes`，`rk3588gpu` 服务为 `Running`，服务映像文件的签名者主题是 `CN=ROCK5T local driver test`，服务所属的设备状态为 `OK`；签名的 `Status` 与同目录 `.cat` 的签名只记录。第 2 步装包在运行切片之前完成，不另写切片。该切片的签名者模式按开发包证书写死，装了 `-Release` 发布包（`CN=rk3588gpu-win release test`）时这一项会判不过，另需一份发布包判据。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | 测试签名模式下装包 `RESULT: OK`，驱动加载，设备状态正常 |
| 2026-10-27 | 0.0.1027.1150 | 同上；换表后重启仍加载成功 |
| 2026-12-22 | 30.26.1222.1355（`-Release`） | 包内 11 个自签文件（GPU 两个变体、采集、输入音频与虚拟显示器）的签名者都是 `CN=rk3588gpu-win release test`，包根与 `idd\` 的两份 `.cer` 也是这张证书；此前的 `30.26.1221.132` 有 3 个虚拟显示器文件以开发证书签名。在开发板上安装的结果为 `RESULT: OK`，已安装的四个驱动（不含只计算变体）设备状态均为 OK |

## 判据汇总

本表列出本模块的源码范围与开发板判据切片：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module INS-PKG-SIGN[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/build.ps1` | — |
| `loaded` | 切片 | `INS-PKG-SIGN:loaded` | — |

- `code` 写组包脚本：查证书、签 `.sys` 与 `.cat`、核指纹、导出 `.cer` 都在 `tools/build.ps1` 里。这个文件也是[构建与打包](../build/README.md)（`INS-PKG-BUILD`）的代码，改动它之后重跑 `loaded`（不到一分钟）。
- 签名没有单元测试：组包脚本签名后逐件核对指纹，不符时停止，见"单元测试"一节。证书的临时信任有单测（`tools/test/cases/tools/07-package-inf.ps1`，经 `tools/test/test-tools.ps1` 运行，使用模拟的证书存储）：四个脚本的两个函数逐字相同；两个存储均无、均有、仅其中一个有该证书时，安装完成后都恢复到安装前的状态；第二个存储无法写入时撤销第一个存储的写入。
