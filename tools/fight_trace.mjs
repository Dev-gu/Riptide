// Fights through the app's fight.js and writes down every body, for tests/rfight_test.cpp to compare the game's with:
//   node tools/fight_trace.mjs <builds/N> | tests/rfight_test
import { pathToFileURL } from 'node:url';
const at = f => pathToFileURL(process.argv[2] + '/' + f), { Fighter, MOVES, RIG } = await import(at('fight.js')), { BONES } = await import(at('motion.js'));
const names = Object.keys(MOVES), out = [], real = { ...RIG, h: 1.01, ankle: .097, thigh: .447, calf: .431, arm: .291, fore: .262, fist: .104, hip: [.09, -.03, .01], ball: [.01, -.075, .15] };
let seed = 7; const roll = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
for (const rig of [RIG, real]) for (let fight = 0; fight < 30; fight++) {
  const f = new Fighter(rig); out.push('new ' + [rig.h, rig.ankle, ...rig.ball, ...rig.hip, rig.thigh, rig.calf, ...rig.spine0, ...rig.spine1, ...rig.spine2, ...rig.clav, ...rig.upper, rig.arm, rig.fore, rig.fist].join(' '));
  for (let i = 0; i < 6; i++) {
    const m = names[(fight + i * (1 + fight % 5)) % names.length], M = MOVES[m], d = (M.far ? 4 : .9) + roll() * 3, a = roll() * 6.28, tg = [f.hips[0] + Math.sin(a) * d, 0, f.hips[2] + Math.cos(a) * d], none = roll() < .15, high = roll() < .5 ? 0 : .8 + roll() * .8, go = [roll() * 4 - 2, roll() * 4 - 2];
    f.begin(m, none ? null : tg, a, high); out.push(['move', names.indexOf(m), none ? 0 : 1, tg[0], tg[2], a, high].join(' '));
    const end = roll() < .3 ? M.len + .3 : M.free;
    while (f.t < end && !(f.done && f.t > M.len + .2)) {
      const dt = 1 / (30 + roll() * 110); let moved = 0; if (!none && fight % 3 === 1) { tg[0] += go[0] * dt; tg[2] += go[1] * dt; f.follow(tg, high); moved = 1; }
      f.feet.L.g = Math.sin(fight) * .06; f.step(dt); const b = f.bones, q = [...f.hips, f.miss]; for (const n of BONES) q.push(...b[n]); for (const s of 'LR') q.push(...b[s + '_Fingers'][1], ...b[s + '_Thumb'][2], ...f.feet[s].p, ...f.hand(s, b));
      out.push('step ' + [dt, moved, tg[0], tg[2], f.feet.L.g, +f.landed, +f.done].join(' ') + ' ' + q.map(v => v.toFixed(9)).join(' '));
    }
  }
}
console.log(out.join('\n'));
