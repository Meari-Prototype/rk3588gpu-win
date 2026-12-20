# INF 与驱动库的测试

本文件写本模块的主机自测、上板步骤、判据与验证记录。文件装到哪里、为什么不加 `CopyToVm*` 见 [README.md](README.md)。

## 主机自测

在电脑上看建盘计划：

```
pwsh -NoProfile -File tools\virt\new-guest-vm.ps1 -Stage Disk -DryRun
```

结果：计划里有建 `C:\rock5t\tmp` 的一步，也有整目录拷贝的一条。没有往 `System32`、`SysWOW64` 拷文件的步骤。

> 注意：`-DryRun` 在电脑上就能运行，不需要驱动与 ISO。它只打计划，不写盘。

## 上板步骤

生成驱动包、装包、开来宾与收尾的共用步骤见[中模块的汇总页](../testing.md)。

1. 把 `new-guest-vm.ps1` 与 `run-in-guest.ps1` 复制到板上 `C:\rock5t\tmp\`。
2. 重建来宾硬盘，先看计划。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Disk -Recreate -DryRun
   ```

   结果：计划里有建 `C:\rock5t\tmp` 的一步，也有整目录拷贝 `HostDriverStore` 的一条。没有往 `System32`、`SysWOW64` 拷文件的步骤。
3. 去掉 `-DryRun`，运行一次。

   结果：输出与第 2 步的计划一致，末行 `DONE Disk vhdx=C:\rock5t\virt\rk-guest.vhdx`，退出码 0。
4. 清点来宾的驱动库目录。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Inventory
   ```

   结果：`DRIVERSTORE dir=` 一行与宿主 `FileRepository` 下的目录同名，形如 `rk3588gpu.inf_arm64_<16 位十六进制>`。

## 判据

| 项 | 通过 | 不通过 |
|---|---|---|
| 来宾目录 | 计划与实际输出里都有建 `C:\rock5t\tmp` 的一步 | 少了这一步：来宾里的日志与开关文件没有位置 |
| 驱动库 | 来宾的 `HostDriverStore\FileRepository` 下有本包的目录，名字与宿主相同 | 目录不在或名字不同：注册值翻译出的路径指不到文件 |
| 拷进系统目录 | 没有这一步 | 出现往 `System32`、`SysWOW64` 拷文件的步骤：INF 与脚本不一致 |

## 驱动库测试

`Verify run from driver store support and file versioning (Graphics Drivers)` 是 HLK 的驱动库测试项。它要求搭好的 HLK 环境，下面的验证记录中没有这一项。搭好 HLK 环境后运行，结果写进下面的验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 | 证据目录 |
|---|---|---|---|
| — | — | 尚无开发板验证记录。 | — |
