// Writes src/rfight_moves.inc from a Riptide Motion version's fight.js, so the game holds the very same moves as the
// desktop app:  node tools/gen_fight.mjs <builds/N> <N> > src/rfight_moves.inc
import { pathToFileURL } from 'node:url';
const [, , dir, id] = process.argv, at = f => pathToFileURL(dir + '/' + f);
const { MOVES, SPRING, RIG } = await import(at('fight.js')), { NAMES } = await import(at('motion.js'));
const n = v => String(+(v ?? 0).toFixed(6)), side = f => f === 'L' ? 0 : 1, list = a => '{' + a.map(n).join(', ') + '}', names = Object.keys(MOVES);
const out = [`// Made by tools/gen_fight.mjs from Riptide Motion version ${id}. Don't edit: change the app's version and run it again.`,
  `enum MoveId { ${names.map(m => 'm_' + m).join(', ')}, kMoves };`,
  `const double kFightSpring[rflight::kJoints][3] = {${SPRING.map(list).join(', ')}};  // Hz, damping, how late (s)`,
  `const Rig kStandIn = {${n(RIG.h)}, ${n(RIG.ankle)}, ${list(RIG.ball)}, ${list(RIG.hip)}, ${n(RIG.thigh)}, ${n(RIG.calf)}, ${list(RIG.spine0)}, ${list(RIG.spine1)}, ${list(RIG.spine2)}, ${list(RIG.clav)}, ${list(RIG.upper)}, ${n(RIG.arm)}, ${n(RIG.fore)}, ${n(RIG.fist)}};`];
const table = [];
for (const m of names) {
  const M = MOVES[m], paths = [];
  out.push(`const Key kKeys_${m}[] = {`, ...M.keys.map(([t, p]) => `    {${n(t)}, {${NAMES.map(j => n(p[j])).join(', ')}}},`), '};');
  out.push(`const HipAt kHips_${m}[] = {${M.hips.map(([t, x, y, z]) => `{${n(t)}, ${n(x)}, ${n(y)}, ${n(z)}, ${z === null}}`).join(', ')}};`);
  const steps = M.feet.map((s, i) => {
    if (s.path) { out.push(`const PathAt kPath_${m}_${i}[] = {${s.path.map(q => q[1] === null ? `{${n(q[0])}, 0, 0, 0, 0, true}` : `{${q.map(n).join(', ')}, false}`).join(', ')}};`); paths.push(i); }
    const [a, b] = s.path ? [s.path[0][0], s.path.at(-1)[0]] : s.t || s.air, kind = s.path ? 'Kick' : s.air ? 'Air' : s.z !== undefined ? 'Step' : s.ahead !== undefined ? 'Ahead' : 'Turn';
    return `{${side(s.f)}, Go::${kind}, ${n(a)}, ${n(b)}, ${n(s.x)}, ${n(s.z ?? s.ahead)}, ${n(s.yaw)}, ${n(s.lift)}, ${n(s.heel)}, ${s.path ? `kPath_${m}_${i}, ${s.path.length}` : 'nullptr, 0'}}`; });
  out.push(`const FootGo kFeet_${m}[] = {${steps.join(',\n    ')}};`);
  const on = ['L_Hand', 'R_Hand', 'L_Foot', 'R_Foot'].reduce((v, k, i) => v | (M.on.includes(k) ? 1 << i : 0), 0);
  table.push(`    {"${m}", ${[M.hit, M.soft, M.free, M.len].map(n).join(', ')}, ${on}, ${n(M.at)}, ${n(M.push)}, ${n(M.across)}, ${n(M.up)}, ${list(M.from || [0, 0, 0])}, ${n(M.kick)}, ${n(M.far)}, ${n(M.stretch)}, ${!!M.ground}, ${!!M.palms}, ${!!M.own}, kKeys_${m}, ${M.keys.length}, kHips_${m}, ${M.hips.length}, kFeet_${m}, ${M.feet.length}},`);
}
out.push('const MoveInfo kMove[kMoves] = {', ...table, '};');
// the app's fights: who stands where, and which move goes at whom
const { FIGHTS, THROW } = await import(at('fights.js'));
out.push('struct FoeAt { double x, z; bool car; double yaw; };', 'struct Turn { int move, foe; double wait; };',
  'struct Scene { const char *id, *name, *note; bool wide, mix; double lead; FoeAt foes[8]; int nFoes; Turn script[4]; int nScript; };',
  `constexpr int kScenes = ${FIGHTS.length};`, 'const Scene kScene[kScenes] = {',
  ...FIGHTS.map(f => `    {"${f.id}", "${f.name}", "${f.note}", ${f.shot === 'wide'}, ${!!f.mix}, ${n(f.lead)}, {${f.foes.map(([x, z, c, y]) => `{${n(x)}, ${n(z)}, ${!!c}, ${n(y)}}`).join(', ')}}, ${f.foes.length}, {${(f.script || []).map(([m, i, w]) => `{m_${m}, ${i}, ${n(w)}}`).join(', ') || '{0, 0, 0.7}'}}, ${(f.script || []).length}},`), '};',
  '// what a blow does to a person: forward and up (m/s), how they turn over (rad/s)', 'struct Throw { double ahead, up, over; };',
  `const Throw kThrow[kMoves] = {${names.map(m => list((THROW[m.replace(/[LR]$/, '')] || [13, 5.5, 4.5]).slice(0, 3))).join(', ')}};`);
console.log(out.join('\n'));
