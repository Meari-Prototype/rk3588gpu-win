# 拒绝名单的平台事实

上级：[拒绝名单](README.md)。这些是 D3D 运行时与 dwm 一侧的规则，不由本项目实现。

## D3D 运行时

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 适配器照样枚举得到 | 驱动在 `OpenAdapter` 返回失败 | `EnumAdapters1` 仍列出本项目的适配器 | — | 开发板实测：被拒进程的枚举结果里仍有本适配器 |
| 建设备失败 | 同上 | `D3D11CreateDevice` 在这个适配器上对每个功能等级都返回 `0x887a0004`（`DXGI_ERROR_UNSUPPORTED`） | 拒绝就返回失败码，不要返回成功 | 开发板实测：三个功能等级都是这个值 `[SDK: shared/winerror.h:59378]` |
| 不换用别的 UMD | 同上 | 运行时按这次失败处理，不会改用另一个用户态驱动 | — | `[推断]`：开发板上只见到本驱动的一份日志，没有别的 UMD 被装载 |
| 退到 WARP 由调用方决定 | 设备创建失败 | 调用方自己挑 WARP 适配器才会用 `d3d10warp.dll` | — | `[推断]`：dwm 被拒后仍在本适配器上重试 |
| 先装载 DLL，再调 `OpenAdapter` | 任何进程 | 驱动被拒时 DLL 已在进程里，日志已建好 | — | `[推断]`：日志头的行早于拒绝行 |

## dwm 与应用

| 规则 | 条件 | 行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| dwm 无法获得进程环境变量 | 任何情况 | dwm 由 winlogon 启动，没有调用方给它设环境变量 | 拦或不拦 dwm 只能靠名单文件或总开关 | `X3Smoke.cpp` 的 `x3_kill_switch` |
| dwm 一定要在本项目的适配器上创建设备 | GPU 是唯一的显示适配器（新显示路径） | 被拒后每 30～60 秒崩溃一次，桌面没有合成器 | 名单写 `*` 就停用整个驱动，这是有意的（恢复用） | `tools/resident-recover.ps1`；开发板实测：dwm 被拒后反复重启 |
| 一切桌面进程都会打开本项目的适配器 | 缺省放行 | 设置、记事本、Edge、Chrome 等都在本 GPU 上创建 D3D 设备 | 出问题的进程写进拒绝名单，`tools\build.ps1` 收进缺省名单 | 开发板实测：进程日志逐个显示 `ACCEPT process … (default)`；`tools/build.ps1` 的 `$denyText` |
| `dxgiadaptercache.exe` 是系统的缓存程序 | 计划任务 `\Microsoft\Windows\DirectX\DXGIAdapterCache` | 以 SYSTEM 运行，开机后 1 分钟与适配器变动时运行；在每个适配器上建一次 D3D11 / D3D12 设备读特性级别与 UMD 版本，写进 `HKLM\SOFTWARE\Microsoft\DirectX\{GUID}`，随即退出 | 缺省放行后它仍然写缓存；拦它会让应用按缓存选不到本 GPU | 开发板实测：计划任务与注册表项都在 |
| Vulkan 程序经 WSI 建 D3D 设备 | WSI 的硬件呈现 | `vulkan_panfrost.dll` 的 WSI 在 Vulkan 程序的进程里按适配器 LUID 建 D3D11 设备，不带任何标记 | 缺省放行，WSI 的设备仍然创建；判定只看进程名，与其它进程相同 | `wsi_common_win32.cpp` 的 `wsi_win32_init_present` |

## Mali-G610

无。名单判定全在用户态，不读写 GPU 寄存器，也不经内核驱动。
