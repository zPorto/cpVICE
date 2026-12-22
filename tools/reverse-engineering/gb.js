// usage: node gb.js <va hex> <len>  -> hex bytes from game exe
const {loadPE}=require('./pe.js');
const pe=loadPE('D:/Games/Grand Theft Auto VI/game/game_scarlett_master.exe');
const va=parseInt(process.argv[2],16), n=parseInt(process.argv[3]||'32');
const o=pe.vaToOff(va); console.log([...pe.buf.slice(o,o+n)].map(b=>b.toString(16).padStart(2,'0').toUpperCase()).join(' '));
