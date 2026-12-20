# 着色器缓存回调的测试

上级：[着色器缓存回调](README.md)。本文件写着色器缓存回调的单元测试、探针与开发板判据。输出行与判定见 [reference.md](reference.md)。

## 单元测试

三个目标，均在 x64 档上运行：

| 目标 | meson 测试名 | 末行原文 | 核对的内容 |
|---|---|---|---|
| `d3d12_cache_rules_test.exe` | `D12-CACH-SHC+D12-CACH-PLIB (rules)` | `d3d12_cache_rules_test: PASS (0 checks failed)` | 键的段与偏移、条目头与配对记录、元数据值、库头、原因码、编译器标识、两段的配对判定、哪些图形管线状态按段存取、深度范围测试两位、格式版本为 6 |
| `d3d12_shader_cache_test.exe` | `D12-CACH-SHC` | `d3d12_shader_cache_test: PASS (0 checks failed)` | 查与存的每一步、九类失败、`DXGI_ERROR_NOT_FOUND` 与 `DXGI_ERROR_ALREADY_EXISTS` 两类正常结果、计数与汇总、两条建管线路径的接入，以及后台排队存入、取消、内联回退、双路径原因后缀与多线程并发存入；`0118` 版的两份值、未用回调与回调表不齐；图形两段的配对（端到端）；深度范围测试进缓存键的端到端（只改 `DepthBoundsTestEnable` 的两次建管线不互相命中）；命中而取不到摘要、图形管线只命中一段时命中移到未命中，`0118` 版上这些放弃的值各调一次未用回调 |
| `d3d12_shader_compile_test.exe` | `D12-DXIL-HOOK` | `RESULT PASS` | PanVK 一侧的序列化与反序列化往返，含截掉 1 字节与空数据的拒绝 |
| `d3d12_gfx_shader_compile_test.exe` | `D12-GSH-COMP` | `RESULT PASS` | 真后端编出的每一对没有其它阶段的顶点段与像素段都经 `gfx_shader_pair_interface` 取接口并判配对；noperspective 与 16 位两类不相容的真实输入 |

`d3d12_asd_test.exe`（`D12-CACH-SHC (asd)`，末行 `d3d12_asd_test: PASS (0 checks failed)`）另测 `d3d12_asd.c`：四段版本号的拼法、ABI 版本等于缓存头格式版本、编译器版本等于 `d3d12_version.h`、族名表按产品号、`pfnShaderCacheGetCaps` 的 `0118` 与 `0114` 两版回答与五类拒绝（`Type` 未知、`DataSize` 错误、`pData` 为空、`pArgs` 为空、设备为空）。

- 另有三个不直接测本模块、但覆盖接入点的目标：`d3d12_ext_features_test.exe`（`D12-LOAD-DDI (ext features)`，扩展特性表的四个函数与着色器缓存一行的全部答复）、`d3d12_device_test.exe`（`D12-LOAD-DEV`，设备销毁路径）、`d3d12_pipeline_test.exe` 与 `d3d12_pipeline_gfx_test.exe`（计算与图形的建管线路径，未启用缓存时行为不变）。
- 目标的末行都是 `d3d12_<目标名>: PASS (0 checks failed)`，`d3d12_shader_compile_test` 与 `d3d12_gfx_shader_compile_test` 是 `RESULT PASS`；退出码非 0 即失败。

## 用例与输入

`d3d12_cache_rules_test`：

