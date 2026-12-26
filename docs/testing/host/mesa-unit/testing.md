# mesa 单元测试的运行方法

- 文档号：`TST-HOST-MESA`。

本文件写四件事：怎样在电脑上运行 mesa 单元测试、怎样判通过、覆盖哪些模块、怎样加新测试。文末写开发板上的旧清单。

## 在电脑上运行

1. 用一条命令构建并运行全部测试：脚本先编译整个构建目录，再运行测试。命令在仓库根目录运行。单测在 x64 与 x86 两种构建目录运行，x86 的交叉配置在电脑上直接运行 32 位程序；本项目的 D3D12 单测要带 `-D3d12`。

   ```
   pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <x64 构建目录> -DriverDir <仓库>\driver -Test
   pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x86 -Src <mesa 工作树> -BuildDir <x86 构建目录> -DriverDir <仓库>\driver -Test
   ```

   结果：未配置过的构建目录先输出 `== meson setup (<架构>)`；随后输出 `== meson compile (<架构>)` 与 `== meson test (<架构>)`，然后逐条测试一行。看到 `Fail: 0`、没有 `Timeout:` 行且脚本退出码为 0 即通过。

2. 只构建与运行指定的套件。`-Suites` 取逗号分隔的套件名，可以给多个；套件表与按改动选套件的规则见 [suites.md](suites.md)。

   ```
   pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <x64 构建目录> -DriverDir <仓库>\driver -Test -Suites d3d12-pres,kmod
   ```

   结果：先输出 `== meson compile skipped: -Suites selects the tests, meson test builds what they need`，只编选中测试依赖的目标，不更新驱动产物；随后只剩这两个套件的行（Meson 的完整套件名是 `mesa:d3d12-pres`）。

