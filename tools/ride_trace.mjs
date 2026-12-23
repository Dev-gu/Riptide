// Rides the app's planes through its ride.js and writes down every body, for tests/rride_test.cpp to compare the game's with:
//   node tools/ride_trace.mjs <builds/N> | rride_test
import { pathToFileURL } from 'node:url';
const at = f => pathToFileURL(process.argv[2] + '/' + f), { Rider, RIDES, holds } = await import(at('ride.js')), { Ride, RIDE_LIST } = await import(at('rides.js')), { PLANES, rayOf } = await import(at('planes.js')), { RIG } = await import(at('fight.js')), { BONES, NAMES } = await import(at('motion.js'));
const names = Object.keys(RIDES), real = { ...RIG, h: 1.01, ankle: .097, thigh: .447, calf: .431, arm: .291, fore: .262, fist: .104, hip: [.09, -.03, .01], ball: [.01, -.075, .15] };
const out = [], put = (...v) => out.push(v.join(' ')); // every digit: a step more or less at the edge of a grip would show
const rigged = r => put('rig', r.h, r.ankle, ...r.ball, ...r.hip, r.thigh, r.calf, ...r.spine0, ...r.spine1, ...r.spine2, ...r.clav, ...r.upper, r.arm, r.fore, r.fist);
const planes = Object.keys(PLANES); for (const n of planes) { const { pos, idx } = PLANES[n].mesh; put('plane', idx.length / 3); for (let i = 0; i < idx.length; i += 3) put(...[0, 1, 2].flatMap(j => pos.slice(idx[i + j] * 3, idx[i + j] * 3 + 3))); }
for (const rig of [RIG, real]) {
  rigged(rig); const k = rig.h / .95;
  for (const n of planes) for (const side of [1, -1]) { const h = holds(rayOf(PLANES[n].mesh), PLANES[n].eye, side, k, PLANES[n].top); put('holds', planes.indexOf(n), ...PLANES[n].eye, side, k, PLANES[n].top ? 1 : 0, ...h.o, ...h.x, ...h.y, ...h.z, ...h.rest, h.big ? 1 : 0, ...['L', 'R'].flatMap(s => [...h.hand[s].p, ...h.hand[s].n, ...h.foot[s].p, ...h.foot[s].n, ...h.foot[s].t, h.foot[s].lift]), ...['cross', 'hammer', 'swing', 'both'].flatMap(w => [...h.hit[w].p, ...h.hit[w].n]), ...h.eye.p); }
  for (const m of RIDE_LIST) {
    // every call the ride makes to its rider, written down as it goes by
    const R = Rider.prototype, was = {}; for (const f of ['grab', 'strike', 'lasers', 'explode', 'leap', 'step']) was[f] = R[f];
    R.grab = function (h, s) { put('grab', planes.indexOf(m.ride.plane), m.ride.side || 1, ...s.hips, ...s.speed, ...s.root, ...s.x, ...(s.v || new Array(NAMES.length).fill(0))); was.grab.call(this, h, s); };
    let inside = 0; R.strike = function (n) { if (!inside) put('strike', names.indexOf(n)); return was.strike.call(this, n); }; R.lasers = function (on) { put('lasers', on ? 1 : 0); was.lasers.call(this, on); }; R.explode = function () { put('explode'); was.explode.call(this); }; R.leap = function () { put('leap'); was.leap.call(this); };
    R.step = function (dt, e = {}) {
      inside = 1; was.step.call(this, dt, e); inside = 0; const b = this.bones, q = [...this.hips, this.miss, this.gap || 0]; for (const n of BONES) q.push(...b[n]); for (const s of 'LR') q.push(...b[s + '_Fingers'][1], ...b[s + '_Thumb'][2]);
      put('step', dt, ...(e.acc || [0, 0, 0]), e.wind || 0, e.aim ? 1 : 0, ...(e.aim || [0, 0, 0]), ['caught', 'step', 'hit', 'off'].reduce((a, n, i) => a + (this.events.includes(n) ? 1 << i : 0), 0), ...q);
    };
    const g = new Ride(m, rig); put('ride', m.id); while (g.t < 30 && !g.over) g.step(); Object.assign(R, was);
  }
}
process.stdout.write(out.join('\n') + '\n');
