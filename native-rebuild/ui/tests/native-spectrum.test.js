import test from 'node:test';
import assert from 'node:assert/strict';
import {widgets} from '../catalog.js';
import {createBridge,validHostMessage} from '../bridge.js';
import {initialState,reduce} from '../state.js';
import {card} from '../pages.js';
import {spectrumPage,spectrumStatus} from '../spectrum.js';

const message=(fields={})=>({version:1,type:'spectrum-state',enabled:false,running:false,locked:false,
  material:'none',materialStatus:'inactive',loadStatus:'fresh',error:'',width:880,height:120,
  result:'snapshot',saved:false,style:'pulse',scale:100,pulse:{barWidth:8,barGap:2},blocks:{barWidth:9,barGap:1},waves:{barWidth:5,barGap:1},color:'#ffffff',instance:1,instances:1,...fields});

test('the spectrum widget sits right after music',()=>{
  const ids=widgets.filter(item=>!item.hidden).map(item=>item.id);
  assert.equal(ids[ids.indexOf('music')+1],'spectrum');
  const html=card(widgets.find(item=>item.id==='spectrum'),initialState(),true);
  assert.match(html,/音频频谱/);
  assert.match(html,/data-action="spectrum-toggle"/);
});

test('spectrum state carries the blocks style settings',()=>{
  assert.equal(validHostMessage(message()),true);
  assert.equal(validHostMessage(message({width:2640,height:600,scale:300,style:'blocks',blocks:{barWidth:24,barGap:0}})),true);
  assert.equal(validHostMessage(message({style:'waves',waves:{barWidth:24,barGap:12}})),true);
  for(const fields of [{material:'liquid-glass'},{style:'ripples'},{waves:{barWidth:1,barGap:1}},{scale:49},{scale:301},{pulse:{barWidth:1,barGap:2}},
    {blocks:{barWidth:25,barGap:1}},{blocks:{barWidth:9,barGap:13}},{pulse:{barWidth:8}},{barWidth:9},
    {width:199},{height:59},{width:2641},{extra:true},{error:'other'}])
    assert.equal(validHostMessage(message(fields)),false,JSON.stringify(fields));
  const state=reduce(initialState(),{type:'host',message:message({enabled:true,running:true,style:'blocks',scale:150,blocks:{barWidth:12,barGap:3},result:'applied',saved:true,loadStatus:'loaded'})});
  assert.deepEqual(state.spectrum,{enabled:true,running:true,locked:false,width:880,height:120,style:'blocks',scale:150,color:'#ffffff',followCover:false,instance:1,instances:1,
    pulse:{barWidth:8,barGap:2},blocks:{barWidth:12,barGap:3},waves:{barWidth:5,barGap:1}});
  assert.equal(state.spectrumStatus,'saved');
  const failed=reduce(initialState(),{type:'host',message:message({error:'runtime'})});
  assert.equal(failed.spectrumStatus,'error');
  assert.match(spectrumStatus(failed),/声音输出设备/);
});

test('cover color is optional per instance and accepted only as a boolean',()=>{
  const sent=[],bridge=createBridge({postMessage:value=>sent.push(value)});
  for(const followCover of [true,false]){
    const snapshot=message({followCover,instance:2,instances:2});
    assert.ok(validHostMessage(snapshot));
    const state=reduce(initialState(),{type:'host',message:snapshot});
    assert.equal(state.spectrum.followCover,followCover);
    assert.match(spectrumPage(state),/data-action="spectrum-followCover"/);
    assert.ok(bridge.send('spectrum','followCover',followCover));
    assert.equal(sent.at(-1),'v1|spectrum|followCover|'+followCover);
  }
  for(const followCover of [0,'false',null]){
    assert.equal(validHostMessage(message({followCover})),false);
    assert.equal(bridge.send('spectrum','followCover',followCover),false);
  }
});

test('the settings page offers style, size, bar width and spacing sliders',()=>{
  const state=reduce(initialState(),{type:'host',message:message()});
  const html=spectrumPage(state,'settings');
  assert.match(html,/音频样式/);assert.match(html,/样式一/);
  assert.match(html,/组件大小/);assert.match(html,/线条宽度/);assert.match(html,/线条间隔/);
  assert.match(html,/id="spectrum-size" type="range"[^>]*data-numeric-key="size"[^>]*min="50" max="300"[^>]*value="100"/);
  assert.match(html,/id="spectrum-bar-width" type="range"[^>]*data-numeric-key="pulse.barWidth"[^>]*value="8"/);
  assert.match(html,/id="spectrum-bar-gap" type="range"[^>]*data-numeric-key="pulse.barGap"[^>]*min="0" max="12"[^>]*value="2"/);
  // The sliders edit the style in use; 样式二 keeps its own numbers.
  const second=spectrumPage(reduce(initialState(),{type:'host',message:message({style:'blocks'})}),'settings');
  assert.match(second,/data-numeric-key="blocks.barWidth"[^>]*value="9"/);
  assert.match(html,/data-action="spectrum-reset"/);
});

