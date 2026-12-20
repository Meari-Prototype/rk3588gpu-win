---
id: TST-BRD-PERF
title: 图形性能基准
paths:
  - mesa/tests/gfxbench/bench_common.h
  - mesa/tests/gfxbench/d3d11bench.c
  - mesa/tests/gfxbench/d3d12bench.c
  - mesa/tests/gfxbench/vkbench.c
  - mesa/tests/gfxbench/glbench.c
  - mesa/tests/gfxbench/gen-bench-shaders.ps1
  - mesa/tests/gfxbench/bench_dxbc.h
  - mesa/tests/gfxbench/bench_dxil.h
  - mesa/tests/build-tests.ps1
  - tools/board/perf-bench.ps1
  - tools/board/perf-bench-groups.psd1
  - tools/lib/test-select.ps1
  - tools/lib/kernel-faults.ps1
  - tools/perf/compare-perf.ps1
  - tools/perf/pack-perf-kit.ps1
---
# 图形性能基准

固定一组 D3D11、D3D12、Vulkan、OpenGL 的离屏基准，每个驱动包记录读数并与上一包比较。

- 全部离屏：四个程序都不建可见窗口，屏幕上不绘制任何内容。因此没有可见画面，也没有闪烁画面的问题。D3D11、D3D12 与 Vulkan 不建窗口、不建交换链；OpenGL 只建一个从不显示的窗口取得 WGL 上下文，画在帧缓冲对象上。

## 职责

- 负责：四个基准程序（`d3d11bench.exe`、`d3d12bench.exe`、`vkbench.exe`、`glbench.exe`）的五个场景：填充、纹理、着色器算力、几何吞吐、绘制调用开销。四个程序逐项使用同一套工作量、计时与读回核对，读数可以横向比较。
- 负责：把四个程序、`vkperf.exe`、板上运行器、组表与选组库打成基准套件，附版本与各文件的 SHA-256。
- 负责：开发板上按组运行，测量期间打开稳定功耗状态把 GPU 固定在上限档，每组前后记录节点频率与温度，写 `perf.csv` 与 `run-info.txt`。
- 负责：把一次运行的工作目录与上一包的工作目录比对，逐组逐读数判定更快、相同、更慢、读数不稳、核对不符或不可比。
- 不负责：程序的编译，归 `mesa/tests/build-tests.ps1`。
- 不负责：驱动包的生成、装包与重启，归[回归测试脚本](../regression/README.md)与安装脚本。
- 不负责：`vkperf` 自身的测量项与文档，归 [`vkperf` 的文档](../../../compute/ai-inference/bench/README.md)。本模块把它的产物打进套件，只取三组读数。

## 场景与读数

渲染目标 1920×1080 `R8G8B8A8_UNORM`，坐标以渲染目标左上角为原点。K 是一次提交里的重复次数；`draws` 不校准，固定 20,000 次绘制。

| 场景 | 每次提交做什么 | 读数与单位 | 读回核对 |
|---|---|---|---|
| `fill` | 盖满渲染目标的三角形，像素着色器输出常量 (0.25, 0.5, 0.75, 0.5)；颜色混合 `SrcAlpha`/`InvSrcAlpha`，透明度混合 `One`/`InvSrcAlpha`；清成 (0,0,0,0) 后叠 K 层，K 不小于 16 | Gpix/s = K×1920×1080 ÷ GPU 秒 | (0,0) 与 (960,540) 为 (63,127,191,255)，容差 2 |
| `tex` | 盖满的三角形采样 1024×1024 纹理 4 次，双线性、重复寻址、只取第 0 级；纹素 (x,y) = (x&255, y&255, ((x>>2)^(y>>2))&255, 255)；像素 (px,py) 取 (px,py)、(px+1,py)、(px,py+1)、(px+1,py+1) 四个纹素的中心再取平均 | Gtexel/s = K×1920×1080×4 ÷ GPU 秒 | (0,0)→(1,1,0,255)；(255,0)→(128,1,64,255)；(1023,1023)→(128,128,128,255)；(960,540)→(193,29,119,255)；(1919,1079)→(128,56,224,255)，容差 1 |
| `alu` | 盖满的三角形，像素着色器 x = (0.5, 0.25, 0.75, 1.0)，循环 256 次 x = x*a + b（a = 1、b = 0 由各 API 的常量传入，编译器不能折叠） | GFLOPS = K×1920×1080×2048 ÷ GPU 秒 | (0,0)、(960,540)、(1919,1079) 为 (128,64,191,255)，容差 1 |
| `geom` | 不用顶点缓冲，顶点着色器按顶点序号算位置：第 t 个三角形在格子 (t%1024, t/1024)，格子宽 1920/1024、高 1080/1024 像素，三个顶点为格子原点加 (0,0)、(1.5,0)、(0,1.0) 像素；1,048,576 个三角形（3,145,728 个顶点）一次绘制 | Mtri/s = K×1,048,576 ÷ GPU 秒 | (0,0) 与 (1918,1079) 为 (0,255,0,255)，容差 0 |
| `draws` | 20,000 次绘制，第 i 次画格子 (i%240, (i/240)%135) 处的 8×8 像素方块，颜色 (i&255, (i>>8)&255, 85, 255)；每次绘制的颜色按各 API 的通常做法传入 | kdraws/s = 20,000 ÷ CPU 秒，另记 GPU 毫秒 | (0,0) 为 (0,0,85,255)；(632,664) 为 (31,78,85,255)，容差 0 |

