// usage: node rf.js <dll|game> <hexva> [count] [type f|i|q|s]
const {loadPE}=require("./pe.js");
const [,,which,vaS,cntS,t]=process.argv;
const p= which==="game"?"D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe":"C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll";
global.__pe = global.__pe || {};
const pe=loadPE(p); const va=parseInt(vaS,16); const n=parseInt(cntS||"1");
const o=pe.rvaToOff(va-pe.imageBase); const b=pe.buf;
if(t==="s"){let e=o;while(b[e])e++;console.log(b.toString("utf8",o,e));return;}
const out=[];for(let i=0;i<n;i++){ if(t==="i") out.push(b.readInt32LE(o+i*4)); else if(t==="q") out.push(b.readBigUInt64LE(o+i*8).toString(16)); else out.push(+b.readFloatLE(o+i*4).toFixed(4));}
console.log(vaS, out.join(" "));
