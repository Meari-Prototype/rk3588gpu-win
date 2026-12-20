# 运行时交来的 DXBC 字节码形式

上级：[DXBC 容器与签名](README.md)。本文件记 Windows 的 D3D12 运行时（`D3D12Core.dll`）在开发板上交给本驱动着色器入口的实际字节码形式：直接传 SM 4/5 令牌流、交完整的 DXBC 容器（程序数据在 `SHEX`/`SHDR` 部分、签名在 `ISGN`/`OSGN` 部件），或把 SM 5.x 转成 DXIL 程序头再交（[加载](../../loading/README.md)）。识别与着色器对象对三种形式都收（[设计](design.md)的"识别的三种形式"）；本文件按实测记录运行时实际交哪一种、随哪个入口交，是容器合成与翻译路径的依据。

## 现状：运行时代转 DXIL，DXBC 路径在开发板上未走到

`11_0` 普通级设备上，运行时把 SM 5.x 的 DXBC 着色器转成 DXIL 再交给本驱动，与核心级相同；本驱动的 DXBC 识别与容器合成在开发板上没有被调到，相应的开发板上判据记"开发板上未走到"。已核对的相邻事实：

- 核心级设备上，运行时把 SM 5.x 的字节码转成 DXIL 再交（[加载](../../loading/README.md)）。
- 建设备时运行时加载 `dxilconv.dll`（探针的建设备行列出加载的模块）。
- 识别与容器合成对"运行时交令牌流"与"运行时交 DXBC 容器"两种形式都成立，留作运行时改变做法时的路径；主机单测仍然覆盖。

## 开发板实测

- ARM64，`RK_D3D12=1 RK_D3D12_LEVEL=11_0`，`d3d12probe -gsh` 详细开关（`RK_D3D12_VERBOSE=1`）下：一次运行里 `pfnCalcPrivateShaderSize` 调用 20 次，建着色器入口的参数行 32 行，代码一栏都是 DXIL 程序头（例：`code=DXIL program program=ps_6_0 (0x00000060) size=1024 (256 dwords) dxil_version=0x100 bitcode_offset=16 bitcode_size=1000 bitcode_magic=BC C0DE`，前 8 字节 `60 00 00 00 00 01 00 00` 之后是 `DXIL` 标记）；顶点、像素、计算三种程序类型都是 `6.0`（`0x00010060`、`0x00000060`、`0x00050060`）。`gsh_dxbc`、`cs_dxbc` 两项（输入是 fxc 编出的 `vs_5_0`、`ps_5_0`、`vs_5_1`、`ps_5_1`、`cs_5_0`、`cs_5_1` 容器）期间也一样，日志里没有 DXBC 令牌流或 DXBC 容器的识别行；两项都 `PASS`。
- 建着色器入口收到的签名条目：每个条目写出 `SystemValue`、`Register`、`Mask`、`RegisterComponentType`、`MinPrecision`；例：带两个插值量的像素着色器 `in=2 out=1`，`in[0]=SystemValue=1 Register=0 Mask=0xf RegisterComponentType=3`（位置），`in[1]=SystemValue=0 Register=1 Mask=0x3`，`out[0]=SystemValue=0 Register=0 Mask=0xf`。
- 运行时没有交 DXBC 容器，部分表与签名部件的形式没有开发板上数据。
