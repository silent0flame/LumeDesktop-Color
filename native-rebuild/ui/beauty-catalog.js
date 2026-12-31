import {t} from './localization.js';
import {back,escapeHTML as h} from './dom.js';
import {modules,widgets,localizedItem} from './catalog.js';
import {createStyleCoordinator,styleIds,surfaceValues} from './desktop-style.js';
import {mountWallpaperAccent,wallpaperAccentMarkup} from './wallpaper-accent.js';
import {mountDesktopThemes,desktopThemesMarkup} from './desktop-themes.js';

const symbols={
  taskbar:'M3 5h18v14H3z M3 14h18 M7 16.5h1m3 0h1m3 0h1',
  icons:'M2 12Q12-2 22 12Q12 26 2 12Z M9 12a3 3 0 1 0 6 0a3 3 0 1 0-6 0',
  dock:'M5 8h14l3 10H2z M7.5 13h.1m4.4 0h.1m4.4 0h.1',
  dynamicIsland:'M7 7h10a5 5 0 0 1 0 10H7A5 5 0 0 1 7 7Z M7 12h.3m7-.8v1.6m3-3v4.4',
  widgets:'M3 3h7v7H3z M14 3h7v7h-7z M3 14h7v7H3z M14 17.5h7m-3.5-3.5v7',
  clock:'M12 3a9 9 0 1 0 .1 0M12 7v5l3 2',
  calendar:'M4 6h16v15H4z M8 3v5m8-5v5M4 11h16 M8 15h2m4 0h2',
  weather:'M6 18a4 4 0 1 1 1-8 6 6 0 0 1 11 1 3.5 3.5 0 1 1 0 7z',
  todayTodo:'M5 3h14v18H5z M8 12l3 3 5-6',
  almanac:'M20 15A9 9 0 0 1 9 3a9 9 0 1 0 11 12M17 3v6m-3-3h6',
  performance:'M2 12h5l3-8 4 16 3-8h5',
  music:'M9 16V6l11-2v10M9 16a3 3 0 1 1-6 0a3 3 0 1 1 6 0M20 14a3 3 0 1 1-6 0a3 3 0 1 1 6 0',
  spectrum:'M4 9v6m4-9v12m4-15v18m4-15v12m4-9v6',
  pomodoro:'M12 6a8 8 0 1 0 .1 0M9 3h6m-3 0v3m0 8 3-4',
  moments:'M3 4h18v16H3z M3 17l6-6 4 4 3-3 5 5M16 8h.1',
  countdown:'M5 3h14M5 21h14M7 3v4l10 10v4M17 3v4L7 17v4',
  organizer:'M3 5h7l2 3h9v11H3z M3 10h18',
  notes:'M4 3h16v12l-6 6H4z M14 21v-6h6 M8 8h8m-8 4h4',
  radial:'M12 3a9 9 0 1 0 .1 0M12 3v9l8 4M12 12l-8 4',
  minimize:'M3 4h18v12H3z M8 20h8 M12 7v6m-3-3 3 3 3-3',
  labs:'M9 3h6m-5 0v7L4 19q-1 2 2 2h12q3 0 2-2l-6-9V3M8 14h8',
};
export const beautyIcon=id=>`<svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="${symbols[id]??symbols.widgets}"/></svg>`;
const presets=()=>[
  ['#4865bd',t('暮蓝','Twilight')],['#73549d',t('鸢尾','Iris')],['#216c65',t('松石','Teal')],
  ['#995467',t('玫瑰','Rose')],['#805941',t('琥珀','Amber')],['#303541',t('石墨','Graphite')],
];
const itemById=id=>[...modules,...widgets].find(item=>item.id===id);
const nameOf=id=>itemById(id)?localizedItem(itemById(id)).title:t('材质','Surface');

