// Extract the menu catalog from funcs.txt: sequences of (id, strings...) in registration functions.
const fs = require('fs');
const [, , funcsPath, out] = process.argv;
const lines = fs.readFileSync(funcsPath, 'utf8').split('\n');
const idRe = /^[a-z][a-z0-9_]*(\.[a-z0-9_]+)+$/;
const items = []; let cur = null; let fn = '';
const seen = new Set();
for (const l of lines) {
  if (l.startsWith('FUNC ')) { fn = l.slice(5); cur = null; continue; }
  const m = /^\s+([0-9a-f]+) str [0-9a-f]+ "(.*)"$/.exec(l);
  if (!m) continue;
  const s = m[2];
  if (idRe.test(s) && s.length < 48) {
    cur = { id: s, fn, strs: [] }; items.push(cur); continue;
  }
  if (cur && cur.strs.length < 8) cur.strs.push(s);
}
// keep only ids that have at least one label-ish string; dedupe by id keeping richest
const best = new Map();
for (const it of items) {
  const label = it.strs.find((s) => /^[A-Z0-9][^\[%]{1,40}$/.test(s) && !idRe.test(s));
  const desc = it.strs.filter((s) => s.length > 40 && !s.startsWith('[GTA6]')).sort((a, b) => b.length - a.length)[0];
  if (!label && !desc) continue;
  const score = (label ? 1 : 0) + (desc ? 2 : 0);
  const prev = best.get(it.id);
  if (!prev || score > prev.score) best.set(it.id, { ...it, label, desc, score });
}
const rows = [...best.values()].sort((a, b) => a.id.localeCompare(b.id));
fs.writeFileSync(out, rows.map((r) => [r.id, r.fn, r.label || '', (r.desc || '').slice(0, 400), r.strs.filter((s) => s !== r.label && s !== r.desc && s.length <= 40).join(' | ')].join('\t')).join('\n'));
console.log('ids', rows.length);
