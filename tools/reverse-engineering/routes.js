// Scan reference DLL for {name ptr, native hash} route records -> NAME\tHASH\tRVA
const fs=require('fs'); const {loadPE}=require('./pe.js');
const pe=loadPE('C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll');
const S='C:/Users/caiop/AppData/Local/Temp/claude/s/648846577451/scratchpad/re/';
const strs=new Map(); for(const l of fs.readFileSync(S+'strings.tsv','utf8').split('\n')){const t=l.indexOf('\t'); if(t>0) strs.set(BigInt('0x'+l.slice(0,t)), l.slice(t+1));}
const nat=new Set(); for(const l of fs.readFileSync(S+'natives.tsv','utf8').split('\n')){const h=l.split('\t')[0]; if(h) nat.add(BigInt('0x'+h));}
const out=new Map();
for(const nm of [".data",".rdata"]){ const s=pe.sec(nm); if(!s) continue; s.va=Number(pe.imageBase)+s.rva;
  const o=s.raw, n=s.rawsize;
  for(let i=0;i+16<=n;i+=8){ const p=pe.buf.readBigUInt64LE(o+i); const name=strs.get(p); if(!name||!/^[A-Z][A-Z0-9_]{3,}$/.test(name)) continue;
    for(const d of [8,-8,16]){ if(i+d<0||i+d+8>n) continue; const h=pe.buf.readBigUInt64LE(o+i+d); if(nat.has(h)){ const k=name+'\t'+h.toString(16); if(!out.has(k)) out.set(k,(s.va+i).toString(16)); break; } } } }
for(const [k,v] of [...out].sort()) console.log(k+'\t'+v);
