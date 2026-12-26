# 构建与打包的测试

本文写组包怎么确认成功：主机自测、脚本自检、开发板装包与重启后的结果。

## 单元测试

组包脚本不另写单元测试，自检由脚本自己的断言完成。主机自测是组包的第 1 步，缺省调 `test\run-changed.ps1 -Skip tool,check`，给 `-FullTest` 时调 `test\run.ps1`：

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| 按改动选测（缺省） | 相对 `main` 的改动选中的编译检查与主机自测；工具自测与文档检查不在其中 | `pwsh -NoProfile -File test\run-changed.ps1 -Skip tool,check` |
| 主机自测（`-FullTest`） | 内核驱动的纯函数、显示单元的纯函数与固件解析。构建与打包只负责运行它，覆盖范围见被测模块的测试文档 | `pwsh -NoProfile -File test\run.ps1` |

- 结果：`run-changed.ps1` 末行 `RUN-CHANGED: PASS (<n> item(s))` 或 `run-changed: nothing to run`；`run.ps1` 末行 `SELFTEST: PASS`。退出码 0。不通过时组包停在自测这一步。
- 按改动选测的传参由 `pwsh -NoProfile -File tools\test\test-run-changed.ps1` 核对，末行 `all <n> checks passed`，退出码 0；改 `test\run-changed.ps1`、`tools\doc-lint.py` 或该单测时由 `run-changed.ps1` 自动选中。用例：
  - 从 `run-changed.ps1` 用 AST 取出估算命令行长度、超长时拒绝启动、生成 doc-lint 参数的三个函数单独调用。3000 个约 130 个字符的路径以逗号拼接，估算长度超过 32767；改为清单文件后参数只有 `-I tools/doc-lint.py --format legacy --paths-file <清单文件>`，估算长度小于 1000，清单 3000 行，首行与末行与输入相同。长度等于上限 32000 时启动，多 1 个字符时拒绝，原因行写项名、长度与上限。
  - `doc-lint.py --paths-file`：清单里两份现有文档前后加空白、中间插一个空行，输出与 `--paths` 给同两份文档时相同；与 `--paths` 重叠时输出不变；清单里不存在的一行报 `path not found`；空清单不查任何文件；清单文件不存在时退出码非 0，原因行写清单文件的路径。
  - `run-changed.ps1 -PathsFile <清单> -List`：3 份现有文档加 3000 个不存在的路径，doc-lint 一项写 `3 file(s)`；`-List` 不写清单文件；清单文件不存在时退出码 1。
  - `run-changed.ps1 -Skip`：清单是本仓库的 `tools/kmtprobe.c`、`test/hostcl.ps1`、`tools/gpudiag.ps1` 与一份文档，选出编译检查、主机自测、工具自测与文档检查四类。给 `-Skip tool,check` 时 `-List` 里没有工具自测各项（取 `-Skip build,host,check` 列出的那几项）与 doc-lint，其余各行与不给 `-Skip` 时逐行相同，首行以 `; skip tool,check` 结尾；`-Skip tool,doc-lint` 由 `host-ci.py` 报 `--skip takes check, compile, build, py, tool, host, mesa, arch; got doc-lint`，退出码 1。
