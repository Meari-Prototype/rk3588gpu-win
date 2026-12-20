# 共享堆与资源的测试

本文件写本模块的单测覆盖、探针 `-share` 的判定与开发板验证记录。规则见 [design.md](design.md)，拒绝原因与日志行见 [reference.md](reference.md)。

## 单测与覆盖

| 测试目标 | 覆盖的内容 |
|---|---|
| `pan_wddm_shared_desc_test` | 打包之后头部 56 字节与描述块逐字节；描述块每个字段的合格值、边界值、越界值与 0：魔数 0 与 `RKG_SURF_PRIV_MAGIC`、版本 0、1 与 3、`size` 少 1、`VK_EXPORT` 收下与 0x10 未知位、`compat_flags` 为 1、`reserved` 为 1 与最高位、纹理的 `buffer_byte_size` 非 0、缓冲的 `buffer_byte_size` 为 0、大于堆、`width` 与截断值不符、4 GiB + 64 KiB（4295032832 字节）的缓冲通过；开发板实测的两块第 1 版描述块（D3D12 建的堆 `desc_version=1 desc_flags=0x1 alloc_size=262144`、PanVK 导出的 BC1 `desc_version=1 desc_flags=0x3 alloc_size=4096`）按"is not 2"拒绝、图像大小等于与大于分配、`ByteSize` 为 0；可共享布局表的三行（修饰符、类别、行距对齐）与查表函数；表外三种修饰符（AFBC 16x16 SPARSE `0x0800000000000041`、AFBC 32x8 SPLIT SPARSE `0x0800000000000062`、AFRC `0x0820000000000001`）按"不在可共享布局表内"拒绝且交回修饰符原值；布局类别 4 的开发板实测深度描述块与脚本输出的 152 字节逐字节相同，公共核对按 `is the D3D12 rebuild layout, only the D3D12 driver opens it` 拒绝（排在"不在可共享布局表内"之前），D3D12 核对收下四类形状（深度模板四格式与 4 倍采样、一维 64×1、三维 16×16×4），`layout` 为 `ROW_MAJOR` 按 `a D3D12 rebuild layout has no row-major layout` 拒绝；类别与表不符；行距按表里修饰符那一行的对齐核（16x16 交错 112 收、114 拒，AFBC 336 收、340 拒，线性 112 拒）；开发板实测的两块 PanVK 导出（`BC1_UNORM` 64×64 线性行距 128、总长 4096，`R8G8B8A8_UNORM_SRGB` 64×64 AFBC 0x51 行距 256、总长 20480）通过 |
| `pan_wddm_shared_desc_test_cpp` | 同一头在 C++ 下编译并调用一次 |
| `d3d12_shared_rules_test` | 绑定换算的正反两向；格式四档；D3D11 可共享形状的每条拒绝；头部计划的线性与 AFBC 行距、`RkgSurfValidate` 的拒绝；打开还原的头部来源与描述块来源；开发板实测的 dwm 共享面与应用翻页缓冲；带资源的深度模板描述块（开发板 `-share` 的深度纹理形状：堆 `Flags=0xa6`、64×64、资源 `Flags=0x12`；两平面与单平面，16x16 交错、线性与 AFBC 三种记法）在布局类别不是 4 时按形状拒绝，字段 `resource_flags`；类别 4 的描述块原样还原成按同一组建图参数重建的路线（`SAME_PARAMS`），堆与资源字段取描述块，一维 64×1、三维 16×16×4 与 4 倍采样 64×64 三张同样还原成这一路线，类别不是 4 的一维与三维按 `only a D3D12 rebuild description block opens a 1D or 3D texture` 拒绝（字段 `resource_type`），类别 4 的 `layout` 为 `ROW_MAJOR` 按 `a D3D12 rebuild layout has no row-major layout` 拒绝、头部非 0 按偏移拒绝；打开的每条拒绝回 `E_OUTOFMEMORY`；跨适配器堆（按内核驱动的 `RkgStdPlan` 造出的 88 B 私有数据）的受理、子类型 8、4 KiB，以及普通 GDI 表面、带格式、高、行距、宽、`Size`、`NO_CPU_VISIBLE` 各一次拒绝，不是标准分配格式时照原有一条拒绝；AFBC 描述块的两条打开路线（开发板实测 Vulkan 导出的 `desc_flags=0xb`、修饰符 `0x0800000000000051`、`R8G8B8A8_UNORM`：256×256 7 级 1 层 `alloc_size=360448`、64×64 1 级 4 层 `alloc_size=69632` 走显式修饰符，同类单级单层走可显示 AFBC；格式不在内核 AFBC 七种里、堆可被 CPU 访问、采样数 4 各一次，原因串按判定次序），描述块类别字段的五个取值（线性、AFBC、u-interleaved、单平面视频、`NONE`）在 7 级 mip 下各输入一遍 |
| `pan_wddm_shared_layout_test` | 线性单 mip 的显式行距、线性多 mip 的隐式布局、AFBC 0x51 的行距与总长、u-interleaved、AFBC 带 TILED 位按表外拒绝、坏输入；唯一行距函数 `pan_wddm_shared_wsi_row_pitch`：v10 上 AFBC 支持的每个单平面非 YUV 格式在宽 64 与 100 时等于 PanVK 建图的 `pan_image_get_wsi_row_pitch` 与"超级块列数 × 16 × 每像素字节数"，每像素字节数不是 4 的格式逐个打印 INFO 行；线性与 16x16 交错的五种格式两种宽度同样对照；开发板实测的两块 PanVK 导出得到同值；`R16G16B16A16_FLOAT` 宽 64 为 512；表外修饰符、空布局、级号越界、架构没有处理表各回 0；两平面深度模板的平面格式（`Z24X8_UNORM` 或 `Z32_FLOAT` 加 `S8_UINT`，AFBC、非深度模板两平面与越界回 `NONE`）与 64×64 16x16 交错的逐平面布局（平面 0 行字节 4096、WSI 行距 256、16384 字节，平面 1 行字节 1024、4096 字节） |
| `d3d12_shared_test` | 创建方：只建堆、提交缓冲、提交纹理的四种组合、建成后修饰符不符；核对口径用各平面"起点 + 层距 × 层数"加页尾对齐（mip 7 级、层 6 个、64×64 与 256×256、开发板 4096 计划对 8192 实际各一条）；核对不符或核不了时资源照建、共享记录记为不可打开且关键行只写一次；计划失败（后端缺席、查询失败、回答不可用、布局函数拒绝、无架构）时描述块只写堆一段；不算计划的调用（放置资源、驱动自建的堆、内嵌堆）返回成功但不写描述块，资源级私有数据 0 字节；深度模板（开发板 `-share` 的 `D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT` 64×64，堆 `Flags=0xa6`、资源 `Flags=0x12`）按同一组建图参数重建：运行时堆（算共享计划）与驱动自建堆（不算计划）上建的同一张纹理，查询与建立的次数、布局掩码与修饰符逐项相同（前者只多计划的那一次查询），掩码是普通掩码 `D3D12_IMAGE_LAYOUT_MASK_ALL`、修饰符是假后端给深度模板的 AFBC；计划不查询能否用显式修饰符，描述块写布局类别 4 与修饰符、平面数、整幅大小三项，头部全 0，与脚本输出的字节逐字节相同；4 倍采样的 `D32_FLOAT_S8X24_UINT` 按脚本的字节核对；一维、三维与多采样按布局类别 4 记：一维 64×1 `D32_FLOAT`（`Flags=0x12`）、三维 32×32×4 与 4 倍采样 64×64（`R8G8B8A8_UNORM`，`Flags=0x1`）三张，运行时的堆比驱动自建的堆只多计划那一次查询、两次建图参数逐项相同、不发显式修饰符掩码的查询、描述块置 `HAS_RESOURCE` 与类别 4、头部 56 字节全 0、资源类型与层数、采样数取资源描述、三个布局字段为 0、日志里没有"只按二维纹理共享"那一行；二维单采样颜色纹理仍用不了显式修饰符的两类原因各一次（修饰符不在可共享布局表内、AFBC 带存储用途，堆 `Flags=0x2`）；同一形状连建两次原因行仍只一次；二维数组 256×256×4、立方 256×256×6、9 级 mip 256×256 与 `BC1_UNORM` 256×256 按 PanVK 的条件定期望（数组与 mip 走显式修饰符路线；立方的 AFBC 变体不在可共享布局表内，判定回答不能用，描述块不带资源、走普通掩码）；8 字节像素的 `R16G16B16A16_FLOAT` 64×64 AFBC 0x51 描述块行距为 512，与唯一行距函数同值；判定能用但显式查询失败时退回普通布局、图像与资源照建、关键行写出 HRESULT；行主序描述的五行（开发板实测 16×16、100×50、17×3 R8、256×256 BC1、带 `pRowMajorLayout {256,4096}` 的 16×16）按计划与建图共用的函数取行距与片距、核对通过、描述块可打开，开发板上放在缓冲堆里的那一例不再写"计划行距为 0"的行且不把缓冲的记录标成不可打开；开发板 `-ebar` 放在缓冲堆里的 `D32_FLOAT` 64×64 深度纹理（堆 `Flags=0x26`、65536 字节，缓冲 `Flags=0x90`，纹理 `Flags=0x12`）不查询后端的"能否用"、不发显式修饰符掩码的查询与建立、不写退回行，缓冲的记录仍可打开；与 256×256 `R8G8B8A8_UNORM` 纹理（`Flags=0x80`，16x16 交错，按显式修饰符建）同一次调用建的堆里，再放置形状相同、`Flags=0x81` 或 4 倍采样的两张纹理，都按普通掩码建、不再查询后端、不写不符行，堆的记录仍可打开；打开方：只建堆、打开缓冲、打开纹理的六条路线、开发板实测的 Vulkan 导出 AFBC 纹理（256×256 7 级 `alloc_size=360448`、64×64 4 层 `alloc_size=69632`，描述块布局取共用布局函数）按显式修饰符掩码建、修饰符 `0x0800000000000051`、不交行距、级数与层数照资源描述，假后端建图回 `0x80004005` 时入口回 `E_OUTOFMEMORY`、拒绝行写出路线、修饰符、级数、层数与 `HRESULT 0x80004005` 且只写一次、`HRESULT` 不做符号扩展、`D24_UNORM_S8_UINT` 与 `D32_FLOAT` 深度模板的描述块（不是本驱动写的类别 0～3 块）按"不是类别 4 的深度模板描述块"拒绝，类别 4 的块按同一组建图参数重建：`D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT` 打开成功、建图掩码是 `D3D12_IMAGE_LAYOUT_MASK_ALL` 且与创建方计划那次查询逐项相同、日志有 `route=D3D12 rebuild`，4 倍采样与 `R32_TYPELESS` 各打开一次，一维 64×1 `D32_FLOAT`、三维 32×32×4 与 4 倍采样 64×64 三张按类别 4 的描述块打开成功（路线 `D3D12 rebuild`、普通掩码，还原出的资源描述与建图参数与创建方的计划逐项相同），建成后的修饰符与整幅大小各不等一次时回 `E_OUTOFMEMORY`、图像已拆、拒绝行一次，颜色纹理的描述块改成深度模板标志时同样按"不是类别 4 的深度模板描述块"拒绝；描述块记的总长比本进程的布局小不到 4 KiB（16320 对 16384）时打开成功、资源大小取查询交回的 16384、每个拒绝一次、失败之后计数归零、带"不带资源"的描述块按资源类私有数据打开被拒；跨适配器堆只建堆与带覆盖缓冲两种打开、`memory_open` 的大小对齐属性与 `no_mmap`、放置面包屑缓冲（偏移 0 收、偏移 65536 拒）与地址查找表命中、映射、改坏之后的拒绝行 |
| `d3d12_heap_test`、`d3d12_displayable_test` | 资源级私有数据长度 208 字节（`PAN_WDDM_SHARED_PRIV_BYTES`）；交换链缓冲的前 56 字节与可显示计划逐字节相同，描述块接在其后 |
| `d3d10umd_shared_desc_test` | D3D 用户态驱动把描述块换算成模板（行距取唯一行距函数、类别查可共享布局表）：三张提交纹理的私有数据、`CROSS_API` 未置位、AFBC 加 UAV、总大小超过分配、格式 0、16x16 交错行距不满足 4 字节对齐各拒绝一次；头部有效的 dwm 共享面判为现有路径；头部有效而描述块不置 `CROSS_API` 的 7 级 mip 线性纹理按 `SourceOfOpen` 退回头部（第一处不合格是 `flags`），同一块头部魔数清 0 或无法获得分配 `Size` 时仍按描述块 |
| `pan_resource_layout_test` | D3D 用户态驱动按共用布局函数导入的逐级偏移、行距、层距与总长 |
| `pan_wddm_kmod_resid_test`、`pan_wddm_kmod_bo_import_test`、`d3d10umd_umd_policy_test` | 借来导入的 `scanout_only` 取调用方传入的判定；`AllocPrivScanoutOnly` 对私有标志 0x21、0x8、0x20、0x1、0x0、0x29 的回答 |

