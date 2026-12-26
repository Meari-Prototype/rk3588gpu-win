# 保留资源的测试

本文件写保留资源在电脑上的两个单测、探针 `-tile` 中建立与能力类的子测试，以及开发板验证记录。做法与理由见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell）。`<构建目录>` 是 mesa 的 x64 构建目录（`build-tests=true`），例如 `mesa\build\a-d12-x64`。

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 平铺套件 | `meson test -C <构建目录> --suite d3d12-tile` | 全部 `OK`（六项；构建目录没有 PanVK 开发库时没有着色器降级一项，五项） |
| 直接运行本模块的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_reserved_test.exe"` | 末行 `d3d12_reserved_test: PASS (0 checks failed)` |
| 直接运行规则头的单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_tile_rules_test.exe"` | 末行 `d3d12_tile_rules_test: PASS (0 checks failed)` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -tile -warp` | 末行 `RESULT pass=17 fail=0 exit=0` |

meson 里的测试名是 `D12-TILE-RSVD (reserved)` 与 `d3d12_tile_rules_test`，都在 `d3d12` 与 `d3d12-tile` 两个套件里。驻留表的写入、两条队列交错写表、销毁时驻留表先于零页放与零页清零由同一套件里的 `D12-TILE-TIER2 (residency)` 覆盖，分组见[层级 2 语义](../tier2/README.md)。

### D12-TILE-RSVD (reserved)

设备用假后端与假运行时的核心层回调建出。假后端记下稀疏一节每次调用的入参与次序，按用例给出稀疏布局与完成点的回答。

