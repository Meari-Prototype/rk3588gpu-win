# 构建与装载的外部规则

本文件写 D3D12 运行时怎样找到用户态驱动、各架构的进程读哪个注册值，以及与 D3D12 有关的另一个注册值 `DXAttributes`。本项目的做法见 [design.md](design.md)。

## D3D12 运行时怎样找到用户态驱动

- 用户态驱动的文件名按接口取：枚举 `KMTUMDVERSION` 依次是 `KMTUMDVERSION_DX9`（0）、`KMTUMDVERSION_DX10`、`KMTUMDVERSION_DX11`、`KMTUMDVERSION_DX12`（3）[SDK: shared/d3dkmthk.h:1830-1839]。
- 文件名经 `D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_UMDRIVERNAME`（1）查询，入参 `D3DKMT_UMDFILENAMEINFO` 的 `Version` 取上面的枚举 [SDK: shared/d3dkmthk.h:1841-1845][SDK: shared/d3dkmthk.h:2364]。
- dxgkrnl 按原样返回注册值里的字符串。开发板实测：装载 D3D 用户态驱动的适配器上，D3D10、D3D11 两项返回 `UserModeDriverName` 里的全路径。

### 本项目适配器的现状

| 查询的项 | 开发板实测的返回 |
|---|---|
| `KMTUMDVERSION_DX10` | `C:\Windows\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\rk3588gpu_umd.dll` |
| `KMTUMDVERSION_DX11` | 同上 |
| `KMTUMDVERSION_DX12` | `0xC000000D`（`STATUS_INVALID_PARAMETER`） |
| Microsoft Basic Render Driver 的 `KMTUMDVERSION_DX12` | `d3d10warp.dll` |

- 本项目 INF 的 `UserModeDriverName` 与 `UserModeDriverNameWow` 各写 4 项，第 4 项是 D3D12 用户态驱动（垫片与 x86 实体）。
- 同一块开发板上（写入第 4 项之前），`D3D12CreateDevice` 在本项目的适配器上返回 `0x887a0004`，进程里没有装载本项目的 D3D 用户态驱动。开发板实测。
- 推断：运行时查询 D3D12 一项失败，于是不装载任何用户态驱动，直接报告不支持 [推断]。增加第 4 项后运行时装载它：未在开发板上确认。

### 其他驱动的写法

| 驱动 | `UserModeDriverName` | 依据 |
|---|---|---|
| Intel UHD Graphics 770，驱动 32.0.101.7088 | 4 项：`igdumdim64.dll`、`igd10iumd64.dll`、`igd10iumd64.dll`、`igd12umd64.dll` | 开发电脑实测 |
| NVIDIA GeForce RTX 4070 SUPER，驱动 32.0.16.1088 | 4 项都是 `nvldumdx.dll` | 开发电脑实测 |
| 微软示例 compute-only 驱动 | 4 项都是 `cosumd12.dll`（只有 D3D12 用户态驱动） | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosdriver/cos.inf:54] |

- Intel 驱动把 D3D12 用户态驱动单独写在第 4 项，前 3 项是 D3D9 与 D3D10/11 的用户态驱动。
- 两个厂商的 `UserModeDriverNameWow` 同样写 4 项（32 位版本）。开发电脑实测。
- D3D12 运行时在该 DLL 里取导出 `OpenAdapter12`，入口类型是 `PFND3D12DDI_OPENADAPTER` [SDK: um/d3d12umddi.h:2694][参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:525]。

## 各架构的进程读哪个注册值

| 进程 | 读的值 | 本项目第 4 项装载的文件 |
|---|---|---|
| 原生 ARM64 | `UserModeDriverName` | `rk3588gpu_umd12.dll` 的原生视图，转到 `rk3588gpu_umd12_arm64.dll` |
| x64 模拟 | `UserModeDriverName`（64 位进程不读 `Wow` 值） | 同一个垫片的 ARM64EC 视图，转到 `rk3588gpu_umd12_x64.dll` |
| 32 位 x86 | `UserModeDriverNameWow` | 第 4 项是 `%13%\rk3588gpu_umd12_x86.dll`，32 位进程直接装载、不经垫片 |

- 各架构读哪个值、ARM64X 映像在两种进程里的装载方式，见[转发 DLL 与多架构的外部规则](../../../d3d-umd/loading/forwarder/platform.md)。
- 当 x64 模拟进程装载纯 ARM64 映像时，装载报 193（`ERROR_BAD_EXE_FORMAT`）。因此注册的必须是 ARM64X 映像。见[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)的排障表。

## 装载本驱动的系统进程

- 系统缓存程序 `dxgiadaptercache.exe` 在每个适配器上建一次 D3D12 设备，见[拒绝名单的平台规则](../../../d3d-umd/loading/allowlist/platform.md)。注册第 4 项之后，它会装载 `rk3588gpu_umd12.dll` 并调用 `OpenAdapter12` [推断]。
- 该进程由系统启动，不能设置环境变量。D3D12 开关的设计见[开关与放行](../policy/README.md)。

## `DXAttributes`

- 微软示例 compute-only 驱动在软件键写 `DXAttributes`，值是 D3D12 核心计算属性的 GUID `{248E2800-A793-4724-ABAA-23A6DE1BE090}` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosdriver/cos.inf:56][SDK: um/dxcore_interface.h:234]。
- DXCore 按属性列出适配器；OpenCLOn12 按 D3D12 核心计算属性选适配器 [网页: https://github.com/microsoft/OpenCLOn12]。
- DXCore 是否读这个注册值、普通显示适配器是否需要它：未确认。开发电脑上 Intel 与 NVIDIA 的软件键没有这个值。
- 本项目的 INF 不写 `DXAttributes`。
