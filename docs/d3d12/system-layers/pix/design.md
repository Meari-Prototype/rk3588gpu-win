# PIX 对驱动的要求

本文件写 PIX 的抓帧与回放怎样使用 D3D12、它对驱动的要求与每项要求在本驱动上的现状，以及脚本的设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，组件介绍见 [README.md](README.md)。

## 概述

PIX 是微软的 D3D12 抓帧与调试工具。抓帧时 PIX 在目标进程里挂接 D3D12 的层，记录命令列表、资源与管线状态；回放时 PIX 在自己的进程里重建这些对象，把命令重新提交到 GPU，再存出渲染目标或截图。

回放要驱动提供的信息与普通应用不同：着色器要带调试与反汇编用的注释，应用设置的驱动私有状态要能重建，资源要能按 GPU 地址重建。这些能力归[抓帧与回放的支持](../../integration/capture-replay/README.md)（`D12-INTG-TOOL`），不属于本模块。

`pixtool.exe` 是 PIX 的命令行工具，能在命令行上启动程序、抓帧、存抓帧文件、打开抓帧文件、回放后把渲染目标存成 PNG，另能存出抓帧时记录的截图 `[参考: ext-src\ms-pix-docs\pixtool.html]`。PIX 从 2205.24 起有 ARM64 原生版 `[参考: ext-src\ms-pix-docs\pix-2205-24.html]`。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| 以 11_0 建出设备，建交换链并逐帧呈现 | 抓帧对象是 `d3d12probe -present` | 缺省上限就是 11_0：不设 `RK_D3D12_LEVEL` 与设 `RK_D3D12_LEVEL=11_0` 都报 11_0，满足。`-present` 在开发板上未验证 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）、[DXGI 函数表](../../present/dxgi-ddi/README.md)（`D12-PRES-DXGI`） |
| 抓帧时 PIX 在进程里挂接 D3D12 的层，驱动不需要额外入口 | `[参考: ext-src\ms-pix-docs\pixtool.html]` | 与驱动无关 | 第三方：PIX |
| 回放要的着色器注释、应用特定驱动状态与按 GPU 地址重建资源 | `[参考: ext-src\ms-pix-docs\pixtool.html]` 的"回放后存出渲染目标" | 未实现 | [抓帧与回放的支持](../../integration/capture-replay/README.md)（`D12-INTG-TOOL`） |
| `pixtool` 启动的进程继承 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0` | 本项目的两个开关都是本进程的环境变量 | 开发板实测：脚本设了这两个变量时，`pixtool` 启动的探针建出设备并被采集到一帧 | [开关与放行](../../loading/policy/README.md)（`D12-LOAD-POL`）、[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 回放的 `pixtool` 进程同样带这两个变量 | 回放在 `pixtool` 的进程里重建 D3D12 设备，继承启动它的进程的环境变量 | 开发板实测：经脚本在会话 1 运行、设了这两个变量时，回放越过建设备、进入选事件；从会话 0 直接运行、不设这两个变量时，`pixtool` 报 `PIXTOOL7 - Engine request failed` 与 `E_PIX_DEVICE_CREATION_FAILED`，退出码 7，同一时段的内核日志没有新建的上下文。D3D12 缺省打开，不设 `RK_D3D12=1` 也放行，因此退出码 7 不归开关；与会话 0 的关系只对照过一次，两个条件没有分开 `[推断]` | 本模块：回放只经脚本运行 |
| 存出渲染目标的事件要绑定渲染目标 | `pixtool --help save-resource`：“Saves a resource from a given draw call”，缺省取“the last event in the capture that has that resource bound” | 开发板实测：`d3d12probe -present` 的抓帧共 7 个事件，缺省选择从第 7 个倒查到第 1 个都没有，报 `PIXTOOL12 - Requested resource with specified Global ID does not exist`。那时探针每帧只录两次 `ClearRenderTargetView`，没有绘制调用。现在探针每帧在清方块之后以同色在同一矩形画一次方块（一次 `DrawInstanced`，像素不变），未在开发板上验证 | [图形测试程序](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）：抓帧对象的绘制调用 |
| 存出的 PNG 是 8 位深、非隔行、颜色类型 0、2、4 或 6 | 脚本的 PNG 解码只支持这几种 | 由 PIX 决定；开发板上未验证 | 第三方：PIX |

## 脚本的判据

- 抓帧文件存在且字节数大于 0。
- 回放存出的渲染目标与截图都存在；回放失败时结果行的 `reason` 是 `pixtool` 输出的错误行原文，其后接已知失败的说明与选事件的说明。
- 两张 PNG 在中心 32×32 区域逐像素相同。不同时写不同像素数、第一个不同像素的坐标与两侧的 RGBA 值。
- 回放失败归 `D12-INTG-TOOL`，不判本模块失败：本模块判的是抓帧与比对流程可用，回放要的驱动支持不在本模块。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 比对中心 32×32 区域 | 两张图取自同一帧，中心区域既有固定底色也可能有方块；窗口边框与尺寸差异不影响这一区域 | 整幅比对 | 脚本的判据 |
| 抓帧在会话 1 进行 | `-present` 要开一个 256×256 的窗口，从 ssh 的会话 0 启动时窗口不在可见桌面 | 在会话 0 抓帧 | 开发板上 D3D9 探针的会话 0 失败、会话 1 成功 |
| 从会话 0 启动时把自身转进会话 1 | 上板命令都在 ssh 的会话 0 里运行，脚本要能在同一命令行里完成任务 | 要求调用者手动在会话 1 运行 | 脚本的 `-Inner` 与 `-OutFile` |
| PNG 解码与比对写成纯函数，用两张手工 PNG 单测 | 不需要 PIX 与探针就能核对比对逻辑 | 只在开发板上验证 | `tools/board/pix-capture.ps1` 纯函数离线单测 |
| `-present` 不带 `-seconds` | 探针的 `-seconds` 只给 `-dflip` 用，`-present` 带上它按参数错误退出 | 带上 `-seconds` 控制抓帧时机 | 探针的用法 |
| 回放失败只记录原文 | 回放要的驱动支持归 `D12-INTG-TOOL`，不是本模块的判据 | 回放失败即判本模块失败 | 判据的分工 |
| 启动、抓帧与存抓帧文件写在同一条 `pixtool` 命令行 | `take-capture` 抓“the currently launched app”，`save-capture` 存“the currently open capture”，两者都指同一个 `pixtool` 进程里的状态；`--help` 的示例就是一条命令行 | 启动、抓帧、存文件各起一个 `pixtool` 进程，抓帧前按秒数等待 | 开发板上 `pixtool --help` 原文（PIX 2611.19） |
| 探针参数整串作为 `launch` 的一个 `--<选项名>=` 选项传入 | `launch <exe>` 之后的词由 `pixtool` 解析，开发板上 `-present` 被报 `Unknown option 'present'` | 探针参数跟在探针路径后面 | 开发板实测 |
| `launch` 的选项名在运行时读 `pixtool --help launch` 取得，原文里没有时用 `--command-line=` | `--help` 全文只写 `launch <exe> [...]`，没有列出选项；本机没有 `pixtool` 与 `launch` 的选项文档。按同一台机器的帮助原文取名，PIX 版本变化时也取到该版本的写法 | 写死一个选项名 | `--help` 原文的 `--help <command>` 一行；`--command-line` 为推断 |
| 回放之前先存事件表，按事件号选事件：先绘制调用，再 `ClearRenderTargetView`，都没有时用缺省 | 缺省选择在开发板上找不到绑定了渲染目标的事件；`--global-id=` 能指定事件，事件号要从同一份抓帧的事件表取。帮助写“from a given draw call”，绘制调用排在前面；抓帧对象没有绘制调用时，清除事件是唯一写渲染目标的事件，作为退路保留 | 只用缺省选择；按固定的事件号选 | `pixtool --help save-resource` 原文；`--help` 命令表的 `save-event-list` |
| 给了 `-ReplayMarker` 时用 `--marker=` | 帮助与命令行文档的 `–marker=Terrain` 例子；有标记的抓帧对象按标记选最直接 | 只按事件号选 | `[参考: ext-src\ms-pix-docs\pixtool.html]` |
| `save-resource` 的两个选项名在运行时读 `pixtool --help save-resource` 取得 | 与 `launch` 的选项名同一做法，PIX 版本变化时取到该版本的写法；帮助里没有时不带该选项并写原因 | 写死选项名 | 开发板上的帮助原文 |
| 不按帮助的退出码判断帮助是否取到 | 开发板实测：`--help`、`--help save-resource`、`--help open-capture` 的退出码都是 -1，标准错误为空，输出完整 | 退出码非 0 即判帮助失败 | 开发板实测 |
| 回放失败时按原文接一句说明 | `E_PIX_DEVICE_CREATION_FAILED` 与 `PIXTOOL12` 两类在开发板上出现过，原因不同：前者看回放进程的两个开关，后者看所选事件与抓帧对象 | 只记原文 | 开发板实测 |

## 已知限制

- 按 `--help` 原文改过的写法尚未在开发板上验证：回放选事件与比对都没有通过的读数。
- 本机没有 `save-event-list` 的 CSV 样本，表头的取法是推断：取第一行含 `Global ID` 列的行，事件名取 `Name`、`Event` 或 `Event Name` 列，两列都按表头的列位取；字段数与表头不符、又不能拼回事件名的行跳过并计数。开发板上第一次运行时核对运行输出的 `pix-event-header:` 一行与 `events.csv`。
- 清除事件是否算“绑定了渲染目标”没有本机参考。抓帧对象 `d3d12probe -present` 因此每帧画一次方块，供脚本按第 2 条选绘制调用；绘制的写法归[图形测试程序](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）。
- `launch` 传被启动程序参数的选项名没有本机原文：脚本运行时读 `pixtool --help launch`；读不到名字含 `command-line` 或 `arg` 的选项时用推断的 `--command-line=`，并在输出里写明来源。
- 回放依赖 `D12-INTG-TOOL` 的驱动支持，现在未实现。回放失败只记录 PIX 的原文。
- 等级开关只有环境变量的形式，等级的文件形式尚未实现。D3D12 缺省打开，`pixtool` 的进程不设 `RK_D3D12` 也放行；等级缺省上限是 11_0，`-present` 要的 11_0 满足。这一项归[缺省开放与等级回退](../../integration/enablement/README.md)（`D12-INTG-ENBL`）。
- 比对通过只表示这一帧的重建一致，不覆盖设备移除、句柄泄漏与探针的其它子命令。