- 前四个场景按 GPU 时间换算；GPU 时间戳不可用时按 CPU 时间换算，读数与含义随之变化，见[设计](design.md#GPU%20时间戳不可用时退回%20CPU)。
- 读回在正式测量之后做一次，只报第一个不符的点。
- 运行参数见[测试](testing.md#运行参数)。

## 一次流程

1. 在电脑上编译四个程序与 `vkperf`，打包成基准套件。
2. 把整个套件目录复制到开发板 `C:\rock5t\tests\perf\kit-<套件版本>\`。
3. 在套件的目录里按组运行；`perf.csv`、`run-info.txt`、每组输出与内核日志段留在工作目录。
4. 取回工作目录，在电脑上与上一包的工作目录比对。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/gfxbench/bench_common.h` | 场景常量、期望像素表、校准、中位数与离散度、读回核对、输出行、参数解析；`BENCH_VERSION` 也在这里 |
| `mesa/tests/gfxbench/d3d11bench.c` | D3D11 的设备、管线、时间戳查询与提交方式 |
| `mesa/tests/gfxbench/d3d12bench.c` | D3D12 的根签名、管线状态、资源屏障、查询与提交方式 |
| `mesa/tests/gfxbench/vkbench.c` | Vulkan 的设备选择、推送常量、时间戳查询、`--validate` |
| `mesa/tests/gfxbench/glbench.c` | WGL 上下文、FBO、`GL_TIME_ELAPSED`、读回的上下翻转 |
| `mesa/tests/gfxbench/hlsl/`、`glsl/`、`gen-bench-shaders.ps1` | 8 个着色器的两份源与生成脚本；生成 `*.spv` 与 `*_spv.h`、`bench_dxbc.h`、`bench_dxil.h` |
| `mesa/tests/build-tests.ps1` | 编译测试程序；`-Validate` 时对 `vkbench` 追加 `--validate -t 10000` |
| `tools/board/perf-bench.ps1` | 板上运行器：选组、稳定功耗状态、预热、取样、输出文件、内核日志段 |
| `tools/board/perf-bench-groups.psd1` | 组表：23 组的名称、命令、环境、次数、读数项与路径规则 |
| `tools/lib/test-select.ps1` | 选组公共库 |
| `tools/lib/kernel-faults.ps1` | 内核日志的页错误与超时恢复判法，与截屏、应用测试的板上脚本共用 |
| `tools/perf/compare-perf.ps1` | 两个工作目录的比对 |
| `tools/perf/pack-perf-kit.ps1` | 套件打包与 `KIT.txt` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[安装与恢复](../../../install/setup/README.md)（`INS-SET`）
被依赖：[合规测试](../../conformance/README.md)（`TST-CONF`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：计时与校准、GPU 时间戳退回 CPU、读回核对、各 API 的差异、选组、23 组组表、固定时钟与预热与取样、输出文件、比对规则、套件打包，以及设计选择。
- [testing.md](testing.md)：运行参数、输出行与退出码、打包与上板步骤、开发板判据、`gl.fill` 偶发 GPU 页错误的取证读数、电脑上的单测、验证记录。
- [board-checks.psd1](board-checks.psd1)：判据 1～6 的六个开发板切片（`plan`、`apis`、`compare`、`clock`、`spread`、`power-kill`），每片自带一次把基准套件传到开发板的 staging 步骤。
- [troubleshooting.md](troubleshooting.md)：基准运行中出过的问题：现象、原因、怎么查与处理。

## 术语

| 术语 | 指代 |
|---|---|
| 场景 | 五个工作量之一：`fill`、`tex`、`alu`、`geom`、`draws` |
| 读数 | 一个场景的一行 `BENCH` 行里的 `value`，单位见场景表 |
| 读数项 | `perf.csv` 的一行。基准场景的读数项是场景名；`vk.submit` 有两个读数项 |
| 组 | 组表里的一项：一条命令加一个或几个读数项 |
| 套件 | `pack-perf-kit.ps1` 产出的目录：五个程序、运行器、组表、选组库与 `KIT.txt` |
| 工作目录 | 一次运行的目录：`perf.csv`、`run-info.txt`、每组输出与内核日志段 |
| 稳定功耗状态 | 系统为性能分析规定的状态（`D3DKMTSetStablePowerState`、D3D12 的 `SetStablePowerState`）；本驱动在这一状态下把 GPU 固定在上限档，不按负载调档 |
| 预热 | 正式运行前循环运行 `vkbench -s alu`，把节点频率升到上限档 |
| 离散度 | spread = (最大值 - 最小值) ÷ 中位数 |
