// stdin: objdump of game .text; keep handler bodies. argv[2]=natives.tsv
const fs=require('fs'),rl=require('readline');
const R=fs.readFileSync(process.argv[2],'utf8').split(/\r?\n/).filter(Boolean).map(l=>{const p=l.split('\t');const s=0x140000000+parseInt(p[1],16);let e=0x140000000+parseInt(p[2],16);if(!(e>s)||e-s>0x400)e=s+0x180;return [s,e+0x10,p[0]]}).filter(r=>r[0]>0&&r[1]>r[0]).sort((a,b)=>a[0]-b[0]);console.error("ranges",R.length);
let k=0;const out=fs.createWriteStream(process.argv[3]);
rl.createInterface({input:process.stdin}).on('line',L=>{const m=L.match(/^\s+([0-9a-f]+):\t(.*)$/);if(!m)return;const a=parseInt(m[1],16);
 while(k<R.length&&a>=R[k][1])k++;if(k>=R.length)return;
 if(a>=R[k][0]){if(a===R[k][0])out.write('# '+R[k][2]+'\n');out.write(m[1]+' '+m[2].replace(/\s+/g,' ')+'\n');}
}).on('close',()=>out.end());
