# 扫描变换与前缓冲渲染的日志

本文件只列本模块的日志行与计数器。日志文件的位置、大小上限与详细开关见[加载与日志](../../loading/README.md)。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `QueryScanoutCaps #1: …` | `device`、`resource`、`subresource`、`VidPnSourceId`、`plane`、`format`（DXGI 格式数值）、`modifier`（DRM 修饰符）、`flags`、`reason` | 每种回答在本进程第一次出现时 |
| `QueryScanoutCaps #n: same answer as the first line for reason "…"` | 次数、原因串、`flags`、`device`、`resource`、`subresource`、`VidPnSourceId`、`plane` | 同一回答第 1024、2048……次 |
| `PrepareScanoutTransformation: no transformation is reported for this resource; submitted pending rendering only (…)` | `device`、`resource`、`subresource`、`VidPnSourceId`、`plane`、`subRect`（为空时写 `whole`）、`classification`（这份资源的分类，串同上表的 `reason`） | 每种分类在本进程第一次被调到准备入口时 |
| `PrepareScanoutTransformation #n: same classification as the first line "…"` | 次数、分类串、`device`、`resource`、`subresource`、`VidPnSourceId`、`plane` | 同一分类第 1024、2048……次 |

- `reason` 与 `classification` 是判定给的原因串，取值见 [README.md](README.md)的"回答什么"表。
- `flags` 为 0 或 4：0 表示不要求变换、不希望变换且时序可预测，4 是 `UNPREDICTABLE_TIMING`。1 与 2 不会出现。
- 行首的入口名由 `QueryScanoutCapsWddm2_6` 与 `PrepareScanoutTransformationWddm2_6` 写；两个入口各有入口日志，查询入口用限频的 `LOG_ENTRYPOINT_RATELIMITED`（前 8 次全打、之后每 256 次一行），准备入口用 `LOG_ENTRYPOINT`，都是详细行。

## 计数器与限频

| 计数器 | 口径 |
|---|---|
| 查询，按回答分类 | 每类第一次写全行；之后只计数，第 1024、2048……次写一行汇总 |
| 准备，按分类 | 同上 |

- 两种计数都按分类各一个 `static` 计数器，不加锁：计数只用于限频，竞争最多多写或少写一行。
- 这两个入口不走 `d3d10umd_log_slot` 的"前 3 次全打、之后每 60 或 1024 次一行"口径：回答的种类少而每种的出现频率差别大，按分类计数才能让第一次出现的每种回答都留在日志里。
- 开发板实测 dwm 的查询频率随场景变：桌面空闲时约 50 分钟 60～120 次，`-dflip` 与 `-mpo` 探针运行期间约每秒 16～19 次（见 [platform.md](platform.md)）。按上述口径，桌面空闲时 7～14 小时才写一行汇总，探针运行期间约每分钟一行。

## 开关

没有开关。回答只依赖资源布局，不需要按进程或按资源关闭。
