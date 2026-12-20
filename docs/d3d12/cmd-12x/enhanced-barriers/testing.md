# 增强屏障的测试

本文件写增强屏障在电脑上的两个单测与探针 `-ebar` 的七项，以及上板时要核对的项。判定与合成规则见 [design.md](design.md)，表项、纯函数与日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell，`<mesa 工作树>` 与 `<构建目录>` 换成实际路径）：

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| x64 的单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-X12-EBAR (rules)` 与 `D12-X12-EBAR` 两行都是 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -ebar -warp` | 七个 `D12P-EBAR` 项为 `PASS`，末行 `RESULT pass=7 fail=0 exit=0` |

两个单测的末行分别是 `d3d12_ebar_rules_test: PASS (0 checks failed)` 与 `d3d12_cmd_ebar_test: PASS (0 checks failed)`，失败时打印第一处不符的表达式与行号。

### `D12-X12-EBAR (rules)`

只 include `d3d12_ebar_rules.h`，不建设备、不写日志，逐值核对纯函数：

| 分组 | 覆盖的内容 |
|---|---|
| 同步换算 | `ALL` 换成 `ALL_COMMANDS`；`NONE` 换成 0；`SPLIT` 单独出现换成 `ALL_COMMANDS`；计算列表的 `ALL_SHADING` 取队列的着色器阶段、直接列表另含片元着色器；`NON_PIXEL_SHADING` 不含片元着色器；视频位换成 0 并写进输出；表外的位（`0x00010000`）整项按 `ALL_COMMANDS` 并写进输出；输出指针为空时只取阶段。四个光线追踪位各一条精确相等检查：`RAYTRACING` 单独在计算列表上换成计算着色器；`BUILD_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的构建阶段；`COPY_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的拷贝阶段；`EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO` 换成加速结构的拷贝阶段加传输的复制阶段；四条都核对 `unknown` 与 `video` 两个输出为 0。构建位与计算着色同置时等于"只有计算着色器"的掩码再加构建阶段。`COMPUTE_SHADING` 单独在计算列表上只含计算着色器 |
| 访问换算 | `COMMON` 换成内存读写；`NO_ACCESS` 单独出现换成 0、与别的位同置时置混置标志并按别的位换算；光线追踪的读与写两位各换成加速结构的同名访问；表外的位（`0x00800000`）按内存读写；六个视频位换成 0 并写进输出 |
| 布局表 | 37 个取值逐个核对是否认识、是否内部布局、队列类型位；`PRESENT` 与 `COMMON` 同值、`UNDEFINED` 为 `0xFFFFFFFF`；`LEGACY_*` 恰好五个；32 以后与 `0x80000004`、`0x7FFFFFFF` 一类表外取值不认识 |
| 布局与队列 | 图形专用布局在计算列表上不符、`COMPUTE_QUEUE_COMMON` 在直接列表上不符、`SHADER_RESOURCE` 在复制列表上不符、视频布局在直接列表上不符；`LEGACY_*` 在任何队列上都可用；`COMMON` 在复制列表上可用；`QueueFlags` 没有类型位时不符 |
| 拆分计划 | 前半、后半、两侧都是 `SPLIT`、非拆分四个结果 |
| 子资源区间 | 4 级 mip、2 层、1 个平面的纹理（8 个子资源）：全部（`0xFFFFFFFF`）、单下标、下标越界、三段区间、mip 越界、层越界、平面越界、计数 0 越界；合法时核对展开的个数 |
| 与传统规则头对照 | 24 行的状态位表格（规格的状态位到布局、访问、同步三张表）：每个状态位换成增强屏障后与 `d3d12_barrier_rules.h` 的同一状态位换算逐位对照；多出的位打印 `ebar extra`，缺少的位按行类别判失败或打印 `ebar legacy wider`。UAV 一行（`ALL_SHADING` 与三个加速结构同步位同置）另核对补 `CLEAR` |

### `D12-X12-EBAR`

