// 视频应用测试页（vid-play、vid-mse、vid-rtc、vid-rec）共用的脚本：画布图样、结果行与几项纯逻辑。
// 浏览器里由 <script src="vid-common.js"> 载入；Node 里由 vid-selftest.js 经 require 载入，只测纯逻辑。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 画面（防闪烁，P0 规则，见 docs/testing/display-safety.md）：
//   - 背景是静止的灰阶渐变 v = 32 + x·160/(W-1) + y·48/(H-1)（整数除法，32～240），每帧相同；
//   - 唯一变化的是一个 32×32、亮度 235 的方块，每帧右移 cfg.step 像素，走完行程回到左边缘；
//   - 没有颜色，画布用 rgb(v,v,v)。
//   公式与 mesa/tests/vdecprobe/vdecprobe_gen.h 的 VpgClipBackground、VpgClipBlockX、VpgClipLuma 相同，三份短片与
//   本页画布是同一图样。相邻两帧只有方块的新旧位置不同（至多两个 32×32 区域），任何 1 秒内大面积变化 0 次。
//   不得改成频闪、整屏换色、红色交替、条纹或棋盘格：这类画面可能诱发光敏性癫痫，其他开发者也会运行这些页面。
//   也不得加参数改出别的图样。
'use strict';

const VID_BLOCK_LUMA = 235;
const VID_FPS = 30;
const CFG_720P = { w: 1280, h: 720, block: 32, y: 96, step: 8 };
const CFG_360P = { w: 640, h: 360, block: 32, y: 48, step: 4 };

// 背景在 (x, y) 的亮度，与帧号无关（VpgClipBackground）。
function vidLuma(x, y, w, h) {
  return (32 + Math.floor((x * 160) / (w - 1)) + Math.floor((y * 48) / (h - 1))) & 0xff;
}

// 第 frame 帧方块左边缘的 x（VpgClipBlockX）。
function vidBlockX(frame, w, block, step) {
  return block + ((frame * step) % (w - 2 * block));
}

// 第 frame 帧 (x, y) 一点的亮度（VpgClipLuma），自测用来与页面实际画出的像素比。
function vidPixel(x, y, frame, cfg) {
  const bx = vidBlockX(frame, cfg.w, cfg.block, cfg.step);
  if (x >= bx && x < bx + cfg.block && y >= cfg.y && y < cfg.y + cfg.block) {
    return VID_BLOCK_LUMA;
  }
  return vidLuma(x, y, cfg.w, cfg.h);
}

// 按 requestAnimationFrame 的时间戳（毫秒）换算 30 帧每秒的帧号；不按刷新次数，高刷新率下方块不变快。
function vidFrameAt(t0, t, fps) {
  return Math.max(0, Math.floor(((t - t0) * fps) / 1000));
}

// 画第 frame 帧。第一次调用把整幅渐变计算到内存位图（ImageData）并整幅画上；之后只用位图重画方块旧位置的背景，
// 再画新位置的方块，屏上每次变化至多两个 32×32 区域。
function vidDrawFrame(ctx, frame, cfg) {
  const b = cfg.block;
  const x = vidBlockX(frame, cfg.w, b, cfg.step);
  let st = ctx.vidState;
  if (!st) {
    const img = ctx.createImageData(cfg.w, cfg.h);
    for (let yy = 0; yy < cfg.h; yy++) {
      for (let xx = 0; xx < cfg.w; xx++) {
        const v = vidLuma(xx, yy, cfg.w, cfg.h);
        const i = (yy * cfg.w + xx) * 4;
        img.data[i] = v; img.data[i + 1] = v; img.data[i + 2] = v; img.data[i + 3] = 255;
      }
    }
    ctx.putImageData(img, 0, 0);
    st = ctx.vidState = { img: img, lastX: -1 };
  } else if (st.lastX === x) {
    return;
  } else {
    ctx.putImageData(st.img, 0, 0, st.lastX, cfg.y, b, b);
  }
  ctx.fillStyle = 'rgb(' + VID_BLOCK_LUMA + ',' + VID_BLOCK_LUMA + ',' + VID_BLOCK_LUMA + ')';
  ctx.fillRect(x, cfg.y, b, b);
  st.lastX = x;
}

// 画布持续按图样绘制：先同步画第 0 帧（画布第一次显示时已是图样），再逐个动画帧推进。返回停止函数。
function vidRunPattern(canvas, cfg) {
  const ctx = canvas.getContext('2d');
  let t0 = -1;
  let stopped = false;
  vidDrawFrame(ctx, 0, cfg);
  function tick(t) {
    if (stopped) { return; }
    if (t0 < 0) { t0 = t; }
    vidDrawFrame(ctx, vidFrameAt(t0, t, VID_FPS), cfg);
    requestAnimationFrame(tick);
  }
  requestAnimationFrame(tick);
  return function () { stopped = true; };
}