- `--legacy --skip` 由 `python -I -m unittest discover -s tools/test -p test_host_ci.py` 的 `LegacySkipTest` 核对，末行 `OK`：同样四个文件，`--skip tool,check` 去掉 `tool` 一类的项、文档检查的清单为空，编译检查与主机自测各项的名字、参数、原因与次序不变；不给 `--skip` 时与 `--legacy` 接受 `--skip` 之前的 `host-ci.py`（单测按提交取出原文，在同一进程载入）的输出比较：三个键 `changed`、`items`、`lint_files` 相同，选中的项与各项的 `argv`、`why` 相同，差别只有两处，新增 `test-ps1-lint`，`check-abi` 的类由 `tool` 改为 `build`；改 `driver\rk3588gpu_ioctl.h` 时 `--skip tool,check` 仍选中 `check-abi`，`--skip build` 时不选；类名写错时 `--legacy` 打印 `error` 一项、退出码 1。
- 通过记录由 `pwsh -NoProfile -File tools\test\test-components.ps1` 的"主机自测的通过记录"一节核对（从 `tools\build.ps1` 用 AST 取出写记录与读记录的函数），末行 `all <n> component test(s) passed`：写出的记录六行，`skip` 一行是 `skip     tool,check`；跳过的类相同（次序、大小写与空白不计）时取记录的提交作起点；类不同时不取，原因写 `pass record skips check, this run skips tool,check`；没有 `skip` 一行的旧记录不取，原因写 `pass record has no skip line, this run skips tool,check`；没有记录或没有 `head` 一行时原因写 `no pass record`。
- 组包里判换行的两个纯函数由 `tools\test\cases\tools\09-build-pkg-topo.ps1` 的用例直接调用（`tools\test\test-tools.ps1` 按次序点源这一份）：含 CR 的 `.sh` 使核对失败并写出文件名与第一处 CR 的行号，LF 的通过。
- `infverif` 的判定函数 `Invoke-InfVerifCheck` 由 `tools\test\cases\tools\07-package-inf.ps1` 的用例调用（同样经 `tools\test\test-tools.ps1` 运行），`infverif` 换成按输入打印行的桩脚本：本项目的 INF 0 条警告时写一行 `infverif ok (rk3588gpu.inf, /w /v, 0 warning(s))`；输入取生成驱动包日志原文的两条 `WARNING(2083)`（`[hmft_device_delreg]`、`[mjpgdec_device_delreg]` 没有被引用）时停止，失败行写 INF 名、模式与 `2 warning(s)`；社区驱动的 INF（`rk3xi2c.inf`，`/v`）1 条警告只计数、记为 `(third-party)`；退出码 1 时停止。
- 带开关的改写结果用真 `infverif` 核对：仓库的 `driver\rk3588gpu.inf`（基础包里已含 MJPEG 解码 MFT 的四个文件与两节注册，没有它的删除节；四个专利开关不写）依次经 D3D12、编码 MFT 两次改写，`DriverVer` 盖为 `11/24/2026,30.0.1124.1`，运行 `infverif /w /v`，结果 `INF is VALID`、0 条 `WARNING`。不删 `[Hmft_Device_DelReg]` 的改写对同一输入报一条 `WARNING(2083)`；两种改写结果逐行比较，差异只是 `[Hmft_Device_DelReg]` 一节。

## 组包自检

`tools/build.ps1` 在组包过程中逐项断言，任一项不成立即停：

