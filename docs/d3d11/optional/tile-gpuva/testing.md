# 测试

本文件说明 `kmtsmoke -UpdateVa` 的六项判据、运行方法与日志格式。工具离屏运行，不建窗口，不输出可见画面。

## 工具

工具位于 `tools/kmtsmoke.c`。`-UpdateVa` 是独立模式：与 `-Fault` 的互斥规则相同，不能与 `-Hang`、`-Submits`、`-Contexts` 同时使用；其余模式开关与改动链形的开关也不组合。用法错误时退出码为 2。`-DryRun` 仅输出计划，随后以退出码 0 结束。

编译两个架构：

```
pwsh -NoProfile -File tools\build-kmtsmoke.ps1
```

## 输出格式

每项输出一行：

```
TEST updva_<名字> PASS|FAIL nt=0x<值> <对象、字段与取值>
```

六项结束后输出：

```
RESULT PASS|FAIL mode=updateva fails=<次数>                六项执行后
RESULT INFO mode=updateva fails=0 note=<说明>               -DryRun 或外来适配器
```

`nt` 是失败的页表更新、CS 提交或 GPU 信号调用返回的状态码。等待超时时 `nt=0x00000000`，同一行的 `reason=` 写出等待的目标值与实际栅栏值。

## 六项

| 项 | 做什么 | PASS 的判据 | 回答的问题 |
|---|---|---|---|
| `updva_map` | 预留 1 MiB。把分配的第 2 个 64 KiB 映到预留的第 3 个 64 KiB。CS 在预留地址加一，`D3DKMTLock2` 读回分配。 | 第 0 个 64 KiB 的哨兵值仍为 `0x1000`；第 2 个 64 KiB 的首字为 `0x2001`；状态字为 0。 | 页表更新回调是否可用；页表是否写在目标位置。 |
| `updva_rows` | 把 64 KiB 的范围分成 8 段，每段 8 KiB，分别映到行距 1 MiB 的地址。CS 对每段首字加一。 | 八个值依次为 `0x8001` 到 `0x8008`；八个状态字全为 0。 | 一个平铺块能否拆成不连续的地址段。 |
| `updva_repeat` | 映射范围 512 KiB，`AllocationSizeInBytes` 为 64 KiB。CS 对第 5 个 64 KiB 加一。 | 分配首字由 `0x77` 变为 `0x78`；状态字为 0。 | 同一个 64 KiB 分配能否重复映射到更大的范围。 |
| `updva_unmap` | 先把预留的一块映到分配的偏移 64 KiB 并写一次。再用 `NoAccess` 解除映射，随后映到偏移 0 并写一次。 | 偏移 0 与偏移 64 KiB 的值都为 1；解除映射的调用返回 0。 | 解除映射与重新映射是否都被接受。 |
| `updva_copy` | 预留 A 的一段映射用 `COPY` 拷到预留 B。CS 经 B 的地址加一。 | 源分配的目标块由 `0x1234` 变为 `0x1235`；目的缓冲自己的同偏移块仍为 0。 | `CopyTileMappings` 能否使用系统的拷贝；拷贝后的目的地址是否与源地址指向同一物理页。 |
| `updva_fence` | 先映到分配 A。提交一个 8 圈外圈、每圈 4096 次内圈的长 CS（起始、外圈、结束计数），并在上下文上向栅栏信号 N。以 N 调用页表更新，把同一地址改映到分配 B。等到 N+1 后提交一次加一的读 CS。 | 分配 A 的起始与结束计数为 1、外圈计数为 8；分配 B 的起始计数为 1，结束与外圈计数为 0。 | 页表更新是否在上下文信号到 N 之后执行；读 CS 是否仅看到更新后的映射。 |

## 单测

`pan_wddm_kmod_update_va` 注册在 `src/panfrost/lib/kmod/meson.build`，suite `panfrost`，只在 x64 主机运行，运行时链接真实现（`libpankmod_lib`），传输层换一张假表。假表按两条路的形状记录调用：回调路传入的是 32 位组 id（1～64），运行时 HANDLE 由 xport 查表得到；KMT 路的是 32 位上下文句柄。两条路都核对传入传输层的是 32 位值。单测不覆盖组 id 到运行时 HANDLE 的查表（`rt_ctx_lookup`），这一转换要真实的运行时上下文；回调路的实际调用由平铺资源探针判（见"已知限制"）。

