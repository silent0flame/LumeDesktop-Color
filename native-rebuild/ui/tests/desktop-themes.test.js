import test from 'node:test';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import {readFile} from 'node:fs/promises';
import {createBridge} from '../bridge.js';
import {createStyleCoordinator} from '../desktop-style.js';
import {createThemeEnvironment,readThemeFile,validDesktopTheme} from '../desktop-themes.js';
import {glassComponents,glassDefaults} from '../glass-settings-protocol.js';
import {createBrowserHarness,createFixturePage} from './component-settings-browser.mjs';

const glass=()=>({version:1,type:'glass-settings-state',saved:true,
  components:Object.fromEntries(glassComponents.map(id=>[id,glassDefaults()]))});
const theme=()=>({version:1,name:'暮光',components:{
  clock:{material:'acrylic',style:'cityCard',scale:110,palette:{acrylicColor:0x513737,acrylicOpacity:52}},
  spectrum:{style:'waves',scale:140,followCover:true},dock:{material:'none',edge:'left'}},
  wallpapers:[{slot:0,id:'mount-21',fit:'contain'}],accent:{enabled:true,strength:30,targets:['dock','clock']}});

test('theme JSON accepts only versioned appearance data and rejects arbitrary commands or addresses',async()=>{
  const valid=theme();
  assert.deepEqual(await readThemeFile(new Blob([JSON.stringify(valid)])),valid);
  await assert.rejects(readThemeFile(new Blob([' '.repeat(32769)])));
  await assert.rejects(readThemeFile(new Blob(['{'])));
  for(const mutate of [
    v=>v.version=2,v=>v.name=' ',v=>v.name='D:\\files',v=>v.file='private',
    v=>v.components.notes={material:'none'},v=>v.components.spectrum.style='reset',
    v=>v.components.clock.scale=151,v=>v.components.clock.enabled=true,
    v=>v.components.clock.palette.acrylicColor=0x1000000,v=>v.components.clock.palette.path='C:/',
    v=>v.components.dynamicIsland={material:'none',paint:{mode:'url'}},
    v=>v.components.dynamicIsland={material:'none',leftWidget:18},
    v=>v.components.dock={material:'liquid-glass',palette:{tintRed:1,tintGreen:2,tintBlue:3,tintAlpha:.99999}},
    v=>v.components.dock.launchpadEnabled=true,v=>v.components.dock.edge='left|reset',
    v=>v.wallpapers.push(v.wallpapers[0]),v=>v.wallpapers[0].id='https://fake',
    v=>v.wallpapers[0].id='COM1.bmp',v=>v.wallpapers[0].id='unusable.',
    v=>v.wallpapers[0].volume=100,v=>v.accent.targets.push('dock'),v=>v.accent.strength=250,
    v=>v.components=JSON.parse('{"__proto__":{"enabled":true}}'),
  ]){
    const copy=structuredClone(valid);mutate(copy);
    assert.equal(validDesktopTheme(copy),false,String(mutate));
  }
});

test('theme switch follows style profiles, omits personal content, rolls back failures and reports missing widgets',async()=>{
  for(const fail of [false,true]){
    const host={clock:{type:'settings',clock:{enabled:false,style:'simple',scale:110,material:'acrylic',x:98,y:126}},
      spectrum:{type:'spectrum-state',style:'pulse',scale:100,followCover:false,enabled:true},
      countdown:{type:'countdown-state',material:'none',title:'private',date:19995,style:'1'}};
    const surfaces=glass(),commands=[];
    const bridge=createBridge({postMessage(command){
      commands.push(command);
      if(command.scope==='glass-settings'){
        if(!fail)Object.assign(surfaces.components.clock,command.values.clock);
        coordinator.receive({...structuredClone(surfaces),paletteSaved:!fail,paletteId:command.paletteId});
        return;
      }
      const [,id,key,value]=command.split('|'),m=host[id],prefs=m.clock??m;
      if(id==='clock'&&key==='style')Object.assign(prefs,value==='simple'?
        {material:'acrylic',scale:110}:{material:'none',scale:90});
      prefs[key==='size'?'scale':key]=key==='followCover'?value==='true':['scale','size'].includes(key)?Number(value):value;
      coordinator.receive({...m,result:'applied',saved:true});
    }});
    const coordinator=createStyleCoordinator({bridge,timeout:100});
    coordinator.receive(structuredClone(surfaces));
    Object.values(host).forEach(coordinator.receive);
    const before=coordinator.capture();
    assert.deepEqual(before.countdown,{material:'none',style:'1'});
    assert.deepEqual(Object.keys(before.clock).sort(),['material','palette','scale','style']);
    const result=await coordinator.applyTheme(theme().components);
    assert.deepEqual(result.skipped,['dock']);
    assert.equal(result.status,fail?'failed':'applied');
    if(fail)assert.deepEqual(coordinator.capture(),before);
    else{
      assert.deepEqual(coordinator.capture().clock,theme().components.clock);
      assert.deepEqual(coordinator.capture().spectrum,theme().components.spectrum);
      assert.equal(commands.at(-1).action,'palette');
      assert.equal(host.clock.clock.enabled,false);
    }
    await assert.rejects(coordinator.applyTheme({clock:{material:'none',enabled:true}}));
  }
});

