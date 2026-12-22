// Extract every native invoke in the reference: hash, arg signature, return getter, function.
const fs=require('fs');const S=process.argv[2];
const lines=fs.readFileSync(S+'/re/dll.asm','utf8').split(/\r?\n/);
const funcs=fs.readFileSync(S+'/re/funcs.txt','utf8').split(/\r?\n/).filter(l=>l.startsWith('FUNC ')).map(l=>parseInt(l.slice(5),16)).filter(x=>x).sort((a,b)=>a-b);
function fnOf(a){let lo=0,hi=funcs.length-1,r=0;while(lo<=hi){const m=(lo+hi)>>1;if(funcs[m]<=a){r=funcs[m];lo=m+1}else hi=m-1}return r.toString(16)}
const T={'180238720':'H','180238750':'i','180238770':'p','180238700':'f','1802386e0':'b','180238790':'v'};
const R={'180238bd0':'bool','180238be0':'float','180238c00':'H/v','180238c20':'int'};
let ctx={},regs={},lastLea=null,out=[];
for(let i=0;i<lines.length;i++){const L=lines[i];const m=L.match(/^\s+([0-9a-f]+):\t(\S+)\s*(.*)$/);if(!m)continue;const [_,ad,op,ar]=m;
 if(op==='ret'||op==='int3'){regs={};}
 let mv=ar.match(/^(r\w+),0x([0-9a-f]{9,16})$/);if(op==='movabs'&&mv)regs[mv[1]]=mv[2];
 let lr=ar.match(/^rcx,\[(r[sb]p\+0x[0-9a-f]+)\]/);if(op==='lea'&&lr)lastLea=lr[1];
 let mr=ar.match(/^rdx,(r\w+)$/);if(op==='mov'&&mr&&regs[mr[1]])regs.rdx=regs[mr[1]];
 if(op==='call'){const t=ar.replace('0x','').trim();
  if(t==='180238900'){ctx[lastLea]=[];}
  else if(T[t]){(ctx[lastLea]=ctx[lastLea]||[]).push(T[t]);}
  else if(t==='1802383d0'){const h=regs.rdx||'?';let ret='';for(let j=i+1;j<i+14&&j<lines.length;j++){const c=lines[j].match(/call\s+0x(18023[89][0-9a-f]{3})/);if(c&&R[c[1]]){ret=R[c[1]];break}if(c&&c[1]==='180238900')break;}
   out.push([h,(ctx[lastLea]||[]).join(''),ret,fnOf(parseInt(ad,16)),ad].join('\t'));}
 }}
fs.writeFileSync(S+'/re/sites.tsv',out.join('\n')+'\n');console.log(out.length);
