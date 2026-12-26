# 层级 2 语义的测试

本文件写层级 2 在电脑上的四个单测（驻留表、着色器降级、能力回答与规则头的相关分组）、探针 `-tile -tier2`，以及开发板验证记录。做法与理由见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell）。`<构建目录>` 是 mesa 的 x64 构建目录（`build-tests=true`），例如 `mesa\build\a-d12-x64`。

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 平铺套件 | `meson test -C <构建目录> --suite d3d12-tile` | 全部 `OK`（六项；构建目录没有 PanVK 开发库时没有着色器降级一项，五项） |
| 能力回答 | `meson test -C <构建目录> --suite d3d12-load` | `D12-LOAD-CAPS` 为 `OK` |
| 直接运行驻留表的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_tile_residency_test.exe"` | 末行 `d3d12_tile_residency_test: PASS (0 checks failed)` |
| 直接运行着色器降级的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_nir_lower_tiled_test.exe"` | 末行 `d3d12_nir_lower_tiled_test: PASS (0 checks failed)` |
| 直接运行能力回答的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_caps_test.exe"` | 末行 `d3d12_caps_test: PASS (0 checks failed)` |
| 直接运行规则头的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_tile_rules_test.exe"` | 末行 `d3d12_tile_rules_test: PASS (0 checks failed)` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -tile -tier2 -warp` | 末行 `RESULT pass=23 fail=0 exit=0 skip=0` |

meson 里的测试名是 `D12-TILE-TIER2 (residency)`、`D12-TILE-TIER2 (shader lowering)`、`D12-LOAD-CAPS` 与 `d3d12_tile_rules_test`。前两项与规则头在 `d3d12` 与 `d3d12-tile` 两个套件里，能力回答在 `d3d12` 与 `d3d12-load` 两个套件里。

### D12-TILE-TIER2 (residency)

设备用假后端与假运行时的核心层回调建出，入口经各区的装表函数装进表之后调用，与运行时同一路径。假后端不执行命令缓冲：驻留表的 GPU 内容由用例按假后端记下的 `cmd_update_buffer`（偏移、长度与数据副本）在一份镜像上重放得到。

| 分组 | 覆盖的内容 |
|---|---|
| 表头与块字节的纯函数 | 512×512 `R8G8B8A8_UNORM` 3 级（21 块、没有打包级）、开发板实测纹理 A（1024×1024 11 级：4 个标准级、7 个打包级、打包起始块 85）与开发板实测保留缓冲（`Width=200000`，4 块）的表头逐字段；打包块都落到本切片的打包字节；打包段全部映射为 1、缺一块为 0 |
| 块映射三例 | 规则算出的 `UpdateTileMappings` 三例（512×512 3 级）：每例之后驻留表的每个字节与期望相同，镜像与已交出的副本一致；写表的拷贝排在页表更新之后、在一次单独的提交里；同一调用再来一次不写表；销毁时驻留表的内存在零页之前放 |
| 打包段与缓冲 | 纹理 A 的打包 7 块整体映射后打包字节为 1，整体改回 NULL 后为 0；保留缓冲映射块 0、2 之后块字节为 1、0、1、0；拆堆把指向它的块改成 NULL 之后表随之写回 0 |
| 辅助数组 | 保留纹理的 SRV 与 UAV 在记录第 32～39 字节（辅助 0～7 字节）是驻留表取值；保留缓冲的原始 SRV 在第 40～47 字节，第 32～39 字节仍是 {0, 字节数}；类型化 SRV 在第 32～39 字节，第 40～47 字节仍是 {e, 元素数}；原始、结构化、类型化三类起点不为 0 的缓冲视图按位段独立核对，拆包还原表地址；提交缓冲（不是保留资源）为 0；复制描述符之后目的记录的 0～55 字节与源相同；`MostDetailedMip=1`、`FirstArraySlice=0` 的 SRV 为 表地址 \| 1，`MipSlice=2` 的 UAV 为 表地址 \| 2；两种编码的打包函数在边界上返回假（拒建） |
| 零页清零 | 层级 2 下，带 UAV 标志（开发板实测 `Flags=0x90`）且有 NULL 块的保留缓冲在一次提交后收到一次 64 KiB 填零，排在这一批之后的另一次提交里；只读纹理（`Flags=0x10`）与全部映射的 UAV 缓冲不收到；层级 1 时一次也不填 |
| 两条队列交错 | A 改映射之后、写表之前 B 提交一批，B 不代写 A 的表；A 的写表只在 A 上交出、B 的只在 B 上交出（假后端记下每条命令在哪条队列上交出）；记着由 A 写的表在 A 拆掉之后由 B 写 |
| 驱动命令缓冲的复用 | 零页清零每次提交录一张驱动命令缓冲：上一张交出的点没完成时另取一张，完成之后复用 |