test('themes resolve local wallpapers by primary display, skip missing, rotating and non-media sources, confirm accent',async()=>{
  const sent=[];
  const message={type:'wallpaper-state',revision:1,status:'idle',displays:[
    {id:'8',primary:false,state:'playing',wallpaperId:'custom-1',fit:'cover'},
    {id:'7',primary:true,state:'playing',wallpaperId:'custom-2',fit:'cover'}]};
  const env=createThemeEnvironment(createBridge({postMessage(cmd){
    sent.push(cmd);
    if(cmd.scope==='glass-settings'){
      env.receive({type:'wallpaper-accent-state',enabled:false,targets:[],strength:50,color:0xabcdee,saved:true});
      env.receive({...cmd,type:'wallpaper-accent-state',saved:true});
    }
    else{
      Object.assign(message.displays[1],{wallpaperId:cmd.id,fit:cmd.value});
      env.receive({...message,revision:++message.revision});
    }
  }}),100);
  env.receive({...message,library:[{id:'custom-1',title:'personal',kind:'image',url:'private'}],
    folderItems:[{id:'mount-21',kind:'video'},{id:'mount-22',kind:'web'}],folders:{loaded:true,scanning:false,rotations:[{display:'8'}]}});
  env.receive({type:'wallpaper-accent-state',enabled:false,targets:[],strength:50,color:0});
  assert.equal(env.capture().wallpapers[0].id,'custom-2');
  assert.equal(JSON.stringify(env.capture()).includes('private'),false);
  const target=theme();
  target.wallpapers.push({slot:1,id:'custom-1',fit:'cover'},{slot:2,id:'missing',fit:'cover'});
  assert.deepEqual(await env.apply(target),{linked:true,missing:[2,3]});
  assert.deepEqual(sent.map(x=>x.action),['applyLocal','wallpaperAccent']);
  assert.equal(sent[0].value,'contain');
  assert.equal(sent[0].display,'7');
  for(const id of ['absent','mount-22']){
    target.wallpapers=[{slot:0,id,fit:'contain'}];
    assert.deepEqual((await env.apply(target)).missing,[1]);
  }
  assert.equal(sent.length,2);
});

test('a cold theme switch waits for one local scan and never retargets a reconnected display',async()=>{
  for(const reconnect of [false,true]){
    const sent=[],target=theme();
    target.accent=null;
    const display={id:'2',primary:true,state:'stopped',wallpaperId:'',fit:'cover'};
    const message={type:'wallpaper-state',revision:1,status:'idle',displays:[display]};
    const env=createThemeEnvironment(createBridge({postMessage(cmd){
      sent.push(cmd.action);
      if(cmd.action==='scanFolders'){
        env.receive({...message,revision:2,folders:{scanning:true,loaded:false,rotations:[]}});
        if(reconnect)display.id='3';
        env.receive({...message,revision:3,folders:{scanning:false,loaded:true,rotations:[]},
          folderItems:[{id:'mount-21',kind:'image'}]});
      }else{
        Object.assign(display,{state:'playing',wallpaperId:cmd.id,fit:cmd.value});
        env.receive({...message,revision:4});
      }
    }}),100);
    env.receive({...message,folders:{scanning:false,loaded:false,rotations:[]},folderItems:[]});
    assert.deepEqual(await env.apply(target),{linked:true,missing:reconnect?[1]:[]});
    assert.deepEqual(sent,reconnect?['scanFolders']:['scanFolders','applyLocal']);
  }
});

test('desktop themes save, export, import without applying, persist and delete in the manager',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:50000,
},async()=>{
  const harness=await createBrowserHarness(fileURLToPath(new URL('../../../build-artifacts/native-rebuild/color-review/themes-browser',import.meta.url)));
  try{
    const {page,context,report}=await createFixturePage(harness,{width:680,height:840});
    try{
      const click=selector=>page.locator(selector).first().click();
      await page.evaluate(m=>window.componentFixture.receive(m),glass());
      await click('[data-view="desktopBeauty"]');
      const name='靛蓝 🌌';
      await page.locator('[data-theme-name]').fill(name);
      await click('[data-theme-save]');
      const [download]=await Promise.all([page.waitForEvent('download'),click('[data-theme-export]')]);
      const file=await readFile(await download.path());
      const parsed=JSON.parse(file.toString('utf8'));
      assert.equal(parsed.name,name);assert.equal(validDesktopTheme(parsed),true);
      await click('[data-theme-remove]');await click('[data-theme-confirm]');
      assert.equal(await page.locator('[data-theme-index]').count(),0);
      await page.locator('[data-theme-file]').setInputFiles({name:'theme.json',mimeType:'application/json',buffer:file});
      await page.locator('[data-theme-apply]').waitFor();
      assert.match(await page.locator('[data-theme-status]').textContent(),/尚未应用/);
      await page.clock.resume();await page.reload();await page.waitForFunction(()=>window.componentFixture?.ready);
      await page.evaluate(m=>window.componentFixture.receive(m),glass());
      await click('[data-view="desktopBeauty"]');
      assert.equal(await page.locator('.theme-label b').textContent(),name);
      assert.equal(await page.evaluate(()=>window.componentFixture.commands.some(cmd=>cmd.action==='apply'||cmd.action==='palette')),false);
      await click('[data-theme-apply]');
      await page.waitForFunction(()=>document.querySelector('[data-theme-status]').textContent.includes('已应用'));
      assert.equal(await page.locator('[data-themes]').evaluate(el=>el.scrollWidth>el.clientWidth+1),false);
      assert.deepEqual(report.errors,[]);assert.deepEqual(report.remoteRequests,[]);
    }finally{await context.close();}
  }finally{await harness.close();}
});
