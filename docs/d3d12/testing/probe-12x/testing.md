# 探针：12_x 的测试

本文件写 `-sm6`、`-ebar`、`-tile`（含 `-tier2`）、`-rtas` 与 `-rq` 在电脑上的自测命令与 WARP 上的结果、开发板上的判据与验证记录。子测试与输出行见 [README.md](README.md)。光线追踪两组的判据与设计另见[光线追踪的测试](../../advanced/raytracing/testing.md)。

## 电脑上的自测

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell）。

1. 编译两个架构（`-Only` 仅编译探针，`-Src` 提供 mesa 源目录，仅取其中的 `include\`）：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d12probe -Src <mesa 源目录>
   ```

   结果：末行分别是 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` 与 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64`。编译以 `/W4 /WX` 进行，任何警告都是失败。
2. 改了 `hlsl\sm6_*.hlsl`、`hlsl\sm60_*.hlsl`、`hlsl\sm61_*.hlsl`、`hlsl\sm66_*.hlsl`、`hlsl\sm67_*.hlsl`、`hlsl\sm68_*.hlsl`、`hlsl\bt3_*.hlsl`、`hlsl\sm69_*.hlsl` 或 `gen-pso-dxil.ps1` 时，在 `mesa\tests\d3d12probe\` 下重新生成着色器：

   ```
   pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -Dxc69 "C:\VulkanSDK\1.4.363.0\Bin\dxc.exe" -HlslDir hlsl -Set sm6
   ```

   6.9 的两份只能用 `-Dxc69` 指定的 Vulkan SDK dxc `1.9.0.5512`；缺这个参数时跳过这两份并保留已生成的内容。

3. 在 WARP 上运行：

   ```
   mesa\tests\out\x64\d3d12probe.exe -sm6 -warp
   ```

WARP 上的结果（`Microsoft Basic Render Driver`）：

```
D12P-SM6 a1 highest=6_8 wave_ops=1 lanes=4..4 native16=1 binding_tier=3 int64_atomic_groupshared=1 int64_atomic_typed=1 adv_tex=1 writeable_msaa=1 cmp_grad_bias=1 bary=1 ext_cmd_info=1 sm_hr=0x00000000 opt0_hr=0x00000000 opt1_hr=0x00000000 opt4_hr=0x00000000 opt9_hr=0x00000000 opt14_hr=0x00000000 opt21_hr=0x00000000
TEST sm6_wave_match PASS
TEST sm6_wave_multiprefix PASS
TEST sm6_fp16     PASS
TEST sm6_denorm   PASS
TEST sm6_dot4add  PASS
TEST sm6_int64_atomic PASS
TEST sm6_wavesize16 SKIP reason=wave_size need=16 lanes=4..4
TEST sm66_deriv_1d PASS
TEST sm66_deriv_2d PASS
TEST sm66_calc_lod PASS
TEST sm66_pack    PASS
TEST sm66_helper_cs PASS
TEST sm66_int64_heap PASS
TEST sm67_quad_vote PASS
TEST sm67_helper_ps PASS
TEST sm67_cmp_level PASS
TEST sm67_raw_gather PASS
TEST sm67_prog_offset PASS
TEST sm67_int_sample PASS
TEST sm67_msaa_uav PASS
TEST sm68_cmp     PASS
TEST sm68_start_vertex PASS
TEST sm61_bary PASS
TEST sm61_attr_at_vertex PASS
TEST sm61_bary_strip PASS
TEST sm68_cmp_sampler_bias PASS
TEST sm67_raw_gather64 PASS
TEST sm67_msaa_uav_rect PASS
TEST bt3_unpopulated PASS
TEST bt3_heap_srv_uav PASS
TEST bt3_heap_sampler PASS
TEST sm69_isspecial_f16 SKIP reason=shader_model need=6_9 have=6_8
TEST sm69_long_vector8 SKIP reason=shader_model need=6_9 have=6_8
TEST sm66_typed_i64_tex PASS
TEST sm66_typed_i64_buf PASS
TEST sm66_typed_i64_cmpxchg PASS
TEST sm60_wave_vs PASS
TEST sm60_wave_ds PASS
TEST sm60_wave_gs PASS
RESULT pass=30 fail=0 exit=0
```

- 上面仅列首行、`TEST` 行与末行，明细行省略。
- WARP 报告 6.8、`binding_tier=3` 与 `bary=1`，6.2～6.8 的档位都够；它的波宽区间是 4..4，不含 16，`sm6_wavesize16` 按区间输出 `SKIP`；6.9 的两项按档位输出 `SKIP`。
- 六项新增项在 WARP 上全部 `PASS`：`sm61_bary`、`sm61_attr_at_vertex`、`sm61_bary_strip`、`sm68_cmp_sampler_bias`、`sm67_raw_gather64`、`sm67_msaa_uav_rect`。
- 三项 `bt3_*` 在 WARP 上运行并 `PASS`：含留空堆项的表仍然设上、着色器不访问这些项，结果与期望相同；堆里的 SRV 与 UAV、纹理与采样器都按堆的下标取到。
- WARP 上 `sm6_denorm` 两份着色器的双字 4 分别是 `0x00000000` 与 `0x00000001`，双字 5 都是 `0x00000001`，与期望相同。
- WARP 报 `int64_atomic_typed=1`，`sm66_typed_i64_*` 三项运行并 `PASS`，三行结果明细都是 `first_diff=16`，比较交换一项另有 `first_ret_diff=16`；纹理两项的 `row_pitch=256`。
- 不带 `-warp` 在本机硬件适配器上运行时：NVIDIA GeForce RTX 4070 SUPER（本机一块卡，DXGI 列出 LUID 不同的三个适配器条目）的三个条目均报 `int64_atomic_typed=1`，三项 `PASS`；Intel(R) UHD Graphics 770 报 `int64_atomic_typed=0`，三项都是 `SKIP reason=cap field=AtomicInt64OnTypedResourceSupported value=0`。
- `sm60_wave_*` 三项在 WARP 上 `PASS`，分组明细：`sm60_wave_vs` 与 `sm60_wave_gs` 都是 `groups=4 waves=0:4,4:4,8:4,12:4`，`sm60_wave_ds` 是 `groups=5 waves=1:3,4:3,7:3,10:3,13:3`（每个补丁一个波，`f` 不是组内最小的 `v`）。
- 不带 `-warp` 在本机硬件适配器上运行时，`sm60_wave_*` 三项在全部四个条目上 `PASS`：NVIDIA GeForce RTX 4070 SUPER 的三个条目（`lanes=32..32`）顶点与几何都是一个 16 个调用的波，域是一个 15 个调用的波、`f` 为 2；Intel(R) UHD Graphics 770（`lanes=16..16`）顶点 `waves=0:8,1:8`、几何 `waves=0:8,8:8`、域 `waves=1:6,7:6,13:3`。

4. 在 WARP 上打开 D3D12 调试层再运行一次：

   ```
   mesa\tests\out\x64\d3d12probe.exe -sm6 -warp -debuglayer
   ```

   结果：第二行是 `D12P-DBG debug_layer=on hr=0x00000000`，此后没有其它 `D12P-DBG` 行；`TEST` 行与末行和第 3 步相同。调试层的消息在每个子测试结束时逐条打成 `D12P-DBG <严重级> <消息号> <正文>`，严重级 1 是错误、2 是警告。下表是调试层对本组几项容易写错之处报的消息，以及本组为此采用的写法：

   | 消息号 | 涉及的子测试 | 报出的条件 | 本组的写法 |
   |---|---|---|---|
   | 646（错误） | `bt3_unpopulated` | 静态描述符范围里有未初始化的项 | 两个范围标 `DESCRIPTORS_VOLATILE`，见 [README.md](README.md) |
   | 1419（错误） | `bt3_heap_srv_uav`、`bt3_heap_sampler` | 带直接索引标志的根签名先于 `SetDescriptorHeaps` 设上 | 所有计算项先设堆、再设根签名 |
   | 680、820（警告） | `sm67_helper_ps`、`sm68_start_vertex` | 深度测试开着而 `DSVFormat` 为 `UNKNOWN`；渲染目标建资源时没给清除值 | 深度测试关闭；建渲染目标时给与清屏相同的清除值 |

## 电脑上的自测（-ebar）

编译与第 1 步相同（`-Only d3d12probe`）；改动了 `hlsl\ebar_*.hlsl` 或 `gen-pso-dxil.ps1` 时，另用 `-Set ebar` 重新生成一套着色器：

```
pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set ebar
```

在 WARP 上运行：

```
mesa\tests\out\x64\d3d12probe.exe -ebar -warp
```

WARP 上的结果（`Microsoft Basic Render Driver`）：七项全部 `PASS`，首行是 `D12P-EBAR a1 enhanced_barriers=1`（行内另有 `options12_hr`、`list7`、`device10` 三个字段），末行是 `RESULT pass=7 fail=0 exit=0`。

| 判定行 | 详情字段 |
|---|---|
| `D12P-EBAR a1 test=buffer_uav_to_srv PASS` | `elements=1024` |
| `D12P-EBAR a1 test=global_uav PASS` | `elements=1024 dispatch=2` |
| `D12P-EBAR a1 test=texture_rt_to_srv PASS` | `pixels=4096 elements=4096` |
| `D12P-EBAR a1 test=subresource_range PASS` | `judged=1024 mip=2` 与回读缓冲的 `footprint` 字节数 |
| `D12P-EBAR a1 test=aliased_discard PASS` | `judged=4096 heap_tier=2` |
| `D12P-EBAR a1 test=aliased_discard_compute PASS` | `bytes=16384 nonzero=16332 heap_tier=2` |
| `D12P-EBAR a1 test=aliased_discard_copy PASS` | `bytes=16384 nonzero=16332 heap_tier=2` |

- 明细行省略；`subresource_range` 的 `footprint` 字节数随回读缓冲的分配取整变化，不写固定值。
- WARP 报告增强屏障；原有五项都走直接列表（`aliased_discard` 含 `DISCARD`），两个新项分别走计算与复制列表。新项把整张 `D32_FLOAT` 深度模板纹理读回，`bytes` 为 16384，`nonzero` 只打印、不判定；本次两项的非零字节数都是 16332。
- 复制项的纹理 A 与堆在所有适配器上都分别使用 `ALLOW_RENDER_TARGET` 与 `ALLOW_ONLY_RT_DS_TEXTURES`；运行时拒绝只设 `DENY_BUFFERS` 的堆。
- 同一程序 `-draw -warp` 的末行仍是 `RESULT pass=20 fail=0 exit=0`，`-ebar` 的接入不改其它组的计数。

## 电脑上的自测（-tile）

编译与第 1 步相同（`-Only d3d12probe`）；改动了 `hlsl\tile_*.hlsl` 或 `gen-pso-dxil.ps1` 时，另用 `-Set tile` 重新生成三份层级 2 的着色器：

```
pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set tile
```

在 WARP 上运行基本十五项：

```
mesa\tests\out\x64\d3d12probe.exe -tile -warp
```

结果：末行 `RESULT pass=15 fail=0 exit=0`。`tile_queued_wait` 的输出行为 `guard_fired=0 rb1=ok rb2=ok rb3=ok`，`tile_queued_pending` 的输出行为 `guard_fired=0`；两项的 `calls_ms` 在 WARP 上为 0。

在 WARP 上运行基本十五项与层级 2 的六项：

```
mesa\tests\out\x64\d3d12probe.exe -tile -tier2 -warp
```

结果：末行 `RESULT pass=21 fail=0 exit=0`。`tier2_copy_dst_null` 的输出行为 `null_tile=ok`。

- WARP 回答 `tier=3`，层级 2 的六项都执行。
- WARP 对小 mip 回答 `packed_mips=0`：探针只核对标准级与块形状与按规则算出的期望值相同，打包项完整打印、不判。
- 只给 `-tier2` 而不带 `-tile` 时按参数错误处理，退出码 2。
- `-mem -warp`、`-tex -warp` 的末行不因 `-tile` 的接入改变。

## 电脑上的自测（-rtas）

编译与第 1 步相同（`-Only d3d12probe`），不需要重新生成着色器。在 WARP 上运行：

```
mesa\tests\out\x64\d3d12probe.exe -rtas -warp
```

结果：首行 `D12P-RTAS a1 test=rtas_caps tier=11 max_sm=0x68`，六项子测试全部 `PASS`，末行 `RESULT pass=10 fail=0 exit=0`。WARP 报层级 1.1，正是这一组要的层级。`rtas_vis` 在 WARP 上只判规范层面，逐份写出 WARP 报的解码大小与期望值 192、88、264 作对照（WARP 有自己的解码格式）。

层级为 0 的路径另用 `-force` 取：

```
mesa\tests\out\x64\d3d12probe.exe -rtas -force
```

## 电脑上的自测（-rq）

改动了 `hlsl/rq_*.hlsl` 或 `gen-pso-dxil.ps1` 时，另用 `-Set rq` 重新生成一套着色器：

```
pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set rq
```

在 WARP 上运行：

```
mesa\tests\out\x64\d3d12probe.exe -rq -warp
```

结果：首行 `D12P-RQ a1 test=rq_caps tier=11 max_sm=0x68`，十四项子测试全部 `PASS`，末行 `RESULT pass=18 fail=0 exit=0`。九遍光线的分组计数与整数校验和取自同一份按规则算出的期望值，三份副本的结果与原件相同。

- WARP 上一个工作组里同时有 256 个线程做光线查询时，同一条光线的结果可能随派发变化；探针按一个线程一个工作组派发，避开这一情形。
- `-mem -warp`、`-compute -warp` 的末行不因 `-rtas` 与 `-rq` 的接入改变。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`。
2. 核对首行：`highest=6_8`、`bary=1`，并含 `binding_tier=2`；`wave_ops`、`lanes`、`native16` 与各项 `*_hr` 按开发板当时的回答读。
3. 核对 `TEST` 行：6.2～6.8 的各项 `PASS`，其中 `sm6_int64_atomic` 与 `sm6_wavesize16` 随最高档升到 6.8 改为运行并 `PASS`；`sm61_bary`、`sm61_attr_at_vertex`、`sm61_bary_strip`、`sm68_cmp_sampler_bias`、`sm67_raw_gather64`、`sm67_msaa_uav_rect` 六项按能力位运行并 `PASS`（`sm68_cmp_sampler_bias` 恰为"不含偏置"的一组读数时按缺陷处理）；`bt3_unpopulated`、`bt3_heap_srv_uav`、`bt3_heap_sampler` 三项 `SKIP reason=binding_tier tier=2`；`sm69_isspecial_f16`、`sm69_long_vector8` 两项 `SKIP reason=shader_model need=6_9 have=6_8`；6.7、6.8 的其余纹理项按能力位另打跳过。
4. 核对 `sm66_typed_i64_tex`、`sm66_typed_i64_buf`、`sm66_typed_i64_cmpxchg` 三项：首行 `int64_atomic_typed=1` 时三项都 `PASS`，各自的结果明细 `first_diff=16`，比较交换一项另有 `first_ret_diff=16`；首行 `int64_atomic_typed=0` 时三项都是 `SKIP reason=cap field=AtomicInt64OnTypedResourceSupported value=0`。期望值见 [README.md](README.md) 的"类型化资源 64 位原子的输入与期望"。`FAIL` 行写第一处不符的下标与十六进制的实测值、期望值：0 行（下标 0～3）高 32 位少了进位时，说明 64 位加法被拆成了两路 32 位。
5. 核对 `sm60_wave_vs`、`sm60_wave_ds`、`sm60_wave_gs` 三项：首行 `wave_ops=1` 时三项都 `PASS`；分组明细行的 `waves` 记录开发板上的通道组成，不作判据。判据与规则见 [README.md](README.md) 的"各图形阶段波操作的输出与判据"。`FAIL` 行的 `check=position` 或 `check=uav` 说明算位置的一段、算 varying 的一段与写 UAV 的一段看到的通道组成不同；`check=count_range` 或 `check=count_vs_group` 说明波里多出了不存在的调用。
6. 核对同一次运行的驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`：1004 的回答行含 `AtomicInt64OnTypedResource=TRUE`，建设备没有以 `0x887A0020` 失败；没有 `uses subgroup operations whose result depends on the lane layout` 一行。前者对应首行的 `int64_atomic_typed=1`；后者出现时，顶点或域着色器没有改在计算上执行（几何开关被关掉，或不是第 10 代），`sm60_wave_vs` 与 `sm60_wave_ds` 的结果没有保证。日志行的含义见[着色器模型 6.x 编译缺口的参考](../../../umd-common/shader-compiler/sm6-gaps/reference.md)。
7. 核对末行 `fail=0`；`pass` 的数量以上板实际输出为准（合并前两条分支各自在电脑上的 WARP 读数都是 `RESULT pass=30 fail=0 exit=0`，合并后的 WARP 读数未测；开发板的跳过项与 WARP 不同）。以上为本包并入后的期望，不是已上板实测。

- 当 `sm6_denorm` 不通过时，着色器模型 6.2 一级不检查 `denormBehaviorIndependence` 的前提不成立，判定要改回 vkd3d-proton 的条件，本驱动将报告 6.1。处理见[着色器模型报告的测试](../../sm6/sm-caps/testing.md)。
- 驱动日志里与本组有关的行（着色器模型的原因行、建成行、1004 的原因行）见[着色器模型报告的测试](../../sm6/sm-caps/testing.md)的"开发板上的检查"。

## 电脑上的自测（-rtp）

改动了 `hlsl/rtp_lib.hlsl` 或 `gen-pso-dxil.ps1` 时，另用 `-Set rtp` 与 `-Set rtp11` 各重新生成一份 DXIL 库的容器（同一份源码，后者按 `lib_6_5` 加 `-DRTP_TIER11=1` 编出层级 1.1 的那一份）：

```
pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set rtp
```

```
pwsh -NoProfile -File gen-pso-dxil.ps1 -Dxc "C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe" -HlslDir hlsl -Set rtp11
```

在 WARP 上运行：

```
mesa\tests\out\x64\d3d12probe.exe -rtp -warp
```

结果：首行 `D12P-RTP a1 test=rtp_caps tier=11 max_sm=0x68`，三十一项子测试全部 `PASS`，末行 `RESULT pass=34 fail=0 exit=0`。WARP 报层级 1.1，`rtp_E`、`rtp_F` 与十三项层级 1.1 因此都不跳过；`rtp_add` 的当前栈大小一项在软件适配器上不判，明细行写 `stack_check=warp-skip`。

- 九遍、六个变体与十三项层级 1.1 的分组计数与整数校验和取自按规则算出的期望值，与 `-rq`、`-rtas` 的九遍共用同一份场景。
- `-mem -warp`、`-compute -warp` 与 `-rq -warp` 的末行不因 `-rtp` 的接入改变。

## 开发板上的检查（-ebar）

驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。

1. 以 `11_0` 等级和详细日志运行 `$env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_VERBOSE='1'; .\d3d12probe.exe -ebar`。每个 GPU 适配器首行 `enhanced_barriers=1`，七项 `PASS`，两个适配器的末行 `RESULT pass=14 fail=0 exit=0`。`aliased_discard` 保持 `PASS judged=4096 heap_tier=2`；两个新项的 `stage=run` 都是 `removed=0x00000000`，判定行都是 `nonzero=0`。
2. 核对同一次运行的驱动日志：两个新项的纹理 B 建成行都是 `format 40 (PIPE_FORMAT_Z32_FLOAT), layout afbc`。不是 `afbc` 时记“未覆盖”，这一项不判。
3. 两个新项各至少一行 `zeroed through VkBuffer`；没有含 `does not initialize compression metadata`、`the AFBC header is not zeroed`、`backend cmd_fill_buffer returned`、`around the AFBC header fills` 的行。
4. 核对堆：`aliased_discard_copy` 记下堆建成行的 `Flags`（`ALLOW_ONLY_RT_DS_TEXTURES` 换成的 DDI 标志），同一堆有 `d3d12_heap_whole_buffer: heap ... created over the whole heap`；`aliased_discard_compute` 的堆建成行 `Flags=0x00000026`，同一堆有 `VkBuffer ... covers the whole heap`。
5. 记录 `aliased_discard_copy` 放置纹理时 `pfnCreateHeapAndResource: args:` 一行的 `hRTHeap`、堆描述与资源描述。
6. 原有五项与改动前一致；直接列表的丢弃路径未改，不另执行直接列表回归。

## 开发板上的检查（-tile）

全部离屏，没有可见画面。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。两个架构各运行一遍。

1. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -tile`。结果：末行 `RESULT pass=<n> fail=0`；`tile_caps` 的 `tier` 与驱动日志 `pfnGetCaps: Type=1006 TiledResourcesTier=` 一行的回答相同；`tile_create_*` 各项的块形状与各级的块数、起始块号与 [README.md](README.md) 的子测试表相同。
2. 同一次运行：`tile_queued_wait`、`tile_queued_pending` 每个适配器 `PASS`，输出行 `guard_fired=0`，`tile_queued_wait` 另有 `rb1=ok rb2=ok rb3=ok`；`calls_ms` 只记。驱动日志里没有 `page table update could not wait`、`falling back to immediate mappings` 两种行。`guard_fired=1` 说明驱动在块映射、映射拷贝或执行待做绑定的入口里等到了队列上的应用栅栏。
3. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -tile -tier2`。结果：层级为 2 时六项 `tier2_*` 全部 `PASS`；为 1 时六项输出 `SKIP reason=tier`，驱动日志的 1006 回答行写出层级 2 不满足的条件。
4. 运行 `$env:RK_D3D12_TILED_TIER='0'; .\d3d12probe.exe -tile`。结果：除 `tile_caps` 外整组 `SKIP reason=tier`；`-mem`、`-tex`、`-draw` 的末行与上一包相同。
5. 前后各取一次内核日志增量：页错误 0、超时恢复 0、`E` 级 0。

各子测试与驱动日志的对照见[保留资源的测试](../../tiled/reserved/testing.md)、[块映射的测试](../../tiled/tile-mappings/testing.md)、[块拷贝的测试](../../tiled/copy-tiles/testing.md)与[层级 2 语义的测试](../../tiled/tier2/testing.md)的"开发板上的检查"。

## 开发板上的检查（-rtas、-rq 与 -rtp）

全部离屏，没有可见画面。两个架构各运行一遍，驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。光线追踪层级没有开关：不设任何光追开关时 1006 回答层级 1.2，`RK_VK_RT` 不是 `0` 时 PanVK 报告光追扩展（缺省即打开）。

x64 探针在开发板上转译运行，建管线状态与状态对象都比 arm64 慢得多，整组用时随之变长。`-rq` 与 `-rtp` 的看门狗按步计时（每开始一个子测试或一步重新计时，见 [README.md](README.md) 的两个子命令表），整组用时长不算失败；出现 `WATCHDOG` 行才表示其中一步超过限时没有进展，行里的 `test=`、`step=` 与 `elapsed_ms=` 是那一步的名字与用时。

1. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_VERBOSE='1'; .\d3d12probe.exe -rtas`。两个适配器首行都是 `tier=11`，六项子测试都 `PASS`，末行 `RESULT pass=17 fail=0 exit=0`（3 项框架检查加每个适配器的 1 项能力项与 6 项子测试：3+2×(1+6)）。
2. 核对预建信息与四个大小：`rtas_prebuild` 的三个大小非 0，结果大小与[光线追踪的设计](../../advanced/raytracing/design.md)的布局算式相同；`rtas_build` 的压缩后大小不大于结果大小。
3. 核对构建后信息与拷贝：`rtas_postbuild` 的序列化指针个数顶层为 4、底层为 0；`rtas_copy` 的序列化头总大小等于构建后信息报告的序列化大小，驱动匹配标识对读回的头回兼容。
4. 核对 `rtas_vis`：三份结构与顶层结构的压缩副本各一行明细，解码大小分别是 `blas0` 192、`blas1` 88、`tlas` 264（压缩副本与顶层结构同值）；规范层面与逐字节两层都 `PASS`，判据见 [README.md](README.md) 的 `-rtas` 子测试表。
5. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -rq`。两个适配器首行都是 `tier=11`，十四项子测试都 `PASS`，末行 `RESULT pass=33 fail=0 exit=0`（3+2×(1+14)）。九遍光线的分组计数与整数校验和与期望值相同。
6. 核对驱动日志：有 `cs_6_5`、`ps_6_5`、`vs_6_5` 的管线状态行；有 `pfnBuildRaytracingAccelerationStructure` 的入参行与 `pfnCopyRaytracingAccelerationStructure`、`pfnEmitRaytracingAccelerationStructurePostbuildInfo` 的行；没有 `raytracing is not supported` 与 `is not implemented` 的原因行；`removed=0x00000000`。
7. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_VERBOSE='1'; .\d3d12probe.exe -rtp`。两个适配器首行都是 `tier=11`，三十一项子测试都 `PASS`，末行 `RESULT pass=65 fail=0 exit=0`（3+2×31：1 项能力、2 项属性、九遍、6 个变体与十三项层级 1.1）。
8. 核对 `rtp_so` 与 `rtp_stack` 的明细行：七个标识两两不同、都不全为 0；`GetPipelineStackSize` 等于按公式由九个读数计算出的缺省值；`SetPipelineStackSize(4096)` 之后读回 4096。
9. 核对十三项层级 1.1：`rtp_gi_A` 与 `rtp_gi_mul0` 都 `PASS`，后者几何号乘数取 0，底层结构 0 的两份几何都落到 HG0；`rtp_cfg1_none`、`rtp_cfg1_tri`、`rtp_cfg1_proc` 的记录分别与 `rtp_A`、`rtp_F`、`rtp_E` 三遍相同；`rtp_cfg1_both` 为 `PASS`（两个跳过标志互斥，建对象被拒）；`rtp_add` 与 `rtp_add_orphan` 都 `PASS`（追加出来的对象的当前栈大小一项在软件适配器上不判）；`rtp_ei_A`、`rtp_ei_partial`、`rtp_ei_zero`、`rtp_ei_count`、`rtp_ei_state` 五项都 `PASS`。
10. 核对驱动日志：有 `pfnCreateStateObject` 的建立行，设了详细开关时另有 `pfnSetPipelineState1`、`pfnDispatchRays` 与 `pfnExecuteIndirect` 的派发行；没有 `ddi stub:` 开头且成员名是七个状态对象入口、两个命令列表入口或 `pfnAddToStateObject`、`pfnCalcPrivateAddToStateObjectSize` 的行；没有 `state object ... rejected` 的原因行（`rtp_cfg1_both` 的 0x300 除外）。
11. 核对追加与管线配置 1 的关键行：`pfnAddToStateObject` 有 `created input: parent <对象>` 与 `created: parent <对象>, inherited exports 6, new exports 6, …` 两种行；管线配置 1 的三个状态对象的转储行写出第 4 字节起的双字 0、0x100、0x200；`rtp_cfg1_both` 的 0x300 由运行时交给驱动时有一行写出它的拒绝原因，运行时先拒绝时没有这一行，记录是哪一种；`DispatchRays` 的命令签名建成行是 `byte stride 104`，没有拒绝行。建立输入的转储原样取回，作为状态对象单测的输入。
12. 设 `$env:RK_VK_RT='0'` 再运行一次 `-rtp`：层级为 0，整组记 `SKIP reason=raytracing_tier_0`，末行 `RESULT pass=5 fail=0 exit=0`；驱动日志的 1006 回答 0 的原因行写出 `RK_VK_RT` 的取值。层级为 0 时 `-rtas` 与 `-rq` 的行为另用 `-force` 取：运行时拒绝加速结构状态的缓冲，探针把每一步的返回值打进判定行，这些失败是层级为 0 的预期行为，不是驱动失败。
13. 前后各取一次内核日志增量：页错误 0、超时恢复 0、`E` 级 0。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.228 | 开发板（arm64，两个 GPU 适配器，`RK_D3D12_LEVEL=11_0`）：`-ebar` 首行 `enhanced_barriers=1`，两个适配器各五项 `PASS`，末行 `RESULT pass=10 fail=0 exit=0` |
| 2026-11-18 | 30.0.1118.1341 | 开发板（详细日志）：末行 `RESULT pass=10 fail=4 exit=1`，七项里三项与判据不符。`aliased_discard` 两个适配器都 `FAIL readback_hr=0x887a0005`、设备移除原因 `0x887a0001`；这一项建的纹理没有渲染目标标志（`Flags=0x00000010`，16384 字节、4096 对齐），上一个包是 `Flags=0x00000011`、65536 字节。`aliased_discard_copy` 两个适配器都 `FAIL heap_hr=0x80070057`（`heap_flags=0x4`），与 WARP 上拒绝单独 `DENY_BUFFERS` 的结果相同，建堆没有到驱动。`aliased_discard_compute` 两个适配器 `PASS judged=576 outside_nonzero=14032`，纹理 B 是线性布局，没有 AFBC 头部 |
| 2026-11-18 | 30.0.1118.1901 | 开发板（详细日志，探针为两项新项改用 `D32_FLOAT` 深度纹理之后的版本）：首行 `enhanced_barriers=1`，两个适配器各七项 `PASS`，末行 `RESULT pass=14 fail=0 exit=0`。原有五项的判定行与 30.0.1118.1134 逐行相同（`aliased_discard PASS judged=4096 heap_tier=2`）；`aliased_discard_compute`、`aliased_discard_copy` 两个适配器都 `PASS bytes=16384 nonzero=0 heap_tier=2`，`stage=run` 行 `removed=0x00000000`；复制项 `heap_flags=0x84 heap_hr=0x00000000` |
| 2026-11-30 | 30.0.1130.324 | 开发板（ARM64 与 x64，`RK_D3D12_LEVEL=11_0`）：`-sm6` 两个架构 `RESULT pass=74 fail=0 exit=0`；`-tile` 两个架构 `RESULT pass=34 fail=0 exit=0`，`tile_create_tex_c` 两个适配器 `PASS`（`hr=0x00000000 total_tiles=51 std_mips=3 packed_mips=9 tile_shape=512x256x1 removed=0x00000000`），`tile_reserved_write_immediate` 与 `tile_reserved_so` 各两行 `PASS`，驱动日志没有 `is not inside any created buffer` 行。`-rtas`、`-rq` 与 `-rtp` 的读数记在光线追踪模块的测试文档 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/d3d12probe/d3d12probe_sm6.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_sm6_dxil.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_ebar.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_ebar_dxil.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_tile.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_tile_dxil.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtas.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rq.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rq_dxil.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtp.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtp_dxil.h`、`gpu-win:mesa/tests/d3d12probe/d3d12probe_rtp11_dxil.h`、`gpu-win:mesa/tests/d3d12probe/hlsl/sm6*`、`gpu-win:mesa/tests/d3d12probe/hlsl/bt3_*`、`gpu-win:mesa/tests/d3d12probe/hlsl/ebar_*`、`gpu-win:mesa/tests/d3d12probe/hlsl/tile_*`、`gpu-win:mesa/tests/d3d12probe/hlsl/rq_*`、`gpu-win:mesa/tests/d3d12probe/hlsl/rtp_lib.hlsl` | — |
| `sm6` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -sm6 -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `ebar` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -ebar -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `tile` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -tile -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `tile-tier2` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -tile -tier2 -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `rtas` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -rtas -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `rq` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -rq -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |
| `rtp` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only d3d12probe -Src {mesa-src} && mesa\tests\out\x64\d3d12probe.exe -rtp -warp` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0 skip=[0-9]+$` |

- `code` 取 [README.md](README.md)"代码位置"表里六组的探针头文件、生成的着色器容器与 HLSL 源码；`hlsl/sm6*` 按末段通配取 `sm6_`、`sm60_`、`sm61_`、`sm66_`、`sm67_`、`sm68_`、`sm69_` 七组。不写进这一行的有 `d3d12probe.c`（全部子命令的参数解析与分派，连同拆出的 `d3d12probe_core.c`、`d3d12probe_device.c`、`d3d12probe_usage.c` 与 `d3d12probe_priv.h`，各探针模块共用）与 `gen-pso-dxil.ps1`（别的探针组的着色器也由它生成）。`-rtas`、`-rq`、`-rtp` 三组的五个文件也写在[光线追踪](../../advanced/raytracing/testing.md)判据表的 `源码` 行，两边改动时彼此的读数都变旧。
- 七项 `L2` 各自先按当前源码编 x64 的 `d3d12probe`（已是最新时只核对、不重编），再在 WARP 上运行一组；`-Src {mesa-src}` 只取 mesa 树的 `include\`。通过一格不写死个数：子测试随探针增减，WARP 上的跳过数也不固定。本机实测：冷编译之后，编译核对加一组运行每项约 30 秒；七组的末行依次是 `RESULT pass=36 fail=0 exit=0 skip=3`、`pass=7`、`pass=17`、`pass=23`、`pass=10`、`pass=18`、`pass=34`（后六组都是 `fail=0 exit=0 skip=0`）。
- 本表没有 `切片` 行：本模块目录没有判据文件，"开发板上的检查"几节是手工步骤。`-rtp`、`-rtas` 与 `-rq` 在开发板上的运行写在光线追踪的切片 `D12-ADV-RT:rt11` 与 `D12-ADV-RT:rt11-arch` 里，判的是驱动，归那个模块。
