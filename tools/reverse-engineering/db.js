// usage: node db.js <va hex> <len> -> qwords from reference dll
const {loadPE}=require('./pe.js');
const pe=loadPE('C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll');
const va=parseInt(process.argv[2],16), n=parseInt(process.argv[3]||'64');
const o=pe.vaToOff(va);
for(let i=0;i<n;i+=8){ const q=pe.buf.readBigUInt64LE(o+i); console.log((va+i).toString(16), q.toString(16).padStart(16,'0')); }
