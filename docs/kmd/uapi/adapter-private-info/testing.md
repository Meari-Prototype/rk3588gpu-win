# 适配器私有信息的测试

- 文档号：`KMD-UAPI-APRIV`。

本文件写这条私有信息的测试手段、开发板判据与验证记录。接口与返回码见 [reference.md](reference.md)。

## 主机单元测试

- `test/hosttest_core.c` 的 `KMD-UAPI-APRIV version-bytes` 组：`VERSION` 载荷的三种长度（176、168、152）按载荷空间协商的边界与各短一字节、D3D12 用户态驱动的 172 字节缓冲与工具的 256 字节缓冲，结构大小与硬件事实、LUID 的偏移，`hw.flags` 的两位。命令 `pwsh -NoProfile -File test\run-core.ps1`。
- 用户态与驱动编译同一份 `driver/rk3588gpu_wddm.h`，版本不一致时编译期断言或运行期拒绝会先暴露。

## 开发板测试

1. 运行 `kmtprobe.exe open`。

   ```
   C:\rock5t\drivers\rk3588gpu\<包>\kmtprobe-arm64.exe open
   ```

   结果：出现下面四行，说明应答的形态、载荷位置、硬件事实与 LUID 都对。第三行的 `valid=1`、`gpu_id`、核掩码与核数取自硬件，本板期望 `gpu_id=0xA8670005`、核掩码 `0x50005`、4 个核（这两个寄存器值是开发板实测：`gpu_id` `0xa8670005`、`shader_present` `0x50005`）。第四行的 LUID 与同一次运行里 `D3DKMTEnumAdapters2` 列出的本适配器 LUID 相同（LUID 每次重启都会变，按当次的值比）。

   ```
   | PASS step=qai_umdriverprivate nt=0x00000000 magic=0x514B4752 version=1 type=1 payload=176
   | INFO step=qai_version payload_at=20 panthor=1.6.0 uapi_abi=1 ...
   | INFO step=qai_adapter_hw payload=176 flags=0x00000003 valid=1 gpu_id=0xA8670005 cores=0x0000000000050005 (4)
   | INFO step=qai_adapter_luid payload=176 luid_valid=1 luid=<高 32 位>:<低 32 位>
   ```

   驱动只回 152 字节时第三行是 `INFO step=qai_adapter_hw payload=152 note=the driver returned only struct rkgpu_version ...`。

2. 查内核日志里的相关行。

   ```
   select-string -path <日志> -pattern 'UMDRIVERPRIVATE'
   ```

   结果：每次查询出现三行，依次是 `qai:   UMDRIVERPRIVATE: no header from dxgkrnl ... answering VERSION ...`、`qai: type 0 (UMDRIVERPRIVATE) in 0 out 256 -> 0x00000000`、`qai:   UMDRIVERPRIVATE: no private header (input ... need 20)`。这是 WDDM 2.6 的常态。

- `kmtprobe.exe open` 另外会检查载荷偏移：驱动若把载荷写在 24 而不是 20，会输出 `payload_offset=24 want=20` 的 FAIL，不会静默读错。
- `gpudiag.ps1` 与 `install-gpu.ps1 -VerifyOnly` 用同一条查询认适配器；`install-gpu` 的口径是“每个回答 `QKGR` 的适配器的 UMD 都必须来自本包”。
- 间接显示适配器也会回答 `QKGR`（查询被转给渲染适配器）。识别成功只说明这条查询到达了本驱动，不说明目标适配器是渲染适配器。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1016 | `kmtprobe open` 的 `qai_umdriverprivate` 通过；载荷偏移 20；日志显示类型 0 经“无头转 `VERSION`”路径 |
| 2026-10-09 | — | 首次上板查明本类型是纯输出：输入不传进来，按 `VERSION` 应答 |
