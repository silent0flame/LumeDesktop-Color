import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {createHash} from 'node:crypto';
import {usageNotice} from '../user-agreement.js';

const version = '0.0.1';
const read = relative => fs.readFileSync(new URL('../../'+relative, import.meta.url),'utf8');
const bytes = relative => fs.readFileSync(new URL('../../'+relative, import.meta.url));
const sha = buffer => createHash('sha256').update(buffer).digest('hex');

test('native build, Windows version resource and UI agree on verse 0.0.1', () => {
  assert.equal(read('CMakeLists.txt').match(/project\(verse VERSION ([\d.]+)/)?.[1],version);
  assert.equal(read('core/application_settings/application_settings.h').match(/CurrentVersion\[\] = "([\d.]+)"/)?.[1],version);
  const resource=read('platform/windows/lume_app.rc');
  for(const field of ['FILEVERSION','PRODUCTVERSION'])
    assert.equal(resource.match(new RegExp(field+'\\s+([\\d,]+)'))?.[1],'0,0,1,0');
  for(const field of ['FileVersion','ProductVersion'])
    assert.ok(resource.includes('VALUE "'+field+'", "'+version+'"'));
  assert.match(resource,/VALUE "ProductName", "verse"/);
  assert.match(resource,/ICON ".*packaging\/lume\.ico"/);
});

test('all entry pages, version, local services and source details use the independent identity',()=>{
  for(const file of ['index','control-center','music','notes','todo-editor','dynamic-island-preview']){
    const html=read('ui/'+file+'.html');
    assert.match(html,/<title>verse(?: |<)/);
    assert.match(html,/href="\.\/assets\/verse\.svg"/);
  }
  for(const file of ['application-settings','app','diagnostics'])
    assert.ok(read('ui/'+file+'.js').includes(version),file);
  for(const language of ['zh-CN','zh-TW','en']){
    const notice=usageNotice(language);
    assert.ok(notice.includes('verse.exe'));
    assert.ok(notice.includes('https://github.com/silent0flame/LumeDesktop-Color/releases/tag/'+version));
    assert.match(notice,/AGPL/);
  }
});

test('approved edge icon, source, program and notification rasters stay in sync',()=>{
  const ico=bytes('packaging/lume.ico');
  assert.equal(sha(ico),'6a5c3e4280c3b373e13f86218dbff030ce10547e3cf1b7df7ddcc0417ddb91c2');
  assert.equal(sha(read('ui/assets/verse.svg').replaceAll('\r\n','\n')),'b8a377f56526932a9f657f7075118b699a3e624cb78a5eb2362df43f02ca425d');
  assert.equal(sha(bytes('../showcase/verse.png')),'78113e98409b86e873f53b61bd9bfad8479b725a938ab1d0044d7af2d818b1c1');
  const sizes=[16,20,24,32,40,48,64,96,128,256];
  assert.equal(ico.readUInt16LE(2),1);
  assert.equal(ico.readUInt16LE(4),sizes.length);
  for(const [i,size] of sizes.entries()){
    const pos=6+i*16, offset=ico.readUInt32LE(pos+12);
    const png=ico.subarray(offset,offset+ico.readUInt32LE(pos+8));
    assert.equal(ico[pos]||256,size);
    assert.equal(ico[pos+1]||256,size);
    assert.equal(ico.readUInt16LE(pos+6),32);
    assert.equal(png.readUInt32BE(16),size);
    assert.equal(png.readUInt32BE(20),size);
    assert.equal(png[25],6,'RGBA');
    if(size===256)assert.deepEqual(png,bytes('ui/assets/notifications/lume.png'));
  }
  for(const [name,n] of [['Square150x150Logo',150],['Square44x44Logo',44],['StoreLogo',50]]){
    const img=bytes('packaging/notification-identity/Assets/'+name+'.png');
    assert.equal(img.readUInt32BE(16),n);
    assert.equal(img.readUInt32BE(20),n);
    assert.equal(img[25],6);
  }
});

test('Homeward PCM and assets are original and retain old lookup keys',()=>{
  const wav=bytes('ui/assets/notifications/off-work-squidward.wav');
  assert.equal(sha(wav),'7b58e492cd11c59d02d95a331b05f5f76712519e95b552de584d95c457faa56e');
  assert.equal(wav.readUInt32LE(40)/wav.readUInt32LE(28),6.5);
  assert.doesNotMatch(read('ui/clock.css'),/@font-face|assets\/fonts/);
  assert.doesNotMatch(read('ui/music.js'),/mediastyle\/lv-icon/);
  assert.match(read('ui/island-notifications.js'),/squidward.*归航.*Homeward/);
});