零页清零按本批写入记录判的分组在 `d3d12_reserved_test`（用例"零页清零按本批写入记录判"，那里有真实的命令池、录制器与命令列表）。层级 2 直接写设备的层级缓存；份数按驱动的结论行 `<n> reserved resource(s): 64 KiB zero page filled with 0 after the batch` 读出，假后端记录区内的每条填充核对偏移 0、长度 64 KiB、值 0：

| 输入 | 期望 |
|---|---|
| 不带三种可写标志的保留缓冲（开发板实测 `Width=200000`，`Flags` 换成 `0x10`），块 1 为 NULL，`CopyBufferRegion` 写它的偏移 65536 | 列表记下 1 份；交出之后填 1 份 |
| 同一缓冲只作 `CopyBufferRegion` 的源 | 不记；不填 |
| 同一批两张列表都写它（第二张写两次） | 第二张只记 1 份；填 1 份 |
| `CopyTextureRegion` 从提交缓冲的足迹（128×128 `R8G8B8A8_UNORM`，行距 512）写 512×512 3 级保留纹理（`Flags=0x10`）的子资源 0 | 记下的是这份纹理；填 1 份 |
| `ResolveQueryData` 把 4 项遮挡结果写进上面的保留缓冲 | 记下 1 份；填 1 份 |
| 另建一份带 UAV 标志（开发板实测 `Flags=0x90`）的保留缓冲，本批不录写入 | 按标志填 1 份，不带标志的那份不填 |
| 层级 1 下 `CopyBufferRegion` 写不带标志的保留缓冲 | 不记；不填 |

视频处理输出的记录在 `d3d12_video_vp_test`（用例"输出是保留资源"）：与一路 NV12 到 64×64 `B8G8R8A8_UNORM` 线性输出的基本用例同一帧，只把输出纹理标成保留资源。层级 2 时列表记下 1 份，记下的是这份输出纹理，同一张列表录两帧仍为 1 份；层级 1 时不记。这条用例只核录制一侧；交出之后按记录清零页的过程与上表各入口共用，由上表覆盖。不在这条用例里交出：视频处理用例的设备没有队列与保留资源的状态，建出这些的代价与重复的覆盖不相称。

输入值的取法：纹理 A 与保留缓冲的建立入参按开发板实测原样输入（[保留资源的平台规则](../reserved/platform.md)的"建立入口的入参"）；资源标志输入开发板实测的 `0x90` 与 `0x10`。

### D12-TILE-TIER2 (shader lowering)

| 分组 | 覆盖的内容 |
|---|---|
| 足迹的 CPU 版 | 足迹一段的四个输入（512×512 `R8G8B8A8_UNORM` 首级，块 128×128）逐块断言；另有越边、各向异性跨度、越出一个周期、跨三块与 `ld` 越界各例；类型化缓冲的块号；隐式 LOD 的级范围 |
| 逐采样钳制 | `min_lod` 取 0、1、2，计算 LOD 取 0、1.5：改写后的 LOD = max |
| 手造 NIR | 没有 `is_sparse` 与 `min_lod` 的着色器经降级后打印比对不变、函数返回假；带反馈与钳制的着色器经降级后不再有 `is_sparse`、`min_lod` 与两种状态码内在函数，辅助数组从第 2 套 0 号读、驻留表经全局读，`txd` 的钳制降成 `txl`；带反馈的二维 `txf` 的 `lod` 取 −1 与 16（越出视图级数）时，辅助取值的表地址不为 0 则状态折叠为常量 0、为 0 则为常量 1；`lod` 取 0 时状态取决于驻留表，不折叠 |
| 编译接入 | 假 kmod 设备上的内部逻辑设备，码流插入 `OpCapability SparseResidency`（41）或 `MinLod`（42）：没有登记降级时拒绝（`VK_ERROR_FEATURE_NOT_PRESENT`），登记后放行并调用回调，撤销后又拒绝 |
| 探针的两份着色器 | 探针 `-tile -tier2` 的反馈与钳制两份计算着色器（DXIL 取自 `mesa\tests\d3d12probe\d3d12probe_tile_dxil.h`）按探针的根签名译成 SPIR-V，在登记了降级的设备上编成非空的 Mali 二进制；降级前的 NIR 里有 `is_sparse` 读，降级与预处理之后没有 |

