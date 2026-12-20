---
id: INS-HU-UMD
title: 用户态驱动按目录载入
paths:
  - umdfwd/d3dshim.c
  - umdfwd/shimcore.h
  - umdfwd/build-umdfwd.ps1
  - tools/build.ps1
---
# 用户态驱动按目录载入

驱动包原地升级会换一个驱动库目录，而 dwm 这类长寿命进程不会退出，它装着的 D3D 用户态驱动一直留到进程结束。本模块写那件事怎么解决：注册名 `rk3588gpu_umd.dll` 从纯转发 DLL 改成带代码的 ARM64X 垫片，按自己所在目录的全路径装载实体。运维要查的是三件事：改了哪一层、升级后新实体什么时候生效、没生效时看哪一行。

## 问题

- 注册值 `UserModeDriverName` 指向 `%13%\rk3588gpu_umd.dll`，`%13%` 每次装包都换成一个新的 `rk3588gpu_umd.inf_arm64_<哈希>` 目录（`driver/rk3588gpu.inf`）。
- 纯转发 DLL 的转发串只写"模块.名字"，目标由加载器按模块名找；进程里已有同名模块就复用，不管它在哪个目录，见[转发 DLL 与多架构 › 平台规则](../../../d3d-umd/loading/forwarder/platform.md)。
- 结果：纯转发的那一版升级后 dwm 里仍是旧目录的实体，`install-resident.ps1` 打警告 `WARNING: still running the previous ARM64 UMD (pinned; the new forwarder resolves rk3588gpu_umd_arm64 by module name): dwm pid <号>: …\rk3588gpu_umd.inf_arm64_<哈希>\rk3588gpu_umd_arm64.DLL`。换成按目录载入的垫片后，本包目录的实体已在时不再打这条警告。
- 用户态驱动不能像内核驱动那样被系统换掉：它跟着宿主进程走，改不了已经装在进程里的那份。

## 做法

| 层 | 改前 | 改后 |
|---|---|---|
| 注册名 `rk3588gpu_umd.dll` | ARM64X 纯转发 DLL，导出是转发串 | 同一个文件名，带代码的 ARM64X 垫片；导出表逐条不变（49 个，实体带 D3D9 时 50 个） |
| 找实体的方式 | 加载器按模块名 `rk3588gpu_umd_arm64` / `rk3588gpu_umd_x64` 搜索 | 垫片第一次被调用时取自身全路径、换成同目录实体名，`LoadLibraryExW(全路径, LOAD_WITH_ALTERED_SEARCH_PATH)` 装载 |
| 生效时机 | 进程里已有同名模块就一直是它 | 全路径与已装载的旧件不同时加载器另装一份，设备重建时用上新目录的实体 |
| 32 位 x86 | `UserModeDriverNameWow` 直接指 `rk3588gpu_umd_x86.dll` | 不变（`driver/rk3588gpu.inf`） |
| 导出表 | 与实体同名 | 与实体同名，顺序也相同 |

- 装载标志 8 与运行时装注册名时用的同一个，路径是全路径，不依赖进程的搜索路径。
- 实体每进程至多装一次（`InitOnceExecuteOnce`），装失败不重试，各导出返回本接口的失败值（`umdfwd/shimcore.h`、`umdfwd/d3dshim.c`）。
- 旧目录的实体不卸载：它留在进程里直到进程退出，内存随进程走。卸载要等没有调用在执行，本模块没有做。

## 升级后新实体什么时候生效

- 新实体在进程下一次打开适配器、建设备时装上：运行时按注册值找到新目录的垫片，垫片装同目录的实体。已经建好的设备留在旧实体里，直到它被销毁。
- 升级要停设备，设备随之移除。进程先销毁旧设备，再建新设备；旧设备的销毁卡在等栅栏时，这条线程就一直用不上新实体。
- 设备移除后，旧设备的销毁不等上下文栅栏，在设备移除后返回（约 0.1 秒是 `[推断]`）。要是等栅栏而栅栏又不前进，合成线程会停在 `DestroyDevice`，之后不再建设备，第一个口全黑；dwm 别的线程仍然建设备，模块列表里几个目录的实体都在。下一条的开发板读数里合成线程没有停住（判据见 [设备丢失的测试](../../../d3d-umd/gallium/device-lost/testing.md) 的"原地升级与重启设备时进程不停止响应"）；根因与转储读法见 [设备丢失的排障](../../../d3d-umd/gallium/device-lost/troubleshooting.md)。
- 开发板实测：加上长时 D3D11 窗口后原地升级、以及只重启设备，探针都输出 `longwin removal 1: Present(1,0) hr=0x887a0005`、`longwin rebuild 1 ok`、`removals=1 rebuilds=1 rebuild_failures=0`、`last_frame=ok`；dwm 始终是同一个进程，`gpudiag disp` 的 `present calls` 增长 68～74。
- "模块列表里有新目录的实体"不说明 dwm 的合成已经换过来；要看 `gpudiag disp` 的 `present calls` 在升级后是否增长。

