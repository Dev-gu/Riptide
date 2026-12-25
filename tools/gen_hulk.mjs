// Writes src/rhulk_moves.inc from a Riptide Motion version's hulk.js, so the game holds the very same moves as the
// desktop app:  node tools/gen_hulk.mjs <builds/N> <N> > src/rhulk_moves.inc
import { pathToFileURL } from 'node:url';
const [, , dir, id] = process.argv, at = f => pathToFileURL(dir + '/' + f);
const { HULK, HANDS, HURT, LEAP, Brute } = await import(at('hulk.js')), { NAMES } = await import(at('motion.js'));
const n = v => String(+(v ?? 0).toFixed(9)), side = f => f === 'L' ? 0 : 1, list = a => '{' + a.map(n).join(', ') + '}', names = Object.keys(HULK), P = Brute.prototype;
const out = [`// Made by tools/gen_hulk.mjs from Riptide Motion version ${id}. Don't edit: change the app's version and run it again.`,
  `enum HulkMove { ${names.map(m => 'h_' + m).join(', ')}, kHulkMoves };`,
  `const double kHulkSpring[rflight::kJoints][3] = {${P.spring.map(list).join(', ')}};  // Hz, damping, how late (s)`,
  `const double kHunch[rflight::kJoints] = {${NAMES.map(j => n(P.stand[j])).join(', ')}};`];
const table = [];
for (const m of names) {
  const M = HULK[m];
  out.push(`const Key kKeys_${m}[] = {`, ...M.keys.map(([t, p]) => `    {${n(t)}, {${NAMES.map(j => n(p[j])).join(', ')}}},`), '};');
  out.push(`const HipAt kHips_${m}[] = {${M.hips.map(([t, x, y, z]) => `{${n(t)}, ${n(x)}, ${n(y)}, ${n(z)}, ${z === null}}`).join(', ')}};`);
  const steps = M.feet.map((s, i) => {
    if (s.path) out.push(`const PathAt kPath_${m}_${i}[] = {${s.path.map(q => q[1] === null ? `{${n(q[0])}, 0, 0, 0, 0, true}` : `{${q.map(n).join(', ')}, false}`).join(', ')}};`);
    const [a, b] = s.path ? [s.path[0][0], s.path.at(-1)[0]] : s.t || s.air, kind = s.path ? 'Kick' : s.air ? 'Air' : s.z !== undefined ? 'Step' : s.ahead !== undefined ? 'Ahead' : 'Turn';
    return `{${side(s.f)}, Go::${kind}, ${n(a)}, ${n(b)}, ${n(s.x)}, ${n(s.z ?? s.ahead)}, ${n(s.yaw)}, ${n(s.lift)}, ${n(s.heel)}, ${s.path ? `kPath_${m}_${i}, ${s.path.length}` : 'nullptr, 0'}, ${n(s.glide)}}`; });
  out.push(`const FootGo kFeet_${m}[] = {${steps.join(',\n    ')}};`);
  const on = ['L_Hand', 'R_Hand', 'L_Foot', 'R_Foot'].reduce((v, k, i) => v | (M.on.includes(k) ? 1 << i : 0), 0), A = M.arc;
  table.push(`    {"${m}", ${[M.hit, M.soft, M.free, M.len].map(n).join(', ')}, ${on}, ${n(M.at)}, ${n(M.push)}, ${n(M.across)}, ${n(M.up)}, ${list(M.from || [0, 0, 0])}, ${n(M.kick)}, ${n(M.far)}, ${n(M.stretch)}, ${!!M.ground}, ${!!M.palms}, ${!!M.own}, kKeys_${m}, ${M.keys.length}, kHips_${m}, ${M.hips.length}, kFeet_${m}, ${M.feet.length},\n     ${n(M.let)}, ${n(M.into)}, ${n(M.apart)}, ${n(M.both)}, ${!!M.roomy}, ${A ? list([A.t0, A.t1, A.y0, A.z0, A.up, A.on, A.g]) : '{}'}},`);
}
out.push('const MoveInfo kHulk[kHulkMoves] = {', ...table, '};',
  `const Frame kBrute{kHulk, kHunch, kHulkSpring, ${n(P.wide)}, ${n(P.tall)}, ${n(P.heft)}, ${n(P.into)}};`,
  `constexpr int kHands = ${HANDS.length};`, `const int kHandMoves[kHands] = {${HANDS.map(m => 'h_' + m).join(', ')}};  // X, at random and never the same twice`,
  '// what each does to somebody: forward and up (m/s), to his left, and how much harder where it lands', 'struct Hurt { double ahead, up, left, more; };',
  `const Hurt kHurt[kHulkMoves] = {${names.map(m => list(HURT[m] || [0, 0, 0, 0])).join(', ')}};`,
  `constexpr double kLeapUp = ${n(LEAP.up)}, kLeapOn = ${n(LEAP.on)}, kLeapG = ${n(LEAP.g)};`,
  `constexpr double kGrabAt = ${n(HULK.thrash.grab)}, kSlams[3] = ${list(HULK.thrash.slams)}, kDrop = ${n(HULK.thrash.drop)}, kHeadAt = ${n(HULK.squeeze.grab)}, kShut = ${n(HULK.squeeze.shut)}, kOpen = ${n(HULK.squeeze.open)}, kLiftAt = ${n(HULK.hurl.grab)}, kOff = ${n(HULK.hurl.off)};`);
console.log(out.join('\n'));
