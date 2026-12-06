// Node 下的 JSX 算法自测：抽出 SmartGroup.jsx 里的纯算法函数，与暴力实现对比
const fs = require('fs');
const vm = require('vm');
const path = require('path');

const jsxPath = path.join(__dirname, '..', 'script', 'SmartGroup.jsx');
let src = fs.readFileSync(jsxPath, 'utf8');
// 去掉 #target 等预处理指令
src = src.split('\n').filter(l => !/^\s*#/.test(l)).join('\n');

global.$ = { global: { SG_NO_AUTORUN: true } };
vm.runInThisContext(src, { filename: 'SmartGroup.jsx' });

function brute(rects, tol) {
  const n = rects.length, p = [...Array(n).keys()];
  const find = x => (p[x] === x ? x : (p[x] = find(p[x])));
  const box = rects.map(r => ({ l: r.l - tol, t: r.t - tol, r: r.r + tol, b: r.b + tol }));
  for (let i = 0; i < n; i++)
    for (let j = i + 1; j < n; j++)
      if (box[i].l < box[j].r && box[j].l < box[i].r && box[i].t < box[j].b && box[j].t < box[i].b)
        p[find(i)] = find(j);
  const g = {};
  for (let i = 0; i < n; i++) (g[find(i)] = g[find(i)] || []).push(i);
  return Object.values(g).map(a => a.sort((x, y) => x - y))
    .sort((a, b) => a[0] - b[0]);
}

const norm = gs => JSON.stringify(gs.map(g => g.slice().sort((a, b) => a - b)).sort((a, b) => a[0] - b[0]));

let fails = 0, cases = 0;
function rnd(seed) { let s = seed; return () => (s = (s * 1103515245 + 12345) % 2147483648) / 2147483648; }

for (let round = 0; round < 400; round++) {
  const R = rnd(round * 7 + 1);
  const n = 1 + Math.floor(R() * 40);
  const rects = [];
  for (let i = 0; i < n; i++) {
    const w = 5 + R() * 60, h = 5 + R() * 60;
    const l = R() * 400, t = R() * 400;
    rects.push({ l, t, r: l + w, b: t + h });
  }
  for (const tol of [-6, -2, 0, 0.5, 2, 5, 12]) {
    cases++;
    const a = norm(SGClusterRects(rects, tol));
    const b = norm(brute(rects, tol));
    if (a !== b) {
      fails++;
      if (fails <= 3) console.log('MISMATCH round=%d tol=%s\n js=%s\n bf=%s', round, tol, a, b);
    }
  }
}
console.log('随机对照：%d 组用例，失败 %d', cases, fails);

// 边界：贴边不算重叠
const t1 = SGClusterRects([{ l: 0, t: 0, r: 100, b: 100 }, { l: 100, t: 0, r: 200, b: 100 }], 0);
console.log('贴边 tol=0 ->', JSON.stringify(t1), t1.length === 2 ? 'OK' : 'FAIL');
const t2 = SGClusterRects([{ l: 0, t: 0, r: 100, b: 100 }, { l: 100, t: 0, r: 200, b: 100 }], 0.1);
console.log('间隙0.2 tol=0.1 ->', JSON.stringify(t2), t2.length === 1 ? 'OK' : 'FAIL');

// 性能
const big = [];
for (let i = 0; i < 20000; i++) {
  const l = Math.random() * 3000, t = Math.random() * 3000, s = 5 + Math.random() * 40;
  big.push({ l, t, r: l + s, b: t + s });
}
const t0 = Date.now();
const gs = SGClusterRects(big, 1);
console.log('n=20000 组数=%d 耗时=%d ms', gs.length, Date.now() - t0);

// 子集接口
const sub = SGClusterSubset([{ l: 0, t: 0, r: 10, b: 10 }, { l: 100, t: 0, r: 110, b: 10 }, { l: 5, t: 0, r: 15, b: 10 }], [0, 2], 0);
console.log('子集 [0,2] ->', JSON.stringify(sub), JSON.stringify(sub) === '[[0,2]]' ? 'OK' : 'FAIL');
