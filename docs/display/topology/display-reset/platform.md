# 显示引擎复位的平台事实

本文件写 WDK 对 `DxgkDdiResetDisplayEngine` 的规则、CRU 与 VOP2 的复位位、参考实现的复位做法与开发板读数。

## WDK 的规则

原型在 WDK 头里：

```c
typedef struct _DXGKARG_RESETDISPLAYENGINE {
    UINT64 InputFlags;   // in: Reserved for future use.
    UINT64 OutputFlags;  // out: Reserved for future use.
} DXGKARG_RESETDISPLAYENGINE;
```

`DXGKDDI_RESETDISPLAYENGINE` 的 IRQL 注解是 `PASSIVE_LEVEL`；`DRIVER_INITIALIZATION_DATA` 里的 `DxgkDdiResetDisplayEngine` 从 Windows 11 24H2（3.2 档）起可用 [SDK: shared/d3dkmddi.h:11207-11223]、[SDK: km/dispmprt.h:3040]。

- 说明页只有一句："A pointer to the DxgkDdiResetDisplayEngine callback function." [参考: ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/ns-dispmprt-_driver_initialization_data.md:832-834]。
- 复位做什么、系统何时调用、失败之后系统是否改做整卡超时恢复，说明页与头文件都没有写。本机查过的位置：上述两处、`ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/`（没有 `nc-d3dkmddi-dxgkddi_resetdisplayengine.md`）、`ext-src/windows-driver-docs/windows-driver-docs-pr/display/` 与 `thread-synchronization-and-tdr.md`。都未查到，本模块按第 3 节的参考做法确定语义。
- 两个标志都是保留字段。本驱动把 `OutputFlags` 写 0，`InputFlags` 只写进日志。

## CRU 与 VOP2 的复位位

`SRST_A_VOP` 在 CRU 主块的 `SOFTRST_CON52`：偏移 `0x0AD0`（`SOFTRST_CON(n)` = `0xA00` + 4n），bit9 是 `aresetn_vop`，高 16 位是低 16 位的逐位写使能。置位写 `0x02000200`，放开写 `0x02000000` [参考: ext-src/rk3588-trm/text/part1-ch02-cru.txt:16005-16035]。

同一寄存器的其它位：bit8 是 `hresetn_vop`（寄存器总线）、bit13 是 `dresetn_vp0`、bit14/15 是两个 `dresetn_vp2hdmi_bridge`；`SRST_D_VOP1`～`3` 在 `SOFTRST_CON53`。本模块只动 bit9：

- 寄存器总线复位同样会清空 VOP2 的寄存器。AXI 复位已经把寄存器恢复为缺省（见"AXI 复位清掉的状态"），本模块按复位前的读回写回全局寄存器，因此改复位 `SRST_H_VOP` 不带来新的恢复需求；它仍不动，因为参考实现只复位 AXI。
- `dclk_vp0`、`dclk_vp1` 的复位挂着 HDMI 像素时钟的分频器 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12835-12844]。复位它们会让正在用 PHY 锁相环出时钟的口断时钟。

AXI 复位后的寄存器是否保留，TRM 与参考实现都没有写。开发板实测：AXI 复位把 VOP2 的寄存器恢复为缺省值（见下一节）。本模块复位前后各读五项，不同的项写日志并记进结论，不因此判失败；复位清掉的全局状态在重新点亮之前恢复。

## AXI 复位清掉的状态

开发板实测（两个口都在出图时复位，五项读回）：

| 项 | 复位前 | 复位后 | 说明 |
|---|---|---|---|
| `SYS_PD_CTRL` | `0x00000000` | `0x000000ff` | 窗口电源域全关（bit0～3 是 CLUSTER0～3，bit7 是 ESMART，bit4～6 含 DSC） |
| `SYS_STATUS0` | `0x00001002` | `0x0000ff02` | 状态位 bit8～15 全为 1，与上一行一致 |
| 第二个口 `VTOTAL_VS_END` | `0x04650005` | `0x00fa000a` | 回到缺省时序 |
| 第一个口 `VTOTAL_VS_END` | `0x08ca000a` | `0x00fa000a` | 回到缺省时序 |
| `CFG_DONE` | `0x00008006` | `0x00000000` | bit1、bit2 是两个口尚未自清的提交位，复位后清零；bit15 `sw_global_regdone_en`（全局提交使能，不是提交位）也被清成 0 |

窗口电源域关着时，第二个口的启动预检报 `esmart_pd 0x0000ff02 miss`，光标与图层撤回的提交超时。VP 块与 SYS_CTRL 块的寄存器都回到缺省，因此本模块按"整个寄存器文件回到缺省"处理。复位之后要重新设置、而重新点亮入口不写的全局寄存器与来源：

