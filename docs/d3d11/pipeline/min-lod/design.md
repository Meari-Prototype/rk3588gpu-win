# 资源最小细节级别 — 设计

- 文档号：`D11-PIPE-MLOD`。

## 选定的做法与依据

`SetResourceMinLOD`（DDI 在 11.0 新增段，`pfnSetResourceMinLOD`，`[SDK: um/d3d10umddi.h:2373-2375、:2553]`）有三种做法，按序核，选第一个能表达小数取值的——做法 1（panfrost 纹理描述符的 Minimum LOD 字段）可行，选定。

| 做法 | 核点 | 结论 |
|---|---|---|
| 1. 描述符 / 纹理视图的现成字段 | gallium 的 `pipe_sampler_view` 只有整数级的 `first_level` / `last_level`（`src/gallium/include/pipe/p_state.h`），没有小数下限；panfrost v10 的纹理描述符有现成的 "Minimum LOD" 字段，13 位无符号定点、8 位小数（`src/panfrost/genxml/v10.xml` 的 `Texture` 结构，同一字段在采样器描述符里也有），Valhall 的 TEX 指令带 `lod_clamp_disable`（夹子是指令执行时套上的，`compiler/bifrost/valhall/ISA.xml`）——能表达小数取值 | **选定** |
| 2. 着色器一侧带 min LOD 源 | NIR 有 `nir_tex_src_min_lod`（`src/compiler/nir/nir.h`），但 panfrost 的 bifrost / valhall 编译路径没有任何代码收这个源（`compiler/` 全树只有 midgard 的 errata 绕行用 `nir_load_sampler_lod_parameters` 在着色器里做夹，那是给早期 Midgard `textureLod` 偏差的规避，不是收 min_lod 源）；这条路要先给编译器补上（隐藏常量缓冲按纹理槽取值 + 编译器收源），改动大 | 不选 |
| 3. 采样器变体按纹理与采样器对 | SM4/SM5 采样指令的 t 槽与 s 槽都是立即数，每条指令的组合静态固定，静态组合可行；但 `SetResourceMinLOD` 是绑定之后随时改值的运行时入口（DDI 在立即上下文、即时生效），按对出的采样器变体要随每次改值失效重建全部相关采样器，重且易漏 | 不选 |

三种都不行、只能按整数级别截断的情形没有发生（做法 1 的字段是小数定点，不是整数级号——描述符里另有 5 位整数的 "Minimum level" 字段表达级号，两个是不同的字段）。

### 空白集的表达（下限越过视图最后一级）

下限越过视图最后一级时规范要求返 0（5.8.5"空白集"），Minimum LOD 字段表达不出。此前按"只能在着色器侧比较"记为已知偏差；实际不需要动着色器——Mali 纹理描述符的 Swizzle 字段的每个分量可以取常量：

| 依据 | 位置 |
|---|---|
| Swizzle 是每分量 3 位（共 12 位）的 "Component Swizzle" 字段 | `src/panfrost/genxml/v10.xml` 的 `Texture` 结构（同一字段在渲染目标描述符里也有） |
| 值 0～3 取 R/G/B/A、4 是常量 0、5 是常量 1 | `src/panfrost/genxml/pan_pack_helpers.h` 的 `mali_component_swizzle`（`swiz_name[] = "RGBA01??"`） |
| pipe 的 `PIPE_SWIZZLE_X`～`W`、`PIPE_SWIZZLE_0`、`PIPE_SWIZZLE_1` 与上表同编号，`pan_translate_swizzle_4` 直接将它们打进字段 | `src/panfrost/lib/pan_util.c` 的 `pan_translate_swizzle_4`（`assert(swizzle[i] <= PIPE_SWIZZLE_1)`） |
| 现成的用法：分量喂常量 0 / 常量 1 已经有两条路径 | `pan_cmdstream.c` 的 YUV 视图、`panvk_vX_image_view.c` 的深度 R001 映射 |

代价：每个视图描述符多一次比较（`pan_min_lod_is_blank`），描述符里不多字段、不多字节；着色器 0 条指令、0 个 uniform、0 个变体，不占常量缓冲槽（槽 0～13 归应用，14 给了着色器接口、15 给了 "rasterizer"，本来也没有空槽）。视图级常量正好等价：资源 MinLOD 是按资源的，空白集时该视图的每一次读取（`sample*` 与 `ld*`）都越界，所以整视图返常量才是对的。缺省分量（格式没有的通道）在视图 swizzle 里本来就是常量，改写时保留。

着色器侧比较这条路不用了：`SetResourceMinLOD` 是绑定后随时改值的运行时入口，把下限放到着色器里要每个取样点读一份按槽的常量（多一个常量缓冲）或按值建变体，代价是功能级的；描述符侧一个字段就够。

