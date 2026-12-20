# 静态链接的测试

本文件写静态库拆分在电脑上的检查与验证记录。划分与链接方式见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `Fail: 0` 与退出码 0；`d3d12` 套件里的用例全部通过 |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| Vulkan 驱动不变 | `pwsh -File mesa\build.ps1 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>`，不带 `-D3d12` | 导出的名称、序号、序号基与条数与逐个源文件链接时相同；文件大小与逐个源文件链接时相同 |
| 按架构的模板 | 与第一行同一条 x64 命令 | 用例 `D12-PVK-LINK` 通过：三个架构各取一次表，五项描述符编码中除 `pack_sampler` 的四项函数指针非空（采样器由 `D12-TEX-SAMP` 核对），六个没有编表的架构号取表返回 NULL，七个 GPU 号各换算一次架构，适配器级回答用的 GPU 号换算出 v10 的表；设备一侧按内核报的 GPU 号选表的用例在 `d3d12_device_test.c`（见[设备创建与销毁的测试](../../loading/device/testing.md)） |
| 私有 CRT 的错误输出 | 编 `u_win32_crt_test` 后直接运行 `<构建目录>\src\util\u_win32_crt_test.exe`；配置日志里找 `u_win32_crt: MESA_WIN32_PRIVATE_UCRT=` 一行；`llvm-objdump -p` 看两个 DLL 的导入表 | 末行 `u_win32_crt: all checks passed`，退出码 0；x64 档宏为 1，读出的错误模式为 `_OUT_TO_STDERR`（1）、abort 行为 `0x2`（`_WRITE_ABORT_MSG` 已清、`_CALL_REPORTFAULT` 仍在）；ARM64 与 x86 档宏为 0；两个 DLL 的导入表与改动前相同（x64 没有 `api-ms-win-crt-*`） |
| 改动的编译单元 0 警告 | `pwsh -File <脚本> -Arch <x64 或 arm64> -BuildDir <构建目录> -Objects <改动的目标>` | 每个编译单元退出码 0、warning 行数 0 |

构建档本身是 `warning_level=1`、`werror=False`，构建日志里的 warning 不等价于"0 警告"。查改动过的编译单元时，用 `ninja -C <构建目录> -t commands` 取该目标的原命令，在末尾加 `/WX`（clang-cl 的 `-Werror`）另编一遍：命令的其余参数与构建档逐字相同，因此查的就是构建时这些文件会报的警告，只是把警告升级成错误。改动只在头文件里时，把包含该头文件的编译单元一并纳入。

## 导出怎样比

1. 用 `dumpbin /exports` 取两份导出表，一份来自逐个源文件链接的驱动，一份来自整库链接 `libpanvk` 的驱动。
2. 逐行比较两份输出，判的是导出的名称、序号、序号基与条数。
3. 记录文件大小，比较两个字节数。

RVA 一列不参与判定。整库链接与逐个源文件链接取用的是同一批成员，成员在 `.text` 段里的位置随档案内成员的次序变化。同一个函数在两种链接方式下的 RVA 因此不同，不能逐行比较。判定的是导出的名称、序号、序号基与条数；各段大小与文件大小相同则表示代码量相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | —（未上板） | 按架构的模板：x64 单测 `Ok: 125`、`Fail: 0`（新增 `D12-PVK-LINK` 一条，改动前为 `Ok: 124`）；ARM64 构建退出码 0，`rk3588gpu_umd12.dll` 仍为 81,920 字节、导出只有 `OpenAdapter12`；改动的编译单元加 `/WX` 重编，x64 六个、ARM64 五个，退出码 0、0 警告。 |
| 2026-11-06 | —（未上板） | x64 与 ARM64 构建通过。`vulkan_panfrost.dll` 的 3 项导出的名称、序号、序号基与条数与逐个源文件链接时相同，RVA 只有第 1 项 `vk_icdGetInstanceProcAddr` 不同（`0000D118` → `00011CD0`）；各段大小相同，文件大小同为 17,843,200 字节。`rk3588gpu_umd12.dll` 的导出只有 `OpenAdapter12`，文件大小同为 81,920 字节。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |

## 术语

| 术语 | 定义 |
|---|---|
| RVA | 相对虚拟地址，导出表里记录的函数地址相对映象基址的偏移。 |
| 整库链接 | 取用静态库的全部成员，不按引用挑选。 |