function preview(){
  return `<div class="style-scene" aria-hidden="true">
    <div class="style-scene__island">${beautyIcon('music')}<i></i>${beautyIcon('spectrum')}</div>
    <div class="style-scene__clock"><b>10:24</b><span>${t('周六  ·  12 月 26 日','Saturday  ·  Dec 26')}</span></div>
    <div class="style-scene__dock">${['widgets','organizer','calendar','music','moments'].map(id=>beautyIcon(id)).join('')}</div>
    <div class="style-scene__bar"></div><small>${t('效果示意','Illustration')}</small>
  </div>`;
}
function studio(){
  const group=(ids)=>ids.map(id=>`<label><input type="checkbox" data-style-id="${id}" disabled><span>${h(nameOf(id))}</span></label>`).join('');
  return `<section class="style-studio" data-studio aria-label="${t('统一外观','Unified appearance')}">
    ${preview()}
    <div class="style-editor">
      <div class="style-line"><h2>${t('统一外观','Unified appearance')}</h2>
        <div class="style-segment" role="group" aria-label="${t('材质','Material')}">
          <button data-style-material="acrylic">${t('亚克力','Acrylic')}</button>
          <button data-style-material="liquid-glass">${t('液态玻璃','Liquid glass')}</button>
        </div>
      </div>
      <div class="style-palette" role="group" aria-label="${t('主题色','Theme color')}">
        ${presets().map(([color,name])=>`<button data-style-color="${color}" style="--swatch:${color}" aria-label="${name}" title="${name}"></button>`).join('')}
        <label class="style-custom"><input type="color" data-style-custom aria-label="${t('自定义颜色','Custom color')}"><span></span></label>
      </div>
      <label class="style-strength">${t('色彩浓度','Strength')}<input data-style-strength type="range" min="0" max="100"><output></output></label>
      <details class="style-scope">
        <summary>${t('应用范围','Apply to')}<span data-style-count></span></summary>
        <div class="style-picks">
          <button data-style-pick="all">${t('全选','Select all')}</button>
          <button data-style-pick="enabled">${t('仅已启用','Enabled only')}</button>
          <button data-style-pick="none">${t('清空','Clear')}</button>
        </div>
        <div class="style-targets">${group(['taskbar','dock','dynamicIsland'])}</div>
        <div class="style-targets">${group(widgets.filter(item=>styleIds.includes(item.id)).map(item=>item.id))}</div>
        <label class="style-taskbar">${t('任务栏效果','Taskbar effect')}
          <select data-style-bar><option value="transparent">${t('透明','Transparent')}</option><option value="system">${t('系统默认','System default')}</option></select>
        </label>
        <p>${t('任务栏仅同步透明效果。多实例组件只修改当前选中的实例。灰色项暂不可用。','Taskbar supports transparency only. Only the selected instance of each widget changes. Dimmed items are unavailable.')}</p>
      </details>
      <div class="style-actions"><button data-style-apply disabled>${t('应用外观','Apply style')}</button>
        <button data-style-undo disabled title="${t('本次打开期间可撤销最近一次应用','Undo the last change in this session')}">${t('撤销上次应用','Undo last apply')}</button>
        <span role="status" data-style-status></span>
      </div>
      <p class="style-tip">${t('保留开关和布局。灵动岛将使用统一底色，已保存的外观方案不变。','Switches and layout stay unchanged. The island uses the shared color. Saved looks are preserved.')}</p>
    </div>
  </section>`;
}

