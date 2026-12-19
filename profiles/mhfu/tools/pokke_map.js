// pokke_map.js <ram dump(s)...> <out.png>: top-down Pokke Village map from
// village RAM dumps (PSPRECOMP_RAM_DUMP_DIR, base 0x08000000), 2026-12-19.
// Optional env X0 X1 Z0 Z1 (world box) and S (pixels per unit); the default
// box takes in the house and hall scenes too, the village is about
// X0=7900 X1=13100 Z0=7700 Z1=12800 at S=0.2. The picture is made from the
// player's own RAM and stays local (never commit it). Floor triangles longer
// than 3000 are skipped as the collision box's skirt; that also drops some
// real floor (the school side shows none), so read the walls for the edge. Floor triangles grey (shade = height),
// walls red, spots blue rings, talk points yellow, live NPCs green with their
// number (from the first dump; later dumps add trails), hunter white,
// placement-table records in village range magenta dots.
"use strict";
const fs=require('fs'),zlib=require('zlib');
const args=process.argv.slice(2);const out=args.pop();const dumps=args.map(f=>fs.readFileSync(f));
const B=0x08000000;const d=dumps[0];
const u32=(a,b=d)=>b.readUInt32LE(a-B),u16=(a,b=d)=>b.readUInt16LE(a-B),f32=(a,b=d)=>b.readFloatLE(a-B),s8=a=>d.readInt8(a-B),u8=a=>d.readUInt8(a-B);
const hx=v=>'0x'+(v>>>0).toString(16);
const X0=+(process.env.X0||1400),X1=+(process.env.X1||13000),Z0=+(process.env.Z0||200),Z1=+(process.env.Z1||12900),S=+(process.env.S||0.09);const W=Math.ceil((X1-X0)*S),H=Math.ceil((Z1-Z0)*S);
const px=Buffer.alloc(W*H*3,24);
const put=(x,y,c)=>{x|=0;y|=0;if(x<0||y<0||x>=W||y>=H)return;const o=(y*W+x)*3;px[o]=c[0];px[o+1]=c[1];px[o+2]=c[2];};
const tx=x=>(x-X0)*S,tz=z=>(z-Z0)*S;
const line=(a,b,c,e,col)=>{const n=Math.max(Math.abs(c-a),Math.abs(e-b),1);for(let i=0;i<=n;i++)put(a+(c-a)*i/n,b+(e-b)*i/n,col);};
const tri=(p,col)=>{const xs=p.map(q=>q[0]),ys=p.map(q=>q[1]);for(let y=Math.floor(Math.min(...ys));y<=Math.ceil(Math.max(...ys));y++)for(let x=Math.floor(Math.min(...xs));x<=Math.ceil(Math.max(...xs));x++){
 const s=(a,b,c)=>(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);const q=[x+.5,y+.5];const d1=s(p[0],p[1],q),d2=s(p[1],p[2],q),d3=s(p[2],p[0],q);
 if(!((d1<0||d2<0||d3<0)&&(d1>0||d2>0||d3>0)))put(x,y,col);}};
const ring=(x,y,r,col)=>{for(let a=0;a<64;a++)put(x+r*Math.cos(a/64*2*Math.PI),y+r*Math.sin(a/64*2*Math.PI),col);};
const dot=(x,y,r,col)=>{for(let j=-r;j<=r;j++)for(let i=-r;i<=r;i++)if(i*i+j*j<=r*r)put(x+i,y+j,col);};
const G={0:['111','101','101','101','111'],1:['010','110','010','010','111'],2:['111','001','111','100','111'],3:['111','001','111','001','111'],4:['101','101','111','001','001'],5:['111','100','111','001','111'],6:['111','100','111','101','111'],7:['111','001','001','001','001'],8:['111','101','111','101','111'],9:['111','101','111','001','111']};
const text=(x,y,str,col)=>{let cx=x;for(const ch of String(str)){const g=G[ch];if(g)for(let r=0;r<5;r++)for(let k=0;k<3;k++)if(g[r][k]==='1'){put(cx+k*2,y+r*2,col);put(cx+k*2+1,y+r*2,col);put(cx+k*2,y+r*2+1,col);put(cx+k*2+1,y+r*2+1,col);}cx+=8;}};
// Floor and walls through the game's collision pointers (HITS blocks).
const report=[];
function hits(p){const h=u32(p)-8;if(d.toString('latin1',h-B,h-B+4)!=='HITS')return null;const m=u32(h+0x24),e=h+u32(h+4);return{m,n:Math.floor((e-m)/56)};}
const fl=hits(0x09D19A94),wl=hits(0x09D19A90);report.push(`floor ${fl&&hx(fl.m)} n ${fl&&fl.n}; walls ${wl&&hx(wl.m)} n ${wl&&wl.n}`);
const tris=(h)=>{const r=[];for(let i=0;i<h.n;i++){const a=h.m+i*56;const v=[];for(let k=0;k<13;k++)v.push(f32(a+4+4*k));r.push(v);}return r;};
let skipped=0;for(const v of tris(fl)){const L=Math.max(Math.hypot(v[0]-v[3],v[2]-v[5]),Math.hypot(v[3]-v[6],v[5]-v[8]),Math.hypot(v[6]-v[0],v[8]-v[2]));if(L>3000){skipped++;continue;}
 const y=(v[1]+v[4]+v[7])/3;const sh=Math.max(40,Math.min(200,120+y*0.08))|0;tri([[tx(v[0]),tz(v[2])],[tx(v[3]),tz(v[5])],[tx(v[6]),tz(v[8])]],[sh,sh,sh]);}