开发板上还没有取到带反馈的访问读数，足迹的期望值只有脚本计算出的一组。

### D12-LOAD-CAPS 的 TiledResourcesTier 一组

硬件事实取开发板实测的 Mali-G610（`gpu_id 0xa8670005`，架构 10）。判定的逐条不满足由规则头的单测覆盖，这一组核适配器一侧的输入、回答、原因行与去重：

| 用例 | 期望 |
|---|---|
| 开关未设，核心级、11_0 与 11_1 | 都回答 1；层级 2 停在缓冲的带状态读；不满足的条件列出 `buffer_feedback, mip_tail, mip_tail_unknown`，核心级与 11_0 另列 `feature_level`；mip 尾写出 B 表项（300x200，上界 0，层级 2 的打包起点 1） |
| 开关 `"0"` | 回答 0，摘要不含这一项 |
| 开关 `"1"`、`"2"`、`"3"` | 都回答 1（只向下截断） |
| 开关 `"-1"`、`"foo"`、`"01"` | 回答 0，写一行取值原因 |
| 没有硬件事实、架构 7、`RK_VK_SPARSE=0` | 层级 1 不满足，回答 0，原因各不相同（前两种是稀疏特性报告不可得，第三种是 `sparseBinding`） |
| 去重 | 同一原因只写一次，原因不同时各写一次；判定不到 2，不写三维平铺一行 |
| 逐项判定的 12_0 | 取同一回答：`fl check: 12_0 unmet item=tiled_tier2 field=tiled_tier need=2 have=1` |
| 适配器一侧的输入 | G610 核心级：入口、稀疏四项与归约过滤为真；驻留表与着色器降级为真；缓冲的带状态读为假；mip 尾上界 A 4、B 0、C 3、D 3、E 5；没有快照时稀疏特性、mip 尾与功能等级都未知 |
| 结构版本 | 含 `SRVOnlyTiledResourceTier3` 的版本（`_0052` 及以后）这一位为假；`_0003` 不写出界 |
| 回答不超过 2（判定层级经单测钩子 `d3d12_caps_set_test_tiled_judged` 替换，`DataSize=124`） | 判定 0、1、2 原样回答；判定 3 回答 2；判定达到 2 时写一行三维平铺不报的原因，连查两次只写一次；开关 `"1"` 截断判定 3 时回答 1，三维原因仍写一次 |

### d3d12_tile_rules_test 的层级判定一组

| 用例 | 期望 |
|---|---|
| 全部满足（mip 尾按精确值、等于层级 2 的打包起点） | 判定 2，没有不满足的条件 |
| 层级 1 的六条各自单独不满足 | 回答 0，层级 1 的原因是这一条，层级 2 停在 `tier1`，掩码只有这一位 |
| 层级 2 的各条各自单独不满足 | 回答 1，原因是这一条，掩码只有这一位 |
| mip 尾的四种读数 | B 的精确起点 0 早于 1 为 `mip_tail`；精确起点晚于打包起点为满足；没有读数为 `mip_tail_unknown`；只有上界且等于打包起点为 `mip_tail_unknown`；一项不能核对、另一项早时记早的那一项 |
| 上界 | 后端报 `residencyAlignedMipSize` 时取层级 1 的打包起点（B 表项 0 早于 1） |
| 次序 | 缓冲的带状态读排在着色器降级之前 |
| 开关 | 上限 0、1、2、3 的截断；`d3d12_tile_tier_switch_cap` 对未设、`"3"`、`"0"`、`"1"`、`"2"`、`"-1"`、`"foo"`、`"01"`、空串的解析 |
| 架构表 | 10、12、13 有表值，`RK_VK_SPARSE=0` 关掉稀疏三项；7、9 没有 |
| 开发板实测的一组 | Mali-G610 MC4（v10）、`RK_D3D12_LEVEL=11_0`：开关未设、`"1"`、`"2"` 回答 1，`"0"` 回答 0；原因是缓冲的带状态读，掩码列出四条 |