// 图样的防闪烁统计，口径同 docs/testing/display-safety.md 的“判定标准”：frames 帧循环（最后一帧之后回到第 0 帧），逐像素数相邻两帧亮度不同的点；
// 一帧变化超过 64×64 个像素记一次大面积变化，取任意 fps 帧窗口里的最多次数。
function vidPatternStats(cfg, fps, frames) {
  const n = cfg.w * cfg.h;
  const bg = new Uint8Array(n);
  for (let y = 0; y < cfg.h; y++) {
    for (let x = 0; x < cfg.w; x++) { bg[y * cfg.w + x] = vidLuma(x, y, cfg.w, cfg.h); }
  }
  function render(f) {
    const buf = bg.slice();
    const bx = vidBlockX(f, cfg.w, cfg.block, cfg.step);
    for (let y = cfg.y; y < cfg.y + cfg.block; y++) { buf.fill(VID_BLOCK_LUMA, y * cfg.w + bx, y * cfg.w + bx + cfg.block); }
    return buf;
  }
  const changes = [];
  const first = render(0);
  let prev = first;
  for (let f = 0; f < frames; f++) {
    const next = f + 1 < frames ? render(f + 1) : first;
    let c = 0;
    for (let i = 0; i < n; i++) { if (prev[i] !== next[i]) { c++; } }
    changes.push(c);
    prev = next;
  }
  const large = changes.map(function (c) { return c > 64 * 64 ? 1 : 0; });
  let worst = 0;
  for (let i = 0; i + fps <= frames; i++) {
    let s = 0;
    for (let k = i; k < i + fps; k++) { s += large[k]; }
    worst = Math.max(worst, s);
  }
  let minContrast = 255;
  for (let y = cfg.y; y < cfg.y + cfg.block; y++) {
    for (let x = 0; x < cfg.w; x++) { minContrast = Math.min(minContrast, VID_BLOCK_LUMA - bg[y * cfg.w + x]); }
  }
  return {
    normal: Math.min.apply(null, changes), max: Math.max.apply(null, changes), worst: worst,
    period: (cfg.w - 2 * cfg.block) / cfg.step, minContrast: minContrast,
  };
}

// 候选格式表里第一个 isTypeSupported 为真的；都不支持时 null。
function vidPickMime(list, isTypeSupported) {
  for (const m of list) {
    if (isTypeSupported(m)) { return m; }
  }
  return null;
}

// XMLHttpRequest 读完一个文件之后是否算读到：http(s) 的应答是 200，file:/// 的应答状态是 0（浏览器带
// --allow-file-access-from-files 时），两种都要有非空的内容。
function vidLoadOk(status, bytes) {
  return (status === 200 || status === 0) && bytes > 0;
}

const VID_RTC_MIME = { h264: 'video/h264', hevc: 'video/h265', vp9: 'video/vp9', av1: 'video/av1' };

// setCodecPreferences 用的排序：所选编码的各项（按原次序）排在最前，其余按原次序随后。
// 编码名不认识或浏览器的编码表里没有它时返回 null，页面据此写 error=。
function vidOrderCodecs(codecs, preferred) {
  const mime = VID_RTC_MIME[preferred];
  if (!mime) { return null; }
  const hit = codecs.filter(function (c) { return String(c.mimeType).toLowerCase() === mime; });
  if (hit.length === 0) { return null; }
  return hit.concat(codecs.filter(function (c) { return String(c.mimeType).toLowerCase() !== mime; }));
}

