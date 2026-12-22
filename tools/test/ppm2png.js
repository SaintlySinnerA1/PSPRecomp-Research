const fs=require("fs"),zlib=require("zlib"),path=require("path");
const crcT=new Int32Array(256).map((_,n)=>{let c=n;for(let k=0;k<8;k++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c;});
const crc=b=>{let c=-1;for(const x of b)c=crcT[(c^x)&255]^(c>>>8);return (c^-1)>>>0;};
const chunk=(t,d)=>{const l=Buffer.alloc(4);l.writeUInt32BE(d.length);const td=Buffer.concat([Buffer.from(t),d]);const c=Buffer.alloc(4);c.writeUInt32BE(crc(td));return Buffer.concat([l,td,c]);};
module.exports = { crc };
if (require.main === module) for(const f of process.argv.slice(2)){const b=fs.readFileSync(f);let i=0;const tok=()=>{while(/\s/.test(String.fromCharCode(b[i])))i++;let s="";while(!/\s/.test(String.fromCharCode(b[i])))s+=String.fromCharCode(b[i++]);return s;};
 tok();const w=+tok(),h=+tok();tok();i++;const px=b.subarray(i);const raw=Buffer.alloc((w*3+1)*h);
 for(let y=0;y<h;y++){raw[y*(w*3+1)]=0;px.copy(raw,y*(w*3+1)+1,y*w*3,(y+1)*w*3);}
 const ih=Buffer.alloc(13);ih.writeUInt32BE(w,0);ih.writeUInt32BE(h,4);ih[8]=8;ih[9]=2;
 fs.writeFileSync(f.replace(/\.ppm$/,".png"),Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",ih),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]));}
