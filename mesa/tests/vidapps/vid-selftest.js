// vid-common.js 纯逻辑的 Node 自测：node vid-selftest.js。
// 末行 "VIDAPP SELFTEST PASS (<n> checks)"；有失败时逐项写 "VIDAPP SELFTEST FAIL <项>" 并以退出码 1 结束。
// 不打开窗口、不画屏：画布用内存里的假 2D 上下文代替，按它收到的调用把像素写进数组再核对。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
'use strict';

const v = require('./vid-common.js');

let checks = 0;
const failed = [];

function check(cond, what) {
  checks++;
  if (!cond) { failed.push(what); console.log('VIDAPP SELFTEST FAIL ' + what); }
}

function eq(got, want, what) {
  const g = JSON.stringify(got);
  const w = JSON.stringify(want);
  check(g === w, what + ': got ' + g + ', want ' + w);
}

// 1. 图样与 vdecprobe_gen.h 的 VpgClipLuma 一致：期望值按 C 的整数公式逐点算出。
const PIX = [
  [v.CFG_720P, 0, 0, 0, 32], [v.CFG_720P, 1279, 719, 0, 240], [v.CFG_720P, 32, 96, 0, 235],
  [v.CFG_720P, 31, 96, 0, 41], [v.CFG_720P, 63, 127, 0, 235], [v.CFG_720P, 64, 96, 0, 46],
  [v.CFG_720P, 640, 360, 7, 136], [v.CFG_720P, 1240, 101, 151, 235], [v.CFG_720P, 1239, 101, 151, 192],
  [v.CFG_720P, 32, 127, 152, 235], [v.CFG_720P, 32, 128, 152, 44], [v.CFG_720P, 100, 96, 9, 50],
  [v.CFG_720P, 37, 200, 299, 49],
  [v.CFG_360P, 0, 0, 0, 32], [v.CFG_360P, 639, 359, 0, 240], [v.CFG_360P, 32, 48, 0, 235],
  [v.CFG_360P, 31, 48, 0, 45], [v.CFG_360P, 64, 48, 0, 54], [v.CFG_360P, 320, 180, 7, 136],
  [v.CFG_360P, 60, 53, 151, 235], [v.CFG_360P, 59, 53, 151, 53], [v.CFG_360P, 32, 79, 152, 50],
  [v.CFG_360P, 37, 200, 299, 67],
];
for (const [cfg, x, y, f, want] of PIX) {
  eq(v.vidPixel(x, y, f, cfg), want, 'vidPixel ' + cfg.w + 'x' + cfg.h + ' (' + x + ',' + y + ') frame ' + f);
}
eq(v.vidBlockX(151, 1280, 32, 8), 1240, 'vidBlockX 720p frame 151');
eq(v.vidBlockX(152, 1280, 32, 8), 32, 'vidBlockX 720p wraps at frame 152');
eq(v.vidBlockX(144, 640, 32, 4), 32, 'vidBlockX 360p wraps at frame 144');

// 2. docs/testing/display-safety.md 的“判定标准”：防闪烁统计。
const R = { '720p': [v.CFG_720P, 512, 2048, 0, 152, 35], '360p': [v.CFG_360P, 256, 2048, 0, 144, 33] };
for (const name of Object.keys(R)) {
  const [cfg, normal, max, worst, period, contrast] = R[name];
  const s = v.vidPatternStats(cfg, 30, 300);
  eq(s.normal, normal, name + ' changed pixels per frame');
  eq(s.max, max, name + ' max changed pixels (wrap and loop)');
  check(s.max <= 64 * 64, name + ' every frame change is below 64x64 pixels');
  eq(s.worst, worst, name + ' large changes in any 1 s');
  eq(s.period, period, name + ' wrap period');
  eq(s.minContrast, contrast, name + ' min block-vs-background luma');
}

