// find extent of {char* name; float x,y,z; u32 0} stride-24 table containing file offset
const {loadPE}=require("./pe.js");const pe=loadPE("C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll");
const b=pe.buf;const off=parseInt(process.argv[2],16);const nameAt=parseInt(process.argv[3]||"0");const stride=parseInt(process.argv[4]||"24");
function str(va){const o=pe.rvaToOff(Number(va)-pe.imageBase);if(o<0)return null;let e=o;while(b[e]&&e-o<200)e++;if(e-o<1)return null;return b.toString("utf8",o,e)}
function ok(o){const q=b.readBigUInt64LE(o+nameAt);if(!(q>0x180000000n&&q<0x182000000n))return false;return str(q)!==null}
let s=off;while(ok(s-stride))s-=stride;let e=off;while(ok(e+stride))e+=stride;
const rva=(o)=>{for(const x of pe.secs)if(o>=x.raw&&o<x.raw+x.rawsize)return x.rva+o-x.raw};
console.log("start off",s.toString(16),"va",(pe.imageBase+rva(s)).toString(16),"count",(e-s)/stride+1);
if(process.argv[5]){const out=[];for(let o=s;o<=e;o+=stride){const n=str(b.readBigUInt64LE(o+nameAt));const f=[];for(let k=0;k<stride;k+=4){if(k>=nameAt&&k<nameAt+8)continue;f.push(+b.readFloatLE(o+k).toFixed(2))}out.push(n+"\t"+f.join("\t"))}require("fs").writeFileSync(process.argv[5],out.join("\n"))}