| 输入 | 期望 |
|---|---|
| 同一组输入拼两次键；按偏移读回每一段 | 逐字节相同，每段与输入相同 |
| 依次只改 `ShaderCodeHash`、字节码长度、根签名哈希、变体键的一项、填充模式、构建串、dxil-spirv 版本号 | 每次都拼出不同的键 |
| 线框与实心填充：同一对顶点与像素着色器，只改填充模式 | 两段的键都不同（偏移 35 的字节从 0 变 1）；计算键的这一位恒为 0 |
| 深度范围测试与深度写：开发板实测的管线状态（深度范围测试打开、深度写关闭） | 偏移 35 写 `0x40`；深度写改为打开写 `0x60`；`DSVFormat` 为 `UNKNOWN` 与只有深度写为真时都写 0；线框、加宽与两位全真时为 `0xe1`；只差深度范围一位的两份键不等；计算键不带这两位 |
| 写条目头再校验；值后面还有载荷 | 通过 |
| 改魔数、改格式版本、改键长、改键的最后一字节；只给头的一部分；换成另一份键 | 各返回对应的原因码；魔数与版本同时不符时返回魔数那一项 |
| 根签名布局的十五类改动各改一处 | 哈希都不同；空布局记 0 |
| 库头的魔数、版本、构建串、dxil 版本、架构、GPU 号、变体号、保留位、条目数各改一处 | 各返回对应的原因码 |
| 带配对记录写头再读回；不带记录写头；种类写成越界的值；版本字写成 3；头截断；元数据值带记录 | 种类与掩码在偏移 1896 与 1900 小端往返；不带记录时种类 0、掩码 0；种类越界时头校验仍然通过、配对判定回 `BAD_RECORD`；版本 3 按版本不符拒绝；截断按长度拒绝；元数据值同样往返 |
| 配对判定，接口取 `d3d12_gfx_shader_compile_test` 在真后端编出的实值：`gfx_vs_uv_vertexid` 写 `0x00000002`（`VAR1`），`gfx_ps_uv_linear` 与 `gfx_ps_uv_noperspective` 读 `0x00000002`，`VAR1` 两边 32 位，像素段的掩码 `0x0` 与 `0x2` | 同一次编译的一对相容；按缺省像素段固化的顶点段配 noperspective 像素段回 `NOPERSPECTIVE`（`0x0` 对 `0x2`），反过来同样；种类 1 与 0 的顶点段相容；共用槽的一边改成 16 位回 `SLOT_WIDTH`（槽 1、16 对 32）；只有顶点段写的 16 位槽不影响判定；两个槽都不符时报槽号小的；槽 31 在判定之内；没有片元段相容；空参数回 `NO_INPUT`；种类越界回 `BAD_RECORD`；掩码与位宽都不符时报 `NOPERSPECTIVE` |
| `d3d12_cache_pso_stages_cacheable` 的五项（几何段、外壳与域段、流输出、视图实例化、深度范围测试补空片元段）：各单独为真；全假；32 种组合逐一 | 单独为真的五次都回假；全假回真；32 种组合里只有全假回真 |
| 格式版本（编译期断言） | `D3D12_CACHE_FORMAT_VERSION` 为 6，`D3D12_CACHE_LIBRARY_VERSION` 为 3（与条目头的版本独立） |

`d3d12_shader_cache_test`：