- 所有单测都直接调用纯函数或经假后端与假运行时，不建真的适配器与 PanVK 设备。
- 电脑上的读数（x64，构建目录 `mesa/build/d-d12-x64`）：`d3d12_shared_rules_test: PASS (0 checks failed)`、`d3d12_shared_test: PASS (0 checks failed)`。
- 输入取开发板实测值：dwm 共享面 1920×1080 格式 87、`BindFlags=0xa8`、`MiscFlags=0x2`、行距 7680；应用翻页缓冲 `MiscFlags=0x20002`；共享堆 `ByteSize=262144`、`Alignment=65536`、`Flags=0x26`；分配句柄 `0x40000740` 与相邻的运行时堆资源句柄 `0x40000741`。显式修饰符判定的输入取探针建资源的参数：一维 256×1 `R8G8B8A8_UNORM`、三维 16×16×4 与 32×32×32、32×32×8、4 倍采样 64×64 与 256×256、二维数组 256×256×4、立方 256×256×6、9 级 mip 256×256、`BC1_UNORM` 256×256。
- 跨适配器堆的输入取开发板实测：`OpenExistingHeapFromAddress` 的 65536 字节，内核驱动收到 GDI 子类型 7、65536×1、格式 0。
- 尚未在开发板上出现的枚举按头文件输入"未定""未指定"取值：`DXGI_FORMAT_UNKNOWN`、`D3D12DDI_TEXTURE_LAYOUT_UNDEFINED`、`D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE`。