## 探针 -tile -tier2

`d3d12probe -tile -tier2` 在 `-tile` 的十七项之后追加层级 2 的六项（`tier2_null_read`、`tier2_filter_straddle`、`tier2_feedback`、`tier2_minlod`、`tier2_minmax`、`tier2_copy_dst_null`）。子测试、输出行与判定的完整写法见 [12_x 能力探针](../../testing/probe-12x/README.md)的"子命令 -tile"。设备回答的 `TiledResourcesTier` 小于 2 时，六项输出 `SKIP reason=tier`，基本十七项仍然执行。

| 项 | 核对的内容 |
|---|---|
| `tier2_null_read` | NULL 块读回全 0 |
| `tier2_filter_straddle` | 过滤足迹跨 NULL 块时 NULL 纹素按 0 参与双线性过滤 |
| `tier2_feedback` | `CheckAccessFullyMapped`：访问 NULL 块的足迹必须回答假；非平铺纹理必须回答真；期望为真而回答假时输出 `PASS conservative=1 count=<n>` |
| `tier2_minlod` | 逐采样钳制取 0、1、2 时分别读回 mip 0、1、2 |
| `tier2_minmax` | 最小值与最大值归约过滤 |

全部子测试离屏运行，不开窗口，没有可见画面。

WARP 回答层级 3，电脑上 `-tile -tier2 -warp` 的二十三项全部执行。

## 开发板上的检查

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

1. 运行 `.\d3d12probe.exe -tile -tier2 -t 90000`（`-t` 是探针的看门狗毫秒数，取开发板实测探针用时 22.7 秒的约四倍；切片预算 50 秒，开发板实测整片 42.4 秒：探针 22.7 秒、取回驱动日志 8.9 秒、内核日志 9.7 秒），不设任何环境变量（D3D12 缺省打开，功能级缺省 11_0）。切片只运行 ARM64 的一份：层级按硬件事实判定，与架构无关；仿真架构的用户态驱动由[三维平铺资源](../../advanced/tiled-3d/testing.md)的 `all-arch` 一片核对同一行 1006 回答。期望由驱动日志推出：1006 回答行的判定小于 2 时，名字以 `tier2_` 开头的各项全部输出 `SKIP reason=tier`；不小于 2 时全部 `PASS`。两支只判与判定相符的一支。当前判定为 1（层级 2 是已知限制，见 [design.md](design.md) 的"已知限制"），基本十七项 `PASS`。
2. 核对驱动日志：一行 `pfnGetCaps: Type=1006 TiledResourcesTier=1 (judged 1, RK_D3D12_TILED_TIER=unset): tier 1: met; tier 2: status-returning loads from raw and structured buffers cannot be translated: …`，`unmet` 列出 `buffer_feedback, mip_tail, mip_tail_unknown, feature_level`，并写出 B 表项的 mip 尾。
3. 不设 `RK_D3D12_LEVEL` 再运行一次（核心级），记下结果。
4. 运行 `$env:RK_D3D12_TILED_TIER='0'; .\d3d12probe.exe -tile`。结果：除 `tile_caps` 外整组 `SKIP reason=tier`。
5. 前后各取一次内核日志增量：页错误 0、超时恢复 0、`E` 级 0。

判读：

| 现象 | 先查 |
|---|---|
| `tile_caps` 的 `tier` 与日志的判定不同 | 运行时改写了回答：功能等级与 [platform.md](platform.md) 的"运行时在 11_0 设备上把层级 2 改为 1" |
| 判定不是 1 | 1006 回答行的层级 1 原因（稀疏特性报告、`RK_VK_SPARSE`） |
| 层级为 2 时 `tier2_feedback` 对 NULL 足迹回答真 | 驻留表是否已写（"驻留表写入"一行）、辅助数组的取值、[design.md](design.md) 的"保守性"中的四项推断 |
| 层级为 2 时 `tier2_null_read` 读到非 0 | 零页清零的条件（可写标志或本批记下的写目的、是否已绑过）与"零页清零交出"一行 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板 |
