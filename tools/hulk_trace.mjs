// Plays the Hulk's moves through the app's hulk.js and writes down every body, for tests/rhulk_test.cpp to compare the
// game's with:  node tools/hulk_trace.mjs <builds/N> | rhulk_test
import { pathToFileURL } from 'node:url';
const at = f => pathToFileURL(process.argv[2] + '/' + f), { Brute, Hulk, HULK } = await import(at('hulk.js')), { RIG } = await import(at('fight.js')), { BONES } = await import(at('motion.js')), { Rag } = await import(at('rag.js')), { Car } = await import(at('fights.js'));
const names = Object.keys(HULK), out = [], big = { ...RIG, h: 1.24, ankle: .12, thigh: .55, calf: .53, arm: .4, fore: .36, fist: .15, hip: [.12, -.04, .01], ball: [.01, -.09, .19], clav: RIG.clav.map(v => v * 1.35), upper: RIG.upper.map(v => v * 1.35), spine0: RIG.spine0.map(v => v * 1.3), spine1: RIG.spine1.map(v => v * 1.3), spine2: RIG.spine2.map(v => v * 1.3) };
let seed = 7; const roll = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
const rigOf = r => [r.h, r.ankle, ...r.ball, ...r.hip, r.thigh, r.calf, ...r.spine0, ...r.spine1, ...r.spine2, ...r.clav, ...r.upper, r.arm, r.fore, r.fist].join(' ');
const body = b => { const q = []; for (const n of BONES) q.push(...b[n]); for (const s of 'LR') q.push(...b[s + '_Fingers'][1], ...b[s + '_Thumb'][2]); return q; };
const line = f => [...f.hips, ...body(f.bones), ...f.feet.L.p, ...f.feet.R.p, ...f.hand('L', f.bones), ...f.hand('R', f.bones)].map(v => v.toFixed(9)).join(' ');
for (const rig of [RIG, big]) for (let fight = 0; fight < 34; fight++) {
  const f = new Brute(rig); out.push('new ' + rigOf(rig));
  for (let i = 0; i < 6; i++) {
    const m = names[(fight + i * (1 + fight % 5)) % names.length], M = HULK[m], d = (M.far ? 5 : .9) + roll() * 3, a = roll() * 6.28, tg = [f.hips[0] + Math.sin(a) * d, 0, f.hips[2] + Math.cos(a) * d], none = roll() < .15 || M.own, high = roll() < .5 ? 0 : .8 + roll() * .8;
    f.begin(m, none ? null : tg, a, high); out.push(['move', names.indexOf(m), none ? 0 : 1, tg[0], tg[2], a, high].join(' '));
    const end = roll() < .3 ? M.len + .3 : M.free;
    while (f.t < end && !(f.done && f.t > M.len + .2)) { const dt = 1 / (30 + roll() * 110); f.step(dt); out.push('step ' + [dt, +f.landed, +f.done].join(' ') + ' ' + line(f)); }
  }
}
// somebody, or a car, in his hands
for (const rig of [RIG, big]) for (const [m, foe] of [['thrash', [.1, 1.9]], ['squeeze', [-.1, 1.8]], ['hurl', [0, 1.8]], ['hurl', [0, 2.7, 'car']]]) {
  const g = new Hulk({ foes: [foe], script: [[m, 0, .2]] }, rig, 1, RIG), f = g.f; let on = false;
  const held = g.held; g.held = function (dt) { const p = this.foes[0], r = this.grip, M = f.move;
    if (r && M && !on) { on = true; const y = this.took; out.push('new ' + rigOf(rig), 'theirs ' + rigOf(RIG), ['move', names.indexOf(m), 1, y[0], y[1], y[2], y[3]].join(' '), ['grip', names.indexOf(m), p instanceof Car ? 1 : 0].join(' ')); }
    if (on) { const q = p instanceof Rag ? p : p instanceof Car ? null : new Rag(p.rig, p.bones, p.pos); out.push(['hold', dt, ...(q ? q.p.flat() : Array(42).fill(0)), ...(p instanceof Car ? [...p.pos, ...p.rot] : [0, 0, 0, 0, 0, 0, 1])].join(' ')); }
    return held.call(this, dt); };
  const begin = f.begin; f.begin = function (n, t, y, h = 0) { f.x = Float64Array.from(new Brute(rig).x); f.v.fill(0); const o = new Brute(rig); for (const k of ['x', 'v', 'hips', 'hv', 'acc', 'feet', 'time', 'soft', 'yaw', 'lags', 'bones', 'wide_']) f[k] = o[k]; g.took = [t[0], t[2], y, h]; return begin.call(this, n, t, y, h); };
  while (f.done || !f.move ? !on : 1) { g.step(1 / 60); if (!on) continue; const p = g.foes[0]; out.push('held ' + line(f)); if (p instanceof Rag) out.push('man ' + [...p.hips, ...p.p.flat()].map(v => v.toFixed(9)).join(' ')); else if (p instanceof Car && f.t < HULK.hurl.off) out.push('car ' + [...p.pos, ...p.rot].map(v => v.toFixed(9)).join(' ')); if (f.done) break; }
}
console.log(out.join('\n'));
