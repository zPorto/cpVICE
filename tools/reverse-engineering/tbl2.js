const {loadPE}=require("./pe.js");const pe=loadPE("C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll");
const b=pe.buf;const off=parseInt(process.argv[2],16);const stride=40;
function str(va){const o=pe.rvaToOff(Number(va)-pe.imageBase);if(o<0)return null;let e=o;while(b[e]&&e-o<200)e++;return b.toString("utf8",o,e)}
function isp(q){return q>0x180000000n&&q<0x182000000n&&str(q)!==null}
function ok(o){return isp(b.readBigUInt64LE(o))&&isp(b.readBigUInt64LE(o+8))&&isp(b.readBigUInt64LE(o+16))}
let s=off;while(ok(s-stride))s-=stride;let e=off;while(ok(e+stride))e+=stride;
const out=[];for(let o=s;o<=e;o+=stride){out.push([str(b.readBigUInt64LE(o)),str(b.readBigUInt64LE(o+8)),str(b.readBigUInt64LE(o+16)),b.readFloatLE(o+24).toFixed(2),b.readFloatLE(o+28).toFixed(2),b.readFloatLE(o+32).toFixed(2),b.readUInt32LE(o+36)].join("\t"))}
console.log("start",s.toString(16),"count",out.length);require("fs").writeFileSync(process.argv[3],out.join("\n")+"\n");
