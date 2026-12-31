import {glassComponents,validGlassSettingsCommand} from './glass-settings-protocol.js';
import {validPaint} from './island-appearance.js';
import {validExpandedLayout} from './expanded-widgets.js';

export const surfaceIds=glassComponents.filter(id=>id!=='notes'&&id!=='radial');
export const styleIds=['taskbar',...surfaceIds];
const same=(a,b)=>typeof a==='object'&&a&&typeof b==='object'&&b?
  Object.keys(a).length===Object.keys(b).length&&Object.keys(a).every(k=>a[k]===b[k]):a===b;
const isMaterial=(id,value)=>['acrylic','liquid-glass','frosted-glass'].includes(value)||
  (value==='none'&&id!=='music')||(value==='solid'&&['calendar','todayTodo'].includes(id));
const scopeOf=m=>({settings:'clock','calendar-settings':'calendar','music-desktop-state':'music'})[m.type]||
  (m.type.endsWith('-state')&&m.type!=='music-state'?m.type.slice(0,-6):'');
const instance=m=>m.selectedCollectionId??m.instance??1;
const subset=(obj,keys)=>Object.fromEntries(keys.map(k=>[k,obj[k]]));

// Only fields that can be read back and set without a picker or a dialog.
// Never copy a host snapshot into a theme (it can contain private content).
const integer=(min,max)=>v=>Number.isInteger(v)&&v>=min&&v<=max;
const oneOf=(...options)=>v=>options.includes(v);
const bool=v=>typeof v==='boolean';
const compactWidget=v=>integer(0,30)(v)&&v!==18;
const fields={
  taskbar:{transparentTaskbar:bool},
  dock:{edge:oneOf('bottom','top','left','right'),positionMode:oneOf('center','left','right'),
    positionOffset:integer(0,50),bottomOffset:integer(0,160),iconScale:integer(50,120),iconSpacing:integer(4,24),
    reflection:bool,reflectionRatio:integer(0,100),reflectionTransparency:integer(0,100)},
  dynamicIsland:{shape:oneOf('standard','capsule'),size:oneOf('small','standard','large'),
    leftWidget:compactWidget,rightWidget:compactWidget,
    expandedLayout:validExpandedLayout,clockStyle:oneOf('simple','progress','digital','date','flip','pixel'),
    calendarStyle:oneOf('default','chinese-almanac'),countdownStyle:oneOf('standard','violet'),
    tint:integer(0,0x1000000),paint:validPaint,tintStrength:integer(0,100)},
  calendar:{theme:oneOf('spacious','split','todo','island','tile','grid','countdown','remaining')},
  clock:{style:oneOf('welfare','mond','insideDream','simple','largeDate','analogClassic','digitalCard','analogMinimal','analogSquare','cityCard'),
    scale:v=>integer(40,300)(v)&&v%10===0},
  organizer:{iconScale:integer(50,120),iconSpacing:integer(0,24),showNames:bool},
  weather:{style:oneOf('1','2','3','4')},performance:{style:oneOf('1','2','3')},
  pomodoro:{style:oneOf('1','2')},countdown:{style:oneOf('1','2','3')},moments:{style:oneOf('1','2')},
  spectrum:{style:oneOf('pulse','blocks','waves'),scale:integer(50,300),followCover:bool},
};
export const themeIds=[...styleIds,'spectrum'];
const paletteKeys=material=>material==='acrylic'?['acrylicColor','acrylicOpacity']:
  material==='liquid-glass'?['tintRed','tintGreen','tintBlue','tintAlpha']:[];
const record=value=>value&&typeof value==='object'&&!Array.isArray(value);
export function validThemeComponents(components){
  return !!record(components)&&Object.keys(components).length>0&&Object.entries(components).every(([id,p])=>{
    if(!themeIds.includes(id)||!record(p)||!Object.keys(p).length)return false;
    const surface=surfaceIds.includes(id),rules=fields[id]??{};
    if(surface&&!isMaterial(id,p.material))return false;
    return Object.entries(p).every(([key,value])=>{
      if(key==='material')return surface;
      if(key==='palette')return surface&&validGlassSettingsCommand('palette',{paletteId:1,values:{[id]:value}})&&
        paletteKeys(p.material).length===Object.keys(value).length&&
        Object.values(value).every(n=>Math.round(n*1000)/1000===n);
      return Object.hasOwn(rules,key)&&rules[key](value);
    });
  });
}

export function surfaceValues({material,color,strength}){
  if(!['liquid-glass','acrylic'].includes(material)||typeof color!=='string'||!/^#[0-9a-f]{6}$/i.test(color)||
     !Number.isInteger(strength)||strength<0||strength>100)throw new Error('Invalid style');
  const rgb=parseInt(color.slice(1),16);
  return material==='acrylic'?{acrylicColor:rgb,acrylicOpacity:strength}:
    {tintRed:rgb>>16,tintGreen:(rgb>>8)&255,tintBlue:rgb&255,tintAlpha:strength/100};
}

