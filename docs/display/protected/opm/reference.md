# OPM 如实回答的参考

本文件写两种日志行的格式与含义，以及接口名表的来源。职责与边界见 [README.md](README.md)。

## 接口查询行

| 行（原文） | 级别 | 含义 |
|---|---|---|
| `ddi: QueryInterface {<GUID>} (<名字>) version <版本> size <大小> uid 0x<设备号> -> 0x<状态码>[: <原因>]` | `I` | 每次接口查询一行。GUID 写法与日志原有格式相同（`%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x`）。名表里的 GUID 在括号里写接口名；返回 `STATUS_NOT_SUPPORTED` 时末尾写原因。名表外的 GUID 不写名字与原因 |
| `ddi: QueryInterface (no interface GUID, args %p) -> 0x<状态码>` | `I` | 入参没有 GUID 时的一行，不写名字 |

- 名表外的查询另有一行 `W ddi: QueryInterface -> 0x<状态码>`；名表里的接口返回 `STATUS_NOT_SUPPORTED` 时原因已写在 `I` 行末尾，不再记这一行 `W`。判定在 `RkgLogQueryInterface`（`driver/ddi.c`）。
- 2.7～3.1 档交出三个接口：I2C 两版、被动散热与显示诊断接口（`{962639F3-…}`）。显示诊断接口交出时不写原因，名表这一行的原因为空，`I` 行末尾因此没有原因；没有显示上下文、版本或大小不符时由交出函数另写一行 `W` 说明原因（见 [显示诊断接口的参考](../../../kmd/diagnostics/display-diag/reference.md)）。
- 3.2 档交出 WDDM 特性接口（名字 `WDDM feature`，返回成功）时不写原因，也不记 `W` 行。
- 例，查询 OPM 第 1 版的日志行按 `RkgLogQueryInterface` 的格式为：`ddi: QueryInterface {bf4672de-6b4e-4be4-a325-68a91ea49c09} (OPM v1) version 1 size 104 uid 0xffffffff -> 0xc00000bb: no OPM certificate (needs a vendor OPM license)`。

## 受保护内容能力汇总行

| 行（原文） | 级别 | 含义 |
|---|---|---|
| `protected content: OPM not provided (no OPM certificate), HDCP not implemented, protected session DDIs not provided, no VPR and no hardware-protected allocations` | `I` | 查询 OPM 第 1 版并返回 `STATUS_NOT_SUPPORTED` 后紧接一行。系统每次添加设备只查询一次 OPM 第 1 版。因此，开发板实测每次添加设备一行 |

四段的含义：OPM 不提供（没有厂商 OPM 证书）；HDCP 没有实现；受保护会话 DDI 不挂接；没有视频保护区（VPR）与硬件保护分配。每段的现状写在各小模块：OPM 见 [README.md](README.md)，受保护会话见 [受保护会话与硬件保护分配](../protected-session/README.md)。

## 接口名表

- 名表在 `driver/qiname.h`：17 个 GUID（互不相同），按 GUID 查名字、原因与类别。类别四种：OPM 四个版本、GPU 分区（`not implemented`）、其余接口（`not provided`）、表外（查不到）。
- 名字照 WDK `dispmprt.h` 的 GUID 宏名（例如 `GUID_DEVINTERFACE_OPM` → `OPM v1`）；面板缓冲控制一项 `{7D1788D3-…}` 头文件里没有，名字按 `dxgkrnl.sys` 的 `DpiFdoInitializePanelBufferControl` 确定。
- 单测输入开发板日志的 22 条 GUID 文本（真实输入），逐条核对名字、原因与类别；组名 H42（`test/hosttest_core.c`）。
