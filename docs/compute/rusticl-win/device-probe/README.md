---
id: CMP-RCL-PROBE
title: 设备探测
paths:
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.h
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader_wddm_test.c
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader.h
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader.c
  - mesa:src/gallium/frontends/rusticl/mesa/pipe/device.rs
  - mesa:src/gallium/drivers/panfrost/pan_device_id.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
---
# 设备探测

Windows 上没有 libdrm，`pipe_loader_probe` 原有的 DRM 后端一个设备也无法报告。本模块为 pipe-loader 加一个 WDDM 后端：枚举本驱动的适配器，每个适配器一个 `pipe_loader_device`。

## 职责

- 负责：为 pipe-loader 加 WDDM 后端；按 LUID 枚举本驱动的适配器，建 kmod 设备，交给 gallium panfrost 建屏；把设备按驱动名传给 rusticl。
- 负责：探测失败时按步骤写日志。
- 不负责：适配器的识别与 D3DKMT 细节，归 GPU 内核驱动的用户态后端 `pan_wddm_kmod.c`；本模块只调它的两个入口。
- 不负责：屏的内容（能力、资源、上下文），归 gallium panfrost 驱动；本模块只按次序建屏、把 kmod 设备交接过去。
- 不负责：导出表与 DLL 链接，归[目标库与导出](../target/README.md)（CMP-RCL-TGT）。
- 不负责：POSIX 设施的取舍，归[POSIX 收口](../posix/README.md)（CMP-RCL-POSIX）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c` | 探测、三个 `pipe_loader_ops` 回调、失败日志 |
| `src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.h` | 驱动名、步骤名、失败行的格式（`static inline`，单测只包含它） |
| `src/gallium/auxiliary/pipe-loader/pipe_loader_wddm_test.c` | 上面那个头的单测 |
| `src/gallium/auxiliary/pipe-loader/pipe_loader.h` | `pipe_loader_wddm_probe` 的声明，用 `HAVE_PIPE_LOADER_WDDM` 宏包住 |
| `src/gallium/auxiliary/pipe-loader/pipe_loader.c` | `backends[]` 里加一项，位置在 DRM 之后、软件设备之前 |
| `src/gallium/frontends/rusticl/mesa/pipe/device.rs` | 缺省驱动名单里加 `panfrost`，按驱动名过滤抽成函数 |
| `src/gallium/drivers/panfrost/pan_device_id.h` | LUID 是否有效与节点掩码的判定（`panfrost_luid_valid`、`panfrost_device_node_mask`） |
| `src/gallium/drivers/panfrost/pan_screen.c` | 屏的 `get_device_luid`、`get_device_node_mask` 两个回调 |

Linux 的行为不变：新后端的文件和 `-DHAVE_PIPE_LOADER_WDDM` 只在 Windows + panthor-win + gallium panfrost 三个条件同时成立时加进来，`backends[]` 里那一项也在同一个宏下。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->

## 参考

### 失败日志

无法创建屏时按三步写日志：kmod 设备、driconf、建屏。日志行只有一种格式：

```
pipe_loader_wddm: probe failed: luid=0x00000000004f78c2 step=screen_create rc=-1 (logged once per step; later ones are only counted)
```

`rc` 是该步自己的结果折算成 `int`：kmod 设备与建屏回调空指针记 `-1`，driconf 的选项信息为空记 `0`（见 `pipe_loader_wddm.h`）。

| 步骤名 | 什么时候写 | 细节在哪 |
|---|---|---|
| `kmod_dev` | `pan_wddm_kmod_dev_create` 返回空指针 | `pan_wddm_kmod.c` 自己的日志写 DEV_QUERY 失败之类的原因 |
| `driconf` | 选项信息没解析出来 | 无 |
| `screen_create` | `panfrost_wddm_screen_create` 返回空指针 | gallium panfrost 自己的日志 |

同一步骤只写第一次，之后只加计数；探测结束时如果某一步失败过两次以上，再写一行汇总：

```
pipe_loader_wddm: step=kmod_dev failed 3 times, details only for the first
```

枚举本身失败（`D3DKMTEnumAdapters3` 返回错误）时只写一行 `pipe_loader_wddm: D3DKMT adapter enumeration failed`，这时没有 LUID 可写。限次的理由：适配器逐个枚举、`clGetPlatformIDs` 会被反复调用，不去重会反复输出。

## 测试

### 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `CMP-RCL-PROBE`（C 单测，meson 测试名 `pipe_loader_wddm`，suite `gallium`） | 失败行的格式（板上 LUID `0x4f78c2` 与 `0x9cbf` 各一例、高位非零的 LUID、缓冲区不够时的截断）、三个步骤名与越界取值、驱动名过滤（`panfrost` 收，`panthor`/`swrast`/`Panfrost`/空串/空指针不收） | `meson test -C <OpenCL x64 构建目录> pipe_loader_wddm` |
| `CMP-RCL-PROBE`（Rust 单测，meson 测试名 `libmesa_rust_test`） | `libmesa_rust_test` 里的三个 `#[test]`：缺省名单按参数含 `panfrost`、`RUSTICL_ENABLE` 的解析结果含 `panfrost` 与 `panthor`、按驱动名过滤与位图右移（`llvmpipe:0,1,panfrost:2` 取到 2 号设备） | `meson test -C <OpenCL x64 构建目录> libmesa_rust_test` |
| 节点掩码（C 单测，meson 测试名 `pan_device_id`，suite `panfrost`） | `panfrost_device_node_mask` 与 `panfrost_luid_valid`：LUID 有效时掩码是 1 且恰有一位为 1，输入是开发板实测的 LUID `00000000:0000b7da`（一致性测试失败那一次）、`00000000:0000ac59`、`00000000:0000abc4`，以及只有高 32 位非 0 的值；LUID 为 0 时掩码是 0、判为无效 | `meson test -C mesa\build\<x64 单测构建目录> pan_device_id` |

