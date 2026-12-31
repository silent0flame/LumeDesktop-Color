import {t} from './localization.js';
import {escapeHTML as h} from './dom.js';
import {wallpaperId} from './bridge.js';
import {themeIds,validThemeComponents} from './desktop-style.js';
import {validGlassSettingsCommand} from './glass-settings-protocol.js';

const storageKey='lume.desktop.themes.v1',maxThemes=24,maxBytes=32768;
const validName=name=>typeof name==='string'&&name.length>0&&name.length<=32&&name===name.trim()&&
  !/[\u0000-\u001f\u007f-\u009f\u202a-\u202e\u2066-\u2069\ud800-\udfff<>:"/\\|?*]/u.test(name);
const exact=(obj,keys)=>!!obj&&typeof obj==='object'&&!Array.isArray(obj)&&
  Object.keys(obj).length===keys.length&&keys.every(key=>Object.hasOwn(obj,key));
const validWallpaper=w=>exact(w,['slot','id','fit'])&&Number.isInteger(w.slot)&&w.slot>=0&&w.slot<64&&
  wallpaperId(w.id)&&['contain','cover'].includes(w.fit);
export function validDesktopTheme(theme){
  return exact(theme,['version','name','components','wallpapers','accent'])&&theme.version===1&&
    validName(theme.name)&&validThemeComponents(theme.components)&&
    (theme.accent===null||validGlassSettingsCommand('wallpaperAccent',theme.accent))&&
    Array.isArray(theme.wallpapers)&&theme.wallpapers.length<=64&&theme.wallpapers.every(validWallpaper)&&
    new Set(theme.wallpapers.map(w=>w.slot)).size===theme.wallpapers.length;
}
export async function readThemeFile(file){
  if(!file||!file.size||file.size>maxBytes)throw new Error('Invalid size');
  const theme=JSON.parse(await file.text());
  if(!validDesktopTheme(theme))throw new Error('Invalid theme');
  return theme;
}
function download(doc,theme){
  const blob=new Blob([JSON.stringify(theme,null,2)],{type:'application/json'});
  const url=URL.createObjectURL(blob),link=doc.createElement('a');
  link.href=url;link.download='verse-'+theme.name+'.json';
  doc.body.append(link);
  try{link.click();}finally{link.remove();setTimeout(()=>URL.revokeObjectURL(url),30000);}
}

// Keep only opaque local library IDs and display order. Resolve them anew for
// every switch. A theme can never request downloads, external engines or URLs.
export function createThemeEnvironment(bridge,timeout=8000){
  let accent=null,revision=-1,displays=[],library=new Set(),folder=new Set(),rotating=new Set(),busy=false,check=null;
  let foldersLoaded=false,scanning=false;
  const available=id=>library.has(id)||folder.has(id);
  const media=item=>!item.missing&&['image','video'].includes(item.kind);
  const matches=value=>accent&&accent.enabled===value.enabled&&accent.strength===value.strength&&
    accent.targets.length===value.targets.length&&accent.targets.every(id=>value.targets.includes(id));
  function receive(m){
    if(m.type==='wallpaper-state'){
      if(m.revision<=revision)return;
      revision=m.revision;busy=m.status==='busy'||m.loadStatus==='failed';
      displays=m.displays.slice().sort((a,b)=>Number(b.primary)-Number(a.primary));
      if(m.library)library=new Set(m.library.filter(media).map(x=>x.id));
      if(m.folderItems)folder=new Set(m.folderItems.filter(media).map(x=>x.id));
      if(m.folders){
        rotating=new Set(m.folders.rotations.map(r=>r.display));
        foldersLoaded=m.folders.loaded;
        scanning=m.folders.scanning;
      }
    }else if(m.type==='wallpaper-accent-state'){
      accent={enabled:m.enabled,strength:m.strength,targets:[...m.targets]};
    }else return;
    check?.(m);
  }
  function confirm(type,send,verify){
    return new Promise(resolve=>{
      const finish=ok=>{clearTimeout(timer);check=null;resolve(ok);};
      const timer=setTimeout(()=>finish(false),timeout);
      check=m=>{
        if(m.type!==type)return;
        const ok=verify(m);
        if(ok!==undefined)finish(ok);
      };
      try{if(!send())finish(false);}catch{finish(false);}
    });
  }
  function capture(){
    const wallpapers=[];
    displays.forEach((d,slot)=>{
      const w={slot,id:d.wallpaperId,fit:d.fit};
      if(['playing','paused'].includes(d.state)&&validWallpaper(w))wallpapers.push(w);
    });
    return {wallpapers,accent:structuredClone(accent)};
  }
  async function applyWallpaper({slot,id,fit},display){
    const screen=displays[slot];
    if(!screen||screen.id!==display||busy||screen.openingEngine||rotating.has(display)||!available(id))return false;
    const current=d=>d.wallpaperId===id&&d.fit===fit&&['playing','paused'].includes(d.state);
    if(current(screen))return true;
    return confirm('wallpaper-state',()=>bridge.wallpaper('applyLocal',{display,id,value:fit}),m=>{
      const d=displays[slot];
      if(m.error||d?.id!==display||d.error||d.state==='failed')return false;
      if(current(d))return true;
    });
  }
  async function apply(theme){
    if(!validDesktopTheme(theme))throw new Error('Invalid theme');
    const missing=[],screens=displays.map(d=>d.id);
    // Folders are normally scanned only after opening My wallpapers. On a
    // cold start, resolve saved folder IDs once before changing any display.
    if(!busy&&(!foldersLoaded||scanning)&&theme.wallpapers.some(({slot,id})=>
      /^mount-\d+$/.test(id)&&screens[slot]&&!rotating.has(screens[slot]))){
      await confirm('wallpaper-state',()=>scanning||bridge.wallpaper('scanFolders'),
        m=>m.folders&&!m.folders.scanning?m.folders.loaded:undefined);
    }
    for(const w of theme.wallpapers)if(!await applyWallpaper(w,screens[w.slot]))missing.push(w.slot+1);
    const value=theme.accent;
    const linked=!value||matches(value)||!!accent&&await confirm('wallpaper-accent-state',
      ()=>bridge.glassSettings('wallpaperAccent',value),m=>!m.saved?false:matches(value)?true:undefined);
    return {missing,linked};
  }
  return {capture,receive,apply};
}

export function desktopThemesMarkup(){
  return `<section class="desktop-themes" data-themes aria-labelledby="themes-title">
    <div class="style-line"><h2 id="themes-title">${t('桌面主题','Desktop themes')}</h2>
      <div class="theme-tools">
        <input type="text" data-theme-name maxlength="32" autocomplete="off" aria-label="${t('主题名称','Theme name')}" placeholder="${t('主题名称','Theme name')}">
        <button data-theme-save>${t('保存当前桌面','Save current desktop')}</button>
        <button data-theme-import>${t('导入','Import')}</button><input type="file" hidden data-theme-file accept=".json,application/json">
      </div>
    </div>
    <p class="style-tip">${t('保存当前实例的材质与底色、组件样式、Dock 和灵动岛布局、壁纸联动及各屏壁纸引用。保留组件启用状态，不记录窗口坐标和文字颜色。导出不含壁纸文件。',
      'Includes surface colors, styles, Dock and island layouts, wallpaper color sync and per-screen wallpaper references for selected instances. Keeps widgets enabled or disabled as before. Excludes window positions, text colors and wallpaper files.')}</p>
    <div class="theme-list" data-theme-list></div>
    <div data-theme-status role="status"></div>
  </section>`;
}

function swatches(components){
  const colors=new Set();
  for(const item of Object.values(components)){
    const p=item.palette;
    if(p)colors.add(p.acrylicColor??((p.tintRed<<16)|(p.tintGreen<<8)|Math.round(p.tintBlue)));
    if(item.tint)colors.add(item.tint-1);
    if(item.paint?.mode==='gradient'){colors.add(item.paint.from);colors.add(item.paint.to);}
  }
  return [...colors].slice(0,5).map(rgb=>`<i style="background:#${rgb.toString(16).padStart(6,'0')}"></i>`).join('');
}

export function mountDesktopThemes(root,bridge,coordinator,notice,nameOf,refresh,accent){
  const environment=createThemeEnvironment(bridge);
  let list=[],busy=false,status='',deleting=-1,rendered=null;
  const panel=()=>root.querySelector('[data-themes]');
  const storageError=()=>t('无法保存主题，请检查本地存储空间。','Could not save themes. Check local storage.');
  try{
    const data=JSON.parse(globalThis.localStorage?.getItem(storageKey)??'[]');
    if(Array.isArray(data)&&data.length<=maxThemes)list=data.filter(validDesktopTheme);
  }catch{status=t('无法读取本地主题。','Could not read local themes.');}
  function store(next){
    try{globalThis.localStorage.setItem(storageKey,JSON.stringify(next));}
    catch{report(storageError());return false;}
    list=next;rendered=null;return true;
  }
  function sync(){
    const el=panel();
    if(!el)return;
    const blocked=busy||coordinator.busy||accent.busy;
    el.querySelector('.theme-tools').inert=blocked;
    const rows=el.querySelector('[data-theme-list]');
    rows.inert=blocked;
    if(rendered!==rows){
      rendered=rows;
      rows.innerHTML=list.map(({name,components,wallpapers,accent},i)=>{
        const count=Object.keys(components).length,screens=wallpapers.length;
        const summary=t(`${count} 项 · ${screens} 张壁纸`,`${count} items · ${screens} wallpapers`)+
          (accent?.enabled?t(' · 跟随壁纸',' · Follows wallpaper'):'');
        return `<div class="theme-item" data-theme-index="${i}" role="group" aria-label="${h(name)}">
          <div class="theme-label"><b>${h(name)}</b><span aria-hidden="true">${swatches(components)}</span><small>${summary}</small></div>
          <div class="theme-tools">${i===deleting?
            `<button data-theme-cancel>${t('取消','Cancel')}</button><button data-theme-confirm>${t('确认删除','Confirm deletion')}</button>`:
            `<button data-theme-apply>${t('应用','Apply')}</button><button data-theme-export>${t('导出','Export')}</button><button data-theme-remove>${t('删除','Delete')}</button>`}
          </div></div>`;
      }).join('');
    }
    el.querySelector('[data-theme-status]').textContent=status;
  }
  function report(message){
    status=message;
    if(panel())sync();else notice(message);
  }
  function add(theme,imported){
    if(list.length>=maxThemes)return report(t('已保存 24 个主题，请先删除一个。','24 themes saved. Remove one to make room.'));
    if(!validDesktopTheme(theme))return report(t('暂无可保存的组件，请稍后再试。','No components available yet. Try again later.'));
    if(list.some(x=>x.name===theme.name)){
      if(!imported)return report(t('主题名称已存在，请换个名称。','This name is taken. Choose another.'));
      const base=Array.from(theme.name).slice(0,13).join('');
      let i=2;
      while(list.some(x=>x.name===theme.name))theme.name=base+' ('+(i++)+')';
    }
    deleting=-1;
    if(!store([theme,...list]))return;
    if(!imported)panel().querySelector('[data-theme-name]').value='';
    const skipped=themeIds.filter(id=>!theme.components[id]).map(nameOf);
    report(imported?t(`已导入「${theme.name}」，尚未应用。`,`Imported “${theme.name}”. Select Apply to use it.`):
      t('主题已保存。','Theme saved.')+(skipped.length?t(' 未就绪，已跳过 '+skipped.join('、'),' Skipped unavailable items — '+skipped.join(', ')):''));
  }
  async function apply(theme){
    busy=true;status=t('正在切换主题…','Applying theme…');refresh();
    try{
      const result=await coordinator.applyTheme(theme.components);
      if(!['same','applied'].includes(result.status)){
        report(result.status==='missing'?t('主题中的组件均不可用。','No components from this theme are available.'):
          result.status==='partial'?t('部分设置未能恢复，请检查组件。','Some changes could not be undone. Check the components.'):
          t('切换未完成，请检查组件后重试。','Theme switch interrupted. Check the components and retry.'));
        return;
      }
      const {missing,linked}=await environment.apply(theme);
      const messages=[t(`已应用「${theme.name}」。`,`Applied “${theme.name}”.`)];
      if(result.skipped.length)messages.push(t('已跳过 '+result.skipped.map(nameOf).join('、'),'Skipped '+result.skipped.map(nameOf).join(', ')));
      if(missing.length)messages.push(t(`屏幕 ${missing.join('、')} 的壁纸缺失、正在轮换或暂不可用。`,
        `Wallpaper missing, rotating or unavailable on display ${missing.join(', ')}.`));
      if(!linked)messages.push(t('壁纸联动未确认保存。','Wallpaper color settings were not confirmed.'));
      report(messages.join(' '));
    }catch{report(t('切换主题时发生错误，请检查桌面设置。','Theme switch failed. Check your desktop settings.'));}
    finally{busy=false;refresh();}
  }
  root.addEventListener('click',event=>{
    const b=event.target.closest('[data-themes] button');
    if(!b||busy||coordinator.busy||accent.busy)return;
    if(b.hasAttribute('data-theme-import'))return panel().querySelector('[data-theme-file]').click();
    if(b.hasAttribute('data-theme-save')){
      const name=panel().querySelector('[data-theme-name]').value.trim();
      if(!validName(name))return report(t('请输入不含路径符号的主题名称，最多 32 个字符。','Enter a name of up to 32 characters without path separators.'));
      return add({version:1,name,components:coordinator.capture(),...environment.capture()},false);
    }
    const idx=Number(b.closest('[data-theme-index]')?.dataset.themeIndex),theme=list[idx];
    if(!theme)return;
    if(b.hasAttribute('data-theme-apply'))return apply(theme);
    if(b.hasAttribute('data-theme-export')){
      try{download(root.ownerDocument,theme);report(t('已请求下载主题文件。','Theme download requested.'));}
      catch{report(t('无法导出主题。','Could not export theme.'));}
      return;
    }
    if(b.hasAttribute('data-theme-confirm')&&deleting===idx){
      if(!store(list.filter(item=>item!==theme)))return;
      status=t('主题已删除。','Theme deleted.');
    }
    deleting=b.hasAttribute('data-theme-remove')?idx:-1;rendered=null;sync();
  });
  root.addEventListener('change',async({target})=>{
    if(!target.matches('[data-theme-file]')||busy||coordinator.busy||accent.busy)return;
    const file=target.files[0];target.value='';
    if(!file)return;
    try{add(await readThemeFile(file),true);}
    catch{report(t('请选择有效的 verse 主题 JSON 文件，大小不超过 32 KB。','Choose a valid verse JSON theme up to 32 KB.'));}
  });
  return {sync,receive:environment.receive,get busy(){return busy;}};
}
