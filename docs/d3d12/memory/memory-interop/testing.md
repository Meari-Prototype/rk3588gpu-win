# 内存对象互通的测试

本文件写内存对象在电脑上的检查与验证记录。所有权与导入流程见 [design.md](design.md)，参数与返回值见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 头文件单独包含与符号解析（C、C++） | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；`d3d12` 套件里的 `D12-PVK-API (C)` 与 `D12-PVK-API (C++)` 两行 `OK`；`Ok` 与 `Fail` 的条数不比基线少、`Fail: 0` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| Vulkan 驱动不变 | `pwsh -NoProfile -File mesa\build.ps1 -Arch arm64 -Src <mesa 工作树> -BuildDir <不带 -D3d12 的构建目录>` | 退出码 0；`vulkan_panfrost.dll` 的三条 `vk_icd*` 导出与文件大小与基线相同 |
| 改动的编译单元 0 警告 | 用 `ninja -t commands` 或构建目录的 `compile_commands.json` 取原命令，末尾加 `/WX` 另编一遍 | 每个编译单元退出码 0、`warning:` 行数 0 |

- 本模块没有纯函数单测：导入、打开、映射、释放与建缓冲都走 kmod 设备、地址分配器与运行时分配，电脑上没有可用的假设备。内存一节七个入口由两条内部接口用例核对签名与符号解析，让出与收回由各自的单测覆盖；借来的分配另由 `d3d12_panvk_device_test` 的用例核对，其余行为判据留到开发板上的 `d3d12probe -mem`。
- 构建档本身是 `warning_level=1`、`werror=False`，构建日志里没有 warning 不等于 0 警告，因此新建与改动的单元按最后一行另编一遍。

## 两条用例覆盖什么

`D12-PVK-API (C)` 与 `D12-PVK-API (C++)` 各是一个除标准头之外仅包含 `panvk_d3d12.h` 的源文件，只在 x64 主机运行：

- 编译：头文件自成一体。缺了它自己要用的头，用例编不过。
- 函数指针：十六个入口按调用方期望的签名装进 `api` 结构；其中内存一节七项是 `memory_import`、`memory_open`、`memory_free`、`memory_map`、`memory_unmap`、`buffer_create`、`buffer_destroy`。签名不一致时初始化报错，取地址同时使链接期必须解析这些符号。
- 结构布局：`struct panvk_d3d12_gpu_info` 为 24 字节，与改动前相同。
- 后端表九项：`d3d12_memory_panvk.c` 的九个函数把前端的不透明句柄经 `uintptr_t` 显式换成 PanVK 类型并折算返回码。32 位目标上非分派句柄是 `uint64_t`，隐式转换是 `-Wint-conversion` 错误；x86 档构建之前，用这个文件的 x64 编译命令把 `--target=x86_64-pc-windows-msvc` 换成 `--target=i686-pc-windows-msvc`、加 `/Zs` 做一次语法检查，判据为没有 `-Wint-conversion` 的错误与警告。PC 上没有本驱动的适配器，九项由 `d3d12_fake_backend.c` 的假实现记下调用次序与参数（含交回的哨兵），供建堆、映射与建缓冲的用例使用；本张只核对编译与全量单测，行为判据随堆对象的用例。
- 假运行时：0062 核心层回调的 `pfnAllocateCb`、`pfnDeallocateCb` 按运行时结构记录 `hResource`、`NumAllocations`、私有数据大小与交回、释放的分配句柄，两个回调各有一个失败预设；分配句柄取开发板实测的 `hAllocation=0x40000740`。

## 借用分配的用例

`d3d12_panvk_device_test` 在内部逻辑设备上运行 `d3d12_texture_panvk_cases`，其中一条用例核对打开借来的分配：

- 经真后端表调 `memory_open` 一次，入参是分配句柄 `0x7401`、64 KiB、64 KiB 对齐、可映射堆的属性位与 `no_mmap=true`。判据是返回 `S_OK`、交回内存对象与 GPU 地址。
- 打开期间按同一个分配句柄再以 `owned=false` 导入一次，命中同一个 BO、引用计数为 2，说明打开确实按借来的 BO 导入。
- 释放内存对象之后再导入，引用计数从 1 起，说明借来的 BO 已经放干净；这次导入放掉后计数归零。内核分配没有被拆：创建方的分配始终不归本进程。
- 用例打印 `D12-MEM-INTOP: opened (borrowed) allocation`，失败逐条计数，退出码非 0。

