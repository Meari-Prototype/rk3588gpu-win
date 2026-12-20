# 设备创建的平台事实

上级：[设备创建与功能等级](README.md)。这些是 D3D 运行时与 dwm 一侧的规则，不由本项目实现。

## D3D 运行时

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 功能等级由上报的 DDI 版本定 | 驱动打开适配器后 | 只上报 D3D10.0 的 3 项时给 FL 10_0；上报 10.0 与 10.1 共 6 项时给 FL 10_1 | 要 10_1 就上报 10.1 的 DDI | 开发板实测：两种上报对应的 `fl` 值；电脑上 `-swdll` 的同一对照；`[推断]`：由两档对照得出 |
| 最高功能等级按 130 的位算 | 驱动报告了 11.0 接口 | 取 `GetCaps` 类型 130 的 32 位值：低 4 位的位数是 10_0～11_1 的档数（`0x3` 两位，最高 10_1），位 4～6 是 9_1～9_3，位 7～8 是 12_0 与 12_1；低位与位 7～8 不连续时按 0 处理并记 `0x887A0020`，位 4～6 不连续只记这个码 | 要 11_0 就把第 2 位（`0x4`）加上，并真有 11_0 能力集 | 电脑上 `d3d11.dll` 的反汇编（`D3D11CoreCreateDevice` 读类型 130）；开发板实测：上报 `0x3` 时 dwm 的设备建在 10_1 |
| ddisplay 建设备要什么 | dwm 经 DDisplay 路径 | 只请求一个级别 11_0（桌面家族；家族 5 与 11 的 Xbox 才退 10_0），`Flags` = 0x28，适配器按 LUID 用 `EnumAdapterByLuid` 取；没有一档能建就返回 `0x887A0004` | 130 要有 11_0 位，11_0 能力集要能用 | 电脑上 `ddisplay.dll` 的反汇编 `[SDK: um/d3d11.h:15001-15012、um/winnt.h:24663-24682]` `[推断]`：11_0 被拒的具体比较未定到指令 |
| 建设备用上报过的最高项 | 驱动只报 10.x 接口（D3D11.1 接口关闭），最高项是 10.1 | 一律以 `0x000a000a`（D3D10.1_7）调 `CreateDevice`。应用请求 FL 10_0 也一样 | 同一适配器上不能只给 10.0 的接口 | 开发板实测：应用请求 10_0 时 `CreateDevice: Interface=0x000a000a`；缺省报 11.x 与 WDDM 1.3～2.6 接口时，运行时按上报的最高项建设备。这一条没有开发板上 `CreateDevice` 的 `Interface` 取值作依据；开发板实测的 `CreateDevice: DXGI base table 1.5` 只在接口不低于 WDDM 2.1 时出现（`UmdPolicy.h` 的 `DxgiTableFor`），与之一致 `[推断]` |
| 每次打开适配器都查询 3D 管线支持 | `GetCaps` 类型 130，`DataSize` 为 4 | 只上报 10.x 接口时，返回 0 也能建出 FL 10_0；报告了 11.0 接口时，这个值就是最高功能等级（见上一行） | 报的值要与实现的等级一致 | 开发板实测：`GetCaps: 3DPIPELINESUPPORT Caps=0x3` 之后设备建在 10_1 `[推断]`：返回 0 仍建出 FL 10_0 |
| 建 10.1 设备后逐族核格式问答 | 设备已建、未建任何对象 | 逐族核对、失败码与"只容忍少报"见 [D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验) | 族内取交集，宁可全族少报一档 | 开发板实测：族内某档不等时 `D3D11CreateDevice` 返回 `0x887a0020` |
| 核对不过就整体失败 | 上一行任一条不成立 | `D3D11CreateDevice` 返回 `0x887a0020`（`DXGI_ERROR_DRIVER_INTERNAL_ERROR`） | 设备已建出来也要能察觉：运行时不再建任何对象 | 开发板实测：拒绝的那次没有任何 `Create*State` 或 `CreateResource` |
| 被拒的设备不建对象 | 核对不过 | 设备建出来后直接 `DestroyDevice`，日志里没有任何 `Create*State` 或 `CreateResource`。正常的设备会先建默认混合态 | 用"建过几个对象"区分被拒与正常 | 开发板实测：`created_objects` 为 0 |
| DXGI 基表的版本跟着接口走 | `CreateDevice` 的 `Interface` 与 `Version` | 10.x 接口在 `Version` 低时只给 1.0 表，到门槛（`IS_DXGI1_1_BASE_FUNCTIONS` 为真）才给 1.1 表（多第 8 项 `pfnResolveSharedResource`） | 1.1 表才填第 8 项，1.0 表填了就越界 | `[SDK: um/d3d10umddi.h:7978-7993]`；`Device.cpp` 的 `CreateDevice` |
| 硬件驱动返回 `S_OK` | 建设备 | 返回 `S_OK` 才走共享资源呈现路径与 dwm 通信 | 有共享路径的硬件驱动不要返回 `DXGI_STATUS_NO_REDIRECTION` | `Device.cpp` 的 `CreateDevice`（注释引 learn "Supporting the DXGI DDI"） |
| 建屏失败算适配器不可用 | 建设备 | `E_FAIL` 与 `E_OUTOFMEMORY` 都是 `CreateDevice` 的合法返回值 | 内存不足报 `E_OUTOFMEMORY`，其他失败报 `E_FAIL` | `Device.cpp` 的 `CreateDevice` |

