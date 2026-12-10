// montage of PPMs (each scaled to 240x136) into one PNG grid, 4 columns
const fs=require("fs"),zlib=require("zlib");
const crcT=new Int32Array(256).map((_,n)=>{let c=n;for(let k=0;k<8;k++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c;});
const crc=b=>{let c=-1;for(const x of b)c=crcT[(c^x)&255]^(c>>>8);return (c^-1)>>>0;};
const chunk=(t,d)=>{const l=Buffer.alloc(4);l.writeUInt32BE(d.length);const td=Buffer.concat([Buffer.from(t),d]);const c=Buffer.alloc(4);c.writeUInt32BE(crc(td));return Buffer.concat([l,td,c]);};
const out=process.argv[2],files=process.argv.slice(3);const tw=240,th=136,cols=4,rows=Math.ceil(files.length/cols);
const W=tw*cols,H=th*rows;const img=Buffer.alloc(W*H*3);
files.forEach((f,k)=>{const b=fs.readFileSync(f);let i=0;const tok=()=>{while(/\s/.test(String.fromCharCode(b[i])))i++;let s="";while(!/\s/.test(String.fromCharCode(b[i])))s+=String.fromCharCode(b[i++]);return s;};
 tok();const w=+tok(),h=+tok();tok();i++;const px=b.subarray(i);const ox=(k%cols)*tw,oy=Math.floor(k/cols)*th;
 for(let y=0;y<th;y++)for(let x=0;x<tw;x++)for(let c=0;c<3;c++)img[((oy+y)*W+ox+x)*3+c]=px[(Math.floor(y*h/th)*w+Math.floor(x*w/tw))*3+c];});
const raw=Buffer.alloc((W*3+1)*H);for(let y=0;y<H;y++)img.copy(raw,y*(W*3+1)+1,y*W*3,(y+1)*W*3);
const ih=Buffer.alloc(13);ih.writeUInt32BE(W,0);ih.writeUInt32BE(H,4);ih[8]=8;ih[9]=2;
fs.writeFileSync(out,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",ih),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]));
