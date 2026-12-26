# 细分模拟的测试

本文件写测试程序 `vkgeom` 的细分组、判据、在电脑上运行的方法与验证记录。

- 文档号：`VK-GTS-TESS`。

## 测试程序 vkgeom 的细分组

`mesa\tests\vkgeom\vkgeom.c` 是零依赖的离屏 Vulkan 程序，画布固定 64×64，颜色附件用 `R8G8B8A8_UNORM`，读回后逐像素比对。细分组的开关是 `-tess`，共 28 项（`vkgeom.c` 的 `tess_names`）。不给选择开关时运行全部六组（几何 12、变换反馈 9、统计 7、光栅化 25、顶点阶段副作用 5、细分 28），共 86 项。

每项打印一行 `TEST <名字> PASS|FAIL|SKIP`，最后一行的格式是 `RESULT pass=<p> fail=<f> skip=<s> exit=<码> device="<名字>"` [参考: mesa/tests/vkgeom/vkgeom.c:544]。

### 28 项

| 项 | 覆盖什么 | 判据 |
|---|---|---|
| `tess-domain-tri` | 三角形域，三个外层与内层级别都是 4，补丁是 (8,8)、(56,8)、(32,56) | 补丁三角形内部是补丁颜色，补丁外是清屏色；边界 1 像素不判 |
| `tess-domain-quad` | 四边形域，级别 4，补丁是 (8.5,8.5)～(56.5,56.5) | 方块内部是补丁颜色，外面是清屏色 |
| `tess-domain-isoline` | 等值线域，级别 4 | 画面中列上正好 4 行有颜色，行距相等，行号在补丁内，行与行之间是清屏色 |
| `tess-point-equal` | 四边形域，等距间隔，多边形模式 `POINT`，级别 5.4 与 6.4 各画一次 | 有颜色的列数与行数分别是 7、8（每边 6、7 段） |
| `tess-point-frac-even` | 同上，分数偶数间隔 | 分别是 7、9（每边 6、8 段） |
| `tess-point-frac-odd` | 同上，分数奇数间隔 | 分别是 8、8（每边 7、7 段） |
| `tess-level-0` | 三角形域，级别 0 | 整幅是清屏色：级别 0 不产生图元 |
| `tess-level-half` | 级别 0.5 | 画满补丁：等距间隔的级别下限是 1，0.5 被钳到 1 段 |
| `tess-level-1` | 级别 1 | 画满补丁 |
| `tess-level-64` | 级别 64（`maxTessellationGenerationLevel` 小于 64 时跳过） | 画满补丁 |
| `tess-level-clamp` | 级别取设备的上限与上限加 1，各画一次，查 TES 调用数 | 两次的调用数相同且不为 0：多出的级别被钳到上限 |
| `tess-level-nan` | 三个外层与内层级别都是 NaN | 接受"不出图元"与"与级别 1 相同"两种结果，打印实际是哪种 |
| `tess-tcs-patch` | 三个补丁并排，外壳着色器从每个补丁自己的控制点算级别与颜色：0 号级别 0，1、2 号级别 4 | 左补丁是清屏色，中间补丁是红，右边补丁是绿 |
| `tess-winding-lower-left` | 同一个四边形补丁（级别 1，两个三角形）、开背面剔除、正面按逆时针判，域原点 `UPPER_LEFT`（缺省）与 `LOWER_LEFT` 各画一次；后者链 `VkPipelineTessellationDomainOriginStateCreateInfo` | 两次里正好一次画满补丁、另一次整幅清屏：域原点只改绕向的解释，同一个补丁在两个原点下的屏幕朝向相反。哪次可见由实现的坐标约定定，只判"两次不同、可见的那次画满补丁"，并打印是哪种 |
| `tess-winding-declared` | 同一个四边形补丁（级别 1，两个三角形）、开背面剔除、正面按逆时针判、域原点缺省 `UPPER_LEFT`，域着色器声明 `ccw`（`tess_quad.tese`）与 `cw`（`tess_quad_cw.tese`）各画一次。两次在同一帧、同一渲染通道里画：左补丁声明 `ccw`、右补丁声明 `cw` | 一次画满补丁、一次全剔除：两个补丁只差声明的绕向，屏幕朝向相反。规范给定 `UPPER_LEFT` 下声明 `ccw` 的那次可见，判据按规范判并打印实际是哪种 |
| `tess-patch-size-1` | 补丁 1 个控制点：外壳着色器 `tess_tesc1.tesc`（输出补丁 1 个）、管线 `patchControlPoints = 1`、绘制 1 个顶点；域着色器 `tess_fixed.tese` 不看控制点 | 画布上固定画 (16,16)～(48,48) 的方块，内部是补丁颜色、外面是清屏色 |
| `tess-patch-size-32` | 同上，控制点 32 个：`tess_tesc32.tesc`、`patchControlPoints = 32`、绘制 32 个顶点（要 `maxTessellationPatchSize` 不小于 32，否则跳过并写取值） | 与 1 个控制点那次相同 |
| `tess-gs` | 细分接几何着色器，两种输入图元各画一次：三角形域级别 1（1 个三角形），等值线域级别 4（16 条线段） | 三角形那一次只有补丁重心 (32,24) 处一个 6×6 方块；线段那一次 16 个方块，每列 4 个，列位置在 x = 14.5、26.5、38.5、50.5，四列的行位置相同 |
| `tess-xfb` | 等值线域级别 4 加流输出 | 查询是 16 个图元、16 个需要的图元；缓冲里 32 个顶点（每条线段写 2 个），x 落在 5 个等距的列上，各列计数 4、8、8、8、4，y 有 4 个不同取值且在补丁内，第 33 个槽没被写过 |
| `tess-indirect` | `vkCmdDrawIndirect`：补丁数 3、实例 1、首顶点 3 | 画出第二个补丁（绿三角形）；画错补丁时是第一个补丁的红色小三角形或清屏色 |
| `tess-indirect-overflow` | 同一渲染通道里两笔 `vkCmdDrawIndirect`：第一笔补丁 (4,4)、(28,4)、(16,28)（红色）4194304 个实例，顶点输出至少 3 × 4194304 × 16 字节 = 192 MiB，超过 PanVK 的 64 MiB poly heap；第二笔补丁 (36,36)、(60,36)、(48,60)（绿色）1 个实例 | 绿色补丁逐像素正确；红色补丁处要么整块是红色（驱动画了这一笔），要么整块是清屏色（驱动丢弃了这一笔），打印 `the first draw (...) was drawn` 或 `was dropped`；画面上没有别的颜色。PanVK 的 setup 内核在 GPU 上丢弃第一笔（驱动没有 CPU 一侧的日志行），丢弃时软件顶点着色器不运行任何线程；开发板上另看内核日志，页错误为 0 |
| `tess-stats` | 管线统计的两项：第一次 1 个补丁、级别 1，第二次 2 个补丁 × 2 个实例、级别 4 | TCS 补丁数是 1 与 4（精确值）；TES 调用数分别是 3 与 60 的 1～4 倍（规范允许实现多执行）[参考: mesa/tests/vkgeom/vkgeom.c:4679-4690] |
| `tess-instances-big` | 一次绘制 524288 个实例，每实例一个 4 控制点的四边形补丁（控制点是单位方格的四个角）。顶点段把 `gl_InstanceIndex` 交给外壳段；外壳段给每 64 个实例里的最后 8 个级别 1、其余级别 0，并把画出来的 65536 个补丁按序号排成 256×256 格，每格四分之一像素，铺满画面 | 整幅 64×64 都是补丁颜色。某一段实例没有执行、或外壳段取得的实例号不对时，对应的格是清屏色 |
| `tess-indirect-line` | 三角形域级别 4 的一个补丁 (8,8)、(56,8)、(32,56)，多边形模式 `LINE`。同一条管线先用 `vkCmdDraw`、再用 `vkCmdDrawIndirect`（补丁数 3、实例 1、首顶点 0）各画一次，各读回一次 | 两次都不是空画面（整笔丢弃时间接那次全是清屏色），且逐像素相同：间接细分同样接多边形模式几何着色器画线框，按填充画或按填充判的驱动两次读回不同。打印两次的有色像素数 |
| `tess-clip-tes-only` | 四边形域级别 4，补丁 (8.5,8.5)～(56.5,56.5)。顶点着色器 `tess_vs.vert` 不写裁剪距离，域着色器 `tess_quad_clip.tese` 把 NDC 的 x 写进 `gl_ClipDistance[0]` | 只有 (32,8.5)～(56.5,56.5) 是补丁颜色，左半幅是清屏色（边界 1 像素不判）；打印左半幅的有色像素数，应为 0。片元阶段判裁剪的个数取错阶段（取顶点着色器的 0 个）时，左半幅不被裁掉 |
| `tess-primid-fs` | 细分之后的图元号，像素段那一路：三个三角形补丁并排（(2,8)、(20,8)、(11,56) 等，同 `tess-tcs-patch` 的位置）、2 个实例，级别 1，三角形域。域着色器 `tess_primid.tese` 只插值位置，片元段 `tess_primid_fs.frag` 读 `gl_PrimitiveID` 定颜色 | 补丁 p 的颜色 R = (p % 3) × 0.25 + 0.25、G = 0.25、B = 0（R 的字节取值是 64、128、191）。像素段读到光栅图元的序号时三个补丁同色或错色，逐像素比对报错 |
| `tess-primid-gs` | 同一场景接几何段（要 `geometryShader`）：几何段 `tess_primid_gs.geom` 直通三角形并把 `gl_PrimitiveIDIn` 写成颜色，片元段是公共的 `geom_fs` | 与 `tess-primid-fs` 相同的三个补丁颜色：几何段读到全局调用号（改动前的现象）时颜色错 |
| `tess-indirect-gs` | 间接细分接几何段（要 `geometryShader`）：`vkCmdDrawIndirect` 画三个三角形域级别 1 的补丁（补丁数 3、实例 1，位置同 `tess-primid` 的场景），几何段是 `tess_gs.geom`（与直接绘制的 `tess-gs` 同一个模块），在每个补丁的重心画 6×6 方块，颜色取各补丁自己的 | 三个补丁的重心 (11,24)、(31,24)、(51,24) 各有一个 6×6 方块，颜色分别是各补丁的红、绿、蓝，方块之外都是清屏色。间接细分不接几何链的驱动整笔丢弃这次绘制，画面全是清屏色 |