## 探针 `-share` 的判定

`d3d12probe -share` 按 `11_0` 建设备与直接队列，不开窗口，不画任何东西。十二个子测试的顺序是 `share_caps`、`share_heap`、`share_buffer`、`share_tex_rt`、`share_tex_uav`、`share_tex_mips`、`share_tex_fmt`、`share_tex_ds`、`share_tex_1d`、`share_tex_3d`、`share_tex_msaa`、`share_cross_adapter`。每一行是 `D12P-SHARE <适配器> test=<名>`，每个子测试一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。

| 子测试 | 做法 | 通过的条件 |
|---|---|---|
| `share_caps` | 查 `D3D12_OPTIONS` 的 `CrossNodeSharingTier`、`CrossAdapterRowMajorTextureSupported` 与 `D3D12_OPTIONS4` 的 `SharedResourceCompatibilityTier` | 查询成功；三个值只打印、不判 |
| `share_heap` | 父进程建 `SHARED` 的默认堆，在偏移 0 与 65536 各放一个 64 KiB 缓冲写图样；子进程打开 `ID3D12Heap` 并在同样偏移读回 | 子进程读回逐字节相同 |
| `share_buffer` | 父进程建 65536 字节的提交缓冲并写图样 | 子进程读回逐字节相同 |
| `share_tex_rt`、`share_tex_uav`、`share_tex_mips`、`share_tex_fmt` | 提交纹理（`B8G8R8A8_UNORM` 渲染目标、`R8G8B8A8_UNORM` UAV、7 级 mip、三种 TIER 1 格式） | 子进程读回逐字节相同；`R16G16B16A16_FLOAT` 按位比较 |
| `share_tex_ds` | 64×64 的 `D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT` 提交纹理，父进程按深度 0.5、模板 3 清；子进程打开后逐平面读回，再在自己的设备上清成深度 0.25、模板 5（反向写），父进程读回核对 | 本驱动与 WARP 都是四例打开成功（`outcome=opened`）：子进程的读回与 0.5 的编码、模板 3 相符，父进程的读回与 0.25 的编码、模板 5 相符，`bad=0`（32 位浮点深度按位比，24 位与 16 位深度的两种取近都收；平面数与足迹格式由运行时给出） |
| `share_tex_1d` | 一维 `R8G8B8A8_UNORM` 256×1×1 提交纹理，父进程写图样 | 子进程打开后读回逐字节相同（`D12P-SHARECHILD share_tex_1d PASS step=all`） |
| `share_tex_3d` | 三维 `R8G8B8A8_UNORM` 32×32×4 提交纹理，父进程写图样；子资源数按 mip 级数算（三维的深度在子资源内部） | 子进程打开后读回逐字节相同（`D12P-SHARECHILD share_tex_3d PASS step=all`） |
| `share_tex_msaa` | 64×64、4 采样 `R8G8B8A8_UNORM` 渲染目标，父进程 `ClearRenderTargetView` 清成 64/128/192/255 | 子进程打开后先核对维度、采样数与格式（`D12P-SHARECHILD-MSAA outcome=opened dimension=3 samples=4 … bad=0`），`ResolveSubresource` 到 1 采样后读回首像素是 64/128/192/255 |
| `share_cross_adapter` | 建 `SHARED \| SHARED_CROSS_ADAPTER` 的堆、缓冲与行主序纹理，各打 `hr` | 只记录，计入 pass |

