# 共享堆与资源的设计

本文件写 D3D12 建的堆与提交资源带哪两段私有数据、各自谁读，创建时怎样计算描述块与头部，跨 API 的布局怎样协商，打开时按什么次序核对与还原，以及打开的分配归谁、怎样销毁。字段表、拒绝原因原文与日志行见 [reference.md](reference.md)；运行时、dwm 与内核的规则见 [platform.md](platform.md)。

## 概述

D3D12 运行时经 `pfnCreateHeapAndResource` 交下堆描述与资源描述。同一个堆在另一个进程里可能经 `pfnOpenHeapAndResource` 打开：运行时不在堆描述或资源描述里说明谁会被共享。因此，驱动不能只在共享的调用上写私有数据。本模块因此给每个运行时建的堆写一段资源级私有数据，内容是内核与另一侧驱动都能读的 208 字节。

- 创建方在 `pfnCreateHeapAndResource` 建堆之前算好计划，私有数据随同一次 `pfnAllocateCb` 交给运行时。建完再补来不及：内核在建分配时就要读这 208 字节的前 56 字节。
- 打开方按不可信输入逐字段核对这 208 字节，从描述块还原堆描述、资源描述与布局路线，用运行时已经打开的分配建出堆与资源，不调核心层的分配回调。
- 布局由两个前端共用的 `pan_wddm_shared_layout` 计算，创建方与打开方对同一组属性计算逐字节相同的布局。共享纹理的修饰符取 PanVK 查询时交回的那一个，打开方按它重建。

## 两段私有数据与各自的读者

资源级私有数据总长 208 字节：前 56 字节是头部，后 152 字节是描述块。分配级的 `RKG_ALLOC_PRIV2`、私有标志与分配大小不因这段数据改变一个字节。

| 段 | 内容 | 读者 | 用途 |
|---|---|---|---|
| 头部 56 字节 | `RKG_SURF_PRIV` 的布局：魔数、版本、宽高、行距、格式、`BindFlags`、`MiscFlags`、mip、层数、采样数、修饰符 | 内核、D3D 用户态驱动、D3D12 打开方 | 内核建分配时按 `RkgSurfValidate` 核对并记录表面；dwm 的 D3D 用户态驱动按它走现有的打开路径；D3D12 打开方打开 D3D 用户态驱动建的纹理时按它还原 |
| 描述块 152 字节 | 魔数 `'D12S'`、版本 2、结构大小、`flags`、`compat_flags`、堆字段、资源字段、布局字段、恒 0 的 `reserved`、缓冲的 64 位字节数 | D3D12 打开方、D3D 用户态驱动 | 还原堆描述、资源描述与布局；D3D 用户态驱动只在 `CROSS_API` 置位时读它 |

- 头部在二维、单采样、堆的 `CPUPageProperty` 为 `NOT_AVAILABLE`、修饰符为线性的纹理上有效（任意 mip 与层）；修饰符为 AFBC 0x51 时只在该纹理单 mip、单层时有效。线性单 mip、单层与 AFBC 0x51 的头部填好后还要过一次 `RkgSurfValidate`，不过时头部写 0。缓冲、一维与三维纹理、多重采样、u-interleaved、AFBC 的其它变体、CPU 可映射堆上的纹理的头部 56 字节全写 0，内核按"没有描述"记一行限频日志后仍然建分配，全部信息由描述块承担。
- 描述块里的 `flags` 有四位：位 0 `HAS_RESOURCE` 表示带资源描述（不带时只建堆）；位 1 `CROSS_API` 表示 D3D 用户态驱动可以按描述块打开；位 2 `HEAD_VALID` 表示头部是有效的 `RKG_SURF_PRIV`；位 3 `VK_EXPORT` 表示本块由 PanVK 导出 Vulkan 内存时写（不透明句柄只在本驱动内部有效，Vulkan 导入方按它认来源）。`compat_flags` 恒 0，留给 D3D11On12 与 D3D9On12。`reserved`（偏移 136）恒 0，核对拒绝非 0，不另作私有约定。
- 缓冲的真实字节数记在偏移 144 的 64 位 `buffer_byte_size`；32 位的 `width` 记它截到 4294967295 的值。4 GiB 以上的缓冲因此仍带资源描述，D3D12 打开方按 `buffer_byte_size` 建覆盖缓冲。
- 描述块的版本是 2。同一驱动包里的两个写者（D3D12 用户态驱动、PanVK）与三个读者（D3D12 用户态驱动、D3D 用户态驱动、PanVK）一起更新，不存在跨包混用；读者只收版本 2，其余版本写原因"is not 2"拒绝。内核只核资源级私有数据不短于 56 字节的头部，描述块变长不涉及内核。
- 内核不读描述块。它只按前 56 字节判断有没有表面描述；描述块对内核是不透明的字节。

## 为什么每个运行时堆都带

DDI 不告诉驱动谁会被共享：堆标志没有共享位（`D3D12DDI_HEAP_FLAG_*`），资源描述也没有。运行时自己按 `D3D12_HEAP_FLAG_SHARED` 建可共享的内核资源。因此驱动在建的时候无法区分共享与不共享，只能给每个运行时建的堆都带同一段私有数据；是否真的共享由运行时决定。

不带的三种调用：

- 堆描述为空：在已有的堆上放置资源，没有新堆。
- 运行时堆资源句柄 `hRTHeap` 为空：驱动自己建的堆（描述符堆、静态采样器一类），应用不会打开它。
- 堆描述带 `D3D12DDI_HEAP_FLAG_PRIMARY`：交换链缓冲沿用两步建法，头部由可显示计划给出，描述块在可显示资源的入口接在头部之后。

这三种调用交下的两级私有数据、分配大小与私有标志与加入本模块之前逐字节相同。

## 创建的判定与次序

计划由 `d3d12_shared_plan_create` 在 `d3d12_memory_create_heap_and_resource` 建堆之前算一次，次序固定：

1. 堆描述为空或 `hRTHeap` 为空：不算计划，`active` 为假。
2. 堆描述带 `PRIMARY`：不算计划，交给可显示资源的入口。
3. 设备为空：写一行原因，回 `E_INVALIDARG`，不建堆。
4. 只有堆描述：描述块只带堆字段，`flags` 不含 `HAS_RESOURCE`，头部全 0。
5. 堆与缓冲描述都有：描述块带缓冲字段，头部全 0。
6. 堆与纹理描述都有：按纹理入口同一套规则选布局掩码，经后端 `image_query` 取修饰符、图像大小、平面数与"布局与共用函数逐项相同"；再按实际布局决定头部。满足 0x51 一条时先按可显示 AFBC 掩码再查询一次，按交回的 0x51 建。纹理的计划算不出（查询失败或回答不合格、没有架构、布局函数不认这一组属性、视频重建帧字节数算不出、按同一组参数重建的形状没有资源格式）时不挡资源创建：写一次原因行，描述块只写堆一段（`flags` 不含 `HAS_RESOURCE`），资源按普通掩码照建；这样的描述块在打开方按"不带资源"拒绝。深度模板、一维、三维与多采样纹理走同一套掩码与参数，但把查询交回的修饰符、平面数与整幅大小记进描述块、`layout_class` 记 4，不写头部；描述块写完由创建方按 D3D12 核对自核一次，不过时按上面同一做法退回只写堆一段。
7. 纹理不是视频平面格式、也不是行主序描述时，取到修饰符之后再向后端查询一次：这个形状能不能按显式修饰符建（后端表的 `image_explicit_usable` 一项）。判定的条件全部在 PanVK 一侧（`panvk_d3d12_image.c` 的显式修饰符资格核对与 PanVK 的图像格式查询），前端只读回答与原因，不另写条件表。回答"不能"时与第 6 步的计划算不出同一处理：写一条关键行（形状与后端给的原因），描述块只写堆一段、资源按普通布局照建；同一原因只写第一次。回答"能用"时描述块照第 6 步写，建图像时才按显式修饰符路线。行主序描述不查询这一项：它的路线由描述本身定死为线性（见下一段），运行时交来的行主序布局是 WDK 允许的形状（二维、单 mip、单层、单采样、非深度模板），显式线性对它是有效路线。

