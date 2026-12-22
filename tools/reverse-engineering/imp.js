const {loadPE}=require("./pe.js");const pe=loadPE("C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll");
const d=pe.dirs[1];let o=pe.rvaToOff(d.rva);const want=process.argv.slice(2).map(x=>parseInt(x,16));
const b=pe.buf;
for(;;o+=20){const ilt=b.readUInt32LE(o),name=b.readUInt32LE(o+12),iat=b.readUInt32LE(o+16);if(!name)break;
 const dn=b.toString("latin1",pe.rvaToOff(name),pe.rvaToOff(name)+40).split("\0")[0];
 let t=pe.rvaToOff(ilt||iat);for(let i=0;;i++,t+=8){const v=b.readBigUInt64LE(t);if(!v)break;const slot=pe.imageBase+iat+i*8;
  if(want.includes(slot)){let nm=(v>>63n)?("ord"+(v&0xffffn)):b.toString("latin1",pe.rvaToOff(Number(v))+2,pe.rvaToOff(Number(v))+60).split("\0")[0];console.log(slot.toString(16),dn,nm);}}}