- 不给 `-BuildDir` 时，主档的构建目录是 `mesa\build\<架构>`，`-D3d12` 档是 `mesa\build\d3d12-<架构>`，`-Gl` 档是 `mesa\build\gl-<架构>`；测试结果与日志都在构建目录里。
- 构建目录已配置时脚本不重新配置，只在目录里存的选项与本次不同时改写，每项先输出一行（选项、存的值、本次的值）：`panfrost-d3d12`、`pan-precomp-dir`、`panthor-win-shim-dir` 用 `meson setup --reconfigure`，`rk3588gpu-driver-dir`、`shader-cache`、`zlib` 用 `meson configure`。`pan-precomp-dir`、`panthor-win-shim-dir` 指向运行脚本的工作树，同一构建目录换一棵工作树构建时由此改写。
- `rk3588gpu-driver-dir` 不随运行脚本的工作树改写：不给 `-DriverDir` 时，单测读的共享契约头（例如 `driver\video_wtab.h`）仍是目录里存的那一份。`-Test` 运行单测之前输出一行 `== driver headers: <目录> (git: <提交> <引用>)`；那份 `driver\` 与运行脚本的工作树 `HEAD` 的 `driver\` 内容不同时，再输出一行 `== WARN: driver headers in <目录> differ from driver\ at <提交> ...`。见到这一行时，失败可能来自另一份驱动头，按本工作树复测要加 `-DriverDir <本工作树>\driver`。
- 机器文件（`mesa\cross\` 下）也按工作树取，meson 只在 `-Clean` 时重新登记。登记的路径与本次不同时，内容相同则沿用并输出一行；内容不同或登记的文件已不存在时脚本停止，要求 `-Clean`。
- `-Clean` 才完整地重新配置。
- 编译失败时脚本打印 `meson compile 失败`（`-Suites` 时为 `ninja 编译选中测试的依赖失败`）并退出，不运行测试。
- 测试以 8 个进程并行运行，超时倍数 3（`--timeout-multiplier 3`），理由见 [suites.md](suites.md) 的"耗时的来源"。
- 整组只有超时、没有失败时，脚本把超时的几项按 1 个进程、同样的超时倍数单独再运行一次，每项先打印一行 `== 超时重跑：<测试> 在整组并行运行中 <秒> s 超时`，再打印 `meson test 超时项单独重跑退出码 <码>（明细：<构建目录>\meson-logs\testlog-timeout-rerun.txt）`，脚本的退出码取再次运行的退出码。有失败时不再运行。一直不结束的测试再次运行时同样超时。
- 单条重新运行：在 `meson test -C <构建目录> --no-rebuild --print-errorlogs --timeout-multiplier 3` 后加测试名。
- 直接调 meson 时，先把它所在的 Python 用户目录 `Scripts` 加进 PATH。脚本自己就是这么做的。

## 判读

- 每条测试一行，形如 `<序号>/<总数> <suite> - mesa:<测试名> OK <耗时>`。失败时 `OK` 换成 `FAIL`，行尾带 `exit status <码>`。
- 汇总行是 `Ok: <通过数>` 与 `Fail: <失败数>`，有跳过或超时的测试时另有 `Skipped:`、`Timeout:` 两行，超时的测试一行写 `TIMEOUT`。之后脚本输出一行 `meson test 退出码 <码>（明细：<构建目录>\meson-logs\testlog.txt）`。
- 判通过的条件：`Fail: 0`、没有超时，且脚本退出码为 0。脚本把 meson test 的退出码原样作为自己的退出码。
- 失败用例的完整输出另在 `<构建目录>\meson-logs\testlog.txt`。`--print-errorlogs` 已把它输出到控制台。
- suite 名取控制台行 ` - ` 前的一段；` - ` 后是 `项目名:测试名`，本项目是 `mesa:<测试名>`。多个 suite 的测试显示成 `compiler+nir`。上游测试的 suite 是 `util`、`format`、`compiler`、`nir`、`spirv`、`vulkan`、`zlib`、`panfrost`。本项目的测试除原来的 `panfrost` 或 `d3d12` 之外另带一个模块套件，显示成 `panfrost+kmod`、`d3d12+d3d12-cmd` 一类；套件表见 [suites.md](suites.md)。离线着色器编译的四项只带 `offline-compile` 一个套件。
- `offline-compile` 的离线设备参数固定，四类管线要的扩展与特性都应报出。物理设备缺其中某项时，该项判失败（以 1 退出，计入 `Fail:`），不记为跳过；输出里有一行 `FAIL <管线> (...): unsupported, ...`，写明管线、阶段、缺的扩展或特性与物理设备名。四项全部通过时是 `Ok: 4`、`Fail: 0`，没有 `Skipped:` 行。

## 排查 `%TEMP%` 中的 `MEM????.tmp` 写满

- 当 `panvk_clip_cull`、`panvk_viewport_array`、`nir_tests` 超时，或 `spirv_tests`、`util_tests` 失败时，先查看 `%TEMP%` 中 `MEM????.tmp` 的个数。统计个数的命令如下：

  ```powershell
  (Get-ChildItem "$env:TEMP\MEM????.tmp").Count
  ```

- 这些文件由旧版本的 `u_memstream` 留下：该版本在 Windows 上用 `GetTempFileName` 建临时文件，关闭时未能删除。当前版本以 `D` 模式打开临时文件，最后一个句柄关闭或进程结束时由系统删除。
- 文件名只有 4 位十六进制，一个目录最多 65535 个。个数达到 65535 时，`GetTempFileName` 找不到可用的名字，每次调用都要试完全部名字，测试因而超时或失败。
- 个数为 65535 时，按以下步骤处理：
  1. 删除 `%TEMP%` 中的全部 `MEM????.tmp` 文件。该命令仅删除这些文件，不影响其它临时文件。

     ```powershell
     Remove-Item "$env:TEMP\MEM????.tmp"
     ```

  2. 重新运行测试。

## 覆盖哪些模块

下表是注册在 `src/panfrost/lib/kmod/meson.build` 的本项目测试，只测纯逻辑。每个测试覆盖什么，写在被测模块的测试文档里；这里只列名字与去处。D3D12 用户态驱动的单测注册在 `src/panfrost/d3d12/tests/meson.build`，按套件列在 [suites.md](suites.md)。

| 测试 | 被测模块 |
|---|---|
| `pan_wddm_xport_d3dddi` | [任务提交](../../../umd-common/kmod-win/submission/README.md) |
| `pan_wddm_kmod_vm_sync`、`pan_wddm_fence_share`、`pan_wddm_kmod_paging` | [同步的测试](../../../umd-common/kmod-win/sync/testing.md) |
| `pan_wddm_kmod_bo_import`、`pan_wddm_kmod_share_open`、`pan_wddm_kmod_va_resv` | [设备与显存](../../../umd-common/kmod-win/device-memory/testing.md) |
| `pan_wddm_kmod_adapter`、`pan_wddm_priv_msg` | [虚拟机里的 kmod 后端](../../../virtualization/umd-guest/kmod/testing.md) |
| `pan_wddm_umdetw`、`pan_wddm_kmod_umdetw` | [ETW 事件与诊断报告](../../../kmd/diagnostics/etw/README.md) |
| `d3d10umd_rotate_identity` | [flip 与合成交换链的测试](../../../d3d-umd/present/flip-swapchain/testing.md) |
| `d3d10umd_shared_sync` | [跨进程共享资源的测试](../../../d3d-umd/resources/shared-resources/testing.md) |
| `d3d10umd_umd_policy` | [资源与上传的测试](../../../d3d-umd/resources/resources-upload/testing.md) |
| `d3d10umd_uav_policy` | [UAV 缓冲](../../../d3d11/uav/buffers/README.md) |
| `d3d10umd_uav_view` | [UAV 视图](../../../d3d11/uav/views/README.md) |
| `d3d10umd_uav_bind` | [UAV 绑定](../../../d3d11/uav/binding/README.md) |
| `d3d10umd_uav_counter` | [UAV 计数](../../../d3d11/uav/counters/README.md) |
| `d3d10umd_uav_clear` | [UAV 清除](../../../d3d11/uav/clear/README.md) |
| `d3d10umd_present_kit_screen`、`d3d10umd_present_kit_nir`、`d3d10umd_present_kit_cs` | [blt 交换链的测试](../../../d3d-umd/present/blt-swapchain/testing.md) |
| `d3d10umd_dxgi_offer`、`pan_resource_offer` | [移交与回收](../../../d3d-umd/resources/offer-reclaim/testing.md) |
| `d3d10umd_gamma_caps` | [Gamma 斜坡](../../../display/color/gamma-ramp/testing.md) |
| `d3d10umd_mpo_present` | [多平面呈现](../../../d3d-umd/present/mpo-present/testing.md) |
| `pan_bo_cache` | [panfrost 的 Windows 后端](../../../d3d-umd/gallium/panfrost-win/testing.md) |
| `pan_device_id`、`pan_subgroup_caps` | [扩展](../../../compute/opencl-features/extensions/README.md) |
| `pan_resource_ext_mem_win32` | [外部内存](../../../compute/opencl-features/external/README.md) |
| `pan_compute_caps` | [panfrost 的计算能力](../../../compute/rusticl-win/panfrost-caps/testing.md) |
| `d3d10umd_format_caps` | [格式与能力](../../../d3d11/feature-level/formats/README.md) |
| `d3d10umd_uav_format_caps` | [UAV 格式能力](../../../d3d11/uav/format-caps/README.md) |
| `d3d10umd_d3d9_open`、`d3d10umd_d3d9_caps`、`d3d10umd_d3d9_functable`、`d3d10umd_d3d9_alloc`、`d3d10umd_d3d9_lock`、`d3d10umd_d3d9_shader_scan`、`d3d10umd_d3d9_present`、`d3d10umd_d3d9_state_convert`、`d3d10umd_d3d9_query`、`d3d10umd_d3d9_offer`、`d3d10umd_d3d9_lost` | [D3D9 用户态驱动](../../../d3d9/README.md)；模块文档未列测试名 |

- 上表的注册都在 `src/panfrost/lib/kmod/meson.build`，都带 `panfrost` 与一个模块套件（`kmod`、`d3d10umd-*`、`pan-gallium`）。
- 上游自带的测试也一起运行：容器与格式描述（`util`、`format`）、NIR 与 SPIR-V 编译器（`compiler`、`nir`、`spirv`）、panfrost 的分块、genxml 命令流构造、属性、混合、清屏。注册在各目录的 `meson.build`。
- `panvk symbols check` 是一个 python 主机脚本，检查 Vulkan 驱动的导出符号。它也在 `panfrost` suite 里。
- 离线着色器编译 `offline_compile_compute`、`offline_compile_graphics`、`offline_compile_mesh`、`offline_compile_raytracing` 注册在 `src/panfrost/vulkan/tests/meson.build`，套件 `offline-compile`，内容见 [suites.md](suites.md)。

### `d3d10umd_shader` 在 `-Test` 里无法运行

- `d3d10umd_shader` 与 `d3d10umd_shader_sm5` 注册在 D3D10 前端自己的 `meson.build`，条件是要有 gallium panfrost。
- 主档的 gallium 驱动列表为空，没有 panfrost。
- 标准构建的 d3d10umd 档都关掉了测试：`mesa/build.ps1 -D3d10umd` 用 softpipe，`mesa/x4-panfrost.ps1 -D3d10umd` 用 panfrost+softpipe，两个档都是 `-Dbuild-tests=false`。
- 因此这两条测试要另配一个测试档才能运行。构建与运行方法见[着色器模型 4.0 与 4.1 的单元测试](../../../d3d-umd/shader-translation/sm4/testing.md#单元测试)。

## 加新测试

1. 在测试目录的 `meson.build` 里写 `test()`，`suite` 写原来的套件（`panfrost` 或 `d3d12`）加被测代码的模块套件，取名按 [suites.md](suites.md) 的套件表。不带 suite 时 `-Suites` 选不到它。
2. 用 `if with_tests and host_machine.cpu_family() == 'x86_64'` 包住。ARM64 交叉档的测试不能在本机执行，交叉构建目录里也不注册这些测试。
3. D3D10 前端的纯逻辑测试也注册在 kmod 目录。D3D10 前端自己的 `meson.build` 只在带 `-Dgallium-d3d10umd` 的档里处理，标准构建档（`build.ps1 -D3d10umd`、`x4-panfrost.ps1 -D3d10umd`）不注册测试。
4. 照现有测试的写法：传输实现 `pan_wddm_xport_d3dddi.c` 由测试直接 include；kmod 实现经 `libpankmod_lib` 链接；ETW 实现 `pan_wddm_umdetw.c` 由 `pan_wddm_umdetw_test.c` 直接 include。用一组假运行时回调表；栅栏与分页 fence 的 CPU 映射指向真内存；ETW 入口自己给假实现，就不链 advapi32。
5. 单测要输入开发板上的真实值。系统或硬件送进来的结构，除设想值外还要按原样输入一遍开发板实际收到的值；未上过板的，按 SDK 头文件把每个枚举的“未定”“未指定”取值都输入一遍。
6. 覆盖范围写进被测模块的测试文档，不写进本目录。

## 开发板上的旧清单

- 清单文件 `mesa/tests/mesa-unit-tests.json` 记 26 个测试 exe、27 条测试，多出的一条是 `process_test` 的两组环境变量。另有 3 条主机 python 脚本放在 `skipped`。`exe` 相对 `-Dir`，环境变量里的 exe 全路径用 `@EXE@` 占位，通过判据是退出码 0。
- 清单由 `mesa/tests/tools/gen-unit-tests.py <构建目录> <输出>` 从 `meson-info/intro-tests.json` 生成，只收本构建目录里的 `.exe`。
- 生成驱动包脚本 `mesa/tests/package-tests.ps1` 先重新生成清单，要求恰好 26 个不同的 exe，再核每个 exe 是 ARM64 且只依赖系统 DLL，最后出 `mesa\out\<时间戳>-tests\`，包里带 `tools/run-mesa-tests.ps1`。
- 板上运行：`pwsh -NoProfile -File <包>\run-mesa-tests.ps1 [-Dir <包>\unit] [-Filter <通配>] [-TimeoutScale <倍数>] [-Log <目录>]`。退出码 0 = 全部通过，1 = 有失败，2 = 用法或清单错；汇总在 `<Log>\summary.txt` 与 `summary.json`。
- 这条板上的流程不在生成驱动包的流程里。`mesa/README.md` 第 8 节把它列为不再使用的脚本（当前流程不用）；`tools/README.md` 把 `run-mesa-tests.ps1` 列为旧流程。
- 清单只有上游 26 个 exe。本项目加的测试不在里面：它们只在 x64 注册，ARM64 构建目录里没有。
