// Per native: signatures, return, count, nearby strings (+-0x500 around each call site), catalog ids by nearest handler.
const fs=require('fs');
const strs=[];for(const l of fs.readFileSync('re/funcs.txt','utf8').split(/\r?\n/)){const m=l.match(/^\s+([0-9a-f]+) str [0-9a-f]+ "(.*)"$/);if(m)strs.push([parseInt(m[1],16),m[2]]);}
strs.sort((a,b)=>a[0]-b[0]);
const known={};for(const f of ['re/routes.tsv']){for(const l of fs.readFileSync(f,'utf8').split(/\r?\n/)){const p=l.split('\t');if(p[1])known[p[1]]=p[0];}}
const by={};
for(const l of fs.readFileSync('re/sites.tsv','utf8').split(/\r?\n/)){if(!l)continue;const [h,sig,ret,fn,site]=l.split('\t');const a=parseInt(site,16);
 const e=by[h]=by[h]||{sigs:{},ret:{},n:0,s:new Set()};e.n++;e.sigs[sig]=1;if(ret)e.ret[ret]=1;
 let lo=0,hi=strs.length;while(lo<hi){const m=(lo+hi)>>1;if(strs[m][0]<a-0x400)lo=m+1;else hi=m;}
 for(let k=lo;k<strs.length&&strs[k][0]<a+0x400;k++){const t=strs[k][1];if(t.length>2&&t.length<70&&!/^%|^\s*$/.test(t))e.s.add(t);}}
const out=[];for(const h in by){const e=by[h];out.push([h,known[h]||'',Object.keys(e.sigs).join(' '),Object.keys(e.ret).join(' '),e.n,[...e.s].slice(0,14).join(' | ')].join('\t'));}
fs.writeFileSync('re/nctx.tsv',out.join('\n')+'\n');console.log(out.length);