- 输入：mesa 包带整套多架构 ICD 件；三份 UMD 的机器类型与导出名正确；垫片的两个视图与同目录实体同名同导出。
- INF：各份 INF 盖章后仍是 ASCII；本项目 INF 的 `infverif /w /v` 与社区驱动 INF 的缺省要求都退出码 0，日志第一行是 `mode: <参数> (<理由>)`；本项目的 INF 0 条 `WARNING`，每份一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))`。
- 签名：`.sys` 与 `.cat` 的签名者指纹与测试证书一致。
- 包内：`wddm\` 有两份 ICD 清单且 `library_path` 正确；OpenCL 四件齐全且没有 `OpenCL.dll`；`vulkan\` 的实体不转发、依赖只有系统 DLL。
- 换行：包里每一份 `.sh` 没有 CR 字节；有 CR 时组包失败，失败行写文件名与第一处 CR 的行号。
- 清单：`SHA256SUMS` 覆盖包内全部文件，包内文件与来源同哈希。
- 版本：四份 `.sys`（GPU 驱动两个变体、采集驱动、输入音频驱动）的 `FileVersion` 等于本次版本号，证明增量编译时 `.rc` 跟着版本号重编了；GPU 驱动两个变体与采集驱动的 `.sys` 里以 NUL 结尾的 ASCII 版本串只有本次版本号一个，证明包含生成版本头的源文件也重编了。

## 增量编译与 ACPI 表复用的核对

改动版本号的写法、内核工程的编译目标或 ACPI 表的复用条件后，在同一工作树上按下面的次序运行 `pwsh -NoProfile -File tools\build.ps1 -WithD3d12 -NoIdd`，两次之间不改任何文件：

| 次序 | 核对 | 期望 |
|---|---|---|
| 连续第二次 | `build-hdmirx.log` 的 `ClCompile` 一节 | 只有 `hrx_diag.c` 一个 `.c`，另有 `.rc` 与链接 |
| 连续第二次 | `build-hdmirxaud.log` 的 `ClCompile` 一节 | 没有 `.c`，只有 `.rc` 与链接 |
| 连续第二次 | `build-arm64.log` 与 `build-arm64-mcdm.log` | 只重编报告版本的五个源文件与 `.rc` |
| 连续第二次 | 结果行 `ssdt` | `ok (inputs unchanged, reused): …`，两份表的哈希与第一次相同 |
| 连续第二次 | 四份 `.sys` 的 `FileVersion` 与三份 `.sys` 内嵌的版本串（结果行 `<工程> version: ...`） | 等于第二次的版本号 |
| 只改 `acpi\gpu0-ssdt.asl` 的时间戳 | 结果行 `ssdt` | 仍为 `reused`，哈希不变 |
| 改 `acpi\gpu0-ssdt.asl` 的一个字节（核对后恢复） | 结果行 `ssdt` | 调 `build-ssdt.ps1` 重新生成，结果行为 `ok: …` |
| 每次之后 | `git status --short --untracked-files=no` | 为空：生成的版本头在中间目录里，不纳入版本管理 |

改动版本头的生成方式后，另在同一工作树上不经组包脚本直接运行 MSBuild（命令同 `tools\build.ps1` 第 2 步，`/p:Rk3588GpuVersion=` 或 `/p:Rk3588HdmiRxVersion=` 给两个不同的版本号各一次，再不给一次）：每次 `.sys` 的 `FileVersion` 与内嵌的版本串都等于这一次给的版本号（不给时为 `0.0.0.0`）；第二、三次只重编报告版本的源文件与 `.rc`。

## 开发板测试

1. 把包拷到开发板，运行包根的 `install-resident.ps1`。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1
   ```

   结果：`kmd` 行含 `installed <版本>`，`umd` 行为 `ok`，末行 `RESULT: OK`。ACPI 表被换过时以 3010 结束，要重启。

2. 重启开发板，再运行一次同一脚本。

   结果：`RESULT: OK`；`kmd` 行显示版本已是最新（`skipped (already <版本>)`），`acpi` 行为 `same (already the package table)`。

3. 看 `C:\rock5t\gpu\logs\resident-<时间>.log` 的 UMD 注册行。

   结果：`registration: ok: 3 x ...\rk3588gpu_umd.dll (UserModeDriverName), 3 x ...\rk3588gpu_umd_x86.dll (UserModeDriverNameWow) + rk3588gpu_umd_arm64.dll + rk3588gpu_umd_x64.dll`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | 常驻安装 `RESULT: OK`；设备 `ACPI\RKCP3005\0` 状态正常；五块显示窗口取自资源表 |
