// Writes src/rtoss_moves.inc from a Riptide Motion version's toss.js and acts.js: what he does to things in the air, the
// same as in the desktop app:
//   node tools/gen_toss.mjs <builds/N> <N> > src/rtoss_moves.inc
import { pathToFileURL } from 'node:url';
const [, , dir, id] = process.argv, at = f => pathToFileURL(dir + '/' + f);
const T = await import(at('toss.js')), A = await import(at('acts.js')), F = await import(at('lift.js')), { DANGLE, BYFEET } = await import(at('nabs.js')), { NAMES } = await import(at('motion.js'));
const n = v => String(+(v ?? 0).toFixed(6)), row = a => '{' + a.map(n).join(', ') + '}', pose = p => row(NAMES.map(j => p[j])), rows = a => '{' + a.map(row).join(', ') + '}';
const out = [`// Made by tools/gen_toss.mjs from Riptide Motion version ${id}. Don't edit: change the app's version and run it again.`];
for (const [k, p] of Object.entries({ Reaching: T.REACHING, Hanging: T.HANGING, Dig: T.DIG, Carry: T.CARRY, Wound: T.WOUND, Round: T.ROUND, Heave: T.HEAVE, LetGo: T.LETGO, Brace: T.BRACE, Coming: A.COMING,
  LComing: F.L_COMING, LGrip: F.L_GRIP, LPull: F.L_PULL, LThrown: F.L_THROWN, LCaught: F.L_CAUGHT, LAtlas: F.L_ATLAS, LStand: F.L_STAND, LHang: F.L_HANG, LTrail: F.L_TRAIL, LCock: F.L_COCK, LHurl: F.L_HURL, LAfter: F.L_AFTER })) out.push(`const double k${k}[rflight::kJoints] = ${pose(p)};`);
for (const [k, x] of Object.entries({ Dangle: DANGLE(), ByFeet: BYFEET() })) out.push(`const double k${k}[rflight::kJoints] = ${row([...x])};`);
const EV = { land: 16, grab: 32, off: 64, hit: 128, drop: 256, toss: 1024 }, table = [], acts = { swat: A.SWAT_, feet: A.FEET_, ram: A.RAM_, hammer: A.HAMMER_, tear: A.TEAR_, spike: A.SPIKE_ };
for (const [m, M] of Object.entries(acts)) {
  out.push(`const Key kActKeys_${m}[] = {`, ...M.keys.map(([t, p]) => `    {${n(t)}, ${pose(p)}},`), '};');
  out.push(`const double kActHips_${m}[][4] = ${rows(M.hips)};`, `const double kActTilt_${m}[][3] = ${rows(M.tilt)};`);
  if (M.turn) out.push(`const double kActTurn_${m}[][2] = ${rows(M.turn)};`);
  out.push(`const ActEvent kActEvents_${m}[] = {${M.events.map(([t, e]) => `{${n(t)}, ${EV[e]}}`).join(', ')}};`);
  if (M.shock) out.push(`const double kActShock_${m}[rflight::kJoints] = ${pose(M.shock)};`);
  const foot = s => M.feet ? `{true, ${M.feet[s].map(n).join(', ')}}` : '{}';
  table.push(`    {"${m}", ${[M.start || 0, M.len, M.free || 9, M.stop || .05, M.turnIn || .3, M.reach || 0].map(n).join(', ')}, kActKeys_${m}, ${M.keys.length}, kActHips_${m}, ${M.hips.length}, kActTilt_${m}, ${M.tilt.length}, ${M.turn ? `kActTurn_${m}, ${M.turn.length}` : 'nullptr, 0'}, kActEvents_${m}, ${M.events.length}, ${M.shock ? 'kActShock_' + m : 'nullptr'}, {${foot('L')}, ${foot('R')}}, ${M.clasp ? `true, ${M.clasp.map(n).join(', ')}` : 'false, 0, 0'}},`);
}
out.push(`const double kSpikeSpot[3] = ${row(A.SPIKE_.spot)};`, `enum ActId { ${Object.keys(acts).map(m => 'a_' + m).join(', ')}, kActs };`, 'const ActMove kAct[kActs] = {', ...table, '};');
console.log(out.join('\n'));