纹理的 0x51 一条：PanVK 本来会按 AFBC 建，且满足可显示 AFBC 的条件（`d3d12_shared_afbc_displayable`：单 mip、单层、单采样，格式在内核能按 AFBC 建的七种里，D3D11 可共享形状；打开方选路线用同一个函数，见"打开的判定与还原"）。两条都成立时，创建方指定修饰符 `0x0800000000000051`，经现有的可显示 AFBC 路线建；其余情况按 PanVK 的选择。

显式修饰符路线只给第 7 步回答"能用"的纹理：计划里后端对这一形状与修饰符回答过"能用"、记下的修饰符在可共享布局表内（线性、16x16 交错、AFBC 0x51）时，计划与堆对象的共享记录置 `explicit_route`；建纹理时 `d3d12_texture_create_at` 只在这一项为真、且堆上的记录描述的就是本次建的资源（`d3d12_shared_record_is_resource`）时按只含这个修饰符的列表或显式线性建，与计划查询选出的修饰符相同。"就是本次建的资源"以资源与堆在同一次 `pfnCreateHeapAndResource` 调用里建为准（记录只按那一次的资源描述计算），另核类型、格式、宽高、层数与级数相同；放置资源一律不是，即使这几项都相同：记录不记 `SampleDesc` 与 `Flags`，同形状而采样数或 `Flags` 不同的纹理按记录的修饰符建会用错布局。建成之后的核对与"标成不可打开"用同一判据。缓冲与只建堆的记录修饰符为 0，与线性同值，但没有经过后端的回答，不置这一项；放进这种堆的纹理（例如运行时 `CreateHeap` 建堆时一并建的覆盖整个堆的缓冲，之后放置的深度纹理）没有自己的计划，按普通掩码建，不发显式修饰符查询。显式修饰符的查询因此一律先经后端的回答，而后端的回答与 PanVK 查询入口在显式修饰符掩码上的拒绝条件是同一组函数（`panvk_d3d12_image_explicit_bad` 与 `panvk_d3d12_image_buildable_bad`），回答"能用"的建图像信息不会被显式修饰符查询以这些条件拒绝。这条路线的查询、参数核对、放置校验或建图任一步失败时退回普通布局：写一条关键行（形状与 HRESULT，同一 HRESULT 只写第一次），把堆对象的共享记录标成不可按布局打开，换回普通布局掩码重新查询与建立。共享描述不让纹理挡在创建外：只有退回后的普通布局也失败时创建才失败，与其他纹理没有共享功能时相同。记录描述的不是本次建的资源时不标：同一堆里另放资源时没有资源级私有数据可写，堆上的记录是另一个资源的。

行主序描述（`Layout` 为 `ROW_MAJOR`）的计划按运行时交来的 `pRowMajorLayout` 定布局：有这一项时计划与建图都按它的 `RowPitch` 走显式线性修饰符（计划那次查询也用同一掩码与行距，与建成图像是同一份布局），没有时按唯一直线掩码建自然线性布局。行距与 mip 0 的片距由 `d3d12_shared_row_major_pitch` 一个函数求出：行距取 `RowPitch`，没有布局时是一行的字节数按 64 向上对齐；片距是行距 × 块行数（PanVK 的线性布局没有片距填充）。计划、建图与建成后核对都用这一个函数，描述块记的行距就是建成图像的行距。描述块的 `slice_pitch` 仍是层距（多层时的层间距），行主序的片距只记在驱动内的计划与堆记录里；打开方按记下的行距重建图像，片距由行距与块行数得出。

深度模板（资源标志带 `DEPTH_STENCIL`）、一维、三维与多采样（`SampleDesc.Count` 大于 1）纹理按同一组建图参数重建：第 6 步按普通掩码查询一次（与不共享时同一次查询、同一组参数），把查询交回的修饰符、平面数与整幅大小记进描述块，`layout_class` 记 4（见下文"布局类别 4"），`row_pitch`、`slice_pitch` 与 `plane1_offset` 记 0。打开方不按记下的布局建图像，而是按还原的资源描述与堆的 `CPUPageProperty` 用同一组属性重算一遍，建成后要求这三项与描述块逐值相等。因此，运行时的堆上与驱动自建的堆上建的同一张纹理，查询与建立的参数逐项相同，前者只多计划那一次查询；纹理按普通掩码建，可以是 AFBC，不共享的深度缓冲与多采样缓冲不变。理由：

- DDI 不告诉驱动资源是否共享（见上文"为什么每个运行时堆都带"），每个运行时建的提交纹理都要算计划。按布局共享要求描述块的修饰符在可共享布局表内，而表里没有深度格式用的 AFBC 修饰符（开发板上是 AFBC 16x16 SPARSE `0x0800000000000041`）；把每张深度纹理都换成表内的修饰符就要去掉 AFBC，不共享的深度缓冲一起变慢。
- 按同一组建图参数重建不需要改创建方的修饰符：两侧走同一个前端的同一组属性，布局必然相同；建成后逐值比较是防线，两侧装载的驱动不是同一版本时按布局读写会错位 [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:179、:1909]（共享提交资源等于共享隐含堆加资源描述；同一偏移、同一组属性的两个资源即等价资源）[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:6790-6812、:6936-6975]（打开方按记下的描述重建同一张图像）。
- PanVK 的显式修饰符路线只收颜色格式（`panvk_image_get_explicit_mod` 断言图像不是深度模板），这条路不走显式修饰符，也就不受那条限制。
- 形状不是 D3D11 可共享形状（D3D11 不共享深度模板），跨 API 位因此不置；AFBC 0x51 一条也不走，那条路线是给 D3D11 一侧扫描用的。

格式没有资源格式（`DXGI_FORMAT_UNKNOWN` 一类的取值）时不记资源：类别 4 的含义是"打开方按同一组参数必能创建同一张图"，格式认不出时两侧都无法创建同一张图。这时写一行原因（`a texture is shared by rebuilding the same image parameters only when its format has a resource format`），描述块只写堆一段、资源按普通布局照建，打开方按"不带资源"拒绝。类别 4 的描述块写完由创建方按 `pan_wddm_shared_desc_check_d3d12` 自核一次，不过时同样退回只写堆一段（字段、原值与原因取自同一个核对），资源照建。

CPU 可见堆上的深度模板与多采样纹理不做计划查询：建立入口对这两类描述按 `E_NOTIMPL` 拒绝（线性图像无法创建深度模板，也只有 1 采样，判定是 `d3d12_layout_rules_cpu_visible_unsupported`），计划先查一次后端只是一次注定失败的查询。计划按"不带资源"交回，不另写原因行，拒绝的原因由建立入口写出。

