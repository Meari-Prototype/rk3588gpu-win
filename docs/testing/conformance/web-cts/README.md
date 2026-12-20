---
id: TST-CONF-WEB
title: WebGL 与 WebGPU 一致性测试
paths:
  - tools/webcts/gen-webgl-list.ps1
  - tools/webcts/pack-web-cts.ps1
  - tools/webcts/run-web-cts.ps1
  - tools/webcts/webgl-runner.html
  - tools/webcts/webgl-groups.psd1
  - tools/webcts/webgpu-groups.psd1
  - tools/webcts/compare-web-cts.ps1
  - tools/webcts/web-expect.txt
  - tools/webcts/test/run-tests.ps1
---
# WebGL 与 WebGPU 一致性测试

在无窗口的 Edge 里运行 WebGL 与 WebGPU 一致性测试，再与上一次的结果、参照运行和浏览器的期望文件比对。本目录写两套测试的来源、套件打包、运行、选组与比对的要求与限制；单元测试、板上步骤与验证记录见 [testing.md](testing.md)。

## 测什么

- WebGL 一致性测试：两版页面清单，1.0.4 共 971 页，2.0.1 共 2,865 页。一个页面算一条用例。WebGL 经 ANGLE 走 D3D11 后端，被测的是 D3D 用户态驱动。
- WebGPU CTS：698 个用例文件，覆盖 `api`、`shader`、`web_platform` 等组。一个文件算一条用例，文件里的通过、失败与跳过数记在同一行。WebGPU 经 Dawn 走 D3D11 或 D3D12 后端。
- 两套测试都在 `--headless=new` 的 Edge 里运行。全程无窗口，屏幕上不画任何东西。

## 职责

- 负责：两套测试的打包、板上运行与继续运行、选组、参照运行、与浏览器期望文件的比对，以及四个脚本和两个驱动页的维护与电脑单测。
- 不负责：浏览器、ANGLE、Dawn 与 Tint 的实现。它们的缺陷记在浏览器期望文件里。
- 不负责：OpenGL 与 Vulkan 的一致性测试，见 [OpenGL 一致性测试](../gl-cts/README.md)（`TST-CONF-GLCTS`）与 [API 一致性测试](../cts/README.md)（`TST-CONF-CTS`）。
- 依赖：开发板上的 Edge，以及装有 D3D 用户态驱动的测试签名驱动包。

## 来源与版本

| 套件 | 来源 | 许可 | 放什么 |
|---|---|---|---|
| WebGL | `KhronosGroup/WebGL` 仓库的 `sdk\` 与 `conformance-suites\` | MIT | 测试页、页面的 js 与资源，以及旧版发行套件 |
| WebGPU | `gpuweb/cts` 仓库 gh-pages 分支的构建产物 `out\` | BSD-3-Clause | 测试页、`common` 框架与资源 |

- 两个来源提交记在套件根的 `KIT.txt`，正文不写提交号。
- 两版 WebGL 清单由 `sdk\tests\00_test_list.txt` 展开。规则照官方运行器 `webgl-test-harness.js` 的 `getFileList`：`--min-version`、`--max-version` 逐层继承，`--slow` 不带参数，`.txt` 行递归展开。路径以 `sdk/tests/` 开头，次序与官方相同。
- 展开脚本是 `tools\webcts\gen-webgl-list.ps1`，末行写 `GEN-WEBGL-LIST: version=<v> pages=<n>`。1.0.4 得到 971 页，2.0.1 得到 2,865 页。
- WebGPU 没有版本之分，结果里的版本记作 `webgpu`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools\webcts\gen-webgl-list.ps1` | 按版本展开页面清单 |
| `tools\webcts\pack-web-cts.ps1` | 把两套测试、运行器、驱动页、组表与两版清单收成一个套件目录 |
| `tools\webcts\run-web-cts.ps1` | 开发板上运行：选组、本地服务、看护 Edge、每轮真跑与 `-Resume` 续跑 |
| `tools\webcts\webgl-runner.html`、`webgpu-runner.html` | 两个驱动页，在 Edge 里逐页运行并回报结果 |
| `tools\webcts\webgl-groups.psd1`、`webgpu-groups.psd1` | 两张组表 |
| `tools\webcts\compare-web-cts.ps1` | 比对，电脑上运行 |
| `tools\webcts\web-expect.txt` | 本项目的已知失败清单 |
| `tools\webcts\test\run-tests.ps1` | 电脑单测的入口 |

