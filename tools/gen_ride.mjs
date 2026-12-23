// Writes src/rride_moves.inc from a Riptide Motion version's ride.js: the moves on a plane, the same as in the desktop app:
//   node tools/gen_ride.mjs <builds/N> <N> > src/rride_moves.inc
import { pathToFileURL } from 'node:url';
const [, , dir, id] = process.argv, at = f => pathToFileURL(dir + '/' + f);
const R = await import(at('ride.js')), { NAMES } = await import(at('motion.js'));
const n = v => String(+(v ?? 0).toFixed(6)), pose = p => '{' + NAMES.map(j => n(p[j])).join(', ') + '}', names = Object.keys(R.RIDES);
const out = [`// Made by tools/gen_ride.mjs from Riptide Motion version ${id}. Don't edit: change the app's version and run it again.`,
  `enum RideId { ${names.map(m => 'r_' + m).join(', ')}, kRides };`, 'enum SpotId { sp_cross, sp_hammer, sp_swing, sp_both, kSpots };',
  ...['HANG', 'REACH', 'COIL', 'TUCK', 'OPEN', 'TOP', 'TRAIL'].map(p => `const double k${p[0] + p.slice(1).toLowerCase()}[rflight::kJoints] = ${pose(R[p])};`),
  `const bool kTrails[rflight::kJoints] = {${NAMES.map(j => j in R.TRAIL).join(', ')}};  // the joints a leg in the wind has its own idea about`];
const table = [];
for (const m of names) {
  const M = R.RIDES[m], off = ['L_Hand', 'R_Hand', 'L_Foot', 'R_Foot'].map(g => { const o = M.off[g] || [-1, -1]; return `{${o.map(n).join(', ')}}`; });
  out.push(`const Key kRideKeys_${m}[] = {`, ...M.keys.map(([t, p]) => `    {${n(t)}, ${pose(p)}},`), '};');
  out.push(`const double kRideHips_${m}[][6] = {${M.hips.map(h => '{' + h.map(n).join(', ') + '}').join(', ')}};`);
  table.push(`    {"${m}", ${n(M.lead || .1)}, ${[M.hit, M.free, M.len, M.kick, M.up].map(n).join(', ')}, ${(M.on.includes('L') ? 1 : 0) + (M.on.includes('R') ? 2 : 0)}, sp_${M.spot}, {${off.join(', ')}}, kRideKeys_${m}, ${M.keys.length}, kRideHips_${m}, ${M.hips.length}},`);
}
out.push('const RideMove kRide[kRides] = {', ...table, '};');
console.log(out.join('\n'));