二维单采样颜色纹理不走类别 4：它们按可共享布局表里的修饰符记，留给 D3D 用户态驱动按跨 API 位打开；后端答"不能用显式修饰符"时仍按"计划算不出"只写堆一段。视频平面格式有自己的路线，也不走类别 4。行主序描述里只有二维、或带 `pRowMajorLayout` 的走行主序路线；一维与三维的行主序描述写类别 4，描述块的 `layout` 记 `ROW_MAJOR`。原因：运行时把分配信息查询回答的布局填进建立入口的描述（`d3d12_layout_rules_alloc_layout` 对可以创建线性图像、又不是深度模板与多采样的描述回答 `ROW_MAJOR`），一维、三维颜色纹理到达时就是 `ROW_MAJOR` 且不带布局表（开发板实测：`ResourceType=2 Width=256 Flags=0x10 Layout=1`，`ResourceType=4` 32×32×4 同样）；`layout` 是建图参数的一部分，打开方按它取仅线性掩码，与创建方建的是同一张线性图像。

计划由 `d3d12_shared_plan_finish` 收尾：填堆与资源字段；按实际布局填头部；按形状、布局比较与修饰符决定 `CROSS_API`；最后把整段 208 字节打包，交给分配附加项的 `resource_private_data`。分配级 `RKG_ALLOC_PRIV2`、私有标志与分配大小不改。

建成之后，提交纹理由 `d3d12_shared_verify_image` 核对：后端交回的子资源 0 有没有 AFBC 头部必须与计划的布局类别一致；mip 0 行距换到描述块口径后必须等于计划的行距；行主序描述另比 mip 0 的片距（同一个函数交出的值）；图像大小两边用同一个口径——后端交回的整幅大小。计划的 `image_size` 是 `image_query` 按整幅内存要求交回的各平面合计（PanVK 即 `panvk_GetImageMemoryRequirements2` 的求法：各平面"切片起点 + 层距 × 层数"再按 4 KiB 页对齐，取最大）；核对把各平面子资源查询交回的平面起点与层距按同一求法重算，层距里已经含本层全部 mip 的自然字节，4 KiB 对齐就是每平面的页尾：mip 与层不缺项、页尾对齐也不计两遍；视频显式布局没有页尾对齐，按末级末层子资源的自然末尾取。带资源的两平面记录只有视频与类别 4 的深度模板：视频的行距与平面偏移由视频布局给定，只核平面 0 的起点与大小和整幅大小；类别 4 只比修饰符、平面数与整幅大小三项（比较对象是建这张图像所用那一次查询的回答），与打开方按同一组参数重建之后的比较同组，AFBC 类别、行距与整幅重算三段都不适用。核对之前先比堆上记录的资源形状（资源类型、格式、宽高、层数与级数，行主序另比行距与片距）：与本次建的资源不符时不核——同一堆里另放的资源没有自己的资源级私有数据，那份记录是别处的资源的，核不符会把它错误地标成不可打开。核对不符或核不了时不挡资源创建：写一次原因行（计划值、实际值与形状，同一原因只写第一次），把堆对象的共享记录标成不可按布局打开（`has_resource` 清 0，与"描述块不带资源"同一语义——交给运行时的那份描述块不能重写，这一份是本驱动建纹理与同设备打开用的记录）；图像与资源正常建成，分配按现有成功路径收回。

### 布局类别 4：按同一组建图参数重建

布局类别 4（`PAN_WDDM_SHARED_LAYOUT_D3D12_REBUILD`）表示 D3D12 之间按同一组建图参数重建的布局，收可共享布局表表达不了的四类形状：深度模板、一维、三维与多采样纹理。创建方按普通掩码建纹理，把查询交回的修饰符、平面数与整幅大小记进描述块；打开方不按记下的布局建图像，而是按还原的资源描述与堆的 `CPUPageProperty` 用同一组属性重算一遍，建成后要求修饰符、平面数与整幅大小逐值相等。两侧走同一个前端的同一组建图参数，因此不经过"按修饰符显式重建"这条路线，深度模板与多采样纹理保留 PanVK 自己选的布局。

四类形状收在同一个类别上的理由：它们的共同点是可共享布局表的三种修饰符与显式修饰符路线都表达不了（表里只有二维单采样颜色布局，显式修饰符只收二维单采样颜色格式），并且 D3D11 一侧本来就不共享它们（`d3d12_shared_d3d11_shape` 逐条拒绝），跨 API 位对这四类形状本来也置不上，其余三个读者本来就打不开。另设一个类别只是把同一组核对规则写两遍。

- 写者只有 D3D12 用户态驱动。类别 4 的描述块：`flags` 只有 `HAS_RESOURCE`，头部 56 字节全 0，`modifier` / `plane_count` / `image_size` 记查询交回的值，`row_pitch`、`slice_pitch`、`plane1_offset` 为 0，`layout` 为 `UNDEFINED`；`resource_type` 是二维、一维或三维，`sample_count` 是 1、2、4 或 8，`resource_flags` 不加限制（深度模板带 `DEPTH_STENCIL`，颜色纹理带 RT 或 UAV 位）。字段偏移、长度、魔数与版本都不变。
- 读者：只有 D3D12 用户态驱动按它打开（`pan_wddm_shared_desc_check_d3d12`）。另外三个读者（D3D 用户态驱动、PanVK、kmod 的 Vulkan 导入档）走公共核对 `pan_wddm_shared_desc_check`，在布局一节最前按专门的原因拒绝，字段 `layout_class`、原值 4（原因原文见 [reference.md](reference.md)）：D3D11 本来就不共享这四类形状，PanVK 的导入只认可共享布局表里的修饰符，kmod 的 Vulkan 导入档随 PanVK 拒绝。
- 版本仍是 2：结构不变，只多一个类别取值。现有读者遇到类别 4 本来就都拒绝（修饰符不在表内、两平面格式的 `plane1_offset` 为 0、类别不在 0～3 任一处），加上专门的原因只是把话说清楚；同一驱动包里的读者与写者一起更新，没有跨包混用。改成版本 3 要让所有读者一起改版本判定，收益为零。

## 布局协商

共享纹理要在两侧对同一份分配计算逐字节相同的布局。做法是三件事同时成立：

1. **形状**：二维纹理、单采样、不带深度模板、堆的 `CPUPageProperty` 为 `NOT_AVAILABLE`、不带受保护内容、`MipLevels` 1～15、层数 1～2048、不带 `CROSS_ADAPTER`、格式在可打开的集合里。判定是 `d3d12_shared_d3d11_shape`，规则照 D3D 用户态驱动的 `SharedAllocShapeOk` 与 `SharedRejectFor`，重写成 C 纯函数并在单测里按同一组输入逐值对照。
2. **布局**：创建方按 PanVK 实际会用的属性，用两个前端共用的 `pan_wddm_shared_layout` 计算各级偏移、行距、层距与总大小；描述块记下这组属性与结果。打开方用同一个函数重算，要求逐级逐平面相同。`shared_layout_match` 为假时描述块仍然写入，但不置 `CROSS_API`，D3D 用户态驱动会按原因拒绝。
3. **修饰符**：描述块只携带可共享布局表里的三种（见下一节）。PanVK 选了表外的修饰符（AFBC 的其它变体、AFRC 等）时，共用布局函数拒绝，描述块不带资源（只写堆一段），写一行原因，打开方按"描述块不带资源"拒绝。建图像时只有表内修饰符按显式修饰符路线；能不能按这条路线由后端按 PanVK 的条件回答（二维、单采样、颜色格式与 PanVK 的格式查询上限），不由前端按形状判断。

