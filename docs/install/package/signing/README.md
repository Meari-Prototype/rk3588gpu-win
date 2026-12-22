---
id: INS-PKG-SIGN
title: 签名
paths:
  - tools/new-test-cert.ps1
  - tools/build.ps1
  - idd/build.ps1
---
# 签名

驱动包只做测试签名：用一张自签证书签每个变体的 `.sys` 与 `.cat`，开发板开测试签名后加载。

## 职责

- 用 `signtool` 签每个变体的 `.sys`（`tools/build.ps1` 第 4 段）。
- 用 `inf2cat /os:Server10_arm64` 按 INF 生成目录签名 `.cat`，再签它。
- 签完核签名者指纹与证书一致，不符就停。
- 把证书导出成包根的 `rock5t-driver-test.cer`，供板上安装时临时信任。

## 证书从哪来

- 自签代码签名证书放在 `Cert:\CurrentUser\My`。两张、按包分开：
  - 日常开发包用 `CN=ROCK5T local driver test`（缺省）。
  - `tools\build.ps1 -Release` 的发布包用 `CN=rk3588gpu-win release test`。
  两张都是仅代码签名用途的自签证书，私钥留在电脑的证书存储里，不导出、不进仓库。
- 运行 `pwsh -NoProfile -File tools\new-test-cert.ps1` 准备开发包证书：若 `Cert:\CurrentUser\My` 中尚无该主题的代码签名证书，脚本调用 `New-SelfSignedCertificate -Type CodeSigningCert` 建一张并打印指纹；若已存在，脚本只打印现有证书的指纹，不重复创建。
- 发布包证书用 `-Subject` 建一次：`pwsh -NoProfile -File tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'`。只在本机建一次，之后 `-Release` 组包直接用它。
- `tools\new-test-cert.ps1` 不触碰任何信任存储（不写入 `LocalMachine`、`Root` 或 `TrustedPublisher`）。
- 证书主题由组包脚本按是否 `-Release` 选择，并经 `-CertSubject` 传给 `idd\build.ps1`，整包仅使用一张证书；主题不符时，组包在查找证书的步骤停止。
- 包里的 `.cer` 是公钥部分，文件名两种包相同（`rock5t-driver-test.cer`），安装脚本按包根的 `.cer` 临时信任，不区分主题。

## 怎样签

1. 准备或确认证书在个人存储中。

   ```
   pwsh -NoProfile -File tools\new-test-cert.ps1
   ```

   结果：打印证书主题与指纹（首次运行新建一张，再次运行输出同一指纹）。

2. 运行组包脚本。

   ```
   pwsh -File tools\build.ps1
   ```

   结果：签名在组包之后自动做，不需要单独运行签名命令。

3. 看每个变体的两行签名结果。

   结果：`<变体>\rk3588gpu.sys signed by CN=ROCK5T local driver test`，`.cat` 一行的格式相同。`-Release` 组包时这两行是 `CN=rk3588gpu-win release test`。

- 电脑上通常显示 `local status: UnknownError`：证书没进本机受信根，属正常现象。
- 两个变体的 `.cat` 名字跟各自的 INF 同名：`rk3588gpu.cat`、`rk3588gpu-mcdm.cat`。虚拟显示器驱动另有 `rk3588idd.cat`。

## 板上怎样信任

- 开发板要开测试签名：`bcdedit /set testsigning on`，然后重启。
- 安装驱动时，脚本把包内的 `.cer` 临时加入 `LocalMachine\Root` 与 `TrustedPublisher`，安装完成后在 `finally` 中删除。`tools/install-gpu.ps1`、`tools/uninstall-gpu.ps1`（`-Rollback`）、`tools/install-regpeek.ps1` 与 `idd/install-idd.ps1` 使用同一对函数 `Add-TestCertTrust` 与 `Remove-TestCertTrust`。
- 仅删除自己加入的证书：安装之前已在存储中的证书保持不变，日志写 `test certificate already in <存储>: left as it is`。别的驱动可能用同一张证书签名，用户也可能已自行信任它。
- 安装过程中断电时，证书会留在存储中。下一次安装将其视为原有证书，不予删除；由[完整卸载](../../setup/uninstall/README.md)删除。
- 测试签名模式本身不要求证书留在受信根：证书删掉之后驱动照样加载。
- 没开测试签名时，安装脚本直接停，并提示 `bcdedit /set testsigning on`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 正式签名与认证流程 | 本项目不实施；包只做测试签名 |
| INF 装哪些文件、注册哪些值 | [INF 与用户态驱动注册](../inf/README.md) |
| 装包、临时信任证书、回退的步骤 | [首次安装](../../setup/first-install/README.md)、[常驻安装与升级](../../setup/resident/README.md) |
| 虚拟显示器驱动包的签名 | `idd\build.ps1`，使用 `-CertSubject` 指定的证书签名其 `.dll` 与 `.cat`；单独运行时缺省使用开发包证书 |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `tools/new-test-cert.ps1` | 在 `Cert:\CurrentUser\My` 检查或新建自签代码签名证书并打印指纹（`-Subject` 换主题），不动信任存储 |
| `tools/build.ps1` | 查证书、签 `.sys`、`inf2cat`、签 `.cat`、核指纹、导出 `.cer` |
| `idd/build.ps1` | 虚拟显示器驱动包走同一套签名步骤 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [testing.md](testing.md) | 签名核对、开发板测试签名与驱动加载的验证记录。 |
