// scan file range for records: 3 string ptrs followed by 3 plausible floats
const {loadPE}=require("./pe.js");const pe=loadPE("C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll");
const b=pe.buf;const a=parseInt(process.argv[2],16),z=parseInt(process.argv[3],16);
function str(va){const o=pe.rvaToOff(Number(va)-pe.imageBase);if(o<0)return null;let e=o;while(b[e]&&e-o<200)e++;return b.toString("utf8",o,e)}
function isp(q){return q>0x180000000n&&q<0x182000000n&&str(q)!==null}
const pf=(f)=>Number.isFinite(f)&&Math.abs(f)<12000;
const out=[];for(let o=a;o<z;o+=8){const p=[0,8,16].map(k=>b.readBigUInt64LE(o+k));if(!p.every(isp))continue;const x=b.readFloatLE(o+24),y=b.readFloatLE(o+28),zz=b.readFloatLE(o+32);if(!(pf(x)&&pf(y)&&pf(zz))||(x==0&&y==0))continue;
out.push([o.toString(16),str(p[0]),str(p[1]),str(p[2]),x.toFixed(2),y.toFixed(2),zz.toFixed(2)].join("\t"));o+=32;}
require("fs").writeFileSync(process.argv[4],out.join("\n")+"\n");console.log(out.length);