头部的有效性由 `d3d12_shared_head_plan` 按实际布局决定：

- 线性（任意 mip 与层）或 AFBC 0x51（单 mip 单层）的二维纹理写有效头部；单 mip 单层时头部的行距取共用布局函数交回的 mip 0 行距，填好后按最小分配大小过一次 `RkgSurfValidate`，不过时头部写 0。
- u-interleaved、缓冲、一维与三维纹理、多采样纹理：头部全 0。

## 可共享布局表

能写进描述块的修饰符、它们的布局类别、行距口径与行距对齐只有一份定义：`pan_wddm_shared_desc.h` 的 `pan_wddm_shared_mod_table`。描述块核对（`pan_wddm_shared_desc_check`）、两个前端共用的布局函数（`pan_wddm_shared_layout`）、D3D12 建共享资源（`d3d12_shared.c`）与 PanVK 导出、导入（`panvk_ext_mem_win32.h`、`panvk_device_memory.c`、`panvk_image.c`）都查这张表；行距只由 `pan_wddm_shared_wsi_row_pitch`（`pan_wddm_shared_layout.h`）一个函数算。

| 修饰符 | 布局类别 | 行距口径（描述块的 `row_pitch`） | 行距对齐 |
|---|---|---|---|
| 线性 `0x0` | 线性 0（两平面视频格式另记视频线性 3） | 布局的行距 | 64 |
| 16x16 交错 `0x0810000000000001` | u-interleaved 2 | 交错块的行字节除以 16 | 4 |
| AFBC 0x51 `0x0800000000000051`（16x16 超级块、YTR、SPARSE） | AFBC 1 | 超级块列数 × 超级块载荷字节 ÷ 超级块高，16x16 超级块即超级块列数 × 16 × 每像素字节数 | 16 |

- 行距口径与 panfrost 各修饰符的 `get_wsi_row_pitch`（`src/panfrost/lib/pan_mod.c`）相同，唯一行距函数直接调 `pan_image_get_wsi_row_pitch`。
- AFBC 的行距随每像素字节数变化，只有 4 字节像素时等于超级块列数 × 64。宽 64 时 4 字节像素为 256，8 字节像素（`R16G16B16A16_*`）为 512，2 字节像素（`R16_*`、`R8G8_*`、`B5G6R5` 等）为 128，1 字节像素为 64。
- 行距对齐是各口径的行距必然满足的值：线性行距按 64 字节取；交错块的行字节按 64 字节对齐，除以 16 后只剩 4（宽 100 的 `R8` 是 112）；AFBC 是超级块列数 × 16 × 每像素字节数，只能保证 16（宽 100 的 `R8G8B8` 是 336）。描述块核对按表里这一行的对齐核，不统一按 64 核。
- 不扩到 AFBC 的其它变体：D3D11 与 D3D12 两个创建方只建这三种。PanVK 给可导出图像选修饰符时限制到这三种即可覆盖全部格式，AFBC 不收的格式落到交错或线性。
- 内核读的头部 `pitch` 只在线性与 AFBC 0x51 时有效，AFBC 只收每像素 4 字节的七种格式（`RkgSurfAfbcFormatOk`），此时与表的口径相同，等于超级块列数 × 64。

绑定与杂项位的换算（头部与 D3D 用户态驱动打开描述块时用）：`SHADER_RESOURCE`（0x10）→ `D3D10_DDI_BIND_SHADER_RESOURCE`（0x8），`RENDER_TARGET`（0x1）→ `D3D10_DDI_BIND_RENDER_TARGET`（0x20），`UNORDERED_ACCESS`（0x80）→ `D3D11_DDI_BIND_UNORDERED_ACCESS`（0x100）；交换链缓冲另加 `D3D10_DDI_BIND_PRESENT`（0x80）。`MiscFlags` 写 `D3D10_DDI_RESOURCE_MISC_SHARED`（0x2）；交换链缓冲按可显示计划写 0x20002。反向（打开 D3D 用户态驱动建的纹理）：三位逐位换回，另加 `SIMULTANEOUS_ACCESS`（0x8）。

打开方的还原按来源二分：

- 描述块有效时按描述块还原堆描述、资源描述与布局。
- 只有头部有效（D3D 用户态驱动建的表面）时按头部还原二维纹理：宽高、格式、mip、层数取头部，资源标志按反向换算，堆描述按分配大小与 `NOT_AVAILABLE` 填，布局路线取显式线性、隐式线性、AFBC 0x51 或视频线性。
- 两者都无效时写原因拒绝。

否决的三种做法：

- **让 D3D 用户态驱动按自己的规则决定所有共享纹理的布局**。否决的理由：共享候选在创建时无法知道会不会真的被共享，强制按 D3D11 布局会改变所有提交纹理的布局，压制 PanVK 对压缩与交错的选择。
- **只协商线性与 AFBC 0x51，其余共享纹理写原因拒绝**。否决的理由：这样不必改 D3D 用户态驱动，但带 UAV 或多 mip 的 D3D12 共享纹理在 D3D11 一侧打不开，共享因此对这些纹理不成立。
- **前端按形状写一张"能否用显式修饰符"的条件表**。否决的理由：条件随 PanVK 的实现而定。规范允许实现为 `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` 的图像报更小的 `maxMipLevels`（可以为 `1`）与采样数，PanVK 还在显式修饰符路线里按格式、用途位与 GPU 事实判 AFBC 与交错的资格；前端复制一份会在实现变化时与实际能建的范围不一致，而且两处条件不一致时创建会失败。改由后端表的 `image_explicit_usable` 一项调用 PanVK 的同名判定与图像格式查询回答。

## 打开的判定与还原

