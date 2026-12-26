# 贡献指南

[English](CONTRIBUTING.en.md)

本文件说明参与 `rk3588gpu-win` 开发时的沟通方式、合并政策、测试画面安全规则、改动验证方法与文档约定。

## 开发与贡献政策

- 本项目的本地开发主线进度可能领先于公开仓库的发布版本，公开仓库按版本同步导出。
- 遇到缺陷、兼容性问题或有新功能需求时，请优先在 [GitHub Issues](https://github.com/Meari-Prototype/rk3588gpu-win/issues) 提交 issue；一般使用问题与技术讨论可使用 [GitHub Discussions](https://github.com/Meari-Prototype/rk3588gpu-win/discussions)。
- 安全漏洞请勿公开提交 issue，请按 [SECURITY.md](SECURITY.md) 通过私密漏洞报告渠道提交。
- 提交的 PR 可能不会原样合入而被拒绝，改为由维护者整理、改写并整合成与开发主线兼容的版本。
- 对于维护者没有的硬件设备（例如其它 RK3588 开发板、特定显示器或内置面板等），相关 PR 将保持打开，待维护者取得对应设备并完成端到端验证后，再考虑合入主线。
- 本项目不要求提交信息附带 `Signed-off-by`（DCO）。

## 显示测试安全规则（P0）

> 警告：编写或修改任何会在屏幕上输出可见画面的测试程序与脚本之前，必须先阅读 [docs/testing/display-safety.md](docs/testing/display-safety.md)。测试画面禁止任何形式的频闪或闪烁：闪烁画面可能诱发光敏性癫痫。这是 P0 安全规则，严重程度高于硬件损坏与凭据泄露。

核心约束：

- 任意 1 秒内大面积（边长超过 64 像素）的明显亮暗或颜色变化不超过 3 次。
- 禁止饱和红色与其它颜色交替。
- 需要按帧区分画面时，仅使用边长不超过 64 像素的小标记平滑移动或低对比度变化。
- 禁止整屏或大块区域的高对比条纹、棋盘格滚动。
- 可见窗口从出现起须为深色背景，不得先闪出系统白色背景帧。
- 不得把闪烁画面保留为可选命令行参数或环境变量开关。

## 验证改动

本仓库提供四类面向驱动本身的验证手段，贡献者可按改动范围自行组合运行。

### 主机单元测试与运行脚本

主机测试在 Windows x64 构建机上运行，无需加载驱动，也无需连接开发板。详细说明与前提见 [docs/testing/host/README.md](docs/testing/host/README.md) 与 [docs/install/package/build/README.md](docs/install/package/build/README.md)。

- 整套内核驱动逻辑与显示单元测试：

  ```
  pwsh -NoProfile -File test\run.ps1
  ```

- 按当前改动自动选测：

  ```
  pwsh -NoProfile -File test\run-changed.ps1
  ```

- 单独运行指定测试组或单文件内核编译检查：

  ```
  pwsh -NoProfile -File test\run-core.ps1
  pwsh -NoProfile -File test\run-disp.ps1
  pwsh -NoProfile -File test\run-kshim.ps1
  pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\<文件>.c
  ```

- 核对 ioctl / WDDM 共享头布局与内核日志格式串：

  ```
  pwsh -NoProfile -File tools\check-abi.ps1
  python -I tools\fmtcheck.py driver\*.c
  ```

- 修改 Mesa 派生代码（`rk3588gpu-mesa`）后，运行 x64 主机单元测试：

  ```
  pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test
  ```

- 主机 CI 总入口（按改动执行编译检查、主机单测与相关项）：

  ```
  python -I tools\ci\host-ci.py
  ```

### 探针程序

探针程序在开发机编译、在开发板上运行，用于验证内核接口与各图形、视频、计算 API：

- **内核接口探针**：`kmtprobe` 与 `kmtsmoke`，由 `tools\build-kmtprobe.ps1`、`tools\build-kmtsmoke.ps1` 构建，用法与判据见 [docs/testing/board/kmt-tools/README.md](docs/testing/board/kmt-tools/README.md)。
- **图形、视频与计算探针**：位于 `mesa/tests/`（包括 `d3d11probe`、`d3d12probe`、`d3d9probe`、`vkmini`、`vkgfx`、`vkcompute`、`vkswap`、`glprobe`、`clprobe`、`vdecprobe`、`vencprobe` 等），由 `mesa\tests\build-tests.ps1` 按架构构建，用法与可见画面说明见 [docs/testing/board/graphics-probes/README.md](docs/testing/board/graphics-probes/README.md) 与 [mesa/README.md](mesa/README.md)。

### 一致性测试运行脚本

外部一致性测试与合规检查的构建、运行与基线比对脚本如下：

- **Vulkan / OpenGL / WebGL / WebGPU CTS 与 Driver Verifier**：见 [docs/testing/conformance/README.md](docs/testing/conformance/README.md)。
- **OpenCL CTS**（`tools/cts/`）：见 [docs/compute/opencl-testing/cts/README.md](docs/compute/opencl-testing/cts/README.md)。
- **D3D12 外部测试集（vkd3d-proton）**（`tools/vkd3d/`）：见 [docs/d3d12/testing/suites/README.md](docs/d3d12/testing/suites/README.md)。
- **视频一致性码流**（`tools/vconf/`）：见 [docs/video/testing/conformance/README.md](docs/video/testing/conformance/README.md)。

### 上板运行器与开发板回归

在拥有开发板且配置好 OpenSSH 与 PowerShell 7 的环境下，可运行以下工具验证驱动包：

- **模块常设判据运行器**（`tools/ci/board-run.ps1`）：在开发机通过 SSH 连接开发板运行各模块 `board-checks.psd1` 中定义的切片。开发板的 SSH 主机名或别名用环境变量 `RK3588GPU_BOARD_HOST` 指定（或在命令行传 `-BoardHost`）；脚本不内置主机名，两者都没有时报错退出。常用命令：

  ```
  pwsh -NoProfile -File tools\ci\board-run.ps1 -List
  pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>[:<切片名>]
  ```

  完整前提与结果判读见 [docs/testing/board/README.md](docs/testing/board/README.md)。
- **开发板整套回归脚本**：驱动包根目录包含 `run-stage2-t4b.ps1`，完整步骤见 [docs/testing/board/regression/README.md](docs/testing/board/regression/README.md)。
- **诊断与日志采集**：在开发板上用 `tools\gpudiag.ps1` 读取驱动状态与计数，在开发机用 `tools\fetch-logs.ps1` 取回日志，用法见 [docs/testing/helpers/diag-tools/README.md](docs/testing/helpers/diag-tools/README.md)。

## 文档与代码注释约定

- `docs/` 下的模块文档统一使用中文，记录各模块的现状、设计、接口、测试与排障；总入口见 [docs/README.md](docs/README.md)。
- 面向读者的文档与代码注释只描述现状、约束与原因，不写入任务号、问题单号、内部编号、日期、提交号、驱动包版本号或开发经过（模块 `testing.md` 验证记录表与 `design.md` 设计选择表的日期列除外）。
- 代码与脚本注释使用中文，说明用途、前置条件（如 IRQL、锁）与设计原因，不逐行复述代码；程序输出到终端或日志的字符串保持英文。
- INF 与 `.rc` 文件保持 ASCII 编码与英文注释。
- 文档保存为 UTF-8（无 BOM）编码；`.sh` 脚本保持 LF 换行。
- 修改模块行为、接口、注册表开关或测试判据时，请同步更新对应模块在 `docs/` 下的文档。

## 许可证与第三方组件

- 本项目原创的代码与文档按 MIT 许可证发布，见 [LICENSE](LICENSE)。
- 新增代码文件请在文件头添加 `SPDX-License-Identifier` 标识。
- 如引入或参考任何第三方代码、数据表或头文件，须保留原权利人与许可声明，确认许可与本项目兼容，并同步更新 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)、它的英文版 [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md) 与 `LICENSES/`。
- 提交记录不要求 `Signed-off-by`。