| 分组 | 覆盖的内容 |
|---|---|
| 填表 | 按区填表后 `pfnCreateHeapAndResource`、`pfnGetMipPacking` 等入口就位 |
| 保留缓冲 | 开发板实测的入参（`ResourceType=1 Width=200000 Flags=0x90 Layout=1`）：建立入口不调绑定、资源在待做链表上；`pfnGetMipPacking` 两个数为 0；队列 Q 第一次提交时以点 0 为同步点绑 4 块到零页的偏移 0，再提交；销毁先等零页绑定的完成点再拆稀疏对象，销毁里没有绑定调用 |
| 缓冲的块号空间拒绝 | `Height=2` 的缓冲描述：稀疏缓冲建得出、块号空间拒绝时返回 `E_INVALIDARG`，不带回 `S_OK` |
| 纹理 A | 开发板实测的入参（`ResourceType=3 Width=1024 Height=1024 MipLevels=11 Format=28 Flags=0x10`，`Layout=2`）；假后端的尾从第 4 级起、偏移 85 × 64 KiB、大小 7 × 64 KiB：标准级 4 级、打包级 7 级、打包起始块 85、每切片 7 块；第 0～3 级是图像区域，第 4 级起是尾内的不透明区间；零页绑定先 85 个图像区域、再 7 个不透明区间，第二批排在第一批的完成点之后 |
| 纹理 BC1 | 开发板实测的入参（`Format=71` 即 `BC1_UNORM`、`Width=2048 Height=2048 MipLevels=12`、`SampleDesc.Count=1`、`Layout=2`）；假后端按 PanVK 64 KiB 交错布局的回答：块 512×256、尾从第 3 级起、偏移 0x2a0000、大小 0x90000、步长 0x330000。层级 1 与层级 2 各建一次，期望相同：建成，总块数 51，标准级 3 级 `4x8@0`、`2x4@32`、`1x2@40`，`pfnGetMipPacking` 回答 9 个打包级、9 块；块 0～41 是 512×256 的图像区域，块 42～50 是尾内的不透明区间、资源偏移为块号 × 64 KiB；零页绑定先 42 个图像区域、再 9 个不透明区间 |
| mip 尾比规则早 | 512×512 RGBA8 3 级，尾从第 2 级起、偏移 20 × 64 KiB：第 0、1 级是图像区域，第 2 级按尾的偏移绑成不透明区间，0 个打包级。尾的四项是构造的输入（PanVK 对这张纹理不报尾），核对 P < R 一支的换算 |
| mip 尾比规则晚 | 1024×512 5 级：规则在第 3 级起打包，尾从第 4 级起；标准级 0～3 为 32 + 8 + 2 + 1 块，第 4 级一个打包块。尾的四项是构造的输入（PanVK 对这张纹理报第 3 级起），核对 P > R 一支 |
| mip 尾对不上 | 偏移不一致、大小不够等：拒绝，原因行写出尾的四项与规则的三项 |
| 由后端回答决定的拒绝 | 512×512 RGBA8 3 级为底，六种情形各返回 `E_INVALIDARG`，原因行的字段与取值逐项断言：4 倍采样；稀疏格式不支持与块形状不同；尾起点大于级数；尾起点等于级数而尾大小不为 0；尾起点小于级数而尾大小为 0；共用一段尾而 `DepthOrArraySize=2` |
| 数组与打包级 | 层级 1：1024×1024 11 级、`DepthOrArraySize=2` 拒绝（7 个打包级，打包起点 4），数组大小 1 建成；512×512 3 级的数组没有打包级，建成；384×384 2 级的数组拒绝（1 个打包级，打包起点 1）。层级 2：384×384 2 级的数组建成；1024×1024 11 级的数组拒绝 |
| 描述 | 纹理收 `Layout=0` 与 `Layout=2`，行主序与标准交错拒绝；缓冲只收行主序；视频、受保护内容与加速结构标志拒绝；三维纹理、96 位格式与视频格式拒绝，三维的原因写出三维块形状一句；64×64×32 的 `R8G8B8A8_UNORM` 三维保留资源同一拒绝 |
| 建立后不经队列销毁 | 假后端没有收到绑定与等待，建拆计数配平；此后的队列提交不调稀疏一节、不查点 |
| 次序 | Q 先提交一次（点 1），再建两份资源；Q 的第二次提交执行绑定，同步点是 1，链表头是后建的纹理，设备记下（Q，97）；另一条队列 R 提交前先查 Q 的完成点，已完成：摘掉记录、不发 GPU 等待；R 再提交一次不查点；绑过之后销毁时等待在拆稀疏对象之前，拆稀疏对象在放零页之前 |
| 跨队列 GPU 等待 | 三条队列 Q、R、S，非 0 的点都不完成。Q 绑缓冲 4 块（点 4）、提交点 5，记下（Q，4）。R 提交：查一次（Q，4），在 R 上 GPU 等它，R 的点 0 → 1，等待在提交之前，查询只多一次（没有 CPU 轮询），记录保留；R 再提交只查不等；Q 自己提交不等。R 再执行一份绑定，设备有两条记录；S 第一次提交对两条各等一次，S 的点 0 → 1 → 2。点都完成后下一次入口摘掉两条记录 |
| 视频队列取初始化点 | 两条记录（队列 A 点 7 未完成、队列 B 点 3 已完成）：只交出（A，7），B 的记录摘掉；同一版再取为空；另一个上下文的序号单独记，同一条记录再交给它一次；A 改写点 9 后再取得（A，9）；回调回 `E_FAIL` 时返回它、序号不变，恢复后重新交出；点都完成后记录摘掉；点查询失败回其返回码并写原因；链表上有待做绑定时写一行原因；参数为空回 `E_INVALIDARG` |
| 视频列表的立即写入写保留缓冲 | 层级 2，解码列表的 `pfnWriteBufferImmediate` 写保留缓冲块 1（NULL 块）偏移 `0x40`，三种模式各一遍：伴随段命令缓冲里依次是写入（稀疏缓冲、偏移 `0x10040`）、屏障、零页的 64 KiB 填 0、屏障（`MARKER_OUT` 另在写入前一道屏障）；同一次调用两项都写这份资源只填一次；写到堆里的提交缓冲只录写入；层级 1 只录写入 |
| 跨队列 GPU 等待失败 | 假后端让 GPU 等待回 `E_FAIL`：R 的入口不提交、点不变，置移除并报一次 `D3DDDIERR_DEVICEREMOVED`，原因行写出点 4 与返回码 |
| 绑定失败而已排出一部分 | 缓冲 4 块排出 2 块后回 `E_OUTOFMEMORY`（完成点 2）：队列的点写回 2，记录（Q，2），这一批不交、不置移除；重试的同步点是 2、完成点 6、提交点 7 |
| 先拆队列再销毁资源 | 拆 Q 之前查资源记录的点（一次未完成、一次完成）；再销毁资源时不查点、不访问已拆的 Q |
| 初始化点的队列被拆 | Q 执行绑定后点未完成，设备记下（Q，4）；拆 Q 先等这个点再清记录；R 提交时不查点 |
| 执行绑定时失败 | 内存不足（一块都没排出）：只报告 `E_OUTOFMEMORY`、不置移除，队列的点不动，这一批不交，资源留在链表上；重试时第二批失败、一块都没排出：队列的点写回第一批的完成点 85，置移除，按认领报告一次 `D3DDDIERR_DEVICEREMOVED`；已移除的设备不再执行绑定，销毁先等点 85 再拆 |
| 拆设备 | 链表上仍有资源：摘下、写一行个数；之后销毁资源不绑定、不等待 |
| 销毁等待 | 块映射入口在同一队列 Q 上记下点 7，大于零页那一批的点，Q 这一项取 7；销毁先等它，再拆稀疏对象，最后放零页 |
| 格式位与质量档 | `R8G8B8A8_UNORM` 报告 `TILED` 位，`R32G32B32_FLOAT` 不报告；4 倍采样的平铺质量档在 `sparseResidency4Samples` 为假时为 0，写一行原因 |
| 层级为 0 | 建立拒绝，返回 `E_INVALIDARG` |
| `pfnGetMipPacking` 对非保留资源 | 两个数写 0，写一行原因 |
| 保留缓冲接入现有路径 | GPU 地址、后端缓冲（稀疏对象、偏移 0）、分配信息（0 字节、64 KiB 对齐）、驻留与逐出跳过并写原因、收回、原始 SRV 与 UAV、两个缓冲拷贝入口、原始 UAV 清除、屏障 |
| 按地址写的两个入口 | 层级 2，开发板实测的保留缓冲入参（`Width=200000 Layout=1`，`Flags` 换成 `0x10` 即不带三种可写标志）：建成后查找表多一条，`[地址, 地址 + 0x40000)` 命中稀疏缓冲与资源本身；`WriteBufferImmediate` 的目的在偏移 `0`、`0xFFFC` 与跨块界的 `0x10000`，模式依次 `DEFAULT`、`MARKER_IN`、`MARKER_OUT`，`cmd:update_buffer` 的缓冲是稀疏缓冲、偏移相同，写记录含这份资源一次；偏移 `0x40000` 越过资源末尾，按 `is not inside any created buffer, the parameter is skipped` 跳过；写到堆里的提交缓冲不记。`SOSetTargets` 的窗口与填充大小都在保留缓冲里、只有窗口在、只有填充大小在各记一次，都在堆里不记，`SizeInBytes=0` 的视图槽未绑定、不记；层级 1 照录、不记；销毁后不再命中，表回到用例前的条目数 |
| 保留纹理接入现有路径 | 视图表按稀疏图像初始化、分配信息（`Layout=2` 时 0 字节）、SRV、UAV、RTV、DSV、两个纹理拷贝入口、整张 UAV 清除、丢弃、解析拒绝、屏障；销毁先拆视图再拆稀疏图像 |

