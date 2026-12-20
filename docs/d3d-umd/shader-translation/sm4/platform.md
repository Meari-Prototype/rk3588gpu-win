# 着色器模型 4.0 与 4.1 依赖的外部事实

本文件记 D3D 运行时、dwm 与 Mali-G610 对本模块的要求。几个模块共用的外部事实收在 `docs/external/`，本文件写出一句结论并提供出处。

## D3D 运行时

| 规则 | 系统的行为 | 对本模块的要求 | 依据 |
|---|---|---|---|
| 建着色器的入口不返回状态码 | `pfnCreateVertexShader`、`pfnCreatePixelShader` 和 `pfnCreateGeometryShader` 返回 `VOID` | 失败经 `pfnSetErrorCb` 上报 | `[SDK: um/d3d10umddi.h:1545-1551]` |
| 建对象入口只接受两种错误码 | 报告别的错误码时，运行时会主动移除设备 | 无法翻译、无法创建一律上报 `E_OUTOFMEMORY`，真实原因写进日志。共用结论见 [D3D 运行时 › 建对象入口的错误码](../../../external/d3d-runtime/README.md#建对象入口的错误码) | `[网页: learn PFND3D10DDI_CREATEVERTEXSHADER]` |
| 字节码是 DWORD 数组，长度在第二个元素 | 参数声明为 `_In_reads_(pShaderCode[1])`，`pCode[1]` 是 DWORD 个数 | 按 `pCode[1]` 定边界，不越界读 | `[SDK: um/d3d10umddi.h:1545-1551]` |
| 输入输出签名可能比着色器实际用到的多 | 签名是共用这份签名的各阶段寄存器的并集 | 寄存器按字节码里的 `dcl_*` 建，签名可以不看 | `[SDK: um/d3d10umddi.h:754-762]` |
| 流控嵌套上限 64 层 | 合法的着色器不超过这个数 | 翻译器的嵌套表按 64 项留够 | `[SDK: um/d3d10umddi.h:8113]` |
| 子程序嵌套上限 32 层 | 合法的着色器不超过这个数 | 前端能翻译，`tgsi_to_nir` 支持子程序（`label`、`call`、`callc`），这类着色器可以创建 | `[SDK: um/d3d10umddi.h:8129]` |
| 浮点转整数要夹边界 | `ftoi` 的上界是 2147483647.999，`ftou` 的上界是 4294967295.999 | 翻译时显式夹，NaN 落 0 | `[SDK: um/d3d10umddi.h:8174-8176]` |
| 常量缓冲的应用槽只有 14 个 | 槽号 0 到 13，硬件槽 15 个 | 驱动自用的常量槽取 15，运行时不会占用 | `[SDK: um/d3d10umddi.h:8105-8108]` |

## dwm 与应用

| 事实 | 依据 |
|---|---|
| dwm 用本驱动画桌面，日志头写明进程是 `C:\Windows\system32\dwm.exe` | 开发板实测 |
| dwm 的着色器在开发板上可以整批落盘，一次收集到 59 个 | 开发板实测 |
| 空着色器不写任何输出，创建失败的着色器因此不产出内容，画面上缺那一块 | `[推断]` |
| 两个进程调用的是同一个 DDI，因此应用与 dwm 经过同一条翻译链，失败后的行为相同 | `[推断]` |

## Mali-G610

| 事实 | 依据 |
|---|---|
| 采样位置与 D3D 标准样式逐点相同：1、2、4、8、16 个采样都能对上 | `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:47]` |
| 纹理的采样数由系统值提供，不靠着色器自己计算 | panfrost 的 `PAN_SYSVAL_TEXTURE_SAMPLES`（`pan_context.h`），绑定的视图变化时由 `pan_helpers.c` 把纹理阶段标成待更新 |
| 逐采样着色按"着色器用了采样号"打开 | `tgsi_to_nir.c` 的 `ttn_src_for_file_and_index` 读到采样号时置 `uses_sample_shading` |
| 硬件没有几何着色器阶段，几何着色器由计算着色器模拟 | panfrost 的 `pan_gs.c`。模拟执行见[几何着色器编译与直接绘制](../../gs-so/gs-compile/README.md)（`D3D-GSSO-GS`） |
