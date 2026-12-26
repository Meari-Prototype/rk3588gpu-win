# tools/host：运行器电脑侧登记程序清单（G7）

本目录存放并登记 `tools/ci/board-run.ps1` 的电脑侧步骤 `Action = 'host-run'` 与后台代理 `Action = 'host-agent'` 允许运行的程序。

- 文档号：`TST-HLP-SCRPT`。
- 登记表：[registry.psd1](registry.psd1)（纯 PowerShell 数据文件，运行器只读不执行）。

## 安全边界与登记规则

1. **白名单准入**：`host-run` 与 `host-agent` 的 `Program` 只能写 `registry.psd1` 中 `Programs` 下的裸程序名（不含 `/`、`\`、`..`、`:`）。未登记、路径越界或目标文件不存在时，运行器一律拒收并判 `INVALID`，绝不启动进程。
2. **路径受控**：登记项的 `Path` 相对仓库根目录，且规范化后必须位于 `tools/host/`（或首批已登记的 `tools/board/` 工具脚本）之内，禁止 `..` 与越界跳转。
3. **后台代理收尾**：`Agent = $true` 的程序可供 `host-agent` 起停。切片中每个 `Op = 'start'` 必须配对一个后续 `Op = 'stop'`；无论切片正常结束、前景步骤超时、失败、前提不满足还是运行器抛异常/中断，运行器在 `finally` 路径均保证调用 `StopArgs` 恢复其改动的设置、强杀进程树并回收已输出的日志。
4. **参数占位符**：`Args` 与 `Env` 支持 `{run.token}`（本次运行的唯一标识）、`{evidence}`（当前切片证据目录）、`{run.evidence}`（整批证据根目录）、`{root}`（仓库根目录）、前序步骤 `Capture` 变量 `{<名>}` 及 `{fact:<事实名>}`。

## 首批登记名单

| 程序名 | 类型 | 路径 | 后台代理 | 用途 |
|---|---|---|---|---|
| `dflip-decode.ps1` | `ps1` | `tools/board/dflip-decode.ps1` | 否 | 电脑侧解码 ETW dflip 跟踪（V1） |
| `linkr-pix.py` | `python` | `tools/board/linkr-pix.py` | 否 | 采集画面六种判读与 `capture.target` 识别（G8） |
| `rtw89win-thru.ps1` | `ps1` | `tools/host/rtw89win-thru.ps1` | 否 | 热点/Wi-Fi Direct 双向吞吐辅助（M9 补齐） |
| `mira-rx` | `exe` | `tools/host/mira-rx/mira-rx.exe` | 是 | 电脑侧 Miracast 接收端代理（M5 补齐） |
| `wfd-peer.ps1` | `ps1` | `tools/host/wfd-peer.ps1` | 是 | 电脑侧 Wi-Fi Direct 广告与发现代理（M9 补齐） |
| `adb-helper.ps1` | `ps1` | `tools/host/adb-helper.ps1` | 否 | 电脑侧受控 adb 辅助（M9 补齐） |
| `tdr-quiet.ps1` | `ps1` | `tools/host/tdr-quiet.ps1` | 否 | 读一步取回的 GPU 内核日志，写一行 `TDR-QUIET`：挂死组在系统判超时之前节点进展的最长间隔（`KMD-RCV-TDR:softreset-fail-hard-reset` 与 `KMD-RCV-ENG:last-aborted` 的 `TdrDelay` 前提） |
| `host-stub.ps1` | `ps1` | `tools/host/host-stub.ps1` | 是 | L2 单测用电脑侧程序与后台代理桩（输出校验、子进程树与设置还原） |
