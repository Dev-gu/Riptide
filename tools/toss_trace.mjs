// Plays the app's moves in the air (toss.js, acts.js, nabs.js, tosses.js, blows.js) and writes down every body, for
// tests/rtoss_test.cpp to compare the game's with:
//   node tools/toss_trace.mjs <builds/N> | rtoss_test
import { pathToFileURL } from 'node:url';
const at = f => pathToFileURL(process.argv[2] + '/' + f), { Toss, TOSS_LIST, tails } = await import(at('tosses.js')), { Nab, NAB_LIST } = await import(at('nabs.js')), { Blow, BLOW_LIST } = await import(at('blows.js')), { Hoist, LIFT_LIST } = await import(at('lifts.js')), { PLANES, rayOf } = await import(at('planes.js')), { Rag } = await import(at('rag.js')), { RIG } = await import(at('fight.js')), { BONES, Q, V } = await import(at('motion.js'));
const real = { ...RIG, h: 1.01, ankle: .097, thigh: .447, calf: .431, arm: .291, fore: .262, fist: .104, hip: [.09, -.03, .01], ball: [.01, -.075, .15] }, out = [], put = (...v) => out.push(v.join(' ')), sub = (a, b) => a.map((v, i) => v - b[i]);
const body = b => { const q = []; for (const n of BONES) q.push(...b[n]); for (const s of 'LR') for (let i = 0; i < 3; i++) q.push(...b[s + '_Fingers'][i], ...b[s + '_Thumb'][i]); return q; };
const planes = [...new Set([...TOSS_LIST.map(m => m.toss.plane), ...LIFT_LIST.map(m => m.lift.plane)])]; for (const n of planes) { const { pos, idx } = PLANES[n].mesh; put('plane', idx.length / 3); for (let i = 0; i < idx.length; i += 3) put(...[0, 1, 2].flatMap(j => pos.slice(idx[i + j] * 3, idx[i + j] * 3 + 3))); }
const box = m => { const lo = [99, 99, 99], hi = [-99, -99, -99]; m.pos.forEach((v, i) => { lo[i % 3] = Math.min(lo[i % 3], v); hi[i % 3] = Math.max(hi[i % 3], v); }); return [...lo, ...hi]; };
for (const r of [RIG, real]) {
  put('rig', r.h, r.ankle, ...r.ball, ...r.hip, r.thigh, r.calf, ...r.spine0, ...r.spine1, ...r.spine2, ...r.clav, ...r.upper, r.arm, r.fore, r.fist);
  for (const m of TOSS_LIST) {
    const T = tails(m.toss.plane, r); put('tail', planes.indexOf(m.toss.plane), ...box(PLANES[m.toss.plane].mesh), ...['L', 'R'].flatMap(s => [...T[s].p, ...T[s].q, ...T[s].curl]), ...T.o, T.near, T.room, T.apart, T.how === 'under' ? 1 : 0);
    const g = new Toss(m, r), w = g.sw, take = w.take; let on = false; w.take = function (o, f) { on = true; put('take', ...f.hips, ...f.speed, ...f.root, ...f.x, ...f.v); return take.call(this, o, f); };
    const step = w.step; let said; w.step = function (dt, e) { const it = g.it; said = [dt, ...it.plane.pos, ...it.q, ...it.plane.vel, g.go ? 1 : 0, w.face || 0, w.aim ? w.aim.yaw : 0, w.aim ? w.aim.up : 0, ...(g.goAt || [0, 0, 0]), w.flat, g.up || 0]; const was = w.phase; if (was === 'hold' || was === 'dig') void 0; return step.call(this, dt, e); };
    const spin = w.spin; let spun = 0; w.spin = function () { spun = 1; return spin.call(this); };
    while (!g.after && g.t < 25) { spun = 0; said = null; g.step(); if (!said) { if (g.phase === 'swing') put('first', ...g.it.plane.pos, ...g.it.q, ...w.hips, ...body(w.bones)); continue; } const gone = w.phase === 'gone'; put('tow', spun, ...said, w.events.reduce((a, e) => a | { caught: 1, held: 2, swing: 4, thrown: 8 }[e], 0), gone ? 0 : 1, ...(gone ? [0, 0, 0, 0, 0, 0, 0] : [...g.it.plane.pos, ...g.it.q]), ...w.hips, ...body(w.bones)); }
  }
  for (const m of BLOW_LIST) {
    const g = new Blow(m, r), a = g.act, begin = a.begin; a.begin = function (d, f) { put('act', m.blow.how === 'ram' ? 2 : 3, ...f.hips, ...f.speed, ...f.root, ...f.x, ...f.v); return begin.call(this, d, f); };
    const st = a.step; let stepped = 0; a.step = function (dt) { stepped = 1; return st.call(this, dt); }; const build = a.build; a.build = function (h, dt) { const b = build.call(this, h, dt); put('blow', stepped, dt, a.yaw, ...a.hips, ...body(b)); return b; }; while (g.phase !== 'end' && g.t < 25) g.step();
  }
  for (const m of LIFT_LIST) {
    const g = new Hoist(m, r), w = g.lf, A = g.at, E = { land: 1, grab: 2, heave: 4, caught: 8, up: 16, held: 32, hurl: 64, thrown: 128 }, hands = (o, more) => ['L', 'R'].flatMap(s => [...o[s].p, ...o[s].q, ...o[s].curl]).concat(more);
    put('lift', planes.indexOf(m.lift.plane), ...box(PLANES[m.lift.plane].mesh), g.side, ...hands(A.top, [...A.top.o, A.wide, A.under]), ...(A.low ? hands(A.low, [A.low.y]) : []));
    const take = w.take; w.take = function (o, p, q, f) { put('up', { car: 0, under: 1, air: 2 }[o.how], o.base, ...p, ...q, ...f.hips, ...f.speed, ...f.root, ...f.x, ...f.v); return take.call(this, o, p, q, f); };
    const toss = w.toss; let shot = null; w.toss = function (a, b) { shot = [a, b]; return toss.call(this, a, b); }; const step = w.step; let said = null; w.step = function (dt, e) { said = [shot ? 1 : 0, ...(shot || [0, 0]), dt, ...(e.at || [0, 0, 0]), ...(e.turn || [0, 0, 0, 1]), ...(e.speed || [0, 0, 0]), ...(e.drive || [0, 0, 0]), e.floor === null || e.floor === undefined ? 0 : 1, e.floor || 0, e.face === undefined ? 0 : 1, e.face || 0]; shot = null; return step.call(this, dt, e); };
    const build = w.build; w.build = function (dt, e) { const b = build.call(this, dt, e); put('hoist', said ? 1 : 0, ...(said || [0, 0, 0, dt, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]), dt, e.floor || 0, said ? w.events.reduce((a, x) => a | E[x], 0) : 0, ...w.p, ...w.q, ...w.hips, ...body(b)); said = null; return b; }; while (!g.over && g.t < 25) g.step();
  }
  for (const m of NAB_LIST) {
    const g = new Nab(m, r), a = g.act, begin = a.begin, o = g.origin; let on = false; a.begin = function (d, f) { on = true; put('nab', ['swat', 'feet', 'tear', 'spike'].indexOf(m.nab.how), g.t, ...f.hips, ...f.speed, ...f.root, ...f.x, ...f.v); return begin.call(this, d, f); };
    // what the game says about them until they are limp
    let was = null; const limp = g.limp; g.limp = function (v) { if (!(g.man instanceof Rag)) was = [...sub(g.man.pos, o), ...body(g.man.bones)]; return limp.call(this, v); };
    const spin = g.sw?.spin; void spin; let first = true;
    while (!g.after && g.t < 25) {
      const flying = g.phase === 'fly', wasPhase = g.phase; was = null; g.step(); if (!on) continue; if (g.after) break; const w = g.sw, gone = w?.phase === 'gone', R = g.man instanceof Rag;
      const go = g.go && wasPhase === 'swing' ? 1 : 0, spins = w && w.phase === 'wind' && w.t <= 1 / 60 + 1e-9 && !g.go ? 1 : 0, ank = g.ank0 || [[0, 0, 0], [0, 0, 0]];
      put('step', flying ? 1 : 0, spins, go, w?.face || 0, w?.aim ? w.aim.yaw : 0, w?.aim ? w.aim.up : 0, ...(g.goAt || [0, 0, 0]), ...sub(g.sh0 || o, o), ...sub(ank[0], o), ...sub(ank[1], o), ...(g.wr0 || [o, o]).flatMap(p => sub(p, o)), was ? 1 : 0, ...(was || []));
      put('is', ...sub(g.hips, o), ...body(g.bones), R ? 1 : 0, ...(R ? [...g.man.p.flatMap(p => sub(p, o)), ...sub(g.man.hips, o), ...body(g.man.bones), ...g.man.p.flatMap(p => sub(p, o)), ...g.man.v.flat()] : []));
    }
  }
}
process.stdout.write(out.join('\n') + '\n');