- 上报的 DDI 版本不自动抬高功能等级：缺省 26 报 12 项（接口档关闭时报 7 项），驱动报告了 11.0 与 11.1 接口，运行时仍按 130 算最高等级。当 130 只报到 10_1（`0x3`）时，同一进程里 dwm 的 11.1 接口设备建在 10_1（开发板实测：11.1 设备日志的 `fl` 是 10_1）。缺省报 `0xf`，dwm 的设备建在 11_1（开发板实测：`CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)`）。
- 建设备失败返回 `0x887A0004`（`DXGI_ERROR_UNSUPPORTED`）：`D3D11CoreCreateDevice` 每一档都无法创建设备时保留这个码并原样返回；内层无法获得设备对象时也返回这个码。电脑上 `d3d11.dll` 的反汇编 `D3D11CoreCreateDevice`。

## dwm 与应用

| 规则 | 条件 | 行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| dwm 用 11.x 接口建设备（只报 10.x 接口时用 10.1） | 驱动缺省报 `0xf` | 只报 10.x 接口时 `CreateDevice: Interface=0x000a000a Version=0x0000177a`，`Version` 过了 1.1 表的门槛；缺省时等级行是 11_1、来源 `default` | 10.1、11.x 与 1.1 表都要接住 | 开发板实测：只报 10.x 接口时 dwm 日志的 `Interface` 行；缺省时 dwm 的等级行 `CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)` |
| dwm 被拒后自己重开适配器 | 10.1 设备被判失败 | 30 秒内重开 7 次，之后进程 failfast（`0x889800b0`） | 进程内退路要能在第二次打开适配器时生效 | 开发板实测：7 台被拒设备与崩溃码 `[推断]`：由日志里的设备数与崩溃码得出 |
| 应用得到的图形接口等级跟着功能等级 | 应用在 FL 10_0 的设备上 | Edge 的 ANGLE 只给 OpenGL ES 2.0，ES 3.0 要 FL 10_1 | 应用要 ES 3.0 就得把 10.1 建起来 | `[推断]`：由 ANGLE 的等级表得出 |
| 适配器缓存里的功能等级是上一次建设备的结果 | 系统运行 DXGI 适配器缓存程序 | 缓存里记 `MaxD3D11FeatureLevel=0xa000(10_0)` 时，说明它那次建的是 10.0 设备 | 缓存值滞后于驱动的上报，不能当现状 | 开发板实测：适配器缓存程序运行后的注册表值 |

## Mali-G610

无。设备创建只向 panfrost 要屏与上下文，不读写 GPU 寄存器。建屏日志里的 `gpu_id=0xa8670005` 由 kmod 层查得，见 [kmod Windows 后端 › 设备与显存](../../../umd-common/kmod-win/device-memory/README.md)。
