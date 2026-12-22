const {b,off2va,va2off,str}=require('./ptrs.js');
const isC=(x,y,z)=>Math.abs(x)>20&&Math.abs(x)<14000&&Math.abs(y)>20&&Math.abs(y)<14000&&z>-300&&z<2500&&!(Number.isInteger(x)&&Number.isInteger(y));
const recs=[];
for(let o=0;o+0x40<b.length;o+=8){const p=b.readBigUInt64LE(o);if(p<0x180000000n||p>0x181000000n)continue;const s=str(Number(p));if(!s)continue;
 for(let k=8;k<=0x30;k+=4){const x=b.readFloatLE(o+k),y=b.readFloatLE(o+k+4),z=b.readFloatLE(o+k+8);if(isC(x,y,z)){const subs=[];for(let j=8;j<k;j+=8){const q=b.readBigUInt64LE(o+j);const t=(q>0x180000000n&&q<0x181000000n)?str(Number(q)):null;if(t)subs.push(t);}recs.push({o,k,name:s,subs,x,y,z});break;}}}
// group by stride runs
recs.sort((a,c)=>a.o-c.o);let groups=[],g=[];
for(const r of recs){if(g.length&&(r.o-g[g.length-1].o>0x80||r.k!==g[0].k)){if(g.length>=3)groups.push(g);g=[];}g.push(r);}if(g.length>=3)groups.push(g);
for(const G of groups){console.log(`## table @${off2va(G[0].o).toString(16)} n=${G.length} k=${G[0].k}`);for(const r of G.slice(0,4))console.log('   ',r.name,'|',r.subs.join(' / '),'|',r.x.toFixed(1),r.y.toFixed(1),r.z.toFixed(1));}
require('fs').writeFileSync('re/locs.json',JSON.stringify(groups.map(G=>({va:off2va(G[0].o).toString(16),rows:G.map(r=>({n:r.name,s:r.subs,x:+r.x.toFixed(2),y:+r.y.toFixed(2),z:+r.z.toFixed(2)}))}))));