export function beautyCatalog(view,toolbar,cards){
  const home=view==='desktopBeauty',lab=view==='labs';
  const title=home?t('桌面美化','Desktop styles'):lab?t('实验室','Labs'):t('桌面组件','Desktop widgets');
  return `<div class="ExperienceRoot beauty-root">${toolbar}<div class="MarketShell">
    <section class="DesktopBeautyLayout beauty-catalog">
      <div class="beauty-heading">${home?'':back(t('返回','Back'))}<h1>${title}</h1>
        <nav aria-label="${t('美化分类','Style categories')}">
          ${[['desktopBeauty',t('概览','Overview')],['widgets',t('组件','Widgets')],['labs',t('实验室','Labs')]].map(([page,label])=>
            `<button data-beauty-tab="${page}" ${page==='labs'?'data-view="labs"':''} ${page===view?'aria-current="page"':''}>${label}</button>`).join('')}
        </nav>
      </div>
      <div class="beauty-scroll">
        ${home?studio()+wallpaperAccentMarkup()+desktopThemesMarkup():''}
        ${home?`<h2 class="beauty-section-title">${t('桌面模块','Desktop modules')}</h2>`:''}
        ${lab?`<p class="beauty-note">${t('实验功能默认关闭。可单独启用，也可随时在这里关闭。','Experimental features are off by default. Turn them on or off individually.')}</p>`:''}
        <div class="CardGrid beauty-cards ${home?'beauty-modules':''}" role="region" aria-label="${home?t('桌面美化模块','Desktop styles'):lab?title:t('组件列表','Widgets')}">${cards}</div>
      </div>
    </section></div></div>`;
}