`ID3D12Device::OpenSharedHandle` 打开成堆还是资源由运行时决定，驱动收到打开调用之前就定了：运行时只读资源的运行时私有数据（`D3DKMT_CREATEALLOCATION.pPrivateRuntimeData`），其中有 D3D12 堆块时按堆块建堆，资源块的内部标志第 1 位置位时交回 `ID3D12Heap`，否则交回堆上偏移 0 的 `ID3D12Resource`；没有堆块时按 D3D11 或旧式描述交回一张二维纹理，按 `ID3D12Heap` 打开回 `E_NOINTERFACE`。D3D12 运行时自己建的共享堆与共享提交资源都写 280 字节的这份数据，别的组件建的分配（例如 Vulkan 导出的内存）要按同一格式写，D3D12 才能打开成堆。格式与依据（开发板上 `D3D12Core.dll` 的公开符号反汇编）见 [Win32 外部内存与同步的设计](../../../vulkan/device-memory/win32-external/design.md#d3d12-怎样打开导出的分配)。打开描述块带 `VK_EXPORT` 的分配时，打开入口第一次写一行本进程装载的 `D3D12Core.dll` 的路径、版本与它在运行时私有数据版本表的哪一档（核实写所依据的那一行；同族修订号写 `same family as <那一行> (only the revision differs)`；表外写 `not in the verified table`，见 [运行时私有数据的版本](../../../vulkan/device-memory/win32-external/platform.md#运行时私有数据的版本)），运行时没有交来资源私有内存时写一行形态不符的原因，两者都不改变打开的结果（同一节）。

`pfnOpenHeapAndResource` 先清两级私有内存，再判受保护资源会话与本进程的堆私有内存；这两条由 `d3d12_memory_area.c` 的入口写原因。其余判定交给 `d3d12_shared_open_plan`，次序固定，一处不合格不再看后面：

1. `NumAllocations` 为 1；`pOpenAllocationInfo` 与其第一项的 `hAllocation` 非空。
2. 资源级私有数据 0 字节、第一项分配私有数据是内核驱动在标准分配查询里写的 `RKG_STD_ALLOC_PRIV` 时，按跨适配器堆还原（见下文"跨适配器堆"），不再看后面各条。分配私有数据不是这种格式时照下一条拒绝。
3. 资源级私有数据长度不小于 56。
4. 分配级私有数据是一份合格的 `RKG_ALLOC_PRIV2`（长度 48、魔数 `'AKGR'`、版本 2、`Size` 非 0、`Alignment` 为 0 或 2 的幂且不小于 4 KiB）。
5. 资源级私有数据恰好 56 字节时按头部还原；不小于 208 字节时按描述块核；介于两者之间拒绝。
6. 描述块按 `pan_wddm_shared_desc_check_d3d12` 逐字段核：标识、堆、资源、布局，布局类别 4 按它自己的规则（与公共核对的结果只在这一类上不同）；堆与图像都要放得进 `RKG_ALLOC_PRIV2.Size`。各字段的取值集合与 WDK 28000 `d3d12umddi.h` 的枚举相同，堆标志与资源标志的已知位就是本驱动建堆、建资源时收下的那一组（`D3D12_HEAP_FLAGS_KNOWN` 0xFE 含 DDI 0115 起的 `0115_IMPLICIT` 0x80；`D3D12_RESOURCE_FLAGS_KNOWN` 0x3FFF），`d3d12_shared_rules.h` 用编译期断言把两边核成相同：建方收下的位，开方一定认得。提交资源的隐含堆带 0x80（开发板上提交纹理是 0xa6），建方置 `CROSS_API` 之前用同一个核对核自己的描述块。
7. 运行时给了资源私有内存（`hResource` 非空）而描述块不带资源（`HAS_RESOURCE` 未置）时拒绝。DDI 的打开入参里没有"运行时是否要资源"的字段，资源私有内存的大小也是驱动自己在 `pfnCalcPrivateOpenedHeapAndResourceSizes` 回答的，驱动只能按描述块判；建出空资源交给运行时，运行时之后按资源调用时没有可用的对象。D3D12 自己建的共享堆带一块覆盖整个堆的缓冲（运行时建 `ID3D12Heap` 时连带建它），PanVK 导出的分配照样写这块缓冲；两者按 `ID3D12Heap` 打开时都经过"堆加缓冲"一路。
8. 还原出的资源类型只收缓冲、二维纹理，以及布局类别 4 的一维与三维纹理（一维与三维只在类别 4 上打开）；带 `CROSS_ADAPTER` 的资源拒；布局类别 4 的头部 56 字节必须全 0（这类描述块不写头部，第一个非 0 字节的偏移写进原因）；描述块带资源而布局类别不是 4、资源标志带 `DEPTH_STENCIL` 的纹理按"不是类别 4 的深度模板描述块"拒绝（本驱动创建的深度模板描述块是布局类别 4，这一条是给不是本驱动写的描述块的防线）；格式要有对应的 pipe 格式，带 `DEPTH_STENCIL` 的描述块按深度模板一侧的代表查。

还原出的布局路线有七种，决定纹理一侧用哪组建图像参数：

| 路线 | 条件 | 建图像参数 |
|---|---|---|
| 显式线性 | 单 mip、单层线性 | 线性修饰符与计划的行距 |
| 隐式线性 | 多 mip或多层线性 | 只含线性修饰符的列表，行距由 PanVK 按同一组属性算 |
| AFBC 0x51 | 修饰符是 0x51，且满足可显示条件（见下文） | 可显示 AFBC 掩码，PanVK 只按这一种修饰符建 |
| AFBC 显式修饰符 | 描述块记 AFBC，不满足可显示条件（多 mip、多层等） | 只含描述块记下的修饰符的显式路线，级数与层数取资源描述，不交行距 |
| 视频线性 | `NV12`、`P010` | 行距、平面数与色度起点取创建方记下的值，不按公式重算 |
| 16x16 交错 | 描述块记 u-interleaved | 只含这一个修饰符的显式路线 |
| D3D12 重建 | 描述块的布局类别 4（按同一组建图参数重建，含一维、三维与多采样） | 按还原的资源描述与堆的 `CPUPageProperty` 算普通掩码，与创建方建这张图时同一组参数；不交修饰符与行距，建成后修饰符、平面数与整幅大小逐值等于描述块 |

AFBC 描述块的两条路线按 `d3d12_shared_afbc_displayable` 区分，判定次序是 mip 级数为 1 → 层数为 1 → 采样数为 1 → 格式在内核能按 AFBC 建的七种里（`RkgSurfAfbcFormatOk`）→ D3D11 可共享形状（`d3d12_shared_d3d11_shape`）。五条都成立时走可显示 AFBC，否则走显式修饰符。创建方选 0x51 的一步调同一个函数，两侧的条件因此相同。理由：

- 修饰符决定排布方式，级数与层数由资源描述给出；修饰符 0x51 本身不限级数与层数。Vulkan 导出方按这个修饰符建出了 7 级与 4 层的图像，打开方按同一个修饰符与同一组属性重建，才能得到同一份布局。
- 可显示 AFBC 掩码只建内核表面描述能描述的形状（单 mip、单层、单采样），PanVK 对多 mip 或多层的描述以 `a displayable image has 1 mip level` 或 `a displayable image has 1 array layer` 拒绝。
- PanVK 的显式修饰符路线对 AFBC 只判 AFBC 资格与内核的 AFBC 格式（`panvk_d3d12_image.c` 的 `panvk_d3d12_image_explicit_unusable`），按修饰符选布局的 `pan_image_test_props` 对 AFBC 不限级数与层数（`pan_mod.c` 的 AFBC 一项只拒多重采样与非二维）；修饰符的 mip 上限按最优 tiling 查询，是完整的 mip 链。规范允许实现为 `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` 报 `maxMipLevels` 为 1 [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:115-125]，PanVK 不这样报。
- 头部来源（D3D 用户态驱动建的表面）的 AFBC 只有单 mip、单层一种，`d3d12_shared_head_open` 对多 mip 或多层的 AFBC 头部按原因拒绝，只走可显示 AFBC。

堆由 `d3d12_heap_open` 用借来的分配建出：

- 大小取 `RKG_ALLOC_PRIV2.Size`，不取描述块的 `ByteSize`。
- `no_mmap` 按分配私有标志：带 `NO_CPU_VISIBLE` 或 `SCANOUT` 时不建 CPU 映射。
- kmod 按 `owned=false` 导入，本进程不拆分配。整个打开（堆与资源）成功之后，打开入口把运行时堆资源句柄 `hRTHeap` 交给堆对象（`d3d12_heap_adopt_open`）；堆销毁时放掉内存对象，再按它调 `pfnDeallocateCb` 关本进程的这次打开。
- `Flags` 含 `BUFFERS` 时在整块内存上建一个 VkBuffer 并登记地址，与建堆入口同一做法。

只有头部的来源（D3D 用户态驱动建的共享面）没有堆描述，堆按运行时给提交资源的隐含堆取值：`Flags` 为 0xa6（三类资源都允许的 0x26 加 `0115_IMPLICIT` 0x80，开发板实测 D3D12 提交纹理的隐含堆就是 0xa6）。头部的纹理可以带渲染目标（`BindFlags` 的 `RENDER_TARGET` 换成资源标志的 `RENDER_TARGET`），只允许非渲染目标纹理的 0x2 与资源标志矛盾。

资源在堆的偏移 0 上建出：缓冲的宽度取描述块记下的字节数；纹理按上表的路线在打开的堆上建图像，建成后核大小不超过分配，再按下文"打开方的核对"核布局。纹理资源的大小取计划记的总长（描述块来源是描述块的 `image_size`，头部来源是分配大小）与查询交回的实际要求中较大的一个，以分配大小为上限。布局核对只要求两份总长按 4 KiB 取整后相同，描述块记的值可以比实际要求小不到 4 KiB（写者记的是不按页取整的总长时）；资源大小是分配信息回答、子资源区间与 AFBC 头部区间核对的上界，不能小于图像的实际占用。超过 4 KiB 的差异已由布局核对拒绝，取较大者不掩盖差异。资源失败时拆掉刚打开的堆，堆失败时只放已打开的内存对象；一切拒绝回 `E_OUTOFMEMORY`，`d3d12_heap_open` 自己的拒绝（堆描述不合格、分配句柄或大小为空、没有内存打开后端）也回它，日志写的返回码与实际一致。

### 打开方的核对

D3D12 打开方、D3D 用户态驱动按描述块打开（[D3D 用户态驱动共享资源的设计](../../../d3d-umd/resources/shared-resources/design.md)）与 PanVK 绑定导入的内存（[Win32 外部内存与同步的设计](../../../vulkan/device-memory/win32-external/design.md)）三处调同一组纯函数（`src/panfrost/lib/pan_wddm_shared_layout.h`），各方不另写行距、层距或总长的比较：

- `pan_wddm_shared_layout_facts_of` 从一份布局取六项事实：修饰符、平面数、平面 0 第 0 级的 WSI 行距、层距（层数大于 1 时平面 0 的 `array_stride_B`，否则 0）、平面 1 起点（两平面时平面 0 的 `data_size_B`，否则 0）、总长（各平面 `data_size_B` 之和）。创建方写描述块用同一组口径（`d3d12_shared_plan_texture` 经 `pan_wddm_shared_layout_recompute`）。
- `pan_wddm_shared_layout_check(desc, facts, diff)`：描述块来源。次序是布局类别不是视频线性 → 修饰符在可共享布局表内 → 修饰符相同 → 平面数 → 行距 → 层距 → 平面 1 起点 → 总长按 4 KiB 取整后相同。总长按取整比的原因：创建方走隐式布局时记的是取整后的值，打开方对单级单层按显式行距落位时 `data_size_B` 不取整，其余各项两者相同。
- `pan_wddm_shared_layout_check_head`：只有头部的来源。头部只记修饰符与第 0 级行距，次序是修饰符相同 → 行距相同 → 总长不超过分配。
- 第一处差异交回字段名、两侧的值与英文原因，打开方按原样写进拒绝行（`<字段>=<记录值> (the shared private data records <记录值>, the layout this process builds has <本进程的值>: <原因>)`）。

D3D12 打开方读不到 PanVK 图像的布局结构，核对分两步，合起来说明"建成的图像就是记下的那份布局"：

1. 建成的图像与共用布局函数对同一组属性计算的布局逐级逐平面相同（后端查询交回的 `shared_layout_match`）。描述块来源与头部来源都要求这一条；不相同时（例如多重采样）本进程按共用函数换算的行距与偏移都不可信，拒绝。
2. 用 `pan_wddm_shared_layout_recompute` 按资源的格式、宽高、层数、级数、建成的修饰符与平面数、建图像时交给后端的显式行距重算六项事实，交上面两个核对函数之一。

视频线性路线不重算：行距、平面偏移与层距由建图像参数照创建方记下的值给定，只核建成的修饰符与平面数与计划相同。

类别 4 的路线（深度模板、一维、三维与多采样，按同一组建图参数重建）也不按共用布局函数重算：这条路线与创建方是同一组建图参数，描述块不记行距、层距与平面偏移；核对只比修饰符、平面数与整幅大小三项，第一处不等时按字段拒绝、拆掉刚建成的图像。三项在两侧走同一个前端、同一组属性、同一版本时必然相同，不相等说明两侧的建图参数或驱动版本不同，按记下的描述读写会错位。

依据：

- D3D12 运行时打开共享资源时（`D3D12Core.dll` 的 `CResource::FinalConstruct`）把 `pfnOpenHeapAndResource` 的返回值交给 `CDevice::ProcessDriverErrors` 的第 1 类处理。这一类只放过 `S_OK` 与 `E_OUTOFMEMORY`（`D3DERR_OUTOFVIDEOMEMORY` 先换成 `E_OUTOFMEMORY`），原样交回应用、设备不移除；`E_INVALIDARG` 在内的其余返回值都调 `NDXGI::CDevice::RemoveDevice`（原因 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`），应用得到 `DXGI_ERROR_DEVICE_REMOVED`（0x887A0005）[参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll（开发板 ARM64X 10.0.26100.9457）的公开符号反汇编，`CResource::FinalConstruct` 调 `CDevice::ProcessDriverErrors`]。x86 的 `D3D12Core.dll`（10.0.26100.9278）的 `ProcessDriverErrors` 有同样的 `D3DERR_OUTOFVIDEOMEMORY` 换算与 `RemoveDevice` 调用。
- 开发板实测：打开入口回 `E_OUTOFMEMORY` 时应用得到 0x8007000e，打开方与创建方的设备都不移除，之后的空提交正常完成。
- D3D10 的 `OpenResource` 同样只允许驱动报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`，其它错误码运行时按驱动的严重错误处理并移除设备 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d10umddi/nc-d3d10umddi-pfnd3d10ddi_openresource.md:80]、[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:15-17、44-45]。