## 解码器登记的验证

追踪与转储模式下的登记（[design.md](design.md) 的"追踪与转储模式下的解码器登记"）在电脑上没有可运行的路径：解码上下文只在 PanVK 逻辑设备按 `PANVK_DEBUG` 建出，电脑上没有本驱动的适配器；能建内部逻辑设备的 `d3d12_panvk_device_test` 不设 `PANVK_DEBUG`，也不建解码上下文。电脑上只核对改动的编译单元 0 警告，行为判据在开发板上：

1. ARM64，经交互用户的计划任务运行，环境 `RK_D3D12=1`、`RK_D3D12_VERBOSE=1`、`PANVK_DEBUG=trace`、`PANDECODE_DUMP_FILE=<目录>\pandecode.dump`，命令 `d3d12probe -rplayers`。
2. 输出没有 `Access to unknown memory` 与 `Assertion failed`；进程退出码不是 `-1073740791`（`0xC0000409`，断言退出）。
3. 输出有 `rpl_flat` 与 `rpl_layered_256` 两项的结论行；追踪文件的个数与总字节数记录读数。

未修复时的开发板实测：运行时建的 64 KiB 堆在 GPU 地址 `0x1fff90000`（随后作为着色器可见描述符堆的内嵌堆），解码器写 `Access to unknown memory 1fff90000` 后断言，进程以 `-1073740791` 结束。

4. 同一环境运行 `d3d12probe -mem`：末行 `RESULT pass=<n> fail=0 exit=0`，进程退出码不是 `-1073741819`（`0xC0000005`，访问违例），系统应用程序日志没有该进程的访问违例事件。这一项只核对追踪时经映射读写上传堆的路径正常工作；"解码期间另一线程写已映射的上传堆"在探针里还没有对应的项，解码器不改页保护这一点由 `decode_common.c` 的 `pandecode_set_mem_prot` 在 `_WIN32` 下为空操作保证。

## 开发板上的检查

设备建成之后，内存入口在开发板上可用：`d3d12probe -mem` 的建堆、映射、放置、驻留与 GPU 地址子测试在设备建成后运行。建设备失败时运行时停在内部计算着色器与管线的桩上，内存入口不被调用，上板只核对建设备路径不受本模块影响：

1. `RK_D3D12=1 d3d12probe -device`：建设备失败时走到 `D12P-CREATE … hr=0x887a0005`，`d3d12probe -mem` 的每个子测试打 `SKIP`。
2. 设备建成之后，`-mem` 的 `mem_upload`、`mem_readback`、`mem_placed`、`mem_resident`、`mem_gva` 判据见[测试与回归](../../testing/README.md)。`mem_gva` 打出的地址应落在逻辑设备的地址堆里。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-08 | —（未上板） | 加入后端表内存六项、假后端六项与假运行时的核心层分配回调之后：x64 单测 141 条、`Ok: 140`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 17 条、kmod 14 条全过。改动的编译单元按原命令加 `/WX` 另编（x64 的 `d3d12_memory_panvk.c`、`d3d12_device_panvk.c`、`d3d12_device.c`、`d3d12_fake_backend.c`、`d3d12_fake_rt.c`，ARM64 的前三个）退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,574,912 字节、只导出 `OpenAdapter12`。 |
| 2026-11-08 | —（未上板） | x64 单测 141 条、`Ok: 140`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 17 条，两条内部接口用例通过。改动的三个编译单元按原命令加 `/WX` 另编：退出码 0、0 警告。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,567,232 字节、只导出 `OpenAdapter12`；不带 `-D3d12` 的 ARM64 档构建退出码 0，`vulkan_panfrost.dll` 17,473,024 字节、三条 `vk_icd*` 导出与基线相同。 |
| 2026-11-08 | —（未上板） | 加入建缓冲与拆缓冲两个入口后，x64 单测 141 条、`Ok: 140`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 17 条，两条内部接口用例各核对十五个符号解析与 GPU 参数结构的布局。`panvk_d3d12_memory.c` 与两条用例按原命令加 `/WX` 另编：x64 三个单元、ARM64 的 `panvk_d3d12_memory.c` 各退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,567,232 字节、只导出 `OpenAdapter12`；不带 `-D3d12` 的 ARM64 档构建退出码 0，`vulkan_panfrost.dll` 17,473,024 字节、三条 `vk_icd*` 导出与基线相同。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
