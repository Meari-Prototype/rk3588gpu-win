// hosttest_disp.c：显示纯函数的主机自测——D1：中断写字编码与各 VP 中断寄存器偏移；
// D2：子设备表；D3：拓扑判定；D4：模式表；D5：换基址的两笔写与读回；
// D6：固件扫描地址是否可用；D7：翻页面的核对；D8：扫描行估算；
// D9：直接翻转的段标志字与提交模式核对；
// D10：第一个口的完整时序（VP2 寄存器 → 信号参数，读回不合理时回退到 CEA-861 1080p60）；
// D12：蓝屏画面的地址换算与裁剪；
// D11：第二个口 PHY 的写入序列与三步复位；D13：多平面叠加这一次翻页的平面核对；
// D14：按模式算锁相环参数：EDK2 表 20 档加 461.10125 MHz 一档共 21 档（码率上限 600 MHz）、算式兜底（50.25、241.7、81、497.76 与 600 MHz 等表外档）、超范围；
// D15：视频端口时序：1080p60 算出值等于旧常量、720p60、bg_dly 与 pre_scan、同步极性；
// D16：屏幕旋转：路径旋转值换角度、按角度对换宽高、四种旋转的源宽高与目标有效区核对；
// D17：图层绑定：八个窗口的参数表、槽区间与 port mux、归属字段、11 笔窗口写、绑定计划与 bg_dly；
// D18：VidPn 路径字段：旋转与缩放的未定值、四种已定旋转、带偏移的旋转、Gamma 与颜色基准；
// D19：第 3 版多平面叠加的平面核对：平面表与上下文的空指针、开着位、判序。
// D20：图层几何：按 EDID 模式算宽高、行距、行同步宽度与整面长度（1080p60 与 Pixio 的 2560×1440）。
// D21：后处理区与 LINE_FLAG：与时序字同源，1080p60 / 720p60 / Pixio 2560×1440 三组值与旧常量对照。
// D22：第二个口的模式过滤：Pixio 与 SAMZHE 两份真实 EDID 的解析结果各喂一遍，另有 0 kHz、600 001 kHz
// （超过 600 MHz 的那一侧）与空表的回落。
// D23：热插拔的去抖状态机：连续 2 次相同才翻转、单次毛刺不翻、非法采样不动状态；另喂开发板日志里的
// SOC_STATUS1 原值（拔掉与插回各三次）。脉冲过滤：提交过、显示器开着，且"目标 1 不在拓扑里、口未点亮""目标 1 在
// 拓扑里、口点着""目标 1 不在拓扑里、口点着（接上后等提交的 10 s）"三种状态之一时，不超过 2000 ms 的 HPD 低电平
// 按显示器自己的脉冲忽略（开发板实测 750、800、796、679、504 ms），超过的按拔出（开发板实测 11289 ms）；接上后
// 10 s 没有提交把目标 1 加进拓扑就关第二个口的输出。拉低时已报告断开的一段（开发板实测 4K 点亮后拉低 679 ms），
// 回到高一律按接上处理。被忽略的脉冲回到高之后重读一次 EDID 与缓存逐字节比对：相同写一行，不同按拔插处置并写出
// 第一个不同字节的位置与两边的值，比对输入用板上 Pixio 的 384 字节 EDID。
// D24：垂直同步的目标号：源的目标位图 → 逐个 CRTC_VSYNC 目标；喂板上 0->1 单路径与 0->0+0->1 复制。
// D25：目标由哪个源喂：喂板上的单口、单第二台、两种扩展配对与两种复制，另查重复目标与越界。
// D26：第二个口运行中换模式：记下的生效模式与绑图层前的核对，喂板上的开机点亮 → 提交 → 换 2560×1440 →
// 换回 1920×1080，另有 1080p60 回退、两次都失败与几何边界。
// D27：中断初始化后该开哪几位：喂板上重启设备（先点亮后初始化、没有重连）与冷开机（之后又重连）两种顺序，
// 另有先初始化后点亮与脏的初值。
// D28：翻页写哪几个口：喂板上重启设备（先点亮、提交 ptrans 0、翻页、超时恢复后重提交）与冷开机
// （提交、重连、提交 ptrans 1、翻页）两种顺序，上下文取清零与初始化两种，另有复制与扩展。
// D29：提交的源不在新拓扑里：喂板上扩展切复制（先单独提交去掉源 1，回 0xc01e0339），再覆盖复制切回扩展的
// 三种提交顺序、扩展切只用第二台与只用第一台，另有取路径数的各类状态与位图重建的边界。
// D30：第一个口快照的项表：56 项逐项对寄存器与掩码（PHY0 锁相环、VOP2 接口位、VP2 时序与层序、HDMI0，
// 含 ESMART2 窗口几何、光标图层的 6 项），写回顺序是正向表的倒序、只发一笔 CFG_DONE，合入算式喂板上的
// OVL_LAYER_SEL、OVL_PORT_SEL 与两个 VP2 寄存器原值。
// D31：端口表与端口 0 的访问规则：两个口的基址与三个复位位照 EDK2 的端口分支、端口 0 的 PHY 写入计划把
// 三个复位合成 SOFTRST_CON03 的 0x3800、每口的 HPD 电平位（喂板上 SOC_STATUS1 的六次读数）、hdmi0 的访问白名单。
// D57：DDC 的 I2CM_INTERFACE_CONTROL0 取值：读、扩展读、写三种操作 × 从机 0x50 与 0x54 × 字节地址
// 0x00/0x20/0xFF，Old 取板上读到的 0x0007FA00 与一个 [19:1] 之外全 1 的值，核对只动 [19:1] 里该动的三段；
// 另有从机 0x3A（HDCP 端口）× 字节地址 0x00/0x40/0x50 三行。
// D58：HDMI 2.0 高码率的链路计划与显示器 SCDC 的取值：先用新解析入口把 Pixio、Linkr、SAMZHE 三份真实
// EDID 现算出链路上限（600 000 / 340 000 / 300 000 kHz）与 SCDC 声明，再喂进计划核对 4K60、2560x1440@120、
// 板上快照的 148 500、10 位的 371 250 与六条拒绝（0 时钟、位深、FRL、开关、上限、没 SCDC、没 EDID）；
// 另核 340 000 与 600 000 两侧、Lane140 与 PHY 侧判据逐档一致、0x20 的三个写入值（不读改写）、
// 源端版本四个读数与守护健康判定的 14 组寄存器组合。
// D59：HDMI 2.0 链路的写入决定：扰码状态（关/开/未知/三档之外）× 是否扰码 × 显示器有无 SCDC ×
// 真实 HPD 共 32 组逐项钉住，"状态关 + 不扰码"核出零写入，另把 Pixio 的 4K60 与板上快照 1080p60 两份真实
// EDID 现算的计划喂进决定，并核扰码状态三档的英文名都印得出来。
// D62：热插拔线程每秒守护第二个口 SCDC 的一步：扰码状态（关/开/未知/三档之外）× 是否在出图 ×
// 显示器关没关 × 健康判定 × 连续次数共 80 组逐项钉住（另补 23 组：没读、读不到、时钟关着、读数不合规范、未定义的
// 健康取值与非 0 的连续次数），"状态不是开 / 没在出图 / 显示器关着"三类都核出跳过且连续次数清零，重写只在配置位丢了与没在
// 解扰码两档出现；真实输入用板上那组 SCDC 读数（0x20 0x03 / 0x21 0x01 / 0x40 0x0F）与它掉配置、通道没锁的
// 四种变体，先按 RkgDispCalcScdcHealth 判再喂进这一步，并核这一步要重写的每一格重写入口都受理（同一份判据）。
// D65：第二个口 4K60 的判定：SCDC 读数合不合规范（板上旧字节 0x90、0x4f、0x00）与守护的处置、0x20 只写
// 0x02/0x03/0x00、端口 1 关停表里关链路排在撤回 VP1 之前、扰码初值按回退开关（600000 起未知、297000 起关）与第一次
// 1080p60 点亮的写入决定（Pixio 与 Linkr 两份真实 EDID）、恢复时 VP1 仍点着先走关停表、时钟关着时守护跳过。
// D65（诊断查询的前提）第二个口关着时诊断查询不再访问显示器的 SCDC：RkgDispCalcScdcErrSkip 的两个输入四种
// 组合逐格钉住，时钟格用板上那次被拒查询读到的 cmu_status 0x0000026a（三路都关）与出图时的 0x00000255 现算，另核三档名表。
// D134 SCDC 守护恢复阶梯的第二级（RkgDispCalcScdcRelink）：纯函数的边界（空指针、HPD 低、门槛前后、上限、第一个口、
// 持续健康 60 拍复位、跳过清零），再按板上两组读数序列走完整的一拍：出问题那一次开机（Pixio 4K60 一直 0x21 0x00、
// 约每 19 s 一次 HPD 低）在第 7 拍转为重建、600 拍里正好 3 次；同一包的三次正常开机点亮后只重写一次（00:51 那一轮
// 约 212 s 处另有一次，单独成段），没有重建。
// D63：第二个口的两个测试开关的判据：HPD 掩码对原始电平 0/1 × 掩码 0、0x2、0x200、0x202、
// 0xFFFFFFFF × 端口 0/1 共 20 格（另加 4 格端口号不是 1 的）逐格钉字面量，端口 0 一条都不受掩码影响；
// 原始电平用板上八次 SOC_STATUS1 原值按 bit24 / bit16 取出后喂。bit9 的上升沿对旧值、新值四种组合与
// "只有别的位在变""位宽传 0"；bit9 那一笔写不写用守护那同一份门判，64 格里只有一格写。EdidTestPort1 的
// 受理用板上 Linkr 的 256 字节与 Pixio 的 384 字节两份真实 EDID，外加长度 0、255、257 与全 0 四种坏输入
// 与类型不对的一种，长度两格先按 RkgDispEdidValidate 判再喂进受理。
// D65 显示器 HDCP 端口探测的解码与结果码：Bksv 的 1 个数与 HDCP 1.x 有效性（恰好 20 个 1，
// 喂构造值 0F×5 = 20、FF×5 = 40、全 0、0F×4+0E = 19）；Bcaps 的中继器 bit6 与 KSV FIFO 就绪 bit5
// （0x40、0x80、0x60）；HDCP2Version 的 bit2（0x04、0x00、0xFF，原值另行照报，没读到的记"未知"）；
// 结果分类按读到的字节组合与失败原因覆盖八个结果码（bad-port 由入口的端口号检查直接给，分类不产它）；
// 名表逐码核对。HDCP 读数没有板上值，输入取构造值。
// D66：输出位深的策略：开关、端口、EDID 能力、像素时钟四格定"位深、码率、原因"；没有复制模式的输入。
// 真实输入是 Pixio 与 Linkr 两份板上 EDID 现场解析的能力加板上快照与 Pixio 模式的三个像素时钟
// （148 500 / 241 700 / 297 000 kHz）；构造输入只补 EDID 覆盖不到的边界（VSDB 未声明最大 TMDS、
// 声明上限高于源端 340 MHz、端口号越界、能力结构为空）与恰好压线的两条。
// D32：第一个口的模式表：喂开发板上读到的 Linkr EDID（4 档）与另两份真实 EDID；另核每条模式报给系统的
// 时序、第一次提交与固件时序相同时不重配（喂板上的 VP2 时序读回）。
// D33：端口 0 的控制器参数表项与一次性准备的只读核对：GRF 与 TX_ON 喂板上原值，另喂 ext_port bit9 = 0、
// gate_con17 bit4 = 1 两组；端口 1 的表项与改动前相同。
// D35：两台扩展时源 1 的每帧翻页：喂转储与冷开机两次的板上原值（位图 {0x2, 0x1}、第 3 版参数、
// 段 2 的两个地址），源 1 的翻页写端口 0。
// D65：多平面探查档的翻页完成上报：喂探查档开机日志与完整转储的原值（呈现 flags 0x100c 与 0xc、
// 编号 10、地址 0xd7409000 与 0xd6c20000），核对报哪种垂直同步、关着的目标用哪个编号、探查档何时自退出。
// D36：第一个口离开拓扑后改扫固件帧缓冲：喂板上的复制 → 只用第二台、扩展 → 只用第二台、开机直接只用
// 第二台三种提交序列，核对端口 0 换到固件帧缓冲、只写 MST 与 CFG_DONE、目标 0 再进拓扑时换回源的地址；另喂端口 0
// 已生效模式大于固件帧缓冲（1600×1200 等）或行距不等（1280×720、1360×768）判不换。
// D37：写回让 PHY0 重新上锁：写回步骤表里 PHY0 一块是"按快照时的像素时钟重走初始化"（排在最前面、只一次），
// 不逐项写 12 个寄存器；换模式没写过 PHY0 时停止设备不重走，换模式成功后停止时重走，失败写回重走成功后再停止不重走；
// 喂板上固件的 VP2 时序读回算出 148500 kHz，锁相环参数与文档的 148.5 MHz 一档逐项相同，重走后 12 个锁相环寄存器
// 等于板上快照值、三个复位全部放开（含换模式失败留下的 lane 复位）。
// D41：光标图层：绑定计划喂板上两种布局（0x76543210 / 0xa5a47738 可绑，0x75643120 / 0xE4E47531 因 ESMART3 归 VP3
// 拒绝）与快照比对的各种不符；ESMART3 的 11 笔窗口写按光标缓冲的板上地址核对；快照项表里光标的 6 项、写回顺序与提交点；
// 照驱动的顺序走绑定 → 撤回，撤回后 6 项与层序等于快照、背景延迟与预扫描不动。绑定后的读回比对喂板上一次绑定的写入值与
// 读回值：REGION0_CTRL 写两笔（格式 0、WIN_EN 1）只比最终值，读回 1 不算不一致；四个 Alpha 读回不等时各算一处。
// D42：光标形状：DXGK_POINTERFLAGS 的三位、0 与保留位逐个喂；单色四种 AND/XOR 组合与反色、彩色预乘 Alpha（行距
// 不是 4 的倍数）、带掩码彩色的掩码 0 / 0xFF 与不合规值，形状框之外透明。
// D43：光标位置：图左上角在屏内、四边越界、贴边不到 4 像素、1×1 与 64×64、720p、屏外与 int32 两端的裁剪；位置更新的
// 5 笔与关窗口 1 笔、整组写回之后重绑的 11 笔（槽地址取板上光标缓冲 0xE6C10000 起的 16 KiB 槽）。
// D44：整组写回之后：失败写回与 10 秒重写回重绑、停止设备不重绑；指针的源喂板上的单口、扩展、复制与只用第二台；
// 快照计数的 esmart2 9 / esmart3 6 分组；照驱动顺序走绑定 → 失败写回 → 重绑开窗口 → 停止撤回。
// D45：显示器关闭时按端口关停与恢复：两个口各自的步骤与顺序（端口 1 关停同拔线撤回的顺序）、已关再关与已开再开
// 一笔不写、某一步失败后的处置（端口 0 换模式失败按快照写回）；恢复时的扫描地址喂板上两次提交的地址，端口 0 的图层几何喂
// 板上固件窗口；启动预检覆盖收尾门判与 hdmi1_en 清位纯函数，输入板上的 0x00060028 与正常开机的 0x00020008，
// 核对清位后的 0x00060008 与其它位不变，不模拟内核 MMIO 或复检编排。
// D46：关闭期间的事件表逐格：翻页、插拔、Commit、10 秒定时器、停止设备、光标，各在两个口都开、第一个口关、
// 第二个口关、都关四种状态下；第一个口的开关四种组合与各自的英文原因；复制时第二台等不等第一个口。
// D47：HwCursor / FirstPortModeset 的未设、0、1；ESMART3 的 AXI 读通道号：板上缺省冲突、ESMART2 已占目标号、
// 字段保留、绑定与重绑写表合入、撤回只写回两个字段。
// D48：0xE03 的连接掩码与序号：板上 SOC_STATUS1 原值取两口的 HPD，两口都接、只接一个、都不接，HpdForceMask
// 与真实断开叠加，掩码不变时序号不变，两个查询并发时用模拟的比较交换核对只加一次，另按上板步骤走一遍序号。
// D96 光标窗口"该不该开"的判定：128 格全组合逐格对照、逐条关掉一个输入钉原因、非 0 垃圾值照真；
// 源核对与放置用真实函数现算，输入板上对调线缆一轮实测的对调前后、复制、隐藏、换模式期间重装形状与
// 旧窗口的两档，其中"源 1 的形状被拒抹掉已装形状"就是板上光标画不出来那一格。
// D129 两个口的硬件光标：按一个口桌面窗口的几何放置（1:1、居中、放大、缩小与隔行取、贴边与凑偶）、第二个口
// ESMART1 的窗口写表（5 笔、带缩放的 7 笔、绑定的 11 笔）、第二个口光标图层的计划（板上状态 A 的两种桌面窗口）。
// D70：第一个口的插拔检测：线程采哪几个口（GpuDisplay × PortMask × Port0Hotplug，开关为 0 时与改动前
// 相同）；计数去抖两个方向都传 2 时与 D23 的状态机逐拍相同，端口 0 拔掉 8 拍、接上 2 拍，1～7 拍的抖动不报；子设备 0
// 报什么；翻转之后的几步（都不写寄存器）；快照时钟的 1000/1001 一档；HdmiTestMask bit0 的模拟拔掉 30 s 内自己恢复。
// 真实输入取板上两批插拔的 SOC_STATUS1 原值（运行中拔两根线、线拔着重启后插 Linkr）与快照时钟核对那一行
// （25 200 kHz、178:00/4f、7 of 12 differ）。
// D71：第一个口"在等"的计时：两个 QPC 读数（100 ns）取毫秒差（RkgDispCalcQpcAgeMs）——进"在等"的
// 时刻取差值为 0 ms，等 120 ms 后打开图层记 120；2 秒告警阈值（RKG_DISP_P0WAIT_WARN_MS）两侧各一格（1999 / 2000 /
// 2001 各钉住毫秒数），另把"到了阈值写不写那一行 W"的比较（RkgDispCalcPort0WaitWarn）按 0、1999、2000、2001 钉住，
// 再换一个阈值（500 与 4000 ms）核它确实按参数判、没有把 2000 写死；最后核没进过"在等"（Then = 0）与时钟倒退都回 0。
// D72 第一个口写回的处置：六种情形（没换过、换成不声明 SCDC 的显示器、换成能力足够的显示器、
// 取快照时没有 EDID、时钟收得下但没声明 SCDC、第一个口一直空着）× 三处入口（停止设备、换模式失败、10 秒重写回）；
// 判"换过没有"用两份 EDID 的指纹，判"当前这台收不收得下快照的时序"用它的链路上限与 SCDC 声明；没换过时整组写回快照，
// 换成不声明 SCDC 的显示器时扰码那一拍一步都不动显示器的 SCDC。输入用板上真实 EDID（Linkr 256 字节、
// 无 SCDC、上限 340 000 kHz；Pixio 384 字节、声明 SCDC）。
// D72：每口"当前桌面窗口"：记录到 MST 偏移的换算（Esmart 与端口表同值、Cluster 块 +0x10）、绑定窗口的
// 选择（调用方仍传 ESMART0，记录是 CLUSTER1 时换绑）、第二个口的绑定计划在状态 A 与状态 B 各一遍（幂等的槽与归属、
// 混合器按槽走）、开关 0 时计划与起点逐笔相同；换基址的写清单按记录取偏移（CLUSTER1 0x1210）在 D5。
// D73：第一个口快照加 Cluster 项：项表逐项对偏移与掩码（CLUSTER2/3 各 10 项、混合器 4/5 各 4 项，
// D30 一并核）；写回的写清单在"Cluster 开着"与"Cluster 从没开过"两种下各一遍，先关两个 Cluster、再写 ESMART2 的项，
// 同一笔提交。
// port0 restore diff：第一个口写回的差异行：75 项按块与槽号分 11 组（PHY0 12 项不分组）；开发板实测的停止设备快照值
// 与计数（75 写、62 同值）配上按代码推出的现值（设想值），核 13 项的分组与成文；另有 VP2 时序不同、容量不够时少列
// 不少计、记满时按组号挤掉末项三组。
// D74：第一个口换 CLUSTER2：换窗计划的矩阵（接管 × VP2 待机 × 快照 × ClusterValid × 开关 × 记录）、
// 结果码的英文名；正向读回不符时的当场写回清单（ESMART2 按快照开、CLUSTER2 关两笔，3 笔）；反向换回 ESMART2 的
// 四笔（MST 写正在扫的地址、REGION0_CTRL 按快照合入、CLUSTER2 关两笔）。
// D75：第一个口其余路径按当前桌面窗口：第 6 步两条去向与翻页打开/回退的写表按 DeskWin[0] 选
// （CLUSTER2 的关闭表只清两处使能位、数据笔原样；"写地址"支的 CLUSTER2 表使能开并过 SYS_STATUS0 电源核对）、
// 缓冲长度判定按 CLUSTER2 的窗口记录、光标读通道号按桌面窗口提出（ESMART2 CTRL1 / CLUSTER2 CTRL2 的字段位置）。
// D53：Gamma 斜坡换算：类型 0～5 与越界值；RGB256x3x16 与 DXGI_1（SDK 结构原样）换成 1024 项；恒等斜坡与
// 恒等曲线都得到恒等表；蓝通道 0.85；DataSize 不符、空指针；float 的 NaN、正负无穷、负数、非规格化数位型；有限范围压缩。
// D54：按目标的 Gamma 处置：每种斜坡类型一遍；目标号越界；复制模式下两个目标先后设不同斜坡（目标 0 装 VP2、
// 目标 1 只存不装）；目标未连接、口在待机、端口不可用；处置与原因的名字函数。
// D56：CFG_DONE 后的 DSP_CTRL 核对，输入板上 bit28 置上与丢失的原值；覆盖 bit22 自清、其它位变化与失败日志的三个值。
// D50：休眠恢复后重新接管显示的判定：三类（未变、固件改写了第一个口、第二个口丢失）与各自的组合；
// 另按原样喂板上两种接管回执：1920x1080 的有效回执与宽度为 0 的回退。
// D127 休眠恢复的"只换扫描地址"：读回值与目标比，四格（等于目标、是固件帧缓冲、是 0、其它地址）与状态名；
// 四组输入取板上实测的固件帧缓冲 0xe74d0000 与主表面 0xd919d000。
// D51：模拟固件接管的固定值与判定：停留固定 1 s、开关只有 1 受理，模拟前与模拟后的两组判定输入
//（模拟后应是"固件改写了第一个口 + 第二个口丢失"），两份板上回执原样喂进可用性判定。
// D59：停机交回保留哪个口：两个口都亮时目标 0、1 都回不支持；只有一个口亮时按原四行规则各一组，
// 入参目标取 0、1、2 与未初始化；原样输入板上的复制拓扑那一组，固件帧缓冲的几何取板上回执与回退两份原文。
// D60：停机交回前的清理：清黑范围按回报的行距与高度算（板上 1920×1080、行距 7680，两个口各一遍），
// 保留口的可见性窗口按口取；另喂宽 0、高 0、行距短于一行、超过 256 MiB、恰好 256 MiB、保留口号越界与空出参。
// D61：第二个口待机回执的处置：待机确认、没确认再关一次确认、再关仍没确认三种；回执与 dsp_ctrl 原样取
// 板上那一行（int_raw 0x000002af、dsp_ctrl 0x8000000f，polls 8 106 ms），确认的一组取同一位置上的 int_raw。
// D83～D86 窗口缩放：因子照 vop2_scale_factor（0x7FF7/0x7FF0/0x2002 的算例、2560↔1920 与
// 1440↔1080、校准循环）；缩放计划按 Linkr 1080p 与 Pixio 4K 双向四种缩放、1440p 的 ARCMAX、1366×768 的居中与
// 偶数取整、Cluster 4.01x / Esmart 9x / 源宽 4098 / Esmart 横向缩小奇数宽四类拒绝；支持位按同一函数判；
// 带缩放的窗口写表（4K↔1080p 的 SCL_FACTOR/SCL_CTRL/隔行取位、居中的 DSP_ST），1:1 的写表在 D17/D20 逐笔不变。
// D90 硬件设不上请求的模式：第二个口的尝试先后（请求 → 提交前 → 1080p60）与结果、第一个口回到提交前模式的四种处置
// （按板上固件时序判提交前的模式是不是固件模式）、两个口的结果合成 Commit 的结论与要换回的口；模式取 Pixio 与 Linkr
// 两份板上 EDID 的那几条与板上失败过的 1024x768@30（32 500 kHz）。
// D91 测试开关 DispTestCommitFail：位 × 端口 × 是否换回逐格核对，只作用于请求的模式。
// D92 提交失败之后的恢复：哪些口排恢复、线程到点怎样处置、接回之后重新套用的那一次不受测试开关影响；时刻取板上
// 失败序列（第一次失败、0 条路径的提交、第二次失败），按驱动的提交与热插拔线程用同一组纯函数走完一整轮。
// D93 HDMI 音频包的纯函数：N 与 CTS（规范推荐的六档、32/44.1/48 kHz 三族与表外算式）、通道状态、音频信息帧与
// 三个寄存器字、打开音频包的条件、只读记录的寄存器表；真实输入取板上的 CMU_STATUS 四个读数与两个字符率
// （1080p60 的 148 500、Pixio 2560×1440 的 241 700）。
// D110 音频回调对象的消息：与社区驱动补丁的 RK_HDMI_AUDIO_MSG 同布局（168 字节），状态构造、两份状态比较与
// 查询应答的各拒因；真实输入是 Pixio 与 Linkr 两份 EDID 现造的 ELD，查询字段照补丁的 Size 168 / Version 1 /
// Type 2 / Port 1 填。
// D98 内容类型：AVI 的 ITC 与 CN。基准取开发板第二个口那一帧（VIC 16、Q = 2、校验和 0x55），
// 图形/照片/影院/游戏四档核下标 6 的 ITC 0x80、下标 8 的 CN 0x00/0x10/0x20/0x30、下标 5 保持 0 与校验和
// 0xD5/0xC5/0xB5/0xA5；另核系统四个枚举值的映射
// （视频 → 影院，未初始化/未指定 → 图形）与第一个口的适用范围。
// D107 类型 19 在开发板次序的时点回答（EDID 已读进缓存、模式表尚未生成；次序里的描述符查询在
// 驱动侧，主机单测不调用它），两台真实 EDID 各走一遍，核对类型 19 在模式表生成之前就能答，且解析结果与模式表
// 逐项相同；缓存为空或长度不符才拒绝。
// D115：HDR10 纯函数：DRM 静态元数据信息帧（30 字节，Pixio 的 EDID 换算值与校验和 0x6e、缺省帧、
// 超出 16 位的截断）、元数据收取（Type 1 / Size 28 收下、Type 0 清回缺省、其余类型与长度与空指针不收）、
// AVI 的 BT.2020 色度（C = 3、EC = 6，与 Q / ITC / CN 同字节）。
// D116：DRM 信息帧的写序列：30 字节按 dw-hdmi-qp 的打包写进 0xc60～0xc7c 八个字（Pixio 帧逐字钉住、
// 缺省帧、容量不足与空指针）、PKT_EN 的 bit17 置清、第一个口白名单恰好放行这八个字、快照 PKT_EN 掩码含 bit17。
// D117：元数据交接：收下的两类（Type 1 的 28 字节、Type 0 清回缺省）落进待写槽，不收的一个字节都不写；
// 热插拔线程按 HDR 开着、待写序号非 0 且与本口已写序号不同才重写信息帧。
// DPA-OUT-TGT-MODE 目标 2（DP）的模式表：V0PLL 选频的 12 行（期望值由 test\dp_v0pll_ref.py 按 72 个频点与分频
// 1～128 算出，含 601 000 kHz 不可得）、带宽的 4 行 × 2/4 通道 × RBR/HBR/HBR2/HBR3、DP 时序的六条原因与三条边界、
// 三份板上 EDID（Pixio、SAMZHE、Linkr）在 4 通道 HBR2 下的表与 Pixio 4K60 在 2 通道下被丢，以及 DPCD 的
// MAX_LINK_RATE 0x14/0x1E/0x08 与连接器 4/2 通道取较小值后喂进同一张表。
// DPA-OUT-TGT-SET 目标 2（DP）换模式的第 2 步：V0PLL 与 dclk_vop0 的十笔写入（148 500 与 533 250 kHz 两档逐笔对
// 偏移、掩码与值，期望值由 tmp 下的脚本算出）、参数的边界，以及"与当前相同时不重写"的判定（当前值取板上实测的
// PLL_CON(88)～(94) 与 MODE_CON0 等七个读数，按序列模拟写完再判，逐个字段改坏各判一次）。
// KMD-DIAG-DDIAG 显示诊断的纯映射：非侵入与侵入两种读法逐字段（连接、拓扑、链路、模式、就绪、扫描三态、帧内容、
// 欠载、带宽），采样伽马 16 个下标与恒等、平方两条 LUT，float 位型 0～1023 全量；真实输入取板上两个口的一组
// link 读数（char/link_max/link_why/int_raw），越界目标号与没接显示器的处置各钉一遍。
// D155 周期帧通知在中断镜像里的行标志 1 位（每个目标一位，位号 8 + 目标号）：六个不带这一位的镜像与起点逐格相同，
// 只有 VP2 的行标志位时开 VP2，第二个口在运行加 VP0 的行标志位时开 VP1 与 VP0；另核这一位单独出现时打开本目标的
// VP，以及口一直开着而只有这一位变化时 RkgDispCalcIrqPortAct 回 KEEP（改写 INT_EN 由 RkgDispIrqApply 的另一条
// 规则做，不重开、不清帧开始（场）的 pending）。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 用驱动同一份 driver\dispout_calc.c 与 dispout_regs.h 在 x64 用户态编译运行，核对驱动的寄存器表、
// 写编码与中断位。
// D5 的写钩子照 archive/display/test/hdptx_test.c 的 S91Write32 / S91Read32：换基址的两笔写（RkgDispCalcBaseWriteTable
// 的写清单）经 BaseEmit 打到假寄存器数组上，按笔数判"非法端口、非法 PA 时零写入"。
// 用法：hosttest_disp.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或
// "RESULT: FAIL (n)"；退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：本文件与 test\disp\test_*.c 各编成一个目标文件，再同 driver 下的显示纯函数
//   源文件一起链接；/W4 /WX /utf-8 /I ..\driver。
// 文件分工：本文件只有检查骨架（Check、Section、分节小计）、几个跨节共用的辅助（EDID 解析的缺省上限、路径喂源、
//   取时序与模式表挑选）与 main；各节按子系统分在 test/disp/test_*.c，跨源文件共用的声明在 test/disp/hosttest_disp.h。
//   新增一节时，在对应的 test_*.c 写入口函数、在 hosttest_disp.h 声明、在 main 里按位置调用；main 的调用顺序就是
//   输出顺序。
#include "disp/hosttest_disp.h"