report.push(`floor skirt triangles skipped ${skipped}`);
let wx=[1e9,-1e9],wz=[1e9,-1e9];for(const v of tris(wl)){for(const k of [0,3,6]){wx=[Math.min(wx[0],v[k]),Math.max(wx[1],v[k])];wz=[Math.min(wz[0],v[k+2]),Math.max(wz[1],v[k+2])];}
 line(tx(v[0]),tz(v[2]),tx(v[3]),tz(v[5]),[220,50,50]);line(tx(v[3]),tz(v[5]),tx(v[6]),tz(v[8]),[220,50,50]);line(tx(v[6]),tz(v[8]),tx(v[0]),tz(v[2]),[220,50,50]);}
report.push(`walls x ${wx.map(Math.round)} z ${wz.map(Math.round)}`);
// Placement table records in lobby_task data.
let recs=0;for(let a=0x09B092F8;a<0x09B0A400;a+=4){const x=f32(a),y=f32(a+4),z=f32(a+8),id=u32(a+12);if(Number.isInteger(x)&&Number.isInteger(z)&&x>X0&&x<X1&&z>Z0&&z<Z1&&Math.abs(y)<2000&&id>=0x40&&id<0x200&&u32(a)!==0){dot(tx(x),tz(z),2,[200,60,200]);recs++;a+=12;}}
report.push(`placement records in the village box ${recs}`);
// Stage spots and talk points.
const st=u32(u32(0x09A4F1A0)),vt=u32(st),m=u32(vt+40),hi=u32(m),lo=u32(m+8);const table=((hi<<16)>>>0)+((lo&0xffff)<<16>>16);
const spots=u32(table+16),sc=s8(table+62);report.push(`stage table ${hx(table)} spots ${hx(spots)} x${sc}`);
for(let i=0;i<sc;i++){const r=spots+i*24;const x=f32(r+4),z=f32(r+12),rad=f32(r+16);ring(tx(x),tz(z),rad*S,[80,140,255]);text(tx(x)+rad*S+2,tz(z)-5,u16(r+2),[80,140,255]);report.push(` spot type ${u16(r+2)} (${x.toFixed(0)}, ${z.toFixed(0)}) r${rad.toFixed(0)}`);}
const tl=u32(table+52),tc=u8(table+63);for(let i=0;i<tc;i++){const r=tl+i*32;const x=f32(r+16),z=f32(r+24);dot(tx(x),tz(z),3,[240,220,60]);report.push(` talk id ${hx(u16(r+2))} (${x.toFixed(0)}, ${z.toFixed(0)})`);}
// Live NPC list, trails across dumps.
const list=0x09B23B3C;report.push(`npc count word ${u32(0x09B23B8C)}`);
for(let s=0;s<20;s++){const o=u32(list+4*s);if(!o)continue;let prev=null;for(const b of dumps){const ob=b.readUInt32LE(list+4*s-B);if(ob!==o)continue;const x=f32(o+0x40,b),z=f32(o+0x48,b);if(prev)line(prev[0],prev[1],tx(x),tz(z),[60,200,90]);prev=[tx(x),tz(z)];}
 const x=f32(o+0x40),z=f32(o+0x48),n=u8(o+0x480);dot(tx(x),tz(z),3,[60,220,90]);text(tx(x)+5,tz(z)+3,n,[160,255,170]);report.push(` npc slot ${s} ${hx(o)} vt ${hx(u32(o))} no ${n} (${x.toFixed(0)}, ${z.toFixed(0)})`);}
const hu=u32(0x08A62D7C);dot(tx(f32(hu+0x80)),tz(f32(hu+0x88)),4,[255,255,255]);
// PNG out.
const crcT=new Int32Array(256).map((_,n)=>{let c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;return c;});
const crc=b=>{let c=-1;for(const x of b)c=crcT[(c^x)&255]^(c>>>8);return (c^-1)>>>0;};
const chunk=(t,b)=>{const l=Buffer.alloc(4);l.writeUInt32BE(b.length);const tb=Buffer.from(t,'latin1');const c=Buffer.alloc(4);c.writeUInt32BE(crc(Buffer.concat([tb,b])));return Buffer.concat([l,tb,b,c]);};
const raw=Buffer.alloc((W*3+1)*H);for(let y=0;y<H;y++)px.copy(raw,y*(W*3+1)+1,y*W*3,(y+1)*W*3);
const ih=Buffer.alloc(13);ih.writeUInt32BE(W);ih.writeUInt32BE(H,4);ih[8]=8;ih[9]=2;
fs.writeFileSync(out,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk('IHDR',ih),chunk('IDAT',zlib.deflateSync(raw)),chunk('IEND',Buffer.alloc(0))]));
console.log(report.join('\n'));console.log('wrote',out,W,'x',H);
