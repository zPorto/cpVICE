const fs=require('fs');const L=fs.readFileSync('re/handlers.asm','utf8').split(/\r?\n/);
const out=[];let cur=null;const SZ={BYTE:'b',WORD:'w',DWORD:'d',QWORD:'q',XMMWORD:'x',YMMWORD:'y'};
function flush(){if(!cur)return;const reads=[...cur.reads].sort((a,b)=>parseInt(a,16)-parseInt(b,16));out.push([cur.h,reads.join(' '),cur.ret,cur.calls.filter(c=>c!=='0x140004b40').slice(0,3).join(' '),cur.n].join('\t'));}
for(const l of L){if(l.startsWith('# ')){flush();cur={h:l.slice(2),reads:new Set(),ret:'',calls:[],ctx:new Set(['rcx']),args:new Set(),retr:new Set(),n:0};continue;}
 if(!cur)continue;cur.n++;const ins=l.slice(l.indexOf(' ')+1);
 if(/^(ret|jmp 0x144d9dab0)/.test(ins)&&cur.n>3){}
 let m=ins.match(/^mov (r\w+),rcx$/);if(m&&cur.n<8){cur.ctx.add(m[1]);continue;}
 m=ins.match(/^mov (r\w+),QWORD PTR \[(r\w+)\]$/);if(m&&cur.ctx.has(m[2])){cur.args.add(m[1]);continue;}
 m=ins.match(/^mov (r\w+),QWORD PTR \[(r\w+)\+0x8\]$/);if(m&&cur.ctx.has(m[2])){cur.retr.add(m[1]);continue;}
 if(/movabs r\w+,0x[0-9a-f]{12,}/.test(ins))break_=1;
 for(const r of cur.args){const re=new RegExp('(BYTE|WORD|DWORD|QWORD|XMMWORD|YMMWORD) PTR \\['+r+'(\\+0x([0-9a-f]+))?\\]','g');let k;while((k=re.exec(ins))){const off=k[3]?parseInt(k[3],16):0;cur.reads.add(off.toString(16)+SZ[k[1]]);}}
 for(const r of cur.retr){const re=new RegExp('(BYTE|WORD|DWORD|QWORD|XMMWORD) PTR \\['+r+'(\\+0x([0-9a-f]+))?\\],');let k=ins.match(re);if(k&&!cur.ret.includes(SZ[k[1]]))cur.ret+=(k[3]?k[3]:'0')+SZ[k[1]]+' ';}
 m=ins.match(/^call (0x[0-9a-f]+)/);if(m)cur.calls.push(m[1]);}
flush();fs.writeFileSync('re/profile.tsv',out.join('\n')+'\n');console.log(out.length);
