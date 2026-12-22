const {loadPE}=require('./pe.js');
const pe=loadPE(process.argv[2]);
let va=parseInt(process.argv[3],16), n=parseInt(process.argv[4]||'32'), sz=parseInt(process.argv[5]||'72',10);
for(let i=0;i<n;i++){const base=va+i*sz; let out=[]; for(let o=0;o<sz;o+=8){const q=pe.u64(base+o); let s=''; if(q>0x180000000&&q<0x182000000){const c=pe.cstr(q,60); if(c&&/^[\x20-\x7e]+$/.test(c)) s='"'+c+'"';} out.push(s||q.toString(16));} console.log(base.toString(16),out.join(' '));}