输入值的取法：保留缓冲、纹理 A 与纹理 BC1 的建立入参按开发板实测原样输入（[platform.md](platform.md) 的"建立入口的入参"与"建立失败时运行时移除设备"）。`Layout` 输入 `D3D12DDI_TL_UNDEFINED` 与 `D3D12DDI_TL_64KB_TILE_UNDEFINED_SWIZZLE` 两种开发板实测值，另输入行主序与标准交错。稀疏布局由假后端给出：纹理 A 与纹理 BC1 的尾起点、偏移与大小取 PanVK 64 KiB 交错布局的回答（PanVK 一侧的 `panvk_sparse_mip_tail` 单测逐项核对同一组读数），期望值由脚本按布局与 D3D12 规则计算；其余用例的尾是构造的输入。

### d3d12_tile_rules_test

只 include `d3d12_tile_rules.h` 逐值输入，不建设备。期望值按规则算出。

| 分组 | 覆盖的内容 |
|---|---|
| 块形状 | 缓冲 65536×1×1；8/16/32/64/128 位的单采样与 4 倍采样；BC1/BC4 与其余 BC；拒绝 96 位、带模板、视频格式、三维与一维、2 倍采样、128 位配 4 倍、BC 配 4 倍 |
| 块号空间 | A～E 五张纹理按层级 1 与层级 2 各核一遍；B（300×200）层级 1 标准级 0 个、打包级 9 个，层级 2 标准级 1 个（6 块）；多切片数组每切片标准块后紧跟本切片打包块；总块数超过 `UINT32_MAX` 拒绝 |
| 区域与范围 | 映射的三个用例、API 的四种缺省、多切片与打包级、拒绝情形（在[块映射的测试](../tile-mappings/testing.md)中列出） |
| 打包段整体 | 打包 1 块与 2 块的资源；第二切片局部映射拒绝 |
| `CopyTiles` 的计划 | 线性布局与每块像素盒（在[块拷贝的测试](../copy-tiles/testing.md)中列出） |
| DDI 枚举的边界 | 按头文件输入 `D3D12DDI_TL_UNDEFINED` 与 `D3D12DDI_TILE_RANGE_FLAG_NONE` |

## 探针 -tile 的建立与能力类子测试

`d3d12probe -tile` 的子测试、输出行与判定的完整写法见 [12_x 能力探针](../../testing/probe-12x/README.md)的"子命令 -tile"。与本模块的建立与能力相关的六项：