// 3. vidDrawFrame 实际画出的像素：假上下文把 putImageData 与 fillRect 落进亮度数组，与 vidPixel 逐点比；
//    第一次之后每次调用的绘制区域边长不超过 64。
function fakeCtx(w, h) {
  const px = new Uint8Array(w * h);
  const ops = [];
  return {
    px: px, ops: ops, fillStyle: '',
    createImageData: function (iw, ih) { return { width: iw, height: ih, data: new Uint8ClampedArray(iw * ih * 4) }; },
    putImageData: function (img, dx, dy, sx, sy, sw, sh) {
      if (sx === undefined) { sx = 0; sy = 0; sw = img.width; sh = img.height; }
      ops.push([sw, sh]);
      for (let y = sy; y < sy + sh; y++) {
        for (let x = sx; x < sx + sw; x++) { px[(dy + y) * w + dx + x] = img.data[(y * img.width + x) * 4]; }
      }
    },
    fillRect: function (x0, y0, fw, fh) {
      ops.push([fw, fh]);
      const m = /^rgb\((\d+),(\d+),(\d+)\)$/.exec(this.fillStyle);
      check(m && m[1] === m[2] && m[2] === m[3], 'fillStyle is a grey rgb(): ' + this.fillStyle);
      for (let y = y0; y < y0 + fh; y++) { px.fill(Number(m[1]), y * w + x0, y * w + x0 + fw); }
    },
  };
}
for (const cfg of [v.CFG_720P, v.CFG_360P]) {
  const ctx = fakeCtx(cfg.w, cfg.h);
  for (const f of [0, 1, 2, 2, 151, 152, 160, 299]) {
    const before = ctx.ops.length;
    v.vidDrawFrame(ctx, f, cfg);
    if (f !== 0) {
      const small = ctx.ops.slice(before).every(function (o) { return o[0] <= 64 && o[1] <= 64; });
      check(small, cfg.w + 'x' + cfg.h + ' frame ' + f + ' redraws only regions up to 64 px');
    }
    let bad = 0;
    for (let y = 0; y < cfg.h; y++) {
      for (let x = 0; x < cfg.w; x++) { if (ctx.px[y * cfg.w + x] !== v.vidPixel(x, y, f, cfg)) { bad++; } }
    }
    eq(bad, 0, cfg.w + 'x' + cfg.h + ' frame ' + f + ' drawn pixels that differ from vidPixel');
  }
}

// 4. 帧号按时间戳换算，与刷新次数无关。
eq(v.vidFrameAt(1000, 1000, 30), 0, 'vidFrameAt t0');
eq(v.vidFrameAt(1000, 1033, 30), 0, 'vidFrameAt 33 ms');
eq(v.vidFrameAt(1000, 1034, 30), 1, 'vidFrameAt 34 ms');
eq(v.vidFrameAt(1000, 2000, 30), 30, 'vidFrameAt 1 s');
eq(v.vidFrameAt(1000, 900, 30), 0, 'vidFrameAt before t0');

// 5. vidPickMime。
const supported = function (list) { return function (m) { return list.indexOf(m) >= 0; }; };
const AV1 = ['video/webm;codecs=av01', 'video/webm;codecs=av1'];
eq(v.vidPickMime(AV1, supported(['video/webm;codecs=av1'])), 'video/webm;codecs=av1', 'vidPickMime first supported');
eq(v.vidPickMime(AV1, supported([])), null, 'vidPickMime none supported');
eq(v.vidPickMime(AV1, supported(AV1)), 'video/webm;codecs=av01', 'vidPickMime list order wins');

// 5a. vidLoadOk：vid-mse.html 读同目录短片（file:/// 的应答状态是 0）。
eq(v.vidLoadOk(0, 75375), true, 'vidLoadOk file:/// status 0 with bytes');
eq(v.vidLoadOk(200, 1), true, 'vidLoadOk http 200');
eq(v.vidLoadOk(0, 0), false, 'vidLoadOk status 0 without bytes (blocked or missing)');
eq(v.vidLoadOk(404, 100), false, 'vidLoadOk http 404');

// 6. vidOrderCodecs：浏览器 getCapabilities 的编码表形如 {mimeType, clockRate, sdpFmtpLine}。
const CODECS = [
  { mimeType: 'video/VP8' }, { mimeType: 'video/rtx' }, { mimeType: 'video/H264', sdpFmtpLine: 'a' },
  { mimeType: 'video/VP9' }, { mimeType: 'video/H264', sdpFmtpLine: 'b' }, { mimeType: 'video/AV1' },
];
eq(v.vidOrderCodecs(CODECS, 'h264').map(function (c) { return c.mimeType + (c.sdpFmtpLine || ''); }),
  ['video/H264a', 'video/H264b', 'video/VP8', 'video/rtx', 'video/VP9', 'video/AV1'], 'vidOrderCodecs h264 first');
eq(v.vidOrderCodecs(CODECS, 'hevc'), null, 'vidOrderCodecs hevc not offered');

