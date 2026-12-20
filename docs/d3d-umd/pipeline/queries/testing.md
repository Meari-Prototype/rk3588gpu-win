# 查询的测试

## 单元测试

计数与取结果要真的建设备、执行一遍 GPU 才取得到结果，没有主机单测。查询类型的翻译与各类型结果结构的字节数是纯函数（`QueryPolicy.h`），由主机单测 `d3d10umd_query` 逐值核对，输入与判据见[几何着色器实例化与多流 › 测试](../../../d3d11/pipeline/gs-instancing-streams/testing.md)。`QueryGetData` 用这张字节数表核 `DataSize`：缓冲不为空、`DataSize` 小于结果结构时不写缓冲。

时间戳的单位与频率是另一条独立的主机单测：换算本体在 `pan_timebase.h`（`pan_gpu_time_to_ns` 转发给它），由 `pan_timebase` 逐值核对——24 MHz 与 1 GHz 两个时基下的比例、先乘后除会回绕的那一档（开发板上单次运行就能越过 2^64 / 1e9 个计数），以及频率为 0 时不除零。`TIMESTAMP` 的结果是纳秒、`DISJOINT` 报每秒 1e9 个计数，判据就锁在这一对上。

## 开发板测试

工具是包内的 `d3d11probe`（`mesa/tests/d3d11probe/d3d11probe.c`），用 `-query` 套。八项都在同一个进程里运行，末尾清掉谓词与状态。

| 探针项 | 覆盖什么 |
|---|---|
| `query_occl` | 画 1024 个像素，遮挡计数必须精确等于 1024，并读回像素，把"计数为 0"和"什么都没画上"分开 |
| `query_occl_pred` | 遮挡谓词：画过之后为真，没画为假 |
| `query_pred_true`、`query_pred_false` | `SetPredication` 比较值为真时照画、为假时跳过，用读回的像素数判 |
| `query_timestamp` | 时间戳的频率、不连续位、两次时间戳递增、与墙上时间同数量级（负载与判据见下） |
| `query_pipeline` | 管线统计：IA 与 VS 精确等于 6 与 6、IA 图元 2，PS 与 C 只判下界 |
| `query_occl_stats` | 遮挡与管线统计同时进行、按段计数：遮挡覆盖它自己的两段（≥ 2048），统计的 PS 覆盖中间那一段（≥ 1024）；后开始的接管、结束时把通道还给先开始的。改前遮挡只剩第一段（1024），这一项判失败 |
| `query_donotflush` | 带 `DONOTFLUSH` 时提交前返回 `S_FALSE`，Flush 之后返回 `S_OK` |

1. 运行查询套。

   ```
   d3d11probe -query -t 60000
   ```

   结果（本机 WARP 实测，含新增的 `query_occl_stats`）：`TEST query_occl PASS  count=1024 want 1024, pixels match`、`TEST query_pipeline PASS  IAVertices=6 want 6, IAPrimitives=2 want 2, VSInvocations=6 want 6, PSInvocations=1088 want>=1024`、`TEST query_occl_stats PASS  occlusion=3072 want>=2048 (its own two segments), PSInvocations=1088 want>=1024 (the statistics segment)`、`TEST query_donotflush PASS  ended not flushed=0x00000001 (want S_FALSE)`、`RESULT pass=10 fail=0 exit=0 fl=11_1`。开发板上遮挡按它自己的两段记（2048）同样判过；旧实现的遮挡只有 1024，这一项判失败。

- 失败时的样子：遮挡计数返回 0 而像素读回正常，说明计数通道没接上；`query_pred_false` 的渲染目标读回 1024 个像素，说明跳过没生效；时间戳的频率不是 1000000000，说明上报了硬件频率。
- 软件档（`-swdll`）也能运行这一套，遮挡计数由软件屏给出。
- 上板切片 `D3D-PIPE-QRY:query`（同目录 `board-checks.psd1`）运行第 1 步，八项全部 PASS 才通过，`query_occl_stats` 单独判一次。

### `query_timestamp` 的负载与判据

比值（GPU 那一段 ÷ 同一段墙钟）要落在 0.1x～10x，这是判"时间戳的单位与频率是否自洽"的唯一判据，所以探针自己不能成为慢的一侧，也不能让等待精度进到读数里：

- **负载**：两次时间戳之间画全屏重片元（`ps_ts`，每像素 1024 次依赖 FMA）。起量 8 笔，按量到的每笔 GPU 时间把绘制次数放大到 `QRY_TS_TARGET_MS`（8 ms）上下，最多 256 笔——GPU 是慢的一侧，比值才不取决于 CPU 录制那几笔的时间。轻片元（4096 像素、画笔本身 2.4 us）时 GPU 只忙 1.2 ms，同一段墙钟 12.953 ms 全在提交与等待上。
- **墙钟**：等完成用 `q_wait_spin`（前 2 ms 自旋、之后 `Sleep(1)`）且计时段内 `timeBeginPeriod(1)`。只按 `Sleep(1)` 等，一次等待至少被记成一个系统节拍（12～16 ms），比值下界永远过不去——板上那次 12.953 ms 就是节拍。
- **三次取最好**：`QRY_TS_PASSES`（3）轮里取比值最好的一轮判，单轮撞上别的作业或一次调度抖动不算错；三次的比值都打在结果行的 `ratios` 后面。GPU 那一段都短于 `QRY_TS_MIN_MS`（0.05 ms，快卡）时不判比值，结果行注明 `ratio not judged`。
- 结果行还带 `submit=`（同一轮的 CPU 录制时间）：`gpu_ms` 远大于 `submit` 才说明量到的是 GPU 时间。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.1327 | 查询套 9/9，七项查询全过 |
| 2026-10-22 | 0.0.1022.1122 | 查询套 9/9，遮挡计数 1024 精确相等，管线统计 IA 与 VS 精确 |
