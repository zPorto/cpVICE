const {loadPE}=require('./pe.js');const pe=loadPE('C:/Users/caiop/OneDrive/Desktop/Jogos/GTA VI (Claude Port)/Trainer/cpVICE/reference/trainer/GTA6.dll');
const b=pe.buf;const joaat=s=>{let h=0;for(const c of s.toLowerCase()){h=(h+c.charCodeAt(0))>>>0;h=(h+(h<<10))>>>0;h^=h>>>6;}h=(h+(h<<3))>>>0;h^=h>>>11;h=(h+(h<<15))>>>0;return h>>>0;};
const name=q=>{if(q<0x180000000n||q>0x181000000n)return null;const s=pe.cstr(Number(q),80);return s&&/^[A-Z][A-Z0-9_]+$/.test(s)?s:null;};
let va=parseInt(process.argv[2],16);
// walk back
while(name(b.readBigUInt64LE(pe.vaToOff(va-0x18))))va-=0x18;
const rows=[];for(;;va+=0x18){const o=pe.vaToOff(va);const n=name(b.readBigUInt64LE(o));if(!n)break;const h=b.readUInt32LE(o+8),x=b.readUInt32LE(o+12),y=b.readBigUInt64LE(o+16);rows.push([va.toString(16),n,h.toString(16),x,y.toString(16),joaat(n)===h?'J':'-'].join('\t'));}
console.log(rows.length);console.log(rows.join('\n'));
