// Native-handler classifier, run offline on the game image: finds each native's handler.
// Output: natives.tsv  hashHex \t rva \t errStubRva
const fs = require('fs');
const { loadPE } = require('./pe.js');
const [, , exe, out] = process.argv;
const pe = loadPE(exe);
const buf = pe.buf;
const text = pe.sec('.text');
const lo = text.rva, hi = text.rva + text.vsize;
const rd = (rva) => { const o = pe.rvaToOff(rva); return o < 0 ? -1 : buf[o]; };
function classify(fn, len) {
  const lim = Math.min(len, 0x40);
  if (lim < 12) return null;
  let i = 0;
  for (; i + 0xb < lim; i++) if (rd(fn + i) === 0x83 && rd(fn + i + 1) === 0x79 && rd(fn + i + 2) === 0x10 && rd(fn + i + 3) === 0) break;
  if (i + 0xb >= lim) return null;
  const end = Math.min(i + 0x10, lim);
  let tgt = -1;
  for (let k = i + 4; k + 3 <= end; k++) {
    const c = rd(fn + k);
    if (c === 0x78) { const r = (rd(fn + k + 1) << 24) >> 24; tgt = fn + k + 2 + r; break; }
    if (k + 6 <= lim && c === 0x0f && rd(fn + k + 1) === 0x88) { const o = pe.rvaToOff(fn + k + 2); tgt = fn + k + 6 + buf.readInt32LE(o); break; }
  }
  if (tgt < lo || tgt >= hi) return null;
  for (let d = 0; d < 0x10; d++) {
    if (rd(tgt + d) === 0x48 && rd(tgt + d + 1) >= 0xb8 && rd(tgt + d + 1) <= 0xbf) {
      const o = pe.rvaToOff(tgt + d + 2);
      const h = buf.readBigUInt64LE(o);
      if (h !== 0n) return [h, tgt];
    }
  }
  return null;
}
const funcs = pe.functions();
const rows = []; const seen = new Map();
for (const [b, e] of funcs) {
  const r = classify(b, e - b); if (!r) continue;
  const key = r[0].toString(16);
  if (!seen.has(key)) { seen.set(key, b); rows.push(`${key.padStart(16, '0')}\t${b.toString(16)}\t${r[1].toString(16)}`); }
}
fs.writeFileSync(out, rows.join('\n'));
console.log('pdata funcs', funcs.length, 'natives', rows.length);