- 跨进程走"父进程写图样 → `CreateSharedHandle`（可继承、`GENERIC_ALL`）→ 子进程 `OpenSharedHandle` → 读回比对 → 等子进程退出再销毁"。子进程用同一 LUID 自建设备。
- 任一 `step=create|handle|open|compare` 失败都写 `hr` 或首个坏像素。看门狗缺省 60000 ms，超时子测试 `FAIL step=child_timeout`。
- WARP 上 `-share` 的末行是 `RESULT pass=12 fail=0 exit=0`（`share_tex_ds` 四例的子进程明细都是 `outcome=opened`、`bad=0`，父进程四行读回也是 `bad=0`；前两个格式的深度字是 `depth0=0x3f000000` 与 `depth0=0x00008000`，带模板的两例是 `depth0=0x00800000 stencil0=3` 与 `depth0=0x3f000000 stencil0=3`；`share_tex_1d` 与 `share_tex_3d` 的子进程都是 `PASS step=all`，`share_tex_msaa` 的子进程是 `D12P-SHARECHILD-MSAA outcome=opened dimension=3 samples=4 fmt=R8G8B8A8_UNORM 64x64 px=64,128,192,255 bad=0`）；`share_caps` 为 `cross_node=0 row_major=1 compat_tier=2`，跨适配器行主序纹理回 `0x80070057`。
- 开发板上 `share_tex_ds` 四例、`share_tex_1d`、`share_tex_3d` 与 `share_tex_msaa` 都应 `PASS`，子进程明细 `outcome=opened … bad=0`：创建方给深度模板、一维、三维与多采样提交纹理写类别 4 的描述块，打开方按同一组建图参数重建、修饰符与平面数逐值比较相符，用户态驱动日志有 `route=D3D12 rebuild`；同一包里 `-share` 的其余子测试与上一包同判定。判据见下一节与同目录的 `board-checks.psd1`。

