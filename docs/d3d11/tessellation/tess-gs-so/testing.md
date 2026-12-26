# 细分接几何着色器的测试

本文件写有几何着色器时的单测、探针与本机能核到什么程度。取值见[参考](reference.md)，理由见[设计](design.md)。

## 单元测试

五个目标都在 `src/gallium/drivers/panfrost/`，注册在 `src/gallium/drivers/panfrost/meson.build`（`not with_gallium_panfrost` 避免同名注册两次），套件 `panfrost`。先编 `-Dbuild-tests=true` 的 x64 档再运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d11-tess-x64
```

第六个目标 `d3d10umd_tess_shader`（`src/gallium/frontends/d3d10umd/d3d11/TessShaderPolicy_test.cpp`）注册在 `src/panfrost/lib/kmod/meson.build`，在上面这条默认 x64 档里运行，也在开 gallium panfrost 的着色器单测档里运行。

`pan_tess_cull` 与 `pan_fb_size` 只注册在 `src/gallium/drivers/panfrost/meson.build`，不在 `src/panfrost/lib/kmod/meson.build` 注册：这一档的 `-Dgallium-drivers=` 为空，不进那个目录。这两个目标在开 gallium panfrost（`-Dgallium-drivers=panfrost,softpipe`）且 `-Dbuild-tests=true` 的着色器单测构建目录里运行，命令按目录名给：

```
meson test -C mesa\build\<目录> pan_tess_cull pan_fb_size --print-errorlogs
` | 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `pan_tess_chain_test` 的 `test_gs_input` | 索引数折算成五个字段：三角域级别 4 的 72、四边形域级别 4 的 96、三角域级别 5.4 的 162、点模式 5.4 的 216；同一份 216 按点、线、三角形各读一遍；只剩 1～2 个索引与 0 个索引；补丁拓扑、条带、邻接这些前端不该送的图元 | `prims` 等于索引数 ÷ 每图元顶点数（24、32、54、216、108、72），`vs_count` 恒等于索引数；余数丢掉（73 按三角形是 24 个图元、`vs_count` 仍是 73；5 按线是 2）；0 个索引回真、图元数 0（交给绘制那一遍拒绝）；三类不该进来的图元回假 |
| `pan_tess_chain_test` 的 `test_gs_input_declaration` | 声明与细分输出图元的三对相符与三对不符 | 相等判真；三角形对线、点对三角形、线对点判假（邻接声明因此一律不符） |
| `pan_gs_tess_so_test` 的槽 | 槽数 3；点 0、线 1、三角形 2；其余每个 `mesa_prim` 取值（邻接族、带、扇、多边形、补丁、越界的 0 与 `MESA_PRIM_COUNT`）都回 3 | 越界就整笔不画；映射回来的个数加越界那些恰是全部取值 |
| `pan_gs_tess_so_test` 的系统值与缺位置 | `SV_PrimitiveID`、`SV_RenderTargetArrayIndex`、`SV_ViewportArrayIndex`；不写 `SV_Position` 的域 | 三个系统值逐顶点搬、rast 段各写至少一次；不写位置时每个输出顶点写一个 NaN 位置 |
| `pan_gs_tess_so_test` 的两个整层选择 | 域同时写 `SV_Position`、四个 varying 与两个整层选择，走直通程序的生成与 `nir_lower_io`、`poly_nir_lower_gs` | 输出掩码含 `VARYING_SLOT_LAYER` 与 `VARYING_SLOT_VIEWPORT`；`nir_lower_io` 后两个输出各写每顶点一次；poly 的 rast 段各写至少一次 |
| `pan_gs_tess_so_test` 的三种图元形态 | 点、线、三角形各搭一份域 NIR（`SV_Position` 加探针 `tess_domain_so`／`tess_so` 域输出那四个单分量输出；声明四条、掩码 x、0 号槽、步长 16 B），按驱动同样的次序走直通程序的生成与改写 | 阶段是几何、输入与输出图元都取细分输出的图元、输入输出顶点数等于每图元顶点数、实例数 1、输出掩码、`xfb_info` 的条数与 `buffers_written`、`xfb_stride[0]` 为 4（16 B）、`count_store_output` 为顶点数 ×（四条输出 + 1）、`poly_gs_info` 的图元与每图元索引数、形状不是动态索引、`xfb` 为真、`count_words` 为 0 且没有前缀和、rast 段只把流输出的写改成 `store_global`（条数为顶点数 × 四条输出） |
| `pan_gs_tess_so_test` 的两种声明形状 | 条目数 0（驱动在建对象时就拒）与移到 1 号槽的一组 | 前者直通程序没有 `xfb_info`、`poly` 不见流输出、rast 段没有全局写；后者 `buffers_written` 为 `0x2`、槽 1 的步长 4、槽 0 的步长为 0、rast 段的写与 0 号槽那一组同数 |
| `pan_so_stats_test` 的按流与 CPU 两格 | 探针 `so_stat_stream` 的四条流（各发 4 个点、流 2 的缓冲只容 2 条）；顶点着色器路径写出 4、几何着色器路径 0 号流写出 6 的两处相加 | 流 0、1、3 是 4/4 不溢出；流 2 是 2/4 溢出；CPU 侧两格只加在 0 号流，其它流读到 GPU 那一份；两处相加得 6 |
| `pan_so_stats_test` 的 `tess_so` 截断 | 两个四边形补丁写满 100 条记录的缓冲、按三角形粒度截成 33 个图元、需要 64 个；同一组数按非 0 号流读；把快照往后推 64 个图元再看一段 | 33/64 且溢出；非 0 号流不读 CPU 两格；推过之后 64/64 不溢出 |
| `pan_so_stats_test` 的回绕与空窗 | GPU 侧 32 位三格的回绕（`0xFFFFFFFF` 与 `0x200000000`）、一段查询里没画、只写过 0 个图元 | 差值按 32 位无符号相减得 `0x100000001`；空窗得 0/0 不溢出；写出 0、需要 4 判溢出 |
| `pan_so_stats_test` 的溢出谓词 | 什么都没画、写出追不上需要量、只有几何着色器路径截断（CPU 两格不动）、截断发生在查询开始之前、`gpu_any_overflow` 的 32 位回绕（`0xFFFFFFFE` 到 `0x02`） | 五种情况逐条判；另一种流的截断不影响本流的谓词 |
| `pan_so_stats_test` 的 `DrawAuto` 顶点数 | `tess_so` 的实测（1584 字节、步长 16 折出 99）；目标正好写满（1600 得 100）；顶点缓冲偏移 16（得 98）；已写到的位置越过目标末尾（按末尾算得 100）；不足一个顶点、一个字节也没写、偏移不小于已写到的位置、步长为 0（都回 0）；余数丢掉（1599 得 99）；一条记录 108 字节的顶点结构（7 个）；接近 32 位最大值（`0xFFFFFFF0` ÷ 4 得 `0x3FFFFFFC`） | 十一组逐值 |
| `pan_tess_params_test` 的绕向 | 外壳声明的输出拓扑两种（`TRIANGLE_CW` 与 `TRIANGLE_CCW`，接不接几何着色器同值）连同换算出的 `poly_tess_params::ccw`；声明是点模式与等值线域的两组 | 两种声明依次得 0 与 1，`ccw` 与声明同值；点模式与等值线域即使声明逆时针也只有 0（在点与线段上换索引会改掉次序）。改前的写法在接了几何着色器时一律得 1，开发板上 `tess_gs` 的透传组因此次序相反（见验证记录） |
| `pan_tess_cull_test` 的剪空判据 | 探针那九项的绑定形态：不绑渲染目标（前端在 10_x 上交 8192×8192）、不设视口（按 `pan_fb_batch_size` 与 `pan_fb_clip_range` 计算 `scissor_culls_everything`），另核别的前端交来的 0×0 与"无附件、设了 64×64 视口时不剪空"、声明 0 号槽（`g_tess_so_decl` 四条都在 0 号缓冲）、绑 1 个目标、细分接几何着色器；声明了槽但一个目标都没绑；双流（0 号与 1 号槽）两个都绑 / 缺一个；`rasterizer_discard`；绑 64×64 渲染目标且视口与剪刀都在内（没被剪掉）；视口整张在帧缓冲之外 | 剪空且写得出去 → `PAN_TESS_CULL_RAST`（计算段仍要派发、只有像素没有去处），剪空且写不出去 → `PAN_TESS_CULL_DRAW`（整笔不画），没被剪掉 → `PAN_TESS_CULL_RUN`；一个目标都没绑时 `pan_tess_cull_written_so_slots` 回 0，双流缺 1 号槽时回 0x1（0 号照写）；没有几何着色器（声明位图为 0）时剪空仍整笔不画 |
| `pan_tess_cull_test` 的 `test_so_writer` | 补丁绘制的写入口判据 `pan_tess_so_writer_missing`，按探针的绑定形态在驱动看到的状态上逐个核：几何槽里是声明 4 条的域对象、绑 0 号槽；应用的几何着色器单流 4 条绑 0 号槽、两流 8 条绑 0 与 1 号槽；几何槽为空或对象没有声明而绑着 0、1 号槽或全部四个槽；解绑留下的空目标（gallium 收到 1 个目标、那一格为空）而没有几何着色器；完全不绑流输出；声明了而没绑目标 | 两种流输出形态判执行；没有写入口而绑了目标判拒绝；空目标判执行（按目标个数判的对比用的写法在这一形态上拒绝）；声明了而没绑目标这一条判据放行（没绑目标的槽按已满的缓冲处理）；开发板上驱动看到的状态（几何槽为空、1 个目标）两种写法都拒绝 |
| `TessShaderPolicy_test` 第 9 组（目标 `d3d10umd_tess_shader`） | 空字节码建的只做流输出对象在绘制时的来源 `SoPassthroughFeed`：探针 `tess_domain_so` 一类（声明 4 条、绑着外壳与域）；`-pipe` 的 `ind_so` 与 ANGLE 的变换反馈（不绑外壳与域）；声明 128 条；没绑 `so_only` 对象；声明没有条目；运行时传入 `ds_5_0` 或 `vs_5_0` 字节码的对象；`gs_5_0` 字节码建的对象 | 绑着域着色器 → 以域为来源（几何槽绑"域 + 流输出"），对比用的写法（一律挂到顶点着色器）在这一形态上判顶点着色器；不绑域着色器 → 以顶点着色器为来源；带 `ds_5_0` 或 `vs_5_0` 字节码的对象与空字节码同样按绑定定来源；没绑 `so_only` 对象、声明没有条目与 `gs_5_0` 字节码的对象不挂 |
| `pan_tess_cull_test` 的 `test_stage_side_effects` | 光栅化之前的某一级写外部内存或管线统计查询正在计数（第四个参数为真）：视口在帧缓冲之外（剪空）、`rasterizer_discard`、剪空且带流输出、没剪空；以及三样都没有的剪空 | 前三组 `PAN_TESS_CULL_RAST`（不整笔跳过），没剪空 `PAN_TESS_CULL_RUN`，三样都没有仍 `PAN_TESS_CULL_DRAW`。输入未上板 |
| `pan_tess_cull_test` 的改前对照 | 同一份输入上把改前的两处写法（`!(几何链那一遍 && 计划里的 so_used) && (丢弃 \|\| 剪空)` 与 `!so_used && (丢弃 \|\| 剪空)`）各算一遍 | 开发板那一项的输入上，改前的写法在算数一遍判整笔跳过、在几何链那一遍判派发——两遍分叉，改后两处都是 `PAN_TESS_CULL_RAST`；不带细分的几何着色器那一路在 `so_used` ∈ {0, 0x1, 0xf} × 丢弃 × 剪空共 12 组上，改后的"整笔不画"结论与改前的写法逐组相同 |

编译（`panfrost_compile_one_variant`、`pan_gs_compile_rast` 要上下文）与绘制接线不在单测里执行；`pan_gs_tess_so_test` 在 `TEST_ARCH` 为 10（Mali-G610）的编译器选项上运行，与 d3d10umd 着色器单测同一取值。

## 真实输入

| 输入 | 负载 | 读数 |
|---|---|---|
| 索引数 | 细分器输出绘制参数的实测快照：三角域级别 4、四边形域级别 4、三角域级别 5.4、四边形域级别 5.4 的点模式 | 72、96、162、216（单测按这四个数折算，另加只剩 1～2 个索引与 0 个索引两种边界） |
| `so_stat_stream` | 四个流的几何着色器各发 4 个点，流 2 的缓冲只容 2 条 | 流 0、1、3 写出 4、需要 4；流 2 写出 2、需要 4、截断过一次 |
| `tess_so` | 四边形域、因子 4 的两个补丁写满 100 条记录的缓冲（一条 16 字节），之后 `DrawAuto` 再画进第二个缓冲 | 截断缓冲 99 条（参照设备按输出拓扑的三角形粒度截断）、统计 33/64、`DrawAuto` 99 条且与截断缓冲逐位一致 |
| `tess_gs` | 细分之后接四种几何着色器：透传、放大 ×2、`[instance(2)]`、两个流 | 96 条、192 条、192 条、两个流各 32 条；标记都在声明范围内，两边排序后逐位一致 |
| 写入口判据与流输出来源 | 开发板实测：`vs_5_0` 建的只做流输出对象的前端日志是 `shader code: none`；`fl11probe -tess` 里 `ds_5_0` 建的对象创建成功而 panfrost 没有一行 `built from domain shader bytecode`，`tess_domain_so`、`tess_cull`、`tess_cp` 的补丁绘制以 `stream output targets are bound but no geometry shader with a stream output declaration is` 被拒绝（`3 vertices x 1 instances`）。探针每项以 `SOSetTargets(1, {缓冲})` 绑 0 号槽、结束时以 `SOSetTargets(1, {NULL})` 解绑 | 运行时对两种对象都传入空字节码；开发板上驱动看到的是几何槽为空、0 号槽绑着目标；解绑之后 gallium 收到 1 个空目标，槽位图为 0 |
| 剪空判据的三个输入 | 探针那九项的绑定形态：不绑渲染目标（`OMSetRenderTargets` 传 0 个）、把流输出对象绑在几何着色器槽、域字节码建的那只取 `D3D11_SO_NO_RASTERIZED_STREAM`、一条记录四个分量 16 字节且声明四条全落 0 号缓冲、双流那一组落 0 号与 1 号缓冲 | 不绑附件时前端交该等级的最大渲染目标尺寸、1 层，驱动对无附件的批不做特殊处理，绘制范围是视口与剪刀截到帧缓冲后的范围（`pan_fb_size.h`），光栅化照常进行；声明位图 `0x1`（双流 `0x3`）、绑定位图 `0x1`（双流 `0x3`）；写得出去的位图取声明位图按绑定位图过滤的结果，这两组输入里声明用到的槽都绑着目标，过滤后仍是 `0x1`（双流 `0x3`） |

除"写入口判据与流输出来源"一行取自开发板外，其余读数都在本机 WARP 上读出。panfrost 一侧的整链（算数一遍、两遍之间的读回、几何链的派发、内部直通几何着色器）在这台电脑上一次也没有执行过：`-swdll -tess` 整组记 SKIP（`CreateHullShader hr=0x8007000e`），本机也没有能执行细分的设备，首次执行发生在开发板上。

## 探针

进程里设 `RK_UMD_ALLOW=fl11probe.exe` 与 `RK_UMD_FL11=1`；本机只能对参照设备（`-warp`）验证探针自身。三组与本模块相关的判据：

| 子测试 | 判据 |
|---|---|
| `tess_gs` | 四种几何着色器各与参照比、排序后逐位一致；每组非空；两流那一组的流 0 与流 1 各有记录、写出量在声明之内（多流的输出拓扑必须是点表，不绑渲染目标） |
| `tess_so` | 截断缓冲的条数两边一致（实测 99）；统计 w/n 只打印不判；`DrawAuto` 再画的记录数与截断缓冲逐位一致；流输出目标与顶点输入不能同时绑，写完解绑再 `DrawAuto` |
| `tess_domain_so` | 38 组（四种划分 × 三种域与点模式 × 三个因子），每组两边都出记录且排序后逐位一致；任一组两边都不出记录即判 FAIL 并写明组名 |

## 本机自测

| 项 | 判据 |
|---|---|
| x64 单测 | `meson test` 0 失败，条数不比改动前少 |
| 单测本身 | 末行 `pan_tess_chain_test: all checks passed`、`pan_so_stats_test: all checks passed`、`pan_tess_params_test: all checks passed`、`pan_tess_cull: all passed`；`pan_gs_tess_so_test` 成功时不打印、退出码 0 |
| 开 gallium panfrost 的着色器单测档 | `meson test -C <目录> pan_tess_cull pan_fb_size --print-errorlogs` 两项 OK（这两个目标不在默认 x64 单测档里，见上一节） |
| 写入口判据与流输出来源 | `pan_tess_cull` 的 `test_so_writer` 与 `d3d10umd_tess_shader` 的第 9 组全过；前端改动之后 dwm 着色器重放 59 个 `bin_hash` 与改动前相同、离线编译用例结果与改动前逐字节相同 |
| 公共自测 2（d3d10umd 着色器单测） | 域与外壳经 `poly` 编过 panfrost v10 一路，结果不比改动前少 |
| 公共自测 6（离线编译用例） | 作业清单里的用例逐条通过，结果与改动前逐条相同 |
| ARM64 用户态驱动 | 退出码 0、`FAILED 行：共 0`，改动文件 0 新警告 |
| 不带细分的几何着色器绘制 | 计划入口分成两个（`panfrost_gs_plan_init` 不传输入、`panfrost_gs_plan_init_tess` 传），应用绘制的取值不变：绕过细分的几何着色器绘制行为与改动前一致。剪空的判据抽成四处共用的一份纯函数之后，那一路在 `so_used`（0、`0x1`、`0xf`）× 光栅化丢弃 × 剪空共 12 组上的结论与抽出来之前逐组相同（`pan_tess_cull_test`） |

## 开发板测试

在开发板上按[探针 › 曲面细分](../../validation/probe-tess-gs/README.md)的 `-tess` 组验，进程里设 `RK_UMD_ALLOW=fl11probe.exe`，判 `RESULT … fail=0 skip=0`。判据文件是同目录的 `board-checks.psd1`，切片 `tess`：每个架构的 `fl11probe -tess` 一次，末行 `fail=0 skip=0`，`tess_gs`、`tess_so`、`tess_domain_so` 各自 `PASS`，内核日志没有错误行。缺省档下无需设测试开关：不设开关运行 `-cs -uav -sm5 -pipe -tess` 是 `pass=47 fail=0`，设 `RK_UMD_FL11=1` 单独运行 `-tess` 是 `pass=14 fail=0`（开发板实测，ARM64 与 x64）。与本模块直接相关的是 `tess_gs`、`tess_so`、`tess_domain_so` 三组。以下几处仅能在开发板上核对：

- **补丁绘制的派发行。** `pan_gs_log_draw` 给细分接几何着色器的绘制另计一份限频（前 64 次、之后每 16 次），一次 `-tess` 里几十笔补丁绘制都留下完整一行，行尾还有 `; tessellation input: <读回的索引数> indices read back, <图元数> primitives, instances <实例数>` 与逐槽的 `; stream output slot <b> target <地址> +<偏移> of <长度> bytes, CPU offset <偏移>`。核"记录条数不对"与"记录一条都没写"两类问题时先比这一行：`tess_domain_so`、`tess_cull`、`tess_cp` 三处的六个数与流输出目标的地址、长度、偏移在同一次运行里都可见。
- **空字节码的流输出对象以域为来源。** `tess_domain_so`、`tess_cull`、`tess_cp` 等用 `ds_5_0` 建的对象：前端日志有 `DS+SO variant … created`，panfrost 日志有 `stream output object #N built from domain shader bytecode` 与 `internal passthrough geometry shader #N compiled`，不再出现 `stream output targets are bound but no geometry shader …`；记录条数非 0 且与参照设备相同。
- **解绑留下的空目标。** `tess_stats` 在前面各项以 `SOSetTargets(1, {NULL})` 解绑之后运行，不绑流输出：判 `HSInvocations` 等于补丁数 2。这一项与写入口判据的关系是推断（开发板上这一笔没有任何原因行，而写入口判据的原因行在前面各项已过头 4 次的限频），开发板上按这一读数判定。