test('motion settings accept complete per-style values and fall back to 100% for older snapshots',()=>{
  const sent=[],bridge=createBridge({postMessage:value=>sent.push(value)});
  const motion={sensitivity:156,amplitude:88,fallSpeed:125};
  for(const style of ['pulse','blocks','waves']){
    const bar={...message()[style],...motion};
    const snapshot=message({style,[style]:bar});
    assert.ok(validHostMessage(snapshot));
    const html=spectrumPage(reduce(initialState(),{type:'host',message:snapshot}));
    for(const [key,value] of Object.entries(motion)){
      assert.match(html,new RegExp('data-numeric-key="'+style+'[.]'+key+'"[^>]*min="50" max="200"[^>]*value="'+value+'"'));
      for(const percent of [50,100,200]){
        assert.ok(bridge.send('spectrum',style,key,percent));
        assert.equal(sent.at(-1),['v1','spectrum',style,key,percent].join('|'));
      }
      for(const bad of [49,201,75.5,'100',null]){
        assert.equal(validHostMessage(message({[style]:{...bar,[key]:bad}})),false);
        assert.equal(bridge.send('spectrum',style,key,bad),false);
      }
    }
    assert.equal(validHostMessage(message({[style]:{...message()[style],amplitude:70}})),false);
  }
  const old=spectrumPage(reduce(initialState(),{type:'host',message:message()}));
  assert.equal((old.match(/data-numeric-key="pulse\.(sensitivity|amplitude|fallSpeed)"[^>]*value="100"/g)||[]).length,3);
});

test('spectrum responds to a slider, a numeric input, style changes and a failed save',{
  skip:process.env.LUME_UI_BROWSER_TESTS!=='1',timeout:45000,
},async()=>{
  const {createBrowserHarness,createFixturePage}=await import('./component-settings-browser.mjs');
  const harness=await createBrowserHarness(process.env.LUME_SPECTRUM_TEST_OUTPUT);
  try {
    for(const viewport of [{width:1280,height:720},{width:680,height:864}]){
      const {page,context,report}=await createFixturePage(harness,viewport);
      try {
        const host=fields=>{
          const snapshot=message(fields);
          assert.ok(validHostMessage(snapshot),'fixture must match spectrum state protocol');
          return page.evaluate(m=>componentFixture.receive(m),snapshot);
        };
        const last=()=>page.evaluate(()=>componentFixture.commands.filter(s=>typeof s==='string'&&s.startsWith('v1|spectrum|')).at(-1));
        await host({});
        await page.evaluate(()=>componentFixture.navigate('spectrum'));
        const cover=page.locator('[data-action="spectrum-followCover"]');
        await cover.click();
        assert.equal(await last(),'v1|spectrum|followCover|true');
        const applied={result:'applied',saved:true,loadStatus:'loaded',followCover:true};
        await host(applied);
        assert.equal(await cover.getAttribute('aria-checked'),'true');
        const slider=page.locator('#spectrum-sensitivity');
        await slider.press('ArrowRight');
        assert.equal(await last(),'v1|spectrum|pulse|sensitivity|101');
        const values={sensitivity:101,amplitude:100,fallSpeed:100};
        await host({...applied,pulse:{...message().pulse,...values}});
        const number=page.locator('#spectrum-amplitude-number');
        await number.fill('135');await number.press('Enter');
        assert.equal(await last(),'v1|spectrum|pulse|amplitude|135');
        await host({...applied,pulse:{...message().pulse,...values,amplitude:135}});
        await host({style:'waves',followCover:true,waves:{...message().waves,...values,sensitivity:125,amplitude:94,fallSpeed:80}});
        assert.equal(await cover.getAttribute('aria-checked'),'true');
        assert.equal(await slider.inputValue(),'125');
        assert.equal(await number.inputValue(),'94');
        const fall=page.locator('#spectrum-fall-speed');
        assert.equal(await fall.inputValue(),'80');
        assert.ok(await page.locator('.settings-body').evaluate(el=>el.scrollWidth<=el.clientWidth+1));
        if(process.env.LUME_SPECTRUM_TEST_OUTPUT)
          await page.screenshot({path:harness.output+'/spectrum-'+viewport.width+'.png'});
        await fall.press('End');
        assert.equal(await last(),'v1|spectrum|waves|fallSpeed|200');
        await host({...applied,saved:false,error:'save',style:'waves',waves:{...message().waves,...values,fallSpeed:80}});
        assert.equal(await fall.inputValue(),'80');
        assert.deepEqual(report.errors,[]);
      }finally{await context.close();}
    }
  }finally{await harness.close();}
});

test('spectrum commands are exact',()=>{
  const sent=[];const bridge=createBridge({postMessage:value=>sent.push(value)});
  assert.equal(bridge.send('spectrum','enabled',true),true);
  assert.equal(bridge.send('spectrum','blocks','barWidth',9),true);
  assert.equal(bridge.send('spectrum','blocks','barGap',0),true);
  assert.equal(bridge.send('spectrum','reset'),true);
  assert.equal(bridge.send('spectrum','style','pulse'),true);
  assert.equal(bridge.send('spectrum','size',300),true);
  assert.equal(bridge.send('spectrum','pulse','barGap',12),true);
  assert.equal(bridge.send('spectrum','style','waves'),true);
  assert.equal(bridge.send('spectrum','waves','barWidth',5),true);
  assert.deepEqual(sent,['v1|spectrum|enabled|true','v1|spectrum|blocks|barWidth|9','v1|spectrum|blocks|barGap|0','v1|spectrum|reset',
    'v1|spectrum|style|pulse','v1|spectrum|size|300','v1|spectrum|pulse|barGap|12','v1|spectrum|style|waves','v1|spectrum|waves|barWidth|5']);
  for(const parts of [['enabled','true'],['blocks','barWidth','9'],['blocks','barWidth',1.5],['blocks','size',9],
    ['style','ripples'],['size',49],['size','100'],['material','liquid-glass'],['reset',true]])
    assert.equal(bridge.send('spectrum',...parts),false,JSON.stringify(parts));
});