// EDID 解析的各组用例按同一组上限调 RkgDispEdidParseEx：时钟 297 MHz、不限宽高、不看链路上限、只收 RGB 模式。
RKG_DISP_EDID_STATUS
EdidParseDefault (const uint8_t *Edid, uint32_t Len, RKG_DISP_EDID_INFO *Info, RKG_DISP_EDID_MODE *Modes,
                  uint32_t MaxModes, uint32_t *OutCount)
{
  RKG_DISP_EDID_LIMITS Lim;

  Lim.MaxClockKhz = RKG_DISP_EDID_CLOCK_LIMIT_KHZ;
  Lim.MaxHActive = 0xFFFFu;
  Lim.MaxVActive = 0xFFFFu;
  Lim.UseLinkMax = 0u;
  Lim.Y420 = 0u;
  return RkgDispEdidParseEx(Edid, Len, &Lim, Info, Modes, MaxModes, OutCount);
}

// 驱动由路径表得到"每个目标由哪个源喂"的方式：先按 RkgDispCalcTopologyValid 判整张拓扑，再把每条路径记进源的
// 目标位图，由 RkgDispCalcMaskFeeds 重建喂源（提交写完记录后的同一步）。回 0 = 拓扑不合格或 Feed 不够两项。
// 目标位图按三个源建：只建两个源时源 2 的路径会静默丢掉。
uint32_t
PathFeeds (const RKG_DISP_PATH_PAIR *Paths, uint32_t Count, uint32_t *Feed, uint32_t Max)
{
  uint32_t Masks[RKG_DISP_SRC_COUNT] = { 0u, 0u, 0u };
  uint32_t i;

  if (Feed != NULL) {
    for (i = 0u; i < Max; i++) {
      Feed[i] = RKG_DISP_FEED_NONE;
    }
  }
  if (RkgDispCalcTopologyValid(Paths, Count) == 0u) {
    return 0u;
  }
  for (i = 0u; i < Count; i++) {
    if (Paths[i].Source >= RKG_DISP_SRC_COUNT) {
      return 0u;
    }
    Masks[Paths[i].Source] |= RKG_DISP_PORT_BIT(Paths[i].Target);
  }
  return RkgDispCalcMaskFeeds(Masks, RKG_DISP_SRC_COUNT, Feed, Max);
}
// 旧的按五元输出取时序的写法（单测里核对总尺寸与整数刷新率用）：Vs 是有理数刷新率四舍五入后的整数 Hz。
uint32_t
HostSignal (const RKG_DISP_EDID_MODE *Mode, uint32_t *Ht, uint32_t *Vt, uint32_t *Vs, uint32_t *Hs, uint32_t *Pr)
{
  RKG_DISP_SIGNAL_KEY K;

  if (RkgDispCalcSignalFromMode(Mode, &K) == 0u) {
    return 0u;
  }
  if (Ht != NULL) {
    *Ht = K.HTotal;
  }
  if (Vt != NULL) {
    *Vt = K.VTotal;
  }
  if (Vs != NULL) {
    *Vs = (uint32_t)(((uint64_t)K.VSyncNum + K.VSyncDen / 2u) / K.VSyncDen);
  }
  if (Hs != NULL) {
    *Hs = K.HSyncHz;
  }
  if (Pr != NULL) {
    *Pr = K.PixelRateHz;
  }
  return 1u;
}
// 模式表内容核对：在表里找宽高相同、整数刷新率（四舍五入）等于 WantHz 的第一条；WantHz 为 0 时取同宽高第一条。有同宽高
// 而刷新率都不等时取同宽高第一条并令 *Exact = 0。回 1 = 有同宽高的模式。驱动的提交不按宽高与整数刷新率挑模式（按
// RkgDispCalcModeMatch 精确找），这里只用来断言模式表里有哪些条目、排在第几条。
uint32_t
HostPick (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Width, uint32_t Height, uint32_t WantHz,
          uint32_t *OutIndex, uint32_t *OutChosenHz, uint32_t *OutExact)
{
  uint32_t First = 0xFFFFFFFFu;
  uint32_t Chosen = 0xFFFFFFFFu;
  uint32_t I;
  uint32_t Hz;

  if (Modes == NULL || Count == 0u || Width == 0u || Height == 0u) {
    return 0u;
  }
  for (I = 0u; I < Count; I++) {
    if (Modes[I].HDisplay != Width || Modes[I].VDisplay != Height) {
      continue;
    }
    if (First == 0xFFFFFFFFu) {
      First = I;
    }
    if (HostSignal(&Modes[I], NULL, NULL, &Hz, NULL, NULL) == 0u) {
      Hz = 0u;
    }
    if (WantHz == 0u || Hz == WantHz) {
      Chosen = I;
      break;
    }
  }
  if (First == 0xFFFFFFFFu) {
    return 0u;
  }
  if (OutExact != NULL) {
    *OutExact = (Chosen != 0xFFFFFFFFu) ? 1u : 0u;
  }
  if (Chosen == 0xFFFFFFFFu) {
    Chosen = First;
  }
  if (OutIndex != NULL) {
    *OutIndex = Chosen;
  }
  if (OutChosenHz != NULL) {
    if (HostSignal(&Modes[Chosen], NULL, NULL, OutChosenHz, NULL, NULL) == 0u) {
      *OutChosenHz = 0u;
    }
  }
  return 1u;
}
// ---- 检查与分节小计（骨架同 hosttest_core.c） ----------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
// 汇总表按 Section() 的先后存每节一行，main 末尾统一打印。节数要运行到最后才知道，编译期核对不了，所以在
// Section() 里核对：行数用完时记一条 FAIL（RESULT 随之为 FAIL）并提示加大 HT_SUMMARY_ROWS，不静默丢掉汇总行。
#define HT_SUMMARY_ROWS   256
static char gSummary[HT_SUMMARY_ROWS][96];
static int  gSecCount;