打开入口的 `E_OUTOFMEMORY` 因此表示"这份分配不能在本设备上打开"，拒绝原因只写在驱动日志里。失败的性质（描述块与资源描述不一致、后端无法创建这份布局、后端交回的 HRESULT）不靠返回码区分，由拒绝行写出：打开纹理的拒绝行带计划的路线、修饰符、mip 级数与层数，后端失败时另写后端交回的 32 位 HRESULT（十六进制，不做符号扩展），行的原文见 [reference.md](reference.md)。

打开的堆与资源在驻留、逐出、让出与收回里按它的分配句柄走现有路径，与本进程建的堆同一条路径。只能放在光圈段的判定由打开方从分配私有标志计算（`AllocPrivScanoutOnly`：可显示与不可 CPU 访问两位都带，或带主扫描位），经 `winsys_handle` 与 kmod 的 BO 标志交到驻留管理；D3D12 的 `memory_open` 没有这一信息，传假。

## 跨适配器堆

`ID3D12Device3::OpenExistingHeapFromAddress` 与运行时的自动面包屑缓冲经 KMT 建 `EXISTINGHEAP` 标准分配，再以 `pfnOpenHeapAndResource` 打开它。这一路的资源级私有数据是 0 字节：内核驱动的标准分配查询只写分配级私有数据。第一项分配私有数据是 88 B 的 `RKG_STD_ALLOC_PRIV`，结构定义在内核驱动的 `driver/stdalloc.h`，本模块包含同一份头文件（[标准分配的设计](../../../kmd/memory/standard-allocations/design.md)）。完整的调用次序与依据见[从已有内存建堆](../../memory/existing-heaps/design.md)的"调用次序"一节。

`d3d12_shared_xa_heap_open` 的判定次序：