覆盖：

- 两路各自成功与失败；回调为空时直接走退路。
- 回错时从失败的那一块起走立即映射；部分成功时只重放剩下的操作。
- 128 项边界：127、128 各一次调用，129 分 128 + 1 两次，第二块在 N+1 之后提交，最后等 N+2。
- 按段组：目的地址出段、`COPY` 源地址出段、表外操作类型（大于 3 与负值）都拒绝，不调内核。
- 重复块映射：`AllocationSizeInBytes` 为 64 KiB、`SizeInBytes` 为 512 KiB，回调路原样传字段，退路按 8 块分别映射。
- 栅栏次序：调用序是更新 N、等 N+1、更新 N+1、等 N+2；`DoNotWait` 时两次排队、不等待。
- 非法参数：未对齐、长度为 0、分配超出、分配句柄为空、负的操作类型、上下文或栅栏为 0、操作数组为空、完成栅栏回绕。
- 真实输入：GPU 号 `0xa8670005`、纹理特性 `0xc1ffff9e`（开发板实测）；`updva_map`、`updva_rows`、`updva_repeat`、`updva_copy` 的操作形状按 `kmtsmoke -UpdateVa` 的实际形态。

`d3d10umd_tile_mapping` 第 11 节覆盖前端接法用到的纯逻辑：

- 资源块到地址段：512×512 的 32 位纹理每块 8 段 8 KiB、段长之和 64 KiB、池块内偏移按段长累加；同一 mip 的列偏移；1024×1024、11 级 mip 的标准块与打包块（第 84 块是 mip 3 的标准块，第 85 块是打包段的第一块）；跨数组切片的偏移差；300×200 整份打包的 5 块；4 个采样的 16 段 4 KiB；越界块号。
- `NO_OVERWRITE` 与不带时的提交计划：不带时先提交待执行批次，带上时不提交，两者都等完成点。
- 占位覆盖：一次重复映射，`size` 是整个预留段、`alloc_size` 是 64 KiB。
- 销毁等待次序：提交、上下文栅栏、VM 时间线、分页队列。
- 第 14 节：`CopyTileMappings` 的源/目的区域、重叠、跨 mip 与数组、打包段、换池与容量；第 16 节：屏障计划是先提交、再内存屏障。

运行：

```
meson test -C mesa\build\a-x64 pan_wddm_kmod_update_va
```

## 电脑上的自测

```
out\kmtsmoke\kmtsmoke-x64.exe -DryRun -UpdateVa
```

结果：输出计划行与 `RESULT INFO mode=updateva fails=0`，退出码 0。电脑上没有本驱动时，计划行仍输出，预留、映射与提交都不执行。

## 开发板的运行

```
kmtsmoke-arm64.exe -UpdateVa
```

预期的末行是 `RESULT PASS mode=updateva fails=0`，六行 `TEST updva_*` 全部为 `PASS`。失败时按行内字段判读：

| 行内字段 | 含义与处理 |
|---|---|
| `stage=setup` 且 `nt` 非 0 | 开场失败，六项都未执行。`reason=` 写出失败的阶段（`open_adapter`、`create_device`、`create_allocation` 等），同一行写出该阶段的对象、字段与取值。 |
| `stage=reserve` 且 `nt` 非 0 | 预留 GPU 地址被拒。`via=` 写出实际使用的入口（`hadapter`）。 |
| `stage=update` 且 `nt` 非 0 | 页表更新被拒。同一行写出预留地址、分配偏移与操作类型。 |
| `stage=cs` 且 `reason=wait_render_fence` | CS 未在等待上限内完成。常见原因是映射未生效导致 GPU 页错误，或设备已丢失。 |
| `updva_fence` 的 `old{start=0,end=0,outer=0}` 与 `new{start=2,end=1,outer=8}` | 页表更新早于长 CS 完成。检查 `n_plus_1` 与 `fence` 两列。 |
| `updva_repeat` 的 `stage=update` 且 `nt` 非 0 | 驱动不接受重复映射。后续实现改为每 64 KiB 一次循环映射；每次调用不超过 128 项。 |
| `updva_fence` 的 `stage=wait_n_plus_1` | 分页上下文未把栅栏推进到 N+1。查看 GPU 内核日志的 `upd#` 行与 `E` 行。 |