// 从 getStats 的报告（两端合在一个数组里）取视频的 outbound-rtp 与 inbound-rtp 字段；没有的写 na。
// 硬件相关的四个字段只在页面正在采集时出现（W3C webrtc-stats "check if hardware exposure is allowed"）。
// pli、fir、freezes 取自 inbound-rtp，用于发现参考帧失配引起的 PLI 请求或卡帧。
// 其后是分辨丢帧落在哪一段的诊断字段，判据不用：framessent、keyenc、qlimit 取自 outbound-rtp（发出的帧、
// 编出的关键帧、限质原因）；framesrecv、framesdropped、keydec、pktlost、nack 取自 inbound-rtp（收齐的帧、
// 收到后未解码而丢的帧、解出的关键帧、丢包、NACK 次数）。framesencoded 与 framesdecoded 差得多时，据此区分
// 没发出、没收到、收到被丢三种情形（L1T2 分层那一步）。
function vidStatsSummary(reports) {
  function isVideo(r) { return (r.kind || r.mediaType) === 'video'; }
  const out = reports.find(function (r) { return r.type === 'outbound-rtp' && isVideo(r); }) || {};
  const inb = reports.find(function (r) { return r.type === 'inbound-rtp' && isVideo(r); }) || {};
  function val(v) { return v === undefined || v === null ? 'na' : String(v); }
  return {
    encimpl: val(out.encoderImplementation), encpe: val(out.powerEfficientEncoder),
    framesencoded: val(out.framesEncoded), decimpl: val(inb.decoderImplementation),
    decpe: val(inb.powerEfficientDecoder), framesdecoded: val(inb.framesDecoded),
    w: val(out.frameWidth), h: val(out.frameHeight),
    pli: val(inb.pliCount), fir: val(inb.firCount), freezes: val(inb.freezeCount),
    framessent: val(out.framesSent), keyenc: val(out.keyFramesEncoded),
    qlimit: val(out.qualityLimitationReason), framesrecv: val(inb.framesReceived),
    framesdropped: val(inb.framesDropped), keydec: val(inb.keyFramesDecoded),
    pktlost: val(inb.packetsLost), nack: val(inb.nackCount),
  };
}

// 分辨率稳定之后那一段的帧数（L1T2 分层那一步：编码器每换一次分辨率就重建一次，接收端只在重建的
// 爬坡期成段丢帧，稳定之后不再丢；判据只计稳定之后的帧）。
// samples 是按秒取的读数，每项 { t, w, h, enc, dec, recv, dropped }（t 是秒，其余是那一刻 getStats 的累计值，可以缺、
// 可以是 'na'）。keep 是"连续几次读数的分辨率相同"才算稳定（缺省 3）。
// 稳定段的起点是末尾这一串同分辨率读数里的第一个样本：最后一个样本往回退，只要前一个的 w、h 与它相同就继续退。
// 这一段短于 keep 个样本时视为还在换分辨率，返回 secs=0、各计数为 0（调用方退回整段判）。
// enc、dec、recv、dropped 是末样本减第一个稳定样本的差（严格落在稳定段之内），w、h 是那一段的分辨率。
function vidSteadyStats(samples, keep) {
  const k = Number(keep) > 0 ? Number(keep) : 3;
  const num = function (x) { const n = Number(x); return Number.isFinite(n) ? n : null; };
  const s = (samples || [])
    .map(function (v) { return v ? { t: num(v.t), w: num(v.w), h: num(v.h), enc: num(v.enc), dec: num(v.dec), recv: num(v.recv), dropped: num(v.dropped) } : null; })
    .filter(function (v) { return v && v.w > 0 && v.h > 0 && v.enc !== null; });
  const zero = { secs: 0, w: 0, h: 0, enc: 0, dec: 0, recv: 0, dropped: 0, samples: 0 };
  if (s.length === 0) { return zero; }
  const last = s[s.length - 1];
  let start = s.length - 1;
  while (start > 0 && s[start - 1].w === last.w && s[start - 1].h === last.h) { start--; }
  if (s.length - start < k) { return zero; }
  const first = s[start];
  const delta = function (key) { return (last[key] === null || first[key] === null) ? 0 : Math.max(0, last[key] - first[key]); };
  return {
    secs: (last.t !== null && first.t !== null) ? Math.max(0, Math.round(last.t - first.t)) : 0,
    w: last.w, h: last.h, enc: delta('enc'), dec: delta('dec'), recv: delta('recv'), dropped: delta('dropped'),
    samples: s.length - start,
  };
}

