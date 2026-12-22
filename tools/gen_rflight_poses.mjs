// Writes src/rflight_poses.inc from a Riptide Flight version's motion.js, so the game holds the very same poses as the
// desktop app:  node tools/gen_rflight_poses.mjs <builds/N/motion.js> <N> > src/rflight_poses.inc
import { pathToFileURL } from 'node:url';
const [, , file, id] = process.argv, m = await import(pathToFileURL(file));
const joints = m.NAMES, poses = Object.keys(m.POSES), n = v => String(+v.toFixed(6));
const out = [`// Made by tools/gen_rflight_poses.mjs from Riptide Flight version ${id}. Don't edit: change the app's version and run it again.`,
  `constexpr const char* kBuild = "${id}";`, `constexpr int kJoints = ${joints.length}, kPoses = ${poses.length};`,
  `enum Joint { ${joints.map(j => 'j_' + j).join(', ')} };`, `enum PoseIx { ${poses.map(p => 'p_' + p).join(', ')} };`,
  `const char* const kPoseName[kPoses] = {${poses.map(p => `"${p}"`).join(', ')}};`,
  `const double kSpring[kJoints][2] = {${joints.map(j => `{${m.JOINTS[j].map(n).join(', ')}}`).join(', ')}};  // Hz, damping`,
  'const double kPose[kPoses][kJoints] = {', ...poses.map(p => `    {${joints.map(j => n(m.POSES[p][j] || 0)).join(', ')}},  // ${p}`), '};',
  'struct ActStep { double until; int pose; double much, quick; };'];
for (const a in m.ACTS) out.push(`const ActStep kAct_${a}[] = {${m.ACTS[a].map(([t, p, k, q]) => `{${n(t)}, ${p ? 'p_' + p : -1}, ${n(k)}, ${n(q)}}`).join(', ')}};`);
console.log(out.join('\n'));
