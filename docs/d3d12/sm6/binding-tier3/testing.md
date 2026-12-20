# 绑定层级 3 与动态资源的测试

本文件写绑定层级判定、直接索引标志、堆映射与上传原因行的单测，探针 `-sm6` 的三项，以及开发板上要核对的项。规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 判定函数的 13 组输入：核心级与 `11_0` 停在 `featureLevel 11_1`；`11_1` 判 3 且没有条件名；`nullDescriptor` 缺时报 1；六项特性各缺一次停在该条；三项上限各差一停在该条；三项取等号 1,000,000 仍判 3；等级取 1、2、10、11、12、13、14 与非法值 0 的整组；表值函数对架构 9、7 返回假，对 10、12、13 返回同一份取值，三项上限为 1,048,576。1006 的回答按开发板实测的 `DataSize=124` 与 28 两种核对：`ResourceBindingTier=2`、`ResourceHeapTier=2`、结构之后的字节不动，层级 3 的原因行调两次只写一行；强制关掉 `nullDescriptor` 时回答 1、原有原因行原文不变、不写层级 3 的原因行；架构号不明时回答 2 并写一行原因 |
| `D12-BIND-RSIG` | `d3d12_root_signature_test.exe` | 三个版本各带 `0x400` 时建成、查询返回 1、建成行含 `heap_indexing=views`；`0x800` 查询返回 2；`0xC00` 返回 3、建成行含 `heap_indexing=views+samplers`；`0x480`、`0x880`、`0xFFF` 返回 `E_INVALIDARG`，原因行各一行并写出 `Flags` 与命中的标志名；`0x080` 与改动前的行为相同；`0` 建成、查询返回 0、建成行含 `heap_indexing=none`；查询函数传空指针返回 0 |
| `D12-BIND-RARG` | `d3d12_cmd_root_test.exe` | 带 `0x400` 的根签名、没有设置 CBV/SRV/UAV 堆，连续上传两次返回 `S_OK`、原因行只写一行；设置堆之后上传不写原因行；不带标志、没有堆时不写原因行；带 `0x800`、只设置了视图堆时写采样器那一行 |
| `D12-DXIL-LOWER` | `d3d12_dxil_bindings_test.c` 的目标 | 三项全为 `UINT32_MAX` 的 SRV、原始缓冲映射到第 0 套 0 号、`use_heap` 为真、`heap_root_offset` 0、`root_constant_index` 为 `UINT32_MAX`、`SSBO`，`offset_binding` 在第 2 套；带计数器的结构化 UAV 另填 `counter_binding`（第 2 套、`IDENTITY`）；类型化缓冲为 `TEXEL_BUFFER`；CBV 为 `UBO` 且没有 `offset_binding`；采样器在第 1 套 0 号；纹理为第 0 套且描述符类型为 `IDENTITY`；缺标志、根签名为空、反馈纹理三种情形拒绝，输出全零；空间 0、寄存器 0 的普通 SRV 在同时有描述符表的根签名下与改动前的结果相同 |
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | 四份 `sm66_heap_*` 语料配带 `0xC00` 的根签名翻译成功，SPIR-V 里的资源变量只用第 0、1、2 套；配不带标志的根签名翻译失败，`reason` 含 `remap failed` |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe` | 四份 `sm66_heap_*` 语料在真后端（假 kmod 设备）上编成非空的 Mali 二进制 |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | 从假 kmod 设备（架构 10）读七项描述符特性与三项每阶段上限，与架构 10 的表值逐字段相等；三项上限打印读数供核对 |

末行分别是 `d3d12_caps_test: PASS (0 checks failed)`、各绑定单测与 `baseline.txt` 相同、`d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`RESULT PASS`。

## 探针 `-sm6`

三项子测试的顺序、输出行与判定规则见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。与本模块有关的三项：

| 子测试 | 前提 | 输入 | 期望 |
|---|---|---|---|
| `bt3_unpopulated` | `ResourceBindingTier` 不小于 3，否则 `SKIP reason=binding_tier tier=<读到的值>` | 根签名一张表四个 UAV（u0～u3）与一个 CBV 范围（b0），只填 UAV 0 与 CBV 0，其余从未写入；`cs_6_0` 的 16 个线程只写 UAV 0，值取 CBV 0 的 `base`（`0x100`）加线程号 | 16 个 `uint` 依次为 `0x100` 到 `0x10f` |
| `bt3_heap_srv_uav` | 层级 3 且最高着色器模型不低于 6.6，否则按档位与层级打 `SKIP` | `cs_6_6`；输入 SRV 在堆的第 1 项、目的 UAV 在堆的第 0 项，都取自 `ResourceDescriptorHeap`；16 个 `uint` 的输入为 `0x1000` 加下标 | 输出等于输入，16 个 `uint` 依次为 `0x1000` 到 `0x100f` |
| `bt3_heap_sampler` | 同上一行；另要适配器能到 `11_0`，核心级适配器打 `SKIP reason=core_level` | `cs_6_6`；2x2 的 `R8G8B8A8_UNORM` 纹理四个纹素都是 `(255, 0, 0, 255)`，采样器取自 `SamplerDescriptorHeap`（点采样），坐标 `(0.25, 0.25)`，线程 0 写入取自堆的 UAV | 读回 `float4(1, 0, 0, 1)` |

- 三项都只用本程序自建的缓冲、纹理与描述符堆，不建窗口、不呈现，屏幕上没有画面。
- 电脑上的 WARP 报告 `binding_tier=3`、`highest=6_8`，三项都 `PASS`；同一次运行 `RESULT pass=24 fail=0 exit=0`。`sm69_*` 两项在 WARP 上按档位打 `SKIP reason=shader_model need=6_9 have=6_8`，与这三项无关。

## 开发板上的检查

全部离屏，没有可见画面。

1. 设 `RK_D3D12_LEVEL=core` 运行 `d3d12probe.exe -sm6`：`bt3_unpopulated`、`bt3_heap_srv_uav`、`bt3_heap_sampler` 都是 `SKIP reason=binding_tier tier=2`，首行 `binding_tier=2`；末行 `fail=0`。
2. 同一次运行的驱动日志有 `pfnGetCaps: Type=1006 ResourceBindingTier=2: resource binding tier 3 needs featureLevel 11_1 (level=1_0_CORE), answered 2` 一行，仅出现一次；摘要行的开头是 `ResourceBindingTier=2 ResourceHeapTier=2 CrossNodeSharingTier=0`。
3. 建设备之后图形管线状态与着色器的绑定使用同一份映射；`-compute` 与 `-pso` 两组的末行与上一个驱动包相同。
4. `RK_D3D12_LEVEL=11_0` 时同一行原因写出 `level=11_0`，层级仍为 2。
5. 不设 `RK_D3D12_LEVEL` 时驱动按逐项判定得到 11_1，再由缺省上限 `11_0` 压到 11_0：首行 `binding_tier=2`，1006 的摘要行开头是 `ResourceBindingTier=2`，驱动日志有层级 3 的原因行（停在 `featureLevel 11_1`）；三项按层级打 `SKIP`，结论记入验证记录。

## 验证记录

开发板的结论写入下表。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查见上一节。 |
