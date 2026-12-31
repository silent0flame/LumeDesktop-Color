// Original verse artwork, 2026-12-31. Run with Node + sharp from the repository root.
const fs = require('node:fs'), sharp = require('sharp');
const icons = 'native-rebuild/ui/assets/', pkg = 'native-rebuild/packaging/';
const dynamic = 'native-rebuild/platform/windows/dynamic_island/assets/';
const master = fs.readFileSync(icons+'verse.svg','utf8');
const png = (svg,n) => sharp(Buffer.from(svg),{density:576}).resize(n).png().toBuffer();
async function main(){
  const sizes = [16,20,24,32,40,48,64,96,128,256];
  const directory=Buffer.alloc(6+16*sizes.length), images=[];
  directory.writeUInt16LE(1,2);
  directory.writeUInt16LE(sizes.length,4);
  let offset=directory.length;
  for (const [i,size] of sizes.entries()) {
    const bytes=await png(master,size), at=6+i*16;
    directory[at]=directory[at+1]=size%256;
    directory.writeUInt16LE(1,at+4);
    directory.writeUInt16LE(32,at+6);
    directory.writeUInt32LE(bytes.length,at+8);
    directory.writeUInt32LE(offset,at+12);
    images.push(bytes);
    offset+=bytes.length;
  }
  fs.writeFileSync(pkg+'lume.ico',Buffer.concat([directory,...images]));
  for(const [name,n] of [['Square150x150Logo',150],['Square44x44Logo',44],['StoreLogo',50]])
    fs.writeFileSync(pkg+'notification-identity/Assets/'+name+'.png',await png(master,n));
  fs.writeFileSync(icons+'notifications/lume.png',images.at(-1));
  const mark=master.replace(/    <rect width=[^\n]+\n/,'');
  fs.writeFileSync(dynamic+'lume-mark-white.svg',mark);
  fs.writeFileSync(dynamic+'lume-mark-white.png',await png(mark,256));
  fs.mkdirSync('build-artifacts',{recursive:true});
  const large=await png(master,1024);
  fs.writeFileSync('build-artifacts/verse-1024.png',large);
  fs.writeFileSync('showcase/verse.png',large);
  const rows=['#f6f8fc','#121a30'];
  const samples=[48,32,24,16];
  const preview='<svg xmlns="http://www.w3.org/2000/svg" width="816" height="352">'+
    '<rect width="816" height="352" fill="#e6eaf3"/>'+
    rows.map((bg,row)=>'<g transform="translate(352 '+(176*row)+')"><rect width="464" height="176" fill="'+bg+'"/>'+
      samples.map((n,i)=>'<text x="'+(64+i*112)+'" y="131" fill="'+(row?'#cad5ed':'#40536c')+'" font-family="Segoe UI" font-size="15" text-anchor="middle">'+n+' px</text>').join('')+'</g>').join('')+
    '<text x="176" y="327" fill="#40536c" font-family="Segoe UI" font-size="15" text-anchor="middle">256 px</text></svg>';
  await sharp(Buffer.from(preview)).composite([{input:images.at(-1),left:48,top:31},
    ...rows.flatMap((_,row)=>samples.map((n,i)=>({input:images[sizes.indexOf(n)],left:416+i*112-n/2,top:70+row*176-n/2})))])
    .png().toFile('build-artifacts/verse-preview.png');
}
main().catch(err=>{console.error(err);process.exitCode=1;});
