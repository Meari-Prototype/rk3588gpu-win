# 呈现时长与 48 Hz 刷新的参考

本文件写开关、渲染类 Escape `0xC42` 的载荷与原因码、日志行原文、计数与常量。

## 注册表开关

本模块没有自己的开关。回答与固定帧长都受 `Parameters\Vrr` 控制：

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `Vrr` | 0 / 1 | 不设，即 0 | `DriverEntry` 读一次；改了要重载驱动 |

- 为 0 时本源每个目标都判不成立，翻页的 `Duration` 被忽略，查询回答 0/0、原因 `target not capable`。
- 开关的原文与日志见[可变刷新率的参考](../vrr/reference.md#注册表开关)。

## 0xC42 PRESENT_DURATION_QUERY

渲染类 Escape，属性为渲染级（带 `DEVICE`，需要 `hDevice`），入出同一块，载荷 24 字节，版本 1。码表里的三行属性、码值与大小在 `driver/rk3588gpu_wddm.h` 的 `RKGPU_ESC_TABLE`。

| 偏移 | 字段 | 宽度 | 谁填 | 谁读 | 驱动校验与取值 |
|---|---|---|---|---|---|
| 0 | `Version` | 4 | 用户态 | 驱动 | 只认 1，其余回 `STATUS_INVALID_PARAMETER`，原因 `version` |
| 4 | `VidPnSourceId` | 4 | 用户态 | 驱动 | 0～2，越界回 `STATUS_INVALID_PARAMETER`，原因 `source` |
| 8 | `DesiredPresentDuration` | 4 | 用户态 | 驱动 | 100 ns；0 = 缺省刷新率，`0xFFFFFFFF` 按 0 处理 |
| 12 | `ClosestSmallerDuration` | 4 | 驱动 | 用户态 | 不大于请求值的最大可达时长，没有为 0 |
| 16 | `ClosestLargerDuration` | 4 | 驱动 | 用户态 | 不小于请求值的最小可达时长，没有为 0 |
| 20 | `Reason` | 4 | 驱动 | 用户态 | 原因码，0 = 支持 |

- 载荷大小、字段偏移与版本由 `driver/rk3588gpu_uapi.h` 的编译期断言钉住；工具侧的镜像在 `tools/kmtprobe_abi.h`。
- 信封的 `args_size` 必须是 24。长度或 ABI 版本不对时按信封的规则拒绝，与其它渲染类码相同。
- 版本、源号与"没有显示上下文"三种拒绝各写一行 W，只写第一次；其余情形一律返回成功。
- 查询不改变引擎状态、不写硬件。

## 原因码

| 码 | 名字 | 条件 |
|---|---|---|
| 0 | `ok` | 支持；两个回答都是 0 时表示按名义帧长 |
| 1 | `duration max` | 请求值是 `DURATION_MAX`，按 0 处理 |
| 2 | `target not capable` | 本源有目标不支持可变刷新率 |
| 3 | `clone timings differ` | 复制时各目标的时序不同 |
| 4 | `no nominal timing` | 本源的某个目标还没有名义时序 |
| 5 | `no reachable duration` | 可达集合里没有与请求值相邻的项 |

- 码与英文名只在 `RkgVrrCalcPdurReasonName` 写一处；用户态的同值镜像在 `UmdPolicy.h` 的 `PresentDurationReasonName`。
- 源判定的次序：位图为空或含目标号以外的位 → `no nominal timing`；任一目标不 `Capable` → `target not capable`；任一目标没有时序 → `no nominal timing`；各目标的像素时钟、htotal、名义总行数与最长帧不全等 → `clone timings differ`。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.pdur: source <s> duration <D> -> unsupported: <reason>` | I | 这一笔的时长不能用；每源每原因第一次 |
| `disp.pdur: source <s> duration <D> -> fixed k <k> vtotal <v>` | I | 固定成可达帧长；每源结果变化时写 |
| `disp.pdur: source <s> duration <D> -> nominal` | I | 按名义帧长；每源结果变化时写 |
| `esc: present duration query source <s> desired <D> -> smaller <a> larger <b> (<reason>)` | I | 一次查询的回答；每源前 3 次逐条写，之后每 256 次一行 |
| `escape PRESENT_DURATION_QUERY refused: version <v> (only 1), source <s> desired <D>, device <p>` | W | 版本不是 1；只写第一次 |
| `escape PRESENT_DURATION_QUERY refused: source <s> (0..2), desired <D>, version <v>, device <p>` | W | 源号越界；只写第一次 |
| `escape PRESENT_DURATION_QUERY refused: no display context (Dev->Disp is NULL), source <s> desired <D>` | W | 没有显示上下文；只写第一次 |

- 用户态三个入口另有日志行，格式见[三个驱动的文档](#用户态驱动的日志行)。
- `disp.pdur` 的结果行由 DPC 写；翻页路径只置待写位与填字段。

## 计数

本模块没有进入 0xE01 的计数器。以下两项只在日志里读：

| 计数 | 含义 |
|---|---|
| 每源已写过的原因 | 一个位图，同一原因只写第一次 `disp.pdur` 行 |
| 每源上一次的结果 | 上一次的 `Kind`、`k` 与总行数，结果不变时不写行 |

- 查询的调用次数与三种拒绝次数是后端内部的静态计数，只用于限频，不导出。
- 固定帧长的写入次数记在帧长引擎的 `CntFixed` 里，见[可变刷新率的参考](../vrr/reference.md#计数器)。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `RKG_PDUR_MAX_K` | 4 | 可达帧长是名义帧长的 1～4 倍 |
| `RKG_PDUR_TARGETS` | 3 | 源判定按目标号索引 |
| `RKG_VRR_DURATION_MAX` | `0xFFFFFFFF` | 系统的"最长时长"常量，按 0 处理 |
| `RKG_PRESENT_DURATION_QUERY_VERSION` | 1 | 载荷的版本 |

## 用户态驱动的日志行

| 驱动 | 行 |
|---|---|
| D3D11（DXGI 1.3） | `CheckPresentDurationSupport #<n>: source=… desired=… -> smaller=… larger=… reason=… nt=0x… status=0x… hDevice=…` |
| D3D12 | `pfnCheckPresentDurationSupport #<n>: VidPnSourceId=… DesiredPresentDuration=… -> ClosestSmallerDuration=… ClosestLargerDuration=… reason=… nt=0x… status=0x… hDevice=…` |
| D3D9 | `CheckPresentDurationSupport data=… source=… desired=…` |

- 前 3 次逐条写，之后每 256 次一行。
- `reason` 取内核的原因名，或 `no wddm kmod device`、`escape send failed`、`escape refused`。
- 行原文与字段见 [D3D11 的参考](../../../d3d-umd/loading/d3d11-1/reference.md#日志行)、[D3D12 的参考](../../../d3d12/present/dxgi-ddi/design.md#日志)与 [D3D9 的参考](../../../d3d9/present/mpo/reference.md#日志行)。
