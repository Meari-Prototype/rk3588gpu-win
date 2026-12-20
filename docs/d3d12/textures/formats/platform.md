# 格式能力的运行时查询

上级：[格式表与格式能力](README.md)。本驱动的回答规则见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

本文件写 D3D12 运行时在 `11_0` 等级建设备期间向驱动查询的格式与采样档，以及开发板上的回答。运行时查询什么取自开发板实测，从实测推出的部分标注 `[推断]`。

## 运行条件

两个架构（ARM64、x64）各运行一次 `RK_D3D12=1 RK_D3D12_LEVEL=11_0 d3d12probe -device`；ARM64 另设 `RK_D3D12_VERBOSE=1` 再运行一次。下面的读数取每个进程第一台设备建成之前的驱动日志，两个架构相同。

## 建设备的结果

- 两个适配器的核心级与通用级设备都建成，`D12P-CREATE … hr=0x00000000`。
- 探针查询 `feature_levels`：`hr=0x00000000`、`max=0xb000`，即 `D3D_FEATURE_LEVEL_11_0` [SDK: um/d3dcommon.h:103]。

## 建设备期间查询的格式

- `pfnCheckFormatSupport`：91 种格式，每种查一次。格式号是 DXGI 1～99，缺 26、65～69、85、86 [SDK: shared/dxgiformat.h]。
- 缺的格式不是不支持：设备建成后探针 `tex_fmt` 查格式 26、65、67、85、86 时，运行时把查询转给驱动，驱动回答非 0（例如 `pfnCheckFormatSupport: format 26 -> 0x2471f`）。建设备期间不查这几个格式是运行时自己的选择 [推断]。

## 建设备期间查询的采样档

- `pfnCheckMultisampleQualityLevels`：对上面 91 种格式各查采样数 2～31，标志都是 0。采样数 1 不查。
- 非 0 回答只出现在 4、8、16 采样，每个采样数 65 种格式回答 1。其余采样数都回答 0。
- 2 采样回答 0，并写一次原因：`pfnCheckMultisampleQualityLevels: format 1 samples 2 flags 0x0 -> 0: v10 (Mali-G610) has no 2-sample counts (1, 4, 8 and 16 are answered)`。原因行每个进程只写第一次。

## 桩行

`11_0` 等级的两份驱动日志在记录到的部分里没有 `ddi stub` 行，两个格式入口都由实现回答。两份日志都写到 1 MiB 上限后停止记录，上限之后的部分有没有 `ddi stub` 行未知。

## 与其他等级的不同

- 通用级等级（`RK_D3D12_LEVEL=generic`）建设备时，运行时在能力 1005 之后只查格式 50 一次，回答 `0x2471a`；核对见 [testing.md](testing.md) 的"开发板实测"。
- 设 `RK_D3D12_LEVEL=core` 时建出核心级设备：建设备期间运行时不调两个格式入口，驱动日志里没有 `pfnCheckFormatSupport` 与 `pfnCheckMultisampleQualityLevels` 行；探针的纹理各组整组跳过，核心级设备上应用查询格式时运行时是否转给驱动，开发板上没有读数。