### 级别与间隔的取值

`-tess` 把细分级别放在推常量里（`tess_pc`：4 个外层、2 个内层，共 32 字节），外壳着色器写进 `gl_TessLevelOuter` 与 `gl_TessLevelInner`；同一个着色器模块因此能测任意级别。测过的取值：

| 项 | 级别 | 覆盖的取值 |
|---|---|---|
| 三个域 | 4 | 三个域、域着色器里的绕向 `ccw` |
| 绕向项 | 1 | 域原点 `UPPER_LEFT` 与 `LOWER_LEFT` 两种（管线状态）；声明的绕向 `ccw` 与 `cw` 两种（域着色器） |
| 补丁控制点数 | 2 | 1 与 32 个（另有用例用 3 与 4 个） |
| 三项点模式 | 5.4、6.4 | 三种间隔；点模式 |
| 级别项 | 0、0.5、1、64、上限加 1、NaN | 规范里的边界值 |

三种间隔的每边段数按"级别向上取到最近的整数、偶数或奇数"算，列数是段数加 1：

| 间隔 | 级别 5.4 | 级别 6.4 |
|---|---|---|
| 等距（`equal_spacing`） | 6 段、7 列 | 7 段、8 列 |
| 分数偶数（`fractional_even_spacing`） | 6 段、7 列 | 8 段、9 列 |
| 分数奇数（`fractional_odd_spacing`） | 7 段、8 列 | 7 段、8 列 |

两个级别合起来三种间隔互不相同，同一项里两次绘制因此能分开它们。

### 判据的取法

