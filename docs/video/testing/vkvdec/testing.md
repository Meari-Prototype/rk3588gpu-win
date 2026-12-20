# Vulkan 视频探针的测试

本文件写探针 vkvdec 的构建命令、各组的判据，以及开发板上的用法。做法与向量口径见 [design.md](design.md)。

## 构建

x64 与 ARM64 各编一次。程序表里只有这两个架构有 `vkvdec`：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Src mesa\src\mesa-26.0.8 -Only vkvdec
```

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Src mesa\src\mesa-26.0.8 -Only vkvdec
```

产物在 `mesa\tests\out\x64\vkvdec.exe` 与 `mesa\tests\out\arm64\vkvdec.exe`，构建摘要写在同目录的 `build-info.txt`。程序不链 Vulkan 导入库，只依赖系统 DLL。

## 命令与判据

| 命令 | 判据 |
|---|---|
| `vkvdec.exe -caps` | 每项 `TEST` 为 PASS 或 SKIP，`fail=0`；报出的 `maxDpbSlots`、`maxActiveReferencePictures`、尺寸界、两个码流对齐与访问粒度与驱动的能力表相同。 |
| `vkvdec.exe -sync` | 时间线的"先提交等待、后信号"、二值信号量在 3D 与视频队列之间各 100 轮、队列与设备等待、空提交、事件都通过；正常帧的查询为 COMPLETE（`TEST sync-query-good PASS a valid frame reports COMPLETE`），片偏移越界的帧的查询为 ERROR（`TEST sync-query-bad PASS a slice offset beyond the buffer range reports ERROR`）；末行 `fail=0`，退出码 0。 |
| `vkvdec.exe -h264` | 每段向量的逐帧 CRC32 与向量头的摘要相同，`fail=0`。 |
| `vkvdec.exe -h265` | Main 与 Main 10 各段逐帧 CRC32 相同。 |
| `vkvdec.exe -vp9` | profile 0 与 profile 2 各段逐帧 CRC32 相同。 |
| `vkvdec.exe -av1` | 8 位、10 位与胶片颗粒各段逐帧 MD5 相同。 |
| `vkvdec.exe -p010` | 三种编码的 10 位段按 10 位两平面格式读回后摘要相同；8 位段为 SKIP。 |
| `vkvdec.exe -bad` | 片偏移越界与缺参考的查询为 ERROR 或与向量所列相符；截断码流的查询为 ERROR 或 COMPLETE（取决于视频单元是否报错，状态写在 `bad-truncated` 一行）；进程不崩、设备不丢失；末行 `fail=0`。 |
| `vkvdec.exe -multi` | 两个会话各自的逐帧摘要相同，交替提交不互相干扰。 |
| `vkvdec.exe -all` | 以上各组全部运行，末行 `RESULT pass=<n> fail=<n> skip=<n>`，`fail=0`，退出码 0，输出里没有 `Assertion failed`。只有 `RESULT` 行而 `fail` 不为 0 时判不通过。 |

末行 `RESULT pass=<n> fail=<n> skip=<n>`。退出码 0 表示没有 FAIL，1 表示有 FAIL，2 表示命令行参数不认识。

## 开发板步骤

1. 把 `vkvdec.exe` 复制到开发板，与 `vulkan-1.dll` 及 ICD 放在一起。
2. 运行 `vkvdec-arm64.exe -caps`。结果：末行 `RESULT pass=<n> fail=0`；队列族多一个带 `VIDEO_DECODE` 的；四种编码各有一行能力。
3. 运行 `vkvdec-arm64.exe -all`。结果：各编码每段的逐帧摘要与内置参照相同，`fail=0`；错误码流一项只要求查询返回 ERROR、设备不丢失。
4. 运行 `vkvdec-arm64.exe -sync`。结果：同步各项通过，`fail=0`，并打印用时。
5. 在开发板上运行 x64 的 `vkvdec.exe -all`，装载 `vulkan_panfrost_x64.dll`，判据与第 3 步相同。
6. 设 `RK_VK_VIDEO=0` 后运行 `vkvdec.exe -caps`。结果：报没有视频队列族，全部为 SKIP，退出码 0。

全部步骤离屏，屏幕上没有可见画面。经 ssh 运行时不把输出重定向到文件，直接读回标准输出。

## 跳过规则

驱动没报出的能力记 SKIP，不记 FAIL：没有视频扩展、没有视频解码队列族、某个编码的 profile 一条也没报出、`-p010` 遇到 8 位段、向量无法解析、设备无法创建，都属于这一类。能力报出之后的解码结果、摘要、查询状态与同步不符记 FAIL。找不到物理设备时 `physical-device` 记 SKIP，退出码 0。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-02 | 30.0.1202.2241，切片 `VID-TEST-VKV:probe-fixes` | 探针四处修复（AV1 全局运动下标、10 位摘要取样、带颗粒的 `show_existing_frame`、缺参考一项的查询范围）上板：`-all` 末行 `RESULT pass=62 fail=0 skip=0`，`-bad` `RESULT pass=5 fail=0 skip=0`，`-p010` `RESULT pass=4 fail=0 skip=0`，三步内核日志干净。 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-VKV:probe-fixes`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/vkvdec/` | — |
| `build` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vkvdec -Src {mesa-src}` | `^BUILD-TESTS PASS arch=x64 programs=1 warnings=0 ` |
| `build-arm64` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch arm64 -Only vkvdec -Src {mesa-src}` | `^BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 ` |
| `probe-fixes` | 切片 | `VID-TEST-VKV:probe-fixes` | — |

- `code` 写 [README.md](README.md)"代码位置"表的 `mesa/tests/vkvdec/`（只有 `vkvdec.c`）。探针包含的向量与解析头在 `mesa/tests/vdecprobe/`，归[解码探针](../vdecprobe/README.md)（`VID-TEST-VDEC`）；构建入口 `mesa/tests/build-tests.ps1` 是各探针共用的脚本；两者都不写进来。
- 探针没有主机单测，在电脑上运行时选到的是本机显卡，结果随本机的 Vulkan 驱动而变，不作判据。`build` 与 `build-arm64` 按"构建"一节编两个架构，核对 0 警告；切片上传的是 ARM64 一份。两项都要 `-Src` 的 mesa 树，未在本机实跑；末行取 `build-tests.ps1` 的 `BUILD-TESTS PASS arch=<arch> programs=1 warnings=0 machine=<ARCH>`。
- `probe-fixes` 判 `-all`、`-p010`、`-bad` 三次运行都 `fail=0`、没有 `Assertion failed`：不写开关、不重启，按缺省状态验证——三种解码按缺省都是开的（包的 INF 把适配器键 `VideoDecodeH264` 与 `VideoDecodeHevc` 写成 1，AV1 由驱动按缺省上电）；前提由切片的 `Preflight` 读这三项判，有一项不是没写或 1 时判 `INVALID`。离屏、没有可见画面、不需要有人在场。"开发板步骤"的 `-caps`、`-sync`、x64 的 `-all` 与 `RK_VK_VIDEO=0` 几步判的是驱动的解码能力，切片在 [视频队列与解码](../../vulkan-video/decode/testing.md)（`VID-VKV-DEC`）的判据文件里（`caps`、`sync`、`all-x64`、`novideo`），本表不列。