## 升级后看到什么

| 现象 | 含义 |
|---|---|
| `MOD` 里有新目录的实体，`gpudiag disp` 的 `present calls` 却一直是 0 | dwm 的合成线程停在旧实体里，没有建新设备；转储里看 `DWM Compositor Thread` 停在哪 |
| 设备重建后 `umd-mods.ps1` 的 `MOD` 里出现新驱动库目录的 `rk3588gpu_umd_arm64.dll` | 新实体已进进程，设备用的是新包（`umdfwd/umd-mods.ps1`） |
| `MOD` 里同时有新旧两条不同目录的同名实体 | 正常：旧件留在进程里，新件是新装的那份 |
| `install-resident.ps1` 的 `umd` 行写 `the new directory is loaded, the old copy stays pinned until the process restarts`，输出里没有 `still running the previous ARM64 UMD` | 本包目录的实体已载入 dwm，旧目录那份钉在进程里到 dwm 重开 |
| `install-resident.ps1` 仍打 `still running the previous ARM64 UMD` | 进程里只有旧目录的实体：本包目录的实体没有载入，设备重建之后才会换 |
| `hot-update-check.ps1` 记一行 `HOTUPD dwm.pinned=<旧目录>`，`dwm.umd` 仍通过 | 旧目录的实体被钉在 dwm 里；判据只要求本包目录的实体在，旧件只记录 |
| 调试输出 `RKSHIM rk3588gpu_umd view <视图>: LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH) failed for <实体全路径>, GetLastError 126` | 同目录没有实体（只拷了注册名、没拷实体），D3D 退回 WARP |

- 采集诊断行用包里的 `shimcheck-<arch>.exe <注册名> -d3d`：它带 DBWIN 读取线程，把捕到的行以 `SHIMCHECK-DBG ` 前缀输出（`umdfwd/shimcheck.c`）。
- `install-vulkan.ps1` 往 `C:\rock5t\gpu\vulkan\` 只拷六个固定文件、不带实体，那条单独安装路径上的注册名在垫片下会报 `126`。

## 测试

- 电脑上：两个视图的导出表与实体逐条相同、无转发项；纯 x64 垫片在标志 0 下装到同目录实体；实体挪走后返回失败值并写诊断行。
- 开发板上：原地升级或只重启设备时，长时 D3D11 窗口输出 `longwin removal` 与 `longwin rebuild … ok`；dwm 的 `present calls` 增长。判据与步骤见 [转发 DLL 的测试](../../../d3d-umd/loading/forwarder/testing.md) 的板上第 5、6 项。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 垫片与实体的对应、导出表、诊断行格式、构建与核对 | [转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md) |
| 安装脚本要不要重启设备、`hot-update-check.ps1`、回归判据 | [热更新流程与检查](../procedure/README.md) |
| 固件改放驱动库目录 | [固件随驱动库目录](../firmware-store/README.md) |
| 驱动包怎样生成、装进驱动库、签名 | [驱动包](../../package/README.md) |
| 内核驱动侧的热更新 DDI | [驱动热更新](../README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `umdfwd/d3dshim.c` | 49（或 50）个导出的定义与转调；为什么从纯转发改成垫片写在文件头；导出表、初始化与转调 |
| `umdfwd/shimcore.h` | 按视图选实体名、失败诊断、全路径装载、`InitOnceExecuteOnce` 包装 |
| `umdfwd/build-umdfwd.ps1` | D3D 走垫片（`$ShimSource = 'd3dshim.c'`）、生成 `.def`、编译与链接、产物核对、电脑演练 |
| `tools/build.ps1` | 生成驱动包时按包内文件再核一次注册名（`Test-UmdShim`） |

## 依赖

- 依赖：[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)（垫片本身）；Windows 加载器按全路径装载、同名模块另装一份的规则。
- 被依赖：[热更新流程与检查](../procedure/README.md) 的板上检查按"dwm 里的用户态驱动来自新的驱动库目录"判定升级是否生效。