- 补丁控制点按像素坐标给，位置在域着色器里插值成 NDC。四边形补丁取在像素中心（`i+0.5`）上，等距间隔的细分顶点正好落在像素中心，点模式下一个顶点一个像素。
- 点模式数"有颜色的列数与行数"，不数像素：顶点落在像素边界上时由光栅化的左上规则挑一个像素，列数不受影响。
- 等值线域的行位置只判"4 行、行距相等、在补丁内"：级别 4 时线画在 v = i/4（i = 0～3）还是 v = i/3，规范没有规定到这一层，电脑上的两台设备都按前者，判据不依赖它。
- 三角形域只判补丁画满、补丁外是清屏色，不判内部三角形的划分。
- NaN 级别的行为规范未定义。电脑上的两台设备都不出图元；判据接受"不出图元"与"与级别 1 相同"两种，打印实际是哪种，便于上板对照。
- TES 调用数按规范允许的范围判：每个域点至少一次（三角形域级别 n 有 `(n+1)(n+2)/2` 个顶点，级别 1 是 3 个、级别 4 是 15 个），上界给 4 倍。电脑上的两台设备分别报 19 与 48 次每补丁（NVIDIA 与 Intel 的计法不同），都在范围内。
- 流输出按图元写顶点：线段写 2 个顶点，16 条线段因此在缓冲里是 32 个顶点，端点写两次。三角形图元写 3 个顶点。
- 细分接几何着色器时，几何段的输入图元必须与域着色器的输出图元一致：三角形域用 `layout(triangles) in`，等值线域用 `layout(lines) in`。三角形域那一次用级别 1，整个补丁就是一个三角形，重心可以算准；级别更高时内部三角形的划分与顶点次序由实现定，位置不好算。
- 流输出的接口（带 `xfb_buffer`、`xfb_offset` 装饰的输出变量）必须声明在管线的最后一个前置阶段上。等值线域因此有两份模块：`tess_iso.tese` 不带装饰，用于画面比对与接几何段；`tess_iso_xfb.tese` 带装饰，只用于加流输出的管线。把带装饰的模块用在有几何段的管线上时，校验层按 `VUID-VkGraphicsPipelineCreateInfo-pStages-02318` 报错。
- 外壳着色器的输出补丁不能小于管线的补丁控制点数，否则域着色器读到越界的控制点。三角形域用 `tess_tesc.tesc`（3 个），四边形与等值线域用 `tess_tesc4.tesc`（4 个），补丁控制点数用例用 `tess_tesc1.tesc`（1 个）与 `tess_tesc32.tesc`（32 个）。
- 域原点只改绕向的解释，不改域坐标：同一个域着色器在两个原点下画出同一个补丁，屏幕朝向相反。判据因此不写死"哪种原点可见"，只要求两种原点下可见性不同；声明绕向那一项按规范判（`UPPER_LEFT` 下声明 `ccw` 的可见）。
- `tess-instances-big` 的做法照一致性测试 `dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug`，有三处不同。画布是 64×64（用例是 128×128）。每格向右移四分之一格、向下移半格：像素中心落在小方块内部，离最近的边四分之一格，也不在方块的对角线上；用例的像素中心正好落在四个方块的公共顶点上，结果取决于光栅化对共边的取舍，这一项不判那条规则。外壳段没有 `barrier()`：电脑上的 Intel UHD Graphics 770 只要外壳段里有 `barrier()`，这一笔就一个图元都不出（放在开头、写级别之前、末尾都一样，去掉就画满），不能作参照；`barrier()` 的降低由离线单测与那条用例本身核对。
- `tess-instances-big` 的实例数超过派发网格一维的上限 65535：驱动里按实例数派发的各段（软件顶点着色器分次派发、外壳着色器折网格）都要处理这个数量，见[设计](design.md#VK-GTS-TESS-GRID%20派发网格的实例数上限)。
- 补丁控制点数用例的域着色器不读控制点，位置由 `gl_TessCoord` 直接计算，1 个与 32 个控制点的补丁因此画出同一个方块；控制点数只体现在管线状态、外壳着色器变体与绘制顶点数上。

### 跳过规则

设备报的 `tessellationShader` 是 `false` 时，`-tess` 的 28 项全记 `skip`，原因写 `VkPhysicalDeviceFeatures.tessellationShader=false`，退出码 0（`vkgeom.c` 的 `tess_names`）。

缺个别能力时只跳过相关的项，SKIP 行写出字段名与取值：

| 项 | 还要什么 |
|---|---|
| `tess-point-equal`、`tess-point-frac-even`、`tess-point-frac-odd` | `fillModeNonSolid`（多边形模式 `POINT`） |
| `tess-gs` | `geometryShader` |
| `tess-primid-gs` | `geometryShader` |
| `tess-indirect-gs` | `geometryShader` |
| `tess-indirect-line` | `fillModeNonSolid`（多边形模式 `LINE`） |
| `tess-clip-tes-only` | `shaderClipDistance`（域着色器写 `gl_ClipDistance`） |
| `tess-xfb` | `VK_EXT_transform_feedback` 与 `transformFeedbackQueries` |
| `tess-level-clamp`、`tess-stats` | `pipelineStatisticsQuery` |
| `tess-level-64` | `maxTessellationGenerationLevel` 不小于 64 |
| `tess-patch-size-32` | `maxTessellationPatchSize` 不小于 32 |

缺特性时模块与管线都不建；缺限制值时只不建相关管线。那几项不发绘制，校验层不报错。

### 两路并发细分（-tess-mq）

`-tess-mq` 检查两路 GPU 提交同时做细分绘制时，两路的结果是否互相干扰。细分与几何链使用的 poly heap 是每条 GPU 队列一块（64 MiB），见[设计](design.md#heap%20上数据的生命周期)；两条队列各用各的 heap，这一项检查两路并发执行时各自的清零、分块与绘制结果互不影响。

这一项只在显式给出 `-tess-mq` 时运行，不计入"不给选择开关时运行全部组"。原因：它自建设备，每路默认运行 200 轮。命令行：

```
vkgeom.exe -tess-mq [-mq-rounds <轮数>] [-t <fence 超时 ms>] [-d <设备序号>]
```

- `-mq-rounds`：每路的轮数，不小于 1，默认 200。
- 与其它选择开关同时给出时，先运行这一项，再建主设备运行其余各组。

两条 GPU 队列按第一个支持图形的队列族的 `queueCount` 选取，程序打印实际使用的路径：

| `queueCount` | 路径 | 打印的行 |
|---|---|---|
| ≥ 2 | 建 1 个设备，取该族的 0 号与 1 号队列 | `TESS-MQ path: one device, queues 0 and 1 of queue family <族号> (queueCount <n>)` |
| 1 | 在同一物理设备上建 2 个设备，各取 1 条队列；两个设备的函数指针分别获取 | `TESS-MQ path: two devices on one physical device, queue 0 of queue family <族号> each (queueCount 1)` |

PanVK 的图形队列族只报告 1 条队列，开发板上因此走第二条路径。两个设备各有一块 poly heap，这条路径检查的是两个设备的细分提交同时在 GPU 上执行时互不干扰（内核的提交与调度、各设备的 heap 与线程栈）。第一条路径是同一设备上的两条 GPU 队列并发执行：每条队列各持一块 poly heap，对应 D3D12 为每条命令队列各建一条 GPU 队列的模型；队列数改回多条时使用。

做法：

- 两条线程（"路"）各自持有命令池、命令缓冲、离屏颜色图像、帧缓冲、顶点缓冲、读回缓冲与 fence。管线、渲染通道与着色器模块在同一设备上由两路共用。
- 每轮两路先在 `SYNCHRONIZATION_BARRIER` 上会合，再各自录制一个命令缓冲：清屏，一次细分直接绘制，拷贝到读回缓冲。然后提交，等待 fence，读回并逐像素比对。读回缓冲在每次提交前清零：拷贝没有执行时读回的是 0，不是前一次的图像。
- 控制、域与片元着色器与 `tess-domain-tri` 相同（`tess_tesc`、`tess_tri`、`geom_fs`），顶点着色器是 `tess_mq_vs`。三角形域、等距间隔，外层与内层级别取 min(64, `maxTessellationGenerationLevel`)。一次绘制 8 个实例，以增加每次绘制的 heap 用量。
- `tess_mq_vs` 按实例号平移补丁：实例 i 落在第 i % 2 列、第 i / 2 行的格子里，格边长 0.5 NDC，即 64 像素画布上的 16 像素。每路的 8 个实例在本路的半幅里排成 2 列 4 行，互不重叠。原因：各实例位置相同时，后画的实例盖住先画的实例，某个实例缺失或画错不会在像素上出现。
- 0 号路在左半幅画红色三角形，1 号路在右半幅画绿色三角形。0 号实例的顶点在本路半幅左上角的格子里，离格边 2 像素：0 号路是 (2,2)、(14,2)、(8,14)，1 号路是 (34,2)、(46,2)、(40,14)；实例 k 再平移 (16 × (k % 2), 16 × (k / 2)) 像素。两路不重叠，颜色不同：一路的数据被另一路改写时，像素会出现在另一路的位置或带有另一路的颜色。
- 判据与其它组相同：任一实例的三角形内部是本路的颜色，所有三角形之外是清屏色，通道容差 ±1，三角形边界 1 像素不判。
- 画面是离屏图像，不显示在屏幕上。

输出与退出码：

- 每路一行 `TESS-MQ lane <路号>: <通过轮数>/<轮数> rounds passed`。出错的一路在同一行后面写原因：像素不符时写 `round <轮号>: first wrong pixel (<x>,<y>) inside instance <实例号>|outside every instance got <r,g,b,a> want <r,g,b,a>; <n> pixel(s) wrong`，第一个不符的像素在某个实例的三角形内时写出实例号；VkResult 失败时写调用、返回值与数值，设备丢失另加提示；fence 超时时写轮号、超时毫秒数与 `vkGetFenceStatus` 的返回值。
- 任一路出错时置停止标志，两路在下一轮的屏障之后一起退出。
- 汇总行 `TEST tess-mq PASS|FAIL`，最后一行是 `RESULT`。退出码：全部轮次相符为 0；像素不符为 1；VkResult 失败为 4；fence 超时为 5。退出码 4 或 5 时不销毁对象，打印 `RESULT` 后直接结束进程。
- 设备不支持 `tessellationShader` 时记 `skip`，原因写 `VkPhysicalDeviceFeatures.tessellationShader=false`。

判据：两路的通过轮数都等于轮数，退出码 0。内核日志中没有页错误，由开发板测试另行检查。

## 着色器

| 文件 | 用途 |
|---|---|
| `tess_vs.vert` | 顶点段：位置按 NDC 传入，颜色原样交给控制段 |
| `tess_tesc.tesc` | 外壳段（3 个控制点）：原样传递控制点，级别来自推常量 |
| `tess_tesc4.tesc` | 同上（4 个控制点）：四边形域与等值线域用 |
| `tess_tesc1.tesc` | 同上（1 个控制点）：补丁控制点数用例用 |
| `tess_tesc32.tesc` | 同上（32 个控制点）：补丁控制点数用例用 |
| `tess_tesc_patch.tesc` | 外壳段（3 个控制点）：级别与颜色由 0 号调用从补丁自己的控制点取得，写成 `patch out` |
| `tess_tri.tese` | 三角形域，等距间隔，按重心坐标插值 |
| `tess_quad.tese` | 四边形域，一份源码编三次：等距、分数偶数（`-DSPACING_EVEN`）、分数奇数（`-DSPACING_ODD`）；声明 `ccw` |
| `tess_quad_cw.tese` | 同上，等距间隔，声明 `cw`：声明绕向那一项用 |
| `tess_iso.tese` | 等值线域，等距间隔，不带流输出装饰 |
| `tess_iso_xfb.tese` | 同上，另把位置写进带流输出装饰的变量 |
| `tess_patch.tese` | 三角形域，颜色取每补丁输出 |
| `tess_fixed.tese` | 四边形域，不看控制点，固定画 (16,16)～(48,48) 的方块 |
| `tess_big_vs.vert` | 顶点段：`tess-instances-big` 用，另把实例号交给外壳段 |
| `tess_big.tesc` | 外壳段（4 个控制点）：`tess-instances-big` 用，按实例号定级别与位置 |
| `tess_mq_vs.vert` | 顶点段：`tess-mq` 用，同 `tess_vs.vert`，另把实例 i 平移到第 i % 2 列、第 i / 2 行的格子（格边长 0.5 NDC） |
| `tess_gs.geom` | 几何段：输入三角形，在三角形重心画 6×6 方块（用例按级别 1 画，整个补丁一个三角形） |
| `tess_gs_lines.geom` | 几何段：输入线段，在每条线段中点画 6×6 方块 |

编译用 Vulkan SDK 的 `glslc`，命令写在各文件头；再运行 `mesa\tests\tools\spv2h.py` 生成 `*_spv.h`。`mesa\tests\build-tests.ps1` 编译前按其中的着色器表核对每份着色器的 `sha256`，改过着色器要重编并重新生成头文件 [参考: mesa/tests/build-tests.ps1:36-45、:264-350]。上表 16 份源码（共 18 份 SPIR-V）里 `tess_quad.tese` 编出三份 SPIR-V（另两份是间隔变体），`tess_quad_cw.tese` 是它的声明绕向变体，`tess_iso_xfb.tese` 是 `tess_iso.tese` 的流输出变体。`tess_mq_vs` 还不在 `build-tests.ps1` 的着色器表里，构建时不核对它的 `sha256`。

## 离线单测

离线单测与几何着色器共用程序 `panvk_nir_lower_poly_test`（细分用例在 `src/panfrost/vulkan/tests/panvk_nir_lower_poly_test_tess.c` 与 `panvk_nir_lower_poly_test_tess_cs.c`，框架与 `main` 在 `panvk_nir_lower_poly_test.c`）。细分的部分把真实 SPIR-V 经 `spirv_to_nir` 送进驱动同序的降低（`panvk_lower_nir_io`、`poly_nir_lower_tcs`、`poly_nir_lower_tes`），断言三件事：

- 降完之后不留 `*_poly` 内部指令，外壳与域着色器两个变体都按 v10 编出非空二进制。
- 细分信息与输出布局按着色器声明填对（域、间隔、绕向、点模式、输出补丁顶点数、逐顶点输出位图、补丁常量槽数、每补丁字节数），序列化往返后逐字段相同。
- 各段的取数地址落在 poly 的缓冲布局上：外壳输出缓冲每补丁一段，开头是 4 个外层加 2 个内层细分级别，接着是补丁常量，再接着是每个逐顶点输出 4 个字；域着色器读级别、补丁常量与控制点都按这个布局算。

用例的输入是从 `mesa\tests\vkgeom\` 复制并按需新写的 GLSL，放在 `src/panfrost/vulkan/tests/poly_shaders/`，用 `glslc` 编成 `.spv`、再用 `mesa\tests\tools\spv2h.py` 生成头文件；命令写在各文件头。真实输入的取值：

| 用例 | 输入 | 覆盖的取值 |
|---|---|---|
| 外壳的输出布局 | `tess_tesc1/tess_tesc/tess_tesc4/tess_tesc32.tesc` | 输出补丁 1、3、4、32 个控制点 |
| 每补丁输出 | `tess_tesc_patch.tesc` + `tess_patch.tese` | 补丁常量 location 1，补丁常量占两个槽 |
| 细分级别 | `tess_tesc.tesc`，级别来自推常量 | 0、0.5、1、64、65、NaN，按原值写进外壳输出缓冲（钳位与取整在运行时的细分器里） |
| `gl_PatchVerticesIn` | 手写的只写补丁常量的外壳程序 | 1、3、4、32，核对读的是 `poly_tess_params::input_patch_size` |
| 域、间隔、点模式 | `tess_modes.tese` 编九份 | 三个域 × 三种间隔 × 点模式开（点模式配等距间隔）；等距且不点模式的三个模块由 `tess_tri/quad/iso.tese` 覆盖 |
| 执行模式全组合 | `tess_tri.tese` 改 NIR 里的四个字段 | 域（含未指定）4 × 间隔（含未指定）4 × 绕向 2 × 点模式 2 |
| 三个域的域着色器 | `tess_tri/quad/iso/patch.tese`、`tess_iso_xfb.tese` | 三角形、四边形、等值线域；带流输出的一份要软件变体 |
| 相邻调用的读写 | `tess_tesc_neighbors.tesc` | 写 `gl_out[gl_InvocationID]`，读 `gl_out[(id+1)%3]` 与 `gl_in[(id+2)%3]`；调用号 0、1、2 各代一遍 |
| 调用之间的屏障 | `tess_tesc_barrier.tesc`：一致性测试 `dEQP-VK.tessellation.shader_input_output.barrier` 的外壳着色器原文 | 输出补丁 32 个控制点、六条 `barrier()`（开发板实测：这条用例在一个进程里排在一千多条细分用例之后运行时出过一次 `Image comparison failed: difference = 7227.23`） |
| 外壳的补丁常量 | `tess_tesc_patch_consts.tesc` | `gl_PatchVerticesIn`（1、3、4、32）与 `gl_PrimitiveID` 写成补丁常量，级别写成六个互不相同的值（外层 1、2、3、4，内层 5、6） |
| 域的补丁常量 | `tess_patch_consts.tese` | 读 `gl_TessLevelOuter[1]/[3]`、`gl_TessLevelInner[0]`、补丁常量块、`gl_PrimitiveID`、`gl_PatchVerticesIn` |

点模式只配等距间隔编真实模块（`tess_modes.tese` 的三份 `-DPOINT_MODE`）；另外两种间隔由"执行模式全组合"一项在 NIR 字段层覆盖，不要求点模式与三种间隔全组合。

相邻调用这一项的做法：把调用号、工作组号、参数缓冲里的字段与两个缓冲的地址代成常数，折到不动点后收集全部全局读写的地址，逐调用核对落到的行——写在自己那一行，读在相邻调用那一行，自己那一行没有被读；同时核对调用之间的 `barrier` 降低后还在，是 1 条工作组范围的屏障。补丁常量这一项核对级别写在每补丁那一段的开头（外层 4 个字、内层 2 个字）、补丁常量块写在第 10 个字、`gl_PrimitiveID` 取工作组号、补丁在命令流里的位置是"每实例补丁数 × 实例号 + 工作组号"。两项的六个级别都取互不相同的值（外层 1、2、3、4，内层 5、6），按地址逐字核对写进去的值，写到别的字或交换分量都会判错。

调用之间的屏障这一项（`test_tess_control_barrier`）按驱动的次序把着色器降成计算程序再按 v10 编译，核对四件事：输入里有 6 条屏障；32 个调用多于一个子组的 16 个线程；降低后 6 条都在，执行范围与内存范围是工作组、内存模式含按地址访问的全局内存；编出的二进制里有 6 条 `BARRIER` 指令（按指令字的主操作码 0x45 数），程序信息里 `contains_barrier` 为真、`allow_merging_workgroups` 为假。屏障被去掉时这一项报 `0 barrier(s) after the TCS lowering` 与 `0 BARRIER instruction(s) in the v10 binary`。

软件顶点着色器按实例分次派发这一项（`test_sw_vs_instance_chunks`）的输入是一致性测试 `dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug` 的那一笔：每实例 4 个顶点、524288 个实例（开发板实测）；着色器是 `sw_vs.vert`，与用例的顶点着色器一样把 `gl_InstanceIndex` 写进一个 `flat` 输出。分次按驱动的纯函数取（9 次），抽第 1、2 次与最后一次，各取这一次的第一个与最后一个线程 y，工作组号的 z 代 0 与 3 两个值（软件变体按 VERTEX 阶段编，工作组号的寄存器在这个阶段读到的不是 0，结果不能随它变）。核对三件事：`gl_Position` 写在（实例基数 + 线程 y）× 每实例顶点数 + 顶点号那一行；写进 `flat` 输出的值是顶点号加实例号；程序里没有 `load_workgroup_id`，按 v10 编出的程序不预载 r57～r59、预载 r61。把软件顶点着色器换回读工作组号的写法时，这一项失败 25 条。

间接绘制被丢弃时软件顶点着色器网格的取法（见[设计](design.md#间接绘制被丢弃时的软件顶点着色器网格)）没有主机单测。它是命令流里几条存储、等待与 setup 内核派发之间的次序，由 `cmd_tess_launch_chain_indirect` 在录制中的命令缓冲上发出，要有设备、预编译内核缓存与顶点/分块子队列的命令流；setup 内核在 GPU 上运行，丢弃路径只在 GPU 上发生。主机上没有可以单独抽出的纯函数，次序由开发板的细分组（间接绘制各项）与内核日志的页错误核对。

分次的算法另由 `panvk_cmd_gs_params` 的 `test_sw_vs_chunks` 核对：实例数 1、3、65535、65536、131070、131071、524288 逐实例展开，每次派发 1～65535 个实例，“基数 + 线程 y”覆盖 0～实例数−1、不重复；524288 是 9 次，最后一次从实例 524280 起、8 个实例；32 位最大值是 65537 次。同一程序的 `test_wg_grid_restore` 里软件顶点着色器的直接绘制各档（含开发板上 `vkgeom` 实际收到的 3、4、9 个顶点）也按分次核对，间接绘制各档仍按（顶点数，实例数，1）一次派发核对。

崩溃诊断（`RK_VK_CRASH_DIAG=1`，见[排障](troubleshooting.md#同一进程连续运行很多用例之后偶发画错或进程退出)）另有单测 `panvk_win32_crash_diag`（`src/panfrost/vulkan/tests/panvk_win32_crash_diag_test.c`，只在 Windows x64 主机运行）。它往地址 0x10 写、从地址 0x20 读各触发一次真的访问违例并用结构化异常处理接住，核对：不设环境变量或取值不是 1 时不登记、不写行；登记后每次写一行，行里有 `exception 0xC0000005`、读写与目标地址、测试程序的模块名与两帧以上的调用栈；C++ 异常的异常码不写；只写前 4 次。

点模式在硬件变体里由 poly 补一条 `gl_PointSize = 1.0` 的写，驱动在编译前把它的槽挪到已有输出之后；单测核对点模式的模块有这条写、不点模式时没有。

细分之后的图元号（见[设计](design.md#域着色器硬件变体)）有两处单测：

- `panvk_nir_lower_poly_test` 的 `test_tes_primid_hw`：`tess_tri.tese` 在 I/O 降低之后经 `pan_nir_add_primitive_id_output`（驱动调同一个函数）补补丁号，poly 改写与后处理之后核对图元号恰好一条单分量写、位置仍是一条四分量写、两条不同驱动位置，再按 v10 编过后端。
- `d3d12_gfx_shader_compile_test` 的 `case_tessellation_primitive_id`（`src/panfrost/d3d12/tests/`）：这一个单测经驱动真正的 `compile_shaders` 编译（假 kmod 上的 v10 设备，经 bifrost 后端），输入是 vkgeom 细分组的着色器原样（`tess_vs`、`tess_tesc`、`tess_tri`、`tess_primid`、`tess_primid_fs`、`geom_fs`，合在 `d3d12_tess_primid_spirv.h`）。三种片元段各编一次：`geom_fs`（不读图元号）时域段硬件变体的 `outputs_written` 没有 `PRIMITIVE_ID`，打印硬件变体的字节数与 FNV-1a 散列；`tess_primid_fs`（读）时片元段的 `reads_primitive_id` 为真、硬件变体写 `PRIMITIVE_ID`；没有片元段时同样写补丁号，并且编得过后端。补丁号与位置同槽时最后一种在 bifrost 的断言上中止进程（`Assertion failed: nr == 1 && src_bit_sz == 32 … bifrost_compile.c, line 1140`，退出码 `-1073740791`），读不读按编译之前的 NIR 判时第二种报 `FAIL the domain hardware variant writes the patch id for a fragment stage that reads gl_PrimitiveID`。
- `panvk_tes_primid_test`（`src/panfrost/vulkan/tests/`）：着色器对象的写法，`tess_tri.tese` 经离线设备单独编译，片元段读不读传 NULL，`nextStage` 取四种值。`FRAGMENT` 与 `0` 时硬件变体写 `PRIMITIVE_ID`、不编软件变体；`GEOMETRY | FRAGMENT` 时硬件变体写、编软件变体；`GEOMETRY` 时硬件变体不写、编软件变体。断言编了软件变体的两种，软件变体的 `outputs_written` 含 `PRIMITIVE_ID`、两种的软件变体二进制逐字节相同（补丁号只由 poly 写一条，恰好一条的核对在 `panvk_nir_lower_poly_test` 的 `test_tes_primid_sw`）；`GEOMETRY | FRAGMENT` 的硬件变体二进制与 `FRAGMENT` 时逐字节相同。编译走 `compile_shader_variants`：`compile_shaders` 单独编一段时就是调它再上传，离线设备没有设备内存，不能经批量入口上传。`GEOMETRY | FRAGMENT` 时硬件变体不写的驱动报 `FAIL … next geometry or fragment: the hardware variant does not write the patch id, want written`。末行 `panvk_tes_primid: all checks passed`。

两个软件变体的判据（同在 `panvk_nir_lower_poly_test` 的 `test_tess_variants_needed`）：域着色器在下一阶段是几何着色器、自己带流输出、应用打开 `fillModeNonSolid`（细分接多边形模式走几何链，第一步是域着色器的软件变体；多边形模式是绘制时的动态状态，管线编译时不知道）或写内存时编。逐项与组合都核对一遍，`fillModeNonSolid` 一行在此之前只编顶点着色器。

细分接多边形模式的选路另有一个纯函数单测：`panvk_polygon_mode_gs` 的 `test_route` 核对 `panvk_polygon_mode_route`，输入取板上 `vkgeom` 1.7 的各笔实际管线状态（`50-tess-arm64.txt`，开发板实测）：

| 用例（板上实测） | 管线状态 | 选路结论 |
|---|---|---|
| 点模式三笔 `tess-point-equal/frac-even/frac-odd`（按填充画，48 列 48 行，want 7/8/9 列） | 四边形域补丁列表、多边形模式 `POINT`、无应用几何段、无流输出；细分输出图元是三角形 | 取域着色器（TES） |
| 绕向用例 `tess-winding-lower-left` | 同一管线族，多边形模式 `FILL` | 不进选路 |
| 等值线域的绘制（`tess-xfb`、`tess-domain-isoline` 一类） | 细分输出图元是线 | 不进选路（多边形模式对线不起作用） |
| 点模式细分（域着色器声明 `point_mode`） | 细分输出图元是点 | 不进选路 |
| 点模式加流输出 | 细分输出三角形、域着色器带流输出 | 按填充画（保住捕获） |
| 无细分的普通绘制 | 三角形拓扑、无应用几何段、无流输出 | 取顶点着色器（与改前相同） |
| 点模式、线模式的间接绘制（`vkgeom` 的 `tess-indirect-line` 同形）与细分输出三角形的任何间接绘制 | 同第一行；选路没有绘制来源参数，直接与间接结论相同 | 取域着色器（TES）：间接细分同样接几何链 |
| 线框与点、有无细分四种组合加应用几何段（`vkgeom -gs` 的 `gs-polymode-line`、`gs-polymode-point` 同形，两个架构上板通过） | 应用几何段输出三角形带且有多边形模式变体；输入图元取三角形、点与带邻接的三角形 | 绑应用几何着色器的变体（改前按填充画） |
| 应用几何段输出点或线；没有变体；带流输出 | 同上，几何着色器一侧的状态不同 | 依次是不进选路、按填充画（没有变体）、按填充画（流输出） |

`panvk_cmd_gs_params` 单测（同属测试套件 `panfrost`）另测直接绘制的 `poly_tess_params`，其中三处与绕向有关——`test_tess_param_layout` 的 `flip_v` 字槽（第 34 个字、结构体 35 个字，前面的偏移不变；该字是保留字，恒为 0）、`test_tess_direct_params` 里域原点两种取值下 `ccw` 按"声明的绕向与域原点异或"取、`flip_v` 恒为 0，以及板上绕向用例的参数缓冲（`test_tess_winding_board`）：四边形域级别 1、补丁 4 进 4 出、单实例单补丁，外壳每补丁 152 字节（38 个字，取自同一次 tess dump 的 `TCS output 0x1fb3f0000 (152 bytes)` 一行），heap 基址取板上 `0x1fb400000`（开发板实测）；断言 `UPPER_LEFT` 是 `ccw 1`，`LOWER_LEFT` 是 `ccw 0`。另有一项纯函数单测 `test_tess_winding_swap`，按开发板实测的 dEQP winding 48 条与 `vkgeom` 的 `tess-winding-lower-left` 输入，核对三角形与四边形域 × `ccw`/`cw` × 域原点两种的八种组合，以及点模式与等值线域恒不交换。

`panvk_cmd_gs_params` 的 `test_empty_direct_draws` 核对空绘制的判定：2 个顶点、1 个实例，补丁控制点数 3（三角形域）与 4（四边形域），即一致性测试 `tessellation.misc_draw.*_no_patches` 的绘制（开发板实测，驱动当时把它记成"丢弃"）。`panvk_tess_fill_direct_params` 返回成功、每实例补丁数为 0，`panvk_tess_direct_draw_is_empty` 报空；够一个补丁时不报空，实例数为 0 时报空。几何路径的 `panvk_gs_direct_draw_is_empty` 按输入图元数与实例数判，数量在 GPU 上时不报空。

### 多边形模式四条规则与探针项的对应

多边形模式（`VK_POLYGON_MODE_LINE`、`VK_POLYGON_MODE_POINT`）在 PanVK 上由几何链换法实现，下面四条规则各由 `vkgeom -gs` 的一个具名项核对（判据全文见[几何着色器模拟的测试](../geometry/testing.md#几何组的%2024%20项)）。表中"改前"指驱动不遵守这条规则时的行为，每项的判据都让改前的驱动判失败：

| 规则 | 探针项 | 判据怎样区分改前与改后 |
|---|---|---|
| 平滑线：Mali 没有按覆盖率给线加 alpha 的硬件路径，PanVK 不报 `smoothLines`（依据见[线框与点填充的设计](../../raster/fill-mode/design.md#平滑线)） | `gs-polymode-smoothlines` | 只在 `driverID` 为 `VK_DRIVER_ID_MESA_PANVK` 时判：`smoothLines` 为 1（报告支持却没有实现）判失败，为 0 通过；别的驱动记 `SKIP` |
| 平直输出取原多边形 provoking 顶点的值，多边形模式只改光栅化 | `gs-polymode-flat` | 三角形三个顶点的平直颜色互不相同（绿、蓝、红），provoking 顶点取第一个与取最后一个各一笔。按各条边自己的 provoking 顶点取值时三条边出现三种颜色，"另两种颜色的像素 0 个"一条判失败 |
| 应用几何着色器带流输出时，流输出捕获几何段输出的三角形，多边形模式只改光栅化 | `gs-polymode-xfb` | 核捕获的 6 个顶点按三角形带分解的次序逐个相等、第 7 个没写、查询报写入 2 与需要 2，图像是矩形的边与对角线、内部清屏色。按填充画时内部有色，按线段捕获或记账时顶点与查询数不符，都判失败 |
| 没有应用几何着色器时，线框模式画带邻接的三角形只画第 1、3、5 个顶点组成的三角形的边 | `gs-polymode-adj` | 列表邻接与条带邻接各一个图元，邻接顶点放在画布下沿。按实心画时内部有色（`check_tri_hollow`），连到邻接顶点时下沿出现有色像素，都判失败 |

另有两项核对没有几何段而顶点段带流输出时的多边形模式：`gs-polymode-vsxfb`（`LINE`）与 `gs-polymode-vsxfb-point`（`POINT`），判据同样核捕获的顶点、查询数与图像。

### 裁剪与剔除距离

`panvk_nir_lower_poly_test` 的 `test_tess_clip_cull_distance` 传入 dEQP-VK.clipping.user_defined.clip_distance.vert_tess 的三个阶段（按开发板证据 `vkf2-rep/c7.qpa` 改写：外壳逐调用复制、域按重心坐标插值。简化处：域着色器的 `out_color` 取 `in_color[0]`，顶点着色器用 `vec2 a_pos` 与 `a_pos.x`）与一组同时声明裁剪与剔除距离的外壳、域着色器：

| 用例 | 输入 | 核对什么 |
|---|---|---|
| 顶点阶段 | `clip_tess.vert` | 距离降成 CLIP_DIST0 的 vec4 槽，没有 compact 变量；走软件变体编出非空二进制 |
| 外壳着色器，只有裁剪 | `clip_tess.tesc` | 输入与输出两组紧凑数组都换成 vec4 槽；CLIP_DIST0 进逐顶点输出位图；降成计算程序并编出非空二进制 |
| 域着色器，只有裁剪 | `clip_tess.tese` | 输入与输出两组都换槽；硬件变体改成顶点阶段、软件变体改成软件顶点着色器，两个都编出非空二进制 |
| 外壳着色器，裁剪加剔除 | `clip_cull_tess.tesc` | 两组各占一组槽，CLIP_DIST0 与 CULL_DIST0 都在逐顶点输出位图里 |
| 域着色器，裁剪加剔除 | `clip_cull_tess.tese` | 两组都换槽；CULL_DIST0 照原值写，另写 PANVK_CULL_INSIDE_SLOT0 的插值量 |

用例的次序与断言相关的次序相同：vk_nir 的收集与合并、`panvk_preprocess_nir` 的第一步（`nir_lower_io_vars_to_temporaries`）、两个距离降低、`nir_lower_global_vars_to_local`（驱动在 `panvk_lower_nir` 末尾做，把降完的旧变量转成函数临时变量，后端才能删掉写它的死语句）、I/O 降低、poly 降低与 v10 编译。省略的主要降低步骤：`panvk_preprocess_nir` 里的 `nir_lower_global_vars_to_local`、`nir_split_var_copies`、`nir_opt_copy_prop_vars`、纹理降低、`nir_lower_compute_system_values`、`pan_optimize_nir`，以及驱动在 I/O 降低之后对细分两个阶段做的 `panvk_nir_widen_io16`。编译前 `panvk_nir_postprocess` 的第一趟 NIR 降低会校验 NIR：距离没有换成 vec4 槽时，这里就是 `glsl_type_is_scalar` 断言的位置（两个阶段相同，见[设计](design.md#裁剪与剔除距离)）。

五个模块的源码与 `.spv` 在 `src/panfrost/vulkan/tests/poly_shaders/`，编译命令写在各文件头。

细分器内核的线程栈另有单测 `panvk_tls_layout`（`src/panfrost/vulkan/tests/panvk_tls_layout_test.c`），同属 meson 测试套件 `panfrost`，只在 x64 原生构建里注册。它不建设备，核对 `panvk_tls_layout.h` 的纯计算，取值见[设计](design.md#VK-GTS-TESS-TLS%20细分器的线程栈)：

| 用例 | 输入 | 覆盖的取值 |
|---|---|---|
| 每线程栈 | 22 个 `tls_size`，含细分器内核的 3600 与 6032、读线程栈页错误那次的 3328 | 与 libpanfrost 的 `pan_get_total_stack_size` 逐值相同；3600 取 4096，6032 取 8192 |
| 每核实例数 | 本板每核 2048 线程；覆盖值 1、2048、4096、8192、65536 | 不设覆盖值时取 libpanfrost 的 2048，与上游相同；覆盖值原样使用 |
| 块大小 | 本板 `shader_present` `0x50005`、核号范围 19 | 2048 个实例时是 `0x9800000`，与开发板上那次分配相同；三角形域 `0x9800000`、四边形域 `0x13000000`，与 `pan_get_total_stack_size` 相同；覆盖值取上限时按 64 位不绕回 |
| 开发板上的两个出错地址 | 块基址 `0x1F1A00000`，地址 `0x2020C6C00` 与 `0x2020C3000`（开发板实测） | 2048 个实例时核号 32；每线程 8 KiB 时栈偏移 3456；按 4096 个实例换算时都在 16 号核、栈偏移 1728、线程槽 1728 与 768。这一组只说明多分一倍的块容得下这两个地址，不反推硬件的分区数：固定 16 号核、改用 2048 个实例时没有页错误 |
| 光追探针在 32 位进程里没建成的那块 | `size=637534208`（`0x26000000`）、核号范围 19、管线栈 4096 字节（开发板实测） | 按当时每核 4096 个实例拆开，每线程栈是 8 KiB（着色器 `tls_size` 在 4097～8192 之间），不是管线栈的 4096 字节；按上游取法每块 `0x13000000`，与 `pan_get_total_stack_size` 相同，两块合计等于当时建成的一块 |
| 覆盖值的写法 | 17 种字符串，含空、`0`、`65537`、符号、空格、后缀、十六进制 | 只接受 1～65536 的纯十进制数 |
| 覆盖成 2048 的那次运行 | 块基址 `0x1F1A00000`（开发板实测，与出错那次相同） | 按 2048 个实例逐核核对：四个有核的分区都在这块之内，与开发板上的结果一致。若硬件按 4096 个实例分区，16 号核的分区起点在块基址 + 256 MiB 处，这块 152 MiB 装不下，固定 16 号核的两次必然页错误，而实测没有 |
| 诊断级别 | `RK_VK_TESS_DIAG` 的 10 种写法，含不设、空、`0`、`3`、`01`、`1 `、`12` | 只有 `1` 与 `2` 打开 |

运行结果的末行是 `panvk_tls_layout: all checks passed`，之前两行打印两个地址的换算结果。

细分器输出快照另有单测 `panvk_tess_dump`（`src/panfrost/vulkan/tests/panvk_tess_dump_test.c`），同属测试套件 `panfrost`，只在 x64 原生构建里注册。它核对 `panvk_tess_dump.h` 的布局与解读：

| 用例 | 输入 | 覆盖的取值 |
|---|---|---|
| 布局 | 各段起点 | 段不重叠；整块 2364 字节放得进命令流读写指令的 16 位偏移；开发板上两种域的分配表到输出绘制参数末尾都是 7 个字 |
| 读坐标的地址 | 开发板实测的 heap 起点 `0x1FB400000` 与 heap 描述符地址 `0x1FFFE2220` | 分配表值取描述符地址低 32 位、域点号 0 时得 `0x9FB311100`，与内核日志的页错误地址相同；下标在 32 位里绕回 |
| 参照快照 | "细分器输出快照的参照"一节的 72 个索引与 19 个域点 | 逐个索引解读出补丁号 0、域点号与坐标 |
| 开发板实测的坏快照 | `tess dump #1` 的 72 个索引与 12 个塌掉的外环域点（开发板实测） | 72 个索引都解读成补丁号 0 的合法域点；与参照不同的索引共 53 个、最后一个在索引 53，54～71 相同；外环域点 0～11 是板上值，12～18 与参照相同 |
| 页错误的两种读法 | 开发板实测的两种域的分配表与参数缓冲地址 | 分配表值是描述符地址低 32 位；或索引是 `0x10000`、补丁号 8 越过分配表读到参数缓冲第一个字。两种都解读到 `0x9FB311100`；开发板上的实际情形是后者 |
| 边界 | 首个索引越过快照、补丁号 1（读到计数）、补丁号 100、整块未写 | 越界时不解读；补丁号 100 标成分配表不在快照里 |
| 转储命令的六段拷贝 | 点模式那一笔（多边形模式 `POINT` 的细分，走细分接几何链）的六段地址，取开发板实测的四边形域布局：坐标分配表 `0x1FB3F0098`、计数 +4 字节、输出绘制参数 +8 字节、`poly_tess_params` `0x1FB3F00B8`、heap 描述符 `0x1FFFE2220`、heap 起点 `0x1FB400000`，单补丁 | 六段按次序给出来源、快照字号 0/4/12/28/44/79 与字数 4/5/1/7/35/512，段不重叠且不越出快照；补丁数 100 时计数一段截到 16、补丁数为 0 时是 0；分配表不在输出绘制参数之前时分配表一段不拷；只带 `poly_tess_params` 与补丁数（地址没整份传）时一段都不发，报出 `poly heap descriptor`；六段逐个缺一次都被拒，并各报自己的段名 |

运行结果的末行是 `panvk_tess_dump: all checks passed`，之前一行打印页错误地址的换算。

## 在电脑上运行

1. 编 x64 版并运行校验层：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate
   ```

   结果：末行 `BUILD-TESTS PASS arch=x64 programs=16 warnings=0 machine=X64`，其中 `vkgeom.exe --validate -t 10000` 一行是 `exit 0 与 VALIDATION errors=0 warnings=1`。那 1 条 warning 是系统的 OBS 层清单重复。

2. 编 ARM64 版：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
   ```

   结果：`BUILD-TESTS PASS arch=arm64 programs=16 warnings=0 machine=ARM64`。

3. 两个设备各运行一次：

   ```
   mesa\tests\out\x64\vkgeom.exe -tess --validate -d 0
   mesa\tests\out\x64\vkgeom.exe -tess --validate -d 1
   ```

   期望：`RESULT pass=28 fail=0 skip=0 exit=0`，`VALIDATION errors=0`。`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序，程序启动时打印每台设备的名字与 `geometryShader`。查不通过的原因时加 `-v` 打整幅判定图（`' '` 不判、`'.'` 对、`'#'` 错），加 `-o <目录>` 把读回图存成 BMP。

## 开发板测试

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。那一步写了 `Arches = @('arm64', 'x64')`：`vkgeom` 只有这两个架构的程序，x86 的程序表里没有它，按架构展开时只在 arm64 与 x64 上运行。

| 测试 | 命令 | 判据 |
|---|---|---|
| 细分组 | 驱动包根目录的 `vkgeom.exe -tess` | `RESULT pass=28 fail=0 skip=0 exit=0`，`tess-indirect-overflow` 打印 `was dropped`；内核日志没有页错误与超时恢复。驱动日志里没有 `indirect tessellation draw ... skipped` 与 `drawn filled: indirect tessellation draws cannot run the polygon mode geometry shader`（该原因已随"间接细分接几何链"撤除） |
| 两路并发细分 | 驱动包根目录的 `vkgeom.exe -tess-mq` | 打印 `TESS-MQ path: two devices ...`（队列数为 1）；两行 `TESS-MQ lane <路号>: 200/200 rounds passed`；`RESULT pass=1 fail=0 skip=0 exit=0`；内核日志没有页错误 |
| 全部组 | 驱动包根目录的 `vkgeom.exe` | `fail=0`，其它组的跳过项按各自的测试文档判 |
| 能力关掉时 | 设 `RK_VK_GS=0` 再运行 `vkgeom.exe -tess` | 28 项都是 `SKIP`，原因写着缺细分着色器；`RESULT pass=0 fail=0 skip=28 exit=0` |
| 线程栈诊断 | 设 `RK_VK_TESS_DIAG=1` 再运行 `vkgeom.exe -tess` | `panvk: TLS diag:` 行的每核实例数是 2048，三角形域那一项的块是 `159383552 bytes`；内核日志里同一时刻有一次 `size 9800000` 的分配；没有页错误。出页错误时按[设计](design.md#读线程栈的页错误)换算出错地址 |
| 细分器输出快照 | 设 `RK_VK_TESS_DIAG=2` 再运行 `vkgeom.exe -tess -v` | `tess-domain-tri` 那一笔的 `panvk: tess dump` 各行与下面"细分器输出快照的参照"逐值相同。快照对而画面错，问题在域着色器或 rast；快照错，问题在细分器。第 4 项 `tess-point-equal`（多边形模式 `POINT`，走细分接几何链）那一笔也有一份 `tess dump`，六段内容齐全；没有快照来源时写一行 `skipped: the <段> address is 0` 且不设备丢失 |
| 每核实例数核实 | 按[设计](design.md#核实每核实例数（已撤回）)的三种设置各运行一次 `vkgeom.exe -tess`，都设 `RK_VK_TESS_DIAG=1` | 三种设置都没有读线程栈的页错误（另见该节的结果表）："硬件按每核 4096 个实例分区"的推断因此撤回 |
| CTS | `dEQP-VK.tessellation.` 全部运行 | 记通过率与失败清单；与 Mesa 基线比对本项目的独有失败。`misc_draw.tess_factor_barrier_bug` 按下面"单独运行超时的用例"判 |

开发板只看 ARM64 版。渲染全部离屏，不进屏幕，不涉及闪烁规则。

### 单独运行超时的用例

`dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug` 在一个进程单独运行时记 `Fail`，多个进程并行运行时通过。这是已知限制，不是驱动缺陷：一次提交的执行时间超过 Windows 缺省的超时时间 `TdrDelay`（2 s），任何驱动都会被复位。

原因：

- 用例一次绘制 524288 个实例，每实例 4 个顶点，顶点着色器共调用 4 × 524288 = 2,097,152 次。
- 顶点着色器在条件成立时执行 `for (uint i = 0; i < 512; i++) atomicAdd(ssbo_val, i);`。条件在每 64 次调用里成立 36 次，原子加共 2,097,152 × 36/64 × 512 = 603,979,776 次，全部加在同一个地址上。
- 本驱动由软件顶点着色器执行这一段，分 9 次派发，在同一次提交里。GPU 的缺省频率是 594 MHz（见[电源与频率](../../../kmd/power/README.md)），这次提交在 2 s 内完成不了 `[推断]`：耗时主要在同址原子加上。探针 `tess-instances-big` 的实例数相同、没有这一段，提交加等待约 0.31 s（开发板实测）。
- 单独运行时没有别的进程争用 GPU，节点在 `TdrDelay` 内没有进展，系统判引擎超时并做单引擎复位，用例收到 `VK_ERROR_DEVICE_LOST`。
- 并行运行时系统频繁抢占，每次抢占完成都计入进展，超时重新计时（见 [TDR 的进展与抢占](../../../external/dxgkrnl/tdr.md#进展与抢占)）。开发板实测：4 个进程并行时这条用例 5.9 s 通过，内核日志没有 `tdr:` 行。

单独运行时的原文（开发板实测）：

| 位置 | 原文 |
|---|---|
| 用例日志 | `Vulkan::Calling vkWaitForFences Fail (DEVICE_LOST)`，`<Result StatusCode="Fail">` |
| 内核日志 | `ddi: CollectDbgInfo reason 0x141`，在提交之后 2.01 s；随后 `tdr: ResetEngine node 0: ... engine reset count 1` 与 `tdr: ResetEngine node 0: done in 120 us: 1 group(s) terminated`。没有 `pagefault:` 与 `CS_FAULT` |
| 标准错误（`RK_VK_TESS_DIAG=1`） | `panvk: sw vs diag: ... draw (vertices 4, instances 524288) dispatches the software vertex shader 9 times, up to 65535 instances each` |
| 标准错误（`RK_VK_TESS_DIAG=2`） | `panvk: tess dump #1: ... the snapshot was never written; the command stream stopped before the copy`：复位时命令流还在光栅化之前 |
| 标准错误末尾 | `Assertion failed: cache->object_cache->entries == 0, file ... vk_pipeline_cache.c, line 680`，进程以 `0xC0000409` 退出。这是设备丢失之后拆设备时的连带结果 |

判据：

| 项 | 判据 |
|---|---|
| 并行一遍（`tools/cts/run-deqp-vk.ps1 -Jobs 4`，清单含这条用例） | 这条用例 `Pass` |
| 探针 `vkgeom.exe -tess` 的 `tess-instances-big` | `PASS` |
| 内核日志 | 上面两项运行期间没有页错误（`pagefault:`） |
| 单独运行 | 不作判据。记 `Fail`、内核日志有 `CollectDbgInfo reason 0x141` 与一次单引擎复位（3 行 `tdr:`）属已知限制 |

这条用例与别的用例在同一个进程里依次运行时同样超时。此时它之后的一条用例因同一台设备已丢失而记 `DeviceLost`，进程退出时有上表的断言行。判读含这条用例的单进程清单时，剔除这一条 `Fail`、紧随其后的一条 `DeviceLost` 与这一次单引擎复位。

单独运行出现别的现象（页错误、`CS_FAULT`、图像比对失败、没有 `sw vs diag` 的 9 次派发）时不属于这一限制，按[排障](troubleshooting.md)的「整卡超时（TDR 复位）」与「实例数超过 65535 的细分绘制整幅清屏」查。

### 细分器输出快照的参照

`tess-domain-tri`（三角形域、等距间隔、外层与内层级别都是 4、1 个补丁）的正确快照。取法：在 CPU 上编译 `src/poly/cl/tessellator.h` 的细分器，按 GPU 上的次序先数索引、从 heap 起点分索引缓冲、再生成域点与索引；按这个网格与 `vkgeom` 的判据光栅化，错像素为 0。`panvk_tess_dump` 单测用的是同一份数据。

| 项 | 正确的值 |
|---|---|
| 输出绘制参数 | `{72, 1, 0, 0, 0}` |
| 计数 | `{72}` |
| 坐标分配表第一个字 | `0x24`（36：域点从 heap 第 288 字节起） |
| heap `bottom` | 448（索引 288 字节，域点 152 字节按 16 字节对齐成 160） |
| 索引 0～23 | `0 1 12 12 1 13 1 2 13 2 3 13 13 3 14 3 4 14 4 5 14 14 5 15` |
| 索引 24～47 | `5 6 15 6 7 15 15 7 16 7 8 16 8 9 16 16 9 17 9 10 17 10 11 17` |
| 索引 48～71 | `17 11 12 11 0 12 12 13 18 13 14 18 14 15 18 15 16 18 16 17 18 17 12 18` |
| 域点 0～11（外环） | `(0,1) (0,0.75) (0,0.5) (0,0.25) (0,0) (0.25,0) (0.5,0) (0.75,0) (1,0) (0.75,0.25) (0.5,0.5) (0.25,0.75)` |
| 域点 12～18（内环与中心） | `(0.1667,0.6667) (0.1667,0.4167) (0.1667,0.1667) (0.4167,0.1667) (0.6667,0.1667) (0.4167,0.4167) (0.3333,0.3333)` |

24 个三角形里，第 12～17 个与第 22～23 个是域的 W=0 边（画布上的顶边，y = 8）那一侧，细分器拼它们时改写索引。第 12 个三角形是 (8,8)-(20,8)-(20,16)，画布第 9 行 x = 10～19 都只由它覆盖。

### 四边形域的参照

四边形域（等距间隔、1 个补丁）的正确值由同一个 CPU 细分器计算得出，按同一判据光栅化，错像素为 0：

| 项 | 级别 4（`tess-domain-quad`） | 级别 5.4（`tess-point-equal`） |
|---|---|---|
| 输出绘制参数 | `{96, 1, 0, 0, 0}` | `{216, 1, 0, 0, 0}` |
| 计数 | `{96}` | `{216}` |
| 坐标分配表第一个字 | `0x30`（48：域点从 heap 第 384 字节起） | `0x6c`（108：域点从 heap 第 864 字节起） |
| heap `bottom` | 592（索引 384 字节，25 个域点 200 字节按 16 字节对齐成 208） | 1264（索引 864 字节，49 个域点 392 字节按 16 字节对齐成 400） |

开发板上 `#2`（级别 4）与 `#4`（级别 5.4）的这四项与上表相同，错的是外环域点与索引前段，见[排障](troubleshooting.md)第 1、2 节。`#4` 的索引 0～119 是前几笔留在 heap 上的旧数据（`#3` 的 32 个索引与 20 个域点、`#2` 的索引 72～95 与前 12 个域点），不是这一笔写出的值；域着色器把其中的 `0x10000` 当成索引，补丁号 8 读到参数缓冲首字，得到 `0x9FB311100` 页错误。修好后这一笔的 216 个索引都由本笔写出。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | `-tess` 两次都是 `RESULT pass=17 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`；六组全部运行两次都是 `RESULT pass=72 fail=0 skip=1 exit=0`（跳过 `raster-sloc-16`，两台设备的 `framebufferColorSampleCounts` 都是 `0xf`） |
| 2026-11-01 | 同上 | 级别钳位：级别 64 与 65 的 TES 调用数相同，NVIDIA 是 4874 与 4874，Intel 是 6528 与 6528；等值线的 4 条线都在第 8、20、32、44 行；级别 4 的 TES 调用数 NVIDIA 76、Intel 192（4 个补丁），都在判据范围内 |
| 2026-11-01 | 未上板：同上两台设备 | 加域原点与绕向、补丁控制点数 1 与 32 三项后 `-tess` 是 20 项：两次都是 `RESULT pass=20 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`；六组全部运行两次都是 `RESULT pass=75 fail=0 skip=1 exit=0`。绕向项两次都是 `UPPER_LEFT` 可见、`LOWER_LEFT` 被背面剔除 |
| 2026-11-02 | 0.0.1102.806（每核 2048 个实例） | 不通过：ARM64 与 x64 的 `vkgeom` 都在 `tess-domain-tri` 设备丢失，读线程栈页错误；按那时的换算，地址落在 16 号核，这一推断已撤回，见[设计](design.md#核实每核实例数（已撤回）) |
| 2026-11-02 | 0.0.1102.916（每核 4096 个实例） | 不通过：`RK_VK_TESS_DIAG=1 vkgeom -tess` 两个架构都是 `tess-domain-tri` 440 个像素错、`tess-domain-quad` 2025 个像素错（判定区一个像素都没画上）、`tess-domain-isoline` 通过，第 4 项 `tess-point-equal` 读域点坐标页错误（`0x9FB311100`）设备丢失，`RESULT pass=1 fail=2`。实例数覆盖成 2048 与 8192 时前两项结果相同、页错误地址相同。其余五组与以前相同，只剩已知的 `raster-vport-oor`。原因与修法见[排障](troubleshooting.md) |
| 2026-11-03 | 0.0.1103.1343（诊断：外环上下文读成 0、每核实例数核实） | 不通过，与上一行相同的错像素与页错误。`RK_VK_TESS_DIAG=2` 的 `tess dump #1` 表明外环 12 个域点塌成端点、索引前段是旧值，内环与中心对；固定 16 号核加 2048 个实例、缺省实例数、固定 0 号核加 2048 三次运行都没有读线程栈的页错误（开发板实测）。原因与修法见[排障](troubleshooting.md)第 1、2 节 |
| 2026-11-03 | 未上板：代码 `d587b2ab`、pregen `156e15950` | 未上板，板上判据按[开发板测试](#开发板测试)执行。自测：x64 `testlog.txt` `Ok: 91`、`Fail: 0`、`Skipped: 1`（既有跳过），`panvk_tls_layout` 与 `panvk_tess_dump` 通过；ARM64 增量构建退出 0、改动文件 0 警告；`vkgeom -tess --validate` 两台设备的 `RESULT pass=20 fail=0 skip=0 exit=0`、`VALIDATION errors=0`；CPU 对照四个组合的错像素都是 0（取值见[细分器输出快照的参照](#细分器输出快照的参照)） |
| 2026-11-05 | 0.0.1105.158 的内核驱动，经 `VK_DRIVER_FILES` 加载的 Vulkan 驱动（包内的 Vulkan 驱动还没有这份代码） | 通过：`vkgeom -tess` 两个架构 `pass=20 fail=0`；`RK_VK_TESS_DIAG=2` 时 `pass=20 fail=0`，内核日志没有页错误与 `CS_FATAL`，没有跳过转储的行，`tess dump #1`～`#3` 的索引与域点与上一轮逐值相同；全部组 `pass=71 fail=1 skip=4`，与上一轮逐项相同（失败的是 `raster-vport-oor`） |
| 2026-11-10 | 30.0.1110.405 | CTS `dEQP-VK.tessellation.*` 全组 1,103 条（VK-GL-CTS 1.4.4.2，4 个进程）：通过 657；失败 65；崩溃 105；设备丢失 12；不支持 264；支持的用例通过率 78.31%。崩溃全是 `Assertion failed: src_bit_size == bit_size`（`nir_builder.c` 第 98 行），域着色器点模式、不写位置、只写存储缓冲；设备丢失是执行模式只写在外壳着色器里的 11 条与 `misc_draw.tess_factor_barrier_bug`（`common_edge.triangles_equal_spacing` 是同一进程中连带的）；`winding` 组所有 `ccw` 变体失败，`LOWER_LEFT` 的三角形域两种绕向都失败；`invariance` 组多补丁时域坐标不同 36 条。几何着色器全组 199 条：通过 191，不支持 8 |
| 2026-11-10 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `tess-winding-declared` 后 `-tess` 是 21 项：两台设备都是 `RESULT pass=21 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`；新项两台设备都是"声明 `ccw` 的补丁可见、声明 `cw` 的被背面剔除" |
| 2026-11-11 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `tess-instances-big` 后 `-tess` 是 22 项：两台设备都是 `RESULT pass=22 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`。外壳段带 `barrier()` 的写法在 Intel 上整幅清屏（4096 个像素错），NVIDIA 通过；探针因此不带 `barrier()` |
| 2026-11-11 | 30.0.1111.1523 | `misc_draw.tess_factor_barrier_bug`：4 个进程并行一遍 `Pass`（5.903 s），内核日志没有 `tdr:` 行；单独运行 4 次都是 `Fail`（`vkWaitForFences` 返回 `DEVICE_LOST`），每次一次单引擎复位，`CollectDbgInfo reason 0x141` 在提交之后约 2 s，没有页错误。`RK_VK_TESS_DIAG=1` 时 `sw vs diag` 写 524288 个实例分 9 次派发。探针 `tess-instances-big` 两个架构通过，提交加等待 ARM64 309 ms、x64 318 ms。结论：实例数超过 65535 的修法生效，单独运行的超时是已知限制，见[单独运行超时的用例](#单独运行超时的用例) |
| 2026-11-12 | 30.0.1112.1216 | 夜间崩溃过的一批 10,000 条（含 `invariance.outer_edge_index_independence.triangles_fractional_odd_spacing_ccw`）单进程运行，`RK_VK_CRASH_DIAG=1`：`Pass` 6,719、`NotSupported` 3,281，没有崩溃；这一条 `Pass`；标准错误没有 `tessellation dispatch chain could not be set up` 行 |
| 2026-11-14 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `-tess-mq`：NVIDIA 的图形队列族 `queueCount 16`，走一个设备两条队列的路径；Intel 的 `queueCount 1`，走两个设备的路径。两台设备 `-tess-mq` 都是两路 `200/200 rounds passed`、`RESULT pass=1 fail=0 skip=0 exit=0`；`--validate -mq-rounds 50` 两台设备都是 `VALIDATION errors=0 warnings=1 perf=0` |
| 2026-11-14 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `tess-indirect-line` 与 `tess-clip-tes-only` 后 `-tess` 是 24 项：两台设备都是 `RESULT pass=24 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`（警告是加载器报的重复层，与本程序无关）。`tess-indirect-line` 直接与间接两次的有色像素数 NVIDIA 都是 475、Intel 都是 428，逐像素相同；`tess-clip-tes-only` 左半幅有色像素 0 |
| 2026-11-15 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `tess-indirect-overflow` 后 `-tess` 是 25 项：两台设备都是 `RESULT pass=25 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`。两台设备都画了第一笔（`was drawn`），提交加等待 NVIDIA 57.6 ms、Intel 739.7 ms |
| 2026-11-14 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | `-tess-mq` 的 8 个实例改为排成 2 列 4 行、互不重叠之后：NVIDIA（一个设备两条队列）与 Intel（两个设备）都是两路 `200/200 rounds passed`、`RESULT pass=1 fail=0 skip=0 exit=0`；Intel 加 `--validate` 是 `VALIDATION errors=0 warnings=1 perf=0`。对照：只画 7 个实例时两路第 0 轮都报 `first wrong pixel (22,51) inside instance 7`（1 号路是 (54,51)）、`32 pixel(s) wrong`，退出码 1 |
| 2026-11-22 | 未上板：NVIDIA GeForce RTX 4070 SUPER（api 1.4.341）、Intel UHD Graphics 770（api 1.4.323） | 加 `tess-indirect-gs`、`tess-indirect-line` 改为间接与直接逐像素相同后 `-tess` 是 28 项：两台设备都是 `RESULT pass=28 fail=0 skip=0 exit=0`，`VALIDATION errors=0 warnings=1 perf=0`（警告是加载器报的重复层）。`tess-indirect-line` 间接与直接两次的有色像素数 NVIDIA 都是 475、Intel 都是 428，逐像素相同；`tess-indirect-gs` 三个补丁重心的方块位置与颜色正确 |
| 2026-11-23 | 30.0.1123.729 | 不通过（回归）：`vkgeom -tess` 在 ARM64 与 x64 上都于设备建成后立即退出，`Assertion failed: nr == 1 && src_bit_sz == 32, file …/src/panfrost/compiler/bifrost/bifrost_compile.c, line 1140`，`exit=-1073740791`，没有一行 `TEST`；`-gs`、`-xfb`、`-stats`、`-raster`、`-sidefx` 分开运行同样在第一项之前退出。`BIFROST_MESA_DEBUG=shaders,internal` 下断言前只编了一个着色器：域段硬件变体（以顶点着色器运行，按控制点数组读输入），它把写补丁号的输出与另三个分量合成一个 vec4 写到 `VARYING_SLOT_PRIMITIVE_ID`，bifrost 对这一槽只接受单个 32 位分量。上一包 30.0.1123.556 全组 86 项都有结果，外壳组各项通过。电脑上两台设备的 `-tess` 不经过 PanVK，没有检出这一问题 |
| 2026-12-08 | 30.0.1208.30 | 通过：切片 `VK-GTS-TESS:all` 的 `vkgeom -tess` 在 ARM64 与 x64 上都是 `RESULT pass=28 fail=0 skip=0 exit=0`，上一行的编译器断言没有再出现 |

## 开发板切片：CTS 细分全组

`VK-GTS-TESS:cts-tess`（同目录 `board-checks.psd1`）按板上 CTS 包的分组文件 `vk-default\tessellation.txt` 取 `dEQP-VK.tessellation.*` 全组（1103 条），由 `run-deqp-vk.ps1` 四进程、每批 50 条运行；全部跑完、没有失败类结果（Fail、Crash、Timeout、DeviceLost、InternalError、ResourceError）、内核日志干净才通过。原来的 `vkgeom -tess` 一片名为 `VK-GTS-TESS:all`。