| 输入 | 期望 |
|---|---|
| 第一次查同一个键，再存 | 未命中（假运行时按键的字节找不到，回 `DXGI_ERROR_NOT_FOUND`，与开发板实测的 `0x887A0002` 相同）；回调第一次只取长度；键长 1884，预置哈希等于 `ShaderCodeHash`；存入一次，值长 = 1904 + 序列化长度，存下的值逐字节等于"头 + 序列化字节" |
| 再查同一个键 | 命中；两次取值（先长度、后值）；读回的着色器再序列化，字节与第一次相同 |
| 键的六段各改一段 | 六次都未命中，已存的值不变；原键仍命中 |
| 取值回调回 `DXGI_ERROR_NOT_FOUND` | 未命中；`misses` 加一、`lookup_failures` 不变、不写原因行 |
| 取值回调回 `E_FAIL`；两次之间长度变了；值的条目头魔数被改坏；值被截短；存值回调回 `E_FAIL` | 都是未命中；各写一行原因；同一原因只写第一次；计数按类分开 |
| 存值回调回 `DXGI_ERROR_ALREADY_EXISTS`（同键的条目已在缓存里） | 返回成功；`stores` 加一、`store_failures` 不变、不写原因行；已有的条目不动 |
| 同一台设备里先查同一个键回 `DXGI_ERROR_NOT_FOUND`，再存入回 `DXGI_ERROR_ALREADY_EXISTS`（开发板实测的顺序） | 一次 `misses`、一次 `stores`，两侧都不计失败、都不写原因行 |
| 启用 `0118` 版（3）建两次同一计算管线（`case_pipeline_compute_0118`） | 第一次未命中、存两份值（目标代码与元数据各一份）、未用回调调一次；第二次命中、不再存值；两次的序列化字节相同；三个回调收到的对象句柄是建管线状态的运行时句柄 |
| `0118` 版值的四种坏法（`case_pipeline_compute_0118_bad`）：运行时报没有值、目标代码被截断、元数据头被改坏、编译器版本不同 | 都按未命中、仍然编译、写一行带 `shader cache 0118:` 的原因、未用回调调一次且键相同 |
| `0118` 回调表缺未用回调（`case_pipeline_compute_0118_incomplete`） | 缓存按不可用处理，写一行原因，查与存都不调回调 |
| 图形两段的配对（`case_pipeline_gfx_pairing`，真后端，`0021` 与 `0118` 各一遍）：同一份顶点着色器按两个 `ShaderCodeHash` 建成 VS 与 VS2，依次建 (VS, 缺省插值的像素段)、(VS2, noperspective 像素段)、(VS, noperspective 像素段) 两次，再建 (VS, 缺省插值的像素段)；随后改 VS 条目配对记录种类字段的最高字节再建一次 (VS, 缺省插值的像素段)；最后去掉后端表的 `gfx_shader_pair_interface` 再建一次 | 前两份各编一次，缓存里四条条目，两份顶点条目的配对记录都是种类 2，掩码分别为 `0x0` 与 `0x2`；第三份两段都命中、判 `NOPERSPECTIVE`、写一行 `do not pair: NOPERSPECTIVE, noperspective vertex 0x0 pixel 0x2` 并两段重编；建第三份之前把存值预设为 `DXGI_ERROR_ALREADY_EXISTS`，旧条目不被覆盖，第四份同样命中、判不相容并重编，原因行不再重复；最后一份两段命中且相容、不编，交回的顶点段与第一份的字节相同；种类改成越界值（`0021` 版 `0x01000002`，`0118` 版 `0xff000002`）的一次两段都命中、判 `BAD_RECORD`，原因行含 `has pairing kind <十进制> (0x<十六进制>)` 且取值与改后的种类相同，两段重编；去掉接口一项的一次两段都命中、原因行含 `gfx_shader_pair_interface entry missing`，两段重编；这两次的 `hits` 不变、`misses` 加 2、`pair_mismatches` 不变；汇总行含 `pair mismatches=2`。未用回调：`0118` 版判 `NOPERSPECTIVE`、`BAD_RECORD` 与去掉接口的三次各加 2 次（读数 `+2`），键依次是顶点段与像素段的键，`hRTObject` 是本次建管线状态的句柄（`0x5678`）与 `D3D12DDI_HT_PIPELINE_STATE`，`Flags` 都是 `D3D12DDI_SHADER_CACHE_UNUSED_VALUE_FLAG_NONE`；两段相容并换用的一次不加（`+0`）；`0021` 版各次都不加（`+0`，版本 1 没有这项回调） |
| 图形两段命中、配对相容而取不到摘要（`case_pipeline_gfx_summary_unavailable`，真后端，`0021` 与 `0118` 各一遍）：同一份顶点着色器按两个 `ShaderCodeHash` 建成 VS 与 VS_ONLY，先建 (VS, 像素段) 与只有顶点段、没有渲染目标的 (VS_ONLY) 各一次；再把后端表的 `gfx_shader_cache_info` 换成回 `E_FAIL` 的桩，各建一次；最后换回真后端的这一项再建一次 (VS, 像素段) | 前两份各编一次，缓存里三条条目；换桩后 (VS, 像素段) 两段都命中、没有配对不符的原因行、桩调一次、两段重编，计数相对建之前 `lookups` 加 2、`hits` 不变、`misses` 加 2、`pair_mismatches` 不变；(VS_ONLY) 只查顶点段并命中、桩调一次、重编，`lookups` 加 1、`hits` 不变、`misses` 加 1、`pair_mismatches` 不变；换回之后 (VS, 像素段) 两段命中并换用、不编，`hits` 加 2。未用回调（`0118` 版）：换桩后 (VS, 像素段) 加 2 次，键依次是顶点段与像素段的；(VS_ONLY) 加 1 次，键是它的顶点段；换回之后换用的一次不加；句柄、类型与 `Flags` 同上一行；`0021` 版各次都不加 |
| 图形管线只命中一段（`case_pipeline_gfx_one_stage_hit`，真后端，`0021` 与 `0118` 各一遍）：同一组 VS 与像素段先按 1 采样建一次，再按 4 采样建一次（顶点键不变而命中，像素键随采样数改变而未命中） | 第一次编一次、缓存里两条条目；第二次写顶点段命中行、像素段未命中行与一行"只命中一段"的原因，没有配对不符的原因行，两段重编，管线状态两段都在；计数相对第二次建之前 `lookups` 加 2、`hits` 不变、`misses` 加 2、`pair_mismatches` 不变。未用回调（`0118` 版）：第二次加 2 次，第一次的键是像素段的（查缓存时运行时回 `DXGI_ERROR_NOT_FOUND`，查缓存一侧调），第二次的键是命中而被放弃的顶点段的（判定处调）；句柄、类型与 `Flags` 同上；`0021` 版不加 |
| 计算管线命中而取不到摘要（`case_pipeline_compute_summary_unavailable`，`0021` 与 `0118` 各一遍）：同一计算管线先建一次，再把后端表的 `shader_cache_info` 换成回 `E_FAIL` 的桩建一次 | 第二次查询命中、桩调一次、写未命中行而不写命中行、重编；计数相对建之前 `lookups` 加 1、`hits` 不变、`misses` 加 1。未用回调：`0118` 版加 1 次，键是这条计算管线的键，`hRTObject` 是本次建管线状态的句柄（`0x1234`）与 `D3D12DDI_HT_PIPELINE_STATE`，`Flags` 为 `NONE`；`0021` 版不加 |
| 没有启用缓存 | 不调回调、未命中；存也不调回调；两次建管线都编译，行为与接入之前相同 |
| 设备、键或出参为空 | 写一行原因，不调回调 |
| 设备销毁路径 | 在"未释放计数"行与 `d3d12_bgp_finish` 汇总之后写一行缓存汇总（9 项计数，含 `deferred stores=` 与 `pair mismatches=`），只写一次 |
| 同一计算管线建两次（真后端、启用缓存） | 第二次编译入口不进；两份管线状态的键、工作组、共享内存、二进制字节数与序列化字节相同；两份都经后端表绑定并派发 1x1x1 |
| 同一图形管线建两次 | 第二次两个阶段的编译入口都不进，两段字节相同；只把采样数从 1 改成 4 再建：顶点键不变、像素键变，两段重编并写一行"只命中一段"的原因 |
| 只把深度范围测试打开（`case_pipeline_gfx_depth_bounds`，真后端）：同一组顶点与像素着色器、`DSVFormat` 为 `D32_FLOAT`、深度写打开，先建一次，再改 `DepthBoundsTestEnable` 建一次，最后回到第一份描述再建一次 | 第一次两段未命中、编一次、缓存里两条条目；第二次两段的键都不同（偏移 35 从 0 变为 `0x60`）、两段未命中并再编一次、缓存里四条条目；第三次两段都命中、不再编译 |
| 先建实心填充的图形管线，再建同一对着色器的线框填充 | 两段查询都未命中（两段键都不同），两段重编一次，缓存里四条条目；线框的键在偏移 35 记 1；再建一次线框，两段都命中 |
| 只改 alpha 转覆盖、拓扑类型与渲染目标个数 | 两段的键都与改前相同（这几项不改变编出的二进制），第二次两段都命中 |
| 后台排队存入基线与 `RK_D3D12_BGP=0` 回退（`case_bgp_store_switch_baseline`、`case_bgp_store_run_now`） | 开排队时存入返回真且递增 `deferred_stores`，工作项执行后递增 `stores`、存活分配归零；设 `RK_D3D12_BGP=0` 时直接内联同步存盘，`deferred_stores=0`、`stores=1` |
| 后台延迟运行与取消（`case_bgp_store_defer_run`、`case_bgp_store_defer_cancel`、`case_bgp_store_cancel_now`） | 延迟提交时原局部数据先释放，随后由后台线程触发运行完成存入、或触发取消释放拷贝不污染后续管线；同线程即刻取消时回退内联路径同步写入；全路径 `d3d12_shader_cache_live_items_for_test()` 归零 |
| 队列失败、禁用模式、重复键与双路径失败隔离（`case_bgp_store_fail`、`case_bgp_store_disabled_mode`、`case_bgp_store_already_exists`、`case_bgp_store_e_fail`） | 入队返回 `E_FAIL` 或模式设 `DISABLE_BACKGROUND_WORK` 时走同步内联写入；后台返回 `DXGI_ERROR_ALREADY_EXISTS` 计 `stores` 且不写原因；先触发一次内联 `E_FAIL`（`, inline, `）再触发后台 `E_FAIL`（`, on the background thread, `），两行均写出且各自计入 `store_failures` |
| 64 管线 × 20 轮后台线程排队与销毁汇总（`case_bgp_store_thread_64_x20`） | 在假运行时真后台工作线程（`THREAD` 档，不切换模式）下顺序重复 `20` 轮：每轮主线程连续创建 `64` 个不同根签名的计算管线由后台线程并发存入并调用 `d3d12_fake_rt_bgp_drain` 排空，核对 `deferred_stores == 64`、`stores == 64`、`64` 个键互不相同且 `store_failures == 0`，存活块归零且每轮销毁汇总含 `stores=64` 与 `deferred stores=64` |

