# 三维平铺资源的测试

本文件写三维平铺资源在电脑上的单测与开发板上的检查。原因与段长表见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0、0 警告；`d3d12` 套件全部通过；下表列出的程序各自末行 `PASS (0 checks failed)` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告 |
| 探针 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` | `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` |

## 单测的用例

| 程序 | 覆盖的内容 |
|---|---|
| `d3d12_caps_test` | 1006 的 `TiledResourcesTier`，硬件事实取开发板实测的 Mali-G610：开关未设、`"1"`、`"2"`、`"3"` 回 1，`"0"` 回 0；`_0003`、`_0052` 与开发板实测的 124 字节 `_0089` 三版各一次；`_0052` 及以后 `SRVOnlyTiledResourceTier3` 为假，`_0003` 不写这一字段；表外的值回 0 并写一行原因；判定为 1 时不写三维原因；摘要只在层级非 0 时写这一项 |
| `d3d12_caps_test`（回答不超过 2） | 判定层级经单测钩子替换：0、1、2 原样回答，3 回答 2；判定达到 2 时写一行三维原因，行里写出判定的层级，连查两次只写一次；开关 `"1"` 截断判定 3 时回答 1，三维原因仍写一次；`SRVOnlyTiledResourceTier3` 一律为假 |
| `d3d12_reserved_test` | 64×64×32 的 `R8G8B8A8_UNORM` 三维保留资源回 `E_INVALIDARG`，原因写出 `ResourceType=4`、`Width=64` 与三维标准块形状一句；后端没有建稀疏对象；`RK_D3D12_TILED_TIER` 为 `"3"` 时没有适配器的单测设备判为 1，同一三维描述仍拒绝；同一格式的 512×512 二维保留资源在开关 `"3"` 与层级 2 下都正常建成，不写三维原因 |
| `d3d12_tile_rules_test` | 三维纹理的块形状：`d3d12_tile_shape` 回 0，原因写出 `ResourceType` 与 `3D tiled textures require Tier 3 and are not supported` |
| `d3d12_texture_rules_test` | 普通纹理描述不受影响：保留资源的三维拒绝不在这一支，三维纹理的普通描述仍然校验 |

## 真实输入

- 开关取值取未设、`"0"`、`"1"`、`"2"`、`"3"` 与空串。
- 探针的保留资源取 64×64×32、`R8G8B8A8_UNORM`、单 mip、单采样、`D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE`。
- 能力查询的 `DataSize` 取 `_0003`、`_0052` 与开发板实测的 124 字节 `_0089` 三版；采样器反馈层级另取 32、100。

## 开发板上的检查

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

探针的 `-adv` 组在开发板上运行一次，不设任何环境变量（D3D12 缺省打开，功能级缺省 11_0）。切片 `all` 运行 ARM64 的一份，`all-arch` 运行 x64 与 x86 的各一份，判据相同。期望的层级不写死，由驱动日志推出：1006 的回答行 `TiledResourcesTier=<回答> (judged <判定>, RK_D3D12_TILED_TIER=unset)` 是 K 级、一次运行写一行（见[能力回答的参考](../../loading/caps/reference.md)）。判据：

1. 每个本驱动的硬件适配器一行 `adv_caps`：`TiledResourcesTier` 等于 1006 回答行的判定值；`SRVOnlyTiledResourceTier3=0`。
2. 1006 回答行的回答等于判定（开关没有设，不截断），判定不低于 1：`d3d12_caps_test` 以开发板实测的 Mali-G610 硬件事实判定为 1。
3. `adv_til3d_reserved`：打印 `tier`、建立 `hr`、`created` 与 `removed`。运行时在层级小于 3 时通常先拒，`created=0`；驱动日志里若没有这次建资源的记录，说明拒绝发生在运行时一侧。本项只记录，恒计 PASS。
4. 末行 `RESULT pass=<n> fail=0 exit=0 skip=<k>`，没有 `FAIL` 的 `TEST` 行；内核日志无错误行。

`RK_D3D12_TILED_TIER=3`（开关只向下截断）的一路不上板，由主机单测覆盖：`d3d12_caps_test` 的开关 `"3"` 回答 1，`d3d12_reserved_test` 的开关 `"3"` 时三维保留资源仍拒绝（见上面的单测表）。手工核对时设 `RK_D3D12_TILED_TIER=3` 再运行一次：`adv_caps` 仍报 1，驱动日志的 1006 回答行写 `(judged 1, RK_D3D12_TILED_TIER=3)`，没有三维原因行。

子测试与输出行的格式见[探针：图形](../../testing/probe-graphics/README.md)的"`-adv` 的步骤"。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 电脑上 `d3d12_caps_test`（判定 0/1/2 原样、判定 3 回答 2 且三维原因一次、三版结构）、`d3d12_reserved_test`（64×64×32 三维保留资源拒绝、二维保留资源不受影响）、`d3d12_tile_rules_test`（三维块形状拒绝）与 `d3d12_texture_rules_test` 通过；开发板尚未上板 |