| 2026-10-27 | 0.0.1027.1150 | 首次安装换表以 3010 结束，重启后 `RESULT: OK`；`kmd`、`acpi`、`umd` 三项与包一致 |
| 2026-11-05 | 0.0.1105.158 | 连接器驱动 `11/04/2026,0.2.0.52` 与寄存器工具 `11/04/2026,0.2.0.49` 每次出包盖新的 `DriverVer`：不删旧驱动包直接安装，`pnputil` 不再判为已是最新，新文件生效 |
| 2026-11-06 | 30.0.1106.355 | 版本号第一段由 0 变 30，从 0.0.1105.2337 常驻安装：`RESULT: OK`，`kmd` 行 `installed 30.0.1106.355, device restarted`，不重启系统；`acpi` 行 `same` |
| 2026-11-06 | 30.0.1106.1134 | 从 30.0.1106.355 常驻安装：`RESULT: OK`，`kmd` 行 `installed 30.0.1106.1134, device restarted`，不重启系统；`acpi` 行 `same`。Vulkan 包带 OpenGL |
| 2026-11-29 | 电脑 | 按改动选测的文档检查改为经清单文件传参：`tools\test\test-run-changed.ps1` 全部通过；工作树相对 `main` 改动 1057 个文件，运行 `test\run-changed.ps1`，doc-lint 一项经清单文件查 972 个文件（逗号拼接时为 36122 个字符），正常启动，不再报 `文件名或扩展名太长` |
| 2026-12-19 | 30.26.1219.1732 / 30.26.1219.1801（`PROFILE=release`，`-Db_ndebug=true`） | 独立的一套构建目录全量三架构（`arm64`/`x64`/`x86`）编译 `opencl`/`linux`/`mcdm` 全部组件通过（期间修掉 `mesa/package.ps1` 在 release 档无 `.pdb` 时报错，`4d047bb0a`），`APIVALIDATOR PASS`（33 文件），4 个 ARM64 UMD 体积较 `dev` 档缩小 1.4～2.4 MB；另验 `tools\build.ps1 -Profile release -Release`（`30.26.1219.1801`）开发文件全剔、3 份 `build-info.txt` 本机绝对路径残留 0、`SHA256SUMS` 200/200 一致。开发板热更新安装 `30.26.1219.1732`（`RESULT: OK`，免重启）实测：判据运行器跑 11 个切片全 PASS（`pass=305 fail=0 skip=0`，无事件 41/1001/6008），含 `CMP-REG-ARCH:three-arch`（27.7 s）、`CMP-FEAT-D3D11:clinterop-share`（三架构 36/0，缺省 GPU 影子）、`CMP-FEAT-D3D11:cts-d3d11`（268/268 PASSED，缺省 GPU 影子）、`D12-LOAD-VER:agility`、`D12-ADV-RT:rt11`/`rt11-arch`/`rt12-d3d12`（25.8 s）/`vkray`/`rtperf`（`differing_rays=0`）、`D12-TEST-APPS:dxr`、`VID-TEST-APPS:regress-d3d12`；补跑四接口性能基准 4/4 PASS（`d3d11.fill` 7.1626、`d3d12.fill` 3.0801、`gl.fill` 3.088、`vk.fill` 7.5642 Gpix/s，klog `E=0`）与 `d12-regress -All` 除历史缺省关 `off` 组外全部 25 个功能组 + `klog`/`klog reset` PASS（164,589 行 klog 0 E / 0 reset） |
| 2026-12-22 | 30.26.1222.2231（`-Release`） | 包内二进制不含开发工作区路径：满足。`privacy-scan.py` 的 `binary_workspace_path` 为 0，另对整个包目录按字节搜索工作区路径，未命中。同一扫描对 30.26.1222.1827 报告 4 个文件：`rk3588hdmirxaud.sys`（1 处）与 `libEGL.so.1`、`libgallium-26.0.8.so`、`libvulkan_panfrost.so`（17、917、730 处） |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上运行，`切片` 项在开发板上运行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/build.ps1`、`gpu-win:test/run-changed.ps1` | — |
| `components` | L2 | `pwsh -NoProfile -File tools\test\test-components.ps1` | `^all [0-9]+ component test\(s\) passed$` |
| `run-changed` | L2 | `pwsh -NoProfile -File tools\test\test-run-changed.ps1` | `^all [0-9]+ checks passed$` |
| `loaded` | 切片 | `INS-PKG-SIGN:loaded` | — |

- `code` 写组包的主流程与组包第 1 步调的按改动选测。`mesa/` 下的构建脚本归各用户态驱动模块，不写进来。
- `components` 是通过记录与组件比较；`run-changed` 是按改动选测的传参。
- `loaded` 写在[签名](../signing/README.md)（`INS-PKG-SIGN`）的判据文件里：每一次上板装包都按本模块的脚本出包并装到开发板，这一片只读核对装上的驱动由测试证书签名、服务在运行、设备状态为 `OK`，即组包、签名与安装的结果在开发板上可用。