- 真实输入取自开发板：`ShaderCodeHash` 取开发板实测的一份 16 字节哈希，字节码长度取语料 `cs_empty` 的 888 字节（编出的着色器也取 `cs_empty`）；根签名取 `d3d12_root_signature_test.c` 的典型签名（1_2 版、四个根参数、两个描述符范围、一个静态采样器）；设备标识的几个数取开发板实测的 GPU 号 `0xa8670005`。假运行时对没有的键回 `DXGI_ERROR_NOT_FOUND`（开发板实测 `0x887A0002`），对存值回 `DXGI_ERROR_ALREADY_EXISTS` 的预设用于同键条目已存在的一组。
- 着色器用真的 PanVK 逻辑设备编出（假 kmod 设备上的内部实例、物理设备与逻辑设备），缓存回调用假运行时；用例不伪造键、不伪造序列化字节。
- 组 8～10 的"派发同一输入、读回逐字节相同"在电脑上以两份序列化字节相同与两次派发都录成功为准；真 GPU 的离屏读回比较在探针 `-cache`。

`d3d12_shader_compile_test` 的序列化往返：

| 输入 | 期望 |
|---|---|
| 编一个计算着色器，序列化，再反序列化 | 两步都成功；反序列化的着色器再序列化，字节与第一次相同；序列化字节多于运行时的 80 字节头 |
| 截掉末尾 1 字节再反序列化 | 返回 `VK_ERROR_INCOMPATIBLE_SHADER_BINARY_EXT`，不交出对象 |
| 空数据反序列化 | 返回 `VK_ERROR_INITIALIZATION_FAILED` |
| 设备、着色器或 blob 为空 | 序列化返回 `VK_ERROR_INITIALIZATION_FAILED`；只量长度的定长 blob 返回 `VK_ERROR_OUT_OF_HOST_MEMORY` 且长度不动 |

