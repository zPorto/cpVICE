const {b,va2off,str}=require('./ptrs.js');
const S=q=>(q>0x180000000n&&q<0x181000000n)?str(Number(q)):null;
const out=[];let o=va2off(+process.argv[2]),end=va2off(+process.argv[3]);
while(o<end){const s0=S(b.readBigUInt64LE(o));if(!s0){o+=8;continue;}
 let k=8,subs=[];while(k<=0x20){const s=S(b.readBigUInt64LE(o+k));if(!s)break;subs.push(s);k+=8;}
 let found=false;for(let j=k;j<=k+8;j+=4){const x=b.readFloatLE(o+j),y=b.readFloatLE(o+j+4),z=b.readFloatLE(o+j+8);
  if(Math.abs(x)>20&&Math.abs(x)<14000&&Math.abs(y)>5&&Math.abs(y)<14000&&z>-300&&z<2500){out.push([s0,subs.join(' | '),x.toFixed(2),y.toFixed(2),z.toFixed(2)].join('\t'));o=(o+j+12+7)&~7;found=true;break;}}
 if(!found)o+=8;}
console.log(out.join('\n'));