## 开发板判据

切片 `D12-SHR-RES:share-ds` 写在同目录的 `board-checks.psd1` 里，由 `tools/ci/board-run.ps1` 读取；判据的文字就是下面三条，读数记进下一节的记录。在本组几项改动合入、生成驱动包之后运行，不需要有人在场（离屏，不开窗口）。

1. `d3d12probe -share`，每个探针架构各一次（`PerArch`，`RK_D3D12=1`，限时 230 秒，取内核日志）：末行 `^RESULT pass=\d+ fail=0 exit=0$`；没有 `^TEST \S+ FAIL`；`^TEST share_tex_ds +PASS`、`^TEST share_tex_1d +PASS`、`^TEST share_tex_3d +PASS`、`^TEST share_tex_msaa +PASS` 的行数都等于本驱动适配器数（`D12P-ADAPTER` 行里 `ven=0x50434b52` 的行数）；每个适配器四种格式各一行 `D12P-SHARECHILD-DS outcome=opened fmt=(D32_FLOAT|D16_UNORM|D24_UNORM_S8_UINT|D32_FLOAT_S8X24_UINT) … bad=0`、四行 `D12P-SHARECHILD-DS write fmt=… depth=0.25 stencil=<0|5> …` 与四行 `test=share_tex_ds item=d32|d16|d24s8|d32s8 readback … bad=0`（子进程的行在父进程的输出里带 `    child: ` 前缀）；每个适配器还有一行 `D12P-SHARECHILD-MSAA outcome=opened dimension=3 samples=4 fmt=R8G8B8A8_UNORM 64x64 px=64,128,192,255 bad=0`，一维与三维各一行 `D12P-SHARECHILD share_tex_(1d|3d) PASS step=all`；没有 `outcome=rejected`；用户态驱动日志有 `route=D3D12 rebuild`，没有 `open texture rebuild layout`、`shared verify rebuild`、`fails its own check`、`only a D3D12 rebuild description block opens a 1D or 3D texture`；内核日志干净。
2. `d3d12probe -share -d3d11`，每个探针架构各一次：末行 `fail=0 exit=0`；`share11_to_12_*` 与 `share12_to_11_*` 各项 `PASS`，或 `SKIP reason=cross_api_open`（运行时自己拒绝这两种扩展组合，与上一包的判定相同）。这一项验证 D3D 用户态驱动经公共核对打开 D3D12 资源的路径没有回退。
3. 修饰符、平面数与大小不写进判据：由驱动选择，判据只要求打开方与创建方相同，相同由日志里没有不符行证明；读数记进验证记录。