## 套件打包

```
pwsh -NoProfile -File tools\webcts\pack-web-cts.ps1 `
  -WebGL <WebGL 源码根> -WebGPU <WebGPU 产物根> -Out <套件目录>
```

结果：末行 `PACK-WEB-CTS: OK kit=<目录> webgl_pages=971,2865 webgpu_files=698`；失败时 `PACK-WEB-CTS: FAIL (<原因>)`，退出码 1。

套件根同时是运行时的 HTTP 服务根，页面都按相对路径从根取。

| 路径 | 内容 |
|---|---|
| `sdk\` | 5,398 个文件，32.5 MB |
| `conformance-suites\` | 10,156 个文件，45.0 MB |
| `out\` | 2,987 个文件，74.2 MB |
| `__list-1.0.4.json`、`__list-2.0.1.json` | 两版页面清单 |
| `run-web-cts.ps1`、`webgl-runner.html`、`webgpu-runner.html` | 运行器与两个驱动页 |
| `webgl-groups.psd1`、`webgpu-groups.psd1` | 两张组表 |
| `lib\test-select.ps1` | 选组库的副本，运行器按套件内的这一份走 |
| `KIT.txt` | 来源提交、文件数、字节数、建套件时的仓库 HEAD，以及 `layout:` 与 `board:` 两行 |

- 运行器、两个驱动页、两张组表与选组库缺其中一项时，打包脚本写一行 `skip: …` 并继续，不判失败。原因：先打套件、后补运行器时不必重打。
- 拷贝用 `robocopy`，整棵目录照原样复制。套件目录不许在任一份源码树里，脚本核对后拒绝。
- `board:` 一行写板上的放置目录 `C:\rock5t\tests\web-cts\<套件名>\`。把套件目录整个拷到该处。
- `-Versions` 改要生成清单的版本，`-RunnerDir` 改运行器与组表的源目录。

## 运行

运行机是开发板，用 PowerShell 7 运行。一个进程做这几件事：

- 起本地 HTTP 服务，前缀是 `http://+:80/Temporary_Listen_Addresses/webcts-<套件>/`。这个前缀系统缺省对所有用户开放，不用管理员权限，不改系统设置。
- 以 `--headless=new` 起 Edge，看护它。
- 每轮真跑：上一轮留在 `-WorkDir` 的 `finished-<版本>[-ref].txt`、`results-<版本>[-ref].jsonl` 与 `info.jsonl` 先挪进 `<WorkDir>\stale-<时刻>\`，再启动服务与 Edge。要接着上一轮跑才写 `-Resume`，见"每一轮都是真跑、继续运行与看护"。

操作步骤：

1. 打开 PowerShell 7。
2. 先看选组与各版的页数，不启动服务与 Edge：

   ```
   pwsh -NoProfile -File C:\rock5t\tests\web-cts\<套件>\run-web-cts.ps1 -Suite webgl -Kit C:\rock5t\tests\web-cts\<套件> -Plan
   ```

   结果：每版一行 `PLAN <版本>: groups=<组数> pages=<选中页数> of <总页数>`，末行 `WEB-CTS: plan suite=webgl …`，退出码 0。
3. 运行一轮：

   ```
   pwsh -NoProfile -File C:\rock5t\tests\web-cts\<套件>\run-web-cts.ps1 -Suite webgl -Kit C:\rock5t\tests\web-cts\<套件> -WorkDir C:\cts\webgl-run
   ```

   结果：末行 `WEB-CTS: done suite=webgl versions=1.0.4,2.0.1 results=<每次运行写下的条数> relaunches=<次数> workdir=<目录> total=<结果文件总条数> reused=<复用的版本数> adapters=<核对到适配器的版本数>`。`results=` 是每次运行写下的条数，`total=` 是结果文件里的总条数。
4. 同一个 `-WorkDir` 再运行同一条命令就是新的一轮：`server up` 之后多出一行 `FRESH moved N file(s) of a previous round to <目录>\stale-<时刻>: <文件名…>`，每次运行都从第一条跑起。要把上一轮的结果接着用完，加 `-Resume`（见"每一轮都是真跑、继续运行与看护"）。

执行次序：

1. 读组表，从清单算每个版本的组与每组的条数。
2. 选组，把每个版本选中的组写进 `<WorkDir>\__plan-<版本>.json`；`-Pages` 时写进去的是页面路径。
3. 起服务与 Edge，把版本、参照、后端与兼容模式写进页面 URL。
4. 驱动页读 `__plan-<版本>.json`，按清单次序运行选中的条目（一项是组名就运行该组的全部页，一项是页面路径就只运行这一页）；每运行完一条 POST 一份结果。
5. 一个版本的条目全部运行完，驱动页 POST `__finish`，运行器写出 `finished-<版本>[-ref].txt`，同时写 `__plan-stamp-<版本>[-ref].txt` 记下这次运行的计划。
6. 下一轮不认上一轮的 `finished-…`：缺省把它挪进 `stale-<时刻>\` 再从第一条跑；只有 `-Resume` 且计划戳相同才把上一轮当真，见下一节。

### 参数

| 选项 | 作用 |
|---|---|
| `-Suite` | `webgl` 或 `webgpu`。缺省 `webgl` |
| `-Kit` | 套件根，同时是服务根。缺省是脚本所在目录 |
| `-Versions` | 版本列表。WebGL 缺省 `1.0.4,2.0.1`，WebGPU 缺省 `webgpu` |
| `-WorkDir` | 工作目录，放计划、结果、日志与 Edge 配置目录。缺省 `<Kit>\run` |
| `-Modules`、`-Changed`、`-ChangedFile`、`-Groups`、`-All` | 选组，见"选组与两张组表" |
| `-Pages` | 选页（仅 WebGL）：只运行列出的页面，按 `__list-<版本>.json` 里的路径逐字比较（区分大小写，按逗号可拆成多项）。不与上面那一行的选组参数同写；写错一项时以 1 退出并写出那一项 |
| `-GroupTable` | 组表。缺省套件里的 `<套件>-groups.psd1`，找不到时取脚本同目录的同名文件 |
| `-Reference` | 参照运行，见"参照运行" |
| `-Backend` | WebGPU 的后端，`d3d11` 或 `d3d12`。缺省 `d3d11` |
| `-Compat` | WebGPU 的兼容模式 |
| `-AdapterLuid` | 按 LUID 选适配器，写法为十六进制的 `<高>:<低>` |
| `-ExpectRenderer` | 适配器核对的正则。缺省 `RK3588\|Mali-G610`；参照运行时为 `Microsoft Basic Render Driver\|WARP\|SwiftShader` |
| `-Limit` | 每版仅运行前 N 条，冒烟用。缺省 0，即全部 |
| `-StallSec` | 多少秒内驱动页没有任何请求就视为停止响应。缺省 420 |
| `-AdapterWaitSec` | 起 Edge 后等 `__info` 行（渲染器串或适配器信息）的秒数。缺省 60 |
| `-Fresh` | 每轮真跑：把上一轮的 `finished`、`results` 与 `info` 挪进 `<WorkDir>\stale-<时刻>\` 再跑。这是缺省行为，写明只是把"本次运行真跑"写在调用处；与 `-Resume` 同写时以 1 退出 |
| `-Resume` | 接着上一轮跑：上一轮没跑完就按 `results` 里已有的 url 接着跑；上一轮跑完了且计划相同就一页不跑，写 `REUSED results of <时刻> …` 与 `WEB-CTS: skip reason=reused …`，以 3 退出（SKIP，不是 PASS） |
| `-Edge` | Edge 的可执行文件 |
| `-Plan` | 打印选组结果与各版的条数，不启动服务与 Edge |

- 退出码：0 = 运行完（页面失败不算脚本失败）；1 = 输入有错、服务无法启动、适配器不符、在会话 0 运行；2 = 某一版重起 Edge 达到 400 次；3 = 复用了上一轮的结果、本次运行一页都没跑（SKIP）；4 = 本次运行真跑了但整轮没拿到 `__info` 行，渲染器未核对（同时写出 `adapter: not seen …`）。
- 会话：Edge 要交互桌面，运行器只在会话 1 启动 Edge；在会话 0 时写一行 `WEB-CTS: stop reason=session0 (...)` 并以 1 退出。从 ssh 经 `tools\x8-run1.ps1` 在会话 1 运行，写法与依据见 [testing.md 的运行条件](testing.md#运行条件会话-1)。
- `-Backend` 与 `-Compat` 仅用于 WebGPU，用在 WebGL 上时报错退出。

### 本地服务与 Edge 的参数

- 服务只处理 `Temporary_Listen_Addresses` 前缀下的请求，前缀以外的请求不处理。这个前缀系统缺省对所有用户开放，不用管理员权限，不改系统设置。静态文件取自套件根；以 `__` 开头的请求先找工作目录，再找套件根。
- Edge 的参数由运行器给出：`--headless=new`、独立的 `--user-data-dir`（在 `-WorkDir` 下）、`--window-size=1280,1024`、`--no-first-run`、`--no-default-browser-check`，以及关掉后台节流的三个开关。标签页不被当作后台页降频。
- Edge 的日志按启动次数写在 `<WorkDir>\edge-<版本>[-ref]-<序号>.log`。
- `-AdapterWaitSec`（缺省 60）秒内没有取得 `__info` 行时，本次启动继续运行，下一次启动再核对；整轮一次都没拿到时写 `adapter: not seen in <n> launch(es) for version <版本> …` 并以 4 退出。放弃等待的条件是"本次运行起的那个配置目录下一个 `msedge.exe` 都不剩"；起的那个进程自己先退出不算浏览器没了——Edge 会把页交给同一配置目录下的另一个进程，页却照常跑完。

### 每一轮都是真跑、继续运行与看护

- 缺省每轮真跑：上一轮留在 `-WorkDir` 的 `finished-<版本>[-ref].txt`、`results-<版本>[-ref].jsonl` 与 `info.jsonl` 先挪进 `<WorkDir>\stale-<yyyyMMdd-HHmmss>\`，写一行 `FRESH moved N file(s) of a previous round to <目录>: <文件名…>`，再从第一条跑。挪走的文件不删，是上一轮的证据。
  理由：板上同一个 `-WorkDir`（例如 `C:\cts\webgl-104-five`）被反复使用，旧的 `finished` 标记会让新一轮一页不跑、连 `adapter:` 行都不出现，判据却按上一轮的结果判。判失败前先看本次运行有没有 `adapter:` 行：没有就是运行器没核对适配器，不能记成驱动的问题。
- 接着上一轮跑要写 `-Resume`，分三种情形：
  - 上一轮没跑完（没有 `finished-…`）：写一行 `RESUME version=<版本> results=<已有条数> …`，按 `results-<版本>[-ref].jsonl` 里已有的 url 跳过，运行器把这份名单经 `__done` 交给驱动页。
  - 上一轮跑完了（有 `finished-…`）、计划也相同：一页都不跑，写一行 `REUSED results of <上一轮时刻> version=<版本> results=<条数> workdir=<目录> (-Resume: this round ran nothing; …)`，再写末行前的 `WEB-CTS: skip reason=reused versions=<版本> workdir=<目录> …`，以 3 退出。**这不是 PASS，是 SKIP**：本次运行没有任何读数，适配器也没核对，判据不能按它判过。
  - 计划变了（换了 `-Pages`、`-Limit`、选组、参照或后端）：写一行 `finished marker ignored (plan changed: stored '<旧戳>', this round '<新戳>'); running version <版本> again`，照缺省真跑；上一轮没留下计划戳时写 `no plan stamp in <文件>, so the finished marker proves nothing about this plan`，同样真跑。
- 计划戳是 `<WorkDir>\__plan-stamp-<版本>[-ref].txt`，内容是该次运行计划的 SHA256 前 12 位加时刻；参与计算的字段是套件、版本、参照、后端、兼容、`-Limit`、`-StallSec`、选法（按页或按组）与逐条计划。用途：`-Limit 5` 跑出来的 `finished` 标记不会让全量跑按"已完成"跳过。
- `-Plan` 不启动服务与 Edge，也不改结果文件。
- Edge 退出，或 `-StallSec` 秒内驱动页没有任何请求时，运行器杀掉这份配置目录下的 Edge，把当时正在运行的那一条记一行，再起 Edge 从下一条接着运行。
- 这一行的 `status` 与 `how` 是 `stall` 或 `browser-exit`。当前条目的字段不全时缺的写空值，原因写进 `msgs`，仍然写一行。原因：不写这一行，同一条用例会被反复重新运行。
- 结果行的字段是 `version`、`index`、`url`、`status`、`how`、`pass`、`fail`、`skip`、`ms`、`msgs`。
- 同一页在结果文件里有多行时（运行器在看护时写出的行与随后的正常结果行共用一个 url），比对取最后一行。
- 某一版重起 Edge 达到 400 次时放弃这一版，退出码 2，日志写 `too many relaunches for <版本>, giving up this version`。
- 限制：结果按条追加。运行中途被强制结束时最后一行可能不完整，比对读到这样的行时按 `<路径>:<行号>` 报错。

### 每一轮的代价与清理

- 真跑多出的代价只有一次 Edge 启动（`--headless=new`，不画东西，通常几秒；板上冷启动慢一些）。配置目录 `--user-data-dir` 在 `<WorkDir>\edge-profile`，各轮共用、不重建，没有首次建配置目录的开销。计划与结果每轮重来：一轮的条数是该次运行实际跑的条数，不累加上一轮。
- `-WorkDir` 里的文件只在两处增长：
  - `stale-<时刻>\`：每轮一个目录，只留最近 5 个，更早的运行器自己删掉。
  - `edge-<版本>[-ref]-<序号>.log`：每启动一次一份，不自动删。
- 要腾地方删这两处即可：

  ```
  Remove-Item C:\cts\webgl-104-five\stale-* -Recurse -Force
  Remove-Item C:\cts\webgl-104-five\edge-*.log -Force
  ```

  别删 `results-<版本>[-ref].jsonl`、`finished-<版本>[-ref].txt`、`info.jsonl` 与 `__plan-stamp-…`：它们是本次运行的读数，删了只能从 `stale-` 里翻。
- 整轮 WebGL（971 页，数小时）跑完后再用同一个 `-WorkDir` 运行，缺省是从第一条重跑；只想确认"这一版已跑完"就加 `-Resume`，它写 `REUSED …` 并以 3 退出。

### 驱动页

- `webgl-runner.html`：读 `__plan-<版本>.json`，逐页加载并等页面回报。空闲超时 60 秒，每页上限 1,800 秒。官方运行器的空闲超时是 20 秒，板上单页常常更久，因此放宽。
- `webgpu-runner.html`：读同一份计划，按用例文件运行。`ref=1` 时设 `forceFallbackAdapter`，`compat=1` 时设 `compatibility`。
- 两个页面的开头都 POST 一条 `__info`，带 `reference`、`backend`、`compat` 三个字段，另带渲染器串（WebGL）或适配器信息（WebGPU）与 UA。

## 选组与两张组表

- 组由清单计算：
  - WebGL 取页面路径 `sdk/tests/` 之后的前两段，例如 `conformance/textures`、`conformance2/textures`、`deqp/functional`。
  - WebGPU 取查询串的前三段（`api`、`shader` 开头的组），其余取第一段，例如 `web_platform`。
- `webgl-groups.psd1` 的每条规则给出 D3D11 后端的模块号，WebGL 经 ANGLE 走 D3D11，没有 D3D12 一列。
- `webgpu-groups.psd1` 的每条规则给 `ModulesD3D11` 与 `ModulesD3D12` 两列，运行器按 `-Backend` 取一列。
- 两张表都有 `ModulesAll`、`PathRules` 与 `PathDefault`，规则第一条命中即定。
- `-Groups` 的组名可以含逗号（WebGPU 的 `api,operation,adapter`）。带引号的一项，与经 ssh 或 `pwsh -File` 传参时引号丢失、拆成的多项，选中同一组：选组库把各项按逗号拆开，各段都是已知组名时照原样，否则把相邻各段拼回成已知组名（取最长的一段）；拼不成的项照原文报 `unknown group: ...`。
- 验证类的组（`api,validation,*`、`shader,validation,*`、`idl` 等）不给模块号：它们在浏览器里由 Dawn 与 Tint 判定，基本不到驱动，仅在 `-All` 与 `-Groups` 时运行。
- 选组库 `tools\lib\test-select.ps1` 的 `PathRules` 不看 `-Backend`。因此 `^src/panfrost/d3d12/` 一条写成两个后端都全选：D3D11 后端多运行全部组，仅费时间，不会漏测。
- `tools\webcts\` 的改动仅选一组：WebGL 选 `conformance/context`，WebGPU 选 `api,operation,adapter`。用途是确认页面还能建出上下文、还能取得适配器。

## 参照运行

- `-Reference` 用软件渲染运行一遍，用来区分驱动的问题与浏览器的问题。
- WebGL 参照：Edge 加 `--use-angle=d3d11-warp`，结果文件名加 `-ref`。
- WebGPU 参照：驱动页设 `forceFallbackAdapter`。
- 参照运行的适配器核对缺省正则按设计写 `Microsoft Basic Render Driver|WARP|SwiftShader`。
- 参照不可用时运行器仍然运行，`info.jsonl` 记下实际取得的串。判读时按记下的串决定这一次运行能不能当参照。

## 后端与兼容模式

- `-Backend d3d11`：Dawn 用 D3D11 后端，与 WebGL 采用同一条用户态驱动路径。
- `-Backend d3d12`：给 Edge 进程设 `RK_D3D12=1`，让 D3D12 用户态驱动上线；Dawn 用 D3D12 后端，组表取 `ModulesD3D12` 一列。
- `-Compat`：驱动页设 `globalTestConfig.compatibility`，浏览器期望文件改用 Dawn 的 `compat-expectations.txt`。
- `-AdapterLuid <十六进制高>:<低>`：脚本换算成十进制，用逗号连接，传给 `--use-adapter-luid`。适用于一台机器上有多块 GPU 的情形。
- 适配器核对读 `info.jsonl` 里第一条新记录。与正则不符时停下、退出码 1，停止行写 `WEB-CTS: stop reason=adapter-mismatch … got="<串>" expect="<正则>"`。
- 原因：渲染器串与适配器信息仅带名称与 ID，核对名称用来排除软件渲染。

## 比对

比对在电脑上运行，读运行器写出的一份结果文件。

```
pwsh -NoProfile -File tools\webcts\compare-web-cts.ps1 `
  -Suite webgl -Results D:\webgl-run\results-1.0.4.jsonl -OutFile D:\webgl-run\compare.txt
```

