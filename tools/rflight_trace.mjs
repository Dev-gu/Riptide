// Flies every move of a Riptide Flight version (its sim.js and motion.js) and a minute of random flying, and writes what
// came out of each frame for tests/rflight_test.cpp:
//   g++ -std=c++17 -O2 tests/rflight_test.cpp -o rflight_test && node tools/rflight_trace.mjs <builds/N folder> | ./rflight_test
import { pathToFileURL } from 'node:url';
import { join } from 'node:path';
const dir = process.argv[2], S = await import(pathToFileURL(join(dir, 'sim.js'))), M = await import(pathToFileURL(join(dir, 'motion.js')));
const out = [], ARMS = ['right', 'left', 'both', 'back'];
const flat = j => { const q = [j.Pelvis, j.Spine0, j.Spine1, j.Spine2, j.Neck0, j.Head]; for (const s of ['L_', 'R_']) { for (const b of ['Clavicle', 'UpperArm', 'Forearm', 'Hand', 'Thigh', 'Calf', 'Foot', 'Toe0']) q.push(j[s + b]); q.push(...j[s + 'Fingers'], ...j[s + 'Thumb']); } return q.flat(); };
const write = () => { process.stdout.write(out.join('\n') + '\n'); out.length = 0; };
function begin(id, air, b, tune) {
  const t = { ...M.TUNE, ...tune }, g = new S.Sim(t); g.reset({ pos: [0, air, 0], ground: !air, boost0: b, vel: b ? [0, 0, 48] : [0, 0, 0] });
  out.push(['move', id, air, b || 0, t.snap, t.loose, t.hover, t.wind, t.lean, ARMS.indexOf(t.boost), t.arms].join(' ')); return g;
}
function step(g, dt, i, floor = 0) {
  g.roof = floor ? () => floor : null; g.step(dt, i);
  out.push(['step', dt, i.f || 0, i.s || 0, i.u || 0, i.boost || 0, i.turn || 0, i.pitch || 0, i.jump ? 1 : 0, i.drop ? 1 : 0, i.land ? 1 : 0, i.face === undefined ? 0 : 1, i.face || 0, floor,
    ...g.pos, ...g.vel, g.yaw, g.fl.lean.tilt, g.fl.lean.bank, g.fl.bob, g.impact + (g.slam ? 1000 : 0), g.ground ? 1 : 0, ...g.fl.x, ...flat(M.solve(g.fl.x))].join(' ')); if (out.length > 200) write();
}
for (const [n, tune] of [{}, { snap: 1.4, loose: 1.7, hover: 2, wind: .4, arms: 1.8, lean: 1.8, boost: 'left' }, { snap: .7, loose: .3, hover: .5, wind: 2, lean: .4, boost: 'back' }].entries())
  for (const m of S.MOVES) { const g = begin(m.id + n, m.air || 0, m.b, tune); for (const s of m.steps) { let k = 0; while (k < s[0] && !(s[3] && g.ground && k > .1)) { step(g, 1 / 60, s[1]); k += 1 / 60; } } }
let seed = 7; const rnd = () => (seed = seed * 16807 % 2147483647) / 2147483647;
const g = begin('random', 0, 0, {}); let i = {}, face = 0;
for (let k = 0; k < 9000; k++) { if (k % 70 === 0) { const b = rnd() < .5 ? Math.ceil(rnd() * 4) : 0; i = { f: rnd() * 2 - 1, s: rnd() * 2 - 1, u: rnd() * 2 - 1, boost: b, pitch: rnd() * 170 - 85, drop: rnd() < .1 ? 1 : 0, land: rnd() < .15 ? 1 : 0, face: face += rnd() * 4 - 2 }; if (g.ground) i = { jump: 1 }; } step(g, 1 / (30 + rnd() * 110), i, Math.max(0, g.pos[1] - 2.4) > 200 ? 200 : 0); }
write();