1. 长度恰好 88、前 48 B 是合格的 `RKG_ALLOC_PRIV2`、`StdMagic` 为 `'RKGS'`；任一条不满足时不是这种分配，回到打开判定的第 3 条（按"资源级私有数据短于 56 字节"拒绝）。
2. 类型 4（GDI 表面）且子类型 7 或 8（跨适配器）；否则按 `RKG_STD_ALLOC_PRIV.GdiType` 拒绝。
3. 格式 0（`UNKNOWN`）；带格式的是跨适配器纹理，按 `RKG_STD_ALLOC_PRIV.Format` 拒绝。
4. 高 1；否则按 `RKG_STD_ALLOC_PRIV.Height` 拒绝。
5. 宽是非 0 的 4 KiB 整数倍，`Pitch` 与 `RKG_ALLOC_PRIV2.Size` 都等于宽；否则按 `RKG_STD_ALLOC_PRIV.Width` 拒绝。
6. 分配私有标志不带 `NO_CPU_VISIBLE` 与 `SCANOUT`；否则按 `RKG_ALLOC_PRIV2.Flags` 拒绝。

条件与内核驱动受理这类分配的条件相同，判定直接调内核驱动同一份 `RkgStdIsCrossAdapter`、`RkgStdIsCrossAdapterHeap`。还原结果：

| 项 | 取值 | 理由 |
|---|---|---|
| 堆大小 | `RKG_ALLOC_PRIV2.Size` | 与本模块其它打开来源相同，取分配的真实字节数 |
| 对齐 | 65536 | D3D12 的缺省放置对齐 |
| 内存池 | L0 | 后备是应用的系统内存 |
| CPU 页属性 | `WRITE_BACK` | 已有内存可由 CPU 访问；映射入口照现有规则按写合并映射 |
| 堆标志 | `BUFFERS` | 跨适配器堆只放缓冲 |
| 资源 | 宽 = 堆大小的缓冲，行主序，带 `CROSS_ADAPTER` | 运行时给了资源私有内存时在偏移 0 建它，可作放置缓冲的基资源 |

- 堆的各项与 vkd3d-proton 对同一 API 的取值一致：`ALLOW_ONLY_BUFFERS | SHARED | SHARED_CROSS_ADAPTER`、`WRITE_BACK`、L0、对齐 64 KiB [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:7568-7577]。
- 分配私有标志 `F_UNCACHED` 原样记进堆；它只影响内核驱动写的 GPU 页表项，不影响 CPU 映射（`no_mmap` 为假）。
- 打开的堆一律由运行时驻留，与别的打开来源相同。
- 资源级私有数据非 0 时不看标准分配的格式，照原有来源判定。

这条路径的七步调用次序、三种内存来源、打开出的堆描述、驻留归属与缓存一致性的结论见[从已有内存建堆](../../memory/existing-heaps/design.md)；本节只写跨适配器堆的判定与还原。

## 所有权与销毁

| 对象 | 谁建 | 谁放 | 说明 |
|---|---|---|---|
| 打开的堆的核心层分配 | 另一进程或另一种 API 的创建方 | 创建方按运行时句柄收回 | 本进程不拆，kmod 导入是 `owned=false` |
| 本进程的这次打开 | 运行时打开时代开，挂在 `hRTHeap` 下 | 堆销毁时按 `hRTHeap` 调 `pfnDeallocateCb` | 只关这一份打开；创建方的分配在所有打开都关掉之后才拆，VidMm 等已排队的命令运行完再关 |
| 借来的 kmod BO | `d3d12_memory_open` 导入 | 最后一次放 BO 只 `Unlock2` | 不拆分配，不释放分配的 GPU 地址 |
| PanVK 内存对象 | 后端 `memory_open` | 堆销毁时的 `memory_free` | 打开的堆只放内存对象 |
| 打开的资源 | `d3d12_resource_open` 或 `d3d12_texture_open` | 资源销毁时放图像或缓冲 | 分配仍归堆 |

- 打开的堆销毁时先拆堆上的资源，再放内存对象，最后按 `hRTHeap` 调一次 `pfnDeallocateCb`；分配计数在打开时不增加，销毁时也不减。
- 打开失败时按相反次序收尾：资源失败拆堆，堆失败只放已打开的内存对象；入口先清零两级私有内存，运行时的拆除调用不会拿未初始化的字段去拆。失败时 `hRTHeap` 不交给堆对象，这次打开仍归运行时，收尾不调 `pfnDeallocateCb`。
- 打开的纹理对象记"打开"与来源；资源标志按计划，只有头部的来源带 `SIMULTANEOUS_ACCESS`。

## 跨适配器与跨节点