## 探针

- `d3d12probe -gsh`（`11_0`）建图形与计算管线状态，启用缓存之后同一程序连续运行两次：第二次驱动日志有着色器缓存命中的行，管线建成行带 `, shader cache hit` 后缀。
- `d3d12probe -cache`（`11_0`，离屏）走管线库，间接覆盖同一个值格式：库条目里的序列化字节与着色器缓存同一条路径。
- 探针的步骤与判据见[探针：图形](../../testing/probe-graphics/README.md)（`D12-TEST-PGFX`）的 `-gsh` 与 `-cache` 两节。

## 开发板判据

设 `RK_D3D12_LEVEL=11_0`，离屏运行。

| 项目 | 判据 |
|---|---|
| 同一程序连续运行两次 `d3d12probe -gsh` | 第二次驱动日志有着色器缓存命中的行；翻译与编译次数下降；两次的探针末行相同 |
| 换构建号的驱动包 | 用两个构建号不同的驱动包各运行一次 `-gsh`：编译器标识（mesa 的 `VERSION` 与 dxil-spirv 版本）两个包相同，第二个包第一次是否全部未命中由运行时的缓存是否按驱动版本另存一份决定；未命中的次数记在摘要行的 `misses`，`lookup failures=0`，日志里没有 `hr=0x887a0002` 的原因行 |
| 缓存回调的返回码 | 详细档（`RK_D3D12_VERBOSE=1`）下每次查询与每次存入都有 `… key digest <16 位十六进制>` 一行；查与存两侧的摘要相同即同一个键。摘要行只在详细档写，正常档没有 |
| 摘要行的未命中计数 | 换包后第一次 `-gsh`：摘要行的 `misses` 等于未命中的键数、`lookup failures=0`，日志里没有 `hr=0x887a0002` 的原因行；同一程序第二次仍全部命中 |
| 驱动一侧（9 项汇总与后台排队） | 有过缓存活动的设备，`pfnDestroyDevice` 在 `d3d12_bgp_finish` 之后有 `shader cache summary: device … lookups=… hits=… misses=… stores=… lookup failures=… store failures=… disabled=… deferred stores=… pair mismatches=…`；未命中后存入且未设 `RK_D3D12_BGP=0` 时 `deferred stores=` 非零且与后台完成相符；若存值回调出错，内联路径与后台路径各自写出 `, inline, ` 或 `, on the background thread, `；没有缓存活动的设备没有这一行；两种情形之后都有 `unreleased after teardown` 的零计数行 |
| 回退开关 `RK_D3D12_BGP=0` | 设定 `RK_D3D12_BGP=0` 后建新管线，日志输出 `background processing disabled by RK_D3D12_BGP=0`，销毁汇总中 `deferred stores=0` 而 `stores=` 正常记录同步存盘次数 |
| `-gsh` 回归 | 末行与上一个总包相同 |
| 版本 3 的启停顺序（待核，见 [platform.md](platform.md) 的"未在开发板上核对的项目"） | 详细档下记三个读数：运行时给特性 4 版本表的容量、启用的 `FeatureVersion`（1 或 3）、有没有要表类型 30 与 `pfnShaderCacheGetCaps` 的行。启用 3 时另核：一次取值查询两份长度、存入一次交两份值、命中时元数据的编译器版本与本驱动相同；启用仍是 1 时记下，版本 3 的路径不在板上核对 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.228 | 开发板（arm64，两个 GPU 适配器，离屏，`11_0`，2026-11-18）。同一程序连续两次：第二次 `-gsh` 第一台设备 `lookups=10 hits=10`，后面几台设备也全部命中，两次末行都是 `RESULT pass=24 fail=0 exit=0`；第一次第一台设备 `lookups=10 hits=3 misses=0 stores=7 lookup failures=7`（3 个命中是同一包先运行的几组存下的）。设备销毁后 `unreleased after teardown` 计数全为 0。两处问题记在下面：①未命中时运行时的取值回调回 `DXGI_ERROR_NOT_FOUND`（`0x887a0002`），驱动记成查询失败，`misses` 一直是 0，每次写一行 `d3d12_shader_cache_lookup: the runtime get-value callback failed (hr=0x887a0002) … first call with no buffer: the cache is treated as a miss and the shader is compiled`；②`-draw` 的 `draw_wire`（线框填充）两个适配器都失败，`TEST draw_wire FAIL reason=edges hits=0/0/0 blocks=32,62/17,32/47,32`，它的管线命中了实心填充管线存下的顶点与像素两段（键 `723aaea1addf9e86`、`1aec9479d0c6f09b`），上一包没有缓存时这一项通过 |
| 2026-11-18 | 30.0.1118.242 | 开发板（2026-11-18）。换构建号的判据：装包后第一次 `-gsh`，14 个键（与上一包相同的 14 个，上一包第二次运行时全部命中）每个的第一次查询都未命中，之后的命中都是同一次运行里先存进去的；末行与上一包相同。另见一处待查：像素键 `0ac2b1b6ed28757c` 查询未命中、编译后存入时运行时回 `0x887a0036`（`DXGI_ERROR_ALREADY_EXISTS`），同一台设备里刚存过的计算键 `4b31cccfe9709df7` 再查仍未命中；两个包上都是这样，查询路径待核对 |
| 2026-11-18 | 30.0.1118.1134 | 开发板（2026-11-18）。换包后第一次 `-gsh` 24/0：第一台设备 `lookups=10 hits=0 misses=10 stores=10 lookup failures=0`，各台设备的摘要行都是 `lookup failures=0`，没有 `hr=0x887a0002` 与 `hr=0x887a0036` 的原因行；第二次 `-gsh` 各台设备 `hits` 都等于 `lookups`。`-draw` 连续两次都是 `RESULT pass=38 fail=0 exit=0`，两个线框绘制都通过，第二次各台设备 `lookups=35 hits=35`。`-cache` 22/0、`-cache -second` 10/0，与上一包相同 |
| 2026-11-18 | 30.0.1118.1341 | 开发板（2026-11-18）。扩展特性的答复改由扩展特性登记表给出之后，运行时看到的每一步与上一包相同：两段式查询回答 1 个、第一个是 4，特性 4 回答 1 个版本（1），`Feature=4 Version=1: enabled`，收表类型 10 一行 `stored D3D12DDI_SHADERCACHE_CALLBACKS_0021`。`-cache` 22/0、`-cache -second` 10/0，逐项与上一包相同，第二次两行摘要都是 `hits` 等于 `lookups` |
| 2026-12-07 | 30.0.1207.147 | 开发板切片 `D12-INTG-ENBL:default-on`：`-draw` `RESULT pass=40 fail=0 exit=0 skip=2`，两个适配器 `TEST draw_wire PASS`。此前记在着色器缓存上的两个 `draw_wire` 失败没有再出现 |