经 `d3d12_ddi_area_command_lists` 装表（假后端与假运行时建出设备），在录制中的列表上调 `pfnBarrier`。资源是 64×64、4 级 mip、2 层、1 个平面的 `R8G8B8A8_UNORM` 渲染目标（8 个子资源）、`D24_UNORM_S8_UINT` 的深度模板、16 个子资源的缓冲，另有不带 RT、DS 标志的 `R8G8B8A8_UNORM` 纹理。按下面的分组核对：

| 分组 | 覆盖的内容 |
|---|---|
| 装表 | 命令列表表的 `pfnBarrier` 就是 `d3d12_cmd_list_barrier` |
| 1～2 空调用 | `NumBarriers` 0 什么也不录、写详细行；`NumBarriers` 1 而 `pBarriers` 为空写一行原因、跳过，列表仍在录制 |
| 3 计算列表的全局屏障 | 开发板实测的 `QueueFlags` 0x6 上两侧都传 `COMPUTE_SHADING`：源阶段只含计算着色器，访问按 `UNORDERED_ACCESS` → `SHADER_RESOURCE` 换算 |
| 4 三组同一次调用 | 全局、缓冲、纹理三项一次调用只录一条屏障，四个掩码是三项的并 |
| 5 缓冲项指向纹理 | 缓冲项的资源是纹理：写一行原因、跳过，不录屏障；与一个合法的全局屏障同一次调用时只录全局那一项。这一组没有纹理项指向缓冲的用例，也没有核对原因行只写一次的断言 |
| 6 资源没有建出 | 写一行原因、跳过 |
| 7 子资源区间 | 全部子资源（`0xFFFFFFFF`）展开成一项，不写原因 |
| 8 区间越界 | mip 3 加 2 越过 4 级：仍然并入，写一行原因，原因字段名为 `NumMipLevels` |
| 9 计算列表的布局 | `LayoutAfter` 为 `RENDER_TARGET` 时仍然并入、写一行原因，重复调用只写一行 |
| 10 内部布局 | `LayoutBefore` 为 `LEGACY_SHADER_RESOURCE`（`0x80000002`）时仍然并入、不写原因 |
| 11 拆分前半 | `SyncAfter` 为 `SPLIT`：不录，详细行写 `split begin, deferred` |
| 12 拆分后半 | `SyncBefore` 为 `SPLIT`、`SyncAfter` 为 `PIXEL_SHADING`：仍然录，源阶段为全部阶段 |
| 13 全局屏障含拆分 | 全局屏障 `SyncAfter` 为 `SPLIT`：不录，写一行原因 |
| 14 区间屏障 | `Flags` 为 `ATOMIC_COPY`：四个掩码为 `D3D12_BARRIER_ALL_*` 的四个值 |
| 15 表外类型 | `Type` 7 与合法项同一次调用：只录合法项，写一行原因 `Type=7` |
| 16 传统 UAV 屏障的换算 | 全局屏障的同步含 `BUILD` 与 `ALL_SHADING`（传统 UAV 屏障换来的组合）时补 `CLEAR`，访问含光线追踪的位与 `UNORDERED_ACCESS`；换算不写原因，只录一项 |
| 17 两次调用的次序 | 先调 `pfnResourceBarrier` 的 UAV 屏障，再调 `pfnBarrier` 的全局屏障：各录一条；第一条的四个掩码与 `d3d12_barrier_uav_masks` 相同，第二条按增强屏障的同步与访问换算 |
| 18 后端失败 | 注入 `cmd_barrier` 返回 `E_OUTOFMEMORY`：只录一次，列表进入出错态，运行时收到 `E_OUTOFMEMORY`，之后的关闭按已关闭态 |
| 19 丢弃 | 11 组：直接列表上含 RT 标志的纹理全部子资源记为 8 项待清零（面位、槽位、清零取值与 `pfnDiscardResource` 相同）；三段区间只记 1 项；深度模板纹理记 8 项；`LayoutBefore` 不是 `UNDEFINED` 时写原因、不记；不含 RT、DS 标志的纹理只写详细行；计算列表上的 8 个 AFBC 子资源依次是合成屏障、前全阶段屏障、8 条头部填充、后全阶段屏障，第一次按需建 VkBuffer、第二次复用；越界、拆分与直接列表的原有期望不变 |
| 20 计算与复制列表的写零 | 10 组：复制列表的单下标分散头部；一次调用两项共享一对前后屏障且两个堆分别使用已有与按需 VkBuffer；放置偏移加进填充；三维 4 个 Z 片；线性布局只有合成屏障；填充记录后失败进入出错态；建缓冲失败仅写原因、恢复后重试成功；未对齐不填充；合成屏障失败时不建 VkBuffer；直接列表仍仅记待清。逐条核对偏移、大小、命令缓冲、VkBuffer 与内存建立次数 |

