// Minimal PE64 parser + helpers for RE work.
const fs = require('fs');

function loadPE(path) {
  const buf = fs.readFileSync(path);
  const e_lfanew = buf.readUInt32LE(0x3c);
  const nt = e_lfanew;
  const fileHdr = nt + 4;
  const nsec = buf.readUInt16LE(fileHdr + 2);
  const optSize = buf.readUInt16LE(fileHdr + 16);
  const opt = fileHdr + 20;
  const imageBase = buf.readBigUInt64LE(opt + 24);
  const dirs = [];
  for (let i = 0; i < 16; i++) dirs.push({ rva: buf.readUInt32LE(opt + 112 + i * 8), size: buf.readUInt32LE(opt + 116 + i * 8) });
  const secs = [];
  let sh = opt + optSize;
  for (let i = 0; i < nsec; i++, sh += 40) {
    secs.push({
      name: buf.toString('latin1', sh, sh + 8).replace(/\0.*$/, ''),
      vsize: buf.readUInt32LE(sh + 8), rva: buf.readUInt32LE(sh + 12),
      rawsize: buf.readUInt32LE(sh + 16), raw: buf.readUInt32LE(sh + 20),
    });
  }
  const pe = { buf, imageBase: Number(imageBase), secs, dirs };
  pe.rvaToOff = (rva) => {
    for (const s of secs) if (rva >= s.rva && rva < s.rva + Math.max(s.vsize, s.rawsize)) {
      const o = rva - s.rva; if (o >= s.rawsize) return -1; return s.raw + o;
    }
    return -1;
  };
  pe.vaToOff = (va) => pe.rvaToOff(va - pe.imageBase);
  pe.offToRva = (off) => { for (const s of secs) if (off >= s.raw && off < s.raw + s.rawsize) return s.rva + off - s.raw; return -1; };
  pe.sec = (name) => secs.find((s) => s.name === name);
  pe.secOf = (rva) => secs.find((s) => rva >= s.rva && rva < s.rva + Math.max(s.vsize, s.rawsize));
  pe.cstr = (va, max = 4096) => {
    const off = pe.vaToOff(va); if (off < 0) return null;
    let e = off; while (e < buf.length && buf[e] !== 0 && e - off < max) e++;
    return buf.toString('utf8', off, e);
  };
  pe.u64 = (va) => { const o = pe.vaToOff(va); return o < 0 ? null : Number(buf.readBigUInt64LE(o)); };
  pe.u32 = (va) => { const o = pe.vaToOff(va); return o < 0 ? null : buf.readUInt32LE(o); };
  // .pdata functions
  pe.functions = () => {
    const d = dirs[3]; const out = [];
    const off = pe.rvaToOff(d.rva);
    for (let i = 0; i < d.size / 12; i++) {
      const b = buf.readUInt32LE(off + i * 12), e = buf.readUInt32LE(off + i * 12 + 4);
      out.push([b, e]);
    }
    return out;
  };
  return pe;
}

// Extract printable UTF-8 strings (min len) from a section; returns Map va->string
function utf8Strings(pe, secName, minLen = 4) {
  const s = pe.sec(secName); const buf = pe.buf; const out = new Map();
  let i = s.raw; const end = s.raw + s.rawsize;
  while (i < end) {
    // string must start at a position preceded by 0 (or section start)
    if (buf[i] !== 0 && (i === s.raw || buf[i - 1] === 0)) {
      let j = i; let ok = true;
      while (j < end && buf[j] !== 0) {
        const c = buf[j];
        if (c < 0x20 && c !== 9 && c !== 10 && c !== 13) { ok = false; break; }
        j++;
      }
      if (ok && j - i >= minLen) {
        const str = buf.toString('utf8', i, j);
        if (!str.includes('�')) out.set(pe.imageBase + s.rva + (i - s.raw), str);
      }
      i = j + 1;
    } else i++;
  }
  return out;
}

module.exports = { loadPE, utf8Strings };