// Store only the last confirmed editor choices. Native preferences remain
// authoritative and opening the manager must never apply a style.
const editorKey='lume.desktop.style.v1';
function readEditor(){
  try{
    const {color,material,strength,transparent,ids}=JSON.parse(globalThis.localStorage?.getItem(editorKey));
    surfaceValues({color,material,strength});
    if(typeof transparent==='boolean'&&Array.isArray(ids)&&ids.length&&ids.length<=styleIds.length&&
       ids.every(id=>styleIds.includes(id)))return {style:{color,material,strength,transparent},ids};
  }catch{}
  return null;
}
function saveEditor(editor){
  try{
    if(editor)globalThis.localStorage?.setItem(editorKey,JSON.stringify({...editor.style,ids:editor.ids}));
    else globalThis.localStorage?.removeItem(editorKey);
  }catch{}
}
export function mountBeautyCatalog(root,bridge,notice){
  let remembered=readEditor(),previous=null;
  const style={material:'acrylic',color:'#4865bd',strength:66,transparent:true,...remembered?.style};
  const selected=new Set(remembered?.ids??styleIds);
  let status='',failed=false;
  const coordinator=createStyleCoordinator({bridge,refresh:sync});
  const accent=mountWallpaperAccent(root,bridge,sync);
  const themes=mountDesktopThemes(root,bridge,coordinator,notice,nameOf,sync,accent);
  function sync(){
    const panel=root.querySelector('[data-studio]');
    if(!panel)return;
    themes.sync();
    root.querySelector('[data-wallpaper-accent]').inert=themes.busy;
    const find=selector=>panel.querySelector(selector);
    const scope=[...selected].filter(coordinator.ready);
    panel.querySelectorAll('[data-style-id]').forEach(input=>{
      const id=input.dataset.styleId;
      input.disabled=!coordinator.ready(id);
      input.checked=selected.has(id)&&!input.disabled;
    });
    panel.querySelectorAll('[data-style-material]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.styleMaterial===style.material)));
    panel.querySelectorAll('[data-style-color]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.styleColor===style.color)));
    find('[data-style-custom]').value=style.color;
    find('.style-custom span').textContent=style.color.toUpperCase();
    find('[data-style-strength]').value=style.strength;
    find('output').textContent=style.strength+'%';
    find('[data-style-bar]').value=style.transparent?'transparent':'system';
    find('[data-style-bar]').disabled=!scope.includes('taskbar');
    find('[data-style-count]').textContent=t(`已选 ${scope.length} 项`,`${scope.length} selected`);
    find('[data-style-apply]').disabled=!scope.length||coordinator.busy;
    find('[data-style-undo]').disabled=!coordinator.canUndo||coordinator.busy;
    find('[data-style-status]').textContent=coordinator.busy?t('正在应用…','Applying…'):status;
    find('[data-style-status]').classList.toggle('is-error',failed);
    panel.setAttribute('aria-busy',String(coordinator.busy));
    panel.querySelector('.style-editor').inert=coordinator.busy||themes.busy;
    root.querySelector('.beauty-cards').inert=coordinator.busy||themes.busy;
    const scene=find('.style-scene');
    scene.style.setProperty('--scene-color',style.color);
    scene.style.setProperty('--scene-strength',style.strength+'%');
    scene.dataset.surface=style.material;
    scene.classList.toggle('system-bar',!style.transparent);
  }
  async function apply(restore){
    if(coordinator.busy||themes.busy)return;
    failed=false;status='';
    try{
      const ids=[...selected].filter(coordinator.ready);
      const result=await (restore?coordinator.restore():coordinator.apply(ids,style));
      if(result.status==='applied'||result.status==='same'){
        if(result.status==='applied')previous=remembered;
        remembered={style:{...style},ids};
        saveEditor(remembered);
      }else if(result.status==='restored'){
        remembered=previous;
        saveEditor(remembered);
        if(remembered){
          Object.assign(style,remembered.style);
          selected.clear();
          remembered.ids.forEach(id=>selected.add(id));
        }
      }
      failed=!['applied','restored','same'].includes(result.status);
      status={
        applied:t(`已应用到 ${result.count} 项`,`Applied to ${result.count} items`),
        restored:t('已恢复上次外观','Previous style restored'),
        same:t('外观已一致','Already matches'),
        changed:t('所选实例或设置已改变，请重新选择。','Selection or settings changed. Review and retry.'),
        failed:t(`${nameOf(result.id)}未确认保存，请检查设置。`,`${nameOf(result.id)} did not confirm. Check settings.`),
        partial:t('部分设置未能恢复，请检查各模块。','Some settings could not be restored. Check each module.'),
      }[result.status];
    }catch{failed=true;status=t('设置暂不可用，请稍后重试。','Settings unavailable. Try again later.');}
    sync();
    if(!root.querySelector('[data-studio]'))notice(status);
  }
  root.addEventListener('click',event=>{
    const b=event.target.closest('[data-studio] button');
    if(!b||b.disabled||coordinator.busy)return;
    if(b.hasAttribute('data-style-apply'))return apply(false);
    if(b.hasAttribute('data-style-undo'))return apply(true);
    if(b.dataset.styleColor)style.color=b.dataset.styleColor;
    if(b.dataset.styleMaterial){
      const material=b.dataset.styleMaterial;
      if(material!==style.material)style.strength=material==='acrylic'?66:32;
      style.material=material;
    }
    if(b.dataset.stylePick){
      selected.clear();
      for(const id of styleIds)if(b.dataset.stylePick==='all'||b.dataset.stylePick==='enabled'&&coordinator.enabled(id))selected.add(id);
    }
    status='';sync();
  });
  root.addEventListener('input',({target})=>{
    if(!target.closest('[data-studio]')||coordinator.busy)return;
    if(target.dataset.styleId)selected[target.checked?'add':'delete'](target.dataset.styleId);
    if(target.matches('[data-style-strength]'))style.strength=target.valueAsNumber;
    if(target.matches('[data-style-custom]'))style.color=target.value;
    if(target.matches('[data-style-bar]'))style.transparent=target.value==='transparent';
    status='';sync();
  });
  function previewColor(color){
    if(coordinator.busy||themes.busy||!/^#[0-9a-f]{6}$/i.test(color))return false;
    style.color=color;failed=false;
    status=t('已从壁纸取色，点击“应用外观”后生效。','Color sampled from wallpaper. Select Apply style to save it.');
    sync();return true;
  }
  function receive(m){
    accent.receive(m);themes.receive(m);coordinator.receive(m);
  }
  return {sync(){accent.sync();sync();},previewColor,receive,get busy(){return coordinator.busy||themes.busy;}};
}
