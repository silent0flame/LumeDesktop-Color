import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import {tmpdir} from 'node:os';
import {createBridge,validHostMessage} from '../bridge.js';
import {accentTargets} from '../glass-settings-protocol.js';
import {wallpaperAccentMarkup} from '../wallpaper-accent.js';
import {createBrowserHarness,createFixturePage} from './component-settings-browser.mjs';

test('wallpaper sync lists exactly the supported targets and never writes a sampled color',()=>{
  const markup=wallpaperAccentMarkup();
  assert.deepEqual([...markup.matchAll(/data-accent-target="(\w+)"/g)].map(m=>m[1]),accentTargets);
  assert.match(markup,/data-accent-enabled disabled/);
  const sent=[];
  const bridge=createBridge({postMessage:m=>sent.push(m)});
  const changes={enabled:true,strength:0,targets:accentTargets};
  assert.equal(bridge.glassSettings('wallpaperAccent',changes),true);
  assert.equal(bridge.glassSettings('wallpaperAccent',{...changes,color:0}),false);
  assert.deepEqual(sent,[{version:1,scope:'glass-settings',action:'wallpaperAccent',...changes}]);
});

test('wallpaper sync waits for a matching reply, keeps unchecked targets and rolls back failed saves',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:45000
},async()=>{
  const harness=await createBrowserHarness(path.join(tmpdir(),'lume-wallpaper-accent',String(process.pid)));
  try{
    const {page,context,report}=await createFixturePage(harness,{width:680,height:800});
    try{
      const get=selector=>page.locator(selector).first();
      const toggle=get('[data-accent-enabled]'),slider=get('[data-accent-strength]');
      const target=id=>get('[data-accent-target="'+id+'"]');
      const message={type:'wallpaper-accent-state',version:1,color:null,enabled:false,
        strength:45,targets:['clock','dock'],saved:true};
      const send=async changes=>{
        const m={...message,...changes};
        assert.ok(validHostMessage(m));
        await page.evaluate(value=>window.componentFixture.receive(value),m);
      };
      const commands=()=>page.evaluate(()=>window.componentFixture.commands.filter(x=>x?.action==='wallpaperAccent'));
      await get('[data-view="desktopBeauty"]').click();
      assert.ok(await toggle.isDisabled());
      await send({});
      assert.equal(await toggle.isChecked(),false);
      await get('[data-wallpaper-accent] summary').click();
      await toggle.click();
      assert.deepEqual(await commands(),[{scope:'glass-settings',action:'wallpaperAccent',version:1,
        enabled:true,strength:45,targets:['dock','clock']}]);
      await send({color:0});
      assert.ok(await toggle.isDisabled());
      assert.ok(await toggle.isChecked());
      assert.ok(await get('[data-theme-save]').evaluate(b=>!!b.closest('[inert]')));
      assert.match(await get('[data-accent-color]').textContent(),/#000000/);
      Object.assign(message,{enabled:true,color:0});
      await send({});
      assert.equal(await toggle.isDisabled(),false);
      assert.equal(await get('[data-theme-save]').evaluate(b=>!!b.closest('[inert]')),false);
      await target('dock').click();
      assert.deepEqual((await commands()).at(-1).targets,['clock']);
      message.targets=['clock'];
      await send({});
      await target('clock').click();
      assert.equal((await commands()).length,2);
      assert.ok(await target('clock').isChecked());
      assert.match(await get('[data-accent-feedback]').textContent(),/请至少选择/);
      await slider.press('Home');
      assert.equal((await commands()).at(-1).strength,0);
      message.strength=0;
      await send({});
      assert.equal(await get('[data-wallpaper-accent] output').textContent(),'0%');
      await get('[data-beauty-tab="widgets"]').click();
      message.color=0xabcd;
      await send({});
      await get('[data-beauty-tab="desktopBeauty"]').click();
      assert.match(await get('[data-accent-color]').textContent(),/#00ABCD/);
      assert.equal(await target('dock').isChecked(),false);
      assert.ok(await target('clock').isChecked());
      assert.equal(await slider.inputValue(),'0');
      await toggle.click();
      await send({saved:false});
      assert.ok(await toggle.isChecked());
      assert.match(await get('[data-accent-feedback]').textContent(),/保存失败/);
      await toggle.click();
      await page.clock.runFor(6100);
      assert.ok(await toggle.isChecked());
      assert.equal(await toggle.isDisabled(),false);
      assert.match(await get('[data-accent-feedback]').textContent(),/未能保存/);
      await toggle.click();
      await send({enabled:false});
      assert.equal(await toggle.isChecked(),false);
      assert.equal((await commands()).length,6);
      assert.deepEqual(report.errors,[]);
      assert.deepEqual(report.remoteRequests,[]);
    }finally{await context.close();}
  }finally{await harness.close();}
});