## 探针 -ebar

`d3d12probe.exe -ebar` 在每个目标适配器上建一次 `11_0` 设备，按能力决定整组是否运行，再运行七项。子测试与输出行见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。

| 项 | 覆盖的增强屏障 |
|---|---|
| `buffer_uav_to_srv` | 缓冲屏障 UAV → SRV，再接 `COPY`、`COPY_SOURCE` |
| `global_uav` | 同一个 UAV 上两次派发之间的全局屏障 |
| `texture_rt_to_srv` | 纹理屏障 `RENDER_TARGET` → `SHADER_RESOURCE`，屏障之后计算着色器读纹理 |
| `subresource_range` | 4 级 mip 的纹理只对 mip 2 的子资源区间做 `COPY_DEST` → `COPY_SOURCE` |
| `aliased_discard` | 别名放置的缓冲与渲染目标纹理，纹理屏障从 `UNDEFINED` 到 `RENDER_TARGET`，`Flags` 含 `DISCARD` |
| `aliased_discard_compute` | 计算列表与普通堆，先写旧缓冲数据并停用它，再以 `UNDEFINED` → `COPY_SOURCE` 的 `DISCARD` 激活 `D32_FLOAT` 深度模板纹理，整个子资源读回 |
| `aliased_discard_copy` | 复制列表与只 RT/DS 纹理堆，先写旧渲染目标纹理 A 并停用它，再以 `UNDEFINED` → `COMMON` 的 `DISCARD` 激活 `D32_FLOAT` 深度模板纹理 B，整个子资源读回 |

电脑上的结果（WARP）：七项 `PASS`，首行 `D12P-EBAR a<n> enhanced_barriers=1`，末行 `RESULT pass=7 fail=0 exit=0`；两个新项都为 `bytes=16384 nonzero=16332`，`nonzero` 仅打印、不判定。同一程序 `-draw -warp` 的末行仍是 `RESULT pass=20 fail=0 exit=0`。

## 开发板上的检查

全部离屏，没有可见画面。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。

1. 以 `11_0` 等级和详细日志运行 `$env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_VERBOSE='1'; .\d3d12probe.exe -ebar`。每个 GPU 适配器首行 `enhanced_barriers=1`，七项 `PASS`，两个适配器的末行 `RESULT pass=14 fail=0 exit=0`。`aliased_discard` 保持 `PASS judged=4096 heap_tier=2`；两个新项的 `stage=run` 都是 `removed=0x00000000`，判定行都是 `nonzero=0`。
2. 核对同一次运行的驱动日志：

   - 两个新项的纹理 B 建成行都是 `format 40 (PIPE_FORMAT_Z32_FLOAT), layout afbc`。不是 `afbc` 时记“未覆盖”，这一项不判。
   - 两个新项各至少一行 `zeroed through VkBuffer`；没有含 `does not initialize compression metadata`、`the AFBC header is not zeroed`、`backend cmd_fill_buffer returned`、`around the AFBC header fills` 的行。
   - `aliased_discard_copy` 记下堆建成行的 `Flags`（`ALLOW_ONLY_RT_DS_TEXTURES` 换成的 DDI 标志），同一堆有 `d3d12_heap_whole_buffer: heap ... created over the whole heap`；`aliased_discard_compute` 的堆建成行 `Flags=0x00000026`，同一堆有 `VkBuffer ... covers the whole heap`。
   - 记录 `aliased_discard_copy` 放置纹理时 `pfnCreateHeapAndResource: args:` 的 `hRTHeap`、堆描述与资源描述，确认运行时放置纹理使用的指法。