## 数据流

```
SetResourceMinLOD（DDI，Resource.cpp）
  └─ panfrost_resource_set_min_lod（pan_resource.c）      值记在 panfrost_resource 的 min_lod（资源 mip 空间原值）
       └─ 建视图描述符（pan_cmdstream.c 的 panfrost_create_sampler_view_bo）
            ├─ 换视图 mip 空间：pan_min_lod_view_space（差掉视图第一级；负数、非数 → 0）
            └─ 写描述符：pan_sampled_texture_emit（pan_texture.c）
                 ├─ Swizzle：pan_min_lod_is_blank 判空白集，是则 pan_min_lod_blank_swizzle
                 │  把读通道的分量换成常量 0（该视图的 sample* 与 ld* 都读回 0）
                 └─ Minimum LOD：过编码域 pan_min_lod_descriptor（夹到 [0, 视图级数-1]）
       └─ panfrost_update_sampler_view 比对缓存的原值，变了就重建描述符
```

- 值记在资源上、描述符是建时缓存；因此 `SetResourceMinLOD` 之后不需要重绑任何对象：`panfrost_update_sampler_view` 每次绘制取视图时比对 `so->min_lod` 与资源当前值，变了就重建（描述符本来每次绘制都要拷进批次池，重建只发生在值变之后的那一次）。
- 深度模板视图的单独模板与阴影镜像资源在同一函数里替换 `prsrc`，下限在替换之前从调用方资源取好——镜像与本体同一条 mip 链，视图空间的换算一致。
- 采样器的 MinLOD 一半不用做：它本来就在 SAMPLER 描述符里（`pan_cmdstream.c` 的 `panfrost_create_sampler_state` 写 `cfg.minimum_lod = cso->min_lod`），硬件把描述符两侧的夹子都套在计算出的 LOD 上，两个夹子的交集正是 D3D11 的 max(资源值, 采样器值)。
- 绑定成图像（UAV 路径）：规范 5.8.7 限定资源 MinLOD 只作用于经 SRV 的访问，但代码没有结构性保证——d3d10umd 的 UAV 经 `set_shader_images`（`Uav.cpp`）绑定后，`panfrost_emit_images`（`pan_cmdstream.c`）每批用合成视图（`util_image_to_sampler_view` 拼出的临时 `panfrost_sampler_view`）走同一个 `panfrost_create_sampler_view_bo` 建描述符，`prsrc->min_lod` 同样写进图像的纹理描述符。
  - UAV 是否实际受夹，取决于“图像访问（LD_TEX 显像素坐标）不受计算 LOD 夹子影响”这一硬件行为，尚未上板核实[推断]。
  - 附带的小副作用：合成视图每批重建，`panfrost_update_sampler_view` 比对 `min_lod` 不一致，图像描述符在资源 MinLOD 非 0 时每批多重建一次，量小可忽略。

## 语义与取值域

依据 D3D11 规范 5.8（Per-Resource Mipmap Clamping）`[网页: https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm]`：