// 7. vidStatsSummary（含 pli / fir / freezes）。
const OUT = {
  type: 'outbound-rtp', kind: 'video', framesEncoded: 590, frameWidth: 1280, frameHeight: 720,
  encoderImplementation: 'MediaFoundationVideoEncodeAccelerator (RK3588 H264 Encoder)', powerEfficientEncoder: true,
  framesSent: 590, keyFramesEncoded: 3, qualityLimitationReason: 'cpu',
};
const INB = {
  type: 'inbound-rtp', kind: 'video', framesDecoded: 585, pliCount: 0, firCount: 0, freezeCount: 0,
  decoderImplementation: 'ExternalDecoder (D3D11VideoDecoder)', powerEfficientDecoder: true,
  framesReceived: 588, framesDropped: 3, keyFramesDecoded: 2, packetsLost: 0, nackCount: 1,
};
const AUDIO = { type: 'inbound-rtp', kind: 'audio', framesDecoded: 1 };
eq(v.vidStatsSummary([AUDIO, OUT, INB]), {
  encimpl: OUT.encoderImplementation, encpe: 'true', framesencoded: '590', decimpl: INB.decoderImplementation,
  decpe: 'true', framesdecoded: '585', w: '1280', h: '720', pli: '0', fir: '0', freezes: '0',
  framessent: '590', keyenc: '3', qlimit: 'cpu', framesrecv: '588', framesdropped: '3', keydec: '2',
  pktlost: '0', nack: '1',
}, 'vidStatsSummary all fields');
const noImpl = Object.assign({}, OUT, { encoderImplementation: undefined, powerEfficientEncoder: undefined });
eq(v.vidStatsSummary([noImpl, INB]).encimpl, 'na', 'vidStatsSummary missing encoderImplementation');
eq(v.vidStatsSummary([noImpl, INB]).encpe, 'na', 'vidStatsSummary missing powerEfficientEncoder');
eq(v.vidStatsSummary([OUT, AUDIO]), {
  encimpl: OUT.encoderImplementation, encpe: 'true', framesencoded: '590', decimpl: 'na',
  decpe: 'na', framesdecoded: 'na', w: '1280', h: '720', pli: 'na', fir: 'na', freezes: 'na',
  framessent: '590', keyenc: '3', qlimit: 'cpu', framesrecv: 'na', framesdropped: 'na', keydec: 'na',
  pktlost: 'na', nack: 'na',
}, 'vidStatsSummary no video inbound-rtp');
eq(v.vidStatsSummary([OUT, Object.assign({}, INB, { pliCount: 3, freezeCount: 1 })]).pli, '3', 'vidStatsSummary pliCount');

// 7a. vidCheckFramePixels：干净图样、轻微量化噪声、全黑、绿屏与尺寸错配。
function renderRgba(cfg, frame, jitter, chromaTint) {
  const buf = new Uint8ClampedArray(cfg.w * cfg.h * 4);
  for (let y = 0; y < cfg.h; y++) {
    for (let x = 0; x < cfg.w; x++) {
      const l = Math.min(255, Math.max(0, v.vidPixel(x, y, frame, cfg) + jitter));
      const i = (y * cfg.w + x) * 4;
      buf[i] = l; buf[i + 1] = Math.min(255, l + chromaTint); buf[i + 2] = l; buf[i + 3] = 255;
    }
  }
  return buf;
}
const clean0 = v.vidCheckFramePixels(renderRgba(v.CFG_720P, 0, 0, 0), 1280, 720, v.CFG_720P);
eq(clean0.err, 0, 'vidCheckFramePixels clean frame 0 err=0');
eq(clean0.bx, 32, 'vidCheckFramePixels clean frame 0 bx=32');
const clean40 = v.vidCheckFramePixels(renderRgba(v.CFG_720P, 40, 3, 0), 1280, 720, v.CFG_720P);
check(clean40.err <= 5 && Math.abs(clean40.bx - v.vidBlockX(40, 1280, 32, 8)) <= 4, 'vidCheckFramePixels frame 40 with +3 luma jitter passes');
const black = new Uint8ClampedArray(1280 * 720 * 4);
check(v.vidCheckFramePixels(black, 1280, 720, v.CFG_720P).err > 100, 'vidCheckFramePixels all-black fails');
const green = new Uint8ClampedArray(1280 * 720 * 4);
for (let i = 0; i < green.length; i += 4) { green[i] = 0; green[i + 1] = 135; green[i + 2] = 0; green[i + 3] = 255; }
check(v.vidCheckFramePixels(green, 1280, 720, v.CFG_720P).err > 100, 'vidCheckFramePixels all-green fails');
check(v.vidCheckFramePixels(renderRgba(v.CFG_720P, 5, 0, 40), 1280, 720, v.CFG_720P).err >= 35, 'vidCheckFramePixels chroma tint caught');
eq(v.vidCheckFramePixels(null, 1280, 720, v.CFG_720P).err, 255, 'vidCheckFramePixels null buffer rejected');