3. 原有五项与改动前一致。直接列表的丢弃路径未改，不另执行直接列表回归。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.228 | 开发板（arm64，两个 GPU 适配器，离屏）。第 1 条：`-compute`、`-cmd`、`-pso`、`-tex`、`-gsh` 与上一包 30.0.1118.6 逐项相同；`-draw` 多出两个 `draw_wire` 失败，原因在着色器缓存（见[着色器缓存回调的验证记录](../../cache/shader-cache/testing.md#验证记录)），与增强屏障无关。`pfnGetCaps: Type=1006` 一行带 `EnhancedBarriersSupported=1`；详细档 `-draw` 没有 `pfnResourceBarrier: command list` 开头的行。第 2 条：`-ebar` 两个适配器共 10 项 `PASS`，末行 `RESULT pass=10 fail=0 exit=0`，没有压缩元数据未初始化原因行。第 3 条：详细档 `-draw` 共 212 行 `pfnBarrier` 详细行（106 次调用，每次 1 项，项目行与合成行各 106 行，37 种形状）。`Type` 取 1 有 100 次、2 有 4 次、0 有 2 次；同步 `0x40->0x200` 28 次、`0x1->0x40` 28 次、`0x1->0x200` 12 次、`0x1->0x20` 6 次、`0x9000->0x200` 4 次；布局 `0x2->0x80000000` 28 次、`0x0->0x2` 28 次、`0x0->0x80000000` 8 次、`0x0->0x4` 6 次、`0x0->0x0` 6 次、`0x80000000->0x5` 4 次；合成后的访问 `0x180->0x800` 60 次、`0x18000->0x180` 56 次。|
| 2026-11-18 | 30.0.1118.242 | 开发板：`-compute`、`-pso`、`-gsh` 与 30.0.1118.228 逐项相同，`unreleased after teardown` 计数全为 0 |
| 2026-11-18 | 30.0.1118.1341 | 开发板：计算与复制列表上写零 AFBC 头部的路径没有被执行到，判据未满足。`-ebar` 末行 `RESULT pass=10 fail=4 exit=1`；`aliased_discard_compute` 两个适配器 `PASS`，但纹理 B 是线性布局，整段没有 `zeroed through VkBuffer`；`aliased_discard_copy` 建堆被运行时拒绝（`heap_hr=0x80070057`）；原有 `aliased_discard` 设备被移除（`reason=0x887a0001`）。三项都出在探针一侧，见[探针的验证记录](../../testing/probe-12x/testing.md#验证记录)。同一个包里 AFBC 布局只用于深度纹理，彩色渲染目标纹理都是线性。`-compute` 16/0、`-draw` 38/0 与 30.0.1118.1134 逐项相同，四种原因行都没有出现 |
| 2026-11-18 | 30.0.1118.1901 | 开发板（驱动为现装包，探针取改用深度纹理之后的版本）：判据满足。`-ebar` 两个适配器 `RESULT pass=14 fail=0 exit=0`；计算与复制列表两项的纹理 B 都是 `format 40 (PIPE_FORMAT_Z32_FLOAT), layout afbc`，`zeroed through VkBuffer` 4 行，丢弃激活之后整张读回 `nonzero=0`，两项 `removed=0x00000000`；复制项的堆（应用给 `ALLOW_ONLY_RT_DS_TEXTURES`）到驱动是 `Flags=0x26`，同一堆有覆盖整块的 VkBuffer；四种原因行都没有出现；原有五项与 30.0.1118.1134 逐行相同 |
