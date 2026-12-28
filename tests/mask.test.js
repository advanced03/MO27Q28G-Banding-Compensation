// Run: node tests/mask.test.js  (synthetic photos: a known column pattern plus a camera gradient)
const fs = require('fs'), path = require('path');
const html = fs.readFileSync(path.join(__dirname, '..', 'generate.html'), 'utf8');
eval(html.split('//CORE')[1].split('//UI')[0] + `
const band = x => 0.1 * Math.sin(x / 7);
const shots = [...Array(6)].map((_, k) => Float32Array.from({length: W * H}, (_, i) => {
  const x = i % W, y = (i / W) | 0; return band(x) + (k - 3) * 0.1 * x / W + 0.05 * y / H; }));
const P = estimate(shots), want = Float32Array.from({length: W}, (_, x) => band(x));
const got = Float32Array.from({length: W}, (_, x) => P[180 * W + x]);
const r = corr(Array.from(got.slice(40, -40)), Array.from(want.slice(40, -40)));
const m = makeMask(P);
const checks = { 'finds the column pattern': r > 0.95, 'mask size': m.length === SW * SH,
  'mask is finite': m.every(Number.isFinite), 'edges faded': m[0] === 0 };
let fail = 0; for (const [n, ok] of Object.entries(checks)) { console.log((ok ? 'ok   ' : 'FAIL ') + n); if (!ok) fail++; }
setSize(5120, 2160);
const wide = makeMask(new Float32Array(W * H));
const ok = H === 270 && wide.length === 5120 * 2160 && wide.every(v => v === 0);
console.log((ok ? 'ok   ' : 'FAIL ') + '5120x2160 mask'); if (!ok) fail++;
process.exit(fail);`);