| 寄存器 | 偏移 | 复位值 | 复位后的影响 | 来源 |
|---|---|---|---|---|
| `SYS_CTRL_REG_CFG_DONE` 的 bit15 `sw_global_regdone_en` | `0x000` | TRM 写 1，开发板实测复位后为 0 | 全局提交使能为 0：各口的提交位不把影子寄存器装进生效寄存器。`[31:16]` 是 `[15:0]` 的写掩码；本驱动与参考的提交值都带 bit15 而不带它的写掩码位（`RK3568_VOP2_GLB_CFG_DONE_EN \| BIT(vp) \| BIT(vp) << 16`），按 TRM 的写掩码规则这样写不改 bit15。参考在复位之后的下一次启用里由 `vop2_initial` 单独置它 | 开发板实测；[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4281-4300]；[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:2264、5572] |
| `SYS_CTRL_POWER_CTRL`（`SYS_PD_CTRL`） | `0x034` | 窗口电源域关 | 窗口块不可读写；第二个口预检失败 | 开发板实测；[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2175、5354] |
| `SYS_CTRL_DSP_INFACE_POL` | `0x030` | `0x00000000` | bit28 `regdone_imd_en` 为 0、bit31～30 `regdone_sel` 为 VP0：`DSP_INFACE_EN`、`DSP_INFACE_CTRL`、`DSP_INFACE_POL` 只在 VP0 的帧同步生效。VP0 待机时两个 HDMI 接口的使能与分频一直不生效 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5248-5275] |
| `SYS_CTRL_DSP_INFACE_EN` | `0x028` | `0x00000000` | HDMI0、HDMI1 接口没有使能，也没有 VP 选择 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2166、4958] |
| `SYS_CTRL_DSP_INFACE_CTRL` | `0x02C` | `0x00000000` | 两个 HDMI 接口的 dclk 与 pixclk 分频回到缺省 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2169、5089] |
| `SYS_CTRL_AUTO_GATING_CTRL_IMD` | `0x008` | `0x9FFF7DFF` | 各接口像素时钟使能与自动门控回到缺省 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2145、4421] |
| `VOP2_OVERLAY_CTRL` | `0x600` | `0x00000000` | 层序寄存器的立即生效位为 0 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2438] |
| `VOP2_OVERLAY_LAYER_SEL` | `0x604` | `0x76543210` | 层序回到缺省 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2440] |
| `VOP2_OVERLAY_PORT_SEL` | `0x608` | `0xA0507753` | 窗口归属与 port mux 回到缺省，与本驱动的层序记录不一致 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2449] |
| OVERLAY 块其余各项（混合器、背景混合、延迟数） | `0x60C`～`0x6F8` | 见 TRM | 回到缺省 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2451-2642] |
| SYS_CTRL 的 AXI、LUT、OTP、LUT 选口、电源域稳定计数、行标志 | `0x010`～`0x01C`、`0x024`、`0x038`、`0x03C`、`0x050`～`0x05C`、`0x070`～`0x07C` | 见 TRM | 回到缺省 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2145-2230] |

视频端口块（时序、`DSP_CTRL`、`DSP_BG`、`CLK_CTRL`、后处理）与窗口块也回到缺省，由重新点亮入口按软件状态整份重写。中断使能由重新点亮入口按镜像重设。CRU 的像素时钟源（`0x4C0`）、两个 GRF 页与 HDPTX PHY 不在 VOP2 里，不受影响（开发板日志：复位后 `cru 0x4c0 0x00000c01`、`vo_con 0x0c 0x00002e00` 与复位前相同）。

瑞芯微内核的初始化对同一组寄存器的做法：先打开 ESMART 电源域，再置 `ovl_port_mux_cfg_done_imd`（`OVL_CTRL` bit28）与 `if_ctrl_cfg_done_imd`（`DSP_INFACE_POL` bit28），再写层序与端口归属；随后在启用视频端口时写接口使能、选择与分频 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5416-5605]、[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:12622-12645]、[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6866-6951]。EDK2 的 `Vop2GlobalInitial` 同样写 `SYS_PD_CTRL` 为 0，并置两个立即生效位 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:847-873]。TRM 的 HDMI 输出流程同样要求先开电源域、再使能接口并打开 `hdmieDP0_pixclk_enable` [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:24396-24403]。

## HDMI 控制器的时钟状态

`CMU_STATUS`（控制器偏移 `0x0B0`）的 bit1、bit3、bit5 分别是 IPI、VIDQP、LINKQP 三路时钟的关闭位，1 = 关；三路全开才允许访问 `0x0B0` 以上的控制器寄存器（本驱动 `dispout_hdmiqp.h` 的 `RKG_DISP_HDMIQP_CMU_*`）。厂商驱动以 `CMU_STATUS & 0x15 == 0x15`（三个开启位）判控制器时钟已开 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:77、5088]。

