# 块拷贝的测试

本文件写块拷贝在电脑上的单测、规则头单测中与 `CopyTiles` 有关的分组、探针 `-tile` 的块拷贝子测试，以及开发板验证记录。做法与理由见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell）。`<构建目录>` 是 mesa 的 x64 构建目录（`build-tests=true`），例如 `mesa\build\a-d12-x64`。

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 平铺套件 | `meson test -C <构建目录> --suite d3d12-tile` | 全部 `OK`（六项；构建目录没有 PanVK 开发库时没有着色器降级一项，五项） |
| 直接运行本模块的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_cmd_tile_copy_test.exe"` | 末行 `d3d12_cmd_tile_copy_test: PASS (0 checks failed)` |
| 直接运行规则头的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_tile_rules_test.exe"` | 末行 `d3d12_tile_rules_test: PASS (0 checks failed)` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -tile -warp` | 末行 `RESULT pass=17 fail=0 exit=0` |

meson 里的测试名是 `D12-TILE-COPY (copy tiles)`，在 `d3d12` 与 `d3d12-tile` 两个套件里。

### D12-TILE-COPY (copy tiles)

前四组直接调计划函数 `d3d12_cmd_tile_copy_prepare`，期望值按规则算出（`CopyTiles` 一段的输入与结果逐项断言）。后三组经填表装好入口，在假后端上建保留纹理、保留缓冲与提交缓冲，核对交给后端的区域、缓冲拷贝与屏障。

| 分组 | 覆盖的内容 |
|---|---|
| 纹理的计划 | 512×512 RGBA8 的 mip 0，盒 (1,2) 2×1，`BufferStartOffsetInBytes=131072`：两块，第 0 块 x 128、y 256、128×128、缓冲偏移 131072、行距 512、128 行、有效 65536 字节；第 1 块 x 256、缓冲偏移 196608；行长与图像高度 128；颜色 aspect。线性缓冲少一字节时拒绝；起点 4096 拒绝；带深度模板标志的保留纹理取深度 aspect |
| 标志 | 按头文件的四个取值各一遍（`NONE`、`NO_HAZARD`、两个方向位）；两个方向位同时置与未知位拒绝 |
| 缓冲的计划 | 200000 字节保留缓冲 4 块，末块只有 3392 字节；线性缓冲 3 × 65536 + 3392 字节即够 |
| 拒绝 | 300×200 RGBA8 9 级（第 0 级 3×2 块是标准级，第 1 级起 8 级打包）：从第 0 级线性取 7 块时第 7 块落进打包段，拒绝；起点在打包级拒绝；描述的 `SampleDesc.Count` 为 4、或只有块形状带 4 倍采样，都拒绝 |
| 纹理入口（`Layout=0` 与 `Layout=2` 各建一次） | 假后端的稀疏布局按 PanVK 对 512×512 RGBA8 3 级的回答（尾从第 2 级起、偏移等于规则的第 2 级起始块偏移），`Flags=0x10`。读出（`Flags=NONE`）：一次图像到缓冲、两个区域，前后各一次屏障；`NO_HAZARD`：只有拷贝之后的一次屏障；显式读出方向（0x4）与写入方向（0x2）；计划被拒：同一列表上先后触发同一字段的两种原因，四行都写出、重复原因不再写，不录屏障；两端类型不对：资源一侧给提交缓冲、线性一侧给保留纹理，跳过；后端失败：列表进入出错态，经 `pfnSetCommandListErrorCb` 报告 `E_FAIL` 正好一次，再失败不重复报告 |
| 缓冲入口 | 开发板实测的保留缓冲入参（`ResourceType=1 Width=200000 Flags=0x90 Layout=1`）。读出：4 次缓冲拷贝，第 4 次截到 3392 字节；写入（0x2 加 `NO_HAZARD`）：目的是保留缓冲，只有拷贝之后的一次屏障；起点 65536 时第 4 块末端越过线性缓冲，拒绝 |
| 收尾 | 拆设备之后存活对象计数为 0 |

输入值的取法：`pfnCopyTiles` 在 DDI 上的入参没有在开发板上取得，标志按头文件的四个取值各输入一遍，另输入两个方向位同时置与表外的位。保留资源的建立入参按开发板实测原样输入：缓冲 `Width=200000 Flags=0x90 Layout=1`，纹理 `Flags=0x10`、`Layout` 取 0 与 2 两种开发板实测值。

### d3d12_tile_rules_test 中的 CopyTiles 计划

| 分组 | 覆盖的内容 |
|---|---|
| 纹理 | 512×512 RGBA8 mip 0 盒 (1,2) 2×1，`BufferStartOffsetInBytes=131072`；4096 拒绝 |
| 右下缘 | 像素盒裁到 mip 尺寸，缓冲行距仍是整块宽 512 字节 |
| BC1 | 整块行距按 4×4 块：(512 ÷ 4) × 8 = 1024 字节，64 块行 |
| 缓冲 | 200000 字节 4 块，末块有效 3392 字节 |
| 打包块 | 直接指向打包级、线性区域跨入打包段，都拒绝 |

## 探针 -tile 的块拷贝子测试

`d3d12probe -tile` 的完整写法见 [12_x 能力探针](../../testing/probe-12x/README.md)的"子命令 -tile"。与本模块相关的两项：

| 项 | 核对的内容 |
|---|---|
| `tile_copytiles_to_buffer` | 512×512 RGBA8 1 级保留纹理全映射并写唯一图样，`CopyTiles` 把盒 (1,2) 2×1 拷到缓冲偏移 131072：两块按行距 512 逐像素相符（偏移 131072 与 196608）；200000 字节保留缓冲第 3 块拷到线性缓冲，前 3392 字节相符 |
| `tile_copytiles_from_buffer` | 同一张纹理先填 `0x11223344`，从缓冲偏移 131072 拷入盒 (1,2) 2×1：盒内等于源缓冲两块、盒外不变；200000 字节保留缓冲先填 `0x77`，写入第 3 块：前 3 块仍为 `0x77`，第 3 块前 3392 字节等于写入的图样 |

两项离屏运行，不开窗口，没有可见画面。

## 开发板上的检查

1. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_TILED_TIER='1'; .\d3d12probe.exe -tile`，详细日志打开。结果：上表两项 `PASS`，`removed=0x00000000`。
2. 读驱动日志的 `pfnCopyTiles: args:` 行，把区域、`buffer_offset=` 与 `flags=` 的取值写进 [platform.md](platform.md) 的"开发板上的入参"。
3. 核对没有 `the copy is skipped` 与 `backend cmd_copy_` 开头的失败行。

判读：

| 现象 | 先查 |
|---|---|
| 纹理块的像素错位 | 行长与图像高度（应为块宽与块高）、像素盒的裁剪 |
| 缓冲的第 3 块越界或截短不对 | 末块的有效字节数与线性缓冲的 `Width` |
| 两项 `SKIP` 或建立失败 | [保留资源的测试](../reserved/testing.md)的判读 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板 |