- 可夹的资源：资源建时必须带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP`（`0x80`，`[SDK: um/d3d11.h:1256]`）。运行时不带这一位就不调 `pfnSetResourceMinLOD`，`SetResourceMinLOD` 的调用在运行时里被丢掉，资源值从不改变采样（电脑实测，两次运行只差这一位，见 [testing.md](testing.md) 的"运行时的调用条件"）。本驱动在 `CreateResource11` 收下这一位；这一位不往 10.x 结构转，10.x 接口没有对应的入口。
- 两套坐标（5.8.3）：资源的 MinLOD 是资源 mip 空间的绝对值（最细一级是 0）；采样器的 MinLOD / MaxLOD 是 SRV mip 空间的。本驱动在换算（`pan_min_lod_view_space`）时差掉视图第一级，两套坐标对齐。
- 小数取值（5.8.4）：随三线混合生效——clamp 1.1 时最细可用级是"级 1 的 90% 混级 2 的 10%"。描述符的 13 位定点（8 位小数）表达这个够：D3D 的 mip 级数上限 15（`D3D11_REQ_MIP_LEVELS`），描述符可表达的最大值约 31.996。
- 有效域（SetResourceMinLOD 的 API 说明）：`[0, 资源 mip 级数]`。运行时不核这个域（void 入口也回不了错），本驱动收下任何值，域外的换算按"不夹"：
  - 小于 0：按 0（不夹）。
  - 非数（NaN）：按 0（不夹）。依据是 D3D 浮点规则里 min/max 遇 NaN 回另一个操作数（规范 3.1.3.1），NaN 夹不出有效下限；规范对资源 MinLOD 的 NaN 未定义，取"不夹"。
- 下限越过视图覆盖范围（"空白集"，5.8.5）：规范定义采样按越界算，返 0 与缺省分量（例如全链 SRV 上设 5.1 而资源只有 6 级）。**已按规范表达**：`pan_min_lod_is_blank` 判出这一档（边界与 `pan_min_lod_descriptor` 的夹取同处——下限大于视图最后一级），`pan_min_lod_blank_swizzle` 把视图描述符 Swizzle 里读通道的分量换成常量 0，该视图的 `sample*` 与 `ld*` 读回的都是 0；格式没有的通道（缺省分量）在视图 swizzle 里本来就是常量，保留。下限在 SRV 范围内的全部取值（含小数）行为与改动前相同：描述符的 Minimum LOD 照写，小数随三线混合生效。
- 下限在 SRV 范围内时，`ld*` 读下限以下的级仍是夹到下限那一级：硬件把整数级取值也夹进描述符的 Minimum LOD（`ld` 与 `sample*` 走同一个描述符），而规范要的是越界返 0。这一档要按取样点比较每槽的下限，得给着色器加一份按槽常量（多一个常量缓冲——槽 0～13 归应用、14 与 15 已被着色器接口与 "rasterizer" 占用）或按下限建变体，代价是功能级的，本次不做，留作已知偏差。
- 下限越过视图最后一级且用比较采样（PCF）时，空白集按常量分量参与比较：结果是比较函数对 0 的判定，不是规范要的 0。同一档的普通采样与 `ld` 按上面的常量 0 返 0。

## 参照设备的实测

- 本机 WARP 带位时按语义生效：纹理带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP` 时 `fl11probe -warp -pipe` 的 min_lod 关键行是 `SetResourceMinLOD honoured: max(resource, sampler) per region`（`RESULT pass=10 fail=0`）；不带位时同一负载走"资源值不生效"，这一差别来自运行时的调用条件，不是参照设备的行为差异（见 [testing.md](testing.md) 的"运行时的调用条件"）。域外取值（小于 0、非数、大于级数）仍未测，取值依据只有规范；探针的组合值（资源 0、1、1.5 × 采样器 0、2）是单测与上板的实测组合。
- 上板判据：`fl11probe -pipe` 的 min_lod 子测试在驱动上应转 "honoured" 分支——资源值 1.5 × 采样器 0 的组合采到级 1 与级 2 的混合色，即证明小数取值生效（这是"描述符 Minimum LOD 夹的是计算出的 LOD、含小数"这一硬件侧推断的实测核对；推断依据见"选定的做法与依据"表的描述符字段编码）。

## 拒绝与日志

- 入口是 void，没有拒绝路径：运行时不核值域，本驱动也收下任何值（域外的换算按"不夹"，见上）。关键行限频写资源句柄与取值（`Resource.cpp` 的 `SetResourceMinLOD`，前 8 条全打、之后每 256 条一条）。
- 建资源时收下的杂项位多一位：`RESOURCE_CLAMP`（见"语义与取值域"第一条）。它不进 gallium 的资源模板（`misc_pass11` 里没有），只在 `CreateResource11` 的杂项位检查里放行。
- 描述符写入行：视图描述符写进非零 Minimum LOD 时，`pan_cmdstream.c` 的 `panfrost_create_sampler_view_bo` 在写完描述符之后打一行（值、资源指针、视图第一级，前 8 条全打、之后每 256 条一条）。上板时入口行与这一行一起看，判断停在哪一段（见 [reference.md](reference.md) 的"日志行"）。
- 软件档（softpipe 屏，`screen_cookie` 为空）：不调 panfrost 的口，行为与拒绝桩时代相同（不改采样），关键行带 `panfrost=0` 标明。纯软件构建没有 panfrost 符号，链接的是 meson 只在这一档编入的 `PanfrostStubs.c` 空实现（与 `panfrost_resource_set_owner` 同一文件）。

## 单测

`panfrost_min_lod`（`src/panfrost/lib/tests/test-min-lod.c`，注册在 `src/panfrost/lib/meson.build`）：换算两步的逐值核——资源空间换视图空间（全链与带第一级的视图、探针组合值 0 / 1 / 1.5、负数与非数归 0）、过描述符编码（0.5 / 1 / 1.5 精确、越视图最后一级夹回、非数作为最后的处理归 0）、两步串联、空白集（判定与描述符 swizzle 改写：3 级与 1 级视图的边界、规范 5.8.5 的 5.1 例子、负数与非数不算空白集；读通道的分量换常量 0、常量分量保留）。取值依据写在测试头注释。
