---
id: KMD-UAPI
title: 用户态接口
paths: []
---
# 用户态接口

本模块定义 GPU 内核驱动对用户态与工具暴露的私有约定：两份私有数据结构和两段 Escape 码。这里写四条路的分工与界线；字段与校验见各小模块的文档。

## 四条路

用户态驱动和工具取数据只有这四条路，各有自己的入口。

| 路 | 谁发起 | 入口 | 送进去 | 取回来 | 归谁 |
|---|---|---|---|---|---|
| 适配器私有信息 | 用户态驱动、工具 | `QueryAdapterInfo` 类型 0 | 20 字节请求头；本类型下 dxgkrnl 不转交它 | 同一份头加 152、168、176 或 4～112 字节载荷 | [适配器私有信息](adapter-private-info/README.md) |
| 上下文与提交私有数据 | 用户态驱动 | `CreateContextVirtual` 与 `SubmitCommandVirtual` 的私有数据 | `RKG_CTX_PRIV` 104 字节、`RKG_SUB_PRIV` 336 字节 | 只有状态码，没有数据回包 | [上下文与提交私有数据](submit-private-data/README.md) |
| 渲染类 Escape | 用户态驱动、工具 | `D3DKMTEscape`，0xC00 段 10 个码 | 参数结构，指针字段换成请求内偏移 | GPU 参数、VM 与组状态、tiler 堆、版本、设备信息；呈现用 GPU 拷贝模板的登记（`0xC41`）与呈现时长查询（`0xC42`）；引擎启停（`0xCC0`，管理级 + Level 2） | [渲染类 Escape](render-escapes/README.md) |
| 诊断类 Escape | 工具、虚拟显示器驱动 | `D3DKMTEscape`，0x800 段 16 个存活码（另有 8 个电源与固件码恒返回不支持）与 0xE00～0xE12 | 32 字节信封加参数 | 状态、日志、寄存器、计数快照、页表走查、显示状态、链路、HDCP | [诊断类 Escape](../diagnostics/diag-escapes/README.md) |

四条路的码与结构写在共享头 `driver/rk3588gpu_wddm.h`：显示段与视频段分在 `rk3588gpu_wddm_disp.h`、`rk3588gpu_wddm_video.h` 两个子头，只经伞头包含，各方仍只包含伞头；由内核、用户态驱动与工具同源编译。

CPU 事件不在这四条路里：它只负责叫醒，不带数据回来。用户态建一个带 `SignalByKmd` 的同步对象，驱动在组的致命故障、页错误或引擎复位时置位它，用户态被叫醒后自己按现有的组状态查询取结果（[内核态 CPU 事件](cpu-event/README.md)）。

## 界线