void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

void
Section (const char *Name)
{
  if (gSecName != NULL) {
    if (gSecCount < HT_SUMMARY_ROWS) {
      snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-12s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
    } else {
      Check(0, "summary table full (%d rows), no summary row for section \"%s\": raise HT_SUMMARY_ROWS",
            HT_SUMMARY_ROWS, gSecName);
    }
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
int
main (void)
{
  TestIrq();
  TestChildTable();
  TestTopology();
  TestModeTable();
  TestVop2Base();
  TestScanAddrUsable();
  TestFlipSpan();
  TestScanLine();
  TestDirectFlip();
  TestTiming();
  TestPhy();
  TestBlueScreen();
  TestBsPick();
  TestBsBuffer();
  TestApCheck();
  TestMpoCheck();
  TestMpo3Check();
  TestMpoSource1();
  TestMpoFlipDone();
  TestPll();
  TestRatApprox();
  TestVpTiming();
  TestRotation();
  TestLayer();
  TestPathFields();
  TestLayerGeom();
  TestScaleFactor();
  TestScalePlan();
  TestScaleSupport();
  TestScaleWrites();
  TestPathScale();
  TestPathPair();
  TestRefreshRational();
  TestWireRate();
  TestPort1BindScale();
  TestPort0Scale();
  TestCloneCofunc();
  TestCloneSrcBound();
  TestPostRegion();
  TestPort1Modes();
  TestVsyncTargets();
  TestFlipPerPort();
  TestCloneVidPn();
  TestIrqInit();
  TestIrqRearm();
  TestPfnMirror();
  TestIrqMirror();
  TestIrqSetup();
  TestPathFeeds();
  TestFlipTargets();
  TestCommitSourceOff();
  TestPort1ModeSwitch();
  TestHpd();
  TestHpdPulse(kEdidPixio, (uint32_t)sizeof(kEdidPixio));
  TestSnap();
  TestPort0();
  TestDdcIctrl0();
  TestDdcI2cmLayers();
  TestHdcpDecode();
  TestPort0Modes();
  TestPort04k60();
  TestPort0WaitTiming();
  TestPort0WaitHidden();
  TestPort0Ctrl();
  TestLinkPlan();
  TestLinkSteps();
  TestPort1Pick();
  TestWiringTables();
  TestPort0EdidTable();
  TestScdcWatch();
  TestScdcWatchGrace();
  TestScdcFailLevel();
  TestScdcRelink();
  TestScdcRelinkTdrGate();
  TestDeskEnAfterTdr();
  TestDeskEnAfterTdrDp();
  TestDpDeskClose();
  TestDeskEnAfterTdrBugcheck();
  TestHpdTestSwitches();
  TestPort0ScdcWatch();
  TestScdcWatchEdidGate();
  TestHdmi20Rework();
  TestStopOrder();
  TestPort0FwScan();
  TestPort0Relock();
  TestPort0LayerSnap();
  TestPort0ScanPick();
  TestPort0FwFit();
  TestCursorLayer();
  TestCursorShape();
  TestCursorPlace();
  TestCursorIova();
  TestCursorAfterRestore();
  TestCursorGate();
  TestCursorTwoPorts();
  TestPowerSteps();
  TestPort1ConnectReadiness();
  TestPowerEvents();
  TestPort0PowerOffDefault();
  TestDisplaySwitchAndCursorReadId();
  TestDeepColor();
  TestSwitchKinds();
  TestDeepColorDefault();
  TestConnState();
  TestPort0Hotplug();
  TestWinResources();
  TestWinResourcesVideoIrqs();
  TestDpWindowResource();
  TestGammaWindowResource();
  TestGammaLut();
  TestGammaDspReadback();
  TestGammaTiming();
  TestGammaRamp();
  TestColorTransformDefault();
  TestCtmPreset();
  TestTargetGamma();
  TestQuantRange();
  TestResumeTakeover();
  TestResumeSimulation();
  TestResumeScanState();
  TestPostKeep();
  TestPostClean();
  TestPort1StandbySettle();
  TestPort0WriteBack();
  TestDeskCluster();
  TestPort0ClusterSnap();
  TestPort0RestoreDiff();
  TestPort0DeskSwitch();
  TestPort0HandbackFail();
  TestPort0DeskLayer();
  TestSourceVisibility();
  TestWindowPitch();
  TestPllSdiv();
  TestPort01080p30();
  TestCommitFailBack();
  TestCommitFailSwitch();
  TestCommitFailRecover();
  TestPort1QueuedDisc();
  TestAudioPackets();
  TestEld();
  TestAudioAcrSpec();
  TestAudioCallback();
  TestAudioPort0Points();
  TestHdmiQpCmuGuard();
  TestHdmiQpAviLinux();
  TestSetTimingPaths();
  TestSetTimingsDefault();
  TestHdrCapsDefault();
  TestSetTimingOutput();
  TestSetTimingTarget2();
  TestWireFormat();
  TestYuvOutput();
  TestYuv420Output();
  TestAviContent();
  TestHdr10Infoframe();
  TestDrmInfoframe();
  TestDpHdr10();
  TestHdrMetaHandoff();
  TestHdrCaps();
  TestMonitorLinkCaps();
  TestS3dPairing();
  TestColorimetryOverrides();
  TestColorimetryOverridesOrder();
  TestHdrSourceMode();
  TestHdrSourceModeSize();
  TestS3dFlipWrites();
  TestFlipAfbc();
  TestDeskAfbcScale();
  TestDeskLinearScale();
  TestResumeLayout();
  TestDeskOpenPlan();
  TestFlipRefuse();
  TestFlipRebind();
  TestPort1DeskWant();
  TestPort0FlipPlan();
  TestPort1FlipPlan();
  TestChildPowerAction();
  TestSetTimingPower();
  TestSetTimingKept();
  TestPort0RetryVerdict();
  TestPowerColor();
  TestPort0CloseWait();
  TestPort0VpHalt();
  TestPort0EdidReadPlan();
  TestPort0EdidPlanHpd();
  TestAfbcScanout();
  TestAfbcOverlayScanout();
  TestDeskClCtrl1();
  TestClAfbcRef();
  TestDeskResize();
  TestTargetOrderForSource();
  TestDpMode();
  TestDpWire();
  TestDpVp0Wire();
  TestDpEvent();
  TestDpWatch();
  TestDpRetry();
  TestDpSetClock();
  TestDpSetMode();
  TestDpPort1Check();
  TestFwDpIfClear();
  TestDpAfbc();
  TestPort0LinkOff();
  TestPort0WbLinkOrder();
  TestPort0WakeGeom();
  TestPort0PowerOnFail();
  TestPort0RestoreCmu();
  TestDpPortZeroRange();
  TestTarget2Topology();
  TestPort0PowerOnFailDisconnect();
  TestVisCloseAndFaultTest();
  TestTdrScanClose();
  TestMpoAllOffVpStandby();
  TestPort0RestartEdidAndCloneVsync();
  TestDispDiag();
  TestConnChange();
  TestSetTimingConnId();
  TestPortReady();
  TestEngineResetPlan();
  TestEngineResetWords();
  TestEngineResetRestore();
  TestDispPwr();
  TestDispPwrRefs();
  TestDispPwrEnsure();
  TestInterlacedModes();
  TestInterlacedTiming();
  TestInterlacedVidpn();
  TestInterlacedScanLine();
  TestWbPlan();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