// 核对回环解码出的一帧 RGBA 像素是否符合灰阶渐变背景 + 32×32 亮方块（亮度 235）图样。
// 纯函数：不碰 DOM、不改变可见画面（浏览器里在未挂入 DOM 的离屏 canvas 上调用）。
//   - 背景区（避开方块行带 [cfg.y-8, cfg.y+cfg.block+8) 与外框 16 像素）按 16 像素步长采样，
//     计算平均亮度误差 bgErr 与平均色度偏差 chromaErr（灰阶图样要求 R≈G≈B）；
//   - 在方块行带里扫描步长 4，找内芯 16×16（避开宏块/缩放边缘模糊）相对背景最亮的位置 bx，
//     计算内芯平均亮度与 VID_BLOCK_LUMA(235) 之差 blkErr；
//   - 综合误差 err = max(bgErr, blkErr, chromaErr)（保留 1 位小数）。全黑、绿屏或参考错乱时 err 远大于 20。
function vidCheckFramePixels(rgba, w, h, cfg) {
  if (!rgba || !cfg || w !== cfg.w || h !== cfg.h || rgba.length < w * h * 4) {
    return { err: 255, bgErr: 255, blkErr: 255, chromaErr: 255, bx: -1 };
  }
  let bgSum = 0, chSum = 0, bgN = 0;
  const bandTop = cfg.y - 8;
  const bandBot = cfg.y + cfg.block + 8;
  for (let y = 16; y <= h - 16; y += 16) {
    if (y >= bandTop && y < bandBot) { continue; }
    for (let x = 16; x <= w - 16; x += 16) {
      const i = (y * w + x) * 4;
      const r = rgba[i], g = rgba[i + 1], b = rgba[i + 2];
      const luma = (r + g + b) / 3;
      const want = vidLuma(x, y, w, h);
      bgSum += Math.abs(luma - want);
      chSum += Math.max(Math.abs(r - g), Math.abs(g - b), Math.abs(r - b));
      bgN++;
    }
  }
  const bgErr = bgN > 0 ? bgSum / bgN : 255;
  const chromaErr = bgN > 0 ? chSum / bgN : 255;

  const yMid = cfg.y + (cfg.block >> 1);
  let bestX = cfg.block;
  let bestDelta = -1e9;
  let bestLuma = 0;
  for (let bx = cfg.block; bx <= w - 2 * cfg.block; bx += 4) {
    let s = 0, n = 0;
    for (let yy = cfg.y + 2; yy < cfg.y + cfg.block - 2; yy += 4) {
      for (let xx = bx + 2; xx < bx + cfg.block - 2; xx += 4) {
        const i = (yy * w + xx) * 4;
        s += (rgba[i] + rgba[i + 1] + rgba[i + 2]) / 3;
        n++;
      }
    }
    const avg = n > 0 ? s / n : 0;
    const delta = avg - vidLuma(bx + (cfg.block >> 1), yMid, w, h);
    if (delta > bestDelta) {
      bestDelta = delta;
      bestX = bx;
      bestLuma = avg;
    }
  }
  const blkErr = Math.abs(bestLuma - VID_BLOCK_LUMA);
  const err = Math.round(Math.max(bgErr, blkErr, chromaErr) * 10) / 10;
  return {
    err: err,
    bgErr: Math.round(bgErr * 10) / 10,
    blkErr: Math.round(blkErr * 10) / 10,
    chromaErr: Math.round(chromaErr * 10) / 10,
    bx: bestX,
  };
}

// 结果行 "VIDAPP RESULT kind=<kind> k=v ..."：键按 kv 的次序；空值写 na，值里的空白换成 _，保证一行可按空格拆开。
function vidResultLine(kind, kv) {
  const parts = ['VIDAPP RESULT kind=' + kind];
  for (const k of Object.keys(kv)) {
    const v = kv[k];
    const s = v === undefined || v === null || v === '' ? 'na' : String(v).replace(/\s+/g, '_');
    parts.push(k + '=' + s);
  }
  return parts.join(' ');
}

// 查询串取参数：只取 defaults 里有的键，没给的用缺省值。
function vidParams(search, defaults) {
  const q = new URLSearchParams(search);
  const p = {};
  for (const k of Object.keys(defaults)) { p[k] = q.has(k) ? q.get(k) : defaults[k]; }
  return p;
}

// 异常写成结果行 error= 的一个值。
function vidErrText(e) {
  if (e === undefined || e === null) { return 'unknown'; }
  const s = e.name ? e.name + ':' + (e.message || '') : String(e);
  return s.replace(/\s+/g, '_');
}

function vidInfo(text) { console.log('VIDAPP INFO ' + text); }
function vidError(text) { console.log('VIDAPP ERROR ' + text); }

// 状态行只改数字，不改颜色与布局。
function vidStatus(text) {
  const el = document.getElementById('st');
  if (el) { el.textContent = text; }
}

if (typeof module !== 'undefined') {
  module.exports = {
    VID_BLOCK_LUMA, VID_FPS, CFG_720P, CFG_360P, vidLuma, vidBlockX, vidPixel, vidFrameAt, vidDrawFrame,
    vidPatternStats, vidPickMime, vidLoadOk, vidOrderCodecs, vidStatsSummary, vidCheckFramePixels,
    vidSteadyStats, vidResultLine, vidParams, vidErrText,
  };
}