| 界线 | 为什么这样分 | 代码 |
|---|---|---|
| 私有信息只用于识别适配器 | WDDM 2.6 下类型 0 是纯输出，见[能力查询的其它约束](../../external/dxgkrnl/adapter-startup.md#能力查询的其它约束)，用户态填的头传不进来；用户态驱动只核应答头的魔数 | `RkgQaiUmdPrivate`（`driver/qai.c`）；`pan_wddm_kmod.c` |
| 取版本、GPU 参数、引擎状态改经渲染类 Escape | 要按子类型提问或取大数据，只有 Escape 能带输入；`0xC40`、`0xC80`、`0xC00` 与类型 0 用同一批载荷函数，字节一致 | `RkgIo_VERSION`、`RkgIo_DEVICE_INFO`、`RkgIo_PANTHOR_DEV_QUERY`（`driver/engine.c`）；`RkgQaiUmdPrivate`（`driver/qai.c`） |
| 建组与提交不在 Escape 里 | 私有数据随提交包一起给，没有回包；渲染段 10 个码不含建组与提交 | `RKGPU_ESC_TABLE`（`driver/rk3588gpu_wddm.h`）；`RkgCreateUserContext`（`driver/ddi_ctx.c`）、`RkgSubmitUser`（`driver/ddi_submit.c`） |
| 渲染段与诊断段按权限分开 | 渲染段多数带 `hDevice` 即可，引擎启停 `0xCC0` 还要管理员与 Level 2；诊断段多数是管理级，写寄存器、写物理地址、ACPI、PING 还要 Level 2。`0xE00` 与 `0xE03` 不带管理级与渲染级位（公开级），`0xE01` 是渲染级，`0xE04`、`0xE05` 与 `0xE06` 是管理级 + Level 2 | `RKGPU_ESCF_*`、`RKGPU_ESC_TABLE`（`driver/rk3588gpu_wddm.h`）；`RkgDxgkEscape`（`driver/escape.c`） |
| 两段共用一层信封与一张码表 | 四个号段走同一个 DDI 入口和同一套校验，码只决定分发到哪个 `switch` | `RkgDxgkEscape`、`RkgEscFind`、`RkgEscSegIndex`（`driver/escape.c`） |
| 分配的私有数据不在这里 | `RKG_ALLOC_PRIV2` 随 `CreateAllocation` 走，归显存管理 | `RKG_ALLOC_PRIV2`（`driver/rk3588gpu_wddm.h`）；[分配](../memory/allocations/README.md) |

## 谁用哪条路

| 使用者 | 用哪条 | 依据 |
|---|---|---|
| D3D 用户态驱动、Vulkan 驱动（mesa 的 kmod Windows 后端） | 类型 0 只做识别；建组、提交用私有数据；其余查询全经渲染类 Escape | `pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c` |
| `tools/gpudiag.ps1`、`tools/kmtprobe.c`、`tools/kmtsmoke.c` | 诊断段与 `0xE01`；`gpudiag engine info` 用 `0xC80`，`engine fault` 与 `engine reset` 用 `0xCC0` | `tools/gpudiag.ps1`、`tools/kmtprobe.c` |
| 虚拟显示器驱动 | `0xE03`，只读显示状态 | `RKGPU_ESC_TABLE`（`driver/rk3588gpu_wddm.h`） |

用户态一侧怎样填这些字段见 [kmod Windows 后端](../../umd-common/kmod-win/README.md)；dxgkrnl 的转交规则见[适配器启动](../../external/dxgkrnl/adapter-startup.md)与[提交与完成](../../external/dxgkrnl/scheduling.md)。

## 共用的规则

- 一份共享头（伞头加两个子头）：改已有结构的布局要把 `RKGPU_WDDM_ABI_VERSION` 加 1。当前是 5，入口另受理版本 4，更老的版本被 Escape 的信封校验拒绝（`RkgpuEscAbiVerdict`）。
- 每个结构带自己的版本常量，必须相等：类型 0 的 1、`RKG_CTX_PRIV` 的 1、`RKG_SUB_PRIV` 的 1。
- 结构大小用编译期断言钉住，用户态与内核读同一份头。字段全是定宽整数，32 位与 64 位进程下的布局相同。
- 失败分两层：DDI 回 `NTSTATUS` 表示通道或信封坏了；信封 `status` 表示码执行失败。
- 拒绝时把原因、对象和实际字段写进日志，例如提交私有数据被拒时输出头字段与两个长度（`RkgSubmitUser`），Escape 的放行拒绝按码只写第一次（`RkgEscVmAllowed`）。
- 第 1 段与第 0 段指上一代 KMDF 驱动的两套 IOCTL 通道：第 0 段是诊断口，第 1 段沿用 panthor 的接口编号。当前驱动不再分发设备控制请求，这些号码只用来对齐 Escape 码与结构定义；`0xC00` 段的码与第 1 段同号，`0xC41` 是新增码。

## 术语

| 术语 | 指代 |
|---|---|
| 适配器私有信息 | `QueryAdapterInfo` 类型 0 的应答，20 字节头加载荷 |
| 提交私有数据 | 建上下文与提交命令时经 `pPrivateDriverData` 交给内核的结构 |
| 信封 | Escape 缓冲开头的 32 字节 `rkgpu_esc_hdr` |

权限级别（公开级、渲染级、管理级、Level 2）的定义见[诊断类 Escape 的权限](../diagnostics/diag-escapes/design.md#权限)。

## 下级模块

<!-- docs-tree:begin -->
- [适配器私有信息](adapter-private-info/README.md)（`KMD-UAPI-APRIV`）：经 QueryAdapterInfo 向用户态驱动报告接口版本和 GPU 参数。
- [上下文与提交私有数据](submit-private-data/README.md)（`KMD-UAPI-SPRIV`）：定义创建上下文和提交命令时的私有数据格式。
- [渲染类 Escape](render-escapes/README.md)（`KMD-UAPI-RESC`）：提供 GPU 参数、VM 与任务组状态、tiler 堆、版本等查询和操作。
- [内核态 CPU 事件](cpu-event/README.md)（`KMD-UAPI-CPUEV`）：WDDM 3.0 的 CreateCpuEvent 与 DestroyCpuEvent：系统为带 SignalByKmd 的同步对象要一份内核对象，驱动挂链，销毁时交回。
<!-- docs-tree:end -->
