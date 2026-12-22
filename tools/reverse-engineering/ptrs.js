// find structures that point at a string VA; print neighbouring fields as floats/ptrs
const fs=require('fs');const b=fs.readFileSync('C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll');
const pe=b.readUInt32LE(0x3c),ns=b.readUInt16LE(pe+6),so=pe+24+b.readUInt16LE(pe+20);const S=[];
for(let i=0;i<ns;i++){const o=so+i*40;S.push({n:b.toString('latin1',o,o+8).replace(/\0.*/,''),v:b.readUInt32LE(o+12),vs:b.readUInt32LE(o+8),raw:b.readUInt32LE(o+20),rs:b.readUInt32LE(o+16)});}
const off2va=o=>{for(const s of S)if(o>=s.raw&&o<s.raw+s.rs)return 0x180000000+s.v+o-s.raw};
const va2off=v=>{const r=v-0x180000000;for(const s of S)if(r>=s.v&&r<s.v+s.rs)return s.raw+r-s.v};
const str=v=>{const o=va2off(v);if(o===undefined)return null;let e=o;while(e<b.length&&b[e]&&e-o<80)e++;const t=b.toString('utf8',o,e);return /^[\x20-\x7e\xa0-\xff]{2,}$/.test(t)?t:null};
module.exports={b,off2va,va2off,str};
if(require.main===module){const t=BigInt('0x'+process.argv[2]);const buf=Buffer.alloc(8);buf.writeBigUInt64LE(t);let i=-1;
 while((i=b.indexOf(buf,i+1))>=0){const va=off2va(i);console.log('ref at',va&&va.toString(16));const st=i-(+process.argv[3]||0);
  for(let k=0;k<(+process.argv[4]||64);k+=4){const f=b.readFloatLE(st+k),u=b.readUInt32LE(st+k);process.stdout.write((k%32==0?'\n'+(k).toString(16).padStart(3)+': ':'')+(Math.abs(f)>0.01&&Math.abs(f)<1e5?f.toFixed(2):'0x'+u.toString(16)).padEnd(12));}
  console.log();}}
