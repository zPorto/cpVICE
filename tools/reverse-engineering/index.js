// Build cross-reference index for GTA6.dll from objdump intel output.
// Outputs:
//   strings.tsv   va \t text (utf8, escaped newlines)
//   funcs.txt     per-function narrative: string refs, calls, data refs in order
//   xref.tsv      stringVA \t funcVA \t insnVA
const fs = require('fs');
const readline = require('readline');
const { loadPE, utf8Strings } = require('./pe.js');
const [, , dllPath, asmPath, outDir] = process.argv;
const pe = loadPE(dllPath);
const strs = new Map([...utf8Strings(pe, '.rdata', 3), ...utf8Strings(pe, '.data', 3)]);
const esc = (s) => s.replace(/\\/g, '\\\\').replace(/\n/g, '\\n').replace(/\r/g, '\\r').replace(/\t/g, '\\t');
fs.writeFileSync(outDir + '/strings.tsv', [...strs].map(([va, s]) => va.toString(16) + '\t' + esc(s)).join('\n'));

const funcs = pe.functions().map(([b, e]) => [pe.imageBase + b, pe.imageBase + e]);
funcs.sort((a, b) => a[0] - b[0]);
// merge chained unwind entries: keep function starts that aren't inside a previous range is complex; just use starts.
const starts = funcs.map((f) => f[0]);
function funcOf(va) {
  let lo = 0, hi = starts.length - 1, r = -1;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (starts[m] <= va) { r = m; lo = m + 1; } else hi = m - 1; }
  return r < 0 ? 0 : starts[r];
}
const rdata = pe.sec('.rdata'), data = pe.sec('.data'), textS = pe.sec('.text');
const nat = new Set(fs.readFileSync(outDir + '/natives.tsv', 'utf8').trim().split('\n').map((l) => l.split('\t')[0].replace(/^0+/, '')));
const inSec = (va, s) => va >= pe.imageBase + s.rva && va < pe.imageBase + s.rva + s.vsize;

const out = fs.createWriteStream(outDir + '/funcs.txt');
const xref = fs.createWriteStream(outDir + '/xref.tsv');
let curF = -1;
const rl = readline.createInterface({ input: fs.createReadStream(asmPath), crlfDelay: Infinity });
const reAddr = /^\s+([0-9a-f]+):\t(\S+)\s*(.*)$/;
rl.on('line', (line) => {
  const m = reAddr.exec(line); if (!m) return;
  const va = parseInt(m[1], 16); const mn = m[2]; const ops = m[3] || '';
  const f = funcOf(va);
  if (f !== curF) { curF = f; out.write(`\nFUNC ${f.toString(16)}\n`); }
  const mv = /^movabs\s+(\w+),0x([0-9a-f]+)$/.exec(mn + ' ' + ops.trim());
  if (mn === 'movabs') { const h = (/,0x([0-9a-f]+)/.exec(ops) || [])[1]; if (h && nat.has(h)) { out.write(`  ${va.toString(16)} native ${h}\n`); return; } }
  let tgt = null;
  const c = /#\s*0x([0-9a-f]+)/.exec(ops);
  if (c) tgt = parseInt(c[1], 16);
  if ((mn === 'call' || mn === 'jmp') && /^0x[0-9a-f]+$/.test(ops.trim())) {
    const t = parseInt(ops.trim(), 16);
    if (mn === 'call') out.write(`  ${va.toString(16)} call ${t.toString(16)}\n`);
    else if (funcOf(t) !== f) out.write(`  ${va.toString(16)} tail ${t.toString(16)}\n`);
    return;
  }
  if (tgt === null) return;
  if (strs.has(tgt)) {
    const s = strs.get(tgt);
    out.write(`  ${va.toString(16)} str ${tgt.toString(16)} "${esc(s).slice(0, 200)}"\n`);
    xref.write(`${tgt.toString(16)}\t${f.toString(16)}\t${va.toString(16)}\n`);
  } else if (mn === 'lea' && inSec(tgt, textS)) {
    out.write(`  ${va.toString(16)} code ${tgt.toString(16)} | ${ops.replace(/\s*#.*$/, '')}\n`);
  } else if (inSec(tgt, rdata) || inSec(tgt, data)) {
    out.write(`  ${va.toString(16)} ${mn} ${inSec(tgt, data) ? 'data' : 'rdata'} ${tgt.toString(16)} | ${ops.replace(/\s*#.*$/, '')}\n`);
  }
});
rl.on('close', () => { out.end(); xref.end(); console.log('funcs', starts.length, 'strings', strs.size); });