## 开发板验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-12-17 | 总包 30.26.1217.1818 | 开发板实测（`hmftenc -codec h264 -sinkwriter -manager d3d11 -width 1920 -height 1080 -frames 64`，复验共享堆释放） | `hmftenc: PASS`（`judged=64 match=64`）；两设备 `opens=359/closes=359 (closes_before_last_open=119)` 与 `opens=96/closes=96 (closes_before_last_open=63)`，编码进行中逐帧释放；`d3d12umd-1096.log` 128 处 `opened=yes` 共享堆销毁、`pfnDeallocateCb … failed` 0 行；内核日志 `E` 行 0 | 通过：共享堆释放泄漏已板上实证消除 |
| 2026-12-05 | 总包 30.0.1205.146 | 切片 `D12-SHR-RES:share-ds`：`d3d12probe -share` 与 `-share -d3d11`，三个探针架构 | `-share` 三个架构都是 `RESULT pass=24 fail=0 exit=0`，`-share -d3d11` 都是 `RESULT pass=32 fail=0 exit=0`；`share_tex_ds`、`share_tex_1d`、`share_tex_3d`、`share_tex_msaa` 每个架构各两行 `PASS` | 通过：深度模板、一维、三维与多采样提交纹理都能按共享打开，切片全部判据 PASS |
| 2026-12-04 | 总包 30.0.1204.629 | 切片 `D12-SHR-RES:share-ds`：`d3d12probe -share` 与 `-share -d3d11`，三个探针架构 | `-share` 三个架构都是 `RESULT pass=18 fail=0 exit=0`，`-share -d3d11` 都是 `RESULT pass=26 fail=0 exit=0`；`TEST share_tex_ds PASS` 每个架构 2 行（两个本驱动适配器），D32_FLOAT、D16_UNORM、D24_UNORM_S8_UINT、D32_FLOAT_S8X24_UINT 四种格式各 2 行 `outcome=opened` 与反向写 `close_hr=0x00000000`；没有 `TEST … FAIL` | 满足 |
| 2026-11-29 | 总包 30.0.1129.1224 | `d3d12probe -present` 带内核 ETW，两个架构 | `present_loop` ARM64 `handles=181->181`、x64 `handles=220->220`，差表都是 `none`；x64 起点多 `Thread` 9、`Event` 19 | x64 多出的句柄是 x64 模拟层按线程持有的句柄（每个线程 1 个线程句柄、2 个事件），线程退出时释放，不归本驱动，不是泄漏；判读口径见 [探针：图形的测试](../../testing/probe-graphics/testing.md) 的"x64 进程的句柄"一节 |
| 2026-11-26 | 总包 30.0.1126.430 | `d3d12probe -ebar`，两个架构 | `RESULT pass=14 fail=0 exit=0`；探针输出的 `image query rejected` 0 行，驱动日志的 `explicit-modifier query failed` 0 行；内核日志 `E` 行 0 | 满足。深度纹理先经后端判定能否采用显式修饰符，不再直接发显式修饰符查询 |
| 2026-11-25 | 总包 30.0.1125.1200 | `d3d12probe -share` 与 `-share -d3d11`，两个架构 | `-share` 16/0，`-share -d3d11` 24/0；驱动日志没有 `the shared plan asks` 与 `querying a texture in heap … failed` | 满足 |
| 2026-11-22 | 事实采集包（打开入口为桩） | `d3d12probe -share`，两个架构 | 子进程日志两行 `pfnCalcPrivateOpenedHeapAndResourceSizes` 桩、一行 `pfnOpenHeapAndResource` 桩；`share_heap FAIL step=open hr=0x887a0005 diff=0` | 采集到打开入口的次序与入参，不判通过 |
| 2026-11-22 | 事实采集包（打开入口为桩） | `d3d12probe -share -d3d11`，两个架构 | `share11_to_12_rt`、`_mips`、`_nv12` 的 `open_hr=0x887a0005`，随后设备移除；`share12_to_11_rt` 的 `open11_hr=0x8007000e`，D3D 用户态驱动日志 `OpenResource #1: bad args (… privSize=0 need 56)` | D3D12 建的分配资源级私有数据为 0 字节时 D3D11 打开被拒，与设计一致 |
| 2026-11-22 | 事实采集包（打开入口为桩） | `d3d12probe -share -d3d11` 的 `share12_to_11_uav`、`_mips` | `SKIP reason=cross_api_open open_probe_hr=0x80070057` | D3D11 运行时自己拒绝这两种组合，没有到驱动；描述块一路由单测覆盖 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-SHR-RES:share-ds`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_shared.c`、`mesa:src/panfrost/d3d12/d3d12_shared.h`、`mesa:src/panfrost/d3d12/d3d12_shared_rules.h`、`mesa:src/panfrost/lib/kmod/pan_wddm_shared_desc.h`、`mesa:src/panfrost/lib/pan_wddm_shared_layout.c`、`mesa:src/panfrost/lib/pan_wddm_shared_layout.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-shr,kmod` | `^meson test 退出码 0（明细：[^）]*）$` |
| `share-ds` | 切片 | `D12-SHR-RES:share-ds` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的 D3D12 一侧的创建与打开、纯函数，以及两个前端共用的描述块与共享布局，不含单测。描述块与共享布局是本模块定下的格式，D3D 用户态驱动按它打开；`pan_wddm_shared_desc.h` 也写在 [D3D11On12 与 D3D9On12 适配](../on12-interop/README.md)的代码位置表里，`d3d12_shared_rules.h` 与 `d3d12_shared.c` 也写在[从已有内存建堆](../../memory/existing-heaps/README.md)等模块的表里，那些模块改动它们时本模块的读数同样变旧。不写进这一行的有：`d3d12_memory_area.c`、`d3d12_heap.c`、`d3d12_texture.c` 与 `d3d12_displayable.c`（内存、纹理与呈现模块的文件，本模块只在其中接入打开与描述块），以及 D3D 与 D3D9 用户态驱动一侧的 `SharedDesc.h`、`D3D9SharedDesc.h`（归 D3D9 的[共享资源与显存让出](../../../d3d9/resources/shared-offer/README.md)等前端模块）。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行两个套件：`d3d12-shr` 含 `d3d12_shared_rules_test` 与 `d3d12_shared_test`（后者的布局期望值由 `pan_wddm_shared_layout` 算出），`kmod` 含 `pan_wddm_shared_desc_test` 与它的 C++ 版。单独的 `pan_wddm_shared_layout_test` 只登记在 `panfrost` 套件里（`src/panfrost/lib/meson.build`），那个套件还含 PanVK 的全部单测，不并进来。两个套件里别的单测失败时这一项同样不通过。写表时未实际运行 mesa 构建，末行按 `mesa/build.ps1 -Test` 的收尾行写。
- `share-ds` 即"开发板判据"一节的三条：每个探针架构各运行一次 `-share` 与 `-share -d3d11`，离屏，不需要有人在场。
