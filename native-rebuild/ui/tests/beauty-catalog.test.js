import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {glassComponents,glassDefaults,validGlassSettingsCommand} from '../glass-settings-protocol.js';
import {createStyleCoordinator,surfaceIds,styleIds} from '../desktop-style.js';
import {createBridge,validHostMessage} from '../bridge.js';
import {initialState} from '../state.js';
import {searchBuiltins} from '../catalog.js';
import {createBrowserHarness,createFixturePage} from './component-settings-browser.mjs';

const glassState=()=>({type:'glass-settings-state',version:1,saved:true,
  components:Object.fromEntries(glassComponents.map(id=>[id,glassDefaults()]))});
const style={color:'#123456',material:'acrylic',strength:65,transparent:true};
const paint={mode:'cover',from:0,to:0xffffff,direction:2};
function fixture(fail=''){
  let coordinator;
  const messages=[],glass=glassState(),host={};
  for(const id of styleIds)host[id]={type:id+'-state',material:'liquid-glass',enabled:false,instance:1};
  host.taskbar={type:'taskbar-state',revision:1,transparentTaskbar:false,enabled:true};
  host.music.type='music-desktop-state';
  host.clock.type='settings';host.calendar.type='calendar-settings';
  Object.assign(host.dynamicIsland,{paint,tint:1234});
  const bridge=createBridge({postMessage(command){
    messages.push(command);
    queueMicrotask(()=>{
      if(command.scope==='glass-settings'){
        if(fail!=='glass')for(const [id,changes] of Object.entries(command.values))Object.assign(glass.components[id],changes);
        const ack={...glass,paletteId:command.paletteId,paletteSaved:fail!=='glass'};
        assert.ok(validHostMessage(ack));
        coordinator.receive(structuredClone(ack));
        return;
      }
      const [id,key,raw]=typeof command==='string'?command.split('|').slice(1):
        command.scope==='music-desktop'?['music','material',command.value]:['dynamicIsland','paint',command.paint];
      if(id==='taskbar'){
        Object.assign(host.taskbar,{transparentTaskbar:raw==='true',revision:host.taskbar.revision+1,effectStatus:'applied'});
      }else if(id!==fail)host[id][key]=key==='tint'?Number(raw):raw;
      const failed=fail===id&&(id!=='taskbar'||host.taskbar.transparentTaskbar);
      coordinator.receive({...host[id],saved:!failed,error:failed?'save':'',result:'applied'});
    });
  }});
  coordinator=createStyleCoordinator({bridge,timeout:300});
  coordinator.receive(structuredClone(glass));
  Object.values(host).forEach(m=>coordinator.receive({...m}));
  return {coordinator,host,messages,glass};
}
test('unified style commits one color batch and restores original module settings without toggles',async()=>{
  const {coordinator,host,messages,glass}=fixture();
  const original=structuredClone(host);
  assert.equal((await coordinator.apply(styleIds,style)).status,'applied');
  assert.equal(host.taskbar.transparentTaskbar,true);
  for(const id of surfaceIds){
    assert.equal(host[id].material,'acrylic');
    assert.equal(host[id].enabled,false);
    assert.equal(glass.components[id].acrylicColor,0x123456);
    assert.equal(glass.components[id].acrylicOpacity,65);
  }
  assert.equal(host.dynamicIsland.paint.mode,'solid');
  assert.equal(messages.filter(m=>m.scope==='glass-settings').length,1);
  assert.equal((await coordinator.restore()).status,'restored');
  for(const id of surfaceIds)assert.deepEqual(host[id],original[id]);
  assert.equal(host.taskbar.transparentTaskbar,false);
  assert.deepEqual(glass,glassState());
});
test('style rejects bad color batches and excludes experimental scopes',()=>{
  assert.equal(searchBuiltins('统一外观')[0].view,'desktopBeauty');
  for(const values of [{},{radial:{acrylicColor:0,acrylicOpacity:1}},{clock:{acrylicColor:0,acrylicOpacity:101}},
    {dock:{tintRed:1,tintGreen:0,tintBlue:0,tintAlpha:2}},{dock:{enabled:true}}])
    assert.equal(validGlassSettingsCommand('palette',{paletteId:1,values}),false);
});
test('taskbar failure after writing its preference restores the original value',async()=>{
  const {coordinator,host,messages}=fixture('taskbar');
  assert.equal((await coordinator.apply(['taskbar'],style)).status,'failed');
  assert.equal(host.taskbar.transparentTaskbar,false);
  assert.equal(messages.length,2);
});
test('player snapshots never replace the music widget, and manual material changes prevent undo',async()=>{
  const {coordinator,host}=fixture();
  coordinator.receive({type:'music-state'});
  assert.equal(coordinator.ready('music'),true);
  assert.equal((await coordinator.apply(['music'],{...style,material:'liquid-glass'})).status,'applied');
  coordinator.receive({...host.music,material:'frosted-glass'});
  assert.equal(coordinator.canUndo,false);
});
test('failed component or palette rolls back, and a different instance never inherits an undo',async()=>{
  for(const id of ['calendar','glass']){
    const {coordinator,host}=fixture(id);
    const before=structuredClone(host);
    assert.equal((await coordinator.apply(['dock','dynamicIsland','calendar'],style)).status,'failed');
    assert.deepEqual(host,before);
  }
  const {coordinator,host,glass}=fixture();
  await coordinator.apply(['calendar'],{...style,material:'liquid-glass'});
  assert.equal(glass.components.calendar.tintAlpha,.65);
  assert.equal(glass.components.calendar.tintGreen,0x34);
  coordinator.receive({...host.calendar,instance:2});
  assert.equal(coordinator.canUndo,false);
  assert.equal((await coordinator.restore()).status,'changed');
});
test('desktop styles navigation, scope selection, native acknowledgements and undo',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:70000
},async()=>{
  const harness=await createBrowserHarness(fileURLToPath(new URL('../../../build-artifacts/native-rebuild/color-review/beauty-browser',import.meta.url)));
  try{
    for(const width of [1280,680,980]){
      const {page,context,report}=await createFixturePage(harness,{width,height:820});
      try{
        const defaults=initialState();
        const snapshot={version:1,result:'snapshot',saved:false,error:'',loadStatus:'loaded'};
        const extras=['dock','moments','pomodoro','countdown','todayTodo'].map(id=>({
          ...defaults[id],...snapshot,type:id+'-state',materialStatus:'inactive',...(id==='todayTodo'?{color:'#ffffff'}:{})}));
        extras.push({...snapshot,type:'music-desktop-state',enabled:false,running:false,locked:false,stopped:false,
          material:'liquid-glass',width:420,height:180,smtc:{registered:false,status:'inactive'}},
          {...defaults.dynamicIsland,...snapshot,type:'dynamicIsland-state',enabled:true,running:true});
        for(const m of extras)assert.ok(validHostMessage(m),m.type);
        await page.evaluate(({glass,extras,width})=>{
          const f=window.componentFixture;
          if(width===980){
            const settings=f.received.find(m=>m.type==='app-settings-state');
            f.receive({...settings,language:'en',revision:settings.revision+3});
            document.documentElement.dataset.uiTheme='light-blue';
          }
          f.receive(glass);
          extras.forEach(m=>f.receive(m));
          const original=window.chrome.webview.postMessage;
          window.chrome.webview.postMessage=cmd=>{
            if(cmd?.scope==='glass-settings'&&cmd.action==='palette'){
              for(const [id,fields] of Object.entries(cmd.values))Object.assign(glass.components[id],fields);
              queueMicrotask(()=>f.receive({...structuredClone(glass),paletteId:cmd.paletteId,paletteSaved:true}));
            }else if(cmd?.action==='setMaterial'||typeof cmd==='string'&&/\|(material|transparent)\|/.test(cmd)){
              const [,id,key,value]=typeof cmd==='string'?cmd.split('|'):['','music','material',cmd.value];
              const type=({clock:'settings',calendar:'calendar-settings',music:'music-desktop-state'})[id]||id+'-state';
              const next=structuredClone(f.received.findLast(m=>m.type===type));
              if(id==='taskbar'){
                next.transparentTaskbar=value==='true';
                next.revision++;
              }else{
                (next[id]??next)[key]=value;
                next.saved=true;
                if('result' in next)next.result='applied';
              }
              queueMicrotask(()=>f.receive(next));
            }else original(cmd);
          };
        },{glass:glassState(),width,extras});
        const click=s=>page.locator(s).first().click();
        await click('[data-view="desktopBeauty"]');
        const check=async name=>{
          await page.clock.runFor(360);
          await page.evaluate(()=>document.getAnimations().forEach(a=>{
            if(Number.isFinite(a.effect?.getComputedTiming().endTime))a.finish();
          }));
          await page.screenshot({path:path.join(harness.output,`${name}-${width}.png`)});
          assert.deepEqual(await page.evaluate(()=>Array.from(document.querySelectorAll('.beauty-root,.module-tab,.beauty-scroll,.beauty-heading,.style-editor,.style-scene,.beauty-cards,.beauty-cards .OpenButton'))
            .filter(el=>el.scrollWidth>el.clientWidth+2||el.classList.contains('OpenButton')&&el.scrollHeight>el.clientHeight+2).map(el=>el.className)),[]);
        };
        await click('[data-style-color="#216c65"]');
        assert.equal(await page.locator('[data-style-id]:checked').count(),styleIds.length);
        await check('overview');
        await click('.style-scope summary');
        if(width!==980){
          await click('[data-style-pick="none"]');
          await click('[data-style-id="dynamicIsland"]');
        }
        await check('scope');
        await click('[data-style-apply]');
        await page.locator('[data-style-undo]:enabled').waitFor({timeout:3000});
        const readStored=()=>page.evaluate(()=>JSON.parse(localStorage.getItem('lume.desktop.style.v1')));
        assert.deepEqual((await readStored()).ids,width===980?styleIds:['dynamicIsland']);
        await click('[data-style-undo]');
        await page.locator('[data-style-undo]:disabled').waitFor({timeout:3000});
        assert.equal(await readStored(),null);
        await click('[data-beauty-tab="widgets"]');await check('widgets');
        await click('[data-beauty-tab="labs"]');await check('labs');
        await click('[data-action="back"]');
        await page.locator('[data-studio]').waitFor();
        assert.equal(await page.locator('[data-style-color="#216c65"]').getAttribute('aria-pressed'),'true');
        if(width===1280){
          await click('[data-style-apply]');
          await page.locator('[data-style-undo]:enabled').waitFor({timeout:3000});
          await page.clock.resume();
          await page.reload();
          await page.waitForFunction(()=>window.componentFixture?.ready);
          await click('[data-view="desktopBeauty"]');
          assert.equal(await page.locator('[data-style-custom]').inputValue(),'#216c65');
          assert.equal(await page.locator('[data-style-undo]').isDisabled(),true);
          assert.equal(await page.evaluate(()=>window.componentFixture.commands.some(cmd=>cmd?.action==='palette'||String(cmd).includes('|material|'))),false);
        }
        assert.deepEqual(report.errors,[]);
        assert.deepEqual(report.remoteRequests,[]);
      }finally{await context.close();}
    }
  }finally{await harness.close();}
});