## 开发板切片

两个切片都离屏运行，屏幕上不画任何内容，不写开关、不重启。

- `cb-path`：回调路。在每个探针架构上运行 `fl11probe -tile -fl 11_1`（环境变量 `RK_UMD_ALLOW=fl11probe.exe`）：平铺资源的 `UpdateTileMappings`、`CopyTileMappings` 经运行时落到驱动，驱动经运行时设备回调 `pfnUpdateGpuVirtualAddressCb` 改页表。回调成功时不写行；回调为空、回错或被拒时探针的标准错误有一行 `pan_wddm_kmod: …page table…` 或 `pan_wddm_xport_d3dddi: page table update refused …`，随后退回立即映射。判据：没有 `FAIL` 项；先映射再读写的六项 `tile_map_tex2d`、`tile_map_buf`、`tile_copy_tiles`、`tile_copy_mappings`、`tile_alias`、`tile_resize` 都是 `PASS`；没有上述页表更新的失败、拒绝与退路行；内核日志干净。平铺档为 0 时整组 `SKIP`，六项缺席，判不通过。其余各项的结果只记录。
- `hwsch-mixed`：混合路。开关 `HwSch` 缺省为 1，是否启用由系统定，切片从开发板的当前状态运行 `kmtsmoke-arm64.exe -UpdateVa`。前提是 `step=chain_path` 行报 `HwSchEnabled=1`；读不到时整片判 INVALID，不判 FAIL。判据：`step=chain_path path=hwqueue caps_ok=1 HwSchSupported=1 HwSchEnabled=1`，说明走到了"已知限制"里的混合路径；六行 `TEST updva_*` 全部 `PASS`，末行 `RESULT PASS mode=updateva fails=0`；内核日志干净。前提满足却走 `path=software` 判不通过。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D11-OPT-TGVA[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/kmtsmoke.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c`、`mesa:src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp`、`mesa:src/gallium/frontends/d3d10umd/d3d11/TileMapping.h` | — |
| `cb-path` | 切片 | `D11-OPT-TGVA:cb-path` | — |
| `hwsch-mixed` | 切片 | `D11-OPT-TGVA:hwsch-mixed` | — |

## 验证记录

| 日期 | 环境 | 命令 | 结果 |
|---|---|---|---|
| 11-07 | 电脑 x64 | `out\kmtsmoke\kmtsmoke-x64.exe -DryRun -UpdateVa` | 计划行 3 行、`RESULT` 1 行，`RESULT INFO mode=updateva fails=0`，退出码 0 |
| 11-08 | 开发板 ARM64，包 30.0.1108.1025 | `kmtsmoke-arm64.exe -UpdateVa` | 六行 `TEST updva_*` 全部 `PASS`，末行 `RESULT PASS mode=updateva fails=0`；KMT 路可用 |

## 已知限制

- 本工具直接调用系统的 GPU 地址回调与 `D3DKMTUpdateGpuVirtualAddress`，不经过 D3D 运行时的平铺资源接口。`UpdateTileMappings`、`CopyTileMappings` 的前端路径由 `d3d10umd_tile_mapping` 的纯逻辑单测与 `fl11probe -tile` 判；本工具只判页表更新的次序与退路。`CopyTiles`、`UpdateTiles` 不改页表，经 CPU 按 64 KiB 块拷贝，由 `fl11probe -tile` 的 `tile_map_buf`、`tile_copy_tiles` 判。
- 工具使用本驱动的分配私有数据 `RKG_ALLOC_PRIV2`。在其它适配器上仅输出 `RESULT INFO`，不建立预留，也不映射。
- 本工具走 KMT 路，不走回调路（`pfnUpdateGpuVirtualAddressCb`）。回调路的成功、回调为空与回错时的立即退路由单测覆盖，D3D 前端在开发板上的实际调用由切片 `cb-path` 判。
- 系统打开硬件调度时，上下文带 `HwQueueSupported` 并建立硬件队列，但提交与信号仍使用 `D3DKMTSubmitCommand` 与 `D3DKMTSignalSynchronizationObjectFromGpu`，等待使用监视栅栏。该混合路径在开发板上是否可用由本项的输出决定。