前两条都在 x64 host 档运行：C 那条只包含 `pipe_loader_wddm.h`，不需要 panthor-win 与 panfrost winsys；Rust 那条加入 `libmesa_rust` 的测试目标，Windows 上按上游写法建（见 `src/gallium/auxiliary/pipe-loader/meson.build` 与 `src/gallium/frontends/rusticl/meson.build`）。ARM64 交叉档的测试 exe 无法运行，因此 C 那条按 `host_machine.cpu_family() == 'x86_64'` 收窄。

C 那条的输入里有开发板上的原值，不是设想值：本驱动适配器的 LUID 是开发板实测的 `0x4f78c2` 与 `0x9cbf`。建屏失败本身未在开发板上出现过，三种步骤的返回值按 `pipe_loader_wddm.c` 的折算规则输入全。

### 开发板测试

1. 编两档：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src <mesa 源码树> -BuildDir <OpenCL arm64 构建目录>
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64  -Src <mesa 源码树> -BuildDir <OpenCL x64 构建目录>
   ```

   结果：两条命令退出码 0，`RusticlOpenCL.dll` 出得来，本模块的文件 0 警告。

2. 看 ARM64 档编了那份后端：日志里有 `libpipe_loader_static.a.p/pipe_loader_wddm.c.obj`。x64 档不应该有这一行（panthor-win 关着）。

3. 运行上一节的两条单测。

4. ARM64 档确认选项值：`meson configure <OpenCL arm64 构建目录>` 里 `gallium-rusticl-enable-drivers` 是 `[auto, panfrost]`。

5. 开发板上的判据：设备名含 `Mali-G610`、类型 GPU、向量加 `fail=0`，再设 `RUSTICL_ENABLE=panfrost` 运行一次对比。导出表不补时 `clprobe -icd` 停在 `GetProcAddress`，装载判据归[目标库与导出](../target/README.md)（CMP-RCL-TGT）。

6. 节点掩码的开发板判据：OpenCL 一致性测试的 `computeinfo/test_computeinfo` 一组通过，其中 `device_uuid` 一项输出 `Device LUID validity is true` 与 `Node mask  : 00000001`。

### 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 见 [ICD 注册的测试](../../opencl-reg/icd/testing.md) | 普通变体（显示类适配器）：三个架构 `clprobe -loader` 都是 6/6，rusticl 平台下一台设备 `Mali-G610 MC4 (Panfrost)` |
| 2026-11-01 | 见 [ICD 注册的测试](../../opencl-reg/icd/testing.md) | 只计算变体（`ComputeAccelerator` 类适配器）：ARM64 与 x86 `clprobe -loader` 都是 6/6，各一个 rusticl 平台 |

## 本目录的文件

- [design.md](design.md)：探测流程、设备属性、LUID 与节点掩码的查询、建屏流程、设计选择与依赖原因。