- **不绑渲染目标的补丁绘制。** `tess_domain_so`、`tess_cull`、`tess_cp`、`tess_idx`、`tess_inst`、`tess_indirect`、`tess_gs`、`tess_so` 八项与 `tess_primid` 的流输出那一段都不绑渲染目标、把流输出对象绑在几何着色器槽：这类批的帧缓冲是前端交的该等级最大渲染目标尺寸（10_x 上 8192×8192），绘制范围按视口与剪刀截（`pan_fb_size.h`），剪空判据（`pan_tess_cull.h`）要放行计算段并写出流输出。判据是这些项的记录条数非 0 且与参照设备（WARP）相同；`tess_stats`、`tess_raster`、`tess_winding` 三项绑 64×64 的渲染目标，不经过这一条判据。

- **补丁拓扑的 `DrawAuto`。** 探针 `tess_so` 的那笔 `DrawAuto` 是点表：发 `DrawAuto` 之前把拓扑换成点列表，走的是几何着色器那条按字节算顶点数的路。按补丁数折算的那条（顶点数 ÷ 每补丁控制点数）没有设备执行过。核对形状与判据见[设计](design.md)的"流输出的统计、偏移与 `DrawAuto`"。
- **直通程序不生成图元号。** 内部直通几何着色器只搬来源写过的输出：绑着域字节码建的流输出对象、像素着色器又读 `SV_PrimitiveID` 时片元读到未定义值。在开发板上核对的负载与判据见[设计](design.md)的"未接的项"。
- **`TRIANGLE_CW` 加几何着色器的绕向。** 由 `tess_gs` 的透传组覆盖（外壳声明 `triangle_cw`、四份几何着色器都带流输出声明）。绕向取外壳声明的输出拓扑，几何着色器输入的顶点次序与参照设备一致（开发板实测：ARM64 与 x64 的 `tess_gs` 通过，见[验证记录](#验证记录)）。

## 记录一条都没写进目标：已经排除的

`tess_domain_so` 的 38 组与 `tess_cull` 在被测设备上都是 0 条记录，参照设备同参数有记录。下面的汇总行与 trace 写取自当时驱动的流输出写记录（`RK_GS_XFB_TRACE=1`）；这项取数设施已从 D3D 驱动删除，读数保留作为排除的依据。逐处核过、都不是原因：

- **不是没派发。** 两处的 `GS draw` 行都有 `SO draw`、`pre-GS 1 workgroup of 1` 与 `rast VS … instances`，`tessellation input` 的索引数与图元数非 0（`tess_domain_so` 的 `tri/integer/fac-all-1` 是 3 个索引折 1 个图元，与参照的 3 条记录同量）。
- **不是流输出状态没建出来。** 前端 `DS+SO geometry state for SO decl …: created`、panfrost `stream output object #N built from domain shader bytecode: 4 outputs, buffer 0 stride 4 dwords` 与 `internal passthrough geometry shader #N compiled: … stream output` 两处都齐，四处声明逐字段相同。
- **不是目标没绑或长度不对。** 派发行的 `stream output slot 0 target … +0 of 524288 bytes, CPU offset 0`：目标地址、偏移与长度都与探针给的一致（524288 = 32768 条 × 16 字节）。
- **不是判据拒掉。** 进各遍之前的写入口判据（`pan_tess_so_writer_missing`）放行，没有任何 `skipped` 行。
- **不是起始偏移。** 目标偏移 0、偏移槽初值 0。
- **不是 rast 程序里没有流输出。** 包 30.0.1107.944 的着色器转储（`21b-fl11-shaders-arm64.txt`）里，`tess_domain_so` 第一笔的 rast 程序（`TTN225_rast`）的**位置段**（`.pos`）含 4 组各 5 条 trace `store_global`（魔数 `0x58464254`）与 4 条流输出值写；变量段只有 varying 槽的写。位置段的全局 `STORE` 都在产物里。
- **不是 trace 缓冲或阈值。** 汇总行的 `so_used 0x1`、`xfb_verts 0x3`、`xfb_base 0x2f000`、`xfb_size 0x80000`、`slot 0 offset 48` 与 `tess_cp` 同形（`xfb_verts 0x48`、`slot 0 offset 1152`），trace 头的魔数与序号匹配本笔；`xfb_trace_records` 非 0。

这六处排除之后，汇总行 `xfb_verts` 非 0而 `0 records, 0 blocked` 只剩两种：rast 的**位置段没有执行**（IDVS 的位置作业没派发，或换进了别的程序），或者位置段执行了但每次写之前的 `poly_xfb_vertex_copy_in_strip` 都不成立（`id_in_strip` / `strip_length` 是未定义值）。两者都在位置段入口与 `store_global` 之间，`store_global` 本身已确认在产物里。

开发板实测的结论：剪空批的剪刀框是正向框、NaN 因子的补丁被裁掉时，`tess_domain_so` 38 组与 `tess_cull` 的记录与参照设备一致，`tess_primid`、`tess_inst`、`tess_indirect` 的记录也与参照设备一致；ARM64 与 x64 的 `fl11probe -tess` 都是 `pass=14 fail=0`，没有断言（见[验证记录](#验证记录)）。

再次出现 0 条记录或条数与参照不符时，按以下两项取数（都不改缺省行为）：

1. **每补丁因子（`RK_TESS_FACTORS=1`）**：直接补丁绘制的批次交出并完成之后，驱动逐补丁打印 `tcs buffer + 补丁 × 步长` 的前 6 个 float（`outer[0..3]`、`inner[0..1]`）。`tess_cull` 的 4 个补丁里前三个应被 0/-1/NaN 裁掉、第 4 个全 4；`tess_primid`/`tess_inst` 的每个补丁都应是 4（间接补丁绘制不登记）。因子不对时先查外壳与因子常量缓冲，位置段是否被因子裁成 0 也由这一行判。
2. **rast 程序对照**：同一批里取 `tess_domain_so` 与 `tess_cp` 第一笔的 rast 程序地址、`TILER_FLAGS` 与 `VARY_SIZE`（`BIFROST_MESA_DEBUG=shaders`），三者不同时查换程序或派发参数。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.2029 | `fl11probe -tess`（开关开）：`tess_domain_so` 38 组、`tess_cull`、`tess_cp` 6 组都是 0 条记录，补丁绘制以"绑着目标而几何槽里没有含声明的对象"被拒绝（运行时对 `ds_5_0` 建的对象传入空字节码，前端把声明挂到顶点着色器上）；`tess_stats` 的 `HSInvocations` 为 0（参照 2）；第 5 项起被内部拷贝的断言中止，其余 7 项未运行。前端改为以域为来源、写入口判据改为仅计入非空目标之后的包未上板 |
| 2026-11-06 | 开发板，包 30.0.1106.355，`RK_UMD_FL11=1` | `compare_selfcheck`、`device_created`、`tess_stats`、`tess_cp`（6 组外壳、432 条记录）与 `tess_so`（截断与 `DrawAuto`）通过。`tess_domain_so` 38 种组合与 `tess_cull` 都是被测设备 0 条记录（参照设备 3～24576 条），派发行里有 `SO draw`、`rast VS 3 x 1 instances`、{3, 1, 0} 的间接绘制参数，说明绘制落了地而记录没写进目标；`tess_gs` 的透传组报 `record 1 word 3: dut 0x00000002 ref 0x00000001`——本侧把几何着色器输入的第 2、3 个顶点换了位置，改法是绕向取外壳声明的输出拓扑（`pan_tess_params.h`），改后的次序 [推断] 与参照设备一致、还没有在设备上核对；`tess_inst` 与 `tess_indirect` 的四个实例化绘制都写满了流输出缓冲（1023 条 = 341 个图元 × 3，参照 576 条） |
| 2026-11-06 | 开发板，包 30.0.1106.1134，`RK_UMD_FL11=1` | ARM64 与 x64 版 `fl11probe -tess` 都是 `pass=6 fail=8`，没有断言。线程栈核对行不再出现；`tess_gs` 通过；`tess_domain_so` 38 组、`tess_cull` 仍没有流输出记录，绘制日志的索引数、图元数、实例数、流输出目标与 `tess_cp` 同一形式。`tess_domain_so` 的 `tri/integer/fac-all-1` 两边都是 3 条记录的量：被测设备的绘制日志是 3 个索引折 1 个图元（全 1 因子的一层三角形），参照设备是同 3 条记录，即两边给出的几何相同、只有写进目标这一段落空。读数靠 `RK_GS_XFB_TRACE=1` 的汇总行（见本文件的"记录一条都没写进目标"一节）；根因未定位，已排除的五项在那一节 |
| 2026-11-07 | 开发板，包 30.0.1107.944，`RK_UMD_FL11=1`、`RK_GS_XFB_TRACE=1` | ARM64 与 x64 是 `pass=8 fail=6`，没有断言。`tess_domain_so` 38 组与 `tess_cull` 仍是 `0 records, 0 blocked`；汇总行的 `so_used`、`xfb_verts`、`xfb_base`、`xfb_size` 与 `slot 0 offset` 都与 `tess_cp` 同形，偏移槽按写的顶点数推进（`3 → 48`、`72 → 1152`），说明 pre-GS 已执行。着色器转储（`21b`）里这一笔 rast 程序的**位置段**有 4 组各 5 条 trace `store_global` 与 4 条值写，产物这一层因此排除；剩下"位置段没执行"与"in-strip 判据不成立"两种，取数见本节"下一轮上板取数" |
| 2026-11-07 | 开发板，包 30.0.1107.1908，`RK_UMD_FL11=1`、`RK_GS_XFB_TRACE=1` | ARM64 与 x64 是 `pass=8 fail=6`，没有断言。`tess_domain_so` 38 组与 `tess_cull` 仍是 `0 records, 0 blocked`；`tess_primid` 是 `dut 2592 / ref 432` 条记录，`tess_inst` 与 `tess_indirect` 是 `dut 1023 / ref 576`，都与上一轮相同。`RK_TESS_FACTORS=1` 已实现（见"下一轮上板取数"）；这一行读数不包含位置复制与因子读数的改动，0 记录与条数取下一次开发板读数 |
| 2026-11-08 | 开发板，包 30.0.1108.543，`RK_UMD_FL11=1` | `fl11probe -tess` 是 `pass=13 fail=1`，没有断言：`tess_domain_so` 38 组与 `tess_cull` 的记录与参照一致（剪空批的剪刀框不再是反向框，NaN 因子的补丁被裁掉），只剩 `tess_primid` 光栅化像素不符 |
| 2026-11-08 | 开发板，包 30.0.1108.649，`RK_UMD_FL11=1` | ARM64、x64 的 `fl11probe -tess` 都是 `pass=14 fail=0`，断言 0。通过 |
| 2026-12-05 | 开发板，包 30.0.1205.251 | 切片 `D11-TESS-TGSO:tess`：ARM64、x64、x86 的 `fl11probe -tess` 都是 `RESULT pass=14 fail=0 skip=0 exit=0 fl=11_0 ref=WARP`；`tess_gs` 4 种几何着色器、`tess_so` 截断 99/192 条与 `DrawAuto` 重画 99 条、`tess_domain_so` 38 组 205051 条都与 WARP 逐位相同；三个架构的内核日志 E 行 0、页错误与超时恢复 0。外部审查报告的两项修复（细分因子读回持有所在的 BO、剪空时保留光栅化前各级的副作用）在这一包里。通过 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D11-TESS-TGSO:tess` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/drivers/panfrost/pan_tess_chain.h`、`mesa:src/gallium/drivers/panfrost/pan_tess_params.h`、`mesa:src/gallium/drivers/panfrost/pan_tess_cull.h`、`mesa:src/gallium/drivers/panfrost/pan_so_stats.h`、`mesa:src/gallium/drivers/panfrost/pan_gs.h`、`mesa:src/gallium/drivers/panfrost/pan_gs.c`、`mesa:src/gallium/drivers/panfrost/pan_tess.c`、`mesa:src/gallium/drivers/panfrost/pan_cmdstream.c`、`mesa:src/gallium/drivers/panfrost/pan_csf.c`、`mesa:src/gallium/drivers/panfrost/pan_precomp.c`、`mesa:src/gallium/drivers/panfrost/pan_context.c`、`mesa:src/panfrost/compiler/pan_nir_poly.c`、`mesa:src/gallium/frontends/d3d10umd/d3d11/TessShaderPolicy.h`、`mesa:src/gallium/frontends/d3d10umd/Shader.cpp` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites pan-gallium,d3d10umd-d3d11` | `^meson test 退出码 0` |
| `tess` | 切片 | `D11-TESS-TGSO:tess` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的源文件（不含单测）。`pan_context.h` 与 `State.h` 只放声明与缓存字段，是 gallium panfrost 与 D3D10/11 前端的公共头，不写进来。`pan_cmdstream.c`、`pan_csf.c`、`pan_context.c`、`pan_precomp.c`、`pan_tess.c`、`pan_nir_poly.c` 与 `Shader.cpp` 里也有细分的其余小模块、几何着色器与流输出的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行两个套件：`pan-gallium` 含 `pan_tess_chain`、`pan_gs_tess_so`、`pan_tess_params`、`pan_so_stats`，`d3d10umd-d3d11` 含 `d3d10umd_tess_shader`（第 9 组是只做流输出对象的来源）；两个套件里别的单测失败时这一项同样不通过。`pan_tess_cull` 与 `pan_fb_size` 只登记在 `src/gallium/drivers/panfrost/meson.build`，D3D12 档的目录 `gallium-drivers` 为空，没有这两项，按上面"单元测试"一节在开 gallium panfrost 的构建目录里运行。
- `tess` 是判据文件里唯一的切片：每个探针架构的 `fl11probe -tess` 运行一次，离屏，不需要人在场。
