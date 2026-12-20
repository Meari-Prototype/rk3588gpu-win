# OPM 如实回答的测试

本文件写 `opmprobe` 的用法、每行输出的含义、开发板判读与验证记录。内核对 OPM 的四个版本一律返回 `STATUS_NOT_SUPPORTED`，微软文档没写应用侧这时得到什么码（见 [README.md](README.md) 的“返回值为什么不改”）。因此，用探针在本机与开发板上实际调用一遍并记录。

## 工具用法

程序不开窗口、不访问注册表、不绘制任何内容，输出只进控制台。会话 0 里没有桌面显示器，程序输出一行提示后退出。它按顺序做五步：

1. `EnumDisplayMonitors` 列出桌面上的显示器。
2. `GetMonitorInfoW` 取设备名（`\\.\DISPLAY1` 这类）。
3. `EnumDisplayDevicesW` 找到这个设备名对应的适配器说明（`DeviceString`）。说明含 `RK3588` 的视为本驱动，INF 里的说明是 `RK3588 GPU`（`driver/rk3588gpu.inf`；旧驱动包是 `RK3588 Mali-G610 GPU` 与 `RK3588 Mali-G610 GPU (WDDM render-only)`，同样含 `RK3588`）。
4. 对 `OPM_VOS_OPM_SEMANTICS` 与 `OPM_VOS_COPP_SEMANTICS` 各调用一次 `OPMGetVideoOutputsFromHMONITOR`。
5. 对每个输出调用 `IOPMVideoOutput::StartInitialization`，成功时只记证书长度并立即释放证书缓冲，最后逐个 `Release`、释放输出数组。

探针不调用 `FinishInitialization`：那一步要证书里的公钥做密钥交换，本驱动没有证书，不会经过那一步；探针只看初始化能否起步。

```
mesa\tests\out\arm64\opmprobe.exe          # 开发板（tools\build.ps1 复制到包根）
mesa\tests\out\x64\opmprobe.exe            # 电脑
mesa\tests\out\x64\opmprobe.exe -h         # 用法（英文）
```

| 项 | 含义 |
|---|---|
| 缺省 | 运行上面五步，末尾输出 `TEST` 与 `RESULT` 行 |
| `-h` | 输出用法，退出码 0 |
| 别的参数 | 输出 `ERROR: unknown option`，退出码 64 |

| 退出码 | 含义 |
|---|---|
| 0 | `PASS` 或 `SKIP` |
| 1 | `FAIL`（本驱动的显示器上有输出初始化成功） |
| 2 | 桌面上没有显示器，输出一行 `no monitors (run in session 1)` |
| 3 | `CoInitializeEx` 失败，输出一行 `ERROR: CoInitializeEx failed`。不用 1，1 已表示 `FAIL` |
| 64 | 用法错 |

## 每行的含义

| 行 | 含义 |
|---|---|
| `OPM mon=<i> dev=<设备名> adapter="<说明>" ours=<0&#124;1> vos=<opm&#124;copp> get=0x<hr> (<名字>) outputs=<n>` | 每台显示器每种语义一行。`mon=` 从 1 起编号。`get=` 是 `OPMGetVideoOutputsFromHMONITOR` 的返回码，括号里是码名；`outputs=` 是得到的输出个数，调用失败时为 0 |
| `OPM mon=<i> vos=<opm&#124;copp> out=<k> start=0x<hr> (<名字>) certlen=<n>` | 每个输出一行。`start=` 是 `StartInitialization` 的返回码；`certlen=` 是证书长度（字节），调用失败时为 0 |
| `TEST opm_not_initialized PASS&#124;FAIL&#124;SKIP` | 判据行：本驱动的显示器上没有一个输出初始化成功为 `PASS`；有成功为 `FAIL`；桌面上没有本驱动的显示器为 `SKIP`（电脑上通常如此） |
| `RESULT monitors=<n> ours=<n> outputs=<n> started=<n> exit=<码>` | 汇总：桌面显示器数、本驱动的显示器数、得到的输出总数、初始化成功的输出数、退出码 |

错误码名字：`S_OK`、`E_FAIL`、`E_INVALIDARG`、`E_NOTIMPL`、`E_UNEXPECTED`、`E_OUTOFMEMORY` 六个标准码，加 `winerror.h` 从 `0xC0262500` 起的 `ERROR_GRAPHICS_OPM_*`、`ERROR_GRAPHICS_COPP_NOT_SUPPORTED` 与 `ERROR_GRAPHICS_PVP_*`；表外的码输出 `unknown`。

## 开发板判读

1. 在会话 1 运行包里的 arm64 版（上一节的缺省命令，不带参数），把输出原样取回。
2. 判 `TEST opm_not_initialized PASS`：两台显示器的 `adapter=` 都含 `RK3588`（`ours=1`），每个输出一行 `start=`，全部不是 `0x00000000`。
3. 把每行 `get=` 与 `start=` 的错误码记进下面的验证记录：微软文档没写这个码，开发板读数就是答案，浏览器与应用的退回行为由它解释。
4. 看 `RESULT` 行的 `outputs=` 与 `started=`：`outputs=` 说明系统认为本驱动有几个 OPM 视频输出；`started=` 应为 0。
5. 回收运行期间的内核日志，看有没有新的 `ddi: QueryInterface` 行。有则说明系统按应用的调用重新查询了接口，按实际情况记录；日志行的格式见 [reference.md](reference.md)。

`FAIL` 的读法：某个 `start=0x00000000 (S_OK)` 说明有一层给 OPM 放了行。把整份输出与内核日志交回，先查是运行时还是驱动提供的出口，不改驱动的返回值。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1106.2320 | 复制模式，桌面一台显示器（`ours=1`）。`vos=opm`、`vos=copp` 两行都是 `get=0x80070032 (unknown) outputs=0`，没有 `start=` 行。`0x80070032` 是 Win32 错误 `ERROR_NOT_SUPPORTED` 对应的 HRESULT，应用得到的就是这个码。`TEST opm_not_initialized PASS`，`RESULT monitors=1 ours=1 outputs=0 started=0 exit=0`。探针运行期间内核日志没有新的 `ddi: QueryInterface` 行：本次开机的查询行都在第 28～31 秒 |