// 7a. vidSteadyStats：分辨率稳定之后那一段的帧数（L1T2 一步的判据只计这一段）。
//     读数按秒取：先 640x360、再 960x540，最后 1280x720 三次；稳定段的起点是末尾这一串同分辨率读数的第一个。
const SS = [
  { t: 0, w: '640', h: '360', enc: '0', dec: '0', recv: '0', dropped: '0' },
  { t: 1, w: '640', h: '360', enc: '30', dec: '28', recv: '29', dropped: '1' },
  { t: 2, w: '960', h: '540', enc: '60', dec: '55', recv: '58', dropped: '3' },
  { t: 3, w: '1280', h: '720', enc: '90', dec: '80', recv: '85', dropped: '8' },
  { t: 4, w: '1280', h: '720', enc: '120', dec: '110', recv: '115', dropped: '8' },
  { t: 5, w: '1280', h: '720', enc: '150', dec: '140', recv: '145', dropped: '8' },
];
eq(v.vidSteadyStats(SS, 3), { secs: 2, w: 1280, h: 720, enc: 60, dec: 60, recv: 60, dropped: 0, samples: 3 },
  'vidSteadyStats window after the last resolution change');
eq(v.vidSteadyStats([], 3), { secs: 0, w: 0, h: 0, enc: 0, dec: 0, recv: 0, dropped: 0, samples: 0 },
  'vidSteadyStats no samples');
// 末尾这一串只有两次同分辨率（还在换分辨率）：稳定段不足 keep，退回整段。
eq(v.vidSteadyStats(SS.concat([{ t: 6, w: '960', h: '540', enc: '180', dec: '170', recv: '175', dropped: '9' }]), 3).enc, 0,
  'vidSteadyStats run shorter than keep is not stable');
eq(v.vidSteadyStats(SS, 1).samples, 3, 'vidSteadyStats keep=1 accepts the two sample run of 1280x720 (keep gates the length, the run is set by the resolution)');
// 缺字段、'na' 与没有分辨率的读数不参与（第一个 'na' 的读数被跳过，末尾仍算稳定）。
eq(v.vidSteadyStats([{ t: 0, w: 'na', h: 'na', enc: '0', dec: '0' }].concat(SS), 3).enc, 60,
  'vidSteadyStats skips samples without a resolution');
eq(v.vidSteadyStats(SS.map(function (s, i) { return i === 3 ? Object.assign({}, s, { dec: 'na' }) : s; }), 3).dec, 0,
  'vidSteadyStats a na count at the start of the window counts as no frames');
// 结果行里这几个键的次序与写法（页面 finish 用同一组键）。
const st3 = v.vidSteadyStats(SS, 3);
eq(v.vidResultLine('rtc', { codec: 'h264', steadysecs: String(st3.secs), steadyenc: String(st3.enc), steadydec: String(st3.dec) }),
  'VIDAPP RESULT kind=rtc codec=h264 steadysecs=2 steadyenc=60 steadydec=60', 'vidResultLine steady fields');

// 8. vidResultLine、vidParams、vidErrText。
eq(v.vidResultLine('rtc', { codec: 'h264', encimpl: 'MediaFoundationVideoEncodeAccelerator (RK H264)', error: '' }),
  'VIDAPP RESULT kind=rtc codec=h264 encimpl=MediaFoundationVideoEncodeAccelerator_(RK_H264) error=na',
  'vidResultLine');
eq(v.vidParams('?src=a.mp4&codec=avc1.4d401f', { src: '', secs: '20', codec: '' }),
  { src: 'a.mp4', secs: '20', codec: 'avc1.4d401f' }, 'vidParams defaults and given');
eq(v.vidErrText({ name: 'NotSupportedError', message: 'no such type' }), 'NotSupportedError:no_such_type', 'vidErrText');

if (failed.length > 0) {
  console.log('VIDAPP SELFTEST FAIL (' + failed.length + ' of ' + checks + ' checks failed)');
  process.exit(1);
}
console.log('VIDAPP SELFTEST PASS (' + checks + ' checks)');