| 项 | 核对的内容 |
|---|---|
| `tile_caps` | `TiledResourcesTier`、五种格式的 `TILED` 位、4 倍采样平铺质量档 |
| `tile_create_buffer` | 200000 字节保留缓冲：`num_tiles == 4`、`NumPackedMips == 0` |
| `tile_create_tex_a` | 1024×1024 `R8G8B8A8_UNORM` 11 级：块形状 128×128×1，前 4 级 `8x8@0`、`4x4@64`、`2x2@80`、`1x1@84` |
| `tile_create_tex_c` | 2048×2048 `BC1_UNORM` 12 级：块形状 512×256×1，前 3 级 `4x8@0`、`2x4@32`、`1x2@40` |
| `tile_create_tex_d` | 512×256 `R16G16B16A16_FLOAT` 10 级：块形状 128×64×1，前 3 级 `4x4@0`、`2x2@16`、`1x1@20` |
| `tile_create_tex_e` | 4096×4096 `R8_UNORM` 13 级：块形状 256×256×1，前 5 级 `16x16@0`、`8x8@256`、`4x4@320`、`2x2@336`、`1x1@340` |

另有两项核对按 GPU 地址写保留缓冲（"地址查找表的登记"，[design.md](design.md)）。两项用同一形状的保留缓冲：两块（128 KiB），块 0 映到一块 64 KiB 的堆，块 1 为 NULL，不带可写标志。

| 项 | 核对的内容 |
|---|---|
| `tile_reserved_write_immediate` | 第一次执行在块 0 与块 1 的偏移 `0x40` 各 `WriteBufferImmediate` 一个值（`0x12345678`、`0x9ABCDEF0`），第二次执行把两处拷回：块 0 读回 `0x12345678`；块 1 层级 2 判读回 0，层级 1 只记读数（行尾 `(not_judged)`）。软件适配器（WARP）上只写块 0：电脑上实测 WARP 在立即写入写 NULL 块时进程访问违例（退出码 `0xC0000005`），行里写 `null_tile_write=0` |
| `tile_reserved_so` | 着色器与流输出声明沿用 `-gts` 组的 `gts_so_vs`（步长 24），拓扑换成点：捕获窗口 64 字节在保留缓冲的偏移 0，填充大小在偏移 `0x100`，都在块 0。画一个点，窗口第 0～5 个双字是顶点 0，其余保持 `0xCDCDCDCD`，填充大小 24 |

全部子测试离屏运行，不开窗口，没有可见画面。

## 开发板上的检查

以下各项待开发板验证。两个架构各运行一次，`RK_D3D12_LEVEL=11_0`。

1. 运行 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_TILED_TIER='1'; .\d3d12probe.exe -tile`，详细日志打开。结果：上表六项 `PASS`，`tile_create_*` 都是 `removed=0x00000000`；`TEST tile_create_tex_c PASS`，该项的输出行块形状 `512x256x1`，前 3 级 `4x8@0`、`2x4@32`、`1x2@40`；没有 `device removed by tile_create_tex_c` 行；末行 `RESULT pass=<n> fail=0 exit=0`（项数按同一探针在 WARP 上的读数核对）。
2. 核对同一次运行的日志：驱动日志没有 `reserved texture … rejected: Format=71` 行，探针输出没有 `sparse residency not reported (object=image format query format=133` 行；每份保留资源一行 `reserved <buffer|texture> … created`；第一次提交的入口有一行 `reserved resource(s) bound to their zero pages after point …`；没有 `field=after value=NULL` 与 `HRESULT 0x80004005` 的绑定拒绝行；内核日志 E 行 0、故障 0。
3. 核对 `pfnGetMipPacking` 的行数与调用时机，写进 [platform.md](platform.md)。
4. 不设 `RK_D3D12_LEVEL` 再运行一次，记下核心级设备上的结果。
5. 按地址写保留缓冲：同一环境运行 `.\d3d12probe.exe -tile`，`TEST tile_reserved_write_immediate PASS` 与 `TEST tile_reserved_so PASS`，末行 `fail=0`；驱动日志没有 `is not inside any created buffer` 行。层级 2 时（`RK_D3D12_TILED_TIER='2'` 且设备报层级 2）`tile_reserved_write_immediate` 行的 `null_tile=0x00000000`。

判读：

| 现象 | 先查 |
|---|---|
| `tile_create_*` 为 `hr=0x887a0005 … removed=0x887a0020` | 建立入口的拒绝行（运行时把建立失败转成设备移除） |
| `tile_create_tex_*` 的块数或起始块号不符 | mip 尾的原因行与 `pfnGetMipPacking` 的两个数 |
| 第一次提交后设备移除 | 零页绑定的失败行与 PanVK 的 `sparse page table update refused` 行 |
| 提交入口长时间不返回 | 入口不在 CPU 上等页表更新；先查系统节流（排队的页表更新超过 128 项，见 design.md 的"已知限度"）（视频队列提交前不在 CPU 上等初始化点，改为在组的上下文上 GPU 等） |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板 |