// Each widget keeps its own host preferences. Serialize the page commands,
// then save all tint channels together. Undo changes only fields we touched.
export function createStyleCoordinator({bridge,refresh=()=>{},timeout=8000}){
  const latest=new Map();
  let surfaces=null,waiting=null,undo=null,working=false,serial=0;
  function ready(id){
    const m=latest.get(id);
    if(!m||m.loadStatus==='failed'||m.loadStatus==='not-restored'||m.applying||m.pendingRecovery)return false;
    if(id==='spectrum')return fields.spectrum.style(m.style);
    return id==='taskbar'?typeof m.transparentTaskbar==='boolean':!!surfaces&&isMaterial(id,m.material);
  }
  function receive(m){
    const glass=m.type==='glass-settings-state';
    const id=glass?'glass':scopeOf(m);
    if(!glass&&!themeIds.includes(id))return;
    if(glass)surfaces=m.components;
    else {
      if(id==='taskbar'&&latest.get(id)?.revision>m.revision)return;
      const prefs=id==='calendar'?m.calendar??m:id==='clock'?m.clock??m:m;
      const state={instance:instance(m),enabled:prefs.enabled,material:prefs.material,loadStatus:m.loadStatus};
      for(const [key,valid] of Object.entries(fields[id]??{}))if(valid(prefs[key]))state[key]=prefs[key];
      if(id==='taskbar')Object.assign(state,subset(m,['applying','pendingRecovery','revision','transparentTaskbar']));
      const previous=latest.get(id);
      latest.set(id,state);
      if(!waiting&&!working&&same(previous,state))return;
    }
    if(waiting?.id===id){
      const {step,finish}=waiting;
      if(glass){
        if(m.paletteId===step.token)finish(m.paletteSaved&&m.saved&&Object.entries(step.value).every(([scope,values])=>
          same(subset(surfaces[scope],Object.keys(values)),values)));
      }else if(id==='taskbar'){
        if(m.revision>step.revision&&!m.applying){
          const match=m.transparentTaskbar===step.value;
          if(m.error||!match||!m.enabled||!m.transparentTaskbar||!['pending','initializing'].includes(m.effectStatus))
            finish(!m.error&&match&&!m.pendingRecovery&&(!m.enabled||!m.transparentTaskbar||m.effectStatus==='applied'));
        }
      }else if(m.result!=='snapshot'||m.error){
        const state=latest.get(id);
        finish(m.saved&&!m.error&&instance(state)===step.instance&&same(state[step.key],step.value));
      }
    }
    if(!working)refresh();
  }
  function send(step){
    return new Promise((resolve,reject)=>{
      const {id,key,value}=step;
      const finish=(ok,timedOut=false)=>{
        clearTimeout(timer);waiting=null;
        if(ok)resolve();else reject(Object.assign(new Error(id),{timedOut}));
      };
      const timer=setTimeout(()=>finish(false,true),timeout);
      waiting={id,step,finish};
      let posted=false;
      try{
        if(id==='glass'){
          const fields={paletteId:++serial,values:value};
          step.token=serial;
          posted=validGlassSettingsCommand('palette',fields)&&bridge.glassSettings('palette',fields);
        }else if(instance(latest.get(id))===step.instance){
          if(id==='taskbar')step.revision=latest.get(id).revision;
          posted=id==='music'?bridge.musicDesktop('setMaterial',{value}):
            key==='paint'?bridge.islandAppearance('paint',{paint:value}):
            bridge.send(id,key==='transparentTaskbar'?'transparent':id==='spectrum'&&key==='scale'?'size':key,value);
        }
      }catch{posted=false;}
      if(!posted&&waiting?.step===step)finish(false);
    });
  }
  function plan(ids,style){
    const steps=[],before={},after={},slots={},expected={};
    const values=surfaceValues(style),keys=Object.keys(values);
    for(const id of new Set(ids)){
      if(!styleIds.includes(id)||!ready(id))throw new Error(id);
      const p=latest.get(id);
      slots[id]=instance(p);
      expected[id]=subset(p,id==='taskbar'?['transparentTaskbar']:id==='dynamicIsland'?['material','paint','tint']:['material']);
      const add=(key,value)=>{
        if(!same(p[key],value))steps.push({id,instance:slots[id],key,prior:p[key],value});
      };
      if(id==='taskbar'){add('transparentTaskbar',style.transparent);continue;}
      add('material',style.material);
      if(id==='dynamicIsland'){
        // Do not layer an old solid, gradient or cover tint over the shared base.
        if(p.paint&&p.paint.mode!=='solid')add('paint',{...p.paint,mode:'solid'});
        if(p.tint)add('tint',0);
      }
      const current=subset(surfaces[id],keys);
      if(!same(current,values)){before[id]=current;after[id]=values;}
    }
    if(Object.keys(after).length)steps.push({id:'glass',prior:before,value:after});
    return {steps,slots,expected};
  }
  function capture(){
    const components={};
    for(const id of themeIds){
      if(!ready(id))continue;
      const p=latest.get(id),keys=Object.keys(fields[id]??{}).filter(key=>Object.hasOwn(p,key));
      if(surfaceIds.includes(id))keys.push('material');
      const item=subset(p,keys),colors=paletteKeys(item.material);
      if(colors.length)item.palette=subset(surfaces[id],colors);
      components[id]=item;
    }
    return structuredClone(components);
  }
  async function applyTheme(components){
    if(!validThemeComponents(components))throw new Error('Invalid theme components');
    const steps=[],before={},after={},slots={},expected={},skipped=[];
    for(const id of themeIds){
      if(!Object.hasOwn(components,id))continue;
      const p=latest.get(id),target=components[id];
      const keys=['style','theme','material',...Object.keys(fields[id]??{}).filter(k=>k!=='style'&&k!=='theme')]
        .filter(k=>Object.hasOwn(target,k));
      if(!ready(id)||keys.some(k=>!Object.hasOwn(p,k))){skipped.push(id);continue;}
      slots[id]=instance(p);
      expected[id]=subset(p,keys);
      // Changing the clock style selects a different profile. Re-read the
      // effective values after each acknowledgement, including for rollback.
      if(keys.some(k=>!same(p[k],target[k])))for(const key of keys)
        steps.push({id,instance:slots[id],key,prior:p[key],value:target[key]});
      if(target.palette){
        const prior=subset(surfaces[id],Object.keys(target.palette));
        if(!same(prior,target.palette)){before[id]=prior;after[id]=target.palette;}
      }
    }
    if(Object.keys(after).length)steps.push({id:'glass',prior:before,value:after});
    if(!Object.keys(slots).length)return {status:'missing',skipped};
    return {...await execute({steps,slots,expected,theme:true},false),skipped};
  }
  function eligible({slots,steps,expected}){
    return Object.entries(slots).every(([id,slot])=>ready(id)&&instance(latest.get(id))===slot&&
      Object.entries(expected[id]).every(([key,value])=>same(latest.get(id)[key],value)))&&
      steps.every(step=>step.id==='glass'?Object.entries(step.prior).every(([id,v])=>
        same(subset(surfaces[id],Object.keys(v)),v)):same(latest.get(step.id)[step.key],step.prior));
  }
  const reverse=step=>({...step,prior:step.value,value:step.prior});
  async function execute(batch,restoring){
    if(working||!batch||!eligible(batch))return {status:'changed'};
    if(!batch.steps.length)return {status:'same'};
    working=true;refresh();
    const completed=[],expected=structuredClone(batch.expected);
    try{
      for(const step of batch.steps){
        if(batch.theme&&step.id!=='glass')step.prior=latest.get(step.id)[step.key];
        if(!eligible({slots:batch.slots,steps:[step],expected}))throw new Error(step.id);
        if(batch.theme&&same(step.prior,step.value))continue;
        try{await send(step);}
        catch(error){
          // A taskbar preference may already have been saved when its effect fails.
          if(step.id!=='glass'&&same(latest.get(step.id)[step.key],step.value))completed.push(step);
          throw error;
        }
        completed.push(step);
        if(step.id!=='glass'){
          if(batch.theme)expected[step.id]=subset(latest.get(step.id),Object.keys(expected[step.id]));
          else expected[step.id][step.key]=step.value;
        }
      }
      undo=restoring||batch.theme?null:{slots:batch.slots,steps:completed.map(reverse),expected};
      return {status:restoring?'restored':'applied',count:Object.keys(batch.slots).length};
    }catch(error){
      let partial=!!error.timedOut;
      for(const step of completed.reverse()){
        if(step.id==='glass')continue;
        try{
          if(!ready(step.id)||instance(latest.get(step.id))!==step.instance||
             !same(latest.get(step.id)[step.key],step.value))partial=true;
          else await send(reverse(step));
        }catch{partial=true;}
      }
      return {status:partial?'partial':'failed',id:error.message};
    }finally{working=false;refresh();}
  }
  return {receive,ready,capture,applyTheme,enabled:id=>!!latest.get(id)?.enabled,
    apply:(ids,style)=>execute(plan(ids,style),false),restore:()=>execute(undo,true),
    get busy(){return working;},get canUndo(){return !!undo&&eligible(undo);}};
}