- 1006 的 `CrossNodeSharingTier` 显式回答 0（`NOT_SUPPORTED`）：本驱动只有一个节点（`NodeCount=1`），第一次回答写一行原因。
- 1000 与 1060 的 `SupportsRowMajorTexture` 回答假，原因在能力模块：内核驱动不报告跨适配器纹理，运行时不把这类纹理交给没报这一位的驱动。
- 带 `CROSS_ADAPTER` 的缓冲收下，按共享堆上的普通缓冲处理。
- 带 `CROSS_ADAPTER` 的纹理拒绝，原因写明"驱动没有报告 `SupportsRowMajorTexture`，运行时只把跨适配器纹理交给报告了这一位的驱动"。
- `d3d12probe -share` 的记录项：`ALLOW_CROSS_ADAPTER` 的堆与缓冲、跨适配器行主序纹理各写 `hr`；开发板实测堆（缺省与 `CUSTOM` 不可映射）回 `0x887a0005`，缓冲回 `0x80004005`，纹理回 `0x80070057`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 描述块第 2 版：`flags` 增加 `VK_EXPORT`，`reserved` 恒 0 并纳入核对，追加 64 位 `buffer_byte_size` | 来源标记与缓冲大小都要三个读者共用的一份规则；32 位 `width` 装不下 4 GiB 以上的缓冲，原来这类导出只能不带资源、D3D12 打不开 | 保留 `reserved` 第 0 位作 PanVK 的导出标记（公共头写 0，是第二份私有约定）；把缓冲大小放入 `reserved`（同一字段两种含义）；读者同时收第 1 版（同一驱动包里写者与读者一起更新，不存在混用） | `pan_wddm_shared_desc.h` 的 `PAN_WDDM_SHARED_DESC_VERSION`；内核只核资源级私有数据不短于头部（`driver/alloc.c` 的 `PrivateDriverDataSize < sizeof(P)`） |
| 每个运行时建的堆都写资源级私有数据 | DDI 不说明谁会被共享，运行时可能在另一个进程打开任意运行时堆；只在共享调用上写来不及改内核在建分配时读的内容 | 只在运行时带共享标志的调用上写 | [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:923、:192] |
| 头部与描述块分两段，内核只读前 56 字节 | 内核与 D3D 用户态驱动的现有路径按 `RKG_SURF_PRIV` 读；描述块只给两个用户态前端，不必改内核契约 | 把堆与资源描述写入 `RKG_SURF_PRIV` 的保留字段 | `pan_wddm_shared_desc.h` 的头部断言；[参考: docs/d3d-umd/resources/shared-resources/design.md] |
| 两个前端共用一份布局函数 | 同一组属性在两个进程计算逐字节相同的布局，跨 API 才可能打开同一份分配 | 两侧各写一份布局代码，靠单测对照 | `pan_wddm_shared_layout.h` |
| 布局比较逐级逐平面，不比较修饰符 | 修饰符与布局是两件事：同一修饰符可能有不同行距，布局相同也可能修饰符不可携带 | 只比总大小 | 规则头给换算与比较的口径，`shared_layout_match` 字段在 `struct d3d12_texture_info`（`d3d12_device.h`） |
| 打开方按不可信输入逐字段核 | 私有数据跨进程，任何能建共享资源的进程都能改它 | 只核魔数与版本 | [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:192] |
| 三个打开方共用"能否按布局打开"的纯函数，总长按 4 KiB 取整后比相等 | 三处各写比较时口径不对称（D3D12 只核行距与平面 1 起点、取较大的总长，D3D 用户态驱动只核总长不超过，PanVK 另核一份），同一份描述块在三处可能得到不同结论；取整后比相等既容下显式与隐式布局的取整差，又不放过多记或少记一页 | 三处各自比较；总长只核"不超过" | `pan_wddm_shared_layout.h` 的 `pan_wddm_shared_layout_check` |
| 打开一律回 `E_OUTOFMEMORY` | 运行时对打开入口只放过 `S_OK` 与 `E_OUTOFMEMORY`，其余返回值（含 `E_INVALIDARG`）都移除设备；开发板实测 `E_OUTOFMEMORY` 原样交回应用、设备不移除 | 描述块与打开形态不符时回 `E_INVALIDARG`（应用的设备随之被移除） | `D3D12Core.dll` 10.0.26100.9457 的 `CDevice::ProcessDriverErrors` 与 `CResource::FinalConstruct` 反汇编 |
| 深度模板、一维、三维与多采样纹理按同一组建图参数重建，描述块记布局类别 4 | DDI 不告诉驱动资源是否共享，每个运行时建的纹理都过这条计划；按参数重建不改创建方的修饰符，深度模板与多采样纹理保留 PanVK 选的布局，不共享的深度缓冲不变慢；打开方与创建方走同一个前端的同一组属性，建成后按修饰符、平面数与整幅大小三项逐值比较。四类形状共用这一类而不各设一类：可共享布局表与显式修饰符路线对它们同样表达不了，D3D11 一侧同样不共享，另设类别只是把同一组核对规则写两遍 | 这四类形状不按布局共享、描述块不带资源（D3D12 之间打不开，提交纹理打开时回 `E_OUTOFMEMORY`）；每张提交纹理都按去掉修饰符的掩码建，换取 D3D12 之间可以共享 | [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:179、:1909]（共享提交资源等于共享隐含堆加资源描述；同一偏移、同一组属性的两个资源即等价资源）、[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:6790-6812、:6936-6975]（打开方按记下的描述重建）；WDK 26100 与 28000 `um/d3d12umddi.h` 的 `D3D12DDI_HEAP_FLAGS`、`D3D12DDIARG_CREATERESOURCE_0109`（都没有共享位） |
| 跨适配器堆按内核驱动的标准分配私有数据还原，结构与判定共用 `driver/stdalloc.h` | 标准分配只有内核驱动写的分配私有数据，没有本模块的描述块；共用一份定义，两侧的布局与受理条件不会分叉 | 要求内核驱动在标准分配查询里另写 56 字节的资源级头部；或在用户态驱动里另抄一份结构 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1030-1037]（该段在 `#if 1 return E_OUTOFMEMORY; #else` 的 `#else` 分支，不执行；"打开时第一项分配私有数据是这 88 字节、资源级私有数据为 0"是 `[推断]`，上板核对见 [DRED 的测试](../../integration/dred/testing.md)） |
| 打开的分配按借来导入、不拆；堆销毁时按 `hRTHeap` 调 `pfnDeallocateCb` 关本进程的这次打开 | 分配与 GPU 地址归创建方，kmod 拆它会让未完成的访问落到未映射页；但运行时拆堆时不代关本进程的打开，只放内存对象时打开句柄只增不减，要等设备拆掉才关。按 `hRTHeap` 释放只关这一份打开，创建方的分配不受影响 | 只放内存对象、不调 `pfnDeallocateCb`（上一版的做法，开发板上打开句柄只增不减） | 开发板实测：投屏宿主每帧建一张 3317760 字节的共享 NV12，H.264 MFT 在 D3D12 设备上打开两次，约 65 秒 1568 次打开的堆销毁、内核日志没有一次 `close`，约 2.5 GB/min 累积到 `D3DKMTMakeResident` 回 `0xC0000017`；`d3d12_heap.c` 的 `d3d12_heap_adopt_open` |
| 跨适配器缓冲收下、纹理拒绝 | 缓冲在共享堆上按普通缓冲处理没有额外规则；纹理要求行主序纹理能力，本驱动没有报 | 两者都拒，或纹理收下再在建图像时失败 | `d3d12_texture_rules.h` 与 `d3d12_shared_rules.h` |
| 提交纹理在创建时按可共享形状指定 0x51 | D3D11 一侧按 AFBC 打开能省带宽；形状与格式同时满足时布局可在两侧复现 | 所有提交纹理都不按 AFBC | `d3d12_shared.c` 的 0x51 一条；`RkgSurfAfbcFormatOk` |
| 图像大小两边都取后端交回的整幅大小 | 计划的 `image_size` 本就是 `image_query` 交回的整幅内存要求（含每平面 4 KiB 页尾对齐）；核对从各平面子资源的平面起点与层距按同一求法重算即可逐字节可比，mip、层与对齐三项都不缺。"各子资源末尾的最大值"没有页尾对齐，与整幅内存要求不是同一个量 | 核对取 mip 0 的 `offset + size` 与整幅计划比 | `panvk_GetImageMemoryRequirements2` 与 `pan_layout.c` 的 `data_size_B` 求法 |
| 计划失败或核对不符时资源照建、共享记录记为不可打开 | DDI 不区分资源是否共享，每个运行时建的提交资源都过这一条；为了一个可能永远不打开的描述块让普通纹理无法创建，代价不对等。计划失败时描述块只写堆一段；建成后不符时标堆对象的共享记录（已交出的描述块不能重写） | 核对不符时拆图像、回 `E_FAIL`（会导致普通纹理无法创建与设备移除） | `d3d12_shared_plan_create` 的返回值；见上一行的依据 |
| 能否用显式修饰符由后端回答 | 条件随 PanVK 的实现而定：规范允许实现为修饰符 tiling 报更小的 mip 与采样上限，PanVK 还按格式、用途位与 GPU 事实判 AFBC 与交错的资格；后端表的一项调用 PanVK 的同名判定与图像格式查询，前端只读回答与原因 | 前端按形状写一张条件表，或直接发显式修饰符查询并从它的失败里推断 | `panvk_d3d12_image.c` 的 `panvk_d3d12_image_explicit_bad` 与 `panvk_d3d12_image_buildable_bad`（回答与查询、建立两个入口共用）；[参考: ext-src/vulkan-docs/chapters/capabilities.adoc:116-128] |
| 不能用显式修饰符或那条路线失败时按普通布局建 | 共享描述只影响能不能跨 API 打开，不该影响纹理能否创建。不能用时描述块只写堆一段；能用的路线失败时把本驱动一份记录标成不可打开（已交出的描述块不能重写），图像与资源照建 | 不能用的形状直接拒绝创建，或显式路线失败时拆图像回 `E_FAIL` | `d3d12_texture.c` 的 `d3d12_texture_explicit_fallback`；`d3d12_shared.c` 的 `d3d12_shared_plan_create` |
