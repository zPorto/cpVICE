const {loadPE}=require("./pe.js");const pe=loadPE("C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll");
const b=pe.buf;const off=parseInt(process.argv[2],16), n=parseInt(process.argv[3]||"16");
function str(va){const o=pe.rvaToOff(Number(va)-pe.imageBase);if(o<0)return null;let e=o;while(b[e]&&e-o<200)e++;return b.toString("utf8",o,e)}
for(let i=0;i<n;i++){const o=off+i*8;const q=b.readBigUInt64LE(o);let s="";if(q>0x180000000n&&q<0x182000000n){const t=str(q);if(t!==null)s=JSON.stringify(t)}
console.log((o).toString(16),q.toString(16).padStart(16,"0"),b.readFloatLE(o).toFixed(2),b.readFloatLE(o+4).toFixed(2),s)}