结果：六个分类段与一行汇总，末行是 `COMPARE-WEB-CTS: <套件> regress=<n> driver=<n> both=<n> browser_known=<n> known=<n> stale=<n> pass=<n> skip=<n>`。失败状态是 `fail`、`timeout`、`hardtimeout`、`browser-exit`、`stall`、`noresult`、`exception`、`loaderror`；`skip` 单独计数；WebGPU 的 `warn` 也单独计数，不算失败。

参数：

| 选项 | 作用 |
|---|---|
| `-Results` | 本次运行的结果文件 |
| `-Suite` | `webgl` 或 `webgpu`。缺省 `webgl` |
| `-Previous` | 上一次的结果文件。上一次 `pass`、本次失败记 `regress` |
| `-Reference` | 参照运行的结果文件。参照里也失败记 `both` |
| `-Compat` | WebGPU 兼容模式，期望文件改用 `compat-expectations.txt` |
| `-Tags` | 浏览器期望文件的一行标签全部落在这组里时，才认作浏览器已知失败 |
| `-ExpectDir` | 浏览器期望文件所在目录，其下有 `chromium\` 与 `dawn\` |
| `-ExpectFile` | 本项目的已知失败清单，缺省脚本同目录的 `web-expect.txt` |
| `-OutFile` | 把同样的报告另写一份到这个文件 |

### 七段

下表六段是分类，第七段是末行的汇总。

| 段 | 含义 |
|---|---|
| `regress` | 上一次 `pass`、本次失败 |
| `driver` | 参照里通过，或没有参照；不在任何清单里。按驱动的问题处理 |
| `both` | 参照里也失败。可能是浏览器一侧的问题 |
| `browser-known` | 浏览器期望文件里有这一条，且那一行的标签全部在 `-Tags` 里。原因写 crbug 号与结果 |
| `known` | `web-expect.txt` 里登记的本项目已知失败 |
| `stale` | 本次通过，而清单里写了 `fail` 或 `skip`。这一条可以从清单里删掉 |

- 每段先写一行 `regress: <n>` 形式的条数，其后每条一行。每行的第一列是用例名，用空白与后面的列隔开：WebGPU 的查询串本身带逗号，逗号不能当分隔符。
- 归类次序是 `known` → `regress` → `browser-known` → `both` → `driver`，第一条命中即定。
- `-Suite webgpu` 时校验结果文件：`version` 必须是 `webgpu`，`url` 必须以 `webgpu:` 开头。不符时退出码 1。
- 退出码：0 = 没有 `regress` 与 `driver`；2 = 有；1 = 输入有错。报错写出 `<路径>:<行号>`。

### 浏览器期望文件的标签

- 期望文件的行格式是 `crbug.com/<号> [ <标签…> ] <用例> [ <结果…> ]`。
- crbug 段与标签段都可能没有。没有标签段时这一行对全部平台适用。
- 结果括号里可以有多个词，例如 `[ Failure Slow ]`。能认的结果词是 `Failure`、`Skip`、`Slow`、`RetryOnFailure`；没有结果词的行不表示已知失败。
- 用例名可以带 `*`。以 `*` 结尾的按前缀匹配，其余按通配匹配。
- 一条记录仅在它的标签全部落在 `-Tags` 里时才算浏览器已知失败。缺省标签是 `win win11 arch-arm64 angle-d3d11 d3d11 release target-cpu-64 passthrough`。
- 期望文件的来源与条数：`chromium\webgl_conformance_expectations.txt` 279 条（1.0.4）、`chromium\webgl2_conformance_expectations.txt` 543 条（2.0.1）、`dawn\expectations.txt` 1,274 条、`dawn\compat-expectations.txt` 3,041 条。文件名先找 `<ExpectDir>\chromium\`（WebGPU 为 `dawn\`），再找 `<ExpectDir>\`。
- 文件名对齐：WebGL 的结果 url 去掉 `sdk/tests/` 之后与期望文件的用例名比；WebGPU 直接比查询串。两个 WebGL 版本的同名页面是不同的用例，按版本与 url 一起区分。

### 本项目清单

- `tools\webcts\web-expect.txt` 每行四个字段：`<页面或查询串，可带 *> <fail|skip> <模块号> <原因>`。
- 页面写法：WebGL 写去掉 `sdk/tests/` 的路径，WebGPU 写查询串。
- 原因用英文短语，写清对象与取值；`#` 及其后被当作注释。
- 仅登记经人工确认的条目：属于浏览器一侧、或本项目有意跳过的页面。初始为空。

## 限制

| 限制 | 说明 |
|---|---|
| WebGL 参照未实测 | `--use-angle=d3d11-warp` 在本机的渲染器串未实测 |
| WebGPU 参照未实测 | `forceFallbackAdapter` 取到的适配器信息未实测 |
| D3D12 后端未实测 | `-Backend d3d12` 能否取得本 GPU 的适配器未实测 |
| 单页上限 | WebGL 每页上限 1,800 秒，比官方运行器宽。极慢的页面仍会记 `hardtimeout` |
| 按条追加结果 | 运行中途被强制结束时最后一行可能不完整，比对报出行号 |
| 结果粒度是文件 | WebGPU 一个用例文件一行，文件内的通过、失败与跳过数记在同一行，不能按子用例重新运行 |
| 需要两套源码 | 打套件要 WebGL 与 WebGPU 两份已下载的源码；运行与比对不联网 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[开发板测试](../../board/README.md)（`TST-BRD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：电脑单测覆盖什么、开发板上的步骤与判据、验证记录。
