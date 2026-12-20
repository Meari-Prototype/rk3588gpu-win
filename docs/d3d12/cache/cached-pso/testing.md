# 缓存的管线状态的测试

上级：[缓存的管线状态](README.md)。本文件写覆盖本模块的单测、探针与开发板判据。本模块没有专门的 DDI，也没有单独的单测目标：它经管线库的入口与建管线状态参数里的 `LibraryReference` 到达驱动。

## 单测

| 目标 | meson 测试名 | 末行原文 | 覆盖本模块的部分 |
|---|---|---|---|
| `d3d12_pipeline_library_test.exe` | `D12-CACH-PLIB` | `d3d12_pipeline_library_test: PASS (0 checks failed)` | 库的建立、存入、序列化与载入；建管线状态时带 `LibraryReference` 取回计算与图形管线、两段条目与多段条目；库头四类不符时的返回码；链接块的读校验 |
| `d3d12_cache_rules_test.exe` | `D12-CACH-SHC+D12-CACH-PLIB (rules)` | `d3d12_cache_rules_test: PASS (0 checks failed)` | 库头的字段与原因码 |
| `d3d12_pipeline_test.exe` | `D12-DXIL-CPSO` | `d3d12_pipeline_test: PASS (0 checks failed)` | 不带 `LibraryReference` 的计算管线，键不同时不误用库 |
| `d3d12_pipeline_gfx_test.exe` | `D12-PSO-GPSO` | `d3d12_pipeline_gfx_test: PASS (0 checks failed)` | 不带 `LibraryReference` 的图形管线 |

用例与真实输入见[管线库的测试](../pipeline-library/testing.md)的"用例与输入"一节。与本模块直接相关的几条：

| 输入 | 期望 |
|---|---|
| 用建好的库序列化出的数据建新库，再建管线状态时带 `LibraryReference` | 编译入口不进；取回的管线状态与直接建的摘要、键、各阶段序列化字节相同 |
| 库头的魔数、格式版本、编译器标识、设备标识各改一处 | 建库失败；前三处返回 `0x887e0002`，设备标识返回 `0x887e0001`；各写一行原因 |
| 带几何段、外壳与域段或流输出的管线状态存入、序列化、建新库，再以同一描述带 `LibraryReference` 载入（五种形状：三角形几何、补丁几何、三角域细分、开发板实测的 fxc 四边形外壳、步长 16 的流输出） | 图形编译入口不进；命中行 `pipeline library hit: stage composition 0x…, topology type …, stages …`；六项派生字段等于用例的期望值（见[管线库的测试](../pipeline-library/testing.md)）；摘要与直接建的那份逐字节相同；各段序列化字节相同 |
| 视图实例化（`vinst_mask` 三份、同层两视图两份）、网格（`ms_tri`、`as_basic+ms_payload`）、网格加视图实例化（`0x28`）与补空片元段（`dbt_occlusion`）各存入、序列化、建新库，再以同一描述带 `LibraryReference` 载入 | 图形编译入口不进；视图实例化的命中行在阶段名之后带 ` with <N> variant(s)`；摘要与直接建的那份逐字段相同（`fragment_early_fragment_tests_dropped` 除外）；各份各段的序列化字节相同；建成行带 ` in <微秒> us` |
| 请求层号 (1,0) 对条目 (0,1)、网格请求不带放大段、补空片元段请求对应用像素段条目、第 2 份载荷改坏、网格摘要入口回 `E_FAIL` | 返回 `S_OK`、按未命中编译；前三种写 `view index table`、`stage table`、`stage composition` 的原因与两边的取值；后两种已反序列化的全部份交回后端，不写命中行 |
| 载入时步长、`RasterizedStream`、拓扑类型、段组成、像素段的键、几何段的序列化字节各改一处 | 返回 `S_OK`、编译一次、写一行原因，字段名依次为 `stream output stride`、`rasterized stream`、`topology type`、`stage composition`、`pixel key`、`did not deserialize` |
| 取摘要的后端入口改回 `E_FAIL` | 已反序列化的五段交回，管线状态照常编译建成，写一行原因、不写命中行 |

- 这组用例覆盖 `CachedPSO` 与 `GetCachedBlob` 在驱动侧的全部落点：库的建立与载入、条目的取回、头不符时的码、多段条目的比对与派生状态还原。
- 应用侧的 `GetCachedBlob`、`CachedPSO` 两个 API 与运行时的内部安排不归单测：运行时不开源，单测直接调管线库的入口。

## 探针