- 开发板实测：复位之后重新点亮，PHY 已锁相、VP2 已出时序，`cmu_status 0x0000025a`：bit1 与 bit3 为 1（IPI、VIDQP 关），bit5 为 0（LINKQP 开）；等 105 ms 不变。
- IPI 与 VIDQP 随 VOP2 本口接口输出的像素时钟开启，它们关着说明 VOP2 一侧的接口没有生效；LINKQP 随 PHY 的链路时钟。依据是上一条的读数与 TRM 的 HDMI 输出流程 [推断]。上一节的 `DSP_INFACE_POL` bit28 为 0 正好让接口使能与分频不生效。
- 三路全开的读数：`0x00000255`（开发板实测：换模式之后三路时钟开着时的读数，本驱动 `RkgDispHdmiQpCtrlConfig` 的说明引用的板上记录）。

## 参考实现的复位做法

瑞芯微内核在最后一个视频端口停用时按下面的次序收尾（`vop2_disable` 的末尾）：

1. 关 AXI 中断。
2. IOMMU 在用时置 `dma_stop`，等寄存器写生效，再从设备分离 IOMMU（`rockchip_drm_dma_detach_device`）。注释写明"vop2 standby complete, so iommu detach is safe"：待机完成之后才能分离。
3. `vop2_power_off_all_pd` 关 VOP2 内部的窗口电源域。
4. `vop2_clk_reset(vop2->axi_rst)` 复位 AXI：注释"Reset AXI to get a clean state, which is conducive to recovering from exceptions when enable at next time (such as iommu page fault)"。
5. 关时钟、`pm_runtime_put_sync`。

[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:6215-6258]

复位的脉冲形状在 `vop2_clk_reset`：置位、`udelay(10)`、放开 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1798-1814]。本模块取同样的 10 µs。

本驱动在"最后一个口停用"时不关时钟；`DisplayRtpm` 为 1 时，关停最后一个出帧的口在写待机之前把挂在该口视频端口上的 Cluster 域随帧关掉，见[显示控制器电源组件 › platform.md](../display-power/platform.md)。

## IOMMU 的停与接

瑞芯微内核在停用视频端口时先置 `dma_stop`、再从设备分离；重新启用时再接管。本驱动的两个现成路径：[扫描段](../../../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`）的接管（开机、恢复）与交回（停设备、交回固件）。

- 交回停止：`RkgVopMmuIrqMask(0)` → `RkgDxgkSynchronize` → `RkgVopMmuIrqClaim(0)` → `RkgVopMmuStop(1, …)`。交回路径还要拆页表、把扫描交回固件，复位不用那两步。
- 接管重接：`RkgVopMmuPagingOn(0, …)` → `RkgVopMmuIrqClaim(1)` → `RkgVopMmuIrqMask(1)` → `RkgVopMmuSetReady(1)`。
- 两个入口的 IRQL 与锁要求见扫描段的文档；复位在持 `Disp->Lock` 的 PASSIVE 环境下调用，与接管、交回的调用环境相同。

## 读回的五项

| 项 | 寄存器 | 位置 |
|---|---|---|
| 窗口电源域控制 | `SYS_CTRL_POWER_CTRL`（代码里记作 `SYS_PD_CTRL`） | VOP2 主窗 `+0x034` |
| 窗口电源域状态 | `SYS_CTRL_STATUS0` | VOP2 主窗 `+0x060` |
| 第二个口的 `VTOTAL_VS_END` | VP1 的时序寄存器 | VP 块 |
| 第一个口的 `VTOTAL_VS_END` | VP2 的时序寄存器 | VP 块 |
| 提交位读回 | `CFG_DONE` | VOP2 主窗 |

五项都在 VP 块或 SYS_CTRL 块里，不在窗口电源域里，电源域关着也可读。

## 开发板读数

`gpudiag vop2 -raw` 在 Windows 一侧读到的值（只有第一个口出图）：

| 读数 | 值 | 说明 |
|---|---|---|
| `SYS_PD_CTRL`（`0x034`） | `0x00000000` | CLUSTER0～3 与 ESMART 都上电（位 = 1 表示关电） |
| `SYS_STATUS0`（`0x060`） | `0x00001002` | bit8～11 与 bit15 都是 0，与上一行一致；其余位是 DSC 与 MMU 状态 |
| VP2 的 `VTOTAL_VS_END`（1080p60） | `0x04650005` | 总行数 1125、场同步结束 5 |
| `CFG_DONE` 提交之后 | `0x00008000` | 第一个口的提交位 |

两个口都出图时的读数待补；补到之前以本次读数为准。开发板手册提醒：在 Armbian 下用 `/dev/mem` 读显示寄存器可能使整机停止响应，读数只在 Windows 一侧取。
