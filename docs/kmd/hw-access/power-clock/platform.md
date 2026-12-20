# RK3588 的 PMU、CRU 与开机状态

本文件留本模块的用法与开机状态。PMU、CRU 的寄存器偏移、位含义、写协议、PLL 频率与电压集中在 [RK3588 的 PMU、CRU 与电压](../../../external/mali-g610/power-clock.md)。

## 本模块的做法

- PMU 基址 `0xFD8D8000`、CRU 基址 `0xFD7C0000`，都在常开域；GPU 断电时也能读写。
- 每次都是整 32 位直写，不做读改写，因此动不到别的电源域。
- GPU 门控：开 bit1/4/6/7 写 `0x00D20000`，关写 `0x00D200D2`。
- 设频率只用 GPLL/CPLL 整数分频；频率表与注册表 `GpuClockMHz` 归[频率选择](../../power/clock-rate/README.md)。
- 本驱动不走 SCMI：BL31 的 SCMI 时钟 5 对 GPU 的门控是空操作，真正的门控是 CRU 的这四位。
- `SOFTRST_CON67` 是同一组复位线，本驱动只读不写。
- GPU 域断电时读 `0xFB000000` 段会让总线报错，因此任何 GPU 访问前先过前置检查。

## 开机时的状态

- 开机时 GPU 域是断电的，读数见 [RK3588 的 PMU、CRU 与电压 › 开机时的状态](../../../external/mali-g610/power-clock.md#开机时的状态)；固件不给 GPU 上电。
- PMU 与 CRU 整页在断电时也能读，见 [开机时的状态](../../../external/mali-g610/power-clock.md#开机时的状态)。
- 两边的固件不同，不要按 Linux 的值写死；Linux 侧的取值见 [开机时的状态](../../../external/mali-g610/power-clock.md#开机时的状态)。

## 电压

- 供电与 UEFI 设的初始电压见 [电压](../../../external/mali-g610/power-clock.md#电压)，之后没人改。
- Windows 下没有 RK806 驱动，注册表参数里也没有调压项。
- 本板电压够当前频率；往更高的频率要动电压，见 [电压](../../../external/mali-g610/power-clock.md#电压)。
- 频率与电压的对应、允许的频率表归[频率选择](../../power/clock-rate/README.md)，本模块只按选定的频率写 CRU。

## 不在本模块的同类寄存器

| 地址 | 内容 | 归属 |
|---|---|---|
| `0xFDF35000` 起四个口 | GPU 的 QoS（PRIORITY、MODE、BANDWIDTH 等），断电时不能读 | 不访问；带宽问题另做 |
| `0xFD5A0000` | GPU GRF 里的 PVTPLL，只有走 PVTPLL 才用 | 不用，驱动一律走普通 PLL 路径 |
| `0xFEB20000` | RK806 的 SPI 口，写 PMIC 用 | 不访问 |