`d3d12probe -cache` 与 `-cache -second` 走管线库，覆盖驱动侧的同一组入口：建库、存入、序列化到文件、新设备载入、`LoadComputePipeline` 与 `LoadGraphicsPipeline` 取回、派发与离屏读回比对。步骤与判据见[探针：图形](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）的 `-cache` 一节。

- `cache_lib_gts`：在一个空库里存入五份带几何、细分或流输出的图形管线状态（`-gts` 的 `gts_patch_gs`、`gts_tess_quad`、`gts_tess_gs`、`gts_so_vs`、`gts_so_gs`），序列化到内存后放掉库与管线状态，用同一份数据建新库并同名同描述取回，各画一轮按 `-gts` 的期望判。五种形状都通过才 `PASS`，每种一行 `D12P-CACHE a<序号> test=cache_lib_gts shape=<名字> store=… load=… judged=… mismatch=…`。
- `cache_lib_vinst`：按 `-x12` 的四个同名项（`vinst_two`、`vinst_mask`、`vinst_gs`、`vinst_samelayer`）建带视图实例化的管线状态，存入空库、序列化到内存、建新库后用 `ID3D12PipelineLibrary1::LoadPipeline` 取回，各画一轮按 `-x12` 的逐层期望判。视图实例化层级为 0 时整项 `SKIP`。
- `cache_lib_mdb`：按 `-mesh` 与 `-dbt` 的同名项存入三份形状：`ms_tri`（网格加像素）、`as_ms`（放大加网格加像素）、`dbt_occlusion`（补空片元段，没有像素段、没有渲染目标），序列化到内存后建新库，用 `LoadPipeline` 取回，各跑一轮；补空片元段按 `-dbt` 的期望判 512 个遮挡采样。带放大或网格段的管线状态在本机的 D3D12 运行时上存得进、载不回（`LoadPipeline` 返回 `E_INVALIDARG`），这两种形状各写一行 `skip=runtime_refuses_mesh_psos`、不判失败（见下面的"开发板判据"）。
- `cache_cpso_vmesh`：用 `vi_mesh`（网格加视图实例化、两个视图）建管线状态，`GetCachedBlob` 取数据，再以同一份流加 `CACHED_PSO` 建第二份，画一轮按 `vi_mesh` 的期望判。同一份带视图实例化的图形流加 `CACHED_PSO` 建得成，带网格段的这份在运行时一侧返回 `E_INVALIDARG`（同上一项的原因），这一项记 `SKIP` 并写 `reason=runtime_refuses_cached_mesh_psos`。
- `cache_cpso_tess_so`：用 `gts_so_ds`（域段直接带流输出）建管线状态，`GetCachedBlob` 取缓存数据，再以同一描述加 `CachedPSO` 建第二份，画一轮按域段的期望判。一行 `D12P-CACHE a<序号> test=cache_cpso_tess_so blob=… bytes=… create=… judged=… mismatch=…`。
- 运行时是否把 `CachedPSO` 变成内部库再交给驱动，资料没有写明（见 [platform.md](platform.md) 的推断）；探针只核对应用侧的三步与读回，驱动是否经管线库收到这份数据在上板时记成读数（切片 `D12-CACH-CPSO:gts` 与 `vmd` 的 `info` 项）。
- 各子测试都离屏，不出画面；在 `-cache -second` 时各一行 `SKIP`，只核对跨进程的库文件。

## 开发板判据

不设环境变量（D3D12 缺省打开、功能级缺省 `11_0`），离屏运行。判据文件是[本目录的 board-checks.psd1](board-checks.psd1)，分四片；管线库本身的切片 `D12-CACH-PLIB:cache` 在[管线库的测试](../pipeline-library/testing.md)。

| 切片 | 步骤 | 预算 | 核对什么 |
|---|---|---|---|
| `gts` | `-cache`；`-dbt -coldcache -adapter first`；`-dbt -adapter first` | 120 秒 | 多段管线状态经管线库取回；运行时着色器缓存的冷、热两次计数 |
| `gts-miss` | `-gts` | 75 秒 | 不带库引用、走未命中路径的同一批管线状态建得成 |
| `vmd` | `-cache` | 45 秒 | 视图实例化、补空片元段与网格三类管线状态按段进管线库 |
| `vmd-miss` | `-x12`、`-mesh`、`-dbt` | 80 秒 | 三组不经管线库，确认建管线路径在未命中时不变 |

- 预算的出处写在判据文件各片的注释里，按开发板实测的分步用时（各步输出文件的写入时刻）加约一成。`gts`、`gts-miss` 与 `vmd-miss` 超过 60 秒，大头是探针本身与取回日志：开发板实测 `gts` 单跑整片 108.2 秒（`-cache` 41.6 秒，两次 `-dbt` 29.6 秒与 34.0 秒，其中取回用户态驱动日志 7～12 秒、内核日志 6～10 秒），`vmd-miss` 整片 72.3 秒（`-x12` 29.1 秒、`-mesh` 21.9 秒、`-dbt` 19.6 秒，各含内核日志 6～10 秒）。`gts` 与 `vmd` 的 `cpso` 步声明 `Share = 'd12-cache'`，同批运行时 `-cache` 只运行一次（省约 41.6 秒）；单独运行 `gts` 仍需 108.2 秒，因此 `gts` 预算保持 120 秒。每一步都要取自己的日志，不能合成一次调用。
- 两次 `-dbt` 只用第一个硬件适配器（`-adapter first`）：缓存计数按设备读，一个适配器足以判冷、热两次，另一个适配器只多花时间。
- 汇总行取自这一步写下的用户态驱动日志：驱动按进程号追加写日志，进程号复用时探针的行接在旧进程的行后面，判据运行器只判步前文件长度之后的部分（见[开发板脚本的参考](../../../testing/helpers/board-scripts/reference.md#板上代理%20board-agent.ps1)）。整份取回时会读到旧进程的汇总行：开发板实测，`-dbt -coldcache` 的日志文件前面是同进程号的 `glbench.exe` 的一段，8 台设备各一行 `misses=0 stores=0`，冷缓存一条按这些行判了 `FAIL`，探针自己那一行是 `lookups=34 hits=25 misses=9 stores=9`。判据不按日志里的程序名区分进程：旧进程也可能是 `d3d12probe`。

| 项目 | 判据 |
|---|---|
| `d3d12probe -cache` | 16 项 `PASS`、一项 `SKIP`，末行 `fail=0 exit=0`；驱动日志有库的建立（带载入条目数）、加入（带下标与各段序列化字节数及链接块）、序列化（带写出字节数）三类行；载入那一半的编译次数为 0；多段形状各有一条 `pipeline library hit: stage composition 0x<组成>, topology type <拓扑>, stages <阶段名>`；本机的运行时拒绝带网格段的管线状态，`cache_cpso_vmesh` 记 `SKIP reason=runtime_refuses_cached_mesh_psos`（见下面的"带网格段的管线状态的运行时限制"） |
| `d3d12probe -cache -second` | 只做载入一半，同样各项 `PASS`，末行 `fail=0`；各子测试各一行 `SKIP reason=second_mode_loads_file_only` |
| `d3d12probe -gts` | 切片 `gts-miss`：`fail=0`；不带库引用、走未命中路径的同一批管线状态建得成 |
| 切片 `gts` 的两次 `-dbt` | 两次 `fail=0`。缓存计数读驱动日志在设备销毁时写的 `shader cache summary: device <指针> lookups=<n> hits=<n> misses=<n> stores=<n>` 一行（格式见[着色器缓存的参考](../shader-cache/reference.md)）。第一次（`-coldcache`）是冷缓存，判三条：`misses` 等于 `stores` 且不为 0；两次的 `lookups` 相同；第一次的 `misses` 多于第二次。第二次每台设备 `hits` 不少于 1，命中的是第一次写下的条目，验证键里的深度范围两位。冷缓存为什么不要求 `misses` 等于 `lookups` 见下面的"冷缓存的计数" |
| 切片 `D12-CACH-CPSO:vmd` 的 `cpso` 步 | 上面 `-cache` 的判据；另加 `cache_lib_vinst` 与 `cache_lib_mdb` 两项各一行 `TEST … PASS`，`cache_lib_mdb` 的 `dbt_occlusion` 形状 `samples=512`、`judged=1`、`mismatch=0`；视图实例化四个形状与补空片元段各按 `pipeline library hit: stage composition 0x8/0x9/0x10 …` 有行（原文按板上实际输出定）；网格的 `0x20` 命中行按 `cache_lib_mdb` 的载入结果分两支：每一行网格形状 `store=0x00000000 load=0x00000000` 对应一条命中行，运行时拒绝（`skip=runtime_refuses_mesh_psos load=0x80070057`）时为 0 条；放大加网格一条命中行的阶段名与 `0x28` 命中行只记录 |
| 切片 `vmd-miss` 的 `x12`、`mesh`、`dbt` 三步 | 各自 `fail=0`：三步不经管线库，确认建管线路径在未命中时不变 |
| 驱动一侧 | 每次 `pfnDestroyDevice` 后没有 `unreleased after teardown` 的非零计数；库对象的条目在销毁时全部释放（`pfnDestroyPipelineLibrary` 的详细行带释放的条目数） |

判不出缓存命中的两种情形，切片 `gts` 判 `INVALID`（缺前提），不判 `FAIL`：

- 读不到缓存计数：两次 `-dbt` 之一的驱动日志里没有 `shader cache summary` 一行，说明设备没有咨询过运行时的着色器缓存。
- 清不掉缓存：`D12P-COLDCACHE` 一行的 `clear_hr` 是失败码。运行时只在开发者模式下接受 `ShaderCacheControl` [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:171]，开发板没开开发者模式时第一次运行可能命中旧条目，冷缓存无从证明；这种情形下要先在开发板上打开开发者模式。

这两种情形由判据文件的 `SkipWhen` 判出，整片只出一行 `SKIP`，同片 `cpso` 一步的判定也不再列出，它的输出仍随证据取回。

冷缓存的计数。汇总行的四个数按 mesa 树 `src/panfrost/d3d12/d3d12_shader_cache.c` 的计法：

- `d3d12_shader_cache_lookup_paired` 每次查询计一次 `lookups`，结果是命中（`hits`）、未命中（`misses`）或查失败三者之一；图形管线状态两段只命中一段时，`d3d12_shader_cache_note_hits_discarded` 把那一次命中移到未命中，两段一起重编。所以 `lookups` 等于 `hits`、`misses` 与查失败之和。
- 未命中的段编译后各存一次（`d3d12_pipeline_gfx.c` 与 `d3d12_pipeline.c` 建管线状态时的存入一段），`d3d12_shader_cache_commit` 在运行时答成功或"同键条目已存在"时都计 `stores`。存入没有失败、也没有被取消时，`misses` 等于 `stores`。
- 运行时把本进程刚存进的条目当场交回：同一次运行里先未命中、存入，再建同一个管线状态时就命中。清空之后的第一次运行因此不是全部未命中。开发板实测第一次 `lookups=34 hits=25 misses=9 stores=9`：按详细档的键摘要行逐条对照，25 次命中里 23 次查的是本次运行先前存入的键；另 2 次是运行时自己在建设备时建的一个顶点段与一个计算段，查询发生在建设备的过程中，早于探针能调用 `ShaderCacheControl`（它要先有设备），命中的是清空前的条目。第二次 `lookups=34 hits=32 misses=2 stores=2`：未命中的正是这两段（第一次清空时删掉了它们，第一次又没有存它们）。

所以冷缓存不判"`misses` 等于 `lookups`"，改判三条：`misses` 等于 `stores` 且不为 0（每次未命中各存一次）；两次 `lookups` 相同（两次建同一组管线状态，查询次数与查的结果无关）；第一次的 `misses` 多于第二次（缓存清掉时，第一次遇到的每个键都未命中，第二次命中这些键；没清掉时两次一样多）。

带网格段的管线状态的运行时限制：

- `StorePipeline` 接受由 `ID3D12Device2::CreatePipelineState` 的流描述建出的、带放大（`AS`）或网格（`MS`）段的管线状态，返回 `S_OK`；随后用同一份流描述 `LoadPipeline` 时，运行时的库按不带这两段的描述比对，返回 `E_INVALIDARG`（`0x80070057`）。序列化之前、从同一个库对象取回也一样，所以不是本驱动的问题：载入从未到达驱动。
- 同一份带视图实例化的图形流（顶点加像素，`vinst_two`）以同样的方式存入、`LoadPipeline` 取回是 `S_OK`，加 `CACHED_PSO` 建第二份也是 `S_OK`；带网格段的这一份加 `CACHED_PSO` 时 `CreatePipelineState` 返回 `E_INVALIDARG`（`CACHED_PSO` 的入口与管线库的库入口是同一套内部机制，见 [platform.md](platform.md)）。`[参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/cd3dx12-pipeline-state-stream2.md:72]` 写明放大与网格两段在 `D3D12_GRAPHICS_PIPELINE_STATE_DESC` 里没有表示。
- 电脑上实测：WARP（`-cache -warp`）与 NVIDIA GeForce RTX 4070 SUPER 上，库往返与 `CACHED_PSO` 两处都是这个结果；Intel UHD Graphics 770 的 `MeshShaderTier` 为 0（网格形状本就跳过），只复核了补空片元段的库往返：store/load 正常，遮挡查询在该适配器上 `samples=0`（与该适配器 `-dbt` 的既有现象相同）。因此带网格段的管线状态经管线库换用在应用层走不到，探针把这两种形状记成 `skip`，`cache_cpso_vmesh` 记 `SKIP`；驱动一侧按段存取网格条目的代码由单测核对（`D12-CACH-PLIB`、`D12-PSO-GPSO`）。
- 判据里网格的 `0x20` 命中行的条数等于载回成功的网格形状行数：运行时放行这两段时两者一起变，判据不用改。

- `CachedPSO` 的探针项核对应用侧的三步与读回；这份数据在驱动一侧走的是同一组库入口，驱动日志里段组成 `0x6` 的命中行有无只记录，不判定。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 未生成驱动包 | 电脑（WARP，x64 与 ARM64 构建各 `BUILD-TESTS PASS … warnings=0`）：`-cache` 新增 `cache_lib_mdb`（网格、放大与补空片元段三份形状）与 `cache_cpso_vmesh`（`vi_mesh` 加 `CACHED_PSO`）。改动前这两项不存在（同一命令的 `RESULT pass=15`，输出里没有这两个名字）。改动后 `-cache -warp`：`cache_lib_mdb` 一行 `TEST cache_lib_mdb PASS`，其 `dbt_occlusion` 形状为 `store=0x00000000 load=0x00000000 judged=1 mismatch=0` 与 `stage=occlusion samples=512 expected=512`；两个网格形状各一行 `skip=runtime_refuses_mesh_psos load=0x80070057`；`cache_cpso_vmesh` 为一行 `blob=0x00000000 bytes=954 create=0x80070057` 与 `TEST cache_cpso_vmesh SKIP a1 reason=runtime_refuses_cached_mesh_psos`；末行 `RESULT pass=16 fail=0 exit=0`。紧接着 `-cache -second -warp` 末行 `RESULT pass=5 fail=0 exit=0`。另在 NVIDIA GeForce RTX 4070 SUPER 上复核：网格两份形状同样 `load=0x80070057`，`cache_cpso_vmesh` 同样 `create=0x80070057`；Intel UHD Graphics 770 的 `MeshShaderTier` 为 0，网格形状跳过，补空片元段的库往返正常。开发板读数待交回后的驱动包 |
| 2026-11-18 | 30.0.1118.228 | 开发板（arm64，两个 GPU 适配器，离屏，`11_0`，2026-11-18）：本模块没有单独的探针项；同一组库入口的 `-cache`、`-cache -second` 判据都满足（见[管线库的验证记录](../pipeline-library/testing.md#验证记录)），`unreleased after teardown` 计数全为 0 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-CACH-CPSO[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_pipeline_library.c`、`mesa:src/panfrost/d3d12/d3d12_pipeline.c`、`mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`mesa:src/panfrost/d3d12/d3d12_shader.c`、`mesa:src/panfrost/d3d12/d3d12_cache_rules.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-cach,d3d12-dxil,d3d12-pso` | `^meson test 退出码 0（` |
| `gts` | 切片 | `D12-CACH-CPSO:gts` | — |
| `gts-miss` | 切片 | `D12-CACH-CPSO:gts-miss` | — |
| `vmd` | 切片 | `D12-CACH-CPSO:vmd` | — |
| `vmd-miss` | 切片 | `D12-CACH-CPSO:vmd-miss` | — |

- 本模块没有只属于自己的代码：`CachedPSO` 与 `GetCachedBlob` 在驱动侧落在管线库的入口与建管线状态、建着色器时读 `LibraryReference` 的几处。`code` 取 [README.md](README.md)"代码位置"表里的这四个实现文件与一个头文件（不含单测）。它们同时是[管线库](../pipeline-library/README.md)（`D12-CACH-PLIB`）、[着色器缓存回调](../shader-cache/README.md)（`D12-CACH-SHC`）与计算、图形管线状态的代码，那些模块改动时本模块的读数同样变旧；本模块的落点就是这几处，不能再细分。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行三个套件：`d3d12-cach` 含 `D12-CACH-PLIB` 与 `D12-CACH-SHC+D12-CACH-PLIB (rules)`，`d3d12-dxil` 含 `D12-DXIL-CPSO`，`d3d12-pso` 含 `D12-PSO-GPSO`，即上面"单测"一表的四个程序；三个套件里别的单测失败时这一项同样不通过。
- 四个切片即"开发板判据"一节的四片，都离屏运行、不需要有人在场。管线库本身的切片 `D12-CACH-PLIB:cache` 写在[管线库的测试](../pipeline-library/testing.md)，不写进本表。
