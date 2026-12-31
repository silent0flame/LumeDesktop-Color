// Original release artwork, 2026-12-31. Run from repository root with Node and sharp.
const fs=require('node:fs'), sharp=require('sharp'), {createHash}=require('node:crypto');
const ui='native-rebuild/ui/', base=ui+'assets/', nav=base+'icons/lume-rounded-v1/';
const folia='native-rebuild/music-runtime/vendor/folia/src/';
const dyn='native-rebuild/platform/windows/dynamic_island/assets/';
const viz=ui+'music-visualizers/reference-next/';
const paths={
  home:'M13 46L50 14L87 46M22 40V83H43V61H57V83H78V40',
  music:'M39 69V27L79 17V59M39 38L79 28M39 69a11 9 0 1 1-22 0a11 9 0 1 1 22 0M79 59a11 9 0 1 1-22 0a11 9 0 1 1 22 0',
  todo:'M25 15H75Q82 15 82 22V78Q82 85 75 85H25Q18 85 18 78V22Q18 15 25 15M32 49L45 62L68 37',
  'quick-launch':'M54 11L20 56H46L42 89L80 42H53Z',
  clock:'M85 50A35 35 0 1 1 15 50A35 35 0 1 1 85 50M50 29V51L64 60',
  notifications:'M15 68Q24 59 24 43A26 26 0 0 1 76 43Q76 59 85 68ZM43 82Q50 88 57 82',
  settings:'M19 21V79M50 21V79M81 21V79M11 39H27M42 64H58M73 32H89',
  dock:'M15 54L10 74Q10 80 17 80H83Q90 80 90 74L85 54M25 36V50M50 24V50M75 36V50',
  launchpad:'M16 16H40V40H16ZM60 16H84V40H60ZM16 60H40V84H16ZM60 60H84V84H60Z',
  'control-center':'M30 15H70A13 13 0 0 1 70 41H30A13 13 0 0 1 30 15ZM30 59H70A13 13 0 0 1 70 85H30A13 13 0 0 1 30 59ZM31 28h1M68 72h1',
  tools:'M14 16L35 19L48 40L40 48L19 35ZM45 45L82 82M16 83L33 66M60 34L78 16',
  back:'M43 20L13 50L43 80M14 50H87',details:'M22 50H23M49 50H50M76 50H77',
  clipboard:'M32 23H18V87H82V23H68M34 13H66V33H34ZM36 53H64M36 70H53',
  files:'M11 26V80H89V31H47L39 21H11ZM12 46H88',
  'system-tray':'M19 67L50 35L81 67','recycle-bin':'M15 26H85M26 27L30 84H70L74 27M38 24V14H62V24M42 43V65M58 43V65',
  'off-work':'M45 18H20V82H45M43 50H84M67 33L84 50L67 67',
  'off-work-squidward':'M11 62H89L76 81H25ZM46 18L15 48H46ZM59 28L78 48H59Z',
  preview:'M9 50Q50 -8 91 50Q50 108 9 50ZM60 50A10 10 0 1 0 40 50A10 10 0 1 0 60 50',
  qq:'M14 20H86V69H48L26 84V69H14ZM33 44H67',
  wechat:'M13 25H87V77H13ZM14 27L50 54L86 27',
  rain:'M29 59A16 16 0 0 1 30 27A22 22 0 0 1 73 29A15 15 0 0 1 73 59ZM36 74L31 83M59 74L54 83',
  severe:'M50 12L89 83H11ZM50 42V53M50 67V68',
  sleep:'M47 15A35 35 0 1 0 84 59A32 32 0 0 1 47 15Z',
  stand:'M50 15V17M15 30L50 42L85 30M50 42V59L31 85M50 59L69 85',
  temperature:'M40 53V24A10 10 0 0 1 60 24V53A18 18 0 1 1 40 53ZM50 65V69M74 25H80M74 41H80',
  water:'M50 13Q77 44 77 59A27 27 0 0 1 23 59Q23 44 50 13ZM37 59Q38 68 47 71',
  system:'M15 81H85M25 62V42M50 62V18M75 62V34',
  'calendar-weather':'M15 26H85V82H15ZM15 44H85M32 14V29M68 14V29M37 63H63',
  countdown:'M25 14H75Q75 40 55 50Q75 60 75 86H25Q25 60 45 50Q25 40 25 14Z',
  focus:'M14 36V14H36M64 14H86V36M86 64V86H64M36 86H14V64M49 50H51'
};
paths.todos=paths.todo;
const palette=['#2474d6','#8257c9','#007f87','#d25064','#4359bf','#af5f22'];
function svg(content,size=100){return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100" width="'+size+'" height="'+size+'">'+content+'</svg>\n'}
function symbol(id,color='#fff',width=8){
  return '<path fill="none" stroke="'+color+'" stroke-linejoin="round" stroke-linecap="round" stroke-width="'+width+'" d="'+paths[id]+'"/>';
}
function tile(id,index=0){
  const bg=palette[index%palette.length];
  return svg('<defs><linearGradient id="g" x1="0" y1="0" x2=".35" y2="1"><stop stop-color="#fff" stop-opacity=".25"/><stop offset="1" stop-opacity=".09"/></linearGradient></defs>'+
    '<rect x="3" y="3" width="94" height="94" rx="25" fill="'+bg+'"/><rect x="3" y="3" width="94" height="94" rx="25" fill="url(#g)"/><g transform="translate(12 12) scale(.76)">'+symbol(id)+'</g>');
}
const raster=(source,w,h=w)=>sharp(Buffer.from(source),{density:288}).resize(w,h);
const draw=(name,source,n)=>raster(source,n).png().toFile(name);
const read=p=>fs.readFileSync(p,'utf8');
const write=(p,data)=>fs.writeFileSync(p,data);
async function main(){
  // Landscapes and textures are constructed entirely from SVG geometry.
  const scene=read(base+'dusk.svg');
  await raster(scene,1920,1078).webp({quality:94}).toFile(base+'music/forest.webp');
  await raster(scene,2160,1212).jpeg({quality:94}).toFile(base+'island-preview/forest.jpg');
  await raster(scene,1600,760).jpeg({quality:94}).toFile(base+'moments/cover.jpg');
  await draw(base+'island-preview/cover.png',scene,64);
  const lines=Array.from({length:120},(_,i)=>'<path d="M-80 '+(i*8)+'Q760 '+(i*-6)+' 1520 '+(i*6)+'T3680 '+(i*5-90)+'" stroke="#97d6ef" stroke-opacity=".09" fill="none" stroke-width="1.4"/>').join('');
  await raster('<svg xmlns="http://www.w3.org/2000/svg" width="3584" height="320"><rect width="3584" height="320" fill="#101a29"/>'+lines+'</svg>',3584,320).webp({quality:94}).toFile(base+'black-texture.webp');
  for(const en of [false,true]){
    const card='<svg xmlns="http://www.w3.org/2000/svg" width="278" height="173"><rect width="278" height="173" rx="27" fill="#111724"/><g fill="white" font-family="Segoe UI, Microsoft YaHei UI"><text x="109" y="51" font-size="24" font-weight="bold">'+(en?'Dusk':'暮光')+'</text><text x="109" y="80" font-size="19" opacity=".65">verse</text><path d="M63 119h-5v24h5zm25 0-23 12 23 12zm40 0h7v24h-7zm12 0h7v24h-7zm44 0 23 12-23 12zm25 0h5v24h-5z"/></g></svg>';
    await sharp(Buffer.from(card)).composite([{input:await raster(scene,68).png().toBuffer(),left:20,top:21}]).png().toFile(base+'island-styles/music'+(en?'-en':'')+'.png');
  }
  const list=JSON.parse(read(nav+'manifest.json'));
  list.style='verse Outline';
  for (const entry of list.icons) {delete entry.sourceBox;delete entry.sourceBoard;delete entry.sourceCell;}
  write(nav+'manifest.json',JSON.stringify(list,null,2)+'\n');
  for(const file of fs.readdirSync(nav)){
    const parts=file.match(/^(.+)-(selected|default)-(\d+).png$/);
    if(parts)await draw(nav+file,svg(symbol(parts[1],parts[2]==='selected'?'#78cbff':'#c1cede',9)),Number(parts[3]));
  }
  for(const id of ['back','details'])write(nav+id+'.svg',svg(symbol(id,'#e5edf8',id==='details'?13:9),24));
  for(const id of ['clipboard','files']){
    const file=dyn+'tool-'+id,art=svg(symbol(id),128);
    write(file+'.svg',art);await draw(file+'.png',art,128);
    await draw(file+'-inactive.png',svg(symbol(id,'#ffffff88')),128);
  }
  for(const [folder,ids] of Object.entries({
    notifications:['qq','wechat','water','severe','rain','temperature','stand','sleep','off-work','off-work-squidward','preview'],
    dock:['system-tray','control-center','launchpad','recycle-bin'],
    'icons/island-expanded':['music','clock','calendar-weather','system','todos']
  }))for(const [index,id] of ids.entries())await draw(base+folder+'/'+id+'.png',tile(id,index),256);
  write(base+'notifications/preview.svg',tile('preview',10));
  for(const id of ['focus','countdown'])write(base+'icons/island-expanded/'+id+'.svg',tile(id,4));
  for(const [file,id] of [['qq','qq'],['wechat','wechat'],['qqmusic','music']])
    write(folia+'assets/providers/'+file+'.svg',tile(id,2));
  const badge=svg('<circle cx="50" cy="50" r="48" fill="#ffd987"/><path fill="#463125" d="M50 10Q54 45 90 50Q54 55 50 90Q46 55 10 50Q46 45 50 10Z"/>');
  write(base+'member.svg',badge);
  const bytes=await raster(badge,48).webp({lossless:true}).toBuffer();
  write(ui+'account.js',read(ui+'account.js').replace(/export const VIP_BADGE_URL=.*/, "export const VIP_BADGE_URL='data:image/webp;base64,"+bytes.toString('base64')+"';"));
  console.log('Member badge SHA256',createHash('sha256').update(bytes).digest('hex'));
  const manifest=JSON.parse(read(viz+'manifest.json'));
  for(const file of fs.readdirSync(viz+'assets')){
    if(!file.match(/^(avatar|happy|normal|love|sleepy|vibe)/))continue;
    const id=file.split('-')[0],number=Number(id.match(/\d+$/)[0]),avatar=id.startsWith('avatar');
    const primary=palette[number%6],secondary=palette[(number+1)%6];
    const eyes=id.startsWith('sleepy')?'M25 40q6 9 12 0M63 40q6 9 12 0':'M31 37v4M69 37v4';
    const mouth=id.startsWith('normal')?'M45 62h10':'M38 59q12 17 24 0';
    const detail=id.startsWith('love')?'<path fill="#d42d60" d="M49 30C16 7 31 0 49 10C67 0 82 7 49 30Z"/>':'';
    const art=avatar?
      '<rect width="100" height="100" fill="'+primary+'"/><circle cx="'+(30+number*17%48)+'" cy="'+(32+number%4*5)+'" r="'+(12+number%5*3)+'" fill="#ffe5ab"/>'+
      '<path fill="'+secondary+'" d="M0 85L'+(21+number*7%56)+' 29L100 89V100H0Z"/><path fill="#fff" opacity=".77" d="M0 72Q32 '+(22+number*3)+' 70 72T130 55V100H0Z"/>':
      '<rect x="5" y="8" width="90" height="84" rx="'+(22+number*5)+'" fill="#ffdc91"/><path stroke="#262444" stroke-width="6" stroke-linecap="round" fill="none" d="'+eyes+mouth+'"/>'+detail;
    const img=await raster(svg('<g transform="rotate('+(avatar?0:(number-2)*7)+' 50 50)">'+art+'</g>'),256).png().toBuffer();
    write(folia+'components/visualizer/cappella/'+(avatar?'avatar':'emo')+'/'+id+'.png',img);
    write(viz+'assets/'+file,img);
    const item=manifest.generated.find(x=>x.path==='assets/'+file);
    item.bytes=img.length;item.sha256=createHash('sha256').update(img).digest('hex');
  }
  write(viz+'manifest.json',JSON.stringify(manifest,null,2)+'\n');
}
main().catch(err=>{console.error(err);process.exitCode=1;});
